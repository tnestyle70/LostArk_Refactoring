#include <WinSock2.h>
#include "Network/PacketType.h"

#include "Client_StdDefines.h"
#include <dinput.h>
#include "Loading_MapPlacement.h"
#include "imgui.h"
#include <DirectXColors.h>
#include "Level_CharacterSelect.h"
#include "CharacterSelectionPresentation.h"
#include "Loading_CharacterEffectCue.h"
#include "AnimationTargetService.h"
#include "ActorCatalog.h"
#include "Camera_Free.h"
#include "Character.h"
#include "CharacterCatalog.h"
#include "CharacterSelectArenaSpawnGate.h"
#include "CharacterSelectShowcase.h"
#include "CharacterSelectionState.h"
#include "CharacterSpec.h"
#include "CombatHUDViewModel.h"
#include "CustomizingView.h"
#include "DataJson.h"
#include "Effect_Presentation.h"
#include "GameInstance.h"
#include "ImGuiLayer.h"
#include "LevelRegistry.h"
#include "LevelTransitionService.h"
#include "LobbyCommandService.h"
#include "ClientWindowDisplay.h"
#include "UISoundPlayer.h"
#include "Loading_MapCatalog.h"
#include "MapLightPresentationRuntime.h"
#include "MapEffectPlayer.h"
#include "Network/PacketMessages.h"
#include "NetworkManager.h"
#include "NetworkPlayerCommandSink.h"
#include "NetworkWorldEntityCommandSink.h"
#include "Loading_Character.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "Transform.h"
#include "UIInputRouter.h"
#include "UILabelFont.h"
#include "UILayoutRuntime.h"
#include "ValtanPatternEffectCueDocument.h"
#include "ValtanPatternTree.h"
#include "Loading_BossValtan.h"
#include <cstring>

#ifdef _DEBUG
#include <charconv>
#endif

using namespace Client::CharacterSelectionPresentation;

using namespace LostArk::Shared;

NS_BEGIN(Client::CharacterSelectionPresentation)
// 0u 값이 iLength와 같은 경우 또는 iLength 값이 MAX_PATH 이상인 경우 이 단계에서 반환한다.
void Write_BrowseLog(const string& strLine)
{
	wchar_t szModule[MAX_PATH] = {};
	const DWORD iLength = GetModuleFileNameW(nullptr, szModule, MAX_PATH);

	if (0u == iLength || iLength >= MAX_PATH)
	{
		return;
	}

	const std::filesystem::path Path = std::filesystem::path(szModule).parent_path().parent_path().parent_path() /
									   L"Default" / L"CharacterSelectBrowse.user.log";
	ofstream Output(Path, std::ios::binary | std::ios::app);

	if (!Output)
	{
		return;
	}

	SYSTEMTIME Time{};

	GetLocalTime(&Time);
	char szStamp[40] = {};
	(void)sprintf_s(szStamp, "%02u:%02u:%02u.%03u ", Time.wHour, Time.wMinute, Time.wSecond, Time.wMilliseconds);
	Output << szStamp << strLine << "\n";
}

// 직접 호출 · CLevel_CharacterSelect::Load_ClassMovieCategories
// categoryId가 "class.warrior"이면 "WARLORD"로 대응한다.
const char* Get_MovieClassForCategory(const string& categoryId)
{
	// 판단 1. 선택창의 카테고리 ID와 재생할 무비의 직업 값은 표현 방식이 다르다. 이 경계에서 카테고리와 클립의 직업을 연결한다.
	if (categoryId == "class.warrior")
	{
		return "WARLORD";
	}

	if (categoryId == "class.fighter")
	{
		return "LANCE_MASTER";
	}

	if (categoryId == "class.specialist")
	{
		return "ARTIST";
	}

	if (categoryId == "class.dragon_human")
	{
		return "GUARDIANKNIGHT";
	}

	if (categoryId == "class.specialist_male")
	{
		return "DIMENSIONMASTER";
	}

	return "";
}

// 직접 호출 · CLevel_CharacterSelect::Advance_ClassAssetPreparation
// 열거값을 CHARACTER_CLASS_ID::LANCE_MASTER → "Lance Master", CHARACTER_CLASS_ID::GUNSLINGER → "Gunslinger" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char_t* Get_CharacterClassName(const CHARACTER_CLASS_ID characterClass)
{
	// 판단 1. characterClass의 각 값에 대응하는 문자열을 여기서 선택한다. CHARACTER_CLASS_ID::LANCE_MASTER에는 "Lance Master"이
	// 대응한다.
	switch (characterClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "Lance Master";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return "Gunslinger";
	case CHARACTER_CLASS_ID::SLAYER:
		return "Slayer";
	case CHARACTER_CLASS_ID::ARTIST:
		return "Artist";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "Dimension Master";
	case CHARACTER_CLASS_ID::WARLORD:
		return "Warlord";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "Guardian Knight";
	default:
		return "Unknown";
	}
}

// 직접 호출 · CLevel_CharacterSelect::Enter_Stage
// stage의 LOBBY_STAGE::TEST 분기는 "Character Select"로 대응한다. 별도 분기가 없는 값은 "Unknown"를 반환한다.
const char_t* Get_StageName(const LOBBY_STAGE stage)
{
	// 판단 1. stage의 각 값에 대응하는 문자열을 여기서 선택한다. LOBBY_STAGE::TEST에는 "Character Select"이 대응한다.
	switch (stage)
	{
	case LOBBY_STAGE::TEST:
		return "Character Select";
	case LOBBY_STAGE::CHARACTER_SELECT:
		return "Character Select";
	case LOBBY_STAGE::BERN:
		return "Bern";
	case LOBBY_STAGE::VALTAN:
		return "Valtan";
	case LOBBY_STAGE::KOUKU_SAYDON:
		return "KoukuSaydon";
	case LOBBY_STAGE::MAHARAKA:
		return "Maharaka";
	case LOBBY_STAGE::COLOSSEUM:
		return "Colosseum";
	default:
		return "Unknown";
	}
}

// 직접 호출 · CLevel_CharacterSelect::Enter_Stage
// stage의 LOBBY_STAGE::TEST 분기는 "character-select.server-play"로 대응한다. 별도 분기가 없는 값은 nullptr를 반환한다.
const char_t* Get_StageTransitionSource(const LOBBY_STAGE stage)
{
	switch (stage)
	{
	case LOBBY_STAGE::TEST:
		return "character-select.server-play";
	case LOBBY_STAGE::CHARACTER_SELECT:
		return "character-select.server-entry";
	case LOBBY_STAGE::BERN:
		return "character-select.enter-bern";
	case LOBBY_STAGE::VALTAN:
		return "character-select.enter-valtan";
	case LOBBY_STAGE::KOUKU_SAYDON:
		return "character-select.enter-koukusaydon";
	case LOBBY_STAGE::MAHARAKA:
		return "character-select.enter-maharaka";
	case LOBBY_STAGE::COLOSSEUM:
		return "character-select.enter-colosseum";
	default:
		return nullptr;
	}
}
NS_END

CLevel_CharacterSelect* CLevel_CharacterSelect::s_pActiveInstance = nullptr;

NS_BEGIN(Client)
// Level_Manager.cpp의 CLevel_Manager::Update가 현재 레벨에 프레임 경과 시간(초)을 넘겨 가상 호출한다.
void CLevel_CharacterSelect::Update(const f32_t fTimeDelta)
{
	Log_PresentationGate();
	__super::Update(fTimeDelta);
	// 맵·수신·표현 준비는 버튼을 누르지 않은 프레임에도 진행한다.
	Update_MapPresentation(fTimeDelta);

	const bool_t nicknameWasOpen = m_isCreateCharacterModalOpen;

	Update_SelectionMode();
#ifdef _DEBUG
	if (m_bSelectionPanelVisible)
	{
		Update_SelectionPanel();
	}
#endif
	Update_SelectionButtons();
	Update_Customizing(fTimeDelta);

	// 판단 1. 결정 버튼으로 막 연 창은 그 클릭을 확인 버튼에 다시 전달하지 않는다.
	if (nicknameWasOpen && m_isCreateCharacterModalOpen)
	{
		Update_CreateCharacterModalInput();
	}

	Update_ClassShowcaseCamera();
	Update_ShowcasePresentation(fTimeDelta);
}

HRESULT CLevel_CharacterSelect::Render()
{
	if (FAILED(__super::Render()))
	{
		return E_FAIL;
	}

#ifdef _DEBUG
	CClientWindowDisplay::Update_DebugWindowTitle(TEXT("LostArk Character Select - Server Arena"));
	// Debug 상태 창은 MainApp의 F1 표시 경계에서만 그려 일반 이동 입력을 점유하지 않는다.
#endif
	// 판단 1. 생성 화면이 열린 동안 직업 목록 sprite와 글자를 함께 숨긴다.
	if (!Is_CustomizingOpen())
	{
		Render_ClassListText();
	}

	return S_OK;
}

CClassSelectionPresentation& CLevel_CharacterSelect::Get_ClassSelectionPresentation()
{
	return m_ClassSelectionPresentation;
}

const string& CLevel_CharacterSelect::Get_ClassCinematicStatus() const
{
	if (!m_strClassMovieRequestFailure.empty())
	{
		return m_strClassMovieRequestFailure;
	}

	if (!m_strClassMovieCatalogFailure.empty())
	{
		return m_strClassMovieCatalogFailure;
	}

	return m_strClassCinemaPreparationFailure.empty() ? m_ClassSelectionPresentation.Get_Status()
													  : m_strClassCinemaPreparationFailure;
}

// staged의 내용을 m_pMapLightPresentation로 이동해 보관한다. staged가 관리하는 상태의 준비를 Load_Runtime에 맡긴다.
bool_t CLevel_CharacterSelect::Reload_MapLights()
{
	auto staged = std::make_shared<CMapLightPresentationRuntime>();

	const auto* descriptor = CLevelRegistry::Find(LEVEL::CHARACTER_SELECT);

	// 판단 1. m_pMapLightPresentation 갱신에 필요한 staged의 조건을 먼저 확인한다. !descriptor || !descriptor->pMapAreaId
	// || !staged->Load_Runtime(descriptor->pMapAreaId)인 경우에는 false를 반환한다.
	if (!descriptor || !descriptor->pMapAreaId || !staged->Load_Runtime(descriptor->pMapAreaId))
	{
		OutputDebugStringA(("[Level_CharacterSelect][MapLight] " + staged->Get_Status() + "\n").c_str());
		return false;
	}

	m_pMapLightPresentation = std::move(staged);
	m_bMapLightSubmissionFailureReported = false;

	return true;
}

void CLevel_CharacterSelect::Set_MapLightAuthoringOverride(const shared_ptr<CMapLightPresentationRuntime>& preview)
{
	m_pMapLightAuthoringOverride = preview;
}

// 검증된 카메라 프로필만 캐릭터 선택 레벨에 적용하고 그 결과를 상태로 보관한다.
bool_t CLevel_CharacterSelect::Set_FollowCameraProfile(const ARENA_CAMERA_PROFILE& profile, string& outStatus)
{
	// 판단 1. m_pCamera->Set_FollowPose도 profile를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CArenaCameraProfile::Validate(profile, outStatus))
	{
		return false;
	}

	if (nullptr == m_pCamera || !m_pCamera->Set_FollowPose(
									profile.positionOffset,
									CArenaCameraProfile::LookOffset(profile),
									profile.rotationDegrees.z,
									profile.fovYDegrees,
									profile.followResponse))
	{
		outStatus = "The active follow camera could not apply these settings.";
		return false;
	}

	m_FollowCameraProfile = profile;

	if (const auto character = Get_LocalCharacter())
	{
		CCharacter::Set_MapPresentationSizeProfile(profile);
	}

	outStatus = "Applied to this map's follow camera. Save to keep these settings.";
	m_strFollowCameraProfileStatus = outStatus;

	return true;
}

CMapAssetManager& CLevel_CharacterSelect::Get_MapAssetManager()
{
	return m_MapAssetManager;
}

void CLevel_CharacterSelect::Request_CreateCharacterButtonClick()
{
	m_hasCreateCharacterButtonClick = true;
}

CPlayerController& CLevel_CharacterSelect::Get_DebugPlayerController()
{
	return m_PlayerController;
}

bool_t CLevel_CharacterSelect::Submit_StageEntry(LOBBY_STAGE eStage)
{
	return Enter_Stage(eStage);
}

// 생성한 캐릭터 선택 레벨을 현재 활성 레벨 인스턴스로 등록한다.
CLevel_CharacterSelect::CLevel_CharacterSelect(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CLevel{pDevice, pContext}, m_pClassShowcase{std::make_unique<CCharacterSelectShowcase>()},
	  m_pArenaSpawnGate{std::make_unique<CCharacterSelectArenaSpawnGate>()}
{
	s_pActiveInstance = this;
}

CLevel_CharacterSelect::~CLevel_CharacterSelect()
{
	m_ClassSelectionPresentation.Clear();
	m_pClassShowcase->Clear();

	for (auto& background : m_ClassCinemaBackgrounds)
	{
		if (background.runtime)
		{
			background.runtime->Clear();
		}
	}

	m_ClassCinemaBackgrounds.clear();
	// 레벨·카탈로그·복제 상태를 정리하기 전에 이들을 참조하는 직업 에셋 준비 작업을 종료한다.
	m_pClassAssetPreparation.reset();

	if (this == s_pActiveInstance)
	{
		s_pActiveInstance = nullptr;
	}

	// 판단 1. 닉네임 창을 연 채로 퇴장하면 WndProc의 문자 입력 점유도 해제해 다음 레벨에서 단축키를 받을 수 있게 한다.
	if (m_isCreateCharacterModalOpen)
	{
		CUIInputRouter::Get().Stop_TextInput();
	}

	CAnimationTargetService::Unbind(m_pActiveCharacter);

	if (!m_preserveServerConnectionForTransfer)
	{
		CNetworkManager::Get().Close_ServerConnection();
	}

	m_Replication.Reset();

	CCombatHUDViewModel::Get().Reset_RuntimeState();

	// 레벨 교체 전 Update에서 이미 표현 제공자를 제출했을 수 있다.
	// 표현 매니저가 대기 중인 프레임 소유자를 반환할 때까지 문서 수명을 유지한다.
	m_pMapLightPresentation.reset();

	if (m_pMapEffectPlayer)
	{
		m_pMapEffectPlayer->Clear();
	}

	m_pMapEffectPlayer.reset();
	m_MapAssetManager.Clear();
	m_pMapLightAuthoringOverride.reset();
}

HRESULT CLevel_CharacterSelect::Initialize()
{
	if (FAILED(__super::Initialize()))
	{
		OutputDebugStringA("[Level_CharacterSelect] base CLevel::Initialize failed.\n");
		return E_FAIL;
	}

	if (!CCombatHUDViewModel::Get().Initialize_Definitions())
	{
		OutputDebugStringA(("[Level_CharacterSelect] CombatHUDViewModel::Initialize_Definitions failed: " +
							CCombatHUDViewModel::Get().Get_Status() + "\n")
							   .c_str());
		return E_FAIL;
	}

	//왜 이 방식으로 level에 대한 entry를 하는 거지? 로더가 준비한 Area와 MapLoadScope를 레지스트리에서 그대로 읽어 실제 배치 범위를 맞춘다.
	const CLIENT_LEVEL_DESCRIPTOR* entry = CLevelRegistry::Find(LEVEL::CHARACTER_SELECT);

	if (!m_MapAssetManager.Load_Area(entry))
	{
		OutputDebugStringA(("[Level_CharacterSelect] " + m_MapAssetManager.Get_Status() + "\n").c_str());
		return E_FAIL;
	}

	if (!m_MapAssetManager.Load_SelfMotions())
	{
		OutputDebugStringA("[Level_CharacterSelect] Optional map self-motions could not be read.\n");
	}

#ifdef _DEBUG
	// 선택적인 디버그 저작 자료가 없어도 서버가 승인한 아레나의 초기화는 계속한다.
	(void)Debug_ReloadFloorSwapOptions();
#endif

	// 판단 1. Ready_Lights의 성공을 전제로 SUPPORTED_CLASSES.front이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를 중단한다.
	if (FAILED(Ready_Lights()) || FAILED(Ready_ServerGameplay()))
	{
		return E_FAIL;
	}

	CHARACTER_CLASS_ID initialClass = SUPPORTED_CLASSES.front();

	if (CCharacterSelectionState::Try_Get_SelectedClass(initialClass))
	{
		const auto selected = std::find(SUPPORTED_CLASSES.begin(), SUPPORTED_CLASSES.end(), initialClass);

		if (SUPPORTED_CLASSES.end() == selected)
		{
			OutputDebugStringA("[Level_CharacterSelect] Selected class is not in SUPPORTED_CLASSES.\n");
			return E_INVALIDARG;
		}

		m_iSelectedClassIndex = static_cast<size_t>(std::distance(SUPPORTED_CLASSES.begin(), selected));
	}

	if (Load_ClassMovieCategories())
	{
		(void)Select_ClassCinematic(initialClass);
	}

	if (FAILED(Ready_Camera()))
	{
		return E_FAIL;
	}

	CWorldSequencePlayer::TARGET_SET selectionTargets;
	selectionTargets.levelIndex = ETOUI(LEVEL::CHARACTER_SELECT);
	selectionTargets.pCatalog = &m_MapAssetManager.Get_Catalog();
	selectionTargets.pPlacements = &m_MapAssetManager.Get_MutablePlacements();
	selectionTargets.pDeployRuntime = &m_MapAuthoringDeploy;
	selectionTargets.device = m_pDevice;
	selectionTargets.context = m_pContext;
	m_strClassCinemaPreparationFailure.clear();
	bool_t cinemaManifestReady = false;

	if (!CClassSelectionPresentation::Is_Configured())
	{
		m_strClassCinemaPreparationFailure =
			"Class selection manifest is missing: Data/Camera/ClassSelection.cinematics.json";
	}
	else
	{
		cinemaManifestReady = Load_ClassCinematicBackgrounds(
			entry->pMapAreaId,
			entry->pPresentationMapAreaId ? entry->pPresentationMapAreaId : "",
			entry->PresentationMapLoadScope);
	}

	if (!cinemaManifestReady)
	{
		OutputDebugStringA(
			("[Level_CharacterSelect][ClassCinema] " + m_strClassCinemaPreparationFailure + "\n").c_str());
	}

	// 무비 배경은 Area마다 따로 검증한다. 하나가 없어도 다른 직업 무비는 사용할 수 있다.
	if (cinemaManifestReady && !m_ClassSelectionPresentation.Initialize(entry->pMapAreaId, selectionTargets, m_pCamera))
	{
		m_strClassCinemaPreparationFailure = m_ClassSelectionPresentation.Get_Status();
		OutputDebugStringA(
			("[Level_CharacterSelect][ClassCinema] " + m_strClassCinemaPreparationFailure + "\n").c_str());
	}

	m_pClassSelectView = std::make_unique<CUILayoutRuntime>(
		m_pDevice,
		m_pContext,
		ETOUI(LEVEL::CHARACTER_SELECT),
		TEXT("Layer_UI"),
		L"UI/ClassSelect/ClassSelect_Layout.json");
	Set_CreateCharacterModalVisible(false);
	// 초기 서버 스폰을 기다리는 동안 불투명한 직업 UI가 먼저 보이지 않도록 첫 프레임 전에 연결 대기용 숨김 상태를 적용한다.
	Update_ClassList();
	Update_ArenaSpawnButtons();
	Update_BrowseButtons();

	m_pCustomizingView = std::make_unique<CCustomizingView>(m_pDevice, m_pContext, ETOUI(LEVEL::CHARACTER_SELECT));

	m_eMode = MODE::CONNECTING;
	Reset_ArenaSpawnRequest();
	m_ArenaSpawnAccepted.fill(false);
	m_ConnectionDeadline = std::chrono::steady_clock::now() + CONNECTION_TIMEOUT;
	m_strStatus = "Lobby-approved Server Arena; waiting for replicated character...";

	const filesystem::path bgmPath = CRuntimeAssetRoot::Resolve(L"Sound/BGM/Lobby/bgm_wallpaperin.wav");
	CGameInstance::Get().Play_Music(bgmPath.wstring(), 1.f);

	return S_OK;
}

void CLevel_CharacterSelect::Update_MapPresentation(f32_t fTimeDelta)
{
	// 공유 batch는 개별 Update/Update_Late를 생략한다. 숨긴 배경도 기존 재질 시간은
	// 계속 진행시키고, 최종 카메라 제출 전에 모든 runtime의 generation을 한 번 갱신한다.
	m_MapAssetManager.Advance_StaticBatchFrame(fTimeDelta);

	for (auto& background : m_ClassCinemaBackgrounds)
	{
		if (background.runtime && background.failure.empty())
		{
			background.runtime->Advance_StaticBatchFrame(fTimeDelta);
		}
	}
#ifdef _DEBUG
	// 판단 1. 맵 저작 모드가 사용하는 배경과 일반 선택 화면의 배경은 갱신 주체가 다르다. 편집 모드 여부를 확인한 뒤 해당 경로를 진행한다.
	if (!m_bMapAuthoringActive)
#endif
	{
		m_MapAssetManager.Update_SelfMotions(fTimeDelta);

		for (auto& background : m_ClassCinemaBackgrounds)
		{
			if (background.runtime && background.failure.empty())
			{
				background.runtime->Update_SelfMotions(fTimeDelta);
			}
		}
	}

	if (m_pMapEffectPlayer)
	{
		m_pMapEffectPlayer->Update_LevelPresentation(fTimeDelta);
	}
}

// 연결 중·서버 아레나 등 현재 선택 모드에서 수행할 프레임 갱신 경로를 선택한다.
void CLevel_CharacterSelect::Update_SelectionMode()
{
	// 판단 1. MODE::CONNECTING은 Update_Connecting, MODE::SERVER_ARENA은 Update_ServerArena에서 처리한다.
	switch (m_eMode)
	{
	case MODE::CONNECTING:
		Update_Connecting();
		break;
	case MODE::SERVER_ARENA:
		Update_ServerArena();
		break;
	case MODE::RETURNING_TO_LOBBY:
		break;
	default:
		break;
	}
}

void CLevel_CharacterSelect::Update_SelectionButtons()
{
	// 판단 1. Is_CustomizingOpen()에 따라 실행 대상이 갈린다. 이 조건이면 Update_BrowseButtons 호출로 진행하고 반대쪽은
	// Update_ClassList 호출을 수행한다.
	if (Is_CustomizingOpen())
	{
		Hide_ClassList();
		Hide_ArenaSpawnButtons();
		// 외형 화면이 앞에 오는 동안 소개·시험 스프라이트도 숨긴다.
		Update_BrowseButtons();
	}
	else
	{
		Update_ClassList();
		Update_ArenaSpawnButtons();
		Update_BrowseButtons();
	}
}

void CLevel_CharacterSelect::Update_ShowcasePresentation(f32_t fTimeDelta)
{
	// 판단 1. 무비 종료는 재생기가 소유한 카메라·연출을 반환한다. 숨김 배경과 조명은 종료한 프레임에도 새 상태를 받는다.
	if ((m_ClassSelectionPresentation.Is_Active() || m_ClassSelectionPresentation.Is_InspectionPickArmed()) &&
		!Can_PlayClassCinematic())
	{
		m_ClassSelectionPresentation.Stop();
	}

	if (m_ClassSelectionPresentation.Is_Active() || m_ClassSelectionPresentation.Is_AuthoringPublishPending())
	{
		m_ClassSelectionPresentation.Update(fTimeDelta);
	}

	if (m_ClassSelectionPresentation.Is_InspectionPickArmed())
	{
		m_ClassSelectionPresentation.Update_InspectionPicking(Is_ProductPointerHovered());
	}

	Update_ClassCinematicBackgroundVisibility();
	Update_CustomizingStageVisibility();

	const auto& lights = m_pMapLightAuthoringOverride ? m_pMapLightAuthoringOverride : m_pMapLightPresentation;
	const float3_t lightOffset =
		m_pClassShowcase->Is_Visible() ? m_pClassShowcase->Get_LightingTranslation() : float3_t{};

	if (lights && !lights->Submit_Frame(lightOffset) && !m_bMapLightSubmissionFailureReported)
	{
		m_bMapLightSubmissionFailureReported = true;
		OutputDebugStringA(("[Level_CharacterSelect][MapLight] " + lights->Get_Status() + "\n").c_str());
	}
}

HRESULT CLevel_CharacterSelect::Ready_Lights()
{
	if (!Reload_MapLights())
	{
		return E_FAIL;
	}

	const auto* descriptor = CLevelRegistry::Find(LEVEL::CHARACTER_SELECT);

	// 판단 1. descriptor의 멤버 pMapAreaId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!descriptor || !descriptor->pMapAreaId)
	{
		return E_FAIL;
	}

	const auto effectsPath =
		CMapAssetCatalog::Get_MapDataRoot() / (string(descriptor->pMapAreaId) + ".mapeffects.json.lbin");

	error_code effectsError;

	const bool effectsExist = std::filesystem::exists(effectsPath, effectsError);

	if (effectsError)
	{
		OutputDebugStringA(
			("[Level_CharacterSelect][MapEffect] Path inspection failed: " + effectsError.message() + "\n").c_str());
		return E_FAIL;
	}

	// 이 지역의 환경광 문서는 로더와 같은 선택 자료 규칙으로 읽는다.
	if (!effectsExist)
	{
		return S_OK;
	}

	auto staged = std::make_shared<CMapEffectPlayer>();

	string status;

	if (!staged->Load_AmbientArea(ETOUI(LEVEL::CHARACTER_SELECT), descriptor->pMapAreaId, status))
	{
		OutputDebugStringA(("[Level_CharacterSelect][MapEffect] " + status + "\n").c_str());
		return E_FAIL;
	}

	m_pMapEffectPlayer = std::move(staged);

	return S_OK;
}

HRESULT CLevel_CharacterSelect::Ready_Camera()
{
	// 판단 1. m_pCamera가 null인 경우 E_FAIL로 실패한다. m_pCameraTarget에 보관한 참조를 해제한다. CArenaCameraProfile::Load에 ARENA_CAMERA_MAP::CHARACTER_SELECT, m_FollowCameraProfile, m_strFollowCameraProfileStatus를 인자로 전달한다.
	if (!CArenaCameraProfile::Load(
			ARENA_CAMERA_MAP::CHARACTER_SELECT,
			m_FollowCameraProfile,
			m_strFollowCameraProfileStatus))
	{
		OutputDebugStringA(("[Level_CharacterSelect][FollowCamera] " + m_strFollowCameraProfileStatus + "\n").c_str());
	}

	CCamera_Free::CAMERA_FREE_DESC desc{};
	const float3_t positionOffset = m_FollowCameraProfile.positionOffset;
	const float3_t lookOffset = CArenaCameraProfile::LookOffset(m_FollowCameraProfile);
	desc.vEye = float3_t(
		ARENA_INITIAL_TARGET_X + positionOffset.x,
		ARENA_INITIAL_TARGET_Y + positionOffset.y,
		ARENA_INITIAL_TARGET_Z + positionOffset.z);
	desc.vAt = float3_t(
		ARENA_INITIAL_TARGET_X + lookOffset.x,
		ARENA_INITIAL_TARGET_Y + lookOffset.y,
		ARENA_INITIAL_TARGET_Z + lookOffset.z);
	desc.fFovy = m_FollowCameraProfile.fovYDegrees;
	desc.fNear = 0.1f;
	desc.fFar = 2000.f;
	desc.fSpeedPerSec = 20.f;
	desc.fRotationPerSec = 90.f;
	desc.fMouseSensor = 0.1f;
	desc.pFollowTarget = nullptr;
	desc.vPositionOffset = positionOffset;
	desc.vLookOffset = lookOffset;
	desc.fFollowResponse = m_FollowCameraProfile.followResponse;
	desc.fFollowRollDegrees = m_FollowCameraProfile.rotationDegrees.z;
	desc.isFollowEnabled = false;
	desc.allowCapturedKeyboardInput = true;

	shared_ptr<CGameObject> gameObject;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				ETOUI(LEVEL::CHARACTER_SELECT),
				TEXT("Prototype_GameObject_Camera_Free"),
				ETOUI(LEVEL::CHARACTER_SELECT),
				TEXT("Layer_Camera"),
				&desc,
				&gameObject)))
	{
		OutputDebugStringA("[Level_CharacterSelect] Ready_Camera: Add_GameObject_to_Layer failed.\n");
		return E_FAIL;
	}

	m_pCamera = dynamic_pointer_cast<CCamera_Free>(gameObject);

	if (nullptr == m_pCamera)
	{
		OutputDebugStringA("[Level_CharacterSelect] Ready_Camera: spawned object was not a CCamera_Free.\n");
		CGameInstance::Get().Remove_GameObject_from_Layer(
			ETOUI(LEVEL::CHARACTER_SELECT),
			TEXT("Layer_Camera"),
			gameObject);
		return E_FAIL;
	}

	m_pCameraTarget.reset();

	return S_OK;
}

