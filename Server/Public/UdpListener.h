#pragma once

#include "Server_Defines.h"
#include "IocpService.h"

NS_BEGIN(LostArk::Server)

// ServerApp가 IOCP 모드에서 한 인스턴스를 만든다. 작업이 보유한 shared_ptr는
// 포트 종료 중 늦게 도착하는 완료 통지가 끝날 때까지 listener를 살려 둔다.
class CUdpListener final : public IIocpParticipant, public std::enable_shared_from_this<CUdpListener>
{
public:
	CUdpListener& operator=(const CUdpListener&) = delete;
	CUdpListener() = default;
	CUdpListener(const CUdpListener&) = delete;
	~CUdpListener() override;

	uint16_t Get_BoundPort() const noexcept;
	int Get_LastErrorCode() const noexcept;

	void On_IocpCompleted(
		IOCP_OPERATION_KIND kind,
		span<const uint8_t> received,
		uint32_t bytes,
		uint32_t error,
		const sockaddr_in& peer) noexcept override;
	void On_IocpServiceStopping() noexcept override;

private:
	bool Post_ReceiveLocked(const shared_ptr<CIocpService>& service);
	void Close_Locked() noexcept;

	// Close와 다음 WSARecvFrom/WSASendTo 제출을 같은 잠금으로 직렬화한다.
	// 한 인스턴스는 한 소켓 세대만 소유해 옛 완료가 새 endpoint에 게시되지 않는다.
	mutable mutex m_Mutex;
	weak_ptr<CIocpService> m_weakService;
	SOCKET m_hSocket = INVALID_SOCKET;
	uint16_t m_iBoundPort = 0;
	int m_iLastErrorCode = 0;
	bool m_bAssociated = false;

public:
	bool Open(const shared_ptr<CIocpService>& service, string_view bindAddress, uint16_t port);
	void Close() noexcept;
};

NS_END
