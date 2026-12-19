#include "Effect_Presentation_Internal.h"

// 큐의 한 항목을 재생 가능한 리소스로 준비한 뒤 같은 세대의 캐시에 반영한다.
NS_BEGIN(EffectPresentationPrivate)

// 호출 위치 · Fail_RuntimePreparationBatch
// Client::Write_EffectFailureDiagnostic에 "V1.prepare"를 인자로 전달한다.
void PRODUCT_PREPARATION_STATE::Fail_RuntimePreparationTarget(
	const string& effectId, const uint64_t revision, const HRESULT result, const string& status)
{
	if (revision != ProductPrewarmQueue.Get_CatalogRevision() || ProductPrewarmQueue.Is_Prepared(effectId) ||
		ProductPrewarmQueue.Find_FailureReceipt(effectId))
	{
		return;
	}

	Client::EFFECT_PRODUCT_PREWARM_FAILURE_RECEIPT failure;
	failure.iCatalogRevision = revision;
	failure.iJobEpoch = ProductPrewarmQueue.Get_LoadingOwnerEpoch(effectId);
	failure.strEffectAssetId = effectId;
	failure.iRootCode = FAILED(result) ? result : E_FAIL;
	failure.strRootMessage = status;

	try
	{
		Client::Write_EffectFailureDiagnostic(
			"V1.prepare",
			"asset=" + effectId + " hr=" + std::to_string(failure.iRootCode) + " reason=" + status);
	}
	catch (...)
	{
	}

	Client::EFFECT_PRODUCT_PREWARM_FRONT_COMMIT_TOKEN token;
	string commitStatus;

	// 판단 1. 실패가 난 항목이 여전히 같은 리비전의 큐 맨 앞이어야 처리 결과를 반영한다. 그 사이 이동한 다른 대상에 이전 실패를 붙이지 않는다.
	if (ProductPrewarmQueue
			.Prevalidate_Front(effectId, revision, failure.iJobEpoch, false, &failure, token, commitStatus))
	{
		ProductPrewarmQueue.Commit_PrevalidatedFront(std::move(token));
	}
	else
	{
		// A broken queue identity must not turn into an unbounded retry every frame.
		RuntimePreparationFailureRevision = revision;
		RuntimePreparationBlockingStatus = status + " Failure receipt could not settle: " + commitStatus;
		strStatus = RuntimePreparationBlockingStatus;
	}
}

// 대표 호출 위치 · CEffectPresentationService::Advance_ProductCuePreparation
// 실패한 준비 배치의 에셋 ID를 순회해 각 이펙트의 제품 자원 준비를 같은 사유로 실패 처리한다.
void PRODUCT_PREPARATION_STATE::Fail_RuntimePreparationBatch(
	const vector<string>& effectIds, const uint64_t revision, const HRESULT result, const string& status)
{
	// Settle the entire owned front block before release lets priority enqueue
	// reorder it. Already committed or isolated targets retain their outcome.
	for (const string& effectId : effectIds)
	{
		Fail_RuntimePreparationTarget(effectId, revision, result, status);

		if (RuntimePreparationFailureRevision == revision)
		{
			break;
		}
	}
}

// 대표 호출 위치 · CEffectPresentationService::Prepare_ProductMetadata (effectId에 Request.strEffectAssetId 전달)
bool Stage_ProductCamera(
	const string& effectId,
	shared_ptr<const PRODUCT_CAMERA_PREPARED>& value,
	string& error,
	const std::filesystem::path* capturedAuthoredPath)
{
	value.reset();
	Client::EFFECT_RECOVERY_CAMERA_DOCUMENT source;

	if (!Client::CEffectRecoveryCamera::Load(effectId, source, error, capturedAuthoredPath))
	{
		return false;
	}

	if (!source.exists || (source.rows.empty() && source.localOnlyElementIds.empty()))
	{
		return true;
	}

	constexpr string_view prefix = "skill.";
	uint32_t skillId = 0u;
	const auto first = source.sequence.data() + (std::min)(prefix.size(), source.sequence.size());
	const auto last = source.sequence.data() + source.sequence.size();
	const auto parsed = std::from_chars(first, last, skillId);

	if (!source.sequence.starts_with(prefix) || parsed.ec != std::errc{} || parsed.ptr != last || !skillId)
	{
		error = "Recovery sequence has no Product skill identity.";
		return false;
	}

	auto prepared = std::make_shared<PRODUCT_CAMERA_PREPARED>();
	prepared->asset = std::move(source.asset);
	prepared->skillId = skillId;
	prepared->rows = std::move(source.rows);
	prepared->localOnlyElementIds = std::move(source.localOnlyElementIds);
	// 판단 1. 입력 effectId로 임시 결과 prepared를 구성한다. 검증에 성공했을 때 완성한 값을 value로 옮긴다.
	value = std::move(prepared);

	return true;
}

