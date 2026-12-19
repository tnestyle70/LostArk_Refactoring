#include "Character_Internal.h"

NS_BEGIN(Client)

using namespace CharacterDetail;

// yawDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
bool_t CCharacter::Try_Get_SkillTargetRoot(float4x4_t& outWorld) const
{
	// 판단 1. m_NetworkSkillTarget.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_hasNetworkSkillTarget || LostArk::Shared::PLAYER_ACTION_STATE::SKILL != m_eNetworkAction ||
		!isfinite(m_NetworkSkillTarget.x) || !isfinite(m_NetworkSkillTarget.y) || !isfinite(m_NetworkSkillTarget.z))
	{
		return false;
	}

	const f32_t yawDegrees = m_bHasEffectActionFacingYaw ? m_fEffectActionFacingYawDegrees : m_fPresentationYawDegrees;

	XMStoreFloat4x4(
		&outWorld,
		XMMatrixRotationY(XMConvertToRadians(yawDegrees)) *
			XMMatrixTranslation(m_NetworkSkillTarget.x, m_NetworkSkillTarget.y, m_NetworkSkillTarget.z));

	return true;
}

// loaded 조건이 꺼진 경우 false를 반환한다. staged의 내용을 m_EffectCueDocument로 이동해 보관한다. CAnimationEffectCueDocument::Load에 clips, staged, status를 인자로 전달한다.
bool_t CCharacter::Load_EffectCues()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Character.EffectCues.Admit");
	// 판단 1. m_pSpec의 멤버 eCharacterClass에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pSpec || nullptr == m_pSpec->pAssetName || nullptr == m_pBodyModel)
	{
		return false;
	}

	vector<string> clips;
	clips.reserve(m_pBodyModel->Get_NumAnimations());

	for (uint32_t index = 0u; index < m_pBodyModel->Get_NumAnimations(); ++index)
	{
		const char_t* pName = m_pBodyModel->Get_AnimationName(index);

		if (nullptr != pName)
		{
			clips.emplace_back(pName);
		}
	}

	ANIMATION_EFFECT_CUE_DOCUMENT staged;
	string status;
	bool loaded = false;

	if (LostArk::Shared::Is_Supported_Playable_Character_Class(m_pSpec->eCharacterClass))
	{
		const auto prepared =
			CLoading_Character::Get_PreparedPresentation(m_iPrototypeLevelIndex, m_pSpec->eCharacterClass);

		if (prepared)
		{
			loaded = prepared->HasEffectCues;
			staged = prepared->EffectCues;
			status = prepared->EffectStatus;
		}
		else
		{
			status = "Character Effect cues were not prepared with its model prototypes.";
		}
	}
	else
	{
		loaded = CAnimationEffectCueDocument::Load(m_pSpec->pAssetName, clips, staged, status);
	}

	if (!loaded)
	{
		OutputDebugStringA(("Character Effect cue load isolated: " + status + "\n").c_str());
		return false;
	}

	if (!staged.UnavailableEffectAssetIds.empty())
	{
		OutputDebugStringA(("Character Effect cue targets isolated: " + status + "\n").c_str());
	}

	for (const ANIMATION_EFFECT_CUE& cue : staged.Cues)
	{
		if ("root" != cue.strAnchorSlotId && "skill_target" != cue.strAnchorSlotId &&
			!m_pBodyModel->Has_Bone(cue.strAnchorSlotId.c_str()))
		{
			OutputDebugStringA(("Character Effect cue anchor rejected: " + cue.strAnchorSlotId + "\n").c_str());
			return false;
		}
	}

	if (!CEffectPresentationService::Queue_ProductCues(staged.Cues, status))
	{
		OutputDebugStringA(("Character Effect cue registration isolated: " + status + "\n").c_str());
		return false;
	}

	m_EffectCueDocument = move(staged);

	return true;
}

// 호출 위치 · CCharacter::Apply_NetworkAction
// m_bHasEffectActionFacingYaw를 true로 되돌린다.
void CCharacter::Reset_EffectCueCursor(const uint32_t iActionStartTick, const f32_t fActionFacingYawDegrees)
{
	m_fPreviousEffectCueStageWallSeconds = -1.f;
	m_fPreviousSoundCueStageWallSeconds = -1.f;
	m_fPreviousShakeCueStageWallSeconds = -1.f;
	m_iEffectActionStartTick = iActionStartTick;
	m_fEffectActionFacingYawDegrees = fActionFacingYawDegrees;
	m_bHasEffectActionFacingYaw = true;
}

