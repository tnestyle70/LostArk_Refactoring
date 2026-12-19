// 발탄 패턴 시험 재생·재시작·다음 패턴 예약을 요청하고 Server 응답과 실행 수명 사건을 현재 상태에 반영한다.

#include "ValtanPatternTestService.h"
#include "Client_StdDefines.h"
#include "ActionPresentationTimeline.h"

#if !defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
#include "CombatHUDViewModel.h"
#include "NetworkManager.h"
#include "ValtanPatternFlowService.h"
#endif

#include <Windows.h>

using namespace LostArk::Shared;

NS_BEGIN(ValtanPatternTestServiceDetail)
constexpr uint64_t VERDICT_TIMEOUT_MILLISECONDS = 5000u;
constexpr uint64_t QUEUED_START_TIMEOUT_MILLISECONDS = 15000u;

// 호출 위치 · CValtanPatternTestService::Apply_ServerResult (반환값을 Rejection에 저장)
// 발탄 test이 거부된 서버 사유를 도구에 표시할 설명으로 변환한다.
string Describe_Rejection(const LostArk::Shared::VALTAN_TEST_RESULT eResult, const string& strBossPlacementId)
{
	using LostArk::Shared::VALTAN_TEST_RESULT;

	switch (eResult)
	{
	case VALTAN_TEST_RESULT::REJECTED_RELEASE_BUILD:
		return "Server Pattern Play is Debug-only; start the Debug Server.";
	case VALTAN_TEST_RESULT::REJECTED_WRONG_WORLD:
		return "The active Server room is not Valtan Arena.";
	case VALTAN_TEST_RESULT::REJECTED_NO_BOSS:
		return "No replicated Valtan exists at " + strBossPlacementId + ".";
	case VALTAN_TEST_RESULT::REJECTED_BOSS_DEAD:
		return "The replicated Valtan is dead; respawn or re-enter before replaying.";
	case VALTAN_TEST_RESULT::REJECTED_UNKNOWN_HEALTH_BAR:
		return "The Server encounter does not own this stable pattern ID.";
	case VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE:
		return "The Server rejected this pattern for the current boss state.";
	case VALTAN_TEST_RESULT::REJECTED_NOT_ARMED:
		return "The Server returned an invalid health-bar test state.";
	case VALTAN_TEST_RESULT::REJECTED_PLAYER_NOT_ENGAGED:
		return "A living combat-ready player must be inside Valtan engage range.";
	case VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST:
		return "The Server rejected a stale or reused request identity.";
	case VALTAN_TEST_RESULT::REJECTED_STALE_TEST:
		return "The predecessor test is no longer current on the Server.";
	case VALTAN_TEST_RESULT::REJECTED_NOT_OWNER:
		return "This Client session does not own the Server test.";
	case VALTAN_TEST_RESULT::REJECTED_NEXT_CHANGED:
		return "The Server Next reservation changed before this command arrived.";
	case VALTAN_TEST_RESULT::REJECTED_OCCURRENCE_PRESERVED:
		return "Restart preflight failed before the exact predecessor occurrence changed.";
	case VALTAN_TEST_RESULT::ARMED:
		return "The Server armed the request but did not queue the stable-ID pattern.";
	case VALTAN_TEST_RESULT::END:
	default:
		return "The Server returned an unexpected Pattern Play verdict.";
	}
}

// 호출 위치 · CValtanPatternTestService::Apply_ServerLifecycle (Revision에 Lifecycle.PinnedDefinitionRevision 전달)
// 긴 revision 문자열을 화면에 표시하기 위해 짧은 접두부로 줄인다.
string Short_Revision(const LostArk::Shared::GameplayDataRevision& Revision)
{
	string Text = LostArk::Shared::Format_GameplayDataRevision(Revision);

	if (Text.size() > 12u)
	{
		Text.resize(12u);
	}

	return Text.empty() ? string("INVALID") : Text;
}

// 호출 위치 · CValtanPatternTestService::Apply_ServerResult
// 요청 순번·작업·대상 등 서버 응답의 식별 정보가 제출한 명령과 정확히 일치하는지 확인한다.
bool Exact_CommandResult(
	const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& Request, const LostArk::Shared::S2C_VALTAN_TEST_RESULT& Result)
{
	return Request.iRequestSequence == Result.iRequestSequence && Request.eOperation == Result.eOperation &&
		   Request.iTargetHealthBar == Result.iTargetHealthBar &&
		   Request.strBossPlacementId == Result.strBossPlacementId && Request.strPatternId == Result.strPatternId &&
		   Request.iPredecessorRoomTestEpoch == Result.iPredecessorRoomTestEpoch &&
		   Request.iPredecessorPatternSequence == Result.iPredecessorPatternSequence &&
		   Request.iExpectedNextRequestSequence == Result.iExpectedNextRequestSequence &&
		   Request.ExpectedDefinitionRevision == Result.ExpectedDefinitionRevision &&
		   Request.ReplacementDefinitionRevision == Result.ReplacementDefinitionRevision;
}

// 호출 위치 · CValtanPatternTestService::Apply_ServerLifecycle (State에 Lifecycle.eState 전달)
// 수신한 생명주기 상태가 새로운 패턴 occurrence를 등록할 수 있는 단계인지 검사한다.
bool Can_IntroduceOccurrence(const LostArk::Shared::VALTAN_TEST_LIFECYCLE_STATE State)
{
	return VALTAN_TEST_LIFECYCLE_STATE::PENDING == State || VALTAN_TEST_LIFECYCLE_STATE::ACTIVE == State;
}
NS_END

using namespace ValtanPatternTestServiceDetail;

NS_BEGIN(Client)

// 처음 호출될 때 생성한 함수 지역 CValtanPatternTestService 인스턴스를 이후 호출에서도 같은 참조로 돌려준다.
// 호출 위치 · ClientReplicationDetail::Can_ReloadValtanPresentationWithoutResettingLiveSound(ClientReplication.cpp)
CValtanPatternTestService& CValtanPatternTestService::Get()
{
	static CValtanPatternTestService Instance;

	return Instance;
}

NS_END

// 직접 호출 · CEffect_Tool_V2::Update_ValtanServerPatternStatus(Effect_Tool_V2.cpp)
// eState의 VALTAN_PATTERN_TEST_STATE::IDLE 분기는 "IDLE"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char* Client::Describe_ValtanPatternTestState(const VALTAN_PATTERN_TEST_STATE eState)
{
	// 판단 1. eState의 각 값에 대응하는 문자열을 여기서 선택한다. VALTAN_PATTERN_TEST_STATE::IDLE에는 "IDLE"이 대응한다.
	switch (eState)
	{
	case VALTAN_PATTERN_TEST_STATE::IDLE:
		return "IDLE";
	case VALTAN_PATTERN_TEST_STATE::REQUEST_PENDING:
		return "REQUEST_PENDING";
	case VALTAN_PATTERN_TEST_STATE::RESTART_UNCONFIRMED:
		return "RESTART_UNCONFIRMED";
	case VALTAN_PATTERN_TEST_STATE::QUEUED:
		return "QUEUED";
	case VALTAN_PATTERN_TEST_STATE::ACTIVE:
		return "ACTIVE";
	case VALTAN_PATTERN_TEST_STATE::COMPLETED:
		return "COMPLETED";
	case VALTAN_PATTERN_TEST_STATE::REJECTED:
		return "REJECTED";
	case VALTAN_PATTERN_TEST_STATE::ABORTED:
		return "ABORTED";
	case VALTAN_PATTERN_TEST_STATE::END:
	default:
		return "INVALID";
	}
}

// 직접 호출 · CValtanBossTool::Render_NextPatternCard(ValtanBossTool.cpp)
// eState의 VALTAN_NEXT_PATTERN_STATE::NONE 분기는 "NONE"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char* Client::Describe_ValtanNextPatternState(const VALTAN_NEXT_PATTERN_STATE eState)
{
	// 판단 1. eState의 각 값에 대응하는 문자열을 여기서 선택한다. VALTAN_NEXT_PATTERN_STATE::NONE에는 "NONE"이 대응한다.
	switch (eState)
	{
	case VALTAN_NEXT_PATTERN_STATE::NONE:
		return "NONE";
	case VALTAN_NEXT_PATTERN_STATE::RESERVED:
		return "RESERVED";
	case VALTAN_NEXT_PATTERN_STATE::WAITING_FOR_PLAYER:
		return "WAITING_FOR_PLAYER";
	case VALTAN_NEXT_PATTERN_STATE::START_PENDING:
		return "START_PENDING";
	case VALTAN_NEXT_PATTERN_STATE::REJECTED:
		return "REJECTED";
	case VALTAN_NEXT_PATTERN_STATE::ABORTED:
		return "ABORTED";
	case VALTAN_NEXT_PATTERN_STATE::END:
	default:
		return "INVALID";
	}
}

// 직접 호출 · CValtanBossTool::Render_NextPatternCard(ValtanBossTool.cpp)
// eState의 VALTAN_NEXT_COMMAND_STATE::NONE 분기는 "NONE"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char* Client::Describe_ValtanNextCommandState(const VALTAN_NEXT_COMMAND_STATE eState)
{
	// 판단 1. eState의 각 값에 대응하는 문자열을 여기서 선택한다. VALTAN_NEXT_COMMAND_STATE::NONE에는 "NONE"이 대응한다.
	switch (eState)
	{
	case VALTAN_NEXT_COMMAND_STATE::NONE:
		return "NONE";
	case VALTAN_NEXT_COMMAND_STATE::WAITING_VERDICT:
		return "WAITING_VERDICT";
	case VALTAN_NEXT_COMMAND_STATE::UNCONFIRMED:
		return "UNCONFIRMED";
	case VALTAN_NEXT_COMMAND_STATE::END:
	default:
		return "INVALID";
	}
}

