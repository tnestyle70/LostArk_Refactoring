// 발탄 패턴 흐름의 실행·중지 요청을 보내고 Server 응답·수명 사건·timeout을 반영해 현재 실행 상태를 유지한다.

#include "ValtanPatternFlowService.h"
#include "Client_StdDefines.h"

#if !defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
#include "NetworkManager.h"
#include "ValtanPatternTestService.h"
#endif
#include "Network/PacketWriter.h"
#include <Windows.h>

using namespace LostArk::Shared;

NS_BEGIN(ValtanPatternFlowServiceDetail)
static_assert(
	Client::CValtanPatternFlowDocument::MAX_SLOTS == LostArk::Shared::MAX_VALTAN_PATTERN_FLOW_SLOTS,
	"Saved Flow and wire slot limits must remain identical.");

constexpr uint64_t RESULT_TIMEOUT_MILLISECONDS = 5000u;

// 호출 위치 · CValtanPatternFlowService::Apply_ServerResult (Result에 Result.eResult 전달)
// 서버가 반환한 발탄 흐름 요청 결과를 도구에 표시할 설명으로 변환한다.
string Describe_Result(const LostArk::Shared::VALTAN_PATTERN_FLOW_RESULT Result, const string& Reason)
{
	using LostArk::Shared::VALTAN_PATTERN_FLOW_RESULT;

	// 판단 1. 서버가 구체적인 거절 사유를 보내면 그 문구가 우선이다. 사유가 없을 때만 결과 코드에서 Debug
	// 서버·아레나 입장 같은 다음 확인 대상을 찾는다.
	if (!Reason.empty())
	{
		return Reason;
	}

	switch (Result)
	{
	case VALTAN_PATTERN_FLOW_RESULT::REJECTED_RELEASE_BUILD:
		return "Pattern Flow is Debug-only; start the Debug Server.";
	case VALTAN_PATTERN_FLOW_RESULT::REJECTED_WRONG_WORLD:
		return "Enter Valtan Arena before starting Pattern Flow.";
	case VALTAN_PATTERN_FLOW_RESULT::REJECTED_NO_BOSS:
		return "No replicated Valtan exists at the requested placement.";
	case VALTAN_PATTERN_FLOW_RESULT::REJECTED_BOSS_DEAD:
		return "The Server Valtan cannot be reset for Pattern Flow.";
	case VALTAN_PATTERN_FLOW_RESULT::REJECTED_PLAYER_NOT_ENGAGED:
		return "A living combat-ready player is required for Pattern Flow.";
	case VALTAN_PATTERN_FLOW_RESULT::REJECTED_CONFLICT:
		return "Another Valtan test owns playback in this room.";
	case VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW:
		return "The Server rejected the saved Flow or one of its stable IDs.";
	case VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_FLOW:
		return "The Flow command targeted a stale Server flow epoch.";
	case VALTAN_PATTERN_FLOW_RESULT::REJECTED_STALE_DEFINITION:
		return "The saved Flow targeted a gameplay definition that is no longer active; reload the canonical graph before retrying.";
	case VALTAN_PATTERN_FLOW_RESULT::QUEUED:
	case VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED:
		return "Pattern Flow was accepted by the Server.";
	case VALTAN_PATTERN_FLOW_RESULT::END:
	default:
		return "The Server returned an unknown Pattern Flow verdict.";
	}
}

// 대표 호출 위치 · CValtanPatternFlowService::Start
// 새 흐름 명령을 이전 요청과 구분해 응답을 대조할 순번을 발급한다.
uint32_t Next_Sequence(const uint32_t Current)
{
	return (numeric_limits<uint32_t>::max)() == Current ? 0u : Current + 1u;
}

// 호출 위치 · CValtanPatternFlowService::Apply_ServerLifecycle
// 수신한 응답이 현재 요청과 같은 대상·식별 정보를 갖는지 확인한다.
bool Matches_Request(
	const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START& Request,
	const LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& Lifecycle)
{
	return Request.iRequestSequence == Lifecycle.iRequestSequence &&
		   Request.strBossPlacementId == Lifecycle.strBossPlacementId && Request.strFlowId == Lifecycle.strFlowId &&
		   Request.strFlowRevision == Lifecycle.strFlowRevision && Request.strStartSlotId == Lifecycle.strStartSlotId;
}

