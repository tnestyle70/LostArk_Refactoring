#pragma once

#include "Server_Defines.h"

// 한 게임 방의 플레이어·월드 상태를 소유하고, 수신 명령 처리·고정 tick 진행·복제를 연결하는 인터페이스를 선언한다.

// 수신 스레드에서 룸 큐로 넘기는 값 명령과 룸 간 이동 요청 형식을 사용한다.
#include "RoomCommand.h"
#include "RoomTickMetrics.h"
#include "ArenaAssemblyCountdown.h"
#include "KoukuRaidRuntime.h"
#include "KoukuMarioRuntime.h"
#include "KoukuRoomState.h"
#include "ValtanNextPatternRuntime.h"
// 생성 준비 중 빌드 작업의 취소 여부를 차용한 atomic_bool로 확인한다.

// 룸이 소유할 플레이어 값 상태와 입장 후보·재화·피격 처리 형식을 사용한다.
#include "ServerPlayer.h"
// 룸의 보스·몬스터 등 월드 개체와 pattern occurrence 상태를 값으로 보관한다.
#include "ServerWorldEntity.h"
// 월드의 배치·진입 위치·trigger 설정을 읽는 카탈로그와 배치 형식을 사용한다.
#include "WorldBootstrap.h"
// 공유하는 불변 gameplay 세대와 스킬·보스·패턴 정의의 조회 형식을 제공한다.
#include "GameplayCatalogGenerations.h"
// 룸별 아이템 정의와 구매·장착·지급 검증 카탈로그를 소유한다.
#include "ItemCatalog.h"
// 장착 칭호의 유효 ID를 검사하는 룸별 카탈로그를 소유한다.
#include "HonorTitleCatalog.h"
// 승선·탈것 이동과 스킬에 필요한 정의 카탈로그를 소유한다.
#include "VehicleCatalog.h"
// 가이드 대사·trigger·행동 조합 정의를 소유하고 대사 예약에 GUIDE_TRIGGER를 받는다.
#include "GuideCatalog.h"
// 발탄 클리어 때 지급할 직업별 item ID 목록을 읽는 객체를 소유한다. 실제 지급은 룸이 맡는다.
#include "ValtanClearRewards.h"
// 플레이어의 스킬 시작과 진행을 처리하는 룸 소유 시스템을 선언한다.
#include "PlayerSkillSystem.h"
// 투사체 등 전투 개체 런타임과 stage 준비 transaction·고정 대상 형식을 사용한다.
#include "CombatObjectRuntime.h"
// 콜로세움 용병별 위협 평가 상태를 값 멤버로 보관한다.
#include "ColosseumThreatAssessment.h"
// 룸 navigation과 지면 점·지지면·탐색 계측 형식을 사용한다.
#include "ServerNavigation.h"
// 플레이어·보스 이동에 공유되는 룸 충돌 시스템을 소유한다.
#include "ServerCollisionSystem.h"
// 공간 trigger 처리와 상호작용 prompt·Mario 진입 판정 형식을 사용한다.
#include "ServerTriggerSystem.h"
// spawn 그룹의 정의·entry·anchor를 읽고 몬스터 생성 입력으로 받는다.
#include "SpawnGroupBootstrap.h"
// spawn 그룹의 웨이브 진행 상태를 룸 안에 소유한다.
#include "SpawnGroupRuntime.h"
// 일반 몬스터 판단을 실행하는 룸 소유 객체를 선언한다.
#include "MonsterBrain.h"
// 월드 NPC의 행동 진행을 처리하는 룸 소유 객체를 선언한다.
#include "NpcBehaviorRuntime.h"
// 발탄 본체와 종속 개체의 판단 객체를 소유하고 선택 기록을 조회한다.
#include "ValtanBrain.h"
// 쿠크 보스의 패턴 판단을 실행하는 룸 소유 객체를 선언한다.
#include "KoukuSaydonBrain.h"
// 쿠크 패턴의 판정 ledger·출력·대상 창과 카드미로·빙고 상태를 사용한다.
#include "KoukuSaydonLogicRuntime.h"
// 되돌릴 수 있는 기둥 상태를 일반 월드 파괴와 별도 런타임으로 소유한다.
#include "EncounterPropRuntime.h"
// 에스더 사용 시스템과 소환 예약이 차용하는 roster 항목 형식을 사용한다.
#include "EstherSkillSystem.h"
// 에스더 장판 예약이 차용하는 ZONE 형식을 사용한다.
#include "Gameplay/EstherStrikeContract.h"
// 워터팡 경기의 현재 event 표본 조회 형식을 선언한다.
#include "Gameplay/MaharakaWaterpangContract.h"
// 월드 파괴 정의와 pickup descriptor를 읽어 룸 안에 보관한다.
#include "WorldDestructionBootstrap.h"
// 파괴 상태·transaction·전이와 live event를 룸에서 관리한다.
#include "WorldDestructionRuntime.h"
// 입장 전 미리 조립한 송신 frame을 입장 후보가 값으로 소유한다.
#include "Network/PacketFrame.h"
// 입장 준비 실패를 연결 진단 reason으로 호출자에게 전달한다.
#include "Network/SessionDiagnostic.h"

// 큐 깊이·vector cursor·개수와 용량을 size_t로 표현한다.

// FIFO 입력·정리·월드 이동과 가이드 대사 예약 큐를 소유한다.

// 플레이어 값과 ID/문자열 키별 runtime 상태를 정렬된 map에 보관한다.

// 불변 catalog와 입장 후보는 공유 소유하고 세션 목록은 weak_ptr로 차용하며 종속 brain은 단독 소유한다.

// 수신 큐·정리 identity·공유 계측 조회를 룸 worker와 수신 경로 사이에서 동기화한다.

// 예약·최근 응답·실행 상태가 없는 경우를 기본값이 있는 실제 상태와 구분한다.

// Mario 배치 선택과 장비 재련이 서로 다른 난수 엔진을 소유한다.

// 입장 batch 준비에서 앞서 준비한 후보 목록을 복사 없이 차용한다.

// stable ID·진단·원본 bytes와 대사 상태의 문자열을 소유한다.

// 실패 출처와 검증 메시지 입력을 호출 동안 복사 없이 받는다.

// session/player/entity ID와 요청 sequence를 키로 룸 내부 상태를 찾는다.

// 정리 대기 session과 가이드의 진입 공간 집합을 중복 없이 보관한다.

// 세대·플레이어 입장 frame·실행 개체·예약·관측 event의 가변 길이 목록을 소유한다.

NS_BEGIN(LostArk::Server)

namespace chrono = std::chrono;

class CServerGameplayContractRunner;

class CClientSession;

// ServerApp이 한 simulation의 수명을 소유한다. 정상 gameplay 변경은 룸 worker가 직렬로 실행한다.
// 수신 경로는 Enqueue로 값 명령을 전달하며 command mutex가 모든 gameplay 멤버를 보호하는 것은 아니다.
// 준비 생성과 worker 합류 뒤 종료 중 제어는 해당 worker와 겹치지 않는 호출자 수명 관리가 전제다.
class CGameRoom final
{
public:
	// 디버그 트리거도 실제 방의 시퀀스와 스폰 상태를 사용한다.
	bool Activate_DebugTriggerTarget(
		LostArk::Shared::PLAYER_ID playerId, bool replay, WORLD_TRIGGER_ACTION_KIND kind, const string& id);

	// 고정 틱과 명령 큐
	// ServerApp 룸 worker가 delta 초와 스케줄 표본을 전달한다. 정리 전체/일반 최대 256개를 잠금 밖에서 처리한다.
	// 그 뒤 simulation·송신을 순서대로 진행하며 중간 실패는 이미 바뀐 상태를 되돌리지 않는다.
	// ready가 아니면 즉시 반환한다. 잘못된 delta도 앞선 명령 소비까지 취소하지는 않는다.
	// 검사 호출 · CServerGameplayContractRunner::Run_BattleItemsOnly(ServerGameplayContractTests_BattleItems.cpp), CServerGameplayContractRunner::Run_CharacterAdmission(ServerGameplayContractTests_CharacterAdmission.cpp)
	void Tick(float fixedDeltaSeconds, const SERVER_ROOM_SCHEDULER_METRICS& schedulerMetrics = {});
	// Enqueue_Detailed의 결과를 허용 bool로 줄인다. MOVE/AIM 유실과 LEAVE 중복도 true일 수 있다.
	bool Enqueue(ROOM_COMMAND command);
	// 수신/제어 경로가 값을 넘긴다. session 식별자 검증 후 mutex 아래 ready·봉인·정리 대기·용량을 검사한다.
	// 허용한 명령은 큐가 소유한다. LEAVE는 별도 우선 큐에서 session별로 합치고 공유 일반 큐의 같은 session 명령을 지운다.
	// 이미 Tick 지역 큐로 가져온 명령까지 취소하는 것은 아니다. MOVE/AIM은 stream 경계 안에서 최신 값으로 합친다.
	ROOM_COMMAND_ENQUEUE_RESULT Enqueue_Detailed(ROOM_COMMAND command);
	// ServerApp이 판정 enum에 현재 큐 깊이·봉인·최초 실패를 붙인다. 원래 enqueue 시점의 snapshot은 아니다.
	string Describe_EnqueueResult(ROOM_COMMAND_ENQUEUE_RESULT result) const;

	// 방 상태와 진단
	// 생성 시 결정한 simulation의 월드 ID다. shared/private 여부를 이 ID만으로 판별하지 않는다.
	// 주요 호출 · CRoom_Manager::Bind_AndEnqueueEntry(Room_Manager.cpp), CRoom_Manager::Begin_ColosseumPreparation(Room_Manager_Transfers.cpp)
	LostArk::Shared::WORLD_ID Get_WorldId() const
	{
		return m_eWorldId;
	}

	// 준비 또는 룸 실행 실패 상태를 그대로 읽는다. 이 getter 자체는 mutex/atomic 동기화를 제공하지 않는다.
	// 주요 호출 · CRoom_Manager::Acquire_EntrySimulation(Room_Manager.cpp), CRoom_Manager::Prepare_ColosseumRoom(Room_Manager_Transfers.cpp)
	bool Is_Ready() const
	{
		return m_isReady;
	}

	// 현재 진단 문자열을 차용한다. 다른 제어/실행이 갱신할 수 있으므로 호출자는 룸 접근 순서를 지켜야 한다.
	// 주요 호출 · CRoom_Manager::Acquire_EntrySimulation(Room_Manager.cpp), CRoom_Manager::Prepare_ColosseumRoom(Room_Manager_Transfers.cpp)
	const string& Get_Status() const
	{
		return m_strStatus;
	}

	// 진단/검증 경로가 mutex 아래 최초 실패를 복사한다. 기록이 없으면 false이며 outFailure는 보존한다.
	bool Try_GetRuntimeFailure(SERVER_ROOM_RUNTIME_FAILURE& outFailure) const;
	// 성능 로그/검증 경로가 mutex 아래 최근 계측값의 복사본을 받는다.
	SERVER_ROOM_PERFORMANCE_METRICS
	Get_PerformanceMetrics() const;
	// Tick 직후 같은 룸 worker의 ServerApp이 최신 진단 한 줄을 가져가며 멤버를 비운다. 별도 mutex는 없다.
	string Take_PerformanceDiagnostic();

	// 월드 입장·퇴장과 파티 전환
	// 모든 룸 Tick 뒤 ServerApp이 FIFO 요청을 이동해 받는다. 빈 큐는 false이며 출력은 유지한다.
	// 성공 시 Bern 선박 복귀 기억도 갱신하지만 실제 월드 전환 성공이 확정된 것은 아니다.
	bool Try_DequeueWorldTransfer(SERVER_WORLD_TRANSFER_REQUEST& outTransfer);
	// ServerApp 룸 worker가 비어 있는 Character Select 방의 회수 직전에 호출한다.
	// 큐·전환·session/player lookup이 비면 입력을 봉인한다. 이미 봉인된 방도 true이며 객체 삭제는 호출자 책임이다.
	bool Try_SealPrivateArenaForRetirement();
	// 일반 단독 전환에서 룸 worker가 대상 REGISTER/ENTER를 예약한 뒤 source Leave를 확정한다.
	// 다음 대상 Tick 전에 기존 player binding을 해제한다. 준비 안 됨/없는 session은 false다.
	bool Commit_WorldTransferDeparture(SESSION_ID sessionId);
	// ServerApp의 월드 전환과 Transfer_PartyTo가 단독 guide owner의 admission 경로를 선택한다.
	// 룸 실행 스레드에서 ServerApp의 session-binding mutex를 보유한 호출 전제이며 내부 잠금은 없다.
	// Bern의 같은 실제 session·안내 actor·binding만 허용한다. 월드 이탈 대기는 binding이 없는 경우에 true다.
	bool Has_PersonalGuideOwner(const shared_ptr<CClientSession>& ownerSession) const;
	// 검사 호출 · CServerGameplayContractRunner::Run_GuideAI(ServerGameplayContractTests_Guide.cpp)
	bool Transfer_PartyTo(
		CGameRoom& target,
		const vector<SESSION_ID>& leaderFirstSessionIds,
		LostArk::Shared::PARTY_TRANSFER_RESULT& outResult,
		string& status,
		const string& raidReturnNpcPlacementId = {},
		const string& spawnPlacementOverrideId = {});
	void Notify_PartyTransferFailure(
		SESSION_ID sessionId,
		uint32_t requestSequence,
		LostArk::Shared::WORLD_ID targetWorldId,
		LostArk::Shared::PARTY_TRANSFER_RESULT result);

	// 콜로세움 매치 수명
	bool Configure_ColosseumMatch(uint64_t matchId, const vector<SESSION_ID>& sessions);
	void Remove_ColosseumExpectedSession(SESSION_ID sessionId);
	bool Transfer_ColosseumMatchTo(
		CGameRoom& target, const vector<SESSION_ID>& orderedSeats, uint64_t matchId, string& status);
	void Notify_ColosseumTransferResult(bool committed);
	bool Try_SealColosseumForRetirement();

	// 게임플레이 데이터 세대와 수치 교체
	// 전역 정의 교체 준비가 live pin 구성·미사용 세대 회수 뒤 후보를 예약한다.
	// 예약 실패여도 앞서 회수한 미사용 세대 소유권까지 복구하지는 않는다.
	bool Stage_GameplayGeneration(
		uint32_t transactionSequence,
		const LostArk::Shared::GameplayDataRevision& baseRevision,
		const shared_ptr<const CGameplayCatalog>& candidateGeneration,
		string& status);
	// ServerApp이 전 방 준비와 참여자 승인을 확인한 fixed-step 경계에서 확정한다.
	// 성공 시 비보스 identity는 즉시 갱신하고 보스는 다음 brain 평가가 갱신한다. 진행 occurrence pin은 유지한다.
	bool Commit_GameplayGeneration(uint32_t transactionSequence) noexcept;
	// ServerApp의 준비/승인 실패가 일반 예약만 해제한다. sequence 0은 무조건 취소이며 active는 보존한다.
	void Abort_GameplayGeneration(uint32_t transactionSequence) noexcept;

	// ServerApp의 입장·전환 세대 일치 검사와 계약 검증이 active 공유 소유권을 받는다. 최초 초기화 전에는 비어 있을 수 있다.
	// 호출 · CRoom_Manager::Bind_AndEnqueueEntry(Room_Manager.cpp), CRoom_Manager::Transfer_SessionWorld(Room_Manager_Transfers.cpp)
	shared_ptr<const CGameplayCatalog> Get_ActiveGameplayGeneration() const noexcept
	{
		return m_GameplayCatalog.Get_ActiveGeneration();
	}

	// 현재 호출자는 세대 보존/회수 계약 검증이다. 반환 포인터는 차용이며 회수/수치 교체 뒤에는 다시 조회한다.
	// 검사 호출 · CServerGameplayContractRunner::Run_PlayerActions(ServerGameplayContractTests_PlayerActions.cpp), CServerGameplayContractRunner::Run_RevisionProtocol(ServerGameplayContractTests_RevisionProtocol.cpp)
	const CGameplayCatalog* Resolve_GameplayGeneration(
		const LostArk::Shared::GameplayDataRevision& revision) const noexcept
	{
		return m_GameplayCatalog.Resolve(revision);
	}

	// ServerApp은 룸 worker에서 전 방 수치 후보를 준비하고 디스크 저장 성공 뒤 확정한다.
	// 종료 중에는 worker 합류 뒤 같은 제어를 수행한다. Stage는 snapshot·별도 catalog 수치 복사본을
	// 지역 값에서 완성하며 명시적 false는 이전 룸 예약 배열을 유지한다. 할당 예외는 여기서 잡지 않는다.
	bool Stage_NumericBalance(
		uint32_t transactionSequence, const shared_ptr<const CGameplayCatalog>& candidate, string& status);
	// 같은 sequence의 세대를 교체한 뒤 player·투사체·boss의 실제 수치와 비율을 조정한다.
	// 포인터 교체만 하는 함수가 아니며 noexcept이 이후 변경의 rollback을 보장하지는 않는다.
	bool Commit_NumericBalance(uint32_t transactionSequence) noexcept;
	// catalog는 다른 비영 sequence를 무시하지만 이 wrapper의 예약 entry/remap 배열은 항상 비운다.
	void Abort_NumericBalance(uint32_t transactionSequence) noexcept;

	// 발탄 패턴 선택 기록
	// ServerApp 제어 이벤트가 룸 worker에서 발탄 brain의 최신 선택 기록을 wire 값으로 복사한다.
	// 잘못된 world·보스 부재·새 기록 없음도 typed 응답을 만든 true다. false는 내부 기록 계약 오류이며 이전 응답은 보존한다.
	// 송신은 호출자 책임이다. 관측한 revision 값 자체가 세대 수명을 붙잡는 live pin은 아니다.
	bool Build_ValtanDecisionTraceResponse(
		const LostArk::Shared::C2S_VALTAN_DECISION_TRACE_QUERY& request,
		LostArk::Shared::S2C_VALTAN_DECISION_TRACE_RESPONSE& outResponse,
		string& status) const;

private:
	// 각 구현 파일의 두 동작만 룸에 전달한다. 트리거와 스폰 스케줄러에는 룸의 내부 저장소를 공개하지 않는다.
	friend struct TRIGGER_ROOM_ACTIONS;
	friend struct SPAWN_GROUP_ROOM_ACTIONS;
	friend struct ROOM_PACKET_ROUTE;
	friend class CServerGameplayContractRunner;
	friend int Run_ServerKoukuSupportSurfaceContractTests();
	friend int Run_ServerBingoContractTests();
	friend int Run_ServerCardMazeContractTests();
	friend int Run_ServerKoukuObjectOverlapContractTests();
	friend int Run_ServerVehicleRidingContractTests();

	// 큰 준비 단계 사이에서 취소를 확인한다. 생성자에 전달된 플래그는 호출 중에만 차용한다.
	bool Check_PreparationCancelled(const atomic_bool* pPreparationCancelled);

	// 한 번의 Tick이 소유하는 임시 값이다. 명령의 shared_ptr는 후속 송신·성능 기록까지 살아 있고 다음 틱과 공유하지 않는다.
	// 주요 사용처 · CGameRoom::Commit_AndReplicateTick(GameRoom.cpp), CGameRoom::Drain_TickCommands(GameRoom.cpp)
	struct TICK_WORK
	{
		// 틱 시작에 잠금 안에서 정리 큐 전체를 넘겨받아 일반 명령보다 먼저 처리한다. 퇴장 지연은 일반 입력의 처리 한도와 별도로 이 큐 길이를 본다.
		deque<ROOM_COMMAND> CleanupCommands;
		// 입력 순서대로 이번 틱의 처리 한도까지만 앞에서 꺼내 소유한다. 남은 입력은 다음 틱용 m_InboundCommands에 그대로 있다.
		deque<ROOM_COMMAND> Commands;
		// 트리거가 찾은 이동 후보를 발생 순서로 모은다. 실제 대기열에 넣을 때에는 세션이 아직 이 방에 있고 같은 세션의 이동이 대기 중인지 다시 확인한다.
		vector<SERVER_WORLD_TRANSFER_REQUEST> Transfers;
		// 트리거 평가 중 발생한 표시 변경을 모은 뒤 같은 틱에서 각각 Send_InteractPrompt로 보낸다. 요청이 빠졌다면 평가 결과와 송신 시점의 목록을 대조한다.
		vector<SERVER_INTERACT_PROMPT_EDGE> PromptEdges;
		// 스냅샷 처리 후에도 진행 중인 동작이 읽는 세대를 모아 회수 함수에 넘긴다. 세대가 남는 이유는 이 틱의 revision 목록으로 추적한다.
		vector<LostArk::Shared::GameplayDataRevision> LiveGenerationPins;
	};

	// 수신 스레드와 공유하는 큐에서 한 틱 몫만 가져온다. 명령 처리는 잠금을 풀고 방에서 진행한다.
	void Take_PendingCommands(TICK_WORK& work);
	void Drain_TickCommands(TICK_WORK& work);
	uint32_t Begin_SimulationTick();
	bool Simulate_FixedTick(float fixedDeltaSeconds, uint32_t updateTick, TICK_WORK& work);
	bool Commit_AndReplicateTick(uint32_t updateTick, TICK_WORK& work);
	// 같은 fixed tick의 처리 순서다. 발판 실패는 뒤 단계와 snapshot을 중단한다.
	bool Update_SupportBeforePlayers(uint32_t updateTick);
	void Update_PlayersAndCombatObjects(float fixedDeltaSeconds, uint32_t updateTick);
	void Update_TriggersAndTransfers(uint32_t updateTick, TICK_WORK& work);
	void Update_SpawnGroupsAndEsther(float fixedDeltaSeconds);
	bool Update_BossesAndSupport(float fixedDeltaSeconds, uint32_t updateTick);
	void Update_GrabbedPlayers(uint32_t updateTick);
	void Record_TickDuration(
		chrono::steady_clock::time_point tickStart, const SERVER_ROOM_SCHEDULER_METRICS& schedulerMetrics);
	void Report_TickPerformance();

	// Tick 등 룸 실패 경로가 ready를 내리고 최초 tick·출처·현재 진단만 기록한다. 기존 변경 rollback이나 큐 비우기는 하지 않는다.
	void Mark_RuntimeFailure(string_view source);

	// 레이드 인원·빈 방 정리·Esther 갱신이 m_Players의 인간 제어 항목만 센다. HP가 0인 인간도 포함하고 AI는 제외한다.
	size_t Count_HumanPlayers() const;

	// 생성자가 필수 룸 준비 뒤 안내 catalog와 설치된 차원술사 skill binding을 확인한다.
	// 지원 world에서 읽되 actor는 Bern에만 만든다. 안내 실패는 로그로 남기며 이미 설정한 룸 ready를 내리지 않는다.
	void Initialize_Guide();

