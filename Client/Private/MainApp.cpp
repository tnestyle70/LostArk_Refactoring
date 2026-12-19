// 주 창이 살아 있는 동안 제품 레벨과 저작 도구를 준비하고 프레임 단계 사이의 순서를 조정한다.
#include "MainApp.h"
#include "UILabelFont.h"
#include "ClientUIManager.h"
#include "ClientDiagnostics.h"
#include "UITextOcclusion.h"
#include "UIInputRouter.h"
#include "Level_CharacterSelect.h"
#include "Profiler.h"
#include "ScenePresentation.h"
#include "ClientLevel_Manager.h"
#include "GameInstance.h"
#include "Engine_InitTypes.h"
#include "LevelTransitionService.h"
#include "ClientWindowDisplay.h"
#include "UserSettingsDocument.h"
#include "NetworkManager.h"
#include "CustomizingView.h"
#include "Effect_Presentation.h"
#include "EffectV2_Runtime.h"
#include "Loading_EffectCatalog.h"
#include "PlayerSkillCatalog.h"
#include "ItemCatalog.h"
#include "HonorTitleCatalog.h"
#include "SoundCueCatalog.h"
#include "EstherActionSoundCueDocument.h"
#include "UISoundPlayer.h"
#include "Loading_UI.h"
#include "Effect_Object.h"
#include "SkillGroundTargetPreview.h"
#include "ClickMoveEffect.h"
#include "Shader.h"
#include "VIBuffer_Rect.h"
#include "Engine_VertexTypes.h"

#include <objbase.h>

NS_BEGIN(Client)

// Create가 빈 소유자를 만든다. 실패할 수 있는 장치·레벨 준비는 Initialize에서 시작한다.
CMainApp::CMainApp() = default;

// wWinMain의 지역 unique_ptr 또는 초기화 도중의 임시 소유자가 사라지면 이 경로로 정리한다.
CMainApp::~CMainApp()
{
	Free();
}

// 전환을 먼저 적용해야 입력과 수신 패킷이 같은 레벨의 프레임에 반영된다.
void CMainApp::Update(const f32_t fTimeDelta)
{
	m_pLevels->Update_LevelTransition(*m_pFrameHost);
	Update_Input(fTimeDelta);
	Update_Network();

	// 방금 받은 레이드 요청을 반영한 뒤 엔진이 객체와 현재 레벨을 한 번씩 갱신한다.
	auto& Scene = CScenePresentation::Get();
	Scene.Update_RaidRequests();
	m_pFrameHost->Update_RaidPreparation();

	{
		// Engine::CProfilerScope phase(CGameInstance::Get().Get_Profiler(), "MainApp.Engine.Update");
		CGameInstance::Get().Update_Engine(fTimeDelta);
	}

	// 월드 연출과 도구가 같은 시점을 사용한 뒤 최종 카메라로 HUD를 투영한다.
	Scene.Update_World(fTimeDelta, m_pDevice, m_pContext, m_pLevels->Presentation(), m_pFrameHost->ScenePreviewTools());
	m_pFrameHost->Update_PublishJobs();
	m_pFrameHost->Update_AuthoringPreviews(fTimeDelta);
	m_pLevels->Presentation().Update_Presentation(fTimeDelta);
}

// Client.cpp의 wWinMain이 Update 다음에 호출한다. 중간 단계가 실패해도 Render_End가 입력 점유를 정리하고 그 실패를 반환한다.
HRESULT CMainApp::Render()
{
	HRESULT hrResult = Render_Begin();

	// 판단 1. hrResult의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 result에 Render_Level() 값을 저장한다.
	if (SUCCEEDED(hrResult))
	{
		hrResult = Render_Level();
	}

	if (SUCCEEDED(hrResult))
	{
		m_pFrameHost->Render();
		Render_UI();
	}

	return Render_End(hrResult);
}

