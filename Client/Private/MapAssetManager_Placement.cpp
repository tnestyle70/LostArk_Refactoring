#include "MapAssetManager.h"
#include "Client_StdDefines.h"
#include "Loading_MapPlacement.h"
#include "MapAssetObject.h"
#include "GameInstance.h"
#include "Model.h"
#include "RuntimeAssetRoot.h"

// 모델 원형을 복제해 정적 배치와 개별 객체를 만든다. 등록한 레이어와 같은 키로 제거한다.
NS_BEGIN(Client)

constexpr const wchar_t* MAP_ASSET_PROTOTYPE = TEXT("Prototype_GameObject_MapAsset");
constexpr const wchar_t* MAP_BATCH_PROTOTYPE = TEXT("Prototype_GameObject_MapStaticBatch");
constexpr const wchar_t* MAP_BATCH_LAYER = TEXT("Layer_MapStaticBatch");
// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Create_Placement
bool_t CMapAssetManager::Create_Placement(
	uint32_t levelIndex,
	const CMapAssetCatalog& catalog,
	const MAP_PLACEMENT_RECORD& record,
	MAP_RUNTIME_PLACED_ENTRY& outEntry,
	const MAP_FRUSTUM_CULLING_POLICY& frustumCulling,
	const vector<Engine::MODEL_MATERIAL_OVERRIDE>* materialOverrides)
{
	const MAP_ASSET_ENTRY* asset = catalog.Find(record.assetId);

	// 판단 1. asset의 멤버 id에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == asset || !CMapPlacementDocument::Is_Valid(record, catalog))
	{
		return false;
	}

	const wstring layerTag = Make_LayerTag(record.sourceLevel);
	CMapAssetObject::MAP_ASSET_DESC desc{};
	desc.prototypeLevelIndex = levelIndex;
	desc.placementId = record.placementId;
	desc.assetId = asset->id;
	desc.assetGroupId = asset->groupId;
	desc.modelPrototypeTag = asset->prototypeTag;
	desc.position = record.position;
	desc.rotationQuaternion = record.rotationQuaternion;
	desc.signedScale = record.signedScale;
	desc.applyBottomCenter = MAP_ASSET_ANCHOR::BOTTOM_CENTER == asset->anchor;
	desc.visible = record.visible;
	desc.renderProfile = asset->renderProfile;
	desc.bakedLighting = record.bakedLighting;
	desc.sourceWind = record.sourceWind;

	if (nullptr != materialOverrides)
	{
		Engine::MODEL_ASSET_LOAD_DESC load;
		load.assetRoot = CRuntimeAssetRoot::Get();
		load.meshPath = asset->resolvedModelPath;
		load.materialOverrides = *materialOverrides;
		desc.materialVariant = std::move(load);
	}

	desc.frustumCulling = frustumCulling;

	if (const MAP_ASSET_WATER_PROFILE* water = catalog.Find_Water(asset->id))
	{
		desc.hasWaterProfile = true;
		desc.waterProfile = *water;
	}

	/* 실제 레이어에 객체를 붙이기 전에 레코드의 문자열을 복사해 필요한 저장 공간을 준비한다. */
	MAP_RUNTIME_PLACED_ENTRY stagedEntry;
	stagedEntry.record = record;
	stagedEntry.layerTag = layerTag;
	shared_ptr<CGameObject> gameObject;

	if (FAILED(
			CGameInstance::Get()
				.Add_GameObject_to_Layer(levelIndex, MAP_ASSET_PROTOTYPE, levelIndex, layerTag, &desc, &gameObject)))
	{
		return false;
	}

	shared_ptr<CMapAssetObject> mapObject = dynamic_pointer_cast<CMapAssetObject>(gameObject);

	if (nullptr == mapObject)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(levelIndex, layerTag, gameObject);
		return false;
	}

	stagedEntry.object = std::move(mapObject);
	outEntry = std::move(stagedEntry);

	return true;
}

// 정적 메시의 모델과 미러링이 같아도 재질과 조명 입력이 다르면 별도 배치로 유지한다.
using MAP_BATCH_KEY = tuple<string, bool_t, int64_t, int64_t>;
using MAP_BATCH_GROUPS = map<MAP_BATCH_KEY, vector<const MAP_PLACEMENT_RECORD*>>;
using MAP_BATCH_GROUP = MAP_BATCH_GROUPS::value_type;

