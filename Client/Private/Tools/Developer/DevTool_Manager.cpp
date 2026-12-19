#include "DevTool_Manager.h"
#include "ClientDeveloperTools.h"
#include "ClientLevel_Manager.h"
#include "ClientPresentationResources.h"
#include "KoukuRaidPlaybackSession.h"
#include "Level.h"
#include "ILevelScenePresentation.h"
#include "GameInstance.h"
#include "RenderingWorkbench.h"
#include "../Sequencer/SequenceViewerPanel.h"
#include "KoukuSaydonPatternTestService.h"
#include "WorldLevelTool.h"
#include "WorldSceneTool.h"
#include "WorldObjectTool.h"
#include "KoukuSaydonActionWorkbench.h"
#include "Effect_Tool.h"
#include "Effect_Tool_V2.h"
#include "ImGuiLayer.h"
#include "VehicleDebugPanel.h"
#include "ProfilerTool.h"

using namespace Client;

// 생성 인자 device로 m_pDevice를 초기화한다. 이후 메서드는 이 멤버를 통해 대상에 접근한다.
// 생성 위치 · CMainApp::Initialize(MainApp.cpp)에서 이 형식의 소유 객체를 생성한다.
CDevTool_Manager::CDevTool_Manager(
	const ComPtr<ID3D11Device>& device,
	const ComPtr<ID3D11DeviceContext>& context,
	CClientPresentationResources& resources,
	const CLIENT_FRAME_STATE& frame)
	: m_pDevice(device), m_pContext(context), m_Presentation(resources), m_Frame(frame),
	  m_pKoukuRaidPlayback(
		  std::make_unique<CKoukuRaidPlaybackSession>(
			  // 두 알림은 매니저가 소유한 재생 세션에만 보관된다. 세션 종료 때 함께 해제된다.
			  [this]()
			  {
				  On_RaidPreviewStopped();
			  },
			  [this]()
			  {
				  On_RaidProfileChanged();
			  })),
	  m_pRenderingWorkbench(
		  std::make_unique<CRenderingWorkbench>(
			  m_Presentation.Profiles, m_Presentation.Lights, m_Presentation.ProfileStatus)),
	  m_ValtanCompletePlay(m_ActionWorkbenches, m_ToolWorkspace, m_AuthoringPreview),
	  m_KoukuCompletePlay(m_ActionWorkbenches, *m_pKoukuRaidPlayback, resources),
	  m_pSequenceViewer(std::make_unique<CSequenceViewerPanel>(*this, m_SequencePlayback, m_ActionWorkbenches))
{
}

// MainApp은 이 팩토리에서 준비한 편집 호스트만 바인딩한다.
unique_ptr<IClientFrameHost> Client::Create_EditorFrameHost(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context, CClientLevel_Manager& levels)
{
	// 판단 1. 실패하면 기존 호스트를 보존한다.
	auto host = std::make_unique<CDevTool_Manager>(
		device,
		context,
		levels.Presentation(),
		levels.Presentation().Get_FrameState());
#ifdef _DEBUG
	if (!CClientDeveloperTools::Get().Bind_Authoring(*host, host.get()))
#else
	if (!CClientDeveloperTools::Get().Bind_Authoring(*host, nullptr))
#endif
		return {};
	return host;
}

// 레이드 미리보기가 멈추면 활성 조합 미리보기를 중단하고 시퀀스에 남은 도착 기록을 비운다.
void CDevTool_Manager::On_RaidPreviewStopped()
{
	Stop_ActiveCompositionPreview();
	m_SequencePlayback.Clear_Arrivals();
}

// arena->Update_GateSceneProfile에 m_Presentation.Profiles, m_Presentation.ProfileStatus를 인자로 전달한다.
void CDevTool_Manager::On_RaidProfileChanged()
{
	if (auto* arena = dynamic_cast<ILevelRaidPresentation*>(CGameInstance::Get().Get_CurrentLevel()))
	{
		arena->Update_GateSceneProfile(m_Presentation.Profiles, m_Presentation.ProfileStatus);
	}
}

