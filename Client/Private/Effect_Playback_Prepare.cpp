#include "Effect_Playback_Internal.h"
#include "Loading_EffectDocumentCodec.h"

// 공유할 수 있는 원본과 각 재생 객체의 초기 상태를 구분한다. 준비가 끝난 문서만 현재 재생기에 연결한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

// 한 문서에서 여러 방출기가 서로 참조하므로 실패 사유에 대상 요소의 ID를 남긴다.
static bool_t Report_ProviderError(string& strOutError, const char_t* Message, const EFFECT_ELEMENT_DESC& Element)
{
	strOutError = string("Particle provider: ") + Message + " / " + Element.strElementId;
	return false;
}

// 같은 이름이라도 다른 발생 지점의 방출기는 이 요소의 입자를 제공할 수 없다.
static bool_t Has_SourceProvider(
	const EFFECT_DOCUMENT_DESC& Document, const string& occurrenceId, const string_view name)
{
	// 판단 1. Document.Elements의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& element : Document.Elements)
	{
		const auto& recipe = element.SourceRecipe;

		if (recipe.strParticleSystemOccurrenceId == occurrenceId && recipe.strEmitterName == name)
		{
			return true;
		}
	}

	return false;
}

bool_t CEffectPlayback::Validate_SourceParticleProviders(const EFFECT_DOCUMENT_DESC& Document, string& strOutError)
{
	unordered_map<string, const EFFECT_ELEMENT_DESC*> Elements;

	for (const auto& Element : Document.Elements)
	{
		Elements.emplace(Element.strElementId, &Element);
	}

	for (const auto& Element : Document.Elements)
	{
		const auto& Recipe = Element.SourceRecipe;
		const bool_t HasIdentity = !Recipe.strParticleSystemOccurrenceId.empty() || !Recipe.strEmitterName.empty();

		if (HasIdentity &&
			(Document.bSourceContract || !Recipe.bEnabled || !Is_ParticleSimulationElement(Element, false) ||
			 Recipe.strParticleSystemOccurrenceId.empty() || Recipe.strParticleSystemOccurrenceId.size() > 256u ||
			 Recipe.strEmitterName.size() > 128u))
		{
			return Report_ProviderError(strOutError, "source occurrence and emitter identity are incomplete", Element);
		}

		if (Recipe.bSimulationOnly)
		{
			const auto* Required = Find_SourceModule(Element, "particlemodulerequired");

			if (!HasIdentity || !Required ||
				(SourceString(*Required, "source.emitterrendermode") != "erm_none" &&
				 SourceString(*Required, "source.emitterrendermode") != "erm_point") ||
				Recipe.strRendererShape != "sprite" || !Element.ResourceBindings.empty() ||
				Element.Material.strTemplateId != "effect.standard" || Element.Material.SourceMaterial.bEnabled ||
				Element.Material.Execution.bEnabled || !Element.Detail.Mesh.SourceMaterialSlots.empty())
			{
				return Report_ProviderError(
					strOutError,
					"non-drawing provider must retain its original non-surface render mode",
					Element);
			}
		}

		for (const auto& Module : Recipe.Modules)
		{
			// 판단 1. 이번 순회가 찾는 이름은 "particlemodulelocationemitter"다. Module.strClassName가 다른 항목에는 같은 처리를 적용하지
			// 않는다.
			if (!SourceModule_Enabled(Module) ||
				(Module.strClassName != "particlemodulelocationemitter" &&
				 Module.strClassName != "efparticlemodulelocationemitter" && !Is_SourceEmitterDirect(Module)))
			{
				continue;
			}

			// 판단 2. SourceString도 Module를 사용하므로 먼저 Validate_ReconstructedSourceModuleExecutionContract의 결과를
			// 확인한다. 이 경우에는 false를 반환한다.
			if (!HasIdentity || !Validate_ReconstructedSourceModuleExecutionContract(Module, strOutError))
			{
				return false;
			}

			const auto Name = SourceString(Module, "emittername");
			const string ProviderId(SourceString(Module, "runtime.providerelementid"));

			if (SourceBool(Module, "runtime.sourceprovidermissing", false))
			{
				if (!ProviderId.empty() || Has_SourceProvider(Document, Recipe.strParticleSystemOccurrenceId, Name))
				{
					return Report_ProviderError(
						strOutError,
						"source provider marked missing exists or has a runtime binding",
						Element);
				}

				continue;
			}

			const auto Found = Elements.find(ProviderId);

			if (Found == Elements.end())
			{
				return Report_ProviderError(strOutError, "named source provider is missing", Element);
			}

			const auto& Provider = *Found->second;

			if (!Is_ParticleSimulationElement(Provider, false) || !Provider.SourceRecipe.bEnabled ||
				Provider.SourceRecipe.strParticleSystemOccurrenceId != Recipe.strParticleSystemOccurrenceId ||
				Provider.SourceRecipe.strEmitterName != Name)
			{
				return Report_ProviderError(
					strOutError,
					"provider name or particle-system occurrence differs",
					Element);
			}
			// The original source can reference visible emitters and emitters whose
			// particles die earlier. The existing live-particle query decides births;
			// do not replace source lifetime or order with an admission prerequisite.
		}
	}

	strOutError.clear();

	return true;
}