void CMainApp::Update_Input(const f32_t fTimeDelta)
{
	// Engine::CProfilerScope phase(CGameInstance::Get().Get_Profiler(), "MainApp.InputAndUI.Update");
	auto& Game = CGameInstance::Get();

	auto& Profiles = m_pLevels->Presentation().Profiles;
	auto& UI = CClientUIManager::Get();

	auto& Scene = CScenePresentation::Get();

	if (CLevel_CharacterSelect::Get_Active() || Scene.Has_CustomizingProfileOverride())
	{
		Scene.Update_CustomizingSceneProfile(Profiles);
	}

	// Update_Engine은 여기서 준비한 장치 상태를 다시 읽지 않는다.
	Game.Begin_InputFrame();
	UI.Begin_InputFrame();
	m_pFrameHost->Update_FrameShortcuts();
	UI.Update_ProductInput(fTimeDelta, Profiles);

	const auto Captured = m_pFrameHost->Update_FrameInput(fTimeDelta);

	const auto& Input = CUIInputRouter::Get();
	// 닉네임·컷신·제품 UI 클릭은 F1 창이 없는 런타임에서도 gameplay 명령에 도달하지 않아야 한다.
	Game.SetInputBlocked(
		Captured.keyboard || Input.Is_TextInputActive() || Input.Is_CinematicSuppressed(),
		Captured.mouse || Input.Is_MouseClaimedThisFrame() || Input.Was_MouseClaimedLastFrame());
	Game.SetMouseButtonBlocked(DIM::LB, Captured.leftButton);
	Game.SetMouseButtonBlocked(DIM::RB, Captured.rightButton);
}

void CMainApp::Update_Network()
{
	auto& Network = CNetworkManager::Get();

	// 판단 1. 수신 스레드가 이미 멈췄어도 열린 소켓의 마지막 패킷·실패 처리는 이 프레임에서 끝낸다.
	if (!Network.Has_ServerSocket())
	{
		return;
	}

	// Engine::CProfilerScope phase(CGameInstance::Get().Get_Profiler(), "Network.DrainAndDispatch");
	Network.Update();
}

HRESULT CMainApp::Render_Begin()
{
	CClientUIManager::Get().Sync_CinematicUI();
	float4_t vClearColor = {0.008f, 0.012f, 0.025f, 1.f};
	HRESULT hrResult;
	{
		// Engine::CProfilerScope cpu(CGameInstance::Get().Get_Profiler(), "Render.BeginFrame");
		// Engine::CProfilerGpuScope gpu(CGameInstance::Get().Get_Profiler(), "Render.BeginFrame");
		hrResult = CGameInstance::Get().Render_Begin(&vClearColor);
	}

	if (FAILED(hrResult))
	{
		RecordRenderFailure("begin-frame", hrResult, m_pDevice.Get());
		m_pFrameHost->Cancel_ImGuiFrame();
	}

	return hrResult;
}

HRESULT CMainApp::Render_Level()
{
	CClientUIManager::Get().Submit_Portraits(m_pDevice, m_pContext);
	CScenePresentation::Get().Submit_World(m_pLevels->Presentation().Profiles);
	HRESULT hrResult;
	{
		// Engine::CProfilerScope phase(CGameInstance::Get().Get_Profiler(), "Render.World");
		CUITextOcclusion::Get().Apply(UI_TEXT_LAYER::WORLD);
		hrResult = CGameInstance::Get().Render(CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::BERN));
	}

	if (FAILED(hrResult))
	{
		RecordRenderFailure("world", hrResult, m_pDevice.Get());
		m_pFrameHost->Cancel_ImGuiFrame();
	}

	return hrResult;
}

void CMainApp::Render_UI()
{
	// 보스 popup 모델은 sprite 위, 해당 popup의 텍스트 아래에 그린다.
	auto& UI = CClientUIManager::Get();
	UI.Render_BossShowcase(m_pDevice, m_pContext);
	UI.Render_ProductText(m_pLevels->Presentation().Find_RaidPlayer());
}

HRESULT CMainApp::Render_End(HRESULT hrFrameResult)
{
	// Render_Begin이나 Render_Level이 실패해 UI 제출을 건너뛴 프레임에도 입력 점유와 텍스트 클립을 정리한다.
	CUIInputRouter::Get().End_Frame();

	if (FAILED(hrFrameResult))
	{
		return hrFrameResult;
	}

	// 메인 swapchain에 제출한 뒤에만 분리된 도구 창을 표시한다.
	const HRESULT hrResult = CGameInstance::Get().Render_End();

	// 판단 1. hrResult의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 m_pFrameHost->Present_ImGuiWindows을 호출한다.
	if (SUCCEEDED(hrResult))
	{
		m_pFrameHost->Present_ImGuiWindows();
	}

	return hrResult;
}

