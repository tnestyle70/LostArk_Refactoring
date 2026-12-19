// 세션의 모든 패널이 한 프레임의 문서를 다 읽은 뒤 편집 명령을 전달한다.
#include "CompositionEditing.h"
#include "Client_StdDefines.h"
#include "SequencerTool.h"
#include "CompositionWorkbenchSession.h"
#include "Tools/Sequencer/SequencerAnimationBrowser.h"
#include "imgui.h"
// F7 구간 선언을 다시 활성화할 때 사용한다.
#include "GameInstance.h"
#include "Profiler.h"

NS_BEGIN(SequencerToolPrivate)
// 툴바가 공통 편집 명령을 그리는 주 창이다. 그 안에서 시작한 세션 프레임에 아래 여섯 창을 순서대로 연결한다.
using Pane = Client::COMPOSITION_WORKBENCH_PANE;
constexpr array SESSION_PANES{
	Pane::SEQUENCER, Pane::ACTIONS, Pane::RESOURCES, Pane::DETAILS, Pane::PREVIEW, Pane::BOSS_PATTERN};
static_assert(SESSION_PANES.size() + 1 == static_cast<size_t>(Pane::COUNT));
NS_END

using namespace SequencerToolPrivate;

// Render의 지역 상태다. 마지막 패널이 차용을 끝낸 뒤 End_EditFrame에서 확정한다.
struct Client::CSequencerTool::EDIT_FRAME final
{
	bool documentFocused{};
	bool animationResourceFocused{};
	optional<COMPOSITION_EDIT_COMMAND> command;
	optional<COMPOSITION_WORKBENCH_ACTION> action;
	COMPOSITION_TRANSFER drop;
};

// PanePlacement가 계산한 패널의 위치와 크기를 Render_Pane에 전달해 같은 배치 기준으로 창을 표시한다.
struct Client::CSequencerTool::PANE_PLACEMENT final
{
	ImVec2 position;
	ImVec2 size;
};

NS_BEGIN(Client)

CSequencerTool::CSequencerTool(CSequencerAnimationBrowser& animationBrowser) noexcept
	: m_AnimationBrowser(animationBrowser)
{
	m_PaneVisible.fill(true);
	m_PaneVisible[static_cast<size_t>(PANE::BOSS_PATTERN)] = false;
}

// CDevTool_Manager::Render_Sequencer가 연 창에서 활성 세션 하나의 Begin → 패널 → End를 조율한다.
// 행을 빌려 읽는 모든 pane가 끝난 다음 clipboard 명령을 전달하므로 편집 commit이 앞선 pane의 포인터를 무효화하지 않는다.
void CSequencerTool::Render()
{
	if (!m_bOpen)
	{
		return;
	}

	Update_TargetSelection();

	m_bApplyResetLayoutThisFrame = m_bResetLayoutRequested;
	m_bResetLayoutRequested = false;

	const PANE_PLACEMENT placement = PanePlacement(PANE::TOOLBAR);
	const ImGuiCond condition = m_bApplyResetLayoutThisFrame ? ImGuiCond_Always : ImGuiCond_FirstUseEver;

	ImGui::SetNextWindowPos(placement.position, condition);
	ImGui::SetNextWindowSize(placement.size, condition);

	if (m_bRestoreAuthoringPanesRequested)
	{
		ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
		ImGui::SetNextWindowFocus();
	}

	const bool expanded = ImGui::Begin(PaneWindowId(PANE::TOOLBAR), &m_bOpen, ImGuiWindowFlags_MenuBar);

	Render_WindowMenu();

	ICompositionWorkbenchSession* const session = Selected_Session();

	if (!m_bOpen || nullptr == session)
	{
		if (expanded && m_bOpen && !session)
		{
			ImGui::TextDisabled("The selected action authoring session is unavailable.");
			Render_ActionSelector();
		}

		if (!m_bOpen)
		{
			Deactivate();
		}

		ImGui::End();

		return;
	}

	// 판단 1. Map Tool이 이미 같은 세션의 프레임을 소유할 수 있다. 이 경우 같은 소유자에 두 번째 Begin/End를 여는 렌더는 수행하지 않는다.
	if (m_pExternallyHostedSession == session || m_pExternallyHostedSessionAlt == session)
	{
		if (expanded)
		{
			ImGui::TextDisabled("Map Tool is editing this document.");
			Render_ActionSelector();
		}

		ImGui::End();
		return;
	}

	EDIT_FRAME frame;

	Begin_EditFrame(*session);

	if (expanded)
	{
		Render_Toolbar(*session, frame);
	}

	ImGui::End();

	Render_SessionPanes(*session, frame);
	End_EditFrame(*session, frame);
}