NS_BEGIN(Client)
// 현재 오디션 상태를 갱신하고 소비자·요청 조건을 검증한 뒤 발탄 패턴 오디션 요청과 보류 상태를 기록한다.
// 직접 호출 위치 · CValtanBossTool::Preview_SelectedFlowSlotIsolated(ValtanBossTool.cpp), CValtanBossTool::Update_PlayPreparation(ValtanBossTool.cpp), CValtanPatternTestService::Submit(ValtanPatternTestService.h).
bool CValtanPatternTestService::Submit(
	const string_view strConsumerId,
	const string_view strBossPlacementId,
	const string_view strPatternId,
	const LostArk::Shared::GameplayDataRevision& expectedActiveDefinitionRevision,
	const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& PinnedPatternSoundSourceReceipt,
	string& strOutStatus)
{
	Update();

	if (strConsumerId.empty() || strBossPlacementId.empty() || strPatternId.empty())
	{
		strOutStatus = "Pattern Play requires stable consumer, boss placement, and pattern IDs.";
		return false;
	}

	if (!expectedActiveDefinitionRevision.Is_Valid())
	{
		strOutStatus = "Pattern Play requires the exact Server-active definition revision.";
		return false;
	}

	if (!PinnedPatternSoundSourceReceipt.Is_Valid())
	{
		strOutStatus = "Pattern Play requires the exact admitted Pattern Sound source receipt.";
		return false;
	}

	if (Has_PlaybackOwnership() || Is_FlowInFlight())
	{
		strOutStatus = "Pattern Play is locked while a test, Next command, or ordered Flow owns playback.";
		return false;
	}

	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		strOutStatus = "Start and connect the Debug Server first.";
		return false;
	}

	if (0u == m_iNextRequestSequence)
	{
		strOutStatus = "Test request identities are exhausted; restart the Client session.";
		return false;
	}

	C2S_VALTAN_TEST_REQUEST Request{};
	Request.iRequestSequence = m_iNextRequestSequence;
	Request.eOperation = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID;
	Request.strBossPlacementId = strBossPlacementId;
	Request.strPatternId = strPatternId;
	Request.ExpectedDefinitionRevision = expectedActiveDefinitionRevision;

	if (!Send_Request(Request))
	{
		strOutStatus = "Could not send Server Pattern Play.";
		return false;
	}

	Advance_RequestSequence();
	m_Snapshot = {};
	m_RestartFallback = {};
	m_hasRestartFallback = false;
	m_NextSnapshot = {};
	m_NextCommand = {};
	m_Snapshot.eState = VALTAN_PATTERN_TEST_STATE::REQUEST_PENDING;
	m_Snapshot.iRequestSequence = Request.iRequestSequence;
	m_Snapshot.iWorldInboundGeneration = World_InboundGeneration();
	m_Snapshot.PinnedDefinitionRevision = expectedActiveDefinitionRevision;
	m_Snapshot.PinnedPatternSoundSourceReceipt = PinnedPatternSoundSourceReceipt;
	m_Snapshot.strConsumerId = strConsumerId;
	m_Snapshot.strBossPlacementId = strBossPlacementId;
	m_Snapshot.strPatternId = strPatternId;
	m_Snapshot.strStatus =
		"Waiting for the Server to reset only Valtan, keep the current arena, and queue this one Pattern from its first Stage.";
	m_iStateStartedAtMilliseconds = Now_Milliseconds();
	m_hasAuthoritativeLifecycle = false;
	strOutStatus = m_Snapshot.strStatus;

	return true;
}

// 현재 실행 상태와 요청 소비자를 확인한 뒤 활성 발탄 패턴의 재시작을 서버에 요청하고 상태를 기록한다.
// 직접 호출 위치 · CValtanBossTool::Restart_SelectedPattern(ValtanBossTool.cpp), CValtanBossTool::Restart_ServerPattern(ValtanBossTool.cpp), CValtanPatternTestService::Restart_ActivePattern(ValtanPatternTestService.h).
bool CValtanPatternTestService::Restart_ActivePattern(
	const string_view strConsumerId,
	const string_view strBossPlacementId,
	const string_view strPatternId,
	const LostArk::Shared::GameplayDataRevision& replacementActiveDefinitionRevision,
	const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& ExpectedPatternSoundSourceReceipt,
	string& strOutStatus)
{
	Update();

	if (strConsumerId.empty() || strBossPlacementId.empty() || strPatternId.empty())
	{
		strOutStatus = "Pattern Restart requires stable consumer, boss placement, and pattern IDs.";
		return false;
	}

	// 판단 1. 패턴 재시작은 같은 소비자·보스 배치·패턴 ID의 실행을 대상으로 한다. 전체 Flow나 다른 다음 패턴의
	// 시작을 이미 기다리는 동안에는 재시작을 겹치지 않는다.
	if (Is_FlowInFlight() || Is_FlowStartPending())
	{
		strOutStatus = "Pattern Restart cannot replace an ordered Flow or a pending Flow start.";
		return false;
	}

	if (m_NextSnapshot.Is_Live() || Has_PendingNextCommand())
	{
		strOutStatus = "Pattern Restart cannot discard a reserved or unresolved Next Pattern.";
		return false;
	}

	const bool bRestartableOccurrence = VALTAN_PATTERN_TEST_STATE::ACTIVE == m_Snapshot.eState ||
										VALTAN_PATTERN_TEST_STATE::COMPLETED == m_Snapshot.eState;

	if (!bRestartableOccurrence || !m_hasAuthoritativeLifecycle || 0u == m_Snapshot.iRoomTestEpoch ||
		0u == m_Snapshot.iObservedPatternSequence || !m_Snapshot.PinnedDefinitionRevision.Is_Valid())
	{
		strOutStatus = "Pattern Restart requires one authoritative ACTIVE or COMPLETED stable-ID occurrence.";
		return false;
	}

	if (!replacementActiveDefinitionRevision.Is_Valid())
	{
		strOutStatus = "Pattern Restart requires the exact saved and Server-active replacement definition revision.";
		return false;
	}

	if (!ExpectedPatternSoundSourceReceipt.Is_Valid() || !m_Snapshot.PinnedPatternSoundSourceReceipt.Is_Valid() ||
		ExpectedPatternSoundSourceReceipt != m_Snapshot.PinnedPatternSoundSourceReceipt)
	{
		strOutStatus =
			"Pattern Restart rejected because the exact predecessor occurrence is pinned to another Pattern Sound source receipt.";
		return false;
	}

	if (strConsumerId != m_Snapshot.strConsumerId || strBossPlacementId != m_Snapshot.strBossPlacementId ||
		strPatternId != m_Snapshot.strPatternId)
	{
		strOutStatus = "Pattern Restart may replace only the same consumer's exact active pattern.";
		return false;
	}

	if (!Is_Connected() || m_Snapshot.iWorldInboundGeneration != World_InboundGeneration())
	{
		strOutStatus = "Pattern Restart requires the same connected Server world session.";
		return false;
	}

	if (0u == m_iNextRequestSequence)
	{
		strOutStatus = "Test request identities are exhausted; restart the Client session.";
		return false;
	}

	C2S_VALTAN_TEST_REQUEST Request{};
	Request.iRequestSequence = m_iNextRequestSequence;
	Request.eOperation = VALTAN_TEST_OPERATION::RESTART_PATTERN_ID;
	Request.strBossPlacementId = strBossPlacementId;
	Request.strPatternId = strPatternId;
	Request.iPredecessorRoomTestEpoch = m_Snapshot.iRoomTestEpoch;
	Request.iPredecessorPatternSequence = m_Snapshot.iObservedPatternSequence;
	Request.ExpectedDefinitionRevision = m_Snapshot.PinnedDefinitionRevision;
	Request.ReplacementDefinitionRevision = replacementActiveDefinitionRevision;

	if (!Send_Request(Request))
	{
		strOutStatus = "Could not send Pattern Restart; the active occurrence is unchanged.";
		return false;
	}

	Advance_RequestSequence();
	m_RestartFallback = m_Snapshot;
	m_hasRestartFallback = true;
	m_Snapshot = {};
	m_Snapshot.eState = VALTAN_PATTERN_TEST_STATE::REQUEST_PENDING;
	m_Snapshot.iRequestSequence = Request.iRequestSequence;
	m_Snapshot.iWorldInboundGeneration = World_InboundGeneration();
	m_Snapshot.PinnedDefinitionRevision = Request.ReplacementDefinitionRevision;
	m_Snapshot.PinnedPatternSoundSourceReceipt = m_RestartFallback.PinnedPatternSoundSourceReceipt;
	m_Snapshot.strConsumerId = strConsumerId;
	m_Snapshot.strBossPlacementId = strBossPlacementId;
	m_Snapshot.strPatternId = strPatternId;
	m_Snapshot.strStatus =
		"Waiting for the Server to restart this exact one-Pattern occurrence from its first Stage while preserving the current arena.";
	m_iStateStartedAtMilliseconds = Now_Milliseconds();
	m_hasAuthoritativeLifecycle = false;
	strOutStatus = m_Snapshot.strStatus;

	return true;
}

