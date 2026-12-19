#include "Effect_Presentation_Internal.h"

// 요청을 대기열에 넣고 레이어를 변경할 수 있을 때 실제 객체를 생성한다.

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

// Effect_Presentation.cpp의 CEffectPresentationService::Spawn에서 succeeded 필드에 값을 기록한다.
struct CEffectPresentationService::EFFECT_SPAWN_FAILURE_DIAGNOSTIC final
{
	~EFFECT_SPAWN_FAILURE_DIAGNOSTIC() noexcept
	{
		// 판단 1. 이펙트 생성이 완료되지 않은 채 범위를 벗어나면 해당 요청의 실패 사유를 진단에 기록한다. 성공한 요청은 건너뛴다.
		if (succeeded)
		{
			return;
		}

		try
		{
			const auto request = m_Preparation.ProductEffectBudgetCosts.find(desc.strEffectAssetId);
			const auto owner = Resolve_Owner(desc);
			EFFECT_SCENE_BUDGET_COST ownerCost;

			for (const auto& active : m_ActiveEffects)
			{
				if (!active.bSupersededRecoveryCue && Same_Owner(Resolve_Owner(active), owner))
				{
					Add_BudgetCost(ownerCost, active.AdmissionCost);
				}
			}

			for (const auto& pending : m_PendingEffectSpawns)
			{
				if (Same_Owner(Resolve_Owner(pending.Desc), owner))
				{
					Add_BudgetCost(ownerCost, pending.AdmissionCost);
				}
			}

			const bool remote = owner.pCharacter && !owner.pCharacter->Is_LocallyControlled();
			const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

			Write_EffectFailureDiagnostic(
				phase,
				"asset=" + desc.strEffectAssetId + " occurrence=" + desc.strOccurrenceId + " level=" +
					std::to_string(desc.iLevelOwnerIndex) + " active_level=" + std::to_string(currentLevel) +
					" active=" + Budget_Diagnostic(Current_ActiveBudget()) +
					" pending=" + Budget_Diagnostic(Current_PendingBudget()) +
					" owner=" + Budget_Diagnostic(ownerCost) + " requested=" +
					(request == m_Preparation.ProductEffectBudgetCosts.end() ? string("unprepared")
																			 : Budget_Diagnostic(request->second)) +
					" remote=" + std::to_string(remote ? 1 : 0) + " admission_policy=validated_resources" +
					" units=effects/particles/mesh/trail/afterimage/light/post/overlay/draw reason=" + status);
		}
		catch (...)
		{
		}
	}
	const EFFECT_SPAWN_DESC& desc;
	const string& status;
	const char* phase;
	bool succeeded = false;
};

