#include "GameRoom.h"
#include "Server_Defines.h"
#include "Gameplay/MaharakaWaterpangContract.h"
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

namespace ranges = std::ranges;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Transfer_PartyTo, CRoom_Manager::Transfer_SessionWorld(Room_Manager_Transfers.cpp)
bool CGameRoom::Has_PersonalGuideOwner(const shared_ptr<CClientSession>& ownerSession) const
{
	if (m_eWorldId != LostArk::Shared::WORLD_ID::BERN || !ownerSession || ownerSession->Is_Closing())
	{
		return false;
	}

	const auto ownerId = ownerSession->Get_SessionId();
	const auto guide = m_PersonalGuides.find(ownerId);

	// 판단 1. 등록된 가이드가 현재 소유 세션을 실제로 참조하는지도 확인한다. 같은 계정이 다시 들어와도 옛 세션에 속한 가이드를 조작하지 않게 한다.
	if (guide == m_PersonalGuides.end() || guide->second.OwnerSession.lock() != ownerSession ||
		guide->second.PlayerId != m_iGuideReceptionId || !m_Players.contains(m_iGuideReceptionId))
	{
		return false;
	}

	const auto binding = m_PlayerIdBySessionId.find(ownerId);

	if (guide->second.WaitingForOwner)
	{
		return binding == m_PlayerIdBySessionId.end();
	}

	return binding != m_PlayerIdBySessionId.end() && binding->second == guide->second.AnchorId &&
		   Find_Session(ownerId) == ownerSession;
}

// 이동 준비가 중단되면 원래 파티를 유지하고 호출자가 전달할 사유와 문구만 기록한다.
static bool Reject_PartyTransfer(
	PARTY_TRANSFER_RESULT& outResult, string& status, PARTY_TRANSFER_RESULT reason, const char* detail)
{
	outResult = reason;
	status = detail;

	return false;
}

// 검사 호출 · CServerGameplayContractRunner::Run_GuideAI(ServerGameplayContractTests_Guide.cpp)
bool CGameRoom::Transfer_PartyTo(
	CGameRoom& target,
	const vector<SESSION_ID>& leaderFirstSessionIds,
	LostArk::Shared::PARTY_TRANSFER_RESULT& outResult,
	string& status,
	const string& raidReturnNpcPlacementId,
	const string& spawnPlacementOverrideId)
{
	outResult = PARTY_TRANSFER_RESULT::REJECTED_MEMBER_UNAVAILABLE;

	const bool colosseumSquareHole = m_eWorldId == WORLD_ID::COLOSSEUM && target.m_eWorldId == WORLD_ID::BERN &&
									 (0u != Resolve_BernSquareHoleId(spawnPlacementOverrideId) ||
									  (m_iColosseumMatchId && m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::FINISHED &&
									   spawnPlacementOverrideId == "npc.bern.25184_1.2")) &&
									 raidReturnNpcPlacementId.empty();
	const bool returning = target.m_eWorldId == WORLD_ID::BERN &&
						   (m_eWorldId == WORLD_ID::VALTAN_ARENA || m_eWorldId == WORLD_ID::KOUKUSAYDON_ARENA);
	const bool singleDeparture = returning || colosseumSquareHole;
	const bool islandTransfer = (m_eWorldId == WORLD_ID::BERN && target.m_eWorldId == WORLD_ID::MAHARAKA) ||
								(m_eWorldId == WORLD_ID::MAHARAKA && target.m_eWorldId == WORLD_ID::BERN);
	const bool entering = m_eWorldId == WORLD_ID::BERN && (target.m_eWorldId == WORLD_ID::VALTAN_ARENA ||
														   target.m_eWorldId == WORLD_ID::KOUKUSAYDON_ARENA);

	if (!m_isReady || !target.m_isReady || (!entering && !singleDeparture && !islandTransfer) ||
		leaderFirstSessionIds.empty() || leaderFirstSessionIds.size() > MAX_PARTY_MEMBERS ||
		(singleDeparture && leaderFirstSessionIds.size() != 1u))
	{
		return Reject_PartyTransfer(
			outResult,
			status,
			PARTY_TRANSFER_RESULT::REJECTED_ADMISSION_FAILED,
			"invalid party transfer world/batch");
	}

	const auto leader = m_PlayerIdBySessionId.find(leaderFirstSessionIds.front());

	if (leader == m_PlayerIdBySessionId.end())
	{
		return Reject_PartyTransfer(
			outResult,
			status,
			PARTY_TRANSFER_RESULT::REJECTED_MEMBER_UNAVAILABLE,
			"party leader is no longer present");
	}

	const auto sourceParty = m_PartyIdByPlayerId.find(leader->second);
	const auto ownerSession = Find_Session(leaderFirstSessionIds.front());
	const bool guideSolo =
		leaderFirstSessionIds.size() == 1u && ((entering && Has_PersonalGuideOwner(ownerSession)) ||
											   (returning && target.Has_PersonalGuideOwner(ownerSession)));
	const bool unpartiedSolo =
		(islandTransfer || guideSolo) && leaderFirstSessionIds.size() == 1u && sourceParty == m_PartyIdByPlayerId.end();

	// 가이드 소유자를 이전할 때 보이지 않는 인간 파티를 만들지 않는다.
	const bool createTargetParty = !colosseumSquareHole && !unpartiedSolo && !guideSolo;

	if (sourceParty == m_PartyIdByPlayerId.end() && !colosseumSquareHole && !unpartiedSolo)
	{
		return Reject_PartyTransfer(
			outResult,
			status,
			PARTY_TRANSFER_RESULT::REJECTED_MEMBER_UNAVAILABLE,
			"source party no longer exists");
	}

	const uint32_t sourcePartyId = sourceParty == m_PartyIdByPlayerId.end() ? 0u : sourceParty->second;
	const auto sourceMembers = m_PartyMembersByPartyId.find(sourcePartyId);

	if ((0u != sourcePartyId && sourceMembers == m_PartyMembersByPartyId.end()) ||
		(!singleDeparture && !unpartiedSolo &&
		 (sourceMembers->second.size() != leaderFirstSessionIds.size() ||
		  sourceMembers->second.front() != leader->second)))
	{
		return Reject_PartyTransfer(
			outResult,
			status,
			PARTY_TRANSFER_RESULT::REJECTED_MEMBER_UNAVAILABLE,
			"source party changed before transfer");
	}

	if (createTargetParty &&
		(0u == target.m_iNextPartyId || target.m_PartyMembersByPartyId.contains(target.m_iNextPartyId)))
	{
		return Reject_PartyTransfer(
			outResult,
			status,
			PARTY_TRANSFER_RESULT::REJECTED_ADMISSION_FAILED,
			"target party identity is exhausted");
	}

	const vector<PLAYER_ID> departingMembers =
		(singleDeparture || unpartiedSolo) ? vector<PLAYER_ID>{leader->second} : sourceMembers->second;
	vector<STAGED_PLAYER_ENTRY> entries;
	vector<NET_ENTITY_ID> departingEntities;
	entries.reserve(leaderFirstSessionIds.size());
	departingEntities.reserve(leaderFirstSessionIds.size());

	for (size_t index = 0; index < leaderFirstSessionIds.size(); ++index)
	{
		const auto member = m_Players.find(departingMembers[index]);

		if (member == m_Players.end() || member->second.iSessionId != leaderFirstSessionIds[index] ||
			std::find(
				leaderFirstSessionIds.begin(),
				leaderFirstSessionIds.begin() + index,
				leaderFirstSessionIds[index]) != leaderFirstSessionIds.begin() + index)
		{
			return Reject_PartyTransfer(
				outResult,
				status,
				PARTY_TRANSFER_RESULT::REJECTED_MEMBER_UNAVAILABLE,
				"source party member identity changed");
		}

		if (islandTransfer && (0u == member->second.iCurrentHp || member->second.eAction != PLAYER_ACTION_STATE::NONE ||
							   member->second.fKnockbackRemainingSeconds > 0.f || member->second.TriggerMove.isActive))
		{
			return Reject_PartyTransfer(
				outResult,
				status,
				PARTY_TRANSFER_RESULT::REJECTED_MEMBER_UNAVAILABLE,
				"island player state changed before travel");
		}

		const bool finishedColosseumReturn =
			colosseumSquareHole && m_iColosseumMatchId != 0u && m_eColosseumPhase == COLOSSEUM_MATCH_PHASE::FINISHED &&
			member->second.Is_Human() && member->second.bColosseumParticipant &&
			member->second.iColosseumMatchId == m_iColosseumMatchId && member->second.iColosseumTeam < 2u;

		if (colosseumSquareHole && !finishedColosseumReturn &&
			(0u == member->second.iCurrentHp || member->second.fKnockbackRemainingSeconds > 0.f ||
			 member->second.bPatternBound || INVALID_VEHICLE_ID != member->second.iVehicleId ||
			 PLAYER_ACTION_STATE::NONE != member->second.eAction))
		{
			return Reject_PartyTransfer(
				outResult,
				status,
				PARTY_TRANSFER_RESULT::REJECTED_MEMBER_UNAVAILABLE,
				"Colosseum player state changed before travel");
		}

		const auto session = Find_Session(member->second.iSessionId);

		if (nullptr == session || session->Is_Closing())
		{
			return Reject_PartyTransfer(
				outResult,
				status,
				PARTY_TRANSFER_RESULT::REJECTED_MEMBER_UNAVAILABLE,
				"party member session is terminal");
		}

		C2S_ENTER_WORLD enter{};
		enter.iProtocolVersion = NETWORK_PROTOCOL_VERSION;
		enter.eWorldId = target.m_eWorldId;
		enter.eCharacterClass = member->second.eCharacterClass;
		enter.strNickName = member->second.strNickName;
		enter.iVoiceType = member->second.iVoiceType;
		enter.strAppearanceJson = member->second.strAppearanceJson;
		STAGED_PLAYER_ENTRY entry{};
		SESSION_DIAGNOSTIC_REASON reason{};

		if (!target.Stage_PlayerEntry(
				session,
				enter,
				entries,
				entry,
				reason,
				status,
				spawnPlacementOverrideId,
				member->second.Inventory,
				member->second.iHonorTitleId,
				raidReturnNpcPlacementId,
				member->second.Purse,
				true))
		{
			outResult = SESSION_DIAGNOSTIC_REASON::SERVER_EXPECTED_ROOM_FULL == reason
							? PARTY_TRANSFER_RESULT::REJECTED_ROOM_FULL
							: PARTY_TRANSFER_RESULT::REJECTED_ADMISSION_FAILED;
			return false;
		}

		entries.push_back(std::move(entry));
		departingEntities.push_back(member->second.iNetEntityId);
	}

	vector<CLIENT_SESSION_RELIABLE_BATCH> outboundBatches;
	S2C_PARTY_ROSTER roster{};

	if (createTargetParty)
	{
		for (const auto& entry : entries)
		{
			roster.Members.push_back(
				{entry.Player.iNetEntityId, entry.Player.strNickName, entry.Player.eCharacterClass});
		}
	}

	CPacketWriter rosterWriter;

	if (!Write_Message(rosterWriter, roster))
	{
		return Reject_PartyTransfer(
			outResult,
			status,
			PARTY_TRANSFER_RESULT::REJECTED_ADMISSION_FAILED,
			"target party roster failed encoding");
	}

	for (auto& entry : entries)
	{
		if (!target.Build_PlayerEntryFrames(entry, entries, status))
		{
			outResult = PARTY_TRANSFER_RESULT::REJECTED_ADMISSION_FAILED;
			return false;
		}

		if (createTargetParty)
		{
			entry.Frames.push_back({PACKET_TYPE::S2C_PARTY_ROSTER, rosterWriter.Get_Buffer()});
		}

		outboundBatches.push_back({entry.pSession, entry.Frames});
	}

	// 판단 1. Include observer notifications in the same bounded FIFO reservation;
	// 느린 참가자나 관전자의 전송 대기열 때문에 일부 인원만 이전되는 것을 막는다.
	for (const auto& [id, player] : m_Players)
	{
		(void)id;

		if (!player.Is_Human())
		{
			continue;
		}

		if (std::find(leaderFirstSessionIds.begin(), leaderFirstSessionIds.end(), player.iSessionId) !=
			leaderFirstSessionIds.end())
		{
			continue;
		}

		CLIENT_SESSION_RELIABLE_BATCH observer{Find_Session(player.iSessionId), {}};

		for (const NET_ENTITY_ID entityId : departingEntities)
		{
			S2C_PLAYER_DESPAWNED message{};
			message.iNetEntityId = entityId;
			message.eReason = PLAYER_DESPAWN_REASON::LEVEL_CHANGED;
			CPacketWriter writer;

			if (!Write_Message(writer, message))
			{
				return Reject_PartyTransfer(
					outResult,
					status,
					PARTY_TRANSFER_RESULT::REJECTED_ADMISSION_FAILED,
					"source departure payload failed encoding");
			}

			observer.Frames.push_back({PACKET_TYPE::S2C_PLAYER_DESPAWNED, writer.Get_Buffer()});
		}

		outboundBatches.push_back(std::move(observer));
	}

	for (const auto& [id, player] : target.m_Players)
	{
		(void)id;

		if (!player.Is_Human())
		{
			continue;
		}

		CLIENT_SESSION_RELIABLE_BATCH observer{target.Find_Session(player.iSessionId), {}};

		for (const auto& entry : entries)
		{
			S2C_PLAYER_SPAWNED message{};
			message.iPlayerId = entry.Player.iPlayerId;
			message.iNetEntityId = entry.Player.iNetEntityId;
			message.eCharacterClass = entry.Player.eCharacterClass;
			message.strNickName = entry.Player.strNickName;
			message.iVoiceType = entry.Player.iVoiceType;
			message.strAppearanceJson = entry.Player.strAppearanceJson;
			message.fPositionX = entry.Player.fPositionX;
			message.fPositionY = entry.Player.fPositionY;
			message.fPositionZ = entry.Player.fPositionZ;
			message.fYawDegrees = entry.Player.fYawDegrees;
			CPacketWriter writer;

			if (!Write_Message(writer, message))
			{
				return Reject_PartyTransfer(
					outResult,
					status,
					PARTY_TRANSFER_RESULT::REJECTED_ADMISSION_FAILED,
					"target spawn payload failed encoding");
			}

			observer.Frames.push_back({PACKET_TYPE::S2C_PLAYER_SPAWNED, writer.Get_Buffer()});
		}

		outboundBatches.push_back(std::move(observer));
	}

	// 메모리 할당이 필요한 소속 변경은 송신 잠금 전에 준비한다. 아래
	// 확정 단계에서는 삭제·교환·플레이어 ID 원자적 저장만 수행한다.
	auto targetPlayers = target.m_Players;
	auto targetSessionPlayers = target.m_PlayerIdBySessionId;
	auto targetEntityPlayers = target.m_PlayerIdByEntityId;
	auto targetSessions = target.m_Sessions;
	auto targetPartyIds = target.m_PartyIdByPlayerId;
	auto targetParties = target.m_PartyMembersByPartyId;
	vector<PLAYER_ID> targetMembers;
	targetMembers.reserve(entries.size());

	for (const auto& entry : entries)
	{
		const SERVER_PLAYER& player = entry.Player;
		targetPlayers.emplace(player.iPlayerId, player);
		targetSessionPlayers.emplace(player.iSessionId, player.iPlayerId);
		targetEntityPlayers.emplace(player.iNetEntityId, player.iPlayerId);
		targetSessions.insert_or_assign(player.iSessionId, entry.pSession);

		if (createTargetParty)
		{
			targetPartyIds.emplace(player.iPlayerId, target.m_iNextPartyId);
			targetMembers.push_back(player.iPlayerId);
		}
	}

	if (createTargetParty)
	{
		targetParties.emplace(target.m_iNextPartyId, std::move(targetMembers));
	}

	CClientSession::RELIABLE_BATCH_TRANSACTION outbound;

	if (!outbound.Prepare(outboundBatches, status))
	{
		outResult = PARTY_TRANSFER_RESULT::REJECTED_OUTBOUND_BUSY;
		return false;
	}

	// 판단 2. 이 구간의 콜백은 잠긴 송신 큐에 전송할 수 없다. 퇴장·도착은
	// 이미 준비했으므로 전원 이동 중간의 로스터는 게시하지 않는다.
	for (const PLAYER_ID memberId : departingMembers)
	{
		m_PartyIdByPlayerId.erase(memberId);
	}

	bool sourcePartyRemains = false;

	// 판단 3. 파티 이동은 출발 명단에서 실제 떠난 ID만 지운다. 뒤에 남을 사람이 있는지 다시 확인해 출발 방의 남은 파티 상태를 정리한다.
	if (sourceMembers != m_PartyMembersByPartyId.end())
	{
		for (const auto id : departingMembers)
		{
			std::erase(sourceMembers->second, id);
		}

		sourcePartyRemains = !sourceMembers->second.empty();

		if (!sourcePartyRemains)
		{
			m_PartyMembersByPartyId.erase(sourceMembers);
		}
	}

	for (const SESSION_ID sessionId : leaderFirstSessionIds)
	{
		Leave(sessionId, PLAYER_DESPAWN_REASON::LEVEL_CHANGED, false);
	}

	target.m_Players.swap(targetPlayers);
	target.m_PlayerIdBySessionId.swap(targetSessionPlayers);
	target.m_PlayerIdByEntityId.swap(targetEntityPlayers);
	target.m_Sessions.swap(targetSessions);
	target.m_PartyIdByPlayerId.swap(targetPartyIds);
	target.m_PartyMembersByPartyId.swap(targetParties);
	target.m_iNextPlayerId += static_cast<PLAYER_ID>(entries.size());
	target.m_iNextNetEntityId += static_cast<NET_ENTITY_ID>(entries.size());

	if (createTargetParty)
	{
		++target.m_iNextPartyId;
	}

	for (const auto& entry : entries)
	{
		entry.pSession->Bind_PlayerId(entry.Player.iPlayerId);
	}

	outbound.Commit();

	for (const auto& entry : entries)
	{
		target.Resume_PersonalGuide(entry.Player.iSessionId, m_eWorldId);
	}

	if (sourcePartyRemains)
	{
		Broadcast_PartyRoster(sourcePartyId);
	}

	status = "party transfer committed";

	return true;
}