// 서버 확정을 받지 못한 재시작 명령을 현재 요청 상태에서 재시도한다.
bool CValtanPatternTestService::Retry_UnconfirmedRestart(
	const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& ExpectedPatternSoundSourceReceipt, string& strOutStatus)
{
	Update();

	if (VALTAN_PATTERN_TEST_STATE::RESTART_UNCONFIRMED != m_Snapshot.eState || !m_hasRestartFallback ||
		0u == m_Snapshot.iRequestSequence || 0u == m_RestartFallback.iRoomTestEpoch ||
		0u == m_RestartFallback.iObservedPatternSequence || !m_RestartFallback.PinnedDefinitionRevision.Is_Valid() ||
		!m_Snapshot.PinnedDefinitionRevision.Is_Valid())
	{
		strOutStatus = "There is no unconfirmed exact Restart request to retry.";
		return false;
	}

	if (!ExpectedPatternSoundSourceReceipt.Is_Valid() ||
		ExpectedPatternSoundSourceReceipt != m_Snapshot.PinnedPatternSoundSourceReceipt ||
		ExpectedPatternSoundSourceReceipt != m_RestartFallback.PinnedPatternSoundSourceReceipt)
	{
		strOutStatus =
			"Restart retry rejected because its unresolved occurrence is pinned to another Pattern Sound source receipt.";
		return false;
	}

	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || m_Snapshot.iWorldInboundGeneration != World_InboundGeneration())
	{
		strOutStatus = "The original Restart world session is no longer connected.";
		return false;
	}

	C2S_VALTAN_TEST_REQUEST Request{};
	Request.iRequestSequence = m_Snapshot.iRequestSequence;
	Request.eOperation = VALTAN_TEST_OPERATION::RESTART_PATTERN_ID;
	Request.strBossPlacementId = m_Snapshot.strBossPlacementId;
	Request.strPatternId = m_Snapshot.strPatternId;
	Request.iPredecessorRoomTestEpoch = m_RestartFallback.iRoomTestEpoch;
	Request.iPredecessorPatternSequence = m_RestartFallback.iObservedPatternSequence;
	Request.ExpectedDefinitionRevision = m_RestartFallback.PinnedDefinitionRevision;
	Request.ReplacementDefinitionRevision = m_Snapshot.PinnedDefinitionRevision;

	if (!Send_Request(Request))
	{
		strOutStatus = "Could not retry the exact Restart receipt; no new request was created.";
		return false;
	}

	m_Snapshot.eState = VALTAN_PATTERN_TEST_STATE::RESTART_UNCONFIRMED;
	m_Snapshot.strStatus = "Retried the same exact Restart identity; waiting for its stored Server verdict.";
	m_iStateStartedAtMilliseconds = Now_Milliseconds();
	strOutStatus = m_Snapshot.strStatus;

	return true;
}

// 직접 호출 · CValtanBossTool::Queue_NextServerPattern(ValtanBossTool.cpp)
// 현재 실행·대기 상태에서 다음 패턴을 추가 예약할 수 있는지 검사한다.
bool CValtanPatternTestService::Can_QueueNextPattern(
	const string_view strBossPlacementId,
	const LostArk::Shared::GameplayDataRevision& expectedDefinitionRevision,
	string& strOutStatus) const
{
	LostArk::Shared::C2S_VALTAN_TEST_REQUEST Request{};

	return Prepare_NextCommand(strBossPlacementId, expectedDefinitionRevision, Request, strOutStatus);
}

// 소비자와 다음 패턴 ID를 확인하고 음향 원본 확인 기록을 포함해 후속 패턴 예약을 제출한다.
// 직접 호출 위치 · CValtanBossTool::Queue_NextServerPattern(ValtanBossTool.cpp), CValtanPatternTestService::Queue_NextPattern(ValtanPatternTestService.h).
bool CValtanPatternTestService::Queue_NextPattern(
	const string_view strConsumerId,
	const string_view strBossPlacementId,
	const string_view strPatternId,
	const LostArk::Shared::GameplayDataRevision& expectedDefinitionRevision,
	const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& PinnedPatternSoundSourceReceipt,
	string& strOutStatus)
{
	Update();

	if (strConsumerId.empty() || strPatternId.empty())
	{
		strOutStatus = "Next Pattern requires stable consumer, boss placement, and pattern IDs.";
		return false;
	}

	if (!PinnedPatternSoundSourceReceipt.Is_Valid())
	{
		strOutStatus = "Next Pattern requires the exact admitted Pattern Sound source receipt.";
		return false;
	}

	// 판단 1. 다음 패턴은 현재 재생에서 이어진다.
	// 예약 시점에 현재 실행이 승인받은 소리 원본을 대조해 서로 다른 저작본이 한 재생으로 이어지는 일을 막는다.
	if (!Verify_PatternSoundSourceReceipt(PinnedPatternSoundSourceReceipt, strOutStatus))
	{
		strOutStatus = "Next Pattern rejected by its predecessor Pattern Sound receipt: " + strOutStatus;
		return false;
	}

	LostArk::Shared::C2S_VALTAN_TEST_REQUEST Request{};

	if (!Prepare_NextCommand(strBossPlacementId, expectedDefinitionRevision, Request, strOutStatus))
	{
		return false;
	}

	Request.strPatternId = strPatternId;

	return Send_NextCommand(std::move(Request), strConsumerId, PinnedPatternSoundSourceReceipt, strOutStatus);
}

// 예약한 다음 패턴의 명령·스냅샷 상태를 비운다.
bool CValtanPatternTestService::Clear_NextPattern(string& strOutStatus)
{
	Update();

	// 판단 1. 서버가 다음 패턴의 예약을 이미 사용했다면 취소할 대상이 사라졌다.
	// 새 패턴의 ACTIVE 통지를 받은 뒤에야 그 실행을 기준으로 다음 명령을 보낼 수 있다.
	if (!m_NextSnapshot.Is_Live() || m_NextSnapshot.bReservationConsumed ||
		0u == m_NextSnapshot.iPredecessorPatternSequence || Has_PendingNextCommand())
	{
		strOutStatus =
			m_NextSnapshot.Is_Live() &&
					(m_NextSnapshot.bReservationConsumed || 0u == m_NextSnapshot.iPredecessorPatternSequence)
				? "The Server already consumed this reservation. The promoted pattern must become ACTIVE before another Next command."
				: "Cancel requires an approved Next reservation and no unresolved Next command.";
		return false;
	}

	C2S_VALTAN_TEST_REQUEST Request{};
	Request.eOperation = VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID;
	Request.strBossPlacementId = m_NextSnapshot.strBossPlacementId;
	Request.strPatternId = m_NextSnapshot.strPatternId;
	Request.iPredecessorRoomTestEpoch = m_NextSnapshot.iRoomTestEpoch;
	Request.iPredecessorPatternSequence = m_NextSnapshot.iPredecessorPatternSequence;
	Request.iExpectedNextRequestSequence = m_NextSnapshot.iRequestSequence;
	Request.ExpectedDefinitionRevision = m_NextSnapshot.PinnedDefinitionRevision;

	if (!Request.ExpectedDefinitionRevision.Is_Valid())
	{
		strOutStatus = "Cancel requires the exact admitted Next definition revision.";
		return false;
	}

	return Send_NextCommand(
		std::move(Request),
		m_NextSnapshot.strConsumerId,
		m_NextSnapshot.PinnedPatternSoundSourceReceipt,
		strOutStatus);
}

bool CValtanPatternTestService::Retry_NextPatternCommand(
	const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& ExpectedPatternSoundSourceReceipt, string& strOutStatus)
{
	// 판단 1. 확인을 기다리던 다음 패턴 명령을 재시도할 수 있는지 확인하고 다시 제출한다.
	Update();

	if (VALTAN_NEXT_COMMAND_STATE::UNCONFIRMED != m_NextCommand.eState)
	{
		strOutStatus = "Only an unconfirmed Next command can retry its original identity.";
		return false;
	}

	if (!ExpectedPatternSoundSourceReceipt.Is_Valid() ||
		ExpectedPatternSoundSourceReceipt != m_NextCommand.PinnedPatternSoundSourceReceipt)
	{
		strOutStatus =
			"Next retry rejected because its unresolved command is pinned to another Pattern Sound source receipt.";
		return false;
	}

	if (!Is_Connected() || !Send_Request(m_NextCommand.Request))
	{
		strOutStatus = "Could not retry the Next command; its unresolved identity was preserved.";
		return false;
	}

	m_NextCommand.eState = VALTAN_NEXT_COMMAND_STATE::WAITING_VERDICT;
	m_NextCommand.iSentAtMilliseconds = Now_Milliseconds();
	m_NextCommand.strStatus = "Retried the exact Next command; waiting for the Server's original verdict.";
	strOutStatus = m_NextCommand.strStatus;

	return true;
}

