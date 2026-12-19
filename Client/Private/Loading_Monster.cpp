#include "Loading_Monster.h"
#include "Client_StdDefines.h"

// 몬스터 지원 상태·모델 재질 입력·preScale/yaw를 조회한다.
#include "ActorCatalog.h"

// 완성한 Model/CMonster 원형 묶음을 Engine 저장소에 넘긴다.
#include "GameInstance.h"
// catalog 모델을 animated CModel 원형으로 생성한다.
#include "Model.h"
// 여러 archetype이 함께 쓰는 CMonster GameObject 원형을 준비한다.
#include "Monster.h"
// 기존 include 경계를 유지한다. 이 본문은 경로 해석을 ActorCatalog에 맡긴다.
#include "RuntimeAssetRoot.h"

// 기존 include를 보존한다. 이 본문에는 filesystem 직접 호출이 없다.

// 준비 기록 검사부터 원형 등록까지 같은 서비스의 중복 준비를 막는다.
// Level별 archetype 준비 목록을 찾는다.
// 준비한 archetype과 공통 CMonster 원형 등록 Level을 기억한다.
// tag/원형 pair와 unique_ptr 소유권 이동을 사용한다.
// 등록 전 임시 원형 묶음을 소유한다.

// 프로세스 수명 준비 기록이다. lock은 이 서비스 호출을 직렬화하며 Engine 전체의 thread 안전성을 대신하지 않는다.
static mutex g_MonsterAssetMutex;
static unordered_map<uint32_t, unordered_set<string>> g_ReadyArchetypesByLevel;
static unordered_set<uint32_t> g_ReadyObjectLevels;
static constexpr const wchar_t* MONSTER_OBJECT_PROTOTYPE = L"Prototype_GameObject_MonsterPresentation";

NS_BEGIN(Client)

// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_For_ValtanArena
// g_ReadyArchetypesByLevel에서 iLevelIndex에 해당하는 항목을 제거한다. g_ReadyArchetypesByLevel에 erase를 전달한다. 이 단계에 사용하는 인자는 iLevelIndex이다.
void CLoading_Monster::Begin_LevelLoad(const uint32_t iLevelIndex)
{
	scoped_lock lock{g_MonsterAssetMutex};
	g_ReadyArchetypesByLevel.erase(iLevelIndex);
	g_ReadyObjectLevels.erase(iLevelIndex);
}

// Loader 또는 replicated spawn이 호출한다. supported 정의만 모델·공통 객체 원형을 준비한다.
// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_For_ValtanArena
HRESULT CLoading_Monster::Ensure_Prototypes(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint32_t iLevelIndex,
	const string_view archetypeId)
{
	if (nullptr == pDevice || nullptr == pContext || archetypeId.empty() || iLevelIndex >= ETOUI(LEVEL::END))
	{
		return E_INVALIDARG;
	}

	scoped_lock lock{g_MonsterAssetMutex};
	auto& readyArchetypes = g_ReadyArchetypesByLevel[iLevelIndex];

	if (readyArchetypes.contains(string(archetypeId)))
	{
		return S_FALSE;
	}

	const MONSTER_ACTOR_ENTRY* actor = CActorCatalog::Find_Monster(archetypeId);

	// 판단 1. actor의 멤버 modelAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == actor || actor->runtimeStatus != "supported")
	{
		return E_FAIL;
	}

	MODEL_ASSET_LOAD_DESC modelLoad;
	string materialStatus;

	// 판단 2. CModel::Create도 modelLoad를 사용하므로 먼저 Build_ModelLoadDescription의 결과를 확인한다. 이 경우에는 E_FAIL를
	// 반환한다.
	if (!CActorCatalog::Build_ModelLoadDescription(actor->modelAssetId, modelLoad, materialStatus))
	{
		return E_FAIL;
	}

	const matrix_t preTransform = XMMatrixScaling(actor->modelScale, actor->modelScale, actor->modelScale) *
								  XMMatrixRotationY(XMConvertToRadians(actor->modelYawDegrees));

	// 등록 전 자원은 임시 unique_ptr가 소유하므로 중간 준비 실패 시 정리된다.
	vector<pair<wstring, unique_ptr<CPrototype>>> staged;
	staged.emplace_back(
		Get_ModelPrototypeTag(archetypeId),
		CModel::Create(pDevice, pContext, MODEL::ANIM, modelLoad, preTransform));

	if (!g_ReadyObjectLevels.contains(iLevelIndex))
	{
		staged.emplace_back(MONSTER_OBJECT_PROTOTYPE, CMonster::Create(pDevice, pContext));
	}

	// 판단 3. 엔진이 전체 원형의 유효성과 태그 중복을 검사한 뒤 한 번에 등록한다.
	if (FAILED(CGameInstance::Get().Add_Prototypes(iLevelIndex, std::move(staged))))
	{
		return Fail_Loading(archetypeId, "Prototype registration failed.");
	}

	// Engine 등록이 성공한 뒤에만 준비 완료 기록을 추가한다.
	readyArchetypes.insert(string(archetypeId));
	g_ReadyObjectLevels.insert(iLevelIndex);

	return S_OK;
}

// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntitySpawn
// archetypeId에 “Prototype_Component_Model_Monster_” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
wstring CLoading_Monster::Get_ModelPrototypeTag(const string_view archetypeId)
{
	wstring result = L"Prototype_Component_Model_Monster_";
	result.reserve(result.size() + archetypeId.size());

	// 판단 1. result에 넣을 값은 archetypeId의 각 항목에서 가져온다.
	for (const char character : archetypeId)
	{
		result.push_back(static_cast<wchar_t>(static_cast<unsigned char>(character)));
	}

	return result;
}

// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntitySpawn
// MONSTER_OBJECT_PROTOTYPE에 보관한 포인터 값을 반환한다. 이 조회는 가리키는 자원의 소유권을 옮기지 않는다.
const wchar_t* CLoading_Monster::Get_GameObjectPrototypeTag()
{
	return MONSTER_OBJECT_PROTOTYPE;
}

NS_END
