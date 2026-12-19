#include <WinSock2.h>
#include "Client_StdDefines.h"
#include "DevTool_Manager.h"
#include "ClientWindowDisplay.h"
#include "GameInstance.h"
#include "ImGuiLayer.h"
#include "imgui.h"
#include "UIInputRouter.h"
#ifdef _DEBUG
#include "Level_CharacterSelect.h"
#endif
#include "Effect_Tool.h"
#include "Effect_Tool_V2.h"
#include "MapTool.h"
#include "WorldSceneTool.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonBossTool.h"
#include "KoukuRaidPlaybackSession.h"
#include "RenderingWorkbench.h"

// 프레임의 AI 저작 패널 갱신을 편집기 모음에 전달한다.
void CDevTool_Manager::Update_AI()
{
	m_Editors.Update_AI();
}

HRESULT CDevTool_Manager::Ready_ImGuiRuntime()
{
	m_pImGuiLayer = make_unique<Engine::CImGuiLayer>();

	if (!m_pImGuiLayer->Initialize(g_hWnd, m_pDevice.Get(), m_pContext.Get()))
	{
		return E_FAIL;
	}

#ifndef _DEBUG
	// 판단 1. Release의 명시적으로 연 도구도 기존 Win32/DX11 viewport로 주 창 밖에 분리한다.
	// Release 창 위치·크기·도킹도 다음 실행에 복원하되 Debug의 저작 배치는 별도 파일로 보존한다.
	// 첫 NewFrame의 로드와 변경 후·종료 시 저장은 기존 ImGui context가 맡는다.
	ImGui::GetIO().IniFilename = "imgui.release.ini";
#endif
	return S_OK;
}

// 프레임마다 프로파일러 저장 상태부터 확인하고 현재 입력에 해당하는 개발 도구 단축키를 처리한다.
void CDevTool_Manager::Update_FrameShortcuts()
{
	Poll_ProfilerSave();

	if (Update_ProfilerShortcut(
			m_pDevice.Get(),
			CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow()),
			IsHubVisible() && IsWindowVisible(DEBUG_TOOL::PROFILER)))
	{
		Set_DebugToolVisible(DEBUG_TOOL::PROFILER, false);
	}

	Update_HubShortcut(CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow()));
}

FRAME_INPUT_CAPTURE CDevTool_Manager::Update_FrameInput(const f32_t fTimeDelta)
{
	// 판단 1. m_pImGuiLayer의 참조를 얻은 경우에만 멤버 BeginFrame에 접근한다.
	if (nullptr != m_pImGuiLayer)
	{
		m_pImGuiLayer->BeginFrame();
	}
#ifdef _DEBUG
	if (auto* selection = CLevel_CharacterSelect::Get_Active())
	{
		selection->Set_SelectionPanelVisible(m_pImGuiLayer && IsHubVisible());
	}
#endif

	// 두 Effect 도구의 배치 입력을 각각 갱신하고 Release에서도 소비한 클릭을 플레이어 명령에서 제외한다.
	auto* effect = m_ToolWorkspace.Find_Effect();
	const bool_t authoredEffectV1PlacementConsumed =
		effect && effect->Update_AuthoringPlacementInput(Has_EffectWorkspaceInput());
	auto* effectV2 = m_ToolWorkspace.Find_EffectV2();
	const bool_t authoredEffectV2PlacementConsumed =
		effectV2 &&
		effectV2->Update_AuthoringPlacementInput(
			IsHubVisible() && IsWindowVisible(DEBUG_TOOL::EFFECT_V2) && InputOwner() == DEBUG_TOOL::EFFECT_V2);
	const bool_t authoredEffectPlacementConsumed =
		authoredEffectV1PlacementConsumed || authoredEffectV2PlacementConsumed;
	const bool_t worldLevelPickConsumed = Update_WorldLevelPlacementPickInput();
#ifdef _DEBUG
	const bool_t mapToolOpen =
		IsHubVisible() && nullptr != m_ToolWorkspace.Find_Map() && m_ToolWorkspace.Find_Map()->IsOpen();
	const HWND foregroundWindow = GetForegroundWindow();
	const bool_t externalToolFocused = mapToolOpen && nullptr != foregroundWindow && foregroundWindow != g_hWnd &&
									   CClientWindowDisplay::IsWindowOwnedByCurrentProcess(foregroundWindow);

	// 각 picker를 OR의 단축 평가 전에 갱신해 다른 picker가 true여도 예약된 입력 처리를 생략하지 않는다.
	if (m_pWorldSceneTool)
	{
		m_pWorldSceneTool->Update(fTimeDelta, IsHubVisible() && IsWindowVisible(DEBUG_TOOL::WORLD_SCENE));
	}
	const bool_t worldMeshPickConsumed = Update_WorldMeshInspectionInput();
	const bool_t mapEffectPlacementConsumed = Update_MapEffectPlacementInput() || authoredEffectPlacementConsumed ||
											  worldLevelPickConsumed || worldMeshPickConsumed;
	const bool_t worldLeftMouseConsumed =
		mapEffectPlacementConsumed ||
		(nullptr != m_ToolWorkspace.Find_Map() && m_ToolWorkspace.Find_Map()->ConsumesWorldLeftMouse());
#else
	const bool_t mapEffectPlacementConsumed = authoredEffectPlacementConsumed || worldLevelPickConsumed;
	const HWND foregroundWindow = GetForegroundWindow();
	const bool_t externalToolFocused = IsHubVisible() && foregroundWindow && foregroundWindow != g_hWnd &&
									   CClientWindowDisplay::IsWindowOwnedByCurrentProcess(foregroundWindow);
	const bool_t worldLeftMouseConsumed = authoredEffectV1PlacementConsumed || worldLevelPickConsumed;
#endif

	// 편집 창과 WORLD 배치 도구가 소비한 입력만 돌려준다. 제품 UI 점유와 합치는 시점은 두 EXE가 같다.
	return {
		m_pImGuiLayer && (m_pImGuiLayer->WantsCaptureKeyboard() || externalToolFocused),
		m_pImGuiLayer && (m_pImGuiLayer->WantsCaptureMouse() || externalToolFocused),
		worldLeftMouseConsumed,
		mapEffectPlacementConsumed};
}