// 호출 위치 · CValtanPatternFlowService::Apply_ServerLifecycle
// 서버가 보고한 항목이 제출한 순서의 해당 흐름 슬롯과 대응하는지 검사한다.
bool Matches_OrderedSlot(
	const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START& Request,
	const LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& Lifecycle)
{
	if (Lifecycle.iSlotCount != Request.Slots.size() || 0u == Lifecycle.iCurrentSlotOrdinal ||
		Lifecycle.iCurrentSlotOrdinal > Request.Slots.size())
	{
		return false;
	}

	const auto Start = std::find_if(
		Request.Slots.begin(),
		Request.Slots.end(),
		[&Request](const LostArk::Shared::VALTAN_PATTERN_FLOW_SLOT_WIRE& Slot)
		{
			return Slot.strSlotId == Request.strStartSlotId;
		});

	// 판단 1. 서버의 슬롯 순번은 1부터 센다.
	// 시작 슬롯 이후에 있는지, 그 자리에 제출한 슬롯 ID와 패턴 ID가 모두 맞는지 대조해야 현재 실행의 통지로
	// 받아들일 수 있다.
	const size_t Index = Lifecycle.iCurrentSlotOrdinal - 1u;

	return Start != Request.Slots.end() && Index >= static_cast<size_t>(Start - Request.Slots.begin()) &&
		   Request.Slots[Index].strSlotId == Lifecycle.strCurrentSlotId &&
		   Request.Slots[Index].strPatternId == Lifecycle.strCurrentPatternId;
}

// 호출 위치 · ValtanPatternFlowServiceDetail::Accepts_LifecycleCursor (State에 Lifecycle.eState 전달)
// 흐름 생명주기 상태가 더 이상 진행하지 않는 종결 단계인지 판정한다.
bool Is_TerminalLifecycle(const LostArk::Shared::VALTAN_PATTERN_FLOW_LIFECYCLE_STATE State)
{
	return VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::COMPLETED_HOLD == State ||
		   VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD == State ||
		   VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::REJECTED == State ||
		   VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED == State;
}

// 호출 위치 · ValtanPatternFlowServiceDetail::Accepts_LifecycleCursor (State에 Lifecycle.eState 전달)
// 수신 상태가 새로운 패턴 occurrence를 도입할 수 있는 생명주기 단계인지 확인한다.
bool Can_IntroduceOccurrence(const LostArk::Shared::VALTAN_PATTERN_FLOW_LIFECYCLE_STATE State)
{
	return VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING == State ||
		   VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE == State;
}

// 호출 위치 · ValtanPatternFlowServiceDetail::Accepts_LifecycleCursor (Candidate에 Lifecycle.iPatternSequence 전달)
bool Is_ForwardOccurrenceSequence(const uint32_t Candidate, const uint32_t Previous)
{
	// 판단 1. 0을 제외하고 순번 차이를 비교해 순환을 고려해도 후보 occurrence가 이전보다 앞서 진행한 값인지
	// 판정한다.
	if (0u == Candidate)
	{
		return false;
	}

	if (0u == Previous)
	{
		return true;
	}

	return static_cast<int32_t>(Candidate - Previous) > 0;
}

// 호출 위치 · CValtanPatternFlowService::Apply_ServerLifecycle
bool Accepts_LifecycleCursor(
	const Client::VALTAN_PATTERN_FLOW_SNAPSHOT& Snapshot,
	const LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& Lifecycle)
{
	if (0u == Lifecycle.iPatternSequence)
	{
		return false;
	}

	if (0u == Snapshot.iPatternSequence || 0u == Snapshot.iCurrentSlotOrdinal)
	{
		return true;
	}

	const bool SameSlot = Snapshot.iCurrentSlotOrdinal == Lifecycle.iCurrentSlotOrdinal &&
						  Snapshot.strCurrentSlotId == Lifecycle.strCurrentSlotId &&
						  Snapshot.strCurrentPatternId == Lifecycle.strCurrentPatternId;
	const bool SameSequence = Snapshot.iPatternSequence == Lifecycle.iPatternSequence;

	if (SameSlot && SameSequence)
	{
		/* A duplicate PENDING cannot roll an already observed occurrence back.
			   ACTIVE after PAUSED is a valid resume of the same occurrence. */
		return VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING != Lifecycle.eState ||
			   (Client::VALTAN_PATTERN_FLOW_STATE::ACTIVE != Snapshot.eState &&
				Client::VALTAN_PATTERN_FLOW_STATE::PAUSED_FOR_REVIVE != Snapshot.eState);
	}

	/* Terminal messages reuse the Server's last emitted slot/sequence cursor.
		   They must never invent a later occurrence or terminate an older one. */
	if (Is_TerminalLifecycle(Lifecycle.eState) || !Can_IntroduceOccurrence(Lifecycle.eState) ||
		!Is_ForwardOccurrenceSequence(Lifecycle.iPatternSequence, Snapshot.iPatternSequence))
	{
		return false;
	}

	// 판단 1. HP 구간 반복은 저장 inventory의 앞 슬롯으로 돌아갈 수 있다. 위의 실제 occurrence
	//sequence 전진 및 호출자의 revision/epoch/stable ID 검증을 통과한 전투 Flow만 허용한다.
	if (Snapshot.strFlowId == VALTAN_BATTLE_PATTERNS_FLOW_ID && Lifecycle.strFlowId == VALTAN_BATTLE_PATTERNS_FLOW_ID)
	{
		return true;
	}

	if (Lifecycle.iCurrentSlotOrdinal < Snapshot.iCurrentSlotOrdinal)
	{
		return false;
	}

	return Lifecycle.iCurrentSlotOrdinal != Snapshot.iCurrentSlotOrdinal || SameSlot;
}
NS_END