	// 초기 생성/부활이 지정한 player/entity ID와 world XYZ(m)로 지역 GUIDE_AI 값을 준비한다.
	// 정의·ID·snapshot 수용량·착지 검사 실패는 outPlayer를 보존한다. 성공도 여기서 룸 삽입이나 session 생성까지 하지 않는다.
	bool Build_GuidePlayer(
		LostArk::Shared::PLAYER_ID playerId,
		LostArk::Shared::NET_ENTITY_ID entityId,
		float x,
		float y,
		float z,
		SERVER_PLAYER& outPlayer) const;

	// 생성·부활·회피·도착 경로가 중심과 3m 이내 고정 후보 중 첫 허용 위치를 찾는다. 성공할 때만 point를 바꾼다.
	// 입력 참조는 호출 중 차용한다. anchor가 있으면 navigation 연결이 필수이며 충돌·다른 살아 있는 player 겹침도 검사한다.
	bool Find_GuideLanding(
		const SERVER_PLAYER& guide,
		float x,
		float y,
		float z,
		SERVER_NAV_POINT& point,
		const SERVER_PLAYER* anchor = nullptr) const;

	// GUIDE_CONTROL START가 기존 Bern 안내 actor에 최대 한 owner를 연결한다. 실제 session은 weak_ptr로 저장한다.
	// false는 target이 guide가 아님을 뜻한다. true에는 거리/상태 거절과 기존 owner 유지도 포함하므로 새 시작 성공값이 아니다.
	bool Start_Guide(const SERVER_PLAYER& inviter, LostArk::Shared::NET_ENTITY_ID target);

	// Tick의 명령 drain이 Bern START/STOP을 처리한다. 새 요청 sequence는 actor/binding 확인보다 먼저 기록한다.
	// STOP은 이 session의 안내 예약만 해제한다. 거절 요청에 별도 결과 packet을 보내는 함수는 아니다.
	void Handle_GuideControl(SESSION_ID sessionId, const LostArk::Shared::C2S_GUIDE_CONTROL& request);

	// 시작/해제와 owner 부재 대기 갱신이 단일 안내 actor의 소유 표시를 만든다. actor가 없으면 송신하지 않는다.
	void Broadcast_GuideOwnership();

	// 소유 표시/판단 trace를 방 안의 인간 session들에게 보낸다. 직렬화 실패는 송신 없이 끝낸다.
	// 개별 enqueue 실패는 해당 연결 종료를 요청하며, 이미 바뀐 안내 상태나 다른 수신자의 송신을 되돌리지 않는다.
	void Broadcast_GuideState(const LostArk::Shared::S2C_GUIDE_STATE& message);

	// Tick이 player 이동 갱신 전에 초 단위 고정 dt로 호출한다. 현재 실행 입구는 catalog가 Loaded인 Bern뿐이다.
	// 대사 처리와 판단 주기를 나누고 이동·skill은 공통 player executor에 제출한다. 실패 시 전체 상태 rollback은 없다.
	void Update_Guides(float seconds);
	bool Is_ColosseumCommandAllowed(ROOM_COMMAND_TYPE type) const;
	void Update_Colosseum(float seconds);
	void Handle_ColosseumRecruit(SESSION_ID sessionId, const LostArk::Shared::C2S_COLOSSEUM_RECRUIT& request);
	LostArk::Shared::S2C_COLOSSEUM_MATCH_STATE Build_ColosseumState() const;
	void Broadcast_ColosseumState();

	// Update_Guides가 후보 world XZ(m)의 게시 패턴·Kouku ledger·빙고 망치 접촉 위험을 읽는다.
	// guide 높이/identity를 지역 probe에 복사하며 실제 player는 바꾸지 않는다. 반환은 피해량/확률이 아닌 근사 점수다.
	float Predict_GuideContactRisk(const SERVER_PLAYER& guide, float x, float z);

	// 확정된 owner 이동과 먼 거리 복구가 안내 접근 상태를 다시 준비한다. 인간 전용 기믹/월드 대기 owner는 건너뛴다.
	// Bern localMapTravel은 선박에 타지 않았을 때 연결된 착지를 먼저 검사한다. 실패는 Reason만 바꾸고 actor/실행 상태를 유지한다.
	// 그 밖에는 현재 위치에서 도보 접근하도록 reset한다. 실제 공간 진입 edge를 남기려고 InsideBoxes는 비우지 않는다.
	void Guide_AnchorArrived(const SERVER_PLAYER& anchor, bool localMapTravel = false);

	// Handle_Chat이 인간 owner의 문자열을 전달한다. 앞뒤 ASCII 공백 제거 후 정확한 별칭만 찾으며 일반 채팅 송신은 호출자가 계속한다.
	// 월드/선박 대기 중에는 무시한다. Stop은 명령 cooldown을 우회해 combo 예약을 비우지만 진행 중 skill을 강제로 끝내지는 않는다.
	void Guide_ChatCommand(const SERVER_PLAYER& sender, const string& text);

	// STOP·일반 Leave·owner/actor 소실이 안내 제어와 대사 예약을 해제한다. 배치 actor는 남기고 이동/skill과 비행 입력을 정리한다.
	// publish=false는 다른 outbound transaction 안에서 즉시 안내 송신을 피한다. owner runtime이 없으면 변경하지 않는다.
	void Remove_Guide(SESSION_ID ownerSessionId, bool publish = true);

	// Leave의 LEVEL_CHANGED가 Bern 안내를 현 위치에 대기시킨다. weak owner/actor identity는 보존하고 combo·대사·공간 접촉을 비운다.
	// 입장 transaction 중에도 호출하므로 여기서는 packet을 직접 보내지 않는다.
	void Suspend_PersonalGuide(SESSION_ID ownerSessionId);

	// 단독/파티 입장 commit 뒤 Bern 복귀를 알린다. 같은 실제 owner session과 새 player binding을 확인한 경우만 추적을 재개한다.
	// sourceWorld에 맞는 복귀 대사는 예약만 하고 다음 Update_Guides가 송신한다. 이 함수가 actor를 순간이동시키지는 않는다.
	void Resume_PersonalGuide(SESSION_ID ownerSessionId, LostArk::Shared::WORLD_ID sourceWorld);

	// 시작/복귀 시 owner가 이미 닿은 SPACE_ENTER trigger ID를 현재 접촉 기준으로 기록한다. 대사 예약이나 cooldown 소비는 하지 않는다.
	void Seed_GuideSpaceEntries(SESSION_ID ownerSessionId, const SERVER_PLAYER& anchor);

	// 예약/갱신이 미시작 공간 대사에서 더 이상 접촉하지 않는 source를 지운다. 남은 source의 최고 priority로 다시 정렬한다.
	// 첫 segment가 이미 송신된 대사는 접촉 이탈로 취소하지 않고 앞에 유지한다.
	void Prune_GuideSpacePrompts(SESSION_ID ownerSessionId);

	// 시작·복귀·도움·공간/보스 사건을 owner별 대사 큐에 예약한다. 같은 prompt는 진행 상태·source·priority에 따라 합치거나 유지/교체한다.
	// 최대 16개이며 가득 차면 새 예약을 버린다. 여기서는 송신하거나 trigger cooldown을 소비하지 않는다.
	void Queue_GuidePrompt(SESSION_ID ownerSessionId, const GUIDE_TRIGGER& trigger);
	void Execute_PlayerMove(SERVER_PLAYER& player, const LostArk::Shared::C2S_MOVE& move);
	bool Execute_PlayerSkill(SERVER_PLAYER& player, const LostArk::Shared::C2S_USE_SKILL& skill);

	// 입장 준비가 소유하는 임시 값이다. 룸 membership과 실제 reliable FIFO는 호출자가 별도로 commit한다.
	// 주요 사용처 · CGameRoom::Stage_PlayerEntry, CGameRoom::Build_PlayerEntryFrames(GameRoom_Admission.cpp)
	struct STAGED_PLAYER_ENTRY final
	{
		// Stage부터 packet/FIFO 준비까지 실제 연결 수명을 공유 소유한다. 룸의 m_Sessions 등록은 weak_ptr다.
		shared_ptr<CClientSession> pSession;

		// 목적 룸 profile·착지·이월 inventory로 만든 값이며 Stage만으로 m_Players에 들어가지는 않는다.
		SERVER_PLAYER Player;

		// 인코딩한 초기 메시지 payload를 소유한다. Build_PlayerEntryFrames가 완성한 목록만 교체한다.
		vector<LostArk::Shared::PACKET_FRAME> Frames;
	};

	// 단독 Join과 파티/콜로세움 전환이 목적 룸의 후보를 준비한다. precedingEntries는 같은 배치의 ID offset과 spawn 예약이다.
	// 실패는 출력 후보/룸 membership을 보존하고 outReason/status를 바꾼다. 성공도 송신·ID 증가·player binding까지 하지 않는다.
	// 주요 호출 · CGameRoom::Join(GameRoom_Admission.cpp), CGameRoom::Transfer_ColosseumMatchTo(GameRoom_Colosseum.cpp)
	bool Stage_PlayerEntry(
		const shared_ptr<CClientSession>& session,
		const LostArk::Shared::C2S_ENTER_WORLD& enterWorld,
		span<const STAGED_PLAYER_ENTRY> precedingEntries,
		STAGED_PLAYER_ENTRY& staged,
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON& outReason,
		string& status,
		const string& spawnPlacementOverrideId = {},
		const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& carriedInventory = {},
		LostArk::Shared::HONOR_TITLE_ID carriedHonorTitleId = LostArk::Shared::INVALID_HONOR_TITLE_ID,
		const string& raidReturnNpcPlacementId = {},
		const SERVER_PURSE& carriedPurse = {},
		bool hasCarriedCharacterState = false);

	// 위 입장 경로가 승인/revision부터 월드 상태·기존/신규 player까지 FIFO 순서로 준비한다.
	// false는 entry.Frames를 보존한다. 성공한 payload를 실제 session 큐에 예약하는 책임은 호출자에게 있다.
	bool Build_PlayerEntryFrames(STAGED_PLAYER_ENTRY& entry, span<const STAGED_PLAYER_ENTRY> batch, string& status);

	// 단독 Join이 FIFO 예약 성공 뒤 membership/lookup/ID와 연결 binding을 확정한다.
	// 할당 예외의 중간 삽입 rollback은 보장하지 않는다. 일괄 전환은 이 함수 대신 준비한 map들을 swap한다.
	void Commit_PlayerEntry(const STAGED_PLAYER_ENTRY& entry);
	void Flush_PartyTransferResults();

	// Tick REGISTER_SESSION이 유효한 실제 연결을 약하게 등록한다. player 생성/binding은 뒤의 Join 단계다.
	void Handle_Register(const shared_ptr<CClientSession>& session);

	// Tick ENTER_WORLD가 지역 player·초기 packet·reliable FIFO를 준비한 뒤 입장을 확정한다.
	// 명시적 준비 실패는 membership을 만들지 않고 연결 종료를 요청한다. true는 로컬 commit이며 Client 수신 완료는 아니다.
	// 호출 · CGameRoom::Drain_TickCommands(GameRoom.cpp)
	bool Join(
		SESSION_ID sessionId,
		const LostArk::Shared::C2S_ENTER_WORLD& enterWorld,
		const string& spawnPlacementOverrideId = {},
		const vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& carriedInventory = {},
		LostArk::Shared::HONOR_TITLE_ID carriedHonorTitleId = LostArk::Shared::INVALID_HONOR_TITLE_ID,
		const string& raidReturnNpcPlacementId = {},
		const SERVER_PURSE& carriedPurse = {},
		LostArk::Shared::WORLD_ID sourceWorld = LostArk::Shared::WORLD_ID::BERN,
		bool hasCarriedCharacterState = false);

	// 정리 큐와 월드 전환이 session 예약부터 player/lookup·파티·빈 방 상태까지 순서대로 해제한다.
	// publishDeparture는 안내/대기열/명시적 despawn 통지 일부를 제어한다. 모든 하위 종료 함수의 송신을 막는 값은 아니다.
	// Leave는 초기화 실패를 로그로 남기며 이미 끝낸 퇴장을 되돌리지 않는다. 하위 초기화 실패는 룸을 실패 상태로 내릴 수 있다.
	// 이 함수 본문은 룸 mutex를 직접 잡지 않는다.
	void Leave(SESSION_ID sessionId, LostArk::Shared::PLAYER_DESPAWN_REASON reason, bool publishDeparture = true);

	// 명령 handler가 session/player lookup 불일치를 공통 진단으로 종료 요청한다.
	// 살아 있는 연결이 없으면 무시하며 실제 룸 상태 제거는 후속 Leave에 맡긴다.
	void Close_SessionForBindingFailure(SESSION_ID sessionId, string_view packetName, string_view validation);
	void Handle_Move(SESSION_ID sessionId, const LostArk::Shared::C2S_MOVE& move);
	bool Is_BufferableComboAction(const SERVER_PLAYER& player) const;
	// 현재 스킬의 이동 취소 구간인지 확인해, 허용된 이동 명령이 후딜레이를 끝낼 수 있게 한다.
	bool Is_MoveCancellableAction(const SERVER_PLAYER& player) const;
	bool Commit_MoveGoal(SERVER_PLAYER& player, float goalX, float goalZ);
	void Commit_PendingPlayerCommand(SERVER_PLAYER& player, uint32_t actionStartTick);
	void Handle_UseSkill(SESSION_ID sessionId, const LostArk::Shared::C2S_USE_SKILL& useSkill);
	void Handle_ReleaseSkill(SESSION_ID sessionId, const LostArk::Shared::C2S_RELEASE_SKILL& releaseSkill);
	void Handle_UpdateSkillAim(SESSION_ID sessionId, const LostArk::Shared::C2S_UPDATE_SKILL_AIM& updateSkillAim);
	void Handle_UseEstherSkill(SESSION_ID sessionId, const LostArk::Shared::C2S_USE_ESTHER_SKILL& useEstherSkill);
	// Debug F1은 게이지·슬롯 선택을 생략하고 같은 Esther 시전·소환 경로를 쓴다. Release는 무시한다.
	void Handle_DebugUseEsther(SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_USE_ESTHER& request);
	// session 소유 플레이어가 생존·대기·비탑승 등 시전 조건을 만족할 때만 포인터를 빌려준다.
	SERVER_PLAYER* Find_EstherCaster(SESSION_ID sessionId, const char* pCommandName);
	// 조준 방향의 소환을 예약하고 시전자를 ESTHER_CAST로 묶는다. 게이지 차감 여부는 호출자가 결정한다.
	void Begin_EstherCall(SERVER_PLAYER& caster, const ESTHER_ROSTER_ENTRY& rosterEntry, float aimX, float aimZ);
	void Handle_UseSquareHole(SESSION_ID sessionId, const LostArk::Shared::C2S_USE_SQUAREHOLE& useSquareHole);
	// 비활성 squarehole.<id> 배치에서 착지점을 찾고 지면·높이·충돌을 검증한다. 착지할 수 없으면 false다.
	bool Resolve_SquareHoleDestination(const SERVER_PLAYER& player, uint16_t squareHoleId, SERVER_NAV_POINT& ground);
	// 노래 종료 후 목적지로 이동하며, 착지 검증에 실패하면 현재 위치를 유지한다.
	void Finish_SquareHoleSong(SERVER_PLAYER& player);
	bool Spawn_EstherSummon(
		const ESTHER_ROSTER_ENTRY& rosterEntry,
		LostArk::Shared::PLAYER_ID casterPlayerId,
		float positionX,
		float positionY,
		float positionZ,
		float yawDegrees);
	void Update_PendingEstherSummons(float fixedDeltaSeconds);
	void Apply_EstherStrikeHits(SERVER_WORLD_ENTITY& summon, uint32_t serverTick);
	void Open_EstherZone(
		const LostArk::Shared::EstherStrike::ZONE& zone, float positionX, float positionZ, uint32_t serverTick);
	void Update_EstherZones(uint32_t serverTick);
	void Handle_RevivePlayer(SESSION_ID sessionId, const LostArk::Shared::C2S_REVIVE_PLAYER& revivePlayer);
	// Debug에서 자기 HP를 0, 행동을 DEAD로 만들어 사망 화면을 확인한다. Release는 무시한다.
	void Handle_DebugKillSelf(SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KILL_SELF& debugKillSelf);
	// Debug Character Select에서 기존 Server 월드 전환을 예약한다. Client Level 변경은 승인 흐름이 담당한다.
	void Handle_DebugEnterKoukuSaydonArena(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_ENTER_KOUKUSAYDON_ARENA& request);
	// Debug Kouku waypoint 이동은 playerSpawn·Server 지면·충돌을 검증한다. 시작점 ID는 별도 복귀 경로를 쓴다.
	void Handle_DebugTeleportToPlacement(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_TELEPORT_TO_PLACEMENT& request);
	void Handle_DebugTeleportToPosition(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_TELEPORT_TO_POSITION& request);
	LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT Apply_DebugTeleportToPosition(
		SERVER_PLAYER& player, const LostArk::Shared::C2S_DEBUG_TELEPORT_TO_POSITION& request);
	LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT Apply_DebugReturnToKoukuStart(
		SERVER_PLAYER& player, uint32_t requestSequence);
	void Reset_PlayerForDebugTeleport(SERVER_PLAYER& player);
	void Handle_DebugMarioJump(SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_MARIO_JUMP& request);
	LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT Apply_DebugMarioJump(
		SERVER_PLAYER& player, const LostArk::Shared::C2S_DEBUG_MARIO_JUMP& request);
	void Handle_MarioMove(SESSION_ID sessionId, const LostArk::Shared::C2S_MARIO_MOVE& request);
	void Handle_MarioReturn(SESSION_ID sessionId, const LostArk::Shared::C2S_MARIO_RETURN& request);
	LostArk::Shared::S2C_MARIO_RETURN_RESULT Apply_MarioReturn(
		SERVER_PLAYER& player, const LostArk::Shared::C2S_MARIO_RETURN& request);
	bool Resolve_MarioReturnDestination(const SERVER_PLAYER& player, SERVER_NAV_POINT& destination) const;
	static void Reset_MarioContactAction(SERVER_PLAYER& player);
	// Tick의 trigger callback이 Mario lane과 최종 출구를 검증한다. 기본 처리·내부 재시도·시작 완료를 enum으로 구분한다.
	// 이동은 player 복사본에서 성공한 뒤 반영하지만 진단/충돌 보조 상태까지 모두 되돌리는 함수는 아니다.
	SERVER_TRIGGER_MOVE_ENTRY_RESULT Begin_MarioTriggerMove(
		const WORLD_BOOTSTRAP_PLACEMENT& trigger, SERVER_PLAYER& player, uint32_t actionStartTick);
	void Update_MarioControlState(SERVER_PLAYER& player);
	uint8_t Begin_MarioStageObjects(uint8_t stage);
	void Begin_MarioBallChallenge(SERVER_PLAYER& player);
	uint8_t Mario_MarkerColor(LostArk::Shared::NET_ENTITY_ID targetId) const;
	void Reset_MarioStageObjects(uint8_t stage);
	void Cleanup_EmptyMarioStages();
	void Update_MarioMoveGoal(SERVER_PLAYER& player, uint32_t updateTick);
	bool Configure_MarioRail(SERVER_PLAYER& player, const string& arrivalPlacementId);
	// Debug 빙고 칸과 완성 줄을 갱신한다. 별도 응답 없이 월드 snapshot으로 전달한다.
	void Handle_DebugBingoFill(SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_BINGO_FILL& request);
	// Debug 빙고 폭탄 표식을 요청자에게 붙여 월드 snapshot으로 전달한다.
	void Handle_DebugBingoBomb(SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_BINGO_BOMB& request);
	// Debug 빙고 망치는 행·열의 20개 시작점 중 하나에서 움직이고 월드 snapshot에 반영된다.
	void Handle_DebugBingoHammer(SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_BINGO_HAMMER& request);
	// Debug 일반 몬스터 버튼은 대응 SpawnGroup의 생존 몬스터를 지우고 원래 배치에서 재시작한다.
	// Release는 무시하며 별도 응답 없이 월드 snapshot으로 전달한다.
	void Handle_DebugResummonWaveMonsters(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_RESUMMON_WAVE_MONSTERS& request);
	// Debug에서 요청자의 광대 변신과 관련 행동 상태를 정리해 반영한다. Release는 REJECTED_DISABLED로 응답한다.
	void Handle_DebugSetMadnessForm(SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_SET_MADNESS_FORM& request);
	LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT Apply_DebugMadnessForm(
		SERVER_PLAYER& player, const LostArk::Shared::C2S_DEBUG_SET_MADNESS_FORM& request);
	// 요청자 탑승 여부를 판정해 응답한다. 실제 탈것 상태는 월드 snapshot으로 전달한다.
	void Handle_SetVehicleRiding(SESSION_ID sessionId, const LostArk::Shared::C2S_SET_VEHICLE_RIDING& request);
	LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT Apply_SetVehicleRiding(
		SERVER_PLAYER& player, const LostArk::Shared::C2S_SET_VEHICLE_RIDING& request);
	// 플레이어의 생존·행동·구속 상태 등이 탑승을 허용하는지 검사한다.
	bool Can_RideVehicle(const SERVER_PLAYER& player) const;
	// 요청자의 칭호 변경을 판정해 응답한다. 장착된 칭호는 월드 snapshot으로 전달한다.
	void Handle_SetHonorTitle(SESSION_ID sessionId, const LostArk::Shared::C2S_SET_HONOR_TITLE& request);
	LostArk::Shared::S2C_SET_HONOR_TITLE_RESULT Apply_SetHonorTitle(
		SERVER_PLAYER& player, const LostArk::Shared::C2S_SET_HONOR_TITLE& request);
	// 이동과 snapshot이 함께 쓰는 속도(m/s)다. 탈것·선박 가속 또는 기본 속도·stance·워터팡 가속을 반영한다.
	float Resolve_PlayerMoveSpeed(const SERVER_PLAYER& player) const;
	// 매 tick의 snapshot 전에 월드·catalog·플레이어 상태상 탑승 불가인 플레이어를 하차시킨다.
	void Enforce_VehicleRidingState();
	// 승선은 BernSea의 가까운 탐색 반경에서 바다를 찾고 부두 위치를 보관한다. 찾지 못하면 상태를 유지하고 false다.
	// 하차·강제 하차는 저장한 부두 위치와 방향을 복원한다.
	bool Begin_ShipVoyage(SERVER_PLAYER& player, LostArk::Shared::VEHICLE_ID vehicleId);
	void End_ShipVoyage(SERVER_PLAYER& player, const char* reason);
	// 탑승한 탈것의 스킬·sequence·쿨타임·상태를 검사한다. 일반 시전 외에 비행 E 토글도 이 경로에서 처리한다.
	bool Try_StartVehicleSkill(SERVER_PLAYER& player, const LostArk::Shared::C2S_USE_SKILL& command);
	// 고정 tick마다 탈것 스킬을 진행한다. 비행은 이륙·이동·착륙 상태를, 지상 스킬은 지면·충돌을 반영한다.
	void Update_VehicleSkill(SERVER_PLAYER& player, float fixedDeltaSeconds);
	void End_VehicleSkill(SERVER_PLAYER& player);
	// 현재 HUD 슬롯의 스킬을 sequence·상태·쿨타임 검증 후 시작한다. DANCE 입력은 열린 pose 판정 창에도 기록한다.
	void Handle_InteractionSlot(SESSION_ID sessionId, const LostArk::Shared::C2S_INTERACTION_SLOT& request);
	// HUD 강제 모드를 판정해 요청자에게 응답한다. Release는 Kouku의 NONE/MARIO/MAZE만 허용한다.
	void Handle_DebugSetKoukuHudMode(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_SET_KOUKU_HUD_MODE& request);
	LostArk::Shared::S2C_DEBUG_SET_KOUKU_HUD_MODE_RESULT Apply_DebugKoukuHudMode(
		SERVER_PLAYER& player, const LostArk::Shared::C2S_DEBUG_SET_KOUKU_HUD_MODE& request);
	// 매 tick encounter의 광기 상한, 광대 유지 시간, 플레이어별 HUD 모드와 슬롯을 갱신한다.
	void Update_KoukuPlayerModes(uint32_t serverTick);
	void Apply_KoukuGateEntryCard(SERVER_PLAYER& player, const SERVER_WORLD_ENTITY& boss);
	void Handle_ChangeCharacterClass(SESSION_ID sessionId, const LostArk::Shared::C2S_CHANGE_CHARACTER_CLASS& request);
	LostArk::Shared::CHARACTER_CLASS_CHANGE_RESULT Apply_CharacterClassChange(
		SERVER_PLAYER& player, const LostArk::Shared::C2S_CHANGE_CHARACTER_CLASS& request);
	void Handle_SpawnWorldEntity(SESSION_ID sessionId, const LostArk::Shared::C2S_SPAWN_WORLD_ENTITY& request);
	// stable ID·revision 기반 Play/Restart/Next와 아레나 preset 요청을 판정한다. 구 HP·timeline 명령은 거절한다.
	// Evaluate가 상태와 재시도 receipt를 처리하고 Handle은 session을 찾아 응답한다.
	LostArk::Shared::VALTAN_TEST_RESULT Evaluate_ValtanTest(
		SESSION_ID sessionId, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request, uint32_t& outCurrentHealthBar);
	void Handle_ValtanTest(SESSION_ID sessionId, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request);
	LostArk::Shared::VALTAN_PATTERN_FLOW_RESULT Evaluate_ValtanPatternFlowStart(
		SESSION_ID sessionId,
		const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START& request,
		uint32_t& outRoomFlowEpoch,
		LostArk::Shared::GameplayDataRevision& outPinnedRevision,
		string& outReason);
	LostArk::Shared::VALTAN_PATTERN_FLOW_RESULT Evaluate_ValtanPatternFlowStopAfterCurrent(
		SESSION_ID sessionId,
		const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& request,
		uint32_t& outRoomFlowEpoch,
		LostArk::Shared::GameplayDataRevision& outPinnedRevision,
		string& outReason);
	void Handle_ValtanPatternFlowStart(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START& request);
	void Handle_ValtanPatternFlowStopAfterCurrent(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& request);
	void Handle_KoukuRaidRequest(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request);
	bool Start_KoukuBingoSpecialPattern(uint32_t tick);
	void Broadcast_KoukuRaidState();
	void Update_KoukuRaid(uint32_t tick);
	void Update_KoukuRaidPreparation(KOUKU_RAID_RUN& run, uint32_t tick);
	void Update_KoukuRaidCinematic(KOUKU_RAID_RUN& run, const KOUKU_RAID_GATE_DEFINITION& gate, uint32_t tick);
	void Update_KoukuRaidGateWait(KOUKU_RAID_RUN& run, const KOUKU_RAID_GATE_DEFINITION& gate, uint32_t tick);
	void Update_KoukuRaidCombat(KOUKU_RAID_RUN& run, const KOUKU_RAID_GATE_DEFINITION& gate, uint32_t tick);
	void Reset_KoukuGateParticipants(const KOUKU_RAID_RUN& run);
	void Broadcast_KoukuRaidStateIfDue(uint32_t tick);
	void Notify_KoukuRaidBossDeath(const SERVER_WORLD_ENTITY& boss, uint32_t tick);
	void Stop_KoukuRaid(string reason, bool completed = false);
	bool Begin_KoukuRaidPreparation(
		SESSION_ID sessionId,
		const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request,
		string& reason,
		bool clearedGateBoss = false,
		bool gateVoteEntry = false);
	bool Apply_KoukuRaidReadiness(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request, string& reason);
	bool Begin_KoukuRaidCinematic(const string& gateId, bool clear, uint32_t tick);
	bool Advance_KoukuRaidGate(uint8_t nextGate, bool restart);
	CKoukuRaidRuntime m_KoukuRaid;
	static constexpr uint32_t KOUKU_GATE3_CLEAR_HOLD_MS = 5000u;
	static constexpr uint32_t KOUKU_GATE_ENTRY_IDLE_MS = 3000u;
	// 호출 · CGameRoom::Enter_KoukuRaidCombat(GameRoom_GateProgress.cpp), CGameRoom::Update_KoukuRaidCinematic(GameRoom_KoukuRaidFlow.cpp)
	bool Start_KoukuRaidCombat(uint32_t tick, const string& preflightGateId = {});
	bool Build_KoukuRaidEntryRequest(
		const KOUKU_RAID_GATE_DEFINITION& gate,
		uint32_t entryIndex,
		LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& request);
	bool Enter_KoukuRaidCombat(uint8_t gate, uint32_t tick);
	bool Start_KoukuRaidEntry(uint32_t tick);
	void Handle_KoukuSaydonDraftChunk(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_DRAFT_CHUNK& chunk);
	void Handle_KoukuSaydonPatternTest(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& request);
	LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_RESULT Evaluate_KoukuSaydonPatternTest(
		SESSION_ID sessionId,
		const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& request,
		LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& outResult,
		bool continueRaid = false,
		const vector<SERVER_WORLD_ENTITY>* stagedBosses = nullptr);
	SERVER_WORLD_ENTITY* Find_KoukuSaydonTestBoss();
	// 배치 ID·archetype이 일치하는 Kouku 보스 포인터를 빌려준다. 목록에 없으면 nullptr이며 생존 여부는 호출자가 검사한다.
	SERVER_WORLD_ENTITY* Find_KoukuSaydonArenaBoss(const string& placementId, const string& archetypeId);
	bool Update_KoukuSaydonBoss(SERVER_WORLD_ENTITY& boss, uint32_t serverTick);

