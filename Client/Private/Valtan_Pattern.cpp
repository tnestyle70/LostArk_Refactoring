#include "Valtan_Internal.h"

NS_BEGIN(Client)

using namespace ValtanDetail;

// 대표 호출 위치 · CValtan::Apply_NetworkState (반환값을 pClip에 저장)
// 발탄의 현재 연출 액션에 배정한 애니메이션 클립을 결정한다.
const string* ValtanDetail::Resolve_ValtanPresentationClip(
	const Client::BOSS_ACTOR_ENTRY& Actor, const LostArk::Shared::WORLD_ENTITY_ACTION action)
{
	using LostArk::Shared::WORLD_ENTITY_ACTION;

	switch (action)
	{
	case WORLD_ENTITY_ACTION::IDLE:
		return &Actor.presentationClips.idle;
	case WORLD_ENTITY_ACTION::CHASE:
		return &Actor.presentationClips.chase;
	case WORLD_ENTITY_ACTION::PATTERN_WINDUP:
		return &Actor.presentationClips.patternWindup;
	case WORLD_ENTITY_ACTION::PATTERN_ACTIVE:
		return &Actor.presentationClips.patternActive;
	case WORLD_ENTITY_ACTION::PATTERN_RECOVERY:
		return &Actor.presentationClips.patternRecovery;
	case WORLD_ENTITY_ACTION::DEAD:
		return &Actor.presentationClips.dead;
	default:
		return nullptr;
	}
}

// 대표 호출 위치 · CValtan::Spawn_DuePatternSoundCues
// 출력 OutTimings의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
bool ValtanDetail::Build_PatternTimeline(
	const shared_ptr<Engine::CModel>& pModel,
	const span<const Client::BOSS_PATTERN_ANIMATION_CLIP> Clips,
	vector<Client::ACTION_PRESENTATION_CLIP_TIMING>& OutTimings,
	vector<uint32_t>* pOutAnimationIndices)
{
	OutTimings.clear();

	// 판단 1. pOutAnimationIndices의 참조를 얻은 경우에만 멤버 clear에 접근한다.
	if (nullptr != pOutAnimationIndices)
	{
		pOutAnimationIndices->clear();
	}

	// 판단 2. pModel의 멤버 Get_NumAnimations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pModel || Clips.empty())
	{
		return false;
	}

	OutTimings.reserve(Clips.size());

	if (nullptr != pOutAnimationIndices)
	{
		pOutAnimationIndices->reserve(Clips.size());
	}

	// 판단 3. OutTimings에 넣을 값은 Clips의 각 항목에서 가져온다.
	for (const Client::BOSS_PATTERN_ANIMATION_CLIP& Clip : Clips)
	{
		uint32_t iAnimation = UINT32_MAX;

		for (uint32_t iCandidate = 0u; iCandidate < pModel->Get_NumAnimations(); ++iCandidate)
		{
			const char_t* pName = pModel->Get_AnimationName(iCandidate);

			if (nullptr != pName && Clip.strClipName == pName)
			{
				iAnimation = iCandidate;
				break;
			}
		}

		if (UINT32_MAX == iAnimation)
		{
			return false;
		}

		f32_t fTrackPosition = 0.f;
		f32_t fTrackDuration = 0.f;
		const f32_t fTicksPerSecond = pModel->Get_AnimationTickPerSecond(iAnimation);

		// 판단 3-1. fTicksPerSecond가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!pModel->Get_AnimationProgress(iAnimation, fTrackPosition, fTrackDuration) || !isfinite(fTicksPerSecond) ||
			fTicksPerSecond <= 0.f || !isfinite(fTrackDuration) || fTrackDuration <= 0.f)
		{
			return false;
		}

		Client::ACTION_PRESENTATION_CLIP_TIMING Timing{
			fTrackDuration / fTicksPerSecond,
			Clip.iPlayMs,
			Clip.fPlayRate,
			Clip.bLoop,
			static_cast<f32_t>(Clip.iSourceStartMs) * 0.001f};
		f32_t fSourceDuration = 0.f;
		f32_t fWallDuration = 0.f;

		// 판단 3-2. OutTimings.push_back도 Timing를 사용하므로 먼저 Resolve_ClipDuration의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (!Client::CActionPresentationTimeline::Resolve_ClipDuration(Timing, fSourceDuration, fWallDuration))
		{
			return false;
		}

		OutTimings.push_back(Timing);

		// 판단 3-3. pOutAnimationIndices의 참조를 얻은 경우에만 멤버 push_back에 접근한다.
		if (nullptr != pOutAnimationIndices)
		{
			pOutAnimationIndices->push_back(iAnimation);
		}
	}

	return true;
}