// 정렬하려는 배치 그룹에 자산과 재질 묶음의 키를 함께 보관한다. 어떤 그룹을 같은 배치 후보로 모을지 정렬할 때 사용한다.
struct SORTABLE_MAP_GROUP
{
	const MAP_BATCH_GROUP* group;
	const MAP_ASSET_ENTRY* asset;
	size_t materialCohort = 0u;
};

static bool_t Report_PlacementFailure(
	string* outFailure, const char* stage, const string& assetId, const MAP_PLACEMENT_RECORD* record = nullptr)
{
	const string detail =
		string(stage) + " / asset=" + assetId + (record ? " / placement=" + record->sourcePlacementId : "");

	if (outFailure)
	{
		*outFailure = detail;
	}

	OutputDebugStringA(("[MapAssetManager] " + detail + "\n").c_str());

	return false;
}

static int64_t Get_ChunkCell(float position, bool spatialChunks)
{
	return spatialChunks && std::isfinite(position) && std::abs(position) <= 1.e8f
			   ? static_cast<int64_t>(std::floor(position / CMapStaticChunkObject::CellMetres))
			   : 0;
}

static bool Is_OpaqueBackgroundMaterial(const Engine::MODEL_MATERIAL_OVERRIDE& material)
{
	return material.surface.family == Engine::MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED;
}

static bool Compare_MapGeometry(const SORTABLE_MAP_GROUP& left, const SORTABLE_MAP_GROUP& right)
{
	if (left.asset->modelRelativePath != right.asset->modelRelativePath)
	{
		return left.asset->modelRelativePath < right.asset->modelRelativePath;
	}

	if (std::get<1>(left.group->first) != std::get<1>(right.group->first))
	{
		return std::get<1>(left.group->first) < std::get<1>(right.group->first);
	}

	return left.group->first < right.group->first;
}

static bool Compare_MapMaterial(const SORTABLE_MAP_GROUP& left, const SORTABLE_MAP_GROUP& right)
{
	if (left.asset->modelRelativePath != right.asset->modelRelativePath ||
		std::get<1>(left.group->first) != std::get<1>(right.group->first))
	{
		return Compare_MapGeometry(left, right);
	}

	if (left.materialCohort != right.materialCohort)
	{
		return left.materialCohort < right.materialCohort;
	}

	return left.group->first < right.group->first;
}

static auto Get_MapProfileKey(const MAP_ASSET_RENDER_PROFILE& p)
{
	return tuple(
		p.renderMode,
		p.cullMode,
		p.uvScale.x,
		p.uvScale.y,
		p.uvSpeed.x,
		p.uvSpeed.y,
		p.opacity,
		p.opacityPower,
		p.emissiveIntensity,
		p.specularIntensity,
		p.specularPower,
		p.colorTint.x,
		p.colorTint.y,
		p.colorTint.z,
		p.colorTint.w,
		p.triplanarHeightScale,
		p.castsShadow);
}

