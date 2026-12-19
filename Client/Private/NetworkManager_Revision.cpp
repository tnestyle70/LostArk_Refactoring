// Revision 도메인의 typed 요청을 wire에 쓰고, 응답을 해당 소비자에 전달한다.
#include "NetworkManager.h"
#include "Client_StdDefines.h"
#include "Network/PacketReader.h"
#include "Network/PacketWriter.h"
#include "NetworkPresentationFiles.h"
#include "ValtanPatternTree.h"

using namespace LostArk::Shared;

using namespace Client::NetworkPresentationFiles;

// rows가 비어 있는 경우 또는 rows.size() 값이 LostArk::Shared::MAX_KOUKUSAYDON_DRAFT_BYTES 초과인 경우 false를 반환한다. rows에 empty를 전달한다.
bool CNetworkManager::Compute_KoukuDraftRowsRevision(
	const string& rows, LostArk::Shared::GameplayDataRevision& outRevision)
{
	if (rows.empty() || rows.size() > LostArk::Shared::MAX_KOUKUSAYDON_DRAFT_BYTES)
	{
		return false;
	}

	string hash;

	return HashBytesSha256(rows, hash) && LostArk::Shared::Try_Parse_GameplayDataRevision(hash, outRevision);
}

// 연결된 상태에서 C2S_DATA_REVISION_PREPARE_RESPONSE 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_DataRevisionPrepareResponse(
	const LostArk::Shared::C2S_DATA_REVISION_PREPARE_RESPONSE& message)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected())
	{
		return false;
	}

	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	return Build_Packet_Frame(
			   PACKET_TYPE::C2S_DATA_REVISION_PREPARE_RESPONSE,
			   payloadWriter.Get_Buffer(),
			   frameBytes) &&
		   Send_All(frameBytes);
}

// 연결된 상태에서 C2S_DATA_REVISION_PREPARE_REQUEST 프레임으로 직렬화해 송신한다.
bool CNetworkManager::Send_DataRevisionPrepareRequest(const LostArk::Shared::C2S_DATA_REVISION_PREPARE_REQUEST& message)
{
	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!Is_Connected() || m_GameplayRevisionState.hasOutstandingPrepareRequest)
	{
		return false;
	}

	CPacketWriter payloadWriter;

	if (!Write_Message(payloadWriter, message))
	{
		return false;
	}

	vector<uint8_t> frameBytes;

	if (!Build_Packet_Frame(PACKET_TYPE::C2S_DATA_REVISION_PREPARE_REQUEST, payloadWriter.Get_Buffer(), frameBytes) ||
		!Send_All(frameBytes))
	{
		return false;
	}

	m_GameplayRevisionState.hasOutstandingPrepareRequest = true;
	m_GameplayRevisionState.iOutstandingPrepareRequestSequence = message.iTransactionSequence;
	m_GameplayRevisionState.OutstandingPrepareCandidateRevision = message.CandidateRevision;

	return true;
}

// activeRevision 값을 m_GameplayRevisionState.ServerActiveRevision에 기록한다.
void CNetworkManager::Record_WorldRevisionSet(
	const LostArk::Shared::GameplayDataRevision& activeRevision,
	const vector<LostArk::Shared::GameplayDataRevision>& requiredPinnedRevisions)
{
	m_GameplayRevisionState.ServerActiveRevision = activeRevision;
	m_GameplayRevisionState.RequiredPinnedRevisions = requiredPinnedRevisions;
	Prune_PresentationAliases();
}

