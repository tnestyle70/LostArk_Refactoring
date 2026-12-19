// Area 시퀀스와 배치 대상을 준비하고 재생 시각에 따라 월드 트랙을 적용하며 중지·복원을 처리한다.

#include "WorldSequencePlayer.h"
#include "Client_StdDefines.h"
#include "WorldSequenceDocument.h"
#include "RuntimeDocument.h"
#include "WorldSequenceObject.h"
#include "DeployPropObject.h"
#include "EffectV2_Catalog.h"
#include "GameInstance.h"
#include "MapAssetObject.h"
#include "Model.h"
#include "Profiler.h"
#include <ranges>

using namespace Engine;

NS_BEGIN(WorldSequencePlayerDetail)

// WorldSequencePlayer.cpp의 CWorldSequencePlayer::Prepare_AreaLoad에서 areaId·levelIndex 필드에 값을 기록한다.
// WorldSequencePlayer.cpp의 CWorldSequencePlayer::Load_PreparedArea에서 deploy·placements 값을 읽는다.
struct PREPARED_WORLD_SEQUENCE_AREA final
{
	uint32_t levelIndex = ETOUI(LEVEL::END);
	string areaId;
	string status;
	bool_t ready = false;
	CWorldSequenceDocument document;
	WORLD_SEQUENCE_PLACEMENT_MAP placements;
	WORLD_SEQUENCE_DEPLOY_MAP deploy;
	unordered_map<string, shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>> effectSnapshots;
};
mutex g_PreparedAreaMutex;
unique_ptr<PREPARED_WORLD_SEQUENCE_AREA> g_PreparedArea;

// 취소된 준비 결과를 게시하지 않는다.
static bool Is_AreaLoadCancelled(const std::atomic_bool* cancellation, string& status)
{
	// 판단 1. 사용자 취소와 선택 자료의 준비 실패는 다음 단계에서 구분한다.
	if (!cancellation || !cancellation->load(std::memory_order_acquire))
	{
		return false;
	}

	status = "World sequence preparation cancelled";

	return true;
}

static bool Fail_AreaLoad(
	unique_ptr<PREPARED_WORLD_SEQUENCE_AREA>& staged,
	const std::atomic_bool* cancellation,
	string& status,
	string reason)
{
	status = std::move(reason);

	if (Is_AreaLoadCancelled(cancellation, status))
	{
		return false;
	}

	staged->status = status;
	scoped_lock lock(g_PreparedAreaMutex);
	g_PreparedArea = std::move(staged);

	return false;
}

static bool Shares_PlacedTarget(const WORLD_SEQUENCE_INSTANCE& previous, const WORLD_SEQUENCE_INSTANCE& next)
{
	// 판단 1. 배치 대상은 동시에 두 인스턴스에 넘기지 않는다. 개별 복제하는 오브젝트 리소스는 예외다.
	for (const auto& binding : next.bindings)
	{
		if (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
		{
			continue;
		}

		for (const auto& old : previous.bindings)
		{
			if (old.targetKind == binding.targetKind && old.targetId == binding.targetId)
			{
				return true;
			}
		}
	}

	return false;
}

// 대표 호출 위치 · CWorldSequencePlayer::Sample_Track
// value가 유한하지 않은 경우 0을 반환한다.
f32_t Clamp01(const f32_t value)
{
	// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(value))
	{
		return 0.f;
	}

	return value < 0.f ? 0.f : (value > 1.f ? 1.f : value);
}

// WorldSequencePlayer.cpp의 Resolve_ObjectMotion에서 emissionMotionId·emissionRate 필드에 값을 기록한다.
// WorldSequencePlayer.cpp의 CWorldSequencePlayer::Apply_Instance에서 finished·localMs 값을 읽는다.
struct OBJECT_MOTION_SAMPLE
{
	const WORLD_SEQUENCE_TEMPLATE* sequence = nullptr;
	f32_t localMs = 0.f;
	bool_t visible = false;
	bool_t finished = false;
	bool_t pending = false;
	bool_t holdFinalPose = false;
	f32_t emissionStartMs = 0.f;
	f32_t emissionRate = 1.f;
	string emissionMotionId;
};

// 대표 호출 위치 · CWorldSequencePlayer::Apply_Instance
// 시퀀스의 바인딩 수와 대상 종류를 확인해 단일 오브젝트에 적용되는 모션인지 구분한다.
bool_t Is_SingleObjectMotion(const WORLD_SEQUENCE_INSTANCE& instance)
{
	return instance.bindings.size() == 1u &&
		   instance.bindings.front().targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE;
}

// 탐색할 때마다 원래 시계를 기준으로 위치를 다시 계산해 NEXT 전환마다 시간이나 자세 오차가 누적되지 않게 한다.
// 호출 위치 · CWorldSequencePlayer::Apply_Instance (speed에 active.playbackSpeed 전달)
bool_t Resolve_ObjectMotion(
	const CWorldSequenceDocument& document,
	const string& initialId,
	f32_t elapsedMs,
	const f32_t speed,
	OBJECT_MOTION_SAMPLE& sample)
{
	const f32_t originalElapsedMs = elapsedMs;
	const auto* motion = document.Find_Instance(initialId);
	const WORLD_SEQUENCE_TEMPLATE* previousSequence = nullptr;

	for (uint32_t depth = 0; depth <= 32u; ++depth)
	{
		// 판단 1. motion의 멤버 templateId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!motion || !motion->enabled || !Is_SingleObjectMotion(*motion))
		{
			return false;
		}

		const auto* sequence = document.Find_Template(motion->templateId);

		if (!sequence || sequence->durationMs == 0u)
		{
			return false;
		}

		const f32_t rate = motion->playbackSpeed * speed;

		// 판단 2. rate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(rate) || rate <= 0.f)
		{
			return false;
		}

		const f32_t delayed = elapsedMs - motion->startDelayMs;
		const f32_t raw = (std::max)(0.f, delayed) * rate;
		const f32_t duration = static_cast<f32_t>(motion->CycleSpanMs(*sequence));

		if (!std::isfinite(raw))
		{
			return false;
		}

		if (delayed < 0.f && previousSequence)
		{
			sample.sequence = previousSequence;
			sample.localMs = static_cast<f32_t>(previousSequence->durationMs);
			sample.visible = true;
			sample.holdFinalPose = true;
			return true;
		}

		sample.emissionStartMs = originalElapsedMs - elapsedMs + motion->startDelayMs;
		sample.emissionRate = rate;
		sample.emissionMotionId = motion->instanceId;

		if (motion->motionEnd == WORLD_SEQUENCE_MOTION_END::LOOP)
		{
			sample.emissionStartMs += std::floor(raw / duration) * duration / rate;
		}

		if (motion->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT && raw >= duration)
		{
			elapsedMs -= motion->startDelayMs + duration / rate;
			previousSequence = sequence;
			motion = document.Find_Instance(motion->nextMotionId);
			continue;
		}

		sample.sequence = sequence;
		sample.localMs =
			motion->motionEnd == WORLD_SEQUENCE_MOTION_END::LOOP ? std::fmod(raw, duration) : (std::min)(raw, duration);
		sample.finished = motion->motionEnd == WORLD_SEQUENCE_MOTION_END::STOP && raw >= sequence->PresentationSpanMs();
		sample.visible = delayed >= 0.f && (motion->motionEnd != WORLD_SEQUENCE_MOTION_END::STOP || raw < duration);
		sample.pending = delayed < 0.f;
		sample.holdFinalPose = motion->motionEnd == WORLD_SEQUENCE_MOTION_END::HOLD;
		return true;
	}

	return false;
}

/* 공유 정적 배치로 그리는 오브젝트도 저작 배율을 갖는다.
	   배치 표시 방식에 관계없이 같은 배율을 돌려준다. */
// 대표 호출 위치 · CWorldSequencePlayer::Load_Area
WORLD_SEQUENCE_PLACEMENT_MAP Collect_Placements(
	const CMapAssetCatalog& catalog, const vector<MAP_RUNTIME_PLACED_ENTRY>& placements)
{
	WORLD_SEQUENCE_PLACEMENT_MAP result;
	result.reserve(placements.size());

	// 판단 1. placements에는 개별 적용 대상이 들어 있다. emplace 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const MAP_RUNTIME_PLACED_ENTRY& placement : placements)
	{
		/* 배경 배치는 하늘 패스에서 그리며 개별 배치 변환을
			   조작할 수 없어 시퀀스 대상으로 허용하지 않는다.
			   Map Tool의 허용 기준과 같다. */
		const MAP_ASSET_ENTRY* asset = catalog.Find(placement.record.assetId);
		const bool_t supported =
			nullptr != asset && MAP_ASSET_RENDER_MODE::BACKGROUND != asset->renderProfile.renderMode;

		result.emplace(
			placement.record.placementId,
			WORLD_SEQUENCE_PLACEMENT_INFO{placement.record.signedScale, supported});
	}

	return result;
}

// 대표 호출 위치 · CWorldSequencePlayer::Load_Area
// 런타임 배치 ID를 키로 배치 소품의 애니메이션 정보를 모아 월드 시퀀스에서 조회할 표를 만든다.
WORLD_SEQUENCE_DEPLOY_MAP Collect_DeployPlacements(const CDeployPropRuntime& deployRuntime)
{
	WORLD_SEQUENCE_DEPLOY_MAP result;
	result.reserve(deployRuntime.Get_Entries().size());

	// 판단 1. info.animationClips에 넣을 값은 deployRuntime.Get_Entries()의 각 항목에서 가져온다.
	for (const DEPLOY_RUNTIME_ENTRY& entry : deployRuntime.Get_Entries())
	{
		WORLD_SEQUENCE_DEPLOY_INFO info;

		if (nullptr != entry.object && !entry.object->Is_StaticDeployModel())
		{
			// 판단 1-1. info.animationClips에 넣을 값은 entry.object->Get_AnimationClips()의 각 항목에서 가져온다.
			for (const DEPLOY_PROP_ANIMATION_CLIP& clip : entry.object->Get_AnimationClips())
			{
				if (!clip.name.empty())
				{
					info.animationClips.push_back(clip.name);
				}
			}

			info.animationTargetSupported = !info.animationClips.empty();
		}

		result.emplace(entry.placement.runtimePlacementId, std::move(info));
	}

	return result;
}

NS_END

using namespace WorldSequencePlayerDetail;

NS_BEGIN(Client)

bool_t CWorldSequencePlayer::Load_Area(const string& areaId, const TARGET_SET& targets)
{
	if (areaId.empty() || !targets.Is_Complete())
	{
		m_Status = "World sequence area or target set is empty";
		return false;
	}

	const std::filesystem::path path =
		CMapAssetCatalog::Get_MapDataRoot() / (std::filesystem::path(areaId).wstring() + L".worldsequences.json");

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!std::filesystem::is_regular_file(CRuntimeDocument::Get_MapLayerPath(path)))
	{
		/* Area에 아직 저작한 시퀀스가 없을 수 있다. 임의로 문서를 만들지
		   않고 이 사실을 알려 호출부가 진입 가능 여부를 정하게 한다. */
		m_Status = "World sequence runtime document is absent";
		return false;
	}

	/* 게시 문서를 이 레벨이 생성한 실제 대상과 대조한다.
	   로드되지 않은 배치 ID를 참조하면 재생 도중이
	   아니라 승인 단계에서 거절한다. */
	string status;
	CWorldSequenceDocument staged;

	if (!staged.Load_Runtime(
			path,
			areaId,
			Collect_Placements(*targets.pCatalog, *targets.pPlacements),
			Collect_DeployPlacements(*targets.pDeployRuntime),
			status))
	{
		m_Status = "World sequence load failed: " + status;
		return false;
	}

	Stop_All(targets, true);
	Clear_PreparedObjects();
	m_ObjectModels.clear();

	// Area의 개별 이펙트는 시퀀스 트랙과 별도로 로더가 준비하는 서버 이펙트다.
	// 같은 Area를 갱신할 때 불변 CPU 스냅샷을 보존한다.
	const bool sameArea = m_Document.Get_AreaId() == areaId;
	auto snapshot = m_EffectSnapshots.begin();

	while (snapshot != m_EffectSnapshots.end())
	{
		if (sameArea && snapshot->first.starts_with("AREA_LEAF:"))
		{
			++snapshot;
		}
		else
		{
			snapshot = m_EffectSnapshots.erase(snapshot);
		}
	}

	m_Document = std::move(staged);
	m_Status = "World sequence loaded: " + std::to_string(m_Document.Get_Instances().size()) + " instances";

	return true;
}

