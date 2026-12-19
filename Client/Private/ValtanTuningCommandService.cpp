// 발탄 gameplay 후보 revision을 검증해 Server 준비 요청을 보내고 승인·활성화·후속 후보 대기를 관리한다.

#include "ValtanTuningCommandService.h"
#include "Client_StdDefines.h"
#include "Network/PacketWriter.h"
#if !defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
#include "NetworkManager.h"
#endif

static constexpr uint64_t APPLY_TIMEOUT_MILLISECONDS = 10000u;

// 대표 호출 위치 · CValtanTuningCommandService::ApplyCandidate
// revision 문자열이 64자리 소문자 SHA-256 형식인지 확인한다.
static bool Is_LowerSha256(const string_view Value)
{
	return Value.size() == 64u && std::all_of(
									  Value.begin(),
									  Value.end(),
									  [](const char Character)
									  {
										  return (Character >= '0' && Character <= '9') ||
												 (Character >= 'a' && Character <= 'f');
									  });
}

// 처음 호출될 때 생성한 함수 지역 CValtanTuningCommandService 인스턴스를 이후 호출에서도 같은 참조로 돌려준다.
// 호출 위치 · CBalanceTool::Ensure_Initialized(BalanceTool.cpp)

NS_BEGIN(Client)

CValtanTuningCommandService& CValtanTuningCommandService::Get()
{
	static CValtanTuningCommandService Service;

	return Service;
}

NS_END

using namespace LostArk::Shared;

NS_BEGIN(Client)
// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Save_ValtanProduct
// 서버에 보낸 발탄 튜닝 명령 중 아직 준비·적용이 끝나지 않은 요청이 있는지 검사한다.
bool CValtanTuningCommandService::Has_PendingCommand() const
{
	return m_bApplyPending || Read_RevisionObservation().bOtherTransactionPending;
}

// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload
// gameplay 원본의 활성화 후 관측되어야 할 revision을 보관한다.
void CValtanTuningCommandService::Record_GameplaySourceActivationExpectation(
	const string_view strCandidateRevision, const string_view strApplyClass, const string_view strStatus)
{
	// 판단 1. 새로 기대하는 게임플레이 원본이 바뀌면 이전 후보를 대상으로 한 활성 관측과 구별한다. 같은 후보가 실제로
	// 서버에 적용됐는지 뒤에서 대조할 수 있게 한다.
	if (m_strGameplayCandidateRevision != strCandidateRevision || m_strGameplayCandidateApplyClass != strApplyClass)
	{
		m_strQueuedGameplayCandidateRevision.clear();
		m_strQueuedGameplayCandidateApplyClass.clear();
		m_bQueuedGameplayCandidateWaitsForPriorResolution = false;
	}

	m_bGameplaySourceActivationObserved = true;
	m_strGameplayCandidateRevision = string(strCandidateRevision);
	m_strGameplayCandidateApplyClass = string(strApplyClass);
	m_strGameplayActivationStatus = string(strStatus);

	if (!m_strGameplayCandidateRevision.empty() && !Is_LowerSha256(m_strGameplayCandidateRevision))
	{
		m_strGameplayActivationStatus =
			"The saved gameplay source produced an invalid candidate revision; Server activation cannot be confirmed.";
		m_strGameplayCandidateRevision.clear();
		m_strGameplayCandidateApplyClass.clear();
	}
}

// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Save_ValtanProduct
bool CValtanTuningCommandService::Queue_GameplaySourceCandidateAfterPending(
	const string_view strCandidateRevision, const string_view strApplyClass, string& strOutStatus)
{
	const string Candidate(strCandidateRevision);
	const string ApplyClass(strApplyClass);

	Update();

	if (!Is_LowerSha256(Candidate) || "HOT_RELOAD" != ApplyClass)
	{
		strOutStatus = "Only a valid immutable HOT_RELOAD candidate can wait behind another revision transaction.";
		return false;
	}

	// 판단 1. 기존 명령이 끝난 뒤 처리할 gameplay 원본 후보를 대기 상태로 저장한다.
	if (!m_bGameplaySourceActivationObserved || m_strGameplayCandidateRevision != Candidate ||
		m_strGameplayCandidateApplyClass != ApplyClass)
	{
		strOutStatus = "The deferred candidate is not the exact latest saved gameplay source expectation.";
		return false;
	}

	if (!Has_PendingCommand())
	{
		if (m_strQueuedGameplayCandidateRevision == Candidate)
		{
			m_strQueuedGameplayCandidateRevision.clear();
			m_strQueuedGameplayCandidateApplyClass.clear();
			m_bQueuedGameplayCandidateWaitsForPriorResolution = false;
		}

		return ApplyCandidate(Candidate, ApplyClass, strOutStatus);
	}

	if (m_bApplyPending && m_Snapshot.strCandidateRevision == Candidate)
	{
		strOutStatus = "The exact latest saved candidate is already the in-flight revision transaction.";
		m_strGameplayActivationStatus = strOutStatus;
		return true;
	}

	m_strQueuedGameplayCandidateRevision = Candidate;
	m_strQueuedGameplayCandidateApplyClass = ApplyClass;
	m_bQueuedGameplayCandidateWaitsForPriorResolution = m_bApplyPending;
	strOutStatus =
		"The latest saved candidate is queued behind the unresolved revision transaction and will submit after an exact terminal result or explicit Server-active revision reconciliation.";
	m_strGameplayActivationStatus = strOutStatus;

	return true;
}

// 게임플레이 소스 활성화를 관측한 경우 최신 서버 리비전을 확인해 해당 소스가 활성 상태인지 판정한다.
bool CValtanTuningCommandService::Is_LatestGameplaySourceServerActive(string& strOutStatus) const
{
	if (!m_bGameplaySourceActivationObserved)
	{
		strOutStatus.clear();
		return true;
	}

	LostArk::Shared::GameplayDataRevision ignoredRevision{};

	return Try_GetLatestGameplaySourceServerActiveRevision(ignoredRevision, strOutStatus);
}

// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Restart_SavedFlow
// 최근 관측한 서버 활성 revision이 유효할 때 해당 값을 출력한다.
bool CValtanTuningCommandService::Try_GetLatestGameplaySourceServerActiveRevision(
	LostArk::Shared::GameplayDataRevision& outRevision, string& strOutStatus) const
{
	outRevision = {};

	// 판단 1. 서버에서 활성화를 관측했고 그 관측이 현재 후보와 일치해야 활성 리비전을 반환한다. 대기 상태나 진단만으로
	// 원본 교체가 끝났다고 판단하지 않는다.
	if (!m_bGameplaySourceActivationObserved)
	{
		strOutStatus = "No saved gameplay source activation expectation is registered.";
		return false;
	}

	GameplayDataRevision CandidateRevision;

	if (m_strGameplayCandidateRevision.empty() ||
		!Try_Parse_GameplayDataRevision(m_strGameplayCandidateRevision, CandidateRevision))
	{
		strOutStatus =
			"Complete Play is blocked because the latest saved gameplay source has no admitted Product candidate.";

		if (!m_strGameplayActivationStatus.empty())
		{
			strOutStatus += " " + m_strGameplayActivationStatus;
		}

		return false;
	}

	const REVISION_OBSERVATION Observation = Read_RevisionObservation();

	if (Observation.bConnected && Observation.ServerActiveRevision.Is_Valid() &&
		Observation.ServerActiveRevision == CandidateRevision)
	{
		outRevision = CandidateRevision;
		strOutStatus.clear();
		return true;
	}

	strOutStatus = "Complete Play is blocked until the latest saved gameplay candidate is the Server-active revision";

	if (!m_strGameplayCandidateApplyClass.empty())
	{
		strOutStatus += " (apply class " + m_strGameplayCandidateApplyClass + ")";
	}

	strOutStatus += ".";

	if (!m_strGameplayActivationStatus.empty())
	{
		strOutStatus += " " + m_strGameplayActivationStatus;
	}

	return false;
}

// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::RequestValtanHotReload
// 후보·적용 revision의 문자열 뷰가 현재 스냅샷을 가리킬 수 있어 먼저 복사한 뒤 후보 상태를 반영한다.
bool CValtanTuningCommandService::ApplyCandidate(
	const string_view strCandidateRevision, const string_view strApplyClass, string& strOutStatus)
{
	// Callers may pass string_views into the current snapshot.
	const string Candidate(strCandidateRevision);
	const string ApplyClass(strApplyClass);

	Update();

	if (Has_PendingCommand())
	{
		strOutStatus = "The current Valtan command has no terminal result yet.";
		return false;
	}

	// 판단 1. 후보는 소문자 SHA-256 ID이고 실행 중 교체 가능한 HOT_RELOAD 등급이어야 한다. 다른 명령이
	// 진행 중이면 같은 서버 세대에 적용 요청을 겹치지 않는다.
	if (!Is_LowerSha256(Candidate) || ApplyClass != "HOT_RELOAD")
	{
		strOutStatus =
			ApplyClass == "ENCOUNTER_RESET" || ApplyClass == "SERVER_RESTART"
				? "This candidate requires a controlled encounter reset or Server restart; Hot Reload was not requested."
				: "Apply requires a valid immutable HOT_RELOAD candidate.";
		return false;
	}

	const REVISION_OBSERVATION Observation = Read_RevisionObservation();

	if (Observation.bOtherTransactionPending)
	{
		strOutStatus = "Another Valtan revision transaction is pending; its candidate was not replaced.";
		return false;
	}

	if (m_Snapshot.strCandidateRevision != Candidate)
	{
		m_Snapshot = {};
		m_Snapshot.strCandidateRevision = Candidate;
	}

	m_Snapshot.strApplyClass = ApplyClass;
	m_Snapshot.eState = VALTAN_TUNING_COMMAND_STATE::PUBLISHED_APPLY_NEEDED;

	return Submit_Candidate(Observation, strOutStatus);
}

// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Restart_SavedFlow
// 서버 응답과 revision 관측을 확인해 튜닝 준비·활성화 요청의 진행 상태를 갱신한다.
void CValtanTuningCommandService::Update()
{
	const REVISION_OBSERVATION Observation = Read_RevisionObservation();
	bool bPriorApplyResolvedExactly = false;

	// 판단 1. 서버 응답이 도착해도 요청 때의 연결 세대가 달라졌으면 이전 적용의 완료로 받을 수 없다. 같은 연결의 최신
	// 결과만 후보 상태에 반영한다.
	if (m_bApplyPending)
	{
		if (m_Snapshot.iConnectionGeneration != Observation.iConnectionGeneration ||
			m_Snapshot.iWorldInboundGeneration != Observation.iWorldInboundGeneration)
		{
			m_bApplyPending = false;
			m_Snapshot.eState = VALTAN_TUNING_COMMAND_STATE::PUBLISHED_APPLY_NEEDED;
			m_Snapshot.strStatus =
				"Connection or world changed before the matching Apply result was observed. This does not cancel or confirm the Server transaction; retry Apply in the current world.";
		}
		else if (
			Observation.bConnected && Observation.bHasLatestResult && !Observation.bOutstandingPrepareRequest &&
			Observation.iLatestTransactionSequence == m_ApplyRequest.iTransactionSequence &&
			Observation.LatestCandidateRevision == m_ApplyRequest.CandidateRevision)
		{
			if (Observation.eLatestResult == DATA_REVISION_RESULT::ABORTED)
			{
				m_bApplyPending = false;
				bPriorApplyResolvedExactly = true;
				m_Snapshot.eState = VALTAN_TUNING_COMMAND_STATE::FAILED;
				m_Snapshot.strStatus =
					"Server rejected the candidate; its previous revision remains active. " + Observation.strReason;
			}
			else if (
				Observation.eLatestResult == DATA_REVISION_RESULT::COMMITTED &&
				Observation.ServerActiveRevision == m_ApplyRequest.CandidateRevision)
			{
				m_bApplyPending = false;
				bPriorApplyResolvedExactly = true;
				m_Snapshot.eState = VALTAN_TUNING_COMMAND_STATE::COMMITTED;
				m_Snapshot.strStatus =
					"Server committed this candidate. A running Product sequence keeps its old definition; the next encounter/reset uses the saved order.";
			}
		}

		if (m_bApplyPending && (!Observation.bConnected ||
								Now_Milliseconds() - m_iApplyStartedAtMilliseconds >= APPLY_TIMEOUT_MILLISECONDS))
		{
			m_Snapshot.eState = VALTAN_TUNING_COMMAND_STATE::UNCONFIRMED;
			m_Snapshot.strStatus =
				"The Server Apply outcome is unconfirmed. No success or cancellation is assumed; another revision command is blocked.";
		}
	}

	/* A lost result must not strand the next immutable Save once the Server's
	   current revision explicitly proves that the unresolved candidate is active.
	   This is not reported as this Client transaction COMMITTED: ALREADY_ACTIVE
	   records only the observed Server truth.  A concurrent revision transaction
	   must settle first so the queued candidate takes an exact stable base. */
	GameplayDataRevision SnapshotCandidate{};
	const bool bCanReconcileFromServerActiveRevision =
		(VALTAN_TUNING_COMMAND_STATE::UNCONFIRMED == m_Snapshot.eState ||
		 VALTAN_TUNING_COMMAND_STATE::PUBLISHED_APPLY_NEEDED == m_Snapshot.eState) &&
		Try_Parse_GameplayDataRevision(m_Snapshot.strCandidateRevision, SnapshotCandidate) &&
		m_ApplyRequest.CandidateRevision.Is_Valid() && SnapshotCandidate == m_ApplyRequest.CandidateRevision &&
		Observation.bConnected && 0u != Observation.iConnectionGeneration &&
		0u != Observation.iWorldInboundGeneration && Observation.ServerActiveRevision.Is_Valid() &&
		Observation.ServerActiveRevision == m_ApplyRequest.CandidateRevision && !Observation.bOtherTransactionPending;

	if (bCanReconcileFromServerActiveRevision)
	{
		m_bApplyPending = false;
		bPriorApplyResolvedExactly = true;
		m_Snapshot.eState = VALTAN_TUNING_COMMAND_STATE::ALREADY_ACTIVE;
		m_Snapshot.iRequestSequence = 0u;
		m_Snapshot.iConnectionGeneration = Observation.iConnectionGeneration;
		m_Snapshot.iWorldInboundGeneration = Observation.iWorldInboundGeneration;
		m_Snapshot.bCandidateIsServerActive = true;
		m_Snapshot.strStatus =
			"The current Server explicitly reports the unresolved candidate active. The missing transaction result was not fabricated; deferred work may continue from this exact revision.";
	}

	Refresh_ActiveCandidate(Observation);
	Submit_QueuedGameplayCandidateAfterPending(Observation, bPriorApplyResolvedExactly);
}

