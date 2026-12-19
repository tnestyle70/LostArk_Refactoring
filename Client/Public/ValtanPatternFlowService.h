#pragma once

#include "Client_StdDefines.h"

// 발탄 패턴 흐름의 Server 실행 요청·재시도·중지와 승인된 진행 상태를 관리하는 서비스를 선언한다.

#include "GameplayDataRevision.h"
#include "Network/PacketMessages.h"
#include "ValtanPatternFlowDocument.h"
#include "ValtanPatternSoundCueDocument.h"

#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)

#endif

NS_BEGIN(Client)

enum class VALTAN_PATTERN_FLOW_STATE : uint8_t
{
	IDLE,
	REQUEST_PENDING,
	ACTIVE,
	PAUSED_FOR_REVIVE,
	COMPLETED_HOLD,
	STOPPED_HOLD,
	REJECTED,
	ABORTED,
	END
};

// ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSlotList에서 지역 선언에 쓰고, ValtanPatternFlowService.cpp의 ValtanPatternFlowServiceDetail::Accepts_LifecycleCursor에서 매개변수로 받는다.
struct VALTAN_PATTERN_FLOW_SNAPSHOT final
{
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Update
	// 현재 패턴 흐름이 진행 중인지 스냅샷의 실행 상태로 확인한다.
	bool Is_InFlight() const
	{
		return VALTAN_PATTERN_FLOW_STATE::REQUEST_PENDING == eState || VALTAN_PATTERN_FLOW_STATE::ACTIVE == eState ||
			   VALTAN_PATTERN_FLOW_STATE::PAUSED_FOR_REVIVE == eState;
	}

	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_CurrentPatternList
	// 종결 상태를 일정 시간 표시하는 대기 단계인지 확인한다.
	bool Is_TerminalHold() const
	{
		return VALTAN_PATTERN_FLOW_STATE::COMPLETED_HOLD == eState || VALTAN_PATTERN_FLOW_STATE::STOPPED_HOLD == eState;
	}
	VALTAN_PATTERN_FLOW_STATE eState = VALTAN_PATTERN_FLOW_STATE::IDLE;
	uint32_t iRequestSequence = 0u;
	uint32_t iRoomFlowEpoch = 0u;
	uint32_t iPatternSequence = 0u;
	uint16_t iCurrentSlotOrdinal = 0u;
	uint16_t iSlotCount = 0u;
	uint64_t iWorldInboundGeneration = 0u;
	bool bStopAfterCurrentRequested = false;
	LostArk::Shared::GameplayDataRevision PinnedDefinitionRevision{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedPatternSoundSourceReceipt{};
	string strBossPlacementId;
	string strFlowId;
	string strFlowRevision;
	string strStartSlotId;
	string strCurrentSlotId;
	string strCurrentPatternId;
	string strStatus;
};

enum class VALTAN_PATTERN_FLOW_START_STATE : uint8_t
{
	NONE,
	WAITING_VERDICT,
	UNCONFIRMED,
	END
};

/* A replacement request never overwrites the admitted run until the Server
   accepts its exact identity. Timeout retains this payload for an exact retry. */
// ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start에서 지역 선언에 쓰는 형식이다.
struct VALTAN_PATTERN_FLOW_START_COMMAND final
{
	// 호출 위치 · CValtanPatternFlowService::Has_PendingStart
	// 발탄 흐름 명령이 서버 수락을 기다리는 상태인지 확인한다.
	bool Is_Pending() const
	{
		return VALTAN_PATTERN_FLOW_START_STATE::WAITING_VERDICT == eState ||
			   VALTAN_PATTERN_FLOW_START_STATE::UNCONFIRMED == eState;
	}
	VALTAN_PATTERN_FLOW_START_STATE eState = VALTAN_PATTERN_FLOW_START_STATE::NONE;
	LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START Request{};
	VALTAN_PATTERN_SOUND_SOURCE_RECEIPT PinnedPatternSoundSourceReceipt{};
	uint64_t iWorldInboundGeneration = 0u;
	uint64_t iSentAtMilliseconds = 0u;
	string strStatus;
};

#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
// ValtanPatternFlowServiceTests.cpp의 VerifyLocalFailuresPreserveCurrentRun에서 bPendingNextCommand·bSendSucceeds 필드에 값을 기록한다.
// ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Is_Connected에서 bConnected 값을 읽는다.
struct VALTAN_PATTERN_FLOW_HARNESS_INPUT final
{
	bool bConnected = true;
	bool bSendSucceeds = true;
	bool bPendingNextCommand = false;
	uint64_t iWorldInboundGeneration = 1u;
	uint64_t iNowMilliseconds = 100u;
	deque<LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT> Results;
	deque<LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE> Lifecycles;
	// 하네스가 실제 제출된 시작 요청을 순서대로 읽는다. 반복 시도와 첫 제출의 리비전·요청 번호를 각각 대조할 수 있게
	// 마지막 요청만 덮어쓰지 않는다.
	vector<LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START> SentStarts;
	vector<LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT> SentStops;
};
#endif

/* Owns the one Debug flow result/lifecycle queue.  Valtan Boss Tool submits a saved
   document revision and only observes this snapshot; it never sends packets
   or advances individual slots itself.  All methods run on the Client main
   thread. */
class CValtanPatternFlowService final
{
public:
	static CValtanPatternFlowService& Get();

