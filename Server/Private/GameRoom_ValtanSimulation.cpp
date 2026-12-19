// 발탄 개체의 Brain 진행을 단계 동작·이동·타격·부착 처리와 연결해 룸의 전투 상태를 갱신한다.

#include "GameRoom.h"
#include "Server_Defines.h"
#include "GameRoom_Internal.h"
#include "BossCombatRuntime.h"
#include "Gameplay/CombatCollisionContract.h"
#include "ValtanBrain.h"

using namespace GameRoomDetail;

NS_BEGIN(LostArk::Server)
// Brain이 제안한 상태에서 실행 식별자가 바뀌어야 EXIT/ENTER를 확정한다.
// stage 시각·ID만 바뀌면 지형/기둥 진입만 갱신하며, 부활 대기 시계 보정은 이 판정에서 제외한다.
enum class VALTAN_STAGE_CHANGE
{
	NONE,
	STAGE_TIMELINE,
	ACTION_TRANSITION
};

// 호출 · CGameRoom::Update_ValtanWorldEntity
static VALTAN_STAGE_CHANGE Resolve_ValtanStageChange(
	const SERVER_WORLD_ENTITY& previous, const SERVER_WORLD_ENTITY& current)
{
	// 판단 1. 패턴 실행 번호·단계 인덱스·동작 식별자가 바뀌면 동작 사이 전환이다. 같은 동작에서 단계 타임라인만 바뀐 경우는 뒤에서 별도로 분류한다.
	if (previous.iPatternSequence != current.iPatternSequence ||
		previous.iPatternStageIndex != current.iPatternStageIndex || previous.strPatternId != current.strPatternId ||
		previous.strActionId != current.strActionId)
	{
		return VALTAN_STAGE_CHANGE::ACTION_TRANSITION;
	}

	if (previous.strPatternStageId != current.strPatternStageId)
	{
		return VALTAN_STAGE_CHANGE::STAGE_TIMELINE;
	}

	if (previous.iActionStartTick != current.iActionStartTick && !previous.bAutomaticPatternSequencePausedForRevive &&
		!current.bAutomaticPatternSequencePausedForRevive)
	{
		return VALTAN_STAGE_CHANGE::STAGE_TIMELINE;
	}

	return VALTAN_STAGE_CHANGE::NONE;
}

static bool Has_Trigger(
	const vector<BOSS_PATTERN_STAGE_ACTION>& entries, const BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger)
{
	for (const auto& action : entries)
	{
		if (action.eTrigger == trigger && (action.eKind == BOSS_PATTERN_STAGE_ACTION_KIND::RELEASE_GRABBED_PLAYERS ||
										   action.eKind == BOSS_PATTERN_STAGE_ACTION_KIND::DAMAGE_GRABBED_PLAYERS ||
										   action.eKind == BOSS_PATTERN_STAGE_ACTION_KIND::EXECUTE_GRABBED_PLAYERS))
		{
			return true;
		}
	}

	return false;
}

// 실패한 잡기 단계는 부착을 보존한다. EXIT와 ENTER가 각각 소유한 게시 revision에서 동작을 찾는다.
// 호출 · CGameRoom::Commit_ValtanStageTransition
static bool Has_GrabbedPlayerStageAction(
	const CGameplayCatalogGenerations& generations,
	const string& encounterId,
	const SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger)
{
	if (boss.strPatternId.empty() || boss.strActionId.empty())
	{
		return false;
	}

	const CGameplayCatalog* catalog = generations.Resolve(boss.PinnedDefinitionRevision);
	const auto* patterns = catalog ? catalog->Find_BossPatterns(encounterId) : nullptr;

	if (!patterns)
	{
		return false;
	}

	for (const auto& pattern : *patterns)
	{
		// 판단 1. 보스의 현재 패턴에 속하는 단계만 다음으로 조사한다. 같은 동작 이름이라도 다른 패턴에 속한 잡기 동작을 실패 복구 근거로 쓰지 않는다.
		if (pattern.strPatternId != boss.strPatternId)
		{
			continue;
		}

		for (const auto& stage : pattern.Stages)
		{
			if (stage.strActionId != boss.strActionId)
			{
				continue;
			}

			return Has_Trigger(stage.Actions, trigger);
		}
	}

	return false;
}

NS_END

namespace ranges = std::ranges;

NS_BEGIN(LostArk::Server)

bool CGameRoom::Has_ActiveCombatObject(
	const vector<SERVER_COMBAT_OBJECT>& entries,
	SERVER_WORLD_ENTITY& entity,
	const string& previousPatternId,
	const uint32_t previousPatternSequence)
{
	for (const auto& object : entries)
	{
		if (object.iSourceNetEntityId == entity.iNetEntityId &&
			object.LiveState.strOwnerPatternId == previousPatternId &&
			object.LiveState.iOwnerPatternSequence == previousPatternSequence && object.fRemainingMilliseconds > 0.f)
		{
			return true;
		}
	}

	return false;
}

const BOSS_PATTERN_DEFINITION* CGameRoom::Find_PreviousPatternFinale(
	const string& previousPatternId, const vector<BOSS_PATTERN_DEFINITION>*& definitions)
{
	const auto found = ranges::find(
		definitions->begin(),
		definitions->end(),
		previousPatternId,
		&BOSS_PATTERN_DEFINITION::strPatternId);

	return found == definitions->end() ? nullptr : &*found;
}

