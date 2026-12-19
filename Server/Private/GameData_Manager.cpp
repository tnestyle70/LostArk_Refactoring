#include "GameData_Manager.h"
#include "Server_Defines.h"
#include "Room_Manager.h"
#include "Session_Manager.h"
#include "ClientSession.h"
#include "ServerGameplayFile.h"
#include "Network/PacketWriter.h"

using namespace LostArk::Server::ServerGameplayFile;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// CServerApp 생성자가 세션 관리자 참조와 지연 입장을 처리할 콜백을 넘긴다. 콜백은 저장 트랜잭션이 끝난 뒤 보류한 입장을 다시 전달한다.
CGameData_Manager::CGameData_Manager(CSession_Manager& sessions, ISessionEvents& events)
	: m_SessionManager(sessions), m_Events(events)
{
}

// 주요 호출 · CRoom_Manager::Acquire_EntrySimulation(Room_Manager.cpp), CRoom_Manager::Bind_AndEnqueueEntry(Room_Manager.cpp)
shared_ptr<const CGameplayCatalog> CGameData_Manager::Get_ActiveGenerationLocked() const noexcept
{
	return m_pActiveGameplayGeneration;
}

// 호출 · CRoom_Manager::Advance_ColosseumPreparation(Room_Manager_Transfers.cpp), CRoom_Manager::Transfer_SessionWorld(Room_Manager_Transfers.cpp)
bool CGameData_Manager::Is_TransferPaused() const noexcept
{
	return m_DataRevisionTransaction.Is_Active() || m_NumericAdmissionPaused;
}

// 검증용 override가 있으면 우선하고, 아니면 저장소의 빌드 구성별 runtime 폴더를 정한다.
// 경로 계산만 하며 폴더 생성·재분석 지점 검사는 영속화 helper가 수행한다.
// 주요 호출 · CGameData_Manager::Commit_DataRevisionTransaction, CGameData_Manager::Process_NumericBalanceEvent(GameData_Manager_Balance.cpp)
std::filesystem::path CGameData_Manager::Resolve_RuntimeActiveGameplayRoot() const
{
	if (!m_RuntimeActiveGameplayRootOverride.empty())
	{
		return m_RuntimeActiveGameplayRootOverride;
	}

	const std::filesystem::path repositoryRoot = Resolve_RepositoryRoot();

	if (repositoryRoot.empty())
	{
		return {};
	}
#ifdef _DEBUG
	constexpr wstring_view configuration = L"Debug";
#else
	constexpr wstring_view configuration = L"Release";
#endif
	return (repositoryRoot / L"Intermediate" / L"ValtanTuningRuntime" / L"Server" / configuration).lexically_normal();
}

// 수신·종료 경로와 지연 입장 재처리가 만든 제어 이벤트의 소유권을 bounded 큐로 옮긴다.
// 큐 잠금은 삽입에만 사용하고 트랜잭션 검증·확정은 룸 worker가 다음 경계에서 진행한다.
// 호출 · CServerApp::On_SessionClosed(ServerPacketRouter.cpp), CServerApp::On_SessionFrame(ServerPacketRouter.cpp)
bool CGameData_Manager::Queue_ServerControlEvent(SERVER_CONTROL_EVENT&& event)
{
	scoped_lock lock{m_ServerControlMutex};

	if (m_ServerControlEvents.size() >= MAX_SERVER_CONTROL_EVENTS)
	{
		return false;
	}

	m_ServerControlEvents.push_back(std::move(event));

	return true;
}

// 룸 worker가 참여 세션에 transaction/base/candidate/lane 식별자를 reliable 송신 큐로 넣는다.
// true는 직렬화·큐 등록 성공이며 클라이언트의 준비 완료나 실제 송신 완료가 아니다.
// 호출 · CGameData_Manager::Update_GameData
bool CGameData_Manager::Send_DataRevisionPrepare(
	const shared_ptr<CClientSession>& session, const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& request)
{
	if (nullptr == session)
	{
		return false;
	}

	S2C_DATA_REVISION_PREPARE prepare{};
	prepare.iTransactionSequence = request.iTransactionSequence;
	prepare.BaseRevision = request.BaseRevision;
	prepare.CandidateRevision = request.CandidateRevision;
	prepare.iRequiredPresentationLaneMask = request.iRequiredPresentationLaneMask;
	CPacketWriter writer;

	return Write_Message(writer, prepare) &&
		   session->Send_Frame(PACKET_TYPE::S2C_DATA_REVISION_PREPARE, writer.Get_Buffer());
}

