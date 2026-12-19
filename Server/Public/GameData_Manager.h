#pragma once

#include "Server_Defines.h"
#include "GameRoom.h"
#include "ClientSession.h"
#include "ServerBalanceNumericStore.h"
#include "Network/PacketFrame.h"
#include <future>

NS_BEGIN(LostArk::Shared)
class CPacketReader;
NS_END

NS_BEGIN(LostArk::Server)

class CSession_Manager;
class CRoom_Manager;
class CClientSession;
class CGameRoom;
// 활성 세대가 설치 bootstrap인지 검증된 후보인지 기록해 재시작 시 같은 경로로 복구한다.
enum class RUNTIME_GAMEPLAY_GENERATION_SOURCE : uint8_t
{
	PACKAGED_BASELINE,
	CANDIDATE
};

// Server가 2단계 승인 뒤 확정한 활성 세대 식별자다. 디스크에 남겨 다음 시작 시 복구한다.
// publisher의 current-candidate 포인터만으로 활성 세대를 선택하지 않는다.
// 주요 사용처 · CGameData_Manager::Commit_DataRevisionTransaction(GameData_Manager.cpp), CGameData_Manager::Initialize_Gameplay(GameData_Manager_Startup.cpp)
struct RUNTIME_ACTIVE_GAMEPLAY_GENERATION final
{
	// 세 identity가 모두 채워졌는지만 확인한다. 파일 내용과의 일치는 admission 단계가 검사한다.
	// 주요 호출 · CGameData_Manager::Persist_RuntimeGameplayActivation(ServerGameplayFile.cpp), CGameData_Manager::Recover_RuntimeActiveGameplayPointer(ServerGameplayFile.cpp)
	bool Is_Valid() const noexcept
	{
		return Revision.Is_Valid() && BootstrapContentRevision.Is_Valid() && NonValtanGameplayRevision.Is_Valid();
	}
	RUNTIME_GAMEPLAY_GENERATION_SOURCE eSource = RUNTIME_GAMEPLAY_GENERATION_SOURCE::PACKAGED_BASELINE;
	// Revision은 세대 identity, 나머지는 전체 bootstrap과 발탄 외 행의 실제 내용 identity다.
	// 세 값이 함께 있어야 발탄 후보가 더 최신인 다른 gameplay 행을 되돌리는 것을 검출할 수 있다.
	LostArk::Shared::GameplayDataRevision Revision{};
	LostArk::Shared::GameplayDataRevision BootstrapContentRevision{};
	LostArk::Shared::GameplayDataRevision NonValtanGameplayRevision{};
};

// 게시 세대와 승인·저장 작업을 소유한다. 수신은 이벤트를 남기고 방 worker가 한 tick의 시작에서 확정한다.
class CGameData_Manager final
{
private:
	friend class CServerGameplayContractRunner;
public:
	CGameData_Manager(CSession_Manager& sessions, ISessionEvents& events);
	// 서버가 활성화한 게임 데이터 세대와 게시 트랜잭션은 세션 관리자에 연결된 이 객체가 함께 관리한다.
	CGameData_Manager(const CGameData_Manager&) = delete;
	CGameData_Manager& operator=(const CGameData_Manager&) = delete;

private:
	friend int Run_ServerBingoContractTests();

public:
	// 입장과 방 전환이 같은 세션 잠금 안에서 기준 세대를 비교한다. 호출자가 잠금을 푼 뒤에도 쓸 수 있도록 강한 참조를 반환한다.
	shared_ptr<const CGameplayCatalog> Get_ActiveGenerationLocked() const noexcept;
	// 전환을 담당하는 룸 worker가 세대 승인·숫자 저장 중인지 확인한다.
	bool Is_TransferPaused() const noexcept;

	// Debug의 명시적인 오프라인 복구 진입점이다. Run과 같은 프로세스 잠금으로 동시 실행을 막는다.
	// 저장 포인터와 journal의 이전/다음 identity를 검증하고 다음 시작 세대를 설치본으로 돌린다.
	// 실행 중 encounter를 초기화하거나 폐기한 후보 파일을 다시 승인하지 않는다.
	static int Reset_ValtanRuntimeToPackaged();