//본체 순회가 호출하는 발탄 한 개체 갱신. Brain의 제안 상태를 stage transaction과 연결하며
//실패 시 원래 rollback·부착 보존 정책을 적용하고 false로 이후 개체 처리를 중단한다.
// 호출 · CGameRoom::Update_BossWorldEntity(GameRoom_BossSimulation.cpp)
bool CGameRoom::Update_ValtanWorldEntity(
	SERVER_WORLD_ENTITY& entity, const float fixedDeltaSeconds, const uint32_t updateTick)
{
	//실행 시작 revision의 정의를 차용. 갱신된 Catalog로 실행 중 규칙을 바꾸지 않는다.
	const CGameplayCatalog* occurrenceCatalog = Resolve_ValtanGameplayCatalog(entity);

	if (nullptr == occurrenceCatalog)
	{
		m_strStatus = "Valtan occurrence pinned gameplay generation is missing";
		Release_WorldBossAttachments(entity, updateTick);
		Mark_RuntimeFailure("world-update.valtan-pinned-generation");
		return false;
	}

	//유령 재등장 대기 중에는 Brain을 멈추고 소유한 숨김·무적 latch만 정리
	bool updateValtanBrain = true;
	const bool ghostRelocationOwnerAlive =
		entity.bGhostPhasePatternLoopActive && LostArk::Shared::INVALID_NET_ENTITY_ID == entity.iOwnerBossNetEntityId &&
		"BOSS_VALTAN" == entity.strArchetypeId && 3u == entity.iPhase && 0u != entity.iCurrentHp &&
		SERVER_ENTITY_ACTION::DEAD != entity.eAction && entity.strPatternId.empty();

	if ((entity.bGhostRepositionPending || entity.bGhostRelocationRetryPending) && !ghostRelocationOwnerAlive)
	{
		/* 사망·초기화·식별자 교체는 정상적인 취소 조건이다.
		소유권이 일치하는 상태만 정리하고 방은 계속 진행한다. */
		Clear_ValtanGhostRelocationState(entity);
	}

	if (entity.bGhostRelocationRetryPending)
	{
		updateValtanBrain = false;

		if (Has_ReachedServerTick(updateTick, entity.iGhostRelocationRetryTick) &&
			!Begin_ValtanGhostRelocation(entity, *occurrenceCatalog, updateTick))
		{
			/* 정의나 플래그가 일시적으로 충돌하면 현재 보이는 자세를 보존하고 재시도한다.
			상태를 판별할 수 없을 때 다른 기믹의 플래그를 지우지 않는다. */
			entity.bGhostRelocationRetryPending = true;
			entity.iGhostRelocationRetryTick = Add_ServerTicksSkippingReservedZero(updateTick, 1u);
			m_strStatus = "Valtan ghost relocation retry deferred";
		}
	}

	if (entity.bGhostRepositionPending)
	{
		const bool relocationLatchValid =
			ghostRelocationOwnerAlive && entity.bGhostRelocationOwnsInvulnerableFlag &&
			entity.bGhostRelocationOwnsHiddenFlag &&
			CBossCombatRuntime::Has_Flag(entity.BossCombat, SERVER_BOSS_COMBAT_FLAG::INVULNERABLE) &&
			CBossCombatRuntime::Has_Flag(entity.BossCombat, SERVER_BOSS_COMBAT_FLAG::GHOST_HIDDEN) &&
			0u != entity.iGhostReappearTick;

		// 판단 1. 유령 재배치의 기준 상태가 바뀌면 이전 보정을 지운다. 소유자가 계속 살아 있을 때만 새 조건으로 재시도하도록 남긴다.
		if (!relocationLatchValid)
		{
			Clear_ValtanGhostRelocationState(entity);

			if (ghostRelocationOwnerAlive)
			{
				entity.bGhostRelocationRetryPending = true;
				entity.iGhostRelocationRetryTick = Add_ServerTicksSkippingReservedZero(updateTick, 1u);
				updateValtanBrain = false;
			}

			m_strStatus = "Valtan ghost relocation latch was safely cancelled";
		}
		else if (Has_ReachedServerTick(updateTick, entity.iGhostReappearTick))
		{
			Clear_ValtanGhostRelocationState(entity);
			updateValtanBrain = true;
		}
		else
		{
			/* 완료 틱이 숨김 자세를 이미 복제했다. 다음 틱에
			렌더·무적 상태를 해제한 뒤 순서 선택기가 다음
			패턴을 시작하도록 한다. */
			updateValtanBrain = false;
		}
	}

	if (updateValtanBrain && !Prepare_ValtanPatternIdTestBeforeBrain(entity))
	{
		return true;
	}

	// Brain 갱신 직전 상태 하나를 비교·접촉 시작점·실패 복구에 함께 사용한다.
	const SERVER_WORLD_ENTITY bossBeforeBrain = entity;
	const string& previousPatternId = bossBeforeBrain.strPatternId;
	const uint32_t previousPatternSequence = bossBeforeBrain.iPatternSequence;

	if (updateValtanBrain)
	{
		updateValtanBrain = Prepare_ValtanFightPageBeforeBrain(entity, updateTick);
	}

	if (updateValtanBrain)
	{
		updateValtanBrain = Prepare_ValtanTimelineRowBeforeBrain(entity, updateTick);
	}

	if (updateValtanBrain)
	{
		Advance_ValtanPatternBrain(entity, *occurrenceCatalog, fixedDeltaSeconds, updateTick);
	}

	if (!previousPatternId.empty() && entity.strPatternId.empty() &&
		SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == entity.PatternTerminalReceipt.eResult)
	{
		const auto& objects = m_CombatObjectRuntime.Get_LiveObjects();

		const bool independentEffectStillRunning =
			Has_ActiveCombatObject(objects, entity, previousPatternId, previousPatternSequence);

		/* 잔여 재생 시간과 생성 시점의 불변 자세는 객체가 소유한다. 앞의
		연출이 끝났을 때 후속 실행 전에 추적 대기를 끼우지 않는다. */
		if (independentEffectStillRunning && !entity.PendingPatternFollowup.Is_Pending() &&
			0u == entity.iPatternFollowupDepth)
		{
			entity.iAutomaticPatternSequencePursuitTicksRemaining = 0u;
		}
	}

	//종료 영수증이 현재 실행과 일치할 때만 발악 반복을 이어 붙임
	bool finaleCycleRestarted = false;

	// 판단 2. 주인 보스의 기존 패턴이 끝난 경계에서만 해당 발생이 사용한 카탈로그로 피날레를 찾는다. 일반 보스나 종속 보스의 다른 종료를 유령 반복 시작으로 오인하지 않는다.
	if (updateValtanBrain && LostArk::Shared::INVALID_NET_ENTITY_ID == entity.iOwnerBossNetEntityId &&
		!previousPatternId.empty() && entity.strPatternId.empty() && 0u != entity.iCurrentHp &&
		!entity.bMechanicLedgerRequiresReset &&
		SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == entity.PatternTerminalReceipt.eResult &&
		entity.PatternTerminalReceipt.iPatternSequence == previousPatternSequence)
	{
		const auto* definitions = occurrenceCatalog->Find_BossPatterns(entity.strEncounterId);

		const auto finale =
			nullptr == definitions ? nullptr : Find_PreviousPatternFinale(previousPatternId, definitions);
		bool stopRequested = entity.bAutomaticPatternSequenceTestHold;
		stopRequested =
			stopRequested ||
			(m_ValtanNextPattern.Get_Reservation() &&
			 m_ValtanNextPattern.Get_Reservation()->iBossEntityId == entity.iNetEntityId) ||
			(Is_ValtanPatternFlowRunning() && m_ValtanPatternFlowTest.iBossEntityId == entity.iNetEntityId &&
			 m_ValtanPatternFlowTest.bStopAfterCurrent);

		// 판단 2-1. 정지 요청이 없고 유령 포탈 반복으로 확정되면 이전 회전 커서를 유지한 채 피날레를 진행한다. 내부 반복이 상위 회전 항목을 하나 더 소비하지 않게 한다.
		if (!stopRequested && nullptr != finale && BOSS_PATTERN_FINALE_KIND::GHOST_PORTAL_LOOP == finale->Finale.eKind)
		{
			entity.iRotationStepIndex = bossBeforeBrain.iRotationStepIndex;
			entity.bAutomaticPatternSequenceStepRunning = bossBeforeBrain.bAutomaticPatternSequenceStepRunning;
			entity.iAutomaticPatternSequencePursuitTicksRemaining = 0u;

			if (!m_ValtanBrain.Restart_FinaleCycle(entity, m_Players, *finale, updateTick))
			{
				entity = bossBeforeBrain;
				m_strStatus = "Finale cycle identity space is exhausted";
				Mark_RuntimeFailure("world-update.finale-cycle-restart");
				return false;
			}

			for (auto& mechanic : entity.MechanicOccurrences)
			{
				if (mechanic.strPatternId != previousPatternId)
				{
					continue;
				}

				mechanic.eState = SERVER_BOSS_MECHANIC_STATE::ACTIVE;
				mechanic.iPatternSequence = entity.iPatternSequence;
				mechanic.iFinishedTick = 0u;
			}

			finaleCycleRestarted = true;
		}
	}

	const VALTAN_STAGE_CHANGE stageChange = Resolve_ValtanStageChange(bossBeforeBrain, entity);

	if (stageChange == VALTAN_STAGE_CHANGE::ACTION_TRANSITION &&
		!Commit_ValtanStageTransition(entity, bossBeforeBrain, updateTick))
	{
		return false;
	}

	//부활 패턴 완료 뒤 유령 반복을 활성화하고 다음 순번을 정리
	const bool completedRespawn =
		stageChange == VALTAN_STAGE_CHANGE::ACTION_TRANSITION &&
		LostArk::Shared::WORLD_ID::VALTAN_ARENA == m_eWorldId &&
		LostArk::Shared::INVALID_NET_ENTITY_ID == entity.iOwnerBossNetEntityId &&
		"BOSS_VALTAN" == entity.strArchetypeId && "boss.valtan.center" == entity.strPlacementId &&
		"VALTAN_GHOST_RESPAWN_AUDITION" == previousPatternId && entity.strPatternId.empty() &&
		SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == entity.PatternTerminalReceipt.eResult &&
		entity.PatternTerminalReceipt.iPatternSequence == previousPatternSequence;

	if (completedRespawn && !Activate_ValtanGhostPhaseLoop(entity, *occurrenceCatalog))
	{
		Release_WorldBossAttachments(entity, updateTick);
		Mark_RuntimeFailure("world-update.ghost-phase-loop-activation");
		return false;
	}

	const bool completedDirectGhostLoopStep =
		entity.bGhostPhasePatternLoopActive && !previousPatternId.empty() && entity.strPatternId.empty() &&
		!entity.PendingPatternFollowup.Is_Pending() &&
		SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == entity.PatternTerminalReceipt.eResult &&
		entity.PatternTerminalReceipt.iPatternSequence == previousPatternSequence &&
		std::find(
			entity.GhostPhasePatternSequence.PatternIds.begin(),
			entity.GhostPhasePatternSequence.PatternIds.end(),
			previousPatternId) != entity.GhostPhasePatternSequence.PatternIds.end();
	const bool completedGhostLoopOutcomeGroup =
		entity.bGhostPhasePatternLoopActive && !previousPatternId.empty() && entity.strPatternId.empty() &&
		!entity.PendingPatternFollowup.Is_Pending() && bossBeforeBrain.iPatternFollowupDepth > 0u &&
		0u != bossBeforeBrain.iPatternFollowupRootSequence && bossBeforeBrain.iRotationStepIndex > 0u &&
		bossBeforeBrain.iRotationStepIndex <= bossBeforeBrain.GhostPhasePatternSequence.PatternIds.size() &&
		!bossBeforeBrain.bAutomaticPatternSequenceStepRunning &&
		SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == entity.PatternTerminalReceipt.eResult &&
		entity.PatternTerminalReceipt.iPatternSequence == previousPatternSequence &&
		entity.PatternTerminalReceipt.iRootPatternSequence == bossBeforeBrain.iPatternFollowupRootSequence;
	const bool completedGhostLoopStep = completedDirectGhostLoopStep || completedGhostLoopOutcomeGroup;

	if (completedGhostLoopStep)
	{
		entity.iAutomaticPatternSequencePursuitTicksRemaining = 0u;

		if (entity.iRotationStepIndex >= entity.GhostPhasePatternSequence.PatternIds.size())
		{
			entity.iRotationStepIndex = 0u;
		}
	}

	if (!previousPatternId.empty() && previousPatternId != entity.strPatternId)
	{
		/* 패턴이 붙잡은 모든 플레이어의 부착은 그 패턴이 소유한다. 정의
		오류로 종료 때 해제 동작이 빠져도 다음 패턴에 소유권이 남지
		않도록 풀어 준다. */
		Release_WorldBossAttachments(entity, updateTick);
	}

	if (!previousPatternId.empty() && SERVER_ENTITY_ACTION::IDLE != bossBeforeBrain.eAction &&
		SERVER_ENTITY_ACTION::IDLE == entity.eAction)
	{
		/* 기믹 초기화 플래그는 스테이지 식별자를 유지한 채 모션을
		중단할 수 있다. 액션이 중단될 때에도 부착 상태를 정리한다. */
		Release_WorldBossAttachments(entity, updateTick);
	}

	if (!Apply_ValtanStageWorldContacts(
			entity,
			bossBeforeBrain,
			stageChange != VALTAN_STAGE_CHANGE::NONE,
			updateValtanBrain,
			updateTick))
	{
		return false;
	}

	// 판단 3. 돌진의 벽 접촉·지형 파괴·후속 stage 확정을 같은 순서로 완료
	if (!Update_ValtanStageMotion(entity, *occurrenceCatalog, fixedDeltaSeconds, updateTick))
	{
		return false;
	}

	if (finaleCycleRestarted && m_ValtanPatternIdTest.iBossEntityId == entity.iNetEntityId &&
		VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == m_ValtanPatternIdTest.ePhase &&
		m_ValtanPatternIdTest.iExpectedPatternSequence == previousPatternSequence)
	{
		m_ValtanPatternIdTest.iExpectedPatternSequence = entity.iPatternSequence;
		Queue_ValtanPatternIdTestLifecycle(LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE::ACTIVE);
	}

	if (updateValtanBrain)
	{
		Restore_ValtanTimelineRowAfterBrain(entity, updateTick);
	}

	if (updateValtanBrain)
	{
		Refresh_ValtanPatternFlowState(entity);
	}

	/* 디버그 컨트롤러는 위의 루트 그룹 완료 기록을 소비한다. 제품에는
	   컨트롤러가 없어 같은 Brain 갱신 직후 마지막 자식용 기록을
	   정리한다. 최종 완료 기록에는 불변 루트 식별자를 보존한다. */
	if (entity.strPatternId.empty() && !entity.PendingPatternFollowup.Is_Pending() &&
		entity.iPatternFollowupDepth > 0u &&
		SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == entity.PatternTerminalReceipt.eResult &&
		entity.PatternTerminalReceipt.iPatternSequence == previousPatternSequence &&
		entity.PatternTerminalReceipt.iRootPatternSequence == entity.iPatternFollowupRootSequence)
	{
		entity.iPatternFollowupDepth = 0u;
		entity.iPatternFollowupRootSequence = 0u;
	}

	if (LostArk::Shared::INVALID_NET_ENTITY_ID == entity.iOwnerBossNetEntityId && entity.strPatternId.empty() &&
		occurrenceCatalog->Get_ActiveRevision() == m_GameplayCatalog.Get_ActiveRevision())
	{
		/* Brain이 확인한 뒤에만 활성 실행 식별자를
		게시한다. 이전 실행이 이 틱에 끝났으면 고정한 세대를 한
		경계 더 유지해 다음 활성 카탈로그 평가를 식별한다. */
		entity.PinnedDefinitionRevision = m_GameplayCatalog.Get_ActiveRevision();
	}

	return true;
}

