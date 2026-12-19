#include "Effect_Presentation_Internal.h"

// 월드에 배치한 효과를 핸들로 생성하고 시간을 이동한다.

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

// SpawnDesc, Desc.RootWorld, OutHandle를 Spawn_WorldRoot에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CEffectPresentationService::Spawn_WorldRoot(
	const EFFECT_WORLD_ROOT_SPAWN_DESC& Desc, EFFECT_WORLD_ROOT_HANDLE& OutHandle, string& strOutStatus)
{
	OutHandle = {};

	// 판단 1. Desc.fInitialSampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (Desc.strEffectAssetId.empty() || Desc.strOccurrenceId.empty() || 0u == Desc.iSpawnTick ||
		nullptr == Desc.pBossBudgetAndLifetimeOwner.lock() || !Is_NonDegenerateAffineMatrix(Desc.RootWorld) ||
		!std::isfinite(Desc.fInitialSampleTimeSeconds) || Desc.fInitialSampleTimeSeconds < 0.f)
	{
		strOutStatus = "World-root Effect spawn descriptor is invalid.";
		return false;
	}

	EFFECT_SPAWN_DESC SpawnDesc;
	SpawnDesc.strEffectAssetId = Desc.strEffectAssetId;
	SpawnDesc.pBossOwner = Desc.pBossBudgetAndLifetimeOwner;
	SpawnDesc.strAnchorSlotId = "root";
	SpawnDesc.eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
	SpawnDesc.eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
	SpawnDesc.iActionStartTick = Desc.iSpawnTick;
	SpawnDesc.strOccurrenceId = Desc.strOccurrenceId;
	SpawnDesc.fInitialSampleTimeSeconds = Desc.fInitialSampleTimeSeconds;

	return Spawn_WorldRoot(SpawnDesc, Desc.RootWorld, OutHandle, strOutStatus);
}

// 입력 strOutStatus와 SpawnDesc를 Spawn에 전달한다.
bool_t CEffectPresentationService::Spawn_WorldRoot(
	const EFFECT_SPAWN_DESC& CueDesc,
	const float4x4_t& RootWorld,
	EFFECT_WORLD_ROOT_HANDLE& OutHandle,
	string& strOutStatus)
{
	OutHandle = {};

	if (CueDesc.strEffectAssetId.empty() || CueDesc.strOccurrenceId.empty() ||
		(0u == CueDesc.iActionStartTick && !CueDesc.bOwnerSustainedSourceLoops) ||
		nullptr == CueDesc.pBossOwner.lock() || !CueDesc.pOwner.expired() || CueDesc.bLevelOwned ||
		CueDesc.bUseWorldRoot || 0u != CueDesc.iWorldRootHandle || !Is_NonDegenerateAffineMatrix(RootWorld) ||
		!Is_ValidCueScaleDescriptor(CueDesc.eScalePolicy, CueDesc.vWorldScale))
	{
		strOutStatus = "World-root boss cue descriptor is invalid.";
		return false;
	}

	EFFECT_SPAWN_DESC SpawnDesc = CueDesc;
	// Preserve map ownership through the world-root adapter for cinematic visibility.
	SpawnDesc.strAnchorSlotId = CueDesc.strAnchorSlotId == "map" ? "map" : "root";
	SpawnDesc.LocalTransform = {};
	SpawnDesc.eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
	SpawnDesc.vWorldScale = {1.f, 1.f, 1.f};
	SpawnDesc.bUseWorldRoot = true;
	SpawnDesc.iWorldRootHandle = m_iNextWorldRootHandle;
	SpawnDesc.WorldRoot = RootWorld;

	if (!Spawn(SpawnDesc, strOutStatus))
	{
		return false;
	}

	OutHandle.iValue = m_iNextWorldRootHandle++;

	// 판단 1. 월드 루트 핸들 0은 무효 표식이다. 실제 발생 생성이 성공했을 때만 번호를 진행하고 순환 시 0을 건너뛴다.
	if (0u == m_iNextWorldRootHandle)
	{
		m_iNextWorldRootHandle = 1u;
	}

	return true;
}