// 호출 위치 · Try_ResolveProductPlaybackDuration 내부 람다
// Class의 접두사를 "efparticlemodule"와 비교해 문자열을 분류한다.
bool_t SourceModuleClassMatches(const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view strBaseClass)
{
	string_view Class = Module.strClassName;

	if (Class.starts_with("efparticlemodule"))
	{
		Class.remove_prefix(2u);
	}

	if (Class.ends_with("_seeded"))
	{
		Class.remove_suffix(7u);
	}

	return Class == strBaseClass;
}

// 허용된 준비 대상 목록이 있어야 렌더 자원을 준비한다. 화면 오버레이 템플릿까지 임시로 준비한 결과를 넘긴다.
bool_t PRODUCT_PREPARATION_STATE::Prepare_TargetSet(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const set<string, std::less<>>& Targets,
	string& strOutStatus)
{
	// 판단 1. Targets에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (Targets.empty())
	{
		strOutStatus = "No admitted animation Effect targets require prewarm.";
		return true;
	}

	const shared_ptr<const Client::CEffectMaterialProgramRegistry> MaterialProgramRegistry =
		Client::CEffectCatalog::Acquire_MaterialProgramRegistry();

	// 판단 2. MaterialProgramRegistry의 멤버 Get_CatalogRevision에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == MaterialProgramRegistry || 0u == MaterialProgramRegistry->Get_CatalogRevision() ||
		Client::CEffectCatalog::Get_RuntimeRevision() != MaterialProgramRegistry->Get_CatalogRevision())
	{
		strOutStatus = "Animation Effect prewarm has no immutable material-program generation.";
		return false;
	}

	vector<Client::EFFECT_RENDER_PREWARM_TARGET> PrewarmTargets;
	PrewarmTargets.reserve(Targets.size());
	map<string, Client::EFFECT_SCENE_BUDGET_COST, std::less<>> StagedBudgetCosts;
	map<string, f32_t, std::less<>> StagedPlaybackDurations;
	map<string, shared_ptr<const Client::CEffectScreenOverlayPresentation>, std::less<>> StagedScreenOverlayTemplates;

	for (const string& EffectId : Targets)
	{
		const shared_ptr<const Client::EFFECT_DOCUMENT_DESC> Document = Client::CEffectCatalog::Find(EffectId);

		if (nullptr == Document)
		{
			strOutStatus = "Animation Effect target is absent from the source catalog: " + EffectId;
			return false;
		}

		const shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> Projection =
			Client::CEffectCatalog::Find_VisualProjection(EffectId);

		if (nullptr != Projection && Projection->Get_DocumentShared().get() != Document.get())
		{
			strOutStatus = "Animation Effect visual projection/catalog document identity diverged: " + EffectId;
			return false;
		}

		shared_ptr<const Client::CEffectScreenOverlayPresentation> ScreenOverlayTemplate;

		// 판단 3. Apply_ProductScreenOverlayReceipt도 ScreenOverlayTemplate를 사용하므로 먼저
		// Prepare_ProductScreenOverlayTemplate의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Prepare_ProductScreenOverlayTemplate(pDevice, EffectId, ScreenOverlayTemplate, strOutStatus))
		{
			strOutStatus = "Animation Effect screen-overlay preparation failed for " + EffectId + ": " + strOutStatus;
			return false;
		}

		Client::EFFECT_SCENE_BUDGET_COST BudgetCost;

		if (!Client::CEffectPresentationService::Estimate_DocumentBudget(*Document, BudgetCost, strOutStatus))
		{
			strOutStatus = "Animation Effect budget admission failed for " + EffectId + ": " + strOutStatus;
			return false;
		}

		f32_t fPlaybackDurationSeconds = 0.f;

		if (!Try_ResolveProductPlaybackDuration(*Document, Projection, fPlaybackDurationSeconds, strOutStatus))
		{
			strOutStatus = "Animation Effect duration preparation failed for " + EffectId + ": " + strOutStatus;
			return false;
		}

		if (!Apply_ProductScreenOverlayReceipt(
				ScreenOverlayTemplate,
				BudgetCost,
				fPlaybackDurationSeconds,
				strOutStatus))
		{
			strOutStatus = "Animation Effect screen-overlay receipt failed for " + EffectId + ": " + strOutStatus;
			return false;
		}

		if (nullptr != ScreenOverlayTemplate)
		{
			StagedScreenOverlayTemplates.emplace(EffectId, std::move(ScreenOverlayTemplate));
		}

		StagedBudgetCosts.emplace(EffectId, BudgetCost);
		StagedPlaybackDurations.emplace(EffectId, fPlaybackDurationSeconds);
		PrewarmTargets.push_back({EffectId, Document, Projection, MaterialProgramRegistry});
	}

	if (!Client::CEffectDocumentRenderer::Prepare_VisualProgramCatalog(
			std::move(pDevice),
			std::move(pContext),
			MaterialProgramRegistry->Get_CatalogRevision(),
			PrewarmTargets,
			strOutStatus))
	{
		return false;
	}

	ProductEffectBudgetCosts = std::move(StagedBudgetCosts);
	ProductEffectPlaybackDurations = std::move(StagedPlaybackDurations);
	ProductScreenOverlayTemplates = std::move(StagedScreenOverlayTemplates);

	return true;
}

