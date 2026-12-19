#include "ServerGameplayContractTests_Runner.h"
#include "Server_Defines.h"
#include "ServerGameplayContractTests.h"
#include "EncounterPropRuntime.h"
#include "GameplayCatalog.h"
#include "GameRoom.h"
#include "ServerNavigation.h"
#include "ValtanBrain.h"
#include "WorldBootstrap.h"
#include "WorldDestructionRuntime.h"
#include "WorldDestructionBootstrapContractTests.h"
#include <Windows.h>
#include <process.h>
#include <cstdlib>

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

struct CServerGameplayContractRunner::CValtanTestChecks final
{
	static bool Compare_LeftStates(auto first, auto last, auto other)
	{

		for (auto it = first; it != last; ++it, ++other)
		{
			const auto& left = *it;
			const auto& right = *other;

			if (!(left.strGroupId == right.strGroupId && left.eState == right.eState &&
				  left.iStateVersion == right.iStateVersion && left.iStateStartTick == right.iStateStartTick &&
				  left.iCommitTick == right.iCommitTick && left.strPendingMutationId == right.strPendingMutationId))
			{
				return false;
			}
		}

		return true;
	}

	static auto Same_LegacyDestruction(
		const vector<WORLD_DESTRUCTION_GROUP_STATE>& leftStates,
		const vector<WORLD_DESTRUCTION_GROUP_STATE>& rightStates)
	{

		return leftStates.size() == rightStates.size() &&
			   CValtanTestChecks::Compare_LeftStates(leftStates.begin(), leftStates.end(), rightStates.begin());
	}

	static bool Compare_LeftStates2(auto first, auto last, auto other)
	{

		for (auto it = first; it != last; ++it, ++other)
		{
			const auto& left = *it;
			const auto& right = *other;

			if (!(left.strSlotId == right.strSlotId && left.eState == right.eState &&
				  left.iStateVersion == right.iStateVersion && left.iStateStartTick == right.iStateStartTick &&
				  left.iOccurrenceSequence == right.iOccurrenceSequence && left.fPositionX == right.fPositionX &&
				  left.fPositionZ == right.fPositionZ))
			{
				return false;
			}
		}

		return true;
	}

	static auto Same_LegacyProps(
		const vector<ENCOUNTER_PROP_SLOT_STATE>& leftStates, const vector<ENCOUNTER_PROP_SLOT_STATE>& rightStates)
	{

		return leftStates.size() == rightStates.size() &&
			   CValtanTestChecks::Compare_LeftStates2(leftStates.begin(), leftStates.end(), rightStates.begin());
	}

	static bool Compare_LeftStates3(auto first, auto last, auto other)
	{

		for (auto it = first; it != last; ++it, ++other)
		{
			const auto& left = *it;
			const auto& right = *other;

			if (!(left.strGroupId == right.strGroupId && left.eState == right.eState &&
				  left.iStateVersion == right.iStateVersion && left.iStateStartTick == right.iStateStartTick &&
				  left.iCommitTick == right.iCommitTick && left.strPendingMutationId == right.strPendingMutationId))
			{
				return false;
			}
		}

		return true;
	}

	static auto Same_DestructionState(
		const vector<WORLD_DESTRUCTION_GROUP_STATE>& leftStates,
		const vector<WORLD_DESTRUCTION_GROUP_STATE>& rightStates)
	{

		return leftStates.size() == rightStates.size() &&
			   CValtanTestChecks::Compare_LeftStates3(leftStates.begin(), leftStates.end(), rightStates.begin());
	}

	static bool Compare_LeftStates4(auto first, auto last, auto other)
	{

		for (auto it = first; it != last; ++it, ++other)
		{
			const auto& left = *it;
			const auto& right = *other;

			if (!(left.strSlotId == right.strSlotId && left.eState == right.eState &&
				  left.iStateVersion == right.iStateVersion && left.iStateStartTick == right.iStateStartTick &&
				  left.iOccurrenceSequence == right.iOccurrenceSequence && left.fPositionX == right.fPositionX &&
				  left.fPositionZ == right.fPositionZ))
			{
				return false;
			}
		}

		return true;
	}

	static auto Same_PropState(
		const vector<ENCOUNTER_PROP_SLOT_STATE>& leftStates, const vector<ENCOUNTER_PROP_SLOT_STATE>& rightStates)
	{

		return leftStates.size() == rightStates.size() &&
			   CValtanTestChecks::Compare_LeftStates4(leftStates.begin(), leftStates.end(), rightStates.begin());
	}

	static bool Compare_MovePath(auto first, auto last, auto other)
	{

		for (auto it = first; it != last; ++it, ++other)
		{
			const auto& a = *it;
			const auto& b = *other;

			if (!(a.x == b.x && a.y == b.y && a.z == b.z))
			{
				return false;
			}
		}

		return true;
	}

	static auto Same_BaitMutablePlayerState(const SERVER_PLAYER& left, const SERVER_PLAYER& right)
	{

		const bool samePath =
			left.MovePath.size() == right.MovePath.size() &&
			CValtanTestChecks::Compare_MovePath(left.MovePath.begin(), left.MovePath.end(), right.MovePath.begin());
		const SERVER_TRIGGER_MOVE& a = left.TriggerMove;
		const SERVER_TRIGGER_MOVE& b = right.TriggerMove;
		const bool sameTrigger = a.fStartX == b.fStartX && a.fStartY == b.fStartY && a.fStartZ == b.fStartZ &&
								 a.fTargetX == b.fTargetX && a.fTargetY == b.fTargetY && a.fTargetZ == b.fTargetZ &&
								 a.fDurationSeconds == b.fDurationSeconds && a.fElapsedSeconds == b.fElapsedSeconds &&
								 a.fArcHeight == b.fArcHeight && a.isActive == b.isActive;
		const SERVER_PENDING_PLAYER_COMMAND& c = left.PendingCommand;
		const SERVER_PENDING_PLAYER_COMMAND& d = right.PendingCommand;
		const bool samePending = c.eKind == d.eKind && c.iClientSequence == d.iClientSequence &&
								 c.iSkillId == d.iSkillId && c.eTargetIntent == d.eTargetIntent && c.fX == d.fX &&
								 c.fZ == d.fZ;

		return left.fPositionX == right.fPositionX && left.fPositionY == right.fPositionY &&
			   left.fPositionZ == right.fPositionZ && left.fYawDegrees == right.fYawDegrees &&
			   left.fMoveGoalX == right.fMoveGoalX && left.fMoveGoalZ == right.fMoveGoalZ &&
			   left.hasMoveGoal == right.hasMoveGoal && left.isCombatReady == right.isCombatReady && samePath &&
			   left.iMovePathIndex == right.iMovePathIndex && left.eAction == right.eAction &&
			   left.iCurrentSkillId == right.iCurrentSkillId && left.iActionStartTick == right.iActionStartTick &&
			   left.fActionElapsedSeconds == right.fActionElapsedSeconds &&
			   left.hasSkillTarget == right.hasSkillTarget && left.fSkillTargetX == right.fSkillTargetX &&
			   left.fSkillTargetY == right.fSkillTargetY && left.fSkillTargetZ == right.fSkillTargetZ &&
			   left.iComboStage == right.iComboStage && left.hasBufferedComboInput == right.hasBufferedComboInput &&
			   left.fBufferedComboAimX == right.fBufferedComboAimX &&
			   left.fBufferedComboAimZ == right.fBufferedComboAimZ &&
			   left.fBufferedComboAimDistance == right.fBufferedComboAimDistance && samePending && sameTrigger;
	}