// 호출 위치 · CEffectPlayback::Stage_Document
bool_t CEffectPlayback::Prepare_DocumentResources(
	const EFFECT_DOCUMENT_DESC& Document,
	shared_ptr<const PREPARED_RESOURCES>& OutPrepared,
	string& strOutError,
	shared_ptr<const EFFECT_DOCUMENT_DESC> pImmutableDocument,
	const bool_t bRequireCanonicalIdentity)
{
	if (nullptr != pImmutableDocument && pImmutableDocument.get() != &Document)
	{
		strOutError = "Prepared Effect immutable document identity does not match.";
		return false;
	}

	auto Staged = std::make_shared<PREPARED_RESOURCES>();
	Staged->strEffectAssetId = Document.strEffectAssetId;

	// 판단 1. 일반 authored 준비는 위의 immutable pointer와 asset ID로 문서를 확인한다.
	// 이 경로에서 소비하지 않는 전체 JSON 해시까지 만들면 로딩 중 대형 문서가
	// 중복 할당된다. 정확한 해시가 필요한 visual/reconstructed 호출만 계산한다.
	if (bRequireCanonicalIdentity)
	{
		Staged->strDocumentCanonicalSha256 =
			CEffectVisualProgramCorpusCodec::Compute_DocumentCanonicalSha256(Document, strOutError);

		if (Staged->strDocumentCanonicalSha256.empty())
		{
			if (strOutError.empty())
			{
				strOutError = "Prepared Effect document canonical identity is unavailable.";
			}

			return false;
		}
	}

	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (Element.Material.Execution.bFailClosed && !Element.Material.Execution.bAuthoringApproximate)
		{
			continue;
		}

		for (const EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
		{
			if (!SourceClass_Matches(Module, "particlemodulelocalvectorfield"))
			{
				continue;
			}

			const string_view AssetId = SourceString(Module, "vectorfield.assetid");

			if (AssetId.empty() || Staged->VectorFields.contains(string(AssetId)))
			{
				continue;
			}

			const shared_ptr<const SOURCE_VECTOR_FIELD> Field = Load_VectorFieldFromDisk(AssetId);

			if (nullptr == Field)
			{
				strOutError = "Source vector field asset is missing or invalid: " + string(AssetId);
				return false;
			}

			Staged->VectorFields.emplace(string(AssetId), Field);
		}
	}

	Staged->pImmutableDocument = std::move(pImmutableDocument);
	OutPrepared = std::move(Staged);
	strOutError.clear();

	return true;
}

// 호출 위치 · CEffectPlayback::Stage_PrevalidatedDocumentInternal
f32_t CEffectPlayback::Calculate_ElementEndSeconds(
	const EFFECT_ELEMENT_DESC& Element, const bool_t bSourceVisualElementActive)
{
	const EFFECT_TIMING_DESC& Timing = Element.Detail.Timing;

	// 판단 1. 요소의 지연·반복·지속 시간 정책을 적용해 재생이 끝나는 초 단위 시각을 계산한다.
	if (Is_ManualBurstOnlyParticle(Element, bSourceVisualElementActive))
	{
		/* A single authored burst has no later emission or Particle afterimages.
		   Timing Life controls root interpolation; it is not an extra tail.
		   Particle lifetime starts at the first eligible simulation tick. */
		return Calculate_ManualParticleEndSeconds(
			Calculate_ManualBurstFirstSpawnStep(Timing.fStartDelaySeconds),
			Element.Detail.Particle.vLifeTimeSeconds.y);
	}

	f32_t fElementTail = 0.f;

	if (Is_ParticleSimulationElement(Element, bSourceVisualElementActive))
	{
		fElementTail = Element.Detail.Particle.vLifeTimeSeconds.y *
					   (Element.SourceRecipe.bEnabled ? Element.Detail.Particle.SourceScale.fLifeTime : 1.f);
	}
	else if (EFFECT_ELEMENT_KIND::TRAIL == Element.eKind)
	{
		fElementTail = Element.Detail.Trail.fPointLifeTimeSeconds;
	}

	f32_t fElementDuration = Timing.fLifeTimeSeconds;

	if (Element.SourceRecipe.bEnabled && Element.SourceRecipe.fEmitterDurationSeconds > 0.f &&
		0u != Element.SourceRecipe.iEmitterLoopCount)
	{
		fElementDuration =
			Element.SourceRecipe.fEmitterDurationSeconds * static_cast<f32_t>(Element.SourceRecipe.iEmitterLoopCount);
	}

	f32_t fElementEnd = Timing.fStartDelaySeconds +
						(Element.SourceRecipe.bEnabled ? Element.SourceRecipe.fEmitterDelaySeconds : 0.f) +
						fElementDuration + Timing.fAfterImageSeconds + fElementTail;

	/* CascadeRibbon owns a closed point-lifetime tail. Preserve the global
	   fixed-step/Seek ABI and expose only this admitted family's next
	   representable end time so the final eviction step is evaluated after
	   emission stops instead of clamping one step early on a float boundary. */
	if (bSourceVisualElementActive && Is_CascadeRibbonTarget(Element))
	{
		fElementEnd = std::nextafter(fElementEnd, numeric_limits<f32_t>::infinity());
	}

	return fElementEnd;
}
// CEffectDocumentCodec::Validate(Document, strOutError) 검사를 통과하지 못한 경우 false를 반환한다. Document, strOutError를 Stage_PrevalidatedDocument에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffectPlayback::Stage_Document(const EFFECT_DOCUMENT_DESC& Document, string& strOutError)
{
	// 판단 1. Prepare_DocumentResources도 Document를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CEffectDocumentCodec::Validate(Document, strOutError))
	{
		return false;
	}

	shared_ptr<const PREPARED_RESOURCES> Prepared;

	if (!Prepare_DocumentResources(Document, Prepared, strOutError, nullptr, false))
	{
		return false;
	}

	return Stage_PrevalidatedDocument(Document, std::move(Prepared), strOutError);
}