// 단계 전이 이전의 방 상태로 엄폐물과 분기 정의를 정하고 Brain을 한 번 호출한다.
// Brain이 만든 타격·잡기와 사망 시 해제를 적용한 뒤 상위 함수가 완료 기록과 전이를 확인한다.
void CGameRoom::Advance_ValtanPatternBrain(
	SERVER_WORLD_ENTITY& entity,
	const CGameplayCatalog& occurrenceCatalog,
	const float fixedDeltaSeconds,
	const uint32_t updateTick)
{
	vector<SERVER_PLAYER_CAPTURE_REQUEST> captureRequests;
	const BOSS_PATTERN_SEQUENCE_DEFINITION* patternFlowSequence = Resolve_ValtanPatternFlowSequence(entity);

	// 판단 1. 소유 보스가 있는 개체는 독립 보스의 자동 회전 대신 자신의 종속 패턴 시퀀스를 사용한다. 두 개체가 하나의 진행 위치를 공유하지 않는다.
	if (LostArk::Shared::INVALID_NET_ENTITY_ID != entity.iOwnerBossNetEntityId)
	{
		patternFlowSequence = &entity.DependentPatternSequence;
	}
	else if (nullptr == patternFlowSequence && entity.bGhostPhasePatternLoopActive)
	{
		patternFlowSequence = &entity.GhostPhasePatternSequence;
	}

	/* 현재 서 있는 비석만 엄폐물이다. 깨지는 중이거나
		   숨긴 슬롯은 서버가 비활성화한 그 틱부터
		   공격을 막지 않는다. */
	//이번 보스의 유효한 엄폐물만 모아 Brain의 공격 판정에 전달
	vector<LostArk::Shared::CombatCollision::CIRCLE_XZ> coverCircles;

	// 판단 2. 소품 런타임을 가진 전투만 살아 있는 소품 슬롯과 엄폐 반경을 Brain에 넘긴다. 소품이 없는 방의 공격에 가상의 엄폐를 적용하지 않는다.
	if (m_EncounterPropRuntime.Is_Initialized())
	{
		const float coverRadius = m_EncounterPropRuntime.Get_CoverRadiusMeters();

		for (const ENCOUNTER_PROP_SLOT_STATE& slot : m_EncounterPropRuntime.Get_SlotStates())
		{
			if (LostArk::Shared::ENCOUNTER_PROP_STATE::INTACT != slot.eState)
			{
				continue;
			}

			coverCircles.push_back({slot.fPositionX, slot.fPositionZ, coverRadius});
		}
	}

	/* 저작된 고정 전투 객체는 첫 예약 피해가 발생할 때까지만
		   엄폐물로 쓴다. 현재 보스의 이번 패턴 실행이 만든 객체만
		   조회해 다른 전투의 엄폐물이 섞이지 않게 한다. */
	for (const SERVER_COMBAT_OBJECT& combatObject : m_CombatObjectRuntime.Get_LiveObjects())
	{
		if (combatObject.eSourceKind != SERVER_COMBAT_OBJECT_SOURCE_KIND::WORLD_ENTITY ||
			combatObject.iSourceNetEntityId != entity.iNetEntityId || !std::isfinite(combatObject.fCoverRadiusM) ||
			combatObject.fCoverRadiusM <= 0.f)
		{
			continue;
		}

		bool pendingTimedDamage = false;

		for (const SERVER_COMBAT_OBJECT_HIT_RUNTIME& hit : combatObject.Hits)
		{
			if (SERVER_COMBAT_OBJECT_HIT_TRIGGER::TIMED == hit.eTrigger && 0u == hit.iAppliedTimedCount &&
				(!combatObject.OwnerHitChain.strTriggerActionId.empty() ||
				 combatObject.fElapsedMilliseconds < static_cast<float>(hit.iAtMs)))
			{
				pendingTimedDamage = true;
				break;
			}
		}

		if (pendingTimedDamage)
		{
			coverCircles.push_back(
				{combatObject.LiveState.CurrentPose.fPositionX,
				 combatObject.LiveState.CurrentPose.fPositionZ,
				 combatObject.fCoverRadiusM});
		}
	}

	//본체와 종속 유령은 기존 Brain을 선택하고 피해·잡기 요청은 룸이 적용
	CValtanBrain& brain = LostArk::Shared::INVALID_NET_ENTITY_ID == entity.iOwnerBossNetEntityId
							  ? m_ValtanBrain
							  : *m_DependentValtanBrain;

	//Battle Patterns는 occurrence와 HP 임계값 큐 모두 Start 승인 revision을 고정한다.
	const bool pinnedBattlePatterns =
		Is_ValtanPatternFlowRunning() && entity.iNetEntityId == m_ValtanPatternFlowTest.iBossEntityId &&
		m_ValtanPatternFlowTest.strFlowId == LostArk::Shared::VALTAN_BATTLE_PATTERNS_FLOW_ID;
	vector<SERVER_BOSS_PATTERN_HIT> ownerHits;
	brain.Update(
		entity,
		m_Players,
		occurrenceCatalog,
		m_ServerNavigation,
		fixedDeltaSeconds,
		updateTick,
		coverCircles,
		m_TickDamageEvents,
		pinnedBattlePatterns ? &occurrenceCatalog : &m_GameplayCatalog.Active(),
		pinnedBattlePatterns ? m_ValtanPatternFlowTest.iPinnedDefinitionGenerationEpoch
							 : m_GameplayCatalog.Get_ActiveGenerationEpoch(),
		&captureRequests,
		patternFlowSequence,
		&ownerHits,
		Resolve_ValtanBattlePreview(entity));

	if (!ownerHits.empty())
	{
		m_CombatObjectRuntime
			.Apply_OwnerHits(ownerHits, m_Players, m_WorldEntities, occurrenceCatalog, updateTick, m_TickDamageEvents);
	}

	for (const SERVER_PLAYER_CAPTURE_REQUEST& request : captureRequests)
	{
		(void)Capture_PlayerAttachment(
			request.iPlayerNetEntityId,
			entity.iNetEntityId,
			request.eAttachmentSlot,
			updateTick);
	}

	if (SERVER_ENTITY_ACTION::DEAD == entity.eAction || 0u == entity.iCurrentHp)
	{
		Clear_ValtanGhostRelocationState(entity);
		(void)Release_PlayerAttachments(entity.iNetEntityId, 0.f, 0u, false, 0u, updateTick);
	}

	const VALTAN_DECISION_TRACE* latestTrace = m_ValtanBrain.Get_LatestDecisionTrace();

	if (LostArk::Shared::INVALID_NET_ENTITY_ID == entity.iOwnerBossNetEntityId && nullptr != latestTrace &&
		latestTrace->iTraceSequence != m_ValtanDecisionTraceRevision.iTraceSequence)
	{
		m_ValtanDecisionTraceRevision.iBossEntityId = entity.iNetEntityId;
		m_ValtanDecisionTraceRevision.strBossPlacementId = entity.strPlacementId;
		m_ValtanDecisionTraceRevision.iTraceSequence = latestTrace->iTraceSequence;
		m_ValtanDecisionTraceRevision.DefinitionRevision = occurrenceCatalog.Get_ActiveRevision();
	}
}

