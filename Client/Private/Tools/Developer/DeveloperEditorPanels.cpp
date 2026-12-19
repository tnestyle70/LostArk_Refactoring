#include "Client_Defines.h"
#include "DeveloperEditorPanels.h"
#include "GameInstance.h"
#include "GuideAITool.h"
#include "MaharakaAITool.h"
#include "ProjectDataRoot.h"
#include "NetworkManager.h"
#include "NetworkPlayerCommandSink.h"
#ifdef _DEBUG
#include "EquipmentAuthoringTool.h"
#include "HUDLayoutTool.h"
#include "LevelNavigationDebug.h"
#include "MapEditorWorkspaceService.h"
#include "Profiler.h"
#endif

NS_BEGIN(Client)
// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
void CDeveloperEditorPanels::Open_Guide()
{
	// 판단 1. 안내 AI 도구가 없으면 생성한 다음 편집 창을 연다.
	if (!m_Guide)
	{
		m_Guide = std::make_unique<CGuideAITool>();
	}

	m_Guide->Open();
}

// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
// 마하라카 편집기를 준비하고 현재 서버 연결·레벨 상태에 따라 활성 여부를 맞춘 뒤 창을 연다.
void CDeveloperEditorPanels::Open_Maharaka()
{
	Ensure_Maharaka();
	m_Maharaka->Set_Active(Is_ConnectedMaharaka());
	m_Maharaka->Open(CProjectDataRoot::Resolve(L"AI/MaharakaWaterpangAI.json"));
}

// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
void CDeveloperEditorPanels::Prepare_Colosseum()
{
	// 콜로세움은 같은 명령 sink를 차용하지만 마하라카 도구 창을 열지는 않는다.
	Ensure_Maharaka();
}

// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_AI
// 가이드 AI 문서의 진행 상태를 갱신하고 마하라카 편집기에는 현재 월드·연결 여부를 반영한 뒤 프레임 처리를 진행한다.
void CDeveloperEditorPanels::Update_AI()
{
	if (m_Guide)
	{
		m_Guide->Update();
	}

	if (m_Maharaka)
	{
		m_Maharaka->Set_Active(Is_ConnectedMaharaka());
		m_Maharaka->Update();
	}
}

// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Deactivate_Authoring
// m_Guide, m_Maharaka의 참조를 해제한다.
void CDeveloperEditorPanels::Release_AI()
{
	m_Guide.reset();
	m_Maharaka.reset();
}

// 대표 호출 위치 · CDeveloperEditorPanels::Update_AI
// 현재 레벨이 마하라카이고 서버 연결도 살아 있는지 확인해 서버 월드 편집 기능을 사용할 수 있는지 판단한다.
bool CDeveloperEditorPanels::Is_ConnectedMaharaka()
{
	return static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID()) == LEVEL::MAHARAKA &&
		   CNetworkManager::Get().Is_Connected();
}

// 대표 호출 위치 · CDeveloperEditorPanels::Open_Maharaka
void CDeveloperEditorPanels::Ensure_Maharaka()
{
	// 판단 1. m_Maharaka가 비어 있을 때만 CMaharakaAITool를 만들어 단독 소유한다.
	if (!m_Maharaka)
	{
		m_Maharaka = std::make_unique<CMaharakaAITool>(std::make_shared<CNetworkPlayerCommandSink>());
	}
}

NS_END

#ifdef _DEBUG
// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Ready_DebugTools
void CDeveloperEditorPanels::Ensure_HUDLayout(ID3D11Device* device, ID3D11DeviceContext* context)
{
	// 판단 1. m_HUDLayout가 비어 있을 때만 CHUDLayoutTool를 만들어 단독 소유한다.
	if (!m_HUDLayout)
	{
		m_HUDLayout = std::make_unique<CHUDLayoutTool>(device, context);
	}
}

// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ProductOverlays
// 입력 classId를 m_HUDLayout->Render_RuntimePreview에 전달한다.
void CDeveloperEditorPanels::Render_HUDPreview(const string& classId)
{
	if (m_HUDLayout)
	{
		m_HUDLayout->Render_RuntimePreview(classId);
	}
}

// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_RenderingAndLayout
// HUD 배치 도구가 준비돼 있으면 focus 콜백을 실행한 후 해당 도구 창을 그린다.
void CDeveloperEditorPanels::Render_HUDLayout(const function<void()>& focus)
{
	// 판단 1. m_HUDLayout의 멤버 Render에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_HUDLayout)
	{
		return;
	}

	focus();
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.HUDLayout.Build");
	m_HUDLayout->Render();
}

// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ProductOverlays
void CDeveloperEditorPanels::Render_NavigationOverlay()
{
	if (!m_Navigation)
	{
		m_Navigation = std::make_unique<CLevelNavigationDebug>();
	}

	// 판단 1. MapTool이 Area를 소유할 때는 현재 Level의 navigation과 다시 동기화하지 않는다.
	m_Navigation->Sync_Level(
		CMapEditorWorkspaceService::Is_Active() ? LEVEL::END
												: static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID()));
	m_Navigation->Render_Overlay();
}

// 호출 위치 · LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls
// 내비게이션 도구가 존재할 때 해당 도구의 편집 컨트롤을 그린다.
void CDeveloperEditorPanels::Render_NavigationControls()
{
	if (m_Navigation)
	{
		m_Navigation->Render_Controls();
	}
}

// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
void CDeveloperEditorPanels::Ensure_Equipment(
	ID3D11Device* device, ID3D11DeviceContext* context, const shared_ptr<CCharacterPreviewPanel>& preview)
{
	// 판단 1. m_Equipment가 비어 있을 때만 CEquipmentAuthoringTool를 만들어 단독 소유한다.
	if (!m_Equipment)
	{
		m_Equipment = std::make_unique<CEquipmentAuthoringTool>(device, context, preview);
	}
}

// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_DebugInspectors
// 장비 편집 창에 포커스를 적용한 뒤 ownsInput 콜백 결과로 이번 프레임의 입력 소유 여부를 전달한다.
void CDeveloperEditorPanels::Render_Equipment(const function<void()>& focus, const function<bool()>& ownsInput)
{
	// 판단 1. m_Equipment의 멤버 Render에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Equipment)
	{
		return;
	}

	focus();
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Equipment.Build");
	m_Equipment->Render(ownsInput());
}
#endif

NS_BEGIN(Client)
// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Sync_ActiveLevel
// m_Equipment에 On_LevelChanged를 호출해 레벨 전환을 통지한다.
void CDeveloperEditorPanels::On_LevelChanged()
{
#ifdef _DEBUG
	if (m_Equipment)
	{
		m_Equipment->On_LevelChanged();
	}
#endif
}

// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
void CDeveloperEditorPanels::Release_Equipment()
{
#ifdef _DEBUG
	m_Equipment.reset();
#endif
}

// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
// m_HUDLayout, m_Navigation의 참조를 해제한다.
void CDeveloperEditorPanels::Release_HUDLayoutAndNavigation()
{
#ifdef _DEBUG
	m_HUDLayout.reset();
	m_Navigation.reset();
#endif
}
// CDeveloperEditorPanels의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
CDeveloperEditorPanels::CDeveloperEditorPanels() = default;
CDeveloperEditorPanels::~CDeveloperEditorPanels() = default;
NS_END