using namespace ValtanPatternFlowServiceDetail;

NS_BEGIN(Client)

// 처음 호출될 때 생성한 함수 지역 CValtanPatternFlowService 인스턴스를 이후 호출에서도 같은 참조로 돌려준다.
// 호출 위치 · ClientReplicationDetail::Can_ReloadValtanPresentationWithoutResettingLiveSound(ClientReplication.cpp)
CValtanPatternFlowService& CValtanPatternFlowService::Get()
{
	static CValtanPatternFlowService Instance;

	return Instance;
}

NS_END

// 직접 호출 · CValtanBossTool::Render_FlowSelectedSlot(ValtanBossTool.cpp)
// State의 VALTAN_PATTERN_FLOW_STATE::IDLE 분기는 "IDLE"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char* Client::Describe_ValtanPatternFlowState(const VALTAN_PATTERN_FLOW_STATE State)
{
	// 판단 1. State의 각 값에 대응하는 문자열을 여기서 선택한다. VALTAN_PATTERN_FLOW_STATE::IDLE에는 "IDLE"이 대응한다.
	switch (State)
	{
	case VALTAN_PATTERN_FLOW_STATE::IDLE:
		return "IDLE";
	case VALTAN_PATTERN_FLOW_STATE::REQUEST_PENDING:
		return "REQUEST_PENDING";
	case VALTAN_PATTERN_FLOW_STATE::ACTIVE:
		return "ACTIVE";
	case VALTAN_PATTERN_FLOW_STATE::PAUSED_FOR_REVIVE:
		return "PAUSED_FOR_REVIVE";
	case VALTAN_PATTERN_FLOW_STATE::COMPLETED_HOLD:
		return "COMPLETED_HOLD";
	case VALTAN_PATTERN_FLOW_STATE::STOPPED_HOLD:
		return "STOPPED_HOLD";
	case VALTAN_PATTERN_FLOW_STATE::REJECTED:
		return "REJECTED";
	case VALTAN_PATTERN_FLOW_STATE::ABORTED:
		return "ABORTED";
	case VALTAN_PATTERN_FLOW_STATE::END:
	default:
		return "INVALID";
	}
}

