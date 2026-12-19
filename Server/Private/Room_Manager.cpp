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

// 세션 잠금 아래 공유 월드·개인 아레나·경기 룸의 shared_ptr를 복사한다. 반환 목록이 살아 있는 동안 각 방을 순회할 수 있다.
// 주요 호출 · CRoom_Manager::Update_Rooms, CGameData_Manager::Commit_DataRevisionTransaction(GameData_Manager.cpp)
vector<shared_ptr<LostArk::Server::CGameRoom>> CRoom_Manager::Collect_SimulationsLocked() const
{
	vector<shared_ptr<CGameRoom>> simulations;

	simulations.reserve(m_SharedGameRooms.size() + m_CharacterSelectArenas.size() + m_ColosseumMatches.size());

	// 판단 1. 세션 잠금을 잡고 공유 방·개인 방·경기 방의 실제 shared_ptr만 복사한다. 호출자가 목록을 순회할 동안에는 등록 표가 바뀌어도 방 수명을 유지한다.
	for (const auto& [worldId, simulation] : m_SharedGameRooms)
	{
		(void)worldId;

		if (nullptr != simulation)
		{
			simulations.push_back(simulation);
		}
	}

	for (const auto& [sessionId, simulation] : m_CharacterSelectArenas)
	{
		(void)sessionId;

		if (nullptr != simulation)
		{
			simulations.push_back(simulation);
		}
	}

	for (const auto& [matchId, simulation] : m_ColosseumMatches)
	{
		(void)matchId;

		if (simulation)
		{
			simulations.push_back(simulation);
		}
	}

	return simulations;
}

// 룸 worker 합류 뒤 콜로세움 비동기 준비를 취소하고 결과를 회수한다.
// 호출 · CServerApp::Shutdown(ServerApp.cpp)
void CRoom_Manager::Stop_RoomPreparation()
{
	// 판단 1. 별도 준비 worker에는 취소를 요청하고 최대 30초 완료를 기다린다.
	// 기한 초과 시 worker만 버리고 계속 실행하지 않고 ERROR_TIMEOUT으로 프로세스를 끝낸다.
	if (m_ColosseumPreparationWorker.valid())
	{
		if (m_ColosseumPreparationCancelled)
		{
			m_ColosseumPreparationCancelled->store(true, std::memory_order_relaxed);
		}

		if (m_ColosseumPreparationWorker.wait_for(std::chrono::seconds(30)) != std::future_status::ready)
		{
			std::cerr << "Colosseum preparation did not stop within the shutdown deadline.\n";
			::ExitProcess(ERROR_TIMEOUT);
		}

		try
		{
			(void)m_ColosseumPreparationWorker.get();
		}
		catch (...)
		{
		}
	}

	m_ColosseumPreparationSource.reset();
	m_PreparedColosseumRoom.reset();
	m_ColosseumPreparationCancelled.reset();
}

// 제어 확정과 콜로세움 준비 완료를 먼저 반영하고 모든 현재 룸을 같은 fixed delta로 tick한다.
// 강한 참조 목록을 잠금 안에서 복사한 뒤 잠금 밖에서 룸을 실행한다. tick 이후 전환·빈 룸 회수를 처리한다.
// 호출 · CServerApp::Update_FixedTick(ServerApp.cpp)
void CRoom_Manager::Update_Rooms(const float fixedDeltaSeconds, const SERVER_ROOM_SCHEDULER_METRICS& schedulerMetrics)
{
	Advance_ColosseumPreparation();

	vector<shared_ptr<CGameRoom>> simulations;
	{
		scoped_lock lock{m_SessionManager.m_SessionsMutex};

		simulations = Collect_SimulationsLocked();
	}

	// 판단 1. 게임플레이 상태의 쓰기는 룸 worker가 맡는다. Tick 전에 세션 맵 잠금을 풀어
	// 수신·종료 worker가 룸 Tick 전체 동안 이 잠금을 기다리지 않게 한다.
	for (const shared_ptr<CGameRoom>& simulation : simulations)
	{
		simulation->Tick(fixedDeltaSeconds, schedulerMetrics);

		const string diagnostic = simulation->Take_PerformanceDiagnostic();

		if (diagnostic.empty())
		{
			continue;
		}

		bool written = false;

		try
		{
			auto path = Resolve_ServerSessionDiagnosticPath();

			if (!path.empty())
			{
				path.replace_filename(L"server-room-perf-" + std::to_wstring(::GetCurrentProcessId()) + L".log");
				written = Append_BoundedRoomPerformanceDiagnostic(path, diagnostic);
			}
		}
		catch (...)
		{
		} // 진단 경로 조회 실패가 게임플레이 진행을 중단하지 않게 한다.
		if (!written && !m_bRoomPerformanceLogWarningReported)
		{
			m_bRoomPerformanceLogWarningReported = true;
			std::cerr << "Room performance diagnostic file unavailable; stdout logging continues.\n";
		}
	}

	// 이번 tick에 이미 대기하던 입장 명령을 소비한 뒤 월드 전환을 받는다.
	for (const shared_ptr<CGameRoom>& simulation : simulations)
	{
		Handle_WorldTransfers(simulation);
	}

	Retire_QuiescentCharacterSelectArenas();
	Retire_QuiescentColosseumMatches();
}