// 대표 호출 위치 · CEffectPresentationService::Spawn
// MaterialProgramRegistry가 null인 경우 nullptr를 반환한다. MaterialProgramRegistry->Get_CatalogRevision(), strEffectAssetId, Document를 Client::CEffectDocumentRenderer::Find_Prepared에 전달하고 이 단계의 결과를 호출자에게 반환한다.
shared_ptr<const Client::CEffectDocumentRenderer::PREPARED_DOCUMENT> Find_ProductPrepared(
	const string& strEffectAssetId, const Client::EFFECT_DOCUMENT_DESC& Document)
{
	const shared_ptr<const Client::CEffectMaterialProgramRegistry> MaterialProgramRegistry =
		Client::CEffectCatalog::Acquire_MaterialProgramRegistry();

	// 판단 1. MaterialProgramRegistry의 멤버 Get_CatalogRevision에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == MaterialProgramRegistry)
	{
		return nullptr;
	}

	const shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> Projection =
		Client::CEffectCatalog::Find_VisualProjection(strEffectAssetId);

	return Client::CEffectDocumentRenderer::Find_Prepared(
		MaterialProgramRegistry->Get_CatalogRevision(),
		strEffectAssetId,
		Document,
		Projection,
		MaterialProgramRegistry);
}

// 대표 호출 위치 · CEffectPresentationService::Spawn (EffectAssetId에 Desc.strEffectAssetId 전달)
// EffectAssetId를 키로 ProductScreenOverlayTemplates에서 대응 항목을 찾는다.
bool_t PRODUCT_PREPARATION_STATE::Resolve_ProductScreenOverlayTemplate(
	const string& EffectAssetId, shared_ptr<const Client::CEffectScreenOverlayPresentation>& Out, string& strOutStatus)
{
	Out.reset();

	const shared_ptr<const Client::EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING> Binding =
		Client::CEffectCatalog::Find_ScreenOverlayProductBinding(EffectAssetId);
	const auto Prepared = ProductScreenOverlayTemplates.find(EffectAssetId);

	// 판단 1. Binding의 멤버 strPresentationId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Binding)
	{
		if (Prepared != ProductScreenOverlayTemplates.end())
		{
			strOutStatus = "Product screen-overlay cache has no catalog owner.";
			return false;
		}

		strOutStatus.clear();
		return true;
	}

	// 판단 2. ProductScreenOverlayTemplates의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Prepared == ProductScreenOverlayTemplates.end() || nullptr == Prepared->second ||
		Prepared->second->Get_PresentationId() != Binding->strPresentationId ||
		Prepared->second->Get_PreparedOverlayCount() == 0u)
	{
		strOutStatus = "Product screen-overlay target was not atomically prewarmed.";
		return false;
	}

	Out = Prepared->second;
	strOutStatus.clear();

	return true;
}

