#include "Loader.h"
#include "Client_StdDefines.h"
#include "Engine_VertexTypes.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "ActorCatalog.h"
#include "Camera_Free.h"
#include "Body_Valtan.h"
#include "CharacterCatalog.h"
#include "CharacterSpec.h"
#include "EquipmentPresentationService.h"
#include "ItemCatalog.h"
#include "MaharakaWaterpangPresentation.h"
#include "Model.h"
#include "PlayerSkillCatalog.h"
#include "CharacterSelectionState.h"
#include "ClassSelectionPresentation.h"
#include "DeployPropCatalog.h"
#include "DeployPropObject.h"
#include "DeployPropRuntime.h"
#include "Loading_EffectCatalog.h"
#include "Loading_EffectJob.h"
#include "Loading_Effect.h"
#include "LevelRegistry.h"
#include "MapAssetObject.h"
#include "MapAssetPreview.h"
#include "Loading_Map.h"
#include "MapAssetManager.h"
#include "MapStaticBatchObject.h"
#include "MapStaticChunkObject.h"
#include "WorldSequencePlayer.h"
#include "WorldSequenceObject.h"
#include "NetworkManager.h"
#include "Loading_Monster.h"
#include "Loading_BossKoukuSaydon.h"
#include "Loading_NpcPlacement.h"
#include "Loading_Npc.h"
#include "Loading_Vehicle.h"
#include "Loading_Character.h"
#include "RuntimeAssetRoot.h"
#include "Trigger_Box.h"
#include "Valtan.h"
#include "Loading_BossValtan.h"

#ifdef _DEBUG
#include "MapEditorWorkspaceService.h"
#endif

#include <new>
#include <format>

NS_BEGIN(Client)
using LostArk::Shared::MAHARAKA_WATERPANG_AI_NPCS;
using LostArk::Shared::Is_Supported_Playable_Character_Class;

// 생성과 초기화