// Stop_CompositionPreview에 m_AuthoringPreview.Get_Owner()를 인자로 전달한다.
void CDevTool_Manager::Prepare_LevelTransition()
{
	// 판단 1. 도구가 있는 경우에만 이전 레벨에 묶인 상태를 정리한다. 레벨 전환 때문에 사용하지 않던 편집기를 새로 만들지 않는다.
	if (m_ToolWorkspace.Find_Effect())
	{
		m_ToolWorkspace.Find_Effect()->Deactivate_AuthoringWorkspace();
	}

	if (m_ToolWorkspace.Find_EffectV2())
	{
		m_ToolWorkspace.Find_EffectV2()->Deactivate();
	}

	if (m_pWorldObjectTool)
	{
		m_pWorldObjectTool->Deactivate();
	}

	Stop_CompositionPreview(m_AuthoringPreview.Get_Owner());
	m_WorldObjectCatalogSource.Invalidate();
}

// 도구 작업공간이 이전 레벨에 연결한 참조를 해제하게 한다.
void CDevTool_Manager::Release_PreviousLevelBindings()
{
	m_ToolWorkspace.Release_PreviousLevelBindings();
}

// 작업공간을 현재 레벨에 다시 맞추고 액션·편집 패널에 전환을 알린다. 이전 레벨에서 진행하던 쿠크 서버 오디션 상태를 지운다.
void CDevTool_Manager::Sync_ActiveLevel()
{
	m_ToolWorkspace.Sync_ActiveLevel();
	m_ActionWorkbenches.On_LevelChanged();

	m_Editors.On_LevelChanged();
}

void CDevTool_Manager::Deactivate_Authoring()
{
	// 판단 1. m_pWorldObjectTool에 보관한 참조를 해제한다. Stop_CompositionPreview에 m_AuthoringPreview.Get_Owner()를 인자로 전달한다.
	CClientDeveloperTools::Get().Deactivate_Commands();

	if (m_ToolWorkspace.Find_Effect())
	{
		m_ToolWorkspace.Find_Effect()->Deactivate_AuthoringWorkspace();
		m_ToolWorkspace.Find_Effect()->Set_AuthoringPlayer(nullptr);
	}

	if (m_pWorldObjectTool)
	{
		m_pWorldObjectTool->Deactivate();
	}

	Stop_CompositionPreview(m_AuthoringPreview.Get_Owner());
	m_pWorldObjectTool.reset();

	if (m_ToolWorkspace.Find_EffectV2())
	{
		m_ToolWorkspace.Find_EffectV2()->Deactivate();
	}
#ifdef _DEBUG
	m_pWorldLevelPendingMapRequest.reset();
	m_WorldPicking.m_pMapEffectPlacementRequest.reset();
	m_pWorldSceneTool.reset();
	m_pWorldLevelTool.reset();
#endif
	m_Editors.Release_AI();

	if (m_ToolWorkspace.Find_EffectV2())
	{
		m_ToolWorkspace.Find_EffectV2()->Set_AuthoringPlayer(nullptr);
	}
}

// 워크벤치를 종료한 뒤 미리보기 카메라·시퀀서·보스 세션과 저작 도구를 의존 순서대로 해제한다.
void CDevTool_Manager::Release_AuthoringTools()
{
	m_pRenderingWorkbench->Shutdown();

	m_AuthoringPreview.Release_RecoveryCamera();
	m_ActionWorkbenches.Release_SequencerAndBossPreviews();
	m_ToolWorkspace.Release_Animation();
	m_ActionWorkbenches.Release_Character();
	m_ToolWorkspace.Release_Effects();
	m_Editors.Release_Equipment();
	m_ToolWorkspace.Release_CharacterPreview();
	m_Editors.Release_HUDLayoutAndNavigation();
	m_ToolWorkspace.Release_CameraAndMap();

	m_ActionWorkbenches.Release_KoukuPattern();
	m_ActionWorkbenches.Release_BossTools();
}

// m_pImGuiLayer의 참조를 해제한다.
void CDevTool_Manager::Shutdown_ImGui()
{
	// 판단 1. m_pImGuiLayer의 참조를 얻은 경우에만 멤버 Shutdown에 접근한다.
	if (nullptr != m_pImGuiLayer)
	{
		m_pImGuiLayer->Shutdown();
	}

	m_pImGuiLayer.reset();
}

CDevTool_Manager::~CDevTool_Manager()
{
	CClientDeveloperTools::Get().Unbind_Authoring(*this);
}

HRESULT CDevTool_Manager::Initialize_Host()
{
	HRESULT result = Ready_ImGuiRuntime();
#ifdef _DEBUG
	// 판단 1. result의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 result에 Ready_DebugTools() 값을 저장한다.
	if (SUCCEEDED(result))
	{
		result = Ready_DebugTools();
	}
#endif
	return result;
}