	// Logic 출력의 기믹을 보스 ID·패턴 sequence와 함께 보관해, 해당 실행에 속한 요청만 후속 처리한다.
	// 대기 중인 기믹 정의와 이를 만든 보스 엔티티 ID·패턴 순번을 묶는다. 실행 단계에서 기믹의 소유 패턴을 확인한다.
	struct KOUKU_PENDING_MECHANIC_TRIGGER final
	{
		LostArk::Shared::NET_ENTITY_ID iBossEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		uint32_t iPatternSequence = 0u;
		BOSS_PATTERN_MECHANIC_TRIGGER Trigger;
	};
	bool Commit_KoukuAlbionAirborne(
		SERVER_WORLD_ENTITY& boss,
		const BOSS_PATTERN_DEFINITION& pattern,
		const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
		uint32_t serverTick);
	void Commit_KoukuMechanicTriggers(uint32_t serverTick);
	void Update_KoukuActorContacts(
		SERVER_WORLD_ENTITY& actor,
		const BOSS_PATTERN_DEFINITION& pattern,
		const CGameplayCatalog& product,
		uint32_t serverTick);
	void Update_KoukuPursuitProjectiles(
		SERVER_WORLD_ENTITY& boss,
		const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
		KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window,
		const CGameplayCatalog& catalog,
		uint32_t serverTick);
	// 추적 창의 잔여 틱과 이동 속도로 이번 갱신에서 허용할 월드 yaw(degree)를 구한다.
	static float Compute_KoukuTrackingYaw(
		float currentYaw, float targetYaw, uint64_t elapsedTicks, uint64_t remainingTicks, float followSpeedScale);
	static bool Resolve_ValtanGrabSlamGround(
		const SERVER_PLAYER& player,
		const SERVER_WORLD_ENTITY& boss,
		const CServerNavigation& navigation,
		const CServerCollisionSystem& collision,
		SERVER_NAV_POINT& landing,
		string& status);
	static bool Resolve_BossPlayerBindGround(
		const SERVER_PLAYER& player, const CServerNavigation& navigation, SERVER_NAV_POINT& ground, string& status);

	void Update_KoukuPlayerTargets(
		SERVER_WORLD_ENTITY& boss,
		const BOSS_PATTERN_DEFINITION& pattern,
		KOUKUSAYDON_LOGIC_LEDGER& ledger,
		const CGameplayCatalog& catalog,
		uint32_t serverTick);
	void Clear_KoukuPlayerTargets(SERVER_WORLD_ENTITY& boss, KOUKUSAYDON_LOGIC_LEDGER& ledger);
	void Update_KoukuRandomVolley(
		SERVER_WORLD_ENTITY& boss,
		const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
		KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window,
		const CGameplayCatalog& catalog,
		uint32_t serverTick,
		bool hasAlivePlayers);
	void Update_KoukuGazeClones(uint32_t serverTick);
	bool Update_KoukuSummonTriggers(
		SERVER_WORLD_ENTITY& clone, const BOSS_PATTERN_DEFINITION& pattern, uint32_t serverTick);
	// Logic의 포획·기믹·연출·후속 패턴 요청을 방 상태에 반영한다. true면 Brain의 패턴 완료까지 반영한 것이다.
	bool Apply_KoukuLogicOutput(const KOUKUSAYDON_LOGIC_OUTPUT& output, SERVER_WORLD_ENTITY& boss, uint32_t serverTick);

	vector<KOUKU_PENDING_MECHANIC_TRIGGER> m_PendingKoukuMechanicTriggers;
	enum class KOUKUSAYDON_PATTERN_TEST_PHASE : uint8_t
	{
		INACTIVE,
		PENDING,
		ACTIVE
	};

	// 주요 사용처 · CGameRoom::Evaluate_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp), CGameRoom::Prepare_KoukuTestTick(GameRoom_KoukuTest.cpp)
	struct KOUKUSAYDON_PATTERN_TEST_MEMBER final
	{
		string strMemberId;
		LostArk::Shared::NET_ENTITY_ID iBossEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		KOUKUSAYDON_PATTERN_TEST_PHASE ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::PENDING;
		vector<string> PatternIds;
		vector<uint32_t> TransitionTicks;
		size_t iPatternIndex = 0u;
		uint32_t iNextStartTick = 0u;
		uint32_t iScheduledStartTick = 0u;
		uint32_t iPatternSequence = 0u;
		bool bCompleted = false;
		bool bOwnsPlayerMode = false;
		KOUKUSAYDON_LOGIC_LEDGER LogicLedger;
		// 진입 root가 후속 패턴들이 끝날 때까지 포털 기준 객체를 보관한다.
		optional<SERVER_WORLD_ENTITY> MarioEntryAnchor;
		string strMarioEntryPatternId;
		uint32_t iMarioEntryStartTick = 0u;
		uint8_t iMarioEntryStage = 0u;
		bool bMarioEntryConsumed = false;
		// 나중에 방에 남은 사람이 아니라 실제 입장에 성공한 플레이어·session·entity를 고정한다.
		bool bMarioSoloReturnRequired = false;
		LostArk::Shared::PLAYER_ID iMarioEntrantPlayerId = 0u;
		SESSION_ID iMarioEntrantSessionId = INVALID_SESSION_ID;
		LostArk::Shared::NET_ENTITY_ID iMarioEntrantNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		bool bMarioReturnCompleted = false;
		size_t iCompletionChainFirstIndex = 0u;
		uint32_t iCompletionChainCount = 0u;
		uint32_t iCompletionChainCompleted = 0u;
		string strCompletionChainSuccessPatternId;
		bool bCompletionChainStarted = false;
		bool bParentSequenceStarted = false;
		bool bParentSequenceLoops = false;
		size_t iParentLoopIndex = 0u;
		size_t iParentLastIndex = 0u;
		bool bCompletionChainAwaitingReturn = false;
		bool bCompletionChainSuccessQueued = false;
		uint32_t iNextWorldCue = 1u;
		unordered_map<string, string> WorldCueByInstance;
		unordered_map<string, string> WorldCueByOccurrence;
	};

	// 본 패턴의 actor 진행이 끝나도 남은 occurrence의 시간과 소유 객체를 유지한다.
	// 사용처 · CGameRoom::Retain_KoukuPatternTail(GameRoom_KoukuTest.cpp)
	struct KOUKU_PATTERN_TAIL final
	{
		shared_ptr<SERVER_WORLD_ENTITY> pOwner;
		KOUKUSAYDON_PATTERN_TEST_MEMBER Member;
		uint32_t iEndTick = 0u;
		uint32_t iLastUpdateTick = 0u;
	};

	// 사용처 · CGameRoom::Prepare_KoukuTestTick(GameRoom_KoukuTest.cpp)
	struct KOUKU_SCHEDULED_SUPPORT_SURFACE final
	{
		string strMemberId;
		uint32_t iStartTick = 0u;
		uint32_t iEndTick = 0u;
		SERVER_NAVIGATION_SUPPORT_SURFACE Surface;
	};

	// 사용처 · CGameRoom::Evaluate_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp)
	struct KOUKUSAYDON_PATTERN_TEST_STATE final
	{
		KOUKUSAYDON_PATTERN_TEST_PHASE ePhase = KOUKUSAYDON_PATTERN_TEST_PHASE::INACTIVE;
		SESSION_ID iOwnerSessionId = INVALID_SESSION_ID;
		LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST Request;
		uint32_t iRoomTestEpoch = 0u;
		uint32_t iCommonStartTick = 0u;
		LostArk::Shared::GameplayDataRevision PinnedGameplayRevision{};
		uint32_t iPinnedSourceRevision = 0u;
		// 전체 gameplay는 PinnedGameplayRevision을 따른다. 이 shared_ptr는 이번 실행의 Kouku 패턴·Logic 정의를 유지한다.
		shared_ptr<const CGameplayCatalog> pProductGeneration;
		vector<KOUKUSAYDON_PATTERN_TEST_MEMBER> Members;
		vector<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY> WorldPlays;
		vector<KOUKU_SCHEDULED_SUPPORT_SURFACE> SupportSchedule;
		vector<KOUKU_PATTERN_TAIL> Tails;
	};

	// 루트 이동과 방향 자식의 월드 자세를 확정한 뒤 판정이 같은 틱의 자세를 사용한다.
	bool Update_KoukuPatternPose(
		SERVER_WORLD_ENTITY& boss,
		const BOSS_PATTERN_DEFINITION& pattern,
		const CGameplayCatalog& catalog,
		uint32_t serverTick,
		string& status);
	void Schedule_KoukuMemberAfterCompletion(
		KOUKUSAYDON_PATTERN_TEST_MEMBER& member,
		SERVER_WORLD_ENTITY& boss,
		const string& completedPatternId,
		uint32_t sequence,
		uint32_t serverTick);
	KOUKUSAYDON_PATTERN_TEST_MEMBER* Find_KoukuTestMember(
		LostArk::Shared::NET_ENTITY_ID bossId, uint32_t patternSequence = 0u);
	KOUKUSAYDON_LOGIC_LEDGER* Active_KoukuPlayerLedger();
	const CGameplayCatalog* Resolve_KoukuProductCatalog() const noexcept;
	void Prepare_KoukuTestTick(uint32_t serverTick);
	void Update_KoukuPatternTails(uint32_t serverTick);
	SERVER_WORLD_ENTITY* Find_KoukuOccurrenceOwner(LostArk::Shared::NET_ENTITY_ID bossId, uint32_t patternSequence);
	bool Retain_KoukuPatternTail(
		KOUKUSAYDON_PATTERN_TEST_MEMBER& member,
		const SERVER_WORLD_ENTITY& sourceOwner,
		const BOSS_PATTERN_DEFINITION& pattern,
		uint32_t serverTick);
	bool Start_KoukuParentSequence(
		KOUKUSAYDON_PATTERN_TEST_MEMBER& member,
		SERVER_WORLD_ENTITY& boss,
		const BOSS_PATTERN_DEFINITION& pattern,
		uint32_t serverTick);
	bool Start_KoukuCompletionChain(
		KOUKUSAYDON_PATTERN_TEST_MEMBER& member,
		SERVER_WORLD_ENTITY& boss,
		const BOSS_PATTERN_DEFINITION& pattern,
		uint32_t serverTick);
	void Update_KoukuMarioEntry(KOUKUSAYDON_PATTERN_TEST_MEMBER& member, uint32_t serverTick);
	void Commit_KoukuMarioEntries();
	bool Commit_KoukuMarioPhasePlayers(
		SERVER_WORLD_ENTITY& boss, const BOSS_PATTERN_MECHANIC_TRIGGER& trigger, uint32_t serverTick);
	void Complete_KoukuMarioReturn(SERVER_PLAYER& player, const string& sourcePlacementId, uint32_t updateTick);
	void Queue_KoukuCompletionChainSuccess(KOUKUSAYDON_PATTERN_TEST_MEMBER& member, uint32_t serverTick);
	bool Enter_MarioFromPattern(SERVER_PLAYER& player, uint8_t stage);
	bool Refresh_KoukuSupportSurfaces(uint32_t serverTick);
	bool Build_KoukuBundleState(LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE& message) const;
	void Broadcast_KoukuBundleState(LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE state);
	void Broadcast_OwnedWorldSequence(const LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& message);
	// 주요 호출 · CGameRoom::Clear_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp), CGameRoom::Prepare_KoukuTestTick(GameRoom_KoukuTest.cpp)
	void Stop_KoukuWorldOwner(const string& memberId = {}, bool finished = false);

	// 자연스러운 패턴 완료 뒤에도 유지하며, reset·cancel 또는 HP 0에서 제거한다.
	// 사용처 · CGameRoom::Stage_KoukuWorldBody(GameRoom_KoukuTest.cpp)
	struct KOUKU_DAMAGEABLE_WORLD_CUE final
	{
		LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY Play;
		LostArk::Shared::NET_ENTITY_ID iBodyId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		SESSION_ID iOwnerSessionId = INVALID_SESSION_ID;
		bool bCancelled = false;
		uint32_t iNextMadnessTick = 0u;
		BOSS_ENCOUNTER_MADNESS_POLICY MadnessPolicy;
		uint8_t iMadnessSource = 0u; // 광기 부여 출처는 1이면 서커스 공, 2이면 기괴한 인형이다.
	};
	bool Stage_KoukuWorldBody(
		const BOSS_PATTERN_WORLD_COMBAT_BODY& body,
		LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& play,
		bool authoredMadness = false);

	vector<KOUKU_DAMAGEABLE_WORLD_CUE> m_KoukuDamageableWorldCues;
	vector<SERVER_WORLD_ENTITY> m_PendingKoukuWorldBodies;
	// 주요 호출 · CGameRoom::Leave(GameRoom_Admission.cpp), CGameRoom::Clear_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp)
	void Cancel_KoukuWorldBodies(const string& memberId = {}, SESSION_ID ownerSession = INVALID_SESSION_ID);
	void Update_KoukuWorldBodies(uint32_t serverTick);

	// 쿠크 시험 요청의 식별 정보와 서버 응답을 같은 방에 보관해 해당 요청의 처리 결과를 찾는다.
	struct KOUKUSAYDON_PATTERN_TEST_RECEIPT final
	{
		LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST Request;
		LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT Result;
		optional<LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE> LastLifecycle;
	};

	// 주요 호출 · CGameRoom::Clear_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp), CGameRoom::Evaluate_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp)
	void Queue_KoukuSaydonPatternTestLifecycle(
		const string& patternId,
		uint32_t patternSequence,
		uint32_t stageIndex,
		LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE state,
		string reason = {},
		LostArk::Shared::NET_ENTITY_ID bossId = LostArk::Shared::INVALID_NET_ENTITY_ID);
	bool Flush_KoukuSaydonPatternTestLifecycle();
	// 주요 호출 · CGameRoom::Leave(GameRoom_Admission.cpp), CGameRoom::Enter_KoukuRaidCombat(GameRoom_GateProgress.cpp)
	void Clear_KoukuSaydonPatternTest(bool completed = false, string reason = {});
	SERVER_WORLD_ENTITY* Find_TestBoss();
	SERVER_WORLD_ENTITY* Find_TestBoss(const string& placementId);
	bool Has_EngagedTestPlayer(const SERVER_WORLD_ENTITY& boss) const;
	bool Build_ValtanBossOnlyTestReset(
		const SERVER_WORLD_ENTITY& boss, uint32_t resetTick, SERVER_WORLD_ENTITY& outBoss, string& status);
	bool Reset_ValtanBossOnlyTestState(SERVER_WORLD_ENTITY& boss, uint32_t resetTick, string& status);
	bool Reset_ValtanTestState(SERVER_WORLD_ENTITY& boss, uint32_t resetTick, string& status);
	enum class VALTAN_PATTERN_ID_TEST_PHASE : uint8_t
	{
		INACTIVE,
		PENDING,
		ACTIVE,
		COMPLETED_HOLD,
		IDLE_HOLD
	};

	// 사용처 · CGameRoom::Adopt_ValtanLiveNextPattern(GameRoom_ValtanPatternPlayback.cpp), CGameRoom::Try_PromoteValtanNextPattern(GameRoom_ValtanPatternPlayback.cpp)
	struct VALTAN_PATTERN_ID_TEST_STATE final
	{
		VALTAN_PATTERN_ID_TEST_PHASE ePhase = VALTAN_PATTERN_ID_TEST_PHASE::INACTIVE;
		SESSION_ID iOwnerSessionId = 0u;
		LostArk::Shared::NET_ENTITY_ID iBossEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		uint32_t iExpectedPatternSequence = 0u;
		uint32_t iRequestSequence = 0u;
		uint32_t iRoomTestEpoch = 0u;
		string strBossPlacementId;
		string strPatternId;
		LostArk::Shared::GameplayDataRevision PinnedDefinitionRevision{};
		bool bResetlessContinuation = false;
		bool bReportedWaitingForPlayer = false;
		// 이미 실행 중인 선행 패턴을 인계받은 경우에는 대응하는 Client Play 요청이 없다.
		bool bAdoptedLivePredecessor = false;
		// 현재 Flow occurrence만 기존 Brain의 순서 실행에 이어 붙인다.
		optional<BOSS_PATTERN_SEQUENCE_DEFINITION> AdoptedFlowSequence;
	};