// 입력 Timings와 iClip, fCueSourceSeconds를 CActionPresentationTimeline::Resolve_CueWallOffset에 전달한다.
void CCharacter::Update_EffectCues(const vector<ACTION_PRESENTATION_CLIP_TIMING>& Timings)
{
	const vector<CLIP_STEP>& Clips = m_pChain->stages[m_iChainStage].clips;
	const f32_t fCurrentStageWallSeconds = (max)(0.f, m_fActionPresentationSeconds);
	const f32_t fPreviousStageWallSeconds = m_fPreviousEffectCueStageWallSeconds;
	const shared_ptr<CCharacter> Owner = static_pointer_cast<CCharacter>(shared_from_this());

	for (size_t iCue = 0u; iCue < m_EffectCueDocument.Cues.size(); ++iCue)
	{
		const ANIMATION_EFFECT_CUE& Cue = m_EffectCueDocument.Cues[iCue];

		for (size_t iClip = 0u; iClip < Clips.size(); ++iClip)
		{
			// 판단 1. 이번 순회가 찾는 이름은 Clips다. Cue.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (Cue.strClipName != Clips[iClip].clip)
			{
				continue;
			}

			f32_t fSourceDurationSeconds = 0.f;
			f32_t fWallDurationSeconds = 0.f;

			if (!CActionPresentationTimeline::Resolve_ClipDuration(
					Timings[iClip],
					fSourceDurationSeconds,
					fWallDurationSeconds))
			{
				continue;
			}

			const f32_t fCueSourceSeconds = static_cast<f32_t>(Cue.iStartMs) * 0.001f;
			f32_t fFirstOccurrenceWallSeconds = 0.f;

			if (!CActionPresentationTimeline::Resolve_CueWallOffset(
					Timings,
					iClip,
					fCueSourceSeconds,
					0u,
					fFirstOccurrenceWallSeconds))
			{
				continue;
			}

			uint64_t iFirstEpoch = 0u;
			uint64_t iLastEpoch = 0u;

			if (Timings[iClip].bLoop)
			{
				if (fCurrentStageWallSeconds < fFirstOccurrenceWallSeconds)
				{
					continue;
				}

				if (fPreviousStageWallSeconds >= fFirstOccurrenceWallSeconds)
				{
					iFirstEpoch =
						static_cast<uint64_t>(
							floor((fPreviousStageWallSeconds - fFirstOccurrenceWallSeconds) / fWallDurationSeconds)) +
						1u;
				}

				iLastEpoch = static_cast<uint64_t>(
					floor((max)(0.f, fCurrentStageWallSeconds - fFirstOccurrenceWallSeconds) / fWallDurationSeconds));

				if (iFirstEpoch > iLastEpoch)
				{
					continue;
				}

				if (iLastEpoch - iFirstEpoch + 1u > MAX_EFFECT_CUE_OCCURRENCES_PER_UPDATE)
				{
					iFirstEpoch = iLastEpoch - MAX_EFFECT_CUE_OCCURRENCES_PER_UPDATE + 1u;
				}
			}

			for (uint64_t iEpoch = iFirstEpoch; iEpoch <= iLastEpoch; ++iEpoch)
			{
				f32_t fOccurrenceWallSeconds = 0.f;

				if (!CActionPresentationTimeline::Resolve_CueWallOffset(
						Timings,
						iClip,
						fCueSourceSeconds,
						iEpoch,
						fOccurrenceWallSeconds) ||
					fOccurrenceWallSeconds <= fPreviousStageWallSeconds ||
					fOccurrenceWallSeconds > fCurrentStageWallSeconds)
				{
					continue;
				}

				const f32_t fInitialSampleSeconds =
					(max)(0.f, (fCurrentStageWallSeconds - fOccurrenceWallSeconds) * Timings[iClip].fPlayRate);
				const uint32_t iCueDurationMs = Cue.iEndMs - Cue.iStartMs;

				if (EFFECT_STOP_POLICY::CUE_END == Cue.eStopPolicy &&
					fInitialSampleSeconds * 1000.f >= static_cast<f32_t>(iCueDurationMs))
				{
					continue;
				}

				EFFECT_SPAWN_DESC Desc;
				Desc.strEffectAssetId = Cue.strEffectAssetId;
				Desc.pOwner = Owner;
				Desc.strAnchorSlotId = Cue.strAnchorSlotId;
				Desc.LocalTransform = Cue.LocalTransform;
				Desc.eFollowPolicy = Cue.eFollowPolicy;
				Desc.eOrientationPolicy = Cue.eOrientationPolicy;

				if (EFFECT_ORIENTATION_POLICY::ACTION_FACING == Cue.eOrientationPolicy)
				{
					Desc.bHasActionFacingYaw = m_bHasEffectActionFacingYaw;
					Desc.fActionFacingYawDegrees = m_fEffectActionFacingYawDegrees;
				}

				Desc.eStopPolicy = Cue.eStopPolicy;
				Desc.iCueDurationMs = iCueDurationMs;
				Desc.iActionStartTick = m_iEffectActionStartTick;
				Desc.iCueStartMs = Cue.iStartMs;
				Desc.strOccurrenceId = "stage:" + to_string(m_iChainStage) + "/clip:" + to_string(iClip) +
									   "/cue:" + to_string(iCue) + "/loop:" + to_string(iEpoch);
				Desc.fPlaybackRate = Timings[iClip].fPlayRate;
				Desc.fInitialSampleTimeSeconds = fInitialSampleSeconds;
				string status;
				CEffectPresentationService::Spawn(Desc, status);

				if (iEpoch == (numeric_limits<uint64_t>::max)())
				{
					break;
				}
			}
		}
	}

	m_fPreviousEffectCueStageWallSeconds = fCurrentStageWallSeconds;
}

