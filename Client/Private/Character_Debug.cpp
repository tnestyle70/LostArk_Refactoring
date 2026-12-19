#include "Character_Internal.h"

NS_BEGIN(Client)

using namespace CharacterDetail;

// 입력 fTimeDelta를 Update_SkillProjectileDebug에 전달한다.
#ifdef _DEBUG
void CCharacter::Submit_DebugPresentation(f32_t fTimeDelta)
{
	if (m_isNavigationDebugVisible && m_pNavigationCom)
	{
		CGameInstance::Get().Add_DebugComponent(m_pNavigationCom);
	}

	if (m_isCombatColliderDebugVisible && m_pColliderCom)
	{
		CGameInstance::Get().Add_DebugComponent(m_pColliderCom);
	}

	// 판단 1. m_isSkillHitAreaDebugVisible에 따라 실행 대상이 갈린다. 이 조건이면 Update_SkillProjectileDebug 호출로 진행하고
	// 반대쪽은 m_DebugProjectiles.clear 호출을 수행한다.
	if (m_isSkillHitAreaDebugVisible)
	{
		Update_SkillProjectileDebug(fTimeDelta);
		Draw_SkillHitAreaDebug();
	}
	else
	{
		m_DebugProjectiles.clear();
	}
}

void CCharacter::Draw_SkillHitAreaDebug() const
{
	if (nullptr == m_pBodyModel || nullptr == m_pTransformCom)
	{
		return;
	}

	constexpr uint32_t PROJECTILE_COLOR_RGBA = 255u | (170u << 8) | (30u << 16) | (255u << 24);

	for (const DEBUG_PROJECTILE_WIRE& Wire : m_DebugProjectiles)
	{
		const vector_t vLook = XMVectorSet(Wire.fDirectionX, 0.f, Wire.fDirectionZ, 0.f);
		const vector_t vRight = XMVector3Normalize(XMVector3Cross(XMVectorSet(0.f, 1.f, 0.f, 0.f), vLook));
		float4x4_t Root{};

		XMStoreFloat4x4(
			&Root,
			XMMatrixSet(
				XMVectorGetX(vRight),
				0.f,
				XMVectorGetZ(vRight),
				0.f,
				0.f,
				1.f,
				0.f,
				0.f,
				Wire.fDirectionX,
				0.f,
				Wire.fDirectionZ,
				0.f,
				Wire.fX,
				Wire.fY,
				Wire.fZ,
				1.f));

		for (const HIT_AREA_SHAPE& Shape : m_EffectCueDocument.Projectiles[Wire.iCue].Shapes)
		{
			CHitAreaWire::Draw(Root, Shape, PROJECTILE_COLOR_RGBA);
		}
	}

	const uint32_t iAnimation = m_pBodyModel->Get_CurrentAnimIndex();
	const char_t* pClipName = m_pBodyModel->Get_AnimationName(iAnimation);
	f32_t fPosition = 0.f;
	f32_t fDuration = 0.f;
	const f32_t fTicksPerSecond = m_pBodyModel->Get_AnimationTickPerSecond(iAnimation);

	if (nullptr == pClipName || fTicksPerSecond <= 0.f ||
		!m_pBodyModel->Get_AnimationProgress(iAnimation, fPosition, fDuration))
	{
		return;
	}

	f32_t fFallbackRangeMeters = 0.f;

	if (Try_Get_CurrentFallbackHitRange(fFallbackRangeMeters))
	{
		/* HIT_AREA_SHAPE는 원본 정수 센티미터이고
		   PlayerSkills.maximumRange와 서버 충돌
		   단위는 미터다. 회색 와이어는 서버 단일 대상 대체 사거리만
		   표시하며 클라이언트 충돌 판정에는 사용하지 않는다. */
		HIT_AREA_SHAPE Fallback{};
		Fallback.iAreaType = 1;
		Fallback.iAreaRange = static_cast<int32_t>(lround(fFallbackRangeMeters * 100.f));
		constexpr uint32_t FALLBACK_RANGE_COLOR_RGBA = 170u | (170u << 8) | (170u << 16) | (255u << 24);
		float4x4_t Root = *m_pTransformCom->Get_WorldMatrixPtr();

		if (m_hasNetworkSkillTarget)
		{
			Root._41 = m_NetworkSkillTarget.x;
			Root._42 = m_NetworkSkillTarget.y;
			Root._43 = m_NetworkSkillTarget.z;
		}

		CHitAreaWire::Draw(Root, Fallback, FALLBACK_RANGE_COLOR_RGBA);
	}

	const f32_t fNowMs = fPosition * 1000.f / fTicksPerSecond;
	constexpr uint32_t ACTIVE_HIT_COLOR_RGBA = 255u | (70u << 8) | (60u << 16) | (255u << 24);
	constexpr f32_t MIN_VISIBLE_HIT_WINDOW_MS = 300.f;

	for (const ANIMATION_HIT_CUE& Hit : m_EffectCueDocument.Hits)
	{
		// 판단 1. 이번 순회가 찾는 이름은 pClipName다. Hit.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (Hit.Shape.iAreaType <= 0 || Hit.strClipName != pClipName)
		{
			continue;
		}

		const f32_t fWidthMs = (max)(static_cast<f32_t>(Hit.iEndMs - Hit.iStartMs), MIN_VISIBLE_HIT_WINDOW_MS);

		for (uint32_t iTick = 0u; iTick < Hit.iRepeatCount; ++iTick)
		{
			const f32_t fTickMs = static_cast<f32_t>(Hit.iStartMs + Hit.iRepeatMs * iTick);

			if (fNowMs >= fTickMs && fNowMs <= fTickMs + fWidthMs)
			{
				CHitAreaWire::Draw(*m_pTransformCom->Get_WorldMatrixPtr(), Hit.Shape, ACTIVE_HIT_COLOR_RGBA);
				break;
			}
		}
	}
}