// 호출 위치 · CLoader::Ready_For_CharacterSelect(Loader.cpp)
bool_t CWorldSequencePlayer::Prepare_AreaLoad(
	const uint32_t levelIndex,
	const string& areaId,
	const MAP_LOAD_SCOPE& loadScope,
	string& status,
	const atomic_bool* cancellation)
{
	// CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "WorldSequence.PrepareArea");
	// 소비되지 않은 이전 문서의 해제도 로더 작업 스레드에서 수행한다.
	{
		scoped_lock lock(g_PreparedAreaMutex);
		g_PreparedArea.reset();
	}

	if (Is_AreaLoadCancelled(cancellation, status))
	{
		return false;
	}

	auto staged = std::make_unique<PREPARED_WORLD_SEQUENCE_AREA>();
	staged->levelIndex = levelIndex;
	staged->areaId = areaId;

	if (levelIndex >= ETOUI(LEVEL::END) || areaId.empty())
	{
		return Fail_AreaLoad(staged, cancellation, status, "World sequence preparation Area or level is invalid");
	}

	const auto mapRoot = CMapAssetCatalog::Get_MapDataRoot();
	const auto path = mapRoot / (std::filesystem::path(areaId).wstring() + L".worldsequences.json");
	error_code fileError;
	const auto binaryPath = CRuntimeDocument::Get_MapLayerPath(path);

	if (!std::filesystem::exists(binaryPath, fileError))
	{
		return Fail_AreaLoad(
			staged,
			cancellation,
			status,
			fileError ? "Could not inspect world sequence runtime document"
					  : "World sequence runtime document is absent (optional presentation)");
	}

	if (!std::filesystem::is_regular_file(binaryPath, fileError) || fileError)
	{
		return Fail_AreaLoad(staged, cancellation, status, "World sequence runtime document is not a regular file");
	}

	{
		// CProfilerScope targetsScope(CGameInstance::Get().Get_Profiler(), "WorldSequence.CollectLoadTargets");
		CMapAssetCatalog catalog;
		vector<MAP_PLACEMENT_RECORD> records;

		if (!CMapAssetManager::Try_GetCachedLoadStage(areaId, loadScope, catalog, records))
		{
			return Fail_AreaLoad(
				staged,
				cancellation,
				status,
				"World sequence preparation requires the Loader map stage");
		}

		staged->placements.reserve(records.size());

		for (const auto& record : records)
		{
			const auto* asset = catalog.Find(record.assetId);
			staged->placements.emplace(
				record.placementId,
				WORLD_SEQUENCE_PLACEMENT_INFO{
					record.signedScale,
					asset && asset->renderProfile.renderMode != MAP_ASSET_RENDER_MODE::BACKGROUND});
		}

		if (Is_AreaLoadCancelled(cancellation, status))
		{
			return false;
		}

		// Deploy는 선택 Area 레이어다. 파일 쌍이 모두 없으면 대상이 없는
		// 상태로 허용하고 일부만 있거나 손상됐으면 실패한다. 레이어가 없는데
		// DEPLOY_PLACEMENT를 바인딩한 문서는 검증에서 거부한다.
		const auto areaPath = std::filesystem::path(areaId).wstring();
		const bool hasDeployCatalog = std::filesystem::exists(mapRoot / (areaPath + L".deployassets"), fileError);

		if (fileError)
		{
			return Fail_AreaLoad(staged, cancellation, status, "Could not inspect world sequence Deploy catalog");
		}

		const bool hasDeployPlacements =
			std::filesystem::exists(mapRoot / (areaPath + L".deployplacements"), fileError);

		if (fileError)
		{
			return Fail_AreaLoad(staged, cancellation, status, "Could not inspect world sequence Deploy placements");
		}

		if (hasDeployCatalog != hasDeployPlacements)
		{
			return Fail_AreaLoad(
				staged,
				cancellation,
				status,
				"World sequence Deploy layer is incomplete: catalog and placements must both exist");
		}

		if (hasDeployCatalog)
		{
			CDeployPropCatalog deployCatalog;

			if (!deployCatalog.Load_Default(areaId))
			{
				return Fail_AreaLoad(staged, cancellation, status, deployCatalog.Get_Status());
			}

			unordered_map<string, WORLD_SEQUENCE_DEPLOY_INFO> assetClips;

			// 판단 1. info.animationClips에 넣을 값은 deployCatalog.Get_Assets()의 각 항목에서 가져온다.
			for (const auto& asset : deployCatalog.Get_Assets())
			{
				if (Is_AreaLoadCancelled(cancellation, status))
				{
					return false;
				}

				WORLD_SEQUENCE_DEPLOY_INFO info;

				// 판단 1-1. DEPLOY_PROP_MODEL_KIND::ANIM 상태에 들어온 경우의 동작은 Clone_Prototype 호출로 처리한다.
				if (asset.kind == DEPLOY_PROP_MODEL_KIND::ANIM)
				{
					// Clone은 메시·재질 리소스를 공유한다. 여기서는 실제 월드 오브젝트나
					// 컨텍스트 명령을 생성하지 않고 변경되지 않는 클립 메타데이터만 읽는다.
					const auto model = std::dynamic_pointer_cast<CModel>(
						CGameInstance::Get().Clone_Prototype(levelIndex, asset.intactPrototypeTag));

					// 판단 1-1-1. model의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
					if (!model)
					{
						return Fail_AreaLoad(
							staged,
							cancellation,
							status,
							"World sequence Deploy model is not prepared: " + asset.id);
					}

					info.animationClips.reserve(model->Get_NumAnimations());

					for (uint32_t index = 0u; index < model->Get_NumAnimations(); ++index)
					{
						const char_t* name = model->Get_AnimationName(index);
						f32_t position = 0.f, duration = 0.f;
						const f32_t rate = model->Get_AnimationTickPerSecond(index);

						// CDeployPropObject::Get_AnimationClips()와 같은 기준으로 클립을 승인한다.
						if (name && name[0] && model->Get_AnimationProgress(index, position, duration) &&
							std::isfinite(duration) && duration >= 0.f && std::isfinite(rate) && rate > 0.f)
						{
							info.animationClips.emplace_back(name);
						}
					}

					info.animationTargetSupported = !info.animationClips.empty();
				}

				assetClips.emplace(asset.id, std::move(info));
			}

			staged->deploy.reserve(deployCatalog.Get_Placements().size());

			for (const auto& placement : deployCatalog.Get_Placements())
			{
				const auto found = assetClips.find(placement.assetId);

				if (found == assetClips.end())
				{
					return Fail_AreaLoad(
						staged,
						cancellation,
						status,
						"World sequence Deploy asset metadata is missing");
				}

				staged->deploy.emplace(placement.runtimePlacementId, found->second);
			}
		}
	}

	if (Is_AreaLoadCancelled(cancellation, status))
	{
		return false;
	}

	if (!staged->document.Load_Runtime(path, areaId, staged->placements, staged->deploy, status))
	{
		return Fail_AreaLoad(staged, cancellation, status, "World sequence load failed: " + status);
	}

	if (Is_AreaLoadCancelled(cancellation, status))
	{
		return false;
	}

	if (levelIndex == ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		// 원본 공의 개별 이펙트는 서버가 작동시키므로 시퀀스 트랙 밖에
		// 있다. 같은 로더 작업 스레드에서 파싱하고 Area와 함께 적용한다.
		static constexpr const char* smokeLeaves[] = {
			"boss.kouku.ball.smoke.red_1",
			"boss.kouku.ball.smoke.blue_1",
			"boss.kouku.ball.smoke.yellow_1"};

		for (const char* leaf : smokeLeaves)
		{
			if (Is_AreaLoadCancelled(cancellation, status))
			{
				return false;
			}

			shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> snapshot;

			if (!CEffectV2Catalog::Get().Load_ResourceSnapshot(EFFECT_V2_RESOURCE_KIND::LEAF, leaf, snapshot, status))
			{
				return Fail_AreaLoad(
					staged,
					cancellation,
					status,
					"World sequence Area effect preparation failed: " + string(leaf) + " / " + status);
			}

			// AREA_LEAF는 CPU 전용 스냅샷을 보관한다. Object 트랙의
			// LEAF/GROUP 항목은 기존처럼 GPU 사전 준비까지 끝났음을 뜻한다.
			staged->effectSnapshots.emplace("AREA_LEAF:" + string(leaf), std::move(snapshot));
		}
	}

	if (Is_AreaLoadCancelled(cancellation, status))
	{
		return false;
	}

	staged->ready = true;
	staged->status =
		"World sequence prepared: " + std::to_string(staged->document.Get_Instances().size()) + " instances";
	status = staged->status;
	{
		scoped_lock lock(g_PreparedAreaMutex);
		g_PreparedArea = std::move(staged);
	}
	return true;
}

