#include "GameData_Manager.h"
#include "Server_Defines.h"
#include "Room_Manager.h"
#include "Session_Manager.h"
#include "ServerGameplayFile.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"

using namespace LostArk::Server::ServerGameplayFile;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 수치 저장 차단과 실제 입장을 같은 잠금 안에서 결정한다. 보류한 원본 프레임은 승인 완료 후 원래 검증 경로로 재처리한다.
void CGameData_Manager::Admit_WorldEntry(
	CRoom_Manager& rooms,
	const SESSION_ID sessionId,
	const LostArk::Shared::PACKET_FRAME& frame,
	LostArk::Shared::C2S_ENTER_WORLD enterWorld)
{
	// 수치 저장의 디스크 단계에서는 신규 입장 원본 프레임을 소유하는 제어 이벤트로 미룬다.
	// 해제 뒤 같은 수신 검증 경로로 다시 처리해 이전 세대로 입장하는 것을 막는다.
	unique_lock numericAdmissionLock{m_DataRevisionAdmissionMutex};

	// 판단 1. 수치 저장이 입장을 잠시 막고 있으면 원래 요청 프레임을 제어 큐에 보관한다. 저장 후 같은 입장 검증을 다시 거치게 한다.
	if (m_NumericAdmissionPaused)
	{
		CGameData_Manager::SERVER_CONTROL_EVENT event;
		event.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::BALANCE_DEFERRED_ENTRY;
		event.iSessionId = sessionId;
		event.DeferredEntry = frame;

		if (!Queue_ServerControlEvent(std::move(event)))
		{
			m_SessionManager.Request_SessionClose(sessionId);
		}

		return;
	}

	const shared_ptr<CGameRoom> targetSimulation = rooms.Acquire_EntrySimulation(sessionId, enterWorld.eWorldId);

	if (nullptr == targetSimulation)
	{
		m_SessionManager.Request_SessionClose(
			sessionId,
			SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED,
			0,
			"entry simulation acquisition failed");
		return;
	}

	SESSION_DIAGNOSTIC_REASON failureReason = SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED;
	int nativeErrorCode = 0;
	string failureContext;

	if (!rooms.Bind_AndEnqueueEntry(
			sessionId,
			enterWorld.eWorldId,
			targetSimulation,
			std::move(enterWorld),
			failureReason,
			nativeErrorCode,
			failureContext))
	{
		m_SessionManager.Request_SessionClose(sessionId, failureReason, nativeErrorCode, failureContext);
	}
}

// 후보와 현재 세대를 같은 세션 바인딩에서 확인한다. 디스크 검증을 통과한 후보만 방 worker의 승인 거래로 넘긴다.
void CGameData_Manager::Prepare_RequestedRevision(
	const SESSION_ID sessionId, const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& request)
{
	shared_ptr<CClientSession> session;
	shared_ptr<CGameRoom> simulation;
	shared_ptr<const CGameplayCatalog> activeGeneration;
	GameplayDataRevision activeBootstrapContentRevision{};
	GameplayDataRevision activeNonValtanGameplayRevision{};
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

		activeGeneration = m_pActiveGameplayGeneration;
		activeBootstrapContentRevision = m_ActiveGameplayBootstrapContentRevision;
		activeNonValtanGameplayRevision = m_ActiveNonValtanGameplayRevision;
	}

	if (nullptr == session || nullptr == simulation || nullptr == activeGeneration)
	{
		m_SessionManager.Request_SessionClose(sessionId);
		return;
	}

	if (request.CandidateRevision == activeGeneration->Get_ActiveRevision())
	{
		// 판단 1. 기존 2단계 확정이 끝난 뒤 재시도 요청의 base는 이전 값일 수 있다.
		// 후보가 이미 활성 세대이면 프로토콜상 ABORTED를 보낼 수 없으므로
		// 동일 요청의 최종 결과인 COMMITTED를 다시 응답한다.
		if (!Send_DataRevisionResult(
				session,
				request,
				DATA_REVISION_RESULT::COMMITTED,
				activeGeneration->Get_ActiveRevision(),
				{}))
		{
			m_SessionManager.Request_SessionClose(sessionId);
		}

		return;
	}
#ifndef _DEBUG
	if (!Send_DataRevisionResult(
			session,
			request,
			DATA_REVISION_RESULT::ABORTED,
			activeGeneration->Get_ActiveRevision(),
			"Release Server rejects gameplay data revision activation"))
	{
		m_SessionManager.Request_SessionClose(sessionId);
	}
	return;