// 단계 진입·예약 소환 → 정지 몸체 → 타격 펄스 순으로 반영한다. 실패하면 원래 진단과 부착 해제를 유지한다.
// 돌진 스윕은 호출자가 이 함수 성공 뒤 Update_ValtanStageMotion에서 한 번 수행한다.
bool CGameRoom::Apply_ValtanStageWorldContacts(
	SERVER_WORLD_ENTITY& entity,
	const SERVER_WORLD_ENTITY& bossBeforeBrain,
	const bool stageChanged,
	const bool updateValtanBrain,
	const uint32_t updateTick)
{
	// 판단 1. stage 변경 여부에 따라 예약 소환·기둥·벽 진입을 원래 순서로 확정
	if (!stageChanged && updateValtanBrain && !Apply_BossPatternScheduledSpawnWave(entity, updateTick))
	{
		Release_WorldBossAttachments(entity, updateTick);
		Mark_RuntimeFailure("world-update.pattern-scheduled-spawn-wave");
		return false;
	}

	if (stageChanged && !Apply_EncounterPropStageEntry(entity, updateTick))
	{
		CValtanBrain::Fail_ActiveMechanic(entity, SERVER_BOSS_MECHANIC_FAILURE::STAGE_TRANSITION_COMMIT, updateTick);
		Release_WorldBossAttachments(entity, updateTick);
		Mark_RuntimeFailure("world-update.encounter-prop-stage-entry");
		return false;
	}

	if (stageChanged && !Apply_WorldDestructionStageEntry(entity, updateTick))
	{
		Release_WorldBossAttachments(entity, updateTick);
		Mark_RuntimeFailure("world-update.world-destruction-stage-entry");
		return false;
	}

	/* 돌진 한 번은 아래의 벽 스윕 트랜잭션 하나가 처리한다.
	   정지 몸체 접촉을 먼저 처리하면 첫 충돌 표면을 고르기
	   전에 겹친 벽 상자를 모두 깨뜨릴 수 있다. */
	if (!entity.bPatternChargeImpact && !entity.bPortalMotionActive && !bossBeforeBrain.bPortalMotionActive &&
		!Apply_WorldDestructionBodyContact(
			entity,
			bossBeforeBrain.fPositionX,
			bossBeforeBrain.fPositionY,
			bossBeforeBrain.fPositionZ,
			updateTick))
	{
		Release_WorldBossAttachments(entity, updateTick);
		Mark_RuntimeFailure("world-update.world-destruction-body-contact");
		return false;
	}

	/* Brain은 같은 고정 틱에 피해 펄스와 도끼 대리 충돌체를 평가한다.
	   벽 접촉 허용 목록에서 컴파일한 스테이지만 bPatternWallContact를
	   세우므로 포효·파동·마법은 이 경로에 들어오지 않는다. */
	if (entity.bPatternWallContact && entity.iAppliedPatternHitCount > bossBeforeBrain.iAppliedPatternHitCount &&
		!Apply_WorldDestructionPatternHitContact(entity, updateTick))
	{
		Release_WorldBossAttachments(entity, updateTick);
		Mark_RuntimeFailure("world-update.world-destruction-pattern-hit");
		return false;
	}

	return true;
}