// 확정 결과에 후보와 현재 활성 revision을 함께 실어 재시도 응답을 판별하게 한다.
// COMMITTED 이유는 비우고 거부 이유는 프로토콜 바이트 상한에 맞춰 직렬화한다. 송신 실패는 호출자가 처리한다.
// 주요 호출 · CGameData_Manager::Abort_DataRevisionTransaction, CGameData_Manager::Commit_DataRevisionTransaction
bool CGameData_Manager::Send_DataRevisionResult(
	const shared_ptr<CClientSession>& session,
	const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& request,
	const LostArk::Shared::DATA_REVISION_RESULT result,
	const LostArk::Shared::GameplayDataRevision& activeRevision,
	string reason)
{
	if (nullptr == session)
	{
		return false;
	}

	// 판단 1. commit이 끝난 응답에는 거절 사유가 들어가지 않는다. 이전 실패 문구를 지워 성공 상태와 모순되는 진단을 보내지 않는다.
	if (DATA_REVISION_RESULT::COMMITTED == result)
	{
		reason.clear();
	}
	else
	{
		if (reason.empty())
		{
			reason = "Data revision transaction aborted";
		}

		if (reason.size() > MAX_DATA_REVISION_REASON_BYTES)
		{
			reason.resize(MAX_DATA_REVISION_REASON_BYTES);
		}
	}

	S2C_DATA_REVISION_RESULT message{};
	message.iTransactionSequence = request.iTransactionSequence;
	message.CandidateRevision = request.CandidateRevision;
	message.ActiveRevision = activeRevision;
	message.eResult = result;
	message.strReason = std::move(reason);
	CPacketWriter writer;

	return Write_Message(writer, message) &&
		   session->Send_Frame(PACKET_TYPE::S2C_DATA_REVISION_RESULT, writer.Get_Buffer());
}

// 룸 worker가 현재 바인딩 룸의 발탄 의사결정 진단을 읽고 해당 세션에만 응답한다.
// 바인딩이 없으면 typed 거절, 응답 구성·송신 실패면 세션 종료 요청으로 처리한다.
// 호출 · CGameData_Manager::Update_GameData
void CGameData_Manager::Process_ValtanDecisionTraceQuery(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_VALTAN_DECISION_TRACE_QUERY& request)
{
	shared_ptr<CClientSession> session;
	shared_ptr<CGameRoom> simulation;
	{
		scoped_lock lock{m_SessionManager.m_SessionsMutex};
		const auto sessionIter = m_SessionManager.m_Sessions.find(sessionId);
		const auto bindingIter = m_SessionManager.m_GameplayBindingBySessionId.find(sessionId);

		if (m_SessionManager.m_Sessions.end() != sessionIter)
		{
			session = sessionIter->second;
		}

		if (m_SessionManager.m_GameplayBindingBySessionId.end() != bindingIter)
		{
			simulation = bindingIter->second.pSimulation;
		}
	}

	if (nullptr == session)
	{
		return;
	}

	S2C_VALTAN_DECISION_TRACE_RESPONSE response{};
	response.iRequestSequence = request.iRequestSequence;
	response.strBossPlacementId = request.strBossPlacementId;
	string status;

	// 판단 1. 세션은 있어도 연결된 방이 없으면 읽을 발탄 선택 기록이 없다. 전송 실패와 구분되는 조회 거절로 요청자에게 알린다.
	if (nullptr == simulation)
	{
		response.eResult = VALTAN_DECISION_TRACE_QUERY_RESULT::REJECTED_WRONG_WORLD;
	}
	else if (!simulation->Build_ValtanDecisionTraceResponse(request, response, status))
	{
		std::cerr << "Valtan decision trace query failed closed. SessionId=" << sessionId << ", Reason=" << status
				  << '\n';
		m_SessionManager.Request_SessionClose(sessionId);
		return;
	}

	CPacketWriter writer;

	if (!Write_Message(writer, response) ||
		!session->Send_Frame(PACKET_TYPE::S2C_VALTAN_DECISION_TRACE_RESPONSE, writer.Get_Buffer()))
	{
		m_SessionManager.Request_SessionClose(sessionId);
	}
}

// 준비 시작 때 캡처한 참여 세션·바인딩·룸 집합과 현재 세대가 계속 같은지 검사한다.
// 룸 worker의 트랜잭션 상태를 읽으며 세션 맵은 잠금으로 보호한다. 차이가 있으면 확정하지 않고 이유를 돌려준다.
// 호출 · CGameData_Manager::Commit_DataRevisionTransaction, CGameData_Manager::Update_GameData
bool CGameData_Manager::Validate_DataRevisionTransactionMembership(const CRoom_Manager& rooms, string& status)
{
	if (!m_DataRevisionTransaction.Is_Active())
	{
		status = "Data revision transaction is inactive";
		return false;
	}

	scoped_lock lock{m_SessionManager.m_SessionsMutex};

	// 판단 1. 준비할 때의 활성 버전이 이미 바뀌었으면 세션과 방의 명단이 같아도 그 거래를 확정할 수 없다. 후보가 어느 게시본을 바꿀지 다시 확인한다.
	if (nullptr == m_pActiveGameplayGeneration ||
		m_pActiveGameplayGeneration->Get_ActiveRevision() != m_DataRevisionTransaction.Request.BaseRevision ||
		m_ActiveGameplayBootstrapContentRevision != m_DataRevisionTransaction.BaseBootstrapContentRevision ||
		m_ActiveNonValtanGameplayRevision != m_DataRevisionTransaction.BaseNonValtanGameplayRevision ||
		m_ActiveNonValtanGameplayRevision != m_DataRevisionTransaction.CandidateNonValtanGameplayRevision)
	{
		status = "Process active gameplay generation changed during prepare";
		return false;
	}

	if (m_SessionManager.Count_BoundSessionsLocked() != m_DataRevisionTransaction.Participants.size())
	{
		status = "Bound data revision participant set changed during prepare";
		return false;
	}

	for (const DATA_REVISION_PARTICIPANT& participant : m_DataRevisionTransaction.Participants)
	{
		if (!m_SessionManager.Matches_BoundSessionLocked(
				participant.iSessionId,
				participant.pSession,
				participant.eWorldId,
				participant.pSimulation))
		{
			status = "Data revision participant disconnected or changed rooms";
			return false;
		}
	}

	// 참여 세션 수만 같아도 private arena나 경기 룸이 교체될 수 있다.
	// 실제 프로세스 소유 룸 포인터 집합도 준비 당시와 대조한다.
	set<const CGameRoom*> currentRooms;

	for (const auto& room : rooms.Collect_SimulationsLocked())
	{
		currentRooms.insert(room.get());
	}

	if (currentRooms.size() != m_DataRevisionTransaction.Simulations.size())
	{
		status = "Process gameplay room set changed during prepare";
		return false;
	}

	for (const auto& room : m_DataRevisionTransaction.Simulations)
	{
		if (nullptr == room || !currentRooms.contains(room.get()))
		{
			status = "Prepared gameplay room is no longer process-owned";
			return false;
		}
	}

	status.clear();

	return true;
}