	// 기동·종료와 수신·방 worker가 사용할 데이터 관리자 진입점이다.
	// CServerApp가 접속 수락 전에 실행 데이터와 방 관리자를 함께 준비한다.
	// 방 생성과 수치 밸런스 준비가 성공한 뒤 잠금 안에서 같은 세대의 방과 게임 데이터를 설치한다.
	bool Initialize_Gameplay(CRoom_Manager& rooms);
	void Shutdown_Gameplay(CRoom_Manager& rooms);
	void Release_ProcessLock() noexcept;
	void Admit_WorldEntry(
		CRoom_Manager& rooms,
		SESSION_ID sessionId,
		const LostArk::Shared::PACKET_FRAME& frame,
		LostArk::Shared::C2S_ENTER_WORLD enterWorld);
	// 디스크 확정 중인 수치 저장을 마무리하고, 남은 세대 승인 참여자에게 중단을 알린다.
	void Stop_Transactions(const CRoom_Manager& rooms);
	// 수신 callback이 남긴 제어 이벤트를 RoomThread에서 소비하고 세대 교체의 응답·기한·commit을 진행한다.
	void Update_GameData(const CRoom_Manager& rooms);
	// 해당 제어 패킷을 처리했으면 true다. 일반 게임 명령의 reader 위치는 건드리지 않는다.
	bool Handle_ControlFrame(
		SESSION_ID sessionId, LostArk::Shared::PACKET_TYPE type, LostArk::Shared::CPacketReader& reader);
	void Notify_SessionClosed(SESSION_ID sessionId);

private:
	struct SERVER_CONTROL_EVENT;
	void Prepare_RequestedRevision(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& request);
	// 준비/저장 future가 완료된 경우만 결과를 회수한다. 검증 → 모든 방 stage → 디스크 저장을 이어 간다.
	// 평소에는 Room_Loop의 제어 진행에서 호출하고, 종료 중에는 Shutdown이 worker 합류 뒤 이미 영속화 중인 결과를 회수할 때 호출한다.
	void Advance_NumericBalanceTransaction(const CRoom_Manager& rooms);
	// 숫자 조회는 현재 snapshot으로 응답하고 patch는 기준 revision 검사 뒤 불변 입력을 worker로 넘긴다.
	void Process_NumericBalanceEvent(const SERVER_CONTROL_EVENT& event);
	// 요청 sequence와 최신 숫자 revision을 응답에 담는다. 세션이 없으면 종료하며 송신 실패는 연결 종료를 요청한다.
	void Send_NumericBalanceResult(
		SESSION_ID sessionId, uint32_t sequence, LostArk::Shared::BALANCE_APPLY_RESULT result, string reason);
	// 저장 성공이면 모든 staged 방과 프로세스 카탈로그를 같은 tick 경계에서 교체한다.
	// 실패면 stage를 취소하고 입장 차단·요청자 상태를 해제한다. 디스크 확정 후 방 commit 실패는 fail-fast한다.
	void Finish_NumericBalanceTransaction(bool commit, string status);
	// RoomThread에서 요청자의 현재 발탄 방·boss를 확인하고 제한된 추적 snapshot을 reliable 응답으로 보낸다.
	void Process_ValtanDecisionTraceQuery(
		SESSION_ID sessionId, const LostArk::Shared::C2S_VALTAN_DECISION_TRACE_QUERY& request);
	// 여러 수신 worker의 이벤트를 상한 있는 큐로 옮긴다. 가득 차면 false이고 이벤트를 추가하지 않는다.
	bool Queue_ServerControlEvent(SERVER_CONTROL_EVENT&& event);
	// 후보 상대 경로가 후보 디렉터리 내부의 허용 파일인지 검증하고 물리 경로를 돌려준다.
	static bool Resolve_CandidateArtifactForAdmission(
		const std::filesystem::path& candidateDirectory,
		const string& relativePath,
		std::filesystem::path& resolvedPath,
		string& status);
	// 전체 bootstrap에서 발탄 외 행의 내용 identity를 계산한다. 발탄 후보가 다른 domain까지 바꾸는지 비교하는 입력이다.
	static bool Build_NonValtanGameplayRevisionForAdmission(
		const std::filesystem::path& bootstrapPath, LostArk::Shared::GameplayDataRevision& revision, string& status);
	// 후보 파일의 실제 bytes를 SHA-256 identity로 만든다. 경로 이름만으로 같은 내용을 승인하지 않는다.
	static bool Hash_GameplayFileForAdmission(
		const std::filesystem::path& path, LostArk::Shared::GameplayDataRevision& revision, string& status);
	// 현재 boss 본체에 이미 복사한 필드는 catalog 교체만으로 바뀌지 않는다.
	// encounter 재설정 transaction이 없으므로 해당 필드를 바꾼 후보는 승인 단계에서 거부한다.
	static bool Validate_ValtanHotReloadBaseProfile(
		const BOSS_RUNTIME_PROFILE* activeProfile, const BOSS_RUNTIME_PROFILE* candidateProfile, string& status);
	// 이전/다음 identity의 journal과 새 활성 포인터를 기록한다. 이후 메모리 commit이 실패하면 rollback 경로가 소비한다.
	static bool Persist_RuntimeGameplayActivation(
		const std::filesystem::path& runtimeRoot,
		uint32_t transactionSequence,
		const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& base,
		const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& candidate,
		string& status);
	// 미완료 세대 교체의 디스크 포인터를 base로 되돌린다. 실패 이유는 status에 남겨 복구 실패를 숨기지 않는다.
	static bool Rollback_RuntimeGameplayActivation(
		const std::filesystem::path& runtimeRoot, const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& base, string& status);
	// 메모리 commit까지 끝난 세대 교체의 journal을 정리한다. noexcept 정리 단계다.
	static void Complete_RuntimeGameplayActivation(const std::filesystem::path& runtimeRoot) noexcept;
	// 시작 시 저장 포인터와 journal을 검증해 복구할 identity를 정한다. 잘못된 입력은 임의 후보 선택으로 우회하지 않는다.
	static bool Recover_RuntimeActiveGameplayPointer(
		const std::filesystem::path& runtimeRoot,
		const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& packaged,
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION& active,
		bool& hasPersistedPointer,
		string& status,
		bool allowPackagedIdentityDrift = false);
	// 오프라인 복구가 검증한 설치본을 활성 포인터로 기록한다. 일반 입장·tick 중 호출하는 초기화가 아니다.
	static bool Reset_RuntimeGameplayActivationToPackaged(
		const std::filesystem::path& runtimeRoot, const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& packaged, string& status);
	// 같은 runtime 활성 기록을 두 Server가 동시에 쓰지 못하도록 제품 이름의 Win32 mutex를 얻는다.
	static bool Acquire_RuntimeGameplayProcessMutex(void*& handle, string& status);
	// 제품은 고정 전역 이름을 사용한다. friend 검사는 격리된 이름으로 같은 Win32 소유권 경로를 확인한다.
	static bool Acquire_NamedRuntimeGameplayProcessMutex(const wchar_t* name, void*& handle, string& status);
	// 보유한 Win32 mutex와 handle을 해제하고 nullptr로 비워 반복 종료에서도 중복 해제하지 않는다.
	static void Release_RuntimeGameplayProcessMutex(void*& handle) noexcept;
	// 시작 시 복구한 identity에 맞는 설치본 또는 후보 catalog를 로드·검증한다. 성공 결과만 Run이 활성 세대로 보관한다.
	static bool Load_RuntimeActiveGameplayGeneration(
		const std::filesystem::path& runtimeRoot,
		const shared_ptr<const CGameplayCatalog>& packagedGeneration,
		const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& packaged,
		shared_ptr<const CGameplayCatalog>& activeGeneration,
		RUNTIME_ACTIVE_GAMEPLAY_GENERATION& active,
		bool& isCandidate,
		string& status);
	// Run의 복구, 세대 확정, 수치 저장이 같은 영속 루트를 사용하도록 경로를 계산한다.
	// 검증용 override가 없고 저장소 루트를 찾지 못하면 빈 경로이며 폴더 생성이나 파일 검증은 하지 않는다.
	std::filesystem::path Resolve_RuntimeActiveGameplayRoot() const;
	// 대기 중인 모든 방의 stage를 취소하고 참여자에게 실패를 보낸 뒤 transaction을 비운다.
	void Abort_DataRevisionTransaction(string reason);
	// 참여자와 기준 세대를 재검사하고 디스크 identity 및 모든 방의 세대를 확정한다. 부분 세대 적용을 정상 성공으로 반환하지 않는다.
	bool Commit_DataRevisionTransaction(const CRoom_Manager& rooms);
	// prepare 때 고정한 session·binding·simulation이 여전히 동일한지 검사한다. 이탈·교체는 전체 승인 실패다.
	bool Validate_DataRevisionTransactionMembership(const CRoom_Manager& rooms, string& status);
	// 참여 Client가 presentation을 준비하도록 후보 revision과 필요한 lane을 reliable 큐에 넣는다.
	bool Send_DataRevisionPrepare(
		const shared_ptr<CClientSession>& session, const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& request);
	// prepare 요청 identity와 최종 활성 revision을 담아 성공/실패를 통지한다. bool은 응답 enqueue 결과다.
	bool Send_DataRevisionResult(
		const shared_ptr<CClientSession>& session,
		const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& request,
		LostArk::Shared::DATA_REVISION_RESULT result,
		const LostArk::Shared::GameplayDataRevision& activeRevision,
		string reason);

private:
	// 세션 관리자가 먼저 생성되고 더 오래 산다. 방 목록은 필요한 tick·종료 호출에서만 빌린다.
	CSession_Manager& m_SessionManager;
	// 큐 안의 지연 입장을 제자리에서 되돌려 뒤의 제어 이벤트와 처리 순서를 보존한다.
	// 앱은 워커를 모두 종료한 뒤 해제된다. 보류한 입장도 같은 라우터에 전달한다.
	ISessionEvents& m_Events;
	enum class SERVER_CONTROL_EVENT_KIND : uint8_t
	{
		DATA_REVISION_REQUEST,
		DATA_REVISION_RESPONSE,
		SESSION_DISCONNECTED,
		VALTAN_DECISION_TRACE_QUERY,
		BALANCE_QUERY,
		BALANCE_PATCH,
		BALANCE_DEFERRED_ENTRY
	};

