#include "Client_Defines.h"
#include "ActionWorkbenchSessions.h"
#include "BalanceTool.h"
#include "ValtanBossTool.h"
#include "NetworkPlayerCommandSink.h"
#include "ValtanActionWorkbench.h"
#include "KoukuSaydonActionWorkbench.h"
#include "CharacterActionWorkbench.h"
#include "SequencerTool.h"
#include "Tools/Sequencer/SequencerAnimationBrowser.h"
#include "WorldObjectTool.h"
#include "KoukuSaydonBossTool.h"
#include "Level_KoukuSaydonArena.h"
#include "GameInstance.h"
#include "Profiler.h"

NS_BEGIN(Client)
// Balance 창은 요청 시점에만 파일을 읽는다.
void CActionWorkbenchSessions::Ensure_Balance(bool loadImmediately)
{
	// 판단 1. Animation의 준비 경로는 기존과 같이 지연 초기화를 선택한다.
	if (!m_Balance)
	{
		m_Balance = std::make_unique<CBalanceTool>(loadImmediately);
	}
}

void CActionWorkbenchSessions::Ensure_ValtanBoss()
{
	// 판단 1. m_ValtanBoss가 비어 있을 때만 CValtanBossTool를 만들어 단독 소유한다.
	if (!m_ValtanBoss)
	{
		m_ValtanBoss =
			std::make_unique<CValtanBossTool>(std::make_shared<CNetworkPlayerCommandSink>(), m_Balance.get());
	}
}

void CActionWorkbenchSessions::Ensure_KoukuBoss()
{
	// 판단 1. m_KoukuBoss가 비어 있을 때만 CKoukuSaydonBossTool를 만들어 단독 소유한다.
	if (!m_KoukuBoss)
	{
		m_KoukuBoss = std::make_unique<CKoukuSaydonBossTool>();
	}
}

void CActionWorkbenchSessions::Ensure_Valtan(CAnimation_Tool* animation)
{
	// 판단 1. m_Valtan가 비어 있을 때만 CValtanActionWorkbench를 만들어 단독 소유한다.
	if (m_Valtan)
	{
		return;
	}

	m_Valtan = std::make_unique<CValtanActionWorkbench>(animation, m_Balance.get(), m_ValtanBoss.get());

	// 판단 2. 시퀀서가 이미 열려 있으면 새 발탄 문서를 즉시 등록한다. 시퀀서를 나중에 여는 경로는 Ensure_Sequencer가 현재 세션을 등록한다.
	if (m_Sequencer)
	{
		m_Sequencer->Register_Session(COMPOSITION_CATEGORY::BOSS_VALTAN, m_Valtan.get());
	}
}

// 콜백 참조 위치 · CActionWorkbenchSessions::Ensure_KoukuPattern(ActionWorkbenchSessions.cpp), CActionWorkbenchSessions::Ensure_Sequence(ActionWorkbenchSessions.cpp)에서 호출할 함수의 참조를 인자로 전달한다.
bool CActionWorkbenchSessions::Resolve_ForwardPlacement(KOUKU_SAYDON_WORLD_PLACEMENT& placement, string& status)
{
	auto* arena = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. arena의 멤버 Try_Get_AuthoringForwardPlacement에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!arena)
	{
		status = "WORLD placement requires the KoukuSaydon arena.";
		return false;
	}

	float3_t position{};

	if (!arena->Try_Get_AuthoringForwardPlacement(position, status))
	{
		return false;
	}

	KOUKU_SAYDON_WORLD_PLACEMENT staged{};
	staged.Position = {position.x, position.y, position.z};
	placement = std::move(staged);

	return true;
}