// 제품 이펙트 한 대상의 자원 준비 여부와 상태 사유를 PRODUCT_TARGET_PREPARATION_RESULT에 담는다.
PRODUCT_TARGET_PREPARATION_RESULT Prepare_ProductTarget(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint64_t iCatalogRevision,
	const string& EffectId,
	const shared_ptr<const Client::EFFECT_DOCUMENT_DESC>& Document,
	const shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& Projection,
	const shared_ptr<const Client::CEffectMaterialProgramRegistry>& MaterialProgramRegistry)
{
	PRODUCT_TARGET_PREPARATION_RESULT Result;
	Result.bPrepared = nullptr != Document;

	if (nullptr == Document)
	{
		Result.strStatus = "Product Effect incremental document load failed for " + EffectId;
	}
	else if (nullptr != Projection && Projection->Get_DocumentShared().get() != Document.get())
	{
		Result.strStatus = "Product Effect incremental document/projection identity diverged: " + EffectId;
		Result.bPrepared = false;
	}

	// 판단 1. 앞 단계가 만들어 낸 대상만 오버레이·카메라·재생 길이 준비로 이어간다. 중간 실패 뒤에 다음 단계가 원래 오류를 덮지 않게 한다.
	if (Result.bPrepared &&
		!Prepare_ProductScreenOverlayTemplate(pDevice, EffectId, Result.pScreenOverlayTemplate, Result.strStatus))
	{
		Result.strStatus =
			"Product Effect incremental screen-overlay preparation failed for " + EffectId + ": " + Result.strStatus;
		Result.bPrepared = false;
	}

	if (Result.bPrepared &&
		!Client::CEffectPresentationService::Estimate_DocumentBudget(*Document, Result.BudgetCost, Result.strStatus))
	{
		Result.strStatus =
			"Product Effect incremental budget admission failed for " + EffectId + ": " + Result.strStatus;
		Result.bPrepared = false;
	}

	if (Result.bPrepared &&
		!Try_ResolveProductPlaybackDuration(*Document, Projection, Result.fPlaybackDurationSeconds, Result.strStatus))
	{
		Result.strStatus =
			"Product Effect incremental duration preparation failed for " + EffectId + ": " + Result.strStatus;
		Result.bPrepared = false;
	}

	if (Result.bPrepared && !Apply_ProductScreenOverlayReceipt(
								Result.pScreenOverlayTemplate,
								Result.BudgetCost,
								Result.fPlaybackDurationSeconds,
								Result.strStatus))
	{
		Result.strStatus =
			"Product Effect incremental screen-overlay receipt failed for " + EffectId + ": " + Result.strStatus;
		Result.bPrepared = false;
	}

	if (Result.bPrepared)
	{
		Result.bPrepared = Client::CEffectDocumentRenderer::Prepare_VisualProgramTarget(
			std::move(pDevice),
			std::move(pContext),
			iCatalogRevision,
			{EffectId, Document, Projection, MaterialProgramRegistry},
			Result.strStatus);
	}

	return Result;
}

// 준비한 제품 이펙트 ID별로 예산 비용과 대응 템플릿을 등록하고 더 이상 쓰지 않는 오버레이 템플릿은 제거한다.
void PRODUCT_PREPARATION_STATE::Commit_ProductTargetReceipts(
	const string& EffectId, PRODUCT_TARGET_PREPARATION_RESULT&& Result)
{
	ProductEffectBudgetCosts[EffectId] = Result.BudgetCost;
	ProductEffectPlaybackDurations[EffectId] = Result.fPlaybackDurationSeconds;

	if (nullptr != Result.pScreenOverlayTemplate)
	{
		ProductScreenOverlayTemplates[EffectId] = std::move(Result.pScreenOverlayTemplate);
	}
	else
	{
		ProductScreenOverlayTemplates.erase(EffectId);
	}
}