	// 수신 스레드에서 룸 스레드로 넘길 값 복사본이다. eKind가 사용할 payload를 고른다.
	// candidate는 읽기 전용 강한 참조로 유지하고 revision 값으로 검증 당시 내용을 묶는다.
	// 주요 사용처 · CGameData_Manager::Queue_ServerControlEvent(GameData_Manager.cpp), CGameData_Manager::Update_GameData(GameData_Manager.cpp)
	struct SERVER_CONTROL_EVENT final
	{
		SERVER_CONTROL_EVENT_KIND eKind = SERVER_CONTROL_EVENT_KIND::SESSION_DISCONNECTED;
		SESSION_ID iSessionId = INVALID_SESSION_ID;
		LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST RevisionRequest{};
		LostArk::Shared::C2S_DATA_REVISION_PREPARE_RESPONSE RevisionResponse{};
		LostArk::Shared::C2S_VALTAN_DECISION_TRACE_QUERY DecisionTraceQuery{};
		LostArk::Shared::C2S_BALANCE_QUERY BalanceQuery{};
		LostArk::Shared::C2S_BALANCE_PATCH BalancePatch{};
		LostArk::Shared::PACKET_FRAME DeferredEntry{};
		shared_ptr<const CGameplayCatalog> pCandidateGeneration;
		LostArk::Shared::GameplayDataRevision BaseBootstrapContentRevision{};
		LostArk::Shared::GameplayDataRevision CandidateBootstrapContentRevision{};
		LostArk::Shared::GameplayDataRevision BaseNonValtanGameplayRevision{};
		LostArk::Shared::GameplayDataRevision CandidateNonValtanGameplayRevision{};
	};