HRESULT CLevel_CharacterSelect::Ready_ServerGameplay()
{
	const CLIENT_LEVEL_DESCRIPTOR* entry = CLevelRegistry::Find(LEVEL::CHARACTER_SELECT);

	// 판단 1. entry의 멤버 pMapAreaId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == entry || nullptr == entry->pMapAreaId)
	{
		return E_FAIL;
	}

	CClientReplication::DESC desc{};

	desc.pDevice = m_pDevice;
	desc.pContext = m_pContext;
	desc.iPrototypeLevelIndex = ETOUI(LEVEL::CHARACTER_SELECT);
	desc.iLayerLevelIndex = ETOUI(LEVEL::CHARACTER_SELECT);
	desc.strMapAreaId = entry->pMapAreaId;
	desc.strPlayerLayerTag = TEXT("Layer_Player");
	desc.strWorldEntityLayerTag = TEXT("Layer_WorldEntity");
	desc.bDeferLocalCharacterClassReplacement = true;

	if (!m_Replication.Initialize(desc))
	{
		OutputDebugStringA("[Level_CharacterSelect] Ready_ServerGameplay: CClientReplication::Initialize failed.\n");
		return E_FAIL;
	}

	//share_ptr로 Level_CharacterSelect에 필요한 객체들 생성해서 채워주기

	// 플레이어의 이동·스킬 명령을 서버에 제출하는 경계다.
	m_pPlayerCommandSink = make_shared<CNetworkPlayerCommandSink>();
	// 몬스터 소환·회수는 월드 개체용 명령 경계를 사용한다.
	m_pWorldEntityCommandSink = make_shared<CNetworkWorldEntityCommandSink>();
	//PlayerController에 CommandSink를 세팅
	m_PlayerController.Set_CommandSink(m_pPlayerCommandSink);

	m_PlayerController.Set_MovementSurfaceResolver(
		[this](const float3_t& origin, const float3_t& direction, float3_t& surface)
		{
			return m_MapAssetManager.Try_PickMovementSurface(origin, direction, surface);
		});

	m_PlayerController.Set_ItemTargetResolver(
		[this](const float3_t& origin, const float3_t& direction)
		{
			return m_Replication.Find_ItemTargetPlayerFromRay(origin, direction);
		});

	m_PlayerController.Set_AllowCapturedKeyboardInput(true);

	if (!m_PlayerController.Initialize_TargetingPreview(ETOUI(LEVEL::CHARACTER_SELECT)))
	{
		OutputDebugStringA("[Level_CharacterSelect] Ready_ServerGameplay: Initialize_TargetingPreview failed.\n");
		return E_FAIL;
	}

	if (!m_PlayerController.Initialize_ClickMoveEffect(ETOUI(LEVEL::CHARACTER_SELECT)))
	{
		OutputDebugStringA("[Level_CharacterSelect] Ready_ServerGameplay: Initialize_ClickMoveEffect failed.\n");
		return E_FAIL;
	}

	return S_OK;
}

// m_pCameraTarget.lock() 값이 character와 같은 경우 true를 반환한다. character 값을 m_pCameraTarget에 기록한다. CCharacter::Set_MapPresentationSizeProfile에 m_FollowCameraProfile를 인자로 전달한다.
bool_t CLevel_CharacterSelect::Bind_CameraTarget(const shared_ptr<CCharacter>& character)
{
	// 판단 1. m_pCamera의 멤버 Set_FollowTarget에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pCamera || nullptr == character || nullptr == character->Get_Transform())
	{
		return false;
	}

	CCharacter::Set_MapPresentationSizeProfile(m_FollowCameraProfile);

	if (m_pCameraTarget.lock() == character)
	{
		return true;
	}

	m_pCamera->Set_FollowTarget(character->Get_Transform());
	m_pCamera->Set_FollowEnabled(true);

	m_pCameraTarget = character;

	return true;
}

// 호출 위치 · CLevel_CharacterSelect::Update_SelectionPanel
bool_t CLevel_CharacterSelect::Request_ClassChange(const size_t index)
{
	m_ClassSelectionPresentation.Stop();

	// 판단 1. index를 SUPPORTED_CLASSES의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (m_isCreateCharacterModalOpen || Is_CustomizingOpen() || MODE::SERVER_ARENA != m_eMode ||
		CLevelTransitionService::Is_Pending() || index >= SUPPORTED_CLASSES.size() || nullptr == m_pPlayerCommandSink)
	{
		return false;
	}

	// 판단 2. 클릭 시에는 가장 최근의 선택만 저장한다. 모델 준비와 프로토타입 변경은 이후 Update에서 진행한다.
	// 선택을 바꾼 순간에도 현재 서버 캐릭터는 유효하다.
	if (m_iRequestedClassIndex != index)
	{
		Reset_RequestedClassEffectPreparation();
	}

	m_iRequestedClassIndex = index;

	if (m_pClassAssetPreparation && m_iPreparingClassIndex != m_iRequestedClassIndex)
	{
		m_pClassAssetPreparation->Cancel_AsyncPreparation();
	}

	m_strStatus = string("Class preparation requested: ") + Get_CharacterClassName(SUPPORTED_CLASSES[index]) + ".";

	return true;
}

void CLevel_CharacterSelect::Advance_ClassAssetPreparation()
{
	if (CLevelTransitionService::Is_Pending())
	{
		m_iRequestedClassIndex.reset();
		Reset_RequestedClassEffectPreparation();

		if (m_pClassAssetPreparation)
		{
			m_pClassAssetPreparation->Cancel_AsyncPreparation();
			HRESULT result;
			string status;
			(void)m_pClassAssetPreparation->Poll_AsyncPreparation(false, result, status);
		}

		return;
	}

	if (!m_pClassAssetPreparation)
	{
		m_pClassAssetPreparation = std::make_unique<CLoading_Character>();
	}

	if (m_pClassAssetPreparation->Is_Preparing())
	{
		const bool_t wanted = m_iPreparingClassIndex == m_iRequestedClassIndex;
		HRESULT result = E_PENDING;
		string status;

		if (!m_pClassAssetPreparation->Poll_AsyncPreparation(wanted, result, status))
		{
			if (wanted && !status.empty())
			{
				m_strStatus = std::move(status);
			}

			return;
		}

		m_iPreparingClassIndex.reset();

		if (wanted && FAILED(result) && result != HRESULT_FROM_WIN32(ERROR_CANCELLED))
		{
			m_iRequestedClassIndex.reset();
			Reset_RequestedClassEffectPreparation();
			m_strStatus = status + " The active character was kept.";
			return;
		}
	}

	if (!m_iRequestedClassIndex)
	{
		return;
	}

	const size_t index = *m_iRequestedClassIndex;
	DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_VIEW pending;
	const bool_t awaitingSnapshot =
		m_iPendingClassIndex.has_value() || m_Replication.Try_Get_DeferredLocalCharacterClassReplacement(pending);

	if (index == m_iSelectedClassIndex && !awaitingSnapshot)
	{
		m_iRequestedClassIndex.reset();
		Reset_RequestedClassEffectPreparation();
		m_strStatus = "The selected class is already active.";
		return;
	}

	const auto characterClass = SUPPORTED_CLASSES[index];

	if (!CLoading_Character::Is_Ready(ETOUI(LEVEL::CHARACTER_SELECT), characterClass))
	{
		const HRESULT started = m_pClassAssetPreparation->Begin_AsyncPreparation(
			m_pDevice,
			m_pContext,
			ETOUI(LEVEL::CHARACTER_SELECT),
			characterClass);

		if (FAILED(started))
		{
			m_iRequestedClassIndex.reset();
			Reset_RequestedClassEffectPreparation();
			m_strStatus = "The selected class preparation could not start. The active character was kept.";
		}
		else if (started == S_OK)
		{
			m_iPreparingClassIndex = index;
		}

		return;
	}

	// 판단 1. 직업 변경 명령은 요청 순서대로 처리한다.
	// 뒤의 선택이 준비 중이어도 앞선 요청의 서버 확정 결과를 먼저 반영한다.
	if (awaitingSnapshot || CLASS_PRESENTATION_PREPARATION_STATE::IDLE != m_eClassPresentationPreparationState)
	{
		return;
	}

	// 현재 캐릭터는 대체 모델과 새 직업의 필수 이펙트 준비가 확정될 때까지 유지한다.
	// 준비는 서버에 직업 교체를 요청하기 전에 시작한다.
	// 새 스냅샷이 먼저 도착해 예전 몸체에 새 직업 상태가 적용되는 간격을 줄인다.
	auto effectProbe = CEffectPresentationService::Get_ProductCuePreparationProbe(m_RequestedClassEffectTargets);

	if (m_iRequestedClassEffectIndex != index || m_iRequestedClassEffectRevision != effectProbe.iCatalogRevision ||
		!effectProbe.bCatalogRevisionCurrent)
	{
		Reset_RequestedClassEffectPreparation();

		const auto prepared =
			CLoading_Character::Get_PreparedPresentation(ETOUI(LEVEL::CHARACTER_SELECT), characterClass);
		string status = prepared ? (prepared->HasSkillBindings ? prepared->EffectStatus : prepared->SkillStatus)
								 : "Class authoring was not prepared with its model prototypes.";

		// 판단 2. 직업의 액션·이펙트 문서는 선택적인 표현 자료다.
		// 손상된 액션만 격리해 서버가 허용한 직업은 계속 사용할 수 있게 한다.
		if (!prepared || !CEffectPresentationService::Queue_ProductCues_Priority(
							 prepared->HasEffectCues ? prepared->EffectCues.Cues : vector<ANIMATION_EFFECT_CUE>{},
							 m_RequestedClassEffectTargets,
							 status))
		{
			m_iRequestedClassIndex.reset();
			Reset_RequestedClassEffectPreparation();
			m_strStatus = "Class presentation preparation could not register: " + status +
						  " The active character was kept and remains playable.";
			return;
		}

		m_iRequestedClassEffectIndex = index;
		effectProbe = CEffectPresentationService::Get_ProductCuePreparationProbe(m_RequestedClassEffectTargets);
		m_iRequestedClassEffectRevision = effectProbe.iCatalogRevision;
	}

	if (!Is_ProductPrewarmTargetActivationReady(effectProbe, false))
	{
		m_strStatus =
			string("Preparing ") + Get_CharacterClassName(characterClass) + " Product Effects " +
			std::to_string(effectProbe.iPreparedCount + effectProbe.iFailedCount + effectProbe.iUnavailableCount) +
			"/" + std::to_string(effectProbe.iTargetCount) + ". The active character remains playable.";
		return;
	}

	// 개별 이펙트의 실패·미설치는 해당 표현의 최종 결과로 취급한다.
	// 직업 교체를 계속 기다리지 않도록 확정 경로에 경고를 남긴다.
	const uint32_t sequence = m_iNextClassChangeSequence++;

	if (0u == m_iNextClassChangeSequence)
	{
		m_iNextClassChangeSequence = 1u;
	}

	if (!m_pPlayerCommandSink->Request_ChangeCharacterClass(sequence, characterClass))
	{
		m_strStatus = "The class change request could not be sent.";
		m_iRequestedClassIndex.reset();
		Reset_RequestedClassEffectPreparation();
		return;
	}

	m_iPendingClassIndex = index;
	m_iPendingClassChangeSequence = sequence;
	m_ClassChangeDeadline = std::chrono::steady_clock::now() + CLASS_CHANGE_TIMEOUT;
	m_strStatus = string("Server class change requested: ") + Get_CharacterClassName(characterClass) + ".";
	m_iRequestedClassIndex.reset();
	Reset_RequestedClassEffectPreparation();
}

// 서버 직업 변경 결과를 소비해 보류 중인 변경 요청과 결과 상태를 캐릭터 선택 화면에 반영한다.
void CLevel_CharacterSelect::Consume_ClassChangeResults()
{
	S2C_CHARACTER_CLASS_CHANGE_RESULT result{};

	while (CNetworkManager::Get().Try_Consume_CharacterClassChangeResult(result))
	{
		// 판단 1. result.iClientSequence와 m_iPendingClassChangeSequence가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서
		// 건너뛴다.
		if (!m_iPendingClassIndex.has_value() || result.iClientSequence != m_iPendingClassChangeSequence ||
			result.eRequestedClass != SUPPORTED_CLASSES[*m_iPendingClassIndex])
		{
			continue;
		}

		if (CHARACTER_CLASS_CHANGE_RESULT::ACCEPTED == result.eResult)
		{
			m_strStatus = "Server approved the class change; waiting for snapshot.";
			continue;
		}

		m_iPendingClassIndex.reset();
		m_iPendingClassChangeSequence = 0u;

		switch (result.eResult)
		{
		case CHARACTER_CLASS_CHANGE_RESULT::REJECTED_SAME_CLASS:
			m_strStatus = "Server reports that class is already active.";
			break;
		case CHARACTER_CLASS_CHANGE_RESULT::REJECTED_STALE_SEQUENCE:
			m_strStatus = "Server rejected a stale class change request.";
			break;
		case CHARACTER_CLASS_CHANGE_RESULT::REJECTED_UNSUPPORTED_CLASS:
			m_strStatus = "Server rejected an unsupported class.";
			break;
		case CHARACTER_CLASS_CHANGE_RESULT::REJECTED_WRONG_WORLD:
			m_strStatus = "Class changes are unavailable in this Server world.";
			break;
		default:
			m_strStatus = "Server rejected the class change; the active character was kept.";
			break;
		}
	}
}

bool_t CLevel_CharacterSelect::Advance_DeferredClassPresentation()
{
	DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_VIEW Pending;

	if (!m_Replication.Try_Get_DeferredLocalCharacterClassReplacement(Pending))
	{
		Reset_ClassPresentationPreparation();
		return true;
	}

	if (0u == Pending.iGeneration || 0u == Pending.iServerTick || INVALID_NET_ENTITY_ID == Pending.iNetEntityId ||
		!Is_Supported_Playable_Character_Class(Pending.eCharacterClass))
	{
		m_strStatus = "Deferred class presentation snapshot identity is invalid.";
		return false;
	}

	const bool_t bNewGeneration = CLASS_PRESENTATION_PREPARATION_STATE::IDLE == m_eClassPresentationPreparationState ||
								  m_iClassPresentationPreparationGeneration != Pending.iGeneration ||
								  m_iClassPresentationNetEntityId != Pending.iNetEntityId ||
								  m_eClassPresentationTargetClass != Pending.eCharacterClass;

	if (bNewGeneration)
	{
		Reset_ClassPresentationPreparation();
		m_strClassPresentationCommitWarning.clear();
		m_iClassPresentationPreparationGeneration = Pending.iGeneration;
		m_iClassPresentationNetEntityId = Pending.iNetEntityId;
		m_eClassPresentationTargetClass = Pending.eCharacterClass;
		m_eClassPresentationPreparationState = CLASS_PRESENTATION_PREPARATION_STATE::WAITING_FOR_PRODUCT_EFFECTS;

		const auto IsolateRegistrationFailure = [this](const string& Status)
		{
			m_eClassPresentationPreparationState = CLASS_PRESENTATION_PREPARATION_STATE::REGISTRATION_FAILURE_ISOLATED;
			m_ClassPresentationEffectTargets.clear();
			m_strClassPresentationPreparationFailure = Status;
			OutputDebugStringA(("[Level_CharacterSelect] Class Effect preparation isolated: " + Status + "\n").c_str());
		};

		const CHARACTER_SPEC* pSpec = CCharacterCatalog::Find_Spec(Pending.eCharacterClass);

		if (nullptr == pSpec || nullptr == pSpec->pAssetName)
		{
			IsolateRegistrationFailure("Server class has no animation asset spec.");
		}
		else
		{
			const auto Prepared =
				CLoading_Character::Get_PreparedPresentation(ETOUI(LEVEL::CHARACTER_SELECT), Pending.eCharacterClass);
			string Status =
				Prepared ? Prepared->EffectStatus : "Class authoring was not prepared with its model prototypes.";

			if (Prepared && !Prepared->HasSkillBindings)
			{
				m_strClassPresentationCommitWarning = "Skill presentation isolated: " + Prepared->SkillStatus + ".";
			}

			if (!Prepared || !Prepared->HasEffectCues ||
				!CEffectPresentationService::Queue_ProductCues_Priority(
					Prepared->EffectCues.Cues,
					m_ClassPresentationEffectTargets,
					Status))
			{
				IsolateRegistrationFailure(Status);
			}
			else if (!Prepared->EffectCues.UnavailableEffectAssetIds.empty())
			{
				const auto& unavailable = Prepared->EffectCues.UnavailableEffectAssetIds;

				if (!m_strClassPresentationCommitWarning.empty())
				{
					m_strClassPresentationCommitWarning += " ";
				}

				m_strClassPresentationCommitWarning +=
					std::to_string(unavailable.size()) +
					" authored Effect target(s) absent from the catalog were isolated. First: " + unavailable.front() +
					".";
			}
		}
	}

	const EFFECT_PRODUCT_PREWARM_TARGET_PROBE Probe =
		CEffectPresentationService::Get_ProductCuePreparationProbe(m_ClassPresentationEffectTargets);
	const bool_t bRegistrationFailureIsolated =
		CLASS_PRESENTATION_PREPARATION_STATE::REGISTRATION_FAILURE_ISOLATED == m_eClassPresentationPreparationState;

	if (!Is_ProductPrewarmTargetActivationReady(Probe, bRegistrationFailureIsolated))
	{
		if (bRegistrationFailureIsolated)
		{
			m_strStatus = "Class Effect preparation was isolated; waiting for the "
						  "current Product Effect catalog revision before presentation commit.";
		}
		else
		{
			m_strStatus = string("Preparing ") + Get_CharacterClassName(Pending.eCharacterClass) + " Product Effects " +
						  std::to_string(Probe.iPreparedCount + Probe.iFailedCount + Probe.iUnavailableCount) + "/" +
						  std::to_string(Probe.iTargetCount) + " (selected pending " +
						  std::to_string(Probe.iPendingCount) + ", background pending " +
						  std::to_string(Probe.iQueuePendingCount) + ").";
		}

		return true;
	}

	// 판단 1. 직업·엔티티 세대마다 한 번만 교체를 시도한다. 반복 스냅샷은 준비 상태를 갱신하고 다른 세대가 올 때 재시도한다.
	if (m_hasClassPresentationCommitAttempted)
	{
		return true;
	}

	m_hasClassPresentationCommitAttempted = true;

	const DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT CommitResult =
		m_Replication.Commit_DeferredLocalCharacterClassReplacement();

	switch (CommitResult)
	{
	case DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT::NO_PENDING:
		Reset_ClassPresentationPreparation();
		return true;

	case DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT::COMMITTED:
		if (bRegistrationFailureIsolated)
		{
			if (!m_strClassPresentationCommitWarning.empty())
			{
				m_strClassPresentationCommitWarning += " ";
			}

			m_strClassPresentationCommitWarning +=
				"Effect preparation was isolated: " + m_strClassPresentationPreparationFailure;
		}
		else if (0u != Probe.iFailedCount + Probe.iUnavailableCount)
		{
			if (!m_strClassPresentationCommitWarning.empty())
			{
				m_strClassPresentationCommitWarning += " ";
			}

			m_strClassPresentationCommitWarning += std::to_string(Probe.iFailedCount + Probe.iUnavailableCount) +
												   " Product Effect target(s) were isolated.";
		}
		m_strStatus = string("Prepared and committed ") + Get_CharacterClassName(Pending.eCharacterClass) +
					  " from Server snapshot generation " + std::to_string(Pending.iGeneration) + ".";
		Reset_ClassPresentationPreparation();
		return true;

	case DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT::RECOVERED_FAILURE:
		m_strStatus =
			"Class presentation commit failed; returning to Lobby instead of leaving Character Select input blocked.";
		return false;

	case DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_RESULT::FATAL_FAILURE:
	default:
		m_strStatus = "Deferred class presentation commit failed fatally.";
		return false;
	}
}

// 클래스 변경을 요청했거나 클래스 에셋을 준비 중이거나 서버 승인 클래스 교체가 남으면 선택 화면의 표현 준비가 진행 중이라고 본다.
bool_t CLevel_CharacterSelect::Is_ClassPresentationPreparationPending() const
{
	return m_iRequestedClassIndex || (m_pClassAssetPreparation && m_pClassAssetPreparation->Is_Preparing()) ||
		   Is_AuthoritativeClassReplacementPending();
}

bool_t CLevel_CharacterSelect::Is_AuthoritativeClassReplacementPending() const
{
	// 판단 1. 송신 후에는 서버가 이미 새 스킬 프로필을 사용하고 있을 수 있다.
	// 새 직업 스냅샷을 기다리는 동안 구 직업 스킬 입력은 막는다.
	if (m_iPendingClassIndex || CLASS_PRESENTATION_PREPARATION_STATE::IDLE != m_eClassPresentationPreparationState)
	{
		return true;
	}

	DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_VIEW pending;

	return m_Replication.Try_Get_DeferredLocalCharacterClassReplacement(pending);
}

// m_RequestedClassEffectTargets를 비우고 m_iRequestedClassEffectRevision 값을 0u로 되돌린다.
void CLevel_CharacterSelect::Reset_RequestedClassEffectPreparation()
{
	m_iRequestedClassEffectIndex.reset();
	m_iRequestedClassEffectRevision = 0u;
	m_RequestedClassEffectTargets.clear();
}

// m_ClassPresentationEffectTargets, m_strClassPresentationPreparationFailure를 비우고 m_hasClassPresentationCommitAttempted 값을 false로 되돌린다.
void CLevel_CharacterSelect::Reset_ClassPresentationPreparation()
{
	m_eClassPresentationPreparationState = CLASS_PRESENTATION_PREPARATION_STATE::IDLE;
	m_iClassPresentationPreparationGeneration = 0u;
	m_iClassPresentationNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	m_eClassPresentationTargetClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	m_hasClassPresentationCommitAttempted = false;
	m_ClassPresentationEffectTargets.clear();
	m_strClassPresentationPreparationFailure.clear();
}

bool_t CLevel_CharacterSelect::Synchronize_LocalCharacter()
{
	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	// 판단 1. localCharacter의 멤버 Get_Spec에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == localCharacter || nullptr == localCharacter->Get_Spec())
	{
		return false;
	}

	const auto selected =
		std::find(SUPPORTED_CLASSES.begin(), SUPPORTED_CLASSES.end(), localCharacter->Get_Spec()->eCharacterClass);

	// 판단 2. SUPPORTED_CLASSES의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (SUPPORTED_CLASSES.end() == selected)
	{
		return false;
	}

	const size_t selectedIndex = static_cast<size_t>(std::distance(SUPPORTED_CLASSES.begin(), selected));

	const bool_t bPresentationChanged = m_pActiveCharacter != localCharacter;

	if (bPresentationChanged)
	{
		CAnimationTargetService::Unbind(m_pActiveCharacter);
		CAnimationTargetService::Bind(localCharacter);

		if (!Bind_CameraTarget(localCharacter))
		{
			return false;
		}

		m_PlayerController.Rebind_LocalCharacter(localCharacter);
		m_pActiveCharacter = localCharacter;
		// 외형 세트는 직업별이므로 새 모델에는 그 직업에서 유효한 세트만 적용한다.
		m_CustomizingOutfit = {};

		// 외형 편집 모델은 투구를 벗긴 상태다. 직업을 교체할 때 그 직업의 기본 머리도 바로 적용한다.
		if (nullptr != m_pCustomizingView && m_pCustomizingView->Is_Open())
		{
			Apply_CustomizingHair();
		}
	}

	m_iSelectedClassIndex = selectedIndex;

	if (!CCharacterSelectionState::Select(localCharacter->Get_Spec()->eCharacterClass))
	{
		return false;
	}

	if (m_iPendingClassIndex.has_value() && *m_iPendingClassIndex == selectedIndex)
	{
		m_iPendingClassIndex.reset();
		m_iPendingClassChangeSequence = 0u;
		m_strStatus = string("Class changed to ") +
					  Get_CharacterClassName(localCharacter->Get_Spec()->eCharacterClass) +
					  ". Skills now resolve from the new class.";

		if (!m_strClassPresentationCommitWarning.empty())
		{
			m_strStatus += " " + m_strClassPresentationCommitWarning;
			m_strClassPresentationCommitWarning.clear();
		}
	}
	else if (bPresentationChanged && !m_strClassPresentationCommitWarning.empty())
	{
		m_strStatus += " " + m_strClassPresentationCommitWarning;
		m_strClassPresentationCommitWarning.clear();
	}

	return true;
}

