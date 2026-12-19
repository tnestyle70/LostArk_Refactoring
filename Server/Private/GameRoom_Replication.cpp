// 룸의 승인 결과·생성 및 제거 이벤트·플레이어와 월드 상태를 네트워크 메시지로 구성해 해당 세션에 전송한다.

#include "GameRoom.h"
#include "Server_Defines.h"
#include "ClientSession.h"
#include "ServerCombatHitRuntime.h"
#include "Network/PacketMessages.h"
#include "Network/PacketWriter.h"
#include "Gameplay/WorldCollisionContract.h"
#include "Gameplay/MaharakaWaterpangContract.h"
#include <cctype>
#include <cstdlib>
#include <new>
#include "GameRoom_Internal.h"

using namespace GameRoomDetail;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 검사 호출 · CServerGameplayContractRunner::Run_RevisionProtocol(ServerGameplayContractTests_RevisionProtocol.cpp)
bool CGameRoom::Send_Accepted(const shared_ptr<CClientSession>& session, const SERVER_PLAYER& player)
{
	S2C_ENTER_ACCEPTED message{};
	message.iProtocolVersion = NETWORK_PROTOCOL_VERSION;
	message.eWorldId = m_eWorldId;
	message.iPlayerId = player.iPlayerId;
	message.iNetEntityId = player.iNetEntityId;
	message.ActiveGameplayRevision = m_GameplayCatalog.Get_ActiveRevision();

	// 판단 1. 새 접속자는 방이 계속 참조하는 게임 데이터 버전도 알아야 한다. 그 목록을 구성할 수 없으면 입장 승인을 전송하지 않는다.
	if (!Build_RequiredPinnedGameplayRevisions(message.RequiredPinnedGameplayRevisions))
	{
		return false;
	}

	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_ENTER_ACCEPTED, writer.Get_Buffer());
}

// 호출 · CGameRoom::Join(GameRoom_Admission.cpp)
bool CGameRoom::Send_EnterRejected(
	const shared_ptr<CClientSession>& session, const LostArk::Shared::ENTER_WORLD_REJECTION_REASON reason)
{
	S2C_ENTER_REJECTED message{};
	message.iProtocolVersion = NETWORK_PROTOCOL_VERSION;
	message.eWorldId = m_eWorldId;
	message.eReason = reason;
	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_ENTER_REJECTED, writer.Get_Buffer());
}

// 호출 · CGameRoom::Broadcast_Spawned
bool CGameRoom::Send_Spawned(const shared_ptr<CClientSession>& session, const SERVER_PLAYER& player)
{
	S2C_PLAYER_SPAWNED message{};
	message.iPlayerId = player.iPlayerId;
	message.iNetEntityId = player.iNetEntityId;
	message.eCharacterClass = player.eCharacterClass;
	message.eControlKind = player.eControlKind;
	message.strWaterpangNpcArchetypeId = player.strWaterpangNpcArchetypeId;
	message.strNickName = player.strNickName;
	message.iVoiceType = player.iVoiceType;
	message.strAppearanceJson = player.strAppearanceJson;
	message.fPositionX = player.fPositionX;
	message.fPositionY = player.fPositionY;
	message.fPositionZ = player.fPositionZ;
	message.fYawDegrees = player.fYawDegrees;
	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_PLAYER_SPAWNED, writer.Get_Buffer());
}

// 주요 호출 · CGameRoom::Send_WorldEntitySpawned, CGameRoom::Build_PlayerEntryFrames(GameRoom_Admission.cpp)
bool CGameRoom::Build_WorldEntitySpawnedPayload(const SERVER_WORLD_ENTITY& entity, vector<uint8_t>& outPayload)
{
	S2C_WORLD_ENTITY_SPAWNED message{};
	message.iNetEntityId = entity.iNetEntityId;
	message.iOwnerBossNetEntityId = entity.iOwnerBossNetEntityId;
	message.eKind = To_NetworkKind(entity.eKind);
	message.strArchetypeId = entity.strArchetypeId;
	message.strEncounterId = entity.strEncounterId;
	message.strPlacementId = entity.strPlacementId;
	message.strActionId = entity.strActionId;
	message.fPositionX = entity.fPositionX;
	message.fPositionY = entity.fPositionY;
	message.fPositionZ = entity.fPositionZ;
	message.fYawDegrees = entity.fYawDegrees;
	message.fCollisionRadius = entity.fCollisionRadius;
	message.PinnedDefinitionRevision = entity.PinnedDefinitionRevision;
	CPacketWriter writer;

	// 판단 1. 출현 개체 메시지가 전송 규격에 담겨야 호출자가 payload로 쓸 수 있다. 직렬화 오류는 출력 완성 전에 되돌린다.
	if (!Write_Message(writer, message))
	{
		return false;
	}

	outPayload = writer.Get_Buffer();

	return true;
}

// 호출 · CGameRoom::Broadcast_WorldEntitySpawned, CGameRoom::Handle_SpawnWorldEntity(GameRoom_PartyWorld.cpp)
bool CGameRoom::Send_WorldEntitySpawned(const shared_ptr<CClientSession>& session, const SERVER_WORLD_ENTITY& entity)
{
	vector<uint8_t> payload;

	return nullptr != session && Build_WorldEntitySpawnedPayload(entity, payload) &&
		   session->Send_Frame(LostArk::Shared::PACKET_TYPE::S2C_WORLD_ENTITY_SPAWNED, payload);
}

// 호출 · CGameRoom::Broadcast_WorldEntityDespawned
bool CGameRoom::Send_WorldEntityDespawned(
	const shared_ptr<CClientSession>& session,
	const LostArk::Shared::NET_ENTITY_ID netEntityId,
	const LostArk::Shared::WORLD_ENTITY_DESPAWN_REASON reason)
{
	S2C_WORLD_ENTITY_DESPAWNED message{};
	message.iNetEntityId = netEntityId;
	message.eReason = reason;
	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_WORLD_ENTITY_DESPAWNED, writer.Get_Buffer());
}

// 지정 세션에 이미 구성한 전투 오브젝트 생성 메시지를 기록해 송신 큐에 전달하는 함수다.
bool CGameRoom::Send_CombatObjectSpawned(
	const shared_ptr<CClientSession>& session, const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawned)
{
	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, spawned) &&
		   session->Send_Frame(PACKET_TYPE::S2C_COMBAT_OBJECT_SPAWNED, writer.Get_Buffer());
}