// MainApp의 제품 연출·네트워크·도구를 먼저 멈추고 GameInstance에 엔진 종료를 요청한다.
// Level 종료가 Loading worker를 합류시킨 뒤에야 worker가 참조하던 effect 준비 cache를 해제한다.
void CMainApp::Free()
{
	// 먼저 소유권을 옮겨 중복 종료를 막고, 마지막 도구가 차용을 끝낼 때까지 자원을 살려 둔다.
	auto pLevels = std::move(m_pLevels);

	if (pLevels)
	{
		CClientUIManager::Get().Disable_RaidWindowProjection();
		m_pFrameHost->Deactivate_Authoring();
		pLevels->Presentation().Release_RaidPlayer();
		// 저장 외형 적용기가 보관한 장치·장비 service 참조는 엔진이 살아 있을 때 해제한다.
		CCustomizingView::Release_SavedLookCache();
		// 표시 객체는 Object_Manager가 살아 있을 때 제거한다. 준비 cache의 COM 참조는 Loading worker가 끝나는 Release_Engine 이후까지 유지한다.
		CEffectPresentationService::Clear_All();
		CNetworkManager::Get().Shutdown();
		CGameInstance::Get().Stop_LoopingSound();
		CGameInstance::Get().SetInputBlocked(false, false);
		// 엔진과 profile service가 살아 있을 때 capture를 취소하고 세션이 소유한 설정을 복원한다.
		// 숨겨진 Release 비교 측정도 같은 종료 경로로 정리한다.
		m_pFrameHost->Release_AuthoringTools();
		m_pFrameHost->Release_ToolWindows();
		CScenePresentation::Get().Shutdown();
		CClientUIManager::Get().Shutdown();
		CLevelTransitionService::Reset_CharacterReturnWait();
		m_pFrameHost->Shutdown_ImGui();
	}

	// 판단 1. 장치가 생성된 뒤 표시 설정이나 도구 준비에 실패해도 같은 순서로 엔진을 해제한다.
	if (m_pDevice)
	{
		CClientWindowDisplay::Shutdown();
		CGameInstance::Get().Release_Engine();
	}

	if (pLevels)
	{
		// Loading이 선택 창을 차용한다. Level과 worker가 종료된 뒤에만 복귀 stage와 창을 놓는다.
		CClientUIManager::Get().Release_LobbyScreensAfterEngine();
		CEffectPresentationService::Release_PreparedResources();
		CEffectV2Runtime::Release_Resources();
		CEffectCatalog::Clear();
		CClientUIManager::Get().Release_PlayerWindowsAfterEngine();
		// worker·창이 모두 해제된 마지막 단계에서만 다음 앱이 도구를 바인딩할 수 있다.
		m_pFrameHost.reset();
		pLevels.reset();
	}

	m_pContext.Reset();
	m_pDevice.Reset();

	// 판단 2. 마지막 장치·도구 참조까지 놓은 뒤 초기화에 성공한 호출과 같은 스레드에서 짝을 맞춘다.
	if (m_bOwnsComInitialization)
	{
		m_bOwnsComInitialization = false;
		CoUninitialize();
	}
}

