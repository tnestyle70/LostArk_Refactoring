#include "Loading_Npc.h"
#include "Client_StdDefines.h"
#include "ActorCatalog.h"
#include "EffectV2_Runtime.h"
#include "EffectFailureDiagnostic.h"
#include "GameInstance.h"
#include "Model.h"
#include "Npc.h"
#include "EstherSummon.h"
#include "WaterpangActor.h"
#include "ModelPreviewActor.h"
#include "RuntimeAssetRoot.h"

NS_BEGIN(Client)

static mutex g_NpcAssetMutex;
static map<uint32_t, set<string, std::less<>>> g_ReadyArchetypes;
static map<uint32_t, set<string, std::less<>>> g_ReadyAnimSets;
static map<uint32_t, set<wstring>> g_ReadyObjectRoles;
constexpr const wchar_t* TOWN_OBJECT_TAG = L"Prototype_GameObject_Npc";
constexpr const wchar_t* ESTHER_OBJECT_TAG = L"Prototype_GameObject_EstherSummon";
constexpr const wchar_t* WATERPANG_OBJECT_TAG = L"Prototype_GameObject_WaterpangActor";
constexpr const wchar_t* MODEL_PREVIEW_OBJECT_TAG = L"Prototype_GameObject_ModelPreviewActor";

// 직접 호출 위치 · CLoading_Npc::Ensure_ModelPreviewObjectPrototype(Loading_Npc.cpp), CLoading_Npc::Ensure_ObjectPrototype(Loading_Npc.cpp), CLoading_Npc::Ensure_WaterpangObjectPrototype(Loading_Npc.cpp).
template <typename TActor>
static HRESULT Ensure_ActorObjectPrototype(
	ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context, const uint32_t levelIndex, const wchar_t* tag)
{
	if (!device || !context || levelIndex >= ETOUI(LEVEL::END))
	{
		return E_INVALIDARG;
	}

	scoped_lock<mutex> lock{g_NpcAssetMutex};
	auto& ready = g_ReadyObjectRoles[levelIndex];

	if (ready.contains(tag))
	{
		return S_FALSE;
	}

	auto prototype = TActor::Create(device, context);

	// 판단 1. 호출자가 선택한 구체 역할의 원형만 등록한다. 실패하면 준비 기록을 남기지 않아 재시도가 가능하다.
	if (!prototype || FAILED(CGameInstance::Get().Add_Prototype(levelIndex, tag, std::move(prototype))))
	{
		return E_FAIL;
	}

	ready.insert(tag);

	return S_OK;
}

// 대표 호출 위치 · CLoading_Npc::Ensure_Prototypes (반환값을 modelTag에 저장)
// stem가 비어 있는 경우 빈 값을 반환한다.
static Engine::wstring_t Derive_ModelTag(const string& modelAssetId)
{
	const std::filesystem::path assetPath(modelAssetId);
	const wstring stem = assetPath.stem().wstring();

	if (stem.empty())
	{
		return {};
	}

	return Engine::wstring_t(TEXT("Prototype_Component_Model_")) + stem;
}

// 호출 위치 · CLoading_Npc::Ensure_Prototypes
// stem가 비어 있는 경우 빈 값을 반환한다.
static Engine::wstring_t Derive_AnimSetTag(const string& animationSetId)
{
	const std::filesystem::path assetPath(animationSetId);
	const wstring stem = assetPath.stem().wstring();

	if (stem.empty())
	{
		return {};
	}

	return Engine::wstring_t(TEXT("Prototype_Component_Model_AnimSet_")) + stem;
}

static constexpr float NPC_MODEL_PRESCALE_ROOT_CHAIN = 0.0001f;
static constexpr float NPC_MODEL_PRESCALE_CENTIMETRE = 0.01f;

/* Every retail NPC WModel starts with RootNode -> a child node that carries a x100 scale (and
   the Z-up to Y-up turn), so the fixed 0.0001 pre-scale below turns centimetre vertices into
   metres. A composite NPC cooked without that node (the Bern3 ship NPCs) is plain centimetres
   and needs 0.01; with 0.0001 it would stand 1.3 cm tall and never be seen. The choice is read
   from the model itself: no RootNode bone at all and a unit-scale bone under the root. A model that
   still has RootNode always keeps 0.0001, so no retail NPC can switch even if bone order differed. */