// 입력 strOutStatus와 spawn를 Spawn에 전달한다.
bool_t CEffectPresentationService::Spawn_LevelPlacement(
	const EFFECT_LEVEL_PLACEMENT_SPAWN_DESC& Desc, EFFECT_WORLD_ROOT_HANDLE& OutHandle, string& strOutStatus)
{
	OutHandle = {};

	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	// 판단 1. Desc.fInitialSampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 판단 1-1. 현재 레벨의 배치 ID·자산, 유효한 월드 루트와 시작 시각이 있어야 한다.
	// 외부 앵커·시간 샘플링·소유 루프의 조합이 맞지 않으면 배치 발생을 생성하지 않는다.
	if (Desc.iLevelIndex >= ETOUI(LEVEL::END) || Desc.iLevelIndex != currentLevel || Desc.strPlacementId.empty() ||
		Desc.strEffectAssetId.empty() || !Is_NonDegenerateAffineMatrix(Desc.RootWorld) ||
		!std::isfinite(Desc.fInitialSampleTimeSeconds) || Desc.fInitialSampleTimeSeconds < 0.f ||
		(Desc.bExternalModelCueAnchors && !Desc.bExternallySampled) ||
		(Desc.bOwnerSustainedSourceLoops && Desc.bExternallySampled) || !std::isfinite(Desc.fSourceLoopEndSeconds) ||
		Desc.fSourceLoopEndSeconds < 0.f ||
		(Desc.fSourceLoopEndSeconds > 0.f && (!Desc.bExternallySampled || Desc.bOwnerSustainedSourceLoops)))
	{
		strOutStatus = "Level-placement Effect spawn descriptor is invalid.";
		return false;
	}

	EFFECT_SPAWN_DESC spawn;
	spawn.strEffectAssetId = Desc.strEffectAssetId;
	spawn.strElementId = Desc.strElementId;
	spawn.strAnchorSlotId = "level-placement";
	spawn.eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
	spawn.eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
	spawn.iActionStartTick = Desc.iSpawnTick;
	spawn.strOccurrenceId = Desc.strPlacementId;
	spawn.fInitialSampleTimeSeconds = Desc.fInitialSampleTimeSeconds;
	spawn.bUseWorldRoot = true;
	spawn.iWorldRootHandle = m_iNextWorldRootHandle;
	spawn.WorldRoot = Desc.RootWorld;
	spawn.bLevelOwned = true;
	spawn.iLevelOwnerIndex = Desc.iLevelIndex;
	spawn.bExternallySampled = Desc.bExternallySampled;
	spawn.bOwnerSustainedSourceLoops = Desc.bOwnerSustainedSourceLoops;
	spawn.bAllowOffscreenPause = Desc.bAllowOffscreenPause;
	spawn.fSourceLoopEndSeconds = Desc.fSourceLoopEndSeconds;
	spawn.bExternalModelCueAnchors = Desc.bExternalModelCueAnchors;
	spawn.pActorAnchorOwner = Desc.pAnchorOwner;
	spawn.strLevelPlacementId = Desc.strPlacementId;
	spawn.pAuthoringPreview = Desc.pAuthoringPreview;

	if (!Spawn(spawn, strOutStatus))
	{
		return false;
	}

	OutHandle.iValue = m_iNextWorldRootHandle++;

	if (0u == m_iNextWorldRootHandle)
	{
		m_iNextWorldRootHandle = 1u;
	}

	return true;
}

