#include "Valtan_Internal.h"

NS_BEGIN(Client)

using namespace ValtanDetail;

bool_t CValtan::Copy_AdmittedPatternPresentationFrom(
	const CValtan& Source,
	const LostArk::Shared::GameplayDataRevision& ExpectedServerRevision,
	const Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
	string& strOutStatus)
{
	strOutStatus.clear();

	// 판단 1. m_pBodyModelCom의 멤버 Has_Bone에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_isServerAuthoritative || !m_isReplicationDormant || "BOSS_VALTAN_GHOST" != m_strArchetypeId ||
		LostArk::Shared::INVALID_NET_ENTITY_ID == m_iOwnerBossNetEntityId || !Source.m_isServerAuthoritative ||
		Source.m_isReplicationDormant || "BOSS_VALTAN" != Source.m_strArchetypeId ||
		LostArk::Shared::INVALID_NET_ENTITY_ID != Source.m_iOwnerBossNetEntityId || nullptr == m_pBodyModelCom ||
		!ExpectedServerRevision.Is_Valid() || !ExpectedReceipt.Is_Valid() ||
		ExpectedReceipt.ServerGameplayRevision != ExpectedServerRevision ||
		Source.m_PresentationGenerationReceipt != ExpectedReceipt)
	{
		strOutStatus = "Ghost pool copy requires one dormant dependent and the exact-admitted live primary generation.";
		return false;
	}

	/* 두 리그는 같은 전투 저작값을 쓰지만 클립과 본은
	대상 모델에서 직접 확인해야 한다. 캐시를 복사하기 전에
	검증해 유령 모델과 맞지 않으면 이 슬롯을 비활성
	상태로 유지한다. */
	for (const auto& [actionId, clips] : Source.m_PatternClipByActionId)
	{
		(void)actionId;

		if (clips.empty())
		{
			continue;
		}

		vector<Client::ACTION_PRESENTATION_CLIP_TIMING> Timings;

		if (!Build_PatternTimeline(
				m_pBodyModelCom,
				span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(clips.data(), clips.size()),
				Timings))
		{
			strOutStatus = "Ghost pool animation donor is incompatible with an admitted primary pattern binding.";
			return false;
		}
	}

	for (const auto& [actionId, cues] : Source.m_PatternEffectCuesByActionId)
	{
		(void)actionId;

		for (const Client::VALTAN_PATTERN_EFFECT_CUE& Cue : cues)
		{
			if ("root" == Cue.strAnchorSlotId || Is_MapCueAnchor(Cue.strAnchorSlotId) ||
				Is_ArenaCenterCueAnchor(Cue.strAnchorSlotId) ||
				Is_PatternTargetSnapshotCueAnchor(Cue.strAnchorSlotId) ||
				Is_PatternLandingSnapshotCueAnchor(Cue.strAnchorSlotId))
			{
				continue;
			}

			if (!m_pBodyModelCom->Has_Bone(Cue.strAnchorSlotId.c_str()))
			{
				strOutStatus =
					"Ghost pool animation donor is missing an admitted Effect cue bone anchor: " + Cue.strAnchorSlotId +
					".";
				return false;
			}
		}
	}

	if (Source.m_PlayerHandGripLocalOffset.has_value() && !m_pBodyModelCom->Has_Bone(VALTAN_LEFT_HAND_BONE))
	{
		strOutStatus =
			"Ghost pool animation donor is missing the admitted player hand-grip socket bone: bip001-l-hand.";
		return false;
	}

	auto StagedBindings = Source.m_PatternClipByActionId;
	auto StagedEnvironment = Source.m_StageEnvironments;
	auto StagedBodyVisibility = Source.m_PatternBodyVisibilityByActionId;
	auto StagedEffectCues = Source.m_PatternEffectCuesByActionId;
	auto StagedArenaCenters = Source.m_PatternArenaCenterAnchors;
	auto StagedNearestAimActions = Source.m_PatternNearestAimActions;
	auto StagedSoundCues = Source.m_PatternSoundCuesByActionId;
	auto StagedSoundReceipt = Source.m_PatternSoundSourceReceipt;
	auto StagedCombatObjectSoundCues = Source.m_CombatObjectSoundCuesBySource;
	auto StagedShakeCues = Source.m_PatternShakeCuesByActionId;
	auto StagedHitAreas = Source.m_PatternHitAreaByActionId;

	m_PatternClipByActionId = move(StagedBindings);
	m_StageEnvironments = move(StagedEnvironment);
	Register_StageEnvironmentOwner();
	m_PatternBodyVisibilityByActionId = move(StagedBodyVisibility);
	m_PlayerHandGripLocalOffset = Source.m_PlayerHandGripLocalOffset;
	m_PatternEffectCuesByActionId = move(StagedEffectCues);
	m_PatternArenaCenterAnchors = move(StagedArenaCenters);
	m_PatternNearestAimActions = move(StagedNearestAimActions);
	m_PatternSoundCuesByActionId = move(StagedSoundCues);
	m_PatternSoundSourceReceipt = move(StagedSoundReceipt);
	m_CombatObjectSoundCuesBySource = move(StagedCombatObjectSoundCues);
	m_PatternShakeCuesByActionId = move(StagedShakeCues);
	m_PresentationGenerationReceipt = ExpectedReceipt;
	m_PatternHitAreaByActionId = move(StagedHitAreas);
	m_isPatternHitAreaDebugLoadAttempted = Source.m_isPatternHitAreaDebugLoadAttempted;
	Reset_ReplicatedOccurrenceState();
	strOutStatus = "Copied the exact-admitted primary joined presentation into one dormant ghost pool slot.";

	return true;
}