bool_t CEffectPlayback::Stage_PrevalidatedDocument(
	const EFFECT_DOCUMENT_DESC& Document, shared_ptr<const PREPARED_RESOURCES> pPreparedResources, string& strOutError)
{
	/* Existing authored documents may stage value-only edits against a prepared
	   resource bundle.  Preserve that contract here; the immutable visual-program
	   entry point below is the only seam that requires exact projected-document
	   canonical identity. */
	return Stage_PrevalidatedDocumentInternal(Document, std::move(pPreparedResources), false, false, {}, strOutError);
}

// 파티클 계열은 실행 방식과 렌더링 모양까지 일치해야 준비된 리소스를 사용할 수 있다.
static bool_t Matches_VisualTarget(const EFFECT_VISUAL_PROGRAM_FAMILY family, const EFFECT_ELEMENT_DESC& target)
{
	switch (family)
	{
	case EFFECT_VISUAL_PROGRAM_FAMILY::MESH_PARTICLE:
		return target.eKind == EFFECT_ELEMENT_KIND::MESH && target.SourceRecipe.bEnabled &&
			   target.SourceRecipe.strRendererShape == "mesh";
	case EFFECT_VISUAL_PROGRAM_FAMILY::SPRITE_PARTICLE:
		return target.eKind == EFFECT_ELEMENT_KIND::SPRITE && target.SourceRecipe.bEnabled &&
			   target.SourceRecipe.strRendererShape == "sprite";
	case EFFECT_VISUAL_PROGRAM_FAMILY::DECAL_PARTICLE:
		return target.eKind == EFFECT_ELEMENT_KIND::DECAL && target.SourceRecipe.bEnabled &&
			   target.SourceRecipe.strRendererShape == "decal";
	case EFFECT_VISUAL_PROGRAM_FAMILY::CASCADE_RIBBON:
		return Is_CascadeRibbonTarget(target);
	case EFFECT_VISUAL_PROGRAM_FAMILY::LIGHT_PARTICLE:
		return target.eKind == EFFECT_ELEMENT_KIND::LIGHT;
	case EFFECT_VISUAL_PROGRAM_FAMILY::SCREEN_POST:
		return target.eKind == EFFECT_ELEMENT_KIND::SCREEN_POST;
	case EFFECT_VISUAL_PROGRAM_FAMILY::ANIMATION_TRAIL:
	case EFFECT_VISUAL_PROGRAM_FAMILY::END:
	default:
		return false;
	}
}