// 호출 위치 · CLevel_CharacterSelect::Update_Connecting
// 입력 reason와 "character-select.server-disconnect"를 Return_ServerArenaToLobby에 전달한다.
void CLevel_CharacterSelect::Fail_ServerArena(
	const string& reason, const LostArk::Shared::SESSION_DIAGNOSTIC_REASON diagnosticReason)
{
	CLevelTransitionService::Report_Recovery(diagnosticReason, "character-select.server-arena-failure", reason);
	Return_ServerArenaToLobby(reason, "character-select.server-disconnect");
}

// Return_ServerArenaToLobby에 "Leaving Server Arena.", "character-select.back"를 인자로 전달한다.
void CLevel_CharacterSelect::Leave_ServerArena()
{
	Return_ServerArenaToLobby("Leaving Server Arena.", "character-select.back");
}

// MODE::RETURNING_TO_LOBBY 값을 m_eMode에 기록한다. 입력 pTransitionSource와 LEVEL::LOBBY를 CLevelTransitionService::Request_Load에 전달한다.
void CLevel_CharacterSelect::Return_ServerArenaToLobby(const string& reason, const char_t* pTransitionSource)
{
	m_ClassSelectionPresentation.Stop();

	if (m_pClassAssetPreparation)
	{
		m_pClassAssetPreparation->Cancel_AsyncPreparation();
	}

	m_iRequestedClassIndex.reset();
	CAnimationTargetService::Unbind(m_pActiveCharacter);
	m_pActiveCharacter.reset();
	CNetworkManager::Get().Close_ServerConnection();
	m_Replication.Reset();
	m_PlayerController.Set_LocalCharacter(nullptr);
	m_eMode = MODE::RETURNING_TO_LOBBY;
	Reset_ArenaSpawnRequest();
	m_iPendingClassIndex.reset();
	m_iPendingClassChangeSequence = 0u;
	Reset_ClassPresentationPreparation();
	m_strClassPresentationCommitWarning.clear();
	m_strStatus = reason + " Returning to Lobby; local gameplay fallback is disabled.";

	if (!CLevelTransitionService::Request_Load(LEVEL::LOBBY, pTransitionSource))
	{
		m_strStatus += " " + CLevelTransitionService::Get_Status();
	}
}

// 서버 연결과 복제 진행을 검사해 로컬 캐릭터가 준비되면 선택 아레나 진입을 확정한다.
void CLevel_CharacterSelect::Update_Connecting()
{
	// 판단 1. 연결 상실·복제 실패·바인딩 실패는 해당 이유로 진입을 정리한다.
	CNetworkManager& network = CNetworkManager::Get();

	if (!network.Is_Connected())
	{
		Fail_ServerArena(
			"Server disconnected before arena admission.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECTION_LOST);
		return;
	}

	if (!m_Replication.Update())
	{
		Fail_ServerArena(
			"Arena replication failed while staging the character.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_REPLICATION_FAILED);
		return;
	}

	if (nullptr != m_Replication.Get_LocalCharacter())
	{
		if (!Commit_ServerArena())
		{
			Fail_ServerArena(
				"Replicated character could not bind to Server Arena.",
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_REPLICATION_FAILED);
		}

		return;
	}

	if (std::chrono::steady_clock::now() >= m_ConnectionDeadline)
	{
		Fail_ServerArena(
			"Server arena admission timed out after 5 seconds.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_APPROVAL_TIMEOUT);
	}
}

void CLevel_CharacterSelect::Update_ServerArena()
{
	// 전송 승인 패킷은 대상 월드의 스폰·스냅샷보다 앞선다. 먼저 인계해 직업 선택의 맵과 프로토타입으로 새 월드를 만들지 않게 한다.
	const SERVER_WORLD_TRANSFER_PUMP_RESULT transferResult =
		CLevelTransitionService::Pump_ServerApprovedWorldTransfer(LEVEL::CHARACTER_SELECT);

	if (SERVER_WORLD_TRANSFER_PUMP_RESULT::REQUESTED == transferResult)
	{
		m_preserveServerConnectionForTransfer = true;
		return;
	}

	if (SERVER_WORLD_TRANSFER_PUMP_RESULT::RECOVERY_REQUESTED == transferResult)
	{
		return;
	}

	Consume_ClassChangeResults();
	LostArk::Shared::S2C_WORLD_ENTITY_SPAWN_RESULT spawnResult{};

	while (CNetworkManager::Get().Try_Consume_WorldEntitySpawnResult(spawnResult))
	{
		const auto option = std::find_if(
			ARENA_SPAWN_OPTIONS.begin(),
			ARENA_SPAWN_OPTIONS.end(),
			[&spawnResult](const ARENA_SPAWN_OPTION& candidate)
			{
				return spawnResult.strPlacementId == candidate.pStableId;
			});

		if (ARENA_SPAWN_OPTIONS.end() == option)
		{
			continue;
		}

		const size_t optionIndex = static_cast<size_t>(std::distance(ARENA_SPAWN_OPTIONS.begin(), option));

		if (LostArk::Shared::WORLD_ENTITY_SPAWN_RESULT::REJECTED == spawnResult.eResult)
		{
			m_ArenaSpawnAccepted[optionIndex] = false;
			m_strStatus = string{"Server rejected "} + option->pLabel + " spawn; retry is available.";
		}
		else
		{
			m_ArenaSpawnAccepted[optionIndex] = true;
			m_strStatus = string{"Server accepted "} + option->pLabel + " spawn.";
		}

		if (m_iPendingArenaSpawnIndex == optionIndex)
		{
			if (LostArk::Shared::WORLD_ENTITY_SPAWN_RESULT::REJECTED == spawnResult.eResult)
			{
				m_pArenaSpawnGate->Mark_RequestFailed();
				m_iPendingArenaSpawnIndex.reset();
				m_iArenaSpawnIntentIndex.reset();
				m_ValtanEffectPreparationTargets.clear();
			}
			else
			{
				Reset_ArenaSpawnRequest();
			}
		}
	}

	if (!m_Replication.Update())
	{
		Fail_ServerArena(
			"Server presentation failed.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_REPLICATION_FAILED);
		return;
	}

	if (!Advance_DeferredClassPresentation())
	{
		Fail_ServerArena(
			"Deferred Server class presentation failed.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_REPLICATION_FAILED);
		return;
	}

	string presentationFailure;

	if (m_Replication.Try_Consume_PresentationFailure(presentationFailure))
	{
		m_strStatus = std::move(presentationFailure);
	}

	if (m_Replication.Has_PendingConnectionLoss() || !CNetworkManager::Get().Is_Connected())
	{
		Fail_ServerArena("Server disconnected.", LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_CONNECTION_LOST);
		return;
	}

	if (!Synchronize_LocalCharacter())
	{
		Fail_ServerArena(
			"The replicated local character is unavailable.",
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_REPLICATION_FAILED);
		return;
	}

	Advance_ClassAssetPreparation();

	if (Is_ProductPointerHovered() || m_ClassSelectionPresentation.Is_InspectionPickArmed())
	{
		CGameInstance::Get().SetMouseButtonBlocked(DIM::LB, true);
	}

	// 판단 1. 이 시점까지 서버 복제·교체 준비는 끝났다. 시험 캐릭터의 입력만 모달·무비·교체 대기에서 생략한다.
	if (!m_isCreateCharacterModalOpen && !Is_ProductPresentationOpen() && !Is_AuthoritativeClassReplacementPending())
	{
		m_PlayerController.Update({.gameplayCommands = nullptr != m_pCamera && m_pCamera->Is_FollowEnabled()});
	}

	DEFERRED_LOCAL_CHARACTER_CLASS_REPLACEMENT_VIEW pendingClassSnapshot;

	if (m_iPendingClassIndex.has_value() &&
		!m_Replication.Try_Get_DeferredLocalCharacterClassReplacement(pendingClassSnapshot) &&
		CLASS_PRESENTATION_PREPARATION_STATE::IDLE == m_eClassPresentationPreparationState &&
		std::chrono::steady_clock::now() >= m_ClassChangeDeadline)
	{
		m_iPendingClassIndex.reset();
		m_iPendingClassChangeSequence = 0u;
		m_strStatus = "Class change was not observed within 5 seconds; the active presentation was kept.";
	}

	for (size_t index = 0; index < ARENA_SPAWN_OPTIONS.size(); ++index)
	{
		if (m_Replication.Has_WorldEntity(ARENA_SPAWN_OPTIONS[index].pArchetypeId))
		{
			m_ArenaSpawnAccepted[index] = true;

			if (m_iPendingArenaSpawnIndex == index || m_iArenaSpawnIntentIndex == index)
			{
				Reset_ArenaSpawnRequest();
			}
		}
	}

	Advance_ArenaSpawnRequest();

	if (m_iPendingArenaSpawnIndex.has_value() && std::chrono::steady_clock::now() >= m_ArenaSpawnRequestDeadline)
	{
		m_pArenaSpawnGate->Mark_ResponseTimedOut();
		m_iPendingArenaSpawnIndex.reset();
		m_iArenaSpawnIntentIndex.reset();
		m_ValtanEffectPreparationTargets.clear();
		m_strStatus = "Arena spawn response timed out; retry is available.";
	}
}

// localCharacter가 null인 경우 false를 반환한다. MODE::SERVER_ARENA 값을 m_eMode에 기록한다. m_PlayerController.Set_LocalCharacter에 localCharacter를 인자로 전달한다.
bool_t CLevel_CharacterSelect::Commit_ServerArena()
{
	const shared_ptr<CCharacter> localCharacter = m_Replication.Get_LocalCharacter();

	if (nullptr == localCharacter)
	{
		return false;
	}

	m_PlayerController.Set_LocalCharacter(localCharacter);
	m_pActiveCharacter.reset();

	if (!Synchronize_LocalCharacter())
	{
		return false;
	}

	m_eMode = MODE::SERVER_ARENA;
	m_strStatus = "Server Arena active. Select a class thumbnail, then test its skill keys.";

	return true;
}

bool_t CLevel_CharacterSelect::Request_SelectedArenaSpawn()
{
	// 판단 1. m_iSelectedArenaSpawnIndex를 ARENA_SPAWN_OPTIONS의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음
	// 위치다.
	if (m_isCreateCharacterModalOpen || MODE::SERVER_ARENA != m_eMode || Is_ClassPresentationPreparationPending() ||
		m_iSelectedArenaSpawnIndex >= ARENA_SPAWN_OPTIONS.size() || m_iPendingArenaSpawnIndex.has_value() ||
		m_pArenaSpawnGate->Is_Busy() || m_ArenaSpawnAccepted[m_iSelectedArenaSpawnIndex])
	{
		return false;
	}

	const ARENA_SPAWN_OPTION& option = ARENA_SPAWN_OPTIONS[m_iSelectedArenaSpawnIndex];

	if (!m_pArenaSpawnGate->Begin(option.requiresValtanPrewarm))
	{
		return false;
	}

	m_iArenaSpawnIntentIndex = m_iSelectedArenaSpawnIndex;

	if (option.requiresValtanPrewarm)
	{
		CValtanCanonicalProductReadAdmission ProductAdmission;
		string Status;
		VALTAN_CANONICAL_READ_DIAGNOSTIC ProductDiagnostic;

		if (!ProductAdmission.Acquire(ProductDiagnostic))
		{
			Isolate_ValtanSpawnPreparationFailure(ProductDiagnostic.strStatus, false);
			return false;
		}

		VALTAN_PATTERN_EFFECT_CUE_DOCUMENT CueDocument;

		// 판단 2. CActorCatalog::Find_Boss도 CueDocument를 사용하므로 먼저 Load_ForProductPrewarm의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (!CValtanPatternEffectCueDocument::Load_ForProductPrewarm(CueDocument, Status) || CueDocument.Cues.empty())
		{
			if (Status.empty())
			{
				Status = "Valtan Product Effect cue contract has no targets.";
			}

			Isolate_ValtanSpawnPreparationFailure(Status, false);
			return false;
		}

		const BOSS_ACTOR_ENTRY* pBossActor = CActorCatalog::Find_Boss(CueDocument.strOwnerArchetypeId);

		// 판단 3. pBossActor의 멤버 combatObjectVisuals에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == pBossActor || pBossActor->combatObjectVisuals.empty())
		{
			Status = nullptr == pBossActor ? CActorCatalog::Get_Status()
										   : "Valtan BossCatalog has no combat-object visuals to prepare.";
			Isolate_ValtanSpawnPreparationFailure(Status, false);
			return false;
		}

		vector<string> EffectAssetIds{
			"effect.valtan.action.420627.stage000.full.restore",
			"effect.valtan.action.420628.stage000.full.restore"};

		EffectAssetIds.reserve(CueDocument.Cues.size() + pBossActor->combatObjectVisuals.size());
#ifdef _DEBUG
		vector<string> OptionalV1EffectAssetIds;
		OptionalV1EffectAssetIds.reserve(CueDocument.Cues.size());
#endif
		// 판단 4. EffectAssetIds에 넣을 값은 CueDocument.Cues의 각 항목에서 가져온다.
		for (const VALTAN_PATTERN_EFFECT_CUE& Cue : CueDocument.Cues)
		{
			EffectAssetIds.push_back(Cue.strEffectAssetId);
#ifdef _DEBUG
			if (!Cue.strV1EffectAssetId.empty())
			{
				OptionalV1EffectAssetIds.push_back(Cue.strV1EffectAssetId);
			}
#endif
		}

		for (const BOSS_COMBAT_OBJECT_VISUAL_ENTRY& Visual : pBossActor->combatObjectVisuals)
		{
			if (BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1 == Visual.activeEffectKind)
			{
				EffectAssetIds.push_back(Visual.effectAssetId);
			}

			if (!Visual.hitEffectAssetId.empty())
			{
				EffectAssetIds.push_back(Visual.hitEffectAssetId);
			}

			if (!Visual.armedEffectAssetId.empty())
			{
				EffectAssetIds.push_back(Visual.armedEffectAssetId);
			}
		}

		if (!ProductAdmission.Validate_StillCurrent(Status))
		{
			Isolate_ValtanSpawnPreparationFailure(Status, false);
			return false;
		}
#ifdef _DEBUG
		// 판단 5. 선택 V1 시연을 먼저 등록한 뒤 필수 V0를 우선 큐에 넣는다. 소환 가능 여부는 V0와 전투 객체 준비가 결정한다.
		if (!OptionalV1EffectAssetIds.empty())
		{
			vector<string> IgnoredV1Targets;
			string V1Status;

			if (!CEffectPresentationService::Queue_ProductTargets_Priority(
					OptionalV1EffectAssetIds,
					IgnoredV1Targets,
					V1Status))
			{
				OutputDebugStringA(
					("[Level_CharacterSelect] Optional Valtan Material V1 prewarm registration isolated: " + V1Status +
					 "\n")
						.c_str());
			}
		}
#endif
		if (!CEffectPresentationService::Queue_ProductTargets_Priority(
				EffectAssetIds,
				m_ValtanEffectPreparationTargets,
				Status) ||
			m_ValtanEffectPreparationTargets.empty())
		{
			if (Status.empty())
			{
				Status = "No unique Valtan Product Effect target was registered.";
			}

			Isolate_ValtanSpawnPreparationFailure(Status, false);
			return false;
		}

		m_ValtanPrewarmDeadline = std::chrono::steady_clock::now() + CCharacterSelectArenaSpawnGate::PREWARM_TIMEOUT;
		m_strStatus = "Priority-prewarming " + std::to_string(m_ValtanEffectPreparationTargets.size()) +
					  " unique Valtan Product Effects before the Server spawn request.";
		return true;
	}

	Advance_ArenaSpawnRequest();

	return m_iPendingArenaSpawnIndex == m_iSelectedArenaSpawnIndex;
}

// m_pWorldEntityCommandSink->Request_SpawnWorldEntity에 option.pStableId를 넘겨 요청을 제출한다.
void CLevel_CharacterSelect::Advance_ArenaSpawnRequest()
{
	// 판단 1. m_iArenaSpawnIntentIndex를 ARENA_SPAWN_OPTIONS의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음
	// 위치다.
	if (!m_iArenaSpawnIntentIndex.has_value() || *m_iArenaSpawnIntentIndex >= ARENA_SPAWN_OPTIONS.size())
	{
		return;
	}

	const size_t optionIndex = *m_iArenaSpawnIntentIndex;
	const ARENA_SPAWN_OPTION& option = ARENA_SPAWN_OPTIONS[optionIndex];

	if (m_pArenaSpawnGate->Is_Preparing())
	{
		const EFFECT_PRODUCT_PREWARM_TARGET_PROBE Probe =
			CEffectPresentationService::Get_ProductCuePreparationProbe(m_ValtanEffectPreparationTargets);

		if (Probe.bSettled)
		{
			const size_t iExpectedTargetCount = m_ValtanEffectPreparationTargets.size();
			const bool_t bAllTargetsPrepared =
				0u != iExpectedTargetCount && Probe.iTargetCount == iExpectedTargetCount &&
				Probe.iPreparedCount == iExpectedTargetCount && 0u == Probe.iPendingCount && 0u == Probe.iFailedCount &&
				0u == Probe.iUnavailableCount;

			if (!bAllTargetsPrepared || !m_pArenaSpawnGate->Mark_PrewarmReady())
			{
				Isolate_ValtanSpawnPreparationFailure(
					"One or more Valtan Product Effects failed closed during "
					"priority prewarm.",
					false);
				return;
			}
		}
		else
		{
			if (std::chrono::steady_clock::now() >= m_ValtanPrewarmDeadline)
			{
				Isolate_ValtanSpawnPreparationFailure(
					"Valtan Product Effect priority prewarm timed out after "
					"30 seconds.",
					true);
				return;
			}

			m_strStatus = "Priority-prewarming Valtan Product Effects " + std::to_string(Probe.iPreparedCount) + "/" +
						  std::to_string(Probe.iTargetCount) + " (boss pending " + std::to_string(Probe.iPendingCount) +
						  ", total preserved queue pending " + std::to_string(Probe.iQueuePendingCount) + ").";
			return;
		}
	}

	if (CHARACTER_SELECT_ARENA_SPAWN_GATE_STATE::REQUEST_READY != m_pArenaSpawnGate->Get_State())
	{
		return;
	}

	if (option.requiresValtanPrewarm &&
		FAILED(CLoading_BossValtan::Ensure_Prototypes(m_pDevice, m_pContext, ETOUI(LEVEL::CHARACTER_SELECT))))
	{
		Isolate_ValtanSpawnPreparationFailure(
			"Valtan prototypes failed to prepare after Product Effect prewarm.",
			false);
		return;
	}

	if (!m_pArenaSpawnGate->Try_ConsumeServerRequest())
	{
		return;
	}

	if (nullptr == m_pWorldEntityCommandSink || !m_pWorldEntityCommandSink->Request_SpawnWorldEntity(option.pStableId))
	{
		m_pArenaSpawnGate->Mark_RequestFailed();
		m_iArenaSpawnIntentIndex.reset();
		m_ValtanEffectPreparationTargets.clear();
		m_strStatus = string{option.pLabel} + " spawn request could not be sent; retry is available.";
		return;
	}

	m_iPendingArenaSpawnIndex = optionIndex;
	m_ArenaSpawnRequestDeadline = std::chrono::steady_clock::now() + ARENA_SPAWN_REQUEST_TIMEOUT;
	m_strStatus = string{option.pLabel} + " spawn requested from Server.";
}

// 호출 위치 · CLevel_CharacterSelect::Request_SelectedArenaSpawn
// m_iArenaSpawnIntentIndex에 보관한 참조를 해제한다.
void CLevel_CharacterSelect::Isolate_ValtanSpawnPreparationFailure(const string& reason, const bool_t bTimedOut)
{
	m_pArenaSpawnGate->Mark_PrewarmFailed(bTimedOut);
	m_iArenaSpawnIntentIndex.reset();
	m_ValtanEffectPreparationTargets.clear();
	m_strStatus = reason + " No Server spawn was requested; retry is available.";
	OutputDebugStringA(("[Level_CharacterSelect] Valtan spawn preparation isolated: " + m_strStatus + "\n").c_str());
}

// m_ValtanEffectPreparationTargets에 보관한 항목을 비운다. m_iArenaSpawnIntentIndex, m_iPendingArenaSpawnIndex의 참조를 해제한다.
void CLevel_CharacterSelect::Reset_ArenaSpawnRequest()
{
	m_pArenaSpawnGate->Reset();
	m_iArenaSpawnIntentIndex.reset();
	m_iPendingArenaSpawnIndex.reset();
	m_ValtanEffectPreparationTargets.clear();
}

void CLevel_CharacterSelect::Open_CreateCharacterModal()
{
	if (MODE::SERVER_ARENA != m_eMode || m_iSelectedClassIndex >= SUPPORTED_CLASSES.size() ||
		m_iPendingClassIndex.has_value() || Is_ClassPresentationPreparationPending() ||
		CLevelTransitionService::Is_Pending())
	{
		m_strStatus = "Character creation is unavailable while another action is pending.";
		return;
	}

	Set_CreateCharacterModalVisible(true);
	CUIInputRouter::Get().Claim_Mouse_This_Frame();
	m_strStatus = "Enter a 1-32 byte nickname, then confirm.";
	// 판단 1. 다시 연 닉네임 창은 보존한 UTF-8 초안을 UTF-16 입력 버퍼로 복원한다.
	m_NicknameDraftW.clear();

	if ('\0' != m_NicknameDraft[0])
	{
		wchar_t wide[LostArk::Shared::MAX_NICKNAME_BYTES + 1u]{};
		const int32_t iWideLength =
			::MultiByteToWideChar(CP_UTF8, 0, m_NicknameDraft.data(), -1, wide, static_cast<int32_t>(std::size(wide)));

		if (iWideLength > 1)
		{
			m_NicknameDraftW.assign(wide, static_cast<size_t>(iWideLength - 1));
		}
	}

	CUIInputRouter::Get().Start_TextInput();
}

bool_t CLevel_CharacterSelect::Confirm_CreateCharacter()
{
	// 판단 1. m_iSelectedClassIndex를 SUPPORTED_CLASSES의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (MODE::SERVER_ARENA != m_eMode || m_iSelectedClassIndex >= SUPPORTED_CLASSES.size() ||
		Is_ClassPresentationPreparationPending())
	{
		m_strStatus = "The selected class is unavailable.";
		return false;
	}

	const string nickname{m_NicknameDraft.data()};

	if (!LostArk::Shared::Is_Valid_PlayerNickname(nickname))
	{
		m_strStatus = "Use 1-32 UTF-8 bytes with no control or edge whitespace.";
		return false;
	}

	// 외형을 편집했다면 생성 요청에 그 모습을 보관한다. 편집 이력이 없으면 직업 기본 외형을 쓴다.
	string strAppearance;

	if (nullptr != m_pCustomizingView && nullptr != m_pActiveCharacter)
	{
		strAppearance = m_pCustomizingView->Serialize_Appearance(m_pActiveCharacter);
	}

	if (!CCharacterSelectionState::Stage_Creation(SUPPORTED_CLASSES[m_iSelectedClassIndex], nickname, strAppearance))
	{
		m_strStatus = "The character identity could not be staged.";
		return false;
	}

	if (!Enter_Stage(LOBBY_STAGE::BERN))
	{
		CCharacterSelectionState::Cancel_PendingCreation();
		return false;
	}

	return true;
}

// Set_CreateCharacterModalVisible에 false를 인자로 전달한다.
void CLevel_CharacterSelect::Cancel_CreateCharacter()
{
	CCharacterSelectionState::Cancel_PendingCreation();
	Set_CreateCharacterModalVisible(false);
	m_strStatus = "Character creation canceled.";
	CUIInputRouter::Get().Stop_TextInput();
}

// 호출 위치 · CLevel_CharacterSelect::Initialize
// visible 값을 m_isCreateCharacterModalOpen에 기록한다. 입력 visible와 "CreateCharacterModal_Panel"를 m_pClassSelectView->Set_SlotVisible에 전달한다.
void CLevel_CharacterSelect::Set_CreateCharacterModalVisible(const bool_t visible)
{
	m_isCreateCharacterModalOpen = visible;
	m_pClassSelectView->Set_SlotVisible("CreateCharacterModal_Panel", visible);
	m_pClassSelectView->Set_SlotVisible("CreateCharacterModal_TextBox", visible);
	m_pClassSelectView->Set_SlotVisible("CreateCharacterModal_ConfirmButton", visible);
	m_pClassSelectView->Set_SlotVisible("CreateCharacterModal_CancelButton", visible);
}

void CLevel_CharacterSelect::Update_CreateCharacterModalInput()
{
	CUIInputRouter& Router = CUIInputRouter::Get();
	// 닉네임 모달은 배경을 포함해 열려 있는 동안 포인터를 점유한다. 버튼 밖을 눌러도 뒤쪽 시험장에 전달되지 않는다.
	Router.Claim_Mouse_This_Frame();

	const f32_t fRefWidth = m_pClassSelectView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pClassSelectView->Get_ResolutionHeight();
	bool_t confirmFromButton = false;
	bool_t cancel = false;
	// CLevel_CharacterSelect::Update_CreateCharacterModalInput의 MODAL_BUTTONS에서 pSlotId, pOutClicked를 함께 보관한다.
	struct MODAL_BUTTON
	{
		const char_t* pSlotId;
		bool_t* pOutClicked;
	};
	const MODAL_BUTTON MODAL_BUTTONS[] = {
		{"CreateCharacterModal_ConfirmButton", &confirmFromButton},
		{"CreateCharacterModal_CancelButton", &cancel},
	};

	for (const MODAL_BUTTON& Button : MODAL_BUTTONS)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pClassSelectView->Get_SlotRect(Button.pSlotId, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const bool_t bHovered = Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

		m_pClassSelectView->Set_SlotTexture(
			Button.pSlotId,
			bHovered ? "UI/ClassSelect/Common/NormalButtonHover.png" : "UI/ClassSelect/Common/NormalButton.png");

		if (bHovered)
		{
			Router.Claim_Mouse_This_Frame();

			if (Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
			{
				Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
				*Button.pOutClicked = true;
			}
		}
	}

	// 확정한 한글과 일반 키 입력은 라우터의 WM_CHAR 큐에서 받아 닉네임에 적용한다. 아직 조합 중인 글자는 렌더 시점에 IME에서 따로 읽는다.
	const auto Fn_EraseLastCodePoint = [this]()
	{
		// 판단 2. m_NicknameDraftW에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (m_NicknameDraftW.empty())
		{
			return;
		}

		size_t iErase = 1;

		// 보조 평면 문자는 UTF-16 코드 단위 두 개이므로 지울 때 서로게이트 쌍을 함께 제거한다.
		if (m_NicknameDraftW.size() >= 2 && m_NicknameDraftW.back() >= 0xDC00 && m_NicknameDraftW.back() <= 0xDFFF &&
			m_NicknameDraftW[m_NicknameDraftW.size() - 2] >= 0xD800 &&
			m_NicknameDraftW[m_NicknameDraftW.size() - 2] <= 0xDBFF)
		{
			iErase = 2;
		}

		m_NicknameDraftW.resize(m_NicknameDraftW.size() - iErase);
	};

	bool_t confirmFromEnter = false;
	bool_t textChanged = false;
	const wstring_t typed = Router.Take_TypedChars();

	// 판단 3. m_NicknameDraftW에 넣을 값은 typed의 각 항목에서 가져온다.
	for (const wchar_t ch : typed)
	{
		if (L'\r' == ch || L'\n' == ch)
		{
			confirmFromEnter = true;
		}
		else if (L'\x1b' == ch)
		{
			// Escape는 현재 닉네임 모달을 닫는다.
			cancel = true;
		}
		else if (L'\b' == ch)
		{
			if (!m_NicknameDraftW.empty())
			{
				Fn_EraseLastCodePoint();
				textChanged = true;
			}
		}
		else if (ch >= L' ' && L'\x7f' != ch)
		{
			m_NicknameDraftW.push_back(ch);
			textChanged = true;
		}
	}

	if (textChanged)
	{
		// 판단 4. 생성 확인이 전송할 UTF-8 닉네임의 최대 길이는 32바이트다. 초과하면 끝 문자부터 제거해 유효한 경계를 유지한다.
		for (;;)
		{
			if (m_NicknameDraftW.empty())
			{
				m_NicknameDraft.fill('\0');
				break;
			}

			array<char_t, LostArk::Shared::MAX_NICKNAME_BYTES + 1u> utf8{};
			const int32_t iBytes = ::WideCharToMultiByte(
				CP_UTF8,
				WC_ERR_INVALID_CHARS,
				m_NicknameDraftW.c_str(),
				-1,
				utf8.data(),
				static_cast<int32_t>(utf8.size()),
				nullptr,
				nullptr);

			if (iBytes > 0)
			{
				m_NicknameDraft = utf8;
				break;
			}

			// 인코딩 실패나 길이 초과는 끝 문자를 덜어낸 뒤 다시 검사한다.
			Fn_EraseLastCodePoint();
		}
	}

	if (cancel)
	{
		Cancel_CreateCharacter();
	}
	else if ((confirmFromEnter || confirmFromButton) && Confirm_CreateCharacter())
	{
		Set_CreateCharacterModalVisible(false);
		CUIInputRouter::Get().Stop_TextInput();
	}
}

// 호출 위치 · CLevel_CharacterSelect::Confirm_CreateCharacter
// MODE::RETURNING_TO_LOBBY 값을 m_eMode에 기록한다. 입력 stage와 token를 CLobbyCommandService::Request에 전달한다.
bool_t CLevel_CharacterSelect::Enter_Stage(const LOBBY_STAGE stage)
{
	m_ClassSelectionPresentation.Stop();

	const char_t* stageName = Get_StageName(stage);
	const char_t* transitionSource = Get_StageTransitionSource(stage);

	// 판단 1. m_iSelectedClassIndex를 SUPPORTED_CLASSES의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (MODE::SERVER_ARENA != m_eMode || nullptr == transitionSource ||
		m_iSelectedClassIndex >= SUPPORTED_CLASSES.size() || m_iPendingClassIndex.has_value() ||
		Is_ClassPresentationPreparationPending() || CLevelTransitionService::Is_Pending())
	{
		m_strStatus = "The selected stage is not available here.";
		return false;
	}

	if (!CCharacterSelectionState::Select(SUPPORTED_CLASSES[m_iSelectedClassIndex]))
	{
		m_strStatus = "The selected class could not be preserved for entry.";
		return false;
	}

	LOBBY_COMMAND_TOKEN token = INVALID_LOBBY_COMMAND_TOKEN;

	if (!CLobbyCommandService::Request(stage, token))
	{
		m_strStatus = CLobbyCommandService::Get_Status();
		return false;
	}

	if (!CLevelTransitionService::Request_Load(LEVEL::LOBBY, transitionSource, token))
	{
		CLobbyCommandService::Cancel(token, "Lobby load request was rejected");
		m_strStatus = CLevelTransitionService::Get_Status();
		return false;
	}

	m_eMode = MODE::RETURNING_TO_LOBBY;
	m_strStatus = string("Lobby will request ") + stageName + " from Server.";

	return true;
}

// 호출 위치 · CLevel_CharacterSelect::Update_ClassList
void CLevel_CharacterSelect::Set_BrowseStage(const CLASS_BROWSE_STAGE eStage, const char* pReason)
{
	static constexpr const char* NAMES[] = {"CATEGORY", "PREVIEW", "TRIAL"};

	Write_BrowseLog(
		string("stage ") + NAMES[static_cast<int>(m_eBrowseStage)] + " -> " + NAMES[static_cast<int>(eStage)] +
		" reason=" + pReason);

	// 판단 1. 소개 무대를 떠날 때 카메라를 반환해 다음 직업 무비나 시험 추적 카메라가 소유권을 얻을 수 있게 한다.
	if (CLASS_BROWSE_STAGE::PREVIEW != eStage)
	{
		End_ClassShowcaseCamera();
	}

	m_eBrowseStage = eStage;
}

// iOpen 값이 m_iLoggedPresentationOpen와 같은 경우 이 단계에서 반환한다.
void CLevel_CharacterSelect::Log_PresentationGate()
{
	static constexpr const char* NAMES[] = {"CATEGORY", "PREVIEW", "TRIAL"};
	static constexpr const char* MODES[] = {"CONNECTING", "SERVER_ARENA", "RETURNING_TO_LOBBY"};
	const int32_t iOpen = Is_ProductPresentationOpen() ? 1 : 0;

	if (iOpen == m_iLoggedPresentationOpen)
	{
		return;
	}

	m_iLoggedPresentationOpen = iOpen;
	Write_BrowseLog(
		string("presentationOpen=") + std::to_string(iOpen) + " stage=" + NAMES[static_cast<int>(m_eBrowseStage)] +
		" mode=" + MODES[static_cast<int>(m_eMode)] + " customizing=" + std::to_string(Is_CustomizingOpen() ? 1 : 0) +
		" cinematic=" + std::to_string(Is_ClassCinematicActive() ? 1 : 0));
}

void CLevel_CharacterSelect::Update_ClassShowcaseCamera()
{
	if (!Is_ClassShowcaseOpen() || nullptr == m_pCamera || nullptr == m_pActiveCharacter ||
		nullptr == m_pActiveCharacter->Get_Transform())
	{
		End_ClassShowcaseCamera();
		return;
	}

	if (!m_bShowcaseCameraActive)
	{
		// 판단 1. m_bShowcaseCameraActive 갱신은 Begin_PresentationOverride 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을
		// 모두 끝낸 것으로 처리할 수 없다.
		if (!m_pCamera->Begin_PresentationOverride(SHOWCASE_CAMERA_OWNER_ID))
		{
			return;
		}

		m_bShowcaseCameraActive = true;
	}

	string showcaseStatus;
	const bool_t showcaseReady = m_pClassShowcase->Show(m_MapAssetManager, m_pActiveCharacter, showcaseStatus);

	if (!showcaseReady)
	{
		m_pClassShowcase->Hide();

		if (!showcaseStatus.empty() && showcaseStatus != m_strClassShowcaseFailure)
		{
			m_strClassShowcaseFailure = showcaseStatus;
			m_strStatus = showcaseStatus;
			OutputDebugStringA(("[Level_CharacterSelect][Showcase] " + showcaseStatus + "\n").c_str());
		}
	}
	else
	{
		m_strClassShowcaseFailure.clear();
	}

	// 멀리 떨어진 소개 무대에는 표시용 모델과 카메라만 배치한다. 서버 캐릭터의 월드 위치는 아레나가 소유한다.
	const auto character = showcaseReady ? m_pClassShowcase->Get_Character() : m_pActiveCharacter;
	const auto pTransform = character->Get_Transform();
	const vector_t vPosition = pTransform->Get_State(Engine::STATE::POSITION);
	vector_t vLook = XMVectorSetY(pTransform->Get_State(Engine::STATE::LOOK), 0.f);

	if (XMVector3Equal(vLook, XMVectorZero()))
	{
		vLook = XMVectorSet(0.f, 0.f, 1.f, 0.f);
	}

	vLook = XMVector3Normalize(vLook);

	const f32_t fCameraDistance = character->Get_CharacterClass() == LostArk::Shared::CHARACTER_CLASS_ID::WARLORD
									  ? SHOWCASE_WARLORD_CAMERA_METRES
									  : SHOWCASE_CAMERA_METRES;
	const f32_t fFramingRatio = fCameraDistance / SHOWCASE_CAMERA_METRES;
	float3_t vEye{}, vAt{};

	XMStoreFloat3(
		&vEye,
		vPosition + vLook * fCameraDistance + XMVectorSet(0.f, SHOWCASE_EYE_HEIGHT * fFramingRatio, 0.f, 0.f));
	XMStoreFloat3(&vAt, vPosition + XMVectorSet(0.f, SHOWCASE_LOOK_HEIGHT * fFramingRatio, 0.f, 0.f));
	m_pCamera->Apply_PresentationPose(SHOWCASE_CAMERA_OWNER_ID, vEye, vAt, SHOWCASE_FOV_DEGREES);
}

// m_bShowcaseCameraActive 조건이 꺼진 경우 이 단계에서 반환한다. false 값을 m_bShowcaseCameraActive에 기록한다. m_pCamera->End_PresentationOverride에 SHOWCASE_CAMERA_OWNER_ID를 인자로 전달한다.
void CLevel_CharacterSelect::End_ClassShowcaseCamera()
{
	m_pClassShowcase->Leave();

	if (!m_bShowcaseCameraActive)
	{
		return;
	}

	m_bShowcaseCameraActive = false;

	// 판단 1. m_pCamera의 참조를 얻은 경우에만 멤버 End_PresentationOverride에 접근한다.
	if (nullptr != m_pCamera)
	{
		m_pCamera->End_PresentationOverride(SHOWCASE_CAMERA_OWNER_ID);
	}
}

// 캐릭터 쇼케이스가 보일 때 실제 캐릭터의 월드 위치에 시선 높이를 더해 outFocus에 기록한다.
bool_t CLevel_CharacterSelect::Try_GetClassShowcaseFocus(float3_t& outFocus) const
{
	if (!Is_ClassShowcaseOpen() || !m_pClassShowcase->Is_Visible())
	{
		return false;
	}

	const auto character = m_pClassShowcase->Get_Character();

	// 판단 1. character의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!character || !character->Get_Transform())
	{
		return false;
	}

	XMStoreFloat3(
		&outFocus,
		character->Get_Transform()->Get_State(Engine::STATE::POSITION) +
			XMVectorSet(0.f, SHOWCASE_LOOK_HEIGHT, 0.f, 0.f));

	return true;
}
NS_END

// m_pWorldEntityCommandSink가 null인 경우 false를 반환한다. m_pWorldEntityCommandSink->Request_EnterKoukuSaydonArena에 requestSequence를 넘겨 요청을 제출한다.
#ifdef _DEBUG
bool_t CLevel_CharacterSelect::Debug_Request_KoukuSaydonArena()
{
	if (MODE::SERVER_ARENA != m_eMode || m_iSelectedClassIndex >= SUPPORTED_CLASSES.size() ||
		m_iPendingClassIndex.has_value() || Is_ClassPresentationPreparationPending() || m_isCreateCharacterModalOpen ||
		CLevelTransitionService::Is_Pending())
	{
		m_strStatus = "KoukuSaydon transfer requires an idle, Server-approved Character Select arena.";
		return false;
	}

	// 판단 1. m_pWorldEntityCommandSink의 멤버 Request_EnterKoukuSaydonArena에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pWorldEntityCommandSink)
	{
		m_strStatus = "KoukuSaydon world-transfer command owner is unavailable.";
		return false;
	}

	const uint32_t requestSequence = m_iNextKoukuArenaRequestSequence++;

	if (0u == m_iNextKoukuArenaRequestSequence)
	{
		m_iNextKoukuArenaRequestSequence = 1u;
	}

	if (!m_pWorldEntityCommandSink->Request_EnterKoukuSaydonArena(requestSequence))
	{
		m_strStatus = "KoukuSaydon Server arena request could not be sent.";
		return false;
	}

	m_strStatus = "KoukuSaydon Server arena transfer requested.";

	return true;
}
#endif

NS_BEGIN(Client)
bool_t CLevel_CharacterSelect::Load_ClassCinematicBackgrounds(
	const string& primaryAreaId, const string& fallbackAreaId, const MAP_LOAD_SCOPE& loadScope)
{
	vector<string> areaIds;
	string status;

	if (!CClassSelectionPresentation::Load_BackgroundAreas(primaryAreaId, fallbackAreaId, areaIds, status))
	{
		m_strClassCinemaPreparationFailure = status;
		return false;
	}

	// 기본 맵과 모든 Movie 배경을 합쳐 기존 한 Area의 HLOD 예산만 사용한다.
	// 교체 stage가 기존 배경과 잠시 공존해도 이미 소유한 geometry부터 차감한다.
	uint64_t remainingChunkBytes = CMapStaticChunkObject::DefaultGpuByteBudget;
	const auto consumeChunkBytes = [&](const CMapAssetManager& runtime)
	{
		remainingChunkBytes -= (std::min)(remainingChunkBytes, runtime.Get_ChunkBuildStats().gpuBytes);
	};

	consumeChunkBytes(m_MapAssetManager);

	for (const auto& background : m_ClassCinemaBackgrounds)
	{
		if (background.runtime)
		{
			consumeChunkBytes(*background.runtime);
		}
	}

	vector<CLASS_CINEMA_BACKGROUND> staged;

	// 판단 1. staged에 넣을 값은 areaIds의 각 항목에서 가져온다.
	for (const auto& areaId : areaIds)
	{
		// 기본 Area의 가시성은 무비 배경 숨김 대상에서 제외한다.
		if (areaId == primaryAreaId)
		{
			continue;
		}

		CLASS_CINEMA_BACKGROUND background;
		background.areaId = areaId;
		background.runtime = std::make_unique<CMapAssetManager>();

		if (!background.runtime->Load_Area(ETOUI(LEVEL::CHARACTER_SELECT), areaId, loadScope, remainingChunkBytes))
		{
			background.failure = "Class selection background " + areaId + ": " + background.runtime->Get_Status();
			OutputDebugStringA(("[Level_CharacterSelect][ClassCinema] " + background.failure + "\n").c_str());
		}
		else if (!background.runtime->Load_SelfMotions())
		{
			OutputDebugStringA(
				("[Level_CharacterSelect][ClassCinema] Optional map self-motions could not be read: " + areaId + "\n")
					.c_str());
		}

		consumeChunkBytes(*background.runtime);

		for (auto& placement : background.runtime->Get_MutablePlacements())
		{
			(void)CMapAssetManager::Set_RuntimeSuppressed(placement, true);
		}

		staged.push_back(std::move(background));
	}

	m_ClassCinemaBackgrounds.swap(staged);
	m_strAppliedClassCinemaAreaId.clear();
	m_strClassCinemaFallbackAreaId = fallbackAreaId;
	m_strClassCinemaPreparationFailure.clear();

	return true;
}

bool_t CLevel_CharacterSelect::Can_PlayClassCinematic() const
{
	// 판단 1. 서버 아레나 모드이며 커스터마이징·캐릭터 생성 등의 조작과 충돌하지 않을 때 직업 연출을 허용한다.
	if (MODE::SERVER_ARENA != m_eMode || Is_CustomizingOpen() || m_isCreateCharacterModalOpen ||
		CLevelTransitionService::Is_Pending())
	{
		return false;
	}

	return true;
}
NS_END

// 호출 위치 · CLevel_CharacterSelect::Get_ClassCinematicBackgroundArea
// authored가 비어 있는 경우 m_strClassCinemaFallbackAreaId를 반환한다. 그 밖에는 authored를 반환한다.
const string& CLevel_CharacterSelect::Resolve_ClassCinematicBackgroundArea(const string& classId) const
{
	const auto& authored = m_ClassSelectionPresentation.Get_BackgroundAreaId(classId);

	return authored.empty() ? m_strClassCinemaFallbackAreaId : authored;
}

// 직접 호출 · CDevTool_Manager::Open_ClassMovieBackground(ClassMovieAuthoring.cpp)
// m_ClassCinemaBackgrounds에서 areaId 값이 areaId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
#ifdef _DEBUG
CMapAssetManager* CLevel_CharacterSelect::Find_ClassCinematicBackgroundMapAssets(const string& areaId)
{
	// 판단 1. 빈 구역 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 nullptr를 돌려준다.
	if (areaId.empty())
	{
		return nullptr;
	}

	if (m_MapAssetManager.Get_Catalog().Is_Ready() && areaId == m_MapAssetManager.Get_Catalog().Get_AreaId())
	{
		return &m_MapAssetManager;
	}

	const auto background = std::find_if(
		m_ClassCinemaBackgrounds.begin(),
		m_ClassCinemaBackgrounds.end(),
		[&](const auto& value)
		{
			return value.areaId == areaId;
		});

	// 판단 2. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (background == m_ClassCinemaBackgrounds.end() || !background->failure.empty() || !background->runtime ||
		!background->runtime->Get_Catalog().Is_Ready())
	{
		return nullptr;
	}

	return background->runtime.get();
}

// classId를 m_ClassSelectionPresentation.Has_Class에 넘긴다.
string CLevel_CharacterSelect::Get_ClassCinematicBackgroundArea(const string& classId) const
{
	return m_ClassSelectionPresentation.Has_Class(classId) ? Resolve_ClassCinematicBackgroundArea(classId) : string{};
}
#endif

NS_BEGIN(Client)
bool_t CLevel_CharacterSelect::Load_ClassMovieCategories()
{
	try
	{
		const auto path = CProjectDataRoot::Resolve(L"Rendering/Authored/CharacterSelectFloorSwap.json");
		ifstream input(path, std::ios::binary | std::ios::ate);

		// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
		if (!input.is_open() || input.tellg() < 0 || input.tellg() > 65536)
		{
			m_strClassMovieCatalogFailure = "Cannot read class movie categories: " + path.string();
			return false;
		}

		input.seekg(0);
		ostringstream text;
		text << input.rdbuf();

		if (input.bad())
		{
			m_strClassMovieCatalogFailure = "Class movie category read failed; previous options retained.";
			return false;
		}

		DATA_JSON_VALUE root;
		DATA_JSON_PARSE_LIMITS limits;
		limits.iMaximumBytes = 65536u;
		limits.iMaximumDepth = 8u;
		limits.iMaximumValues = 1024u;
		string error;

		if (!CDataJson::Parse(text.str(), root, error, limits))
		{
			m_strClassMovieCatalogFailure = "Class movie category JSON: " + error;
			return false;
		}

		const auto readString = [](const DATA_JSON_VALUE* value, string& out)
		{
			// 판단 2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
			if (!value || !value->Is_String() || value->Get_String().empty() || value->Get_String().size() > 256u ||
				std::any_of(
					value->Get_String().begin(),
					value->Get_String().end(),
					[](const unsigned char c)
					{
						return c < 32u || c == 127u;
					}))
			{
				return false;
			}

			out = value->Get_String();
			return true;
		};
		string schema, area;
		const auto* version = root.Find("formatVersion");
		const auto* options = root.Find("options");

		// 판단 3. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!root.Is_Object() || !readString(root.Find("schema"), schema) ||
			schema != "lostark.character-select-floor-swap" || !version || !version->Is_Number() ||
			version->Was_FloatingPointToken() || version->Get_Number() != 1.0 ||
			!readString(root.Find("areaId"), area) || area != "LV_LOBBY_CLASSSELECT_SL00" ||
			area != m_MapAssetManager.Get_Catalog().Get_AreaId() || !options || !options->Is_Array() ||
			options->Get_Array().empty() || options->Get_Array().size() > 32u)
		{
			m_strClassMovieCatalogFailure = "Class movie categories require the SL00 floor catalog.";
			return false;
		}

		vector<CHARACTER_SELECT_MOVIE_OPTION> staged;
		unordered_set<string> ids, floors;

		// 판단 4. staged에 넣을 값은 options->Get_Array()의 각 항목에서 가져온다.
		for (const auto& value : options->Get_Array())
		{
			CHARACTER_SELECT_MOVIE_OPTION option;

			// 판단 4-1. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!value.Is_Object() || !readString(value.Find("id"), option.id) ||
				!readString(value.Find("label"), option.label) ||
				!readString(value.Find("floorSourcePlacementId"), option.floorSourcePlacementId) ||
				!ids.insert(option.id).second || !floors.insert(option.floorSourcePlacementId).second)
			{
				m_strClassMovieCatalogFailure =
					"Class movie category ID, label, or floor source is invalid or duplicated.";
				return false;
			}

			option.classId = Get_MovieClassForCategory(option.id);

			// 판단 4-2. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
			if (option.classId.empty())
			{
				continue;
			}

			const auto& placements = m_MapAssetManager.Get_Placements();

			// 판단 4-3. placements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (1 != std::count_if(
						 placements.begin(),
						 placements.end(),
						 [&](const auto& entry)
						 {
							 return entry.record.sourcePlacementId == option.floorSourcePlacementId;
						 }))
			{
				m_strClassMovieCatalogFailure =
					"Class movie floor is missing or ambiguous: " + option.floorSourcePlacementId;
				return false;
			}

			staged.push_back(std::move(option));
		}

		// F1과 액션 작업대는 검증된 같은 무비 목록에서 선택한다.
		const array<pair<const char*, const char*>, 5> movies = {
			{{"ARTIST", "\353\217\204\355\231\224\352\260\200"},
			 {"WARLORD", "\354\233\214\353\241\234\353\223\234"},
			 {"DIMENSIONMASTER", "\354\260\250\354\233\220\354\210\240\354\202\254"},
			 {"LANCE_MASTER", "\354\260\275\354\210\240\354\202\254"},
			 {"GUARDIANKNIGHT", "\352\260\200\353\224\224\354\226\270\353\202\230\354\235\264\355\212\270"}}};
		vector<CHARACTER_SELECT_MOVIE_OPTION> ordered;

		for (const auto& [classId, label] : movies)
		{
			const auto found = std::find_if(
				staged.begin(),
				staged.end(),
				[&](const auto& option)
				{
					return option.classId == classId;
				});

			// 판단 5. staged의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 m_strClassMovieCatalogFailure에 string("Missing movie
			// category: ") + classId 값을 저장한다.
			if (found == staged.end())
			{
				m_strClassMovieCatalogFailure = string("Missing movie category: ") + classId;
				return false;
			}

			found->label = label;
			ordered.push_back(std::move(*found));
		}

		m_ClassMovieOptions.swap(ordered);
		m_iSelectedClassMovieCategory = 0;
		m_strClassMovieCatalogFailure.clear();
		m_strClassMovieRequestFailure.clear();
		return true;
	}
	catch (const exception& error)
	{
		m_strClassMovieCatalogFailure = string("Class movie category load failed: ") + error.what();
		return false;
	}
}