	//현재 편집 HP 순서도 같은 typed Start로 제출한다. optional payload는 요청에 복사되어
	//미확정 재시도 동안 UI draft와 독립된 수명을 가지며 승인 전에는 기존 run을 바꾸지 않는다.
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Update_PlayPreparation (strFlowRevision에 pending.flowSourceRevision 전달)
	bool Start(
		string_view strBossPlacementId,
		const VALTAN_PATTERN_FLOW_DEFINITION& Flow,
		string_view strFlowRevision,
		string_view strStartSlotId,
		const LostArk::Shared::GameplayDataRevision& ExpectedDefinitionRevision,
		const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& PinnedPatternSoundSourceReceipt,
		string& strOutStatus,
		const optional<LostArk::Shared::VALTAN_BATTLE_PREVIEW_WIRE>& BattlePreview = nullopt);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Restart_SavedFlow
	bool Retry_Start(
		const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& ExpectedPatternSoundSourceReceipt, string& strOutStatus);
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Stop_BattlePatterns
	bool Stop_AfterCurrent(string& strOutStatus);
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start
	void Update();

	// 소유 객체의 m_Snapshot에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CValtanActionWorkbench::Synchronize_ServerPatternPlayback(ValtanActionWorkbench_Preview.cpp)
	const VALTAN_PATTERN_FLOW_SNAPSHOT& Get_Snapshot() const
	{
		return m_Snapshot;
	}
	// 소유 객체의 m_PendingStart에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CValtanBossTool::Render_BattlePatternsTab(ValtanBossTool.cpp)
	const VALTAN_PATTERN_FLOW_START_COMMAND& Get_PendingStart() const
	{
		return m_PendingStart;
	}
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start
	// m_PendingStart.Is_Pending에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Has_PendingStart() const
	{
		return m_PendingStart.Is_Pending();
	}
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_RaidRequests
	// 흐름 실행·대기·종결 표시를 위해 다음 프레임 갱신이 필요한지 판정한다.
	bool Needs_FrameUpdate(uint64_t worldGeneration) const
	{
		return Has_PlaybackOwnership() || (m_Snapshot.eState != VALTAN_PATTERN_FLOW_STATE::IDLE &&
										   m_Snapshot.iWorldInboundGeneration != worldGeneration);
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_ActionBar (반환값을 bFlowOwnsPlayback에 저장)
	// 흐름 실행·시작 대기·중지 응답 대기 중 하나라도 남았는지 검사해 다른 재생과의 중복을 막는다.
	bool Has_PlaybackOwnership() const
	{
		return m_Snapshot.Is_InFlight() || Has_PendingStart() || 0u != m_iPendingStopControlSequence;
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Can_CommitPatternSoundGeneration
	// Has_PlaybackOwnership에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Has_PatternSoundMutationBarrier() const
	{
		return Has_PlaybackOwnership();
	}
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start
	bool Verify_PatternSoundSourceReceipt(
		const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& CurrentReceipt, string& strOutStatus) const;

#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	// 대표 호출 위치 · ValtanPatternFlowServiceTests.cpp의 VerifyMaximumSlotBoundary
	// 시작 슬롯·기대 revision과 하네스 사운드 수령 정보를 실제 흐름 시작 오버로드에 전달한다.
	bool Start(
		string_view strBossPlacementId,
		const VALTAN_PATTERN_FLOW_DEFINITION& Flow,
		string_view strFlowRevision,
		string_view strStartSlotId,
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision,
		string& strOutStatus,
		const optional<LostArk::Shared::VALTAN_BATTLE_PREVIEW_WIRE>& BattlePreview = nullopt)
	{
		return Start(
			strBossPlacementId,
			Flow,
			strFlowRevision,
			strStartSlotId,
			ExpectedRevision,
			Harness_PatternSoundReceipt(),
			strOutStatus,
			BattlePreview);
	}
	// 호출 위치 · ValtanPatternFlowServiceTests.cpp의 VerifyUnconfirmedRestartRetry (strOutStatus에 F.Status 전달)
	// 하네스 수령 정보로 아직 확정되지 않은 흐름 시작 요청을 다시 시도한다.
	bool Retry_Start(string& strOutStatus)
	{
		return Retry_Start(Harness_PatternSoundReceipt(), strOutStatus);
	}
	// 호출 위치 · ValtanPatternFlowServiceTests.cpp의 Fixture::Fixture
	void Harness_Reset();
	// 소유 객체의 m_HarnessInput에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	VALTAN_PATTERN_FLOW_HARNESS_INPUT& Harness_Input()
	{
		return m_HarnessInput;
	}
	// 호출 위치 · ValtanPatternFlowServiceTests.cpp의 VerifyRequestIdentityExhaustion
	// iSequence 값을 m_iNextRequestSequence에 보관한다.
	void Harness_SetNextRequestSequence(uint32_t iSequence)
	{
		m_iNextRequestSequence = iSequence;
	}
#endif

private:
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	// 대표 호출 위치 · CValtanPatternFlowService::Start
	// 발탄 흐름 서비스 계약 검사용 사운드 수령 정보의 값을 구성한다.
	static VALTAN_PATTERN_SOUND_SOURCE_RECEIPT Harness_PatternSoundReceipt()
	{
		return {string(64u, 'a'), 1u};
	}
#endif
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Update (eState에 VALTAN_PATTERN_FLOW_STATE::ABORTED 전달)
	void Set_Terminal(VALTAN_PATTERN_FLOW_STATE eState, string strStatus);
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Apply_ServerResult (PinnedRevision에 Result.PinnedDefinitionRevision 전달)
	void Accept_PendingStart(uint32_t iRoomFlowEpoch, const LostArk::Shared::GameplayDataRevision& PinnedRevision);
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Apply_ServerLifecycle (strStatus에 Lifecycle.strReason 전달)
	void Reject_PendingStart(string strStatus);
	// 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Update
	void Apply_ServerResult(const LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT& Result);
	// 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Update
	void Apply_ServerLifecycle(const LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& Lifecycle);
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start
	uint64_t Now_Milliseconds() const;
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start
	bool Is_Connected() const;
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start
	uint64_t World_InboundGeneration() const;
	// 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start
	bool Has_PendingNextCommand() const;
	// 대표 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Start
	bool Send_StartRequest(const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START& Request);
	// 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Stop_AfterCurrent
	bool Send_StopRequest(const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& Request);
	// 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Update
	bool Consume_Result(LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT& Result);
	// 호출 위치 · ValtanPatternFlowService.cpp의 CValtanPatternFlowService::Update
	bool Consume_Lifecycle(LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& Lifecycle);

	VALTAN_PATTERN_FLOW_SNAPSHOT m_Snapshot;
	VALTAN_PATTERN_FLOW_START_COMMAND m_PendingStart;
	LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START m_CurrentRequest;
	uint32_t m_iNextRequestSequence = 1u;
	uint32_t m_iNextControlSequence = 1u;
	uint32_t m_iPendingStopControlSequence = 0u;
	uint64_t m_iPendingStopStartedAtMilliseconds = 0u;
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	VALTAN_PATTERN_FLOW_HARNESS_INPUT m_HarnessInput;
#endif

private:
	// CValtanPatternFlowService의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CValtanPatternFlowService() = default;

public:
	// 패턴 흐름 시작·중지 요청의 일련번호와 서버 응답을 같은 실행 상태에서 대조한다.
	CValtanPatternFlowService(const CValtanPatternFlowService&) = delete;
	CValtanPatternFlowService& operator=(const CValtanPatternFlowService&) = delete;
};

// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_FlowSelectedSlot
const char* Describe_ValtanPatternFlowState(VALTAN_PATTERN_FLOW_STATE eState);

NS_END