// 대표 호출 위치 · CValtan::Stage_LocalPatternAuthoringPreview
// 발탄 패턴의 월드 기준점으로 사용할 아레나 중심을 읽어 성공한 경우에만 출력 좌표에 전달한다.
bool ValtanDetail::Try_ReadValtanArenaCenter(float3_t& center, string& status)
{
	Client::CWorldGameplayDocument world;

	if (!world.Load(
			Client::CProjectDataRoot::Resolve(filesystem::path("Worlds") / "LV_LUT_HEARTRB_ED" / "Gameplay.world.json"),
			"LV_LUT_HEARTRB_ED",
			status))
	{
		return false;
	}

	const auto* placement = world.Find("boss.valtan.center");

	// 판단 1. placement->position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == placement || placement->eKind != Client::WORLD_PLACEMENT_KIND::BOSS ||
		placement->archetypeId != "BOSS_VALTAN" || !isfinite(placement->position.x) ||
		!isfinite(placement->position.y) || !isfinite(placement->position.z))
	{
		status = "Valtan arena center has no valid canonical boss placement.";
		return false;
	}

	center = placement->position;

	return true;
}

bool_t CValtan::Reload_PatternBindings(string& strOutStatus)
{
	return Reload_PatternPresentationAuthoring(strOutStatus);
}

// 편집한 패턴 연출 데이터를 다시 읽어 미리보기에 반영할 바인딩을 준비한다.
bool_t CValtan::Reload_PatternPresentationAuthoring(string& strOutStatus)
{
	if (m_isServerAuthoritative)
	{
		strOutStatus = "Server-authoritative Valtan reload requires an exact Server R -> presentation M receipt.";
		return false;
	}

	return Reload_PatternPresentationAuthoring_Impl(nullptr, nullptr, strOutStatus);
}

bool_t CValtan::Reload_PatternPresentationAuthoring(
	const LostArk::Shared::GameplayDataRevision& ExpectedServerRevision,
	const Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
	string& strOutStatus)
{
	return Reload_PatternPresentationAuthoring_Impl(&ExpectedServerRevision, &ExpectedReceipt, strOutStatus);
}

bool_t CValtan::Reload_PatternSoundCues(string& strOutStatus)
{
	return Reload_PatternPresentationAuthoring(strOutStatus);
}

bool_t CValtan::Reload_CombatObjectSoundCues(string& strOutStatus)
{
	return Reload_PatternPresentationAuthoring(strOutStatus);
}