// 호출 · CGameRoom::Handle_SpawnWorldEntity(GameRoom_PartyWorld.cpp)
bool CGameRoom::Send_WorldEntitySpawnResult(
	const shared_ptr<CClientSession>& session,
	const string& placementId,
	const LostArk::Shared::WORLD_ENTITY_SPAWN_RESULT result,
	const LostArk::Shared::NET_ENTITY_ID netEntityId)
{
	S2C_WORLD_ENTITY_SPAWN_RESULT message{};
	message.strPlacementId = placementId;
	message.eResult = result;
	message.iNetEntityId = netEntityId;
	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_WORLD_ENTITY_SPAWN_RESULT, writer.Get_Buffer());
}

// 호출 · CGameRoom::Handle_ValtanTest(GameRoom_ValtanTest.cpp)
bool CGameRoom::Send_ValtanTestResult(
	const shared_ptr<CClientSession>& session,
	const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request,
	const LostArk::Shared::VALTAN_TEST_RESULT result,
	const uint32_t currentHealthBar)
{
	S2C_VALTAN_TEST_RESULT message{};
	message.iRequestSequence = request.iRequestSequence;
	message.eOperation = request.eOperation;
	message.iTargetHealthBar = request.iTargetHealthBar;
	message.eResult = result;
	message.iCurrentHealthBar = currentHealthBar;
	message.strBossPlacementId = request.strBossPlacementId;
	message.strPatternId = request.strPatternId;
	message.iPredecessorRoomTestEpoch = request.iPredecessorRoomTestEpoch;
	message.iPredecessorPatternSequence = request.iPredecessorPatternSequence;
	message.iExpectedNextRequestSequence = request.iExpectedNextRequestSequence;
	message.ExpectedDefinitionRevision = request.ExpectedDefinitionRevision;
	message.ReplacementDefinitionRevision = request.ReplacementDefinitionRevision;
	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_VALTAN_TEST_RESULT, writer.Get_Buffer());
}

// 호출 · CGameRoom::Handle_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp)
bool CGameRoom::Send_KoukuSaydonPatternTestResult(
	const shared_ptr<CClientSession>& session,
	const LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& message)
{
	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT, writer.Get_Buffer());
}

// 호출 · CGameRoom::Handle_ValtanPatternFlowStart(GameRoom_ValtanTest.cpp), CGameRoom::Handle_ValtanPatternFlowStopAfterCurrent(GameRoom_ValtanTest.cpp)
bool CGameRoom::Send_ValtanPatternFlowResult(
	const shared_ptr<CClientSession>& session,
	const uint32_t commandSequence,
	const LostArk::Shared::VALTAN_PATTERN_FLOW_COMMAND command,
	const LostArk::Shared::VALTAN_PATTERN_FLOW_RESULT result,
	const string& flowId,
	const string& flowRevision,
	const uint32_t roomFlowEpoch,
	const LostArk::Shared::GameplayDataRevision& pinnedRevision,
	const string& reason)
{
	S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT message{};
	message.iCommandSequence = commandSequence;
	message.eCommand = command;
	message.eResult = result;
	message.strFlowId = flowId;
	message.strFlowRevision = flowRevision;
	message.iRoomFlowEpoch = roomFlowEpoch;
	message.PinnedDefinitionRevision = pinnedRevision;
	message.strReason = reason;
	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT, writer.Get_Buffer());
}

// 호출 · CGameRoom::Handle_ChangeCharacterClass(GameRoom_PlayerCommands.cpp)
bool CGameRoom::Send_CharacterClassChangeResult(
	const shared_ptr<CClientSession>& session,
	const LostArk::Shared::C2S_CHANGE_CHARACTER_CLASS& request,
	const LostArk::Shared::CHARACTER_CLASS_CHANGE_RESULT result,
	const CHARACTER_CLASS_ID activeClass)
{
	S2C_CHARACTER_CLASS_CHANGE_RESULT message{};
	message.iClientSequence = request.iClientSequence;
	message.eResult = result;
	message.eRequestedClass = request.eCharacterClass;
	message.eActiveClass = activeClass;
	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_CHARACTER_CLASS_CHANGE_RESULT, writer.Get_Buffer());
}

// 주요 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp), CGameRoom::Handle_BuyItems(GameRoom_Inventory.cpp)
bool CGameRoom::Send_InventorySnapshot(
	const shared_ptr<CClientSession>& session, const uint32_t requestSequence, const SERVER_PLAYER& player)
{
	S2C_INVENTORY_SNAPSHOT message{};
	message.iRequestSequence = requestSequence;
	message.Items = player.Inventory;
	message.iSilver = player.Purse.iSilver;
	message.iGold = player.Purse.iGold;
	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_INVENTORY_SNAPSHOT, writer.Get_Buffer());
}

// 호출 · CGameRoom::Broadcast_Despawned
bool CGameRoom::Send_Despawned(
	const shared_ptr<CClientSession>& session,
	const LostArk::Shared::NET_ENTITY_ID netEntityId,
	const LostArk::Shared::PLAYER_DESPAWN_REASON reason)
{
	S2C_PLAYER_DESPAWNED message{};
	message.iNetEntityId = netEntityId;
	message.eReason = reason;
	CPacketWriter writer;

	return nullptr != session && Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_PLAYER_DESPAWNED, writer.Get_Buffer());
}

// 호출 · CGameRoom::Reset_ValtanTestState(GameRoom_ValtanTest.cpp)
bool CGameRoom::Send_WorldDestructionFullSync(const shared_ptr<CClientSession>& session)
{
	// 판단 1. 월드 파괴 그룹의 전체 상태는 발탄 경기장에서 동기화한다. 다른 월드는 이 부가 메시지 없이 입장 동기화를 계속한다.
	if (WORLD_ID::VALTAN_ARENA != m_eWorldId)
	{
		return true;
	}

	if (nullptr == session || !m_WorldDestructionRuntime.Is_Initialized())
	{
		return false;
	}

	S2C_WORLD_DESTRUCTION_FULL_SYNC message{};
	message.strCombatRuntimeRevision = m_WorldDestructionBootstrap.Get_CombatRuntimeRevision();
	message.iServerTick = 0u == m_iServerTick ? 1u : m_iServerTick;
	message.iEncounterEpoch = m_WorldDestructionRuntime.Get_EncounterEpoch();

	for (const WORLD_DESTRUCTION_GROUP_STATE& state : m_WorldDestructionRuntime.Get_GroupStates())
	{
		message.GroupStates.push_back(To_NetworkDestructionState(state));
	}

	message.Diagnostics = Build_WorldDestructionDiagnostics();
	CPacketWriter writer;

	return Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_WORLD_DESTRUCTION_FULL_SYNC, writer.Get_Buffer());
}

