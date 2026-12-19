#include "Valtan_Internal.h"

NS_BEGIN(Client)

using namespace ValtanDetail;

static bool Is_TrashRetryAction(string_view patternId, string_view candidate)
{
	const string_view prefix = patternId == "VALTAN_TRASH"            ? "valtan.sequence.center-trash-rush-if."
							   : patternId == "VALTAN_TRASH_CATCH_IF" ? "valtan.sequence.rush-if."
																	  : "";

	if (prefix.empty() || !candidate.starts_with(prefix))
	{
		return false;
	}

	candidate.remove_prefix(prefix.size());
	constexpr string_view retryActions[]{
		"recharge-wait-02",
		"retry-windup-02",
		"retry-rush-02",
		"retry-miss-02",
		"recharge-wait-03",
		"retry-windup-03",
		"retry-rush-03",
		"retry-exhausted",
		"catch-counter",
		"catch-pre-impact",
		"catch-slam",
		"execute-tail"};

	return find(begin(retryActions), end(retryActions), candidate) != end(retryActions);
}

// 호출 위치 · CValtan::Apply_BossCombatState
// 두 서버 전투 상태의 주요 필드를 비교해 같은 표현 상태인지 판정한다.
static bool Is_SameBossCombatState(
	const LostArk::Shared::BOSS_COMBAT_SNAPSHOT& left, const LostArk::Shared::BOSS_COMBAT_SNAPSHOT& right)
{
	return tie(left.iStateRevision,
			   left.iAlivePartMask,
			   left.iFlags,
			   left.iCurrentStagger,
			   left.iMaximumStagger,
			   left.iCurrentShield,
			   left.iMaximumShield,
			   left.iResponseProgress,
			   left.iResponseThreshold,
			   left.iGameplayPhase) == tie(right.iStateRevision,
										   right.iAlivePartMask,
										   right.iFlags,
										   right.iCurrentStagger,
										   right.iMaximumStagger,
										   right.iCurrentShield,
										   right.iMaximumShield,
										   right.iResponseProgress,
										   right.iResponseThreshold,
										   right.iGameplayPhase);
}

// 호출 위치 · CValtan::Apply_BossCombatState
// 수신한 보스 전투 상태가 표현에 사용할 수 있는 값과 범위인지 검사한다.
static bool Is_ValidBossCombatState(const LostArk::Shared::BOSS_COMBAT_SNAPSHOT& state)
{
	const bool_t hasShield =
		LostArk::Shared::Has_BossCombatFlag(state.iFlags, LostArk::Shared::BOSS_COMBAT_STATE_FLAG::SHIELDED);
	const bool_t isInvulnerable =
		LostArk::Shared::Has_BossCombatFlag(state.iFlags, LostArk::Shared::BOSS_COMBAT_STATE_FLAG::INVULNERABLE);
	const bool_t isGhostHidden =
		LostArk::Shared::Has_BossCombatFlag(state.iFlags, LostArk::Shared::BOSS_COMBAT_STATE_FLAG::GHOST_HIDDEN);

	return 0u != state.iStateRevision &&
		   0u == (state.iFlags & static_cast<uint16_t>(~LostArk::Shared::BOSS_COMBAT_STATE_KNOWN_FLAG_MASK)) &&
		   state.iCurrentStagger <= state.iMaximumStagger && state.iCurrentShield <= state.iMaximumShield &&
		   state.iResponseProgress <= state.iResponseThreshold && (hasShield == (0u != state.iCurrentShield)) &&
		   (!isGhostHidden || (isInvulnerable && state.iGameplayPhase >= 3u)) && 0u != state.iGameplayPhase;
}

// 서버 사망 상태에 대응하는 발탄의 사망 애니메이션·표현을 시작한다.
bool_t CValtan::Begin_NetworkDeathPresentation()
{
	if (!m_isServerAuthoritative || m_isReplicationDormant)
	{
		return false;
	}

	if (m_DeathPresentationClock.Has_Started())
	{
		return !Is_NetworkDeathPresentationComplete();
	}

	Stop_DefaultParticles();
	m_iState = VALTAN_STATE::DEAD;
	m_strServerPatternId.clear();
	m_strServerActionId.clear();
	m_iServerActionStartTick = 0u;
	m_iServerPatternStageIndex = 0u;
	m_iNetworkSampleCount = 0u;
	m_hasNetworkTransformState = false;
	m_fHitFlashRemainingSeconds = 0.f;
	m_HitFlash = {};

	const auto owner = static_pointer_cast<CValtan>(shared_from_this());

	Detach_PatternTargetFollowEffectRoots();
	CEffectPresentationService::Stop_BossOwner(owner);
	Client::CEffectV2Runtime::Sync_Stage(Client::EFFECT_V2_TARGET::From_Valtan(owner), "", 0.f, m_pDevice, m_pContext);
	bool_t hasPlayableClip = false;
	f32_t durationSeconds = 0.f;
	const BOSS_ACTOR_ENTRY* actor = CActorCatalog::Find_Boss(m_strArchetypeId);

	if (nullptr != actor && nullptr != m_pBodyModelCom && !actor->presentationClips.dead.empty())
	{
		for (uint32_t index = 0u; index < m_pBodyModelCom->Get_NumAnimations(); ++index)
		{
			const char* name = m_pBodyModelCom->Get_AnimationName(index);

			if (nullptr == name || actor->presentationClips.dead != name)
			{
				continue;
			}

			f32_t position = 0.f, durationTicks = 0.f;
			const f32_t ticksPerSecond = m_pBodyModelCom->Get_AnimationTickPerSecond(index);

			// 판단 1. durationTicks가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!m_pBodyModelCom->Get_AnimationProgress(index, position, durationTicks) || !isfinite(durationTicks) ||
				durationTicks <= 0.f || !isfinite(ticksPerSecond) || ticksPerSecond <= 0.f)
			{
				break;
			}

			durationSeconds = durationTicks / ticksPerSecond;

			if (!isfinite(durationSeconds) || durationSeconds <= 0.f)
			{
				break;
			}

			m_pBodyModelCom->Set_AnimPaused(false);
			m_pBodyModelCom->Set_AnimationSpeed(1.f);
			hasPlayableClip = m_pBodyModelCom->Start_Animation(index, false);

			if (hasPlayableClip)
			{
				m_iDeathAnimationIndex = index;
			}

			break;
		}
	}

	m_DeathPresentationClock.Start(hasPlayableClip, durationSeconds);

	if (!hasPlayableClip)
	{
		OutputDebugStringA(
			("[Client][Valtan] no playable death clip; retire immediately: " + m_strArchetypeId + "\n").c_str());
	}

	Update_RaidBgm(LostArk::Shared::WORLD_ENTITY_ACTION::DEAD, {}, {});

	return !Is_NetworkDeathPresentationComplete();
}