#else
	// 판단 2. 발탄 룸이 아니거나 요청이 전제한 기본 세대가 이미 바뀌었으면 현재 세대로 중단 응답을 보낸다. 오래된 기본값 위에 후보를 겹쳐 적용하지 않는다.
	if (WORLD_ID::VALTAN_ARENA != simulation->Get_WorldId() ||
		request.BaseRevision != activeGeneration->Get_ActiveRevision())
	{
		if (!Send_DataRevisionResult(
				session,
				request,
				DATA_REVISION_RESULT::ABORTED,
				activeGeneration->Get_ActiveRevision(),
				WORLD_ID::VALTAN_ARENA != simulation->Get_WorldId()
					? "Data revision requester is not bound to Valtan Arena"
					: "Data revision base does not match process active generation"))
		{
			m_SessionManager.Request_SessionClose(sessionId);
		}

		return;
	}
	shared_ptr<const CGameplayCatalog> candidateGeneration;
	GameplayDataRevision candidateBootstrapContentRevision{};
	GameplayDataRevision candidateNonValtanGameplayRevision{};
	string admissionStatus;
	{
		scoped_lock admissionLock{m_DataRevisionAdmissionMutex};

		if (!Admit_ValtanCandidateGeneration(
				request,
				activeNonValtanGameplayRevision,
				candidateGeneration,
				candidateBootstrapContentRevision,
				candidateNonValtanGameplayRevision,
				admissionStatus) ||
			!CGameData_Manager::Validate_ValtanHotReloadBaseProfile(
				activeGeneration->Find_Boss("BOSS_VALTAN"),
				nullptr == candidateGeneration ? nullptr : candidateGeneration->Find_Boss("BOSS_VALTAN"),
				admissionStatus))
		{
			candidateGeneration.reset();
		}
	}
	if (nullptr == candidateGeneration)
	{
		if (!Send_DataRevisionResult(
				session,
				request,
				DATA_REVISION_RESULT::ABORTED,
				activeGeneration->Get_ActiveRevision(),
				admissionStatus.empty() ? "Candidate admission failed closed" : admissionStatus))
		{
			m_SessionManager.Request_SessionClose(sessionId);
		}

		return;
	}
	CGameData_Manager::SERVER_CONTROL_EVENT event{};
	event.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::DATA_REVISION_REQUEST;
	event.iSessionId = sessionId;
	event.RevisionRequest = request;
	event.pCandidateGeneration = std::move(candidateGeneration);
	event.BaseBootstrapContentRevision = activeBootstrapContentRevision;
	event.CandidateBootstrapContentRevision = candidateBootstrapContentRevision;
	event.BaseNonValtanGameplayRevision = activeNonValtanGameplayRevision;
	event.CandidateNonValtanGameplayRevision = candidateNonValtanGameplayRevision;
	if (!Queue_ServerControlEvent(std::move(event)))
	{
		if (!Send_DataRevisionResult(
				session,
				request,
				DATA_REVISION_RESULT::ABORTED,
				activeGeneration->Get_ActiveRevision(),
				"Server control ingress is full"))
		{
			m_SessionManager.Request_SessionClose(sessionId);
		}
	}
	return;
#endif
}

