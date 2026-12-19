// 발탄 선택 패턴과 후속 예약을 룸의 보스·참여자·네트워크에 연결한다.
#include "GameRoom.h"
#include "Server_Defines.h"
#include "GameRoom_Internal.h"
#include "ClientSession.h"
#include "Network/PacketWriter.h"

using namespace GameRoomDetail;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 주요 호출 · CGameRoom::Activate_TriggerTarget(GameRoom.cpp), CGameRoom::Handle_DespawnAllWorldEntities(GameRoom_Inventory.cpp)
LostArk::Server::SERVER_WORLD_ENTITY* CGameRoom::Find_TestBoss()
{
	return Find_TestBoss("boss.valtan.center");
}

// 주요 호출 · CGameRoom::Evaluate_ValtanNextPatternControl, CGameRoom::Find_TestBoss
LostArk::Server::SERVER_WORLD_ENTITY* CGameRoom::Find_TestBoss(const string& placementId)
{
	if (placementId.empty())
	{
		return nullptr;
	}

	auto found = m_WorldEntities.begin();

	for (; found != m_WorldEntities.end(); ++found)
	{
		const SERVER_WORLD_ENTITY& entity = *found;

		// 판단 1. 배치 ID에 더해 보스 종류·발탄 원형·인카운터까지 맞아야 시험 대상으로 고른다. 같은 위치에 있는 다른 개체를 강제 재생에 쓰지 않는다.
		if (WORLD_BOOTSTRAP_KIND::BOSS == entity.eKind && placementId == entity.strPlacementId &&
			"BOSS_VALTAN" == entity.strArchetypeId && "ENCOUNTER_VALTAN" == entity.strEncounterId)
		{
			break;
		}
	}

	return m_WorldEntities.end() == found ? nullptr : &*found;
}

// 주요 호출 · CGameRoom::Prepare_ValtanPatternIdTestBeforeBrain, CGameRoom::Try_PromoteValtanNextPattern
bool CGameRoom::Has_EngagedTestPlayer(const SERVER_WORLD_ENTITY& boss) const
{
	/* CValtanBrain::Update는 교전 거리 안에
	전투 가능한 생존자가 없으면 대상을 해제하고 FinishPattern을
	호출한다. 이때 패턴을 예약하면 시작 전에
	폐기된다. Brain은 가장 긴 저작 패턴 사거리까지 반경을
	넓힐 수 있지만 시험 재생은 더 좁은 보스 고유 교전 거리로 검사해
	승인한 요청을 실제로 시작할 수 있게 한다. */
	for (const auto& [playerId, player] : m_Players)
	{
		(void)playerId;

		if (!player.Is_Human() || 0u == player.iCurrentHp || !player.isCombatReady ||
			LostArk::Shared::PLAYER_ACTION_STATE::DEAD == player.eAction ||
			LostArk::Shared::PLAYER_ACTION_STATE::FALLING == player.eAction)
		{
			continue;
		}

		const float deltaX = player.fPositionX - boss.fPositionX;
		const float deltaZ = player.fPositionZ - boss.fPositionZ;

		// 판단 1. 전투 가능한 생존 사람만 보스의 XZ 교전 반경과 비교한다. 제곱 거리 안에 한 명이라도 있으면 시험 시작에 필요한 교전 상대가 있다.
		if (deltaX * deltaX + deltaZ * deltaZ <= boss.fEngageDistance * boss.fEngageDistance)
		{
			return true;
		}
	}

	return false;
}

// 호출 · CGameRoom::Refresh_ValtanPatternIdTestState, CGameRoom::Evaluate_ValtanTest(GameRoom_ValtanTest.cpp)
bool CGameRoom::Is_ValtanPatternIdTestRunning() const noexcept
{
	return VALTAN_PATTERN_ID_TEST_PHASE::PENDING == m_ValtanPatternIdTest.ePhase ||
		   VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == m_ValtanPatternIdTest.ePhase ||
		   (m_ValtanNextPattern.Get_Reservation() != nullptr);
}

auto CGameRoom::Find_ManagedPattern(
	const vector<BOSS_PATTERN_DEFINITION>& entries, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& pattern = *it;

		if (pattern.strPatternId == request.strPatternId && pattern.bAuthoringMasterManaged)
		{
			return it;
		}
	}

	return std::end(entries);
}

