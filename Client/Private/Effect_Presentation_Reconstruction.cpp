#include "Effect_Presentation_Internal.h"

// 복원된 문서의 미리보기와 실제 재생 요청을 준비한다.

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

// 복원형 런타임 경계에서 표현 준비가 성공한 뒤 해당 결과와 상태를 서비스에 반영한다.
bool_t CEffectPresentationService::Prepare_ReconstructedRuntimeProgram(
	const string& strEffectAssetId,
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& OutPreparation,
	string& strOutStatus)
{
	if (!CEffectReconstructedRuntimeBoundary::Prepare_Presentation(strEffectAssetId, OutPreparation, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	strOutStatus = "Prepared reconstructed Effect program for inspection.";
	m_Preparation.strStatus = strOutStatus;

	return true;
}

// Validate_Artist31470CoreDocument( Document, iVisibleElementCount, strOutStatus) 검사를 통과하지 못한 경우 false를 반환한다. Staged의 내용을 m_Preparation.ReconstructedArtist31470로 이동해 보관한다.
bool_t CEffectPresentationService::Prepare_ReconstructedArtist31470(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, string& strOutStatus)
{
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation;

	if (!CEffectReconstructedRuntimeBoundary::Prepare_Presentation(
			string(RECONSTRUCTED_ARTIST_31470_ASSET_ID),
			pPreparation,
			strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> pEntry = pPreparation->Get_CatalogEntry();
	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> pProgram = pPreparation->Get_Program();

	// 판단 1. pEntry의 멤버 Get_OccurrenceTuning에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pEntry || nullptr == pProgram || pEntry->Get_Program().get() != pProgram.get() ||
		pEntry->Get_Identity().strEffectAssetId != RECONSTRUCTED_ARTIST_31470_ASSET_ID ||
		pProgram->Admission.bRuntimeExecution || pProgram->Admission.bProduct)
	{
		strOutStatus = "Artist 31470 reconstructed preparation identity is invalid.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	RECONSTRUCTED_SOURCE_RUNTIME_CACHE_VIEW Cached;
	string strCacheStatus;

	if (m_Preparation.Resolve_Artist31470Cache(nullptr, Cached, strCacheStatus) &&
		Cached.pPreparation->Get_CatalogEntry().get() == pEntry.get())
	{
		strOutStatus = "Artist Core F (33) shared document/prepared cache is already prepared.";
		m_Preparation.strStatus = strOutStatus;
		return true;
	}

	EFFECT_DOCUMENT_DESC Document;

	if (!CEffectReconstructedSourceRuntimeFactory::Build_Document(
			pPreparation,
			Document,
			strOutStatus,
			RECONSTRUCTED_ARTIST_31470_VISUAL_SCOPE))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (const shared_ptr<const EFFECT_OCCURRENCE_TUNING_DOCUMENT> pTuning = pEntry->Get_OccurrenceTuning();
		nullptr != pTuning &&
		!CEffectOccurrenceTuningCodec::Apply_ToProjectedDocument(Document, *pProgram, *pTuning, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	uint32_t iVisibleElementCount = 0u;

	// 판단 2. Create_Artist31470VisualAdapterProjection도 Document를 사용하므로 먼저
	// Validate_Artist31470CoreDocument의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_Artist31470CoreDocument(Document, iVisibleElementCount, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProjection;

	if (!Create_Artist31470VisualAdapterProjection(Document, pVisualProjection, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const shared_ptr<const EFFECT_DOCUMENT_DESC> pDocument = pVisualProjection->Get_DocumentShared();
	shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPrepared;

	if (!CEffectDocumentRenderer::Prepare_ReconstructedSourceRuntimeWithVisualProgramAdapter(
			std::move(pDevice),
			std::move(pContext),
			pPreparation,
			pVisualProjection,
			pPrepared,
			strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (nullptr == pPrepared)
	{
		strOutStatus = "Artist 31470 reconstructed resource preparation returned no result.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	RECONSTRUCTED_SOURCE_RUNTIME_CACHE Staged;
	Staged.pPreparation = std::move(pPreparation);
	Staged.pDocument = pDocument;
	Staged.pVisualProjection = std::move(pVisualProjection);
	Staged.pPrepared = std::move(pPrepared);
	Staged.eVisualScope = RECONSTRUCTED_ARTIST_31470_VISUAL_SCOPE;
	Staged.iGeneration = m_Preparation.Next_Artist31470CacheGeneration();
	Staged.iVisibleElementCount = iVisibleElementCount;

	if (0u == Staged.iGeneration)
	{
		strOutStatus = "Artist Core F shared cache generation is exhausted.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	m_Preparation.ReconstructedArtist31470 = std::move(Staged);
	m_Preparation.LastArtist31470ToolPreviewConsumption = {};
	m_Preparation.LastArtist31470GameplayConsumption = {};
	m_Preparation.iArtist31470ToolPreviewConsumeCount = 0u;
	m_Preparation.iArtist31470GameplayConsumeCount = 0u;
	strOutStatus =
		"Artist Core F (33) shared cache prepared: MeshParticle 13, SpriteParticle 16, DecalParticle 3, CascadeRibbon 1; PointLight/ScreenPost stay deferred and Product remains false.";
	m_Preparation.strStatus = strOutStatus;

	return true;
}

// Cache.pPreparation 값을 인자 OutPreparation에 기록한다.
bool_t CEffectPresentationService::Acquire_ReconstructedArtist31470(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& OutPreparation,
	string& strOutStatus)
{
	OutPreparation.reset();

	if (!Prepare_ReconstructedArtist31470(std::move(pDevice), std::move(pContext), strOutStatus))
	{
		return false;
	}

	RECONSTRUCTED_SOURCE_RUNTIME_CACHE_VIEW Cache;

	if (!m_Preparation.Resolve_Artist31470Cache(nullptr, Cache, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	OutPreparation = Cache.pPreparation;
	strOutStatus = "Artist Core F (33) shared cache acquired; Product remains false.";
	m_Preparation.strStatus = strOutStatus;

	return true;
}

// pObject가 null인 경우 또는 pExpectedPreparation가 null인 경우 false를 반환한다. 입력 pObject와 pExpectedPreparation, ConsumedIdentity를 Attach_Artist31470CoreCache에 전달한다.
bool_t CEffectPresentationService::Stage_ReconstructedArtist31470Preview(
	const shared_ptr<CEffectObject>& pObject,
	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pExpectedPreparation,
	string& strOutStatus)
{
	if (nullptr == pObject || nullptr == pExpectedPreparation)
	{
		strOutStatus = "Artist Core F preview object/expected cache identity is invalid.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	EFFECT_ARTIST_31470_CACHE_IDENTITY ConsumedIdentity;

	if (!m_Preparation.Attach_Artist31470CoreCache(pObject, pExpectedPreparation, ConsumedIdentity, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	m_Preparation.Record_Artist31470ToolPreviewConsumption(ConsumedIdentity);
	strOutStatus = "Artist Core F (33) Tool preview consumed the shared document/prepared cache.";
	m_Preparation.strStatus = strOutStatus;

	return true;
}

// 복원형 원본 런타임 캐시를 조회해 해당 발생 정보를 임시로 구성한다. 성공한 경우에만 준비된 상세 결과를 넘긴다.
bool_t CEffectPresentationService::Get_ReconstructedOccurrenceInfo(
	const string& strEffectAssetId,
	const string& strOccurrenceId,
	EFFECT_RECONSTRUCTED_OCCURRENCE_INFO& OutInfo,
	string& strOutStatus)
{
	OutInfo = {};
	RECONSTRUCTED_SOURCE_RUNTIME_CACHE_VIEW Cache;

	if (!m_Preparation.Resolve_Artist31470Cache(nullptr, Cache, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> pProgram = Cache.pPreparation->Get_Program();

	// 판단 1. pProgram의 멤버 Emitters에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pProgram || pProgram->strRuntimeCatalogAssetId != strEffectAssetId)
	{
		strOutStatus = "Reconstructed occurrence does not belong to the prepared Effect.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const auto Emitter = std::find_if(
		pProgram->Emitters.begin(),
		pProgram->Emitters.end(),
		[&strOccurrenceId](const EFFECT_RUNTIME_PROGRAM_EMITTER& Candidate)
		{
			return Candidate.Row.strId == strOccurrenceId;
		});

	// 판단 2. pProgram->Emitters의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 m_Preparation.strStatus에 strOutStatus 값을
	// 저장한다.
	if (Emitter == pProgram->Emitters.end())
	{
		strOutStatus = "Reconstructed occurrence ID is not in the prepared Program.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const auto Element = std::find_if(
		Cache.pDocument->Elements.begin(),
		Cache.pDocument->Elements.end(),
		[&Emitter](const EFFECT_ELEMENT_DESC& Candidate)
		{
			return Candidate.strElementId == Emitter->strSourceElementId;
		});

	if (Element == Cache.pDocument->Elements.end())
	{
		strOutStatus = "Reconstructed occurrence projected Element is missing.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const auto Assign = [](const array<double, 3u>& Source, float3_t& Target)
	{
		// 판단 3. Value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (std::any_of(
				Source.begin(),
				Source.end(),
				[](const double Value)
				{
					return !std::isfinite(Value) || Value < -static_cast<double>(FLT_MAX) ||
						   Value > static_cast<double>(FLT_MAX);
				}))
		{
			return false;
		}

		Target = {static_cast<float>(Source[0]), static_cast<float>(Source[1]), static_cast<float>(Source[2])};
		return true;
	};
	EFFECT_RECONSTRUCTED_OCCURRENCE_INFO Staged;
	Staged.strEffectAssetId = strEffectAssetId;
	Staged.strOccurrenceId = Emitter->Row.strId;
	Staged.strSourceOccurrenceRowSha256 = Emitter->Row.strRowSha256;
	Staged.strSourceElementId = Emitter->strSourceElementId;
	Staged.strSourceEmitterPath = Emitter->strSourceEmitterPath;
	Staged.eRenderer = Emitter->eRenderer;

	if (!Assign(Emitter->CueLocalTransform.vPosition, Staged.SourceLocalTransform.vPosition) ||
		!Assign(Emitter->CueLocalTransform.vRotationDegrees, Staged.SourceLocalTransform.vRotationDegrees) ||
		!Assign(Emitter->CueLocalTransform.vScale, Staged.SourceLocalTransform.vScale))
	{
		strOutStatus = "Reconstructed occurrence source transform is non-finite.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	Staged.EffectiveLocalTransform.vPosition = Element->Detail.Transform.vPosition;
	Staged.EffectiveLocalTransform.vRotationDegrees = Element->Detail.Transform.vRotationDegrees;
	Staged.EffectiveLocalTransform.vScale = Element->Detail.Transform.vScale;
	OutInfo = std::move(Staged);
	strOutStatus.clear();

	return true;
}

// pProgram가 null인 경우 false를 반환한다. 입력 Tuning와 StagedDocument, strOutStatus를 CEffectOccurrenceTuningCodec::Apply_ToProjectedDocument에 전달한다.
bool_t CEffectPresentationService::Stage_ReconstructedOccurrenceTuningPreview(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const shared_ptr<CEffectObject>& pObject,
	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pExpectedPreparation,
	const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Tuning,
	string& strOutStatus)
{
	if (nullptr == pDevice || nullptr == pContext || nullptr == pObject || nullptr == pExpectedPreparation)
	{
		strOutStatus = "Occurrence tuning preview object/preparation is invalid.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	RECONSTRUCTED_SOURCE_RUNTIME_CACHE_VIEW Cache;

	if (!m_Preparation.Resolve_Artist31470Cache(pExpectedPreparation, Cache, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> pProgram = Cache.pPreparation->Get_Program();

	if (nullptr == pProgram)
	{
		strOutStatus = "Occurrence tuning preview Program is unavailable.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	EFFECT_DOCUMENT_DESC StagedDocument = *Cache.pDocument;

	if (!CEffectOccurrenceTuningCodec::Apply_ToProjectedDocument(StagedDocument, *pProgram, Tuning, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	uint32_t iVisibleElementCount = 0u;

	// 판단 1. Create_Artist31470VisualAdapterProjection도 StagedDocument를 사용하므로 먼저
	// Validate_Artist31470CoreDocument의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_Artist31470CoreDocument(StagedDocument, iVisibleElementCount, strOutStatus) ||
		iVisibleElementCount != Cache.Identity.iVisibleElementCount)
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Occurrence tuning changed the prepared visual scope.";
		}

		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProjection;

	if (!Create_Artist31470VisualAdapterProjection(StagedDocument, pVisualProjection, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPrepared;

	if (!CEffectDocumentRenderer::Prepare_ReconstructedSourceRuntimeWithVisualProgramAdapter(
			std::move(pDevice),
			std::move(pContext),
			Cache.pPreparation,
			pVisualProjection,
			pPrepared,
			strOutStatus) ||
		nullptr == pPrepared)
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Occurrence tuning visual adapter prewarm returned no result.";
		}

		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (!pObject->Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(
			pVisualProjection,
			pPrepared,
			Cache.pPreparation,
			strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	m_Preparation.Record_Artist31470ToolPreviewConsumption(Cache.Identity);
	strOutStatus = "Occurrence tuning staged object-locally; shared Product cache is unchanged.";
	m_Preparation.strStatus = strOutStatus;

	return true;
}

// pProgram가 null인 경우 false를 반환한다. 입력 Overlay와 StagedDocument, strOutStatus를 CEffectSourceAuthoringOverlayCodec::Apply_ToProjectedDocument에 전달한다.
bool_t CEffectPresentationService::Stage_ReconstructedSourceAuthoringOverlayPreview(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const shared_ptr<CEffectObject>& pObject,
	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pExpectedPreparation,
	const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Overlay,
	string& strOutStatus)
{
	if (nullptr == pDevice || nullptr == pContext || nullptr == pObject || nullptr == pExpectedPreparation)
	{
		strOutStatus = "Source authoring overlay preview object/preparation is invalid.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	RECONSTRUCTED_SOURCE_RUNTIME_CACHE_VIEW Cache;

	if (!m_Preparation.Resolve_Artist31470Cache(pExpectedPreparation, Cache, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> pProgram = Cache.pPreparation->Get_Program();

	if (nullptr == pProgram)
	{
		strOutStatus = "Source authoring overlay preview Program is unavailable.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	/* The overlay is applied to an object-local document copy.  Its codec has no
	   representation for Renderer, SourceRecipe, attachment, preparation,
	   module or distribution fields, so those admitted source authorities are
	   carried unchanged into the same visual-adapter prewarm transaction. */
	EFFECT_DOCUMENT_DESC StagedDocument = *Cache.pDocument;

	if (!CEffectSourceAuthoringOverlayCodec::Apply_ToProjectedDocument(
			StagedDocument,
			*pProgram,
			Overlay,
			strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	uint32_t iVisibleElementCount = 0u;

	// 판단 1. Create_Artist31470VisualAdapterProjection도 StagedDocument를 사용하므로 먼저
	// Validate_Artist31470CoreDocument의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_Artist31470CoreDocument(StagedDocument, iVisibleElementCount, strOutStatus) ||
		iVisibleElementCount != Cache.Identity.iVisibleElementCount)
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Source authoring overlay changed the prepared visual scope.";
		}

		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProjection;

	if (!Create_Artist31470VisualAdapterProjection(StagedDocument, pVisualProjection, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPrepared;

	if (!CEffectDocumentRenderer::Prepare_ReconstructedSourceRuntimeWithVisualProgramAdapter(
			std::move(pDevice),
			std::move(pContext),
			Cache.pPreparation,
			pVisualProjection,
			pPrepared,
			strOutStatus) ||
		nullptr == pPrepared)
	{
		if (strOutStatus.empty())
		{
			strOutStatus = "Source authoring overlay prewarm returned no result.";
		}

		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (!pObject->Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(
			pVisualProjection,
			pPrepared,
			Cache.pPreparation,
			strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	m_Preparation.Record_Artist31470ToolPreviewConsumption(Cache.Identity);
	strOutStatus =
		"Source authoring overlay staged object-locally; immutable source preparation and shared Product cache are unchanged.";
	m_Preparation.strStatus = strOutStatus;

	return true;
}

// 도화가 31470 이펙트의 소유 캐릭터 약한 참조를 잠그고 복원형 발생을 준비한다. 처리 결과는 서비스 상태에도 남긴다.
bool_t CEffectPresentationService::Spawn_ReconstructedArtist31470(const EFFECT_SPAWN_DESC& Desc, string& strOutStatus)
{
	const shared_ptr<CCharacter> pOwner = Desc.pOwner.lock();

	// 판단 1. Desc.fPlaybackRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 판단 1-1. 도화가 31470의 전투 발생은 실제 소유 모델의 root에서 지정한 발생·행동 틱으로 시작한다.
	// 재생률·배율 정책·방향·중단 정책이 맞아야 해당 경로로 생성한다.
	if (Desc.strEffectAssetId != RECONSTRUCTED_ARTIST_31470_ASSET_ID || nullptr == pOwner ||
		nullptr == pOwner->Get_BodyModel() || Desc.strAnchorSlotId != "root" || Desc.strOccurrenceId.empty() ||
		0u == Desc.iActionStartTick || !std::isfinite(Desc.fPlaybackRate) ||
		std::abs(Desc.fPlaybackRate - 1.f) > 1.0e-6f || !std::isfinite(Desc.fInitialSampleTimeSeconds) ||
		Desc.fInitialSampleTimeSeconds < 0.f || EFFECT_FOLLOW_POLICY::END == Desc.eFollowPolicy ||
		!Is_ValidCueScaleDescriptor(Desc.eScalePolicy, Desc.vWorldScale) ||
		Desc.eScalePolicy != VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE ||
		!Is_ValidOrientationDescriptor(Desc) || EFFECT_STOP_POLICY::NATURAL != Desc.eStopPolicy)
	{
		strOutStatus = "Artist Core F gameplay spawn descriptor is invalid.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	RECONSTRUCTED_SOURCE_RUNTIME_CACHE_VIEW Cache;

	if (!m_Preparation.Resolve_Artist31470Cache(nullptr, Cache, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	EFFECT_SCENE_BUDGET_COST AdmissionCost;
	const EFFECT_OWNER_VIEW Owner{pOwner, nullptr};

	// 판단 2. Resolve_Anchor도 Owner를 사용하므로 먼저 Validate_BudgetAccounting의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (nullptr == Cache.pDocument || !Estimate_DocumentBudget(*Cache.pDocument, AdmissionCost, strOutStatus) ||
		!Validate_BudgetAccounting(Owner, AdmissionCost, true, strOutStatus))
	{
		++m_iSceneBudgetRejectedSpawnCount;
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (std::any_of(
			m_ActiveEffects.begin(),
			m_ActiveEffects.end(),
			[&Desc, &pOwner](const ACTIVE_EFFECT& Effect)
			{
				return Effect.pOwner.lock() == pOwner && Effect.iActionStartTick == Desc.iActionStartTick &&
					   Effect.strOccurrenceId == Desc.strOccurrenceId;
			}))
	{
		strOutStatus = "Duplicate Artist 31470 action edge ignored.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	float4x4_t Anchor{};

	if (!Resolve_Anchor(Owner, Desc.strAnchorSlotId, Anchor))
	{
		strOutStatus = "Artist 31470 root anchor is missing.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	vector<SOURCE_ANCHOR_REQUEST> SourceAnchorRequests = Collect_ReconstructedAnchorRequests(Cache.pPreparation);

	if (!Has_ExactArtist31470AnchorContract(SourceAnchorRequests))
	{
		strOutStatus = "Artist 31470 five equal WP_SDM_R_Battle binding rows are unavailable.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	float4x4_t Root{};

	if (!Try_ComposeCueScalePolicyRoot(
			Desc.LocalTransform,
			Desc.eScalePolicy,
			Desc.vWorldScale,
			Anchor,
			Desc.eOrientationPolicy,
			Desc.fActionFacingYawDegrees,
			Root))
	{
		strOutStatus = "Artist 31470 root transform is invalid.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	ARTIST_31470_TRANSFORM_HISTORY ArtistTransformHistory;

	if (!Prepare_Artist31470TransformHistory(
			pOwner,
			SourceAnchorRequests,
			Root,
			Desc.fInitialSampleTimeSeconds,
			ArtistTransformHistory,
			strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	CEffectObject::EFFECT_OBJECT_DESC ObjectDesc{};
	ObjectDesc.RootWorld = Root;
	ObjectDesc.bAutoPlay = false;
	ObjectDesc.fPlaybackRate = Desc.fPlaybackRate;

	const uint32_t iLevelIndex = CGameInstance::Get().Get_CurrentLevelID();

	const EFFECT_RENDER_PREWARM_PROBE ProbeBefore = CEffectDocumentRenderer::Get_PrewarmProbe();
	shared_ptr<CGameObject> pGameObject;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				ETOUI(LEVEL::STATIC),
				L"Prototype_GameObject_EffectObject",
				iLevelIndex,
				EFFECT_LAYER,
				&ObjectDesc,
				&pGameObject)))
	{
		strOutStatus = "Artist 31470 EffectObject clone failed.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const shared_ptr<CEffectObject> pEffect = std::dynamic_pointer_cast<CEffectObject>(pGameObject);
	EFFECT_ARTIST_31470_CACHE_IDENTITY ConsumedIdentity;

	// 판단 3. pEffect의 멤버 Set_SampleTimeWithTransformHistory에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pEffect ||
		!m_Preparation.Attach_Artist31470CoreCache(pEffect, Cache.pPreparation, ConsumedIdentity, strOutStatus))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);

		if (nullptr == pEffect)
		{
			strOutStatus = "Artist 31470 EffectObject prototype type mismatch.";
		}

		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const EFFECT_RENDER_PREWARM_PROBE ProbeAfter = CEffectDocumentRenderer::Get_PrewarmProbe();

	// 판단 3-1. 준비 자원을 붙이는 동안 코어·모델·텍스처·버퍼를 다시 만들거나 문서를 동기 준비하면 예열을 우회한 것이다.
	// 전후 계수를 대조해 방금 넣은 객체를 레이어에서 회수한다.
	if (ProbeAfter.iCoreBuildCount != ProbeBefore.iCoreBuildCount ||
		ProbeAfter.iModelDiskLoadCount != ProbeBefore.iModelDiskLoadCount ||
		ProbeAfter.iTextureDiskLoadCount != ProbeBefore.iTextureDiskLoadCount ||
		ProbeAfter.iVectorFieldDiskLoadCount != ProbeBefore.iVectorFieldDiskLoadCount ||
		ProbeAfter.iMutableInstanceBufferBuildCount != ProbeBefore.iMutableInstanceBufferBuildCount ||
		ProbeAfter.iSynchronousDocumentStageCount != ProbeBefore.iSynchronousDocumentStageCount ||
		ProbeAfter.iPreparedAttachCount != ProbeBefore.iPreparedAttachCount + 1u)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);
		strOutStatus = "Artist 31470 action edge violated the prepared no-I/O/no-GPU-allocation contract.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	ACTIVE_EFFECT Active;
	Active.pObject = pEffect;
	Active.pOwner = pOwner;
	Active.iLevelIndex = iLevelIndex;
	Active.strEffectAssetId = Desc.strEffectAssetId;
	Active.strAnchorSlotId = Desc.strAnchorSlotId;
	Active.LocalTransform = Desc.LocalTransform;
	Active.eFollowPolicy = Desc.eFollowPolicy;
	Active.eScalePolicy = Desc.eScalePolicy;
	Active.vWorldScale = Desc.vWorldScale;
	Active.eOrientationPolicy = Desc.eOrientationPolicy;
	Active.fActionFacingYawDegrees = Desc.fActionFacingYawDegrees;
	Active.eStopPolicy = Desc.eStopPolicy;
	Active.iCueDurationMs = Desc.iCueDurationMs;
	Active.iActionStartTick = Desc.iActionStartTick;
	Active.iCueStartMs = Desc.iCueStartMs;
	Active.strOccurrenceId = Desc.strOccurrenceId;
	Active.fPlaybackRate = Desc.fPlaybackRate;
	Active.fElapsedCueTimeSeconds = Desc.fInitialSampleTimeSeconds;
	Active.fPendingInitialSampleTimeSeconds = Desc.fInitialSampleTimeSeconds;
	Active.SourceAnchorRequests = std::move(SourceAnchorRequests);
	Active.Artist31470TransformHistory = std::move(ArtistTransformHistory);
	Active.AdmissionCost = AdmissionCost;

	const EFFECT_FIXED_STEP_TRANSFORM_PROVIDER TransformProvider =
		[&Active](const f32_t fSampleTimeSeconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample, string& strOutError)
	{
		return Build_Artist31470TransformSample(Active, fSampleTimeSeconds, OutSample, strOutError);
	};
	string strHistoryError;

	if (!pEffect
			 ->Set_SampleTimeWithTransformHistory(Desc.fInitialSampleTimeSeconds, TransformProvider, strHistoryError))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);
		strOutStatus = "Artist 31470 initial transform-history seek failed: " + strHistoryError;
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const f64_t fCommittedHistoryClock = pEffect->Get_PreviewFixedStepClockSeconds();

	if (!std::isfinite(fCommittedHistoryClock) || fCommittedHistoryClock < 0.0 ||
		fCommittedHistoryClock > static_cast<f64_t>(Desc.fInitialSampleTimeSeconds) + 1.0e-5)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);
		strOutStatus = "Artist 31470 initial transform-history clock is invalid.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	Active.fElapsedCueTimeSeconds = static_cast<f32_t>(fCommittedHistoryClock);
	Active.bPendingInitialSeek = false;
	m_ActiveEffects.push_back(std::move(Active));
	m_Preparation.Record_Artist31470GameplayConsumption(ConsumedIdentity);
	strOutStatus =
		"Artist Core F (33) gameplay consumed the shared cache with an instance-local fixed-step anchor history.";
	m_Preparation.strStatus = strOutStatus;

	return true;
}

// OutProbe.Current에 Cache.Identity 값을 기록한다.
bool_t CEffectPresentationService::Get_ReconstructedArtist31470CacheProbe(
	EFFECT_ARTIST_31470_CACHE_PROBE& OutProbe, string& strOutStatus)
{
	OutProbe = {};
	RECONSTRUCTED_SOURCE_RUNTIME_CACHE_VIEW Cache;

	if (!m_Preparation.Resolve_Artist31470Cache(nullptr, Cache, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	OutProbe.Current = Cache.Identity;
	OutProbe.LastToolPreviewConsumption = m_Preparation.LastArtist31470ToolPreviewConsumption;
	OutProbe.LastGameplayConsumption = m_Preparation.LastArtist31470GameplayConsumption;
	OutProbe.iToolPreviewConsumeCount = m_Preparation.iArtist31470ToolPreviewConsumeCount;
	OutProbe.iGameplayConsumeCount = m_Preparation.iArtist31470GameplayConsumeCount;
	strOutStatus = "Artist Core F (33) shared-cache identity/provenance probe resolved.";
	m_Preparation.strStatus = strOutStatus;

	return true;
}

NS_END
