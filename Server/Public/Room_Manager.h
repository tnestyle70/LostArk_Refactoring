#pragma once

#include "Server_Defines.h"
#include "GameRoom.h"
#include <future>

NS_BEGIN(LostArk::Server)

class CSession_Manager;
class CGameData_Manager;
class CClientSession;
class CGameRoom;

// 공유 월드, 세션별 선택창과 경기별 방을 소유한다. 방의 tick을 끝낸 뒤에만 이번 전환을 처리한다.
class CRoom_Manager final
{
	friend class CGameData_Manager;
	friend class CServerGameplayContractRunner;
public:
	// 세션·게임 데이터 관리자 한 쌍에 연결된 방 등록과 전송 상태는 복사하지 않는다.
	CRoom_Manager(const CRoom_Manager&) = delete;
	CRoom_Manager& operator=(const CRoom_Manager&) = delete;
	CRoom_Manager(CRoom_Manager&&) = default;

private:
	friend int Run_ServerBingoContractTests();

public:
	// 호출자가 세션 잠금을 보유한다. 공유 월드 → 선택창 → 경기 순서로 강한 참조를 고정한다.
	vector<shared_ptr<CGameRoom>> Collect_SimulationsLocked() const;

	// 룸 worker 합류 뒤 콜로세움 비동기 준비를 취소하고 결과를 회수한다.
	void Stop_RoomPreparation();
	// 모든 방이 같은 세대를 본 뒤 순차 tick하고 이후에 전환과 빈 방 회수를 처리한다.
	// CServerApp의 방 틱이 고정 경과 시간과 스케줄러 측정값을 넘긴다.
	// 방을 갱신한 다음 발생한 이동 요청까지 같은 틱이 회수한다.
	void Update_Rooms(float fixedDeltaSeconds, const SERVER_ROOM_SCHEDULER_METRICS& schedulerMetrics);

private:
	using SHARED_WORLDS = map<LostArk::Shared::WORLD_ID, shared_ptr<CGameRoom>>;
	// friend인 CGameData_Manager::Initialize_Gameplay가 후보 데이터 세대로 공유 방과
	// 캐릭터 선택 방의 생성 가능 여부를 검사한다.
	// 준비 실패 시 현재 방 등록소에는 설치하지 않는다.
	bool Stage_StartupWorlds(const shared_ptr<const CGameplayCatalog>& generation, SHARED_WORLDS& stagedWorlds);
	// CGameData_Manager가 기동·종료 중 세션 잠금을 잡고 방 목록과 활성 세대를 함께 바꾼다.
	// 다른 호출자가 방만 먼저 설치하면 이전 세대와 섞인다.
	void Install_StartupWorldsLocked(SHARED_WORLDS worlds);
	// 입장 요청이 쓸 방을 구한다. 공유 월드는 기존 방을 차용하고 선택창은 session 전용 방을 준비한다.
	// 준비 실패는 nullptr이며, 성공만으로 binding이나 실제 입장이 확정되지는 않는다.
	shared_ptr<CGameRoom> Acquire_EntrySimulation(SESSION_ID sessionId, LostArk::Shared::WORLD_ID worldId);
	// m_SessionsMutex 안에서 world의 소유 참조를 복사한다. 등록되지 않은 world는 nullptr다.
	shared_ptr<CGameRoom> Find_SharedSimulation(LostArk::Shared::WORLD_ID worldId);
	// 수신 경로가 session·세대·방 identity를 다시 검사하고 binding, REGISTER_SESSION, ENTER_WORLD를 연결한다.
	// 실패 위치는 out 인자에 기록한다. 등록 뒤 입장 실패는 LEAVE를 예약해 먼저 들어간 등록을 정리한다.
	bool Bind_AndEnqueueEntry(
		SESSION_ID sessionId,
		LostArk::Shared::WORLD_ID worldId,
		const shared_ptr<CGameRoom>& simulation,
		LostArk::Shared::C2S_ENTER_WORLD enterWorld,
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON& outFailureReason,
		int& outNativeErrorCode,
		string& outFailureContext);
	// 퇴장 명령을 소비한 빈 선택창 방의 ingress를 봉한 뒤 소유 map에서 제거한다.
	void Retire_QuiescentCharacterSelectArenas();
	// 참가자가 모두 빠지고 queued 명령도 끝난 콜로세움 경기 방을 제거한다.
	void Retire_QuiescentColosseumMatches();
	// 월드 이동에 필요한 경기 방을 불변 catalog와 취소 flag를 캡처한 worker에서 준비한다. 아직 참가자를 이동하지 않는다.
	bool Begin_ColosseumPreparation(const shared_ptr<CGameRoom>& source, const SERVER_WORLD_TRANSFER_REQUEST& transfer);
	// 완료된 경기 준비 결과를 회수한다. 세대 저장으로 입장이 잠겼으면 완료 결과를 유지한 채 다음 tick까지 미룬다.
	void Advance_ColosseumPreparation();
	// 방이 확정한 이동 요청을 소비한다. 실제 연결 변경과 reliable 입장 준비는 Transfer_SessionWorld에 모은다.
	void Handle_WorldTransfers(const shared_ptr<CGameRoom>& sourceSimulation);