// 사망 연출이 끝나 다음 상태로 넘어갈 수 있는지 조회한다.
bool_t CValtan::Is_NetworkDeathPresentationComplete() const
{
	// 판단 1. m_pBodyModelCom의 멤버 Get_AnimationProgress에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_DeathPresentationClock.Has_Started() || m_DeathPresentationClock.Is_Complete() ||
		nullptr == m_pBodyModelCom || m_pBodyModelCom->Get_CurrentAnimIndex() != m_iDeathAnimationIndex ||
		m_pBodyModelCom->Is_AnimLoop() || m_pBodyModelCom->Is_AnimPaused())
	{
		return true;
	}

	f32_t position = 0.f, duration = 0.f;

	return !m_pBodyModelCom->Get_AnimationProgress(m_iDeathAnimationIndex, position, duration) || !isfinite(position) ||
		   !isfinite(duration) || duration <= 0.f || position >= duration;
}

// 직접 호출 · CClientReplication::Apply_WorldSnapshot(ClientReplication.cpp)
// 서버의 파괴 비트마스크를 부위별 방어구 가시 상태에 반영한다.
bool_t CValtan::Apply_BrokenArmorMask(const uint8_t iBrokenArmorMask)
{
	// 판단 1. 갑옷 파괴는 서버 권위의 살아 있는 복제 표현에서만 적용한다. 동일한 비트 마스크가 반복 수신되면 손상
	// 표시를 다시 만들 필요가 없다.
	if (!m_isServerAuthoritative || m_isReplicationDormant)
	{
		return false;
	}

	if (iBrokenArmorMask == m_iBrokenArmorMask)
	{
		return true;
	}

	m_iBrokenArmorMask = iBrokenArmorMask;
	Refresh_ArmorPartVisibility();

	return true;
}

// 현재 보스 단계·표시 상태에서 방어구 파괴 피드백을 사용할 수 있는지 확인한다.
bool_t CValtan::Is_ArmorBreakAvailable() const
{
	return m_isServerAuthoritative && Is_PresentationVisible() && m_hasBossCombatState &&
		   m_strArchetypeId == "BOSS_VALTAN" && m_BossCombatState.iGameplayPhase < 3u &&
		   m_iOwnerBossNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID &&
		   m_strServerPatternId == "VALTAN_DASH_CHARGE" &&
		   m_strServerActionId == "valtan.attack.dash-charge.recovery" &&
		   (m_BossCombatState.iAlivePartMask & ~static_cast<uint32_t>(m_iBrokenArmorMask) & 3u) != 0u &&
		   LostArk::Shared::Has_BossCombatFlag(
			   m_BossCombatState.iFlags,
			   LostArk::Shared::BOSS_COMBAT_STATE_FLAG::GROGGY);
}

// 발탄이 표시 중이고 전투 상태가 있는 3단계 이전에만 방어구 파괴 피드백의 남은 초를 반환하고, 다른 경우에는 0을 반환한다.
f32_t CValtan::Get_ArmorBreakFeedbackRemainingSeconds() const
{
	return Is_PresentationVisible() && m_hasBossCombatState && m_BossCombatState.iGameplayPhase < 3u
			   ? m_fArmorBreakFeedbackRemainingSeconds
			   : 0.f;
}

