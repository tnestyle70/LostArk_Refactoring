#pragma once

#include "DeveloperToolCommands.h"
#include "Client_StdDefines.h"

// 여러 저작 세션에 같은 창·시간표를 제공한다. 등록된 세션과 Resources의 설치 clip 탐색기는
// CActionWorkbenchSessions에서 빌리고, 이 창은 대상·패널 선택과 프레임 순서만 소유한다.
#include "CompositionWorkbenchTypes.h"

NS_BEGIN(Client)

class CSequencerAnimationBrowser;
class ICompositionWorkbenchSession;
class ISequencerDocument;

class CSequencerTool final
{
public:
	CSequencerTool& operator=(const CSequencerTool&) = delete;
	explicit CSequencerTool(CSequencerAnimationBrowser& animationBrowser) noexcept;
	CSequencerTool(const CSequencerTool&) = delete;

public:
	// 시퀀서 프레임이 끝나면 열린 패널들이 요청한 편집 명령을 처리한다.
	void Render();

public:
	// 외부 편집 세션 연결
	// 편집기 소유자가 살아 있는 동안만 참조한다. 같은 타입도 문서별로 다른 카테고리 슬롯에 등록한다.
	void Register_Session(COMPOSITION_CATEGORY category, ICompositionWorkbenchSession* session) noexcept;
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	void Set_AuthoringCommands(ISequencerAuthoringCommands& commands);

	// 다른 도구가 이번 프레임에 같은 세션을 호스팅할 수 있다. shell은 창을 유지하되 같은 세션의 Begin/End를 두 번 열지 않는다.
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	void Suppress_SessionFrameThisFrame(
		ICompositionWorkbenchSession* hosted, ICompositionWorkbenchSession* alsoHosted = nullptr) noexcept
	{
		m_pExternallyHostedSession = hosted;
		m_pExternallyHostedSessionAlt = alsoHosted;
	}

public:
	// 표시 대상과 탭 전환
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1 (target에 COMPOSITION_WORKBENCH_TARGET::MOVIE 전달)
	void Open(COMPOSITION_WORKBENCH_TARGET target);
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Open_BossTimeline (target에 TARGET::BOSS 전달)
	void Open(COMPOSITION_WORKBENCH_TARGET target, COMPOSITION_WORKBENCH_BOSS boss);
	// 대표 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Open_SequencerForLevel
	void Open();
	// 대표 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Open_SequencerForLevel (boss에 COMPOSITION_WORKBENCH_BOSS::VALTAN 전달)
	void Open(COMPOSITION_WORKBENCH_BOSS boss);
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render
	void Deactivate();
	// 보스 도구의 Timeline 버튼은 마지막으로 닫거나 접은 시간표도 다시 연다.
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Open_BossTimeline
	void Open_BossTimeline(COMPOSITION_WORKBENCH_BOSS boss);

	// 대표 호출 위치 · DevToolWindows.cpp의 CDevTool_Manager::IsWindowVisible
	COMPOSITION_WORKBENCH_TARGET Get_SelectedTarget() const noexcept
	{
		return m_eSelectedTarget;
	}

	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_Animation
	bool Is_BossSelected() const noexcept
	{
		return m_eSelectedTarget == COMPOSITION_WORKBENCH_TARGET::BOSS;
	}

	// 카테고리 하나가 세션 하나에 대응한다. 발탄 세션은 Boss 카테고리에서 발탄을 고른 경우에만 쓴다.
	// 대표 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_ValtanCinematic
	bool Uses_ValtanSession() const noexcept
	{
		return Is_BossSelected() && Get_SelectedBoss() == COMPOSITION_WORKBENCH_BOSS::VALTAN;
	}

	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Sequencer
	bool Is_Open() const noexcept
	{
		return m_bOpen;
	}

	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render_Pane
	// 독립 Sequence와 보스 패턴의 마지막 관문을 따로 기억해 탭을 왕복할 때 복원한다.
	COMPOSITION_WORKBENCH_BOSS Get_SelectedBoss() const noexcept
	{
		return m_eSelectedTarget == COMPOSITION_WORKBENCH_TARGET::SEQUENCE ? m_eSequenceBoss : m_eSelectedBoss;
	}

private:
	// 세션이 편집 행을 소유한다. 셸은 모든 패널이 읽기를 마친 뒤 세션에 편집을 요청한다.
	using BOSS = Client::COMPOSITION_WORKBENCH_BOSS;
	using PANE = Client::COMPOSITION_WORKBENCH_PANE;
	using TARGET = Client::COMPOSITION_WORKBENCH_TARGET;