// 자료에 따라 재정렬이 가능한 슬롯만 추린다. 그 외 슬롯의 제출 순서는 바꾸지 않는다.
static bool_t Sort_PlacementBatches(
	uint32_t levelIndex,
	const CMapAssetCatalog& catalog,
	vector<const MAP_BATCH_GROUP*>& orderedGroups,
	unordered_map<string, shared_ptr<Engine::CModel>>& stagedBatchModels,
	string* outFailure)
{
	vector<size_t> sortableSlots;
	vector<SORTABLE_MAP_GROUP> sortableGroups;

	for (size_t i = 0u; i < orderedGroups.size(); ++i)
	{
		const auto* asset = catalog.Find(std::get<0>(orderedGroups[i]->first));

		// 판단 1. asset의 멤버 modelRelativePath에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!asset || asset->materialOverrides.empty() ||
			!ranges::all_of(asset->materialOverrides, Is_OpaqueBackgroundMaterial))
		{
			continue;
		}

		sortableSlots.push_back(i);
		sortableGroups.push_back({orderedGroups[i], asset});
	}

	stable_sort(sortableGroups.begin(), sortableGroups.end(), Compare_MapGeometry);
	// CMapAssetManager::Stage_PlacementRuntime의 cohorts에서 asset, model를 함께 보관한다.
	struct MATERIAL_COHORT
	{
		const MAP_ASSET_ENTRY* asset;
		shared_ptr<Engine::CModel> model;
	};
	vector<MATERIAL_COHORT> cohorts;
	unordered_map<string, size_t> cohortByAsset;
	const SORTABLE_MAP_GROUP* previous = nullptr;

	// 판단 2. cohorts에 넣을 값은 sortableGroups의 각 항목에서 가져온다.
	for (auto& entry : sortableGroups)
	{
		if (!previous || previous->asset->modelRelativePath != entry.asset->modelRelativePath ||
			std::get<1>(previous->group->first) != std::get<1>(entry.group->first))
		{
			cohorts.clear();
			cohortByAsset.clear();
		}

		previous = &entry;

		if (const auto found = cohortByAsset.find(entry.asset->id); found != cohortByAsset.end())
		{
			entry.materialCohort = found->second;
			continue;
		}

		auto& model = stagedBatchModels[entry.asset->id];

		if (!model)
		{
			model = dynamic_pointer_cast<Engine::CModel>(
				CGameInstance::Get().Clone_Prototype(levelIndex, entry.asset->prototypeTag));
		}

		// 판단 2-1. model의 멤버 Can_BatchStaticLightingWith에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!model)
		{
			return Report_PlacementFailure(
				outFailure,
				"Model prototype clone failed",
				entry.asset->id,
				entry.group->second.front());
		}

		entry.materialCohort = cohorts.size();

		for (size_t i = 0u; i < cohorts.size(); ++i)
		{
			// 판단 2-2. 렌더 뱅크와 같은 조건으로 재질·지오메트리 호환성을 판정한다.
			// 표면 값, 텍스처 SRV, 레거시 상태를 비교하고 뱅크가
			// 관리하는 RNM·그림자 텍스처의 식별자 차이만 허용한다.
			if (Get_MapProfileKey(cohorts[i].asset->renderProfile) == Get_MapProfileKey(entry.asset->renderProfile) &&
				cohorts[i].model->Can_BatchStaticLightingWith(*model))
			{
				entry.materialCohort = i;
				break;
			}
		}

		if (entry.materialCohort == cohorts.size())
		{
			cohorts.push_back({entry.asset, model});
		}

		cohortByAsset.emplace(entry.asset->id, entry.materialCohort);
	}

	stable_sort(sortableGroups.begin(), sortableGroups.end(), Compare_MapMaterial);

	// 판단 3. 지원하지 않는 항목은 원래 슬롯을 유지한다. 런타임은 병합 직전에 최종
	// 카메라, 프로필, LOD, 점유 상태, 재질 호환성을 다시 검사한다.
	for (size_t i = 0u; i < sortableSlots.size(); ++i)
	{
		orderedGroups[sortableSlots[i]] = sortableGroups[i].group;
	}

	return true;
}

// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Stage_PlacementRuntime
bool_t CMapAssetManager::Stage_PlacementRuntime(
	uint32_t levelIndex,
	const CMapAssetCatalog& catalog,
	const vector<MAP_PLACEMENT_RECORD>& records,
	vector<MAP_RUNTIME_PLACED_ENTRY>& outPlacements,
	vector<MAP_RUNTIME_STATIC_BATCH_ENTRY>& outBatches,
	const MAP_FRUSTUM_CULLING_POLICY& frustumCulling,
	string* outFailure,
	const bool spatialChunks,
	const shared_ptr<MAP_STATIC_BATCH_FRAME_STATE>& frameState)
{
	if (outFailure)
	{
		outFailure->clear();
	}

	MAP_BATCH_GROUPS groups;

	for (const MAP_PLACEMENT_RECORD& record : records)
	{
		const MAP_ASSET_ENTRY* asset = catalog.Find(record.assetId);

		if (nullptr == asset)
		{
			return Report_PlacementFailure(outFailure, "Catalog lookup failed", record.assetId, &record);
		}

		if (!Is_BatchEligible(*asset))
		{
			continue;
		}

		const bool_t mirrored = record.signedScale.x * record.signedScale.y * record.signedScale.z < 0.f;

		// 공간 셀로 나눈 뒤에도 같은 에셋의 인스턴싱을 유지한다. 바람에 움직이는 식생도 여기에 포함한다.
		const int64_t cellX = Get_ChunkCell(record.position.x, spatialChunks);
		const int64_t cellZ = Get_ChunkCell(record.position.z, spatialChunks);
		groups[{record.assetId, mirrored, cellX, cellZ}].push_back(&record);
	}

	vector<const MAP_BATCH_GROUP*> orderedGroups;
	orderedGroups.reserve(groups.size());

	// 판단 1. orderedGroups에 넣을 값은 groups의 각 항목에서 가져온다.
	for (const auto& group : groups)
	{
		orderedGroups.push_back(&group);
	}

	// 공간 셀마다 임시 모델을 만들지 않고 지원하는 에셋당 하나의 불변
	// 복제본을 보관한다. 아래의 경계 조회에도 같은 복제본을 쓴다.
	unordered_map<string, shared_ptr<Engine::CModel>> stagedBatchModels;

	if (spatialChunks && !Sort_PlacementBatches(levelIndex, catalog, orderedGroups, stagedBatchModels, outFailure))
	{
		return false;
	}

	unordered_map<uint64_t, shared_ptr<CMapStaticBatchObject>> batchByPlacement;
	batchByPlacement.reserve(records.size());

	for (const auto* group : orderedGroups)
	{
		const auto& [key, placements] = *group;
		const MAP_ASSET_ENTRY* asset = catalog.Find(std::get<0>(key));

		// 판단 2. asset의 멤버 id에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == asset)
		{
			return Report_PlacementFailure(outFailure, "Batch catalog lookup failed", std::get<0>(key));
		}

		shared_ptr<Engine::CModel> model;

		if (const auto found = stagedBatchModels.find(asset->id); found != stagedBatchModels.end())
		{
			model = found->second;
		}
		else
		{
			model = dynamic_pointer_cast<Engine::CModel>(
				CGameInstance::Get().Clone_Prototype(levelIndex, asset->prototypeTag));
		}

		if (nullptr == model)
		{
			return Report_PlacementFailure(outFailure, "Model prototype clone failed", asset->id, placements.front());
		}

		if (!model->Has_LocalBounds())
		{
			continue;
		}

		CMapStaticBatchObject::DESC desc{};
		desc.PrototypeLevelIndex = levelIndex;
		desc.AssetId = asset->id;
		desc.AssetGroupId = asset->groupId;
		desc.ModelPrototypeTag = asset->prototypeTag;
		desc.RenderProfile = asset->renderProfile;
		desc.FrustumCulling = frustumCulling;
		desc.Mirrored = std::get<1>(key);
		desc.FrameState = frameState;
		desc.Instances.reserve(placements.size());

		bool_t batchIsValid = true;

		for (const MAP_PLACEMENT_RECORD* record : placements)
		{
			FMapStaticInstance instance{};

			// 판단 3. record의 멤버 placementId에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == record || FAILED(Build_StaticInstance(*asset, model, *record, instance)))
			{
				batchIsValid = false;
				break;
			}

			desc.Instances.push_back(instance);
		}

		if (!batchIsValid)
		{
			continue;
		}

		shared_ptr<CGameObject> gameObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					levelIndex,
					MAP_BATCH_PROTOTYPE,
					levelIndex,
					MAP_BATCH_LAYER,
					&desc,
					&gameObject)))
		{
			return Report_PlacementFailure(
				outFailure,
				"Static batch object creation failed",
				asset->id,
				placements.front());
		}

		shared_ptr<CMapStaticBatchObject> batch = dynamic_pointer_cast<CMapStaticBatchObject>(gameObject);

		if (nullptr == batch)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(levelIndex, MAP_BATCH_LAYER, gameObject);
			return Report_PlacementFailure(outFailure, "Static batch type mismatch", asset->id, placements.front());
		}

		outBatches.push_back({asset->id, std::get<1>(key), batch});

		for (const MAP_PLACEMENT_RECORD* record : placements)
		{
			const auto [iter, inserted] = batchByPlacement.emplace(record->placementId, batch);

			UNREFERENCED_PARAMETER(iter);

			if (!inserted)
			{
				return Report_PlacementFailure(outFailure, "Duplicate batch placement ID", asset->id, record);
			}
		}
	}

	outPlacements.reserve(records.size());

	for (const MAP_PLACEMENT_RECORD& record : records)
	{
		const auto batch = batchByPlacement.find(record.placementId);

		// 판단 4. batch가 batchByPlacement의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (batch != batchByPlacement.end())
		{
			MAP_RUNTIME_PLACED_ENTRY entry{};
			entry.record = record;
			entry.layerTag = MAP_BATCH_LAYER;
			entry.batch = batch->second;
			outPlacements.push_back(std::move(entry));
			continue;
		}

		MAP_RUNTIME_PLACED_ENTRY fallback{};

		if (!Create_Placement(levelIndex, catalog, record, fallback, frustumCulling))
		{
			return Report_PlacementFailure(outFailure, "Map object creation failed", record.assetId, &record);
		}

		outPlacements.push_back(std::move(fallback));
	}

	return outPlacements.size() == records.size();
}