bool CRoom_Manager::Stage_SharedSimulation(
	SHARED_WORLDS& stagedSharedSimulations,
	const shared_ptr<const CGameplayCatalog>& generation,
	const LostArk::Shared::WORLD_ID worldId)
{
	auto simulation = std::make_shared<CGameRoom>(worldId, generation);

	if (nullptr == simulation || !simulation->Is_Ready())
	{
		std::cerr << "World simulation failed to initialize. World=" << static_cast<unsigned>(worldId)
				  << ", Status=" << (nullptr == simulation ? "Simulation allocation failed" : simulation->Get_Status())
				  << '\n';
		return false;
	}

	return stagedSharedSimulations.emplace(worldId, std::move(simulation)).second;
}

// 공유 월드는 전부 준비한 뒤 한 번에 설치한다. 선택창은 세션마다 생성하기 때문에 여기서는 임시 방 한 개만 검증한다.
bool CRoom_Manager::Stage_StartupWorlds(
	const shared_ptr<const CGameplayCatalog>& generation, SHARED_WORLDS& stagedSharedSimulations)
{

	if (!Stage_SharedSimulation(stagedSharedSimulations, generation, WORLD_ID::BERN) ||
		!Stage_SharedSimulation(stagedSharedSimulations, generation, WORLD_ID::VALTAN_ARENA) ||
		!Stage_SharedSimulation(stagedSharedSimulations, generation, WORLD_ID::TRAINING_GROUND) ||
		!Stage_SharedSimulation(stagedSharedSimulations, generation, WORLD_ID::KOUKUSAYDON_ARENA) ||
		!Stage_SharedSimulation(stagedSharedSimulations, generation, WORLD_ID::MAHARAKA) ||
		!Stage_SharedSimulation(stagedSharedSimulations, generation, WORLD_ID::COLOSSEUM))
	{
		return false;
	}

	// Character Select도 다른 월드와 같은 서버 게임플레이 런타임을 사용하지만
	// 입장 세션마다 별도의 시뮬레이션을 소유한다.
	// 시작 시 임시 인스턴스 하나를 준비해 실제 입장 전에 초기화 실패를 확인한다.
	{
		const auto validationSimulation = std::make_shared<CGameRoom>(WORLD_ID::CHARACTER_SELECT_ARENA, generation);

		if (nullptr == validationSimulation || !validationSimulation->Is_Ready())
		{
			std::cerr << "Character Select simulation failed to initialize. Status="
					  << (nullptr == validationSimulation ? "Simulation allocation failed"
														  : validationSimulation->Get_Status())
					  << '\n';
			return false;
		}
	}
	return true;
}

// 기동과 종료에서 세션 잠금을 이미 보유한 호출자가 전체 방 집합을 교체한다.
void CRoom_Manager::Install_StartupWorldsLocked(SHARED_WORLDS worlds)
{
	m_SharedGameRooms = std::move(worlds);
	m_CharacterSelectArenas.clear();
	m_ColosseumMatches.clear();
	m_SessionManager.m_GameplayBindingBySessionId.clear();
}