void CSequencerTool::Register_Session(COMPOSITION_CATEGORY category, ICompositionWorkbenchSession* session) noexcept
{
	const auto slot = static_cast<size_t>(category);

	// 판단 1. slot를 m_Sessions의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (slot < m_Sessions.size())
	{
		m_Sessions[slot] = session;
	}
}

void CSequencerTool::Set_AuthoringCommands(ISequencerAuthoringCommands& commands)
{
	m_pAuthoring = &commands;
}

// 직접 호출 · CDevTool_Manager::Configure_SequencerWorkspace(SequencerAuthoring.cpp)
// 대상이나 관문이 바뀌면 외부 미리보기 소유자에게 알릴 콜백을 창의 수명 동안 보관한다.

// 프레임 내부에서 전환을 요청하면 다음 선택으로 보류한다.
void CSequencerTool::Open(const TARGET target)
{
	// 판단 1. 그 밖에는 대상을 즉시 선택한 뒤 시퀀서 창을 연다.
	if (m_bInsideFrame)
	{
		m_NextSelection.target = target;
		Open();
		return;
	}

	m_NextSelection.target.reset();
	Select_Target(target);
	Open();
}

// 직접 호출 위치 · CSequencerTool::Open_BossTimeline(SequencerTool.cpp), CSequencerTool::Update_TargetSelection(SequencerTool.cpp).
void CSequencerTool::Open(const TARGET target, const BOSS boss)
{
	if (m_bInsideFrame)
	{
		m_NextSelection = {target, boss};
		Open();
		return;
	}

	m_NextSelection = {};

	if (target != m_eSelectedTarget)
	{
		// 판단 1. 세션 진입 전에 요청한 관문을 먼저 준비한다.
		// 이전 관문을 잠시 선택했다가 typed deep link가 지정한 정확한 선택을 잃지 않게 한다.
		// Sequence 카테고리는 쿠크 연출 시퀀스만 담는다. 발탄 요청은 이전 관문 선택을 유지한다.
		if (target == TARGET::SEQUENCE && boss != BOSS::VALTAN)
		{
			m_eSequenceBoss = boss;
		}

		if (target == TARGET::BOSS)
		{
			m_eSelectedBoss = boss;
		}

		Select_Target(target);
	}
	else
	{
		Select_Boss(boss);
	}

	Open();
}

// 창을 다시 열 때 항목 선택·리소스·상세 패널을 복구한다.
void CSequencerTool::Open()
{
	m_bOpen = true;
	m_bSequencerMaximized = false;
	m_PaneVisible[static_cast<size_t>(PANE::ACTIONS)] = true;
	m_PaneVisible[static_cast<size_t>(PANE::RESOURCES)] = true;
	m_PaneVisible[static_cast<size_t>(PANE::DETAILS)] = true;
	m_bRestoreAuthoringPanesRequested = true;
}

// 보스만 지정한 시퀀서 열기 요청은 대상을 BOSS로 정해 공통 Open 경로에 전달한다.
void CSequencerTool::Open(const COMPOSITION_WORKBENCH_BOSS boss)
{
	Open(TARGET::BOSS, boss);
}

void CSequencerTool::Deactivate()
{
	// 판단 1. 닫히는 세션에 비활성화를 알리고 이 창에서 아직 전달하지 않은 재생 요청을 취소한다.
	if (auto* session = Selected_Session())
	{
		session->On_WorkbenchDeactivated();
	}

	m_AnimationBrowser.Cancel_PreviewRequests();
}

// 직접 호출 · CActionWorkbenchSessions::Open_BossTimeline(ActionWorkbenchSessions.cpp)
// 보스 도구에서 진입하면 선택한 보스의 시간축을 다시 열고 포커스를 옮긴다.
void CSequencerTool::Open_BossTimeline(const COMPOSITION_WORKBENCH_BOSS boss)
{
	Open(TARGET::BOSS, boss);
	m_PaneVisible[static_cast<size_t>(PANE::SEQUENCER)] = true;
	m_bFocusTimelineRequested = true;
}

// pane마다 고정 이름 하나만 사용해 다음 F7 캡처에서 창 표시와 세션 준비의 시간을 분리한다.
// resource/Pattern ID를 scope 이름에 넣지 않아 profiler label 수가 편집 문서 크기에 따라 늘지 않는다.
const char* CSequencerTool::PaneProfileName(const PANE pane)
{
	// 판단 1. pane의 각 값에 대응하는 문자열을 여기서 선택한다. PANE::SEQUENCER에는 "ImGui.Composition.Pane.Sequencer"이 대응한다.
	switch (pane)
	{
	case PANE::SEQUENCER:
		return "ImGui.Composition.Pane.Sequencer";
	case PANE::ACTIONS:
		return "ImGui.Composition.Pane.Patterns";
	case PANE::RESOURCES:
		return "ImGui.Composition.Pane.Resources";
	case PANE::DETAILS:
		return "ImGui.Composition.Pane.Details";
	case PANE::PREVIEW:
		return "ImGui.Composition.Pane.Preview";
	case PANE::BOSS_PATTERN:
		return "ImGui.Composition.Pane.BossPattern";
	case PANE::TOOLBAR:
		return "ImGui.Composition.Pane.Toolbar";
	default:
		return "ImGui.Composition.Pane.Unknown";
	}
}

