#include "Effect_Presentation_Internal.h"

// 문서가 요구하는 화면 오버레이와 재생 길이를 계산한다.
NS_BEGIN(EffectPresentationPrivate)

using namespace Client;

// 대표 호출 위치 · Prepare_ProductTarget (fOutDurationSeconds에 Result.fPlaybackDurationSeconds 전달)
// 0.f 값을 인자 fOutDurationSeconds에 기록한다.
bool_t Try_ResolveProductPlaybackDuration(
	const Client::EFFECT_DOCUMENT_DESC& Document,
	const shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& pProjection,
	f32_t& fOutDurationSeconds,
	string& strOutStatus)
{
	fOutDurationSeconds = 0.f;
	unordered_set<string> SourceVisualTargetElementIds;

	// 판단 1. pProjection의 참조를 얻은 경우에만 멤버 Is_Valid에 접근한다.
	if (nullptr != pProjection)
	{
		if (!pProjection->Is_Valid() || pProjection->Get_EffectAssetId() != Document.strEffectAssetId ||
			pProjection->Get_DocumentShared().get() != &Document)
		{
			strOutStatus = "Product Effect duration projection identity diverged.";
			return false;
		}

		if (pProjection->Get_ProjectionKind() ==
			Client::EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::SOURCE_RECIPE_OVERLAY_V1)
		{
			for (const Client::EFFECT_VISUAL_PROGRAM_ROW& Row : pProjection->Get_AdmittedRows())
			{
				// 판단 1-1. SourceVisualTargetElementIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (!Row.TargetIdentity.has_value() || Row.TargetIdentity->strTargetElementId.empty() ||
					!SourceVisualTargetElementIds.emplace(Row.TargetIdentity->strTargetElementId).second)
				{
					strOutStatus = "Product Effect duration source target closure is invalid.";
					return false;
				}
			}

			for (const Client::EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Supplemental :
				 pProjection->Get_AdmittedSupplementalElements())
			{
				if (Supplemental.TargetIdentity.strTargetElementId.empty() ||
					!SourceVisualTargetElementIds.emplace(Supplemental.TargetIdentity.strTargetElementId).second)
				{
					strOutStatus = "Product Effect duration supplemental target closure is invalid.";
					return false;
				}
			}
		}
		else if (pProjection->Get_ProjectionKind() != Client::EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1)
		{
			strOutStatus = "Product Effect duration projection kind is unsupported.";
			return false;
		}
	}

	f32_t fDurationSeconds = 0.f;

	for (const Client::EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (!Element.bVisible)
		{
			continue;
		}

		const bool_t bSourceVisualActive = SourceVisualTargetElementIds.contains(Element.strElementId);
		const bool_t bSourceMeshOrSpriteParticle =
			bSourceVisualActive && Element.SourceRecipe.bEnabled &&
			((Element.eKind == Client::EFFECT_ELEMENT_KIND::MESH && Element.SourceRecipe.strRendererShape == "mesh") ||
			 (Element.eKind == Client::EFFECT_ELEMENT_KIND::SPRITE &&
			  Element.SourceRecipe.strRendererShape == "sprite"));
		const bool_t bSourceDecalParticle =
			bSourceVisualActive && Element.eKind == Client::EFFECT_ELEMENT_KIND::DECAL &&
			Element.SourceRecipe.bEnabled && Element.SourceRecipe.strRendererShape == "decal" &&
			std::any_of(
				Element.SourceRecipe.Modules.begin(),
				Element.SourceRecipe.Modules.end(),
				[](const Client::EFFECT_SOURCE_MODULE_DESC& Module)
				{
					return SourceModuleClassMatches(Module, "particlemoduletypedatadecal");
				});
		f32_t fElementTailSeconds = 0.f;

		if (Element.eKind == Client::EFFECT_ELEMENT_KIND::PARTICLE || bSourceMeshOrSpriteParticle ||
			bSourceDecalParticle)
		{
			fElementTailSeconds = Element.Detail.Particle.vLifeTimeSeconds.y;
		}
		else if (Element.eKind == Client::EFFECT_ELEMENT_KIND::TRAIL)
		{
			fElementTailSeconds = Element.Detail.Trail.fPointLifeTimeSeconds;
		}

		f32_t fElementDurationSeconds = Element.Detail.Timing.fLifeTimeSeconds;

		if (Element.SourceRecipe.bEnabled && Element.SourceRecipe.fEmitterDurationSeconds > 0.f &&
			0u != Element.SourceRecipe.iEmitterLoopCount)
		{
			fElementDurationSeconds = Element.SourceRecipe.fEmitterDurationSeconds *
									  static_cast<f32_t>(Element.SourceRecipe.iEmitterLoopCount);
		}

		const f32_t fElementTotalSeconds =
			Element.Detail.Timing.fStartDelaySeconds +
			(Element.SourceRecipe.bEnabled ? Element.SourceRecipe.fEmitterDelaySeconds : 0.f) +
			fElementDurationSeconds + Element.Detail.Timing.fAfterImageSeconds + fElementTailSeconds;

		// 판단 2. fElementTotalSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(fElementTotalSeconds) || fElementTotalSeconds < 0.f)
		{
			strOutStatus = "Product Effect prepared playback duration is invalid.";
			return false;
		}

		fDurationSeconds = (std::max)(fDurationSeconds, fElementTotalSeconds);
	}

	for (const Client::EFFECT_MODEL_CUE_DESC& Cue : Document.ModelCues)
	{
		if (!Cue.bVisible)
		{
			continue;
		}

		const f32_t fCueTotalSeconds = Cue.fStartDelaySeconds + Cue.fDurationSeconds;

		if (!std::isfinite(fCueTotalSeconds) || fCueTotalSeconds < 0.f)
		{
			strOutStatus = "Product Effect prepared model-cue duration is invalid.";
			return false;
		}

		fDurationSeconds = (std::max)(fDurationSeconds, fCueTotalSeconds);
	}

	fOutDurationSeconds = fDurationSeconds;
	strOutStatus.clear();

	return true;
}