// 입장 요청의 목적 룸을 가져온다. 일반 월드는 공유 룸을 사용하고 Character Select는 세션별 룸을 준비한다.
// 기존 private 바인딩은 재사용하며 새 룸 생성은 세션 맵 잠금 밖에서 수행한다. 실제 등록은 Bind 단계가 맡는다.
// 호출 · CServerApp::On_SessionFrame(ServerPacketRouter.cpp)
shared_ptr<LostArk::Server::CGameRoom> CRoom_Manager::Acquire_EntrySimulation(
	const SESSION_ID sessionId, const LostArk::Shared::WORLD_ID worldId)
{

	if (!LostArk::Shared::Is_Known_World_Id(worldId))
	{
		return nullptr;
	}

	// 판단 1. 일반 월드는 기존 공유 방을 반환한다. 캐릭터 선택은 세션별 개인 방이므로 세션의 현재 바인딩과 방 소유자를 확인한 뒤 필요할 때 준비한다.
	if (WORLD_ID::CHARACTER_SELECT_ARENA != worldId)
	{
		return Find_SharedSimulation(worldId);
	}

	shared_ptr<const CGameplayCatalog> activeGameplayGeneration;
	{
		scoped_lock lock{m_SessionManager.m_SessionsMutex};

		if (!m_SessionManager.m_Sessions.contains(sessionId))
		{
			return nullptr;
		}

		const auto bindingIter = m_SessionManager.m_GameplayBindingBySessionId.find(sessionId);

		if (bindingIter != m_SessionManager.m_GameplayBindingBySessionId.end())
		{
			const CSession_Manager::SESSION_GAMEPLAY_BINDING& binding = bindingIter->second;

			return binding.eWorldId == worldId && binding.iPrivateArenaOwnerSessionId == sessionId ? binding.pSimulation
																								   : nullptr;
		}

		activeGameplayGeneration = m_GameData.Get_ActiveGenerationLocked();
	}

	if (nullptr == activeGameplayGeneration)
	{
		return nullptr;
	}

	auto simulation = std::make_shared<CGameRoom>(worldId, activeGameplayGeneration);

	if (nullptr == simulation || !simulation->Is_Ready())
	{
		std::cerr << "Private Character Select simulation failed. SessionId=" << sessionId
				  << ", Status=" << (nullptr == simulation ? "Simulation allocation failed" : simulation->Get_Status())
				  << '\n';
		return nullptr;
	}

	return simulation;
}

// 세션 맵과 같은 잠금 아래 공유 룸을 찾고 shared_ptr를 복사해 호출 동안 수명을 보장한다.
// 없는 world는 nullptr이며 여기서 새 룸을 만들지는 않는다.
// 호출 · CRoom_Manager::Acquire_EntrySimulation, CRoom_Manager::Transfer_SessionWorld(Room_Manager_Transfers.cpp)
shared_ptr<LostArk::Server::CGameRoom> CRoom_Manager::Find_SharedSimulation(const LostArk::Shared::WORLD_ID worldId)
{
	scoped_lock lock{m_SessionManager.m_SessionsMutex};
	const auto iter = m_SharedGameRooms.find(worldId);

	return iter == m_SharedGameRooms.end() ? nullptr : iter->second;
}