// areaId가 비어 있는 경우 false를 반환한다. 입력 classId를 Resolve_ClassCinematicBackgroundArea에 전달한다.
bool_t CLevel_CharacterSelect::Check_ClassCinematicBackground(const string& classId, string& outFailure) const
{
	outFailure.clear();

	const auto areaId = Resolve_ClassCinematicBackgroundArea(classId);

	// 판단 1. 빈 구역 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (areaId.empty())
	{
		outFailure = "Class selection presentation background Area is not configured.";
		return false;
	}

	if (areaId == m_MapAssetManager.Get_Catalog().Get_AreaId())
	{
		return true;
	}

	const auto background = std::find_if(
		m_ClassCinemaBackgrounds.begin(),
		m_ClassCinemaBackgrounds.end(),
		[&](const auto& value)
		{
			return value.areaId == areaId;
		});

	if (background == m_ClassCinemaBackgrounds.end() || !background->runtime)
	{
		outFailure = "Class selection background was not prepared: " + areaId;
	}
	else if (!background->failure.empty())
	{
		outFailure = background->failure;
	}
	else
	{
		return true;
	}

	return false;
}

void CLevel_CharacterSelect::Update_ClassCinematicBackgroundVisibility()
{
	string_view activeArea;

	if (m_ClassSelectionPresentation.Is_Active() && m_ClassSelectionPresentation.Is_InspectionBackgroundVisible())
	{
		activeArea = Resolve_ClassCinematicBackgroundArea(m_ClassSelectionPresentation.Get_ActiveClass());
	}

	if (activeArea == m_strAppliedClassCinemaAreaId)
	{
		return;
	}

	// 판단 1. 무비 종료도 빈 영역으로의 전환이다. 이전 배경을 숨기고 새 배경만 보이게 한다.
	for (auto& background : m_ClassCinemaBackgrounds)
	{
		const bool_t visible = background.areaId == activeArea;

		// 판단 1-1. 이번 순회가 찾는 구역 ID는 m_strAppliedClassCinemaAreaId다. background.areaId가 다른 항목에는 같은 처리를 적용하지
		// 않는다.
		if (!background.runtime || !background.failure.empty() ||
			(!visible && background.areaId != m_strAppliedClassCinemaAreaId))
		{
			continue;
		}

		for (auto& placement : background.runtime->Get_MutablePlacements())
		{
			(void)CMapAssetManager::Set_RuntimeSuppressed(placement, !visible);
		}
	}

	m_strAppliedClassCinemaAreaId.assign(activeArea);
}
NS_END

// 호출 위치 · CLevel_CharacterSelect::Validate_ClassCinematicPlay
// m_iSelectedClassMovieCategory 값이 m_ClassMovieOptions.size() 미만인 경우 m_ClassMovieOptions[m_iSelectedClassMovieCategory].id를 반환한다. 그 밖에는 empty를 반환한다.
const string& CLevel_CharacterSelect::Get_ClassMovieCategoryId() const
{
	static const string empty;

	return m_iSelectedClassMovieCategory < m_ClassMovieOptions.size()
			   ? m_ClassMovieOptions[m_iSelectedClassMovieCategory].id
			   : empty;
}

// 호출 위치 · CLevel_CharacterSelect::Validate_ClassCinematicPlay
// m_iSelectedClassMovieCategory 값이 m_ClassMovieOptions.size() 미만인 경우 m_ClassMovieOptions[m_iSelectedClassMovieCategory].classId를 반환한다. 그 밖에는 empty를 반환한다.
const string& CLevel_CharacterSelect::Get_ClassMovieId() const
{
	static const string empty;

	return m_iSelectedClassMovieCategory < m_ClassMovieOptions.size()
			   ? m_ClassMovieOptions[m_iSelectedClassMovieCategory].classId
			   : empty;
}

// 호출 위치 · CLevel_CharacterSelect::Validate_ClassCinematicPlay
// m_iSelectedClassMovieCategory 값이 m_ClassMovieOptions.size() 미만인 경우 m_ClassMovieOptions[m_iSelectedClassMovieCategory].label를 반환한다. 그 밖에는 unavailable를 반환한다.
const string& CLevel_CharacterSelect::Get_ClassMovieLabel() const
{
	static const string unavailable = "No class movie category";

	return m_iSelectedClassMovieCategory < m_ClassMovieOptions.size()
			   ? m_ClassMovieOptions[m_iSelectedClassMovieCategory].label
			   : unavailable;
}

