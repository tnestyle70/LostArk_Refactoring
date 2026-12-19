// 쿠크 서버 재생 명령을 제출하고 요청 식별자·월드 세대를 대조하며 승인·진행·종료와 흐름 재생 상태를 갱신한다.

#include "KoukuSaydonPatternTestService.h"
#include "Client_StdDefines.h"
#include "NetworkManager.h"
#include <Windows.h>

using namespace LostArk::Shared;

NS_BEGIN(Client)
// 호출 위치 · CKoukuSaydonPatternTestService::Submit
// 현재 월드·관문·보스와 revision으로 서버 test 요청의 대상을 구성한다.
LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE CKoukuSaydonPatternTestService::Make_Scope(
	const string_view placementId,
	const string_view archetypeId,
	const LostArk::Shared::GameplayDataRevision& revision,
	const uint32_t sourceRevision)
{
	LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE scope{};
	scope.eWorldId = LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA;
	scope.strEncounterId = ENCOUNTER_ID;
	scope.strBossPlacementId = placementId;
	scope.strBossArchetypeId = archetypeId;
	scope.ExpectedGameplayRevision = revision;
	scope.iExpectedSourceRevision = sourceRevision;

	return scope;
}

// 두 test 범위의 식별자를 대조해 같은 세대·대상에 대한 응답인지 확인한다.
bool CKoukuSaydonPatternTestService::Exact_Scope(
	const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE& left,
	const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_SCOPE& right)
{
	return left.eWorldId == right.eWorldId && left.strEncounterId == right.strEncounterId &&
		   left.strGateId == right.strGateId && left.strBossPlacementId == right.strBossPlacementId &&
		   left.strBossArchetypeId == right.strBossArchetypeId &&
		   left.ExpectedGameplayRevision == right.ExpectedGameplayRevision &&
		   left.iExpectedSourceRevision == right.iExpectedSourceRevision &&
		   left.DraftRowsRevision == right.DraftRowsRevision;
}

// 호출 위치 · CKoukuSaydonPatternTestService::Apply_Result
// 서버가 보낸 패턴 재생 거부 이유를 도구에 표시할 문구로 해석한다.
string CKoukuSaydonPatternTestService::Describe_Rejection(const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_RESULT result)
{
	using LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_RESULT;

	switch (result)
	{
	case KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_RELEASE_BUILD:
		return "The Server rejected a playback option unavailable in this build.";
	case KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_SCOPE_MISMATCH:
		return "The Server room does not match the KoukuSaydon arena boss scope.";
	case KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_NO_BOSS:
		return "The target KoukuSaydon boss placement is not spawned; raise it from the F1 gate button first.";
	case KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_BOSS_DEAD:
		return "The KoukuSaydon boss is dead; re-enter the Arena before replaying.";
	case KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_BUSY:
		return "Another KoukuSaydon Server test already owns playback.";
	case KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_UNKNOWN_PATTERN:
		return "The Server Product does not contain this stable pattern ID.";
	case KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_NO_PRODUCT_SEQUENCE:
		return "The Server Product contains no admitted Play All sequence.";
	case KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_UNSUPPORTED_PATTERN:
		return "The selected Product pattern contains a stage family this Server does not support.";
	case KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_REVISION_MISMATCH:
		return "Saved Product and the Server-active gameplay revision differ; republish and restart the Server.";
	case KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_SOURCE_REVISION_MISMATCH:
		return "The Server could not admit the requested saved Product. Finish Publish All Patterns on the Server host, then retry Complete Play.";
	case KOUKUSAYDON_PATTERN_TEST_RESULT::REJECTED_STALE_REQUEST:
		return "The Server rejected a stale or reused test request identity.";
	case KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED:
	case KOUKUSAYDON_PATTERN_TEST_RESULT::DUPLICATE_IGNORED:
	case KOUKUSAYDON_PATTERN_TEST_RESULT::END:
	default:
		return "The Server returned an unexpected KoukuSaydon test verdict.";
	}
}

// 처음 호출될 때 생성한 함수 지역 CKoukuSaydonPatternTestService 인스턴스를 이후 호출에서도 같은 참조로 돌려준다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_Toolbar(KoukuSaydonActionWorkbench.cpp)
CKoukuSaydonPatternTestService& CKoukuSaydonPatternTestService::Get()
{
	static CKoukuSaydonPatternTestService instance;

	return instance;
}

NS_END