	// prepare 당시의 연결과 방을 고정해 두고 응답 및 commit 직전에 동일한 참가자인지 확인한다.
	// 주요 사용처 · CGameData_Manager::Abort_DataRevisionTransaction(GameData_Manager.cpp), CGameData_Manager::Commit_DataRevisionTransaction(GameData_Manager.cpp)
	// 준비 시점의 세션과 소속 방을 고정해 둔다. 승인 지연은 미응답인지, 응답했으나 준비를 거절했는지 두 플래그를 함께 봐야 구별된다.
	struct DATA_REVISION_PARTICIPANT final
	{
		SESSION_ID iSessionId = INVALID_SESSION_ID;
		LostArk::Shared::WORLD_ID eWorldId = LostArk::Shared::WORLD_ID::END;
		shared_ptr<CClientSession> pSession;
		shared_ptr<CGameRoom> pSimulation;
		bool hasResponded = false;
		bool isReady = false;
	};

	// RoomThread가 진행하는 한 번의 전원 승인 상태다. 요청자 0은 비활성이며 Deadline 이후에는 취소한다.
	// 주요 사용처 · CGameData_Manager::Abort_DataRevisionTransaction(GameData_Manager.cpp), CGameData_Manager::Commit_DataRevisionTransaction(GameData_Manager.cpp)
	struct DATA_REVISION_TRANSACTION final
	{
		// 주요 호출 · CGameData_Manager::Abort_DataRevisionTransaction(GameData_Manager.cpp), CGameData_Manager::Commit_DataRevisionTransaction(GameData_Manager.cpp)
		bool Is_Active() const noexcept
		{
			return INVALID_SESSION_ID != iRequesterSessionId;
		}
		SESSION_ID iRequesterSessionId = INVALID_SESSION_ID;
		LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST Request{};
		shared_ptr<const CGameplayCatalog> pCandidateGeneration;
		LostArk::Shared::GameplayDataRevision BaseBootstrapContentRevision{};
		LostArk::Shared::GameplayDataRevision CandidateBootstrapContentRevision{};
		LostArk::Shared::GameplayDataRevision BaseNonValtanGameplayRevision{};
		LostArk::Shared::GameplayDataRevision CandidateNonValtanGameplayRevision{};
		// 준비할 때 세션 ID 순으로 정렬한 명단이다. 이후 답변을 같은 ID의 행에 기록하고 전체가 준비됐는지 이 명단으로 검사한다.
		vector<DATA_REVISION_PARTICIPANT> Participants;
		// 후보 세대를 준비한 방의 수명을 확정·취소까지 유지한다. 진행 중 방이 바뀌었는지는 현재 방 목록의 개수와 각 방의 동일성을 함께 대조한다.
		vector<shared_ptr<CGameRoom>> Simulations;
		std::chrono::steady_clock::time_point Deadline{};
	};

