#include "Character_Internal.h"

NS_BEGIN(Client)

using namespace CharacterDetail;
using namespace LostArk::Shared;

// 직접 호출 · CClientReplication::Apply_PlayerSnapshot(ClientReplication.cpp)
bool_t CCharacter::Apply_NetworkAction(
	const LostArk::Shared::PLAYER_ACTION_STATE action,
	const LostArk::Shared::SKILL_ID skillId,
	const uint32_t serverTick,
	const uint32_t actionStartTick,
	const f32_t actionFacingYawDegrees,
	const uint8_t comboStage,
	const bool_t hasSkillTarget,
	const float3_t& skillTarget,
	const LostArk::Shared::KOUKU_HUD_MODE interactionMode,
	const LostArk::Shared::PLAYER_ATTACHMENT_SLOT grabSlot,
	const bool_t isKnockbackAirborne)
{
	// 판단 1. actionFacingYawDegrees가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (0u == serverTick || !isfinite(actionFacingYawDegrees) ||
		(isKnockbackAirborne && action != PLAYER_ACTION_STATE::KNOCKDOWN) ||
		static_cast<uint8_t>(action) >= static_cast<uint8_t>(PLAYER_ACTION_STATE::END))
	{
		return false;
	}

	if (!Apply_MazePresentation(KOUKU_HUD_MODE::MAZE == interactionMode))
	{
		return false;
	}

	const PLAYER_SKILL_DEFINITION* targetDefinition =
		PLAYER_ACTION_STATE::SKILL == action ? CPlayerSkillCatalog::Find_ById(skillId) : nullptr;
	const bool_t expectsGroundTarget =
		nullptr != targetDefinition && SKILL_TARGET_INTENT_KIND::GROUND_POINT == targetDefinition->eTargetIntent;

	if (expectsGroundTarget != hasSkillTarget ||
		(hasSkillTarget && (!isfinite(skillTarget.x) || !isfinite(skillTarget.y) || !isfinite(skillTarget.z))))
	{
		return false;
	}

	if (hasSkillTarget && m_hasNetworkSkillTarget && m_eNetworkAction == action &&
		m_iLastNetworkActionStartTick == actionStartTick &&
		(abs(m_NetworkSkillTarget.x - skillTarget.x) > 0.001f || abs(m_NetworkSkillTarget.y - skillTarget.y) > 0.001f ||
		 abs(m_NetworkSkillTarget.z - skillTarget.z) > 0.001f))
	{
		return false;
	}

	if (PLAYER_ACTION_STATE::WALL_CLIMB != action && m_isWallClimbRootMotionSuppressed)
	{
		(void)m_pBodyModel->Set_RootMotionVerticalScale(1.f);
		m_isWallClimbRootMotionSuppressed = false;
		m_isWallClimbEndClipActive = false;
	}

	if (PLAYER_ACTION_STATE::INTERACTION != action)
	{
		Cancel_PendingInteractionEffectAdmission();
	}

	if (PLAYER_ACTION_STATE::INTERACTION == action)
	{
		if (!Is_Valid_KoukuHudMode(interactionMode) || interactionMode == KOUKU_HUD_MODE::NONE || skillId >= 4u ||
			actionStartTick == 0u)
		{
			return false;
		}

		const bool_t same = m_eNetworkAction == action && m_iLastNetworkActionStartTick == actionStartTick;

		if (same && (m_eInteractionMode != interactionMode || m_iInteractionIndex != skillId))
		{
			Cancel_PendingInteractionEffectAdmission();
			return false;
		}

		f32_t age = 0.f;

		if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(serverTick, actionStartTick, SERVER_TICK_HZ, age))
		{
			return false;
		}

		if (!same)
		{
			m_pChain = nullptr;
			m_iChainStage = 0;
			m_iChainStep = 0;
			m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
			m_eInteractionMode = interactionMode;
			m_iInteractionIndex = skillId;
			m_iLastNetworkActionStartTick = actionStartTick;
			m_iCurrentEffectSkillId = INVALID_SKILL_ID;
			m_iEffectActionStartTick = 0;
			m_InteractionEffectsSubmitted.clear();
			m_InteractionSoundsSubmitted.clear();
			m_pInteractionEffectAdmission = make_shared<EFFECT_PENDING_SPAWN_ADMISSION>();
		}

		f32_t interactionClipSeconds = 0.f, interactionRate = 1.f;
		const auto& clips = m_InteractionClips[static_cast<size_t>(interactionMode)];

		// 판단 2. skillId를 clips의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (skillId < clips.size())
		{
			const auto& step = clips[skillId];
			interactionRate = step.playRate;
			uint32_t animation;
			float duration;

			if (Resolve_ClipTiming(step, animation, duration) && (same || Start_Clip(step)))
			{
				interactionClipSeconds = duration / step.playRate;

				const float seconds = (min)(age * step.playRate, (max)(0.f, duration - .0001f));

				m_pBodyModel->Set_AnimTrackPosition(
					animation,
					seconds * m_pBodyModel->Get_AnimationTickPerSecond(animation));
				m_pBodyModel->Play_Animation(0.f);
			}
		}
		else if (!same)
		{
			OutputDebugStringA("[Interaction] Approved action has no admitted clip binding.\n");
		}

		const auto& sounds = m_InteractionSoundCues[static_cast<size_t>(interactionMode)];

		if (m_isLocallyControlled && skillId < sounds.size())
		{
			const auto& cues = sounds[skillId];

			if (m_InteractionSoundsSubmitted.size() != cues.size())
			{
				m_InteractionSoundsSubmitted.assign(cues.size(), false);
			}

			for (size_t index = 0u; index < cues.size(); ++index)
			{
				if (m_InteractionSoundsSubmitted[index] || age * interactionRate * 1000.f < cues[index].startMs)
				{
					continue;
				}

				m_InteractionSoundsSubmitted[index] = true;

				if (age >= interactionClipSeconds)
				{
					continue;
				}

				const auto& variants = CSoundCueCatalog::Find_Variants("Mario", cues[index].event);

				if (!variants.empty())
				{
					Play_CombatSound(
						CRuntimeAssetRoot::Resolve(variants[static_cast<size_t>(rand()) % variants.size()]).wstring(),
						1.f);
				}
			}
		}

		const auto& effects = m_InteractionEffectCues[static_cast<size_t>(interactionMode)];

		m_eNetworkAction = action;

		if (age >= interactionClipSeconds ||
			age >= static_cast<f32_t>(Kouku_InteractionActionMs(interactionMode, skillId)) * .001f)
		{
			Cancel_PendingInteractionEffectAdmission();
		}

		if (m_pInteractionEffectAdmission && skillId < effects.size())
		{
			const auto& cues = effects[skillId];

			if (m_InteractionEffectsSubmitted.size() != cues.size())
			{
				m_InteractionEffectsSubmitted.assign(cues.size(), false);
			}

			for (size_t index = 0u; index < cues.size(); ++index)
			{
				if (m_InteractionEffectsSubmitted[index])
				{
					continue;
				}

				const auto& cue = cues[index];
				const f32_t sampleAge = age * interactionRate - static_cast<f32_t>(cue.iStartMs) * .001f;

				if (sampleAge < 0.f)
				{
					continue;
				}

				f32_t effectSeconds = 0.f;
				const bool_t prepared = CEffectPresentationService::Try_Get_PreparedProductDurationSeconds(
					cue.strEffectAssetId,
					effectSeconds);

				if ((cue.eStopPolicy == EFFECT_STOP_POLICY::CUE_END &&
					 sampleAge * 1000.f >= cue.iEndMs - cue.iStartMs) ||
					(prepared && sampleAge >= effectSeconds))
				{
					m_InteractionEffectsSubmitted[index] = true;
					continue;
				}

				// 판단 3. 준비가 늦어지면 아직 살아 있는 해당 occurrence만 다시 시도한다. 이미 재생이 승인된 이펙트는 각자 남은 시간만큼 이어진다.
				if (!prepared)
				{
					continue;
				}

				EFFECT_SPAWN_DESC desc;
				desc.strEffectAssetId = cue.strEffectAssetId;
				desc.PendingAdmission = m_pInteractionEffectAdmission;
				desc.pOwner = static_pointer_cast<CCharacter>(shared_from_this());
				desc.iActionStartTick = actionStartTick;
				desc.iCueStartMs = cue.iStartMs;
				desc.strOccurrenceId = "interaction:" + to_string(static_cast<unsigned>(interactionMode)) + ":" +
									   to_string(skillId) + "/cue:" + to_string(index);
				desc.strAnchorSlotId = cue.strAnchorSlotId;
				desc.LocalTransform = cue.LocalTransform;
				desc.eFollowPolicy = cue.eFollowPolicy;
				desc.eStopPolicy = cue.eStopPolicy;
				desc.iCueDurationMs = cue.iEndMs > cue.iStartMs ? cue.iEndMs - cue.iStartMs : 0u;
				desc.fInitialSampleTimeSeconds = sampleAge;
				desc.fPlaybackRate = interactionRate;
				desc.eOrientationPolicy = cue.eOrientationPolicy;
				desc.bHasActionFacingYaw = true;
				desc.fActionFacingYawDegrees = actionFacingYawDegrees;
				string status;

				m_InteractionEffectsSubmitted[index] = CEffectPresentationService::Spawn(desc, status);
			}
		}

		return true;
	}

	if (PLAYER_ACTION_STATE::VEHICLE_SKILL == action)
	{
		if (INVALID_SKILL_ID == skillId || 0u == actionStartTick)
		{
			return false;
		}

		f32_t age = 0.f;

		if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(serverTick, actionStartTick, SERVER_TICK_HZ, age))
		{
			return false;
		}

		if (m_eNetworkAction != action || m_iLastNetworkActionStartTick != actionStartTick)
		{
			m_pChain = nullptr;
			m_iChainStage = 0;
			m_iChainStep = 0;
			m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
			m_fActionPresentationSeconds = 0.f;
			Commit_PendingClipChains();
			m_iLastNetworkActionStartTick = actionStartTick;
			m_iCurrentEffectSkillId = INVALID_SKILL_ID;
			m_iEffectActionStartTick = 0u;
			m_fPreviousVehicleCueAgeSeconds = -1.f;
		}

		const VEHICLE_ACTOR_ENTRY* vehicle = CActorCatalog::Find_Vehicle(m_iVehicleId);
		const VEHICLE_SKILL_ENTRY* vehicleSkill = nullptr == vehicle ? nullptr : vehicle->Find_Skill(skillId);
		const VEHICLE_SKILL_RIDER_ENTRY* rider =
			nullptr == vehicleSkill ? nullptr : vehicleSkill->Find_Rider(m_eCharacterClass);

		m_iVehicleFlightRiderAnimation = UINT32_MAX;
		bool flying = m_eVehicleFlightPhase != VEHICLE_FLIGHT_PHASE::GROUNDED && vehicleSkill &&
					  vehicleSkill->flightLoopEndSeconds > vehicleSkill->flightLoopStartSeconds;

		if (flying && m_pVehiclePart)
		{
			flying = m_pVehiclePart->Set_FlightPlayback(
				vehicleSkill->vehicleClips,
				m_eVehicleFlightPhase,
				m_fVehicleFlightPhaseAgeSeconds,
				m_fVehicleFlightPhaseDurationSeconds,
				vehicleSkill->flightLoopStartSeconds,
				vehicleSkill->flightLoopEndSeconds,
				vehicleSkill->flightLandingStartSeconds);
			age = m_pVehiclePart->Get_FlightClipSeconds();
		}

		// 판단 4. rider의 참조를 얻은 경우에만 멤버 clips에 접근한다.
		if (nullptr != rider)
		{
			f32_t remaining = age;

			for (size_t step = 0u; step < rider->clips.size(); ++step)
			{
				CLIP_STEP clip{};
				clip.clip = rider->clips[step];
				uint32_t animation = UINT32_MAX;
				f32_t duration = 0.f;

				// 판단 4-1. m_pBodyModel->Set_AnimTrackPosition도 animation를 사용하므로 먼저 Resolve_ClipTiming의 결과를 확인한다.
				// 여기서 반복 또는 분기 처리를 마친다.
				if (!Resolve_ClipTiming(clip, animation, duration))
				{
					break;
				}

				if (remaining >= duration && step + 1u < rider->clips.size())
				{
					remaining -= duration;
					continue;
				}

				if (m_pBodyModel->Get_CurrentAnimIndex() == animation || Start_Clip(clip))
				{
					const f32_t seconds = (min)(remaining, (max)(0.f, duration - .0001f));

					m_pBodyModel->Set_AnimTrackPosition(
						animation,
						seconds * m_pBodyModel->Get_AnimationTickPerSecond(animation));
					m_pBodyModel->Play_Animation(0.f);

					if (flying)
					{
						m_iVehicleFlightRiderAnimation = animation;
					}
				}

				break;
			}
		}

		if (nullptr != vehicleSkill && nullptr != m_pVehiclePart)
		{
			if (!flying)
			{
				(void)m_pVehiclePart->Seek_SkillChain(vehicleSkill->vehicleClips, age);
			}
			else if (m_iVehicleFlightRiderAnimation != UINT32_MAX)
			{
				(void)m_pVehiclePart->Pose_FlightRider(m_pBodyModel, m_iVehicleFlightRiderAnimation);
			}

			if (!flying || m_eVehicleFlightPhase == VEHICLE_FLIGHT_PHASE::TAKEOFF)
			{
				Update_VehicleSkillCues(*vehicleSkill, actionStartTick, age);
			}

			m_iVehicleControlSkillId = skillId;
			m_fVehicleControlAgeSeconds = age;
		}

		m_eNetworkAction = action;
		return true;
	}

	if (PLAYER_ACTION_STATE::SKILL == action)
	{
		if (INVALID_SKILL_ID == skillId || 0u == actionStartTick)
		{
			return false;
		}

		f32_t fActionAgeSeconds = 0.f;

		if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				serverTick,
				actionStartTick,
				SERVER_TICK_HZ,
				fActionAgeSeconds))
		{
			return false;
		}

		const bool_t bSameActionEdge = m_eNetworkAction == action && m_iLastNetworkActionStartTick == actionStartTick;

		if (bSameActionEdge)
		{
			if (m_iCurrentEffectSkillId != skillId)
			{
				return false;
			}

			const int32_t iExpectedStage = 0u == comboStage ? 0 : static_cast<int32_t>(comboStage) - 1;

			/* 서버가 다음 단계로 전환하면 새 시작 틱을 사용한다. 같은 전환을 다시 받아도
				이미 재생 중인 단계를 처음부터 시작하지 않는다. */
			if (nullptr != m_pChain && m_iChainStage != iExpectedStage)
			{
				return false;
			}

			if (nullptr != m_pChain && fActionAgeSeconds > m_fActionPresentationSeconds + ACTION_SEEK_EPSILON_SECONDS)
			{
				if (!Seek_ActiveStageForward(fActionAgeSeconds))
				{
					return false;
				}

				m_fActionPresentationSeconds = fActionAgeSeconds;
			}

			return true;
		}

		/* 사이의 NONE 스냅샷을 놓쳤어도 더 최근의 서버 동작 시작은 기존 ACTIVE를
		교체한다. 대기 중인 문서를 적용하기 전에 기존 참조를 비워 Animation
		Tool 실시간 교체 때 이전 포인터를 사용하지 않게 한다. */
		m_pChain = nullptr;
		m_iChainStage = 0;
		m_iChainStep = 0;
		m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
		Commit_PendingClipChains();
		m_iCurrentEffectSkillId = skillId;
		Reset_EffectCueCursor(actionStartTick, actionFacingYawDegrees);
		/* 아래 대체 표현이 생성과 동시에 기준 위치를 찾을
		수 있도록 먼저 검증된 서버 목표를 저장한다. 클립이
		없어도 시전자 위치가 아닌 서버 목표 지점에서 표현한다. */
		m_hasNetworkSkillTarget = hasSkillTarget;
		m_NetworkSkillTarget = hasSkillTarget ? skillTarget : float3_t{};

		bool_t presented = Play_Skill(static_cast<int32_t>(skillId), comboStage > 0u);

		if (presented && comboStage > 1u)
		{
			presented = Advance_ComboStage(comboStage);
		}

		if (presented)
		{
			presented = Seek_ActiveStageForward(fActionAgeSeconds);
		}

		m_fActionPresentationSeconds = presented ? fActionAgeSeconds : 0.f;

		if (!presented)
		{
			/* 표현 데이터가 빠져도 동작 시작은 한 번 기록하고, 위치·HUD와
			다른 개체는 계속 서버 스냅샷을 소비한다. */
			OutputDebugStringA(("Character skill presentation unavailable for skill " + to_string(skillId) +
								" at action tick " + to_string(actionStartTick) + "\n")
								   .c_str());
			m_pChain = nullptr;
			m_iChainStage = 0;
			m_iChainStep = 0;
			m_fActionPresentationSeconds = 0.f;
			Set_Animation(m_isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
		}

		Spawn_FallbackEffect(skillId);
		m_iLastNetworkActionStartTick = actionStartTick;
	}
	else if (PLAYER_ACTION_STATE::TRIGGER_MOVE == action || PLAYER_ACTION_STATE::WALL_CLIMB == action)
	{
		if (INVALID_SKILL_ID != skillId || 0u == actionStartTick)
		{
			return false;
		}

		const bool_t same = m_eNetworkAction == action && m_iLastNetworkActionStartTick == actionStartTick;

		if (!same &&
			(PLAYER_ACTION_STATE::SKILL == m_eNetworkAction || PLAYER_ACTION_STATE::KNOCKDOWN == m_eNetworkAction))
		{
			m_pChain = nullptr;
			m_iChainStage = 0;
			m_iChainStep = 0;
			m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
			m_fActionPresentationSeconds = 0.f;
			Commit_PendingClipChains();
		}

		/* 발탄 TrackMove의 월드 위치는 서버가 확정한다. 클라이언트는 같은
		   6초짜리 서버 동작의 경과 시각에 맞춰 원본 클립 두 개를 샘플한다. */
		if (PLAYER_ACTION_STATE::WALL_CLIMB == action)
		{
			f32_t age = 0.f;
			const bool_t hasAge = CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				serverTick,
				actionStartTick,
				SERVER_TICK_HZ,
				age);
			const bool_t playEnd = hasAge && age >= m_fWallClimbEndStartSeconds;

			if (m_hasWallClimbClips && hasAge)
			{
				const CLIP_STEP& step = playEnd ? m_WallClimbEndClip : m_WallClimbLoopClip;
				uint32_t animation = UINT32_MAX;
				float duration = 0.f;

				if (Resolve_ClipTiming(step, animation, duration) && (!same || m_isWallClimbEndClipActive != playEnd) &&
					Start_Clip(step))
				{
					m_isWallClimbEndClipActive = playEnd;
				}

				if (Resolve_ClipTiming(step, animation, duration))
				{
					const float sourceSeconds =
						playEnd ? (min)((max)(0.f, age - m_fWallClimbEndStartSeconds) * step.playRate,
										(max)(0.f, duration - .0001f))
								: fmod(age * step.playRate, duration);

					m_pBodyModel->Set_AnimTrackPosition(
						animation,
						sourceSeconds * m_pBodyModel->Get_AnimationTickPerSecond(animation));
					m_pBodyModel->Play_Animation(0.f);

					if (m_pBodyModel->Set_RootMotionVerticalScale(0.f))
					{
						m_isWallClimbRootMotionSuppressed = true;
					}
				}
			}
			else if (!same)
			{
				Set_Animation(CHARACTER_ANIM::IDLE, true);
				m_isWallClimbEndClipActive = false;
			}

			m_iLastNetworkActionStartTick = actionStartTick;
		}
		/* 원본 점프 클립은 대부분의 횡단보다 길다. 서버 동작
		시계로 클립 위치를 정하고 끝에 이르면 마지막 프레임을
		유지해 이동 궤적이 착지 자세로 끝나게 한다. */
		else
		{
			uint32_t animation;
			float duration;
			f32_t age = 0.f;

			if (m_hasTerrainJumpClip &&
				CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
					serverTick,
					actionStartTick,
					SERVER_TICK_HZ,
					age) &&
				Resolve_ClipTiming(m_TerrainJumpClip, animation, duration) && (same || Start_Clip(m_TerrainJumpClip)))
			{
				const float seconds = (min)(age * m_TerrainJumpClip.playRate, (max)(0.f, duration - .0001f));

				m_pBodyModel->Set_AnimTrackPosition(
					animation,
					seconds * m_pBodyModel->Get_AnimationTickPerSecond(animation));
				m_pBodyModel->Play_Animation(0.f);
			}
			else if (
				!same &&
				(PLAYER_ACTION_STATE::SKILL == m_eNetworkAction || PLAYER_ACTION_STATE::KNOCKDOWN == m_eNetworkAction))
			{
				Set_Animation(CHARACTER_ANIM::RUN, true);
			}

			if (same)
			{
				return true;
			}

			m_iLastNetworkActionStartTick = actionStartTick;
		}
	}
	else if (PLAYER_ACTION_STATE::GRABBED == action)
	{
		if (INVALID_SKILL_ID != skillId || 0u == actionStartTick)
		{
			return false;
		}

		if (m_eNetworkAction == action && m_iLastNetworkActionStartTick == actionStartTick)
		{
			return true;
		}

		m_pChain = nullptr;
		m_iChainStage = 0;
		m_iChainStep = 0;
		m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
		m_fActionPresentationSeconds = 0.f;
		Commit_PendingClipChains();
		m_eNetworkGrabSlot = grabSlot;
		// 붙잡힌 플레이어의 위치는 서버가 이동시킨다. 갈고리에 잡힌 동안은 대기 자세를 유지한다.
		Set_Animation(CHARACTER_ANIM::IDLE, true);
		m_iCurrentEffectSkillId = INVALID_SKILL_ID;
		m_iEffectActionStartTick = 0u;
		m_bHasEffectActionFacingYaw = false;
		m_fEffectActionFacingYawDegrees = 0.f;
		m_iLastNetworkActionStartTick = actionStartTick;
	}
	else if (PLAYER_ACTION_STATE::FALLING == action)
	{
		if (INVALID_SKILL_ID != skillId || 0u == actionStartTick)
		{
			return false;
		}

		if (m_eNetworkAction == action)
		{
			return true;
		}

		m_pChain = nullptr;
		m_iChainStage = 0;
		m_iChainStep = 0;
		m_fActionPresentationSeconds = 0.f;
		Commit_PendingClipChains();
		/* 직업별 낙하 클립이 없어 서버가 몸체를 내리는 동안
		피격 대기 클립을 반복한다. 실제 하강은 복제된 Y 좌표를
		따른다. */
		Set_Animation(CHARACTER_ANIM::HIT, true);
		m_iCurrentEffectSkillId = INVALID_SKILL_ID;
		m_iEffectActionStartTick = 0u;
		m_bHasEffectActionFacingYaw = false;
		m_fEffectActionFacingYawDegrees = 0.f;
	}
	// 판단 5. PLAYER_ACTION_STATE::ESTHER_CAST 상태에 들어온 경우의 동작은 Play_Due 호출로 처리한다.
	else if (PLAYER_ACTION_STATE::ESTHER_CAST == action)
	{
		if (INVALID_SKILL_ID != skillId || 0u == actionStartTick)
		{
			return false;
		}

		string soundStatus;
		/* 검증을 모두 마친 복제 항목만 표현한다. 같은
		   스냅샷이 다시 들어와도 커서는 갱신하며 이미 시도한
		   큐는 재생하지 않는다. */
		(void)CEstherActionSoundCueDocument::Play_Due(
			ESTHER_ACTION_SOUND_OWNER_KIND::PLAYER_ACTION,
			"PLAYER",
			"ESTHER_CAST",
			serverTick,
			actionStartTick,
			m_EstherActionSoundState,
			soundStatus);

		if (m_eNetworkAction == action && m_iLastNetworkActionStartTick == actionStartTick)
		{
			return true;
		}

		m_pChain = nullptr;
		m_iChainStage = 0;
		m_iChainStep = 0;
		m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
		m_fActionPresentationSeconds = 0.f;
		Commit_PendingClipChains();

		/* 부착한 애니메이션 세트의 호출 클립은 서버가 동작을
		해제할 때까지 마지막 프레임을 유지한다. 다음 시전은
		Start_Clip으로 되감아 팔을 드는 동작부터 재생한다.
		부착 클립이 없는 직업은 기존 이동 자세를 유지한다. */
		const char_t* pCastClip = m_pSpec->AnimationClips[ETOUI(CHARACTER_ANIM::ESTHER_CAST)];
		CLIP_STEP CastStep{};

		if (nullptr != pCastClip)
		{
			CastStep.clip = pCastClip;
		}

		if (!Start_Clip(CastStep))
		{
			Set_Animation(m_isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
		}

		m_iCurrentEffectSkillId = INVALID_SKILL_ID;
		m_iEffectActionStartTick = 0u;
		m_bHasEffectActionFacingYaw = false;
		m_fEffectActionFacingYawDegrees = 0.f;
		m_iLastNetworkActionStartTick = actionStartTick;
	}
	else if (PLAYER_ACTION_STATE::SQUAREHOLE_SONG == action)
	{
		if (INVALID_SKILL_ID != skillId || 0u == actionStartTick)
		{
			return false;
		}

		if (m_eNetworkAction == action && m_iLastNetworkActionStartTick == actionStartTick)
		{
			return true;
		}

		m_pChain = nullptr;
		m_iChainStage = 0;
		m_iChainStep = 0;
		m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
		m_fActionPresentationSeconds = 0.f;
		Commit_PendingClipChains();

		/* 노래 몸체 클립은 6.4초이고 서버 조작 잠금은 3초다. 클립
		끝에 닿기 전에 서버가 잠금을 풀면 이동 자세로 돌아간다.
		클립이 없는 직업은 기존 자세를 유지한다. */
		const char_t* pSongClip = m_pSpec->AnimationClips[ETOUI(CHARACTER_ANIM::SQUAREHOLE_SONG)];
		CLIP_STEP SongStep{};

		if (nullptr != pSongClip)
		{
			SongStep.clip = pSongClip;
		}

		if (!Start_Clip(SongStep))
		{
			Set_Animation(m_isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
		}

		m_iCurrentEffectSkillId = INVALID_SKILL_ID;
		m_iEffectActionStartTick = 0u;
		m_bHasEffectActionFacingYaw = false;
		m_fEffectActionFacingYawDegrees = 0.f;
		m_iLastNetworkActionStartTick = actionStartTick;
	}
	else if (PLAYER_ACTION_STATE::FEAR == action)
	{
		if (INVALID_SKILL_ID != skillId || 0u == actionStartTick)
		{
			return false;
		}

		if (m_eNetworkAction == action && m_iLastNetworkActionStartTick == actionStartTick)
		{
			return true;
		}

		m_pChain = nullptr;
		m_iChainStage = 0;
		m_iChainStep = 0;
		m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
		m_fActionPresentationSeconds = 0.f;
		Commit_PendingClipChains();

		if (!Set_Animation(CHARACTER_ANIM::FEAR, true))
		{
			Set_Animation(CHARACTER_ANIM::IDLE, true);
		}

		m_iCurrentEffectSkillId = INVALID_SKILL_ID;
		m_iEffectActionStartTick = 0u;
		m_bHasEffectActionFacingYaw = false;
		m_fEffectActionFacingYawDegrees = 0.f;
		m_iLastNetworkActionStartTick = actionStartTick;
	}
	else if (PLAYER_ACTION_STATE::KNOCKDOWN == action)
	{
		if (INVALID_SKILL_ID != skillId || 0u == actionStartTick)
		{
			return false;
		}

		const bool_t landed = m_isKnockbackAirborne && !isKnockbackAirborne;

		m_isKnockbackAirborne = isKnockbackAirborne;
		m_fPendingIdleSeconds = -1.f;

		if (m_eNetworkAction == action && m_iLastNetworkActionStartTick == actionStartTick)
		{
			if (landed)
			{
				if (Set_Animation(CHARACTER_ANIM::KNOCKDOWN_LAND, false))
				{
					m_eKnockdownStep = KNOCKDOWN_STEP::LANDING;
				}
				else
				{
					Set_Animation(CHARACTER_ANIM::DOWN_LOOP, true);
					m_eKnockdownStep = KNOCKDOWN_STEP::DOWN;
				}
			}

			return true;
		}

		m_pChain = nullptr;
		m_iChainStage = 0;
		m_iChainStep = 0;
		m_fActionPresentationSeconds = 0.f;
		Commit_PendingClipChains();

		const bool_t hookImpact = m_eNetworkAction == PLAYER_ACTION_STATE::GRABBED &&
								  m_eNetworkGrabSlot == PLAYER_ATTACHMENT_SLOT::WORLD_HOOK_TIP;

		if (hookImpact && Set_Animation(CHARACTER_ANIM::KNOCKDOWN_LAND, false))
		{
			m_eKnockdownStep = KNOCKDOWN_STEP::LANDING;
		}
		else
		{
			if (!Set_Animation(CHARACTER_ANIM::KNOCKDOWN, false))
			{
				Set_Animation(CHARACTER_ANIM::HIT, false);
			}

			m_eKnockdownStep = KNOCKDOWN_STEP::FALLING;
		}

		m_iCurrentEffectSkillId = INVALID_SKILL_ID;
		m_iEffectActionStartTick = 0u;
		m_bHasEffectActionFacingYaw = false;
		m_fEffectActionFacingYawDegrees = 0.f;
		m_iLastNetworkActionStartTick = actionStartTick;
	}
	else if (PLAYER_ACTION_STATE::DEAD == action)
	{
		m_pChain = nullptr;
		m_iChainStage = 0;
		m_iChainStep = 0;
		m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
		m_fActionPresentationSeconds = 0.f;
		Commit_PendingClipChains();
		Set_Animation(CHARACTER_ANIM::DEAD, false);
		m_iCurrentEffectSkillId = INVALID_SKILL_ID;
		m_iEffectActionStartTick = 0u;
		m_bHasEffectActionFacingYaw = false;
		m_fEffectActionFacingYawDegrees = 0.f;
	}
	else if (
		PLAYER_ACTION_STATE::FALLING == m_eNetworkAction &&
		LEVEL::MAHARAKA == static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID()))
	{
		/* 마하라카 워터팡에서 서버가 살아 있는 플레이어의 낙하를 점프
		상자 위에서 끝낸다. 낙하 피격 루프와 이전 밀침의 넘어짐 단계를
		해제해 평소 대기·달리기 자세로 돌아간다. */
		m_pChain = nullptr;
		m_iChainStage = 0;
		m_iChainStep = 0;
		m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
		m_fActionPresentationSeconds = 0.f;
		Commit_PendingClipChains();
		Set_Animation(m_isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
		m_iCurrentEffectSkillId = INVALID_SKILL_ID;
		m_iEffectActionStartTick = 0u;
		m_bHasEffectActionFacingYaw = false;
		m_fEffectActionFacingYawDegrees = 0.f;
	}
	else if (
		PLAYER_ACTION_STATE::INTERACTION == m_eNetworkAction || PLAYER_ACTION_STATE::SKILL == m_eNetworkAction ||
		PLAYER_ACTION_STATE::TRIGGER_MOVE == m_eNetworkAction || PLAYER_ACTION_STATE::WALL_CLIMB == m_eNetworkAction ||
		PLAYER_ACTION_STATE::ESTHER_CAST == m_eNetworkAction ||
		PLAYER_ACTION_STATE::SQUAREHOLE_SONG == m_eNetworkAction || PLAYER_ACTION_STATE::FEAR == m_eNetworkAction ||
		PLAYER_ACTION_STATE::GRABBED == m_eNetworkAction || PLAYER_ACTION_STATE::VEHICLE_SKILL == m_eNetworkAction)
	{
		// 판단 5-1. m_pVehiclePart의 참조를 얻은 경우에만 멤버 Resume_Locomotion에 접근한다.
		if (nullptr != m_pVehiclePart)
		{
			m_pVehiclePart->Resume_Locomotion();
		}

		m_pChain = nullptr;
		m_iChainStage = 0;
		m_iChainStep = 0;
		m_fActionPresentationSeconds = 0.f;
		Commit_PendingClipChains();
		Set_Animation(m_isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
		m_iCurrentEffectSkillId = INVALID_SKILL_ID;
		m_iEffectActionStartTick = 0u;
		m_bHasEffectActionFacingYaw = false;
		m_fEffectActionFacingYawDegrees = 0.f;
	}
	else if (PLAYER_ACTION_STATE::KNOCKDOWN == m_eNetworkAction)
	{
		m_fActionPresentationSeconds = 0.f;

		if (Set_Animation(CHARACTER_ANIM::STANDUP, false))
		{
			m_eKnockdownStep = KNOCKDOWN_STEP::STANDUP;
		}
		else
		{
			m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
			Set_Animation(m_isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
		}
	}

	if (PLAYER_ACTION_STATE::SKILL != action)
	{
		m_bHasEffectActionFacingYaw = false;
		m_fEffectActionFacingYawDegrees = 0.f;
	}

	if (action != PLAYER_ACTION_STATE::KNOCKDOWN)
	{
		m_isKnockbackAirborne = false;
	}

	Update_ActionEmissiveOverride(action, skillId);
	m_hasNetworkSkillTarget = hasSkillTarget;
	m_NetworkSkillTarget = hasSkillTarget ? skillTarget : float3_t{};
	m_eNetworkAction = action;

	return true;
}

// 호출 위치 · CCharacter::Apply_MazePresentation
void CCharacter::Apply_NetworkStance(const LostArk::Shared::PLAYER_STANCE_ID stance)
{
	const bool_t hasChanged = m_eStance != stance;

	m_eStance = stance;

	/* 스탠스가 대기·달리기 클립을 소유하면 이미 멈춰 있는 몸체 자세도
	갱신한다. Set_Locomotion은 이동 상태가 바뀔 때만 호출되기 때문이다.
	실행 중인 스킬은 현재 클립을 마친 뒤 새 스탠스를 적용한다. */
	// 판단 1. 자세 변경과 스킬 재생이 같은 애니메이션을 사용한다. 현재 행동을 가로채지 않는 조건에서만 자세 변경을 바로 표현한다.
	if (hasChanged && !Is_PlayingSkill() && m_eNetworkAction == LostArk::Shared::PLAYER_ACTION_STATE::NONE &&
		m_eKnockdownStep == KNOCKDOWN_STEP::NONE)
	{
		Set_Animation(m_isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
	}

	/* 가디언나이트 날개처럼 스탠스에 종속된 장비도 스탠스 무기와
	함께 표시를 바꾼다. 스탠스 지정이 없는 파츠는 유지한다. */
	for (uint32_t i = 0; i < m_pSpec->iNumEquipment; ++i)
	{
		const EQUIPMENT_PART_SPEC& equipment = m_pSpec->pEquipment[i];

		if (LostArk::Shared::PLAYER_STANCE_ID::NONE == equipment.eRequiredStance)
		{
			continue;
		}

		Set_PartVisible(equipment.pPartTag, !equipment.isHidden && equipment.eRequiredStance == stance);
	}

	if (m_isEquipmentPreviewActive)
	{
		Sync_EquipmentPreviewStanceVisibility();

		const bool_t isDefaultWeaponReplaced =
			0u !=
			(m_iEquipmentPreviewOccupiedSlotsMask & EquipmentPresentationSlotMask(EQUIPMENT_PRESENTATION_SLOT::WEAPON));

		for (uint32_t i = 0; i < m_pSpec->iNumWeapons; ++i)
		{
			const WEAPON_PART_SPEC& weapon = m_pSpec->pWeapons[i];

			Set_PartVisible(
				weapon.pPartTag,
				!isDefaultWeaponReplaced && 0u == m_iVehicleId &&
					(LostArk::Shared::PLAYER_STANCE_ID::NONE == weapon.eRequiredStance ||
					 weapon.eRequiredStance == stance));
		}

		return;
	}

	for (uint32_t i = 0; i < m_pSpec->iNumWeapons; ++i)
	{
		const WEAPON_PART_SPEC& weapon = m_pSpec->pWeapons[i];

		Set_PartVisible(
			weapon.pPartTag,
			0u == m_iVehicleId && (LostArk::Shared::PLAYER_STANCE_ID::NONE == weapon.eRequiredStance ||
								   weapon.eRequiredStance == stance));
	}
}

// 호출 위치 · CCharacter::Apply_NetworkAction
// m_pChain가 null인 경우 또는 0u 값이 comboStage와 같은 경우 false를 반환한다.
bool_t CCharacter::Advance_ComboStage(const uint8_t comboStage)
{
	// 판단 1. m_pChain의 멤버 stages에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pChain || 0u == comboStage)
	{
		return false;
	}

	const int32_t stage = static_cast<int32_t>(comboStage) - 1;

	if (stage >= static_cast<int32_t>(m_pChain->stages.size()))
	{
		return false;
	}

	m_iChainStage = stage;
	m_iChainStep = 0;

	return Start_Clip(m_pChain->stages[stage].clips[0]);
}

NS_END