// 직접 호출 · CKoukuCompletePlayPanel::Render(KoukuCompletePlayPanel.cpp)
// state의 KOUKU_SAYDON_PATTERN_TEST_STATE::IDLE 분기는 "IDLE"로 대응한다. 별도 분기가 없는 값은 "INVALID"를 반환한다.
const char* Client::Describe_KoukuSaydonPatternTestState(const KOUKU_SAYDON_PATTERN_TEST_STATE state) noexcept
{
	// 판단 1. state의 각 값에 대응하는 문자열을 여기서 선택한다. KOUKU_SAYDON_PATTERN_TEST_STATE::IDLE에는 "IDLE"이 대응한다.
	switch (state)
	{
	case KOUKU_SAYDON_PATTERN_TEST_STATE::IDLE:
		return "IDLE";
	case KOUKU_SAYDON_PATTERN_TEST_STATE::REQUEST_PENDING:
		return "REQUEST_PENDING";
	case KOUKU_SAYDON_PATTERN_TEST_STATE::QUEUED:
		return "QUEUED";
	case KOUKU_SAYDON_PATTERN_TEST_STATE::ACTIVE:
		return "ACTIVE";
	case KOUKU_SAYDON_PATTERN_TEST_STATE::COMPLETED:
		return "COMPLETED";
	case KOUKU_SAYDON_PATTERN_TEST_STATE::REJECTED:
		return "REJECTED";
	case KOUKU_SAYDON_PATTERN_TEST_STATE::ABORTED:
		return "ABORTED";
	case KOUKU_SAYDON_PATTERN_TEST_STATE::END:
	default:
		return "INVALID";
	}
}

NS_BEGIN(Client)
// 실행 중인 패턴 흐름을 취소한 뒤 선택한 쿠크 패턴의 서버 오디션을 요청한다.
bool CKoukuSaydonPatternTestService::Play_Selected(
	const string_view patternId,
	const LostArk::Shared::GameplayDataRevision& expectedGameplayRevision,
	const uint32_t expectedSourceRevision,
	string& outStatus)
{
	if (m_FlowSnapshot.bActive)
	{
		Cancel_Flow("Pattern Flow cancelled by another playback request.");
	}

	return Submit(
		LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED,
		patternId,
		expectedGameplayRevision,
		expectedSourceRevision,
		outStatus);
}

// 메모리에서 투영한 초안 행이 비어 있으면 거부한다. 행이 있으면 해당 목록과 원본 리비전으로 선택 패턴 재생을 요청한다.
bool CKoukuSaydonPatternTestService::Play_DraftSelected(
	const string_view patternId,
	const LostArk::Shared::GameplayDataRevision& revision,
	const uint32_t sourceRevision,
	const string_view rows,
	string& status)
{
	// 판단 1. 메모리 초안에서 재생할 행이 있는지 먼저 확인한다. 빈 선택 때문에 기존 Pattern Flow를 취소하지
	// 않도록 취소와 새 요청 제출은 그 뒤에 수행한다.
	if (rows.empty())
	{
		status = "The projected memory draft is empty.";
		return false;
	}

	if (m_FlowSnapshot.bActive)
	{
		Cancel_Flow("Pattern Flow cancelled by memory draft playback.");
	}

	return Submit(
		LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED,
		patternId,
		revision,
		sourceRevision,
		status,
		{},
		{},
		0u,
		rows);
}

bool CKoukuSaydonPatternTestService::Play_DraftBundle(
	const string_view bundleId,
	const string_view gateId,
	const LostArk::Shared::GameplayDataRevision& revision,
	const uint32_t sourceRevision,
	const string_view rows,
	string& status)
{
	// 판단 1. 전달받은 메모리 초안 행으로 관문·번들 오디션을 요청한다. 빈 목록은 제출하지 않는다.
	if (rows.empty())
	{
		status = "The projected memory draft is empty.";
		return false;
	}

	if (m_FlowSnapshot.bActive)
	{
		Cancel_Flow("Pattern Flow cancelled by memory draft playback.");
	}

	return Submit(
		LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_BUNDLE,
		{},
		revision,
		sourceRevision,
		status,
		bundleId,
		gateId,
		0u,
		rows);
}

// 진행 중인 흐름을 취소하고 expectedGameplayRevision으로 전체 재생을 요청한다. 같은 이름의 보스 도구 메서드는 별도 함수이며 이 서비스 오버로드의 직접 호출은 확인되지 않았다.
bool CKoukuSaydonPatternTestService::Play_All(
	const LostArk::Shared::GameplayDataRevision& expectedGameplayRevision,
	const uint32_t expectedSourceRevision,
	string& outStatus)
{
	if (m_FlowSnapshot.bActive)
	{
		Cancel_Flow("Pattern Flow cancelled by another playback request.");
	}

	return Submit(
		LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_ALL,
		{},
		expectedGameplayRevision,
		expectedSourceRevision,
		outStatus);
}

// 활성 패턴 흐름을 취소한 뒤 관문 ID와 번들 ID로 지정한 묶음 오디션을 요청한다.
bool CKoukuSaydonPatternTestService::Play_Bundle(
	const string_view bundleId,
	const string_view gateId,
	const LostArk::Shared::GameplayDataRevision& revision,
	const uint32_t sourceRevision,
	string& status)
{
	if (m_FlowSnapshot.bActive)
	{
		Cancel_Flow("Pattern Flow cancelled by another playback request.");
	}

	return Submit(
		LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_BUNDLE,
		{},
		revision,
		sourceRevision,
		status,
		bundleId,
		gateId);
}