// Create가 장치 COM 참조를 보관한다. worker는 Initialize가 입력 snapshot을 준비한 뒤 시작한다.
CLoader::CLoader(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CLoading(move(pDevice), move(pContext))
{
}

// 소유한 worker가 this를 더 이상 참조하지 않도록 Free를 거쳐 소멸한다.
CLoader::~CLoader()
{
	Free();
}

// Effect job을 만들지 않는 기존 진입점이다. 상태와 worker 생성은 공통 overload에 위임한다.
HRESULT CLoader::Initialize(const LEVEL eNextLevelID)
{
	return Initialize(eNextLevelID, 0u, 0u);
}

// 로드 대상·Effect 입력을 검증하고 catalog snapshot을 고정한 뒤 worker를 만든다.
// Create가 실패한 임시 Loader를 소멸시키며, 먼저 시작한 worker까지 정리한다.
HRESULT CLoader::Initialize(
	const LEVEL eNextLevelID, const uint64_t iEffectLoadJobEpoch, const uint64_t iEffectCatalogRevision)
{
	if (m_LevelWorker.joinable() || m_EffectWorker.joinable())
	{
		return HRESULT_FROM_WIN32(ERROR_BUSY);
	}

	// 판단 1. 정적 등록표에 있는 목적지만 시작한다. 실행할 준비 함수는 워커에서 고른다.
	if (nullptr == CLevelRegistry::Find(eNextLevelID))
	{
		return E_INVALIDARG;
	}

	if ((0u == iEffectLoadJobEpoch) != (0u == iEffectCatalogRevision))
	{
		return E_INVALIDARG;
	}

	if (0u != iEffectLoadJobEpoch)
	{
		m_pEffectLoadJob = make_shared<CEffectLoadPreparationJob>();
		string JobStatus;

		if (nullptr == m_pEffectLoadJob ||
			!m_pEffectLoadJob->Open(iEffectLoadJobEpoch, iEffectCatalogRevision, JobStatus))
		{
			m_pEffectLoadJob.reset();
			return E_FAIL;
		}
	}

	// 판단 2. 로비는 입장 승인이 필요 없다. 나머지 목적지는 워커가 사용할 입력을 먼저 고정한다.
	if (eNextLevelID != LEVEL::LOBBY)
	{
		if (const HRESULT result = Capture_CharacterInputs(eNextLevelID); FAILED(result))
		{
			return result;
		}
	}

	m_eNextLevelID = eNextLevelID;
	m_iResult.store(S_FALSE, memory_order_release);

	return Start_Workers();
}

static void Add_MaharakaClasses(vector<CHARACTER_CLASS_ID>& selectedClass)
{
	// 판단 1. 입력을 고정할 때와 모델 원형을 만들 때 동일한 AI 직업을 중복 없이 포함한다.
	for (const auto aiClass : {CHARACTER_CLASS_ID::GUARDIANKNIGHT, CHARACTER_CLASS_ID::LANCE_MASTER})
	{
		if (find(selectedClass.begin(), selectedClass.end(), aiClass) == selectedClass.end())
		{
			selectedClass.push_back(aiClass);
		}
	}
}

// F1에서 저작본을 다시 열어도 워커가 참조하는 직업과 스킬 데이터는 바뀌지 않는다.
HRESULT CLoader::Capture_CharacterInputs(const LEVEL eNextLevelID)
{
	// 판단 1. 최초 조회가 공유 목록을 만들기 때문에 메인 스레드에서 초기화한다.
	if (!CActorCatalog::Initialize())
	{
		return E_FAIL;
	}

	m_ePreparedCharacterClass = CNetworkManager::Get().Get_LocalCharacterClass();

	if (!Is_Supported_Playable_Character_Class(m_ePreparedCharacterClass))
	{
		Set_Status(TEXT("Character preparation rejected: Server admission has no supported class."));
		return E_INVALIDARG;
	}

	vector<CHARACTER_CLASS_ID> selectedClass = {m_ePreparedCharacterClass};

	// 판단 2. LEVEL::MAHARAKA 상태에 들어온 경우의 동작은 Add_MaharakaClasses 호출로 처리한다.
	if (eNextLevelID == LEVEL::MAHARAKA)
	{
		Add_MaharakaClasses(selectedClass);

		if (FAILED(Capture_MaharakaAvatars()))
		{
			return E_FAIL;
		}
	}

	span<const CHARACTER_CLASS_ID> preparationClasses = selectedClass;
#ifndef _DEBUG
	// 제품 선택 화면은 직업을 바꾸기 전에 전체 목록을 준비한다.
	if (eNextLevelID == LEVEL::CHARACTER_SELECT)
	{
		preparationClasses = CCharacterCatalog::CHARACTER_SELECT_CLASSES;
	}
#endif

	for (const auto characterClass : preparationClasses)
	{
		auto input = CLoading_Character::Capture_AuthoringInput(characterClass);

		if (!input)
		{
			return E_FAIL;
		}

		m_CharacterAuthoringInputs.emplace(characterClass, move(input));
	}

	return S_OK;
}

// 워터팡 참가 슬롯별 머리와 의상의 외형 ID만 복사한다. 모델은 레벨 워커에서 준비한다.
HRESULT CLoader::Capture_MaharakaAvatars()
{
	for (unsigned slot = 0u; slot < 12u; ++slot)
	{
		string item = slot % 2u ? "AVATAR_LANCEMASTER_MOKOKO_036" : "AVATAR_GUARDIANKNIGHT_MOKOKO_036";

		if (slot / 2u)
		{
			item += "-" + to_string(slot / 2u);
		}

		// 판단 1. m_MaharakaAvatarVisualSetIds에 넣을 값은 {"_HEAD", "_OUTFIT"}의 각 항목에서 가져온다.
		for (const char* suffix : {"_HEAD", "_OUTFIT"})
		{
			const auto* definition = CItemCatalog::Find_ById(item + suffix);

			// 판단 1-1. definition의 멤버 strVisualSetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!definition || definition->strVisualSetId.empty())
			{
				return E_FAIL;
			}

			m_MaharakaAvatarVisualSetIds.push_back(definition->strVisualSetId);
		}
	}

	return S_OK;
}

// 이펙트 워커를 먼저 시작한다.
HRESULT CLoader::Start_Workers()
{
	// 판단 1. 재사용 중인 장치가 단일 스레드 전용이면 레벨에서 이어서 준비한다.
	if (m_pEffectLoadJob && (m_pDevice->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) == 0u)
	{
		try
		{
			m_EffectWorker = thread(&CLoader::Run_EffectWorker, this);
		}
		catch (const exception&)
		{
			// 워커를 시작하지 못하면 Start_Loading이 레벨 준비 뒤 이펙트를 이어서 처리한다.
		}
	}

	try
	{
		m_LevelWorker = thread(&CLoader::Start_Loading, this);
	}
	catch (...)
	{
		Request_Cancellation();
		m_iResult.store(E_FAIL, memory_order_release);
		return E_FAIL;
	}

	return S_OK;
}

// 로딩 화면이 읽는 결과

// 한 프레임의 로딩 문구를 UI가 소유할 UTF-8 문자열로 변환한다.

static string To_Utf8(const tchar_t* pText)
{
	if (nullptr == pText || L'\0' == *pText)
	{
		return {};
	}

	const int characterCount = static_cast<int>(wcslen(pText));
	const int byteCount = WideCharToMultiByte(CP_UTF8, 0, pText, characterCount, nullptr, 0, nullptr, nullptr);

	if (byteCount <= 0)
	{
		return {};
	}

	string result(static_cast<size_t>(byteCount), '\0');

	WideCharToMultiByte(CP_UTF8, 0, pText, characterCount, result.data(), byteCount, nullptr, nullptr);

	return result;
}

// Loading 화면이 한 번의 lock에서 단계·수량·경과 시간을 복사한다. UTF-8 변환은 lock 밖에서 수행한다.
CLoader::PROGRESS_SNAPSHOT CLoader::Get_ProgressSnapshot() const
{
	PROGRESS_SNAPSHOT Snapshot;
	tchar_t Status[MAX_PATH]{};
	{
		lock_guard<mutex> lock(m_StatusMutex);

		wcsncpy_s(Status, m_szLoadingText, _TRUNCATE);
		Snapshot.iCompleted = m_iProgressCompleted;
		Snapshot.iTotal = m_iProgressTotal;
		Snapshot.iPhaseIndex = m_iPhaseIndex;
		Snapshot.iPhaseCount = m_iPhaseCount;

		const auto elapsed = chrono::steady_clock::now() - m_ProgressPhaseStarted;
		Snapshot.iElapsedMs = static_cast<uint64_t>(chrono::duration_cast<chrono::milliseconds>(elapsed).count());
	}
	Snapshot.strStatus = To_Utf8(Status);

	return Snapshot;
}

#ifdef _DEBUG
// Debug 창 제목을 현재 준비 문구로 갱신한다. worker 상태 조회용이며 로딩을 진행시키지 않는다.
void CLoader::Print_Text()
{
	tchar_t status[MAX_PATH]{};

	Copy_Status(status, size(status));
	SetWindowText(g_hWnd, status);
}
#endif

// 레벨·이펙트 워커

// 레벨 워커가 목적지 준비 함수를 실행하고 이펙트 워커의 결과까지 합친다.
// 메인 스레드가 S_FALSE를 대기로 읽으므로, 성공 코드는 S_OK로 통일하고 실패 코드는 그대로 공개한다.
HRESULT CLoader::Start_Loading()
{
	CScopedEngineMessages workerMessages;
	const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	HRESULT result = apartment;

	// 판단 1. apartment의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 result에 Start_LevelLoading() 값을 저장한다.
	if (SUCCEEDED(apartment))
	{
		result = Start_LevelLoading();
	}

	if (FAILED(result))
	{
		Request_Cancellation();
	}

	if (m_EffectWorker.joinable())
	{
		// 메인 스레드는 계속 큐를 소비한다. Effect worker가 종료된 후 최종 HRESULT를 읽는다.
		const DWORD waited = WaitForSingleObject(m_EffectWorker.native_handle(), INFINITE);

		if (WAIT_OBJECT_0 != waited)
		{
			if (!TerminateProcess(GetCurrentProcess(), ERROR_INVALID_HANDLE))
			{
				terminate();
			}

			__assume(0);
		}

		const HRESULT effectResult = m_iEffectResult.load(memory_order_acquire);

		// 판단 2. Level 자체가 먼저 실패하면 그 코드를 보존한다. Effect에서 촉발한 취소는 실제 Effect 실패로 설명한다.
		if (SUCCEEDED(result) || (result == HRESULT_FROM_WIN32(ERROR_CANCELLED) && FAILED(effectResult)))
		{
			result = effectResult;
		}
	}
	else if (SUCCEEDED(result) && nullptr != m_pEffectLoadJob)
	{
		result = Start_EffectLoading();
	}

	if (SUCCEEDED(result) && m_isCancellationRequested.load(memory_order_acquire))
	{
		result = HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	if (FAILED(result))
	{
		Request_Cancellation();
	}

	if (SUCCEEDED(apartment))
	{
		CoUninitialize();
	}

	const HRESULT finalResult = SUCCEEDED(result) ? S_OK : result;

	m_iResult.store(finalResult, memory_order_release);

	return finalResult;
}

// 레벨별 준비가 반환한 HRESULT를 유지한다. 예외가 스레드 진입점을 벗어나지 않게 처리한다.
HRESULT CLoader::Start_LevelLoading()
{
	try
	{
		// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Loader.LevelLoad");
		// 판단 1. 작업을 시작할 때 선택한 목적 레벨에 맞는 준비 함수를 호출한다. 이 선택이 워커가 등록할 리소스와 원형을 결정한다.
		switch (m_eNextLevelID)
		{
		case LEVEL::LOBBY:
			return Ready_For_Lobby();
		case LEVEL::CHARACTER_SELECT:
			return Ready_For_CharacterSelect();
		case LEVEL::BERN:
			return Ready_For_Bern();
		case LEVEL::VALTAN_ARENA:
			return Ready_For_ValtanArena();
		case LEVEL::KOUKUSAYDON_ARENA:
			return Ready_For_KoukuSaydonArena();
		case LEVEL::DEVELOPMENT:
			return Ready_For_Development();
		case LEVEL::MAHARAKA:
			return Ready_For_Maharaka();
		case LEVEL::COLOSSEUM:
			return Ready_For_Colosseum();
		default:
			return E_INVALIDARG;
		}
	}
	catch (const bad_alloc&)
	{
		return E_OUTOFMEMORY;
	}
	catch (...)
	{
		return E_FAIL;
	}
}

// 각 워커에서 COM을 준비한다. 결과는 레벨 워커가 읽고 join은 Free만 담당한다.
void CLoader::Run_EffectWorker()
{
	CScopedEngineMessages workerMessages;
	const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	HRESULT result = apartment;

	// 판단 1. apartment의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 result에 Start_EffectLoading() 값을 저장한다.
	if (SUCCEEDED(apartment))
	{
		result = Start_EffectLoading();
		CoUninitialize();
	}

	m_iEffectResult.store(result, memory_order_release);

	if (FAILED(result))
	{
		Request_Cancellation();
	}
}

HRESULT CLoader::Start_EffectLoading()
{
	HRESULT result;

	try
	{
		// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Loader.EffectPreparation");
		result = CLoading_Effect::Run_ProductPreparationWorker(
			m_pDevice,
			m_pContext,
			m_pEffectLoadJob,
			&m_isCancellationRequested,
			&m_EffectBatch);
	}
	catch (const bad_alloc&)
	{
		return E_OUTOFMEMORY;
	}
	catch (...)
	{
		return E_FAIL;
	}

	if (FAILED(result) && m_pEffectLoadJob)
	{
		try
		{
			const auto failure = m_pEffectLoadJob->Get_FirstFailure();

			if (failure && FAILED(static_cast<HRESULT>(failure->iRootCode)))
			{
				return static_cast<HRESULT>(failure->iRootCode);
			}
		}
		catch (...)
		{
			// 판단 1. 상세 정보 복사에 실패해도 워커가 반환한 오류 코드는 보존한다.
		}
	}

	return result;
}

// 목적 레벨별 준비 순서

// Level별 Ready_For의 임시 준비 범위다. Commit 전 이탈하면 해당 Level의 등록 자원을 정리한다.
// 여기서 외부 catalog나 표시 서비스의 모든 상태까지 되돌리는 것은 아니다.
class CLoader::CLevelResourceRollbackScope final
{
public:
	explicit CLevelResourceRollbackScope(const uint32_t iLevelIndex) : m_iLevelIndex{iLevelIndex}
	{
	}

	~CLevelResourceRollbackScope()
	{
		// 판단 1. 레벨 자원이 커밋되지 않은 채 범위를 벗어나면 해당 레벨에 등록한 원형을 회수한다.
		if (m_isCommitted)
		{
			return;
		}

		(void)CGameInstance::Get().Clear_Resources(m_iLevelIndex);
	}

	CLevelResourceRollbackScope(const CLevelResourceRollbackScope&) = delete;

	CLevelResourceRollbackScope& operator=(const CLevelResourceRollbackScope&) = delete;

	void Commit()
	{
		m_isCommitted = true;
	}

private:
	uint32_t m_iLevelIndex = {};
	bool_t m_isCommitted = false;
};

// 로비의 저장 캐릭터 카드가 나중에 사용할 공용 렌더링 원형만 준비한다. 성공 전 실패는 로비 자원을 정리한다.
HRESULT CLoader::Ready_For_Lobby()
{
	CLevelResourceRollbackScope rollback(ETOUI(LEVEL::LOBBY));

	Declare_Phases(3u);
	Set_Status(TEXT("LOBBY: stage selection UI"));

	// 처음 열린 캐릭터 카드가 저장한 직업을 준비한다. Lobby가 직업 모델을 미리 읽지 않아도 공용 렌더링 원형은 필요하다.
	const uint32_t iLevelIndex = ETOUI(LEVEL::LOBBY);

	CLoading_Character::Begin_LevelLoad(iLevelIndex);

	if (FAILED(Ready_StaticMeshShader(iLevelIndex)))
	{
		return E_FAIL;
	}

	if (FAILED(Ready_AnimatedMeshShader(iLevelIndex)))
	{
		return E_FAIL;
	}

	// 판단 1. Ready_Character_Shared_Prototypes의 성공을 전제로 Set_Status이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를
	// 중단한다.
	if (FAILED(Ready_Character_Shared_Prototypes(iLevelIndex)))
	{
		return E_FAIL;
	}

	Set_Status(TEXT("Lobby loading complete"));

	rollback.Commit();

	return S_OK;
}

// 캐릭터 선택 맵·직업 원형과 선택적 연출을 준비한다. 필수 실패는 rollback하며 선택적 배경·탈것이 없어도 진행한다.
HRESULT CLoader::Ready_For_CharacterSelect()
{
	const uint32_t iLevelIndex = ETOUI(LEVEL::CHARACTER_SELECT);

	Ready_CharacterSelectNpcPresentation(iLevelIndex);
	CLevelResourceRollbackScope rollback(iLevelIndex);

	const CLIENT_LEVEL_DESCRIPTOR* entry = CLevelRegistry::Find(LEVEL::CHARACTER_SELECT);

	if (!entry || !entry->pMapAreaId)
	{
		return E_INVALIDARG;
	}

	Declare_Phases(9u);
	Set_Status(TEXT("CHARACTER SELECT: visual map"));

	if (const HRESULT result = Ready_RequiredMap(iLevelIndex, *entry); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("CHARACTER SELECT: playable classes"));

	if (const HRESULT result = Ready_CharacterSelectClasses(iLevelIndex); FAILED(result))
	{
		return result;
	}

	// 선택 자원은 누락돼도 입장할 수 있다. 워커 취소 요청은 다음 단계로 넘기지 않는다.
	Set_Status(TEXT("CHARACTER SELECT: esther summon presentation"));
	Ready_EstherSummonPresentation(iLevelIndex);
	Ready_CharacterSelectVehicles(iLevelIndex);

	Set_Status(TEXT("CHARACTER SELECT: class selection cinematics"));

	if (FAILED(Ready_CharacterSelectBackgrounds(iLevelIndex, *entry)))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	// 판단 1. Ready_OptionalWorldSequence의 성공을 전제로 Set_Status이 이어진다. 실패 경로에서는
	// HRESULT_FROM_WIN32(ERROR_CANCELLED)를 반환해 후속 단계를 중단한다.
	if (FAILED(Ready_OptionalWorldSequence(iLevelIndex, *entry)))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	Set_Status(TEXT("Character Select loading complete"));
	rollback.Commit();

	return S_OK;
}

// 베른은 NPC 배치 읽기에 성공한 뒤 등록된 맵 범위와 승인 직업을 준비한다. 탈것은 선택적으로 미리 읽는다.
HRESULT CLoader::Ready_For_Bern()
{
	CLoading_Npc::Begin_LevelLoad(ETOUI(LEVEL::BERN));
	CLoading_NpcPlacement::Begin_LevelLoad(ETOUI(LEVEL::BERN));

	// 판단 1. CLoading_NpcPlacement::Load의 성공을 전제로 rollback이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를 중단한다.
	if (FAILED(CLoading_NpcPlacement::Load(ETOUI(LEVEL::BERN), "BERN")))
	{
		return E_FAIL;
	}

	CLevelResourceRollbackScope rollback(ETOUI(LEVEL::BERN));

	Declare_Phases(7u);
	Set_Status(TEXT("BERN: world catalog and placements"));

	const CLIENT_LEVEL_DESCRIPTOR* pEntry = CLevelRegistry::Find(LEVEL::BERN);

	if (nullptr == pEntry || nullptr == pEntry->pMapAreaId)
	{
		return E_FAIL;
	}

	if (const HRESULT result = Ready_RequiredMap(ETOUI(LEVEL::BERN), *pEntry); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("BERN: session character bundle"));

	if (const HRESULT result = Ready_PlayableCharacter(ETOUI(LEVEL::BERN)); FAILED(result))
	{
		return result;
	}

	CLoading_Vehicle::Begin_LevelLoad(ETOUI(LEVEL::BERN));
#ifndef _DEBUG
	Set_Status(TEXT("BERN: vehicle presentation"));
	for (const VEHICLE_ACTOR_ENTRY& vehicle : CActorCatalog::Get_Vehicles())
	{
		(void)CLoading_Vehicle::Ensure_Prototypes(m_pDevice, m_pContext, ETOUI(LEVEL::BERN), vehicle.vehicleId);
	}
#endif
	Set_Status(TEXT("Bern loading complete"));
	rollback.Commit();

	return S_OK;
}

// 발탄 맵·승인 직업·보스·Deploy를 필수 준비하고 몬스터·Esther·원본 연출을 각 선택적 경계에서 준비한다.
HRESULT CLoader::Ready_For_ValtanArena()
{
	// 퇴장 때 지운 레벨별 Prototype과 NPC 준비 캐시의 수명을 맞춰 재입장에서도 에스더를 다시 등록한다.
	CLoading_Npc::Begin_LevelLoad(ETOUI(LEVEL::VALTAN_ARENA));
	CLoading_BossValtan::Begin_LevelLoad(ETOUI(LEVEL::VALTAN_ARENA));
	CLoading_NpcPlacement::Begin_LevelLoad(ETOUI(LEVEL::VALTAN_ARENA));
	(void)CLoading_NpcPlacement::Load(ETOUI(LEVEL::VALTAN_ARENA), "VALTAN_ARENA");
	CLoading_Monster::Begin_LevelLoad(ETOUI(LEVEL::VALTAN_ARENA));
	CLevelResourceRollbackScope rollback(ETOUI(LEVEL::VALTAN_ARENA));

	Declare_Phases(10u);
	Set_Status(TEXT("VALTAN: arena map"));

	const CLIENT_LEVEL_DESCRIPTOR* pEntry = CLevelRegistry::Find(LEVEL::VALTAN_ARENA);

	// 판단 1. pEntry의 멤버 pMapAreaId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pEntry || nullptr == pEntry->pMapAreaId)
	{
		return E_FAIL;
	}

	if (const HRESULT result = Ready_RequiredMap(ETOUI(LEVEL::VALTAN_ARENA), *pEntry); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("VALTAN: network player rendering"));

	if (const HRESULT result = Ready_PlayableCharacter(ETOUI(LEVEL::VALTAN_ARENA)); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("VALTAN: server-authoritative boss presentation"));

	if (const HRESULT result = Ready_ValtanPresentation(ETOUI(LEVEL::VALTAN_ARENA)); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("VALTAN: monster presentation warmup"));

	for (const MONSTER_ACTOR_ENTRY& monster : CActorCatalog::Get_Monsters())
	{
		// 판단 2. 이번 순회의 시각 기준은 "supported"이다. monster.runtimeStatus 값이 다르면 이 항목을 건너뛴다.
		if (monster.runtimeStatus != "supported")
		{
			continue;
		}

		(void)
			CLoading_Monster::Ensure_Prototypes(m_pDevice, m_pContext, ETOUI(LEVEL::VALTAN_ARENA), monster.archetypeId);
	}

	// 전투 중 나타나는 Esther의 모델은 아레나가 열리기 전에 원형으로 준비한다.
	// 현재 소환 목록은 아래 Ready_EstherSummonPresentation에 선언되어 있으며 Server의 소환 목록과 대응한다.
	Set_Status(TEXT("VALTAN: esther summon presentation"));
	Ready_EstherSummonPresentation(ETOUI(LEVEL::VALTAN_ARENA));
	Set_Status(TEXT("VALTAN: deploy environment prototypes"));

	if (const HRESULT result = Ready_DeployPropArea(ETOUI(LEVEL::VALTAN_ARENA), pEntry->pMapAreaId); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("VALTAN: source cinematic world sequences"));

	// 판단 3. 원본 연출 배우는 Map Tool을 열기 전에도 Server 표시와 Workbench가 사용한다.
	// 다른 발탄 원형과 같은 rollback 범위의 Level 로드에서 Clone용 원형을 등록한다.
	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				ETOUI(LEVEL::VALTAN_ARENA),
				CWorldSequenceObject::PROTOTYPE_TAG,
				CWorldSequenceObject::Create(m_pDevice, m_pContext))))
	{
		Set_Status(TEXT("VALTAN: source cinematic object prototype failed"));
		return E_FAIL;
	}

	// 판단 4. Ready_OptionalWorldSequence의 성공을 전제로 Set_Status이 이어진다. 실패 경로에서는
	// HRESULT_FROM_WIN32(ERROR_CANCELLED)를 반환해 후속 단계를 중단한다.
	if (FAILED(Ready_OptionalWorldSequence(ETOUI(LEVEL::VALTAN_ARENA), *pEntry)))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	Set_Status(TEXT("Valtan arena loading complete"));
	rollback.Commit();

	return S_OK;
}

