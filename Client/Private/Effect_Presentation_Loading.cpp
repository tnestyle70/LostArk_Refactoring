#include "Effect_Presentation_Internal.h"

// 로더가 요청한 작업의 시작, 진행, 완료와 취소를 담당한다.

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

// 제품 큐의 일반 우선순위 대상들을 자원 준비 큐에 등록하고 실패 이유를 상태에 남긴다.
bool_t CEffectPresentationService::Queue_ProductCues(const vector<ANIMATION_EFFECT_CUE>& Cues, string& strOutStatus)
{
	if (!m_Preparation.Queue_ProductCueTargets(Cues, false, nullptr, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	m_Preparation.strStatus = strOutStatus;

	return true;
}

// 우선순위 제품 큐의 준비 대상을 등록하고 이 경로에서 준비할 에셋 ID를 호출자에게 전달한다.
bool_t CEffectPresentationService::Queue_ProductCues_Priority(
	const vector<ANIMATION_EFFECT_CUE>& Cues, vector<string>& OutEffectAssetIds, string& strOutStatus)
{
	OutEffectAssetIds.clear();

	if (!m_Preparation.Queue_ProductCueTargets(Cues, true, &OutEffectAssetIds, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	m_Preparation.strStatus = strOutStatus;

	return true;
}

// Targets, OutEffectAssetIds, strOutStatus를 Queue_ProductCues_Priority에 넘긴다.
bool_t CEffectPresentationService::Queue_ProductTargets_Priority(
	const vector<string>& EffectAssetIds, vector<string>& OutEffectAssetIds, string& strOutStatus)
{
	vector<ANIMATION_EFFECT_CUE> Targets;
	Targets.reserve(EffectAssetIds.size());

	// 판단 1. Targets에 넣을 값은 EffectAssetIds의 각 항목에서 가져온다.
	for (const string& EffectAssetId : EffectAssetIds)
	{
		Targets.emplace_back();
		Targets.back().strEffectAssetId = EffectAssetId;
	}

	return Queue_ProductCues_Priority(Targets, OutEffectAssetIds, strOutStatus);
}

// 반환할 probe의 strBlockingFailure에 m_Preparation.RuntimePreparationBlockingStatus를 기록한다.
EFFECT_PRODUCT_PREWARM_TARGET_PROBE CEffectPresentationService::Get_ProductCuePreparationProbe(
	const vector<string>& EffectAssetIds)
{
	const uint64_t revision = CEffectCatalog::Get_RuntimeRevision();
	auto probe = m_Preparation.ProductPrewarmQueue.Get_TargetProbe(EffectAssetIds, revision);

	if (revision != 0u && m_Preparation.RuntimePreparationFailureRevision == revision &&
		probe.bCatalogRevisionCurrent && probe.iPendingCount != 0u)
	{
		probe.strBlockingFailure = m_Preparation.RuntimePreparationBlockingStatus;
	}

	return probe;
}

// 입력 EffectAssetId를 m_Preparation.ProductPrewarmQueue.Find_FailureReceipt에 전달한다.
string CEffectPresentationService::Get_ProductCuePreparationFailure(const string& EffectAssetId)
{
	const auto* failure = m_Preparation.ProductPrewarmQueue.Find_FailureReceipt(EffectAssetId);

	return failure ? failure->strRootMessage : string{};
}

// 호출 위치 · CEffectPresentationService::Advance_ProductCuePreparation
// 입력 iJobEpoch와 OwnedFront를 m_Preparation.ProductPrewarmQueue.Begin_LoadingFrame에 전달한다.
bool_t CEffectPresentationService::Begin_LoadingProductCuePreparation(
	const shared_ptr<CEffectLoadPreparationJob>& pJob,
	const uint64_t iJobEpoch,
	const vector<string>& EffectAssetIds,
	string& strOutStatus)
{
	const uint64_t iCatalogRevision = CEffectCatalog::Get_RuntimeRevision();

	// 판단 1. pJob의 멤버 Post_Command에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pJob || 0u == iJobEpoch || 0u == iCatalogRevision || pJob->Get_CurrentEpoch() != iJobEpoch ||
		pJob->Get_CurrentCatalogRevision() != iCatalogRevision)
	{
		strOutStatus = "Loading Product Effect job or catalog revision is invalid.";
		return false;
	}

	optional<EFFECT_LOAD_JOB_COMMAND> Displaced;

	if (EffectAssetIds.empty())
	{
		const EFFECT_LOAD_MAILBOX_POST_RESULT Posted =
			pJob->Post_Command(EFFECT_LOAD_JOB_COMMAND::Close(iJobEpoch, iCatalogRevision), Displaced, strOutStatus);

		return EFFECT_LOAD_MAILBOX_POST_RESULT::POSTED == Posted;
	}

	auto Batch = std::make_shared<EFFECT_PRODUCT_LOAD_STAGE_BATCH>();
	Batch->Targets.reserve(EffectAssetIds.size());

	// 판단 2. Batch->Targets에 넣을 값은 EffectAssetIds의 각 항목에서 가져온다.
	for (const string& EffectAssetId : EffectAssetIds)
	{
		EFFECT_PRODUCT_LOAD_STAGE_REQUEST Request;

		if (!CEffectCatalog::Capture_ProductLoadStageRequest(EffectAssetId, Request, strOutStatus))
		{
			return false;
		}

		Batch->Targets.push_back(std::move(Request));
	}

	if (!m_Preparation.ProductPrewarmQueue
			 .Claim_LoadingTargets(iJobEpoch, iCatalogRevision, EffectAssetIds, strOutStatus))
	{
		return false;
	}

	vector<string> OwnedEffectAssetIds;
	auto OwnedBatch = std::make_shared<EFFECT_PRODUCT_LOAD_STAGE_BATCH>();
	OwnedEffectAssetIds.reserve(Batch->Targets.size());
	OwnedBatch->Targets.reserve(Batch->Targets.size());
	set<string, std::less<>> UniqueOwnedIds;

	for (EFFECT_PRODUCT_LOAD_STAGE_REQUEST& Request : Batch->Targets)
	{
		// 판단 3. UniqueOwnedIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (m_Preparation.ProductPrewarmQueue.Get_LoadingOwnerEpoch(Request.strEffectAssetId) != iJobEpoch ||
			!UniqueOwnedIds.insert(Request.strEffectAssetId).second)
		{
			continue;
		}

		OwnedEffectAssetIds.push_back(Request.strEffectAssetId);
		OwnedBatch->Targets.push_back(std::move(Request));
	}

	if (OwnedEffectAssetIds.empty())
	{
		string ReleaseStatus;
		(void)m_Preparation.ProductPrewarmQueue.Release_LoadingOwner(
			iJobEpoch,
			EFFECT_PRODUCT_LOADING_OWNER_RELEASE::TERMINAL,
			ReleaseStatus);

		const EFFECT_LOAD_MAILBOX_POST_RESULT Posted =
			pJob->Post_Command(EFFECT_LOAD_JOB_COMMAND::Close(iJobEpoch, iCatalogRevision), Displaced, strOutStatus);

		return EFFECT_LOAD_MAILBOX_POST_RESULT::POSTED == Posted;
	}

	string OwnedFront;
	const EFFECT_PRODUCT_PREWARM_STEP_RESULT InitialStep =
		m_Preparation.ProductPrewarmQueue.Begin_LoadingFrame(iJobEpoch, OwnedFront);

	if (EFFECT_PRODUCT_PREWARM_STEP_RESULT::YIELDED != InitialStep &&
		EFFECT_PRODUCT_PREWARM_STEP_RESULT::READY != InitialStep)
	{
		string ReleaseStatus;
		(void)m_Preparation.ProductPrewarmQueue.Release_LoadingOwner(
			iJobEpoch,
			EFFECT_PRODUCT_LOADING_OWNER_RELEASE::STRUCTURAL_FAILURE,
			ReleaseStatus);
		strOutStatus = "Loading Product Effect owner has no consumable FIFO front.";
		return false;
	}

	const EFFECT_LOAD_MAILBOX_POST_RESULT Posted = pJob->Post_Command(
		EFFECT_LOAD_JOB_COMMAND::Accept_Discovery(
			iJobEpoch,
			iCatalogRevision,
			std::move(OwnedEffectAssetIds),
			std::move(OwnedBatch)),
		Displaced,
		strOutStatus);

	if (EFFECT_LOAD_MAILBOX_POST_RESULT::POSTED != Posted)
	{
		string ReleaseStatus;
		(void)m_Preparation.ProductPrewarmQueue.Release_LoadingOwner(
			iJobEpoch,
			EFFECT_PRODUCT_LOADING_OWNER_RELEASE::STRUCTURAL_FAILURE,
			ReleaseStatus);
		return false;
	}

	strOutStatus = "Started Loader-worker Product Effect resource staging.";
	m_Preparation.strStatus = strOutStatus;

	return true;
}

// 로딩 워커가 문서를 확인한 뒤 호출한다. 재생 시 필요한 카메라와 화면 효과, 비용과 재생 시간을 준비한다.
bool_t CEffectPresentationService::Prepare_ProductMetadata(
	ComPtr<ID3D11Device> pDevice,
	const EFFECT_PRODUCT_LOAD_STAGE_REQUEST& Request,
	EFFECT_PRODUCT_LOADING_TARGET_STAGE& Target,
	string& Error)
{
	// Engine::CProfilerScope profile(CGameInstance::Get().Get_Profiler(), "Effect.Prepare.Metadata");
	const EFFECT_SLOW_SCOPE_DIAGNOSTIC Timer{"V1.prepare.metadata", Request.strEffectAssetId, {}};
	const auto& Catalog = *Target.pCatalogStage;
	const auto& Document = *Catalog.pDocument;

	// 판단 1. 카메라 정보가 없는 경우에도 나머지 이펙트는 준비할 수 있다.
	if (Request.strEffectAssetId.ends_with(".restore"))
	{
		string CameraError;
		Target.bCameraReceiptValid = Stage_ProductCamera(
			Request.strEffectAssetId,
			Target.pCameraPreparation,
			CameraError,
			&Request.DocumentPath);
	}

	if (!Prepare_ProductScreenOverlayTemplateFromBinding(
			pDevice,
			Request.strEffectAssetId,
			Request.pScreenOverlayBinding,
			Target.pScreenOverlayTemplate,
			Error))
	{
		return false;
	}

	if (!Estimate_DocumentBudget(Document, Target.BudgetCost, Error))
	{
		return false;
	}

	if (!Try_ResolveProductPlaybackDuration(
			Document,
			Catalog.pVisualProjection,
			Target.fPlaybackDurationSeconds,
			Error))
	{
		return false;
	}

	return Apply_ProductScreenOverlayReceipt(
		Target.pScreenOverlayTemplate,
		Target.BudgetCost,
		Target.fPlaybackDurationSeconds,
		Error);
}

// 작업을 취소하면 결과함이 비워진다. 먼저 원인을 한 번 기록하고 작업자에게 취소를 전달한다.
void CEffectPresentationService::Cancel_LoadingResult(
	const shared_ptr<CEffectLoadPreparationJob>& pJob,
	uint64_t iJobEpoch,
	EFFECT_LOAD_JOB_RESULT& WorkerResult,
	const string& Status)
{
	EFFECT_LOAD_FAILURE_RECEIPT Failure;
	Failure.iJobEpoch = iJobEpoch;
	Failure.iCatalogRevision = pJob->Get_CurrentCatalogRevision();
	Failure.strEffectAssetId = WorkerResult.strEffectAssetId;
	Failure.iRootCode = WorkerResult.Failure.has_value() ? WorkerResult.Failure->iRootCode : E_FAIL;
	Failure.strRootMessage = Status.empty() ? "Product Effect loading commit failed without a diagnostic." : Status;

	// 판단 1. 취소하면 대기 중인 결과가 사라진다. 먼저 최초 원인과 자산·버전을 보관하고, 같은 실패 뒤에 발생하는 추가 오류로 첫 진단을 덮지 않는다.
	if (pJob->Record_FirstFailure(Failure))
	{
		try
		{
			Write_EffectFailureDiagnostic(
				"V1.loading.structural",
				"epoch=" + std::to_string(Failure.iJobEpoch) + " revision=" + std::to_string(Failure.iCatalogRevision) +
					" asset=" + Failure.strEffectAssetId + " hr=" + std::to_string(Failure.iRootCode) +
					" reason=" + Failure.strRootMessage);
		}
		catch (...)
		{
		}
	}

	// 판단 2. 작업자가 깨어나기 전에 메인의 참조를 먼저 놓아 교체된 자원을 작업자에서 해제한다.
	WorkerResult.pImmutablePayload.reset();

	// 판단 3. 플레이 도중 맡긴 작업이면 해당 큐 선두를 먼저 실패로 확정한다. 그래야 다음 프레임의 재정렬이 실패한 대상을 다른 항목으로 바꾸지 않는다.
	if (pJob == m_Preparation.RuntimePreparationJob)
	{
		m_Preparation.RuntimePreparationFailureStatus = Failure.strRootMessage;
		// 다음 프레임이 대상을 재정렬하기 전에 현재 큐의 선두를 확정한다.
		m_Preparation.Fail_RuntimePreparationBatch(
			m_Preparation.RuntimePreparationEffectIds,
			pJob->Get_CurrentCatalogRevision(),
			E_FAIL,
			Failure.strRootMessage);
		m_Preparation.RuntimePreparationWorker.Cancel_Pending();
	}

	m_Preparation.strStatus = Failure.strRootMessage;
	string ReleaseStatus;
	(void)m_Preparation.ProductPrewarmQueue.Release_LoadingOwner(
		iJobEpoch,
		EFFECT_PRODUCT_LOADING_OWNER_RELEASE::STRUCTURAL_FAILURE,
		ReleaseStatus);

	// 판단 4. 준비 큐의 소유권을 반납한 후에도 작업자가 명령을 받을 수 있을 때만 마지막 취소 명령을 보낸다.
	if (!pJob->Is_Cancelled() && !pJob->Is_Closed())
	{
		optional<EFFECT_LOAD_JOB_COMMAND> Displaced;
		string CancelStatus;
		(void)pJob->Post_Command(
			EFFECT_LOAD_JOB_COMMAND::Cancel(iJobEpoch, pJob->Get_CurrentCatalogRevision()),
			Displaced,
			CancelStatus);
	}
}

// 마지막 결과를 받았을 때만 큐를 반환하고 작업자에게 종료를 알린다.
bool_t CEffectPresentationService::Finish_LoadingBatch(
	CEffectLoadPreparationJob& Job, const EFFECT_LOAD_JOB_RESULT& Result, string& Error)
{
	if (!m_Preparation.ProductPrewarmQueue
			 .Release_LoadingOwner(Result.iJobEpoch, EFFECT_PRODUCT_LOADING_OWNER_RELEASE::TERMINAL, Error))
	{
		return false;
	}

	optional<EFFECT_LOAD_JOB_COMMAND> Displaced;

	return EFFECT_LOAD_MAILBOX_POST_RESULT::POSTED ==
		   Job.Post_Command(
			   EFFECT_LOAD_JOB_COMMAND::Close(Result.iJobEpoch, Result.iCatalogRevision),
			   Displaced,
			   Error);
}

// 개별 파일 오류도 큐에서 한 건 소비한다. 다른 이펙트의 준비는 계속한다.
bool_t CEffectPresentationService::Skip_LoadingEffect(const EFFECT_LOAD_JOB_RESULT& Result, string& Status)
{
	const auto& Cause = *Result.Failure;
	EFFECT_PRODUCT_PREWARM_FAILURE_RECEIPT Failure;
	Failure.iCatalogRevision = Result.iCatalogRevision;
	Failure.iJobEpoch = Result.iJobEpoch;
	Failure.strEffectAssetId = Result.strEffectAssetId;
	Failure.iRootCode = Cause.iRootCode;
	Failure.strRootMessage = Cause.strRootMessage;

	EFFECT_PRODUCT_PREWARM_FRONT_COMMIT_TOKEN Token;

	if (!m_Preparation.ProductPrewarmQueue.Prevalidate_Front(
			Result.strEffectAssetId,
			Result.iCatalogRevision,
			Result.iJobEpoch,
			false,
			&Failure,
			Token,
			Status))
	{
		return false;
	}

	try
	{
		Write_EffectFailureDiagnostic(
			"V1.loading",
			"asset=" + Result.strEffectAssetId + " hr=" + std::to_string(Failure.iRootCode) +
				" reason=" + Failure.strRootMessage);
	}
	catch (...)
	{
	}

	Status = Result.strEffectAssetId + ": " + Failure.strRootMessage;
	m_Preparation.ProductPrewarmQueue.Commit_PrevalidatedFront(std::move(Token));

	return true;
}

// 문서를 먼저 등록한다. 렌더러가 같은 문서를 받을 수 없으면 이번에 추가한 문서만 되돌린다.
bool_t CEffectPresentationService::Register_LoadingResources(
	const EFFECT_PRODUCT_LOADING_TARGET_STAGE& Effect, string& Error)
{
	shared_ptr<const EFFECT_DOCUMENT_DESC> Document;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> Projection;
	EFFECT_PRODUCT_LOAD_COMMIT_RECEIPT Receipt;

	// 판단 1. 렌더러가 참조할 문서와 투영을 카탈로그에서 먼저 확정한다. 여기서 받은 복구 정보는 뒤 단계가 실패했을 때 이번 등록만 취소하는 데 쓰인다.
	if (!CEffectCatalog::Commit_ProductLoadStage(Effect.pCatalogStage, Receipt, Document, Projection, Error))
	{
		return false;
	}

	if (!Document || Document != Effect.pCatalogStage->pDocument ||
		Projection != Effect.pCatalogStage->pVisualProjection)
	{
		Error = "The committed effect document changed.";
	}
	else if (CEffectDocumentRenderer::Commit_VisualProgramTargetStage(Effect.pRendererStage, Error))
	{
		return true;
	}

	string RollbackError;

	// 판단 1-1. 문서 객체가 달라졌거나 렌더러가 등록을 거절하면 카탈로그도 되돌린다. 복구 자체가 실패했을 때에는 그 원인이 최종 진단이다.
	if (!CEffectCatalog::Rollback_ProductLoadStage(std::move(Receipt), RollbackError))
	{
		Error = RollbackError.empty() ? "Effect catalog rollback failed." : std::move(RollbackError);
	}

	return false;
}

// 타 스레드에서 준비한 문서와 재질이 현재 처리할 대상에 속하는지 등록 직전에 대조한다.
bool_t CEffectPresentationService::Commit_LoadingEffect(const EFFECT_LOAD_JOB_RESULT& Result, string& Status)
{
	const auto* Staged = static_cast<const EFFECT_PRODUCT_LOADING_TARGET_STAGE*>(Result.pImmutablePayload.get());

	if (nullptr == Staged || nullptr == Staged->pCatalogStage || nullptr == Staged->pRendererStage ||
		nullptr == Staged->pCatalogStage->pDocument ||
		Staged->pCatalogStage->Request.iCatalogRevision != Result.iCatalogRevision ||
		Staged->pCatalogStage->Request.strEffectAssetId != Result.strEffectAssetId ||
		Staged->pCatalogStage->pDocument->strEffectAssetId != Result.strEffectAssetId ||
		(nullptr != Staged->pCatalogStage->pVisualProjection &&
		 Staged->pCatalogStage->pVisualProjection->Get_DocumentShared().get() !=
			 Staged->pCatalogStage->pDocument.get()))
	{
		Status = "Invalid effect preparation result.";
		return false;
	}

	PRODUCT_TARGET_RECEIPT_COMMIT Receipts;

	if (!Build_ProductTargetReceiptCommit(Result.strEffectAssetId, *Staged, Receipts, Status))
	{
		return false;
	}

	// 성공 표시용 문자열도 등록 전에 준비한다. 등록이 끝나면 자원과 큐를 함께 확정한다.
	string Prepared = "Prepared Loader-worker staged Product Effect " + Result.strEffectAssetId;
	EFFECT_PRODUCT_PREWARM_FRONT_COMMIT_TOKEN Token;

	// 판단 1. 지금 반영할 자산이 큐의 선두이고 세대와 버전도 맞는지 먼저 예약한다. GPU 자원 등록만 성공하고 다른 대상의 큐 기록이 완료되는 일을 막는다.
	if (!m_Preparation.ProductPrewarmQueue.Prevalidate_Front(
			Result.strEffectAssetId,
			Result.iCatalogRevision,
			Result.iJobEpoch,
			true,
			nullptr,
			Token,
			Status))
	{
		return false;
	}

	// 판단 1-1. 카탈로그와 렌더러가 함께 등록되지 않으면 선두 예약을 해제한다. 성공한 경우에만 준비 영수증과 큐의 진행 상태를 확정한다.
	if (!Register_LoadingResources(*Staged, Status))
	{
		string AbortError;

		if (!m_Preparation.ProductPrewarmQueue.Abort_PrevalidatedFront(std::move(Token), AbortError))
		{
			Status = std::move(AbortError);
		}

		return false;
	}

	Commit_ProductTargetReceipts(std::move(Receipts));
	m_Preparation.ProductPrewarmQueue.Commit_PrevalidatedFront(std::move(Token));
	Status.swap(Prepared);

	return true;
}

bool_t CEffectPresentationService::Apply_LoadingResult(
	CEffectLoadPreparationJob& Job, EFFECT_LOAD_JOB_RESULT& Result, string& Status)
{
	// Engine::CProfilerScope commitProfile(CGameInstance::Get().Get_Profiler(), "Effect.Prepare.Commit");
	const EFFECT_SLOW_SCOPE_DIAGNOSTIC Timer{"V1.prepare.commit", Result.strEffectAssetId, {}};

	// 판단 1. ACK를 보낸 직후 작업자가 다음 결과를 보낼 수 있다. 필요한 메모리는 등록 전에 확보한다.
	auto Ack =
		EFFECT_LOAD_JOB_COMMAND::Target_CommitAck(Result.iJobEpoch, Result.iCatalogRevision, Result.strEffectAssetId);
	optional<EFFECT_LOAD_JOB_COMMAND> Displaced;
	string AckError;
	AckError.reserve(128u);

	const bool_t bApplied = Result.Failure ? Skip_LoadingEffect(Result, Status) : Commit_LoadingEffect(Result, Status);

	if (!bApplied)
	{
		return false;
	}

	Result.pImmutablePayload.reset();

	if (EFFECT_LOAD_MAILBOX_POST_RESULT::POSTED != Job.Post_Command(std::move(Ack), Displaced, AckError))
	{
		Status = AckError.empty() ? "Effect acknowledgement failed." : std::move(AckError);
		return false;
	}

	return true;
}

// 메인은 프레임마다 최대 한 건만 반영한다. 순서를 양보한 프레임은 결과를 꺼내지 않는다.
void CEffectPresentationService::Advance_LoadingProductCuePreparation(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const shared_ptr<CEffectLoadPreparationJob>& pJob,
	const uint64_t iJobEpoch)
{
	if (nullptr == pDevice || nullptr == pContext || nullptr == pJob || 0u == iJobEpoch ||
		pJob->Get_CurrentEpoch() != iJobEpoch)
	{
		return;
	}

	if (pJob->Get_PendingResultCount() == 0u)
	{
		return;
	}

	string EffectId;
	const auto Step = m_Preparation.ProductPrewarmQueue.Begin_LoadingFrame(iJobEpoch, EffectId);

	// 판단 1. 큐가 이번 프레임의 반영 순서를 양보했으면 워커의 결과를 꺼내지 않는다. 다음 프레임에도 같은 대상과 결과를 짝지을 수 있다.
	if (EFFECT_PRODUCT_PREWARM_STEP_RESULT::YIELDED == Step)
	{
		return;
	}

	EFFECT_LOAD_JOB_RESULT Result;

	if (!pJob->Try_Pop_Result(Result))
	{
		return;
	}

	const uint64_t iRevision = CEffectCatalog::Get_RuntimeRevision();

	// 판단 2. 큐에서 꺼낸 결과의 작업 세대와 카탈로그 버전을 현재 값에 대조한다. 교체된 버전의 문서를 등록할 수 없으므로 불일치는 작업 전체를 취소한다.
	if (!Result.Is_Valid() || Result.iJobEpoch != iJobEpoch || Result.iCatalogRevision != iRevision ||
		pJob->Get_CurrentCatalogRevision() != iRevision)
	{
		Cancel_LoadingResult(pJob, iJobEpoch, Result, "Stale or invalid effect loading result.");
		return;
	}

	string Status;

	// 판단 3. 모든 대상의 반영이 끝났다는 결과는 개별 자산이 아니다. 큐를 반납하고 작업자를 닫는 절차로 보내며, 대상 ID 정렬 검사는 개별 결과에서만 한다.
	if (EFFECT_LOAD_JOB_RESULT_KIND::EPOCH_STAGE_COMPLETE == Result.eKind)
	{
		if (!Finish_LoadingBatch(*pJob, Result, Status))
		{
			Cancel_LoadingResult(pJob, iJobEpoch, Result, Status);
		}

		return;
	}

	if (EFFECT_LOAD_JOB_RESULT_KIND::TARGET_STAGED != Result.eKind || Result.strEffectAssetId.empty())
	{
		Cancel_LoadingResult(
			pJob,
			iJobEpoch,
			Result,
			Result.Failure ? Result.Failure->strRootMessage : "Unknown effect loading result.");
		return;
	}

	if (EFFECT_PRODUCT_PREWARM_STEP_RESULT::READY != Step || EffectId != Result.strEffectAssetId)
	{
		Cancel_LoadingResult(pJob, iJobEpoch, Result, "Unexpected effect loading order.");
		return;
	}

	if (!Apply_LoadingResult(*pJob, Result, Status))
	{
		Cancel_LoadingResult(pJob, iJobEpoch, Result, Status);
		return;
	}

	m_Preparation.strStatus.swap(Status);
}

// 호출 위치 · CEffectPresentationService::Drain_RuntimePreparationForLoading
// pJob가 null인 경우 또는 0u 값이 iJobEpoch와 같은 경우 이 단계에서 반환한다. 입력 iJobEpoch와 EFFECT_PRODUCT_LOADING_OWNER_RELEASE::CANCELLED, ReleaseStatus를 m_Preparation.ProductPrewarmQueue.Release_LoadingOwner에 전달한다.
void CEffectPresentationService::Cancel_LoadingProductCuePreparation(
	const shared_ptr<CEffectLoadPreparationJob>& pJob, const uint64_t iJobEpoch)
{
	if (nullptr == pJob || 0u == iJobEpoch)
	{
		return;
	}

	// 판단 1. 취소하려는 작업이 현재 서비스가 보유한 것인지 가른 뒤 종료·취소 상태를 확인한다. 다른 작업 세대로 이 요청을 보내지 않는다.
	if (pJob == m_Preparation.RuntimePreparationJob)
	{
		m_Preparation.RuntimePreparationWorker.Cancel_Pending();
	}

	string ReleaseStatus;
	(void)m_Preparation.ProductPrewarmQueue.Release_LoadingOwner(
		iJobEpoch,
		EFFECT_PRODUCT_LOADING_OWNER_RELEASE::CANCELLED,
		ReleaseStatus);

	if (pJob->Is_Cancelled() || pJob->Is_Closed())
	{
		return;
	}

	optional<EFFECT_LOAD_JOB_COMMAND> Displaced;
	string CancelStatus;
	(void)pJob->Post_Command(
		EFFECT_LOAD_JOB_COMMAND::Cancel(iJobEpoch, pJob->Get_CurrentCatalogRevision()),
		Displaced,
		CancelStatus);
}

// strEffectAssetId를 키로 m_Preparation.ProductEffectPlaybackDurations에서 대응 항목을 찾는다.
bool_t CEffectPresentationService::Try_Get_PreparedProductDurationSeconds(
	const string& strEffectAssetId, f32_t& fOutDurationSeconds)
{
	fOutDurationSeconds = 0.f;

	const uint64_t iCatalogRevision = CEffectCatalog::Get_RuntimeRevision();

	if (strEffectAssetId.empty() || 0u == iCatalogRevision ||
		m_Preparation.ProductPrewarmQueue.Get_CatalogRevision() != iCatalogRevision ||
		!m_Preparation.ProductPrewarmQueue.Is_Prepared(strEffectAssetId))
	{
		return false;
	}

	const auto Duration = m_Preparation.ProductEffectPlaybackDurations.find(strEffectAssetId);

	// 판단 1. Duration->second가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (m_Preparation.ProductEffectPlaybackDurations.end() == Duration || !std::isfinite(Duration->second) ||
		Duration->second < 0.f)
	{
		return false;
	}

	fOutDurationSeconds = Duration->second;

	return true;
}

NS_END
