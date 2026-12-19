#include "ValtanPatternTestService.h"
#include "../../Build/Tool_Defines.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"

int Run_ValtanPresentationContractTests();
// 호출 위치 · main (반환값을 EncounterReferenceFailures에 저장)
int Run_ValtanEncounterReferenceContractTests();
int Run_ValtanCanonicalGraphContractTests();
int Run_BossCompositionDocumentContractTests();
int Run_KoukuIndependentRowClockContractTests();
int Run_KoukuSequentialParentTimingContractTests();
int Run_KoukuCompositionEditorContractTests();
int Run_KoukuAppendResourcesContractTests();
int Run_KoukuWorldEffectFrameContractTests();
int Run_KoukuPatternDeleteContractTests();
int Run_KoukuSequenceDocumentContractTests();
int Run_KoukuPreviewTransportContractTests();
int Run_KoukuSoundTimelineContractTests();
int Run_KoukuCompositionTimelineContractTests();
int Run_KoukuColliderGroupContractTests();
int Run_KoukuFixedDamageContractTests();
int Run_BoxDetailRoutingContractTests();
int Run_KoukuBoxDetailContractTests();
int Run_KoukuColliderDuplicateContractTests();
int Run_ActionCompositionGraphModelContractTests();
int Run_BossLogicFlowViewModelContractTests();
// 호출 위치 · main (반환값을 PatternSoundCueFailures에 저장)
int Run_ValtanPatternSoundCueDocumentContractTests();
// 호출 위치 · main (반환값을 AnimationBindingDocumentFailures에 저장)
int Run_ValtanPatternAnimationBindingDocumentContractTests();
int Run_ValtanPatternEffectCueAuthoringContractTests();
int Run_RegistryBoundEffectTestContractTests();
int Run_ValtanPresentationGenerationAdmissionContractTests();
// 호출 위치 · main (반환값을 CombatDebugVisibilityFailures에 저장)
int Run_CombatDebugVisibilityContractTests();
// 호출 위치 · main (반환값을 PlayerHandGripTransformFailures에 저장)
int Run_PlayerHandGripTransformContractTests();

using namespace Client;
using namespace LostArk::Shared;

int Run_ValtanPatternFlowServiceTests();
// 호출 위치 · main (반환값을 TuningFailures에 저장)
int Run_ValtanTuningCommandServiceTests();

NS_BEGIN(BossToolTestsDetail)
constexpr const char* BOSS = "boss.valtan.center";
constexpr const char* A = "VALTAN_FOUR_SLASH";
constexpr const char* B = "VALTAN_FIST_IN_OUT";
constexpr const char* C = "VALTAN_TRASH";
constexpr uint32_t EPOCH = 17u;
constexpr uint32_t SEQUENCE = 31u;

// 대표 호출 위치 · Event
// 호출자에게 돌려주는 결과는 Revision이다.
static GameplayDataRevision ActiveRevision()
{
	GameplayDataRevision Revision{};
	Revision.Bytes.fill(0x42u);

	return Revision;
}

// 호출 위치 · VerifyActiveRestartReplacesExactOccurrence
// 호출자에게 돌려주는 결과는 Revision이다.
static GameplayDataRevision ReplacementRevision()
{
	GameplayDataRevision Revision{};
	Revision.Bytes.fill(0x24u);

	return Revision;
}

// 호출 위치 · VerifyPatternSoundReceiptPinsOccurrenceRestartAndAutoNext (반환값을 SoundA에 저장)
// Value 한 글자로 채운 64자리 SHA-256 표본과 1바이트 길이를 묶어 사운드 원본 영수증 입력으로 넘긴다.
static VALTAN_PATTERN_SOUND_SOURCE_RECEIPT SoundReceipt(const char Value = 'a')
{
	return {string(64u, Value), 1u};
}

// 대표 호출 위치 · Wire
// 호출자가 준 조건이 실패하면 검사 위치의 설명을 붙여 예외로 알린다.
static void Require(bool Condition, const char* Message)
{
	if (!Condition)
	{
		throw runtime_error(Message);
	}
}

// 대표 호출 위치 · VerifyGenerationAndDisconnectBeforeDrain (Result에 VALTAN_TEST_RESULT::CLEARED 전달)
// 호출자에게 돌려주는 결과는 Out이다.
static S2C_VALTAN_TEST_RESULT Verdict(
	const C2S_VALTAN_TEST_REQUEST& Request, VALTAN_TEST_RESULT Result = VALTAN_TEST_RESULT::QUEUED)
{
	S2C_VALTAN_TEST_RESULT Out{};
	Out.iRequestSequence = Request.iRequestSequence;
	Out.eOperation = Request.eOperation;
	Out.iTargetHealthBar = Request.iTargetHealthBar;
	Out.strBossPlacementId = Request.strBossPlacementId;
	Out.strPatternId = Request.strPatternId;
	Out.iPredecessorRoomTestEpoch = Request.iPredecessorRoomTestEpoch;
	Out.iPredecessorPatternSequence = Request.iPredecessorPatternSequence;
	Out.iExpectedNextRequestSequence = Request.iExpectedNextRequestSequence;
	Out.ExpectedDefinitionRevision = Request.ExpectedDefinitionRevision;
	Out.ReplacementDefinitionRevision = Request.ReplacementDefinitionRevision;
	Out.eResult = Result;

	return Out;
}

// 대표 호출 위치 · VerifyAuthoritativePredecessorAndNoReset (Request에 F.Current 전달)
// 호출자에게 돌려주는 결과는 Out이다.
static S2C_VALTAN_TEST_LIFECYCLE Event(const C2S_VALTAN_TEST_REQUEST& Request, VALTAN_TEST_LIFECYCLE_STATE State)
{
	S2C_VALTAN_TEST_LIFECYCLE Out{};
	Out.iRequestSequence = Request.iRequestSequence;
	Out.iRoomTestEpoch = (VALTAN_TEST_OPERATION::PLAY_PATTERN_ID == Request.eOperation ||
						  VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID == Request.eOperation)
							 ? EPOCH
							 : Request.iPredecessorRoomTestEpoch;
	Out.iPatternSequence = VALTAN_TEST_OPERATION::PLAY_PATTERN_ID == Request.eOperation
							   ? SEQUENCE
							   : Request.iPredecessorPatternSequence + 1u;
	Out.strPatternId = Request.strPatternId;
	Out.eState = State;
	Out.PinnedDefinitionRevision = VALTAN_TEST_OPERATION::RESTART_PATTERN_ID == Request.eOperation
									   ? Request.ReplacementDefinitionRevision
									   : ActiveRevision();

	if (VALTAN_TEST_LIFECYCLE_STATE::ABORTED == State)
	{
		Out.strReason = "harness terminal abort";
	}

	return Out;
}

// 대표 호출 위치 · VerifyLiveIdleConsumedPlayerWait
// 검사 조건 중 Write_Message(Writer, Request)가 참인지 확인해 이 경로의 회귀를 검출한다.
static vector<uint8_t> Wire(const C2S_VALTAN_TEST_REQUEST& Request)
{
	CPacketWriter Writer;

	Require(Write_Message(Writer, Request), "production request codec rejected a service command");

	return Writer.Get_Buffer();
}

// VerifyLifecycleBeforeVerdict에서 지역 선언에 쓰는 형식이다.
// 검사 코드의 VerifyAuthoritativePredecessorAndNoReset, VerifyCompletionBeforeVerdictAndPending에서 같은 값으로 묶이는 Status, Current를 이 형식으로 전달한다.
struct Fixture
{
	// 호출 위치 · StartAt, Queue. 호출자에게 돌려주는 결과는 Service.Harness_Input()이다.
	auto& Input()
	{
		return Service.Harness_Input();
	}

	// 대표 호출 위치 · Fixture::Start
	// 검사 조건 중 Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE가 참인지 확인해 이 경로의 회귀를 검출한다.
	void StartAt(const char* Pattern, const uint32_t PatternSequence, const char* Consumer = "Valtan Boss Tool")
	{
		Require(Service.Submit(Consumer, BOSS, Pattern, ActiveRevision(), Status), "initial Play failed");
		Require(
			Status.find("only Valtan") != string::npos && Status.find("current arena") != string::npos &&
				Status.find("first Stage") != string::npos,
			"single Pattern Play status did not distinguish boss-only replay from Flow reset");
		Current = Input().SentRequests.back();
		Input().Results.push_back(Verdict(Current));

		auto Active = Event(Current, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE);
		Active.iPatternSequence = PatternSequence;
		Input().Lifecycles.push_back(Active);
		Service.Update();
		Require(Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE, "initial Play did not activate");
	}

	// 대표 호출 위치 · VerifyLifecycleBeforeVerdict
	// 고정 테스트 시퀀스와 재생 소비자를 StartAt에 전달해 패턴 시작 상태를 만든다.
	void Start(const char* Pattern = A, const char* Consumer = "Valtan Boss Tool")
	{
		StartAt(Pattern, SEQUENCE, Consumer);
	}

	// 대표 호출 위치 · Fixture::Reserve (반환값을 Request에 저장)
	// 검사 조건 중 Service.Queue_NextPattern( "Valtan Boss Tool", BOSS, Pattern, ActiveRevision(), Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
	C2S_VALTAN_TEST_REQUEST Queue(const char* Pattern = B)
	{
		Require(
			Service.Queue_NextPattern("Valtan Boss Tool", BOSS, Pattern, ActiveRevision(), Status),
			"Next command failed");
		return Input().SentRequests.back();
	}