	static bool Compare_PatternCooldowns(auto first, auto last, auto other)
	{

		for (auto it = first; it != last; ++it, ++other)
		{
			const auto& a = *it;
			const auto& b = *other;

			if (!(a.iSourcePrimaryActionId == b.iSourcePrimaryActionId && a.strPatternId == b.strPatternId &&
				  a.iReadyTick == b.iReadyTick))
			{
				return false;
			}
		}

		return true;
	}

	static bool Compare_MechanicOccurrences(auto first, auto last, auto other)
	{

		for (auto it = first; it != last; ++it, ++other)
		{
			const auto& a = *it;
			const auto& b = *other;

			if (!(a.strPatternId == b.strPatternId && a.PinnedDefinitionRevision == b.PinnedDefinitionRevision &&
				  a.eState == b.eState && a.eFailure == b.eFailure && a.iTriggerHealthBar == b.iTriggerHealthBar &&
				  a.iQueuedTick == b.iQueuedTick && a.iStartedTick == b.iStartedTick &&
				  a.iFinishedTick == b.iFinishedTick && a.iPatternSequence == b.iPatternSequence))
			{
				return false;
			}
		}

		return true;
	}

	static bool Compare_MovePath2(auto first, auto last, auto other)
	{

		for (auto it = first; it != last; ++it, ++other)
		{
			const auto& a = *it;
			const auto& b = *other;

			if (!(a.x == b.x && a.y == b.y && a.z == b.z))
			{
				return false;
			}
		}

		return true;
	}

	static auto Same_RestartMutableBossState(const SERVER_WORLD_ENTITY& left, const SERVER_WORLD_ENTITY& right)
	{

		const bool sameCooldowns = left.PatternCooldowns.size() == right.PatternCooldowns.size() &&
								   CValtanTestChecks::Compare_PatternCooldowns(
									   left.PatternCooldowns.begin(),
									   left.PatternCooldowns.end(),
									   right.PatternCooldowns.begin());

		const bool sameOccurrences = left.MechanicOccurrences.size() == right.MechanicOccurrences.size() &&
									 CValtanTestChecks::Compare_MechanicOccurrences(
										 left.MechanicOccurrences.begin(),
										 left.MechanicOccurrences.end(),
										 right.MechanicOccurrences.begin());

		const bool samePath =
			left.MovePath.size() == right.MovePath.size() &&
			CValtanTestChecks::Compare_MovePath2(left.MovePath.begin(), left.MovePath.end(), right.MovePath.begin());

		return left.iNetEntityId == right.iNetEntityId && left.strPlacementId == right.strPlacementId &&
			   left.strPatternId == right.strPatternId && left.strPatternStageId == right.strPatternStageId &&
			   left.strActionId == right.strActionId && left.strDamageProfileId == right.strDamageProfileId &&
			   left.eAction == right.eAction && left.fPositionX == right.fPositionX &&
			   left.fPositionY == right.fPositionY && left.fPositionZ == right.fPositionZ &&
			   left.fYawDegrees == right.fYawDegrees && left.fActionElapsedSeconds == right.fActionElapsedSeconds &&
			   left.iPatternSequence == right.iPatternSequence &&
			   left.PatternTerminalReceipt.iPatternSequence == right.PatternTerminalReceipt.iPatternSequence &&
			   left.PatternTerminalReceipt.iRootPatternSequence == right.PatternTerminalReceipt.iRootPatternSequence &&
			   left.PatternTerminalReceipt.eResult == right.PatternTerminalReceipt.eResult &&
			   left.iPatternStageIndex == right.iPatternStageIndex &&
			   left.iPatternStageDurationMs == right.iPatternStageDurationMs &&
			   left.iPatternStageFirstEvaluationTick == right.iPatternStageFirstEvaluationTick &&
			   left.iAppliedPatternHitCount == right.iAppliedPatternHitCount &&
			   left.iAppliedPatternStageSpawnWaveCount == right.iAppliedPatternStageSpawnWaveCount &&
			   left.PinnedDefinitionRevision == right.PinnedDefinitionRevision &&
			   left.ProductSequencePinnedDefinitionRevision == right.ProductSequencePinnedDefinitionRevision &&
			   left.bIntroPatternConsumed == right.bIntroPatternConsumed &&
			   left.bScriptedPatternPlayback == right.bScriptedPatternPlayback &&
			   left.bAutomaticPatternSequenceTestOverride == right.bAutomaticPatternSequenceTestOverride &&
			   left.bAutomaticPatternSequenceTestHold == right.bAutomaticPatternSequenceTestHold &&
			   left.bAutomaticPatternSequenceStepRunning == right.bAutomaticPatternSequenceStepRunning &&
			   left.bAutomaticPatternSequencePausedForRevive == right.bAutomaticPatternSequencePausedForRevive &&
			   left.iPatternTargetEntityId == right.iPatternTargetEntityId &&
			   left.iTargetEntityId == right.iTargetEntityId &&
			   left.ePatternAttachmentSlot == right.ePatternAttachmentSlot &&
			   left.iGrabExecutionCommittedPatternSequence == right.iGrabExecutionCommittedPatternSequence &&
			   left.iGrabExecutionCommittedStageIndex == right.iGrabExecutionCommittedStageIndex &&
			   left.BossCombat.iStateRevision == right.BossCombat.iStateRevision &&
			   left.BossCombat.iFlags == right.BossCombat.iFlags &&
			   left.BossCombat.iStaggerCurrent == right.BossCombat.iStaggerCurrent &&
			   left.BossCombat.iShieldCurrent == right.BossCombat.iShieldCurrent &&
			   left.PendingPatternIds == right.PendingPatternIds &&
			   left.PendingPatternFollowup.strPatternId == right.PendingPatternFollowup.strPatternId &&
			   left.PendingPatternFollowup.PinnedDefinitionRevision ==
				   right.PendingPatternFollowup.PinnedDefinitionRevision &&
			   left.PendingPatternFollowup.iSourcePatternSequence ==
				   right.PendingPatternFollowup.iSourcePatternSequence &&
			   left.PendingPatternFollowup.iRootPatternSequence == right.PendingPatternFollowup.iRootPatternSequence &&
			   left.PendingPatternFollowup.iDepth == right.PendingPatternFollowup.iDepth &&
			   left.iPatternFollowupDepth == right.iPatternFollowupDepth &&
			   left.iPatternFollowupRootSequence == right.iPatternFollowupRootSequence &&
			   left.TriggeredPatternIds == right.TriggeredPatternIds && sameCooldowns && sameOccurrences &&
			   left.bMechanicLedgerRequiresReset == right.bMechanicLedgerRequiresReset && samePath &&
			   left.iMovePathIndex == right.iMovePathIndex;
	}
};

using CValtanTestChecks = CServerGameplayContractRunner::CValtanTestChecks;

