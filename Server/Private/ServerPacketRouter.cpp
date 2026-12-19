#include "ServerApp.h"
#include "Server_Defines.h"
#include "Network/PacketReader.h"

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)
enum class ROOM_DECODE_FAILURE
{
	NAMED,
	SESSION_CLOSE
};

// 완전히 읽힌 메시지만 룸 명령에 담는다. 남은 바이트도 기존 프로토콜 오류다.
// On_SessionFrame이 등록표의 Decode 포인터를 호출한다. reader에 한 메시지를 온전히 읽고 남는 바이트가 없어야 command가 메시지를 소유한다.
template <typename Message> static bool Decode_RoomMessage(Shared::CPacketReader& reader, ROOM_COMMAND& command)
{
	Message message{};

	// 판단 1. 방 명령은 한 프레임에 메시지 하나를 받는다. 필드 해석이 실패하거나 읽고 남은 바이트가 있으면 그 메시지를 명령에 담지 않는다.
	if (!Shared::Read_Message(reader, message) || reader.Get_RemainingSize() != 0u)
	{
		return false;
	}

	command.Set_Message(std::move(message));

	return true;
}

// Drain_TickCommands가 등록표로 선택한 핸들러를 room에 호출한다. 연결에서 얻은 세션 ID와 큐가 소유하는 형식화된 메시지를 넘긴다.
template <typename Message, auto Handler> static void Apply_RoomMessage(CGameRoom& room, const ROOM_COMMAND& command)
{
	(room.*Handler)(command.iSessionId, command.Get_Message<Message>());
}

// Get_Table의 정적 배열을 두 span으로 차용한다. 수신 시 wire 패킷 번호로 찾고, 방 틱에서는 내부 명령 순번으로 같은 행의 핸들러를 찾는다.
// 사용처 · ROOM_PACKET_ROUTE::Get_Table
struct ROOM_PACKET_ROUTE::TABLE
{
	span<const ROOM_PACKET_ROUTE> ByCommand;
	span<const ROOM_PACKET_ROUTE* const> ByPacket;
};

static constexpr size_t Count_PacketSlots(const auto& rows)
{
	size_t count = 0;

	// 판단 1. 패킷 번호가 연속이라는 보장이 없으므로 가장 큰 번호까지 직접 조회할 수 있는 배열 길이를 구한다.
	for (const auto& row : rows)
	{
		count = (std::max)(count, static_cast<size_t>(row.ePacketType) + 1u);
	}

	return count;
}

template <size_t Count> static constexpr auto Build_PacketIndex(const auto& rows)
{
	array<const ROOM_PACKET_ROUTE*, Count> lookup{};

	// 판단 1. 송신 측이 사용한 패킷 번호에 해당 행의 주소를 둔다. 등록하지 않은 번호의 자리는 초기값인 빈 포인터로 남긴다.
	for (const auto& row : rows)
	{
		lookup[static_cast<size_t>(row.ePacketType)] = &row;
	}

	return lookup;
}

static constexpr bool Has_UniquePacketIds(const auto& rows, const auto& lookup)
{
	// 판단 1. 등록한 행을 모두 역조회해 각 번호가 원래 행으로 돌아오는지 확인한다.
	for (const auto& row : rows)
	{
		// 판단 1-1. 같은 번호를 나중 행이 덮었으면 앞선 행을 다시 찾을 수 없다. 이 표로 라우팅을 시작하지 못하도록 중복을 보고한다.
		if (lookup[static_cast<size_t>(row.ePacketType)] != &row)
		{
			return false;
		}
	}

	return true;
}