	// 대표 호출 위치 · VerifyRejectedClearPreservesReservation (반환값을 Next에 저장)
	// 검사 조건 중 Service.Get_NextSnapshot().Is_Live()가 참인지 확인해 이 경로의 회귀를 검출한다.
	C2S_VALTAN_TEST_REQUEST Reserve(const char* Pattern = B)
	{
		auto Request = Queue(Pattern);

		Input().Results.push_back(Verdict(Request));
		Service.Update();
		Require(Service.Get_NextSnapshot().Is_Live(), "approved reservation was not live");

		return Request;
	}

	// 대표 호출 위치 · VerifyLifecycleBeforeVerdict
	// 현재 패턴의 완료 이벤트를 테스트 입력에 넣어 실제 서비스가 다음 갱신에서 소비하도록 한다.
	void Complete()
	{
		Input().Lifecycles.push_back(Event(Current, VALTAN_TEST_LIFECYCLE_STATE::COMPLETED));
		Service.Update();
	}

	// 대표 호출 위치 · VerifyLiveIdleConsumedPlayerWait
	// 테스트 시계를 Milliseconds만큼 진행한 뒤 서비스를 한 번 갱신한다.
	void Advance(uint64_t Milliseconds)
	{
		Input().iNowMilliseconds += Milliseconds;
		Service.Update();
	}
	CValtanPatternTestService& Service = CValtanPatternTestService::Get();
	string Status;
	C2S_VALTAN_TEST_REQUEST Current;

public:
	// 테스트 객체가 생성될 때 서비스를 Harness_Reset으로 초기화해 이전 재생 상태를 제거한다.
	Fixture()
	{
		Service.Harness_Reset();
	}
};

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 !F.Service.Queue_NextPattern( "Valtan Boss Tool", BOSS, B, ActiveRevision(), F.Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyAuthoritativePredecessorAndNoReset()
{
	Fixture F;

	Require(
		!F.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, B, ActiveRevision(), F.Status),
		"Next accepted without a live boss or test");
	Require(F.Service.Submit("Effect Tool", BOSS, A, ActiveRevision(), F.Status), "Play failed");
	F.Current = F.Input().SentRequests.back();
	Require(
		!F.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, B, ActiveRevision(), F.Status),
		"Next accepted without an authoritative predecessor epoch");
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_TEST_LIFECYCLE_STATE::PENDING));
	F.Service.Update();

	auto StaleRevision = ActiveRevision();
	StaleRevision.Bytes.front() ^= 0xffu;
	Require(
		!F.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, B, StaleRevision, F.Status),
		"Next accepted a revision other than the isolated predecessor pin");

	const auto Next = F.Queue();

	Require(
		Next.eOperation == VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID && Next.iPredecessorRoomTestEpoch == EPOCH &&
			Next.iPredecessorPatternSequence == SEQUENCE && Next.iExpectedNextRequestSequence == 0u &&
			Next.ExpectedDefinitionRevision == ActiveRevision(),
		"Next did not carry the authoritative predecessor");
	Require(
		F.Input().SentRequests.size() == 2u &&
			F.Service.Get_Snapshot().iRequestSequence == F.Current.iRequestSequence &&
			F.Service.Get_Snapshot().strConsumerId == "Effect Tool" && !F.Service.Get_NextSnapshot().Is_Live(),
		"Queue reset or overwrote the current owner");
	(void)Wire(Next);
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Has_PlaybackOwnership()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyCompletionBeforeVerdictAndPending()
{
	Fixture F;
	F.Start();

	auto Next = F.Queue();
	F.Complete();
	Require(F.Service.Has_PlaybackOwnership(), "completion dropped pending Next ownership");
	F.Input().Results.push_back(Verdict(Next));
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::PENDING));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::COMPLETED &&
			F.Service.Get_NextSnapshot().eState == VALTAN_NEXT_PATTERN_STATE::START_PENDING &&
			F.Service.Get_NextSnapshot().bReservationConsumed,
		"Next PENDING replaced the completed current snapshot");

	const auto SentBeforeConsumedControls = F.Input().SentRequests.size();

	Require(
		!F.Service.Clear_NextPattern(F.Status) &&
			!F.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, C, ActiveRevision(), F.Status) &&
			SentBeforeConsumedControls == F.Input().SentRequests.size(),
		"promoted Next sent a clear or replacement against the consumed token");
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER));
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().eState == VALTAN_NEXT_PATTERN_STATE::WAITING_FOR_PLAYER &&
			F.Service.Get_NextSnapshot().bReservationConsumed && !F.Service.Clear_NextPattern(F.Status) &&
			!F.Service.Queue_NextPattern("Effect Tool", BOSS, C, ActiveRevision(), F.Status) &&
			SentBeforeConsumedControls == F.Input().SentRequests.size(),
		"target loss hid WAITING or reopened a consumed reservation");
	F.Advance(60000u);
	Require(F.Service.Get_NextSnapshot().Is_Live(), "Next inherited Play's 15s timeout");
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().strPatternId == B &&
			F.Service.Get_Snapshot().iRequestSequence == Next.iRequestSequence &&
			F.Service.Get_Snapshot().iObservedPatternSequence == SEQUENCE + 1u &&
			!F.Service.Get_NextSnapshot().Is_Live(),
		"Next ACTIVE did not transfer its exact identity");

	const auto Following = F.Queue(C);

	Require(
		Following.iPredecessorPatternSequence == SEQUENCE + 1u && Following.iExpectedNextRequestSequence == 0u,
		"ACTIVE did not reopen Next with the promoted predecessor identity");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 !F.Service.Submit( "Effect Tool", BOSS, C, ActiveRevision(), F.Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyVerdictBeforeCompletionAndDeadPlayerWait()
{
	Fixture F;
	F.Start();

	auto Next = F.Reserve();
	F.Advance(60000u);
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE &&
			F.Service.Get_NextSnapshot().eState == VALTAN_NEXT_PATTERN_STATE::RESERVED,
		"long current pattern expired Next");
	F.Complete();
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER));
	F.Service.Update();
	F.Advance(120000u);
	Require(
		F.Service.Get_NextSnapshot().eState == VALTAN_NEXT_PATTERN_STATE::WAITING_FOR_PLAYER &&
			!F.Service.Get_NextSnapshot().bReservationConsumed && F.Service.Has_PlaybackOwnership(),
		"dead-player wait lost reservation ownership");
	Require(!F.Service.Submit("Effect Tool", BOSS, C, ActiveRevision(), F.Status), "another tool reset a waiting Next");
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	Require(F.Service.Get_Snapshot().strPatternId == B, "revive-triggered ACTIVE was not consumed");
}