bool_t CValtan::Reload_PatternPresentationAuthoring_Impl(
	const LostArk::Shared::GameplayDataRevision* pExpectedServerRevision,
	const Client::VALTAN_PRESENTATION_GENERATION_RECEIPT* pExpectedReceipt,
	string& strOutStatus)
{
	const bool_t bExact = nullptr != pExpectedServerRevision && nullptr != pExpectedReceipt;

	if ((nullptr == pExpectedServerRevision) != (nullptr == pExpectedReceipt))
	{
		strOutStatus = "Valtan presentation receipt arguments are incomplete.";
		return false;
	}

	CValtanCanonicalProductReadAdmission CanonicalAdmission;
	Client::CValtanPresentationGenerationReadAdmission GenerationAdmission;

	if (bExact)
	{
		if (!GenerationAdmission.Acquire_Receipt(*pExpectedServerRevision, *pExpectedReceipt, strOutStatus))
		{
			return false;
		}
	}
	else
	{
		VALTAN_CANONICAL_READ_DIAGNOSTIC CanonicalDiagnostic;

		if (!CanonicalAdmission.Acquire(CanonicalDiagnostic))
		{
			strOutStatus = move(CanonicalDiagnostic.strStatus);
			return false;
		}
	}

	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT CurrentPresentationReceipt;

	if (bExact && !GenerationAdmission.Try_Get_CurrentReceipt(CurrentPresentationReceipt))
	{
		strOutStatus = "Valtan presentation reload did not retain its current typed-source receipt.";
		return false;
	}

	const auto PreviousBindings = m_PatternClipByActionId;
	const auto PreviousEnvironments = m_StageEnvironments;
	const auto PreviousBodyVisibility = m_PatternBodyVisibilityByActionId;
	const auto PreviousPlayerHandGrip = m_PlayerHandGripLocalOffset;
	const auto PreviousEffectCues = m_PatternEffectCuesByActionId;
	const auto PreviousArenaCenters = m_PatternArenaCenterAnchors;
	const auto PreviousNearestAimActions = m_PatternNearestAimActions;
	const auto PreviousEffectAttempts = m_AttemptedPatternEffectOccurrenceKeys;
	const bool_t PreviousEffectScanValid = m_bPatternEffectCueScanAgeValid;
	const f32_t PreviousEffectScanAge = m_fPatternEffectCueScanAgeSeconds;
	const auto PreviousSoundCues = m_PatternSoundCuesByActionId;
	const auto PreviousSoundSourceReceipt = m_PatternSoundSourceReceipt;
	const auto PreviousSoundAttempts = m_AttemptedPatternSoundOccurrenceKeys;
	const bool_t PreviousSoundScanValid = m_bPatternSoundCueScanAgeValid;
	const f32_t PreviousSoundScanAge = m_fPatternSoundCueScanAgeSeconds;
	const auto PreviousCombatObjectSoundCues = m_CombatObjectSoundCuesBySource;
	const auto PreviousShakeCues = m_PatternShakeCuesByActionId;
	const auto PreviousShakeAttempts = m_AttemptedPatternShakeOccurrenceKeys;
	const bool_t PreviousShakeScanValid = m_bPatternShakeCueScanAgeValid;
	const f32_t PreviousShakeScanAge = m_fPatternShakeCueScanAgeSeconds;
	const size_t PreviousClipOccurrenceIndex = m_iPatternPresentationClipOccurrenceIndex;
	const auto PreviousPresentationReceipt = m_PresentationGenerationReceipt;

	string StepStatus;
	const bool loaded =
		Reload_PatternBindings_WhileAdmitted(StepStatus) &&
		Reload_PlayerHandGripLocalOffset_WhileAdmitted(StepStatus) &&
		Reload_PatternEffectCues_WhileAdmitted(StepStatus) && Reload_PatternSoundCues_WhileAdmitted(StepStatus) &&
		Reload_CombatObjectSoundCues_WhileAdmitted(StepStatus) && Reload_PatternShakeCues_WhileAdmitted(StepStatus);

	/* 동기식 판독기는 이 객체의 임시 상태에만
	   쓴다. 결과를 옮겨 둔 뒤 기존
	   승인 캐시를 복원하고 변경 기록을 다시
	   확인한다. 마지막 검증까지 성공한
	   경우에만 모든 결과를 한 번에 교체한다. */
	auto StagedBindings = move(m_PatternClipByActionId);
	auto StagedEnvironment = move(m_StageEnvironments);
	auto StagedBodyVisibility = move(m_PatternBodyVisibilityByActionId);
	auto StagedPlayerHandGrip = m_PlayerHandGripLocalOffset;
	auto StagedEffectCues = move(m_PatternEffectCuesByActionId);
	auto StagedArenaCenters = move(m_PatternArenaCenterAnchors);
	auto StagedNearestAimActions = move(m_PatternNearestAimActions);
	auto StagedSoundCues = move(m_PatternSoundCuesByActionId);
	auto StagedSoundSourceReceipt = move(m_PatternSoundSourceReceipt);
	auto StagedCombatObjectSoundCues = move(m_CombatObjectSoundCuesBySource);
	auto StagedShakeCues = move(m_PatternShakeCuesByActionId);
	const bool_t bJoinedPresentationGenerationUnchanged =
		bExact && PreviousPresentationReceipt.Is_Valid() && PreviousPresentationReceipt == CurrentPresentationReceipt;
	const bool_t bPatternSoundGenerationUnchanged = bJoinedPresentationGenerationUnchanged &&
													PreviousSoundSourceReceipt.Is_Valid() &&
													PreviousSoundSourceReceipt == StagedSoundSourceReceipt;

	// 판단 1. 읽기 성공 여부와 관계없이 기존 상태를 먼저 복구한다. 세대 검증을 마친 결과만 아래에서 승인한다.
	m_PatternClipByActionId = PreviousBindings;
	m_StageEnvironments = PreviousEnvironments;
	m_PatternBodyVisibilityByActionId = PreviousBodyVisibility;
	m_PlayerHandGripLocalOffset = PreviousPlayerHandGrip;
	m_PatternEffectCuesByActionId = PreviousEffectCues;
	m_PatternArenaCenterAnchors = PreviousArenaCenters;
	m_PatternNearestAimActions = PreviousNearestAimActions;
	m_AttemptedPatternEffectOccurrenceKeys = PreviousEffectAttempts;
	m_bPatternEffectCueScanAgeValid = PreviousEffectScanValid;
	m_fPatternEffectCueScanAgeSeconds = PreviousEffectScanAge;
	m_PatternSoundCuesByActionId = PreviousSoundCues;
	m_PatternSoundSourceReceipt = PreviousSoundSourceReceipt;
	m_AttemptedPatternSoundOccurrenceKeys = PreviousSoundAttempts;
	m_bPatternSoundCueScanAgeValid = PreviousSoundScanValid;
	m_fPatternSoundCueScanAgeSeconds = PreviousSoundScanAge;
	m_CombatObjectSoundCuesBySource = PreviousCombatObjectSoundCues;
	m_PatternShakeCuesByActionId = PreviousShakeCues;
	m_AttemptedPatternShakeOccurrenceKeys = PreviousShakeAttempts;
	m_bPatternShakeCueScanAgeValid = PreviousShakeScanValid;
	m_fPatternShakeCueScanAgeSeconds = PreviousShakeScanAge;
	m_iPatternPresentationClipOccurrenceIndex = PreviousClipOccurrenceIndex;
	m_PresentationGenerationReceipt = PreviousPresentationReceipt;

	if (!loaded)
	{
		strOutStatus =
			"Valtan joined presentation reload rejected; every previous animation/grip/effect/sound/combat-sound/shake cache was preserved: " +
			StepStatus;
		return false;
	}

	if (bExact ? !GenerationAdmission.Validate_StillCurrent(StepStatus)
			   : !CanonicalAdmission.Validate_StillCurrent(StepStatus))
	{
		strOutStatus =
			"Valtan joined presentation reload became stale; every previous cache was preserved: " + StepStatus;
		return false;
	}

	m_PatternClipByActionId = move(StagedBindings);
	m_StageEnvironments = move(StagedEnvironment);
	Register_StageEnvironmentOwner();
	m_PatternBodyVisibilityByActionId = move(StagedBodyVisibility);
	m_PlayerHandGripLocalOffset = StagedPlayerHandGrip;
	m_PatternEffectCuesByActionId = move(StagedEffectCues);
	m_PatternArenaCenterAnchors = move(StagedArenaCenters);
	m_PatternNearestAimActions = move(StagedNearestAimActions);
	m_PatternSoundCuesByActionId = move(StagedSoundCues);
	m_PatternSoundSourceReceipt = move(StagedSoundSourceReceipt);
	m_CombatObjectSoundCuesBySource = move(StagedCombatObjectSoundCues);
	m_PatternShakeCuesByActionId = move(StagedShakeCues);

	/* Pattern Sound의 세대 S와 통합 표현의 세대 M은
	   독립이다. S만 바뀌면 시도한 Effect·Shake를 다시
	   시작하지 않는다. M 변경 시에만 다른 트랙의 커서를 비우고
	   Sound는 S나 의존 애니메이션 세대가 바뀔 때 초기화한다. */
	if (!bJoinedPresentationGenerationUnchanged)
	{
		m_AttemptedPatternEffectOccurrenceKeys.clear();
		m_bPatternEffectCueScanAgeValid = false;
		m_fPatternEffectCueScanAgeSeconds = 0.f;
		m_AttemptedPatternShakeOccurrenceKeys.clear();
		m_bPatternShakeCueScanAgeValid = false;
		m_fPatternShakeCueScanAgeSeconds = 0.f;
		m_iPatternPresentationClipOccurrenceIndex = (numeric_limits<size_t>::max)();
	}

	if (!bPatternSoundGenerationUnchanged)
	{
		m_AttemptedPatternSoundOccurrenceKeys.clear();
		m_bPatternSoundCueScanAgeValid = false;
		m_fPatternSoundCueScanAgeSeconds = 0.f;
	}

	if (bExact)
	{
		m_PresentationGenerationReceipt = move(CurrentPresentationReceipt);
	}

	strOutStatus =
		bExact
			? "Reloaded one exact Server R -> Valtan presentation M generation; Pattern Sound retained its typed receipt."
			: "Reloaded one non-authoritative Valtan Product preview generation.";

	return true;
}