// 대표 호출 위치 · CValtanTuningCommandService::ApplyCandidate
bool CValtanTuningCommandService::Submit_Candidate(const REVISION_OBSERVATION& Observation, string& strOutStatus)
{
	auto Reject = [&](string Reason)
	{
		m_Snapshot.strStatus = std::move(Reason);
		strOutStatus = m_Snapshot.strStatus;
		return false;
	};

	Refresh_ActiveCandidate(Observation);

	if (m_Snapshot.bCandidateIsServerActive)
	{
		m_Snapshot.eState = VALTAN_TUNING_COMMAND_STATE::ALREADY_ACTIVE;
		m_Snapshot.iConnectionGeneration = Observation.iConnectionGeneration;
		m_Snapshot.iWorldInboundGeneration = Observation.iWorldInboundGeneration;
		m_Snapshot.iRequestSequence = 0u;
		m_Snapshot.strStatus =
			"The Server already reports this candidate active. No new revision transaction was submitted.";
		strOutStatus = m_Snapshot.strStatus;
		return true;
	}

	if (!Is_ActivationEnabled())
	{
		return Reject("Release Client does not initiate gameplay data revision transactions.");
	}

	if (m_Snapshot.strApplyClass != "HOT_RELOAD")
	{
		return Reject(
			"Candidate publication succeeded, but its apply class requires a controlled reset or Server restart.");
	}

	// 판단 1. 튜닝 후보 revision을 확인하고 서버의 준비·적용 명령 경계에 제출한다.
	if (!Observation.bConnected || Observation.iConnectionGeneration == 0u ||
		Observation.iWorldInboundGeneration == 0u || !Observation.ServerActiveRevision.Is_Valid())
	{
		return Reject(
			"Candidate published. Connect to the Server in Valtan Arena, then retry Apply; runtime application is not confirmed.");
	}

	if (Observation.bOtherTransactionPending)
	{
		return Reject(
			"Candidate published, but another revision transaction is pending. Retry Apply after it settles.");
	}

	if (m_iNextRequestSequence == 0u)
	{
		return Reject("Valtan revision request identities are exhausted; restart the Client before another Apply.");
	}

	C2S_DATA_REVISION_PREPARE_REQUEST Request;
	Request.iTransactionSequence = m_iNextRequestSequence;
	Request.BaseRevision = Observation.ServerActiveRevision;

	if (!Try_Parse_GameplayDataRevision(m_Snapshot.strCandidateRevision, Request.CandidateRevision))
	{
		return Reject("The published candidate revision is invalid.");
	}

	Request.iRequiredPresentationLaneMask = GAMEPLAY_PRESENTATION_KNOWN_LANE_MASK;
#if !defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	const CNetworkManager::PRESENTATION_CANDIDATE_PREFLIGHT_RESULT preflight =
		CNetworkManager::Get().Preflight_PresentationCandidate(
			Request.CandidateRevision,
			Request.iRequiredPresentationLaneMask,
			strOutStatus);
	if (CNetworkManager::PRESENTATION_CANDIDATE_PREFLIGHT_RESULT::CURRENT_GENERATION_READY != preflight)
	{
		return Reject(std::move(strOutStatus));
	}
#endif
	if (!Send_PrepareRequest(Request))
	{
		return Reject(
			"Candidate published, but the typed prepare request could not be sent. Runtime application is not confirmed.");
	}

	m_iNextRequestSequence =
		(numeric_limits<uint32_t>::max)() == m_iNextRequestSequence ? 0u : m_iNextRequestSequence + 1u;
	m_ApplyRequest = std::move(Request);
	m_bApplyPending = true;
	m_iApplyStartedAtMilliseconds = Now_Milliseconds();
	m_Snapshot.iRequestSequence = m_ApplyRequest.iTransactionSequence;
	m_Snapshot.iConnectionGeneration = Observation.iConnectionGeneration;
	m_Snapshot.iWorldInboundGeneration = Observation.iWorldInboundGeneration;
	m_Snapshot.eState = VALTAN_TUNING_COMMAND_STATE::APPLY_PENDING;
	m_Snapshot.strStatus =
		"Candidate published; waiting for the matching Server tick commit and Client presentation result.";
	strOutStatus = m_Snapshot.strStatus;

	return true;
}