void CNetworkManager::Prune_PresentationAliases()
{
	// 판단 1. aliases에서 제거 조건을 만족한 항목을 골라 컨테이너 끝까지 정리한다.
	const auto isRetained = [this](const LostArk::Shared::GameplayDataRevision& revision)
	{
		if (revision == m_GameplayRevisionState.ServerActiveRevision ||
			(m_GameplayRevisionState.hasStagedPresentationAlias &&
			 revision == m_GameplayRevisionState.StagedPresentationAlias))
		{
			return true;
		}

		return m_GameplayRevisionState.RequiredPinnedRevisions.end() !=
			   std::find(
				   m_GameplayRevisionState.RequiredPinnedRevisions.begin(),
				   m_GameplayRevisionState.RequiredPinnedRevisions.end(),
				   revision);
	};
	auto& aliases = m_GameplayRevisionState.AvailablePresentationAliases;
	aliases.erase(
		std::remove_if(
			aliases.begin(),
			aliases.end(),
			[&isRetained](const LostArk::Shared::GameplayDataRevision& revision)
			{
				return !isRetained(revision);
			}),
		aliases.end());
	auto& receipts = m_GameplayRevisionState.AvailablePresentationReceipts;
	receipts.erase(
		std::remove_if(
			receipts.begin(),
			receipts.end(),
			[&isRetained](const Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& receipt)
			{
				return !isRetained(receipt.ServerGameplayRevision);
			}),
		receipts.end());
}

// revision 값이 m_GameplayRevisionState.ServerActiveRevision와 같은 경우 true를 반환한다.
bool CNetworkManager::Is_AnnouncedWorldRevision(const LostArk::Shared::GameplayDataRevision& revision) const
{
	if (revision == m_GameplayRevisionState.ServerActiveRevision)
	{
		return true;
	}

	// 판단 1. 활성 리비전 외에도 서버가 이번 실행에 고정한 리비전이 있다. 공지 여부를 판정할 때 고정 목록까지 확인한다.
	for (const LostArk::Shared::GameplayDataRevision& required : m_GameplayRevisionState.RequiredPinnedRevisions)
	{
		if (revision == required)
		{
			return true;
		}
	}

	return false;
}

bool CNetworkManager::Is_PresentationRevisionAvailable(const LostArk::Shared::GameplayDataRevision& revision) const
{
	// 판단 1. revision가 유효하지 않은 경우 false를 반환한다. revision에 Is_Valid를 전달한다.
	if (!revision.Is_Valid())
	{
		return false;
	}

	if (m_GameplayRevisionState.hasBootstrapPresentationRevision &&
		revision == m_GameplayRevisionState.BootstrapPresentationRevision)
	{
		return true;
	}

	return std::find(
			   m_GameplayRevisionState.AvailablePresentationAliases.begin(),
			   m_GameplayRevisionState.AvailablePresentationAliases.end(),
			   revision) != m_GameplayRevisionState.AvailablePresentationAliases.end();
}

