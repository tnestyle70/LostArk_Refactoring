#include "Effect_Presentation_Internal.h"

// 실행 중 변경한 문서와 리소스를 준비하고 기존 대상과 교체한다.

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

// 1u, std::memory_order_relaxed를 m_Preparation.NextProductPreparationEpoch의 fetch_add에 넘겨 그 결과를 반환한다.
uint64_t CEffectPresentationService::Allocate_ProductPreparationEpoch()
{
	return m_Preparation.NextProductPreparationEpoch.fetch_add(1u, std::memory_order_relaxed);
}

// true 값을 m_Preparation.RuntimePreparationAbandoned에 기록한다. Cancel_LoadingProductCuePreparation에 m_Preparation.RuntimePreparationJob, m_Preparation.RuntimePreparationEpoch를 인자로 전달한다.
bool_t CEffectPresentationService::Drain_RuntimePreparationForLoading()
{
	if (!m_Preparation.RuntimePreparationJob)
	{
		return m_Preparation.RuntimePreparationWorker.Is_Done();
	}

	m_Preparation.RuntimePreparationAbandoned = true;
	Cancel_LoadingProductCuePreparation(m_Preparation.RuntimePreparationJob, m_Preparation.RuntimePreparationEpoch);

	if (!m_Preparation.RuntimePreparationWorker.Is_Done())
	{
		return false;
	}

	m_Preparation.RuntimePreparationJob.reset();
	m_Preparation.RuntimePreparationEpoch = 0u;
	m_Preparation.RuntimePreparationEffectIds.clear();
	m_Preparation.RuntimePreparationFailureStatus.clear();
	m_Preparation.RuntimePreparationAbandoned = false;

	return true;
}