// Create가 장치와 제품 도메인을 준비한 뒤 Lobby용 Loading을 연다.
// 필수 단계의 실패는 Create의 소멸 경로에서 정리한다.
HRESULT CMainApp::Initialize(CLIENT_FRAME_HOST_FACTORY pCreateHost)
{
	// 판단 1. 호스트 팩터리가 없으면 실행 모드를 선택할 수 없다. 이미 레벨 매니저가 있으면 그 매니저를 빌린 기존 호스트를 보호하기 위해 재초기화를 거절한다.
	if (!pCreateHost || m_pLevels)
	{
		MSG_BOX("CMainApp::Initialize - Invalid frame host or repeated initialization.");
		return E_FAIL;
	}

	// 판단 2. 레벨 매니저와 호스트는 같은 D3D 장치·컨텍스트를 빌린다. 장치 준비가 실패하면 둘을 생성하기 전에 오류를 돌려준다.
	if (FAILED(Ready_DeviceAndSettings()))
	{
		MSG_BOX("CMainApp::Initialize - Failed to prepare the device and settings.");
		return E_FAIL;
	}

	// 호스트가 레벨 매니저를 빌린다. 둘이 모두 준비된 뒤 MainApp에 넘긴다.
	auto pLevels = make_unique<CClientLevel_Manager>(m_pDevice, m_pContext);
	auto pHost = pCreateHost(m_pDevice, m_pContext, *pLevels);

	// 판단 3. 호스트가 레벨 매니저를 참조하므로 두 객체의 생성이 모두 끝난 뒤에만 MainApp으로 소유권을 옮긴다. 실패하면 지역 포인터가 매니저를 정리한다.
	if (!pHost)
	{
		MSG_BOX("CMainApp::Initialize - Failed to create the frame host.");
		return E_FAIL;
	}

	m_pFrameHost = move(pHost);
	m_pLevels = move(pLevels);

	// 판단 4. 레벨별 표현을 준비할 수 없으면 이후 초기화에서 그 표현 자원을 사용할 수 없다. 로비 로딩을 열기 전에 중단한다.
	if (FAILED(m_pLevels->Presentation().Initialize()))
	{
		MSG_BOX("CMainApp::Initialize - Failed to prepare level presentation.");
		return E_FAIL;
	}

	// 서버 연결은 로비에서 요청한다. 여기서는 Winsock만 준비한다.
	auto& Network = CNetworkManager::Get();

	// 판단 5. 접속은 로비에서 시작하지만 소켓 사용 준비는 이 단계의 선행 조건이다. Winsock 준비 실패를 로비에서 다시 발견하지 않도록 여기서 반환한다.
	if (!Network.Initialize())
	{
		MSG_BOX("CMainApp::Initialize - Failed to initialize Winsock.");
		return E_FAIL;
	}

	// 판단 6. 선택한 실행 호스트가 자기 환경을 준비한 뒤에야 그 호스트에서 프레임을 진행할 수 있다.
	if (FAILED(m_pFrameHost->Initialize_Host()))
	{
		MSG_BOX("CMainApp::Initialize - Failed to initialize the frame host.");
		return E_FAIL;
	}

	// 판단 7. 로딩 화면도 등록한 UI 글꼴을 사용한다. 글꼴 등록에 실패한 상태에서는 첫 레벨을 열지 않는다.
	if (FAILED(UILabelFont::Register_Fonts()))
	{
		MSG_BOX("CMainApp::Initialize - Failed to register UI fonts.");
		return E_FAIL;
	}

	// 판단 8. 레벨 교체 후에도 쓸 원형을 STATIC에 먼저 등록한다. 등록이 끝나야 로딩 화면과 게임 객체가 해당 태그로 복제할 수 있다.
	if (FAILED(Ready_Prototype_For_Static()))
	{
		MSG_BOX("CMainApp::Initialize - Failed to register STATIC prototypes.");
		return E_FAIL;
	}

	// 판단 9. 첫 레벨이 카탈로그 정의를 조회하므로 필수 목록을 준비한 뒤 제품 창과 로딩 레벨을 연다.
	if (FAILED(Ready_Catalogs()))
	{
		MSG_BOX("CMainApp::Initialize - Failed to load the required catalog.");
		return E_FAIL;
	}

	CClientUIManager::Get().Initialize_ProductWindows(m_pDevice, m_pContext);

	// 판단 10. 지금까지 준비한 실행 환경에서 로비행 로딩 요청까지 받아야 생성 성공을 호출자에게 돌려줄 수 있다.
	if (FAILED(Ready_Level(LEVEL::LOBBY)))
	{
		MSG_BOX("CMainApp::Initialize - Failed to open the Lobby loading level.");
		return E_FAIL;
	}

	return S_OK;
}