NS_BEGIN(Client)
// 직접 호출 위치 · CValtanPatternFlowService::Start(ValtanPatternFlowService.h).
bool CValtanPatternFlowService::Start(
	const string_view strBossPlacementId,
	const VALTAN_PATTERN_FLOW_DEFINITION& Flow,
	const string_view strFlowRevision,
	const string_view strStartSlotId,
	const LostArk::Shared::GameplayDataRevision& ExpectedDefinitionRevision,
	const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& PinnedPatternSoundSourceReceipt,
	string& strOutStatus,
	const optional<LostArk::Shared::VALTAN_BATTLE_PREVIEW_WIRE>& BattlePreview)
{
	Update();
#if !defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	CValtanPatternTestService::Get().Update();
#endif
	if (Has_PendingStart())
	{
		strOutStatus = "A Flow start is still pending. Reconfirm that same request before another restart.";
		return false;
	}

	if (Has_PendingNextCommand())
	{
		strOutStatus = "Wait for the pending Next command verdict before restarting Flow.";
		return false;
	}

	if (!Is_Connected())
	{
		strOutStatus = "Start and connect the Debug Server first.";
		return false;
	}

	if (0u == m_iNextRequestSequence)
	{
		strOutStatus = "Flow request identities are exhausted; restart the Client session.";
		return false;
	}

	if (!ExpectedDefinitionRevision.Is_Valid())
	{
		strOutStatus = "Pattern Flow requires the exact admitted gameplay definition revision.";
		return false;
	}

	if (!PinnedPatternSoundSourceReceipt.Is_Valid())
	{
		strOutStatus = "Pattern Flow requires the exact admitted Pattern Sound source receipt.";
		return false;
	}

	if (!Verify_PatternSoundSourceReceipt(PinnedPatternSoundSourceReceipt, strOutStatus))
	{
		strOutStatus = "Pattern Flow restart rejected by its existing occurrence Sound receipt: " + strOutStatus;
		return false;
	}

	if (Flow.Slots.empty() || Flow.Slots.size() > MAX_VALTAN_PATTERN_FLOW_SLOTS)
	{
		strOutStatus = "Pattern Flow requires a saved non-empty bounded Flow and start slot.";
		return false;
	}

	const auto StartSlot = std::find_if(
		Flow.Slots.begin(),
		Flow.Slots.end(),
		[strStartSlotId](const VALTAN_PATTERN_FLOW_SLOT& Slot)
		{
			return Slot.strSlotId == strStartSlotId;
		});

	if (Flow.Slots.end() == StartSlot)
	{
		strOutStatus = "The selected start slot is not part of the saved Flow.";
		return false;
	}

	VALTAN_PATTERN_FLOW_START_COMMAND Staged;
	Staged.eState = VALTAN_PATTERN_FLOW_START_STATE::WAITING_VERDICT;
	Staged.iWorldInboundGeneration = World_InboundGeneration();
	Staged.iSentAtMilliseconds = Now_Milliseconds();
	Staged.PinnedPatternSoundSourceReceipt = PinnedPatternSoundSourceReceipt;
	Staged.strStatus =
		"Waiting for Server acceptance. The current run remains authoritative until the complete saved Flow replaces it, resets the arena, and starts at saved Pattern 01.";
	C2S_DEBUG_VALTAN_PATTERN_FLOW_START& Message = Staged.Request;
	Message.iRequestSequence = m_iNextRequestSequence;
	Message.ExpectedDefinitionRevision = ExpectedDefinitionRevision;
	Message.strBossPlacementId = strBossPlacementId;
	Message.strFlowId = Flow.strFlowId;
	Message.strFlowRevision = strFlowRevision;
	Message.strStartSlotId = strStartSlotId;
	Message.iInterStepPursuitMs = Flow.iInterStepPursuitMs;
	//검증·송신 전 값 복사로 현재 편집 snapshot을 고정한다. Retry_Start는 이 요청만 재전송한다.
	Message.BattlePreview = BattlePreview;

	if (BattlePreview)
	{
		Staged.strStatus =
			"Waiting for Server acceptance of the current HP Pattern Flow preview. The current run remains authoritative until this exact preview is admitted.";
	}

	Message.Slots.reserve(Flow.Slots.size());
	unordered_set<string> SlotIds;

	// 판단 1. Message.Slots에 넣을 값은 Flow.Slots의 각 항목에서 가져온다.
	for (const VALTAN_PATTERN_FLOW_SLOT& Slot : Flow.Slots)
	{
		// 판단 1-1. SlotIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!SlotIds.insert(Slot.strSlotId).second)
		{
			strOutStatus = "Pattern Flow contains a duplicate stable slot ID.";
			return false;
		}

		Message.Slots.push_back({Slot.strSlotId, Slot.strPatternId});
	}

	CPacketWriter ValidationWriter;

	// 판단 2. 패킷 본문을 끝까지 기록한 경우에만 송신 단계에서 그 바이트를 사용할 수 있다.
	if (!Write_Message(ValidationWriter, Message))
	{
		strOutStatus = "Pattern Flow has an invalid revision, stable ID, pursuit interval, or Battle preview payload.";
		return false;
	}

	if (!Send_StartRequest(Message))
	{
		strOutStatus = "Could not send Pattern Flow to the Server; the current run was preserved.";
		return false;
	}

	m_iNextRequestSequence = Next_Sequence(m_iNextRequestSequence);
	m_PendingStart = std::move(Staged);
	strOutStatus = m_PendingStart.strStatus;

	return true;
}

// 아직 시작이 확정되지 않은 흐름의 요청 조건을 확인해 시작 명령을 다시 제출한다.
bool CValtanPatternFlowService::Retry_Start(
	const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& ExpectedPatternSoundSourceReceipt, string& strOutStatus)
{
	Update();

	if (!Has_PendingStart() || VALTAN_PATTERN_FLOW_START_STATE::UNCONFIRMED != m_PendingStart.eState)
	{
		strOutStatus = "No unconfirmed Flow start is waiting for an exact retry.";
		return false;
	}

	// 판단 1. 승인 응답을 잃었을 때는 처음 보낸 요청을 그대로 다시 보낸다.
	// 소리 원본이 바뀌었다면 이전 회차의 승인과 새 원본을 짝지을 수 없어 여기서 멈춘다.
	if (!ExpectedPatternSoundSourceReceipt.Is_Valid() ||
		ExpectedPatternSoundSourceReceipt != m_PendingStart.PinnedPatternSoundSourceReceipt)
	{
		strOutStatus =
			"Flow retry rejected because its unresolved Start is pinned to another Pattern Sound source receipt.";
		return false;
	}

	if (!Send_StartRequest(m_PendingStart.Request))
	{
		strOutStatus = "Could not reconfirm the same Flow request; its playback ownership is preserved.";
		return false;
	}

	m_PendingStart.eState = VALTAN_PATTERN_FLOW_START_STATE::WAITING_VERDICT;
	m_PendingStart.iSentAtMilliseconds = Now_Milliseconds();
	m_PendingStart.strStatus = "Reconfirming the same Flow request without issuing another restart.";
	strOutStatus = m_PendingStart.strStatus;

	return true;
}

