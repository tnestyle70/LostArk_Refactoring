#include "DeployPropRuntime.h"
#include "Client_StdDefines.h"
#include "DeployPropObject.h"
#include "ActorCatalog.h"
#include "GameInstance.h"
#include "Model.h"

static constexpr const wchar_t* DEPLOY_PROP_PROTOTYPE = TEXT("Prototype_GameObject_DeployProp");
static constexpr const wchar_t* DEPLOY_PROP_LAYER = TEXT("Layer_DeployProps");

NS_BEGIN(Client)
// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_DeployPropCore
// 해당 검증에서 처리를 중단할 때 outStatus에 “Deploy prop prototype level index is invalid”를 기록하고 해당 요청을 종료한다.
bool_t CDeployPropRuntime::Ensure_ObjectPrototype(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, const uint32_t levelIndex, string& outStatus)
{
	if (levelIndex >= ETOUI(LEVEL::END))
	{
		outStatus = "Deploy prop prototype level index is invalid";
		return false;
	}

	if (FAILED(
			CGameInstance::Get()
				.Add_Prototype(levelIndex, DEPLOY_PROP_PROTOTYPE, CDeployPropObject::Create(pDevice, pContext))))
	{
		outStatus = "Deploy prop object prototype was rejected";
		return false;
	}

	outStatus = "Deploy prop prototypes ready";

	return true;
}

// 호출 위치 · Loader.cpp의 CLoader::Ready_DeployPropArea
bool_t CDeployPropRuntime::Ensure_AreaPrototypes(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint32_t levelIndex,
	const string& areaId,
	string& outStatus,
	const atomic_bool* cancellation,
	const function<void(const char_t*, const char_t*, const wchar_t*)>& onOperation,
	HRESULT* pFailureResult)
{
	// 판단 1. bool 호출자는 기존 계약을 유지하고 Loader는 실패를 발견한 이 경계의 코드를 함께 받는다.
	if (nullptr != pFailureResult)
	{
		*pFailureResult = E_FAIL;
	}

	if (levelIndex >= ETOUI(LEVEL::END) || areaId.empty())
	{
		if (nullptr != pFailureResult)
		{
			*pFailureResult = E_INVALIDARG;
		}

		outStatus = "Deploy prop area request is invalid";
		return false;
	}

	// 실패한 뒤 문자열을 만들지 않도록 작업을 시작하기 전에 Loader에 위치를 복사한다.
	// catalog/asset 소유 문자열을 잠시 빌리며 path 변환과 별도 할당을 하지 않는다.
	const auto reportOperation = [&](const char_t* operation, const char_t* assetId, const wchar_t* resourcePath)
	{
		if (onOperation)
		{
			onOperation(operation, assetId, resourcePath);
		}
	};

	CDeployPropCatalog catalog;

	reportOperation("deploy.catalog.load", areaId.c_str(), L"");

	if (!catalog.Load_Default(areaId))
	{
		outStatus = catalog.Get_Status();
		return false;
	}

	const matrix_t modelTransform = XMMatrixScaling(0.01f, 0.01f, 0.01f);

	for (const DEPLOY_PROP_ASSET_ENTRY& asset : catalog.Get_Assets())
	{
		if (cancellation && cancellation->load(std::memory_order_acquire))
		{
			if (nullptr != pFailureResult)
			{
				*pFailureResult = HRESULT_FROM_WIN32(ERROR_CANCELLED);
			}

			outStatus = "Deploy prop admission was cancelled";
			return false;
		}

		const MODEL modelKind = DEPLOY_PROP_MODEL_KIND::ANIM == asset.kind ? MODEL::ANIM : MODEL::NONANIM;
		MODEL_ASSET_LOAD_DESC intactLoad;

		reportOperation("deploy.intact.description", asset.id.c_str(), asset.intactRelativePath.c_str());

		if (!CActorCatalog::Build_ModelLoadDescription(
				asset.intactRelativePath.generic_string(),
				intactLoad,
				outStatus))
		{
			return false;
		}

		reportOperation("deploy.intact.model-create", asset.id.c_str(), asset.intactRelativePath.c_str());

		auto intactModel = CModel::Create(pDevice, pContext, modelKind, intactLoad, modelTransform);

		if (nullptr == intactModel)
		{
			outStatus = "Deploy prop model was rejected: " + asset.id;
			return false;
		}

		reportOperation("deploy.intact.prototype-register", asset.id.c_str(), asset.intactRelativePath.c_str());

		if (FAILED(CGameInstance::Get().Add_Prototype(levelIndex, asset.intactPrototypeTag, std::move(intactModel))))
		{
			outStatus = "Deploy prop model was rejected: " + asset.id;
			return false;
		}

		// A STATIC prop whose authored mutation ends at DESPAWNED owns no
		// fractured mesh, so there is no second prototype to admit for it.
		if (DEPLOY_PROP_MODEL_KIND::STATIC != asset.kind || asset.fracturedPrototypeTag.empty())
		{
			continue;
		}

		MODEL_ASSET_LOAD_DESC fracturedLoad;

		reportOperation("deploy.fractured.description", asset.id.c_str(), asset.fracturedRelativePath.c_str());

		if (!CActorCatalog::Build_ModelLoadDescription(
				asset.fracturedRelativePath.generic_string(),
				fracturedLoad,
				outStatus))
		{
			return false;
		}

		reportOperation("deploy.fractured.model-create", asset.id.c_str(), asset.fracturedRelativePath.c_str());

		auto fracturedModel = CModel::Create(pDevice, pContext, MODEL::NONANIM, fracturedLoad, modelTransform);

		if (nullptr == fracturedModel)
		{
			outStatus = "Deploy prop fractured model was rejected: " + asset.id;
			return false;
		}

		reportOperation("deploy.fractured.prototype-register", asset.id.c_str(), asset.fracturedRelativePath.c_str());

		if (FAILED(
				CGameInstance::Get().Add_Prototype(levelIndex, asset.fracturedPrototypeTag, std::move(fracturedModel))))
		{
			outStatus = "Deploy prop fractured model was rejected: " + asset.id;
			return false;
		}
	}

	reportOperation("deploy.object.prototype", areaId.c_str(), L"");

	const bool_t ready = Ensure_ObjectPrototype(pDevice, pContext, levelIndex, outStatus);

	if (ready && nullptr != pFailureResult)
	{
		*pFailureResult = S_OK;
	}

	return ready;
}