	// 완료 직후 늦게 도착한 정상 응답을 새 transaction 응답과 혼동하지 않도록 짧게 보관하는 identity다.
	// 사용처 · CGameData_Manager::Abort_DataRevisionTransaction(GameData_Manager.cpp), CGameData_Manager::Update_GameData(GameData_Manager.cpp)
	struct DATA_REVISION_RESPONSE_TOMBSTONE final
	{
		SESSION_ID iSessionId = INVALID_SESSION_ID;
		uint32_t iTransactionSequence = 0u;
		LostArk::Shared::GameplayDataRevision CandidateRevision{};
		uint32_t iRequiredPresentationLaneMask = 0u;
		std::chrono::steady_clock::time_point ExpiresAt{};
	};

	shared_ptr<const CGameplayCatalog> m_pActiveGameplayGeneration;
	// manifest 세대 identity와 bootstrap 내용 identity를 분리해 보관한다.
	// 오래된 발탄 후보에 섞인 다른 domain 행이 최신 gameplay를 되돌리는 것을 막는 비교 기준이다.
	LostArk::Shared::GameplayDataRevision m_ActiveGameplayBootstrapContentRevision{};
	LostArk::Shared::GameplayDataRevision m_ActiveNonValtanGameplayRevision{};
	bool m_isActiveGameplayGenerationFromCandidate = false;
	bool m_isRuntimeActivePersistenceEnabled = false;
	std::filesystem::path m_RuntimeActiveGameplayRootOverride;
	void* m_hRuntimeGameplayProcessMutex = nullptr;
	// 수신 callback은 상한 있는 제어 이벤트만 남긴다. RoomThread는 큐를 비운 뒤 큐 잠금을 놓는다.
	// 이후 방에 접근할 때 sessions → room 잠금 순서를 유지해 수신 경로와 교착을 피한다.
	static constexpr size_t MAX_SERVER_CONTROL_EVENTS = 256u;
	mutex m_ServerControlMutex;
	deque<SERVER_CONTROL_EVENT> m_ServerControlEvents;

