// 레이드 참가자 집결·관문 진행 투표·보스 진입과 사망 후 전환을 처리하고, 기여도·MVP·관문 상태를 복제한다.

#include "GameRoom.h"
#include "Server_Defines.h"
#include "GameRoom_Internal.h"
#include "ClientSession.h"
#include "KoukuSaydonBrain.h"
#include "Gameplay/KoukuArenaReadyAreas.h"
#include "Network/PacketMessages.h"
#include "Network/PacketWriter.h"

/* 쿠크 아레나의 관문 표는 F1 버튼과

   같은 Gameplay.world.json의 비활성 보스
   배치와 Move Player에서 저장한 입장 위치를
   사용한다. 서버는 이동할 때마다 내비게이션으로 위치를
   재검증한다. 주 보스 중 마지막 보스가 죽으면 관문이 끝난다.
   파티장이나 솔로 플레이어가 투표를 제안하고 전원이 30초
   안에 응답해 ALL_ACCEPTED가 되면 방이 다음
   관문을 연다. 이 경로는 Release에도 적용된다. */

namespace ranges = std::ranges;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 주요 호출 · CGameRoom::Complete_GateProgressTransition, CGameRoom::Advance_KoukuRaidGate(GameRoom_KoukuRaidFlow.cpp)
bool CGameRoom::Enter_KoukuRaidCombat(const uint8_t gateIndex, const uint32_t tick)
{
	auto& run = m_KoukuRaid.Get_Run();

	if (!gateIndex || gateIndex > KOUKU_GATE_COUNT)
	{
		return false;
	}

	const string targetGateId = gateIndex == 4u ? "BINGO" : "GATE" + std::to_string(gateIndex);

	// 현재 Flow의 준비 완료만 기존 전투 입장을 확장한다. 일반 관문의 입장·투표 조건을
	// 완화하지 않으며 모든 참가자의 READY 전에는 이동이나 기존 actor 정리를 시작하지 않는다.
	const bool previewPreparation = run.FlowPreview && run.State.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING;

	if (previewPreparation && run.State.iReadyMask != (1u << run.PlayerIds.size()) - 1u)
	{
		return false;
	}

	const bool previewEntry = previewPreparation && !run.bClearedBossPreparation && !run.bGateVoteEntry &&
							  run.FlowPreview->strGateId == targetGateId && run.State.strGateId == targetGateId &&
							  run.Request.strStartGateId == targetGateId;
	const bool gateThreeEntry = gateIndex == 3u && run.State.strGateId == "GATE3" &&
								(run.State.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY ||
								 (run.State.ePhase == KOUKUSAYDON_RAID_PHASE::CINEMATIC && run.bGate3CombatEntered));
	const bool bingoEntry =
		gateIndex == 4u && ((run.State.strGateId == "GATE3" && run.State.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE &&
							 !run.State.iEndTick) ||
							(run.State.strGateId == "BINGO" &&
							 (run.State.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING ||
							  run.State.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE ||
							  run.State.ePhase == KOUKUSAYDON_RAID_PHASE::COMBAT ||
							  (run.State.ePhase == KOUKUSAYDON_RAID_PHASE::CINEMATIC && !run.bClearCinematic &&
							   GameRoomDetail::Has_ReachedServerTick(tick, run.State.iEndTick)))));

	if ((!previewEntry && !gateThreeEntry && !bingoEntry) || run.PlayerIds.empty() || !run.pCatalog ||
		!m_KoukuRaid.Resolve_Gate(targetGateId))
	{
		return false;
	}

	const auto& gate = KOUKU_GATES[gateIndex - 1u];
	C2S_DEBUG_TELEPORT_TO_POSITION move;
	move.eWorldId = m_eWorldId;
	move.fPositionX = gate.fX;
	move.fPositionY = gate.fY;
	move.fPositionZ = gate.fZ;
	vector<pair<PLAYER_ID, SERVER_NAV_POINT>> destinations;
	vector<pair<PLAYER_ID, SERVER_PLAYER>> previousPlayers;

	for (const auto id : run.PlayerIds)
	{
		const auto player = m_Players.find(id);

		if (player == m_Players.end())
		{
			return false;
		}

		const auto session = m_PlayerIdBySessionId.find(player->second.iSessionId);

		if (session == m_PlayerIdBySessionId.end() || session->second != id)
		{
			return false;
		}

		if (!m_GameplayCatalog.Find_Player(player->second.eCharacterClass))
		{
			return false;
		}

		// 앙코르로 넘기거나 빙고 재시작에 전원이 동의하면 참가자를 부활시킨다. 먼저 플레이어 사본에 부활 상태를
		// 구성해 검증하고, 검증 중에는 현재 플레이어나 진행 중인 전투를 건드리지 않는다.
		auto candidate = player->second;

		if (bingoEntry)
		{
			candidate.iCurrentHp = candidate.iMaximumHp;
			candidate.eAction = PLAYER_ACTION_STATE::NONE;
			candidate.Clear_PatternBindStatus();
			candidate.Clear_Attachment();
		}

		SERVER_NAV_POINT ground;

		// 판단 1. 빙고 재시작이 승인되면 이전 주 보스를 제거하므로 착지 검증에서도 그 보스의 몸체를 제외한다.
		if (Validate_DebugTeleportDestination(
				candidate,
				move,
				ground,
				bingoEntry ? run.iPrimaryBossId : INVALID_NET_ENTITY_ID) != DEBUG_TELEPORT_RESULT::ACCEPTED)
		{
			m_strStatus = "Raid combat entry destination is unavailable.";
			return false;
		}

		destinations.emplace_back(id, ground);
		previousPlayers.emplace_back(id, player->second);
	}

	if (!Start_KoukuRaidCombat(tick, targetGateId))
	{
		return false;
	}

	if (previewEntry && !Despawn_KoukuSaydonArenaDebugEntities(true, true))
	{
		return false;
	}

	const auto previousState = run.State;
	const auto previousGateProgress = m_GateProgress;

	if (bingoEntry || previewEntry)
	{
		// 판단 2. 입장 연출을 건너뛰어도 기존 actor·미니게임 owner를 남기지 않는다.
		// 모든 목적지와 첫 패턴의 preflight가 성공한 같은 room tick에서만 정리한다.
		if (m_KoukuSaydonPatternTest.iRoomTestEpoch)
		{
			Clear_KoukuSaydonPatternTest(
				false,
				previewEntry ? "Pattern Flow combat entry approved" : "Bingo entry approved");
		}

		Stop_KoukuBingoDuration(true);
		Reset_CardMaze();

		if (!Despawn_KoukuSaydonArenaDebugEntities(true))
		{
			return false;
		}

		run.State.strGateId = targetGateId;
		run.State.strFlowEntryId.clear();
		run.State.iFlowEntryIndex = 0u;
		run.bClearCinematic = false;
		run.CompletedArrivals.clear();
		run.iPrimaryBossId = INVALID_NET_ENTITY_ID;
		run.bEntryRunning = false;
		run.iNextEntryTick = 0u;
		run.iTestEpoch = 0u;
		run.iTestRequestSequence = 0u;
		m_KoukuMario.Set_NextEntryStage(1u);
	}

	for (const auto& [id, ground] : destinations)
	{
		auto& player = m_Players.at(id);

		// 판단 3. 빙고 입장에서는 직업 프로필을 기준으로 이전 관문의 상호작용 상태를 정리한다. 앞 관문의 행동·게이지가 새 판의 조작을 막지 않게 한다.
		if (bingoEntry)
		{
			const auto* profile = m_GameplayCatalog.Find_Player(player.eCharacterClass);
			player.Clear_KoukuInteractionState();
			player.Clear_KoukuAssignedCard();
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
		else if (previewEntry)
		{
			// G1~3은 기존 입장 연출과 같이 HP·resource를 보존하고 이전 관문 카드만 해제한다.
			player.Clear_KoukuAssignedCard();
		}

		Reset_PlayerForDebugTeleport(player);
		player.fPositionX = ground.x;
		player.fPositionY = ground.y;
		player.fPositionZ = ground.z;
	}

	if (!Start_KoukuRaidCombat(tick))
	{
		// 이 룸 틱 안에서 대형을 완성하므로 스냅샷이 일부만 배치된 상태를 읽지 않는다.
		if (m_KoukuSaydonPatternTest.iRoomTestEpoch)
		{
			Clear_KoukuSaydonPatternTest(false, "Raid combat entry failed");
		}

		(void)Despawn_KoukuSaydonArenaDebugEntities(true);

		for (auto& [id, previous] : previousPlayers)
		{
			m_Players.at(id) = std::move(previous);
		}

		run.State = previousState;
		run.iPrimaryBossId = INVALID_NET_ENTITY_ID;
		run.bEntryRunning = false;
		m_GateProgress = previousGateProgress;
		Broadcast_KoukuRaidState();
		Broadcast_GateProgressState(false, GATE_PROGRESS_VOTE_RESULT::NONE);
		return false;
	}

	for (const auto& [id, ground] : destinations)
	{
		Guide_AnchorArrived(m_Players.at(id));
	}

	if (gateIndex == 3u)
	{
		run.bGate3CombatEntered = true;
	}

	return true;
}

bool CGameRoom::Has_MissingVoter(vector<LostArk::Shared::PLAYER_ID>& entries)
{
	for (const auto& id : entries)
	{
		// 판단 1. 투표자 중 현재 방에서 사라진 플레이어가 하나라도 있으면 원래 참여자 집합으로 투표를 끝낼 수 없다.
		if (!m_Players.contains(id))
		{
			return true;
		}
	}

	return false;
}

bool CGameRoom::Matches_GuideVoters(const LostArk::Shared::PLAYER_ID id)
{
	const auto player = m_Players.find(id);

	return player == m_Players.end() || player->second.Is_Guide();
}

auto CGameRoom::Remove_GuideVoters(vector<LostArk::Shared::PLAYER_ID>& entries)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& id = *it;

		// 판단 1. 가이드가 들어 있는 명단에서 사람의 응답만 집계할 수 있게 가이드 ID를 걸러낸다. 남은 참여자의 기존 순서는 유지한다.
		if (Matches_GuideVoters(id))
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	return next;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_GATE_PROGRESS_PROPOSE를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_BattleItemsOnly(ServerGameplayContractTests_BattleItems.cpp), CServerGameplayContractRunner::Run_KoukuGate3Entry(ServerGameplayContractTests_KoukuRaid.cpp)
void CGameRoom::Handle_GateProgressPropose(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_GATE_PROGRESS_PROPOSE& request)
{
	const bool valtanEntry = m_eWorldId == WORLD_ID::VALTAN_ARENA;

	// 판단 1. 현재 월드에 해당하는 관문 제안인지 먼저 확인한다. 관문 수가 없는 월드에는 일반 관문 투표를 열지 않고 발탄 입장만 별도로 허용한다.
	if ((!valtanEntry && 0u == Gate_Count()) || request.eWorldId != m_eWorldId)
	{
		return;
	}

	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const PLAYER_ID proposerId = sessionIter->second;
	const auto playerIter = m_Players.find(proposerId);

	if (playerIter == m_Players.end() || playerIter->second.iSessionId != sessionId)
	{
		return;
	}

	if (valtanEntry || (m_eWorldId == WORLD_ID::KOUKUSAYDON_ARENA && request.eKind == GATE_PROGRESS_KIND::ENTER_GATE3))
	{
		if (request.eKind == (valtanEntry ? GATE_PROGRESS_KIND::ADVANCE : GATE_PROGRESS_KIND::ENTER_GATE3) &&
			m_ArenaAssembly.Is_Leader(proposerId))
		{
			(void)Complete_ArenaAssembly();
		}

		return;
	}

	/* 투표는 한 번에 하나만 진행한다. ADVANCE는 현재 관문을 열어 클리어했고
	   다음 관문이 있을 때만 허용한다. RESTART는 승패에 관계없이 현재
	   관문을 다시 열고 새 방이면 첫 관문을 연다. */
	const uint8_t iCurrent = m_GateProgress.iCurrentGate;

	if (0u != m_GateProgress.iProposalId || request.eKind >= GATE_PROGRESS_KIND::END)
	{
		return;
	}

	if (GATE_PROGRESS_KIND::ADVANCE == request.eKind &&
		(0u == iCurrent || iCurrent >= Gate_Count() || 0u == (m_GateProgress.iClearedMask & (1u << (iCurrent - 1u)))))
	{
		return;
	}

	const bool raid = m_KoukuRaid.Is_Running();

	if (raid && m_KoukuRaid.Get_Run().State.strGateId == "GATE3" &&
		m_KoukuRaid.Get_Run().State.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE && m_KoukuRaid.Get_Run().State.iEndTick)
	{
		return;
	}

	if (raid && (proposerId != m_KoukuRaid.Get_Run().State.iOwnerPlayerId ||
				 m_KoukuRaid.Get_Run().State.ePhase == KOUKUSAYDON_RAID_PHASE::PREPARING ||
				 m_KoukuRaid.Get_Run().State.ePhase == KOUKUSAYDON_RAID_PHASE::CINEMATIC ||
				 (request.eKind == GATE_PROGRESS_KIND::ADVANCE &&
				  m_KoukuRaid.Get_Run().State.ePhase != KOUKUSAYDON_RAID_PHASE::WAIT_GATE)))
	{
		return;
	}

	vector<PLAYER_ID> voters = raid ? m_KoukuRaid.Get_Run().PlayerIds : vector<PLAYER_ID>{proposerId};
	const auto partyIdIter = m_PartyIdByPlayerId.find(proposerId);

	if (!raid && partyIdIter != m_PartyIdByPlayerId.end())
	{
		const auto membersIter = m_PartyMembersByPartyId.find(partyIdIter->second);

		if (membersIter != m_PartyMembersByPartyId.end() && membersIter->second.size() > 1u)
		{
			/* 파티장인 members.front()가 제안한다. Client도 파티장에게만
			   버튼을 보이며 서버는 레이드 입장 투표와 같이 다른 멤버의 요청을 무시한다. */
			if (membersIter->second.front() != proposerId)
			{
				return;
			}

			voters = membersIter->second;
		}
	}

	if (raid && Has_MissingVoter(voters))
	{
		return;
	}

	/* 현재 방에 남아 있는 투표자만 집계한다. */

	voters.erase(Remove_GuideVoters(voters), voters.end());

	if (voters.empty())
	{
		return;
	}

	m_GateProgress.iProposalId = m_iNextGateProposalId++;

	if (0u == m_iNextGateProposalId)
	{
		m_iNextGateProposalId = 1u;
	}

	m_GateProgress.iRaidEpoch = raid ? m_KoukuRaid.Get_Run().State.iRunEpoch : 0u;
	m_GateProgress.eKind = request.eKind;
	m_GateProgress.iRequestSequence = request.iRequestSequence;
	m_GateProgress.iProposerId = proposerId;
	m_GateProgress.Voters = voters;
	m_GateProgress.Accepted = {proposerId};
	m_GateProgress.iDeadlineTick = m_iServerTick + GATE_VOTE_TIMEOUT_TICKS;

	if (m_GateProgress.Accepted.size() >= m_GateProgress.Voters.size())
	{
		/* 1인 방에서는 제안자 자신의 응답으로 전체 투표가 결정된다. */
		Close_GateProgressVote(GATE_PROGRESS_VOTE_RESULT::ALL_ACCEPTED);
		return;
	}

	Broadcast_GateProgressState(false, GATE_PROGRESS_VOTE_RESULT::NONE);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_GATE_PROGRESS_RESPOND를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_KoukuRaidIntegration(ServerGameplayContractTests_KoukuRaid.cpp), CServerGameplayContractRunner::Run_NpcRaidReturn(ServerGameplayContractTests_RoomIngress.cpp)
void CGameRoom::Handle_GateProgressRespond(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_GATE_PROGRESS_RESPOND& request)
{
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const PLAYER_ID responderId = sessionIter->second;

	// 판단 1. 응답이 가리키는 제안 번호가 현재 열린 투표와 같아야 한다. 끝난 투표에 대한 늦은 클릭이 다음 투표의 표로 집계되지 않게 한다.
	if (0u == m_GateProgress.iProposalId || request.iProposalId != m_GateProgress.iProposalId)
	{
		return;
	}

	if (std::find(m_GateProgress.Voters.begin(), m_GateProgress.Voters.end(), responderId) ==
		m_GateProgress.Voters.end())
	{
		return;
	}

	if (!request.bAccepted)
	{
		Close_GateProgressVote(GATE_PROGRESS_VOTE_RESULT::DECLINED);
		return;
	}

	if (std::find(m_GateProgress.Accepted.begin(), m_GateProgress.Accepted.end(), responderId) ==
		m_GateProgress.Accepted.end())
	{
		m_GateProgress.Accepted.push_back(responderId);
	}

	if (m_GateProgress.Accepted.size() >= m_GateProgress.Voters.size())
	{
		Close_GateProgressVote(GATE_PROGRESS_VOTE_RESULT::ALL_ACCEPTED);
	}
	else
	{
		Broadcast_GateProgressState(false, GATE_PROGRESS_VOTE_RESULT::NONE);
	}
}

// 주요 호출 · CGameRoom::Expire_GateProgressVote, CGameRoom::Handle_GateProgressPropose
void CGameRoom::Close_GateProgressVote(const LostArk::Shared::GATE_PROGRESS_VOTE_RESULT result)
{
	GATE_PROGRESS_VOTE_RESULT finalResult = result;

	if (GATE_PROGRESS_VOTE_RESULT::ALL_ACCEPTED == result)
	{
		const bool entered = Complete_GateProgressTransition(m_GateProgress);

		// 판단 1. 모두 찬성했어도 실제 관문 전환이 성립해야 성공이다. 입장에 실패한 경우 결과를 취소로 고쳐 참여자에게 전달한다.
		if (!entered)
		{
			finalResult = GATE_PROGRESS_VOTE_RESULT::CANCELLED;
		}
	}

	/* 종료 메시지에 어떤 제안이 끝났는지 기록한 뒤 투표 상태를 비운다. */
	Broadcast_GateProgressState(true, finalResult);
	m_GateProgress.iProposalId = 0u;
	m_GateProgress.iRaidEpoch = 0u;
	m_GateProgress.eKind = GATE_PROGRESS_KIND::ADVANCE;
	m_GateProgress.iRequestSequence = 0u;
	m_GateProgress.iProposerId = INVALID_PLAYER_ID;
	m_GateProgress.Voters.clear();
	m_GateProgress.Accepted.clear();
	m_GateProgress.iDeadlineTick = 0u;
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp)
void CGameRoom::Expire_GateProgressVote()
{
	Update_ArenaAssembly();

	// 판단 1. 진행 중인 제안이 있고 서버 틱이 마감에 닿았을 때만 시간 초과를 확정한다. 표가 더 오지 않아도 방의 고정 틱에서 투표가 끝난다.
	if (0u != m_GateProgress.iProposalId && m_iServerTick >= m_GateProgress.iDeadlineTick)
	{
		Close_GateProgressVote(LostArk::Shared::GATE_PROGRESS_VOTE_RESULT::TIMEOUT);
	}
}

// 호출 · CGameRoom::Close_GateProgressVote, CGameRoom::Complete_ArenaAssembly
bool CGameRoom::Complete_GateProgressTransition(const GATE_PROGRESS_STATE& transition)
{
	bool entered = false;

	// 판단 1. 발탄 입장은 발탄 집결·참여자 계약을 따르고 쿠크는 관문과 레이드 실행 세대를 사용한다. 현재 월드의 전환만 수행한다.
	if (m_eWorldId == WORLD_ID::VALTAN_ARENA)
	{
		entered = transition.eKind == GATE_PROGRESS_KIND::ADVANCE && Start_ValtanEntry(transition.Voters);
	}
	else if (transition.eKind == GATE_PROGRESS_KIND::ENTER_GATE3)
	{
		if (transition.iRaidEpoch)
		{
			entered = m_KoukuRaid.Is_Running() && transition.iRaidEpoch == m_KoukuRaid.Get_Run().State.iRunEpoch &&
					  transition.iProposerId == m_KoukuRaid.Get_Run().State.iOwnerPlayerId &&
					  m_KoukuRaid.Get_Run().State.strGateId == "GATE3" &&
					  m_KoukuRaid.Get_Run().State.ePhase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY &&
					  Enter_KoukuRaidCombat(3u, m_iServerTick);
		}
		else if (!m_KoukuRaid.Is_Running())
		{
			// 입장 승인은 현재의 특정 파티에 속한다. 집결 중 갑판에서
			// 벗어나거나 파티장·구성원이 바뀌면 이전 명단을 이동시키지 않는다.
			vector<PLAYER_ID> currentVoters{transition.iProposerId};
			const auto party = m_PartyIdByPlayerId.find(transition.iProposerId);

			if (party != m_PartyIdByPlayerId.end())
			{
				const auto members = m_PartyMembersByPartyId.find(party->second);

				if (members != m_PartyMembersByPartyId.end())
				{
					currentVoters = members->second;
				}
			}

			const auto proposer = m_Players.find(transition.iProposerId);
			entered = !currentVoters.empty() && currentVoters.front() == transition.iProposerId &&
					  currentVoters == transition.Voters && proposer != m_Players.end() &&
					  Is_KoukuGate3EntryTerrace(
						  proposer->second.fPositionX,
						  proposer->second.fPositionY,
						  proposer->second.fPositionZ) &&
					  Advance_Gate(3u, &transition.Voters);
		}
	}
	else if (transition.eKind == GATE_PROGRESS_KIND::EXIT)
	{
		/* 아직 방에 있는 투표자를 모두 베른으로 보낸다. 참가자가 나가면
		   Stop_KoukuRaid 경로가 레이드를 종료한다. */
		entered = !transition.iRaidEpoch ||
				  (m_KoukuRaid.Is_Running() && transition.iRaidEpoch == m_KoukuRaid.Get_Run().State.iRunEpoch);

		if (entered)
		{
			bool staged = false;

			for (const PLAYER_ID voterId : transition.Voters)
			{
				staged = Stage_ReturnToBern(voterId, transition.iRequestSequence) || staged;
			}

			entered = staged;
		}
	}
	else
	{
		const uint8_t iTarget = GATE_PROGRESS_KIND::RESTART == transition.eKind
									? (std::max<uint8_t>)(transition.iCurrentGate, 1u)
									: static_cast<uint8_t>(transition.iCurrentGate + 1u);

		entered = (!transition.iRaidEpoch ||
				   (m_KoukuRaid.Is_Running() && transition.iRaidEpoch == m_KoukuRaid.Get_Run().State.iRunEpoch)) &&
				  Advance_Gate(iTarget);
	}

	return entered;
}

// 호출 · CGameRoom::Expire_GateProgressVote
void CGameRoom::Update_ArenaAssembly()
{
	if (m_eWorldId != WORLD_ID::VALTAN_ARENA && m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA)
	{
		return;
	}

	vector<PLAYER_ID> participants;
	uint32_t epoch = 0u;
	const bool occupied = m_eWorldId == WORLD_ID::VALTAN_ARENA ? Collect_ValtanEntryParticipants(participants)
															   : Collect_KoukuEntryParticipants(participants, epoch);

	if (!m_ArenaAssembly.Observe(occupied, std::move(participants), epoch, m_iServerTick))
	{
		return;
	}

	(void)Complete_ArenaAssembly();
}

// 호출 · CGameRoom::Handle_GateProgressPropose, CGameRoom::Update_ArenaAssembly
bool CGameRoom::Complete_ArenaAssembly()
{
	// 판단 1. 이미 투표 중이거나 집결 대기 시간이 지나지 않았으면 자동 입장을 시작하지 않는다. 같은 집결로 두 전환을 겹쳐 열지 않게 한다.
	if (m_GateProgress.iProposalId || !m_ArenaAssembly.Can_Attempt(m_iServerTick))
	{
		return false;
	}

	vector<PLAYER_ID> participants;
	uint32_t epoch = 0u;
	const bool valtan = m_eWorldId == WORLD_ID::VALTAN_ARENA;

	if (!(valtan ? Collect_ValtanEntryParticipants(participants)
				 : Collect_KoukuEntryParticipants(participants, epoch)) ||
		!m_ArenaAssembly.Matches(participants, epoch))
	{
		return false;
	}

	GATE_PROGRESS_STATE transition;
	transition.eKind = valtan ? GATE_PROGRESS_KIND::ADVANCE : GATE_PROGRESS_KIND::ENTER_GATE3;
	transition.iCurrentGate = m_GateProgress.iCurrentGate;
	transition.iProposerId = participants.front();
	transition.iRaidEpoch = epoch;
	transition.Voters = participants;
	// 두 경로 모두 같은 완료 검사로 확정한다. 제안이나 가상의 투표를 생성하지 않는다.
	m_ArenaAssembly.Mark_Attempted();

	const bool entered = Complete_GateProgressTransition(transition);

	Broadcast_GateProgressState(
		true,
		entered ? GATE_PROGRESS_VOTE_RESULT::ALL_ACCEPTED : GATE_PROGRESS_VOTE_RESULT::CANCELLED,
		transition.eKind);

	return entered;
}

bool CGameRoom::Is_KoukuGateThreeBoss(const SERVER_WORLD_ENTITY& boss)
{
	return boss.strPlacementId == "boss.koukusaydon.g3.saydon";
}

// 호출 · CGameRoom::Complete_ArenaAssembly, CGameRoom::Update_ArenaAssembly
bool CGameRoom::Collect_KoukuEntryParticipants(
	vector<LostArk::Shared::PLAYER_ID>& participants, uint32_t& raidEpoch) const
{
	participants.clear();
	raidEpoch = 0u;

	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA)
	{
		return false;
	}

	const bool raid = m_KoukuRaid.Is_Running();

	// 판단 1. 쿠크 레이드가 이미 진행 중이면 현재 관문과 진행 단계를 확인해 집결 입장을 허용할 참여자를 정한다.
	if (raid)
	{
		if (m_KoukuRaid.Get_Run().State.strGateId != "GATE3" ||
			m_KoukuRaid.Get_Run().State.ePhase != KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY)
		{
			return false;
		}

		participants = m_KoukuRaid.Get_Run().PlayerIds;
		raidEpoch = m_KoukuRaid.Get_Run().State.iRunEpoch;

		const auto leader =
			std::find(participants.begin(), participants.end(), m_KoukuRaid.Get_Run().State.iOwnerPlayerId);

		if (leader == participants.end())
		{
			participants.clear();
			return false;
		}

		std::rotate(participants.begin(), leader, leader + 1);
	}
	else
	{
		if (m_GateProgress.iCurrentGate > 3u ||
			std::any_of(m_WorldEntities.begin(), m_WorldEntities.end(), Is_KoukuGateThreeBoss))
		{
			return false;
		}

		// 기존의 파티장 전용 오라 조건과 해당 파티장의 파티를 유지한다.
		for (const auto& [id, player] : m_Players)
		{
			if (player.Is_Guide() || !Is_KoukuGate3EntryAura(player.fPositionX, player.fPositionY, player.fPositionZ))
			{
				continue;
			}

			const auto party = m_PartyIdByPlayerId.find(id);

			if (party == m_PartyIdByPlayerId.end())
			{
				participants.push_back(id);
				break;
			}

			const auto members = m_PartyMembersByPartyId.find(party->second);

			if (members == m_PartyMembersByPartyId.end() || members->second.empty() || members->second.front() != id)
			{
				continue;
			}

			participants = members->second;
			break;
		}
	}

	if (participants.empty() || participants.size() > 4u)
	{
		participants.clear();
		return false;
	}

	for (const auto id : participants)
	{
		const auto player = m_Players.find(id);

		if (player == m_Players.end() || player->second.Is_Guide() || !player->second.iCurrentHp ||
			player->second.TriggerMove.isActive || player->second.eAction == PLAYER_ACTION_STATE::DEAD ||
			player->second.eAction == PLAYER_ACTION_STATE::FALLING)
		{
			participants.clear();
			return false;
		}
	}

	const auto& leader = m_Players.at(participants.front());

	if (!Is_KoukuGate3EntryAura(leader.fPositionX, leader.fPositionY, leader.fPositionZ))
	{
		participants.clear();
		return false;
	}

	return true;
}

bool CGameRoom::Is_ValtanEntryBoss(const SERVER_WORLD_ENTITY& boss)
{
	return boss.strPlacementId == "boss.valtan.center";
}

// 주요 호출 · CGameRoom::Complete_ArenaAssembly, CGameRoom::Start_ValtanEntry
bool CGameRoom::Collect_ValtanEntryParticipants(vector<LostArk::Shared::PLAYER_ID>& participants) const
{
	participants.clear();

	const auto* assembly = Find_Placement("Stage_Boss_Assembly");

	if (m_eWorldId != WORLD_ID::VALTAN_ARENA || !assembly || !assembly->isEnabled || m_GateProgress.iCurrentGate ||
		std::any_of(m_WorldEntities.begin(), m_WorldEntities.end(), Is_ValtanEntryBoss))
	{
		return false;
	}

	for (const auto& [id, player] : m_Players)
	{
		if (player.Is_Guide())
		{
			continue;
		}

		if (!player.iCurrentHp || player.TriggerMove.isActive || player.eAction == PLAYER_ACTION_STATE::DEAD ||
			player.eAction == PLAYER_ACTION_STATE::FALLING ||
			!CServerTriggerSystem::Contains_Placement(*assembly, player))
		{
			participants.clear();
			return false;
		}

		participants.push_back(id);
	}

	if (participants.empty() || participants.size() > 4u)
	{
		participants.clear();
		return false;
	}

	// 판단 1. 파티에서는 파티장이 제안자다. 파티 없이 입장한 방에서는 먼저 들어온 인간 참가자를 사용한다.
	for (const auto id : participants)
	{
		const auto party = m_PartyIdByPlayerId.find(id);

		if (party == m_PartyIdByPlayerId.end())
		{
			continue;
		}

		const auto roster = m_PartyMembersByPartyId.find(party->second);

		if (roster == m_PartyMembersByPartyId.end() || roster->second.empty())
		{
			continue;
		}

		const auto leader = std::find(participants.begin(), participants.end(), roster->second.front());

		if (leader != participants.end())
		{
			std::rotate(participants.begin(), leader, leader + 1);
		}

		break;
	}

	return true;
}

// 호출 · CGameRoom::Complete_GateProgressTransition
bool CGameRoom::Start_ValtanEntry(const vector<LostArk::Shared::PLAYER_ID>& expectedParticipants)
{
	vector<PLAYER_ID> participants;

	if (!Collect_ValtanEntryParticipants(participants) || participants != expectedParticipants ||
		!m_ArenaAssembly.Has_ElapsedFor(participants, m_iServerTick))
	{
		return false;
	}

	vector<SERVER_NAV_POINT> destinations;

	for (size_t index = 0; index < participants.size(); ++index)
	{
		const auto* slot = Find_Placement("valtan.entry.slot." + std::to_string(index + 1u));

		if (!slot)
		{
			return false;
		}

		C2S_DEBUG_TELEPORT_TO_POSITION move{};
		move.eWorldId = m_eWorldId;
		move.iRequestSequence = 1u;
		move.fPositionX = slot->fPositionX;
		move.fPositionY = slot->fPositionY;
		move.fPositionZ = slot->fPositionZ;
		SERVER_NAV_POINT ground{};

		if (Validate_DebugTeleportDestination(m_Players.at(participants[index]), move, ground) !=
			DEBUG_TELEPORT_RESULT::ACCEPTED)
		{
			return false;
		}

		destinations.push_back(ground);
	}

	// 판단 1. 모든 참가자의 목적지와 기존 전투가 유효하다고 확인한 뒤에만 플레이어를 이동한다.
	if (!Activate_Encounter("boss.valtan.center"))
	{
		return false;
	}

	for (size_t index = 0; index < participants.size(); ++index)
	{
		auto& player = m_Players.at(participants[index]);

		Reset_PlayerForDebugTeleport(player);
		player.fPositionX = destinations[index].x;
		player.fPositionY = destinations[index].y;
		player.fPositionZ = destinations[index].z;
		player.fYawDegrees = 135.f;
		Guide_AnchorArrived(player);
	}

	m_GateProgress.iCurrentGate = 1u;
	m_ArenaAssembly.Finish_Entry();

	return true;
}

// 호출 · CGameRoom::Despawn_FinishedWorldEntities(GameRoom_WorldEntitySimulation.cpp)
void CGameRoom::Notify_GateBossDeath(const SERVER_WORLD_ENTITY& deadBoss)
{
	// 판단 1. 고정한 레이드 정의가 주 보스를 지정한다. 2관문의 보조 보스는 클리어를 지연시키거나 단독으로 발동시킬 수 없다.
	if (m_KoukuRaid.Is_Running() &&
		(m_KoukuRaid.Get_Run().State.ePhase != LostArk::Shared::KOUKUSAYDON_RAID_PHASE::PREPARING ||
		 m_KoukuRaid.Get_Run().bClearedBossPreparation))
	{
		return;
	}

	const int iGate = Gate_IndexOfPlacement(deadBoss.strPlacementId);

	if (iGate < 0)
	{
		return;
	}

	/* 같은 관문에 다른 보스가 살아 있으면 아직 클리어하지 않았다. 2관문에는 두 몸체가 있다. */
	for (const SERVER_WORLD_ENTITY& entity : m_WorldEntities)
	{
		if (entity.iNetEntityId == deadBoss.iNetEntityId || WORLD_BOOTSTRAP_KIND::BOSS != entity.eKind)
		{
			continue;
		}

		if (Gate_IndexOfPlacement(entity.strPlacementId) == iGate)
		{
			return;
		}
	}

	m_GateProgress.iCurrentGate = static_cast<uint8_t>(iGate + 1);
	m_GateProgress.iClearedMask |= static_cast<uint8_t>(1u << iGate);
	Broadcast_GateProgressState(false, LostArk::Shared::GATE_PROGRESS_VOTE_RESULT::NONE);
	Broadcast_RaidMvpResult(static_cast<uint8_t>(iGate + 1));
}

// 호출 · CGameRoom::Start_KoukuRaidCombat(GameRoom_KoukuRaidFlow.cpp), CGameRoom::Handle_SpawnWorldEntity(GameRoom_PartyWorld.cpp)
void CGameRoom::Note_GatePlacementRaised(const string& placementId)
{
	const int iGate = Gate_IndexOfPlacement(placementId);

	if (iGate < 0)
	{
		return;
	}

	const uint8_t iRaised = static_cast<uint8_t>(iGate + 1);

	// 판단 1. 같은 관문이 아직 클리어되지 않았으면 보스 배치 통지가 반복돼도 전투 기록을 보존한다. 클리어 뒤 재개한 경우에만 새 전투로 초기화한다.
	if (m_GateProgress.iCurrentGate == iRaised && !(m_GateProgress.iClearedMask & (1u << iGate)))
	{
		return;
	}

	/* 클리어 후 디버그 버튼으로 같은 관문을 다시 열면 새 전투로 시작한다. */
	m_GateMvpLedger.clear();
	m_GateProgress.iCurrentGate = iRaised;
	m_GateProgress.iClearedMask &= static_cast<uint8_t>(~(1u << iGate));
	Broadcast_GateProgressState(false, LostArk::Shared::GATE_PROGRESS_VOTE_RESULT::NONE);
}

// 호출 · CGameRoom::Complete_GateProgressTransition
bool CGameRoom::Advance_Gate(const uint8_t nextGate)
{
	return Advance_Gate(nextGate, nullptr);
}

// 호출 · CGameRoom::Advance_Gate, CGameRoom::Complete_GateProgressTransition
bool CGameRoom::Advance_Gate(const uint8_t nextGate, const vector<LostArk::Shared::PLAYER_ID>* participants)
{
	// 판단 1. 0은 실제 관문 번호가 아니다. 현재 월드의 마지막 관문보다 큰 요청도 새 관문을 만들기 전에 거절한다.
	if (0u == nextGate || nextGate > Gate_Count())
	{
		return false;
	}

	if (m_KoukuRaid.Is_Running())
	{
		return Advance_KoukuRaidGate(nextGate, m_GateProgress.eKind == GATE_PROGRESS_KIND::RESTART);
	}

	if (!participants)
	{
		// 단독 보스를 처치한 뒤 ADVANCE나 RESTART를 할 때도 액터와 플레이어를
		// 옮기기 전에 Complete Play와 같은 입장 연출·흐름 소유자를 준비한다.
		const string gateId = nextGate == 4u ? "BINGO" : "GATE" + std::to_string(nextGate);
		const auto proposer = m_Players.find(m_GateProgress.iProposerId);

		if (proposer == m_Players.end())
		{
			return false;
		}

		auto product = m_GameplayCatalog.Get_ActiveGeneration();

		if (m_pKoukuPublishedProductGeneration &&
			m_pKoukuPublishedProductGeneration->Has_SameNonKoukuGameplay(m_GameplayCatalog.Active()))
		{
			product = m_pKoukuPublishedProductGeneration;
		}

		const auto* definition = product ? product->Find_KoukuRaidGate(gateId) : nullptr;
		const auto prior = m_KoukuRaid.Last_RequestSequence(proposer->second.iSessionId);

		if (!definition || definition->strIntroPatternId.empty() || prior == UINT32_MAX)
		{
			return false;
		}

		C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST request;
		request.eWorldId = m_eWorldId;
		request.eOperation = KOUKUSAYDON_RAID_OPERATION::START;
		request.iRequestSequence = prior + 1u;
		request.strStartGateId = gateId;
		request.ExpectedGameplayRevision = m_GameplayCatalog.Get_ActiveRevision();
		request.iActionSourceRevision = CKoukuSaydonBrain::Resolve_ProductSourceRevision(*product);
		request.iSequenceSourceRevision = definition->iSequenceRevision;
		string reason;

		if (!Begin_KoukuRaidPreparation(proposer->second.iSessionId, request, reason, false, true))
		{
			m_strStatus = gateId + " entry rejected: " + reason;
			return false;
		}

		return true;
	}

	const KOUKU_GATE& gate = KOUKU_GATES[nextGate - 1u];
	C2S_DEBUG_TELEPORT_TO_POSITION move{};
	move.iRequestSequence = 1u;
	move.eWorldId = m_eWorldId;
	move.fPositionX = gate.fX;
	move.fPositionY = gate.fY;
	move.fPositionZ = gate.fZ;
	vector<pair<PLAYER_ID, SERVER_NAV_POINT>> destinations;
	vector<SERVER_WORLD_ENTITY> prepared;

	// 판단 2. 참가 명단을 직접 넘긴 진행은 빈 명단을 거절하고 기재된 플레이어만 확인한다. 방에 우연히 남은 다른 플레이어를 같은 관문 전환에 포함하지 않는다.
	if (participants)
	{
		if (participants->empty())
		{
			return false;
		}

		for (const auto id : *participants)
		{
			const auto player = m_Players.find(id);

			if (player == m_Players.end())
			{
				return false;
			}

			const auto session = m_PlayerIdBySessionId.find(player->second.iSessionId);
			SERVER_NAV_POINT ground;

			if (session == m_PlayerIdBySessionId.end() || session->second != id ||
				!m_GameplayCatalog.Find_Player(player->second.eCharacterClass) ||
				Validate_DebugTeleportDestination(player->second, move, ground) != DEBUG_TELEPORT_RESULT::ACCEPTED)
			{
				return false;
			}

			destinations.emplace_back(id, ground);
		}

		auto nextId = m_iNextNetEntityId;

		for (const char* id : gate.Placements)
		{
			if (!id)
			{
				continue;
			}

			const auto* placement = Find_Placement(id);
			SERVER_WORLD_ENTITY staged;

			if (!nextId || !placement || !CKoukuSaydonBrain::Is_ArenaBossPlacement(m_eWorldId, *placement) ||
				!Build_WorldEntity(*placement, nextId++, staged))
			{
				return false;
			}

			prepared.push_back(std::move(staged));
		}

		if (!Despawn_KoukuSaydonArenaDebugEntities(false, true))
		{
			return false;
		}
	}

	/* 디버그 관문 버튼과 같은 순서로 아레나를 비우고 배치를 올린 뒤 플레이어를
	   옮긴다. 이 경로는 검증된 내비게이션 위치를 방의 모든 플레이어에게 적용한다. */
	Reset_CardMaze();

	if (!Despawn_KoukuSaydonArenaDebugEntities())
	{
		Mark_RuntimeFailure("gate-progress.despawn");
		return false;
	}

	for (auto& [playerId, player] : m_Players)
	{
		if (!participants || std::find(participants->begin(), participants->end(), playerId) != participants->end())
		{
			player.Clear_KoukuAssignedCard();
		}
	}

	size_t preparedIndex = 0u;

	for (const char* pPlacement : gate.Placements)
	{
		if (nullptr != pPlacement &&
			!Spawn_GatePlacement(pPlacement, participants ? &prepared[preparedIndex++] : nullptr))
		{
			return false;
		}
	}

	for (auto& [playerId, player] : m_Players)
	{
		if (player.Is_Guide())
		{
			continue;
		}

		SERVER_NAV_POINT ground{};

		if (participants)
		{
			const auto destination =
				std::ranges::find(destinations, playerId, &pair<LostArk::Shared::PLAYER_ID, SERVER_NAV_POINT>::first);

			if (destination == destinations.end())
			{
				continue;
			}

			ground = destination->second;
		}
		/* 죽었거나 속박된 플레이어는 현재 위치에 두고 이동 가능한 생존 파티원만 옮긴다. */
		else if (DEBUG_TELEPORT_RESULT::ACCEPTED != Validate_DebugTeleportDestination(player, move, ground))
		{
			continue;
		}

		Reset_PlayerForDebugTeleport(player);
		player.fPositionX = ground.x;
		player.fPositionY = ground.y;
		player.fPositionZ = ground.z;
		Update_MarioControlState(player);
	}

	for (const auto& [id, player] : m_Players)
	{
		if (player.Is_Human())
		{
			Guide_AnchorArrived(player);
		}
	}

	/* 다음 관문에 진입했거나 현재 관문을 재시작했으므로 전투 진행도를 처음부터 기록한다. */
	m_GateProgress.iCurrentGate = nextGate;
	m_GateProgress.iClearedMask &= static_cast<uint8_t>(~(1u << (nextGate - 1u)));

	return true;
}

// 검사 호출 · CServerGameplayContractRunner::Run_KoukuGate3Entry(ServerGameplayContractTests_KoukuRaid.cpp), CServerGameplayContractRunner::Run_KoukuRaidIntegration(ServerGameplayContractTests_KoukuRaid.cpp)
bool CGameRoom::Spawn_GatePlacement(const string& placementId)
{
	return Spawn_GatePlacement(placementId, nullptr);
}

// 호출 · CGameRoom::Advance_Gate, CGameRoom::Spawn_GatePlacement
bool CGameRoom::Spawn_GatePlacement(const string& placementId, SERVER_WORLD_ENTITY* prepared)
{
	const WORLD_BOOTSTRAP_PLACEMENT* placement = Find_Placement(placementId);

	if (nullptr == placement || !CKoukuSaydonBrain::Is_ArenaBossPlacement(m_eWorldId, *placement))
	{
		return false;
	}

	const bool alreadyUp =
		(ranges::find(
			 m_WorldEntities.begin(),
			 m_WorldEntities.end(),
			 placementId,
			 &SERVER_WORLD_ENTITY::strPlacementId) != m_WorldEntities.end());

	// 판단 1. 관문 보스가 이미 올라와 있으면 필요한 배치를 충족했다. 같은 보스를 다시 생성하지 않고 성공을 반환한다.
	if (alreadyUp)
	{
		return true;
	}

	if (m_iNextNetEntityId == INVALID_NET_ENTITY_ID)
	{
		return false;
	}

	SERVER_WORLD_ENTITY staged{};

	if (prepared)
	{
		staged = std::move(*prepared);
	}
	else if (!Build_WorldEntity(*placement, m_iNextNetEntityId, staged))
	{
		return false;
	}

	++m_iNextNetEntityId;
	m_WorldEntities.push_back(std::move(staged));

	for (auto& [playerId, player] : m_Players)
	{
		Apply_KoukuGateEntryCard(player, m_WorldEntities.back());
	}

	Broadcast_WorldEntitySpawned(m_WorldEntities.back());

	return true;
}

// 호출 · CGameRoom::Broadcast_GateProgressState, CGameRoom::Build_PlayerEntryFrames(GameRoom_Admission.cpp)
bool CGameRoom::Build_GateProgressState(
	LostArk::Shared::S2C_GATE_PROGRESS_STATE& message,
	const bool bClosed,
	const LostArk::Shared::GATE_PROGRESS_VOTE_RESULT result) const
{
	// 판단 1. 관문을 제공하지 않는 일반 월드에는 내보낼 관문 상태가 없다. 별도 입장 절차가 있는 발탄은 메시지를 구성할 수 있게 둔다.
	if (0u == Gate_Count() && m_eWorldId != WORLD_ID::VALTAN_ARENA)
	{
		return false;
	}

	message = {};
	message.eWorldId = m_eWorldId;
	message.iGateCount = m_eWorldId == WORLD_ID::VALTAN_ARENA ? 1u : Gate_Count();
	message.iCurrentGate = m_GateProgress.iCurrentGate;
	message.iClearedMask = m_GateProgress.iClearedMask;
	message.iProposalId = m_GateProgress.iProposalId;
	message.eKind = m_GateProgress.eKind;

	if (const auto proposer = m_Players.find(m_GateProgress.iProposerId); proposer != m_Players.end())
	{
		message.iProposerNetEntityId = proposer->second.iNetEntityId;
	}

	message.iAccepted = static_cast<uint8_t>((std::min)(m_GateProgress.Accepted.size(), size_t(255)));
	message.iTotal = static_cast<uint8_t>((std::min)(m_GateProgress.Voters.size(), size_t(255)));
	message.bClosed = bClosed;
	message.eResult = bClosed ? result : GATE_PROGRESS_VOTE_RESULT::NONE;

	return true;
}

// 주요 호출 · CGameRoom::Close_GateProgressVote, CGameRoom::Complete_ArenaAssembly
void CGameRoom::Broadcast_GateProgressState(
	const bool bClosed,
	const LostArk::Shared::GATE_PROGRESS_VOTE_RESULT result,
	const LostArk::Shared::GATE_PROGRESS_KIND completedKind)
{
	S2C_GATE_PROGRESS_STATE message{};

	if (!Build_GateProgressState(message, bClosed, result))
	{
		return;
	}

	// 판단 1. 투표를 마치면 내부 진행 상태가 바뀔 수 있다. 완료 종류를 받은 방송은 그 값으로 방금 끝난 투표의 종류를 보존한다.
	if (completedKind != GATE_PROGRESS_KIND::END)
	{
		message.eKind = completedKind;
	}

	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return;
	}

	for (const auto& [playerId, player] : m_Players)
	{
		const shared_ptr<CClientSession> session = Find_Session(player.iSessionId);

		if (nullptr != session && !session->Send_Frame(PACKET_TYPE::S2C_GATE_PROGRESS_STATE, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}
}

// 호출 · CGameRoom::Resolve_CurrentKoukuGate
uint8_t CGameRoom::Find_KoukuGateIndex(const string& id)
{
	// 판단 1. 게시 문서의 관문 ID를 방의 관문 번호로 해석한다. 첫 관문은 1부터 시작해 0을 알 수 없는 관문으로 남긴다.
	if (id == "GATE1")
	{
		return 1u;
	}

	if (id == "GATE2")
	{
		return 2u;
	}

	if (id == "GATE3")
	{
		return 3u;
	}

	return id == "BINGO" ? 4u : 0u;
}

// 주요 호출 · CGameRoom::Build_GateProgressState, CGameRoom::Gate_IndexOfPlacement
uint8_t CGameRoom::Gate_Count() const
{
	// 판단 1. 관문 수는 현재 월드가 쿠크 경기장인 경우에만 제공해 다른 월드에서 쿠크의 관문 목록을 사용하지 않게 한다.
	return LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId ? KOUKU_GATE_COUNT : 0u;
}

// 주요 호출 · CGameRoom::Apply_DebugKillGateBosses, CGameRoom::Resolve_KoukuRevivePosition
uint8_t CGameRoom::Resolve_CurrentKoukuGate() const
{
	if (!Gate_Count())
	{
		return 0u;
	}

	// 판단 1. 레이드가 진행 중이면 실제 실행이 가리키는 관문 ID를 먼저 사용한다. 배치나 최종 진행 번호는 실행에서 현재 관문을 정하지 못할 때 본다.
	if (m_KoukuRaid.Is_Running())
	{
		if (const auto gate = Find_KoukuGateIndex(m_KoukuRaid.Get_Run().State.strGateId))
		{
			return gate;
		}
	}

	const auto& run = m_KoukuSaydonPatternTest;

	// 판단 2. 시험 실행이면 먼저 요청의 관문 ID로 현재 관문을 복원한다. 명시값이 없는 범위만 실행 멤버·패턴의 실제 소유 관문에서 찾는다.
	if (run.iRoomTestEpoch)
	{
		if (const auto gate = Find_KoukuGateIndex(run.Request.Scope.strGateId))
		{
			return gate;
		}

		const auto* catalog = Resolve_KoukuProductCatalog();
		const auto* patterns = catalog ? catalog->Find_BossPatterns(run.Request.Scope.strEncounterId) : nullptr;

		// 판단 2-1. 시험 세대의 패턴 정의가 있을 때 멤버의 현재 순번과 패턴 ID를 대조한다. 빈 목록을 인덱싱하거나 다른 세대의 패턴으로 관문을 추측하지 않는다.
		if (patterns)
		{
			for (const auto& member : run.Members)
			{
				if (member.PatternIds.empty())
				{
					continue;
				}

				const auto ordinal = (std::min)(member.iPatternIndex, member.PatternIds.size() - 1u);
				auto pattern = patterns->begin();

				for (; pattern != patterns->end(); ++pattern)
				{
					const auto& row = *pattern;

					if (row.strPatternId == member.PatternIds[ordinal])
					{
						break;
					}
				}

				if (pattern != patterns->end())
				{
					if (const auto gate = Find_KoukuGateIndex(pattern->strGateId))
					{
						return gate;
					}
				}
			}
		}

		const int placementGate = Gate_IndexOfPlacement(run.Request.Scope.strBossPlacementId);

		if (placementGate >= 0)
		{
			return static_cast<uint8_t>(placementGate + 1);
		}
	}

	return m_GateProgress.iCurrentGate <= Gate_Count() ? m_GateProgress.iCurrentGate : 0u;
}

// 주요 호출 · CGameRoom::Update_Guides(GameRoom_Guide.cpp), CGameRoom::Handle_RevivePlayer(GameRoom_PlayerCommands.cpp)
bool CGameRoom::Resolve_KoukuRevivePosition(const SERVER_PLAYER& player, SERVER_NAV_POINT& position, float& yaw) const
{
	// 판단 1. 현재 관문을 확정할 수 있으면 그 관문의 부활 위치를 쓴다. 관문을 결정하지 못했을 때만 게시된 플레이어 스폰을 찾는다.
	if (const auto index = Resolve_CurrentKoukuGate())
	{
		// Advance_Gate와 Enter_KoukuRaidCombat이 사용하는 시작 경로를 그대로 따른다.
		const auto& gate = KOUKU_GATES[index - 1u];
		position = {gate.fX, gate.fY, gate.fZ};
		yaw = 0.f;
		return true;
	}

	const auto* spawn = Find_Placement(player.strSpawnPlacementId);

	if (!spawn || spawn->eKind != WORLD_BOOTSTRAP_KIND::PLAYER_SPAWN)
	{
		return false;
	}

	position = {spawn->fPositionX, spawn->fPositionY, spawn->fPositionZ};
	yaw = spawn->fYawDegrees;

	return true;
}

// 주요 호출 · CGameRoom::Apply_DebugKillGateBosses, CGameRoom::Note_GatePlacementRaised
int CGameRoom::Gate_IndexOfPlacement(const string& placementId) const
{
	// 판단 1. 관문이 없는 월드나 빈 배치 ID에는 대응하는 관문이 없다. 실제 배열 인덱스와 구별되는 -1로 조회 실패를 전달한다.
	if (0u == Gate_Count() || placementId.empty())
	{
		return -1;
	}

	for (int iGate = 0; iGate < static_cast<int>(KOUKU_GATE_COUNT); ++iGate)
	{
		for (const char* pPlacement : KOUKU_GATES[iGate].Placements)
		{
			if (nullptr != pPlacement && placementId == pPlacement)
			{
				return iGate;
			}
		}
	}

	return -1;
}

// 호출 · CGameRoom::Update_WorldEntities(GameRoom_BossSimulation.cpp)
void CGameRoom::Tick_MvpLedgers()
{
	for (SERVER_WORLD_ENTITY& entity : m_WorldEntities)
	{
		/* 전투 시간은 첫 적중을 기록할 때 시작하고 보스가 쓰러질 때 종료한다. */
		// 판단 1. MVP 누적은 해당 보스의 기록이 있고 독립 집계 대상일 때만 진행한다. 하위 개체에서 같은 전투 성과를 다시 더하지 않는다.
		if (WORLD_BOOTSTRAP_KIND::BOSS != entity.eKind || entity.MvpLedger.empty() ||
			LostArk::Shared::INVALID_NET_ENTITY_ID != entity.iOwnerBossNetEntityId || 0u == entity.iCurrentHp ||
			SERVER_ENTITY_ACTION::DEAD == entity.eAction)
		{
			continue;
		}

		for (const auto& [playerId, player] : m_Players)
		{
			if (player.Is_Guide())
			{
				continue;
			}

			SERVER_MVP_LEDGER_ROW& row = Find_Or_Add_MvpLedgerRow(entity.MvpLedger, playerId);
			++row.iFightTicks;

			if (0u != player.iCurrentHp && LostArk::Shared::PLAYER_ACTION_STATE::DEAD != player.eAction)
			{
				++row.iAliveTicks;
			}

			if (row.bHpSeen && player.iCurrentHp < row.iLastHp)
			{
				++row.iDamagingHitsTaken;
			}

			row.iLastHp = player.iCurrentHp;
			row.bHpSeen = true;

			const bool knockedDown = LostArk::Shared::PLAYER_ACTION_STATE::KNOCKDOWN == player.eAction;

			if (knockedDown && !row.bWasKnockedDown)
			{
				++row.iKnockdowns;
			}

			row.bWasKnockedDown = knockedDown;

			if (0u != player.iMaximumHp)
			{
				const uint64_t permille = static_cast<uint64_t>(player.iCurrentHp) * 1000u / player.iMaximumHp;
				row.iLowestHpPermille =
					(std::min)(row.iLowestHpPermille, static_cast<uint32_t>((std::min)(permille, uint64_t(1000u))));
			}
		}
	}
}

// 호출 · CGameRoom::Despawn_FinishedWorldEntities(GameRoom_WorldEntitySimulation.cpp), CGameRoom::Grant_ValtanRaidClearRewards(GameRoom_WorldEntitySimulation.cpp)
void CGameRoom::Merge_MvpLedger(SERVER_WORLD_ENTITY& boss)
{
	for (const SERVER_MVP_LEDGER_ROW& source : boss.MvpLedger)
	{
		SERVER_MVP_LEDGER_ROW& row = Find_Or_Add_MvpLedgerRow(m_GateMvpLedger, source.iPlayerId);
		row.iDamage += source.iDamage;
		row.iStagger += source.iStagger;
		row.iCounterCount += source.iCounterCount;
		row.iPartDamage += source.iPartDamage;
		row.iFinishingBlows += source.iFinishingBlows;
		row.iDamagingHitsTaken += source.iDamagingHitsTaken;
		row.iKnockdowns += source.iKnockdowns;
		row.iLowestHpPermille = (std::min)(row.iLowestHpPermille, source.iLowestHpPermille);

		// 판단 1. 카운터 간격 0은 아직 측정하지 않은 값이다. 0이 아닌 기록 중 더 짧은 간격만 관문 집계에 옮긴다.
		if (0u != source.iMinCounterGapTicks &&
			(0u == row.iMinCounterGapTicks || source.iMinCounterGapTicks < row.iMinCounterGapTicks))
		{
			row.iMinCounterGapTicks = source.iMinCounterGapTicks;
		}

		/* 동시에 상대했던 두 보스는 전투 시계 하나를 공유한다. 더 긴 시간을 결과에 보관한다. */
		if (source.iFightTicks > row.iFightTicks)
		{
			row.iFightTicks = source.iFightTicks;
			row.iAliveTicks = source.iAliveTicks;
		}
	}

	boss.MvpLedger.clear();
}

// 주요 호출 · CGameRoom::Notify_GateBossDeath, CGameRoom::Notify_KoukuRaidBossDeath(GameRoom_KoukuRaidFlow.cpp)
void CGameRoom::Broadcast_RaidMvpResult(const uint8_t iGate)
{
	S2C_RAID_MVP_RESULT message{};
	message.eWorldId = m_eWorldId;
	message.iGate = iGate;

	// 판단 1. 합법적인 즉시 클리어는 첫 기여도 집계 틱보다 앞설 수 있다. 실제
	// 레이드 명단을 기여도 0으로 결과에 남겨 MVP 집계를 생략하지 않는다.
	if (WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId)
	{
		for (const auto& [playerId, player] : m_Players)
		{
			if (player.Is_Guide())
			{
				continue;
			}

			if (m_KoukuRaid.Is_Running() && std::find(
												m_KoukuRaid.Get_Run().State.ParticipantPlayerIds.begin(),
												m_KoukuRaid.Get_Run().State.ParticipantPlayerIds.end(),
												playerId) == m_KoukuRaid.Get_Run().State.ParticipantPlayerIds.end())
			{
				continue;
			}

			(void)Find_Or_Add_MvpLedgerRow(m_GateMvpLedger, playerId);
		}
	}

	/* 현재도 방에 있는 플레이어의 신원만 결과에 표시한다. */
	for (const SERVER_MVP_LEDGER_ROW& row : m_GateMvpLedger)
	{
		const auto playerIter = m_Players.find(row.iPlayerId);

		if (playerIter == m_Players.end() || playerIter->second.Is_Guide() ||
			message.Participants.size() >= MAX_RAID_MVP_PARTICIPANTS)
		{
			continue;
		}

		RAID_MVP_PARTICIPANT participant{};
		participant.iPlayerId = row.iPlayerId;
		participant.iNetEntityId = playerIter->second.iNetEntityId;
		participant.eCharacterClass = playerIter->second.eCharacterClass;
		participant.strNickname = playerIter->second.strNickName;
		participant.iDamage = row.iDamage;
		participant.iStagger = row.iStagger;
		participant.iCounterCount = row.iCounterCount;
		participant.iFightTicks = row.iFightTicks;
		participant.iAliveTicks = (std::min)(row.iAliveTicks, row.iFightTicks);
		participant.iPartDamage = row.iPartDamage;
		participant.iFinishingBlows = row.iFinishingBlows;
		participant.iDamagingHitsTaken = row.iDamagingHitsTaken;
		participant.iLowestHpPermille = static_cast<uint16_t>((std::min)(row.iLowestHpPermille, 1000u));
		participant.bAliveAtClear = 0u != playerIter->second.iCurrentHp &&
									LostArk::Shared::PLAYER_ACTION_STATE::DEAD != playerIter->second.eAction;
		participant.iMinCounterGapMs = static_cast<uint32_t>(
			static_cast<uint64_t>(row.iMinCounterGapTicks) * 1000u / GameRoomDetail::SERVER_TICK_HZ);
		participant.iKnockdowns = row.iKnockdowns;
		participant.iFightMs =
			static_cast<uint32_t>(static_cast<uint64_t>(row.iFightTicks) * 1000u / GameRoomDetail::SERVER_TICK_HZ);
		message.Participants.push_back(std::move(participant));
	}

	m_GateMvpLedger.clear();

	if (message.Participants.empty())
	{
		return;
	}

	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return;
	}

	for (const auto& [playerId, player] : m_Players)
	{
		const shared_ptr<CClientSession> session = Find_Session(player.iSessionId);

		if (nullptr != session && !session->Send_Frame(PACKET_TYPE::S2C_RAID_MVP_RESULT, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_KILL_GATE_BOSSES를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_DebugKillGateBosses(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KILL_GATE_BOSSES& request)
{
	S2C_DEBUG_KILL_GATE_BOSSES_RESULT result{};
	result.iRequestSequence = request.iRequestSequence;
	result.eWorldId = m_eWorldId;
	result.eResult = Apply_DebugKillGateBosses(sessionId, request, result.iKilledCount);

	const auto session = Find_Session(sessionId);
	CPacketWriter writer;

	// 판단 1. 보스 제거 결과를 정상 프레임으로 작성했는데도 요청자에게 보낼 수 없다면 그 연결을 닫는다. 성공 회신이 전달된 것으로 남기지 않는다.
	if (session && Write_Message(writer, result) &&
		!session->Send_Frame(PACKET_TYPE::S2C_DEBUG_KILL_GATE_BOSSES_RESULT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

// 호출 · CGameRoom::Handle_DebugKillGateBosses
LostArk::Shared::DEBUG_KILL_GATE_BOSSES_RESULT CGameRoom::Apply_DebugKillGateBosses(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KILL_GATE_BOSSES& request, uint8_t& killedCount)
{
	using Result = DEBUG_KILL_GATE_BOSSES_RESULT;
	killedCount = 0u;

	if (request.eWorldId != m_eWorldId ||
		(m_eWorldId != WORLD_ID::VALTAN_ARENA && m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA))
	{
		return Result::WRONG_WORLD;
	}

	const auto owner = m_PlayerIdBySessionId.find(sessionId);

	if (owner == m_PlayerIdBySessionId.end() || !m_Players.contains(owner->second))
	{
		return Result::INVALID_PLAYER;
	}

	auto& last = m_KillGateBossesRequestSequences[sessionId];

	if (!request.iRequestSequence || request.iRequestSequence <= last)
	{
		return Result::STALE_REQUEST;
	}

	last = request.iRequestSequence;

	// 판단 1. 연출·준비 단계는 진행 중인 전투 관문이 아니므로 여기서 완료 처리하지 않는다.
	if (m_KoukuRaid.Is_Running() && m_KoukuRaid.Get_Run().State.ePhase != KOUKUSAYDON_RAID_PHASE::COMBAT)
	{
		return Result::BUSY;
	}

	const auto gate = Resolve_CurrentKoukuGate();
	vector<SERVER_WORLD_ENTITY*> targets;
	bool observedBossMatches = false;

	for (auto& boss : m_WorldEntities)
	{
		if (boss.eKind != WORLD_BOOTSTRAP_KIND::BOSS || !boss.iCurrentHp ||
			boss.eAction == SERVER_ENTITY_ACTION::DEAD || boss.iOwnerBossNetEntityId != INVALID_NET_ENTITY_ID)
		{
			continue;
		}

		const bool current = m_eWorldId == WORLD_ID::VALTAN_ARENA
								 ? (boss.strPlacementId == "boss.valtan.center" && boss.strArchetypeId == "BOSS_VALTAN")
								 : (gate && Gate_IndexOfPlacement(boss.strPlacementId) == static_cast<int>(gate - 1u));

		if (!current)
		{
			continue;
		}

		targets.push_back(&boss);
		observedBossMatches |= boss.strArchetypeId == request.strExpectedBossArchetypeId;
	}

	if (targets.empty())
	{
		return Result::NO_CURRENT_BOSS;
	}

	if (!observedBossMatches)
	{
		return Result::STALE_BOSS;
	}

	if (targets.size() > 2u)
	{
		return Result::BUSY;
	}

	// 여기서는 사망 입력만 반영한다. 그 뒤의 페이즈 진행과 앙코르, 붙잡힌 플레이어 해제,
	// 전투 객체 취소, MVP·전리품 처리는 Update_WorldEntities가 담당한다.
	for (auto* boss : targets)
	{
		boss->iCurrentHp = 0u;
		boss->eAction = SERVER_ENTITY_ACTION::DEAD;
		boss->iActionStartTick = m_iServerTick ? m_iServerTick : 1u;
		boss->fActionElapsedSeconds = 0.f;
		boss->MovePath.clear();
	}

	killedCount = static_cast<uint8_t>(targets.size());

	return Result::ACCEPTED;
}

NS_END