// Reload_PatternPresentationAuthoring으로 발탄 패턴의 연출 저작 데이터를 다시 읽는다. 실패하면 상태 문자열을 디버그 출력에 남긴다.
void CValtan::Load_PatternBindings()
{
	string Status;

	if (!Reload_PatternPresentationAuthoring(Status))
	{
		OutputDebugStringA(
			("[Client][Valtan] pattern bindings rejected; catalog clips remain: " + Status + "\n").c_str());
	}
}

// 승인된 제품 세대 안에서 발탄 패턴 바인딩을 다시 읽어 현재 연출 참조를 갱신한다.
bool_t CValtan::Reload_PatternBindings_WhileAdmitted(string& strOutStatus)
{
	// 판단 1. m_pBodyModelCom의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBodyModelCom)
	{
		strOutStatus = "Valtan pattern binding reload requires an admitted body model.";
		return false;
	}

	vector<string> availableClips;
	availableClips.reserve(m_pBodyModelCom->Get_NumAnimations());

	for (uint32_t index = 0u; index < m_pBodyModelCom->Get_NumAnimations(); ++index)
	{
		const char_t* clip = m_pBodyModelCom->Get_AnimationName(index);

		if (nullptr != clip && '\0' != *clip)
		{
			availableClips.emplace_back(clip);
		}
	}

	Client::BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT document;

	if (!Client::CValtanPatternAnimationBindingDocument::Load(
			"Valtan",
			"BOSS_VALTAN",
			availableClips,
			document,
			strOutStatus))
	{
		return false;
	}

	unordered_map<string, vector<Client::BOSS_PATTERN_ANIMATION_CLIP>> staged;
	unordered_map<string, BOSS_STAGE_ENVIRONMENT_SAMPLE> stagedEnvironments;
	unordered_map<string, PATTERN_BODY_VISIBILITY_WINDOW> stagedBodyVisibility;

	for (const Client::BOSS_PATTERN_ANIMATION_BINDING& binding : document.Bindings)
	{
		BOSS_STAGE_ENVIRONMENT_SAMPLE environment;
		environment.SceneProfileOccurrences = binding.SceneProfileOccurrences;
		environment.LightOccurrences = binding.LightOccurrences;
		environment.CameraInvocations = binding.CameraInvocations;
		environment.bHasCameraInvocations = binding.bHasCameraInvocations;
		stagedEnvironments.emplace(binding.strActionId, move(environment));

		if (binding.bSuppressAnimation)
		{
			staged.emplace(binding.strActionId, vector<Client::BOSS_PATTERN_ANIMATION_CLIP>{});

			if (binding.bHasBodyHiddenWindow)
			{
				stagedBodyVisibility.emplace(
					binding.strActionId,
					PATTERN_BODY_VISIBILITY_WINDOW{binding.iBodyHiddenFromMs, binding.iBodyHiddenToMs});
			}

			continue;
		}

		vector<Client::ACTION_PRESENTATION_CLIP_TIMING> Timings;

		if (!Build_PatternTimeline(
				m_pBodyModelCom,
				span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(binding.Clips.data(), binding.Clips.size()),
				Timings))
		{
			strOutStatus = "Valtan pattern binding reload rejected a model source segment: " + binding.strActionId;
			return false;
		}

		staged.emplace(binding.strActionId, binding.Clips);

		if (binding.bHasBodyHiddenWindow)
		{
			stagedBodyVisibility.emplace(
				binding.strActionId,
				PATTERN_BODY_VISIBILITY_WINDOW{binding.iBodyHiddenFromMs, binding.iBodyHiddenToMs});
		}
	}

	m_PatternClipByActionId = move(staged);
	m_StageEnvironments = move(stagedEnvironments);
	Register_StageEnvironmentOwner();
	m_PatternBodyVisibilityByActionId = move(stagedBodyVisibility);
	m_iPatternPresentationClipOccurrenceIndex = (numeric_limits<size_t>::max)();
	strOutStatus =
		"Reloaded " + to_string(m_PatternClipByActionId.size()) + " Valtan Product animation action binding(s).";

	return true;
}

