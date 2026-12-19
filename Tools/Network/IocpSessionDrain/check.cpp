#include "ClientSession.h"
#include "../../Build/Tool_Defines.h"

NS_BEGIN(LostArk::Server)

using LostArk::Shared::Build_Packet_Frame;
using LostArk::Shared::PACKET_FRAME;
using LostArk::Shared::PACKET_TYPE;

static constexpr unsigned LARGE_FRAME_COUNT = 32;
static constexpr size_t LARGE_PAYLOAD_BYTES = 60000;
static constexpr size_t EXPECTED_FRAME_COUNT = LARGE_FRAME_COUNT + 1 + 2;

// 완료 워커가 종료 횟수를 갱신하고 시험 스레드가 읽는다. 마지막 콜백까지 main이 객체를 보유한다.
struct SESSION_EVENTS final : ISessionEvents
{
	void On_Frame(SESSION_ID, const PACKET_FRAME&) override
	{
		// 이 시험의 상대 소켓은 서버로 패킷을 보내지 않는다.
	}

	void On_Closed(SESSION_ID) override
	{
		++closedCount;
	}
	std::atomic_uint closedCount{0};
};

static void Require(bool passed, string_view condition)
{
	if (!passed)
	{
		cerr << "FAIL " << condition << '\n';
		std::exit(EXIT_FAILURE);
	}
}

// WinSock이 실패한 직후에만 오류 번호를 읽는다. 바이트 비교 실패에 이전 소켓 오류가 섞이지 않는다.
static void Require_SocketSuccess(bool succeeded, string_view operation)
{
	if (!succeeded)
	{
		const int error = WSAGetLastError();
		cerr << "FAIL " << operation << " WSA=" << error << '\n';
		std::exit(EXIT_FAILURE);
	}
}

// listener에 0번 포트를 요청한 뒤 실제 주소를 읽어 peer가 연결하게 한다.
// accept된 소켓은 제품 세션으로 넘기고 peer 소켓은 main이 받아 시험 종료 때 닫는다.
static SOCKET Connect_LoopbackPeer(SOCKET& peerSocket)
{
	const SOCKET listener = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED);

	Require_SocketSuccess(listener != INVALID_SOCKET, "WSASocketW listener");

	sockaddr_in endpoint{};
	endpoint.sin_family = AF_INET;
	endpoint.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	Require_SocketSuccess(
		::bind(listener, reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)) == 0,
		"bind");
	Require_SocketSuccess(::listen(listener, 4) == 0, "listen");

	int endpointLength = sizeof(endpoint);

	Require_SocketSuccess(
		::getsockname(listener, reinterpret_cast<sockaddr*>(&endpoint), &endpointLength) == 0,
		"getsockname");
	peerSocket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	Require_SocketSuccess(peerSocket != INVALID_SOCKET, "socket peer");
	Require_SocketSuccess(
		::connect(peerSocket, reinterpret_cast<const sockaddr*>(&endpoint), endpointLength) == 0,
		"connect");

	const SOCKET sessionSocket = ::accept(listener, nullptr, nullptr);

	Require_SocketSuccess(sessionSocket != INVALID_SOCKET, "accept");
	Require_SocketSuccess(::closesocket(listener) == 0, "close listener");

	// 상대가 읽기 전까지 대용량 프레임이 송신 FIFO에 쌓여야 스냅샷 교체를 검사할 수 있다.
	const int sendBufferBytes = 4096;

	Require_SocketSuccess(
		::setsockopt(
			sessionSocket,
			SOL_SOCKET,
			SO_SNDBUF,
			reinterpret_cast<const char*>(&sendBufferBytes),
			sizeof(sendBufferBytes)) == 0,
		"setsockopt SO_SNDBUF");

	// 정상 배출 시험 중 EOF가 도착하지 않는 경우 블로킹 recv가 실패로 돌아올 기한이다.
	const DWORD receiveTimeoutMilliseconds = 5000;

	Require_SocketSuccess(
		::setsockopt(
			peerSocket,
			SOL_SOCKET,
			SO_RCVTIMEO,
			reinterpret_cast<const char*>(&receiveTimeoutMilliseconds),
			sizeof(receiveTimeoutMilliseconds)) == 0,
		"setsockopt SO_RCVTIMEO");

	return sessionSocket;
}