// 입력 context로 임시 결과 staged를 구성한다. 검증에 성공했을 때 완성한 값을 target로 옮긴다.
bool_t CEffectPresentationService::Prepare_WorldPreviewTarget(
	ComPtr<ID3D11Device> device,
	ComPtr<ID3D11DeviceContext> context,
	const EFFECT_DOCUMENT_DESC& document,
	shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>& target,
	string& status,
	const vector<string>* drawElementIds)
{
	// A Movie's original world placement has no Character bone owner. Preserve
	// that boundary instead of silently dropping a newly edited bone attachment.
	// 판단 1. std::none_of도 document를 사용하므로 먼저 Collect_SourceAnchorRequests의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (document.strEffectAssetId.empty() || !Collect_SourceAnchorRequests(document).empty())
	{
		status = "Movie Effect preview requires WORLD elements without Character bone bindings.";
		return false;
	}

	auto staged = std::make_shared<EFFECT_WORLD_PREVIEW_TARGET>();

	if (drawElementIds)
	{
		staged->drawElementIds = *drawElementIds;
		auto& ids = *staged->drawElementIds;
		std::sort(ids.begin(), ids.end());

		if (std::adjacent_find(ids.begin(), ids.end()) != ids.end())
		{
			status = "Element submission visibility contains duplicate IDs.";
			return false;
		}

		// 판단 2. ids에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
		for (const auto& id : ids)
		{
			// 판단 2-1. document.Elements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (id.empty() || std::none_of(
								  document.Elements.begin(),
								  document.Elements.end(),
								  [&id](const auto& element)
								  {
									  return element.strElementId == id;
								  }))
			{
				status = "Element submission visibility names a missing row.";
				return false;
			}
		}
	}

	// Prepared resource signatures include the immutable Document's address.
	// Prepare and attach the same owned object for the entire preview lifetime.
	staged->document = std::make_shared<const EFFECT_DOCUMENT_DESC>(document);

	if (!Estimate_DocumentBudget(*staged->document, staged->budget, status) ||
		!CEffectDocumentRenderer::Prepare_AuthoringDocument(
			device,
			context,
			*staged->document,
			staged->prepared,
			status))
	{
		return false;
	}

	target = std::move(staged);
	status.clear();

	return true;
}