// Initialize가 도구와 제품 UI를 만들기 전에 호출한다. 실제 창 크기로 엔진과 D3D 장치를 준비한다.
HRESULT CMainApp::Ready_DeviceAndSettings()
{
	// WIC가 사용할 메인 스레드의 COM을 준비한다. 다른 아파트 방식이 이미 활성화되어 있으면 그 상태를 빌린다.
	const HRESULT hrApartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

	// 판단 1. COM이 이미 다른 아파트 방식으로 열린 경우에는 기존 초기화를 빌린다. 그 밖의 실패는 HRESULT를 그대로 돌려주며 이 호출이 획득한 COM 초기화만 종료 때
	// 해제한다.
	if (FAILED(hrApartment) && hrApartment != RPC_E_CHANGED_MODE)
	{
		return hrApartment;
	}

	m_bOwnsComInitialization = SUCCEEDED(hrApartment);

	// Client.cpp가 만든 주 창의 핸들과 현재 클라이언트 영역의 픽셀 크기를 ENGINE_DESC에 담는다.
	// GameInstance가 이 값으로 장치·입력·Level별 관리 공간을 준비한다.
	ENGINE_DESC EngineDesc{};
	EngineDesc.hInstance = g_hInst;
	EngineDesc.hWnd = g_hWnd;
	EngineDesc.eWinMode = WINMODE::WIN;
	EngineDesc.iNumLevels = ETOUI(LEVEL::END);
	RECT PhysicalClient{};

	// 판단 2. 스왑 체인의 초기 크기에는 실제 클라이언트 영역의 픽셀 수가 필요하다. 영역을 읽지 못하거나 폭·높이가 0이면 장치 생성을 시작하지 않는다.
	if (!GetClientRect(g_hWnd, &PhysicalClient) || PhysicalClient.right <= 0 || PhysicalClient.bottom <= 0)
	{
		return E_FAIL;
	}

	EngineDesc.iWinSizeX = PhysicalClient.right;
	EngineDesc.iWinSizeY = PhysicalClient.bottom;

	// Get()으로 찾은 GameInstance의 Initialize_Engine이 장치와 Graphic_Device·Renderer·Object/Level/Prototype_Manager 등을 만들고 보유한다.
	// 반환받은 장치·context의 COM 참조는 MainApp의 UI·도구 생성에도 공유한다.
	HRESULT hrStartupResult = CGameInstance::Get().Initialize_Engine(EngineDesc, m_pDevice, m_pContext);

	// 판단 3. GameInstance가 장치 초기화 오류를 반환하면 표시 설정 콜백을 설치할 수 없다. 원래 HRESULT를 호출자에게 전달한다.
	if (FAILED(hrStartupResult))
	{
		return hrStartupResult;
	}

	// 장치가 준비되면 표시 설정 변경을 창과 swap chain에 적용할 콜백을 등록한다.
	string strDisplayStatus;

	// 판단 4. 표시 설정 콜백은 이미 연결된 창과 스왑 체인을 사용한다. 연결이 성공한 뒤에만 사용자 설정에 콜백을 등록한다.
	if (!CClientWindowDisplay::Attach_Engine(strDisplayStatus))
	{
		return E_FAIL;
	}

	CUserSettings::Get().Set_DisplayApplyCallback(CClientWindowDisplay::Apply);
	// 창 생성 전에 읽은 사용자 설정의 오디오 적용은 엔진 시작 뒤 수행한다.
	CUserSettings::Get().Initialize();

	return S_OK;
}