	bool Is_ValtanPatternIdTestRunning() const noexcept;
	LostArk::Shared::VALTAN_TEST_RESULT Evaluate_ValtanNextPatternControl(
		SESSION_ID sessionId, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request, uint32_t& outCurrentHealthBar);
	LostArk::Shared::VALTAN_TEST_RESULT Adopt_ValtanLiveNextPattern(
		SESSION_ID sessionId, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request, SERVER_WORLD_ENTITY& boss);
	void Cancel_ValtanNextPatternReservation(string reason);
	void Cancel_ValtanPatternIdTest(string reason);
	void Try_PromoteValtanNextPattern(SERVER_WORLD_ENTITY& boss);
	bool Prepare_ValtanPatternIdTestBeforeBrain(SERVER_WORLD_ENTITY& boss);
	bool Refresh_ValtanPatternIdTestState();
	// 주요 호출 · CGameRoom::Evaluate_ValtanTest(GameRoom_ValtanTest.cpp), CGameRoom::Queue_ValtanNextPatternLifecycle(GameRoom_ValtanPatternPlayback.cpp)
	void Queue_ValtanTestLifecycle(
		SESSION_ID ownerSessionId,
		uint32_t requestSequence,
		uint32_t roomEpoch,
		uint32_t patternSequence,
		const string& patternId,
		const LostArk::Shared::GameplayDataRevision& pinnedRevision,
		LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE state,
		string reason = {});
	// 주요 호출 · CGameRoom::Adopt_ValtanLiveNextPattern(GameRoom_ValtanPatternPlayback.cpp), CGameRoom::Cancel_ValtanNextPatternReservation(GameRoom_ValtanPatternPlayback.cpp)
	void Queue_ValtanNextPatternLifecycle(
		const VALTAN_NEXT_PATTERN_RESERVATION& reservation,
		LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE state,
		string reason = {});
	// 주요 호출 · CGameRoom::Evaluate_ValtanTest(GameRoom_ValtanTest.cpp), CGameRoom::Cancel_ValtanPatternIdTest(GameRoom_ValtanPatternPlayback.cpp)
	void Queue_ValtanPatternIdTestLifecycle(LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE state, string reason = {});
	bool Flush_ValtanPatternIdTestLifecycle();

	enum class VALTAN_PATTERN_FLOW_TEST_PHASE : uint8_t
	{
		INACTIVE,
		PENDING,
		ACTIVE
	};

	// 주요 사용처 · CGameRoom::Evaluate_ValtanPatternFlowStart(GameRoom_ValtanTest.cpp), CGameRoom::Queue_ValtanPatternFlowLifecycle(GameRoom_ValtanTest.cpp)
	struct VALTAN_PATTERN_FLOW_TEST_STATE final
	{
		VALTAN_PATTERN_FLOW_TEST_PHASE ePhase = VALTAN_PATTERN_FLOW_TEST_PHASE::INACTIVE;
		SESSION_ID iOwnerSessionId = INVALID_SESSION_ID;
		LostArk::Shared::PLAYER_ID iOwnerPlayerId = LostArk::Shared::INVALID_PLAYER_ID;
		LostArk::Shared::NET_ENTITY_ID iBossEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		uint32_t iRequestSequence = 0u;
		uint32_t iRoomFlowEpoch = 0u;
		uint32_t iFirstPatternSequence = 0u;
		size_t iStartSlotIndex = 0u;
		size_t iReportedSequenceIndex = (static_cast<size_t>(-1));
		uint32_t iReportedPatternSequence = 0u;
		bool bReportedPausedForRevive = false;
		bool bStopAfterCurrent = false;
		string strBossPlacementId;
		string strFlowId;
		string strFlowRevision;
		string strStartSlotId;
		vector<LostArk::Shared::VALTAN_PATTERN_FLOW_SLOT_WIRE> Slots;
		BOSS_PATTERN_SEQUENCE_DEFINITION Sequence;
		// admission에서 검증한 설정의 owner다. Stop/owner exit/reset이 Flow를 비우면 함께 해제된다.
		optional<BOSS_BATTLE_PREVIEW_DEFINITION> BattlePreview;
		LostArk::Shared::GameplayDataRevision PinnedDefinitionRevision{};
		//HP 임계값 큐도 시작 때 고정한 정의와 세대를 사용해 실행 중 게시와 섞이지 않는다.
		uint16_t iPinnedDefinitionGenerationEpoch = 0u;
	};

	bool Is_ValtanPatternFlowRunning() const noexcept;
	const BOSS_PATTERN_SEQUENCE_DEFINITION* Resolve_ValtanPatternFlowSequence(
		const SERVER_WORLD_ENTITY& boss) const noexcept;
	const BOSS_BATTLE_PREVIEW_DEFINITION* Resolve_ValtanBattlePreview(const SERVER_WORLD_ENTITY& boss) const noexcept;
	void Refresh_ValtanPatternFlowState(SERVER_WORLD_ENTITY& boss);
	// 호출 · CGameRoom::Evaluate_ValtanPatternFlowStopAfterCurrent(GameRoom_ValtanTest.cpp), CGameRoom::Refresh_ValtanPatternFlowState(GameRoom_ValtanTest.cpp)
	void Finish_ValtanPatternFlow(
		SERVER_WORLD_ENTITY& boss,
		LostArk::Shared::VALTAN_PATTERN_FLOW_LIFECYCLE_STATE terminalState,
		string reason = {});
	void Abort_ValtanPatternFlowForOwner(SESSION_ID sessionId, string reason);
	// 주요 호출 · CGameRoom::Handle_DespawnAllWorldEntities(GameRoom_Inventory.cpp), CGameRoom::Abort_ValtanPatternFlowForOwner(GameRoom_ValtanTest.cpp)
	void Queue_ValtanPatternFlowLifecycle(
		LostArk::Shared::VALTAN_PATTERN_FLOW_LIFECYCLE_STATE state,
		const SERVER_WORLD_ENTITY* boss,
		string reason = {});
	bool Flush_ValtanPatternFlowLifecycle();

	enum class VALTAN_TIMELINE_TEST_PHASE : uint8_t
	{
		INACTIVE,
		WAITING_ENVIRONMENT,
		READY,
		WAITING_PATTERN_START,
		WAITING_PATTERN_FINISH,
		COMPLETED_HOLD,
		FAILED_HOLD
	};

	// 발탄 타임라인 시험의 진행 단계를 방에 보관한다. 준비 단계와 실제 패턴 재생을 여러 틱에 걸쳐 구분한다.
	struct VALTAN_TIMELINE_TEST_STATE final
	{
		VALTAN_TIMELINE_TEST_PHASE ePhase = VALTAN_TIMELINE_TEST_PHASE::INACTIVE;
		SESSION_ID iOwnerSessionId = 0;
		LostArk::Shared::PLAYER_ID iOwnerPlayerId = LostArk::Shared::INVALID_PLAYER_ID;
		LostArk::Shared::NET_ENTITY_ID iBossEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		size_t iRowIndex = 0u;
		size_t iActionIndex = 0u;
		uint32_t iRepeatIndex = 0u;
		uint32_t iExpectedPatternSequence = 0u;
		uint32_t iEnvironmentDeadlineTick = 0u;
		uint64_t iHeldBossHp = 0u;
		uint32_t iHeldBossHealthBar = 0u;
		bool bAllowProductPropBreak = false;
		LostArk::Shared::GameplayDataRevision PinnedDefinitionRevision{};
		string strExpectedPatternId;
		vector<string> ExpectedGoneGroupIds;
	};

	// 전투 페이지 시작은 그 시점의 아레나 파괴 상태를 준비하고 실제 Brain을 재개해 이후 전투를 계속 진행한다.
	// 발탄 전투 페이지에서 요청한 시작 준비 상태를 보관해 룸의 후속 틱에서 이어 받는다.
	struct VALTAN_FIGHT_PAGE_START_STATE final
	{
		// 주요 호출 · CGameRoom::Evaluate_ValtanPatternFlowStart(GameRoom_ValtanTest.cpp), CGameRoom::Prepare_ValtanFightPageBeforeBrain(GameRoom_ValtanTest.cpp)
		bool Is_Active() const noexcept
		{
			return LostArk::Shared::INVALID_NET_ENTITY_ID != iBossEntityId;
		}
		LostArk::Shared::NET_ENTITY_ID iBossEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		uint32_t iCommandId = 0u;
		uint32_t iEnvironmentDeadlineTick = 0u;
		vector<string> ExpectedGoneGroupIds;
	};

	bool Prepare_ValtanTimelineArenaState(
		const CWorldDestructionRuntime& runtime,
		const SERVER_WORLD_ENTITY& boss,
		VALTAN_TIMELINE_ARENA_STATE arenaState,
		uint32_t requestTick,
		WORLD_DESTRUCTION_TRANSACTION& outTransaction,
		vector<string>& outExpectedGoneGroupIds,
		string& status) const;
	bool Stage_ValtanTimelineRowStart(
		SESSION_ID sessionId,
		const SERVER_WORLD_ENTITY& boss,
		uint32_t commandId,
		uint32_t startTick,
		SERVER_PLAYER& outOwner,
		string& status) const;
	bool Start_ValtanTimelineRow(
		SESSION_ID sessionId, SERVER_WORLD_ENTITY& boss, uint32_t commandId, uint32_t startTick, string& status);
	bool Stop_ValtanTimelineRow(bool resetEncounter = false);
	bool Prepare_ValtanTimelineRowBeforeBrain(SERVER_WORLD_ENTITY& boss, uint32_t updateTick);
	void Restore_ValtanTimelineRowAfterBrain(SERVER_WORLD_ENTITY& boss, uint32_t updateTick);
	bool Start_ValtanFightPage(
		SESSION_ID sessionId, SERVER_WORLD_ENTITY& boss, uint32_t commandId, uint32_t startTick, string& status);
	bool Prepare_ValtanFightPageBeforeBrain(SERVER_WORLD_ENTITY& boss, uint32_t updateTick);

	// 발탄 판단 기록이 어느 데이터 정의에 대응하는지 추적해 도구 조회 때 소속 revision을 확인한다.
	struct VALTAN_DECISION_TRACE_REVISION_STATE final
	{
		LostArk::Shared::NET_ENTITY_ID iBossEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		string strBossPlacementId;
		uint64_t iTraceSequence = 0u;
		LostArk::Shared::GameplayDataRevision DefinitionRevision{};
	};

	// Debug 지급과 클리어 보상이 공유한다. catalog의 maxStack·인벤토리 슬롯 한도 안에서 가방 수량을 합친다.
	// 알 수 없는 ID나 새 슬롯 부족은 false로 거절하고 인벤토리를 유지한다.
	bool Grant_Item(SERVER_PLAYER& player, const string& itemId, uint32_t quantity);
	// 요청자의 아이템을 Grant_Item으로 지급하고 성공하면 전체 인벤토리를 응답한다.
	void Handle_DebugGiveItem(SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_GIVE_ITEM& request);
	// 소유 수량·생존과 아이템별 사용 조건을 검증해 회복 또는 전투 효과를 적용한 뒤 수량을 차감한다.
	// 인벤토리를 응답하고 HP 등 월드 상태는 snapshot으로 전달한다.
	void Handle_UseItem(SESSION_ID sessionId, const LostArk::Shared::C2S_USE_ITEM& request);
	// 장착 슬롯·직업·가방 여유를 검사한다. 변경 성공 여부와 관계없이 전체 인벤토리를 응답한다.
	void Handle_SetEquipment(SESSION_ID sessionId, const LostArk::Shared::C2S_SET_EQUIPMENT& request);
	bool Apply_SetEquipment(SERVER_PLAYER& player, const LostArk::Shared::C2S_SET_EQUIPMENT& request) const;
	// 장착 장비 또는 전체 가방의 수리비를 합산한다. 실링이 충분할 때만 차감·완전 수리하고 인벤토리를 응답한다.
	void Handle_RepairEquipment(SESSION_ID sessionId, const LostArk::Shared::C2S_REPAIR_EQUIPMENT& request);
	// 직업 변경 뒤 새 직업이 쓸 수 없는 장비를 가방으로 돌린다.
	bool Unequip_OtherClassItems(SERVER_PLAYER& player) const;
	// 상점 NPC 거리·판매 목록·총액·가방 공간을 모두 검증한 뒤 구매한다. 거절 시 상태를 유지하고 인벤토리를 응답한다.
	void Handle_BuyItems(SESSION_ID sessionId, const LostArk::Shared::C2S_BUY_ITEMS& request);
	bool Apply_BuyItems(SERVER_PLAYER& player, const LostArk::Shared::C2S_BUY_ITEMS& request) const;
	// Bern 신규 입장의 인벤토리 변경 전 한 번만 저장 캐릭터를 복원한다. 전체 요청을 검증해 거절 시 기존 상태를 유지한다.
	void Handle_RestoreCharacter(SESSION_ID sessionId, const LostArk::Shared::C2S_RESTORE_CHARACTER& request);
	bool Validate_RestoreCharacter(
		const SERVER_PLAYER& player, const LostArk::Shared::C2S_RESTORE_CHARACTER& request) const;
	void Handle_UpgradeEquipment(SESSION_ID sessionId, const LostArk::Shared::C2S_UPGRADE_EQUIPMENT& request);
	void Handle_CaptureCharacter(SESSION_ID sessionId, const LostArk::Shared::C2S_CAPTURE_CHARACTER& request);
	// Debug Character Select Arena "되돌리기" -- despawns every world entity the
	// Character Select는 전체 시험 객체·SpawnGroup을 초기화하고 Kouku는 카드미로·시험 객체를 정리한다.
	// Valtan은 주 보스 소유 트리만 제거해 파동·NPC·파괴 상태·요청 receipt를 보존한다.
	// 실행 중 Kouku raid와 허용 외 월드·session 요청은 응답 없이 무시한다.
	void Handle_DespawnAllWorldEntities(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DESPAWN_ALL_WORLD_ENTITIES& request);
	// 기본은 비활성 배치에서 만든 시험 객체·종속 객체와 Esther 소환을 정리한다.
	// allArenaBosses는 모든 보스로 범위를 넓히며, preflightOnly는 복사본으로 전송 자료를 검증한다.
	bool Despawn_KoukuSaydonArenaDebugEntities(bool allArenaBosses = false);
	bool Despawn_KoukuSaydonArenaDebugEntities(bool allArenaBosses, bool preflightOnly);
	// Bern 안내 NPC 확인 요청의 거리·생존·행동을 재검사하고 기존 Server 월드 전환을 예약한다.
	void Handle_ConfirmNpcEntry(SESSION_ID sessionId, const LostArk::Shared::C2S_CONFIRM_NPC_ENTRY& request);
	// Bern에서 거리·상태를 재검사해 최대 4명을 10초간 모은다. 승인 순서로 팀을 나눠 private 경기 입장을 함께 준비한다.
	// 전환 성공 때만 대기열을 소비하며 LEAVE는 요청자만 제외한다.
	void Handle_ColosseumQueueJoin(SESSION_ID sessionId, const LostArk::Shared::C2S_COLOSSEUM_QUEUE_JOIN& request);
	void Handle_ColosseumQueueLeave(SESSION_ID sessionId, const LostArk::Shared::C2S_COLOSSEUM_QUEUE_LEAVE& request);
	void Send_ColosseumQueueState(SESSION_ID sessionId, LostArk::Shared::COLOSSEUM_QUEUE_STATE state);
	void Try_FormColosseumMatch();
	void Broadcast_ColosseumQueueState();
	void Try_StartColosseumEntry();
	void Handle_ColosseumLoadReady(SESSION_ID, const LostArk::Shared::C2S_COLOSSEUM_LOAD_READY&);
	void Handle_ColosseumReturn(SESSION_ID, const LostArk::Shared::C2S_COLOSSEUM_RETURN&);
	void Update_ColosseumMatch(uint32_t tick);
	void Broadcast_ColosseumMatchState();
	void Score_ColosseumKills(uint32_t tick);
	// 상호작용 키 요청은 trigger ID만 받는다. 플레이어가 아직 상자 안에 있는지 재검사한 뒤 실행한다.
	void Handle_InteractTrigger(SESSION_ID sessionId, const LostArk::Shared::C2S_INTERACT_TRIGGER& request);
	// Raid Clear screen's "돌아가기" button -- the reverse trip. No proximity
	// 클리어한 Valtan/Kouku에서 거리·파티장 조건 없이 각자 기록된 진입 안내 NPC로 돌아간다. Lobby 입장은 기본 안내점을 쓴다.
	void Handle_ReturnToBern(SESSION_ID sessionId, const LostArk::Shared::C2S_RETURN_TO_BERN& request);
	// 클리어 복귀 버튼과 관문 EXIT가 공유하는 Bern 전환 예약이다. 예약하지 못하면 false다.
	bool Stage_ReturnToBern(LostArk::Shared::PLAYER_ID playerId, uint32_t requestSequence);
	// 같은 방의 현재 NetEntityId를 플레이어로 찾아 초대한다. 다른 방·사라진 ID는 거절하며 닉네임은 표시용이다.
	void Handle_PartyInvite(SESSION_ID sessionId, const LostArk::Shared::C2S_PARTY_INVITE& request);
	void Handle_PartyInviteRespond(SESSION_ID sessionId, const LostArk::Shared::C2S_PARTY_INVITE_RESPOND& request);
	void Broadcast_PartyRoster(uint32_t partyId);

	/* 파티 레이드 입장 전원 수락 투표. 한 플레이어는 동시에 하나의 열린 proposal에만
		   속한다(propose가 그 불변식을 검사). iProposalId는 이 방에서 발급하는 단조 증가
		   식별자로 pointer/index가 아니다. Voters는 발의 시점 멤버 스냅샷(솔로는 1명),
		   Accepted는 그 부분집합. m_iServerTick이 iDeadlineTick을 넘으면 TIMEOUT으로 닫는다. */
	// 관문의 마지막 주 보스 사망을 기록하고 이동 투표를 모은다. 전원 동의하면 다음 관문 배치와 플레이어 위치로 전환한다.
	// 사용처 · CGameRoom::Complete_ArenaAssembly(GameRoom_GateProgress.cpp), CGameRoom::Complete_GateProgressTransition(GameRoom_GateProgress.cpp)
	struct GATE_PROGRESS_STATE
	{
		uint8_t iCurrentGate = 0u; // 1부터 시작하며 0은 아직 열린 관문 없음
		uint8_t iClearedMask = 0u;
		uint32_t iProposalId = 0u; // 투표 제안 ID가 0이면 열린 관문 투표가 없다.
		uint32_t iRaidEpoch = 0u;  // 0이 아닌 raid run ID로 투표 대상을 고정
		LostArk::Shared::GATE_PROGRESS_KIND eKind = LostArk::Shared::GATE_PROGRESS_KIND::ADVANCE;
		uint32_t iRequestSequence = 0u;
		LostArk::Shared::PLAYER_ID iProposerId = LostArk::Shared::INVALID_PLAYER_ID;
		vector<LostArk::Shared::PLAYER_ID> Voters;
		vector<LostArk::Shared::PLAYER_ID> Accepted;
		uint32_t iDeadlineTick = 0u;
	};

	void Handle_GateProgressPropose(SESSION_ID sessionId, const LostArk::Shared::C2S_GATE_PROGRESS_PROPOSE& request);
	void Handle_GateProgressRespond(SESSION_ID sessionId, const LostArk::Shared::C2S_GATE_PROGRESS_RESPOND& request);
	void Close_GateProgressVote(LostArk::Shared::GATE_PROGRESS_VOTE_RESULT result);
	void Expire_GateProgressVote();
	bool Complete_GateProgressTransition(const GATE_PROGRESS_STATE& transition);
	void Update_ArenaAssembly();
	bool Complete_ArenaAssembly();
	bool Collect_KoukuEntryParticipants(vector<LostArk::Shared::PLAYER_ID>& participants, uint32_t& raidEpoch) const;
	bool Collect_ValtanEntryParticipants(vector<LostArk::Shared::PLAYER_ID>& participants) const;
	bool Start_ValtanEntry(const vector<LostArk::Shared::PLAYER_ID>& expectedParticipants);
	// 사망한 주 보스가 관문의 마지막 보스인지 확인해 클리어를 기록한다.
	void Notify_GateBossDeath(const SERVER_WORLD_ENTITY& deadBoss);
	// Debug 또는 관문 진행으로 배치가 생성되면 현재 관문을 갱신한다.
	void Note_GatePlacementRaised(const string& placementId);
	bool Advance_Gate(uint8_t nextGate);
	bool Advance_Gate(uint8_t nextGate, const vector<LostArk::Shared::PLAYER_ID>* participants);
	bool Spawn_GatePlacement(const string& placementId);
	bool Spawn_GatePlacement(const string& placementId, SERVER_WORLD_ENTITY* prepared);
	bool Build_GateProgressState(
		LostArk::Shared::S2C_GATE_PROGRESS_STATE& message,
		bool bClosed,
		LostArk::Shared::GATE_PROGRESS_VOTE_RESULT result) const;
	void Broadcast_GateProgressState(
		bool bClosed,
		LostArk::Shared::GATE_PROGRESS_VOTE_RESULT result,
		LostArk::Shared::GATE_PROGRESS_KIND completedKind = LostArk::Shared::GATE_PROGRESS_KIND::END);

	// 사용처 · CGameRoom::Advance_Gate(GameRoom_GateProgress.cpp)
	struct KOUKU_GATE
	{
		const char* Placements[2];
		float fX, fY, fZ;
	};
	static uint8_t Find_KoukuGateIndex(const string& id);
	uint8_t Gate_Count() const;
	uint8_t Resolve_CurrentKoukuGate() const;
	bool Resolve_KoukuRevivePosition(const SERVER_PLAYER& player, SERVER_NAV_POINT& position, float& yaw) const;
	int Gate_IndexOfPlacement(const string& placementId) const;
	// tick별 전투 기여를 보스에 누적하고 사망 시 방 기록에 합친다. 클리어는 방 기록을 전송한 뒤 비운다.
	void Tick_MvpLedgers();
	void Merge_MvpLedger(SERVER_WORLD_ENTITY& boss);
	void Broadcast_RaidMvpResult(uint8_t iGate);