// 직접 호출 · CClientReplication::Apply_WorldEntitySpawn(ClientReplication.cpp)
bool_t CValtan::Apply_NetworkState(
	const float3_t& position,
	const f32_t yawDegrees,
	const LostArk::Shared::WORLD_ENTITY_ACTION action,
	const string_view patternId,
	const string_view actionId,
	const uint32_t iServerTick,
	const uint32_t iActionStartTick,
	const uint32_t iPatternSequence,
	const uint32_t iPatternStageIndex,
	const PATTERN_TARGET_SNAPSHOT_POSE& PatternTargetPose,
	const LostArk::Shared::PORTAL_RUSH_ROUTE_SNAPSHOT& PortalRushRoute,
	const LostArk::Shared::PATTERN_LANDING_SNAPSHOT& PatternLanding)
{
	// 판단 1. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_isServerAuthoritative || m_isReplicationDormant || nullptr == m_pTransformCom || !isfinite(position.x) ||
		!isfinite(position.y) || !isfinite(position.z) || !isfinite(yawDegrees))
	{
		return false;
	}

	uint32_t nextState = VALTAN_STATE::IDLE;

	switch (action)
	{
	case LostArk::Shared::WORLD_ENTITY_ACTION::IDLE:
		nextState = VALTAN_STATE::IDLE;
		break;
	case LostArk::Shared::WORLD_ENTITY_ACTION::CHASE:
		nextState = VALTAN_STATE::CHASE;
		break;
	case LostArk::Shared::WORLD_ENTITY_ACTION::PATTERN_WINDUP:
		nextState = VALTAN_STATE::PATTERN_WINDUP;
		break;
	case LostArk::Shared::WORLD_ENTITY_ACTION::PATTERN_ACTIVE:
		nextState = VALTAN_STATE::PATTERN_ACTIVE;
		break;
	case LostArk::Shared::WORLD_ENTITY_ACTION::PATTERN_RECOVERY:
		nextState = VALTAN_STATE::PATTERN_RECOVERY;
		break;
	case LostArk::Shared::WORLD_ENTITY_ACTION::DEAD:
		nextState = VALTAN_STATE::DEAD;
		break;
	default:
		return false;
	}

	const bool_t isPatternState = VALTAN_STATE::PATTERN_WINDUP == nextState ||
								  VALTAN_STATE::PATTERN_ACTIVE == nextState ||
								  VALTAN_STATE::PATTERN_RECOVERY == nextState;

	if (PatternLanding.isValid && (!isPatternState || !isfinite(PatternLanding.fPositionX) ||
								   !isfinite(PatternLanding.fPositionY) || !isfinite(PatternLanding.fPositionZ)))
	{
		return false;
	}

	const bool_t bWarpPortalRushStage = isPatternState && "VALTAN_WARP" == patternId && iPatternStageIndex >= 1u &&
										iPatternStageIndex <= 8u && actionId.starts_with("valtan.sequence.warp.step-");
	const bool_t bGhostPortalRushStage = isPatternState && "BOSS_VALTAN_GHOST" == m_strArchetypeId &&
										 LostArk::Shared::INVALID_NET_ENTITY_ID != m_iOwnerBossNetEntityId &&
										 0u == iPatternStageIndex && "VALTAN_GHOST_PORTAL_ONCE" == patternId &&
										 "valtan.ghost.portal-once.active" == actionId;
	const bool_t bPortalRushStage = bWarpPortalRushStage || bGhostPortalRushStage;
	const float portalDeltaX = PortalRushRoute.fEndX - PortalRushRoute.fStartX;
	const float portalDeltaZ = PortalRushRoute.fEndZ - PortalRushRoute.fStartZ;

	if (bPortalRushStage != PortalRushRoute.isValid ||
		(PortalRushRoute.isValid &&
		 (!isfinite(PortalRushRoute.fStartX) || !isfinite(PortalRushRoute.fStartY) ||
		  !isfinite(PortalRushRoute.fStartZ) || !isfinite(PortalRushRoute.fEndX) || !isfinite(PortalRushRoute.fEndY) ||
		  !isfinite(PortalRushRoute.fEndZ) || !isfinite(portalDeltaX) || !isfinite(portalDeltaZ) ||
		  portalDeltaX * portalDeltaX + portalDeltaZ * portalDeltaZ <= 0.000001f)))
	{
		return false;
	}

	if (0u != m_iLastServerTick &&
		(0u == iServerTick || (iServerTick != m_iLastServerTick &&
							   !Client::CActionPresentationTimeline::Is_ForwardTick(iServerTick, m_iLastServerTick))))
	{
		return false;
	}

	// 판단 2. VALTAN_STATE::DEAD 상태에 들어온 경우의 동작은 Detach_PatternTargetFollowEffectRoots 호출로 처리한다.
	if (VALTAN_STATE::DEAD == nextState)
	{
		Detach_PatternTargetFollowEffectRoots();
		m_iServerPatternTargetNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		m_iServerPatternTargetPoseSequence = 0u;
		m_bHasServerPatternTargetSnapshotPose = false;
		m_bServerPatternTargetIdentityStable = false;
		m_PortalRushRoute = {};
		m_PatternLanding = {};

		if (!m_DeathPresentationClock.Has_Started())
		{
			m_pTransformCom->Set_State(STATE::POSITION, XMVectorSet(position.x, position.y, position.z, 1.f));
			m_pTransformCom->Rotation(0.f, yawDegrees, 0.f);
			m_fPresentationYawDegrees = yawDegrees;
			Begin_NetworkDeathPresentation();
		}

		if (0u != iServerTick)
		{
			m_iLastServerTick = iServerTick;
		}

		return true;
	}

	if (m_DeathPresentationClock.Has_Started())
	{
		return false;
	}

	f32_t fActionAgeSeconds = 0.f;

	if (isPatternState)
	{
		if (patternId.empty() || actionId.empty() || 0u == iServerTick || 0u == iActionStartTick ||
			0u == iPatternSequence ||
			!Client::CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				iServerTick,
				iActionStartTick,
				VALTAN_SERVER_TICK_HZ,
				fActionAgeSeconds))
		{
			return false;
		}

		if (0u != m_iServerPatternSequence)
		{
			if (iPatternSequence != m_iServerPatternSequence &&
				!Client::CActionPresentationTimeline::Is_ForwardTick(iPatternSequence, m_iServerPatternSequence))
			{
				return false;
			}

			if (iPatternSequence == m_iServerPatternSequence)
			{
				const bool_t bActionStartChanged =
					m_iServerActionStartTick != 0u && iActionStartTick != m_iServerActionStartTick;
				const bool_t bNewerActionStart =
					bActionStartChanged &&
					Client::CActionPresentationTimeline::Is_ForwardTick(iActionStartTick, m_iServerActionStartTick);

				// 버러지 반복은 같은 패턴 순번을 유지한다. 동작 시작 틱이
				// 새로우면 같은 Stage의 다음 반복을 묶어 보낸 스냅샷도 수락한다.
				const bool_t bTrashRetry = bNewerActionStart && Is_TrashRetryAction(patternId, m_strServerActionId) &&
										   Is_TrashRetryAction(patternId, actionId);

				if (m_strServerPatternId != patternId || (bActionStartChanged && !bNewerActionStart) ||
					(iPatternStageIndex < m_iServerPatternStageIndex && !bTrashRetry) ||
					(iPatternStageIndex == m_iServerPatternStageIndex && bActionStartChanged && !bTrashRetry))
				{
					return false;
				}
			}
		}
	}

	const bool_t actionIdChanged = m_strServerActionId != actionId;
	const bool_t patternIdChanged = m_strServerPatternId != patternId;
	const bool_t patternEdgeChanged =
		isPatternState &&
		(patternIdChanged || actionIdChanged || iPatternSequence != m_iServerPatternSequence ||
		 iPatternStageIndex != m_iServerPatternStageIndex || iActionStartTick != m_iServerActionStartTick);

	if (!patternEdgeChanged && bPortalRushStage && m_PortalRushRoute.isValid && m_PortalRushRoute != PortalRushRoute)
	{
		return false;
	}

	if (isPatternState && iPatternSequence == m_iServerPatternSequence && m_PatternLanding.isValid &&
		PatternLanding.isValid && m_PatternLanding != PatternLanding)
	{
		// 서버 패턴이 유지되는 동안 착지점은 Stage가 바뀌어도 고정이다.
		return false;
	}

	/* 연속 ACTIVE처럼 여러 Stage가 같은 엔티티 동작 종류를 쓸 수 있다.
	이때 Stage의 actionId 변경으로 클립 교체 경계를 찾는다. */
	const bool_t bAnimationEdgeChanged = m_iState != nextState || patternEdgeChanged;
	size_t iAcceptedPatternClipOccurrenceIndex = m_iPatternPresentationClipOccurrenceIndex;
	bool_t bCommitPatternClipOccurrenceIndex = false;
	const bool_t bEnteredDead = VALTAN_STATE::DEAD == nextState && m_iState != nextState;
	const uint32_t iPreviousActionStartTick = m_iServerActionStartTick;

	if (nullptr != m_pBodyModelCom &&
		(bAnimationEdgeChanged ||
		 (isPatternState && fActionAgeSeconds > m_fServerActionAgeSeconds + VALTAN_PRESENTATION_SEEK_EPSILON_SECONDS)))
	{
		const BOSS_ACTOR_ENTRY* pActor = CActorCatalog::Find_Boss(m_strArchetypeId);

		if (nullptr == pActor)
		{
			return false;
		}

		const string* pClip = Resolve_ValtanPresentationClip(*pActor, action);

		// 판단 3. pClip의 멤버 c_str에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pClip)
		{
			return false;
		}

		if (!isPatternState)
		{
			m_pBodyModelCom->Set_AnimPaused(false);

			if (bAnimationEdgeChanged && !m_pBodyModelCom->Start_Animation(pClip->c_str(), true))
			{
				return false;
			}

			if (bAnimationEdgeChanged)
			{
				Client::CEffectV2Runtime::Notify_Clip(
					Client::EFFECT_V2_TARGET::From_Valtan(static_pointer_cast<CValtan>(shared_from_this())),
					pClip->c_str());
			}

			m_pBodyModelCom->Set_AnimationSpeed(1.f);
		}
		else
		{
			if (!Apply_PatternPresentationSample(
					actionId,
					*pClip,
					fActionAgeSeconds,
					bAnimationEdgeChanged,
					m_iPatternPresentationClipOccurrenceIndex,
					iAcceptedPatternClipOccurrenceIndex))
			{
				return false;
			}

			bCommitPatternClipOccurrenceIndex = true;
		}
	}

	/* 검증과 애니메이션 시각 적용에 모두 성공한 스냅샷만
	   수락한다. 새 동작의 큐를 넣기 전에 이전 서버
	   동작을 정리해 한 프레임에 A→B가 들어와도 A의
	   지연 큐를 남기지 않는다. */
	if (0u != iPreviousActionStartTick && (patternEdgeChanged || !isPatternState))
	{
		// 돌진 중 벽 충돌 GROGGY·이동거리 완료·패턴
		// 교체·사망 중 어느 경계가 승인돼도 이동 오라를 종료한다.
		const bool_t bChargeEnded =
			m_strServerPatternId == "VALTAN_DASH_CHARGE" && m_strServerActionId == "valtan.attack.dash-charge.active";

		CEffectPresentationService::Stop_BossAction(
			static_pointer_cast<CValtan>(shared_from_this()),
			iPreviousActionStartTick,
			bChargeEnded);
	}

	if (!isPatternState || iPatternSequence != m_iServerPatternSequence)
	{
		Detach_PatternTargetFollowEffectRoots();
	}

	Queue_NetworkTransformSample(position, yawDegrees, iServerTick);
	m_strServerActionId.assign(actionId);
	m_iState = nextState;

	if (0u != iServerTick)
	{
		m_iLastServerTick = iServerTick;
	}

	if (isPatternState)
	{
		m_PatternLanding = PatternLanding;
		/* 패턴·동작·경로 조합이 검증되면 초기 스폰의 임시 숨김을
		해제하고 저작된 bodyVisibility가 표시를 결정한다.
		그 사이 대기 자세가 한 프레임 노출되지 않게 한다. */
		m_bHoldSpawnBodyHiddenUntilPatternSnapshot = false;

		if (iPatternSequence != m_iServerPatternSequence)
		{
			m_fServerPatternFacingYawDegrees = yawDegrees;
		}

		m_fServerPatternCurrentYawDegrees = yawDegrees;
		m_strServerPatternId.assign(patternId);
		m_iServerActionStartTick = iActionStartTick;
		m_iServerPatternSequence = iPatternSequence;
		m_iServerPatternStageIndex = iPatternStageIndex;
		m_fServerActionAgeSeconds = fActionAgeSeconds;
		m_PortalRushRoute = PortalRushRoute;

		if (bGhostPortalRushStage)
		{
			const f32_t fAdmittedRouteAge = (min)(VALTAN_GHOST_PORTAL_RUSH_END_SECONDS, fActionAgeSeconds);

			if (!m_bGhostPortalRoutePresentationActive || patternEdgeChanged)
			{
				m_fGhostPortalRoutePresentationAgeSeconds = fAdmittedRouteAge;
			}
			else
			{
				m_fGhostPortalRoutePresentationAgeSeconds =
					(max)(m_fGhostPortalRoutePresentationAgeSeconds, fAdmittedRouteAge);
			}

			m_bGhostPortalRoutePresentationActive = true;
		}
		else
		{
			m_bGhostPortalRoutePresentationActive = false;
			m_fGhostPortalRoutePresentationAgeSeconds = 0.f;
		}

		Update_PatternBodyVisibilityAtAge(
			m_strServerActionId,
			bGhostPortalRushStage ? m_fGhostPortalRoutePresentationAgeSeconds : fActionAgeSeconds,
			bGhostPortalRushStage);

		const bool_t bIncomingTargetPoseFinite =
			PatternTargetPose.bHasFinitePose &&
			PatternTargetPose.iNetEntityId != LostArk::Shared::INVALID_NET_ENTITY_ID &&
			isfinite(PatternTargetPose.vPosition.x) && isfinite(PatternTargetPose.vPosition.y) &&
			isfinite(PatternTargetPose.vPosition.z) && isfinite(PatternTargetPose.fYawDegrees);

		// 현재 대상을 따라가는 값과 스냅샷에 고정한 앵커는 각각 검증한다. 현재
		// 엔티티 ID는 가장 가까운 대상을 조준하도록 저작한 Stage만 소비한다.
		m_iServerCurrentPatternTargetNetEntityId = PatternTargetPose.iNetEntityId;
		m_bHasServerCurrentPatternTargetPose = bIncomingTargetPoseFinite;

		if (m_iServerPatternTargetPoseSequence != iPatternSequence)
		{
			m_iServerPatternTargetPoseSequence = iPatternSequence;
			m_iServerPatternTargetNetEntityId = PatternTargetPose.iNetEntityId;
			m_bServerPatternTargetIdentityStable = true;
			m_bHasServerPatternTargetSnapshotPose = bIncomingTargetPoseFinite;
		}
		else if (
			m_bServerPatternTargetIdentityStable && PatternTargetPose.iNetEntityId != m_iServerPatternTargetNetEntityId)
		{
			/* 가상 스냅샷 앵커는 패턴 occurrence에 고정된
			   대상에만 허용한다. 같은 순번에서 대상 ID가
			   바뀌면 다른 플레이어를 골라 대신 쓰지 않는다. */
			m_bServerPatternTargetIdentityStable = false;
			m_bHasServerPatternTargetSnapshotPose = false;
		}
		else if (m_bServerPatternTargetIdentityStable)
		{
			m_bHasServerPatternTargetSnapshotPose = bIncomingTargetPoseFinite;
		}

		if (m_bHasServerPatternTargetSnapshotPose)
		{
			m_vServerPatternTargetSnapshotPosition = PatternTargetPose.vPosition;
			m_fServerPatternTargetSnapshotYawDegrees = PatternTargetPose.fYawDegrees;
		}

		if (bCommitPatternClipOccurrenceIndex)
		{
			m_iPatternPresentationClipOccurrenceIndex = iAcceptedPatternClipOccurrenceIndex;
		}

		Update_PatternTargetFollowEffectRoots();
	}
	else
	{
		if (!m_bHoldSpawnBodyHiddenUntilPatternSnapshot)
		{
			m_isPatternBodyHidden = false;
		}

		m_bGhostPortalRoutePresentationActive = false;
		m_fGhostPortalRoutePresentationAgeSeconds = 0.f;
		m_iServerActionStartTick = 0u;
		m_iServerPatternStageIndex = 0u;
		m_fServerActionAgeSeconds = 0.f;
		m_iServerPatternTargetNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		m_iServerPatternTargetPoseSequence = 0u;
		m_fServerPatternCurrentYawDegrees = 0.f;
		m_bHasServerPatternTargetSnapshotPose = false;
		m_bServerPatternTargetIdentityStable = false;
		m_PortalRushRoute = {};
		m_PatternLanding = {};
		m_iPatternPresentationClipOccurrenceIndex = (numeric_limits<size_t>::max)();
		m_bPatternEffectCueScanAgeValid = false;
		m_fPatternEffectCueScanAgeSeconds = 0.f;
	}

	if (isPatternState)
	{
		if (patternEdgeChanged)
		{
			m_AttemptedPatternEffectOccurrenceKeys.clear();
			m_bPatternEffectCueScanAgeValid = false;
			m_fPatternEffectCueScanAgeSeconds = 0.f;
			m_AttemptedPatternSoundOccurrenceKeys.clear();
			m_bPatternSoundCueScanAgeValid = false;
			m_fPatternSoundCueScanAgeSeconds = 0.f;
			m_AttemptedPatternShakeOccurrenceKeys.clear();
			m_bPatternShakeCueScanAgeValid = false;
			m_fPatternShakeCueScanAgeSeconds = 0.f;
		}

		Spawn_DuePatternEffectCues(fActionAgeSeconds);
		Spawn_DuePatternSoundCues(fActionAgeSeconds);
		Spawn_DuePatternShakeCues(fActionAgeSeconds);
		vector<Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK> EffectV2Clocks;

		if (!Build_EffectV2OccurrenceClocksForAction(
				m_pBodyModelCom,
				m_PatternClipByActionId,
				m_strServerActionId,
				EffectV2Clocks))
		{
			OutputDebugStringA(
				("[Client][Valtan] Effect V2 occurrence clock rejected for action: " + m_strServerActionId + "\n")
					.c_str());
			EffectV2Clocks.clear();
		}

		Client::CEffectV2Runtime::Sync_Stage(
			Client::EFFECT_V2_TARGET::From_Valtan(static_pointer_cast<CValtan>(shared_from_this())),
			m_strServerActionId.c_str(),
			fActionAgeSeconds,
			EffectV2Clocks,
			m_pDevice,
			m_pContext);
	}
	else
	{
		Client::CEffectV2Runtime::Sync_Stage(
			Client::EFFECT_V2_TARGET::From_Valtan(static_pointer_cast<CValtan>(shared_from_this())),
			"",
			0.f,
			m_pDevice,
			m_pContext);
	}

	if (!isPatternState && bEnteredDead)
	{
		CEffectPresentationService::Stop_BossOwner(static_pointer_cast<CValtan>(shared_from_this()));
	}

	Update_RaidBgm(action, patternId, actionId);

	return true;
}

