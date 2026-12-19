#include "MapAssetManager.h"
#include "LevelRegistry.h"
#include "Loading_MapPlacement.h"
#include "MapAssetObject.h"
#include "MapAssetRenderUtils.h"
#include "MapGpuScene.h"
#include "MapStaticProxyBaker.h"
#include "GameInstance.h"
#include "Model.h"

// 레벨이 사용할 배치를 준비하고 모두 성공한 뒤 현재 맵을 교체한다. 파괴 시에는 레이어 소유권부터 해제한다.
NS_BEGIN(Client)

mutex CMapAssetManager::m_LoadStageMutex;
unordered_map<string, CMapAssetManager::MAP_LOAD_STAGE> CMapAssetManager::m_LoadStages;

// descriptor의 MapLoadScope·eLevel·pMapAreaId 값을 입력으로 사용한다.
bool_t CMapAssetManager::Load_Area(const CLIENT_LEVEL_DESCRIPTOR* descriptor)
{
	return descriptor && descriptor->pMapAreaId &&
		   Load_Area(ETOUI(descriptor->eLevel), descriptor->pMapAreaId, descriptor->MapLoadScope);
}

// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
CMapAssetManager::AREA_LOAD_RESULT CMapAssetManager::Load_AreaWithSelfMotions(const CLIENT_LEVEL_DESCRIPTOR* descriptor)
{
	// 판단 1. Clear 호출은 Load_Area 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!Load_Area(descriptor))
	{
		return AREA_LOAD_RESULT::PLACEMENTS_FAILED;
	}

	if (Load_SelfMotions())
	{
		return AREA_LOAD_RESULT::READY;
	}

	// 배치 실패는 이전 배치를 보존한다. 모션 실패 시점에는 새 배치가 이미 반영됐으므로 여기서 해제한다.
	Clear();

	return AREA_LOAD_RESULT::SELF_MOTIONS_FAILED;
}
bool_t CMapAssetManager::Load_Area(
	uint32_t levelIndex, const string& areaId, const MAP_LOAD_SCOPE& loadScope, const uint64_t chunkGpuByteBudget)
{
	if (levelIndex >= ETOUI(LEVEL::END))
	{
		m_Status = "Target map level index is invalid";
		return false;
	}

	CMapAssetCatalog stagedCatalog;
	vector<MAP_PLACEMENT_RECORD> document;
	const bool_t usedLoaderStage = Try_GetCachedLoadStage(areaId, loadScope, stagedCatalog, document);

	if (!usedLoaderStage)
	{
		if (!stagedCatalog.Load_Area(areaId))
		{
			m_Status = stagedCatalog.Get_Status();
			return false;
		}

		// 판단 1. Apply_LoadScope도 document를 사용하므로 먼저 Read_Placements의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Read_Placements(stagedCatalog, document, m_Status))
		{
			return false;
		}

		Apply_LoadScope(stagedCatalog, loadScope, document);
	}

	if (document.empty())
	{
		m_Status = "Fixed map area has no placement records: " + areaId;
		return false;
	}

	vector<MAP_RUNTIME_PLACED_ENTRY> stagedPlacements;
	vector<MAP_RUNTIME_STATIC_BATCH_ENTRY> stagedBatches;

	// Movie 배경도 베른과 같은 정적 배치/공간 후보를 사용한다. 거리 숨김 정책은 별도라
	// 카메라 연출에 베른 전용 소품 제거를 적용하지 않고 현재 저작 가시성을 유지한다.
	const auto* descriptor = CLevelRegistry::Find(static_cast<LEVEL>(levelIndex));
	const auto policy = descriptor ? descriptor->staticScene : MAP_STATIC_SCENE_POLICY{};
	auto stagedFrame = policy.spatialBatches ? std::make_shared<MAP_STATIC_BATCH_FRAME_STATE>() : nullptr;

	if (stagedFrame)
	{
		stagedFrame->distanceCullingAllowed = policy.distanceCulling;
	}

	CMapAssetRenderUtils::Begin_FrustumDiagnostics(areaId, loadScope.frustumCulling);

	if (!Stage_PlacementRuntime(
			levelIndex,
			stagedCatalog,
			document,
			stagedPlacements,
			stagedBatches,
			loadScope.frustumCulling,
			&m_Status,
			policy.spatialBatches,
			stagedFrame))
	{
		Remove_PlacementRuntime(levelIndex, stagedPlacements, stagedBatches);
		m_Status = "Map runtime staging rolled back: " + areaId + ": " + m_Status;
		return false;
	}

	vector<shared_ptr<CMapStaticChunkObject>> stagedChunks;
	auto stagedPolicy = std::make_shared<MAP_CHUNK_POLICY>();
	MAP_CHUNK_BUILD_STATS stagedChunkStats{};

	if (policy.spatialBatches)
	{
		try
		{
			vector<shared_ptr<CMapStaticBatchObject>> batches;
			batches.reserve(stagedBatches.size());

			// 판단 2. batches에 넣을 값은 stagedBatches의 각 항목에서 가져온다.
			for (const auto& entry : stagedBatches)
			{
				batches.push_back(entry.object);
			}

			// 정적 배경의 원거리 축약 geometry를 생성한다. atlas 후보는 원본 index를
			// 유지하므로 이 HLOD 경로와 섞어 같은 mesh의 claim을 덮어쓰지 않는다.
			CMapStaticChunkObject::Stage(
				levelIndex,
				batches,
				loadScope.frustumCulling,
				stagedPolicy,
				stagedChunks,
				stagedChunkStats,
				chunkGpuByteBudget);
		}
		catch (const std::exception&)
		{
			CMapStaticChunkObject::Remove(levelIndex, stagedChunks);
			stagedChunkStats = {};
			OutputDebugStringA("[MapChunk] Preparation failed; original batches retained.\n");
		}
	}

	// 파생 저폴리는 기존 CModel 배치를 확장한다. 준비 실패가 정상 맵 로드를 막거나
	// 원본 표시를 먼저 끄지 않으며, atlas는 같은 baker 준비 세션에서 공유한다.
	vector<weak_ptr<CMapStaticBatchObject>> stagedColorProxies;
	shared_ptr<MAP_COLOR_PROXY_PREPARATION_DIAGNOSTICS> stagedColorProxyPreparation;

	if (policy.cutsceneProxies && !stagedBatches.empty())
	{
		try
		{
			const auto& first = stagedBatches.front().object;
			CMapStaticProxyBaker baker(first->m_pDevice, first->m_pContext);

			// 로드 시 한 번 만든 결과는 commit 뒤 불변이다. 프레임마다 실패 문자열을 다시 만들지 않는다.
			try
			{
				stagedColorProxyPreparation = std::make_shared<MAP_COLOR_PROXY_PREPARATION_DIAGNOSTICS>();
			}
			catch (...)
			{
			} // 진단 할당 실패는 기존 optional 준비를 중단하지 않는다.
			if (stagedColorProxyPreparation)
			{
				stagedColorProxyPreparation->totalBatches = stagedBatches.size();
				(void)baker.Has_Replacement(first->m_AssetId, &stagedColorProxyPreparation->indexError);
			}

			stagedColorProxies.reserve(stagedBatches.size());

			for (const auto& entry : stagedBatches)
			{
				// 판단 3. entry.object의 멤버 m_AssetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
				if (!entry.object)
				{
					continue;
				}

				if (!baker.Has_Replacement(entry.object->m_AssetId))
				{
					if (stagedColorProxyPreparation && stagedColorProxyPreparation->indexError.empty())
					{
						++stagedColorProxyPreparation->unsupportedBatches;
					}

					continue;
				}

				if (stagedColorProxyPreparation)
				{
					++stagedColorProxyPreparation->supportedBatches;
				}

				const auto* asset = stagedCatalog.Find(entry.object->m_AssetId);
				string error;
				const HRESULT result = asset ? entry.object->Prepare_ColorProxy(baker, *asset, error) : E_UNEXPECTED;

				if (result == S_OK)
				{
					stagedColorProxies.push_back(entry.object);

					if (stagedColorProxyPreparation)
					{
						++stagedColorProxyPreparation->preparedBatches;
					}
				}
				else if (stagedColorProxyPreparation)
				{
					if (result == S_FALSE)
					{
						++stagedColorProxyPreparation->rejectedBatches;
					}
					else
					{
						++stagedColorProxyPreparation->failedBatches;
					}

					if (!asset)
					{
						error = "replacement.catalog_asset_missing";
					}

					stagedColorProxyPreparation->RecordFailure(entry.object->m_AssetId, result, error);
				}
			}
		}
		catch (const std::exception& exception)
		{
			if (stagedColorProxyPreparation)
			{
				try
				{
					stagedColorProxyPreparation->stagingError = exception.what();
				}
				catch (...)
				{
					++stagedColorProxyPreparation->droppedFailures;
				}
			}

			// staged batch의 기존 표시 flag는 아직 바뀌지 않았다.
			OutputDebugStringA("[MapProxy] Optional low geometry staging failed; originals retained.\n");
		}
	}

	shared_ptr<CMapGpuScene> stagedGpuScene;

	if (policy.spatialBatches)
	{
		vector<shared_ptr<CMapStaticBatchObject>> batches;
		batches.reserve(stagedBatches.size());

		for (const auto& entry : stagedBatches)
		{
			batches.push_back(entry.object);
		}

		stagedGpuScene = CMapGpuScene::Create(batches, stagedFrame);
		// GPU off/실패 A/B에서 기존 HLOD로 돌아갈 수 있도록 chunk를 영구 prune하지 않는다.
	}

	Clear();
	m_iLevelIndex = levelIndex;
	m_bCutsceneProxiesAllowed = policy.cutsceneProxies;
	m_FrustumCulling = loadScope.frustumCulling;
	m_Catalog = std::move(stagedCatalog);
	m_Placements = std::move(stagedPlacements);
	m_StaticBatches = std::move(stagedBatches);
	m_ColorProxyBatches = std::move(stagedColorProxies);
	m_ColorProxyPreparation = std::move(stagedColorProxyPreparation);
	m_StaticBatchFrame = std::move(stagedFrame);
	m_GpuScene = std::move(stagedGpuScene);
	m_bStaticBatchCountersDirty = true;
	m_StaticChunks = std::move(stagedChunks);
	m_ChunkPolicy = std::move(stagedPolicy);
	m_ChunkBuildStats = stagedChunkStats;

	size_t fallbackCount = 0u;

	for (const auto& entry : m_Placements)
	{
		if (entry.object)
		{
			++fallbackCount;
		}
	}

	m_Status = string(usedLoaderStage ? "Committed staged " : "Loaded ") + std::to_string(m_Placements.size()) +
			   " placements / " + std::to_string(m_StaticBatches.size()) + " batches / " +
			   std::to_string(fallbackCount) + " fallbacks";

	return true;
}

// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize
void CMapAssetManager::Clear()
{
#ifdef _DEBUG
	// 후보 geometry 참조를 먼저 해제한다. 그 뒤 기존 GPU scene/chunk/batch 소유자를 정리한다.
	Reset_DebugLowPolyPreview();
#endif
	End_CutsceneTargetedGeometry();
	End_CutsceneDistanceCull();
	Set_CutsceneGeometryPreviewMode(Engine::MESH_LOD_PREVIEW_MODE::AUTO);
	m_ColorProxyBatches.clear();
	m_ColorProxyPreparation.reset();
	Cancel_GeometryDiagnosticFrame();
	m_GpuScene.reset();
	CMapStaticChunkObject::Remove(m_iLevelIndex, m_StaticChunks);
	m_ChunkPolicy.reset();
	m_ChunkBuildStats = {};

	// 판단 1. m_iLevelIndex < ETOUI(LEVEL::END)에 따라 실행 대상이 갈린다. 이 조건이면 Remove_PlacementRuntime 호출로 진행하고
	// 반대쪽은 m_Placements.clear 호출을 수행한다.
	if (m_iLevelIndex < ETOUI(LEVEL::END))
	{
		Remove_PlacementRuntime(m_iLevelIndex, m_Placements, m_StaticBatches);
	}
	else
	{
		m_Placements.clear();
		m_StaticBatches.clear();
	}

	m_StaticBatchFrame.reset();
	m_iSharedStaticBatchCount = 0u;
	m_iSharedStaticPlacementCount = 0u;
	m_bStaticBatchCountersDirty = true;
	m_iLevelIndex = ETOUI(LEVEL::END);
	m_bCutsceneProxiesAllowed = false;
	m_SelfMotions.clear();
	m_SelfMotionModels.clear();
	m_fSelfMotionElapsedSeconds = 0.f;
#ifdef _DEBUG
	m_bDebugSelfMotionPaused = false;
	m_fDebugSelfMotionRate = 1.f;
	++m_iDebugRuntimeGeneration;
	m_DebugPreviewIds.clear();
	m_DebugHiddenPlacements.clear();
#endif
}
// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update
void CMapAssetManager::Advance_StaticBatchFrame(const f32_t fTimeDelta)
{
	// 판단 1. m_StaticBatchFrame의 멤버 elapsedTime에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_StaticBatchFrame)
	{
		return;
	}

	m_StaticBatchFrame->elapsedTime += fTimeDelta;
	++m_StaticBatchFrame->frameNumber;
	++m_StaticBatchFrame->colorProxyDiagnosticEpoch;
	m_StaticBatchFrame->colorProxySelectionCounters.fill(0u);

	if (m_bStaticBatchCountersDirty)
	{
		m_iSharedStaticBatchCount = 0u;
		m_iSharedStaticPlacementCount = 0u;

		for (const auto& entry : m_StaticBatches)
		{
			// 판단 2. 저작본을 다시 로드하면 자체적으로 갱신되는 일반 배치로 교체될 수 있어 현재 공유 프레임을 사용하는 배치만 집계한다.
			if (!entry.object || entry.object->m_FrameState != m_StaticBatchFrame)
			{
				continue;
			}

			++m_iSharedStaticBatchCount;
			m_iSharedStaticPlacementCount += entry.object->m_Instances.size();
		}

		m_bStaticBatchCountersDirty = false;
	}

	if (auto* profiler = CGameInstance::Get().Get_Profiler())
	{
		profiler->Add_Counter(Engine::EProfilerCounter::MapPlacements, m_iSharedStaticPlacementCount);
		profiler->Add_Counter(Engine::EProfilerCounter::MapBatchCount, m_iSharedStaticBatchCount);

		// 판단 3. 보유량은 숫자만 읽는다. 기본 카메라의 batch/instance 순회나 할당을 추가하지 않는다.
		if (m_ColorProxyPreparation)
		{
			const auto& prepared = *m_ColorProxyPreparation;
			profiler->Set_Counter(
				Engine::EProfilerCounter::MapLowGeometryLeaseActive,
				(m_StaticBatchFrame->colorProxyEnabled ||
				 m_StaticBatchFrame->meshLodPreviewMode >= Engine::MESH_LOD_PREVIEW_MODE::HALF)
					? 1u
					: 0u);
			profiler->Set_Counter(
				Engine::EProfilerCounter::MapLowGeometryUnsupportedBatches,
				prepared.unsupportedBatches);
			profiler->Set_Counter(Engine::EProfilerCounter::MapLowGeometrySupportedBatches, prepared.supportedBatches);
			profiler->Set_Counter(Engine::EProfilerCounter::MapLowGeometryPreparedBatches, prepared.preparedBatches);
			profiler->Set_Counter(
				Engine::EProfilerCounter::MapLowGeometryPreparationRejectedBatches,
				prepared.rejectedBatches);
			profiler->Set_Counter(
				Engine::EProfilerCounter::MapLowGeometryPreparationFailedBatches,
				prepared.failedBatches);
			profiler->Set_Counter(
				Engine::EProfilerCounter::MapLowGeometryPreparationReportFailures,
				(!prepared.indexError.empty() ? 1u : 0u) + (!prepared.stagingError.empty() ? 1u : 0u) +
					prepared.droppedFailures);
		}
	}
}