// 대표 호출 위치 · CMapAssetManager::Clear
// 지정 레벨에서 개별 맵 배치와 정적 배치 객체를 각 레이어에서 제거하고 이에 대응하는 런타임 목록을 비운다.
void CMapAssetManager::Remove_PlacementRuntime(
	uint32_t levelIndex, vector<MAP_RUNTIME_PLACED_ENTRY>& placements, vector<MAP_RUNTIME_STATIC_BATCH_ENTRY>& batches)
{
	for (MAP_RUNTIME_PLACED_ENTRY& entry : placements)
	{
		if (nullptr != entry.object)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				levelIndex,
				entry.layerTag,
				static_pointer_cast<CGameObject>(entry.object));
		}
	}

	// 판단 1. 맵 배치는 독립 객체와 묶음 객체 양쪽에 등록될 수 있다. 런타임을 걷어낼 때 두 보관 목록을 모두 처리한다.
	for (MAP_RUNTIME_STATIC_BATCH_ENTRY& entry : batches)
	{
		if (nullptr != entry.object)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(
				levelIndex,
				MAP_BATCH_LAYER,
				static_pointer_cast<CGameObject>(entry.object));
		}
	}

	placements.clear();
	batches.clear();
}

// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Set_RuntimeVisible
// 개별 오브젝트는 가시성을 직접 바꾸고 배치 인스턴스는 placementId로 표시 여부를 바꾼다. 두 경로 모두 없으면 실패한다.
bool_t CMapAssetManager::Set_RuntimeVisible(MAP_RUNTIME_PLACED_ENTRY& entry, bool_t visible)
{
	// 판단 1. entry.object의 참조를 얻은 경우에만 멤버 Set_Visible에 접근한다.
	if (nullptr != entry.object)
	{
		entry.object->Set_Visible(visible);
		return true;
	}

	if (nullptr != entry.batch)
	{
		return SUCCEEDED(entry.batch->Set_InstanceVisible(entry.record.placementId, visible));
	}

	return false;
}

// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Load_Placements
// entry.object가 유효한 경우 true를 반환한다. entry.object의 Is_Visible 결과를 outVisible에 기록한다.
bool_t CMapAssetManager::Try_GetRuntimeVisible(const MAP_RUNTIME_PLACED_ENTRY& entry, bool_t& outVisible)
{
	// 판단 1. entry.object의 참조를 얻은 경우에만 멤버 Is_Visible에 접근한다.
	if (nullptr != entry.object)
	{
		outVisible = entry.object->Is_Visible();
		return true;
	}

	if (nullptr != entry.batch)
	{
		return SUCCEEDED(entry.batch->Try_GetInstanceVisible(entry.record.placementId, outVisible));
	}

	return false;
}

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Apply_CinematicSurroundings
bool_t CMapAssetManager::Set_RuntimeSuppressed(MAP_RUNTIME_PLACED_ENTRY& entry, bool_t suppressed)
{
	// 판단 1. entry.object의 참조를 얻은 경우에만 멤버 Set_StageSuppressed에 접근한다.
	if (nullptr != entry.object)
	{
		entry.object->Set_StageSuppressed(suppressed);
		return true;
	}

	if (nullptr != entry.batch)
	{
		return SUCCEEDED(entry.batch->Set_InstanceSuppressed(entry.record.placementId, suppressed));
	}

	return false;
}