// 호출 위치 · CLoading_Npc::Ensure_Prototypes (반환값을 preScale에 저장)
// 0.f 값을 인자 outRootChildScale에 기록한다.
static float Resolve_NpcModelPreScale(const Engine::CModel& model, float& outRootChildScale)
{
	outRootChildScale = 0.f;

	if (model.Find_BoneIndex("RootNode") >= 0)
	{
		return NPC_MODEL_PRESCALE_ROOT_CHAIN;
	}

	Engine::matrix_t rootChild{};

	// 판단 1. RootNode가 없는 모델은 자식 휴식 행렬의 실제 축 배율을 확인해 센티미터 모델과 루트 체인 배율을 구별한다. 필요한 행렬을 읽지 못하면 지정 대체값을 쓴다.
	if (!model.Get_BoneRestLocalMatrix(1u, rootChild))
	{
		return NPC_MODEL_PRESCALE_ROOT_CHAIN;
	}

	outRootChildScale = DirectX::XMVectorGetX(DirectX::XMVector3Length(rootChild.r[0]));

	return (outRootChildScale > 0.5f && outRootChildScale < 2.f) ? NPC_MODEL_PRESCALE_CENTIMETRE
																 : NPC_MODEL_PRESCALE_ROOT_CHAIN;
}

// 호출 위치 · CLoader::Ready_For_CharacterSelect(Loader.cpp)
// g_ReadyArchetypes에서 iLevelIndex에 해당하는 항목을 제거한다.
void CLoading_Npc::Begin_LevelLoad(const uint32_t iLevelIndex)
{
	scoped_lock<mutex> lock{g_NpcAssetMutex};
	g_ReadyArchetypes.erase(iLevelIndex);
	g_ReadyAnimSets.erase(iLevelIndex);
	g_ReadyObjectRoles.erase(iLevelIndex);
}