	static constexpr KOUKU_GATE KOUKU_GATES[] = {
		{{"boss.koukusaydon.g1.saydon", nullptr}, -2.45f, 1.32f, 740.37f},
		{{"boss.koukusaydon.g2.big-saydon", "boss.koukusaydon.g2.kouku"}, 3.38f, 10.56f, 323.92f},
		{{"boss.koukusaydon.g3.saydon", nullptr}, -2.45f, 1.32f, 945.17f},
		{{"boss.koukusaydon.bingo.saydon", nullptr}, -3.4f, 0.f, 1147.44f},
	};
	static constexpr uint8_t KOUKU_GATE_COUNT = static_cast<uint8_t>(size(KOUKU_GATES));

	/* 관문 투표 기한은 레이드 입장 투표와 같은 30초다. 서버의 30 Hz 틱으로는 900틱이다. */
	static constexpr uint32_t GATE_VOTE_TIMEOUT_TICKS = 30u * 30u;

	// 주요 사용처 · CGameRoom::Broadcast_RaidEntryVote(GameRoom_PartyWorld.cpp), CGameRoom::Cancel_RaidEntryProposalsInvolving(GameRoom_PartyWorld.cpp)
	struct RAID_ENTRY_PROPOSAL
	{
		uint32_t iProposalId = 0u;
		uint32_t iPartyId = 0u;
		uint32_t iRequestSequence = 0u;
		LostArk::Shared::RAID_ENTRY_TARGET eTarget = LostArk::Shared::RAID_ENTRY_TARGET::VALTAN;
		string strNpcPlacementId;
		vector<LostArk::Shared::PLAYER_ID> Voters;
		vector<LostArk::Shared::PLAYER_ID> Accepted;
		uint32_t iDeadlineTick = 0u;
	};

	// 리더/솔로가 입장하기로 발의 -> 대상 전원(솔로는 본인)에게 프롬프트, 투표 개시.
	void Handle_RaidEntryPropose(SESSION_ID sessionId, const LostArk::Shared::C2S_RAID_ENTRY_PROPOSE& request);
	// 개별 수락/거절 반영. 거절이면 즉시 DECLINED 종료, 전원 수락이면 ALL_ACCEPTED 종료.
	void Handle_RaidEntryRespond(SESSION_ID sessionId, const LostArk::Shared::C2S_RAID_ENTRY_RESPOND& request);
	// 투표를 result로 종료해 전원에 통지하고 proposal을 제거한다. ALL_ACCEPTED면
	// Stage_PartyWorldTransfer로 batch 전송을 stage하고, stage 실패면 CANCELLED로 낮춘다.
	void Close_RaidEntryVote(RAID_ENTRY_PROPOSAL& proposal, LostArk::Shared::RAID_ENTRY_VOTE_RESULT result);
	// 진행/종료 S2C_RAID_ENTRY_VOTE를 proposal의 present voters에게 보낸다.
	void Broadcast_RaidEntryVote(
		const RAID_ENTRY_PROPOSAL& proposal, bool bClosed, LostArk::Shared::RAID_ENTRY_VOTE_RESULT result);
	// m_iServerTick 기준 만료 proposal을 TIMEOUT으로 닫는다(tick 루프에서 호출).
	void Expire_RaidEntryProposals();
	// playerId가 voter인 열린 proposal을 CANCELLED로 닫는다(이탈/파티 해산 시).
	void Cancel_RaidEntryProposalsInvolving(LostArk::Shared::PLAYER_ID playerId);
	// 검증된 batch 멤버(front=리더)를 기존 SERVER_WORLD_TRANSFER_REQUEST 경로로 stage.
	// 멤버 unavailable/이미 staged면 false(호출자가 투표를 CANCELLED로 닫는다).
	// 호출 · CGameRoom::Close_RaidEntryVote(GameRoom_PartyWorld.cpp)
	bool Stage_PartyWorldTransfer(
		const vector<LostArk::Shared::PLAYER_ID>& batchMemberIds,
		LostArk::Shared::WORLD_ID targetWorldId,
		uint32_t requestSequence,
		const string& raidReturnNpcPlacementId,
		const string& spawnPlacementOverrideId = {});
	// player가 알려진 Valtan 입장 guide NPC 근처(proximity)인지 검증한다.
	bool Is_PlayerNearValtanEntryNpc(const SERVER_PLAYER& player, const string& npcPlacementId) const;
	// 일반 연출은 현재 방에 재생 명령을 보낸다. 워터팡 시작은 보관해 늦은 입장에도 전달한다.
	// Kouku 입장 연출은 raid 준비로 연결하며, 거절된 요청은 false를 반환한다.
	// 주요 호출 · CGameRoom::Activate_TriggerTarget(GameRoom.cpp), CGameRoom::Apply_DebugReturnToKoukuStart(GameRoom_KoukuPlayerCommands.cpp)
	bool Broadcast_WorldSequencePlay(
		const string& instanceId,
		float playbackSpeed = 1.f,
		float positionOffsetX = 0.f,
		float positionOffsetY = 0.f,
		float positionOffsetZ = 0.f,
		uint32_t durationMs = 0u,
		const string& targetSequenceInstanceId = {},
		LostArk::Shared::WORLD_SEQUENCE_OPERATION operation = LostArk::Shared::WORLD_SEQUENCE_OPERATION::PLAY);
	void Handle_DebugKillGateBosses(SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KILL_GATE_BOSSES& request);
	LostArk::Shared::DEBUG_KILL_GATE_BOSSES_RESULT Apply_DebugKillGateBosses(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_KILL_GATE_BOSSES& request, uint8_t& killedCount);
	void Handle_SetCooldownMode(SESSION_ID sessionId, const LostArk::Shared::C2S_SET_COOLDOWN_MODE& request);
	LostArk::Shared::SET_COOLDOWN_MODE_RESULT Apply_SetCooldownMode(
		SESSION_ID sessionId, const LostArk::Shared::C2S_SET_COOLDOWN_MODE& request);
	void Handle_DebugWorldPlayback(SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request);
	LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT Apply_DebugRoomPlayerArrival(
		SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request);
	LostArk::Shared::DEBUG_TELEPORT_RESULT Validate_DebugTeleportDestination(
		const SERVER_PLAYER& player,
		const LostArk::Shared::C2S_DEBUG_TELEPORT_TO_POSITION& request,
		SERVER_NAV_POINT& ground,
		LostArk::Shared::NET_ENTITY_ID ignoredBodyId = LostArk::Shared::INVALID_NET_ENTITY_ID);
	unordered_map<SESSION_ID, uint32_t> m_KillGateBossesRequestSequences;
	LostArk::Shared::COOLDOWN_MODE m_eCooldownMode = LostArk::Shared::COOLDOWN_MODE::DEBUG_THREE_SECONDS;
	unordered_map<SESSION_ID, uint32_t> m_CooldownModeRequestSequences;
	unordered_map<SESSION_ID, uint32_t> m_WorldPlaybackRequestSequences;

	// 사용처 · CGameRoom::Apply_DebugRoomPlayerArrival(GameRoom_PartyWorld.cpp)
	struct ROOM_PLAYER_ARRIVAL_RUN final
	{
		uint32_t iEpoch = 0u;
		string strRootPatternId;
		vector<pair<LostArk::Shared::PLAYER_ID, SESSION_ID>> Players;
		map<string, LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT> Occurrences;
	};
	// 상호작용 상자의 제안·철회는 해당 플레이어 한 명에게만 보낸다.
	void Send_InteractPrompt(const SERVER_INTERACT_PROMPT_EDGE& edge);
	// 잠든 SpawnGroup을 시작하고, 몬스터가 사라진 완료 그룹은 재시작한다. 실행 중인 그룹에는 파동을 겹치지 않는다.
	bool Activate_SpawnGroupFromTrigger(const string& spawnGroupId);
	// 자동 진입과 G 상호작용이 공유하는 trigger 대상 실행 경로다.
	bool Activate_TriggerTarget(WORLD_TRIGGER_ACTION_KIND kind, const string& targetId);
	// Leave에서 이탈한 플레이어를 파티 명단에서도 제거한다.
	void Remove_FromParty(LostArk::Shared::PLAYER_ID playerId);
	// 요청자·sequence·지면 위치를 검증한 핑을 현재 방에 전송한다.
	void Handle_RoomPing(SESSION_ID sessionId, const LostArk::Shared::C2S_ROOM_PING& request);
	// 발신자도 같은 S2C_CHAT을 받아 말풍선을 그리도록 현재 방의 모든 session에 중계한다.
	void Handle_Chat(SESSION_ID sessionId, const LostArk::Shared::C2S_CHAT& request);

	bool Send_Accepted(const shared_ptr<CClientSession>& session, const SERVER_PLAYER& player);
	bool Send_EnterRejected(
		const shared_ptr<CClientSession>& session, LostArk::Shared::ENTER_WORLD_REJECTION_REASON reason);
	bool Send_Spawned(const shared_ptr<CClientSession>& session, const SERVER_PLAYER& player);
	static bool Build_WorldEntitySpawnedPayload(const SERVER_WORLD_ENTITY& entity, vector<uint8_t>& outPayload);
	bool Send_WorldEntitySpawned(const shared_ptr<CClientSession>& session, const SERVER_WORLD_ENTITY& entity);
	bool Send_WorldEntityDespawned(
		const shared_ptr<CClientSession>& session,
		LostArk::Shared::NET_ENTITY_ID netEntityId,
		LostArk::Shared::WORLD_ENTITY_DESPAWN_REASON reason = LostArk::Shared::WORLD_ENTITY_DESPAWN_REASON::REMOVED);
	bool Send_CombatObjectSpawned(
		const shared_ptr<CClientSession>& session, const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawned);
	bool Send_WorldEntitySpawnResult(
		const shared_ptr<CClientSession>& session,
		const string& placementId,
		LostArk::Shared::WORLD_ENTITY_SPAWN_RESULT result,
		LostArk::Shared::NET_ENTITY_ID netEntityId);
	bool Send_ValtanTestResult(
		const shared_ptr<CClientSession>& session,
		const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request,
		LostArk::Shared::VALTAN_TEST_RESULT result,
		uint32_t currentHealthBar);
	bool Send_KoukuSaydonPatternTestResult(
		const shared_ptr<CClientSession>& session,
		const LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& message);
	bool Send_ValtanPatternFlowResult(
		const shared_ptr<CClientSession>& session,
		uint32_t commandSequence,
		LostArk::Shared::VALTAN_PATTERN_FLOW_COMMAND command,
		LostArk::Shared::VALTAN_PATTERN_FLOW_RESULT result,
		const string& flowId,
		const string& flowRevision,
		uint32_t roomFlowEpoch,
		const LostArk::Shared::GameplayDataRevision& pinnedRevision,
		const string& reason);
	bool Build_RequiredPinnedGameplayRevisions(vector<LostArk::Shared::GameplayDataRevision>& outRevisions) const;
	const CGameplayCatalog* Resolve_ValtanGameplayCatalog(const SERVER_WORLD_ENTITY& boss) const noexcept;
	bool Send_CharacterClassChangeResult(
		const shared_ptr<CClientSession>& session,
		const LostArk::Shared::C2S_CHANGE_CHARACTER_CLASS& request,
		LostArk::Shared::CHARACTER_CLASS_CHANGE_RESULT result,
		CHARACTER_CLASS_ID activeClass);
	// 인벤토리는 플레이어 개인 상태이므로 지정 session에만 응답한다.
	bool Send_InventorySnapshot(
		const shared_ptr<CClientSession>& session, uint32_t requestSequence, const SERVER_PLAYER& player);
	bool Send_Despawned(
		const shared_ptr<CClientSession>& session,
		LostArk::Shared::NET_ENTITY_ID netEntityId,
		LostArk::Shared::PLAYER_DESPAWN_REASON reason);
	bool Send_WorldDestructionFullSync(const shared_ptr<CClientSession>& session);
	// 파괴 메시지에 Server 충돌·navigation 진단값을 담아, Client가 벽 표시만으로 통행 가능 여부를 추측하지 않게 한다.
	LostArk::Shared::WORLD_DESTRUCTION_RUNTIME_DIAGNOSTICS Build_WorldDestructionDiagnostics() const;
	void Broadcast_Spawned(const SERVER_PLAYER& player, SESSION_ID exceptSessionId);
	void Broadcast_Despawned(LostArk::Shared::NET_ENTITY_ID netEntityId, LostArk::Shared::PLAYER_DESPAWN_REASON reason);
	void Broadcast_WorldEntitySpawned(const SERVER_WORLD_ENTITY& entity);
	void Broadcast_WorldEntityDespawned(
		LostArk::Shared::NET_ENTITY_ID netEntityId,
		LostArk::Shared::WORLD_ENTITY_DESPAWN_REASON reason = LostArk::Shared::WORLD_ENTITY_DESPAWN_REASON::REMOVED);
	bool Broadcast_WorldDestructionDelta(
		const vector<WORLD_DESTRUCTION_STATE_TRANSITION>& transitions,
		const vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE>& liveEvents,
		uint32_t serverTick);
	// 고정 틱이 확정한 방 상태를 모아 현재 방의 세션들에 한 번 직렬화한 표본을 보낸다.
	void Broadcast_WorldSnapshot();
	void Append_PlayerSnapshots(vector<LostArk::Shared::PLAYER_SNAPSHOT>& outPlayers) const;
	void Append_WorldEntitySnapshots(vector<LostArk::Shared::WORLD_ENTITY_SNAPSHOT>& outEntities);
	void Fill_WorldMechanicsAndEvents(LostArk::Shared::S2C_WORLD_SNAPSHOT& message) const;
	void Encode_AndSendWorldSnapshot(const LostArk::Shared::S2C_WORLD_SNAPSHOT& message);

	shared_ptr<CClientSession> Find_Session(SESSION_ID sessionId) const;
	void Rollback_Join(SESSION_ID sessionId);
	bool Is_PlayerAdmissionFull() const;
	const WORLD_BOOTSTRAP_PLACEMENT* Find_AvailablePlayerSpawn() const;
	const WORLD_BOOTSTRAP_PLACEMENT* Find_Placement(const string& placementId) const;
	bool Build_WorldEntity(
		const WORLD_BOOTSTRAP_PLACEMENT& placement,
		LostArk::Shared::NET_ENTITY_ID netEntityId,
		SERVER_WORLD_ENTITY& outEntity,
		const CGameplayCatalog* definitionCatalog = nullptr,
		LostArk::Shared::NET_ENTITY_ID ownerBossNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID,
		uint32_t ownerPatternSequence = 0u);
	bool Initialize_WorldEntities();
	bool Reset_ReplayableArenaWhenEmpty();
	bool Reset_ValtanArenaWhenEmpty();
	bool Apply_BossPatternStageActions(
		SERVER_WORLD_ENTITY& boss,
		const string& patternId,
		const string& actionId,
		BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
		uint32_t serverTick,
		uint32_t spawnWaveOrdinal = 0u,
		bool scheduledSpawnWave = false);
	bool Apply_BossPatternScheduledSpawnWave(SERVER_WORLD_ENTITY& boss, uint32_t serverTick);
	bool Apply_BossPatternStageTransition(
		SERVER_WORLD_ENTITY& boss,
		const string& previousPatternId,
		const string& previousActionId,
		const string& nextPatternId,
		const string& nextActionId,
		const LostArk::Shared::GameplayDataRevision& previousDefinitionRevision,
		const LostArk::Shared::GameplayDataRevision& nextDefinitionRevision,
		uint32_t serverTick);
	bool Stage_BossPatternStageActions(
		const SERVER_WORLD_ENTITY& boss,
		const CGameplayCatalog& catalog,
		const string& patternId,
		const string& actionId,
		BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
		uint32_t serverTick,
		SERVER_BOSS_COMBAT_STATE& stagedCombat,
		uint8_t& stagedGameplayPhase,
		SERVER_COMBAT_OBJECT_TRANSACTION& combatObjectTransaction,
		uint32_t spawnWaveOrdinal = 0u,
		bool scheduledSpawnWave = false);
	// 잡힌 대상과 피해 정의를 검증해 플레이어 복사본·피해 이벤트를 준비한다. 실제 반영은 호출자가 담당한다.
	bool Prepare_GrabbedPlayerImpact(
		const SERVER_WORLD_ENTITY& boss,
		const CGameplayCatalog& catalog,
		const BOSS_PATTERN_STAGE_ACTION& action,
		uint32_t serverTick,
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& stagedPlayers,
		vector<LostArk::Shared::DAMAGE_EVENT>& stagedDamageEvents);
	SERVER_PLAYER* Select_BossRandomAliveTarget(
		const SERVER_WORLD_ENTITY& boss, const string& actionId, const string& targetId, uint32_t serverTick);
	// stage 사전검증과 전투 transaction 반영 뒤, 플레이어·타깃 관련 동작을 실제 상태에 반영한다.
	bool Commit_BossPatternPlayerStageActions(
		SERVER_WORLD_ENTITY& boss,
		const CGameplayCatalog& catalog,
		const string& patternId,
		const string& actionId,
		BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
		uint32_t serverTick,
		uint32_t spawnWaveOrdinal = 0u);
	bool Resolve_ArenaRandomVolleyOrigins(
		const SERVER_WORLD_ENTITY& boss,
		const BOSS_PATTERN_STAGE_ACTION& action,
		const BOSS_COMBAT_OBJECT_DEFINITION& definition,
		uint32_t spawnWaveOrdinal,
		vector<SERVER_COMBAT_OBJECT_LOCKED_TARGET>& outOrigins,
		float explicitMinimumSpacingM = 0.f,
		const SERVER_NAV_POINT* anchorOverride = nullptr);
	bool Broadcast_CombatObjectLifecycle();
	void Drain_BossCombatEvents();
	bool Apply_WorldDestructionStageEntry(const SERVER_WORLD_ENTITY& boss, uint32_t serverTick);
	// 일반 벽과 외곽 벽 파괴를 한 transaction으로 반영하고 바닥은 유지한다. 임계 구간 시험에 필요한 아레나를 함께 준비한다.
	bool Break_EveryWallForTest(const SERVER_WORLD_ENTITY& boss, uint32_t resetTick, string& status);
	// 보스 이동을 navigation이 허용한 마지막 표본까지 제한하고 벽 접촉은 충돌 경로에 맡긴다.
	// navigation 미로드 또는 시작점부터 바닥 밖이면 목표점을 그대로 돌려준다.
	static void Resolve_NavigableStep(
		const CServerNavigation& navigation,
		float fromX,
		float fromZ,
		float targetX,
		float targetZ,
		float& outX,
		float& outZ);
	// 현재 패턴 stage의 기둥 생성·지정 슬롯 파괴를 반영한다. 정의 세대·슬롯 준비나 commit 실패는 false다.
	bool Apply_EncounterPropStageEntry(const SERVER_WORLD_ENTITY& boss, uint32_t serverTick);
	bool Commit_DueEncounterProps(uint32_t serverTick);
	bool Initialize_WorldPickups();
	void Reset_WorldPickups(uint32_t serverTick);
	void Update_WorldPickups(uint32_t serverTick, bool allowCollection = true);
	void Apply_WorldPickupDestruction(const WORLD_DESTRUCTION_TRANSACTION& transaction, uint32_t serverTick);
	void Remove_RemainingWorldPickups(uint32_t serverTick);
	bool Send_EncounterPropSync(const shared_ptr<CClientSession>& session);
	void Broadcast_EncounterPropSync();
	// 일반 보스 이동은 몸체가 스친 벽을 파괴한다. 돌진 충격은 별도 경로에서 receiver와 일반 접촉을 함께 처리한다.
	bool Apply_WorldDestructionBodyContact(
		SERVER_WORLD_ENTITY& boss, float previousX, float previousY, float previousZ, uint32_t serverTick);
	bool Apply_WorldDestructionPatternHitContact(SERVER_WORLD_ENTITY& boss, uint32_t serverTick);
	bool Apply_WorldDestructionContacts(
		SERVER_WORLD_ENTITY& boss, const vector<string>& contactPlacementIds, uint32_t serverTick);
	bool Apply_WorldDestructionImpact(
		SERVER_WORLD_ENTITY& boss, const string& receiverPlacementId, uint32_t serverTick, bool& outTriggered);
	bool Commit_WorldDestructionTransaction(
		const WORLD_DESTRUCTION_TRANSACTION& transaction,
		const vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE>& liveEvents,
		uint32_t serverTick,
		string& status);
	void Invalidate_DynamicNavigationPaths();
	bool Build_WorldDestructionLiveEvents(
		const WORLD_DESTRUCTION_TRANSACTION& transaction,
		const SERVER_WORLD_ENTITY& boss,
		vector<LostArk::Shared::WORLD_DESTRUCTION_EVENT_WIRE>& liveEvents,
		string& status) const;
	bool Commit_DueWorldDestruction(uint32_t serverTick);
	bool Activate_Encounter(const string& placementId);
	bool Spawn_Monster(
		const string& spawnGroupId,
		const SPAWN_GROUP_ENTRY& entry,
		const SPAWN_GROUP_ANCHOR& anchor,
		const MONSTER_RUNTIME_PROFILE& profile,
		uint32_t ordinal);
	bool Spawn_KoukuCardRainSoldiers(
		LostArk::Shared::NET_ENTITY_ID ownerId, uint32_t tick, const BOSS_PATTERN_MECHANIC_TRIGGER* tuning = nullptr);
	void Update_KoukuCardRainSoldiers(uint32_t tick);
	// 망원경을 획득한 플레이어로 카드미로를 시작하고 표적을 만든다. 망치는 정해진 타격 tick에 한 번 판정한다.
	bool Begin_CardMaze(LostArk::Shared::PLAYER_ID claimantId);
	void Reset_CardMaze();
	void Despawn_CardMazeTargets();
	void Resolve_CardMazeHammerHit(SERVER_PLAYER& player, uint32_t updateTick);
	void Resolve_MarioHammerHit(SERVER_PLAYER& player, uint32_t updateTick);
	void Update_MarioBombContacts(SERVER_PLAYER& player, uint32_t updateTick);
	void Update_MarioBouncingBallContacts(SERVER_PLAYER& player, uint32_t updateTick);
	// 워터팡 경기의 회전 물대포·폭포가 플레이어에 주는 영향을 갱신한다.
	void Update_MaharakaWaterpangHazards(SERVER_PLAYER& player, uint32_t updateTick);
	// 최초 GET·APPLY 또는 경기 갱신 때 룸 시작값을 읽는다. 실패하면 기존 기본값을 유지한다.
	void Load_MaharakaAITuning();
	void Handle_MaharakaAITuning(SESSION_ID sessionId, const LostArk::Shared::C2S_MAHARAKA_AI_TUNING& request);
	bool Spawn_MaharakaWaterpangAI();
	void Update_MaharakaWaterpangMatch(uint32_t updateTick);
	void Clear_MaharakaWaterpangAI(uint32_t keepCount = 0u);
	bool Finish_MaharakaWaterpangMatch();
	// Debug 강제 이벤트를 먼저, 없으면 경기 일정을 조회한다. 둘 다 없으면 false다.
	bool Sample_MaharakaWaterpangNow(uint32_t tick, LostArk::Shared::MAHARAKA_WATERPANG_EVENT_SAMPLE& out) const;
	// Server의 물총 장착 조건을 판정하며 결과는 PLAYER_SNAPSHOT.isWaterpangArmed로 전달한다.
	bool Is_MaharakaWaterpangArmed(const SERVER_PLAYER& player) const;
	// 물총 Q/W/E/R의 쿨타임을 적용하고 발사를 예약한다. 이동 자체를 잠그지는 않는다.
	bool Try_StartMaharakaWaterGunSkill(SERVER_PLAYER& player, const LostArk::Shared::C2S_USE_SKILL& command);
	// 예약된 물줄기를 진행시키고 맞은 플레이어를 밀어낸다.
	void Update_MaharakaWaterGunShots(uint32_t updateTick);
	// 강제 이벤트 종료 뒤에도 잠시 유지해 마지막 밀림의 낙하를 처리한다.
	bool Is_MaharakaWaterpangDebugEventLive(uint32_t tick) const;
	// Debug F1 패턴 버튼으로 방 전체의 워터팡 이벤트를 시작한다.
	LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT Start_MaharakaWaterpangDebugEvent(const string& instanceId);
	bool Spawn_CardMazeTarget(const CKoukuCardMazeRuntime::SPAWN_REQUEST& request);
	void Remove_CardMazeTarget(LostArk::Shared::NET_ENTITY_ID id);
	void Update_CardMaze(uint32_t tick);
	// 카드미로 시작 전 광대 상자를 생성하고 파괴 여부를 유지한다. Clear는 남은 상자와 기록을 정리한다.
	void Update_CardMazeClownBox(uint32_t tick);
	void Clear_CardMazeClownBox();