// 활성 쿠크 아레나에서 월드 배치 위치를 구해 placement에 반영한다. 활성 레벨을 얻지 못하면 status만 갱신하고 실패한다.
// 콜백 참조 위치 · CActionWorkbenchSessions::Ensure_KoukuPattern(ActionWorkbenchSessions.cpp)에서 호출할 함수의 참조를 인자로 전달한다.
bool CActionWorkbenchSessions::Resolve_PatternPlacement(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, KOUKU_SAYDON_WORLD_PLACEMENT& placement, string& status)
{
	auto* arena = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. arena의 멤버 Try_Get_PatternWorldAppendPlacement에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!arena)
	{
		status = "WORLD placement requires the KoukuSaydon arena.";
		return false;
	}

	float3_t position{};

	if (!arena->Try_Get_PatternWorldAppendPlacement(
			pattern.strGateId,
			pattern.strTargetBossPlacementId,
			position,
			status))
	{
		return false;
	}

	KOUKU_SAYDON_WORLD_PLACEMENT staged{};
	staged.Position = {position.x, position.y, position.z};
	placement = std::move(staged);

	return true;
}

NS_END

// 전방 월드 배치는 두 문서가 같은 아레나를 조회한다.
CKoukuCompositionWorkbench& CActionWorkbenchSessions::CompositionWorkbench()
{
	// 판단 1. 워크벤치를 최초로 열 때 한 번 연결한다.
	if (!m_CompositionWorkbench)
	{
		m_CompositionWorkbench = std::make_unique<CKoukuCompositionWorkbench>();
		m_CompositionWorkbench->Set_WorldPlacementResolver(Resolve_ForwardPlacement);
	}

	return *m_CompositionWorkbench;
}

NS_BEGIN(Client)
CKoukuCompositionEditor* CActionWorkbenchSessions::KoukuPattern() const
{
	return m_CompositionWorkbench ? m_CompositionWorkbench->Find_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN)
								  : nullptr;
}

CKoukuCompositionEditor* CActionWorkbenchSessions::Sequence() const
{
	return m_CompositionWorkbench ? m_CompositionWorkbench->Find_Document(KOUKU_COMPOSITION_WORKSPACE::SEQUENCE)
								  : nullptr;
}

void CActionWorkbenchSessions::Set_ClassSelectionSession(unique_ptr<ICompositionWorkbenchSession> session)
{
	// 판단 1. 이전 무비 세션의 스크럽과 소유 재생을 닫은 뒤 새 세션의 수명에 등록 포인터를 맞춘다.
	if (m_ClassSelection)
	{
		m_ClassSelection->On_WorkbenchDeactivated();
	}

	if (m_Sequencer)
	{
		m_Sequencer->Register_Session(COMPOSITION_CATEGORY::MOVIE, session.get());
	}

	m_ClassSelection = std::move(session);
}

void CActionWorkbenchSessions::Ensure_KoukuPattern()
{
	if (KoukuPattern())
	{
		return;
	}

	auto& document = CompositionWorkbench().Open_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	document.Set_WorldAppendPlacementResolver(Resolve_PatternPlacement);

	if (m_Sequencer)
	{
		m_Sequencer->Register_Session(COMPOSITION_CATEGORY::BOSS_KOUKU, &document);
	}
}

void CActionWorkbenchSessions::Ensure_Sequence()
{
	if (Sequence())
	{
		return;
	}

	auto& document = CompositionWorkbench().Open_Document(KOUKU_COMPOSITION_WORKSPACE::SEQUENCE);

	if (m_Sequencer)
	{
		m_Sequencer->Register_Session(COMPOSITION_CATEGORY::SEQUENCE, &document);
	}
}

void CActionWorkbenchSessions::Ensure_Character(
	shared_ptr<CCharacterPreviewPanel> preview,
	shared_ptr<CEffectAuthoringSequencer> sequencer,
	CAnimation_Tool* animation)
{
	// 판단 1. m_Character가 비어 있을 때만 CCharacterActionWorkbench를 만들어 단독 소유한다.
	if (m_Character)
	{
		return;
	}

	m_Character = std::make_unique<CCharacterActionWorkbench>(std::move(preview), std::move(sequencer), animation);

	if (m_Sequencer)
	{
		m_Sequencer->Register_Session(COMPOSITION_CATEGORY::CHARACTER, m_Character.get());
	}
}