vector<MAP_RUNTIME_PLACED_ENTRY>& CMapAssetManager::Get_MutablePlacements()
{
	return m_Placements;
}

// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
// 입력 catalog로 임시 결과 stagedRecords를 구성한다. 검증에 성공했을 때 완성한 값을 outRecords로 옮긴다.
bool_t CMapAssetManager::Read_Placements(
	const CMapAssetCatalog& catalog, vector<MAP_PLACEMENT_RECORD>& outRecords, string& outStatus)
{
	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!catalog.Is_Ready())
	{
		outStatus = "Map catalog is not ready";
		return false;
	}

	vector<MAP_PLACEMENT_RECORD> stagedRecords;

	if (!catalog.Is_Sharded())
	{
		if (!CMapPlacementDocument::Read(catalog.Get_PlacementPath(), catalog, stagedRecords, outStatus))
		{
			return false;
		}
	}
	else
	{
		size_t declaredTotal = {};

		for (const MAP_ASSET_SHARD& shard : catalog.Get_Shards())
		{
			if (declaredTotal > (numeric_limits<size_t>::max)() - shard.placementCount)
			{
				outStatus = "Shard placement count overflow";
				return false;
			}

			declaredTotal += shard.placementCount;
		}

		stagedRecords.reserve(declaredTotal);
		unordered_set<uint64_t> runtimeIds;
		unordered_set<string> sourceIds;
		runtimeIds.reserve(declaredTotal);
		sourceIds.reserve(declaredTotal);

		// 판단 2. stagedRecords에 넣을 값은 catalog.Get_Shards()의 각 항목에서 가져온다.
		for (const MAP_ASSET_SHARD& shard : catalog.Get_Shards())
		{
			error_code placementError;

			if (!std::filesystem::is_regular_file(shard.placementPath, placementError))
			{
				outStatus = "Shard placement file is missing: " + shard.shardId;
				return false;
			}

			vector<MAP_PLACEMENT_RECORD> shardDocument;

			if (!CMapPlacementDocument::Read(shard.placementPath, catalog, shardDocument, outStatus))
			{
				outStatus = "Shard " + shard.shardId + " failed: " + outStatus;
				return false;
			}

			if (shardDocument.size() != shard.placementCount)
			{
				outStatus = "Shard placement count mismatch: " + shard.shardId;
				return false;
			}

			// 판단 2-1. stagedRecords에 넣을 값은 shardDocument의 각 항목에서 가져온다.
			for (MAP_PLACEMENT_RECORD& record : shardDocument)
			{
				// 판단 2-1-1. runtimeIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (!runtimeIds.insert(record.placementId).second || !sourceIds.insert(record.sourcePlacementId).second)
				{
					outStatus = "Duplicate placement ID across shards: " + shard.shardId;
					return false;
				}

				stagedRecords.push_back(std::move(record));
			}
		}
	}

	outRecords = std::move(stagedRecords);
	outStatus = "Placement document ready";

	return true;
}
// 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
// records에서 제거 조건을 만족한 항목을 골라 컨테이너 끝까지 정리한다.
void CMapAssetManager::Apply_LoadScope(
	const CMapAssetCatalog& catalog, const MAP_LOAD_SCOPE& loadScope, vector<MAP_PLACEMENT_RECORD>& records)
{
	if (!loadScope.isEnabled)
	{
		return;
	}

	// 판단 1. 제외 그룹이 배경 예외보다 우선한다. 남기는 배치의 원래 순서는 유지한다.
	auto next = records.begin();

	for (auto it = records.begin(); it != records.end(); ++it)
	{
		const MAP_ASSET_ENTRY* pAsset = catalog.Find(it->assetId);

		if (pAsset && !loadScope.excludedAssetGroupId.empty() && pAsset->groupId == loadScope.excludedAssetGroupId)
		{
			continue;
		}

		const bool_t keepBackground = pAsset && loadScope.includeBackground &&
									  pAsset->renderProfile.renderMode == MAP_ASSET_RENDER_MODE::BACKGROUND;

		if (!loadScope.Contains(it->position) && !keepBackground)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	records.erase(next, records.end());
}

// 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
// 준비 작업이 취소되거나 대체될 때 해당 Area의 사본만 폐기한다.
void CMapAssetManager::Discard_LoadStage(const string& areaId)
{
	scoped_lock lock{m_LoadStageMutex};

	m_LoadStages.erase(areaId);
}

// 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
// Area ID·활성 로드 범위·배치 기록이 갖춰졌을 때만 잠금을 잡고 범위·카탈로그·배치 목록을 해당 Area의 준비 캐시에 저장한다.
void CMapAssetManager::Cache_LoadStage(
	const string& areaId,
	const MAP_LOAD_SCOPE& loadScope,
	const CMapAssetCatalog& catalog,
	const vector<MAP_PLACEMENT_RECORD>& records)
{
	// 판단 1. insert_or_assign 호출에 필요한 areaId의 조건을 먼저 확인한다. areaId.empty() || !loadScope.isEnabled ||
	// records.empty()인 경우에는 이 호출을 끝낸다.
	if (areaId.empty() || !loadScope.isEnabled || records.empty())
	{
		return;
	}

	scoped_lock lock{m_LoadStageMutex};

	m_LoadStages.insert_or_assign(areaId, MAP_LOAD_STAGE{loadScope, catalog, records});
}

// 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Prepare_AreaLoad
// areaId를 키로 m_LoadStages에서 대응 항목을 찾는다.
bool_t CMapAssetManager::Try_GetCachedLoadStage(
	const string& areaId,
	const MAP_LOAD_SCOPE& loadScope,
	CMapAssetCatalog& outCatalog,
	vector<MAP_PLACEMENT_RECORD>& outRecords)
{
	if (!loadScope.isEnabled)
	{
		return false;
	}

	scoped_lock lock{m_LoadStageMutex};
	const auto iter = m_LoadStages.find(areaId);

	// 판단 1. m_LoadStages의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (iter == m_LoadStages.end() || !Is_SameLoadScope(iter->second.loadScope, loadScope))
	{
		return false;
	}

	outCatalog = iter->second.catalog;
	outRecords = iter->second.records;

	return true;
}

// 호출 위치 · CMapAssetManager::Try_GetCachedLoadStage
// isEnabled, includeBackground, minimumX, minimumZ 등의 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
bool_t CMapAssetManager::Is_SameLoadScope(const MAP_LOAD_SCOPE& left, const MAP_LOAD_SCOPE& right)
{
	return left.isEnabled == right.isEnabled && left.includeBackground == right.includeBackground &&
		   left.minimumX == right.minimumX && left.minimumZ == right.minimumZ && left.maximumX == right.maximumX &&
		   left.maximumZ == right.maximumZ && left.excludedAssetGroupId == right.excludedAssetGroupId &&
		   left.frustumCulling.bypass == right.frustumCulling.bypass &&
		   left.frustumCulling.diagnostics == right.frustumCulling.diagnostics &&
		   left.frustumCulling.baseMargin == right.frustumCulling.baseMargin &&
		   left.frustumCulling.largeObjectRadiusThreshold == right.frustumCulling.largeObjectRadiusThreshold &&
		   left.frustumCulling.largeObjectAbsoluteMargin == right.frustumCulling.largeObjectAbsoluteMargin &&
		   left.frustumCulling.largeObjectRelativeMargin == right.frustumCulling.largeObjectRelativeMargin &&
		   left.frustumCulling.rejectHysteresisFrames == right.frustumCulling.rejectHysteresisFrames;
}
// 대표 호출 위치 · CMapAssetManager::Build_StaticInstance
// value.x, value.y, value.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool_t CMapAssetManager::Is_FiniteVector(const float3_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}
CMapAssetManager::~CMapAssetManager()
{
	Clear();
}

NS_END