// 입력 Timings와 iClip, fCueSourceSeconds를 CActionPresentationTimeline::Resolve_CueWallOffset에 전달한다.
void CCharacter::Update_SoundCues(const vector<ACTION_PRESENTATION_CLIP_TIMING>& Timings)
{
	if (nullptr == m_pSpec || nullptr == m_pSpec->pAssetName || m_EffectCueDocument.Sounds.empty())
	{
		return;
	}

	const vector<CLIP_STEP>& Clips = m_pChain->stages[m_iChainStage].clips;
	const f32_t fCurrentStageWallSeconds = (max)(0.f, m_fActionPresentationSeconds);
	const f32_t fPreviousStageWallSeconds = m_fPreviousSoundCueStageWallSeconds;
	const string strClassName = m_pSpec->pAssetName;

	for (size_t iCue = 0u; iCue < m_EffectCueDocument.Sounds.size(); ++iCue)
	{
		const ANIMATION_SOUND_CUE& Cue = m_EffectCueDocument.Sounds[iCue];
		const vector<string>& VoiceVariants =
			CSoundCueCatalog::Find_VoiceVariants(strClassName, Cue.strEventName, m_iVoiceType);
		const vector<string>& Variants =
			VoiceVariants.empty() ? CSoundCueCatalog::Find_Variants(strClassName, Cue.strEventName) : VoiceVariants;

		if (Variants.empty())
		{
			continue;
		}

		for (size_t iClip = 0u; iClip < Clips.size(); ++iClip)
		{
			// 판단 1. 이번 순회가 찾는 이름은 Clips다. Cue.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (Cue.strClipName != Clips[iClip].clip)
			{
				continue;
			}

			f32_t fSourceDurationSeconds = 0.f;
			f32_t fWallDurationSeconds = 0.f;

			if (!CActionPresentationTimeline::Resolve_ClipDuration(
					Timings[iClip],
					fSourceDurationSeconds,
					fWallDurationSeconds))
			{
				continue;
			}

			const f32_t fCueSourceSeconds = static_cast<f32_t>(Cue.iStartMs) * 0.001f;
			f32_t fFirstOccurrenceWallSeconds = 0.f;

			if (!CActionPresentationTimeline::Resolve_CueWallOffset(
					Timings,
					iClip,
					fCueSourceSeconds,
					0u,
					fFirstOccurrenceWallSeconds))
			{
				continue;
			}

			uint64_t iFirstEpoch = 0u;
			uint64_t iLastEpoch = 0u;

			if (Timings[iClip].bLoop)
			{
				if (fCurrentStageWallSeconds < fFirstOccurrenceWallSeconds)
				{
					continue;
				}

				if (fPreviousStageWallSeconds >= fFirstOccurrenceWallSeconds)
				{
					iFirstEpoch =
						static_cast<uint64_t>(
							floor((fPreviousStageWallSeconds - fFirstOccurrenceWallSeconds) / fWallDurationSeconds)) +
						1u;
				}

				iLastEpoch = static_cast<uint64_t>(
					floor((max)(0.f, fCurrentStageWallSeconds - fFirstOccurrenceWallSeconds) / fWallDurationSeconds));

				if (iFirstEpoch > iLastEpoch)
				{
					continue;
				}

				if (iLastEpoch - iFirstEpoch + 1u > MAX_EFFECT_CUE_OCCURRENCES_PER_UPDATE)
				{
					iFirstEpoch = iLastEpoch - MAX_EFFECT_CUE_OCCURRENCES_PER_UPDATE + 1u;
				}
			}

			for (uint64_t iEpoch = iFirstEpoch; iEpoch <= iLastEpoch; ++iEpoch)
			{
				f32_t fOccurrenceWallSeconds = 0.f;

				if (!CActionPresentationTimeline::Resolve_CueWallOffset(
						Timings,
						iClip,
						fCueSourceSeconds,
						iEpoch,
						fOccurrenceWallSeconds) ||
					fOccurrenceWallSeconds <= fPreviousStageWallSeconds ||
					fOccurrenceWallSeconds > fCurrentStageWallSeconds)
				{
					continue;
				}

				const size_t iVariant = Variants.size() == 1u ? 0u : (static_cast<size_t>(rand()) % Variants.size());
				const filesystem::path SoundPath = CRuntimeAssetRoot::Resolve(Variants[iVariant]);

				Play_CombatSound(SoundPath.wstring(), 1.f);

				if (iEpoch == (numeric_limits<uint64_t>::max)())
				{
					break;
				}
			}
		}
	}

	m_fPreviousSoundCueStageWallSeconds = fCurrentStageWallSeconds;
}