// 쿠크 맵·승인 직업·보스·Deploy를 준비한다. 선택적 표시 오류는 기록하며 취소는 전체 준비 실패로 전달한다.
HRESULT CLoader::Ready_For_KoukuSaydonArena()
{
	//Map Asset, NPC Asset Loading
	CLoading_BossKoukuSaydon::Begin_LevelLoad(ETOUI(LEVEL::KOUKUSAYDON_ARENA));

	CLoading_Npc::Begin_LevelLoad(ETOUI(LEVEL::KOUKUSAYDON_ARENA));

	CLoading_NpcPlacement::Begin_LevelLoad(ETOUI(LEVEL::KOUKUSAYDON_ARENA));

	(void)CLoading_NpcPlacement::Load(ETOUI(LEVEL::KOUKUSAYDON_ARENA), "KOUKUSAYDON_ARENA");

	CLoading_Monster::Begin_LevelLoad(ETOUI(LEVEL::KOUKUSAYDON_ARENA));

	CLevelResourceRollbackScope rollback(ETOUI(LEVEL::KOUKUSAYDON_ARENA));

	Declare_Phases(9u);
	Set_Status(TEXT("KoukuSaydon: arena map"));

	const CLIENT_LEVEL_DESCRIPTOR* pEntry = CLevelRegistry::Find(LEVEL::KOUKUSAYDON_ARENA);

	// 판단 1. pEntry의 멤버 pMapAreaId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pEntry || nullptr == pEntry->pMapAreaId)
	{
		return E_FAIL;
	}

	if (const HRESULT result = Ready_RequiredMap(ETOUI(LEVEL::KOUKUSAYDON_ARENA), *pEntry); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("KoukuSaydon: server-approved character rendering"));

	if (const HRESULT result = Ready_PlayableCharacter(ETOUI(LEVEL::KOUKUSAYDON_ARENA)); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("KoukuSaydon: Server boss presentation"));

	// 판단 2. Ready_KoukuSaydonPresentation의 성공을 전제로 Set_Status이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를 중단한다.
	if (FAILED(Ready_KoukuSaydonPresentation(ETOUI(LEVEL::KOUKUSAYDON_ARENA))))
	{
		return E_FAIL;
	}

	// Server가 이 레이드에서도 gauge를 허용하므로 발탄과 같은 Esther 소환 원형을 아레나 진입 전에 준비한다.
	Set_Status(TEXT("KoukuSaydon: esther summon presentation"));
	Ready_EstherSummonPresentation(ETOUI(LEVEL::KOUKUSAYDON_ARENA));
	Set_Status(TEXT("KoukuSaydon: deploy environment prototypes"));

	if (const HRESULT result = Ready_DeployPropArea(ETOUI(LEVEL::KOUKUSAYDON_ARENA), pEntry->pMapAreaId);
		FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("KoukuSaydon: world sequence document"));

	if (FAILED(Ready_OptionalWorldSequence(ETOUI(LEVEL::KOUKUSAYDON_ARENA), *pEntry)))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	Set_Status(TEXT("KoukuSaydon arena loading complete"));
	rollback.Commit();

	return S_OK;
}