	// 이동 실패의 진단과 보상 작업 결과다. source가 보존된 거절과 이미 시작된 이동의 정리를 구분한다.
	// 검사 사용처 · CServerGameplayContractRunner::Run_CharacterAdmission(ServerGameplayContractTests_CharacterAdmission.cpp), CServerGameplayContractRunner::Run_ColosseumMatchContracts(ServerGameplayContractTests_ColosseumMatch.cpp)
	struct SESSION_WORLD_TRANSFER_FAILURE final
	{
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON eReason =
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::SERVER_SESSION_BIND_FAILED;
		int iNativeErrorCode = 0;
		string strContext;
		bool bRollbackCleanupRequired = false;
		bool bSourcePreservedOnRejection = false;
		bool bRollbackCleanupEnqueued = false;
		LostArk::Shared::PARTY_TRANSFER_RESULT ePartyResult =
			LostArk::Shared::PARTY_TRANSFER_RESULT::REJECTED_MEMBER_UNAVAILABLE;
	};

	// 파티·가이드·경기 이동은 전체 참가자의 입장과 reliable FIFO 준비 뒤 source·binding을 교체한다.
	// 일반 단독 이동은 목적지 REGISTER/ENTER를 enqueue한 뒤 source 퇴장과 binding을 확정한다.
	// 실패 출력은 source 보존 여부와 필요한 LEAVE 보상 예약 여부를 구분한다.
	bool Transfer_SessionWorld(
		const shared_ptr<CGameRoom>& sourceSimulation,
		const SERVER_WORLD_TRANSFER_REQUEST& transfer,
		SESSION_WORLD_TRANSFER_FAILURE& outFailure);

private:
	// 입장과 전환은 같은 잠금 아래 세션 binding과 활성 세대를 함께 검사한다. 두 owner는 방 관리자보다 오래 산다.
	CSession_Manager& m_SessionManager;
	CGameData_Manager& m_GameData;
	// 프로세스가 공유 방과 활성 gameplay 세대를 소유한다. 각 방은 같은 읽기 전용 세대를 참조한다.
	SHARED_WORLDS m_SharedGameRooms;
	// 개인 선택창은 owner session ID, 콜로세움은 Server가 발급한 경기 ID로 다른 simulation을 소유한다.
	// 같은 세션에 다른 선택 방이 다시 등록되면 입장을 되돌린다. 개인 방이 남았을 때에는 세션 키와 실제 연결된 방 포인터를 맞춰 본다.
	unordered_map<SESSION_ID, shared_ptr<CGameRoom>> m_CharacterSelectArenas;
	// 경기 번호별 방을 보관해 번호 순으로 순회하면서 종료 가능한 경기만 지운다. 참가 세션의 방 연결 여부와 룸 자체의 봉인 성공 여부가 회수 기준이다.
	map<uint64_t, shared_ptr<CGameRoom>> m_ColosseumMatches;
	uint64_t m_iNextColosseumMatchId = 1u;

	// 준비 worker가 돌려주는 방과 실패 문맥이다. ElapsedMilliseconds는 준비 경과 시간(ms)이다.
	// 콜로세움 준비 작업이 생성한 방의 소유권과 상태 메시지·경과 시간(ms)을 완료 처리에 전달한다.
	struct COLOSSEUM_PREPARATION_RESULT final
	{
		shared_ptr<CGameRoom> Room;
		string Status;
		double ElapsedMilliseconds = 0.;
	};

	// worker는 세대와 협력 취소 flag를 값으로 보유한다. 완성된 방만 후속 전환에 전달한다.
	static COLOSSEUM_PREPARATION_RESULT Prepare_ColosseumRoom(
		const shared_ptr<const CGameplayCatalog>& generation, const shared_ptr<atomic_bool>& cancelled);
	// future의 조회·회수는 RoomThread가 소유한다. worker는 불변 입력과 취소 flag만 캡처한다.
	// this나 살아 있는 session/player 컨테이너는 worker에 넘기지 않는다.
	// 종료 시에는 RoomThread 합류 뒤 Shutdown이 취소를 요청하고 이 future의 남은 결과를 회수한다.
	std::future<COLOSSEUM_PREPARATION_RESULT> m_ColosseumPreparationWorker;
	shared_ptr<atomic_bool> m_ColosseumPreparationCancelled;
	shared_ptr<CGameRoom> m_ColosseumPreparationSource;
	SERVER_WORLD_TRANSFER_REQUEST m_ColosseumPreparationTransfer;
	shared_ptr<CGameRoom> m_PreparedColosseumRoom;
	bool m_bRoomPerformanceLogWarningReported = false;

private:
	// Room_Manager.cpp
	static bool Stage_SharedSimulation(
		SHARED_WORLDS& stagedSharedSimulations,
		const shared_ptr<const CGameplayCatalog>& generation,
		const LostArk::Shared::WORLD_ID worldId);

	// Room_Manager_Transfers.cpp
	static bool Has_PSimulation(auto& entries, const shared_ptr<CGameRoom>& room);
	static void Set_Failure(
		SESSION_WORLD_TRANSFER_FAILURE& outFailure,
		const shared_ptr<CGameRoom>& sourceSimulation,
		const SERVER_WORLD_TRANSFER_REQUEST& transfer,
		const LostArk::Shared::SESSION_DIAGNOSTIC_REASON reason,
		const int nativeErrorCode,
		const string_view stage,
		const bool rollbackRequired = false,
		const bool rollbackEnqueued = false);

public:
	// CServerApp의 세션·게임 데이터 관리자를 차용한다. 생성한 방과 각 세션의 바인딩이 같은 관리자들을 통해 연결된다.
	CRoom_Manager(CSession_Manager& sessions, CGameData_Manager& gameData) noexcept
		: m_SessionManager(sessions), m_GameData(gameData)
	{
	}
};

NS_END