bool_t CEffectPlayback::Stage_PrevalidatedVisualProgramDocument(
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
	shared_ptr<const PREPARED_RESOURCES> pPreparedResources,
	string& strOutError)
{
	// 판단 1. pProjection의 멤버 Get_Document에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pProjection || !pProjection->Is_Valid() || nullptr == pPreparedResources)
	{
		strOutError = "Admitted source visual-program projection or prepared resources are missing.";
		return false;
	}

	const EFFECT_DOCUMENT_DESC& Document = pProjection->Get_Document();

	if (pProjection->Get_EffectAssetId().empty() || pProjection->Get_EffectAssetId() != Document.strEffectAssetId ||
		(pProjection->Get_AdmittedRows().empty() && pProjection->Get_AdmittedSupplementalElements().empty()))
	{
		strOutError = "Admitted source visual-program projection identity is invalid.";
		return false;
	}

	for (const EFFECT_VISUAL_PROGRAM_SELECTOR& Selector : pProjection->Get_AdmittedSelectors())
	{
		if (Selector.strEffectAssetId != pProjection->Get_EffectAssetId() || Selector.strOccurrenceId.empty())
		{
			strOutError = "Admitted source visual-program selector closure is invalid.";
			return false;
		}
	}

	const shared_ptr<const EFFECT_DOCUMENT_DESC>& pImmutableDocument = pPreparedResources->pImmutableDocument;

	if (nullptr != pImmutableDocument && pImmutableDocument.get() != &Document)
	{
		strOutError = "Admitted source visual-program immutable document identity mismatches.";
		return false;
	}

	string IdentityError;
	const string DocumentCanonicalSha256 =
		nullptr != pImmutableDocument
			? pPreparedResources->strDocumentCanonicalSha256
			: CEffectVisualProgramCorpusCodec::Compute_DocumentCanonicalSha256(Document, IdentityError);

	if (DocumentCanonicalSha256.empty() || pProjection->Get_ProjectedDocumentSha256().empty() ||
		pPreparedResources->strEffectAssetId != Document.strEffectAssetId ||
		pPreparedResources->strDocumentCanonicalSha256 != DocumentCanonicalSha256)
	{
		strOutError = IdentityError.empty()
						  ? "Admitted source visual-program document/prepared identity mismatch."
						  : "Admitted source visual-program canonical identity failed: " + IdentityError;
		return false;
	}

	unordered_set<string> SourceVisualTargetElementIds;

	if (pProjection->Get_ProjectionKind() != EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::SOURCE_RECIPE_OVERLAY_V1 &&
		pProjection->Get_ProjectionKind() != EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1)
	{
		strOutError = "Admitted source visual-program projection kind is unsupported.";
		return false;
	}

	for (const EFFECT_VISUAL_PROGRAM_ROW& Row : pProjection->Get_AdmittedRows())
	{
		if (pProjection->Get_ProjectionKind() == EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1)
		{
			if (!Row.LocalDecalPacket.has_value())
			{
				strOutError = "Admitted adapter visual-program row lacks its immutable packet.";
				return false;
			}

			continue;
		}

		if (Row.LocalDecalPacket.has_value())
		{
			strOutError = "Source-recipe overlay visual-program row contains an adapter packet.";
			return false;
		}

		if (!Row.TargetIdentity.has_value() || Row.TargetIdentity->strTargetElementId.empty())
		{
			strOutError = "Admitted source visual-program target closure is invalid.";
			return false;
		}

		const EFFECT_ELEMENT_DESC* const pTarget = Find_ElementById(Document, Row.TargetIdentity->strTargetElementId);

		// 판단 2. SourceVisualTargetElementIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!pTarget || !Matches_VisualTarget(Row.eFamily, *pTarget) ||
			!SourceVisualTargetElementIds.emplace(Row.TargetIdentity->strTargetElementId).second)
		{
			strOutError = "Admitted source visual-program family does not match its unique projected target.";
			return false;
		}
	}

	for (const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Supplemental :
		 pProjection->Get_AdmittedSupplementalElements())
	{
		if (Supplemental.Selector.strEffectAssetId != pProjection->Get_EffectAssetId() ||
			Supplemental.Selector.strOccurrenceId.empty() || Supplemental.TargetIdentity.strTargetElementId.empty())
		{
			strOutError = "Admitted supplemental visual-program identity is invalid.";
			return false;
		}

		const EFFECT_ELEMENT_DESC* const pTarget =
			Find_ElementById(Document, Supplemental.TargetIdentity.strTargetElementId);

		if (nullptr == pTarget)
		{
			strOutError = "Admitted supplemental visual-program target is missing.";
			return false;
		}

		bool_t bSupplementalValid = false;

		if (Supplemental.eFamily == EFFECT_VISUAL_PROGRAM_FAMILY::CASCADE_RIBBON &&
			Supplemental.CascadeRibbonPacket.has_value())
		{
			bSupplementalValid = Validate_CascadeRibbonPacket(Supplemental, *pTarget, strOutError);
		}
		else if (
			Supplemental.eFamily == EFFECT_VISUAL_PROGRAM_FAMILY::ANIMATION_TRAIL &&
			Supplemental.AnimationTrailPacket.has_value())
		{
			const auto& Packet = *Supplemental.AnimationTrailPacket;
			const auto* const pHistory =
				2u == Packet.iPacketVersion ? pProjection->Find_BakedEdgeHistory(Packet.strHistoryId) : nullptr;
			const bool_t bHistoryValid =
				1u == Packet.iPacketVersion ||
				(nullptr != pHistory && pHistory->strHistorySha256 == Packet.strHistorySha256 &&
				 pHistory->strCoordinateBasis == Packet.strCoordinateBasis &&
				 Nearly_EqualTrailValue(pHistory->fPlaybackClampSeconds, Packet.fPlaybackClampSeconds));

			bSupplementalValid = bHistoryValid && Validate_AnimationTrailPacket(Supplemental, *pTarget, strOutError);
		}
		else if (
			Supplemental.eFamily == EFFECT_VISUAL_PROGRAM_FAMILY::LIGHT_PARTICLE &&
			Supplemental.BakedEdgeLightPacket.has_value())
		{
			const auto& Packet = *Supplemental.BakedEdgeLightPacket;
			const auto* const pHistory = pProjection->Find_BakedEdgeHistory(Packet.strHistoryId);
			const bool_t bHistoryValid =
				nullptr != pHistory && pHistory->strHistorySha256 == Packet.strHistorySha256 &&
				pHistory->strCoordinateBasis == Packet.strCoordinateBasis &&
				Nearly_EqualTrailValue(pHistory->fPlaybackClampSeconds, Packet.fHistoryPlaybackClampSeconds);

			bSupplementalValid = bHistoryValid && Validate_BakedEdgeLightPacket(Supplemental, *pTarget, strOutError);
		}

		if (!bSupplementalValid ||
			!SourceVisualTargetElementIds.emplace(Supplemental.TargetIdentity.strTargetElementId).second)
		{
			if (strOutError.empty())
			{
				strOutError = "Typed supplemental target/history closure is invalid.";
			}

			return false;
		}
	}

	const bool_t bSourceVisualProgramActive = !SourceVisualTargetElementIds.empty();

	if (!Stage_PrevalidatedDocumentInternal(
			Document,
			std::move(pPreparedResources),
			bSourceVisualProgramActive,
			true,
			std::move(SourceVisualTargetElementIds),
			strOutError))
	{
		return false;
	}

	m_strSourceVisualProgramStatus =
		"Admitted source visual program staged: " + pProjection->Get_AdmissionTokenSha256();
	m_pSourceVisualProgramProjection = std::move(pProjection);
	strOutError.clear();

	return true;
}