	unordered_map<SESSION_ID, ROOM_PLAYER_ARRIVAL_RUN> m_RoomPlayerArrivalRuns;
	// 방 틱의 빙고 진행 순서다. 대상 목록과 소유자의 포인터는 현재 틱에서만 차용한다.
	struct BINGO_BOARD_TARGETS;
	void Update_KoukuBingo(uint32_t tick);
	const SERVER_WORLD_ENTITY* Update_BingoOwner(uint32_t tick);
	void Start_BingoHammers(uint32_t tick);
	void Update_ActiveCell_Madness(uint32_t tick, const SERVER_WORLD_ENTITY& owner, const BINGO_BOARD_TARGETS& targets);
	void Update_Hammer(uint32_t tick, const SERVER_WORLD_ENTITY& owner, const BINGO_BOARD_TARGETS& targets);
	void Plant_BingoBomb(size_t slot);
	void Update_BombExplode(size_t slot, uint32_t tick, const SERVER_WORLD_ENTITY* owner);
	void Update_BombCarry(size_t slot, uint32_t tick);
	void Update_BombMaker(uint32_t tick);
	bool Begin_CardMazeTransfer(SERVER_PLAYER& player, float x, float y, float z, uint32_t tick, bool leaving);
	uint32_t Count_SpawnGroupEntities(const string& spawnGroupId) const;
	// 게이지를 사용하는 stance 유지 중이면 직업별 이동 배율을, 그 외에는 1을 반환한다.
	float Resolve_StanceMoveSpeedScale(const SERVER_PLAYER& player) const;
	// 이번 tick에 플레이어 이동을 막는 몬스터·보스 몸체를 충돌 시스템에 전달한다.
	void Refresh_PlayerBlockingBodies();
	bool Try_KoukuWalkOffFloor(SERVER_PLAYER& player, float x, float z, float fixedDeltaSeconds, uint32_t updateTick);
	const WORLD_BOOTSTRAP_PLACEMENT* Resolve_KoukuFallCenter(const SERVER_PLAYER& player) const;
	bool Update_PlayerFall(SERVER_PLAYER& player, float fixedDeltaSeconds, uint32_t updateTick);
	void Begin_PlayerFall(SERVER_PLAYER& player, float fixedDeltaSeconds, uint32_t updateTick);
	// 보스 패턴은 복제 ID로 잡기를 요청한다. 방이 행동 중단·고정 tick 위치 보정·해제를 함께 책임진다.
	bool Capture_PlayerAttachment(
		LostArk::Shared::NET_ENTITY_ID playerEntityId,
		LostArk::Shared::NET_ENTITY_ID ownerEntityId,
		LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot,
		uint32_t serverTick,
		uint32_t holdEndTick = 0u,
		uint32_t sourcePatternSequence = 0u);
	bool Update_PlayerAttachment(SERVER_PLAYER& player, uint32_t serverTick);
	bool Release_PlayerAttachment(
		SERVER_PLAYER& player,
		LostArk::Shared::NET_ENTITY_ID ownerEntityId,
		float pushRangeM,
		uint32_t pushMs,
		bool knockdown,
		uint32_t downMs,
		uint32_t serverTick);
	size_t Release_PlayerAttachments(
		LostArk::Shared::NET_ENTITY_ID ownerEntityId,
		float pushRangeM,
		uint32_t pushMs,
		bool knockdown,
		uint32_t downMs,
		uint32_t serverTick);
	bool Restore_PatternBoundPlayer(SERVER_PLAYER& player);
	static constexpr float KOUKU_FALL_DEPTH_M = 5.f;
	static constexpr float WATERPANG_FALL_DEPTH_M = 2.f;
	static constexpr float KOUKU_CASINO_FALL_DEPTH_M = 1.f;
	enum class FORCED_SURFACE_RESULT
	{
		SUPPORTED,
		BLOCKED,
		FALL
	};
	static FORCED_SURFACE_RESULT Trace_ForcedSurface(
		const CServerNavigation& navigation,
		const SERVER_NAV_POINT& from,
		const float toX,
		const float toZ,
		SERVER_NAV_POINT& outPoint);

	void Update_Players(float fixedDeltaSeconds);
	bool Prepare_ArenaEjection(
		SERVER_PLAYER& staged,
		const SERVER_WORLD_ENTITY& boss,
		const BOSS_PATTERN_STAGE_ACTION& action,
		uint32_t serverTick);
	bool Resolve_ArenaCenter(const SERVER_WORLD_ENTITY& boss, SERVER_NAV_POINT& point);
	bool Activate_ValtanGhostPhaseLoop(SERVER_WORLD_ENTITY& boss, const CGameplayCatalog& catalog);
	bool Begin_ValtanGhostRelocation(SERVER_WORLD_ENTITY& boss, const CGameplayCatalog& catalog, uint32_t serverTick);
	bool Update_ValtanGhostPortalScheduler(
		SERVER_WORLD_ENTITY& boss, const CGameplayCatalog& catalog, uint32_t serverTick);
	bool Update_DependentBosses(uint32_t serverTick);
	// 넉백 시간을 진행하며 바닥·몸체 충돌로 이동을 제한한다. 벽에 막히면 일찍 끝낸다.
	void Advance_PlayerKnockback(SERVER_PLAYER& player, float fixedDeltaSeconds);
	void Update_WorldEntities(float fixedDeltaSeconds);
	//고정 tick 안에서만 호출하는 개체별 처리. false는 호출자의 남은 갱신을 중단한다.
	bool Update_WorldEntity(SERVER_WORLD_ENTITY& entity, float fixedDeltaSeconds, uint32_t updateTick);
	// 아레나 쿠크와 발탄 계열의 실행기를 고르고 그 보스가 쓰는 몸체 갱신·실패 계약을 따른다.
	bool Update_BossWorldEntity(SERVER_WORLD_ENTITY& entity, float fixedDeltaSeconds, uint32_t updateTick);
	bool Update_ValtanWorldEntity(SERVER_WORLD_ENTITY& entity, float fixedDeltaSeconds, uint32_t updateTick);
	void Advance_ValtanPatternBrain(
		SERVER_WORLD_ENTITY& entity,
		const CGameplayCatalog& occurrenceCatalog,
		float fixedDeltaSeconds,
		uint32_t updateTick);
	bool Apply_ValtanStageWorldContacts(
		SERVER_WORLD_ENTITY& entity,
		const SERVER_WORLD_ENTITY& bossBeforeBrain,
		bool stageChanged,
		bool updateValtanBrain,
		uint32_t updateTick);
	bool Commit_ValtanStageTransition(
		SERVER_WORLD_ENTITY& entity, const SERVER_WORLD_ENTITY& bossBeforeBrain, uint32_t updateTick);
	bool Update_ValtanStageMotion(
		SERVER_WORLD_ENTITY& entity,
		const CGameplayCatalog& occurrenceCatalog,
		float fixedDeltaSeconds,
		uint32_t updateTick);
	//보상은 제거 전, 부착·공격 객체 정리는 제거 직전에 수행한다.
	void Release_WorldBossAttachments(const SERVER_WORLD_ENTITY& boss, uint32_t updateTick);
	void Grant_ValtanRaidClearRewards();
	bool Is_UnrewardedValtanMainBossDeath(const SERVER_WORLD_ENTITY& entity) const;
	void Settle_ValtanRaidMvp(SERVER_WORLD_ENTITY& entity);
	void Grant_ValtanItemsAndSendInventory();
	bool Despawn_FinishedWorldEntities(uint32_t updateTick);

private:
	// 합칠 기존 명령이 없고 일반 큐가 768개 이상이면 새 best-effort를 버려 reliable 여유를 남긴다. reliable 상한은 960개다.
	// Tick은 일반 명령 최대 256개를 소비한다. LEAVE는 이 상한을 공유하지 않는 별도 우선 큐에서 session별로 합친다.
	static constexpr size_t MAX_BEST_EFFORT_COMMAND_COUNT = 768u;
	static constexpr size_t MAX_RELIABLE_COMMAND_COUNT = 960u;
	static constexpr size_t MAX_COMMANDS_DRAINED_PER_TICK = 256u;

	// 수신 큐·정리 identity·공유 계측과 봉인/최초 실패 기록 경계를 보호한다. gameplay 컨테이너 전체의 잠금은 아니다.
	mutable mutex m_CommandMutex;
	deque<ROOM_COMMAND> m_InboundCommands;
	deque<ROOM_COMMAND> m_CleanupCommands;
	// LEAVE가 큐에 있거나 Tick이 처리 중인 session을 붙잡아 중복 정리와 새 일반 명령을 막는다.
	unordered_set<SESSION_ID> m_QueuedCleanupSessionIds;
	SERVER_ROOM_PERFORMANCE_METRICS m_PerformanceMetrics;
	// 아래 값은 룸 worker의 직전 로그 비교 표본이다. pending 문자열은 최대 최신 한 줄만 보관한다.
	SERVER_ROOM_PERFORMANCE_METRICS m_LastRoomPerfLogSample;
	string m_strPendingPerformanceDiagnostic;
	uint64_t m_iLastRoomPerfSnapshotDroppedCount = 0;
	uint64_t m_iLastRoomPerfReliableRejectedCount = 0;
	uint64_t m_iLastRoomPerfWireSendFailureCount = 0;
	size_t m_iLastRoomPerfOutboundHighWatermark = 0u;
	// 회수 준비가 false로 봉인하면 이후 Enqueue는 거절한다. ready와 달리 생성 성공 여부가 아니다.
	bool m_acceptsCommands = true;
	// 룸 처리에서 준비한 이동 요청을 소유한다. ServerApp의 dequeue가 가져간 뒤 실제 admission을 수행한다.
	deque<SERVER_WORLD_TRANSFER_REQUEST> m_PendingWorldTransfers;

	// Bern에서 Maharaka로 요청을 꺼낼 때 session별 선박·부두 좌표를 기억해 복귀 준비가 사용한다.
	// world 좌표는 m, yaw는 degree다. 실제 전환 성공 전 기록이며 256개 이상이면 기존 기억 전체를 비운다.
	// 사용처 · CGameRoom::Remember_ShipForWorldTransfer(GameRoom.cpp)
	struct SHIP_RETURN_STATE final
	{
		LostArk::Shared::VEHICLE_ID iVehicleId = LostArk::Shared::INVALID_VEHICLE_ID;
		float fDockX = 0.f;
		float fDockY = 0.f;
		float fDockZ = 0.f;
		float fDockYawDegrees = 0.f;
	};
	// Try_DequeueWorldTransfer가 대표자와 batch 멤버에 호출한다. 다른 목적지나 선박 정보 부재는 해당 session 기억을 지운다.
	void Remember_ShipForWorldTransfer(const SERVER_WORLD_TRANSFER_REQUEST& transfer);

	unordered_map<SESSION_ID, SHIP_RETURN_STATE> m_MaharakaShipReturnBySession;

	// 사용처 · CGameRoom::Begin_EstherCall(GameRoom_PlayerCommands.cpp)
	struct PENDING_ESTHER_SUMMON final
	{
		const ESTHER_ROSTER_ENTRY* pRosterEntry = nullptr;
		LostArk::Shared::PLAYER_ID iCasterPlayerId = LostArk::Shared::INVALID_PLAYER_ID;
		float fPositionX = 0.f;
		float fPositionY = 0.f;
		float fPositionZ = 0.f;
		float fYawDegrees = 0.f;
		float fRemainingSeconds = 0.f;
	};

	vector<PENDING_ESTHER_SUMMON> m_PendingEstherSummons;

	// 사용처 · CGameRoom::Open_EstherZone(GameRoom_PlayerCommands.cpp)
	struct ESTHER_ZONE_RUNTIME final
	{
		const LostArk::Shared::EstherStrike::ZONE* pZone = nullptr;
		float fPositionX = 0.f;
		float fPositionZ = 0.f;
		uint32_t iEndTick = 0u;
		uint32_t iNextPulseTick = 0u;
	};

	vector<ESTHER_ZONE_RUNTIME> m_EstherZones;

	// ServerApp이 소유하는 연결을 weak_ptr로 참조한다. 룸은 아래 player 값과 ID lookup을 별도로 소유한다.
	unordered_map<SESSION_ID, weak_ptr<CClientSession>> m_Sessions;
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER> m_Players;

	// 대사 한 번의 예약을 소유한다. prompt/trigger ID는 catalog 포인터가 아니며 실제 segment는 송신 직전에 ID로 조회한다.
	// 안내 대사의 한 번의 발생을 기록한다. 같은 대사 정의라도 다른 발생 시점과 구별할 때 사용한다.
	struct GUIDE_PROMPT_OCCURRENCE
	{
		// 안내 대사의 예약 항목을 값으로 비교한다. 기본 비교는 예약 ID와 다음 구간 등 모든 멤버를 함께 대조한다.
		bool operator==(const GUIDE_PROMPT_OCCURRENCE&) const = default;
		string PromptId, TriggerId;

		// 송신 enqueue가 성공한 다음 읽을 segment index다. 0이면 공간 접촉 이탈로 취소할 수 있는 미시작 예약이다.
		size_t NextSegment = 0;
		int Priority = 0;
		bool IsSpaceEnter = false;

		// 같은 prompt를 실제로 발생시킨 공간 trigger ID들을 보관한다. 첫 segment 송신 성공 때 이 source들의 cooldown을 함께 기록한다.
		vector<string> SpaceTriggerIds;
	};

	// 단일 Bern actor에 연결된 owner별 제어 상태다. 룸 실행이 직렬로 갱신하며 아래 큐/시계 자체에 별도 mutex는 없다.
	// 사용처 · CGameRoom::Start_Guide(GameRoom_Guide.cpp)
	struct GUIDE_RUNTIME
	{
		// PlayerId는 안내 actor, AnchorId는 현재 같은 방 owner player다. owner 재입장 commit 뒤 AnchorId를 새 binding으로 바꾼다.
		LostArk::Shared::PLAYER_ID PlayerId = 0, AnchorId = 0;

		// ServerApp이 소유하는 실제 연결을 약하게 참조한다. worker는 사용 중 lock한 shared_ptr로 수명을 붙잡는다.
		weak_ptr<CClientSession> OwnerSession;

		// owner가 다른 world에 나간 동안에도 안내 소유 표시를 보낼 수 있도록 마지막 승인 entity ID를 보관한다.
		LostArk::Shared::NET_ENTITY_ID OwnerNetEntityId = 0;

		// 순서대로 월드 이탈 대기·실제 선박 승선 대기·도보 재접근 상태다. 월드/선박 대기는 일반 판단과 대사 진행을 건너뛴다.
		bool WaitingForOwner = false, WaitingForShip = false, ReturningOnFoot = false;

		// 현재 combo와 진행 중 skill 뒤에 적용할 대기 combo의 ID, 마지막 판단 이유다. Stop은 두 예약을 비운다.
		string ComboId, PendingComboId, Reason;

		// 승인된 공통 skill 실행만 다음 단계로 전진시킨다. 반복 combo는 이 index를 되돌려도 전체 제한 시간은 유지한다.
		size_t ComboStep = 0;

		// 모두 초 단위다. 판단 누적·combo 전체 시간·실행 거절 대기·원거리 복구 대기·행동 유지·대사 남은 시간을 나눈다.
		float ThinkElapsed = 0.f, ComboElapsed = 0.f, StepElapsed = 0.f, FarElapsed = 0.f, HoldElapsed = 0.f,
			  PromptRemaining = 0.f;

		// 가이드가 공통 이동/skill/탈것 executor로 보내는 내부 명령 순번이다. 사용자 GUIDE_CONTROL 순번과 별도로 유지한다.
		uint32_t Sequence = 0;

		// 정확히 일치한 도움 명령의 처리 tick이다. 실제 skill 승인이나 prompt 송신 성공 시각은 아니다.
		map<string, uint32_t> CommandTicks;

		// 판단/추적용 행동 코드다. SERVER_PLAYER의 실제 eAction과 별개이며 게시 trace가 이 값과 점수를 소비한다.
		uint8_t Action = 0;
		float FollowScore = 0.f, EvadeScore = 0.f, CombatScore = 0.f;

		// 진행 중 맨 앞 대사는 유지하고 미시작 대사는 priority 내림차순/동순위 입력 순으로 보관한다.
		deque<GUIDE_PROMPT_OCCURRENCE> PromptQueue;

		// 첫 segment 송신 성공 tick만 기록하는 trigger cooldown이다. 취소·한도 초과·송신 실패는 기록하지 않는다.
		map<string, uint32_t> TriggerTicks;

		// 직전 owner 공간 접촉을 보관해 바깥→안 edge를 만든다. 처음 시작/복귀 위치는 Seed가 기준값으로 채운다.
		unordered_set<string> InsideBoxes;

		// 직전 관측한 boss별 pattern sequence다. 한 판단에서 모든 trigger를 검사한 뒤 갱신한다.
		map<LostArk::Shared::NET_ENTITY_ID, uint32_t> PatternSequences;
	};
	// 시작한 스킬의 버프를 시전자·같은 방 파티·지정 대상에게 적용한다.
	void Apply_SkillBuffs(SERVER_PLAYER& caster, uint32_t skillId, uint32_t serverTick);

	// 초기화가 읽은 안내 설정/정의를 룸이 소유한다. 아래 상태는 정의와 별개인 process-session 실행 상태다.
	CGuideCatalog m_GuideCatalog;

	// Bern의 배치 안내 actor 하나에 최대 한 owner만 연결한다. 별도 companion clone이나 인간 party slot은 만들지 않는다.
	map<SESSION_ID, GUIDE_RUNTIME> m_PersonalGuides;

	// 대사 segment 송신 시도 전에 올리고 0을 건너뛴다. 송신 실패에도 이 순번은 소비될 수 있다.
	uint32_t m_iGuideEventSequence = 0;

	// Loaded인 Bern 갱신마다 누적하는 초 값이다. owner 부재 또는 월드 대기이고 ThinkSeconds에 도달하면 소유 표시를 보내고 0으로 만든다.
	float m_fGuideOwnershipElapsed = 0.f;

	// session별 마지막 사용자 GUIDE_CONTROL 순번이다. actor 검사 이전에 갱신하고 Leave가 지워 새 Level의 순번을 받는다.
	unordered_map<SESSION_ID, uint32_t> m_GuideControlSequences;

	// Bern 초기 배치 actor의 room-local ID다. 안내 종료 후에도 같은 actor를 계속 사용한다.
	LostArk::Shared::PLAYER_ID m_iGuideReceptionId = 0;

	// 초기 actor 할당용 player ID 영역이다. 공통 NetEntityId는 별도 m_iNextNetEntityId에서 가져온다.
	LostArk::Shared::PLAYER_ID m_iNextGuidePlayerId = 0x80000000u;
	unordered_map<SESSION_ID, LostArk::Shared::PLAYER_ID> m_PlayerIdBySessionId;
	unordered_map<LostArk::Shared::NET_ENTITY_ID, LostArk::Shared::PLAYER_ID> m_PlayerIdByEntityId;

	// PLAYER_ID와 파티 ID는 방 안에서만 유효하며 0은 파티 없음이다. 초대·명단은 이 방이 소유한다.
	// 파티 전환은 전원 입장을 준비한 뒤 대상 방의 새 ID로 함께 구성하며, 방 사이의 일반 파티 ID는 유지하지 않는다.
	uint32_t m_iNextPartyId = 1u;
	unordered_map<LostArk::Shared::PLAYER_ID, uint32_t> m_PartyIdByPlayerId;
	unordered_map<uint32_t, vector<LostArk::Shared::PLAYER_ID>> m_PartyMembersByPartyId;
	// 대상별 미응답 초대는 하나만 유지하고 새 초대로 교체한다.
	unordered_map<LostArk::Shared::PLAYER_ID, LostArk::Shared::PLAYER_ID> m_PendingPartyInviteByTargetPlayerId;
	// 플레이어별 최신 전환 실패를 보관한다. 송신 큐가 가득 차면 통지를 미루고 기존 파티 연결은 유지한다.
	unordered_map<SESSION_ID, LostArk::Shared::S2C_PARTY_TRANSFER_RESULT> m_PendingPartyTransferResults;

	// 파티 레이드 입장 투표 상태. struct RAID_ENTRY_PROPOSAL은 위 메서드 선언부에 정의한다.
	vector<RAID_ENTRY_PROPOSAL> m_RaidEntryProposals;
	uint32_t m_iNextRaidEntryProposalId = 1u;