// 주요 호출 · CGameRoom::Broadcast_WorldDestructionDelta, CGameRoom::Send_WorldDestructionFullSync
LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_DIAGNOSTICS CGameRoom::Build_WorldDestructionDiagnostics() const
{
	LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_DIAGNOSTICS diagnostics{};
	diagnostics.iActiveWallCollisionCount =
		static_cast<uint32_t>(m_ServerCollisionSystem.Get_ActivePlayerBlockingCount());
	diagnostics.iActiveNavBlockerRegionCount = static_cast<uint32_t>(m_ServerNavigation.Get_ActiveBlockerRegionCount());
	diagnostics.iNavigationRevision = m_ServerNavigation.Get_Revision();
	diagnostics.iLastEventSequence =
		// 판단 1. 다음 이벤트 번호가 0이면 이전 번호를 계산해도 유효한 순번이 없다. 진단값에 부호 없는 뺄셈으로 큰 번호가 생기지 않게 한다.
		0u == m_iNextWorldDestructionEventSequence ? 0u : m_iNextWorldDestructionEventSequence - 1u;

	return diagnostics;
}

// 호출 · CGameRoom::Join(GameRoom_Admission.cpp), CGameRoom::Spawn_MaharakaWaterpangAI(GameRoom_MaharakaAI.cpp)
void CGameRoom::Broadcast_Spawned(const SERVER_PLAYER& player, const SESSION_ID exceptSessionId)
{
	for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
	{
		(void)playerId;

		// 판단 1. 출현을 이미 따로 통지받을 세션은 방송에서 제외해 같은 플레이어의 출현 프레임을 중복 전송하지 않는다.
		if (sessionId == exceptSessionId)
		{
			continue;
		}

		const shared_ptr<CClientSession> session = Find_Session(sessionId);

		if (nullptr != session && !Send_Spawned(session, player))
		{
			session->Request_Close();
		}
	}
}

// 호출 · CGameRoom::Leave(GameRoom_Admission.cpp), CGameRoom::Clear_MaharakaWaterpangAI(GameRoom_MaharakaAI.cpp)
void CGameRoom::Broadcast_Despawned(
	const LostArk::Shared::NET_ENTITY_ID netEntityId, const LostArk::Shared::PLAYER_DESPAWN_REASON reason)
{
	for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
	{
		(void)playerId;

		const shared_ptr<CClientSession> session = Find_Session(sessionId);

		// 판단 1. 퇴장 통지가 누락되면 상대 플레이어가 사라진 사실을 수신자가 알 수 없다. 해당 세션을 닫아 틀린 목록으로 진행하지 않게 한다.
		if (nullptr != session && !Send_Despawned(session, netEntityId, reason))
		{
			session->Request_Close();
		}
	}
}

// 주요 호출 · CGameRoom::Spawn_GatePlacement(GameRoom_GateProgress.cpp), CGameRoom::Commit_KoukuMechanicTriggers(GameRoom_KoukuMechanics.cpp)
void CGameRoom::Broadcast_WorldEntitySpawned(const SERVER_WORLD_ENTITY& entity)
{
	for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
	{
		(void)playerId;

		const shared_ptr<CClientSession> session = Find_Session(sessionId);

		// 판단 1. 월드 개체 출현을 전송하지 못한 세션만 닫는다. 다른 접속자에게도 같은 개체를 알릴 수 있도록 순회는 계속한다.
		if (nullptr != session && !Send_WorldEntitySpawned(session, entity))
		{
			session->Request_Close();
		}
	}
}

// 주요 호출 · CGameRoom::Handle_DespawnAllWorldEntities(GameRoom_Inventory.cpp), CGameRoom::Despawn_KoukuSaydonArenaDebugEntities(GameRoom_Inventory.cpp)
void CGameRoom::Broadcast_WorldEntityDespawned(
	const LostArk::Shared::NET_ENTITY_ID netEntityId, const LostArk::Shared::WORLD_ENTITY_DESPAWN_REASON reason)
{
	for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
	{
		(void)playerId;

		const shared_ptr<CClientSession> session = Find_Session(sessionId);

		// 판단 1. 사라진 개체의 번호와 사유를 받지 못한 접속자는 월드 목록을 일치시킬 수 없다. 그 연결에는 종료를 요청한다.
		if (nullptr != session && !Send_WorldEntityDespawned(session, netEntityId, reason))
		{
			session->Request_Close();
		}
	}
}

// 호출 · CGameRoom::Commit_WorldDestructionTransaction(GameRoom_WorldDestruction.cpp)
bool CGameRoom::Broadcast_WorldDestructionDelta(
	const vector<WORLD_DESTRUCTION_STATE_TRANSITION>& transitions,
	const vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE>& liveEvents,
	const uint32_t serverTick)
{
	// 판단 1. 파괴 그룹 전환도 실시간 이벤트도 없으면 전달할 변경분이 없다. 변화가 없는 틱은 전송 없이 성공으로 마친다.
	if (transitions.empty() && liveEvents.empty())
	{
		return true;
	}

	S2C_WORLD_DESTRUCTION_DELTA message{};
	message.strCombatRuntimeRevision = m_WorldDestructionBootstrap.Get_CombatRuntimeRevision();
	message.iServerTick = serverTick;
	message.iEncounterEpoch = m_WorldDestructionRuntime.Get_EncounterEpoch();

	for (const WORLD_DESTRUCTION_STATE_TRANSITION& transition : transitions)
	{
		WORLD_DESTRUCTION_GROUP_STATE state{};

		if (!m_WorldDestructionRuntime.Find_GroupState(transition.strGroupId, state))
		{
			return false;
		}

		message.ChangedStates.push_back(To_NetworkDestructionState(state));
	}

	std::ranges::sort(message.ChangedStates, {}, &LostArk::Shared::WORLD_DESTRUCTION_STATE_WIRE::strGroupId);
	message.LiveEvents = liveEvents;
	message.Diagnostics = Build_WorldDestructionDiagnostics();

	CPacketWriter writer;

	if (!Write_Message(writer, message))
	{
		return false;
	}

	for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
	{
		(void)playerId;

		const shared_ptr<CClientSession> session = Find_Session(sessionId);

		if (nullptr != session && !session->Send_Frame(PACKET_TYPE::S2C_WORLD_DESTRUCTION_DELTA, writer.Get_Buffer()))
		{
			session->Request_Close();
		}
	}

	return true;
}