// main의 테스트 표에 등록한 콜백이다. 등록된 시나리오 "B lifecycle before verdict"의 결과를 검증한다.
static void VerifyLifecycleBeforeVerdict()
{
	Fixture F;
	F.Start();

	auto Next = F.Queue();
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED));
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().iRequestSequence == Next.iRequestSequence && !F.Service.Has_PendingNextCommand(),
		"matching lifecycle did not confirm the candidate");
	F.Complete();
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	F.Input().Results.push_back(Verdict(Next));
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE && !F.Service.Get_NextSnapshot().Is_Live(),
		"late verdict recreated an activated reservation");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_NextSnapshot().iExpectedPatternSequence == SEQUENCE + 3u가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyOutcomeFollowupRebasesNextOccurrence()
{
	Fixture F;
	F.Start();

	const auto Next = F.Queue();
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED));
	F.Service.Update();
	F.Complete();

	/* Two outcome-owned children used root+1 and root+2. The queued user
		   pattern is therefore born at root+3 even though its immutable command
		   CAS still names the root occurrence. */
	auto Pending = Event(Next, VALTAN_TEST_LIFECYCLE_STATE::PENDING);
	Pending.iPatternSequence = SEQUENCE + 3u;
	F.Input().Lifecycles.push_back(Pending);
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().eState == VALTAN_NEXT_PATTERN_STATE::START_PENDING &&
			F.Service.Get_NextSnapshot().iPredecessorPatternSequence == SEQUENCE &&
			F.Service.Get_NextSnapshot().iExpectedPatternSequence == SEQUENCE + 3u &&
			F.Service.Get_NextSnapshot().bReservationConsumed,
		"outcome chain did not rebase the consumed Next occurrence");

	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED));
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().iExpectedPatternSequence == SEQUENCE + 3u,
		"late root+1 reservation lifecycle regressed the rebased occurrence");

	auto Active = Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE);
	Active.iPatternSequence = SEQUENCE + 3u;
	F.Input().Lifecycles.push_back(Active);
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().strPatternId == B &&
			F.Service.Get_Snapshot().iObservedPatternSequence == SEQUENCE + 3u,
		"rebased Next ACTIVE lifecycle was discarded by the Client service");

	const auto Following = F.Queue(C);

	Require(
		Following.iPredecessorPatternSequence == SEQUENCE + 3u,
		"rebased Next did not become the next command's predecessor");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_Snapshot().strPatternId == B가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyRejectedReplacementPreservesReservation()
{
	Fixture F;
	F.Start();

	auto Next = F.Reserve();
	auto Replacement = F.Queue(C);

	Require(
		Replacement.iExpectedNextRequestSequence == Next.iRequestSequence &&
			F.Service.Get_NextSnapshot().strPatternId == B,
		"replacement modified B before approval");
	F.Input().Results.push_back(Verdict(Replacement, VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE));
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().iRequestSequence == Next.iRequestSequence &&
			F.Service.Get_NextSnapshot().strPatternId == B && !F.Service.Has_PendingNextCommand(),
		"rejected replacement erased B");
	F.Complete();
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	Require(F.Service.Get_Snapshot().strPatternId == B, "B could not activate after C rejection");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_Snapshot().iRequestSequence == Replacement.iRequestSequence가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyAcceptedReplacementIgnoresOldAbort()
{
	Fixture F;
	F.Start();

	auto Next = F.Reserve();
	F.Complete();
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER));
	F.Service.Update();

	auto Replacement = F.Queue(C);
	F.Input().Results.push_back(Verdict(Replacement));
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ABORTED));
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().strPatternId == C &&
			F.Service.Get_NextSnapshot().eState == VALTAN_NEXT_PATTERN_STATE::RESERVED,
		"old B abort erased accepted C");
	F.Complete();
	F.Input().Lifecycles.push_back(Event(Replacement, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	Require(F.Service.Get_Snapshot().iRequestSequence == Replacement.iRequestSequence, "old B ACTIVE replaced C");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 Wire(Clear) == Wire(F.Input().SentRequests.back())가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyClearTimeoutRetryAndReplayedVerdict()
{
	Fixture F;
	F.Start();

	auto Next = F.Reserve();
	F.Complete();
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER));
	F.Service.Update();
	Require(F.Service.Clear_NextPattern(F.Status), "clear failed");

	const auto Clear = F.Input().SentRequests.back();

	Require(
		Clear.eOperation == VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID &&
			Clear.iExpectedNextRequestSequence == Next.iRequestSequence && Clear.strPatternId == B,
		"clear did not name the exact B reservation");
	F.Advance(5001u);
	Require(
		F.Service.Get_NextCommand().eState == VALTAN_NEXT_COMMAND_STATE::UNCONFIRMED &&
			F.Service.Get_NextSnapshot().Is_Live() && F.Service.Has_PlaybackOwnership(),
		"clear timeout dropped ownership");
	Require(
		!F.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, C, ActiveRevision(), F.Status) &&
			!F.Service.Submit("Effect Tool", BOSS, C, ActiveRevision(), F.Status),
		"unconfirmed clear allowed a new command");
	Require(F.Service.Retry_NextPatternCommand(F.Status), "same clear retry failed");
	Require(Wire(Clear) == Wire(F.Input().SentRequests.back()), "retry changed the original payload");
	F.Input().Results.push_back(Verdict(Clear, VALTAN_TEST_RESULT::CLEARED));
	F.Service.Update();
	F.Input().Results.push_back(Verdict(Clear, VALTAN_TEST_RESULT::CLEARED));
	F.Service.Update();
	Require(
		!F.Service.Get_NextSnapshot().Is_Live() && !F.Service.Has_PlaybackOwnership(),
		"replayed CLEARED left ownership behind");

	const auto NewNext = F.Queue(C);

	Require(NewNext.iRequestSequence == Clear.iRequestSequence + 1u, "retry allocated a new command sequence");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Clear_NextPattern(F.Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyRejectedClearPreservesReservation()
{
	Fixture F;
	F.Start();

	auto Next = F.Reserve();

	Require(F.Service.Clear_NextPattern(F.Status), "clear failed");

	const auto Clear = F.Input().SentRequests.back();
	F.Input().Results.push_back(Verdict(Clear, VALTAN_TEST_RESULT::REJECTED_NEXT_CHANGED));
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().iRequestSequence == Next.iRequestSequence &&
			F.Service.Get_NextSnapshot().Is_Live(),
		"clear rejection erased approved B");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Has_PendingNextCommand() && !F.Service.Get_NextSnapshot().Is_Live()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyFullEchoAndUnexpectedDuplicate()
{
	Fixture F;
	F.Start();

	auto Next = F.Queue();

	for (int Field = 0; Field < 8; ++Field)
	{
		auto Wrong = Verdict(Next);

		switch (Field)
		{
		case 0:
			++Wrong.iRequestSequence;
			break;
		case 1:
			Wrong.eOperation = VALTAN_TEST_OPERATION::CLEAR_NEXT_PATTERN_ID;
			break;
		case 2:
			Wrong.strBossPlacementId = "boss.valtan.other";
			break;
		case 3:
			Wrong.strPatternId = C;
			break;
		case 4:
			++Wrong.iPredecessorRoomTestEpoch;
			break;
		case 5:
			++Wrong.iPredecessorPatternSequence;
			break;
		case 6:
			++Wrong.iExpectedNextRequestSequence;
			break;
		case 7:
			++Wrong.iTargetHealthBar;
			break;
		}

		F.Input().Results.push_back(Wrong);
		F.Service.Update();
		Require(
			F.Service.Has_PendingNextCommand() && !F.Service.Get_NextSnapshot().Is_Live(),
			"partial echoed identity was accepted");
	}

	F.Input().Results.push_back(Verdict(Next, VALTAN_TEST_RESULT::DUPLICATE_IGNORED));
	F.Service.Update();
	Require(
		F.Service.Get_NextCommand().eState == VALTAN_NEXT_COMMAND_STATE::UNCONFIRMED &&
			!F.Service.Get_NextSnapshot().Is_Live(),
		"legacy duplicate verdict was treated as Next approval");
	Require(F.Service.Retry_NextPatternCommand(F.Status), "unconfirmed duplicate could not retry");
	F.Input().Results.push_back(Verdict(Next));
	F.Service.Update();
	Require(F.Service.Get_NextSnapshot().Is_Live(), "original QUEUED verdict did not resolve retry");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ABORTED가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyGenerationAndDisconnectBeforeDrain()
{
	for (bool Disconnect : {false, true})
	{
		Fixture F;
		F.Start();

		auto Next = F.Reserve();
		F.Complete();
		Require(F.Service.Clear_NextPattern(F.Status), "clear failed");

		const auto Clear = F.Input().SentRequests.back();
		F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
		F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::COMPLETED));
		F.Input().Results.push_back(Verdict(Clear, VALTAN_TEST_RESULT::CLEARED));

		if (Disconnect)
		{
			F.Input().bConnected = false;
		}
		else
		{
			++F.Input().iWorldInboundGeneration;
		}

		F.Service.Update();
		Require(
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ABORTED &&
				F.Service.Get_NextSnapshot().eState == VALTAN_NEXT_PATTERN_STATE::ABORTED &&
				!F.Service.Has_PlaybackOwnership(),
			"session change adopted late packets");
		F.Input().bConnected = true;
		F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
		F.Service.Update();
		Require(
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ABORTED,
			"late packet resurrected the previous connection");
		Require(
			F.Service.Submit("Effect Tool", BOSS, C, ActiveRevision(), F.Status),
			"new world could not start a new test");
		Require(
			F.Service.Get_Snapshot().iRequestSequence > Clear.iRequestSequence,
			"new world reused an old request sequence");
	}
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifySamePatternOccurrencesRemainDistinct()
{
	Fixture F;
	F.Start(A);

	auto Next = F.Reserve(A);
	F.Complete();
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_TEST_LIFECYCLE_STATE::COMPLETED));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE &&
			F.Service.Get_Snapshot().iRequestSequence == Next.iRequestSequence &&
			F.Service.Get_Snapshot().iObservedPatternSequence == SEQUENCE + 1u,
		"A completion terminated the second A");
	F.Service.Harness_ObserveBoss(true, C, SEQUENCE + 3u);
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE,
		"HUD inference completed an authoritative Next");

	auto Wrong = Event(Next, VALTAN_TEST_LIFECYCLE_STATE::COMPLETED);
	++Wrong.iRoomTestEpoch;
	F.Input().Lifecycles.push_back(Wrong);
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE,
		"mismatched epoch completed the second A");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 !F.Service.Queue_NextPattern( "Valtan Boss Tool", BOSS, C, ActiveRevision(), F.Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyFlowConflictSendRollbackAndExhaustion()
{
	Fixture F;
	F.Input().bFlowInFlight = true;
	Require(
		!F.Service.Submit("Valtan Boss Tool", BOSS, A, ActiveRevision(), F.Status) && F.Input().SentRequests.empty(),
		"Play bypassed ordered Flow ownership");
	F.Input().bFlowInFlight = false;
	F.Start();

	auto Next = F.Reserve();
	F.Input().bFlowInFlight = true;
	F.Input().bFlowStartPending = true;
	Require(
		!F.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, C, ActiveRevision(), F.Status),
		"Next bypassed pending Flow restart");
	F.Input().bFlowStartPending = false;
	F.Input().bFlowInFlight = false;
	F.Input().bSendSucceeds = false;
	Require(
		!F.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, C, ActiveRevision(), F.Status) &&
			F.Service.Get_NextSnapshot().iRequestSequence == Next.iRequestSequence &&
			!F.Service.Has_PendingNextCommand(),
		"send failure mutated an approved reservation");
	F.Input().bSendSucceeds = true;
	F.Service.Harness_SetNextRequestSequence((numeric_limits<uint32_t>::max)());

	auto Last = F.Queue(C);
	F.Input().Results.push_back(Verdict(Last, VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE));
	F.Service.Update();

	const auto Sent = F.Input().SentRequests.size();

	Require(
		!F.Service.Clear_NextPattern(F.Status) && F.Input().SentRequests.size() == Sent,
		"request counter wrapped into a reused identity");
}