bool_t CWorldSequencePlayer::Load_PreparedArea(const string& areaId, const TARGET_SET& targets)
{
	// CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "WorldSequence.CommitPrepared");
	if (areaId.empty() || !targets.Is_Complete())
	{
		m_Status = "World sequence Area or target set is empty";
		return false;
	}

	unique_ptr<PREPARED_WORLD_SEQUENCE_AREA> staged;
	{
		scoped_lock lock(g_PreparedAreaMutex);

		if (!g_PreparedArea || g_PreparedArea->areaId != areaId || g_PreparedArea->levelIndex != targets.levelIndex)
		{
			m_Status = "World sequence Loader stage is unavailable; existing presentation preserved";
			return false;
		}

		staged = std::move(g_PreparedArea);
	}

	if (!staged->ready)
	{
		m_Status = staged->status;
		return false;
	}

	// 검증한 문서를 승인된 실제 대상에 바인딩한다. 간단한 메타데이터
	// 일치만 비교하며 파일 읽기·파싱·키 검증을 반복하지 않는다.
	const auto placements = Collect_Placements(*targets.pCatalog, *targets.pPlacements);
	const auto deploy = Collect_DeployPlacements(*targets.pDeployRuntime);
	bool_t match = placements.size() == staged->placements.size() && deploy.size() == staged->deploy.size();

	for (const auto& [id, value] : placements)
	{
		const auto found = staged->placements.find(id);

		// 판단 1. staged->placements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (found == staged->placements.end() ||
			found->second.sequenceTargetSupported != value.sequenceTargetSupported ||
			found->second.signedScale.x != value.signedScale.x || found->second.signedScale.y != value.signedScale.y ||
			found->second.signedScale.z != value.signedScale.z)
		{
			match = false;
			break;
		}
	}

	for (const auto& [id, value] : deploy)
	{
		const auto found = staged->deploy.find(id);

		if (found == staged->deploy.end() || found->second.animationTargetSupported != value.animationTargetSupported ||
			found->second.animationClips != value.animationClips)
		{
			match = false;
			break;
		}
	}

	if (!match)
	{
		m_Status = "World sequence Loader targets changed before activation; existing presentation preserved";
		return false;
	}

	Stop_All(targets, true);
	Clear_PreparedObjects();
	m_ObjectModels.clear();
	m_EffectSnapshots = std::move(staged->effectSnapshots);
	m_Document = std::move(staged->document);
	m_Status = "Committed " + staged->status;

	return true;
}

// 호출 위치 · CLevel_Loading::Advance_TargetEffectPreparation(Level_Loading.cpp)
bool_t CWorldSequencePlayer::Try_CollectPreparedAreaV1EffectTargets(
	const uint32_t levelIndex, const string& areaId, vector<string>& outTargets)
{
	scoped_lock lock(g_PreparedAreaMutex);
	outTargets.clear();

	// 판단 1. g_PreparedArea의 멤버 ready에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!g_PreparedArea || g_PreparedArea->levelIndex != levelIndex || g_PreparedArea->areaId != areaId)
	{
		return false; // 로더가 불변 Area 준비 결과를 아직 게시하지 않았다.
	}

	if (!g_PreparedArea->ready)
	{
		return true; // 선택 시퀀스 준비가 실패해도 일반 표현은 유지한다.
	}

	// 판단 2. outTargets에 넣을 값은 g_PreparedArea->document.Get_Templates()의 각 항목에서 가져온다.
	for (const auto& sequence : g_PreparedArea->document.Get_Templates())
	{
		// 판단 2-1. outTargets에 넣을 값은 sequence.effectTracks의 각 항목에서 가져온다.
		for (const auto& effect : sequence.effectTracks)
		{
			if (effect.resourceKind == "V1_EFFECT")
			{
				outTargets.push_back(effect.resourceId);
			}
		}
	}

	std::sort(outTargets.begin(), outTargets.end());
	outTargets.erase(std::unique(outTargets.begin(), outTargets.end()), outTargets.end());

	return true;
}

shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> CWorldSequencePlayer::Find_PreparedLeafSnapshot(const string& leafId) const
{
	const auto found = m_EffectSnapshots.find("AREA_LEAF:" + leafId);

	return found == m_EffectSnapshots.end() ? nullptr : found->second;
}

void CWorldSequencePlayer::Collect_Subtitles(vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE>& out) const
{
	for (const auto* instances : {&m_Active, &m_Held})
	{
		for (const auto& active : *instances)
		{
			if (!active.hasSubtitleSample)
			{
				continue;
			}

			const auto* sequence = m_Document.Find_Template(active.sampledSubtitleTemplateId);

			// 판단 1. sequence의 멤버 subtitleTracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (!sequence)
			{
				continue;
			}

			for (const auto& row : sequence->subtitleTracks)
			{
				if (active.sampledSubtitleLocalMs < row.startMs ||
					active.sampledSubtitleLocalMs >= double(row.startMs) + row.durationMs)
				{
					continue;
				}

				WORLD_SEQUENCE_SUBTITLE_SAMPLE sample{active.instanceId, row.subtitleTrackId, row.text, row.position};

				if (row.position == "BALLOON")
				{
					const OBJECT_INSTANCE* found = nullptr;

					for (const auto& object : active.objects)
					{
						if (object.slotId == row.slotId && object.emissionIndex == 0u && object.object &&
							object.object->Is_Visible())
						{
							found = &object;
							break;
						}
					}

					if (!found)
					{
						continue;
					}

					const auto& model = found->object->Get_Model();

					// 판단 2. model의 멤버 Get_LocalBoundsMin에 접근하기 전에 참조할 대상이 있는지 확인한다.
					if (!model || !model->Has_LocalBounds())
					{
						continue;
					}

					const auto low = model->Get_LocalBoundsMin(), high = model->Get_LocalBoundsMax();
					const auto world = DirectX::XMLoadFloat4x4(&found->object->Get_SampledWorld());
					float3_t lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
					bool finite = true;

					for (unsigned corner = 0u; corner < 8u; ++corner)
					{
						float3_t point;
						DirectX::XMStoreFloat3(
							&point,
							DirectX::XMVector3TransformCoord(
								DirectX::XMVectorSet(
									corner & 1u ? high.x : low.x,
									corner & 2u ? high.y : low.y,
									corner & 4u ? high.z : low.z,
									1.f),
								world));
						finite = finite && std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
						lo.x = (std::min)(lo.x, point.x);
						lo.y = (std::min)(lo.y, point.y);
						lo.z = (std::min)(lo.z, point.z);
						hi.x = (std::max)(hi.x, point.x);
						hi.y = (std::max)(hi.y, point.y);
						hi.z = (std::max)(hi.z, point.z);
					}

					if (!finite)
					{
						continue;
					}

					// 원본 말풍선은 이 배우에 연결한다. 화면 여백과
					// 말풍선 스타일은 기존 UI 렌더러가 담당한다.
					sample.worldPosition = {(lo.x + hi.x) * .5f, hi.y, (lo.z + hi.z) * .5f};
				}

				out.push_back(std::move(sample));
			}
		}
	}
}

// m_Active, m_Held, m_ObjectModels를 비우고 m_HasExternalSoundClock 값을 false로 되돌린다.
void CWorldSequencePlayer::Clear()
{
	Stop_RetiredSounds();

	// 판단 1. m_Active에는 개별 적용 대상이 들어 있다. Release_Objects 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (auto& active : m_Active)
	{
		Release_Objects(active);
	}

	m_Active.clear();

	for (auto& held : m_Held)
	{
		Release_Objects(held);
	}

	m_Held.clear();
	Clear_PreparedObjects();
	m_ObjectModels.clear();
	m_EffectSnapshots.clear();
	m_EffectPreviews.clear();
	m_EffectSelection.reset();
	m_HasExternalSoundClock = false;
	m_ExternalSoundClockRate = 1.f;
	m_ExternalSoundElapsedMs = 0.f;
	m_SourceToSoundTime = {};
	m_ModelCache.clear();
	m_Document.Reset_Empty({});
	m_Status.clear();
}

