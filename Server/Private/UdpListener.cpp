#include "UdpListener.h"
#include <WS2tcpip.h>

NS_BEGIN(LostArk::Server)

// 4바이트 서명, 버전, 요청 종류, 예약 2바이트 뒤에 클라이언트가 보낸 32비트 순번이 온다.
// 이 진단 요청은 같은 길이의 응답 한 개만 돌려준다. 게임 세션이나 전투 상태에는 접근하지 않는다.
static constexpr std::array<uint8_t, 8> g_ProbeRequest = {'L', 'A', 'U', 'P', 1, 1, 0, 0};
static constexpr size_t g_ProbeSize = g_ProbeRequest.size() + sizeof(uint32_t);
static constexpr size_t g_TypeOffset = 5;
static constexpr uint8_t g_ResponseType = 2;

CUdpListener::~CUdpListener()
{
	Close();
}

uint16_t CUdpListener::Get_BoundPort() const noexcept
{
	std::lock_guard lock(m_Mutex);

	return m_iBoundPort;
}

int CUdpListener::Get_LastErrorCode() const noexcept
{
	std::lock_guard lock(m_Mutex);

	return m_iLastErrorCode;
}

void CUdpListener::On_IocpCompleted(
	IOCP_OPERATION_KIND kind,
	span<const uint8_t> received,
	uint32_t bytes,
	uint32_t error,
	const sockaddr_in& peer) noexcept
{
	std::lock_guard lock(m_Mutex);
	auto service = m_weakService.lock();

	if (m_hSocket == INVALID_SOCKET || !service)
	{
		return;
	}

	if (error == 0 && kind == IOCP_OPERATION_KIND::RECEIVE_FROM && peer.sin_family == AF_INET && bytes == g_ProbeSize &&
		received.size() == g_ProbeSize && std::equal(g_ProbeRequest.begin(), g_ProbeRequest.end(), received.begin()))
	{
		std::array<uint8_t, g_ProbeSize> response{};
		std::copy(received.begin(), received.end(), response.begin());
		response[g_TypeOffset] = g_ResponseType;

		// 판단 1. Post_SendTo는 로컬 응답 바이트와 peer를 완료 작업에 복사한다.
		// 송신이 끝난 뒤 다음 수신을 제출하므로 이 리스너의 outstanding 작업은 제한된다.
		if (service->Post_SendTo(m_hSocket, shared_from_this(), response, peer, m_iLastErrorCode))
		{
			return;
		}
	}
	else if (error != 0)
	{
		// UDP는 보낸 상대의 포트가 닫혀 있어도 수신 완료에 연결 재설정 오류를 줄 수 있다.
		// 이 경우에도 열려 있는 endpoint는 다음 데이터그램을 받을 수 있다.
		m_iLastErrorCode = static_cast<int>(error);
	}

	Post_ReceiveLocked(service);
}

void CUdpListener::On_IocpServiceStopping() noexcept
{
	Close();
}

bool CUdpListener::Post_ReceiveLocked(const shared_ptr<CIocpService>& service)
{
	int submitError = 0;

	// 판단 1. 다음 데이터그램 수신을 등록하지 못하면 이 소켓에서 새 입력을 기대할 수 없다. 제출 오류를 보존하고 리스너를 닫는다.
	if (!service->Post_ReceiveFrom(m_hSocket, shared_from_this(), submitError))
	{
		m_iLastErrorCode = submitError;
		Close_Locked();
		return false;
	}

	return true;
}

void CUdpListener::Close_Locked() noexcept
{
	// 판단 1. 살아 있는 UDP 소켓에만 남은 I/O 취소와 닫기를 적용한다. 반복된 종료에서도 같은 핸들을 두 번 닫지 않는다.
	if (m_hSocket != INVALID_SOCKET)
	{
		::CancelIoEx(reinterpret_cast<HANDLE>(m_hSocket), nullptr);
		::closesocket(m_hSocket);
		m_hSocket = INVALID_SOCKET;
	}

	m_iBoundPort = 0;
	m_weakService.reset();
}

bool CUdpListener::Open(const shared_ptr<CIocpService>& service, std::string_view bindAddress, uint16_t port)
{
	std::lock_guard lock(m_Mutex);
	auto self = weak_from_this().lock();

	// 판단 1. 완료 서비스와 수명 소유자가 있어야 비동기 수신을 등록할 수 있다. 이미 연결된 리스너를 다시 열어 같은 소켓을 중복 등록하지 않는다.
	if (!service || !self || m_bAssociated)
	{
		m_iLastErrorCode = WSAEINVAL;
		return false;
	}

	sockaddr_in address{};
	address.sin_family = AF_INET;
	address.sin_port = ::htons(port);

	const std::string host(bindAddress);

	if (host == "localhost")
	{
		address.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
	}
	else if (::InetPtonA(AF_INET, host.c_str(), &address.sin_addr) != 1)
	{
		m_iLastErrorCode = WSAEINVAL;
		return false;
	}

	m_hSocket = ::WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_OVERLAPPED);

	if (m_hSocket == INVALID_SOCKET)
	{
		m_iLastErrorCode = ::WSAGetLastError();
		return false;
	}

	int addressSize = sizeof(address);

	if (::bind(m_hSocket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR ||
		::getsockname(m_hSocket, reinterpret_cast<sockaddr*>(&address), &addressSize) == SOCKET_ERROR)
	{
		m_iLastErrorCode = ::WSAGetLastError();
		Close_Locked();
		return false;
	}

	if (!service->Associate(m_hSocket))
	{
		m_iLastErrorCode = static_cast<int>(::GetLastError());
		Close_Locked();
		return false;
	}

	m_bAssociated = true;
	m_weakService = service;
	m_iBoundPort = ::ntohs(address.sin_port);
	m_iLastErrorCode = 0;

	if (!service->Register(self))
	{
		m_iLastErrorCode = WSA_OPERATION_ABORTED;
		Close_Locked();
		return false;
	}

	return Post_ReceiveLocked(service);
}

void CUdpListener::Close() noexcept
{
	std::lock_guard lock(m_Mutex);

	Close_Locked();
}

NS_END
