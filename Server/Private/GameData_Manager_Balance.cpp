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

// 룸 worker 또는 worker 합류 뒤 Shutdown이 요청 결과와 현재 numeric revision을 해당 세션에 보낸다.
// 없는 세션·종료 중 세션은 건너뛰고 직렬화·송신 큐 실패만 종료 요청으로 연결한다.
// 호출 · CGameData_Manager::Finish_NumericBalanceTransaction, CGameData_Manager::Process_NumericBalanceEvent
void CGameData_Manager::Send_NumericBalanceResult(
	const SESSION_ID sessionId,
	const uint32_t sequence,
	const LostArk::Shared::BALANCE_APPLY_RESULT result,
	string reason)
{
	shared_ptr<CClientSession> session;
	{
		scoped_lock lock{m_SessionManager.m_SessionsMutex};
		session = m_SessionManager.Find_SessionLocked(sessionId);
	}

	if (!session || session->Is_Closing())
	{
		return;
	}

	// 판단 1. 거절 사유가 전송 상한을 넘으면 결과 본문을 인코딩할 수 없다. 사유 길이를 맞춰 거래 결과와 현재 수치 버전을 함께 전달한다.
	if (reason.size() > MAX_BALANCE_REASON_BYTES)
	{
		reason.resize(MAX_BALANCE_REASON_BYTES);
	}

	const S2C_BALANCE_RESULT response{sequence, result, m_NumericBalanceStore.Get_NumericRevision(), std::move(reason)};
	CPacketWriter writer;

	if (!Write_Message(writer, response) || !session->Send_Frame(PACKET_TYPE::S2C_BALANCE_RESULT, writer.Get_Buffer()))
	{
		m_SessionManager.Request_SessionClose(sessionId);
	}
}

// 준비 worker가 숫자 변경과 원본 활성 포인터를 검증한다. 예외도 future의 실패 결과로 돌려준다.
// 룸 틱에서 분리한 준비 작업에 넘기는 함수다. 패치 입력과 현재 revision을 확인해 후속 저장 단계가 소비할 후보를 돌려준다.
CGameData_Manager::BALANCE_WORK_RESULT CGameData_Manager::Prepare_NumericBalanceCandidate(
	const CServerBalanceNumericStore& store,
	const LostArk::Shared::C2S_BALANCE_PATCH& request,
	const std::filesystem::path& runtimeRoot,
	const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& runtimeBase)
{
	BALANCE_WORK_RESULT result;

	try
	{
		result.Prepared = std::make_shared<SERVER_BALANCE_PREPARED>();
		result.Succeeded = store.PreparePatch(request, *result.Prepared, result.Failure, result.Status);

		if (result.Succeeded)
		{
			const auto& bytes = result.Prepared->BootstrapBytes;
			result.Succeeded = Hash_BytesSha256(
								   span<const uint8_t>(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()),
								   result.BootstrapRevision) &&
							   Build_NonValtanGameplayRevisionBytes(bytes, result.NonValtanRevision, result.Status);

			// 판단 1. 수치 후보를 만들었고 저장된 활성 경로가 있을 때는 디스크 포인터도 대조한다. 메모리 후보만 맞는 상태로 저장을 진행하지 않는다.
			if (result.Succeeded && !runtimeRoot.empty() && std::filesystem::exists(runtimeRoot))
			{
				bool exists = false;
				vector<uint8_t> pointerBytes;

				if (!ReadOptionalRuntimeGameplayFile(
						runtimeRoot,
						RUNTIME_ACTIVE_POINTER_NAME,
						exists,
						pointerBytes,
						result.Status))
				{
					result.Succeeded = false;
				}
				else if (exists)
				{
					// 영속 포인터가 있으면 준비 시작 때 캡처한 base와 정확히 같은지 확인한다.
					// 다음 raw·비발탄 해시를 반영한 바이트만 후보에 보관하고 여기서는 파일을 쓰지 않는다.
					RUNTIME_ACTIVE_GAMEPLAY_GENERATION disk;

					if (!ParseRuntimeActivePointer(pointerBytes, disk, result.Status) ||
						!RuntimeGenerationEquals(disk, runtimeBase))
					{
						result.Succeeded = false;
						result.Status = "Durable gameplay pointer changed before numeric save";
					}
					else
					{
						auto next = runtimeBase;
						next.BootstrapContentRevision = result.BootstrapRevision;
						next.NonValtanGameplayRevision = result.NonValtanRevision;
						result.Prepared->RuntimeActivePointerPath = runtimeRoot / RUNTIME_ACTIVE_POINTER_NAME;
						result.Prepared->RuntimeActivePointerBaseBytes.assign(
							reinterpret_cast<const char*>(pointerBytes.data()),
							pointerBytes.size());
						result.Prepared->RuntimeActivePointerBytes = BuildRuntimeActivePointerBytes(next);
					}
				}
			}
		}
	}
	catch (const exception& error)
	{
		result.Succeeded = false;
		result.Status = error.what();
	}
	catch (...)
	{
		result.Succeeded = false;
		result.Status = "Numeric candidate validation failed";
	}

	return result;
}