	struct PANE_PLACEMENT;
	static const char* PaneProfileName(const PANE pane);
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render_BossSelector
	static const char* BossLabel(const BOSS boss);
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render_WindowMenu
	static const char* PaneLabel(const PANE pane);
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render (pane에 PANE::TOOLBAR 전달)
	static const char* PaneWindowId(const PANE pane);
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render (pane에 PANE::TOOLBAR 전달)
	static PANE_PLACEMENT PanePlacement(const PANE pane);

private:
	// 패널을 그리는 동안만 선택과 편집 명령을 공유한다.
	struct EDIT_FRAME;

	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render
	void Update_TargetSelection();
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render
	void Begin_EditFrame(ICompositionWorkbenchSession& session);
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render
	void Render_Toolbar(ICompositionWorkbenchSession& session, EDIT_FRAME& frame);
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render
	void Render_SessionPanes(ICompositionWorkbenchSession& session, EDIT_FRAME& frame);
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render
	void End_EditFrame(ICompositionWorkbenchSession& session, EDIT_FRAME& frame);
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::End_EditFrame
	void Update_CompositionEdits(ISequencerDocument& document, EDIT_FRAME& frame);
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Open
	void Select_Boss(COMPOSITION_WORKBENCH_BOSS boss);
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Open
	void Select_Target(COMPOSITION_WORKBENCH_TARGET target);
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render_Pane
	void Render_ActionSelector();
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render
	void Render_WindowMenu();
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render_ActionSelector
	void Render_BossSelector();
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render_Pane
	void Apply_ViewRequest(ICompositionWorkbenchSession& session);
	void Render_Pane(ICompositionWorkbenchSession& session, COMPOSITION_WORKBENCH_PANE pane, EDIT_FRAME& frame);
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render
	COMPOSITION_CATEGORY Selected_Category() const noexcept;
	ICompositionWorkbenchSession* Selected_Session() const noexcept;

private:
	// 등록된 세션과 탐색기는 워크벤치가 소유한다.
	CSequencerAnimationBrowser& m_AnimationBrowser;
	bool m_bInsideFrame = false;
	string m_CompositionEditStatus;

	// 탭·보스 선택은 현재 문서의 End 이후 다음 Render 입구에서 적용한다.
	// SequencerTool.cpp의 CSequencerTool::Open에서 target 필드에 값을 기록한다.
	// SequencerTool.cpp의 CSequencerTool::Update_TargetSelection에서 boss·target 값을 읽는다.
	struct SELECTION_REQUEST final
	{
		optional<TARGET> target;
		optional<BOSS> boss;
	};

	SELECTION_REQUEST m_NextSelection;
	// 카테고리는 문서 선택값이다. 실제 편집기와 초안은 등록한 도메인이 소유한다.
	array<ICompositionWorkbenchSession*, COMPOSITION_CATEGORY_COUNT> m_Sessions{};
	ISequencerAuthoringCommands* m_pAuthoring = nullptr;
	COMPOSITION_WORKBENCH_TARGET m_eSelectedTarget = COMPOSITION_WORKBENCH_TARGET::BOSS;
	ICompositionWorkbenchSession* m_pExternallyHostedSession = nullptr;
	ICompositionWorkbenchSession* m_pExternallyHostedSessionAlt = nullptr;
	COMPOSITION_WORKBENCH_BOSS m_eSelectedBoss = COMPOSITION_WORKBENCH_BOSS::VALTAN;
	COMPOSITION_WORKBENCH_BOSS m_eSequenceBoss = COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON;
	bool m_bOpen = true;
	bool m_bRestoreAuthoringPanesRequested = false;
	bool m_bPhysicalAnimationBrowserVisible = true;
	bool m_bResetLayoutRequested = false;
	bool m_bApplyResetLayoutThisFrame = false;
	bool m_bSequencerMaximized = false;
	bool m_bExpandResourcesRequested = false;
	bool m_bFocusResourcesRequested = false;
	bool m_bFocusActionsRequested = false;
	bool m_bFocusTimelineRequested = false;
	// Toolbar 클릭 뒤에도 직전 리소스 선택을 기억해 그 전에 선택했던 박스를 수정하지 않는다.
	bool m_bResourcePaneWasFocused = false;
	// pane 종류는 고정되어 enum index로 직접 접근한다. 문서의 stable ID를 이 배열 index로 대체하는 것은 아니다.
	array<bool, static_cast<size_t>(COMPOSITION_WORKBENCH_PANE::COUNT)> m_PaneVisible{};

};

NS_END