// StagedBoundary의 내용을 m_ReconstructedRuntimeBoundary로 이동해 보관한다. 입력 strOutError와 EFFECT_RECONSTRUCTED_RUNTIME_SEAM::PLAYBACK를 StagedBoundary.Stage에 전달한다.
bool_t CEffectPlayback::Stage_ReconstructedSourceRuntime(
	const EFFECT_DOCUMENT_DESC& Document,
	shared_ptr<const PREPARED_RESOURCES> pPreparedResources,
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
	string& strOutError)
{
	CEffectReconstructedRuntimeBoundary StagedBoundary;

	if (nullptr == pPreparedResources ||
		!StagedBoundary.Stage(std::move(pPreparation), EFFECT_RECONSTRUCTED_RUNTIME_SEAM::PLAYBACK, strOutError))
	{
		if (strOutError.empty())
		{
			strOutError = "Reconstructed source runtime prepared resources are missing.";
		}

		return false;
	}

	shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> StagedPlan;

	if (!CEffectReconstructedExecutionPlanCompiler::Compile_Preparation(
			StagedBoundary.Get_Preparation(),
			StagedPlan,
			strOutError))
	{
		return false;
	}

	EFFECT_DOCUMENT_DESC StagedDocument;

	// 판단 1. Stage_PrevalidatedDocumentInternal도 StagedDocument를 사용하므로 먼저
	// Build_ReconstructedSourceRuntimeDocument의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (nullptr == StagedPlan ||
		!Build_ReconstructedSourceRuntimeDocument(Document, *StagedPlan, StagedDocument, strOutError))
	{
		if (strOutError.empty())
		{
			strOutError = "Reconstructed source runtime plan is missing.";
		}

		return false;
	}

	if (!Stage_PrevalidatedDocumentInternal(
			StagedDocument,
			std::move(pPreparedResources),
			true,
			false,
			{},
			strOutError))
	{
		return false;
	}

	m_ReconstructedRuntimeBoundary = std::move(StagedBoundary);
	m_pReconstructedExecutionPlan = std::move(StagedPlan);
	m_bSourceVisualProgramActive = true;
	m_bRequireSourceVisualTargetClosure = false;
	m_SourceVisualTargetElementIds.clear();
	m_bReconstructedSourceRuntimeActive = true;
	m_strSourceVisualProgramStatus = "Artist 31470 reconstructed source runtime staged; Product remains false.";
	Reset();
	strOutError.clear();

	return true;
}

// MacroUV를 선언한 모듈만 해당 실행 규약을 추가로 검사한다.
static bool_t Has_MacroUV(const EFFECT_SOURCE_MODULE_DESC& module)
{
	// 판단 1. module.Literals의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& literal : module.Literals)
	{
		if (literal.strPropertyPath.starts_with("runtime.macrouv."))
		{
			return true;
		}
	}

	return false;
}