// 호출 · CGameRoom::Handle_ConfirmNpcEntry(GameRoom_Inventory.cpp), CRoom_Manager::Handle_WorldTransfers(Room_Manager_Transfers.cpp)
void CGameRoom::Notify_PartyTransferFailure(
	const SESSION_ID sessionId,
	const uint32_t requestSequence,
	const LostArk::Shared::WORLD_ID targetWorldId,
	const LostArk::Shared::PARTY_TRANSFER_RESULT result)
{
	if (0u == requestSequence || !m_PlayerIdBySessionId.contains(sessionId))
	{
		return;
	}

	LostArk::Shared::S2C_PARTY_TRANSFER_RESULT message{};
	message.iRequestSequence = requestSequence;
	message.eTargetWorldId = targetWorldId;
	message.eResult = result;
	m_PendingPartyTransferResults.insert_or_assign(sessionId, message);
	Flush_PartyTransferResults();
}

// 호출 · CGameRoom::Notify_PartyTransferFailure, CGameRoom::Tick(GameRoom.cpp)
void CGameRoom::Flush_PartyTransferResults()
{
	for (auto iter = m_PendingPartyTransferResults.begin(); iter != m_PendingPartyTransferResults.end();)
	{
		const auto session = Find_Session(iter->first);

		// 판단 1. 파티 이동 결과를 받을 세션이 없거나 이미 종료 중이면 대기 결과를 지운다. 새 연결에 이전 세션의 이동 결과를 보내지 않는다.
		if (nullptr == session || session->Is_Closing())
		{
			iter = m_PendingPartyTransferResults.erase(iter);
			continue;
		}

		CPacketWriter writer;

		if (!Write_Message(writer, iter->second))
		{
			m_strStatus = "party transfer failure notice failed validation";
			iter = m_PendingPartyTransferResults.erase(iter);
			continue;
		}

		CClientSession::RELIABLE_BATCH_TRANSACTION outbound;
		string status;

		if (!outbound.Prepare({{session, {{PACKET_TYPE::S2C_PARTY_TRANSFER_RESULT, writer.Get_Buffer()}}}}, status))
		{
			++iter;
			continue;
		}

		outbound.Commit();
		iter = m_PendingPartyTransferResults.erase(iter);
	}
}