// 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp)
void CGameRoom::Broadcast_WorldSnapshot()
{
	S2C_WORLD_SNAPSHOT message{};
	message.iServerTick = m_iServerTick;
	message.eWorldId = m_eWorldId;
	message.iEstherGauge = m_EstherSkillSystem.Get_Gauge();
	message.iEstherGaugeMaximum = m_EstherSkillSystem.Get_GaugeMaximum();
	message.ActiveGameplayRevision = m_GameplayCatalog.Get_ActiveRevision();

	// 판단 1. 스냅숏이 참조하는 고정 데이터 버전 목록을 유효 범위로 만들 수 있어야 클라이언트가 수신 상태를 같은 정의로 해석한다. 실패하면 이번 방송을 중단한다.
	if (!Build_RequiredPinnedGameplayRevisions(message.RequiredPinnedGameplayRevisions))
	{
		m_strStatus = "Live gameplay revision pins are invalid or exceed wire bounds";
		return;
	}

	message.Players.reserve(m_Players.size());
	message.Entities.reserve(m_WorldEntities.size());
	Append_PlayerSnapshots(message.Players);
	Append_WorldEntitySnapshots(message.Entities);
	Fill_WorldMechanicsAndEvents(message);

	if (!m_CombatObjectRuntime.Build_Snapshots(message.CombatObjects))
	{
		return;
	}

	Encode_AndSendWorldSnapshot(message);
}

