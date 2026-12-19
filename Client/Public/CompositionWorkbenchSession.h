#pragma once

// 공용 시퀀서가 편집 세션의 패널·선택·리소스 삽입과 편집 명령을 호출하는 타입과 인터페이스를 정의한다.

// 쓰기 명령과 불변 리소스 전달은 문서 편집 계약을 따른다.
#include "Client_StdDefines.h"
#include "SequencerDocument.h"
#include "BoxDetail.h"
#include "CompositionWorkbenchTypes.h"
#include "BossTimelineSelection.h"

// enum의 표현 폭을 uint8_t로 명시한다. 이 UI enum 자체를 네트워크 packet 형식으로 쓰는 것은 아니다.

// 실패 이유를 호출자의 status에 남긴다. UI에 보이는 설명 문자열과 저장 ID는 구별한다.

// Client의 저작 계약임을 이름으로 구분한다. namespace는 객체나 별도 메모리 소유자를 만들지 않는다.
NS_BEGIN(Client)

// 편집 세션은 목록을 소유하지 않는다. 설치 클립의 검색과 선택은 탐색기에 맡긴다.
class IWorkbenchAnimationBrowser
{
public:
	virtual bool Render(
		ISequencerDocument& document,
		COMPOSITION_CATEGORY category,
		const char* query,
		bool refresh,
		string& editStatus) = 0;

protected:
	~IWorkbenchAnimationBrowser() = default;
};

// 세션이 창을 직접 열지 않고 값 요청을 반환한다. shell이 Consume 호출 뒤 표시 정책을 적용하므로 문서와 창 배치의 의존을 분리한다.
// SequencerTool.cpp의 CSequencerTool::Apply_ViewRequest에서 지역 선언에 쓰는 형식이다.
struct COMPOSITION_WORKBENCH_VIEW_REQUEST final
{
	bool showResources = false;
	bool focusResources = false;
	bool expandResources = false;
	bool showActions = false;
	bool focusActions = false;
	bool maximizeSequencer = false;
	bool restoreSequencer = false;
	bool resetLayout = false;
	// Resources에서 상세 편집을 명시적으로 선택했을 때 닫힌 Details 창을 다시 연다.
	bool showDetails = false;
};

// 문서·draft·선택·저장은 각 보스 세션이 소유한다. 공용 shell은 최상위 창의 배치와 표시를 소유하고
// 선택한 세션에 한 프레임의 Begin, pane별 Render, End 호출을 전달한다.
// 저장·선택 변경을 지연하는 구현은 모든 pane가 이번 프레임의 행 참조를 놓은 뒤 이를 처리한다.
// C++의 별도 interface 문법이 아니라 virtual 함수로 호출 계약을 정한 추상 클래스다.
// shell은 이 타입만 알면 보스별 구현을 호출할 수 있다. 문서 구조까지 같은 상속 모델로 강제하지 않는다.
class ICompositionWorkbenchSession : public IBoxDetailSource
{
public:
	// 패널·선택 수명과 별개로 현재 문서의 편집 명령을 빌린다. 무비 패널은 자체 키 입력을 소유한다.
	virtual ISequencerDocument& Get_EditCommands() noexcept = 0;
	// 모든 패널이 행을 놓은 뒤 End_WorkbenchFrame 직전에 호출한다. 선택 검증·Undo·재생권은 세션이 처리한다.
	virtual bool Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION, string& status)
	{
		status = "This session does not support the requested action.";
		return false;
	}
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Deactivate
	// 호출자가 알림을 전달할 때 실행되는 훅이다. 이 구현은 별도 등록 상태를 변경하지 않는다.
	virtual void On_WorkbenchDeactivated()
	{
	}
	// = 0인 세 함수는 세션이 구현해야 한다. 비어 있는 기본 hook은 해당 기능이 없는 세션도 같은 호출 순서를 따르게 한다.
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Begin_EditFrame
	virtual void Begin_WorkbenchFrame() = 0;
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Render_Toolbar (pane에 PANE::TOOLBAR 전달)
	void Render_WorkbenchPane(COMPOSITION_WORKBENCH_PANE pane)
	{
		// 판단 1. COMPOSITION_WORKBENCH_PANE::DETAILS 상태에 들어온 경우의 동작은 Render 호출로 처리한다.
		if (pane == COMPOSITION_WORKBENCH_PANE::DETAILS)
		{
			CBoxDetail::Render(*this);
		}
		else
		{
			Render_ContentPane(pane);
		}
	}
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::End_EditFrame
	virtual void End_WorkbenchFrame() = 0;
	// 열린 패널 안에서만 검색 결과와 단축키 포커스를 공유한다. 예외나 재진입 후에는 원래 패널로 복귀한다.
	bool Render_ResourcesWithAnimationBrowser(
		IWorkbenchAnimationBrowser& browser, COMPOSITION_CATEGORY category, string& status)
	{
		ANIMATION_PANEL panel{browser, category, status};
		// 패널을 임시로 바꾼 구간의 이전 값을 기억한다. 그 구간이 끝나면 편집 화면을 진입 전 패널로 돌린다.
		struct RESTORE_PANEL
		{
			ANIMATION_PANEL*& slot;
			ANIMATION_PANEL* previous;
			~RESTORE_PANEL()
			{
				slot = previous;
			}
		} restore{m_pAnimationPanel, std::exchange(m_pAnimationPanel, &panel)};

		Render_WorkbenchPane(COMPOSITION_WORKBENCH_PANE::RESOURCES);
		return panel.focused;
	}

	void Render_WorkbenchAnimationResources(const char* query, bool refresh = false)
	{
		if (m_pAnimationPanel)
		{
			auto& panel = *m_pAnimationPanel;
			panel.focused |= panel.browser.Render(Get_EditCommands(), panel.category, query, refresh, panel.status);
		}
	}
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Apply_ViewRequest (반환값을 request에 저장)
	// 기본 워크벤치 세션은 소비할 뷰 요청이 없어 빈 요청을 반환한다. 별도 뷰 전환이 필요한 편집기가 재정의한다.
	virtual COMPOSITION_WORKBENCH_VIEW_REQUEST Consume_WorkbenchViewRequest()
	{
		return {};
	}
	// shell이 보스 항목을 고르면 여러 관문을 담당하는 세션은 표시 범위를 좁힌다. 단일 항목 세션은 기본 no-op을 사용한다.
	// 대표 호출 위치 · SequencerTool.cpp의 CSequencerTool::Select_Boss
	virtual void Select_WorkbenchBoss(COMPOSITION_WORKBENCH_BOSS)
	{
	}
	// 호출 위치 · SequencerTool.cpp의 CSequencerTool::Begin_EditFrame
	// 기본 워크벤치 세션은 대상을 직접 선택하지 않는다. 대상 선택을 관리하는 파생 세션이 이 훅을 구현한다.
	virtual void Select_WorkbenchTarget(COMPOSITION_WORKBENCH_TARGET)
	{
	}