// 등록 시점에 두 조회표를 만든다. wire 번호는 사이가 비어 있고, 내부 enum은 연속이므로 각각 인덱스를 둔다.
// 호출 · ROOM_PACKET_ROUTE::Find_Packet, ROOM_PACKET_ROUTE::Get_Command
const ROOM_PACKET_ROUTE::TABLE& ROOM_PACKET_ROUTE::Get_Table()
{
#define LOSTARK_ROOM_ROUTE(Kind, Message, Handler, Error)                                                              \
	ROOM_PACKET_ROUTE{                                                                                                 \
		Shared::PACKET_TYPE::Message,                                                                                  \
		ROOM_DECODE_FAILURE::Error == ROOM_DECODE_FAILURE::NAMED ? #Message : nullptr,                                 \
		&Decode_RoomMessage<Shared::Message>,                                                                          \
		&Apply_RoomMessage<Shared::Message, &CGameRoom::Handler>},
	static constexpr array rows{LOSTARK_FOR_EACH_ROOM_PACKET(LOSTARK_ROOM_ROUTE)};
#undef LOSTARK_ROOM_ROUTE
	static constexpr auto byPacket = Build_PacketIndex<Count_PacketSlots(rows)>(rows);
	static_assert(Has_UniquePacketIds(rows, byPacket), "Room packet IDs must be unique");
	static constexpr TABLE table{rows, byPacket};

	return table;
}

// 호출 · CServerApp::On_SessionFrame
const ROOM_PACKET_ROUTE* ROOM_PACKET_ROUTE::Find_Packet(const Shared::PACKET_TYPE type)
{
	const auto routes = Get_Table().ByPacket;
	const auto index = static_cast<size_t>(type);

	// 판단 1. 패킷 종류가 라우팅 표의 인덱스 범위를 벗어나면 해당 항목을 읽을 수 없다. 등록되지 않은 종류에 대한 기본 결과를 돌려준다.
	return index < routes.size() ? routes[index] : nullptr;
}

// Drain_TickCommands가 등록·입장·퇴장을 처리한 뒤 일반 명령에만 호출한다.
// 호출 · CGameRoom::Drain_TickCommands(GameRoom.cpp)
const ROOM_PACKET_ROUTE& ROOM_PACKET_ROUTE::Get_Command(const ROOM_COMMAND_TYPE type)
{
	const auto first = static_cast<size_t>(ROOM_COMMAND_TYPE::ENTER_WORLD) + 1u;

	return Get_Table().ByCommand[static_cast<size_t>(type) - first];
}