// 제품 코덱으로 헤더까지 인코딩해 상대가 받아야 할 TCP 바이트열을 구성한다.
static void Append_ExpectedFrame(
	vector<uint8_t>& expected, PACKET_TYPE packetType, span<const uint8_t> payload)
{
	vector<uint8_t> frame;

	Require(Build_Packet_Frame(packetType, payload, frame), "encode expected frame");
	expected.insert(expected.end(), frame.begin(), frame.end());
}

static vector<uint8_t> Queue_TestFrames(const shared_ptr<CClientSession>& session)
{
	vector<uint8_t> expected;
	vector<uint8_t> payload(LARGE_PAYLOAD_BYTES, 0x5e);

	// 판단 1. 맨 앞 바이트에 순번을 심어 두면 같은 길이의 프레임 순서가 뒤바뀐 경우도 잡을 수 있다.
	for (unsigned index = 0; index < LARGE_FRAME_COUNT; ++index)
	{
		payload.front() = static_cast<uint8_t>(index);
		Require(session->Send_Frame(PACKET_TYPE::S2C_ENTER_ACCEPTED, payload), "queue large frame");
		Append_ExpectedFrame(expected, PACKET_TYPE::S2C_ENTER_ACCEPTED, payload);
	}

	// 아직 송신되지 않은 첫 스냅샷을 같은 종류의 최신 스냅샷이 교체해야 한다.
	array<uint8_t, 1> snapshot{2};

	Require(session->Send_Frame(PACKET_TYPE::S2C_WORLD_SNAPSHOT, snapshot), "queue first snapshot");
	snapshot.front() = 3;
	Require(session->Send_Frame(PACKET_TYPE::S2C_WORLD_SNAPSHOT, snapshot), "queue latest snapshot");
	Require(session->Get_OutboundMetrics().iSnapshotCoalescedFrameCount == 1, "replace queued snapshot");
	Append_ExpectedFrame(expected, PACKET_TYPE::S2C_WORLD_SNAPSHOT, snapshot);

	// 한 트랜잭션으로 추가한 두 프레임은 최신 스냅샷 뒤에 등록 순서대로 도착해야 한다.
	CLIENT_SESSION_RELIABLE_BATCH batch;
	batch.pSession = session;
	batch.Frames.push_back({PACKET_TYPE::S2C_ENTER_ACCEPTED, {6}});
	batch.Frames.push_back({PACKET_TYPE::S2C_ENTER_ACCEPTED, {9}});
	CClientSession::RELIABLE_BATCH_TRANSACTION transaction;
	string prepareStatus;
	const bool prepared = transaction.Prepare({batch}, prepareStatus);

	Require(prepared, "prepare reliable batch " + prepareStatus);
	transaction.Commit();

	for (const PACKET_FRAME& frame : batch.Frames)
	{
		Append_ExpectedFrame(expected, frame.ePacketType, frame.Payload);
	}

	return expected;
}

// TCP 수신 한 번과 게임 프레임 한 개의 경계는 다를 수 있다. EOF까지 모은 뒤 전체 순서를 비교한다.
static void Verify_PeerReceived(SOCKET peerSocket, const vector<uint8_t>& expected)
{
	vector<uint8_t> received;
	array<uint8_t, 32768> buffer;

	for (;;)
	{
		const int bytesRead =
			::recv(peerSocket, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0);

		Require_SocketSuccess(bytesRead != SOCKET_ERROR, "recv");

		// 판단 1. 상대 소켓의 recv가 0을 돌려주면 송신 종료까지 도달했다. 그전까지 받은 조각을 모아 마지막 프레임이 온전히 도착했는지 판정한다.
		if (bytesRead == 0)
		{
			break;
		}

		received.insert(received.end(), buffer.begin(), buffer.begin() + bytesRead);
	}

	Require(received == expected, "ordered stream");
}