// 호출 위치 · CSequencerTool::Render_BossSelector
// boss의 BOSS::VALTAN 분기는 "Valtan"로 대응한다. 별도 분기가 없는 값은 "Unavailable boss"를 반환한다.
const char* CSequencerTool::BossLabel(const BOSS boss)
{
	// 판단 1. boss의 각 값에 대응하는 문자열을 여기서 선택한다. BOSS::VALTAN에는 "Valtan"이 대응한다.
	switch (boss)
	{
	case BOSS::VALTAN:
		return "Valtan";
	case BOSS::KOUKU_SAYDON:
		return "Saydon";
	case BOSS::KOUKU_SAYDON_GATE2:
		return "Large Saydon, Kouku";
	case BOSS::KOUKU_SAYDON_GATE3:
		return "Saydon (Gate 3)";
	case BOSS::KOUKU_SAYDON_ENCORE:
		return "Bingo / Encore Saydon";
	default:
		return "Unavailable boss";
	}
}

// 호출 위치 · CSequencerTool::Render_WindowMenu
// 열거값을 PANE::SEQUENCER → "Sequencer", PANE::ACTIONS → "Actions" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char* CSequencerTool::PaneLabel(const PANE pane)
{
	// 판단 1. pane의 각 값에 대응하는 문자열을 여기서 선택한다. PANE::SEQUENCER에는 "Sequencer"이 대응한다.
	switch (pane)
	{
	case PANE::SEQUENCER:
		return "Sequencer";
	case PANE::ACTIONS:
		return "Composition Actions";
	case PANE::RESOURCES:
		return "Resources";
	case PANE::DETAILS:
		return "Box Detail";
	case PANE::PREVIEW:
		return "Preview";
	case PANE::BOSS_PATTERN:
		return "Boss Pattern";
	case PANE::TOOLBAR:
		return "Composition Toolbar";
	default:
		return "Unavailable pane";
	}
}

// 호출 위치 · CSequencerTool::Render_Pane
// 문서 카테고리를 바꿔도 ImGui의 창 ID와 사용자가 정한 패널 배치를 유지한다.
const char* CSequencerTool::PaneWindowId(const PANE pane)
{
	// 판단 1. pane의 각 값에 대응하는 문자열을 여기서 선택한다. PANE::DETAILS에는 "Box Detail###CompositionDetailsWindow"이
	// 대응한다.
	switch (pane)
	{
	case PANE::SEQUENCER:
		return "Sequencer###CompositionSequencerWindowResizableV3";
	case PANE::ACTIONS:
		return "Composition Actions###CompositionPatternsWindow";
	case PANE::RESOURCES:
		return "Composition Resources###CompositionResourcesWindowResizableV2";
	case PANE::DETAILS:
		return "Box Detail###CompositionDetailsWindow";
	case PANE::PREVIEW:
		return "Composition Preview###CompositionPreviewWindow";
	case PANE::BOSS_PATTERN:
		return "Boss Pattern###CompositionBossPatternWindow";
	case PANE::TOOLBAR:
		return "Composition Toolbar###CompositionSessionWindow";
	default:
		return "Unavailable pane###CompositionUnavailablePane";
	}
}