void CActionWorkbenchSessions::Ensure_Sequencer(CWorldObjectTool* worldObjects)
{
	// 판단 1. 시퀀서의 카테고리 표에는 각 소유자에서 빌린 세션만 등록한다.
	if (m_Sequencer)
	{
		return;
	}

	const auto& resources = CompositionWorkbench().Resources();

	// 두 객체를 먼저 준비한다. 설치 목록을 읽는 도중 실패하면 부분 구성된 창을 공개하지 않는다.
	auto browser = std::make_unique<CSequencerAnimationBrowser>(
		resources.ModelClips,
		resources.ModelStatus,
		[this]
		{
			// Render가 선택을 반영한 뒤 Update와 같은 표를 읽는다. 연결되지 않은 Character 탭에서도 선택·추가는 가능하다.
			for (const auto& route : Get_SequencerPreviewRoutes())
			{
				if (route.animationBrowser && route.workbench)
				{
					return true;
				}
			}

			return false;
		});
	auto shell = std::make_unique<CSequencerTool>(*browser);

	m_AnimationBrowser = std::move(browser);
	m_Sequencer = std::move(shell);
	m_Sequencer->Register_Session(COMPOSITION_CATEGORY::BOSS_VALTAN, m_Valtan.get());
	m_Sequencer->Register_Session(COMPOSITION_CATEGORY::BOSS_KOUKU, KoukuPattern());
	m_Sequencer->Register_Session(COMPOSITION_CATEGORY::CHARACTER, m_Character.get());
	m_Sequencer->Register_Session(COMPOSITION_CATEGORY::WORLD_OBJECT, worldObjects);
	m_Sequencer->Register_Session(COMPOSITION_CATEGORY::SEQUENCE, Sequence());
	m_Sequencer->Register_Session(COMPOSITION_CATEGORY::MOVIE, m_ClassSelection.get());
}

// m_Sequencer->Open에 COMPOSITION_WORKBENCH_TARGET::MOVIE를 인자로 전달한다. m_Sequencer에 Open를 호출해 화면이나 편집 세션을 연다. 입력에는 COMPOSITION_WORKBENCH_TARGET::MOVIE를 사용한다.
void CActionWorkbenchSessions::Open_SequencerForLevel(bool firstOpen)
{
	const auto level = Engine::CGameInstance::Get().Get_CurrentLevelID();

	if (firstOpen)
	{
		if (level == ETOUI(LEVEL::CHARACTER_SELECT))
		{
			m_Sequencer->Open(COMPOSITION_WORKBENCH_TARGET::MOVIE);
		}
		else
		{
			m_Sequencer->Open(
				level == ETOUI(LEVEL::KOUKUSAYDON_ARENA) ? COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON
														 : COMPOSITION_WORKBENCH_BOSS::VALTAN);
		}

		return;
	}

	const bool selectedValtan = m_Sequencer->Get_SelectedBoss() == COMPOSITION_WORKBENCH_BOSS::VALTAN;

	// 판단 1. 현재 선택이 보스일 때 레벨과 편집 대상을 맞춘다. 캐릭터 선택 레벨은 무비, 레이드 아레나는 해당 보스 문서를 연다.
	if (m_Sequencer->Is_BossSelected() && level == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		m_Sequencer->Open(COMPOSITION_WORKBENCH_TARGET::MOVIE);
	}
	else if (m_Sequencer->Is_BossSelected() && level == ETOUI(LEVEL::KOUKUSAYDON_ARENA) && selectedValtan)
	{
		m_Sequencer->Open(COMPOSITION_WORKBENCH_BOSS::KOUKU_SAYDON);
	}
	else if (m_Sequencer->Is_BossSelected() && level == ETOUI(LEVEL::VALTAN_ARENA) && !selectedValtan)
	{
		m_Sequencer->Open(COMPOSITION_WORKBENCH_BOSS::VALTAN);
	}
	else
	{
		m_Sequencer->Open();
	}
}