// 룸 worker가 입장한 세션의 수치 조회·저장 요청을 처리한다. 조회는 현재 store의 페이지를 직렬화한다.
// 저장은 base revision과 동시 트랜잭션을 검사한 뒤 store 복사본을 worker로 보내 후보를 준비한다.
// worker는 프로세스 활성 store를 바꾸지 않고 future에 준비 결과·해시·오류를 반환한다.
// 호출 · CGameData_Manager::Update_GameData(GameData_Manager.cpp)
void CGameData_Manager::Process_NumericBalanceEvent(const SERVER_CONTROL_EVENT& event)
{
	const bool query = event.eKind == SERVER_CONTROL_EVENT_KIND::BALANCE_QUERY;
	const auto sequence = query ? event.BalanceQuery.iRequestSequence : event.BalancePatch.iRequestSequence;
	shared_ptr<CClientSession> session;
	shared_ptr<const CGameplayCatalog> active;
	{
		scoped_lock lock{m_SessionManager.m_SessionsMutex};
		const auto found = m_SessionManager.m_Sessions.find(event.iSessionId);
		const auto binding = m_SessionManager.m_GameplayBindingBySessionId.find(event.iSessionId);

		if (found != m_SessionManager.m_Sessions.end() &&
			binding != m_SessionManager.m_GameplayBindingBySessionId.end() && binding->second.pSimulation)
		{
			session = found->second;
		}

		active = m_pActiveGameplayGeneration;
	}

	if (!session || session->Is_Closing())
	{
		Send_NumericBalanceResult(
			event.iSessionId,
			sequence,
			BALANCE_APPLY_RESULT::INVALID_SESSION,
			"Enter a Server world before editing balance");
		return;
	}

	string status;

	// 직전에 완료한 패턴 저작 트랜잭션이 활성 catalog를 교체했을 수 있다.
	if (m_NumericBalanceStore.Get_ActiveGeneration() != active && !m_NumericBalanceStore.Initialize(active, status))
	{
		Send_NumericBalanceResult(event.iSessionId, sequence, BALANCE_APPLY_RESULT::INVALID_CHANGE, status);
		return;
	}

	// 판단 1. 잔액 조회는 변경 요청과 달리 지정 페이지의 현재 스냅샷만 만든다. 질의 번호를 결과에 실어 요청자가 해당 페이지 응답을 구분할 수 있다.
	if (query)
	{
		S2C_BALANCE_SNAPSHOT snapshot;

		if (!m_NumericBalanceStore.BuildSnapshot(sequence, event.BalanceQuery.iPageIndex, snapshot, status))
		{
			Send_NumericBalanceResult(event.iSessionId, sequence, BALANCE_APPLY_RESULT::INVALID_CHANGE, status);
			return;
		}

		CPacketWriter writer;

		if (!Write_Message(writer, snapshot) ||
			!session->Send_Frame(PACKET_TYPE::S2C_BALANCE_SNAPSHOT, writer.Get_Buffer()))
		{
			m_SessionManager.Request_SessionClose(event.iSessionId);
		}

		return;
	}

	if (m_DataRevisionTransaction.Is_Active() || m_NumericBalanceRequester != INVALID_SESSION_ID)
	{
		Send_NumericBalanceResult(
			event.iSessionId,
			sequence,
			BALANCE_APPLY_RESULT::BUSY,
			"Another balance or authored-pattern save is being applied; this draft was not changed");
		return;
	}

	// 판단 2. 편집 화면이 읽었던 numeric revision과 현재 값이 같아야 준비를 시작한다.
	// 다른 저장이 먼저 끝났으면 사용자의 이전 draft를 적용하지 않고 stale 결과를 돌려준다.
	if (event.BalancePatch.BaseNumericRevision != m_NumericBalanceStore.Get_NumericRevision())
	{
		Send_NumericBalanceResult(
			event.iSessionId,
			sequence,
			BALANCE_APPLY_RESULT::STALE_REVISION,
			"Server numbers changed since this draft was read; reload the current values before saving");
		return;
	}

	m_NumericBalanceRequester = event.iSessionId;
	m_NumericBalanceRequestSequence = sequence;

	if (++m_NumericBalanceTransactionSequence == 0u)
	{
		++m_NumericBalanceTransactionSequence;
	}

	m_NumericBalancePersisting = false;

	try
	{
		const auto runtimeRoot =
			m_isRuntimeActivePersistenceEnabled ? Resolve_RuntimeActiveGameplayRoot() : std::filesystem::path{};
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION runtimeBase;
		runtimeBase.eSource = m_isActiveGameplayGenerationFromCandidate
								  ? RUNTIME_GAMEPLAY_GENERATION_SOURCE::CANDIDATE
								  : RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE;
		runtimeBase.Revision = active->Get_ActiveRevision();
		runtimeBase.BootstrapContentRevision = m_ActiveGameplayBootstrapContentRevision;
		runtimeBase.NonValtanGameplayRevision = m_ActiveNonValtanGameplayRevision;

		// std::async가 store·요청·runtime 식별자를 복사한다. worker가 준비하는 catalog·
		// 문서 후보는 공유 활성 상태와 분리되며 결과 shared_ptr는 future를 통해 룸 worker로 돌아온다.
		m_NumericBalanceWorker = std::async(
			std::launch::async,
			&CGameData_Manager::Prepare_NumericBalanceCandidate,
			m_NumericBalanceStore,
			event.BalancePatch,
			runtimeRoot,
			runtimeBase);
	}
	catch (const exception& error)
	{
		Finish_NumericBalanceTransaction(false, error.what());
	}
}

