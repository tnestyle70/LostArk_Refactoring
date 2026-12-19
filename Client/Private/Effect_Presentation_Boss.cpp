#include "Effect_Presentation_Internal.h"

// 보스의 동작 변경, 미리보기, 퇴장에 따라 해당 소유자의 효과만 정리한다.

NS_BEGIN(Client)

using namespace EffectPresentationPrivate;

// 호출 위치 · CValtan::Apply_LocalPatternPresentationSample(Valtan.cpp)
// Result에 iPendingStopped 값을 모아 결과로 반환한다.
EFFECT_BOSS_ACTION_STOP_RESULT CEffectPresentationService::Stop_BossAction(
	const shared_ptr<CValtan>& pOwner, const uint32_t iActionStartTick, const bool_t bStopPreservedTails)
{
	EFFECT_BOSS_ACTION_STOP_RESULT Result;

	if (nullptr == pOwner || 0u == iActionStartTick)
	{
		return Result;
	}

	const size_t iPendingBefore = m_PendingEffectSpawns.size();

	m_PendingEffectSpawns.erase(
		std::remove_if(
			m_PendingEffectSpawns.begin(),
			m_PendingEffectSpawns.end(),
			[&pOwner, iActionStartTick, bStopPreservedTails](const PENDING_EFFECT_SPAWN& Pending)
			{
				return 0u == Pending.Desc.iWorldRootHandle && Pending.Desc.pBossOwner.lock() == pOwner &&
					   Pending.Desc.iActionStartTick == iActionStartTick &&
					   (bStopPreservedTails || !Pending.Desc.bPreserveBossActionTail);
			}),
		m_PendingEffectSpawns.end());
	Result.iPendingStopped = static_cast<uint64_t>(iPendingBefore - m_PendingEffectSpawns.size());

	for (size_t iEffect = m_ActiveEffects.size(); iEffect-- > 0u;)
	{
		const ACTIVE_EFFECT& Effect = m_ActiveEffects[iEffect];

		if (0u != Effect.iWorldRootHandle || Effect.pBossOwner.lock() != pOwner ||
			Effect.iActionStartTick != iActionStartTick)
		{
			continue;
		}

		// 판단 1. 행동을 중단하더라도 별도 지속을 허용한 꼬리 효과는 보존할 수 있다. 요청한 보스 행동의 시작 틱과 수명 정책을 모두 맞춘 항목만 제거한다.
		if ((!bStopPreservedTails && Effect.bPreserveBossActionTail) ||
			!Should_StopBossActionActiveEffect(Effect.eStopPolicy))
		{
			++Result.iActiveRetainedNatural;
			continue;
		}

		Remove_At(iEffect);
		++Result.iActiveStopped;
	}

	return Result;
}

// 호출 위치 · CValtan::Apply_LocalPatternPresentationSample(Valtan.cpp)
// SampleClock에 Desc.fPlaybackRate, Desc.fLocalBossPreviewClockOffsetSeconds를 인자로 전달한다.
void CEffectPresentationService::Sample_LocalBossPreview(
	const shared_ptr<CValtan>& pOwner, const f32_t fTimelineSeconds, const bool_t bRebuildEffectHistory)
{
	if (!pOwner || !pOwner->Is_LocalPatternAuthoringPreview() || !std::isfinite(fTimelineSeconds) ||
		fTimelineSeconds < 0.f)
	{
		return;
	}

	const auto SampleClock = [fTimelineSeconds](const f32_t rate, const f64_t offset)
	{
		return static_cast<f32_t>((std::max)(0.0, static_cast<f64_t>(fTimelineSeconds) * rate + offset));
	};

	for (PENDING_EFFECT_SPAWN& Pending : m_PendingEffectSpawns)
	{
		EFFECT_SPAWN_DESC& Desc = Pending.Desc;

		if (!Desc.bExternallySampled || Desc.bLevelOwned || Desc.pBossOwner.lock() != pOwner)
		{
			continue;
		}

		const f32_t sample = SampleClock(Desc.fPlaybackRate, Desc.fLocalBossPreviewClockOffsetSeconds);

		if (std::isfinite(sample))
		{
			Desc.fInitialSampleTimeSeconds = sample;
		}
	}

	for (ACTIVE_EFFECT& Effect : m_ActiveEffects)
	{
		if (!Effect.bExternallySampled || Effect.bLevelOwned || Effect.pBossOwner.lock() != pOwner)
		{
			continue;
		}

		const f32_t sample = SampleClock(Effect.fPlaybackRate, Effect.fLocalBossPreviewClockOffsetSeconds);

		// 판단 1. sample가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(sample) || (!bRebuildEffectHistory && sample == Effect.fElapsedCueTimeSeconds &&
									   !Effect.bLocalBossPreviewSamplePending))
		{
			continue;
		}

		Effect.fPendingInitialSampleTimeSeconds = sample;

		// Stage-end reconstruction is an absolute seek, not one real-time frame.
		// Retain the normal incremental path for forward playback and pause/resume.
		if (bRebuildEffectHistory)
		{
			Effect.bPendingInitialSeek = true;
		}

		Effect.bLocalBossPreviewSamplePending = true;
	}
}

