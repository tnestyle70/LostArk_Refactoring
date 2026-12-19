#include "ClientSession.h"
#include "Server_Defines.h"
#include "ClientSessionSocket.h"

NS_BEGIN(LostArk::Server)

using LostArk::Shared::PACKET_FRAME;
using LostArk::Shared::PACKET_PARSE_RESULT;
using LostArk::Shared::SESSION_DIAGNOSTIC_REASON;

// 한 세션은 수신을 하나씩만 게시한다. 첫 수신이 등록된 뒤에만 유지보수가 종료를 통지할 수 있다.
bool CClientSession::Start_Iocp()
{
	const auto self = weak_from_this().lock();
	int error = WSAEINVAL;

	if (self && m_pIocpService->Associate(m_hClientSocket.load()) && m_pIocpService->Register(self))
	{
		scoped_lock lock{m_IocpMutex};

		// 판단 1. 첫 수신 등록이 성공해야 완료 콜백을 기다릴 작업이 생긴다. 그 시점에 대기 수를 올리고 세션을 시작 상태로 둔다.
		if (m_pIocpService->Post_Receive(m_hClientSocket.load(), self, error))
		{
			++m_iIocpPending;
			m_bIocpStarted = true;
			return true;
		}
	}

	m_iLastErrorCode.store(error);
	Request_Close(SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_START_FAILED, error, "initial IOCP receive failed");

	return false;
}

// 완료 워커가 처리한 모든 게임 프레임을 순서대로 전달한 다음에 호출한다. 종료 중에는 새 수신이 필요 없다.
bool CClientSession::Post_IocpReceive(int& error)
{
	scoped_lock lock{m_IocpMutex};

	// 판단 1. 수신 중단이 요청됐으면 새 작업을 걸지 않아도 정상 종료 경로다. 실패로 보고 세션을 다시 닫는 일을 피한다.
	if (!m_isReceiveRunning.load())
	{
		return true;
	}

	if (!m_pIocpService->Post_Receive(m_hClientSocket.load(), shared_from_this(), error))
	{
		return false;
	}

	++m_iIocpPending;

	return true;
}

void CClientSession::Dispatch_IocpBytes(const span<const uint8_t> bytes)
{
	// 판단 1. 누적 수신 버퍼가 허용량을 넘으면 프레임 경계를 보존한 채 더 처리할 수 없다. 크기 오류를 기록하고 수신을 종료한다.
	if (!m_StreamParser.Append(bytes))
	{
		m_iLastErrorCode.store(WSAEMSGSIZE);
		Request_Close(SESSION_DIAGNOSTIC_REASON::SERVER_PARSER_OVERFLOW, WSAEMSGSIZE, "IOCP parser capacity exceeded");
		return;
	}

	while (m_isReceiveRunning.load())
	{
		PACKET_FRAME frame;
		const auto result = m_StreamParser.Try_Pop(frame);

		if (result == PACKET_PARSE_RESULT::INVALID_FRAME)
		{
			m_iLastErrorCode.store(WSAEPROTONOSUPPORT);
			Request_Close(SESSION_DIAGNOSTIC_REASON::SERVER_INVALID_FRAME, WSAEPROTONOSUPPORT, "invalid IOCP frame");
			return;
		}

		if (result != PACKET_PARSE_RESULT::FRAME_READY)
		{
			break;
		}

		Record_InboundPacket(frame.ePacketType);

		if (m_pEvents)
		{
			m_pEvents->On_Frame(m_iSessionId, frame);
		}
		else if (m_OnFrame)
		{
			m_OnFrame(m_iSessionId, frame);
		}
	}

	int error = 0;

	if (!Post_IocpReceive(error))
	{
		m_iLastErrorCode.store(error);
		Request_Close(SESSION_DIAGNOSTIC_REASON::SERVER_RECEIVE_ERROR, error, "IOCP receive submission failed");
	}
}