// 호출 위치 · CCharacter::Submit_DebugPresentation
void CCharacter::Update_SkillProjectileDebug(const f32_t fTimeDelta)
{
	if (nullptr == m_pBodyModel || nullptr == m_pTransformCom || m_EffectCueDocument.Projectiles.empty())
	{
		m_DebugProjectiles.clear();
		return;
	}

	const uint32_t iAnimation = m_pBodyModel->Get_CurrentAnimIndex();
	const char_t* pClipName = m_pBodyModel->Get_AnimationName(iAnimation);
	f32_t fPosition = 0.f;
	f32_t fDuration = 0.f;
	const f32_t fTicksPerSecond = m_pBodyModel->Get_AnimationTickPerSecond(iAnimation);

	if (nullptr != pClipName && fTicksPerSecond > 0.f &&
		m_pBodyModel->Get_AnimationProgress(iAnimation, fPosition, fDuration))
	{
		const f32_t fNowMs = fPosition * 1000.f / fTicksPerSecond;

		/* 클립 시각이 큐의 시작점을 지날 때 생성한다. 클립을 바꾸거나 시각을 뒤로
		이동하면 발화 없이 비교 시작점을 다시 기록한다. */
		const bool_t bSameClip = m_strDebugProjectileClip == pClipName;
		const f32_t fPreviousMs = bSameClip ? m_fDebugProjectileClipMs : -1.f;

		if (bSameClip && fNowMs > fPreviousMs)
		{
			const matrix_t WorldRoot = XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr());
			const vector_t vPosition = WorldRoot.r[3];
			const vector_t vLook = XMVector3Normalize(XMVectorSetY(WorldRoot.r[2], 0.f));

			for (size_t iCue = 0; iCue < m_EffectCueDocument.Projectiles.size(); ++iCue)
			{
				const ANIMATION_PROJECTILE_CUE& Cue = m_EffectCueDocument.Projectiles[iCue];
				const f32_t fStartMs = static_cast<f32_t>(Cue.iStartMs);

				// 판단 1. 이번 순회가 찾는 이름은 pClipName다. Cue.strClipName가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (Cue.strClipName != pClipName || fPreviousMs >= fStartMs || fNowMs < fStartMs)
				{
					continue;
				}

				DEBUG_PROJECTILE_WIRE Wire{};
				Wire.iCue = iCue;
				Wire.fDirectionX = XMVectorGetX(vLook);
				Wire.fDirectionZ = XMVectorGetZ(vLook);
				Wire.fX = XMVectorGetX(vPosition);
				Wire.fY = XMVectorGetY(vPosition);
				Wire.fZ = XMVectorGetZ(vPosition);
				Wire.fRemainingSeconds = static_cast<f32_t>(Cue.iLifeMs) * 0.001f;

				if (1u == Cue.iOrigin && 1u == Cue.iKind)
				{
					/* 서버는 AIM 영역을 실제 조준 지점에 배치한다. 여기서는
					조준점이 없으므로 클라이언트 디버그 표시를 사거리 끝에 둔다. */
					Wire.fX += Wire.fDirectionX * Cue.fMaxDistance;
					Wire.fZ += Wire.fDirectionZ * Cue.fMaxDistance;
				}
				else
				{
					const f32_t fRightX = Wire.fDirectionZ;
					const f32_t fRightZ = -Wire.fDirectionX;
					Wire.fX += Wire.fDirectionX * Cue.fOffsetForward + fRightX * Cue.fOffsetRight;
					Wire.fZ += Wire.fDirectionZ * Cue.fOffsetForward + fRightZ * Cue.fOffsetRight;
				}

				if (1u == Cue.iKind)
				{
					Wire.fRemainingDistance = 0.f;
				}
				else
				{
					Wire.fRemainingDistance = Cue.fMaxDistance > 0.f ? Cue.fMaxDistance : -1.f;
				}

				m_DebugProjectiles.push_back(Wire);
			}
		}

		m_strDebugProjectileClip = pClipName;
		m_fDebugProjectileClipMs = fNowMs;
	}

	for (size_t i = 0; i < m_DebugProjectiles.size();)
	{
		DEBUG_PROJECTILE_WIRE& Wire = m_DebugProjectiles[i];
		const ANIMATION_PROJECTILE_CUE& Cue = m_EffectCueDocument.Projectiles[Wire.iCue];
		Wire.fRemainingSeconds -= fTimeDelta;

		if (Cue.fSpeed > 0.f)
		{
			f32_t fStep = Cue.fSpeed * fTimeDelta;

			if (Wire.fRemainingDistance >= 0.f)
			{
				fStep = (min)(fStep, Wire.fRemainingDistance);
				Wire.fRemainingDistance -= fStep;
			}

			Wire.fX += Wire.fDirectionX * fStep;
			Wire.fZ += Wire.fDirectionZ * fStep;
		}

		const bool_t bExpired = Wire.fRemainingSeconds <= 0.f || (Cue.fSpeed > 0.f && 0.f == Wire.fRemainingDistance);

		if (bExpired)
		{
			m_DebugProjectiles.erase(m_DebugProjectiles.begin() + i);
		}
		else
		{
			++i;
		}
	}
}