// 방이 계산한 이동 예측 허용 여부와 현재 상태를 플레이어별로 담는다. Client는 같은 표본에서 외형과 쿨다운까지 읽는다.
void CGameRoom::Append_PlayerSnapshots(vector<LostArk::Shared::PLAYER_SNAPSHOT>& outPlayers) const
{
	for (const auto& [playerId, player] : m_Players)
	{
		(void)playerId;
		PLAYER_SNAPSHOT snapshot{};
		snapshot.iNetEntityId = player.iNetEntityId;
		snapshot.eCharacterClass = player.eCharacterClass;
		snapshot.eControlKind = player.eControlKind;
		snapshot.fPositionX = player.fPositionX;
		snapshot.fPositionY = player.fPositionY;
		snapshot.fPositionZ = player.fPositionZ;
		snapshot.fYawDegrees = player.fYawDegrees;
		snapshot.iLastProcessedMoveSequence = player.iLastMoveSequence;
		snapshot.fMoveSpeed = Resolve_PlayerMoveSpeed(player);

		// Client의 클릭 이동 예측기는 정적 내비게이션만 읽어
		// 방에서 만든 발판을 알 수 없다. 발판 위에서는 입력과
		// 서버 이동을 유지하고 기존 서버 보간 모드를 보낸다.
		const auto& supports = m_ServerNavigation.Get_RuntimeSupportSurfaces();

		bool onRuntimeSupport = false;

		for (const auto& surface : supports)
		{
			if (surface.Contains_PointXZ(player.fPositionX, player.fPositionZ))
			{
				onRuntimeSupport = true;
				break;
			}
		}

		// Client 예측기는 기본 격자만 읽으므로 쿠크의 세분화된
		// 영역도 임시 발판과 같은 서버 보간 모드를 사용한다.
		const bool onKoukuDetailGrid =
			m_eWorldId == WORLD_ID::KOUKUSAYDON_ARENA && m_ServerNavigation.Is_InSameDetailRegion(
															 player.fPositionX,
															 player.fPositionZ,
															 player.fPositionX,
															 player.fPositionZ);

		snapshot.canPredictMove =
			!onRuntimeSupport && !onKoukuDetailGrid && PLAYER_ACTION_STATE::NONE == player.eAction &&
			player.iCurrentHp != 0u && !player.bPatternBound && !player.Has_TimeStop(m_iServerTick) &&
			player.iMarioStage == 0u && !player.TriggerMove.isActive && player.fKnockbackRemainingSeconds <= 0.f &&
			player.CardMaze.transferStartTick == 0u &&
			(!(player.CardMaze.flags & 1u) || m_KoukuCardMaze.Board.Is_SoloHunter(player.iPlayerId));

		if (WORLD_ID::VALTAN_ARENA == m_eWorldId &&
			VALTAN_TIMELINE_TEST_PHASE::INACTIVE != m_ValtanTimelineTest.ePhase &&
			!(VALTAN_TIMELINE_TEST_PHASE::WAITING_PATTERN_FINISH == m_ValtanTimelineTest.ePhase &&
			  player.iPlayerId == m_ValtanTimelineTest.iOwnerPlayerId))
		{
			snapshot.canPredictMove = false;
		}

		snapshot.hasMoveGoal = snapshot.canPredictMove && player.hasMoveGoal;

		if (snapshot.hasMoveGoal)
		{
			const SERVER_NAV_POINT waypoint =
				player.iMovePathIndex < player.MovePath.size()
					? player.MovePath[player.iMovePathIndex]
					: SERVER_NAV_POINT{player.fMoveGoalX, player.fPositionY, player.fMoveGoalZ};

			snapshot.fMoveWaypointX = waypoint.x;
			snapshot.fMoveWaypointY = waypoint.y;
			snapshot.fMoveWaypointZ = waypoint.z;
		}

		snapshot.eLocomotionState =
			(player.hasMoveGoal ||
			 (player.TriggerMove.isActive && player.TriggerMove.fHeldSeconds >= player.TriggerMove.fHoldSeconds))
				? PLAYER_LOCOMOTION_STATE::MOVING
				: PLAYER_LOCOMOTION_STATE::IDLE;
		snapshot.eAction = player.eAction;
		snapshot.isKnockbackAirborne = player.eAction == PLAYER_ACTION_STATE::KNOCKDOWN && player.bKnockbackBallistic &&
									   player.fKnockbackRemainingSeconds > 0.f;
		// 워터팡 구역에 서 있으면 입장 연출 시작 틱부터 물총을
		// 장착한다. 밀려나거나 넘어지면 낙하가 끝날 때까지 유지하고
		// 빈 방의 경기 상태를 초기화할 때 함께 해제한다.
		snapshot.isWaterpangArmed = Is_MaharakaWaterpangArmed(player);
		snapshot.iWaterGunSkillId = player.iWaterGunSkillId;
		snapshot.iWaterGunCastTick = player.iWaterGunCastTick;
		snapshot.eStance = player.eStance;
		snapshot.iSkillId = player.iCurrentSkillId;
		snapshot.iActionStartTick = player.iActionStartTick;

		if (PLAYER_ACTION_STATE::GRABBED == player.eAction)
		{
			snapshot.iAttachmentOwnerNetEntityId = player.iAttachmentOwnerNetEntityId;
			snapshot.eAttachmentSlot = player.eAttachmentSlot;
			snapshot.fAttachmentLocalOffsetX = player.fAttachmentLocalOffsetX;
			snapshot.fAttachmentLocalOffsetY = player.fAttachmentLocalOffsetY;
			snapshot.fAttachmentLocalOffsetZ = player.fAttachmentLocalOffsetZ;
			snapshot.fAttachmentYawOffsetDegrees = player.fAttachmentYawOffsetDegrees;
		}

		if (PLAYER_ACTION_STATE::SKILL == player.eAction && player.hasSkillTarget)
		{
			snapshot.hasSkillTarget = true;
			snapshot.fSkillTargetX = player.fSkillTargetX;
			snapshot.fSkillTargetY = player.fSkillTargetY;
			snapshot.fSkillTargetZ = player.fSkillTargetZ;
		}

		snapshot.iCurrentHp = player.iCurrentHp;
		snapshot.iMaximumHp = player.iMaximumHp;
		snapshot.iShield = player.iShield;

		// 판단 1. 스냅샷을 합쳐 보내도 아이템 외형이 유지되도록 실제 스킬 버프를 보존한 채 반영한다.
		if (player.Has_TimeStop(m_iServerTick))
		{
			snapshot.ActiveBuffs[snapshot.iActiveBuffCount++] = {33500u, player.iTimeStopEndTick};
		}

		if (player.Has_HolyCharmProtection(m_iServerTick))
		{
			snapshot.ActiveBuffs[snapshot.iActiveBuffCount++] = {32282u, player.iHolyCharmProtectionEndTick};
		}

		if (m_eWorldId == LostArk::Shared::WORLD_ID::MAHARAKA && player.iCurrentHp && player.iWaterGunSpeedEndTick &&
			static_cast<int32_t>(player.iWaterGunSpeedEndTick - m_iServerTick) > 0)
		{
			snapshot.ActiveBuffs[snapshot.iActiveBuffCount++] = {569200u, player.iWaterGunSpeedEndTick};
		}

		for (const auto& buff : player.ActiveBuffs)
		{
			if (snapshot.iActiveBuffCount == LostArk::Shared::MAX_ACTIVE_BUFFS)
			{
				break;
			}

			snapshot.ActiveBuffs[snapshot.iActiveBuffCount++] = buff;
		}

		snapshot.iCurrentResource = player.iCurrentResource;
		snapshot.iMaximumResource = player.iMaximumResource;
		snapshot.iCurrentIdentity = player.iCurrentIdentity;
		snapshot.iMaximumIdentity = player.iMaximumIdentity;

		if (const GUARDIAN_EMBER_PROFILE* ember = m_GameplayCatalog.Active().Find_EmberProfile(player.eCharacterClass))
		{
			snapshot.iEmberOrbs = static_cast<uint8_t>(player.iEmberOrbs);
			snapshot.iEmberLockedSockets = static_cast<uint8_t>(player.iEmberLockedSockets);
			snapshot.iEmberMaximumSockets = static_cast<uint8_t>(ember->iMaximumSockets);
		}

		snapshot.iCurrentMadness = player.iCurrentMadness;
		snapshot.iMaximumMadness = player.iMaximumMadness;
		snapshot.eMadnessForm = player.eMadnessForm;
		snapshot.iVehicleId = player.iVehicleId;
		snapshot.eVehicleFlightPhase = player.eVehicleFlightPhase;
		snapshot.iVehicleFlightPhaseStartTick = player.iVehicleFlightPhaseStartTick;

		// 판단 2. 탈것의 실제 정의를 알아야 이륙과 다른 비행 단계의 지속시간을 스냅샷에 담을 수 있다. 모든 탈것에 같은 비행 시간을 가정하지 않는다.
		if (const auto* vehicle = m_VehicleCatalog.Find_Vehicle(player.iVehicleId))
		{
			if (player.eVehicleFlightPhase == VEHICLE_FLIGHT_PHASE::TAKEOFF)
			{
				snapshot.fVehicleFlightPhaseDurationSeconds = vehicle->fFlightTakeoffSeconds;
			}
			else if (player.eVehicleFlightPhase == VEHICLE_FLIGHT_PHASE::LANDING && vehicle->fFlightVerticalSpeed > 0.f)
			{
				snapshot.fVehicleFlightPhaseDurationSeconds =
					(std::max)(vehicle->fFlightLandingSeconds,
							   player.fVehicleFlightStartHeight / vehicle->fFlightVerticalSpeed);
			}
		}

		snapshot.iHonorTitleId = player.iHonorTitleId;

		for (const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& item : player.Inventory)
		{
			if (LostArk::Shared::EQUIPMENT_SLOT::AVATAR_HEAD == item.eEquippedSlot)
			{
				snapshot.strAvatarHeadItemId = item.strItemId;
			}
			else if (LostArk::Shared::EQUIPMENT_SLOT::AVATAR_OUTFIT == item.eEquippedSlot)
			{
				snapshot.strAvatarOutfitItemId = item.strItemId;
			}
		}

		snapshot.eMechanicCardSymbol = player.eMechanicCardSymbol;
		snapshot.eMechanicCardColor = player.eMechanicCardColor;
		snapshot.eKoukuHudMode = player.eKoukuHudMode;

		for (size_t slot = 0u; slot < KOUKU_HUD_SLOT_COUNT; ++slot)
		{
			snapshot.ModeSkillIndexBySlot[slot] = player.ModeSkillIndexBySlot[slot];
		}

		snapshot.iMarioStage = player.iMarioStage;
		snapshot.iKoukuMinigameEndTick = player.iKoukuMinigameEndTick;
		snapshot.iMarioLayoutVariant = player.iMarioLayoutVariant;
		snapshot.iMarioPoppedBallMask = player.iMarioStage >= 1u && player.iMarioStage <= 4u
											? m_KoukuMario.Get_PoppedMask(player.iMarioStage)
											: uint16_t{};
		snapshot.iMarioCurseReleasedMask = player.iMarioRequiredColor >= 1u && player.iMarioRequiredColor <= 3u
											   ? static_cast<uint8_t>(
													 m_KoukuMario.Get_ReleasedColorMask(
														 m_WorldBootstrap.Get_MarioBalls(),
														 player.iMarioStage,
														 player.iMarioLayoutVariant) &
													 (1u << (player.iMarioRequiredColor - 1u)))
											   : 0u;
		snapshot.iMarioMarkerColor = Mario_MarkerColor(player.iNetEntityId);

		if (player.iMarioStage >= 1u && player.iMarioStage <= 4u)
		{
			snapshot.iMarioRequiredColor = player.iMarioRequiredColor;
			snapshot.iMarioMatchingBallCount =
				(std::min)(uint8_t{3u}, m_KoukuMario.Count_MatchingBalls(m_WorldBootstrap.Get_MarioBalls(), player));
		}

		snapshot.eCardMazeRole = player.eCardMazeRole;
		snapshot.eCardMazeSuit = player.eCardMazeSuit;
		snapshot.iCardMazeKills = player.iCardMazeKills;
		snapshot.iCardMazeKillTarget = player.iCardMazeKillTarget;
		snapshot.CardMaze = player.CardMaze;
		snapshot.isCombatReady = player.isCombatReady;
		snapshot.isPatternBound = player.bPatternBound;
		snapshot.iPatternBindEndTick = player.iPatternBindEndTick;

		if (PLAYER_ACTION_STATE::FEAR == player.eAction)
		{
			snapshot.iFearEndTick = player.iFearEndTick;
			snapshot.strFearPresentationId = player.strFearPresentationId;
		}

		// 발탄 전멸 방어는 한 틱의 판정이다. 합쳐 보낸 스냅샷에서도
		// Client가 문구를 표시할 수 있도록 해당 발생 기록을 1초 보관한다.
		const bool recentEstherBlock = m_eWorldId == WORLD_ID::VALTAN_ARENA &&
									   player.iInvulnerabilityZonePulseTick != 0u &&
									   player.iInvulnerabilityZoneContactTick == player.iInvulnerabilityZonePulseTick &&
									   m_iServerTick >= player.iInvulnerabilityZonePulseTick &&
									   m_iServerTick - player.iInvulnerabilityZonePulseTick < SERVER_TICK_HZ;

		if ((player.iInvulnerabilityZoneContactTick == m_iServerTick || recentEstherBlock) && m_iServerTick != 0u &&
			player.iCurrentHp != 0u && player.isCombatReady && player.eAction != PLAYER_ACTION_STATE::DEAD &&
			player.eAction != PLAYER_ACTION_STATE::FALLING && player.eAction != PLAYER_ACTION_STATE::GRABBED)
		{
			snapshot.iInvulnerabilityZonePulseTick = player.iInvulnerabilityZonePulseTick;
		}

		if (m_eWorldId == WORLD_ID::VALTAN_ARENA && !player.Is_Guide() && player.iCurrentHp != 0u &&
			player.eAction != PLAYER_ACTION_STATE::DEAD)
		{
			snapshot.bRonaunGuard = player.bRonaunGuard;
			snapshot.iRonaunGrantTick = player.iRonaunGrantTick;
		}

		snapshot.iSilenceEndTick = player.iSilenceEndTick;
		snapshot.iSilenceDurationTicks = player.iSilenceDurationTicks;
		snapshot.iComboStage = player.iComboStage;
		snapshot.eCooldownMode = m_eCooldownMode;

		/* 쿨다운은 전부 모아 정렬한 뒤 개수 제한을 적용한다. unordered_map
		순회 중에 자르면 해시 순서에 따라 남는 항목이 달라진다. 틱 차는 부호 있게 비교해
		카운터가 최댓값을 넘어도 순서를 보존한다. */
		for (const auto& [skillId, cooldownEndTick] : player.CooldownEndTickBySkillId)
		{
			if (static_cast<int32_t>(cooldownEndTick - m_iServerTick) > 0)
			{
				const auto duration = player.CooldownDurationTicksBySkillId.find(skillId);
				snapshot.Cooldowns.push_back(
					{skillId,
					 cooldownEndTick,
					 duration != player.CooldownDurationTicksBySkillId.end() ? duration->second : 0u});
			}
		}

		/* 아이템 슬롯에는 원래 인벤토리 ID를 유지한다. 활성 쿨다운만 카탈로그의 스킬
		ID와 연결해 HUD가 기존 마감 시각 표시 경로로 재사용 시간을 그리게 한다. */
		for (const auto& [itemId, cooldownEndTick] : player.ItemCooldownEndTicks)
		{
			if (static_cast<int32_t>(cooldownEndTick - m_iServerTick) <= 0)
			{
				continue;
			}

			const auto* definition = m_ItemCatalog.Find_Item(itemId);

			if (!definition || definition->BattleUse.eKind == BATTLE_ITEM_KIND::NONE)
			{
				continue;
			}

			const auto& use = definition->BattleUse;
			snapshot.Cooldowns.push_back(
				{use.iSkillId, cooldownEndTick, (use.iCooldownMs * SERVER_TICK_HZ + 999u) / 1000u});
		}

		std::ranges::sort(snapshot.Cooldowns, {}, &LostArk::Shared::SKILL_COOLDOWN_SNAPSHOT::iSkillId);

		if (snapshot.Cooldowns.size() > MAX_PLAYER_COOLDOWNS)
		{
			snapshot.Cooldowns.resize(MAX_PLAYER_COOLDOWNS);
		}

		outPlayers.push_back(snapshot);
	}
}