// 대표 호출 위치 · CEffectPresentationService::Prepare_ProductMetadata (EffectAssetId에 Request.strEffectAssetId 전달)
// 입력 EffectAssetId로 임시 결과 Staged를 구성한다. 검증에 성공했을 때 완성한 값을 OutTemplate로 옮긴다.
bool_t Prepare_ProductScreenOverlayTemplateFromBinding(
	ComPtr<ID3D11Device> pDevice,
	const string& EffectAssetId,
	const shared_ptr<const Client::EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING>& Binding,
	shared_ptr<const Client::CEffectScreenOverlayPresentation>& OutTemplate,
	string& strOutStatus)
{
	OutTemplate.reset();

	// 판단 1. Binding의 멤버 strEffectAssetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Binding)
	{
		strOutStatus.clear();
		return true;
	}

	if (nullptr == pDevice || Binding->strEffectAssetId != EffectAssetId || Binding->strPresentationId.empty() ||
		Binding->strUtf8Json.size() != Binding->iByteCount ||
		CEffectRuntimeAuthorityCodec::Compute_Sha256Hex(Binding->strUtf8Json) != Binding->strSha256 ||
		Binding->Resources.empty())
	{
		strOutStatus = "Product screen-overlay catalog identity is invalid.";
		return false;
	}

	for (const EFFECT_SCREEN_OVERLAY_RESOURCE_IDENTITY& Resource : Binding->Resources)
	{
		const std::filesystem::path Path = CRuntimeAssetRoot::Resolve(std::filesystem::path(Resource.strAssetId));
		ifstream Input(Path, std::ios::binary);

		if (Path.empty() || !Input)
		{
			strOutStatus = "Product screen-overlay resource is missing: " + Resource.strAssetId;
			return false;
		}

		const string Bytes{std::istreambuf_iterator<char_t>(Input), std::istreambuf_iterator<char_t>()};

		if (Bytes.size() != Resource.iByteCount ||
			CEffectRuntimeAuthorityCodec::Compute_Sha256Hex(Bytes) != Resource.strSha256)
		{
			strOutStatus = "Product screen-overlay resource identity changed: " + Resource.strAssetId;
			return false;
		}
	}

	shared_ptr<CEffectScreenOverlayPresentation> Staged = CEffectScreenOverlayPresentation::Create(std::move(pDevice));

	if (nullptr == Staged || !Staged->Stage_AndCommit(Binding->strUtf8Json, strOutStatus) ||
		Staged->Get_CommittedGeneration() != 1u || Staged->Get_PresentationId() != Binding->strPresentationId ||
		0u == Staged->Get_PreparedOverlayCount() || !std::isfinite(Staged->Get_MaximumEndSeconds()) ||
		Staged->Get_MaximumEndSeconds() <= 0.f)
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Product screen-overlay typed staging failed.";
		}

		return false;
	}

	OutTemplate = std::move(Staged);
	strOutStatus.clear();

	return true;
}

// 대표 호출 위치 · Prepare_ProductTarget (OutTemplate에 Result.pScreenOverlayTemplate 전달)
// Prepare_ProductScreenOverlayTemplateFromBinding에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t Prepare_ProductScreenOverlayTemplate(
	ComPtr<ID3D11Device> pDevice,
	const string& EffectAssetId,
	shared_ptr<const Client::CEffectScreenOverlayPresentation>& OutTemplate,
	string& strOutStatus)
{
	return Prepare_ProductScreenOverlayTemplateFromBinding(
		std::move(pDevice),
		EffectAssetId,
		Client::CEffectCatalog::Find_ScreenOverlayProductBinding(EffectAssetId),
		OutTemplate,
		strOutStatus);
}