// 직접 호출 · CAnimation_Tool::Apply_ValtanPatternMasterPose(Animation_Tool_ValtanPlayback.cpp)
bool_t CValtan::Apply_LocalPatternPresentationSample(
	const LostArk::Shared::WORLD_ENTITY_ACTION patternAction,
	const string_view actionId,
	const f32_t fActionAgeSeconds,
	const bool_t bForceAnimationEdge,
	const bool_t bRebuildEffectHistory)
{
	if (m_isServerAuthoritative || actionId.empty() ||
		(LostArk::Shared::WORLD_ENTITY_ACTION::PATTERN_WINDUP != patternAction &&
		 LostArk::Shared::WORLD_ENTITY_ACTION::PATTERN_ACTIVE != patternAction &&
		 LostArk::Shared::WORLD_ENTITY_ACTION::PATTERN_RECOVERY != patternAction))
	{
		return false;
	}

	const BOSS_ACTOR_ENTRY* pActor = CActorCatalog::Find_Boss(m_strArchetypeId);
	const string* pFallbackClip = nullptr == pActor ? nullptr : Resolve_ValtanPresentationClip(*pActor, patternAction);

	if (nullptr == pFallbackClip)
	{
		return false;
	}

	// 마지막 Stage 뒤에도 자연 종료할 Effect가 남으면 프리뷰 전체
	// 시계는 계속 간다. LOOP_TO_STAGE_END를 포함한 보스 자세만
	// Stage 끝에 고정하고 Effect와 전투 오브젝트 시계는 되감지 않는다.
	f32_t fPoseAgeSeconds = fActionAgeSeconds;
	f32_t fAuthoringStageEndSeconds = -1.f;
	const f32_t fPreviousV2StageAgeSeconds = m_strLocalPreviewActionId == actionId && m_bPatternEffectCueScanAgeValid &&
													 m_fPatternEffectCueScanAgeSeconds <= fActionAgeSeconds
												 ? m_fPatternEffectCueScanAgeSeconds
												 : -1.f;

	if (m_bLocalPatternAuthoringPreview)
	{
		const auto StageDuration = m_LocalPreviewStageDurationMsByActionId.find(string(actionId));

		if (m_LocalPreviewStageDurationMsByActionId.end() != StageDuration)
		{
			fAuthoringStageEndSeconds = static_cast<f32_t>(StageDuration->second) * 0.001f;

			if (fPoseAgeSeconds >= fAuthoringStageEndSeconds)
			{
				fPoseAgeSeconds = nextafter(fAuthoringStageEndSeconds, 0.f);
			}
		}
	}

	size_t iAcceptedClipOccurrenceIndex = m_iPatternPresentationClipOccurrenceIndex;

	if (!Apply_PatternPresentationSample(
			actionId,
			*pFallbackClip,
			fPoseAgeSeconds,
			bForceAnimationEdge,
			m_iPatternPresentationClipOccurrenceIndex,
			iAcceptedClipOccurrenceIndex))
	{
		return false;
	}

	m_iPatternPresentationClipOccurrenceIndex = iAcceptedClipOccurrenceIndex;

	const auto LocalStage = m_LocalPreviewStageIndexByActionId.find(string(actionId));
	f32_t fPreviewTimelineSeconds = fActionAgeSeconds;

	if (m_bLocalPatternAuthoringPreview && m_LocalPreviewStageIndexByActionId.end() != LocalStage)
	{
		const bool_t bStageEdge = m_strLocalPreviewActionId != actionId;
		const bool_t bClockRewind = !bStageEdge && m_bPatternEffectCueScanAgeValid &&
									fActionAgeSeconds + 0.00001f < m_fPatternEffectCueScanAgeSeconds;

		if (bStageEdge || bClockRewind)
		{
			m_bLocalPreviewV2StageRetired = false;

			const shared_ptr<CValtan> Owner = static_pointer_cast<CValtan>(shared_from_this());

			if (bClockRewind)
			{
				CEffectPresentationService::Stop_BossOwner(Owner);
				m_LocalPreviewTargetFollowEffectRoots.clear();
			}
			else
			{
				/* 제품 Stage의 끝에서는 큐에 묶인 작업을 종료하되 이미 실행 중인
				   NATURAL 문서는 끝까지 둔다. 명시적인 탐색·재시작은
				   Reset_LocalPatternPreviewTransport로 전부 정리한다. */
				(void)CEffectPresentationService::Stop_BossAction(Owner, m_iLocalPreviewEffectGeneration);
			}

			m_AttemptedPatternEffectOccurrenceKeys.clear();
			m_bPatternEffectCueScanAgeValid = false;
			m_fPatternEffectCueScanAgeSeconds = 0.f;
		}

		m_strLocalPreviewActionId.assign(actionId);
		m_fLocalStageEnvironmentClockMs = fActionAgeSeconds * 1000.f;
		m_iLocalPreviewStageIndex = LocalStage->second;

		const auto StageStart = m_LocalPreviewStageStartMsByActionId.find(string(actionId));

		// 판단 1. m_LocalPreviewStageStartMsByActionId의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (StageStart == m_LocalPreviewStageStartMsByActionId.end())
		{
			return false;
		}

		fPreviewTimelineSeconds += static_cast<f32_t>(StageStart->second) * 0.001f;
		Update_LocalPreviewPatternAim(actionId, fActionAgeSeconds);
		Update_LocalPreviewTargetFollowEffectRoots(fPreviewTimelineSeconds);
		string CombatObjectStatus;

		if (!Sync_LocalPatternCombatObjectPreview(actionId, fActionAgeSeconds, CombatObjectStatus))
		{
			m_strLocalPreviewCombatObjectStatus = CombatObjectStatus;
			OutputDebugStringA(
				("[Client][Valtan] local combat-object preview isolated: " + CombatObjectStatus + "\n").c_str());
			return false;
		}

		Spawn_DuePatternEffectCues(fActionAgeSeconds);
		CEffectPresentationService::Sample_LocalBossPreview(
			static_pointer_cast<CValtan>(shared_from_this()),
			fPreviewTimelineSeconds,
			bRebuildEffectHistory);
	}

	m_PortalRushRoute = {};

	if (m_bLocalPatternAuthoringPreview)
	{
		const auto PortalDistance = m_LocalPreviewPortalRushDistanceByActionId.find(string(actionId));

		if (m_LocalPreviewPortalRushDistanceByActionId.end() != PortalDistance)
		{
			float3_t Start{};

			XMStoreFloat3(&Start, m_pTransformCom->Get_State(STATE::POSITION));

			const vector_t Look = XMVector3Normalize(m_pTransformCom->Get_State(STATE::LOOK));
			float3_t Direction{};

			XMStoreFloat3(&Direction, Look);

			// 판단 2. Start.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!isfinite(Start.x) || !isfinite(Start.y) || !isfinite(Start.z) || !isfinite(Direction.x) ||
				!isfinite(Direction.z) || Direction.x * Direction.x + Direction.z * Direction.z <= 0.000001f)
			{
				return false;
			}

			m_PortalRushRoute.isValid = true;
			m_PortalRushRoute.fStartX = Start.x;
			m_PortalRushRoute.fStartY = Start.y;
			m_PortalRushRoute.fStartZ = Start.z;
			m_PortalRushRoute.fEndX = Start.x + Direction.x * PortalDistance->second;
			m_PortalRushRoute.fEndY = Start.y;
			m_PortalRushRoute.fEndZ = Start.z + Direction.z * PortalDistance->second;
		}
	}

	const Client::EFFECT_V2_TARGET EffectV2Target =
		Client::EFFECT_V2_TARGET::From_Valtan(static_pointer_cast<CValtan>(shared_from_this()));
	const string StageActionId(actionId);
	bool_t bPatternBodyHidden = false;
	const auto& BodyVisibilityByActionId =
		m_bLocalPatternAuthoringPreview ? m_LocalPreviewBodyVisibilityByActionId : m_PatternBodyVisibilityByActionId;
	const auto BodyVisibility = BodyVisibilityByActionId.find(StageActionId);

	if (BodyVisibilityByActionId.end() != BodyVisibility)
	{
		const f32_t fActionAgeMs = fActionAgeSeconds * 1000.f;
		bPatternBodyHidden = fActionAgeMs >= static_cast<f32_t>(BodyVisibility->second.iHiddenFromMs) &&
							 fActionAgeMs < static_cast<f32_t>(BodyVisibility->second.iHiddenToMs);
	}

	vector<Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK> EffectV2Clocks;

	if (!Build_EffectV2OccurrenceClocksForAction(
			m_pBodyModelCom,
			m_bLocalPatternAuthoringPreview ? m_LocalPreviewClipByActionId : m_PatternClipByActionId,
			StageActionId,
			EffectV2Clocks))
	{
		OutputDebugStringA(
			("[Client][Valtan] Effect V2 occurrence clock rejected for action: " + StageActionId + "\n").c_str());
		EffectV2Clocks.clear();
	}

	if (m_bLocalPatternAuthoringPreview)
	{
		const auto Snapshot = Client::CEffectV2Catalog::Get().Get_Snapshot();

		if (fAuthoringStageEndSeconds > 0.f && fActionAgeSeconds >= fAuthoringStageEndSeconds)
		{
			if (!m_bLocalPreviewV2StageRetired)
			{
				// 남은 효과 구간으로 곧장 탐색할 때는 Stage 끝 직전의 마지막
				// 유효 샘플로 복원한다. 경계 오차 범위 밖을 써서 Stage
				// 끝의 EACH_LOOP가 추가로 방출되지 않게 한다.
				const f32_t fLastStageSample =
					(max)(fPreviousV2StageAgeSeconds, (max)(0.f, fAuthoringStageEndSeconds - 0.0001f));
				const f32_t fStageTimelineStart = fPreviewTimelineSeconds - fActionAgeSeconds;
				Client::CEffectV2Runtime::Sync_StageAuthoring(
					EffectV2Target,
					StageActionId.c_str(),
					fLastStageSample,
					EffectV2Clocks,
					Snapshot,
					m_pDevice,
					m_pContext,
					fStageTimelineStart + fLastStageSample);
				m_bLocalPreviewV2StageRetired = true;
			}

			// Stage 종료는 Stage 종속 자식만 정리한다. NATURAL 효과는
			// 전체 시계로 계속 진행하고 프레임마다 이전 Stage를 다시 시작하지 않는다.
			Client::CEffectV2Runtime::Sync_StageAuthoring(
				EffectV2Target,
				"",
				0.f,
				Snapshot,
				m_pDevice,
				m_pContext,
				fPreviewTimelineSeconds);
		}
		else
		{
			Client::CEffectV2Runtime::Sync_StageAuthoring(
				EffectV2Target,
				StageActionId.c_str(),
				fActionAgeSeconds,
				EffectV2Clocks,
				Snapshot,
				m_pDevice,
				m_pContext,
				fPreviewTimelineSeconds);
		}
	}
	else
	{
		Client::CEffectV2Runtime::Sync_Stage(
			EffectV2Target,
			StageActionId.c_str(),
			fActionAgeSeconds,
			EffectV2Clocks,
			m_pDevice,
			m_pContext);
	}

	m_isPatternBodyHidden = bPatternBodyHidden;

	return true;
}