	// Bern에서 승인받은 session을 입장 순서대로 유지하는 콜로세움 대기열이다.
	// 주요 사용처 · CGameRoom::Leave(GameRoom_Admission.cpp), CGameRoom::Handle_ColosseumQueueJoin(GameRoom_Inventory.cpp)
	struct COLOSSEUM_QUEUE_ENTRY
	{
		SESSION_ID iSessionId = INVALID_SESSION_ID;
		uint32_t iRequestSequence = 0u;
	};

	vector<COLOSSEUM_QUEUE_ENTRY> m_ColosseumQueue;
	bool m_bColosseumTransferPending = false;
	uint32_t m_iColosseumRetryTick = 0u;
	uint64_t m_iColosseumMatchId = 0u;
	LostArk::Shared::COLOSSEUM_MATCH_PHASE m_eColosseumPhase = LostArk::Shared::COLOSSEUM_MATCH_PHASE::RECRUITING;
	uint8_t m_iColosseumWinnerTeam = 255u;
	uint32_t m_iColosseumRevision = 1u;
	array<uint32_t, 2> m_ColosseumTeamPartyIds{};
	enum class COLOSSEUM_TACTIC : uint8_t
	{
		WAIT,
		ENGAGE,
		REPOSITION,
		RETREAT,
		EVADE,
		RECOVER
	};

	// 사용처 · CGameRoom::Transfer_ColosseumMatchTo(GameRoom_Colosseum.cpp)
	struct COLOSSEUM_MERCENARY_RUNTIME final
	{
		float fThinkElapsed = 0.f;
		float fSenseElapsed = 0.f, fDecisionInterval = .2f, fThreatAgeSeconds = 0.f;
		uint32_t iSequence = 0u;
		// 경기가 소유하는 입장 시각이므로 플레이어 부활·전술 초기화 뒤에도 유지한다.
		optional<uint32_t> iLastAltVAdmissionTick;
		uint64_t iRandomState = 0u;
		vector<LostArk::Shared::SKILL_ID> AvailableSkills;
		array<LostArk::Shared::SKILL_ID, 3> RecentSkills{};
		size_t iRecentSkillCursor = 0u;
		LostArk::Shared::SKILL_ID iLastSkillId = LostArk::Shared::INVALID_SKILL_ID;
		LostArk::Shared::NET_ENTITY_ID iTargetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		uint32_t iTargetSelectedTick = 0u, iTacticUntilTick = 0u;
		uint32_t iNextAttackTick = 0u, iNextEvadeTick = 0u, iRetreatAllowedTick = 0u;
		uint32_t iLastDamageTick = 0u, iObservedHp = 0u;
		COLOSSEUM_TACTIC eTactic = COLOSSEUM_TACTIC::ENGAGE;
		CColosseumThreatAssessment Threats;
		const char* pReason = "Waiting for recruitment";
	};

	map<LostArk::Shared::PLAYER_ID, COLOSSEUM_MERCENARY_RUNTIME> m_ColosseumMercenaries;
	unordered_map<SESSION_ID, uint32_t> m_ColosseumRecruitSequences;
	vector<SESSION_ID> m_ColosseumSessions;
	uint32_t m_iColosseumPhaseStart = 0u, m_iColosseumPhaseEnd = 0u;
	uint32_t m_iColosseumScores[2]{};
	uint32_t m_iColosseumKillSequence = 0u;
	vector<LostArk::Shared::COLOSSEUM_KILL_EVENT> m_ColosseumRecentKills;
	uint32_t m_iColosseumQueueDeadline = 0u, m_iColosseumQueueBroadcastTick = 0u;
	array<uint8_t, 2> m_ColosseumInitialHumans{};
	GATE_PROGRESS_STATE m_GateProgress;
	CArenaAssemblyCountdown m_ArenaAssembly;
	vector<SERVER_MVP_LEDGER_ROW> m_GateMvpLedger;
	uint32_t m_iNextGateProposalId = 1u;

	// 월드·공간 시스템과 세대 보관 멤버는 simulation별로 소유한다.
	// 불변 catalog 객체는 공유할 수 있지만 active·예약 상태는 방마다 따로 보관한다.
	LostArk::Shared::WORLD_ID m_eWorldId = LostArk::Shared::WORLD_ID::END;
	CWorldBootstrap m_WorldBootstrap;
	CGameplayCatalogGenerations m_GameplayCatalog;
	// 수치 Stage 성공 시 entry snapshot과 원본→대체 catalog 소유권을 예약한다. Commit 또는 Abort가 소비/해제한다.
	vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY> m_StagedNumericEntries;
	vector<pair<shared_ptr<const CGameplayCatalog>, shared_ptr<const CGameplayCatalog>>> m_StagedNumericCatalogRemaps;
	// 아이템·탈것·칭호·보상 정의는 룸 생성 시 읽는다. gameplay 세대의 수치 교체와 별도 객체다.
	CItemCatalog m_ItemCatalog;
	CVehicleCatalog m_VehicleCatalog;
	CHonorTitleCatalog m_HonorTitleCatalog;
	CValtanClearRewards m_ValtanClearRewards;
	CServerNavigation m_ServerNavigation;
	CServerCollisionSystem m_ServerCollisionSystem;
	CServerTriggerSystem m_ServerTriggerSystem;

	// 사용처 · CGameRoom::Spawn_MaharakaWaterpangAI(GameRoom_MaharakaAI.cpp)
	struct MAHARAKA_WATERPANG_AI final
	{
		uint32_t iSlot = 0u, iSequence = 0u, iNextThinkTick = 0u, iNextMoveTick = 0u, iNextShotTick = 0u,
				 iSkillSlot = 0u;
	};

	map<LostArk::Shared::PLAYER_ID, MAHARAKA_WATERPANG_AI> m_MaharakaWaterpangAI;
	LostArk::Shared::PLAYER_ID m_iNextWaterpangAIPlayerId = 0x90000000u;
	uint32_t m_iWaterpangAIRetryTick = 0u;
	LostArk::Shared::MAHARAKA_AI_TUNING m_MaharakaAITuning;
	bool m_bMaharakaAITuningLoaded = false;
	// 방 전체의 워터팡 시작 연출을 빈 방이 될 때까지 보관해 늦은 입장에도 전달한다.
	optional<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY> m_MaharakaWaterpangIntro;

	// 워터팡 발사부터 소멸까지의 물줄기 상태다. 이미 맞은 대상을 기억해 중복 피격을 막는다.
	// 사용처 · CGameRoom::Try_StartMaharakaWaterGunSkill(GameRoom_PartyWorld.cpp), CGameRoom::Update_MaharakaWaterGunShots(GameRoom_PartyWorld.cpp)
	struct MAHARAKA_WATERGUN_SHOT final
	{
		LostArk::Shared::PLAYER_ID iOwnerId = 0;
		uint32_t iSkillId = 0u;
		uint32_t iSpawnTick = 0u;
		uint32_t iProjectileIndex = 0u;
		LostArk::Shared::COMBAT_OBJECT_ID iVisualObjectId = LostArk::Shared::INVALID_COMBAT_OBJECT_ID;
		LostArk::Shared::NET_ENTITY_ID iSourceNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		float fAimDistanceM = 0.f;
		bool bLaunched = false;
		bool bSpent = false;
		float fX = 0.f, fY = 0.f, fZ = 0.f;
		float fDirX = 0.f, fDirZ = 1.f;
		float fTravelM = 0.f;
		float fReachM = 0.f;
		vector<LostArk::Shared::PLAYER_ID> Struck;
	};

	vector<MAHARAKA_WATERGUN_SHOT> m_MaharakaWaterGunShots;
	// Debug 폭포·물대포 재생은 다음 요청으로 교체하며 늦은 입장에도 전달하도록 보관한다.
	optional<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY> m_MaharakaWaterpangDebugEvent;
	CSpawnGroupBootstrap m_SpawnGroupBootstrap;
	CSpawnGroupRuntime m_SpawnGroupRuntime;
	CKoukuMarioRuntime m_KoukuMario;
	mt19937 m_EquipmentUpgradeRandom{random_device{}()};

	// 사용처 · CGameRoom::Spawn_KoukuCardRainSoldiers(GameRoom_KoukuMiniGames.cpp)
	struct KOUKU_CARD_RAIN_SOLDIER_STATE final
	{
		LostArk::Shared::NET_ENTITY_ID ownerId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		uint32_t patternSequence = 0u, expiresAt = 0u;
	};
	void Begin_KoukuBingoDuration(
		const SERVER_WORLD_ENTITY& owner, const BOSS_PATTERN_MECHANIC_TRIGGER& trigger, uint32_t tick);
	void Stop_KoukuBingoDuration(bool clearBoard);
	void Activate_KoukuBingoBoard(uint32_t tick);

	map<LostArk::Shared::NET_ENTITY_ID, KOUKU_CARD_RAIN_SOLDIER_STATE> m_KoukuCardRainSoldiers;
	KOUKU_CARD_MAZE_ROOM_STATE m_KoukuCardMaze;
	KOUKU_BINGO_ROOM_STATE m_KoukuBingo;

	CPlayerSkillSystem m_PlayerSkillSystem;
	CCombatObjectRuntime m_CombatObjectRuntime;
	CMonsterBrain m_MonsterBrain;
	CNpcBehaviorRuntime m_NpcBehaviorRuntime;
	CValtanBrain m_ValtanBrain;
	CKoukuSaydonBrain m_KoukuSaydonBrain;
	unique_ptr<CValtanBrain> m_DependentValtanBrain = make_unique<CValtanBrain>();
	VALTAN_DECISION_TRACE_REVISION_STATE m_ValtanDecisionTraceRevision;
	CEstherSkillSystem m_EstherSkillSystem;
	CWorldDestructionBootstrap m_WorldDestructionBootstrap;
	CWorldDestructionRuntime m_WorldDestructionRuntime;

	// 주요 사용처 · CGameRoom::Broadcast_WorldSnapshot(GameRoom_Replication.cpp), CGameRoom::Apply_WorldPickupDestruction(GameRoom_WorldDestruction.cpp)
	struct WORLD_PICKUP_RUNTIME final
	{
		WORLD_PICKUP_DESCRIPTOR Descriptor;
		LostArk::Shared::WORLD_PICKUP_SNAPSHOT Snapshot;
	};

	vector<WORLD_PICKUP_RUNTIME> m_WorldPickups;
	uint32_t m_iWorldPickupEncounterEpoch = 0u;
	// 전투 중 기둥을 다시 세우고 부술 수 있도록 가역 상태를 소유한다.
	CEncounterPropRuntime m_EncounterPropRuntime;
	// 주 Valtan 사망 시 despawn 전에 클리어를 기록한다. 마지막 플레이어 이탈의 방 초기화에서 해제한다.
	bool m_bValtanRaidCleared = false;
	// 기둥 시험의 생성 후 일괄 파괴 예약 tick과 대기 플래그다. 제품의 stage별 슬롯 파괴와 별도로 유지한다.
	uint32_t m_iPillarTestBreakTick = 0u;
	bool m_bPillarTestCycleArmed = false;
	// 룸이 실제 월드 개체 값을 소유한다. vector 변경을 넘겨 개별 원소 포인터를 계속 보관할 수는 없다.
	vector<SERVER_WORLD_ENTITY> m_WorldEntities;
	// 유효한 simulation 단계 시작에서 비우고 그 Tick의 snapshot에 담을 피해 event를 소유한다.
	// snapshot 없이 조기 중단하면 전송을 보장하지 않으며 별도 재송신 원장은 아니다.
	vector<LostArk::Shared::DAMAGE_EVENT> m_TickDamageEvents;
	// 명령 처리 중 만든 회복/피해 표시를 위 목록의 clear와 분리해 보관한다.
	// simulation 시작 뒤 wire 개수 상한까지 옮기고 원본을 비운다. 상한 초과 항목의 전송은 보장하지 않는다.
	vector<LostArk::Shared::DAMAGE_EVENT> m_PendingCommandDamageEvents;
	vector<LostArk::Shared::BOSS_COMBAT_EVENT> m_TickBossCombatEvents;
	string m_strStatus;
	// 최초 runtime 실패를 따로 보관한다. 일반 status는 이후 달라질 수 있으며 ready false는 정상 Tick을 중단한다.
	SERVER_ROOM_RUNTIME_FAILURE m_RuntimeFailure;
	bool m_isReady = false;

	LostArk::Shared::PLAYER_ID m_iNextPlayerId = 1;
	LostArk::Shared::NET_ENTITY_ID m_iNextNetEntityId = 100;
	// 유효한 simulation 단계가 계산하는 서버 tick이다. 0을 건너뛰며 Tick 호출 횟수 계측과 일치한다고 가정하지 않는다.
	uint32_t m_iServerTick = 0;
	uint64_t m_iNextWorldDestructionEventSequence = 1u;
	uint64_t m_iNextBossCombatEventSequence = 1u;
	// 구 HP 임계 시험의 잔여 상태는 초기화·배타 검사에 남아 있다. 현재 HP 구명령은 거절한다.
	// preset sequence와 stable-ID 패턴 receipt를 나눠 서로 다른 요청의 재전송을 판정한다.
	uint32_t m_iValtanTestArmedHealthBar = 0;
	unordered_map<SESSION_ID, uint32_t> m_ValtanTestSequenceBySessionId;

	// 사용처 · CGameRoom::Evaluate_ValtanTest(GameRoom_ValtanTest.cpp)
	struct VALTAN_PATTERN_ID_COMMAND_RECEIPT final
	{
		LostArk::Shared::C2S_VALTAN_TEST_REQUEST Request;
		LostArk::Shared::VALTAN_TEST_RESULT Result = LostArk::Shared::VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST;
		uint32_t iCurrentHealthBar = 0u;
		// 현재 시험이 끝나도 마지막 lifecycle을 보관해, QUEUED 요청의 같은 재시도에 완료 상태까지 응답한다.
		optional<LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE> LastLifecycle;
	};

	// stable-ID Play/Restart의 원문과 결과를 보관한다. 완전히 같은 재시도에만 결과를 재사용한다.
	unordered_map<SESSION_ID, VALTAN_PATTERN_ID_COMMAND_RECEIPT> m_ValtanPatternIdTestSequenceBySessionId;

	// 사용처 · CGameRoom::Evaluate_ValtanPatternFlowStart(GameRoom_ValtanTest.cpp), CGameRoom::Evaluate_ValtanPatternFlowStopAfterCurrent(GameRoom_ValtanTest.cpp)
	struct VALTAN_PATTERN_FLOW_COMMAND_RECEIPT final
	{
		uint32_t iSequence = 0u;
		uint32_t iRoomFlowEpoch = 0u;
		string strFlowId;
		string strFlowRevision;
		string strRequestIdentity;
		LostArk::Shared::GameplayDataRevision PinnedDefinitionRevision{};
		LostArk::Shared::VALTAN_PATTERN_FLOW_RESULT eResult =
			LostArk::Shared::VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW;
		string strReason;
		// 동일 Start 재시도는 COMPLETED_HOLD 이후에도 마지막 lifecycle을 돌려주며 새 실행을 만들지 않는다.
		optional<LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE> LastLifecycle;
	};

	unordered_map<SESSION_ID, VALTAN_PATTERN_FLOW_COMMAND_RECEIPT> m_ValtanPatternFlowStartSequenceBySessionId;
	unordered_map<SESSION_ID, VALTAN_PATTERN_FLOW_COMMAND_RECEIPT> m_ValtanPatternFlowControlSequenceBySessionId;

	// 사용처 · CGameRoom::Leave(GameRoom_Admission.cpp), CGameRoom::Flush_KoukuSaydonPatternTestLifecycle(GameRoom_KoukuTest.cpp)
	struct TARGETED_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE final
	{
		SESSION_ID iSessionId = INVALID_SESSION_ID;
		LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE Message;
	};

	uint32_t m_iNextKoukuSaydonPatternTestEpoch = 1u;

	// 쿠크 도구에서 조각으로 전달한 초안의 수신 상태를 방에 보관한다. 오프셋과 전체 분량을 확인해 하나의 요청으로 조립한다.
	struct KOUKU_DRAFT_UPLOAD final
	{
		uint32_t iRequestSequence = 0u, iTotalBytes = 0u;
		uint64_t iStartedAtMs = 0u;
		LostArk::Shared::GameplayDataRevision RowsRevision{};
		string Rows;
	};

	unordered_map<SESSION_ID, KOUKU_DRAFT_UPLOAD> m_KoukuDraftUploads;
	KOUKUSAYDON_PATTERN_TEST_STATE m_KoukuSaydonPatternTest;
	shared_ptr<const CGameplayCatalog> m_pKoukuPublishedProductGeneration;
	unordered_map<SESSION_ID, KOUKUSAYDON_PATTERN_TEST_RECEIPT> m_KoukuSaydonPatternTestReceiptBySessionId;
	vector<TARGETED_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE> m_PendingKoukuSaydonPatternTestLifecycle;

	// 사용처 · CGameRoom::Evaluate_ValtanTest(GameRoom_ValtanTest.cpp), CGameRoom::Flush_ValtanPatternIdTestLifecycle(GameRoom_ValtanPatternPlayback.cpp)
	struct TARGETED_VALTAN_TEST_LIFECYCLE final
	{
		SESSION_ID iSessionId = INVALID_SESSION_ID;
		LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE Message;
	};

	uint32_t m_iNextValtanTestEpoch = 1u;
	vector<TARGETED_VALTAN_TEST_LIFECYCLE> m_PendingValtanTestLifecycle;

	// 사용처 · CGameRoom::Flush_ValtanPatternFlowLifecycle(GameRoom_ValtanTest.cpp)
	struct TARGETED_VALTAN_PATTERN_FLOW_LIFECYCLE final
	{
		SESSION_ID iSessionId = INVALID_SESSION_ID;
		LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE Message;
	};

	uint32_t m_iNextValtanPatternFlowEpoch = 1u;
	vector<TARGETED_VALTAN_PATTERN_FLOW_LIFECYCLE> m_PendingValtanPatternFlowLifecycle;
	VALTAN_PATTERN_ID_TEST_STATE m_ValtanPatternIdTest;
	CValtanNextPatternRuntime m_ValtanNextPattern;
	VALTAN_PATTERN_FLOW_TEST_STATE m_ValtanPatternFlowTest;
	VALTAN_TIMELINE_TEST_STATE m_ValtanTimelineTest;
	VALTAN_FIGHT_PAGE_START_STATE m_ValtanFightPageStart;

private:
	// GameRoom_BossStageActions.cpp
	static bool Admit_GrabSlamGround(
		const SERVER_PLAYER& player,
		const SERVER_WORLD_ENTITY& boss,
		const CServerNavigation& navigation,
		const CServerCollisionSystem& collision,
		SERVER_NAV_POINT& landing,
		const float maximumCorrectionM,
		const float maximumHeightDifferenceM,
		const float offsetX,
		const float offsetZ,
		const float desiredX,
		const float desiredZ,
		float& bestDistanceSquared,
		const float x,
		const float z);
	static bool Reject_BossPlayerBindGround(
		const SERVER_PLAYER& player,
		SERVER_NAV_POINT& ground,
		string& status,
		const bool activeBallistic,
		const float referenceY,
		bool& sampled,
		const char* reason);
	static bool Matches_EligibleTargets(
		const SERVER_WORLD_ENTITY& boss, const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry);
	static std::ptrdiff_t Count_EligibleTargets(
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries, const SERVER_WORLD_ENTITY& boss);
	static size_t Remove_PreviousTarget(vector<SERVER_PLAYER*>& entries, const SERVER_WORLD_ENTITY& boss);
	static auto Find_ClosestToBoss(vector<SERVER_PLAYER*>& entries, const SERVER_WORLD_ENTITY& boss);
	static bool Is_CloserToBoss(const SERVER_WORLD_ENTITY& boss, const SERVER_PLAYER* left, const SERVER_PLAYER* right);

	// GameRoom_Colosseum.cpp
	static bool Reject_ColosseumMatch(string& status, const char* reason);
	static bool Has_EntryVote(vector<RAID_ENTRY_PROPOSAL>& entries, const SERVER_PLAYER& source);
	static auto Find_StagedTeamPlayer(vector<STAGED_PLAYER_ENTRY>& entries, uint8_t team);
	static bool Has_OverlappingSpawn(map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries, SERVER_NAV_POINT& point);
	bool Is_EligibleEnemy(SERVER_PLAYER& merc, const SERVER_PLAYER& other);
	bool Is_AltVReady(COLOSSEUM_MERCENARY_RUNTIME& runtime, const PLAYER_SKILL_DEFINITION& skill);
	bool Try_ColosseumSkill(
		COLOSSEUM_MERCENARY_RUNTIME& runtime,
		SERVER_PLAYER& merc,
		const PLAYER_SKILL_DEFINITION& skill,
		float x,
		float z);
	bool Move_ColosseumMercenary(
		COLOSSEUM_MERCENARY_RUNTIME& runtime, SERVER_PLAYER& merc, const SERVER_NAV_POINT& point);
	bool Choose_ColosseumPosition(
		const uint32_t playerId,
		COLOSSEUM_MERCENARY_RUNTIME& runtime,
		SERVER_PLAYER& merc,
		const float risk,
		const SERVER_PLAYER*& enemy,
		float& preferredRange,
		bool escape,
		bool retreat,
		float radius,
		float speed,
		SERVER_NAV_POINT& out);
	pair<float, float> Score_ColosseumPosition(
		const uint32_t playerId,
		COLOSSEUM_MERCENARY_RUNTIME& runtime,
		SERVER_PLAYER& merc,
		const SERVER_PLAYER*& enemy,
		float& preferredRange,
		bool& escape,
		bool& retreat,
		float& speed,
		const SERVER_NAV_POINT& point);
	bool Choose_ColosseumDodge(
		float& seconds,
		const uint32_t playerId,
		COLOSSEUM_MERCENARY_RUNTIME& runtime,
		SERVER_PLAYER& merc,
		const float risk,
		const SERVER_PLAYER*& enemy,
		float& preferredRange,
		const PLAYER_SKILL_DEFINITION& skill,
		SERVER_NAV_POINT& aim,
		bool& releaseHold);

	// GameRoom_GateProgress.cpp
	bool Has_MissingVoter(vector<LostArk::Shared::PLAYER_ID>& entries);
	auto Remove_GuideVoters(vector<LostArk::Shared::PLAYER_ID>& entries);
	bool Matches_GuideVoters(const LostArk::Shared::PLAYER_ID id);
	static bool Is_KoukuGateThreeBoss(const SERVER_WORLD_ENTITY& boss);
	static bool Is_ValtanEntryBoss(const SERVER_WORLD_ENTITY& boss);