// 활성 트랜잭션을 먼저 지역 값으로 옮겨 비활성화하고 준비된 룸을 취소한다.
// 아직 응답하지 않은 참여자는 10초 tombstone으로 기록해 이미 전송된 응답 하나를 안전하게 소모한다.
// 세션 알림에는 현재 활성 revision을 사용하고 송신 실패는 해당 세션 종료로 정리한다.
// 주요 호출 · CGameData_Manager::Commit_DataRevisionTransaction, CGameData_Manager::Stop_Transactions
void CGameData_Manager::Abort_DataRevisionTransaction(string reason)
{
	if (!m_DataRevisionTransaction.Is_Active())
	{
		return;
	}

	DATA_REVISION_TRANSACTION transaction = std::move(m_DataRevisionTransaction);

	m_DataRevisionTransaction = {};

	// 취소 직전에 클라이언트가 이미 보낸 응답은 네트워크에서 늦게 도착할 수 있다.
	// 응답을 기다리던 참여자만 제한된 수·수명의 기록으로 남긴다.
	const auto tombstoneExpiry = std::chrono::steady_clock::now() + std::chrono::seconds(10);

	// 판단 1. 취소 시점에 아직 응답하지 않은 참가자만 별도로 기억한다. 이미 전송한 응답이 뒤늦게 도착해도 다음 거래의 응답으로 처리하지 않게 한다.
	for (const DATA_REVISION_PARTICIPANT& participant : transaction.Participants)
	{
		if (participant.hasResponded)
		{
			continue;
		}

		auto existing = m_DataRevisionResponseTombstones.begin();

		for (; existing != m_DataRevisionResponseTombstones.end(); ++existing)
		{
			const DATA_REVISION_RESPONSE_TOMBSTONE& tombstone = *existing;

			if (tombstone.iSessionId == participant.iSessionId &&
				tombstone.iTransactionSequence == transaction.Request.iTransactionSequence &&
				tombstone.CandidateRevision == transaction.Request.CandidateRevision)
			{
				break;
			}
		}

		if (m_DataRevisionResponseTombstones.end() != existing)
		{
			existing->ExpiresAt = tombstoneExpiry;
			continue;
		}

		if (m_DataRevisionResponseTombstones.size() >= MAX_DATA_REVISION_RESPONSE_TOMBSTONES)
		{
			m_DataRevisionResponseTombstones.pop_front();
		}

		m_DataRevisionResponseTombstones.push_back(
			{participant.iSessionId,
			 transaction.Request.iTransactionSequence,
			 transaction.Request.CandidateRevision,
			 transaction.Request.iRequiredPresentationLaneMask,
			 tombstoneExpiry});
	}

	for (const auto& simulation : transaction.Simulations)
	{
		if (nullptr != simulation)
		{
			simulation->Abort_GameplayGeneration(transaction.Request.iTransactionSequence);
		}
	}

	GameplayDataRevision activeRevision = transaction.Request.BaseRevision;
	{
		scoped_lock lock{m_SessionManager.m_SessionsMutex};

		if (nullptr != m_pActiveGameplayGeneration)
		{
			activeRevision = m_pActiveGameplayGeneration->Get_ActiveRevision();
		}
	}

	if (reason.empty())
	{
		reason = "Data revision transaction aborted";
	}

	for (const DATA_REVISION_PARTICIPANT& participant : transaction.Participants)
	{
		if (!Send_DataRevisionResult(
				participant.pSession,
				transaction.Request,
				DATA_REVISION_RESULT::ABORTED,
				activeRevision,
				reason))
		{
			m_SessionManager.Request_SessionClose(participant.iSessionId);
		}
	}
}