NS_BEGIN(Client)
// 선택 ID와 준비 상태를 순서대로 검사.
bool_t CLevel_CharacterSelect::Validate_ClassCinematicPlay(const string& classId)
{
	// 판단 1. 실패는 하위 원인을 보존하고 실제 Play에 도달하지 않는다.
	m_strClassMovieRequestFailure.clear();
	string backgroundFailure;
	const string selected = Get_ClassMovieLabel() + " [" + Get_ClassMovieCategoryId() + "]";

	if (!m_strClassMovieCatalogFailure.empty())
	{
		return Reject_ClassCinematicRequest(m_strClassMovieCatalogFailure);
	}

	if (classId != Get_ClassMovieId())
	{
		return Reject_ClassCinematicRequest("Movie selection changed; choose Play again for " + selected + ".");
	}

	if (!Can_PlayClassCinematic())
	{
		return Reject_ClassCinematicRequest(
			"Cannot play " + selected +
			": wait for Server admission and close character creation or raid-entry preview.");
	}

	if (classId.empty())
	{
		return Reject_ClassCinematicRequest("No movie is connected to " + selected + ".");
	}

	if (!m_strClassCinemaPreparationFailure.empty())
	{
		return Reject_ClassCinematicRequest(
			"Cannot play " + selected + " (" + classId + "): " + m_strClassCinemaPreparationFailure);
	}

	if (!m_ClassSelectionPresentation.Has_Class(classId))
	{
		return Reject_ClassCinematicRequest(
			"No prepared movie for " + selected + " (" + classId + "). " + m_ClassSelectionPresentation.Get_Status());
	}

	if (!Check_ClassCinematicBackground(classId, backgroundFailure))
	{
		return Reject_ClassCinematicRequest("Cannot play " + selected + " (" + classId + "): " + backgroundFailure);
	}

	return true;
}

// 제품 버튼과 F1/Workbench가 같은 실패 상태를 소비하도록 요청 경계에서 한 번 기록.
// reason은 기존 상태 문자열을 넘겨도 안전한 사본이며, 재생 객체와 카메라는 변경하지 않는다.
bool_t CLevel_CharacterSelect::Reject_ClassCinematicRequest(string reason)
{
	m_strClassMovieRequestFailure = std::move(reason);
	m_strStatus = m_strClassMovieRequestFailure;
	Write_BrowseLog("movie-request-failed: " + m_strClassMovieRequestFailure);
	OutputDebugStringA(("[Level_CharacterSelect][ClassCinema] " + m_strClassMovieRequestFailure + "\n").c_str());

	return false;
}

// 호출 위치 · CLevel_CharacterSelect::Update
void CLevel_CharacterSelect::Update_Customizing(const f32_t fTimeDelta)
{
	// 판단 1. m_pCustomizingView의 멤버 Is_Open에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCustomizingView)
	{
		return;
	}

	if (m_hasCreateCharacterButtonClick)
	{
		m_hasCreateCharacterButtonClick = false;

		if (!m_pCustomizingView->Is_Open() && !m_isCreateCharacterModalOpen && MODE::SERVER_ARENA == m_eMode)
		{
			// 생성 화면을 연 클릭은 그 프레임에 처음 나타난 내부 위젯에 다시 사용하지 않는다.
			Open_Customizing();
			return;
		}
	}

	if (!m_pCustomizingView->Is_Open())
	{
		return;
	}

	// 판단 2. 연결 종료·월드 이동·실패로 아레나를 떠나면 기존 생성 화면의 스프라이트도 숨긴다.
	if (MODE::SERVER_ARENA != m_eMode)
	{
		Close_Customizing();
		return;
	}

	// 판단 3. 닉네임 단계가 포인터를 소유한다. 뒤쪽 외형 화면은 마지막 모습을 유지한다.
	if (m_isCreateCharacterModalOpen)
	{
		return;
	}

	if (m_pActiveCharacter && Ensure_EquipmentPresentation())
	{
		const auto* spec = m_pActiveCharacter->Get_Spec();

		if (spec && spec->pAssetName)
		{
			m_pCustomizingView->Configure_HairDefault(
				spec->pAssetName,
				m_HairstyleDocument.Get_DefaultIndex(spec->pAssetName));
		}
	}

	m_pCustomizingView->Update(fTimeDelta, m_pActiveCharacter);

	// 서버 스냅샷이 캐릭터 yaw를 갱신하므로 드래그로 정한 표시용 회전 오프셋을 매 프레임 다시 적용한다.
	// 판단 4. m_pActiveCharacter의 참조를 얻은 경우에만 멤버 Set_CreationPreviewYawOffset에 접근한다.
	if (nullptr != m_pActiveCharacter)
	{
		m_pActiveCharacter->Set_CreationPreviewYawOffset(m_pCustomizingView->Get_SubjectYawOffsetDegrees());
	}

	if (m_pCustomizingView->Try_Consume_CostumeChange())
	{
		Apply_CustomizingCostume();
	}

	if (m_pCustomizingView->Try_Consume_HairChange())
	{
		Apply_CustomizingHair();
	}

	if (m_pCustomizingView->Try_Consume_Back())
	{
		Close_Customizing();
		return;
	}

	if (m_pCustomizingView->Try_Consume_Decide())
	{
		Open_CreateCharacterModal();
		return;
	}

	Apply_CustomizingCameraPose();

	// 직업 교체·재스폰은 기본 장비를 가진 새 인스턴스를 만들 수 있어 외형 화면의 투구 가림을 다시 적용한다.
	if (nullptr != m_pActiveCharacter)
	{
		m_pActiveCharacter->Set_CreationPreviewActive(true);
	}
}

void CLevel_CharacterSelect::Apply_CustomizingCameraPose()
{
	if (nullptr == m_pCamera || nullptr == m_pCustomizingView || nullptr == m_pActiveCharacter ||
		nullptr == m_pActiveCharacter->Get_Transform())
	{
		return;
	}

	float3_t vCharacter{};

	XMStoreFloat3(&vCharacter, m_pActiveCharacter->Get_Transform()->Get_State(Engine::STATE::POSITION));

	if (!std::isfinite(vCharacter.x) || !std::isfinite(vCharacter.y) || !std::isfinite(vCharacter.z))
	{
		return;
	}

	const float3_t vEyeOffset = m_pCustomizingView->Get_CameraPositionOffset();
	const float3_t vLookOffset = m_pCustomizingView->Get_CameraLookOffset();

	m_pCamera->Apply_PresentationPose(
		CUSTOMIZING_CAMERA_OWNER_ID,
		float3_t(vCharacter.x + vEyeOffset.x, vCharacter.y + vEyeOffset.y, vCharacter.z + vEyeOffset.z),
		float3_t(vCharacter.x + vLookOffset.x, vCharacter.y + vLookOffset.y, vCharacter.z + vLookOffset.z),
		m_pCustomizingView->Get_FieldOfViewDegrees());
}

void CLevel_CharacterSelect::Open_Customizing()
{
	m_ClassSelectionPresentation.Stop();

	// 판단 1. m_pCustomizingView의 멤버 Open에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCustomizingView)
	{
		return;
	}

	m_pCustomizingView->Open();
	End_ClassShowcaseCamera();

	// 외형 편집의 눈 위치·주시점·시야각은 지정된 값이므로 추적 카메라의 보간 대신 표현 override에 적용한다.
	// 판단 2. m_pCamera의 참조를 얻은 경우에만 멤버 Begin_PresentationOverride에 접근한다.
	if (nullptr != m_pCamera)
	{
		m_pCamera->Begin_PresentationOverride(CUSTOMIZING_CAMERA_OWNER_ID);
	}

	m_strStatus = "Customizing: drag to rotate, wheel to zoom, then press the decide button.";
}

void CLevel_CharacterSelect::Close_Customizing()
{
	// 판단 1. m_pCustomizingView의 멤버 Close에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pCustomizingView)
	{
		return;
	}

	m_pCustomizingView->Close();

	// 판단 2. 외형 화면을 닫을 때 빌려온 카메라 자세와 숨겼던 장비를 복구한다.
	if (nullptr != m_pCamera)
	{
		m_pCamera->End_PresentationOverride(CUSTOMIZING_CAMERA_OWNER_ID);
	}

	// 판단 3. m_pActiveCharacter의 참조를 얻은 경우에만 멤버 Set_CreationPreviewActive에 접근한다.
	if (nullptr != m_pActiveCharacter)
	{
		m_pActiveCharacter->Set_CreationPreviewActive(false);
		// 모델을 돌린 각도는 외형 화면의 상태이므로 화면 종료 때 해제한다.
		m_pActiveCharacter->Set_CreationPreviewYawOffset(0.f);
	}

	m_strStatus = "Server Arena active. Select a class thumbnail, then test its skill keys.";
}

void CLevel_CharacterSelect::Apply_CustomizingCostume()
{
	// 다섯 시착 의상은 장비 외형 세트다. 문서의 세트 ID를 기존 장비 미리보기로 보내 카탈로그의 파츠를 적용한다.
	if (nullptr == m_pActiveCharacter || nullptr == m_pCustomizingView)
	{
		return;
	}

	const CHARACTER_SPEC* const pSpec = m_pActiveCharacter->Get_Spec();

	if (nullptr == pSpec || nullptr == pSpec->pAssetName)
	{
		return;
	}

	if (!Ensure_EquipmentPresentation())
	{
		return;
	}

	const vector<string>* const pSetIds = m_CostumeDocument.Find(pSpec->pAssetName);

	// 판단 1. pSetIds의 멤버 size에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pSetIds)
	{
		return;
	}

	const int32_t iSelected = m_pCustomizingView->Get_SelectedCostume();

	// 판단 2. 시착 선택을 해제하면 현재 직업 목록에서 입힌 세트만 벗기고 머리와 나머지 착장은 유지한다.
	if (iSelected < 0)
	{
		Remove_CustomizingCostume(*pSetIds);
		return;
	}

	if (static_cast<size_t>(iSelected) >= pSetIds->size())
	{
		return;
	}

	Wear_CustomizingSet((*pSetIds)[iSelected], "Costume");
}

void CLevel_CharacterSelect::Apply_CustomizingHair()
{
	// 판단 1. 헤어 목록에는 원본의 전체 스타일이 있다. 해당 직업에 설치된 머리 모델만 시착하고 나머지는 사유를 안내한다.
	if (nullptr == m_pActiveCharacter || nullptr == m_pCustomizingView)
	{
		return;
	}

	if (!Ensure_EquipmentPresentation())
	{
		return;
	}

	const CHARACTER_SPEC* const pSpec = m_pActiveCharacter->Get_Spec();

	if (nullptr == pSpec || nullptr == pSpec->pAssetName)
	{
		return;
	}

	// 문서 순서는 원본 헤어 표를 따르므로 각 칸의 인덱스를 같은 위치의 헤어 아이콘에 대응시킨다.
	const vector<string>* const pSetIds = m_HairstyleDocument.Find(pSpec->pAssetName);

	m_pCustomizingView->Configure_HairDefault(
		pSpec->pAssetName,
		m_HairstyleDocument.Get_DefaultIndex(pSpec->pAssetName));

	const int32_t iSelected = m_pCustomizingView->Get_SelectedHair();

	if (-1 == iSelected && pSpec->isBodyHairFallback && -1 == m_HairstyleDocument.Get_DefaultIndex(pSpec->pAssetName))
	{
		// 기본 헤어는 몸체가 제공한다. 명시한 HEAD 세트만 빼고 의상은 같은 장비 거래에서 보존한다.
		auto selected = m_CustomizingOutfit;
		selected[ETOI(EQUIPMENT_SLOT_ID::HEAD)].clear();
		string error;

		if (!m_pEquipmentPresentation->Apply_Preview(*m_pActiveCharacter, m_EquipmentCatalog, selected, error))
		{
			m_strStatus = "Default hair: " + error;
			return;
		}

		m_CustomizingOutfit = std::move(selected);
		m_pCustomizingView->Reapply_HairControls(m_pActiveCharacter);
		m_strStatus = "Default body hair applied";
		return;
	}

	if (nullptr == pSetIds || iSelected < 0 || static_cast<size_t>(iSelected) >= pSetIds->size())
	{
		m_strStatus = "Hair: style " + std::to_string(iSelected) + " is not in the document.";
		return;
	}

	Wear_CustomizingSet((*pSetIds)[iSelected], "Hair");
}

// 호출 위치 · CLevel_CharacterSelect::Apply_CustomizingCostume
void CLevel_CharacterSelect::Wear_CustomizingSet(const string& strSetId, const char_t* const pWhat)
{
	// 세트는 대표 슬롯 한 곳에만 기록한다. 차지하는 다른 슬롯은 Apply_Preview가 확장한다.
	const EQUIPMENT_VISUAL_SET* const pSet = m_EquipmentCatalog.Find_Set(strSetId);

	if (nullptr == pSet || pSet->primarySlot >= EQUIPMENT_SLOT_ID::END)
	{
		m_strStatus = string(pWhat) + " set not in catalog: " + strSetId;
		OutputDebugStringA(("[Level_CharacterSelect][Customizing] " + m_strStatus + "\n").c_str());
		return;
	}

	// 새 세트가 점유하는 슬롯과 겹치는 장비만 제거해 의상과 헤어를 함께 적용한다.
	array<string, ETOI(EQUIPMENT_SLOT_ID::END)> selected = m_CustomizingOutfit;
	selected[ETOI(pSet->primarySlot)].clear();

	for (const EQUIPMENT_SLOT_ID occupied : pSet->occupiedSlots)
	{
		for (string& worn : selected)
		{
			if (worn.empty())
			{
				continue;
			}

			const EQUIPMENT_VISUAL_SET* const pWorn = m_EquipmentCatalog.Find_Set(worn);

			if (nullptr == pWorn || pWorn->occupiedSlots.end() !=
										std::find(pWorn->occupiedSlots.begin(), pWorn->occupiedSlots.end(), occupied))
			{
				worn.clear();
			}
		}
	}

	selected[ETOI(pSet->primarySlot)] = strSetId;

	string error;

	// 판단 1. m_CustomizingOutfit 갱신은 Apply_Preview 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수
	// 없다.
	if (!m_pEquipmentPresentation->Apply_Preview(*m_pActiveCharacter, m_EquipmentCatalog, selected, error))
	{
		// 실패 사유는 화면과 디버거에 남긴다. 보관 중인 착장은 실제 그려지는 마지막 성공 상태와 일치해야 한다.
		m_strStatus = string(pWhat) + ": " + error;
		OutputDebugStringA(("[Level_CharacterSelect][Customizing] " + error + "\n").c_str());
		return;
	}

	m_CustomizingOutfit = std::move(selected);

	if (m_pCustomizingView)
	{
		m_pCustomizingView->Reapply_HairControls(m_pActiveCharacter);
	}

	m_strStatus = string(pWhat) + " applied: " + strSetId;
}

// Ensure_EquipmentPresentation 검사를 통과하지 못한 경우 이 단계에서 반환한다. selected의 내용을 m_CustomizingOutfit로 이동해 보관한다. worn를 비워 등록된 항목을 정리한다.
void CLevel_CharacterSelect::Remove_CustomizingCostume(const vector<string>& SetIds)
{
	if (!Ensure_EquipmentPresentation())
	{
		return;
	}

	array<string, ETOI(EQUIPMENT_SLOT_ID::END)> selected = m_CustomizingOutfit;
	bool_t isRemoved = false;

	for (string& worn : selected)
	{
		// 판단 1. SetIds의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (worn.empty() || SetIds.end() == std::find(SetIds.begin(), SetIds.end(), worn))
		{
			continue;
		}

		worn.clear();
		isRemoved = true;
	}

	if (!isRemoved)
	{
		return;
	}

	string error;

	if (!m_pEquipmentPresentation->Apply_Preview(*m_pActiveCharacter, m_EquipmentCatalog, selected, error))
	{
		m_strStatus = "Costume removal: " + error;
		OutputDebugStringA(("[Level_CharacterSelect][Customizing] " + error + "\n").c_str());
		return;
	}

	m_CustomizingOutfit = std::move(selected);

	if (m_pCustomizingView)
	{
		m_pCustomizingView->Reapply_HairControls(m_pActiveCharacter);
	}

	m_strStatus = "Costume removed";
}

bool_t CLevel_CharacterSelect::Ensure_EquipmentPresentation()
{
	if (nullptr == m_pEquipmentPresentation)
	{
		m_pEquipmentPresentation = std::make_unique<CEquipmentPresentationService>(m_pDevice, m_pContext);
	}

	if (m_isEquipmentPresentationLoaded)
	{
		return true;
	}

	string error;

	if (!m_EquipmentCatalog.Load(error) || !m_CostumeDocument.Load() || !m_HairstyleDocument.Load())
	{
		// 판단 1. 외형 문서가 없으면 모델에 현재 적용된 착장을 유지한다.
		m_strStatus = "Equipment data: " + (error.empty() ? m_CostumeDocument.Get_Status() : error);
		OutputDebugStringA(("[Level_CharacterSelect][Costume] " + m_strStatus + "\n").c_str());
		return false;
	}

	m_isEquipmentPresentationLoaded = true;

	return true;
}

void CLevel_CharacterSelect::Render_CustomizingText()
{
	// 판단 1. m_pCustomizingView의 참조를 얻은 경우에만 멤버 Render_Text에 접근한다.
	if (nullptr != m_pCustomizingView)
	{
		m_pCustomizingView->Render_Text();
	}
}

bool_t CLevel_CharacterSelect::Is_CustomizingOpen() const
{
	return nullptr != m_pCustomizingView && m_pCustomizingView->Is_Open();
}

// 호출 위치 · CLevel_CharacterSelect::Select_ClassCinematic
// index 값이 m_ClassMovieOptions.size() 이상인 경우 false를 반환한다. index 값을 m_iSelectedClassMovieCategory에 기록한다.
bool_t CLevel_CharacterSelect::Select_ClassMovieCategory(const size_t index)
{
	// 판단 1. m_iSelectedClassMovieCategory 갱신에 필요한 index의 조건을 먼저 확인한다. index >=
	// m_ClassMovieOptions.size()인 경우에는 false를 반환한다.
	if (index >= m_ClassMovieOptions.size())
	{
		return false;
	}

	if (m_iSelectedClassMovieCategory != index)
	{
		m_strClassMovieRequestFailure.clear();
	}

	m_iSelectedClassMovieCategory = index;

	return true;
}

// 호출 위치 · CLevel_CharacterSelect::Initialize
// found 값이 SUPPORTED_CLASSES.end()와 같은 경우 false를 반환한다. Select_ClassMovieCategory에 i를 인자로 전달한다.
bool_t CLevel_CharacterSelect::Select_ClassCinematic(const CHARACTER_CLASS_ID characterClass)
{
	const auto found = std::find(SUPPORTED_CLASSES.begin(), SUPPORTED_CLASSES.end(), characterClass);

	// 판단 1. SUPPORTED_CLASSES의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == SUPPORTED_CLASSES.end())
	{
		return false;
	}

	const string classId = Get_CinematicClassId(static_cast<size_t>(std::distance(SUPPORTED_CLASSES.begin(), found)));

	for (size_t i = 0; i < m_ClassMovieOptions.size(); ++i)
	{
		if (m_ClassMovieOptions[i].classId == classId)
		{
			return Select_ClassMovieCategory(i);
		}
	}

	return false;
}

// 전체 재생 요청의 실패는 입력 경로와 관계없이 같은 상태와 로그로 전달.
bool_t CLevel_CharacterSelect::Play_ClassCinematic(const string& classId)
{
	// 판단 1. m_ClassSelectionPresentation.Play도 classId를 사용하므로 먼저 Validate_ClassCinematicPlay의 결과를 확인한다.
	// 이 경우에는 false를 반환한다.
	if (!Validate_ClassCinematicPlay(classId))
	{
		return false;
	}

	if (!m_ClassSelectionPresentation.Play(classId))
	{
		return Reject_ClassCinematicRequest(m_ClassSelectionPresentation.Get_Status());
	}

	Update_ClassCinematicBackgroundVisibility();
	// 성공한 재요청은 이전 Movie 거절 메시지도 현재 재생 상태로 교체.
	m_strStatus = m_ClassSelectionPresentation.Get_Status();

	return true;
}

bool_t CLevel_CharacterSelect::Play_ClassCinematicSelection(
	const string& classId,
	const bool loop,
	const EFFECT_DOCUMENT_DESC& full,
	const EFFECT_DOCUMENT_DESC& selected,
	const vector<string>& drawElementIds,
	const double startAgeMs,
	const double endAgeMs,
	const bool repeat,
	string& status)
{
	// 판단 1. Update_ClassCinematicBackgroundVisibility 호출에 필요한 classId의 조건을 먼저 확인한다.
	// !Validate_ClassCinematicPlay(classId)인 경우에는 false를 반환한다.
	if (!Validate_ClassCinematicPlay(classId))
	{
		status = m_strClassMovieRequestFailure;
		return false;
	}

	if (!m_ClassSelectionPresentation
			 .Play_EffectSelection(classId, loop, full, selected, drawElementIds, startAgeMs, endAgeMs, repeat, status))
	{
		return Reject_ClassCinematicRequest(status);
	}

	Update_ClassCinematicBackgroundVisibility();
	// 성공한 재요청은 이전 Movie 거절 메시지도 현재 재생 상태로 교체.
	m_strStatus = m_ClassSelectionPresentation.Get_Status();

	return true;
}

void CLevel_CharacterSelect::Render_ClassSelectMovieControls()
{
	ImGui::PushID("CharacterSelectMovie");
	auto* const level = Get_Active();

	if (!level || CGameInstance::Get().Get_CurrentLevelID() != ETOUI(LEVEL::CHARACTER_SELECT))
	{
		ImGui::TextDisabled("Enter Character Select to preview this movie");
		ImGui::PopID();
		return;
	}

	// 판단 1. ‘Category’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Category", level->Get_ClassMovieLabel().c_str()))
	{
		for (size_t i = 0; i < level->m_ClassMovieOptions.size(); ++i)
		{
			const auto& option = level->m_ClassMovieOptions[i];
			const bool selected = level->m_iSelectedClassMovieCategory == i;

			if (ImGui::Selectable(option.label.c_str(), selected))
			{
				(void)level->Select_ClassMovieCategory(i);
			}

			if (selected)
			{
				ImGui::SetItemDefaultFocus();
			}
		}

		ImGui::EndCombo();
	}

	ImGui::TextDisabled("Movie preview only; your Server character stays unchanged.");

	const string classId = level->Get_ClassMovieId();

	for (size_t i = 0; i < SUPPORTED_CLASSES.size(); ++i)
	{
		if (classId == Get_CinematicClassId(i))
		{
			ImGui::Text("Class: %s", Get_CharacterClassName(SUPPORTED_CLASSES[i]));
		}
	}

	auto& presentation = level->m_ClassSelectionPresentation;
	const bool admitted = presentation.Has_Class(classId);
	const bool canPlay = level->Can_PlayClassCinematic();
	ImGui::BeginDisabled(!canPlay);

	if (ImGui::Button(presentation.Is_Active() && presentation.Get_ActiveClass() == classId ? "Restart Intro" : "Play"))
	{
		(void)level->Play_ClassCinematic(classId);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!presentation.Is_Active());

	if (ImGui::Button("Stop"))
	{
		presentation.Stop();
	}

	ImGui::EndDisabled();

	if (!canPlay)
	{
		ImGui::TextWrapped("Wait for Server admission and close character creation or raid-entry preview before Play.");
	}

	if (!admitted)
	{
		ImGui::TextWrapped(
			"No prepared movie for %s%s.",
			level->Get_ClassMovieLabel().c_str(),
			classId.empty() ? " (no class movie connected)" : "");
	}

	ImGui::TextWrapped("%s", level->Get_ClassCinematicStatus().c_str());

	if (presentation.Is_Active())
	{
		ImGui::Text(
			"%s | %s%s | %.2f / %.2f s",
			presentation.Get_ActiveClass().c_str(),
			presentation.Is_Looping() ? "Loop" : "Intro",
			presentation.Is_Paused() ? " (paused)" : "",
			presentation.Get_ClockMs() / 1000.,
			presentation.Get_DurationMs() / 1000.);
	}

	ImGui::PopID();
}

void CLevel_CharacterSelect::Update_CustomizingStageVisibility()
{
	// 생성·소개 무대가 아레나를 잠시 가려도 맵의 저작·편집 가시성은 보존한다.
	// 소개 무대 전용 바닥 두 개는 쇼케이스가 따로 관리한다.
	const bool_t wantsStageHidden = Is_CustomizingOpen() || Is_ClassShowcaseOpen();

	// 판단 1. m_isCustomizingStageHidden 갱신에 필요한 wantsStageHidden의 조건을 먼저 확인한다. wantsStageHidden ==
	// m_isCustomizingStageHidden인 경우에는 이 호출을 끝낸다.
	if (wantsStageHidden == m_isCustomizingStageHidden)
	{
		return;
	}

	m_isCustomizingStageHidden = wantsStageHidden;

	// 판단 2. m_MapAssetManager.Get_MutablePlacements()에는 개별 적용 대상이 들어 있다. Set_RuntimeSuppressed 호출은 그
	// 목록에서 꺼낸 항목마다 수행한다.
	for (MAP_RUNTIME_PLACED_ENTRY& entry : m_MapAssetManager.Get_MutablePlacements())
	{
		(void)CMapAssetManager::Set_RuntimeSuppressed(entry, wantsStageHidden);
	}
}
NS_END