// 승인된 제품 세대를 기준으로 플레이어 손잡이의 본 기준 보정을 다시 읽는다.
bool_t CValtan::Reload_PlayerHandGripLocalOffset_WhileAdmitted(string& strOutStatus)
{
	// 판단 1. m_pBodyModelCom의 멤버 Has_Bone에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pBodyModelCom)
	{
		strOutStatus = "Valtan player hand-grip reload requires an admitted body model.";
		return false;
	}

	CEncounterPatternReference encounter;

	if (!encounter.Load(
			CProjectDataRoot::Resolve(filesystem::path(L"Encounters") / L"Valtan" / L"ValtanEncounter.json"),
			strOutStatus))
	{
		strOutStatus = "Valtan player hand-grip Product admission rejected: " + strOutStatus;
		return false;
	}

	optional<PLAYER_HAND_GRIP_LOCAL_OFFSET> staged;

	for (const ENCOUNTER_PATTERN_REFERENCE& pattern : encounter.Get_Patterns())
	{
		for (const ENCOUNTER_STAGE_REFERENCE& stage : pattern.stages)
		{
			// 판단 2. stage.gripLocalOffset가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 다음 항목이다.
			if (!stage.gripLocalOffset.has_value())
			{
				continue;
			}

			if (!CPlayerHandGripTransform::Is_ValidGripLocalOffset(*stage.gripLocalOffset))
			{
				strOutStatus = "Valtan player hand-grip CAPTURE offset is out of range: " + pattern.patternId + "/" +
							   stage.stageId;
				return false;
			}

			if (!staged.has_value())
			{
				staged = *stage.gripLocalOffset;
			}
			else if (*staged != *stage.gripLocalOffset)
			{
				strOutStatus =
					"Valtan player hand-grip CAPTURE offsets disagree across the encounter: " + pattern.patternId +
					"/" + stage.stageId;
				return false;
			}
		}
	}

	if (staged.has_value() && !m_pBodyModelCom->Has_Bone(VALTAN_LEFT_HAND_BONE))
	{
		strOutStatus = "Valtan player hand-grip socket bone is missing from the admitted body model: bip001-l-hand";
		return false;
	}

	m_PlayerHandGripLocalOffset = staged;
	strOutStatus = staged.has_value() ? "Reloaded one Valtan player hand-grip CAPTURE offset."
									  : "Reloaded zero Valtan player hand-grip CAPTURE offsets.";

	return true;
}