// 대표 호출 위치 · CValtanTuningCommandService::Update
void CValtanTuningCommandService::Refresh_ActiveCandidate(const REVISION_OBSERVATION& Observation)
{
	GameplayDataRevision Candidate;

	m_Snapshot.bCandidateIsServerActive = Observation.bConnected && Observation.iConnectionGeneration != 0u &&
										  Observation.iWorldInboundGeneration != 0u &&
										  Try_Parse_GameplayDataRevision(m_Snapshot.strCandidateRevision, Candidate) &&
										  Candidate == Observation.ServerActiveRevision;

	const bool WasConfirmed = m_Snapshot.eState == VALTAN_TUNING_COMMAND_STATE::COMMITTED ||
							  m_Snapshot.eState == VALTAN_TUNING_COMMAND_STATE::ALREADY_ACTIVE;

	if (!WasConfirmed)
	{
		return;
	}

	// 판단 1. 현재 활성 revision 관측을 바탕으로 편집 도구의 후보 상태를 다시 맞춘다.
	if (!m_Snapshot.bCandidateIsServerActive)
	{
		m_Snapshot.eState = VALTAN_TUNING_COMMAND_STATE::PUBLISHED_APPLY_NEEDED;
		m_Snapshot.strStatus =
			"This candidate is not confirmed as the current Server revision. The previous Apply result is historical; retry Apply if needed.";
	}
	else if (
		m_Snapshot.iConnectionGeneration != Observation.iConnectionGeneration ||
		m_Snapshot.iWorldInboundGeneration != Observation.iWorldInboundGeneration)
	{
		m_Snapshot.eState = VALTAN_TUNING_COMMAND_STATE::ALREADY_ACTIVE;
		m_Snapshot.iConnectionGeneration = Observation.iConnectionGeneration;
		m_Snapshot.iWorldInboundGeneration = Observation.iWorldInboundGeneration;
		m_Snapshot.iRequestSequence = 0u;
		m_Snapshot.strStatus =
			"The current Server world reports this candidate active. The previous transaction belonged to an earlier connection or world.";
	}
}