// 현재 실행·대기 상태를 갱신한 뒤 진행 중인 요청과 겹치지 않는 경우에만 흐름의 첫 항목을 제출한다.
// 직접 호출 위치 · CKoukuSaydonBossTool::Play_LoadedFlow(KoukuSaydonBossTool.cpp).
bool CKoukuSaydonPatternTestService::Play_Flow(
	const string_view gateId,
	const vector<KOUKU_SAYDON_PATTERN_FLOW_ENTRY>& entries,
	const LostArk::Shared::GameplayDataRevision& revision,
	const uint32_t sourceRevision,
	string& status,
	const string_view loopStartEntryId)
{
	Update();

	if (m_FlowSnapshot.bActive || m_Snapshot.Is_InFlight() || m_bTargetTransitionPending)
	{
		status = "Finish or stop the active playback and gate transition before starting Pattern Flow.";
		return false;
	}

	if ((gateId != "GATE1" && gateId != "GATE2" && gateId != "GATE3" && gateId != "BINGO") || entries.empty() ||
		entries.size() > 256u || !revision.Is_Valid() || sourceRevision == 0u)
	{
		status = "Pattern Flow needs a saved Gate, bounded non-empty order and exact Product revision.";
		return false;
	}

	set<string> ids;

	for (const auto& entry : entries)
	{
		// 판단 1. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (entry.strEntryId.empty() || !ids.insert(entry.strEntryId).second ||
			entry.strPatternId.empty() == entry.strBundleId.empty() || entry.strBossPlacementId.empty() ||
			entry.strBossArchetypeId.empty() || entry.iWaitAfterMs > 600000u)
		{
			status = "Pattern Flow entry has an invalid execution identity or wait.";
			return false;
		}
	}

	if (!loopStartEntryId.empty() && !ids.contains(string(loopStartEntryId)))
	{
		status = "Pattern Flow loop start must reference one of its saved entries.";
		return false;
	}

	m_strFlowLoopStartEntryId = loopStartEntryId;
	m_FlowSnapshot = {};
	m_FlowSnapshot.bActive = true;
	m_FlowSnapshot.strGateId = gateId;
	m_FlowSnapshot.iEntryCount = entries.size();
	m_FlowEntries = entries;
	m_FlowRevision = revision;
	m_iFlowSourceRevision = sourceRevision;
	m_iFlowWorldGeneration = CNetworkManager::Get().Get_WorldInboundGeneration();
	m_bFlowEntryCompleted = false;
	m_bStopWhenAdmitted = false;

	return Submit_FlowEntry(status);
}

// 호출 위치 · CKoukuSaydonPatternTestService::Update
// 현재 요청 범위에 대해 서버로 재생 중지 명령을 보낸다.
bool CKoukuSaydonPatternTestService::Stop(string& status)
{
	const bool flow = m_FlowSnapshot.bActive;

	if (flow)
	{
		Cancel_Flow("Pattern Flow stopped; remaining entries were cancelled.");
	}

	const auto snapshot = m_Snapshot;

	if (flow && !snapshot.Is_InFlight() && !snapshot.Can_Stop())
	{
		status = m_FlowSnapshot.strStatus;
		return true;
	}

	// 판단 1. 시작을 제출한 직후에는 중지할 서버 실행 번호가 아직 없다.
	// 중지 의사만 기억했다가 그 요청의 승인 번호를 받은 뒤 해당 실행에 STOP을 보낸다.
	if (snapshot.Is_InFlight() && !snapshot.iRoomTestEpoch)
	{
		m_bStopWhenAdmitted = true;
		status = m_Snapshot.strStatus =
			"Stop requested; waiting for the exact Server admission before stopping its run.";
		return true;
	}

	if (!snapshot.Can_Stop())
	{
		status = "No admitted Server run or retained projectiles to stop.";
		return false;
	}

	return Submit(
		LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION::STOP,
		{},
		snapshot.ExpectedGameplayRevision,
		snapshot.iExpectedSourceRevision,
		status,
		snapshot.strBundleId,
		snapshot.strGateId,
		snapshot.iRoomTestEpoch);
}

bool CKoukuSaydonPatternTestService::Restart_Bundle(string& status)
{
	// 판단 1. 같은 번들을 다시 실행하는 요청을 현재 대상과 실행 상태에 맞춰 준비한다.
	if (m_FlowSnapshot.bActive)
	{
		Cancel_Flow("Pattern Flow cancelled by bundle restart.");
	}

	const auto snapshot = m_Snapshot;

	if (!snapshot.Is_InFlight() || snapshot.strBundleId.empty() || !snapshot.iRoomTestEpoch)
	{
		status = "Select an active bundle run to restart.";
		return false;
	}

	return Submit(
		LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION::RESTART_BUNDLE,
		{},
		snapshot.ExpectedGameplayRevision,
		snapshot.iExpectedSourceRevision,
		status,
		snapshot.strBundleId,
		snapshot.strGateId,
		snapshot.iRoomTestEpoch);
}