// 직접 호출 · CClassSelectionPresentation::Start_Phase(ClassSelectionPresentation.cpp)
bool_t CWorldSequencePlayer::Play(
	const string& instanceId,
	const TARGET_SET& targets,
	const f32_t playbackSpeed,
	const float3_t& positionOffset,
	const uint32_t durationMs,
	const optional<OBJECT_PLACEMENT>& placement)
{
	// 판단 1. playbackSpeed가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Is_Ready() || !targets.Is_Complete() || !std::isfinite(playbackSpeed) || playbackSpeed <= 0.f ||
		!std::isfinite(positionOffset.x) || !std::isfinite(positionOffset.y) || !std::isfinite(positionOffset.z))
	{
		m_Status = "World sequence player is not ready";
		return false;
	}

	const WORLD_SEQUENCE_INSTANCE* instance = m_Document.Find_Instance(instanceId);
	const WORLD_SEQUENCE_TEMPLATE* sequence =
		nullptr == instance ? nullptr : m_Document.Find_Template(instance->templateId);

	// 판단 2. instance의 멤버 bindings에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == instance || nullptr == sequence || !instance->enabled)
	{
		m_Status = "World sequence instance is unavailable: " + instanceId;
		return false;
	}

	// 판단 3. ranges::find도 instanceId를 사용하므로 먼저 Validate_ObjectPlacement의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_ObjectPlacement(instanceId, placement, m_Status))
	{
		return false;
	}

	const auto existing = ranges::find(m_Active, instanceId, &ACTIVE_INSTANCE::instanceId);

	if (m_Active.end() != existing)
	{
		for (const auto& sound : existing->sounds)
		{
			CGameInstance::Get().Stop_SoundCue(sound.handle);
		}

		existing->sounds.clear();
		existing->soundPlaybackFinished = false;
		Stop_RetiredSounds(instanceId);
		existing->durationMs = durationMs;
		existing->elapsedMs = 0.f;
		existing->playbackSpeed = playbackSpeed;
		existing->positionOffset = positionOffset;
		existing->placement = placement;
		existing->motionInstanceId.clear();
		existing->motionStartMs = 0.f;
		existing->emissionAnchors.clear();
		return true;
	}

	/* 첫 샘플 전에 연결된 각 대상의 현재 자세를 저장한다.
	   다시 재생할 때 이전 재생의 잔여 자세가 아닌 원래 배치 변환을
	   기준으로 합성한다. */
	if (!Prepare_ObjectMotionChain(*instance, targets))
	{
		return false;
	}

	// 판단 4. 새 인스턴스가 명시적으로 쓸 대상을 공유하는 소유자 중 이미 완료된 항목만 반환한다.
	for (size_t i = 0; i < m_Held.size();)
	{
		const auto* previous = m_Document.Find_Instance(m_Held[i].instanceId);
		const bool overlap =
			m_Held[i].instanceId == instanceId || (previous && Shares_PlacedTarget(*previous, *instance));

		if (!overlap)
		{
			++i;
			continue;
		}

		const auto previousId = m_Held[i].instanceId;

		Stop_Instance(previousId, targets, previousId == instanceId);
	}

	Stop_RetiredSounds(instanceId);
	ACTIVE_INSTANCE active;
	active.durationMs = durationMs;
	active.instanceId = instanceId;
	active.playbackSpeed = playbackSpeed;
	active.positionOffset = positionOffset;
	active.placement = placement;

	// 판단 5. active.deployTargets에 넣을 값은 instance->bindings의 각 항목에서 가져온다.
	for (const WORLD_SEQUENCE_BINDING& binding : instance->bindings)
	{
		if (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
		{
			continue;
		}

		uint64_t targetId = 0;

		// 판단 5-1. targets.pDeployRuntime->Find도 targetId를 사용하므로 먼저 Try_ParseTargetId의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (!Try_ParseTargetId(binding, targetId))
		{
			m_Status = "World sequence binding target is invalid: " + instanceId;
			return false;
		}

		if (WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT == binding.targetKind)
		{
			const shared_ptr<CDeployPropObject> object = targets.pDeployRuntime->Find(targetId);

			if (nullptr == Find_AnimationTrack(*sequence, binding.slotId) || nullptr == object ||
				!object->Begin_AnimationAuthoringPreview())
			{
				Release_DeployPreviews(active, targets);
				m_Status = "World sequence animated target is unavailable: " + instanceId;
				return false;
			}

			active.deployTargets.push_back(targetId);
			continue;
		}

		const MAP_RUNTIME_PLACED_ENTRY* entry = Find_Placement(*targets.pPlacements, targetId);

		if (nullptr == Find_Track(*sequence, binding.slotId) || nullptr == entry)
		{
			Release_DeployPreviews(active, targets);
			m_Status = "World sequence placement target is unavailable: " + instanceId;
			return false;
		}

		PLACEMENT_BASELINE baseline;
		baseline.placementId = targetId;
		baseline.record = entry->record;
		baseline.runtimeVisible = entry->record.visible;
		baseline.restoreRuntimeVisible = entry->record.visible;
		(void)CMapAssetManager::Try_GetRuntimeVisible(*entry, baseline.restoreRuntimeVisible);
		active.placementBaselines.push_back(std::move(baseline));
	}

	m_Active.push_back(std::move(active));
	m_Status = "World sequence started: " + instanceId;

	return true;
}

static bool Is_VectorInRange(const float3_t& value, const float minimum, const float maximum)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && value.x >= minimum &&
		   value.x <= maximum && value.y >= minimum && value.y <= maximum && value.z >= minimum && value.z <= maximum;
}

// 입력 instanceId를 m_Document.Find_Instance에 전달한다.
bool_t CWorldSequencePlayer::Validate_ObjectPlacement(
	const string& instanceId, const optional<OBJECT_PLACEMENT>& placement, string& status) const
{
	const auto* instance = m_Document.Find_Instance(instanceId);

	// 판단 1. instance의 멤버 bindings에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!instance)
	{
		status = "World sequence instance is unavailable: " + instanceId;
		return false;
	}

	if (!placement)
	{
		return true;
	}

	const auto* resource = Is_SingleObjectMotion(*instance)
							   ? m_Document.Find_ObjectResource(instance->bindings.front().targetId)
							   : nullptr;

	if (!resource || instance->anchorKind != resource->anchorKind ||
		(instance->anchorKind != "WORLD" && instance->anchorKind != "BOSS" && instance->anchorKind != "PLAYER") ||
		!Is_VectorInRange(placement->position, -100000.f, 100000.f) ||
		!Is_VectorInRange(placement->rotationDegrees, -36000.f, 36000.f) ||
		!Is_VectorInRange(placement->scale, .001f, 1000.f))
	{
		status = "Object placement requires one matching WORLD/PLAYER/BOSS resource and finite transform values: " +
				 instanceId;
		return false;
	}

	return true;
}

bool_t CWorldSequencePlayer::Set_ObjectPlacement(
	const string& instanceId, const optional<OBJECT_PLACEMENT>& placement, const TARGET_SET& targets)
{
	if (!targets.Is_Complete())
	{
		m_Status = "World placement requires complete runtime targets.";
		return false;
	}

	// 판단 1. ranges::find도 instanceId를 사용하므로 먼저 Validate_ObjectPlacement의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_ObjectPlacement(instanceId, placement, m_Status))
	{
		return false;
	}

	const auto active = ranges::find(m_Active, instanceId, &ACTIVE_INSTANCE::instanceId);

	// 판단 2. m_Active의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (active == m_Active.end())
	{
		m_Status = "World placement has no active object: " + instanceId;
		return false;
	}

	if (active->placement == placement)
	{
		return true;
	}

	const auto previous = active->placement;
	active->placement = placement;

	if (Apply_Instance(*active, targets) == APPLY_RESULT::FAILED)
	{
		const auto failure = m_Status;
		active->placement = previous;
		(void)Apply_Instance(*active, targets);
		m_Status = failure;
		return false;
	}

	m_Status = "World placement updated at the current motion clock: " + instanceId;

	return true;
}

bool_t CWorldSequencePlayer::Apply_ObjectMotion(
	const string& targetInstanceId, const string& motionInstanceId, const TARGET_SET& targets)
{
	const auto active = ranges::find(m_Active, targetInstanceId, &ACTIVE_INSTANCE::instanceId);
	const auto* target = m_Document.Find_Instance(targetInstanceId);
	const auto* motion = m_Document.Find_Instance(motionInstanceId);
	const auto* targetSequence = target ? m_Document.Find_Template(target->templateId) : nullptr;
	const auto* motionSequence = motion ? m_Document.Find_Template(motion->templateId) : nullptr;

	// 판단 1. m_Active의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (!targets.Is_Complete() || active == m_Active.end() || !target || !motion || !motion->enabled ||
		!targetSequence || !motionSequence || !Is_SingleObjectMotion(*target) || !Is_SingleObjectMotion(*motion) ||
		target->bindings.front().targetId != motion->bindings.front().targetId ||
		target->bindings.front().slotId != motion->bindings.front().slotId || target->anchorKind != "WORLD" ||
		targetSequence->objectMotion.count != 1u || motionSequence->objectMotion.count != 1u ||
		(active->durationMs != 0u && active->elapsedMs >= active->durationMs))
	{
		m_Status = "World Object motion target must be an active single world object with the same parent: " +
				   targetInstanceId;
		return false;
	}

	// 판단 2. Apply_Instance도 targets를 사용하므로 먼저 Prepare_ObjectMotionChain의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Prepare_ObjectMotionChain(*motion, targets))
	{
		return false;
	}

	const auto previousMotion = active->motionInstanceId;
	const auto previousStart = active->motionStartMs;
	active->motionInstanceId = motionInstanceId;
	active->motionStartMs = active->elapsedMs;

	if (Apply_Instance(*active, targets) == APPLY_RESULT::FAILED)
	{
		const auto failure = m_Status;
		active->motionInstanceId = previousMotion;
		active->motionStartMs = previousStart;
		(void)Apply_Instance(*active, targets);
		m_Status = failure;
		return false;
	}

	m_Status = "World Object motion applied: " + targetInstanceId + " -> " + motionInstanceId;

	return true;
}

// m_Active에서 instanceId 값이 instanceId와 일치하는 항목을 찾는다.
bool_t CWorldSequencePlayer::Is_Playing(const string& instanceId) const
{
	return m_Active.end() != ranges::find(m_Active, instanceId, &ACTIVE_INSTANCE::instanceId);
}