// Debug Map Editor 요청이면 저작 핵심 원형만 준비하고, 그 외에는 Server 수련장 맵·승인 직업·미리보기를 준비한다.
HRESULT CLoader::Ready_For_Development()
{
	CLevelResourceRollbackScope rollback(ETOUI(LEVEL::DEVELOPMENT));

#ifdef _DEBUG
	if (CMapEditorWorkspaceService::Is_Requested())
	{
		CLoading_Npc::Begin_LevelLoad(ETOUI(LEVEL::DEVELOPMENT));
		Declare_Phases(3u);
		Set_Status(TEXT("MAP EDITOR: core rendering resources"));

		// 판단 1. Set_Status 호출은 Ready_MapAuthoringCore 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
		// 없다.
		if (FAILED(Ready_MapAuthoringCore(ETOUI(LEVEL::DEVELOPMENT))))
		{
			CMapEditorWorkspaceService::Cancel();
			return E_FAIL;
		}

		if (FAILED(Ready_AnimatedMeshShader(ETOUI(LEVEL::DEVELOPMENT))) ||
			FAILED(Ready_DeployPropCore(ETOUI(LEVEL::DEVELOPMENT))))
		{
			CMapEditorWorkspaceService::Cancel();
			return E_FAIL;
		}

		Set_Status(TEXT("Map Editor workspace loading complete"));
		rollback.Commit();
		return S_OK;
	}
#endif

	CLoading_BossValtan::Begin_LevelLoad(ETOUI(LEVEL::DEVELOPMENT));
	CLoading_NpcPlacement::Begin_LevelLoad(ETOUI(LEVEL::DEVELOPMENT));
	(void)CLoading_NpcPlacement::Load(ETOUI(LEVEL::DEVELOPMENT), "TRAINING_GROUND");

	const CLIENT_LEVEL_DESCRIPTOR* pEntry = CLevelRegistry::Find(LEVEL::DEVELOPMENT);

	// 판단 2. Set_Status 호출에 필요한 pEntry의 조건을 먼저 확인한다. nullptr == pEntry || nullptr == pEntry->pMapAreaId인
	// 경우에는 E_INVALIDARG를 반환한다.
	if (nullptr == pEntry || nullptr == pEntry->pMapAreaId)
	{
		return E_INVALIDARG;
	}

	Declare_Phases(6u);
	Set_Status(TEXT("TEST: training map"));

	if (const HRESULT result = Ready_RequiredMap(ETOUI(LEVEL::DEVELOPMENT), *pEntry); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("TEST: server-approved character rendering"));

	if (const HRESULT result = Ready_PlayableCharacter(ETOUI(LEVEL::DEVELOPMENT)); FAILED(result))
	{
		return result;
	}

	if (const HRESULT result = Ready_AnimationPreviewModels(ETOUI(LEVEL::DEVELOPMENT)); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("Development scenario loading complete"));
	rollback.Commit();

	return S_OK;
}