bool_t CCharacter::Try_Get_CurrentFallbackHitRange(f32_t& fOutRangeMeters) const
{
	fOutRangeMeters = 0.f;

	// 판단 1. m_pChain의 멤버 stages에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (LostArk::Shared::PLAYER_ACTION_STATE::SKILL != m_eNetworkAction || nullptr == m_pChain || m_iChainStage < 0 ||
		static_cast<size_t>(m_iChainStage) >= m_pChain->stages.size())
	{
		return false;
	}

	const PLAYER_SKILL_DEFINITION* pSkill = CPlayerSkillCatalog::Find_ById(m_iCurrentEffectSkillId);

	// 판단 2. pSkill->fMaximumRange가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == pSkill || 0u == pSkill->iDamageRatePercent || !isfinite(pSkill->fMaximumRange) ||
		pSkill->fMaximumRange <= 0.f)
	{
		return false;
	}

	/* HOLD 준비·유지와 COUNTER 방어 단계는 스킬 피해
	   프로필을 갖지만 서버에서 피해를 주지 않는다. 저작 히트 영역이나
	   대체 사거리 판정은 마지막 단계 또는 반격 단계에만 적용한다. */
	if ((LostArk::Shared::PLAYER_SKILL_KIND::HOLD == pSkill->eSkillKind && m_iChainStage != 2) ||
		(LostArk::Shared::PLAYER_SKILL_KIND::COUNTER == pSkill->eSkillKind && m_iChainStage != 1))
	{
		return false;
	}

	const CLIP_STAGE& Stage = m_pChain->stages[m_iChainStage];

	for (const CLIP_STEP& Step : Stage.clips)
	{
		for (const auto& hit : m_EffectCueDocument.Hits)
		{
			if (hit.Shape.iAreaType > 0 && hit.strClipName == Step.clip)
			{
				return false;
			}
		}

		for (const auto& projectile : m_EffectCueDocument.Projectiles)
		{
			if (!projectile.Shapes.empty() && projectile.strClipName == Step.clip)
			{
				return false;
			}
		}
	}

	fOutRangeMeters = pSkill->fMaximumRange;

	return true;
}
#endif

NS_END