protected:
	// 상세는 공용 진입에서 이미 소비했다. 나머지 패널만 각 세션에 보낸다.
	virtual void Render_ContentPane(COMPOSITION_WORKBENCH_PANE pane) = 0;

private:
	// Render_ResourcesWithAnimationBrowser가 반환되면 이 프레임의 참조를 해제한다.
	struct ANIMATION_PANEL final
	{
		IWorkbenchAnimationBrowser& browser;
		COMPOSITION_CATEGORY category;
		string& status;
		bool focused = false;
	};
	ANIMATION_PANEL* m_pAnimationPanel = nullptr;

public:
	// unique_ptr<ICompositionWorkbenchSession>가 소유하는 세션도 있어 base pointer를 통해 derived 소멸자를 호출할 수 있어야 한다.
	virtual ~ICompositionWorkbenchSession() = default;
};

// 발탄과 쿠크 형식 문서에 공통인 패널 배치만 제공한다. 편집 명령은 별도 문서 계약으로 전달한다.
class ICompositionTimelineSession : public ICompositionWorkbenchSession
{
protected:
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_ContentPane
	// Render_PatternInventory에 false를 인자로 전달한다.
	void Render_TimelinePane(const COMPOSITION_WORKBENCH_PANE pane)
	{
		// 판단 1. COMPOSITION_WORKBENCH_PANE::TOOLBAR은 Render_DocumentToolbar,
		// COMPOSITION_WORKBENCH_PANE::ACTIONS은 Render_PatternInventory에서 처리한다.
		switch (pane)
		{
		case COMPOSITION_WORKBENCH_PANE::TOOLBAR:
			Render_DocumentToolbar();
			break;
		case COMPOSITION_WORKBENCH_PANE::ACTIONS:
			Render_PatternInventory(false);
			break;
		case COMPOSITION_WORKBENCH_PANE::BOSS_PATTERN:
			Render_PatternInventory(true);
			break;
		case COMPOSITION_WORKBENCH_PANE::RESOURCES:
			Render_CompositionResources();
			break;
		case COMPOSITION_WORKBENCH_PANE::SEQUENCER:
			Render_DocumentTimeline();
			break;
		case COMPOSITION_WORKBENCH_PANE::DETAILS:
			break; // Render_WorkbenchPane이 먼저 처리한다.
		case COMPOSITION_WORKBENCH_PANE::PREVIEW:
			Render_PreviewTransport();
			break;
		case COMPOSITION_WORKBENCH_PANE::COUNT:
			break;
		}
	}

	// 호출 위치 · ICompositionTimelineSession::Render_TimelinePane
	virtual void Render_DocumentToolbar() = 0;
	// 호출 위치 · ICompositionTimelineSession::Render_TimelinePane
	virtual void Render_PatternInventory(bool bossPattern) = 0;
	// 호출 위치 · ICompositionTimelineSession::Render_TimelinePane
	virtual void Render_CompositionResources() = 0;
	// 호출 위치 · ICompositionTimelineSession::Render_TimelinePane
	virtual void Render_DocumentTimeline() = 0;
	// 호출 위치 · ICompositionTimelineSession::Render_TimelinePane
	virtual void Render_PreviewTransport() = 0;
};

NS_END