// 월드 루트 미리보기 핸들과 대체 대상을 먼저 검증·준비한다. 전체가 준비돼야 교체하고 중복 핸들이나 실패가 있으면 준비 중 생성한 객체를 정리한다.
bool_t CEffectPresentationService::Replace_WorldRootPreviews(
	const vector<pair<EFFECT_WORLD_ROOT_HANDLE, shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>>>& replacements,
	string& status)
{
	// CEffectPresentationService::Replace_WorldRootPreviews의 staged에서 active, visible를 함께 보관한다.
	struct REPLACEMENT final
	{
		size_t active = SIZE_MAX, pending = SIZE_MAX;
		bool visible = true;
		ACTIVE_EFFECT state;
		shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET> target;
		shared_ptr<CEffectObject> object;
	};
	vector<REPLACEMENT> staged;
	set<uint64_t> handles;
	auto cleanup = [&]
	{
		for (const auto& value : staged)
		{
			if (value.object)
			{
				CGameInstance::Get().Remove_GameObject_from_Layer(value.state.iLevelIndex, EFFECT_LAYER, value.object);
			}
		}
	};

	for (const auto& [handle, target] : replacements)
	{
		// 판단 1. handles의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 cleanup을 호출한다.
		if (!handle.Is_Valid() || !handles.insert(handle.iValue).second)
		{
			status = "Movie Effect replacement contains an invalid or repeated handle.";
			cleanup();
			return false;
		}

		REPLACEMENT value;
		value.target = target;

		for (size_t i = 0; i < m_ActiveEffects.size(); ++i)
		{
			if (m_ActiveEffects[i].iWorldRootHandle == handle.iValue)
			{
				value.active = i;
				value.state = m_ActiveEffects[i];
				break;
			}
		}

		if (value.active == SIZE_MAX)
		{
			for (size_t i = 0; i < m_PendingEffectSpawns.size(); ++i)
			{
				const auto& pending = m_PendingEffectSpawns[i];
				const auto& desc = pending.Desc;

				if (desc.iWorldRootHandle != handle.iValue)
				{
					continue;
				}

				value.pending = i;
				value.state.iLevelIndex = pending.iLevelIndex;
				value.state.strEffectAssetId = desc.strEffectAssetId;
				value.state.bLevelOwned = desc.bLevelOwned;
				value.state.bExternallySampled = desc.bExternallySampled;
				value.state.WorldRoot = desc.WorldRoot;
				value.state.fPendingInitialSampleTimeSeconds = desc.fInitialSampleTimeSeconds;
				value.state.fSourceLoopEndSeconds = desc.fSourceLoopEndSeconds;
				value.state.fExternalPlaybackEndSeconds = desc.fExternalPlaybackEndSeconds;
				value.state.ExternalTransformProvider = desc.ExternalTransformProvider;
				value.state.ExternalPresentationRoot = desc.ExternalPresentationRoot;
				value.state.ExternalPresentationPostTransform = desc.ExternalPresentationPostTransform;
				value.state.ExternalPresentationParameters = desc.ExternalPresentationParameters;
				break;
			}
		}

		if ((value.active == SIZE_MAX && value.pending == SIZE_MAX) || !value.state.bLevelOwned ||
			!value.state.bExternallySampled || value.state.iLevelIndex != CGameInstance::Get().Get_CurrentLevelID() ||
			!value.state.SourceAnchorRequests.empty() ||
			(target && target->document->strEffectAssetId != value.state.strEffectAssetId))
		{
			status = "Movie Effect replacement no longer matches an external WORLD occurrence.";
			cleanup();
			return false;
		}

		const auto document = target ? target->document : CEffectCatalog::Find_Loaded(value.state.strEffectAssetId);
		const auto projection = target ? nullptr : CEffectCatalog::Find_VisualProjection(value.state.strEffectAssetId);
		const auto prepared =
			target ? target->prepared
				   : (document ? Find_ProductPrepared(value.state.strEffectAssetId, *document) : nullptr);
		const auto budget = m_Preparation.ProductEffectBudgetCosts.find(value.state.strEffectAssetId);

		// 판단 2. m_Preparation.ProductEffectBudgetCosts의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (!document || !prepared || (!target && budget == m_Preparation.ProductEffectBudgetCosts.end()) ||
			!Collect_SourceAnchorRequests(*document).empty())
		{
			status = "Movie Effect replacement has no matching prepared WORLD document.";
			cleanup();
			return false;
		}

		value.state.AdmissionCost = target ? target->budget : budget->second;
		CEffectObject::EFFECT_OBJECT_DESC desc{};
		// Clone the ordinary empty Tool object first so a failed prepared
		// attachment can report its exact codec/runtime reason before rollback.
		desc.RootWorld = value.state.WorldRoot;
		desc.bAutoPlay = false;
		desc.bExplicitControlOwner = true;
		desc.bControlPreview = true;
		shared_ptr<CGameObject> object;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					ETOUI(LEVEL::STATIC),
					L"Prototype_GameObject_EffectObject",
					value.state.iLevelIndex,
					EFFECT_LAYER,
					&desc,
					&object)))
		{
			status = "Movie Effect replacement could not stage its prepared object.";
			cleanup();
			return false;
		}

		value.object = std::dynamic_pointer_cast<CEffectObject>(object);

		// 판단 3. value.object의 멤버 Set_Visible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!value.object)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(value.state.iLevelIndex, EFFECT_LAYER, object);
			status = "Movie Effect replacement prototype has the wrong type.";
			cleanup();
			return false;
		}

		value.object->Set_Visible(false);

		const bool attached = projection
								  ? value.object->Stage_PrevalidatedVisualProgramDocument(projection, prepared, status)
								  : value.object->Stage_PreparedDocument(*document, prepared, status);

		if (!attached || (target && target->drawElementIds &&
						  !value.object->Set_SubmissionElementSet(*target->drawElementIds, status)))
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(value.state.iLevelIndex, EFFECT_LAYER, value.object);
			status = "Movie Effect prepared attachment failed for " + value.state.strEffectAssetId + ": " + status;
			cleanup();
			return false;
		}

		if (value.state.pObject)
		{
			value.visible = value.state.pObject->Is_Visible();
			value.object->Preserve_StartingSceneCapture(*value.state.pObject);
		}

		value.state.pObject = value.object;
		value.state.bExternalHistorySampled = false;
		value.state.bPendingInitialSeek = true;
		value.object->Set_ScreenPostPlaybackEnd(value.state.fExternalPlaybackEndSeconds);
		staged.push_back(std::move(value));
		auto& candidate = staged.back();

		if ((candidate.state.fSourceLoopEndSeconds > 0.f &&
			 !candidate.object->Set_SourceLoopEndSeconds(candidate.state.fSourceLoopEndSeconds, status)) ||
			(candidate.state.ExternalTransformProvider &&
			 !Commit_ExternalTransformHistorySample(candidate.state, status)))
		{
			cleanup();
			return false;
		}

		if (!candidate.state.ExternalTransformProvider)
		{
			candidate.object->Set_SampleTime(candidate.state.fPendingInitialSampleTimeSeconds);
		}
	}

	// Check the exact final reservation once: old occurrences being replaced
	// do not count twice, and multiple new candidates share one aggregate.
	EFFECT_SCENE_BUDGET_COST finalBudget;
	bool budgetValid = true;

	for (size_t i = 0; i < m_ActiveEffects.size(); ++i)
	{
		if (!m_ActiveEffects[i].bSupersededRecoveryCue && std::none_of(
															  staged.begin(),
															  staged.end(),
															  [i](const auto& value)
															  {
																  return value.active == i;
															  }))
		{
			budgetValid &= Add_BudgetCost(finalBudget, m_ActiveEffects[i].AdmissionCost);
		}
	}

	for (size_t i = 0; i < m_PendingEffectSpawns.size(); ++i)
	{
		if (std::none_of(
				staged.begin(),
				staged.end(),
				[i](const auto& value)
				{
					return value.pending == i;
				}))
		{
			budgetValid &= Add_BudgetCost(finalBudget, m_PendingEffectSpawns[i].AdmissionCost);
		}
	}

	for (const auto& value : staged)
	{
		budgetValid &= Add_BudgetCost(finalBudget, value.state.AdmissionCost);
	}

	if (!budgetValid)
	{
		status = "Movie Effect replacement cost accounting overflowed.";
		cleanup();
		return false;
	}

	// Every replacement is drawable at the current external clock before any
	// existing object or pending request changes. Handle identities are retained.
	for (auto& value : staged)
	{
		if (value.pending != SIZE_MAX)
		{
			auto& pending = m_PendingEffectSpawns[value.pending];
			pending.Desc.pAuthoringPreview = value.target;
			pending.AdmissionCost = value.state.AdmissionCost;
			CGameInstance::Get().Remove_GameObject_from_Layer(value.state.iLevelIndex, EFFECT_LAYER, value.object);
		}
		else
		{
			auto& active = m_ActiveEffects[value.active];
			const auto previous = active.pObject;
			active = std::move(value.state);
			active.pObject->Set_InspectionVisible(active.bInspectionVisible);
			active.pObject->Set_Visible(value.visible);

			if (previous)
			{
				CGameInstance::Get().Remove_GameObject_from_Layer(active.iLevelIndex, EFFECT_LAYER, previous);
			}
		}

		value.object.reset();
	}

	status = "Movie Effect elements updated at the current movie clock.";

	return true;
}