// stagedArtifacts의 내용을 m_GameplayRevisionState.PresentationArtifactBaseline로 이동해 보관한다. requiredRevision 항목을 m_GameplayRevisionState.AvailablePresentationAliases 끝에 추가해 수집한 순서를 보존한다.
bool CNetworkManager::Try_Recover_EntryPresentationBaseline(string& status)
{
	if (!m_GameplayRevisionState.hasPendingEntryPresentationBaselineRecovery)
	{
		status = m_GameplayRevisionState.hasPresentationArtifactBaseline
					 ? "The world-entry Valtan presentation baseline is already available."
					 : "The world-entry Valtan presentation baseline is not recoverable.";
		return m_GameplayRevisionState.hasPresentationArtifactBaseline;
	}

	const LostArk::Shared::GameplayDataRevision activeRevision = m_GameplayRevisionState.ServerActiveRevision;

	if (!activeRevision.Is_Valid())
	{
		m_GameplayRevisionState.hasPendingEntryPresentationBaselineRecovery = false;
		status = "World-entry presentation recovery has no valid Server-active revision.";
		return false;
	}

	const uint64_t nowMilliseconds = ::GetTickCount64();

	if (nowMilliseconds < m_GameplayRevisionState.iNextEntryPresentationBaselineRecoveryAtMilliseconds)
	{
		status = "World-entry Valtan presentation recovery is waiting for the canonical transaction retry boundary.";
		return false;
	}

	vector<PRESENTATION_ARTIFACT_BASELINE> stagedArtifacts;
	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT stagedReceipt;
	Client::VALTAN_CANONICAL_READ_DIAGNOSTIC captureDiagnostic;
	string captureStatus;

	if (!CapturePresentationArtifactBaseline(stagedArtifacts, stagedReceipt, captureStatus, &captureDiagnostic))
	{
		if (captureDiagnostic.Is_AutomaticRetryable())
		{
			m_GameplayRevisionState.iNextEntryPresentationBaselineRecoveryAtMilliseconds =
				nowMilliseconds + ENTRY_PRESENTATION_BASELINE_RETRY_MILLISECONDS;
			status = "World-entry Valtan presentation recovery is waiting for the active canonical transaction: " +
					 captureStatus;
			return false;
		}

		m_GameplayRevisionState.hasPendingEntryPresentationBaselineRecovery = false;
		m_GameplayRevisionState.isPresentationIsolated = true;
		m_GameplayRevisionState.strIsolationReason =
			"World-entry presentation baseline recovery failed validation: " + captureStatus;
		status = m_GameplayRevisionState.strIsolationReason;
		m_SessionDiagnostic.Record_Event("presentation.baseline-recovery-failed", status);
		return false;
	}

	// 판단 1. stagedReceipt.ServerGameplayRevision 갱신에 필요한 m_GameplayRevisionState의 조건을 먼저 확인한다.
	// m_GameplayRevisionState.ServerActiveRevision != activeRevision인 경우에는 false를 반환한다.
	if (m_GameplayRevisionState.ServerActiveRevision != activeRevision)
	{
		m_GameplayRevisionState.iNextEntryPresentationBaselineRecoveryAtMilliseconds =
			nowMilliseconds + ENTRY_PRESENTATION_BASELINE_RETRY_MILLISECONDS;
		status = "Server-active revision changed while recovering the world-entry presentation baseline.";
		return false;
	}

	stagedReceipt.ServerGameplayRevision = activeRevision;
	m_GameplayRevisionState.PresentationArtifactBaseline = std::move(stagedArtifacts);
	m_GameplayRevisionState.BootstrapPresentationReceipt = std::move(stagedReceipt);
	m_GameplayRevisionState.hasPresentationArtifactBaseline = true;
	m_GameplayRevisionState.hasBootstrapPresentationRevision = true;
	m_GameplayRevisionState.BootstrapPresentationRevision = activeRevision;
	m_GameplayRevisionState.AvailablePresentationAliases.clear();

	// 판단 2. m_GameplayRevisionState.RequiredPinnedRevisions에는 개별 적용 대상이 들어 있다. push_back 호출은 그 목록에서 꺼낸
	// 항목마다 수행한다.
	for (const LostArk::Shared::GameplayDataRevision& requiredRevision :
		 m_GameplayRevisionState.RequiredPinnedRevisions)
	{
		if (requiredRevision == activeRevision || m_GameplayRevisionState.AvailablePresentationAliases.end() !=
													  std::find(
														  m_GameplayRevisionState.AvailablePresentationAliases.begin(),
														  m_GameplayRevisionState.AvailablePresentationAliases.end(),
														  requiredRevision))
		{
			continue;
		}

		m_GameplayRevisionState.AvailablePresentationAliases.push_back(requiredRevision);
	}

	m_GameplayRevisionState.hasPendingEntryPresentationBaselineRecovery = false;
	m_GameplayRevisionState.iNextEntryPresentationBaselineRecoveryAtMilliseconds = 0u;
	m_GameplayRevisionState.isPresentationIsolated = false;
	m_GameplayRevisionState.strIsolationReason.clear();
	status = "Recovered the saved Valtan presentation baseline after the canonical transaction completed.";
	m_SessionDiagnostic.Record_Event("presentation.baseline-recovered", status);

	return true;
}