	// GameRoom_Guide.cpp
	static bool Send_GuideMessage(
		const shared_ptr<CClientSession>& ownerSession,
		LostArk::Shared::PACKET_TYPE kind,
		const LostArk::Shared::S2C_GUIDE_PROMPT& message);
	void Publish_GuideTrace(
		GUIDE_RUNTIME& state,
		SERVER_PLAYER& guide,
		const SERVER_PLAYER& anchor,
		float& evaluatedThreat,
		bool& survivalOverride);
	float Calculate_GuideDanger(SERVER_PLAYER& guide, float x, float z);
	bool Is_GuidePathSafe(SERVER_PLAYER& guide, const SERVER_NAV_POINT& goal, float currentRisk);
	bool Matches_ExpiredTriggers(
		auto& anchor, auto& category, GUIDE_PROMPT_OCCURRENCE& queued, const GUIDE_TRIGGER*& best, const string& id);
	size_t Remove_ExpiredTriggers(
		vector<string>& entries,
		auto& anchor,
		auto& category,
		GUIDE_PROMPT_OCCURRENCE& queued,
		const GUIDE_TRIGGER*& best);
	static bool Compare_Priority(const GUIDE_PROMPT_OCCURRENCE& a, const GUIDE_PROMPT_OCCURRENCE& b);

	// GameRoom_GuideThreat.cpp
	float Sample_GuideContactRisk(
		SERVER_PLAYER& probe,
		const uint32_t horizon,
		const CGameplayCatalog*& product,
		const KOUKUSAYDON_PATTERN_TEST_MEMBER& member,
		const SERVER_WORLD_ENTITY* owner);

	// GameRoom_HonorTitle.cpp
	static LostArk::Shared::S2C_SET_HONOR_TITLE_RESULT Commit_SetHonorTitle(
		SERVER_PLAYER& player,
		LostArk::Shared::S2C_SET_HONOR_TITLE_RESULT& result,
		const LostArk::Shared::HONOR_TITLE_RESULT reason);

	// GameRoom_Inventory.cpp
	static auto Find_BagEntry(vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& staged, const string& itemId);
	static auto Find_UnequippedItem(vector<LostArk::Shared::INVENTORY_ITEM_SNAPSHOT>& entries, const string& itemId);
	static void Reply_RestoreCharacter(
		const LostArk::Shared::C2S_RESTORE_CHARACTER& request,
		const shared_ptr<CClientSession>& session,
		const LostArk::Shared::CHARACTER_RESTORE_RESULT verdict,
		const LostArk::Shared::HONOR_TITLE_ID title = LostArk::Shared::INVALID_HONOR_TITLE_ID);
	static auto Find_EntryGuide(auto& entries, const LostArk::Shared::C2S_CONFIRM_NPC_ENTRY& request);
	bool Is_EntryAlreadyStaged(SESSION_ID sid);
	static bool Has_PendingTransfer(deque<SERVER_WORLD_TRANSFER_REQUEST>& entries, SESSION_ID sid);
	void Reject_ColosseumQueue(const SESSION_ID sessionId);
	static size_t Remove_QueuedSession(vector<COLOSSEUM_QUEUE_ENTRY>& entries, const SESSION_ID sessionId);
	bool Is_ColosseumEntryStaged(const SESSION_ID sessionId);
	bool Has_ConflictingParty(auto& playerIter);
	static bool Has_ColosseumVote(vector<RAID_ENTRY_PROPOSAL>& entries, auto& playerIter);
	static bool Has_ReachedTick(const uint32_t tick, uint32_t deadline);

	// GameRoom_KoukuMechanics.cpp
	bool Reject_AlbionAirborne(const char* reason);
	static bool Is_EligibleAlbionPlayer(const SERVER_PLAYER& player);
	SERVER_PLAYER* Find_SelectedAlbionPlayer(SERVER_ALBION_AIRBORNE_STATE& state);
	static bool Contains_BossEntity(vector<SERVER_WORLD_ENTITY>& entries, SERVER_WORLD_ENTITY& boss);
	static bool Compare_MechanicTriggers(
		const KOUKU_PENDING_MECHANIC_TRIGGER& a, const KOUKU_PENDING_MECHANIC_TRIGGER& b);
	static int Get_TriggerPriority(const BOSS_PATTERN_MECHANIC_TRIGGER& t);
	static bool Is_ProtectedUntil(const uint32_t serverTick, const uint32_t until);
	static bool Is_EligibleMechanicPlayer(const SERVER_PLAYER& player);
	static void Mix_TriggerSeed(uint64_t& seed, const uint64_t value);
	static void Order_AlbionTriggers(vector<size_t>& entries, const BOSS_PATTERN_DEFINITION& pattern);

	// GameRoom_KoukuMiniGames.cpp
	static bool Has_CardRainSoldier(
		map<LostArk::Shared::NET_ENTITY_ID, KOUKU_CARD_RAIN_SOLDIER_STATE>& entries,
		LostArk::Shared::NET_ENTITY_ID& ownerId,
		const uint32_t sequence);
	static bool Exceeds_SoldierLimit(uint32_t n);
	static float Sample_UnitInterval(uint32_t& random);
	static auto Find_ClownBox(vector<SERVER_WORLD_ENTITY>& entries, LostArk::Shared::NET_ENTITY_ID id);
	static double Calculate_MarkerDistance(const WORLD_BOOTSTRAP_PLACEMENT*& marker, float x, float z);
	static bool Has_CardMazeRole(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry);
	static float Calculate_DistanceSquared(float x, float z);
	static bool Has_TargetSuit(
		const map<LostArk::Shared::NET_ENTITY_ID, LostArk::Shared::MECHANIC_CARD_SYMBOL>& entries,
		SERVER_PLAYER& player);
	static bool Is_ClownBoxTarget(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry);

	// GameRoom_KoukuPlayerCommands.cpp
	static LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT Reject_Teleport(
		SERVER_PLAYER& player,
		LostArk::Shared::S2C_DEBUG_TELEPORT_TO_POSITION_RESULT& result,
		const LostArk::Shared::DEBUG_TELEPORT_RESULT reason);
	static LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT Reject_MarioJump(
		SERVER_PLAYER& player,
		LostArk::Shared::S2C_DEBUG_MARIO_JUMP_RESULT& result,
		const LostArk::Shared::DEBUG_MARIO_JUMP_RESULT reason);
	bool Is_SameStageGrid(SERVER_PLAYER& player, const float x, const float z);
	static LostArk::Shared::S2C_MARIO_RETURN_RESULT Reject_MarioReturn(
		SERVER_PLAYER& player,
		LostArk::Shared::S2C_MARIO_RETURN_RESULT& result,
		const LostArk::Shared::MARIO_RETURN_RESULT reason);
	static bool Has_ConnectedLane(auto& entries, auto& candidate);
	static bool Is_FinitePosition(const float value);
	static bool Is_MarioLaneExit(auto& entries, SERVER_PLAYER& player);
	static bool Is_MarioLaneArrival(auto& entries, SERVER_PLAYER& player);
	static bool Has_MarioExitLink(auto& entries, SERVER_PLAYER& player);
	static bool Has_NextStageLane(auto& entries, auto& lane);
	static bool Has_HumanAtStage(map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries, uint8_t stage);
	static LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT Reject_MadnessForm(
		SERVER_PLAYER& player,
		LostArk::Shared::S2C_DEBUG_SET_MADNESS_FORM_RESULT& result,
		const LostArk::Shared::DEBUG_MADNESS_FORM_RESULT reason);
	static bool Has_ActiveWorldCue(
		vector<KOUKU_DAMAGEABLE_WORLD_CUE>& entries, LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& message, auto& target);
	static size_t Remove_BossTriggers(vector<KOUKU_PENDING_MECHANIC_TRIGGER>& entries, SERVER_WORLD_ENTITY& boss);
	static bool Is_BombResult(const BOSS_PATTERN_LOGIC_RESULT& result);
	bool Is_EligibleBombTarget(const LostArk::Shared::PLAYER_ID id, const SERVER_PLAYER& player);
	bool Has_EligibleBombTarget(map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries);
	static void Publish_BingoDuration(
		const uint32_t tick,
		KOUKU_BINGO_ROOM_STATE::DURATION& duration,
		const BOSS_PATTERN_LOGIC_WINDOW*& reward,
		KOUKUSAYDON_PATTERN_TEST_MEMBER& member);

	// GameRoom_KoukuRaidFlow.cpp
	static void Send_KoukuRaidState(
		const shared_ptr<CClientSession>& connection, const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& state);
	static void Reject_KoukuRaidRequest(
		const shared_ptr<CClientSession>& connection,
		LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& rejection,
		const char* reason);
	bool Has_MissingRaidPlayer(vector<LostArk::Shared::PLAYER_ID>& entries);
	static bool Is_ActiveRaidPlayer(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& pair);
	static bool Has_HealthBarLoop(const KOUKU_RAID_FLOW_GROUP& group);
	static bool Is_RaidPlayerDefeated(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry);
	static bool Has_InvalidLoopThreshold(
		const vector<KOUKU_RAID_FLOW_GROUP>& entries, const BOSS_RUNTIME_PROFILE*& primaryProfile);
	static bool Is_PendingArrival(const KOUKU_RAID_ARRIVAL& arrival);

	// GameRoom_KoukuSimulation.cpp
	static bool Is_MechanicComplete(const KOUKUSAYDON_PATTERN_TEST_MEMBER& value);

	// GameRoom_KoukuTargeting.cpp
	static float Sample_PursuitSeed(
		SERVER_WORLD_ENTITY& boss,
		const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
		KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window,
		uint32_t ordinal);
	static bool Is_EligibleMechanicTarget(const SERVER_PLAYER& player);
	bool Spawn_BombVisual(
		SERVER_WORLD_ENTITY& boss,
		const BOSS_PATTERN_DEFINITION& pattern,
		const CGameplayCatalog& catalog,
		const uint32_t serverTick,
		const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
		const string& visualId,
		const uint32_t lifeMs,
		const uint32_t birthTick,
		LostArk::Shared::COMBAT_OBJECT_ID& objectId);
	static auto Find_CurrentTarget(
		map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries, KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window);
	static bool Matches_CurrentTarget(
		KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window,
		const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry);
	static bool Has_EligibleMechanicTarget(map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries);
	SERVER_PLAYER* Find_FacingTarget(const LostArk::Shared::NET_ENTITY_ID id);
	static size_t Remove_ExpiredAttacks(
		vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>& entries, BOSS_COMBAT_OBJECT_DEFINITION& definition);
	static void Advance_TargetDeadline(
		const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
		KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window,
		const uint32_t serverTick);

	// GameRoom_KoukuTest.cpp
	static size_t Remove_ExpiredDrafts(unordered_map<SESSION_ID, KOUKU_DRAFT_UPLOAD>& entries, const uint64_t now);
	static LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_RESULT Reject_KoukuTest(
		LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& outResult,
		const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_RESULT result,
		string reason);
	static bool Is_SameTestRequest(
		const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& left,
		const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST& right);
	static const BOSS_PATTERN_DEFINITION* Find_TestPattern(
		const vector<BOSS_PATTERN_DEFINITION>* definitions, const string& id);
	static bool Is_GateOwner(const string& gate, const string& placement);
	static bool Is_InMarioStage(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& pair);
	static size_t Remove_ExpiredSupport(vector<KOUKU_SCHEDULED_SUPPORT_SURFACE>& entries, const uint32_t serverTick);
	static size_t Remove_MemberSurfaces(
		vector<KOUKU_SCHEDULED_SUPPORT_SURFACE>& entries, KOUKUSAYDON_PATTERN_TEST_MEMBER& member);
	static size_t Remove_TestTriggers(vector<KOUKU_PENDING_MECHANIC_TRIGGER>& entries, SERVER_WORLD_ENTITY*& boss);
	static auto Find_StartingPattern(const vector<BOSS_PATTERN_DEFINITION>& entries, auto& start);
	static size_t Remove_ExpiredWorldPlays(
		vector<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY>& entries, const uint32_t serverTick);
	static bool Is_ExpiredOwner(const weak_ptr<SERVER_WORLD_ENTITY>& owner);
	static bool Is_AvailableMarioPlayer(const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& row);
	static bool Is_MarioEntryComplete(const KOUKUSAYDON_PATTERN_TEST_MEMBER& row);
	static bool Has_FinalMarioExit(auto& entries, const string& sourcePlacementId);
	static bool HasNo_ConnectedLane(auto& entries, auto& lane);
	static bool Is_MemberLaneExit(
		auto& entries, const string& sourcePlacementId, KOUKUSAYDON_PATTERN_TEST_MEMBER& member);
	static bool Is_MemberLaneArrival(
		auto& entries, const string& sourcePlacementId, KOUKUSAYDON_PATTERN_TEST_MEMBER& member);
	static bool Is_ChainEntryComplete(const KOUKUSAYDON_PATTERN_TEST_MEMBER& row);
	static size_t Remove_EndedSurfaces(vector<KOUKU_SCHEDULED_SUPPORT_SURFACE>& entries, const uint32_t serverTick);
	static bool Contains_BossOnSurface(
		const vector<SERVER_NAVIGATION_SUPPORT_SURFACE>& entries, SERVER_WORLD_ENTITY& boss);
	static bool Matches_BossOnSurface(SERVER_WORLD_ENTITY& boss, const SERVER_NAVIGATION_SUPPORT_SURFACE& surface);
	static size_t Remove_MemberWorldPlays(
		vector<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY>& entries, const string& memberId);
	static size_t Remove_MemberSupport(vector<KOUKU_SCHEDULED_SUPPORT_SURFACE>& entries, const string& memberId);
	static bool Has_WorldBodyCue(
		vector<KOUKU_DAMAGEABLE_WORLD_CUE>& entries, LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& play);
	static bool Has_LiveCueOwner(vector<SERVER_WORLD_ENTITY>& entries, auto& cue);
	static void Retire_WorldContact(auto& cue, KOUKUSAYDON_PATTERN_TEST_MEMBER& member);
	static size_t Remove_WorldObject(vector<SERVER_WORLD_ENTITY>& entries, const LostArk::Shared::NET_ENTITY_ID bodyId);
	static size_t Remove_BodyEntity(vector<SERVER_WORLD_ENTITY>& entries, const LostArk::Shared::NET_ENTITY_ID bodyId);
	static size_t Remove_StoppedWorldPlay(
		vector<LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY>& entries, LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& stop);
	static size_t Remove_MemberTriggers(
		vector<KOUKU_PENDING_MECHANIC_TRIGGER>& entries, KOUKUSAYDON_PATTERN_TEST_MEMBER& member);

	// GameRoom_MaharakaAI.cpp
	static bool Has_NearPlayer(vector<SERVER_PLAYER>& entries, SERVER_NAV_POINT& point);
	static bool Has_OverlappingDestination(auto& entries, SERVER_NAV_POINT& point);

	// GameRoom_PartyWorld.cpp
	LostArk::Shared::DEBUG_WORLD_PLAYBACK_RESULT Execute_DebugWorldPlayback(
		const SESSION_ID sessionId, const LostArk::Shared::C2S_DEBUG_WORLD_PLAYBACK& request);
	bool Play_DebugWorldSequence(const bool replay, const string& id);

	// GameRoom_PlayerSimulation.cpp
	bool Is_ClearFloor(SERVER_PLAYER& player, SERVER_NAV_POINT& landing);
	bool Find_NearbyFloor(SERVER_PLAYER& player, SERVER_NAV_POINT& landing, const float maximumDistance);
	bool Is_FloorSupported(SERVER_PLAYER& player, SERVER_NAV_POINT& surface, const float px, const float pz);
	bool Owns_LivePatternOccurrence(const LostArk::Shared::NET_ENTITY_ID ownerEntityId, const uint32_t patternSequence);
	static bool Has_LiveOwnerPattern(
		vector<SERVER_WORLD_ENTITY>& entries,
		const LostArk::Shared::NET_ENTITY_ID ownerEntityId,
		const uint32_t patternSequence);

	// GameRoom_ValtanGhost.cpp
	static const BOSS_PATTERN_DEFINITION* Find_GhostFinale(const vector<BOSS_PATTERN_DEFINITION>* patterns);
	bool Has_GhostSpawnClearance(
		SERVER_WORLD_ENTITY& boss, const BOSS_RUNTIME_PROFILE* profile, const SERVER_NAV_POINT& center);
	static bool Has_PortalRunner(vector<SERVER_WORLD_ENTITY>& entries, SERVER_WORLD_ENTITY& boss);
	const BOSS_PATTERN_FINALE* Find_DependentFinale(const SERVER_WORLD_ENTITY& owner);
	static std::ptrdiff_t Count_AuxiliaryBosses(vector<SERVER_WORLD_ENTITY>& entries, SERVER_WORLD_ENTITY& owner);
	bool Has_DependentSpawnClearance(
		SERVER_WORLD_ENTITY& owner, const BOSS_RUNTIME_PROFILE* ghostProfile, const SERVER_NAV_POINT& center);

	// GameRoom_ValtanPatternPlayback.cpp
	LostArk::Shared::VALTAN_TEST_RESULT Evaluate_ValtanControlRequest(
		const SESSION_ID sessionId,
		const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request,
		uint32_t& outCurrentHealthBar);
	static auto Find_ManagedPattern(
		const vector<BOSS_PATTERN_DEFINITION>& entries, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request);
	static auto Find_ActivePattern(const vector<BOSS_PATTERN_DEFINITION>& entries, SERVER_WORLD_ENTITY& boss);

	// GameRoom_ValtanSimulation.cpp
	static bool Has_ActiveCombatObject(
		const vector<SERVER_COMBAT_OBJECT>& entries,
		SERVER_WORLD_ENTITY& entity,
		const string& previousPatternId,
		const uint32_t previousPatternSequence);
	static const BOSS_PATTERN_DEFINITION* Find_PreviousPatternFinale(
		const string& previousPatternId, const vector<BOSS_PATTERN_DEFINITION>*& definitions);
	void Take_ValtanStageMotionMotionStep(
		SERVER_WORLD_ENTITY& entity, const bool portalTargetRush, const float targetX, const float targetZ);

	// GameRoom_ValtanTest.cpp
	LostArk::Shared::VALTAN_TEST_RESULT Evaluate_ValtanTestRequest(
		const SESSION_ID sessionId,
		const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request,
		uint32_t& currentHealthBar,
		const bool isPatternIdPlay,
		const bool isPatternIdRestart,
		const bool isPatternIdCommand,
		bool& shouldStorePatternIdReceipt);
	static LostArk::Shared::VALTAN_TEST_RESULT Reject_ValtanPredecessor(
		const bool isPatternIdRestart, const LostArk::Shared::VALTAN_TEST_RESULT ordinary);
	static auto Find_RequestedPattern(
		const vector<BOSS_PATTERN_DEFINITION>& entries, const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request);
	static auto Find_PendingLifecycle(
		vector<TARGETED_VALTAN_TEST_LIFECYCLE>& entries,
		const SESSION_ID sessionId,
		const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request);
	static auto Find_FlowPattern(
		const vector<BOSS_PATTERN_DEFINITION>& entries, const LostArk::Shared::VALTAN_PATTERN_FLOW_SLOT_WIRE& slot);
	static bool Match_SlotPattern(const string& patternId, const LostArk::Shared::VALTAN_PATTERN_FLOW_SLOT_WIRE& slot);
	static bool Append_ArenaTransition(
		const CWorldDestructionRuntime& runtime,
		const uint32_t requestTick,
		auto& staged,
		map<string, size_t>& stagedIndexByGroupId,
		const WORLD_DESTRUCTION_TRANSACTION& transaction);
	static uint32_t Get_NextTransitionSequence(uint32_t& triggerSequence);
	static bool Append_ArenaStage(
		const CWorldDestructionRuntime& runtime,
		const SERVER_WORLD_ENTITY& boss,
		const uint32_t requestTick,
		string& status,
		auto& staged,
		map<string, size_t>& stagedIndexByGroupId,
		uint32_t& triggerSequence,
		const WORLD_DESTRUCTION_ACTION_TUPLE& action,
		const char* label);
	static auto Find_TimelinePattern(
		const vector<BOSS_PATTERN_DEFINITION>& entries, const VALTAN_TIMELINE_PATTERN_ACTION& action);
	void Fail_ValtanTimelineRow(SERVER_WORLD_ENTITY& boss, const char* reason);
	static std::ptrdiff_t Count_HealthBarPatterns(
		const vector<BOSS_PATTERN_DEFINITION>& entries, const VALTAN_TIMELINE_ROW& row);
	static bool Append_PinnedRevision(
		vector<LostArk::Shared::GameplayDataRevision>& outRevisions,
		const LostArk::Shared::GameplayDataRevision& active,
		const LostArk::Shared::GameplayDataRevision& revision);

	// GameRoom_VehicleRiding.cpp
	static LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT Commit_SetVehicleRiding(
		SERVER_PLAYER& player,
		LostArk::Shared::S2C_SET_VEHICLE_RIDING_RESULT& result,
		const LostArk::Shared::VEHICLE_RIDING_RESULT reason);
	bool Resolve_VehicleGround(SERVER_PLAYER& player, SERVER_NAV_POINT& landing, const SERVER_NAV_POINT& candidate);

	// GameRoom_WorldDestruction.cpp
	static bool Append_WallPair(
		auto& stagedPairs,
		map<string, size_t>& stagedIndexByGroupId,
		const uint32_t epoch,
		const uint32_t resetTick,
		const WORLD_DESTRUCTION_TRANSACTION& transaction);
	static std::ptrdiff_t Count_Monsters(const vector<SERVER_WORLD_ENTITY>& entries, const string& spawnGroupId);

	// GameRoom_WorldEntities.cpp
	bool Is_SpawnPointWalkable(
		const SERVER_NAV_POINT& anchor,
		const BOSS_COMBAT_OBJECT_VOLLEY& volley,
		const float centerX,
		const float centerZ,
		float& outY);

public:
	// ServerApp의 시작·개인 방·콜로세움 준비가 월드와 선택적 초기 세대를 전달한다.
	// 취소 atomic 포인터는 생성 호출 동안만 차용한다. 필수 로드 실패 객체는 Is_Ready가 false이고 Get_Status로 확인한다.
	// 실패 전 만든 멤버는 객체가 소유하며, ready 확정 뒤 가이드 부가 초기화 실패는 룸 전체 준비를 취소하지 않는다.
	explicit CGameRoom(
		LostArk::Shared::WORLD_ID worldId,
		shared_ptr<const CGameplayCatalog> initialGameplayGeneration = {},
		const atomic_bool* pPreparationCancelled = nullptr);
};

NS_END