// 호출 위치 · CEffectPlayback::Stage_PrevalidatedDocument
// 입력 Document로 임시 결과 StagedPreparedResources를 구성한다. 검증에 성공했을 때 완성한 값을 pPreparedResources로 옮긴다.
bool_t CEffectPlayback::Stage_PrevalidatedDocumentInternal(
	const EFFECT_DOCUMENT_DESC& Document,
	shared_ptr<const PREPARED_RESOURCES> pPreparedResources,
	const bool_t bSourceVisualProgramActive,
	const bool_t bRequireSourceVisualTargetClosure,
	unordered_set<string> SourceVisualTargetElementIds,
	string& strOutError)
{
	// 판단 1. pPreparedResources의 멤버 pImmutableDocument에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pPreparedResources)
	{
		strOutError = "Prepared Effect playback resources are missing.";
		return false;
	}

	const shared_ptr<const EFFECT_DOCUMENT_DESC> pImmutableDocument = pPreparedResources->pImmutableDocument;

	if (nullptr != pImmutableDocument && pImmutableDocument.get() != &Document)
	{
		strOutError = "Prepared Effect immutable playback document identity mismatches.";
		return false;
	}

	bool_t bStagedHasPortableSourceEvents = false;

	if (!Document.bSourceContract &&
		!Validate_PortableSourceEventRoutes(Document, bStagedHasPortableSourceEvents, strOutError))
	{
		return false;
	}

	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (Element.Material.Execution.bFailClosed && !Element.Material.Execution.bAuthoringApproximate)
		{
			continue;
		}

		for (const EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
		{
			if (!SourceClass_Matches(Module, "particlemodulelocalvectorfield"))
			{
				continue;
			}

			const string_view AssetId = SourceString(Module, "vectorfield.assetid");

			if (!AssetId.empty() && !pPreparedResources->VectorFields.contains(string(AssetId)))
			{
				strOutError = "Prepared source vector field is missing: " + string(AssetId);
				return false;
			}
		}
	}

	/* Prepared resources can be reused for authored value edits and reconstructed
	   runtime documents. Derive dispatch from this staged document, not the
	   resource bundle's earlier document. Resource payloads remain shared. */
	auto StagedPreparedResources = std::make_shared<PREPARED_RESOURCES>(*pPreparedResources);
	StagedPreparedResources->SourceUpdateModules.clear();
	StagedPreparedResources->SourceSpawnRecipes.clear();
	StagedPreparedResources->SourceTransformVelocityElementIndices.clear();
	StagedPreparedResources->SourceVectorFieldModuleIndices.clear();
	StagedPreparedResources->SourceSpawnPerUnitModuleIndices.clear();
	StagedPreparedResources->SourceDeathEventGeneratorElementIds.clear();
	StagedPreparedResources->ParticleProviderElementIndices.clear();
	StagedPreparedResources->SourceDirectLocationModules.clear();
	StagedPreparedResources->SourceWorldCollisionModules.clear();

	if (!Validate_SourceParticleProviders(Document, strOutError))
	{
		return false;
	}

	for (const EFFECT_ELEMENT_DESC& Element : Document.Elements)
	{
		if (!Element.SourceRecipe.strParticleSystemOccurrenceId.empty())
		{
			StagedPreparedResources->ParticleProviderElementIndices.emplace(
				Element.strElementId,
				static_cast<size_t>(&Element - Document.Elements.data()));
		}

		for (size_t moduleIndex = 0u; moduleIndex < Element.SourceRecipe.Modules.size(); ++moduleIndex)
		{
			if (SourceModule_Enabled(Element.SourceRecipe.Modules[moduleIndex]) &&
				Is_SourceEmitterDirect(Element.SourceRecipe.Modules[moduleIndex]))
			{
				StagedPreparedResources->SourceDirectLocationModules.emplace_back(
					static_cast<size_t>(&Element - Document.Elements.data()),
					moduleIndex);
			}
		}

		for (size_t iModule = 0u; iModule < Element.SourceRecipe.Modules.size(); ++iModule)
		{
			if (SourceModule_Enabled(Element.SourceRecipe.Modules[iModule]) &&
				Element.SourceRecipe.Modules[iModule].strClassName == "particlemodulecollision")
			{
				StagedPreparedResources->SourceWorldCollisionModules.emplace_back(
					static_cast<size_t>(&Element - Document.Elements.data()),
					iModule);
			}
		}

		const auto& SpawnRecipe = StagedPreparedResources->SourceSpawnRecipes
									  .emplace(Element.strElementId, SOURCE_SPAWN_RECIPE::Prepare(Element))
									  .first->second;

		if (Element.SourceRecipe.bEnabled && Element.SourceTransformTrack &&
			std::ranges::find(
				SpawnRecipe.Modules,
				SOURCE_SPAWN_MODULE_KIND::VELOCITY_INHERIT_PARENT,
				&SOURCE_SPAWN_RECIPE::MODULE::eKind) != SpawnRecipe.Modules.end())
		{
			StagedPreparedResources->SourceTransformVelocityElementIndices.push_back(
				static_cast<size_t>(&Element - Document.Elements.data()));
		}

		auto& UpdateModules = StagedPreparedResources->SourceUpdateModules[Element.strElementId];

		for (size_t iModule = 0u; iModule < Element.SourceRecipe.Modules.size(); ++iModule)
		{
			const auto& Module = Element.SourceRecipe.Modules[iModule];

			if (!SourceModule_Enabled(Module))
			{
				continue;
			}

			// 판단 2. SourceClass_Matches도 Module를 사용하므로 먼저 Validate_ReconstructedSourceModuleExecutionContract의
			// 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (Element.SourceRecipe.bEnabled && SourceClass_Matches(Module, "particlemodulerequired") &&
				Has_MacroUV(Module) && !Validate_ReconstructedSourceModuleExecutionContract(Module, strOutError))
			{
				return false;
			}

			// Build from this immutable staged document; edits/re-staging rebuild the
			// exact enabled module order, with no RNG/distribution evaluation here.
			if (SourceClass_Matches(Module, "particlemodulespawnperunit"))
			{
				StagedPreparedResources->SourceSpawnPerUnitModuleIndices[Element.strElementId].push_back(iModule);
			}

			if (SourceClass_Matches(Module, "particlemoduleeventgenerator") &&
				SourceString(Module, "events[0].type") == "epet_death")
			{
				StagedPreparedResources->SourceDeathEventGeneratorElementIds.insert(Element.strElementId);
			}

			const auto Kind = Classify_SourceUpdateModule(Module);

			if (Kind != SOURCE_UPDATE_MODULE_KIND::NONE)
			{
				UpdateModules.push_back(SOURCE_UPDATE_MODULE::Prepare(Element, iModule));
			}

			if (Kind == SOURCE_UPDATE_MODULE_KIND::LOCAL_VECTOR_FIELD)
			{
				StagedPreparedResources->SourceVectorFieldModuleIndices[Element.strElementId].push_back(iModule);
			}
		}
	}

	pPreparedResources = std::move(StagedPreparedResources);
	EFFECT_DOCUMENT_DESC StagedOwnedDocument;
	const EFFECT_DOCUMENT_DESC* pStagedDocument = &Document;

	if (nullptr == pImmutableDocument)
	{
		StagedOwnedDocument = Document;
		pStagedDocument = &StagedOwnedDocument;
	}

	unordered_map<string, ELEMENT_STATE> StagedStates;
	unordered_map<string, size_t> StagedTransformMasterIndices;
	unordered_map<string, size_t> ElementIndices;

	for (size_t iElement = 0u; iElement < pStagedDocument->Elements.size(); ++iElement)
	{
		ElementIndices.emplace(pStagedDocument->Elements[iElement].strElementId, iElement);
	}

	f32_t fStagedDuration = 0.f;

	for (const EFFECT_ELEMENT_DESC& Element : pStagedDocument->Elements)
	{
		const bool_t bElementSourceVisualActive =
			bSourceVisualProgramActive &&
			(!bRequireSourceVisualTargetClosure || SourceVisualTargetElementIds.contains(Element.strElementId));

		if (Element.TransformInheritance.bEnabled)
		{
			const auto MasterIterator = ElementIndices.find(Element.TransformInheritance.strMasterElementId);

			// 판단 3. ElementIndices의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
			if (MasterIterator == ElementIndices.end())
			{
				strOutError = "Prepared Effect transform inheritance master is missing.";
				return false;
			}

			if (pStagedDocument->Elements[MasterIterator->second].TransformInheritance.bEnabled)
			{
				strOutError = "Prepared Effect companions must reference one terminal transform master.";
				return false;
			}

			StagedTransformMasterIndices.emplace(Element.strElementId, MasterIterator->second);
		}

		ELEMENT_STATE State;
		State.iRandomState = Hash_RuntimeRandomIdentity(Element) ^ Element.Detail.Particle.iRandomSeed;

		if (0u == State.iRandomState)
		{
			State.iRandomState = 1u;
		}

		Initialize_ModuleRandomStates(Element, State);
		StagedStates.emplace(Element.strElementId, std::move(State));

		const bool_t bElementPlaybackAdmitted =
			Element.bVisible && (Is_EffectElementAuthoringExecutionTarget(Element) ||
								 (Is_EffectFailClosedSourceGeometryCarrier(Element) && bElementSourceVisualActive));

		if (!bElementPlaybackAdmitted)
		{
			continue;
		}

		const f32_t fElementEnd = Calculate_ElementEndSeconds(Element, bElementSourceVisualActive);
		fStagedDuration = (std::max)(fStagedDuration, fElementEnd);
	}

	for (const EFFECT_MODEL_CUE_DESC& Cue : pStagedDocument->ModelCues)
	{
		if (Cue.bVisible)
		{
			fStagedDuration = (std::max)(fStagedDuration, Effect_ModelCueEndSeconds(Cue));
		}
	}

	for (const auto& control : pStagedDocument->OwnerControls)
	{
		// 판단 4. control.Keys에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (!control.Keys.empty())
		{
			fStagedDuration = (std::max)(fStagedDuration, control.fStartSeconds + control.Keys.back().fSeconds);
		}
	}

	m_Document = nullptr == pImmutableDocument ? std::move(StagedOwnedDocument) : EFFECT_DOCUMENT_DESC{};
	m_pPreparedResources = std::move(pPreparedResources);
	m_ReconstructedRuntimeBoundary.Clear();
	m_pReconstructedExecutionPlan.reset();
	m_pSourceVisualProgramProjection.reset();
	m_bSourceVisualProgramActive = bSourceVisualProgramActive;
	m_bRequireSourceVisualTargetClosure = bRequireSourceVisualTargetClosure;
	m_SourceVisualTargetElementIds = std::move(SourceVisualTargetElementIds);
	m_bReconstructedSourceRuntimeActive = false;
	m_bHasPortableSourceEvents = bStagedHasPortableSourceEvents;
	m_strSourceVisualProgramStatus.clear();
	m_States = std::move(StagedStates);
	m_TransformMasterIndices = std::move(StagedTransformMasterIndices);
	m_fDurationSeconds = fStagedDuration;
	m_fSourceLoopEndSeconds = 0.f;
	m_bOwnerSustainedSourceLoops = false;
	Reset();
	strOutError.clear();

	return true;
}