bool CNetworkManager::Try_Get_ValtanPresentationGenerationReceipt(
	const LostArk::Shared::GameplayDataRevision& revision,
	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& outReceipt,
	string& status)
{
	if (m_GameplayRevisionState.hasPendingEntryPresentationBaselineRecovery && Is_AnnouncedWorldRevision(revision) &&
		!Try_Recover_EntryPresentationBaseline(status))
	{
		return false;
	}

	if (!Is_PresentationRevisionAvailable(revision) || !m_GameplayRevisionState.BootstrapPresentationReceipt.Is_Valid())
	{
		status = "No admitted Valtan presentation generation receipt exists for the requested Server revision.";
		return false;
	}

	if (m_GameplayRevisionState.hasBootstrapPresentationRevision &&
		revision == m_GameplayRevisionState.BootstrapPresentationRevision)
	{
		outReceipt = m_GameplayRevisionState.BootstrapPresentationReceipt;
		status = "Resolved the Valtan presentation receipt captured at world entry.";
		return true;
	}

	const auto found = std::find_if(
		m_GameplayRevisionState.AvailablePresentationReceipts.begin(),
		m_GameplayRevisionState.AvailablePresentationReceipts.end(),
		[&revision](const Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& receipt)
		{
			return receipt.ServerGameplayRevision == revision;
		});

	// 판단 1. entryReceipt.ServerGameplayRevision 갱신에 필요한 m_GameplayRevisionState의 조건을 먼저 확인한다.
	// m_GameplayRevisionState.AvailablePresentationReceipts.end() != found인 경우에는 true를 반환한다.
	if (m_GameplayRevisionState.AvailablePresentationReceipts.end() != found)
	{
		outReceipt = *found;
		status = "Resolved the exact saved Valtan presentation generation receipt.";
		return true;
	}

	/* Required pinned revisions announced during world entry share the one
	   validated entry closure. They predate Client-side transaction receipts. */
	auto entryReceipt = m_GameplayRevisionState.BootstrapPresentationReceipt;
	entryReceipt.ServerGameplayRevision = revision;
	outReceipt = std::move(entryReceipt);
	status = "Resolved the validated world-entry Valtan presentation receipt.";

	return true;
}

bool CNetworkManager::Is_CurrentPresentationBaselineIntact(string& status) const
{
	if (!m_GameplayRevisionState.hasPresentationArtifactBaseline ||
		!m_GameplayRevisionState.BootstrapPresentationReceipt.Is_Valid())
	{
		status = "No validated world-entry presentation source receipt is available.";
		return false;
	}

	Client::CValtanPresentationGenerationReadAdmission admission;

	return admission.Acquire_Receipt(
			   m_GameplayRevisionState.BootstrapPresentationReceipt.ServerGameplayRevision,
			   m_GameplayRevisionState.BootstrapPresentationReceipt,
			   status) &&
		   admission.Validate_StillCurrent(status);
}

