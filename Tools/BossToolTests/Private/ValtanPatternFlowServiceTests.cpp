#include "ValtanPatternFlowService.h"
#include "../../Build/Tool_Defines.h"
#include "Network/PacketWriter.h"

using namespace Client;
using namespace LostArk::Shared;

NS_BEGIN(ValtanPatternFlowServiceTestsDetail)
constexpr const char* BOSS = "boss.valtan.center";
constexpr uint32_t EPOCH = 17u;

// 호출자에게 돌려주는 결과는 Revision이다.
static GameplayDataRevision Make_DefinitionRevision(const uint8_t Value = 0x42u)
{
	GameplayDataRevision Revision{};
	Revision.Bytes.fill(Value);

	return Revision;
}

// 대표 호출 위치 · VerifyBattlePreviewSnapshotAndExactRetry (반환값을 sound에 저장)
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

// 호출자에게 돌려주는 결과는 Flow이다.
static VALTAN_PATTERN_FLOW_DEFINITION MakeFlow()
{
	VALTAN_PATTERN_FLOW_DEFINITION Flow;
	Flow.strFlowId = "flow.valtan.boss-tool.default";
	Flow.iNextSlotOrdinal = 100u;
	Flow.Slots = {
		{"flow.valtan.boss-tool.default.slot.000099", "VALTAN_WHIRLWIND"},
		{"flow.valtan.boss-tool.default.slot.000002", "VALTAN_FOUR_SLASH"},
		{"flow.valtan.boss-tool.default.slot.000030", "VALTAN_DASH_CHARGE"}};

	return Flow;
}

// 호출 위치 · Verdict, Event. 검사 조건 중 Write_Message(Writer, Message)가 참인지 확인해 이 경로의 회귀를 검출한다.
template <class T> static vector<uint8_t> Wire(const T& Message)
{
	CPacketWriter Writer;

	Require(Write_Message(Writer, Message), "fixture violates the production Flow codec");

	return Writer.Get_Buffer();
}

// 대표 호출 위치 · VerifyBattleFirstTerminalAndIdentity
// 호출자에게 돌려주는 결과는 Out이다.
static S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT Verdict(
	const C2S_DEBUG_VALTAN_PATTERN_FLOW_START& Request,
	uint32_t Epoch = EPOCH,
	VALTAN_PATTERN_FLOW_RESULT Result = VALTAN_PATTERN_FLOW_RESULT::QUEUED)
{
	S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT Out;
	Out.iCommandSequence = Request.iRequestSequence;
	Out.eCommand = VALTAN_PATTERN_FLOW_COMMAND::START;
	Out.eResult = Result;
	Out.strFlowId = Request.strFlowId;
	Out.strFlowRevision = Request.strFlowRevision;

	if (Result == VALTAN_PATTERN_FLOW_RESULT::QUEUED || Result == VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED)
	{
		Out.iRoomFlowEpoch = Epoch;
		Out.PinnedDefinitionRevision.Bytes.fill(0x42u);
	}
	else
	{
		Out.strReason = "harness rejected replacement";
	}

	(void)Wire(Out);

	return Out;
}

// 대표 호출 위치 · VerifyBattleRotationCursor (반환값을 later에 저장)
// 호출자에게 돌려주는 결과는 Out이다.
static S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE Event(
	const C2S_DEBUG_VALTAN_PATTERN_FLOW_START& Request,
	VALTAN_PATTERN_FLOW_LIFECYCLE_STATE State,
	uint16_t Ordinal = 1u,
	uint32_t Epoch = EPOCH)
{
	S2C_DEBUG_VALTAN_PATTERN_FLOW_LIFECYCLE Out;
	Out.iRequestSequence = Request.iRequestSequence;
	Out.strBossPlacementId = Request.strBossPlacementId;
	Out.strFlowId = Request.strFlowId;
	Out.strFlowRevision = Request.strFlowRevision;
	Out.strStartSlotId = Request.strStartSlotId;
	Out.iSlotCount = static_cast<uint16_t>(Request.Slots.size());
	Out.eState = State;

	if (State == VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::REJECTED)
	{
		Out.strReason = "harness lifecycle rejection";
	}
	else
	{
		Out.iRoomFlowEpoch = Epoch;
		Out.iPatternSequence = 100u + Ordinal;
		Out.iCurrentSlotOrdinal = Ordinal;
		Out.strCurrentSlotId = Request.Slots.at(Ordinal - 1u).strSlotId;
		Out.strCurrentPatternId = Request.Slots.at(Ordinal - 1u).strPatternId;
		Out.PinnedDefinitionRevision.Bytes.fill(0x42u);

		if (State == VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED)
		{
			Out.strReason = "harness abort";
		}
	}

	(void)Wire(Out);

	return Out;
}

// ValtanPatternFlowServiceTests.cpp의 VerifyBattleFirstTerminalAndIdentity에서 ExpectedDefinitionRevision 값을 읽는다.
// 검사 코드의 VerifySavedOrderRestartCommit, VerifyRejectedReplacementKeepsOldRunAndStop에서 같은 값으로 묶이는 Flow, ExpectedDefinitionRevision, Current를 이 형식으로 전달한다.
struct Fixture
{
	// 호출 위치 · Send, Activate. 호출자에게 돌려주는 결과는 Service.Harness_Input()이다.
	auto& Input()
	{
		return Service.Harness_Input();
	}

	// 대표 호출 위치 · Fixture::Activate
	// 호출자에게 돌려주는 결과는 Input().SentStarts.back()이다.
	C2S_DEBUG_VALTAN_PATTERN_FLOW_START Send(char Revision = 'a')
	{
		Require(
			Service.Start(
				BOSS,
				Flow,
				string(64u, Revision),
				Flow.Slots.front().strSlotId,
				ExpectedDefinitionRevision,
				Status),
			"Flow start failed");
		Require(
			Status.find("complete saved Flow") != string::npos && Status.find("resets the arena") != string::npos &&
				Status.find("saved Pattern 01") != string::npos,
			"Flow restart status did not distinguish full saved-sequence replay from one Pattern");

		return Input().SentStarts.back();
	}