// 수신된 test 응답·생명주기를 현재 요청과 대조해 도구 상태를 갱신한다.
void CKoukuSaydonPatternTestService::Update()
{
	CNetworkManager& network = CNetworkManager::Get();

	// 판단 1. 쿠크 테스트는 서버의 접수와 종료가 서로 다른 시점에 온다. 대기 상태가 만료됐는지 확인하고, 접수 전
	// 들어온 중지 요청은 서버가 실행 회차를 알려 준 뒤 처리한다.
	if (m_Snapshot.Is_InFlight() &&
		(!network.Is_Connected() || m_Snapshot.iWorldInboundGeneration != network.Get_WorldInboundGeneration()))
	{
		Set_Terminal(
			KOUKU_SAYDON_PATTERN_TEST_STATE::ABORTED,
			"KoukuSaydon Server Play aborted because the connected world session changed.");
	}

	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT result{};

	while (network.Try_Consume_KoukuSaydonPatternTestResult(result))
	{
		Apply_Result(result);
	}

	S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE lifecycle{};

	while (network.Try_Consume_KoukuSaydonPatternTestLifecycle(lifecycle))
	{
		Apply_Lifecycle(lifecycle);
	}

	const uint64_t now = Now_Milliseconds();
	const uint64_t timeout = KOUKU_SAYDON_PATTERN_TEST_STATE::REQUEST_PENDING == m_Snapshot.eState
								 ? VERDICT_TIMEOUT_MILLISECONDS
								 : QUEUED_START_TIMEOUT_MILLISECONDS;

	if (m_Snapshot.Is_InFlight() && now >= m_iStateStartedAtMilliseconds &&
		now - m_iStateStartedAtMilliseconds > timeout && KOUKU_SAYDON_PATTERN_TEST_STATE::ACTIVE != m_Snapshot.eState)
	{
		// A blocked main pump or a bounded receive batch may delay an already
		// accepted run. Keep its exact identity until the Server resolves it.
		m_Snapshot.strStatus =
			m_bStopWhenAdmitted
				? "Stop requested; still waiting for the exact Server admission before stopping its run."
				: "KoukuSaydon Server Play response is delayed; still waiting for this request's exact Server lifecycle.";
	}

	if (m_bStopWhenAdmitted && !m_bSubmittingFlowEntry)
	{
		if (m_Snapshot.Can_Stop() && m_Snapshot.iRoomTestEpoch != 0u)
		{
			m_bStopWhenAdmitted = false;
			string status;

			Stop(status);
		}
		else if (!m_Snapshot.Is_InFlight())
		{
			m_bStopWhenAdmitted = false;
		}
	}

	Update_Flow();
}

// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Sync_ActiveLevel
// 이전 test의 실행·대기 상태를 비워 다음 요청이 새로 시작하도록 한다.
void CKoukuSaydonPatternTestService::Reset(const string_view reason)
{
	m_Snapshot = {};
	m_RequestScope = {};
	m_bControlRequest = false;
	m_bRunHasStarted = false;
	Cancel_Flow({});
	m_FlowSnapshot = {};
	m_bStopWhenAdmitted = false;
	m_bTargetTransitionPending = false;
	Set_TargetBoss({}, {});

	if (!reason.empty())
	{
		m_Snapshot.strStatus = reason;
	}

	m_iStateStartedAtMilliseconds = 0u;
}

// 호출 위치 · CKoukuSaydonPatternTestService::Submit_FlowEntry
// 후속 요청에 사용할 보스 배치·원형 등의 대상을 저장한다.
void CKoukuSaydonPatternTestService::Set_TargetBoss(const string_view placementId, const string_view archetypeId)
{
	if (placementId.empty() || archetypeId.empty())
	{
		m_strTargetBossPlacementId = BOSS_PLACEMENT_ID;
		m_strTargetBossArchetypeId = BOSS_ARCHETYPE_ID;
		return;
	}

	m_strTargetBossPlacementId = string(placementId);
	m_strTargetBossArchetypeId = string(archetypeId);
}