// 서버 수신 결과와 요청 타임아웃을 처리해 현재·후속 패턴 재생 상태를 갱신한다.
void CValtanPatternTestService::Update()
{
	const uint64_t iGeneration = World_InboundGeneration();
	const bool bWorldChanged =
		((m_Snapshot.Is_InFlight() || VALTAN_PATTERN_TEST_STATE::COMPLETED == m_Snapshot.eState) &&
		 m_Snapshot.iWorldInboundGeneration != iGeneration) ||
		(m_NextSnapshot.Is_Live() && m_NextSnapshot.iWorldInboundGeneration != iGeneration) ||
		(Has_PendingNextCommand() && m_NextCommand.iWorldInboundGeneration != iGeneration);

	/* Invalidate before draining. A completed hold cannot adopt packets from
	   a previous connection, level, or world inbound generation. */
	const bool connected = Is_Connected();

	// 판단 1. 재연결이나 월드 세대 변경 뒤에는 지난 방의 응답을 같은 패턴의 진행으로 쓸 수 없다. 현재 세대의 명령
	// 결과와 생명주기만 소비한다.
	if (!connected || bWorldChanged)
	{
		if (Needs_FrameUpdate(connected, iGeneration))
		{
			Abort_WorldSession(
				bWorldChanged ? "Pattern Play and Next were cancelled because the Client world session changed."
							  : "The Server disconnected; current playback and Next ownership were cancelled.");
		}

		S2C_VALTAN_TEST_RESULT DiscardResult{};

		while (Consume_Result(DiscardResult))
		{
		}

		S2C_VALTAN_TEST_LIFECYCLE DiscardLifecycle{};

		while (Consume_Lifecycle(DiscardLifecycle))
		{
		}

		return;
	}

	S2C_VALTAN_TEST_RESULT Result{};

	while (Consume_Result(Result))
	{
		Apply_ServerResult(Result);
	}

	S2C_VALTAN_TEST_LIFECYCLE Lifecycle{};

	while (Consume_Lifecycle(Lifecycle))
	{
		Apply_ServerLifecycle(Lifecycle);
	}

	/* The versioned server lifecycle is the authority. HUD inference is only
	   the original Play fallback; it never promotes a Next reservation. */
#if !defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	if (!m_hasAuthoritativeLifecycle && !m_hasRestartFallback)
	{
		const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

		Observe_Boss(
			Boss.isValid,
			Boss.isValid ? string_view(Boss.strPatternId) : string_view{},
			Boss.isValid ? Boss.iPatternSequence : 0u);
	}
#endif
	const uint64_t iElapsed = Now_Milliseconds() - m_iStateStartedAtMilliseconds;

	if (VALTAN_PATTERN_TEST_STATE::REQUEST_PENDING == m_Snapshot.eState && iElapsed > VERDICT_TIMEOUT_MILLISECONDS)
	{
		if (m_hasRestartFallback)
		{
			m_Snapshot.eState = VALTAN_PATTERN_TEST_STATE::RESTART_UNCONFIRMED;
			m_Snapshot.strStatus =
				"Restart verdict is unconfirmed. The Server may still own the old or replacement occurrence; retry only this exact request or reconnect.";
			m_iStateStartedAtMilliseconds = Now_Milliseconds();
		}
		else
		{
			Set_Terminal(VALTAN_PATTERN_TEST_STATE::ABORTED, "Timed out waiting for the Server Pattern Play verdict.");
		}
	}
	else if (VALTAN_PATTERN_TEST_STATE::QUEUED == m_Snapshot.eState && iElapsed > QUEUED_START_TIMEOUT_MILLISECONDS)
	{
		if (m_hasRestartFallback)
		{
			m_Snapshot.eState = VALTAN_PATTERN_TEST_STATE::RESTART_UNCONFIRMED;
			m_Snapshot.strStatus =
				"Restart was queued but its replacement lifecycle is unconfirmed. Retry the exact receipt; do not submit another pattern.";
			m_iStateStartedAtMilliseconds = Now_Milliseconds();
		}
		else
		{
			Set_Terminal(
				VALTAN_PATTERN_TEST_STATE::ABORTED,
				"The queued pattern did not appear in a replicated boss snapshot in time.");
		}
	}

	/* Reservation, player-wait and start-pending do not use Play's 15s timer.
	   A 5s control timeout retains ownership and the exact retry payload. */
	if (VALTAN_NEXT_COMMAND_STATE::WAITING_VERDICT == m_NextCommand.eState &&
		Now_Milliseconds() - m_NextCommand.iSentAtMilliseconds > VERDICT_TIMEOUT_MILLISECONDS)
	{
		m_NextCommand.eState = VALTAN_NEXT_COMMAND_STATE::UNCONFIRMED;
		m_NextCommand.strStatus =
			"Next command is unconfirmed. Retry the same request; approved reservation and playback remain unchanged.";
	}
}

// 실행·재시작·다음 패턴 예약이 진행 중이어서 사운드 원본 수정을 막아야 하는지 확인한다.
bool CValtanPatternTestService::Has_PatternSoundMutationBarrier() const
{
	return m_Snapshot.Is_InFlight() || m_hasRestartFallback || m_NextSnapshot.Is_Live() || Has_PendingNextCommand();
}

bool CValtanPatternTestService::Verify_PatternSoundSourceReceipt(
	const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& CurrentReceipt, string& strOutStatus) const
{
	// 판단 1. 현재 사용할 패턴 사운드 소스가 승인된 수령 정보와 일치하는지 확인한다.
	if (!CurrentReceipt.Is_Valid())
	{
		strOutStatus = "Pattern Sound receipt verification requires a valid S receipt.";
		return false;
	}

	const auto Verify =
		[&CurrentReceipt,
		 &strOutStatus](const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& Pinned, const char_t* const pOwner) -> bool
	{
		if (!Pinned.Is_Valid() || Pinned != CurrentReceipt)
		{
			strOutStatus = string(pOwner) + " is pinned to a different Pattern Sound source receipt.";
			return false;
		}

		return true;
	};

	if ((m_Snapshot.Is_InFlight() || VALTAN_PATTERN_TEST_STATE::COMPLETED == m_Snapshot.eState) &&
		!Verify(m_Snapshot.PinnedPatternSoundSourceReceipt, "The isolated occurrence"))
	{
		return false;
	}

	if (m_hasRestartFallback && !Verify(m_RestartFallback.PinnedPatternSoundSourceReceipt, "The Restart predecessor"))
	{
		return false;
	}

	if (m_NextSnapshot.Is_Live() &&
		!Verify(m_NextSnapshot.PinnedPatternSoundSourceReceipt, "The approved Next reservation"))
	{
		return false;
	}

	if (Has_PendingNextCommand() &&
		!Verify(m_NextCommand.PinnedPatternSoundSourceReceipt, "The unresolved Next command"))
	{
		return false;
	}

	strOutStatus.clear();

	return true;
}

// 호출 위치 · CValtanPatternTestService::Update
// 현재 아레나에서 관측한 발탄의 배치·생존·패턴 정보를 test 추적 상태와 대조한다.
void CValtanPatternTestService::Observe_Boss(
	const bool bBossValid, const string_view strPatternId, const uint32_t iPatternSequence)
{
	// 판단 1. 서버가 명시적 생명주기를 보냈으면 보스 스냅샷의 모양으로 상태를 다시 추측하지 않는다. 관측 기반 전환은 그
	// 정보가 없는 실행에만 쓴다.
	if (m_hasAuthoritativeLifecycle)
	{
		return;
	}

	if (VALTAN_PATTERN_TEST_STATE::QUEUED == m_Snapshot.eState && bBossValid && strPatternId == m_Snapshot.strPatternId)
	{
		m_Snapshot.eState = VALTAN_PATTERN_TEST_STATE::ACTIVE;
		m_Snapshot.iObservedPatternSequence = iPatternSequence;
		m_Snapshot.strStatus = "The replicated Server pattern is active on the current boss snapshot.";
		m_iStateStartedAtMilliseconds = Now_Milliseconds();
		return;
	}

	if (VALTAN_PATTERN_TEST_STATE::ACTIVE == m_Snapshot.eState && bBossValid &&
		(strPatternId != m_Snapshot.strPatternId || iPatternSequence != m_Snapshot.iObservedPatternSequence))
	{
		Set_Terminal(VALTAN_PATTERN_TEST_STATE::COMPLETED, "The replicated boss advanced beyond the tested pattern.");
	}
}

// 호출 위치 · CValtanPatternTestService::Apply_ServerResult
// 패턴 실행을 최종 상태로 전환하고 사유와 전환 시각을 기록한다.
void CValtanPatternTestService::Set_Terminal(const VALTAN_PATTERN_TEST_STATE eState, string strStatus)
{
	m_Snapshot.eState = eState;
	m_Snapshot.strStatus = std::move(strStatus);
	m_iStateStartedAtMilliseconds = Now_Milliseconds();
}

// 호출 위치 · CValtanPatternTestService::Queue_NextPattern
// 준비한 다음 패턴 명령을 서버에 보내고 응답을 추적할 상태를 보관한다.
bool CValtanPatternTestService::Send_NextCommand(
	LostArk::Shared::C2S_VALTAN_TEST_REQUEST Request,
	const string_view strConsumerId,
	const VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& PinnedPatternSoundSourceReceipt,
	string& strOutStatus)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || 0u == m_iNextRequestSequence)
	{
		strOutStatus = !Is_Connected() ? "Start and connect the Debug Server first."
									   : "Test request identities are exhausted; restart the Client session.";
		return false;
	}

	if (!PinnedPatternSoundSourceReceipt.Is_Valid())
	{
		strOutStatus = "Next command requires one valid Pattern Sound source receipt.";
		return false;
	}

	Request.iRequestSequence = m_iNextRequestSequence;

	if (!Send_Request(Request))
	{
		strOutStatus = "Could not send the Next command; current playback and the approved reservation were preserved.";
		return false;
	}

	Advance_RequestSequence();
	m_NextCommand = {};
	m_NextCommand.eState = VALTAN_NEXT_COMMAND_STATE::WAITING_VERDICT;
	m_NextCommand.Request = std::move(Request);
	m_NextCommand.PinnedPatternSoundSourceReceipt = PinnedPatternSoundSourceReceipt;
	m_NextCommand.iWorldInboundGeneration = World_InboundGeneration();
	m_NextCommand.iSentAtMilliseconds = Now_Milliseconds();
	m_NextCommand.strConsumerId = strConsumerId;
	m_NextCommand.strStatus = "Waiting for the exact Server Next command verdict.";
	strOutStatus = m_NextCommand.strStatus;

	return true;
}