// 입력 status와 selection.id를 m_Valtan->Select_PatternById에 전달한다.
bool CActionWorkbenchSessions::Open_BossTimeline(const BOSS_TIMELINE_SELECTION& selection, string& status)
{
	// 판단 1. m_Sequencer의 멤버 Open_BossTimeline에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Sequencer)
	{
		status = "The sequencer is unavailable.";
		return false;
	}

	m_Sequencer->Open_BossTimeline(selection.boss);

	if (selection.boss == COMPOSITION_WORKBENCH_BOSS::VALTAN && m_Valtan)
	{
		return m_Valtan->Select_PatternById(selection.id, status);
	}

	if (selection.boss != COMPOSITION_WORKBENCH_BOSS::VALTAN && KoukuPattern())
	{
		return KoukuPattern()->Open_BossTimeline(selection, status);
	}

	status = "The selected boss workbench is unavailable.";

	return false;
}

void CActionWorkbenchSessions::Update_PublishJobs()
{
	// 판단 1. 저장·게시 작업은 창이 숨겨져도 진행된다. 변경 불가능한 Save receipt를 먼저 전달해 해당 로컬 소유자가 결과를 수용하게 한 뒤 Full DataOnly 작업을 확인한다.
	if (nullptr != m_Balance)
	{
		// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(),
		// "ImGui.Tool.Balance.Update_ValtanSaveJob");
		m_Balance->Update_EmbeddedPanel();

		if (m_Balance->Is_ValtanSaveJobBlockingAuthoring())
		{
			m_Balance->Update_ValtanSaveJob();
		}
	}

	if (m_Valtan && m_Valtan->Has_PendingSave())
	{
		Update_ValtanSave();
	}

	if (auto* sequence = Sequence(); sequence && sequence->Has_BackgroundProcess())
	{
		sequence->Tick_Background();
	}

	if (m_Balance && m_Balance->Is_ServerRuntimeSetPublishRunning())
	{
		// Engine::CProfilerScope toolScope(CGameInstance::Get().Get_Profiler(),
		// "ImGui.Tool.Balance.Update_ServerRuntimeSetPublishJob");
		m_Balance->Update_ServerRuntimeSetPublishJob();
	}
}

// 보스 합성 편집기를 여는 두 도구의 라우팅 정보를 고정 배열로 돌려준다.
array<SEQUENCER_PREVIEW_ROUTE, 2> CActionWorkbenchSessions::Get_SequencerPreviewRoutes() const
{
	const bool bossSelected = m_Sequencer && m_Sequencer->Is_BossSelected();
	const bool sequenceSelected =
		m_Sequencer && m_Sequencer->Get_SelectedTarget() == COMPOSITION_WORKBENCH_TARGET::SEQUENCE;

	return {
		{{DEBUG_TOOL::SEQUENCER,
		  KoukuPattern(),
		  bossSelected ? AnimationBrowser() : nullptr,
		  bossSelected && m_Sequencer->Uses_ValtanSession()},
		 {DEBUG_TOOL::SEQUENCER_BENCHMARK, Sequence(), sequenceSelected ? AnimationBrowser() : nullptr, false}}};
}

// 열려 있는 발탄 패턴 도구가 있을 때 저장 상태를 갱신한다.
void CActionWorkbenchSessions::Update_ValtanSave()
{
	// 판단 1. m_Valtan의 멤버 Update_SaveState에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_Valtan)
	{
		return;
	}

	// Engine::CProfilerScope scope(Engine::CGameInstance::Get().Get_Profiler(), "ImGui.Tool.ValtanComposition.Update_SaveState");
	m_Valtan->Update_SaveState();
}