// bDescriptorValid 조건이 꺼진 경우 false를 반환한다. Pending를 m_PendingEffectSpawns의 끝에 추가한다. Pending 항목을 m_PendingEffectSpawns 끝에 추가해 수집한 순서를 보존한다.
bool_t CEffectPresentationService::Spawn(const EFFECT_SPAWN_DESC& Desc, string& strOutStatus)
{
	EFFECT_SPAWN_FAILURE_DIAGNOSTIC failureDiagnostic{Desc, strOutStatus, "V1.queue"};

	if (!CEffectReconstructedRuntimeBoundary::Admit_ProductSpawn(Desc.strEffectAssetId, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const EFFECT_OWNER_VIEW Owner = Resolve_Owner(Desc);
	const bool_t bDescriptorValid =
		Owner.Is_Valid() && (!Desc.PendingAdmission || !Desc.PendingAdmission->expired()) &&
		!Desc.strAnchorSlotId.empty() && !Desc.strOccurrenceId.empty() && std::isfinite(Desc.fPlaybackRate) &&
		Desc.fPlaybackRate > 0.f && Desc.fPlaybackRate <= 16.f && std::isfinite(Desc.fInitialSampleTimeSeconds) &&
		Desc.fInitialSampleTimeSeconds >= 0.f && std::isfinite(Desc.fExternalPlaybackEndSeconds) &&
		Desc.fExternalPlaybackEndSeconds >= 0.f &&
		(Desc.fExternalPlaybackEndSeconds == 0.f || Desc.bExternallySampled) &&
		std::isfinite(Desc.fSourceLoopEndSeconds) && Desc.fSourceLoopEndSeconds >= 0.f &&
		(Desc.fSourceLoopEndSeconds == 0.f || (Desc.bExternallySampled && !Desc.bOwnerSustainedSourceLoops)) &&
		EFFECT_FOLLOW_POLICY::END != Desc.eFollowPolicy &&
		Is_ValidCueScaleDescriptor(Desc.eScalePolicy, Desc.vWorldScale) &&
		(!Desc.bUseWorldRoot || Desc.eScalePolicy == VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE) &&
		Is_ValidOrientationDescriptor(Desc) && EFFECT_STOP_POLICY::END != Desc.eStopPolicy &&
		(EFFECT_STOP_POLICY::CUE_END != Desc.eStopPolicy || 0u != Desc.iCueDurationMs) &&
		(Desc.bUseWorldRoot ? (0u != Desc.iWorldRootHandle && Is_NonDegenerateAffineMatrix(Desc.WorldRoot))
							: 0u == Desc.iWorldRootHandle) &&
		(!Desc.bLevelOwned ||
		 (Desc.bUseWorldRoot && Desc.iLevelOwnerIndex == CGameInstance::Get().Get_CurrentLevelID() &&
		  !Desc.strLevelPlacementId.empty())) &&
		std::isfinite(Desc.fLocalBossPreviewClockOffsetSeconds) &&
		(!Desc.bExternallySampled || Desc.bLevelOwned ||
		 (Owner.pBoss && Owner.pBoss->Is_LocalPatternAuthoringPreview())) &&
		(!Desc.bOwnerSustainedSourceLoops ||
		 (!Desc.bExternallySampled && Desc.eStopPolicy == EFFECT_STOP_POLICY::NATURAL &&
		  ((Desc.bUseWorldRoot && !Owner.pCharacter && (Desc.bLevelOwned || Owner.pBoss) &&
			(!Desc.bLevelOwned || !Owner.pBoss)) ||
		   (!Desc.bUseWorldRoot && Desc.bVehicleModelAnchors && Owner.pCharacter && Owner.Get_Model()))));

	if (!bDescriptorValid)
	{
		strOutStatus = "Effect spawn descriptor is invalid or not admitted.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (!m_Preparation.ProductPrewarmQueue.Is_Prepared(Desc.strEffectAssetId))
	{
		strOutStatus = "Effect spawn rejected because its Product target is not prepared.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (Desc.pAuthoringPreview &&
		(!Desc.bLevelOwned || !Desc.bExternallySampled || !Desc.bUseWorldRoot || Desc.bOwnerSustainedSourceLoops ||
		 Desc.bExternalModelCueAnchors || !Desc.pActorAnchorOwner.expired() ||
		 Desc.pAuthoringPreview->document->strEffectAssetId != Desc.strEffectAssetId))
	{
		strOutStatus = "Authoring Effect target requires its external level-owned occurrence.";
		return false;
	}

	const shared_ptr<const EFFECT_DOCUMENT_DESC> pDocument =
		Desc.pAuthoringPreview ? Desc.pAuthoringPreview->document : CEffectCatalog::Find_Loaded(Desc.strEffectAssetId);

	if (nullptr == pDocument)
	{
		strOutStatus = "Effect spawn rejected because its prepared catalog document is absent.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPrepared =
		Desc.pAuthoringPreview ? Desc.pAuthoringPreview->prepared
							   : Find_ProductPrepared(Desc.strEffectAssetId, *pDocument);

	if (nullptr == pPrepared)
	{
		strOutStatus = "Effect spawn rejected because its admitted animation target was not prewarmed.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	shared_ptr<const CEffectScreenOverlayPresentation> ScreenOverlayTemplate;

	if (!m_Preparation.Resolve_ProductScreenOverlayTemplate(Desc.strEffectAssetId, ScreenOverlayTemplate, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const auto Budget = m_Preparation.ProductEffectBudgetCosts.find(Desc.strEffectAssetId);
	const EFFECT_SCENE_BUDGET_COST SelectedBudget =
		Desc.pAuthoringPreview
			? Desc.pAuthoringPreview->budget
			: (Budget == m_Preparation.ProductEffectBudgetCosts.end() ? EFFECT_SCENE_BUDGET_COST{} : Budget->second);

	if (Budget != m_Preparation.ProductEffectBudgetCosts.end())
	{
		Retire_PreviousRecoveryCueBeforeAdmission(Desc, Owner);
	}

	if (Budget == m_Preparation.ProductEffectBudgetCosts.end() ||
		!Validate_BudgetAccounting(Owner, SelectedBudget, true, strOutStatus))
	{
		++m_iSceneBudgetRejectedSpawnCount;

		if (Budget == m_Preparation.ProductEffectBudgetCosts.end())
		{
			strOutStatus = "Effect spawn has no prepared scene-budget receipt.";
		}

		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const auto SameEdge = [&Desc, &Owner](const auto& Effect)
	{
		return Same_Owner(Resolve_Owner(Effect.Desc), Owner) &&
			   (Desc.bLevelOwned || Effect.Desc.iActionStartTick == Desc.iActionStartTick) &&
			   Effect.Desc.strOccurrenceId == Desc.strOccurrenceId;
	};
	const bool_t bActiveDuplicate = std::any_of(
		m_ActiveEffects.begin(),
		m_ActiveEffects.end(),
		[&Desc, &Owner](const ACTIVE_EFFECT& Effect)
		{
			return Same_Owner(Resolve_Owner(Effect), Owner) &&
				   (Desc.bLevelOwned || Effect.iActionStartTick == Desc.iActionStartTick) &&
				   Effect.strOccurrenceId == Desc.strOccurrenceId;
		});

	// 판단 1. 같은 발생이 이미 활성 상태이거나 대기 중이면 요청을 거절한다. 실제 레이어 등록은 갱신 뒤에 수행되므로 호출 성공과 즉시 화면 표시를 구분한다.
	if (bActiveDuplicate || std::any_of(m_PendingEffectSpawns.begin(), m_PendingEffectSpawns.end(), SameEdge))
	{
		strOutStatus = "Duplicate Effect cue edge ignored.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	PENDING_EFFECT_SPAWN Pending;
	Pending.Desc = Desc;
	Pending.iLevelIndex = CGameInstance::Get().Get_CurrentLevelID();
	Pending.AdmissionCost = SelectedBudget;
	m_PendingEffectSpawns.push_back(std::move(Pending));
	strOutStatus = "Queued admitted Effect for post-update layer commit: " + Desc.strEffectAssetId;
	m_Preparation.strStatus = strOutStatus;
	failureDiagnostic.succeeded = true;

	return true;
}

// pDocument가 null인 경우 false를 반환한다. Active를 m_ActiveEffects의 끝에 추가한다. Active 항목을 m_ActiveEffects 끝에 추가해 수집한 순서를 보존한다.
bool_t CEffectPresentationService::Spawn_Immediate(const EFFECT_SPAWN_DESC& Desc, string& strOutStatus)
{
	EFFECT_SPAWN_FAILURE_DIAGNOSTIC failureDiagnostic{Desc, strOutStatus, "V1.spawn"};
	const EFFECT_SLOW_SCOPE_DIAGNOSTIC slowDiagnostic{"V1.spawn.slow", Desc.strEffectAssetId, {}};

	if (!CEffectReconstructedRuntimeBoundary::Admit_ProductSpawn(Desc.strEffectAssetId, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const EFFECT_OWNER_VIEW Owner = Resolve_Owner(Desc);

	// 판단 1. Desc.fPlaybackRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 판단 1-1. 소유자와 발생·앵커, 재생률·외부 시각·루프 범위를 함께 검증한다.
	// 로컬 보스 미리보기 시계와 탑승/캐릭터 앵커처럼 별도 경로가 필요한 옵션은 그 소비자가 있어야 허용한다.
	if (!Owner.Is_Valid() || Desc.strAnchorSlotId.empty() || Desc.strOccurrenceId.empty() ||
		!std::isfinite(Desc.fPlaybackRate) || Desc.fPlaybackRate <= 0.f || Desc.fPlaybackRate > 16.f ||
		!std::isfinite(Desc.fInitialSampleTimeSeconds) || Desc.fInitialSampleTimeSeconds < 0.f ||
		!std::isfinite(Desc.fExternalPlaybackEndSeconds) || Desc.fExternalPlaybackEndSeconds < 0.f ||
		(Desc.fExternalPlaybackEndSeconds > 0.f && !Desc.bExternallySampled) ||
		!std::isfinite(Desc.fSourceLoopEndSeconds) || Desc.fSourceLoopEndSeconds < 0.f ||
		(Desc.fSourceLoopEndSeconds > 0.f && (!Desc.bExternallySampled || Desc.bOwnerSustainedSourceLoops)) ||
		EFFECT_FOLLOW_POLICY::END == Desc.eFollowPolicy ||
		!Is_ValidCueScaleDescriptor(Desc.eScalePolicy, Desc.vWorldScale) ||
		(Desc.bUseWorldRoot && Desc.eScalePolicy != VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE) ||
		!Is_ValidOrientationDescriptor(Desc) || EFFECT_STOP_POLICY::END == Desc.eStopPolicy ||
		(EFFECT_STOP_POLICY::CUE_END == Desc.eStopPolicy && 0u == Desc.iCueDurationMs) ||
		(Desc.bUseWorldRoot ? (0u == Desc.iWorldRootHandle || !Is_NonDegenerateAffineMatrix(Desc.WorldRoot))
							: 0u != Desc.iWorldRootHandle) ||
		(Desc.bLevelOwned &&
		 (!Desc.bUseWorldRoot || Desc.iLevelOwnerIndex != CGameInstance::Get().Get_CurrentLevelID() ||
		  Desc.strLevelPlacementId.empty())) ||
		!std::isfinite(Desc.fLocalBossPreviewClockOffsetSeconds) ||
		(Desc.bExternallySampled && !Desc.bLevelOwned &&
		 (!Owner.pBoss || !Owner.pBoss->Is_LocalPatternAuthoringPreview())) ||
		(Desc.bVehicleModelAnchors &&
		 (nullptr == Owner.pCharacter || Desc.bUseWorldRoot || nullptr == Owner.Get_Model())) ||
		(nullptr != Owner.pActorAnchors &&
		 (!Desc.bLevelOwned || !Desc.bUseWorldRoot || nullptr == Owner.Get_Model())) ||
		(Desc.bOwnerSustainedSourceLoops &&
		 (Desc.bExternallySampled || Desc.eStopPolicy != EFFECT_STOP_POLICY::NATURAL ||
		  !((Desc.bUseWorldRoot && !Owner.pCharacter && (Desc.bLevelOwned || Owner.pBoss) &&
			 (!Desc.bLevelOwned || !Owner.pBoss)) ||
			(!Desc.bUseWorldRoot && Desc.bVehicleModelAnchors && Owner.pCharacter && Owner.Get_Model())))))
	{
		strOutStatus = "Effect spawn descriptor is invalid or not admitted.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (!m_Preparation.ProductPrewarmQueue.Is_Prepared(Desc.strEffectAssetId))
	{
		strOutStatus = "Effect spawn rejected because its Product target is not prepared.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (Desc.pAuthoringPreview &&
		(!Desc.bLevelOwned || !Desc.bExternallySampled || !Desc.bUseWorldRoot || Desc.bOwnerSustainedSourceLoops ||
		 Desc.bExternalModelCueAnchors || !Desc.pActorAnchorOwner.expired() ||
		 Desc.pAuthoringPreview->document->strEffectAssetId != Desc.strEffectAssetId))
	{
		strOutStatus = "Authoring Effect target requires its external level-owned occurrence.";
		return false;
	}

	const shared_ptr<const EFFECT_DOCUMENT_DESC> pDocument =
		Desc.pAuthoringPreview ? Desc.pAuthoringPreview->document : CEffectCatalog::Find_Loaded(Desc.strEffectAssetId);

	if (nullptr == pDocument)
	{
		strOutStatus = "Effect spawn rejected because its prepared catalog document is absent.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> pPrepared =
		Desc.pAuthoringPreview ? Desc.pAuthoringPreview->prepared
							   : Find_ProductPrepared(Desc.strEffectAssetId, *pDocument);

	if (nullptr == pPrepared)
	{
		strOutStatus = "Effect spawn rejected because its admitted animation target was not prewarmed.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	shared_ptr<const CEffectScreenOverlayPresentation> ScreenOverlayTemplate;

	if (!m_Preparation.Resolve_ProductScreenOverlayTemplate(Desc.strEffectAssetId, ScreenOverlayTemplate, strOutStatus))
	{
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const auto Budget = m_Preparation.ProductEffectBudgetCosts.find(Desc.strEffectAssetId);
	const EFFECT_SCENE_BUDGET_COST SelectedBudget =
		Desc.pAuthoringPreview
			? Desc.pAuthoringPreview->budget
			: (Budget == m_Preparation.ProductEffectBudgetCosts.end() ? EFFECT_SCENE_BUDGET_COST{} : Budget->second);

	if (Budget != m_Preparation.ProductEffectBudgetCosts.end())
	{
		Retire_PreviousRecoveryCueBeforeAdmission(Desc, Owner);
	}

	if (Budget == m_Preparation.ProductEffectBudgetCosts.end() ||
		!Validate_BudgetAccounting(Owner, SelectedBudget, false, strOutStatus))
	{
		++m_iSceneBudgetRejectedSpawnCount;

		if (Budget == m_Preparation.ProductEffectBudgetCosts.end())
		{
			strOutStatus = "Effect spawn has no prepared scene-budget receipt.";
		}

		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const bool Duplicate = std::any_of(
		m_ActiveEffects.begin(),
		m_ActiveEffects.end(),
		[&Desc, &Owner](const ACTIVE_EFFECT& Effect)
		{
			return Same_Owner(Resolve_Owner(Effect), Owner) &&
				   (Desc.bLevelOwned || Effect.iActionStartTick == Desc.iActionStartTick) &&
				   Effect.strOccurrenceId == Desc.strOccurrenceId;
		});

	if (Duplicate)
	{
		strOutStatus = "Duplicate Effect cue edge ignored.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	float4x4_t Root{};

	if (Desc.bUseWorldRoot)
	{
		Root = Desc.WorldRoot;
	}
	else
	{
		float4x4_t Anchor{};

		// 판단 2. Try_ComposeCueScalePolicyRoot도 Anchor를 사용하므로 먼저 Resolve_Anchor의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (!Resolve_Anchor(Owner, Desc.strAnchorSlotId, Anchor))
		{
			strOutStatus = "Effect anchor is missing on the owner skeleton.";
			m_Preparation.strStatus = strOutStatus;
			return false;
		}

		if (!Try_ComposeCueScalePolicyRoot(
				Desc.LocalTransform,
				Desc.eScalePolicy,
				Desc.vWorldScale,
				Anchor,
				Desc.eOrientationPolicy,
				Desc.fActionFacingYawDegrees,
				Root))
		{
			strOutStatus = "Effect cue root transform is invalid.";
			m_Preparation.strStatus = strOutStatus;
			return false;
		}
	}

	vector<SOURCE_ANCHOR_REQUEST> SourceAnchorRequests = Collect_SourceAnchorRequests(*pDocument);
	CEffectObject::EFFECT_OBJECT_DESC ObjectDesc{};
	ObjectDesc.pControlOwner = Owner.pCharacter;
	ObjectDesc.bExplicitControlOwner = true;
	ObjectDesc.bControlPreview = Desc.bExternallySampled;
	ObjectDesc.iControlActionStartTick = Desc.bVehicleModelAnchors ? 0u : Desc.iActionStartTick;

	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProjection =
		Desc.pAuthoringPreview ? nullptr : CEffectCatalog::Find_VisualProjection(Desc.strEffectAssetId);

	ObjectDesc.pDocument = nullptr == pVisualProjection ? pDocument.get() : nullptr;
	ObjectDesc.pPreparedResources = pPrepared;
	ObjectDesc.pVisualProgramProjection = pVisualProjection;
	ObjectDesc.pScreenOverlayPresentationTemplate = ScreenOverlayTemplate;
	ObjectDesc.RootWorld = Root;
	ObjectDesc.bAutoPlay = false;
	ObjectDesc.bRequirePreparedResources = true;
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
		strOutStatus = "EffectObject clone failed.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const shared_ptr<CEffectObject> pEffect = std::dynamic_pointer_cast<CEffectObject>(pGameObject);

	// 판단 3. pEffect의 멤버 Enable_OwnerSustainedSourceLoops에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pEffect)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);
		strOutStatus = "EffectObject prototype returned the wrong type.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	const EFFECT_RENDER_PREWARM_PROBE ProbeAfter = CEffectDocumentRenderer::Get_PrewarmProbe();

	// 판단 3-1. 예열된 발생에 객체만 붙일 때 디스크 읽기나 코어·인스턴스 버퍼 생성은 일어나지 않아야 한다.
	// 계수가 바뀌거나 준비본 연결 횟수가 맞지 않으면 그 객체를 레이어에서 제거한다.
	if (ProbeAfter.iCoreBuildCount != ProbeBefore.iCoreBuildCount ||
		ProbeAfter.iModelDiskLoadCount != ProbeBefore.iModelDiskLoadCount ||
		ProbeAfter.iTextureDiskLoadCount != ProbeBefore.iTextureDiskLoadCount ||
		ProbeAfter.iVectorFieldDiskLoadCount != ProbeBefore.iVectorFieldDiskLoadCount ||
		ProbeAfter.iMutableInstanceBufferBuildCount != ProbeBefore.iMutableInstanceBufferBuildCount ||
		ProbeAfter.iSynchronousDocumentStageCount != ProbeBefore.iSynchronousDocumentStageCount ||
		ProbeAfter.iPreparedAttachCount != ProbeBefore.iPreparedAttachCount + 1u)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);
		strOutStatus = "Effect spawn violated the prepared no-I/O/no-GPU-allocation resource contract.";
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (Desc.bOwnerSustainedSourceLoops && !pEffect->Enable_OwnerSustainedSourceLoops(strOutStatus))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (Desc.fSourceLoopEndSeconds > 0.f &&
		!pEffect->Set_SourceLoopEndSeconds(Desc.fSourceLoopEndSeconds, strOutStatus))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (Owner.pCharacter)
	{
		const weak_ptr<Client::CCharacter> weak = Owner.pCharacter;
		const bool preview = Desc.bExternallySampled;
		pEffect->Set_PresentationControlOwner(weak, preview, Desc.bVehicleModelAnchors ? 0u : Desc.iActionStartTick);
		pEffect->Set_AfterimageOwnerProvider(
			[weak,
			 preview](uint32_t part, bool_t onlyLocal, vector<Client::CSkeletalAfterimage::MODEL_VIEW>& views) -> bool_t
			{
				const auto character = weak.lock();

				// 판단 4. character의 멤버 Collect_PresentationAfterimageModels에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
				if (!character)
				{
					return false;
				}

				if (onlyLocal && !CEffectPresentationService::Is_CameraPresentationOwner(character.get()) && !preview)
				{
					views.clear();
					return true;
				}

				return character->Collect_PresentationAfterimageModels(part, views);
			});
	}

	if (Desc.pAuthoringPreview && Desc.pAuthoringPreview->drawElementIds &&
		!pEffect->Set_SubmissionElementSet(*Desc.pAuthoringPreview->drawElementIds, strOutStatus))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	if (Desc.bExternalModelCueAnchors)
	{
		pEffect->Use_ExternalModelCueAnchors();
	}

	if (!Desc.strElementId.empty() && !pEffect->Select_OccurrenceElement(Desc.strElementId, strOutStatus))
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);
		m_Preparation.strStatus = strOutStatus;
		return false;
	}

	vector<string> subjectElements, otherElements;
	const bool subjectVisible = Owner.pCharacter && Is_CameraPresentationOwner(Owner.pCharacter.get());

	if (Owner.pCharacter && !Desc.bExternallySampled)
	{
		const auto cameraDefinition = m_ProductCameraCache.find(Desc.strEffectAssetId);

		if (cameraDefinition != m_ProductCameraCache.end() && cameraDefinition->second.value &&
			!cameraDefinition->second.value->localOnlyElementIds.empty())
		{
			const auto& localIds = cameraDefinition->second.value->localOnlyElementIds;

			// 판단 5. localIds에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
			for (const auto& id : localIds)
			{
				if (std::none_of(
						pDocument->Elements.begin(),
						pDocument->Elements.end(),
						[&id](const auto& element)
						{
							return element.strElementId == id;
						}))
				{
					CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);
					strOutStatus = "Recovery local-only visibility names an absent source element: " + id;
					m_Preparation.strStatus = strOutStatus;
					return false;
				}
			}

			// 판단 6. subjectElements에 넣을 값은 pDocument->Elements의 각 항목에서 가져온다.
			for (const auto& element : pDocument->Elements)
			{
				if (Desc.strElementId.empty() || Desc.strElementId == element.strElementId)
				{
					subjectElements.push_back(element.strElementId);

					if (!std::binary_search(localIds.begin(), localIds.end(), element.strElementId))
					{
						otherElements.push_back(element.strElementId);
					}
				}
			}

			if (!pEffect->Set_SubmissionElementSet(subjectVisible ? subjectElements : otherElements, strOutStatus))
			{
				CGameInstance::Get().Remove_GameObject_from_Layer(iLevelIndex, EFFECT_LAYER, pGameObject);
				m_Preparation.strStatus = strOutStatus;
				return false;
			}
		}
	}

	pEffect->Set_ScreenPostPlaybackEnd(Desc.fExternalPlaybackEndSeconds);
	ACTIVE_EFFECT Active;
	Active.pObject = pEffect;
	Active.CameraSubjectElementIds = std::move(subjectElements);
	Active.OtherPlayerElementIds = std::move(otherElements);
	Active.bCameraSubjectElementsVisible = subjectVisible;
	Active.pOwner = Owner.pCharacter;
	Active.pBossOwner = Owner.pBoss;
	Active.pActorAnchorOwner = Owner.pActorAnchors;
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
	Active.bPreserveBossActionTail = Desc.bPreserveBossActionTail;
	Active.iCueDurationMs = Desc.iCueDurationMs;
	Active.iActionStartTick = Desc.iActionStartTick;
	Active.iCueStartMs = Desc.iCueStartMs;
	Active.strOccurrenceId = Desc.strOccurrenceId;
	Active.fPlaybackRate = Desc.fPlaybackRate;
	Active.fElapsedCueTimeSeconds = Desc.fInitialSampleTimeSeconds;
	Active.fPendingInitialSampleTimeSeconds = Desc.fInitialSampleTimeSeconds;
	Active.SourceAnchorRequests = std::move(SourceAnchorRequests);
	Active.AdmissionCost = SelectedBudget;
	Active.iWorldRootHandle = Desc.iWorldRootHandle;
	Active.WorldRoot = Desc.WorldRoot;
	Active.bLevelOwned = Desc.bLevelOwned;
	Active.bExternallySampled = Desc.bExternallySampled;

	if (!Desc.bLevelOwned && Owner.pBoss && !Is_CinematicIndependentMapTail(Desc) &&
		((Desc.bExternallySampled && Owner.pBoss->Is_LocalPatternAuthoringPreview()) ||
		 (!Desc.bExternallySampled && Desc.bPreserveBossActionTail && Desc.eStopPolicy == EFFECT_STOP_POLICY::CUE_END &&
		  Desc.iCueDurationMs != 0u)))
	{
		Active.bInspectionVisible = !Owner.pBoss->Is_CinematicPresentationSuppressed();
		pEffect->Set_InspectionVisible(Active.bInspectionVisible);
	}

	Active.fLocalBossPreviewClockOffsetSeconds = Desc.fLocalBossPreviewClockOffsetSeconds;
	Active.fSourceLoopEndSeconds = Desc.fSourceLoopEndSeconds;
	Active.fExternalPlaybackEndSeconds = Desc.fExternalPlaybackEndSeconds;
	Active.ExternalTransformProvider = Desc.ExternalTransformProvider;
	Active.ExternalPresentationRoot = Desc.ExternalPresentationRoot;
	Active.ExternalPresentationPostTransform = Desc.ExternalPresentationPostTransform;
	Active.ExternalPresentationParameters = Desc.ExternalPresentationParameters;
	Active.strLevelPlacementId = Desc.strLevelPlacementId;
	Active.bVehicleModelAnchors = Desc.bVehicleModelAnchors;

	if (Desc.bAllowOffscreenPause && Desc.bLevelOwned && Desc.bUseWorldRoot && Desc.bOwnerSustainedSourceLoops &&
		!Desc.bExternallySampled && !Desc.bExternalModelCueAnchors && !Desc.ExternalTransformProvider &&
		!Owner.pCharacter && !Owner.pBoss && !Owner.pActorAnchors && Active.SourceAnchorRequests.empty() &&
		CEffectPlayback::Try_GetStaticSourceLoopBounds(*pDocument, Desc.WorldRoot, Active.fAmbientWorldRadius))
	{
		Active.bDeferredAmbientPresentation = true;
		Active.bStaticAmbientBoundsValid = true;
		pEffect->Use_ExplicitRenderSubmission();
		pEffect->Set_Visible(false);
	}

	m_ActiveEffects.push_back(std::move(Active));
	strOutStatus = "Spawned admitted Effect: " + Desc.strEffectAssetId;
	m_Preparation.strStatus = strOutStatus;
	failureDiagnostic.succeeded = true;

	return true;
}

NS_END