// 호출 위치 · CEffectPresentationService::Advance_LoadingProductCuePreparation
// Staged의 값을 출력 참조 OutCommit로 옮긴다.
bool_t Build_ProductTargetReceiptCommit(
	const string& EffectId,
	const Client::EFFECT_PRODUCT_LOADING_TARGET_STAGE& Result,
	PRODUCT_TARGET_RECEIPT_COMMIT& OutCommit,
	string& strOutStatus)
{
	try
	{
		PRODUCT_TARGET_RECEIPT_COMMIT Staged;
		PRODUCT_BUDGET_COSTS BudgetCost;
		BudgetCost.emplace(EffectId, Result.BudgetCost);
		Staged.BudgetCost = BudgetCost.extract(BudgetCost.begin());

		PRODUCT_DURATIONS PlaybackDuration;
		PlaybackDuration.emplace(EffectId, Result.fPlaybackDurationSeconds);
		Staged.PlaybackDuration = PlaybackDuration.extract(PlaybackDuration.begin());

		// 판단 1. 화면 템플릿과 카메라 자료는 실제로 생성된 경우에만 반영용 노드를 마련한다. 필수 예산·재생시간과 함께 준비된 뒤 별도 함수가 캐시에 넣는다.
		if (nullptr != Result.pScreenOverlayTemplate)
		{
			PRODUCT_SCREEN_OVERLAYS ScreenOverlayTemplate;
			ScreenOverlayTemplate.emplace(EffectId, Result.pScreenOverlayTemplate);
			Staged.ScreenOverlayTemplate = ScreenOverlayTemplate.extract(ScreenOverlayTemplate.begin());
		}
		else
		{
			Staged.bEraseScreenOverlayTemplate = true;
		}

		if (Result.bCameraReceiptValid)
		{
			PRODUCT_CAMERA_CACHE Camera;
			Camera.emplace(
				EffectId,
				PRODUCT_CAMERA_CACHE_ENTRY{Result.pCatalogStage->Request.iCatalogRevision, Result.pCameraPreparation});
			Staged.Camera = Camera.extract(Camera.begin());
		}

		OutCommit = std::move(Staged);
	}
	catch (const exception& Exception)
	{
		strOutStatus = "Product Effect receipt candidate allocation failed: " + string(Exception.what());
		return false;
	}
	catch (...)
	{
		strOutStatus = "Product Effect receipt candidate allocation failed.";
		return false;
	}

	strOutStatus.clear();

	return true;
}

NS_END

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

// 호출 위치 · CEffectPresentationService::Advance_LoadingProductCuePreparation
// Commit_ProductTargetReceiptNode에 m_Preparation.ProductEffectPlaybackDurations를 인자로 전달한다.
void CEffectPresentationService::Commit_ProductTargetReceipts(PRODUCT_TARGET_RECEIPT_COMMIT&& Commit) noexcept
{
	/* Budget and duration nodes are mandatory and retain the exact target key
	   until the last insertion.  Structural invalidity is impossible after a
	   successful Build_ProductTargetReceiptCommit and must not be converted to
	   a partially committed target. */
	// 판단 1. 예산·재생 길이 등 필수 맵 노드가 모두 있어야 캐시를 바꾼다. 선택적인 카메라·오버레이의 반영 또는 제거는 그 뒤에 처리한다.
	if (Commit.BudgetCost.empty() || Commit.PlaybackDuration.empty() ||
		Commit.BudgetCost.key() != Commit.PlaybackDuration.key() ||
		(!Commit.Camera.empty() && Commit.BudgetCost.key() != Commit.Camera.key()) ||
		(Commit.bEraseScreenOverlayTemplate == !Commit.ScreenOverlayTemplate.empty()) ||
		(!Commit.ScreenOverlayTemplate.empty() && Commit.BudgetCost.key() != Commit.ScreenOverlayTemplate.key()))
	{
		std::terminate();
	}

	if (!Commit.Camera.empty())
	{
		Commit_ProductTargetReceiptNode(m_ProductCameraCache, std::move(Commit.Camera));
	}

	const string& EffectId = Commit.BudgetCost.key();

	if (Commit.bEraseScreenOverlayTemplate)
	{
		m_Preparation.ProductScreenOverlayTemplates.erase(EffectId);
	}
	else
	{
		Commit_ProductTargetReceiptNode(
			m_Preparation.ProductScreenOverlayTemplates,
			std::move(Commit.ScreenOverlayTemplate));
	}

	Commit_ProductTargetReceiptNode(m_Preparation.ProductEffectPlaybackDurations, std::move(Commit.PlaybackDuration));
	Commit_ProductTargetReceiptNode(m_Preparation.ProductEffectBudgetCosts, std::move(Commit.BudgetCost));
}

NS_END