// 원본 시각 프로그램이 활성일 때 대상 제한이 없거나 해당 요소 ID가 승인된 대상 목록에 있어야 재생을 허용한다.
bool_t CEffectPlayback::Is_SourceVisualProgramElementAdmitted(const EFFECT_ELEMENT_DESC& Element) const
{
	return m_bSourceVisualProgramActive &&
		   (!m_bRequireSourceVisualTargetClosure || m_SourceVisualTargetElementIds.contains(Element.strElementId));
}

// Element.bVisible가 유효해야 Is_EffectFailClosedSourceGeometryCarrier의 결과를 돌려준다. 조건이 맞지 않으면 false를 반환한다.
bool_t CEffectPlayback::Is_PlaybackElementAdmitted(const EFFECT_ELEMENT_DESC& Element) const
{
	if (!Element.bVisible)
	{
		return false;
	}

	if (Is_EffectElementAuthoringExecutionTarget(Element))
	{
		return true;
	}

	return Is_EffectFailClosedSourceGeometryCarrier(Element) && Is_SourceVisualProgramElementAdmitted(Element);
}

// 재구성된 데칼은 대상 요소를 찾을 수 있는 행만 재생기에 넘긴다.
static bool_t Is_ProjectedDecalRow(const EFFECT_VISUAL_PROGRAM_ROW& row)
{
	return row.LocalDecalPacket.has_value() && row.TargetIdentity.has_value() &&
		   !row.TargetIdentity->strTargetElementId.empty();
}