// 룸 worker의 tick 경계에서 전 룸 사전검사 → 디스크 후보 포인터 → 참여 집합 재검사 → 전 룸 교체를 수행한다.
// 디스크 I/O 동안 세션 맵 잠금은 풀며, 재검사 실패면 디스크 base 복구 후 취소한다.
// 일부 룸이 교체된 뒤의 실패나 재검사 후 base 복구 실패는 정상 ABORT로 숨길 수 없어 프로세스를 종료한다.
// 호출 · CGameData_Manager::Update_GameData
bool CGameData_Manager::Commit_DataRevisionTransaction(const CRoom_Manager& rooms)
{
	if (!m_DataRevisionTransaction.Is_Active())
	{
		return false;
	}

	string status;

	if (!Validate_DataRevisionTransactionMembership(rooms, status))
	{
		Abort_DataRevisionTransaction(std::move(status));
		return false;
	}

	RUNTIME_ACTIVE_GAMEPLAY_GENERATION baseRuntime{};
	baseRuntime.eSource = m_isActiveGameplayGenerationFromCandidate
							  ? RUNTIME_GAMEPLAY_GENERATION_SOURCE::CANDIDATE
							  : RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE;
	baseRuntime.Revision = m_DataRevisionTransaction.Request.BaseRevision;
	baseRuntime.BootstrapContentRevision = m_DataRevisionTransaction.BaseBootstrapContentRevision;
	baseRuntime.NonValtanGameplayRevision = m_DataRevisionTransaction.BaseNonValtanGameplayRevision;
	RUNTIME_ACTIVE_GAMEPLAY_GENERATION candidateRuntime{};
	candidateRuntime.eSource = RUNTIME_GAMEPLAY_GENERATION_SOURCE::CANDIDATE;
	candidateRuntime.Revision = m_DataRevisionTransaction.Request.CandidateRevision;
	candidateRuntime.BootstrapContentRevision = m_DataRevisionTransaction.CandidateBootstrapContentRevision;
	candidateRuntime.NonValtanGameplayRevision = m_DataRevisionTransaction.CandidateNonValtanGameplayRevision;

	bool stageSucceeded = true;
	{
		// 전 룸의 확정 사전검사 동안 등록을 막는다.
		// 영속 포인터 I/O는 이 잠금을 해제한 뒤 수행한다.
		scoped_lock lock{m_SessionManager.m_SessionsMutex};

		if (nullptr == m_pActiveGameplayGeneration ||
			m_pActiveGameplayGeneration->Get_ActiveRevision() != m_DataRevisionTransaction.Request.BaseRevision)
		{
			status = "Process active generation changed before room commit";
			stageSucceeded = false;
		}

		for (const auto& simulation : m_DataRevisionTransaction.Simulations)
		{
			if (!stageSucceeded)
			{
				break;
			}

			string roomStatus;

			if (nullptr == simulation || !simulation->Stage_GameplayGeneration(
											 m_DataRevisionTransaction.Request.iTransactionSequence,
											 m_DataRevisionTransaction.Request.BaseRevision,
											 m_DataRevisionTransaction.pCandidateGeneration,
											 roomStatus))
			{
				status = roomStatus.empty() ? "A process gameplay room rejected generation stage" : roomStatus;
				stageSucceeded = false;
			}
		}

		if (!stageSucceeded)
		{
			for (const auto& simulation : m_DataRevisionTransaction.Simulations)
			{
				if (nullptr != simulation)
				{
					simulation->Abort_GameplayGeneration(m_DataRevisionTransaction.Request.iTransactionSequence);
				}
			}
		}
	}

	if (!stageSucceeded)
	{
		Abort_DataRevisionTransaction(std::move(status));
		return false;
	}

	const std::filesystem::path runtimeRoot = Resolve_RuntimeActiveGameplayRoot();

	// 세션 맵 잠금 밖에서 디스크를 쓴다. 완료 뒤에는 메모리 참여 집합을 다시 확인해야 한다.
	bool durablePointerPromoted = false;

	// 판단 1. 활성 세대 영속화가 켜진 서버에서는 디스크의 복구 포인터까지 갱신해야 전환을 확정할 수 있다. 메모리의 준비 완료만으로 완료 응답을 보내지 않는다.
	if (m_isRuntimeActivePersistenceEnabled)
	{
		// 판단 1-1. 활성 포인터 저장이 실패하면 참여 룸에 준비해 둔 세대를 취소한 뒤 실패를 반환한다. 성공한 디스크 전환으로 전제하고 참가자를 진행시키지 않는다.
		if (!Persist_RuntimeGameplayActivation(
				runtimeRoot,
				m_DataRevisionTransaction.Request.iTransactionSequence,
				baseRuntime,
				candidateRuntime,
				status))
		{
			for (const auto& simulation : m_DataRevisionTransaction.Simulations)
			{
				if (nullptr != simulation)
				{
					simulation->Abort_GameplayGeneration(m_DataRevisionTransaction.Request.iTransactionSequence);
				}
			}

			Abort_DataRevisionTransaction(
				status.empty() ? "Runtime active pointer promotion failed" : std::move(status));
			return false;
		}

		durablePointerPromoted = true;
	}

	bool cohortStillExact = true;
	{
		// 프로세스 전체 룸의 tick 경계에서 세대를 공개한다. 디스크 I/O 뒤 등록을 막고
		// 참여 집합을 재검사한 다음 준비한 포인터를 교체한다. 파일·소켓 I/O는 잠금 밖에서 처리한다.
		scoped_lock lock{m_SessionManager.m_SessionsMutex};

		if (nullptr == m_pActiveGameplayGeneration ||
			m_pActiveGameplayGeneration->Get_ActiveRevision() != m_DataRevisionTransaction.Request.BaseRevision ||
			m_ActiveGameplayBootstrapContentRevision != m_DataRevisionTransaction.BaseBootstrapContentRevision ||
			m_ActiveNonValtanGameplayRevision != m_DataRevisionTransaction.BaseNonValtanGameplayRevision)
		{
			cohortStillExact = false;
			status = "Process active generation changed during durable promotion";
		}

		if (m_SessionManager.Count_BoundSessionsLocked() != m_DataRevisionTransaction.Participants.size())
		{
			cohortStillExact = false;
			status = "Bound participant set changed during durable promotion";
		}

		for (const DATA_REVISION_PARTICIPANT& participant : m_DataRevisionTransaction.Participants)
		{
			if (!m_SessionManager.Matches_BoundSessionLocked(
					participant.iSessionId,
					participant.pSession,
					participant.eWorldId,
					participant.pSimulation))
			{
				cohortStillExact = false;
				status = "Prepared participant changed during durable promotion";
				break;
			}
		}

		set<const CGameRoom*> currentRooms;

		for (const auto& room : rooms.Collect_SimulationsLocked())
		{
			currentRooms.insert(room.get());
		}

		if (currentRooms.size() != m_DataRevisionTransaction.Simulations.size())
		{
			cohortStillExact = false;
			status = "Process room set changed during durable promotion";
		}

		for (const auto& simulation : m_DataRevisionTransaction.Simulations)
		{
			if (nullptr == simulation || !currentRooms.contains(simulation.get()))
			{
				cohortStillExact = false;
				status = "Prepared room left during durable promotion";
				break;
			}
		}

		if (!cohortStillExact)
		{
			for (const auto& simulation : m_DataRevisionTransaction.Simulations)
			{
				if (nullptr != simulation)
				{
					simulation->Abort_GameplayGeneration(m_DataRevisionTransaction.Request.iTransactionSequence);
				}
			}
		}
		else
		{
			for (const auto& simulation : m_DataRevisionTransaction.Simulations)
			{
				if (!simulation->Commit_GameplayGeneration(m_DataRevisionTransaction.Request.iTransactionSequence))
				{
					// 영속화 사용 시 디스크는 이미 새 세대를 가리킨다. 룸별 메모리 세대가 갈린
					// 상태를 ABORT로 숨기지 않고 중단해 재시작 복구가 디스크 세대를 선택하게 한다.
					std::cerr << "FATAL: partial gameplay generation commit" << '\n';
					std::terminate();
				}
			}

			m_pActiveGameplayGeneration = m_DataRevisionTransaction.pCandidateGeneration;
			m_ActiveGameplayBootstrapContentRevision = m_DataRevisionTransaction.CandidateBootstrapContentRevision;
			m_ActiveNonValtanGameplayRevision = m_DataRevisionTransaction.CandidateNonValtanGameplayRevision;
			m_isActiveGameplayGenerationFromCandidate = true;
		}
	}

	// 판단 2. 디스크 쓰기 중 연결이나 룸 구성이 바뀌면 새 메모리 세대를 공개하지 않는다.
	// 이미 교체한 포인터는 base로 보상하고, 보상 실패는 프로세스를 중단해 숨기지 않는다.
	if (!cohortStillExact)
	{
		if (durablePointerPromoted)
		{
			string rollbackStatus;

			if (!Rollback_RuntimeGameplayActivation(runtimeRoot, baseRuntime, rollbackStatus))
			{
				std::cerr << "FATAL: runtime gameplay pointer rollback failed: " << rollbackStatus << '\n';
				std::terminate();
			}
		}

		Abort_DataRevisionTransaction(std::move(status));
		return false;
	}

	if (durablePointerPromoted)
	{
		Complete_RuntimeGameplayActivation(runtimeRoot);
	}

	DATA_REVISION_TRANSACTION transaction = std::move(m_DataRevisionTransaction);

	m_DataRevisionTransaction = {};

	const GameplayDataRevision committedRevision = transaction.pCandidateGeneration->Get_ActiveRevision();

	for (const DATA_REVISION_PARTICIPANT& participant : transaction.Participants)
	{
		if (!Send_DataRevisionResult(
				participant.pSession,
				transaction.Request,
				DATA_REVISION_RESULT::COMMITTED,
				committedRevision,
				{}))
		{
			m_SessionManager.Request_SessionClose(participant.iSessionId);
		}
	}

	return true;
}