// 호출 위치 · CClientReplication::Create_WaterpangNpcPlayer(ClientReplication.cpp)
HRESULT CLoading_Npc::Ensure_Prototypes(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint32_t iLevelIndex,
	const string_view archetypeId)
{
	if (nullptr == pDevice || nullptr == pContext || iLevelIndex >= ETOUI(LEVEL::END) || archetypeId.empty())
	{
		return E_INVALIDARG;
	}

	scoped_lock<mutex> lock{g_NpcAssetMutex};
	const auto readyLevel = g_ReadyArchetypes.find(iLevelIndex);

	if (readyLevel != g_ReadyArchetypes.end() && readyLevel->second.contains(archetypeId))
	{
		return S_FALSE;
	}

	const NPC_ACTOR_ENTRY* actor = CActorCatalog::Find_Npc(archetypeId);

	// 판단 1. actor의 멤버 modelAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == actor || actor->runtimeStatus != "supported" || actor->clientPresentationId.empty())
	{
		return E_FAIL;
	}

	const wstring_t modelTag = Derive_ModelTag(actor->modelAssetId);

	if (modelTag.empty())
	{
		return E_FAIL;
	}

	const std::filesystem::path modelPath = CRuntimeAssetRoot::Resolve(actor->modelAssetId);

	// 판단 2. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 E_FAIL를 반환한다.
	if (modelPath.empty())
	{
		return E_FAIL;
	}

	Engine::MODEL_ASSET_LOAD_DESC modelLoad;
	string materialStatus;

	// 판단 3. CModel::Create도 modelLoad를 사용하므로 먼저 Build_ModelLoadDescription의 결과를 확인한다. 이 경우에는 E_FAIL를
	// 반환한다.
	if (!CActorCatalog::Build_ModelLoadDescription(actor->modelAssetId, modelLoad, materialStatus))
	{
		Write_EffectFailureDiagnostic("npc.model.material", materialStatus);
		return E_FAIL;
	}

	matrix_t preTransform = XMMatrixScaling(0.0001f, 0.0001f, 0.0001f) * XMMatrixRotationY(XMConvertToRadians(-90.f));

	unique_ptr<CModel> bodyModel = CModel::Create(pDevice, pContext, MODEL::ANIM, modelLoad, preTransform);

	if (nullptr == bodyModel)
	{
		return E_FAIL;
	}

	/* Pick the pre-scale from the model's own root node (see Resolve_NpcModelPreScale). Only a
	   model without the retail x100 root node is loaded a second time. */
	{
		float rootChildScale = 0.f;
		const float preScale = Resolve_NpcModelPreScale(*bodyModel, rootChildScale);

		if (preScale != NPC_MODEL_PRESCALE_ROOT_CHAIN)
		{
			preTransform = XMMatrixScaling(preScale, preScale, preScale) * XMMatrixRotationY(XMConvertToRadians(-90.f));
			bodyModel = CModel::Create(pDevice, pContext, MODEL::ANIM, modelLoad, preTransform);

			if (nullptr == bodyModel)
			{
				return E_FAIL;
			}

			Write_EffectFailureDiagnostic(
				"npc.model.unit",
				"archetype=" + string(archetypeId) + " model=" + actor->modelAssetId +
					" rootChildScale=" + std::to_string(rootChildScale) + " preScale=" + std::to_string(preScale) +
					" (centimetre WModel without the retail x100 root node)");
		}
	}

	wstring_t animSetTag;
	unique_ptr<CModel> newAnimSet;
	bool_t animSetAlreadyReady = false;

	if (!actor->animationSetId.empty())
	{
		animSetTag = Derive_AnimSetTag(actor->animationSetId);

		if (animSetTag.empty())
		{
			return E_FAIL;
		}

		const auto animSets = g_ReadyAnimSets.find(iLevelIndex);
		animSetAlreadyReady = animSets != g_ReadyAnimSets.end() && animSets->second.contains(actor->animationSetId);
		shared_ptr<CModel> existingAnimSet;
		const CModel* pAnimSet = nullptr;

		if (animSetAlreadyReady)
		{
			existingAnimSet =
				dynamic_pointer_cast<CModel>(CGameInstance::Get().Clone_Prototype(iLevelIndex, animSetTag));
			pAnimSet = existingAnimSet.get();
		}
		else
		{
			const std::filesystem::path animSetPath = CRuntimeAssetRoot::Resolve(actor->animationSetId);

			if (animSetPath.empty())
			{
				return E_FAIL;
			}

			newAnimSet = CModel::Create(pDevice, pContext, MODEL::ANIM, animSetPath.string().c_str(), preTransform);
			pAnimSet = newAnimSet.get();
		}

		if (nullptr == pAnimSet || FAILED(bodyModel->Attach_AnimationSet(*pAnimSet)))
		{
			return E_FAIL;
		}
	}

	vector<pair<wstring, unique_ptr<CPrototype>>> staged;
	staged.reserve(3u);

	if (nullptr != newAnimSet)
	{
		staged.emplace_back(animSetTag, std::move(newAnimSet));
	}

	staged.emplace_back(modelTag, std::move(bodyModel));

	const auto objectTag = Get_ObjectPrototypeTag(archetypeId);
	const bool_t needsObjectPrototype = !g_ReadyObjectRoles[iLevelIndex].contains(objectTag);

	if (needsObjectPrototype)
	{
		// 같은 NPC catalog라도 에스더 소환과 마을 배치는 별도의 Clone 타입을 갖는다.
		unique_ptr<CPrototype> prototype;

		if (actor->shaderProfile == "esther")
		{
			prototype = CEstherSummon::Create(pDevice, pContext);
		}
		else
		{
			prototype = CNpc::Create(pDevice, pContext);
		}

		staged.emplace_back(objectTag, std::move(prototype));
	}

	// 판단 4. 엔진이 전체 원형의 유효성과 태그 중복을 검사한 뒤 한 번에 등록한다.
	if (FAILED(CGameInstance::Get().Add_Prototypes(iLevelIndex, std::move(staged))))
	{
		return Fail_Loading(archetypeId, "Prototype registration failed.");
	}

	g_ReadyArchetypes[iLevelIndex].insert(string(archetypeId));

	if (!actor->animationSetId.empty() && !animSetAlreadyReady)
	{
		g_ReadyAnimSets[iLevelIndex].insert(actor->animationSetId);
	}

	if (needsObjectPrototype)
	{
		g_ReadyObjectRoles[iLevelIndex].insert(objectTag);
	}

	CEffectV2Runtime::Prewarm_Archetype(pDevice, pContext, string(archetypeId));

	return S_OK;
}