// 완료 워커의 종료 통지와 시험 스레드의 진행 시각은 서로 다르므로 지정된 기한까지 기다린다.
static ULONGLONG Wait_ForClose(SESSION_EVENTS& events, ULONGLONG timeoutMilliseconds)
{
	const ULONGLONG start = GetTickCount64();

	// 판단 1. 종료 콜백이 다른 스레드에서 도착할 수 있으므로 지정한 시간까지만 기다린다. 누락된 콜백으로 하네스 자체가 멈추지 않게 한다.
	while (events.closedCount.load() == 0 && GetTickCount64() - start < timeoutMilliseconds)
	{
		Sleep(10);
	}

	Require(events.closedCount.load() == 1, "one close notification");

	return GetTickCount64() - start;
}

NS_END

using namespace LostArk::Server;

int main(int argumentCount, char* arguments[])
{
	const bool holdPeerReads = argumentCount == 2 && string_view(arguments[1]) == "--backpressure";

	Require(argumentCount == 1 || holdPeerReads, "usage: check.exe [--backpressure]");

	WSADATA winsock{};
	const int startupError = WSAStartup(MAKEWORD(2, 2), &winsock);

	Require(startupError == 0, "WSAStartup " + to_string(startupError));
	SOCKET peerSocket = INVALID_SOCKET;
	const SOCKET sessionSocket = Connect_LoopbackPeer(peerSocket);

	SESSION_EVENTS events;
	const auto service = std::make_shared<CIocpService>();

	Require(service->Start(2), "start IOCP");

	const auto session = std::make_shared<CClientSession>(3, sessionSocket, events, service);

	Require(session->Start(), "start session");

	const vector<uint8_t> expected = Queue_TestFrames(session);
	session->Request_Close_After_Flush();
	Require(!session->Start(), "reject another Start during drain");

	ULONGLONG stalledMilliseconds = 0;

	// 판단 1. 상대 읽기를 고의로 보류한 경우에는 마지막 프레임 수신 대신 종료까지 걸린 시간으로 송신 배출 제한을 검사한다.
	if (holdPeerReads)
	{
		// peer가 한 바이트도 읽지 않아도 세션은 2초 배출 제한을 집행해야 한다.
		stalledMilliseconds = Wait_ForClose(events, 6500);
		Require(stalledMilliseconds >= 1800 && stalledMilliseconds <= 5600, "bounded close");
	}
	else
	{
		Verify_PeerReceived(peerSocket, expected);
		Wait_ForClose(events, 1200);
	}

	// 소켓 취소 완료까지 모두 소비한 시점에 종료 횟수와 게시·완료 계수를 함께 확인한다.
	session->Stop();
	service->Stop();

	const auto operations = service->Get_Metrics();

	Require(events.closedCount.load() == 1, "one close after worker shutdown");
	Require(operations.iPendingOperations == 0, "no pending operations");
	Require(operations.iPostedOperations == operations.iCompletedOperations, "every operation completed");

	if (holdPeerReads)
	{
		cout << "PASS stalled_close_ms=" << stalledMilliseconds << " closed=" << events.closedCount.load()
				  << " pending=" << operations.iPendingOperations << '\n';
	}
	else
	{
		const auto outbound = session->Get_OutboundMetrics();

		Require(outbound.iSentByteCount == expected.size(), "sent byte count");
		Require(outbound.iSentFrameCount == EXPECTED_FRAME_COUNT, "sent frame count");
		cout << "PASS ordered=" << expected.size() << " frames=" << outbound.iSentFrameCount
				  << " coalesced=" << outbound.iSnapshotCoalescedFrameCount << " closed=" << events.closedCount.load()
				  << " completions=" << operations.iCompletedOperations << " pending=" << operations.iPendingOperations
				  << " OS_partial=" << operations.iPartialSendCompletions << '\n';
	}

	Require_SocketSuccess(::closesocket(peerSocket) == 0, "close peer");
	Require_SocketSuccess(WSACleanup() == 0, "WSACleanup");

	return EXIT_SUCCESS;
}