// Brain 전후 상태로 EXIT/ENTER를 검증한다. 실패한 기믹의 기록은 남기고 보스 자세와 단계만 복구한다.
// 호출 · CGameRoom::Update_ValtanWorldEntity
bool CGameRoom::Commit_ValtanStageTransition(
	SERVER_WORLD_ENTITY& entity, const SERVER_WORLD_ENTITY& bossBeforeBrain, const uint32_t updateTick)
{
	const bool preserveGrabbedPlayersOnFailure = Has_GrabbedPlayerStageAction(
													 m_GameplayCatalog,
													 entity.strEncounterId,
													 bossBeforeBrain,
													 BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT) ||
												 Has_GrabbedPlayerStageAction(
													 m_GameplayCatalog,
													 entity.strEncounterId,
													 entity,
													 BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER);

	if (Apply_BossPatternStageTransition(
			entity,
			bossBeforeBrain.strPatternId,
			bossBeforeBrain.strActionId,
			entity.strPatternId,
			entity.strActionId,
			bossBeforeBrain.PinnedDefinitionRevision,
			entity.PinnedDefinitionRevision,
			updateTick))
	{
		return true;
	}

	auto mechanicOccurrences = std::move(entity.MechanicOccurrences);
	auto pendingPatternIds = std::move(entity.PendingPatternIds);
	auto triggeredPatternIds = std::move(entity.TriggeredPatternIds);
	const bool mechanicResetRequired = entity.bMechanicLedgerRequiresReset;
	const uint32_t lastEvaluatedHealthBar = entity.iLastEvaluatedHealthBar;
	const bool restorePatternVerticalOffsetAfterRollback =
		bossBeforeBrain.bPatternVerticalOffsetApplied && std::isfinite(bossBeforeBrain.fPatternVerticalBaseY);
	const bool restoreStageVerticalOffsetAfterRollback =
		bossBeforeBrain.bPatternStageVerticalOffsetApplied && std::isfinite(bossBeforeBrain.fPatternStageVerticalBaseY);
	const bool restoreVerticalOffsetAfterRollback =
		restorePatternVerticalOffsetAfterRollback || restoreStageVerticalOffsetAfterRollback;
	const float restoredVerticalBaseY = restorePatternVerticalOffsetAfterRollback
											? bossBeforeBrain.fPatternVerticalBaseY
											: bossBeforeBrain.fPatternStageVerticalBaseY;

	// 판단 1. 단계 전환 실패 시 부착을 유지해야 하는 잡기인가에 따라 정리 대상을 가른다. 유지 대상이 아니면 이 보스가 잡은 플레이어를 먼저 해제한다.
	if (!preserveGrabbedPlayersOnFailure)
	{
		Release_WorldBossAttachments(entity, updateTick);
	}

	entity = bossBeforeBrain;

	/* Apply_BossPatternStageTransition이 이미 이
		   실행을 중단 처리하고 수직 오프셋을 복원했다. 변경을 되돌릴 때 사전
		   검사 당시의 Y+offset 자세가 다시 살아나지 않도록 한다. */
	if (restoreVerticalOffsetAfterRollback)
	{
		entity.fPositionY = restoredVerticalBaseY;
		entity.bPatternVerticalOffsetApplied = false;
		entity.fPatternVerticalBaseY = 0.f;
		entity.bPatternStageVerticalOffsetApplied = false;
		entity.fPatternStageVerticalBaseY = 0.f;
	}

	entity.MechanicOccurrences = std::move(mechanicOccurrences);
	entity.PendingPatternIds = std::move(pendingPatternIds);
	entity.TriggeredPatternIds = std::move(triggeredPatternIds);
	entity.bMechanicLedgerRequiresReset = mechanicResetRequired;
	entity.iLastEvaluatedHealthBar = lastEvaluatedHealthBar;
	Mark_RuntimeFailure("world-update.pattern-stage-transition");

	return false;
}