// listener.iMarioStage 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool_t CCharacter::Is_CombatSoundAudible() const
{
	const auto& listener = CCombatHUDViewModel::Get().Get_Player();

	return m_isLocallyControlled || !listener.isValid || listener.isPreview || listener.iMarioStage == 0u;
}

void CCharacter::Update_CombatSoundAudience()
{
	// 판단 1. m_CombatSoundHandles에서 조건에 맞는 항목만 골라 제거하고 나머지 항목은 유지한다.
	const bool audible = Is_CombatSoundAudible();
	auto& audio = CGameInstance::Get();

	auto next = m_CombatSoundHandles.begin();

	for (const auto handle : m_CombatSoundHandles)
	{
		if (!audible)
		{
			audio.Stop_SoundCue(handle);
		}
		else if (audio.Is_SoundCueActive(handle))
		{
			*next++ = handle;
		}
	}

	m_CombatSoundHandles.erase(next, m_CombatSoundHandles.end());
}

// Is_CombatSoundAudible 검사를 통과하지 못한 경우 이 단계에서 반환한다.
void CCharacter::Play_CombatSound(const wstring& path, f32_t volume)
{
	Update_CombatSoundAudience();

	if (!Is_CombatSoundAudible())
	{
		return;
	}

	// 판단 1. handle 항목을 m_CombatSoundHandles 끝에 추가해 수집한 순서를 보존한다.
	if (const auto handle = CGameInstance::Get().Play_SoundCue(path, volume))
	{
		m_CombatSoundHandles.push_back(handle);
	}
}