// 초기 입장에서 세션·룸 세대·기존 바인딩을 재확인하고 REGISTER_SESSION 다음 ENTER_WORLD를 큐에 넣는다.
// 실패 시 새 바인딩을 되돌리거나 LEAVE 정리를 예약하고 진단 이유를 출력한다.
// 이미 큐에 들어간 private 룸은 소비·retirement가 끝날 때까지 소유 컨테이너에 남을 수 있다.
// 호출 · CServerApp::On_SessionFrame(ServerPacketRouter.cpp)
bool CRoom_Manager::Bind_AndEnqueueEntry(
	const SESSION_ID sessionId,
	const LostArk::Shared::WORLD_ID worldId,
	const shared_ptr<CGameRoom>& simulation,
	LostArk::Shared::C2S_ENTER_WORLD enterWorld,
	LostArk::Shared::SESSION_DIAGNOSTIC_REASON& outFailureReason,
	int& outNativeErrorCode,
	string& outFailureContext)
{
	outFailureReason = SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED;
	outNativeErrorCode = WSAEINVAL;
	outFailureContext = "entry stage=bind-validation packet=C2S_ENTER_WORLD";

	if (nullptr == simulation || !Is_Known_World_Id(worldId) || simulation->Get_WorldId() != worldId ||
		enterWorld.eWorldId != worldId)
	{
		return false;
	}

	// 바인딩, REGISTER/ENTER 큐 등록, 종료 상태 재검사는 On_SessionClosed와
	// 같은 트랜잭션 경계에 둔다. 잠금 순서는 세션 맵 → 룸 명령 큐로 유지한다.
	scoped_lock lock{m_SessionManager.m_SessionsMutex};
	const auto sessionIter = m_SessionManager.m_Sessions.find(sessionId);

	if (sessionIter == m_SessionManager.m_Sessions.end() || nullptr == sessionIter->second)
	{
		outNativeErrorCode = WSAENOTCONN;
		outFailureContext = "entry stage=session-lookup packet=C2S_ENTER_WORLD";
		return false;
	}

	if (sessionIter->second->Is_Closing())
	{
		outNativeErrorCode = WSAESHUTDOWN;
		outFailureContext = "entry stage=terminal-recheck packet=C2S_ENTER_WORLD "
							"sessionAlreadyClosing=true";
		return false;
	}

	const auto activeGeneration = m_GameData.Get_ActiveGenerationLocked();

	// 판단 1. 프로세스와 방이 참조하는 활성 게임 데이터 세대가 맞아야 접속을 배정할 수 있다. 다른 정의로 초기 스냅숏을 받는 입장을 차단한다.
	if (!activeGeneration || !simulation->Get_ActiveGameplayGeneration() ||
		simulation->Get_ActiveGameplayGeneration()->Get_ActiveRevision() != activeGeneration->Get_ActiveRevision())
	{
		outFailureContext = "entry stage=gameplay-revision-validation "
							"packet=C2S_ENTER_WORLD";
		return false;
	}

	const SESSION_ID privateOwnerSessionId =
		WORLD_ID::CHARACTER_SELECT_ARENA == worldId ? sessionId : INVALID_SESSION_ID;
	const auto existingBinding = m_SessionManager.m_GameplayBindingBySessionId.find(sessionId);

	if (existingBinding != m_SessionManager.m_GameplayBindingBySessionId.end())
	{
		outFailureReason = SESSION_DIAGNOSTIC_REASON::SERVER_CLIENT_COMMAND_VALIDATION_FAILED;
		outNativeErrorCode = WSAEALREADY;
		outFailureContext = "entry stage=duplicate-binding packet=C2S_ENTER_WORLD";
		return false;
	}

	// 개인 선택창은 owner ID로 룸의 강한 참조를 먼저 보관하고, 공유 월드는 이미 등록된 룸과 같은 포인터인지 확인한다.
	// 아직 REGISTER가 큐에 들어가기 전이므로 다음 바인딩/등록 실패 때는 이번에 추가한 개인 룸 항목도 제거할 수 있다.
	bool insertedPrivateArena = false;

	if (WORLD_ID::CHARACTER_SELECT_ARENA == worldId)
	{
		const auto [arenaIter, inserted] = m_CharacterSelectArenas.emplace(sessionId, simulation);

		if (!inserted && arenaIter->second != simulation)
		{
			outFailureContext = "entry stage=private-arena-binding packet=C2S_ENTER_WORLD";
			return false;
		}

		insertedPrivateArena = inserted;
	}
	else
	{
		const auto sharedIter = m_SharedGameRooms.find(worldId);

		if (sharedIter == m_SharedGameRooms.end() || sharedIter->second != simulation)
		{
			outFailureContext = "entry stage=shared-room-binding packet=C2S_ENTER_WORLD";
			return false;
		}
	}

	CSession_Manager::SESSION_GAMEPLAY_BINDING binding{};
	binding.eWorldId = worldId;
	binding.iPrivateArenaOwnerSessionId = privateOwnerSessionId;
	binding.pSimulation = simulation;

	const auto [bindingIter, insertedBinding] =
		m_SessionManager.m_GameplayBindingBySessionId.emplace(sessionId, std::move(binding));

	(void)bindingIter;

	if (!insertedBinding)
	{
		if (insertedPrivateArena)
		{
			m_CharacterSelectArenas.erase(sessionId);
		}

		outFailureContext = "entry stage=binding-commit packet=C2S_ENTER_WORLD";
		return false;
	}

	ROOM_COMMAND registerCommand{sessionId, ROOM_REGISTER_SESSION{sessionIter->second}};
	const ROOM_COMMAND_ENQUEUE_RESULT registerResult = simulation->Enqueue_Detailed(std::move(registerCommand));

	// 판단 2. 방이 등록 명령을 받지 못하면 앞서 준비한 세션·개인 방 연결도 확정할 수 없다. 진입 실패를 원래 등록 상태에 반영한다.
	if (ROOM_COMMAND_ENQUEUE_RESULT::ACCEPTED != registerResult)
	{
		m_SessionManager.m_GameplayBindingBySessionId.erase(sessionId);

		if (insertedPrivateArena)
		{
			m_CharacterSelectArenas.erase(sessionId);
		}

		outFailureReason = ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_RELIABLE_CAPACITY == registerResult
							   ? SESSION_DIAGNOSTIC_REASON::SERVER_ROOM_INGRESS_OVERFLOW
						   : ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_ROOM_NOT_READY == registerResult
							   ? SESSION_DIAGNOSTIC_REASON::SERVER_ROOM_RUNTIME_FAILED
							   : SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED;
		outNativeErrorCode =
			ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_RELIABLE_CAPACITY == registerResult ? WSAENOBUFS : WSAESHUTDOWN;
		outFailureContext =
			"entry stage=register-ingress packet=C2S_ENTER_WORLD " + simulation->Describe_EnqueueResult(registerResult);
		return false;
	}

	// REGISTER가 승인된 뒤 ENTER를 이어 넣는다. ENTER만 거부되면 LEAVE 보상 예약을 시도하고 성공 여부를 진단에 남긴다.
	// 이때 binding은 제거하지만 개인 룸은 유지하며, 실제 정리 소비와 retirement 조건에 따라 후속 회수한다.
	ROOM_ENTER_WORLD entry{};
	entry.Message = std::move(enterWorld);
	ROOM_COMMAND enterCommand{sessionId, std::move(entry)};
	const ROOM_COMMAND_ENQUEUE_RESULT enterResult = simulation->Enqueue_Detailed(std::move(enterCommand));

	// 판단 3. 세션을 방에 연결한 뒤 입장 명령이 거절되면 정리용 퇴장 명령을 준비한다. 등록만 된 세션과 실제 입장한 플레이어를 같은 상태로 남기지 않는다.
	if (ROOM_COMMAND_ENQUEUE_RESULT::ACCEPTED != enterResult)
	{
		ROOM_COMMAND rollbackCommand{sessionId, ROOM_LEAVE{PLAYER_DESPAWN_REASON::DISCONNECTED}};
		const bool rollbackEnqueued = simulation->Enqueue(std::move(rollbackCommand));

		m_SessionManager.m_GameplayBindingBySessionId.erase(sessionId);
		outFailureReason = ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_RELIABLE_CAPACITY == enterResult
							   ? SESSION_DIAGNOSTIC_REASON::SERVER_ROOM_INGRESS_OVERFLOW
						   : ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_ROOM_NOT_READY == enterResult
							   ? SESSION_DIAGNOSTIC_REASON::SERVER_ROOM_RUNTIME_FAILED
							   : SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED;
		outNativeErrorCode =
			ROOM_COMMAND_ENQUEUE_RESULT::REJECTED_RELIABLE_CAPACITY == enterResult ? WSAENOBUFS : WSAESHUTDOWN;
		outFailureContext = "entry stage=enter-ingress packet=C2S_ENTER_WORLD " +
							simulation->Describe_EnqueueResult(enterResult) +
							" "
							"rollbackCleanupEnqueued=" +
							string{rollbackEnqueued ? "true" : "false"};
		return false;
	}

	return true;
}