// main의 테스트 표에 등록한 콜백이다. 등록된 시나리오 "Next abort and presentation isolation"의 결과를 검증한다.
static void VerifyNextAbortAndPresentationIsolation()
{
	Fixture F;
	F.Start();

	auto Next = F.Reserve();
	F.Complete();
	F.Input().bPresentationAvailable = false;
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE &&
			!F.Service.Get_Snapshot().isPresentationRevisionAvailable,
		"missing presentation changed authoritative playback");
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ABORTED));
	F.Service.Update();
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ABORTED && !F.Service.Has_PlaybackOwnership(),
		"aborted Next resurrected");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Can_QueueNextPattern( BOSS, ActiveRevision(), F.Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyLiveProductWithoutIsolatedPlay()
{
	Fixture F;
	F.Input().bLiveBossValid = true;
	F.Input().iLivePatternSequence = SEQUENCE;
	Require(F.Service.Can_QueueNextPattern(BOSS, ActiveRevision(), F.Status), "live Product Next picker was disabled");

	const auto Next = F.Queue();

	Require(
		Next.eOperation == VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID && Next.iPredecessorRoomTestEpoch == 0u &&
			Next.iExpectedNextRequestSequence == 0u && Next.iPredecessorPatternSequence == SEQUENCE,
		"live Next invented a test predecessor");
	Require(
		F.Input().SentRequests.size() == 1u && F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::IDLE &&
			F.Service.Has_PlaybackOwnership(),
		"live Next reset or fabricated the current test");
	(void)Wire(Next);
	F.Input().Results.push_back(Verdict(Next));
	F.Service.Update();
	Require(
		F.Service.Has_PendingNextCommand() && !F.Service.Get_NextSnapshot().Is_Live(),
		"epoch-zero echo was treated as an authoritative reservation");
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED));
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().iRoomTestEpoch == EPOCH &&
			F.Service.Get_NextSnapshot().iPredecessorPatternSequence == SEQUENCE &&
			F.Service.Get_NextSnapshot().iExpectedPatternSequence == SEQUENCE + 1u &&
			!F.Service.Has_PendingNextCommand(),
		"live reservation did not adopt its Server-issued epoch");
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().strPatternId == B &&
			F.Service.Get_Snapshot().iObservedPatternSequence == SEQUENCE + 1u,
		"live Next did not promote its authoritative occurrence");

	const auto Following = F.Queue(C);

	Require(
		Following.eOperation == VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID &&
			Following.iPredecessorRoomTestEpoch == EPOCH && Following.iPredecessorPatternSequence == SEQUENCE + 1u,
		"promoted live Next did not continue the same isolated chain");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Has_PendingNextCommand() && !F.Service.Get_NextSnapshot().Is_Live()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyLiveEpochIdentityAndExactRetry()
{
	Fixture F;
	F.Input().bLiveBossValid = true;
	F.Input().iLivePatternSequence = SEQUENCE;

	const auto Next = F.Queue();

	for (int Field = 0; Field < 4; ++Field)
	{
		auto Wrong = Event(Next, VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED);

		switch (Field)
		{
		case 0:
			++Wrong.iRequestSequence;
			break;
		case 1:
			Wrong.iRoomTestEpoch = 0u;
			break;
		case 2:
			++Wrong.iPatternSequence;
			break;
		case 3:
			Wrong.strPatternId = C;
			break;
		}

		F.Input().Lifecycles.push_back(Wrong);
		F.Service.Update();
		Require(
			F.Service.Has_PendingNextCommand() && !F.Service.Get_NextSnapshot().Is_Live(),
			"mismatched live lifecycle claimed the reservation");
	}

	auto WrongEcho = Verdict(Next);
	WrongEcho.iPredecessorRoomTestEpoch = EPOCH;
	F.Input().Results.push_back(WrongEcho);
	F.Service.Update();
	Require(F.Service.Has_PendingNextCommand(), "live result accepted a non-echoed epoch");
	F.Input().Results.push_back(Verdict(Next));
	F.Service.Update();
	F.Advance(5001u);
	Require(
		F.Service.Get_NextCommand().eState == VALTAN_NEXT_COMMAND_STATE::UNCONFIRMED &&
			F.Service.Has_PlaybackOwnership(),
		"missing live lifecycle silently dropped ownership");
	Require(
		F.Service.Retry_NextPatternCommand(F.Status) && Wire(Next) == Wire(F.Input().SentRequests.back()),
		"live retry changed its original request");
	F.Input().bPresentationAvailable = false;
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED));
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().Is_Live() && !F.Service.Get_NextSnapshot().isPresentationRevisionAvailable &&
			!F.Service.Has_PendingNextCommand(),
		"matching live lifecycle could not resolve the retry");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 !F.Service.Has_PendingNextCommand()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyLiveLifecycleBeforeVerdict()
{
	for (const auto State :
		 {VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED,
		  VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER,
		  VALTAN_TEST_LIFECYCLE_STATE::PENDING,
		  VALTAN_TEST_LIFECYCLE_STATE::ACTIVE,
		  VALTAN_TEST_LIFECYCLE_STATE::COMPLETED,
		  VALTAN_TEST_LIFECYCLE_STATE::ABORTED})
	{
		Fixture F;
		F.Input().bLiveBossValid = true;
		F.Input().iLivePatternSequence = SEQUENCE;

		const auto Next = F.Queue();
		F.Input().Lifecycles.push_back(Event(Next, State));
		F.Service.Update();
		Require(!F.Service.Has_PendingNextCommand(), "live lifecycle could not overtake its verdict");

		const bool bPromoted =
			VALTAN_TEST_LIFECYCLE_STATE::ACTIVE == State || VALTAN_TEST_LIFECYCLE_STATE::COMPLETED == State;

		if (bPromoted)
		{
			Require(
				F.Service.Get_Snapshot().iRequestSequence == Next.iRequestSequence &&
					F.Service.Get_Snapshot().iRoomTestEpoch == EPOCH,
				"live occurrence lost its identity without RESERVED or PENDING");
		}
		else
		{
			Require(
				F.Service.Get_NextSnapshot().iRequestSequence == Next.iRequestSequence &&
					F.Service.Get_NextSnapshot().iRoomTestEpoch == EPOCH,
				"live reservation lost its identity without a verdict");
		}

		F.Input().Results.push_back(Verdict(Next));
		F.Service.Update();
		Require(
			!F.Service.Has_PendingNextCommand() &&
				(bPromoted || VALTAN_TEST_LIFECYCLE_STATE::ABORTED == State ? !F.Service.Get_NextSnapshot().Is_Live()
																			: F.Service.Get_NextSnapshot().Is_Live()),
			"late live verdict resurrected or regressed the reservation");
	}
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_NextSnapshot().iRequestSequence == Next.iRequestSequence가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyLiveReservationReplacementAndClear()
{
	Fixture F;
	F.Input().bLiveBossValid = true;
	F.Input().iLivePatternSequence = SEQUENCE;

	const auto Next = F.Queue();
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED));
	F.Service.Update();

	const auto Pin = F.Service.Get_NextSnapshot().PinnedDefinitionRevision;
	const auto Replacement = F.Queue(C);

	Require(
		Replacement.eOperation == VALTAN_TEST_OPERATION::QUEUE_NEXT_PATTERN_ID &&
			Replacement.iPredecessorRoomTestEpoch == EPOCH && Replacement.iPredecessorPatternSequence == SEQUENCE &&
			Replacement.iExpectedNextRequestSequence == Next.iRequestSequence &&
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::IDLE,
		"replacement needed a fabricated current test instead of the reservation tuple");
	F.Input().Results.push_back(Verdict(Replacement, VALTAN_TEST_RESULT::REJECTED_PATTERN_UNAVAILABLE));
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().iRequestSequence == Next.iRequestSequence,
		"rejected live replacement erased the approved reservation");

	const auto Accepted = F.Queue(C);
	F.Input().Results.push_back(Verdict(Accepted));
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().PinnedDefinitionRevision == Pin,
		"live replacement lost its pin because there was no current test snapshot");
	Require(F.Service.Clear_NextPattern(F.Status), "live reservation could not be cancelled");

	const auto Clear = F.Input().SentRequests.back();

	Require(
		Clear.iPredecessorRoomTestEpoch == EPOCH && Clear.iPredecessorPatternSequence == SEQUENCE &&
			Clear.iExpectedNextRequestSequence == Accepted.iRequestSequence &&
			Clear.ExpectedDefinitionRevision == Pin && Clear.strPatternId == C,
		"live clear did not use the adopted epoch and exact reservation identity");
	(void)Wire(Replacement);
	(void)Wire(Clear);
	F.Input().Results.push_back(Verdict(Clear, VALTAN_TEST_RESULT::CLEARED));
	F.Service.Update();
	Require(!F.Service.Has_PlaybackOwnership(), "live cancellation kept stale playback ownership");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 Next.iPredecessorPatternSequence == 0u가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyLiveIdleConsumedPlayerWait()
{
	Fixture F;
	F.Input().bLiveBossValid = true;

	const auto Next = F.Queue();

	Require(Next.iPredecessorPatternSequence == 0u, "initial idle invented a completed predecessor");
	(void)Wire(Next);
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED));
	F.Service.Update();
	Require(
		!F.Service.Can_QueueNextPattern(BOSS, ActiveRevision(), F.Status) && !F.Service.Clear_NextPattern(F.Status),
		"initial idle issued a forbidden zero-sequence CAS control");
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::PENDING));
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER));
	F.Service.Update();
	F.Advance(60000u);
	Require(
		F.Service.Get_NextSnapshot().eState == VALTAN_NEXT_PATTERN_STATE::WAITING_FOR_PLAYER &&
			F.Service.Get_NextSnapshot().bReservationConsumed && !F.Service.Clear_NextPattern(F.Status) &&
			!F.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, C, ActiveRevision(), F.Status),
		"idle player wait timed out or reopened the consumed reservation");
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().iObservedPatternSequence == 1u && F.Service.Get_Snapshot().iRoomTestEpoch == EPOCH &&
			F.Input().SentRequests.size() == 1u,
		"idle Next did not start sequence one without a reset command");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 Rejected.eOperation == VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyLiveFlowAndReadinessRevalidation()
{
	Fixture F;
	F.Input().bLiveBossValid = true;
	F.Input().iLivePatternSequence = SEQUENCE;
	F.Input().bFlowInFlight = true;
	Require(F.Service.Can_QueueNextPattern(BOSS, ActiveRevision(), F.Status), "active Flow disabled live Next");
	F.Input().bFlowStartPending = true;
	Require(
		!F.Service.Can_QueueNextPattern(BOSS, ActiveRevision(), F.Status) &&
			!F.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, B, ActiveRevision(), F.Status),
		"Next submission did not recheck a newly pending Flow restart");
	F.Input().bFlowStartPending = false;

	const auto Rejected = F.Queue();

	Require(
		Rejected.eOperation == VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID,
		"active Flow used isolated Next without an authoritative epoch");
	F.Input().Results.push_back(Verdict(Rejected, VALTAN_TEST_RESULT::REJECTED_NOT_OWNER));
	F.Service.Update();
	Require(
		!F.Service.Has_PlaybackOwnership() &&
			F.Service.Get_NextSnapshot().eState == VALTAN_NEXT_PATTERN_STATE::REJECTED && F.Input().bFlowInFlight,
		"rejected Next cancelled the original Flow locally");
	F.Input().bLiveBossAlive = false;
	Require(!F.Service.Can_QueueNextPattern(BOSS, ActiveRevision(), F.Status), "dead live boss enabled Next");
	F.Input().bLiveBossAlive = true;
	F.Input().iLivePatternSequence = (numeric_limits<uint32_t>::max)();
	Require(!F.Service.Can_QueueNextPattern(BOSS, ActiveRevision(), F.Status), "live predecessor sequence wrapped");
	F.Input().iLivePatternSequence = SEQUENCE;
	F.Input().bSendSucceeds = false;

	const auto Sent = F.Input().SentRequests.size();

	Require(
		!F.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, B, ActiveRevision(), F.Status) &&
			!F.Service.Has_PendingNextCommand() && F.Input().SentRequests.size() == Sent,
		"failed live send created ownership or consumed a request identity");
	F.Input().bSendSucceeds = true;

	const auto Next = F.Queue();

	Require(Next.iRequestSequence == Rejected.iRequestSequence + 1u, "failed live send consumed a request sequence");
	F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED));
	F.Service.Update();
	F.Input().bFlowInFlight = false;
	Require(F.Service.Get_NextSnapshot().Is_Live(), "live Flow Next lost ownership on Flow termination");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 !F.Service.Has_PlaybackOwnership()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyNewWorldLiveNextAfterOldTest()
{
	for (const bool bPreviousLive : {false, true})
	{
		Fixture F;
		F.Input().bLiveBossValid = true;
		F.Input().iLivePatternSequence = SEQUENCE;
		C2S_VALTAN_TEST_REQUEST OldRequest{};

		if (bPreviousLive)
		{
			OldRequest = F.Queue();
		}
		else
		{
			F.Start();
			OldRequest = F.Current;
			F.Complete();
		}

		++F.Input().iWorldInboundGeneration;
		F.Input().Lifecycles.push_back(Event(OldRequest, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
		F.Service.Update();
		Require(!F.Service.Has_PlaybackOwnership(), "world change retained old live command ownership");

		const auto Next = F.Queue(C);
		F.Input().Results.push_back(Verdict(OldRequest));
		F.Input().Lifecycles.push_back(Event(OldRequest, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
		F.Input().Lifecycles.push_back(Event(Next, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
		F.Service.Update();
		Require(
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE &&
				F.Service.Get_Snapshot().iRequestSequence == Next.iRequestSequence &&
				F.Service.Get_Snapshot().iWorldInboundGeneration == F.Input().iWorldInboundGeneration,
			"old terminal generation kept discarding the new live Next lifecycle");
	}
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::COMPLETED가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyFlowResetInvalidatesCompletedTest()
{
	Fixture F;
	F.Start();
	F.Complete();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::COMPLETED,
		"fixture did not retain the isolated completed hold");
	F.Input().bFlowInFlight = true;
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_TEST_LIFECYCLE_STATE::ABORTED));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ABORTED,
		"Flow reset did not retire the exact completed isolated epoch");
	F.Input().bFlowInFlight = false;
	F.Input().bLiveBossValid = true;
	F.Input().iLivePatternSequence = SEQUENCE + 8u;

	const auto Next = F.Queue();

	Require(
		Next.eOperation == VALTAN_TEST_OPERATION::QUEUE_NEXT_LIVE_PATTERN_ID && Next.iPredecessorRoomTestEpoch == 0u &&
			Next.iPredecessorPatternSequence == F.Input().iLivePatternSequence &&
			Next.iExpectedNextRequestSequence == 0u,
		"Next after completed Flow reused a retired isolated predecessor tuple");
	(void)Wire(Next);

	auto LiveReservation = Event(Next, VALTAN_TEST_LIFECYCLE_STATE::NEXT_RESERVED);
	F.Input().Lifecycles.push_back(LiveReservation);
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().Is_Live() &&
			F.Service.Get_NextSnapshot().PinnedDefinitionRevision == Next.ExpectedDefinitionRevision,
		"live Next did not retain the exact definition revision sent in its CAS request");

	auto WrongRevision = Event(Next, VALTAN_TEST_LIFECYCLE_STATE::WAITING_FOR_PLAYER);
	WrongRevision.PinnedDefinitionRevision.Bytes.fill(0x43u);
	F.Input().Lifecycles.push_back(WrongRevision);
	F.Service.Update();
	Require(
		F.Service.Get_NextSnapshot().eState == VALTAN_NEXT_PATTERN_STATE::RESERVED &&
			F.Service.Get_NextSnapshot().PinnedDefinitionRevision == LiveReservation.PinnedDefinitionRevision,
		"a later live Next lifecycle changed its pinned definition revision");
}

// main의 테스트 표에 등록한 콜백이다. 등록된 시나리오 "all data-driven occurrences keep request identity and refresh Next predecessor"의 결과를 검증한다.
static void VerifyDataDrivenOccurrencesRetainRequestAndAdvanceNextPredecessor()
{
	for (const char* PatternId : {A, "VALTAN_GHOST_FINALE"})
	{
		// 판단 1. 일반 순번과 최댓값에서 같은 패턴 발생을 각각 끝낸다. 종료 뒤 다음 선행 회차로 넘어가는 커서가 경계에서 꼬이지 않는지 확인한다.
		for (const uint32_t Initial : {SEQUENCE, (numeric_limits<uint32_t>::max)()})
		{
			for (const auto TerminalState :
				 {VALTAN_TEST_LIFECYCLE_STATE::COMPLETED, VALTAN_TEST_LIFECYCLE_STATE::ABORTED})
			{
				Fixture F;
				F.StartAt(PatternId, Initial);

				auto First = Event(F.Current, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE);
				First.iPatternSequence = Initial;

				auto ActiveOccurrence = First;
				ActiveOccurrence.iPatternSequence = Initial == (numeric_limits<uint32_t>::max)() ? 1u : Initial + 1u;
				F.Input().Lifecycles.push_back(ActiveOccurrence);
				F.Service.Update();
				Require(
					F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE &&
						F.Service.Get_Snapshot().iObservedPatternSequence == ActiveOccurrence.iPatternSequence &&
						F.Service.Get_Snapshot().iRequestSequence == F.Current.iRequestSequence &&
						F.Service.Get_Snapshot().iRoomTestEpoch == EPOCH,
					"data-driven occurrence lost its request/epoch or failed wrap-safe advance");

				auto Stale = First;
				auto Ambiguous = ActiveOccurrence;
				Ambiguous.iPatternSequence += 0x80000000u;

				auto WrongEpoch = ActiveOccurrence;
				++WrongEpoch.iPatternSequence;
				++WrongEpoch.iRoomTestEpoch;

				auto WrongRequest = ActiveOccurrence;
				++WrongRequest.iPatternSequence;
				++WrongRequest.iRequestSequence;

				auto WrongPattern = ActiveOccurrence;
				++WrongPattern.iPatternSequence;
				WrongPattern.strPatternId = B;

				auto WrongRevision = ActiveOccurrence;
				++WrongRevision.iPatternSequence;
				WrongRevision.PinnedDefinitionRevision.Bytes.fill(0x43u);

				auto ForwardTerminal = ActiveOccurrence;
				++ForwardTerminal.iPatternSequence;
				ForwardTerminal.eState = VALTAN_TEST_LIFECYCLE_STATE::COMPLETED;

				for (const auto& Invalid :
					 {Stale, Ambiguous, WrongEpoch, WrongRequest, WrongPattern, WrongRevision, ForwardTerminal})
				{
					F.Input().Lifecycles.push_back(Invalid);
				}

				F.Service.Update();
				Require(
					F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE &&
						F.Service.Get_Snapshot().iObservedPatternSequence == ActiveOccurrence.iPatternSequence,
					"stale, ambiguous, foreign, or forward-terminal lifecycle changed the occurrence");

				auto PendingOccurrence = ActiveOccurrence;
				++PendingOccurrence.iPatternSequence;
				PendingOccurrence.eState = VALTAN_TEST_LIFECYCLE_STATE::PENDING;
				F.Input().Lifecycles.push_back(PendingOccurrence);
				F.Service.Update();
				Require(
					F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::QUEUED &&
						F.Service.Get_Snapshot().iObservedPatternSequence == PendingOccurrence.iPatternSequence,
					"new PENDING occurrence did not become the authoritative cursor");

				const auto Next = F.Queue();

				Require(
					Next.iPredecessorPatternSequence == PendingOccurrence.iPatternSequence &&
						Next.iPredecessorRoomTestEpoch == EPOCH,
					"Next used an occurrence before the last emitted PENDING cursor");
				(void)Wire(Next);

				auto Terminal = PendingOccurrence;
				Terminal.eState = TerminalState;

				if (VALTAN_TEST_LIFECYCLE_STATE::ABORTED == TerminalState)
				{
					Terminal.strReason = "harness abort after repeated occurrence";
				}

				F.Input().Lifecycles.push_back(Terminal);
				F.Service.Update();

				const VALTAN_PATTERN_TEST_STATE ExpectedState = VALTAN_TEST_LIFECYCLE_STATE::ABORTED == TerminalState
																	? VALTAN_PATTERN_TEST_STATE::ABORTED
																	: VALTAN_PATTERN_TEST_STATE::COMPLETED;

				Require(
					F.Service.Get_Snapshot().eState == ExpectedState &&
						F.Service.Get_Snapshot().iObservedPatternSequence == PendingOccurrence.iPatternSequence,
					"terminal lifecycle did not reuse the last emitted occurrence cursor");
			}
		}
	}
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ABORTED가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyInitialPlayTimeoutsStayBounded()
{
	Fixture F;

	Require(F.Service.Submit("Valtan Boss Tool", BOSS, A, ActiveRevision(), F.Status), "Play failed");
	F.Advance(5001u);
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ABORTED,
		"initial verdict no longer times out");
	Require(F.Service.Submit("Valtan Boss Tool", BOSS, A, ActiveRevision(), F.Status), "second Play failed");
	F.Input().Results.push_back(Verdict(F.Input().SentRequests.back()));
	F.Service.Update();
	F.Advance(15001u);
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ABORTED,
		"initial queued start no longer times out");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::REQUEST_PENDING가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyInitialPlayCarriesExactActiveRevision()
{
	Fixture F;
	const GameplayDataRevision Revision = ActiveRevision();
	const GameplayDataRevision Missing{};

	Require(
		!F.Service.Submit("Valtan Boss Tool", BOSS, A, Missing, F.Status) && F.Input().SentRequests.empty(),
		"Play accepted a missing expected active definition revision");
	Require(
		F.Service.Submit("Valtan Boss Tool", BOSS, A, Revision, F.Status),
		"Play rejected a valid expected active definition revision");

	const C2S_VALTAN_TEST_REQUEST Request = F.Input().SentRequests.back();

	Require(
		Request.ExpectedDefinitionRevision == Revision && F.Service.Get_Snapshot().PinnedDefinitionRevision == Revision,
		"Play did not retain the exact expected active revision");

	auto WrongVerdict = Verdict(Request);
	WrongVerdict.ExpectedDefinitionRevision.Bytes[0] ^= 0xffu;
	F.Input().Results.push_back(WrongVerdict);

	auto WrongLifecycle = Event(Request, VALTAN_TEST_LIFECYCLE_STATE::PENDING);
	WrongLifecycle.PinnedDefinitionRevision.Bytes[0] ^= 0xffu;
	F.Input().Lifecycles.push_back(WrongLifecycle);
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::REQUEST_PENDING,
		"Play accepted a verdict or lifecycle for another definition revision");

	F.Input().Results.push_back(Verdict(Request));
	F.Input().Lifecycles.push_back(Event(Request, VALTAN_TEST_LIFECYCLE_STATE::PENDING));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::QUEUED &&
			F.Service.Get_Snapshot().PinnedDefinitionRevision == Revision,
		"Play did not admit the matching exact revision lifecycle");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 !Write_Message(InvalidEpochWriter, InvalidRestart)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyActiveRestartReplacesExactOccurrence()
{
	Fixture F;
	F.Start();

	const VALTAN_PATTERN_TEST_SNAPSHOT Before = F.Service.Get_Snapshot();

	Require(
		F.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, ReplacementRevision(), F.Status),
		"exact active restart was rejected");
	Require(
		F.Status.find("one-Pattern occurrence") != string::npos && F.Status.find("first Stage") != string::npos &&
			F.Status.find("current arena") != string::npos,
		"Pattern Restart status did not distinguish exact boss-only replay from saved Flow restart");

	const auto Restart = F.Input().SentRequests.back();

	Require(
		Restart.eOperation == VALTAN_TEST_OPERATION::RESTART_PATTERN_ID &&
			Restart.iRequestSequence == Before.iRequestSequence + 1u && Restart.strBossPlacementId == BOSS &&
			Restart.strPatternId == A && Restart.iPredecessorRoomTestEpoch == Before.iRoomTestEpoch &&
			Restart.iPredecessorPatternSequence == Before.iObservedPatternSequence &&
			Restart.ExpectedDefinitionRevision == Before.PinnedDefinitionRevision &&
			Restart.ReplacementDefinitionRevision == ReplacementRevision() &&
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::REQUEST_PENDING &&
			F.Service.Get_Snapshot().PinnedDefinitionRevision == ReplacementRevision(),
		"restart did not allocate a fresh stable-ID request identity");

	const vector<uint8_t> RestartWire = Wire(Restart);
	CPacketReader RestartReader{RestartWire};
	C2S_VALTAN_TEST_REQUEST DecodedRestart{};

	Require(
		Read_Message(RestartReader, DecodedRestart) && 0u == RestartReader.Get_RemainingSize() &&
			DecodedRestart.iRequestSequence == Restart.iRequestSequence &&
			DecodedRestart.eOperation == VALTAN_TEST_OPERATION::RESTART_PATTERN_ID &&
			DecodedRestart.iPredecessorRoomTestEpoch == Before.iRoomTestEpoch &&
			DecodedRestart.iPredecessorPatternSequence == Before.iObservedPatternSequence &&
			DecodedRestart.ExpectedDefinitionRevision == Before.PinnedDefinitionRevision &&
			DecodedRestart.ReplacementDefinitionRevision == ReplacementRevision(),
		"restart wire dropped a predecessor or replacement CAS field");

	auto InvalidRestart = Restart;
	InvalidRestart.iPredecessorRoomTestEpoch = 0u;
	CPacketWriter InvalidEpochWriter;

	Require(!Write_Message(InvalidEpochWriter, InvalidRestart), "restart wire accepted a zero predecessor epoch");
	InvalidRestart = Restart;
	InvalidRestart.iPredecessorPatternSequence = 0u;
	CPacketWriter InvalidSequenceWriter;

	Require(!Write_Message(InvalidSequenceWriter, InvalidRestart), "restart wire accepted a zero predecessor sequence");
	InvalidRestart = Restart;
	InvalidRestart.ExpectedDefinitionRevision = {};
	CPacketWriter InvalidRevisionWriter;

	Require(
		!Write_Message(InvalidRevisionWriter, InvalidRestart),
		"restart wire accepted a missing predecessor revision");
	InvalidRestart = Restart;
	InvalidRestart.ReplacementDefinitionRevision = {};
	CPacketWriter InvalidReplacementWriter;

	Require(
		!Write_Message(InvalidReplacementWriter, InvalidRestart),
		"restart wire accepted a missing replacement revision");
	InvalidRestart = Restart;
	InvalidRestart.iExpectedNextRequestSequence = 7u;
	CPacketWriter HiddenNextWriter;

	Require(!Write_Message(HiddenNextWriter, InvalidRestart), "restart wire accepted a hidden Next reservation token");

	/* Server boss-only replacement aborts the old request before emitting the
		   new occurrence. That old edge must not terminate the replacement. */
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_TEST_LIFECYCLE_STATE::ABORTED));

	auto WrongReplacementVerdict = Verdict(Restart);
	WrongReplacementVerdict.ReplacementDefinitionRevision = ActiveRevision();
	F.Input().Results.push_back(WrongReplacementVerdict);
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::REQUEST_PENDING,
		"restart admitted a verdict for another replacement revision");
	F.Input().Results.push_back(Verdict(Restart));

	auto Pending = Event(Restart, VALTAN_TEST_LIFECYCLE_STATE::PENDING);
	Pending.iRoomTestEpoch = EPOCH + 1u;
	Pending.iPatternSequence = SEQUENCE + 1u;
	F.Input().Lifecycles.push_back(Pending);
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::QUEUED &&
			F.Service.Get_Snapshot().iRequestSequence == Restart.iRequestSequence &&
			F.Service.Get_Snapshot().iRoomTestEpoch == EPOCH + 1u &&
			F.Service.Get_Snapshot().iObservedPatternSequence == SEQUENCE + 1u &&
			F.Service.Get_Snapshot().PinnedDefinitionRevision == ReplacementRevision(),
		"restart did not ignore the old abort and adopt the new pending occurrence");

	auto Active = Pending;
	Active.eState = VALTAN_TEST_LIFECYCLE_STATE::ACTIVE;
	F.Input().Lifecycles.push_back(Active);
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE &&
			F.Service.Get_Snapshot().iRequestSequence == Restart.iRequestSequence &&
			F.Service.Get_Snapshot().iObservedPatternSequence == SEQUENCE + 1u,
		"replacement occurrence did not become authoritative ACTIVE");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 !F.Service.Restart_ActivePattern( "Valtan Boss Tool", BOSS, A, F.Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyActiveRestartRejectsConflictsAndRollsBack()
{
	Fixture F;
	F.Start();

	const size_t SentBefore = F.Input().SentRequests.size();

	Require(
		!F.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, GameplayDataRevision{}, F.Status) &&
			!F.Service.Restart_ActivePattern("Effect Tool", BOSS, A, F.Status) &&
			!F.Service.Restart_ActivePattern("Valtan Boss Tool", "boss.valtan.other", A, F.Status) &&
			!F.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, B, F.Status) &&
			SentBefore == F.Input().SentRequests.size(),
		"restart accepted another consumer or a non-exact active identity");

	F.Input().bFlowInFlight = true;
	Require(
		!F.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, F.Status),
		"restart replaced an ordered Flow");
	F.Input().bFlowInFlight = false;
	F.Input().bFlowStartPending = true;
	Require(
		!F.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, F.Status),
		"restart replaced a pending Flow start");
	F.Input().bFlowStartPending = false;
	(void)F.Reserve();
	Require(
		!F.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, F.Status),
		"restart discarded an approved Next reservation");

	Fixture SendFailure;
	SendFailure.Start();

	const VALTAN_PATTERN_TEST_SNAPSHOT BeforeSendFailure = SendFailure.Service.Get_Snapshot();
	SendFailure.Input().bSendSucceeds = false;
	Require(
		!SendFailure.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, SendFailure.Status) &&
			SendFailure.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::ACTIVE &&
			SendFailure.Service.Get_Snapshot().iRequestSequence == BeforeSendFailure.iRequestSequence,
		"transport failure replaced the active occurrence locally");

	Fixture Rejected;
	Rejected.Start();

	const VALTAN_PATTERN_TEST_SNAPSHOT BeforeRejection = Rejected.Service.Get_Snapshot();

	Require(
		Rejected.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, Rejected.Status),
		"restart request setup failed");

	const auto Restart = Rejected.Input().SentRequests.back();

	Require(
		!Rejected.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, Rejected.Status),
		"a second restart replaced the pending verdict");
	Rejected.Input().Results.push_back(Verdict(Restart, VALTAN_TEST_RESULT::REJECTED_OCCURRENCE_PRESERVED));
	Rejected.Service.Update();

	const auto& Restored = Rejected.Service.Get_Snapshot();

	Require(
		Restored.eState == VALTAN_PATTERN_TEST_STATE::ACTIVE &&
			Restored.iRequestSequence == BeforeRejection.iRequestSequence &&
			Restored.iRoomTestEpoch == BeforeRejection.iRoomTestEpoch &&
			Restored.iObservedPatternSequence == BeforeRejection.iObservedPatternSequence &&
			Restored.strStatus.find("previous Server occurrence remains authoritative") != string::npos,
		"typed preserved Restart rejection did not restore the prior occurrence");

	Fixture Stale;
	Stale.Start();
	Require(
		Stale.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, Stale.Status),
		"stale restart request setup failed");

	const auto StaleRequest = Stale.Input().SentRequests.back();
	Stale.Input().Results.push_back(Verdict(StaleRequest, VALTAN_TEST_RESULT::REJECTED_STALE_TEST));
	Stale.Service.Update();
	Require(
		Stale.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::REJECTED &&
			!Stale.Service.Has_PlaybackOwnership() &&
			!Stale.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, Stale.Status),
		"stale Restart verdict falsely restored a retired predecessor");
}