// 호출 위치 · CValtanPatternTestService::Can_QueueNextPattern
// 안정적인 보스 배치 ID와 대상 정보를 확보한 뒤 다음 패턴 요청 후보를 작성한다.
bool CValtanPatternTestService::Prepare_NextCommand(
	const string_view strBossPlacementId,
	const LostArk::Shared::GameplayDataRevision& expectedDefinitionRevision,
	LostArk::Shared::C2S_VALTAN_TEST_REQUEST& Request,
	string& strOutStatus) const
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (strBossPlacementId.empty())
	{
		strOutStatus = "Next Pattern requires a stable boss placement ID.";
		return false;
	}

	if (!expectedDefinitionRevision.Is_Valid())
	{
		strOutStatus = "Next Pattern requires the exact admitted predecessor definition revision.";
		return false;
	}

	if (!Is_Connected() || 0u == m_iNextRequestSequence)
	{
		strOutStatus = !Is_Connected() ? "Start and connect the Debug Server first."
									   : "Test request identities are exhausted; restart the Client session.";
		return false;
	}

	if (Has_PendingNextCommand())
	{
		strOutStatus = "Resolve or retry the pending Next command before choosing another pattern.";
		return false;
	}

	if (Is_FlowStartPending())
	{
		strOutStatus = "Wait for the pending Flow start or restart before choosing Next Pattern.";
		return false;
	}

	uint32_t iEpoch = 0u;
	uint32_t iPredecessorSequence = 0u;
	uint32_t iNextToken = 0u;
	bool bLivePredecessor = false;

	if (m_NextSnapshot.Is_Live())
	{
		if (m_NextSnapshot.bReservationConsumed || 0u == m_NextSnapshot.iPredecessorPatternSequence)
		{
			strOutStatus = "Next is starting. Wait for its ACTIVE lifecycle before choosing another pattern.";
			return false;
		}

		if (0u == m_NextSnapshot.iRoomTestEpoch ||
			m_NextSnapshot.iWorldInboundGeneration != World_InboundGeneration() ||
			strBossPlacementId != m_NextSnapshot.strBossPlacementId)
		{
			strOutStatus = "The approved Next reservation does not belong to this boss and world session.";
			return false;
		}

		/* A live Product/Flow predecessor has no isolated current snapshot.
		   Its approved reservation still owns the full replacement CAS tuple. */
		iEpoch = m_NextSnapshot.iRoomTestEpoch;
		iPredecessorSequence = m_NextSnapshot.iPredecessorPatternSequence;
		iNextToken = m_NextSnapshot.iRequestSequence;

		if (m_NextSnapshot.PinnedDefinitionRevision != expectedDefinitionRevision)
		{
			strOutStatus = "The approved Next reservation belongs to another gameplay definition revision.";
			return false;
		}
	}
	else
	{
		const bool bPredecessorReady = (VALTAN_PATTERN_TEST_STATE::QUEUED == m_Snapshot.eState ||
										VALTAN_PATTERN_TEST_STATE::ACTIVE == m_Snapshot.eState ||
										VALTAN_PATTERN_TEST_STATE::COMPLETED == m_Snapshot.eState) &&
									   m_hasAuthoritativeLifecycle && 0u != m_Snapshot.iRoomTestEpoch &&
									   0u != m_Snapshot.iObservedPatternSequence &&
									   m_Snapshot.iWorldInboundGeneration == World_InboundGeneration() &&
									   strBossPlacementId == m_Snapshot.strBossPlacementId;

		if (bPredecessorReady && !Is_FlowInFlight())
		{
			if (m_Snapshot.PinnedDefinitionRevision != expectedDefinitionRevision)
			{
				strOutStatus = "The isolated predecessor belongs to another gameplay definition revision.";
				return false;
			}

			iEpoch = m_Snapshot.iRoomTestEpoch;
			iPredecessorSequence = m_Snapshot.iObservedPatternSequence;
		}
		else
		{
			if (m_Snapshot.Is_InFlight() && !Is_FlowInFlight())
			{
				strOutStatus = "Wait for the current isolated test's authoritative lifecycle.";
				return false;
			}

			if (!Read_LivePatternSequence(iPredecessorSequence))
			{
				strOutStatus = "Next Pattern needs a living replicated Valtan in the active Server room.";
				return false;
			}

			bLivePredecessor = true;
		}
	}

	if ((numeric_limits<uint32_t>::max)() == iPredecessorSequence)
	{
		strOutStatus = "The predecessor pattern sequence is exhausted; start a new isolated test.";
		return false;
	}

	Request.eOperation = bLivePredecessor ? VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID
										  : VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID;
	Request.strBossPlacementId = strBossPlacementId;
	Request.iPredecessorRoomTestEpoch = iEpoch;
	Request.iPredecessorPatternSequence = iPredecessorSequence;
	Request.iExpectedNextRequestSequence = iNextToken;
	Request.ExpectedDefinitionRevision = expectedDefinitionRevision;
	strOutStatus.clear();

	return true;
}

// 호출 위치 · CValtanPatternTestService::Apply_ServerResult
// 서버가 승인한 다음 패턴 명령을 대기 상태에 반영한다.
void CValtanPatternTestService::Accept_NextCommand(
	const uint32_t iRoomTestEpoch, const uint32_t iExpectedPatternSequence)
{
	const auto& Request = m_NextCommand.Request;
	const bool bAdoptsLivePredecessor =
		LostArk::Shared::VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID == Request.eOperation;
	const auto PinnedRevision = Request.ExpectedDefinitionRevision;
	const bool bPresentationAvailable = m_NextSnapshot.Is_Live()
											? m_NextSnapshot.isPresentationRevisionAvailable
											: (!bAdoptsLivePredecessor && m_Snapshot.isPresentationRevisionAvailable);

	m_NextSnapshot = {};
	m_NextSnapshot.eState = VALTAN_NEXT_PATTERN_STATE::RESERVED;
	m_NextSnapshot.iRequestSequence = Request.iRequestSequence;
	m_NextSnapshot.iWorldInboundGeneration = m_NextCommand.iWorldInboundGeneration;
	m_NextSnapshot.iRoomTestEpoch = iRoomTestEpoch;
	m_NextSnapshot.iPredecessorPatternSequence = Request.iPredecessorPatternSequence;
	m_NextSnapshot.iExpectedPatternSequence =
		0u == iExpectedPatternSequence ? Request.iPredecessorPatternSequence + 1u : iExpectedPatternSequence;
	m_NextSnapshot.PinnedDefinitionRevision = PinnedRevision;
	m_NextSnapshot.PinnedPatternSoundSourceReceipt = m_NextCommand.PinnedPatternSoundSourceReceipt;
	m_NextSnapshot.isPresentationRevisionAvailable = bPresentationAvailable;
	m_NextSnapshot.strConsumerId = m_NextCommand.strConsumerId;
	m_NextSnapshot.strBossPlacementId = Request.strBossPlacementId;
	m_NextSnapshot.strPatternId = Request.strPatternId;
	m_NextSnapshot.strStatus = "Server reserved Next Pattern after the current test's terminal stage.";
	m_NextCommand.eState = VALTAN_NEXT_COMMAND_STATE::NONE;
	m_NextCommand.strStatus = "Server approved the Next reservation.";
}

