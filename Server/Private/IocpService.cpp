#include "IocpService.h"
#include "Server_Defines.h"
#include <cstdio>
#include <new>

NS_BEGIN(LostArk::Server)

static thread_local const CIocpService* g_pWorkerService = nullptr;
static constexpr ULONG_PTR WORKER_EXIT_KEY = 1u;

// OVERLAPPED는 주소가 OS에 전달된 뒤 이동하지 않는다. 완료 콜백이 끝날 때까지 버퍼와 참여자를 보유한다.
struct CIocpService::OPERATION final : OVERLAPPED
{
	OPERATION() : OVERLAPPED{}
	{
	}
	IOCP_OPERATION_KIND kind = IOCP_OPERATION_KIND::RECEIVE;
	shared_ptr<IIocpParticipant> owner;
	vector<uint8_t> bytes;
	sockaddr_in peer{};
	int peerLength = sizeof(peer);
	DWORD flags = 0;
};

CIocpService::~CIocpService()
{
	Stop();
}

bool CIocpService::Associate(const SOCKET socket)
{
	scoped_lock lock{m_DrainMutex};

	return m_Running.load() && socket != INVALID_SOCKET &&
		   CreateIoCompletionPort(reinterpret_cast<HANDLE>(socket), m_Port, 0, 0) == m_Port;
}

bool CIocpService::Register(const shared_ptr<IIocpParticipant>& owner)
{
	scoped_lock lock{m_DrainMutex, m_ParticipantsMutex};

	// 판단 1. 작업 소유자가 없거나 서비스가 정지 중이면 완료를 돌려줄 대상이 없다. 참가자 목록에 추가하기 전에 거절한다.
	if (!owner || !m_Running.load())
	{
		return false;
	}

	m_Participants.push_back(owner);

	return true;
}

bool CIocpService::Post_Receive(SOCKET socket, const shared_ptr<IIocpParticipant>& owner, int& error)
{
	return Post(IOCP_OPERATION_KIND::RECEIVE, socket, owner, {}, {}, error);
}

bool CIocpService::Post_Send(
	SOCKET socket, const shared_ptr<IIocpParticipant>& owner, span<const uint8_t> bytes, int& error)
{
	return Post(IOCP_OPERATION_KIND::SEND, socket, owner, bytes, {}, error);
}

bool CIocpService::Post_ReceiveFrom(SOCKET socket, const shared_ptr<IIocpParticipant>& owner, int& error)
{
	return Post(IOCP_OPERATION_KIND::RECEIVE_FROM, socket, owner, {}, {}, error);
}

bool CIocpService::Post_SendTo(
	SOCKET socket,
	const shared_ptr<IIocpParticipant>& owner,
	span<const uint8_t> bytes,
	const sockaddr_in& peer,
	int& error)
{
	return Post(IOCP_OPERATION_KIND::SEND_TO, socket, owner, bytes, peer, error);
}

bool CIocpService::Post(
	const IOCP_OPERATION_KIND kind,
	const SOCKET socket,
	const shared_ptr<IIocpParticipant>& owner,
	const span<const uint8_t> bytes,
	const sockaddr_in& peer,
	int& error)
{
	error = WSAEINVAL;

	// 판단 1. 소켓과 소유자가 유효하고 크기가 WinSock 길이 형식에 들어가야 비동기 작업의 수명과 버퍼 범위를 보장할 수 있다.
	if (!owner || socket == INVALID_SOCKET || bytes.size() > ULONG_MAX)
	{
		return false;
	}

	try
	{
		auto operation = make_unique<OPERATION>();
		operation->kind = kind;
		operation->owner = owner;
		operation->peer = peer;

		if (kind == IOCP_OPERATION_KIND::RECEIVE || kind == IOCP_OPERATION_KIND::RECEIVE_FROM)
		{
			operation->bytes.resize(kind == IOCP_OPERATION_KIND::RECEIVE ? 4096u : 65536u);
		}
		else
		{
			operation->bytes.assign(bytes.begin(), bytes.end());
		}

		return Submit(socket, std::move(operation), error);
	}
	catch (const std::bad_alloc&)
	{
		error = WSAENOBUFS;
		return false;
	}
}