// 몬스터·NPC·보스의 현재 동작을 복제한다. 별도 World 큐로 표시하는 몸체는 여기서 한 번 더 보내지 않는다.
void CGameRoom::Append_WorldEntitySnapshots(vector<LostArk::Shared::WORLD_ENTITY_SNAPSHOT>& outEntities)
{
	for (const SERVER_WORLD_ENTITY& entity : m_WorldEntities)
	{
		// 판단 1. 일반 월드 오브젝트는 전용 월드 큐가 화면 상태를 전달하므로 동적 엔티티 스냅숏에서 한 번 더 내보내지 않는다.
		if (entity.eKind == WORLD_BOOTSTRAP_KIND::WORLD_OBJECT)
		{
			continue; // 이 몸체의 화면 표현은 해당 World 큐가 소유한다.
		}

		WORLD_ENTITY_SNAPSHOT snapshot{};
		snapshot.iNetEntityId = entity.iNetEntityId;
		snapshot.eAction = To_NetworkAction(entity.eAction);
		snapshot.strPatternId = entity.strPatternId;

		if (entity.eKind == WORLD_BOOTSTRAP_KIND::NPC || entity.eAction == SERVER_ENTITY_ACTION::PATTERN_WINDUP ||
			entity.eAction == SERVER_ENTITY_ACTION::PATTERN_ACTIVE ||
			entity.eAction == SERVER_ENTITY_ACTION::PATTERN_RECOVERY)
		{
			snapshot.strActionId = entity.strActionId;
		}

		snapshot.fPositionX = entity.fPositionX;
		snapshot.fPositionY = entity.fPositionY;
		snapshot.fPositionZ = entity.fPositionZ;
		snapshot.fYawDegrees = entity.fYawDegrees;
		snapshot.iActionStartTick = entity.iActionStartTick;
		snapshot.iPatternSequence = entity.iPatternSequence;
		snapshot.iPatternStartTick = entity.iPatternStartTick;
		snapshot.iPatternStageIndex = entity.iPatternStageIndex;

		if (entity.KoukuDirectionPlayback && !entity.strPatternId.empty())
		{
			const auto& child = *entity.KoukuDirectionPlayback;
			snapshot.strPresentationPatternId = child.strPatternId;
			snapshot.strPresentationActionId = child.strActionId;
			snapshot.iPresentationPatternStartTick = child.iPatternStartTick;
			snapshot.iPresentationActionStartTick = child.iActionStartTick;
			snapshot.iPresentationPatternStageIndex = child.iPatternStageIndex;
		}

		snapshot.iCurrentHp = entity.iCurrentHp;
		snapshot.iMaximumHp = entity.iMaximumHp;
		snapshot.iActiveBuffCount =
			static_cast<uint8_t>((std::min)(entity.ActiveBuffs.size(), LostArk::Shared::MAX_ACTIVE_BUFFS));

		for (size_t buffIndex = 0; buffIndex < snapshot.iActiveBuffCount; ++buffIndex)
		{
			snapshot.ActiveBuffs[buffIndex] = entity.ActiveBuffs[buffIndex];
		}

		snapshot.iPhase = entity.iPhase;
		snapshot.PinnedDefinitionRevision = entity.PinnedDefinitionRevision;

		/* Client는 어느 장갑판이 떨어졌는지만 그린다. 남은
		내구도는 서버에 두고 저작된 장갑판마다 1비트로 전송한다. */
		for (const SERVER_BOSS_ARMOR_PLATE_STATE& plate : entity.ArmorPlates)
		{
			if (0u == plate.iRemainingDurability && plate.iPlateIndex < LostArk::Shared::MAX_WORLD_ENTITY_ARMOR_PLATES)
			{
				snapshot.iBrokenArmorMask |= static_cast<uint8_t>(1u << plate.iPlateIndex);
			}
		}

		if (WORLD_BOOTSTRAP_KIND::BOSS == entity.eKind)
		{
			snapshot.iPatternTargetNetEntityId = entity.iPatternTargetEntityId;

			if (!entity.strPatternId.empty() && entity.fPatternLeapApexHeight > 0.f &&
				(entity.eAction == SERVER_ENTITY_ACTION::PATTERN_WINDUP ||
				 entity.eAction == SERVER_ENTITY_ACTION::PATTERN_ACTIVE ||
				 entity.eAction == SERVER_ENTITY_ACTION::PATTERN_RECOVERY))
			{
				snapshot.PatternLanding.isValid = true;
				snapshot.PatternLanding.fPositionX = entity.fLeapLandingX;
				snapshot.PatternLanding.fPositionY = entity.fLeapLandingY;
				snapshot.PatternLanding.fPositionZ = entity.fLeapLandingZ;
			}

			if (entity.bPortalMotionActive && entity.bPortalRushTargetLocked &&
				BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH == entity.ePatternStageMotionKind)
			{
				snapshot.PortalRushRoute.isValid = true;
				snapshot.PortalRushRoute.fStartX = entity.fPortalStartX;
				snapshot.PortalRushRoute.fStartY = entity.fSpawnPositionY;
				snapshot.PortalRushRoute.fStartZ = entity.fPortalStartZ;
				snapshot.PortalRushRoute.fEndX = entity.fPortalEndX;
				snapshot.PortalRushRoute.fEndY = entity.fSpawnPositionY;
				snapshot.PortalRushRoute.fEndZ = entity.fPortalEndZ;
			}

			snapshot.hasBossCombatState = true;
			snapshot.BossCombat.iStateRevision = entity.BossCombat.iStateRevision;
			snapshot.BossCombat.iAlivePartMask = entity.BossCombat.iAlivePartMask;
			snapshot.BossCombat.iFlags =
				static_cast<uint16_t>(entity.BossCombat.iFlags) & BOSS_COMBAT_STATE_KNOWN_FLAG_MASK;
			snapshot.BossCombat.iCurrentStagger = entity.BossCombat.iStaggerCurrent;
			snapshot.BossCombat.iMaximumStagger = entity.BossCombat.iStaggerMaximum;
			snapshot.BossCombat.iCurrentShield = entity.BossCombat.iShieldCurrent;
			snapshot.BossCombat.iMaximumShield = entity.BossCombat.iShieldMaximum;

			if (BOSS_PATTERN_BOSS_RESPONSE_KIND::ACCUMULATED_HEALTH_DAMAGE == entity.ePatternBossResponseKind)
			{
				snapshot.BossCombat.iResponseThreshold = entity.iPatternBossResponseThreshold;
				snapshot.BossCombat.iResponseProgress = (std::min)(entity.iPatternBossResponseAccumulatedHealthDamage,
																   entity.iPatternBossResponseThreshold);
			}

			// 판단 2. 월드 개체와 패턴 회차가 같은 쿠크 시험 멤버에서만 제품 패턴의 표시 정보를 가져온다. 종료된 이전 회차의 멤버가 현재 보스 행을 꾸미지 않는다.
			if (const auto* member = Find_KoukuTestMember(entity.iNetEntityId, entity.iPatternSequence))
			{
				const auto* catalog = Resolve_KoukuProductCatalog();
				string status;
				const auto* pattern = catalog ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(
													*catalog,
													member->LogicLedger.strPatternId,
													status)
											  : nullptr;

				if (pattern)
				{
					CKoukuSaydonLogicRuntime::Project_MechanicGauge(
						entity,
						*pattern,
						member->LogicLedger,
						m_iServerTick,
						snapshot.BossCombat);
				}
			}

			/* 보스 패킷에는 기존 전투 단계 값을 복사한다.
			단계 시계는 전투 로직 한 곳에서만 진행한다. */
			snapshot.BossCombat.iGameplayPhase = entity.iPhase;
		}

		outEntities.push_back(std::move(snapshot));
	}
}