void CCharacter::Update_CameraShakeCues(const vector<ACTION_PRESENTATION_CLIP_TIMING>& Timings)
{
	if (!CEffectPresentationService::Is_CameraPresentationOwner(this) || m_EffectCueDocument.Shakes.empty())
	{
		return;
	}

	const vector<CLIP_STEP>& Clips = m_pChain->stages[m_iChainStage].clips;
	const f32_t fCurrentStageWallSeconds = (max)(0.f, m_fActionPresentationSeconds);
	const f32_t fPreviousStageWallSeconds = m_fPreviousShakeCueStageWallSeconds;

	for (size_t iCue = 0u; iCue < m_EffectCueDocument.Shakes.size(); ++iCue)
	{
		const ANIMATION_CAMERA_SHAKE_CUE& Cue = m_EffectCueDocument.Shakes[iCue];

		for (size_t iClip = 0u; iClip < Clips.size(); ++iClip)
		{
			// 판단 1. 이번 순회가 찾는 이름은 Clips다. Cue.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
			if (Cue.strClipName != Clips[iClip].clip)
			{
				continue;
			}

			f32_t fSourceDurationSeconds = 0.f;
			f32_t fWallDurationSeconds = 0.f;

			if (!CActionPresentationTimeline::Resolve_ClipDuration(
					Timings[iClip],
					fSourceDurationSeconds,
					fWallDurationSeconds))
			{
				continue;
			}

			const f32_t fCueSourceSeconds = static_cast<f32_t>(Cue.iStartMs) * 0.001f;
			f32_t fFirstOccurrenceWallSeconds = 0.f;

			if (!CActionPresentationTimeline::Resolve_CueWallOffset(
					Timings,
					iClip,
					fCueSourceSeconds,
					0u,
					fFirstOccurrenceWallSeconds))
			{
				continue;
			}

			uint64_t iFirstEpoch = 0u;
			uint64_t iLastEpoch = 0u;

			if (Timings[iClip].bLoop)
			{
				if (fCurrentStageWallSeconds < fFirstOccurrenceWallSeconds)
				{
					continue;
				}

				if (fPreviousStageWallSeconds >= fFirstOccurrenceWallSeconds)
				{
					iFirstEpoch =
						static_cast<uint64_t>(
							floor((fPreviousStageWallSeconds - fFirstOccurrenceWallSeconds) / fWallDurationSeconds)) +
						1u;
				}

				iLastEpoch = static_cast<uint64_t>(
					floor((max)(0.f, fCurrentStageWallSeconds - fFirstOccurrenceWallSeconds) / fWallDurationSeconds));

				if (iFirstEpoch > iLastEpoch)
				{
					continue;
				}

				if (iLastEpoch - iFirstEpoch + 1u > MAX_EFFECT_CUE_OCCURRENCES_PER_UPDATE)
				{
					iFirstEpoch = iLastEpoch - MAX_EFFECT_CUE_OCCURRENCES_PER_UPDATE + 1u;
				}
			}

			for (uint64_t iEpoch = iFirstEpoch; iEpoch <= iLastEpoch; ++iEpoch)
			{
				f32_t fOccurrenceWallSeconds = 0.f;

				if (!CActionPresentationTimeline::Resolve_CueWallOffset(
						Timings,
						iClip,
						fCueSourceSeconds,
						iEpoch,
						fOccurrenceWallSeconds) ||
					fOccurrenceWallSeconds <= fPreviousStageWallSeconds ||
					fOccurrenceWallSeconds > fCurrentStageWallSeconds)
				{
					continue;
				}

				/* 카메라 흔들림은 원본 알림처럼 실제 경과 시간으로
				진행한다. 늦은 스냅샷은 진행 중인 시각에 합류한다.
				시스템 설정에서 스킬 카메라 흔들림을 끄면 생략한다. */
				if (CUserSettings::Get().Is_SkillCameraShakeOn())
				{
					CCameraShakeService::Trigger(
						Cue.Spec,
						(max)(0.f, fCurrentStageWallSeconds - fOccurrenceWallSeconds));
				}

				if (iEpoch == (numeric_limits<uint64_t>::max)())
				{
					break;
				}
			}
		}
	}

	m_fPreviousShakeCueStageWallSeconds = fCurrentStageWallSeconds;
}