bool CIocpService::Submit(const SOCKET socket, unique_ptr<OPERATION> operation, int& error)
{
	scoped_lock lock{m_DrainMutex};

	// 판단 1. 종료가 시작된 서비스에는 새 I/O를 제출하지 않는다. 이미 등록한 작업만 배출되도록 호출자에게 취소 오류를 돌려준다.
	if (!m_Running.load())
	{
		error = WSA_OPERATION_ABORTED;
		return false;
	}

	// 즉시 성공해도 GQCS가 완료를 하나 돌려준다. OS 호출 전 소유권을 넘기고 즉시 오류일 때만 회수한다.
	auto* raw = operation.release();
	WSABUF buffer{static_cast<ULONG>(raw->bytes.size()), reinterpret_cast<char*>(raw->bytes.data())};
	const uint64_t pending = ++m_Pending;
	int result = SOCKET_ERROR;

	switch (raw->kind)
	{
	case IOCP_OPERATION_KIND::RECEIVE:
		result = WSARecv(socket, &buffer, 1, nullptr, &raw->flags, raw, nullptr);
		break;
	case IOCP_OPERATION_KIND::SEND:
		result = WSASend(socket, &buffer, 1, nullptr, 0, raw, nullptr);
		break;
	case IOCP_OPERATION_KIND::RECEIVE_FROM:
		result = WSARecvFrom(
			socket,
			&buffer,
			1,
			nullptr,
			&raw->flags,
			reinterpret_cast<sockaddr*>(&raw->peer),
			&raw->peerLength,
			raw,
			nullptr);
		break;
	case IOCP_OPERATION_KIND::SEND_TO:
		result = WSASendTo(
			socket,
			&buffer,
			1,
			nullptr,
			0,
			reinterpret_cast<const sockaddr*>(&raw->peer),
			sizeof(raw->peer),
			raw,
			nullptr);
		break;
	}

	error = result == SOCKET_ERROR ? WSAGetLastError() : 0;

	if (result == SOCKET_ERROR && error != WSA_IO_PENDING)
	{
		delete raw;
		--m_Pending;
		return false;
	}

	m_PeakPending.store((std::max)(pending, m_PeakPending.load()));
	++m_Posted;
	error = 0;

	return true;
}

bool CIocpService::Is_WorkerThread() const noexcept
{
	return g_pWorkerService == this;
}

size_t CIocpService::Get_WorkerCount() const noexcept
{
	return m_WorkerCount.load();
}

IOCP_SERVICE_METRICS CIocpService::Get_Metrics() const noexcept
{
	return {
		m_WorkerCount.load(),
		m_Posted.load(),
		m_Completed.load(),
		m_Pending.load(),
		m_PeakPending.load(),
		m_Receives.load(),
		m_Sends.load(),
		m_PartialSends.load(),
		m_ReceivedBytes.load(),
		m_SentBytes.load()};
}

void CIocpService::Worker_Loop() noexcept
{
	g_pWorkerService = this;

	// 판단 1. 완료 포트에서 꺼낸 작업 하나마다 바이트 수와 오류를 원래 소유자에게 전달한다. 대기 시간 경과와 종료 통지는 실제 I/O 완료와 구분한다.
	for (;;)
	{
		DWORD bytes = 0;
		ULONG_PTR key = 0;
		OVERLAPPED* completed = nullptr;
		const BOOL ok = GetQueuedCompletionStatus(m_Port, &bytes, &key, &completed, 50);
		const DWORD error = ok ? 0 : GetLastError();

		if (ok && !completed && key == WORKER_EXIT_KEY)
		{
			break;
		}

		// 판단 1-1. 완료 포인터가 있으면 해당 비동기 작업의 소유권을 회수하고 수신·송신 종류에 맞게 결과를 전달한다. 작업이 없는 종료 통지와 실제 0바이트 완료를 구분한다.
		if (completed)
		{
			unique_ptr<OPERATION> op{static_cast<OPERATION*>(completed)};
			const bool receive =
				op->kind == IOCP_OPERATION_KIND::RECEIVE || op->kind == IOCP_OPERATION_KIND::RECEIVE_FROM;
			span<const uint8_t> input;

			if (receive)
			{
				++m_Receives;

				if (ok)
				{
					input = span<const uint8_t>{op->bytes}.first(bytes);
					m_ReceivedBytes += bytes;
				}
			}
			else
			{
				++m_Sends;

				if (ok)
				{
					m_SentBytes += bytes;

					if (bytes < op->bytes.size())
					{
						++m_PartialSends;
					}
				}
			}

			op->owner->On_IocpCompleted(op->kind, input, bytes, error, op->peer);
			op.reset();
			Complete_Pending();
		}

		if (m_Running.load())
		{
			Run_Maintenance();
		}
	}

	g_pWorkerService = nullptr;
}