// 호출 위치 · CValtanTuningCommandService::Update
void CValtanTuningCommandService::Submit_QueuedGameplayCandidateAfterPending(
	const REVISION_OBSERVATION& Observation, const bool bPriorApplyResolvedExactly)
{
	// 판단 1. 앞선 명령이 정리되면 대기 중이던 gameplay 원본 후보를 서버에 제출한다.
	if (m_strQueuedGameplayCandidateRevision.empty() || m_bApplyPending || Observation.bOtherTransactionPending ||
		(m_bQueuedGameplayCandidateWaitsForPriorResolution && !bPriorApplyResolvedExactly))
	{
		return;
	}

	const string Candidate = m_strQueuedGameplayCandidateRevision;
	const string ApplyClass = m_strQueuedGameplayCandidateApplyClass;

	m_strQueuedGameplayCandidateRevision.clear();
	m_strQueuedGameplayCandidateApplyClass.clear();
	m_bQueuedGameplayCandidateWaitsForPriorResolution = false;

	if (!Is_LowerSha256(Candidate) || "HOT_RELOAD" != ApplyClass || m_strGameplayCandidateRevision != Candidate ||
		m_strGameplayCandidateApplyClass != ApplyClass)
	{
		m_strGameplayActivationStatus =
			"The deferred gameplay candidate became stale before submission and was not applied.";
		return;
	}

	if (m_Snapshot.strCandidateRevision != Candidate)
	{
		m_Snapshot = {};
		m_Snapshot.strCandidateRevision = Candidate;
	}

	m_Snapshot.strApplyClass = ApplyClass;
	m_Snapshot.eState = VALTAN_TUNING_COMMAND_STATE::PUBLISHED_APPLY_NEEDED;
	string Status;

	if (!Submit_Candidate(Observation, Status))
	{
		m_strGameplayActivationStatus =
			"The queued latest saved candidate could not start after the previous transaction settled: " + Status;
		return;
	}

	m_strGameplayActivationStatus = Status;
}

// 호출 위치 · CValtanTuningCommandService::Submit_Candidate
// 일반 빌드에서는 Debug 구성에서만 활성화를 허용한다. 서비스 하네스는 입력으로 제공한 활성화 설정을 사용한다.
bool CValtanTuningCommandService::Is_ActivationEnabled() const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	return m_HarnessInput.bActivationEnabled;
#elif defined(_DEBUG)
	return true;
#else
	return false;
#endif
}

// 대표 호출 위치 · CValtanTuningCommandService::Update
// 튜닝 명령의 응답 대기 시간을 계산할 현재 시각을 밀리초로 반환한다.
uint64_t CValtanTuningCommandService::Now_Milliseconds() const
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	return m_HarnessInput.iNowMilliseconds;
#else
	return GetTickCount64();
#endif
}

// 대표 호출 위치 · CValtanTuningCommandService::Update
// 현재 서버 revision 관측값을 읽어 제출한 후보의 적용 여부를 판정할 수 있게 한다.
Client::CValtanTuningCommandService::REVISION_OBSERVATION CValtanTuningCommandService::Read_RevisionObservation() const
{
	REVISION_OBSERVATION Observation;
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	Observation.bConnected = m_HarnessInput.bConnected;
	Observation.iConnectionGeneration = m_HarnessInput.iConnectionGeneration;
	Observation.iWorldInboundGeneration = m_HarnessInput.iWorldInboundGeneration;
	Observation.bOtherTransactionPending = m_HarnessInput.bOutstandingPrepareRequest ||
										   m_HarnessInput.bStagedPresentationAlias ||
										   m_HarnessInput.bRejectedPrepareAwaitingAbort;
	Observation.bOutstandingPrepareRequest = m_HarnessInput.bOutstandingPrepareRequest;
	Observation.bHasLatestResult = m_HarnessInput.bHasLatestResult;
	Observation.iLatestTransactionSequence = m_HarnessInput.iLatestTransactionSequence;
	Observation.ServerActiveRevision = m_HarnessInput.ServerActiveRevision;
	Observation.LatestCandidateRevision = m_HarnessInput.LatestCandidateRevision;
	Observation.eLatestResult = m_HarnessInput.eLatestResult;
	Observation.strReason = m_HarnessInput.strLatestTransactionReason;
#else
	const CNetworkManager& Network = CNetworkManager::Get();
	const auto& State = Network.Get_GameplayRevisionState();
	Observation.bConnected = Network.Is_Connected();
	Observation.iConnectionGeneration = Network.Get_SessionDiagnosticSnapshot().iConnectionGeneration;
	Observation.iWorldInboundGeneration = Network.Get_WorldInboundGeneration();
	Observation.bOtherTransactionPending =
		State.hasOutstandingPrepareRequest || State.hasStagedPresentationAlias || State.hasRejectedPrepareAwaitingAbort;
	Observation.bOutstandingPrepareRequest = State.hasOutstandingPrepareRequest;
	Observation.bHasLatestResult = State.hasLatestResult;
	Observation.iLatestTransactionSequence = State.iLatestTransactionSequence;
	Observation.ServerActiveRevision = State.ServerActiveRevision;
	Observation.LatestCandidateRevision = State.LatestCandidateRevision;
	Observation.eLatestResult = State.eLatestResult;
	Observation.strReason = State.strLatestTransactionReason;
#endif
	return Observation;
}