// 섬 맵과 승인 직업·AI 직업을 준비한 뒤 물총·의상·NPC 본·필수 clip을 검증한다.
// 필수 준비 실패는 섬 자원을 rollback하며 선택적 world sequence 오류는 로그를 남긴다.
HRESULT CLoader::Ready_For_Maharaka()
{
	CLoading_Npc::Begin_LevelLoad(ETOUI(LEVEL::MAHARAKA));
	CLoading_NpcPlacement::Begin_LevelLoad(ETOUI(LEVEL::MAHARAKA));
	(void)CLoading_NpcPlacement::Load(ETOUI(LEVEL::MAHARAKA), "MAHARAKA");
	CLevelResourceRollbackScope rollback(ETOUI(LEVEL::MAHARAKA));

	Declare_Phases(9u);
	Set_Status(TEXT("MAHARAKA: island catalog and placements"));

	const CLIENT_LEVEL_DESCRIPTOR* pEntry = CLevelRegistry::Find(LEVEL::MAHARAKA);

	if (nullptr == pEntry || nullptr == pEntry->pMapAreaId)
	{
		return E_FAIL;
	}

	if (const HRESULT result = Ready_RequiredMap(ETOUI(LEVEL::MAHARAKA), *pEntry); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("MAHARAKA: session character bundle"));
	vector<CHARACTER_CLASS_ID> selectedClass = {m_ePreparedCharacterClass};

	Add_MaharakaClasses(selectedClass);

	if (const HRESULT result = Ready_PlayableCharacters(ETOUI(LEVEL::MAHARAKA), selectedClass); FAILED(result))
	{
		return result;
	}

	const auto iLevelIndex = ETOUI(LEVEL::MAHARAKA);

	string preloadStatus;

	Set_Status(TEXT("MAHARAKA: Waterpang weapons and contestant costumes"));

	if (Is_CancellationRequested())
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	if (FAILED(
			CMaharakaWaterpangPresentation::Ensure_WaterGunPrototype(
				m_pDevice,
				m_pContext,
				iLevelIndex,
				preloadStatus)))
	{
		return E_FAIL;
	}

	CEquipmentPresentationCatalog equipmentCatalog;
	CEquipmentPresentationService equipment(m_pDevice, m_pContext);

	if (!equipmentCatalog.Load(preloadStatus))
	{
		return E_FAIL;
	}

	for (const auto& set : m_MaharakaAvatarVisualSetIds)
	{
		if (Is_CancellationRequested())
		{
			return HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}

		if (!equipment.Preload_VisualSets(iLevelIndex, equipmentCatalog, span<const string>(&set, 1u), preloadStatus))
		{
			return E_FAIL;
		}
	}

	Set_Status(TEXT("MAHARAKA: Waterpang NPC models and materials"));

	for (const char* archetype : MAHARAKA_WATERPANG_AI_NPCS)
	{
		if (Is_CancellationRequested())
		{
			return HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}

		if (FAILED(CLoading_Npc::Ensure_Prototypes(m_pDevice, m_pContext, iLevelIndex, archetype)))
		{
			return E_FAIL;
		}

		const auto model = dynamic_pointer_cast<CModel>(
			CGameInstance::Get().Clone_Prototype(iLevelIndex, CLoading_Npc::Get_ModelPrototypeTag(archetype)));

		// 판단 1. model의 멤버 Get_NumAnimations에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!model || !model->Has_Bone("bip001-r-hand"))
		{
			return E_FAIL;
		}
	}

	// 준비한 모든 참가 직업이 실제 물총 idle·run clip을 갖췄는지 입장 전에 확인한다.
	for (const auto characterClass : selectedClass)
	{
		const auto* spec = CCharacterCatalog::Find_Spec(characterClass);

		const auto model =
			spec ? dynamic_pointer_cast<CModel>(CGameInstance::Get().Clone_Prototype(iLevelIndex, spec->pBodyModelTag))
				 : nullptr;

		bool idle = false, run = false;

		if (model)
		{
			for (uint32_t clip = 0u; clip < model->Get_NumAnimations(); ++clip)
			{
				if (const auto* name = model->Get_AnimationName(clip))
				{
					idle |= string_view(name) == "watergun_idle";
					run |= string_view(name) == "watergun_run";
				}
			}
		}

		if (!model || !model->Has_Bone("bip001-prop3") || !idle || !run)
		{
			return E_FAIL;
		}
	}

	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				ETOUI(LEVEL::MAHARAKA),
				CWorldSequenceObject::PROTOTYPE_TAG,
				CWorldSequenceObject::Create(m_pDevice, m_pContext))))
	{
		return E_FAIL;
	}

	// 판단 2. Ready_OptionalWorldSequence의 성공을 전제로 Set_Status이 이어진다. 실패 경로에서는
	// HRESULT_FROM_WIN32(ERROR_CANCELLED)를 반환해 후속 단계를 중단한다.
	if (FAILED(Ready_OptionalWorldSequence(ETOUI(LEVEL::MAHARAKA), *pEntry)))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	Set_Status(TEXT("Maharaka loading complete"));
	rollback.Commit();

	return S_OK;
}