// 직접 호출 · CLevel_KoukuSaydonArena::Update_MarioBallPresentation(Level_KoukuSaydonArena_WorldObjects.cpp)
// 배치 ID를 재생 억제 집합에 추가하거나 제거해 해당 배치의 표시·재생 제외 상태를 변경한다.
void CWorldSequencePlayer::Set_PlacementSuppressed(const uint64_t placementId, const bool_t suppressed)
{
	// 판단 1. suppressed에 따라 실행 대상이 갈린다. 이 조건이면 m_SuppressedPlacements.insert 호출로 진행하고 반대쪽은
	// m_SuppressedPlacements.erase 호출을 수행한다.
	if (suppressed)
	{
		m_SuppressedPlacements.insert(placementId);
	}
	else
	{
		m_SuppressedPlacements.erase(placementId);
	}
}

// placementId를 m_SuppressedPlacements의 contains에 넘겨 그 결과를 반환한다.
bool_t CWorldSequencePlayer::Is_PlacementSuppressed(const uint64_t placementId) const
{
	return m_SuppressedPlacements.contains(placementId);
}

uint64_t CWorldSequencePlayer::Collect_OwnedPlacements(unordered_set<uint64_t>* pOut) const
{
	uint64_t signature = 0u;
	uint64_t count = 0u;

	for (const auto* instances : {&m_Active, &m_Held})
	{
		for (const ACTIVE_INSTANCE& active : *instances)
		{
			for (const PLACEMENT_BASELINE& baseline : active.placementBaselines)
			{
				// ID를 각각 섞은 값의 합으로 서명을 만든다. 같은 ID 집합은 순서가 달라도 같은 값을 낸다.
				signature += (baseline.placementId ^ (baseline.placementId >> 31)) * 0x9E3779B97F4A7C15ull;
				++count;

				// 판단 1. pOut의 참조를 얻은 경우에만 멤버 insert에 접근한다.
				if (nullptr != pOut)
				{
					pOut->insert(baseline.placementId);
				}
			}
		}
	}

	return 0u == count ? 0u : ((signature ^ (count << 48)) | 1u);
}

bool_t CWorldSequencePlayer::Try_GetElapsedMs(const string& instanceId, f32_t& outElapsedMs) const
{
	const auto found = ranges::find(m_Active, instanceId, &ACTIVE_INSTANCE::instanceId);

	// 판단 1. CMapTool::Apply_CutsceneCameraTrack에서 이 반환값을 받으면 현재 항목을 건너뛴다.
	if (m_Active.end() == found)
	{
		return false;
	}

	outElapsedMs = found->elapsedMs;

	return true;
}

// 직접 호출 · CWorldSequencePlayer::Try_GetSequencePivot(WorldSequencePlayer_Objects.cpp)
// placementId를 키로 active->sampledPlacements에서 대응 항목을 찾는다.
bool_t CWorldSequencePlayer::Try_GetSampledPlacementRecord(
	const string& instanceId, const uint64_t placementId, MAP_PLACEMENT_RECORD& outRecord) const
{
	const auto active = ranges::find(m_Active, instanceId, &ACTIVE_INSTANCE::instanceId);

	// 판단 1. m_Active의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (active == m_Active.end())
	{
		return false;
	}

	const auto sampled = active->sampledPlacements.find(placementId);

	if (sampled == active->sampledPlacements.end())
	{
		return false;
	}

	outRecord = sampled->second;

	return true;
}

void CWorldSequencePlayer::Set_ExternalSoundClockRate(f32_t rate)
{
	if (std::isfinite(rate) && rate > 0.f && rate <= 16.f)
	{
		m_ExternalSoundClockRate = rate;
		m_HasExternalSoundClock = true;
	}
}

void CWorldSequencePlayer::Set_ExternalSoundTime(f32_t elapsedMs, function<f32_t(f32_t)> sourceToSoundMs)
{
	if (std::isfinite(elapsedMs) && elapsedMs >= 0.f && sourceToSoundMs)
	{
		m_ExternalSoundElapsedMs = elapsedMs;
		m_SourceToSoundTime = std::move(sourceToSoundMs);
	}
}

void CWorldSequencePlayer::Set_SoundAudience(function<bool(const string&)> audience)
{
	m_SoundAudience = std::move(audience);
}

// 직접 호출 · CLevel_KoukuSaydonArena::Consume_OwnedWorldCue(Level_KoukuSaydonArena.cpp)
bool_t CWorldSequencePlayer::Seek_AllToMs(const f32_t elapsedMs, const TARGET_SET& targets, const bool_t discontinuous)
{
	// 판단 1. elapsedMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (m_Active.empty() || !targets.Is_Complete() || !std::isfinite(elapsedMs) || elapsedMs < 0.f)
	{
		return false;
	}

	/* 탐색은 재생 시간을 더하지 않고 지정 시각으로 바꿔 그
	   프레임을 적용한다. 완료된 인스턴스도 목록에 보관해 편집 도중
	   이전 구간으로 돌아갈 수 있다. */
	bool_t succeeded = true;

	for (size_t index = 0; index < m_Active.size();)
	{
		ACTIVE_INSTANCE& active = m_Active[index];

		if (APPLY_RESULT::FAILED == Seek_ActiveInstance(active, elapsedMs, targets, discontinuous))
		{
			const auto id = active.instanceId;

			Stop_Instance(id, targets, true);
			succeeded = false;
		}
		else
		{
			++index;
		}
	}

	return succeeded;
}

// 직접 호출 · CClassSelectionPresentation::Sample_Frame(ClassSelectionPresentation.cpp)
// found 값이 m_Active.end()와 같은 경우 false를 반환한다. 입력 elapsedMs와 targets, discontinuous를 Seek_ActiveInstance에 전달한다.
bool_t CWorldSequencePlayer::Seek_InstanceToMs(
	const string& instanceId, const f32_t elapsedMs, const TARGET_SET& targets, const bool_t discontinuous)
{
	// 판단 1. elapsedMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!targets.Is_Complete() || !std::isfinite(elapsedMs) || elapsedMs < 0.f)
	{
		return false;
	}

	const auto found = ranges::find(m_Active, instanceId, &ACTIVE_INSTANCE::instanceId);

	// 판단 2. m_Active의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == m_Active.end())
	{
		return false;
	}

	return APPLY_RESULT::FAILED != Seek_ActiveInstance(*found, elapsedMs, targets, discontinuous);
}

// 호출 위치 · CWorldSequencePlayer::Play
// found 값이 m_Active.end()와 같은 경우 이 단계에서 반환한다. m_Active에서 found에 해당하는 항목을 제거한다. 입력 targets와 m_ModelCache, record를 Apply_RuntimeRecord에 전달한다.
void CWorldSequencePlayer::Stop_Instance(
	const string& instanceId, const TARGET_SET& targets, const bool_t restorePlacements, const bool_t preserveSoundTail)
{
	if (!preserveSoundTail)
	{
		Stop_RetiredSounds(instanceId);
	}

	const auto held = ranges::find(m_Held, instanceId, &ACTIVE_INSTANCE::instanceId);

	if (held != m_Held.end())
	{
		m_Active.push_back(std::move(*held));
		m_Held.erase(held);
	}

	const auto found = ranges::find(m_Active, instanceId, &ACTIVE_INSTANCE::instanceId);

	if (found == m_Active.end())
	{
		return;
	}

	// 판단 1. 배치 원복은 호출자가 요청했고 대상 컨텍스트도 온전할 때만 한다. 이미 교체된 장면에 이전 인스턴스의 자세를 적용하지 않는다.
	if (restorePlacements && targets.Is_Complete())
	{
		for (const auto& baseline : found->placementBaselines)
		{
			if (auto* entry = Find_Placement(*targets.pPlacements, baseline.placementId))
			{
				auto record = baseline.record;
				record.visible =
					baseline.restoreRuntimeVisible && !m_SuppressedPlacements.contains(baseline.placementId);
				(void)Apply_RuntimeRecord(targets, m_ModelCache, *entry, record);
			}
		}
	}

	Release_DeployPreviews(*found, targets);

	if (preserveSoundTail)
	{
		Retire_Sounds(*found);
	}

	Release_Objects(*found);
	m_Active.erase(found);
}

f32_t CWorldSequencePlayer::Get_LongestElapsedSpanMs() const
{
	f32_t longest = 0.f;

	for (const ACTIVE_INSTANCE& active : m_Active)
	{
		const f32_t span = Get_InstanceElapsedSpanMs(active.instanceId, active.playbackSpeed, active.durationMs);
		longest = (std::max)(longest, span);
	}

	return longest;
}

// 호출 위치 · CWorldSequencePlayer::Get_LongestElapsedSpanMs
// playbackSpeed가 유한하지 않은 경우 또는 playbackSpeed 값이 0.f 이하인 경우 0을 반환한다. sequence->effectTracks를 순회해 조건에 맞는 항목의 0.f를 반환한다.
f32_t CWorldSequencePlayer::Get_InstanceElapsedSpanMs(
	const string& instanceId, const f32_t playbackSpeed, const uint32_t durationMs) const
{
	// 판단 1. playbackSpeed가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(playbackSpeed) || playbackSpeed <= 0.f)
	{
		return 0.f;
	}

	const auto* instance = m_Document.Find_Instance(instanceId);

	// 판단 2. instance의 멤버 templateId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!instance || !instance->enabled)
	{
		return 0.f;
	}

	bool hasEffects = false;
	const auto* probe = instance;

	for (uint32_t depth = 0; probe && depth <= 32u; ++depth)
	{
		const auto* sequence = m_Document.Find_Template(probe->templateId);

		// 판단 3. sequence의 멤버 effectTracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!sequence)
		{
			return 0.f;
		}

		hasEffects |= !sequence->effectTracks.empty();

		if (probe->motionEnd != WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			break;
		}

		probe = m_Document.Find_Instance(probe->nextMotionId);
	}

	if (!hasEffects)
	{
		const auto* sequence = m_Document.Find_Template(instance->templateId);

		return durationMs ? static_cast<f32_t>(durationMs)
						  : instance->startDelayMs + sequence->durationMs / (instance->playbackSpeed * playbackSpeed);
	}

	const double cutoff = durationMs ? durationMs : (numeric_limits<double>::max)();
	double start = 0., span = 0.;

	for (uint32_t depth = 0; instance && depth <= 32u; ++depth)
	{
		const auto* sequence = m_Document.Find_Template(instance->templateId);

		if (!sequence || !instance->enabled)
		{
			return 0.f;
		}

		const double rate = instance->playbackSpeed * playbackSpeed;

		if (!std::isfinite(rate) || rate <= 0.)
		{
			return 0.f;
		}

		start += instance->startDelayMs;

		if (start >= cutoff)
		{
			break;
		}

		const double period = instance->CycleSpanMs(*sequence) / rate;
		const bool loop = instance->motionEnd == WORLD_SEQUENCE_MOTION_END::LOOP;

		if (loop && !durationMs)
		{
			return static_cast<f32_t>(CWorldSequenceDocument::MAX_DURATION_MS);
		}

		double tail = sequence->durationMs;

		for (const auto& effect : sequence->effectTracks)
		{
			tail = (std::max)(tail, static_cast<double>(sequence->EffectStartMs(effect) + effect.durationMs));
		}

		for (uint32_t emitter = 0; emitter < sequence->objectMotion.EmissionCount(); ++emitter)
		{
			double birth = start + static_cast<double>(sequence->objectMotion.EmissionDelayMs(emitter)) / rate;

			if (birth >= cutoff)
			{
				continue;
			}

			if (loop)
			{
				birth += (std::max)(0., std::ceil((cutoff - birth) / period) - 1.) * period;
			}

			span = (std::max)(span, birth + tail / rate);
		}

		if (instance->motionEnd != WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			break;
		}

		start += period;
		instance = m_Document.Find_Instance(instance->nextMotionId);
	}

	return std::isfinite(span) ? static_cast<f32_t>(span) : 0.f;
}