// 호출 위치 · CClassSelectionPresentation::Sample_Effects(ClassSelectionPresentation.cpp)
// Handle가 유효하지 않은 경우 또는 Is_NonDegenerateAffineMatrix(RootWorld) 검사를 통과하지 못한 경우 false를 반환한다. 입력 RootWorld를 Effect.pObject->Set_RootWorldForNextUpdate에 전달한다.
bool_t CEffectPresentationService::Update_WorldRoot(const EFFECT_WORLD_ROOT_HANDLE Handle, const float4x4_t& RootWorld)
{
	if (!Handle.Is_Valid() || !Is_NonDegenerateAffineMatrix(RootWorld))
	{
		return false;
	}

	// 판단 1. 아직 대기 중이면 생성 설명의 루트를 바꾸고, 이미 활성화된 경우에는 살아 있는 객체의 핸들로 찾는다. 같은 갱신을 한 발생에 두 번 적용하지 않는다.
	for (PENDING_EFFECT_SPAWN& Pending : m_PendingEffectSpawns)
	{
		if (Pending.Desc.iWorldRootHandle == Handle.iValue)
		{
			Pending.Desc.WorldRoot = RootWorld;
			return true;
		}
	}

	for (ACTIVE_EFFECT& Effect : m_ActiveEffects)
	{
		if (Effect.iWorldRootHandle == Handle.iValue && nullptr != Effect.pObject)
		{
			// Existing world-space particles can retain the previous root. Once moved,
			// keep this occurrence visible instead of trusting a new static sphere.
			if (Effect.bDeferredAmbientPresentation &&
				std::memcmp(&Effect.WorldRoot, &RootWorld, sizeof(RootWorld)) != 0)
			{
				Effect.bStaticAmbientBoundsValid = false;
			}

			Effect.WorldRoot = RootWorld;
			Effect.pObject->Set_RootWorldForNextUpdate(RootWorld);
			return true;
		}
	}

	return false;
}