// 직접 호출 · CClientReplication::Checkout_ValtanGhostPresentation(ClientReplication.cpp)
// 풀에서 받은 발탄 인스턴스에 새 복제 occurrence의 상태를 연결해 활성화한다.
bool_t CValtan::Activate_ReplicatedPoolOccurrence(
	const float3_t& position, const f32_t yawDegrees, const bool_t bHoldBodyHiddenUntilPatternSnapshot)
{
	// 판단 1. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_isServerAuthoritative || !m_isReplicationDormant || "BOSS_VALTAN_GHOST" != m_strArchetypeId ||
		LostArk::Shared::INVALID_NET_ENTITY_ID == m_iOwnerBossNetEntityId || m_DeathPresentationClock.Has_Started() ||
		nullptr == m_pTransformCom || !isfinite(position.x) || !isfinite(position.y) || !isfinite(position.z) ||
		!isfinite(yawDegrees))
	{
		return false;
	}

	Reset_ReplicatedOccurrenceState();
	m_bHoldSpawnBodyHiddenUntilPatternSnapshot = bHoldBodyHiddenUntilPatternSnapshot;
	m_isPatternBodyHidden = bHoldBodyHiddenUntilPatternSnapshot;
	m_pTransformCom->Set_State(STATE::POSITION, XMVectorSet(position.x, position.y, position.z, 1.f));
	m_pTransformCom->Rotation(0.f, yawDegrees, 0.f);
	m_fPresentationYawDegrees = yawDegrees;

	// 판단 2. m_pColliderCom의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pColliderCom)
	{
		m_pColliderCom->Update(XMMatrixTranslationFromVector(m_pTransformCom->Get_State(STATE::POSITION)));
	}

	if (nullptr != m_pBodyModelCom)
	{
		m_pBodyModelCom->Set_AnimationSpeed(1.f);
		m_pBodyModelCom->Set_AnimPaused(false);
	}

	m_isReplicationDormant = false;
	Client::CEffectV2Runtime::Set_Ignored(
		Client::EFFECT_V2_TARGET::From_Valtan(static_pointer_cast<CValtan>(shared_from_this())),
		false);

	return true;
}