// 직접 호출 · CAnimation_Tool::Start_ValtanPatternMasterPreview(Animation_Tool_ValtanPlayback.cpp)
bool_t CValtan::Stage_LocalPatternAuthoringPreview(
	const Client::VALTAN_PATTERN_VIEW& Pattern,
	string& strOutStatus,
	const bool_t selectAuthoredPhasePresentation,
	const optional<VALTAN_PATTERN_PREVIEW_PATH> previewPath)
{
	if (m_isServerAuthoritative || nullptr == m_pBodyModelCom || nullptr == m_pTransformCom ||
		Pattern.strPatternId.empty() || Pattern.Stages.empty())
	{
		strOutStatus =
			"Local Pattern draft preview requires one non-authoritative Valtan model and a non-empty Pattern.";
		return false;
	}

	unordered_map<string, vector<Client::BOSS_PATTERN_ANIMATION_CLIP>> StagedBindings;
	unordered_map<string, BOSS_STAGE_ENVIRONMENT_SAMPLE> StagedEnvironments;
	unordered_map<string, vector<Client::VALTAN_PATTERN_EFFECT_CUE>> StagedEffectCues;
	unordered_map<string, uint32_t> StagedStageIndices;
	unordered_map<string, uint32_t> StagedStageStarts;
	unordered_map<string, uint32_t> StagedStageDurations;
	unordered_map<string, LOCAL_PATTERN_AIM_WINDOW> StagedAimWindows;
	bool_t bUsesAimWindows = false;

	for (const auto& stage : Pattern.Stages)
	{
		if (stage.bHasAimEnd || stage.bHasAimResponseScale)
		{
			bUsesAimWindows = true;
			break;
		}
	}

	vector<const VALTAN_STAGE_VIEW*> StagePath;

	if (previewPath.has_value())
	{
		if (!CValtanPatternTree::Build_PreviewStagePath(Pattern, *previewPath, StagePath, strOutStatus))
		{
			return false;
		}
	}
	else
	{
		// 판단 1. 전투 오브젝트만 시험할 때는 NORMAL 이외의 분기를 소유한 Stage도 선택할 수 있다.
		for (const VALTAN_STAGE_VIEW& Stage : Pattern.Stages)
		{
			StagePath.push_back(&Stage);
		}
	}

	uint64_t iPatternClockMs = 0u;

	for (const VALTAN_STAGE_VIEW* Stage : StagePath)
	{
		if (0u == Stage->iDurationMs || iPatternClockMs + Stage->iDurationMs > (numeric_limits<uint32_t>::max)())
		{
			strOutStatus = "Local Pattern draft preview rejected an invalid selected-path clock.";
			return false;
		}

		StagedStageStarts.emplace(Stage->strActionId, static_cast<uint32_t>(iPatternClockMs));
		StagedStageDurations.emplace(Stage->strActionId, Stage->iDurationMs);
		iPatternClockMs += Stage->iDurationMs;
	}

	float3_t PreviewBossPosition{};

	XMStoreFloat3(&PreviewBossPosition, m_pTransformCom->Get_State(STATE::POSITION));

	// 판단 2. PreviewBossPosition.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!isfinite(PreviewBossPosition.x) || !isfinite(PreviewBossPosition.y) || !isfinite(PreviewBossPosition.z) ||
		!isfinite(m_fPresentationYawDegrees))
	{
		strOutStatus = "Local Pattern draft preview requires a finite boss root.";
		return false;
	}

	unordered_map<string, PATTERN_BODY_VISIBILITY_WINDOW> StagedBodyVisibility;
	unordered_map<string, float3_t> StagedArenaCenters;
	LostArk::Shared::PATTERN_LANDING_SNAPSHOT StagedPatternLanding;
	unordered_map<string, f32_t> StagedPortalRushDistances;
	unordered_map<string, vector<LOCAL_PATTERN_COMBAT_OBJECT_TEMPLATE>> StagedCombatObjects;
	size_t iStagedCombatObjectCount = 0u;
	unordered_map<string, PATTERN_HIT_AREA_DEBUG> StagedHitAreas;

	for (size_t iStage = 0u; iStage < Pattern.Stages.size(); ++iStage)
	{
		const Client::VALTAN_STAGE_VIEW& Stage = Pattern.Stages[iStage];

		if (bUsesAimWindows)
		{
			if ((Stage.bHasAimEnd && Stage.iAimEndMs > Stage.iDurationMs) ||
				(Stage.bHasAimResponseScale && (!isfinite(Stage.fAimResponseScale) || Stage.fAimResponseScale < 0.01f ||
												Stage.fAimResponseScale > 10.f)))
			{
				strOutStatus = "Local Pattern draft preview rejected an invalid aim window: " + Stage.strActionId;
				return false;
			}

			LOCAL_PATTERN_AIM_WINDOW Window;
			Window.iEndMs = Stage.bHasAimEnd ? Stage.iAimEndMs : Stage.iDurationMs;
			Window.bTrack = !Stage.strAimTargetPolicy.empty() || Pattern.strAimPolicy == "TRACK_TARGET_EACH_TICK";
			Window.bArenaCenterPivot =
				Stage.strAimTargetPolicy != "NEAREST_EACH_TICK" && Pattern.ServerMotion.has_value() &&
				Pattern.ServerMotion->strKind == "LEAP_TO_ANCHOR" && Pattern.ServerMotion->bMoveToAnchorBeforeTakeoff;
			Window.bHasResponseScale = Stage.bHasAimResponseScale;
			Window.fResponseScale = Stage.fAimResponseScale;
			StagedAimWindows.emplace(Stage.strActionId, Window);
		}

		BOSS_STAGE_ENVIRONMENT_SAMPLE environment;
		environment.SceneProfileOccurrences = Stage.SceneProfileOccurrences;
		environment.LightOccurrences = Stage.LightOccurrences;

		// 판단 3. environment.CameraInvocations에 넣을 값은 Stage.CameraInvocations의 각 항목에서 가져온다.
		for (const auto& camera : Stage.CameraInvocations)
		{
			environment.CameraInvocations.push_back(
				{camera.strCameraInvocationId, camera.strCameraCueId, camera.iStartOffsetMs, camera.iDurationMs});
		}

		StagedEnvironments.emplace(Stage.strActionId, move(environment));

		if (Stage.strActionId.empty() || StagedBindings.contains(Stage.strActionId))
		{
			strOutStatus =
				"Local Pattern draft preview rejected a missing or duplicated action: " + Stage.strActionId + ".";
			return false;
		}

		if (Stage.bHasBodyHiddenWindow)
		{
			if (Stage.iBodyHiddenFromMs >= Stage.iBodyHiddenToMs || Stage.iBodyHiddenToMs > Stage.iDurationMs ||
				!StagedBodyVisibility
					 .emplace(
						 Stage.strActionId,
						 PATTERN_BODY_VISIBILITY_WINDOW{Stage.iBodyHiddenFromMs, Stage.iBodyHiddenToMs})
					 .second)
			{
				strOutStatus =
					"Local Pattern draft preview rejected a body visibility window for " + Stage.strActionId + ".";
				return false;
			}
		}
		else if (0u != Stage.iBodyHiddenFromMs || 0u != Stage.iBodyHiddenToMs)
		{
			strOutStatus =
				"Local Pattern draft preview rejected disabled body visibility values for " + Stage.strActionId + ".";
			return false;
		}

		if (Stage.Motion.has_value() && "PORTAL_TARGET_RUSH" == Stage.Motion->strKind)
		{
			if (!isfinite(Stage.Motion->fDistance) || Stage.Motion->fDistance <= 0.f ||
				!StagedPortalRushDistances.emplace(Stage.strActionId, Stage.Motion->fDistance).second)
			{
				strOutStatus =
					"Local Pattern draft preview rejected a Portal rush route for " + Stage.strActionId + ".";
				return false;
			}
		}

		vector<Client::BOSS_PATTERN_ANIMATION_CLIP> Clips;

		if (!Stage.bSuppressAnimation)
		{
			// 판단 4. Stage.ClipOccurrences에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
			if (Stage.ClipOccurrences.empty())
			{
				strOutStatus =
					"Local Pattern draft preview has an unbound animation action: " + Stage.strActionId + ".";
				return false;
			}

			Clips.reserve(Stage.ClipOccurrences.size());

			for (const Client::VALTAN_CLIP_OCCURRENCE_VIEW& Source : Stage.ClipOccurrences)
			{
				Client::BOSS_PATTERN_ANIMATION_CLIP Clip;
				Clip.strClipOccurrenceId = Source.strClipOccurrenceId;
				Clip.strClipName = Source.strClipName;
				Clip.strMappingBasis = Source.strMappingBasis;
				Clip.iSourceStartMs = Source.iSourceStartMs;
				Clip.iPlayMs = Source.iPlayMs;
				Clip.fPlayRate = Source.fPlayRate;
				Clip.bLoop = Source.bLoop;
				Clips.push_back(move(Clip));
			}

			vector<Client::ACTION_PRESENTATION_CLIP_TIMING> Timings;

			if (!Build_PatternTimeline(
					m_pBodyModelCom,
					span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(Clips.data(), Clips.size()),
					Timings))
			{
				strOutStatus =
					"Local Pattern draft preview rejected a clip/source clock for " + Stage.strActionId + ".";
				return false;
			}
		}

		for (const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& Source : Stage.ProductCues)
		{
			if (Source.strPatternId != Pattern.strPatternId || Source.strStageId != Stage.strStageId ||
				Source.strActionId != Stage.strActionId || Source.strOccurrenceId.empty() ||
				Source.strEffectAssetId.empty())
			{
				strOutStatus =
					"Local Pattern draft preview rejected an Effect cue identity for " + Stage.strActionId + ".";
				return false;
			}

			if (Source.bUsesStageClock &&
				(!Source.strClipOccurrenceId.empty() || Source.iStageOffsetMs >= Stage.iDurationMs ||
				 (Source.bHasSourceEnd ? (EFFECT_STOP_POLICY::CUE_END != Source.eStopPolicy ||
										  Source.iSourceEndMs <= Source.iStageOffsetMs || Source.iSourceEndMs > 600000u)
									   : EFFECT_STOP_POLICY::NATURAL != Source.eStopPolicy) ||
				 "once" != Source.strRepeatPolicy))
			{
				strOutStatus =
					"Local Pattern draft preview rejected a stage-clock Effect cue binding: " + Source.strOccurrenceId +
					".";
				return false;
			}

			if (!Source.bUsesStageClock &&
				ranges::find(
					Stage.ClipOccurrences,
					Source.strClipOccurrenceId,
					&VALTAN_CLIP_OCCURRENCE_VIEW::strClipOccurrenceId) == Stage.ClipOccurrences.end())
			{
				strOutStatus =
					"Local Pattern draft preview rejected an Effect cue clip occurrence: " + Source.strOccurrenceId +
					".";
				return false;
			}

			if (((Is_MapCueAnchor(Source.strAnchorSlotId) ||
				  Is_PatternLandingSnapshotCueAnchor(Source.strAnchorSlotId)) &&
				 Source.eFollowPolicy != EFFECT_FOLLOW_POLICY::SNAPSHOT) ||
				(!Is_ArenaCenterCueAnchor(Source.strAnchorSlotId) &&
				 !Is_PatternTargetSnapshotCueAnchor(Source.strAnchorSlotId) &&
				 !Is_PatternLandingSnapshotCueAnchor(Source.strAnchorSlotId) &&
				 !Is_MapCueAnchor(Source.strAnchorSlotId) && "root" != Source.strAnchorSlotId &&
				 !m_pBodyModelCom->Has_Bone(Source.strAnchorSlotId.c_str())))
			{
				strOutStatus =
					"Local Pattern draft preview rejected an Effect cue anchor: " + Source.strOccurrenceId + ".";
				return false;
			}

			Client::VALTAN_PATTERN_EFFECT_CUE Cue;
			Cue.strBindingId = Source.strBindingId;
			Cue.strOccurrenceId = Source.strOccurrenceId;
			Cue.strPatternId = Source.strPatternId;
			Cue.strStageId = Source.strStageId;
			Cue.strActionId = Source.strActionId;
			Cue.strClipOccurrenceId = Source.strClipOccurrenceId;
			Cue.strEffectAssetId = Source.strEffectAssetId;
			Cue.strV1EffectAssetId = Source.strV1EffectAssetId;
			Cue.strAnchorSlotId = Source.strAnchorSlotId;
			Cue.LocalTransform = Source.LocalTransform;
			Cue.eFollowPolicy = Source.eFollowPolicy;
			Cue.eStopPolicy = Source.eStopPolicy;
			Cue.eRepeatPolicy = "each_loop" == Source.strRepeatPolicy
									? Client::VALTAN_PATTERN_EFFECT_REPEAT_POLICY::EACH_LOOP
									: Client::VALTAN_PATTERN_EFFECT_REPEAT_POLICY::ONCE;
			Cue.eScalePolicy = Source.eScalePolicy;
			Cue.vWorldScale = Source.vWorldScale;
			Cue.bHasExplicitScalePolicy = Source.bHasExplicitScalePolicy;
			Cue.iStartMs = Source.bUsesStageClock ? Source.iStageOffsetMs : Source.iSourceStartMs;
			Cue.iEndMs = Source.iSourceEndMs;
			Cue.bHasSourceEnd = Source.bHasSourceEnd;
			Cue.bHasPlaybackOffset = Source.bHasPlaybackOffset;
			Cue.iPlaybackOffsetMs = Source.iPlaybackOffsetMs;
			Cue.bUsesStageClock = Source.bUsesStageClock;
			Cue.iStageIndex = static_cast<uint32_t>(iStage);
			Cue.iStageDurationMs = Stage.iDurationMs;
			StagedEffectCues[Stage.strActionId].push_back(move(Cue));
		}

		for (const Client::VALTAN_COMBAT_OBJECT_EFFECT_VIEW& Source : Stage.CombatObjectEffects)
		{
			/* 플레이어 기준 일제 사격은 서버가 확정한 플레이어 자세가
			   필요해 로컬 시험에서는 생략한다. 보스 기준 방사 행은
			   Stage 진입 때 고정한 보스 자세로 계산한다. */
			const bool_t bArenaCenterOrigin = "ARENA_CENTER" == Source.strVolleyPolicy;

			if (("BOSS_RELATIVE" != Source.strVolleyPolicy && !bArenaCenterOrigin) ||
				"RADIAL" != Source.strVolleyLayout)
			{
				continue;
			}

			const bool_t bFiniteLayout = isfinite(Source.fVolleyRadiusM) && isfinite(Source.fVolleyStartAngleDegrees) &&
										 isfinite(Source.fVolleyAngleStepDegrees);

			if ("ENTER" != Source.strTrigger || Source.iSpawnValue < 2u || Source.iSpawnValue > 8u || !bFiniteLayout ||
				Source.fVolleyRadiusM <= 0.f || Source.fVolleyAngleStepDegrees <= 0.f ||
				Source.fVolleyAngleStepDegrees * static_cast<f32_t>(Source.iSpawnValue) > 360.00001f ||
				0u == Source.iLifetimeMs || Source.iFirstSpawnOffsetMs >= Stage.iDurationMs)
			{
				strOutStatus = "Local Pattern draft preview rejected a boss-relative combat-object volley: " +
							   Source.strCombatObjectArchetypeId + ".";
				return false;
			}

			const BOSS_COMBAT_OBJECT_VISUAL_ENTRY* Visual = CActorCatalog::Find_BossCombatObjectVisual(
				m_strArchetypeId,
				Source.strCombatObjectArchetypeId,
				Source.strClientVisualId);

			// 판단 5. Visual의 멤버 effectAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == Visual || Visual->effectAssetId.empty() ||
				Visual->effectAssetId != Source.strEffectAssetId ||
				((!Source.PresentationEvents.empty() ||
				  ranges::find(Source.Hits, "TIMED", &VALTAN_COMBAT_OBJECT_HIT_VIEW::strTriggerKind) !=
					  Source.Hits.end()) &&
				 Visual->hitEffectAssetId.empty()))
			{
				strOutStatus = "Local Pattern draft preview rejected a combat-object visual join: " +
							   Source.strCombatObjectArchetypeId + ".";
				return false;
			}

			LOCAL_PATTERN_COMBAT_OBJECT_TEMPLATE Template;
			Template.strOwnerActionId = Stage.strActionId;

			const auto PathStage = StagedStageStarts.find(Stage.strActionId);

			// 판단 6. StagedStageStarts의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (StagedStageStarts.end() == PathStage)
			{
				continue;
			}

			Template.iOwnerStageStartMs = PathStage->second;
			Template.iTemplateOrdinal = static_cast<uint32_t>(StagedCombatObjects[Stage.strActionId].size());
			Template.strCombatObjectArchetypeId = Source.strCombatObjectArchetypeId;
			Template.strClientVisualId = Source.strClientVisualId;
			Template.strActiveEffectAssetId = Visual->effectAssetId;
			Template.strTerminalEffectAssetId = Visual->hitEffectAssetId;
			Template.iCount = Source.iSpawnValue;
			Template.fRadiusM = Source.fVolleyRadiusM;
			Template.fStartAngleDegrees = Source.fVolleyStartAngleDegrees;
			Template.fAngleStepDegrees = Source.fVolleyAngleStepDegrees;
			Template.iFirstSpawnOffsetMs = Source.iFirstSpawnOffsetMs;
			Template.iLifetimeMs = Source.iLifetimeMs;
			Template.Hits = Source.Hits;
			Template.bArenaCenterOrigin = bArenaCenterOrigin;
			Template.strArmedEffectAssetId = Visual->armedEffectAssetId;
			Template.strArmedPresentationEventId = Visual->armedPresentationEventId;
			Template.bStopActiveOnHit = Visual->stopActiveOnHit;
			Template.bStopActiveOnArmed = Visual->stopActiveOnArmed;
			Template.bArmedEffectOwnsTerminal = Visual->armedEffectOwnsTerminal;

			if (Source.OwnerHitChain)
			{
				const auto& Chain = *Source.OwnerHitChain;
				const auto Trigger =
					ranges::find(Pattern.Stages, Chain.strTriggerActionId, &VALTAN_STAGE_VIEW::strActionId);
				const auto TriggerStart = StagedStageStarts.find(Chain.strTriggerActionId);

				if (Trigger == Pattern.Stages.end() || TriggerStart == StagedStageStarts.end() ||
					Source.Hits.size() != 1u || Source.Hits.front().strTriggerKind != "TIMED" ||
					Source.Hits.front().iRepeatCount != 1u || Trigger->strHitShape != "CONE" ||
					!isfinite(Source.fCoverRadiusM) || Source.fCoverRadiusM <= 0.f ||
					Visual->hitEffectAssetId.empty() || Visual->armedEffectAssetId.empty() ||
					Visual->armedPresentationEventId != Chain.strArmedPresentationEventId)
				{
					strOutStatus = "Local combat-object owner-hit chain has no matching cone/visual: " +
								   Source.strCombatObjectArchetypeId;
					return false;
				}

				Template.bOwnerHitChain = true;
				Template.iChainDelayMs = Chain.iDelayMs;
				Template.fCoverRadiusM = Source.fCoverRadiusM;
				Template.fChainConeLength = Trigger->fHitLength;
				Template.fChainConeAngleDegrees = Trigger->fHitAngleDegrees;
				Template.fChainForwardOffsetM = Trigger->fHitAnchorForwardOffsetM;
				Template.fChainRightOffsetM = Trigger->fHitAnchorRightOffsetM;
				Template.fChainYawOffsetDegrees = Trigger->fHitAnchorYawOffsetDegrees;

				if (!Trigger->HitOffsetsMs.empty())
				{
					for (const uint32_t Offset : Trigger->HitOffsetsMs)
					{
						Template.ChainHitPatternClocks.push_back(TriggerStart->second + Offset);
					}
				}
				else
				{
					for (uint32_t Hit = 0u; Hit < Trigger->iHitCount; ++Hit)
					{
						Template.ChainHitPatternClocks.push_back(
							TriggerStart->second + Trigger->iHitDelayMs + Hit * Trigger->iHitIntervalMs);
					}
				}

				if (Template.ChainHitPatternClocks.empty())
				{
					strOutStatus = "Local combat-object owner-hit chain has no actual owner hit clock.";
					return false;
				}
			}

			for (const Client::VALTAN_COMBAT_OBJECT_PRESENTATION_EVENT_VIEW& Event : Source.PresentationEvents)
			{
				if (Event.strPresentationEventId.empty() || Event.iAtMs > Source.iLifetimeMs)
				{
					strOutStatus = "Local Pattern draft preview rejected a combat-object presentation clock: " +
								   Source.strCombatObjectArchetypeId + ".";
					return false;
				}

				LOCAL_PATTERN_COMBAT_OBJECT_EVENT StagedEvent;
				StagedEvent.strPresentationEventId = Event.strPresentationEventId;
				StagedEvent.iAtMs = Event.iAtMs;
				Template.PresentationEvents.push_back(move(StagedEvent));
			}

			// TIMED 타격은 대상이 없어도 서버가 HIT_PULSE를 방출한다.
			// CONTACT는 서버가 실제 접촉을 확인해야 하므로 프리뷰에서 임의 생성하지 않는다.
			for (const VALTAN_COMBAT_OBJECT_HIT_VIEW& Hit : Source.Hits)
			{
				if ("TIMED" != Hit.strTriggerKind)
				{
					continue;
				}

				if (Hit.strHitId.empty() || 0u == Hit.iRepeatCount || Hit.iRepeatCount > 256u ||
					(Hit.iRepeatCount > 1u && 0u == Hit.iRepeatIntervalMs))
				{
					strOutStatus = "Local combat-object preview rejected a TIMED hit clock: " + Hit.strHitId;
					return false;
				}

				for (uint32_t iRepeat = 0u; iRepeat < Hit.iRepeatCount; ++iRepeat)
				{
					const uint64_t iAtMs =
						static_cast<uint64_t>(Hit.iAtMs) + static_cast<uint64_t>(iRepeat) * Hit.iRepeatIntervalMs;

					if (iAtMs > Source.iLifetimeMs)
					{
						strOutStatus = "Local combat-object preview rejected a hit past despawn: " + Hit.strHitId;
						return false;
					}

					Template.PresentationEvents.push_back(
						{Hit.strHitId + "/repeat:" + to_string(iRepeat), static_cast<uint32_t>(iAtMs)});
				}
			}

			StagedCombatObjects[Stage.strActionId].push_back(move(Template));
			iStagedCombatObjectCount += Source.iSpawnValue;
		}

		StagedStageIndices.emplace(Stage.strActionId, static_cast<uint32_t>(iStage));
		StagedBindings.emplace(Stage.strActionId, move(Clips));

		const bool_t bHasStageHit = !Stage.strHitShape.empty() && "NONE" != Stage.strHitShape &&
									(0u != Stage.iHitCount || Stage.bHasHitActivation);

		if (bHasStageHit || Stage.CounterProxy.has_value())
		{
			PATTERN_HIT_AREA_DEBUG Area{};

			if (bHasStageHit)
			{
				Area.strHitShape = Stage.strHitShape;
				Area.fOuterRadius = Stage.fHitOuterRadius;
				Area.fInnerRadius = Stage.fHitInnerRadius;
				Area.fAngleDegrees = Stage.fHitAngleDegrees;
				Area.fLength = Stage.fHitLength;
				Area.fHalfWidth = Stage.fHitHalfWidth;
				Area.iHitCount = Stage.iHitCount;
				Area.iHitIntervalMs = Stage.iHitIntervalMs;
				Area.iHitDelayMs = Stage.iHitDelayMs;
				Area.HitOffsetsMs = Stage.HitOffsetsMs;
				Area.AttackContacts = Stage.AttackContacts;
				Area.bContactAnchorSupported = !Stage.bHasHitAnchor || Stage.strHitAnchorKind == "BOSS_CURRENT";
				Area.fContactAnchorForwardM = Stage.fHitAnchorForwardOffsetM;
				Area.fContactAnchorRightM = Stage.fHitAnchorRightOffsetM;
				Area.fContactAnchorYawDegrees = Stage.fHitAnchorYawOffsetDegrees;
				Area.iStageDurationMs = Stage.iDurationMs;
				Area.bHasActivation = Stage.bHasHitActivation;
				Area.iActivationStartMs = Stage.iHitActivationStartMs;
				Area.iActivationLifetimeMs = Stage.iHitActivationLifetimeMs;
			}

			if (Stage.CounterProxy.has_value())
			{
				Area.bHasCounterProxy = true;
				Area.strCounterProxyKind = Stage.CounterProxy->strKind;
				Area.fCounterProxyForwardOffsetM = Stage.CounterProxy->fForwardOffsetM;
				Area.fCounterProxyRightOffsetM = Stage.CounterProxy->fRightOffsetM;
				Area.fCounterProxyRadiusM = Stage.CounterProxy->fRadiusM;
				Area.fCounterProxyArcDegrees = Stage.CounterProxy->fArcDegrees;
			}

			StagedHitAreas.emplace(Stage.strActionId, move(Area));
		}
	}

	if (Pattern.ServerMotion.has_value() &&
		("LEAP_TO_ANCHOR" == Pattern.ServerMotion->strKind || "LEAP_TO_TARGET" == Pattern.ServerMotion->strKind))
	{
		const auto& Landing = Pattern.ServerMotion->LandingPosition;

		if (!isfinite(Landing[0]) || !isfinite(Landing[1]) || !isfinite(Landing[2]))
		{
			strOutStatus = "Local Pattern draft preview rejected a non-finite arena landing anchor.";
			return false;
		}

		float3_t ArenaCenter{};

		// 판단 7. StagedArenaCenters.emplace도 ArenaCenter를 사용하므로 먼저 Try_ReadValtanArenaCenter의 결과를 확인한다. 이
		// 경우에는 false를 반환한다.
		if (!Try_ReadValtanArenaCenter(ArenaCenter, strOutStatus))
		{
			return false;
		}

		StagedArenaCenters.emplace(Pattern.strPatternId, ArenaCenter);
		// 프리뷰는 명시적으로 저작한 착지 자세를 사용한다. 제품에서는 대상 기준
		// 착지나 패턴 도중 입장까지 서버가 고정해 보낸 좌표를 사용한다.
		StagedPatternLanding = {true, Landing[0], Landing[1], Landing[2]};
	}

	// 아레나 중심 사격·효과는 LEAP 모션이 없어도 중심 앵커가 필요하다.
	// 프리뷰 상태를 교체하기 전에 같은 정본 배치를 먼저 조회한다.
	bool needsArenaCenter = false;

	for (const auto& [action, cues] : StagedEffectCues)
	{
		if (ranges::any_of(cues, Is_ArenaCenterCueAnchor, &VALTAN_PATTERN_EFFECT_CUE::strAnchorSlotId))
		{
			needsArenaCenter = true;
			break;
		}
	}

	if (!needsArenaCenter)
	{
		for (const auto& [action, objects] : StagedCombatObjects)
		{
			for (const auto& object : objects)
			{
				if (object.bArenaCenterOrigin)
				{
					needsArenaCenter = true;
					break;
				}
			}

			if (needsArenaCenter)
			{
				break;
			}
		}
	}

	if (!needsArenaCenter)
	{
		for (const auto& [action, window] : StagedAimWindows)
		{
			if (window.bArenaCenterPivot)
			{
				needsArenaCenter = true;
				break;
			}
		}
	}

	if (needsArenaCenter && !StagedArenaCenters.contains(Pattern.strPatternId))
	{
		float3_t center{};

		if (!Try_ReadValtanArenaCenter(center, strOutStatus))
		{
			return false;
		}

		StagedArenaCenters.emplace(Pattern.strPatternId, center);
	}

	for (const auto& [ActionId, Cues] : StagedEffectCues)
	{
		for (const Client::VALTAN_PATTERN_EFFECT_CUE& Cue : Cues)
		{
			if ((Is_ArenaCenterCueAnchor(Cue.strAnchorSlotId) && !StagedArenaCenters.contains(Pattern.strPatternId)) ||
				(Is_PatternLandingSnapshotCueAnchor(Cue.strAnchorSlotId) && !StagedPatternLanding.isValid))
			{
				strOutStatus =
					"Local Pattern draft preview has no admitted arena anchor for Effect cue: " + Cue.strOccurrenceId +
					".";
				return false;
			}
		}
	}

	for (const auto& [ActionId, Templates] : StagedCombatObjects)
	{
		for (const LOCAL_PATTERN_COMBAT_OBJECT_TEMPLATE& Template : Templates)
		{
			if (Template.bArenaCenterOrigin && !StagedArenaCenters.contains(Pattern.strPatternId))
			{
				strOutStatus = "Local Pattern draft preview has no admitted arena anchor for combat-object volley: " +
							   Template.strCombatObjectArchetypeId + ".";
				return false;
			}
		}
	}

	// 서버 시험과 같은 명시 phase의 모델을
	// 준비해 검증한 뒤 현재 몸체와 무기를 교체한다.
	if (selectAuthoredPhasePresentation)
	{
		const bool_t ghost =
			Pattern.iAuthoringPhase != 0u ? Pattern.iAuthoringPhase >= 3u : Pattern.iMinimumPhase >= 3u;

		if (!Replace_PresentationPartGroup(ghost ? "BOSS_VALTAN_GHOST" : "BOSS_VALTAN", strOutStatus, &Pattern))
		{
			return false;
		}
	}

	if (m_bLocalPatternAuthoringPreview)
	{
		Reset_LocalPatternPreviewTransport();
	}

	m_LocalPreviewClipByActionId = move(StagedBindings);
	m_LocalStageEnvironments = move(StagedEnvironments);
	Register_StageEnvironmentOwner();
	m_LocalPreviewEffectCuesByActionId = move(StagedEffectCues);
	m_LocalPreviewStageIndexByActionId = move(StagedStageIndices);
	m_LocalPreviewStageStartMsByActionId = move(StagedStageStarts);
	m_LocalPreviewStageDurationMsByActionId = move(StagedStageDurations);
	m_LocalPreviewAimByActionId = move(StagedAimWindows);
	m_fLocalPreviewAimInitialYawDegrees = m_fPresentationYawDegrees;
	m_fLocalPreviewAimYawDegrees = m_fPresentationYawDegrees;
	m_bLocalPreviewAimInitialized = false;
	m_bLocalPreviewAimSeedsTarget = Pattern.strAimPolicy == "TRACK_TARGET_EACH_TICK";
	m_strLocalPreviewAimActionId.clear();
	m_iLocalPreviewAimElapsedTicks = 0u;
	m_vLocalPreviewCombatObjectBossPosition = PreviewBossPosition;
	m_fLocalPreviewCombatObjectBossYawDegrees = m_fPresentationYawDegrees;
	m_LocalPreviewBodyVisibilityByActionId = move(StagedBodyVisibility);
	m_LocalPreviewArenaCenterAnchors = move(StagedArenaCenters);
	m_LocalPreviewPatternLanding = StagedPatternLanding;
	/* 로컬 저작에는 장면 대상 하나를 고정한다. 서버의 생존자 무작위
	   추첨은 실행하지 않으며 일시정지·탐색·Stage 전환 중에도 같은
	   대상을 쓴다. 그 대상이 사라지면 다른 플레이어로 바꾸지 않는다. */
	m_LocalPreviewFollowTarget = m_pTargetTransform;
	m_bLocalPreviewUsesSceneTarget = m_LocalPreviewFollowTarget.expired();

	if (m_bLocalPreviewUsesSceneTarget)
	{
		if (const auto Character = CAnimationTargetService::Resolve_SceneCharacter())
		{
			m_LocalPreviewFollowTarget = Character->Get_Transform();
		}
	}

	m_LocalPreviewPortalRushDistanceByActionId = move(StagedPortalRushDistances);
	m_LocalPreviewCombatObjectsByActionId = move(StagedCombatObjects);
	m_strLocalPreviewPatternId = Pattern.strPatternId;
	m_strLocalPreviewActionId.clear();
	m_bLocalPreviewV2StageRetired = false;
	m_iLocalPreviewStageIndex = 0u;
	m_isPatternBodyHidden = false;
	m_iLocalPreviewEffectGeneration = m_iLocalPreviewEffectGeneration == (numeric_limits<uint32_t>::max)()
										  ? 1u
										  : m_iLocalPreviewEffectGeneration + 1u;
	m_LocalPreviewHitAreaByActionId = move(StagedHitAreas);
	m_bLocalPatternAuthoringPreview = true;
	m_iPatternPresentationClipOccurrenceIndex = (numeric_limits<size_t>::max)();
	strOutStatus =
		"Staged effective Pattern draft animation/collider/Effect mirror for local preview: " + Pattern.strPatternId +
		" (" + to_string(iStagedCombatObjectCount) + " local combat-object root(s)).";

	return true;
}