auto CGameData_Manager::Remove_ExpiresAt(
	deque<DATA_REVISION_RESPONSE_TOMBSTONE>& entries, const std::chrono::steady_clock::time_point now)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& tombstone = *it;

		// 판단 1. 취소된 거래의 응답을 기억할 기한이 지나면 해당 기록을 버린다. 이후 거래가 오래된 답변을 기다리지 않게 한다.
		if (tombstone.ExpiresAt <= now)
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

bool CGameData_Manager::Matches_Status(
	SERVER_CONTROL_EVENT& event,
	const LostArk::Shared::C2S_DATA_REVISION_PREPARE_RESPONSE& response,
	const DATA_REVISION_RESPONSE_TOMBSTONE& identity)
{
	const bool validReady = DATA_REVISION_PREPARE_STATUS::READY == response.eStatus &&
							(response.iPreparedPresentationLaneMask & identity.iRequiredPresentationLaneMask) ==
								identity.iRequiredPresentationLaneMask &&
							0u == (response.iFailedPresentationLaneMask & identity.iRequiredPresentationLaneMask);
	const bool validNack = DATA_REVISION_PREPARE_STATUS::NACK == response.eStatus;

	return (validReady || validNack) && identity.iSessionId == event.iSessionId &&
		   identity.iTransactionSequence == response.iTransactionSequence &&
		   identity.CandidateRevision == response.CandidateRevision &&
		   identity.iRequiredPresentationLaneMask == response.iRequiredPresentationLaneMask;
}

auto CGameData_Manager::Find_Status(
	deque<DATA_REVISION_RESPONSE_TOMBSTONE>& entries,
	SERVER_CONTROL_EVENT& event,
	const LostArk::Shared::C2S_DATA_REVISION_PREPARE_RESPONSE& response)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& identity = *it;

		if (Matches_Status(event, response, identity))
		{
			return it;
		}
	}

	return std::end(entries);
}