// 풀로 돌려줄 발탄 인스턴스를 휴면 상태로 만들고 실행 중인 연출을 정리한다.
bool_t CValtan::Return_ToReplicatedPool()
{
	if (!m_isServerAuthoritative || m_isReplicationDormant || "BOSS_VALTAN_GHOST" != m_strArchetypeId ||
		LostArk::Shared::INVALID_NET_ENTITY_ID == m_iOwnerBossNetEntityId || m_DeathPresentationClock.Has_Started())
	{
		return false;
	}

	m_isReplicationDormant = true;

	const auto Owner = static_pointer_cast<CValtan>(shared_from_this());

	Detach_PatternTargetFollowEffectRoots();
	CEffectPresentationService::Stop_BossOwner(Owner);
	Client::CEffectV2Runtime::Set_Ignored(Client::EFFECT_V2_TARGET::From_Valtan(Owner), true);
	Reset_ReplicatedOccurrenceState();

	// 판단 1. m_pBodyModelCom의 참조를 얻은 경우에만 멤버 Set_AnimationSpeed에 접근한다.
	if (nullptr != m_pBodyModelCom)
	{
		m_pBodyModelCom->Set_AnimationSpeed(1.f);
		m_pBodyModelCom->Set_AnimPaused(true);
	}

	return true;
}