// 시퀀서 패널 종류와 메인 뷰포트 원점을 기준으로 초기 창 위치·크기를 계산한다.
Client::CSequencerTool::PANE_PLACEMENT CSequencerTool::PanePlacement(const PANE pane)
{
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	const ImVec2 origin = nullptr == viewport ? ImVec2(20.f, 20.f) : viewport->WorkPos;
	const ImVec2 available = nullptr == viewport ? ImVec2(1600.f, 900.f) : viewport->WorkSize;
	constexpr float margin = 8.f;
	constexpr float gap = 8.f;
	const float contentWidth = (std::max)(1.f, available.x - margin * 2.f - gap * 2.f);
	const float contentHeight = (std::max)(1.f, available.y - margin * 2.f);
	const float leftWidth = contentWidth * 0.18f;
	const float rightWidth = contentWidth * 0.20f;
	const float centerWidth = contentWidth - leftWidth - rightWidth;
	const float leftTopHeight = contentHeight * 0.58f;
	const float previewHeight = contentHeight * 0.30f;
	const float toolbarHeight = contentHeight * 0.18f;
	const float sequencerHeight = (std::max)(1.f, contentHeight - previewHeight - toolbarHeight - gap * 2.f);
	const float leftX = origin.x + margin;
	const float centerX = leftX + leftWidth + gap;
	const float rightX = centerX + centerWidth + gap;
	const float topY = origin.y + margin;

	switch (pane)
	{
	case PANE::ACTIONS:
		return {{leftX, topY}, {leftWidth, leftTopHeight}};
	case PANE::RESOURCES:
		return {{leftX, topY + leftTopHeight + gap}, {leftWidth, (std::max)(1.f, contentHeight - leftTopHeight - gap)}};
	case PANE::DETAILS:
		return {{rightX, topY}, {rightWidth, contentHeight}};
	case PANE::PREVIEW:
		return {{centerX, topY}, {centerWidth, previewHeight}};
	case PANE::SEQUENCER:
		return {{centerX, topY + previewHeight + gap}, {centerWidth, sequencerHeight}};
	case PANE::TOOLBAR:
		return {{centerX, topY + previewHeight + sequencerHeight + gap * 2.f}, {centerWidth, toolbarHeight}};
	case PANE::BOSS_PATTERN:
		return {{centerX + 24.f, topY + 24.f}, {centerWidth, contentHeight * 0.65f}};
	default:
		return {origin, {320.f, 200.f}};
	}
}

// 이전 프레임에 보류한 대상과 관문을 세션 조회 전에 소비해 모든 패널이 같은 문서를 빌리게 한다.
void CSequencerTool::Update_TargetSelection()
{
	if (m_NextSelection.target)
	{
		// Engine::CProfilerScope selectionScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.SelectTarget");
		const TARGET target = *m_NextSelection.target;

		m_NextSelection.target.reset();

		// 판단 1. m_NextSelection.boss에 따라 실행 대상이 갈린다. 이 조건이면 Open 호출로 진행하고 반대쪽은 Select_Target 호출을 수행한다.
		if (m_NextSelection.boss)
		{
			Open(target, *m_NextSelection.boss);
		}
		else
		{
			Select_Target(target);
		}
	}

	if (m_NextSelection.boss)
	{
		// Engine::CProfilerScope selectionScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.SelectBoss");
		const BOSS boss = *m_NextSelection.boss;

		m_NextSelection.boss.reset();
		Select_Boss(boss);
	}
}

void CSequencerTool::Begin_EditFrame(ICompositionWorkbenchSession& session)
{
	m_bInsideFrame = true;
	// 파일 준비·pending preview 재개는 pane draw 이전의 세션 경계에 귀속한다.
	// Engine::CProfilerScope beginScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.Session.Begin");
	session.Select_WorkbenchTarget(m_eSelectedTarget);
	session.Begin_WorkbenchFrame();
	Apply_ViewRequest(session);
}