// m_Preparation.RuntimePreparationFailureRevision 값이 iCatalogRevision와 같은 경우 이 단계에서 반환한다. EffectIds의 내용을 m_Preparation.RuntimePreparationEffectIds로 이동해 보관한다. 입력 pDevice와 pContext, job를 m_Preparation.RuntimePreparationWorker.Submit에 전달한다.
void CEffectPresentationService::Advance_ProductCuePreparation(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	// Engine::CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Prewarm.Advance");
	const shared_ptr<const CEffectMaterialProgramRegistry> MaterialProgramRegistry =
		CEffectCatalog::Acquire_MaterialProgramRegistry();
	const uint64_t iCatalogRevision =
		nullptr == MaterialProgramRegistry ? 0u : MaterialProgramRegistry->Get_CatalogRevision();

	if (nullptr == pDevice || nullptr == pContext || 0u == iCatalogRevision)
	{
		m_Preparation.strStatus = "Product Effect incremental prewarm has invalid frame arguments.";
		return;
	}

	if (m_Preparation.RuntimePreparationJob)
	{
		if (m_Preparation.RuntimePreparationJob->Get_CurrentCatalogRevision() != iCatalogRevision ||
			CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::LOADING))
		{
			m_Preparation.RuntimePreparationAbandoned = true;
			Cancel_LoadingProductCuePreparation(
				m_Preparation.RuntimePreparationJob,
				m_Preparation.RuntimePreparationEpoch);
		}
		else if (!m_Preparation.RuntimePreparationAbandoned)
		{
			Advance_LoadingProductCuePreparation(
				pDevice,
				pContext,
				m_Preparation.RuntimePreparationJob,
				m_Preparation.RuntimePreparationEpoch);
		}

		if (!m_Preparation.RuntimePreparationWorker.Is_Done())
		{
			return;
		}

		if (!m_Preparation.RuntimePreparationAbandoned && (FAILED(m_Preparation.RuntimePreparationWorker.Result()) ||
														   !m_Preparation.RuntimePreparationJob->Is_Closed()))
		{
			const string failure = m_Preparation.RuntimePreparationFailureStatus.empty()
									   ? "Product Effect preparation worker failed: HRESULT " +
											 std::to_string(m_Preparation.RuntimePreparationWorker.Result())
									   : m_Preparation.RuntimePreparationFailureStatus;

			m_Preparation.strStatus = failure;
			m_Preparation.Fail_RuntimePreparationBatch(
				m_Preparation.RuntimePreparationEffectIds,
				iCatalogRevision,
				m_Preparation.RuntimePreparationWorker.Result(),
				failure);
			Cancel_LoadingProductCuePreparation(
				m_Preparation.RuntimePreparationJob,
				m_Preparation.RuntimePreparationEpoch);
		}

		m_Preparation.RuntimePreparationJob.reset();
		m_Preparation.RuntimePreparationEpoch = 0u;
		m_Preparation.RuntimePreparationEffectIds.clear();
		m_Preparation.RuntimePreparationFailureStatus.clear();
		m_Preparation.RuntimePreparationAbandoned = false;
	}

	if (m_Preparation.RuntimePreparationFailureRevision == iCatalogRevision)
	{
		return;
	}

	// The Loading owner already has its own worker and exact target-set gate.
	if (CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::LOADING))
	{
		return;
	}

	if (m_Preparation.ProductPrewarmQueue.Get_CatalogRevision() != iCatalogRevision)
	{
		const vector<string> PreviousTargets(
			m_Preparation.ProductPrewarmQueue.Get_Targets().begin(),
			m_Preparation.ProductPrewarmQueue.Get_Targets().end());
		vector<string> CurrentTargets;
		CurrentTargets.reserve(PreviousTargets.size());

		// 판단 1. CurrentTargets에 넣을 값은 PreviousTargets의 각 항목에서 가져온다.
		for (const string& EffectId : PreviousTargets)
		{
			if (CEffectCatalog::Contains(EffectId))
			{
				CurrentTargets.push_back(EffectId);
			}
		}

		m_Preparation.ProductPrewarmQueue.Reset_ForCatalogRevision(iCatalogRevision);
		m_Preparation.ProductEffectBudgetCosts.clear();
		m_Preparation.ProductEffectPlaybackDurations.clear();
		m_Preparation.ProductScreenOverlayTemplates.clear();
		string QueueStatus;

		if (!m_Preparation.ProductPrewarmQueue.Enqueue(CurrentTargets, QueueStatus))
		{
			m_Preparation.strStatus = QueueStatus;
			return;
		}
	}

	string EffectId;
	const EFFECT_PRODUCT_PREWARM_STEP_RESULT Step = m_Preparation.ProductPrewarmQueue.Begin_Frame(EffectId);

	if (EFFECT_PRODUCT_PREWARM_STEP_RESULT::IDLE == Step || EFFECT_PRODUCT_PREWARM_STEP_RESULT::YIELDED == Step)
	{
		return;
	}

	if (EFFECT_PRODUCT_PREWARM_STEP_RESULT::READY != Step || EffectId.empty())
	{
		m_Preparation.strStatus = "Product Effect incremental prewarm queue is invalid.";
		return;
	}

	vector<string> EffectIds = m_Preparation.ProductPrewarmQueue.Collect_PendingFrontTargets(
		CLoading_Effect::PRODUCT_PREPARATION_WINDOW_CAPACITY);

	if (EffectIds.empty() || EffectIds.front() != EffectId)
	{
		m_Preparation.strStatus = "Product Effect pending window does not match the FIFO front.";
		return;
	}

	const uint64_t epoch = Allocate_ProductPreparationEpoch();
	auto job = std::make_shared<CEffectLoadPreparationJob>();
	string status;

	if (epoch == 0u || !job->Open(epoch, iCatalogRevision, status) ||
		!Begin_LoadingProductCuePreparation(job, epoch, EffectIds, status))
	{
		m_Preparation.strStatus = "Product Effect preparation could not start: " + status;
		m_Preparation.Fail_RuntimePreparationBatch(EffectIds, iCatalogRevision, E_FAIL, m_Preparation.strStatus);
		Cancel_LoadingProductCuePreparation(job, epoch);
		return;
	}

	if (!m_Preparation.RuntimePreparationWorker.Submit(pDevice, pContext, job))
	{
		m_Preparation.strStatus = "Product Effect preparation worker could not be started.";
		m_Preparation.Fail_RuntimePreparationBatch(EffectIds, iCatalogRevision, E_FAIL, m_Preparation.strStatus);
		Cancel_LoadingProductCuePreparation(job, epoch);
		return;
	}

	m_Preparation.RuntimePreparationEpoch = epoch;
	m_Preparation.RuntimePreparationEffectIds = std::move(EffectIds);
	m_Preparation.RuntimePreparationFailureStatus.clear();
	m_Preparation.RuntimePreparationAbandoned = false;
	m_Preparation.RuntimePreparationJob = std::move(job);
}