bool_t CValtan::Apply_BossCombatState(const LostArk::Shared::BOSS_COMBAT_SNAPSHOT& state)
{
	if (!m_isServerAuthoritative || m_isReplicationDormant || !Is_ValidBossCombatState(state))
	{
		return false;
	}

	const bool_t isGhostHidden =
		LostArk::Shared::Has_BossCombatFlag(state.iFlags, LostArk::Shared::BOSS_COMBAT_STATE_FLAG::GHOST_HIDDEN);

	if (isGhostHidden &&
		("BOSS_VALTAN" != m_strArchetypeId || LostArk::Shared::INVALID_NET_ENTITY_ID != m_iOwnerBossNetEntityId))
	{
		return false;
	}

	if (m_hasBossCombatState)
	{
		if (state.iStateRevision < m_BossCombatState.iStateRevision)
		{
			return false;
		}

		// 판단 1. 같은 리비전을 다시 받으면 저장된 상태와 내용까지 대조한다.
		// 재전송은 받아들이되 같은 번호로 다른 전투 상태가 덮이는 경우는 거부한다.
		if (state.iStateRevision == m_BossCombatState.iStateRevision)
		{
			return Is_SameBossCombatState(state, m_BossCombatState);
		}
	}

	/* 3페이즈는 주 보스의 표현 그룹만 교체한다.
	   archetype·NetEntityId·HP·피해 판정은 서버에 유지하고 종속
	   BOSS_VALTAN_GHOST는 각자의 소유 관계를 따른다. */
	if ("BOSS_VALTAN" == m_strArchetypeId && LostArk::Shared::INVALID_NET_ENTITY_ID == m_iOwnerBossNetEntityId)
	{
		const string_view DesiredPresentationArchetype =
			state.iGameplayPhase >= 3u ? "BOSS_VALTAN_GHOST" : "BOSS_VALTAN";

		if (m_strPresentationPartArchetypeId != DesiredPresentationArchetype)
		{
			string PresentationStatus;

			if (!Replace_PresentationPartGroup(DesiredPresentationArchetype, PresentationStatus))
			{
				/* 표현 교체 실패는 유효한 서버 전투 스냅샷의 적용을
				   막지 않는다. 이전 그룹 전체를 계속 그리고 자산 복구
				   후 다음 상태 revision에서 재시도할 수 있다. */
				OutputDebugStringA(
					("[Client][Valtan] phase presentation swap isolated: " + PresentationStatus + "\n").c_str());
			}
		}
	}

	if (m_isGhostPresentationHidden != isGhostHidden)
	{
		/* 재배치 시 몸체와 함께 해당 표현 전체를 숨긴다.
		   숨기는 순간 대상 소유 V2 오브젝트를 해제하고
		   다시 보이면 대상을 등록한다. 그 뒤 수신한 Stage
		   스냅샷으로 해당 Stage의 효과만 복원한다. */
		CEffectV2Runtime::Set_Ignored(
			EFFECT_V2_TARGET::From_Valtan(static_pointer_cast<CValtan>(shared_from_this())),
			isGhostHidden || m_isCinematicPresentationSuppressed);
	}

	m_BossCombatState = state;
	m_hasBossCombatState = true;
	m_isGhostPresentationHidden = isGhostHidden;
	Refresh_ArmorPartVisibility();

	return true;
}

bool_t CValtan::Apply_BossCombatEvent(const LostArk::Shared::BOSS_COMBAT_EVENT& event)
{
	if (!m_isServerAuthoritative || m_isReplicationDormant || 0u == event.iEventSequence || 0u == event.iEventTick ||
		0u == event.iPartMask || LostArk::Shared::BOSS_COMBAT_EVENT_KIND::PART_BROKEN != event.eKind)
	{
		return false;
	}

	if (event.iEventSequence <= m_iLastBossCombatEventSequence)
	{
		return true;
	}

	// 복제는 신뢰성 사건보다 엔티티 상태를 먼저 적용한다. 해당 스냅샷에서
	// 실제 빠진 장갑판인지 확인한 뒤 판별된 각 파츠를 한 번만 알린다.
	const uint32_t removedMask =
		m_hasBossCombatState ? (event.iPartMask & (~m_BossCombatState.iAlivePartMask | m_iBrokenArmorMask)) : 0u;
	const uint32_t newBreakMask = removedMask & ~m_iArmorBreakFeedbackPartMask;

	m_iLastBossCombatEventSequence = event.iEventSequence;

	if (newBreakMask == 0u)
	{
		return true;
	}

	m_iArmorBreakFeedbackPartMask |= newBreakMask;

	for (const auto& [stateMask, partTag] : m_ArmorPartTagsByStateMask)
	{
		(void)partTag;

		if (0u != (newBreakMask & stateMask))
		{
			Set_ArmorPartVisible(stateMask, false);
		}
	}

	if (m_strArchetypeId == "BOSS_VALTAN" && (newBreakMask & 3u) != 0u)
	{
		m_fArmorBreakFeedbackRemainingSeconds = 1.4f;

		if (Is_PresentationVisible() && m_hasBossCombatState && m_BossCombatState.iGameplayPhase < 3u)
		{
			// 판단 1. 원본 420627은 양쪽 위팔에서 Parts1을 떼고 420628은
			// 양손의 Parts2를 쓴다. 같은 신뢰성 사건 ID로는 한 번만 시도한다.
			for (uint32_t part = 0u; part < 2u; ++part)
			{
				if ((newBreakMask & (1u << part)) == 0u)
				{
					continue;
				}

				EFFECT_SPAWN_DESC spawn;
				spawn.strEffectAssetId = part == 0u ? "effect.valtan.action.420627.stage000.full.restore"
													: "effect.valtan.action.420628.stage000.full.restore";
				spawn.pBossOwner = static_pointer_cast<CValtan>(shared_from_this());
				spawn.strOccurrenceId =
					"valtan:armor-break:" + to_string(event.iEventSequence) + ":part:" + to_string(part);
				spawn.iActionStartTick = event.iEventTick;
				spawn.eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::ARENA_ABSOLUTE;
				spawn.bPreserveBossActionTail = true;
				string status;

				if (!CEffectPresentationService::Spawn(spawn, status))
				{
					OutputDebugStringA(("[Client][Valtan] armor-break Effect isolated: " + status + "\n").c_str());
				}
			}
		}
	}

	return true;
}

