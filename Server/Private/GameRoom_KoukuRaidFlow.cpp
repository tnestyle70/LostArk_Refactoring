// 쿠크 레이드의 제품 승인·참가자 준비·입장 연출·패턴 흐름·관문 전환과 종료 상태를 룸에서 진행한다.

#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "Network/PacketWriter.h"
#include "GameRoom_Internal.h"

using namespace LostArk::Shared;
using namespace GameRoomDetail;

NS_BEGIN(LostArk::Server)

void CGameRoom::Send_KoukuRaidState(
	const shared_ptr<CClientSession>& connection, const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& state)
{
	CPacketWriter writer;

	if (!Write_Message(writer, state) ||
		!connection->Send_Frame(PACKET_TYPE::S2C_KOUKUSAYDON_RAID_STATE, writer.Get_Buffer()))
	{
		connection->Request_Close();
	}
}

void CGameRoom::Reject_KoukuRaidRequest(
	const shared_ptr<CClientSession>& connection,
	LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& rejection,
	const char* reason)
{
	rejection.strReason = reason;

	if (rejection.strReason.size() > MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES)
	{
		auto cut = MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES;

		while (cut && (static_cast<unsigned char>(rejection.strReason[cut]) & 0xc0u) == 0x80u)
		{
			--cut;
		}

		rejection.strReason.resize(cut);
	}

	Send_KoukuRaidState(connection, rejection);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_KoukuRaidIntegration(ServerGameplayContractTests_KoukuRaid.cpp)
void CGameRoom::Handle_KoukuRaidRequest(const SESSION_ID sessionId, const C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request)
{
	const auto connection = Find_Session(sessionId);

	if (!connection || !m_PlayerIdBySessionId.contains(sessionId))
	{
		return;
	}

	S2C_KOUKUSAYDON_RAID_STATE rejection;
	rejection.eWorldId = request.eWorldId;
	rejection.iRequestSequence = request.iRequestSequence;
	rejection.strGateId = request.strStartGateId;
	rejection.ePhase = KOUKUSAYDON_RAID_PHASE::ABORTED;
	rejection.PinnedGameplayRevision = request.ExpectedGameplayRevision;
	rejection.iActionSourceRevision = request.iActionSourceRevision;
	rejection.iSequenceSourceRevision = request.iSequenceSourceRevision;
	rejection.iServerTick = m_iServerTick;

	CPacketWriter shape;

	// 판단 1. 쿠크 방 소속과 메시지 필드 조합을 서버에서 다시 확인한다. 잘못된 요청에는 실제 실행을 건드리기 전에 요청자에게 거절을 보낸다.
	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || !Write_Message(shape, request))
	{
		Reject_KoukuRaidRequest(connection, rejection, "Invalid raid request scope");
		return;
	}

	auto& run = m_KoukuRaid.Get_Run();
	const auto* previous = m_KoukuRaid.Find_Receipt(sessionId);

	// 판단 2. 요청 번호가 이전 번호와 겹치면 직렬화한 요청 모양까지 대조한다. 내용까지 같은 재전송만 이전 응답을 돌려받는다.
	if (previous && request.iRequestSequence <= previous->Request.iRequestSequence)
	{
		CPacketWriter old;

		if (Write_Message(old, previous->Request) && old.Get_Buffer() == shape.Get_Buffer())
		{
			auto state = previous->State;

			if (state.iRunEpoch && state.iRunEpoch == run.State.iRunEpoch)
			{
				state = run.State;
			}

			state.iServerTick = m_iServerTick;
			Send_KoukuRaidState(connection, state);
		}
		else
		{
			Reject_KoukuRaidRequest(connection, rejection, "Raid request sequence was reused or is stale");
		}

		return;
	}

	// 판단 3. 중단 명령은 현재 진행 중인 회차의 소유 세션이 보낸 요청이어야 한다. 옛 요청이 새 레이드 전체를 끝내지 못하게 한다.
	if (request.eOperation == KOUKUSAYDON_RAID_OPERATION::STOP)
	{
		if (!m_KoukuRaid.Is_Running() || sessionId != run.iOwnerSessionId ||
			request.iExpectedRunEpoch != run.State.iRunEpoch)
		{
			Reject_KoukuRaidRequest(connection, rejection, "STOP does not own the current raid epoch");
			return;
		}

		run.State.iRequestSequence = request.iRequestSequence;
		Stop_KoukuRaid("Complete Play stopped by its owner");
		m_KoukuRaid.Record_Response(sessionId, request, run.State);
		return;
	}

	// 판단 4. 준비 성공·실패는 모두 해당 레이드 회차의 준비 응답으로 확인한다. 잘못된 세션이나 회차의 준비 신호는 관문 시작으로 이어지지 않는다.
	if (request.eOperation == KOUKUSAYDON_RAID_OPERATION::READY ||
		request.eOperation == KOUKUSAYDON_RAID_OPERATION::FAILED)
	{
		string reason;

		if (!Apply_KoukuRaidReadiness(sessionId, request, reason))
		{
			Reject_KoukuRaidRequest(connection, rejection, reason.c_str());
			return;
		}

		m_KoukuRaid.Record_Response(sessionId, request, run.State);
		Send_KoukuRaidState(connection, run.State);
		return;
	}

	string reason;

	if (!Begin_KoukuRaidPreparation(sessionId, request, reason))
	{
		Reject_KoukuRaidRequest(connection, rejection, reason.c_str());
	}
}

// 호출 · CGameRoom::Update_KoukuRaidCombat
bool CGameRoom::Start_KoukuBingoSpecialPattern(const uint32_t tick)
{
	auto& run = m_KoukuRaid.Get_Run();
	const auto* gate = run.pCatalog ? m_KoukuRaid.Resolve_Gate("BINGO") : nullptr;
	const auto* patterns = gate ? run.pCatalog->Find_BossPatterns(gate->strEncounterId) : nullptr;

	// 판단 1. 실행이 참조하는 빙고 관문과 패턴 정의를 확보한 경우에만 특수 패턴을 선택한다. 다른 게시 세대의 특수 패턴을 끌어오지 않는다.
	if (!gate || !patterns || run.bBingoSpecialRunning)
	{
		return false;
	}

	// 현재 실행에 고정한 흐름이 지정한 special Parent만
	// 선택한다. 다른 저작 후보가 이 전투의 제어 순서를 바꾸지 못하게 한다.
	auto special = patterns->begin();

	for (; special != patterns->end(); ++special)
	{
		const auto& pattern = *special;

		if (pattern.strPatternId == gate->strBingoSpecialPatternId)
		{
			break;
		}
	}

	if (special == patterns->end() || special->strGateId != "BINGO" ||
		special->strTargetBossPlacementId != gate->strPrimaryBossPlacementId || !special->bFixedTimelineClock ||
		special->Stages.empty() || !special->strParentLoopStartOccurrenceId.empty())
	{
		m_strStatus = "Bingo flow's explicit detonation Parent is unavailable";
		return false;
	}

	C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request;

	if (!Build_KoukuRaidEntryRequest(*gate, run.State.iFlowEntryIndex, request))
	{
		return false;
	}

	request.eOperation = KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
	request.strBundleId.clear();
	request.strPatternId = special->strPatternId;
	request.Scope.strBossPlacementId = special->strTargetBossPlacementId;

	const auto published = m_pKoukuPublishedProductGeneration;

	m_pKoukuPublishedProductGeneration = run.pCatalog;
	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result;
	auto liveBoss = m_WorldEntities.begin();

	for (; liveBoss != m_WorldEntities.end(); ++liveBoss)
	{
		const auto& boss = *liveBoss;

		if (boss.strPlacementId == special->strTargetBossPlacementId &&
			boss.strArchetypeId == request.Scope.strBossArchetypeId)
		{
			break;
		}
	}

	if (liveBoss == m_WorldEntities.end() ||
		(!liveBoss->strPatternId.empty() && !Find_KoukuTestMember(liveBoss->iNetEntityId)))
	{
		m_pKoukuPublishedProductGeneration = published;
		m_strStatus = "Bingo special lost its currently owned target";
		return false;
	}

	// 중단을 수락했을 때 만들어질 정확한 상태를 액터 사본에
	// 구성해 검증한다. 모든 조건이 통과하기 전에는 재생 중인
	// 패턴, 몸체·Logic 소유자, 빙고 보드를 그대로 둔다.
	vector<SERVER_WORLD_ENTITY> stagedBosses{*liveBoss};

	m_KoukuSaydonBrain.Abort_Pattern(stagedBosses.front(), tick);

	auto verdict = Evaluate_KoukuSaydonPatternTest(run.iOwnerSessionId, request, result, false, &stagedBosses);

	if (verdict == KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED)
	{
		Clear_KoukuSaydonPatternTest(false, "Third bingo mark starts the authored detonation sequence");
		verdict = Evaluate_KoukuSaydonPatternTest(run.iOwnerSessionId, request, result, false);
	}

	m_pKoukuPublishedProductGeneration = published;

	if (verdict != KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED)
	{
		m_strStatus = result.strReason;
		return false;
	}

	run.iTestRequestSequence = request.iRequestSequence;
	run.iTestEpoch = result.iRoomTestEpoch;
	run.bEntryRunning = run.bBingoSpecialRunning = true;
	run.State.iServerTick = tick;
	Broadcast_KoukuRaidState();

	return true;
}