// 호출 위치 · CKoukuSaydonPatternTestService::Play_Selected
// 선택한 test 작업과 범위·요청 순번을 명령에 담아 서버 명령 경계에 제출한다.
bool CKoukuSaydonPatternTestService::Submit(
	const LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION operation,
	const string_view patternId,
	const LostArk::Shared::GameplayDataRevision& expectedGameplayRevision,
	const uint32_t expectedSourceRevision,
	string& outStatus,
	const string_view bundleId,
	const string_view gateId,
	const uint32_t expectedEpoch,
	const string_view draftRows)
{
	Update();

	const bool control = operation == KOUKUSAYDON_PATTERN_TEST_OPERATION::STOP ||
						 operation == KOUKUSAYDON_PATTERN_TEST_OPERATION::RESTART_BUNDLE;
	const bool bundleStart = operation == KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_BUNDLE ||
							 operation == KOUKUSAYDON_PATTERN_TEST_OPERATION::RESTART_BUNDLE;

	if (m_bTargetTransitionPending && !control)
	{
		outStatus = "Wait for the Server to confirm the gate transition before starting playback.";
		return false;
	}

	if (operation >= KOUKUSAYDON_PATTERN_TEST_OPERATION::END ||
		((operation == KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED) != !patternId.empty()) ||
		(bundleStart && (bundleId.empty() || gateId.empty())) || (control && expectedEpoch == 0))
	{
		outStatus = "Invalid test execution identity.";
		return false;
	}

	if (!expectedGameplayRevision.Is_Valid())
	{
		outStatus = "Server Play requires the exact Server-active gameplay revision.";
		return false;
	}

	if (0u == expectedSourceRevision)
	{
		outStatus = "Server Play requires the exact saved Product source revision.";
		return false;
	}

	if (m_Snapshot.Is_InFlight() && !control)
	{
		outStatus = "A KoukuSaydon Server test already owns playback.";
		return false;
	}

	CNetworkManager& network = CNetworkManager::Get();

	if (!network.Is_Connected())
	{
		outStatus = "Start and connect the Server first.";
		return false;
	}

	if (0u == m_iNextRequestSequence)
	{
		outStatus = "KoukuSaydon test request identities are exhausted; restart the Client session.";
		return false;
	}

	C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST request{};
	request.iRequestSequence = m_iNextRequestSequence;
	request.eOperation = operation;
	request.Scope = Make_Scope(
		m_strTargetBossPlacementId,
		m_strTargetBossArchetypeId,
		expectedGameplayRevision,
		expectedSourceRevision);
	request.strPatternId = patternId;

	if (!control && !m_bSubmittingFlowEntry && operation == KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED)
	{
		request.iMarioTestStartStage = m_iMarioTestStartStage;
		request.iMarioTestSeed = m_iMarioTestSeed;
	}

	request.strBundleId = bundleId;
	request.iExpectedRunEpoch = expectedEpoch;
	request.Scope.strGateId = gateId;

	// 판단 1. 중지와 번들 재시작은 이미 승인된 실행을 조작한다.
	// 도구에서 다른 관문을 골랐더라도 처음 제출한 요청의 범위와 대상 실행 번호를 사용한다.
	if (control)
	{
		request.Scope = m_RequestScope;
	}

	if (draftRows.empty() ? !network.Send_KoukuSaydonPatternTest(request)
						  : !network.Send_KoukuSaydonPatternTestDraft(request, draftRows))
	{
		outStatus = "Could not send KoukuSaydon Server Play.";
		return false;
	}

	// An accepted standalone submission replaces any previous Flow result.
	// Keep that result on send failure and while controlling the same run.
	if (!control && !m_bSubmittingFlowEntry)
	{
		m_FlowSnapshot = {};
	}

	// A test override belongs to this explicit request, never to subsequent Flow entries.
	if (request.iMarioTestStartStage)
	{
		Set_MarioTest(0u, 0u);
	}

	m_ControlPreviousSnapshot = m_Snapshot;
	m_bControlRequest = control;
	m_RequestScope = request.Scope;
	Advance_RequestSequence();

	if (!control)
	{
		m_bRunHasStarted = false;
	}

	m_Snapshot = {};
	m_Snapshot.strBundleId = bundleId;
	m_Snapshot.strGateId = request.Scope.strGateId;
	m_Snapshot.iExpectedRunEpoch = expectedEpoch;
	m_Snapshot.eState = KOUKU_SAYDON_PATTERN_TEST_STATE::REQUEST_PENDING;
	m_Snapshot.eOperation = operation;
	m_Snapshot.iRequestSequence = request.iRequestSequence;
	m_Snapshot.iWorldInboundGeneration = network.Get_WorldInboundGeneration();
	m_Snapshot.ExpectedGameplayRevision = expectedGameplayRevision;
	m_Snapshot.iExpectedSourceRevision = expectedSourceRevision;
	m_Snapshot.DraftRowsRevision = request.Scope.DraftRowsRevision;
	m_Snapshot.strRequestedPatternId = patternId;
	m_Snapshot.strStatus =
		KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_ALL == operation
			? "Waiting for the Server to admit the saved Play All order."
			: "Waiting for the Server to admit " + string(bundleId.empty() ? patternId : bundleId) + ".";
	m_iStateStartedAtMilliseconds = Now_Milliseconds();
	outStatus = m_Snapshot.strStatus;

	return true;
}