	// 입장과 세대 확정이 엇갈리지 않도록 하는 상위 잠금이다. sessions 잠금보다 먼저 얻는다.
	mutex m_DataRevisionAdmissionMutex;
	DATA_REVISION_TRANSACTION m_DataRevisionTransaction;

	// 밸런스 worker의 준비/저장 결과다. Prepared가 후보 bytes와 generation의 수명을 함께 유지한다.
	// 비동기 밸런스 작업이 만든 후보와 revision 또는 실패 사유를 전달한다. 서버 제어 단계가 작업 완료 뒤 이를 받아 처리한다.
	struct BALANCE_WORK_RESULT final
	{
		shared_ptr<SERVER_BALANCE_PREPARED> Prepared;
		LostArk::Shared::GameplayDataRevision BootstrapRevision{}, NonValtanRevision{};
		LostArk::Shared::BALANCE_APPLY_RESULT Failure = LostArk::Shared::BALANCE_APPLY_RESULT::INVALID_CHANGE;
		bool Succeeded = false;
		string Status;
	};

	// std::async가 store와 요청의 사본을 소유한다. 준비는 파일 검증까지, 저장은 준비한 바이트의 영속화만 담당한다.
	static BALANCE_WORK_RESULT Prepare_NumericBalanceCandidate(
		const CServerBalanceNumericStore& store,
		const LostArk::Shared::C2S_BALANCE_PATCH& request,
		const std::filesystem::path& runtimeRoot,
		const RUNTIME_ACTIVE_GAMEPLAY_GENERATION& runtimeBase);
	static BALANCE_WORK_RESULT Persist_NumericBalanceCandidate(
		const CServerBalanceNumericStore& store, const shared_ptr<SERVER_BALANCE_PREPARED>& prepared);

	// RoomThread가 숫자 세대 상태를 소유한다. worker는 저장소 복사본과 Prepared만 사용한다.
	// Shutdown은 RoomThread 합류 후 이 상태의 정리를 이어받는다. 저장 성공 결과는 방과 store에 확정한 다음 세션을 중지한다.
	CServerBalanceNumericStore m_NumericBalanceStore;
	std::future<BALANCE_WORK_RESULT> m_NumericBalanceWorker;
	BALANCE_WORK_RESULT m_NumericBalancePrepared;
	vector<shared_ptr<CGameRoom>> m_NumericBalanceSimulations;
	SESSION_ID m_NumericBalanceRequester = INVALID_SESSION_ID;
	uint32_t m_NumericBalanceRequestSequence = 0u;
	uint32_t m_NumericBalanceTransactionSequence = 0u;
	bool m_NumericBalancePersisting = false;
	// m_DataRevisionAdmissionMutex로 보호한다. 숫자 변경을 디스크에 확정하는 동안만 새 입장을 미룬다.
	bool m_NumericAdmissionPaused = false;

	// 지연 응답 기록에도 상한과 만료를 두어 종료된 transaction 때문에 메모리가 계속 늘지 않게 한다.
	static constexpr size_t MAX_DATA_REVISION_RESPONSE_TOMBSTONES = 1024u;
	// 지연 응답은 세션·회차·후보 세대로 대조한다. 새 기록은 뒤에 붙이고 상한에 닿으면 앞의 기록부터 버리므로 오래된 패킷은 만료 시각도 확인한다.
	deque<DATA_REVISION_RESPONSE_TOMBSTONE> m_DataRevisionResponseTombstones;

private:
	// GameData_Manager.cpp
	static auto Remove_ExpiresAt(
		deque<DATA_REVISION_RESPONSE_TOMBSTONE>& entries, const std::chrono::steady_clock::time_point now);
	static auto Find_Status(
		deque<DATA_REVISION_RESPONSE_TOMBSTONE>& entries,
		SERVER_CONTROL_EVENT& event,
		const LostArk::Shared::C2S_DATA_REVISION_PREPARE_RESPONSE& response);
	static bool Matches_Status(
		SERVER_CONTROL_EVENT& event,
		const LostArk::Shared::C2S_DATA_REVISION_PREPARE_RESPONSE& response,
		const DATA_REVISION_RESPONSE_TOMBSTONE& identity);
	static bool Is_IsReady(const DATA_REVISION_PARTICIPANT& participant);

	// ServerGameplayFile.cpp
	static int Finish_ValtanRuntimeToPackaged(void*& processMutex, const int code);

};

NS_END