// main의 테스트 표에 등록한 콜백이다. 등록된 시나리오 "completed hold restart allocates a new occurrence"의 결과를 검증한다.
static void VerifyCompletedRestartReplacesExactHold()
{
	Fixture F;
	F.Start();
	F.Complete();

	const VALTAN_PATTERN_TEST_SNAPSHOT Before = F.Service.Get_Snapshot();

	Require(
		Before.eState == VALTAN_PATTERN_TEST_STATE::COMPLETED &&
			F.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, F.Status),
		"authoritative completed hold could not restart");

	const auto Restart = F.Input().SentRequests.back();

	Require(
		Restart.eOperation == VALTAN_TEST_OPERATION::RESTART_PATTERN_ID &&
			Restart.iPredecessorRoomTestEpoch == Before.iRoomTestEpoch &&
			Restart.iPredecessorPatternSequence == Before.iObservedPatternSequence &&
			Restart.ExpectedDefinitionRevision == Before.PinnedDefinitionRevision,
		"completed Restart lost its exact predecessor tuple");
	F.Input().Results.push_back(Verdict(Restart));

	auto Pending = Event(Restart, VALTAN_TEST_LIFECYCLE_STATE::PENDING);
	Pending.iRoomTestEpoch = Before.iRoomTestEpoch + 1u;
	Pending.iPatternSequence = Before.iObservedPatternSequence + 1u;
	F.Input().Lifecycles.push_back(Pending);
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::QUEUED &&
			F.Service.Get_Snapshot().iRequestSequence == Restart.iRequestSequence &&
			F.Service.Get_Snapshot().iObservedPatternSequence == Before.iObservedPatternSequence + 1u,
		"completed Restart did not adopt the replacement occurrence");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Restart_ActivePattern( "Valtan Boss Tool", BOSS, A, F.Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyRestartTimeoutKeepsExactRetryIdentity()
{
	Fixture F;
	F.Start();
	Require(
		F.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, F.Status),
		"restart timeout fixture could not send its first request");

	const C2S_VALTAN_TEST_REQUEST Restart = F.Input().SentRequests.back();
	/* The predecessor may complete while the Restart verdict is lost. Its
		   old request identity must update the fallback instead of being dropped. */
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_TEST_LIFECYCLE_STATE::COMPLETED));
	F.Service.Update();
	F.Advance(5100u);
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::RESTART_UNCONFIRMED &&
			F.Service.Has_PlaybackOwnership(),
		"ambiguous restart timeout discarded its in-flight ownership");
	Require(F.Service.Retry_UnconfirmedRestart(F.Status), "unconfirmed restart did not permit an exact retry");

	const C2S_VALTAN_TEST_REQUEST Retry = F.Input().SentRequests.back();

	Require(
		Retry.iRequestSequence == Restart.iRequestSequence && Retry.eOperation == Restart.eOperation &&
			Retry.strBossPlacementId == Restart.strBossPlacementId && Retry.strPatternId == Restart.strPatternId &&
			Retry.iPredecessorRoomTestEpoch == Restart.iPredecessorRoomTestEpoch &&
			Retry.iPredecessorPatternSequence == Restart.iPredecessorPatternSequence &&
			Retry.ExpectedDefinitionRevision == Restart.ExpectedDefinitionRevision &&
			Retry.ReplacementDefinitionRevision == Restart.ReplacementDefinitionRevision,
		"restart retry allocated or altered a wire identity");
	F.Input().Results.push_back(Verdict(Retry, VALTAN_TEST_RESULT::REJECTED_OCCURRENCE_PRESERVED));
	F.Service.Update();

	const auto& Reconciled = F.Service.Get_Snapshot();

	Require(
		Reconciled.eState == VALTAN_PATTERN_TEST_STATE::COMPLETED && !F.Service.Has_PlaybackOwnership() &&
			Reconciled.iRequestSequence == F.Current.iRequestSequence &&
			Reconciled.iObservedPatternSequence == SEQUENCE,
		"preserved exact-retry verdict revived ACTIVE after predecessor completion");

	Fixture Queued;
	Queued.Start();
	Require(
		Queued.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, Queued.Status),
		"queued timeout fixture could not send restart");

	const auto QueuedRequest = Queued.Input().SentRequests.back();
	Queued.Input().Results.push_back(Verdict(QueuedRequest));
	Queued.Service.Update();
	Queued.Advance(15100u);
	Require(
		Queued.Service.Get_Snapshot().eState == VALTAN_PATTERN_TEST_STATE::RESTART_UNCONFIRMED &&
			Queued.Service.Has_PlaybackOwnership(),
		"queued restart lifecycle timeout became a false terminal abort");
}