// 호출 위치 · CClassSelectionPresentation::Sample_Effects(ClassSelectionPresentation.cpp)
// 입력 fEndSeconds와 strOutStatus를 effect.pObject->Set_SourceLoopEndSeconds에 전달한다.
bool_t CEffectPresentationService::Set_WorldRootSourceLoopEndSeconds(
	const EFFECT_WORLD_ROOT_HANDLE Handle, const f32_t fEndSeconds, string& strOutStatus)
{
	// 판단 1. fEndSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Handle.Is_Valid() || !std::isfinite(fEndSeconds) || fEndSeconds <= 0.f)
	{
		strOutStatus = "Source loop continuation needs a valid handle and finite positive end.";
		return false;
	}

	for (auto& pending : m_PendingEffectSpawns)
	{
		if (pending.Desc.iWorldRootHandle == Handle.iValue)
		{
			if (!pending.Desc.bExternallySampled || pending.Desc.bOwnerSustainedSourceLoops ||
				pending.Desc.fSourceLoopEndSeconds <= 0.f || fEndSeconds < pending.Desc.fSourceLoopEndSeconds)
			{
				strOutStatus = "Only an admitted external source loop may extend its end.";
				return false;
			}

			pending.Desc.fSourceLoopEndSeconds = fEndSeconds;
			strOutStatus.clear();
			return true;
		}
	}

	for (auto& effect : m_ActiveEffects)
	{
		if (effect.iWorldRootHandle == Handle.iValue && effect.pObject)
		{
			if (!effect.bExternallySampled)
			{
				strOutStatus = "Source loop continuation requires an external clock.";
				return false;
			}

			if (!effect.pObject->Set_SourceLoopEndSeconds(fEndSeconds, strOutStatus))
			{
				return false;
			}

			effect.fSourceLoopEndSeconds = fEndSeconds;
			return true;
		}
	}

	strOutStatus = "Source loop continuation handle is no longer active.";

	return false;
}

