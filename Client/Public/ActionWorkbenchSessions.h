#pragma once

#include "Client_StdDefines.h"
#include "DeveloperToolCommands.h"
#include "DeveloperToolId.h"

NS_BEGIN(Client)

struct BOSS_TIMELINE_SELECTION;
struct KOUKU_SAYDON_COMPOSITION_PATTERN;
struct KOUKU_SAYDON_WORLD_PLACEMENT;

class CAnimation_Tool;
class CBalanceTool;
class CCharacterActionWorkbench;
class CCharacterPreviewPanel;
class CEffectAuthoringSequencer;
class CKoukuCompositionEditor;
class CKoukuCompositionWorkbench;
using CKoukuSaydonActionWorkbench = CKoukuCompositionEditor;
class ICompositionWorkbenchSession;
class CKoukuSaydonBossTool;
class CSequencerTool;
class CSequencerAnimationBrowser;
class CValtanActionWorkbench;
class CValtanBossTool;
class CWorldObjectTool;

// 두 작업창은 한 프레임 동안 같은 패턴·독립 시퀀스 목록을 차용한다. 슬롯의 실제 창과 게시 큐는 이 객체가 소유한다.
// Update_SequencerPreviewRoute가 현재 선택된 문서의 재생 요청과 브라우저를 한 프레임 차용한다.
struct SEQUENCER_PREVIEW_ROUTE final
{
	DEBUG_TOOL owner;
	CKoukuCompositionEditor* workbench;
	CSequencerAnimationBrowser* animationBrowser;
	bool usesValtanSession;
};

// 공용 시퀀서 창이 빌리는 편집 세션을 소유한다. 쿠크 패턴과 독립 시퀀스는
// 같은 편집기 타입으로 문서마다 초안·선택·미리보기 시계를 독립적으로 보유한다.
class CActionWorkbenchSessions final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CActionWorkbenchSessions& operator=(const CActionWorkbenchSessions&) = delete;
	CActionWorkbenchSessions();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CActionWorkbenchSessions(const CActionWorkbenchSessions&) = delete;
	~CActionWorkbenchSessions();

	// Animation과 재생 브리지가 현재 열린 세션만 차용한다. 생성 시기와 서버 명령 sink는 이 도메인이 결정한다.
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Balance
	CBalanceTool* Balance() const
	{
		return m_Balance.get();
	}
	// 대표 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Execute
	// m_ValtanBoss이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CValtanBossTool* ValtanBoss() const
	{
		return m_ValtanBoss.get();
	}
	// 대표 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Execute
	// m_KoukuBoss이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CKoukuSaydonBossTool* KoukuBoss() const
	{
		return m_KoukuBoss.get();
	}
	// 대표 호출 위치 · ToolWorkspace.cpp의 CToolWorkspace::Ensure_Animation
	void Ensure_Balance(bool loadImmediately = true);
	// 대표 호출 위치 · ToolWorkspace.cpp의 CToolWorkspace::Ensure_Animation
	void Ensure_ValtanBoss();
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	void Ensure_KoukuBoss();
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	// m_Valtan이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CValtanActionWorkbench* Valtan() const
	{
		return m_Valtan.get();
	}
	// 두 조회는 같은 워크벤치가 소유하는 서로 다른 문서 주소를 반환한다.
	CKoukuCompositionEditor* KoukuPattern() const;
	CKoukuCompositionEditor* Sequence() const;
	CKoukuCompositionWorkbench& CompositionWorkbench();
	void Set_ClassSelectionSession(unique_ptr<ICompositionWorkbenchSession> session);
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Sequencer
	// m_Character이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CCharacterActionWorkbench* Character() const
	{
		return m_Character.get();
	}
	// 대표 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Claim
	// m_Sequencer이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CSequencerTool* Sequencer() const
	{
		return m_Sequencer.get();
	}
	// shell과 함께 준비·해제한다. Update는 이 브라우저로 설치 clip의 요청과 마지막 재생 표본을 교환한다.
	CSequencerAnimationBrowser* AnimationBrowser() const
	{
		return m_AnimationBrowser.get();
	}

	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	void Ensure_Valtan(CAnimation_Tool* animation);
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Ensure_KoukuPatternSession
	void Ensure_KoukuPattern();
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	void Ensure_Sequence();
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Ensure_CharacterCompositionSession
	void Ensure_Character(
		shared_ptr<CCharacterPreviewPanel> preview,
		shared_ptr<CEffectAuthoringSequencer> sequencer,
		CAnimation_Tool* animation);
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	void Ensure_Sequencer(CWorldObjectTool* worldObjects);
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	void Open_SequencerForLevel(bool firstOpen);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Open_BossTimeline
	bool Open_BossTimeline(const BOSS_TIMELINE_SELECTION& selection, string& status);

	// 창 가시성과 무관한 저장·게시 진행과 입력이 필요한 미리보기 갱신을 분리한다.
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_PublishJobs
	void Update_PublishJobs();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_SequencerPreview (반환값을 routes에 저장)
	array<SEQUENCER_PREVIEW_ROUTE, 2> Get_SequencerPreviewRoutes() const;
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_PublishJobs
	void Update_ValtanSave();
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Update_Publish
	void Update_KoukuPublish(string& status, ISequencerAuthoringCommands& commands);
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Sync_ActiveLevel
	void On_LevelChanged();

	// MainApp은 외부 차용자가 사라지는 순서에 맞춰 시퀀서 창과 각 세션을 놓는다.
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Release_SequencerAndBossPreviews();
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Release_Character();
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Release_KoukuPattern();
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Release_BossTools();

private:
	// 월드 리소스를 추가할 때 활성 아레나에서만 기획 위치를 구한다. 실패하면 이전 placement를 유지한다.
	static // 저작 중인 관문의 위치는 현재 아레나에서 차용한다. 위치 조회 실패 시 편집 중인 배치를 보존한다.
		bool Resolve_ForwardPlacement(KOUKU_SAYDON_WORLD_PLACEMENT& placement, string& status);
	static bool Resolve_PatternPlacement(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, KOUKU_SAYDON_WORLD_PLACEMENT& placement, string& status);

	// 발탄 창과 편집기는 Balance를 차용한다. 명시적 종료와 별도로 소멸자에서도 차용자부터 정리된다.
	unique_ptr<CBalanceTool> m_Balance;
	// 각 편집 세션은 작업대가 단독 소유한다. Release_BossTools와 Release_SequencerAndBossPreviews가 도메인별로 닫으므로 패널이 얻은 포인터로 세션을 해제할 수 없다.
	unique_ptr<CValtanBossTool> m_ValtanBoss;
	unique_ptr<CKoukuSaydonBossTool> m_KoukuBoss;
	unique_ptr<CValtanActionWorkbench> m_Valtan;
	unique_ptr<CKoukuCompositionWorkbench> m_CompositionWorkbench;
	unique_ptr<ICompositionWorkbenchSession> m_ClassSelection;
	unique_ptr<CCharacterActionWorkbench> m_Character;
	// 선언 역순으로 창 → 탐색기 → CompositionWorkbench의 설치 목록을 정리한다.
	unique_ptr<CSequencerAnimationBrowser> m_AnimationBrowser;
	unique_ptr<CSequencerTool> m_Sequencer;
	bool m_bFlowPublishPending = false;

};
NS_END