// 콜로세움 맵과 로컬 승인 직업을 준비한다. NPC binding 누락은 기록하고 필수 자원 성공 뒤 commit한다.
HRESULT CLoader::Ready_For_Colosseum()
{
	CLoading_Npc::Begin_LevelLoad(ETOUI(LEVEL::COLOSSEUM));
	CLoading_NpcPlacement::Begin_LevelLoad(ETOUI(LEVEL::COLOSSEUM));
	(void)CLoading_NpcPlacement::Load(ETOUI(LEVEL::COLOSSEUM), "COLOSSEUM");
	CLevelResourceRollbackScope rollback(ETOUI(LEVEL::COLOSSEUM));

	Declare_Phases(5u);
	Set_Status(TEXT("COLOSSEUM: arena catalog and placements"));

	const CLIENT_LEVEL_DESCRIPTOR* pEntry = CLevelRegistry::Find(LEVEL::COLOSSEUM);

	// 판단 1. Set_Status 호출에 필요한 pEntry의 조건을 먼저 확인한다. nullptr == pEntry || nullptr == pEntry->pMapAreaId인
	// 경우에는 E_FAIL를 반환한다.
	if (nullptr == pEntry || nullptr == pEntry->pMapAreaId)
	{
		return E_FAIL;
	}

	if (const HRESULT result = Ready_RequiredMap(ETOUI(LEVEL::COLOSSEUM), *pEntry); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("COLOSSEUM: session character bundle"));

	if (const HRESULT result = Ready_PlayableCharacter(ETOUI(LEVEL::COLOSSEUM)); FAILED(result))
	{
		return result;
	}

	Set_Status(TEXT("Colosseum loading complete"));
	rollback.Commit();

	return S_OK;
}

// 캐릭터 선택 전용 단계

void CLoader::Ready_CharacterSelectNpcPresentation(uint32_t iLevelIndex)
{
	CLoading_BossValtan::Begin_LevelLoad(iLevelIndex);
	CLoading_Npc::Begin_LevelLoad(iLevelIndex);
	CLoading_NpcPlacement::Begin_LevelLoad(iLevelIndex);
	(void)CLoading_NpcPlacement::Load(iLevelIndex, "CHARACTER_SELECT_ARENA");
}

void CLoader::Ready_CharacterSelectVehicles(uint32_t iLevelIndex)
{
	CLoading_Vehicle::Begin_LevelLoad(iLevelIndex);
#ifndef _DEBUG
	Set_Status(TEXT("CHARACTER SELECT: vehicle presentation"));
	for (const VEHICLE_ACTOR_ENTRY& vehicle : CActorCatalog::Get_Vehicles())
	{
		(void)CLoading_Vehicle::Ensure_Prototypes(m_pDevice, m_pContext, iLevelIndex, vehicle.vehicleId);
	}
#endif
}

// 주 Area는 이미 등록됐다.
HRESULT CLoader::Ready_CharacterSelectBackgrounds(uint32_t iLevelIndex, const CLIENT_LEVEL_DESCRIPTOR& entry)
{
	// 판단 1. 추가 배경의 실패는 해당 배경만 생략하고 취소 요청은 호출자에게 돌려준다.
	if (!CClassSelectionPresentation::Is_Configured())
	{
		return S_OK;
	}

	vector<string> backgrounds;
	string status;

	if (!CClassSelectionPresentation::Load_BackgroundAreas(
			entry.pMapAreaId,
			entry.pPresentationMapAreaId ? entry.pPresentationMapAreaId : "",
			backgrounds,
			status))
	{
		return S_OK;
	}

	for (const string& areaId : backgrounds)
	{
		if (areaId == entry.pMapAreaId)
		{
			continue;
		}

		if (FAILED(Ready_MapArea(iLevelIndex, areaId, entry.PresentationMapLoadScope, false)))
		{
			if (Is_CancellationRequested())
			{
				return HRESULT_FROM_WIN32(ERROR_CANCELLED);
			}
		}
	}

	return S_OK;
}

// 공통 맵·내비게이션

HRESULT CLoader::Ready_RequiredMap(uint32_t iLevelIndex, const CLIENT_LEVEL_DESCRIPTOR& entry)
{
	return Ready_MapArea(iLevelIndex, entry.pMapAreaId, entry.MapLoadScope);
}

// Level별 준비가 같은 registry scope로 필요한 배치·모델만 선택한다. 모델을 geometry 그룹별 임시 슬롯에 준비하고 navigation 검증 뒤 등록한다.
// 중간 실패는 임시 모델을 소멸시키며, 이미 추가한 공용 원형의 정리는 상위 Level rollback 범위가 담당한다.
// 필수 맵과 캐릭터 선택의 추가 배경이 공용으로 사용하는 Area 준비 흐름이다.
HRESULT CLoader::Ready_MapArea(
	const uint32_t iLevelIndex, const string& areaId, const MAP_LOAD_SCOPE& loadScope, const bool_t prepareMapCore)
{
	if (iLevelIndex >= ETOUI(LEVEL::END) || areaId.empty())
	{
		return E_INVALIDARG;
	}

	// 이전 방문의 배치를 읽지 않도록 먼저 비운다. 공용 원형은 상위 레벨의 rollback 범위에서 준비한다.
	CMapAssetManager::Discard_LoadStage(areaId);

	try
	{
		// 판단 1. Set_Status 호출은 Ready_MapAuthoringCore 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
		// 없다.
		if (prepareMapCore && FAILED(Ready_MapAuthoringCore(iLevelIndex)))
		{
			return E_FAIL;
		}

		CLoading_Map map(m_pDevice, m_pContext, areaId, loadScope);
		{
			// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Loader.Map.Catalog");
			Set_Status(TEXT("Map: explicit area catalog"));

			if (FAILED(map.Read_AreaCatalog()))
			{
				return E_FAIL;
			}
		}

		{
			// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Loader.Map.Scope");
			if (loadScope.isEnabled)
			{
				Add_Phases(1u);
				Set_Status(TEXT("Map: product load scope"));

				if (FAILED(map.Read_ScopedPlacements()))
				{
					return E_FAIL;
				}
			}
		}

		// 자식 작업은 이 호출이 소유한 Area의 슬롯에만 쓴다. 진행량은 같은 화면 상태 함수로 보낸다.
		// 모든 자식이 돌아온 뒤에만 내비게이션 원형을 등록 목록에 추가할 수 있다.
		m_ModelProgressTitle = TEXT("Map: model prototypes");

		const HRESULT models = map.Prepare_ModelPrototypes(m_ModelBatch, m_isCancellationRequested, *this);

		if (FAILED(models))
		{
			return models;
		}

		{
			// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Loader.Map.Navigation");
			Set_Status(TEXT("Map: navigation contract"));

			if (FAILED(map.Prepare_Navigation()))
			{
				return E_FAIL;
			}
		}

		if (Is_CancellationRequested())
		{
			return HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}

		return map.Register_Prototypes(iLevelIndex);
	}
	catch (const bad_alloc&)
	{
		return E_OUTOFMEMORY;
	}
	catch (...)
	{
		return E_FAIL;
	}
}

// 렌더링·카메라·배치물 원형

// 지도 표시·미리보기·chunk·instance·카메라와 배치 객체 원형을 대상 Level에 순서대로 등록한다.
// 이 함수 내부의 등록 일부가 성공한 뒤 실패할 수 있으므로 호출자의 Level rollback 범위 안에서 사용한다.