// 서버 test 결과를 현재 요청의 순번·대상과 대조해 승인 또는 거부를 반영한다.
void CValtanPatternTestService::Apply_ServerResult(const LostArk::Shared::S2C_VALTAN_TEST_RESULT& Result)
{
	const bool bInitialPlay = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID == Result.eOperation;
	const bool bRestart = VALTAN_TEST_OPERATION::RESTART_PATTERN_ID == Result.eOperation;

	// 판단 1. 최초 재생과 재시작 응답은 맞춰야 할 요청 순서와 기존 회차가 다르다. 현재 대기 상태에 해당하는 응답만
	// 승인해 늦게 온 이전 결과를 무시한다.
	if (bInitialPlay || bRestart)
	{
		if ((VALTAN_PATTERN_TEST_STATE::REQUEST_PENDING != m_Snapshot.eState &&
			 VALTAN_PATTERN_TEST_STATE::RESTART_UNCONFIRMED != m_Snapshot.eState) ||
			Result.iRequestSequence != m_Snapshot.iRequestSequence ||
			Result.strBossPlacementId != m_Snapshot.strBossPlacementId ||
			Result.strPatternId != m_Snapshot.strPatternId)
		{
			return;
		}

		// 예외 1. 재시작 결과에서만 이전 회차와 비교한다. 보존한 실행이 있어야 하며 결과의 선행 방 회차와 패턴 순번이 그 실행과
		// 같아야 한다.
		// 예외 2. 예상 다음 요청은 0이고 기존·교체 정의 리비전이 각각 이전·현재 스냅샷과 일치해야 한다. 불일치 응답은 상태를
		// 바꾸지 않고 무시한다.
		if (bRestart &&
			(!m_hasRestartFallback || Result.iPredecessorRoomTestEpoch != m_RestartFallback.iRoomTestEpoch ||
			 Result.iPredecessorPatternSequence != m_RestartFallback.iObservedPatternSequence ||
			 0u != Result.iExpectedNextRequestSequence ||
			 Result.ExpectedDefinitionRevision != m_RestartFallback.PinnedDefinitionRevision ||
			 Result.ReplacementDefinitionRevision != m_Snapshot.PinnedDefinitionRevision))
		{
			return;
		}

		if (bInitialPlay &&
			(0u != Result.iPredecessorRoomTestEpoch || 0u != Result.iPredecessorPatternSequence ||
			 0u != Result.iExpectedNextRequestSequence || !m_Snapshot.PinnedDefinitionRevision.Is_Valid() ||
			 Result.ExpectedDefinitionRevision != m_Snapshot.PinnedDefinitionRevision ||
			 Result.ReplacementDefinitionRevision.Is_Valid()))
		{
			return;
		}

		if (VALTAN_TEST_RESULT::QUEUED == Result.eResult)
		{
			m_Snapshot.eState = VALTAN_PATTERN_TEST_STATE::QUEUED;
			m_Snapshot.strStatus = "Server queued the full fixed-tick pattern.";
			m_iStateStartedAtMilliseconds = Now_Milliseconds();
		}
		else if (
			bRestart && m_hasRestartFallback && VALTAN_TEST_RESULT::REJECTED_OCCURRENCE_PRESERVED == Result.eResult)
		{
			const string Rejection = Describe_Rejection(Result.eResult, m_Snapshot.strBossPlacementId);

			m_Snapshot = std::move(m_RestartFallback);
			m_RestartFallback = {};
			m_hasRestartFallback = false;
			m_hasAuthoritativeLifecycle = VALTAN_PATTERN_TEST_STATE::ACTIVE == m_Snapshot.eState ||
										  VALTAN_PATTERN_TEST_STATE::COMPLETED == m_Snapshot.eState;
			m_Snapshot.strStatus =
				"Restart preflight rejected; the exact previous Server occurrence remains authoritative. " + Rejection;
			m_iStateStartedAtMilliseconds = Now_Milliseconds();
		}
		else if (bRestart)
		{
			const string Rejection = Describe_Rejection(Result.eResult, m_Snapshot.strBossPlacementId);

			m_RestartFallback = {};
			m_hasRestartFallback = false;
			m_hasAuthoritativeLifecycle = false;
			Set_Terminal(
				VALTAN_PATTERN_TEST_STATE::REJECTED,
				"Restart rejected; the predecessor is no longer assumed current. " + Rejection);
		}
		else
		{
			Set_Terminal(
				VALTAN_PATTERN_TEST_STATE::REJECTED,
				Describe_Rejection(Result.eResult, m_Snapshot.strBossPlacementId));
		}

		return;
	}

	if (!Has_PendingNextCommand() || !Exact_CommandResult(m_NextCommand.Request, Result))
	{
		return;
	}

	if ((VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID == Result.eOperation ||
		 VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID == Result.eOperation) &&
		VALTAN_TEST_RESULT::QUEUED == Result.eResult)
	{
		if (VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID == Result.eOperation)
		{
			/* The verdict echoes epoch zero. Only the exact lifecycle supplies
			   the Server-issued chain epoch; keep retry ownership until then. */
			m_NextCommand.strStatus = "Server approved live Next; waiting for its authoritative reservation lifecycle.";
		}
		else
		{
			Accept_NextCommand(Result.iPredecessorRoomTestEpoch);
		}

		return;
	}

	if (VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID == Result.eOperation &&
		VALTAN_TEST_RESULT::CLEARED == Result.eResult)
	{
		if (m_NextSnapshot.iRequestSequence == Result.iExpectedNextRequestSequence &&
			m_NextSnapshot.iRoomTestEpoch == Result.iPredecessorRoomTestEpoch &&
			m_NextSnapshot.iPredecessorPatternSequence == Result.iPredecessorPatternSequence &&
			m_NextSnapshot.strPatternId == Result.strPatternId)
		{
			m_NextSnapshot = {};
			m_NextSnapshot.strStatus = "Server cleared the reserved Next Pattern.";
		}

		m_NextCommand.eState = VALTAN_NEXT_COMMAND_STATE::NONE;
		m_NextCommand.strStatus = "Server confirmed cancellation of the exact Next reservation.";
		return;
	}

	if (VALTAN_TEST_RESULT::DUPLICATE_IGNORED == Result.eResult || VALTAN_TEST_RESULT::ARMED == Result.eResult ||
		VALTAN_TEST_RESULT::QUEUED == Result.eResult || VALTAN_TEST_RESULT::CLEARED == Result.eResult)
	{
		m_NextCommand.eState = VALTAN_NEXT_COMMAND_STATE::UNCONFIRMED;
		m_NextCommand.strStatus =
			"Next requires its original operation-specific verdict; retry the same unresolved request.";
		return;
	}

	/* A rejected replacement or clear never deletes the approved B snapshot. */
	m_NextCommand.eState = VALTAN_NEXT_COMMAND_STATE::NONE;
	m_NextCommand.strStatus = Describe_Rejection(Result.eResult, Result.strBossPlacementId);

	if (!m_NextSnapshot.Is_Live() && (VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID == Result.eOperation ||
									  VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID == Result.eOperation))
	{
		m_NextSnapshot.eState = VALTAN_NEXT_PATTERN_STATE::REJECTED;
		m_NextSnapshot.strStatus = m_NextCommand.strStatus;
	}
}

