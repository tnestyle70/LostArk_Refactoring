#include "Room_Manager.h"
#include "Server_Defines.h"
#include "GameData_Manager.h"
#include "Session_Manager.h"
#include "ClientSession.h"
#include "ServerGameplayFile.h"
#include "Network/PacketWriter.h"

using namespace LostArk::Server::ServerGameplayFile;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

bool CRoom_Manager::Has_PSimulation(auto& entries, const shared_ptr<CGameRoom>& room)
{
	for (const auto& binding : entries)
	{
		if (binding.second.pSimulation == room)
		{
			return true;
		}
	}

	return false;
}

// 어느 세션에도 배정되지 않고 큐까지 비워 봉인할 수 있는 경기 룸만 소유 맵에서 제거한다.
// 호출 · CRoom_Manager::Update_Rooms(Room_Manager.cpp)
void CRoom_Manager::Retire_QuiescentColosseumMatches()
{
	scoped_lock lock{m_SessionManager.m_SessionsMutex};

	for (auto it = m_ColosseumMatches.begin(); it != m_ColosseumMatches.end();)
	{
		const auto& room = it->second;

		const bool bound = Has_PSimulation(m_SessionManager.m_GameplayBindingBySessionId, room);

		if (!bound && room && room->Try_SealColosseumForRetirement())
		{
			it = m_ColosseumMatches.erase(it);
		}
		else
		{
			++it;
		}
	}
}

// Bern의 경기 전환 요청 하나를 보관하고 별도 worker가 불변 catalog로 목적 룸을 준비하게 한다.
// worker는 세션 맵을 수정하지 않으며 std::async가 보유한 catalog·취소 atomic의 shared_ptr로 수명을 유지한다.
// 시작 실패는 false로 알리고 원래 룸의 참가자는 아직 이동시키지 않는다.
// 호출 · CRoom_Manager::Handle_WorldTransfers
bool CRoom_Manager::Begin_ColosseumPreparation(
	const shared_ptr<CGameRoom>& source, const SERVER_WORLD_TRANSFER_REQUEST& transfer)
{
	if (!source || !transfer.bColosseumMatch || source->Get_WorldId() != WORLD_ID::BERN ||
		transfer.eTargetWorldId != WORLD_ID::COLOSSEUM ||
		(transfer.PartyBatchSessionIds.empty() || transfer.PartyBatchSessionIds.size() > MAX_COLOSSEUM_MATCH_PLAYERS) ||
		m_ColosseumPreparationWorker.valid())
	{
		return false;
	}

	shared_ptr<const CGameplayCatalog> generation;
	{
		scoped_lock lock{m_SessionManager.m_SessionsMutex};
		generation = m_GameData.Get_ActiveGenerationLocked();
	}

	if (!generation)
	{
		return false;
	}

	try
	{
		auto cancelled = std::make_shared<atomic_bool>(false);

		m_ColosseumPreparationTransfer = transfer;
		m_ColosseumPreparationSource = source;
		m_ColosseumPreparationCancelled = cancelled;
		m_ColosseumPreparationWorker =
			std::async(std::launch::async, &CRoom_Manager::Prepare_ColosseumRoom, std::move(generation), cancelled);
		return true;
	}
	catch (...)
	{
		m_ColosseumPreparationSource.reset();
		m_ColosseumPreparationCancelled.reset();
		return false;
	}
}