// BossTool 버튼은 게시 요청만 전달한다. 같은 패턴 세션이 종료 상태를 수거할 때까지
// 창을 숨겨도 작업을 진행하며 기존 문서의 dirty/게시 중 검사를 먼저 통과해야 시작한다.
void CActionWorkbenchSessions::Update_KoukuPublish(string& status, ISequencerAuthoringCommands& commands)
{
	auto* const boss = m_KoukuBoss.get();

	if (boss && boss->Consume_PublishRequest())
	{
		if (!commands.Prepare_SequencePublish() || !KoukuPattern())
		{
			status = "The Composition publisher workspace could not initialize.";
		}
		// 판단 1. 편집 중인 패턴에 게시 결과를 다시 읽으면 저장 전 수정이 사라질 수 있다. 현재 문서가 깨끗하고 이전 게시가 끝난 경우에만 다음 요청을 받는다.
		else if (KoukuPattern()->Is_Dirty() || KoukuPattern()->Is_PublishRunning())
		{
			status = "Save Composition edits and wait for the current publish before publishing Pattern Flow.";
		}
		else if (KoukuPattern()->Reload(status))
		{
			m_bFlowPublishPending = KoukuPattern()->Publish_AllPatterns(status);
		}

		boss->Set_Status(status);
	}

	if (!KoukuPattern())
	{
		return;
	}

	if (KoukuPattern()->Has_BackgroundProcess())
	{
		KoukuPattern()->Tick_Background();
	}

	if (m_bFlowPublishPending && !KoukuPattern()->Is_PublishRunning())
	{
		m_bFlowPublishPending = false;
		status = KoukuPattern()->Get_Status();

		if (boss)
		{
			boss->Set_Status(status);
		}
	}

	if (KoukuPattern()->Consume_ProductInventoryRefreshRequest() && boss)
	{
		(void)boss->Reload(status);
	}
}

// m_Character에 On_LevelChanged를 호출해 레벨 전환을 통지한다.
void CActionWorkbenchSessions::On_LevelChanged()
{
	if (m_Character)
	{
		m_Character->On_LevelChanged();
	}

	if (m_Valtan)
	{
		m_Valtan->On_LevelChanged();
	}
}

void CActionWorkbenchSessions::Release_SequencerAndBossPreviews()
{
	m_Sequencer.reset();
	m_AnimationBrowser.reset();
	m_ClassSelection.reset();

	if (m_CompositionWorkbench)
	{
		m_CompositionWorkbench->Close_Document(KOUKU_COMPOSITION_WORKSPACE::SEQUENCE);
	}

	if (!KoukuPattern())
	{
		m_CompositionWorkbench.reset();
	}

	m_Valtan.reset();
}

void CActionWorkbenchSessions::Release_Character()
{
	// 판단 1. 시퀀서는 캐릭터 세션을 빌려 쓴다. 세션의 소유 포인터를 비우기 전에 등록을 해제해 다음 편집 프레임에 만료된 주소가 남지 않게 한다.
	if (m_Sequencer)
	{
		m_Sequencer->Register_Session(COMPOSITION_CATEGORY::CHARACTER, nullptr);
	}

	m_Character.reset();
}

// m_KoukuPattern의 참조를 해제한다. m_bFlowPublishPending를 false로 되돌린다.
void CActionWorkbenchSessions::Release_KoukuPattern()
{
	if (m_Sequencer)
	{
		m_Sequencer->Register_Session(COMPOSITION_CATEGORY::BOSS_KOUKU, nullptr);
	}

	if (m_CompositionWorkbench)
	{
		m_CompositionWorkbench->Close_Document(KOUKU_COMPOSITION_WORKSPACE::PATTERN);
	}

	// 판단 1. 공용 시퀀서가 열린 동안 설치 clip 목록의 주소를 보존한다.
	if (!Sequence() && !m_Sequencer)
	{
		m_CompositionWorkbench.reset();
	}

	m_bFlowPublishPending = false;
}

// m_Balance, m_KoukuBoss, m_ValtanBoss의 참조를 해제한다.
void CActionWorkbenchSessions::Release_BossTools()
{
	m_Balance.reset();
	m_KoukuBoss.reset();
	m_ValtanBoss.reset();
}
// CActionWorkbenchSessions의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
CActionWorkbenchSessions::CActionWorkbenchSessions() = default;
CActionWorkbenchSessions::~CActionWorkbenchSessions() = default;
NS_END