// prepare.CandidateRevision가 유효하지 않은 경우 또는 prepare.CandidateRevision 값이 prepare.BaseRevision와 같은 경우 false를 반환한다. currentReceipt의 내용을 m_GameplayRevisionState.StagedPresentationReceipt로 이동해 보관한다.
bool CNetworkManager::Stage_ByteIdenticalPresentationAlias(
	const LostArk::Shared::S2C_DATA_REVISION_PREPARE& prepare, string& status)
{
	if (m_GameplayRevisionState.hasStagedPresentationAlias)
	{
		const bool isExactRetransmit =
			m_GameplayRevisionState.iStagedPresentationTransactionSequence == prepare.iTransactionSequence &&
			m_GameplayRevisionState.StagedPresentationAlias == prepare.CandidateRevision &&
			m_GameplayRevisionState.iStagedPresentationLaneMask == prepare.iRequiredPresentationLaneMask &&
			m_GameplayRevisionState.ServerActiveRevision == prepare.BaseRevision;

		if (isExactRetransmit)
		{
			/* TCP does not require application retransmission, but accepting the
			   byte-identical transaction is idempotent and lets the Server recover
			   from a duplicated dispatch without re-reading candidate artifacts. */
			if (nullptr == m_pStagedPresentationAdmission ||
				!m_pStagedPresentationAdmission->Validate_StillCurrent(status))
			{
				return false;
			}

			status = "Exact revision prepare retransmit is already staged.";
			return true;
		}

		status = "Overlapping or stale revision prepare was rejected; the current "
				 "staged alias remains intact.";
		return false;
	}

	if (!m_GameplayRevisionState.ServerActiveRevision.Is_Valid() ||
		prepare.BaseRevision != m_GameplayRevisionState.ServerActiveRevision)
	{
		status = "Revision prepare base does not match the announced active revision.";
		return false;
	}

	if (!prepare.CandidateRevision.Is_Valid() || prepare.CandidateRevision == prepare.BaseRevision)
	{
		status = "Revision prepare candidate is invalid or already active.";
		return false;
	}

	/* RequiredPinnedRevisions is refreshed by every world snapshot.  Retain only
	   the active generation, live occurrence pins, and an in-flight stage before
	   applying the hard generation bound; obsolete aliases must not make the
	   seventeenth sequential tuning transaction fail forever. */
	Prune_PresentationAliases();

	if (m_GameplayRevisionState.AvailablePresentationAliases.size() >= MAX_PRESENTATION_ALIAS_GENERATIONS &&
		!Is_PresentationRevisionAvailable(prepare.CandidateRevision))
	{
		status = "Presentation alias generation bound is exhausted.";
		return false;
	}

	auto stagedAdmission = std::make_unique<Client::CValtanPresentationGenerationReadAdmission>();
	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT currentReceipt;
#if defined(_DEBUG)
	// 판단 1. currentArtifacts.reserve도 currentReceipt를 사용하므로 먼저 Acquire_PackagedBaseline의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (nullptr == stagedAdmission || !stagedAdmission->Acquire_PackagedBaseline(currentReceipt, status) ||
		!stagedAdmission->Validate_StillCurrent(status))
	{
		return false;
	}
	vector<PRESENTATION_ARTIFACT_BASELINE> currentArtifacts;
	currentArtifacts.reserve(currentReceipt.Artifacts.size());
	// 판단 2. currentArtifacts에 넣을 값은 currentReceipt.Artifacts의 각 항목에서 가져온다.
	for (const auto& artifact : currentReceipt.Artifacts)
	{
		PRESENTATION_ARTIFACT_BASELINE row;
		row.strRelativePath = artifact.strRelativePath;
		row.strLane = artifact.strLane;
		row.strSha256 = Format_GameplayDataRevision(artifact.Revision);
		row.iBytes = artifact.iBytes;
		currentArtifacts.push_back(std::move(row));
	}
	if (!ValidateCurrentCandidatePresentationGeneration(
			prepare.CandidateRevision,
			prepare.iRequiredPresentationLaneMask,
			currentReceipt.PresentationGenerationId,
			currentArtifacts,
			status))
	{
		return false;
	}
#else
	status = "Release Client rejects gameplay presentation revision staging.";
	return false;
#endif
	m_GameplayRevisionState.hasStagedPresentationAlias = true;
	m_GameplayRevisionState.StagedPresentationAlias = prepare.CandidateRevision;
	m_GameplayRevisionState.iStagedPresentationTransactionSequence = prepare.iTransactionSequence;
	m_GameplayRevisionState.iStagedPresentationLaneMask = prepare.iRequiredPresentationLaneMask;
	currentReceipt.ServerGameplayRevision = prepare.CandidateRevision;
	m_GameplayRevisionState.StagedPresentationReceipt = std::move(currentReceipt);
	m_pStagedPresentationAdmission = std::move(stagedAdmission);

	return true;
}