// 당장 실행 중인 패턴까지 마친 뒤 흐름을 중지하도록 서버에 요청한다.
bool CValtanPatternFlowService::Stop_AfterCurrent(string& strOutStatus)
{
	Update();

	if (Has_PendingStart())
	{
		strOutStatus = "Wait for the Flow restart verdict before sending Stop After Current.";
		return false;
	}

	if (!m_Snapshot.Is_InFlight() || 0u == m_Snapshot.iRoomFlowEpoch || m_Snapshot.bStopAfterCurrentRequested ||
		0u != m_iPendingStopControlSequence)
	{
		strOutStatus = m_Snapshot.bStopAfterCurrentRequested || 0u != m_iPendingStopControlSequence
						   ? "Stop After Current is already pending."
						   : "No active Server Pattern Flow can be stopped.";
		return false;
	}

	if (0u == m_iNextControlSequence)
	{
		strOutStatus = "Flow control identities are exhausted; restart the Client session.";
		return false;
	}

	C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT Message{};
	Message.iControlSequence = m_iNextControlSequence;
	Message.strFlowId = m_Snapshot.strFlowId;
	// 판단 1. 같은 Flow를 다시 시작해도 서버의 실행 번호는 달라진다.
	// 현재 번호를 중지 요청에 실어야 늦게 도착한 요청이 다음 실행까지 멈추지 않는다.
	Message.iRoomFlowEpoch = m_Snapshot.iRoomFlowEpoch;

	if (!Send_StopRequest(Message))
	{
		strOutStatus = "Could not send Stop After Current to the Server.";
		return false;
	}

	m_iNextControlSequence = Next_Sequence(m_iNextControlSequence);
	m_iPendingStopControlSequence = Message.iControlSequence;
	m_iPendingStopStartedAtMilliseconds = Now_Milliseconds();
	m_Snapshot.bStopAfterCurrentRequested = true;
	m_Snapshot.strStatus = "Stop requested. The current Server occurrence will finish normally.";
	strOutStatus = m_Snapshot.strStatus;

	return true;
}

// 흐름 실행 중 수신 결과와 경과 시간을 확인해 시작·중지·완료의 상태를 갱신한다.
void CValtanPatternFlowService::Update()
{
	const uint64_t CurrentWorldGeneration = World_InboundGeneration();
	const bool ChangedWorld = (VALTAN_PATTERN_FLOW_STATE::IDLE != m_Snapshot.eState &&
							   m_Snapshot.iWorldInboundGeneration != CurrentWorldGeneration) ||
							  (Has_PendingStart() && m_PendingStart.iWorldInboundGeneration != CurrentWorldGeneration);
	const bool Disconnected = !Is_Connected();

	// 판단 1. 월드가 바뀌거나 연결이 끊기면 이전 요청을 폐기한다.
	// 아래 수신 큐는 계속 비우되 이전 월드의 승인·종료가 새 화면의 상태를 바꾸지 않게 한다.
	if (ChangedWorld || Disconnected)
	{
		const string Reason = ChangedWorld ? "Pattern Flow state was cleared because the Client world session changed."
										   : "The Server disconnected during Pattern Flow.";

		if (VALTAN_PATTERN_FLOW_STATE::IDLE != m_Snapshot.eState)
		{
			m_Snapshot.iWorldInboundGeneration = CurrentWorldGeneration;

			if (ChangedWorld || m_Snapshot.Is_InFlight())
			{
				Set_Terminal(VALTAN_PATTERN_FLOW_STATE::ABORTED, Reason);
			}
		}

		if (Has_PendingStart())
		{
			Reject_PendingStart(Reason);
		}

		m_CurrentRequest = {};
		m_iPendingStopControlSequence = 0u;
		m_iPendingStopStartedAtMilliseconds = 0u;
	}

	S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT Result{};

	while (Consume_Result(Result))
	{
		if (!ChangedWorld && !Disconnected)
		{
			Apply_ServerResult(Result);
		}
	}

	S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE Lifecycle{};

	while (Consume_Lifecycle(Lifecycle))
	{
		if (!ChangedWorld && !Disconnected)
		{
			Apply_ServerLifecycle(Lifecycle);
		}
	}

	if (Has_PendingStart() && VALTAN_PATTERN_FLOW_START_STATE::WAITING_VERDICT == m_PendingStart.eState &&
		Now_Milliseconds() - m_PendingStart.iSentAtMilliseconds > RESULT_TIMEOUT_MILLISECONDS)
	{
		m_PendingStart.eState = VALTAN_PATTERN_FLOW_START_STATE::UNCONFIRMED;
		m_PendingStart.strStatus =
			"Flow start acceptance is unconfirmed. Reconfirm the same request; the current run and request ownership are preserved.";
	}

	/* A Server-admitted PENDING may wait between slots for manual revive.
	   A local timer cannot cancel that Server program or release ownership. */
	if (0u != m_iPendingStopControlSequence && 0u != m_iPendingStopStartedAtMilliseconds &&
		Now_Milliseconds() - m_iPendingStopStartedAtMilliseconds > RESULT_TIMEOUT_MILLISECONDS)
	{
		m_iPendingStopStartedAtMilliseconds = 0u;
		m_Snapshot.strStatus =
			"Stop verdict is unconfirmed; no second control was sent for this Flow. Waiting for its Server lifecycle.";
	}
}