// 호출 위치 · CEffectPresentationService::Reload_SelectedProductEffect
// StagedPrewarmQueue의 내용을 m_Preparation.ProductPrewarmQueue로 이동해 보관한다. 입력 strEffectAssetId와 iCatalogRevision, true를 Prepare_ProductCamera에 전달한다.
bool_t CEffectPresentationService::Replace_ProductPreparedTarget(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint64_t iCatalogRevision,
	const string& strEffectAssetId,
	shared_ptr<const EFFECT_DOCUMENT_DESC> pDocument,
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProgramProjection,
	string& strOutStatus)
{
	const shared_ptr<const CEffectMaterialProgramRegistry> MaterialProgramRegistry =
		CEffectCatalog::Acquire_MaterialProgramRegistry();

	// 판단 1-1. 교체할 문서의 자산 ID와 해당 리비전의 레지스트리·활성 예열 큐를 대조한다.
	// 투영이 다른 문서를 가리키거나 장치가 없으면 선택한 준비본 교체를 시작하지 않는다.
	if (nullptr == pDevice || nullptr == pContext || 0u == iCatalogRevision || strEffectAssetId.empty() ||
		nullptr == pDocument || nullptr == MaterialProgramRegistry ||
		MaterialProgramRegistry->Get_CatalogRevision() != iCatalogRevision ||
		pDocument->strEffectAssetId != strEffectAssetId || CEffectCatalog::Get_RuntimeRevision() != iCatalogRevision ||
		m_Preparation.ProductPrewarmQueue.Get_CatalogRevision() != iCatalogRevision ||
		(nullptr != pVisualProgramProjection &&
		 (!pVisualProgramProjection->Is_Valid() || pVisualProgramProjection->Get_EffectAssetId() != strEffectAssetId ||
		  pVisualProgramProjection->Get_DocumentShared().get() != pDocument.get())))
	{
		strOutStatus = "Selected Effect prepared replacement arguments are invalid.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	shared_ptr<const CEffectScreenOverlayPresentation> CandidateScreenOverlayTemplate;

	if (!Prepare_ProductScreenOverlayTemplate(pDevice, strEffectAssetId, CandidateScreenOverlayTemplate, strOutStatus))
	{
		strOutStatus =
			"Selected Effect screen-overlay preparation failed for " + strEffectAssetId + ": " + strOutStatus;
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	EFFECT_SCENE_BUDGET_COST CandidateBudget;

	if (!Estimate_DocumentBudget(*pDocument, CandidateBudget, strOutStatus))
	{
		strOutStatus = "Selected Effect budget admission failed for " + strEffectAssetId + ": " + strOutStatus;
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	f32_t fCandidatePlaybackDurationSeconds = 0.f;

	// 판단 1. Apply_ProductScreenOverlayReceipt도 fCandidatePlaybackDurationSeconds를 사용하므로 먼저
	// Try_ResolveProductPlaybackDuration의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Try_ResolveProductPlaybackDuration(
			*pDocument,
			pVisualProgramProjection,
			fCandidatePlaybackDurationSeconds,
			strOutStatus))
	{
		strOutStatus = "Selected Effect duration preparation failed for " + strEffectAssetId + ": " + strOutStatus;
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (!Apply_ProductScreenOverlayReceipt(
			CandidateScreenOverlayTemplate,
			CandidateBudget,
			fCandidatePlaybackDurationSeconds,
			strOutStatus))
	{
		strOutStatus = "Selected Effect screen-overlay receipt failed for " + strEffectAssetId + ": " + strOutStatus;
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	CEffectProductPrewarmQueue StagedPrewarmQueue = m_Preparation.ProductPrewarmQueue;
	string QueueStatus;

	if (!StagedPrewarmQueue.Commit_HotReloadPrepared(strEffectAssetId, QueueStatus))
	{
		strOutStatus = QueueStatus;
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	auto StagedBudgetCosts = m_Preparation.ProductEffectBudgetCosts;
	StagedBudgetCosts.insert_or_assign(strEffectAssetId, CandidateBudget);

	auto StagedPlaybackDurations = m_Preparation.ProductEffectPlaybackDurations;
	StagedPlaybackDurations.insert_or_assign(strEffectAssetId, fCandidatePlaybackDurationSeconds);

	auto StagedScreenOverlayTemplates = m_Preparation.ProductScreenOverlayTemplates;

	if (nullptr != CandidateScreenOverlayTemplate)
	{
		StagedScreenOverlayTemplates.insert_or_assign(strEffectAssetId, std::move(CandidateScreenOverlayTemplate));
	}
	else
	{
		StagedScreenOverlayTemplates.erase(strEffectAssetId);
	}

	if (!CEffectDocumentRenderer::Replace_VisualProgramTarget(
			std::move(pDevice),
			std::move(pContext),
			iCatalogRevision,
			{strEffectAssetId, std::move(pDocument), std::move(pVisualProgramProjection), MaterialProgramRegistry},
			strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	m_Preparation.ProductPrewarmQueue = std::move(StagedPrewarmQueue);
	m_Preparation.ProductEffectBudgetCosts = std::move(StagedBudgetCosts);
	m_Preparation.ProductEffectPlaybackDurations = std::move(StagedPlaybackDurations);
	m_Preparation.ProductScreenOverlayTemplates = std::move(StagedScreenOverlayTemplates);
	Prepare_ProductCamera(strEffectAssetId, iCatalogRevision, true);
	m_Preparation.strStatus = strOutStatus;

	return true;
}

// 입력 strOutStatus와 Candidate를 CEffectCatalog::Commit_DebugDirectAuthoredReplacement에 전달한다.
bool_t CEffectPresentationService::Reload_SelectedProductEffect(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const string& strEffectAssetId,
	const std::filesystem::path& AuthoredPath,
	string& strOutStatus)
{
	shared_ptr<const EFFECT_DEBUG_DIRECT_AUTHORED_REPLACEMENT> Candidate;

	if (!CEffectCatalog::Stage_DebugDirectAuthoredReplacement(strEffectAssetId, AuthoredPath, Candidate, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	// 판단 1. Candidate의 멤버 Get_RuntimeRevision에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == Candidate || Candidate->Get_EffectAssetId() != strEffectAssetId ||
		Candidate->Get_RuntimeRevision() == 0u || nullptr == Candidate->Get_DocumentShared() ||
		Candidate->Get_DocumentShared()->strEffectAssetId != strEffectAssetId)
	{
		strOutStatus = "Selected Effect catalog replacement candidate is invalid.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (!CEffectCatalog::Commit_DebugDirectAuthoredReplacement(Candidate, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	string ReplaceStatus;

	if (Replace_ProductPreparedTarget(
			std::move(pDevice),
			std::move(pContext),
			Candidate->Get_RuntimeRevision(),
			Candidate->Get_EffectAssetId(),
			Candidate->Get_DocumentShared(),
			Candidate->Get_VisualProjection(),
			ReplaceStatus))
	{
		strOutStatus = "Hot reloaded selected Effect for subsequent spawns: " + strEffectAssetId + ". " + ReplaceStatus;
		m_Preparation.strStatus = strOutStatus;
		return true;
	}

	string RestoreStatus;
	const bool_t bRestored = CEffectCatalog::Restore_DebugDirectAuthoredReplacement(Candidate, RestoreStatus);
	strOutStatus = "Selected Effect GPU replacement failed: " + ReplaceStatus;

	if (!bRestored)
	{
		strOutStatus += " Catalog rollback also failed: " + RestoreStatus;
	}
	else
	{
		strOutStatus += " Previous catalog document and prepared target were preserved.";
	}

	m_Preparation.strStatus = strOutStatus;

	return false;
}

NS_END