// 호출 위치 · CValtan::Apply_LocalPatternPresentationSample
bool_t CValtan::Apply_PatternPresentationSample(
	const string_view actionId,
	const string_view fallbackClipName,
	const f32_t fActionAgeSeconds,
	const bool_t bAnimationEdgeChanged,
	const size_t iCurrentClipOccurrenceIndex,
	size_t& iOutClipOccurrenceIndex)
{
	iOutClipOccurrenceIndex = iCurrentClipOccurrenceIndex;

	// 판단 1. fActionAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == m_pBodyModelCom || fallbackClipName.empty() || !isfinite(fActionAgeSeconds) ||
		fActionAgeSeconds < 0.f)
	{
		return false;
	}

	/* 바인딩 행이 있으나 비어 있으면 제품이 명시한
	   NONE이다. 새 보스 클립을 적용하지 않고 직전
	   자세를 유지한다. 선택적 바인딩 자체가 없을 때만
	   아레나·로컬 저작에서 카탈로그 기본값을 쓴다. */
	Client::BOSS_PATTERN_ANIMATION_CLIP FallbackClip;
	FallbackClip.strClipOccurrenceId = "catalog.fallback";
	FallbackClip.strClipName.assign(fallbackClipName);
	FallbackClip.strMappingBasis = "PROJECT_AUTHORED";
	FallbackClip.bLoop = true;
	span<const Client::BOSS_PATTERN_ANIMATION_CLIP> ClipChain(&FallbackClip, 1u);

	if (!actionId.empty())
	{
		const auto& Bindings = m_bLocalPatternAuthoringPreview ? m_LocalPreviewClipByActionId : m_PatternClipByActionId;
		const auto Bound = Bindings.find(string(actionId));

		if (Bindings.end() != Bound)
		{
			// 판단 2. Bound->second에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
			if (Bound->second.empty())
			{
				m_pBodyModelCom->Set_AnimPaused(true);
				iOutClipOccurrenceIndex = (numeric_limits<size_t>::max)();
				return true;
			}

			ClipChain = span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(Bound->second.data(), Bound->second.size());
		}
	}

	m_pBodyModelCom->Set_AnimPaused(false);

	vector<Client::ACTION_PRESENTATION_CLIP_TIMING> Timings;
	vector<uint32_t> AnimationIndices;

	if (!Build_PatternTimeline(m_pBodyModelCom, ClipChain, Timings, &AnimationIndices))
	{
		return false;
	}

	Client::ACTION_PRESENTATION_SAMPLE Sample;

	// 판단 3. Sample.iClipIndex를 AnimationIndices의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (!Client::CActionPresentationTimeline::Resolve_Sample(
			span<const Client::ACTION_PRESENTATION_CLIP_TIMING>(Timings.data(), Timings.size()),
			fActionAgeSeconds,
			Sample) ||
		Sample.iClipIndex >= AnimationIndices.size())
	{
		return false;
	}

	const uint32_t iTargetAnimation = AnimationIndices[Sample.iClipIndex];
	const Client::BOSS_PATTERN_ANIMATION_CLIP& TargetClip = ClipChain[Sample.iClipIndex];
	const bool_t bClipOccurrenceTransition = Client::CActionPresentationTimeline::Requires_ClipOccurrenceTransition(
		iCurrentClipOccurrenceIndex,
		Sample.iClipIndex,
		m_pBodyModelCom->Get_CurrentAnimIndex(),
		iTargetAnimation);

	if (bAnimationEdgeChanged || bClipOccurrenceTransition)
	{
		if (!m_pBodyModelCom->Start_Animation(TargetClip.strClipName.c_str(), TargetClip.bLoop))
		{
			return false;
		}

		Client::CEffectV2Runtime::Notify_Clip(
			Client::EFFECT_V2_TARGET::From_Valtan(static_pointer_cast<CValtan>(shared_from_this())),
			TargetClip.strClipName.c_str());
	}
	else
	{
		m_pBodyModelCom->Set_Animation(iTargetAnimation, TargetClip.bLoop);
	}

	m_pBodyModelCom->Set_AnimationSpeed(TargetClip.fPlayRate);

	const f32_t fTicksPerSecond = m_pBodyModelCom->Get_AnimationTickPerSecond(iTargetAnimation);

	if (!isfinite(fTicksPerSecond) || fTicksPerSecond <= 0.f ||
		!m_pBodyModelCom->Set_AnimTrackPosition(iTargetAnimation, Sample.fClipSourceTimeSeconds * fTicksPerSecond))
	{
		return false;
	}

	m_pBodyModelCom->Play_Animation(0.f);
	iOutClipOccurrenceIndex = Sample.iClipIndex;

	return true;
}