// 배치가 개별 객체인지 배치 렌더 항목인지에 맞는 소유자에게 카메라 미리보기 억제 여부를 전달한다.
bool_t CMapAssetManager::Set_RuntimeCameraPreviewSuppressed(MAP_RUNTIME_PLACED_ENTRY& entry, const bool_t suppressed)
{
	// 판단 1. entry.object의 참조를 얻은 경우에만 멤버 Set_CameraPreviewSuppressed에 접근한다.
	if (nullptr != entry.object)
	{
		entry.object->Set_CameraPreviewSuppressed(suppressed);
		return true;
	}

	if (nullptr != entry.batch)
	{
		return SUCCEEDED(entry.batch->Set_InstanceCameraPreviewSuppressed(entry.record.placementId, suppressed));
	}

	return false;
}
// 대표 호출 위치 · MapTool_Helpers.cpp의 MapToolDetail::IsBatchEligible
bool_t CMapAssetManager::Is_BatchEligible(const MAP_ASSET_ENTRY& asset)
{
	// 캐릭터·소품용 원본 프로그램은 공유 액터 조명 패스에 재질별 렌더
	// 행을 제출한다. 맵 인스턴스 셰이더에는 그 행을 받을 입력이 없다.
	if (MAP_ASSET_RENDER_MODE::DEFERRED != asset.renderProfile.renderMode)
	{
		return false;
	}

	// 판단 1. asset.materialOverrides의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& material : asset.materialOverrides)
	{
		const auto& surface = material.surface;
		const bool_t changedMode = surface.renderMode != Engine::MODEL_SURFACE_RENDER_MODE::INHERIT &&
								   surface.renderMode != Engine::MODEL_SURFACE_RENDER_MODE::DEFERRED;
		const bool_t changedCull = surface.cullMode != Engine::MODEL_SURFACE_CULL_MODE::INHERIT &&
								   ((surface.cullMode == Engine::MODEL_SURFACE_CULL_MODE::CULL_BACK &&
									 asset.renderProfile.cullMode != MAP_ASSET_CULL_MODE::CULL_BACK) ||
									(surface.cullMode == Engine::MODEL_SURFACE_CULL_MODE::CULL_FRONT &&
									 asset.renderProfile.cullMode != MAP_ASSET_CULL_MODE::CULL_FRONT) ||
									(surface.cullMode == Engine::MODEL_SURFACE_CULL_MODE::TWO_SIDED &&
									 asset.renderProfile.cullMode != MAP_ASSET_CULL_MODE::TWO_SIDED));

		if (surface.family == Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER || changedMode || changedCull)
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · MapTool_Helpers.cpp의 MapToolDetail::BuildStaticInstance
// outInstance.PlacementId에 record.placementId 값을 기록한다.
HRESULT CMapAssetManager::Build_StaticInstance(
	const MAP_ASSET_ENTRY& asset,
	const shared_ptr<Engine::CModel>& model,
	const MAP_PLACEMENT_RECORD& record,
	FMapStaticInstance& outInstance)
{
	float4x4_t placementWorld{};

	if (!Compute_PlacementWorld(asset, model, record, placementWorld))
	{
		return E_FAIL;
	}

	const float3_t& minimum = model->Get_LocalBoundsMin();
	const float3_t& maximum = model->Get_LocalBoundsMax();
	const float3_t localCenter(
		(minimum.x + maximum.x) * 0.5f,
		(minimum.y + maximum.y) * 0.5f,
		(minimum.z + maximum.z) * 0.5f);
	const vector_t halfExtents = XMVectorSet(
		(maximum.x - minimum.x) * 0.5f,
		(maximum.y - minimum.y) * 0.5f,
		(maximum.z - minimum.z) * 0.5f,
		0.f);
	f32_t localRadius = XMVectorGetX(XMVector3Length(halfExtents));
	localRadius = localRadius > 0.05f ? localRadius : 0.05f;

	const matrix_t world = XMLoadFloat4x4(&placementWorld);
	matrix_t linearWorld = world;
	linearWorld.r[3] = XMVectorSet(0.f, 0.f, 0.f, 1.f);

	const f32_t determinant = XMVectorGetX(XMMatrixDeterminant(linearWorld));

	// 판단 1. determinant가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(determinant) || std::abs(determinant) < 0.000001f)
	{
		return E_FAIL;
	}

	const matrix_t worldInvTranspose = XMMatrixTranspose(XMMatrixInverse(nullptr, linearWorld));
	const f32_t maximumScale =
		(std::max)({std::abs(record.signedScale.x), std::abs(record.signedScale.y), std::abs(record.signedScale.z)});
	const f32_t worldRadius = localRadius * maximumScale * 1.02f + 0.05f;
	float3_t worldCenter{};

	XMStoreFloat3(&worldCenter, XMVector3TransformCoord(XMLoadFloat3(&localCenter), world));

	if (!Is_FiniteVector(worldCenter) || !std::isfinite(worldRadius) || worldRadius <= 0.f)
	{
		return E_FAIL;
	}

	outInstance = {};
	outInstance.PlacementId = record.placementId;
	outInstance.BakedLighting = record.bakedLighting;
	outInstance.SourceWind = record.sourceWind;
	outInstance.Visible = record.visible;
	outInstance.WorldBoundsCenter = worldCenter;
	outInstance.WorldBoundsRadius = worldRadius;
	XMStoreFloat4x4(&outInstance.World, world);
	XMStoreFloat4x4(&outInstance.WorldInvTranspose, worldInvTranspose);

	return S_OK;
}

// 대표 호출 위치 · CMapAssetManager::Build_StaticInstance
bool_t CMapAssetManager::Compute_PlacementWorld(
	const MAP_ASSET_ENTRY& asset,
	const shared_ptr<Engine::CModel>& model,
	const MAP_PLACEMENT_RECORD& record,
	float4x4_t& outWorld)
{
	// 판단 1. model의 멤버 Get_LocalBoundsMin에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == model || !model->Has_LocalBounds())
	{
		return false;
	}

	const float3_t& minimum = model->Get_LocalBoundsMin();
	const float3_t& maximum = model->Get_LocalBoundsMax();

	if (!Is_FiniteVector(minimum) || !Is_FiniteVector(maximum) || minimum.x > maximum.x || minimum.y > maximum.y ||
		minimum.z > maximum.z)
	{
		return false;
	}

	vector_t rotation = XMQuaternionNormalize(XMLoadFloat4(&record.rotationQuaternion));

	if (XMVectorGetW(rotation) < 0.f)
	{
		rotation = XMVectorNegate(rotation);
	}

	matrix_t world = XMMatrixScaling(record.signedScale.x, record.signedScale.y, record.signedScale.z) *
					 XMMatrixRotationQuaternion(rotation);

	float3_t worldOrigin = record.position;

	// 판단 2. MAP_ASSET_ANCHOR::BOTTOM_CENTER 상태에 들어온 경우의 동작은 XMVectorSet 호출로 처리한다.
	if (MAP_ASSET_ANCHOR::BOTTOM_CENTER == asset.anchor)
	{
		const vector_t localAnchor =
			XMVectorSet((minimum.x + maximum.x) * 0.5f, minimum.y, (minimum.z + maximum.z) * 0.5f, 1.f);
		float3_t anchorOffset{};

		XMStoreFloat3(&anchorOffset, XMVector3TransformCoord(localAnchor, world));
		worldOrigin.x -= anchorOffset.x;
		worldOrigin.y -= anchorOffset.y;
		worldOrigin.z -= anchorOffset.z;
	}

	world.r[3] = XMVectorSet(worldOrigin.x, worldOrigin.y, worldOrigin.z, 1.f);
	XMStoreFloat4x4(&outWorld, world);

	return true;
}
// Map Inspector, 레벨 편집 이력, 콜로세움 문이 같은 배치 객체에 자세를 반영한다.
CMapAssetManager::PLACEMENT_TRANSFORM_RESULT CMapAssetManager::Apply_PlacementTransform(
	const uint32_t levelIndex,
	const CMapAssetCatalog& catalog,
	MAP_RUNTIME_PLACED_ENTRY& entry,
	const MAP_PLACEMENT_RECORD& staged,
	string& outStatus)
{
	const MAP_ASSET_ENTRY* asset = catalog.Find(staged.assetId);

	if (nullptr == asset || staged.placementId != entry.record.placementId || staged.assetId != entry.record.assetId ||
		!CMapPlacementDocument::Is_Valid(staged, catalog))
	{
		outStatus = "Transform edit rejected by placement validation";
		return PLACEMENT_TRANSFORM_RESULT::REJECTED;
	}

	// 판단 1. entry.object의 참조를 얻은 경우에만 멤버 Set_PlacementTransform에 접근한다.
	if (nullptr != entry.object)
	{
		entry.object->Set_PlacementTransform(staged.position, staged.rotationQuaternion, staged.signedScale);

		// 판단 1-1. TRS만 편집한 경우 Movie나 환경이 정한 현재 가시성을 유지한다.
		if (staged.visible != entry.record.visible)
		{
			entry.object->Set_Visible(staged.visible);
		}

		entry.record = staged;
		return PLACEMENT_TRANSFORM_RESULT::APPLIED;
	}

	if (nullptr != entry.batch)
	{
		const auto slot = entry.batch->m_PlacementLookup.find(staged.placementId);

		// 판단 2. slot->second를 entry.batch->m_Instances의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (slot == entry.batch->m_PlacementLookup.end() || slot->second >= entry.batch->m_Instances.size())
		{
			outStatus = "Transform edit failed: the batch no longer owns this placement.";
			return PLACEMENT_TRANSFORM_RESULT::FAILED;
		}

		const FMapStaticInstance& previous = entry.batch->m_Instances[slot->second];
		const bool_t visible = staged.visible != entry.record.visible ? staged.visible : previous.Visible;
		const bool_t oldMirrored =
			entry.record.signedScale.x * entry.record.signedScale.y * entry.record.signedScale.z < 0.f;
		const bool_t newMirrored = staged.signedScale.x * staged.signedScale.y * staged.signedScale.z < 0.f;

		if (oldMirrored == newMirrored)
		{
			// 배치가 실제 그리는 모델의 preScale과 로컬 경계를 쓴다. 드래그마다 clone할 필요가 없다.
			const auto& model = entry.batch->m_pModelCom;
			FMapStaticInstance instance{};

			if (nullptr != model && SUCCEEDED(Build_StaticInstance(*asset, model, staged, instance)))
			{
				instance.Visible = visible;

				// 판단 3. entry.batch->Update_Instance의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 entry.record에 staged
				// 값을 저장한다.
				if (SUCCEEDED(entry.batch->Update_Instance(staged.placementId, instance)))
				{
					entry.record = staged;
					return PLACEMENT_TRANSFORM_RESULT::APPLIED;
				}
			}
		}
		else
		{
			/* 반전 여부가 바뀌면 필요한 배치 패스도 달라진다. 이번에는 독립
			   객체로 옮기고 다음 Reload에서 다시 배치로 묶는다. */
			MAP_RUNTIME_PLACED_ENTRY migrated{};

			if (Create_Placement(levelIndex, catalog, staged, migrated))
			{
				// 현재 슬롯을 숨기기 전에 새 객체에 실행 중인 표시 상태를 옮긴다.
				// 대상별 컷신 lease는 원래 슬롯과 TRS를 검증하므로 바뀐 객체로 복사하지 않는다.
				migrated.object->Set_Visible(visible);
				migrated.object->Set_StageSuppressed(previous.Suppressed);
				migrated.object->Set_CameraPreviewSuppressed(previous.CameraPreviewSuppressed);
				migrated.object->Set_CutsceneGeometryEnabled(
					entry.batch->m_FrameState && entry.batch->m_FrameState->colorProxyEnabled);
				migrated.object->Set_CutsceneGeometryPreviewMode(entry.batch->Get_CutsceneGeometryPreviewMode());

				if (SUCCEEDED(entry.batch->Set_InstanceVisible(staged.placementId, false)))
				{
					// Create_Placement에서 이미 복사한 record까지 넘겨 확정 후 할당을 피한다.
					entry = std::move(migrated);
					return PLACEMENT_TRANSFORM_RESULT::APPLIED;
				}

				// 원래 슬롯을 숨기지 못했으면 준비한 객체만 레이어에서 제거한다.
				CGameInstance::Get().Remove_GameObject_from_Layer(
					levelIndex,
					migrated.layerTag,
					static_pointer_cast<CGameObject>(migrated.object));
			}
		}
	}

	outStatus = "Transform edit failed; previous state preserved";

	return PLACEMENT_TRANSFORM_RESULT::FAILED;
}

// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Make_LayerTag
// 원본 레벨 식별자를 Layer_MapAsset_ 접두사에 연결해 엔진 레이어 태그를 만든다.
wstring CMapAssetManager::Make_LayerTag(const string& sourceLevel)
{
	wstring layerTag = L"Layer_MapAsset_";
	layerTag.append(sourceLevel.begin(), sourceLevel.end());

	return layerTag;
}

NS_END