NS_END

CDeployPropRuntime& CDeployPropRuntime::operator=(CDeployPropRuntime&& other) noexcept
{
	// 판단 1. 자기 대입을 제외하고 기존 배치 런타임을 Clear한 뒤 other의 상태를 이동해 받는다.
	if (this == &other)
	{
		return *this;
	}

	Clear();
	Move_From(std::move(other));

	return *this;
}

NS_BEGIN(Client)
// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
// levelIndex, std::move(catalog)를 Load에 넘긴다.
bool_t CDeployPropRuntime::Load_Area(const uint32_t levelIndex, const string& areaId)
{
	CDeployPropCatalog catalog;

	// 판단 1. Load 호출은 Load_Default 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!catalog.Load_Default(areaId))
	{
		m_Status = catalog.Get_Status();
		return false;
	}

	return Load(levelIndex, std::move(catalog));
}

// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Stage_DeployProps
// catalog의 내용을 m_Catalog로 이동해 보관한다. catalog에서 placement.assetId에 대응하는 항목을 찾는다.
bool_t CDeployPropRuntime::Load(const uint32_t levelIndex, CDeployPropCatalog catalog)
{
	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (levelIndex >= ETOUI(LEVEL::END) || !catalog.Is_Ready() || catalog.Get_AreaId().empty())
	{
		m_Status = "DeployProp runtime input is invalid";
		return false;
	}

	vector<DEPLOY_RUNTIME_ENTRY> stagedEntries;
	unordered_map<uint64_t, size_t> stagedIndex;
	stagedEntries.reserve(catalog.Get_Placements().size());
	stagedIndex.reserve(catalog.Get_Placements().size());

	for (const DEPLOY_PROP_PLACEMENT& placement : catalog.Get_Placements())
	{
		const DEPLOY_PROP_ASSET_ENTRY* asset = catalog.Find(placement.assetId);

		// 판단 2. asset의 멤버 kind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == asset)
		{
			Remove_Entries(levelIndex, stagedEntries);
			m_Status = "DeployProp staging lost asset: " + placement.assetId;
			return false;
		}

		CDeployPropObject::DEPLOY_PROP_DESC desc{};
		desc.prototypeLevelIndex = levelIndex;
		desc.placement = placement;
		desc.modelKind = asset->kind;
		desc.intactPrototypeTag = asset->intactPrototypeTag;
		desc.fracturedPrototypeTag = asset->fracturedPrototypeTag;
		desc.emissiveIntensity = asset->emissiveIntensity;
		desc.deferredEmissiveOverlay = asset->deferredEmissiveOverlay;
		desc.animationRoles = asset->animationRoles;
		desc.strictAnimationRoles = asset->strictAnimationRoles;

		shared_ptr<CGameObject> gameObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					levelIndex,
					DEPLOY_PROP_PROTOTYPE,
					levelIndex,
					DEPLOY_PROP_LAYER,
					&desc,
					&gameObject)))
		{
			Remove_Entries(levelIndex, stagedEntries);
			m_Status = "DeployProp staging rolled back at: " + placement.sourcePlacementId;
			return false;
		}

		shared_ptr<CDeployPropObject> object = dynamic_pointer_cast<CDeployPropObject>(gameObject);

		// 판단 3. object의 멤버 Is_AnimBindPoseOnly에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == object)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(levelIndex, DEPLOY_PROP_LAYER, gameObject);
			Remove_Entries(levelIndex, stagedEntries);
			m_Status = "DeployProp clone type mismatch";
			return false;
		}

		const size_t entryIndex = stagedEntries.size();

		// 판단 4. stagedIndex의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 CGameInstance::Get을 호출한다.
		if (!stagedIndex.emplace(placement.runtimePlacementId, entryIndex).second)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(levelIndex, DEPLOY_PROP_LAYER, gameObject);
			Remove_Entries(levelIndex, stagedEntries);
			m_Status = "DeployProp runtime placement ID is duplicated";
			return false;
		}

		stagedEntries.push_back({placement, std::move(object)});
	}

	Clear();
	m_iLevelIndex = levelIndex;
	m_Catalog = std::move(catalog);
	m_Entries = std::move(stagedEntries);
	m_EntryIndex = std::move(stagedIndex);

	const size_t bindPoseOnly = static_cast<size_t>(std::count_if(
		m_Entries.begin(),
		m_Entries.end(),
		[](const DEPLOY_RUNTIME_ENTRY& entry)
		{
			return nullptr != entry.object && entry.object->Is_AnimBindPoseOnly();
		}));

	m_Status = "DeployProp committed: " + std::to_string(m_Catalog.Get_Assets().size()) + " assets, " +
			   std::to_string(m_Entries.size()) + " placements, " + std::to_string(bindPoseOnly) + " bind-pose-only";

	return true;
}
NS_END