// 쿠크 완주 도구가 보유한 레이드 준비 작업을 한 프레임 진행한다.
void CDevTool_Manager::Update_RaidPreparation()
{
	m_KoukuCompletePlay.Update_Preparation();
}

// 쿠크 완주 세션의 관문 재생 진행 상태를 갱신한다.
void CDevTool_Manager::Update_KoukuGatePlayback()
{
	m_KoukuCompletePlay.Update_Gate();
}

// m_KoukuCompletePlay.Cancel에 "Returned to arena start after Server reset."를 인자로 전달한다.
void CDevTool_Manager::Reset_ArenaPlayback()
{
	m_KoukuCompletePlay.Cancel("Returned to arena start after Server reset.");
	Stop_CompositionPreview(DEBUG_TOOL::SEQUENCER);
}

// 입력 player를 m_ToolWorkspace.Set_AuthoringPlayer에 전달한다.
void CDevTool_Manager::Set_EffectAuthoringPlayer(CKoukuSaydonPresentationPlayer* player)
{
	m_ToolWorkspace.Set_AuthoringPlayer(player);
}

// Stop_CompositionPreview에 m_AuthoringPreview.Get_Owner()를 인자로 전달한다.
void CDevTool_Manager::Stop_ActiveCompositionPreview()
{
	Stop_CompositionPreview(m_AuthoringPreview.Get_Owner());
}

// 렌더링 워크벤치에 현재 개발 도구 관리자를 넘겨 미리보기 상태를 갱신한다.
void CDevTool_Manager::Update_RenderingPreview()
{
	m_pRenderingWorkbench->UpdatePreview(*this);
}

void CDevTool_Manager::Cancel_ImGuiFrame()
{
	// 판단 1. ImGui 레이어가 있으면 진행 중인 프레임을 취소한다.
	if (m_pImGuiLayer)
	{
		m_pImGuiLayer->CancelFrame();
	}
}

void CDevTool_Manager::Present_ImGuiWindows()
{
	// 판단 1. ImGui 레이어가 있으면 주 화면 이외의 플랫폼 창들도 화면에 표시하는 처리를 맡긴다.
	if (m_pImGuiLayer)
	{
		m_pImGuiLayer->PresentPlatformWindows();
	}
}

// 맵 도구가 생성돼 있으면 월드 시퀀스의 자막을 samples에 수집한다.
#ifdef _DEBUG
void CDevTool_Manager::Collect_MapPreviewSubtitles(vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE>& samples) const
{
	if (m_ToolWorkspace.Find_Map())
	{
		m_ToolWorkspace.Find_Map()->Collect_WorldSequenceSubtitles(samples);
	}
}
#endif