void CClientSession::On_IocpCompleted(
	IOCP_OPERATION_KIND kind, span<const uint8_t> received, uint32_t bytes, uint32_t error, const sockaddr_in&) noexcept
{
	try
	{
		// 판단 1. 송신 완료는 현재 프레임의 전송 위치를 전진시킨다. 수신 완료만 수신 파서로 넘겨 다음 프레임을 구성한다.
		if (kind == IOCP_OPERATION_KIND::SEND)
		{
			Finish_IocpSend(bytes, error);
		}
		// 판단 1-1. 수신 종료 요청 전의 완료만 처리한다. OS 오류는 실패로, 성공한 0바이트 수신은 상대의 정상 종료로 기록하고 실제 바이트가 있어야 프레임 파서에 넘긴다.
		else if (m_isReceiveRunning.load())
		{
			if (error != 0)
			{
				m_iLastErrorCode.store(static_cast<int>(error));
				Request_Close(SESSION_DIAGNOSTIC_REASON::SERVER_RECEIVE_ERROR, error, "IOCP receive failed");
			}
			else if (received.empty())
			{
				Request_Close(SESSION_DIAGNOSTIC_REASON::SERVER_PEER_CLOSED, 0, "peer completed orderly TCP shutdown");
			}
			else
			{
				Dispatch_IocpBytes(received);
			}
		}
	}
	catch (...)
	{
		Request_Close(SESSION_DIAGNOSTIC_REASON::SERVER_APPLICATION_CLOSE, 0, "IOCP frame callback failed");
	}

	if (!m_isSendRunning.load())
	{
		Notify_Closed();
	}

	scoped_lock lock{m_IocpMutex};
	--m_iIocpPending;
	m_IocpDrained.notify_all();
}

// 기존 FIFO의 용량·최신 snapshot 교체·일괄 Commit 규칙을 공유한다. 꺼낸 한 프레임은 부분 완료를 모두 받을 때까지 유지한다.
void CClientSession::Pump_IocpSend()
{
	int error = 0;
	bool drained = false;
	{
		scoped_lock lock{m_IocpMutex};

		// 판단 1. 완료되지 않은 송신을 하나만 허용해야 프레임의 전송 위치를 순서대로 갱신할 수 있다. 진행 중이거나 정지한 세션에는 작업을 추가하지 않는다.
		if (m_bIocpSendPending || !m_isSendRunning.load() || !m_bIocpStarted || m_bIocpStopping)
		{
			return;
		}

		// 판단 2. 미완료 프레임이 없을 때만 송신 대기열 앞을 꺼낸다. 부분 전송 중이면 같은 프레임·오프셋을 계속 사용해야 다음 메시지가 중간에 끼지 않는다.
		if (m_IocpFrame.Bytes.empty())
		{
			scoped_lock queueLock{m_OutboundMutex};

			if (m_OutboundFrames.empty())
			{
				drained = m_closeAfterOutboundFlush.load();

				if (!drained)
				{
					return;
				}
			}
			else
			{
				m_IocpFrame = std::move(m_OutboundFrames.front());
				m_OutboundFrames.pop_front();
				m_iQueuedOutboundBytes -= m_IocpFrame.Bytes.size();
				m_OutboundMetrics.iCurrentQueuedFrameCount = m_OutboundFrames.size();
				m_OutboundMetrics.iCurrentQueuedByteCount = m_iQueuedOutboundBytes;
				m_IocpSendStart = std::chrono::steady_clock::now();
				m_iIocpOffset = 0;
			}
		}

		if (!drained)
		{
			const auto remaining = span<const uint8_t>{m_IocpFrame.Bytes}.subspan(m_iIocpOffset);
			const auto chunk = remaining.first((std::min)(remaining.size(), size_t{65536}));

			if (m_pIocpService->Post_Send(m_hClientSocket.load(), shared_from_this(), chunk, error))
			{
				m_bIocpSendPending = true;
				++m_iIocpPending;
				return;
			}

			// 실패한 프레임을 다른 enqueue 스레드가 다시 게시하기 전에 송신 입구를 닫는다.
			m_isSendRunning.store(false);
			scoped_lock queueLock{m_OutboundMutex};
			++m_OutboundMetrics.iSendFailureCount;
		}
	}

	if (drained)
	{
		Request_Close();
	}
	else
	{
		m_iLastErrorCode.store(error);
		Request_Close(SESSION_DIAGNOSTIC_REASON::SERVER_SEND_ERROR_OR_TIMEOUT, error, "IOCP send submission failed");
	}
}

