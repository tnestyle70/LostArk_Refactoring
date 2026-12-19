#pragma once

#include "Client_StdDefines.h"

// 예전 빌드 스크립트의 매크로를 같은 발탄 패턴 테스트 설정으로 해석한다.
#if defined(LOSTARK_VALTAN_AUDITION_SERVICE_HARNESS) && !defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
#define LOSTARK_VALTAN_TEST_SERVICE_HARNESS
#endif

// 발탄 단일 패턴의 Server 시험 재생·재시작·다음 패턴 예약 요청과 승인 상태를 관리하는 서비스를 선언한다.

#include "GameplayDataRevision.h"
#include "Network/PacketMessages.h"
#include "ValtanPatternSoundCueDocument.h"

#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)

#endif

NS_BEGIN(Client)

enum class VALTAN_PATTERN_TEST_STATE : uint8_t
{
	IDLE,
	REQUEST_PENDING,
	/* The exact Restart request may already have committed on the Server, but
	   neither its verdict nor replacement lifecycle arrived before the bound.
	   Keep the request/fallback identity and permit only an exact retry. */
	RESTART_UNCONFIRMED,
	QUEUED,
	ACTIVE,
	COMPLETED,
	REJECTED,
	ABORTED,
	END
};

// ValtanBossTool.cpp의 CValtanBossTool::Start_FlowAtSlot에서 지역 선언에 쓰는 형식이다.
struct VALTAN_PATTERN_TEST_SNAPSHOT final
{
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_ActionBar
	// 발탄 단일 패턴 test 명령이 진행 중인 상태인지 확인한다.
	bool Is_InFlight() const
	{
		return VALTAN_PATTERN_TEST_STATE::REQUEST_PENDING == eState ||
			   VALTAN_PATTERN_TEST_STATE::RESTART_UNCONFIRMED == eState ||
			   VALTAN_PATTERN_TEST_STATE::QUEUED == eState || VALTAN_PATTERN_TEST_STATE::ACTIVE == eState;
	}
	VALTAN_PATTERN_TEST_STATE eState = VALTAN_PATTERN_TEST_STATE::IDLE;
	uint32_t iRequestSequence = 0u;
	uint64_t iWorldInboundGeneration = 0u;
	uint32_t iRoomTestEpoch = 0u;
	uint32_t iObservedPatternSequence = 0u;
	LostArk::Shared::GameplayDataRevision PinnedDefinitionRevision{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedPatternSoundSourceReceipt{};
	bool isPresentationRevisionAvailable = false;
	string strConsumerId;
	string strBossPlacementId;
	string strPatternId;
	string strStatus;
};

enum class VALTAN_NEXT_PATTERN_STATE : uint8_t
{
	NONE,
	RESERVED,
	WAITING_FOR_PLAYER,
	START_PENDING,
	REJECTED,
	ABORTED,
	END
};

// ValtanBossTool.cpp의 CValtanBossTool::Render_NextPatternCard에서 지역 선언에 쓰는 형식이다.
struct VALTAN_NEXT_PATTERN_SNAPSHOT final
{
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_FlowAtSlot
	// 현재 test이 활성 실행을 보유한 상태인지 판단한다.
	bool Is_Live() const
	{
		return VALTAN_NEXT_PATTERN_STATE::RESERVED == eState ||
			   VALTAN_NEXT_PATTERN_STATE::WAITING_FOR_PLAYER == eState ||
			   VALTAN_NEXT_PATTERN_STATE::START_PENDING == eState;
	}
	VALTAN_NEXT_PATTERN_STATE eState = VALTAN_NEXT_PATTERN_STATE::NONE;
	uint32_t iRequestSequence = 0u;
	uint64_t iWorldInboundGeneration = 0u;
	uint32_t iRoomTestEpoch = 0u;
	uint32_t iPredecessorPatternSequence = 0u;
	uint32_t iExpectedPatternSequence = 0u;
	/* PENDING consumes the Server reservation even when its first tick must
	   wait for a player. Keep that occurrence visible until ACTIVE, but do not
	   send reservation controls against its retired predecessor token. */
	bool bReservationConsumed = false;
	LostArk::Shared::GameplayDataRevision PinnedDefinitionRevision{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedPatternSoundSourceReceipt{};
	bool isPresentationRevisionAvailable = false;
	string strConsumerId;
	string strBossPlacementId;
	string strPatternId;
	string strStatus;
};

enum class VALTAN_NEXT_COMMAND_STATE : uint8_t
{
	NONE,
	WAITING_VERDICT,
	UNCONFIRMED,
	END
};

/* A pending replacement is not the approved reservation. Keep the exact
   payload until a verdict (or matching reservation lifecycle) resolves it;
   an unconfirmed command may only retry this same request identity. */
// ValtanBossTool.cpp의 CValtanBossTool::Render_NextPatternCard에서 지역 선언에 쓰는 형식이다.
struct VALTAN_NEXT_PATTERN_COMMAND final
{
	// 호출 위치 · CValtanPatternTestService::Has_PendingNextCommand
	// 제출한 발탄 test 명령의 서버 응답을 대기 중인지 판단한다.
	bool Is_Pending() const
	{
		return VALTAN_NEXT_COMMAND_STATE::WAITING_VERDICT == eState || VALTAN_NEXT_COMMAND_STATE::UNCONFIRMED == eState;
	}
	VALTAN_NEXT_COMMAND_STATE eState = VALTAN_NEXT_COMMAND_STATE::NONE;
	LostArk::Shared::C2S_VALTAN_TEST_REQUEST Request{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedPatternSoundSourceReceipt{};
	uint64_t iWorldInboundGeneration = 0u;
	uint64_t iSentAtMilliseconds = 0u;
	string strConsumerId;
	string strStatus;
};

#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
/* Only transport, time and other service inputs are replaced. The harness
   exercises Submit/Queue/Clear/Retry/Update and the production state machine. */
// Main.cpp의 VerifyLiveFlowAndReadinessRevalidation에서 bFlowInFlight·bFlowStartPending 필드에 값을 기록한다.
// ValtanPatternTestService.cpp의 CValtanPatternTestService::Is_Connected에서 bConnected 값을 읽는다.
struct VALTAN_TEST_HARNESS_INPUT final
{
	bool bConnected = true;
	bool bSendSucceeds = true;
	bool bFlowInFlight = false;
	bool bFlowStartPending = false;
	bool bLiveBossValid = false;
	bool bLiveBossAlive = true;
	uint32_t iLivePatternSequence = 0u;
	bool bPresentationAvailable = true;
	uint64_t iWorldInboundGeneration = 1u;
	uint64_t iNowMilliseconds = 100u;
	deque<LostArk::Shared::S2C_VALTAN_TEST_RESULT> Results;
	deque<LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE> Lifecycles;
	// 하네스에서 서버로 보냈을 요청을 호출 순서대로 기록한다. 같은 동작의 재시작·재시도를 각각 검증할 수 있다.
	vector<LostArk::Shared::C2S_VALTAN_TEST_REQUEST> SentRequests;
};
#endif

/* The PLAY_PATTERN_ID wire has one result queue. Every authoring tool must go
   through this service so one panel cannot drain another panel's verdict.
   It deliberately reports the Client-local world generation separately from
   the Server roomTestEpoch; the two identities are not interchangeable.
   All methods are called from the Client main thread. */
class CValtanPatternTestService final
{
public:
	static CValtanPatternTestService& Get();

	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Update_PlayPreparation (strPatternId에 pending.patternId 전달)
	bool Submit(
		string_view strConsumerId,
		string_view strBossPlacementId,
		string_view strPatternId,
		const LostArk::Shared::GameplayDataRevision& expectedActiveDefinitionRevision,
		const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& PinnedPatternSoundSourceReceipt,
		string& strOutStatus);
	/* Restart replaces only the exact authoritative ACTIVE or COMPLETED
	   occurrence currently owned by this consumer. The predecessor keeps its
	   immutable revision while replacementActiveDefinitionRevision names the
	   saved Product generation currently active on the Server. It allocates a
	   new wire request identity and never clears an ordered Flow or reserved Next. */
	// 대표 호출 위치 · CValtanPatternTestService::Restart_ActivePattern
	bool Restart_ActivePattern(
		string_view strConsumerId,
		string_view strBossPlacementId,
		string_view strPatternId,
		const LostArk::Shared::GameplayDataRevision& replacementActiveDefinitionRevision,
		const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& ExpectedPatternSoundSourceReceipt,
		string& strOutStatus);
	/* Reuses the same wire identity and predecessor tuple after a bounded
	   ambiguous wait. The Server receipt replays the original verdict. */
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_ActionBar
	bool Retry_UnconfirmedRestart(
		const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& ExpectedPatternSoundSourceReceipt, string& strOutStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_NextPatternCard
	bool Can_QueueNextPattern(
		string_view strBossPlacementId,
		const LostArk::Shared::GameplayDataRevision& expectedDefinitionRevision,
		string& strOutStatus) const;
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Queue_NextServerPattern (반환값을 bQueued에 저장)
	bool Queue_NextPattern(
		string_view strConsumerId,
		string_view strBossPlacementId,
		string_view strPatternId,
		const LostArk::Shared::GameplayDataRevision& expectedDefinitionRevision,
		const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& PinnedPatternSoundSourceReceipt,
		string& strOutStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_NextPatternCard
	bool Clear_NextPattern(string& strOutStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_NextPatternCard
	bool Retry_NextPatternCommand(
		const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& ExpectedPatternSoundSourceReceipt, string& strOutStatus);
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start
	void Update();

	/* Pattern Sound is an independent live source owner.  These queries keep
	   its exact receipt tied to the Client-side occurrence controller even
	   though the Server wire remains gameplay-revision-only. */
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Can_CommitPatternSoundGeneration
	bool Has_PatternSoundMutationBarrier() const;
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Queue_NextPattern
	bool Verify_PatternSoundSourceReceipt(
		const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& CurrentReceipt, string& strOutStatus) const;

	// 소유 객체의 m_Snapshot에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffect_Tool_V2::Update_ValtanServerPatternStatus(Effect_Tool_V2.cpp)
	const VALTAN_PATTERN_TEST_SNAPSHOT& Get_Snapshot() const
	{
		return m_Snapshot;
	}
	// 소유 객체의 m_NextSnapshot에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CValtanBossTool::Render_ActionBar(ValtanBossTool.cpp)
	const VALTAN_NEXT_PATTERN_SNAPSHOT& Get_NextSnapshot() const
	{
		return m_NextSnapshot;
	}
	// 소유 객체의 m_NextCommand에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CValtanBossTool::Render_NextPatternCard(ValtanBossTool.cpp)
	const VALTAN_NEXT_PATTERN_COMMAND& Get_NextCommand() const
	{
		return m_NextCommand;
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_FlowAtSlot
	// m_NextCommand.Is_Pending에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Has_PendingNextCommand() const
	{
		return m_NextCommand.Is_Pending();
	}
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Update
	// 미완료 요청·실행 등으로 다음 프레임에도 test 상태를 확인할 필요가 있는지 판정한다.
	bool Needs_FrameUpdate(bool connected, uint64_t worldGeneration) const
	{
		return Has_PlaybackOwnership() || m_hasRestartFallback ||
			   (!connected && m_Snapshot.iRequestSequence && m_Snapshot.eState != VALTAN_PATTERN_TEST_STATE::ABORTED) ||
			   (m_Snapshot.eState == VALTAN_PATTERN_TEST_STATE::COMPLETED &&
				m_Snapshot.iWorldInboundGeneration != worldGeneration);
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_FlowAtSlot
	// 현재 패턴 실행이나 다음 패턴 예약을 이 서비스가 계속 관리하고 있는지 확인한다.
	bool Has_PlaybackOwnership() const
	{
		return m_Snapshot.Is_InFlight() || m_NextSnapshot.Is_Live() || Has_PendingNextCommand();
	}

#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	/* Existing service tests exercise gameplay identities.  Their compatibility
	   overloads inject one deterministic valid S receipt; receipt-specific
	   tests call the production signatures above. */
	// 대표 호출 위치 · Main.cpp의 VerifyInitialPlayTimeoutsStayBounded (strOutStatus에 F.Status 전달)
	// 하네스가 준비한 의존 수령 정보로 실제 test 제출 오버로드를 호출한다.
	bool Submit(
		string_view strConsumerId,
		string_view strBossPlacementId,
		string_view strPatternId,
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision,
		string& strOutStatus)
	{
		return Submit(
			strConsumerId,
			strBossPlacementId,
			strPatternId,
			ExpectedRevision,
			Harness_PatternSoundReceipt(),
			strOutStatus);
	}
	// 대표 호출 위치 · Main.cpp의 VerifyCompletedRestartReplacesExactHold (strOutStatus에 F.Status 전달)
	// 현재 스냅샷에 고정된 패턴 정의 revision과 하네스 사운드 수령 정보로 재시작 요청을 구성한다.
	bool Restart_ActivePattern(
		string_view strConsumerId, string_view strBossPlacementId, string_view strPatternId, string& strOutStatus)
	{
		return Restart_ActivePattern(
			strConsumerId,
			strBossPlacementId,
			strPatternId,
			m_Snapshot.PinnedDefinitionRevision,
			Harness_PatternSoundReceipt(),
			strOutStatus);
	}
	// 대표 호출 위치 · Main.cpp의 VerifyActiveRestartReplacesExactOccurrence (strOutStatus에 F.Status 전달)
	// 명시한 교체 revision과 하네스 사운드 수령 정보를 전달해 실제 재시작 경로를 실행한다.
	bool Restart_ActivePattern(
		string_view strConsumerId,
		string_view strBossPlacementId,
		string_view strPatternId,
		const LostArk::Shared::GameplayDataRevision& ReplacementRevision,
		string& strOutStatus)
	{
		return Restart_ActivePattern(
			strConsumerId,
			strBossPlacementId,
			strPatternId,
			ReplacementRevision,
			Harness_PatternSoundReceipt(),
			strOutStatus);
	}
	// 호출 위치 · Main.cpp의 VerifyRestartTimeoutKeepsExactRetryIdentity (strOutStatus에 F.Status 전달)
	// 하네스용 의존 수령 정보를 보완해 아직 서버가 확정하지 않은 재시작 요청을 다시 제출한다.
	bool Retry_UnconfirmedRestart(string& strOutStatus)
	{
		return Retry_UnconfirmedRestart(Harness_PatternSoundReceipt(), strOutStatus);
	}
	// 대표 호출 위치 · Main.cpp의 VerifyLiveIdleConsumedPlayerWait (strOutStatus에 F.Status 전달)
	// 하네스용 수령 정보와 다음 대상 패턴을 실제 다음 패턴 예약 경로에 전달한다.
	bool Queue_NextPattern(
		string_view strConsumerId,
		string_view strBossPlacementId,
		string_view strPatternId,
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision,
		string& strOutStatus)
	{
		return Queue_NextPattern(
			strConsumerId,
			strBossPlacementId,
			strPatternId,
			ExpectedRevision,
			Harness_PatternSoundReceipt(),
			strOutStatus);
	}
	// 대표 호출 위치 · Main.cpp의 VerifyFullEchoAndUnexpectedDuplicate (strOutStatus에 F.Status 전달)
	// 대기 중인 다음 패턴의 재시도에 필요한 하네스 수령 정보를 제공한다.
	bool Retry_NextPatternCommand(string& strOutStatus)
	{
		return Retry_NextPatternCommand(Harness_PatternSoundReceipt(), strOutStatus);
	}
	// 호출 위치 · Main.cpp의 Fixture::Fixture
	void Harness_Reset();
	// 호출 위치 · Main.cpp의 VerifySamePatternOccurrencesRemainDistinct
	void Harness_ObserveBoss(bool bBossValid, string_view strPatternId, uint32_t iPatternSequence);
	// 소유 객체의 m_HarnessInput에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	VALTAN_TEST_HARNESS_INPUT& Harness_Input()
	{
		return m_HarnessInput;
	}
	// 호출 위치 · Main.cpp의 VerifyFlowConflictSendRollbackAndExhaustion
	// iSequence 값을 m_iNextRequestSequence에 보관한다.
	void Harness_SetNextRequestSequence(uint32_t iSequence)
	{
		m_iNextRequestSequence = iSequence;
	}
#endif

private:
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	// 대표 호출 위치 · CValtanPatternTestService::Submit
	// 실제 패턴 파일 없이 서비스 계약을 검사할 때 사용할 하네스 전용 사운드 수령 정보를 구성한다.
	static VALTAN_PATTERN_SOUND_SOURCE_RECEIPT Harness_PatternSoundReceipt()
	{
		return {string(64u, 'a'), 1u};
	}
#endif
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Update (bBossValid에 Boss.isValid 전달)
	void Observe_Boss(bool bBossValid, string_view strPatternId, uint32_t iPatternSequence);
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Update (eState에 VALTAN_PATTERN_TEST_STATE::ABORTED 전달)
	void Set_Terminal(VALTAN_PATTERN_TEST_STATE eState, string strStatus);
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Queue_NextPattern
	bool Send_NextCommand(
		LostArk::Shared::C2S_VALTAN_TEST_REQUEST Request,
		string_view strConsumerId,
		const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& PinnedPatternSoundSourceReceipt,
		string& strOutStatus);
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Queue_NextPattern
	bool Prepare_NextCommand(
		string_view strBossPlacementId,
		const LostArk::Shared::GameplayDataRevision& expectedDefinitionRevision,
		LostArk::Shared::C2S_VALTAN_TEST_REQUEST& Request,
		string& strOutStatus) const;
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Apply_ServerResult
	void Accept_NextCommand(uint32_t iRoomTestEpoch, uint32_t iExpectedPatternSequence = 0u);
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Update
	void Apply_ServerResult(const LostArk::Shared::S2C_VALTAN_TEST_RESULT& Result);
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Update
	void Apply_ServerLifecycle(const LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE& Lifecycle);
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Apply_ServerLifecycle
	bool Apply_NextLifecycle(const LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE& Lifecycle);
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Apply_NextLifecycle
	void Promote_NextPattern();
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Update
	void Abort_WorldSession(const string& strReason);
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Submit
	void Advance_RequestSequence();
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Submit
	uint64_t Now_Milliseconds() const;
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Submit
	bool Is_Connected() const;
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Submit
	uint64_t World_InboundGeneration() const;
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Submit
	bool Is_FlowInFlight() const;
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Prepare_NextCommand
	bool Is_FlowStartPending() const;
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Prepare_NextCommand
	bool Read_LivePatternSequence(uint32_t& iOutPatternSequence) const;
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Apply_NextLifecycle (Revision에 Lifecycle.PinnedDefinitionRevision 전달)
	bool Is_PresentationAvailable(const LostArk::Shared::GameplayDataRevision& Revision) const;
	// 대표 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Submit
	bool Send_Request(const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& Request);
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Update
	bool Consume_Result(LostArk::Shared::S2C_VALTAN_TEST_RESULT& Result);
	// 호출 위치 · ValtanPatternTestService.cpp의 CValtanPatternTestService::Update
	bool Consume_Lifecycle(LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE& Lifecycle);

	VALTAN_PATTERN_TEST_SNAPSHOT m_Snapshot;
	/* Keep the exact predecessor until the Server either admits a replacement
	   or explicitly proves that preflight preserved the old occurrence. */
	VALTAN_PATTERN_TEST_SNAPSHOT m_RestartFallback;
	VALTAN_NEXT_PATTERN_SNAPSHOT m_NextSnapshot;
	VALTAN_NEXT_PATTERN_COMMAND m_NextCommand;
	uint32_t m_iNextRequestSequence = 1u;
	uint64_t m_iStateStartedAtMilliseconds = 0u;
	bool m_hasAuthoritativeLifecycle = false;
	bool m_hasRestartFallback = false;
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	VALTAN_TEST_HARNESS_INPUT m_HarnessInput;
#endif

private:
	// CValtanPatternTestService의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CValtanPatternTestService() = default;

public:
	// 서버의 실행 응답과 재시작 대기 상태가 Get()으로 받은 한 요청 기록을 참조한다.
	CValtanPatternTestService(const CValtanPatternTestService&) = delete;
	CValtanPatternTestService& operator=(const CValtanPatternTestService&) = delete;
};

// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_NextPatternCard
const char* Describe_ValtanPatternTestState(VALTAN_PATTERN_TEST_STATE eState);
// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_NextPatternCard
const char* Describe_ValtanNextPatternState(VALTAN_NEXT_PATTERN_STATE eState);
// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_NextPatternCard
const char* Describe_ValtanNextCommandState(VALTAN_NEXT_COMMAND_STATE eState);

NS_END