bool CGameData_Manager::Is_IsReady(const DATA_REVISION_PARTICIPANT& participant)
{
	return participant.isReady;
}

// 매 fixed step 앞에서 수신 제어 큐를 지역 큐로 옮겨 처리하고 numeric worker 완료를 반영한다.
// 발탄 준비 응답은 캡처된 참여자·세대·lane과 대조하며, 전원 준비·동일 멤버십·기한 조건을 만족해야 확정한다.
// 수신 worker가 게임플레이 세대를 직접 교체하지 않게 하는 단일 진행 지점이다.
// 호출 · CServerApp::Update_FixedTick(ServerApp.cpp)
void CGameData_Manager::Update_GameData(const CRoom_Manager& rooms)
{
	Advance_NumericBalanceTransaction(rooms);

	// 공유 큐를 빠르게 비운 뒤 잠금 밖에서 처리한다. 처리 중 도착한 이벤트는 다음 fixed step으로 남는다.
	deque<SERVER_CONTROL_EVENT> events;
	{
		scoped_lock lock{m_ServerControlMutex};
		events.swap(m_ServerControlEvents);
	}
	const auto now = std::chrono::steady_clock::now();

	m_DataRevisionResponseTombstones.erase(
		Remove_ExpiresAt(m_DataRevisionResponseTombstones, now),
		m_DataRevisionResponseTombstones.end());

	for (SERVER_CONTROL_EVENT& event : events)
	{
		// 판단 1. 저장 중 미룬 입장은 아직 pause 상태면 다시 큐에 남기고, 해제되면 원래 프레임 경로로 검증한다.
		if (event.eKind == SERVER_CONTROL_EVENT_KIND::BALANCE_DEFERRED_ENTRY)
		{
			m_Events.On_Frame(event.iSessionId, event.DeferredEntry);
			continue;
		}

		if (event.eKind == SERVER_CONTROL_EVENT_KIND::BALANCE_QUERY ||
			event.eKind == SERVER_CONTROL_EVENT_KIND::BALANCE_PATCH)
		{
			Process_NumericBalanceEvent(event);
			continue;
		}

		if (SERVER_CONTROL_EVENT_KIND::VALTAN_DECISION_TRACE_QUERY == event.eKind)
		{
			Process_ValtanDecisionTraceQuery(event.iSessionId, event.DecisionTraceQuery);
			continue;
		}

		// 판단 2. 연결이 끊긴 세션이 준비 명단 안에 있다면 전원 준비 조건이 더는 성립하지 않는다. 다른 방 세션의 종료와 구분해 진행 중 전환을 정리한다.
		if (SERVER_CONTROL_EVENT_KIND::SESSION_DISCONNECTED == event.eKind)
		{
			if (m_DataRevisionTransaction.Is_Active() &&
				(std::ranges::find(
					 m_DataRevisionTransaction.Participants,
					 event.iSessionId,
					 &CGameData_Manager::DATA_REVISION_PARTICIPANT::iSessionId) !=
				 m_DataRevisionTransaction.Participants.end()))
			{
				Abort_DataRevisionTransaction("A prepared client disconnected before commit");
			}

			continue;
		}

		// 판단 3. 진행 중인 세대 승인의 응답은 캡처한 참여자와 sequence·revision·lane 전체를 대조한다.
		// 활성 승인이 없을 때는 중단된 승인에 남긴 tombstone과 일치하는 늦은 응답 한 번만 허용한다.
		if (SERVER_CONTROL_EVENT_KIND::DATA_REVISION_RESPONSE == event.eKind)
		{
			const C2S_DATA_REVISION_PREPARE_RESPONSE& response = event.RevisionResponse;

			if (!m_DataRevisionTransaction.Is_Active())
			{
				const auto answeredAbortedTransaction = Find_Status(m_DataRevisionResponseTombstones, event, response);

				if (m_DataRevisionResponseTombstones.end() == answeredAbortedTransaction)
				{
					m_SessionManager.Request_SessionClose(event.iSessionId);
				}
				else
				{
					// 전송 당시 유효했던 늦은 응답 하나만 소모한다. 이후 중복 응답은
					// 요청하지 않은 응답이므로 기존 정책대로 세션을 종료한다.
					m_DataRevisionResponseTombstones.erase(answeredAbortedTransaction);
				}

				continue;
			}

			auto participant = m_DataRevisionTransaction.Participants.begin();

			for (; participant != m_DataRevisionTransaction.Participants.end(); ++participant)
			{
				const DATA_REVISION_PARTICIPANT& value = *participant;

				if (value.iSessionId == event.iSessionId)
				{
					break;
				}
			}

			if (m_DataRevisionTransaction.Participants.end() == participant || participant->hasResponded ||
				response.iTransactionSequence != m_DataRevisionTransaction.Request.iTransactionSequence ||
				response.CandidateRevision != m_DataRevisionTransaction.Request.CandidateRevision ||
				response.iRequiredPresentationLaneMask !=
					m_DataRevisionTransaction.Request.iRequiredPresentationLaneMask)
			{
				Abort_DataRevisionTransaction("Duplicate, stale, or mismatched client prepare response");
				m_SessionManager.Request_SessionClose(event.iSessionId);
				continue;
			}

			participant->hasResponded = true;

			if (DATA_REVISION_PREPARE_STATUS::NACK == response.eStatus)
			{
				Abort_DataRevisionTransaction(
					response.strReason.empty() ? "A client rejected the candidate presentation generation"
											   : response.strReason);
				continue;
			}

			const uint32_t required = m_DataRevisionTransaction.Request.iRequiredPresentationLaneMask;

			if ((response.iPreparedPresentationLaneMask & required) != required ||
				0u != (response.iFailedPresentationLaneMask & required))
			{
				Abort_DataRevisionTransaction("Client READY did not prepare every required presentation lane");
				m_SessionManager.Request_SessionClose(event.iSessionId);
				continue;
			}

			participant->isReady = true;
			continue;
		}

		if (SERVER_CONTROL_EVENT_KIND::DATA_REVISION_REQUEST != event.eKind)
		{
			continue;
		}

		// 판단 4. 기존 세대 교체 또는 수치 교체가 진행 중이면 새 요청을 겹쳐 시작할 수 없다. 같은 요청자의 동일 회차 재전송인지 먼저 대조해 다른 신규 요청과 구별한다.
		if (m_DataRevisionTransaction.Is_Active() || m_NumericBalanceRequester != INVALID_SESSION_ID)
		{
			const bool exactDuplicate =
				m_DataRevisionTransaction.iRequesterSessionId == event.iSessionId &&
				m_DataRevisionTransaction.Request.iTransactionSequence == event.RevisionRequest.iTransactionSequence &&
				m_DataRevisionTransaction.Request.CandidateRevision == event.RevisionRequest.CandidateRevision;

			if (exactDuplicate)
			{
				continue;
			}

			shared_ptr<CClientSession> requester;
			GameplayDataRevision active{};
			{
				scoped_lock lock{m_SessionManager.m_SessionsMutex};
				requester = m_SessionManager.Find_SessionLocked(event.iSessionId);

				if (nullptr != m_pActiveGameplayGeneration)
				{
					active = m_pActiveGameplayGeneration->Get_ActiveRevision();
				}
			}

			if (active.Is_Valid() && event.RevisionRequest.CandidateRevision != active &&
				!Send_DataRevisionResult(
					requester,
					event.RevisionRequest,
					DATA_REVISION_RESULT::ABORTED,
					active,
					"Another gameplay data revision transaction is active"))
			{
				m_SessionManager.Request_SessionClose(event.iSessionId);
			}

			continue;
		}

		DATA_REVISION_TRANSACTION staged{};
		staged.iRequesterSessionId = event.iSessionId;
		staged.Request = event.RevisionRequest;
		staged.pCandidateGeneration = std::move(event.pCandidateGeneration);
		staged.BaseBootstrapContentRevision = event.BaseBootstrapContentRevision;
		staged.CandidateBootstrapContentRevision = event.CandidateBootstrapContentRevision;
		staged.BaseNonValtanGameplayRevision = event.BaseNonValtanGameplayRevision;
		staged.CandidateNonValtanGameplayRevision = event.CandidateNonValtanGameplayRevision;
		string beginStatus;
		{
			scoped_lock lock{m_SessionManager.m_SessionsMutex};
			const auto requesterSession = m_SessionManager.m_Sessions.find(event.iSessionId);
			const auto requesterBinding = m_SessionManager.m_GameplayBindingBySessionId.find(event.iSessionId);

			if (m_SessionManager.m_Sessions.end() == requesterSession ||
				m_SessionManager.m_GameplayBindingBySessionId.end() == requesterBinding ||
				WORLD_ID::VALTAN_ARENA != requesterBinding->second.eWorldId ||
				nullptr == requesterBinding->second.pSimulation)
			{
				beginStatus = "Data revision requester left Valtan Arena";
			}
			else if (
				nullptr == m_pActiveGameplayGeneration ||
				m_pActiveGameplayGeneration->Get_ActiveRevision() != staged.Request.BaseRevision)
			{
				beginStatus = "Data revision base is no longer process active";
			}
			else if (
				!staged.BaseBootstrapContentRevision.Is_Valid() ||
				!staged.CandidateBootstrapContentRevision.Is_Valid() ||
				m_ActiveGameplayBootstrapContentRevision != staged.BaseBootstrapContentRevision)
			{
				beginStatus = "Candidate bootstrap baseline is no longer process active";
			}
			else if (
				!staged.BaseNonValtanGameplayRevision.Is_Valid() ||
				!staged.CandidateNonValtanGameplayRevision.Is_Valid() ||
				m_ActiveNonValtanGameplayRevision != staged.BaseNonValtanGameplayRevision ||
				m_ActiveNonValtanGameplayRevision != staged.CandidateNonValtanGameplayRevision)
			{
				beginStatus = "Candidate changes gameplay outside allowedDomains VALTAN_BOSS";
			}
			else if (
				nullptr == staged.pCandidateGeneration ||
				staged.pCandidateGeneration->Get_ActiveRevision() != staged.Request.CandidateRevision)
			{
				beginStatus = "Admitted candidate parent revision is inconsistent";
			}
			else
			{
				// 세션 맵 잠금 안에서 승인 참여자와 적용할 모든 룸의 강한 참조를 고정한다.
				// 응답 대기 중 실제 binding이나 룸 집합이 바뀌면 뒤의 멤버십 재검사가 전체 확정을 거부한다.
				staged.Participants.reserve(m_SessionManager.m_GameplayBindingBySessionId.size());

				for (const auto& [participantId, binding] : m_SessionManager.m_GameplayBindingBySessionId)
				{
					const auto sessionIter = m_SessionManager.m_Sessions.find(participantId);

					if (m_SessionManager.m_Sessions.end() == sessionIter || nullptr == binding.pSimulation)
					{
						continue;
					}

					DATA_REVISION_PARTICIPANT participant{};
					participant.iSessionId = participantId;
					participant.eWorldId = binding.eWorldId;
					participant.pSession = sessionIter->second;
					participant.pSimulation = binding.pSimulation;
					staged.Participants.push_back(std::move(participant));
				}

				std::ranges::sort(staged.Participants, {}, &CGameData_Manager::DATA_REVISION_PARTICIPANT::iSessionId);
				staged.Simulations = rooms.Collect_SimulationsLocked();

				const bool requesterParticipates =
					(std::ranges::find(
						 staged.Participants,
						 event.iSessionId,
						 &CGameData_Manager::DATA_REVISION_PARTICIPANT::iSessionId) != staged.Participants.end());

				if (!requesterParticipates || staged.Simulations.empty())
				{
					beginStatus = "Data revision participant or room set is empty";
				}
			}
		}

		// 판단 5. 새 전환 준비 중 오류 문구가 생겼으면 현재 세대를 기준으로 요청자에게 실패를 돌려준다. 참여자를 준비 완료로 등록하는 경로로 진행하지 않는다.
		if (!beginStatus.empty())
		{
			shared_ptr<CClientSession> requester;
			GameplayDataRevision active = staged.Request.BaseRevision;
			{
				scoped_lock lock{m_SessionManager.m_SessionsMutex};
				requester = m_SessionManager.Find_SessionLocked(event.iSessionId);

				if (nullptr != m_pActiveGameplayGeneration)
				{
					active = m_pActiveGameplayGeneration->Get_ActiveRevision();
				}
			}

			if (active == staged.Request.CandidateRevision ||
				!Send_DataRevisionResult(requester, staged.Request, DATA_REVISION_RESULT::ABORTED, active, beginStatus))
			{
				m_SessionManager.Request_SessionClose(event.iSessionId);
			}

			continue;
		}

		// 준비 요청은 무기한 대기하지 않는다. 캡처한 참여자 전원의 응답과 멤버십을
		// 제한 시간 안에 만족해야만 아래의 tick 경계 확정으로 진행한다.
		staged.Deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
		m_DataRevisionTransaction = std::move(staged);
		bool prepareSent = true;

		for (const DATA_REVISION_PARTICIPANT& participant : m_DataRevisionTransaction.Participants)
		{
			if (!Send_DataRevisionPrepare(participant.pSession, m_DataRevisionTransaction.Request))
			{
				prepareSent = false;
				m_SessionManager.Request_SessionClose(participant.iSessionId);
				break;
			}
		}

		if (!prepareSent)
		{
			Abort_DataRevisionTransaction("A participant could not receive the prepare message");
		}
	}

	if (!m_DataRevisionTransaction.Is_Active())
	{
		return;
	}

	// 이번 큐의 응답을 모두 소비한 뒤 멤버십과 기한을 다시 검사한다.
	// 전원이 READY여도 기한이 지났으면 중단하며, 검사를 통과한 경우에만 다음 룸 tick 전에 확정한다.
	string membershipStatus;

	if (!Validate_DataRevisionTransactionMembership(rooms, membershipStatus))
	{
		Abort_DataRevisionTransaction(std::move(membershipStatus));
		return;
	}

	if (std::chrono::steady_clock::now() >= m_DataRevisionTransaction.Deadline)
	{
		Abort_DataRevisionTransaction("Data revision prepare timed out before every client was ready");
		return;
	}

	const bool allReady = std::all_of(
		m_DataRevisionTransaction.Participants.begin(),
		m_DataRevisionTransaction.Participants.end(),
		Is_IsReady);

	if (allReady)
	{
		(void)Commit_DataRevisionTransaction(rooms);
	}
}