bool_t CEffectPlayback::Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
	shared_ptr<const PREPARED_RESOURCES> pPreparedResources,
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
	string& strOutError)
{
	// 판단 1. pProjection의 멤버 Get_Document에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pProjection || !pProjection->Is_Valid() ||
		pProjection->Get_ProjectionKind() != EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::ADAPTER_PACKET_V1 ||
		nullptr == pPreparedResources || nullptr == pPreparation || nullptr == pPreparation->Get_Program() ||
		pProjection->Get_EffectAssetId() != pPreparation->Get_Program()->strRuntimeCatalogAssetId ||
		pProjection->Get_EffectAssetId() != pProjection->Get_Document().strEffectAssetId ||
		pProjection->Get_AdmittedRows().empty() ||
		!std::all_of(
			pProjection->Get_AdmittedRows().begin(),
			pProjection->Get_AdmittedRows().end(),
			Is_ProjectedDecalRow))
	{
		strOutError = "Reconstructed source runtime visual adapter identity is invalid.";
		return false;
	}

	string IdentityError;
	const string DocumentCanonicalSha256 =
		CEffectVisualProgramCorpusCodec::Compute_DocumentCanonicalSha256(pProjection->Get_Document(), IdentityError);

	if (DocumentCanonicalSha256.empty() || pPreparedResources->strEffectAssetId != pProjection->Get_EffectAssetId() ||
		pPreparedResources->strDocumentCanonicalSha256 != DocumentCanonicalSha256)
	{
		strOutError = IdentityError.empty()
						  ? "Reconstructed source runtime visual adapter prepared identity mismatches."
						  : "Reconstructed source runtime visual adapter identity failed: " + IdentityError;
		return false;
	}

	CEffectPlayback AdapterValidator;

	if (!AdapterValidator.Stage_PrevalidatedVisualProgramDocument(pProjection, pPreparedResources, strOutError) ||
		AdapterValidator.Is_SourceVisualProgramActive())
	{
		if (strOutError.empty())
		{
			strOutError = "Reconstructed source runtime visual adapter validation diverged.";
		}

		return false;
	}

	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pCommittedProjection = pProjection;

	if (!Stage_ReconstructedSourceRuntime(
			pProjection->Get_Document(),
			std::move(pPreparedResources),
			std::move(pPreparation),
			strOutError))
	{
		return false;
	}

	m_pSourceVisualProgramProjection = pCommittedProjection;
	m_strSourceVisualProgramStatus = "Reconstructed source runtime staged with immutable visual adapter: " +
									 pCommittedProjection->Get_AdmissionTokenSha256();
	strOutError.clear();

	return true;
}
// StagedBoundary의 내용을 m_ReconstructedRuntimeBoundary로 이동해 보관한다. 0.f 값을 m_fSampleTimeSeconds에 대응시켜 기록한다.
bool_t CEffectPlayback::Stage_ReconstructedRuntimeProgram(
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation, string& strOutError)
{
	CEffectReconstructedRuntimeBoundary StagedBoundary;

	if (!StagedBoundary.Stage(std::move(pPreparation), EFFECT_RECONSTRUCTED_RUNTIME_SEAM::PLAYBACK, strOutError))
	{
		return false;
	}

	shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> StagedPlan;

	if (!CEffectReconstructedExecutionPlanCompiler::Compile_Preparation(
			StagedBoundary.Get_Preparation(),
			StagedPlan,
			strOutError))
	{
		return false;
	}

	m_Document = {};
	m_pPreparedResources.reset();
	m_States.clear();
	m_TransformMasterIndices.clear();
	m_SourceAnchorWorlds.clear();
	m_ParticleParameters.clear();
	m_WorldParameterValues.clear();
	m_WorldParameterDistributions.clear();
	m_strWorldParameterContractError.clear();
	m_PendingSourceEvents.clear();
	m_MissedShowtimeBursts.clear();
	m_PresentedShowtimeBursts.clear();
	m_bShowtimeBurstPresentation = false;
	m_Frame = {};
	m_bFrameInputsDirty = true;
	m_fSampleTimeSeconds = 0.f;
	m_fAccumulatorSeconds = 0.0;
	m_fDurationSeconds = 0.f;
	m_fSourceLoopEndSeconds = 0.f;
	m_bOwnerSustainedSourceLoops = false;
	m_iSimulationStep = 0u;
	m_ReconstructedRuntimeBoundary = std::move(StagedBoundary);
	m_pReconstructedExecutionPlan = std::move(StagedPlan);
	m_pSourceVisualProgramProjection.reset();
	m_bSourceVisualProgramActive = false;
	m_bRequireSourceVisualTargetClosure = false;
	m_SourceVisualTargetElementIds.clear();
	m_bReconstructedSourceRuntimeActive = false;
	m_strSourceVisualProgramStatus.clear();
	strOutError.clear();

	return true;
}

NS_END