LostArk::Shared::VALTAN_TEST_RESULT CGameRoom::Evaluate_ValtanControlRequest(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request, uint32_t& outCurrentHealthBar)
{
	CPacketWriter validation;

	// 판단 1. 카탈로그나 보스 상태를 검사하기 전에 제어 요청이 전송 규격으로 표현되는지 확인한다. 필드 조합부터 잘못된 명령을 실행 후보로 취급하지 않는다.
	if (!Write_Message(validation, request))
	{
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	SERVER_WORLD_ENTITY* boss = Find_TestBoss(request.strBossPlacementId);

	if (nullptr == boss)
	{
		return VALTAN_TEST_RESULT::REJECTED_NO_BOSS;
	}

	outCurrentHealthBar = CValtanBrain::Calculate_HealthBar(*boss);

	if (0u == boss->iCurrentHp || SERVER_ENTITY_ACTION::DEAD == boss->eAction)
	{
		return VALTAN_TEST_RESULT::REJECTED_BOSS_DEAD;
	}

	if (VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID == request.eOperation)
	{
		return Adopt_ValtanLiveNextPattern(sessionId, request, *boss);
	}

	const auto& current = m_ValtanPatternIdTest;

	if (VALTAN_PATTERN_ID_TEST_PHASE::INACTIVE == current.ePhase ||
		request.iPredecessorRoomTestEpoch != current.iRoomTestEpoch ||
		request.iPredecessorPatternSequence != current.iExpectedPatternSequence ||
		request.strBossPlacementId != current.strBossPlacementId || boss->iNetEntityId != current.iBossEntityId)
	{
		return VALTAN_TEST_RESULT::REJECTED_STALE_TEST;
	}

	if (sessionId != current.iOwnerSessionId)
	{
		return VALTAN_TEST_RESULT::REJECTED_NOT_OWNER;
	}

	/* 다음 패턴 예약·교체·해제는 선행 패턴에 고정된 불변 정의 버전을 비교해 일치할
		   때만 적용한다. 처리 시점에 활성인 카탈로그가 바뀌어도 이 조건은 유지된다. */
	if (request.ExpectedDefinitionRevision != current.PinnedDefinitionRevision)
	{
		return VALTAN_TEST_RESULT::REJECTED_STALE_TEST;
	}

	const bool liveOccurrence =
		VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == current.ePhase &&
		((boss->iPatternSequence == current.iExpectedPatternSequence && boss->strPatternId == current.strPatternId &&
		  boss->PinnedDefinitionRevision == current.PinnedDefinitionRevision) ||
		 Is_ValtanOutcomeFollowupInFlight(*boss, current.iExpectedPatternSequence, current.PinnedDefinitionRevision));
	const bool pendingOccurrence =
		VALTAN_PATTERN_ID_TEST_PHASE::PENDING == current.ePhase &&
		boss->iPatternSequence == current.iExpectedPatternSequence - 1u &&
		boss->PendingPatternIds.end() !=
			std::find(boss->PendingPatternIds.begin(), boss->PendingPatternIds.end(), current.strPatternId);
	const bool completedOccurrence =
		VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == current.ePhase &&
		Has_ValtanOutcomeGroupCompleted(*boss, current.iExpectedPatternSequence, current.PinnedDefinitionRevision);

	if ((!liveOccurrence && !pendingOccurrence && !completedOccurrence) || boss->bMechanicLedgerRequiresReset)
	{
		return VALTAN_TEST_RESULT::REJECTED_STALE_TEST;
	}

	if (Is_ValtanPatternFlowRunning() || m_ValtanFightPageStart.Is_Active() ||
		VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase)
	{
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	const auto* pending = m_ValtanNextPattern.Get_Reservation();
	const uint32_t currentNextToken = pending ? pending->iRequestSequence : 0u;

	if (request.iExpectedNextRequestSequence != currentNextToken)
	{
		return VALTAN_TEST_RESULT::REJECTED_NEXT_CHANGED;
	}

	if (VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID == request.eOperation)
	{
		if (!pending || request.strPatternId != pending->strPatternId)
		{
			return VALTAN_TEST_RESULT::REJECTED_NEXT_CHANGED;
		}

		Cancel_ValtanNextPatternReservation("cleared");
		return VALTAN_TEST_RESULT::CLEARED;
	}

	if (VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID != request.eOperation ||
		(numeric_limits<uint32_t>::max)() == current.iExpectedPatternSequence)
	{
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	const CGameplayCatalog* pinned = m_GameplayCatalog.Resolve(current.PinnedDefinitionRevision);
	const auto* patterns = nullptr == pinned ? nullptr : pinned->Find_BossPatterns(boss->strEncounterId);

	if (nullptr == patterns || patterns->end() == Find_ManagedPattern(*patterns, request) ||
		(WORLD_ID::CHARACTER_SELECT_ARENA == m_eWorldId &&
		 Is_CharacterSelectEnvironmentDependentPattern(request.strPatternId)))
	{
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	VALTAN_NEXT_PATTERN_RESERVATION reservation{};
	reservation.iOwnerSessionId = sessionId;
	reservation.iBossEntityId = boss->iNetEntityId;
	reservation.iRequestSequence = request.iRequestSequence;
	reservation.iRoomTestEpoch = current.iRoomTestEpoch;
	reservation.iPredecessorPatternSequence = current.iExpectedPatternSequence;
	reservation.iExpectedPatternSequence = current.iExpectedPatternSequence + 1u;
	reservation.strBossPlacementId = current.strBossPlacementId;
	reservation.strPatternId = request.strPatternId;
	reservation.PinnedDefinitionRevision = current.PinnedDefinitionRevision;
	// 검증이 끝나면 예약과 그에 따른 두 수명 전이만 바꾼다. 보스,
	// 플레이어, 소품, 전투 객체, 내비게이션의 현재 상태는 유지한다.
	Cancel_ValtanNextPatternReservation("replaced");
	m_ValtanNextPattern.Reserve(std::move(reservation));
	Queue_ValtanNextPatternLifecycle(
		*m_ValtanNextPattern.Get_Reservation(),
		VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED);

	return VALTAN_TEST_RESULT::QUEUED;
}

// 호출 · CGameRoom::Evaluate_ValtanTest(GameRoom_ValtanTest.cpp)
LostArk::Shared::VALTAN_TEST_RESULT CGameRoom::Evaluate_ValtanNextPatternControl(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request, uint32_t& outCurrentHealthBar)
{
	outCurrentHealthBar = 0u;

	if ((WORLD_ID::VALTAN_ARENA != m_eWorldId && WORLD_ID::CHARACTER_SELECT_ARENA != m_eWorldId) ||
		!m_PlayerIdBySessionId.contains(sessionId))
	{
		return VALTAN_TEST_RESULT::REJECTED_WRONG_WORLD;
	}

	const auto* previous = m_ValtanNextPattern.Find_Receipt(sessionId);

	if (previous)
	{
		const C2S_VALTAN_TEST_REQUEST& prior = previous->Request;

		if (previous->Matches_Retry(request))
		{
			outCurrentHealthBar = previous->iCurrentHealthBar;

			// 판단 1. LIVE 요청의 응답은 세대 0을 그대로 돌려준다. 같은 요청을 재시도하면 현재 소유
			// 중인 실행 알림을 다시 보내 보스를 재시작하지 않고 서버가 확정한 세대를 복구하게 한다.
			if (VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID == prior.eOperation &&
				VALTAN_TEST_RESULT::QUEUED == previous->Result)
			{
				const auto* pending = m_ValtanNextPattern.Get_Reservation();

				if (pending && pending->iOwnerSessionId == sessionId &&
					pending->iRequestSequence == prior.iRequestSequence)
				{
					Queue_ValtanNextPatternLifecycle(
						*pending,
						pending->bReportedWaitingForPlayer ? VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER
														   : VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED);
				}
				// 판단 1-1. 실전 선행 패턴을 채택한 이력이 아닌, 해당 세션이 소유한 기존 시험인 경우에만 그 시험의 현재 단계에 맞춰 수명 종료를 처리한다.
				else if (
					!m_ValtanPatternIdTest.bAdoptedLivePredecessor &&
					m_ValtanPatternIdTest.iOwnerSessionId == sessionId &&
					m_ValtanPatternIdTest.iRequestSequence == prior.iRequestSequence)
				{
					const auto phase = m_ValtanPatternIdTest.ePhase;

					if (VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == phase)
					{
						Queue_ValtanPatternIdTestLifecycle(VALTAN_TEST_LIFECYCLE_STATE::ACTIVE);
					}
					else if (VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == phase)
					{
						Queue_ValtanPatternIdTestLifecycle(VALTAN_TEST_LIFECYCLE_STATE::COMPLETED);
					}
					else if (VALTAN_PATTERN_ID_TEST_PHASE::PENDING == phase)
					{
						Queue_ValtanPatternIdTestLifecycle(
							m_ValtanPatternIdTest.bReportedWaitingForPlayer
								? VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER
								: VALTAN_TEST_LIFECYCLE_STATE::PENDING);
					}
				}
			}

			return previous->Result;
		}

		// 다음 패턴 명령의 순번은 되돌아가지 않는다. 오래되거나 다른 재전송이 최근 명령의 처리
		// 기록을 덮어쓰면 아직 확인되지 않은 그 명령에 같은 결과를 다시 보낼 수 없다.
		if (request.iRequestSequence <= prior.iRequestSequence)
		{
			return VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST;
		}
	}

	if (0u == request.iRequestSequence)
	{
		return VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST;
	}

	const VALTAN_TEST_RESULT verdict = Evaluate_ValtanControlRequest(sessionId, request, outCurrentHealthBar);

	m_ValtanNextPattern.Record_Result(
		sessionId,
		VALTAN_NEXT_PATTERN_COMMAND_RECEIPT{request, verdict, outCurrentHealthBar});

	return verdict;
}

auto CGameRoom::Find_ActivePattern(const vector<BOSS_PATTERN_DEFINITION>& entries, SERVER_WORLD_ENTITY& boss)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& pattern = *it;

		if (pattern.strPatternId == boss.strPatternId)
		{
			return it;
		}
	}

	return std::end(entries);
}

// 호출 · CGameRoom::Evaluate_ValtanNextPatternControl
LostArk::Shared::VALTAN_TEST_RESULT CGameRoom::Adopt_ValtanLiveNextPattern(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request, SERVER_WORLD_ENTITY& boss)
{
	if (request.iPredecessorPatternSequence != boss.iPatternSequence ||
		(0u == boss.iPatternSequence && !boss.strPatternId.empty()))
	{
		return VALTAN_TEST_RESULT::REJECTED_STALE_TEST;
	}

	const bool hasFlow = Is_ValtanPatternFlowRunning();
	const auto& current = m_ValtanPatternIdTest;

	if ((hasFlow && m_ValtanPatternFlowTest.iOwnerSessionId != sessionId) ||
		(VALTAN_PATTERN_ID_TEST_PHASE::INACTIVE != current.ePhase && INVALID_SESSION_ID != current.iOwnerSessionId &&
		 current.iOwnerSessionId != sessionId) ||
		(m_ValtanNextPattern.Get_Reservation() && m_ValtanNextPattern.Get_Reservation()->iOwnerSessionId != sessionId))
	{
		return VALTAN_TEST_RESULT::REJECTED_NOT_OWNER;
	}

	if (m_ValtanNextPattern.Get_Reservation())
	{
		return VALTAN_TEST_RESULT::REJECTED_NEXT_CHANGED;
	}

	if (VALTAN_PATTERN_ID_TEST_PHASE::PENDING == current.ePhase)
	{
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	if (boss.PendingPatternFollowup.Is_Pending() || boss.iPatternFollowupDepth > 0u)
	{
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	if (VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase || m_ValtanFightPageStart.Is_Active() ||
		0u != m_iValtanTestArmedHealthBar || boss.bMechanicLedgerRequiresReset || 0u == m_iNextValtanTestEpoch ||
		(numeric_limits<uint32_t>::max)() == boss.iPatternSequence)
	{
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	const bool active = !boss.strPatternId.empty();

	if (hasFlow &&
		(boss.iNetEntityId != m_ValtanPatternFlowTest.iBossEntityId ||
		 boss.strPlacementId != m_ValtanPatternFlowTest.strBossPlacementId ||
		 (active && (!boss.bAutomaticPatternSequenceStepRunning ||
					 boss.strRotationId != m_ValtanPatternFlowTest.Sequence.strSequenceId ||
					 boss.iRotationStepIndex >= m_ValtanPatternFlowTest.Sequence.PatternIds.size() ||
					 boss.strPatternId != m_ValtanPatternFlowTest.Sequence.PatternIds[boss.iRotationStepIndex]))))
	{
		return VALTAN_TEST_RESULT::REJECTED_STALE_TEST;
	}

	const GameplayDataRevision pinnedRevision =
		hasFlow ? m_ValtanPatternFlowTest.PinnedDefinitionRevision
				: (active ? boss.PinnedDefinitionRevision : m_GameplayCatalog.Get_ActiveRevision());

	if (request.ExpectedDefinitionRevision != pinnedRevision)
	{
		return VALTAN_TEST_RESULT::REJECTED_STALE_TEST;
	}

	const CGameplayCatalog* pinned = m_GameplayCatalog.Resolve(pinnedRevision);
	const auto* patterns = nullptr == pinned ? nullptr : pinned->Find_BossPatterns(boss.strEncounterId);

	if (nullptr == patterns || (active && boss.PinnedDefinitionRevision != pinnedRevision) ||
		patterns->end() == Find_ManagedPattern(*patterns, request) ||
		(active && patterns->end() == Find_ActivePattern(*patterns, boss)) ||
		(WORLD_ID::CHARACTER_SELECT_ARENA == m_eWorldId &&
		 Is_CharacterSelectEnvironmentDependentPattern(request.strPatternId)))
	{
		return VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE;
	}

	VALTAN_PATTERN_ID_TEST_STATE adopted{};
	adopted.ePhase = active ? VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE : VALTAN_PATTERN_ID_TEST_PHASE::IDLE_HOLD;
	adopted.iOwnerSessionId = sessionId;
	adopted.iBossEntityId = boss.iNetEntityId;
	adopted.iExpectedPatternSequence = boss.iPatternSequence;
	adopted.iRequestSequence = request.iRequestSequence;
	adopted.iRoomTestEpoch = m_iNextValtanTestEpoch;
	adopted.strBossPlacementId = boss.strPlacementId;
	adopted.strPatternId = boss.strPatternId;
	adopted.PinnedDefinitionRevision = pinnedRevision;
	adopted.bAdoptedLivePredecessor = true;

	if (hasFlow && active)
	{
		adopted.AdoptedFlowSequence = m_ValtanPatternFlowTest.Sequence;
	}

	VALTAN_NEXT_PATTERN_RESERVATION next{};
	next.iOwnerSessionId = sessionId;
	next.iBossEntityId = boss.iNetEntityId;
	next.iRequestSequence = request.iRequestSequence;
	next.iRoomTestEpoch = adopted.iRoomTestEpoch;
	next.iPredecessorPatternSequence = boss.iPatternSequence;
	next.iExpectedPatternSequence = boss.iPatternSequence + 1u;
	next.strBossPlacementId = boss.strPlacementId;
	next.strPatternId = request.strPatternId;
	next.PinnedDefinitionRevision = pinnedRevision;

	// 판단 1. 승인 후 재생 소유권만 넘긴다. 현재 실행,
	// 플레이어, 보스 자세·HP와 아레나 런타임은 보존한다.
	if (hasFlow)
	{
		Queue_ValtanPatternFlowLifecycle(
			VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED,
			&boss,
			"Flow remainder replaced by a live Next Pattern reservation");
		m_ValtanPatternFlowTest = {};
	}

	m_ValtanPatternIdTest = std::move(adopted);
	m_ValtanNextPattern.Reserve(std::move(next));
	m_iNextValtanTestEpoch =
		(numeric_limits<uint32_t>::max)() == m_iNextValtanTestEpoch ? 0u : m_iNextValtanTestEpoch + 1u;
	boss.bIntroPatternConsumed = true;
	boss.PendingPatternIds.clear();

	if (!active)
	{
		// 이번 틱의 월드·소품 변경이 확정될 때까지 대기 중 선택을 멈춘다.
		// IDLE_HOLD는 승인 근거이며 COMPLETED 완료 기록을 만들지 않는다.
		boss.PinnedDefinitionRevision = pinnedRevision;
		boss.bAutomaticPatternSequenceTestOverride = true;
		boss.bAutomaticPatternSequenceTestHold = true;
		boss.bAutomaticPatternSequenceStepRunning = false;
		boss.bAutomaticPatternSequencePausedForRevive = false;
		boss.iAutomaticPatternSequencePauseLastTick = 0u;
		boss.iAutomaticPatternSequencePursuitTicksRemaining = 0u;
		boss.MovePath.clear();
	}

	Queue_ValtanNextPatternLifecycle(
		*m_ValtanNextPattern.Get_Reservation(),
		VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED);

	return VALTAN_TEST_RESULT::QUEUED;
}

// 주요 호출 · CGameRoom::Cancel_ValtanPatternIdTest, CGameRoom::Try_PromoteValtanNextPattern
void CGameRoom::Cancel_ValtanNextPatternReservation(string reason)
{
	const auto* pending = m_ValtanNextPattern.Get_Reservation();

	if (!pending)
	{
		return;
	}

	Queue_ValtanNextPatternLifecycle(
		*pending,
		LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE::ABORTED,
		std::move(reason));
	m_ValtanNextPattern.Clear_Reservation();
}

// 주요 호출 · CGameRoom::Prepare_ValtanPatternIdTestBeforeBrain, CGameRoom::Refresh_ValtanPatternIdTestState
void CGameRoom::Cancel_ValtanPatternIdTest(string reason)
{
	Cancel_ValtanNextPatternReservation(reason);

	if (VALTAN_PATTERN_ID_TEST_PHASE::PENDING == m_ValtanPatternIdTest.ePhase ||
		VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == m_ValtanPatternIdTest.ePhase ||
		VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == m_ValtanPatternIdTest.ePhase)
	{
		// 완료 후 대기 중에도 다음 요청의 CAS 식별자가 남으므로 초기화할 때 무효화한다.
		Queue_ValtanPatternIdTestLifecycle(LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE::ABORTED, std::move(reason));
	}

	m_ValtanPatternIdTest = {};
}

// 호출 · CGameRoom::Refresh_ValtanPatternIdTestState
void CGameRoom::Try_PromoteValtanNextPattern(SERVER_WORLD_ENTITY& boss)
{
	auto* pending = m_ValtanNextPattern.Get_Reservation();
	const bool idleAnchor = VALTAN_PATTERN_ID_TEST_PHASE::IDLE_HOLD == m_ValtanPatternIdTest.ePhase;

	if (!pending || (!idleAnchor && VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD != m_ValtanPatternIdTest.ePhase))
	{
		return;
	}

	auto& next = *pending;
	const auto& current = m_ValtanPatternIdTest;
	const bool completedOutcomeGroup =
		idleAnchor ||
		Has_ValtanOutcomeGroupCompleted(boss, current.iExpectedPatternSequence, current.PinnedDefinitionRevision);

	// 판단 1. 예약 소유 세션이 여전히 방에 있고 현재 실행의 세션·보스 번호·배치·룸 세대와 같은지 먼저 본다.
	//   예약의 선행 회차가 현재 기대 회차와 같고 후속 번호가 정확히 다음 값이어야 한다. 현재 실행·보스와 같은 정의 리비전을 실제로 찾을 수 있어야 한다.
	//   보스가 이미 다른 패턴 또는 대기열을 얻었거나 장부 리셋이 필요하거나 완료 결과가 없으면 승격할 수 없다. 예약을 취소하고 현재 보스를 그대로 둔다.
	if (!m_PlayerIdBySessionId.contains(next.iOwnerSessionId) || next.iOwnerSessionId != current.iOwnerSessionId ||
		next.iBossEntityId != boss.iNetEntityId || next.strBossPlacementId != boss.strPlacementId ||
		next.iRoomTestEpoch != current.iRoomTestEpoch ||
		next.iPredecessorPatternSequence != current.iExpectedPatternSequence ||
		next.iExpectedPatternSequence <= next.iPredecessorPatternSequence ||
		next.iExpectedPatternSequence != next.iPredecessorPatternSequence + 1u ||
		next.PinnedDefinitionRevision != current.PinnedDefinitionRevision ||
		next.PinnedDefinitionRevision != boss.PinnedDefinitionRevision ||
		nullptr == m_GameplayCatalog.Resolve(next.PinnedDefinitionRevision) || !boss.strPatternId.empty() ||
		!boss.PendingPatternIds.empty() || boss.bMechanicLedgerRequiresReset || !completedOutcomeGroup)
	{
		Cancel_ValtanNextPatternReservation("predecessor no longer owns the completed occurrence");
		return;
	}

	// 판단 2. 대기 상태에서 승인한 작업에는 취소할 이전 실행이 없다. 변경 확정 직후
	// 승인을 소비하고 기존 다음 요청은 플레이어가 준비될 때까지 대기한다.
	if (!idleAnchor && !Has_EngagedTestPlayer(boss))
	{
		if (!next.bReportedWaitingForPlayer)
		{
			Queue_ValtanNextPatternLifecycle(next, VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER);
			next.bReportedWaitingForPlayer = true;
		}

		return;
	}

	/* 분기로 시작한 자식은 자기 PatternSequence를 소비한다.
	   예약이 교체·대기 가능한 동안 루트 CAS 식별자는 보존하고, 예약을
	   소비한 뒤 후속 실행을 완료한 마지막 자식에 한 번만 맞춘다. */
	next.iPredecessorPatternSequence = boss.iPatternSequence;
	next.iExpectedPatternSequence =
		(numeric_limits<uint32_t>::max)() == boss.iPatternSequence ? 1u : boss.iPatternSequence + 1u;
	VALTAN_PATTERN_ID_TEST_STATE promoted{};
	promoted.ePhase = VALTAN_PATTERN_ID_TEST_PHASE::PENDING;
	promoted.iOwnerSessionId = next.iOwnerSessionId;
	promoted.iBossEntityId = next.iBossEntityId;
	promoted.iExpectedPatternSequence = next.iExpectedPatternSequence;
	promoted.iRequestSequence = next.iRequestSequence;
	promoted.iRoomTestEpoch = next.iRoomTestEpoch;
	promoted.strBossPlacementId = next.strBossPlacementId;
	promoted.strPatternId = next.strPatternId;
	promoted.PinnedDefinitionRevision = next.PinnedDefinitionRevision;
	promoted.bResetlessContinuation = true;
	boss.PendingPatternIds.push_back(next.strPatternId);
	boss.bAutomaticPatternSequenceTestOverride = true;
	boss.bAutomaticPatternSequenceTestHold = false;
	m_ValtanPatternIdTest = std::move(promoted);
	m_ValtanNextPattern.Clear_Reservation();
	Queue_ValtanPatternIdTestLifecycle(VALTAN_TEST_LIFECYCLE_STATE::PENDING);
}

// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CGameRoom::Prepare_ValtanPatternIdTestBeforeBrain(SERVER_WORLD_ENTITY& boss)
{
	if (boss.iNetEntityId != m_ValtanPatternIdTest.iBossEntityId ||
		boss.strPlacementId != m_ValtanPatternIdTest.strBossPlacementId || 0u == boss.iCurrentHp ||
		SERVER_ENTITY_ACTION::DEAD == boss.eAction)
	{
		return true;
	}

	if (VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == m_ValtanPatternIdTest.ePhase ||
		VALTAN_PATTERN_ID_TEST_PHASE::IDLE_HOLD == m_ValtanPatternIdTest.ePhase)
	{
		return false;
	}

	const bool exactActiveOccurrence = boss.iPatternSequence == m_ValtanPatternIdTest.iExpectedPatternSequence &&
									   boss.strPatternId == m_ValtanPatternIdTest.strPatternId &&
									   boss.PinnedDefinitionRevision == m_ValtanPatternIdTest.PinnedDefinitionRevision;
	const bool outcomeFollowupInFlight = Is_ValtanOutcomeFollowupInFlight(
		boss,
		m_ValtanPatternIdTest.iExpectedPatternSequence,
		m_ValtanPatternIdTest.PinnedDefinitionRevision);

	if (VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == m_ValtanPatternIdTest.ePhase && !exactActiveOccurrence &&
		!outcomeFollowupInFlight)
	{
		boss.bAutomaticPatternSequenceTestOverride = true;
		boss.bAutomaticPatternSequenceTestHold = true;
		Cancel_ValtanPatternIdTest("active test identity was discarded before the tick");
		return false;
	}

	if (VALTAN_PATTERN_ID_TEST_PHASE::PENDING != m_ValtanPatternIdTest.ePhase ||
		!m_ValtanPatternIdTest.bResetlessContinuation)
	{
		return true;
	}

	if (boss.iPatternSequence != m_ValtanPatternIdTest.iExpectedPatternSequence - 1u || !boss.strPatternId.empty() ||
		boss.PendingPatternIds.end() ==
			std::find(boss.PendingPatternIds.begin(), boss.PendingPatternIds.end(), m_ValtanPatternIdTest.strPatternId))
	{
		boss.bAutomaticPatternSequenceTestOverride = true;
		boss.bAutomaticPatternSequenceTestHold = true;
		Cancel_ValtanPatternIdTest("pending Next identity was discarded before the tick");
		return false;
	}

	// 판단 1. 승격한 뒤 BeginPattern 전에 마지막 대상이 사라질 수
	// 있다. 해당 대기 실행을 그대로 보관해 대상 부재로 중단되거나
	// 일반 Product 선택기가 그 자리를 차지하지 않게 한다.
	if (!Has_EngagedTestPlayer(boss))
	{
		boss.bAutomaticPatternSequenceTestOverride = true;
		boss.bAutomaticPatternSequenceTestHold = true;

		if (!m_ValtanPatternIdTest.bReportedWaitingForPlayer)
		{
			Queue_ValtanPatternIdTestLifecycle(LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER);
			m_ValtanPatternIdTest.bReportedWaitingForPlayer = true;
		}

		return false;
	}

	boss.bAutomaticPatternSequenceTestOverride = true;
	boss.bAutomaticPatternSequenceTestHold = false;
	m_ValtanPatternIdTest.bReportedWaitingForPlayer = false;

	return true;
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp)
bool CGameRoom::Refresh_ValtanPatternIdTestState()
{
	if (VALTAN_PATTERN_ID_TEST_PHASE::INACTIVE == m_ValtanPatternIdTest.ePhase)
	{
		return false;
	}

	auto boss = m_WorldEntities.begin();

	for (; boss != m_WorldEntities.end(); ++boss)
	{
		const SERVER_WORLD_ENTITY& entity = *boss;

		if (entity.iNetEntityId == m_ValtanPatternIdTest.iBossEntityId &&
			entity.strPlacementId == m_ValtanPatternIdTest.strBossPlacementId &&
			WORLD_BOOTSTRAP_KIND::BOSS == entity.eKind && "BOSS_VALTAN" == entity.strArchetypeId &&
			"ENCOUNTER_VALTAN" == entity.strEncounterId)
		{
			break;
		}
	}

	if (m_WorldEntities.end() == boss || 0u == boss->iCurrentHp || SERVER_ENTITY_ACTION::DEAD == boss->eAction)
	{
		Cancel_ValtanPatternIdTest("Valtan test boss became unavailable");
		return false;
	}

	if (VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == m_ValtanPatternIdTest.ePhase ||
		VALTAN_PATTERN_ID_TEST_PHASE::IDLE_HOLD == m_ValtanPatternIdTest.ePhase)
	{
		Try_PromoteValtanNextPattern(*boss);
		return Is_ValtanPatternIdTestRunning();
	}

	if (boss->bMechanicLedgerRequiresReset)
	{
		boss->bAutomaticPatternSequenceTestOverride = true;
		boss->bAutomaticPatternSequenceTestHold = true;
		Cancel_ValtanPatternIdTest("Valtan occurrence requires an authoritative reset");
		return false;
	}

	// 판단 1. 보스의 실제 순번과 패턴 ID가 예약과 일치했을 때만 대기에서 활성으로 바뀔 수 있다. 이름이 같아도 다른 실행 번호는 이 시험의 시작이 아니다.
	if (boss->iPatternSequence == m_ValtanPatternIdTest.iExpectedPatternSequence &&
		boss->strPatternId == m_ValtanPatternIdTest.strPatternId)
	{
		// 판단 1-1. 처음 활성화할 때 실제 보스가 사용하는 정의 revision을 예약의 고정 revision과 대조한다. 이미 진행 중인 실행을 다른 자료의 재생으로 승인하지 않는다.
		if (VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE != m_ValtanPatternIdTest.ePhase)
		{
			if (!boss->PinnedDefinitionRevision.Is_Valid() ||
				boss->PinnedDefinitionRevision != m_ValtanPatternIdTest.PinnedDefinitionRevision)
			{
				Cancel_ValtanPatternIdTest("Valtan test definition revision changed before start");
				return false;
			}

			m_ValtanPatternIdTest.ePhase = VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE;
			Queue_ValtanPatternIdTestLifecycle(LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE::ACTIVE);
		}

		return true;
	}

	if (VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == m_ValtanPatternIdTest.ePhase &&
		Is_ValtanOutcomeFollowupInFlight(
			*boss,
			m_ValtanPatternIdTest.iExpectedPatternSequence,
			m_ValtanPatternIdTest.PinnedDefinitionRevision))
	{
		return true;
	}

	if (VALTAN_PATTERN_ID_TEST_PHASE::PENDING == m_ValtanPatternIdTest.ePhase &&
		boss->iPatternSequence == m_ValtanPatternIdTest.iExpectedPatternSequence - 1u &&
		boss->PendingPatternIds.end() != std::find(
											 boss->PendingPatternIds.begin(),
											 boss->PendingPatternIds.end(),
											 m_ValtanPatternIdTest.strPatternId))
	{
		m_ValtanPatternIdTest.ePhase = VALTAN_PATTERN_ID_TEST_PHASE::PENDING;
		return true;
	}

	// 판단 2. 패턴 ID는 대상 부재, 사망, 서버의 폐기로도 비워진다. 이번
	// 틱의 월드·소품·피해 확정 뒤 FinishPattern이 해당
	// 실행에 발급한 완료 기록을 확인했을 때만 다음 패턴으로 넘어간다.
	if (VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == m_ValtanPatternIdTest.ePhase &&
		Has_ValtanOutcomeGroupCompleted(
			*boss,
			m_ValtanPatternIdTest.iExpectedPatternSequence,
			m_ValtanPatternIdTest.PinnedDefinitionRevision) &&
		!boss->bMechanicLedgerRequiresReset)
	{
		boss->iPatternFollowupDepth = 0u;
		boss->iPatternFollowupRootSequence = 0u;
		boss->bAutomaticPatternSequenceTestOverride = true;
		boss->bAutomaticPatternSequenceTestHold = true;
		Queue_ValtanPatternIdTestLifecycle(LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE::COMPLETED);
		m_ValtanPatternIdTest.ePhase = VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD;
		Try_PromoteValtanNextPattern(*boss);
		return Is_ValtanPatternIdTestRunning();
	}

	boss->bAutomaticPatternSequenceTestOverride = true;
	boss->bAutomaticPatternSequenceTestHold = true;
	Cancel_ValtanPatternIdTest("Valtan test occurrence aborted, discarded or replaced");

	return false;
}

// 주요 호출 · CGameRoom::Queue_ValtanNextPatternLifecycle, CGameRoom::Queue_ValtanPatternIdTestLifecycle
void CGameRoom::Queue_ValtanTestLifecycle(
	const SESSION_ID ownerSessionId,
	const uint32_t requestSequence,
	const uint32_t roomEpoch,
	const uint32_t patternSequence,
	const string& patternId,
	const LostArk::Shared::GameplayDataRevision& pinnedRevision,
	const LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE state,
	string reason)
{
	if (INVALID_SESSION_ID == ownerSessionId)
	{
		return;
	}

	LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE message{};
	message.iRequestSequence = requestSequence;
	message.iRoomTestEpoch = roomEpoch;
	message.iPatternSequence = patternSequence;
	message.strPatternId = patternId;
	message.eState = state;
	message.PinnedDefinitionRevision = pinnedRevision;
	message.strReason = std::move(reason);
	m_PendingValtanTestLifecycle.push_back({ownerSessionId, std::move(message)});
}

// 주요 호출 · CGameRoom::Adopt_ValtanLiveNextPattern, CGameRoom::Cancel_ValtanNextPatternReservation
void CGameRoom::Queue_ValtanNextPatternLifecycle(
	const VALTAN_NEXT_PATTERN_RESERVATION& reservation,
	const LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE state,
	string reason)
{
	Queue_ValtanTestLifecycle(
		reservation.iOwnerSessionId,
		reservation.iRequestSequence,
		reservation.iRoomTestEpoch,
		reservation.iExpectedPatternSequence,
		reservation.strPatternId,
		reservation.PinnedDefinitionRevision,
		state,
		std::move(reason));
}

// 주요 호출 · CGameRoom::Cancel_ValtanPatternIdTest, CGameRoom::Evaluate_ValtanNextPatternControl
void CGameRoom::Queue_ValtanPatternIdTestLifecycle(
	const LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE state, string reason)
{
	if (VALTAN_PATTERN_ID_TEST_PHASE::INACTIVE == m_ValtanPatternIdTest.ePhase ||
		INVALID_SESSION_ID == m_ValtanPatternIdTest.iOwnerSessionId || m_ValtanPatternIdTest.bAdoptedLivePredecessor)
	{
		return;
	}

	Queue_ValtanTestLifecycle(
		m_ValtanPatternIdTest.iOwnerSessionId,
		m_ValtanPatternIdTest.iRequestSequence,
		m_ValtanPatternIdTest.iRoomTestEpoch,
		m_ValtanPatternIdTest.iExpectedPatternSequence,
		m_ValtanPatternIdTest.strPatternId,
		m_ValtanPatternIdTest.PinnedDefinitionRevision,
		state,
		std::move(reason));

	const auto receipt = m_ValtanPatternIdTestSequenceBySessionId.find(m_ValtanPatternIdTest.iOwnerSessionId);

	if (m_ValtanPatternIdTestSequenceBySessionId.end() != receipt &&
		receipt->second.Request.iRequestSequence == m_ValtanPatternIdTest.iRequestSequence &&
		!m_PendingValtanTestLifecycle.empty())
	{
		receipt->second.LastLifecycle = m_PendingValtanTestLifecycle.back().Message;
	}
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp), CGameRoom::Handle_DespawnAllWorldEntities(GameRoom_Inventory.cpp)
bool CGameRoom::Flush_ValtanPatternIdTestLifecycle()
{
	auto pending = std::move(m_PendingValtanTestLifecycle);

	m_PendingValtanTestLifecycle.clear();

	for (const TARGETED_VALTAN_TEST_LIFECYCLE& targeted : pending)
	{
		const shared_ptr<CClientSession> session = Find_Session(targeted.iSessionId);

		if (nullptr == session)
		{
			continue;
		}

		CPacketWriter writer;

		// 판단 1. 수신자가 남아 있어도 생애주기 메시지를 직렬화할 수 없으면 이 목록의 처리를 실패로 끝낸다. 개별 전송 실패는 해당 연결에 종료를 요청한다.
		if (!Write_Message(writer, targeted.Message))
		{
			return false;
		}

		if (!session->Send_Frame(PACKET_TYPE::S2C_VALTAN_TEST_LIFECYCLE, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}

	return true;
}

// 주요 호출 · CGameRoom::Adopt_ValtanLiveNextPattern, CGameRoom::Resolve_ValtanPatternFlowSequence
bool CGameRoom::Is_ValtanPatternFlowRunning() const noexcept
{
	return VALTAN_PATTERN_FLOW_TEST_PHASE::INACTIVE != m_ValtanPatternFlowTest.ePhase;
}

// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
const LostArk::Server::BOSS_PATTERN_SEQUENCE_DEFINITION* CGameRoom::Resolve_ValtanPatternFlowSequence(
	const SERVER_WORLD_ENTITY& boss) const noexcept
{
	if (!Is_ValtanPatternFlowRunning() || boss.iNetEntityId != m_ValtanPatternFlowTest.iBossEntityId)
	{
		const auto& current = m_ValtanPatternIdTest;

		if (VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == current.ePhase && current.bAdoptedLivePredecessor &&
			current.AdoptedFlowSequence && boss.iNetEntityId == current.iBossEntityId)
		{
			return &*current.AdoptedFlowSequence;
		}

		return nullptr;
	}

	return &m_ValtanPatternFlowTest.Sequence;
}

NS_END
