// 발탄 도구 실행의 패턴 흐름·타임라인·전투 페이지를 승인·준비·진행·정리하고, 실행에 필요한 정의 세대를 추적한다.

#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "ServerCombatHitRuntime.h"
#include "Network/PacketMessages.h"
#include "Network/PacketWriter.h"
#include "Gameplay/WorldCollisionContract.h"
#include <cctype>
#include <cstdlib>
#include <new>
#include "GameRoom_Internal.h"

using namespace GameRoomDetail;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

LostArk::Shared::VALTAN_TEST_RESULT CGameRoom::Reject_ValtanPredecessor(
	const bool isPatternIdRestart, const LostArk::Shared::VALTAN_TEST_RESULT ordinary)
{
	return isPatternIdRestart ? VALTAN_TEST_RESULT::REJECTED_OCCURRENCE_PRESERVED : ordinary;
}

auto CGameRoom::Find_RequestedPattern(
	const vector<BOSS_PATTERN_DEFINITION>& entries, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& pattern = *it;

		if (pattern.strPatternId == request.strPatternId)
		{
			return it;
		}
	}

	return std::end(entries);
}

LostArk::Shared::VALTAN_TEST_RESULT CGameRoom::Evaluate_ValtanTestRequest(
	const SESSION_ID sessionId,
	const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request,
	uint32_t& currentHealthBar,
	const bool isPatternIdPlay,
	const bool isPatternIdRestart,
	const bool isPatternIdCommand,
	bool& shouldStorePatternIdReceipt)
{
	const bool isValtanArena = WORLD_ID::VALTAN_ARENA == m_eWorldId;
	const bool isCharacterSelectArena = WORLD_ID::CHARACTER_SELECT_ARENA == m_eWorldId;

	if ((!isPatternIdCommand && !isValtanArena) || (isPatternIdCommand && !isValtanArena && !isCharacterSelectArena) ||
		!m_PlayerIdBySessionId.contains(sessionId))
	{
		return VALTAN_TEST_RESULT::REJECTED_WRONG_WORLD;
	}

	if (isPatternIdCommand)
	{
		const auto handled = m_ValtanPatternIdTestSequenceBySessionId.find(sessionId);

		if (0u == request.iRequestSequence)
		{
			shouldStorePatternIdReceipt = false;
			return VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST;
		}

		if (m_ValtanPatternIdTestSequenceBySessionId.end() != handled)
		{
			const auto& prior = handled->second;

			// 판단 1. 같은 세션·요청 번호가 다시 왔을 때는 실제 내용도 지난 요청과 같은지 확인한다. 번호를 재사용해 다른 명령을 재시도처럼 보낼 수 없게 한다.
			if (request.iRequestSequence == prior.Request.iRequestSequence)
			{
				shouldStorePatternIdReceipt = false;

				const bool exactRetry =
					request.eOperation == prior.Request.eOperation &&
					request.iTargetHealthBar == prior.Request.iTargetHealthBar &&
					request.strBossPlacementId == prior.Request.strBossPlacementId &&
					request.strPatternId == prior.Request.strPatternId &&
					request.iPredecessorRoomTestEpoch == prior.Request.iPredecessorRoomTestEpoch &&
					request.iPredecessorPatternSequence == prior.Request.iPredecessorPatternSequence &&
					request.iExpectedNextRequestSequence == prior.Request.iExpectedNextRequestSequence &&
					request.ExpectedDefinitionRevision == prior.Request.ExpectedDefinitionRevision &&
					request.ReplacementDefinitionRevision == prior.Request.ReplacementDefinitionRevision;

				if (!exactRetry)
				{
					return VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST;
				}

				currentHealthBar = prior.iCurrentHealthBar;

				// 판단 1-1. 이전 재시작이 기존 발생을 보존한 채 거절됐으면 실제 선행 보스와 현재 보관한 회차를 다시 확인한다. 예전 거절만 보고 현재 발생을 중단하지 않는다.
				if (VALTAN_TEST_RESULT::REJECTED_OCCURRENCE_PRESERVED == prior.Result &&
					VALTAN_TEST_OPERATION::RESTART_PATTERN_ID == prior.Request.eOperation)
				{
					SERVER_WORLD_ENTITY* const predecessorBoss = Find_TestBoss(prior.Request.strBossPlacementId);
					const auto& predecessor = m_ValtanPatternIdTest;
					const bool sameIdentity =
						nullptr != predecessorBoss && predecessor.iOwnerSessionId == sessionId &&
						predecessor.iRoomTestEpoch == prior.Request.iPredecessorRoomTestEpoch &&
						predecessor.iExpectedPatternSequence == prior.Request.iPredecessorPatternSequence &&
						predecessor.PinnedDefinitionRevision == prior.Request.ExpectedDefinitionRevision &&
						predecessor.strBossPlacementId == prior.Request.strBossPlacementId &&
						predecessor.strPatternId == prior.Request.strPatternId &&
						predecessorBoss->iNetEntityId == predecessor.iBossEntityId &&
						!predecessorBoss->bMechanicLedgerRequiresReset;
					const bool activePredecessor =
						sameIdentity && VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == predecessor.ePhase &&
						((predecessorBoss->iPatternSequence == predecessor.iExpectedPatternSequence &&
						  predecessorBoss->strPatternId == predecessor.strPatternId &&
						  predecessorBoss->PinnedDefinitionRevision == predecessor.PinnedDefinitionRevision) ||
						 Is_ValtanOutcomeFollowupInFlight(
							 *predecessorBoss,
							 predecessor.iExpectedPatternSequence,
							 predecessor.PinnedDefinitionRevision));
					const bool completedPredecessor =
						sameIdentity && VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == predecessor.ePhase &&
						Has_ValtanOutcomeGroupCompleted(
							*predecessorBoss,
							predecessor.iExpectedPatternSequence,
							predecessor.PinnedDefinitionRevision);

					if (!activePredecessor && !completedPredecessor)
					{
						return VALTAN_TEST_RESULT::REJECTED_STALE_TEST;
					}

					Queue_ValtanTestLifecycle(
						predecessor.iOwnerSessionId,
						predecessor.iRequestSequence,
						predecessor.iRoomTestEpoch,
						predecessor.iExpectedPatternSequence,
						predecessor.strPatternId,
						predecessor.PinnedDefinitionRevision,
						activePredecessor ? VALTAN_TEST_LIFECYCLE_STATE::ACTIVE
										  : VALTAN_TEST_LIFECYCLE_STATE::COMPLETED);
					return prior.Result;
				}

				bool replayedCurrentLifecycle = false;

				// 판단 1-2. 같은 예약 요청이 여전히 실행 중일 때에는 현재 단계에 해당하는 수명 알림을 다시 준비한다. 새 보스나 패턴을 중복 시작하지 않는다.
				if (VALTAN_TEST_RESULT::QUEUED == prior.Result &&
					request.iRequestSequence == m_ValtanPatternIdTest.iRequestSequence &&
					!m_ValtanPatternIdTest.bAdoptedLivePredecessor)
				{
					switch (m_ValtanPatternIdTest.ePhase)
					{
					case VALTAN_PATTERN_ID_TEST_PHASE::PENDING:
						Queue_ValtanPatternIdTestLifecycle(
							m_ValtanPatternIdTest.bReportedWaitingForPlayer
								? VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER
								: VALTAN_TEST_LIFECYCLE_STATE::PENDING);
						break;
					case VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE:
						Queue_ValtanPatternIdTestLifecycle(VALTAN_TEST_LIFECYCLE_STATE::ACTIVE);
						break;
					case VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD:
						Queue_ValtanPatternIdTestLifecycle(VALTAN_TEST_LIFECYCLE_STATE::COMPLETED);
						break;
					default:
						break;
					}

					replayedCurrentLifecycle = true;
				}

				if (VALTAN_TEST_RESULT::QUEUED == prior.Result && !replayedCurrentLifecycle && prior.LastLifecycle)
				{
					m_PendingValtanTestLifecycle.push_back({sessionId, *prior.LastLifecycle});
				}

				return prior.Result;
			}

			if (!Is_NewerSequence(request.iRequestSequence, prior.Request.iRequestSequence))
			{
				shouldStorePatternIdReceipt = false;
				return VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST;
			}
		}
	}
	else
	{
		const auto handled = m_ValtanTestSequenceBySessionId.find(sessionId);

		if (0u == request.iRequestSequence || (m_ValtanTestSequenceBySessionId.end() != handled &&
											   !Is_NewerSequence(request.iRequestSequence, handled->second)))
		{
			return VALTAN_TEST_RESULT::DUPLICATE_IGNORED;
		}

		m_ValtanTestSequenceBySessionId.insert_or_assign(sessionId, request.iRequestSequence);
	}

	const GameplayDataRevision activeDefinitionRevision = m_GameplayCatalog.Get_ActiveRevision();

	/* Complete Play는 Client가 확인한 정확한 세대와
		   일치할 때만 실행한다. 지연된 요청은 플레이어의 변경 사본을
		   만들거나 보스·예약 패턴·아레나 상태를 초기화하기 전에 거부한다. */
	// 판단 2. ID로 패턴을 시작할 때는 요청에서 기대한 정의 리비전이 실제 재생 기준과 일치해야 한다. 이름이 같아도 다른 세대의 패턴으로 시작하지 않는다.
	if (isPatternIdPlay && request.ExpectedDefinitionRevision != activeDefinitionRevision)
	{
		m_strStatus = "Valtan Complete Play expected definition revision is no longer active";
		return VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST;
	}

	if (Is_ValtanPatternIdTestRunning() && !isPatternIdRestart)
	{
		m_strStatus = "Valtan stable-ID pattern test is already "
					  "pending or active: " +
					  m_ValtanPatternIdTest.strPatternId;
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	if (Is_ValtanPatternFlowRunning())
	{
		m_strStatus = "A Valtan pattern flow is already pending or active";
		return isPatternIdRestart ? VALTAN_TEST_RESULT::REJECTED_STALE_TEST
								  : VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	if (isPatternIdCommand)
	{
		CPacketWriter wireValidation;

		if (!Write_Message(wireValidation, request) || 0u != request.iTargetHealthBar ||
			request.strBossPlacementId.empty() || request.strPatternId.empty())
		{
			return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
		}

		const char* expectedPlacementId =
			isValtanArena ? VALTAN_ARENA_TEST_PLACEMENT_ID : CHARACTER_SELECT_TEST_PLACEMENT_ID;

		if (request.strBossPlacementId != expectedPlacementId)
		{
			return VALTAN_TEST_RESULT::REJECTED_NO_BOSS;
		}

		SERVER_WORLD_ENTITY* boss = Find_TestBoss(request.strBossPlacementId);

		if (nullptr == boss)
		{
			return VALTAN_TEST_RESULT::REJECTED_NO_BOSS;
		}

		currentHealthBar = CValtanBrain::Calculate_HealthBar(*boss);

		if (0u == boss->iCurrentHp || SERVER_ENTITY_ACTION::DEAD == boss->eAction)
		{
			return VALTAN_TEST_RESULT::REJECTED_BOSS_DEAD;
		}

		/* 재시작은 현재 실행이 요청의 선행 실행과 정확히 일치할 때만 허용한다.
			   패턴 ID만 같은 지연 패킷은 후속 실행을 대신 재시작할 수 없다. */
		if (isPatternIdRestart)
		{
			const auto& predecessor = m_ValtanPatternIdTest;
			const bool activeRootOccurrence =
				VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == predecessor.ePhase &&
				((boss->iPatternSequence == predecessor.iExpectedPatternSequence &&
				  boss->strPatternId == predecessor.strPatternId &&
				  boss->PinnedDefinitionRevision == predecessor.PinnedDefinitionRevision) ||
				 Is_ValtanOutcomeFollowupInFlight(
					 *boss,
					 predecessor.iExpectedPatternSequence,
					 predecessor.PinnedDefinitionRevision));
			const bool completedRootOccurrence = VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == predecessor.ePhase &&
												 Has_ValtanOutcomeGroupCompleted(
													 *boss,
													 predecessor.iExpectedPatternSequence,
													 predecessor.PinnedDefinitionRevision);

			if ((m_ValtanNextPattern.Get_Reservation() != nullptr) ||
				request.iPredecessorRoomTestEpoch != predecessor.iRoomTestEpoch ||
				request.iPredecessorPatternSequence != predecessor.iExpectedPatternSequence ||
				request.ExpectedDefinitionRevision != predecessor.PinnedDefinitionRevision ||
				request.strBossPlacementId != predecessor.strBossPlacementId ||
				request.strPatternId != predecessor.strPatternId || boss->iNetEntityId != predecessor.iBossEntityId ||
				boss->strPlacementId != predecessor.strBossPlacementId || boss->bMechanicLedgerRequiresReset ||
				(!activeRootOccurrence && !completedRootOccurrence))
			{
				m_strStatus = "Valtan restart predecessor occurrence is no longer current";
				return VALTAN_TEST_RESULT::REJECTED_STALE_TEST;
			}

			if (sessionId != predecessor.iOwnerSessionId)
			{
				return VALTAN_TEST_RESULT::REJECTED_NOT_OWNER;
			}

			if (!activeRootOccurrence && !completedRootOccurrence)
			{
				return VALTAN_TEST_RESULT::REJECTED_STALE_TEST;
			}

			/* 교체 전 패턴이 고정한 버전과 교체할 세대는 별개의 비교
				   조건이다. 현재 실행이 실제 선행 패턴과 정확히 일치하는지 먼저
				   확인한 뒤, 그 실행을 보존하는 거절 결과를 돌려준다. */
			if (request.ReplacementDefinitionRevision != activeDefinitionRevision)
			{
				m_strStatus = "Valtan restart replacement definition revision is no longer active";
				return VALTAN_TEST_RESULT::REJECTED_OCCURRENCE_PRESERVED;
			}
		}

		if (0u == m_iNextValtanTestEpoch || (numeric_limits<uint32_t>::max)() == boss->iPatternSequence)
		{
			m_strStatus = "Valtan test identity stream is exhausted";
			return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE);
		}

		const GameplayDataRevision commandDefinitionRevision =
			isPatternIdRestart ? request.ReplacementDefinitionRevision : activeDefinitionRevision;
		const CGameplayCatalog* const commandDefinitions = m_GameplayCatalog.Resolve(commandDefinitionRevision);
		const vector<BOSS_PATTERN_DEFINITION>* patterns =
			nullptr == commandDefinitions ? nullptr : commandDefinitions->Find_BossPatterns(boss->strEncounterId);

		if (nullptr == patterns || patterns->end() == Find_RequestedPattern(*patterns, request))
		{
			return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE);
		}

		if (isCharacterSelectArena && Is_CharacterSelectEnvironmentDependentPattern(request.strPatternId))
		{
			m_strStatus = "Character Select cannot test an arena-environment pattern";
			return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE);
		}

		if (VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase)
		{
			return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE);
		}

		/* 발탄 아레나는 기존처럼 한 번의 입력으로 유도 지점에
			   배치한다. 직업 선택의 독립 방에는 이 입장 트리거가 없어
			   플레이어가 생성된 보스와 이미 교전해야 한다. 아레나 플레이어는
			   사본에서 준비해 거절 시 현재 자세나 전투 상태를 보존한다. */
		SERVER_PLAYER* livePlayer = nullptr;
		optional<SERVER_PLAYER> stagedPlayer;

		// 판단 3. 발탄 아레나 시험에서는 요청자의 세션이 현재 플레이어와 연결돼야 한다. 개인 선택 방의 시험 준비를 그대로 공유 전투에 적용하지 않는다.
		if (isValtanArena)
		{
			const auto playerId = m_PlayerIdBySessionId.find(sessionId);

			if (m_PlayerIdBySessionId.end() == playerId)
			{
				return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PLAYER_NOT_ENGAGED);
			}

			const auto player = m_Players.find(playerId->second);

			if (m_Players.end() == player || 0u == player->second.iCurrentHp)
			{
				return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PLAYER_NOT_ENGAGED);
			}

			livePlayer = &player->second;
			stagedPlayer = player->second;
			stagedPlayer->isCombatReady = true;

			if (!m_ServerTriggerSystem.Place_PlayerAtValtanTestBait(
					*stagedPlayer,
					0u == m_iServerTick ? 1u : m_iServerTick))
			{
				return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PLAYER_NOT_ENGAGED);
			}
		}

		if (!isValtanArena && !Has_EngagedTestPlayer(*boss))
		{
			return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PLAYER_NOT_ENGAGED);
		}

		const uint32_t resetTick = 0u == m_iServerTick ? 1u : m_iServerTick;
		string resetStatus;

		/* 현재 실행을 변경하기 전 정본 보스 교체를 먼저 검증한다. 지원하는
			   두 월드 모두 보스만 초기화하며, Complete Play가 새
			   아레나 프리셋을 암묵적으로 적용하지 않는다. */
		SERVER_WORLD_ENTITY resetProbe{};

		if (!Build_ValtanBossOnlyTestReset(*boss, resetTick, resetProbe, resetStatus))
		{
			m_strStatus = std::move(resetStatus);
			return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE);
		}

		if (resetProbe.PinnedDefinitionRevision != commandDefinitionRevision)
		{
			m_strStatus = "Valtan restart reset did not use the admitted replacement definition";
			return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE);
		}

		// 판단 4. 후보 플레이어가 있으면 초기화할 보스와의 거리를 재본다. 두 객체가 존재하는 것만으로 교전 가능한 상태라고 승인하지 않는다.
		if (stagedPlayer)
		{
			const float deltaX = stagedPlayer->fPositionX - resetProbe.fPositionX;
			const float deltaZ = stagedPlayer->fPositionZ - resetProbe.fPositionZ;

			if (0u == stagedPlayer->iCurrentHp || !stagedPlayer->isCombatReady ||
				PLAYER_ACTION_STATE::DEAD == stagedPlayer->eAction ||
				PLAYER_ACTION_STATE::FALLING == stagedPlayer->eAction ||
				deltaX * deltaX + deltaZ * deltaZ > resetProbe.fEngageDistance * resetProbe.fEngageDistance)
			{
				return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PLAYER_NOT_ENGAGED);
			}
		}
		else if (!Has_EngagedTestPlayer(resetProbe))
		{
			return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PLAYER_NOT_ENGAGED);
		}

		if (!Reset_ValtanBossOnlyTestState(*boss, resetTick, resetStatus))
		{
			m_strStatus = std::move(resetStatus);
			return Reject_ValtanPredecessor(isPatternIdRestart, VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE);
		}

		if (nullptr != livePlayer && stagedPlayer)
		{
			*livePlayer = std::move(*stagedPlayer);
		}

		boss->bIntroPatternConsumed = true;
		boss->PendingPatternIds.push_back(request.strPatternId);
		m_ValtanPatternIdTest.ePhase = VALTAN_PATTERN_ID_TEST_PHASE::PENDING;
		m_ValtanPatternIdTest.iOwnerSessionId = sessionId;
		m_ValtanPatternIdTest.iBossEntityId = boss->iNetEntityId;
		m_ValtanPatternIdTest.iExpectedPatternSequence = boss->iPatternSequence + 1u;
		m_ValtanPatternIdTest.strBossPlacementId = boss->strPlacementId;
		m_ValtanPatternIdTest.strPatternId = request.strPatternId;
		m_ValtanPatternIdTest.iRequestSequence = request.iRequestSequence;
		m_ValtanPatternIdTest.iRoomTestEpoch = m_iNextValtanTestEpoch;
		m_iNextValtanTestEpoch =
			(numeric_limits<uint32_t>::max)() == m_iNextValtanTestEpoch ? 0u : m_iNextValtanTestEpoch + 1u;
		m_ValtanPatternIdTest.PinnedDefinitionRevision = commandDefinitionRevision;
		Queue_ValtanPatternIdTestLifecycle(VALTAN_TEST_LIFECYCLE_STATE::PENDING);
		m_iValtanTestArmedHealthBar = 0u;
		currentHealthBar = CValtanBrain::Calculate_HealthBar(*boss);
		m_strStatus = "Valtan pattern ID test queued: " + request.strPatternId;
		return VALTAN_TEST_RESULT::QUEUED;
	}

	/* 기존 형태의 요청을 계속 받는 항목은 환경 상태만 준비하는
		   SET_ARENA_PRESET이다. 제품 패턴 재생은 앞의
		   stable ID 분기에서 처리한다. */
	if (VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase)
	{
		m_strStatus = "Stop the active Valtan timeline row before changing the arena preset";
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	if (m_ValtanFightPageStart.Is_Active())
	{
		m_strStatus = "Wait for the active Valtan fight page environment to finish";
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	SERVER_WORLD_ENTITY* boss = Find_TestBoss();

	if (nullptr == boss)
	{
		(void)Activate_Encounter("boss.valtan.center");
		boss = Find_TestBoss();
	}

	if (nullptr == boss)
	{
		return VALTAN_TEST_RESULT::REJECTED_NO_BOSS;
	}

	currentHealthBar = CValtanBrain::Calculate_HealthBar(*boss);

	if (0u == boss->iCurrentHp || SERVER_ENTITY_ACTION::DEAD == boss->eAction)
	{
		return VALTAN_TEST_RESULT::REJECTED_BOSS_DEAD;
	}

	VALTAN_TIMELINE_ARENA_STATE arenaState = VALTAN_TIMELINE_ARENA_STATE::FRESH;
	const char* presetLabel = nullptr;

	if (!Resolve_ValtanArenaPreset(request.iTargetHealthBar, arenaState, presetLabel))
	{
		m_strStatus = "Valtan arena preset identity is invalid";
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	const uint32_t presetTick = 0u == m_iServerTick ? 1u : m_iServerTick;

	/* 실제 아레나를 초기화하기 전에 파괴 관계 전체를 복사본으로
		   검증한다. 잘못된 바인딩이 있어도 관찰 중인 상태를 보존한다. */
	CWorldDestructionRuntime stagedRuntime = m_WorldDestructionRuntime;
	string presetStatus;

	if (!stagedRuntime.Reset(presetStatus, presetTick))
	{
		m_strStatus = "Valtan arena preset reset preflight failed: " + presetStatus;
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	WORLD_DESTRUCTION_TRANSACTION stagedTransaction{};
	vector<string> stagedExpectedGone;

	if (!Prepare_ValtanTimelineArenaState(
			stagedRuntime,
			*boss,
			arenaState,
			presetTick,
			stagedTransaction,
			stagedExpectedGone,
			presetStatus) ||
		(!stagedTransaction.Transitions.empty() && !stagedRuntime.Commit(stagedTransaction, presetStatus)))
	{
		m_strStatus = "Valtan arena preset graph preflight failed: " + presetStatus;
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	if (!Reset_ValtanTestState(*boss, presetTick, presetStatus))
	{
		m_strStatus = std::move(presetStatus);
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	WORLD_DESTRUCTION_TRANSACTION transaction{};
	vector<string> expectedGone;

	if (!Prepare_ValtanTimelineArenaState(
			m_WorldDestructionRuntime,
			*boss,
			arenaState,
			presetTick,
			transaction,
			expectedGone,
			presetStatus) ||
		(!transaction.Transitions.empty() &&
		 !Commit_WorldDestructionTransaction(transaction, {}, presetTick, presetStatus)))
	{
		const string failure = presetStatus;
		string rollbackStatus;
		(void)Reset_ValtanTestState(*boss, presetTick, rollbackStatus);
		m_strStatus = "Valtan arena preset commit rolled back to Fresh: " + failure;
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	/* 선택한 벽·바닥 상태를 확인할 동안 서버 보스는 대기한다.
		   stable ID 패턴 명령은 이 대기를 교체하되 아레나를 Fresh
		   프리셋으로 초기화하지 않는다. */
	boss->bIntroPatternConsumed = true;
	boss->bAutomaticPatternSequenceTestOverride = true;
	boss->bAutomaticPatternSequenceTestHold = true;
	boss->PendingPatternIds.clear();
	currentHealthBar = CValtanBrain::Calculate_HealthBar(*boss);
	m_iValtanTestArmedHealthBar = 0u;
	m_ValtanTestSequenceBySessionId.insert_or_assign(sessionId, request.iRequestSequence);
	m_strStatus = string("Valtan arena preset staged: ") + (nullptr == presetLabel ? "UNKNOWN" : presetLabel);

	return VALTAN_TEST_RESULT::QUEUED;
}

auto CGameRoom::Find_PendingLifecycle(
	vector<TARGETED_VALTAN_TEST_LIFECYCLE>& entries,
	const SESSION_ID sessionId,
	const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request)
{
	for (auto it = std::rbegin(entries); it != std::rend(entries); ++it)
	{
		const auto& pending = *it;

		if (sessionId == pending.iSessionId && request.iRequestSequence == pending.Message.iRequestSequence &&
			request.strPatternId == pending.Message.strPatternId)
		{
			return it;
		}
	}

	return std::rend(entries);
}

// 호출 · CGameRoom::Handle_ValtanTest
LostArk::Shared::VALTAN_TEST_RESULT CGameRoom::Evaluate_ValtanTest(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request, uint32_t& outCurrentHealthBar)
{
	outCurrentHealthBar = 0u;

#ifndef _DEBUG
	if (WORLD_ID::VALTAN_ARENA != m_eWorldId)
	{
		return VALTAN_TEST_RESULT::REJECTED_WRONG_WORLD;
	}
#endif
	// 판단 1. 지정한 다음 패턴의 예약·해제와 실전 중 다음 패턴의 예약은 즉시 시험을 시작하는 명령과 따로 처리한다. 세 경우 모두 예약 전용 판정에 넘긴다.
	if (VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID == request.eOperation ||
		VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID == request.eOperation ||
		VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID == request.eOperation)
	{
		return Evaluate_ValtanNextPatternControl(sessionId, request, outCurrentHealthBar);
	}

	uint32_t& currentHealthBar = outCurrentHealthBar;
	const bool isPatternIdPlay = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID == request.eOperation;
	const bool isPatternIdRestart = VALTAN_TEST_OPERATION::RESTART_PATTERN_ID == request.eOperation;
	const bool isPatternIdCommand = isPatternIdPlay || isPatternIdRestart;
	const bool isArenaPreset = VALTAN_TEST_OPERATION::SET_ARENA_PRESET == request.eOperation;

	/* 정의 버전을 모르는 레벨 소유의 패턴·체력 줄·타임라인 명령은 폐기됐다.
	   요청 처리 기록이나 보스·플레이어·아레나를 변경하기 전에 거부한다. 제품
	   패턴은 stable ID와 revision이 있는 경로를 쓴다. */
	if (!isPatternIdCommand && !isArenaPreset)
	{
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	bool shouldStorePatternIdReceipt = isPatternIdCommand;

	const VALTAN_TEST_RESULT verdict = Evaluate_ValtanTestRequest(
		sessionId,
		request,
		currentHealthBar,
		isPatternIdPlay,
		isPatternIdRestart,
		isPatternIdCommand,
		shouldStorePatternIdReceipt);

	// 판단 2. 수신 확인이 필요한 패턴 ID 제어만 당시 요청·판정·체력 줄을 묶어 보관한다. 재전송 시 그 시점의 결과와 마지막 수명 상태를 재구성할 수 있다.
	if (shouldStorePatternIdReceipt)
	{
		VALTAN_PATTERN_ID_COMMAND_RECEIPT receipt{request, verdict, currentHealthBar};

		if (VALTAN_TEST_RESULT::QUEUED == verdict)
		{
			const auto lifecycle = Find_PendingLifecycle(m_PendingValtanTestLifecycle, sessionId, request);

			if (m_PendingValtanTestLifecycle.rend() != lifecycle)
			{
				receipt.LastLifecycle = lifecycle->Message;
			}
		}

		m_ValtanPatternIdTestSequenceBySessionId.insert_or_assign(sessionId, std::move(receipt));
	}

	return verdict;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_VALTAN_TEST_REQUEST를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_NumericBalanceProtocol(ServerGameplayContractTests_RevisionProtocol.cpp), CServerGameplayContractRunner::Run_ValtanResetlessNext(ServerGameplayContractTests_ValtanResetlessNext.cpp)
void CGameRoom::Handle_ValtanTest(const SESSION_ID sessionId, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);

	if (nullptr == session)
	{
		return;
	}

	uint32_t currentHealthBar = 0u;
	const LostArk::Shared::VALTAN_TEST_RESULT result = Evaluate_ValtanTest(sessionId, request, currentHealthBar);

	if (!Send_ValtanTestResult(session, request, result, currentHealthBar))
	{
		session->Request_Close();
	}
}

auto CGameRoom::Find_FlowPattern(
	const vector<BOSS_PATTERN_DEFINITION>& entries, const LostArk::Shared::VALTAN_PATTERN_FLOW_SLOT_WIRE& slot)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& pattern = *it;

		if (pattern.strPatternId == slot.strPatternId)
		{
			return it;
		}
	}

	return std::end(entries);
}

bool CGameRoom::Match_SlotPattern(const string& patternId, const LostArk::Shared::VALTAN_PATTERN_FLOW_SLOT_WIRE& slot)
{
	return patternId == slot.strPatternId;
}

// 호출 · CGameRoom::Handle_ValtanPatternFlowStart
LostArk::Shared::VALTAN_PATTERN_FLOW_RESULT CGameRoom::Evaluate_ValtanPatternFlowStart(
	const SESSION_ID sessionId,
	const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START& request,
	uint32_t& outRoomFlowEpoch,
	LostArk::Shared::GameplayDataRevision& outPinnedRevision,
	string& outReason)
{
	outRoomFlowEpoch = 0u;
	outPinnedRevision = {};
	outReason.clear();
	static constexpr string_view CANONICAL_BOSS_TOOL_FLOW_ID = "flow.valtan.boss-tool.default";

	if (WORLD_ID::VALTAN_ARENA != m_eWorldId || !m_PlayerIdBySessionId.contains(sessionId))
	{
		outReason = "Valtan pattern flow requires the Valtan Arena";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_WRONG_WORLD;
	}

	auto receipt = m_ValtanPatternFlowStartSequenceBySessionId.find(sessionId);

	if (0u == request.iRequestSequence || (m_ValtanPatternFlowStartSequenceBySessionId.end() != receipt &&
										   !Is_NewerSequence(request.iRequestSequence, receipt->second.iSequence)))
	{
		if (m_ValtanPatternFlowStartSequenceBySessionId.end() != receipt &&
			request.iRequestSequence == receipt->second.iSequence &&
			Build_PatternFlowStartRequestIdentity(request) == receipt->second.strRequestIdentity)
		{
			if (VALTAN_PATTERN_FLOW_RESULT::QUEUED == receipt->second.eResult && receipt->second.iRoomFlowEpoch != 0u &&
				receipt->second.PinnedDefinitionRevision.Is_Valid())
			{
				outRoomFlowEpoch = receipt->second.iRoomFlowEpoch;
				outPinnedRevision = receipt->second.PinnedDefinitionRevision;

				/* 같은 식별자의 요청이 다시 오면 재시작하지 않고 마지막 상태 알림만
				   재전송한다. 첫 응답이나 실행 알림을 놓친 UNCONFIRMED
				   Client가 ACTIVE 또는 종료 대기를 복구할 수 있다. */
				if (receipt->second.LastLifecycle.has_value())
				{
					m_PendingValtanPatternFlowLifecycle.push_back({sessionId, *receipt->second.LastLifecycle});
				}

				return VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED;
			}

			outReason = receipt->second.strReason;
			return receipt->second.eResult;
		}

		outReason = "Valtan pattern-flow request sequence is invalid or stale";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW;
	}

	m_ValtanPatternFlowStartSequenceBySessionId.insert_or_assign(
		sessionId,
		VALTAN_PATTERN_FLOW_COMMAND_RECEIPT{
			request.iRequestSequence,
			0u,
			request.strFlowId,
			request.strFlowRevision,
			{},
			{}});

	if (!request.ExpectedDefinitionRevision.Is_Valid() || !Is_StablePatternFlowId(request.strBossPlacementId) ||
		!Is_StablePatternFlowId(request.strFlowId) || !Is_PatternFlowRevision(request.strFlowRevision) ||
		!Is_StablePatternFlowId(request.strStartSlotId) || request.Slots.empty() ||
		request.Slots.size() > MAX_VALTAN_PATTERN_FLOW_SLOTS ||
		request.iInterStepPursuitMs < MIN_VALTAN_PATTERN_FLOW_INTER_STEP_PURSUIT_MS ||
		request.iInterStepPursuitMs > MAX_VALTAN_PATTERN_FLOW_INTER_STEP_PURSUIT_MS)
	{
		outReason = "Valtan pattern-flow request is invalid";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW;
	}

	const GameplayDataRevision activeDefinitionRevision = m_GameplayCatalog.Get_ActiveRevision();

	// 판단 1. 시작 요청의 정의 revision이 이미 교체됐으면 거절과 당시 범위를 보관한다. 다른 세대에서 같은 흐름 이름을 그대로 재생하지 않는다.
	if (request.ExpectedDefinitionRevision != activeDefinitionRevision)
	{
		outReason = "Valtan pattern-flow expected definition revision is no longer active";
		m_ValtanPatternFlowStartSequenceBySessionId.insert_or_assign(
			sessionId,
			VALTAN_PATTERN_FLOW_COMMAND_RECEIPT{
				request.iRequestSequence,
				0u,
				request.strFlowId,
				request.strFlowRevision,
				Build_PatternFlowStartRequestIdentity(request),
				{},
				VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_DEFINITION,
				outReason});
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_DEFINITION;
	}

	if ("boss.valtan.center" != request.strBossPlacementId)
	{
		outReason = "Valtan pattern-flow boss placement is unavailable";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_NO_BOSS;
	}

	if ((Is_ValtanPatternFlowRunning() && m_ValtanPatternFlowTest.iOwnerSessionId != sessionId) ||
		(VALTAN_PATTERN_ID_TEST_PHASE::INACTIVE != m_ValtanPatternIdTest.ePhase &&
		 INVALID_SESSION_ID != m_ValtanPatternIdTest.iOwnerSessionId &&
		 m_ValtanPatternIdTest.iOwnerSessionId != sessionId) ||
		(m_ValtanNextPattern.Get_Reservation() &&
		 m_ValtanNextPattern.Get_Reservation()->iOwnerSessionId != sessionId) ||
		VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase || m_ValtanFightPageStart.Is_Active() ||
		0u != m_iValtanTestArmedHealthBar)
	{
		outReason = "Another owner or Timeline controls Valtan playback";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_CONFLICT;
	}

	SERVER_WORLD_ENTITY* boss = Find_TestBoss(request.strBossPlacementId);

	if (nullptr == boss)
	{
		outReason = "Valtan pattern-flow boss was not found";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_NO_BOSS;
	}

	if (0u == boss->iCurrentHp || SERVER_ENTITY_ACTION::DEAD == boss->eAction)
	{
		outReason = "Valtan pattern-flow boss is dead";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_BOSS_DEAD;
	}

	const auto ownerId = m_PlayerIdBySessionId.find(sessionId);
	const auto owner = ownerId == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(ownerId->second);

	if (m_Players.end() == owner)
	{
		outReason = "Valtan pattern-flow player is unavailable";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_PLAYER_NOT_ENGAGED;
	}

	const PLAYER_RUNTIME_PROFILE* playerProfile = m_GameplayCatalog.Find_Player(owner->second.eCharacterClass);

	if (nullptr == playerProfile)
	{
		outReason = "Valtan pattern-flow player profile is unavailable";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_PLAYER_NOT_ENGAGED;
	}

	const GameplayDataRevision pinnedRevision = activeDefinitionRevision;
	const CGameplayCatalog* pinnedCatalog = m_GameplayCatalog.Resolve(pinnedRevision);
	const vector<BOSS_PATTERN_DEFINITION>* patterns =
		nullptr == pinnedCatalog ? nullptr : pinnedCatalog->Find_BossPatterns(boss->strEncounterId);

	if (nullptr == patterns)
	{
		outReason = "Valtan pattern-flow gameplay revision is unavailable";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW;
	}

	set<string> slotIds;
	size_t startSlotIndex = request.Slots.size();

	for (size_t index = 0u; index < request.Slots.size(); ++index)
	{
		const VALTAN_PATTERN_FLOW_SLOT_WIRE& slot = request.Slots[index];

		if (!Is_StablePatternFlowId(slot.strSlotId) || !Is_StablePatternFlowId(slot.strPatternId) ||
			!slotIds.insert(slot.strSlotId).second)
		{
			outReason = "Valtan pattern flow has an invalid or duplicate slot ID";
			return VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW;
		}

		if (slot.strSlotId == request.strStartSlotId)
		{
			startSlotIndex = index;
		}

		if (patterns->end() == Find_FlowPattern(*patterns, slot))
		{
			outReason = "Valtan pattern flow references an unknown pattern";
			return VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW;
		}
	}

	if (startSlotIndex >= request.Slots.size())
	{
		outReason = "Valtan pattern-flow start slot is not in the flow";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW;
	}

	const BOSS_PATTERN_SEQUENCE_DEFINITION* savedCanonicalSequence = nullptr;
	const bool battlePatterns = request.strFlowId == VALTAN_BATTLE_PATTERNS_FLOW_ID;

	// 판단 2. 정본 흐름 ID나 전투 패턴 목록을 쓰는 요청은 고정 카탈로그의 실제 시퀀스와 대조한다. 이름만 맞는 다른 순서를 시험의 기준으로 인정하지 않는다.
	if (CANONICAL_BOSS_TOOL_FLOW_ID == request.strFlowId || battlePatterns)
	{
		savedCanonicalSequence = pinnedCatalog->Find_BossPatternSequence(boss->strEncounterId);

		const bool bMatchesSavedSequence =
			nullptr != savedCanonicalSequence &&
			(BOSS_PATTERN_SEQUENCE_MODE::ORDERED_ONCE_THEN_IDLE == savedCanonicalSequence->eMode ||
			 BOSS_PATTERN_SEQUENCE_MODE::HEALTH_BAR_ROTATIONS == savedCanonicalSequence->eMode) &&
			(!battlePatterns || BOSS_PATTERN_SEQUENCE_MODE::HEALTH_BAR_ROTATIONS == savedCanonicalSequence->eMode) &&
			!request.Slots.empty() && request.strStartSlotId == request.Slots.front().strSlotId &&
			savedCanonicalSequence->iInterStepPursuitMs == request.iInterStepPursuitMs &&
			savedCanonicalSequence->TransitionPursuitMs.size() + 1u == savedCanonicalSequence->PatternIds.size() &&
			savedCanonicalSequence->PatternIds.size() == request.Slots.size() &&
			std::equal(
				savedCanonicalSequence->PatternIds.begin(),
				savedCanonicalSequence->PatternIds.end(),
				request.Slots.begin(),
				Match_SlotPattern);

		if (!bMatchesSavedSequence)
		{
			outReason = "Boss Tool pattern flow does not match the Server-active canonical scriptedSequence";
			return VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW;
		}
	}

	// 패턴 inventory의 정본 검증 위에 실행 설정만 별도로 stage한다. 잘못된 draft는 기존 boss/Flow를 건드리지 않는다.
	optional<BOSS_BATTLE_PREVIEW_DEFINITION> stagedPreview;

	// 판단 3. 실행별 전투 프리뷰는 전송 형식과 게임 정의 양쪽을 검사해 지역 후보를 만든다. 게시 원본의 순서나 HP를 직접 바꾸지 않고 해당 실행에서만 사용한다.
	if (request.BattlePreview)
	{
		CPacketWriter validationWriter;
		BOSS_BATTLE_PREVIEW_DEFINITION candidate;

		if (!battlePatterns || !Write_Message(validationWriter, request) ||
			!pinnedCatalog->Build_ValtanBattlePreview(*request.BattlePreview, candidate, outReason))
		{
			if (outReason.empty())
			{
				outReason = "Valtan Battle Preview payload is invalid";
			}

			return VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW;
		}

		stagedPreview = std::move(candidate);
	}

	const uint32_t resetTick = 0u == m_iServerTick ? 1u : m_iServerTick;
	SERVER_PLAYER stagedOwner = owner->second;

	Prepare_TimelineTestPlayer(stagedOwner, resetTick);
	stagedOwner.eStance = playerProfile->eDefaultStance;
	stagedOwner.CooldownEndTickBySkillId.clear();
	stagedOwner.fKnockbackRemainingSeconds = 0.f;
	stagedOwner.fKnockbackSpeed = 0.f;
	stagedOwner.iKnockdownEndTick = 0u;
	stagedOwner.iHitReactionGraceEndTick = 0u;

	if (!m_ServerTriggerSystem.Place_PlayerAtValtanTestBait(stagedOwner, resetTick))
	{
		outReason = "Valtan pattern-flow bait placement is unavailable";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_PLAYER_NOT_ENGAGED;
	}

	SERVER_WORLD_ENTITY stagedBoss{};
	string resetStatus;

	if (!Build_ValtanBossOnlyTestReset(*boss, resetTick, stagedBoss, resetStatus))
	{
		outReason = std::move(resetStatus);
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW;
	}

	CWorldDestructionRuntime stagedDestruction = m_WorldDestructionRuntime;

	if (!stagedDestruction.Reset(resetStatus, resetTick))
	{
		outReason = std::move(resetStatus);
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW;
	}

	CEncounterPropRuntime stagedProps = m_EncounterPropRuntime;

	if (stagedProps.Is_Initialized() && !stagedProps.Reset(resetStatus, resetTick))
	{
		outReason = std::move(resetStatus);
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW;
	}

	const float baitDeltaX = stagedOwner.fPositionX - stagedBoss.fPositionX;
	const float baitDeltaZ = stagedOwner.fPositionZ - stagedBoss.fPositionZ;

	if (baitDeltaX * baitDeltaX + baitDeltaZ * baitDeltaZ > stagedBoss.fEngageDistance * stagedBoss.fEngageDistance)
	{
		outReason = "Valtan pattern-flow bait is outside boss engage range";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_PLAYER_NOT_ENGAGED;
	}

	VALTAN_PATTERN_FLOW_TEST_STATE stagedFlow{};
	stagedFlow.ePhase = VALTAN_PATTERN_FLOW_TEST_PHASE::PENDING;
	stagedFlow.iOwnerSessionId = sessionId;
	stagedFlow.iOwnerPlayerId = stagedOwner.iPlayerId;
	stagedFlow.iBossEntityId = stagedBoss.iNetEntityId;
	stagedFlow.iRequestSequence = request.iRequestSequence;
	stagedFlow.iRoomFlowEpoch = m_iNextValtanPatternFlowEpoch;
	stagedFlow.iFirstPatternSequence =
		(numeric_limits<uint32_t>::max)() == stagedBoss.iPatternSequence ? 1u : stagedBoss.iPatternSequence + 1u;
	stagedFlow.iStartSlotIndex = startSlotIndex;
	stagedFlow.strBossPlacementId = request.strBossPlacementId;
	stagedFlow.strFlowId = request.strFlowId;
	stagedFlow.strFlowRevision = request.strFlowRevision;
	stagedFlow.strStartSlotId = request.strStartSlotId;
	stagedFlow.Slots = request.Slots;
	stagedFlow.BattlePreview = std::move(stagedPreview);
	stagedFlow.PinnedDefinitionRevision = pinnedRevision;
	stagedFlow.iPinnedDefinitionGenerationEpoch = m_GameplayCatalog.Get_ActiveGenerationEpoch();

	if (battlePatterns)
	{
		//정본의 HP 구간·반복·입장 설정을 그대로 고정한다. ordered flow로 평탄화하지 않는다.
		stagedFlow.Sequence = *savedCanonicalSequence;
	}
	else
	{
		stagedFlow.Sequence.strEncounterId = stagedBoss.strEncounterId;
		stagedFlow.Sequence.strSequenceId = "debug.valtan.pattern-flow." + std::to_string(stagedFlow.iRoomFlowEpoch);
		stagedFlow.Sequence.eMode = BOSS_PATTERN_SEQUENCE_MODE::ORDERED_ONCE_THEN_IDLE;
		stagedFlow.Sequence.iInterStepPursuitMs = request.iInterStepPursuitMs;
		stagedFlow.Sequence.iInterStepPursuitTicks =
			static_cast<uint32_t>((static_cast<uint64_t>(request.iInterStepPursuitMs) * SERVER_TICK_HZ + 999u) / 1000u);

		for (size_t index = startSlotIndex; index < request.Slots.size(); ++index)
		{
			stagedFlow.Sequence.PatternIds.push_back(request.Slots[index].strPatternId);

			if (index + 1u < request.Slots.size())
			{
				const uint32_t pursuitMs = nullptr == savedCanonicalSequence
											   ? request.iInterStepPursuitMs
											   : savedCanonicalSequence->TransitionPursuitMs[index];

				stagedFlow.Sequence.TransitionPursuitMs.push_back(pursuitMs);
				stagedFlow.Sequence.TransitionPursuitTicks.push_back(
					static_cast<uint32_t>((static_cast<uint64_t>(pursuitMs) * SERVER_TICK_HZ + 999u) / 1000u));
			}
		}

		stagedFlow.Sequence.iExpectedStepCount = static_cast<uint32_t>(stagedFlow.Sequence.PatternIds.size());
	}

	if (!Reset_ValtanTestState(*boss, resetTick, resetStatus))
	{
		outReason = std::move(resetStatus);
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW;
	}

	owner->second = std::move(stagedOwner);
	m_CombatObjectRuntime.Cancel_Source(owner->second.iNetEntityId);
	m_ServerTriggerSystem.Remove_Player(owner->second.iPlayerId);
	// Boss Tool의 현재 Flow는 자동 입장 연출만 소비된 상태로 시작한다.
	// 목록의 명시 패턴과 HP·phase 기믹은 기존 Brain이 그대로 선택한다.
	boss->bIntroPatternConsumed = !battlePatterns || request.BattlePreview.has_value();

	if (battlePatterns)
	{
		boss->bEntranceCinematicConsumed = request.BattlePreview.has_value();
	}

	boss->bScriptedPatternPlayback = false;
	boss->bAutomaticPatternSequenceTestOverride = false;
	boss->bAutomaticPatternSequenceTestHold = false;
	m_ValtanPatternFlowTest = std::move(stagedFlow);
	m_iNextValtanPatternFlowEpoch =
		(numeric_limits<uint32_t>::max)() == m_iNextValtanPatternFlowEpoch ? 1u : m_iNextValtanPatternFlowEpoch + 1u;
	outRoomFlowEpoch = m_ValtanPatternFlowTest.iRoomFlowEpoch;
	outPinnedRevision = pinnedRevision;
	m_ValtanPatternFlowStartSequenceBySessionId.insert_or_assign(
		sessionId,
		VALTAN_PATTERN_FLOW_COMMAND_RECEIPT{
			request.iRequestSequence,
			outRoomFlowEpoch,
			request.strFlowId,
			request.strFlowRevision,
			Build_PatternFlowStartRequestIdentity(request),
			pinnedRevision,
			VALTAN_PATTERN_FLOW_RESULT::QUEUED,
			{}});

	// 판단 4. 전투의 첫 패턴은 Brain이 결정한다. 가상 PENDING cursor를 먼저 보내지 않는다.
	if (!battlePatterns)
	{
		Queue_ValtanPatternFlowLifecycle(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING, boss);
	}

	m_strStatus = "Valtan pattern flow queued: " + request.strFlowId;

	return VALTAN_PATTERN_FLOW_RESULT::QUEUED;
}

// 호출 · CGameRoom::Handle_ValtanPatternFlowStopAfterCurrent
LostArk::Shared::VALTAN_PATTERN_FLOW_RESULT CGameRoom::Evaluate_ValtanPatternFlowStopAfterCurrent(
	const SESSION_ID sessionId,
	const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& request,
	uint32_t& outRoomFlowEpoch,
	LostArk::Shared::GameplayDataRevision& outPinnedRevision,
	string& outReason)
{
	outRoomFlowEpoch = 0u;
	outPinnedRevision = {};
	outReason.clear();

	if (WORLD_ID::VALTAN_ARENA != m_eWorldId || !m_PlayerIdBySessionId.contains(sessionId))
	{
		outReason = "Valtan pattern flow requires the Valtan Arena";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_WRONG_WORLD;
	}

	auto receipt = m_ValtanPatternFlowControlSequenceBySessionId.find(sessionId);

	if (0u == request.iControlSequence || (m_ValtanPatternFlowControlSequenceBySessionId.end() != receipt &&
										   !Is_NewerSequence(request.iControlSequence, receipt->second.iSequence)))
	{
		// 판단 1. 제어 번호가 최신이 아니어도 마지막에 승인한 동일 흐름의 같은 요청이면 당시 방 실행 번호와 고정 revision을 돌려준다. 중단 예약을 다시 걸지 않는다.
		if (m_ValtanPatternFlowControlSequenceBySessionId.end() != receipt &&
			request.iControlSequence == receipt->second.iSequence && request.strFlowId == receipt->second.strFlowId &&
			request.iRoomFlowEpoch == receipt->second.iRoomFlowEpoch && receipt->second.iRoomFlowEpoch != 0u &&
			receipt->second.PinnedDefinitionRevision.Is_Valid())
		{
			outRoomFlowEpoch = receipt->second.iRoomFlowEpoch;
			outPinnedRevision = receipt->second.PinnedDefinitionRevision;
			return VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED;
		}

		outReason = "Valtan pattern-flow control sequence is invalid or stale";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW;
	}

	m_ValtanPatternFlowControlSequenceBySessionId.insert_or_assign(
		sessionId,
		VALTAN_PATTERN_FLOW_COMMAND_RECEIPT{request.iControlSequence, 0u, request.strFlowId, {}, {}, {}});

	if (!Is_StablePatternFlowId(request.strFlowId) || 0u == request.iRoomFlowEpoch || !Is_ValtanPatternFlowRunning() ||
		sessionId != m_ValtanPatternFlowTest.iOwnerSessionId ||
		request.strFlowId != m_ValtanPatternFlowTest.strFlowId ||
		request.iRoomFlowEpoch != m_ValtanPatternFlowTest.iRoomFlowEpoch)
	{
		outReason = "Valtan pattern-flow control targets a stale flow";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW;
	}

	SERVER_WORLD_ENTITY* boss = Find_TestBoss(m_ValtanPatternFlowTest.strBossPlacementId);

	if (nullptr == boss || boss->iNetEntityId != m_ValtanPatternFlowTest.iBossEntityId)
	{
		outReason = "Valtan pattern-flow boss is unavailable";
		return VALTAN_PATTERN_FLOW_RESULT::REJECTED_NO_BOSS;
	}

	outRoomFlowEpoch = m_ValtanPatternFlowTest.iRoomFlowEpoch;
	outPinnedRevision = m_ValtanPatternFlowTest.PinnedDefinitionRevision;

	const string flowRevision = m_ValtanPatternFlowTest.strFlowRevision;

	if (boss->bAutomaticPatternSequenceStepRunning || !boss->strPatternId.empty() ||
		boss->PendingPatternFollowup.Is_Pending() || boss->iPatternFollowupDepth > 0u)
	{
		m_ValtanPatternFlowTest.bStopAfterCurrent = true;
	}
	else
	{
		Finish_ValtanPatternFlow(
			*boss,
			VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD,
			"Valtan pattern flow stopped before the next slot");
	}

	m_ValtanPatternFlowControlSequenceBySessionId.insert_or_assign(
		sessionId,
		VALTAN_PATTERN_FLOW_COMMAND_RECEIPT{
			request.iControlSequence,
			outRoomFlowEpoch,
			request.strFlowId,
			flowRevision,
			{},
			outPinnedRevision});

	return VALTAN_PATTERN_FLOW_RESULT::QUEUED;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_VALTAN_PATTERN_FLOW_START를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_ValtanPatternFlowStart(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);

	if (nullptr == session)
	{
		return;
	}

	uint32_t roomFlowEpoch = 0u;
	GameplayDataRevision pinnedRevision{};
	string reason;
	const VALTAN_PATTERN_FLOW_RESULT result =
		Evaluate_ValtanPatternFlowStart(sessionId, request, roomFlowEpoch, pinnedRevision, reason);

	if (!Send_ValtanPatternFlowResult(
			session,
			request.iRequestSequence,
			VALTAN_PATTERN_FLOW_COMMAND::START,
			result,
			request.strFlowId,
			request.strFlowRevision,
			roomFlowEpoch,
			pinnedRevision,
			reason))
	{
		session->Request_Close();
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_ValtanPatternFlowStopAfterCurrent(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);

	if (nullptr == session)
	{
		return;
	}

	uint32_t roomFlowEpoch = 0u;
	GameplayDataRevision pinnedRevision{};
	string reason;
	const VALTAN_PATTERN_FLOW_RESULT result =
		Evaluate_ValtanPatternFlowStopAfterCurrent(sessionId, request, roomFlowEpoch, pinnedRevision, reason);
	string flowRevision;

	// 판단 1. 승인 또는 중복 처리된 중단 요청은 보관한 응답의 흐름 revision을 찾아 결과에 싣는다. 사용자가 방금 보낸 문자열로 승인된 이력을 대체하지 않는다.
	if (VALTAN_PATTERN_FLOW_RESULT::QUEUED == result || VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED == result)
	{
		const auto receipt = m_ValtanPatternFlowControlSequenceBySessionId.find(sessionId);

		if (m_ValtanPatternFlowControlSequenceBySessionId.end() != receipt)
		{
			flowRevision = receipt->second.strFlowRevision;
		}
	}

	if (!Send_ValtanPatternFlowResult(
			session,
			request.iControlSequence,
			VALTAN_PATTERN_FLOW_COMMAND::STOP_AFTER_CURRENT,
			result,
			request.strFlowId,
			flowRevision,
			roomFlowEpoch,
			pinnedRevision,
			reason))
	{
		session->Request_Close();
	}
}

// 주요 호출 · CGameRoom::Evaluate_ValtanPatternFlowStart, CGameRoom::Reset_ValtanTestState
bool CGameRoom::Build_ValtanBossOnlyTestReset(
	const SERVER_WORLD_ENTITY& boss, const uint32_t resetTick, SERVER_WORLD_ENTITY& outBoss, string& status)
{
	if ((WORLD_ID::VALTAN_ARENA != m_eWorldId && WORLD_ID::CHARACTER_SELECT_ARENA != m_eWorldId) || 0u == resetTick ||
		WORLD_BOOTSTRAP_KIND::BOSS != boss.eKind || "BOSS_VALTAN" != boss.strArchetypeId ||
		"ENCOUNTER_VALTAN" != boss.strEncounterId)
	{
		status = "Valtan boss-only test reset is unavailable";
		return false;
	}

	const WORLD_BOOTSTRAP_PLACEMENT* placement = Find_Placement(boss.strPlacementId);

	// 판단 1. 스폰할 시험 배치가 실제로 존재하고 비활성 보스 정의인지 먼저 검사한다. 잘못된 배치로는 기존 전투를 초기화할 후보를 만들지 않는다.
	if (nullptr == placement || placement->isEnabled || WORLD_BOOTSTRAP_KIND::BOSS != placement->eKind ||
		placement->strArchetypeId != boss.strArchetypeId || placement->strEncounterId != boss.strEncounterId)
	{
		status = "Valtan test boss placement is unavailable";
		return false;
	}

	SERVER_WORLD_ENTITY stagedBoss{};

	if (!Build_WorldEntity(*placement, boss.iNetEntityId, stagedBoss))
	{
		status = m_strStatus;
		return false;
	}

	/* 두 번호는 Client가 상태 변경을 구분하는 기준이다.
	   초기화해도 번호를 되감지 않아야 이전 시연 뒤에 새로
	   예약한 패턴과 초기화된 전투 표본을 식별할 수 있다. */
	stagedBoss.iPatternSequence = boss.iPatternSequence;

	if (stagedBoss.BossCombat.iStateRevision <= boss.BossCombat.iStateRevision)
	{
		stagedBoss.BossCombat.iStateRevision = (numeric_limits<uint32_t>::max)() == boss.BossCombat.iStateRevision
												   ? 1u
												   : boss.BossCombat.iStateRevision + 1u;
	}

	stagedBoss.bIntroPatternConsumed = true;
	outBoss = std::move(stagedBoss);
	status = "Valtan boss-only test reset staged";

	return true;
}

// 호출 · CGameRoom::Evaluate_ValtanTest
bool CGameRoom::Reset_ValtanBossOnlyTestState(SERVER_WORLD_ENTITY& boss, const uint32_t resetTick, string& status)
{
	SERVER_WORLD_ENTITY stagedBoss{};

	if (!Build_ValtanBossOnlyTestReset(boss, resetTick, stagedBoss, status))
	{
		return false;
	}

	Queue_ValtanPatternFlowLifecycle(
		LostArk::Shared::VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED,
		&boss,
		"Flow replaced by an authoritative test restart");
	Clear_ValtanGhostRelocationState(boss);
	boss = std::move(stagedBoss);
	/* 보스만 재시작하면 아레나와 배치물은 유지한다. 교체된 패턴의
	   Debug 기둥 예약은 새 실행에서 발동하지 않게 취소한다. */
	m_iPillarTestBreakTick = 0u;
	m_bPillarTestCycleArmed = false;
	(void)Release_PlayerAttachments(boss.iNetEntityId, 0.f, 0u, false, 0u, resetTick);
	/* Complete Play는 발탄 아레나의 벽·바닥·배치물·충돌·내비게이션
	   상태를 유지한다. 이 보스가 생성한
	   객체만 취소하고 플레이어가 생성한 전투 객체는 남긴다. */
	m_CombatObjectRuntime.Cancel_Source(boss.iNetEntityId);
	m_TickBossCombatEvents.clear();
	m_iValtanTestArmedHealthBar = 0u;
	Cancel_ValtanPatternIdTest("authoritative test reset");
	// 초기화 뒤에 같은 세대 0의 LIVE 요청을 중복 실행하지 않도록, 세션별 요청 처리 기록은 유지한다.
	m_ValtanPatternFlowTest = {};
	m_ValtanTimelineTest = {};
	m_ValtanFightPageStart = {};
	status = "Valtan boss-only test reset completed";

	return true;
}

// 주요 호출 · CGameRoom::Abort_ValtanPatternFlowForOwner, CGameRoom::Evaluate_ValtanPatternFlowStart
bool CGameRoom::Reset_ValtanTestState(SERVER_WORLD_ENTITY& boss, const uint32_t resetTick, string& status)
{
	if (LostArk::Shared::WORLD_ID::VALTAN_ARENA != m_eWorldId || 0u == resetTick ||
		!m_WorldDestructionRuntime.Is_Initialized())
	{
		status = "Valtan test reset is unavailable";
		return false;
	}

	SERVER_WORLD_ENTITY stagedBoss{};

	// 판단 1. 먼저 보스 초기화 상태를 지역 사본으로 만들 수 있어야 경기장 전체 초기화를 진행한다. 실패한 보스 갱신을 활성 상태에 일부만 반영하지 않는다.
	if (!Build_ValtanBossOnlyTestReset(boss, resetTick, stagedBoss, status))
	{
		return false;
	}

	CWorldDestructionRuntime stagedDestruction = m_WorldDestructionRuntime;

	if (!stagedDestruction.Reset(status, resetTick))
	{
		return false;
	}

	CEncounterPropRuntime stagedProps = m_EncounterPropRuntime;

	if (m_EncounterPropRuntime.Is_Initialized() && !stagedProps.Reset(status, resetTick))
	{
		return false;
	}

	Queue_ValtanPatternFlowLifecycle(
		LostArk::Shared::VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED,
		&boss,
		"Flow replaced by an authoritative test restart");
	Clear_ValtanGhostRelocationState(boss);
	boss = std::move(stagedBoss);
	m_WorldDestructionRuntime = std::move(stagedDestruction);
	Reset_WorldPickups(resetTick);
	m_EncounterPropRuntime = std::move(stagedProps);
	m_iPillarTestBreakTick = 0u;
	m_bPillarTestCycleArmed = false;
	m_ServerCollisionSystem.Reset_RuntimeStates();
	m_ServerNavigation.Reset_RuntimeBlockers();
	m_iNextWorldDestructionEventSequence = 1u;
	m_iNextBossCombatEventSequence = 1u;
	m_TickBossCombatEvents.clear();
	/* 디버그 초기화는 전투 소유권도 해제한다. 보스가 새 자세로 이동하기
	전에 모든 부착을 풀어 옛 로컬 오프셋을 새 자세에 적용하지 않게 한다. */
	(void)Release_PlayerAttachments(boss.iNetEntityId, 0.f, 0u, false, 0u, resetTick);
	/* 사전 검사가 모두 끝난 뒤 이 전투 세대에 속한
	전투 객체를 초기화한다. 재생을 계속 관찰 중인
	플레이어에게는 소멸 알림을 신뢰성 큐로 전달한다. */
	m_CombatObjectRuntime.Reset();
	m_iValtanTestArmedHealthBar = 0u;
	Cancel_ValtanPatternIdTest("authoritative test reset");
	// 초기화 뒤에 같은 세대 0의 LIVE 요청을 중복 실행하지 않도록, 세션별 요청 처리 기록은 유지한다.
	m_ValtanPatternFlowTest = {};
	m_ValtanTimelineTest = {};
	m_ValtanFightPageStart = {};

	/* 초기화가 바닥 구역을 모두 복원했으므로 아직 낙하 중이던 몸체도 현재
	XZ에서 다시 바닥의 지지를 받는다. */
	for (auto& [playerId, player] : m_Players)
	{
		(void)playerId;

		if (LostArk::Shared::PLAYER_ACTION_STATE::FALLING != player.eAction)
		{
			continue;
		}

		player.eAction = LostArk::Shared::PLAYER_ACTION_STATE::NONE;
		player.iActionStartTick = 0u;
		player.fFallVelocityY = 0.f;
		player.iFallDeathTick = 0u;
		player.PendingCommand.Clear();
		SERVER_NAV_POINT ground{};

		if (m_ServerNavigation.Is_Loaded() &&
			m_ServerNavigation.Project_Point(player.fPositionX, player.fPositionZ, ground))
		{
			player.fPositionX = ground.x;
			player.fPositionY = ground.y;
			player.fPositionZ = ground.z;
		}
	}

	Invalidate_DynamicNavigationPaths();

	for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
	{
		(void)playerId;

		const shared_ptr<CClientSession> session = Find_Session(sessionId);

		if (nullptr != session && !Send_WorldDestructionFullSync(session))
		{
			session->Request_Close();
		}
	}

	Broadcast_EncounterPropSync();
	status = "Valtan test reset and full-sync completed";

	return true;
}

// 해당 boss의 Flow가 소유한 불변 선택 뷰만 빌린다. 다른 entity나 일반 전투에는 전파하지 않는다.
// 호출 · CGameRoom::Activate_ValtanGhostPhaseLoop(GameRoom_ValtanGhost.cpp), CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
const LostArk::Server::BOSS_BATTLE_PREVIEW_DEFINITION* CGameRoom::Resolve_ValtanBattlePreview(
	const SERVER_WORLD_ENTITY& boss) const noexcept
{
	const auto& flow = m_ValtanPatternFlowTest;

	return Is_ValtanPatternFlowRunning() && boss.iNetEntityId == flow.iBossEntityId && flow.BattlePreview
			   ? &*flow.BattlePreview
			   : nullptr;
}

// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
void CGameRoom::Refresh_ValtanPatternFlowState(SERVER_WORLD_ENTITY& boss)
{
	if (!Is_ValtanPatternFlowRunning() || boss.iNetEntityId != m_ValtanPatternFlowTest.iBossEntityId)
	{
		return;
	}

	VALTAN_PATTERN_FLOW_TEST_STATE& flow = m_ValtanPatternFlowTest;

	if (0u == boss.iCurrentHp || SERVER_ENTITY_ACTION::DEAD == boss.eAction)
	{
		Finish_ValtanPatternFlow(
			boss,
			VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED,
			"Valtan pattern-flow boss became unavailable");
		return;
	}

	if (boss.PendingPatternFollowup.Is_Pending() || (boss.iPatternFollowupDepth > 0u && !boss.strPatternId.empty()))
	{
		/* 원래 패턴이 저장 흐름의 커서를 이미 전진시켰다. 표적 없는 후속
		결과 패턴도 같은 슬롯 소속이므로 마지막 자식이 확정될 때까지 중지·최종
		완료 처리를 기다린다. */
		return;
	}

	// 판단 1. 후속 패턴이 진행됐으면 루트 종료 기록과 후속 깊이를 함께 본다. 중간 패턴 완료를 전체 흐름의 다음 항목 시작 조건으로 오인하지 않는다.
	if (boss.iPatternFollowupDepth > 0u)
	{
		if (SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED != boss.PatternTerminalReceipt.eResult ||
			boss.PatternTerminalReceipt.iRootPatternSequence != boss.iPatternFollowupRootSequence ||
			boss.PinnedDefinitionRevision != flow.PinnedDefinitionRevision)
		{
			Finish_ValtanPatternFlow(
				boss,
				VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED,
				"Valtan pattern flow outcome follow-up did not complete");
			return;
		}

		boss.iPatternFollowupDepth = 0u;
		boss.iPatternFollowupRootSequence = 0u;
	}

	const size_t sequenceIndex = static_cast<size_t>(boss.iRotationStepIndex);

	if (flow.bStopAfterCurrent && !boss.bAutomaticPatternSequenceStepRunning && boss.strPatternId.empty())
	{
		Finish_ValtanPatternFlow(
			boss,
			VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD,
			"Valtan pattern flow stopped after the current slot");
		return;
	}

	if (flow.strFlowId == VALTAN_BATTLE_PATTERNS_FLOW_ID)
	{
		if (boss.bMechanicLedgerRequiresReset)
		{
			Finish_ValtanPatternFlow(
				boss,
				VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED,
				"Valtan Battle Patterns requires a reset after a gameplay failure");
			return;
		}

		// 판단 2. HP 전환·추적 대기에는 다음 슬롯을 추측하지 않는다. 마지막 root cursor를 유지한다.
		if (boss.strPatternId.empty())
		{
			return;
		}

		auto slot = flow.Slots.begin();

		for (; slot != flow.Slots.end(); ++slot)
		{
			const auto& value = *slot;

			if (value.strPatternId == boss.strPatternId)
			{
				break;
			}
		}

		if (slot == flow.Slots.end())
		{
			Finish_ValtanPatternFlow(
				boss,
				VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED,
				"Valtan Battle Patterns observed a pattern outside its saved inventory");
			return;
		}

		const auto slotIndex = static_cast<size_t>(slot - flow.Slots.begin());
		const bool paused = boss.bAutomaticPatternSequencePausedForRevive;

		if (VALTAN_PATTERN_FLOW_TEST_PHASE::ACTIVE != flow.ePhase || flow.iReportedSequenceIndex != slotIndex ||
			flow.iReportedPatternSequence != boss.iPatternSequence || flow.bReportedPausedForRevive != paused)
		{
			flow.ePhase = VALTAN_PATTERN_FLOW_TEST_PHASE::ACTIVE;
			flow.bReportedPausedForRevive = paused;
			Queue_ValtanPatternFlowLifecycle(
				paused ? VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PAUSED_FOR_REVIVE
					   : VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE,
				&boss);
		}

		return;
	}

	if (sequenceIndex >= flow.Sequence.PatternIds.size() && !boss.bAutomaticPatternSequenceStepRunning &&
		boss.strPatternId.empty())
	{
		Finish_ValtanPatternFlow(
			boss,
			VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::COMPLETED_HOLD,
			"Valtan pattern flow completed");
		return;
	}

	if (sequenceIndex >= flow.Sequence.PatternIds.size() || boss.strRotationId != flow.Sequence.strSequenceId)
	{
		Finish_ValtanPatternFlow(
			boss,
			VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED,
			"Valtan pattern flow lost its ordered runtime identity");
		return;
	}

	// 판단 3. 자동 단계가 동작 중이면 실제 보스 패턴 ID와 기대 순번의 정의를 비교한다. 다른 패턴이 끼면 현재 항목이 정상 완료됐다고 기록하지 않는다.
	if (boss.bAutomaticPatternSequenceStepRunning)
	{
		if (boss.strPatternId != flow.Sequence.PatternIds[sequenceIndex])
		{
			Finish_ValtanPatternFlow(
				boss,
				VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED,
				"Valtan pattern flow observed an unexpected pattern");
			return;
		}

		const bool paused = boss.bAutomaticPatternSequencePausedForRevive;

		if (VALTAN_PATTERN_FLOW_TEST_PHASE::ACTIVE != flow.ePhase || flow.iReportedSequenceIndex != sequenceIndex ||
			flow.iReportedPatternSequence != boss.iPatternSequence || flow.bReportedPausedForRevive != paused)
		{
			flow.ePhase = VALTAN_PATTERN_FLOW_TEST_PHASE::ACTIVE;
			flow.iReportedSequenceIndex = sequenceIndex;
			flow.iReportedPatternSequence = boss.iPatternSequence;
			flow.bReportedPausedForRevive = paused;
			Queue_ValtanPatternFlowLifecycle(
				paused ? VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PAUSED_FOR_REVIVE
					   : VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE,
				&boss);
		}

		return;
	}

	if (VALTAN_PATTERN_FLOW_TEST_PHASE::PENDING != flow.ePhase || flow.iReportedSequenceIndex != sequenceIndex)
	{
		flow.ePhase = VALTAN_PATTERN_FLOW_TEST_PHASE::PENDING;
		flow.iReportedSequenceIndex = sequenceIndex;
		flow.bReportedPausedForRevive = false;
		Queue_ValtanPatternFlowLifecycle(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING, &boss);
	}
}

// 호출 · CGameRoom::Evaluate_ValtanPatternFlowStopAfterCurrent, CGameRoom::Refresh_ValtanPatternFlowState
void CGameRoom::Finish_ValtanPatternFlow(
	SERVER_WORLD_ENTITY& boss, const LostArk::Shared::VALTAN_PATTERN_FLOW_LIFECYCLE_STATE terminalState, string reason)
{
	if (!Is_ValtanPatternFlowRunning() || boss.iNetEntityId != m_ValtanPatternFlowTest.iBossEntityId)
	{
		return;
	}

	if (LostArk::Shared::VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED != terminalState &&
		LostArk::Shared::VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::REJECTED != terminalState)
	{
		reason.clear();
	}

	Queue_ValtanPatternFlowLifecycle(terminalState, &boss, std::move(reason));
	boss.bAutomaticPatternSequenceTestOverride = true;
	boss.bAutomaticPatternSequenceTestHold = true;
	boss.bAutomaticPatternSequencePausedForRevive = false;
	boss.iAutomaticPatternSequencePauseLastTick = 0u;
	boss.iAutomaticPatternSequencePursuitTicksRemaining = 0u;
	boss.MovePath.clear();
	boss.PinnedDefinitionRevision = m_GameplayCatalog.Get_ActiveRevision();
	m_ValtanPatternFlowTest = {};
}

// 호출 · CGameRoom::Leave(GameRoom_Admission.cpp)
void CGameRoom::Abort_ValtanPatternFlowForOwner(const SESSION_ID sessionId, string reason)
{
	// 판단 1. 시험 흐름을 시작한 세션이 빠졌을 때만 중단한다. 같은 방의 다른 참가자가 나가도 소유자의 진행 중인 시험은 유지한다.
	if (!Is_ValtanPatternFlowRunning() || sessionId != m_ValtanPatternFlowTest.iOwnerSessionId)
	{
		return;
	}

	SERVER_WORLD_ENTITY* boss = Find_TestBoss(m_ValtanPatternFlowTest.strBossPlacementId);

	Queue_ValtanPatternFlowLifecycle(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED, boss, std::move(reason));

	if (nullptr != boss)
	{
		string resetStatus;
		const uint32_t resetTick = 0u == m_iServerTick ? 1u : m_iServerTick;

		if (!Reset_ValtanTestState(*boss, resetTick, resetStatus))
		{
			m_strStatus = std::move(resetStatus);
		}
	}

	m_ValtanPatternFlowTest = {};
}

// 주요 호출 · CGameRoom::Abort_ValtanPatternFlowForOwner, CGameRoom::Evaluate_ValtanPatternFlowStart
void CGameRoom::Queue_ValtanPatternFlowLifecycle(
	const LostArk::Shared::VALTAN_PATTERN_FLOW_LIFECYCLE_STATE state, const SERVER_WORLD_ENTITY* boss, string reason)
{
	VALTAN_PATTERN_FLOW_TEST_STATE& flow = m_ValtanPatternFlowTest;

	if (!Is_ValtanPatternFlowRunning() || INVALID_SESSION_ID == flow.iOwnerSessionId || flow.Slots.empty() ||
		flow.Sequence.PatternIds.empty())
	{
		return;
	}

	const bool battlePatterns = flow.strFlowId == VALTAN_BATTLE_PATTERNS_FLOW_ID;
	const bool hasReportedOccurrence =
		0u != flow.iReportedPatternSequence && flow.iReportedSequenceIndex < flow.Sequence.PatternIds.size();
	const bool isTerminal = VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::COMPLETED_HOLD == state ||
							VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD == state ||
							VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED == state ||
							VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::REJECTED == state;
	const bool hasCurrentBoss = nullptr != boss && boss->iNetEntityId == flow.iBossEntityId;
	size_t sequenceIndex = hasReportedOccurrence ? flow.iReportedSequenceIndex : 0u;

	if (battlePatterns)
	{
		// 판단 1. 전투의 rotation step은 inventory 순서가 아니다. 실제 occurrence ID를 저장 슬롯에 대응한다.
		//첫 occurrence 전 종료는 첫 슬롯/예약 sequence로 응답해 Client의 요청 점유를 해제한다.
		if (!isTerminal && hasCurrentBoss && !boss->strPatternId.empty())
		{
			auto slot = flow.Slots.begin();

			for (; slot != flow.Slots.end(); ++slot)
			{
				const auto& value = *slot;

				if (value.strPatternId == boss->strPatternId)
				{
					break;
				}
			}

			if (slot == flow.Slots.end())
			{
				return;
			}

			sequenceIndex = static_cast<size_t>(slot - flow.Slots.begin());
		}
	}
	else if (hasCurrentBoss && !(isTerminal && hasReportedOccurrence))
	{
		sequenceIndex = static_cast<size_t>(boss->iRotationStepIndex);
	}

	if (sequenceIndex >= flow.Sequence.PatternIds.size())
	{
		sequenceIndex = flow.Sequence.PatternIds.size() - 1u;
	}

	const size_t slotIndex = battlePatterns ? sequenceIndex : flow.iStartSlotIndex + sequenceIndex;

	if (slotIndex >= flow.Slots.size())
	{
		return;
	}

	S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE message{};
	message.iRequestSequence = flow.iRequestSequence;
	message.iRoomFlowEpoch = flow.iRoomFlowEpoch;

	const uint32_t observedSequence = hasCurrentBoss ? boss->iPatternSequence : flow.iReportedPatternSequence;
	message.iPatternSequence =
		isTerminal && hasReportedOccurrence
			? flow.iReportedPatternSequence
			: (!hasReportedOccurrence ? Add_ServerTicksSkippingReservedZero(
											flow.iFirstPatternSequence,
											static_cast<uint32_t>(sequenceIndex))
									  : (VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING == state
											 ? Add_ServerTicksSkippingReservedZero(observedSequence, 1u)
											 : observedSequence));

	if (battlePatterns)
	{
		message.iPatternSequence =
			isTerminal && hasReportedOccurrence
				? flow.iReportedPatternSequence
				: (!isTerminal && hasCurrentBoss && !boss->strPatternId.empty() ? boss->iPatternSequence
																				: flow.iFirstPatternSequence);
	}

	message.strBossPlacementId = flow.strBossPlacementId;
	message.strFlowId = flow.strFlowId;
	message.strFlowRevision = flow.strFlowRevision;
	message.strStartSlotId = flow.strStartSlotId;
	message.strCurrentSlotId = flow.Slots[slotIndex].strSlotId;
	message.strCurrentPatternId = flow.Slots[slotIndex].strPatternId;
	message.iCurrentSlotOrdinal = static_cast<uint16_t>(slotIndex + 1u);
	message.iSlotCount = static_cast<uint16_t>(flow.Slots.size());
	message.eState = state;
	message.PinnedDefinitionRevision = flow.PinnedDefinitionRevision;
	message.strReason = std::move(reason);
	/* PENDING도 이미 외부에 알린 실행이다. 시작 전 Stop이
	   오거나 서버의 보스가 사라질 때 같은 슬롯·실행 번호 쌍으로 종료를 알린다. */
	flow.iReportedSequenceIndex = sequenceIndex;
	flow.iReportedPatternSequence = message.iPatternSequence;

	const auto receipt = m_ValtanPatternFlowStartSequenceBySessionId.find(flow.iOwnerSessionId);

	if (m_ValtanPatternFlowStartSequenceBySessionId.end() != receipt &&
		receipt->second.iSequence == flow.iRequestSequence && receipt->second.iRoomFlowEpoch == flow.iRoomFlowEpoch &&
		receipt->second.strFlowId == flow.strFlowId && receipt->second.strFlowRevision == flow.strFlowRevision &&
		receipt->second.PinnedDefinitionRevision == flow.PinnedDefinitionRevision)
	{
		receipt->second.LastLifecycle = message;
	}

	m_PendingValtanPatternFlowLifecycle.push_back({flow.iOwnerSessionId, std::move(message)});
}

// 주요 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp), CGameRoom::Leave(GameRoom_Admission.cpp)
bool CGameRoom::Flush_ValtanPatternFlowLifecycle()
{
	auto pending = std::move(m_PendingValtanPatternFlowLifecycle);

	m_PendingValtanPatternFlowLifecycle.clear();

	for (const TARGETED_VALTAN_PATTERN_FLOW_LIFECYCLE& targeted : pending)
	{
		const shared_ptr<CClientSession> session = Find_Session(targeted.iSessionId);

		// 판단 1. 대기 중이던 흐름 알림의 수신 세션이 이미 사라졌으면 건너뛰고 나머지 수신자를 계속 처리한다.
		if (nullptr == session)
		{
			continue;
		}

		CPacketWriter writer;

		if (!Write_Message(writer, targeted.Message))
		{
			return false;
		}

		if (!session->Send_Frame(PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}

	return true;
}

bool CGameRoom::Append_ArenaTransition(
	const CWorldDestructionRuntime& runtime,
	const uint32_t requestTick,
	auto& staged,
	map<string, size_t>& stagedIndexByGroupId,
	const WORLD_DESTRUCTION_TRANSACTION& transaction)
{
	return Append_UniqueDestructionTransitions(
		transaction,
		runtime.Get_EncounterEpoch(),
		requestTick,
		staged,
		stagedIndexByGroupId);
}

uint32_t CGameRoom::Get_NextTransitionSequence(uint32_t& triggerSequence)
{
	triggerSequence = (numeric_limits<uint32_t>::max)() == triggerSequence ? 1u : triggerSequence + 1u;
	return triggerSequence;
}

bool CGameRoom::Append_ArenaStage(
	const CWorldDestructionRuntime& runtime,
	const SERVER_WORLD_ENTITY& boss,
	const uint32_t requestTick,
	string& status,
	auto& staged,
	map<string, size_t>& stagedIndexByGroupId,
	uint32_t& triggerSequence,
	const WORLD_DESTRUCTION_ACTION_TUPLE& action,
	const char* label)
{
	WORLD_DESTRUCTION_TRANSACTION transaction{};
	const WORLD_DESTRUCTION_PREPARE_RESULT result = runtime.Prepare_StageTrigger(
		action,
		boss.iNetEntityId,
		Get_NextTransitionSequence(triggerSequence),
		requestTick,
		transaction,
		status);

	if (WORLD_DESTRUCTION_PREPARE_RESULT::READY == result &&
		Append_ArenaTransition(runtime, requestTick, staged, stagedIndexByGroupId, transaction))
	{
		return true;
	}

	status = string("Valtan timeline ") + label + " precondition failed: " + status;

	return false;
}

// 주요 호출 · CGameRoom::Stage_ValtanTimelineRowStart, CGameRoom::Start_ValtanFightPage
bool CGameRoom::Prepare_ValtanTimelineArenaState(
	const CWorldDestructionRuntime& runtime,
	const SERVER_WORLD_ENTITY& boss,
	const VALTAN_TIMELINE_ARENA_STATE arenaState,
	const uint32_t requestTick,
	WORLD_DESTRUCTION_TRANSACTION& outTransaction,
	vector<string>& outExpectedGoneGroupIds,
	string& status) const
{
	outTransaction = {};
	outExpectedGoneGroupIds.clear();

	if (!runtime.Is_Initialized() || 0u == requestTick)
	{
		status = "Valtan timeline destruction runtime is unavailable";
		return false;
	}

	// 판단 1. 새 경기장 상태를 요청한 경우에는 파괴 진행을 보강할 필요가 없다. 중간 시점의 벽 파괴 상태는 해당 타임라인 행에서만 준비한다.
	if (VALTAN_TIMELINE_ARENA_STATE::FRESH == arenaState)
	{
		status = "Valtan timeline fresh arena staged";
		return true;
	}

	bool includeOuter = false;
	bool includeFloor84 = false;
	bool includeFloor30 = false;

	switch (arenaState)
	{
	case VALTAN_TIMELINE_ARENA_STATE::ORDINARY_WALLS_GONE:
		break;
	case VALTAN_TIMELINE_ARENA_STATE::ALL_WALLS_GONE:
		includeOuter = true;
		break;
	case VALTAN_TIMELINE_ARENA_STATE::FLOOR84_GONE:
		includeOuter = true;
		includeFloor84 = true;
		break;
	case VALTAN_TIMELINE_ARENA_STATE::FLOOR30_GONE:
		includeOuter = true;
		includeFloor30 = true;
		break;
	case VALTAN_TIMELINE_ARENA_STATE::FLOOR84_AND_30_GONE:
		includeOuter = true;
		includeFloor84 = true;
		includeFloor30 = true;
		break;
	default:
		status = "Valtan timeline arena state is invalid";
		return false;
	}

	// CGameRoom::Prepare_ValtanTimelineArenaState에서 월드 파괴 바인딩의 적용 결과와 상태 전이를 함께 준비한다. 한 변경을 검토하는 동안 두 기록의 대응을 유지한다.
	struct STAGED_TRANSITION final
	{
		const string& Get_GroupId() const
		{
			return Transition.strGroupId;
		}
		WORLD_DESTRUCTION_BINDING_APPLICATION Application;
		WORLD_DESTRUCTION_STATE_TRANSITION Transition;
	};

	vector<STAGED_TRANSITION> staged;
	map<string, size_t> stagedIndexByGroupId;

	uint32_t triggerSequence = boss.iPatternSequence;

	const WORLD_DESTRUCTION_DESCRIPTOR_GRAPH& graph = m_WorldDestructionBootstrap.Get_DescriptorGraph();

	for (const WORLD_DESTRUCTION_BINDING_DESCRIPTOR& binding : graph.Bindings)
	{
		if (WORLD_DESTRUCTION_TRIGGER_KIND::COLLIDER_CONTACT != binding.eTriggerKind)
		{
			continue;
		}

		WORLD_DESTRUCTION_TRANSACTION transaction{};
		const WORLD_DESTRUCTION_PREPARE_RESULT result = runtime.Prepare_ContactTrigger(
			binding.strImpactReceiverId,
			boss.iNetEntityId,
			Get_NextTransitionSequence(triggerSequence),
			requestTick,
			transaction,
			status);

		if (WORLD_DESTRUCTION_PREPARE_RESULT::READY != result ||
			!Append_ArenaTransition(runtime, requestTick, staged, stagedIndexByGroupId, transaction))
		{
			status = "Valtan timeline ordinary-wall precondition failed: " + status;
			return false;
		}
	}

	if (includeOuter &&
		!Append_ArenaStage(
			runtime,
			boss,
			requestTick,
			status,
			staged,
			stagedIndexByGroupId,
			triggerSequence,
			WORLD_DESTRUCTION_ACTION_TUPLE{FINAL_ARENA_PATTERN_ID, FINAL_ARENA_STAGE_ID, FINAL_ARENA_ACTION_ID, 2u},
			"109 outer-wall"))
	{
		return false;
	}

	if (includeFloor84 && !Append_ArenaStage(
							  runtime,
							  boss,
							  requestTick,
							  status,
							  staged,
							  stagedIndexByGroupId,
							  triggerSequence,
							  WORLD_DESTRUCTION_ACTION_TUPLE{
								  FINAL_ARENA_FLOOR_A_PATTERN_ID,
								  FINAL_ARENA_FLOOR_A_STAGE_ID,
								  FINAL_ARENA_FLOOR_A_ACTION_ID,
								  FINAL_ARENA_FLOOR_A_STAGE_INDEX},
							  "84 floor"))
	{
		return false;
	}

	if (includeFloor30 && !Append_ArenaStage(
							  runtime,
							  boss,
							  requestTick,
							  status,
							  staged,
							  stagedIndexByGroupId,
							  triggerSequence,
							  WORLD_DESTRUCTION_ACTION_TUPLE{
								  FINAL_ARENA_FLOOR_B_PATTERN_ID,
								  FINAL_ARENA_FLOOR_B_STAGE_ID,
								  FINAL_ARENA_FLOOR_B_ACTION_ID,
								  FINAL_ARENA_FLOOR_B_STAGE_INDEX},
							  "30 floor"))
	{
		return false;
	}

	if (staged.empty())
	{
		status = "Valtan timeline arena precondition selected no groups";
		return false;
	}

	std::ranges::sort(staged, {}, &STAGED_TRANSITION::Get_GroupId);
	outTransaction.iEncounterEpoch = runtime.Get_EncounterEpoch();
	outTransaction.iRequestTick = requestTick;

	for (STAGED_TRANSITION& pair : staged)
	{
		outExpectedGoneGroupIds.push_back(pair.Transition.strGroupId);
		outTransaction.BindingApplications.push_back(std::move(pair.Application));
		outTransaction.Transitions.push_back(std::move(pair.Transition));
	}

	status = "Valtan timeline arena precondition staged";

	return true;
}

auto CGameRoom::Find_TimelinePattern(
	const vector<BOSS_PATTERN_DEFINITION>& entries, const VALTAN_TIMELINE_PATTERN_ACTION& action)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& pattern = *it;

		if (pattern.strPatternId == action.strPatternId)
		{
			return it;
		}
	}

	return std::end(entries);
}

// 호출 · CGameRoom::Start_ValtanFightPage, CGameRoom::Start_ValtanTimelineRow
bool CGameRoom::Stage_ValtanTimelineRowStart(
	const SESSION_ID sessionId,
	const SERVER_WORLD_ENTITY& boss,
	const uint32_t commandId,
	const uint32_t startTick,
	SERVER_PLAYER& outOwner,
	string& status) const
{
	if (WORLD_ID::VALTAN_ARENA != m_eWorldId || 0u == commandId || 0u == startTick ||
		!m_WorldDestructionRuntime.Is_Initialized())
	{
		status = "Valtan timeline reset is unavailable";
		return false;
	}

	const auto ownerId = m_PlayerIdBySessionId.find(sessionId);

	// 판단 1. 타임라인 행을 시작할 요청자가 현재 방의 플레이어여야 재배치와 진행을 소유할 수 있다. 바인딩이 사라졌으면 준비를 멈춘다.
	if (m_PlayerIdBySessionId.end() == ownerId)
	{
		status = "Valtan timeline owner is unavailable";
		return false;
	}

	const auto owner = m_Players.find(ownerId->second);

	if (m_Players.end() == owner)
	{
		status = "Valtan timeline player is unavailable";
		return false;
	}

	const WORLD_BOOTSTRAP_PLACEMENT* placement = Find_Placement(boss.strPlacementId);

	if (nullptr == placement || WORLD_BOOTSTRAP_KIND::BOSS != placement->eKind)
	{
		status = "Valtan timeline boss placement is unavailable";
		return false;
	}

	const VALTAN_TIMELINE_ROW* row = m_GameplayCatalog.Find_ValtanTimelineRow(boss.strEncounterId, commandId);
	const vector<BOSS_PATTERN_DEFINITION>* patterns = m_GameplayCatalog.Find_BossPatterns(boss.strEncounterId);

	if (nullptr == row || nullptr == patterns)
	{
		status = "Valtan timeline row is unavailable";
		return false;
	}

	if (row->PatternActions.empty() || row->iSectionHealthBar > boss.iMaximumHealthBars ||
		0u == CValtanBrain::Resolve_HealthBarHp(boss, row->iSectionHealthBar))
	{
		status = "Valtan timeline row contract is invalid";
		return false;
	}

	for (const VALTAN_TIMELINE_PATTERN_ACTION& action : row->PatternActions)
	{
		if (action.strPatternId.empty() || 0u == action.iRepeat || action.iRepeat > 4u ||
			patterns->end() == Find_TimelinePattern(*patterns, action))
		{
			status = "Valtan timeline pattern mapping is invalid";
			return false;
		}
	}

	CWorldDestructionRuntime stagedDestruction = m_WorldDestructionRuntime;

	if (!stagedDestruction.Reset(status, startTick))
	{
		return false;
	}

	WORLD_DESTRUCTION_TRANSACTION destructionTransaction{};
	vector<string> expectedGoneGroupIds;

	if (!Prepare_ValtanTimelineArenaState(
			stagedDestruction,
			boss,
			row->eArenaState,
			startTick,
			destructionTransaction,
			expectedGoneGroupIds,
			status) ||
		(!destructionTransaction.Transitions.empty() && !stagedDestruction.Commit(destructionTransaction, status)))
	{
		return false;
	}

	CEncounterPropRuntime stagedProps = m_EncounterPropRuntime;

	if (m_EncounterPropRuntime.Is_Initialized() && !stagedProps.Reset(status, startTick))
	{
		return false;
	}

	// 판단 2. 온전한 네 기둥을 전제로 한 타임라인 행은 소품 런타임과 슬롯 상태를 먼저 준비한다. 기둥 없는 전장에서 해당 시험만 앞서 시작하지 않는다.
	if (VALTAN_TIMELINE_PROP_STATE::FOUR_PILLARS_INTACT == row->ePropState)
	{
		if (!stagedProps.Is_Initialized())
		{
			status = "Valtan timeline pillar runtime is unavailable";
			return false;
		}

		ENCOUNTER_PROP_TRANSACTION propTransaction{};
		const uint32_t occurrenceSequence =
			(numeric_limits<uint32_t>::max)() == boss.iPatternSequence ? 1u : boss.iPatternSequence + 1u;

		if (ENCOUNTER_PROP_PREPARE_RESULT::READY !=
				stagedProps.Prepare_Spawn(occurrenceSequence, startTick, propTransaction, status) ||
			!stagedProps.Commit(propTransaction, status))
		{
			return false;
		}
	}

	SERVER_PLAYER stagedOwner = owner->second;

	Prepare_TimelineTestPlayer(stagedOwner, startTick);

	if (!m_ServerTriggerSystem.Place_PlayerAtValtanTestBait(stagedOwner, startTick))
	{
		status = "Valtan timeline bait placement is unavailable";
		return false;
	}

	outOwner = std::move(stagedOwner);
	status = "Valtan timeline row preflight completed";

	return true;
}

// 발탄 타임라인의 한 행을 시험 시작 상태로 반영하는 함수다. 전달한 행에 따라 보스·전장 준비를 시도한다.
bool CGameRoom::Start_ValtanTimelineRow(
	const SESSION_ID sessionId,
	SERVER_WORLD_ENTITY& boss,
	const uint32_t commandId,
	const uint32_t startTick,
	string& status)
{
	SERVER_PLAYER stagedOwner{};

	// 판단 1. 새 타임라인 행의 준비를 마치기 전에는 이전 테스트를 멈추지 않는다. 잘못된 시작 요청으로 이미 재생 중인 행이 사라지지 않게 한다.
	if (!Stage_ValtanTimelineRowStart(sessionId, boss, commandId, startTick, stagedOwner, status))
	{
		return false;
	}

	const PLAYER_ID ownerPlayerId = stagedOwner.iPlayerId;

	if (VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase)
	{
		Stop_ValtanTimelineRow();
	}

	if (!Reset_ValtanTestState(boss, startTick, status))
	{
		return false;
	}

	const VALTAN_TIMELINE_ROW* selectedRow = m_GameplayCatalog.Find_ValtanTimelineRow(boss.strEncounterId, commandId);

	if (nullptr == selectedRow)
	{
		status = "Valtan timeline row disappeared during commit";
		return false;
	}

	const VALTAN_TIMELINE_ROW& row = *selectedRow;
	WORLD_DESTRUCTION_TRANSACTION destructionTransaction{};
	vector<string> expectedGoneGroupIds;

	if (!Prepare_ValtanTimelineArenaState(
			m_WorldDestructionRuntime,
			boss,
			row.eArenaState,
			startTick,
			destructionTransaction,
			expectedGoneGroupIds,
			status))
	{
		return false;
	}

	ENCOUNTER_PROP_TRANSACTION propTransaction{};
	const bool spawnPillars = VALTAN_TIMELINE_PROP_STATE::FOUR_PILLARS_INTACT == row.ePropState;

	// 판단 2. 기둥을 실제로 생성하는 행에서만 이 발생의 순번을 정해 소품 변경에 연결한다. 등장하지 않는 기둥의 생성 기록을 준비하지 않는다.
	if (spawnPillars)
	{
		const uint32_t occurrenceSequence =
			(numeric_limits<uint32_t>::max)() == boss.iPatternSequence ? 1u : boss.iPatternSequence + 1u;

		if (!m_EncounterPropRuntime.Is_Initialized() ||
			ENCOUNTER_PROP_PREPARE_RESULT::READY !=
				m_EncounterPropRuntime.Prepare_Spawn(occurrenceSequence, startTick, propTransaction, status))
		{
			return false;
		}
	}

	if ((!destructionTransaction.Transitions.empty() &&
		 !Commit_WorldDestructionTransaction(destructionTransaction, {}, startTick, status)) ||
		(spawnPillars && !m_EncounterPropRuntime.Commit(propTransaction, status)))
	{
		const string failure = status;
		string rollbackStatus;
		(void)Reset_ValtanTestState(boss, startTick, rollbackStatus);
		status = "Valtan timeline precondition commit rolled back: " + failure;
		return false;
	}

	if (spawnPillars)
	{
		Broadcast_EncounterPropSync();
	}

	for (auto& [playerId, player] : m_Players)
	{
		(void)playerId;
		Freeze_TimelineTestPlayer(player);
	}

	SERVER_PLAYER& refreshedOwner = m_Players.at(ownerPlayerId);
	refreshedOwner = std::move(stagedOwner);
	m_ServerTriggerSystem.Remove_Player(refreshedOwner.iPlayerId);

	boss.bIntroPatternConsumed = true;
	boss.bScriptedPatternPlayback = true;
	boss.PendingPatternIds.clear();

	const uint64_t targetHp = CValtanBrain::Resolve_HealthBarHp(boss, row.iSectionHealthBar);

	if (0u == targetHp)
	{
		status = "Valtan timeline health bar disappeared during commit";
		return false;
	}

	boss.iCurrentHp = targetHp;
	boss.iLastEvaluatedHealthBar = row.iSectionHealthBar;
	m_iValtanTestArmedHealthBar = 0u;
	m_ValtanTimelineTest = {};
	m_ValtanTimelineTest.ePhase = expectedGoneGroupIds.empty() ? VALTAN_TIMELINE_TEST_PHASE::READY
															   : VALTAN_TIMELINE_TEST_PHASE::WAITING_ENVIRONMENT;
	m_ValtanTimelineTest.iOwnerSessionId = sessionId;
	m_ValtanTimelineTest.iOwnerPlayerId = refreshedOwner.iPlayerId;
	m_ValtanTimelineTest.iBossEntityId = boss.iNetEntityId;
	m_ValtanTimelineTest.iRowIndex = row.iOrdinal - 1u;
	m_ValtanTimelineTest.iHeldBossHp = boss.iCurrentHp;
	m_ValtanTimelineTest.iHeldBossHealthBar = row.iSectionHealthBar;
	m_ValtanTimelineTest.PinnedDefinitionRevision = m_GameplayCatalog.Get_ActiveRevision();
	m_ValtanTimelineTest.iEnvironmentDeadlineTick = Add_ServerTicksSkippingReservedZero(startTick, 300u);
	m_ValtanTimelineTest.bAllowProductPropBreak = spawnPillars;
	m_ValtanTimelineTest.ExpectedGoneGroupIds = std::move(expectedGoneGroupIds);
	status = "Valtan timeline row " + std::to_string(row.iOrdinal) + " queued";

	return true;
}

// 주요 호출 · CGameRoom::Start_ValtanFightPage, CGameRoom::Start_ValtanTimelineRow
bool CGameRoom::Stop_ValtanTimelineRow(const bool resetEncounter)
{
	SERVER_WORLD_ENTITY* boss = Find_TestBoss();

	// 판단 1. 시험에 기록해 둔 개체 ID와 현재 보스가 일치할 때만 그 보스의 보류 패턴을 정리한다. 객체가 바뀌었으면 새 전투의 예약을 건드리지 않는다.
	if (nullptr != boss && boss->iNetEntityId == m_ValtanTimelineTest.iBossEntityId)
	{
		boss->PendingPatternIds.clear();

		if (boss->strPatternId.empty())
		{
			boss->PendingPatternFollowup = {};
			boss->iPatternFollowupDepth = 0u;
			boss->iPatternFollowupRootSequence = 0u;
		}

		boss->bScriptedPatternPlayback = false;
	}

	if (const auto owner = m_Players.find(m_ValtanTimelineTest.iOwnerPlayerId); m_Players.end() != owner)
	{
		Freeze_TimelineTestPlayer(owner->second);
	}

	m_iPillarTestBreakTick = 0u;
	m_bPillarTestCycleArmed = false;
	m_ValtanTimelineTest = {};

	if (resetEncounter && nullptr != boss)
	{
		string resetStatus;
		const uint32_t resetTick = 0u == m_iServerTick ? 1u : m_iServerTick;

		if (!Reset_ValtanTestState(*boss, resetTick, resetStatus))
		{
			m_strStatus = "Valtan timeline stop reset failed: " + resetStatus;
			return false;
		}
	}

	m_strStatus = resetEncounter ? "Valtan timeline row stopped and reset" : "Valtan timeline row stopped";

	return true;
}

void CGameRoom::Fail_ValtanTimelineRow(SERVER_WORLD_ENTITY& boss, const char* reason)
{
	boss.PendingPatternIds.clear();

	if (boss.strPatternId.empty())
	{
		boss.PendingPatternFollowup = {};
		boss.iPatternFollowupDepth = 0u;
		boss.iPatternFollowupRootSequence = 0u;
	}

	m_iPillarTestBreakTick = 0u;
	m_bPillarTestCycleArmed = false;

	if (const auto owner = m_Players.find(m_ValtanTimelineTest.iOwnerPlayerId); m_Players.end() != owner)
	{
		owner->second.isCombatReady = false;
	}

	m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::FAILED_HOLD;
	m_strStatus = reason;
}

// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Prepare_ValtanTimelineRowBeforeBrain(SERVER_WORLD_ENTITY& boss, const uint32_t updateTick)
{
	// 판단 1. 타임라인 테스트가 비활성이면 일반 보스 AI가 계속 진행할 수 있다. 테스트가 소유한 대기·완료 구간에서만 AI 진행 여부를 따로 정한다.
	if (VALTAN_TIMELINE_TEST_PHASE::INACTIVE == m_ValtanTimelineTest.ePhase)
	{
		return true;
	}

	if (VALTAN_TIMELINE_TEST_PHASE::COMPLETED_HOLD == m_ValtanTimelineTest.ePhase ||
		VALTAN_TIMELINE_TEST_PHASE::FAILED_HOLD == m_ValtanTimelineTest.ePhase)
	{
		return false;
	}

	if (boss.iNetEntityId != m_ValtanTimelineTest.iBossEntityId || 0u == boss.iCurrentHp ||
		SERVER_ENTITY_ACTION::DEAD == boss.eAction)
	{
		Fail_ValtanTimelineRow(boss, "Valtan timeline lost its boss");
		return false;
	}

	const CGameplayCatalog* timelineCatalog = m_GameplayCatalog.Resolve(m_ValtanTimelineTest.PinnedDefinitionRevision);
	const VALTAN_TIMELINE_DEFINITION* definition =
		nullptr == timelineCatalog ? nullptr : timelineCatalog->Find_ValtanTimeline(boss.strEncounterId);

	if (nullptr == definition || m_ValtanTimelineTest.iRowIndex >= definition->Rows.size())
	{
		Fail_ValtanTimelineRow(boss, "Valtan timeline catalog disappeared");
		return false;
	}

	const VALTAN_TIMELINE_ROW& row = definition->Rows[m_ValtanTimelineTest.iRowIndex];
	const auto owner = m_Players.find(m_ValtanTimelineTest.iOwnerPlayerId);

	if (m_Players.end() == owner || owner->second.iSessionId != m_ValtanTimelineTest.iOwnerSessionId)
	{
		Fail_ValtanTimelineRow(boss, "Valtan timeline lost its driver player");
		return false;
	}

	const bool patternIsRunning = VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_FINISH == m_ValtanTimelineTest.ePhase;

	for (auto& [playerId, player] : m_Players)
	{
		if (!patternIsRunning || playerId != owner->second.iPlayerId)
		{
			Freeze_TimelineTestPlayer(player);
		}
	}

	if (!patternIsRunning)
	{
		Prepare_TimelineTestPlayer(owner->second, updateTick);
		m_ServerTriggerSystem.Remove_Player(owner->second.iPlayerId);

		if (!m_ServerTriggerSystem.Place_PlayerAtValtanTestBait(owner->second, updateTick))
		{
			Fail_ValtanTimelineRow(boss, "Valtan timeline could not restore its driver bait");
			return false;
		}
	}

	boss.iCurrentHp = m_ValtanTimelineTest.iHeldBossHp;
	boss.iLastEvaluatedHealthBar = m_ValtanTimelineTest.iHeldBossHealthBar;
	boss.bIntroPatternConsumed = true;
	boss.bScriptedPatternPlayback = true;

	for (;;)
	{
		switch (m_ValtanTimelineTest.ePhase)
		{
		case VALTAN_TIMELINE_TEST_PHASE::WAITING_ENVIRONMENT:
		{
			bool environmentReady = true;

			for (const string& groupId : m_ValtanTimelineTest.ExpectedGoneGroupIds)
			{
				WORLD_DESTRUCTION_GROUP_STATE state{};

				if (!m_WorldDestructionRuntime.Find_GroupState(groupId, state))
				{
					Fail_ValtanTimelineRow(boss, "Valtan timeline lost a staged arena group");
					return false;
				}

				environmentReady = environmentReady && WORLD_DESTRUCTION_STATE::DESPAWNED == state.eState;
			}

			if (!environmentReady)
			{
				if (Has_ReachedServerTick(updateTick, m_ValtanTimelineTest.iEnvironmentDeadlineTick))
				{
					Fail_ValtanTimelineRow(boss, "Valtan timeline arena precondition timed out");
				}

				return false;
			}

			m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::READY;
			continue;
		}
		case VALTAN_TIMELINE_TEST_PHASE::READY:
		{
			if (m_ValtanTimelineTest.iActionIndex >= row.PatternActions.size())
			{
				owner->second.isCombatReady = false;
				m_iPillarTestBreakTick = 0u;
				m_bPillarTestCycleArmed = false;
				m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::COMPLETED_HOLD;
				m_strStatus = "Valtan timeline row " + std::to_string(row.iOrdinal) + " completed";
				return false;
			}

			if (SERVER_ENTITY_ACTION::IDLE != boss.eAction || !boss.strPatternId.empty() ||
				!boss.PendingPatternIds.empty())
			{
				Fail_ValtanTimelineRow(boss, "Valtan timeline found an unexpected boss action");
				return false;
			}

			const VALTAN_TIMELINE_PATTERN_ACTION& action = row.PatternActions[m_ValtanTimelineTest.iActionIndex];

			m_ValtanTimelineTest.strExpectedPatternId = action.strPatternId;
			m_ValtanTimelineTest.iExpectedPatternSequence =
				(numeric_limits<uint32_t>::max)() == boss.iPatternSequence ? 1u : boss.iPatternSequence + 1u;
			boss.PendingPatternIds.push_back(action.strPatternId);
			m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_START;
			m_bPillarTestCycleArmed = false;
			m_strStatus = "Valtan timeline row " + std::to_string(row.iOrdinal) + " running action " +
						  std::to_string(m_ValtanTimelineTest.iActionIndex + 1u);
			return true;
		}
		case VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_START:
			if (boss.iPatternSequence == m_ValtanTimelineTest.iExpectedPatternSequence &&
				boss.strPatternId == m_ValtanTimelineTest.strExpectedPatternId)
			{
				m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_FINISH;
				return true;
			}
			if (boss.strPatternId.empty() && !boss.PendingPatternIds.empty() &&
				boss.PendingPatternIds.front() == m_ValtanTimelineTest.strExpectedPatternId)
			{
				return true;
			}
			Fail_ValtanTimelineRow(boss, "Valtan timeline pattern failed to start");
			return false;
		case VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_FINISH:
			if (boss.iPatternSequence == m_ValtanTimelineTest.iExpectedPatternSequence &&
				boss.strPatternId == m_ValtanTimelineTest.strExpectedPatternId)
			{
				return true;
			}
			if (Is_ValtanOutcomeFollowupInFlight(
					boss,
					m_ValtanTimelineTest.iExpectedPatternSequence,
					m_ValtanTimelineTest.PinnedDefinitionRevision))
			{
				return true;
			}
			Fail_ValtanTimelineRow(boss, "Valtan timeline pattern identity changed");
			return false;
		case VALTAN_TIMELINE_TEST_PHASE::COMPLETED_HOLD:
		case VALTAN_TIMELINE_TEST_PHASE::FAILED_HOLD:
			return false;
		case VALTAN_TIMELINE_TEST_PHASE::INACTIVE:
		default:
			return true;
		}
	}
}

// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
void CGameRoom::Restore_ValtanTimelineRowAfterBrain(SERVER_WORLD_ENTITY& boss, const uint32_t updateTick)
{
	// 판단 1. 패턴 시작을 기다리거나 실행을 추적하는 상태에서만 AI 이후 결과를 복원한다. 비활성 행의 오래된 조건을 현재 보스에 적용하지 않는다.
	if (VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_START != m_ValtanTimelineTest.ePhase &&
		VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_FINISH != m_ValtanTimelineTest.ePhase)
	{
		return;
	}

	const CGameplayCatalog* timelineCatalog = m_GameplayCatalog.Resolve(m_ValtanTimelineTest.PinnedDefinitionRevision);
	const VALTAN_TIMELINE_DEFINITION* definition =
		nullptr == timelineCatalog ? nullptr : timelineCatalog->Find_ValtanTimeline(boss.strEncounterId);
	const auto owner = m_Players.find(m_ValtanTimelineTest.iOwnerPlayerId);

	if (nullptr == definition || m_ValtanTimelineTest.iRowIndex >= definition->Rows.size() || m_Players.end() == owner)
	{
		boss.PendingPatternIds.clear();
		m_iPillarTestBreakTick = 0u;
		m_bPillarTestCycleArmed = false;
		m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::FAILED_HOLD;
		m_strStatus = "Valtan timeline lost runtime state";
		return;
	}

	const VALTAN_TIMELINE_ROW& row = definition->Rows[m_ValtanTimelineTest.iRowIndex];

	if (m_ValtanTimelineTest.iActionIndex >= row.PatternActions.size())
	{
		m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::FAILED_HOLD;
		m_strStatus = "Valtan timeline lost its action state";
		return;
	}

	boss.iCurrentHp = m_ValtanTimelineTest.iHeldBossHp;
	boss.iLastEvaluatedHealthBar = m_ValtanTimelineTest.iHeldBossHealthBar;

	const bool expectedSequence = boss.iPatternSequence == m_ValtanTimelineTest.iExpectedPatternSequence;
	const bool expectedPattern = boss.strPatternId == m_ValtanTimelineTest.strExpectedPatternId;

	if (expectedSequence && expectedPattern)
	{
		m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_FINISH;
		return;
	}

	if (Is_ValtanOutcomeFollowupInFlight(
			boss,
			m_ValtanTimelineTest.iExpectedPatternSequence,
			m_ValtanTimelineTest.PinnedDefinitionRevision))
	{
		return;
	}

	const bool completedOutcomeGroup = Has_ValtanOutcomeGroupCompleted(
		boss,
		m_ValtanTimelineTest.iExpectedPatternSequence,
		m_ValtanTimelineTest.PinnedDefinitionRevision);

	if (!completedOutcomeGroup)
	{
		owner->second.isCombatReady = false;
		boss.PendingPatternIds.clear();
		m_iPillarTestBreakTick = 0u;
		m_bPillarTestCycleArmed = false;
		m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::FAILED_HOLD;
		m_strStatus = "Valtan timeline observed an unexpected pattern";
		return;
	}

	boss.iPatternFollowupDepth = 0u;
	boss.iPatternFollowupRootSequence = 0u;
	Prepare_TimelineTestPlayer(owner->second, updateTick);
	m_ServerTriggerSystem.Remove_Player(owner->second.iPlayerId);

	if (!m_ServerTriggerSystem.Place_PlayerAtValtanTestBait(owner->second, updateTick))
	{
		owner->second.isCombatReady = false;
		boss.PendingPatternIds.clear();
		m_iPillarTestBreakTick = 0u;
		m_bPillarTestCycleArmed = false;
		m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::FAILED_HOLD;
		m_strStatus = "Valtan timeline could not reset its driver between actions";
		return;
	}

	const VALTAN_TIMELINE_PATTERN_ACTION& action = row.PatternActions[m_ValtanTimelineTest.iActionIndex];
	++m_ValtanTimelineTest.iRepeatIndex;

	const bool occurrenceCompleted = m_ValtanTimelineTest.iRepeatIndex >= action.iRepeat;

	if (occurrenceCompleted)
	{
		++m_ValtanTimelineTest.iActionIndex;
		m_ValtanTimelineTest.iRepeatIndex = 0u;
	}

	m_ValtanTimelineTest.strExpectedPatternId.clear();
	m_ValtanTimelineTest.iExpectedPatternSequence = 0u;

	if (!occurrenceCompleted || m_ValtanTimelineTest.iActionIndex < row.PatternActions.size())
	{
		m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::READY;
		m_strStatus = "Valtan timeline row " + std::to_string(row.iOrdinal) + " advancing";
		return;
	}

	owner->second.isCombatReady = false;
	m_ValtanTimelineTest.ePhase = VALTAN_TIMELINE_TEST_PHASE::COMPLETED_HOLD;
	m_strStatus = "Valtan timeline row " + std::to_string(row.iOrdinal) + " completed";
}

std::ptrdiff_t CGameRoom::Count_HealthBarPatterns(
	const vector<BOSS_PATTERN_DEFINITION>& entries, const VALTAN_TIMELINE_ROW& row)
{
	std::ptrdiff_t count = 0;

	for (const auto& pattern : entries)
	{
		if (BOSS_PATTERN_SELECTION::HEALTH_BAR == pattern.eSelection &&
			pattern.iTriggerHealthBar > row.iSectionHealthBar)
		{
			++count;
		}
	}

	return count;
}

// 발탄 전투 페이지에서 지정한 시작 상태를 준비한다. 성공 여부와 준비 중 확인한 문제를 호출 측에 돌려준다.
bool CGameRoom::Start_ValtanFightPage(
	const SESSION_ID sessionId,
	SERVER_WORLD_ENTITY& boss,
	const uint32_t commandId,
	const uint32_t startTick,
	string& status)
{
	const VALTAN_TIMELINE_ROW* selectedRow = m_GameplayCatalog.Find_ValtanTimelineRow(boss.strEncounterId, commandId);
	const VALTAN_FIGHT_PAGE_POLICY* policy =
		nullptr == selectedRow ? nullptr : Find_ValtanFightPagePolicy(selectedRow->strRowId);

	// 판단 1. 선택한 행이 실제 기믹 진입점이고 대응 정책이 있어야 그 전투 페이지를 곧바로 시작할 수 있다.
	if (nullptr == selectedRow || nullptr == policy ||
		VALTAN_TIMELINE_ENTRY_TYPE::MECHANIC != selectedRow->eEntryType ||
		VALTAN_TIMELINE_PROP_STATE::HIDDEN != selectedRow->ePropState)
	{
		status = "Valtan fight page command is not an authored page boundary";
		return false;
	}

	/* 행 재생기가 수행하는 파싱·카탈로그·환경 사전 검사를 모두
	재사용한다. 페이지가 유효하면 진행 중인 단독 행 재생을
	교체하고, 실패하면 기존 재생을 보존한다. */
	SERVER_PLAYER stagedOwner{};

	if (!Stage_ValtanTimelineRowStart(sessionId, boss, commandId, startTick, stagedOwner, status))
	{
		return false;
	}

	if (VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase)
	{
		Stop_ValtanTimelineRow();
	}

	if (!Reset_ValtanTestState(boss, startTick, status))
	{
		return false;
	}

	selectedRow = m_GameplayCatalog.Find_ValtanTimelineRow(boss.strEncounterId, commandId);
	policy = nullptr == selectedRow ? nullptr : Find_ValtanFightPagePolicy(selectedRow->strRowId);

	if (nullptr == selectedRow || nullptr == policy)
	{
		status = "Valtan fight page disappeared during commit";
		return false;
	}

	const VALTAN_TIMELINE_ROW& row = *selectedRow;
	const vector<BOSS_PATTERN_DEFINITION>* patterns = m_GameplayCatalog.Find_BossPatterns(boss.strEncounterId);
	const uint64_t targetHp = CValtanBrain::Resolve_HealthBarHp(boss, row.iSectionHealthBar);

	if (nullptr == patterns || 0u == targetHp)
	{
		status = "Valtan fight page mechanic ledger is unavailable";
		return false;
	}

	const size_t completedMechanicCount = static_cast<size_t>(Count_HealthBarPatterns(*patterns, row));

	if (completedMechanicCount > CValtanBrain::MAX_MECHANIC_OCCURRENCE_COUNT)
	{
		status = "Valtan fight page completed mechanic ledger overflow";
		return false;
	}

	WORLD_DESTRUCTION_TRANSACTION destructionTransaction{};
	vector<string> expectedGoneGroupIds;

	if (!Prepare_ValtanTimelineArenaState(
			m_WorldDestructionRuntime,
			boss,
			row.eArenaState,
			startTick,
			destructionTransaction,
			expectedGoneGroupIds,
			status))
	{
		return false;
	}

	/* 페이지의 시작점은 레이드 재시작 지점이다. 연결된 전원을 부활시켜
	저작된 유도 지점에 배치할 수 있도록 플레이어 사본을 먼저 준비한다.
	맵에서 그 지점을 찾을 수 없으면 일부만 재시작하는 일을 막는다. */
	map<PLAYER_ID, SERVER_PLAYER> stagedPlayers = m_Players;

	for (auto& [playerId, player] : stagedPlayers)
	{
		(void)playerId;
		Prepare_TimelineTestPlayer(player, startTick);

		if (!m_ServerTriggerSystem.Place_PlayerAtValtanTestBait(player, startTick))
		{
			status = "Valtan fight page party placement is unavailable";
			return false;
		}
	}

	if (stagedPlayers.empty())
	{
		status = "Valtan fight page has no party player";
		return false;
	}

	if (!destructionTransaction.Transitions.empty() &&
		!Commit_WorldDestructionTransaction(destructionTransaction, {}, startTick, status))
	{
		const string failure = status;
		string rollbackStatus;
		(void)Reset_ValtanTestState(boss, startTick, rollbackStatus);
		status = "Valtan fight page environment commit rolled back: " + failure;
		return false;
	}

	m_Players = std::move(stagedPlayers);

	for (const auto& [playerId, player] : m_Players)
	{
		(void)player;
		m_ServerTriggerSystem.Remove_Player(playerId);
	}

	boss.iCurrentHp = targetHp;
	boss.iLastEvaluatedHealthBar =
		row.iSectionHealthBar >= boss.iMaximumHealthBars ? boss.iMaximumHealthBars : row.iSectionHealthBar + 1u;
	(void)CBossCombatRuntime::Set_GameplayPhase(boss, policy->iInitialGameplayPhase);
	boss.bIntroPatternConsumed = !policy->bPlayEntrance;
	boss.bEntranceCinematicConsumed = !policy->bPlayEntrance;
	/* 전투 페이지를 시작하면 저작된 입장이나 체력 경계부터 보여
	줘야 하므로 이 일회성 예약을 제품 패턴 순서보다 먼저 처리한다.
	Brain이 입장 패턴이나 대기 중인 기믹을 소비하면
	우선 처리를 풀고 일반 순서로 돌아간다. */
	boss.bAutomaticPatternSequenceTestOverride = true;
	boss.bAutomaticPatternSequenceTestHold = false;
	boss.PendingPatternIds.clear();
	boss.TriggeredPatternIds.clear();
	boss.MechanicOccurrences.clear();
	boss.bMechanicLedgerRequiresReset = false;
	boss.iLastHealthMechanicGenerationEpoch = m_GameplayCatalog.Get_ActiveGenerationEpoch();
	boss.strRotationId.clear();
	boss.iRotationStepIndex = 0u;
	boss.iConsecutivePatternUses = 0u;
	boss.PatternCooldowns.clear();

	/* 한 번 실행한 기믹은 완료된 실행 기록으로 판별한다. 체력
	경계 검사도 이 기록을 보므로 TriggeredPatternIds만
	채워서는 부족하다. 선택한 경계 자체는 미리 완료 처리하지 않고
	다음 Brain 틱이 직접 통과해 예약하게 한다. */
	const GameplayDataRevision revision = m_GameplayCatalog.Get_ActiveRevision();

	for (const BOSS_PATTERN_DEFINITION& pattern : *patterns)
	{
		if (BOSS_PATTERN_SELECTION::HEALTH_BAR != pattern.eSelection ||
			pattern.iTriggerHealthBar <= row.iSectionHealthBar)
		{
			continue;
		}

		SERVER_BOSS_MECHANIC_OCCURRENCE occurrence{};
		occurrence.strPatternId = pattern.strPatternId;
		occurrence.PinnedDefinitionRevision = revision;
		occurrence.eState = SERVER_BOSS_MECHANIC_STATE::COMPLETED;
		occurrence.iTriggerHealthBar = pattern.iTriggerHealthBar;
		occurrence.iQueuedTick = startTick;
		occurrence.iStartedTick = startTick;
		occurrence.iFinishedTick = startTick;
		boss.MechanicOccurrences.push_back(std::move(occurrence));
		boss.TriggeredPatternIds.push_back(pattern.strPatternId);
	}

	m_iValtanTestArmedHealthBar = 0u;
	m_ValtanFightPageStart = {};

	if (!expectedGoneGroupIds.empty())
	{
		boss.bScriptedPatternPlayback = true;
		m_ValtanFightPageStart.iBossEntityId = boss.iNetEntityId;
		m_ValtanFightPageStart.iCommandId = commandId;
		m_ValtanFightPageStart.iEnvironmentDeadlineTick = Add_ServerTicksSkippingReservedZero(startTick, 300u);
		m_ValtanFightPageStart.ExpectedGoneGroupIds = std::move(expectedGoneGroupIds);
	}
	else
	{
		boss.bScriptedPatternPlayback = false;
	}

	status = "Valtan fight page queued from " + row.strRowId;

	return true;
}

// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Prepare_ValtanFightPageBeforeBrain(SERVER_WORLD_ENTITY& boss, const uint32_t updateTick)
{
	// 판단 1. 싸움 페이지 시작 예약이 없는 틱은 곧바로 정상 진행한다. 예약이 있을 때만 다음 Brain 갱신 전에 보스가 여전히 같은 생존 개체인지 확인한다.
	if (!m_ValtanFightPageStart.Is_Active())
	{
		return true;
	}

	if (boss.iNetEntityId != m_ValtanFightPageStart.iBossEntityId || 0u == boss.iCurrentHp ||
		SERVER_ENTITY_ACTION::DEAD == boss.eAction)
	{
		m_strStatus = "Valtan fight page lost its boss before release";
		return false;
	}

	bool environmentReady = true;

	for (const string& groupId : m_ValtanFightPageStart.ExpectedGoneGroupIds)
	{
		WORLD_DESTRUCTION_GROUP_STATE state{};

		if (!m_WorldDestructionRuntime.Find_GroupState(groupId, state))
		{
			m_strStatus = "Valtan fight page lost a staged arena group";
			return false;
		}

		environmentReady = environmentReady && WORLD_DESTRUCTION_STATE::DESPAWNED == state.eState;
	}

	if (!environmentReady)
	{
		if (Has_ReachedServerTick(updateTick, m_ValtanFightPageStart.iEnvironmentDeadlineTick))
		{
			m_strStatus = "Valtan fight page arena precondition timed out";
		}

		return false;
	}

	boss.bScriptedPatternPlayback = false;

	const uint32_t commandId = m_ValtanFightPageStart.iCommandId;

	m_ValtanFightPageStart = {};
	m_strStatus = "Valtan fight page environment ready: " + std::to_string(commandId);

	return true;
}

bool CGameRoom::Append_PinnedRevision(
	vector<LostArk::Shared::GameplayDataRevision>& outRevisions,
	const LostArk::Shared::GameplayDataRevision& active,
	const LostArk::Shared::GameplayDataRevision& revision)
{
	if (!revision.Is_Valid())
	{
		return false;
	}

	// 판단 1. 현재 활성 세대와 이미 목록에 있는 revision은 추가 pin이 필요 없다. 같은 세대의 동작이 여럿이어도 전송 가능한 목록 한 칸만 쓴다.
	if (revision == active || outRevisions.end() != std::find(outRevisions.begin(), outRevisions.end(), revision))
	{
		return true;
	}

	if (outRevisions.size() >= LostArk::Shared::MAX_REQUIRED_PINNED_GAMEPLAY_REVISIONS)
	{
		return false;
	}

	outRevisions.push_back(revision);

	return true;
}

// 주요 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp), CGameRoom::Stage_GameplayGeneration(GameRoom.cpp)
bool CGameRoom::Build_RequiredPinnedGameplayRevisions(vector<LostArk::Shared::GameplayDataRevision>& outRevisions) const
{
	using LostArk::Shared::GameplayDataRevision;
	outRevisions.clear();

	const GameplayDataRevision& active = m_GameplayCatalog.Get_ActiveRevision();

	if (!active.Is_Valid())
	{
		return false;
	}

	// 판단 1. 현재 개체가 고정한 정의 리비전도 모은다. 활성 리비전만 보내면 교체 전에 시작한 보스나 종속 개체의 상태를 클라이언트가 해석할 수 없다.
	for (const SERVER_WORLD_ENTITY& entity : m_WorldEntities)
	{
		if (!Append_PinnedRevision(outRevisions, active, entity.PinnedDefinitionRevision) ||
			(entity.ProductSequencePinnedDefinitionRevision.Is_Valid() &&
			 !Append_PinnedRevision(outRevisions, active, entity.ProductSequencePinnedDefinitionRevision)) ||
			(entity.PendingPatternFollowup.Is_Pending() &&
			 !Append_PinnedRevision(outRevisions, active, entity.PendingPatternFollowup.PinnedDefinitionRevision)))
		{
			outRevisions.clear();
			return false;
		}

		for (const SERVER_BOSS_MECHANIC_OCCURRENCE& occurrence : entity.MechanicOccurrences)
		{
			if ((SERVER_BOSS_MECHANIC_STATE::QUEUED == occurrence.eState ||
				 SERVER_BOSS_MECHANIC_STATE::ACTIVE == occurrence.eState) &&
				!Append_PinnedRevision(outRevisions, active, occurrence.PinnedDefinitionRevision))
			{
				outRevisions.clear();
				return false;
			}
		}
	}

	for (const SERVER_COMBAT_OBJECT& object : m_CombatObjectRuntime.Get_LiveObjects())
	{
		if (object.bReplicated && !Append_PinnedRevision(outRevisions, active, object.PinnedDefinitionRevision))
		{
			outRevisions.clear();
			return false;
		}
	}

	if ((KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE != m_KoukuSaydonPatternTest.ePhase ||
		 !m_KoukuSaydonPatternTest.Tails.empty() || !m_KoukuSaydonPatternTest.WorldPlays.empty() ||
		 !m_KoukuSaydonPatternTest.SupportSchedule.empty()) &&
		!Append_PinnedRevision(outRevisions, active, m_KoukuSaydonPatternTest.PinnedGameplayRevision))
	{
		outRevisions.clear();
		return false;
	}

	if (Is_ValtanPatternFlowRunning() &&
		!Append_PinnedRevision(outRevisions, active, m_ValtanPatternFlowTest.PinnedDefinitionRevision))
	{
		outRevisions.clear();
		return false;
	}

	if (VALTAN_PATTERN_ID_TEST_PHASE::INACTIVE != m_ValtanPatternIdTest.ePhase &&
		!Append_PinnedRevision(outRevisions, active, m_ValtanPatternIdTest.PinnedDefinitionRevision))
	{
		outRevisions.clear();
		return false;
	}

	if (m_ValtanNextPattern.Get_Reservation() &&
		!Append_PinnedRevision(outRevisions, active, m_ValtanNextPattern.Get_Reservation()->PinnedDefinitionRevision))
	{
		outRevisions.clear();
		return false;
	}

	if (VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase &&
		!Append_PinnedRevision(outRevisions, active, m_ValtanTimelineTest.PinnedDefinitionRevision))
	{
		outRevisions.clear();
		return false;
	}

	std::ranges::sort(outRevisions, {}, &LostArk::Shared::GameplayDataRevision::Bytes);

	return true;
}

// 주요 호출 · CGameRoom::Update_DependentBosses(GameRoom_ValtanGhost.cpp), CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
const LostArk::Server::CGameplayCatalog* CGameRoom::Resolve_ValtanGameplayCatalog(
	const SERVER_WORLD_ENTITY& boss) const noexcept
{
	// 판단 1. 종속 보스는 자신의 패턴이 고정한 정의 리비전을 사용한다. 새 카탈로그가 활성화돼도 진행 중인 종속 패턴의 정의를 중간에 바꾸지 않는다.
	if (LostArk::Shared::INVALID_NET_ENTITY_ID != boss.iOwnerBossNetEntityId)
	{
		return m_GameplayCatalog.Resolve(boss.PinnedDefinitionRevision);
	}

	/* 명시적으로 재생한 패턴은 이미 고정한 정의를 사용한다. 제품 전투는 모든 단계와
	   마지막 대기 상태까지 같은 카탈로그를 쓰고, 새 전투나 초기화 때에만 프로세스의 활성
	   카탈로그를 다시 선택한다. 연속 흐름이 없는 보스는 패턴 실행마다 버전을 고정한다. */
	if (Is_ValtanPatternFlowRunning() && boss.iNetEntityId == m_ValtanPatternFlowTest.iBossEntityId)
	{
		return m_GameplayCatalog.Resolve(m_ValtanPatternFlowTest.PinnedDefinitionRevision);
	}

	if (VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase &&
		boss.iNetEntityId == m_ValtanTimelineTest.iBossEntityId)
	{
		return m_GameplayCatalog.Resolve(m_ValtanTimelineTest.PinnedDefinitionRevision);
	}

	if (VALTAN_PATTERN_ID_TEST_PHASE::INACTIVE != m_ValtanPatternIdTest.ePhase &&
		boss.iNetEntityId == m_ValtanPatternIdTest.iBossEntityId)
	{
		return m_GameplayCatalog.Resolve(m_ValtanPatternIdTest.PinnedDefinitionRevision);
	}

	if (boss.PendingPatternFollowup.Is_Pending())
	{
		return m_GameplayCatalog.Resolve(boss.PendingPatternFollowup.PinnedDefinitionRevision);
	}

	if (boss.ProductSequencePinnedDefinitionRevision.Is_Valid())
	{
		return m_GameplayCatalog.Resolve(boss.ProductSequencePinnedDefinitionRevision);
	}

	if (boss.strPatternId.empty())
	{
		/* 일반 패턴 선택은 활성 세대를 따른다. 대기열에서 가장 오래된
		   체력 기믹은 등록될 때의 세대에 이미 속하므로,
		   SelectPattern이 ID를 꺼내기 전에 그 카탈로그를 찾는다.
		   BeginPattern도 같은 버전을 보스의 실행 상태에 싣는다. */
		if (!boss.PendingPatternIds.empty())
		{
			const string& pendingPatternId = boss.PendingPatternIds.front();
			auto pendingOccurrence = boss.MechanicOccurrences.begin();

			for (; pendingOccurrence != boss.MechanicOccurrences.end(); ++pendingOccurrence)
			{
				const SERVER_BOSS_MECHANIC_OCCURRENCE& occurrence = *pendingOccurrence;

				if (occurrence.strPatternId == pendingPatternId &&
					SERVER_BOSS_MECHANIC_STATE::QUEUED == occurrence.eState)
				{
					break;
				}
			}

			if (boss.MechanicOccurrences.end() != pendingOccurrence &&
				pendingOccurrence->PinnedDefinitionRevision.Is_Valid())
			{
				return m_GameplayCatalog.Resolve(pendingOccurrence->PinnedDefinitionRevision);
			}
		}

		return &m_GameplayCatalog.Active();
	}

	return m_GameplayCatalog.Resolve(boss.PinnedDefinitionRevision);
}

NS_END