// 호출 위치 · CValtanTuningCommandService::Submit_Candidate
// revision 준비 요청을 송신하며 하네스 구성에서는 같은 입력의 메시지 직렬화 결과를 확인한다.
bool CValtanTuningCommandService::Send_PrepareRequest(const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& Request)
{
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
	LostArk::Shared::CPacketWriter Writer;
	// 판단 1. 패킷 본문을 끝까지 기록한 경우에만 송신 단계에서 그 바이트를 사용할 수 있다.
	if (!LostArk::Shared::Write_Message(Writer, Request))
	{
		return false;
	}
	m_HarnessInput.SentRequests.push_back(Request);
	if (!m_HarnessInput.bSendSucceeds)
	{
		return false;
	}
	m_HarnessInput.bOutstandingPrepareRequest = true;
	return true;
#else
	return CNetworkManager::Get().Send_DataRevisionPrepareRequest(Request);
#endif
}
NS_END

// 검증 하네스가 다음 사례를 독립적으로 실행하도록 스냅샷·보류 요청·활성화 관측값과 모의 입력을 초기화한다.
#if defined(LOSTARK_VALTAN_TEST_SERVICE_HARNESS)
NS_BEGIN(Client)

void CValtanTuningCommandService::Harness_Reset()
{
	m_Snapshot = {};
	m_ApplyRequest = {};
	m_bApplyPending = false;
	m_iApplyStartedAtMilliseconds = 0u;
	m_iNextRequestSequence = 1u;
	m_bGameplaySourceActivationObserved = false;
	m_strGameplayCandidateRevision.clear();
	m_strGameplayCandidateApplyClass.clear();
	m_strGameplayActivationStatus.clear();
	m_strQueuedGameplayCandidateRevision.clear();
	m_strQueuedGameplayCandidateApplyClass.clear();
	m_bQueuedGameplayCandidateWaitsForPriorResolution = false;
	m_HarnessInput = {};
}

NS_END
#endif

// eState의 VALTAN_TUNING_COMMAND_STATE::IDLE 분기는 "IDLE"로 대응한다. 별도 분기가 없는 값은 "UNKNOWN"를 반환한다.
const char* Client::Describe_ValtanTuningCommandState(const VALTAN_TUNING_COMMAND_STATE eState)
{
	// 판단 1. eState의 각 값에 대응하는 문자열을 여기서 선택한다. VALTAN_TUNING_COMMAND_STATE::IDLE에는 "IDLE"이 대응한다.
	switch (eState)
	{
	case VALTAN_TUNING_COMMAND_STATE::IDLE:
		return "IDLE";
	case VALTAN_TUNING_COMMAND_STATE::UNCONFIRMED:
		return "UNCONFIRMED";
	case VALTAN_TUNING_COMMAND_STATE::PUBLISHED_APPLY_NEEDED:
		return "PUBLISHED / APPLY NEEDED";
	case VALTAN_TUNING_COMMAND_STATE::APPLY_PENDING:
		return "APPLY PENDING";
	case VALTAN_TUNING_COMMAND_STATE::COMMITTED:
		return "COMMITTED";
	case VALTAN_TUNING_COMMAND_STATE::ALREADY_ACTIVE:
		return "ALREADY ACTIVE";
	case VALTAN_TUNING_COMMAND_STATE::FAILED:
		return "FAILED";
	default:
		return "UNKNOWN";
	}
}