#ifdef _DEBUG
// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldMeshInspectionInput
// result의 내용을 outSelection로 이동해 보관한다. m_Catalog에서 selected->placement.assetId에 대응하는 항목을 찾는다.
bool_t CDeployPropRuntime::Try_PickInspectionSurface(
	const float3_t& rayOrigin, const float3_t& rayDirection, DEPLOY_WORLD_MESH_PICK& outSelection) const
{
	const auto finite = [](const float3_t& value)
	{
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
	};

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!finite(rayOrigin) || !finite(rayDirection) || !Is_Loaded() ||
		CGameInstance::Get().Is_SceneEnvironmentReplaced())
	{
		return false;
	}

	const vector_t raw = XMLoadFloat3(&rayDirection);
	const f32_t lengthSquared = XMVectorGetX(XMVector3LengthSq(raw));

	// 판단 2. lengthSquared가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(lengthSquared) || lengthSquared <= 1.e-10f)
	{
		return false;
	}

	float3_t direction{};

	XMStoreFloat3(&direction, XMVector3Normalize(raw));
	f32_t nearest = (numeric_limits<f32_t>::max)();
	const DEPLOY_RUNTIME_ENTRY* selected = nullptr;
	uint32_t selectedMesh = 0u;
	string material;

	for (const auto& entry : m_Entries)
	{
		f32_t distance = nearest;
		uint32_t mesh = 0u;
		string name;

		if (entry.object &&
			entry.object->Try_PickInspectionSurface(rayOrigin, direction, nearest, distance, mesh, name) &&
			distance < nearest)
		{
			nearest = distance;
			selected = &entry;
			selectedMesh = mesh;
			material = std::move(name);
		}
	}

	// 판단 3. selected의 멤버 placement에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!selected)
	{
		return false;
	}

	const auto* asset = m_Catalog.Find(selected->placement.assetId);

	if (!asset)
	{
		return false;
	}

	DEPLOY_WORLD_MESH_PICK result;
	result.runtimePlacementId = selected->placement.runtimePlacementId;
	result.meshIndex = selectedMesh;
	XMStoreFloat3(&result.hitPosition, XMLoadFloat3(&rayOrigin) + XMLoadFloat3(&direction) * nearest);

	if (!finite(result.hitPosition))
	{
		return false;
	}

	result.areaId = m_Catalog.Get_AreaId();
	result.sourcePlacementId = selected->placement.sourcePlacementId;
	result.assetId = selected->placement.assetId;
	result.modelKind = asset->kind;
	result.state = selected->object->Get_State();
	result.modelAssetId = (asset->kind == DEPLOY_PROP_MODEL_KIND::STATIC && result.state == DEPLOY_PROP_STATE::FRACTURED
							   ? asset->fracturedRelativePath
							   : asset->intactRelativePath)
							  .generic_string();
	result.materialName = std::move(material);
	outSelection = std::move(result);

	return true;
}
#endif