// 요청과 일치하는 서버 응답의 승인·거부 결과를 재생 상태에 반영한다.
void CKoukuSaydonPatternTestService::Apply_Result(
	const LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT& result)
{
	if (!m_Snapshot.Is_InFlight() || result.iRequestSequence != m_Snapshot.iRequestSequence ||
		result.eOperation != m_Snapshot.eOperation ||
		result.strRequestedPatternId != m_Snapshot.strRequestedPatternId ||
		result.strBundleId != m_Snapshot.strBundleId || result.iExpectedRunEpoch != m_Snapshot.iExpectedRunEpoch ||
		!Exact_Scope(result.Scope, m_RequestScope))
	{
		return;
	}

	if (KOUKUSAYDON_PATTERN_TEST_RESULT::QUEUED != result.eResult &&
		KOUKUSAYDON_PATTERN_TEST_RESULT::DUPLICATE_IGNORED != result.eResult &&
		KOUKUSAYDON_PATTERN_TEST_RESULT::STOPPED != result.eResult)
	{
		if (m_bControlRequest)
		{
			m_Snapshot = m_ControlPreviousSnapshot;
			m_Snapshot.strStatus = "Run control rejected: " + result.strReason;
			m_bControlRequest = false;
			return;
		}

		Set_Terminal(
			KOUKU_SAYDON_PATTERN_TEST_STATE::REJECTED,
			result.strReason.empty() ? Describe_Rejection(result.eResult) : result.strReason);
		return;
	}

	if (!result.PinnedGameplayRevision.Is_Valid() ||
		result.PinnedGameplayRevision != m_Snapshot.ExpectedGameplayRevision || 0u == result.iPinnedSourceRevision ||
		result.iPinnedSourceRevision != m_Snapshot.iExpectedSourceRevision ||
		INVALID_NET_ENTITY_ID == result.iBossNetEntityId || 0u == result.iRoomTestEpoch)
	{
		Set_Terminal(
			KOUKU_SAYDON_PATTERN_TEST_STATE::ABORTED,
			"The Server test receipt did not preserve the exact boss, gameplay, and Product source revision tuple.");
		return;
	}

	m_bControlRequest = false;
	m_Snapshot.iCommonStartTick = result.iCommonStartTick;

	// 판단 1. KOUKUSAYDON_PATTERN_TEST_RESULT::STOPPED 상태에 들어온 경우의 동작은 Set_Terminal 호출로 처리한다.
	if (result.eResult == KOUKUSAYDON_PATTERN_TEST_RESULT::STOPPED)
	{
		Set_Terminal(KOUKU_SAYDON_PATTERN_TEST_STATE::COMPLETED, "Server playback stopped.");
		return;
	}

	m_Snapshot.eState = KOUKU_SAYDON_PATTERN_TEST_STATE::QUEUED;
	m_Snapshot.iRoomTestEpoch = result.iRoomTestEpoch;
	m_Snapshot.iBossNetEntityId = result.iBossNetEntityId;
	m_Snapshot.iPatternSequence = result.iPatternSequence;
	m_Snapshot.iStageIndex = result.iStageIndex;
	m_Snapshot.PinnedGameplayRevision = result.PinnedGameplayRevision;
	m_Snapshot.iPinnedSourceRevision = result.iPinnedSourceRevision;
	m_Snapshot.strStatus = KOUKUSAYDON_PATTERN_TEST_RESULT::DUPLICATE_IGNORED == result.eResult
							   ? "The Server recognized the existing test request; waiting for its lifecycle."
							   : "The Server queued the KoukuSaydon test.";
	m_iStateStartedAtMilliseconds = Now_Milliseconds();
}