// 호출 위치 · CCharacter::Apply_NetworkAction
// CEffectPresentationService::Spawn에 Desc, status를 인자로 전달한다.
void CCharacter::Spawn_FallbackEffect(const LostArk::Shared::SKILL_ID iSkillId)
{
	const PLAYER_SKILL_DEFINITION* pDefinition = CPlayerSkillCatalog::Find_ById(iSkillId);

	if (nullptr == pDefinition || pDefinition->strEffectId.empty() ||
		!CEffectCatalog::Contains(pDefinition->strEffectId) || nullptr == m_pBodyModel)
	{
		return;
	}

	if (nullptr != m_pChain && m_iChainStage >= 0 && m_iChainStage < static_cast<int32_t>(m_pChain->stages.size()))
	{
		const vector<CLIP_STEP>& Clips = m_pChain->stages[m_iChainStage].clips;

		for (const auto& cue : m_EffectCueDocument.Cues)
		{
			for (const auto& clip : Clips)
			{
				const uint64_t endMs = static_cast<uint64_t>(clip.sourceStartMs) + clip.playMs;

				// 판단 1. 같은 클립·시작 시각에 이미 등록된 큐가 있는지 비교해 보완용 이펙트가 기존 재생과 겹치는 경우를 가려낸다.
				if (cue.strClipName == clip.clip && cue.iStartMs >= clip.sourceStartMs &&
					(0u == clip.playMs || cue.iStartMs < endMs))
				{
					return;
				}
			}
		}
	}

	EFFECT_SPAWN_DESC Desc;
	Desc.strEffectAssetId = pDefinition->strEffectId;
	Desc.pOwner = static_pointer_cast<CCharacter>(shared_from_this());

	const bool_t bGroundTarget = LostArk::Shared::SKILL_TARGET_INTENT_KIND::GROUND_POINT == pDefinition->eTargetIntent;
	Desc.strAnchorSlotId = bGroundTarget ? "skill_target" : "root";
	Desc.eFollowPolicy = bGroundTarget ? EFFECT_FOLLOW_POLICY::SNAPSHOT : EFFECT_FOLLOW_POLICY::FOLLOW;
	Desc.eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ANCHOR;
	Desc.eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
	Desc.iActionStartTick = m_iEffectActionStartTick;
	Desc.iCueStartMs = 0u;
	Desc.strOccurrenceId = "fallback:skill:" + to_string(iSkillId);
	Desc.fPlaybackRate = Get_EffectPlaybackRate();
	string status;
	CEffectPresentationService::Spawn(Desc, status);
}

// 현재 콤보 체인 단계의 이펙트 재생 배율을 선택하고 사용할 수 없는 단계·배율에는 대체값을 쓴다.
f32_t CCharacter::Get_EffectPlaybackRate() const
{
	// 판단 1. m_pChain의 멤버 stages에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pChain || m_iChainStage < 0 || m_iChainStage >= static_cast<int32_t>(m_pChain->stages.size()))
	{
		return 1.f;
	}

	const vector<CLIP_STEP>& clips = m_pChain->stages[m_iChainStage].clips;

	if (m_iChainStep < 0 || m_iChainStep >= static_cast<int32_t>(clips.size()))
	{
		return 1.f;
	}

	const f32_t fRate = clips[m_iChainStep].playRate;

	return isfinite(fRate) && fRate > 0.f ? fRate : 1.f;
}

// 호출 위치 · CCharacter::Apply_NetworkAction
// spec.vColor 값을 m_ActionEmissiveOverride.vColor에 대응시켜 기록한다.
void CCharacter::Update_ActionEmissiveOverride(
	const LostArk::Shared::PLAYER_ACTION_STATE action, const LostArk::Shared::SKILL_ID skillId)
{
	m_ActionEmissiveOverride = {};

	if (LostArk::Shared::PLAYER_ACTION_STATE::SKILL != action || nullptr == m_pSpec ||
		nullptr == m_pSpec->pSkillSurfaceEmissives)
	{
		return;
	}

	for (uint32_t index = 0u; index < m_pSpec->iNumSkillSurfaceEmissives; ++index)
	{
		const SKILL_SURFACE_EMISSIVE_SPEC& spec = m_pSpec->pSkillSurfaceEmissives[index];

		// 판단 1. spec.fIntensity가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (spec.iSkillId != skillId || !isfinite(spec.fIntensity) || spec.fIntensity <= 0.f)
		{
			continue;
		}

		m_ActionEmissiveOverride.isEnabled = true;
		m_ActionEmissiveOverride.vColor = spec.vColor;
		m_ActionEmissiveOverride.fIntensity = spec.fIntensity;
		return;
	}
}

NS_END