void CGameRoom::Take_ValtanStageMotionMotionStep(
	SERVER_WORLD_ENTITY& entity, const bool portalTargetRush, const float targetX, const float targetZ)
{
	if (portalTargetRush)
	{
		entity.fPositionX = targetX;
		entity.fPositionZ = targetZ;
		return;
	}

	Resolve_NavigableStep(
		m_ServerNavigation,
		entity.fPositionX,
		entity.fPositionZ,
		targetX,
		targetZ,
		entity.fPositionX,
		entity.fPositionZ);
}

//Brain 갱신 뒤 예정 이동을 지형·벽 접촉에 반영. 기존 충돌 결과와 stage 전환 순서를 보존한다.
//catalog는 실행 revision에 고정된 정의의 차용이며 이 호출 밖으로 포인터를 저장하지 않는다.
// 호출 · CGameRoom::Update_ValtanWorldEntity
bool CGameRoom::Update_ValtanStageMotion(
	SERVER_WORLD_ENTITY& entity,
	const CGameplayCatalog& occurrenceCatalog,
	const float fixedDeltaSeconds,
	const uint32_t updateTick)
{
	//예정 이동을 바로 확정하지 않고 첫 벽 접촉과 stage 결과를 먼저 검사
	float proposedX = 0.f;
	float proposedZ = 0.f;

	if (!entity.bAutomaticPatternSequencePausedForRevive &&
		m_ValtanBrain.Try_BuildStageMotion(entity, fixedDeltaSeconds, proposedX, proposedZ))
	{
		const bool portalTargetRush =
			BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH == entity.ePatternStageMotionKind;

		/* Dash Charge는 일반 벽을 포함해 서버가 판정한 첫 collisionBox에서
		멈춘다. 다른 돌진 충돌 기믹은 저작된 수신 대상과 정확히 부딪혔을
		때만 멈추는 기존 규칙을 유지한다. */
		const bool dashStopsOnEveryWall = "VALTAN_DASH_CHARGE" == entity.strPatternId &&
										  "CHARGE" == entity.strPatternStageId &&
										  "valtan.attack.dash-charge.active" == entity.strActionId;
		SERVER_BOSS_WALL_HIT hit{};
		bool foundChargeWall = false;

		// 판단 1. 돌진이 모든 벽에서 멈추는 패턴이면 현재 위치만 보는 대신 이동 구간 전체를 훑어 이번 틱 중간의 벽 충돌도 찾는다.
		if (entity.bPatternChargeImpact && dashStopsOnEveryWall)
		{
			foundChargeWall = m_ServerCollisionSystem.Sweep_BossCircleAgainstWalls(
				entity.fPositionX,
				entity.fPositionY,
				entity.fPositionZ,
				proposedX,
				entity.fPositionY,
				proposedZ,
				entity.fCollisionRadius,
				hit);
		}
		// 판단 1-1. 돌진 충돌을 소비하는 단계에서만 이번 이동 선분과 벽 수신 상자의 최초 접촉을 검사한다. 일반 보행 충돌을 돌진 결과로 발표하지 않는다.
		else if (entity.bPatternChargeImpact)
		{
			SERVER_BOSS_RECEIVER_HIT receiverHit{};
			foundChargeWall = m_ServerCollisionSystem.Sweep_BossCircleAgainstReceivers(
				entity.fPositionX,
				entity.fPositionY,
				entity.fPositionZ,
				proposedX,
				entity.fPositionY,
				proposedZ,
				entity.fCollisionRadius,
				receiverHit);

			if (foundChargeWall)
			{
				hit.strCollisionPlacementId = receiverHit.strReceiverPlacementId;
				hit.strImpactReceiverPlacementId = receiverHit.strReceiverPlacementId;
				hit.fHitRatio = receiverHit.fHitRatio;
			}
		}

		if (foundChargeWall)
		{
			const float deltaX = proposedX - entity.fPositionX;
			const float deltaZ = proposedZ - entity.fPositionZ;
			const float distance = std::sqrt(deltaX * deltaX + deltaZ * deltaZ);
			const float marginRatio = distance > 0.000001f ? 0.001f / distance : 0.f;
			const float safeRatio = (std::max)(0.f, hit.fHitRatio - marginRatio);

			Take_ValtanStageMotionMotionStep(
				entity,
				portalTargetRush,
				entity.fPositionX + deltaX * safeRatio,
				entity.fPositionZ + deltaZ * safeRatio);

			//충돌 stage 전환 실패 시 위치·단계 복원에 사용할 값
			const SERVER_WORLD_ENTITY bossBeforeImpactTransition = entity;
			const string impactPreviousPatternId = entity.strPatternId;
			const string impactPreviousActionId = entity.strActionId;
			bool triggered = false;

			if (!hit.strImpactReceiverPlacementId.empty() &&
				!Apply_WorldDestructionImpact(entity, hit.strImpactReceiverPlacementId, updateTick, triggered))
			{
				Mark_RuntimeFailure("world-update.world-destruction-impact");
				return false;
			}

			if (dashStopsOnEveryWall && !triggered &&
				!Apply_WorldDestructionContacts(entity, {hit.strCollisionPlacementId}, updateTick))
			{
				Mark_RuntimeFailure("world-update.world-destruction-contact");
				return false;
			}

			if (!dashStopsOnEveryWall && !triggered)
			{
				entity.fPatternForcedMotionSpeed = 0.f;
			}

			/* 새 수신 표면은 실제 상태 변경에 WALL_CONTACT를
			   포함해 게시한다. 일반 벽과 이미 소비한 수신
			   표면은 같은 지형 결과만 전파하고 파괴 전이를 중복
			   생성하지 않는다. */
			const bool impactOutcomePublished = !dashStopsOnEveryWall || triggered ||
												CBossCombatRuntime::Publish_PatternOutcome(
													entity,
													BOSS_PATTERN_STAGE_OUTCOME::WALL_CONTACT,
													updateTick);
			const CGameplayCatalog* impactCatalog = m_GameplayCatalog.Resolve(entity.PinnedDefinitionRevision);

			// 판단 2. 멈춰야 할 벽 접촉인데 결과 발표나 단계 종료가 실패하면 보스의 단계 상태를 복구한다. 실패를 기록할 기믹 이력까지 정상 진행으로 덮어쓰지 않는다.
			if ((dashStopsOnEveryWall || triggered) &&
				(!impactOutcomePublished || nullptr == impactCatalog ||
				 !m_ValtanBrain.Complete_ImpactStage(entity, *impactCatalog, updateTick) ||
				 !Apply_BossPatternStageTransition(
					 entity,
					 impactPreviousPatternId,
					 impactPreviousActionId,
					 entity.strPatternId,
					 entity.strActionId,
					 bossBeforeImpactTransition.PinnedDefinitionRevision,
					 entity.PinnedDefinitionRevision,
					 updateTick) ||
				 !Apply_WorldDestructionStageEntry(entity, updateTick)))
			{
				auto mechanicOccurrences = std::move(entity.MechanicOccurrences);
				const bool mechanicResetRequired = entity.bMechanicLedgerRequiresReset;

				Release_WorldBossAttachments(entity, updateTick);
				entity = bossBeforeImpactTransition;
				entity.MechanicOccurrences = std::move(mechanicOccurrences);
				entity.bMechanicLedgerRequiresReset = mechanicResetRequired;
				m_strStatus = "Valtan wall-contact stage transition failed";
				Mark_RuntimeFailure("world-update.wall-contact-stage-transition");
				return false;
			}
			/* Complete_ImpactStage가 저작된 WALL_CONTACT 분기를 결정한다.
			   벽에 멈추는 처리와 파괴를 공유 트랜잭션으로 확정하는 순서는 GameRoom이 소유한다. */
		}
		else
		{
			Take_ValtanStageMotionMotionStep(entity, portalTargetRush, proposedX, proposedZ);

			const float yaw = entity.fYawDegrees * DEGREES_TO_RADIANS;
			const float probeDistance = (std::max)(0.1f, m_ServerNavigation.Get_CellSize());
			const bool blocked = !portalTargetRush && (std::fabs(entity.fPositionX - proposedX) > 0.001f ||
													   std::fabs(entity.fPositionZ - proposedZ) > 0.001f ||
													   !m_ServerNavigation.Is_PointWalkableExact(
														   entity.fPositionX + std::sin(yaw) * probeDistance,
														   entity.fPositionZ + std::cos(yaw) * probeDistance));

			// 판단 3. 이동이 막힌 포획 단계는 그 막힘으로 다음 단계로 갈 수 있는지 Brain이 판정한다. 실패 시 복구를 위해 변경 전 보스 상태를 남긴다.
			if (blocked && BOSS_PATTERN_PLAYER_RESPONSE::CAPTURE == entity.ePatternPlayerResponse)
			{
				const SERVER_WORLD_ENTITY beforeBlocked = entity;

				if (m_ValtanBrain.Complete_NavigationBlockedStage(entity, m_Players, occurrenceCatalog, updateTick) &&
					(!Apply_BossPatternStageTransition(
						 entity,
						 beforeBlocked.strPatternId,
						 beforeBlocked.strActionId,
						 entity.strPatternId,
						 entity.strActionId,
						 beforeBlocked.PinnedDefinitionRevision,
						 entity.PinnedDefinitionRevision,
						 updateTick) ||
					 !Apply_EncounterPropStageEntry(entity, updateTick) ||
					 !Apply_WorldDestructionStageEntry(entity, updateTick)))
				{
					entity = beforeBlocked;
					entity.bMechanicLedgerRequiresReset = true;
					m_strStatus = "Capture charge navigation outcome could not commit";
					Mark_RuntimeFailure("world-update.capture-charge-navigation-outcome");
					return false;
				}
			}
		}
	}

	return true;
}

//발탄 stage 전환 실패·종료에서 해당 보스가 소유한 부착만 해제
// 주요 호출 · CGameRoom::Commit_ValtanStageTransition, CGameRoom::Update_ValtanStageMotion
void CGameRoom::Release_WorldBossAttachments(const SERVER_WORLD_ENTITY& boss, const uint32_t updateTick)
{
	if (WORLD_BOOTSTRAP_KIND::BOSS == boss.eKind && LostArk::Shared::INVALID_NET_ENTITY_ID != boss.iNetEntityId)
	{
		(void)Release_PlayerAttachments(boss.iNetEntityId, 0.f, 0u, false, 0u, updateTick);
	}
}

NS_END