// 호출 위치 · CValtan::Update_GhostPortalRoutePresentation
// 패턴 경과 시각에 따라 발탄 몸체가 표시되어야 하는지 갱신한다.
void CValtan::Update_PatternBodyVisibilityAtAge(
	const string& actionId, const f32_t actionAgeSeconds, const bool_t bGhostPortalRushStage)
{
	m_isPatternBodyHidden = false;

	if (!isfinite(actionAgeSeconds) || actionAgeSeconds < 0.f)
	{
		return;
	}

	const f32_t fActionAgeMs = actionAgeSeconds * 1000.f;
	const auto BodyVisibility = m_PatternBodyVisibilityByActionId.find(actionId);

	if (m_PatternBodyVisibilityByActionId.end() != BodyVisibility)
	{
		m_isPatternBodyHidden = fActionAgeMs >= static_cast<f32_t>(BodyVisibility->second.iHiddenFromMs) &&
								fActionAgeMs < static_cast<f32_t>(BodyVisibility->second.iHiddenToMs);
	}

	// 판단 1. 일반 몸체 숨김은 문서의 종료 시각에서 풀린다.
	// 유령 포탈 돌진은 종단 시각에 도달하면 앞에서 구한 구간이 끝났더라도 몸체를 계속 숨긴다.
	if (bGhostPortalRushStage && fActionAgeMs >= VALTAN_GHOST_PORTAL_BODY_TERMINAL_HIDE_MS)
	{
		m_isPatternBodyHidden = true;
	}
}