// 호출 위치 · CWorldSequencePlayer::Load_Area
// 입력 targets와 restorePlacements, preserveSoundTail를 Stop_Instance에 전달한다.
void CWorldSequencePlayer::Stop_All(
	const TARGET_SET& targets, const bool_t restorePlacements, const bool_t preserveSoundTail)
{
	// 판단 1. 시퀀스가 끝나도 사운드 꼬리는 계속 재생할 수 있다. 전체 정리에서 오디오 종료 여부를 호출자가 선택한 정책으로 결정한다.
	if (!preserveSoundTail)
	{
		Stop_RetiredSounds();
	}

	while (!m_Active.empty())
	{
		Stop_Instance(m_Active.back().instanceId, targets, restorePlacements, preserveSoundTail);
	}

	while (!m_Held.empty())
	{
		const auto id = m_Held.back().instanceId;

		Stop_Instance(id, targets, restorePlacements, preserveSoundTail);
	}
}

// 직접 호출 · CKoukuSaydonPresentationPlayer::Update_BingoBombs(KoukuSaydonPresentationPlayer.cpp)
void CWorldSequencePlayer::Update(const f32_t timeDelta, const TARGET_SET& targets)
{
	// 판단 1. 일시 정지 중에는 실행 목록을 진행시키지 않는다. 같은 시각을 유지해야 재개 프레임에 상자나 효과를 두 번 평가하지 않는다.
	if (m_bPaused)
	{
		return;
	}

	Update_SoundTails(timeDelta);

	if (m_Active.empty() || !targets.Is_Complete() || !std::isfinite(timeDelta) || timeDelta < 0.f)
	{
		return;
	}

	for (size_t index = 0; index < m_Active.size();)
	{
		ACTIVE_INSTANCE& active = m_Active[index];
		active.elapsedMs += timeDelta * 1000.f;

		const APPLY_RESULT result = Apply_Instance(active, targets);

		if (APPLY_RESULT::PLAYING == result)
		{
			++index;
			continue;
		}

		/* 오류로 중단된 인스턴스만 애니메이션 대상을 반환한다. 정상 완료된
		   인스턴스는 대상이 저작 마지막 자세를 유지하게 한다. */
		if (APPLY_RESULT::FAILED == result || active.durationMs != 0u)
		{
			const auto id = active.instanceId;

			Stop_Instance(id, targets, true, result == APPLY_RESULT::FINISHED);
		}
		else
		{
			Retire_Sounds(active);
			Release_Objects(active);
			m_Held.push_back(std::move(active));
			m_Active.erase(m_Active.begin() + static_cast<ptrdiff_t>(index));
		}
	}
}

// 호출 위치 · CWorldSequencePlayer::Apply_Instance
WORLD_SEQUENCE_TRANSFORM_KEY CWorldSequencePlayer::Sample_Track(
	const WORLD_SEQUENCE_TEMPLATE& sequence, const WORLD_SEQUENCE_TRACK& track, const f32_t timeMs)
{
	// 판단 1. track.keys에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (track.keys.empty())
	{
		return {};
	}

	if (timeMs <= static_cast<f32_t>(track.keys.front().timeMs))
	{
		return track.keys.front();
	}

	if (timeMs >= static_cast<f32_t>(track.keys.back().timeMs))
	{
		return track.keys.back();
	}

	const auto right = std::ranges::upper_bound(track.keys, timeMs, {}, &WORLD_SEQUENCE_TRANSFORM_KEY::timeMs);
	const WORLD_SEQUENCE_TRANSFORM_KEY& left = *(right - 1);
	const f32_t span = static_cast<f32_t>(right->timeMs - left.timeMs);
	f32_t factor = span <= 0.f ? 0.f : (timeMs - static_cast<f32_t>(left.timeMs)) / span;
	factor = Clamp01(factor);

	if (WORLD_SEQUENCE_INTERPOLATION::SMOOTH_STEP == sequence.interpolation)
	{
		factor = factor * factor * (3.f - 2.f * factor);
	}

	WORLD_SEQUENCE_TRANSFORM_KEY result;
	result.timeMs = static_cast<uint32_t>((std::max)(0.f, timeMs));
	XMStoreFloat3(
		&result.positionOffset,
		XMVectorLerp(XMLoadFloat3(&left.positionOffset), XMLoadFloat3(&right->positionOffset), factor));
	XMStoreFloat4(
		&result.rotationQuaternion,
		XMQuaternionNormalize(XMQuaternionSlerp(
			XMLoadFloat4(&left.rotationQuaternion),
			XMLoadFloat4(&right->rotationQuaternion),
			factor)));

	if (result.rotationQuaternion.w < 0.f)
	{
		result.rotationQuaternion.x = -result.rotationQuaternion.x;
		result.rotationQuaternion.y = -result.rotationQuaternion.y;
		result.rotationQuaternion.z = -result.rotationQuaternion.z;
		result.rotationQuaternion.w = -result.rotationQuaternion.w;
	}

	XMStoreFloat3(
		&result.scaleMultiplier,
		XMVectorLerp(XMLoadFloat3(&left.scaleMultiplier), XMLoadFloat3(&right->scaleMultiplier), factor));
	/* 가시성 키는 해당 시점에 표시를 켜거나 끈다. 키 사이에서 혼합하지 않는다. */
	result.visible = left.visible;

	return result;
}

// 호출 위치 · CWorldSequencePlayer::Apply_Instance
MAP_PLACEMENT_RECORD CWorldSequencePlayer::Compose_SampledRecord(
	const MAP_PLACEMENT_RECORD& baseline, const bool_t baselineRuntimeVisible, const WORLD_SEQUENCE_TRANSFORM_KEY& key)
{
	MAP_PLACEMENT_RECORD sampled = baseline;
	const vector_t baselineRotation = XMLoadFloat4(&baseline.rotationQuaternion);

	/* 저작 오프셋은 배치의 로컬 좌표계 기준이다. 배치를 회전시킨
	   뒤에도 같은 오프셋이 같은 로컬 방향을 가리킨다. */
	float3_t rotatedOffset;

	XMStoreFloat3(&rotatedOffset, XMVector3Rotate(XMLoadFloat3(&key.positionOffset), baselineRotation));
	sampled.position.x += rotatedOffset.x;
	sampled.position.y += rotatedOffset.y;
	sampled.position.z += rotatedOffset.z;
	vector_t combined = XMQuaternionMultiply(XMLoadFloat4(&key.rotationQuaternion), baselineRotation);
	combined = XMQuaternionNormalize(combined);

	if (XMVectorGetW(combined) < 0.f)
	{
		combined = XMVectorNegate(combined);
	}

	XMStoreFloat4(&sampled.rotationQuaternion, combined);
	sampled.signedScale.x *= key.scaleMultiplier.x;
	sampled.signedScale.y *= key.scaleMultiplier.y;
	sampled.signedScale.z *= key.scaleMultiplier.z;

	/* 시퀀스는 대상을 숨길 수 있다. 레벨이 다른 이유로 숨겨 놓은
	   대상을 임의로 다시 표시할 수는 없다. */
	const bool_t externalVisibilityAllowsShowing = baselineRuntimeVisible || !baseline.visible;
	sampled.visible = externalVisibilityAllowsShowing && key.visible;

	return sampled;
}

// 호출 위치 · CWorldSequencePlayer::Play
// sequence.tracks에서 slotId 값이 slotId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const WORLD_SEQUENCE_TRACK* CWorldSequencePlayer::Find_Track(
	const WORLD_SEQUENCE_TEMPLATE& sequence, const string& slotId)
{
	const auto found = ranges::find(sequence.tracks, slotId, &WORLD_SEQUENCE_TRACK::slotId);

	return sequence.tracks.end() == found ? nullptr : &*found;
}

// 호출 위치 · CWorldSequencePlayer::Play
// sequence.animationTracks에서 slotId 값이 slotId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const WORLD_SEQUENCE_ANIMATION_TRACK* CWorldSequencePlayer::Find_AnimationTrack(
	const WORLD_SEQUENCE_TEMPLATE& sequence, const string& slotId)
{
	const auto found = ranges::find(sequence.animationTracks, slotId, &WORLD_SEQUENCE_ANIMATION_TRACK::slotId);

	return sequence.animationTracks.end() == found ? nullptr : &*found;
}