// 검사 호출 · CServerGameplayContractRunner::Run(ServerGameplayContractTests_Runner.cpp)
void CServerGameplayContractRunner::Run_ValtanTest(TESTS& tests)
{

	{
		/* Debug Valtan test. The point of the two-step ARM/CROSS contract is
		that dropping straight onto a low bar crosses every threshold above it,
		so this checks the single-crossing property against the real encounter
		patterns rather than a synthetic pair. */
		/* 큰 테스트 room 상태를 호출 stack에 쌓지 않도록 unique_ptr로 heap에 둔다. */
		auto roomStorage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
		CGameRoom& room = *roomStorage;
		constexpr SESSION_ID TEST_SESSION = 4242u;
		constexpr PLAYER_ID TEST_PLAYER = 77u;
		constexpr uint32_t TARGET_BAR = 109u;

		const bool activated = room.Is_Ready() && room.Activate_Encounter("boss.valtan.center");
		SERVER_WORLD_ENTITY* testBoss = room.Find_TestBoss();

		/* Drive one exact pattern: stage the encounter intro as already
		consumed so the first-appearance sweep is not the first sequence. */
		if (nullptr != testBoss)
		{
			testBoss->bIntroPatternConsumed = true;
		}

		tests.Require(
			activated && nullptr != testBoss && 600000u == (nullptr == testBoss ? 0u : testBoss->iMaximumHp) &&
				160u == (nullptr == testBoss ? 0u : testBoss->iMaximumHealthBars),
			"Activate the test Valtan with its authored health bar scale");

		tests.Require(
			nullptr != testBoss && 303750u == CValtanBrain::Resolve_HealthBarHp(*testBoss, 81u) &&
				300000u == CValtanBrain::Resolve_HealthBarHp(*testBoss, 80u) &&
				0u == CValtanBrain::Resolve_HealthBarHp(*testBoss, 161u),
			"Resolve authored health bar boundaries and reject bars off the scale");

		C2S_VALTAN_TEST_REQUEST arm{};
		arm.iRequestSequence = 1u;
		arm.eOperation = VALTAN_TEST_OPERATION::ARM_HEALTH_BAR;
		arm.iTargetHealthBar = TARGET_BAR;
		uint32_t reportedBar = 0u;

		SERVER_PLAYER testPlayer{};
		testPlayer.iPlayerId = TEST_PLAYER;
		testPlayer.iNetEntityId = 900u;
		testPlayer.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		testPlayer.iCurrentHp = 1000u;
		testPlayer.iMaximumHp = 1000u;
		/* SERVER_PLAYER starts combat-ready, so the not-engaged path has to be
		asked for explicitly rather than left to the default. */
		testPlayer.isCombatReady = false;

		if (nullptr != testBoss)
		{
			testPlayer.fPositionX = testBoss->fPositionX + 2.f;
			testPlayer.fPositionY = testBoss->fPositionY;
			testPlayer.fPositionZ = testBoss->fPositionZ;
		}

		room.m_Players.emplace(TEST_PLAYER, testPlayer);

		tests.Require(
			VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE ==
				room.Evaluate_ValtanTest(TEST_SESSION, arm, reportedBar),
			"Reject retired Valtan Level test commands before session lookup");
		room.m_PlayerIdBySessionId.emplace(TEST_SESSION, TEST_PLAYER);
		room.m_Players.at(TEST_PLAYER).isCombatReady = true;

		const vector<WORLD_DESTRUCTION_GROUP_STATE> legacyDestructionBefore =
			room.m_WorldDestructionRuntime.Get_GroupStates();
		const vector<ENCOUNTER_PROP_SLOT_STATE> legacyPropsBefore = room.m_EncounterPropRuntime.Get_SlotStates();
		const uint32_t legacyDestructionEpochBefore = room.m_WorldDestructionRuntime.Get_EncounterEpoch();
		const uint64_t legacyNavigationRevisionBefore = room.m_ServerNavigation.Get_Revision();
		const uint64_t legacyCollisionRevisionBefore = room.m_ServerCollisionSystem.Get_Revision();
		const uint64_t legacyBossHpBefore = nullptr == testBoss ? 0u : testBoss->iCurrentHp;
		const uint32_t legacyBossBarBefore = nullptr == testBoss ? 0u : testBoss->iLastEvaluatedHealthBar;
		const uint32_t legacyBossSequenceBefore = nullptr == testBoss ? 0u : testBoss->iPatternSequence;
		const SERVER_ENTITY_ACTION legacyBossActionBefore =
			nullptr == testBoss ? SERVER_ENTITY_ACTION::IDLE : testBoss->eAction;
		const float legacyBossPositionXBefore = nullptr == testBoss ? 0.f : testBoss->fPositionX;
		const float legacyBossPositionYBefore = nullptr == testBoss ? 0.f : testBoss->fPositionY;
		const float legacyBossPositionZBefore = nullptr == testBoss ? 0.f : testBoss->fPositionZ;
		const float legacyBossYawBefore = nullptr == testBoss ? 0.f : testBoss->fYawDegrees;
		const string legacyBossPatternBefore = nullptr == testBoss ? string{} : testBoss->strPatternId;
		const string legacyBossStageBefore = nullptr == testBoss ? string{} : testBoss->strPatternStageId;
		const vector<string> legacyPendingBefore = nullptr == testBoss ? vector<string>{} : testBoss->PendingPatternIds;
		const vector<string> legacyTriggeredBefore =
			nullptr == testBoss ? vector<string>{} : testBoss->TriggeredPatternIds;
		const SERVER_PLAYER legacyPlayerBefore = room.m_Players.at(TEST_PLAYER);
		const auto legacyTimelineBefore = room.m_ValtanTimelineTest;
		const auto legacyFightPageBefore = room.m_ValtanFightPageStart;
		const uint32_t legacyArmedBarBefore = room.m_iValtanTestArmedHealthBar;
		const size_t legacyReceiptCountBefore = room.m_ValtanTestSequenceBySessionId.size();
		const size_t legacyPatternReceiptCountBefore = room.m_ValtanPatternIdTestSequenceBySessionId.size();
		const uint32_t legacyTestEpochBefore = room.m_iNextValtanTestEpoch;
		const size_t legacyLifecycleCountBefore = room.m_PendingValtanTestLifecycle.size();
		const uint32_t legacyPillarBreakTickBefore = room.m_iPillarTestBreakTick;
		const bool legacyPillarCycleBefore = room.m_bPillarTestCycleArmed;
		const bool legacyAutomaticOverrideBefore =
			nullptr != testBoss && testBoss->bAutomaticPatternSequenceTestOverride;
		const bool legacyAutomaticHoldBefore = nullptr != testBoss && testBoss->bAutomaticPatternSequenceTestHold;
		const array<VALTAN_TEST_OPERATION, 12u> retiredOperations{
			VALTAN_TEST_OPERATION::ARM_HEALTH_BAR,
			VALTAN_TEST_OPERATION::CROSS_HEALTH_BAR,
			VALTAN_TEST_OPERATION::PLAY_HEALTH_BAR,
			VALTAN_TEST_OPERATION::PLAY_ENTRANCE,
			VALTAN_TEST_OPERATION::PLAY_PILLAR_CYCLE,
			VALTAN_TEST_OPERATION::PLAY_WALL_ATTACK,
			VALTAN_TEST_OPERATION::SHOW_FINAL_ARENA,
			VALTAN_TEST_OPERATION::BREAK_EVERY_WALL,
			VALTAN_TEST_OPERATION::PLAY_TIMELINE_ROW,
			VALTAN_TEST_OPERATION::STOP_TIMELINE_ROW,
			VALTAN_TEST_OPERATION::PLAY_PATTERN,
			VALTAN_TEST_OPERATION::START_FIGHT_PAGE};
		bool allRetiredRejected = true;

		for (size_t index = 0u; index < retiredOperations.size(); ++index)
		{
			C2S_VALTAN_TEST_REQUEST retired{};
			retired.iRequestSequence = 1u + static_cast<uint32_t>(index);
			retired.eOperation = retiredOperations[index];
			retired.iTargetHealthBar = 109u;
			reportedBar = 999u;

			const VALTAN_TEST_RESULT result = room.Evaluate_ValtanTest(TEST_SESSION, retired, reportedBar);
			allRetiredRejected =
				VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE == result && 0u == reportedBar && allRetiredRejected;
		}

		testBoss = room.Find_TestBoss();

		const SERVER_PLAYER& legacyPlayerAfter = room.m_Players.at(TEST_PLAYER);
		// 리비전이 없는 옛 형식의 시험 명령을 각각 제출한다.
		// 거부 결과뿐 아니라 보스·플레이어·아레나와 이전 승인 기록이 보존됐는지 확인한다.
		tests.Require(
			allRetiredRejected && nullptr != testBoss && legacyBossHpBefore == testBoss->iCurrentHp &&
				legacyBossBarBefore == testBoss->iLastEvaluatedHealthBar &&
				legacyBossSequenceBefore == testBoss->iPatternSequence && legacyBossActionBefore == testBoss->eAction &&
				legacyBossPositionXBefore == testBoss->fPositionX &&
				legacyBossPositionYBefore == testBoss->fPositionY &&
				legacyBossPositionZBefore == testBoss->fPositionZ && legacyBossYawBefore == testBoss->fYawDegrees &&
				legacyBossPatternBefore == testBoss->strPatternId &&
				legacyBossStageBefore == testBoss->strPatternStageId &&
				legacyPendingBefore == testBoss->PendingPatternIds &&
				legacyTriggeredBefore == testBoss->TriggeredPatternIds &&
				legacyAutomaticOverrideBefore == testBoss->bAutomaticPatternSequenceTestOverride &&
				legacyAutomaticHoldBefore == testBoss->bAutomaticPatternSequenceTestHold &&
				legacyPlayerBefore.iCurrentHp == legacyPlayerAfter.iCurrentHp &&
				legacyPlayerBefore.isCombatReady == legacyPlayerAfter.isCombatReady &&
				legacyPlayerBefore.fPositionX == legacyPlayerAfter.fPositionX &&
				legacyPlayerBefore.fPositionY == legacyPlayerAfter.fPositionY &&
				legacyPlayerBefore.fPositionZ == legacyPlayerAfter.fPositionZ &&
				legacyPlayerBefore.fYawDegrees == legacyPlayerAfter.fYawDegrees &&
				legacyPlayerBefore.eAction == legacyPlayerAfter.eAction &&
				legacyPlayerBefore.iCurrentSkillId == legacyPlayerAfter.iCurrentSkillId &&
				legacyPlayerBefore.iActionStartTick == legacyPlayerAfter.iActionStartTick &&
				legacyPlayerBefore.iAttachmentOwnerNetEntityId == legacyPlayerAfter.iAttachmentOwnerNetEntityId &&
				CValtanTestChecks::Same_LegacyDestruction(
					legacyDestructionBefore,
					room.m_WorldDestructionRuntime.Get_GroupStates()) &&
				CValtanTestChecks::Same_LegacyProps(legacyPropsBefore, room.m_EncounterPropRuntime.Get_SlotStates()) &&
				legacyDestructionEpochBefore == room.m_WorldDestructionRuntime.Get_EncounterEpoch() &&
				legacyNavigationRevisionBefore == room.m_ServerNavigation.Get_Revision() &&
				legacyCollisionRevisionBefore == room.m_ServerCollisionSystem.Get_Revision() &&
				legacyArmedBarBefore == room.m_iValtanTestArmedHealthBar &&
				legacyReceiptCountBefore == room.m_ValtanTestSequenceBySessionId.size() &&
				legacyPatternReceiptCountBefore == room.m_ValtanPatternIdTestSequenceBySessionId.size() &&
				legacyTestEpochBefore == room.m_iNextValtanTestEpoch &&
				legacyLifecycleCountBefore == room.m_PendingValtanTestLifecycle.size() &&
				legacyPillarBreakTickBefore == room.m_iPillarTestBreakTick &&
				legacyPillarCycleBefore == room.m_bPillarTestCycleArmed &&
				legacyTimelineBefore.ePhase == room.m_ValtanTimelineTest.ePhase &&
				legacyTimelineBefore.iOwnerSessionId == room.m_ValtanTimelineTest.iOwnerSessionId &&
				legacyTimelineBefore.iOwnerPlayerId == room.m_ValtanTimelineTest.iOwnerPlayerId &&
				legacyTimelineBefore.iBossEntityId == room.m_ValtanTimelineTest.iBossEntityId &&
				legacyTimelineBefore.iRowIndex == room.m_ValtanTimelineTest.iRowIndex &&
				legacyTimelineBefore.iActionIndex == room.m_ValtanTimelineTest.iActionIndex &&
				legacyTimelineBefore.iRepeatIndex == room.m_ValtanTimelineTest.iRepeatIndex &&
				legacyTimelineBefore.iExpectedPatternSequence == room.m_ValtanTimelineTest.iExpectedPatternSequence &&
				legacyTimelineBefore.iEnvironmentDeadlineTick == room.m_ValtanTimelineTest.iEnvironmentDeadlineTick &&
				legacyTimelineBefore.iHeldBossHp == room.m_ValtanTimelineTest.iHeldBossHp &&
				legacyTimelineBefore.iHeldBossHealthBar == room.m_ValtanTimelineTest.iHeldBossHealthBar &&
				legacyTimelineBefore.bAllowProductPropBreak == room.m_ValtanTimelineTest.bAllowProductPropBreak &&
				legacyTimelineBefore.PinnedDefinitionRevision == room.m_ValtanTimelineTest.PinnedDefinitionRevision &&
				legacyTimelineBefore.strExpectedPatternId == room.m_ValtanTimelineTest.strExpectedPatternId &&
				legacyTimelineBefore.ExpectedGoneGroupIds == room.m_ValtanTimelineTest.ExpectedGoneGroupIds &&
				legacyFightPageBefore.iBossEntityId == room.m_ValtanFightPageStart.iBossEntityId &&
				legacyFightPageBefore.iCommandId == room.m_ValtanFightPageStart.iCommandId &&
				legacyFightPageBefore.iEnvironmentDeadlineTick ==
					room.m_ValtanFightPageStart.iEnvironmentDeadlineTick &&
				legacyFightPageBefore.ExpectedGoneGroupIds == room.m_ValtanFightPageStart.ExpectedGoneGroupIds,
			"Reject every revision-unaware Valtan test operation before mutating boss, player, arena, receipts, or lifecycle state");

		// CServerGameplayContractRunner::Run_ValtanTest에서 발탄 아레나 프리셋의 기대 바닥·벽 상태를 모아 시험 적용 후 실제 배치와 대조한다.
		struct ARENA_PRESET_EXPECTATION final
		{
			VALTAN_ARENA_PRESET ePreset = VALTAN_ARENA_PRESET::END;
			size_t iDespawned = 0u;
			size_t iIntactFloor84 = 0u;
			size_t iIntactFloor30 = 0u;
			const char* pContract = nullptr;
		};

		const array<ARENA_PRESET_EXPECTATION, 5u> presetExpectations{
			ARENA_PRESET_EXPECTATION{
				VALTAN_ARENA_PRESET::FRESH,
				0u,
				3u,
				3u,
				"Reset the Server arena preset to all walls and floor groups intact"},
			ARENA_PRESET_EXPECTATION{
				VALTAN_ARENA_PRESET::CIRCLE_WALLS_GONE,
				99u,
				3u,
				3u,
				"Stage the circular Server arena with every wall gone and every floor group intact"},
			ARENA_PRESET_EXPECTATION{
				VALTAN_ARENA_PRESET::THREE_OCLOCK_BROKEN,
				102u,
				0u,
				3u,
				"Stage only the 3 o'clock floor break after opening the Server arena"},
			ARENA_PRESET_EXPECTATION{
				VALTAN_ARENA_PRESET::NINE_OCLOCK_BROKEN,
				102u,
				3u,
				0u,
				"Stage only the 9 o'clock floor break without requiring the 3 o'clock chronology"},
			ARENA_PRESET_EXPECTATION{
				VALTAN_ARENA_PRESET::BOTH_SIDES_BROKEN,
				105u,
				0u,
				0u,
				"Stage both independent floor breaks through one Server-authoritative preset"}};

		for (size_t index = 0u; index < presetExpectations.size(); ++index)
		{
			const ARENA_PRESET_EXPECTATION& expected = presetExpectations[index];
			C2S_VALTAN_TEST_REQUEST presetRequest{};
			presetRequest.iRequestSequence = 12u + static_cast<uint32_t>(index);
			presetRequest.eOperation = VALTAN_TEST_OPERATION::SET_ARENA_PRESET;
			presetRequest.iTargetHealthBar = static_cast<uint32_t>(expected.ePreset);

			const bool acceptedPreset =
				VALTAN_TEST_RESULT::QUEUED == room.Evaluate_ValtanTest(TEST_SESSION, presetRequest, reportedBar);

			for (uint32_t tick = 0u; tick < 9u; ++tick)
			{
				room.Tick(1.f / 30.f);
			}

			size_t despawned = 0u;
			size_t intactFloor84 = 0u;
			size_t intactFloor30 = 0u;
			const vector<WORLD_DESTRUCTION_GROUP_STATE> states = room.m_WorldDestructionRuntime.Get_GroupStates();

			for (const WORLD_DESTRUCTION_GROUP_STATE& state : states)
			{
				if (WORLD_DESTRUCTION_STATE::DESPAWNED == state.eState)
				{
					++despawned;
				}

				if (0u == state.strGroupId.rfind("destroyable.group.valtan.floor84.", 0u) &&
					WORLD_DESTRUCTION_STATE::INTACT == state.eState)
				{
					++intactFloor84;
				}

				if (0u == state.strGroupId.rfind("destroyable.group.valtan.floor30.", 0u) &&
					WORLD_DESTRUCTION_STATE::INTACT == state.eState)
				{
					++intactFloor30;
				}
			}

			tests.Require(
				acceptedPreset && 105u == states.size() && expected.iDespawned == despawned &&
					expected.iIntactFloor84 == intactFloor84 && expected.iIntactFloor30 == intactFloor30 &&
					nullptr != testBoss && testBoss->bAutomaticPatternSequenceTestHold &&
					testBoss->PendingPatternIds.empty(),
				expected.pContract);
		}

		/* Complete Play is a boss restart, not an implicit Fresh-arena preset.
		   Keep the exact final-arena, prop, collision and navigation state while
		   replacing only the boss-owned occurrence. */
		const vector<WORLD_DESTRUCTION_GROUP_STATE> completePlayDestructionBefore =
			room.m_WorldDestructionRuntime.Get_GroupStates();
		const vector<ENCOUNTER_PROP_SLOT_STATE> completePlayPropsBefore = room.m_EncounterPropRuntime.Get_SlotStates();
		const uint32_t completePlayEncounterEpochBefore = room.m_WorldDestructionRuntime.Get_EncounterEpoch();
		const uint64_t completePlayNavigationRevisionBefore = room.m_ServerNavigation.Get_Revision();
		const uint64_t completePlayCollisionRevisionBefore = room.m_ServerCollisionSystem.Get_Revision();
		room.m_iPillarTestBreakTick = 999999u;
		room.m_bPillarTestCycleArmed = true;

		C2S_VALTAN_TEST_REQUEST completePlay{};
		completePlay.iRequestSequence = 1u;
		completePlay.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
		completePlay.strBossPlacementId = "boss.valtan.center";
		completePlay.strPatternId = "VALTAN_FIST_IN_OUT";
		completePlay.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();

		const VALTAN_TEST_RESULT completePlayResult = room.Evaluate_ValtanTest(TEST_SESSION, completePlay, reportedBar);

		const vector<WORLD_DESTRUCTION_GROUP_STATE> completePlayDestructionAfter =
			room.m_WorldDestructionRuntime.Get_GroupStates();
		const vector<ENCOUNTER_PROP_SLOT_STATE> completePlayPropsAfter = room.m_EncounterPropRuntime.Get_SlotStates();

		const bool sameDestruction =
			CValtanTestChecks::Same_DestructionState(completePlayDestructionBefore, completePlayDestructionAfter);
		const bool sameProps = CValtanTestChecks::Same_PropState(completePlayPropsBefore, completePlayPropsAfter);
		testBoss = room.Find_TestBoss();
		tests.Require(
			VALTAN_TEST_RESULT::QUEUED == completePlayResult && sameDestruction && sameProps &&
				completePlayEncounterEpochBefore == room.m_WorldDestructionRuntime.Get_EncounterEpoch() &&
				completePlayNavigationRevisionBefore == room.m_ServerNavigation.Get_Revision() &&
				completePlayCollisionRevisionBefore == room.m_ServerCollisionSystem.Get_Revision() &&
				nullptr != testBoss && 1u == testBoss->PendingPatternIds.size() &&
				"VALTAN_FIST_IN_OUT" == testBoss->PendingPatternIds.front() && 0u == room.m_iPillarTestBreakTick &&
				!room.m_bPillarTestCycleArmed,
			"Complete Play preserves the selected Server arena, Debris, collision and Nav while restarting only the boss pattern");

		room.Tick(1.f / 30.f);
		testBoss = room.Find_TestBoss();

		const vector<WORLD_DESTRUCTION_GROUP_STATE> completePlayDestructionStarted =
			room.m_WorldDestructionRuntime.Get_GroupStates();
		const vector<ENCOUNTER_PROP_SLOT_STATE> completePlayPropsStarted = room.m_EncounterPropRuntime.Get_SlotStates();
		tests.Require(
			nullptr != testBoss && "VALTAN_FIST_IN_OUT" == testBoss->strPatternId &&
				CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == room.m_ValtanPatternIdTest.ePhase &&
				CValtanTestChecks::Same_DestructionState(
					completePlayDestructionBefore,
					completePlayDestructionStarted) &&
				CValtanTestChecks::Same_PropState(completePlayPropsBefore, completePlayPropsStarted) &&
				completePlayEncounterEpochBefore == room.m_WorldDestructionRuntime.Get_EncounterEpoch() &&
				completePlayNavigationRevisionBefore == room.m_ServerNavigation.Get_Revision() &&
				completePlayCollisionRevisionBefore == room.m_ServerCollisionSystem.Get_Revision(),
			"Complete Play starts the selected Server pattern on the first room tick without changing the chosen arena");

		/* Saving and activating a new canonical gameplay Product must not rewrite
		   the live predecessor pin. Restart carries the old occurrence revision and
		   the newly active replacement revision as two independent CAS values. */
		const GameplayDataRevision predecessorDefinitionRevision = room.m_ValtanPatternIdTest.PinnedDefinitionRevision;
		GameplayDataRevision replacementDefinitionRevision = predecessorDefinitionRevision;
		replacementDefinitionRevision.Bytes[30] ^= 0x6du;
		vector<wchar_t> restartPathBuffer(32768u);
		std::filesystem::path restartDataRoot;
		const DWORD restartConfigured = GetEnvironmentVariableW(
			L"LOSTARK_SERVER_DATA_ROOT",
			restartPathBuffer.data(),
			static_cast<DWORD>(restartPathBuffer.size()));

		if (restartConfigured > 0u && restartConfigured < restartPathBuffer.size())
		{
			restartDataRoot = restartPathBuffer.data();
		}
		else if (
			GetModuleFileNameW(nullptr, restartPathBuffer.data(), static_cast<DWORD>(restartPathBuffer.size())) > 0u)
		{
			restartDataRoot =
				std::filesystem::path(restartPathBuffer.data()).parent_path().parent_path() / L"DataFiles";
		}

		error_code restartPathError;
		const auto restartBootstrapPath =
			std::filesystem::canonical(restartDataRoot / L"Gameplay" / L"Gameplay.bootstrap", restartPathError);
		auto replacementGeneration = std::make_shared<CGameplayCatalog>();
		string replacementActivationStatus;
		const bool replacementActivated =
			!restartPathError &&
			replacementGeneration->Load_FromBootstrap(
				restartBootstrapPath,
				predecessorDefinitionRevision,
				replacementDefinitionRevision) &&
			room.Stage_GameplayGeneration(
				7001u,
				predecessorDefinitionRevision,
				replacementGeneration,
				replacementActivationStatus) &&
			room.Commit_GameplayGeneration(7001u) &&
			predecessorDefinitionRevision == room.m_ValtanPatternIdTest.PinnedDefinitionRevision &&
			replacementDefinitionRevision == room.m_GameplayCatalog.Get_ActiveRevision();

		const uint32_t activePatternSequenceBeforeRestart = nullptr == testBoss ? 0u : testBoss->iPatternSequence;
		const uint32_t activeRoomEpochBeforeRestart = room.m_ValtanPatternIdTest.iRoomTestEpoch;
		C2S_VALTAN_TEST_REQUEST restartPattern = completePlay;
		restartPattern.iRequestSequence = 2u;
		restartPattern.eOperation = VALTAN_TEST_OPERATION::RESTART_PATTERN_ID;
		restartPattern.iPredecessorRoomTestEpoch = activeRoomEpochBeforeRestart;
		restartPattern.iPredecessorPatternSequence = activePatternSequenceBeforeRestart;
		restartPattern.ExpectedDefinitionRevision = room.m_ValtanPatternIdTest.PinnedDefinitionRevision;
		restartPattern.ReplacementDefinitionRevision = replacementDefinitionRevision;

		const VALTAN_TEST_RESULT restartPatternResult =
			room.Evaluate_ValtanTest(TEST_SESSION, restartPattern, reportedBar);

		testBoss = room.Find_TestBoss();
		tests.Require(
			replacementActivated && VALTAN_TEST_RESULT::QUEUED == restartPatternResult && nullptr != testBoss &&
				CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::PENDING == room.m_ValtanPatternIdTest.ePhase &&
				TEST_SESSION == room.m_ValtanPatternIdTest.iOwnerSessionId &&
				2u == room.m_ValtanPatternIdTest.iRequestSequence &&
				activeRoomEpochBeforeRestart != room.m_ValtanPatternIdTest.iRoomTestEpoch &&
				activePatternSequenceBeforeRestart + 1u == room.m_ValtanPatternIdTest.iExpectedPatternSequence &&
				replacementDefinitionRevision == room.m_ValtanPatternIdTest.PinnedDefinitionRevision &&
				replacementDefinitionRevision == testBoss->PinnedDefinitionRevision &&
				1u == testBoss->PendingPatternIds.size() &&
				"VALTAN_FIST_IN_OUT" == testBoss->PendingPatternIds.front() &&
				CValtanTestChecks::Same_DestructionState(
					completePlayDestructionBefore,
					room.m_WorldDestructionRuntime.Get_GroupStates()) &&
				CValtanTestChecks::Same_PropState(
					completePlayPropsBefore,
					room.m_EncounterPropRuntime.Get_SlotStates()) &&
				completePlayEncounterEpochBefore == room.m_WorldDestructionRuntime.Get_EncounterEpoch() &&
				completePlayNavigationRevisionBefore == room.m_ServerNavigation.Get_Revision() &&
				completePlayCollisionRevisionBefore == room.m_ServerCollisionSystem.Get_Revision(),
			"Restart the exact old occurrence into the newly activated canonical gameplay revision while preserving the arena");

		room.Tick(1.f / 30.f);
		testBoss = room.Find_TestBoss();
		tests.Require(
			nullptr != testBoss && "VALTAN_FIST_IN_OUT" == testBoss->strPatternId &&
				activePatternSequenceBeforeRestart + 1u == testBoss->iPatternSequence &&
				CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == room.m_ValtanPatternIdTest.ePhase &&
				CValtanTestChecks::Same_DestructionState(
					completePlayDestructionBefore,
					room.m_WorldDestructionRuntime.Get_GroupStates()) &&
				CValtanTestChecks::Same_PropState(
					completePlayPropsBefore,
					room.m_EncounterPropRuntime.Get_SlotStates()) &&
				completePlayEncounterEpochBefore == room.m_WorldDestructionRuntime.Get_EncounterEpoch() &&
				completePlayNavigationRevisionBefore == room.m_ServerNavigation.Get_Revision() &&
				completePlayCollisionRevisionBefore == room.m_ServerCollisionSystem.Get_Revision(),
			"The restarted occurrence becomes ACTIVE on the next fixed tick without refreshing walls, props, collision, or Nav");

		/* A new request identity does not make an old predecessor current. Both
		   sequence and revision mismatches must reject before boss/player state. */
		const uint32_t restartedEpoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;
		const uint32_t restartedSequence = room.m_ValtanPatternIdTest.iExpectedPatternSequence;
		const GameplayDataRevision restartedRevision = room.m_ValtanPatternIdTest.PinnedDefinitionRevision;
		const VALTAN_TEST_RESULT exactRestartRetryResult =
			room.Evaluate_ValtanTest(TEST_SESSION, restartPattern, reportedBar);
		C2S_VALTAN_TEST_REQUEST alteredRestartRetry = restartPattern;
		alteredRestartRetry.strPatternId = "VALTAN_WHIRLWIND";

		const VALTAN_TEST_RESULT alteredRestartRetryResult =
			room.Evaluate_ValtanTest(TEST_SESSION, alteredRestartRetry, reportedBar);
		C2S_VALTAN_TEST_REQUEST staleRestart = restartPattern;
		staleRestart.iRequestSequence = 3u;

		const VALTAN_TEST_RESULT staleRestartResult = room.Evaluate_ValtanTest(TEST_SESSION, staleRestart, reportedBar);
		C2S_VALTAN_TEST_REQUEST wrongRevisionRestart = restartPattern;
		wrongRevisionRestart.iRequestSequence = 4u;
		wrongRevisionRestart.iPredecessorRoomTestEpoch = restartedEpoch;
		wrongRevisionRestart.iPredecessorPatternSequence = restartedSequence;
		wrongRevisionRestart.ExpectedDefinitionRevision = restartedRevision;
		wrongRevisionRestart.ExpectedDefinitionRevision.Bytes[0] ^= 0x5au;

		const VALTAN_TEST_RESULT wrongRevisionResult =
			room.Evaluate_ValtanTest(TEST_SESSION, wrongRevisionRestart, reportedBar);
		C2S_VALTAN_TEST_REQUEST wrongReplacementRestart = restartPattern;
		wrongReplacementRestart.iRequestSequence = 5u;
		wrongReplacementRestart.iPredecessorRoomTestEpoch = restartedEpoch;
		wrongReplacementRestart.iPredecessorPatternSequence = restartedSequence;
		wrongReplacementRestart.ExpectedDefinitionRevision = restartedRevision;
		wrongReplacementRestart.ReplacementDefinitionRevision.Bytes[0] ^= 0xa5u;

		const VALTAN_TEST_RESULT wrongReplacementResult =
			room.Evaluate_ValtanTest(TEST_SESSION, wrongReplacementRestart, reportedBar);

		testBoss = room.Find_TestBoss();
		tests.Require(
			VALTAN_TEST_RESULT::QUEUED == exactRestartRetryResult &&
				VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST == alteredRestartRetryResult &&
				VALTAN_TEST_RESULT::REJECTED_STALE_TEST == staleRestartResult &&
				VALTAN_TEST_RESULT::REJECTED_STALE_TEST == wrongRevisionResult &&
				VALTAN_TEST_RESULT::REJECTED_OCCURRENCE_PRESERVED == wrongReplacementResult && nullptr != testBoss &&
				"VALTAN_FIST_IN_OUT" == testBoss->strPatternId && restartedSequence == testBoss->iPatternSequence &&
				restartedEpoch == room.m_ValtanPatternIdTest.iRoomTestEpoch &&
				restartedRevision == room.m_ValtanPatternIdTest.PinnedDefinitionRevision,
			"Reject stale predecessor or inactive replacement Restart CAS without replacing the successor occurrence");

		/* Force the canonical reset preflight to fail after bait staging. The live
		   player's pose, movement and combat-ready state must remain byte-for-byte
		   equivalent for every field the bait helper can change. */

		SERVER_PLAYER& liveTestPlayer = room.m_Players.at(TEST_PLAYER);
		liveTestPlayer.fPositionX += 37.f;
		liveTestPlayer.fPositionZ -= 19.f;
		liveTestPlayer.fYawDegrees = 123.f;
		liveTestPlayer.isCombatReady = false;
		liveTestPlayer.hasMoveGoal = true;
		liveTestPlayer.fMoveGoalX = liveTestPlayer.fPositionX + 1.f;
		liveTestPlayer.fMoveGoalZ = liveTestPlayer.fPositionZ + 2.f;
		liveTestPlayer.MovePath = {SERVER_NAV_POINT{1.f, 2.f, 3.f}, SERVER_NAV_POINT{4.f, 5.f, 6.f}};
		liveTestPlayer.iMovePathIndex = 1u;
		liveTestPlayer.iCurrentSkillId = 34010u;
		liveTestPlayer.fActionElapsedSeconds = 1.25f;
		liveTestPlayer.hasSkillTarget = true;
		liveTestPlayer.fSkillTargetX = 7.f;
		liveTestPlayer.fSkillTargetY = 8.f;
		liveTestPlayer.fSkillTargetZ = 9.f;
		liveTestPlayer.iComboStage = 2u;
		liveTestPlayer.hasBufferedComboInput = true;
		liveTestPlayer.fBufferedComboAimX = -0.25f;
		liveTestPlayer.fBufferedComboAimZ = 0.75f;
		liveTestPlayer.fBufferedComboAimDistance = 12.f;
		liveTestPlayer.PendingCommand.eKind = PLAYER_PENDING_COMMAND_KIND::SKILL;
		liveTestPlayer.PendingCommand.iClientSequence = 44u;
		liveTestPlayer.PendingCommand.iSkillId = 34010u;
		liveTestPlayer.PendingCommand.fX = 10.f;
		liveTestPlayer.PendingCommand.fZ = 11.f;

		/* Keep this fixture name-addressed: SERVER_TRIGGER_MOVE gained authored
		TrackMove samples for the Stage_3 wall climb, so positional aggregate
		initialisation would silently couple this unrelated test test to its
		field order. */
		SERVER_TRIGGER_MOVE preservedTriggerMove{};
		preservedTriggerMove.fStartX = 1.f;
		preservedTriggerMove.fStartY = 2.f;
		preservedTriggerMove.fStartZ = 3.f;
		preservedTriggerMove.fTargetX = 4.f;
		preservedTriggerMove.fTargetY = 5.f;
		preservedTriggerMove.fTargetZ = 6.f;
		preservedTriggerMove.fDurationSeconds = .75f;
		preservedTriggerMove.fElapsedSeconds = .25f;
		preservedTriggerMove.fArcHeight = 1.5f;
		preservedTriggerMove.eKoukuHudModeOnArrival = KOUKU_HUD_MODE::END;
		preservedTriggerMove.isActive = true;
		liveTestPlayer.TriggerMove = std::move(preservedTriggerMove);

		const SERVER_PLAYER playerBeforeFailedRestart = liveTestPlayer;
		const SERVER_WORLD_ENTITY bossBeforeFailedRestart = *testBoss;
		const CGameRoom::VALTAN_PATTERN_ID_TEST_STATE testBeforeFailedRestart = room.m_ValtanPatternIdTest;
		const uint32_t nextEpochBeforeFailedRestart = room.m_iNextValtanTestEpoch;
		const size_t lifecycleCountBeforeFailedRestart = room.m_PendingValtanTestLifecycle.size();
		vector<COMBAT_OBJECT_SNAPSHOT> combatObjectsBeforeFailedRestart;
		const bool capturedCombatObjectsBeforeFailedRestart =
			room.m_CombatObjectRuntime.Build_Snapshots(combatObjectsBeforeFailedRestart);
		auto* resetPlacement = const_cast<WORLD_BOOTSTRAP_PLACEMENT*>(room.Find_Placement("boss.valtan.center"));
		const bool placementEnabledBefore = nullptr != resetPlacement && resetPlacement->isEnabled;

		if (nullptr != resetPlacement)
		{
			resetPlacement->isEnabled = true;
		}

		C2S_VALTAN_TEST_REQUEST failedRestart = restartPattern;
		failedRestart.iRequestSequence = 6u;
		failedRestart.iPredecessorRoomTestEpoch = restartedEpoch;
		failedRestart.iPredecessorPatternSequence = restartedSequence;
		failedRestart.ExpectedDefinitionRevision = restartedRevision;

		const VALTAN_TEST_RESULT failedRestartResult =
			room.Evaluate_ValtanTest(TEST_SESSION, failedRestart, reportedBar);

		if (nullptr != resetPlacement)
		{
			resetPlacement->isEnabled = placementEnabledBefore;
		}

		testBoss = room.Find_TestBoss();

		const SERVER_PLAYER& playerAfterFailedRestart = room.m_Players.at(TEST_PLAYER);
		// 재시작의 초기 위치 검사를 실패시킨 뒤 이전 플레이어 자세와 전투 상태, 보스 회차를 함께 읽는다.
		// 보스만 돌아와도 플레이어가 초기화됐다면 롤백은 불완전하다.
		tests.Require(
			nullptr != resetPlacement && VALTAN_TEST_RESULT::REJECTED_OCCURRENCE_PRESERVED == failedRestartResult &&
				playerBeforeFailedRestart.fPositionX == playerAfterFailedRestart.fPositionX &&
				playerBeforeFailedRestart.fPositionY == playerAfterFailedRestart.fPositionY &&
				playerBeforeFailedRestart.fPositionZ == playerAfterFailedRestart.fPositionZ &&
				playerBeforeFailedRestart.fYawDegrees == playerAfterFailedRestart.fYawDegrees &&
				playerBeforeFailedRestart.isCombatReady == playerAfterFailedRestart.isCombatReady &&
				playerBeforeFailedRestart.eAction == playerAfterFailedRestart.eAction &&
				playerBeforeFailedRestart.hasMoveGoal == playerAfterFailedRestart.hasMoveGoal &&
				playerBeforeFailedRestart.fMoveGoalX == playerAfterFailedRestart.fMoveGoalX &&
				playerBeforeFailedRestart.fMoveGoalZ == playerAfterFailedRestart.fMoveGoalZ &&
				playerBeforeFailedRestart.TriggerMove.isActive == playerAfterFailedRestart.TriggerMove.isActive &&
				nullptr != testBoss && bossBeforeFailedRestart.iPatternSequence == testBoss->iPatternSequence &&
				bossBeforeFailedRestart.strPatternId == testBoss->strPatternId &&
				bossBeforeFailedRestart.eAction == testBoss->eAction &&
				bossBeforeFailedRestart.fPositionX == testBoss->fPositionX &&
				bossBeforeFailedRestart.fPositionZ == testBoss->fPositionZ,
			"Rollback player pose/combat state and boss occurrence when Restart reset preflight fails");

		/* Complete Play carries the exact definition revision observed by the
		   Client. A stale revision must reject before any boss, player, arena, or
		   lifecycle mutation even though the request receipt itself is admitted. */
		const SERVER_PLAYER playerBeforeStaleCompletePlay = room.m_Players.at(TEST_PLAYER);
		const SERVER_WORLD_ENTITY bossBeforeStaleCompletePlay = *testBoss;
		const CGameRoom::VALTAN_PATTERN_ID_TEST_STATE testBeforeStaleCompletePlay = room.m_ValtanPatternIdTest;
		const uint32_t nextEpochBeforeStaleCompletePlay = room.m_iNextValtanTestEpoch;
		const size_t lifecycleCountBeforeStaleCompletePlay = room.m_PendingValtanTestLifecycle.size();
		const vector<WORLD_DESTRUCTION_GROUP_STATE> destructionBeforeStaleCompletePlay =
			room.m_WorldDestructionRuntime.Get_GroupStates();
		const vector<ENCOUNTER_PROP_SLOT_STATE> propsBeforeStaleCompletePlay =
			room.m_EncounterPropRuntime.Get_SlotStates();
		const uint64_t navigationBeforeStaleCompletePlay = room.m_ServerNavigation.Get_Revision();
		const uint64_t collisionBeforeStaleCompletePlay = room.m_ServerCollisionSystem.Get_Revision();
		const uint32_t pillarBreakBeforeStaleCompletePlay = room.m_iPillarTestBreakTick;
		const bool pillarCycleBeforeStaleCompletePlay = room.m_bPillarTestCycleArmed;
		C2S_VALTAN_TEST_REQUEST staleCompletePlay{};
		staleCompletePlay.iRequestSequence = 7u;
		staleCompletePlay.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
		staleCompletePlay.strBossPlacementId = "boss.valtan.center";
		staleCompletePlay.strPatternId = "VALTAN_WHIRLWIND";
		staleCompletePlay.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
		staleCompletePlay.ExpectedDefinitionRevision.Bytes[0] ^= 0x5au;

		const VALTAN_TEST_RESULT staleCompletePlayResult =
			room.Evaluate_ValtanTest(TEST_SESSION, staleCompletePlay, reportedBar);

		testBoss = room.Find_TestBoss();

		const SERVER_PLAYER& playerAfterStaleCompletePlay = room.m_Players.at(TEST_PLAYER);
		tests.Require(
			VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST == staleCompletePlayResult && nullptr != testBoss &&
				CValtanTestChecks::Same_BaitMutablePlayerState(
					playerBeforeStaleCompletePlay,
					playerAfterStaleCompletePlay) &&
				CValtanTestChecks::Same_RestartMutableBossState(bossBeforeStaleCompletePlay, *testBoss) &&
				testBeforeStaleCompletePlay.ePhase == room.m_ValtanPatternIdTest.ePhase &&
				testBeforeStaleCompletePlay.iOwnerSessionId == room.m_ValtanPatternIdTest.iOwnerSessionId &&
				testBeforeStaleCompletePlay.iRequestSequence == room.m_ValtanPatternIdTest.iRequestSequence &&
				testBeforeStaleCompletePlay.iRoomTestEpoch == room.m_ValtanPatternIdTest.iRoomTestEpoch &&
				testBeforeStaleCompletePlay.iExpectedPatternSequence ==
					room.m_ValtanPatternIdTest.iExpectedPatternSequence &&
				testBeforeStaleCompletePlay.PinnedDefinitionRevision ==
					room.m_ValtanPatternIdTest.PinnedDefinitionRevision &&
				nextEpochBeforeStaleCompletePlay == room.m_iNextValtanTestEpoch &&
				lifecycleCountBeforeStaleCompletePlay == room.m_PendingValtanTestLifecycle.size() &&
				CValtanTestChecks::Same_DestructionState(
					destructionBeforeStaleCompletePlay,
					room.m_WorldDestructionRuntime.Get_GroupStates()) &&
				CValtanTestChecks::Same_PropState(
					propsBeforeStaleCompletePlay,
					room.m_EncounterPropRuntime.Get_SlotStates()) &&
				navigationBeforeStaleCompletePlay == room.m_ServerNavigation.Get_Revision() &&
				collisionBeforeStaleCompletePlay == room.m_ServerCollisionSystem.Get_Revision() &&
				pillarBreakBeforeStaleCompletePlay == room.m_iPillarTestBreakTick &&
				pillarCycleBeforeStaleCompletePlay == room.m_bPillarTestCycleArmed,
			"Reject stale Complete Play revision before mutating boss, player, arena, or lifecycle state");

		room.m_Players.clear();
		room.m_PlayerIdBySessionId.clear();
		tests.Require(
			room.Reset_ValtanArenaWhenEmpty() && 0u == room.m_iValtanTestArmedHealthBar,
			"Drop the armed test bar with the encounter reset");
	}
}

NS_END