// 패턴 사운드 원본 수령 정보가 이번 흐름의 자료와 맞는지 확인한다.
bool CValtanPatternFlowService::Verify_PatternSoundSourceReceipt(
	const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& CurrentReceipt, string& strOutStatus) const
{
	// 판단 1. 현재 음향 원본의 영수증이 유효하고 재생 중이거나 시작 대기 중인 흐름의 영수증과 같아야 한다. 다른 세대의
	// 사운드를 같은 회차에 적용하지 않는다.
	if (!CurrentReceipt.Is_Valid())
	{
		strOutStatus = "Pattern Flow Sound verification requires a valid S receipt.";
		return false;
	}

	if (m_Snapshot.Is_InFlight() && (!m_Snapshot.PinnedPatternSoundSourceReceipt.Is_Valid() ||
									 m_Snapshot.PinnedPatternSoundSourceReceipt != CurrentReceipt))
	{
		strOutStatus = "The active ordered Flow is pinned to a different Pattern Sound source receipt.";
		return false;
	}

	if (Has_PendingStart() && (!m_PendingStart.PinnedPatternSoundSourceReceipt.Is_Valid() ||
							   m_PendingStart.PinnedPatternSoundSourceReceipt != CurrentReceipt))
	{
		strOutStatus = "The unresolved Flow Start is pinned to a different Pattern Sound source receipt.";
		return false;
	}

	strOutStatus.clear();

	return true;
}

// 호출 위치 · CValtanPatternFlowService::Apply_ServerLifecycle
// 흐름을 종결 상태로 전환하고 최종 설명을 보관한다.
void CValtanPatternFlowService::Set_Terminal(const VALTAN_PATTERN_FLOW_STATE State, string Status)
{
	m_Snapshot.eState = State;
	m_Snapshot.strStatus = std::move(Status);
	m_iPendingStopControlSequence = 0u;
	m_iPendingStopStartedAtMilliseconds = 0u;
}

// 호출 위치 · CValtanPatternFlowService::Apply_ServerResult
// 서버가 수락한 시작 요청을 현재 패턴 흐름의 실행 상태로 옮긴다.
void CValtanPatternFlowService::Accept_PendingStart(
	const uint32_t iRoomFlowEpoch, const LostArk::Shared::GameplayDataRevision& PinnedRevision)
{
	VALTAN_PATTERN_FLOW_SNAPSHOT Staged;
	const auto& Request = m_PendingStart.Request;
	Staged.eState = VALTAN_PATTERN_FLOW_STATE::REQUEST_PENDING;
	Staged.iRequestSequence = Request.iRequestSequence;
	Staged.iRoomFlowEpoch = iRoomFlowEpoch;
	Staged.iWorldInboundGeneration = m_PendingStart.iWorldInboundGeneration;
	Staged.iSlotCount = static_cast<uint16_t>(Request.Slots.size());
	Staged.strBossPlacementId = Request.strBossPlacementId;
	Staged.strFlowId = Request.strFlowId;
	Staged.strFlowRevision = Request.strFlowRevision;
	Staged.strStartSlotId = Request.strStartSlotId;
	Staged.PinnedDefinitionRevision = PinnedRevision;
	Staged.PinnedPatternSoundSourceReceipt = m_PendingStart.PinnedPatternSoundSourceReceipt;
	Staged.strStatus = Request.BattlePreview
						   ? "Server accepted the current HP Pattern Flow preview; waiting for its first occurrence."
						   : "Server accepted the saved Flow; waiting for its first slot lifecycle.";
	m_CurrentRequest = std::move(m_PendingStart.Request);
	m_Snapshot = std::move(Staged);
	m_PendingStart = {};
	m_iPendingStopControlSequence = 0u;
	m_iPendingStopStartedAtMilliseconds = 0u;
}

// 거부된 시작을 대기 상태에서 제거하고 서버 사유를 기록한다.
void CValtanPatternFlowService::Reject_PendingStart(string strStatus)
{
	/* The old run may have advanced or finished while this request was pending.
	   Keep that latest admitted snapshot and its outstanding stop control. */
	m_PendingStart = {};
	m_PendingStart.strStatus = "Flow start rejected: " + std::move(strStatus);
}