// 이번 틱에 발생한 피해·보스 사건과 빙고판·발탄 습득물의 현재 상태를 같은 서버 틱으로 전달한다.
void CGameRoom::Fill_WorldMechanicsAndEvents(LostArk::Shared::S2C_WORLD_SNAPSHOT& message) const
{
	message.DamageEvents = m_TickDamageEvents;
	message.Bingo.iWhiteMask = m_KoukuBingo.Board.Get_WhiteMask();
	message.Bingo.iRedMask = m_KoukuBingo.Board.Get_RedMask();
	message.Bingo.Hammer = m_KoukuBingo.Board.Get_Hammer();
	message.Bingo.iBombCount = 0u;

	for (const auto& bomb : m_KoukuBingo.Board.Get_Bombs())
	{
		// 판단 1. 배치 단계가 없는 빙고 폭탄은 보드의 빈 항목이다. 동작 중인 폭탄만 압축 목록의 자리를 차지한다.
		if (LostArk::Shared::BINGO_BOMB_PHASE::NONE == bomb.ePhase)
		{
			continue;
		}

		auto& packed = message.Bingo.Bombs[message.Bingo.iBombCount++];
		packed.ePhase = bomb.ePhase;
		packed.iCarrierNetEntityId = bomb.iCarrierNetEntityId;
		packed.fPositionX = bomb.fPositionX;
		packed.fPositionZ = bomb.fPositionZ;
	}

	if (m_eWorldId == WORLD_ID::VALTAN_ARENA)
	{
		for (const WORLD_PICKUP_RUNTIME& pickup : m_WorldPickups)
		{
			message.WorldPickups.push_back(pickup.Snapshot);
		}
	}

	message.BossCombatEvents = m_TickBossCombatEvents;
}