// main의 테스트 표에 등록한 콜백이다. 검사 조건 중 Next.Service.Get_NextCommand().PinnedPatternSoundSourceReceipt == SoundA가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyPatternSoundReceiptPinsOccurrenceRestartAndAutoNext()
{
	Fixture Invalid;

	Require(
		!Invalid.Service.Submit(
			"Valtan Boss Tool",
			BOSS,
			A,
			ActiveRevision(),
			VALTAN_PATTERN_SOUND_SOURCE_RECEIPT{},
			Invalid.Status) &&
			Invalid.Input().SentRequests.empty(),
		"Play accepted a missing S receipt or sent before fail-closed validation");
	Fixture F;
	const auto SoundA = SoundReceipt('a');
	const auto SoundB = SoundReceipt('b');

	Require(
		F.Service.Submit("Valtan Boss Tool", BOSS, A, ActiveRevision(), SoundA, F.Status),
		"Play rejected a valid exact Pattern Sound receipt");
	F.Current = F.Input().SentRequests.back();
	Require(
		F.Service.Get_Snapshot().PinnedPatternSoundSourceReceipt == SoundA &&
			F.Service.Has_PatternSoundMutationBarrier(),
		"pending Play did not pin S or expose its mutation barrier");
	F.Input().Results.push_back(Verdict(F.Current));
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().PinnedPatternSoundSourceReceipt == SoundA &&
			F.Service.Verify_PatternSoundSourceReceipt(SoundA, F.Status) &&
			!F.Service.Verify_PatternSoundSourceReceipt(SoundB, F.Status),
		"ACTIVE occurrence did not retain or verify its exact S receipt");
	Require(
		!F.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, ActiveRevision(), SoundB, F.Status) &&
			F.Service.Restart_ActivePattern("Valtan Boss Tool", BOSS, A, ActiveRevision(), SoundA, F.Status),
		"Restart did not reject a foreign S or retain the predecessor S");
	F.Advance(5100u);
	Require(
		!F.Service.Retry_UnconfirmedRestart(SoundB, F.Status) && F.Service.Retry_UnconfirmedRestart(SoundA, F.Status),
		"unconfirmed Restart did not bind exact retry to S");

	Fixture Next;
	Next.Start();
	Require(
		!Next.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, B, ActiveRevision(), SoundB, Next.Status) &&
			Next.Service.Queue_NextPattern("Valtan Boss Tool", BOSS, B, ActiveRevision(), SoundA, Next.Status),
		"Next did not enforce its predecessor S receipt");

	const auto NextRequest = Next.Input().SentRequests.back();

	Require(
		Next.Service.Get_NextCommand().PinnedPatternSoundSourceReceipt == SoundA,
		"pending Next command did not pin S");
	Next.Input().Results.push_back(Verdict(NextRequest));
	Next.Service.Update();
	Require(
		Next.Service.Get_NextSnapshot().PinnedPatternSoundSourceReceipt == SoundA,
		"approved Next reservation lost S");
	Next.Input().Lifecycles.push_back(Event(NextRequest, VALTAN_TEST_LIFECYCLE_STATE::ACTIVE));
	Next.Service.Update();
	Require(
		Next.Service.Get_Snapshot().strPatternId == B &&
			Next.Service.Get_Snapshot().PinnedPatternSoundSourceReceipt == SoundA &&
			Next.Service.Verify_PatternSoundSourceReceipt(SoundA, Next.Status),
		"auto-promoted Next occurrence lost its pinned S receipt");
}
NS_END
using namespace BossToolTestsDetail;