HRESULT CLoader::Ready_MapAuthoringCore(const uint32_t iLevelIndex)
{
	if (iLevelIndex >= ETOUI(LEVEL::END) || FAILED(Ready_StaticMeshShader(iLevelIndex)) ||
		FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				CMapAssetPreview::SHADER_PROTOTYPE_TAG,
				CShader::Create(
					m_pDevice,
					m_pContext,
					TEXT("../Bin/ShaderFiles/Shader_VtxMeshPreview.hlsl"),
					VTXMESH::Elements,
					VTXMESH::iNumElements))))
	{
		return E_FAIL;
	}

	array<D3D11_INPUT_ELEMENT_DESC, VTXMESH::iNumElements + 1u> chunkElements{};

	copy(begin(VTXMESH::Elements), end(VTXMESH::Elements), chunkElements.begin());
	chunkElements.back() = {"SOURCEINDEX", 0, DXGI_FORMAT_R32_UINT, 1, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};

	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				CMapStaticChunkObject::ShaderTag,
				CShader::Create(
					m_pDevice,
					m_pContext,
					TEXT("../Bin/ShaderFiles/Shader_VtxMeshMapChunk.hlsl"),
					chunkElements.data(),
					static_cast<uint32_t>(chunkElements.size())))) ||
		FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				CMapStaticChunkObject::PrototypeTag,
				CMapStaticChunkObject::Create(m_pDevice, m_pContext))))
	{
		return E_FAIL;
	}

	Set_Status(TEXT("Map: editor core prototypes"));

	// 판단 1. Prototype_Component_Shader_VtxMeshMapInstance은 이후 Clone이 찾는 등록 키다. 등록 실패를 준비 단계에서 반환한다.
	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				TEXT("Prototype_Component_Shader_VtxMeshMapInstance"),
				CShader::Create(
					m_pDevice,
					m_pContext,
					TEXT("../Bin/ShaderFiles/Shader_VtxMeshMapInstance.hlsl"),
					VTXMESHINSTANCE::Elements,
					VTXMESHINSTANCE::iNumElements))) ||
		FAILED(Ready_Camera_Prototype(iLevelIndex)) ||
		FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				TEXT("Prototype_GameObject_MapAsset"),
				CMapAssetObject::Create(m_pDevice, m_pContext))) ||
		FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				TEXT("Prototype_GameObject_MapStaticBatch"),
				CMapStaticBatchObject::Create(m_pDevice, m_pContext))))
	{
		return E_FAIL;
	}

#ifdef _DEBUG
	// Map Tool이 저작할 수 있는 Level은 trigger·collision·spawn anchor 박스 원형을 자기 Level index에 등록한다.
	if ((iLevelIndex == ETOUI(LEVEL::DEVELOPMENT) || iLevelIndex == ETOUI(LEVEL::MAHARAKA) ||
		 iLevelIndex == ETOUI(LEVEL::COLOSSEUM) || iLevelIndex == ETOUI(LEVEL::CHARACTER_SELECT) ||
		 iLevelIndex == ETOUI(LEVEL::BERN) || iLevelIndex == ETOUI(LEVEL::VALTAN_ARENA) ||
		 iLevelIndex == ETOUI(LEVEL::KOUKUSAYDON_ARENA)) &&
		FAILED(
			CGameInstance::Get().Add_Prototype(
				iLevelIndex,
				TEXT("Prototype_GameObject_TriggerBox"),
				CTrigger_Box::Create(m_pDevice, m_pContext))))
	{
		return E_FAIL;
	}
#endif

	return S_OK;
}

// 지도 준비가 사용할 자유 카메라 원형을 대상 Level에 등록한다. 인스턴스 생성과 카메라 선택은 Level이 담당한다.

HRESULT CLoader::Ready_Camera_Prototype(const uint32_t iLevelIndex)
{
	return CGameInstance::Get().Add_Prototype(
		iLevelIndex,
		TEXT("Prototype_GameObject_Camera_Free"),
		CCamera_Free::Create(m_pDevice, m_pContext));
}

// Map Editor 준비가 공용 Deploy 객체 원형을 요구한다. 잘못된 Level과 준비 실패를 HRESULT로 전달한다.

HRESULT CLoader::Ready_DeployPropCore(const uint32_t iLevelIndex)
{
	if (iLevelIndex >= ETOUI(LEVEL::END))
	{
		return E_INVALIDARG;
	}

	string status;

	// 판단 1. 입력 !CDeployPropRuntime::Ensure_ObjectPrototype(m_pDevice, m_pContext, iLevelIndex, status)에
	// 대응하는 반환값은 E_FAIL이다. 이 조건을 통과하지 않은 입력에는 S_OK를 사용한다.
	if (!CDeployPropRuntime::Ensure_ObjectPrototype(m_pDevice, m_pContext, iLevelIndex, status))
	{
		return E_FAIL;
	}

	return S_OK;
}

// Deploy의 실제 준비는 CDeployPropRuntime이 소유한다.
// Loader에서 Deploy를 제외하는 Area도 자기 Level에서 같은 준비 경로를 사용하도록 구현을 공유한다.
// Area별 Deploy 준비를 공용 runtime에 위임하고 취소 여부를 callback으로 전달한다. 실패 시 취소와 일반 오류를 구분한다.

HRESULT CLoader::Ready_DeployPropArea(const uint32_t iLevelIndex, const string& areaId)
{
	if (iLevelIndex >= ETOUI(LEVEL::END) || areaId.empty())
	{
		return E_INVALIDARG;
	}

	string status;
	HRESULT prepareResult = E_FAIL;

	if (!CDeployPropRuntime::Ensure_AreaPrototypes(
			m_pDevice,
			m_pContext,
			iLevelIndex,
			areaId,
			status,
			&m_isCancellationRequested,
			nullptr,
			&prepareResult))
	{
		// 판단 1. 준비 함수가 확인한 실패를 보존한다. 뒤늦은 다른 worker 취소로 재분류하지 않는다.
		return prepareResult;
	}

	return S_OK;
}

// 연출 메타데이터가 없어도 진행한다.
HRESULT CLoader::Ready_OptionalWorldSequence(uint32_t iLevelIndex, const CLIENT_LEVEL_DESCRIPTOR& entry)
{
	// 판단 1. 취소된 호출은 선택 자료의 누락으로 처리하지 않는다.
	string status;

	if (!CWorldSequencePlayer::Prepare_AreaLoad(
			iLevelIndex,
			entry.pMapAreaId,
			entry.MapLoadScope,
			status,
			&m_isCancellationRequested) &&
		Is_CancellationRequested())
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	return S_OK;
}

// 진행 문구와 수량

// Level별 Ready_For가 전체 단계 수를 선언하고 시작 index를 0으로 되돌린다.

void CLoader::Declare_Phases(const size_t iCount)
{
	lock_guard<mutex> lock(m_StatusMutex);

	m_iPhaseIndex = 0u;
	m_iPhaseCount = iCount;
}

// 선택적 지도 범위 등 실제 추가 준비가 있을 때 전체 단계 수를 늘린다.

void CLoader::Add_Phases(const size_t iCount)
{
	lock_guard<mutex> lock(m_StatusMutex);

	m_iPhaseCount += iCount;
}

// 새 단계의 문구와 단계 번호, 수량을 한 번에 바꿔 화면에 일관된 사본을 전달한다.
void CLoader::Set_Status(const tchar_t* pStatus)
{
	lock_guard<mutex> lock(m_StatusMutex);

	Update_StatusTextLocked(pStatus);

	if (nullptr != pStatus)
	{
		++m_iPhaseIndex;
	}

	m_iProgressCompleted = 0u;
	m_iProgressTotal = 0u;
}