// 디스크 확정 중인 수치 저장을 마무리하고, 남은 세대 승인 참여자에게 중단을 알린다.
// 호출 · CServerApp::Shutdown(ServerApp.cpp)
void CGameData_Manager::Stop_Transactions(const CRoom_Manager& rooms)
{
	// 판단 1. 수치 저장 worker도 합류한 다음 처리 결과를 소비한다. 준비만 하던 후보는 취소하고
	// 디스크 저장 중이던 작업은 실제 성공 여부에 따라 메모리 확정·취소를 마무리한다.
	if (m_NumericBalanceWorker.valid())
	{
		if (m_NumericBalanceWorker.wait_for(std::chrono::seconds(30)) != std::future_status::ready)
		{
			std::cerr << "Numeric save worker did not stop within the shutdown deadline.\n";
			::ExitProcess(ERROR_TIMEOUT);
		}

		// 판단 1-1. 디스크 저장 단계까지 진행한 작업은 프로세스 메모리를 버리기 전에 결과를 확정한다.
		if (m_NumericBalancePersisting)
		{
			Advance_NumericBalanceTransaction(rooms);
		}
		else
		{
			(void)m_NumericBalanceWorker.get();
			Finish_NumericBalanceTransaction(false, "Server stopped before saving");
		}
	}

	Abort_DataRevisionTransaction("Server shutdown aborted data revision prepare");
}

NS_END