int Run_CinematicViewRebaseContractTests();

// CRT가 시작하는 이 하네스의 진입점이다. 검사 결과를 호출한 프로세스에 종료 코드로 돌려준다.
int main(const int argc, const char* const argv[])
{
	// 판단 1. 명령줄에 그래프 모델 단독 검증을 지정하면 그 검사 결과를 그대로 종료 코드로 낸다. 다른 계약의 결과와 별도로 회귀를 재현할 수 있다.
	if (argc == 2 && string(argv[1]) == "--action-composition-graph-contract")
	{
		return Run_ActionCompositionGraphModelContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--cinematic-view-rebase-contract")
	{
		return Run_CinematicViewRebaseContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--registry-bound-effect-test-contract")
	{
		return Run_RegistryBoundEffectTestContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--valtan-presentation-contract")
	{
		return Run_ValtanPresentationContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-pattern-delete-contract")
	{
		return Run_KoukuPatternDeleteContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--box-detail-routing-contract")
	{
		return Run_BoxDetailRoutingContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-box-detail-contract")
	{
		return Run_KoukuBoxDetailContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-collider-duplicate-contract")
	{
		return Run_KoukuColliderDuplicateContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-fixed-damage-contract")
	{
		return Run_KoukuFixedDamageContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-collider-group-contract")
	{
		return Run_KoukuColliderGroupContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--presentation-generation-admission-contract")
	{
		return Run_ValtanPresentationGenerationAdmissionContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-sound-timeline-contract")
	{
		return Run_KoukuSoundTimelineContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-preview-transport-contract")
	{
		return Run_KoukuPreviewTransportContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-sequence-document-contract")
	{
		return Run_KoukuSequenceDocumentContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-parent-timing-contract")
	{
		return Run_KoukuSequentialParentTimingContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-independent-row-clock-contract")
	{
		return Run_KoukuIndependentRowClockContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-world-effect-frame-contract")
	{
		return Run_KoukuWorldEffectFrameContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-append-resources-contract")
	{
		return Run_KoukuAppendResourcesContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-composition-editor-contract")
	{
		return Run_KoukuCompositionEditorContractTests();
	}

	if (argc == 2 && string(argv[1]) == "--kouku-composition-timeline-contract")
	{
		return Run_KoukuCompositionTimelineContractTests();
	}

	if (argc != 1)
	{
		cerr
			<< "Usage: BossToolTests "
			   "[--action-composition-graph-contract | --cinematic-view-rebase-contract | --valtan-presentation-contract | --registry-bound-effect-test-contract | --kouku-pattern-delete-contract | --presentation-generation-admission-contract | --kouku-composition-editor-contract | --kouku-append-resources-contract | --kouku-world-effect-frame-contract | --kouku-preview-transport-contract | --kouku-sequence-document-contract | --kouku-collider-group-contract | --box-detail-routing-contract | --kouku-box-detail-contract | --kouku-collider-duplicate-contract | --kouku-fixed-damage-contract | --kouku-parent-timing-contract | --kouku-independent-row-clock-contract | --kouku-sound-timeline-contract | --kouku-composition-timeline-contract]\n";
		return 2;
	}

	const vector<pair<const char*, function<void()>>> Tests{
		{"authoritative predecessor and no reset", VerifyAuthoritativePredecessorAndNoReset},
		{"A completed before B verdict and PENDING", VerifyCompletionBeforeVerdictAndPending},
		{"B verdict before A completed and player wait", VerifyVerdictBeforeCompletionAndDeadPlayerWait},
		{"B lifecycle before verdict", VerifyLifecycleBeforeVerdict},
		{"outcome followup rebases Next occurrence", VerifyOutcomeFollowupRebasesNextOccurrence},
		{"rejected C preserves B", VerifyRejectedReplacementPreservesReservation},
		{"accepted C ignores late B abort", VerifyAcceptedReplacementIgnoresOldAbort},
		{"clear timeout same-payload retry and replay", VerifyClearTimeoutRetryAndReplayedVerdict},
		{"rejected clear preserves B", VerifyRejectedClearPreservesReservation},
		{"full echoed identity and legacy duplicate", VerifyFullEchoAndUnexpectedDuplicate},
		{"generation/disconnect invalidates before drain", VerifyGenerationAndDisconnectBeforeDrain},
		{"A to A occurrence identity and HUD isolation", VerifySamePatternOccurrencesRemainDistinct},
		{"Flow conflict send rollback request exhaustion", VerifyFlowConflictSendRollbackAndExhaustion},
		{"Next abort and presentation isolation", VerifyNextAbortAndPresentationIsolation},
		{"initial Play 5s/15s timeouts", VerifyInitialPlayTimeoutsStayBounded},
		{"initial Play exact active definition revision", VerifyInitialPlayCarriesExactActiveRevision},
		{"exact active restart allocates a new occurrence", VerifyActiveRestartReplacesExactOccurrence},
		{"active restart rejects conflicts and rolls back", VerifyActiveRestartRejectsConflictsAndRollsBack},
		{"completed hold restart allocates a new occurrence", VerifyCompletedRestartReplacesExactHold},
		{"restart timeout preserves exact retry identity", VerifyRestartTimeoutKeepsExactRetryIdentity},
		{"Pattern Sound S pins Play Restart and auto-Next", VerifyPatternSoundReceiptPinsOccurrenceRestartAndAutoNext},
		{"all data-driven occurrences keep request identity and refresh Next predecessor",
		 VerifyDataDrivenOccurrencesRetainRequestAndAdvanceNextPredecessor},
		{"live Product Next without isolated Play", VerifyLiveProductWithoutIsolatedPlay},
		{"live epoch identity and exact retry", VerifyLiveEpochIdentityAndExactRetry},
		{"live lifecycle before verdict", VerifyLiveLifecycleBeforeVerdict},
		{"live reservation replacement and clear", VerifyLiveReservationReplacementAndClear},
		{"live idle consumed player wait", VerifyLiveIdleConsumedPlayerWait},
		{"live Flow and readiness revalidation", VerifyLiveFlowAndReadinessRevalidation},
		{"new world live Next after old test", VerifyNewWorldLiveNextAfterOldTest},
		{"Flow reset retires completed isolated predecessor", VerifyFlowResetInvalidatesCompletedTest},
	};
	size_t Failed = 0u;

	for (const auto& [Name, Test] : Tests)
	{
		try
		{
			Test();
		}
		catch (const exception& Error)
		{
			++Failed;
			cerr << "FAIL " << Name << ": " << Error.what() << '\n';
		}
	}

	cout << "BossToolTests: " << Tests.size() - Failed << "/" << Tests.size() << " passed\n";

	const int FlowFailures = Run_ValtanPatternFlowServiceTests();
	const int TuningFailures = Run_ValtanTuningCommandServiceTests();
	const int PresentationFailures = Run_ValtanPresentationContractTests();
	const int EncounterReferenceFailures = Run_ValtanEncounterReferenceContractTests();
	const int CanonicalGraphFailures = Run_ValtanCanonicalGraphContractTests();
	const int BossCompositionDocumentFailures = Run_BossCompositionDocumentContractTests();
	const int CompositionGraphFailures = Run_ActionCompositionGraphModelContractTests();
	const int BossLogicFlowFailures = Run_BossLogicFlowViewModelContractTests();
	const int PatternSoundCueFailures = Run_ValtanPatternSoundCueDocumentContractTests();
	const int AnimationBindingDocumentFailures = Run_ValtanPatternAnimationBindingDocumentContractTests();
	const int EffectCueAuthoringFailures = Run_ValtanPatternEffectCueAuthoringContractTests();
	const int PresentationGenerationAdmissionFailures = Run_ValtanPresentationGenerationAdmissionContractTests();
	const int CombatDebugVisibilityFailures = Run_CombatDebugVisibilityContractTests();
	const int PlayerHandGripTransformFailures = Run_PlayerHandGripTransformContractTests();

	return 0u == Failed && 0 == FlowFailures && 0 == TuningFailures && 0 == PresentationFailures &&
				   0 == EncounterReferenceFailures && 0 == CanonicalGraphFailures &&
				   0 == BossCompositionDocumentFailures && 0 == CompositionGraphFailures &&
				   0 == BossLogicFlowFailures && 0 == PatternSoundCueFailures &&
				   0 == AnimationBindingDocumentFailures && 0 == EffectCueAuthoringFailures &&
				   0 == PresentationGenerationAdmissionFailures && 0 == CombatDebugVisibilityFailures &&
				   0 == PlayerHandGripTransformFailures
			   ? 0
			   : 1;
}
