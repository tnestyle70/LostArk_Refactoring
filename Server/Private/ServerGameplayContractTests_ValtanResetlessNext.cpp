#include "ServerGameplayContractTests_Runner.h"
#include "Server_Defines.h"
#include "ServerGameplayContractTests.h"
#include "ServerGameplayContractTests_PlayerSkillFixtures.h"
#include "PlayerSkillSystem.h"
#include "ServerCombatHitRuntime.h"
#include "ClientSession.h"
#include "EncounterPropRuntime.h"
#include "GameplayCatalog.h"
#include "GameRoom.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"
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

struct CServerGameplayContractRunner::CValtanResetlessNextChecks final
{
	// 방과 접속 세션을 한 시험 수명에 함께 둔다. 방을 초기화하는 효과와 현재 방에서 다음 패턴으로 가는 효과를 구별하는 기준이다.
	struct RESETLESS_NEXT_ROOM_FIXTURE final
	{
		unique_ptr<CGameRoom> Room;
		shared_ptr<CClientSession> Session;
	};

	// 테스트 세션이 받은 명령 응답과 생명주기 통지를 구분해 보관한다. 하나의 수신 내역에서 어느 종류의 사건이 먼저 도착했는지 검사한다.
	struct TEST_OUTBOUND final
	{
		bool isResult = false;
		S2C_VALTAN_TEST_RESULT Result{};
		S2C_VALTAN_TEST_LIFECYCLE Lifecycle{};
	};

	static auto Make_ResetlessNextRoom(
		auto& NEXT_OWNER_SESSION,
		auto& NEXT_OWNER_PLAYER,
		auto& tests,
		const char* patternId,
		const bool startIsolated = true)
	{
		RESETLESS_NEXT_ROOM_FIXTURE fixture{};
		fixture.Room = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
		CGameRoom& room = *fixture.Room;
		fixture.Session = std::make_shared<CClientSession>(
			NEXT_OWNER_SESSION,
			INVALID_SOCKET,
			CClientSession::FRAME_HANDLER{},
			CClientSession::CLOSED_HANDLER{});
		fixture.Session->m_isSendRunning.store(true);
		room.m_Sessions.emplace(NEXT_OWNER_SESSION, fixture.Session);

		const bool activated = room.Is_Ready() && room.Activate_Encounter("boss.valtan.center");
		SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
		SERVER_PLAYER player{};
		player.iSessionId = NEXT_OWNER_SESSION;
		player.iPlayerId = NEXT_OWNER_PLAYER;
		player.iNetEntityId = 73403u;
		player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		player.iCurrentHp = player.iMaximumHp = 1000000000u;
		player.isCombatReady = true;

		if (nullptr != boss)
		{
			player.fPositionX = boss->fPositionX + 2.f;
			player.fPositionY = boss->fPositionY;
			player.fPositionZ = boss->fPositionZ;
		}

		room.m_Players.emplace(player.iPlayerId, player);
		room.m_PlayerIdBySessionId.emplace(NEXT_OWNER_SESSION, player.iPlayerId);
		room.m_PlayerIdByEntityId.emplace(player.iNetEntityId, player.iPlayerId);

		if (!startIsolated)
		{
			tests.Require(
				activated && nullptr != boss && boss->strPatternId.empty(),
				"Prepare a real untouched Product room for live Next and Flow restart");
			return fixture;
		}

		C2S_VALTAN_TEST_REQUEST play{};
		play.iRequestSequence = 1u;
		play.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
		play.strBossPlacementId = "boss.valtan.center";
		play.strPatternId = patternId;
		play.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
		uint32_t bar = 0u;
		const auto verdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, play, bar);
		room.Tick(1.f / 30.f);
		boss = room.Find_TestBoss();
		// 이후 Next가 기존 보스를 초기화하는지 비교하려면 출발점부터 실제 실행 번호가 있어야 한다.
		// 격리된 방에서 패턴 하나를 먼저 시작해 그 번호를 확보한다.
		tests.Require(
			activated && VALTAN_TEST_RESULT::QUEUED == verdict && room.Is_Ready() && nullptr != boss &&
				boss->strPatternId == patternId &&
				CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == room.m_ValtanPatternIdTest.ePhase,
			"Start a real isolated Valtan occurrence for resetless Next contracts");

		return fixture;
	}

	static auto Make_NextControl(
		CGameRoom& room, const uint32_t sequence, const string& patternId, const uint32_t expectedNext = 0u)
	{
		C2S_VALTAN_TEST_REQUEST request{};
		request.iRequestSequence = sequence;
		request.eOperation = VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID;
		request.strBossPlacementId = room.m_ValtanPatternIdTest.strBossPlacementId;
		request.strPatternId = patternId;
		request.iPredecessorRoomTestEpoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;
		request.iPredecessorPatternSequence = room.m_ValtanPatternIdTest.iExpectedPatternSequence;
		request.iExpectedNextRequestSequence = expectedNext;
		request.ExpectedDefinitionRevision = room.m_ValtanPatternIdTest.PinnedDefinitionRevision;

		return request;
	}

	static auto Read_NextLifecycle(const shared_ptr<CClientSession>& session)
	{
		vector<S2C_VALTAN_TEST_LIFECYCLE> result;

		for (const auto& frame : session->m_OutboundFrames)
		{
			PACKET_HEADER header{};

			if (!Read_Packet_Header(frame.Bytes, header) ||
				PACKET_TYPE::S2C_VALTAN_TEST_LIFECYCLE != header.ePacketType)
			{
				continue;
			}

			CPacketReader reader{span<const uint8_t>(
				frame.Bytes.data() + PACKET_HEADER_BYTES,
				frame.Bytes.size() - PACKET_HEADER_BYTES)};
			S2C_VALTAN_TEST_LIFECYCLE decoded{};

			if (Read_Message(reader, decoded) && 0u == reader.Get_RemainingSize())
			{
				result.push_back(std::move(decoded));
			}
		}

		return result;
	}

	static auto Run_ResetlessNextUntilHold(CGameRoom& room)
	{
		for (uint32_t tick = 0u; tick < 900u && room.Is_Ready() &&
								 CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == room.m_ValtanPatternIdTest.ePhase;
			 ++tick)
		{
			room.Tick(1.f / 30.f);
		}

		const SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

		return room.Is_Ready() && nullptr != boss &&
			   CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == room.m_ValtanPatternIdTest.ePhase &&
			   SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == boss->PatternTerminalReceipt.eResult;
	}

	static auto Make_LiveNext(CGameRoom& room, const uint32_t sequence, const string& patternId)
	{
		C2S_VALTAN_TEST_REQUEST request{};
		request.iRequestSequence = sequence;
		request.eOperation = VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID;
		request.strBossPlacementId = "boss.valtan.center";
		request.strPatternId = patternId;

		const SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
		request.iPredecessorPatternSequence = nullptr == boss ? 0u : boss->iPatternSequence;
		request.ExpectedDefinitionRevision =
			room.Is_ValtanPatternFlowRunning()
				? room.m_ValtanPatternFlowTest.PinnedDefinitionRevision
				: (nullptr != boss && !boss->strPatternId.empty() ? boss->PinnedDefinitionRevision
																  : room.m_GameplayCatalog.Get_ActiveRevision());

		return request;
	}

	static auto Capture_LiveNextGameplay(RESETLESS_NEXT_ROOM_FIXTURE& fixture)
	{
		CGameRoom& room = *fixture.Room;
		room.Broadcast_WorldSnapshot();
		(void)room.Send_WorldDestructionFullSync(fixture.Session);
		(void)room.Send_EncounterPropSync(fixture.Session);
		array<vector<uint8_t>, 3u> bytes;

		for (const auto& frame : fixture.Session->m_OutboundFrames)
		{
			PACKET_HEADER header{};

			if (!Read_Packet_Header(frame.Bytes, header))
			{
				continue;
			}

			if (PACKET_TYPE::S2C_WORLD_SNAPSHOT == header.ePacketType)
			{
				bytes[0] = frame.Bytes;
			}
			else if (PACKET_TYPE::S2C_WORLD_DESTRUCTION_FULL_SYNC == header.ePacketType)
			{
				bytes[1] = frame.Bytes;
			}
			else if (PACKET_TYPE::S2C_ENCOUNTER_PROP_SYNC == header.ePacketType)
			{
				bytes[2] = frame.Bytes;
			}
		}

		return bytes;
	}

	static auto Make_RestartFlow()
	{
		C2S_DEBUG_VALTAN_PATTERN_FLOW_START request{};
		request.iRequestSequence = 1u;
		request.strBossPlacementId = "boss.valtan.center";
		request.strFlowId = "flow.valtan.live-restart-contract";
		request.strFlowRevision = string(64u, 'a');
		request.iInterStepPursuitMs = 1000u;
		request.Slots = {
			{"flow.slot.000091", "VALTAN_WHIRLWIND"},
			{"flow.slot.000003", "VALTAN_FOUR_SLASH"},
			{"flow.slot.000030", "VALTAN_FIST_IN_OUT"}};
		request.strStartSlotId = request.Slots.front().strSlotId;

		return request;
	}

	static bool Has_WorldEntities(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& entity = *it;

			if (entity.iOwnerBossNetEntityId != INVALID_NET_ENTITY_ID)
			{
				return false;
			}
		}

		return true;
	}

	static bool Check_Edges(const auto& predecessorSequence, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if (!(1u == edge.iRequestSequence && edge.iPatternSequence == predecessorSequence + 1u &&
				  edge.strPatternId == "VALTAN_FIST_IN_OUT"))
			{
				return false;
			}
		}

		return true;
	}

	static bool Has_Edges(const auto& oldEpoch, const auto& oldPatternSequence, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if (edge.iRequestSequence == 1u && edge.iRoomTestEpoch == oldEpoch &&
				edge.iPatternSequence == oldPatternSequence && edge.strPatternId == "VALTAN_FIST_IN_OUT" &&
				VALTAN_TEST_LIFECYCLE_STATE::ABORTED == edge.eState)
			{
				return true;
			}
		}

		return false;
	}

	static auto Capture_Gameplay(auto& room, auto& fixture)
	{
		room.Broadcast_WorldSnapshot();
		(void)room.Send_WorldDestructionFullSync(fixture.Session);
		(void)room.Send_EncounterPropSync(fixture.Session);
		array<vector<uint8_t>, 3u> bytes;

		for (const auto& frame : fixture.Session->m_OutboundFrames)
		{
			PACKET_HEADER header{};

			if (!Read_Packet_Header(frame.Bytes, header))
			{
				continue;
			}

			if (PACKET_TYPE::S2C_WORLD_SNAPSHOT == header.ePacketType)
			{
				bytes[0] = frame.Bytes;
			}
			else if (PACKET_TYPE::S2C_WORLD_DESTRUCTION_FULL_SYNC == header.ePacketType)
			{
				bytes[1] = frame.Bytes;
			}
			else if (PACKET_TYPE::S2C_ENCOUNTER_PROP_SYNC == header.ePacketType)
			{
				bytes[2] = frame.Bytes;
			}
		}

		return bytes;
	}

	static std::ptrdiff_t Count_Lifecycle(const auto& sequence, const auto& reason, auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if (edge.iRequestSequence == sequence && edge.eState == VALTAN_TEST_LIFECYCLE_STATE::ABORTED &&
				edge.strReason == reason)
			{
				++count;
			}
		}

		return count;
	}

	static auto Aborted_Count(auto& lifecycle, const uint32_t sequence, const char* reason)
	{

		return CValtanResetlessNextChecks::Count_Lifecycle(sequence, reason, lifecycle.begin(), lifecycle.end());
	}

	static auto Find_Edges(const auto& request, const auto& state, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if (edge.iRequestSequence == request && edge.eState == state)
			{
				return it;
			}
		}

		return last;
	}

	static auto Find_Edge(auto& edges, const uint32_t request, const VALTAN_TEST_LIFECYCLE_STATE state)
	{

		return CValtanResetlessNextChecks::Find_Edges(request, state, edges.begin(), edges.end());
	}

	static std::ptrdiff_t Count_WaitingEdges(auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if (2u == edge.iRequestSequence && VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER == edge.eState)
			{
				++count;
			}
		}

		return count;
	}

	static bool Check_FirstSlots(const auto& firstSequence, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& slot = *it;

			if (!(ENCOUNTER_PROP_STATE::INTACT == slot.eState && firstSequence == slot.iOccurrenceSequence))
			{
				return false;
			}
		}

		return true;
	}

	static bool Compare_Slots(auto first, auto last, auto other)
	{

		for (auto it = first; it != last; ++it, ++other)
		{
			const auto& current = *it;
			const auto& before = *other;

			if (!(current.strSlotId == before.strSlotId && current.eState == before.eState &&
				  current.iOccurrenceSequence == before.iOccurrenceSequence &&
				  current.iStateVersion == before.iStateVersion && current.iStateStartTick == before.iStateStartTick))
			{
				return false;
			}
		}

		return true;
	}

	static auto Props_Unchanged(auto& room, auto& firstSlots, const auto& propEpoch)
	{
		const auto& slots = room.m_EncounterPropRuntime.Get_SlotStates();

		return propEpoch == room.m_EncounterPropRuntime.Get_EncounterEpoch() && slots.size() == firstSlots.size() &&
			   CValtanResetlessNextChecks::Compare_Slots(slots.begin(), slots.end(), firstSlots.begin());
	}

	static bool Has_Edges2(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if ((2u == edge.iRequestSequence && VALTAN_TEST_LIFECYCLE_STATE::COMPLETED == edge.eState) ||
				(3u == edge.iRequestSequence && (VALTAN_TEST_LIFECYCLE_STATE::PENDING == edge.eState ||
												 VALTAN_TEST_LIFECYCLE_STATE::ACTIVE == edge.eState)))
			{
				return false;
			}
		}

		return true;
	}

	static bool Has_Edges3(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if (2u == edge.iRequestSequence && VALTAN_TEST_LIFECYCLE_STATE::ACTIVE == edge.eState)
			{
				return false;
			}
		}

		return true;
	}

	static bool Has_Edges4(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if (1u == edge.iRequestSequence && VALTAN_TEST_LIFECYCLE_STATE::COMPLETED == edge.eState)
			{
				return false;
			}
		}

		return true;
	}

	static auto Last_Snapshot(auto& fixture)
	{
		vector<uint8_t> result;

		for (const auto& frame : fixture.Session->m_OutboundFrames)
		{
			PACKET_HEADER header{};

			if (Read_Packet_Header(frame.Bytes, header) && PACKET_TYPE::S2C_WORLD_SNAPSHOT == header.ePacketType)
			{
				result = frame.Bytes;
			}
		}

		return result;
	}

	static bool Has_Edges5(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if (VALTAN_TEST_LIFECYCLE_STATE::COMPLETED == edge.eState ||
				(2u == edge.iRequestSequence && VALTAN_TEST_LIFECYCLE_STATE::PENDING == edge.eState))
			{
				return false;
			}
		}

		return true;
	}

	static bool Has_TickDamageEvents(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& event = *it;

			if (event.isCounterSuccess)
			{
				return true;
			}
		}

		return false;
	}

	static bool Has_Lifecycle(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if (edge.eState == VALTAN_TEST_LIFECYCLE_STATE::COMPLETED)
			{
				return true;
			}
		}

		return false;
	}

	static std::ptrdiff_t Count_Lifecycle2(
		auto& requestSequence,
		auto& roomEpoch,
		auto& patternSequence,
		auto& patternId,
		auto& queue,
		auto first,
		auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if (edge.iRequestSequence == requestSequence && edge.iRoomTestEpoch == roomEpoch &&
				edge.iPatternSequence == patternSequence && edge.strPatternId == patternId &&
				edge.PinnedDefinitionRevision == queue.ExpectedDefinitionRevision &&
				edge.eState == VALTAN_TEST_LIFECYCLE_STATE::ABORTED)
			{
				++count;
			}
		}

		return count;
	}

	static auto Has_AbortedOccurrence(
		auto& lifecycle,
		auto& roomEpoch,
		auto& queue,
		const uint32_t requestSequence,
		const uint32_t patternSequence,
		const char* patternId)
	{

		return 1 == CValtanResetlessNextChecks::Count_Lifecycle2(
						requestSequence,
						roomEpoch,
						patternSequence,
						patternId,
						queue,
						lifecycle.begin(),
						lifecycle.end());
	}

	static auto Matches_LifecycleIdentity(
		auto& lifecycleRevision,
		const S2C_VALTAN_TEST_LIFECYCLE& lifecycle,
		const C2S_VALTAN_TEST_REQUEST& request,
		const uint32_t epoch,
		const uint32_t patternSequence)
	{
		return request.iRequestSequence == lifecycle.iRequestSequence && epoch == lifecycle.iRoomTestEpoch &&
			   patternSequence == lifecycle.iPatternSequence && request.strPatternId == lifecycle.strPatternId &&
			   lifecycleRevision == lifecycle.PinnedDefinitionRevision;
	}

	static bool Check_LifecycleMessages2(
		auto& lifecycleRevisionContext,
		auto& abortedRequest,
		const auto& secondLifecyclePatternSequence,
		auto first,
		auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& lifecycle = *it;

			if (!(CValtanResetlessNextChecks::Matches_LifecycleIdentity(
					lifecycleRevisionContext,
					lifecycle,
					abortedRequest,
					2u,
					secondLifecyclePatternSequence)))
			{
				return false;
			}
		}

		return true;
	}

	static bool Check_LifecycleMessages(auto& lifecycleRevisionContext, auto& firstRequest, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& lifecycle = *it;

			if (!(CValtanResetlessNextChecks::Matches_LifecycleIdentity(
					lifecycleRevisionContext,
					lifecycle,
					firstRequest,
					1u,
					1u)))
			{
				return false;
			}
		}

		return true;
	}

	static bool Decode_ResultFrame(const CClientSession::OUTBOUND_FRAME& outbound, S2C_VALTAN_TEST_RESULT& result)
	{
		if (PACKET_TYPE::S2C_VALTAN_TEST_RESULT != outbound.ePacketType)
		{
			return false;
		}

		PACKET_HEADER header{};

		if (!Read_Packet_Header(outbound.Bytes, header) || PACKET_TYPE::S2C_VALTAN_TEST_RESULT != header.ePacketType ||
			outbound.Bytes.size() < PACKET_HEADER_BYTES)
		{
			return false;
		}

		CPacketReader reader{span<const uint8_t>(
			outbound.Bytes.data() + PACKET_HEADER_BYTES,
			outbound.Bytes.size() - PACKET_HEADER_BYTES)};

		return Read_Message(reader, result) && 0u == reader.Get_RemainingSize();
	}

	static bool Decode_LifecycleFrame(
		const CClientSession::OUTBOUND_FRAME& outbound, S2C_VALTAN_TEST_LIFECYCLE& lifecycle)
	{
		if (PACKET_TYPE::S2C_VALTAN_TEST_LIFECYCLE != outbound.ePacketType)
		{
			return false;
		}

		PACKET_HEADER header{};

		if (!Read_Packet_Header(outbound.Bytes, header) ||
			PACKET_TYPE::S2C_VALTAN_TEST_LIFECYCLE != header.ePacketType || outbound.Bytes.size() < PACKET_HEADER_BYTES)
		{
			return false;
		}

		CPacketReader reader{span<const uint8_t>(
			outbound.Bytes.data() + PACKET_HEADER_BYTES,
			outbound.Bytes.size() - PACKET_HEADER_BYTES)};

		return Read_Message(reader, lifecycle) && 0u == reader.Get_RemainingSize();
	}

	static auto Read_TestOutbound(auto& session, const C2S_VALTAN_TEST_REQUEST& source)
	{
		vector<TEST_OUTBOUND> decoded;
		bool collecting = false;

		for (const auto& outbound : session->m_OutboundFrames)
		{
			TEST_OUTBOUND item{};

			if (CValtanResetlessNextChecks::Decode_ResultFrame(outbound, item.Result))
			{
				const bool exactSource =
					item.Result.iRequestSequence == source.iRequestSequence &&
					item.Result.eOperation == source.eOperation &&
					item.Result.strBossPlacementId == source.strBossPlacementId &&
					item.Result.strPatternId == source.strPatternId &&
					item.Result.iPredecessorRoomTestEpoch == source.iPredecessorRoomTestEpoch &&
					item.Result.iPredecessorPatternSequence == source.iPredecessorPatternSequence &&
					item.Result.iExpectedNextRequestSequence == source.iExpectedNextRequestSequence &&
					item.Result.ExpectedDefinitionRevision == source.ExpectedDefinitionRevision &&
					item.Result.ReplacementDefinitionRevision == source.ReplacementDefinitionRevision;

				if (exactSource)
				{
					/* Snapshot coalescing can erase a frame before a numeric
						   deque cursor. Anchor the oracle on the latest exact result
						   tuple instead, then retain its following lifecycle FIFO. */
					decoded.clear();
					collecting = true;
					item.isResult = true;
					decoded.push_back(std::move(item));
				}
			}
			else if (collecting && CValtanResetlessNextChecks::Decode_LifecycleFrame(outbound, item.Lifecycle))
			{
				decoded.push_back(std::move(item));
			}
		}

		return decoded;
	}

	static bool Compare_Left(auto first, auto last, auto other)
	{

		for (auto it = first; it != last; ++it, ++other)
		{
			const auto& leftSample = *it;
			const auto& rightSample = *other;

			if (!(leftSample.iTimeMs == rightSample.iTimeMs && leftSample.fForward == rightSample.fForward &&
				  leftSample.fLateral == rightSample.fLateral))
			{
				return false;
			}
		}

		return true;
	}

	static auto Has_SameRootMotion(const vector<ROOT_MOTION_SAMPLE>& left, const vector<ROOT_MOTION_SAMPLE>& right)
	{

		return left.size() == right.size() &&
			   CValtanResetlessNextChecks::Compare_Left(left.begin(), left.end(), right.begin());
	}

	static bool Check_LifecycleMessages3(auto& lifecycleRevision, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& lifecycle = *it;

			if (!(1u == lifecycle.iRequestSequence && 1u == lifecycle.iRoomTestEpoch &&
				  1u == lifecycle.iPatternSequence && "VALTAN_FLOOR_WIPE_130" == lifecycle.strPatternId &&
				  lifecycle.PinnedDefinitionRevision == lifecycleRevision))
			{
				return false;
			}
		}

		return true;
	}

	static bool Has_TickDamageEvents2(auto& player, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& event = *it;

			if (!event.isOutgoing && event.iTargetNetEntityId == player.iNetEntityId && event.iAmount == 1u)
			{
				return true;
			}
		}

		return false;
	}

	static bool Has_Edges6(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& edge = *it;

			if (VALTAN_TEST_LIFECYCLE_STATE::COMPLETED == edge.eState)
			{
				return false;
			}
		}

		return true;
	}

	static auto Find_Entities(const auto& boss, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& value = *it;

			if (value.iNetEntityId == boss->iNetEntityId)
			{
				return it;
			}
		}

		return last;
	}

	static bool Read_LatestBoss(auto& fixture, auto& room, WORLD_ENTITY_SNAPSHOT& result)
	{
		bool found = false;

		for (const auto& frame : fixture.Session->m_OutboundFrames)
		{
			PACKET_HEADER header{};

			if (!Read_Packet_Header(frame.Bytes, header) || PACKET_TYPE::S2C_WORLD_SNAPSHOT != header.ePacketType)
			{
				continue;
			}

			CPacketReader reader{span<const uint8_t>(
				frame.Bytes.data() + PACKET_HEADER_BYTES,
				frame.Bytes.size() - PACKET_HEADER_BYTES)};
			S2C_WORLD_SNAPSHOT snapshot;

			if (!Read_Message(reader, snapshot) || 0u != reader.Get_RemainingSize())
			{
				return false;
			}

			const auto currentBoss = room.Find_TestBoss();

			if (nullptr == currentBoss)
			{
				return false;
			}

			for (const auto& entity : snapshot.Entities)
			{
				if (entity.iNetEntityId == currentBoss->iNetEntityId)
				{
					result = entity;
					found = snapshot.iServerTick == room.m_iServerTick;
				}
			}
		}

		return found;
	}

	static bool Is_CountOutboundFramesMatch(const auto& frame)
	{
		PACKET_HEADER header{};

		return Read_Packet_Header(frame.Bytes, header) && PACKET_TYPE::S2C_WORLD_SNAPSHOT == header.ePacketType;
	}

	static std::ptrdiff_t Count_OutboundFrames(auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& frame = *it;

			if (Is_CountOutboundFramesMatch(frame))
			{
				++count;
			}
		}

		return count;
	}

	static std::ptrdiff_t Count_Events(auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& event = *it;

			if (event.isCounterSuccess)
			{
				++count;
			}
		}

		return count;
	}

	static bool Has_Events(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& event = *it;

			if (event.isCounterSuccess)
			{
				return false;
			}
		}

		return true;
	}

	static std::ptrdiff_t Count_Events2(auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& event = *it;

			if (event.isCounterSuccess)
			{
				++count;
			}
		}

		return count;
	}

	static std::ptrdiff_t Count_GuardEvents(auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& event = *it;

			if (event.isCounterSuccess && event.iAmount == 0u)
			{
				++count;
			}
		}

		return count;
	}

	static bool Has_TickDamageEvents3(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& event = *it;

			if (event.isCounterSuccess)
			{
				return true;
			}
		}

		return false;
	}

	static bool Check_LifecycleMessages4(
		const auto& roomFlowEpoch, auto& pinnedRevision, auto& request, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& lifecycle = *it;

			if (!(lifecycle.iRequestSequence == request.iRequestSequence && lifecycle.iRoomFlowEpoch == roomFlowEpoch &&
				  lifecycle.strFlowId == request.strFlowId && lifecycle.strFlowRevision == request.strFlowRevision &&
				  lifecycle.strStartSlotId == request.strStartSlotId && 3u == lifecycle.iSlotCount &&
				  lifecycle.iCurrentSlotOrdinal >= 2u && lifecycle.iCurrentSlotOrdinal <= 3u &&
				  lifecycle.PinnedDefinitionRevision == pinnedRevision))
			{
				return false;
			}
		}

		return true;
	}

	static bool Check_Slots(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& slot = *it;

			if (!(ENCOUNTER_PROP_STATE::INTACT == slot.eState))
			{
				return false;
			}
		}

		return true;
	}

	static bool Check_Slots2(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& slot = *it;

			if (!(ENCOUNTER_PROP_STATE::INTACT == slot.eState))
			{
				return false;
			}
		}

		return true;
	}
};