// 서버의 흐름 명령 결과를 대기 요청과 대조해 수락·거부 상태를 반영한다.
void CValtanPatternFlowService::Apply_ServerResult(const LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT& Result)
{
	if (static_cast<uint8_t>(Result.eResult) >= static_cast<uint8_t>(VALTAN_PATTERN_FLOW_RESULT::END))
	{
		return;
	}

	// 판단 1. 같은 시작 요청을 다시 보내면 서버가 중복 수신을 알려 줄 수 있다.
	// 중복 응답도 승인 후보로 보고 요청 번호·실행 번호·정의 리비전을 대조한다.
	const bool Accepted = VALTAN_PATTERN_FLOW_RESULT::QUEUED == Result.eResult ||
						  VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED == Result.eResult;

	if (VALTAN_PATTERN_FLOW_COMMAND::START == Result.eCommand)
	{
		if (!Has_PendingStart() || Result.iCommandSequence != m_PendingStart.Request.iRequestSequence ||
			Result.strFlowId != m_PendingStart.Request.strFlowId ||
			Result.strFlowRevision != m_PendingStart.Request.strFlowRevision)
		{
			return;
		}

		if (Accepted)
		{
			if (0u != Result.iRoomFlowEpoch &&
				Result.PinnedDefinitionRevision == m_PendingStart.Request.ExpectedDefinitionRevision)
			{
				Accept_PendingStart(Result.iRoomFlowEpoch, Result.PinnedDefinitionRevision);
			}
		}
		else
		{
			Reject_PendingStart(Describe_Result(Result.eResult, Result.strReason));
		}

		return;
	}

	if (VALTAN_PATTERN_FLOW_COMMAND::STOP_AFTER_CURRENT != Result.eCommand || 0u == m_iPendingStopControlSequence ||
		Result.iCommandSequence != m_iPendingStopControlSequence || Result.strFlowId != m_Snapshot.strFlowId ||
		(!Result.strFlowRevision.empty() && Result.strFlowRevision != m_Snapshot.strFlowRevision))
	{
		return;
	}

	if (Accepted && (Result.iRoomFlowEpoch != m_Snapshot.iRoomFlowEpoch ||
					 Result.PinnedDefinitionRevision != m_Snapshot.PinnedDefinitionRevision))
	{
		return;
	}

	m_iPendingStopControlSequence = 0u;
	m_iPendingStopStartedAtMilliseconds = 0u;

	if (Accepted)
	{
		m_Snapshot.strStatus = "Server accepted Stop After Current.";
	}
	else
	{
		m_Snapshot.bStopAfterCurrentRequested = false;
		m_Snapshot.strStatus = "Stop rejected: " + Describe_Result(Result.eResult, Result.strReason);
	}
}

// 서버 생명주기 메시지의 슬롯·occurrence를 확인해 현재 흐름의 진행 상태를 갱신한다.
void CValtanPatternFlowService::Apply_ServerLifecycle(
	const LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& Lifecycle)
{
	if (static_cast<uint8_t>(Lifecycle.eState) >= static_cast<uint8_t>(VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::END))
	{
		return;
	}

	if (Has_PendingStart() && Matches_Request(m_PendingStart.Request, Lifecycle))
	{
		// 판단 1. VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::REJECTED 상태에 들어온 경우의 동작은 Reject_PendingStart 호출로 처리한다.
		if (VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::REJECTED == Lifecycle.eState)
		{
			Reject_PendingStart(Lifecycle.strReason);
			return;
		}

		if (0u == Lifecycle.iRoomFlowEpoch ||
			Lifecycle.PinnedDefinitionRevision != m_PendingStart.Request.ExpectedDefinitionRevision ||
			!Matches_OrderedSlot(m_PendingStart.Request, Lifecycle))
		{
			return;
		}

		Accept_PendingStart(Lifecycle.iRoomFlowEpoch, Lifecycle.PinnedDefinitionRevision);
	}

	if (!m_Snapshot.Is_InFlight())
	{
		return;
	}

	if (!Matches_Request(m_CurrentRequest, Lifecycle) || m_Snapshot.iRoomFlowEpoch != Lifecycle.iRoomFlowEpoch ||
		m_Snapshot.PinnedDefinitionRevision != Lifecycle.PinnedDefinitionRevision ||
		!Matches_OrderedSlot(m_CurrentRequest, Lifecycle))
	{
		return;
	}

	if (!Accepts_LifecycleCursor(m_Snapshot, Lifecycle))
	{
		return;
	}

	m_Snapshot.iPatternSequence = Lifecycle.iPatternSequence;
	m_Snapshot.iCurrentSlotOrdinal = Lifecycle.iCurrentSlotOrdinal;
	m_Snapshot.iSlotCount = Lifecycle.iSlotCount;
	m_Snapshot.strCurrentSlotId = Lifecycle.strCurrentSlotId;
	m_Snapshot.strCurrentPatternId = Lifecycle.strCurrentPatternId;

	const string SlotText =
		" slot " + std::to_string(Lifecycle.iCurrentSlotOrdinal) + "/" + std::to_string(Lifecycle.iSlotCount);

	switch (Lifecycle.eState)
	{
	case VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING:
		m_Snapshot.eState = VALTAN_PATTERN_FLOW_STATE::REQUEST_PENDING;
		m_Snapshot.strStatus = "Server Flow is waiting at" + SlotText + ".";
		break;
	case VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE:
		m_Snapshot.eState = VALTAN_PATTERN_FLOW_STATE::ACTIVE;
		m_Snapshot.strStatus = "Server Flow ACTIVE" + SlotText + ": " + Lifecycle.strCurrentPatternId;
		break;
	case VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PAUSED_FOR_REVIVE:
		m_Snapshot.eState = VALTAN_PATTERN_FLOW_STATE::PAUSED_FOR_REVIVE;
		m_Snapshot.strStatus = "Flow paused for Revive at" + SlotText + ".";
		break;
	case VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::COMPLETED_HOLD:
		Set_Terminal(
			VALTAN_PATTERN_FLOW_STATE::COMPLETED_HOLD,
			"Flow completed; Valtan is held IDLE until the next test.");
		break;
	case VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD:
		Set_Terminal(
			VALTAN_PATTERN_FLOW_STATE::STOPPED_HOLD,
			"Flow stopped after the current occurrence; Valtan is held IDLE.");
		break;
	case VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::REJECTED:
		Set_Terminal(
			VALTAN_PATTERN_FLOW_STATE::REJECTED,
			Lifecycle.strReason.empty() ? "Server rejected Pattern Flow." : Lifecycle.strReason);
		break;
	case VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED:
		Set_Terminal(
			VALTAN_PATTERN_FLOW_STATE::ABORTED,
			Lifecycle.strReason.empty() ? "Server aborted Pattern Flow." : Lifecycle.strReason);
		break;
	case VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::END:
	default:
		break;
	}
}