NS_BEGIN(Client)
// 이동 표면을 고른 결과가 유한한 위치일 때만 outPosition을 갱신한다. 결과를 만들지 못하면 false다.
// 직접 호출 위치 · CLevel_KoukuSaydonArena::Initialize(Level_KoukuSaydonArena.cpp), CLevel_ValtanArena::Initialize(Level_ValtanArena.cpp).
bool_t CDeployPropRuntime::Try_PickMovementSurface(
	const float3_t& rayOrigin, const float3_t& rayDirection, const f32_t maxDistance, float3_t& outPosition) const
{
	const auto finite = [](const float3_t& value)
	{
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
	};

	// 판단 1. maxDistance가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!finite(rayOrigin) || !finite(rayDirection) || !std::isfinite(maxDistance) || maxDistance < 0.f ||
		CGameInstance::Get().Is_SceneEnvironmentReplaced())
	{
		return false;
	}

	const vector_t ray = XMLoadFloat3(&rayDirection);
	const f32_t length = XMVectorGetX(XMVector3Length(ray));

	if (!std::isfinite(length) || length <= 1.e-8f)
	{
		return false;
	}

	float3_t direction{};

	XMStoreFloat3(&direction, ray / length);
	f32_t nearest = maxDistance;
	bool_t hit = false;

	for (const auto& entry : m_Entries)
	{
		f32_t distance = nearest;

		if (entry.object && entry.object->Try_PickMovementSurface(rayOrigin, direction, nearest, distance) &&
			distance < nearest)
		{
			nearest = distance;
			hit = true;
		}
	}

	if (!hit || !std::isfinite(nearest) || nearest < 0.f)
	{
		return false;
	}

	float3_t position{};

	XMStoreFloat3(&position, XMLoadFloat3(&rayOrigin) + XMLoadFloat3(&direction) * nearest);

	if (!finite(position))
	{
		return false;
	}

	outPosition = position;

	return true;
}

// 대표 호출 위치 · CDeployPropRuntime::Load
// m_Entries, m_EntryIndex에 보관한 항목을 비운다.
void CDeployPropRuntime::Clear()
{
	// 판단 1. m_iLevelIndex < ETOUI(LEVEL::END)에 따라 실행 대상이 갈린다. 이 조건이면 Remove_Entries 호출로 진행하고 반대쪽은
	// m_Entries.clear 호출을 수행한다.
	if (m_iLevelIndex < ETOUI(LEVEL::END))
	{
		Remove_Entries(m_iLevelIndex, m_Entries);
	}
	else
	{
		m_Entries.clear();
	}

	m_iLevelIndex = ETOUI(LEVEL::END);
	m_EntryIndex.clear();
	m_Catalog = CDeployPropCatalog{};
	m_Status = "DeployProp runtime not loaded";
}

// 호출 위치 · MapTool_Area.cpp의 CMapTool::Handle_LevelTransition
// m_Entries, m_EntryIndex에 보관한 항목을 비운다.
void CDeployPropRuntime::Reset_ClearedLevelTracking()
{
	m_iLevelIndex = ETOUI(LEVEL::END);
	m_Entries.clear();
	m_EntryIndex.clear();
	m_Catalog = CDeployPropCatalog{};
	m_Status = "DeployProp level resources were cleared";
}

// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Apply_DestructionPreview
// runtimePlacementId를 키로 m_EntryIndex에서 대상 항목을 찾아 이후 처리 대상을 결정한다.
bool_t CDeployPropRuntime::Set_State(const uint64_t runtimePlacementId, const DEPLOY_PROP_STATE state)
{
	const auto iter = m_EntryIndex.find(runtimePlacementId);

	// 판단 1. iter->second를 m_Entries의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iter == m_EntryIndex.end() || iter->second >= m_Entries.size() || nullptr == m_Entries[iter->second].object)
	{
		m_Status = "DeployProp runtime placement ID is unknown";
		return false;
	}

	if (!m_Entries[iter->second].object->Set_State(state))
	{
		m_Status = "DeployProp presentation rejected the requested state";
		return false;
	}

	return true;
}

// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
// placementStates가 비어 있는 경우 false를 반환한다.
bool_t CDeployPropRuntime::Set_States(const vector<pair<uint64_t, DEPLOY_PROP_STATE>>& placementStates)
{
	// 판단 1. placementStates에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (placementStates.empty())
	{
		m_Status = "DeployProp state transaction is empty";
		return false;
	}

	// CDeployPropRuntime::Set_States의 staged에서 object, previousState를 함께 보관한다.
	struct STAGED_STATE final
	{
		shared_ptr<CDeployPropObject> object;
		DEPLOY_PROP_STATE previousState = DEPLOY_PROP_STATE::INTACT;
		DEPLOY_PROP_STATE targetState = DEPLOY_PROP_STATE::INTACT;
		bool_t applied = false;
	};
	vector<STAGED_STATE> staged;
	staged.reserve(placementStates.size());
	unordered_map<uint64_t, bool_t> uniqueIds;
	uniqueIds.reserve(placementStates.size());

	for (const auto& [placementId, targetState] : placementStates)
	{
		if (targetState != DEPLOY_PROP_STATE::INTACT && targetState != DEPLOY_PROP_STATE::FRACTURED &&
			targetState != DEPLOY_PROP_STATE::DESPAWNED)
		{
			m_Status = "DeployProp state transaction has an invalid state";
			return false;
		}

		const auto iter = m_EntryIndex.find(placementId);

		// 판단 2. iter->second를 m_Entries의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (0u == placementId || !uniqueIds.emplace(placementId, true).second || iter == m_EntryIndex.end() ||
			iter->second >= m_Entries.size() || nullptr == m_Entries[iter->second].object)
		{
			m_Status = "DeployProp state transaction has an unknown member";
			return false;
		}

		const shared_ptr<CDeployPropObject>& object = m_Entries[iter->second].object;
		staged.push_back({object, object->Get_State(), targetState, false});
	}

	for (size_t index = 0u; index < staged.size(); ++index)
	{
		staged[index].applied = staged[index].previousState != staged[index].targetState;

		if (staged[index].object->Set_State(staged[index].targetState))
		{
			continue;
		}

		bool_t rollbackSucceeded = true;

		for (size_t rollback = index + 1u; rollback-- > 0u;)
		{
			if (staged[rollback].applied)
			{
				rollbackSucceeded =
					staged[rollback].object->Set_State(staged[rollback].previousState) && rollbackSucceeded;
			}
		}

		m_Status = rollbackSucceeded ? "DeployProp state transaction rolled back"
									 : "DeployProp state transaction rollback failed";
		return false;
	}

	m_Status = "DeployProp state transaction committed: " + std::to_string(staged.size()) + " placements";

	return true;
}