// Retained의 내용을 m_PendingEffectSpawns로 이동해 보관한다. Remove_At에 iEffect를 전달해 지정한 항목을 제거한다.
void CEffectPresentationService::Commit_LocalBossPreviewSpawns(const shared_ptr<CValtan>& pOwner)
{
	if (!pOwner || !pOwner->Is_LocalPatternAuthoringPreview())
	{
		return;
	}

	// Sequencer samples occur after the normal pending-spawn phase. Leaving a
	// replacement queued until the next frame means Update_Late sees no object,
	// then the next mouse sample removes it before it ever reaches rendering.
	vector<PENDING_EFFECT_SPAWN> Selected;
	vector<PENDING_EFFECT_SPAWN> Retained;

	// 판단 1. Selected에 넣을 값은 m_PendingEffectSpawns의 각 항목에서 가져온다.
	for (auto& Pending : m_PendingEffectSpawns)
	{
		if (Pending.Desc.bExternallySampled && !Pending.Desc.bLevelOwned && Pending.Desc.pBossOwner.lock() == pOwner)
		{
			Selected.push_back(std::move(Pending));
		}
		else
		{
			Retained.push_back(std::move(Pending));
		}
	}

	m_PendingEffectSpawns = std::move(Retained);

	const uint32_t iCurrentLevel = CGameInstance::Get().Get_CurrentLevelID();

	for (const auto& Request : Selected)
	{
		// 판단 2. 이번 순회의 인덱스 기준은 iCurrentLevel이다. Request.iLevelIndex 값이 다르면 이 항목을 건너뛴다.
		if (Request.iLevelIndex != iCurrentLevel ||
			(Request.Desc.PendingAdmission && Request.Desc.PendingAdmission->expired()))
		{
			continue;
		}

		string Status;

		if (!Spawn_Immediate(Request.Desc, Status))
		{
			OutputDebugStringA(("Local boss preview Effect spawn failed: " + Status + "\n").c_str());
		}
	}

	// The sampled boss pose is already final. Resolve only this owner's roots
	// before consuming its clock, leaving Product actors and other tools alone.
	Synchronize_FollowAnchors(pOwner);

	for (size_t iEffect = m_ActiveEffects.size(); iEffect-- > 0u;)
	{
		ACTIVE_EFFECT& Effect = m_ActiveEffects[iEffect];

		if (!Effect.bExternallySampled || Effect.bLevelOwned || Effect.pBossOwner.lock() != pOwner)
		{
			continue;
		}

		if (!Effect.pObject || Effect.iLevelIndex != iCurrentLevel || Effect.bFollowAnchorMissing)
		{
			Remove_At(iEffect);
			continue;
		}

		if (Effect.bPendingInitialSeek || Effect.bLocalBossPreviewSamplePending)
		{
			const f32_t fSample = Effect.fPendingInitialSampleTimeSeconds;

			if (Effect.bPendingInitialSeek || fSample < Effect.fElapsedCueTimeSeconds)
			{
				Effect.pObject->Set_SampleTime(fSample);
			}
			else
			{
				Effect.pObject->Advance_Preview(fSample - Effect.fElapsedCueTimeSeconds);
			}

			Effect.fElapsedCueTimeSeconds = fSample;
			Effect.bPendingInitialSeek = false;
			Effect.bLocalBossPreviewSamplePending = false;
		}

		const bool_t bCueEnded =
			Effect.eStopPolicy == EFFECT_STOP_POLICY::CUE_END &&
			(Effect.bExternallySampled && Effect.bPendingInitialSeek ? Effect.fPendingInitialSampleTimeSeconds
																	 : Effect.fElapsedCueTimeSeconds) *
					1000.f >=
				Effect.iCueDurationMs;

		if (bCueEnded || Effect.pObject->Is_Finished() || Effect.pObject->Is_RenderFailureIsolated())
		{
			Remove_At(iEffect);
		}
	}
}