void CIocpService::Run_Maintenance() noexcept
{
	const auto now = GetTickCount64();
	auto due = m_NextMaintenance.load();

	// 판단 1. 여러 작업자가 동시에 깨어나도 다음 점검 시각을 먼저 갱신한 하나만 유지 보수를 수행한다.
	if (now < due || !m_NextMaintenance.compare_exchange_strong(due, now + 50))
	{
		return;
	}

	vector<shared_ptr<IIocpParticipant>> active;
	{
		scoped_lock lock{m_ParticipantsMutex};

		for (auto it = m_Participants.begin(); it != m_Participants.end();)
		{
			if (auto owner = it->lock())
			{
				active.push_back(std::move(owner));
				++it;
			}
			else
			{
				it = m_Participants.erase(it);
			}
		}
	}

	for (const auto& owner : active)
	{
		owner->On_IocpMaintanance();
	}
}

void CIocpService::Complete_Pending() noexcept
{
	scoped_lock lock{m_DrainMutex};
	++m_Completed;

	// 판단 1. 마지막 비동기 작업이 끝난 순간에만 종료 대기를 깨운다. 그 전에는 다른 완료 콜백이 아직 서비스를 참조한다.
	if (--m_Pending == 0)
	{
		m_Drained.notify_all();
	}
}

bool CIocpService::Start(size_t workerCount)
{
	if (m_Port)
	{
		return false;
	}

	// 판단 1. 작업자 수를 지정하지 않은 경우에만 CPU 동시 실행 수를 참고한다. 최소 두 개, 최대 여덟 개로 제한한 수만큼 완료 포트 작업자를 만든다.
	if (workerCount == 0)
	{
		workerCount = std::clamp<size_t>(thread::hardware_concurrency(), 2, 8);
	}

	if (workerCount > 64)
	{
		return false;
	}

	m_Port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, static_cast<DWORD>(workerCount));

	if (!m_Port)
	{
		return false;
	}

	m_Running.store(true);

	try
	{
		for (size_t i = 0; i < workerCount; ++i)
		{
			m_Workers.emplace_back(&CIocpService::Worker_Loop, this);
		}
	}
	catch (...)
	{
		Stop();
		return false;
	}

	m_WorkerCount.store(workerCount);

	return true;
}

void CIocpService::Stop(const std::chrono::milliseconds timeout)
{
	if (!m_Port)
	{
		return;
	}

	// Start/Stop은 ServerApp의 소유 스레드만 호출한다. 제출을 먼저 닫아 완료 콜백의 재게시를 막는다.
	{
		scoped_lock lock{m_DrainMutex};

		m_Running.store(false);
	}
	vector<weak_ptr<IIocpParticipant>> participants;
	{
		scoped_lock lock{m_ParticipantsMutex};
		participants.swap(m_Participants);
	}

	// 판단 1. 참가자는 약한 참조로 등록된다. 아직 살아 있는 소유자에게만 종료를 알려 진행 중인 비동기 작업을 취소하게 한다.
	for (const auto& entry : participants)
	{
		if (const auto owner = entry.lock())
		{
			owner->On_IocpServiceStopping();
		}
	}

	{
		const auto deadline = std::chrono::steady_clock::now() + timeout;
		unique_lock lock{m_DrainMutex};

		while (m_Pending.load() != 0)
		{
			if (m_Drained.wait_until(lock, deadline) == std::cv_status::timeout && m_Pending.load() != 0)
			{
				std::fprintf(
					stderr,
					"IOCP cancellation drain timed out; pending=%llu\n",
					static_cast<unsigned long long>(m_Pending.load()));
				std::terminate();
			}
		}
	}

	for (size_t i = 0; i < m_Workers.size(); ++i)
	{
		if (!PostQueuedCompletionStatus(m_Port, 0, WORKER_EXIT_KEY, nullptr))
		{
			std::terminate();
		}
	}

	for (auto& worker : m_Workers)
	{
		worker.join();
	}

	m_Workers.clear();
	m_WorkerCount.store(0);
	CloseHandle(m_Port);
	m_Port = nullptr;
}

NS_END