// 화면의 “Play selected class intro / loop” 항목의 입력 분기에서 Play_ClassCinematic를 호출해 편집 명령을 적용한다.
#ifdef _DEBUG
void CLevel_CharacterSelect::Update_SelectionPanel()
{
	const ImGuiViewport* viewport = ImGui::GetMainViewport();

	// 판단 1. viewport의 참조를 얻은 경우에만 멤버 ID에 접근한다.
	if (nullptr != viewport)
	{
		ImGui::SetNextWindowViewport(viewport->ID);
		ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 224.f, viewport->WorkPos.y + 24.f), ImGuiCond_Always);
	}

	if (!ImGui::Begin(
			"Character Select",
			nullptr,
			ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
	{
		ImGui::End();
		return;
	}

	ImGui::TextUnformatted("Server-authorized Character Select");

	const bool_t isConnecting = MODE::CONNECTING == m_eMode;
	const bool_t isServerArena = MODE::SERVER_ARENA == m_eMode;
	const bool_t isReturning = MODE::RETURNING_TO_LOBBY == m_eMode;
	const bool_t transitionPending = CLevelTransitionService::Is_Pending();

	if (isConnecting)
	{
		ImGui::TextDisabled("Waiting for the approved Server character...");
	}
	else if (isReturning)
	{
		ImGui::TextDisabled("Returning to Lobby...");
	}

	ImGui::Separator();
	ImGui::TextUnformatted("Class selection cinematic");
	ImGui::Text("Selected movie: %s", Get_ClassMovieLabel().c_str());
	ImGui::TextWrapped("%s", Get_ClassCinematicStatus().c_str());
	ImGui::BeginDisabled(!Can_PlayClassCinematic());

	// 판단 2. ‘Play selected class intro / loop’에 선택 입력이 들어온 프레임에만 Play_ClassCinematic을 호출한다.
	if (ImGui::Button("Play selected class intro / loop"))
	{
		(void)Play_ClassCinematic(Get_ClassMovieId());
	}

	ImGui::EndDisabled();

	if (m_ClassSelectionPresentation.Is_Active() && ImGui::Button("Stop class cinematic"))
	{
		m_ClassSelectionPresentation.Stop();
	}

	ImGui::Separator();
	ImGui::TextUnformatted("Playable class");
	ImGui::BeginDisabled(!isServerArena || transitionPending || m_isCreateCharacterModalOpen || Is_CustomizingOpen());

	for (size_t index = 0; index < SUPPORTED_CLASSES.size(); ++index)
	{
		if (ImGui::Selectable(Get_CharacterClassName(SUPPORTED_CLASSES[index]), index == m_iSelectedClassIndex))
		{
			Request_ClassChange(index);
		}
	}

	ImGui::EndDisabled();

	if (Is_ClassPresentationPreparationPending())
	{
		ImGui::TextDisabled("Preparing the Server-approved class presentation...");
	}
	else if (m_iPendingClassIndex.has_value())
	{
		ImGui::TextDisabled("Waiting for Server class-change approval and snapshot...");
	}

	if (isServerArena)
	{
		ImGui::Separator();
		ImGui::TextUnformatted("Server arena spawn");
		ImGui::BeginDisabled(m_pArenaSpawnGate->Is_Busy());

		for (size_t index = 0; index < ARENA_SPAWN_OPTIONS.size(); ++index)
		{
			if (ImGui::RadioButton(ARENA_SPAWN_OPTIONS[index].pLabel, m_iSelectedArenaSpawnIndex == index))
			{
				m_iSelectedArenaSpawnIndex = index;
			}

			if (index + 1u < ARENA_SPAWN_OPTIONS.size())
			{
				ImGui::SameLine();
			}
		}

		ImGui::EndDisabled();
		ImGui::BeginDisabled(
			Is_ClassPresentationPreparationPending() || m_iPendingArenaSpawnIndex.has_value() ||
			m_pArenaSpawnGate->Is_Busy() || m_ArenaSpawnAccepted[m_iSelectedArenaSpawnIndex]);

		if (ImGui::Button("Spawn Selected"))
		{
			Request_SelectedArenaSpawn();
		}

		ImGui::EndDisabled();

		if (m_ArenaSpawnAccepted[m_iSelectedArenaSpawnIndex])
		{
			ImGui::SameLine(), ImGui::TextDisabled("Spawned");
		}
		else if (m_iPendingArenaSpawnIndex == m_iSelectedArenaSpawnIndex)
		{
			ImGui::SameLine(), ImGui::TextDisabled("Requested");
		}
		else if (m_pArenaSpawnGate->Is_Preparing() && m_iArenaSpawnIntentIndex == m_iSelectedArenaSpawnIndex)
		{
			ImGui::SameLine();
			ImGui::TextDisabled("Prewarming %zu unique boss Effects", m_ValtanEffectPreparationTargets.size());
		}
		else if (m_pArenaSpawnGate->Can_Retry())
		{
			ImGui::SameLine(), ImGui::TextDisabled("Retry available");
		}
#ifdef _DEBUG
		ImGui::TextDisabled("Combat geometry: F1 > Diagnostics > Live Combat Geometry");
#endif
	}

	ImGui::Separator();
	ImGui::BeginDisabled(
		isConnecting || isReturning || transitionPending || m_isCreateCharacterModalOpen ||
		m_iPendingClassIndex.has_value() || Is_ClassPresentationPreparationPending());

	if (ImGui::Button("Create Character"))
	{
		Request_CreateCharacterButtonClick();
	}

	ImGui::SameLine();

	if (ImGui::Button("Enter Valtan Map"))
	{
		Enter_Stage(LOBBY_STAGE::VALTAN);
	}

	ImGui::SameLine();

	if (ImGui::Button("Enter KoukuSaydon Arena"))
	{
		(void)Debug_Request_KoukuSaydonArena();
	}

	ImGui::SameLine();

	if (ImGui::Button("Back"))
	{
		Leave_ServerArena();
	}

	ImGui::EndDisabled();

	ImGui::TextDisabled("F1: tools  |  F6: follow/free  |  Character controls require Trial and follow camera");
	ImGui::TextWrapped("%s", m_strStatus.c_str());
	ImGui::End();
}
#endif

NS_BEGIN(Client::CharacterSelectionPresentation)
// fX, fY, fWidth, fHeight 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool_t Is_ValidProductSlotRect(const f32_t fX, const f32_t fY, const f32_t fWidth, const f32_t fHeight)
{
	return std::isfinite(fX) && std::isfinite(fY) && std::isfinite(fWidth) && std::isfinite(fHeight) && fWidth > 0.f &&
		   fHeight > 0.f;
}

// 직접 호출 · CLevel_CharacterSelect::Render_ArenaSpawnLabels
// PRODUCT_BUTTON_SLOTS를 순회해 조건에 맞는 항목의 &Slot를 반환한다. 찾지 못하면 nullptr다.
const CHARACTER_SELECT_PRODUCT_SLOT* Find_ProductButtonSlot(const char_t* pSlotId)
{
	// 판단 1. PRODUCT_BUTTON_SLOTS의 항목이 조건을 만족하면 &Slot을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const CHARACTER_SELECT_PRODUCT_SLOT& Slot : PRODUCT_BUTTON_SLOTS)
	{
		if (0 == std::strcmp(Slot.pSlotId, pSlotId))
		{
			return &Slot;
		}
	}

	return nullptr;
}

// pView가 null인 경우 false를 반환한다. pView에 Get_SlotRect를 전달한다. 이 단계에 사용하는 인자는 Slot.pSlotId, fX, fY이다.
bool_t Has_CompleteProductButtonSlots(CUILayoutRuntime* pView)
{
	// 판단 1. pView의 멤버 Get_SlotRect에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pView)
	{
		return false;
	}

	// 판단 2. PRODUCT_BUTTON_SLOTS의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const CHARACTER_SELECT_PRODUCT_SLOT& Slot : PRODUCT_BUTTON_SLOTS)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (!pView->Get_SlotRect(Slot.pSlotId, fX, fY, fWidth, fHeight) ||
			!Is_ValidProductSlotRect(fX, fY, fWidth, fHeight))
		{
			return false;
		}
	}

	return true;
}

// Slot.fX 값을 인자 outX에 기록한다.
void Resolve_ProductButtonRect(
	CUILayoutRuntime* pView,
	const CHARACTER_SELECT_PRODUCT_SLOT& Slot,
	const bool_t hasCompleteAuthoredSlots,
	f32_t& outX,
	f32_t& outY,
	f32_t& outWidth,
	f32_t& outHeight)
{
	if (hasCompleteAuthoredSlots && nullptr != pView &&
		pView->Get_SlotRect(Slot.pSlotId, outX, outY, outWidth, outHeight) &&
		Is_ValidProductSlotRect(outX, outY, outWidth, outHeight))
	{
		return;
	}

	outX = Slot.fX;
	outY = Slot.fY;
	outWidth = Slot.fWidth;
	outHeight = Slot.fHeight;
}

// 직업 이름과 파일명을 UI/ClassSelect 아래로 조합해 선택 화면에서 사용할 에셋 경로를 만든다.
string Build_ClassSelectAssetPath(const char* pClassName, const char* pFileName)
{
	return string("UI/ClassSelect/") + pClassName + "/" + pFileName;
}
NS_END

NS_BEGIN(Client)
bool_t CLevel_CharacterSelect::Is_ProductPointerHovered() const
{
	if (MODE::SERVER_ARENA != m_eMode || nullptr == m_pClassSelectView)
	{
		return false;
	}

	// 같은 왼쪽 클릭이 시험 조작에 들어갈 수 있으므로 제품 위젯과 같은 UI 라우터의 커서 표본으로 검사한다.
	const auto IsHovered = [](const f32_t fX, const f32_t fY, const f32_t fWidth, const f32_t fHeight)
	{
		return CUIInputRouter::Get().Is_Hovered(fX, fY, fWidth, fHeight, REF_WIDTH, REF_HEIGHT);
	};

	const bool_t hasCompleteAuthoredButtons = Has_CompleteProductButtonSlots(m_pClassSelectView.get());

	// 판단 1. PRODUCT_BUTTON_SLOTS에는 개별 적용 대상이 들어 있다. Resolve_ProductButtonRect 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const CHARACTER_SELECT_PRODUCT_SLOT& Slot : PRODUCT_BUTTON_SLOTS)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		Resolve_ProductButtonRect(m_pClassSelectView.get(), Slot, hasCompleteAuthoredButtons, fX, fY, fWidth, fHeight);

		if (IsHovered(fX, fY, fWidth, fHeight))
		{
			return true;
		}
	}

	// 직업 목록과 펼친 썸네일을 포함하는 패널을 Controller 전에 점유해 목록 선택과 서버 기본 공격이 겹치지 않게 한다.
	return IsHovered(940.f, 48.f, 320.f, 540.f);
}
NS_END

NS_BEGIN(Client::CharacterSelectionPresentation)
// 직접 호출 · CLevel_CharacterSelect::Render_ClassSelectMovieControls
// index < std::size(ids) 조건을 만족하는 경우 ids[index]를 반환한다. 그 밖에는 ""를 반환한다.
const char* Get_CinematicClassId(const size_t index)
{
	constexpr const char* ids[] =
		{"LANCE_MASTER", "GUNSLINGER", "SLAYER", "ARTIST", "DIMENSIONMASTER", "WARLORD", "GUARDIANKNIGHT"};

	return index < std::size(ids) ? ids[index] : "";
}

// CLASS_LIST_ENTRIES를 순회해 조건에 맞는 항목의 Entry.pJsonClassName를 반환한다. 찾지 못하면 {}다.
string Get_SelectedJsonClassName(const size_t iSelectedClassIndex)
{
	// 판단 1. CLASS_LIST_ENTRIES의 항목이 조건을 만족하면 Entry.pJsonClassName을 돌려준다. 끝까지 일치하지 않을 때의 결과는 {}이다.
	for (const CLASS_LIST_ENTRY& Entry : CLASS_LIST_ENTRIES)
	{
		if (Entry.iSupportedClassIndex == iSelectedClassIndex)
		{
			return Entry.pJsonClassName;
		}
	}

	return {};
}
NS_END

NS_BEGIN(Client)
void CLevel_CharacterSelect::Update_ClassList()
{
	// 로컬 캐릭터 스폰과 카메라 연결이 끝난 SERVER_ARENA부터 목록을 표시한다.
	if (nullptr == m_pClassSelectView || MODE::SERVER_ARENA != m_eMode)
	{
		Hide_ClassList();
		return;
	}

	const string strSelectedClass =
		m_iSelectedClassIndex < SUPPORTED_CLASSES.size() ? Get_SelectedJsonClassName(m_iSelectedClassIndex) : string{};

	const bool_t bClassOnShow = !Is_ClassCinematicActive() && CLASS_BROWSE_STAGE::CATEGORY != m_eBrowseStage;

	for (const char* pId : ALWAYS_VISIBLE_CLASS_LIST_CHROME)
	{
		m_pClassSelectView->Set_SlotVisible(
			pId,
			bClassOnShow || 0 == std::strcmp(pId, "PanelBgRight") || 0 == std::strcmp(pId, "PanelBgRightBottom") ||
				0 == std::strcmp(pId, "Frame"));
	}

	// 판단 1. ownerClass가 선택한 직업과 일치하는 오른쪽 패널 슬롯만 보이고 다른 직업 슬롯은 숨긴다.
	for (const CLASS_OWNED_SLOT& Slot : CLASS_OWNED_SLOTS)
	{
		m_pClassSelectView->Set_SlotVisible(Slot.pSlotId, bClassOnShow && strSelectedClass == Slot.pOwnerClass);
	}

	const bool_t hasCompleteProductButtons = Has_CompleteProductButtonSlots(m_pClassSelectView.get());

	for (const CHARACTER_SELECT_PRODUCT_SLOT& Slot : PRODUCT_BUTTON_SLOTS)
	{
		m_pClassSelectView->Set_SlotVisible(
			Slot.pSlotId,
			hasCompleteProductButtons && ((!Is_ClassCinematicActive() && CLASS_BROWSE_STAGE::TRIAL == m_eBrowseStage) ||
										  0 == std::strcmp(Slot.pSlotId, "GoBackIcon")));
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pClassSelectView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pClassSelectView->Get_ResolutionHeight();
	const bool_t bInteractable = MODE::SERVER_ARENA == m_eMode && !m_isCreateCharacterModalOpen &&
								 !Is_CustomizingOpen() && !CLevelTransitionService::Is_Pending();

	// 행마다 높이를 더하고 펼친 행에서는 썸네일 높이까지 더한다. 텍스트도 같은 펼침 상태에서 이 순서로 Y좌표를 구한다.
	// 접힌 행에는 직전 프레임의 썸네일이 남지 않도록 먼저 숨긴 뒤 펼친 행의 스프라이트만 표시한다.
	m_pClassSelectView->Set_SlotVisible("ClassList_Thumb", false);
	m_pClassSelectView->Set_SlotVisible("ClassList_ThumbSymbol", false);
	m_pClassSelectView->Set_SlotVisible("ClassList_ThumbFrame", false);

	const int32_t iExpandedBefore = m_iExpandedCategory;
	f32_t fRowY = ROW_Y_START;

	for (int32_t i = 0; i < static_cast<int32_t>(std::size(CLASS_LIST_ENTRIES)); ++i)
	{
		const CLASS_LIST_ENTRY& Entry = CLASS_LIST_ENTRIES[i];
		const string strRowId = "ClassList_Row" + std::to_string(i);
		const string strSymbolId = "ClassList_Symbol" + std::to_string(i);
		const bool_t bExpanded = i == iExpandedBefore;

		m_pClassSelectView->Set_SlotVisible(strRowId, true);
		m_pClassSelectView->Set_SlotPosition(strRowId, Entry.fX, fRowY);
		m_pClassSelectView->Set_SlotTexture(
			strRowId,
			bExpanded ? "UI/ClassSelect/Common/CategorySelected.png" : "UI/ClassSelect/Common/Category.png");

		const bool_t bHovered =
			bInteractable && Router.Is_Hovered(Entry.fX, fRowY, Entry.fWidth, Entry.fHeight, fRefWidth, fRefHeight);

		// 접힌 행은 hover 시 틴트를 밝게 한다. 펼친 행은 이미 선택 이미지가 표시된다.
		m_pClassSelectView->Set_SlotTint(
			strRowId,
			(!bExpanded && bHovered) ? float4_t(1.15f, 1.15f, 1.05f, 1.f) : float4_t(1.f, 1.f, 1.f, 1.f));

		if (nullptr != Entry.pCategorySymbolFile)
		{
			m_pClassSelectView->Set_SlotVisible(strSymbolId, true);
			m_pClassSelectView->Set_SlotPosition(strSymbolId, Entry.fX + 8.f, fRowY + 6.f);
			m_pClassSelectView->Set_SlotTexture(
				strSymbolId,
				string("UI/ClassSelect/Common/") + Entry.pCategorySymbolFile);
		}
		else
		{
			m_pClassSelectView->Set_SlotVisible(strSymbolId, false);
		}

		if (bHovered)
		{
			Router.Claim_Mouse_This_Frame();

			// 판단 2. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
			if (Router.Is_Clicked(Entry.fX, fRowY, Entry.fWidth, Entry.fHeight, fRefWidth, fRefHeight))
			{
				Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
				m_iExpandedCategory = bExpanded ? -1 : i;
				Set_BrowseStage(CLASS_BROWSE_STAGE::CATEGORY, "category-row-click");

				const bool selectedMovie = Select_ClassCinematic(SUPPORTED_CLASSES[Entry.iSupportedClassIndex]);

				if (bExpanded)
				{
					m_ClassSelectionPresentation.Stop();
				}
				else if (!selectedMovie)
				{
					// 선택 실패 뒤 이전 category의 영화를 재생하지 않고 요청한 class를 기록.
					m_ClassSelectionPresentation.Stop();
					(void)Reject_ClassCinematicRequest(
						m_strClassMovieCatalogFailure.empty()
							? string("No movie category is connected to ") +
								  Get_CharacterClassName(SUPPORTED_CLASSES[Entry.iSupportedClassIndex]) + "."
							: m_strClassMovieCatalogFailure);
				}
				else
				{
					// Has_Class로 미리 거르면 초기화 실패 원인이 사라진다. 공용 검증에서 거절 이유를 전달.
					(void)Play_ClassCinematic(Get_ClassMovieId());
				}
			}
		}

		fRowY += Entry.fHeight + ROW_GAP;

		if (bExpanded)
		{
			const bool_t bConfirmed = Entry.iSupportedClassIndex == m_iSelectedClassIndex;
			const f32_t fThumbY = fRowY + THUMB_MARGIN_TOP;

			m_pClassSelectView->Set_SlotVisible("ClassList_Thumb", true);
			m_pClassSelectView->Set_SlotPosition("ClassList_Thumb", Entry.fX, fThumbY);
			// 작은 일러스트가 없으면 슬롯이 저작 기본 텍스처로 돌아간다.
			m_pClassSelectView->Set_SlotTexture(
				"ClassList_Thumb",
				Build_ClassSelectAssetPath(Entry.pJsonClassName, "IllustrationSmall.png"));

			// 직업 심볼 이미지를 찾을 수 없으면 슬롯에 지정된 기본 이미지가 표시된다.
			m_pClassSelectView->Set_SlotVisible("ClassList_ThumbSymbol", true);
			m_pClassSelectView->Set_SlotPosition("ClassList_ThumbSymbol", Entry.fX + THUMB_W - 22.f, fThumbY - 4.f);
			m_pClassSelectView->Set_SlotTexture(
				"ClassList_ThumbSymbol",
				Build_ClassSelectAssetPath(Entry.pJsonClassName, "IdentitySymbol.png"));

			const bool_t bThumbHovered =
				bInteractable && Router.Is_Hovered(Entry.fX, fThumbY, THUMB_W, THUMB_H, fRefWidth, fRefHeight);

			// 마우스가 올라가거나 선택된 썸네일은 같은 저작 프레임 이미지를 사용한다.
			m_pClassSelectView->Set_SlotVisible("ClassList_ThumbFrame", bConfirmed || bThumbHovered);
			m_pClassSelectView->Set_SlotPosition("ClassList_ThumbFrame", Entry.fX - 2.f, fThumbY - 2.f);

			if (bThumbHovered)
			{
				Router.Claim_Mouse_This_Frame();

				if (Router.Is_Clicked(Entry.fX, fThumbY, THUMB_W, THUMB_H, fRefWidth, fRefHeight))
				{
					Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);

					if (Request_ClassChange(Entry.iSupportedClassIndex) &&
						CLASS_BROWSE_STAGE::CATEGORY == m_eBrowseStage)
					{
						Set_BrowseStage(CLASS_BROWSE_STAGE::PREVIEW, "class-thumbnail-click");
					}
				}
			}

			fRowY = fThumbY + THUMB_H + THUMB_MARGIN_BOTTOM;
		}
	}

	// 패널 배경 높이는 이번 프레임의 마지막 행 끝좌표를 기준으로 정한다.
	const f32_t fBodyHeight = fRowY + PANEL_BOTTOM_MARGIN - PANEL_CAP_BELOW_BODY - PANEL_BODY_Y;

	m_pClassSelectView->Set_SlotRect("PanelBgRight", PANEL_BODY_X, PANEL_BODY_Y, PANEL_WIDTH, fBodyHeight);
	m_pClassSelectView->Set_SlotRect(
		"PanelBgRightBottom",
		PANEL_CAP_X,
		PANEL_BODY_Y + fBodyHeight - PANEL_CAP_OVERLAP,
		PANEL_WIDTH,
		PANEL_CAP_HEIGHT);
}

void CLevel_CharacterSelect::Render_ClassListText()
{
	// 목록과 같은 SERVER_ARENA 조건에서 제품 글꼴로 글자를 그려 배경이 숨을 때 레이블도 함께 사라지게 한다.
	if (nullptr == m_pClassSelectView || MODE::SERVER_ARENA != m_eMode)
	{
		return;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewportSize.x / REF_WIDTH;
	const f32_t fScaleY = vViewportSize.y / REF_HEIGHT;
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);

	// UTF-8로 저장한 레이블을 Draw_Text의 와이드 문자열로 변환한다.
	const auto Fn_Widen = [](const char* pUtf8) -> wstring_t
	{
		if (nullptr == pUtf8 || '\0' == pUtf8[0])
		{
			return {};
		}

		const int32_t iLength = ::MultiByteToWideChar(CP_UTF8, 0, pUtf8, -1, nullptr, 0);

		if (iLength <= 1)
		{
			return {};
		}

		wstring_t wide(static_cast<size_t>(iLength - 1), L'\0');
		::MultiByteToWideChar(CP_UTF8, 0, pUtf8, -1, wide.data(), iLength);
		return wide;
	};

	// 문서 기준 글자 높이를 실제 글꼴 측정값에 맞춘다. 제목과 설명은 원본에서 지정한 글꼴을 각각 사용한다.
	const auto Fn_DrawPanelTextAt = [&](const wstring& strFont,
										f32_t fX,
										f32_t fY,
										f32_t fSize,
										const fvector_t& vColor,
										const char* pUtf8,
										const float2_t& vPivot,
										bool_t bShadow)
	{
		const wstring_t wide = Fn_Widen(pUtf8);

		if (wide.empty())
		{
			return;
		}

		const float2_t vMeasured = CGameInstance::Get().Measure_Text(strFont, wide.c_str());

		if (vMeasured.y <= 0.f)
		{
			return;
		}

		const f32_t fScale = (fSize / vMeasured.y) * fUiScale;
		const float2_t vPos(fX * fScaleX, fY * fScaleY);

		if (bShadow)
		{
			CGameInstance::Get().Draw_Text(
				strFont,
				wide.c_str(),
				float2_t(vPos.x + 1.f, vPos.y + 1.f),
				XMVectorSet(0.f, 0.f, 0.f, 0.8f),
				0.f,
				vPivot,
				fScale);
		}

		CGameInstance::Get().Draw_Text(strFont, wide.c_str(), vPos, vColor, 0.f, vPivot, fScale);
	};

	const auto Fn_DrawPanelText =
		[&](const wstring& strFont, f32_t fX, f32_t fY, f32_t fSize, const fvector_t& vColor, const char* pUtf8)
	{
		Fn_DrawPanelTextAt(strFont, fX, fY, fSize, vColor, pUtf8, float2_t(0.f, 0.f), false);
	};

	// 레이블 중심에 X축 피벗 0.5를 두어 문서 사각형의 수평 중앙에 배치한다.
	const auto Fn_DrawPanelTextCentered = [&](const wstring& strFont,
											  f32_t fRectX,
											  f32_t fRectWidth,
											  f32_t fY,
											  f32_t fSize,
											  const fvector_t& vColor,
											  const char* pUtf8)
	{
		Fn_DrawPanelTextAt(strFont, fRectX + fRectWidth * 0.5f, fY, fSize, vColor, pUtf8, float2_t(0.5f, 0.f), false);
	};

	// 직업 행과 썸네일은 원본 1080p의 16픽셀 레이블을 1280 기준 좌표계에서 약 10.667픽셀로 그린다.
	const auto Fn_DrawText = [&](f32_t fX, f32_t fY, const fvector_t& vColor, const char* pUtf8)
	{
		Fn_DrawPanelText(TEXT("Font_YoonGasiIIM"), fX, fY, 16.f, vColor, pUtf8);
	};

	// 이미지 슬롯의 현재 사각형을 기준으로 직업 이름, 세 개의 분류 제목, 아이덴티티 설명을 직접 그린다.
	for (const CLASS_LIST_ENTRY& Entry : CLASS_LIST_ENTRIES)
	{
		// 판단 1. 이번 순회의 인덱스 기준은 m_iSelectedClassIndex이다. Entry.iSupportedClassIndex 값이 다르면 이 항목을 건너뛴다.
		if (Is_ClassCinematicActive() || CLASS_BROWSE_STAGE::CATEGORY == m_eBrowseStage ||
			Entry.iSupportedClassIndex != m_iSelectedClassIndex)
		{
			continue;
		}

		// 이름 레이블은 이름 심볼의 오른쪽에 두고 심볼 높이의 가운데에 맞춘다.
		// 텍스트 색은 원본 색상을 정규화한 RGBA 값이다.
		const fvector_t vSectionLabelColor = XMVectorSet(1.f, 220.f / 255.f, 140.f / 255.f, 1.f);

		Fn_DrawPanelText(TEXT("Font_YoonGasiIIM"), 72.f, 203.f, 32.f, Colors::White, Entry.pClassLabel);
		Fn_DrawPanelText(
			TEXT("Font_YoonGasiIIM"),
			15.f,
			262.f,
			20.f,
			vSectionLabelColor,
			"\xec\xa1\xb0\xec\x9e\x91 \xeb\x82\x9c\xec\x9d\xb4\xeb\x8f\x84");
		Fn_DrawPanelText(
			TEXT("Font_YoonGasiIIM"),
			15.f,
			335.f,
			20.f,
			vSectionLabelColor,
			"\xea\xb8\xb0\xeb\xb3\xb8 \xec\xa0\x95\xeb\xb3\xb4");
		Fn_DrawPanelText(
			TEXT("Font_YoonGasiIIM"),
			15.f,
			453.f,
			20.f,
			vSectionLabelColor,
			"\xec\x95\x84\xec\x9d\xb4\xeb\x8d\xb4\xed\x8b\xb0\xed\x8b\xb0");

		for (const IDENTITY_DESCRIPTION& Desc : IDENTITY_DESCRIPTIONS)
		{
			if (0 != strcmp(Desc.pJsonClassName, Entry.pJsonClassName))
			{
				continue;
			}

			for (int32_t iLine = 0; iLine < Desc.iLineCount; ++iLine)
			{
				Fn_DrawPanelTextCentered(
					TEXT("Font_YG760"),
					IDENTITY_DESC_X,
					IDENTITY_DESC_WIDTH,
					IDENTITY_DESC_Y + static_cast<f32_t>(iLine) * IDENTITY_DESC_LINE_HEIGHT,
					16.f,
					XMVectorSet(220.f / 255.f, 220.f / 255.f, 220.f / 255.f, 1.f),
					Desc.ppLines[iLine]);
			}

			break;
		}

		break;
	}

	// 클래스 선택 제목은 원본 타이틀 밴드 중심에 맞춘다. 프레임 슬롯을 옮기면 제목도 함께 이동한다.
	{
		f32_t fFrameX = 940.f, fFrameY = -8.57f, fFrameW = 381.f, fFrameH = 67.f;
		(void)m_pClassSelectView->Get_SlotRect("Frame", fFrameX, fFrameY, fFrameW, fFrameH);
		Fn_DrawPanelTextAt(
			TEXT("Font_YoonGasiIIM"),
			fFrameX + fFrameW * 0.5f,
			fFrameY + 36.f,
			24.f,
			XMVectorSet(1.f, 220.f / 255.f, 140.f / 255.f, 1.f),
			"\xed\x81\xb4\xeb\x9e\x98\xec\x8a\xa4 \xec\x84\xa0\xed\x83\x9d",
			float2_t(0.5f, 0.5f),
			true);
	}

	// 목록 Update와 같은 펼침 상태로 Y좌표를 구해 두 레이블을 실제 행에 맞춘다.
	const int32_t iExpandedBefore = m_iExpandedCategory;
	f32_t fRowY = ROW_Y_START;

	for (int32_t i = 0; i < static_cast<int32_t>(std::size(CLASS_LIST_ENTRIES)); ++i)
	{
		const CLASS_LIST_ENTRY& Entry = CLASS_LIST_ENTRIES[i];
		const bool_t bExpanded = i == iExpandedBefore;

		Fn_DrawText(
			Entry.fX + 52.f,
			fRowY + 16.f,
			XMVectorSet(230.f / 255.f, 230.f / 255.f, 230.f / 255.f, 1.f),
			Entry.pCategoryLabel);

		fRowY += Entry.fHeight + ROW_GAP;

		if (bExpanded)
		{
			const f32_t fThumbY = fRowY + THUMB_MARGIN_TOP;

			Fn_DrawText(Entry.fX + 4.f, fThumbY + THUMB_H - 18.f, Colors::White, Entry.pClassLabel);
			fRowY = fThumbY + THUMB_H + THUMB_MARGIN_BOTTOM;
		}
	}
}