// 버튼 입력을 지역 frame에 모은다. 문서 행을 교체할 수 있는 명령은 패널을 그린 뒤 실행한다.
void CSequencerTool::Render_Toolbar(ICompositionWorkbenchSession& session, EDIT_FRAME& frame)
{
	// Engine::CProfilerScope toolbarScope(CGameInstance::Get().Get_Profiler(), PaneProfileName(PANE::TOOLBAR));
	ImGui::Separator();

	// 판단 1. ‘Play Preview’에 선택 입력이 들어온 프레임에만 frame.action에 COMPOSITION_WORKBENCH_ACTION::PLAY_PREVIEW
	// 값을 저장한다.
	if (ImGui::Button("Play Preview##SharedCompositionAction"))
	{
		frame.action = COMPOSITION_WORKBENCH_ACTION::PLAY_PREVIEW;
	}

	ImGui::SameLine();

	if (ImGui::Button("Stop Preview##SharedCompositionAction"))
	{
		frame.action = COMPOSITION_WORKBENCH_ACTION::STOP_PREVIEW;
	}

	if (ImGui::Button("Copy##SharedCompositionEdit"))
	{
		frame.command = COMPOSITION_EDIT_COMMAND::COPY;
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(!CCompositionClipboard::Get().Read());

	if (ImGui::Button("Paste##SharedCompositionEdit"))
	{
		frame.command = COMPOSITION_EDIT_COMMAND::PASTE;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(m_bResourcePaneWasFocused);

	if (ImGui::Button("Duplicate##SharedCompositionEdit"))
	{
		frame.command = COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION;
	}

	ImGui::SameLine();

	if (ImGui::Button("Delete Box##SharedCompositionAction"))
	{
		frame.action = COMPOSITION_WORKBENCH_ACTION::DELETE_SELECTION;
	}

	ImGui::EndDisabled();

	if (!m_CompositionEditStatus.empty())
	{
		ImGui::TextWrapped("%s", m_CompositionEditStatus.c_str());
	}

	const bool hasBossOwner = m_eSelectedTarget == TARGET::BOSS || m_eSelectedTarget == TARGET::SEQUENCE ||
							  m_eSelectedTarget == TARGET::WORLD_OBJECT;

	ImGui::PushID(static_cast<int>(m_eSelectedTarget) * 16 + (hasBossOwner ? static_cast<int>(Get_SelectedBoss()) : 0));
	session.Render_WorkbenchPane(PANE::TOOLBAR);
	ImGui::PopID();
	Apply_ViewRequest(session);
}

// 세션 패널을 고정된 순서로 그린다.
void CSequencerTool::Render_SessionPanes(ICompositionWorkbenchSession& session, EDIT_FRAME& frame)
{
	// 판단 1. 시간축을 최대화하면 시간축만 그린다.
	for (const PANE pane : SESSION_PANES)
	{
		if (!m_bSequencerMaximized || pane == PANE::SEQUENCER)
		{
			Render_Pane(session, pane, frame);
		}
	}
}

// 재생·정지·삭제 중 하나를 End 전에 전달해 지연 작업과 Undo를 마감한다. 같은 입력으로 단축키를 한 번 더 실행하지 않는다.
void CSequencerTool::End_EditFrame(ICompositionWorkbenchSession& session, EDIT_FRAME& frame)
{
	{
		// 판단 1. Engine::CProfilerScope endScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.Session.End");
		// 무비의 지연 명령과 월드의 Undo가 이 프레임의 End에서 함께 확정된다.
		if (frame.action)
		{
			m_CompositionEditStatus.clear();
			session.Execute_WorkbenchAction(*frame.action, m_CompositionEditStatus);
		}

		session.End_WorkbenchFrame();
	}

	if (!frame.action)
	{
		Update_CompositionEdits(session.Get_EditCommands(), frame);
	}

	m_bInsideFrame = false;

	Apply_ViewRequest(session);

	m_bApplyResetLayoutThisFrame = false;
	m_bRestoreAuthoringPanesRequested = false;
}

void CSequencerTool::Update_CompositionEdits(ISequencerDocument& document, EDIT_FRAME& frame)
{
	// 모든 pane가 행을 참조하는 렌더를 마친 뒤 저작 변경 명령을 전달한다.
	// Engine::CProfilerScope editScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.EditCommands");

	const auto& io = ImGui::GetIO();

	const COMPOSITION_EDIT_INPUT editInput{
		frame.documentFocused,
		io.KeyCtrl,
		io.WantTextInput,
		ImGui::IsAnyItemActive(),
		ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId),
		ImGui::IsMouseDragging(ImGuiMouseButton_Left) || ImGui::GetDragDropPayload() != nullptr,
		ImGui::IsKeyPressed(ImGuiKey_C, false),
		ImGui::IsKeyPressed(ImGuiKey_V, false),
		ImGui::IsKeyPressed(ImGuiKey_D, false)};

	if (const auto command = Resolve_CompositionShortcut(editInput))
	{
		// 판단 1. frame.animationResourceFocused && *command == COMPOSITION_EDIT_COMMAND::COPY에 따라 실행 대상이 갈린다.
		// 이 조건이면 Copy_SelectedResource 호출로 진행하고 반대쪽은 frame.command 갱신을 수행한다.
		if (frame.animationResourceFocused && *command == COMPOSITION_EDIT_COMMAND::COPY)
		{
			m_AnimationBrowser.Copy_SelectedResource(m_CompositionEditStatus);
		}
		else
		{
			frame.command = command;
		}
	}

	if (frame.drop)
	{
		document.Insert_CompositionTransfer(frame.drop, m_CompositionEditStatus);
	}
	else if (frame.command)
	{
		document.Execute_CompositionEdit(*frame.command, m_CompositionEditStatus);
	}
}

// 호출 위치 · CSequencerTool::Open
void CSequencerTool::Select_Boss(const COMPOSITION_WORKBENCH_BOSS boss)
{
	// 판단 1. Sequence 카테고리에는 발탄 시퀀스 세션이 없다. 발탄 선택은 Boss 카테고리에서만 의미가 있다.
	if (m_eSelectedTarget == TARGET::SEQUENCE && boss == BOSS::VALTAN)
	{
		return;
	}

	auto& selectedBoss = m_eSelectedTarget == TARGET::SEQUENCE ? m_eSequenceBoss : m_eSelectedBoss;

	if (selectedBoss != boss)
	{
		if (auto* previous = Selected_Session())
		{
			previous->On_WorkbenchDeactivated();
		}

		selectedBoss = boss;
		m_bResourcePaneWasFocused = false;
		m_CompositionEditStatus.clear();
		m_AnimationBrowser.Cancel_PreviewRequests();
		m_AnimationBrowser.Set_AnimationPreviewState({});

		if (m_pAuthoring)
		{
			m_pAuthoring->Change_SequencerTarget(m_eSelectedTarget);
		}
	}

	if (ICompositionWorkbenchSession* session = Selected_Session())
	{
		session->Select_WorkbenchBoss(boss);
	}
}

// 호출 위치 · CSequencerTool::Open
// 이전 세션의 재생과 선택을 정리한다. 대기 중인 clip이 다음 문서에서 시작되면 안 된다.
void CSequencerTool::Select_Target(const TARGET target)
{
	// 판단 1. m_eSelectedTarget 갱신에 필요한 target의 조건을 먼저 확인한다. target == m_eSelectedTarget인 경우에는 이 호출을 끝낸다.
	if (target == m_eSelectedTarget)
	{
		return;
	}

	if (auto* previous = Selected_Session())
	{
		previous->On_WorkbenchDeactivated();
	}

	m_eSelectedTarget = target;
	m_bResourcePaneWasFocused = false;
	m_CompositionEditStatus.clear();
	m_AnimationBrowser.Cancel_PreviewRequests();
	m_AnimationBrowser.Set_AnimationPreviewState({});

	if (m_pAuthoring)
	{
		m_pAuthoring->Change_SequencerTarget(target);
	}

	if (target == TARGET::BOSS || target == TARGET::SEQUENCE)
	{
		if (auto* session = Selected_Session())
		{
			session->Select_WorkbenchBoss(Get_SelectedBoss());
		}
	}
}

// 대상 카테고리와 보스·Sequence의 관문을 선택한다.
void CSequencerTool::Render_ActionSelector()
{
	ImGui::SeparatorText("Composition Actions");

	// 표시 이름과 실제 대상 값을 함께 둬 enum 선언 순서가 바뀌어도 같은 문서를 연다.
	constexpr pair<TARGET, const char*> targets[] = {
		{TARGET::BOSS, "Boss"},
		{TARGET::CHARACTER, "Character"},
		{TARGET::WORLD_OBJECT, "World Object"},
		{TARGET::SEQUENCE, "Sequence"},
		{TARGET::MOVIE, "Movie"},
		{TARGET::EFFECT, "Effect"}};

	for (const auto& [target, label] : targets)
	{
		if (ImGui::Selectable(label, m_eSelectedTarget == target))
		{
			// 판단 1. target == m_eSelectedTarget에 따라 실행 대상이 갈린다. 이 조건이면 reset 호출로 진행하고 반대쪽은
			// m_NextSelection.target 갱신을 수행한다.
			if (target == m_eSelectedTarget)
			{
				m_NextSelection.target.reset();
			}
			else
			{
				m_NextSelection.target = target;
			}
		}
	}

	ImGui::Separator();

	if (m_eSelectedTarget == TARGET::BOSS || m_eSelectedTarget == TARGET::SEQUENCE)
	{
		Render_BossSelector();
	}
}

// 창 표시·초기 배치 설정은 셸이 보관한다. 이 설정은 문서의 Undo 대상에서 제외한다.
void CSequencerTool::Render_WindowMenu()
{
	if (!ImGui::BeginMenuBar())
	{
		return;
	}

	if (ImGui::BeginMenu("Windows"))
	{
		for (const PANE pane : SESSION_PANES)
		{
			ImGui::MenuItem(PaneLabel(pane), nullptr, &m_PaneVisible[static_cast<size_t>(pane)]);
		}

		ImGui::MenuItem("Additional Animation Categories", nullptr, &m_bPhysicalAnimationBrowserVisible);

		ImGui::Separator();

		// 판단 1. ‘Show All’에 선택 입력이 들어온 프레임에만 m_PaneVisible.fill을 호출한다.
		if (ImGui::MenuItem("Show All"))
		{
			m_PaneVisible.fill(true);
		}

		if (ImGui::MenuItem("Expand Resources"))
		{
			m_PaneVisible[static_cast<size_t>(PANE::RESOURCES)] = true;
			m_bExpandResourcesRequested = m_bFocusResourcesRequested = true;
			m_bSequencerMaximized = false;
		}

		ImGui::MenuItem("Maximize Sequencer", nullptr, &m_bSequencerMaximized);

		if (ImGui::MenuItem("Reset Window Layout"))
		{
			m_bResetLayoutRequested = true;
			m_bSequencerMaximized = false;
		}

		ImGui::EndMenu();
	}

	ImGui::EndMenuBar();
}

void CSequencerTool::Render_BossSelector()
{
	ImGui::SetNextItemWidth(200.f);

	// 판단 1. ‘Boss’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::BeginCombo("Boss##CompositionWorkbenchBoss", BossLabel(Get_SelectedBoss())))
	{
		constexpr array bosses{
			BOSS::VALTAN,
			BOSS::KOUKU_SAYDON,
			BOSS::KOUKU_SAYDON_GATE2,
			BOSS::KOUKU_SAYDON_GATE3,
			BOSS::KOUKU_SAYDON_ENCORE};

		for (const BOSS boss : bosses)
		{
			// 판단 1-1. Sequence 카테고리는 쿠크 관문 시퀀스만 고른다.
			if (m_eSelectedTarget == TARGET::SEQUENCE && boss == BOSS::VALTAN)
			{
				continue;
			}

			const bool selected = boss == Get_SelectedBoss();

			if (ImGui::Selectable(BossLabel(boss), selected))
			{
				m_NextSelection.boss = boss;
			}

			if (selected)
			{
				ImGui::SetItemDefaultFocus();
			}
		}

		ImGui::EndCombo();
	}
}

// 세션이 요청한 창 열기·포커스·레이아웃을 모은다.
void CSequencerTool::Apply_ViewRequest(ICompositionWorkbenchSession& session)
{
	// 판단 1. 같은 프레임의 다른 패널이 남긴 요청도 보존한다.
	const COMPOSITION_WORKBENCH_VIEW_REQUEST request = session.Consume_WorkbenchViewRequest();

	if (request.showResources || request.focusResources || request.expandResources)
	{
		m_PaneVisible[static_cast<size_t>(PANE::RESOURCES)] = true;
	}

	if (request.showActions || request.focusActions)
	{
		m_PaneVisible[static_cast<size_t>(PANE::ACTIONS)] = true;
	}

	if (request.showDetails)
	{
		m_PaneVisible[static_cast<size_t>(PANE::DETAILS)] = true;
	}

	m_bFocusResourcesRequested |= request.focusResources;
	m_bExpandResourcesRequested |= request.expandResources;
	m_bFocusActionsRequested |= request.focusActions;

	if (request.maximizeSequencer)
	{
		m_bSequencerMaximized = true;
		m_PaneVisible[static_cast<size_t>(PANE::SEQUENCER)] = true;
	}

	if (request.restoreSequencer)
	{
		m_bSequencerMaximized = false;
	}

	m_bResetLayoutRequested |= request.resetLayout;
}

// 호출 위치 · CSequencerTool::Render_SessionPanes
// 열린 패널만 활성 세션에 연결한다. Resources를 그리는 동안에만 이 프레임의 탐색기 참조이 유효하다.
void CSequencerTool::Render_Pane(ICompositionWorkbenchSession& session, const PANE pane, EDIT_FRAME& frame)
{
	bool& visible = m_PaneVisible[static_cast<size_t>(pane)];

	if (!visible)
	{
		return;
	}

	// Engine::CProfilerScope paneScope(CGameInstance::Get().Get_Profiler(), PaneProfileName(pane));

	const PANE_PLACEMENT placement = PanePlacement(pane);

	const ImGuiCond condition = m_bApplyResetLayoutThisFrame ? ImGuiCond_Always : ImGuiCond_FirstUseEver;

	ImGui::SetNextWindowPos(placement.position, condition);
	ImGui::SetNextWindowSize(placement.size, condition);

	if (m_bRestoreAuthoringPanesRequested &&
		(pane == PANE::ACTIONS || pane == PANE::RESOURCES || pane == PANE::DETAILS))
	{
		ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
	}

	const ImGuiViewport* viewport = ImGui::GetMainViewport();

	if (pane == PANE::RESOURCES && m_bExpandResourcesRequested && nullptr != viewport)
	{
		ImGui::SetNextWindowPos(
			ImVec2(
				viewport->WorkPos.x + viewport->WorkSize.x * 0.08f,
				viewport->WorkPos.y + viewport->WorkSize.y * 0.12f),
			ImGuiCond_Always);
		ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x * 0.62f, viewport->WorkSize.y * 0.72f), ImGuiCond_Always);
	}

	if ((pane == PANE::RESOURCES && m_bFocusResourcesRequested) ||
		(pane == PANE::ACTIONS && m_bFocusActionsRequested) || (pane == PANE::SEQUENCER && m_bFocusTimelineRequested))
	{
		ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
		ImGui::SetNextWindowFocus();
	}

	if (pane == PANE::SEQUENCER && m_bSequencerMaximized && nullptr != viewport)
	{
		ImGui::SetNextWindowPos(
			ImVec2(
				viewport->WorkPos.x + viewport->WorkSize.x * 0.02f,
				viewport->WorkPos.y + viewport->WorkSize.y * 0.02f),
			ImGuiCond_Always);
		ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x * 0.96f, viewport->WorkSize.y * 0.96f), ImGuiCond_Always);
		ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
	}

	const bool expanded = ImGui::Begin(PaneWindowId(pane), &visible, ImGuiWindowFlags_MenuBar);

	Render_WindowMenu();

	if (expanded)
	{
		if ((pane == PANE::ACTIONS || pane == PANE::SEQUENCER || pane == PANE::DETAILS || pane == PANE::RESOURCES) &&
			ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
		{
			m_bResourcePaneWasFocused = pane == PANE::RESOURCES;
		}

		// 판단 1. PANE::ACTIONS 상태에 들어온 경우의 동작은 Render_ActionSelector 호출로 처리한다.
		if (pane == PANE::ACTIONS)
		{
			Render_ActionSelector();
		}

		const bool hasBossOwner = m_eSelectedTarget == TARGET::BOSS || m_eSelectedTarget == TARGET::SEQUENCE ||
								  m_eSelectedTarget == TARGET::WORLD_OBJECT;

		ImGui::PushID(
			static_cast<int>(m_eSelectedTarget) * 16 + (hasBossOwner ? static_cast<int>(Get_SelectedBoss()) : 0));

		if (pane == PANE::DETAILS)
		{
			BOX_DETAIL_INTERACTION interaction;
			CBoxDetail::Render(session, BOX_DETAIL_HOST::WORKBENCH, &interaction);
			frame.documentFocused |= interaction.focused;

			if (interaction.drop)
			{
				frame.drop = std::move(interaction.drop);
			}
		}
		else if (pane == PANE::RESOURCES && m_bPhysicalAnimationBrowserVisible && m_eSelectedTarget != TARGET::MOVIE)
		{
			frame.animationResourceFocused |= session.Render_ResourcesWithAnimationBrowser(
				m_AnimationBrowser,
				Selected_Category(),
				m_CompositionEditStatus);
		}
		else
		{
			session.Render_WorkbenchPane(pane);
		}

		ImGui::PopID();

		if (pane == PANE::SEQUENCER || pane == PANE::RESOURCES || pane == PANE::ACTIONS)
		{
			frame.documentFocused |= ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
		}

		if (pane == PANE::SEQUENCER)
		{
			if (auto transfer = Accept_CompositionResourceDropInWindow())
			{
				frame.drop = std::move(transfer);
			}
		}
	}

	ImGui::End();

	if (pane == PANE::RESOURCES)
	{
		m_bExpandResourcesRequested = m_bFocusResourcesRequested = false;
	}

	if (pane == PANE::ACTIONS)
	{
		m_bFocusActionsRequested = false;
	}

	if (pane == PANE::SEQUENCER)
	{
		m_bFocusTimelineRequested = false;
	}

	Apply_ViewRequest(session);
}