// 호출 위치 · CWorldSequencePlayer::Apply_Instance
const WORLD_SEQUENCE_ANIMATION_TRACK* CWorldSequencePlayer::Find_AnimationTrackAt(
	const WORLD_SEQUENCE_TEMPLATE& sequence, const string& slotId, const f32_t localMs, f32_t& outWindowEndMs)
{
	const WORLD_SEQUENCE_ANIMATION_TRACK* found = nullptr;
	outWindowEndMs = static_cast<f32_t>(sequence.durationMs);

	for (const WORLD_SEQUENCE_ANIMATION_TRACK& track : sequence.animationTracks)
	{
		// 판단 1. 이번 순회가 찾는 슬롯 ID는 slotId다. track.slotId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (track.slotId != slotId)
		{
			continue;
		}

		const f32_t startMs = static_cast<f32_t>(track.startMs);

		if (startMs <= localMs)
		{
			/* 슬롯 트랙은 시작 시각 오름차순이다. 현재 시각 이하에서
			   가장 늦게 시작한 트랙의 클립이 그 시점을 소유한다. */
			found = &track;
			outWindowEndMs = static_cast<f32_t>(sequence.durationMs);
			continue;
		}

		if (nullptr == found)
		{
			// 지연된 첫 클립이 시작되기 전에는 원본 시작 자세를 유지한다.
			// 공용 틱 샘플러가 음수 경과 시간을 0으로 제한한다.
			found = &track;
			continue;
		}

		if (nullptr != found)
		{
			outWindowEndMs = startMs;
			break;
		}
	}

	return found;
}

// 호출 위치 · CWorldSequencePlayer::Play
// placements에서 placementId 값이 placementId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
MAP_RUNTIME_PLACED_ENTRY* CWorldSequencePlayer::Find_Placement(
	vector<MAP_RUNTIME_PLACED_ENTRY>& placements, const uint64_t placementId)
{
	// 판단 1. placements의 항목이 조건을 만족하면 &placement을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (auto& placement : placements)
	{
		if (placement.record.placementId == placementId)
		{
			return &placement;
		}
	}

	return nullptr;
}

bool_t CWorldSequencePlayer::Try_ParseTargetId(const WORLD_SEQUENCE_BINDING& binding, uint64_t& outTargetId)
{
	// 판단 1. binding.targetId의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
	if (binding.targetId.empty() || binding.targetId.size() > 20u ||
		binding.targetId.find_first_not_of("0123456789") != string::npos)
	{
		return false;
	}

	try
	{
		outTargetId = std::stoull(binding.targetId);
	}
	catch (...)
	{
		return false;
	}

	return 0u != outTargetId;
}

bool_t CWorldSequencePlayer::Apply_RuntimeRecord(
	const TARGET_SET& targets,
	unordered_map<string, shared_ptr<CModel>>& modelCache,
	MAP_RUNTIME_PLACED_ENTRY& entry,
	const MAP_PLACEMENT_RECORD& record)
{
	if (!targets.Is_Complete())
	{
		return false;
	}

	bool_t transformed = false;

	// 판단 1. entry.object의 참조를 얻은 경우에만 멤버 Set_PlacementTransform에 접근한다.
	if (nullptr != entry.object)
	{
		entry.object->Set_PlacementTransform(record.position, record.rotationQuaternion, record.signedScale);
		transformed = true;
	}
	// 판단 1-1. entry.batch의 참조를 얻은 경우에만 멤버 Update_Instance에 접근한다.
	else if (nullptr != entry.batch)
	{
		const MAP_ASSET_ENTRY* asset = targets.pCatalog->Find(record.assetId);

		// 판단 1-1-1. asset의 멤버 prototypeTag에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == asset)
		{
			return false;
		}

		shared_ptr<CModel>& model = modelCache[record.assetId];

		if (nullptr == model)
		{
			model = dynamic_pointer_cast<CModel>(
				CGameInstance::Get().Clone_Prototype(targets.levelIndex, asset->prototypeTag));
		}

		FMapStaticInstance instance{};

		if (nullptr != model && SUCCEEDED(CMapAssetManager::Build_StaticInstance(*asset, model, record, instance)) &&
			SUCCEEDED(entry.batch->Update_Instance(record.placementId, instance)))
		{
			transformed = true;
		}
	}

	return transformed && CMapAssetManager::Set_RuntimeVisible(entry, record.visible);
}

// 호출 위치 · CWorldSequencePlayer::Seek_InstanceToMs
CWorldSequencePlayer::APPLY_RESULT CWorldSequencePlayer::Seek_ActiveInstance(
	ACTIVE_INSTANCE& active, const f32_t elapsedMs, const TARGET_SET& targets, const bool_t discontinuous)
{
	// 판단 1. 정상 전진 중 긴 프레임에도 믹서 시계는 계속 흐른다. 역행·명시적 탐색만 소리를 재설정한다.
	if (discontinuous)
	{
		Stop_RetiredSounds(active.instanceId);
	}

	active.seekSounds = discontinuous || elapsedMs < active.elapsedMs;
	active.exactEffectSample = discontinuous;

	if (active.seekSounds)
	{
		active.soundPlaybackFinished = false;
	}

	active.elapsedMs = elapsedMs;

	return Apply_Instance(active, targets);
}