bool CNetworkManager::Commit_StagedPresentationAlias(
	const LostArk::Shared::S2C_DATA_REVISION_RESULT& result, string& status)
{
	if (DATA_REVISION_RESULT::ABORTED == result.eResult)
	{
		const bool matchesStaged =
			m_GameplayRevisionState.hasStagedPresentationAlias &&
			m_GameplayRevisionState.iStagedPresentationTransactionSequence == result.iTransactionSequence &&
			m_GameplayRevisionState.StagedPresentationAlias == result.CandidateRevision;
		const bool matchesOutstanding =
			m_GameplayRevisionState.hasOutstandingPrepareRequest &&
			m_GameplayRevisionState.iOutstandingPrepareRequestSequence == result.iTransactionSequence &&
			m_GameplayRevisionState.OutstandingPrepareCandidateRevision == result.CandidateRevision;
		const bool matchesRejectedPrepare =
			m_GameplayRevisionState.hasRejectedPrepareAwaitingAbort &&
			m_GameplayRevisionState.iRejectedPrepareTransactionSequence == result.iTransactionSequence &&
			m_GameplayRevisionState.RejectedPrepareBaseRevision == result.ActiveRevision &&
			m_GameplayRevisionState.RejectedPrepareCandidateRevision == result.CandidateRevision;

		if ((!matchesStaged && !matchesOutstanding && !matchesRejectedPrepare) ||
			result.ActiveRevision != m_GameplayRevisionState.ServerActiveRevision)
		{
			status = "Stale revision ABORT did not exactly match the local transaction and active generation.";
			return false;
		}

		if (matchesStaged)
		{
			Discard_StagedPresentationAlias();
		}

		if (matchesOutstanding)
		{
			m_GameplayRevisionState.hasOutstandingPrepareRequest = false;
			m_GameplayRevisionState.iOutstandingPrepareRequestSequence = 0u;
			m_GameplayRevisionState.OutstandingPrepareCandidateRevision = {};
		}

		if (matchesRejectedPrepare)
		{
			m_GameplayRevisionState.hasRejectedPrepareAwaitingAbort = false;
			m_GameplayRevisionState.iRejectedPrepareTransactionSequence = 0u;
			m_GameplayRevisionState.RejectedPrepareBaseRevision = {};
			m_GameplayRevisionState.RejectedPrepareCandidateRevision = {};
		}

		status = result.strReason;
		return true;
	}

	const bool matchesOutstanding =
		m_GameplayRevisionState.hasOutstandingPrepareRequest &&
		m_GameplayRevisionState.iOutstandingPrepareRequestSequence == result.iTransactionSequence &&
		m_GameplayRevisionState.OutstandingPrepareCandidateRevision == result.CandidateRevision;
	const bool isAlreadyActiveIdempotentCommit =
		matchesOutstanding && result.ActiveRevision == result.CandidateRevision &&
		result.ActiveRevision == m_GameplayRevisionState.ServerActiveRevision &&
		Is_PresentationRevisionAvailable(result.CandidateRevision);

	// 판단 1. result.CandidateRevision 항목을 m_GameplayRevisionState.AvailablePresentationAliases 끝에 추가해 수집한 순서를 보존한다.
	if (!isAlreadyActiveIdempotentCommit &&
		(!m_GameplayRevisionState.hasStagedPresentationAlias ||
		 m_GameplayRevisionState.iStagedPresentationTransactionSequence != result.iTransactionSequence ||
		 m_GameplayRevisionState.StagedPresentationAlias != result.CandidateRevision ||
		 result.ActiveRevision != result.CandidateRevision))
	{
		status = "Committed revision has no matching prepared presentation alias.";
		return false;
	}

	if (!isAlreadyActiveIdempotentCommit &&
		(nullptr == m_pStagedPresentationAdmission || !m_GameplayRevisionState.StagedPresentationReceipt.Is_Valid() ||
		 m_GameplayRevisionState.StagedPresentationReceipt.ServerGameplayRevision != result.CandidateRevision ||
		 !m_pStagedPresentationAdmission->Validate_StillCurrent(status)))
	{
		if (status.empty())
		{
			status = "Prepared presentation generation is no longer current.";
		}

		return false;
	}

	if (!isAlreadyActiveIdempotentCommit && !Is_PresentationRevisionAvailable(result.CandidateRevision))
	{
		if (m_GameplayRevisionState.AvailablePresentationAliases.size() >= MAX_PRESENTATION_ALIAS_GENERATIONS ||
			m_GameplayRevisionState.AvailablePresentationReceipts.size() >= MAX_PRESENTATION_ALIAS_GENERATIONS)
		{
			status = "Presentation generation bound was exceeded at commit.";
			return false;
		}

		m_GameplayRevisionState.AvailablePresentationAliases.push_back(result.CandidateRevision);
		m_GameplayRevisionState.AvailablePresentationReceipts.push_back(
			m_GameplayRevisionState.StagedPresentationReceipt);
	}

	if (matchesOutstanding)
	{
		m_GameplayRevisionState.hasOutstandingPrepareRequest = false;
		m_GameplayRevisionState.iOutstandingPrepareRequestSequence = 0u;
		m_GameplayRevisionState.OutstandingPrepareCandidateRevision = {};
	}

	if (!isAlreadyActiveIdempotentCommit)
	{
		Discard_StagedPresentationAlias();
	}

	status = result.strReason;

	return true;
}