void CLevel_CharacterSelect::Update_ArenaSpawnButtons()
{
	// 판단 1. 복제 캐릭터가 준비된 SERVER_ARENA에서만 소환·생성 버튼을 허용해 유효한 서버 명령 경계로 제출한다.
	if (nullptr == m_pClassSelectView || MODE::SERVER_ARENA != m_eMode)
	{
		Hide_ArenaSpawnButtons();
		return;
	}

	const bool_t hasCompleteAuthoredButtons = Has_CompleteProductButtonSlots(m_pClassSelectView.get());
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pClassSelectView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pClassSelectView->Get_ResolutionHeight();
	const bool_t bInteractable = MODE::SERVER_ARENA == m_eMode && !m_isCreateCharacterModalOpen &&
								 !Is_ClassCinematicActive() && !Is_ClassPresentationPreparationPending() &&
								 !CLevelTransitionService::Is_Pending() && CLASS_BROWSE_STAGE::TRIAL == m_eBrowseStage;

	// 소환 아이콘 사각형이 겹치므로 그리기 순서상 가장 앞인 슬롯부터 검사해 클릭 하나가 명령 한 건만 만든다.
	const char_t* pHoveredSpawnSlotId = nullptr;
	constexpr const char_t* SPAWN_HIT_ORDER[] = {"SpawnCancelButton", "BossSpawnButton", "SpawnMonsterButton"};

	if (bInteractable)
	{
		for (const char_t* pSlotId : SPAWN_HIT_ORDER)
		{
			const CHARACTER_SELECT_PRODUCT_SLOT* pSlot = Find_ProductButtonSlot(pSlotId);

			// 판단 2. pSlot의 멤버 pHoverPath에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == pSlot)
			{
				continue;
			}

			f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

			Resolve_ProductButtonRect(
				m_pClassSelectView.get(),
				*pSlot,
				hasCompleteAuthoredButtons,
				fX,
				fY,
				fWidth,
				fHeight);

			if (Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
			{
				pHoveredSpawnSlotId = pSlotId;
				break;
			}
		}
	}

	// 가운데 제품 버튼은 발탄 옵션 2를 사용한다. 옵션 1 루가루는 디버그 선택 목록에서 요청한다.
	struct SPAWN_BUTTON final
	{
		const char_t* pSlotId;
		size_t iOptionIndex;
	};
	constexpr SPAWN_BUTTON SPAWN_BUTTONS[] = {
		{"SpawnMonsterButton", 0u},
		{"BossSpawnButton", 2u},
	};

	for (const SPAWN_BUTTON& Button : SPAWN_BUTTONS)
	{
		const CHARACTER_SELECT_PRODUCT_SLOT* pSlot = Find_ProductButtonSlot(Button.pSlotId);

		// 판단 3. pSlot의 멤버 pHoverPath에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pSlot)
		{
			continue;
		}

		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		Resolve_ProductButtonRect(
			m_pClassSelectView.get(),
			*pSlot,
			hasCompleteAuthoredButtons,
			fX,
			fY,
			fWidth,
			fHeight);

		const bool_t bHovered = nullptr != pHoveredSpawnSlotId && 0 == std::strcmp(pHoveredSpawnSlotId, Button.pSlotId);

		// 이 함수는 hover 텍스처만 변경한다. 가시성은 앞선 목록 Update가 정하고 빈 경로는 저작 기본 이미지를 복원한다.
		m_pClassSelectView->Set_SlotTexture(Button.pSlotId, bHovered ? pSlot->pHoverPath : "");

		if (bHovered)
		{
			Router.Claim_Mouse_This_Frame();

			// 판단 4. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
			if (Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
			{
				Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
				m_iSelectedArenaSpawnIndex = Button.iOptionIndex;
				Request_SelectedArenaSpawn();
			}
		}
	}

	// 되돌리기는 서버가 이 방에서 생성한 월드 개체를 회수하도록 typed 명령을 제출한다.
	{
		const CHARACTER_SELECT_PRODUCT_SLOT* pSlot = Find_ProductButtonSlot("SpawnCancelButton");
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 5. pSlot의 참조를 얻은 경우에만 멤버 pSlotId에 접근한다.
		if (nullptr != pSlot)
		{
			Resolve_ProductButtonRect(
				m_pClassSelectView.get(),
				*pSlot,
				hasCompleteAuthoredButtons,
				fX,
				fY,
				fWidth,
				fHeight);

			const bool_t bHovered =
				nullptr != pHoveredSpawnSlotId && 0 == std::strcmp(pHoveredSpawnSlotId, pSlot->pSlotId);

			m_pClassSelectView->Set_SlotTexture(pSlot->pSlotId, bHovered ? pSlot->pHoverPath : "");

			if (bHovered)
			{
				Router.Claim_Mouse_This_Frame();

				// 판단 5-1. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Client::Play_UISound을 호출한다.
				if (Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight) &&
					nullptr != m_pWorldEntityCommandSink)
				{
					Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
					m_pWorldEntityCommandSink->Request_DespawnAllWorldEntities(m_iNextDespawnRequestSequence++);
					// 소환 회수 뒤 허용 플래그를 초기화해 이미 사라진 대상도 다시 요청할 수 있게 한다.
					m_ArenaSpawnAccepted.fill(false);
				}
			}
		}
	}

	// 생성 버튼은 이번 Update의 커스터마이징 단계가 소비한다.
	{
		const CHARACTER_SELECT_PRODUCT_SLOT* pSlot = Find_ProductButtonSlot("CreateCharacterButton");
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (nullptr != pSlot)
		{
			Resolve_ProductButtonRect(
				m_pClassSelectView.get(),
				*pSlot,
				hasCompleteAuthoredButtons,
				fX,
				fY,
				fWidth,
				fHeight);

			const bool_t bHovered = bInteractable && !m_iPendingClassIndex.has_value() &&
									Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

			m_pClassSelectView->Set_SlotTexture(pSlot->pSlotId, bHovered ? pSlot->pHoverPath : "");

			if (bHovered)
			{
				Router.Claim_Mouse_This_Frame();

				if (Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
				{
					Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);
					Request_CreateCharacterButtonClick();
				}
			}
		}
	}

	// 뒤로 가기는 준비·응답 대기 중에도 허용하고, 다음 레벨 전환이 시작된 뒤에는 다시 제출하지 않는다.
	{
		const CHARACTER_SELECT_PRODUCT_SLOT* pSlot = Find_ProductButtonSlot("GoBackIcon");
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (nullptr != pSlot)
		{
			Resolve_ProductButtonRect(
				m_pClassSelectView.get(),
				*pSlot,
				hasCompleteAuthoredButtons,
				fX,
				fY,
				fWidth,
				fHeight);

			const bool_t bHovered = !m_isCreateCharacterModalOpen && !CLevelTransitionService::Is_Pending() &&
									Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);

			m_pClassSelectView->Set_SlotTexture(pSlot->pSlotId, bHovered ? pSlot->pHoverPath : "");

			if (bHovered)
			{
				Router.Claim_Mouse_This_Frame();

				if (Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
				{
					Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);

					// 판단 6. CLASS_BROWSE_STAGE::TRIAL 상태에 들어온 경우의 동작은 Set_BrowseStage 호출로 처리한다.
					if (CLASS_BROWSE_STAGE::TRIAL == m_eBrowseStage)
					{
						Set_BrowseStage(CLASS_BROWSE_STAGE::PREVIEW, "go-back-icon-click");
					}
					else
					{
						Leave_ServerArena();
					}
				}
			}
		}
	}
}

void CLevel_CharacterSelect::Update_BrowseButtons()
{
	constexpr const char* PREVIEW_STEP_SLOTS[] = {"PreviewButton", "TrialButton", "CreateCharacterCenterButton"};
	constexpr const char* TRIAL_STEP_SLOTS[] = {"TrialModeBand", "TrialModePlate"};

	// 판단 1. m_pClassSelectView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pClassSelectView)
	{
		return;
	}

	const bool_t bArena = MODE::SERVER_ARENA == m_eMode && !Is_CustomizingOpen();
	const bool_t bPreview = bArena && !Is_ClassCinematicActive() && CLASS_BROWSE_STAGE::PREVIEW == m_eBrowseStage;
	const bool_t bTrial = bArena && CLASS_BROWSE_STAGE::TRIAL == m_eBrowseStage;

	for (const char* pId : PREVIEW_STEP_SLOTS)
	{
		m_pClassSelectView->Set_SlotVisible(pId, bPreview);
	}

	for (const char* pId : TRIAL_STEP_SLOTS)
	{
		m_pClassSelectView->Set_SlotVisible(pId, bTrial);
	}

	if (!bPreview || m_isCreateCharacterModalOpen || CLevelTransitionService::Is_Pending())
	{
		return;
	}

	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = m_pClassSelectView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pClassSelectView->Get_ResolutionHeight();

	for (const char* pId : PREVIEW_STEP_SLOTS)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (!m_pClassSelectView->Get_SlotRect(pId, fX, fY, fWidth, fHeight) ||
			!Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			continue;
		}

		Router.Claim_Mouse_This_Frame();

		if (!Router.Is_Clicked(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight))
		{
			continue;
		}

		Client::Play_UISound(Client::UI_SOUND_CUE::BUTTON_CLICK);

		// 판단 2. 체험과 생성은 앞선 직업 변경이 확정된 뒤 시작한다. 미리보기 버튼에는 별도 동작이 연결돼 있지 않다.
		if (0 == std::strcmp(pId, "TrialButton") && !m_iPendingClassIndex.has_value() &&
			!Is_ClassPresentationPreparationPending())
		{
			Set_BrowseStage(CLASS_BROWSE_STAGE::TRIAL, "trial-button-click");
		}
		else if (0 == std::strcmp(pId, "CreateCharacterCenterButton") && !m_iPendingClassIndex.has_value())
		{
			Request_CreateCharacterButtonClick();
		}
	}
}

void CLevel_CharacterSelect::Hide_ClassList()
{
	// 판단 1. m_pClassSelectView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pClassSelectView)
	{
		return;
	}

	for (const char* pId : ALWAYS_VISIBLE_CLASS_LIST_CHROME)
	{
		m_pClassSelectView->Set_SlotVisible(pId, false);
	}

	for (const CLASS_OWNED_SLOT& Slot : CLASS_OWNED_SLOTS)
	{
		m_pClassSelectView->Set_SlotVisible(Slot.pSlotId, false);
	}

	for (int32_t i = 0; i < static_cast<int32_t>(std::size(CLASS_LIST_ENTRIES)); ++i)
	{
		m_pClassSelectView->Set_SlotVisible("ClassList_Row" + std::to_string(i), false);
		m_pClassSelectView->Set_SlotVisible("ClassList_Symbol" + std::to_string(i), false);
	}

	m_pClassSelectView->Set_SlotVisible("ClassList_Thumb", false);
	m_pClassSelectView->Set_SlotVisible("ClassList_ThumbSymbol", false);
	m_pClassSelectView->Set_SlotVisible("ClassList_ThumbFrame", false);
}

// m_pClassSelectView가 null인 경우 이 단계에서 반환한다. m_pClassSelectView에 Set_SlotVisible를 전달한다. 이 단계에 사용하는 인자는 Slot.pSlotId, false이다.
void CLevel_CharacterSelect::Hide_ArenaSpawnButtons()
{
	// 판단 1. m_pClassSelectView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pClassSelectView)
	{
		return;
	}

	for (const CHARACTER_SELECT_PRODUCT_SLOT& Slot : PRODUCT_BUTTON_SLOTS)
	{
		m_pClassSelectView->Set_SlotVisible(Slot.pSlotId, false);
	}
}

void CLevel_CharacterSelect::Render_ArenaSpawnLabels()
{
	if (Is_ClassCinematicActive())
	{
		return;
	}

	// 소환·생성 레이블은 해당 버튼이 보이는 시험 단계에서 표시한다.
	if (CLASS_BROWSE_STAGE::TRIAL != m_eBrowseStage)
	{
		return;
	}

	// 판단 1. 버튼과 같은 SERVER_ARENA 조건을 적용해 버튼이 없는 화면에 글자만 남지 않게 한다.
	if (nullptr == m_pClassSelectView || MODE::SERVER_ARENA != m_eMode)
	{
		return;
	}

	// CLevel_CharacterSelect::Render_ArenaSpawnLabels의 LABELS 표에서 한 행을 구성한다. pSlotId, pLabel를 같은 행에서 읽는다.
	struct SPAWN_LABEL
	{
		const char_t* pSlotId;
		const wchar_t* pLabel;
	};
	constexpr SPAWN_LABEL LABELS[] = {
		/* "몬스터 소환" */ {"SpawnMonsterButton", L"\xBAAC\xC2A4\xD130 \xC18C\xD658"},
		/* "보스 소환" */ {"BossSpawnButton", L"\xBCF4\xC2A4 \xC18C\xD658"},
		/* "되돌리기" */ {"SpawnCancelButton", L"\xB418\xB3CC\xB9AC\xAE30"},
	};

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vViewportSize.x / 1280.f;
	const float textScaleY = vViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);
	const bool_t hasCompleteAuthoredButtons = Has_CompleteProductButtonSlots(m_pClassSelectView.get());

	if (!m_isCreateCharacterModalOpen)
	{
		// 세 레이블을 각각 너비·높이에 맞춰 측정하고 가장 작은 공통 크기를 택해 이웃 소환 버튼까지 글자가 번지지 않게 한다.
		struct PLACED_LABEL
		{
			const wchar_t* pLabel;
			f32_t fCenterX;
			f32_t fBottomY;
			float2_t vMeasured;
		};
		PLACED_LABEL Placed[std::size(LABELS)]{};
		size_t iPlacedCount = 0;
		f32_t fSharedScale = 1.f;

		for (const SPAWN_LABEL& Label : LABELS)
		{
			const CHARACTER_SELECT_PRODUCT_SLOT* pSlot = Find_ProductButtonSlot(Label.pSlotId);

			if (nullptr == pSlot)
			{
				continue;
			}

			f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

			Resolve_ProductButtonRect(
				m_pClassSelectView.get(),
				*pSlot,
				hasCompleteAuthoredButtons,
				fX,
				fY,
				fWidth,
				fHeight);

			const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), Label.pLabel);

			const f32_t fScaleByHeight = (vMeasured.y > 0.f) ? (fHeight * 0.2f / vMeasured.y) : 1.f;
			const f32_t fScaleByWidth = (vMeasured.x > 0.f) ? (fWidth * 0.75f / vMeasured.x) : 1.f;
			fSharedScale = (std::min)(fSharedScale, (std::min)(fScaleByHeight, fScaleByWidth));
			Placed[iPlacedCount++] = PLACED_LABEL{Label.pLabel, fX + fWidth * 0.5f, fY + fHeight, vMeasured};
		}

		for (size_t i = 0; i < iPlacedCount; ++i)
		{
			// 글자의 중앙 피벗과 스케일된 높이의 절반을 사용해 아이콘 바로 밑에 정렬한다.
			const f32_t fLabelCenterY = Placed[i].fBottomY + 4.f + Placed[i].vMeasured.y * fSharedScale * 0.5f;
			CGameInstance::Get().Draw_Text(
				TEXT("Font_YoonGasiIIM"),
				Placed[i].pLabel,
				float2_t(Placed[i].fCenterX * textScaleX, fLabelCenterY * textScaleY),
				Colors::White,
				0.f,
				float2_t(0.5f, 0.5f),
				fSharedScale * textUiScale);
		}

		// 생성 레이블은 로비에서 쓰는 문구와 글꼴로 버튼 안쪽 중앙에 그린다.
		{
			const CHARACTER_SELECT_PRODUCT_SLOT* pSlot = Find_ProductButtonSlot("CreateCharacterButton");
			f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

			if (nullptr != pSlot)
			{
				Resolve_ProductButtonRect(
					m_pClassSelectView.get(),
					*pSlot,
					hasCompleteAuthoredButtons,
					fX,
					fY,
					fWidth,
					fHeight);

				const wchar_t* pLabel = L"\xCE90\xB9AD\xD130 \xC0DD\xC131"; // "캐릭터 생성"
				const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pLabel);

				const f32_t fScaleByHeight = (vMeasured.y > 0.f) ? (fHeight * 0.32f / vMeasured.y) : 1.f;
				const f32_t fScaleByWidth = (vMeasured.x > 0.f) ? (fWidth * 0.8f / vMeasured.x) : 1.f;
				const f32_t fScale = (std::min)(fScaleByHeight, fScaleByWidth);
				CGameInstance::Get().Draw_Text(
					TEXT("Font_YoonGasiIIM"),
					pLabel,
					float2_t((fX + fWidth * 0.5f) * textScaleX, (fY + fHeight * 0.5f) * textScaleY),
					Colors::White,
					0.f,
					float2_t(0.5f, 0.5f),
					fScale * textUiScale);
			}
		}
	}
}

void CLevel_CharacterSelect::Render_BrowseLabels()
{
	if (nullptr == m_pClassSelectView || MODE::SERVER_ARENA != m_eMode || Is_CustomizingOpen() ||
		m_isCreateCharacterModalOpen)
	{
		return;
	}

	const bool_t bPreview = !Is_ClassCinematicActive() && CLASS_BROWSE_STAGE::PREVIEW == m_eBrowseStage;
	const bool_t bTrial = CLASS_BROWSE_STAGE::TRIAL == m_eBrowseStage;

	// 판단 1. 미리보기와 체험 레이블은 서로 다른 표시 상태를 가진다. 어느 쪽도 표시할 필요가 없는 프레임에는 텍스트와 슬롯을 그리지 않는다.
	if (!bPreview && !bTrial)
	{
		return;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewportSize.x / REF_WIDTH;
	const f32_t fScaleY = vViewportSize.y / REF_HEIGHT;
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);

	// 원본 1920 기준 글자 크기를 1280 좌표로 바꾸고 작은 레이블을 선명하게 유지하도록 픽셀 단위로 반올림한다.
	const auto DrawCentered = [&](const f32_t fX,
								  const f32_t fY,
								  const f32_t fW,
								  const f32_t fH,
								  const wchar_t* pText,
								  const wstring_t& strFamily,
								  const f32_t fRetailPx,
								  const fvector_t& vColor,
								  const bool_t bShadow)
	{
		f32_t fTextScale = 1.f;
		const wstring_t strFont = UILabelFont::Resolve(strFamily, fRetailPx * (2.f / 3.f) * fUiScale, fTextScale);
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(strFont, pText);

		const float2_t vPos(
			std::round((fX + fW * 0.5f) * fScaleX - vMeasured.x * fTextScale * 0.5f),
			std::round((fY + fH * 0.5f) * fScaleY - vMeasured.y * fTextScale * 0.5f));

		if (bShadow)
		{
			CGameInstance::Get().Draw_Text(
				strFont,
				pText,
				float2_t(vPos.x + 1.f, vPos.y + 1.f),
				XMVectorSet(0.f, 0.f, 0.f, 0.85f),
				0.f,
				float2_t(0.f, 0.f),
				fTextScale);
		}

		CGameInstance::Get().Draw_Text(strFont, pText, vPos, vColor, 0.f, float2_t(0.f, 0.f), fTextScale);
	};

	f32_t fX = 0.f, fY = 0.f, fW = 0.f, fH = 0.f;

	if (bPreview)
	{
		// 소개·체험 버튼은 원본 YG760 14, 완료 버튼은 YoonGasiIIM 18의 크기를 사용한다.
		if (m_pClassSelectView->Get_SlotRect("PreviewButton", fX, fY, fW, fH))
		{
			DrawCentered(fX, fY, fW, fH, L"\xBBF8\xB9AC\xBCF4\xAE30", TEXT("Font_YG760"), 14.f, Colors::White, false);
		}

		if (m_pClassSelectView->Get_SlotRect("TrialButton", fX, fY, fW, fH))
		{
			DrawCentered(fX, fY, fW, fH, L"\xCCB4\xD5D8 \xD558\xAE30", TEXT("Font_YG760"), 14.f, Colors::White, false);
		}

		if (m_pClassSelectView->Get_SlotRect("CreateCharacterCenterButton", fX, fY, fW, fH))
		{
			DrawCentered(
				fX,
				fY,
				fW,
				fH,
				L"\xCE90\xB9AD\xD130 \xC0DD\xC131",
				TEXT("Font_YoonGasiIIM"),
				18.f,
				Colors::White,
				false);
		}
	}
	else
	{
		// 체험 배너는 원본의 600×50 상자에 그림자가 있는 YoonGasiIIM 26으로 그린다.
		DrawCentered(
			440.f,
			9.333f,
			400.f,
			33.333f,
			L"\xCCB4\xD5D8 \xBAA8\xB4DC",
			TEXT("Font_YoonGasiIIM"),
			26.f,
			XMVectorSet(1.f, 246.f / 255.f, 226.f / 255.f, 1.f),
			true);
	}
}