#ifdef _DEBUG
// 룸의 마지막 상태와 서버 콘솔에 같은 재소환 결과를 남긴다.
static void Report_WaveMonsters(string& status, string line)
{
	status = std::move(line);
	std::cout << "[WaveMonsters] " << status << '\n';
}
#endif

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_RESUMMON_WAVE_MONSTERS를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_WaveMonsterButtons(ServerGameplayContractTests_SpawnGroups.cpp)
void CGameRoom::Handle_DebugResummonWaveMonsters(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_RESUMMON_WAVE_MONSTERS& request)
{
#ifdef _DEBUG

	/* 요청한 월드가 현재 방이고 버튼을 제공하며 세션 소유
	플레이어가 이 방에 있는지 검사한다. 발탄 시험 재생
	중에는 트리거 상자 평가와 웨이브 실행을 보류한다. */
	const WAVE_MONSTER_BUTTON_ROW* row = CServerTriggerSystem::Find_WaveMonsterButton(m_eWorldId, request.eButton);
	if (request.eWorldId != m_eWorldId || nullptr == row || !m_PlayerIdBySessionId.contains(sessionId))
	{
		Report_WaveMonsters(
			m_strStatus,
			"Wave monster re-summon refused: wrong world, no such button or no player in this room");
		return;
	}
	// 판단 1. 발탄 타임라인 테스트가 진행되는 동안 일반 웨이브 소환을 다시 하면 준비된 배치 상태가 바뀐다. 해당 경우의 재소환을 거절한다.
	if (WORLD_ID::VALTAN_ARENA == m_eWorldId && VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase)
	{
		Report_WaveMonsters(m_strStatus, "Wave monster re-summon refused: the Valtan pattern test is running");
		return;
	}
	const string groupId = row->pSpawnGroupId;
	const auto& groups = m_SpawnGroupBootstrap.Get_Groups();
	if (ranges::find(groups, groupId, &SPAWN_GROUP_DEFINITION::strSpawnGroupId) == groups.end())
	{
		Report_WaveMonsters(m_strStatus, "Wave monster re-summon refused: spawn group is missing: " + groupId);
		return;
	}
	/* 살아 있는 개체를 정리하고 그룹의 첫 웨이브부터 다시 시작한다.
	다음 스폰 그룹 갱신 때 플레이어 위치와 무관하게 저작된
	기준점에서 출현한다. */
	for (auto entity = m_WorldEntities.begin(); entity != m_WorldEntities.end();)
	{
		if (WORLD_BOOTSTRAP_KIND::MONSTER != entity->eKind || entity->strSpawnGroupId != groupId)
		{
			++entity;
			continue;
		}

		m_CombatObjectRuntime.Cancel_Source(entity->iNetEntityId);
		Broadcast_WorldEntityDespawned(entity->iNetEntityId);
		entity = m_WorldEntities.erase(entity);
	}
	if (!Broadcast_CombatObjectLifecycle())
	{
		Mark_RuntimeFailure("wave-resummon.combat-object-lifecycle");
		return;
	}
	if (!m_SpawnGroupRuntime.Reset_Group(groupId) || !m_SpawnGroupRuntime.Activate(groupId))
	{
		Report_WaveMonsters(m_strStatus, "Wave monster re-summon failed to restart the group: " + groupId);
		return;
	}
	Report_WaveMonsters(m_strStatus, "Wave monsters re-summoned: " + groupId);
#else
	(void)sessionId;
	(void)request;
#endif
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_SPAWN_WORLD_ENTITY를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_KoukuRaidIntegration(ServerGameplayContractTests_KoukuRaid.cpp), CServerGameplayContractRunner::Run_ValtanPinnedGeneration(ServerGameplayContractTests_ValtanPinnedGeneration.cpp)
void CGameRoom::Handle_SpawnWorldEntity(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_SPAWN_WORLD_ENTITY& request)
{
	const shared_ptr<CClientSession> session = Find_Session(sessionId);

	/* 아레나 F1 조작은 Debug와 Release에서 같은 비활성 보스 배치 허용
	목록을 쓴다. 직업 선택은 해당 세션의 독립 방에서 진입 여부를 판정한다. */
	// 판단 1. 진행 중인 쿠크 레이드가 자신의 보스와 배치를 소유한다. 디버그 생성 요청으로 이 전투 목록을 바꾸지 않게 결과를 먼저 회신한다.
	if (m_KoukuRaid.Is_Running())
	{
		Send_WorldEntitySpawnResult(
			session,
			request.strPlacementId,
			WORLD_ENTITY_SPAWN_RESULT::REJECTED,
			INVALID_NET_ENTITY_ID);
		return;
	}

	const bool koukuGateWorld = WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId;
	const bool valtanWorld = WORLD_ID::VALTAN_ARENA == m_eWorldId;
	const bool debugSpawnWorld = WORLD_ID::CHARACTER_SELECT_ARENA == m_eWorldId || koukuGateWorld || valtanWorld;

	if (!debugSpawnWorld || !m_PlayerIdBySessionId.contains(sessionId) || nullptr == session)
	{
		Send_WorldEntitySpawnResult(
			session,
			request.strPlacementId,
			WORLD_ENTITY_SPAWN_RESULT::REJECTED,
			INVALID_NET_ENTITY_ID);
		return;
	}

	const WORLD_BOOTSTRAP_PLACEMENT* placement = Find_Placement(request.strPlacementId);

	// 판단 2. 배치 ID가 등록되지 않은 경우 일반 월드에서는 생성 거절을 보낸다. 캐릭터 선택 아레나에만 있는 시험용 생성 경로를 제품 월드로 확장하지 않는다.
	if (nullptr == placement)
	{
		if (WORLD_ID::CHARACTER_SELECT_ARENA != m_eWorldId)
		{
			Send_WorldEntitySpawnResult(
				session,
				request.strPlacementId,
				WORLD_ENTITY_SPAWN_RESULT::REJECTED,
				INVALID_NET_ENTITY_ID);
			return;
		}

		const auto& groups = m_SpawnGroupBootstrap.Get_Groups();
		const auto group = ranges::find(groups, request.strPlacementId, &SPAWN_GROUP_DEFINITION::strSpawnGroupId);

		if (groups.end() == group)
		{
			Send_WorldEntitySpawnResult(
				session,
				request.strPlacementId,
				WORLD_ENTITY_SPAWN_RESULT::REJECTED,
				INVALID_NET_ENTITY_ID);
			return;
		}

		if (!m_SpawnGroupRuntime.Is_ActiveOrCompleted(request.strPlacementId) &&
			!m_SpawnGroupRuntime.Activate_Immediate(*this, request.strPlacementId, m_SpawnGroupBootstrap))
		{
			Send_WorldEntitySpawnResult(
				session,
				request.strPlacementId,
				WORLD_ENTITY_SPAWN_RESULT::REJECTED,
				INVALID_NET_ENTITY_ID);
			return;
		}

		if (!Send_WorldEntitySpawnResult(
				session,
				request.strPlacementId,
				WORLD_ENTITY_SPAWN_RESULT::ACTIVATED,
				INVALID_NET_ENTITY_ID))
		{
			session->Request_Close();
		}

		return;
	}

	const bool admittedPlacement =
		valtanWorld ? (!placement->isEnabled && placement->strPlacementId == "boss.valtan.center" &&
					   placement->eKind == WORLD_BOOTSTRAP_KIND::BOSS && placement->strArchetypeId == "BOSS_VALTAN" &&
					   placement->strEncounterId == "ENCOUNTER_VALTAN")
		: WORLD_ID::CHARACTER_SELECT_ARENA == m_eWorldId
			? (!placement->isEnabled && WORLD_BOOTSTRAP_KIND::BOSS == placement->eKind &&
			   placement->strArchetypeId == "BOSS_VALTAN")
			: CKoukuSaydonBrain::Is_ArenaBossPlacement(m_eWorldId, *placement);

	if (!admittedPlacement)
	{
		Send_WorldEntitySpawnResult(
			session,
			request.strPlacementId,
			WORLD_ENTITY_SPAWN_RESULT::REJECTED,
			INVALID_NET_ENTITY_ID);
		return;
	}

	auto existing = m_WorldEntities.begin();

	for (; existing != m_WorldEntities.end(); ++existing)
	{
		const SERVER_WORLD_ENTITY& entity = *existing;

		if (entity.strPlacementId == request.strPlacementId)
		{
			break;
		}
	}

	// 판단 3. 같은 배치의 개체가 이미 있으면 그 개체의 스폰 상태와 요청 결과를 보내 준다. 반복 생성 요청마다 새 네트워크 ID를 부여하지 않는다.
	if (m_WorldEntities.end() != existing)
	{
		if (!Send_WorldEntitySpawned(session, *existing) || !Send_WorldEntitySpawnResult(
																session,
																request.strPlacementId,
																WORLD_ENTITY_SPAWN_RESULT::ALREADY_EXISTS,
																existing->iNetEntityId))
		{
			session->Request_Close();
		}

		if (auto player = m_Players.find(m_PlayerIdBySessionId.at(sessionId)); player != m_Players.end())
		{
			Apply_KoukuGateEntryCard(player->second, *existing);
		}

		return;
	}

	if (m_iNextNetEntityId == INVALID_NET_ENTITY_ID)
	{
		Send_WorldEntitySpawnResult(
			session,
			request.strPlacementId,
			WORLD_ENTITY_SPAWN_RESULT::REJECTED,
			INVALID_NET_ENTITY_ID);
		return;
	}

	SERVER_WORLD_ENTITY staged{};

	if (!Build_WorldEntity(*placement, m_iNextNetEntityId, staged))
	{
		Send_WorldEntitySpawnResult(
			session,
			request.strPlacementId,
			WORLD_ENTITY_SPAWN_RESULT::REJECTED,
			INVALID_NET_ENTITY_ID);
		return;
	}

#ifdef _DEBUG
	if (valtanWorld)
	{
		staged.bIntroPatternConsumed = true;
		staged.bAutomaticPatternSequenceTestOverride = true;
		staged.bAutomaticPatternSequenceTestHold = true;
	}
#endif
	++m_iNextNetEntityId;
	m_WorldEntities.push_back(std::move(staged));

	if (auto player = m_Players.find(m_PlayerIdBySessionId.at(sessionId)); player != m_Players.end())
	{
		Apply_KoukuGateEntryCard(player->second, m_WorldEntities.back());
	}

	Broadcast_WorldEntitySpawned(m_WorldEntities.back());
	Note_GatePlacementRaised(m_WorldEntities.back().strPlacementId);

	if (!Send_WorldEntitySpawnResult(
			session,
			request.strPlacementId,
			WORLD_ENTITY_SPAWN_RESULT::SPAWNED,
			m_WorldEntities.back().iNetEntityId))
	{
		session->Request_Close();
	}
}

// 검사 호출 · CServerGameplayContractRunner::Run_KoukuProduct(ServerGameplayContractTests_KoukuProduct.cpp)
LostArk::Server::SERVER_WORLD_ENTITY* CGameRoom::Find_KoukuSaydonTestBoss()
{
	auto found = m_WorldEntities.begin();

	for (; found != m_WorldEntities.end(); ++found)
	{
		const SERVER_WORLD_ENTITY& entity = *found;

		if (CKoukuSaydonBrain::Is_GateOneBoss(m_eWorldId, entity))
		{
			break;
		}
	}

	return m_WorldEntities.end() == found ? nullptr : &*found;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_INTERACT_TRIGGER를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_MaharakaAI(ServerGameplayContractTests_MaharakaAI.cpp)
void CGameRoom::Handle_InteractTrigger(const SESSION_ID sessionId, const LostArk::Shared::C2S_INTERACT_TRIGGER& request)
{
	const auto playerId = m_PlayerIdBySessionId.find(sessionId);

	if (m_PlayerIdBySessionId.end() == playerId)
	{
		return;
	}

	vector<SERVER_WORLD_TRANSFER_REQUEST> transfers;
	const uint32_t actionTick = 0u == m_iServerTick ? 1u : m_iServerTick;

	// 자동 진입과 G 입력 모두 같은 룸에서 이동 가능 여부와 마리오 복귀 위치를 확인한다.
	/* 지정된 상호작용 상자 없이 G를 누르면 INTERACT_TRIGGER_HERE_ID를
	   보내고 서버가 플레이어가 서 있는 상자를 찾아 실행한다. */
	const bool answersHere = LostArk::Shared::INTERACT_TRIGGER_HERE_ID == request.strTriggerPlacementId;

	if (answersHere)
	{
		if (0u == m_ServerTriggerSystem.Activate_Here(*this, playerId->second, m_Players, actionTick, transfers))
		{
			return;
		}
	}
	else if (!m_ServerTriggerSystem.Activate_Interact(
				 *this,
				 playerId->second,
				 request.strTriggerPlacementId,
				 m_Players,
				 actionTick,
				 transfers))
	{
		return;
	}

	/* 조건이 붙은 상자도 월드를 바꿀 수 있어 일반 틱과
	   같은 대기 목록에 이전을 준비한다. */
	for (SERVER_WORLD_TRANSFER_REQUEST& transfer : transfers)
	{
		// 판단 1. G 입력으로 확인한 선착장은 서버 소유 투표 하나만 열어 파티를 함께 유지한다.
		if ((m_eWorldId == WORLD_ID::BERN && transfer.eTargetWorldId == WORLD_ID::MAHARAKA) ||
			(m_eWorldId == WORLD_ID::MAHARAKA && transfer.eTargetWorldId == WORLD_ID::BERN))
		{
			C2S_RAID_ENTRY_PROPOSE proposal{};
			proposal.iRequestSequence = request.iRequestSequence;
			proposal.eTarget = transfer.eTargetWorldId == WORLD_ID::MAHARAKA ? RAID_ENTRY_TARGET::MAHARAKA
																			 : RAID_ENTRY_TARGET::MAHARAKA_RETURN;
			proposal.strNpcPlacementId =
				transfer.eTargetWorldId == WORLD_ID::MAHARAKA ? "island.dock.to.maharaka" : "island.exit.to.bern";
			Handle_RaidEntryPropose(sessionId, proposal);
			continue;
		}

		if (!m_PlayerIdBySessionId.contains(transfer.iSessionId))
		{
			continue;
		}

		const bool alreadyStaged =
			(std::ranges::find(
				 m_PendingWorldTransfers,
				 transfer.iSessionId,
				 &SERVER_WORLD_TRANSFER_REQUEST::iSessionId) != m_PendingWorldTransfers.end());

		if (!alreadyStaged)
		{
			m_PendingWorldTransfers.push_back(std::move(transfer));
		}
	}
	/* 상자는 반복 사용 가능하므로 플레이어가 내부에 있는 동안 제안을 유지한다.
	   벗어나면 Evaluate_Entries가 거둔다. */
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_RETURN_TO_BERN를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_GuideAI(ServerGameplayContractTests_Guide.cpp), CServerGameplayContractRunner::Run_NpcRaidReturn(ServerGameplayContractTests_RoomIngress.cpp)
void CGameRoom::Handle_ReturnToBern(const SESSION_ID sessionId, const LostArk::Shared::C2S_RETURN_TO_BERN& request)
{
	/* 발탄은 전투 클리어 후, 쿠크는 마지막 관문 클리어 후 관문 진행 UI의
	   퇴장 버튼을 연다. */
	if (WORLD_ID::VALTAN_ARENA == m_eWorldId)
	{
		// 판단 1. 발탄 클리어 전에는 디버그 클리어 모드가 허용된 경우만 베른으로 돌아갈 수 있다. 일반 귀환 버튼으로 진행 중 전투의 귀환 조건을 넘지 않게 한다.
		if (!m_bValtanRaidCleared && !Is_RaidClearTestModeEnabled())
		{
			return;
		}
	}
	else if (WORLD_ID::KOUKUSAYDON_ARENA == m_eWorldId)
	{
		if (0u == Gate_Count() || 0u == (m_GateProgress.iClearedMask & (1u << (Gate_Count() - 1u))))
		{
			return;
		}
	}
	else
	{
		return;
	}

	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	// 복귀는 파티 단위 일괄 이전을 사용하지 않는다. 각
	// 플레이어가 자기 퇴장 버튼을 눌러 한 명씩 돌아간다.
	(void)Stage_ReturnToBern(sessionIter->second, request.iRequestSequence);
}

// 호출 · CGameRoom::Handle_ReturnToBern, CGameRoom::Complete_GateProgressTransition(GameRoom_GateProgress.cpp)
bool CGameRoom::Stage_ReturnToBern(const LostArk::Shared::PLAYER_ID playerId, const uint32_t requestSequence)
{
	// 로비·디버그에서 바로 들어온 경우 출발 NPC가 없으므로 기존 퇴장 경로를 유지한다.
	constexpr const char* BERN_RETURN_PLACEMENT_ID = "npc.bern.beda.guide";

	const auto playerIter = m_Players.find(playerId);

	if (playerIter == m_Players.end())
	{
		return false;
	}

	const SERVER_PLAYER& player = playerIter->second;

	// 판단 1. 유효한 연결과 직업 등 현재 캐릭터 이월에 필요한 값이 있어야 베른 복귀를 준비할 수 있다. 빈 플레이어 정보로 목적지 입장을 예약하지 않는다.
	if (INVALID_SESSION_ID == player.iSessionId || CHARACTER_CLASS_ID::END == player.eCharacterClass ||
		player.strNickName.empty())
	{
		return false;
	}

	const SESSION_ID sessionId = player.iSessionId;
	const bool isAlreadyStaged =
		(ranges::find(
			 m_PendingWorldTransfers.begin(),
			 m_PendingWorldTransfers.end(),
			 sessionId,
			 &SERVER_WORLD_TRANSFER_REQUEST::iSessionId) != m_PendingWorldTransfers.end());

	if (isAlreadyStaged)
	{
		return false;
	}

	SERVER_WORLD_TRANSFER_REQUEST transfer{};
	transfer.iSessionId = player.iSessionId;
	transfer.eTargetWorldId = WORLD_ID::BERN;
	transfer.eCharacterClass = player.eCharacterClass;
	transfer.strNickName = player.strNickName;
	transfer.iVoiceType = player.iVoiceType;
	transfer.strAppearanceJson = player.strAppearanceJson;
	transfer.iHonorTitleId = player.iHonorTitleId;
	transfer.iPartyRequestSequence = requestSequence;
	transfer.strSpawnPlacementOverrideId =
		player.strRaidReturnNpcPlacementId.empty() ? BERN_RETURN_PLACEMENT_ID : player.strRaidReturnNpcPlacementId;
	// 발탄 클리어 보상과 보유품을 이전에 실어 보낸다. 이를
	// 누락하면 Stage_PlayerEntry의 신규 입장 기본
	// 지급이 시작 물약 세 개로 인벤토리를 초기화한다.
	transfer.CarriedInventory = player.Inventory;
	transfer.CarriedPurse = player.Purse;

	m_PendingWorldTransfers.push_back(std::move(transfer));

	return true;
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_PARTY_INVITE를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_CharacterAdmission(ServerGameplayContractTests_CharacterAdmission.cpp), CServerGameplayContractRunner::Run_DebugTeleport(ServerGameplayContractTests_DebugTeleport.cpp)
void CGameRoom::Handle_PartyInvite(const SESSION_ID sessionId, const LostArk::Shared::C2S_PARTY_INVITE& request)
{
	// 판단 1. 콜로세움 경기 중에는 확정된 참가자 관계를 파티 초대로 바꾸지 않는다. 초대 명단을 만들기 전에 중단한다.
	if (m_iColosseumMatchId != 0u)
	{
		return;
	}

	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const PLAYER_ID inviterId = sessionIter->second;
	const auto inviterIter = m_Players.find(inviterId);

	if (inviterIter == m_Players.end())
	{
		return;
	}

	const SERVER_PLAYER& inviter = inviterIter->second;

	const auto targetPlayerIdIter = m_PlayerIdByEntityId.find(request.iTargetNetEntityId);

	if (targetPlayerIdIter == m_PlayerIdByEntityId.end() || targetPlayerIdIter->second == inviterId)
	{
		return;
	}

	const PLAYER_ID targetId = targetPlayerIdIter->second;
	const auto targetIter = m_Players.find(targetId);

	if (targetIter == m_Players.end())
	{
		return;
	}

	const SERVER_PLAYER& target = targetIter->second;

	if (target.Is_Guide())
	{
		return; // 가이드 시작과 종료는 전용 START/STOP 명령으로 처리한다.
	}

	const auto inviterPartyIter = m_PartyIdByPlayerId.find(inviterId);
	const uint32_t inviterPartyId = inviterPartyIter != m_PartyIdByPlayerId.end() ? inviterPartyIter->second : 0u;
	const auto targetPartyIter = m_PartyIdByPlayerId.find(targetId);

	if (targetPartyIter != m_PartyIdByPlayerId.end())
	{
		// 이미 같은 파티이거나 대상이 다른 파티에 속해 있으면 초대할
		// 수 없다. 두 기존 파티의 병합도 지원하지 않는다.
		return;
	}

	if (0u != inviterPartyId)
	{
		const auto membersIter = m_PartyMembersByPartyId.find(inviterPartyId);

		if (membersIter != m_PartyMembersByPartyId.end() && membersIter->second.size() >= MAX_PARTY_MEMBERS)
		{
			return;
		}
	}

	// 대상별로 응답 대기 초대는 하나다. 새 초대가
	// 도착하면 이전 미응답 초대를 교체한다.
	m_PendingPartyInviteByTargetPlayerId[targetId] = inviterId;

	const shared_ptr<CClientSession> targetSession = Find_Session(target.iSessionId);

	if (nullptr == targetSession)
	{
		return;
	}

	S2C_PARTY_INVITE_RECEIVED message{};
	message.iFromNetEntityId = inviter.iNetEntityId;
	message.strFromNickname = inviter.strNickName;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return;
	}

	if (!targetSession->Send_Frame(PACKET_TYPE::S2C_PARTY_INVITE_RECEIVED, writer.Get_Buffer()))
	{
		targetSession->Request_Close();
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_PARTY_INVITE_RESPOND를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_CharacterAdmission(ServerGameplayContractTests_CharacterAdmission.cpp), CServerGameplayContractRunner::Run_DebugTeleport(ServerGameplayContractTests_DebugTeleport.cpp)
void CGameRoom::Handle_PartyInviteRespond(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_PARTY_INVITE_RESPOND& request)
{
	if (m_iColosseumMatchId != 0u)
	{
		return;
	}

	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const PLAYER_ID responderId = sessionIter->second;

	const auto pendingIter = m_PendingPartyInviteByTargetPlayerId.find(responderId);

	if (pendingIter == m_PendingPartyInviteByTargetPlayerId.end())
	{
		return;
	}

	const PLAYER_ID inviterId = pendingIter->second;
	const auto inviterIter = m_Players.find(inviterId);

	if (inviterIter == m_Players.end())
	{
		return;
	}

	if (inviterIter->second.iNetEntityId != request.iFromNetEntityId)
	{
		return;
	}

	// 수락·거절 어느 쪽이든 현재 대기 중인 초대한 사람과 일치할 때만 요청을
	// 지운다. 교체된 이전 초대의 응답이 새 초대를 소비하지 않게 한다.
	m_PendingPartyInviteByTargetPlayerId.erase(pendingIter);

	if (!request.bAccepted)
	{
		return;
	}

	if (m_Players.find(responderId) == m_Players.end())
	{
		return;
	}

	// 판단 1. 응답을 기다리는 동안 소속이 달라질 수 있으므로 Handle_PartyInvite에서
	// 검사했던 양측 조건을 다시 확인한다.
	if (m_PartyIdByPlayerId.find(responderId) != m_PartyIdByPlayerId.end())
	{
		return;
	}

	auto inviterPartyIter = m_PartyIdByPlayerId.find(inviterId);
	uint32_t partyId = inviterPartyIter != m_PartyIdByPlayerId.end() ? inviterPartyIter->second : 0u;

	if (0u == partyId)
	{
		partyId = m_iNextPartyId++;
		m_PartyMembersByPartyId[partyId] = {inviterId};
		m_PartyIdByPlayerId[inviterId] = partyId;
	}
	else if (m_PartyMembersByPartyId[partyId].size() >= MAX_PARTY_MEMBERS)
	{
		return;
	}

	m_PartyMembersByPartyId[partyId].push_back(responderId);
	m_PartyIdByPlayerId[responderId] = partyId;

	Broadcast_PartyRoster(partyId);
}

// 주요 호출 · CGameRoom::Handle_PartyInviteRespond, CGameRoom::Remove_FromParty
void CGameRoom::Broadcast_PartyRoster(const uint32_t partyId)
{
	const auto membersIter = m_PartyMembersByPartyId.find(partyId);

	if (membersIter == m_PartyMembersByPartyId.end())
	{
		return;
	}

	S2C_PARTY_ROSTER message{};

	// 판단 1. 파티 명단은 현재 방에 남은 멤버로 구성한다. 저장해 둔 멤버 ID마다 실제 플레이어를 찾아 직업과 이름을 스냅숏에 담는다.
	for (const PLAYER_ID memberId : membersIter->second)
	{
		const auto playerIter = m_Players.find(memberId);

		if (playerIter == m_Players.end())
		{
			continue;
		}

		PARTY_ROSTER_MEMBER member{};
		member.iNetEntityId = playerIter->second.iNetEntityId;
		member.strNickname = playerIter->second.strNickName;
		member.eCharacterClass = playerIter->second.eCharacterClass;
		member.eControlKind = playerIter->second.eControlKind;
		message.Members.push_back(std::move(member));
	}

	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return;
	}

	for (const PLAYER_ID memberId : membersIter->second)
	{
		const auto playerIter = m_Players.find(memberId);

		if (playerIter == m_Players.end())
		{
			continue;
		}

		const shared_ptr<CClientSession> session = Find_Session(playerIter->second.iSessionId);

		if (nullptr != session && !session->Send_Frame(PACKET_TYPE::S2C_PARTY_ROSTER, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_RAID_ENTRY_PROPOSE를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 호출 · CGameRoom::Handle_InteractTrigger
void CGameRoom::Handle_RaidEntryPropose(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_RAID_ENTRY_PROPOSE& request)
{
	// 30Hz 기준 30초 미응답이면 tick 루프가 TIMEOUT으로 닫는다.
	constexpr uint32_t VOTE_TIMEOUT_TICKS = 30u * 30u;

	const bool islandEntry = request.eTarget == RAID_ENTRY_TARGET::MAHARAKA;
	const bool islandReturn = request.eTarget == RAID_ENTRY_TARGET::MAHARAKA_RETURN;

	if ((islandReturn ? m_eWorldId != WORLD_ID::MAHARAKA : m_eWorldId != WORLD_ID::BERN) ||
		request.eTarget >= RAID_ENTRY_TARGET::END)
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

	if (playerIter == m_Players.end())
	{
		return;
	}

	const SERVER_PLAYER& proposer = playerIter->second;

	if (0u == proposer.iCurrentHp || PLAYER_ACTION_STATE::NONE != proposer.eAction ||
		INVALID_SESSION_ID == proposer.iSessionId || CHARACTER_CLASS_ID::END == proposer.eCharacterClass ||
		proposer.strNickName.empty())
	{
		return;
	}

	if (islandEntry || islandReturn)
	{
		const char* expected = islandEntry ? "island.dock.to.maharaka" : "island.exit.to.bern";
		const auto* dock = Find_Placement(expected);

		if (request.strNpcPlacementId != expected || !dock || !dock->isEnabled ||
			!CServerTriggerSystem::Contains_Placement(*dock, proposer))
		{
			return;
		}
	}
	else if (!Is_PlayerNearValtanEntryNpc(proposer, request.strNpcPlacementId))
	{
		return;
	}

	// 판단 1. 한 플레이어는 동시에 하나의 열린 proposal에만 속한다.
	for (const RAID_ENTRY_PROPOSAL& openVote : m_RaidEntryProposals)
	{
		if (ranges::find(openVote.Voters, proposerId) != openVote.Voters.end())
		{
			return;
		}
	}

	uint32_t partyId = 0u;
	vector<PLAYER_ID> voters{proposerId};
	const auto partyIdIter = m_PartyIdByPlayerId.find(proposerId);

	if (partyIdIter != m_PartyIdByPlayerId.end())
	{
		const auto membersIter = m_PartyMembersByPartyId.find(partyIdIter->second);

		if (membersIter != m_PartyMembersByPartyId.end() && membersIter->second.size() > 1u)
		{
			// 파티 발의는 리더(members.front())만 가능. 비리더는 조용히 거절한다
			// (Client UI가 입장하기를 리더에게만 노출하므로 정상 경로에서 오지 않는다).
			if (membersIter->second.front() != proposerId)
			{
				return;
			}

			partyId = partyIdIter->second;
			voters = membersIter->second;
		}
	}

	RAID_ENTRY_PROPOSAL proposal{};
	proposal.iProposalId = m_iNextRaidEntryProposalId++;

	if (0u == m_iNextRaidEntryProposalId)
	{
		m_iNextRaidEntryProposalId = 1u;
	}

	proposal.iPartyId = partyId;
	proposal.iRequestSequence = request.iRequestSequence;
	proposal.eTarget = request.eTarget;
	proposal.strNpcPlacementId = request.strNpcPlacementId;
	proposal.Voters = voters;
	proposal.iDeadlineTick = m_iServerTick + VOTE_TIMEOUT_TICKS;

	S2C_RAID_ENTRY_PROMPT prompt{};
	prompt.iProposalId = proposal.iProposalId;
	prompt.iProposerNetEntityId = proposer.iNetEntityId;
	prompt.eTarget = proposal.eTarget;
	prompt.strProposerNickname = proposer.strNickName;
	CPacketWriter promptWriter;

	if (!Write_Message(promptWriter, prompt))
	{
		return;
	}

	for (const PLAYER_ID memberId : proposal.Voters)
	{
		const auto memberPlayerIter = m_Players.find(memberId);

		if (memberPlayerIter == m_Players.end())
		{
			continue;
		}

		const shared_ptr<CClientSession> session = Find_Session(memberPlayerIter->second.iSessionId);

		if (nullptr != session && !session->Send_Frame(PACKET_TYPE::S2C_RAID_ENTRY_PROMPT, promptWriter.Get_Buffer()))
		{
			session->Request_Close();
		}
	}

	m_RaidEntryProposals.push_back(std::move(proposal));
	Broadcast_RaidEntryVote(m_RaidEntryProposals.back(), false, RAID_ENTRY_VOTE_RESULT::END);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_RAID_ENTRY_RESPOND를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_CharacterAdmission(ServerGameplayContractTests_CharacterAdmission.cpp), CServerGameplayContractRunner::Run_MaharakaAI(ServerGameplayContractTests_MaharakaAI.cpp)
void CGameRoom::Handle_RaidEntryRespond(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_RAID_ENTRY_RESPOND& request)
{
	const auto sessionIter = m_PlayerIdBySessionId.find(sessionId);

	if (sessionIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const PLAYER_ID responderId = sessionIter->second;

	auto proposalIter = m_RaidEntryProposals.begin();

	// 판단 1. 응답을 보낸 플레이어가 참여한 제안을 찾아야 의사 표시를 올바른 입장 투표로 연결할 수 있다.
	for (; proposalIter != m_RaidEntryProposals.end(); ++proposalIter)
	{
		const RAID_ENTRY_PROPOSAL& p = *proposalIter;

		if (p.iProposalId == request.iProposalId)
		{
			break;
		}
	}

	if (proposalIter == m_RaidEntryProposals.end())
	{
		return;
	}

	if (std::find(proposalIter->Voters.begin(), proposalIter->Voters.end(), responderId) == proposalIter->Voters.end())
	{
		return;
	}

	if (!request.bAccepted)
	{
		Close_RaidEntryVote(*proposalIter, RAID_ENTRY_VOTE_RESULT::DECLINED);
		return;
	}

	if (std::find(proposalIter->Accepted.begin(), proposalIter->Accepted.end(), responderId) ==
		proposalIter->Accepted.end())
	{
		proposalIter->Accepted.push_back(responderId);
	}

	if (proposalIter->Accepted.size() >= proposalIter->Voters.size())
	{
		Close_RaidEntryVote(*proposalIter, RAID_ENTRY_VOTE_RESULT::ALL_ACCEPTED);
	}
	else
	{
		Broadcast_RaidEntryVote(*proposalIter, false, RAID_ENTRY_VOTE_RESULT::END);
	}
}

// 주요 호출 · CGameRoom::Cancel_RaidEntryProposalsInvolving, CGameRoom::Expire_RaidEntryProposals
void CGameRoom::Close_RaidEntryVote(RAID_ENTRY_PROPOSAL& proposal, const LostArk::Shared::RAID_ENTRY_VOTE_RESULT result)
{
	RAID_ENTRY_VOTE_RESULT finalResult = result;

	if (RAID_ENTRY_VOTE_RESULT::ALL_ACCEPTED == result)
	{
		const bool islandEntry = proposal.eTarget == RAID_ENTRY_TARGET::MAHARAKA;
		const bool islandReturn = proposal.eTarget == RAID_ENTRY_TARGET::MAHARAKA_RETURN;
		const WORLD_ID targetWorld =
			islandEntry    ? WORLD_ID::MAHARAKA
			: islandReturn ? WORLD_ID::BERN
						   : (proposal.eTarget == RAID_ENTRY_TARGET::KOUKUSAYDON ? WORLD_ID::KOUKUSAYDON_ARENA
																				 : WORLD_ID::VALTAN_ARENA);
		const auto* dock = (islandEntry || islandReturn) ? Find_Placement(proposal.strNpcPlacementId) : nullptr;
		const auto leader = proposal.Voters.empty() ? m_Players.end() : m_Players.find(proposal.Voters.front());
		const bool dockValid =
			!(islandEntry || islandReturn) ||
			(dock && leader != m_Players.end() && CServerTriggerSystem::Contains_Placement(*dock, leader->second));

		// 판단 1. 수락 완료와 실제 stage 사이에 멤버가 unavailable해졌으면 전송하지 않고
		// CANCELLED로 낮춰 전원이 Bern에 남게 한다(부분 이동 금지).
		if (!dockValid || !Stage_PartyWorldTransfer(
							  proposal.Voters,
							  targetWorld,
							  proposal.iRequestSequence,
							  (islandEntry || islandReturn) ? string{} : proposal.strNpcPlacementId,
							  islandReturn ? "island.return.sea.landing" : string{}))
		{
			finalResult = RAID_ENTRY_VOTE_RESULT::CANCELLED;
		}
	}

	Broadcast_RaidEntryVote(proposal, true, finalResult);

	const uint32_t closedId = proposal.iProposalId;

	const auto closed = ranges::remove(m_RaidEntryProposals, closedId, &RAID_ENTRY_PROPOSAL::iProposalId);

	m_RaidEntryProposals.erase(closed.begin(), closed.end());
}

// 주요 호출 · CGameRoom::Close_RaidEntryVote, CGameRoom::Handle_RaidEntryPropose
void CGameRoom::Broadcast_RaidEntryVote(
	const RAID_ENTRY_PROPOSAL& proposal, const bool bClosed, const LostArk::Shared::RAID_ENTRY_VOTE_RESULT result)
{
	S2C_RAID_ENTRY_VOTE message{};
	message.iProposalId = proposal.iProposalId;
	message.iAccepted = static_cast<uint8_t>(proposal.Accepted.size());
	message.iTotal = static_cast<uint8_t>(proposal.Voters.size());
	message.bClosed = bClosed;
	// 판단 1. 투표가 닫혔을 때만 최종 판정을 전달한다. 진행 중 방송에 앞선 투표의 종료 사유가 섞이지 않게 한다.
	message.eResult = bClosed ? result : RAID_ENTRY_VOTE_RESULT::END;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return;
	}

	for (const PLAYER_ID memberId : proposal.Voters)
	{
		const auto playerIter = m_Players.find(memberId);

		if (playerIter == m_Players.end())
		{
			continue;
		}

		const shared_ptr<CClientSession> session = Find_Session(playerIter->second.iSessionId);

		if (nullptr != session && !session->Send_Frame(PACKET_TYPE::S2C_RAID_ENTRY_VOTE, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp)
void CGameRoom::Expire_RaidEntryProposals()
{
	// Close_RaidEntryVote가 벡터를 수정하므로 만료 id를 먼저 모은 뒤 닫는다.
	vector<uint32_t> expiredIds;

	for (const RAID_ENTRY_PROPOSAL& p : m_RaidEntryProposals)
	{
		// 판단 1. 현재 틱이 마감에 닿은 제안 ID만 먼저 모은다. 목록 순회 중 투표를 닫아 다음 제안을 건너뛰는 일을 막는다.
		if (m_iServerTick >= p.iDeadlineTick)
		{
			expiredIds.push_back(p.iProposalId);
		}
	}

	for (const uint32_t id : expiredIds)
	{
		const auto it = ranges::find(
			m_RaidEntryProposals.begin(),
			m_RaidEntryProposals.end(),
			id,
			&RAID_ENTRY_PROPOSAL::iProposalId);

		if (it != m_RaidEntryProposals.end())
		{
			Close_RaidEntryVote(*it, RAID_ENTRY_VOTE_RESULT::TIMEOUT);
		}
	}
}

// 호출 · CGameRoom::Leave(GameRoom_Admission.cpp)
void CGameRoom::Cancel_RaidEntryProposalsInvolving(const LostArk::Shared::PLAYER_ID playerId)
{
	vector<uint32_t> ids;

	for (const RAID_ENTRY_PROPOSAL& p : m_RaidEntryProposals)
	{
		// 판단 1. 떠난 플레이어가 실제 유권자로 들어간 제안만 취소 대상으로 모은다. 같은 방의 독립적인 다른 입장 투표는 계속 진행한다.
		if (std::find(p.Voters.begin(), p.Voters.end(), playerId) != p.Voters.end())
		{
			ids.push_back(p.iProposalId);
		}
	}

	for (const uint32_t id : ids)
	{
		const auto it = ranges::find(
			m_RaidEntryProposals.begin(),
			m_RaidEntryProposals.end(),
			id,
			&RAID_ENTRY_PROPOSAL::iProposalId);

		if (it != m_RaidEntryProposals.end())
		{
			Close_RaidEntryVote(*it, RAID_ENTRY_VOTE_RESULT::CANCELLED);
		}
	}
}

// 호출 · CGameRoom::Close_RaidEntryVote
bool CGameRoom::Stage_PartyWorldTransfer(
	const vector<LostArk::Shared::PLAYER_ID>& batchMemberIds,
	const LostArk::Shared::WORLD_ID targetWorldId,
	const uint32_t requestSequence,
	const string& raidReturnNpcPlacementId,
	const string& spawnPlacementOverrideId)
{
	// 판단 1. 이동할 멤버가 없으면 파티 전환 한 묶음을 구성할 수 없다. 리더와 목적지 준비에 들어가기 전에 실패를 반환한다.
	if (batchMemberIds.empty())
	{
		return false;
	}

	const auto leaderIter = m_Players.find(batchMemberIds.front());

	if (leaderIter == m_Players.end())
	{
		return false;
	}

	const SERVER_PLAYER& leader = leaderIter->second;

	SERVER_WORLD_TRANSFER_REQUEST transfer{};
	transfer.iSessionId = leader.iSessionId;
	transfer.eTargetWorldId = targetWorldId;
	transfer.strRaidReturnNpcPlacementId = raidReturnNpcPlacementId;
	transfer.strSpawnPlacementOverrideId = spawnPlacementOverrideId;
	transfer.CarriedInventory = leader.Inventory;
	transfer.CarriedPurse = leader.Purse;
	transfer.eCharacterClass = leader.eCharacterClass;
	transfer.strNickName = leader.strNickName;
	transfer.iVoiceType = leader.iVoiceType;
	transfer.strAppearanceJson = leader.strAppearanceJson;
	transfer.iHonorTitleId = leader.iHonorTitleId;
	transfer.iPartyRequestSequence = requestSequence;

	for (const PLAYER_ID memberId : batchMemberIds)
	{
		const auto memberIter = m_Players.find(memberId);

		if (memberIter == m_Players.end() || CHARACTER_CLASS_ID::END == memberIter->second.eCharacterClass ||
			memberIter->second.strNickName.empty() ||
			((m_eWorldId == WORLD_ID::MAHARAKA || targetWorldId == WORLD_ID::MAHARAKA) &&
			 (!memberIter->second.iCurrentHp || memberIter->second.eAction != PLAYER_ACTION_STATE::NONE)))
		{
			return false;
		}

		// 대기 중인 단독 신청과 파티 명단 모두에서 같은 세션의 중복 이동을 막는다.
		const SESSION_ID memberSessionId = memberIter->second.iSessionId;

		for (const SERVER_WORLD_TRANSFER_REQUEST& pending : m_PendingWorldTransfers)
		{
			const auto& batch = pending.PartyBatchSessionIds;

			if (pending.iSessionId == memberSessionId || ranges::find(batch, memberSessionId) != batch.end())
			{
				return false;
			}
		}

		if (m_eWorldId == WORLD_ID::MAHARAKA || targetWorldId == WORLD_ID::MAHARAKA || batchMemberIds.size() > 1u)
		{
			transfer.PartyBatchSessionIds.push_back(memberIter->second.iSessionId);
		}
	}

	m_PendingWorldTransfers.push_back(std::move(transfer));

	return true;
}

// 호출 · CGameRoom::Handle_RaidEntryPropose
bool CGameRoom::Is_PlayerNearValtanEntryNpc(const SERVER_PLAYER& player, const string& npcPlacementId) const
{
	// Handle_ConfirmNpcEntry의 VALTAN_ENTRY_GUIDE_NPCS와 같은 placement 집합. 여기서는
	// proximity만 검증하고, target world는 NPC가 아니라 propose의 eTarget이 소유한다.
	static constexpr const char* GUIDE_NPC_PLACEMENT_IDS[] = {"npc.bern.beda.guide", "npc.bern.aylara"};
	constexpr float INTERACTION_RADIUS = 3.f;

	// 판단 1. 허용된 입장 안내 NPC의 stable ID부터 확인한다. 가까이 있다는 이유만으로 임의의 베른 NPC가 발탄 입장을 열 수 없게 한다.
	if (ranges::find(GUIDE_NPC_PLACEMENT_IDS, npcPlacementId) == std::end(GUIDE_NPC_PLACEMENT_IDS))
	{
		return false;
	}

	auto entityIter = m_WorldEntities.begin();

	for (; entityIter != m_WorldEntities.end(); ++entityIter)
	{
		const SERVER_WORLD_ENTITY& entity = *entityIter;

		if (WORLD_BOOTSTRAP_KIND::NPC == entity.eKind && entity.strPlacementId == npcPlacementId)
		{
			break;
		}
	}

	if (m_WorldEntities.end() == entityIter)
	{
		return false;
	}

	const float deltaX = player.fPositionX - entityIter->fPositionX;
	const float deltaZ = player.fPositionZ - entityIter->fPositionZ;

	return deltaX * deltaX + deltaZ * deltaZ <= INTERACTION_RADIUS * INTERACTION_RADIUS;
}

// 주요 호출 · CGameRoom::Handle_DebugWorldPlayback, CGameRoom::Activate_TriggerTarget(GameRoom.cpp)
bool CGameRoom::Broadcast_WorldSequencePlay(
	const string& instanceId,
	const float playbackSpeed,
	const float positionOffsetX,
	const float positionOffsetY,
	const float positionOffsetZ,
	const uint32_t durationMs,
	const string& targetSequenceInstanceId,
	const LostArk::Shared::WORLD_SEQUENCE_OPERATION operation)
{
	// 게시된 레이드의 첫 입장 월드 연출은 저작된 전체 Sequence로
	// 교체한다. 다른 월드 재생은 기존 경로에서 진행한다.
	if (m_eWorldId == WORLD_ID::KOUKUSAYDON_ARENA &&
		(operation == WORLD_SEQUENCE_OPERATION::PLAY || operation == WORLD_SEQUENCE_OPERATION::REPLAY))
	{
		const auto* gate = m_GameplayCatalog.Active().Find_KoukuRaidGate("GATE1");

		// 판단 1. 관문 입장 전용 시퀀스를 요청하면 레이드가 이미 실행 중인지, 시작할 참가자가 있는지 확인한다. 일반 월드 시퀀스처럼 다시 틀어 관문 상태와 어긋나지 않게 한다.
		if (gate && !gate->strEntrySequenceInstanceId.empty() && gate->strEntrySequenceInstanceId == instanceId)
		{
			if (m_KoukuRaid.Is_Running() || m_Players.empty())
			{
				return false;
			}

			const SESSION_ID owner = m_Players.begin()->second.iSessionId;
			C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST request;
			request.eWorldId = m_eWorldId;
			request.eOperation = KOUKUSAYDON_RAID_OPERATION::START;

			const auto priorSequence = m_KoukuRaid.Last_RequestSequence(owner);

			if (priorSequence == (numeric_limits<uint32_t>::max)())
			{
				return false;
			}

			request.iRequestSequence = priorSequence + 1u;
			request.strStartGateId = gate->strGateId;
			request.ExpectedGameplayRevision = m_GameplayCatalog.Get_ActiveRevision();
			request.iActionSourceRevision =
				CKoukuSaydonBrain::Resolve_ProductSourceRevision(m_GameplayCatalog.Active());
			request.iSequenceSourceRevision = gate->iSequenceRevision;
			string reason;

			if (!Begin_KoukuRaidPreparation(owner, request, reason))
			{
				m_strStatus = reason;
				return false;
			}

			m_KoukuRaid.Get_Run().strEntryTriggerSequenceId = instanceId;
			return true;
		}
	}

	// 판단 2. 세이돈의 동작은 저작 패턴이 소유한다. 폐기한 트리거의 재생 요청은 플레이어 상태나
	// 방송을 바꾸기 전에 거부하되, 구버전 Client의 연출을 정리하는 STOP은 받는다.
	if ((operation == WORLD_SEQUENCE_OPERATION::PLAY || operation == WORLD_SEQUENCE_OPERATION::REPLAY) &&
		(instanceId == "world.sequence.instance.original_kouku" ||
		 targetSequenceInstanceId == "world.sequence.instance.original_kouku"))
	{
		m_strStatus = "Legacy Saydon cutscene is retired; use the authored Sequence Pattern";
		return false;
	}

	S2C_WORLD_SEQUENCE_PLAY message{};
	const bool waterpang = m_eWorldId == WORLD_ID::MAHARAKA && instanceId == MAHARAKA_WATERPANG_INTRO_INSTANCE;

	if (waterpang)
	{
		// 판단 3. 재입장이나 디버그 재생 요청으로 이미 진행 중인 아레나 세션이 처음부터 시작되지 않게 한다.
		if (operation != WORLD_SEQUENCE_OPERATION::PLAY)
		{
			return false;
		}

		if (m_MaharakaWaterpangIntro)
		{
			return true;
		}

		message.iServerTick = m_iServerTick;
		message.iStartTick = m_iServerTick + MAHARAKA_WATERPANG_COUNTDOWN_TICKS;

		if (!message.iStartTick)
		{
			++message.iStartTick;
		}
	}

	message.eOperation = operation;
	message.strSequenceInstanceId = instanceId;
	message.strTargetSequenceInstanceId = targetSequenceInstanceId;
	message.iDurationMs = durationMs;
	message.fPlaybackSpeed = playbackSpeed;
	message.fPositionOffsetX = positionOffsetX;
	message.fPositionOffsetY = positionOffsetY;
	message.fPositionOffsetZ = positionOffsetZ;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	if (waterpang)
	{
		m_MaharakaWaterpangIntro = message;
		// 이 시점부터 경기가 출연자를 제어한다. 디버그 강제 이벤트는 예약과 함께 끝낸다.
		m_MaharakaWaterpangDebugEvent.reset();
	}

	for (const auto& [playerId, player] : m_Players)
	{
		(void)playerId;

		const shared_ptr<CClientSession> session = Find_Session(player.iSessionId);

		if (nullptr != session && !session->Send_Frame(PACKET_TYPE::S2C_WORLD_SEQUENCE_PLAY, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}

	return true;
}

bool CGameRoom::Play_DebugWorldSequence(const bool replay, const string& id)
{
	const auto& ids = m_WorldBootstrap.Get_SequenceInstanceIds();

	if (std::find(ids.begin(), ids.end(), id) == ids.end())
	{
		return false;
	}

	return Broadcast_WorldSequencePlay(
		id,
		1.f,
		0.f,
		0.f,
		0.f,
		0u,
		{},
		replay ? WORLD_SEQUENCE_OPERATION::REPLAY : WORLD_SEQUENCE_OPERATION::PLAY);
}

bool CGameRoom::Activate_DebugTriggerTarget(
	LostArk::Shared::PLAYER_ID playerId, bool replay, WORLD_TRIGGER_ACTION_KIND kind, const string& id)
{
	// 판단 1. 재생 대상은 시퀀스의 재생·재시작 경로를 쓰고, 스폰 그룹은 실제 생성 경로를 쓴다. 같은 디버그 버튼이라도 대상 종류가 서로 다른 상태를 변경한다.
	if (kind == WORLD_TRIGGER_ACTION_KIND::PLAY_SEQUENCE)
	{
		return Play_DebugWorldSequence(replay, id);
	}

	if (kind == WORLD_TRIGGER_ACTION_KIND::ACTIVATE_SPAWN_GROUP)
	{
		return Activate_SpawnGroupFromTrigger(id);
	}

	if (kind == WORLD_TRIGGER_ACTION_KIND::ACTIVATE_ENCOUNTER)
	{
		return Activate_Encounter(id);
	}

	if (kind == WORLD_TRIGGER_ACTION_KIND::CLAIM_CARD_MAZE_TELESCOPE)
	{
		return Begin_CardMaze(playerId);
	}

	return false;
}

LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT CGameRoom::Execute_DebugWorldPlayback(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request)
{
	using Result = DEBUG_WORLD_PLAYBACK_RESULT;
	using Op = DEBUG_WORLD_PLAYBACK_OPERATION;
#ifndef _DEBUG
	// 판단 1. Release에서는 Workbench의 방 참가자 배치만 연다. 기존 월드 trigger/sequence
	// 강제 재생은 Debug 전용으로 남기고 요청 sequence도 소비하지 않는다.
	if (request.eOperation != Op::PLACE_ROOM_PLAYER)
	{
		return Result::DISABLED;
	}
#endif
	MAHARAKA_WATERPANG_EVENT_KIND waterpangKind{};
	const bool waterpangDebug =
		m_eWorldId == WORLD_ID::MAHARAKA && Find_MaharakaWaterpangDebugKind(request.strTargetId, waterpangKind);

	if (request.eWorldId != m_eWorldId ||
		(!waterpangDebug && m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA && m_eWorldId != WORLD_ID::VALTAN_ARENA))
	{
		return Result::WRONG_WORLD;
	}

	const auto playerId = m_PlayerIdBySessionId.find(sessionId);

	if (playerId == m_PlayerIdBySessionId.end())
	{
		return Result::INVALID_PLAYER;
	}

	const auto player = m_Players.find(playerId->second);

	if (player == m_Players.end() || !player->second.iCurrentHp)
	{
		return Result::INVALID_PLAYER;
	}

	auto& last = m_WorldPlaybackRequestSequences[sessionId];

	if (request.iRequestSequence <= last)
	{
		return Result::STALE_REQUEST;
	}

	last = request.iRequestSequence;

	if (waterpangDebug)
	{
		return request.eOperation == Op::PLAY_SEQUENCE ? Start_MaharakaWaterpangDebugEvent(request.strTargetId)
													   : Result::INVALID_TARGET;
	}

	if (request.eOperation == Op::PLACE_ROOM_PLAYER)
	{
		return Apply_DebugRoomPlayerArrival(sessionId, request);
	}
#ifdef _DEBUG
	const bool replay = request.eOperation == Op::REPLAY_TRIGGER || request.eOperation == Op::REPLAY_SEQUENCE;

	// 판단 2. 트리거 재생은 즉시 프레임만 보내는 명령과 달리 실제 트리거를 평가해 이동 요청도 만들 수 있다. 재생·재재생의 판정 결과를 확인한 후 전달한다.
	if (request.eOperation == Op::PLAY_TRIGGER || request.eOperation == Op::REPLAY_TRIGGER)
	{
		vector<SERVER_WORLD_TRANSFER_REQUEST> transfers;

		const auto verdict = m_ServerTriggerSystem.Debug_Activate(
			*this,
			playerId->second,
			request.strTargetId,
			replay,
			m_Players,
			m_iServerTick ? m_iServerTick : 1u,
			transfers);

		for (auto& transfer : transfers)
		{
			if ((std::ranges::find(
					 m_PendingWorldTransfers,
					 transfer.iSessionId,
					 &SERVER_WORLD_TRANSFER_REQUEST::iSessionId) == m_PendingWorldTransfers.end()))
			{
				m_PendingWorldTransfers.push_back(std::move(transfer));
			}
		}

		return verdict;
	}
	const auto& ids = m_WorldBootstrap.Get_SequenceInstanceIds();
	if (std::find(ids.begin(), ids.end(), request.strTargetId) == ids.end())
	{
		return Result::INVALID_TARGET;
	}
	if (request.eOperation == Op::STOP_SEQUENCE)
	{
		Broadcast_WorldSequencePlay(request.strTargetId, 1.f, 0.f, 0.f, 0.f, 0u, {}, WORLD_SEQUENCE_OPERATION::STOP);
	}
	else if (!Play_DebugWorldSequence(replay, request.strTargetId))
	{
		return Result::INVALID_TARGET;
	}
	return Result::ACCEPTED;
#else
	return Result::DISABLED;
#endif
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_DEBUG_WORLD_PLAYBACK를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_DebugWorldPlayback(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request)
{
	S2C_DEBUG_WORLD_PLAYBACK_RESULT result{
		request.iRequestSequence,
		request.eWorldId,
		request.eOperation,
		DEBUG_WORLD_PLAYBACK_RESULT::DISABLED,
		request.strTargetId};

	result.eResult = Execute_DebugWorldPlayback(sessionId, request);

	const auto session = Find_Session(sessionId);
	CPacketWriter writer;

	if (session && Write_Message(writer, result) &&
		!session->Send_Frame(PACKET_TYPE::S2C_DEBUG_WORLD_PLAYBACK_RESULT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

// 같은 배치 명령을 다시 수신하면 처음 확정한 도착 결과를 돌려준다.
static DEBUG_WORLD_PLAYBACK_RESULT Record_PlayerArrival(
	map<string, DEBUG_WORLD_PLAYBACK_RESULT>& occurrences,
	const string& occurrenceId,
	const DEBUG_WORLD_PLAYBACK_RESULT result)
{
	occurrences.emplace(occurrenceId, result);
	return result;
}

// 호출 · CGameRoom::Handle_DebugWorldPlayback
LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT CGameRoom::Apply_DebugRoomPlayerArrival(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request)
{
	using Result = DEBUG_WORLD_PLAYBACK_RESULT;

	if (m_eWorldId != WORLD_ID::KOUKUSAYDON_ARENA || request.eWorldId != m_eWorldId)
	{
		return Result::WRONG_WORLD;
	}

	CPacketWriter validation;

	if (request.eOperation != DEBUG_WORLD_PLAYBACK_OPERATION::PLACE_ROOM_PLAYER ||
		!Write_Message(validation, request) || !request.strTargetId.starts_with("KOUKUSAYDON_G1_PATTERN_") ||
		!request.strOccurrenceId.starts_with(request.strTargetId + "."))
	{
		return Result::INVALID_TARGET;
	}

	const auto requesterId = m_PlayerIdBySessionId.find(sessionId);
	const auto requester =
		requesterId == m_PlayerIdBySessionId.end() ? m_Players.end() : m_Players.find(requesterId->second);
	const auto requesterSession = Find_Session(sessionId);

	if (requester == m_Players.end() || requester->second.iSessionId != sessionId || !requester->second.iCurrentHp ||
		!requesterSession || !requesterSession->Is_Open() || requesterSession->Is_Closing())
	{
		return Result::INVALID_PLAYER;
	}

	auto& run = m_RoomPlayerArrivalRuns[sessionId];

	if (request.iRunEpoch < run.iEpoch)
	{
		return Result::STALE_REQUEST;
	}

	if (request.iRunEpoch == run.iEpoch && request.strTargetId != run.strRootPatternId)
	{
		return Result::INVALID_TARGET;
	}

	if (request.iRunEpoch > run.iEpoch)
	{
		ROOM_PLAYER_ARRIVAL_RUN staged;
		staged.iEpoch = request.iRunEpoch;
		staged.strRootPatternId = request.strTargetId;

		// 판단 1. m_Players는 고정 PlayerId 순서다. 퇴장·입장 후에는 예전 슬롯을 다시 조회하지 않는다.
		for (const auto& [id, player] : m_Players)
		{
			const auto binding = m_PlayerIdBySessionId.find(player.iSessionId);
			const auto connection = Find_Session(player.iSessionId);

			if (binding != m_PlayerIdBySessionId.end() && binding->second == id && connection &&
				connection->Is_Open() && !connection->Is_Closing())
			{
				staged.Players.emplace_back(id, player.iSessionId);
			}

			if (staged.Players.size() == 4u)
			{
				break;
			}
		}

		run = std::move(staged);
	}

	if (const auto done = run.Occurrences.find(request.strOccurrenceId); done != run.Occurrences.end())
	{
		return done->second == Result::ACCEPTED ? Result::ALREADY_USED : done->second;
	}

	if (run.Occurrences.size() >= 128u)
	{
		return Result::INVALID_TARGET;
	}

	if (request.iRoomPlayerSlot >= run.Players.size())
	{
		return Record_PlayerArrival(run.Occurrences, request.strOccurrenceId, Result::SKIPPED_PLAYER);
	}

	const auto [targetId, targetSessionId] = run.Players[request.iRoomPlayerSlot];
	const auto target = m_Players.find(targetId);
	const auto binding = m_PlayerIdBySessionId.find(targetSessionId);
	const auto connection = Find_Session(targetSessionId);

	if (target == m_Players.end() || target->second.iSessionId != targetSessionId ||
		binding == m_PlayerIdBySessionId.end() || binding->second != targetId || !connection ||
		!connection->Is_Open() || connection->Is_Closing())
	{
		return Record_PlayerArrival(run.Occurrences, request.strOccurrenceId, Result::SKIPPED_PLAYER);
	}

	C2S_DEBUG_TELEPORT_TO_POSITION position{};
	position.eWorldId = m_eWorldId;
	position.fPositionX = request.fPositionX;
	position.fPositionY = request.fPositionY;
	position.fPositionZ = request.fPositionZ;
	SERVER_NAV_POINT ground{};
	const auto verdict = Validate_DebugTeleportDestination(target->second, position, ground);

	if (verdict != DEBUG_TELEPORT_RESULT::ACCEPTED)
	{
		m_strStatus = "Sequence room player arrival rejected by teleport validation: " +
					  std::to_string(static_cast<unsigned>(verdict));

		const Result result =
			verdict == DEBUG_TELEPORT_RESULT::REJECTED_PLAYER_STATE ? Result::INVALID_PLAYER : Result::ACTION_REJECTED;

		return Record_PlayerArrival(run.Occurrences, request.strOccurrenceId, result);
	}

	// 실제 상태를 바꾸기 전에 같은 순간이동 검사기로 이 참가자와 도착점을 확인했다.
	Reset_PlayerForDebugTeleport(target->second);
	target->second.fPositionX = ground.x;
	target->second.fPositionY = ground.y;
	target->second.fPositionZ = ground.z;
	Update_MarioControlState(target->second);
	m_strStatus = "Sequence room player arrival committed for slot " + std::to_string(request.iRoomPlayerSlot + 1u);

	return Record_PlayerArrival(run.Occurrences, request.strOccurrenceId, Result::ACCEPTED);
}

// 호출 · CGameRoom::Update_TriggersAndTransfers(GameRoom_FixedTick.cpp)
void CGameRoom::Send_InteractPrompt(const SERVER_INTERACT_PROMPT_EDGE& edge)
{
	const auto player = m_Players.find(edge.iPlayerId);

	// 판단 1. 상호작용 안내는 현재 방의 실제 플레이어에게만 전송한다. 대상이 이미 떠났으면 별도의 프롬프트나 세션 조회를 만들지 않는다.
	if (m_Players.end() == player)
	{
		return;
	}

	const shared_ptr<CClientSession> session = Find_Session(player->second.iSessionId);

	if (nullptr == session)
	{
		return;
	}

	S2C_INTERACT_PROMPT message{};
	message.strTriggerPlacementId = edge.strTriggerPlacementId;
	message.bAvailable = edge.bAvailable;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return;
	}

	if (!session->Send_Frame(PACKET_TYPE::S2C_INTERACT_PROMPT, writer.Get_Buffer()))
	{
		session->Request_Close();
	}
}

// 호출 · CGameRoom::Handle_DebugWorldPlayback, CGameRoom::Activate_TriggerTarget(GameRoom.cpp)
bool CGameRoom::Activate_SpawnGroupFromTrigger(const string& spawnGroupId)
{
	return m_SpawnGroupRuntime.Activate_Repeat(*this, spawnGroupId);
}

// 호출 · CGameRoom::Leave(GameRoom_Admission.cpp)
void CGameRoom::Remove_FromParty(const LostArk::Shared::PLAYER_ID playerId)
{
	const auto partyIdIter = m_PartyIdByPlayerId.find(playerId);

	// 판단 1. 파티에 가입하지 않은 플레이어에게는 제거할 멤버십이 없다. 같은 퇴장 통지가 반복돼도 다른 파티의 명단을 건드리지 않는다.
	if (partyIdIter == m_PartyIdByPlayerId.end())
	{
		return;
	}

	const uint32_t partyId = partyIdIter->second;

	m_PartyIdByPlayerId.erase(partyIdIter);

	const auto membersIter = m_PartyMembersByPartyId.find(partyId);

	if (membersIter == m_PartyMembersByPartyId.end())
	{
		return;
	}

	vector<LostArk::Shared::PLAYER_ID>& members = membersIter->second;
	members.erase(std::remove(members.begin(), members.end(), playerId), members.end());

	if (members.empty())
	{
		m_PartyMembersByPartyId.erase(membersIter);
		return;
	}

	Broadcast_PartyRoster(partyId);
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_ROOM_PING를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
// 검사 호출 · CServerGameplayContractRunner::Run_RoomPing(ServerGameplayContractTests_SessionTransport.cpp)
void CGameRoom::Handle_RoomPing(const SESSION_ID sessionId, const LostArk::Shared::C2S_ROOM_PING& request)
{
	const auto binding = m_PlayerIdBySessionId.find(sessionId);

	// 판단 1. 해당 세션의 방 바인딩과 요청 월드가 일치해야 핑의 송신자를 확정할 수 있다. 다른 방의 위치 표시를 현재 참여자에게 방송하지 않는다.
	if (binding == m_PlayerIdBySessionId.end() || request.eWorldId != m_eWorldId)
	{
		return;
	}

	const auto sender = m_Players.find(binding->second);

	if (sender == m_Players.end() || sender->second.iSessionId != sessionId)
	{
		return;
	}

	auto& player = sender->second;
	CPacketWriter validated;

	if (!Write_Message(validated, request) ||
		!Is_NewerSequence(request.iClientSequence, player.iLastRoomPingSequence) || !player.iCurrentHp ||
		!player.isCombatReady || player.eAction == PLAYER_ACTION_STATE::DEAD)
	{
		return;
	}

	player.iLastRoomPingSequence = request.iClientSequence;

	const auto tick = m_iServerTick ? m_iServerTick : 1u;

	if (player.iLastRoomPingTick && Elapsed_ServerTicksSkippingReservedZero(player.iLastRoomPingTick, tick) < 8u)
	{
		return;
	}

	SERVER_NAV_POINT ground;

	if (!m_ServerNavigation.Sample_Position(request.fPositionX, request.fPositionZ, ground, request.fPositionY))
	{
		return;
	}

	S2C_ROOM_PING message;
	message.eWorldId = m_eWorldId;
	message.iFromNetEntityId = player.iNetEntityId;
	message.iClientSequence = request.iClientSequence;
	message.fPositionX = ground.x;
	message.fPositionY = ground.y;
	message.fPositionZ = ground.z;
	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return;
	}

	player.iLastRoomPingTick = tick;

	for (const auto& [id, recipient] : m_Players)
	{
		if (const auto session = Find_Session(recipient.iSessionId);
			session && !session->Send_Frame(PACKET_TYPE::S2C_ROOM_PING, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}
}

// 룸 worker가 ServerPacketRouter.cpp의 Apply_RoomMessage를 통해 C2S_CHAT를 전달한다. 세션 ID는 연결에서, 요청 값은 큐에서 받는다.
void CGameRoom::Handle_Chat(const SESSION_ID sessionId, const LostArk::Shared::C2S_CHAT& request)
{
	const auto senderPlayerIdIter = m_PlayerIdBySessionId.find(sessionId);

	if (senderPlayerIdIter == m_PlayerIdBySessionId.end())
	{
		return;
	}

	const auto senderIter = m_Players.find(senderPlayerIdIter->second);

	if (senderIter == m_Players.end())
	{
		return;
	}

	S2C_CHAT message{};
	message.iFromNetEntityId = senderIter->second.iNetEntityId;
	message.strFromNickname = senderIter->second.strNickName;
	message.strText = request.strText;
	Guide_ChatCommand(senderIter->second, request.strText);

	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return;
	}

	// 판단 1. 송신자를 포함한 현재 방의 모든 구성원에게
	// 전송한다. 자기 말풍선도 Handle_Chat의
	// 같은 방송을 수신해 그린다.
	for (const auto& [playerId, player] : m_Players)
	{
		const shared_ptr<CClientSession> session = Find_Session(player.iSessionId);

		if (nullptr != session && !session->Send_Frame(PACKET_TYPE::S2C_CHAT, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}
}

// 호출 · CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
void CGameRoom::Update_MaharakaWaterpangHazards(SERVER_PLAYER& player, const uint32_t updateTick)
{
	if (m_eWorldId != WORLD_ID::MAHARAKA || !updateTick || !player.iCurrentHp || !player.isCombatReady ||
		player.TriggerMove.isActive || player.bWaterpangLaunch || player.eAction == PLAYER_ACTION_STATE::DEAD ||
		player.eAction == PLAYER_ACTION_STATE::FALLING)
	{
		return;
	}

	MAHARAKA_WATERPANG_EVENT_SAMPLE event{};

	if (!Sample_MaharakaWaterpangNow(updateTick, event))
	{
		return;
	}

	// 판단 1. 아레나 갑판과 부두에 선 몸체만 참가한다. 수영장과 해안은 범위 밖이다.
	if (!m_ServerNavigation.Is_Loaded() || !Is_MaharakaWaterpangArenaFootprint(player.fPositionX, player.fPositionZ) ||
		!m_ServerNavigation.Is_PointWalkableInRegion(
			MAHARAKA_WATERPANG_REGION_ID,
			player.fPositionX,
			player.fPositionZ,
			player.fPositionY))
	{
		return;
	}

	const float bodyRadius = WorldCollision::PLAYER_HALF_EXTENT_X;
	SERVER_WORLD_TO_PLAYER_HIT hit{};
	hit.iServerTick = updateTick;
	hit.bIgnoreCounter = true;
	hit.bForcePush = true;
	hit.bUsePushDirection = true;
	hit.bKnockdown = true;

	if (MAHARAKA_WATERPANG_EVENT_KIND::WATERFALL != event.eKind)
	{
		if (!event.bFiring ||
			(player.iWaterpangCannonHitTick && static_cast<int32_t>(updateTick - player.iWaterpangCannonHitTick) <
												   static_cast<int32_t>(MAHARAKA_WATERPANG_CANNON_HIT_INTERVAL_TICKS)))
		{
			return;
		}

		constexpr float degreesToRadians = 3.14159265358979f / 180.f;
		const float jetX = std::sin(event.fCannonYawDegrees * degreesToRadians);
		const float jetZ = std::cos(event.fCannonYawDegrees * degreesToRadians);
		const float x = player.fPositionX - MAHARAKA_WATERPANG_CANNON_X;
		const float z = player.fPositionZ - MAHARAKA_WATERPANG_CANNON_Z;
		const float along = x * jetX + z * jetZ;
		const float across = x * jetZ - z * jetX;

		if (std::abs(along) > MAHARAKA_WATERPANG_CANNON_HALF_LENGTH_M + bodyRadius ||
			std::abs(across) > MAHARAKA_WATERPANG_CANNON_HALF_WIDTH_M + bodyRadius)
		{
			return;
		}

		// 물줄기는 대포에서 멀어지는 자체 직선 방향으로 몸체를 민다.
		const float sign = along < 0.f ? -1.f : 1.f;
		hit.fSourceX = MAHARAKA_WATERPANG_CANNON_X;
		hit.fSourceZ = MAHARAKA_WATERPANG_CANNON_Z;
		hit.fPushDirectionX = jetX * sign;
		hit.fPushDirectionZ = jetZ * sign;
		hit.fPushRangeM = MAHARAKA_WATERPANG_CANNON_PUSH_M;
		hit.iPushMs = MAHARAKA_WATERPANG_CANNON_PUSH_MS;
		player.iWaterpangCannonHitTick = updateTick;
	}
	else
	{
		if (event.iElapsedTicks != MAHARAKA_WATERPANG_WATERFALL_HIT_TICK &&
			event.iElapsedTicks != MAHARAKA_WATERPANG_WATERFALL_SECOND_HIT_TICK)
		{
			return;
		}

		// 폭포 범위는 노란 중앙 원판에 한정한다. 보라색 블록 고리·수영장·해안·부두는 비워 둔다.
		const float x = player.fPositionX - MAHARAKA_WATERPANG_CANNON_X;
		const float z = player.fPositionZ - MAHARAKA_WATERPANG_CANNON_Z;
		const float radius = std::sqrt(x * x + z * z);

		if (radius > MAHARAKA_WATERPANG_WATERFALL_HIT_RADIUS_M || player.fPositionY < MAHARAKA_WATERPANG_DECK_MIN_Y_M)
		{
			return;
		}

		// 원본 파동은 모코코 전방 3.2m 지점을 기준으로 반경 2.5m 안쪽에 2.30초, 나머지에 2.46초에 도달한다.
		float faceX = MAHARAKA_WATERPANG_CANNON_X - MAHARAKA_WATERPANG_MOKOMOKO_X;
		float faceZ = MAHARAKA_WATERPANG_CANNON_Z - MAHARAKA_WATERPANG_MOKOMOKO_Z;
		const float faceLength = std::sqrt(faceX * faceX + faceZ * faceZ);
		faceX /= faceLength;
		faceZ /= faceLength;

		const float originX = MAHARAKA_WATERPANG_MOKOMOKO_X + faceX * MAHARAKA_WATERPANG_WATERFALL_ORIGIN_FORWARD_M;
		const float originZ = MAHARAKA_WATERPANG_MOKOMOKO_Z + faceZ * MAHARAKA_WATERPANG_WATERFALL_ORIGIN_FORWARD_M;
		const bool innerWave = std::hypot(player.fPositionX - originX, player.fPositionZ - originZ) <=
							   MAHARAKA_WATERPANG_WATERFALL_INNER_WAVE_M;

		if (innerWave != (event.iElapsedTicks == MAHARAKA_WATERPANG_WATERFALL_HIT_TICK))
		{
			return;
		}

		// 전장 중심에서 멀어지는 방향으로 밀고, 대포와 위치가 겹치면 모코코의 전방을 사용한다.
		float directionX = radius < 0.3f ? faceX : x / radius;
		float directionZ = radius < 0.3f ? faceZ : z / radius;
		constexpr float degreesToRadians = 3.14159265358979f / 180.f;
		float pierDegrees[2]{};
		uint32_t pierCount = 0u;

		for (const char* pierId : {"jump1", "jump2"})
		{
			if (const auto* pier = Find_Placement(pierId))
			{
				pierDegrees[pierCount++] = std::atan2(
											   pier->fPositionX - MAHARAKA_WATERPANG_CANNON_X,
											   pier->fPositionZ - MAHARAKA_WATERPANG_CANNON_Z) /
										   degreesToRadians;
			}
		}

		/* 비행 끝점이 외곽 반경을 넘고 점프 부두에 놓이지 않도록
		   한다. 끝점 방향이 부두의 반각 안에 있으면 그
		   부두에서 멀어지는 쪽으로 2도씩 돌린다. */
		float distance = MAHARAKA_WATERPANG_WATERFALL_LAUNCH_M;

		for (uint32_t attempt = 0u; attempt < 60u; ++attempt)
		{
			const float along = x * directionX + z * directionZ;
			const float exitRadius = MAHARAKA_WATERPANG_WATERFALL_EXIT_RADIUS_M;
			distance =
				(std::max)(MAHARAKA_WATERPANG_WATERFALL_LAUNCH_M,
						   -along +
							   std::sqrt((std::max)(0.f, along * along + exitRadius * exitRadius - radius * radius)));

			const float endDegrees =
				std::atan2(x + directionX * distance, z + directionZ * distance) / degreesToRadians;
			float turnDegrees = 0.f;

			for (uint32_t pier = 0u; pier < pierCount; ++pier)
			{
				const float offDegrees = std::remainder(endDegrees - pierDegrees[pier], 360.f);

				if (std::abs(offDegrees) < MAHARAKA_WATERPANG_PIER_HALF_ANGLE_DEGREES)
				{
					turnDegrees = offDegrees < 0.f ? -2.f : 2.f;
				}
			}

			if (0.f == turnDegrees)
			{
				break;
			}

			const float turned = std::atan2(directionX, directionZ) + turnDegrees * degreesToRadians;
			directionX = std::sin(turned);
			directionZ = std::cos(turned);
		}

		hit.fSourceX = MAHARAKA_WATERPANG_CANNON_X;
		hit.fSourceZ = MAHARAKA_WATERPANG_CANNON_Z;
		hit.fPushDirectionX = directionX;
		hit.fPushDirectionZ = directionZ;
		hit.fPushRangeM = distance;
		hit.iPushMs = MAHARAKA_WATERPANG_WATERFALL_LAUNCH_MS;
		hit.bPushBallistic = true;
		hit.bPushCanLeaveArena = true;
		hit.fPushHeightM = MAHARAKA_WATERPANG_WATERFALL_LAUNCH_HEIGHT_M;
	}

	// 이 경기의 원본 행에는 피해가 없어 두 공격 모두 이동만 적용한다.
	const auto result =
		CServerCombatHitRuntime::Apply_WorldToPlayer(player, hit, m_GameplayCatalog, m_TickDamageEvents);

	// 판단 2. 폭포 발사가 실제로 비행을 시작한 몸체에만 강제 워터팡 낙하를 적용한다.
	if (MAHARAKA_WATERPANG_EVENT_KIND::WATERFALL == event.eKind && SERVER_COMBAT_HIT_RESULT::LANDED == result &&
		player.bKnockbackBallistic && player.fKnockbackRemainingSeconds > 0.f)
	{
		player.bWaterpangLaunch = true;
	}
}

// 호출 · CGameRoom::Update_MaharakaWaterpangHazards
bool CGameRoom::Sample_MaharakaWaterpangNow(
	const uint32_t tick, LostArk::Shared::MAHARAKA_WATERPANG_EVENT_SAMPLE& out) const
{
	if (m_eWorldId != WORLD_ID::MAHARAKA)
	{
		return false;
	}

	// 디버그 강제 이벤트 실행 중에는 정규 일정을 대신한다. Client도 같은 기준으로 시간을 샘플링한다.
	MAHARAKA_WATERPANG_EVENT_KIND kind{};

	if (m_MaharakaWaterpangDebugEvent &&
		Find_MaharakaWaterpangDebugKind(m_MaharakaWaterpangDebugEvent->strSequenceInstanceId, kind) &&
		Sample_MaharakaWaterpangDebugEvent(kind, m_MaharakaWaterpangDebugEvent->iStartTick, tick, out))
	{
		return true;
	}

	return m_MaharakaWaterpangIntro && Sample_MaharakaWaterpangEvent(
										   static_cast<int32_t>(tick - m_MaharakaWaterpangIntro->iStartTick),
										   m_MaharakaWaterpangIntro->iStartTick,
										   out);
}

// 주요 호출 · CGameRoom::Try_StartMaharakaWaterGunSkill, CGameRoom::Update_MaharakaWaterGunShots
bool CGameRoom::Is_MaharakaWaterpangArmed(const SERVER_PLAYER& player) const
{
	// 워터팡 구역에 서 있으면 입장 연출 시작 틱부터 장착한다. 전장 밖으로 밀리거나
	// 넘어지면 낙하가 끝날 때까지 유지하고 방이 비면 경기 상태를 초기화한다.
	return WORLD_ID::MAHARAKA == m_eWorldId && m_MaharakaWaterpangIntro &&
		   Has_ReachedServerTick(m_iServerTick, m_MaharakaWaterpangIntro->iStartTick) &&
		   (player.bWaterpangFall || PLAYER_ACTION_STATE::KNOCKDOWN == player.eAction ||
			(m_ServerNavigation.Is_Loaded() &&
			 Is_MaharakaWaterpangArenaFootprint(player.fPositionX, player.fPositionZ) &&
			 m_ServerNavigation.Is_PointWalkableInRegion(
				 MAHARAKA_WATERPANG_REGION_ID,
				 player.fPositionX,
				 player.fPositionZ,
				 player.fPositionY)));
}

// 호출 · CGameRoom::Update_MaharakaWaterpangMatch(GameRoom_MaharakaAI.cpp), CGameRoom::Execute_PlayerSkill(GameRoom_PlayerCommands.cpp)
bool CGameRoom::Try_StartMaharakaWaterGunSkill(SERVER_PLAYER& player, const LostArk::Shared::C2S_USE_SKILL& command)
{
	const MAHARAKA_WATERGUN_SKILL* const skill = Find_MaharakaWaterGunSkill(command.iSkillId);

	// 판단 1. 이동은 계속 허용한다. 몸체의 동작을 이미 점유한 상태에서만 시전을 거부한다.
	if (nullptr == skill || !Is_MaharakaWaterpangArmed(player) || 0u == player.iCurrentHp ||
		PLAYER_ACTION_STATE::NONE != player.eAction || player.fKnockbackRemainingSeconds > 0.f ||
		player.bWaterpangFall || player.bPatternBound || player.TriggerMove.isActive ||
		!Is_NewerSequence(command.iClientSequence, player.iLastSkillSequence) ||
		(0u != player.iSilenceEndTick && !Has_ReachedServerTick(m_iServerTick, player.iSilenceEndTick)))
	{
		return false;
	}

	const uint32_t startTick = (numeric_limits<uint32_t>::max)() == m_iServerTick ? 1u : m_iServerTick + 1u;

	// 판단 2. 동작은 하나씩 수행하므로 이전 시전 클립이 끝난 뒤 새 시전을 허용한다.
	if (0u != player.iWaterGunCastEndTick && static_cast<int32_t>(player.iWaterGunCastEndTick - startTick) > 0)
	{
		return false;
	}

	const auto cooldown = player.CooldownEndTickBySkillId.find(skill->iSkillId);

	if (cooldown != player.CooldownEndTickBySkillId.end() && static_cast<int32_t>(cooldown->second - startTick) > 0)
	{
		return false;
	}

	player.iLastSkillSequence = command.iClientSequence;
	player.iWaterGunSkillId = skill->iSkillId;
	player.iWaterGunCastTick = startTick;
	player.iWaterGunCastEndTick =
		Add_ServerTicksSkippingReservedZero(startTick, Get_MaharakaWaterGunTicks(skill->iActionMs));

	if (0u != skill->iCooldownMs)
	{
		player.CooldownEndTickBySkillId.insert_or_assign(
			skill->iSkillId,
			Add_ServerTicksSkippingReservedZero(startTick, Get_MaharakaWaterGunTicks(skill->iCooldownMs)));
	}

	if (MAHARAKA_WATERGUN_KIND::SPEED_BUFF == skill->eKind)
	{
		player.iWaterGunSpeedEndTick =
			Add_ServerTicksSkippingReservedZero(startTick, Get_MaharakaWaterGunTicks(skill->iBuffMs));
		player.fWaterGunSpeedScale = skill->fBuffSpeedScale;
		return true;
	}

	// 정지 중이면 조준 방향을 바라보고 보행 중이면 경로 방향을 유지한다.
	const float aimX = command.fAimX - player.fPositionX;
	const float aimZ = command.fAimZ - player.fPositionZ;
	const float aimDistance = std::sqrt(aimX * aimX + aimZ * aimZ);

	if (!player.hasMoveGoal && aimDistance > 0.1f)
	{
		player.fYawDegrees = std::atan2(aimX, aimZ) * RADIANS_TO_DEGREES;
	}

	for (uint32_t index = 0u; index < skill->iProjectileCount; ++index)
	{
		MAHARAKA_WATERGUN_SHOT shot{};
		shot.iOwnerId = player.iPlayerId;
		shot.iSkillId = skill->iSkillId;
		shot.iSourceNetEntityId = player.iNetEntityId;
		shot.iSpawnTick = Add_ServerTicksSkippingReservedZero(startTick, Get_MaharakaWaterGunTicks(skill->iSpawnMs));
		shot.iProjectileIndex = index;
		shot.fAimDistanceM = (std::min)(skill->fMaxRangeM, (std::max)(aimDistance, 1.f));
		m_MaharakaWaterGunShots.push_back(std::move(shot));
	}

	return true;
}

// 호출 · CGameRoom::Update_PlayersAndCombatObjects(GameRoom_FixedTick.cpp)
void CGameRoom::Update_MaharakaWaterGunShots(const uint32_t updateTick)
{
	if (m_MaharakaWaterGunShots.empty())
	{
		return;
	}

	if (WORLD_ID::MAHARAKA != m_eWorldId)
	{
		m_MaharakaWaterGunShots.clear();
		return;
	}

	constexpr float fixedDeltaSeconds = 1.f / static_cast<float>(MAHARAKA_WATERPANG_TICK_HZ);
	const float bodyRadius = WorldCollision::PLAYER_HALF_EXTENT_X;

	for (MAHARAKA_WATERGUN_SHOT& shot : m_MaharakaWaterGunShots)
	{
		const MAHARAKA_WATERGUN_SKILL* const skill = Find_MaharakaWaterGunSkill(shot.iSkillId);
		const auto ownerIter = m_Players.find(shot.iOwnerId);

		if (nullptr == skill || m_Players.end() == ownerIter)
		{
			shot.bSpent = true;
			continue;
		}

		if (!shot.bLaunched)
		{
			if (!Has_ReachedServerTick(updateTick, shot.iSpawnTick))
			{
				continue;
			}

			const SERVER_PLAYER& owner = ownerIter->second;

			// 판단 1. 발사 알림 시점 전에 사망하거나 떨어진 사수는 발사하지 않는다.
			if (0u == owner.iCurrentHp || PLAYER_ACTION_STATE::DEAD == owner.eAction ||
				PLAYER_ACTION_STATE::FALLING == owner.eAction || owner.bWaterpangFall)
			{
				shot.bSpent = true;
				continue;
			}

			const auto launch = Sample_MaharakaWaterGunLaunch(
				*skill,
				shot.iProjectileIndex,
				owner.fPositionX,
				owner.fPositionY,
				owner.fPositionZ,
				owner.fYawDegrees);

			shot.bLaunched = true;
			shot.fDirX = launch.fDirX;
			shot.fDirZ = launch.fDirZ;
			shot.fX = launch.fX;
			shot.fY = owner.fPositionY;
			shot.fZ = launch.fZ;
			shot.fReachM = MAHARAKA_WATERGUN_KIND::GRENADE == skill->eKind
							   ? (std::min)(shot.fAimDistanceM, skill->fProjectileMaxDistanceM)
							   : (std::min)(skill->fProjectileMaxDistanceM, skill->fSpeedMps * skill->fLifeSeconds);

			auto transaction = m_CombatObjectRuntime.Begin_Transaction();
			string status;

			if (m_CombatObjectRuntime.Stage_WaterGunPresentation(
					transaction,
					owner,
					shot.iSkillId,
					m_GameplayCatalog,
					shot.iSpawnTick,
					status,
					shot.iProjectileIndex))
			{
				const auto visualId = transaction.Objects.back().iCombatObjectId;

				if (m_CombatObjectRuntime.Commit(std::move(transaction)))
				{
					shot.iVisualObjectId = visualId;
				}
			}
		}

		const float step = (std::min)(skill->fSpeedMps * fixedDeltaSeconds, shot.fReachM - shot.fTravelM);

		if (step > 0.f)
		{
			shot.fX += shot.fDirX * step;
			shot.fZ += shot.fDirZ * step;
			shot.fTravelM += step;
		}

		if (shot.iVisualObjectId)
		{
			float visualY = shot.fY + .75f;

			if (MAHARAKA_WATERGUN_KIND::GRENADE == skill->eKind)
			{
				// 원본 수류탄 높이는 60~90 cm이고 정점 비율은 0.4다.
				// 방이 범위가 제한된 구간별 포물선을 계산하고, 충돌은 지면에 도착했을 때 판정한다.
				const float progress = shot.fReachM > .0001f ? std::clamp(shot.fTravelM / shot.fReachM, 0.f, 1.f) : 1.f;
				const float u = progress <= .4f ? progress / .4f : (1.f - progress) / .6f;
				visualY = shot.fY + .75f * (2.f * u - u * u);
			}

			(void)m_CombatObjectRuntime.Set_OwnedVisualPosition(
				shot.iVisualObjectId,
				shot.iSourceNetEntityId,
				shot.iSpawnTick,
				shot.fX,
				visualY,
				shot.fZ);
		}

		const bool grenade = MAHARAKA_WATERGUN_KIND::GRENADE == skill->eKind;
		const bool landed = shot.fTravelM + 0.0001f >= shot.fReachM;

		// 판단 2. 던진 폭탄은 착지점에서만 폭발한다. 미사일은 비행 경로 위의 몸체도 검사한다.
		if (!grenade || landed)
		{
			const float reach = skill->fHitRadiusM + bodyRadius;

			for (auto& [targetId, target] : m_Players)
			{
				if (targetId == shot.iOwnerId || 0u == target.iCurrentHp || !target.isCombatReady ||
					!Is_MaharakaWaterpangArmed(target) ||
					std::find(shot.Struck.begin(), shot.Struck.end(), targetId) != shot.Struck.end() ||
					std::abs(target.fPositionY - shot.fY) > MAHARAKA_WATERGUN_HIT_HEIGHT_M)
				{
					continue;
				}

				const float deltaX = target.fPositionX - shot.fX;
				const float deltaZ = target.fPositionZ - shot.fZ;

				if (deltaX * deltaX + deltaZ * deltaZ > reach * reach)
				{
					continue;
				}

				SERVER_WORLD_TO_PLAYER_HIT hit{};
				hit.iServerTick = updateTick;
				hit.bIgnoreCounter = true;
				hit.fSourceX = shot.fX;
				hit.fSourceZ = shot.fZ;
				// 사람과 봇이 함께 사용하는 쿠크 레이저 밀치기 설정이다.
				hit.fPushRangeM = m_MaharakaAITuning.fKnockbackRangeM;
				hit.iPushMs = m_MaharakaAITuning.iKnockbackMs;
				hit.bForcePush = true;
				// 미사일은 비행 직선을 따라 밀고 폭발은 중심에서 바깥으로 민다.
				hit.bUsePushDirection = !grenade;
				hit.fPushDirectionX = shot.fDirX;
				hit.fPushDirectionZ = shot.fDirZ;
				// 이 경기의 원본 행에는 적용할 HP 피해값이 없다.
				(void)CServerCombatHitRuntime::Apply_WorldToPlayer(target, hit, m_GameplayCatalog, m_TickDamageEvents);
				shot.Struck.push_back(targetId);

				if (!grenade)
				{
					shot.bSpent = true;
					break;
				}
			}
		}

		if (landed)
		{
			shot.bSpent = true;
		}

		if (shot.bSpent && shot.iVisualObjectId)
		{
			const bool impact = grenade ? landed : !shot.Struck.empty();
			(void)m_CombatObjectRuntime.Finish_WaterGunPresentation(
				shot.iVisualObjectId,
				shot.iSourceNetEntityId,
				shot.iSpawnTick,
				updateTick,
				impact);
			shot.iVisualObjectId = INVALID_COMBAT_OBJECT_ID;
		}
	}

	for (const auto& shot : m_MaharakaWaterGunShots)
	{
		if (shot.bSpent && shot.iVisualObjectId)
		{
			(void)m_CombatObjectRuntime.Cancel_OwnedVisualObject(
				shot.iVisualObjectId,
				shot.iSourceNetEntityId,
				shot.iSpawnTick);
		}
	}

	const auto spent = ranges::remove(m_MaharakaWaterGunShots, true, &MAHARAKA_WATERGUN_SHOT::bSpent);

	m_MaharakaWaterGunShots.erase(spent.begin(), spent.end());
}

// 호출 · CGameRoom::Build_PlayerEntryFrames(GameRoom_Admission.cpp), CGameRoom::Advance_PlayerKnockback(GameRoom_PlayerSimulation.cpp)
bool CGameRoom::Is_MaharakaWaterpangDebugEventLive(const uint32_t tick) const
{
	MAHARAKA_WATERPANG_EVENT_KIND kind{};

	if (!m_MaharakaWaterpangDebugEvent ||
		!Find_MaharakaWaterpangDebugKind(m_MaharakaWaterpangDebugEvent->strSequenceInstanceId, kind))
	{
		return false;
	}

	// 이벤트 종료 뒤에도 비행 중인 발사·밀치기를 마칠 수 있도록 2초를 더 둔다.
	const uint32_t liveTicks =
		Get_MaharakaWaterpangEventTicks(Make_MaharakaWaterpangDebugEvent(kind)) + 2u * MAHARAKA_WATERPANG_TICK_HZ;
	const auto elapsed = static_cast<int32_t>(tick - m_MaharakaWaterpangDebugEvent->iStartTick);

	return elapsed >= 0 && static_cast<uint32_t>(elapsed) < liveTicks;
}

// 호출 · CGameRoom::Handle_DebugWorldPlayback
LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT CGameRoom::Start_MaharakaWaterpangDebugEvent(const string& instanceId)
{
	using Result = DEBUG_WORLD_PLAYBACK_RESULT;
#ifndef _DEBUG
	(void)instanceId;
	return Result::DISABLED;
#else
	MAHARAKA_WATERPANG_EVENT_KIND kind{};
	if (m_eWorldId != WORLD_ID::MAHARAKA || !Find_MaharakaWaterpangDebugKind(instanceId, kind))
	{
		return Result::INVALID_TARGET;
	}
	/* 첫 정규 이벤트 전까지는 카운트다운과 입장 연출이 출연자를 소유한다. 강제
	   이벤트가 입장 자세·카메라를 덮지 않도록 이 구간을 제외한다. */
	// 판단 1. 마하라카에서 이전 입장 연출이 아직 진행 중이면 디버그 시작을 거절한다. 겹쳐 실행된 이벤트가 같은 연출 상태를 교체하지 않게 한다.
	if (m_MaharakaWaterpangIntro &&
		!Has_ReachedServerTick(
			m_iServerTick,
			Add_ServerTicksSkippingReservedZero(
				m_MaharakaWaterpangIntro->iStartTick,
				MAHARAKA_WATERPANG_SCHEDULE.front().iStartSeconds * MAHARAKA_WATERPANG_TICK_HZ)))
	{
		return Result::ACTION_REJECTED;
	}
	S2C_WORLD_SEQUENCE_PLAY message{};
	message.eOperation = WORLD_SEQUENCE_OPERATION::PLAY;
	message.strSequenceInstanceId = instanceId;
	message.iServerTick = m_iServerTick;
	message.iStartTick = Add_ServerTicksSkippingReservedZero(m_iServerTick, MAHARAKA_WATERPANG_DEBUG_LEAD_TICKS);
	CPacketWriter writer;
	if (!Write_Message(writer, message))
	{
		return Result::ACTION_REJECTED;
	}
	// 다시 누르면 실행 중인 강제 이벤트를 교체하고 모든 Client가 새 발생 시점부터 재생한다.
	m_MaharakaWaterpangDebugEvent = message;
	for (const auto& [playerId, player] : m_Players)
	{
		(void)playerId;

		const shared_ptr<CClientSession> session = Find_Session(player.iSessionId);

		if (nullptr != session && !session->Send_Frame(PACKET_TYPE::S2C_WORLD_SEQUENCE_PLAY, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}
	return Result::ACCEPTED;
#endif
}

NS_END