using CValtanResetlessNextChecks = CServerGameplayContractRunner::CValtanResetlessNextChecks;

// 검사 호출 · CServerGameplayContractRunner::Run(ServerGameplayContractTests_Runner.cpp), CServerGameplayContractRunner::Run_ValtanLifecycleOnly(ServerGameplayContractTests_Runner.cpp)
void CServerGameplayContractRunner::Run_ValtanResetlessNext(
	TESTS& tests, const char* VALTAN_WALL_COLLISION_STATE, const bool presentationOnly)
{

#ifdef _DEBUG
	constexpr SESSION_ID NEXT_OWNER_SESSION = 73401u;
	constexpr PLAYER_ID NEXT_OWNER_PLAYER = 73402u;

	// CServerGameplayContractRunner::Run_ValtanResetlessNext에서 연속 재생을 검사하는 동안 동일 방과 세션을 계속 소유한다. 다음 요청이 앞의 실행 상태를 이어받는 조건을 만든다.
	using RESETLESS_NEXT_ROOM_FIXTURE = CValtanResetlessNextChecks::RESETLESS_NEXT_ROOM_FIXTURE;

	if (!presentationOnly)
	{
		{
			/* The Boss Tool's saved Flow is not an arbitrary Debug program: it is the
		   exact projection of the scriptedSequence in the Server-active gameplay
		   generation. Reject a reordered client copy before the arena reset, then
		   admit that generation's exact Pattern 01 sequence and reset once. */
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"",
				false);
			CGameRoom& room = *fixture.Room;
			const CGameplayCatalog* const activeCatalog =
				room.m_GameplayCatalog.Resolve(room.m_GameplayCatalog.Get_ActiveRevision());
			const BOSS_PATTERN_SEQUENCE_DEFINITION* const savedSequence =
				nullptr == activeCatalog ? nullptr : activeCatalog->Find_BossPatternSequence("ENCOUNTER_VALTAN");
			const bool canonicalReady = nullptr != savedSequence &&
										(BOSS_PATTERN_SEQUENCE_MODE::ORDERED_ONCE_THEN_IDLE == savedSequence->eMode ||
										 BOSS_PATTERN_SEQUENCE_MODE::HEALTH_BAR_ROTATIONS == savedSequence->eMode) &&
										savedSequence->PatternIds.size() >= 2u;

			if (canonicalReady)
			{
				C2S_DEBUG_VALTAN_PATTERN_FLOW_START exact{};
				exact.iRequestSequence = 1u;
				exact.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
				exact.strBossPlacementId = "boss.valtan.center";
				exact.strFlowId = "flow.valtan.boss-tool.default";
				exact.strFlowRevision = string(64u, 'd');
				exact.iInterStepPursuitMs = savedSequence->iInterStepPursuitMs;

				for (size_t index = 0u; index < savedSequence->PatternIds.size(); ++index)
				{
					exact.Slots.push_back(
						{"flow.valtan.boss-tool.default.node." + std::to_string(index + 1u),
						 savedSequence->PatternIds[index]});
				}

				exact.strStartSlotId = exact.Slots.front().strSlotId;

				SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

				if (nullptr != boss)
				{
					boss->iCurrentHp -= 123u;
				}

				room.m_Players.at(NEXT_OWNER_PLAYER).CooldownEndTickBySkillId.emplace(34000u, 9000u);

				const auto beforeMismatch = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
				const auto navigationRevision = room.m_ServerNavigation.Get_Revision();
				const auto collisionRevision = room.m_ServerCollisionSystem.Get_Revision();
				auto reordered = exact;
				std::swap(reordered.Slots[0], reordered.Slots[1]);
				uint32_t roomFlowEpoch = 0u;
				GameplayDataRevision pinnedRevision{};
				string reason;
				const auto rejected = room.Evaluate_ValtanPatternFlowStart(
					NEXT_OWNER_SESSION,
					reordered,
					roomFlowEpoch,
					pinnedRevision,
					reason);

				boss = room.Find_TestBoss();

				const bool rejectedBeforeReset =
					nullptr != boss && VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW == rejected &&
					!reason.empty() && 0u == roomFlowEpoch && !pinnedRevision.Is_Valid() &&
					beforeMismatch == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture) &&
					navigationRevision == room.m_ServerNavigation.Get_Revision() &&
					collisionRevision == room.m_ServerCollisionSystem.Get_Revision() &&
					boss->iCurrentHp + 123u == boss->iMaximumHp &&
					room.m_Players.at(NEXT_OWNER_PLAYER).CooldownEndTickBySkillId.contains(34000u) &&
					!room.Is_ValtanPatternFlowRunning();

				exact.iRequestSequence = 2u;

				const auto admitted = room.Evaluate_ValtanPatternFlowStart(
					NEXT_OWNER_SESSION,
					exact,
					roomFlowEpoch,
					pinnedRevision,
					reason);

				boss = room.Find_TestBoss();

				const bool freshResetCommitted =
					nullptr != boss && VALTAN_PATTERN_FLOW_RESULT::QUEUED == admitted && reason.empty() &&
					0u != roomFlowEpoch && pinnedRevision == exact.ExpectedDefinitionRevision &&
					boss->iCurrentHp == boss->iMaximumHp &&
					room.m_Players.at(NEXT_OWNER_PLAYER).CooldownEndTickBySkillId.empty() &&
					room.Is_ValtanPatternFlowRunning() &&
					BOSS_PATTERN_SEQUENCE_MODE::ORDERED_ONCE_THEN_IDLE == room.m_ValtanPatternFlowTest.Sequence.eMode &&
					0u == room.m_ValtanPatternFlowTest.iStartSlotIndex &&
					room.m_ValtanPatternFlowTest.Sequence.PatternIds == savedSequence->PatternIds &&
					room.m_ValtanPatternFlowTest.Sequence.TransitionPursuitMs == savedSequence->TransitionPursuitMs;

				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();

				const bool startedAtPattern01 = nullptr != boss &&
												boss->strPatternId == savedSequence->PatternIds.front() &&
												boss->PinnedDefinitionRevision == exact.ExpectedDefinitionRevision;

				tests.Require(
					rejectedBeforeReset && freshResetCommitted && startedAtPattern01,
					"Boss Tool Restart rejects a reordered saved Flow without mutation, then fresh-resets and starts exact Server-active scriptedSequence Pattern 01");
			}
			else
			{
				tests.Require(false, "Boss Tool Restart canonical scriptedSequence fixture is available");
			}

			fixture.Session->Request_Close();
		}
		{
			/* Restart while the previous program is still QUEUED. Admission must
		   invalidate that exact pending epoch, reset once, and stage the new saved
		   first slot. Retrying the accepted identity only replays its receipt edge. */
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"",
				false);
			CGameRoom& room = *fixture.Room;
			auto original = CValtanResetlessNextChecks::Make_RestartFlow();
			original.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			uint32_t epoch = 0u;
			GameplayDataRevision pin{};
			string reason;
			const auto originalQueued =
				room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION, original, epoch, pin, reason);
			const uint32_t originalEpoch = epoch;
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

			if (nullptr != boss)
			{
				boss->iCurrentHp -= 123u;
			}

			room.m_Players.at(NEXT_OWNER_PLAYER).CooldownEndTickBySkillId.emplace(34000u, 9000u);

			auto replacement = original;
			replacement.iRequestSequence = 2u;
			replacement.strFlowRevision = string(64u, 'b');
			std::rotate(replacement.Slots.begin(), replacement.Slots.begin() + 2u, replacement.Slots.end());
			replacement.strStartSlotId = replacement.Slots.front().strSlotId;

			const auto replacementQueued =
				room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION, replacement, epoch, pin, reason);
			const uint32_t replacementEpoch = epoch;
			boss = room.Find_TestBoss();

			const bool replacedQueuedFresh =
				nullptr != boss && VALTAN_PATTERN_FLOW_RESULT::QUEUED == originalQueued &&
				VALTAN_PATTERN_FLOW_RESULT::QUEUED == replacementQueued && originalEpoch != replacementEpoch &&
				pin == replacement.ExpectedDefinitionRevision && boss->iCurrentHp == boss->iMaximumHp &&
				room.m_Players.at(NEXT_OWNER_PLAYER).CooldownEndTickBySkillId.empty() &&
				CGameRoom::VALTAN_PATTERN_FLOW_TEST_PHASE::PENDING == room.m_ValtanPatternFlowTest.ePhase &&
				0u == room.m_ValtanPatternFlowTest.iStartSlotIndex &&
				vector<string>{"VALTAN_FIST_IN_OUT", "VALTAN_WHIRLWIND", "VALTAN_FOUR_SLASH"} ==
					room.m_ValtanPatternFlowTest.Sequence.PatternIds;
			const size_t lifecycleCountBeforeRetry = room.m_PendingValtanPatternFlowLifecycle.size();

			if (nullptr != boss)
			{
				boss->iCurrentHp -= 7u;
			}

			const uint64_t hpBeforeRetry = nullptr == boss ? 0u : boss->iCurrentHp;
			uint32_t retryEpoch = 0u;
			GameplayDataRevision retryPin{};
			string retryReason;
			const auto duplicate = room.Evaluate_ValtanPatternFlowStart(
				NEXT_OWNER_SESSION,
				replacement,
				retryEpoch,
				retryPin,
				retryReason);
			const bool duplicateReplayedPending =
				nullptr != boss && VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED == duplicate &&
				retryEpoch == replacementEpoch && retryPin == pin && boss->iCurrentHp == hpBeforeRetry &&
				room.m_ValtanPatternFlowTest.iRoomFlowEpoch == replacementEpoch &&
				room.m_PendingValtanPatternFlowLifecycle.size() == lifecycleCountBeforeRetry + 1u &&
				room.m_PendingValtanPatternFlowLifecycle.back().Message.eState ==
					VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING &&
				room.m_PendingValtanPatternFlowLifecycle.back().Message.iRoomFlowEpoch == replacementEpoch;

			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();
			tests.Require(
				replacedQueuedFresh && duplicateReplayedPending && nullptr != boss &&
					boss->strPatternId == replacement.Slots.front().strPatternId &&
					boss->PinnedDefinitionRevision == replacement.ExpectedDefinitionRevision,
				"Restart replaces a QUEUED saved Flow from Pattern 01, while an exact unconfirmed retry only replays its PENDING receipt without a second reset");
			fixture.Session->Request_Close();
		}
		{
			/* Lifecycle correlation is a wire contract on its own. Exercise it
		   without relying on one pattern's duration: the second PENDING crosses
		   UINT32_MAX, then Stop loses the authoritative boss pointer. */
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"",
				false);
			CGameRoom& room = *fixture.Room;
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			auto& flow = room.m_ValtanPatternFlowTest;
			flow.ePhase = CGameRoom::VALTAN_PATTERN_FLOW_TEST_PHASE::PENDING;
			flow.iOwnerSessionId = NEXT_OWNER_SESSION;
			flow.iOwnerPlayerId = NEXT_OWNER_PLAYER;
			flow.iBossEntityId = nullptr == boss ? INVALID_NET_ENTITY_ID : boss->iNetEntityId;
			flow.iRequestSequence = 91u;
			flow.iRoomFlowEpoch = 92u;
			flow.iFirstPatternSequence = (numeric_limits<uint32_t>::max)();
			flow.iStartSlotIndex = 1u;
			flow.strBossPlacementId = "boss.valtan.center";
			flow.strFlowId = "flow.valtan.lifecycle-correlation-contract";
			flow.strFlowRevision = string(64u, 'c');
			flow.strStartSlotId = "flow.slot.000091";
			flow.Slots = {
				{"flow.slot.000007", "VALTAN_FIST_IN_OUT"},
				{"flow.slot.000091", "VALTAN_WHIRLWIND"},
				{"flow.slot.000003", "VALTAN_FOUR_SLASH"}};
			flow.Sequence.PatternIds = {"VALTAN_WHIRLWIND", "VALTAN_FOUR_SLASH"};
			flow.PinnedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();

			if (nullptr != boss)
			{
				boss->iRotationStepIndex = 0u;
				boss->iPatternSequence = (numeric_limits<uint32_t>::max)();
				room.Queue_ValtanPatternFlowLifecycle(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING, boss);
				room.Queue_ValtanPatternFlowLifecycle(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, boss);
				boss->iRotationStepIndex = 1u;
				room.Queue_ValtanPatternFlowLifecycle(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING, boss);
				room.Queue_ValtanPatternFlowLifecycle(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD, nullptr);
			}

			const auto edges = room.m_PendingValtanPatternFlowLifecycle;
			flow.iOwnerSessionId = INVALID_SESSION_ID;
			room.Queue_ValtanPatternFlowLifecycle(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED, nullptr);

			const bool missingOwnerDropped = edges.size() == room.m_PendingValtanPatternFlowLifecycle.size();
			const bool exactCorrelation =
				4u == edges.size() && edges[0].iSessionId == NEXT_OWNER_SESSION &&
				edges[0].Message.eState == VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING &&
				edges[0].Message.iPatternSequence == (numeric_limits<uint32_t>::max)() &&
				edges[0].Message.strCurrentSlotId == "flow.slot.000091" && edges[0].Message.iCurrentSlotOrdinal == 2u &&
				edges[1].Message.eState == VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE &&
				edges[1].Message.iPatternSequence == edges[0].Message.iPatternSequence &&
				edges[1].Message.strCurrentSlotId == edges[0].Message.strCurrentSlotId &&
				edges[2].Message.eState == VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING &&
				edges[2].Message.iPatternSequence == 1u && edges[2].Message.strCurrentSlotId == "flow.slot.000003" &&
				edges[2].Message.iCurrentSlotOrdinal == 3u &&
				edges[3].Message.eState == VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD &&
				edges[3].Message.iPatternSequence == edges[2].Message.iPatternSequence &&
				edges[3].Message.strCurrentSlotId == edges[2].Message.strCurrentSlotId &&
				edges[3].Message.iCurrentSlotOrdinal == edges[2].Message.iCurrentSlotOrdinal;

			tests.Require(
				nullptr != boss && exactCorrelation && missingOwnerDropped,
				"Keep the last emitted slot/sequence through wrap and PENDING-to-Stop with no boss, and never fabricate a missing owner recipient");
			room.m_PendingValtanPatternFlowLifecycle.clear();
			room.m_ValtanPatternFlowTest = {};
			fixture.Session->Request_Close();
		}

		for (uint32_t mode = 0u; mode < 3u; ++mode)
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				mode == 0u ? "VALTAN_GHOST_FINALE" : "",
				mode == 0u);
			CGameRoom& room = *fixture.Room;
			auto flow = CValtanResetlessNextChecks::Make_RestartFlow();
			flow.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			flow.Slots = {{"flow.slot.000091", "VALTAN_GHOST_FINALE"}, {"flow.slot.000003", "VALTAN_FIST_IN_OUT"}};
			uint32_t epoch = 0u;
			GameplayDataRevision pin{};
			string reason;
			bool admitted = true;

			if (mode != 0u)
			{
				admitted = VALTAN_PATTERN_FLOW_RESULT::QUEUED ==
						   room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION, flow, epoch, pin, reason);
			}

			for (uint32_t tick = 0u; tick < 900u && room.Is_Ready(); ++tick)
			{
				const SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

				if (nullptr != boss && boss->iPatternSequence >= 3u)
				{
					break;
				}

				room.Tick(1.f / 30.f);
			}

			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			const uint32_t predecessor = nullptr == boss ? 0u : boss->iPatternSequence;
			const bool observedCycles = admitted && room.Is_Ready() && nullptr != boss && predecessor >= 3u &&
										boss->strPatternId == "VALTAN_GHOST_FINALE";
			bool queued = false;

			if (mode == 2u)
			{
				C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT stop{};
				stop.iControlSequence = 1u;
				stop.iRoomFlowEpoch = epoch;
				stop.strFlowId = flow.strFlowId;
				queued = VALTAN_PATTERN_FLOW_RESULT::QUEUED ==
						 room.Evaluate_ValtanPatternFlowStopAfterCurrent(NEXT_OWNER_SESSION, stop, epoch, pin, reason);
			}
			else
			{
				const auto next = mode == 0u
									  ? CValtanResetlessNextChecks::Make_NextControl(room, 2u, "VALTAN_FIST_IN_OUT")
									  : CValtanResetlessNextChecks::Make_LiveNext(room, 2u, "VALTAN_FIST_IN_OUT");
				uint32_t bar = 0u;
				queued = VALTAN_TEST_RESULT::QUEUED == room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, next, bar);
			}

			bool terminal = false;

			for (uint32_t tick = 0u; tick < 500u && room.Is_Ready(); ++tick)
			{
				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();

				if (nullptr == boss)
				{
					break;
				}

				terminal =
					mode == 2u
						? (!room.Is_ValtanPatternFlowRunning() && boss->strPatternId.empty() &&
						   boss->bAutomaticPatternSequenceTestHold && boss->iPatternSequence == predecessor)
						: (boss->strPatternId == "VALTAN_FIST_IN_OUT" && boss->iPatternSequence == predecessor + 1u);

				if (terminal)
				{
					break;
				}
			}

			const bool noGhosts =
				CValtanResetlessNextChecks::Has_WorldEntities(room.m_WorldEntities.begin(), room.m_WorldEntities.end());

			tests.Require(
				observedCycles && queued && terminal && noGhosts,
				mode == 2u
					? "Flow Stop after two finale cycles finishes the current cycle and removes ghosts"
					: "Next after two finale cycles preserves current predecessor identity and starts exactly one successor");

			if (mode == 2u)
			{
				set<uint32_t> reportedCycles;
				bool exactStopSequence = false;

				for (const auto& frame : fixture.Session->m_OutboundFrames)
				{
					PACKET_HEADER header{};

					if (!Read_Packet_Header(frame.Bytes, header) ||
						PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE != header.ePacketType)
					{
						continue;
					}

					CPacketReader reader{span<const uint8_t>(
						frame.Bytes.data() + PACKET_HEADER_BYTES,
						frame.Bytes.size() - PACKET_HEADER_BYTES)};
					S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE edge{};

					if (!Read_Message(reader, edge))
					{
						continue;
					}

					if (edge.eState == VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE &&
						edge.strCurrentSlotId == "flow.slot.000091")
					{
						reportedCycles.insert(edge.iPatternSequence);
					}

					if (edge.eState == VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD)
					{
						exactStopSequence = edge.iPatternSequence == predecessor;
					}
				}

				tests.Require(
					reportedCycles.size() >= 3u && exactStopSequence,
					"Same-slot finale Flow republishes every fresh occurrence and stops with its actual latest sequence");
			}

			fixture.Session->Request_Close();
		}

		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"",
				false);
			CGameRoom& room = *fixture.Room;
			room.Tick(1.f / 30.f);
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			const auto predecessorSequence = boss->iPatternSequence;
			const string predecessorId = boss->strPatternId;
			boss->iCurrentHp -= 123u;
			room.m_Players.at(NEXT_OWNER_PLAYER).iCurrentResource = 31u;
			room.m_Players.at(NEXT_OWNER_PLAYER).CooldownEndTickBySkillId.emplace(34000u, 9000u);

			const auto before = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			const auto navigationRevision = room.m_ServerNavigation.Get_Revision();
			const auto collisionRevision = room.m_ServerCollisionSystem.Get_Revision();
			auto request = CValtanResetlessNextChecks::Make_LiveNext(room, 1u, "VALTAN_FIST_IN_OUT");
			uint32_t bar = 0u;
			const auto queued = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, request, bar);
			const auto after = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			const auto epoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;
			const auto duplicate = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, request, bar);
			tests.Require(
				!predecessorId.empty() && 0u != predecessorSequence && VALTAN_TEST_RESULT::QUEUED == queued &&
					duplicate == queued && before == after && !before[0].empty() &&
					navigationRevision == room.m_ServerNavigation.Get_Revision() &&
					collisionRevision == room.m_ServerCollisionSystem.Get_Revision() && 0u != epoch &&
					epoch == room.m_ValtanPatternIdTest.iRoomTestEpoch &&
					room.m_ValtanPatternIdTest.bAdoptedLivePredecessor && room.m_ValtanNextPattern.Get_Reservation() &&
					predecessorSequence + 1u == room.m_ValtanNextPattern.Get_Reservation()->iExpectedPatternSequence,
				"Live Next adopts the real Product occurrence without reset and exact retry keeps its epoch");
			uint32_t terminalTick = 0u;
			uint32_t nextStartTick = 0u;

			for (uint32_t tick = 0u; tick < 1800u && room.Is_Ready(); ++tick)
			{
				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();

				if (predecessorSequence == boss->iPatternSequence &&
					SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == boss->PatternTerminalReceipt.eResult)
				{
					terminalTick = room.m_iServerTick;
				}

				if (boss->iPatternSequence > predecessorSequence)
				{
					nextStartTick = room.m_iServerTick;
					break;
				}
			}

			const auto edges = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);

			const bool noInventedCurrent =
				CValtanResetlessNextChecks::Check_Edges(predecessorSequence, edges.begin(), edges.end());

			tests.Require(
				room.Is_Ready() && 0u != terminalTick && nextStartTick == terminalTick + 1u &&
					boss->iPatternSequence == predecessorSequence + 1u && boss->strPatternId == "VALTAN_FIST_IN_OUT" &&
					noInventedCurrent && CValtanResetlessNextChecks::Run_ResetlessNextUntilHold(room),
				"Live Product Next starts once on the tick after actual completion and never fabricates a predecessor lifecycle");
			fixture.Session->Request_Close();
		}

		for (const bool waitForPlayer : {false, true})
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"",
				false);
			CGameRoom& room = *fixture.Room;
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

			if (waitForPlayer)
			{
				auto& player = room.m_Players.at(NEXT_OWNER_PLAYER);
				player.iCurrentHp = 0u;
				player.eAction = PLAYER_ACTION_STATE::DEAD;
				player.isCombatReady = false;
			}

			const auto before = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			auto request = CValtanResetlessNextChecks::Make_LiveNext(room, 1u, "VALTAN_FIST_IN_OUT");
			uint32_t bar = 0u;
			const auto queued = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, request, bar);
			const bool noReset = before == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();

			const bool consumedAtCommit =
				0u == boss->iPatternSequence && boss->strPatternId.empty() &&
				SERVER_BOSS_PATTERN_TERMINAL_RESULT::NONE == boss->PatternTerminalReceipt.eResult &&
				CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::PENDING == room.m_ValtanPatternIdTest.ePhase &&
				!room.m_ValtanNextPattern.Get_Reservation();
			bool waitedWithoutRevive = true;

			if (waitForPlayer)
			{
				for (uint32_t tick = 0u; tick < 30u; ++tick)
				{
					room.Tick(1.f / 30.f);
				}

				waitedWithoutRevive = 0u == room.m_Players.at(NEXT_OWNER_PLAYER).iCurrentHp &&
									  0u == boss->iPatternSequence &&
									  room.m_ValtanPatternIdTest.bReportedWaitingForPlayer;
				C2S_REVIVE_PLAYER revive{};
				revive.iClientSequence = 1u;
				room.Handle_RevivePlayer(NEXT_OWNER_SESSION, revive);
			}

			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();
			tests.Require(
				VALTAN_TEST_RESULT::QUEUED == queued && noReset && consumedAtCommit && waitedWithoutRevive &&
					1u == boss->iPatternSequence && boss->strPatternId == request.strPatternId,
				"Idle live Next consumes at the commit seam, starts on the following tick and never fabricates completion or revive");
			fixture.Session->Request_Close();
		}

		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"",
				false);
			CGameRoom& room = *fixture.Room;
			room.Tick(1.f / 30.f);
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			const auto before = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			uint32_t bar = 0u;
			auto stale = CValtanResetlessNextChecks::Make_LiveNext(room, 1u, "VALTAN_FIST_IN_OUT");
			++stale.iPredecessorPatternSequence;

			const auto staleVerdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, stale, bar);
			auto unknown = CValtanResetlessNextChecks::Make_LiveNext(room, 2u, "VALTAN_NO_SUCH_PATTERN");
			const auto unknownVerdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, unknown, bar);
			const auto* patterns = room.m_GameplayCatalog.Find_BossPatterns("ENCOUNTER_VALTAN");
			auto unmanaged = patterns->begin();

			for (; unmanaged != patterns->end(); ++unmanaged)
			{
				const BOSS_PATTERN_DEFINITION& pattern = *unmanaged;

				if (!pattern.bAuthoringMasterManaged)
				{
					break;
				}
			}

			auto retired = CValtanResetlessNextChecks::Make_LiveNext(
				room,
				3u,
				unmanaged == patterns->end() ? "VALTAN_NO_SUCH_PATTERN" : unmanaged->strPatternId);
			const auto unmanagedVerdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, retired, bar);
			const bool rejectionPreserved = before == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture) &&
											!room.m_ValtanNextPattern.Get_Reservation();
			auto staleDefinition = CValtanResetlessNextChecks::Make_LiveNext(room, 4u, "VALTAN_FIST_IN_OUT");
			staleDefinition.ExpectedDefinitionRevision.Bytes.front() ^= 0xffu;

			const auto staleDefinitionVerdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, staleDefinition, bar);
			const auto staleDefinitionRetry = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, staleDefinition, bar);
			boss->bMechanicLedgerRequiresReset = true;

			const auto failedBefore = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			auto failed = CValtanResetlessNextChecks::Make_LiveNext(room, 5u, "VALTAN_FIST_IN_OUT");
			const auto failedVerdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, failed, bar);
			tests.Require(
				VALTAN_TEST_RESULT::REJECTED_STALE_TEST == staleVerdict &&
					VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE == unknownVerdict &&
					unmanaged != patterns->end() &&
					VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE == unmanagedVerdict &&
					VALTAN_TEST_RESULT::REJECTED_STALE_TEST == staleDefinitionVerdict &&
					staleDefinitionVerdict == staleDefinitionRetry && rejectionPreserved &&
					VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE == failedVerdict &&
					failedBefore == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture) &&
					!room.m_ValtanNextPattern.Get_Reservation(),
				"Stale live sequence, unknown/unmanaged pattern and a failed mechanic ledger preserve existing gameplay");
			fixture.Session->Request_Close();
		}
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"",
				false);
			CGameRoom& room = *fixture.Room;
			auto flow = CValtanResetlessNextChecks::Make_RestartFlow();
			flow.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			uint32_t epoch = 0u;
			GameplayDataRevision pin{};
			string reason;
			const auto started = room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION, flow, epoch, pin, reason);
			room.Tick(1.f / 30.f);
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			const auto predecessor = boss->iPatternSequence;
			room.m_PlayerIdBySessionId.emplace(NEXT_OWNER_SESSION + 1u, NEXT_OWNER_PLAYER);

			auto live = CValtanResetlessNextChecks::Make_LiveNext(room, 1u, "VALTAN_FIST_IN_OUT");
			uint32_t bar = 0u;
			const auto foreignBefore = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			const auto foreign = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION + 1u, live, bar);
			const bool foreignPreserved =
				foreignBefore == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture) &&
				room.Is_ValtanPatternFlowRunning();

			room.m_PlayerIdBySessionId.erase(NEXT_OWNER_SESSION + 1u);
			auto& player = room.m_Players.at(NEXT_OWNER_PLAYER);
			player.iCurrentHp = 0u;
			player.eAction = PLAYER_ACTION_STATE::DEAD;
			player.isCombatReady = false;
			room.Tick(1.f / 30.f);

			const bool predecessorWaitedIdle =
				boss->iPatternSequence == predecessor && boss->strPatternId.empty() &&
				SERVER_ENTITY_ACTION::IDLE == boss->eAction && !boss->bAutomaticPatternSequenceStepRunning &&
				!boss->bAutomaticPatternSequencePausedForRevive && !boss->bMechanicLedgerRequiresReset &&
				SERVER_BOSS_PATTERN_TERMINAL_RESULT::ABORTED == boss->PatternTerminalReceipt.eResult &&
				boss->PatternTerminalReceipt.iPatternSequence == predecessor;
			const auto before = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			const auto queued = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, live, bar);
			const bool adopted = before == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture) &&
								 !room.Is_ValtanPatternFlowRunning();

			for (uint32_t tick = 0u; tick < 15u; ++tick)
			{
				room.Tick(1.f / 30.f);
			}

			const bool reservedNextWaitedForTarget =
				boss->iPatternSequence == predecessor && boss->strPatternId.empty() &&
				SERVER_ENTITY_ACTION::IDLE == boss->eAction && !boss->bMechanicLedgerRequiresReset &&
				CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::PENDING == room.m_ValtanPatternIdTest.ePhase &&
				room.m_ValtanPatternIdTest.bReportedWaitingForPlayer &&
				room.m_ValtanPatternIdTest.strPatternId == live.strPatternId &&
				boss->PendingPatternIds.end() !=
					std::find(boss->PendingPatternIds.begin(), boss->PendingPatternIds.end(), live.strPatternId);
			C2S_REVIVE_PLAYER revive{};
			revive.iClientSequence = 1u;
			room.Handle_RevivePlayer(NEXT_OWNER_SESSION, revive);
			room.Tick(1.f / 30.f);

			const bool promotedAfterTargetAdmission = boss->iPatternSequence == predecessor + 1u &&
													  boss->strPatternId == live.strPatternId &&
													  !boss->bMechanicLedgerRequiresReset;

			tests.Require(
				VALTAN_PATTERN_FLOW_RESULT::QUEUED == started && VALTAN_TEST_RESULT::REJECTED_NOT_OWNER == foreign &&
					foreignPreserved && VALTAN_TEST_RESULT::QUEUED == queued && adopted && predecessorWaitedIdle &&
					reservedNextWaitedForTarget && promotedAfterTargetAdmission,
				"Live Next replaces its owner's Flow remainder after a targetless predecessor parks IDLE, then starts the reserved pattern only after target admission");
			fixture.Session->Request_Close();
		}
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"",
				false);
			CGameRoom& room = *fixture.Room;
			auto original = CValtanResetlessNextChecks::Make_RestartFlow();
			original.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			uint32_t epoch = 0u;
			GameplayDataRevision pin{};
			string reason;
			const auto started = room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION, original, epoch, pin, reason);
			room.Tick(1.f / 30.f);
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			const auto originalEpoch = epoch;
			boss->iCurrentHp -= 123u;
			room.m_Players.at(NEXT_OWNER_PLAYER).CooldownEndTickBySkillId.emplace(34000u, 9000u);

			const auto before = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			auto invalid = original;
			invalid.iRequestSequence = 2u;
			invalid.Slots.back().strPatternId = "VALTAN_NO_SUCH_PATTERN";

			const auto invalidVerdict =
				room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION, invalid, epoch, pin, reason);
			const bool invalidPreserved = before == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture) &&
										  room.m_ValtanPatternFlowTest.iRoomFlowEpoch == originalEpoch;

			room.m_PlayerIdBySessionId.emplace(NEXT_OWNER_SESSION + 1u, NEXT_OWNER_PLAYER);

			const auto foreign =
				room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION + 1u, original, epoch, pin, reason);
			const bool foreignPreserved = before == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			room.m_PlayerIdBySessionId.erase(NEXT_OWNER_SESSION + 1u);
			auto* placement = const_cast<WORLD_BOOTSTRAP_PLACEMENT*>(room.Find_Placement("boss.valtan.center"));
			placement->isEnabled = true;

			auto preflightFailure = original;
			preflightFailure.iRequestSequence = 3u;

			const auto failedReset =
				room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION, preflightFailure, epoch, pin, reason);

			placement->isEnabled = false;

			const bool failedResetPreserved = before == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture) &&
											  room.m_ValtanPatternFlowTest.iRoomFlowEpoch == originalEpoch;
			const GameplayDataRevision predecessorDefinitionRevision =
				room.m_ValtanPatternFlowTest.PinnedDefinitionRevision;
			GameplayDataRevision replacementDefinitionRevision = predecessorDefinitionRevision;
			replacementDefinitionRevision.Bytes[29] ^= 0x57u;
			vector<wchar_t> flowRestartPathBuffer(32768u);
			std::filesystem::path flowRestartDataRoot;
			const DWORD flowRestartConfigured = GetEnvironmentVariableW(
				L"LOSTARK_SERVER_DATA_ROOT",
				flowRestartPathBuffer.data(),
				static_cast<DWORD>(flowRestartPathBuffer.size()));

			if (flowRestartConfigured > 0u && flowRestartConfigured < flowRestartPathBuffer.size())
			{
				flowRestartDataRoot = flowRestartPathBuffer.data();
			}
			else if (
				GetModuleFileNameW(
					nullptr,
					flowRestartPathBuffer.data(),
					static_cast<DWORD>(flowRestartPathBuffer.size())) > 0u)
			{
				flowRestartDataRoot =
					std::filesystem::path(flowRestartPathBuffer.data()).parent_path().parent_path() / L"DataFiles";
			}

			error_code flowRestartPathError;
			const auto flowRestartBootstrapPath = std::filesystem::canonical(
				flowRestartDataRoot / L"Gameplay" / L"Gameplay.bootstrap",
				flowRestartPathError);
			auto flowReplacementGeneration = std::make_shared<CGameplayCatalog>();
			string flowReplacementActivationStatus;
			const bool flowReplacementActivated =
				!flowRestartPathError &&
				flowReplacementGeneration->Load_FromBootstrap(
					flowRestartBootstrapPath,
					predecessorDefinitionRevision,
					replacementDefinitionRevision) &&
				room.Stage_GameplayGeneration(
					7002u,
					predecessorDefinitionRevision,
					flowReplacementGeneration,
					flowReplacementActivationStatus) &&
				room.Commit_GameplayGeneration(7002u) &&
				predecessorDefinitionRevision == room.m_ValtanPatternFlowTest.PinnedDefinitionRevision &&
				predecessorDefinitionRevision == boss->PinnedDefinitionRevision &&
				replacementDefinitionRevision == room.m_GameplayCatalog.Get_ActiveRevision();
			auto replacement = original;
			replacement.iRequestSequence = 4u;
			replacement.ExpectedDefinitionRevision = replacementDefinitionRevision;
			replacement.strFlowRevision = string(64u, 'b');
			replacement.Slots = {original.Slots[2], original.Slots[0], original.Slots[1]};
			replacement.strStartSlotId = replacement.Slots.front().strSlotId;

			const auto restarted =
				room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION, replacement, epoch, pin, reason);
			const auto newEpoch = epoch;
			const bool resetOnce =
				boss->iCurrentHp == boss->iMaximumHp &&
				room.m_Players.at(NEXT_OWNER_PLAYER).CooldownEndTickBySkillId.empty() &&
				pin == replacementDefinitionRevision &&
				room.m_ValtanPatternFlowTest.PinnedDefinitionRevision == replacementDefinitionRevision &&
				boss->PinnedDefinitionRevision == replacementDefinitionRevision;

			boss->iCurrentHp -= 17u;

			const auto after = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			const auto duplicate =
				room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION, replacement, epoch, pin, reason);
			C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT staleStop{};
			staleStop.iControlSequence = 1u;
			staleStop.strFlowId = original.strFlowId;
			staleStop.iRoomFlowEpoch = originalEpoch;

			const auto stopped =
				room.Evaluate_ValtanPatternFlowStopAfterCurrent(NEXT_OWNER_SESSION, staleStop, epoch, pin, reason);
			const bool duplicatePreserved = after == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture) &&
											room.m_ValtanPatternFlowTest.iRoomFlowEpoch == newEpoch;
			vector<string> observed;
			auto priorSequence = boss->iPatternSequence;

			for (uint32_t tick = 0u; tick < 1500u && room.Is_ValtanPatternFlowRunning(); ++tick)
			{
				room.Tick(1.f / 30.f);

				if (!boss->strPatternId.empty() && boss->iPatternSequence != priorSequence)
				{
					observed.push_back(boss->strPatternId);
					priorSequence = boss->iPatternSequence;
				}
			}

			const vector<string> expected{"VALTAN_FIST_IN_OUT", "VALTAN_WHIRLWIND", "VALTAN_FOUR_SLASH"};
			boss = room.Find_TestBoss();

			const uint32_t completedSequence = nullptr == boss ? 0u : boss->iPatternSequence;
			const uint64_t completedHp = nullptr == boss ? 0u : boss->iCurrentHp;
			const size_t lifecycleCountBeforeCompletedRetry = room.m_PendingValtanPatternFlowLifecycle.size();
			uint32_t completedRetryEpoch = 0u;
			GameplayDataRevision completedRetryPin{};
			string completedRetryReason;
			const auto completedRetry = room.Evaluate_ValtanPatternFlowStart(
				NEXT_OWNER_SESSION,
				replacement,
				completedRetryEpoch,
				completedRetryPin,
				completedRetryReason);
			const bool completedReceiptReplayedWithoutRestart =
				nullptr != boss && VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED == completedRetry &&
				completedRetryEpoch == newEpoch && completedRetryPin == replacementDefinitionRevision &&
				!room.Is_ValtanPatternFlowRunning() && boss->iPatternSequence == completedSequence &&
				boss->iCurrentHp == completedHp &&
				room.m_PendingValtanPatternFlowLifecycle.size() == lifecycleCountBeforeCompletedRetry + 1u &&
				room.m_PendingValtanPatternFlowLifecycle.back().Message.eState ==
					VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::COMPLETED_HOLD &&
				room.m_PendingValtanPatternFlowLifecycle.back().Message.iRoomFlowEpoch == newEpoch;

			tests.Require(
				VALTAN_PATTERN_FLOW_RESULT::QUEUED == started &&
					VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW == invalidVerdict && invalidPreserved &&
					VALTAN_PATTERN_FLOW_RESULT::REJECTED_CONFLICT == foreign && foreignPreserved &&
					VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW == failedReset && failedResetPreserved &&
					flowReplacementActivated && VALTAN_PATTERN_FLOW_RESULT::QUEUED == restarted &&
					newEpoch != originalEpoch && resetOnce &&
					VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED == duplicate &&
					VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW == stopped && duplicatePreserved &&
					observed == expected && !room.Is_ValtanPatternFlowRunning() &&
					boss->bAutomaticPatternSequenceTestHold && completedReceiptReplayedWithoutRestart,
				"Reload replaces an owned active Flow with the exact new saved array and newly Server-active definition revision from its first sparse slot; duplicate retries preserve the admitted run and replay its completed receipt without restarting");
			fixture.Session->Request_Close();
		}

		for (const bool finishPredecessor : {false, true})
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"VALTAN_FIST_IN_OUT");
			CGameRoom& room = *fixture.Room;
			const bool ready = !finishPredecessor || CValtanResetlessNextChecks::Run_ResetlessNextUntilHold(room);
			const auto before = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			const auto oldEpoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;
			const auto oldPatternSequence = room.m_ValtanPatternIdTest.iExpectedPatternSequence;
			auto flow = CValtanResetlessNextChecks::Make_RestartFlow();
			flow.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			uint32_t epoch = 0u;
			GameplayDataRevision pin{};
			string reason;
			room.m_PlayerIdBySessionId.emplace(NEXT_OWNER_SESSION + 1u, NEXT_OWNER_PLAYER);

			const auto foreign =
				room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION + 1u, flow, epoch, pin, reason);
			const bool preserved = before == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture) &&
								   room.m_ValtanPatternIdTest.iRoomTestEpoch == oldEpoch;

			room.m_PlayerIdBySessionId.erase(NEXT_OWNER_SESSION + 1u);

			const auto owned = room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION, flow, epoch, pin, reason);
			const bool sentLifecycle = room.Flush_ValtanPatternIdTestLifecycle();
			const auto edges = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);

			const bool invalidatedPreviousIdentity =
				CValtanResetlessNextChecks::Has_Edges(oldEpoch, oldPatternSequence, edges.begin(), edges.end());

			tests.Require(
				ready && VALTAN_PATTERN_FLOW_RESULT::REJECTED_CONFLICT == foreign && preserved &&
					VALTAN_PATTERN_FLOW_RESULT::QUEUED == owned && sentLifecycle && invalidatedPreviousIdentity &&
					room.Is_ValtanPatternFlowRunning() && !room.m_ValtanNextPattern.Get_Reservation() &&
					CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::INACTIVE == room.m_ValtanPatternIdTest.ePhase,
				"Reload requires the isolated owner and invalidates the exact active or completed-hold Next identity");
			fixture.Session->Request_Close();
		}

		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"",
				false);
			CGameRoom& room = *fixture.Room;
			room.Tick(1.f / 30.f);

			auto live = CValtanResetlessNextChecks::Make_LiveNext(room, 1u, "VALTAN_FIST_IN_OUT");
			uint32_t bar = 0u;
			const auto queued = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, live, bar);
			const auto oldEpoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;
			auto flow = CValtanResetlessNextChecks::Make_RestartFlow();
			flow.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			uint32_t epoch = 0u;
			GameplayDataRevision pin{};
			string reason;
			const auto restarted = room.Evaluate_ValtanPatternFlowStart(NEXT_OWNER_SESSION, flow, epoch, pin, reason);
			const auto before = CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture);
			const auto duplicateLive = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, live, bar);
			auto staleNext = live;
			staleNext.iRequestSequence = 2u;
			staleNext.eOperation = VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID;
			staleNext.iPredecessorRoomTestEpoch = oldEpoch;

			const auto stale = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, staleNext, bar);
			tests.Require(
				VALTAN_TEST_RESULT::QUEUED == queued && VALTAN_PATTERN_FLOW_RESULT::QUEUED == restarted &&
					duplicateLive == queued && VALTAN_TEST_RESULT::REJECTED_STALE_TEST == stale &&
					before == CValtanResetlessNextChecks::Capture_LiveNextGameplay(fixture) &&
					room.Is_ValtanPatternFlowRunning() && !room.m_ValtanNextPattern.Get_Reservation() &&
					room.m_ValtanPatternFlowTest.iRoomFlowEpoch == epoch,
				"Reload can replace an owned live Next chain and stale epoch-zero replay or old Next cannot retake the new Flow");
			fixture.Session->Request_Close();
		}
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"VALTAN_FIST_IN_OUT");
			CGameRoom& room = *fixture.Room;

			room.m_Players.at(NEXT_OWNER_PLAYER).CooldownEndTickBySkillId.emplace(34000u, 9000u);

			const auto before = CValtanResetlessNextChecks::Capture_Gameplay(room, fixture);
			const auto navigationRevision = room.m_ServerNavigation.Get_Revision();
			const auto collisionRevision = room.m_ServerCollisionSystem.Get_Revision();
			uint32_t bar = 0u;
			auto queue = CValtanResetlessNextChecks::Make_NextControl(room, 2u, "VALTAN_FIST_IN_OUT");
			const auto queued = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, queue, bar);
			const auto queuedBar = bar;
			const auto after = CValtanResetlessNextChecks::Capture_Gameplay(room, fixture);
			const auto eventCount = room.m_PendingValtanTestLifecycle.size();
			const auto duplicate = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, queue, bar);
			tests.Require(
				VALTAN_TEST_RESULT::QUEUED == queued && duplicate == queued && bar == queuedBar && !before[0].empty() &&
					!before[1].empty() && !before[2].empty() && before == after &&
					navigationRevision == room.m_ServerNavigation.Get_Revision() &&
					collisionRevision == room.m_ServerCollisionSystem.Get_Revision() &&
					eventCount == room.m_PendingValtanTestLifecycle.size(),
				"Next reservation and exact duplicate preserve live player/boss/objects/props/world/navigation state");

			auto changedDuplicate = queue;
			changedDuplicate.strPatternId = "VALTAN_WHIRLWIND";

			const auto changedDuplicateVerdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, changedDuplicate, bar);
			auto invalidReplacement =
				CValtanResetlessNextChecks::Make_NextControl(room, 3u, "VALTAN_NO_SUCH_PATTERN", 2u);
			const auto rejected = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, invalidReplacement, bar);
			const auto rejectedDuplicate = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, invalidReplacement, bar);
			tests.Require(
				VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST == changedDuplicateVerdict &&
					VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE == rejected && rejected == rejectedDuplicate &&
					room.m_ValtanNextPattern.Get_Reservation() &&
					2u == room.m_ValtanNextPattern.Get_Reservation()->iRequestSequence,
				"Changed duplicate and rejected replacement replay cannot discard the approved Next slot");

			auto replacement = CValtanResetlessNextChecks::Make_NextControl(room, 4u, "VALTAN_WHIRLWIND", 2u);
			const auto replaced = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, replacement, bar);
			auto staleClear = CValtanResetlessNextChecks::Make_NextControl(room, 5u, "VALTAN_FIST_IN_OUT", 2u);
			staleClear.eOperation = VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID;

			const auto staleClearVerdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, staleClear, bar);
			auto clear = CValtanResetlessNextChecks::Make_NextControl(room, 6u, "VALTAN_WHIRLWIND", 4u);
			clear.eOperation = VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID;

			const bool replacedPreserved = room.m_ValtanNextPattern.Get_Reservation() &&
										   4u == room.m_ValtanNextPattern.Get_Reservation()->iRequestSequence;
			const auto cleared = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, clear, bar);
			const auto duplicateClear = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, clear, bar);
			tests.Require(
				VALTAN_TEST_RESULT::QUEUED == replaced && replacedPreserved &&
					VALTAN_TEST_RESULT::REJECTED_NEXT_CHANGED == staleClearVerdict &&
					VALTAN_TEST_RESULT::CLEARED == cleared && duplicateClear == cleared &&
					!room.m_ValtanNextPattern.Get_Reservation(),
				"Next replace/clear compare the exact reservation token and replay one terminal verdict");
			queue = CValtanResetlessNextChecks::Make_NextControl(room, 7u, "VALTAN_FIST_IN_OUT");
			(void)room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, queue, bar);
			room.m_PlayerIdBySessionId.emplace(NEXT_OWNER_SESSION + 10u, NEXT_OWNER_PLAYER);

			auto notOwner = CValtanResetlessNextChecks::Make_NextControl(room, 1u, "VALTAN_WHIRLWIND", 7u);
			const auto ownerVerdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION + 10u, notOwner, bar);
			room.m_PlayerIdBySessionId.erase(NEXT_OWNER_SESSION + 10u);

			auto staleEpoch = CValtanResetlessNextChecks::Make_NextControl(room, 8u, "VALTAN_WHIRLWIND", 7u);
			++staleEpoch.iPredecessorRoomTestEpoch;

			const auto epochVerdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, staleEpoch, bar);
			const auto* patterns = room.m_GameplayCatalog.Find_BossPatterns("ENCOUNTER_VALTAN");
			bool legacyRejected = false;

			if (nullptr != patterns)
			{
				auto legacy = patterns->begin();

				for (; legacy != patterns->end(); ++legacy)
				{
					const auto& pattern = *legacy;

					if (!pattern.bAuthoringMasterManaged)
					{
						break;
					}
				}

				if (patterns->end() != legacy)
				{
					auto legacyQueue = CValtanResetlessNextChecks::Make_NextControl(room, 9u, legacy->strPatternId, 7u);
					legacyRejected = VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE ==
									 room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, legacyQueue, bar);
				}
			}

			auto staleDefinition = CValtanResetlessNextChecks::Make_NextControl(room, 10u, "VALTAN_WHIRLWIND", 7u);
			staleDefinition.ExpectedDefinitionRevision.Bytes.front() ^= 0xffu;

			const auto staleDefinitionVerdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, staleDefinition, bar);
			const auto staleDefinitionRetry = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, staleDefinition, bar);
			tests.Require(
				VALTAN_TEST_RESULT::REJECTED_NOT_OWNER == ownerVerdict &&
					VALTAN_TEST_RESULT::REJECTED_STALE_TEST == epochVerdict &&
					VALTAN_TEST_RESULT::REJECTED_STALE_TEST == staleDefinitionVerdict &&
					staleDefinitionVerdict == staleDefinitionRetry && legacyRejected &&
					room.m_ValtanNextPattern.Get_Reservation() &&
					7u == room.m_ValtanNextPattern.Get_Reservation()->iRequestSequence,
				"Next admission requires current owner/epoch and a split-owned pattern in the pinned catalog");
			(void)room.Flush_ValtanPatternIdTestLifecycle();

			const auto lifecycle = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);

			tests.Require(
				1 == CValtanResetlessNextChecks::Aborted_Count(lifecycle, 2u, "replaced") &&
					1 == CValtanResetlessNextChecks::Aborted_Count(lifecycle, 4u, "cleared"),
				"Replacing and clearing Next emit exactly one aborted edge for the old reservation identity");
			fixture.Session->Request_Close();
		}
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"VALTAN_FIST_IN_OUT");
			CGameRoom& room = *fixture.Room;
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

			if (nullptr != boss)
			{
				boss->iCurrentHp -= 123u;

				const auto hp = boss->iCurrentHp;
				const auto epoch = room.m_WorldDestructionRuntime.Get_EncounterEpoch();
				const auto chainEpoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;
				room.m_Players.at(NEXT_OWNER_PLAYER).CooldownEndTickBySkillId.emplace(34000u, 9000u);
				uint32_t bar = 0u;
				auto queue = CValtanResetlessNextChecks::Make_NextControl(room, 2u, "VALTAN_FIST_IN_OUT");
				const auto queued = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, queue, bar);
				const string wallGroupId = "destroyable.group.valtan.wall159.15719065619666776634";
				WORLD_DESTRUCTION_GROUP_STATE stagedWall{};
				const bool wallTriggered =
					room.Apply_WorldDestructionContacts(*boss, {VALTAN_WALL_COLLISION_STATE}, room.m_iServerTick) &&
					room.m_WorldDestructionRuntime.Find_GroupState(wallGroupId, stagedWall) &&
					WORLD_DESTRUCTION_STATE::BREAKING == stagedWall.eState &&
					stagedWall.iCommitTick > room.m_iServerTick &&
					room.m_ServerCollisionSystem.Is_PlayerBlocking(VALTAN_WALL_COLLISION_STATE);

				for (uint32_t tick = 0u;
					 tick < 180u && room.Is_Ready() && 1u == room.m_ValtanPatternIdTest.iRequestSequence;
					 ++tick)
				{
					room.Tick(1.f / 30.f);
				}

				const auto terminalTick = room.m_iServerTick;
				const float terminalX = boss->fPositionX;
				const float terminalZ = boss->fPositionZ;
				const SERVER_PLAYER terminalPlayer = room.m_Players.at(NEXT_OWNER_PLAYER);
				WORLD_DESTRUCTION_GROUP_STATE terminalWall{};
				const bool pendingAfterTerminal =
					room.Is_Ready() && boss->strPatternId.empty() && 1u == boss->iPatternSequence &&
					2u == room.m_ValtanPatternIdTest.iRequestSequence &&
					CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::PENDING == room.m_ValtanPatternIdTest.ePhase &&
					SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == boss->PatternTerminalReceipt.eResult &&
					room.m_WorldDestructionRuntime.Find_GroupState(wallGroupId, terminalWall) &&
					WORLD_DESTRUCTION_STATE::BREAKING == terminalWall.eState &&
					terminalWall.iStateVersion == stagedWall.iStateVersion &&
					terminalWall.iCommitTick == stagedWall.iCommitTick &&
					terminalWall.strPendingMutationId == stagedWall.strPendingMutationId &&
					room.m_ServerCollisionSystem.Is_PlayerBlocking(VALTAN_WALL_COLLISION_STATE);

				room.Tick(1.f / 30.f);

				const SERVER_PLAYER afterStart = room.m_Players.at(NEXT_OWNER_PLAYER);
				WORLD_DESTRUCTION_GROUP_STATE successorWall{};
				const bool successorPreservedDueWork =
					room.m_WorldDestructionRuntime.Find_GroupState(wallGroupId, successorWall) &&
					WORLD_DESTRUCTION_STATE::BREAKING == successorWall.eState &&
					successorWall.iStateVersion == stagedWall.iStateVersion &&
					successorWall.iStateStartTick == stagedWall.iStateStartTick &&
					successorWall.iCommitTick == stagedWall.iCommitTick &&
					successorWall.strPendingMutationId == stagedWall.strPendingMutationId &&
					room.m_ServerCollisionSystem.Is_PlayerBlocking(VALTAN_WALL_COLLISION_STATE);

				tests.Require(
					VALTAN_TEST_RESULT::QUEUED == queued && wallTriggered && pendingAfterTerminal &&
						2u == boss->iPatternSequence && "VALTAN_FIST_IN_OUT" == boss->strPatternId &&
						boss->iActionStartTick > terminalTick && boss->fPositionX == terminalX &&
						boss->fPositionZ == terminalZ && boss->iCurrentHp == hp &&
						epoch == room.m_WorldDestructionRuntime.Get_EncounterEpoch() &&
						chainEpoch == room.m_ValtanPatternIdTest.iRoomTestEpoch && successorPreservedDueWork &&
						terminalPlayer.fPositionX == afterStart.fPositionX &&
						terminalPlayer.fPositionZ == afterStart.fPositionZ &&
						terminalPlayer.iCurrentHp == afterStart.iCurrentHp &&
						afterStart.CooldownEndTickBySkillId.at(34000u) == 9000u,
					"A-to-A starts a new occurrence on the tick after real completion without resetting HP, position, cooldown or pending world mutation");

				for (uint32_t tick = 0u; tick < 32u && room.Is_Ready() && room.m_iServerTick < stagedWall.iCommitTick;
					 ++tick)
				{
					room.Tick(1.f / 30.f);
				}

				WORLD_DESTRUCTION_GROUP_STATE committedWall{};
				// 다음 패턴 B가 시작된 뒤에도 A가 예약한 벽 변경의 만료 틱을 추적한다.
				// 267ms 지연을 B의 새 시계에서 다시 세면 벽이 늦게 변한다.
				tests.Require(
					room.Is_Ready() && room.m_iServerTick == stagedWall.iCommitTick &&
						epoch == room.m_WorldDestructionRuntime.Get_EncounterEpoch() &&
						room.m_WorldDestructionRuntime.Find_GroupState(wallGroupId, committedWall) &&
						WORLD_DESTRUCTION_STATE::DESPAWNED == committedWall.eState &&
						committedWall.iStateVersion == stagedWall.iStateVersion + 1u &&
						!room.m_ServerCollisionSystem.Is_PlayerBlocking(VALTAN_WALL_COLLISION_STATE),
					"Commit A's pending wall mutation on its original 267ms due tick while B owns the live pattern clock");

				const bool held = CValtanResetlessNextChecks::Run_ResetlessNextUntilHold(room);
				const auto sequenceBeforeLateQueue = boss->iPatternSequence;
				const float holdX = boss->fPositionX;
				auto lateQueue = CValtanResetlessNextChecks::Make_NextControl(room, 3u, "VALTAN_FIST_IN_OUT");
				const auto lateVerdict = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, lateQueue, bar);
				room.Tick(1.f / 30.f);
				room.Tick(1.f / 30.f);
				tests.Require(
					held && VALTAN_TEST_RESULT::QUEUED == lateVerdict &&
						sequenceBeforeLateQueue + 1u == boss->iPatternSequence && holdX == boss->fPositionX &&
						3u == room.m_ValtanPatternIdTest.iRequestSequence,
					"A completed isolated anchor accepts a late Next without a new reset or room epoch");

				const auto edges = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);

				const auto completedA =
					CValtanResetlessNextChecks::Find_Edge(edges, 1u, VALTAN_TEST_LIFECYCLE_STATE::COMPLETED);
				const auto pendingB =
					CValtanResetlessNextChecks::Find_Edge(edges, 2u, VALTAN_TEST_LIFECYCLE_STATE::PENDING);
				const auto activeB =
					CValtanResetlessNextChecks::Find_Edge(edges, 2u, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE);

				tests.Require(
					completedA != edges.end() && pendingB != edges.end() && activeB != edges.end() &&
						completedA < pendingB && pendingB < activeB && 2u == activeB->iPatternSequence,
					"Current completion precedes Next pending and active lifecycle identities");
			}

			fixture.Session->Request_Close();
		}
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"VALTAN_FIST_IN_OUT");
			CGameRoom& room = *fixture.Room;
			const bool held = CValtanResetlessNextChecks::Run_ResetlessNextUntilHold(room);
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			SERVER_PLAYER& player = room.m_Players.at(NEXT_OWNER_PLAYER);
			player.iCurrentHp = 0u;
			player.eAction = PLAYER_ACTION_STATE::DEAD;
			player.isCombatReady = false;
			uint32_t bar = 0u;
			auto queue = CValtanResetlessNextChecks::Make_NextControl(room, 2u, "VALTAN_FIST_IN_OUT");
			const auto queued = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, queue, bar);

			for (uint32_t tick = 0u; tick < 500u && room.Is_Ready(); ++tick)
			{
				room.Tick(1.f / 30.f);
			}

			const auto waitingEdges = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);

			const auto waitingCount =
				CValtanResetlessNextChecks::Count_WaitingEdges(waitingEdges.begin(), waitingEdges.end());
			const bool waiting = held && VALTAN_TEST_RESULT::QUEUED == queued && room.Is_Ready() && nullptr != boss &&
								 1u == boss->iPatternSequence && boss->strPatternId.empty() &&
								 room.m_ValtanNextPattern.Get_Reservation() && 0u == player.iCurrentHp &&
								 1 == waitingCount;
			C2S_REVIVE_PLAYER revive{};
			revive.iClientSequence = 1u;
			room.Handle_RevivePlayer(NEXT_OWNER_SESSION, revive);
			room.Tick(1.f / 30.f);

			const bool promoted =
				CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::PENDING == room.m_ValtanPatternIdTest.ePhase &&
				2u == room.m_ValtanPatternIdTest.iRequestSequence;

			player.iCurrentHp = 0u;
			player.eAction = PLAYER_ACTION_STATE::DEAD;
			player.isCombatReady = false;
			room.Tick(1.f / 30.f);

			const bool retainedPending =
				nullptr != boss && 1u == boss->iPatternSequence && boss->strPatternId.empty() &&
				1u == boss->PendingPatternIds.size() &&
				CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::PENDING == room.m_ValtanPatternIdTest.ePhase;

			revive.iClientSequence = 2u;
			room.Handle_RevivePlayer(NEXT_OWNER_SESSION, revive);
			room.Tick(1.f / 30.f);
			tests.Require(
				waiting && promoted && retainedPending && room.Is_Ready() && nullptr != boss &&
					2u == boss->iPatternSequence && "VALTAN_FIST_IN_OUT" == boss->strPatternId &&
					boss->PendingPatternIds.empty(),
				"Next waits beyond fifteen seconds without auto-revive and retains promoted B when its target disappears before BeginPattern");
			fixture.Session->Request_Close();
		}
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"VALTAN_FOUR_PILLARS_105");
			CGameRoom& room = *fixture.Room;
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

			for (uint32_t tick = 0u;
				 tick < 900u && room.Is_Ready() && nullptr != boss && "RECOVERY" != boss->strPatternStageId;
				 ++tick)
			{
				room.Tick(1.f / 30.f);
			}

			const auto firstSequence = nullptr == boss ? 0u : boss->iPatternSequence;
			const auto propEpoch = room.m_EncounterPropRuntime.Get_EncounterEpoch();
			const auto firstSlots = room.m_EncounterPropRuntime.Get_SlotStates();

			const bool raised =
				nullptr != boss && "RECOVERY" == boss->strPatternStageId && 4u == firstSlots.size() &&
				CValtanResetlessNextChecks::Check_FirstSlots(firstSequence, firstSlots.begin(), firstSlots.end());

			const auto framesBeforeDuplicate = fixture.Session->m_OutboundFrames.size();
			const bool duplicateAccepted = raised && room.Apply_EncounterPropStageEntry(*boss, room.m_iServerTick);
			tests.Require(
				duplicateAccepted && room.Is_Ready() &&
					CValtanResetlessNextChecks::Props_Unchanged(room, firstSlots, propEpoch) &&
					framesBeforeDuplicate == fixture.Session->m_OutboundFrames.size(),
				"A duplicate pillar stage entry remains NO_CHANGE without a second prop sync");

			const bool held = CValtanResetlessNextChecks::Run_ResetlessNextUntilHold(room);
			const CEncounterPropRuntime previousPropOccurrence = room.m_EncounterPropRuntime;
			uint32_t bar = 0u;

			/* FOUR_PILLARS_105 is a legacy isolated test, not a split-owned Next
		   target. Start it through the supported Play operation, then inject the
		   prior valid prop runtime after that reset as the deliberate failure
		   input. The queued Next below still uses an admitted split-owned ID. */
			C2S_VALTAN_TEST_REQUEST repeatPillars{};
			repeatPillars.iRequestSequence = 2u;
			repeatPillars.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
			repeatPillars.strBossPlacementId = "boss.valtan.center";
			repeatPillars.strPatternId = "VALTAN_FOUR_PILLARS_105";
			repeatPillars.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();

			const auto queuedB = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, repeatPillars, bar);
			room.m_EncounterPropRuntime = previousPropOccurrence;
			room.Tick(1.f / 30.f);

			const bool startedB = nullptr != boss && firstSequence + 1u == boss->iPatternSequence &&
								  "VALTAN_FOUR_PILLARS_105" == boss->strPatternId &&
								  2u == room.m_ValtanPatternIdTest.iRequestSequence;
			const auto follow = CValtanResetlessNextChecks::Make_NextControl(room, 3u, "VALTAN_FIST_IN_OUT");
			const auto queuedC = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, follow, bar);

			/* The current test owns a new occurrence but the injected prop state
		   still belongs to the previous one. Its real RECOVERY entry must fail
		   rather than silently promoting Next C. No stage or admission is forged. */
			for (uint32_t tick = 0u;
				 tick < 900u && room.Is_Ready() && nullptr != boss && boss->iPatternSequence <= firstSequence + 1u;
				 ++tick)
			{
				room.Tick(1.f / 30.f);
			}

			const auto stoppedTick = room.m_iServerTick;
			room.Tick(1.f / 30.f);

			const auto edges = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);

			const bool noFalseCompletionOrStart = CValtanResetlessNextChecks::Has_Edges2(edges.begin(), edges.end());
			tests.Require(
				raised && held && startedB && VALTAN_TEST_RESULT::QUEUED == queuedB &&
					VALTAN_TEST_RESULT::QUEUED == queuedC && !room.Is_Ready() && stoppedTick == room.m_iServerTick &&
					nullptr != boss && firstSequence + 1u == boss->iPatternSequence &&
					"RECOVERY" == boss->strPatternStageId &&
					boss->PatternTerminalReceipt.iPatternSequence == boss->iPatternSequence &&
					SERVER_BOSS_PATTERN_TERMINAL_RESULT::ABORTED == boss->PatternTerminalReceipt.eResult &&
					room.m_strStatus.find("Encounter prop slot is not in the expected state:") != string::npos &&
					CValtanResetlessNextChecks::Props_Unchanged(room, firstSlots, propEpoch) &&
					noFalseCompletionOrStart,
				"An injected prior pillar occurrence fails the real stage entry and blocks completion and Next promotion");
			fixture.Session->Request_Close();
		}

		for (uint32_t failure = 0u; failure < 5u; ++failure)
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"VALTAN_FIST_IN_OUT");
			CGameRoom& room = *fixture.Room;
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			uint32_t bar = 0u;
			auto queue = CValtanResetlessNextChecks::Make_NextControl(room, 2u, "VALTAN_FIST_IN_OUT");
			const auto queued = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, queue, bar);

			if (nullptr != boss)
			{
				if (0u == failure)
				{
					auto& player = room.m_Players.at(NEXT_OWNER_PLAYER);
					player.iCurrentHp = 0u;
					player.eAction = PLAYER_ACTION_STATE::DEAD;
					player.isCombatReady = false;
				}
				else if (1u == failure)
				{
					// Deliberate corrupted/discarded identity is a negative fixture;
					// successful fixtures above only use the actual Brain terminal path.
					boss->strPatternId.clear();
					boss->PatternTerminalReceipt = {};
					(void)room.Refresh_ValtanPatternIdTestState();
				}
				else if (2u == failure)
				{
					boss->iCurrentHp = 0u;
					boss->eAction = SERVER_ENTITY_ACTION::DEAD;
				}
				else if (3u == failure)
				{
					SERVER_PLAYER observer = room.m_Players.at(NEXT_OWNER_PLAYER);
					observer.iSessionId += 1u;
					observer.iPlayerId += 1u;
					observer.iNetEntityId += 1u;
					room.m_Players.emplace(observer.iPlayerId, observer);
					room.m_PlayerIdBySessionId.emplace(observer.iSessionId, observer.iPlayerId);
					room.m_PlayerIdByEntityId.emplace(observer.iNetEntityId, observer.iPlayerId);
					room.Leave(NEXT_OWNER_SESSION, PLAYER_DESPAWN_REASON::LEVEL_CHANGED);
				}
				else
				{
					string status;
					tests.Require(
						room.Reset_ValtanTestState(*boss, room.m_iServerTick, status),
						"An explicitly requested authoritative reset can cancel a reserved Next");
				}

				room.Tick(1.f / 30.f);

				const auto edges = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);

				const bool noNextStart = CValtanResetlessNextChecks::Has_Edges3(edges.begin(), edges.end());

				const bool noFalseCompletion = CValtanResetlessNextChecks::Has_Edges4(edges.begin(), edges.end());
				tests.Require(
					VALTAN_TEST_RESULT::QUEUED == queued && !room.m_ValtanNextPattern.Get_Reservation() &&
						noNextStart && noFalseCompletion &&
						(3u != failure || !room.m_ValtanNextPattern.Find_Receipt(NEXT_OWNER_SESSION)),
					"Abort, missing completion receipt, boss death, owner leave and reset cannot promote a reserved Next");
			}

			fixture.Session->Request_Close();
		}

		for (const bool failWorldCommit : {false, true})
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"VALTAN_FIST_IN_OUT");
			CGameRoom& room = *fixture.Room;
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			uint32_t bar = 0u;
			auto queue = CValtanResetlessNextChecks::Make_NextControl(room, 2u, "VALTAN_FIST_IN_OUT");
			const auto queued = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, queue, bar);

			if (nullptr != boss)
			{
				for (uint32_t tick = 0u;
					 tick < 180u && room.Is_Ready() &&
					 (static_cast<uint64_t>(room.m_iServerTick + 2u - boss->iPatternStageFirstEvaluationTick) * 1000u <
					  static_cast<uint64_t>(boss->iPatternStageDurationMs) * 30u);
					 ++tick)
				{
					room.Tick(1.f / 30.f);
				}

				const auto tickBeforeTerminal = room.m_iServerTick;

				const auto snapshotBeforeTerminal = CValtanResetlessNextChecks::Last_Snapshot(fixture);
				bool injected = false;

				if (failWorldCommit)
				{
					WORLD_DESTRUCTION_DESCRIPTOR_GRAPH graph{};
					graph.Groups.push_back(
						{"next.failure.group", {"next.failure.member"}, WORLD_DESTRUCTION_STATE::INTACT});
					WORLD_DESTRUCTION_MUTATION_DESCRIPTOR mutation{};
					mutation.strMutationId = "next.failure.mutation";
					mutation.strGroupId = "next.failure.group";
					mutation.eFinalState = WORLD_DESTRUCTION_STATE::DESPAWNED;
					mutation.iBreakingDurationTicks = 1u;
					mutation.strNavigationStateId = "next.failure.missing-nav-condition";
					graph.Mutations.push_back(mutation);
					WORLD_DESTRUCTION_BINDING_DESCRIPTOR binding{};
					binding.strBindingId = "next.failure.binding";
					binding.strMutationId = mutation.strMutationId;
					binding.eTriggerKind = WORLD_DESTRUCTION_TRIGGER_KIND::COLLIDER_CONTACT;
					binding.strImpactReceiverId = "next.failure.contact";
					graph.Bindings.push_back(binding);
					CWorldDestructionRuntime failingRuntime;
					WORLD_DESTRUCTION_TRANSACTION transaction{};
					string status;
					injected = failingRuntime.Initialize(graph, status, tickBeforeTerminal) &&
							   WORLD_DESTRUCTION_PREPARE_RESULT::READY == failingRuntime.Prepare_ContactTrigger(
																			  binding.strImpactReceiverId,
																			  boss->iNetEntityId,
																			  1u,
																			  tickBeforeTerminal,
																			  transaction,
																			  status) &&
							   failingRuntime.Commit(transaction, status);

					if (injected)
					{
						room.m_WorldDestructionRuntime = std::move(failingRuntime);
					}
				}
				else
				{
					// No pillar occurrence exists: the scheduled break must reject,
					// and that failure must not be swallowed after A's final Brain hit.
					injected = 0u == room.m_EncounterPropRuntime.Get_OccurrenceSequence();
					room.m_iPillarTestBreakTick = tickBeforeTerminal + 1u;
				}

				room.Tick(1.f / 30.f);

				const auto edges = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);

				tests.Require(
					VALTAN_TEST_RESULT::QUEUED == queued && injected && !room.Is_Ready() &&
						SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == boss->PatternTerminalReceipt.eResult &&
						tickBeforeTerminal == room.m_iServerTick && room.m_ValtanNextPattern.Get_Reservation() &&
						1u == room.m_ValtanPatternIdTest.iRequestSequence &&
						snapshotBeforeTerminal == CValtanResetlessNextChecks::Last_Snapshot(fixture) &&
						CValtanResetlessNextChecks::Has_Edges5(edges.begin(), edges.end()),
					"Final prop/world commit failure suppresses completion, Next promotion and the partial success snapshot");
			}

			fixture.Session->Request_Close();
		}

		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"VALTAN_FIST_IN_OUT");
			CGameRoom& room = *fixture.Room;
			const GameplayDataRevision pinned = room.m_GameplayCatalog.Get_ActiveRevision();
			GameplayDataRevision nextRevision = pinned;
			nextRevision.Bytes[0] ^= 0x80u;
			vector<wchar_t> pathBuffer(32768u);
			std::filesystem::path dataRoot;
			const DWORD configured = GetEnvironmentVariableW(
				L"LOSTARK_SERVER_DATA_ROOT",
				pathBuffer.data(),
				static_cast<DWORD>(pathBuffer.size()));

			if (configured > 0u && configured < pathBuffer.size())
			{
				dataRoot = pathBuffer.data();
			}
			else if (GetModuleFileNameW(nullptr, pathBuffer.data(), static_cast<DWORD>(pathBuffer.size())) > 0u)
			{
				dataRoot = std::filesystem::path(pathBuffer.data()).parent_path().parent_path() / L"DataFiles";
			}

			error_code pathError;
			const auto bootstrapPath =
				std::filesystem::canonical(dataRoot / L"Gameplay" / L"Gameplay.bootstrap", pathError);
			auto generation = std::make_shared<CGameplayCatalog>();
			string status;
			uint32_t bar = 0u;
			auto queue = CValtanResetlessNextChecks::Make_NextControl(room, 2u, "VALTAN_FIST_IN_OUT");
			const auto queued = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, queue, bar);
			const bool activated = !pathError && generation->Load_FromBootstrap(bootstrapPath, pinned, nextRevision) &&
								   room.Stage_GameplayGeneration(5001u, pinned, generation, status) &&
								   room.Commit_GameplayGeneration(5001u);
			vector<GameplayDataRevision> pins;
			const bool collected = room.Build_RequiredPinnedGameplayRevisions(pins);
			room.m_GameplayCatalog.Collect_Garbage(pins);

			const bool keptPin = collected && pins.end() != std::find(pins.begin(), pins.end(), pinned) &&
								 nullptr != room.m_GameplayCatalog.Resolve(pinned);

			for (uint32_t tick = 0u;
				 tick < 180u && room.Is_Ready() && 1u == room.m_ValtanPatternIdTest.iRequestSequence;
				 ++tick)
			{
				room.Tick(1.f / 30.f);
			}

			room.Tick(1.f / 30.f);
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			tests.Require(
				VALTAN_TEST_RESULT::QUEUED == queued && activated && keptPin && room.Is_Ready() && nullptr != boss &&
					2u == boss->iPatternSequence && pinned == boss->PinnedDefinitionRevision &&
					pinned == room.m_ValtanPatternIdTest.PinnedDefinitionRevision &&
					nextRevision == room.m_GameplayCatalog.Get_ActiveRevision(),
				"A-to-B retains the immutable R1 pin across R2 activation and generation collection");
			fixture.Session->Request_Close();
		}
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"VALTAN_FIST_IN_OUT");
			CGameRoom& room = *fixture.Room;
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

			if (nullptr != boss)
			{
				boss->iPatternSequence = (numeric_limits<uint32_t>::max)();
				room.m_ValtanPatternIdTest.iExpectedPatternSequence = boss->iPatternSequence;

				auto queue = CValtanResetlessNextChecks::Make_NextControl(room, 2u, "VALTAN_FIST_IN_OUT");
				uint32_t bar = 0u;
				tests.Require(
					VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE ==
							room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, queue, bar) &&
						!room.m_ValtanNextPattern.Get_Reservation() &&
						(numeric_limits<uint32_t>::max)() == boss->iPatternSequence,
					"Next rejects occurrence sequence exhaustion rather than wrapping to a reused identity");
			}

			fixture.Session->Request_Close();
		}
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"VALTAN_TRASH");
			CGameRoom& room = *fixture.Room;
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			uint32_t bar = 0u;
			const auto queue = CValtanResetlessNextChecks::Make_NextControl(room, 2u, "VALTAN_FIST_IN_OUT");
			const auto queued = room.Evaluate_ValtanTest(NEXT_OWNER_SESSION, queue, bar);
			bool captured = false, executed = false, counterSucceeded = false;
			uint32_t counterTick = 0u, impactTick = 0u, completedTick = 0u;

			if (nullptr != boss)
			{
				const auto bossHp = boss->iCurrentHp;
				const auto roomEpoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;
				const auto worldEpoch = room.m_WorldDestructionRuntime.Get_EncounterEpoch();

				for (uint32_t step = 0u;
					 step < 1000u && room.Is_Ready() &&
					 CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == room.m_ValtanPatternIdTest.ePhase;
					 ++step)
				{
					SERVER_PLAYER& player = room.m_Players.at(NEXT_OWNER_PLAYER);

					if ("STEP_08" == boss->strPatternStageId && PLAYER_ACTION_STATE::GRABBED != player.eAction)
					{
						// Position the real participant in the real 13_04 frontal hit volume.
						// Capture, damage, detach and completion are never injected by the fixture.
						const float radians = boss->fYawDegrees * 3.14159265358979323846f / 180.f;
						player.fPositionX = boss->fPositionX + std::sin(radians) * 2.f;
						player.fPositionY = boss->fPositionY;
						player.fPositionZ = boss->fPositionZ + std::cos(radians) * 2.f;
					}

					const auto hpBeforeTick = player.iCurrentHp;
					room.Tick(1.f / 30.f);

					counterSucceeded = counterSucceeded || CValtanResetlessNextChecks::Has_TickDamageEvents(
															   room.m_TickDamageEvents.begin(),
															   room.m_TickDamageEvents.end());
					captured = captured || (PLAYER_ACTION_STATE::GRABBED == player.eAction &&
											player.iAttachmentOwnerNetEntityId == boss->iNetEntityId &&
											player.iAttachmentPatternSequence == boss->iPatternSequence);

					if ("CATCH_COUNTER" == boss->strPatternStageId && 0u == counterTick)
					{
						counterTick = room.m_iServerTick;
					}

					if ("EXECUTE_TAIL" == boss->strPatternStageId && 0u == impactTick)
					{
						impactTick = room.m_iServerTick;
						executed = hpBeforeTick > 0u && 0u == player.iCurrentHp &&
								   PLAYER_ACTION_STATE::DEAD == player.eAction && !player.isCombatReady &&
								   PLAYER_ATTACHMENT_SLOT::NONE == player.eAttachmentSlot &&
								   INVALID_NET_ENTITY_ID == player.iAttachmentOwnerNetEntityId &&
								   0u == player.iAttachmentPatternSequence && room.m_TickDamageEvents.size() == 1u &&
								   room.m_TickDamageEvents.front().iAmount == hpBeforeTick &&
								   boss->iGrabExecutionCommittedPatternSequence == boss->iPatternSequence;
					}

					if (CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == room.m_ValtanPatternIdTest.ePhase)
					{
						completedTick = room.m_iServerTick;
					}
				}

				SERVER_PLAYER& player = room.m_Players.at(NEXT_OWNER_PLAYER);

				// A full-party capture is a failed attempt, never the counter-success
				// receipt that promotes a queued Next pattern.
				const auto lifecycle = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);

				const bool incorrectlyCompleted =
					CValtanResetlessNextChecks::Has_Lifecycle(lifecycle.begin(), lifecycle.end());

				// Abort retires both CAS owners, preserving their original identity only
				// in the correlated lifecycle edges before the active state is cleared.

				tests.Require(
					VALTAN_TEST_RESULT::QUEUED == queued && room.Is_Ready() && captured && executed &&
						0u != counterTick && impactTick - counterTick == 45u && completedTick == 0u &&
						!incorrectlyCompleted && !counterSucceeded &&
						SERVER_BOSS_PATTERN_TERMINAL_RESULT::ABORTED == boss->PatternTerminalReceipt.eResult &&
						CValtanResetlessNextChecks::Has_AbortedOccurrence(
							lifecycle,
							roomEpoch,
							queue,
							1u,
							boss->iPatternSequence,
							"VALTAN_TRASH") &&
						CValtanResetlessNextChecks::Has_AbortedOccurrence(
							lifecycle,
							roomEpoch,
							queue,
							2u,
							boss->iPatternSequence + 1u,
							"VALTAN_FIST_IN_OUT") &&
						CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::INACTIVE == room.m_ValtanPatternIdTest.ePhase &&
						0u == room.m_ValtanPatternIdTest.iRoomTestEpoch &&
						!room.m_ValtanNextPattern.Get_Reservation() && "VALTAN_FIST_IN_OUT" != boss->strPatternId &&
						0u == player.iCurrentHp && bossHp == boss->iCurrentHp &&
						worldEpoch == room.m_WorldDestructionRuntime.Get_EncounterEpoch(),
					"A full-party Trash capture never reports counter success or promotes a queued Next pattern");
			}

			fixture.Session->Request_Close();
		}
		{
			/* Effect Tool names the already-spawned private-room boss and pattern by
		stable ID. The request resets only that boss, then CValtanBrain starts the
		exact product pattern on the following fixed tick. */
			/* 큰 테스트 room 상태를 호출 stack에 쌓지 않도록 unique_ptr로 heap에 둔다. */
			auto roomStorage = make_unique<CGameRoom>(WORLD_ID::CHARACTER_SELECT_ARENA);
			CGameRoom& room = *roomStorage;
			constexpr SESSION_ID TOOL_SESSION = 4343u;
			constexpr PLAYER_ID TOOL_PLAYER = 79u;
			constexpr NET_ENTITY_ID TOOL_PLAYER_ENTITY = 902u;
			constexpr NET_ENTITY_ID TOOL_BOSS_ENTITY = 904u;
			const string bossPlacementId = "boss.valtan.character-select.lazy";
			const WORLD_BOOTSTRAP_PLACEMENT* placement = room.Find_Placement(bossPlacementId);
			SERVER_WORLD_ENTITY stagedBoss{};
			const bool builtBoss = room.Is_Ready() && nullptr != placement && !placement->isEnabled &&
								   room.Build_WorldEntity(*placement, TOOL_BOSS_ENTITY, stagedBoss);

			if (builtBoss)
			{
				room.m_WorldEntities.push_back(std::move(stagedBoss));
			}

			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss(bossPlacementId);

			SERVER_PLAYER player{};
			player.iSessionId = TOOL_SESSION;
			player.iPlayerId = TOOL_PLAYER;
			player.iNetEntityId = TOOL_PLAYER_ENTITY;
			player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
			player.iCurrentHp = 1000u;
			player.iMaximumHp = 1000u;
			player.isCombatReady = true;

			if (nullptr != boss)
			{
				player.fPositionX = boss->fPositionX + 2.f;
				player.fPositionY = boss->fPositionY;
				player.fPositionZ = boss->fPositionZ;
				boss->iPatternSequence = 9u;
				boss->BossCombat.iStateRevision = 15u;
				boss->iCurrentHp = 1u;
				boss->eAction = SERVER_ENTITY_ACTION::PATTERN_ACTIVE;
				boss->strPatternId = "previous.pattern";
			}

			room.m_Players.emplace(TOOL_PLAYER, player);
			room.m_PlayerIdBySessionId.emplace(TOOL_SESSION, TOOL_PLAYER);
			room.m_PlayerIdByEntityId.emplace(TOOL_PLAYER_ENTITY, TOOL_PLAYER);
			/* The legacy Level panel and Effect Tool own independent sequence
		counters. A high legacy sequence must not make the Tool's first request
		look stale. */
			room.m_ValtanTestSequenceBySessionId.emplace(TOOL_SESSION, 100u);

			C2S_VALTAN_TEST_REQUEST blocked{};
			blocked.iRequestSequence = 1u;
			blocked.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
			blocked.strBossPlacementId = bossPlacementId;
			blocked.strPatternId = "VALTAN_ARENA_BREAK_109";
			blocked.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			uint32_t reportedBar = 0u;
			const VALTAN_TEST_RESULT blockedResult = room.Evaluate_ValtanTest(TOOL_SESSION, blocked, reportedBar);
			const bool blockedWithoutMutation =
				nullptr != boss && VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE == blockedResult &&
				1u == boss->iCurrentHp && 9u == boss->iPatternSequence && "previous.pattern" == boss->strPatternId &&
				boss->PendingPatternIds.empty();

			C2S_VALTAN_TEST_REQUEST dash = blocked;
			dash.iRequestSequence = 2u;
			dash.strPatternId = "VALTAN_DASH_CHARGE";

			const VALTAN_TEST_RESULT queued = room.Evaluate_ValtanTest(TOOL_SESSION, dash, reportedBar);
			boss = room.Find_TestBoss(bossPlacementId);

			const bool resetAndQueued = nullptr != boss && VALTAN_TEST_RESULT::QUEUED == queued &&
										TOOL_BOSS_ENTITY == boss->iNetEntityId && 9u == boss->iPatternSequence &&
										boss->BossCombat.iStateRevision > 15u && boss->iCurrentHp == boss->iMaximumHp &&
										SERVER_ENTITY_ACTION::IDLE == boss->eAction && boss->strPatternId.empty() &&
										1u == boss->PendingPatternIds.size() &&
										"VALTAN_DASH_CHARGE" == boss->PendingPatternIds.front();
			const VALTAN_TEST_RESULT duplicate = room.Evaluate_ValtanTest(TOOL_SESSION, dash, reportedBar);
			const bool receiptReplayDidNotQueueAgain =
				nullptr != boss && VALTAN_TEST_RESULT::QUEUED == duplicate && 1u == boss->PendingPatternIds.size();

			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss(bossPlacementId);
			tests.Require(
				builtBoss && blockedWithoutMutation && resetAndQueued && receiptReplayDidNotQueueAgain &&
					nullptr != boss && boss->PendingPatternIds.empty() && "VALTAN_DASH_CHARGE" == boss->strPatternId &&
					10u == boss->iPatternSequence && SERVER_ENTITY_ACTION::PATTERN_WINDUP == boss->eAction,
				"Play the stable-ID Dash Charge through the Character Select Server boss while blocking arena-only patterns");
		}

		{
			/* A shared Valtan room can receive commands from two sessions in one
		   command-drain tick. The first stable-ID request owns its pending/active
		   occurrence; the second verdict is consumed but cannot reset it away. */
			/* 큰 테스트 room 상태를 호출 stack에 쌓지 않도록 unique_ptr로 heap에 둔다. */
			auto roomStorage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
			CGameRoom& room = *roomStorage;
			constexpr SESSION_ID FIRST_SESSION = 4344u;
			constexpr SESSION_ID SECOND_SESSION = 4345u;
			constexpr PLAYER_ID FIRST_PLAYER = 81u;
			constexpr PLAYER_ID SECOND_PLAYER = 82u;
			const bool activated = room.Is_Ready() && room.Activate_Encounter("boss.valtan.center");
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

			SERVER_PLAYER first{};
			first.iSessionId = FIRST_SESSION;
			first.iPlayerId = FIRST_PLAYER;
			first.iNetEntityId = 905u;
			first.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
			first.iCurrentHp = 5500u;
			first.iMaximumHp = 5500u;
			first.isCombatReady = true;

			if (nullptr != boss)
			{
				first.fPositionX = boss->fPositionX + 2.f;
				first.fPositionY = boss->fPositionY;
				first.fPositionZ = boss->fPositionZ;
			}

			SERVER_PLAYER second = first;
			second.iSessionId = SECOND_SESSION;
			second.iPlayerId = SECOND_PLAYER;
			second.iNetEntityId = 906u;

			if (nullptr != boss)
			{
				second.fPositionX = boss->fPositionX + 3.f;
			}

			room.m_Players.emplace(FIRST_PLAYER, first);
			room.m_Players.emplace(SECOND_PLAYER, second);
			room.m_PlayerIdBySessionId.emplace(FIRST_SESSION, FIRST_PLAYER);
			room.m_PlayerIdBySessionId.emplace(SECOND_SESSION, SECOND_PLAYER);
			room.m_PlayerIdByEntityId.emplace(first.iNetEntityId, FIRST_PLAYER);
			room.m_PlayerIdByEntityId.emplace(second.iNetEntityId, SECOND_PLAYER);

			auto lifecycleSession = std::make_shared<CClientSession>(
				FIRST_SESSION,
				INVALID_SOCKET,
				CClientSession::FRAME_HANDLER{},
				CClientSession::CLOSED_HANDLER{});

			lifecycleSession->m_isSendRunning.store(true);
			room.m_Sessions.emplace(FIRST_SESSION, lifecycleSession);

			C2S_VALTAN_TEST_REQUEST firstRequest{};
			firstRequest.iRequestSequence = 1u;
			firstRequest.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
			firstRequest.strBossPlacementId = "boss.valtan.center";
			firstRequest.strPatternId = "VALTAN_DASH_CHARGE";
			firstRequest.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			C2S_VALTAN_TEST_REQUEST secondRequest = firstRequest;
			secondRequest.strPatternId = "VALTAN_WHIRLWIND";
			uint32_t reportedBar = 0u;
			const VALTAN_TEST_RESULT firstResult = room.Evaluate_ValtanTest(FIRST_SESSION, firstRequest, reportedBar);
			const VALTAN_TEST_RESULT secondResult =
				room.Evaluate_ValtanTest(SECOND_SESSION, secondRequest, reportedBar);

			boss = room.Find_TestBoss();

			const bool firstStillOwnsPending =
				nullptr != boss && VALTAN_TEST_RESULT::QUEUED == firstResult &&
				VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE == secondResult &&
				1u == boss->PendingPatternIds.size() && "VALTAN_DASH_CHARGE" == boss->PendingPatternIds.front() &&
				CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::PENDING == room.m_ValtanPatternIdTest.ePhase &&
				FIRST_SESSION == room.m_ValtanPatternIdTest.iOwnerSessionId &&
				1u == room.m_ValtanPatternIdTestSequenceBySessionId.at(SECOND_SESSION).Request.iRequestSequence;

			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();
			tests.Require(
				activated && firstStillOwnsPending && nullptr != boss && boss->PendingPatternIds.empty() &&
					"VALTAN_DASH_CHARGE" == boss->strPatternId &&
					SERVER_ENTITY_ACTION::PATTERN_WINDUP == boss->eAction &&
					CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == room.m_ValtanPatternIdTest.ePhase &&
					FIRST_SESSION == room.m_ValtanPatternIdTest.iOwnerSessionId,
				"Keep the first shared-room stable-ID pattern when two sessions request different patterns before the fixed tick");

			const uint32_t firstActiveEpoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;
			const uint32_t firstActivePatternSequence = room.m_ValtanPatternIdTest.iExpectedPatternSequence;
			C2S_VALTAN_TEST_REQUEST otherOwnerRestart = firstRequest;
			otherOwnerRestart.iRequestSequence = 2u;
			otherOwnerRestart.eOperation = VALTAN_TEST_OPERATION::RESTART_PATTERN_ID;
			otherOwnerRestart.iPredecessorRoomTestEpoch = firstActiveEpoch;
			otherOwnerRestart.iPredecessorPatternSequence = firstActivePatternSequence;
			otherOwnerRestart.ExpectedDefinitionRevision = room.m_ValtanPatternIdTest.PinnedDefinitionRevision;
			otherOwnerRestart.ReplacementDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();

			const VALTAN_TEST_RESULT otherOwnerRestartResult =
				room.Evaluate_ValtanTest(SECOND_SESSION, otherOwnerRestart, reportedBar);
			const VALTAN_TEST_RESULT otherOwnerRetryResult =
				room.Evaluate_ValtanTest(SECOND_SESSION, otherOwnerRestart, reportedBar);
			C2S_VALTAN_TEST_REQUEST alteredOtherOwnerRetry = otherOwnerRestart;
			alteredOtherOwnerRetry.strPatternId = "VALTAN_WHIRLWIND";

			const VALTAN_TEST_RESULT alteredOtherOwnerRetryResult =
				room.Evaluate_ValtanTest(SECOND_SESSION, alteredOtherOwnerRetry, reportedBar);

			boss = room.Find_TestBoss();
			tests.Require(
				VALTAN_TEST_RESULT::REJECTED_NOT_OWNER == otherOwnerRestartResult &&
					VALTAN_TEST_RESULT::REJECTED_NOT_OWNER == otherOwnerRetryResult &&
					VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST == alteredOtherOwnerRetryResult && nullptr != boss &&
					"VALTAN_DASH_CHARGE" == boss->strPatternId &&
					firstActivePatternSequence == boss->iPatternSequence &&
					CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == room.m_ValtanPatternIdTest.ePhase &&
					FIRST_SESSION == room.m_ValtanPatternIdTest.iOwnerSessionId &&
					1u == room.m_ValtanPatternIdTest.iRequestSequence &&
					firstActiveEpoch == room.m_ValtanPatternIdTest.iRoomTestEpoch,
				"Reject another session's attempt to restart the active stable-ID occurrence without replacing its owner or identity");

			room.m_Players.at(FIRST_PLAYER).iCurrentHp = 1000000000u;
			room.m_Players.at(FIRST_PLAYER).iMaximumHp = 1000000000u;
			room.m_Players.at(SECOND_PLAYER).iCurrentHp = 1000000000u;
			room.m_Players.at(SECOND_PLAYER).iMaximumHp = 1000000000u;

			for (uint32_t tick = 0u;
				 tick < 600u && room.Is_Ready() &&
				 CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == room.m_ValtanPatternIdTest.ePhase;
				 ++tick)
			{
				room.Tick(1.f / 30.f);
			}

			boss = room.Find_TestBoss();

			const bool completedDetected =
				nullptr != boss &&
				CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == room.m_ValtanPatternIdTest.ePhase &&
				SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == boss->PatternTerminalReceipt.eResult &&
				room.Flush_ValtanPatternIdTestLifecycle();

			C2S_VALTAN_TEST_REQUEST abortedRequest = firstRequest;
			abortedRequest.iRequestSequence = 2u;
			abortedRequest.strPatternId = "VALTAN_WHIRLWIND";

			const VALTAN_TEST_RESULT secondQueued =
				room.Evaluate_ValtanTest(FIRST_SESSION, abortedRequest, reportedBar);

			boss = room.Find_TestBoss();

			if (nullptr != boss)
			{
				boss->iCurrentHp = 0u;
				boss->eAction = SERVER_ENTITY_ACTION::DEAD;
			}

			const bool abortedDetected =
				!room.Refresh_ValtanPatternIdTestState() && room.Flush_ValtanPatternIdTestLifecycle();

			vector<S2C_VALTAN_TEST_LIFECYCLE> lifecycleMessages;

			for (const auto& outbound : lifecycleSession->m_OutboundFrames)
			{
				PACKET_HEADER header{};

				if (!Read_Packet_Header(outbound.Bytes, header) ||
					PACKET_TYPE::S2C_VALTAN_TEST_LIFECYCLE != header.ePacketType)
				{
					continue;
				}

				CPacketReader reader{span<const uint8_t>(
					outbound.Bytes.data() + PACKET_HEADER_BYTES,
					outbound.Bytes.size() - PACKET_HEADER_BYTES)};
				S2C_VALTAN_TEST_LIFECYCLE decoded{};

				if (Read_Message(reader, decoded) && 0u == reader.Get_RemainingSize())
				{
					lifecycleMessages.push_back(std::move(decoded));
				}
			}

			const GameplayDataRevision lifecycleRevision = room.m_GameplayCatalog.Get_ActiveRevision();

			// Reset invalidates the first completed hold before the replacement's
			// PENDING edge. Both ABORTED messages must keep their own exact identity.
			const uint32_t secondLifecyclePatternSequence =
				6u == lifecycleMessages.size() ? lifecycleMessages[4].iPatternSequence : 0u;

			const bool completeLifecycle = 6u == lifecycleMessages.size() &&
										   VALTAN_TEST_LIFECYCLE_STATE::PENDING == lifecycleMessages[0].eState &&
										   VALTAN_TEST_LIFECYCLE_STATE::ACTIVE == lifecycleMessages[1].eState &&
										   VALTAN_TEST_LIFECYCLE_STATE::COMPLETED == lifecycleMessages[2].eState &&
										   VALTAN_TEST_LIFECYCLE_STATE::ABORTED == lifecycleMessages[3].eState &&
										   VALTAN_TEST_LIFECYCLE_STATE::PENDING == lifecycleMessages[4].eState &&
										   VALTAN_TEST_LIFECYCLE_STATE::ABORTED == lifecycleMessages[5].eState &&
										   secondLifecyclePatternSequence > firstActivePatternSequence &&
										   "authoritative test reset" == lifecycleMessages[3].strReason &&
										   !lifecycleMessages[5].strReason.empty() &&
										   CValtanResetlessNextChecks::Check_LifecycleMessages(
											   lifecycleRevision,
											   firstRequest,
											   lifecycleMessages.begin(),
											   lifecycleMessages.begin() + 4) &&
										   CValtanResetlessNextChecks::Check_LifecycleMessages2(
											   lifecycleRevision,
											   abortedRequest,
											   secondLifecyclePatternSequence,
											   lifecycleMessages.begin() + 4,
											   lifecycleMessages.end());

			tests.Require(
				completedDetected && VALTAN_TEST_RESULT::QUEUED == secondQueued && abortedDetected && completeLifecycle,
				"Emit correlated PENDING/ACTIVE/COMPLETED/ABORTED Valtan test lifecycle edges with pinned revision");
			lifecycleSession->Request_Close();
		}

		{
			/* A direct Evaluate call cannot prove that the room handler preserves the
		   typed result/lifecycle order on the real session queue. Drive one exact
		   Restart through Handle_ValtanTest, then inspect only the two protocol
		   frame kinds while ordinary snapshots are free to share the same FIFO. */
			constexpr SESSION_ID HANDLER_SESSION = 43460u;
			constexpr PLAYER_ID HANDLER_PLAYER = 43461u;
			constexpr NET_ENTITY_ID HANDLER_PLAYER_ENTITY = 43462u;

			/* 큰 테스트 room 상태를 호출 stack에 쌓지 않도록 unique_ptr로 heap에 둔다. */
			auto roomStorage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
			CGameRoom& room = *roomStorage;
			auto session = std::make_shared<CClientSession>(
				HANDLER_SESSION,
				INVALID_SOCKET,
				CClientSession::FRAME_HANDLER{},
				CClientSession::CLOSED_HANDLER{});

			session->m_isSendRunning.store(true);
			room.m_Sessions.emplace(HANDLER_SESSION, session);

			const bool activated = room.Is_Ready() && room.Activate_Encounter("boss.valtan.center");
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			SERVER_PLAYER player{};
			player.iSessionId = HANDLER_SESSION;
			player.iPlayerId = HANDLER_PLAYER;
			player.iNetEntityId = HANDLER_PLAYER_ENTITY;
			player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
			player.iCurrentHp = player.iMaximumHp = 1000000000u;
			player.isCombatReady = true;

			if (nullptr != boss)
			{
				player.fPositionX = boss->fPositionX + 2.f;
				player.fPositionY = boss->fPositionY;
				player.fPositionZ = boss->fPositionZ;
			}

			room.m_Players.emplace(HANDLER_PLAYER, player);
			room.m_PlayerIdBySessionId.emplace(HANDLER_SESSION, HANDLER_PLAYER);
			room.m_PlayerIdByEntityId.emplace(HANDLER_PLAYER_ENTITY, HANDLER_PLAYER);

			// CServerGameplayContractRunner::Run_ValtanResetlessNext에서 발탄 시험에서 받은 즉시 응답과 이후 생명주기 사건을 구별해 수신 순서대로 검사한다.
			using TEST_OUTBOUND = CValtanResetlessNextChecks::TEST_OUTBOUND;

			C2S_VALTAN_TEST_REQUEST play{};
			play.iRequestSequence = 1u;
			play.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
			play.strBossPlacementId = "boss.valtan.center";
			play.strPatternId = "VALTAN_FIST_IN_OUT";
			play.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			room.Handle_ValtanTest(HANDLER_SESSION, play);
			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();

			const bool started = activated && nullptr != boss && room.Is_Ready() &&
								 CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::ACTIVE == room.m_ValtanPatternIdTest.ePhase &&
								 play.strPatternId == boss->strPatternId;

			C2S_VALTAN_TEST_REQUEST restart = play;
			restart.iRequestSequence = 2u;
			restart.eOperation = VALTAN_TEST_OPERATION::RESTART_PATTERN_ID;
			restart.iPredecessorRoomTestEpoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;
			restart.iPredecessorPatternSequence = room.m_ValtanPatternIdTest.iExpectedPatternSequence;
			restart.ExpectedDefinitionRevision = room.m_ValtanPatternIdTest.PinnedDefinitionRevision;
			restart.ReplacementDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();

			const uint32_t predecessorSequence = restart.iPredecessorPatternSequence;
			room.Handle_ValtanTest(HANDLER_SESSION, restart);
			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();

			const auto successOutbound = CValtanResetlessNextChecks::Read_TestOutbound(session, restart);
			const bool successFifo = successOutbound.size() >= 4u && successOutbound[0].isResult &&
									 VALTAN_TEST_RESULT::QUEUED == successOutbound[0].Result.eResult &&
									 restart.iRequestSequence == successOutbound[0].Result.iRequestSequence &&
									 !successOutbound[1].isResult &&
									 VALTAN_TEST_LIFECYCLE_STATE::ABORTED == successOutbound[1].Lifecycle.eState &&
									 play.iRequestSequence == successOutbound[1].Lifecycle.iRequestSequence &&
									 !successOutbound[2].isResult &&
									 VALTAN_TEST_LIFECYCLE_STATE::PENDING == successOutbound[2].Lifecycle.eState &&
									 restart.iRequestSequence == successOutbound[2].Lifecycle.iRequestSequence &&
									 predecessorSequence + 1u == successOutbound[2].Lifecycle.iPatternSequence &&
									 !successOutbound[3].isResult &&
									 VALTAN_TEST_LIFECYCLE_STATE::ACTIVE == successOutbound[3].Lifecycle.eState &&
									 restart.iRequestSequence == successOutbound[3].Lifecycle.iRequestSequence &&
									 predecessorSequence + 1u == successOutbound[3].Lifecycle.iPatternSequence;

			const uint32_t successorEpoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;
			const uint32_t successorSequence = room.m_ValtanPatternIdTest.iExpectedPatternSequence;
			room.Handle_ValtanTest(HANDLER_SESSION, restart);

			const bool retryFlushed = room.Flush_ValtanPatternIdTestLifecycle();
			const auto retryOutbound = CValtanResetlessNextChecks::Read_TestOutbound(session, restart);
			const bool exactRetryFifo = retryFlushed && 2u == retryOutbound.size() && retryOutbound[0].isResult &&
										VALTAN_TEST_RESULT::QUEUED == retryOutbound[0].Result.eResult &&
										!retryOutbound[1].isResult &&
										VALTAN_TEST_LIFECYCLE_STATE::ACTIVE == retryOutbound[1].Lifecycle.eState &&
										restart.iRequestSequence == retryOutbound[1].Lifecycle.iRequestSequence &&
										successorEpoch == retryOutbound[1].Lifecycle.iRoomTestEpoch &&
										successorSequence == retryOutbound[1].Lifecycle.iPatternSequence &&
										nullptr != boss && successorSequence == boss->iPatternSequence;

			C2S_VALTAN_TEST_REQUEST altered = restart;
			altered.strPatternId = "VALTAN_WHIRLWIND";
			room.Handle_ValtanTest(HANDLER_SESSION, altered);

			const bool staleFlushed = room.Flush_ValtanPatternIdTestLifecycle();
			const auto staleOutbound = CValtanResetlessNextChecks::Read_TestOutbound(session, altered);
			const bool alteredStale = staleFlushed && 1u == staleOutbound.size() && staleOutbound[0].isResult &&
									  VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST == staleOutbound[0].Result.eResult &&
									  altered.strPatternId == staleOutbound[0].Result.strPatternId && nullptr != boss &&
									  successorSequence == boss->iPatternSequence &&
									  restart.strPatternId == boss->strPatternId;

			/* A closed outbound boundary may not silently swallow the handler reply.
		   Re-evaluating the exact receipt is non-mutating; Send_Frame fails and the
		   handler must transition the session to terminal close. */
			session->m_isSendRunning.store(false);
			room.Handle_ValtanTest(HANDLER_SESSION, restart);

			const bool sendFailureClosed = session->Is_Closing() && !session->m_isSendRunning.load() &&
										   session->m_OutboundFrames.empty() && nullptr != boss &&
										   successorSequence == boss->iPatternSequence &&
										   restart.strPatternId == boss->strPatternId;

			tests.Require(started, "Prepare one ACTIVE occurrence for the Restart room-handler wire oracle");
			tests.Require(
				successFifo,
				"Emit Restart QUEUED before predecessor ABORTED and successor PENDING/ACTIVE on the session FIFO");
			// 같은 재시작을 다시 제출해 결과와 현재 ACTIVE 통지의 순서를 읽는다.
			// 회차를 새로 만들지 말아야 재시도가 보스와 플레이어 상태를 또 초기화하지 않는다.
			tests.Require(
				exactRetryFifo,
				"Replay an exact Restart receipt without resetting and emit its current ACTIVE lifecycle after the result");
			tests.Require(
				alteredStale,
				"Reject an altered same-sequence Restart receipt without lifecycle or boss mutation");
			tests.Require(
				sendFailureClosed,
				"Fail-close the Restart session when its typed result cannot enter the outbound FIFO");
		}

		{
			/* A QUEUED receipt outlives its current room slot. Preserve the last
		   authoritative terminal edge so an exact retry after the successor aborts
		   cannot strand the Client in QUEUED forever. */
			constexpr SESSION_ID RECEIPT_SESSION = 43470u;
			constexpr PLAYER_ID RECEIPT_PLAYER = 43471u;
			constexpr NET_ENTITY_ID RECEIPT_PLAYER_ENTITY = 43472u;

			/* 큰 테스트 room 상태를 호출 stack에 쌓지 않도록 unique_ptr로 heap에 둔다. */
			auto roomStorage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
			CGameRoom& room = *roomStorage;
			auto session = std::make_shared<CClientSession>(
				RECEIPT_SESSION,
				INVALID_SOCKET,
				CClientSession::FRAME_HANDLER{},
				CClientSession::CLOSED_HANDLER{});

			session->m_isSendRunning.store(true);
			room.m_Sessions.emplace(RECEIPT_SESSION, session);

			const bool activated = room.Is_Ready() && room.Activate_Encounter("boss.valtan.center");
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
			SERVER_PLAYER player{};
			player.iSessionId = RECEIPT_SESSION;
			player.iPlayerId = RECEIPT_PLAYER;
			player.iNetEntityId = RECEIPT_PLAYER_ENTITY;
			player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
			player.iCurrentHp = player.iMaximumHp = 1000000000u;
			player.isCombatReady = true;

			if (nullptr != boss)
			{
				player.fPositionX = boss->fPositionX + 2.f;
				player.fPositionY = boss->fPositionY;
				player.fPositionZ = boss->fPositionZ;
			}

			room.m_Players.emplace(RECEIPT_PLAYER, player);
			room.m_PlayerIdBySessionId.emplace(RECEIPT_SESSION, RECEIPT_PLAYER);
			room.m_PlayerIdByEntityId.emplace(RECEIPT_PLAYER_ENTITY, RECEIPT_PLAYER);

			C2S_VALTAN_TEST_REQUEST play{};
			play.iRequestSequence = 1u;
			play.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
			play.strBossPlacementId = "boss.valtan.center";
			play.strPatternId = "VALTAN_FIST_IN_OUT";
			play.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			room.Handle_ValtanTest(RECEIPT_SESSION, play);
			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();
			C2S_VALTAN_TEST_REQUEST restart = play;
			restart.iRequestSequence = 2u;
			restart.eOperation = VALTAN_TEST_OPERATION::RESTART_PATTERN_ID;
			restart.iPredecessorRoomTestEpoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;
			restart.iPredecessorPatternSequence = room.m_ValtanPatternIdTest.iExpectedPatternSequence;
			restart.ExpectedDefinitionRevision = room.m_ValtanPatternIdTest.PinnedDefinitionRevision;
			restart.ReplacementDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			room.Handle_ValtanTest(RECEIPT_SESSION, restart);
			boss = room.Find_TestBoss();

			const uint32_t queuedSuccessorSequence = nullptr == boss ? 0u : boss->iPatternSequence + 1u;
			const uint32_t queuedSuccessorEpoch = room.m_ValtanPatternIdTest.iRoomTestEpoch;

			if (nullptr != boss)
			{
				boss->iCurrentHp = 0u;
				boss->eAction = SERVER_ENTITY_ACTION::DEAD;
			}

			const bool aborted =
				!room.Refresh_ValtanPatternIdTestState() &&
				CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::INACTIVE == room.m_ValtanPatternIdTest.ePhase &&
				room.Flush_ValtanPatternIdTestLifecycle();
			const auto receipt = room.m_ValtanPatternIdTestSequenceBySessionId.find(RECEIPT_SESSION);
			const bool storedAbort = room.m_ValtanPatternIdTestSequenceBySessionId.end() != receipt &&
									 VALTAN_TEST_RESULT::QUEUED == receipt->second.Result &&
									 receipt->second.LastLifecycle.has_value() &&
									 VALTAN_TEST_LIFECYCLE_STATE::ABORTED == receipt->second.LastLifecycle->eState &&
									 restart.iRequestSequence == receipt->second.LastLifecycle->iRequestSequence &&
									 queuedSuccessorEpoch == receipt->second.LastLifecycle->iRoomTestEpoch &&
									 queuedSuccessorSequence == receipt->second.LastLifecycle->iPatternSequence;

			const size_t retryBegin = session->m_OutboundFrames.size();
			room.Handle_ValtanTest(RECEIPT_SESSION, restart);

			const bool retryFlushed = room.Flush_ValtanPatternIdTestLifecycle();
			vector<S2C_VALTAN_TEST_RESULT> results;
			vector<S2C_VALTAN_TEST_LIFECYCLE> lifecycles;
			vector<bool> frameOrder;

			for (size_t index = retryBegin; index < session->m_OutboundFrames.size(); ++index)
			{
				const auto& outbound = session->m_OutboundFrames[index];
				PACKET_HEADER header{};

				if (!Read_Packet_Header(outbound.Bytes, header) || outbound.Bytes.size() < PACKET_HEADER_BYTES)
				{
					continue;
				}

				CPacketReader reader{span<const uint8_t>(
					outbound.Bytes.data() + PACKET_HEADER_BYTES,
					outbound.Bytes.size() - PACKET_HEADER_BYTES)};

				if (PACKET_TYPE::S2C_VALTAN_TEST_RESULT == outbound.ePacketType)
				{
					S2C_VALTAN_TEST_RESULT result{};

					if (Read_Message(reader, result) && 0u == reader.Get_RemainingSize())
					{
						results.push_back(std::move(result));
						frameOrder.push_back(true);
					}
				}
				else if (PACKET_TYPE::S2C_VALTAN_TEST_LIFECYCLE == outbound.ePacketType)
				{
					S2C_VALTAN_TEST_LIFECYCLE lifecycle{};

					if (Read_Message(reader, lifecycle) && 0u == reader.Get_RemainingSize())
					{
						lifecycles.push_back(std::move(lifecycle));
						frameOrder.push_back(false);
					}
				}
			}

			const bool reconciled = retryFlushed && 2u == frameOrder.size() && frameOrder[0] && !frameOrder[1] &&
									1u == results.size() && 1u == lifecycles.size() &&
									VALTAN_TEST_RESULT::QUEUED == results[0].eResult &&
									restart.iRequestSequence == results[0].iRequestSequence &&
									VALTAN_TEST_LIFECYCLE_STATE::ABORTED == lifecycles[0].eState &&
									restart.iRequestSequence == lifecycles[0].iRequestSequence &&
									queuedSuccessorEpoch == lifecycles[0].iRoomTestEpoch &&
									queuedSuccessorSequence == lifecycles[0].iPatternSequence;

			tests.Require(
				activated && nullptr != boss && aborted && storedAbort && reconciled,
				"Replay a queued Restart receipt with its stored ABORTED lifecycle after the successor is no longer current");
			session->Request_Close();
		}

		{
			/* Exercise the 130-bar floor wipe through the same stable-ID command and
		   fixed room tick path the Effect Tool uses. */
			/* 큰 테스트 room 상태를 호출 stack에 쌓지 않도록 unique_ptr로 heap에 둔다. */
			auto roomStorage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
			CGameRoom& room = *roomStorage;
			constexpr SESSION_ID FLOOR_SESSION = 4346u;
			constexpr PLAYER_ID FLOOR_PLAYER = 83u;
			constexpr NET_ENTITY_ID FLOOR_PLAYER_ENTITY = 907u;
			constexpr uint32_t FLOOR_PLAYER_HP = 1000000000u;
			const bool activated = room.Is_Ready() && room.Activate_Encounter("boss.valtan.center");
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

			const vector<BOSS_PATTERN_DEFINITION>* patterns =
				room.m_GameplayCatalog.Find_BossPatterns("ENCOUNTER_VALTAN");
			const BOSS_PATTERN_DEFINITION* floorPattern = nullptr;

			if (nullptr != patterns)
			{
				auto found = patterns->begin();

				for (; found != patterns->end(); ++found)
				{
					const BOSS_PATTERN_DEFINITION& pattern = *found;

					if ("VALTAN_FLOOR_WIPE_130" == pattern.strPatternId)
					{
						break;
					}
				}

				if (patterns->end() != found)
				{
					floorPattern = &*found;
				}
			}

			const BOSS_PATTERN_STAGE_DEFINITION* intervalDefinition = nullptr;
			const BOSS_PATTERN_STAGE_DEFINITION* secondSmashDefinition = nullptr;

			if (nullptr != floorPattern)
			{
				for (const BOSS_PATTERN_STAGE_DEFINITION& stage : floorPattern->Stages)
				{
					if ("INTERVAL" == stage.strStageId)
					{
						intervalDefinition = &stage;
					}
					else if ("SECOND_SMASH" == stage.strStageId)
					{
						secondSmashDefinition = &stage;
					}
				}
			}

			const bool catalogCarriesFloorMotions =
				nullptr != intervalDefinition && 2000u == intervalDefinition->iDurationMs &&
				!intervalDefinition->Motion.RootMotion.empty() &&
				2000u == intervalDefinition->Motion.RootMotion.back().iTimeMs && nullptr != secondSmashDefinition &&
				1000u == secondSmashDefinition->iDurationMs && 500u == secondSmashDefinition->iHitDelayMs &&
				!secondSmashDefinition->Motion.RootMotion.empty() &&
				1000u == secondSmashDefinition->Motion.RootMotion.back().iTimeMs;

			SERVER_PLAYER player{};
			player.iSessionId = FLOOR_SESSION;
			player.iPlayerId = FLOOR_PLAYER;
			player.iNetEntityId = FLOOR_PLAYER_ENTITY;
			player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
			/* The authored wipe still lands during this lifecycle test. Keep the
		   engaged observer alive so RECOVERY can finish naturally. */
			player.iCurrentHp = FLOOR_PLAYER_HP;
			player.iMaximumHp = FLOOR_PLAYER_HP;
			player.isCombatReady = true;

			if (nullptr != boss)
			{
				player.fPositionX = boss->fPositionX + 2.f;
				player.fPositionY = boss->fPositionY;
				player.fPositionZ = boss->fPositionZ;
			}

			room.m_Players.emplace(FLOOR_PLAYER, player);
			room.m_PlayerIdBySessionId.emplace(FLOOR_SESSION, FLOOR_PLAYER);
			room.m_PlayerIdByEntityId.emplace(FLOOR_PLAYER_ENTITY, FLOOR_PLAYER);

			auto lifecycleSession = std::make_shared<CClientSession>(
				FLOOR_SESSION,
				INVALID_SOCKET,
				CClientSession::FRAME_HANDLER{},
				CClientSession::CLOSED_HANDLER{});

			lifecycleSession->m_isSendRunning.store(true);
			room.m_Sessions.emplace(FLOOR_SESSION, lifecycleSession);

			C2S_VALTAN_TEST_REQUEST request{};
			request.iRequestSequence = 1u;
			request.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
			request.strBossPlacementId = "boss.valtan.center";
			request.strPatternId = "VALTAN_FLOOR_WIPE_130";
			request.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
			uint32_t reportedBar = 0u;
			const VALTAN_TEST_RESULT queued = room.Evaluate_ValtanTest(FLOOR_SESSION, request, reportedBar);

			vector<string> observedStageIds;
			bool runtimeStageActionsMatch = true;
			bool intervalMotionActivated = false;
			bool secondSmashMotionActivated = false;
			bool observedPatternInvulnerability = false;
			bool keptPatternInvulnerability = true;
			uint32_t firstSmashDamagePulseCount = 0u;
			uint32_t secondSmashDamagePulseCount = 0u;
			uint64_t appliedFloorDamage = 0u;
			bool completedNaturally = false;

			for (uint32_t tick = 0u; tick < 240u && !completedNaturally; ++tick)
			{
				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();

				if (nullptr == boss)
				{
					runtimeStageActionsMatch = false;
					break;
				}

				if ("VALTAN_FLOOR_WIPE_130" == boss->strPatternId && !boss->strPatternStageId.empty())
				{
					observedPatternInvulnerability = true;
					keptPatternInvulnerability = keptPatternInvulnerability && boss->bPatternInvulnerable;

					if (observedStageIds.empty() || observedStageIds.back() != boss->strPatternStageId)
					{
						observedStageIds.push_back(boss->strPatternStageId);

						const bool actionMatches =
							(("WINDUP" == boss->strPatternStageId || "INTERVAL" == boss->strPatternStageId) &&
							 SERVER_ENTITY_ACTION::PATTERN_WINDUP == boss->eAction) ||
							(("FIRST_SMASH" == boss->strPatternStageId || "SECOND_SMASH" == boss->strPatternStageId) &&
							 SERVER_ENTITY_ACTION::PATTERN_ACTIVE == boss->eAction) ||
							("RECOVERY" == boss->strPatternStageId &&
							 SERVER_ENTITY_ACTION::PATTERN_RECOVERY == boss->eAction);

						runtimeStageActionsMatch = runtimeStageActionsMatch && actionMatches;
					}

					if ("INTERVAL" == boss->strPatternStageId && nullptr != intervalDefinition)
					{
						intervalMotionActivated =
							2000u == boss->iPatternStageDurationMs && CValtanResetlessNextChecks::Has_SameRootMotion(
																		  boss->PatternStageRootMotion,
																		  intervalDefinition->Motion.RootMotion);
					}
					else if ("SECOND_SMASH" == boss->strPatternStageId && nullptr != secondSmashDefinition)
					{
						secondSmashMotionActivated = 1000u == boss->iPatternStageDurationMs &&
													 500u == boss->iPatternHitDelayMs &&
													 CValtanResetlessNextChecks::Has_SameRootMotion(
														 boss->PatternStageRootMotion,
														 secondSmashDefinition->Motion.RootMotion);
					}
				}

				for (const DAMAGE_EVENT& damage : room.m_TickDamageEvents)
				{
					if (FLOOR_PLAYER_ENTITY != damage.iTargetNetEntityId || damage.isOutgoing)
					{
						continue;
					}

					appliedFloorDamage += damage.iAmount;

					if (nullptr != boss && "FIRST_SMASH" == boss->strPatternStageId)
					{
						++firstSmashDamagePulseCount;
					}
					else if (nullptr != boss && "SECOND_SMASH" == boss->strPatternStageId)
					{
						++secondSmashDamagePulseCount;
					}
				}

				completedNaturally =
					CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == room.m_ValtanPatternIdTest.ePhase &&
					!observedStageIds.empty() && "RECOVERY" == observedStageIds.back() && boss->strPatternId.empty() &&
					SERVER_ENTITY_ACTION::IDLE == boss->eAction;
			}

			const auto finishedPlayer = room.m_Players.find(FLOOR_PLAYER);
			const bool bothDamagePulsesApplied =
				room.m_Players.end() != finishedPlayer && 1u == firstSmashDamagePulseCount &&
				1u == secondSmashDamagePulseCount && 0u != appliedFloorDamage &&
				static_cast<uint64_t>(finishedPlayer->second.iCurrentHp) + appliedFloorDamage == FLOOR_PLAYER_HP;
			const bool invulnerabilityLifecycle = observedPatternInvulnerability && keptPatternInvulnerability &&
												  nullptr != boss && !boss->bPatternInvulnerable;

			vector<S2C_VALTAN_TEST_LIFECYCLE> lifecycleMessages;

			for (const auto& outbound : lifecycleSession->m_OutboundFrames)
			{
				PACKET_HEADER header{};

				if (!Read_Packet_Header(outbound.Bytes, header) ||
					PACKET_TYPE::S2C_VALTAN_TEST_LIFECYCLE != header.ePacketType)
				{
					continue;
				}

				CPacketReader reader{span<const uint8_t>(
					outbound.Bytes.data() + PACKET_HEADER_BYTES,
					outbound.Bytes.size() - PACKET_HEADER_BYTES)};
				S2C_VALTAN_TEST_LIFECYCLE decoded{};

				if (Read_Message(reader, decoded) && 0u == reader.Get_RemainingSize())
				{
					lifecycleMessages.push_back(std::move(decoded));
				}
			}

			const GameplayDataRevision lifecycleRevision = room.m_GameplayCatalog.Get_ActiveRevision();

			const bool completedLifecycle = 3u == lifecycleMessages.size() &&
											VALTAN_TEST_LIFECYCLE_STATE::PENDING == lifecycleMessages[0].eState &&
											VALTAN_TEST_LIFECYCLE_STATE::ACTIVE == lifecycleMessages[1].eState &&
											VALTAN_TEST_LIFECYCLE_STATE::COMPLETED == lifecycleMessages[2].eState &&
											CValtanResetlessNextChecks::Check_LifecycleMessages3(
												lifecycleRevision,
												lifecycleMessages.begin(),
												lifecycleMessages.end());
			const uint32_t completedPatternSequence = nullptr == boss ? 0u : boss->iPatternSequence;
			const uint32_t completedRotationStepIndex = nullptr == boss ? 0u : boss->iRotationStepIndex;
			bool heldIdleAfterCompletion = nullptr != boss && boss->bAutomaticPatternSequenceTestOverride &&
										   boss->bAutomaticPatternSequenceTestHold;

			for (uint32_t tick = 0u; tick < 60u; ++tick)
			{
				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();
				heldIdleAfterCompletion =
					heldIdleAfterCompletion && nullptr != boss && boss->strPatternId.empty() &&
					boss->PendingPatternIds.empty() && SERVER_ENTITY_ACTION::IDLE == boss->eAction &&
					completedPatternSequence == boss->iPatternSequence &&
					completedRotationStepIndex == boss->iRotationStepIndex &&
					boss->bAutomaticPatternSequenceTestOverride && boss->bAutomaticPatternSequenceTestHold;
			}

			C2S_VALTAN_TEST_REQUEST replayRequest = request;
			replayRequest.iRequestSequence = 2u;

			const VALTAN_TEST_RESULT replayQueued = room.Evaluate_ValtanTest(FLOOR_SESSION, replayRequest, reportedBar);
			boss = room.Find_TestBoss();

			const bool resetReleasedHold =
				nullptr != boss && VALTAN_TEST_RESULT::QUEUED == replayQueued &&
				!boss->bAutomaticPatternSequenceTestOverride && !boss->bAutomaticPatternSequenceTestHold &&
				1u == boss->PendingPatternIds.size() && "VALTAN_FLOOR_WIPE_130" == boss->PendingPatternIds.front();

			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();

			const uint32_t expectedReplayPatternSequence =
				(numeric_limits<uint32_t>::max)() == completedPatternSequence ? 1u : completedPatternSequence + 1u;
			const bool replayStarted = nullptr != boss && boss->PendingPatternIds.empty() &&
									   "VALTAN_FLOOR_WIPE_130" == boss->strPatternId &&
									   expectedReplayPatternSequence == boss->iPatternSequence &&
									   SERVER_ENTITY_ACTION::PATTERN_WINDUP == boss->eAction;
			const vector<string> expectedStageIds{"WINDUP", "FIRST_SMASH", "INTERVAL", "SECOND_SMASH", "RECOVERY"};
			tests.Require(
				activated && catalogCarriesFloorMotions && VALTAN_TEST_RESULT::QUEUED == queued &&
					observedStageIds == expectedStageIds && runtimeStageActionsMatch && intervalMotionActivated &&
					secondSmashMotionActivated && bothDamagePulsesApplied && invulnerabilityLifecycle &&
					completedNaturally && completedLifecycle,
				"Play FLOOR_WIPE_130 through all five room-ticked stages with its 2000/1000 ms root-motion tracks, delayed 500 ms final hit, both damage pulses, invulnerability, and completed lifecycle");
			tests.Require(
				heldIdleAfterCompletion && resetReleasedHold && replayStarted,
				"Hold a completed stable-ID test idle without advancing the Product rotation, then reset and replay the next stable-ID request");
			lifecycleSession->Request_Close();
		}
	}

	{
		/* The final wipe can kill the only observer. It must keep publishing the
		   authored smash and recovery, while pre-hit loss and explicit cancellation
		   retain their existing boundaries. */
		for (uint32_t interruption = 0u; interruption < 4u; ++interruption)
		{
			auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
				NEXT_OWNER_SESSION,
				NEXT_OWNER_PLAYER,
				tests,
				"VALTAN_FLOOR_WIPE_130");
			CGameRoom& room = *fixture.Room;
			SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

			for (uint32_t tick = 0u;
				 tick < 180u && room.Is_Ready() && nullptr != boss && "SECOND_SMASH" != boss->strPatternStageId;
				 ++tick)
			{
				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();
			}

			const bool readyForWipe = room.Is_Ready() && nullptr != boss && "SECOND_SMASH" == boss->strPatternStageId &&
									  0u == boss->iAppliedPatternHitCount && 1u == boss->iPatternHitCount &&
									  500u == boss->iPatternHitDelayMs && 1000u == boss->iPatternStageDurationMs;

			tests.Require(readyForWipe, "Reach the real stable-ID floor wipe before its last scheduled hit");

			if (!readyForWipe)
			{
				fixture.Session->Request_Close();
				continue;
			}

			const auto sequence = boss->iPatternSequence;
			const auto secondSmashStart = boss->iActionStartTick;
			const auto secondSmashTicks = (boss->iPatternStageDurationMs * 30u + 999u) / 1000u;
			const auto finalHitTicks = (boss->iPatternHitDelayMs * 30u + 999u) / 1000u;
			const auto revision = boss->PinnedDefinitionRevision;
			auto& player = room.m_Players.at(NEXT_OWNER_PLAYER);
			player.iCurrentHp = 1u == interruption ? 0u : 1u;

			if (1u == interruption)
			{
				player.eAction = PLAYER_ACTION_STATE::DEAD;
				player.isCombatReady = false;
			}

			bool preservedPreHitWindow = true;
			const auto evaluationTicks = 1u == interruption ? 1u : finalHitTicks;

			for (uint32_t tick = 1u; tick <= evaluationTicks; ++tick)
			{
				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();

				if (1u != interruption && tick < finalHitTicks)
				{
					preservedPreHitWindow = preservedPreHitWindow && room.Is_Ready() && nullptr != boss &&
											"SECOND_SMASH" == boss->strPatternStageId &&
											0u == boss->iAppliedPatternHitCount && 1u == player.iCurrentHp &&
											room.m_TickDamageEvents.empty();
				}
			}

			if (1u != interruption)
			{
				tests.Require(
					preservedPreHitWindow && room.m_iServerTick == secondSmashStart + finalHitTicks,
					"Keep the last player alive for every tick before the requested 500 ms final wipe");
			}

			const bool killedByWipe = nullptr != boss && "SECOND_SMASH" == boss->strPatternStageId &&
									  1u == boss->iAppliedPatternHitCount && 0u == player.iCurrentHp &&
									  PLAYER_ACTION_STATE::DEAD == player.eAction &&
									  CValtanResetlessNextChecks::Has_TickDamageEvents2(
										  player,
										  room.m_TickDamageEvents.begin(),
										  room.m_TickDamageEvents.end());

			if (1u == interruption)
			{
				const auto edges = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);
				tests.Require(
					nullptr != boss && boss->strPatternId.empty() &&
						SERVER_BOSS_PATTERN_TERMINAL_RESULT::ABORTED == boss->PatternTerminalReceipt.eResult &&
						room.m_TickDamageEvents.empty() && !edges.empty() &&
						VALTAN_TEST_LIFECYCLE_STATE::ABORTED == edges.back().eState,
					"Abort floor wipe when the last target dies before the final hit commits");
			}
			else if (2u == interruption)
			{
				const bool stopped = room.Stop_ValtanTimelineRow(true);
				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();

				const auto edges = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);

				tests.Require(
					killedByWipe && stopped && nullptr != boss && boss->strPatternId.empty() &&
						!room.Is_ValtanPatternIdTestRunning() &&
						CValtanResetlessNextChecks::Has_Edges6(edges.begin(), edges.end()),
					"Explicit authoritative stop still cancels a floor wipe after its final hit");
			}
			else if (3u == interruption)
			{
				room.Leave(NEXT_OWNER_SESSION, PLAYER_DESPAWN_REASON::LEVEL_CHANGED);
				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();
				tests.Require(
					killedByWipe && room.m_Players.empty() && (nullptr == boss || boss->strPatternId.empty()) &&
						!room.Is_ValtanPatternIdTestRunning(),
					"The last player leaving still releases a floor wipe after its final hit");
			}
			else
			{
				uint32_t recoveryStart = 0u;
				uint32_t completedTick = 0u;
				uint32_t lastSmashSnapshotTick = 0u;
				uint32_t lastRecoverySnapshotTick = 0u;
				bool snapshotsMatch = true;

				for (uint32_t tick = 0u;
					 tick < 90u && room.Is_Ready() && nullptr != boss && !boss->strPatternId.empty();
					 ++tick)
				{
					const bool smash = "SECOND_SMASH" == boss->strPatternStageId;
					const bool recovery = "RECOVERY" == boss->strPatternStageId;

					if (recovery && 0u == recoveryStart)
					{
						recoveryStart = boss->iActionStartTick;
					}

					room.Broadcast_WorldSnapshot();
					S2C_WORLD_SNAPSHOT snapshot;
					bool decoded = false;

					for (const auto& frame : fixture.Session->m_OutboundFrames)
					{
						PACKET_HEADER header{};

						if (!Read_Packet_Header(frame.Bytes, header) ||
							PACKET_TYPE::S2C_WORLD_SNAPSHOT != header.ePacketType)
						{
							continue;
						}

						CPacketReader reader{span<const uint8_t>(
							frame.Bytes.data() + PACKET_HEADER_BYTES,
							frame.Bytes.size() - PACKET_HEADER_BYTES)};

						decoded = Read_Message(reader, snapshot) && 0u == reader.Get_RemainingSize();
					}

					const auto entity = CValtanResetlessNextChecks::Find_Entities(
						boss,
						snapshot.Entities.begin(),
						snapshot.Entities.end());

					snapshotsMatch =
						snapshotsMatch && decoded && (smash || recovery) && entity != snapshot.Entities.end() &&
						snapshot.iServerTick == room.m_iServerTick && entity->strPatternId == "VALTAN_FLOOR_WIPE_130" &&
						entity->strActionId == boss->strActionId && !entity->strActionId.empty() &&
						entity->iPatternStageIndex == (smash ? 3u : 4u) && entity->iPatternSequence == sequence &&
						entity->PinnedDefinitionRevision == revision &&
						entity->iActionStartTick == (smash ? secondSmashStart : recoveryStart) &&
						entity->eAction ==
							(smash ? WORLD_ENTITY_ACTION::PATTERN_ACTIVE : WORLD_ENTITY_ACTION::PATTERN_RECOVERY);

					if (smash)
					{
						lastSmashSnapshotTick = snapshot.iServerTick;
					}

					if (recovery)
					{
						lastRecoverySnapshotTick = snapshot.iServerTick;
					}

					room.Tick(1.f / 30.f);
					boss = room.Find_TestBoss();

					if (CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == room.m_ValtanPatternIdTest.ePhase)
					{
						completedTick = room.m_iServerTick;
					}
				}

				const auto edges = CValtanResetlessNextChecks::Read_NextLifecycle(fixture.Session);
				tests.Require(
					killedByWipe && snapshotsMatch && recoveryStart == secondSmashStart + secondSmashTicks &&
						completedTick == recoveryStart + 45u && lastSmashSnapshotTick + 1u == recoveryStart &&
						lastRecoverySnapshotTick + 1u == completedTick,
					"Keep the dead observer's floor wipe action snapshots through the 1000 ms smash with its 500 ms final hit and 1500 ms recovery");
				tests.Require(
					nullptr != boss && boss->strPatternId.empty() &&
						SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == boss->PatternTerminalReceipt.eResult &&
						boss->PatternTerminalReceipt.iPatternSequence == sequence && 3u == edges.size() &&
						VALTAN_TEST_LIFECYCLE_STATE::COMPLETED == edges.back().eState &&
						edges.back().iPatternSequence == sequence &&
						edges.back().PinnedDefinitionRevision == revision && 0u == player.iCurrentHp,
					"Complete stable-ID floor wipe after its last player dies without an aborted lifecycle or revival");
			}

			fixture.Session->Request_Close();
		}
	}

	{
		/* Late consumers must receive the original landing even after the
		   locked player has moved and the boss is already above the arena. */
		auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
			NEXT_OWNER_SESSION,
			NEXT_OWNER_PLAYER,
			tests,
			"VALTAN_HIGH_JUMP");
		CGameRoom& room = *fixture.Room;
		SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

		if (nullptr != boss)
		{
			const PATTERN_LANDING_SNAPSHOT landing{true, boss->fLeapLandingX, boss->fLeapLandingY, boss->fLeapLandingZ};
			const auto sequence = boss->iPatternSequence;
			const auto patternStartTick = boss->iPatternStartTick;
			const auto revision = boss->PinnedDefinitionRevision;
			auto& player = room.m_Players.at(NEXT_OWNER_PLAYER);
			const float initialTargetX = player.fPositionX;
			const float initialTargetZ = player.fPositionZ;
			const bool authoredCenterLanding = std::fabs(landing.fPositionX - 156.03f) < 0.001f &&
											   std::fabs(landing.fPositionY - 22.99751f) < 0.001f &&
											   std::fabs(landing.fPositionZ + 122.06f) < 0.001f &&
											   std::fabs(boss->fPatternLeapApexHeight - 30.f) < 0.001f;

			player.fPositionX += 5.f;
			player.fPositionZ += 3.f;
			bool allLandingSnapshotsMatch = true;
			bool observedAirborne = false;
			bool observedLand = false;
			bool observedRecovery = false;
			bool targetMovedFromLanding = false;
			bool observedCoalescing = false;
			bool killedByLanding = false;
			uint32_t landStartTick = 0u;
			uint32_t recoveryStartTick = 0u;

			for (uint32_t tick = 0u; tick < 600u && room.Is_Ready() && nullptr != boss && !boss->strPatternId.empty();
				 ++tick)
			{
				if ("LAND" == boss->strPatternStageId && boss->iAppliedPatternHitCount == 0u &&
					boss->fActionElapsedSeconds >= 0.2f)
				{
					player.iCurrentHp = 1u;
					player.fPositionX = landing.fPositionX + 2.f;
					player.fPositionY = landing.fPositionY;
					player.fPositionZ = landing.fPositionZ;
				}

				room.Tick(1.f / 30.f);
				boss = room.Find_TestBoss();

				if (nullptr == boss || boss->strPatternId.empty())
				{
					break;
				}

				room.Broadcast_WorldSnapshot();

				// Deliberately let snapshots coalesce in the actual session queue;
				// the first read happens only after the boss has become airborne.
				if (boss->fPositionY < landing.fPositionY + 1.f && !observedAirborne)
				{
					continue;
				}

				WORLD_ENTITY_SNAPSHOT snapshot;
				const bool readLatest = CValtanResetlessNextChecks::Read_LatestBoss(fixture, room, snapshot);
				const bool wireLandingMatches = snapshot.PatternLanding == landing;
				const bool liveLandingMatches = boss->fLeapLandingX == landing.fPositionX &&
												boss->fLeapLandingY == landing.fPositionY &&
												boss->fLeapLandingZ == landing.fPositionZ;
				const bool snapshotMatches =
					readLatest && wireLandingMatches && liveLandingMatches && snapshot.iPatternSequence == sequence &&
					snapshot.PinnedDefinitionRevision == revision && 0u != patternStartTick &&
					snapshot.iPatternStartTick == patternStartTick && boss->iPatternStartTick == patternStartTick;

				if (allLandingSnapshotsMatch && !snapshotMatches)
				{
					std::cout << "[LandingMismatch] tick=" << room.m_iServerTick << " stage=" << boss->strPatternStageId
							  << " readLatest=" << readLatest << " wire=" << wireLandingMatches
							  << " live=" << liveLandingMatches << " sequence=" << snapshot.iPatternSequence << '/'
							  << sequence << " revision=" << (snapshot.PinnedDefinitionRevision == revision)
							  << " valid=" << snapshot.PatternLanding.isValid << " expectedXYZ=" << landing.fPositionX
							  << ',' << landing.fPositionY << ',' << landing.fPositionZ
							  << " wireXYZ=" << snapshot.PatternLanding.fPositionX << ','
							  << snapshot.PatternLanding.fPositionY << ',' << snapshot.PatternLanding.fPositionZ
							  << " liveXYZ=" << boss->fLeapLandingX << ',' << boss->fLeapLandingY << ','
							  << boss->fLeapLandingZ
							  << " encodeFailures=" << room.m_PerformanceMetrics.iSnapshotEncodeFailureCount
							  << " dropped=" << fixture.Session->m_OutboundMetrics.iSnapshotDroppedFrameCount << '\n';
				}

				allLandingSnapshotsMatch = allLandingSnapshotsMatch && snapshotMatches;
				observedAirborne = observedAirborne || boss->fPositionY > landing.fPositionY + 1.f;
				observedLand = observedLand || "LAND" == boss->strPatternStageId;
				observedRecovery = observedRecovery || "RECOVERY" == boss->strPatternStageId;

				if ("LAND" == boss->strPatternStageId)
				{
					landStartTick = boss->iActionStartTick;
					killedByLanding =
						killedByLanding || (boss->iAppliedPatternHitCount == 1u && player.iCurrentHp == 0u &&
											player.eAction == PLAYER_ACTION_STATE::DEAD);
				}

				if ("RECOVERY" == boss->strPatternStageId)
				{
					recoveryStartTick = boss->iActionStartTick;
				}

				// A center anchor is independent of the boss's target-position cache.
				// Observe the actual raider moving away from both its start and the anchor.
				const float targetMovementX = player.fPositionX - initialTargetX;
				const float targetMovementZ = player.fPositionZ - initialTargetZ;
				const float targetToLandingX = player.fPositionX - landing.fPositionX;
				const float targetToLandingZ = player.fPositionZ - landing.fPositionZ;
				targetMovedFromLanding =
					targetMovedFromLanding ||
					(targetMovementX * targetMovementX + targetMovementZ * targetMovementZ > 1.f &&
					 targetToLandingX * targetToLandingX + targetToLandingZ * targetToLandingZ > 1.f);

				const auto queuedSnapshots = CValtanResetlessNextChecks::Count_OutboundFrames(
					fixture.Session->m_OutboundFrames.begin(),
					fixture.Session->m_OutboundFrames.end());

				observedCoalescing = observedCoalescing || (tick > 3u && queuedSnapshots <= 2);
			}

			room.Broadcast_WorldSnapshot();
			WORLD_ENTITY_SNAPSHOT completed;
			std::cout << "[LandingEvidence] ready=" << room.Is_Ready() << " snapshots=" << allLandingSnapshotsMatch
					  << " airborne=" << observedAirborne << " land=" << observedLand
					  << " recovery=" << observedRecovery << " moved=" << targetMovedFromLanding
					  << " coalesced=" << observedCoalescing << "\n";
			tests.Require(
				room.Is_Ready() && authoredCenterLanding && allLandingSnapshotsMatch && observedAirborne &&
					observedLand && observedRecovery && targetMovedFromLanding && observedCoalescing,
				"Late and coalesced HIGH_JUMP snapshots retain the Server landing through airborne landing and recovery while the target moves");
			tests.Require(
				CValtanResetlessNextChecks::Read_LatestBoss(fixture, room, completed) &&
					completed.strPatternId.empty() && completed.PatternLanding == PATTERN_LANDING_SNAPSHOT{} &&
					0u == completed.iPatternStartTick && nullptr != boss && 0u == boss->iPatternStartTick &&
					killedByLanding && recoveryStartTick == landStartTick + 96u &&
					room.m_iServerTick == recoveryStartTick + 12u &&
					CGameRoom::VALTAN_PATTERN_ID_TEST_PHASE::COMPLETED_HOLD == room.m_ValtanPatternIdTest.ePhase,
				"Lethal HIGH_JUMP completes its 3200 ms landing and 400 ms recovery then clears the replicated anchor");
		}

		fixture.Session->Request_Close();
	}

	for (const bool trash : {false, true})
	{
		const string counterWindow = trash ? "STEP_07" : "COUNTER_1";
		auto fixture = CValtanResetlessNextChecks::Make_ResetlessNextRoom(
			NEXT_OWNER_SESSION,
			NEXT_OWNER_PLAYER,
			tests,
			trash ? "VALTAN_TRASH" : "VALTAN_TRIPLE_COUNTER");
		CGameRoom& room = *fixture.Room;
		SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

		for (unsigned tick = 0u; tick < 900u && boss && counterWindow != boss->strPatternStageId; ++tick)
		{
			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();
		}

		const auto* catalog = room.m_GameplayCatalog.Resolve(room.m_GameplayCatalog.Get_ActiveRevision());
		const PLAYER_SKILL_DEFINITION* primaryQ = nullptr;
		const PLAYER_SKILL_DEFINITION* activeGuard = nullptr;
		bool primarySlotsMatch = nullptr != catalog;
		set<CHARACTER_CLASS_ID> primaryClasses;

		if (catalog)
		{
			for (const auto& contract : ServerGameplayContractDetail::QUICK_SKILLS)
			{
				const auto* skill = catalog->Find_Skill(contract.skillId);
				const string_view slot = contract.inputSlot;
				const bool primary = slot == "Q" || slot == "W" || slot == "E" || slot == "R";
				primarySlotsMatch = primarySlotsMatch && skill && Is_PrimaryCounterSkill(*skill) == primary;

				if (primary)
				{
					primaryClasses.insert(contract.characterClass);
				}

				if (skill && skill->eSkillKind == PLAYER_SKILL_KIND::COUNTER && skill->iCounterPower > 0u)
				{
					activeGuard = skill;
				}

				if (skill && slot == "Q" && skill->eCharacterClass == CHARACTER_CLASS_ID::LANCE_MASTER && !primaryQ)
				{
					primaryQ = skill;
				}
			}
		}

		tests.Require(
			primarySlotsMatch && primaryClasses.size() >= 6u,
			"Resolve every playable class Q W E R counter capability by catalog input slot");

		if (boss && catalog && primaryQ && counterWindow == boss->strPatternStageId)
		{
			const auto baseline = make_unique<SERVER_WORLD_ENTITY>(*boss);
			baseline->fYawDegrees = 0.f;
			SERVER_PLAYER source = room.m_Players.at(NEXT_OWNER_PLAYER);
			source.eStance = primaryQ->eRequiredStance;
			source.iCurrentResource = source.iMaximumResource = 1000u;

			for (unsigned direction = 0u; direction < 5u; ++direction)
			{
				vector<SERVER_WORLD_ENTITY> entities{*baseline};
				auto player = source;
				const float angle = static_cast<float>(direction) * 1.57079632679f;
				const float distance = direction == 4u ? 100.f : 2.f;
				player.fPositionX = baseline->fPositionX + std::sin(angle) * distance;
				player.fPositionZ = baseline->fPositionZ + std::cos(angle) * distance;
				C2S_USE_SKILL command{};
				command.iClientSequence = 1u;
				command.iSkillId = primaryQ->iSkillId;
				command.fAimX = baseline->fPositionX;
				command.fAimZ = baseline->fPositionZ;
				CPlayerSkillSystem skills;
				const bool started = skills.Try_Start(player, command, *catalog, room.m_iServerTick);
				vector<DAMAGE_EVENT> events;

				for (unsigned tick = 1u; tick <= 45u; ++tick)
				{
					skills.Update(
						player,
						entities,
						*catalog,
						nullptr,
						nullptr,
						1.f / 30.f,
						room.m_iServerTick + tick,
						events);
				}

				const auto counterCount = CValtanResetlessNextChecks::Count_Events(events.begin(), events.end());
				tests.Require(
					started && counterCount == (direction == 4u ? 0 : 1),
					"Real Q hits counter from front rear and either side while an out-of-range miss does not");
			}

			for (unsigned rejected = 0u; rejected < 6u; ++rejected)
			{
				auto candidate = make_unique<SERVER_WORLD_ENTITY>(*baseline);
				SERVER_PLAYER_TO_WORLD_HIT hit{};
				hit.iSourcePlayerId = source.iPlayerId;
				hit.iSkillId = primaryQ->iSkillId;
				hit.iRawDamage = 1u;
				hit.iCounterPower = 1u;
				hit.bCounterFromPrimarySlot = rejected != 0u;
				hit.iServerTick = room.m_iServerTick;
				hit.fSourceX = candidate->fPositionX;
				hit.fSourceZ = candidate->fPositionZ - 2.f;

				if (rejected == 1u)
				{
					candidate->strPatternId = "VALTAN_THREE";
				}

				if (rejected == 2u)
				{
					candidate->strPatternStageId = "FAIL_1";
				}

				if (rejected == 3u)
				{
					CBossCombatRuntime::Set_Flag(candidate->BossCombat, SERVER_BOSS_COMBAT_FLAG::COUNTERABLE, false);
				}

				if (rejected == 4u)
				{
					hit.fSourceX = numeric_limits<float>::quiet_NaN();
				}

				if (rejected == 5u)
				{
					if (trash)
					{
						candidate->fPatternCounterProxyRadiusM = numeric_limits<float>::quiet_NaN();
					}
					else
					{
						candidate->fPatternCounterProxyArcDegrees = 0.f;
					}
				}

				vector<DAMAGE_EVENT> events;
				(void)CServerCombatHitRuntime::Apply_PlayerToWorld(*candidate, hit, events);

				tests.Require(
					CValtanResetlessNextChecks::Has_Events(events.begin(), events.end()),
					"Rear counter rejects other keys patterns stages closed windows non-finite sources and invalid proxies");
			}

			for (const bool contact : {false, true})
			{
				CCombatObjectRuntime objects;
				auto transaction = objects.Begin_Transaction();
				auto pinnedSkill = *primaryQ;
				PLAYER_SKILL_PROJECTILE projectile{};
				projectile.eKind = PLAYER_PROJECTILE_KIND::FIXAREA;
				projectile.eOrigin = PLAYER_PROJECTILE_ORIGIN::CASTER;
				projectile.iLifeMs = 1000u;
				projectile.fRadius = 3.f;
				PLAYER_PROJECTILE_HIT shape{};
				shape.isContact = contact;
				shape.Hit.iAreaType = 1u;
				shape.Hit.fRange = 3.f;
				shape.Hit.fHeight = 3.f;
				shape.Hit.iRepeatCount = 1u;
				projectile.Hits.push_back(shape);
				source.fPositionX = baseline->fPositionX;
				source.fPositionZ = baseline->fPositionZ - 2.f;
				string status;
				const bool staged = objects.Stage_PlayerProjectile(
					transaction,
					source,
					pinnedSkill,
					projectile,
					0u,
					0u,
					1u,
					1u,
					0u,
					room.m_iServerTick,
					status);

				pinnedSkill.strInputSlot = "A";

				const bool committed = staged && objects.Commit(std::move(transaction));
				map<PLAYER_ID, SERVER_PLAYER> players{{source.iPlayerId, source}};
				vector<SERVER_WORLD_ENTITY> entities{*baseline};
				vector<DAMAGE_EVENT> events;
				objects.Update(players, entities, *catalog, 1.f / 30.f, room.m_iServerTick + 1u, events);

				tests.Require(
					committed && !Is_PrimaryCounterSkill(pinnedSkill) &&
						CValtanResetlessNextChecks::Count_Events2(events.begin(), events.end()) == 1,
					"Contact and timed player projectiles keep their spawn-pinned Q W E R rear-counter capability");
			}

			if (activeGuard)
			{
				for (const bool remote : {false, true})
				{
					auto guardBoss = make_unique<SERVER_WORLD_ENTITY>(*baseline);
					auto guardPlayer = source;
					guardPlayer.eStance = activeGuard->eRequiredStance;
					guardPlayer.fPositionX = guardBoss->fPositionX;
					guardPlayer.fPositionZ = guardBoss->fPositionZ - (remote ? 100.f : 2.f);
					C2S_USE_SKILL guardCommand{};
					guardCommand.iClientSequence = 1u;
					guardCommand.iSkillId = activeGuard->iSkillId;
					guardCommand.fAimX = guardBoss->fPositionX;
					guardCommand.fAimZ = guardBoss->fPositionZ;
					CPlayerSkillSystem guardSkills;
					const bool guardStarted =
						guardSkills.Try_Start(guardPlayer, guardCommand, *catalog, room.m_iServerTick);
					map<PLAYER_ID, SERVER_PLAYER> guardPlayers{{guardPlayer.iPlayerId, guardPlayer}};
					vector<DAMAGE_EVENT> guardEvents;
					const auto beforeHp = guardBoss->iCurrentHp;
					CValtanBrain guardBrain;
					guardBrain.Update(
						*guardBoss,
						guardPlayers,
						*catalog,
						room.m_ServerNavigation,
						1.f / 30.f,
						room.m_iServerTick + 1u,
						{},
						guardEvents);
					S2C_WORLD_SNAPSHOT eventSnapshot{};
					eventSnapshot.iServerTick = room.m_iServerTick + 1u;
					eventSnapshot.eWorldId = WORLD_ID::VALTAN_ARENA;
					eventSnapshot.ActiveGameplayRevision = room.m_GameplayCatalog.Get_ActiveRevision();
					PLAYER_SNAPSHOT eventPlayer{};
					eventPlayer.iNetEntityId = guardPlayer.iNetEntityId;
					eventPlayer.eCharacterClass = guardPlayer.eCharacterClass;
					eventSnapshot.Players.push_back(eventPlayer);
					eventSnapshot.DamageEvents = guardEvents;
					CPacketWriter eventWriter;
					const bool eventEncoded = Write_Message(eventWriter, eventSnapshot);

					const auto successCount =
						CValtanResetlessNextChecks::Count_GuardEvents(guardEvents.begin(), guardEvents.end());

					tests.Require(
						guardStarted && eventEncoded && beforeHp == guardBoss->iCurrentHp &&
							guardPlayers.at(guardPlayer.iPlayerId).iComboStage == (remote ? 1u : 2u) &&
							successCount == (remote ? 0 : 1),
						"Exact Trash and Triple windows admit a nearby rear active guard with blue success and reject a remote guard");
				}
			}

			room.m_Players.at(NEXT_OWNER_PLAYER) = source;
			C2S_USE_SKILL command{};
			command.iClientSequence = 1u;
			command.iSkillId = primaryQ->iSkillId;
			command.fAimX = boss->fPositionX;
			command.fAimZ = boss->fPositionZ;
			room.Handle_UseSkill(NEXT_OWNER_SESSION, command);
			bool blueCounterEvent = false;
			bool groggyFollowup = false;

			for (unsigned tick = 0u; tick < 75u && !groggyFollowup; ++tick)
			{
				room.Tick(1.f / 30.f);

				blueCounterEvent = blueCounterEvent || CValtanResetlessNextChecks::Has_TickDamageEvents3(
														   room.m_TickDamageEvents.begin(),
														   room.m_TickDamageEvents.end());
				boss = room.Find_TestBoss();
				groggyFollowup =
					boss && (trash ? boss->strPatternId == "VALTAN_TRASH" && boss->strPatternStageId == "GROGGY"
								   : boss->strPatternId == "VALTAN_GROGGY_FOLLOWUP");
			}

			tests.Require(
				blueCounterEvent && groggyFollowup,
				"A real room Q counter publishes blue success and selects the authored Trash or Triple groggy transition");
		}

		fixture.Session->Request_Close();
	}

	if (presentationOnly)
	{
		return;
	}

	{
		/* Boss Tool flows are Debug authoring programs, but every slot still runs
		   through the Product ordered-sequence brain. The test starts from slot two,
		   retries its stable cursor after a targetless IDLE wait, repeats the pattern
		   under the next stable slot ID, and verifies stop-after-current on a fresh run. */
		/* 큰 테스트 room 상태를 호출 stack에 쌓지 않도록 unique_ptr로 heap에 둔다. */
		auto roomStorage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
		CGameRoom& room = *roomStorage;
		constexpr SESSION_ID FLOW_SESSION = 4350u;
		constexpr PLAYER_ID FLOW_PLAYER = 90u;
		constexpr NET_ENTITY_ID FLOW_PLAYER_ENTITY = 920u;
		const bool activated = room.Is_Ready() && room.Activate_Encounter("boss.valtan.center");
		SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
		SERVER_PLAYER player{};
		player.iSessionId = FLOW_SESSION;
		player.iPlayerId = FLOW_PLAYER;
		player.iNetEntityId = FLOW_PLAYER_ENTITY;
		player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		player.iCurrentHp = 1u;
		player.iMaximumHp = 1000000000u;
		player.isCombatReady = false;
		room.m_Players.emplace(FLOW_PLAYER, player);
		room.m_PlayerIdBySessionId.emplace(FLOW_SESSION, FLOW_PLAYER);
		room.m_PlayerIdByEntityId.emplace(FLOW_PLAYER_ENTITY, FLOW_PLAYER);

		C2S_DEBUG_VALTAN_PATTERN_FLOW_START request{};
		request.iRequestSequence = 1u;
		request.ExpectedDefinitionRevision = room.m_GameplayCatalog.Get_ActiveRevision();
		request.strBossPlacementId = "boss.valtan.center";
		request.strFlowId = "flow.valtan.server-contract";
		request.strFlowRevision = string(64u, 'a');
		request.strStartSlotId = "flow.slot.000002";
		request.iInterStepPursuitMs = 1000u;
		request.Slots = {
			{"flow.slot.000001", "VALTAN_DASH_CHARGE"},
			{"flow.slot.000002", "VALTAN_WHIRLWIND"},
			{"flow.slot.000003", "VALTAN_WHIRLWIND"}};
		C2S_DEBUG_VALTAN_PATTERN_FLOW_START duplicateSlot = request;
		duplicateSlot.Slots[1].strSlotId = duplicateSlot.Slots[0].strSlotId;
		uint32_t roomFlowEpoch = 0u;
		GameplayDataRevision pinnedRevision{};
		string flowReason;
		const uint32_t patternSequenceBefore = nullptr == boss ? 0u : boss->iPatternSequence;
		const VALTAN_PATTERN_FLOW_RESULT duplicateSlotResult = room.Evaluate_ValtanPatternFlowStart(
			FLOW_SESSION,
			duplicateSlot,
			roomFlowEpoch,
			pinnedRevision,
			flowReason);

		boss = room.Find_TestBoss();

		const bool invalidWasTransactional =
			nullptr != boss && VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW == duplicateSlotResult &&
			patternSequenceBefore == boss->iPatternSequence && !room.Is_ValtanPatternFlowRunning();

		request.iRequestSequence = 2u;
		C2S_DEBUG_VALTAN_PATTERN_FLOW_START staleDefinition = request;
		staleDefinition.ExpectedDefinitionRevision.Bytes.front() ^= 0xffu;

		const uint32_t stalePatternSequenceBefore = nullptr == boss ? 0u : boss->iPatternSequence;
		const SERVER_PLAYER stalePlayerBefore = room.m_Players.at(FLOW_PLAYER);
		const VALTAN_PATTERN_FLOW_RESULT staleDefinitionResult = room.Evaluate_ValtanPatternFlowStart(
			FLOW_SESSION,
			staleDefinition,
			roomFlowEpoch,
			pinnedRevision,
			flowReason);
		const string staleDefinitionReason = flowReason;
		const VALTAN_PATTERN_FLOW_RESULT staleDefinitionRetry = room.Evaluate_ValtanPatternFlowStart(
			FLOW_SESSION,
			staleDefinition,
			roomFlowEpoch,
			pinnedRevision,
			flowReason);

		boss = room.Find_TestBoss();

		const bool staleDefinitionWasTransactional =
			nullptr != boss && VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_DEFINITION == staleDefinitionResult &&
			staleDefinitionResult == staleDefinitionRetry && staleDefinitionReason == flowReason &&
			0u == roomFlowEpoch && !pinnedRevision.Is_Valid() && stalePatternSequenceBefore == boss->iPatternSequence &&
			stalePlayerBefore.iCurrentHp == room.m_Players.at(FLOW_PLAYER).iCurrentHp &&
			stalePlayerBefore.isCombatReady == room.m_Players.at(FLOW_PLAYER).isCombatReady &&
			!room.Is_ValtanPatternFlowRunning();

		request.iRequestSequence = 3u;

		auto lifecycleSession = std::make_shared<CClientSession>(
			FLOW_SESSION,
			INVALID_SOCKET,
			CClientSession::FRAME_HANDLER{},
			CClientSession::CLOSED_HANDLER{});

		lifecycleSession->m_isSendRunning.store(true);
		room.m_Sessions.emplace(FLOW_SESSION, lifecycleSession);

		const VALTAN_PATTERN_FLOW_RESULT queued =
			room.Evaluate_ValtanPatternFlowStart(FLOW_SESSION, request, roomFlowEpoch, pinnedRevision, flowReason);

		boss = room.Find_TestBoss();

		const bool stagedSuffix =
			staleDefinitionWasTransactional && nullptr != boss && VALTAN_PATTERN_FLOW_RESULT::QUEUED == queued &&
			flowReason.empty() && 0u != roomFlowEpoch && pinnedRevision.Is_Valid() &&
			CGameRoom::VALTAN_PATTERN_FLOW_TEST_PHASE::PENDING == room.m_ValtanPatternFlowTest.ePhase &&
			1u == room.m_ValtanPatternFlowTest.iStartSlotIndex &&
			2u == room.m_ValtanPatternFlowTest.Sequence.PatternIds.size() &&
			vector<uint32_t>{1000u} == room.m_ValtanPatternFlowTest.Sequence.TransitionPursuitMs &&
			vector<uint32_t>{30u} == room.m_ValtanPatternFlowTest.Sequence.TransitionPursuitTicks &&
			"VALTAN_WHIRLWIND" == room.m_ValtanPatternFlowTest.Sequence.PatternIds[0] &&
			"VALTAN_WHIRLWIND" == room.m_ValtanPatternFlowTest.Sequence.PatternIds[1] &&
			room.m_Players.at(FLOW_PLAYER).iCurrentHp == room.m_Players.at(FLOW_PLAYER).iMaximumHp &&
			room.m_Players.at(FLOW_PLAYER).isCombatReady;
		uint32_t duplicateEpoch = 0u;
		GameplayDataRevision duplicateRevision{};
		string duplicateReason;
		const VALTAN_PATTERN_FLOW_RESULT duplicateStart = room.Evaluate_ValtanPatternFlowStart(
			FLOW_SESSION,
			request,
			duplicateEpoch,
			duplicateRevision,
			duplicateReason);
		const bool duplicateKeptOneProgram = VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED == duplicateStart &&
											 roomFlowEpoch == duplicateEpoch && pinnedRevision == duplicateRevision &&
											 room.Is_ValtanPatternFlowRunning();
		C2S_DEBUG_VALTAN_PATTERN_FLOW_START mismatchedDuplicate = request;
		mismatchedDuplicate.strFlowId = "flow.valtan.other-contract";
		uint32_t mismatchedEpoch = 123u;
		GameplayDataRevision mismatchedRevision = pinnedRevision;
		string mismatchedReason;
		const VALTAN_PATTERN_FLOW_RESULT mismatchedDuplicateResult = room.Evaluate_ValtanPatternFlowStart(
			FLOW_SESSION,
			mismatchedDuplicate,
			mismatchedEpoch,
			mismatchedRevision,
			mismatchedReason);
		const bool mismatchedDuplicateRejected =
			VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW == mismatchedDuplicateResult && 0u == mismatchedEpoch &&
			!mismatchedRevision.Is_Valid() && !mismatchedReason.empty() && room.Is_ValtanPatternFlowRunning();
		C2S_DEBUG_VALTAN_PATTERN_FLOW_START mismatchedFlowRevision = request;
		mismatchedFlowRevision.strFlowRevision = string(64u, 'b');
		mismatchedEpoch = 123u;
		mismatchedRevision = pinnedRevision;
		mismatchedReason.clear();

		const VALTAN_PATTERN_FLOW_RESULT mismatchedFlowRevisionResult = room.Evaluate_ValtanPatternFlowStart(
			FLOW_SESSION,
			mismatchedFlowRevision,
			mismatchedEpoch,
			mismatchedRevision,
			mismatchedReason);
		const bool mismatchedFlowRevisionRejected =
			VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW == mismatchedFlowRevisionResult && 0u == mismatchedEpoch &&
			!mismatchedRevision.Is_Valid() && !mismatchedReason.empty() && room.Is_ValtanPatternFlowRunning();
		C2S_DEBUG_VALTAN_PATTERN_FLOW_START mismatchedSuffix = request;
		mismatchedSuffix.strStartSlotId = mismatchedSuffix.Slots.front().strSlotId;
		mismatchedEpoch = 123u;
		mismatchedRevision = pinnedRevision;
		mismatchedReason.clear();

		const VALTAN_PATTERN_FLOW_RESULT mismatchedSuffixResult = room.Evaluate_ValtanPatternFlowStart(
			FLOW_SESSION,
			mismatchedSuffix,
			mismatchedEpoch,
			mismatchedRevision,
			mismatchedReason);
		const bool mismatchedSuffixRejected =
			VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW == mismatchedSuffixResult && 0u == mismatchedEpoch &&
			!mismatchedRevision.Is_Valid() && !mismatchedReason.empty() && room.Is_ValtanPatternFlowRunning();
		C2S_DEBUG_VALTAN_PATTERN_FLOW_START mismatchedSlotPayload = request;
		mismatchedSlotPayload.Slots.front().strPatternId = "VALTAN_WHIRLWIND";
		mismatchedEpoch = 123u;
		mismatchedRevision = pinnedRevision;
		mismatchedReason.clear();

		const VALTAN_PATTERN_FLOW_RESULT mismatchedSlotPayloadResult = room.Evaluate_ValtanPatternFlowStart(
			FLOW_SESSION,
			mismatchedSlotPayload,
			mismatchedEpoch,
			mismatchedRevision,
			mismatchedReason);
		const bool mismatchedSlotPayloadRejected =
			VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW == mismatchedSlotPayloadResult && 0u == mismatchedEpoch &&
			!mismatchedRevision.Is_Valid() && !mismatchedReason.empty() && room.Is_ValtanPatternFlowRunning();

		vector<string> observedStarts;
		uint32_t lastObservedPatternSequence = patternSequenceBefore;
		uint32_t firstObservedPatternSequence = 0u;
		bool injectedDeath = false;
		bool observedIdleWait = false;
		bool observedRetry = false;
		bool markedStateBetweenSlots = false;
		bool stateSurvivedIntoSecondSlot = false;

		for (uint32_t tick = 0u; tick < 900u && room.Is_ValtanPatternFlowRunning(); ++tick)
		{
			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();

			if (nullptr == boss)
			{
				break;
			}

			if (!boss->strPatternId.empty() && boss->iPatternSequence != lastObservedPatternSequence)
			{
				observedStarts.push_back(boss->strPatternId);
				lastObservedPatternSequence = boss->iPatternSequence;

				if (1u == observedStarts.size())
				{
					firstObservedPatternSequence = boss->iPatternSequence;
				}

				if (2u == observedStarts.size() && 0u == boss->iRotationStepIndex &&
					boss->iPatternSequence > firstObservedPatternSequence)
				{
					observedRetry = true;
				}

				if (1u == boss->iRotationStepIndex)
				{
					stateSurvivedIntoSecondSlot = boss->iCurrentHp == boss->iMaximumHp - 123u;
				}
			}

			if (!injectedDeath && 1u == observedStarts.size())
			{
				SERVER_PLAYER& livePlayer = room.m_Players.at(FLOW_PLAYER);
				livePlayer.iCurrentHp = 0u;
				livePlayer.eAction = PLAYER_ACTION_STATE::DEAD;
				livePlayer.isCombatReady = false;
				injectedDeath = true;
				continue;
			}

			if (injectedDeath && !observedIdleWait && boss->strPatternId.empty() &&
				SERVER_ENTITY_ACTION::IDLE == boss->eAction && !boss->bAutomaticPatternSequenceStepRunning &&
				!boss->bAutomaticPatternSequencePausedForRevive && !boss->bMechanicLedgerRequiresReset &&
				0u == boss->iRotationStepIndex &&
				CGameRoom::VALTAN_PATTERN_FLOW_TEST_PHASE::PENDING == room.m_ValtanPatternFlowTest.ePhase)
			{
				observedIdleWait = true;
				C2S_REVIVE_PLAYER revive{};
				revive.iClientSequence = 1u;
				room.Handle_RevivePlayer(FLOW_SESSION, revive);
				continue;
			}

			if (!markedStateBetweenSlots &&
				CGameRoom::VALTAN_PATTERN_FLOW_TEST_PHASE::PENDING == room.m_ValtanPatternFlowTest.ePhase &&
				1u == boss->iRotationStepIndex)
			{
				boss->iCurrentHp = boss->iMaximumHp - 123u;
				markedStateBetweenSlots = true;
			}
		}

		boss = room.Find_TestBoss();

		const vector<string> expectedStarts{"VALTAN_WHIRLWIND", "VALTAN_WHIRLWIND", "VALTAN_WHIRLWIND"};
		bool heldAfterNaturalCompletion =
			nullptr != boss && !room.Is_ValtanPatternFlowRunning() && boss->bAutomaticPatternSequenceTestOverride &&
			boss->bAutomaticPatternSequenceTestHold && boss->strPatternId.empty() && observedStarts == expectedStarts;
		const uint32_t completedPatternSequence = nullptr == boss ? 0u : boss->iPatternSequence;

		for (uint32_t tick = 0u; tick < 30u; ++tick)
		{
			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();
			heldAfterNaturalCompletion = heldAfterNaturalCompletion && nullptr != boss && boss->strPatternId.empty() &&
										 completedPatternSequence == boss->iPatternSequence;
		}

		vector<S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE> lifecycleMessages;

		for (const auto& outbound : lifecycleSession->m_OutboundFrames)
		{
			PACKET_HEADER header{};

			if (!Read_Packet_Header(outbound.Bytes, header) ||
				PACKET_TYPE::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE != header.ePacketType)
			{
				continue;
			}

			CPacketReader reader{span<const uint8_t>(
				outbound.Bytes.data() + PACKET_HEADER_BYTES,
				outbound.Bytes.size() - PACKET_HEADER_BYTES)};
			S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE decoded{};

			if (Read_Message(reader, decoded) && 0u == reader.Get_RemainingSize())
			{
				lifecycleMessages.push_back(std::move(decoded));
			}
		}

		const bool lifecycleCorrelated =
			!lifecycleMessages.empty() &&
			VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING == lifecycleMessages.front().eState &&
			VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::COMPLETED_HOLD == lifecycleMessages.back().eState &&
			lifecycleMessages.end() == std::ranges::find(
										   lifecycleMessages,
										   VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PAUSED_FOR_REVIVE,
										   &S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE::eState) &&
			2u <= static_cast<size_t>(std::ranges::count(
					  lifecycleMessages,
					  VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING,
					  &S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE::eState)) &&
			CValtanResetlessNextChecks::Check_LifecycleMessages4(
				roomFlowEpoch,
				pinnedRevision,
				request,
				lifecycleMessages.begin(),
				lifecycleMessages.end());

		request.iRequestSequence = 4u;
		request.strStartSlotId = request.Slots.front().strSlotId;
		uint32_t stopFlowEpoch = 0u;
		GameplayDataRevision stopPinnedRevision{};
		flowReason.clear();

		const VALTAN_PATTERN_FLOW_RESULT replayQueued =
			room.Evaluate_ValtanPatternFlowStart(FLOW_SESSION, request, stopFlowEpoch, stopPinnedRevision, flowReason);

		boss = room.Find_TestBoss();

		const uint32_t stopStartSequence = nullptr == boss ? 0u : boss->iPatternSequence;

		for (uint32_t tick = 0u; tick < 30u && room.Is_ValtanPatternFlowRunning(); ++tick)
		{
			room.Tick(1.f / 30.f);
			boss = room.Find_TestBoss();

			if (nullptr != boss && boss->bAutomaticPatternSequenceStepRunning)
			{
				break;
			}
		}

		const uint32_t stopRunningPatternSequence = nullptr == boss ? 0u : boss->iPatternSequence;
		C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT stop{};
		stop.iControlSequence = 1u;
		stop.strFlowId = request.strFlowId;
		stop.iRoomFlowEpoch = stopFlowEpoch;
		uint32_t reportedStopEpoch = 0u;
		GameplayDataRevision reportedStopRevision{};
		string stopReason;
		const VALTAN_PATTERN_FLOW_RESULT stopQueued = room.Evaluate_ValtanPatternFlowStopAfterCurrent(
			FLOW_SESSION,
			stop,
			reportedStopEpoch,
			reportedStopRevision,
			stopReason);
		uint32_t duplicateStopEpoch = 0u;
		GameplayDataRevision duplicateStopRevision{};
		string duplicateStopReason;
		const VALTAN_PATTERN_FLOW_RESULT duplicateStop = room.Evaluate_ValtanPatternFlowStopAfterCurrent(
			FLOW_SESSION,
			stop,
			duplicateStopEpoch,
			duplicateStopRevision,
			duplicateStopReason);
		C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT mismatchedStop = stop;
		mismatchedStop.strFlowId = "flow.valtan.other-contract";
		uint32_t mismatchedStopEpoch = 123u;
		GameplayDataRevision mismatchedStopRevision = reportedStopRevision;
		string mismatchedStopReason;
		const VALTAN_PATTERN_FLOW_RESULT mismatchedStopResult = room.Evaluate_ValtanPatternFlowStopAfterCurrent(
			FLOW_SESSION,
			mismatchedStop,
			mismatchedStopEpoch,
			mismatchedStopRevision,
			mismatchedStopReason);
		C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT
		mismatchedStopEpochRequest = stop;

		++mismatchedStopEpochRequest.iRoomFlowEpoch;
		uint32_t mismatchedStopEpochReported = 123u;
		GameplayDataRevision mismatchedStopEpochRevision = reportedStopRevision;
		string mismatchedStopEpochReason;
		const VALTAN_PATTERN_FLOW_RESULT mismatchedStopEpochResult = room.Evaluate_ValtanPatternFlowStopAfterCurrent(
			FLOW_SESSION,
			mismatchedStopEpochRequest,
			mismatchedStopEpochReported,
			mismatchedStopEpochRevision,
			mismatchedStopEpochReason);
		const bool stopDuplicateIdentityExact =
			VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED == duplicateStop && duplicateStopEpoch == reportedStopEpoch &&
			duplicateStopRevision == reportedStopRevision &&
			VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW == mismatchedStopResult && 0u == mismatchedStopEpoch &&
			!mismatchedStopRevision.Is_Valid() && !mismatchedStopReason.empty() &&
			VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW == mismatchedStopEpochResult &&
			0u == mismatchedStopEpochReported && !mismatchedStopEpochRevision.Is_Valid() &&
			!mismatchedStopEpochReason.empty();

		for (uint32_t tick = 0u; tick < 600u && room.Is_ValtanPatternFlowRunning(); ++tick)
		{
			room.Tick(1.f / 30.f);
		}

		boss = room.Find_TestBoss();

		const bool stoppedAfterOne =
			nullptr != boss && VALTAN_PATTERN_FLOW_RESULT::QUEUED == replayQueued &&
			VALTAN_PATTERN_FLOW_RESULT::QUEUED == stopQueued && stopReason.empty() &&
			stopFlowEpoch == reportedStopEpoch && stopPinnedRevision == reportedStopRevision &&
			!room.Is_ValtanPatternFlowRunning() && 0u != stopRunningPatternSequence &&
			stopRunningPatternSequence != stopStartSequence && boss->strPatternId.empty() &&
			!boss->PendingPatternFollowup.Is_Pending() && 1u == boss->iRotationStepIndex &&
			SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED == boss->PatternTerminalReceipt.eResult &&
			boss->PatternTerminalReceipt.iRootPatternSequence == stopRunningPatternSequence &&
			boss->PatternTerminalReceipt.iPatternSequence == boss->iPatternSequence &&
			boss->bAutomaticPatternSequenceTestHold;

		stop.iControlSequence = 2u;
		uint32_t staleEpoch = 0u;
		GameplayDataRevision staleRevision{};
		string staleReason;
		const VALTAN_PATTERN_FLOW_RESULT staleStop =
			room.Evaluate_ValtanPatternFlowStopAfterCurrent(FLOW_SESSION, stop, staleEpoch, staleRevision, staleReason);

		tests.Require(
			activated && invalidWasTransactional && stagedSuffix && duplicateKeptOneProgram &&
				mismatchedDuplicateRejected && mismatchedFlowRevisionRejected && mismatchedSuffixRejected &&
				mismatchedSlotPayloadRejected && observedIdleWait && observedRetry && markedStateBetweenSlots &&
				stateSurvivedIntoSecondSlot && heldAfterNaturalCompletion && lifecycleCorrelated,
			"Run a saved slot-two suffix through a targetless IDLE retry and duplicate ordered patterns with preserved between-slot state, terminal hold, and correlated lifecycle");
		tests.Require(
			stopDuplicateIdentityExact && stoppedAfterOne &&
				VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW == staleStop && !staleReason.empty(),
			"Stop a running Boss Tool flow after its current occurrence and reject a stale flow epoch without starting the next slot");
		lifecycleSession->Request_Close();
	}

	{
		/* 큰 테스트 room 상태를 호출 stack에 쌓지 않도록 unique_ptr로 heap에 둔다. */
		auto roomStorage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
		CGameRoom& room = *roomStorage;
		const bool activated = room.Activate_Encounter("boss.valtan.center");
		SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();
		constexpr uint32_t START_TICK = (numeric_limits<uint32_t>::max)() - 100u;
		constexpr uint32_t WRAPPED_BREAK_TICK = 375u;

		if (nullptr != boss)
		{
			boss->iPatternSequence = 1u;
			boss->strPatternId = "VALTAN_FOUR_PILLARS_105";
			boss->strPatternStageId = "RECOVERY";
		}

		room.m_bPillarTestCycleArmed = true;

		const bool staged = nullptr != boss && room.Apply_EncounterPropStageEntry(*boss, START_TICK);
		const bool scheduledAcrossWrap = staged && WRAPPED_BREAK_TICK == room.m_iPillarTestBreakTick;
		const bool keptBeforeWrap = room.Commit_DueEncounterProps((numeric_limits<uint32_t>::max)()) &&
									WRAPPED_BREAK_TICK == room.m_iPillarTestBreakTick;
		const bool keptBeforeDeadline =
			room.Commit_DueEncounterProps(WRAPPED_BREAK_TICK - 1u) && WRAPPED_BREAK_TICK == room.m_iPillarTestBreakTick;
		const bool committedAtDeadline =
			room.Commit_DueEncounterProps(WRAPPED_BREAK_TICK) && 0u == room.m_iPillarTestBreakTick;

		tests.Require(
			activated && scheduledAcrossWrap && keptBeforeWrap && keptBeforeDeadline && committedAtDeadline,
			"Pillar test deadline skips reserved zero and commits after tick wrap");
	}

	{
		/* Four pillars is retained as an explicit test; the automatic health
		flow no longer owns the historical 100-bar trigger. */
		/* 큰 테스트 room 상태를 호출 stack에 쌓지 않도록 unique_ptr로 heap에 둔다. */
		auto roomStorage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
		CGameRoom& room = *roomStorage;
		constexpr SESSION_ID SESSION = 4319u;
		constexpr PLAYER_ID PLAYER = 97u;
		constexpr uint32_t PILLAR_TRIGGER_BAR = 100u;
		constexpr uint32_t MAX_PILLAR_TICKS = 3000u;
		const bool activated = room.Activate_Encounter("boss.valtan.center");
		SERVER_WORLD_ENTITY* const spawnedBoss = room.Find_TestBoss();

		SERVER_PLAYER player{};
		player.iSessionId = SESSION;
		player.iPlayerId = PLAYER;
		player.iNetEntityId = 915u;
		player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		/* The boss kills an ordinary body long before the 100-bar mechanic
		comes round, and a dead player is filtered out of targeting, which
		parks the boss and strands the queue. The fixture keeps one body
		alive so the product selection path is what gets measured. */
		player.iCurrentHp = 100000000u;
		player.iMaximumHp = 100000000u;
		player.iCurrentResource = 100u;
		player.iMaximumResource = 100u;
		player.isCombatReady = true;
		player.strSpawnPlacementId = "player_1";

		if (nullptr != spawnedBoss)
		{
			player.fPositionX = spawnedBoss->fPositionX + 2.f;
			player.fPositionY = spawnedBoss->fPositionY;
			player.fPositionZ = spawnedBoss->fPositionZ;
		}

		room.m_Players.emplace(PLAYER, player);
		room.m_PlayerIdBySessionId.emplace(SESSION, PLAYER);

		/* Queue the retained stable test without admitting automatic HP gates. */
		if (nullptr != spawnedBoss)
		{
			spawnedBoss->bAutomaticPatternSequenceTestOverride = true;
			spawnedBoss->iCurrentHp = CValtanBrain::Resolve_HealthBarHp(*spawnedBoss, PILLAR_TRIGGER_BAR);
			spawnedBoss->iLastEvaluatedHealthBar = PILLAR_TRIGGER_BAR;
			spawnedBoss->bIntroPatternConsumed = true;
			spawnedBoss->bScriptedPatternPlayback = true;
			spawnedBoss->PendingPatternIds = {"VALTAN_FOUR_PILLARS_105"};
		}

		bool sawPillarPattern = false;
		bool sawRecoveryStage = false;
		bool raised = false;

		for (uint32_t tick = 0u; tick < MAX_PILLAR_TICKS && !raised; ++tick)
		{
			room.Tick(1.f / 30.f);

			/* Top the body back up so it never leaves the target set. */
			SERVER_PLAYER& live = room.m_Players.at(PLAYER);
			live.iCurrentHp = live.iMaximumHp;

			const SERVER_WORLD_ENTITY* const boss = room.Find_TestBoss();

			if (nullptr != boss && "VALTAN_FOUR_PILLARS_105" == boss->strPatternId)
			{
				sawPillarPattern = true;
				sawRecoveryStage = sawRecoveryStage || "RECOVERY" == boss->strPatternStageId;
			}

			const auto& slots = room.m_EncounterPropRuntime.Get_SlotStates();

			raised = 4u == slots.size() && CValtanResetlessNextChecks::Check_Slots(slots.begin(), slots.end());
		}

		tests.Require(
			activated && nullptr != spawnedBoss && sawPillarPattern && sawRecoveryStage && raised,
			"Raise the four stele through an explicit four-pillar test and the product tick loop");
	}
	{
		/* The 100-bar cinematic is still Server movement even while the Client
		camera looks away. Drive the product room path so clip root motion cannot
		quietly add a second planar step after the leap arc has written its pose. */
		/* 큰 테스트 room 상태를 호출 stack에 쌓지 않도록 unique_ptr로 heap에 둔다. */
		auto roomStorage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
		CGameRoom& room = *roomStorage;
		constexpr SESSION_ID SESSION = 4320u;
		constexpr PLAYER_ID PLAYER = 197u;
		constexpr uint32_t MAX_CINEMATIC_TICKS = 450u;
		const bool activated = room.Is_Ready() && room.Activate_Encounter("boss.valtan.center");
		SERVER_WORLD_ENTITY* boss = room.Find_TestBoss();

		SERVER_PLAYER player{};
		player.iSessionId = SESSION;
		player.iPlayerId = PLAYER;
		player.iNetEntityId = 1915u;
		player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		player.iCurrentHp = 100000000u;
		player.iMaximumHp = 100000000u;
		player.iCurrentResource = 100u;
		player.iMaximumResource = 100u;
		player.isCombatReady = true;
		player.strSpawnPlacementId = "player_1";

		const float originX = nullptr == boss ? 0.f : boss->fPositionX;
		const float originY = nullptr == boss ? 0.f : boss->fPositionY;
		const float originZ = nullptr == boss ? 0.f : boss->fPositionZ;
		player.fPositionX = originX + 2.f;
		player.fPositionY = originY;
		player.fPositionZ = originZ;

		const float lockedLandingX = player.fPositionX;
		const float lockedLandingY = player.fPositionY;
		const float lockedLandingZ = player.fPositionZ;
		room.m_Players.emplace(PLAYER, player);
		room.m_PlayerIdBySessionId.emplace(SESSION, PLAYER);

		const BOSS_PATTERN_DEFINITION* cinematicPattern = nullptr;

		if (const vector<BOSS_PATTERN_DEFINITION>* patterns =
				room.m_GameplayCatalog.Find_BossPatterns("ENCOUNTER_VALTAN"))
		{
			auto found = patterns->begin();

			for (; found != patterns->end(); ++found)
			{
				const BOSS_PATTERN_DEFINITION& candidate = *found;

				if ("VALTAN_FOUR_PILLARS_105" == candidate.strPatternId)
				{
					break;
				}
			}

			if (patterns->end() != found)
			{
				cinematicPattern = &(*found);
			}
		}

		const bool authoredTimeline =
			nullptr != cinematicPattern && BOSS_PATTERN_SELECTION::TEST_ONLY == cinematicPattern->eSelection &&
			0u == cinematicPattern->iTriggerHealthBar &&
			BOSS_PATTERN_MOTION_KIND::LEAP_TO_TARGET == cinematicPattern->Motion.eKind &&
			"anchor.valtan.four-pillars-105.landing" == cinematicPattern->Motion.strAnchorId &&
			std::abs(cinematicPattern->Motion.fApexHeight - 46.f) < 0.001f && 4u == cinematicPattern->Stages.size() &&
			1933u == cinematicPattern->Stages[0].iDurationMs && 5500u == cinematicPattern->Stages[1].iDurationMs &&
			3200u == cinematicPattern->Stages[2].iDurationMs && 230u == cinematicPattern->Stages[2].iHitDelayMs &&
			1300u == cinematicPattern->Stages[3].iDurationMs;

		if (nullptr != boss)
		{
			boss->bIntroPatternConsumed = true;
			boss->bAutomaticPatternSequenceTestOverride = true;
			boss->iLastEvaluatedHealthBar = 100u;
			boss->iCurrentHp = CValtanBrain::Resolve_HealthBarHp(*boss, 100u);
			boss->bScriptedPatternPlayback = true;
			boss->PendingPatternIds = {"VALTAN_FOUR_PILLARS_105"};
		}

		room.Tick(1.f / 30.f);
		boss = room.Find_TestBoss();

		const bool lockedAtStart = nullptr != boss && "VALTAN_FOUR_PILLARS_105" == boss->strPatternId &&
								   "TAKEOFF" == boss->strPatternStageId &&
								   player.iNetEntityId == boss->iPatternTargetEntityId &&
								   std::abs(boss->fLeapLandingX - lockedLandingX) < 0.001f &&
								   std::abs(boss->fLeapLandingY - lockedLandingY) < 0.001f &&
								   std::abs(boss->fLeapLandingZ - lockedLandingZ) < 0.001f;

		/* Moving the player after the lock must not move the landing snapshot. */
		SERVER_PLAYER& moved = room.m_Players.at(PLAYER);
		moved.fPositionX = originX - 2.f;
		moved.fPositionZ = originZ;

		bool stayedVertical = true;
		bool sawLift = false;
		bool sawTravel = false;
		bool sawDescent = false;
		bool landedExactly = false;
		bool sawRecovery = false;
		bool raised = false;
		float peakY = originY;

		for (uint32_t tick = 0u; tick < MAX_CINEMATIC_TICKS && !raised; ++tick)
		{
			room.Tick(1.f / 30.f);
			SERVER_PLAYER& live = room.m_Players.at(PLAYER);
			live.iCurrentHp = live.iMaximumHp;
			boss = room.Find_TestBoss();

			if (nullptr == boss || "VALTAN_FOUR_PILLARS_105" != boss->strPatternId)
			{
				continue;
			}

			peakY = (std::max)(peakY, boss->fPositionY);

			if ("TAKEOFF" == boss->strPatternStageId)
			{
				stayedVertical = stayedVertical && std::abs(boss->fPositionX - originX) < 0.001f &&
								 std::abs(boss->fPositionZ - originZ) < 0.001f;
				sawLift = sawLift || boss->fPositionY > originY + 5.f;
			}
			else if ("YELLOW_ZONE" == boss->strPatternStageId)
			{
				const float travelX = boss->fPositionX - originX;
				const float travelZ = boss->fPositionZ - originZ;
				sawTravel = sawTravel || travelX * travelX + travelZ * travelZ > 0.25f;
				sawDescent = sawDescent || boss->fPositionY < peakY - 5.f;
			}
			else if ("TARGET_CONE" == boss->strPatternStageId)
			{
				landedExactly = landedExactly || (std::abs(boss->fPositionX - lockedLandingX) < 0.001f &&
												  std::abs(boss->fPositionY - lockedLandingY) < 0.001f &&
												  std::abs(boss->fPositionZ - lockedLandingZ) < 0.001f &&
												  player.iNetEntityId == boss->iPatternTargetEntityId);
			}
			else if ("RECOVERY" == boss->strPatternStageId)
			{
				sawRecovery = true;
			}

			const auto& slots = room.m_EncounterPropRuntime.Get_SlotStates();

			raised = 4u == slots.size() && CValtanResetlessNextChecks::Check_Slots2(slots.begin(), slots.end());
		}

		tests.Require(
			activated && authoredTimeline && lockedAtStart && stayedVertical && sawLift && peakY > originY + 44.f &&
				sawTravel && sawDescent && landedExactly && sawRecovery && raised,
			"Run the retained four-pillar cutscene as a vertical leap, locked-target landing and four-stele recovery on the product room path");
	}

#endif
}

NS_END