// 대표 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Commit_StagedDocument
// updates가 비어 있는 경우 false를 반환한다.
bool_t CDeployPropRuntime::Set_SurfacePresentations(const vector<DEPLOY_SURFACE_PRESENTATION_UPDATE>& updates)
{
	// 판단 1. updates에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (updates.empty())
	{
		m_Status = "DeployProp surface presentation transaction is empty";
		return false;
	}

	// CDeployPropRuntime::Set_SurfacePresentations의 staged에서 object, previous를 함께 보관한다.
	struct STAGED_PRESENTATION final
	{
		shared_ptr<CDeployPropObject> object;
		DEPLOY_SURFACE_PRESENTATION_PACKET previous{};
		DEPLOY_SURFACE_PRESENTATION_PACKET target{};
	};
	vector<STAGED_PRESENTATION> staged;
	staged.reserve(updates.size());
	unordered_map<uint64_t, bool_t> uniqueIds;
	uniqueIds.reserve(updates.size());

	// 판단 2. staged에 넣을 값은 updates의 각 항목에서 가져온다.
	for (const DEPLOY_SURFACE_PRESENTATION_UPDATE& update : updates)
	{
		const uint64_t placementId = update.first;
		const auto iter = m_EntryIndex.find(placementId);

		// 판단 2-1. iter->second를 m_Entries의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (0u == placementId || !uniqueIds.emplace(placementId, true).second || iter == m_EntryIndex.end() ||
			iter->second >= m_Entries.size() || nullptr == m_Entries[iter->second].object)
		{
			m_Status = "DeployProp surface presentation transaction has an unknown member";
			return false;
		}

		const shared_ptr<CDeployPropObject>& object = m_Entries[iter->second].object;
		staged.push_back({object, object->Get_SurfacePresentation(), update.second});
	}

	for (size_t index = 0u; index < staged.size(); ++index)
	{
		if (staged[index].object->Apply_SurfacePresentation(staged[index].target))
		{
			continue;
		}

		bool_t rollbackSucceeded = true;

		for (size_t rollback = index; rollback-- > 0u;)
		{
			rollbackSucceeded =
				staged[rollback].object->Apply_SurfacePresentation(staged[rollback].previous) && rollbackSucceeded;
		}

		m_Status = rollbackSucceeded ? "DeployProp surface presentation transaction rolled back"
									 : "DeployProp surface presentation transaction rollback failed";
		return false;
	}

	m_Status =
		"DeployProp surface presentation transaction committed: " + std::to_string(staged.size()) + " placements";

	return true;
}

// 대표 호출 위치 · MapEffectPlayer.cpp의 CMapEffectPlayer::Restore_CurrentSurfaceBaselines
// runtimePlacementId를 키로 m_EntryIndex에서 대응 항목을 찾는다.
bool_t CDeployPropRuntime::Get_SurfacePresentation(
	const uint64_t runtimePlacementId, DEPLOY_SURFACE_PRESENTATION_PACKET& outPacket) const
{
	const auto iter = m_EntryIndex.find(runtimePlacementId);

	// 판단 1. iter->second를 m_Entries의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iter == m_EntryIndex.end() || iter->second >= m_Entries.size() || nullptr == m_Entries[iter->second].object)
	{
		return false;
	}

	outPacket = m_Entries[iter->second].object->Get_SurfacePresentation();

	return true;
}

// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Set_DeployPhase
// 입력 state를 m_Entries[index].object->Set_State에 전달한다.
bool_t CDeployPropRuntime::Set_State_All(const DEPLOY_PROP_STATE state)
{
	vector<DEPLOY_PROP_STATE> previousStates;
	previousStates.reserve(m_Entries.size());

	// 판단 1. previousStates에 넣을 값은 m_Entries의 각 항목에서 가져온다.
	for (const DEPLOY_RUNTIME_ENTRY& entry : m_Entries)
	{
		// 판단 1-1. entry.object의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == entry.object)
		{
			m_Status = "DeployProp runtime contains an empty object";
			return false;
		}

		previousStates.push_back(entry.object->Get_State());
	}

	for (size_t index = 0; index < m_Entries.size(); ++index)
	{
		if (m_Entries[index].object->Set_State(state))
		{
			continue;
		}

		for (size_t rollback = 0; rollback < index; ++rollback)
		{
			m_Entries[rollback].object->Set_State(previousStates[rollback]);
		}

		m_Status = "DeployProp state transaction rolled back";
		return false;
	}

	return true;
}

// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Refresh_CameraPreviewSurroundings
// placementIds가 비어 있는 경우 false를 반환한다.
bool_t CDeployPropRuntime::Set_CameraPreviewSuppressed(const vector<uint64_t>& placementIds, const bool_t suppressed)
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (placementIds.empty())
	{
		m_Status = "DeployProp camera preview selection is empty";
		return false;
	}

	unordered_set<uint64_t> uniqueIds;
	uniqueIds.reserve(placementIds.size());
	vector<shared_ptr<CDeployPropObject>> targets;
	targets.reserve(placementIds.size());

	// 판단 2. targets에 넣을 값은 placementIds의 각 항목에서 가져온다.
	for (const uint64_t placementId : placementIds)
	{
		const auto iter = m_EntryIndex.find(placementId);

		// 판단 2-1. iter->second를 m_Entries의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (0u == placementId || !uniqueIds.emplace(placementId).second || iter == m_EntryIndex.end() ||
			iter->second >= m_Entries.size() || nullptr == m_Entries[iter->second].object)
		{
			m_Status = "DeployProp camera preview has an unknown or duplicate member";
			return false;
		}

		targets.push_back(m_Entries[iter->second].object);
	}

	for (const shared_ptr<CDeployPropObject>& target : targets)
	{
		target->Set_CameraPreviewSuppressed(suppressed);
	}

	m_Status = string("DeployProp camera preview ") + (suppressed ? "hidden: " : "restored: ") +
			   std::to_string(targets.size()) + " placements";

	return true;
}

// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Refresh_CameraPreviewSurroundings
// entry.placement.runtimePlacementId 항목을 outPlacementIds 끝에 추가해 수집한 순서를 보존한다.
void CDeployPropRuntime::Collect_PlacementIds(vector<uint64_t>& outPlacementIds) const
{
	outPlacementIds.clear();
	outPlacementIds.reserve(m_Entries.size());

	// 판단 1. outPlacementIds에 넣을 값은 m_Entries의 각 항목에서 가져온다.
	for (const DEPLOY_RUNTIME_ENTRY& entry : m_Entries)
	{
		if (0u != entry.placement.runtimePlacementId && nullptr != entry.object)
		{
			outPlacementIds.push_back(entry.placement.runtimePlacementId);
		}
	}
}

// 대표 호출 위치 · WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play
// runtimePlacementId를 키로 m_EntryIndex에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
shared_ptr<CDeployPropObject> CDeployPropRuntime::Find(const uint64_t runtimePlacementId) const
{
	const auto iter = m_EntryIndex.find(runtimePlacementId);

	return iter != m_EntryIndex.end() && iter->second < m_Entries.size() ? m_Entries[iter->second].object : nullptr;
}

// 대표 호출 위치 · CDeployPropRuntime::Load
// entries가 소유한 배치 소품들을 지정 레벨의 소품 레이어에서 제거하고 목록을 비워 런타임 참조를 해제한다.
void CDeployPropRuntime::Remove_Entries(const uint32_t levelIndex, vector<DEPLOY_RUNTIME_ENTRY>& entries)
{
	// 판단 1. entries에는 개별 적용 대상이 들어 있다. Remove_GameObject_from_Layer 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (DEPLOY_RUNTIME_ENTRY& entry : entries)
	{
		// 판단 1-1. Remove_GameObject_from_Layer 호출에 필요한 entry의 조건을 먼저 확인한다. nullptr == entry.object인 경우에는 다음
		// 항목으로 넘어간다.
		if (nullptr == entry.object)
		{
			continue;
		}

		CGameInstance::Get().Remove_GameObject_from_Layer(
			levelIndex,
			DEPLOY_PROP_LAYER,
			static_pointer_cast<CGameObject>(entry.object));
	}

	entries.clear();
}

// 호출 위치 · CDeployPropRuntime::CDeployPropRuntime
// other.m_Catalog의 내용을 m_Catalog로 이동해 보관한다.
void CDeployPropRuntime::Move_From(CDeployPropRuntime&& other) noexcept
{
	m_iLevelIndex = std::exchange(other.m_iLevelIndex, ETOUI(LEVEL::END));
	m_Catalog = std::move(other.m_Catalog);
	m_Entries = std::move(other.m_Entries);
	m_EntryIndex = std::move(other.m_EntryIndex);
	m_Status = std::move(other.m_Status);
	other.m_Entries.clear();
	other.m_EntryIndex.clear();
	other.m_Status = "DeployProp runtime moved";
}
// other가 보유하던 배치 런타임을 Move_From으로 새 객체에 인계한다.
CDeployPropRuntime::CDeployPropRuntime(CDeployPropRuntime&& other) noexcept
{
	Move_From(std::move(other));
}
CDeployPropRuntime::~CDeployPropRuntime()
{
	Clear();
}
NS_END