void CValtan::Collect_LocalCombatObjectSoundEvents(vector<LOCAL_COMBAT_OBJECT_SOUND_EVENT>& events) const
{
	events.clear();

	if (m_isServerAuthoritative || !m_bLocalPatternAuthoringPreview)
	{
		return;
	}

	// 판단 1. events에 넣을 값은 m_LocalPreviewCombatObjectInstances의 각 항목에서 가져온다.
	for (const auto& instance : m_LocalPreviewCombatObjectInstances)
	{
		const auto& object = instance.Template;
		const string prefix = "object:" + object.strOwnerActionId + "/" + to_string(object.iTemplateOrdinal) + "/" +
							  to_string(instance.iOrdinal) + "/";

		if (object.bOwnerHitChain)
		{
			if (instance.fChainExplosionPatternMs < 0.0)
			{
				continue;
			}

			if (!object.strArmedPresentationEventId.empty())
			{
				events.push_back(
					{prefix + object.strArmedPresentationEventId,
					 object.strCombatObjectArchetypeId,
					 object.strArmedPresentationEventId,
					 instance.fChainArmedPatternMs});
			}

			// 판단 1-1. events에 넣을 값은 object.Hits의 각 항목에서 가져온다.
			for (const auto& hit : object.Hits)
			{
				if (hit.strTriggerKind == "TIMED")
				{
					events.push_back(
						{prefix + hit.strHitId,
						 object.strCombatObjectArchetypeId,
						 hit.strHitId,
						 instance.fChainExplosionPatternMs});
				}
			}

			continue;
		}

		for (const auto& event : object.PresentationEvents)
		{
			// 반복 펄스는 occurrence ID의 접미사로 구별한다. Sound 바인딩에는 반복이 붙기 전의 고정 hitId를 사용한다.
			const auto repeat = event.strPresentationEventId.find("/repeat:");
			const string source = event.strPresentationEventId.substr(0u, repeat);
			events.push_back(
				{prefix + event.strPresentationEventId,
				 object.strCombatObjectArchetypeId,
				 source,
				 static_cast<double>(object.iOwnerStageStartMs) + object.iFirstSpawnOffsetMs + event.iAtMs});
		}
	}
}