// 소유 세션의 바인딩이 사라지고 퇴장·입력 큐 정리까지 끝난 private arena만 봉인 후 제거한다.
// 세션 종료 직후 바로 삭제하지 않아 이미 큐에 넣은 LEAVE를 룸이 처리할 수 있다.
// 호출 · CRoom_Manager::Update_Rooms
void CRoom_Manager::Retire_QuiescentCharacterSelectArenas()
{
	// 잠금은 ServerApp 세션 맵 → 룸 명령 큐 순서다. Try_Seal이 빈 상태 판정과
	// 수신 worker의 Enqueue를 직렬화해 회수하기로 한 룸에 새 명령이 들어가지 않게 한다.
	scoped_lock lock{m_SessionManager.m_SessionsMutex};

	for (auto iter = m_CharacterSelectArenas.begin(); iter != m_CharacterSelectArenas.end();)
	{
		const SESSION_ID ownerSessionId = iter->first;
		const shared_ptr<CGameRoom>& simulation = iter->second;
		const auto bindingIter = m_SessionManager.m_GameplayBindingBySessionId.find(ownerSessionId);
		const bool isStillBound = bindingIter != m_SessionManager.m_GameplayBindingBySessionId.end() &&
								  bindingIter->second.pSimulation == simulation;

		if (isStillBound || nullptr == simulation || !simulation->Try_SealPrivateArenaForRetirement())
		{
			++iter;
			continue;
		}

		iter = m_CharacterSelectArenas.erase(iter);
	}
}

NS_END