// false 값을 m_GameplayRevisionState.hasStagedPresentationAlias에 기록한다.
void CNetworkManager::Discard_StagedPresentationAlias() noexcept
{
	m_GameplayRevisionState.hasStagedPresentationAlias = false;
	m_GameplayRevisionState.StagedPresentationAlias = {};
	m_GameplayRevisionState.iStagedPresentationTransactionSequence = 0u;
	m_GameplayRevisionState.iStagedPresentationLaneMask = 0u;
	m_GameplayRevisionState.StagedPresentationReceipt = {};
	m_pStagedPresentationAdmission.reset();
}

// 호출 위치 · CNetworkManager::Handle_DataRevisionResult
// m_GameplayRevisionState.strIsolationReason가 비어 있지 않은 경우 이 단계에서 반환한다. true 값을 m_GameplayRevisionState.isPresentationIsolated에 기록한다.
void CNetworkManager::Record_PresentationIsolation(
	const LostArk::Shared::GameplayDataRevision& revision, const string_view context)
{
	m_GameplayRevisionState.isPresentationIsolated = true;

	// 판단 1. m_GameplayRevisionState.strIsolationReason 갱신에 필요한 m_GameplayRevisionState의 조건을 먼저 확인한다.
	// !m_GameplayRevisionState.strIsolationReason.empty()인 경우에는 이 호출을 끝낸다.
	if (!m_GameplayRevisionState.strIsolationReason.empty())
	{
		return;
	}

	string revisionText = LostArk::Shared::Format_GameplayDataRevision(revision);

	m_GameplayRevisionState.strIsolationReason = string(context) + " requires unavailable presentation revision " +
												 (revisionText.empty() ? string("INVALID") : revisionText) +
												 "; the revision-dependent lane was isolated.";
}