// 직접 호출 · CEffect_Tool::Sync_ValtanCombatObjectIndependentPreview(Effect_Tool_Valtan.cpp)
// 편집기가 보낸 전투 오브젝트 샘플을 현재 로컬 미리보기 시각과 배치에 적용한다.
bool_t CValtan::Apply_LocalCombatObjectAuthoringPreviewSample(
	const string_view actionId, const f32_t fActionAgeSeconds, const bool_t bResetTransport, string& strOutStatus)
{
	strOutStatus.clear();

	const auto Stage = m_LocalPreviewStageIndexByActionId.find(string(actionId));

	// 판단 1. fActionAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (m_isServerAuthoritative || !m_bLocalPatternAuthoringPreview || actionId.empty() ||
		m_LocalPreviewStageIndexByActionId.end() == Stage || !isfinite(fActionAgeSeconds) || fActionAgeSeconds < 0.f)
	{
		strOutStatus = "Local independent combat-object preview sample is invalid.";
		return false;
	}

	if (bResetTransport || m_strLocalPreviewActionId != actionId)
	{
		Reset_LocalPatternPreviewTransport();
	}

	m_strLocalPreviewActionId.assign(actionId);
	m_fLocalStageEnvironmentClockMs = fActionAgeSeconds * 1000.f;
	m_iLocalPreviewStageIndex = Stage->second;

	return Sync_LocalPatternCombatObjectPreview(actionId, fActionAgeSeconds, strOutStatus, true);
}