// 현재 Transform 위치에서 vGoalPosition까지 경로를 요청한다. 내비게이션이나 변환이 없으면 INVALID_GRID를 반환한다.
PATH_RESULT_CODE CValtan::Request_PathToTarget(fvector_t vGoalPosition)
{
	if (nullptr == m_pNavigationCom || nullptr == m_pTransformCom)
	{
		return PATH_RESULT_CODE::INVALID_GRID;
	}

	return m_PathFollower.Request_Path(m_pNavigationCom, m_pTransformCom->Get_State(STATE::POSITION), vGoalPosition);
}

// 발탄의 추적 동작을 시작하거나 중단하는 상태를 설정한다.
void CValtan::Set_ChaseState(bool_t isChasing)
{
	const uint32_t iNextState = isChasing ? VALTAN_STATE::CHASE : VALTAN_STATE::IDLE;

	if (m_iState == iNextState)
	{
		return;
	}

	m_iState = iNextState;

	// 판단 1. m_pBodyModelCom의 참조를 얻은 경우에만 멤버 Set_Animation에 접근한다.
	if (nullptr != m_pBodyModelCom)
	{
		m_pBodyModelCom->Set_Animation(isChasing ? "mesh_run_battle_1" : "mesh_idle_battle_1", true);
		Client::CEffectV2Runtime::Notify_Clip(
			Client::EFFECT_V2_TARGET::From_Valtan(static_pointer_cast<CValtan>(shared_from_this())),
			isChasing ? "mesh_run_battle_1" : "mesh_idle_battle_1");
	}
}

// 호출 위치 · CValtan::Apply_NetworkState
void CValtan::Queue_NetworkTransformSample(const float3_t& position, const f32_t yawDegrees, const uint32_t iServerTick)
{
	bool_t reset =
		/* CClientReplication은 재배치 위치를
		   BossCombat 비트보다 먼저 적용한다. 앞선
		   승인 상태가 숨김이면 큐의 자세를 순간이동 경계로
		   보고 두 틱 보간 이력을 끊는다. 첫 재표시 표본도
		   Apply_NetworkState가 끝난 뒤 숨김을
		   해제하므로 이 처리에 포함된다. */
		m_isGhostPresentationHidden || !m_hasNetworkTransformState || 0u == m_iNetworkSampleCount;

	if (!reset)
	{
		const NETWORK_TRANSFORM_SAMPLE& newest = m_NetworkSamples[m_iNetworkSampleCount - 1u];
		const f32_t dx = position.x - newest.vPosition.x;
		const f32_t dy = position.y - newest.vPosition.y;
		const f32_t dz = position.z - newest.vPosition.z;

		if (dx * dx + dy * dy + dz * dz > NETWORK_TELEPORT_DISTANCE_SQ ||
			(iServerTick < newest.iServerTick &&
			 CActionPresentationTimeline::Is_ForwardTick(iServerTick, newest.iServerTick)))
		{
			reset = true;
		}
	}

	if (reset)
	{
		m_iNetworkSampleCount = 0u;
		m_fPresentationYawDegrees = yawDegrees;
		m_fPlaybackServerTick = static_cast<f32_t>(iServerTick) - NETWORK_INTERPOLATION_DELAY_TICKS;
	}

	// 판단 1. 같은 서버 틱의 위치와 회전은 마지막 표본을 고쳐 쓴다.
	// 표본을 하나 더 넣으면 보간에 쓸 서로 다른 두 시각 대신 동일 틱이 두 자리를 차지한다.
	if (m_iNetworkSampleCount > 0u && m_NetworkSamples[m_iNetworkSampleCount - 1u].iServerTick == iServerTick)
	{
		NETWORK_TRANSFORM_SAMPLE& newest = m_NetworkSamples[m_iNetworkSampleCount - 1u];
		newest.vPosition = position;
		newest.fYawDegrees = yawDegrees;
	}
	else
	{
		if (NETWORK_SAMPLE_CAPACITY == m_iNetworkSampleCount)
		{
			for (size_t i = 1u; i < NETWORK_SAMPLE_CAPACITY; ++i)
			{
				m_NetworkSamples[i - 1u] = m_NetworkSamples[i];
			}

			--m_iNetworkSampleCount;
		}

		NETWORK_TRANSFORM_SAMPLE& sample = m_NetworkSamples[m_iNetworkSampleCount++];
		sample.iServerTick = iServerTick;
		sample.vPosition = position;
		sample.fYawDegrees = yawDegrees;
	}

	m_hasNetworkTransformState = true;
}