// S2C_DATA_REVISION_PREPARE 본문을 reader에서 읽는다. 디코딩 실패나 뒤에 남은 바이트는 프로토콜 오류로 처리한다.
void CNetworkManager::Handle_DataRevisionPrepare(LostArk::Shared::CPacketReader& reader)
{
	S2C_DATA_REVISION_PREPARE prepare{};

	// 판단 1. response.iTransactionSequence 갱신은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!Read_Message(reader, prepare) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	C2S_DATA_REVISION_PREPARE_RESPONSE response{};
	response.iTransactionSequence = prepare.iTransactionSequence;
	response.CandidateRevision = prepare.CandidateRevision;
	response.iRequiredPresentationLaneMask = prepare.iRequiredPresentationLaneMask;
	string stageStatus;
	const bool staged = Stage_ByteIdenticalPresentationAlias(prepare, stageStatus);
	response.eStatus = staged ? DATA_REVISION_PREPARE_STATUS::READY : DATA_REVISION_PREPARE_STATUS::NACK;
	response.iPreparedPresentationLaneMask = staged ? prepare.iRequiredPresentationLaneMask : 0u;
	response.iFailedPresentationLaneMask = staged ? 0u : prepare.iRequiredPresentationLaneMask;
	/* Shared requires an empty reason for READY; diagnostics are carried only
	   on the local observation state. NACK preserves the exact admission
	   failure for the coordinator and Balance Tool. */
	response.strReason = staged ? string{} : stageStatus;
	m_GameplayRevisionState.iLatestTransactionSequence = prepare.iTransactionSequence;
	m_GameplayRevisionState.hasLatestPrepare = true;
	m_GameplayRevisionState.LatestPrepareBaseRevision = prepare.BaseRevision;
	m_GameplayRevisionState.LatestCandidateRevision = prepare.CandidateRevision;
	m_GameplayRevisionState.iLatestRequiredPresentationLaneMask = prepare.iRequiredPresentationLaneMask;
	m_GameplayRevisionState.eLatestPrepareResponse = response.eStatus;
	m_GameplayRevisionState.strLatestTransactionReason = stageStatus;

	if (staged)
	{
		m_GameplayRevisionState.hasRejectedPrepareAwaitingAbort = false;
		m_GameplayRevisionState.iRejectedPrepareTransactionSequence = 0u;
		m_GameplayRevisionState.RejectedPrepareBaseRevision = {};
		m_GameplayRevisionState.RejectedPrepareCandidateRevision = {};
	}
	else
	{
		/* NACK is not terminal: the coordinator broadcasts one matching
		   process-wide ABORT to every participant, including this rejector. */
		m_GameplayRevisionState.hasRejectedPrepareAwaitingAbort = true;
		m_GameplayRevisionState.iRejectedPrepareTransactionSequence = prepare.iTransactionSequence;
		m_GameplayRevisionState.RejectedPrepareBaseRevision = prepare.BaseRevision;
		m_GameplayRevisionState.RejectedPrepareCandidateRevision = prepare.CandidateRevision;
	}

	if (!Send_DataRevisionPrepareResponse(response))
	{
		const int sendError = m_iLastErrorCode.load();

		Fail_Protocol(0 != sendError ? sendError : WSAECONNABORTED);
		return;
	}
}

// S2C_DATA_REVISION_RESULT 본문을 reader에서 읽는다. 디코딩 실패나 뒤에 남은 바이트는 프로토콜 오류로 처리한다.
void CNetworkManager::Handle_DataRevisionResult(LostArk::Shared::CPacketReader& reader)
{
	S2C_DATA_REVISION_RESULT result{};

	// 판단 1. Commit_StagedPresentationAlias 호출은 Read_Message 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
	// 것으로 처리할 수 없다.
	if (!Read_Message(reader, result) || 0u != reader.Get_RemainingSize())
	{
		Fail_Protocol(WSAEINVAL);
		return;
	}

	string commitStatus;
	const bool presentationCommitted = Commit_StagedPresentationAlias(result, commitStatus);

	if (!presentationCommitted)
	{
		/* A conflicting result cannot advance the observed Server generation or
		   consume a legitimate local stage. Fail the connection before copying
		   any result fields into the Client revision state. */
		Fail_Protocol(WSAEINVAL);
		return;
	}

	m_GameplayRevisionState.iLatestTransactionSequence = result.iTransactionSequence;
	m_GameplayRevisionState.hasLatestResult = true;
	m_GameplayRevisionState.LatestCandidateRevision = result.CandidateRevision;
	m_GameplayRevisionState.eLatestResult = result.eResult;
	m_GameplayRevisionState.strLatestTransactionReason = commitStatus;

	if (DATA_REVISION_RESULT::COMMITTED == result.eResult)
	{
		m_GameplayRevisionState.ServerActiveRevision = result.ActiveRevision;

		if (!Is_PresentationRevisionAvailable(result.ActiveRevision))
		{
			Record_PresentationIsolation(result.ActiveRevision, "Committed Server revision");
		}
	}
}