void CValtan::Reset_LocalPatternPreviewTransport()
{
	if (m_isServerAuthoritative || !m_bLocalPatternAuthoringPreview)
	{
		return;
	}

	// UI가 되감기를 요청한 시점에는 이전 시네마틱이 여전히 표현을 점유할 수 있다.
	// 판단 1. 이전 시네마틱의 표현 억제를 먼저 풀고 지나온 큐를 복원한다.
	// 탐색 목적지의 시네마틱 구간은 MainApp이 별도로 샘플한다.
	Set_CinematicPresentationSuppressed(false);

	const shared_ptr<CValtan> Owner = static_pointer_cast<CValtan>(shared_from_this());

	Stop_LocalPatternCombatObjectPreview();
	m_LocalPreviewTargetFollowEffectRoots.clear();
	m_bLocalPreviewTargetFollowClockValid = false;
	m_strLocalPreviewAimActionId.clear();
	m_iLocalPreviewAimElapsedTicks = 0u;
	m_bLocalPreviewAimInitialized = false;
	m_fLocalPreviewAimYawDegrees = m_fLocalPreviewAimInitialYawDegrees;

	if (!m_LocalPreviewAimByActionId.empty() && m_pTransformCom)
	{
		m_fPresentationYawDegrees = m_fLocalPreviewAimYawDegrees;
		m_pTransformCom->Rotation(0.f, m_fPresentationYawDegrees, 0.f);
	}

	CEffectPresentationService::Stop_BossOwner(Owner);
	Client::CEffectV2Runtime::Reset_LocalPreviewTarget(Client::EFFECT_V2_TARGET::From_Valtan(Owner));
	m_AttemptedPatternEffectOccurrenceKeys.clear();
	m_bPatternEffectCueScanAgeValid = false;
	m_fPatternEffectCueScanAgeSeconds = 0.f;
	m_isPatternBodyHidden = false;
	m_PortalRushRoute = {};
	m_strLocalPreviewActionId.clear();
	m_bLocalPreviewV2StageRetired = false;
	m_iLocalPreviewStageIndex = 0u;

	if (nullptr != m_pBodyModelCom)
	{
		m_iPatternPresentationClipOccurrenceIndex = (numeric_limits<size_t>::max)();
	}
}