	// 대표 호출 위치 · VerifyBattleRotationCursor
	// 검사 조건 중 Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::ACTIVE && !Service.Has_PendingStart()가 참인지 확인해 이 경로의 회귀를 검출한다.
	void Activate()
	{
		Current = Send();
		Require(
			Service.Has_PendingStart() && Service.Has_PlaybackOwnership() &&
				Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::IDLE,
			"unapproved initial request became the admitted run or lost ownership");
		Input().Results.push_back(Verdict(Current));
		Input().Lifecycles.push_back(Event(Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE));
		Service.Update();
		Require(
			Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::ACTIVE && !Service.Has_PendingStart(),
			"initial Flow did not activate");
	}

	// 대표 호출 위치 · VerifyUnconfirmedRestartRetry
	// 테스트 시계를 Milliseconds만큼 진행한 뒤 서비스를 한 번 갱신한다.
	void Advance(uint64_t Milliseconds)
	{
		Input().iNowMilliseconds += Milliseconds;
		Service.Update();
	}

	// 대표 호출 위치 · VerifyStopTimeoutAndRetiredControl (반환값을 OldStop에 저장)
	// 호출자에게 돌려주는 결과는 Out이다.
	S2C_DEBUG_VALTAN_PATTERN_FLOW_RESULT StopVerdict() const
	{
		const auto& Stop = Service.Harness_Input().SentStops.back();
		auto Out = Verdict(Current);
		Out.eCommand = VALTAN_PATTERN_FLOW_COMMAND::STOP_AFTER_CURRENT;
		Out.iCommandSequence = Stop.iControlSequence;
		Out.iRoomFlowEpoch = Stop.iRoomFlowEpoch;
		(void)Wire(Out);

		return Out;
	}
	CValtanPatternFlowService& Service = CValtanPatternFlowService::Get();
	VALTAN_PATTERN_FLOW_DEFINITION Flow = MakeFlow();
	GameplayDataRevision ExpectedDefinitionRevision = Make_DefinitionRevision();
	C2S_DEBUG_VALTAN_PATTERN_FLOW_START Current;
	string Status;

public:
	// 테스트 객체가 생성될 때 서비스를 Harness_Reset으로 초기화해 이전 재생 상태를 제거한다.
	Fixture()
	{
		Service.Harness_Reset();
	}
};

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_PendingStart().Request.Slots.size() == 3u가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifySavedOrderRestartCommit()
{
	Fixture F;
	F.Activate();
	std::rotate(F.Flow.Slots.begin(), F.Flow.Slots.begin() + 2, F.Flow.Slots.end());

	const auto Replacement = F.Send('b');

	Require(
		Replacement.Slots[0].strPatternId == "VALTAN_DASH_CHARGE" &&
			Replacement.Slots[1].strPatternId == "VALTAN_WHIRLWIND" &&
			Replacement.Slots[2].strPatternId == "VALTAN_FOUR_SLASH" &&
			Replacement.strStartSlotId == F.Flow.Slots.front().strSlotId &&
			Replacement.ExpectedDefinitionRevision == F.ExpectedDefinitionRevision &&
			F.Service.Get_Snapshot().iRequestSequence == F.Current.iRequestSequence &&
			F.Service.Get_Snapshot().strFlowRevision == string(64u, 'a'),
		"restart reordered sparse IDs or replaced the current run before acceptance");
	F.Flow.Slots.clear();
	Require(F.Service.Get_PendingStart().Request.Slots.size() == 3u, "pending request aliases the authoring draft");
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 2u));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().strCurrentPatternId == "VALTAN_FOUR_SLASH" && F.Service.Has_PendingStart(),
		"pending restart stopped consuming the old lifecycle");
	F.Input().Results.push_back(Verdict(Replacement, EPOCH + 1u));
	F.Input().Lifecycles.push_back(Event(Replacement, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 1u, EPOCH + 1u));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().strCurrentPatternId == "VALTAN_DASH_CHARGE" &&
			F.Service.Get_Snapshot().iRoomFlowEpoch == EPOCH + 1u &&
			F.Service.Get_Snapshot().strFlowRevision == string(64u, 'b') && !F.Service.Has_PendingStart(),
		"accepted replacement did not commit its first saved slot");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 !F.Service.Has_PlaybackOwnership()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyRejectedReplacementKeepsOldRunAndStop()
{
	Fixture F;
	F.Activate();
	Require(F.Service.Stop_AfterCurrent(F.Status), "initial stop failed");

	const auto StopResult = F.StopVerdict();
	const auto Replacement = F.Send('b');
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 2u));
	F.Service.Update();
	F.Input().Results.push_back(Verdict(Replacement, 0u, VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW));
	F.Service.Update();
	Require(
		!F.Service.Has_PendingStart() && F.Service.Has_PlaybackOwnership() &&
			F.Service.Get_Snapshot().iRequestSequence == F.Current.iRequestSequence &&
			F.Service.Get_Snapshot().iRoomFlowEpoch == EPOCH && F.Service.Get_Snapshot().iCurrentSlotOrdinal == 2u &&
			F.Service.Get_Snapshot().bStopAfterCurrentRequested && !F.Service.Get_PendingStart().strStatus.empty(),
		"rejected restart lost the latest old run, epoch, stop, or rejection reason");
	F.Input().Results.push_back(StopResult);
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().strStatus == "Server accepted Stop After Current." &&
			!F.Service.Stop_AfterCurrent(F.Status),
		"old stop identity was discarded on rejected restart");
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD, 2u));
	F.Service.Update();
	Require(!F.Service.Has_PlaybackOwnership(), "terminal old Flow retained a stale stop token");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Send('b').iRequestSequence == F.Current.iRequestSequence + 1u가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyLocalFailuresPreserveCurrentRun()
{
	Fixture F;
	F.Activate();
	F.Input().bSendSucceeds = false;
	Require(
		!F.Service.Start(
			BOSS,
			F.Flow,
			string(64u, 'b'),
			F.Flow.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			F.Status),
		"failed transport accepted restart");
	F.Input().bSendSucceeds = true;

	auto Invalid = F.Flow;
	Invalid.Slots[1].strSlotId = Invalid.Slots.front().strSlotId;
	Require(
		!F.Service.Start(
			BOSS,
			Invalid,
			string(64u, 'b'),
			Invalid.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			F.Status),
		"duplicate slot accepted");
	Invalid = F.Flow;
	Invalid.Slots[1].strPatternId = "../invalid";
	Require(
		!F.Service.Start(
			BOSS,
			Invalid,
			string(64u, 'b'),
			Invalid.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			F.Status),
		"invalid stable ID accepted");
	Require(
		!F.Service.Start(
			BOSS,
			F.Flow,
			"bad revision",
			F.Flow.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			F.Status),
		"invalid revision accepted");
	Require(
		!F.Service.Start(BOSS, F.Flow, string(64u, 'b'), "missing.slot", F.ExpectedDefinitionRevision, F.Status),
		"missing start slot accepted");
	Require(
		!F.Service
			 .Start(BOSS, F.Flow, string(64u, 'b'), F.Flow.Slots.front().strSlotId, GameplayDataRevision{}, F.Status),
		"missing expected definition revision accepted");
	F.Input().bPendingNextCommand = true;
	Require(
		!F.Service.Start(
			BOSS,
			F.Flow,
			string(64u, 'b'),
			F.Flow.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			F.Status),
		"restart raced an unresolved Next control");
	Require(
		F.Input().SentStarts.size() == 1u && !F.Service.Has_PendingStart() &&
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::ACTIVE &&
			F.Service.Get_Snapshot().iRoomFlowEpoch == EPOCH,
		"local preflight/send failure mutated the admitted Flow");
	F.Input().bPendingNextCommand = false;
	Require(
		F.Send('b').iRequestSequence == F.Current.iRequestSequence + 1u,
		"unsent requests consumed or reused the next identity");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Has_PendingStart() && F.Service.Get_Snapshot().iRoomFlowEpoch == EPOCH가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyLifecycleFirstAndExactIdentity()
{
	Fixture F;
	F.Activate();

	const auto Replacement = F.Send('b');
	auto WrongSlot = Event(Replacement, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 1u, EPOCH + 1u);
	WrongSlot.strCurrentPatternId = Replacement.Slots[1].strPatternId;
	F.Input().Lifecycles.push_back(WrongSlot);

	auto WrongDefinition = Event(Replacement, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 1u, EPOCH + 1u);
	WrongDefinition.PinnedDefinitionRevision.Bytes.front() ^= 0xffu;
	F.Input().Lifecycles.push_back(WrongDefinition);
	F.Service.Update();
	Require(
		F.Service.Has_PendingStart() && F.Service.Get_Snapshot().iRoomFlowEpoch == EPOCH,
		"a valid-looking but wrong slot lifecycle confirmed restart");
	F.Input().Lifecycles.push_back(Event(Replacement, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 1u, EPOCH + 1u));
	F.Service.Update();
	Require(
		!F.Service.Has_PendingStart() && F.Service.Get_Snapshot().iRoomFlowEpoch == EPOCH + 1u,
		"matching lifecycle could not confirm before its verdict");
	F.Input().Results.push_back(Verdict(Replacement, EPOCH + 1u));
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED));

	auto WrongEpoch = Event(Replacement, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 2u, EPOCH);
	F.Input().Lifecycles.push_back(WrongEpoch);

	auto WrongRevision = WrongEpoch;
	WrongRevision.iRoomFlowEpoch = EPOCH + 1u;
	WrongRevision.PinnedDefinitionRevision.Bytes.fill(0x43u);
	F.Input().Lifecycles.push_back(WrongRevision);
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::ACTIVE &&
			F.Service.Get_Snapshot().iCurrentSlotOrdinal == 1u && F.Service.Get_Snapshot().iRoomFlowEpoch == EPOCH + 1u,
		"late old lifecycle/verdict or wrong epoch/revision damaged the new run");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 !F.Service.Retry_Start(F.Status) && F.Service.Has_PendingStart()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyUnconfirmedRestartRetry()
{
	Fixture F;
	F.Activate();

	const auto Replacement = F.Send('b');
	const auto OriginalWire = Wire(Replacement);
	F.Advance(5001u);
	Require(
		F.Service.Get_PendingStart().eState == VALTAN_PATTERN_FLOW_START_STATE::UNCONFIRMED &&
			F.Service.Get_Snapshot().iRoomFlowEpoch == EPOCH && F.Service.Has_PlaybackOwnership(),
		"restart timeout discarded the old run or unresolved ownership");
	Require(
		!F.Service.Start(
			BOSS,
			F.Flow,
			string(64u, 'c'),
			F.Flow.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			F.Status) &&
			!F.Service.Stop_AfterCurrent(F.Status),
		"pending restart allowed ambiguous new controls");
	F.Input().bSendSucceeds = false;
	Require(
		!F.Service.Retry_Start(F.Status) && F.Service.Has_PendingStart(),
		"retry transport failure lost the unresolved request");
	F.Input().bSendSucceeds = true;
	Require(
		F.Service.Retry_Start(F.Status) && Wire(F.Input().SentStarts.back()) == OriginalWire &&
			F.Input().SentStarts.size() == 3u,
		"retry allocated a different request or changed its ordered payload");
	F.Input().Results.push_back(Verdict(Replacement, EPOCH + 1u, VALTAN_PATTERN_FLOW_RESULT::DUPLICATE_IGNORED));
	F.Input().Lifecycles.push_back(
		Event(Replacement, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::COMPLETED_HOLD, 3u, EPOCH + 1u));
	F.Service.Update();
	Require(
		!F.Service.Has_PendingStart() && !F.Service.Has_PlaybackOwnership() &&
			F.Service.Get_Snapshot().iRoomFlowEpoch == EPOCH + 1u &&
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::COMPLETED_HOLD &&
			F.Input().SentStarts.size() == 3u,
		"replayed acceptance and terminal lifecycle did not settle without issuing another restart");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::PAUSED_FOR_REVIVE가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyInitialUnknownAndLongServerWait()
{
	Fixture F;
	F.Current = F.Send();
	F.Advance(60000u);
	Require(
		F.Service.Has_PlaybackOwnership() && F.Service.Has_PendingStart() &&
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::IDLE,
		"unconfirmed initial request was falsely aborted or confirmed");
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING));
	F.Service.Update();
	F.Advance(120000u);
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::REQUEST_PENDING &&
			!F.Service.Has_PendingStart() && F.Service.Has_PlaybackOwnership(),
		"Server-admitted PENDING inherited a local 15 second abort");
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PAUSED_FOR_REVIVE));
	F.Service.Update();
	F.Advance(120000u);
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::PAUSED_FOR_REVIVE,
		"manual revive wait expired");
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING, 2u));
	F.Service.Update();
	F.Advance(120000u);
	Require(
		F.Service.Get_Snapshot().iCurrentSlotOrdinal == 2u && F.Service.Has_PlaybackOwnership(),
		"targetless inter-slot wait lost its Server program");
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING, 3u));
	F.Service.Update();
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::COMPLETED_HOLD, 3u));
	F.Service.Update();
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::COMPLETED_HOLD &&
			!F.Service.Has_PlaybackOwnership(),
		"late lifecycle resurrected a completed Flow");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::ABORTED가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyWorldChangeAndDisconnect()
{
	for (bool Disconnect : {false, true})
	{
		Fixture F;
		F.Activate();

		const auto Replacement = F.Send('b');
		F.Input().Results.push_back(Verdict(Replacement, EPOCH + 1u));
		F.Input().Lifecycles.push_back(Event(Replacement, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 1u, EPOCH + 1u));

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
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::ABORTED && !F.Service.Has_PendingStart() &&
				!F.Service.Has_PlaybackOwnership(),
			"old-world queued approval survived cleanup");
		F.Input().bConnected = true;
		F.Input().Results.push_back(Verdict(Replacement, EPOCH + 1u));
		F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE));
		F.Service.Update();
		Require(
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::ABORTED,
			"late events resurrected a disconnected generation");
	}
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_Snapshot().Is_TerminalHold() && F.Service.Has_PlaybackOwnership()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyOldTerminalDuringReplacement()
{
	for (auto Terminal :
		 {VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::COMPLETED_HOLD, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD})
	{
		Fixture F;
		F.Activate();

		const auto Replacement = F.Send('b');
		F.Input().Lifecycles.push_back(Event(F.Current, Terminal));
		F.Service.Update();
		Require(
			F.Service.Get_Snapshot().Is_TerminalHold() && F.Service.Has_PlaybackOwnership(),
			"old terminal lost the pending replacement or failed to update its own snapshot");
		F.Input().Lifecycles.push_back(Event(Replacement, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::REJECTED));
		F.Service.Update();
		Require(
			!F.Service.Has_PlaybackOwnership() && F.Service.Get_Snapshot().Is_TerminalHold() &&
				F.Service.Get_Snapshot().iRequestSequence == F.Current.iRequestSequence,
			"lifecycle rejection restored an obsolete active copy of the old run");
	}
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Stop_AfterCurrent(F.Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyStopTimeoutAndRetiredControl()
{
	Fixture F;
	F.Activate();
	Require(F.Service.Stop_AfterCurrent(F.Status), "stop failed");

	const auto OldStop = F.StopVerdict();
	F.Advance(5001u);
	Require(
		!F.Service.Stop_AfterCurrent(F.Status) && F.Service.Has_PlaybackOwnership(),
		"stop timeout allowed another control or discarded ownership");

	const auto Replacement = F.Send('b');
	F.Input().Results.push_back(Verdict(Replacement, EPOCH + 1u));
	F.Input().Lifecycles.push_back(Event(Replacement, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 1u, EPOCH + 1u));
	F.Service.Update();
	Require(
		!F.Service.Get_Snapshot().bStopAfterCurrentRequested && F.Service.Stop_AfterCurrent(F.Status),
		"accepted restart inherited the previous run's stop flag");
	F.Input().Results.push_back(OldStop);
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().iRoomFlowEpoch == EPOCH + 1u && F.Service.Get_Snapshot().bStopAfterCurrentRequested &&
			F.Service.Get_Snapshot().strStatus != "Server accepted Stop After Current.",
		"a retired stop token acknowledged the new run's control");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 등록된 시나리오 "all data-driven same-slot occurrences keep a correlated wrap-safe cursor"의 결과를 검증한다.
static void VerifyDataDrivenSameSlotOccurrenceCursor()
{
	for (const char* PatternId : {"VALTAN_WHIRLWIND", "VALTAN_GHOST_FINALE"})
	{
		// 판단 1. 같은 슬롯을 다시 실행할 때 일반 순번과 32비트 끝 순번 양쪽에서 테스트한다. 재생 목록 순번과 발생 회차의 진행을 혼동하지 않는지 본다.
		for (const uint32_t Initial : {101u, (numeric_limits<uint32_t>::max)()})
		{
			for (const auto TerminalState :
				 {VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED})
			{
				Fixture F;
				F.Flow.Slots.front().strPatternId = PatternId;
				F.Current = F.Send();
				F.Input().Results.push_back(Verdict(F.Current));

				auto First = Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE);
				First.iPatternSequence = Initial;
				F.Input().Lifecycles.push_back(First);
				F.Service.Update();

				auto ActiveOccurrence = First;
				ActiveOccurrence.iPatternSequence = Initial == (numeric_limits<uint32_t>::max)() ? 1u : Initial + 1u;
				F.Input().Lifecycles.push_back(ActiveOccurrence);
				F.Service.Update();
				Require(
					F.Service.Get_Snapshot().iPatternSequence == ActiveOccurrence.iPatternSequence &&
						F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::ACTIVE,
					"same-slot data-driven ACTIVE occurrence did not advance wrap-safely");

				auto PendingOccurrence = ActiveOccurrence;
				PendingOccurrence.iPatternSequence = ActiveOccurrence.iPatternSequence + 1u;
				PendingOccurrence.eState = VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::PENDING;
				F.Input().Lifecycles.push_back(PendingOccurrence);
				F.Service.Update();
				Require(
					F.Service.Get_Snapshot().iPatternSequence == PendingOccurrence.iPatternSequence &&
						F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::REQUEST_PENDING,
					"same-slot PENDING occurrence did not become the terminal cursor");

				auto Stale = ActiveOccurrence;
				auto Ambiguous = PendingOccurrence;
				Ambiguous.iPatternSequence += 0x80000000u;

				auto WrongRequest = PendingOccurrence;
				++WrongRequest.iRequestSequence;
				++WrongRequest.iPatternSequence;

				auto WrongOwner = PendingOccurrence;
				WrongOwner.strBossPlacementId = "boss.valtan.other";
				++WrongOwner.iPatternSequence;

				auto WrongEpoch = PendingOccurrence;
				++WrongEpoch.iRoomFlowEpoch;
				++WrongEpoch.iPatternSequence;

				auto WrongFlowRevision = PendingOccurrence;
				WrongFlowRevision.strFlowRevision = string(64u, 'b');
				++WrongFlowRevision.iPatternSequence;

				auto WrongPinnedRevision = PendingOccurrence;
				WrongPinnedRevision.PinnedDefinitionRevision.Bytes.fill(0x43u);
				++WrongPinnedRevision.iPatternSequence;

				auto WrongSlot = PendingOccurrence;
				WrongSlot.strCurrentSlotId = "flow.valtan.boss-tool.default.slot.999999";
				++WrongSlot.iPatternSequence;

				for (const auto& Invalid :
					 {Stale,
					  Ambiguous,
					  WrongRequest,
					  WrongOwner,
					  WrongEpoch,
					  WrongFlowRevision,
					  WrongPinnedRevision,
					  WrongSlot})
				{
					(void)Wire(Invalid);
					F.Input().Lifecycles.push_back(Invalid);
				}

				F.Service.Update();
				Require(
					F.Service.Get_Snapshot().iPatternSequence == PendingOccurrence.iPatternSequence &&
						F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::REQUEST_PENDING,
					"stale, ambiguous, or foreign lifecycle changed the same-slot cursor");

				auto Terminal = PendingOccurrence;
				Terminal.eState = TerminalState;

				if (VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED == TerminalState)
				{
					Terminal.strReason = "harness abort after pending occurrence";
				}

				F.Input().Lifecycles.push_back(Terminal);
				F.Service.Update();

				const VALTAN_PATTERN_FLOW_STATE ExpectedState =
					VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED == TerminalState
						? VALTAN_PATTERN_FLOW_STATE::ABORTED
						: VALTAN_PATTERN_FLOW_STATE::STOPPED_HOLD;

				Require(
					F.Service.Get_Snapshot().eState == ExpectedState &&
						F.Service.Get_Snapshot().iPatternSequence == PendingOccurrence.iPatternSequence &&
						!F.Service.Has_PlaybackOwnership(),
					"terminal lifecycle did not reuse the last emitted PENDING cursor");
			}
		}
	}
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 등록된 시나리오 "request identity exhaustion never wraps"의 결과를 검증한다.
static void VerifyRequestIdentityExhaustion()
{
	Fixture F;
	F.Activate();
	F.Service.Harness_SetNextRequestSequence((numeric_limits<uint32_t>::max)());

	const auto Replacement = F.Send('b');
	F.Input().Results.push_back(Verdict(Replacement, 0u, VALTAN_PATTERN_FLOW_RESULT::REJECTED_CONFLICT));
	F.Service.Update();
	Require(
		!F.Service.Start(
			BOSS,
			F.Flow,
			string(64u, 'c'),
			F.Flow.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			F.Status) &&
			F.Service.Get_Snapshot().iRequestSequence == F.Current.iRequestSequence,
		"Flow start sequence wrapped into an old wire identity");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 이 단계에서 F.Flow.Slots의 기존 원소를 비운다.
static void VerifyMaximumSlotBoundary()
{
	Fixture F;
	F.Flow.Slots.clear();

	for (size_t Index = 0u; Index < MAX_VALTAN_PATTERN_FLOW_SLOTS + 1u; ++Index)
	{
		F.Flow.Slots.push_back({"flow.slot." + to_string(Index + 1u), "VALTAN_WHIRLWIND"});
	}

	const string Revision(64u, 'a');

	Require(
		!F.Service.Start(
			BOSS,
			F.Flow,
			Revision,
			F.Flow.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			F.Status) &&
			F.Input().SentStarts.empty() && !F.Service.Has_PendingStart() && !F.Service.Has_PlaybackOwnership(),
		"256-slot Flow escaped Client preflight or mutated service state");

	F.Flow.Slots.pop_back();
	Require(
		F.Service.Start(
			BOSS,
			F.Flow,
			Revision,
			F.Flow.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			F.Status) &&
			F.Input().SentStarts.size() == 1u &&
			F.Input().SentStarts.back().Slots.size() == MAX_VALTAN_PATTERN_FLOW_SLOTS &&
			F.Input().SentStarts.back().Slots.front().strSlotId == F.Flow.Slots.front().strSlotId &&
			F.Input().SentStarts.back().Slots.back().strSlotId == F.Flow.Slots.back().strSlotId &&
			F.Service.Has_PendingStart() && F.Service.Has_PlaybackOwnership(),
		"255-slot Flow did not preserve the exact ordered Client request");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 등록된 시나리오 "Pattern Sound S pins Flow and every slot occurrence"의 결과를 검증한다.
static void VerifyPatternSoundReceiptPinsFlowAndEverySlotOccurrence()
{
	Fixture Invalid;

	Require(
		!Invalid.Service.Start(
			BOSS,
			Invalid.Flow,
			string(64u, 'a'),
			Invalid.Flow.Slots.front().strSlotId,
			Invalid.ExpectedDefinitionRevision,
			VALTAN_PATTERN_SOUND_SOURCE_RECEIPT{},
			Invalid.Status) &&
			Invalid.Input().SentStarts.empty(),
		"Flow accepted a missing S receipt or sent before fail-closed validation");
	Fixture F;
	const auto SoundA = SoundReceipt('a');
	const auto SoundB = SoundReceipt('b');

	Require(
		F.Service.Start(
			BOSS,
			F.Flow,
			string(64u, 'a'),
			F.Flow.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			SoundA,
			F.Status),
		"Flow rejected a valid exact Pattern Sound receipt");
	F.Current = F.Input().SentStarts.back();
	Require(
		F.Service.Get_PendingStart().PinnedPatternSoundSourceReceipt == SoundA &&
			F.Service.Has_PatternSoundMutationBarrier(),
		"pending Flow Start did not pin S or expose its mutation barrier");
	F.Input().Results.push_back(Verdict(F.Current));
	F.Input().Lifecycles.push_back(Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 1u));
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().PinnedPatternSoundSourceReceipt == SoundA &&
			F.Service.Verify_PatternSoundSourceReceipt(SoundA, F.Status) &&
			!F.Service.Verify_PatternSoundSourceReceipt(SoundB, F.Status),
		"active Flow did not retain or verify its exact S receipt");

	auto SecondSlot = Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 2u);
	F.Input().Lifecycles.push_back(SecondSlot);
	F.Service.Update();
	Require(
		F.Service.Get_Snapshot().iCurrentSlotOrdinal == 2u &&
			F.Service.Get_Snapshot().PinnedPatternSoundSourceReceipt == SoundA,
		"Flow auto-next slot transition lost its pinned S receipt");
	Require(
		!F.Service.Start(
			BOSS,
			F.Flow,
			string(64u, 'b'),
			F.Flow.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			SoundB,
			F.Status),
		"active Flow accepted a replacement pinned to a foreign S receipt");

	Fixture Retry;

	Require(
		Retry.Service.Start(
			BOSS,
			Retry.Flow,
			string(64u, 'a'),
			Retry.Flow.Slots.front().strSlotId,
			Retry.ExpectedDefinitionRevision,
			SoundA,
			Retry.Status),
		"Flow retry fixture could not submit Start");
	Retry.Advance(5100u);
	Require(
		!Retry.Service.Retry_Start(SoundB, Retry.Status) && Retry.Service.Retry_Start(SoundA, Retry.Status),
		"unconfirmed Flow Start did not bind exact retry to S");
}
// 대표 호출 위치 · VerifyBattlePreviewSnapshotAndExactRetry (반환값을 preview에 저장)
// 호출자에게 돌려주는 결과는 preview이다.
static VALTAN_BATTLE_PREVIEW_WIRE Make_BattlePreview()
{
	VALTAN_BATTLE_PREVIEW_WIRE preview;
	preview.Windows = {
		{"window.preview.phase1",
		 "set.preview.phase1",
		 "rotation.preview.phase1",
		 1u,
		 160u,
		 130u,
		 {"VALTAN_WHIRLWIND", "VALTAN_FOUR_SLASH", "VALTAN_WHIRLWIND"}},
		{"window.preview.ghost", "set.preview.ghost", "rotation.preview.ghost", 3u, 40u, 0u, {"VALTAN_DASH_CHARGE"}}};
	preview.Mechanics = {{"mechanic.preview.130", "VALTAN_DASH_CHARGE", 130u, 1u}};

	return preview;
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Has_PendingStart()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyBattlePreviewSnapshotAndExactRetry()
{
	Fixture F;
	F.Flow.strFlowId = VALTAN_BATTLE_PATTERNS_FLOW_ID;
	VALTAN_BATTLE_PREVIEW_WIRE preview = Make_BattlePreview();
	const auto sound = SoundReceipt('c');

	Require(
		F.Service.Start(
			BOSS,
			F.Flow,
			string(64u, 'd'),
			F.Flow.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			sound,
			F.Status,
			preview),
		"Battle preview did not submit through the existing Start service");

	const auto request = F.Input().SentStarts.back();
	const auto bytes = Wire(request);

	Require(
		request.BattlePreview && request.BattlePreview->Windows.size() == 2u &&
			request.BattlePreview->Windows[0].PatternIds.size() == 3u &&
			request.BattlePreview->Windows[0].PatternIds[0] == request.BattlePreview->Windows[0].PatternIds[2] &&
			request.BattlePreview->Windows[1].iMinimumHealthBarExclusive == 0u,
		"Battle preview lost ordered repetitions or the ghost zero-HP boundary");

	//요청 이후 UI 편집이나 컨테이너 해제가 미확정 요청과 재시도의 byte identity를 바꾸면 안 된다.
	preview.Windows[0].PatternIds.clear();
	preview.Windows.clear();
	preview.Mechanics[0].iHealthBar = 1u;
	F.Flow.Slots.clear();
	Require(
		Wire(F.Service.Get_PendingStart().Request) == bytes &&
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::IDLE,
		"Battle pending payload aliases the mutable draft or committed before Server approval");
	F.Advance(5001u);

	const auto sentBeforeWrongSound = F.Input().SentStarts.size();

	Require(
		!F.Service.Retry_Start(SoundReceipt('b'), F.Status) && F.Input().SentStarts.size() == sentBeforeWrongSound &&
			F.Service.Retry_Start(sound, F.Status) && Wire(F.Input().SentStarts.back()) == bytes,
		"Battle retry changed the exact request or bypassed its pinned Sound receipt");

	auto foreign = Verdict(request);
	foreign.strFlowRevision = string(64u, 'e');
	F.Input().Results.push_back(foreign);
	F.Service.Update();
	Require(F.Service.Has_PendingStart(), "Foreign preview SHA accepted the pending request");
	F.Input().Results.push_back(Verdict(request));
	F.Input().Lifecycles.push_back(Event(request, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE));
	F.Service.Update();
	Require(
		!F.Service.Has_PendingStart() && F.Service.Get_Snapshot().strFlowRevision == request.strFlowRevision &&
			F.Service.Get_Snapshot().PinnedPatternSoundSourceReceipt == sound &&
			F.Service.Get_Snapshot().eState == VALTAN_PATTERN_FLOW_STATE::ACTIVE,
		"Exact Battle preview approval did not retain its request and Sound identity");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 !submit(invalid)가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyBattlePreviewFailuresPreserveAdmittedRun()
{
	Fixture F;
	F.Flow.strFlowId = VALTAN_BATTLE_PATTERNS_FLOW_ID;
	F.Activate();

	const auto oldRequest = F.Current.iRequestSequence;
	const auto oldCount = F.Input().SentStarts.size();
	const auto submit = [&](const VALTAN_BATTLE_PREVIEW_WIRE& preview)
	{
		return F.Service.Start(
			BOSS,
			F.Flow,
			string(64u, 'b'),
			F.Flow.Slots.front().strSlotId,
			F.ExpectedDefinitionRevision,
			SoundReceipt(),
			F.Status,
			preview);
	};
	auto invalid = Make_BattlePreview();
	invalid.Windows.clear();
	Require(
		!submit(invalid) && !F.Service.Has_PendingStart() && F.Input().SentStarts.size() == oldCount &&
			F.Service.Get_Snapshot().iRequestSequence == oldRequest,
		"Malformed Battle preview changed the admitted run or escaped shared codec preflight");
	invalid = Make_BattlePreview();
	invalid.Mechanics[0].iHealthBar = 0u;
	Require(!submit(invalid), "Zero-HP Battle mechanic escaped shared codec preflight");

	auto valid = Make_BattlePreview();
	F.Input().bSendSucceeds = false;
	Require(
		!submit(valid) && !F.Service.Has_PendingStart() && F.Service.Get_Snapshot().iRequestSequence == oldRequest,
		"Battle send failure replaced the admitted run");
	F.Input().bSendSucceeds = true;
	Require(submit(valid), "Valid Battle preview could not follow failed local attempts");

	const auto replacement = F.Input().SentStarts.back();

	Require(
		replacement.iRequestSequence == oldRequest + 1u,
		"Local validation/send failure consumed a new request identity");
	F.Input().Results.push_back(Verdict(replacement, 0u, VALTAN_PATTERN_FLOW_RESULT::REJECTED_INVALID_FLOW));
	F.Service.Update();
	Require(
		!F.Service.Has_PendingStart() && F.Service.Has_PlaybackOwnership() &&
			F.Service.Get_Snapshot().iRequestSequence == oldRequest,
		"Server preview rejection discarded the old admitted run");

	Fixture Linear;

	Require(
		!Linear.Service.Start(
			BOSS,
			Linear.Flow,
			string(64u, 'a'),
			Linear.Flow.Slots.front().strSlotId,
			Linear.ExpectedDefinitionRevision,
			Linear.Status,
			valid) &&
			Linear.Input().SentStarts.empty(),
		"Battle preview was attached to an unrelated linear Flow ID");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 F.Service.Get_Snapshot().iPatternSequence == 104u가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyBattleRotationCursor()
{
	Fixture F;
	F.Flow.strFlowId = VALTAN_BATTLE_PATTERNS_FLOW_ID;
	F.Activate();

	auto Send = [&](uint16_t slot, uint32_t sequence, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE state)
	{
		auto event = Event(F.Current, state, slot);
		event.iPatternSequence = sequence;
		(void)Wire(event);
		F.Input().Lifecycles.push_back(event);
		F.Service.Update();
	};

	Send(3u, 102u, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE);
	Send(1u, 103u, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE);
	Require(
		F.Service.Get_Snapshot().iCurrentSlotOrdinal == 1u && F.Service.Get_Snapshot().iPatternSequence == 103u,
		"Battle rotation could not return to an earlier saved inventory slot");
	Send(1u, 104u, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE);
	Require(F.Service.Get_Snapshot().iPatternSequence == 104u, "Battle same-slot repeat lost its new occurrence");
	Send(3u, 103u, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE);
	Require(F.Service.Get_Snapshot().iPatternSequence == 104u, "Battle accepted a stale occurrence");
	Send(3u, 105u, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD);
	Require(F.Service.Get_Snapshot().Is_InFlight(), "Battle terminal invented an unobserved cursor");
	Send(1u, 104u, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD);
	Require(!F.Service.Has_PlaybackOwnership(), "Battle terminal did not release its observed root cursor");
	Fixture Linear;
	Linear.Activate();

	auto later = Event(Linear.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 3u);
	Linear.Input().Lifecycles.push_back(later);
	Linear.Service.Update();

	auto back = Event(Linear.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 1u);
	back.iPatternSequence = later.iPatternSequence + 1u;
	Linear.Input().Lifecycles.push_back(back);
	Linear.Service.Update();
	Require(Linear.Service.Get_Snapshot().iCurrentSlotOrdinal == 3u, "Linear Flow accepted a backward slot");
}

// Run_ValtanPatternFlowServiceTests의 테스트 표에 등록한 콜백이다. 검사 조건 중 !F.Service.Has_PlaybackOwnership()가 참인지 확인해 이 경로의 회귀를 검출한다.
static void VerifyBattleFirstTerminalAndIdentity()
{
	for (const auto terminal :
		 {VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::STOPPED_HOLD, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ABORTED})
	{
		// 판단 1. 실행 종료 상태와 서버 판정이 도착하는 순서를 바꾼다. 먼저 도착한 메시지가 달라도 같은 전투 흐름의 최종 상태로 수렴해야 한다.
		for (bool verdictFirst : {false, true})
		{
			Fixture F;
			F.Flow.strFlowId = VALTAN_BATTLE_PATTERNS_FLOW_ID;
			F.Current = F.Send();

			if (verdictFirst)
			{
				F.Input().Results.push_back(Verdict(F.Current));
				F.Service.Update();
			}

			auto event = Event(F.Current, terminal);
			event.iPatternSequence = 1u;
			F.Input().Lifecycles.push_back(event);
			F.Service.Update();
			Require(
				!F.Service.Has_PlaybackOwnership() && !F.Service.Has_PendingStart(),
				"First terminal without an ACTIVE/PENDING left Battle request ownership locked");
			F.Input().Results.push_back(Verdict(F.Current));
			F.Service.Update();
			Require(!F.Service.Has_PlaybackOwnership(), "Late Start verdict resurrected terminal Battle playback");
		}
	}

	Fixture F;
	F.Flow.strFlowId = VALTAN_BATTLE_PATTERNS_FLOW_ID;
	F.Activate();

	auto event = Event(F.Current, VALTAN_PATTERN_FLOW_LIFECYCLE_STATE::ACTIVE, 3u);
	event.iPatternSequence = 105u;
	event.PinnedDefinitionRevision.Bytes[0] ^= 1u;
	F.Input().Lifecycles.push_back(event);
	F.Service.Update();
	Require(F.Service.Get_Snapshot().iPatternSequence == 101u, "Battle accepted another pinned revision");
	event.PinnedDefinitionRevision = F.ExpectedDefinitionRevision;
	++event.iRoomFlowEpoch;
	F.Input().Lifecycles.push_back(event);
	F.Service.Update();
	Require(F.Service.Get_Snapshot().iPatternSequence == 101u, "Battle accepted another flow epoch");
	--event.iRoomFlowEpoch;
	event.strCurrentSlotId = "foreign.slot";
	F.Input().Lifecycles.push_back(event);
	F.Service.Update();
	Require(F.Service.Get_Snapshot().iPatternSequence == 101u, "Battle accepted another stable slot ID");
}

NS_END
using namespace ValtanPatternFlowServiceTestsDetail;

// 호출 위치 · Main.cpp의 main (반환값을 FlowFailures에 저장)
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_ValtanPatternFlowServiceTests()
{
	const vector<pair<const char*, void (*)()>> Tests{
		{"Battle preview owns its draft snapshot and retries identical wire bytes",
		 VerifyBattlePreviewSnapshotAndExactRetry},
		{"Battle preview validation, transport and Server rejection preserve the admitted run",
		 VerifyBattlePreviewFailuresPreserveAdmittedRun},
		{"Battle HP rotation backward/repeated inventory slots preserve occurrence order", VerifyBattleRotationCursor},
		{"Battle first terminal and exact identity release request ownership", VerifyBattleFirstTerminalAndIdentity},
		{"saved sparse-slot order and transactional restart", VerifySavedOrderRestartCommit},
		{"rejected replacement preserves old lifecycle and stop", VerifyRejectedReplacementKeepsOldRunAndStop},
		{"local validation/send/Next-control failures preserve old run", VerifyLocalFailuresPreserveCurrentRun},
		{"lifecycle-first acceptance and exact old/new identity", VerifyLifecycleFirstAndExactIdentity},
		{"unconfirmed restart retries the exact saved request", VerifyUnconfirmedRestartRetry},
		{"initial unknown and long Server-admitted waits retain ownership", VerifyInitialUnknownAndLongServerWait},
		{"world/disconnect invalidates before queue drain", VerifyWorldChangeAndDisconnect},
		{"old terminal keeps its latest state during replacement", VerifyOldTerminalDuringReplacement},
		{"stop timeout retains identity and retired controls stay retired", VerifyStopTimeoutAndRetiredControl},
		{"all data-driven same-slot occurrences keep a correlated wrap-safe cursor",
		 VerifyDataDrivenSameSlotOccurrenceCursor},
		{"request identity exhaustion never wraps", VerifyRequestIdentityExhaustion},
		{"255-slot Client request succeeds and 256 is atomic", VerifyMaximumSlotBoundary},
		{"Pattern Sound S pins Flow and every slot occurrence",
		 VerifyPatternSoundReceiptPinsFlowAndEverySlotOccurrence}};
	int Failed = 0;

	for (const auto& [Name, Test] : Tests)
	{
		try
		{
			Test();
		}
		catch (const exception& Error)
		{
			++Failed;
			cerr << "FAIL Flow " << Name << ": " << Error.what() << '\n';
		}
	}

	cout << "ValtanPatternFlowServiceTests: " << Tests.size() - Failed << "/" << Tests.size() << " passed\n";

	return Failed;
}