// 첫 Loading과 게임 객체가 같은 태그로 shader·quad·원형을 복제한다. 등록 실패 시 앱 종료가 STATIC 저장소를 정리한다.
HRESULT CMainApp::Ready_Prototype_For_Static()
{
	// 판단 1. Prototype_Component_Shader_VtxTex은 이후 Clone이 찾는 등록 키다. 등록 실패를 준비 단계에서 반환한다.
	// 실패 조건 1. STATIC 원형은 뒤 레벨들이 참조한다. 각 등록 결과를 그 자리에서 검사해 실패한 태그에서 멈춘다.
	// 실패 조건 2. 앞에서 등록한 원형까지 취소하는 묶음 API가 아니므로 이후 등록을 진행하지 않는다.
	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				ETOUI(LEVEL::STATIC),
				CSkillGroundTargetPreview::SHADER_TAG,
				CShader::Create(
					m_pDevice,
					m_pContext,
					TEXT("../Bin/ShaderFiles/Shader_VtxSkillGroundTargetPreview.hlsl"),
					VTXTEX::Elements,
					VTXTEX::iNumElements))) ||
		FAILED(
			CGameInstance::Get().Add_Prototype(
				ETOUI(LEVEL::STATIC),
				TEXT("Prototype_Component_Shader_VtxTex"),
				CShader::Create(
					m_pDevice,
					m_pContext,
					TEXT("../Bin/ShaderFiles/Shader_VtxTex.hlsl"),
					VTXTEX::Elements,
					VTXTEX::iNumElements))) ||
		FAILED(
			CGameInstance::Get().Add_Prototype(
				ETOUI(LEVEL::STATIC),
				TEXT("Prototype_Component_VIBuffer_Rect"),
				CVIBuffer_Rect::Create(m_pDevice, m_pContext))))
	{
		return E_FAIL;
	}

	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				ETOUI(LEVEL::STATIC),
				TEXT("Prototype_GameObject_EffectObject"),
				CEffectObject::Create(m_pDevice, m_pContext))))
	{
		return E_FAIL;
	}

	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				ETOUI(LEVEL::STATIC),
				CSkillGroundTargetPreview::PROTOTYPE_TAG,
				CSkillGroundTargetPreview::Create(m_pDevice, m_pContext))))
	{
		return E_FAIL;
	}

	if (FAILED(
			CGameInstance::Get().Add_Prototype(
				ETOUI(LEVEL::STATIC),
				CClickMoveEffect::PROTOTYPE_TAG,
				CClickMoveEffect::Create(m_pDevice, m_pContext))))
	{
		return E_FAIL;
	}

	// UI가 복제할 스프라이트와 텍스처는 첫 로딩 화면을 열기 전에 등록한다.
	return CLoading_UI::Ready_Prototypes(m_pDevice, m_pContext);
}

// Loader가 사용할 정의는 worker 시작 전에 읽는다.
HRESULT CMainApp::Ready_Catalogs()
{
	// 판단 1. 선택 자료의 부재는 해당 기능에서 처리한다.
	string strStatus;

	if (!CEffectCatalog::Load(strStatus))
	{
		return E_FAIL;
	}

	// 선택 자료가 없으면 각 도메인의 빈 목록이나 기본 표시를 사용한다.
	if (CPlayerSkillCatalog::Get_Skills().empty())
	{
		CPlayerSkillCatalog::Load(strStatus);
	}

	CItemCatalog::Load(strStatus);
	CHonorTitleCatalog::Load(strStatus);
	CSoundCueCatalog::Load(strStatus);
	CEstherActionSoundCueDocument::Load(strStatus);
	Prepare_UISounds();

	return S_OK;
}

// 레벨 매니저가 Loading 슬롯과 표시 프로필을 함께 교체한다.
HRESULT CMainApp::Ready_Level(LEVEL eStartLevelID)
{
	return m_pLevels->Enter_LoadingLevel(eStartLevelID);
}

// 초기화를 마친 앱만 프레임 루프에 넘긴다. 실패하면 지역 소유자가 부분 생성 자원을 해제한다.
unique_ptr<CMainApp> CMainApp::Create(CLIENT_FRAME_HOST_FACTORY pCreateHost)
{
	CScopedEngineMessages StartupMessages;
	auto pInstance = unique_ptr<CMainApp>(new CMainApp());

	// 판단 1. 초기화가 끝나기 전까지는 지역 unique_ptr가 앱을 소유한다. 실패하면 준비된 자원까지 소멸 경로로 보내고 호출자에게 빈 포인터를 돌려준다.
	if (FAILED(pInstance->Initialize(pCreateHost)))
	{
		StartupMessages.Show_Last();
		return nullptr;
	}

	return pInstance;
}

NS_END