// 서버가 복제한 실행 단계와 식별자가 현재 재생에 속하는지 확인한 뒤 생명주기를 반영한다.
void CKoukuSaydonPatternTestService::Apply_Lifecycle(
	const LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE& lifecycle)
{
	// 예외 1. 실행 중인 요청의 번호·작업·범위·묶음이 같아야 한다. 이미 알려진 방 실행 회차와 단일 보스 엔티티도 다른
	// 실행의 패킷을 가르는 기준이다.
	// 예외 2. 고정한 게임플레이 리비전과 원본 리비전이 요청 시점과 일치해야 한다. 먼저 어긋난 조건에서 반환해 현재 스냅샷을
	// 바꾸지 않는다.
	if (!m_Snapshot.Is_InFlight() || lifecycle.iRequestSequence != m_Snapshot.iRequestSequence ||
		lifecycle.eOperation != m_Snapshot.eOperation || !Exact_Scope(lifecycle.Scope, m_RequestScope) ||
		lifecycle.strBundleId != m_Snapshot.strBundleId ||
		(0u != m_Snapshot.iRoomTestEpoch && lifecycle.iRoomTestEpoch != m_Snapshot.iRoomTestEpoch) ||
		(m_Snapshot.strBundleId.empty() && INVALID_NET_ENTITY_ID != m_Snapshot.iBossNetEntityId &&
		 lifecycle.iBossNetEntityId != m_Snapshot.iBossNetEntityId) ||
		!lifecycle.PinnedGameplayRevision.Is_Valid() ||
		lifecycle.PinnedGameplayRevision != m_Snapshot.ExpectedGameplayRevision ||
		0u == lifecycle.iPinnedSourceRevision || lifecycle.iPinnedSourceRevision != m_Snapshot.iExpectedSourceRevision)
	{
		return;
	}

	m_Snapshot.iCommonStartTick = lifecycle.iCommonStartTick;

	if (!lifecycle.strMemberId.empty())
	{
		auto it = std::find_if(
			m_Snapshot.Members.begin(),
			m_Snapshot.Members.end(),
			[&](const auto& member)
			{
				return member.strMemberId == lifecycle.strMemberId;
			});

		// 판단 1. m_Snapshot.Members의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 m_Snapshot.Members에 결과를 추가한다.
		if (it == m_Snapshot.Members.end())
		{
			m_Snapshot.Members.emplace_back();
			it = std::prev(m_Snapshot.Members.end());
		}

		it->strMemberId = lifecycle.strMemberId;
		it->iBossNetEntityId = lifecycle.iBossNetEntityId;
		it->strPatternId = lifecycle.strPatternId;
		it->iPatternSequence = lifecycle.iPatternSequence;
		it->eState = lifecycle.eState;
	}

	m_Snapshot.iRoomTestEpoch = lifecycle.iRoomTestEpoch;
	m_Snapshot.iBossNetEntityId = lifecycle.iBossNetEntityId;
	m_Snapshot.iPatternSequence = lifecycle.iPatternSequence;
	m_Snapshot.iStageIndex = lifecycle.iStageIndex;
	m_Snapshot.PinnedGameplayRevision = lifecycle.PinnedGameplayRevision;
	m_Snapshot.iPinnedSourceRevision = lifecycle.iPinnedSourceRevision;

	switch (lifecycle.eState)
	{
	case KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PENDING:
		if (!m_Snapshot.strBundleId.empty())
		{
			m_Snapshot.eState = KOUKU_SAYDON_PATTERN_TEST_STATE::ACTIVE;
			m_Snapshot.strStatus = "The admitted bundle clock is running; this child is scheduled to start.";
			break;
		}
		m_Snapshot.eState = KOUKU_SAYDON_PATTERN_TEST_STATE::QUEUED;
		m_Snapshot.strLivePatternId.clear();
		m_Snapshot.strStatus = "The Server accepted the test and is waiting to start.";
		m_iStateStartedAtMilliseconds = Now_Milliseconds();
		break;
	case KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ACTIVE:
		if (lifecycle.strPatternId.empty() ||
			(KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED == m_Snapshot.eOperation &&
			 lifecycle.strPatternId != m_Snapshot.strRequestedPatternId && !m_bRunHasStarted))
		{
			Set_Terminal(
				KOUKU_SAYDON_PATTERN_TEST_STATE::ABORTED,
				"The Server ACTIVE lifecycle named a different pattern identity.");
			break;
		}
		m_bRunHasStarted = true;
		m_Snapshot.eState = KOUKU_SAYDON_PATTERN_TEST_STATE::ACTIVE;
		m_Snapshot.strLivePatternId = lifecycle.strPatternId;
		m_Snapshot.strStatus =
			"[Live] " + lifecycle.strPatternId + " / stage " + std::to_string(lifecycle.iStageIndex + 1u) + ".";
		m_iStateStartedAtMilliseconds = Now_Milliseconds();
		break;
	case KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::PATTERN_COMPLETED:
		if (!m_Snapshot.strBundleId.empty())
		{
			m_Snapshot.eState = KOUKU_SAYDON_PATTERN_TEST_STATE::ACTIVE;
			m_Snapshot.strStatus = "Child completed; waiting for the remaining bundle members.";
			break;
		}
		// A selected pattern may own Server follow-ups. PATTERN_COMPLETED is
		// never the whole-run terminal event, including while Stop is pending.
		m_Snapshot.strLivePatternId.clear();
		m_Snapshot.eState = KOUKU_SAYDON_PATTERN_TEST_STATE::QUEUED;
		m_Snapshot.strStatus = "Server pattern completed: " + lifecycle.strPatternId + ".";
		m_iStateStartedAtMilliseconds = Now_Milliseconds();
		break;
	case KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::COMPLETED:
		if (!lifecycle.strMemberId.empty())
		{
			break;
		}
		Set_Terminal(KOUKU_SAYDON_PATTERN_TEST_STATE::COMPLETED, "KoukuSaydon Server Play completed.");
		break;
	case KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::ABORTED:
		Set_Terminal(
			KOUKU_SAYDON_PATTERN_TEST_STATE::ABORTED,
			lifecycle.strReason.empty() ? "The Server aborted KoukuSaydon playback." : lifecycle.strReason);
		break;
	case KOUKUSAYDON_PATTERN_TEST_LIFECYCLE_STATE::END:
	default:
		Set_Terminal(
			KOUKU_SAYDON_PATTERN_TEST_STATE::ABORTED,
			"The Server returned an invalid KoukuSaydon lifecycle state.");
		break;
	}
}

// 호출 위치 · CKoukuSaydonPatternTestService::Update
// 현재 test을 종결 상태로 전환하고 최종 사유를 보관한다.
void CKoukuSaydonPatternTestService::Set_Terminal(const KOUKU_SAYDON_PATTERN_TEST_STATE state, string status)
{
	m_Snapshot.eState = state;
	m_Snapshot.strLivePatternId.clear();
	m_Snapshot.strStatus = std::move(status);
	m_iStateStartedAtMilliseconds = Now_Milliseconds();
}

// 다음 명령을 응답과 구분할 요청 순번을 발급한다.
void CKoukuSaydonPatternTestService::Advance_RequestSequence()
{
	m_iNextRequestSequence =
		(numeric_limits<uint32_t>::max)() == m_iNextRequestSequence ? 0u : m_iNextRequestSequence + 1u;
}