// 모든 방의 stage를 끝낸 후보만 저장한다. 실제 활성화는 완료 결과를 받은 룸 스레드가 수행한다.
// 비동기 저장 작업이 준비된 밸런스 후보와 대상 경로를 받는다. 완료 처리에서는 반환값으로 실제 저장 결과를 판정한다.
CGameData_Manager::BALANCE_WORK_RESULT CGameData_Manager::Persist_NumericBalanceCandidate(
	const CServerBalanceNumericStore& store, const shared_ptr<SERVER_BALANCE_PREPARED>& prepared)
{
	BALANCE_WORK_RESULT result;
	result.Failure = BALANCE_APPLY_RESULT::SAVE_FAILED;

	try
	{
		result.Succeeded = store.PersistPrepared(*prepared, result.Status);
	}
	catch (const exception& error)
	{
		result.Status = error.what();
	}
	catch (...)
	{
		result.Status = "Numeric persistence failed";
	}

	return result;
}

// numeric future를 기다리지 않고 완료 여부만 확인한다. 검증 완료면 전 룸에 후보를 stage하고
// 신규 입장을 잠시 막은 뒤 디스크 저장 worker를 시작한다. 저장 완료면 Finish로 확정/취소를 넘긴다.
// 이 과정의 실패도 Finish로 모아 이미 stage한 룸과 admission 상태를 정리한다.
// 정상 실행에서는 룸 worker가 호출하고 Shutdown도 룸 worker 합류 및 저장 future 완료 대기 뒤 이 경로를 사용한다.
// 호출 · CGameData_Manager::Stop_Transactions(GameData_Manager.cpp), CGameData_Manager::Update_GameData(GameData_Manager.cpp)
void CGameData_Manager::Advance_NumericBalanceTransaction(const CRoom_Manager& rooms)
{
	// 판단 1. 디스크 작업이 끝나지 않은 사이에는 방 틱을 막지 않는다. 대기 없이 결과를 확인할 수 있는 순간에만 다음 준비·저장 단계로 넘어간다.
	if (!m_NumericBalanceWorker.valid() ||
		m_NumericBalanceWorker.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
	{
		return;
	}

	BALANCE_WORK_RESULT completed;

	try
	{
		completed = m_NumericBalanceWorker.get();
	}
	catch (const exception& error)
	{
		Finish_NumericBalanceTransaction(false, error.what());
		return;
	}

	if (m_NumericBalancePersisting)
	{
		m_NumericBalancePrepared.Failure = BALANCE_APPLY_RESULT::SAVE_FAILED;
		Finish_NumericBalanceTransaction(completed.Succeeded, std::move(completed.Status));
		return;
	}

	m_NumericBalancePrepared = std::move(completed);

	if (!m_NumericBalancePrepared.Succeeded)
	{
		Finish_NumericBalanceTransaction(false, m_NumericBalancePrepared.Status);
		return;
	}

	string status;

	try
	{
		// 준비 동안 세대가 바뀌지 않았는지 확인하고 현재 공유·private·경기 룸 모두에 stage한다.
		// 모든 stage가 성공한 뒤 admission pause를 켜야 디스크 저장 중 새 룸이 이전 숫자로 들어오지 않는다.
		unique_lock admissionLock{m_DataRevisionAdmissionMutex};
		{
			scoped_lock lock{m_SessionManager.m_SessionsMutex};
			const auto& prepared = *m_NumericBalancePrepared.Prepared;

			if (prepared.BaseNumericRevision != m_NumericBalanceStore.Get_NumericRevision() ||
				m_DataRevisionTransaction.Is_Active())
			{
				status = "Active balance changed during validation";
			}
			else
			{
				m_NumericBalanceSimulations = rooms.Collect_SimulationsLocked();

				for (const auto& room : m_NumericBalanceSimulations)
				{
					if (!room->Stage_NumericBalance(m_NumericBalanceTransactionSequence, prepared.Generation, status))
					{
						break;
					}
				}

				if (status.empty())
				{
					m_NumericAdmissionPaused = true;
				}
			}
		}
		admissionLock.unlock();

		if (!status.empty())
		{
			Finish_NumericBalanceTransaction(false, status);
			return;
		}

		m_NumericBalancePrepared.Failure = BALANCE_APPLY_RESULT::SAVE_FAILED;
		m_NumericBalancePersisting = true;

		// 영속화 worker는 준비된 shared_ptr와 store 복사본만 사용한다.
		// 룸 실행을 기다리게 하지 않고 다음 Advance에서 완료 결과를 확인한다.
		m_NumericBalanceWorker = std::async(
			std::launch::async,
			&CGameData_Manager::Persist_NumericBalanceCandidate,
			m_NumericBalanceStore,
			m_NumericBalancePrepared.Prepared);
	}
	catch (const exception& error)
	{
		Finish_NumericBalanceTransaction(false, error.what());
	}
}

// 룸 worker 또는 worker 합류 후 Shutdown이 numeric 트랜잭션을 마무리한다.
// 저장이 성공한 경우 전 룸 → store → 활성 해시 순으로 확정하고 실패면 각 룸의 stage를 취소한다.
// 디스크 성공 뒤 룸 확정 실패는 복구 가능한 거절로 처리하지 않고 재시작을 위해 프로세스를 종료한다.
// 잠금을 해제하고 요청 상태를 비운 다음 요청자 결과와 다른 입장 세션의 갱신 통지를 보낸다.
// 호출 · CGameData_Manager::Advance_NumericBalanceTransaction, CGameData_Manager::Stop_Transactions(GameData_Manager.cpp)
void CGameData_Manager::Finish_NumericBalanceTransaction(const bool commit, string status)
{
	const auto requester = m_NumericBalanceRequester;
	const auto sequence = m_NumericBalanceRequestSequence;
	const auto failure = m_NumericBalancePrepared.Failure == BALANCE_APPLY_RESULT::APPLIED
							 ? BALANCE_APPLY_RESULT::INVALID_CHANGE
							 : m_NumericBalancePrepared.Failure;
	vector<SESSION_ID> notify;
	{
		scoped_lock admissionLock{m_DataRevisionAdmissionMutex};
		scoped_lock lock{m_SessionManager.m_SessionsMutex};

		if (commit)
		{
			// 판단 1. 어느 룸도 다음 fixed step을 실행하기 전에 모든 룸의 numeric 후보를 확정한다.
			for (const auto& room : m_NumericBalanceSimulations)
			{
				if (!room->Commit_NumericBalance(m_NumericBalanceTransactionSequence))
				{
					std::cerr << "Durable numeric balance could not activate in a staged room; restart is required.\n";
					::ExitProcess(ERROR_INVALID_STATE);
				}
			}

			m_NumericBalanceStore.CommitPrepared(*m_NumericBalancePrepared.Prepared);
			m_pActiveGameplayGeneration = m_NumericBalancePrepared.Prepared->Generation;
			m_ActiveGameplayBootstrapContentRevision = m_NumericBalancePrepared.BootstrapRevision;
			m_ActiveNonValtanGameplayRevision = m_NumericBalancePrepared.NonValtanRevision;

			for (const auto& [id, binding] : m_SessionManager.m_GameplayBindingBySessionId)
			{
				if (id != requester && binding.pSimulation)
				{
					notify.push_back(id);
				}
			}
		}
		else
		{
			for (const auto& room : m_NumericBalanceSimulations)
			{
				room->Abort_NumericBalance(m_NumericBalanceTransactionSequence);
			}
		}

		m_NumericAdmissionPaused = false;
	}

	// 성공·실패 공통으로 임시 수명과 요청 identity를 비운다. 응답은 아래에서 현재 revision으로 보낸다.
	m_NumericBalanceSimulations.clear();
	m_NumericBalancePrepared = {};
	m_NumericBalanceRequester = INVALID_SESSION_ID;
	m_NumericBalanceRequestSequence = 0u;
	m_NumericBalancePersisting = false;

	if (requester != INVALID_SESSION_ID)
	{
		Send_NumericBalanceResult(
			requester,
			sequence,
			commit ? BALANCE_APPLY_RESULT::APPLIED : failure,
			std::move(status));
	}

	if (commit)
	{
		for (const auto id : notify)
		{
			Send_NumericBalanceResult(id, 0u, BALANCE_APPLY_RESULT::APPLIED, {});
		}
	}
}

NS_END