// 호출 위치 · CValtan::Update
// 복제 샘플의 가장 오래된 틱과 최신 틱을 기준으로 재생 위치를 갱신한다. 샘플이 없거나 경과 초가 잘못되면 현재 변환을 유지한다.
void CValtan::Update_NetworkTransform(const f32_t fTimeDelta)
{
	if (!m_hasNetworkTransformState || nullptr == m_pTransformCom || 0u == m_iNetworkSampleCount ||
		!isfinite(fTimeDelta) || fTimeDelta < 0.f)
	{
		return;
	}

	const f32_t oldestTick = static_cast<f32_t>(m_NetworkSamples[0].iServerTick);
	const f32_t newestTick = static_cast<f32_t>(m_NetworkSamples[m_iNetworkSampleCount - 1u].iServerTick);

	m_fPlaybackServerTick += fTimeDelta * VALTAN_SERVER_TICK_HZ;

	const f32_t targetTick = newestTick - NETWORK_INTERPOLATION_DELAY_TICKS;
	const f32_t drift = targetTick - m_fPlaybackServerTick;

	if (fabsf(drift) > NETWORK_PLAYBACK_SNAP_TICKS)
	{
		m_fPlaybackServerTick = targetTick;
	}
	else
	{
		m_fPlaybackServerTick += drift * (min)(1.f, NETWORK_PLAYBACK_DRIFT_GAIN * fTimeDelta);
	}

	m_fPlaybackServerTick = (max)(oldestTick, (min)(newestTick, m_fPlaybackServerTick));

	size_t older = m_iNetworkSampleCount - 1u;

	for (size_t i = 0u; i + 1u < m_iNetworkSampleCount; ++i)
	{
		if (m_fPlaybackServerTick <= static_cast<f32_t>(m_NetworkSamples[i + 1u].iServerTick))
		{
			older = i;
			break;
		}
	}

	const NETWORK_TRANSFORM_SAMPLE& from = m_NetworkSamples[older];
	const NETWORK_TRANSFORM_SAMPLE& to = m_NetworkSamples[(min)(older + 1u, m_iNetworkSampleCount - 1u)];
	vector_t nextPosition = XMVectorSet(to.vPosition.x, to.vPosition.y, to.vPosition.z, 1.f);
	f32_t targetYawDegrees = to.fYawDegrees;

	if (to.iServerTick > from.iServerTick)
	{
		const f32_t ratio = (m_fPlaybackServerTick - static_cast<f32_t>(from.iServerTick)) /
							static_cast<f32_t>(to.iServerTick - from.iServerTick);
		const vector_t fromPosition = XMVectorSet(from.vPosition.x, from.vPosition.y, from.vPosition.z, 1.f);
		nextPosition = XMVectorLerp(fromPosition, nextPosition, ratio);

		f32_t yawSpan = to.fYawDegrees - from.fYawDegrees;

		while (yawSpan > 180.f)
		{
			yawSpan -= 360.f;
		}

		while (yawSpan < -180.f)
		{
			yawSpan += 360.f;
		}

		targetYawDegrees = from.fYawDegrees + yawSpan * ratio;
	}

	m_pTransformCom->Set_State(STATE::POSITION, XMVectorSetW(nextPosition, 1.f));
	f32_t yawDifference = targetYawDegrees - m_fPresentationYawDegrees;

	while (yawDifference > 180.f)
	{
		yawDifference -= 360.f;
	}

	while (yawDifference < -180.f)
	{
		yawDifference += 360.f;
	}

	const f32_t yawStep = NETWORK_TURN_DEGREES_PER_SECOND * fTimeDelta;

	if (fabsf(yawDifference) <= yawStep)
	{
		m_fPresentationYawDegrees = targetYawDegrees;
	}
	else
	{
		m_fPresentationYawDegrees += yawDifference > 0.f ? yawStep : -yawStep;
	}

	m_pTransformCom->Rotation(0.f, m_fPresentationYawDegrees, 0.f);

	// 판단 1. m_pColliderCom의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pColliderCom)
	{
		m_pColliderCom->Update(XMMatrixTranslationFromVector(m_pTransformCom->Get_State(STATE::POSITION)));
	}
}

// 이전 복제 엔티티에서 남은 타임라인 occurrence·기믹 표현 상태를 초기화한다.
void CValtan::Reset_ReplicatedOccurrenceState()
{
	Stop_DefaultParticles();
	m_iState = 0u;
	m_PathFollower.Cancel();
	m_hasLastPathGoal = false;
	m_fRepathTime = 0.f;
	m_vLastPathGoal = {};
	m_BossCombatState = {};
	m_hasBossCombatState = false;
	m_isGhostPresentationHidden = false;
	m_isPatternBodyHidden = false;
	m_bHoldSpawnBodyHiddenUntilPatternSnapshot = false;
	m_bGhostPortalRoutePresentationActive = false;
	m_fGhostPortalRoutePresentationAgeSeconds = 0.f;
	m_iBrokenArmorMask = 0u;
	m_iLastBossCombatEventSequence = 0u;
	m_fArmorBreakFeedbackRemainingSeconds = 0.f;
	m_iArmorBreakFeedbackPartMask = 0u;
	m_fHitFlashRemainingSeconds = 0.f;
	m_HitFlash = {};
	m_iNetworkSampleCount = 0u;

	for (NETWORK_TRANSFORM_SAMPLE& Sample : m_NetworkSamples)
	{
		Sample = {};
	}

	m_fPlaybackServerTick = 0.f;
	m_fPresentationYawDegrees = 0.f;
	m_hasNetworkTransformState = false;
	m_strServerPatternId.clear();
	m_strServerActionId.clear();
	m_iLastServerTick = 0u;
	m_iServerActionStartTick = 0u;
	m_iServerPatternSequence = 0u;
	m_iServerPatternStageIndex = 0u;
	m_fServerActionAgeSeconds = 0.f;
	m_fServerPatternFacingYawDegrees = 0.f;
	m_fServerPatternCurrentYawDegrees = 0.f;
	m_iServerPatternTargetNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	m_iServerPatternTargetPoseSequence = 0u;
	m_PatternLanding = {};
	m_vServerPatternTargetSnapshotPosition = {};
	m_fServerPatternTargetSnapshotYawDegrees = 0.f;
	m_bHasServerPatternTargetSnapshotPose = false;
	m_bServerPatternTargetIdentityStable = false;
	m_PortalRushRoute = {};
	m_iPatternPresentationClipOccurrenceIndex = (numeric_limits<size_t>::max)();
	m_AttemptedPatternEffectOccurrenceKeys.clear();
	m_bPatternEffectCueScanAgeValid = false;
	m_fPatternEffectCueScanAgeSeconds = 0.f;
	m_AttemptedPatternSoundOccurrenceKeys.clear();
	m_bPatternSoundCueScanAgeValid = false;
	m_fPatternSoundCueScanAgeSeconds = 0.f;
	m_AttemptedPatternShakeOccurrenceKeys.clear();
	m_bPatternShakeCueScanAgeValid = false;
	m_fPatternShakeCueScanAgeSeconds = 0.f;
	m_iLastCombatObjectPresentationEventSequence = 0u;
	m_ArmedCombatObjectTerminalOwners.clear();
	m_iDeathAnimationIndex = (numeric_limits<uint32_t>::max)();
	m_strPreviewHitActionId.clear();
	m_fPreviewHitAgeSeconds = 0.f;
	Refresh_ArmorPartVisibility();
}

NS_END