// 수신 경계에서 제어 메시지를 판독한다. 인식한 패킷은 거절·종료를 포함해 여기서 처리하며 다른 명령은 룸 라우터로 돌려준다.
bool CGameData_Manager::Handle_ControlFrame(
	const SESSION_ID sessionId, const LostArk::Shared::PACKET_TYPE type, LostArk::Shared::CPacketReader& reader)
{
	// 판단 1. 수치 조회/저장은 게임플레이 명령과 별도인 제어 이벤트다.
	// 수신에서는 메시지만 해석하고 store 접근과 worker 시작은 룸 경계에 맡긴다.
	if (type == PACKET_TYPE::C2S_BALANCE_QUERY || type == PACKET_TYPE::C2S_BALANCE_PATCH)
	{
		CGameData_Manager::SERVER_CONTROL_EVENT event;
		event.iSessionId = sessionId;

		const bool query = type == PACKET_TYPE::C2S_BALANCE_QUERY;
		event.eKind = query ? CGameData_Manager::SERVER_CONTROL_EVENT_KIND::BALANCE_QUERY
							: CGameData_Manager::SERVER_CONTROL_EVENT_KIND::BALANCE_PATCH;

		if (!(query ? Read_Message(reader, event.BalanceQuery) : Read_Message(reader, event.BalancePatch)) ||
			reader.Get_RemainingSize())
		{
			m_SessionManager.Close_MalformedPayload(sessionId, query ? "C2S_BALANCE_QUERY" : "C2S_BALANCE_PATCH");
			return true;
		}

		if (!Queue_ServerControlEvent(std::move(event)))
		{
			m_SessionManager.Request_SessionClose(sessionId);
		}

		return true;
	}

	// 판단 2. 발탄 후보 요청은 디스크를 읽는 admission과 tick에서 수행하는 활성 확정을 분리한다.
	// 현재 세대를 잠금 안에서 복사하고 후보 검증 뒤에는 불변 catalog와 해시를 제어 큐로 넘긴다.
	if (type == PACKET_TYPE::C2S_DATA_REVISION_PREPARE_REQUEST)
	{
		C2S_DATA_REVISION_PREPARE_REQUEST request{};

		if (!Read_Message(reader, request) || 0u != reader.Get_RemainingSize())
		{
			m_SessionManager.Close_MalformedPayload(sessionId, "C2S_DATA_REVISION_PREPARE_REQUEST");
			return true;
		}

		Prepare_RequestedRevision(sessionId, request);
		return true;
	}
	// 판단 2-1. 준비 응답은 본문을 전부 소비한 뒤 세션 소유의 제어 사건으로 넘긴다. 수신 스레드가 즉시 활성 세대를 교체하거나 미완성 응답을 승인할 수 없다.
	else if (type == PACKET_TYPE::C2S_DATA_REVISION_PREPARE_RESPONSE)
	{
		C2S_DATA_REVISION_PREPARE_RESPONSE response{};

		if (!Read_Message(reader, response) || 0u != reader.Get_RemainingSize())
		{
			m_SessionManager.Close_MalformedPayload(sessionId, "C2S_DATA_REVISION_PREPARE_RESPONSE");
			return true;
		}
#ifdef _DEBUG
		CGameData_Manager::SERVER_CONTROL_EVENT event{};
		event.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::DATA_REVISION_RESPONSE;
		event.iSessionId = sessionId;
		event.RevisionResponse = std::move(response);
		if (!Queue_ServerControlEvent(std::move(event)))
		{
			m_SessionManager.Request_SessionClose(sessionId);
		}
#else
		m_SessionManager.Request_SessionClose(sessionId);
#endif
		return true;
	}
	// 판단 2-1-1. 발탄 선택 이력 조회는 일반 플레이 입력과 다른 요청이다. 프레임 형식과 접속 세션 정보를 확인해 룸이 기록한 판단을 조회하는 경로로 전달한다.
	else if (type == PACKET_TYPE::C2S_VALTAN_DECISION_TRACE_QUERY)
	{
		C2S_VALTAN_DECISION_TRACE_QUERY request{};

		if (!Read_Message(reader, request) || 0u != reader.Get_RemainingSize())
		{
			m_SessionManager.Close_MalformedPayload(sessionId, "C2S_VALTAN_DECISION_TRACE_QUERY");
			return true;
		}
#ifdef _DEBUG
		CGameData_Manager::SERVER_CONTROL_EVENT event{};
		event.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::VALTAN_DECISION_TRACE_QUERY;
		event.iSessionId = sessionId;
		event.DecisionTraceQuery = std::move(request);
		if (!Queue_ServerControlEvent(std::move(event)))
		{
			m_SessionManager.Request_SessionClose(sessionId);
		}
#else
		const auto session = m_SessionManager.Find_Session(sessionId);
		S2C_VALTAN_DECISION_TRACE_RESPONSE response{};
		response.iRequestSequence = request.iRequestSequence;
		response.strBossPlacementId = request.strBossPlacementId;
		response.eResult = VALTAN_DECISION_TRACE_QUERY_RESULT::REJECTED_RELEASE_BUILD;
		CPacketWriter writer;
		if (nullptr == session || !Write_Message(writer, response) ||
			!session->Send_Frame(PACKET_TYPE::S2C_VALTAN_DECISION_TRACE_RESPONSE, writer.Get_Buffer()))
		{
			m_SessionManager.Request_SessionClose(sessionId);
		}
#endif
		return true;
	}

	return false;
}

// 연결이 사라졌음을 방 worker에 전달한다. 수신 스레드가 세대 교체의 참여자를 직접 수정하지 않는다.
void CGameData_Manager::Notify_SessionClosed(const SESSION_ID sessionId)
{
	CGameData_Manager::SERVER_CONTROL_EVENT controlEvent{};
	controlEvent.eKind = CGameData_Manager::SERVER_CONTROL_EVENT_KIND::SESSION_DISCONNECTED;
	controlEvent.iSessionId = sessionId;
	(void)Queue_ServerControlEvent(std::move(controlEvent));
}

NS_END