// 대표 호출 위치 · Prepare_ProductTarget (pTemplate에 Result.pScreenOverlayTemplate 전달)
// pTemplate가 null인 경우 true를 반환한다. pTemplate가 관리하는 상태의 조회를 Get_MaximumEndSeconds에 맡긴다.
bool_t Apply_ProductScreenOverlayReceipt(
	const shared_ptr<const Client::CEffectScreenOverlayPresentation>& pTemplate,
	Client::EFFECT_SCENE_BUDGET_COST& InOutBudget,
	f32_t& fInOutDurationSeconds,
	string& strOutStatus)
{
	// 판단 1. pTemplate의 멤버 Get_PreparedOverlayCount에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pTemplate)
	{
		return true;
	}

	const uint64_t iOverlayCount = static_cast<uint64_t>(pTemplate->Get_PreparedOverlayCount());

	if (0u == iOverlayCount || iOverlayCount > 64u ||
		iOverlayCount > (numeric_limits<uint64_t>::max)() - InOutBudget.iScreenOverlays ||
		iOverlayCount > (numeric_limits<uint64_t>::max)() - InOutBudget.iEstimatedDrawSubmissions ||
		!std::isfinite(pTemplate->Get_MaximumEndSeconds()) || pTemplate->Get_MaximumEndSeconds() <= 0.f)
	{
		strOutStatus = "Product screen-overlay budget or duration receipt is invalid.";
		return false;
	}

	InOutBudget.iScreenOverlays += iOverlayCount;
	InOutBudget.iEstimatedDrawSubmissions += iOverlayCount;
	fInOutDurationSeconds = (std::max)(fInOutDurationSeconds, pTemplate->Get_MaximumEndSeconds());
	strOutStatus.clear();

	return true;
}

// 대표 호출 위치 · CEffectPresentationService::Queue_ProductCues
// 0u 값이 iCatalogRevision와 같은 경우 false를 반환한다. ProductPrewarmQueue.Reset_ForCatalogRevision에 iCatalogRevision를 인자로 전달한다.
bool_t PRODUCT_PREPARATION_STATE::Queue_ProductCueTargets(
	const vector<Client::ANIMATION_EFFECT_CUE>& Cues,
	const bool_t bPriority,
	vector<string>* pOutCurrentTargets,
	string& strOutStatus)
{
	const uint64_t iCatalogRevision = Client::CEffectCatalog::Get_RuntimeRevision();

	if (0u == iCatalogRevision)
	{
		strOutStatus = "Animation Effect cue registration has no source catalog revision.";
		return false;
	}

	vector<string> CurrentTargets;
	CurrentTargets.reserve(Cues.size());
	set<string, std::less<>> CurrentTargetIds;

	// 판단 1. CurrentTargets에 넣을 값은 Cues의 각 항목에서 가져온다.
	for (const Client::ANIMATION_EFFECT_CUE& Cue : Cues)
	{
		if (Cue.strEffectAssetId.empty() || !Client::CEffectCatalog::Contains(Cue.strEffectAssetId))
		{
			strOutStatus = "Animation Effect cue target is not admitted by the catalog: " + Cue.strEffectAssetId;
			return false;
		}

		if (CurrentTargetIds.insert(Cue.strEffectAssetId).second)
		{
			CurrentTargets.push_back(Cue.strEffectAssetId);
		}
	}

	string QueueStatus;
	bool_t bCurrentTargetsQueued = false;

	if (ProductPrewarmQueue.Get_CatalogRevision() != iCatalogRevision)
	{
		const vector<string> PreviousTargets(
			ProductPrewarmQueue.Get_Targets().begin(),
			ProductPrewarmQueue.Get_Targets().end());

		ProductPrewarmQueue.Reset_ForCatalogRevision(iCatalogRevision);
		ProductEffectBudgetCosts.clear();
		ProductEffectPlaybackDurations.clear();
		ProductScreenOverlayTemplates.clear();

		if (bPriority)
		{
			vector<string> ValidPreviousTargets;
			ValidPreviousTargets.reserve(PreviousTargets.size());

			for (const string& EffectId : PreviousTargets)
			{
				if (Client::CEffectCatalog::Contains(EffectId))
				{
					ValidPreviousTargets.push_back(EffectId);
				}
			}

			if (!ProductPrewarmQueue.Enqueue(ValidPreviousTargets, QueueStatus))
			{
				strOutStatus = QueueStatus;
				return false;
			}
		}
		else
		{
			vector<string> RebasedTargets = CurrentTargets;
			RebasedTargets.reserve(CurrentTargets.size() + PreviousTargets.size());

			for (const string& EffectId : PreviousTargets)
			{
				if (Client::CEffectCatalog::Contains(EffectId))
				{
					RebasedTargets.push_back(EffectId);
				}
			}

			if (!ProductPrewarmQueue.Enqueue(RebasedTargets, QueueStatus))
			{
				strOutStatus = QueueStatus;
				return false;
			}

			bCurrentTargetsQueued = true;
		}
	}

	const bool_t bQueued = bPriority
							   ? ProductPrewarmQueue.Enqueue_Priority(CurrentTargets, QueueStatus)
							   : (bCurrentTargetsQueued || ProductPrewarmQueue.Enqueue(CurrentTargets, QueueStatus));

	if (!bQueued)
	{
		strOutStatus = QueueStatus;
		return false;
	}

	if (nullptr != pOutCurrentTargets)
	{
		*pOutCurrentTargets = std::move(CurrentTargets);
	}

	strOutStatus = QueueStatus;

	return true;
}

NS_END