// 주요 호출 · CGameRoom::Apply_KoukuRaidReadiness, CGameRoom::Begin_KoukuRaidCinematic
void CGameRoom::Broadcast_KoukuRaidState()
{
	m_KoukuRaid.Get_Run().State.bPatternFlowPreview = m_KoukuRaid.Get_Run().FlowPreview.has_value();

	auto state = m_KoukuRaid.Get_Run().State;
	CPacketWriter writer;

	// 판단 1. 레이드 진행 상태를 직렬화할 수 없으면 동일 상태를 참가자에게 보낼 수 없다. 방송을 중단하고 방 상태에 원인을 남긴다.
	if (!Write_Message(writer, state))
	{
		m_strStatus = "Raid state serialization failed";
		return;
	}

	for (const auto& [id, player] : m_Players)
	{
		if (const auto session = Find_Session(player.iSessionId);
			session && !session->Send_Frame(PACKET_TYPE::S2C_KOUKUSAYDON_RAID_STATE, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}

	m_KoukuRaid.Refresh_OwnerResponse(state);
}

bool CGameRoom::Has_MissingRaidPlayer(vector<LostArk::Shared::PLAYER_ID>& entries)
{
	for (const auto& id : entries)
	{
		if (!m_Players.contains(id))
		{
			return true;
		}
	}

	return false;
}

// 룸 worker는 틱 시작의 phase 하나만 진행한다. 이 단계가 연 다음 phase는 다음 틱에서 소비한다.
// 호출 · CGameRoom::Update_BossesAndSupport(GameRoom_FixedTick.cpp)
void CGameRoom::Update_KoukuRaid(const uint32_t tick)
{
	if (!m_KoukuRaid.Is_Running())
	{
		return;
	}

	KOUKU_RAID_RUN& run = m_KoukuRaid.Get_Run();

	// 판단 1. 준비할 때 확정한 소유 세션이나 참가자가 사라졌으면 같은 멤버로 레이드를 지속할 수 없다. 방이 현재 실행을 중지한다.
	if (!m_PlayerIdBySessionId.contains(run.iOwnerSessionId) || Has_MissingRaidPlayer(run.PlayerIds))
	{
		Stop_KoukuRaid("A raid participant left the room");
		return;
	}

	if (run.State.PinnedGameplayRevision != m_GameplayCatalog.Get_ActiveRevision())
	{
		Stop_KoukuRaid("Global gameplay generation changed");
		return;
	}

	const auto* gate = m_KoukuRaid.Resolve_Gate(run.State.strGateId);

	if (!gate)
	{
		Stop_KoukuRaid("Pinned gate disappeared");
		return;
	}

	switch (run.State.ePhase)
	{
	case KOUKUSAYDON_RAID_PHASE::PREPARING:
		Update_KoukuRaidPreparation(run, tick);
		break;
	case KOUKUSAYDON_RAID_PHASE::CINEMATIC:
		Update_KoukuRaidCinematic(run, *gate, tick);
		break;
	case KOUKUSAYDON_RAID_PHASE::WAIT_GATE:
	case KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY:
		Update_KoukuRaidGateWait(run, *gate, tick);
		break;
	case KOUKUSAYDON_RAID_PHASE::COMBAT:
	case KOUKUSAYDON_RAID_PHASE::WAIT_MINIGAME:
		Update_KoukuRaidCombat(run, *gate, tick);
		break;
	default:
		break;
	}
}

// 준비 기한과 참가자별 응답을 확인한 뒤 입장 연출 또는 선택한 전투로 넘긴다.
// 호출 · CGameRoom::Update_KoukuRaid
void CGameRoom::Update_KoukuRaidPreparation(KOUKU_RAID_RUN& run, const uint32_t tick)
{
	if (Has_ReachedServerTick(tick, run.State.iEndTick))
	{
		Stop_KoukuRaid("Raid preparation deadline expired");
		return;
	}

	if (run.State.iReadyMask == (1u << run.PlayerIds.size()) - 1u)
	{
		for (const auto id : run.PlayerIds)
		{
			const auto& player = m_Players.at(id);

			if (!m_GameplayCatalog.Find_Player(player.eCharacterClass))
			{
				Stop_KoukuRaid("A participant profile became unavailable while preparing");
				return;
			}

			if (!run.bClearedBossPreparation && !run.bGateVoteEntry &&
				(!player.iCurrentHp || player.iMarioStage || player.TriggerMove.isActive))
			{
				Stop_KoukuRaid("A participant became unavailable while preparing");
				return;
			}
		}

		m_pKoukuPublishedProductGeneration = run.pCatalog;

		// 판단 1. 완료 보스의 준비가 남은 경우 이번 틱에 한 번만 처리하고 표시를 비운다. 빙고 관문의 보드 정리도 이 전환과 함께 맞춘다.
		if (run.bClearedBossPreparation)
		{
			run.bClearedBossPreparation = false;

			if (run.State.strGateId == "BINGO")
			{
				Stop_KoukuBingoDuration(true);

				if (!Begin_KoukuRaidCinematic("BINGO", true, Add_ServerTicksSkippingReservedZero(tick, 1u)))
				{
					Stop_KoukuRaid("Bingo ending Sequence failed after preparation");
				}

				return;
			}

			run.State.ePhase = KOUKUSAYDON_RAID_PHASE::WAIT_GATE;
			run.State.strSequencePatternId.clear();
			run.State.iStartTick = run.iGate3ClearTick;
			run.State.iEndTick = Add_ServerTicksSkippingReservedZero(
				run.iGate3ClearTick,
				CKoukuSaydonLogicRuntime::Ticks_FromMs(KOUKU_GATE3_CLEAR_HOLD_MS));
			run.State.iServerTick = tick;
			Broadcast_KoukuRaidState();
		}
		else
		{
			if (run.bGateVoteEntry)
			{
				// 판단 1-1. 준비 중에는 이전 시연을 유지한다. 모든 참가자가 다음 연출의
				// 리소스를 준비한 뒤에만 이전 재생이 소유한 상태를 정리한다.
				if (m_KoukuSaydonPatternTest.iRoomTestEpoch)
				{
					Clear_KoukuSaydonPatternTest(false, "Gate vote preparation completed");
				}

				Stop_KoukuBingoDuration(true);
				Reset_CardMaze();
				m_KoukuMario.Set_NextEntryStage(1u);
			}

			// 현재 Flow의 최초 입장만 연출을 생략한다. 전투 입장의 검증·이동·spawn은
			// 기존 Server consumer가 소유하며 이후 관문의 정상 Sequence 전환은 그대로 둔다.
			const bool patternsOnly = run.FlowPreview.has_value();
			bool admitted;

			if (patternsOnly)
			{
				admitted = Enter_KoukuRaidCombat(Resolve_CurrentKoukuGate(), tick);
			}
			else if (run.Request.strStartGateId == "BINGO" && !run.bGateVoteEntry)
			{
				admitted = Enter_KoukuRaidCombat(4u, tick);
			}
			else
			{
				admitted = Begin_KoukuRaidCinematic(
					run.Request.strStartGateId,
					false,
					Add_ServerTicksSkippingReservedZero(tick, 1u));
			}

			if (!admitted)
			{
				Stop_KoukuRaid(
					patternsOnly ? "Pattern Flow combat admission failed: " + m_strStatus
								 : "Sequence admission failed after preparation");
			}
			else if (run.bGateVoteEntry && run.State.strGateId != "BINGO")
			{
				// 재시작·다음 관문에 전원이 동의하면, 리소스 검증을 통과한
				// 뒤 기존 레이드와 같은 범위로 참가자 상태를 초기화한다.
				Reset_KoukuGateParticipants(run);
			}
		}
	}

	Broadcast_KoukuRaidStateIfDue(tick);
}

// 이번 틱에 도착할 참가자를 모두 검증한 뒤 위치를 반영하고 연출 종료를 한 번 처리한다.
// 호출 · CGameRoom::Update_KoukuRaid
void CGameRoom::Update_KoukuRaidCinematic(
	KOUKU_RAID_RUN& run, const KOUKU_RAID_GATE_DEFINITION& gate, const uint32_t tick)
{
	vector<pair<PLAYER_ID, SERVER_NAV_POINT>> arrivals;
	vector<string> completedArrivals;

	for (const auto& arrival : gate.Arrivals)
	{
		// 판단 1. 현재 입장·클리어 연출에 해당하고 아직 처리하지 않은 도착만 실행한다. 같은 occurrence의 이동을 다음 틱에 다시 적용하지 않는다.
		if (arrival.bClear != run.bClearCinematic || run.CompletedArrivals.contains(arrival.strOccurrenceId) ||
			!Has_ReachedServerTick(
				tick,
				Add_ServerTicksSkippingReservedZero(
					run.State.iStartTick,
					CKoukuSaydonLogicRuntime::Ticks_FromMs(arrival.iStartMs))))
		{
			continue;
		}

		// 판단 2. 도착 연출에 지정된 슬롯이 실제 참가자 명단 안에 있을 때만 해당 ID를 이동시킨다. 명단보다 큰 슬롯 번호로 다른 플레이어를 선택하지 않는다.
		if (arrival.iSlot < run.PlayerIds.size())
		{
			const auto id = run.PlayerIds[arrival.iSlot];
			const auto& player = m_Players.at(id);
			SERVER_NAV_POINT ground;
			C2S_DEBUG_TELEPORT_TO_POSITION request;
			request.eWorldId = m_eWorldId;
			request.fPositionX = arrival.Position[0];
			request.fPositionY = arrival.Position[1];
			request.fPositionZ = arrival.Position[2];

			if (Validate_DebugTeleportDestination(player, request, ground) != DEBUG_TELEPORT_RESULT::ACCEPTED)
			{
				Stop_KoukuRaid("Authored Sequence player arrival was rejected");
				return;
			}

			arrivals.emplace_back(id, ground);
		}

		completedArrivals.push_back(arrival.strOccurrenceId);
	}

	for (const auto& [id, ground] : arrivals)
	{
		auto& player = m_Players.at(id);

		Reset_PlayerForDebugTeleport(player);
		player.fPositionX = ground.x;
		player.fPositionY = ground.y;
		player.fPositionZ = ground.z;
	}

	for (const auto& arrival : arrivals)
	{
		Guide_AnchorArrived(m_Players.at(arrival.first));
	}

	run.CompletedArrivals.insert(completedArrivals.begin(), completedArrivals.end());

	// 판단 3. 연출 종료 틱에 도달한 뒤에만 다음 상태를 고른다. 빙고 클리어와 3관문 진입 대기는 각기 다른 후속 상태를 갖는다.
	if (Has_ReachedServerTick(tick, run.State.iEndTick))
	{
		// 판단 3-1. 빙고 클리어 시네마틱이 끝나면 전투로 되돌리지 않고 관문 대기로 전환해 끝난 시퀀스 ID와 실행 시각을 정리한다.
		if (run.bClearCinematic && run.State.strGateId == "BINGO")
		{
			run.State.ePhase = KOUKUSAYDON_RAID_PHASE::WAIT_GATE;
			run.State.strSequencePatternId.clear();
			run.State.iStartTick = tick;
			run.State.iEndTick = 0u;
			run.State.iServerTick = tick;
			m_GateProgress.iCurrentGate = 4u;
			m_GateProgress.iClearedMask |= static_cast<uint8_t>(1u << 3u);
			Broadcast_KoukuRaidState();
			Broadcast_GateProgressState(false, GATE_PROGRESS_VOTE_RESULT::NONE);
			Broadcast_RaidMvpResult(4u);
		}
		else if (!run.bClearCinematic && run.State.strGateId == "BINGO")
		{
			if (!Enter_KoukuRaidCombat(4u, tick))
			{
				Stop_KoukuRaid("Encore combat entry failed: " + m_strStatus);
			}
		}
		else if (run.bClearCinematic)
		{
			if (!Begin_KoukuRaidCinematic("GATE3", false, Add_ServerTicksSkippingReservedZero(tick, 1u)))
			{
				Stop_KoukuRaid("Gate 3 Sequence failed");
			}
		}
		else if (run.State.strGateId == "GATE3" && run.bGate3CombatEntered)
		{
			if (!Enter_KoukuRaidCombat(3u, tick))
			{
				Stop_KoukuRaid("Gate 3 restart entry failed: " + m_strStatus);
			}
		}
		// 판단 3-1-1. 3관문 연출 완료 후에는 전용 입장을 기다리는 상태로 보낸다. 연출이 끝났다는 신호만으로 3관문 전투를 즉시 여는 경우와 구분한다.
		else if (run.State.strGateId == "GATE3")
		{
			run.State.ePhase = KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY;
			run.State.strSequencePatternId.clear();
			run.State.iStartTick = tick;
			run.State.iEndTick = 0u;
			run.State.iServerTick = tick;
			run.bEntryRunning = false;
			m_GateProgress.iCurrentGate = 3u;
			m_GateProgress.iClearedMask &= static_cast<uint8_t>(~(1u << 2u));
			Broadcast_KoukuRaidState();
			Broadcast_GateProgressState(false, GATE_PROGRESS_VOTE_RESULT::NONE);
		}
		else if (!Start_KoukuRaidCombat(tick))
		{
			Stop_KoukuRaid("Gate combat admission failed: " + m_strStatus);
		}
	}

	Broadcast_KoukuRaidStateIfDue(tick);
}

// 입장 대기는 외부 승인으로 풀린다. 관문 대기의 시간 경계에서만 빙고 입장·종료 연출을 시작한다.
// 호출 · CGameRoom::Update_KoukuRaid
void CGameRoom::Update_KoukuRaidGateWait(
	KOUKU_RAID_RUN& run, const KOUKU_RAID_GATE_DEFINITION& gate, const uint32_t tick)
{
	if (run.State.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE && run.State.strGateId == "GATE3" && run.State.iEndTick &&
		Has_ReachedServerTick(tick, run.State.iEndTick))
	{
		if (!Begin_KoukuRaidCinematic("BINGO", false, tick))
		{
			Stop_KoukuRaid("Encore intro Sequence failed");
		}

		return;
	}

	// 판단 1. 사망을 보고한 보스 순회가 끝난 뒤 정리를 진행한다.
	if (run.State.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE && run.State.strGateId == "BINGO" &&
		!run.bClearCinematic && !gate.strClearPatternId.empty())
	{
		Stop_KoukuBingoDuration(true);

		if (!Begin_KoukuRaidCinematic("BINGO", true, Add_ServerTicksSkippingReservedZero(tick, 1u)))
		{
			Stop_KoukuRaid("Bingo ending Sequence failed");
		}
	}

	// 다른 관문은 클리어 후 기존 입장 투표에서 전원이 동의할 때까지 기다린다.
	Broadcast_KoukuRaidStateIfDue(tick);
}

bool CGameRoom::Is_ActiveRaidPlayer(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& pair)
{
	const auto& player = pair.second;

	// P28은 망원경이 역할을 배정하고 HUNTING을 시작하기 전에 미로 진입을
	// 확정한다. 구역 소유권은 복귀 이동이 끝나거나 플레이어가 사망해야 해제한다.
	return player.Is_Human() && (player.eCardMazeRole != CARD_MAZE_ROLE::NONE ||
								 (player.iCurrentHp && player.eAction != PLAYER_ACTION_STATE::DEAD &&
								  player.eKoukuAreaHudMode == KOUKU_HUD_MODE::MAZE));
}

bool CGameRoom::Has_HealthBarLoop(const KOUKU_RAID_FLOW_GROUP& group)
{
	return group.RepeatUntilHealthBars.has_value();
}

// 현재 보스와 미니게임 상태를 읽고, 같은 실행의 완료 응답과 HP 조건을 확인한 뒤 다음 entry를 고른다.
// 호출 · CGameRoom::Update_KoukuRaid
void CGameRoom::Update_KoukuRaidCombat(KOUKU_RAID_RUN& run, const KOUKU_RAID_GATE_DEFINITION& gate, const uint32_t tick)
{
	auto primary = m_WorldEntities.begin();

	for (; primary != m_WorldEntities.end(); ++primary)
	{
		const auto& boss = *primary;

		if (boss.iNetEntityId == run.iPrimaryBossId)
		{
			break;
		}
	}

	if (primary == m_WorldEntities.end())
	{
		Stop_KoukuRaid("Gate boss was removed without a death event");
		return;
	}

	if (run.State.strGateId == "BINGO" && !m_KoukuBingo.Duration.iOwnerId)
	{
		const BOSS_PATTERN_MECHANIC_TRIGGER* board = nullptr;
		string status;

		for (const auto& entry : gate.Entries)
		{
			if (entry.bBundle)
			{
				continue;
			}

			const auto* pattern =
				CKoukuSaydonBrain::Find_AnimationOnlyPattern(*run.pCatalog, entry.strTargetId, status);

			if (!pattern)
			{
				continue;
			}

			auto found = pattern->MechanicTriggers.begin();

			for (; found != pattern->MechanicTriggers.end(); ++found)
			{
				const auto& trigger = *found;

				if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_BOARD)
				{
					break;
				}
			}

			if (found != pattern->MechanicTriggers.end())
			{
				board = &*found;
				break;
			}
		}

		if (board && !board->BingoHammerHalfExtentsM)
		{
			Stop_KoukuRaid("Pinned Bingo flow has no authored board geometry");
			return;
		}

		// 판단 1. 비활성 저작 행은 게시 결과에서 빠질 수 있다. 선택 사항인
		// 보드 제어가 꺼져 있어도 일반 패턴 흐름은 실행할 수 있다.
		if (board)
		{
			Begin_KoukuBingoDuration(*primary, *board, tick);
		}
	}

	if (run.State.strGateId == "BINGO" && m_KoukuBingo.Duration.bSpecialPatternPending && !run.bBingoSpecialRunning)
	{
		if (!Start_KoukuBingoSpecialPattern(tick))
		{
			Stop_KoukuRaid("Bingo detonation sequence rejected: " + m_strStatus);
			return;
		}

		m_KoukuBingo.Duration.bSpecialPatternPending = false;
	}

	const bool mazeActive = m_KoukuCardMaze.Board.Get_Phase() != CKoukuCardMazeRuntime::PHASE::INACTIVE ||
							std::any_of(m_Players.begin(), m_Players.end(), Is_ActiveRaidPlayer);
	const auto desired = mazeActive ? KOUKUSAYDON_RAID_PHASE::WAIT_MINIGAME : KOUKUSAYDON_RAID_PHASE::COMBAT;

	if (run.State.ePhase != desired)
	{
		run.State.ePhase = desired;
		run.State.iServerTick = tick;
		Broadcast_KoukuRaidState();
	}

	if (run.bEntryRunning && m_KoukuSaydonPatternTest.ePhase == KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)
	{
		const auto receipt = m_KoukuSaydonPatternTestReceiptBySessionId.find(run.iOwnerSessionId);

		if (receipt == m_KoukuSaydonPatternTestReceiptBySessionId.end() || !receipt->second.LastLifecycle ||
			receipt->second.LastLifecycle->iRoomTestEpoch != run.iTestEpoch ||
			receipt->second.LastLifecycle->eState != KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::COMPLETED)
		{
			// Keep the concrete runtime failure visible after abort cleanup;
			// 중단 후에도 마리오 자식 패턴이 종료된 구체적인 실패 사유를 보존해 단순한 액터 소멸과 구별한다.
			const auto detail = receipt != m_KoukuSaydonPatternTestReceiptBySessionId.end() &&
										receipt->second.LastLifecycle &&
										!receipt->second.LastLifecycle->strReason.empty()
									? receipt->second.LastLifecycle->strReason
									: m_strStatus;

			Stop_KoukuRaid("Flow " + run.State.strFlowEntryId + " aborted: " + detail);
			return;
		}

		run.bEntryRunning = false;

		// 중간에 끼워 넣은 특수 패턴이 끝나면, 중단했던 일반 항목의 고정
		// 정의로 그 항목을 다시 재생한다. 원래의 다음 항목 전환 조건을 유지한다.
		if (run.bBingoSpecialRunning)
		{
			run.bBingoSpecialRunning = false;
			run.iNextEntryTick = Add_ServerTicksSkippingReservedZero(tick, 1u);
			run.State.iServerTick = tick;
			Broadcast_KoukuRaidState();
			return;
		}

		run.iNextEntryTick = Add_ServerTicksSkippingReservedZero(
			tick,
			CKoukuSaydonLogicRuntime::Ticks_FromMs(gate.Entries[run.State.iFlowEntryIndex].iWaitAfterMs));
		run.State.iFlowEntryIndex = gate.Resolve_NextCompletedEntry(
			run.State.iFlowEntryIndex,
			primary->iCurrentHp,
			primary->iMaximumHp,
			primary->iMaximumHealthBars);

		// 판단 2. 현재 흐름 순번이 목록 끝에 닿으면 반복 시작점이 있는지 확인한다. 마지막 뒤의 존재하지 않는 패턴을 인덱싱하지 않는다.
		if (run.State.iFlowEntryIndex == gate.Entries.size())
		{

			// 판단 2-1. 반복 시작점은 저장된 entry ID로 다시 찾는다. 저작 시 항목의 배열 위치가 바뀌어도 원래 지정한 구간으로 돌아간다.
			if (!gate.strLoopStartEntryId.empty())
			{
				auto loopStart = gate.Entries.begin();

				for (; loopStart != gate.Entries.end(); ++loopStart)
				{
					const auto& entry = *loopStart;

					if (entry.strEntryId == gate.strLoopStartEntryId)
					{
						break;
					}
				}

				if (loopStart == gate.Entries.end())
				{
					Stop_KoukuRaid("Published flow loop start is missing");
					return;
				}

				run.State.iFlowEntryIndex = static_cast<uint32_t>(loopStart - gate.Entries.begin());
			}
			else if (
				(run.State.strGateId == "BINGO" || run.State.strGateId == "GATE1") &&
				std::none_of(gate.EntryGroups.begin(), gate.EntryGroups.end(), Has_HealthBarLoop))
			{
				run.State.iFlowEntryIndex = 0u;
			}
		}
	}

	if (!run.bEntryRunning && !mazeActive && run.State.iFlowEntryIndex < gate.Entries.size() &&
		Has_ReachedServerTick(tick, run.iNextEntryTick) && !Start_KoukuRaidEntry(tick))
	{
		Stop_KoukuRaid("Next flow entry rejected: " + m_strStatus);
	}

	Broadcast_KoukuRaidStateIfDue(tick);
}

// 관문 승인과 직업 프로필 검증이 끝난 동일 참가자만 초기화한다. 빙고 직접 진입은 기존 전투 상태를 유지한다.
// 호출 · CGameRoom::Advance_KoukuRaidGate, CGameRoom::Update_KoukuRaidPreparation
void CGameRoom::Reset_KoukuGateParticipants(const KOUKU_RAID_RUN& run)
{
	for (const auto id : run.PlayerIds)
	{
		auto& player = m_Players.at(id);
		const auto* profile = m_GameplayCatalog.Find_Player(player.eCharacterClass);
		player.Clear_KoukuInteractionState();
		Reset_PlayerForDebugTeleport(player);
		player.iCurrentHp = player.iMaximumHp;
		player.iCurrentResource = player.iMaximumResource;
		player.iResourceAccumulator = 0u;
		CPlayerSkillSystem::Reset_Gauges(player, m_GameplayCatalog);
		player.iCurrentMadness = 0u;
		player.dMadnessRemainder = 0.;
		player.eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
		player.eStance = profile->eDefaultStance;
		player.CooldownEndTickBySkillId.clear();
	}
}

// 정상적으로 끝난 phase 틱은 30틱마다 현재 상태를 다시 보낸다. 종료·별도 인계로 반환한 틱은 제외한다.
// 주요 호출 · CGameRoom::Update_KoukuRaidCinematic, CGameRoom::Update_KoukuRaidCombat
void CGameRoom::Broadcast_KoukuRaidStateIfDue(const uint32_t tick)
{
	if (tick % 30u != 0u || !m_KoukuRaid.Is_Running())
	{
		return;
	}

	m_KoukuRaid.Get_Run().State.iServerTick = tick;
	Broadcast_KoukuRaidState();
}

// 호출 · CGameRoom::Commit_KoukuMechanicTriggers(GameRoom_KoukuMechanics.cpp), CGameRoom::Despawn_FinishedWorldEntities(GameRoom_WorldEntitySimulation.cpp)
void CGameRoom::Notify_KoukuRaidBossDeath(const SERVER_WORLD_ENTITY& boss, const uint32_t tick)
{
	// 판단 1. 기존 F1 경로는 레이드 실행 세대 없이 3관문이나 빙고 보스를 만들 수 있다. 각각
	// 앙코르 또는 최종 종료 연출을 시작하기 전에 실행에 고정할 리소스를 같은 기준으로 검증한다.
	if (!m_KoukuRaid.Is_Running() && m_eWorldId == WORLD_ID::KOUKUSAYDON_ARENA &&
		(boss.strPlacementId == "boss.koukusaydon.g3.saydon" ||
		 boss.strPlacementId == "boss.koukusaydon.bingo.saydon") &&
		(boss.iCurrentHp == 0u || boss.eAction == SERVER_ENTITY_ACTION::DEAD) && !m_Players.empty())
	{
		auto product = m_GameplayCatalog.Get_ActiveGeneration();

		if (m_pKoukuPublishedProductGeneration &&
			m_pKoukuPublishedProductGeneration->Has_SameNonKoukuGameplay(m_GameplayCatalog.Active()))
		{
			product = m_pKoukuPublishedProductGeneration;
		}

		const bool bingoEnding = boss.strPlacementId == "boss.koukusaydon.bingo.saydon";
		const string gateId = bingoEnding ? "BINGO" : "GATE3";
		const auto* gate = product ? product->Find_KoukuRaidGate(gateId) : nullptr;
		const auto* bingo = product ? product->Find_KoukuRaidGate("BINGO") : nullptr;
		const auto* placement = Find_Placement(boss.strPlacementId);
		const auto owner = m_PlayerIdBySessionId.contains(m_KoukuSaydonPatternTest.iOwnerSessionId)
							   ? m_KoukuSaydonPatternTest.iOwnerSessionId
							   : m_Players.begin()->second.iSessionId;
		const auto sequence = m_KoukuRaid.Last_RequestSequence(owner) + 1u;

		// 판단 1-1. 보스 사망으로 다음 빙고 연출을 준비하려면 대상 관문·배치·시퀀스·패턴 설정이 함께 맞아야 한다. 죽었다는 사건 하나만으로 잘못된 관문을 연출하지 않는다.
		if (gate && bingo && !(bingoEnding ? bingo->strClearPatternId : bingo->strIntroPatternId).empty() &&
			placement && sequence && gate->strPrimaryBossPlacementId == boss.strPlacementId &&
			placement->strArchetypeId == boss.strArchetypeId)
		{
			C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST request;
			request.eWorldId = m_eWorldId;
			request.eOperation = KOUKUSAYDON_RAID_OPERATION::START;
			request.iRequestSequence = sequence;
			request.strStartGateId = gateId;
			request.ExpectedGameplayRevision = m_GameplayCatalog.Get_ActiveRevision();
			request.iActionSourceRevision = CKoukuSaydonBrain::Resolve_ProductSourceRevision(*product);
			request.iSequenceSourceRevision = gate->iSequenceRevision;
			string reason;

			// 판단 1-1-1. 다음 레이드 준비가 성공한 뒤에만 현재 보스 ID와 전환 이력을 새 실행에 넘긴다. 실패한 후보에 기존 실행의 소유 상태를 넘기지 않는다.
			if (Begin_KoukuRaidPreparation(owner, request, reason, true))
			{
				auto& prepared = m_KoukuRaid.Get_Run();
				prepared.iPrimaryBossId = boss.iNetEntityId;

				if (!bingoEnding)
				{
					prepared.iGate3ClearTick = tick;
					prepared.bGate3CombatEntered = true;
				}

				if (m_GateProgress.iProposalId)
				{
					Close_GateProgressVote(GATE_PROGRESS_VOTE_RESULT::CANCELLED);
				}

				if (m_KoukuSaydonPatternTest.iRoomTestEpoch)
				{
					Clear_KoukuSaydonPatternTest(
						false,
						bingoEnding ? "Bingo defeated; preparing ending" : "Gate 3 defeated; preparing Encore");
				}

				if (!bingoEnding)
				{
					m_GateProgress.iCurrentGate = 3u;
					m_GateProgress.iClearedMask |= 4u;
					Broadcast_GateProgressState(false, GATE_PROGRESS_VOTE_RESULT::NONE);
				}

				return;
			}

			m_strStatus =
				(bingoEnding ? "Bingo ending admission failed: " : "Gate 3 Encore admission failed: ") + reason;
		}
	}

	auto& run = m_KoukuRaid.Get_Run();

	if (!m_KoukuRaid.Is_Running() ||
		(run.State.ePhase != KOUKUSAYDON_RAID_PHASE::COMBAT &&
		 run.State.ePhase != KOUKUSAYDON_RAID_PHASE::WAIT_MINIGAME) ||
		boss.iNetEntityId != run.iPrimaryBossId || (boss.iCurrentHp && boss.eAction != SERVER_ENTITY_ACTION::DEAD))
	{
		return;
	}

	run.State.ePhase = KOUKUSAYDON_RAID_PHASE::WAIT_GATE;
	run.State.iStartTick = tick;
	run.State.iEndTick = 0u;
	run.State.iServerTick = tick;
	run.bEntryRunning = false;

	if (m_KoukuSaydonPatternTest.iRoomTestEpoch != 0u)
	{
		Clear_KoukuSaydonPatternTest(false, "Gate boss defeated");
	}

	const auto* gate = m_KoukuRaid.Resolve_Gate(run.State.strGateId);
	const int index = gate ? Gate_IndexOfPlacement(gate->strPrimaryBossPlacementId) : -1;
	const auto* bingo = m_KoukuRaid.Resolve_Gate("BINGO");
	const bool pendingEncore = run.State.strGateId == "GATE3" && bingo && !bingo->strIntroPatternId.empty();

	// 판단 2. 가짜 클리어 연출의 진행 시각은 레이드가 결정한다. Client UI나 플레이어 투표가 이 시각을 앞당길 수 없다.
	if (pendingEncore)
	{
		run.State.iEndTick = Add_ServerTicksSkippingReservedZero(
			tick,
			CKoukuSaydonLogicRuntime::Ticks_FromMs(KOUKU_GATE3_CLEAR_HOLD_MS));
	}

	const bool pendingEncoreEnding = gate && run.State.strGateId == "BINGO" && !gate->strClearPatternId.empty();

	if (index >= 0 && !pendingEncoreEnding)
	{
		m_GateProgress.iCurrentGate = static_cast<uint8_t>(index + 1);
		m_GateProgress.iClearedMask |= static_cast<uint8_t>(1u << index);
		Broadcast_GateProgressState(false, GATE_PROGRESS_VOTE_RESULT::NONE);

		if (!pendingEncore)
		{
			Broadcast_RaidMvpResult(static_cast<uint8_t>(index + 1));
		}
	}

	Broadcast_KoukuRaidState();
}

// 주요 호출 · CGameRoom::Apply_KoukuRaidReadiness, CGameRoom::Handle_KoukuRaidRequest
void CGameRoom::Stop_KoukuRaid(string reason, const bool completed)
{
	// 판단 1. 실행 세대가 없는 방에는 중지하거나 완료시킬 쿠크 레이드가 없다. 종료 방송과 현재 실행 정리를 반복하지 않는다.
	if (!m_KoukuRaid.Get_Run().State.iRunEpoch)
	{
		return;
	}

	const bool preparing = m_KoukuRaid.Get_Run().State.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING;

	m_KoukuRaid.Get_Run().FlowPreview.reset();
	m_KoukuRaid.Get_Run().Request.FlowPreview.reset();
	m_KoukuRaid.Get_Run().State.bPatternFlowPreview = false;
	m_KoukuRaid.Get_Run().State.ePhase = completed ? KOUKUSAYDON_RAID_PHASE::COMPLETE : KOUKUSAYDON_RAID_PHASE::ABORTED;

	if (reason.size() > MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES)
	{
		auto cut = MAX_KOUKUSAYDON_PATTERN_TEST_REASON_BYTES;

		while (cut && (static_cast<unsigned char>(reason[cut]) & 0xc0u) == 0x80u)
		{
			--cut;
		}

		reason.resize(cut);
	}

	m_KoukuRaid.Get_Run().State.strReason = std::move(reason);
	m_KoukuRaid.Get_Run().State.iServerTick = m_iServerTick;

	if (m_GateProgress.iProposalId && m_GateProgress.iRaidEpoch == m_KoukuRaid.Get_Run().State.iRunEpoch)
	{
		Close_GateProgressVote(GATE_PROGRESS_VOTE_RESULT::CANCELLED);
	}

	if (preparing)
	{
		if (!m_KoukuRaid.Get_Run().strEntryTriggerSequenceId.empty())
		{
			m_ServerTriggerSystem.Reset_SequenceActivation(m_KoukuRaid.Get_Run().strEntryTriggerSequenceId);
		}

		Broadcast_KoukuRaidState();
		return;
	}

	if (m_KoukuSaydonPatternTest.iRoomTestEpoch != 0u)
	{
		Clear_KoukuSaydonPatternTest(false, "Raid stopped");
	}

	Stop_KoukuBingoDuration(true);
	Reset_CardMaze();
	(void)Despawn_KoukuSaydonArenaDebugEntities(true);

	for (auto& [id, player] : m_Players)
	{
		player.Clear_KoukuInteractionState();
		player.Clear_MarioControl();
	}

	if (m_KoukuRaid.Get_Run().PriorTestRequest && m_KoukuRaid.Get_Run().PriorTestResult)
	{
		auto& previous = m_KoukuSaydonPatternTestReceiptBySessionId[m_KoukuRaid.Get_Run().iOwnerSessionId];
		previous.Request = *m_KoukuRaid.Get_Run().PriorTestRequest;
		previous.Result = *m_KoukuRaid.Get_Run().PriorTestResult;
		previous.LastLifecycle = m_KoukuRaid.Get_Run().PriorTestLifecycle;
	}
	else
	{
		m_KoukuSaydonPatternTestReceiptBySessionId.erase(m_KoukuRaid.Get_Run().iOwnerSessionId);
	}

	m_KoukuRaid.Get_Run().bEntryRunning = false;
	Broadcast_KoukuRaidState();
}

bool CGameRoom::Is_RaidPlayerDefeated(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry)
{
	const auto& player = entry.second;

	return !player.iCurrentHp || player.iMarioStage || player.TriggerMove.isActive;
}

bool CGameRoom::Has_InvalidLoopThreshold(
	const vector<KOUKU_RAID_FLOW_GROUP>& entries, const BOSS_RUNTIME_PROFILE*& primaryProfile)
{
	for (const auto& group : entries)
	{
		if (group.RepeatUntilHealthBars && *group.RepeatUntilHealthBars > primaryProfile->iMaximumHealthBars)
		{
			return true;
		}
	}

	return false;
}

bool CGameRoom::Is_PendingArrival(const KOUKU_RAID_ARRIVAL& arrival)
{
	return !arrival.bClear;
}

// 주요 호출 · CGameRoom::Handle_KoukuRaidRequest, CGameRoom::Notify_KoukuRaidBossDeath
bool CGameRoom::Begin_KoukuRaidPreparation(
	const SESSION_ID sessionId,
	const C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request,
	string& reason,
	const bool clearedGateBoss,
	const bool gateVoteEntry)
{
	reason.clear();
	CPacketWriter validation;

	if (!Write_Message(validation, request))
	{
		reason = "Invalid raid request shape";
		return false;
	}

	if (request.eOperation != KOUKUSAYDON_RAID_OPERATION::START || m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA ||
		!m_PlayerIdBySessionId.contains(sessionId))
	{
		reason = "Invalid raid START owner or scope";
		return false;
	}

	const auto votedGate = m_GateProgress.eKind == GATE_PROGRESS_KIND::RESTART
							   ? (std::max<uint8_t>)(m_GateProgress.iCurrentGate, 1u)
							   : m_GateProgress.iCurrentGate + 1u;
	const string votedGateId = votedGate == 4u ? "BINGO" : "GATE" + std::to_string(votedGate);

	// 판단 1. 투표에서 시작할 관문이 결정됐다면 요청의 시작 관문과 실제 제안이 일치해야 한다. 참가자가 승인하지 않은 관문으로 전투를 열지 않는다.
	if (gateVoteEntry &&
		(request.strStartGateId != votedGateId || !m_GateProgress.iProposalId ||
		 m_GateProgress.iProposerId != m_PlayerIdBySessionId.at(sessionId) ||
		 (m_GateProgress.eKind != GATE_PROGRESS_KIND::ADVANCE && m_GateProgress.eKind != GATE_PROGRESS_KIND::RESTART) ||
		 m_GateProgress.Voters.empty() || m_GateProgress.Accepted.size() != m_GateProgress.Voters.size()))
	{
		reason = "Gate entry requires its matching unanimous vote";
		return false;
	}

	if (m_KoukuRaid.Is_Running() ||
		(!clearedGateBoss && !gateVoteEntry &&
		 (m_GateProgress.iProposalId || m_KoukuSaydonPatternTest.ePhase != KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE)) ||
		(clearedGateBoss && request.strStartGateId != "GATE3" && request.strStartGateId != "BINGO"))
	{
		reason = "A raid or pattern run already owns this room";
		return false;
	}

	// 동료의 이동이 끝난 뒤 입장을 다시 시도할 수 있다. 전원이 준비되기
	// 전에는 제품 데이터·액터 전체 검사와 실행 세대 확정에 들어가지 않는다.

	if (!clearedGateBoss && !gateVoteEntry && std::any_of(m_Players.begin(), m_Players.end(), Is_RaidPlayerDefeated))
	{
		reason = "All room participants must be alive and outside a transfer";
		return false;
	}

	auto product = m_GameplayCatalog.Get_ActiveGeneration();

	if (m_pKoukuPublishedProductGeneration &&
		m_pKoukuPublishedProductGeneration->Has_SameNonKoukuGameplay(m_GameplayCatalog.Active()))
	{
		product = m_pKoukuPublishedProductGeneration;
	}

	// 판단 2. 현재 게임 데이터 리비전이 요청의 기준과 달라졌으면 고정할 후보가 다르다. 모든 참여자를 준비시키기 전에 같은 게시 세대를 요구한다.
	if (!product || request.ExpectedGameplayRevision != m_GameplayCatalog.Get_ActiveRevision())
	{
		reason = "Gameplay generation changed; reload before Complete Play";
		return false;
	}

	const auto currentSource = CKoukuSaydonBrain::Resolve_ProductSourceRevision(*product);
	const auto* currentGate = product->Find_KoukuRaidGate(request.strStartGateId);

	// 판단 3. 클라이언트가 제시한 액션·시퀀스 revision과 제품 자료가 다르면 재로딩이 필요한지 본다. 수치 저장 중에는 서로 다른 세대의 자료를 섞어 진행하지 않는다.
	if (request.iActionSourceRevision != currentSource || !currentGate ||
		currentGate->iSequenceRevision != request.iSequenceSourceRevision)
	{
		if (!m_StagedNumericEntries.empty())
		{
			reason = "Balance numbers are being saved; retry Product reload after the numeric result";
			return false;
		}

		auto candidate = std::make_shared<CGameplayCatalog>();

		if (!candidate->Load_PublishedKoukuProduct(m_GameplayCatalog.Active()))
		{
			reason = "Published raid Product load failed: " + candidate->Get_Status();
			return false;
		}

		if (!candidate->Has_SameNonKoukuGameplay(m_GameplayCatalog.Active()))
		{
			reason =
				"Published raid Product differs from the active gameplay baseline; restart Server to apply balance changes";
			return false;
		}

		const auto publishedSource = CKoukuSaydonBrain::Resolve_ProductSourceRevision(*candidate);

		if (publishedSource != request.iActionSourceRevision)
		{
			reason = "Published raid Action revision mismatch: requested " +
					 std::to_string(request.iActionSourceRevision) + ", published " + std::to_string(publishedSource) +
					 ". Wait for Publish to finish, then retry Complete Play.";
			return false;
		}

		if (request.iActionSourceRevision < currentSource)
		{
			reason = "Raid Action revision cannot go backwards: requested " +
					 std::to_string(request.iActionSourceRevision) + ", current " + std::to_string(currentSource);
			return false;
		}

		product = std::move(candidate);
	}

	optional<KOUKU_RAID_GATE_DEFINITION> flowPreview;

	// 판단 4. 실행별 흐름 미리보기가 들어온 때만 그 항목들을 검증해 이번 레이드에 사용한다. 일반 입장은 게시된 관문 흐름을 따른다.
	if (request.FlowPreview)
	{
		KOUKU_RAID_GATE_DEFINITION candidate;

		if (!product->Build_KoukuRaidFlowPreview(request.strStartGateId, *request.FlowPreview, candidate, reason))
		{
			return false;
		}

		flowPreview = std::move(candidate);
	}

	for (const auto* gateId : {"GATE1", "GATE2", "GATE3", "BINGO"})
	{
		if (request.strStartGateId == "BINGO" ? string(gateId) != "BINGO"
											  : (string(gateId) != "BINGO" && string(gateId) < request.strStartGateId))
		{
			continue;
		}

		const auto* gate =
			flowPreview && flowPreview->strGateId == gateId ? &*flowPreview : product->Find_KoukuRaidGate(gateId);

		if (!gate && string(gateId) == "BINGO" && request.strStartGateId != "BINGO")
		{
			continue;
		}

		if (!gate || gate->Entries.empty() || !Find_Placement(gate->strPrimaryBossPlacementId))
		{
			reason = "Published raid flow or primary boss placement is missing for " + string(gateId);
			return false;
		}

		if (gate->iSequenceRevision != request.iSequenceSourceRevision)
		{
			reason = "Published raid Sequence revision mismatch for " + string(gateId) + ": requested " +
					 std::to_string(request.iSequenceSourceRevision) + ", published " +
					 std::to_string(gate->iSequenceRevision);
			return false;
		}

		const auto* primaryProfile =
			product->Find_Boss(Find_Placement(gate->strPrimaryBossPlacementId)->strArchetypeId);

		if (!primaryProfile || Has_InvalidLoopThreshold(gate->EntryGroups, primaryProfile))
		{
			reason = "Published HP repeat exceeds the primary boss health bars";
			return false;
		}

		if (gate->strGateId != "BINGO" &&
			std::count_if(gate->Arrivals.begin(), gate->Arrivals.end(), Is_PendingArrival) != 4)
		{
			reason = "Published gate intro must define all four room arrival slots";
			return false;
		}

		for (const auto& arrival : gate->Arrivals)
		{
			SERVER_NAV_POINT floor;

			if (!m_ServerNavigation.Is_PointWalkableExact(arrival.Position[0], arrival.Position[2]) ||
				!m_ServerNavigation.Sample_Position(arrival.Position[0], arrival.Position[2], floor) ||
				std::abs(floor.y - arrival.Position[1]) > .25f)
			{
				reason = "Published Sequence arrival is outside the Server navigation floor";
				return false;
			}
		}

		for (const auto& entry : gate->Entries)
		{
			vector<string> patterns;

			// 판단 5. 실행 항목이 묶음이면 묶음을 펼쳐 실제 멤버가 참조하는 패턴을 준비한다. 묶음 ID 자체를 개별 보스 패턴 ID로 해석하지 않는다.
			if (entry.bBundle)
			{
				const auto* bundle = product->Find_BossPatternBundle(entry.strTargetId);

				if (bundle)
				{
					for (const auto& member : bundle->Members)
					{
						patterns.push_back(member.strPatternId);
					}
				}
			}
			else
			{
				patterns.push_back(entry.strTargetId);
			}

			if (patterns.empty())
			{
				reason = "Published flow has an empty bundle";
				return false;
			}

			for (const auto& id : patterns)
			{
				string status;
				const auto* definition = CKoukuSaydonBrain::Find_AnimationOnlyPattern(*product, id, status);
				const auto* placement = definition ? Find_Placement(definition->strTargetBossPlacementId) : nullptr;
				SERVER_WORLD_ENTITY candidate;

				if (!definition || !placement || !Build_WorldEntity(*placement, m_iNextNetEntityId, candidate))
				{
					reason = "Flow actor or pattern preflight failed";
					return false;
				}
			}
		}
	}

	if (!m_KoukuRaid.Get_NextEpoch() || Count_HumanPlayers() == 0u || Count_HumanPlayers() > 4u)
	{
		reason = "Complete Play requires one to four room participants and an available epoch";
		return false;
	}

	KOUKU_RAID_RUN staged;
	staged.iOwnerSessionId = sessionId;
	staged.Request = request;
	staged.pCatalog = product;
	staged.State.eWorldId = m_eWorldId;
	staged.FlowPreview = std::move(flowPreview);
	staged.State.bPatternFlowPreview = staged.FlowPreview.has_value();
	staged.State.iRequestSequence = request.iRequestSequence;
	staged.State.strGateId = request.strStartGateId;
	staged.State.PinnedGameplayRevision = request.ExpectedGameplayRevision;
	staged.State.iActionSourceRevision = request.iActionSourceRevision;
	staged.State.iSequenceSourceRevision = request.iSequenceSourceRevision;
	staged.State.strReason.clear();
	staged.State.iRunEpoch = m_KoukuRaid.Get_NextEpoch();
	staged.State.iOwnerPlayerId = m_PlayerIdBySessionId.at(sessionId);

	for (const auto& [id, player] : m_Players)
	{
		if (player.Is_Human())
		{
			staged.PlayerIds.push_back(id);
		}
	}

	const auto receipt = m_KoukuSaydonPatternTestReceiptBySessionId.find(sessionId);

	if (receipt != m_KoukuSaydonPatternTestReceiptBySessionId.end())
	{
		staged.PriorTestRequest = receipt->second.Request;
		staged.PriorTestResult = receipt->second.Result;
		staged.PriorTestLifecycle = receipt->second.LastLifecycle;
	}

	staged.bClearedBossPreparation = clearedGateBoss;
	staged.bGateVoteEntry = gateVoteEntry;
	m_KoukuRaid.Commit_PreparedRun(std::move(staged));

	const auto* gate = m_KoukuRaid.Resolve_Gate(request.strStartGateId);
	auto& state = m_KoukuRaid.Get_Run().State;
	state.ePhase = KOUKUSAYDON_RAID_PHASE::PREPARING;
	state.strSequenceCompositionId = gate->strSequenceCompositionId;
	// PREPARING의 Sequence ID는 기존 wire의 준비 메타데이터다. 실제 연출은
	// CINEMATIC phase만 시작하므로 Flow Preview도 이 ID와 revision 계약을 보존한다.
	state.strSequencePatternId =
		clearedGateBoss && request.strStartGateId == "BINGO"
			? gate->strClearPatternId
			: (request.strStartGateId == "BINGO" && !gateVoteEntry ? "" : gate->strIntroPatternId);
	state.ParticipantPlayerIds = m_KoukuRaid.Get_Run().PlayerIds;

	// F1의 Complete Play와 일반 월드 입장은 Debug·Release 모두 같은 기한 안에 리소스 준비를 확인한다.
	constexpr uint32_t preparationTicks = 20u * 60u * 30u;
	state.iStartTick = 0u;
	state.iEndTick = Add_ServerTicksSkippingReservedZero(m_iServerTick, preparationTicks);
	state.iServerTick = m_iServerTick;
	m_KoukuRaid.Record_Response(sessionId, request, state);
	Broadcast_KoukuRaidState();

	return true;
}

// 호출 · CGameRoom::Handle_KoukuRaidRequest
bool CGameRoom::Apply_KoukuRaidReadiness(
	const SESSION_ID sessionId, const C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request, string& reason)
{
	reason.clear();
	auto& run = m_KoukuRaid.Get_Run();
	const auto player = m_PlayerIdBySessionId.find(sessionId);

	// 판단 1. 준비 확인은 현재 방과 요청한 실행 세대에 속해야 한다. 이전 레이드의 늦은 ACK가 새 레이드의 준비 인원에 합산되지 않게 한다.
	if (player == m_PlayerIdBySessionId.end() || request.eWorldId != m_eWorldId ||
		request.iExpectedRunEpoch != run.State.iRunEpoch || !request.iExpectedRunEpoch ||
		request.ExpectedGameplayRevision != run.State.PinnedGameplayRevision ||
		request.iActionSourceRevision != run.State.iActionSourceRevision ||
		request.iSequenceSourceRevision != run.State.iSequenceSourceRevision ||
		request.strStartGateId != run.Request.strStartGateId)
	{
		reason = "Raid preparation ACK has a stale epoch or revision";
		return false;
	}

	const auto member = std::find(run.PlayerIds.begin(), run.PlayerIds.end(), player->second);

	if (member == run.PlayerIds.end())
	{
		reason = "Late joins cannot acknowledge a pinned raid roster";
		return false;
	}

	const auto bit = static_cast<uint8_t>(1u << std::distance(run.PlayerIds.begin(), member));

	if (request.eOperation == KOUKUSAYDON_RAID_OPERATION::READY && (run.State.iReadyMask & bit))
	{
		return true;
	}

	if (run.State.ePhase != KOUKUSAYDON_RAID_PHASE::PREPARING)
	{
		reason = "This raid no longer accepts preparation ACKs";
		return false;
	}

	if (Has_ReachedServerTick(m_iServerTick, run.State.iEndTick))
	{
		Stop_KoukuRaid("Raid preparation deadline expired");
		reason = "Raid preparation timed out";
		return false;
	}

	if (request.eOperation == KOUKUSAYDON_RAID_OPERATION::FAILED)
	{
		Stop_KoukuRaid("Player " + std::to_string(player->second) + " preparation failed: " + request.strReason);
		return true;
	}

	if (request.eOperation != KOUKUSAYDON_RAID_OPERATION::READY)
	{
		reason = "Invalid preparation operation";
		return false;
	}

	run.State.iReadyMask |= bit;
	// 고정 틱이 관문 상태를 교체하기 직전에 참가 명단을 다시 검증한다.
	run.State.iServerTick = m_iServerTick;
	Broadcast_KoukuRaidState();

	return true;
}

// 주요 호출 · CGameRoom::Advance_KoukuRaidGate, CGameRoom::Update_KoukuRaidCinematic
bool CGameRoom::Begin_KoukuRaidCinematic(const string& gateId, const bool clear, const uint32_t tick)
{
	const auto* gate = m_KoukuRaid.Resolve_Gate(gateId);

	// 판단 1. 관문이 지정한 입장 또는 클리어 패턴을 찾아야 연출을 시작할 수 있다. 해당 패턴 ID가 비었으면 반대 시점의 연출로 대체하지 않는다.
	if (!gate || (clear ? gate->strClearPatternId.empty() : gate->strIntroPatternId.empty()))
	{
		return false;
	}

	// 착지 지점이 막힌 플레이어의 갈고리 상태를 다음 연출 초기화가 지우면 안 된다.
	// 모든 해제 위치를 먼저 준비한 뒤 플레이어·소유자·관문 상태를 바꾼다.
	vector<pair<PLAYER_ID, SERVER_PLAYER>> landedHooks;

	for (const auto& [id, player] : m_Players)
	{
		if (!player.iCurrentHp || player.eAction != PLAYER_ACTION_STATE::GRABBED ||
			player.eAttachmentSlot != PLAYER_ATTACHMENT_SLOT::WORLD_HOOK_TIP)
		{
			continue;
		}

		auto landed = player;

		if (!Release_PlayerAttachment(landed, player.iAttachmentOwnerNetEntityId, 0.f, 0u, false, 0u, tick))
		{
			return false;
		}

		landedHooks.emplace_back(id, std::move(landed));
	}

	for (auto& [id, landed] : landedHooks)
	{
		m_Players.at(id) = std::move(landed);
	}

	if (!Despawn_KoukuSaydonArenaDebugEntities(true))
	{
		return false;
	}

	auto& run = m_KoukuRaid.Get_Run();
	run.bClearCinematic = clear;
	run.CompletedArrivals.clear();
	run.iPrimaryBossId = INVALID_NET_ENTITY_ID;
	run.bEntryRunning = false;
	run.iNextEntryTick = 0u;
	run.State.strGateId = gateId;
	run.State.ePhase = KOUKUSAYDON_RAID_PHASE::CINEMATIC;
	run.State.strSequenceCompositionId = gate->strSequenceCompositionId;
	run.State.strSequencePatternId = clear ? gate->strClearPatternId : gate->strIntroPatternId;
	run.State.iSequenceSourceRevision = gate->iSequenceRevision;
	run.State.iStartTick = tick;
	run.State.iEndTick = Add_ServerTicksSkippingReservedZero(
		tick,
		CKoukuSaydonLogicRuntime::Ticks_FromMs(clear ? gate->iClearDurationMs : gate->iIntroDurationMs));
	run.State.iServerTick = m_iServerTick;
	run.State.iFlowEntryIndex = 0u;
	run.State.strFlowEntryId.clear();

	for (auto& [id, player] : m_Players)
	{
		Reset_PlayerForDebugTeleport(player);
		// 새 관문 연출을 시작할 때는 이전 관문에서 머리 위에 남겨 둔 카드를 종료한다.
		player.Clear_KoukuAssignedCard();
	}

	Broadcast_KoukuRaidState();

	return true;
}

// 호출 · CGameRoom::Advance_Gate(GameRoom_GateProgress.cpp)
bool CGameRoom::Advance_KoukuRaidGate(const uint8_t nextGate, const bool restart)
{
	auto& run = m_KoukuRaid.Get_Run();

	if (!m_KoukuRaid.Is_Running() || !run.pCatalog || run.State.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING ||
		run.State.ePhase == KOUKUSAYDON_RAID_PHASE::CINEMATIC)
	{
		return false;
	}

	if (run.State.strGateId == "GATE3" && run.State.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE && run.State.iEndTick)
	{
		return false;
	}

	const auto current = m_GateProgress.iCurrentGate;

	if (!current || (restart ? nextGate != current
							 : (run.State.ePhase != KOUKUSAYDON_RAID_PHASE::WAIT_GATE || nextGate != current + 1u)))
	{
		return false;
	}

	const string target = nextGate == 4u ? "BINGO" : "GATE" + std::to_string(nextGate);
	const auto* targetGate = m_KoukuRaid.Resolve_Gate(target);

	if (!targetGate || run.PlayerIds.empty())
	{
		return false;
	}

	if (run.State.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY)
	{
		return restart && nextGate == 3u && Enter_KoukuRaidCombat(nextGate, m_iServerTick);
	}

	for (const auto id : run.PlayerIds)
	{
		const auto player = m_Players.find(id);

		if (player == m_Players.end() || !m_GameplayCatalog.Find_Player(player->second.eCharacterClass))
		{
			return false;
		}
	}

	if (nextGate == 4u)
	{
		return Enter_KoukuRaidCombat(4u, m_iServerTick);
	}

	// 판단 1. 기존 전원 찬성 투표가 승인한 초기화 범위에는 사망한 참가자의 부활도 포함된다.
	if (m_KoukuSaydonPatternTest.iRoomTestEpoch != 0u)
	{
		Clear_KoukuSaydonPatternTest(false, restart ? "Gate restart approved" : "Next gate approved");
	}

	Stop_KoukuBingoDuration(true);
	Reset_CardMaze();

	// 다음 관문의 입장 연출이 전환을 맡으므로 여기서 2관문 클리어 무비를 다시 재생하지 않는다.
	if (!Begin_KoukuRaidCinematic(target, false, Add_ServerTicksSkippingReservedZero(m_iServerTick, 1u)))
	{
		return false;
	}

	m_KoukuMario.Set_NextEntryStage(1u);
	Reset_KoukuGateParticipants(run);

	return true;
}

// 호출 · CGameRoom::Update_KoukuRaidCinematic, CGameRoom::Enter_KoukuRaidCombat(GameRoom_GateProgress.cpp)
bool CGameRoom::Start_KoukuRaidCombat(const uint32_t tick, const string& preflightGateId)
{
	auto& run = m_KoukuRaid.Get_Run();
	const auto* gate = run.pCatalog
						   ? m_KoukuRaid.Resolve_Gate(preflightGateId.empty() ? run.State.strGateId : preflightGateId)
						   : nullptr;

	if (!gate)
	{
		return false;
	}

	set<string> placements{gate->strPrimaryBossPlacementId};

	for (const auto& entry : gate->Entries)
	{
		// 판단 1. 관문 항목이 번들이면 번들 안의 멤버 패턴들도 모두 준비돼야 한다. 첫 패턴 하나로 전투 전체 준비를 통과시키지 않는다.
		if (entry.bBundle)
		{
			const auto* bundle = run.pCatalog->Find_BossPatternBundle(entry.strTargetId);

			if (!bundle)
			{
				return false;
			}

			for (const auto& member : bundle->Members)
			{
				placements.insert(member.strTargetBossPlacementId);
			}
		}
		else
		{
			string status;
			const auto* pattern =
				CKoukuSaydonBrain::Find_AnimationOnlyPattern(*run.pCatalog, entry.strTargetId, status);

			if (!pattern)
			{
				return false;
			}

			placements.insert(pattern->strTargetBossPlacementId);
		}
	}

	vector<SERVER_WORLD_ENTITY> staged;
	auto nextId = m_iNextNetEntityId;
	auto primaryBossId = INVALID_NET_ENTITY_ID;

	for (const auto& placementId : placements)
	{
		const auto* placement = Find_Placement(placementId);
		SERVER_WORLD_ENTITY boss;

		if (!placement || !nextId || !Build_WorldEntity(*placement, nextId++, boss))
		{
			return false;
		}

		if (placementId == gate->strPrimaryBossPlacementId)
		{
			primaryBossId = boss.iNetEntityId;
		}

		staged.push_back(std::move(boss));
	}

	C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request;

	if (!Build_KoukuRaidEntryRequest(*gate, 0u, request))
	{
		return false;
	}

	const auto published = m_pKoukuPublishedProductGeneration;

	m_pKoukuPublishedProductGeneration = run.pCatalog;
	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result;
	const auto verdict = Evaluate_KoukuSaydonPatternTest(run.iOwnerSessionId, request, result, false, &staged);

	m_pKoukuPublishedProductGeneration = published;

	if (verdict != KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED)
	{
		m_strStatus = result.strReason;
		return false;
	}

	if (!preflightGateId.empty())
	{
		return true;
	}

	run.iPrimaryBossId = primaryBossId;

	for (auto& entity : staged)
	{
		m_WorldEntities.push_back(std::move(entity));
		Broadcast_WorldEntitySpawned(m_WorldEntities.back());

		for (auto& [id, player] : m_Players)
		{
			Apply_KoukuGateEntryCard(player, m_WorldEntities.back());
		}
	}

	Note_GatePlacementRaised(gate->strPrimaryBossPlacementId);
	m_iNextNetEntityId = nextId;
	run.State.ePhase = KOUKUSAYDON_RAID_PHASE::COMBAT;
	run.State.strSequencePatternId.clear();
	run.State.iStartTick = tick;
	run.State.iEndTick = 0u;
	run.State.iFlowEntryIndex = 0u;
	run.State.iServerTick = tick;
	// 모든 관문에서 보스를 같은 대기 상태로 생성한다. 첫 패턴은 위에서 진입
	// 가능 여부만 확인하며 공통 입장 지연이 끝나야 재생 시계를 시작한다.
	run.bEntryRunning = false;
	run.bBingoSpecialRunning = false;
	run.State.strFlowEntryId.clear();
	run.iNextEntryTick =
		Add_ServerTicksSkippingReservedZero(tick, CKoukuSaydonLogicRuntime::Ticks_FromMs(KOUKU_GATE_ENTRY_IDLE_MS));
	Broadcast_KoukuRaidState();

	return true;
}

// 주요 호출 · CGameRoom::Start_KoukuBingoSpecialPattern, CGameRoom::Start_KoukuRaidCombat
bool CGameRoom::Build_KoukuRaidEntryRequest(
	const KOUKU_RAID_GATE_DEFINITION& gate,
	const uint32_t entryIndex,
	C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& request)
{
	const auto& run = m_KoukuRaid.Get_Run();

	// 판단 1. 고정한 카탈로그와 현재 관문의 해당 흐름 항목이 있어야 다음 실행 요청을 만들 수 있다. 끝난 흐름 뒤의 인덱스는 읽지 않는다.
	if (!run.pCatalog || entryIndex >= gate.Entries.size())
	{
		return false;
	}

	const auto& entry = gate.Entries[entryIndex];
	const auto old = m_KoukuSaydonPatternTestReceiptBySessionId.find(run.iOwnerSessionId);
	const auto prior =
		old == m_KoukuSaydonPatternTestReceiptBySessionId.end() ? 0u : old->second.Request.iRequestSequence;

	if (prior == UINT32_MAX)
	{
		m_strStatus = "Raid test request sequence is exhausted.";
		return false;
	}

	request = {};
	request.iRequestSequence = prior + 1u;
	request.eOperation = entry.bBundle ? KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_BUNDLE
									   : KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED;
	request.Scope.eWorldId = m_eWorldId;
	request.Scope.strEncounterId = gate.strEncounterId;
	request.Scope.strGateId = gate.strGateId;
	request.Scope.ExpectedGameplayRevision = run.State.PinnedGameplayRevision;
	request.Scope.iExpectedSourceRevision = run.State.iActionSourceRevision;
	string placementId;

	if (entry.bBundle)
	{
		request.strBundleId = entry.strTargetId;

		const auto* bundle = run.pCatalog->Find_BossPatternBundle(entry.strTargetId);

		if (!bundle || bundle->Members.empty())
		{
			return false;
		}

		placementId = bundle->Members.front().strTargetBossPlacementId;
	}
	else
	{
		request.strPatternId = entry.strTargetId;
		string status;
		const auto* pattern = CKoukuSaydonBrain::Find_AnimationOnlyPattern(*run.pCatalog, entry.strTargetId, status);

		if (!pattern)
		{
			return false;
		}

		placementId = pattern->strTargetBossPlacementId;
	}

	const auto* placement = Find_Placement(placementId);

	if (!placement)
	{
		return false;
	}

	request.Scope.strBossPlacementId = placementId;
	request.Scope.strBossArchetypeId = placement->strArchetypeId;

	return true;
}

// 호출 · CGameRoom::Update_KoukuRaidCombat
bool CGameRoom::Start_KoukuRaidEntry(const uint32_t tick)
{
	auto& run = m_KoukuRaid.Get_Run();
	const auto* gate = m_KoukuRaid.Resolve_Gate(run.State.strGateId);

	// 판단 1. 관문 실행 인덱스가 마지막 항목을 넘었으면 이번에 시작할 항목이 없다. 배열 밖을 읽지 않고 전환을 마친다.
	if (!gate || run.State.iFlowEntryIndex >= gate->Entries.size())
	{
		return true;
	}

	auto primary = m_WorldEntities.begin();

	for (; primary != m_WorldEntities.end(); ++primary)
	{
		const auto& boss = *primary;

		if (boss.iNetEntityId == run.iPrimaryBossId)
		{
			break;
		}
	}

	if (primary == m_WorldEntities.end())
	{
		m_strStatus = "Flow primary boss is missing";
		return false;
	}

	run.State.iFlowEntryIndex = gate->Resolve_ReadyEntry(
		run.State.iFlowEntryIndex,
		primary->iCurrentHp,
		primary->iMaximumHp,
		primary->iMaximumHealthBars);

	if (run.State.iFlowEntryIndex >= gate->Entries.size())
	{
		return true;
	}

	const auto& entry = gate->Entries[run.State.iFlowEntryIndex];

	if (run.State.strGateId == "BINGO" && !entry.bBundle)
	{
		string status;
		const auto* control = CKoukuSaydonBrain::Find_AnimationOnlyPattern(*run.pCatalog, entry.strTargetId, status);
		uint64_t stageMs = 0u;

		if (control)
		{
			for (const auto& stage : control->Stages)
			{
				stageMs += stage.iDurationMs;
			}
		}

		if (control && control->MechanicTriggers.size() == 1u && control->MechanicTriggers.front().bBingoControlOnly &&
			(std::max)(stageMs, uint64_t(control->iTimelineDurationMs)) > 34u)
		{
			// 게시자가 빈 제어 패턴임을 명시한 경우, 긴 빙고 판정
			// 구간은 이미 전투 시계에서 진행되므로 보스를 대기시키지 않는다. 기존
			// 34 ms 도입부는 원래의 진입과 종료 처리를 그대로 따른다.
			run.State.strFlowEntryId = entry.strEntryId;
			run.State.iFlowEntryIndex = gate->Resolve_NextCompletedEntry(
				run.State.iFlowEntryIndex,
				primary->iCurrentHp,
				primary->iMaximumHp,
				primary->iMaximumHealthBars);

			// 판단 2. 관문 흐름의 마지막을 넘어갈 때 반복 시작 ID를 찾아 다음 실행 위치를 결정한다. 무조건 0번부터 다시 재생하지 않는다.
			if (run.State.iFlowEntryIndex == gate->Entries.size())
			{
				auto loop = gate->Entries.begin();

				for (; loop != gate->Entries.end(); ++loop)
				{
					const auto& row = *loop;

					if (row.strEntryId == gate->strLoopStartEntryId)
					{
						break;
					}
				}

				run.State.iFlowEntryIndex =
					loop == gate->Entries.end() ? 0u : static_cast<uint32_t>(loop - gate->Entries.begin());
			}

			run.iNextEntryTick = Add_ServerTicksSkippingReservedZero(
				tick,
				CKoukuSaydonLogicRuntime::Ticks_FromMs(34u + entry.iWaitAfterMs));
			run.State.iServerTick = tick;
			Broadcast_KoukuRaidState();
			return true;
		}
	}

	C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request;

	if (!Build_KoukuRaidEntryRequest(*gate, run.State.iFlowEntryIndex, request))
	{
		return false;
	}

	const auto published = m_pKoukuPublishedProductGeneration;

	m_pKoukuPublishedProductGeneration = run.pCatalog;
	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result;

	const bool continueLoop = (run.State.strGateId == "GATE1" || !gate->strLoopStartEntryId.empty() ||
							   std::any_of(gate->EntryGroups.begin(), gate->EntryGroups.end(), Has_HealthBarLoop)) &&
							  run.iTestEpoch != 0u && m_KoukuSaydonPatternTest.iRoomTestEpoch == run.iTestEpoch &&
							  m_KoukuSaydonPatternTest.Request.Scope.strGateId == run.State.strGateId;
	const auto verdict = Evaluate_KoukuSaydonPatternTest(
		run.iOwnerSessionId,
		request,
		result,
		(run.State.iFlowEntryIndex > 0u || run.State.strGateId == "BINGO" || continueLoop) && run.iTestEpoch != 0u);

	m_pKoukuPublishedProductGeneration = published;

	if (verdict != KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED)
	{
		m_strStatus = result.strReason;
		return false;
	}

	run.iTestRequestSequence = request.iRequestSequence;
	run.iTestEpoch = result.iRoomTestEpoch;
	run.bEntryRunning = true;
	run.State.strFlowEntryId = gate->Entries[run.State.iFlowEntryIndex].strEntryId;
	run.State.iServerTick = tick;
	Broadcast_KoukuRaidState();

	return true;
}

NS_END