// 요청 타임아웃 판정에 사용할 현재 시각을 밀리초로 구한다.
uint64_t CValtanPatternFlowService::Now_Milliseconds() const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	return m_HarnessInput.iNowMilliseconds;
#else
	return GetTickCount64();
#endif
}

// 패턴 흐름 명령을 보낼 연결이 살아 있는지 조회한다.
bool CValtanPatternFlowService::Is_Connected() const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	return m_HarnessInput.bConnected;
#else
	return CNetworkManager::Get().Is_Connected();
#endif
}

// 현재 수신 월드의 세대를 확인해 이전 연결의 패킷을 구분한다.
uint64_t CValtanPatternFlowService::World_InboundGeneration() const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	return m_HarnessInput.iWorldInboundGeneration;
#else
	return CNetworkManager::Get().Get_WorldInboundGeneration();
#endif
}

// 단일 패턴 서비스에 아직 처리 중인 다음 패턴 예약 명령이 있는지 확인한다.
bool CValtanPatternFlowService::Has_PendingNextCommand() const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	return m_HarnessInput.bPendingNextCommand;
#else
	return CValtanPatternTestService::Get().Has_PendingNextCommand();
#endif
}

// 준비한 전체 흐름 시작 요청을 서버 명령 경계에 전달한다.
bool CValtanPatternFlowService::Send_StartRequest(const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_START& Request)
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	if (!m_HarnessInput.bSendSucceeds)
	{
		return false;
	}
	m_HarnessInput.SentStarts.push_back(Request);
	return true;
#else
	return CNetworkManager::Get().Send_ValtanPatternFlowStart(Request);
#endif
}

// 현재 흐름을 중지할 요청을 서버 명령 경계에 전달한다.
bool CValtanPatternFlowService::Send_StopRequest(
	const LostArk::Shared::C2S_DEBUG_VALTAN_PATTERN_FLOW_STOP_AFTER_CURRENT& Request)
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	if (!m_HarnessInput.bSendSucceeds)
	{
		return false;
	}
	m_HarnessInput.SentStops.push_back(Request);
	return true;
#else
	return CNetworkManager::Get().Send_ValtanPatternFlowStopAfterCurrent(Request);
#endif
}

// 서버에서 받은 흐름 명령 결과 하나를 꺼내 요청 상태와 대조하도록 한다.
bool CValtanPatternFlowService::Consume_Result(LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT& Result)
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	// 판단 1. m_HarnessInput.Results에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_HarnessInput.Results.empty())
	{
		return false;
	}
	Result = std::move(m_HarnessInput.Results.front());
	m_HarnessInput.Results.pop_front();
	return true;
#else
	return CNetworkManager::Get().Try_Consume_ValtanPatternFlowResult(Result);
#endif
}

// 서버 생명주기 이벤트 하나를 꺼내 현재 흐름 실행에 반영할 수 있게 한다.
bool CValtanPatternFlowService::Consume_Lifecycle(LostArk::Shared::S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE& Lifecycle)
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	// 판단 1. m_HarnessInput.Lifecycles에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_HarnessInput.Lifecycles.empty())
	{
		return false;
	}
	Lifecycle = std::move(m_HarnessInput.Lifecycles.front());
	m_HarnessInput.Lifecycles.pop_front();
	return true;
#else
	return CNetworkManager::Get().Try_Consume_ValtanPatternFlowLifecycle(Lifecycle);
#endif
}
NS_END

#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
NS_BEGIN(Client)

// 하네스의 가상 입력·관측 상태를 새 흐름 검사의 초기값으로 돌려놓는다.
void CValtanPatternFlowService::Harness_Reset()
{
	m_Snapshot = {};
	m_PendingStart = {};
	m_CurrentRequest = {};
	m_iNextRequestSequence = 1u;
	m_iNextControlSequence = 1u;
	m_iPendingStopControlSequence = 0u;
	m_iPendingStopStartedAtMilliseconds = 0u;
	m_HarnessInput = {};
}

NS_END
#endif