// 서버의 생명주기 상태와 occurrence 식별자를 현재 발탄 test에 반영한다.
void CValtanPatternTestService::Apply_ServerLifecycle(const LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE& Lifecycle)
{
	/* A Restart temporarily changes the visible request identity, but the exact
	   predecessor can still finish while its replacement verdict is in flight.
	   Retain that authoritative edge in the fallback instead of dropping it and
	   later reviving a stale ACTIVE snapshot from a preserved-preflight result. */
	if (m_hasRestartFallback && Lifecycle.iRequestSequence == m_RestartFallback.iRequestSequence &&
		Lifecycle.iRoomTestEpoch == m_RestartFallback.iRoomTestEpoch &&
		Lifecycle.iPatternSequence == m_RestartFallback.iObservedPatternSequence &&
		Lifecycle.strPatternId == m_RestartFallback.strPatternId &&
		Lifecycle.PinnedDefinitionRevision == m_RestartFallback.PinnedDefinitionRevision)
	{
		// 판단 1. 다음 패턴에 속하는 생명주기는 현재 실행보다 먼저 구별해 넘긴다. 서로 다른 회차에 같은 패턴 ID가 있어도
		// 현재 패턴을 잘못 종료하지 않는다.
		switch (Lifecycle.eState)
		{
		case VALTAN_TEST_LIFECYCLE_STATE::ACTIVE:
			m_RestartFallback.eState = VALTAN_PATTERN_TEST_STATE::ACTIVE;
			m_RestartFallback.strStatus = "Server reconciliation confirms the Restart predecessor is ACTIVE.";
			break;
		case VALTAN_TEST_LIFECYCLE_STATE::COMPLETED:
			m_RestartFallback.eState = VALTAN_PATTERN_TEST_STATE::COMPLETED;
			m_RestartFallback.strStatus = "Server reconciliation confirms the Restart predecessor COMPLETED.";
			break;
		case VALTAN_TEST_LIFECYCLE_STATE::ABORTED:
			m_RestartFallback.eState = VALTAN_PATTERN_TEST_STATE::ABORTED;
			m_RestartFallback.strStatus =
				"Server reconciliation ABORTED the Restart predecessor: " + Lifecycle.strReason;
			break;
		default:
			break;
		}

		return;
	}

	if (Apply_NextLifecycle(Lifecycle))
	{
		return;
	}

	const bool bCompletedAbort = VALTAN_PATTERN_TEST_STATE::COMPLETED == m_Snapshot.eState &&
								 VALTAN_TEST_LIFECYCLE_STATE::ABORTED == Lifecycle.eState;
	const bool bHasOccurrence = m_hasAuthoritativeLifecycle && 0u != m_Snapshot.iObservedPatternSequence;
	const bool bSameOccurrence = bHasOccurrence && m_Snapshot.iObservedPatternSequence == Lifecycle.iPatternSequence;
	const bool bNewOccurrence =
		bHasOccurrence && !bSameOccurrence && Can_IntroduceOccurrence(Lifecycle.eState) &&
		CActionPresentationTimeline::Is_ForwardTick(Lifecycle.iPatternSequence, m_Snapshot.iObservedPatternSequence);

	// 예외 1. 진행 중인 실행이나 허용된 완료 후 중단이 아니면 수신을 끝낸다. 요청 순번·패턴 ID가 같고 방 회차·패턴
	// 순번이 0이 아니어야 한다.
	// 예외 2. 고정 정의 리비전과 이미 알려진 방 회차를 대조한다. 발생을 추적 중이면 같은 발생이나 허용된 새 발생만 받으며
	// 오래된 생명주기는 버린다.
	if ((!m_Snapshot.Is_InFlight() && !bCompletedAbort) || Lifecycle.iRequestSequence != m_Snapshot.iRequestSequence ||
		Lifecycle.strPatternId != m_Snapshot.strPatternId || 0u == Lifecycle.iRoomTestEpoch ||
		0u == Lifecycle.iPatternSequence || !Lifecycle.PinnedDefinitionRevision.Is_Valid() ||
		(0u != m_Snapshot.iRoomTestEpoch && m_Snapshot.iRoomTestEpoch != Lifecycle.iRoomTestEpoch) ||
		(!bHasOccurrence && m_Snapshot.PinnedDefinitionRevision.Is_Valid() &&
		 m_Snapshot.PinnedDefinitionRevision != Lifecycle.PinnedDefinitionRevision) ||
		(bHasOccurrence && m_Snapshot.PinnedDefinitionRevision != Lifecycle.PinnedDefinitionRevision) ||
		(bHasOccurrence && !bSameOccurrence && !bNewOccurrence))
	{
		return;
	}

	if (VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED == Lifecycle.eState ||
		VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER == Lifecycle.eState)
	{
		return;
	}

	/* The exact replacement lifecycle proves that the old occurrence has been
	   retired. Its late ABORTED event has the old request identity and is ignored. */
	m_RestartFallback = {};
	m_hasRestartFallback = false;
	m_hasAuthoritativeLifecycle = true;
	m_Snapshot.iRoomTestEpoch = Lifecycle.iRoomTestEpoch;
	m_Snapshot.iObservedPatternSequence = Lifecycle.iPatternSequence;
	m_Snapshot.PinnedDefinitionRevision = Lifecycle.PinnedDefinitionRevision;
	m_Snapshot.isPresentationRevisionAvailable = Is_PresentationAvailable(Lifecycle.PinnedDefinitionRevision);

	const string Revision = Short_Revision(Lifecycle.PinnedDefinitionRevision);

	switch (Lifecycle.eState)
	{
	case VALTAN_TEST_LIFECYCLE_STATE::PENDING:
		if (bNewOccurrence || VALTAN_PATTERN_TEST_STATE::ACTIVE != m_Snapshot.eState)
		{
			m_Snapshot.eState = VALTAN_PATTERN_TEST_STATE::QUEUED;
			m_Snapshot.strStatus = "Server lifecycle PENDING in room epoch " +
								   std::to_string(Lifecycle.iRoomTestEpoch) + " (definition " + Revision + ").";
			m_iStateStartedAtMilliseconds = Now_Milliseconds();
		}
		break;
	case VALTAN_TEST_LIFECYCLE_STATE::ACTIVE:
		m_Snapshot.eState = VALTAN_PATTERN_TEST_STATE::ACTIVE;
		m_Snapshot.strStatus = m_Snapshot.isPresentationRevisionAvailable
								   ? "Server lifecycle ACTIVE at pattern sequence " +
										 std::to_string(Lifecycle.iPatternSequence) + " (definition " + Revision + ")."
								   : "Server lifecycle ACTIVE, but Client presentation revision " + Revision +
										 " is unavailable and was isolated.";
		m_iStateStartedAtMilliseconds = Now_Milliseconds();
		break;
	case VALTAN_TEST_LIFECYCLE_STATE::COMPLETED:
		Set_Terminal(
			VALTAN_PATTERN_TEST_STATE::COMPLETED,
			"Server lifecycle COMPLETED for pattern sequence " + std::to_string(Lifecycle.iPatternSequence) + ".");
		break;
	case VALTAN_TEST_LIFECYCLE_STATE::ABORTED:
		Set_Terminal(VALTAN_PATTERN_TEST_STATE::ABORTED, "Server lifecycle ABORTED: " + Lifecycle.strReason);
		break;
	default:
		break;
	}
}

bool CValtanPatternTestService::Apply_NextLifecycle(const LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE& Lifecycle)
{
	// 판단 1. 다음 패턴 후보에 속하는 서버 생명주기 메시지를 대기 중인 실행 상태에 반영한다.
	const auto& Request = m_NextCommand.Request;
	const bool bLiveCandidate = VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID == Request.eOperation;
	const GameplayDataRevision CandidatePinnedRevision = Request.ExpectedDefinitionRevision;
	const uint32_t iReservedSequence = Request.iPredecessorPatternSequence + 1u;
	const bool bCanIntroduceRebasedOccurrence =
		VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED != Lifecycle.eState &&
		CActionPresentationTimeline::Is_ForwardTick(Lifecycle.iPatternSequence, iReservedSequence);
	const bool bCandidate = Has_PendingNextCommand() &&
							(VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID == Request.eOperation || bLiveCandidate) &&
							Lifecycle.iRequestSequence == Request.iRequestSequence && 0u != Lifecycle.iRoomTestEpoch &&
							(bLiveCandidate || Lifecycle.iRoomTestEpoch == Request.iPredecessorRoomTestEpoch) &&
							(Lifecycle.iPatternSequence == iReservedSequence || bCanIntroduceRebasedOccurrence) &&
							Lifecycle.strPatternId == Request.strPatternId &&
							CandidatePinnedRevision == Lifecycle.PinnedDefinitionRevision;

	/* NEXT_RESERVED can overtake its verdict. It confirms only the exact
	   reservation request, epoch and expected sequence of this candidate. */
	if (bCandidate)
	{
		switch (Lifecycle.eState)
		{
		case VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED:
		case VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER:
		case VALTAN_TEST_LIFECYCLE_STATE::PENDING:
		case VALTAN_TEST_LIFECYCLE_STATE::ACTIVE:
		case VALTAN_TEST_LIFECYCLE_STATE::COMPLETED:
		case VALTAN_TEST_LIFECYCLE_STATE::ABORTED:
			Accept_NextCommand(Lifecycle.iRoomTestEpoch, Lifecycle.iPatternSequence);
			break;
		default:
			return false;
		}
	}

	const bool bSameExpectedSequence = Lifecycle.iPatternSequence == m_NextSnapshot.iExpectedPatternSequence;
	const bool bCanRebaseExpectedSequence = !m_NextSnapshot.bReservationConsumed &&
											VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED != Lifecycle.eState &&
											CActionPresentationTimeline::Is_ForwardTick(
												Lifecycle.iPatternSequence,
												m_NextSnapshot.iExpectedPatternSequence);

	if (!m_NextSnapshot.Is_Live() || Lifecycle.iRequestSequence != m_NextSnapshot.iRequestSequence ||
		Lifecycle.iRoomTestEpoch != m_NextSnapshot.iRoomTestEpoch ||
		(!bSameExpectedSequence && !bCanRebaseExpectedSequence) ||
		Lifecycle.strPatternId != m_NextSnapshot.strPatternId || !Lifecycle.PinnedDefinitionRevision.Is_Valid() ||
		(m_NextSnapshot.PinnedDefinitionRevision.Is_Valid() &&
		 m_NextSnapshot.PinnedDefinitionRevision != Lifecycle.PinnedDefinitionRevision))
	{
		return false;
	}

	m_hasAuthoritativeLifecycle = true;

	if (bCanRebaseExpectedSequence)
	{
		/* Outcome-owned child patterns consume sequence values before the queued
		   Next occurrence. The exact request/epoch/pin tuple authorizes this one
		   forward rebase; once consumed, later lifecycle cannot move it again. */
		m_NextSnapshot.iExpectedPatternSequence = Lifecycle.iPatternSequence;
		m_NextSnapshot.bReservationConsumed = true;
	}

	m_NextSnapshot.PinnedDefinitionRevision = Lifecycle.PinnedDefinitionRevision;
	m_NextSnapshot.isPresentationRevisionAvailable = Is_PresentationAvailable(Lifecycle.PinnedDefinitionRevision);

	switch (Lifecycle.eState)
	{
	case VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED:
		/* A replayed reservation must not regress WAITING or START_PENDING. */
		if (VALTAN_NEXT_PATTERN_STATE::RESERVED == m_NextSnapshot.eState)
		{
			m_NextSnapshot.strStatus = "Server owns this Next reservation; current playback is unchanged.";
		}
		break;
	case VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER:
		m_NextSnapshot.eState = VALTAN_NEXT_PATTERN_STATE::WAITING_FOR_PLAYER;
		m_NextSnapshot.strStatus =
			m_NextSnapshot.bReservationConsumed
				? "Next was promoted, but its target disappeared before starting. Waiting for a living, engaged player; the reservation was already consumed."
				: "Current pattern ended. Next is waiting for a living, engaged player; its reservation can still be replaced or cancelled.";
		break;
	case VALTAN_TEST_LIFECYCLE_STATE::PENDING:
		m_NextSnapshot.eState = VALTAN_NEXT_PATTERN_STATE::START_PENDING;
		m_NextSnapshot.bReservationConsumed = true;
		m_NextSnapshot.strStatus = "Server selected Next without resetting the boss or arena; waiting for ACTIVE.";
		break;
	case VALTAN_TEST_LIFECYCLE_STATE::ACTIVE:
		Promote_NextPattern();
		break;
	case VALTAN_TEST_LIFECYCLE_STATE::COMPLETED:
		/* A terminal receipt remains authoritative if ACTIVE was not observed
		   by this main-thread drain. Preserve the completed Next identity. */
		Promote_NextPattern();
		Set_Terminal(VALTAN_PATTERN_TEST_STATE::COMPLETED, "Server lifecycle COMPLETED for the reserved pattern.");
		break;
	case VALTAN_TEST_LIFECYCLE_STATE::ABORTED:
		m_NextSnapshot.eState = VALTAN_NEXT_PATTERN_STATE::ABORTED;
		m_NextSnapshot.strStatus = "Server lifecycle ABORTED: " + Lifecycle.strReason;
		break;
	default:
		return false;
	}

	return true;
}