// 모델별 완료량은 현재 단계 안에서만 바뀐다. 전체 수량을 모르는 동안에는 비율을 표시하지 않는다.
void CLoader::Set_DeterminateStatus(const tchar_t* pStatus, const size_t iCompleted, const size_t iTotal)
{
	lock_guard<mutex> lock(m_StatusMutex);

	Update_StatusTextLocked(pStatus);
	m_iProgressCompleted = (min)(iCompleted, iTotal);
	m_iProgressTotal = iTotal;
}

// 두 진행 경로 모두 m_StatusMutex를 보유한다.
void CLoader::Update_StatusTextLocked(const tchar_t* pStatus)
{
	// 판단 1. 같은 제목으로 수량만 갱신할 때는 시작 시간을 유지한다.
	const bool_t bChanged = nullptr == pStatus ? L'\0' != m_szLoadingText[0] : 0 != wcscmp(m_szLoadingText, pStatus);

	if (nullptr == pStatus)
	{
		m_szLoadingText[0] = L'\0';
	}
	else
	{
		wcsncpy_s(m_szLoadingText, pStatus, _TRUNCATE);
	}

	if (bChanged)
	{
		m_ProgressPhaseStarted = chrono::steady_clock::now();
	}
}

// Loading 진행 문구에 사용할 직업명을 고른다. 알 수 없는 ID는 표시용 Unknown이며 입장 승인을 대신하지 않는다.

static const tchar_t* Get_CharacterClassName(const CHARACTER_CLASS_ID characterClass)
{
	switch (characterClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return TEXT("Lance Master");
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return TEXT("Gunslinger");
	case CHARACTER_CLASS_ID::SLAYER:
		return TEXT("Slayer");
	case CHARACTER_CLASS_ID::ARTIST:
		return TEXT("Artist");
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return TEXT("DimensionMaster");
	case CHARACTER_CLASS_ID::WARLORD:
		return TEXT("Warlord");
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return TEXT("GuardianKnight");
	default:
		return TEXT("Unknown");
	}
}

void CLoader::Set_CharacterProgressTitle(size_t classIndex, size_t classCount, CHARACTER_CLASS_ID characterClass)
{
	m_ModelProgressTitle =
		format(L"Character {}/{} | {} models", classIndex + 1u, classCount, Get_CharacterClassName(characterClass));
}

void CLoader::Update_Progress(size_t completed, size_t total, const string&)
{
	Set_DeterminateStatus(m_ModelProgressTitle.c_str(), completed, total);
}

// Debug 표시용 버퍼로 현재 문구를 안전하게 복사한다. 잘못된 출력 버퍼는 변경하지 않는다.

void CLoader::Copy_Status(tchar_t* pOutput, const size_t outputCount) const
{
	if (nullptr == pOutput || 0u == outputCount)
	{
		return;
	}

	lock_guard<mutex> lock(m_StatusMutex);

	wcsncpy_s(pOutput, outputCount, m_szLoadingText, _TRUNCATE);
}

// 취소와 종료 대기

// 모든 준비 callback이 확인할 atomic을 먼저 설정하고 열려 있는 Effect job에 취소 명령을 보낸다.
void CLoader::Request_Cancellation() noexcept
{
	// 판단 1. 명령 게시가 실패해도 취소 플래그와 Free의 제한 시간 대기는 유지한다.
	m_isCancellationRequested.store(true, memory_order_release);

	try
	{
		if (m_pEffectLoadJob && !m_pEffectLoadJob->Is_Cancelled() && !m_pEffectLoadJob->Is_Closed())
		{
			optional<EFFECT_LOAD_JOB_COMMAND> displaced;
			string status;
			(void)m_pEffectLoadJob->Post_Command(
				EFFECT_LOAD_JOB_COMMAND::Cancel(
					m_pEffectLoadJob->Get_CurrentEpoch(),
					m_pEffectLoadJob->Get_CurrentCatalogRevision()),
				displaced,
				status);
		}
	}
	catch (...)
	{
	}
}

bool_t CLoader::Is_CancellationRequested() const noexcept
{
	return m_isCancellationRequested.load(memory_order_acquire);
}

static void FailFastOnWaitFailure(const DWORD waitResult) noexcept
{
	if (WAIT_FAILED != waitResult)
	{
		return;
	}

	const DWORD errorCode = GetLastError();

	if (!TerminateProcess(GetCurrentProcess(), ERROR_SUCCESS == errorCode ? ERROR_INVALID_HANDLE : errorCode))
	{
		terminate();
	}

	__assume(0);
}

// 취소 요청 후 두 producer를 최대 5초 기다리고, 동기 I/O 취소 후 다시 5초 기다린다.
// 종료를 확인하기 전에 this·장치·callback 입력을 해제하지 않으며 대기 실패나 시간 초과는 프로세스를 종료한다.
void CLoader::Free()
{
	Request_Cancellation();
	HANDLE workers[2]{};
	DWORD workerCount = 0u;

	// 판단 1. native_handle은 시간 제한과 동기 I/O 취소에만 빌린다. 소유권은 thread에 있다.
	if (m_LevelWorker.joinable())
	{
		workers[workerCount++] = m_LevelWorker.native_handle();
	}

	if (m_EffectWorker.joinable())
	{
		workers[workerCount++] = m_EffectWorker.native_handle();
	}

	// 판단 2. 두 작업자에 먼저 협력 취소를 요청한 뒤, 실제 실행한 스레드가 모두 돌아오는지 최대 5초 기다린다.
	if (workerCount != 0u)
	{
		DWORD waitResult = WaitForMultipleObjects(workerCount, workers, TRUE, 5000);

		FailFastOnWaitFailure(waitResult);

		if (WAIT_TIMEOUT == waitResult)
		{
			// 판단 2-1. 첫 대기에서 끝나지 않은 작업자는 파일 읽기 등 동기 I/O에 묶였을 수 있다. 워커와 배치의 I/O를 취소한 뒤 다시 최대 5초 기다린다.
			for (DWORD index = 0u; index < workerCount; ++index)
			{
				CancelSynchronousIo(workers[index]);
			}

			m_ModelBatch.Cancel_SynchronousIo();
			m_EffectBatch.Cancel_SynchronousIo();
			waitResult = WaitForMultipleObjects(workerCount, workers, TRUE, 5000);
			FailFastOnWaitFailure(waitResult);
		}

		if (WAIT_TIMEOUT == waitResult)
		{
			// 판단 2-2. 두 번째 대기까지 만료되면 살아 있는 워커가 로더 자원을 계속 참조할 수 있다. 프로세스를 시간 초과로 종료해 로더만 먼저 해제되는 일을 막는다.
			if (!TerminateProcess(GetCurrentProcess(), ERROR_TIMEOUT))
			{
				terminate();
			}

			__assume(0);
		}

		if (m_LevelWorker.joinable())
		{
			m_LevelWorker.join();
		}

		if (m_EffectWorker.joinable())
		{
			m_EffectWorker.join();
		}
	}
}

// CLevel_Loading에 초기화된 Loader의 단독 소유권을 넘긴다. 실패하면 지역 unique_ptr이 Free를 호출해 worker를 정리한다.

unique_ptr<CLoader> CLoader::Create(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const LEVEL eNextLevelID,
	const uint64_t iEffectLoadJobEpoch,
	const uint64_t iEffectCatalogRevision)
{
	auto pInstance = unique_ptr<CLoader>(new CLoader(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize(eNextLevelID, iEffectLoadJobEpoch, iEffectCatalogRevision)))
	{
		return nullptr;
	}

	return pInstance;
}
NS_END