// 호출 위치 · CValtan::Update
// 유령 포털 이동 경로의 현재 구간에 맞춰 발탄의 연출을 진행한다.
void CValtan::Update_GhostPortalRoutePresentation(const f32_t fTimeDelta)
{
	if (!m_bGhostPortalRoutePresentationActive || !m_PortalRushRoute.isValid || nullptr == m_pTransformCom ||
		!isfinite(fTimeDelta) || fTimeDelta < 0.f)
	{
		return;
	}

	m_fGhostPortalRoutePresentationAgeSeconds =
		(min)(VALTAN_GHOST_PORTAL_RUSH_END_SECONDS, m_fGhostPortalRoutePresentationAgeSeconds + fTimeDelta);

	const f32_t fRushRatio = clamp(
		(m_fGhostPortalRoutePresentationAgeSeconds - VALTAN_GHOST_PORTAL_RUSH_START_SECONDS) /
			(VALTAN_GHOST_PORTAL_RUSH_END_SECONDS - VALTAN_GHOST_PORTAL_RUSH_START_SECONDS),
		0.f,
		1.f);
	const vector_t vStart =
		XMVectorSet(m_PortalRushRoute.fStartX, m_PortalRushRoute.fStartY, m_PortalRushRoute.fStartZ, 1.f);
	const vector_t vEnd = XMVectorSet(m_PortalRushRoute.fEndX, m_PortalRushRoute.fEndY, m_PortalRushRoute.fEndZ, 1.f);

	m_pTransformCom->Set_State(STATE::POSITION, XMVectorSetW(XMVectorLerp(vStart, vEnd, fRushRatio), 1.f));
	m_fPresentationYawDegrees = m_fServerPatternCurrentYawDegrees;
	m_pTransformCom->Rotation(0.f, m_fPresentationYawDegrees, 0.f);

	// 판단 1. m_pColliderCom의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pColliderCom)
	{
		m_pColliderCom->Update(XMMatrixTranslationFromVector(m_pTransformCom->Get_State(STATE::POSITION)));
	}

	Update_PatternBodyVisibilityAtAge(m_strServerActionId, m_fGhostPortalRoutePresentationAgeSeconds, true);
}

NS_END