// 흐름 커서가 가리키는 항목을 현재 스냅샷에 기록하고 해당 보스에 대한 재생 요청을 제출한다.
bool CKoukuSaydonPatternTestService::Submit_FlowEntry(string& status)
{
	const auto& entry = m_FlowEntries[m_FlowSnapshot.iEntryIndex];

	m_FlowSnapshot.strEntryId = entry.strEntryId;
	Set_TargetBoss(entry.strBossPlacementId, entry.strBossArchetypeId);
	m_bSubmittingFlowEntry = true;

	const bool submitted = Submit(
		entry.strBundleId.empty() ? LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_SELECTED
								  : LostArk::Shared::KOUKUSAYDON_PATTERN_TEST_OPERATION::PLAY_BUNDLE,
		entry.strPatternId,
		m_FlowRevision,
		m_iFlowSourceRevision,
		status,
		entry.strBundleId,
		m_FlowSnapshot.strGateId);

	m_bSubmittingFlowEntry = false;

	if (!submitted)
	{
		Cancel_Flow("Pattern Flow stopped: " + status);
		return false;
	}

	// 판단 1. 제출에 성공한 항목의 요청 번호를 보관한다.
	// 다음 갱신에서 이 번호로 서버 상태를 대조해야 다른 패턴의 완료 알림으로 흐름이 넘어가지 않는다.
	m_iFlowRequestSequence = m_Snapshot.iRequestSequence;
	m_bFlowEntryCompleted = false;
	m_FlowSnapshot.strStatus = "Pattern Flow " + std::to_string(m_FlowSnapshot.iEntryIndex + 1u) + "/" +
							   std::to_string(m_FlowSnapshot.iEntryCount) + ": " + status;
	status = m_FlowSnapshot.strStatus;

	return true;
}

// 현재 흐름 항목의 서버 결과와 생명주기를 확인해 다음 항목으로 진행할지 결정한다.
void CKoukuSaydonPatternTestService::Update_Flow()
{
	if (!m_FlowSnapshot.bActive || m_bSubmittingFlowEntry)
	{
		return;
	}

	const auto& network = CNetworkManager::Get();

	if (!network.Is_Connected() || m_iFlowWorldGeneration != network.Get_WorldInboundGeneration() ||
		m_bTargetTransitionPending || m_Snapshot.iRequestSequence != m_iFlowRequestSequence ||
		m_Snapshot.ExpectedGameplayRevision != m_FlowRevision ||
		m_Snapshot.iExpectedSourceRevision != m_iFlowSourceRevision)
	{
		Cancel_Flow("Pattern Flow stopped because its world, Gate or exact request revision changed.");
		return;
	}

	if (m_Snapshot.eState == KOUKU_SAYDON_PATTERN_TEST_STATE::REJECTED ||
		m_Snapshot.eState == KOUKU_SAYDON_PATTERN_TEST_STATE::ABORTED)
	{
		Cancel_Flow("Pattern Flow stopped: " + m_Snapshot.strStatus);
		return;
	}

	if (m_Snapshot.eState != KOUKU_SAYDON_PATTERN_TEST_STATE::COMPLETED)
	{
		return;
	}

	// 판단 1. 항목 간 대기 시간은 서버가 현재 항목을 완료한 뒤 한 번만 잡는다.
	// 매 프레임 마감 시각을 다시 계산하면 다음 패턴이 시작할 수 없다.
	if (!m_bFlowEntryCompleted)
	{
		if (m_FlowSnapshot.iEntryIndex + 1u == m_FlowEntries.size() && m_FlowSnapshot.strGateId != "GATE1" &&
			m_strFlowLoopStartEntryId.empty())
		{
			Cancel_Flow("Pattern Flow completed; every selected Pattern and Bundle finished on the Server.");
			return;
		}

		m_iFlowNextStartAtMilliseconds = Now_Milliseconds() + m_FlowEntries[m_FlowSnapshot.iEntryIndex].iWaitAfterMs;
		m_bFlowEntryCompleted = true;
	}

	if (Now_Milliseconds() < m_iFlowNextStartAtMilliseconds)
	{
		return;
	}

	++m_FlowSnapshot.iEntryIndex;

	if (m_FlowSnapshot.iEntryIndex == m_FlowEntries.size())
	{
		const auto loopStart = std::find_if(
			m_FlowEntries.begin(),
			m_FlowEntries.end(),
			[&](const auto& entry)
			{
				return entry.strEntryId == m_strFlowLoopStartEntryId;
			});

		if (!m_strFlowLoopStartEntryId.empty() && loopStart == m_FlowEntries.end())
		{
			Cancel_Flow("Pattern Flow loop start is no longer available.");
			return;
		}

		m_FlowSnapshot.iEntryIndex =
			m_strFlowLoopStartEntryId.empty() ? 0u : static_cast<size_t>(loopStart - m_FlowEntries.begin());
	}

	string status;

	Submit_FlowEntry(status);
}

// 진행 중인 흐름의 예약·진행 상태를 취소한다.
void CKoukuSaydonPatternTestService::Cancel_Flow(string status)
{
	m_FlowSnapshot.bActive = false;
	m_FlowSnapshot.strStatus = std::move(status);
	m_FlowEntries.clear();
	m_strFlowLoopStartEntryId.clear();
	m_bFlowEntryCompleted = false;
}

// 요청 타임아웃을 비교할 현재 시각을 밀리초 단위로 구한다.
uint64_t CKoukuSaydonPatternTestService::Now_Milliseconds() const noexcept
{
	return static_cast<uint64_t>(::GetTickCount64());
}
NS_END