// 세션 수신 콜백이 프레임을 typed 입력으로 검증해 배정 룸 또는 서버 제어 큐로 넘긴다.
// 저장 중 미룬 입장은 룸 worker도 이 경로로 재처리한다. command의 sessionId는 payload 대신 인자로 정한다.
// 게임플레이 변경은 룸 worker가 맡고 잘못된 payload·남는 바이트·허용되지 않은 패킷은 세션 종료를 요청한다.
// ServerApp.cpp의 Run이 세션 수신 콜백으로 등록하고, 생성자가 보류 입장 재처리에도 연결한다. frame은 이번 호출 동안만 차용한다.
// 검사 호출 · CServerGameplayContractRunner::Run_RevisionProtocol(ServerGameplayContractTests_RevisionProtocol.cpp), CServerGameplayContractRunner::Run_NumericBalanceProtocol(ServerGameplayContractTests_RevisionProtocol.cpp)
void CServerApp::On_SessionFrame(const SESSION_ID sessionId, const LostArk::Shared::PACKET_FRAME& frame)
{
	CPacketReader reader{frame.Payload};

	// 판단 1. 데이터 세대 관리자가 소비한 제어 프레임은 방 명령표로 다시 넘기지 않는다.
	if (m_GameData.Handle_ControlFrame(sessionId, frame.ePacketType, reader))
	{
		return;
	}

	// 판단 2. 입장은 protocol/world prefix를 먼저 검사해 잘못된 접속 이유를 구체적으로 남긴다.
	// 전체 메시지와 남는 바이트 검사를 마친 뒤 목적 룸과 세션 바인딩을 준비한다.
	if (frame.ePacketType == PACKET_TYPE::C2S_ENTER_WORLD)
	{
		CPacketReader entryPrefixReader{frame.Payload};

		uint16_t receivedProtocolVersion = 0u;
		uint16_t receivedWorldId = 0u;

		// 판단 2-1. 버전과 월드 번호를 읽을 길이조차 없으면 어느 호환성을 검사할지 정할 수 없다. 잘린 접두부를 세션 종료 사유로 남긴다.
		if (!entryPrefixReader.Read_U16(receivedProtocolVersion) || !entryPrefixReader.Read_U16(receivedWorldId))
		{
			m_SessionManager.Request_SessionClose(
				sessionId,
				SESSION_DIAGNOSTIC_REASON::SERVER_CLIENT_MESSAGE_DECODE_FAILED,
				WSAEMSGSIZE,
				"C2S_ENTER_WORLD is truncated before protocol/world prefix");
			return;
		}

		// 판단 2-2. 프로토콜 버전이 다르면 뒤 필드의 배치를 신뢰할 수 없다. 수신 버전과 기대 버전을 기록하고 입장 처리를 멈춘다.
		if (receivedProtocolVersion != NETWORK_PROTOCOL_VERSION)
		{
			const string context =
				"C2S_ENTER_WORLD protocol mismatch: expected=" + std::to_string(NETWORK_PROTOCOL_VERSION) +
				", received=" + std::to_string(receivedProtocolVersion);

			m_SessionManager.Request_SessionClose(
				sessionId,
				SESSION_DIAGNOSTIC_REASON::SERVER_CLIENT_MESSAGE_DECODE_FAILED,
				WSAEPROTONOSUPPORT,
				context);
			return;
		}

		// 판단 2-3. 이 서버가 모르는 월드 번호면 배정할 방이 없다. 원래 번호를 남겨 버전 불일치와 구별한다.
		if (!Is_Known_World_Id(static_cast<WORLD_ID>(receivedWorldId)))
		{
			const string context = "C2S_ENTER_WORLD contains unknown world id=" + std::to_string(receivedWorldId);

			m_SessionManager.Request_SessionClose(
				sessionId,
				SESSION_DIAGNOSTIC_REASON::SERVER_CLIENT_MESSAGE_DECODE_FAILED,
				WSAEINVAL,
				context);
			return;
		}

		C2S_ENTER_WORLD enterWorld{};

		// 판단 2-4. 접두부 검사를 통과한 프레임도 입장 본문 전체를 정확히 소비해야 한다. 누락이나 잉여 바이트가 있으면 방 배정 전에 종료를 요청한다.
		if (!Read_Message(reader, enterWorld) || 0u != reader.Get_RemainingSize())
		{
			m_SessionManager.Request_SessionClose(
				sessionId,
				SESSION_DIAGNOSTIC_REASON::SERVER_CLIENT_MESSAGE_DECODE_FAILED,
				WSAEPROTONOSUPPORT,
				"C2S_ENTER_WORLD decode or trailing-byte validation failed");
			return;
		}

		m_GameData.Admit_WorldEntry(m_Rooms, sessionId, frame, std::move(enterWorld));
		return;
	}

	// 인벤토리·장비·캐릭터 복원 입력은 각 메시지의 필드 계약을 해석해 룸 명령으로 전달한다.

	// 일반 명령은 같은 행의 Shared reader로 읽고, 실패 시에는 그 명령에 지정된 기존 종료 사유를 사용한다.
	const auto* route = ROOM_PACKET_ROUTE::Find_Packet(frame.ePacketType);

	// 판단 3. 클라이언트 명령표에 없는 패킷 번호는 방 핸들러를 선택할 수 없으므로 지원하지 않는 명령으로 종료한다.
	if (!route)
	{
		m_SessionManager.Request_SessionClose(
			sessionId,
			SESSION_DIAGNOSTIC_REASON::SERVER_UNKNOWN_PACKET,
			WSAEPROTONOSUPPORT,
			"packet type is not a supported Client command");
		return;
	}

	ROOM_COMMAND command{};
	command.iSessionId = sessionId;

	// 판단 4. 메시지별 해석기가 실패하면 일부만 읽은 명령을 방 큐에 넣지 않는다.
	if (!route->Decode(reader, command))
	{
		// 판단 4-1. 등록 행에 진단용 패킷 이름이 있으면 잘못된 본문의 종류까지 기록한다. 이름이 없는 행은 기본 세션 종료 요청을 사용한다.
		if (route->pMalformedPacketName)
		{
			m_SessionManager.Close_MalformedPayload(sessionId, route->pMalformedPacketName);
		}
		else
		{
			m_SessionManager.Request_SessionClose(sessionId);
		}

		return;
	}

	string enqueueContext;

	// 룸 큐의 거부 원인을 세션 진단으로 분류한다. 신뢰성 입력 용량 초과·룸 실패·
	// 바인딩 누락을 같은 오류로 뭉개지 않아 종료 로그에서 실제 경계를 찾을 수 있다.
	const ROOM_COMMAND_ENQUEUE_RESULT enqueueResult =
		m_SessionManager.Enqueue_AssignedCommand(sessionId, std::move(command), enqueueContext);

	// 판단 5. 큐에 접수되었거나 세션 정리가 이미 예약되어 있으면 종료 요청을 추가하지 않는다.
	if (Is_AcceptedRoomCommandEnqueueResult(enqueueResult) ||
		ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_PENDING_CLEANUP == enqueueResult)
	{
		return;
	}

	// 판단 6. 신뢰성 명령 큐가 한도에 도달하면 입력을 누락한 채 연결을 유지할 수 없다. 큐 상태를 담아 넘침으로 종료한다.
	if (ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_RELIABLE_CAPACITY == enqueueResult)
	{
		m_SessionManager.Request_SessionClose(
			sessionId,
			SESSION_DIAGNOSTIC_REASON::SERVER_ROOM_INGRESS_OVERFLOW,
			WSAENOBUFS,
			"assigned room reliable ingress reached its hard bound; " + enqueueContext);
		return;
	}

	// 판단 7. 방 실행이 멈춰 명령을 받을 수 없으면 큐 용량 부족과 구별되는 방 런타임 오류를 세션에 남긴다.
	if (ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_ROOM_NOT_READY == enqueueResult)
	{
		m_SessionManager.Request_SessionClose(
			sessionId,
			SESSION_DIAGNOSTIC_REASON::SERVER_ROOM_RUNTIME_FAILED,
			WSAESHUTDOWN,
			"assigned room stopped after a runtime failure; " + enqueueContext);
		return;
	}

	m_SessionManager.Request_SessionClose(
		sessionId,
		ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_INVALID_COMMAND == enqueueResult
			? SESSION_DIAGNOSTIC_REASON::SERVER_CLIENT_COMMAND_VALIDATION_FAILED
			: SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED,
		ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_BINDING_MISSING == enqueueResult ? WSAENOTCONN : WSAESHUTDOWN,
		"assigned room command admission failed; " + enqueueContext);
}

// 세션 종료 콜백에서 배정 룸에 LEAVE를 넣고 바인딩을 제거한 뒤 진단 값을 기록한다.
// 현재 세션 worker에서 호출될 수 있으므로 여기서 join하지 않고 닫힌 ID를 룸 worker의 회수 큐로 넘긴다.
// 게임플레이 퇴장 처리와 세션 thread 수명 정리는 서로 다른 큐에서 마무리된다.
// 검사 호출 · CServerGameplayContractRunner::Run_SessionTransport(ServerGameplayContractTests_SessionTransport.cpp)
void CServerApp::On_SessionClosed(const SESSION_ID sessionId)
{
	m_SessionManager.Handle_SessionClosed(sessionId);
	m_GameData.Notify_SessionClosed(sessionId);
}

NS_END