CWorldSequencePlayer::APPLY_RESULT CWorldSequencePlayer::Apply_Instance(
	ACTIVE_INSTANCE& active, const TARGET_SET& targets)
{
	active.sampledDeployPivots.clear();
	active.hasSubtitleSample = false;

	const WORLD_SEQUENCE_INSTANCE* instance = m_Document.Find_Instance(active.instanceId);
	const WORLD_SEQUENCE_TEMPLATE* sequence =
		nullptr == instance ? nullptr : m_Document.Find_Template(instance->templateId);

	// 판단 1. instance의 멤버 startDelayMs에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == instance || nullptr == sequence)
	{
		m_Status = "World sequence disappeared while playing: " + active.instanceId;
		return APPLY_RESULT::FAILED;
	}

	Apply_Sounds(active);
	bool hasObjectEffects = false;

	for (const auto& motionId : {active.instanceId, active.motionInstanceId})
	{
		const auto* motion = m_Document.Find_Instance(motionId);

		for (uint32_t depth = 0; motion && depth <= 32u; ++depth)
		{
			const auto* motionSequence = m_Document.Find_Template(motion->templateId);

			if (!motionSequence)
			{
				break;
			}

			if (!motionSequence->effectTracks.empty())
			{
				hasObjectEffects = true;
				break;
			}

			if (motion->motionEnd != WORLD_SEQUENCE_MOTION_END::NEXT)
			{
				break;
			}

			motion = m_Document.Find_Instance(motion->nextMotionId);
		}
	}

	if (Is_SingleObjectMotion(*instance) && !Apply_ObjectEffects(active, *instance, targets))
	{
		return APPLY_RESULT::FAILED;
	}

	if (hasObjectEffects && active.durationMs && active.effects.empty() &&
		active.elapsedMs >= Get_InstanceElapsedSpanMs(active.instanceId, active.playbackSpeed, active.durationMs))
	{
		(void)Apply_Objects(active, *instance, *sequence, targets, 0.f, false);
		return APPLY_RESULT::FINISHED;
	}

	if (active.durationMs && active.elapsedMs >= active.durationMs && !hasObjectEffects)
	{
		(void)Apply_Objects(active, *instance, *sequence, targets, 0.f, false);
		return active.effects.empty() ? APPLY_RESULT::FINISHED : APPLY_RESULT::PLAYING;
	}

	if (Is_SingleObjectMotion(*instance))
	{
		OBJECT_MOTION_SAMPLE sample;
		const bool_t appliedMotion = !active.motionInstanceId.empty() && active.elapsedMs >= active.motionStartMs;
		const auto& motionId = appliedMotion ? active.motionInstanceId : active.instanceId;

		if (!Resolve_ObjectMotion(
				m_Document,
				motionId,
				active.elapsedMs - (appliedMotion ? active.motionStartMs : 0.f),
				active.playbackSpeed,
				sample))
		{
			m_Status = "World Object motion clock or completion target is invalid: " + motionId;
			return APPLY_RESULT::FAILED;
		}

		if (appliedMotion && sample.pending)
		{
			// 동작의 시작 지연 동안에는 기존 오브젝트의 기본 움직임을 유지한다.
			sample = {};

			if (!Resolve_ObjectMotion(m_Document, active.instanceId, active.elapsedMs, active.playbackSpeed, sample))
			{
				return APPLY_RESULT::FAILED;
			}
		}

		if (appliedMotion && sample.finished)
		{
			// STOP은 현재 적용한 움직임을 멈춘다. 대상 오브젝트의 수명은 유지한다.
			sample.visible = true;
			sample.finished = false;
			sample.holdFinalPose = true;
		}

		// 판단 2. 배치·바인딩·기준점을 유지한 기존 오브젝트에 새 움직임만 적용한다.
		if (!Apply_Objects(
				active,
				*instance,
				*sample.sequence,
				targets,
				sample.localMs,
				sample.visible,
				sample.holdFinalPose,
				sample.emissionStartMs + (appliedMotion ? active.motionStartMs : 0.f),
				sample.emissionRate,
				sample.emissionMotionId))
		{
			return APPLY_RESULT::FAILED;
		}

		active.sampledSubtitleTemplateId = sample.sequence->sequenceId;
		active.sampledSubtitleLocalMs = sample.localMs;
		active.hasSubtitleSample = !sample.pending && !sample.sequence->subtitleTracks.empty();
		return sample.finished && (active.durationMs == 0u || hasObjectEffects) && active.effects.empty()
				   ? APPLY_RESULT::FINISHED
				   : APPLY_RESULT::PLAYING;
	}

	const f32_t delayedMs = active.elapsedMs - static_cast<f32_t>(instance->startDelayMs);
	const f32_t durationMs = static_cast<f32_t>(sequence->durationMs);
	const f32_t localMs =
		delayedMs <= 0.f ? 0.f : (std::min)(durationMs, delayedMs * instance->playbackSpeed * active.playbackSpeed);

	if (!Apply_Objects(active, *instance, *sequence, targets, localMs, delayedMs >= 0.f && localMs < durationMs))
	{
		return APPLY_RESULT::FAILED;
	}

	for (const WORLD_SEQUENCE_BINDING& binding : instance->bindings)
	{
		if (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
		{
			continue;
		}

		uint64_t targetId = 0;

		// 판단 3. targets.pDeployRuntime->Find도 targetId를 사용하므로 먼저 Try_ParseTargetId의 결과를 확인한다. 이 경우에는
		// APPLY_RESULT::FAILED를 반환한다.
		if (!Try_ParseTargetId(binding, targetId))
		{
			return APPLY_RESULT::FAILED;
		}

		// 판단 4. WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT 상태에 들어온 경우의 동작은 Find_AnimationTrackAt 호출로
		// 처리한다.
		if (WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT == binding.targetKind)
		{
			f32_t windowEndMs = durationMs;
			const WORLD_SEQUENCE_ANIMATION_TRACK* animationTrack =
				Find_AnimationTrackAt(*sequence, binding.slotId, localMs, windowEndMs);
			const shared_ptr<CDeployPropObject> object = targets.pDeployRuntime->Find(targetId);

			// 판단 4-1. animationTrack의 멤버 clipName에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == animationTrack || nullptr == object)
			{
				return APPLY_RESULT::FAILED;
			}

			/* 인스턴스의 시작 지연이 끝나기 전에는 대상의 자세를
			   바꾸지 않는다. 일반 배치는 기준 자세를 보관한다.
			   Deploy를 0번 프레임에 고정하면 연결된
			   컷신의 뒤 구간이 현재 재생 구간을 덮어쓸 수 있다. */
			if (delayedMs < 0.f)
			{
				continue;
			}

			f32_t normalized = 0.f;
			{
				f32_t clipSeconds = 0.f;

				for (const DEPLOY_PROP_ANIMATION_CLIP& clip : object->Get_AnimationClips())
				{
					if (clip.name == animationTrack->clipName)
					{
						clipSeconds = clip.durationSeconds;
						break;
					}
				}

				// 판단 4-2. clipSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
				if (!std::isfinite(clipSeconds) || clipSeconds <= 0.f)
				{
					return APPLY_RESULT::FAILED;
				}

				if (animationTrack->sourceStartMs == 0u && animationTrack->sourceEndMs == 0u)
				{
					const f32_t windowMs = (std::max)(0.f, localMs - static_cast<f32_t>(animationTrack->startMs));
					normalized = windowMs * animationTrack->playbackRate / (clipSeconds * 1000.f);

					/* 루프 클립도 종료 시 holdLastFrame을
					   우선한다. 시퀀스 길이 반올림으로 마지막 샘플이 클립 끝을
					   조금 넘었더라도 0번 프레임으로 돌아가 펼친 오브젝트가
					   닫히지 않게 한다. */
					if (localMs >= windowEndMs && animationTrack->holdLastFrame)
					{
						normalized = 1.f;
					}
					else if (animationTrack->loop)
					{
						normalized = std::fmod(normalized, 1.f);
					}
					else if (normalized > 1.f)
					{
						normalized = animationTrack->holdLastFrame ? 1.f : 0.f;
					}
				}
				else
				{
					f32_t sampleSeconds = 0.f;

					if (!CWorldSequenceDocument::Try_SampleAnimationTicks(
							*animationTrack,
							localMs,
							windowEndMs,
							1.f,
							clipSeconds,
							sampleSeconds))
					{
						m_Status =
							"World sequence Deploy animation source range is invalid: " + animationTrack->clipName;
						return APPLY_RESULT::FAILED;
					}

					normalized = sampleSeconds / clipSeconds;
				}
			}
			/* 루프 샘플러는 정규화 시각 1.0에서 0번 프레임으로
			   되감는다. 마지막 자세를 고정할 때는 비반복 탐색을
			   사용해 펼친 오브젝트가 닫히지 않게 한다. */
			const bool_t settledOnLastFrame = localMs >= windowEndMs && animationTrack->holdLastFrame;

			if (!object->Sample_AnimationAuthoringPreview(
					animationTrack->clipName,
					Clamp01(normalized),
					settledOnLastFrame ? false : animationTrack->loop))
			{
				return APPLY_RESULT::FAILED;
			}

			/* 컷신은 클립을 재생하며 Deploy 오브젝트 위치도
			   옮길 수 있다. 맵 배치처럼 해당 배치 로컬
			   좌표계에서 오프셋을 합성해 두 대상 종류가 같은 저작값을
			   같은 방향으로 해석한다. */
			const WORLD_SEQUENCE_TRACK* const moveTrack = Find_Track(*sequence, binding.slotId);

			if (nullptr != moveTrack)
			{
				float3_t placedPosition{};
				float4_t placedRotation(0.f, 0.f, 0.f, 1.f);

				if (!object->Get_PlacedRootPose(placedPosition, placedRotation))
				{
					return APPLY_RESULT::FAILED;
				}

				const WORLD_SEQUENCE_TRANSFORM_KEY key = Sample_Track(*sequence, *moveTrack, localMs);
				const vector_t placed = XMQuaternionNormalize(XMLoadFloat4(&placedRotation));
				float3_t rotatedOffset;

				XMStoreFloat3(&rotatedOffset, XMVector3Rotate(XMLoadFloat3(&key.positionOffset), placed));

				const float3_t posedPosition(
					placedPosition.x + rotatedOffset.x + active.positionOffset.x,
					placedPosition.y + rotatedOffset.y + active.positionOffset.y,
					placedPosition.z + rotatedOffset.z + active.positionOffset.z);
				vector_t combined =
					XMQuaternionNormalize(XMQuaternionMultiply(XMLoadFloat4(&key.rotationQuaternion), placed));

				if (XMVectorGetW(combined) < 0.f)
				{
					combined = XMVectorNegate(combined);
				}

				float4_t posedRotation;

				XMStoreFloat4(&posedRotation, combined);

				if (!object->Apply_AnimationAuthoringPose(posedPosition, posedRotation))
				{
					return APPLY_RESULT::FAILED;
				}
			}

			float4x4_t sampledPivot;

			// 판단 4-3. active.sampledDeployPivots.emplace도 sampledPivot를 사용하므로 먼저
			// Try_GetAnimationAuthoringPivot의 결과를 확인한다. 이 경우에는 APPLY_RESULT::FAILED를 반환한다.
			if (!object->Try_GetAnimationAuthoringPivot(sampledPivot))
			{
				return APPLY_RESULT::FAILED;
			}

			active.sampledDeployPivots.emplace(targetId, sampledPivot);
			continue;
		}

		const WORLD_SEQUENCE_TRACK* track = Find_Track(*sequence, binding.slotId);
		const auto baseline = ranges::find(active.placementBaselines, targetId, &PLACEMENT_BASELINE::placementId);
		MAP_RUNTIME_PLACED_ENTRY* entry = Find_Placement(*targets.pPlacements, targetId);

		// 판단 5. active.placementBaselines의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (nullptr == track || active.placementBaselines.end() == baseline || nullptr == entry)
		{
			return APPLY_RESULT::FAILED;
		}

		MAP_PLACEMENT_RECORD sampled = delayedMs < 0.f ? baseline->record
													   : Compose_SampledRecord(
															 baseline->record,
															 baseline->runtimeVisible,
															 Sample_Track(*sequence, *track, localMs));

		if (delayedMs >= 0.f)
		{
			sampled.position.x += active.positionOffset.x;
			sampled.position.y += active.positionOffset.y;
			sampled.position.z += active.positionOffset.z;
		}

		if (m_SuppressedPlacements.contains(targetId))
		{
			sampled.visible = false;
		}

		if (!Apply_RuntimeRecord(targets, m_ModelCache, *entry, sampled))
		{
			return APPLY_RESULT::FAILED;
		}

		active.sampledPlacements[targetId] = std::move(sampled);
	}

	active.sampledSubtitleTemplateId = sequence->sequenceId;
	active.sampledSubtitleLocalMs = localMs;
	active.hasSubtitleSample = delayedMs >= 0.f && !sequence->subtitleTracks.empty();

	/* 저작된 시간이 끝나면 시퀀스가 대상 갱신을
	   멈추고 마지막 저작 자세를 그대로 둔다. */
	return (localMs < durationMs || (active.durationMs && active.elapsedMs < active.durationMs))
			   ? APPLY_RESULT::PLAYING
			   : APPLY_RESULT::FINISHED;
}

// 입력 targets를 Prepare_ObjectResources에 전달한다.
bool_t CWorldSequencePlayer::Prepare_ObjectMotionChain(
	const WORLD_SEQUENCE_INSTANCE& instance, const TARGET_SET& targets)
{
	const auto* motion = &instance;

	for (uint32_t depth = 0; depth <= 32u; ++depth)
	{
		// 판단 1. CWorldSequencePlayer::Play에서 이 반환값을 받으면 active.durationMs 단계에 들어가기 전에 반환한다.
		if (!Prepare_ObjectResources(*motion, targets))
		{
			return false;
		}

		if (motion->motionEnd != WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			return true;
		}

		motion = m_Document.Find_Instance(motion->nextMotionId);

		if (!motion || !motion->enabled)
		{
			break;
		}
	}

	m_Status = "World Object completion motion is unavailable or exceeds the chain limit.";

	return false;
}

// targets.pDeployRuntime가 null인 경우 이 단계에서 반환한다.
void CWorldSequencePlayer::Release_DeployPreviews(const ACTIVE_INSTANCE& active, const TARGET_SET& targets)
{
	// 판단 1. targets.pDeployRuntime의 멤버 Find에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == targets.pDeployRuntime)
	{
		return;
	}

	for (const uint64_t targetId : active.deployTargets)
	{
		const shared_ptr<CDeployPropObject> object = targets.pDeployRuntime->Find(targetId);

		// 판단 2. object의 참조를 얻은 경우에만 멤버 End_AnimationAuthoringPreview에 접근한다.
		if (nullptr != object)
		{
			object->End_AnimationAuthoringPreview();
		}
	}
}

NS_END