void CClientSession::Wake_Sender()
{
	// 판단 1. 완료 포트 세션은 송신 스레드가 따로 기다리지 않으므로 큐에 들어온 프레임을 즉시 완료 포트 송신 경로에 제출한다.
	if (m_pIocpService)
	{
		Pump_IocpSend();
	}
	else
	{
		m_OutboundCondition.notify_one();
	}
}

void CClientSession::Finish_IocpSend(const uint32_t bytes, uint32_t error)
{
	{
		scoped_lock lock{m_IocpMutex};

		m_bIocpSendPending = false;

		if (!m_isSendRunning.load())
		{
			return;
		}

		scoped_lock queueLock{m_OutboundMutex};

		// 판단 1. 성공 바이트 수는 현재 프레임의 남은 구간에 속해야 한다. 0이나 잔여 크기를 넘는 완료 통지는 전송 위치에 더하지 않고 오류로 처리한다.
		if (!bytes || bytes > m_IocpFrame.Bytes.size() - m_iIocpOffset)
		{
			error = error ? error : WSAECONNRESET;
		}

		if (error)
		{
			m_isSendRunning.store(false);
			++m_OutboundMetrics.iSendFailureCount;
		}
		else
		{
			m_iIocpOffset += bytes;

			if (m_iIocpOffset == m_IocpFrame.Bytes.size())
			{
				const auto elapsed = SessionSocket::To_Microseconds(std::chrono::steady_clock::now() - m_IocpSendStart);

				m_OutboundMetrics.iLastFrameSendMicroseconds = elapsed;
				m_OutboundMetrics.iMaximumFrameSendMicroseconds =
					(std::max)(elapsed, m_OutboundMetrics.iMaximumFrameSendMicroseconds);
				++m_OutboundMetrics.iSentFrameCount;
				m_OutboundMetrics.iSentByteCount += m_iIocpOffset;
				m_IocpFrame = {};
				m_iIocpOffset = 0;
			}
		}
	}

	if (error)
	{
		m_iLastErrorCode.store(static_cast<int>(error));
		Request_Close(SESSION_DIAGNOSTIC_REASON::SERVER_SEND_ERROR_OR_TIMEOUT, error, "IOCP send failed");
		return;
	}

	Pump_IocpSend();
}

void CClientSession::On_IocpMaintanance() noexcept
{
	{
		scoped_lock lock{m_IocpMutex};

		if (!m_bIocpStarted || m_bIocpStopping)
		{
			return;
		}

		++m_iIocpMaintenanceCalls;
	}

	// 판단 1. 마지막 프레임을 내보내는 동안 상대가 읽지 않으면 종료가 무한정 밀릴 수 있다. 허용 시간이 지나면 대기 중인 세션을 닫는다.
	if (m_closeAfterOutboundFlush.load() && m_isSendRunning.load() &&
		GetTickCount64() - m_iTerminalDrainStartTicks.load() >= TERMINAL_DRAIN_TIMEOUT_MILLISECONDS)
	{
		Request_Close();
	}

	if (!m_isSendRunning.load())
	{
		Notify_Closed();
	}

	scoped_lock lock{m_IocpMutex};
	--m_iIocpMaintenanceCalls;
	m_IocpDrained.notify_all();
}

void CClientSession::On_IocpServiceStopping() noexcept
{
	Request_Close(SESSION_DIAGNOSTIC_REASON::SERVER_SHUTDOWN, 0, "IOCP service stopping");
}

void CClientSession::Stop_Iocp()
{
	{
		scoped_lock lock{m_IocpMutex};

		m_bIocpStopping = true;
	}
	Request_Close();

	// 판단 1. 완료 포트 작업자가 자기 완료를 기다리면 배출이 진행되지 않는다. 작업자 외부에서 멈출 때만 제한 시간 동안 미처리 작업을 기다린다.
	if (!m_pIocpService->Is_WorkerThread())
	{
		unique_lock lock{m_IocpMutex};
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};

		while (m_iIocpPending != 0 || m_iIocpMaintenanceCalls != 0)
		{
			if (m_IocpDrained.wait_until(lock, deadline) == std::cv_status::timeout &&
				(m_iIocpPending != 0 || m_iIocpMaintenanceCalls != 0))
			{
				std::terminate();
			}
		}
	}
}

NS_END