// 완성한 표본을 한 번 인코딩해 방의 세션마다 큐에 넣는다. 계측용 잠금은 세션 송신을 감싸지 않는다.
void CGameRoom::Encode_AndSendWorldSnapshot(const LostArk::Shared::S2C_WORLD_SNAPSHOT& message)
{
	const auto encodeStart = std::chrono::steady_clock::now();
	CPacketWriter writer;
	const bool encoded = Write_Message(writer, message);
	const uint64_t encodeMicroseconds = To_Microseconds(std::chrono::steady_clock::now() - encodeStart);
	{
		scoped_lock lock{m_CommandMutex};
		++m_PerformanceMetrics.iSnapshotEncodeCount;
		m_PerformanceMetrics.iLastSnapshotEncodeMicroseconds = encodeMicroseconds;
		m_PerformanceMetrics.iMaximumSnapshotEncodeMicroseconds =
			(std::max)(m_PerformanceMetrics.iMaximumSnapshotEncodeMicroseconds, encodeMicroseconds);

		if (!encoded)
		{
			++m_PerformanceMetrics.iSnapshotEncodeFailureCount;
		}
	}

	// 판단 1. 직렬화 실패는 위에서 계수한 뒤 종료한다. 불완전한 월드 상태를 접속 세션의 송신 큐에 넣지 않는다.
	if (!encoded)
	{
		return;
	}

	const auto enqueueBatchStart = std::chrono::steady_clock::now();
	uint64_t maximumSessionEnqueueMicroseconds = 0u;
	uint64_t recipientCount = 0u;
	uint64_t enqueueFailureCount = 0u;

	for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
	{
		(void)playerId;

		const shared_ptr<CClientSession> session = Find_Session(sessionId);

		if (nullptr == session)
		{
			continue;
		}

		++recipientCount;

		const auto sessionEnqueueStart = std::chrono::steady_clock::now();
		const bool enqueued = session->Send_Frame(PACKET_TYPE::S2C_WORLD_SNAPSHOT, writer.Get_Buffer());
		const uint64_t sessionEnqueueMicroseconds =
			To_Microseconds(std::chrono::steady_clock::now() - sessionEnqueueStart);

		maximumSessionEnqueueMicroseconds = (std::max)(maximumSessionEnqueueMicroseconds, sessionEnqueueMicroseconds);

		if (!enqueued)
		{
			++enqueueFailureCount;
			session->Request_Close();
		}
	}

	const uint64_t enqueueBatchMicroseconds = To_Microseconds(std::chrono::steady_clock::now() - enqueueBatchStart);
	{
		scoped_lock lock{m_CommandMutex};
		++m_PerformanceMetrics.iSnapshotEnqueueBatchCount;
		m_PerformanceMetrics.iSnapshotRecipientCount += recipientCount;
		m_PerformanceMetrics.iSnapshotEnqueueFailureCount += enqueueFailureCount;
		m_PerformanceMetrics.iLastSnapshotEnqueueMicroseconds = enqueueBatchMicroseconds;
		m_PerformanceMetrics.iMaximumSnapshotEnqueueMicroseconds =
			(std::max)(m_PerformanceMetrics.iMaximumSnapshotEnqueueMicroseconds, enqueueBatchMicroseconds);
		m_PerformanceMetrics.iLastMaximumSessionEnqueueMicroseconds = maximumSessionEnqueueMicroseconds;
		m_PerformanceMetrics.iMaximumSessionEnqueueMicroseconds =
			(std::max)(m_PerformanceMetrics.iMaximumSessionEnqueueMicroseconds, maximumSessionEnqueueMicroseconds);
	}
}

// 주요 호출 · CGameRoom::Broadcast_CombatObjectLifecycle, CGameRoom::Broadcast_Despawned
shared_ptr<LostArk::Server::CClientSession> CGameRoom::Find_Session(const SESSION_ID sessionId) const
{
	const auto iter = m_Sessions.find(sessionId);

	// 판단 1. 방에서 이미 빠진 세션 번호는 방송 대상이 될 수 없다. 호출자가 해당 수신자를 건너뛸 수 있도록 빈 포인터를 돌려준다.
	return iter == m_Sessions.end() ? nullptr : iter->second.lock();
}

// 주요 호출 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp), CGameRoom::Handle_DespawnAllWorldEntities(GameRoom_Inventory.cpp)
bool CGameRoom::Broadcast_CombatObjectLifecycle()
{
	vector<S2C_COMBAT_OBJECT_SPAWNED> spawned;
	vector<S2C_COMBAT_OBJECT_PRESENTATION_EVENT> presentationEvents;
	vector<S2C_COMBAT_OBJECT_DESPAWNED> despawned;

	m_CombatObjectRuntime.Drain_Lifecycle(spawned, presentationEvents, despawned);

	for (const S2C_COMBAT_OBJECT_SPAWNED& message : spawned)
	{
		CPacketWriter writer;

		// 판단 1. 전투 오브젝트 출현을 한 번 직렬화한 뒤 같은 프레임을 나누어 보낸다. 생성 메시지를 인코딩하지 못하면 그 방송을 시작하지 않는다.
		if (!Write_Message(writer, message))
		{
			return false;
		}

		for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
		{
			(void)playerId;

			const shared_ptr<CClientSession> session = Find_Session(sessionId);

			if (nullptr != session && !session->Send_Frame(PACKET_TYPE::S2C_COMBAT_OBJECT_SPAWNED, writer.Get_Buffer()))
			{
				session->Request_Close();
			}
		}
	}

	for (const S2C_COMBAT_OBJECT_PRESENTATION_EVENT& message : presentationEvents)
	{
		CPacketWriter writer;

		if (!Write_Message(writer, message))
		{
			return false;
		}

		for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
		{
			(void)playerId;

			const shared_ptr<CClientSession> session = Find_Session(sessionId);

			if (nullptr != session &&
				!session->Send_Frame(PACKET_TYPE::S2C_COMBAT_OBJECT_PRESENTATION_EVENT, writer.Get_Buffer()))
			{
				session->Request_Close();
			}
		}
	}

	for (const S2C_COMBAT_OBJECT_DESPAWNED& message : despawned)
	{
		CPacketWriter writer;

		if (!Write_Message(writer, message))
		{
			return false;
		}

		for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
		{
			(void)playerId;

			const shared_ptr<CClientSession> session = Find_Session(sessionId);

			if (nullptr != session &&
				!session->Send_Frame(PACKET_TYPE::S2C_COMBAT_OBJECT_DESPAWNED, writer.Get_Buffer()))
			{
				session->Request_Close();
			}
		}
	}

	return true;
}

NS_END