Client::COMPOSITION_CATEGORY CSequencerTool::Selected_Category() const noexcept
{
	// 판단 1. 상단 선택의 관문 필터와 편집기 슬롯을 분리한다. 여러 쿠크 관문은 같은 패턴 문서의 탭이다.
	switch (m_eSelectedTarget)
	{
	case TARGET::CHARACTER:
		return COMPOSITION_CATEGORY::CHARACTER;
	case TARGET::WORLD_OBJECT:
		return COMPOSITION_CATEGORY::WORLD_OBJECT;
	case TARGET::MOVIE:
		return COMPOSITION_CATEGORY::MOVIE;
	case TARGET::EFFECT:
		return COMPOSITION_CATEGORY::EFFECT;
	case TARGET::SEQUENCE:
		return COMPOSITION_CATEGORY::SEQUENCE;
	case TARGET::BOSS:
		switch (m_eSelectedBoss)
		{
		case BOSS::VALTAN:
			return COMPOSITION_CATEGORY::BOSS_VALTAN;
		case BOSS::KOUKU_SAYDON:
		case BOSS::KOUKU_SAYDON_GATE2:
		case BOSS::KOUKU_SAYDON_GATE3:
		case BOSS::KOUKU_SAYDON_ENCORE:
			return COMPOSITION_CATEGORY::BOSS_KOUKU;
		}
		break;
	}

	return COMPOSITION_CATEGORY::COUNT;
}

Client::ICompositionWorkbenchSession* CSequencerTool::Selected_Session() const noexcept
{
	const auto slot = static_cast<size_t>(Selected_Category());

	return slot < m_Sessions.size() ? m_Sessions[slot] : nullptr;
}

NS_END