// 호출 위치 · CClassSelectionPresentation::Sample_Effects(ClassSelectionPresentation.cpp)
bool_t CEffectPresentationService::Seek_WorldRoot(
	const EFFECT_WORLD_ROOT_HANDLE Handle,
	const f32_t fSampleTimeSeconds,
	const EFFECT_FIXED_STEP_TRANSFORM_PROVIDER& TransformProvider,
	const bool_t bRebuildHistory,
	const f32_t fPlaybackEndSeconds,
	const float4x4_t* pPresentationRoot,
	const vector<EFFECT_PARAMETER_INPUT>* pPresentationParameters,
	const float4x4_t* pPresentationPostTransform)
{
	string parameterError;

	// 판단 1. fSampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if ((pPresentationParameters &&
		 (!pPresentationRoot || !TransformProvider ||
		  !CEffectDistribution::Validate_ParameterInputs(*pPresentationParameters, parameterError))) ||
		(pPresentationRoot && (!TransformProvider || !Is_NonDegenerateAffineMatrix(*pPresentationRoot))) ||
		(pPresentationPostTransform &&
		 (!TransformProvider || !Is_NonDegenerateAffineMatrix(*pPresentationPostTransform))) ||
		!Handle.Is_Valid() || !std::isfinite(fSampleTimeSeconds) || fSampleTimeSeconds < 0.f ||
		!std::isfinite(fPlaybackEndSeconds) || fPlaybackEndSeconds < 0.f)
	{
		return false;
	}

	for (PENDING_EFFECT_SPAWN& pending : m_PendingEffectSpawns)
	{
		if (pending.Desc.iWorldRootHandle == Handle.iValue)
		{
			if ((TransformProvider || fPlaybackEndSeconds > 0.f) && !pending.Desc.bExternallySampled)
			{
				return false;
			}

			pending.Desc.fExternalPlaybackEndSeconds = fPlaybackEndSeconds;
			pending.Desc.fInitialSampleTimeSeconds = fSampleTimeSeconds;
			pending.Desc.ExternalTransformProvider = TransformProvider;
			pending.Desc.ExternalPresentationPostTransform =
				pPresentationPostTransform ? optional<float4x4_t>(*pPresentationPostTransform) : nullopt;
			pending.Desc.ExternalPresentationRoot =
				pPresentationRoot ? optional<float4x4_t>(*pPresentationRoot) : nullopt;
			pending.Desc.ExternalPresentationParameters =
				pPresentationParameters ? optional<vector<EFFECT_PARAMETER_INPUT>>(*pPresentationParameters) : nullopt;
			return true;
		}
	}

	for (ACTIVE_EFFECT& effect : m_ActiveEffects)
	{
		if (effect.iWorldRootHandle == Handle.iValue && nullptr != effect.pObject)
		{
			if ((TransformProvider || fPlaybackEndSeconds > 0.f) && !effect.bExternallySampled)
			{
				return false;
			}

			effect.pObject->Set_ScreenPostPlaybackEnd(fPlaybackEndSeconds);
			effect.fExternalPlaybackEndSeconds = fPlaybackEndSeconds;
			effect.fPendingInitialSampleTimeSeconds = fSampleTimeSeconds;

			// 외부 이력은 target과 실제 commit 시각을 분리한다. 중간 catch-up을 완료로 표시하지 않는다.
			if (!TransformProvider)
			{
				effect.fElapsedCueTimeSeconds = fSampleTimeSeconds;
			}

			effect.bPendingInitialSeek = true;
			effect.ExternalTransformProvider = TransformProvider;
			effect.ExternalPresentationPostTransform =
				pPresentationPostTransform ? optional<float4x4_t>(*pPresentationPostTransform) : nullopt;

			if (!TransformProvider && !effect.pObject->Set_PresentationPostTransform(nullptr, parameterError))
			{
				return false;
			}

			effect.ExternalPresentationRoot = pPresentationRoot ? optional<float4x4_t>(*pPresentationRoot) : nullopt;
			effect.ExternalPresentationParameters =
				pPresentationParameters ? optional<vector<EFFECT_PARAMETER_INPUT>>(*pPresentationParameters) : nullopt;

			if (bRebuildHistory || !TransformProvider)
			{
				effect.bExternalHistorySampled = false;
			}

			return true;
		}
	}

	return false;
}

NS_END