// m_LocalPreviewClipByActionId, m_LocalPreviewEffectCuesByActionId, m_LocalPreviewStageIndexByActionId를 비우고 m_iLocalPreviewStageIndex 값을 0u로 되돌린다.
void CValtan::Reset_LocalPatternPresentationSample()
{
	if (m_isServerAuthoritative || nullptr == m_pBodyModelCom)
	{
		return;
	}

	// 판단 1. 로컬 샘플을 버릴 때는 먼저 재생 중인 이펙트와 전투 오브젝트를 멈춘다.
	// 그 뒤에 액션별 자료를 지워 다음 프리뷰가 이전 대상을 다시 쓰지 않게 한다.
	Reset_LocalPatternPreviewTransport();
	m_iPatternPresentationClipOccurrenceIndex = (numeric_limits<size_t>::max)();
	m_isPatternBodyHidden = false;
	m_bLocalPatternAuthoringPreview = false;
	m_LocalPreviewClipByActionId.clear();
	m_LocalPreviewEffectCuesByActionId.clear();
	m_LocalPreviewStageIndexByActionId.clear();
	m_LocalPreviewStageStartMsByActionId.clear();
	m_LocalPreviewStageDurationMsByActionId.clear();
	m_LocalPreviewAimByActionId.clear();
	m_LocalPreviewBodyVisibilityByActionId.clear();
	m_LocalPreviewArenaCenterAnchors.clear();
	m_LocalPreviewPatternLanding = {};
	m_LocalPreviewFollowTarget.reset();
	m_bLocalPreviewUsesSceneTarget = false;
	m_LocalPreviewPortalRushDistanceByActionId.clear();
	m_PortalRushRoute = {};
	m_LocalPreviewCombatObjectsByActionId.clear();
	m_LocalPreviewCombatObjectInstances.clear();
	m_strLocalPreviewCombatObjectScopeId.clear();
	m_strLocalPreviewCombatObjectStatus.clear();
	m_strLocalPreviewPatternId.clear();
	m_strLocalPreviewActionId.clear();
	m_bLocalPreviewV2StageRetired = false;
	m_iLocalPreviewStageIndex = 0u;
	m_LocalPreviewHitAreaByActionId.clear();
	m_pBodyModelCom->Set_AnimationSpeed(1.f);
	m_pBodyModelCom->Set_AnimPaused(false);
}

NS_END