// 룸 worker가 준비 중 참가자의 원래 바인딩을 재확인하고 이탈하면 협력 취소를 요청한다.
// future가 준비되었고 세대 확정이 입장을 막지 않을 때만 결과를 가져와 실제 전환을 시도한다.
// 성공·실패를 source에 통지한 뒤 준비 참조를 정리한다.
// 호출 · CRoom_Manager::Update_Rooms(Room_Manager.cpp)
void CRoom_Manager::Advance_ColosseumPreparation()
{
	if (!m_ColosseumPreparationWorker.valid())
	{
		return;
	}

	bool sourceBound = true;
	{
		scoped_lock lock{m_SessionManager.m_SessionsMutex};

		for (const auto sessionId : m_ColosseumPreparationTransfer.PartyBatchSessionIds)
		{
			const auto session = m_SessionManager.m_Sessions.find(sessionId);
			const auto binding = m_SessionManager.m_GameplayBindingBySessionId.find(sessionId);

			if (session == m_SessionManager.m_Sessions.end() || !session->second || session->second->Is_Closing() ||
				binding == m_SessionManager.m_GameplayBindingBySessionId.end() ||
				binding->second.pSimulation != m_ColosseumPreparationSource)
			{
				sourceBound = false;
				break;
			}
		}
	}

	if (!sourceBound && m_ColosseumPreparationCancelled)
	{
		m_ColosseumPreparationCancelled->store(true, std::memory_order_relaxed);
	}

	if (m_ColosseumPreparationWorker.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
	{
		return;
	}

	// 판단 1. 진행 중인 세대 확정이 입장을 관리한다. 이미 완료한 불변 결과는 보관해
	// 저장 중 같은 룸 준비를 버리고 반복 로드하지 않게 한다.
	if (sourceBound && (m_GameData.Is_TransferPaused()))
	{
		return;
	}

	COLOSSEUM_PREPARATION_RESULT result;

	try
	{
		result = m_ColosseumPreparationWorker.get();
	}
	catch (...)
	{
		result.Status = "Colosseum preparation future failed";
	}

	m_PreparedColosseumRoom = std::move(result.Room);
	SESSION_WORLD_TRANSFER_FAILURE failure;
	const bool cancelled =
		m_ColosseumPreparationCancelled && m_ColosseumPreparationCancelled->load(std::memory_order_relaxed);
	const bool committed = sourceBound && !cancelled && m_PreparedColosseumRoom &&
						   Transfer_SessionWorld(m_ColosseumPreparationSource, m_ColosseumPreparationTransfer, failure);

	if (m_ColosseumPreparationSource)
	{
		m_ColosseumPreparationSource->Notify_ColosseumTransferResult(committed);
	}

	std::cout << "[ColosseumPreparation] workerMs=" << result.ElapsedMilliseconds
			  << " committed=" << (committed ? "true" : "false")
			  << " status=" << (result.Status.empty() ? failure.strContext : result.Status) << '\n';
	m_ColosseumPreparationSource.reset();
	m_ColosseumPreparationCancelled.reset();
	m_PreparedColosseumRoom.reset();
	m_ColosseumPreparationTransfer = {};
}

// 각 룸 tick이 만든 전환 요청을 꺼내 콜로세움 준비 또는 즉시 전환으로 연결한다.
// source를 보존하는 파티 거절은 typed 실패로 알리고, 세션을 유지할 수 없는 실패는 종료 사유로 전달한다.
// 호출 · CRoom_Manager::Update_Rooms(Room_Manager.cpp)
void CRoom_Manager::Handle_WorldTransfers(const shared_ptr<CGameRoom>& sourceSimulation)
{
	if (nullptr == sourceSimulation)
	{
		return;
	}

	SERVER_WORLD_TRANSFER_REQUEST transfer{};

	// 판단 1. 방이 큐에 쌓아 둔 이동을 순서대로 꺼낸다. 콜로세움 매치처럼 여러 세션이 같은 목적지를 공유하는 이동은 별도의 묶음 절차를 따른다.
	while (sourceSimulation->Try_DequeueWorldTransfer(transfer))
	{
		if (transfer.bColosseumMatch)
		{
			if (!Begin_ColosseumPreparation(sourceSimulation, transfer))
			{
				sourceSimulation->Notify_ColosseumTransferResult(false);
			}

			continue;
		}

		SESSION_WORLD_TRANSFER_FAILURE failure{};
		const bool committed = Transfer_SessionWorld(sourceSimulation, transfer, failure);

		if (transfer.bColosseumMatch)
		{
			sourceSimulation->Notify_ColosseumTransferResult(committed);
		}

		// 판단 1-1. 전환이 확정되지 않으면 파티 일괄 이동이나 출발 방이 보존된 거절을 따로 처리한다. 실패가 곧 모든 관련 연결 종료를 뜻하지는 않는다.
		if (!committed)
		{
			if (!transfer.PartyBatchSessionIds.empty() || failure.bSourcePreservedOnRejection)
			{
				std::cerr << "Party transfer rejected without source departure: " << failure.strContext << '\n';
				sourceSimulation->Notify_PartyTransferFailure(
					transfer.iSessionId,
					transfer.iPartyRequestSequence,
					transfer.eTargetWorldId,
					failure.ePartyResult);
				continue;
			}

			m_SessionManager.Request_SessionClose(
				transfer.iSessionId,
				failure.eReason,
				failure.iNativeErrorCode,
				failure.strContext);
		}
	}
}

void CRoom_Manager::Set_Failure(
	SESSION_WORLD_TRANSFER_FAILURE& outFailure,
	const shared_ptr<CGameRoom>& sourceSimulation,
	const SERVER_WORLD_TRANSFER_REQUEST& transfer,
	const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
	const int nativeErrorCode,
	const string_view stage,
	const bool rollbackRequired,
	const bool rollbackEnqueued)
{
	const WORLD_ID sourceWorldId = nullptr == sourceSimulation ? WORLD_ID::END : sourceSimulation->Get_WorldId();
	outFailure.eReason = reason;
	outFailure.iNativeErrorCode = nativeErrorCode;
	outFailure.bRollbackCleanupRequired = rollbackRequired;
	outFailure.bRollbackCleanupEnqueued = rollbackEnqueued;
	outFailure.strContext = "world transfer stage=" + string{stage} +
							" sourceWorld=" + std::to_string(static_cast<uint16_t>(sourceWorldId)) +
							" targetWorld=" + std::to_string(static_cast<uint16_t>(transfer.eTargetWorldId)) +
							" rollbackCleanupRequired=" + (rollbackRequired ? "true" : "false") +
							" rollbackCleanupEnqueued=" + (rollbackEnqueued ? "true" : "false");
}

// 룸 worker가 source 바인딩과 목적 룸을 검증해 전환을 수행한다.
// 파티·가이드 owner 단독·콜로세움은 전원 admission과 초기 송신 FIFO를 준비한 뒤 source에서 나간다.
// 일반 단독 전환은 REGISTER/ENTER 큐 등록 뒤 source 퇴장·바인딩 변경을 진행하며 실패 종류를 outFailure로 돌려준다.
// 호출 · CRoom_Manager::Advance_ColosseumPreparation, CRoom_Manager::Handle_WorldTransfers
bool CRoom_Manager::Transfer_SessionWorld(
	const shared_ptr<CGameRoom>& sourceSimulation,
	const SERVER_WORLD_TRANSFER_REQUEST& transfer,
	SESSION_WORLD_TRANSFER_FAILURE& outFailure)
{
	outFailure = {};

	if (nullptr == sourceSimulation || CHARACTER_CLASS_ID::END == transfer.eCharacterClass ||
		transfer.strNickName.empty())
	{
		Set_Failure(
			outFailure,
			sourceSimulation,
			transfer,
			SESSION_DIAGNOSTIC_REASON::SERVER_JOIN_VALIDATION_FAILED,
			WSAEINVAL,
			"request-validation");
		return false;
	}

	const WORLD_ID sourceWorldId = sourceSimulation->Get_WorldId();

	if (transfer.bColosseumMatch)
	{
		scoped_lock lock{m_SessionManager.m_SessionsMutex};

		if (sourceWorldId != WORLD_ID::BERN || transfer.eTargetWorldId != WORLD_ID::COLOSSEUM ||
			(transfer.PartyBatchSessionIds.empty() ||
			 transfer.PartyBatchSessionIds.size() > MAX_COLOSSEUM_MATCH_PLAYERS) ||
			m_iNextColosseumMatchId == 0u || !m_GameData.Get_ActiveGenerationLocked() || m_GameData.Is_TransferPaused())
		{
			Set_Failure(
				outFailure,
				sourceSimulation,
				transfer,
				SESSION_DIAGNOSTIC_REASON::SERVER_JOIN_PREFLIGHT_FAILED,
				WSAEINVAL,
				"Colosseum batch validation");
			return false;
		}

		for (const auto sessionId : transfer.PartyBatchSessionIds)
		{
			const auto session = m_SessionManager.m_Sessions.find(sessionId);
			const auto binding = m_SessionManager.m_GameplayBindingBySessionId.find(sessionId);

			if (session == m_SessionManager.m_Sessions.end() || !session->second || session->second->Is_Closing() ||
				binding == m_SessionManager.m_GameplayBindingBySessionId.end() ||
				binding->second.pSimulation != sourceSimulation)
			{
				Set_Failure(
					outFailure,
					sourceSimulation,
					transfer,
					SESSION_DIAGNOSTIC_REASON::SERVER_JOIN_PREFLIGHT_FAILED,
					WSAENOTCONN,
					"Colosseum source binding");
				return false;
			}
		}

		const auto target = m_PreparedColosseumRoom;

		if (!target || !target->Is_Ready() || target->Get_WorldId() != WORLD_ID::COLOSSEUM ||
			target->Get_ActiveGameplayGeneration() != m_GameData.Get_ActiveGenerationLocked())
		{
			Set_Failure(
				outFailure,
				sourceSimulation,
				transfer,
				SESSION_DIAGNOSTIC_REASON::SERVER_JOIN_PREFLIGHT_FAILED,
				WSAEINVAL,
				"Colosseum prepared generation is unavailable or stale");
			return false;
		}

		// 이 경기의 고유 ID와 소유 맵을 먼저 준비하되 참가자 전환 실패면 추가한 맵 항목을 되돌린다.
		const auto matchId = m_iNextColosseumMatchId;
		const auto [entry, inserted] = m_ColosseumMatches.emplace(matchId, target);

		if (!inserted)
		{
			Set_Failure(
				outFailure,
				sourceSimulation,
				transfer,
				SESSION_DIAGNOSTIC_REASON::SERVER_JOIN_PREFLIGHT_FAILED,
				WSAEINVAL,
				"Colosseum match identity");
			return false;
		}

		string status;

		if (!sourceSimulation->Transfer_ColosseumMatchTo(*target, transfer.PartyBatchSessionIds, matchId, status))
		{
			m_ColosseumMatches.erase(entry);
			Set_Failure(
				outFailure,
				sourceSimulation,
				transfer,
				SESSION_DIAGNOSTIC_REASON::SERVER_JOIN_PREFLIGHT_FAILED,
				WSAEINVAL,
				status);
			return false;
		}

		for (const auto sessionId : transfer.PartyBatchSessionIds)
		{
			auto& binding = m_SessionManager.m_GameplayBindingBySessionId.at(sessionId);
			binding.eWorldId = WORLD_ID::COLOSSEUM;
			binding.iPrivateArenaOwnerSessionId = INVALID_SESSION_ID;
			binding.pSimulation = target;
		}

		++m_iNextColosseumMatchId;
		return true;
	}

	const shared_ptr<CGameRoom> targetSimulation = Find_SharedSimulation(transfer.eTargetWorldId);

	if (nullptr == targetSimulation || targetSimulation == sourceSimulation || sourceWorldId == transfer.eTargetWorldId)
	{
		Set_Failure(
			outFailure,
			sourceSimulation,
			transfer,
			SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED,
			WSAEINVAL,
			"target-resolution");
		return false;
	}

	// Enqueue_AssignedCommand와 On_SessionClosed도 같은 mutex를 사용한다.
	// 따라서 경로 조회·큐 등록·바인딩 확정이 하나의 순서로 진행된다.
	scoped_lock lock{m_SessionManager.m_SessionsMutex};
	const auto sessionIter = m_SessionManager.m_Sessions.find(transfer.iSessionId);
	const auto bindingIter = m_SessionManager.m_GameplayBindingBySessionId.find(transfer.iSessionId);

	if (sessionIter == m_SessionManager.m_Sessions.end() || nullptr == sessionIter->second ||
		bindingIter == m_SessionManager.m_GameplayBindingBySessionId.end() ||
		bindingIter->second.eWorldId != sourceWorldId || bindingIter->second.pSimulation != sourceSimulation ||
		(WORLD_ID::CHARACTER_SELECT_ARENA == sourceWorldId &&
		 bindingIter->second.iPrivateArenaOwnerSessionId != transfer.iSessionId))
	{
		Set_Failure(
			outFailure,
			sourceSimulation,
			transfer,
			SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED,
			WSAENOTCONN,
			"source-binding-validation");
		return false;
	}

	if (sessionIter->second->Is_Closing())
	{
		Set_Failure(
			outFailure,
			sourceSimulation,
			transfer,
			SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED,
			WSAESHUTDOWN,
			"source-session-terminal-recheck");
		return false;
	}

	// 가이드 owner의 단독 레이드 이동도 파티와 같은 admission/FIFO 트랜잭션을 사용한다.
	// 참여자는 인간 한 명 그대로이며 이 경로가 새 파티를 만들지는 않는다.
	auto transactionSessions = transfer.PartyBatchSessionIds;
	const bool bernRaidPair =
		(sourceWorldId == WORLD_ID::BERN && (transfer.eTargetWorldId == WORLD_ID::VALTAN_ARENA ||
											 transfer.eTargetWorldId == WORLD_ID::KOUKUSAYDON_ARENA)) ||
		(transfer.eTargetWorldId == WORLD_ID::BERN &&
		 (sourceWorldId == WORLD_ID::VALTAN_ARENA || sourceWorldId == WORLD_ID::KOUKUSAYDON_ARENA));

	if (transactionSessions.empty() && bernRaidPair &&
		(sourceSimulation->Has_PersonalGuideOwner(sessionIter->second) ||
		 targetSimulation->Has_PersonalGuideOwner(sessionIter->second)))
	{
		transactionSessions.push_back(transfer.iSessionId);
		outFailure.bSourcePreservedOnRejection = true;
	}

	// 판단 1. 파티 일괄 이동은 대표 세션과 출발 명단의 순서를 먼저 대조한다. 어느 하나라도 현재 연결 관계가 맞지 않으면 일부 인원만 목적지에 보낼 수 없다.
	if (!transactionSessions.empty())
	{
		if (transactionSessions.front() != transfer.iSessionId)
		{
			Set_Failure(
				outFailure,
				sourceSimulation,
				transfer,
				SESSION_DIAGNOSTIC_REASON::SERVER_JOIN_VALIDATION_FAILED,
				WSAEINVAL,
				"party-leader-identity");
			return false;
		}

		for (const SESSION_ID memberId : transactionSessions)
		{
			const auto member = m_SessionManager.m_Sessions.find(memberId);
			const auto binding = m_SessionManager.m_GameplayBindingBySessionId.find(memberId);

			if (member == m_SessionManager.m_Sessions.end() || nullptr == member->second ||
				member->second->Is_Closing() || binding == m_SessionManager.m_GameplayBindingBySessionId.end() ||
				binding->second.eWorldId != sourceWorldId || binding->second.pSimulation != sourceSimulation)
			{
				Set_Failure(
					outFailure,
					sourceSimulation,
					transfer,
					SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED,
					WSAENOTCONN,
					"party-member-binding");
				return false;
			}
		}

		string status;

		if (!sourceSimulation->Transfer_PartyTo(
				*targetSimulation,
				transactionSessions,
				outFailure.ePartyResult,
				status,
				transfer.strRaidReturnNpcPlacementId,
				transfer.strSpawnPlacementOverrideId))
		{
			Set_Failure(
				outFailure,
				sourceSimulation,
				transfer,
				SESSION_DIAGNOSTIC_REASON::SERVER_JOIN_PREFLIGHT_FAILED,
				WSAEINVAL,
				status);
			return false;
		}

		for (const SESSION_ID memberId : transactionSessions)
		{
			auto& binding = m_SessionManager.m_GameplayBindingBySessionId.at(memberId);
			binding.eWorldId = transfer.eTargetWorldId;
			binding.iPrivateArenaOwnerSessionId = INVALID_SESSION_ID;
			binding.pSimulation = targetSimulation;
		}

		return true;
	}

	// 일반 단독 전환은 목적 룸에 등록·입장 명령을 순서대로 넣는다.
	// 입장 등록 실패는 목적 룸 LEAVE를 예약해 이미 큐에 넣은 등록 상태를 정리한다.
	ROOM_COMMAND registerCommand{transfer.iSessionId, ROOM_REGISTER_SESSION{sessionIter->second}};
	const ROOM_COMMAND_ENQUEUE_RESULT targetRegisterResult =
		targetSimulation->Enqueue_Detailed(std::move(registerCommand));

	// 판단 2. 목적 방 등록이 거절되면 실패한 단계와 큐 상태를 기록한다. 후속 입장 명령까지 수락된 성공으로 바인딩을 변경하지 않는다.
	if (ROOM_COMMAND_ENQUEUE_RESULT::ACCEPTED != targetRegisterResult)
	{
		Set_Failure(
			outFailure,
			sourceSimulation,
			transfer,
			ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_RELIABLE_CAPACITY == targetRegisterResult
				? SESSION_DIAGNOSTIC_REASON::SERVER_ROOM_INGRESS_OVERFLOW
			: ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_ROOM_NOT_READY == targetRegisterResult
				? SESSION_DIAGNOSTIC_REASON::SERVER_ROOM_RUNTIME_FAILED
				: SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED,
			ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_RELIABLE_CAPACITY == targetRegisterResult ? WSAENOBUFS : WSAESHUTDOWN,
			"target-register-ingress " + targetSimulation->Describe_EnqueueResult(targetRegisterResult));
		return false;
	}

	C2S_ENTER_WORLD enterWorld{};
	enterWorld.iProtocolVersion = NETWORK_PROTOCOL_VERSION;
	enterWorld.eWorldId = transfer.eTargetWorldId;
	enterWorld.eCharacterClass = transfer.eCharacterClass;
	enterWorld.strNickName = transfer.strNickName;
	enterWorld.iVoiceType = transfer.iVoiceType;
	enterWorld.strAppearanceJson = transfer.strAppearanceJson;
	ROOM_ENTER_WORLD entry{};
	entry.Message = std::move(enterWorld);
	entry.strSpawnPlacementOverrideId = transfer.strSpawnPlacementOverrideId;
	entry.strRaidReturnNpcPlacementId = transfer.strRaidReturnNpcPlacementId;
	entry.eEntrySourceWorldId = sourceWorldId;
	entry.CarriedInventory = transfer.CarriedInventory;
	entry.bHasCarriedCharacterState = true;
	entry.CarriedPurse = transfer.CarriedPurse;
	entry.iCarriedHonorTitleId = transfer.iHonorTitleId;
	ROOM_COMMAND enterCommand{transfer.iSessionId, std::move(entry)};
	const ROOM_COMMAND_ENQUEUE_RESULT targetEnterResult = targetSimulation->Enqueue_Detailed(std::move(enterCommand));

	// 판단 3. 목적 방 등록은 됐으나 입장이 실패한 경우에는 그 방에 정리 명령을 보낸다. 아직 등록되지 않은 단계의 실패와 필요한 복구가 다르다.
	if (ROOM_COMMAND_ENQUEUE_RESULT::ACCEPTED != targetEnterResult)
	{
		ROOM_COMMAND targetRollback{transfer.iSessionId, ROOM_LEAVE{PLAYER_DESPAWN_REASON::LEVEL_CHANGED}};
		const bool rollbackEnqueued = targetSimulation->Enqueue(std::move(targetRollback));

		Set_Failure(
			outFailure,
			sourceSimulation,
			transfer,
			ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_RELIABLE_CAPACITY == targetEnterResult
				? SESSION_DIAGNOSTIC_REASON::SERVER_ROOM_INGRESS_OVERFLOW
			: ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_ROOM_NOT_READY == targetEnterResult
				? SESSION_DIAGNOSTIC_REASON::SERVER_ROOM_RUNTIME_FAILED
				: SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED,
			ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_RELIABLE_CAPACITY == targetEnterResult ? WSAENOBUFS : WSAESHUTDOWN,
			"target-enter-ingress " + targetSimulation->Describe_EnqueueResult(targetEnterResult),
			true,
			rollbackEnqueued);
		return false;
	}

	// 판단 4. 목적 룸 큐 등록을 마친 뒤 source 퇴장을 확정한다. 이 단계 실패도 목적 룸에
	// 정리 명령을 넣고 바인딩은 바꾸지 않는다. source 성공 후에만 아래 바인딩을 교체한다.
	if (!sourceSimulation->Commit_WorldTransferDeparture(transfer.iSessionId))
	{
		ROOM_COMMAND targetRollback{transfer.iSessionId, ROOM_LEAVE{PLAYER_DESPAWN_REASON::LEVEL_CHANGED}};
		const bool rollbackEnqueued = targetSimulation->Enqueue(std::move(targetRollback));

		Set_Failure(
			outFailure,
			sourceSimulation,
			transfer,
			SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED,
			WSAEINVAL,
			"source-departure-commit",
			true,
			rollbackEnqueued);
		return false;
	}

	bindingIter->second.eWorldId = transfer.eTargetWorldId;
	bindingIter->second.iPrivateArenaOwnerSessionId = INVALID_SESSION_ID;
	bindingIter->second.pSimulation = targetSimulation;

	return true;
}

// 별도 worker에서 목적지 방과 취소 flag만 사용한다. 실패한 방은 이 스레드에서 해제한다.
// 룸 관리자가 별도 준비 작업에 넘긴 함수다. 이미 확보한 catalog 세대에서 방을 만들고 취소 여부와 생성 결과를 호출자에게 돌려준다.
LostArk::Server::CRoom_Manager::COLOSSEUM_PREPARATION_RESULT CRoom_Manager::Prepare_ColosseumRoom(
	const shared_ptr<const CGameplayCatalog>& generation, const shared_ptr<atomic_bool>& cancelled)
{
	COLOSSEUM_PREPARATION_RESULT result;
	const auto start = std::chrono::steady_clock::now();

	try
	{
		if (!cancelled->load(std::memory_order_relaxed))
		{
			result.Room = std::make_shared<CGameRoom>(WORLD_ID::COLOSSEUM, generation, cancelled.get());
		}

		if (cancelled->load(std::memory_order_relaxed) || !result.Room || !result.Room->Is_Ready())
		{
			result.Status = result.Room ? result.Room->Get_Status() : "Colosseum preparation cancelled";
			result.Room.reset(); // 실패한 준비 객체는 생성 worker에서 정리한다.
		}
	}
	catch (const exception& error)
	{
		result.Status = error.what();
		result.Room.reset();
	}
	catch (...)
	{
		result.Status = "Colosseum preparation failed";
		result.Room.reset();
	}

	result.ElapsedMilliseconds =
		std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

	return result;
}

NS_END