void CLevel_CharacterSelect::Render_CreateCharacterModalText()
{
	// 닉네임 모달은 외형 화면 위에서도 열리므로 소환 레이블이 숨겨져도 모달 글자는 별도로 그린다.
	if (nullptr == m_pClassSelectView || MODE::SERVER_ARENA != m_eMode)
	{
		return;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vViewportSize.x / 1280.f;
	const float textScaleY = vViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	// 판단 1. 편집은 Update에서 WM_CHAR를 소비한다. 여기서는 확정 글자·조합 음절·캐럿·상태 안내만 제품 글꼴로 그린다.
	if (m_isCreateCharacterModalOpen)
	{
		const auto Fn_DrawCentered =
			[&](f32_t fCenterX, f32_t fCenterY, const wchar_t* pLabel, f32_t fTargetHeight, const fvector_t& vColor)
		{
			const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pLabel);

			const f32_t fScale = (vMeasured.y > 0.f) ? (fTargetHeight / vMeasured.y) : 1.f;
			CGameInstance::Get().Draw_Text(
				TEXT("Font_YoonGasiIIM"),
				pLabel,
				float2_t(fCenterX * textScaleX, fCenterY * textScaleY),
				vColor,
				0.f,
				float2_t(0.5f, 0.5f),
				fScale * textUiScale);
		};

		f32_t fPanelX = 0.f, fPanelY = 0.f, fPanelW = 0.f, fPanelH = 0.f;

		if (m_pClassSelectView->Get_SlotRect("CreateCharacterModal_Panel", fPanelX, fPanelY, fPanelW, fPanelH))
		{
			const f32_t fPanelCenterX = fPanelX + fPanelW * 0.5f;

			// 원본 패널 높이의 43/131 지점을 구분선으로 삼아 안내 문구는 선 위에, 제목은 패널 위에 배치한다.
			const f32_t fLineY = fPanelY + fPanelH * (43.f / 131.f);

			Fn_DrawCentered(
				fPanelCenterX,
				fPanelY - 20.f,
				L"\xCE90\xB9AD\xD130 \xC774\xB984 \xC785\xB825", // "캐릭터 이름 입력"
				22.f,
				Colors::White);
			Fn_DrawCentered(
				fPanelCenterX,
				fLineY - 15.f,
				L"\xD55C\xAE00, \xC601\xBB38, \xC22B\xC790 12\xC790\xAE4C\xC9C0 \xC785\xB825 \xAC00\xB2A5", // "한글, 영문, 숫자 12자까지 입력 가능"
				15.f,
				Colors::Gold);
		}

		// CLevel_CharacterSelect::Render_CreateCharacterModalText의 BUTTON_LABELS에서 pSlotId, pLabel를 함께 보관한다.
		struct MODAL_BUTTON_LABEL
		{
			const char_t* pSlotId;
			const wchar_t* pLabel;
		};
		const MODAL_BUTTON_LABEL BUTTON_LABELS[] = {
			{"CreateCharacterModal_ConfirmButton", L"\xD655\xC778"}, // "확인"
			{"CreateCharacterModal_CancelButton", L"\xCDE8\xC18C"},  // "취소"
		};

		for (const MODAL_BUTTON_LABEL& Label : BUTTON_LABELS)
		{
			f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

			// 판단 1-1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
			if (!m_pClassSelectView->Get_SlotRect(Label.pSlotId, fX, fY, fWidth, fHeight))
			{
				continue;
			}

			Fn_DrawCentered(fX + fWidth * 0.5f, fY + fHeight * 0.5f, Label.pLabel, fHeight * 0.32f, Colors::White);
		}

		// 확정된 닉네임 뒤에 IME 조합 문자와 캐럿을 이어 붙여 텍스트 상자의 왼쪽에서 그린다.
		f32_t fBoxX = 0.f, fBoxY = 0.f, fBoxW = 0.f, fBoxH = 0.f;

		if (m_pClassSelectView->Get_SlotRect("CreateCharacterModal_TextBox", fBoxX, fBoxY, fBoxW, fBoxH))
		{
			constexpr f32_t TEXT_HEIGHT = 18.f;
			const f32_t fCenterScreenY = (fBoxY + fBoxH * 0.5f) * textScaleY;

			// 다음 문자열이 바로 이어지도록 화면 픽셀 단위로 그린 폭을 반환한다. 다른 종횡비에서도 좌표 단위를 동일하게 유지한다.
			const auto Fn_DrawLeft = [&](f32_t fScreenX, const wchar_t* pText, const fvector_t& vColor) -> f32_t
			{
				const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG330"), pText);

				// 판단 1-2. vMeasured.y는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
				if (vMeasured.y <= 0.f)
				{
					return 0.f;
				}

				const f32_t fScale = (TEXT_HEIGHT / vMeasured.y) * textUiScale;
				CGameInstance::Get().Draw_Text(
					TEXT("Font_YG330"),
					pText,
					float2_t(fScreenX, fCenterScreenY),
					vColor,
					0.f,
					float2_t(0.f, 0.5f),
					fScale);
				return vMeasured.x * fScale;
			};

			f32_t fCursorScreenX = (fBoxX + 12.f) * textScaleX;

			if (!m_NicknameDraftW.empty())
			{
				fCursorScreenX += Fn_DrawLeft(fCursorScreenX, m_NicknameDraftW.c_str(), Colors::White);
			}

			// OS IME가 조합 중인 한글은 금색으로 구분해 아직 확정되지 않은 음절을 보여준다.
			const wchar_t* pComposition = Engine::CImGuiLayer::Get_ImeCompositionString();

			if (nullptr != pComposition && L'\0' != pComposition[0])
			{
				fCursorScreenX += Fn_DrawLeft(fCursorScreenX, pComposition, Colors::Gold);
			}

			// 캐럿 점멸은 steady_clock의 시간으로 계산한다.
			const int64_t iHalfSeconds = std::chrono::duration_cast<std::chrono::milliseconds>(
											 std::chrono::steady_clock::now().time_since_epoch())
											 .count() /
										 500;

			if (0 == (iHalfSeconds % 2))
			{
				Fn_DrawLeft(fCursorScreenX + 1.f, L"|", Colors::White);
			}
		}

		// 상태 안내는 제품 패널에 표시한다. 메시지가 ASCII이므로 각 바이트를 그대로 와이드 문자로 확장한다.
		if (!m_strStatus.empty())
		{
			f32_t fStatusX = 400.f, fStatusY = 340.f;
			f32_t fStatusWidth = 480.f, fStatusHeight = 20.f;
			f32_t fAuthoredX = 0.f, fAuthoredY = 0.f;
			f32_t fAuthoredWidth = 0.f, fAuthoredHeight = 0.f;

			if (m_pClassSelectView->Get_SlotRect(
					"CreateCharacterModal_StatusText",
					fAuthoredX,
					fAuthoredY,
					fAuthoredWidth,
					fAuthoredHeight) &&
				std::isfinite(fAuthoredX) && std::isfinite(fAuthoredY) && std::isfinite(fAuthoredWidth) &&
				std::isfinite(fAuthoredHeight) && fAuthoredWidth > 0.f && fAuthoredHeight > 0.f)
			{
				fStatusX = fAuthoredX;
				fStatusY = fAuthoredY;
				fStatusWidth = fAuthoredWidth;
				fStatusHeight = fAuthoredHeight;
			}

			const wstring_t strStatusWide(m_strStatus.begin(), m_strStatus.end());
			const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG330"), strStatusWide.c_str());

			if (vMeasured.y > 0.f)
			{
				f32_t fScale = (14.f / vMeasured.y) * textUiScale;

				// Draw_Text에는 자동 줄바꿈이 없어 상태 안내의 크기를 슬롯 너비에 맞춘다.
				const f32_t fMaxWidth = (fStatusWidth - 8.f) * textScaleX;

				if (vMeasured.x * fScale > fMaxWidth && vMeasured.x > 0.f)
				{
					fScale = fMaxWidth / vMeasured.x;
				}

				// 상태 안내를 패널의 가운데에 정렬해 다른 제목·버튼 레이블과 중심선을 맞춘다.
				f32_t fCenterX = fStatusX + fStatusWidth * 0.5f;
				f32_t fPanelX = 0.f, fPanelY = 0.f, fPanelW = 0.f, fPanelH = 0.f;

				if (m_pClassSelectView->Get_SlotRect("CreateCharacterModal_Panel", fPanelX, fPanelY, fPanelW, fPanelH))
				{
					fCenterX = fPanelX + fPanelW * 0.5f;
				}

				const float2_t vPosition(fCenterX * textScaleX, (fStatusY + fStatusHeight * 0.5f) * textScaleY);
				CGameInstance::Get().Draw_Text(
					TEXT("Font_YG330"),
					strStatusWide.c_str(),
					float2_t(vPosition.x + 1.f, vPosition.y + 1.f),
					XMVectorSet(0.f, 0.f, 0.f, 0.9f),
					0.f,
					float2_t(0.5f, 0.5f),
					fScale);
				CGameInstance::Get().Draw_Text(
					TEXT("Font_YG330"),
					strStatusWide.c_str(),
					vPosition,
					XMVectorSet(1.f, 210.f / 255.f, 120.f / 255.f, 1.f),
					0.f,
					float2_t(0.5f, 0.5f),
					fScale);
			}
		}
	}
}

// 직업 선택 레벨을 생성·초기화하고 성공한 경우에만 소유권을 반환한다.
unique_ptr<CLevel_CharacterSelect> CLevel_CharacterSelect::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto instance = unique_ptr<CLevel_CharacterSelect>(new CLevel_CharacterSelect(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize()))
	{
		return nullptr;
	}

	return instance;
}
NS_END

#ifdef _DEBUG
NS_BEGIN(Client::CharacterSelectionPresentation)
// 입력 JSON 값을 문자열 형식으로 읽는다. 해석된 결과는 out에 기록한다.
bool_t FloorSwapString(const DATA_JSON_VALUE* value, string& out)
{
	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_String() || value->Get_String().empty() || value->Get_String().size() > 256u ||
		std::any_of(
			value->Get_String().begin(),
			value->Get_String().end(),
			[](const unsigned char c)
			{
				return c < 32u || c == 127u;
			}))
	{
		return false;
	}

	out = value->Get_String();

	return true;
}

// 문자열 버퍼를 from_chars로 숫자 변환한다. 변환 오류와 입력 끝까지 소비했는지를 검사한다.
bool_t FloorSwapId(const DATA_JSON_VALUE* value, uint64_t& out)
{
	string text;

	if (!FloorSwapString(value, text) || text.front() == '0')
	{
		return false;
	}

	const auto result = std::from_chars(text.data(), text.data() + text.size(), out);

	return result.ec == std::errc{} && result.ptr == text.data() + text.size() && out > 0u &&
		   out <= CMapPlacementDocument::MAX_EDITOR_PLACEMENT_ID;
}

// value.x, value.y, value.z에 NaN·무한대가 없는지 허용 범위와 함께 검사한다.
bool_t FloorSwapOffsetValid(const float3_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::abs(value.x) <= 100.f &&
		   std::abs(value.y) <= 100.f && std::abs(value.z) <= 100.f;
}

// 직접 호출 · CLevel_CharacterSelect::Debug_ApplyFloorSwap
// 같은 sourcePlacementId에 대응하는 바닥 배치가 정확히 하나일 때 그 레코드를 반환한다. 없거나 중복이면 nullptr다.
const MAP_PLACEMENT_RECORD* FloorSwapRecord(const CMapAssetManager& runtime, const string& sourceId)
{
	const MAP_PLACEMENT_RECORD* result = nullptr;

	for (const auto& entry : runtime.Get_Placements())
	{
		// 판단 1. 이번 순회의 ID 기준은 sourceId이다. entry.record.sourcePlacementId 값이 다르면 이 항목을 건너뛴다.
		if (entry.record.sourcePlacementId != sourceId)
		{
			continue;
		}

		if (result)
		{
			return nullptr;
		}

		result = &entry.record;
	}

	return result;
}

// record.signedScale.x, record.signedScale.y, record.signedScale.z를 XMMatrixScaling에 넘긴다.
matrix_t FloorSwapMatrix(const MAP_PLACEMENT_RECORD& record)
{
	return XMMatrixScaling(record.signedScale.x, record.signedScale.y, record.signedScale.z) *
		   XMMatrixRotationQuaternion(XMQuaternionNormalize(XMLoadFloat4(&record.rotationQuaternion))) *
		   XMMatrixTranslation(record.position.x, record.position.y, record.position.z);
}

// 바닥 교체 월드 행렬에서 배율·회전·위치를 분리한다.
bool_t FloorSwapDecompose(fmatrix_t matrix, MAP_PLACEMENT_RECORD& record)
{
	// 판단 1. 행렬을 분해할 수 없으면 실패한다.
	vector_t scale, rotation, position;

	if (!XMMatrixDecompose(&scale, &rotation, &position, matrix))
	{
		return false;
	}

	XMStoreFloat3(&record.signedScale, scale);
	XMStoreFloat4(&record.rotationQuaternion, XMQuaternionNormalize(rotation));
	XMStoreFloat3(&record.position, position);

	return true;
}

// 재질 계열이 불투명 PBR 또는 이음매 없는 불투명 PBR인지 확인해 교체할 바닥 표면을 고른다.
bool_t FloorSwapIsPbr(const Engine::MODEL_MATERIAL_OVERRIDE& material)
{
	return material.surface.family == Engine::MODEL_SURFACE_FAMILY::PBR_OPAQUE ||
		   material.surface.family == Engine::MODEL_SURFACE_FAMILY::PBR_SEAMLESS_OPAQUE;
}

bool_t FloorSwapEnvironment(
	const MAP_ASSET_ENTRY& source,
	const MAP_ASSET_ENTRY& center,
	const CHARACTER_SELECT_FLOOR_ENVIRONMENT mode,
	const f32_t groupYaw,
	vector<Engine::MODEL_MATERIAL_OVERRIDE>& out,
	string& status)
{
	out = source.materialOverrides;

	const auto central = std::find_if(center.materialOverrides.begin(), center.materialOverrides.end(), FloorSwapIsPbr);

	if (out.empty() ||
		(mode == CHARACTER_SELECT_FLOOR_ENVIRONMENT::CENTER_FLOOR && central == center.materialOverrides.end()))
	{
		status = "Floor swap source or central PBR material input is missing.";
		return false;
	}

	for (auto& material : out)
	{
		if (!FloorSwapIsPbr(material))
		{
			status = "Floor swap environment expects source PBR material rows.";
			return false;
		}

		auto& pbr = material.surface;

		// 판단 1. mode == CHARACTER_SELECT_FLOOR_ENVIRONMENT::CENTER_FLOOR에 따라 실행 대상이 갈린다. 이 조건이면
		// material.environmentCubePath 갱신을 수행하고 반대쪽은 pbr.environmentRotation 갱신을 수행한다.
		if (mode == CHARACTER_SELECT_FLOOR_ENVIRONMENT::CENTER_FLOOR)
		{
			// 중앙 무대 환경광은 월드 공간에 있으므로 사용자가 그룹을 회전해도 광원 방향을 유지한다.
			material.environmentCubePath = central->environmentCubePath;
			material.environmentBRDFPath = central->environmentBRDFPath;
			pbr.hasEnvironmentCube = central->surface.hasEnvironmentCube;
			pbr.environmentColor = central->surface.environmentColor;
			pbr.environmentRotation = central->surface.environmentRotation;
			pbr.minimumRoughness = central->surface.minimumRoughness;
		}
		else
		{
			// 맵 셰이더의 방향 샘플 좌표에 맞춰 그룹 yaw를 빼서 DirectX +Y 회전 뒤에도 원본 조명 방향을 보존한다.
			const f32_t a = pbr.environmentRotation.x, b = pbr.environmentRotation.y;
			const f32_t sine = std::sin(groupYaw), cosine = std::cos(groupYaw);
			pbr.environmentRotation = float2_t(a * cosine - b * sine, b * cosine + a * sine);
		}
	}

	return true;
}
NS_END

bool_t CLevel_CharacterSelect::Debug_ReloadFloorSwapOptions()
{
	if (!m_FloorSwapSelectedId.empty())
	{
		m_FloorSwapStatus = "Restore original before reloading floor swap options; current preview retained.";
		return false;
	}

	try
	{
		const auto path = CProjectDataRoot::Resolve(L"Rendering/Authored/CharacterSelectFloorSwap.json");
		ifstream input(path, std::ios::binary | std::ios::ate);

		// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
		if (!input.is_open() || input.tellg() < 0 || input.tellg() > 65536)
		{
			m_FloorSwapStatus = "Cannot read floor swap JSON (maximum 65536 bytes): " + path.string();
			return false;
		}

		input.seekg(0);
		ostringstream text;
		text << input.rdbuf();

		if (input.bad())
		{
			m_FloorSwapStatus = "Floor swap JSON read failed; previous options retained.";
			return false;
		}

		DATA_JSON_VALUE root;
		DATA_JSON_PARSE_LIMITS limits;
		limits.iMaximumBytes = 65536u;
		limits.iMaximumDepth = 8u;
		limits.iMaximumValues = 1024u;

		if (!CDataJson::Parse(text.str(), root, m_FloorSwapStatus, limits))
		{
			return false;
		}

		string schema, area, targetId;
		const auto* version = root.Find("formatVersion");

		if (!root.Is_Object() || root.Get_Object().size() != 10u || !FloorSwapString(root.Find("schema"), schema) ||
			schema != "lostark.character-select-floor-swap" || !version || !version->Is_Number() ||
			version->Was_FloatingPointToken() || version->Get_Number() != 1.0 ||
			!FloorSwapString(root.Find("areaId"), area) || area != "LV_LOBBY_CLASSSELECT_SL00" ||
			area != m_MapAssetManager.Get_Catalog().Get_AreaId() ||
			!FloorSwapString(root.Find("targetFloorSourcePlacementId"), targetId) ||
			!FloorSwapRecord(m_MapAssetManager, targetId))
		{
			m_FloorSwapStatus = "Floor swap schema, area, or unique target placement is invalid.";
			return false;
		}

		uint64_t floorId = 0u, starId = 0u;

		if (!FloorSwapId(root.Find("previewFloorPlacementId"), floorId) ||
			!FloorSwapId(root.Find("previewStarPlacementId"), starId) || floorId == starId ||
			std::any_of(
				m_MapAssetManager.Get_Placements().begin(),
				m_MapAssetManager.Get_Placements().end(),
				[&](const auto& entry)
				{
					return entry.record.placementId == floorId || entry.record.placementId == starId;
				}))
		{
			m_FloorSwapStatus = "Floor swap preview IDs must be unique unused decimal editor ID strings.";
			return false;
		}

		auto readOffset = [&](const char* field, float3_t& out)
		{
			const auto* value = root.Find(field);

			// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
			if (!value || !value->Is_Array() || value->Get_Array().size() != 3u ||
				std::any_of(
					value->Get_Array().begin(),
					value->Get_Array().end(),
					[](const auto& component)
					{
						return !component.Is_Number() || !std::isfinite(component.Get_Number()) ||
							   std::abs(component.Get_Number()) > 100.0;
					}))
			{
				return false;
			}

			out = float3_t(
				static_cast<f32_t>(value->Get_Array()[0].Get_Number()),
				static_cast<f32_t>(value->Get_Array()[1].Get_Number()),
				static_cast<f32_t>(value->Get_Array()[2].Get_Number()));
			return true;
		};
		float3_t baseOffset{}, starOffset{};

		if (!readOffset("offsetMeters", baseOffset) || !readOffset("starOffsetMeters", starOffset))
		{
			m_FloorSwapStatus =
				"Floor swap offsetMeters and starOffsetMeters require three finite numbers within +/-100 metres.";
			return false;
		}

		const auto* hidden = root.Find("hiddenSourcePlacementIds");
		vector<string> hiddenIds;
		unordered_set<string> hiddenSet;

		if (!hidden || !hidden->Is_Array() || hidden->Get_Array().empty() || hidden->Get_Array().size() > 16u)
		{
			m_FloorSwapStatus = "Floor swap requires explicit hidden source placements.";
			return false;
		}

		// 판단 3. hiddenIds에 넣을 값은 hidden->Get_Array()의 각 항목에서 가져온다.
		for (const auto& value : hidden->Get_Array())
		{
			string id;

			// 판단 3-1. hiddenSet의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!FloorSwapString(&value, id) || !hiddenSet.insert(id).second || !FloorSwapRecord(m_MapAssetManager, id))
			{
				m_FloorSwapStatus = "Floor swap hidden placement is missing, duplicated, or ambiguous.";
				return false;
			}

			hiddenIds.push_back(id);
		}

		if (!hiddenSet.count(targetId))
		{
			m_FloorSwapStatus = "Floor swap must hide its target floor while the preview is active.";
			return false;
		}

		const auto* options = root.Find("options");
		vector<CHARACTER_SELECT_FLOOR_SWAP_OPTION> labels;
		vector<FLOOR_SWAP_SOURCE_PAIR> sources;
		unordered_set<string> optionIds, sourceIds;

		if (!options || !options->Is_Array() || options->Get_Array().empty() || options->Get_Array().size() > 32u)
		{
			m_FloorSwapStatus = "Floor swap requires exactly eleven stage pair options.";
			return false;
		}

		for (const auto& option : options->Get_Array())
		{
			CHARACTER_SELECT_FLOOR_SWAP_OPTION label;
			FLOOR_SWAP_SOURCE_PAIR source;

			// 판단 4. optionIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!option.Is_Object() || option.Get_Object().size() != 4u ||
				!FloorSwapString(option.Find("id"), label.id) || !optionIds.insert(label.id).second ||
				!FloorSwapString(option.Find("label"), label.label) ||
				!FloorSwapString(option.Find("floorSourcePlacementId"), source.floorSourcePlacementId) ||
				!FloorSwapString(option.Find("starSourcePlacementId"), source.starSourcePlacementId))
			{
				m_FloorSwapStatus = "Floor swap option ID, label, or source pair is invalid.";
				return false;
			}

			source.optionId = label.id;

			for (const auto* id : {&source.floorSourcePlacementId, &source.starSourcePlacementId})
			{
				const auto* record = FloorSwapRecord(m_MapAssetManager, *id);

				if (!record || !sourceIds.insert(*id).second || hiddenSet.count(*id) ||
					!CMapPlacementDocument::Is_Valid(*record, m_MapAssetManager.Get_Catalog()))
				{
					m_FloorSwapStatus = "Floor swap source placement is missing, invalid, or reused: " + *id;
					return false;
				}
			}

			labels.push_back(std::move(label));
			sources.push_back(std::move(source));
		}

		string loadedStatus =
			"11 stage pairs loaded. Original central floor remains active. Offsets are session previews only.";

		m_FloorSwapOptions.swap(labels);
		m_FloorSwapSources.swap(sources);
		m_FloorSwapTargetSourceId.swap(targetId);
		m_FloorSwapHiddenSourceIds.swap(hiddenIds);
		m_FloorSwapPreviewFloorId = floorId;
		m_FloorSwapPreviewStarId = starId;
		m_FloorSwapBaseOffset = baseOffset;
		m_FloorSwapStarOffset = starOffset;
		m_FloorSwapStatus.swap(loadedStatus);
		return true;
	}
	catch (const exception& error)
	{
		m_FloorSwapStatus = string("Floor swap JSON failed; previous options retained: ") + error.what();
		return false;
	}
}

bool_t CLevel_CharacterSelect::Debug_ApplyFloorSwap(
	const string& optionId, const CHARACTER_SELECT_FLOOR_SWAP_SETTINGS& settings)
{
	if (Is_CustomizingOpen() || m_isCustomizingStageHidden)
	{
		m_FloorSwapStatus = "Close character customization before applying a floor preview.";
		return false;
	}

	// 판단 1. settings.yawDegrees가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!FloorSwapOffsetValid(settings.offsetMeters) || !std::isfinite(settings.yawDegrees) ||
		std::abs(settings.yawDegrees) > 3600.f ||
		(settings.environment != CHARACTER_SELECT_FLOOR_ENVIRONMENT::SOURCE_STAGE &&
		 settings.environment != CHARACTER_SELECT_FLOOR_ENVIRONMENT::CENTER_FLOOR))
	{
		m_FloorSwapStatus =
			"Floor swap settings require finite offsets within +/-100 metres, yaw within +/-3600 degrees, and a known environment.";
		return false;
	}

	const auto pair = std::find_if(
		m_FloorSwapSources.begin(),
		m_FloorSwapSources.end(),
		[&](const auto& source)
		{
			return source.optionId == optionId;
		});

	// 판단 2. m_FloorSwapSources의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (pair == m_FloorSwapSources.end())
	{
		m_FloorSwapStatus = "Unknown floor swap option; previous selection retained: " + optionId;
		return false;
	}

	const auto* floor = FloorSwapRecord(m_MapAssetManager, pair->floorSourcePlacementId);
	const auto* star = FloorSwapRecord(m_MapAssetManager, pair->starSourcePlacementId);
	const auto* center = FloorSwapRecord(m_MapAssetManager, m_FloorSwapTargetSourceId);

	if (!floor || !star || !center)
	{
		m_FloorSwapStatus = "Floor swap source or central placement is no longer uniquely available.";
		return false;
	}

	try
	{
		const float3_t offset(
			m_FloorSwapBaseOffset.x + settings.offsetMeters.x,
			m_FloorSwapBaseOffset.y + settings.offsetMeters.y,
			m_FloorSwapBaseOffset.z + settings.offsetMeters.z);

		// 행벡터 기준 별의 변환은 별의 월드 행렬 × 원본 바닥 역행렬 × 목적지 바닥 행렬 순으로 구한다.
		const matrix_t destination =
			FloorSwapMatrix(*center) *
			XMMatrixTranslation(-center->position.x, -center->position.y, -center->position.z) *
			XMMatrixRotationY(XMConvertToRadians(settings.yawDegrees)) *
			XMMatrixTranslation(
				center->position.x + offset.x,
				center->position.y + offset.y,
				center->position.z + offset.z);
		const matrix_t group = XMMatrixInverse(nullptr, FloorSwapMatrix(*floor)) * destination;
		MAP_PLACEMENT_RECORD groupPose;

		if (!FloorSwapDecompose(group, groupPose) || !std::isfinite(groupPose.signedScale.x) ||
			groupPose.signedScale.x <= 0.000001f ||
			std::abs(groupPose.signedScale.x - groupPose.signedScale.y) > 0.0001f ||
			std::abs(groupPose.signedScale.x - groupPose.signedScale.z) > 0.0001f ||
			std::abs(groupPose.rotationQuaternion.x) > 0.0001f || std::abs(groupPose.rotationQuaternion.z) > 0.0001f)
		{
			m_FloorSwapStatus = "Floor swap requires a uniform, upright source-to-center assembly transform.";
			return false;
		}

		const f32_t groupYaw = 2.f * std::atan2(groupPose.rotationQuaternion.y, groupPose.rotationQuaternion.w);
		vector<MAP_DEBUG_PLACEMENT_PREVIEW> previews(2);
		previews[0].record = *floor;
		previews[1].record = *star;

		if (!FloorSwapDecompose(destination, previews[0].record) ||
			!FloorSwapDecompose(FloorSwapMatrix(*star) * group, previews[1].record))
		{
			m_FloorSwapStatus = "Floor swap assembly transform cannot be represented without shear.";
			return false;
		}

		// 바닥 레이어는 링 아래에 유지하고 별에만 실측한 월드 높이 여유값을 적용한다.
		previews[1].record.position.x += m_FloorSwapStarOffset.x;
		previews[1].record.position.y += m_FloorSwapStarOffset.y;
		previews[1].record.position.z += m_FloorSwapStarOffset.z;

		const auto& catalog = m_MapAssetManager.Get_Catalog();
		const auto* centralAsset = catalog.Find(center->assetId);

		if (!centralAsset)
		{
			m_FloorSwapStatus = "Central floor material asset is missing.";
			return false;
		}

		for (size_t i = 0; i < previews.size(); ++i)
		{
			auto& preview = previews[i];
			preview.record.placementId = i == 0u ? m_FloorSwapPreviewFloorId : m_FloorSwapPreviewStarId;
			preview.record.sourcePlacementId =
				"debug:character-select-floor-swap:" + std::to_string(preview.record.placementId);
			preview.record.transformSource = "overlay";
			preview.record.visible = true;

			const auto* asset = catalog.Find(preview.record.assetId);

			// 판단 3. 복제한 레코드의 원본 RNM 아틀라스 UV와 크기를 유지한다. 새 디버그 ID에는 대응하는 조명 저작 행이 없다.
			if (!asset || !CMapPlacementDocument::Is_Valid(preview.record, catalog) ||
				!FloorSwapEnvironment(
					*asset,
					*centralAsset,
					settings.environment,
					groupYaw,
					preview.materialOverrides,
					m_FloorSwapStatus))
			{
				if (!asset)
				{
					m_FloorSwapStatus = "Source floor swap material asset is missing.";
				}

				return false;
			}

			if (settings.useShaderDefaultBrightness)
			{
				// 판단 4. 선택한 미리보기 사본에서만 원본 셰이더 기본값을 비교한다.
				for (auto& material : preview.materialOverrides)
				{
					material.surface.diffuseBrightness = 1.f;
				}
			}
		}

		string committedId = optionId;
		string committedStatus =
			"Applied " + optionId + "; nearby stages preserved. Source RNM retained, not rebaked for the center.";

		if (!m_MapAssetManager.Replace_DebugPlacementPreview(previews, m_FloorSwapHiddenSourceIds, m_FloorSwapStatus))
		{
			return false;
		}

		m_FloorSwapSelectedId.swap(committedId);
		m_FloorSwapAppliedSettings = settings;
		m_FloorSwapStatus.swap(committedStatus);
		return true;
	}
	catch (const exception& error)
	{
		m_FloorSwapStatus = string("Floor swap failed; previous selection retained: ") + error.what();
		return false;
	}
}

bool_t CLevel_CharacterSelect::Debug_ResetFloorSwap()
{
	// 판단 1. Is_CustomizingOpen 검사를 통과한 경우 또는 m_isCustomizingStageHidden 조건이 켜진 경우 false를 반환한다. m_FloorSwapSelectedId에 보관한 항목을 비운다. m_MapAssetManager.Clear_DebugPlacementPreview에 m_FloorSwapStatus를 인자로 전달한다.
	if (Is_CustomizingOpen() || m_isCustomizingStageHidden)
	{
		m_FloorSwapStatus = "Close character customization before restoring the central floor.";
		return false;
	}

	if (!m_MapAssetManager.Clear_DebugPlacementPreview(m_FloorSwapStatus))
	{
		return false;
	}

	m_FloorSwapSelectedId.clear();
	m_FloorSwapAppliedSettings = {};

	return true;
}
#endif