// 서버가 시작한 다음 패턴을 현재 추적할 실행으로 승격한다.
void CValtanPatternTestService::Promote_NextPattern()
{
	m_Snapshot = {};
	m_Snapshot.eState = VALTAN_PATTERN_TEST_STATE::ACTIVE;
	m_Snapshot.iRequestSequence = m_NextSnapshot.iRequestSequence;
	m_Snapshot.iWorldInboundGeneration = m_NextSnapshot.iWorldInboundGeneration;
	m_Snapshot.iRoomTestEpoch = m_NextSnapshot.iRoomTestEpoch;
	m_Snapshot.iObservedPatternSequence = m_NextSnapshot.iExpectedPatternSequence;
	m_Snapshot.PinnedDefinitionRevision = m_NextSnapshot.PinnedDefinitionRevision;
	m_Snapshot.PinnedPatternSoundSourceReceipt = m_NextSnapshot.PinnedPatternSoundSourceReceipt;
	m_Snapshot.isPresentationRevisionAvailable = m_NextSnapshot.isPresentationRevisionAvailable;
	m_Snapshot.strConsumerId = m_NextSnapshot.strConsumerId;
	m_Snapshot.strBossPlacementId = m_NextSnapshot.strBossPlacementId;
	m_Snapshot.strPatternId = m_NextSnapshot.strPatternId;
	m_Snapshot.strStatus = m_Snapshot.isPresentationRevisionAvailable
							   ? "Server lifecycle ACTIVE for Next Pattern; the current arena state was preserved."
							   : "Server lifecycle ACTIVE for Next Pattern; unavailable presentation was isolated.";
	m_NextSnapshot = {};
	m_hasAuthoritativeLifecycle = true;
	m_iStateStartedAtMilliseconds = Now_Milliseconds();
}

// 월드 세션이 무효화되면 해당 세션에 속한 발탄 test 요청·예약을 중단한다.
void CValtanPatternTestService::Abort_WorldSession(const string& strReason)
{
	// 판단 1. 이전 월드가 끝나면 재시작에 실패해도 되돌아갈 실행이 없다.
	// 이전 상태와 대기 중인 다음 패턴 명령을 함께 정리한다.
	m_RestartFallback = {};
	m_hasRestartFallback = false;

	if (0u != m_Snapshot.iRequestSequence)
	{
		Set_Terminal(VALTAN_PATTERN_TEST_STATE::ABORTED, strReason);
	}

	if (m_NextSnapshot.Is_Live())
	{
		m_NextSnapshot.eState = VALTAN_NEXT_PATTERN_STATE::ABORTED;
		m_NextSnapshot.strStatus = strReason;
	}

	if (Has_PendingNextCommand())
	{
		m_NextCommand.eState = VALTAN_NEXT_COMMAND_STATE::NONE;
		m_NextCommand.strStatus = strReason;
	}
}

// 다음 발탄 test 요청을 응답과 대조할 새 순번으로 진행한다.
void CValtanPatternTestService::Advance_RequestSequence()
{
	/* Zero is exhausted, never a wrap to a previously used wire identity. */
	m_iNextRequestSequence =
		(numeric_limits<uint32_t>::max)() == m_iNextRequestSequence ? 0u : m_iNextRequestSequence + 1u;
}

// 서버 명령 대기와 타임아웃 판정에 사용할 현재 시각을 밀리초로 반환한다.
uint64_t CValtanPatternTestService::Now_Milliseconds() const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	return m_HarnessInput.iNowMilliseconds;
#else
	return GetTickCount64();
#endif
}

// test 명령을 제출할 네트워크 연결이 사용 가능한 상태인지 확인한다.
bool CValtanPatternTestService::Is_Connected() const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	return m_HarnessInput.bConnected;
#else
	return CNetworkManager::Get().Is_Connected();
#endif
}

// 현재 월드 수신 세대를 조회해 이전 세션의 응답과 구분한다.
uint64_t CValtanPatternTestService::World_InboundGeneration() const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	return m_HarnessInput.iWorldInboundGeneration;
#else
	return CNetworkManager::Get().Get_WorldInboundGeneration();
#endif
}

// 별도의 패턴 흐름 재생이 진행 중인지 확인해 단일 패턴 요청과의 충돌을 막는다.
bool CValtanPatternTestService::Is_FlowInFlight() const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	return m_HarnessInput.bFlowInFlight;
#else
	return CValtanPatternFlowService::Get().Has_PlaybackOwnership();
#endif
}

// 패턴 흐름의 시작 응답을 기다리는 상태인지 조회한다.
bool CValtanPatternTestService::Is_FlowStartPending() const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	return m_HarnessInput.bFlowStartPending;
#else
	return CValtanPatternFlowService::Get().Has_PendingStart();
#endif
}

// 활성 서버 보스의 생존·유효 상태를 확인한 뒤 라이브 패턴 순번을 읽는다.
bool CValtanPatternTestService::Read_LivePatternSequence(uint32_t& iOutPatternSequence) const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	if (!m_HarnessInput.bLiveBossValid || !m_HarnessInput.bLiveBossAlive)
	{
		return false;
	}
	iOutPatternSequence = m_HarnessInput.iLivePatternSequence;
#else
	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();
	// 판단 1. 월드 스냅샷이 실제 발탄이고 생존한 상태에서만 라이브 패턴 순서를 읽는다. 사망했거나 다른 보스로 바뀐 뒤의
	// 값은 재시작 근거가 될 수 없다.
	if (!Boss.isValid || "BOSS_VALTAN" != Boss.strArchetypeId || 0u == Boss.iCurrentHp)
	{
		return false;
	}
	iOutPatternSequence = Boss.iPatternSequence;
#endif
	return true;
}

// 요청한 보스·패턴의 클라이언트 연출이 실제로 준비되어 있는지 확인한다.
bool CValtanPatternTestService::Is_PresentationAvailable(const LostArk::Shared::GameplayDataRevision& Revision) const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	(void)Revision;
	return m_HarnessInput.bPresentationAvailable;
#else
	return CNetworkManager::Get().Is_PresentationRevisionAvailable(Revision);
#endif
}

// 준비한 발탄 test 요청을 명령 송신 경계에 전달한다.
bool CValtanPatternTestService::Send_Request(const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& Request)
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	// 판단 1. 하네스 입력에서는 연결·송신 결과를 시험이 정한 값으로 사용한다. 제품 경로에서는 실제 명령 소비자가 받은
	// 요청 결과를 반환한다.
	if (!m_HarnessInput.bConnected || !m_HarnessInput.bSendSucceeds)
	{
		return false;
	}
	m_HarnessInput.SentRequests.push_back(Request);
	return true;
#else
	if (LostArk::Shared::VALTAN_TEST_OPERATION::PLAY_PATTERN_ID == Request.eOperation)
	{
		return CNetworkManager::Get().Send_ValtanPatternTestById(
			Request.iRequestSequence,
			Request.strBossPlacementId,
			Request.strPatternId,
			Request.ExpectedDefinitionRevision);
	}
	if (LostArk::Shared::VALTAN_TEST_OPERATION::RESTART_PATTERN_ID == Request.eOperation)
	{
		return CNetworkManager::Get().Send_ValtanPatternRestart(Request);
	}
	return CNetworkManager::Get().Send_ValtanNextPatternCommand(Request);
#endif
}

// 대기 중인 서버 요청 결과를 한 건 꺼내 test 판정에 전달한다.
bool CValtanPatternTestService::Consume_Result(LostArk::Shared::S2C_VALTAN_TEST_RESULT& Result)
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
	return CNetworkManager::Get().Try_Consume_ValtanPatternTestByIdResult(Result);
#endif
}

// 대기 중인 발탄 생명주기 메시지를 꺼내 현재 실행과 대조할 수 있게 한다.
bool CValtanPatternTestService::Consume_Lifecycle(LostArk::Shared::S2C_VALTAN_TEST_LIFECYCLE& Lifecycle)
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
	return CNetworkManager::Get().Try_Consume_ValtanTestLifecycle(Lifecycle);
#endif
}
NS_END

#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
NS_BEGIN(Client)

// 하네스가 보관한 연결·보스·응답 입력을 새 검사에 사용할 초기 상태로 되돌린다.
void CValtanPatternTestService::Harness_Reset()
{
	m_Snapshot = {};
	m_RestartFallback = {};
	m_NextSnapshot = {};
	m_NextCommand = {};
	m_iNextRequestSequence = 1u;
	m_HarnessInput = {};
	m_iStateStartedAtMilliseconds = Now_Milliseconds();
	m_hasAuthoritativeLifecycle = false;
	m_hasRestartFallback = false;
}

// 하네스에서 보스의 유효 여부·패턴 ID·순번을 실제 Observe_Boss 경로에 주입해 오디션 상태 전이를 확인한다.
void CValtanPatternTestService::Harness_ObserveBoss(
	const bool bBossValid, const string_view strPatternId, const uint32_t iPatternSequence)
{
	Observe_Boss(bBossValid, strPatternId, iPatternSequence);
}

NS_END
#endif