// 호출 위치 · CValtan::Set_CinematicPresentationSuppressed(Valtan.cpp)
// m_PendingEffectSpawns에서 제거 조건을 만족한 항목을 골라 컨테이너 끝까지 정리한다.
void CEffectPresentationService::Set_BossCinematicSuppressed(const shared_ptr<CValtan>& pOwner, const bool_t suppressed)
{
	if (!pOwner || pOwner->Is_LocalPatternAuthoringPreview())
	{
		return;
	}

	// Only an authored finite tail may cross the cinematic. Normal action cues
	// still stop, so the source cinematic never duplicates the boss-body effects.
	const auto RetainTail = [](const auto& effect)
	{
		return !effect.bExternallySampled && !effect.bLevelOwned && effect.bPreserveBossActionTail &&
			   effect.eStopPolicy == EFFECT_STOP_POLICY::CUE_END && effect.iCueDurationMs != 0u;
	};

	m_PendingEffectSpawns.erase(
		std::remove_if(
			m_PendingEffectSpawns.begin(),
			m_PendingEffectSpawns.end(),
			[&](PENDING_EFFECT_SPAWN& pending)
			{
				if (pending.Desc.pBossOwner.lock() != pOwner || Is_CinematicIndependentMapTail(pending.Desc))
				{
					return false;
				}

				if (!RetainTail(pending.Desc))
				{
					return suppressed;
				}

				pending.bInspectionVisible = !suppressed;
				return false;
			}),
		m_PendingEffectSpawns.end());

	for (size_t index = m_ActiveEffects.size(); index-- > 0u;)
	{
		ACTIVE_EFFECT& effect = m_ActiveEffects[index];

		if (effect.pBossOwner.lock() != pOwner || Is_CinematicIndependentMapTail(effect))
		{
			continue;
		}

		// 판단 1. 보스 시네마틱 경계를 넘을 수 있는 것은 원본이 잔여 수명을 지정한 꼬리 효과다. 일반 행동 큐는 연출 억제가 시작될 때 끝내고 대상 보스와 무관한 효과는 유지한다.
		if (!RetainTail(effect))
		{
			if (suppressed)
			{
				Remove_At(index);
			}

			continue;
		}

		effect.bInspectionVisible = !suppressed;

		if (effect.pObject)
		{
			effect.pObject->Set_InspectionVisible(!suppressed);
		}
	}
}

// 호출 위치 · CValtan::Set_CinematicPresentationSuppressed(Valtan.cpp)
void CEffectPresentationService::Set_LocalBossPreviewCinematicSuppressed(
	const shared_ptr<CValtan>& pOwner, const bool_t suppressed)
{
	// 판단 1. 로컬 패턴 저작 미리보기의 보스에 속한 외부 샘플 이펙트만 골라 시네마틱 억제 상태를 맞춘다. 레벨 소유·독립 연출은 건드리지 않는다.
	if (!pOwner || !pOwner->Is_LocalPatternAuthoringPreview())
	{
		return;
	}

	for (ACTIVE_EFFECT& Effect : m_ActiveEffects)
	{
		if (!Effect.bExternallySampled || Effect.bLevelOwned || Effect.pBossOwner.lock() != pOwner || !Effect.pObject ||
			Is_CinematicIndependentMapTail(Effect))
		{
			continue;
		}

		Effect.bInspectionVisible = !suppressed;
		Effect.pObject->Set_InspectionVisible(!suppressed);
	}
}

// pOwner가 null인 경우 이 단계에서 반환한다. Remove_At에 iEffect를 전달해 지정한 항목을 제거한다.
void CEffectPresentationService::Stop_BossOwner(const shared_ptr<CValtan>& pOwner)
{
	if (nullptr == pOwner)
	{
		return;
	}

	m_PendingEffectSpawns.erase(
		std::remove_if(
			m_PendingEffectSpawns.begin(),
			m_PendingEffectSpawns.end(),
			[&pOwner](const PENDING_EFFECT_SPAWN& Pending)
			{
				return Pending.Desc.pBossOwner.lock() == pOwner;
			}),
		m_PendingEffectSpawns.end());

	for (size_t iEffect = m_ActiveEffects.size(); iEffect-- > 0u;)
	{
		if (m_ActiveEffects[iEffect].pBossOwner.lock() == pOwner)
		{
			Remove_At(iEffect);
		}
	}
}

NS_END