// 호출 위치 · CLoading_Npc::Ensure_Prototypes
// actor->shaderProfile == "esther" 조건을 만족하는 경우 ESTHER_OBJECT_TAG를 반환한다. 그 밖에는 TOWN_OBJECT_TAG를 반환한다.
wstring_t CLoading_Npc::Get_ObjectPrototypeTag(const string_view archetypeId)
{
	const auto* actor = CActorCatalog::Find_Npc(archetypeId);

	// 판단 1. actor의 멤버 shaderProfile에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!actor)
	{
		return {};
	}

	return actor->shaderProfile == "esther" ? ESTHER_OBJECT_TAG : TOWN_OBJECT_TAG;
}

// CNpc 형식과 대상 레벨을 공통 액터 원형 준비 경로에 전달한다.
HRESULT CLoading_Npc::Ensure_ObjectPrototype(
	ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context, const uint32_t levelIndex)
{
	return Ensure_ActorObjectPrototype<CNpc>(device, context, levelIndex, TOWN_OBJECT_TAG);
}

// 호출 위치 · CClientReplication::Create_WaterpangNpcPlayer(ClientReplication.cpp)
// device, context, levelIndex를 Ensure_ActorObjectPrototype<CWaterpangActor>에 넘긴다.
HRESULT CLoading_Npc::Ensure_WaterpangObjectPrototype(
	ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context, const uint32_t levelIndex)
{
	return Ensure_ActorObjectPrototype<CWaterpangActor>(device, context, levelIndex, WATERPANG_OBJECT_TAG);
}

// WATERPANG_OBJECT_TAG에 보관한 값을 반환해 호출자가 현재 상태를 확인하게 한다.
wstring_t CLoading_Npc::Get_WaterpangObjectPrototypeTag()
{
	return WATERPANG_OBJECT_TAG;
}

// 호출 위치 · CEffect_Tool_V2::Spawn_VehicleTarget(Effect_Tool_V2.cpp)
// device, context, levelIndex를 Ensure_ActorObjectPrototype<CModelPreviewActor>에 넘긴다.
HRESULT CLoading_Npc::Ensure_ModelPreviewObjectPrototype(
	ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context, const uint32_t levelIndex)
{
	return Ensure_ActorObjectPrototype<CModelPreviewActor>(device, context, levelIndex, MODEL_PREVIEW_OBJECT_TAG);
}

// MODEL_PREVIEW_OBJECT_TAG에 보관한 값을 반환해 호출자가 현재 상태를 확인하게 한다.
wstring_t CLoading_Npc::Get_ModelPreviewObjectPrototypeTag()
{
	return MODEL_PREVIEW_OBJECT_TAG;
}

// NPC 자원 준비 표의 뮤텍스를 잡은 상태에서 해당 레벨에 원형 ID가 등록됐는지 확인한다.
bool_t CLoading_Npc::Is_Ready(const uint32_t iLevelIndex, const string_view archetypeId)
{
	scoped_lock<mutex> lock{g_NpcAssetMutex};
	const auto readyLevel = g_ReadyArchetypes.find(iLevelIndex);

	return readyLevel != g_ReadyArchetypes.end() && readyLevel->second.contains(archetypeId);
}

// 호출 위치 · CClientReplication::Create_WaterpangNpcPlayer(ClientReplication.cpp)
// actor가 null인 경우 빈 값을 반환한다. 입력 archetypeId를 CActorCatalog::Find_Npc에 전달한다.
Engine::wstring_t CLoading_Npc::Get_ModelPrototypeTag(const string_view archetypeId)
{
	const NPC_ACTOR_ENTRY* actor = CActorCatalog::Find_Npc(archetypeId);

	// 판단 1. actor의 멤버 modelAssetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == actor)
	{
		return {};
	}

	return Derive_ModelTag(actor->modelAssetId);
}

NS_END
