#include "Effect_Presentation_Internal.h"

// 재생 주체의 수명과 마지막 위치를 확인하고 외부 변환 이력을 기록한다.
NS_BEGIN(EffectPresentationPrivate)

f32_t Commit_AmbientVisualDeltaSeconds(const f32_t rawDeltaSeconds)
{
	// 판단 1. rawDeltaSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(rawDeltaSeconds) || rawDeltaSeconds <= 0.f)
	{
		return 0.f;
	}

	// This local visual clock deliberately slows during a stall. Keeping the
	// existing fixed steps preserves particle age, source bursts and RNG order
	// without replaying discarded wall time on subsequent rendered frames.
	return (std::min)(rawDeltaSeconds, 0.1f);
}

// 대표 호출 위치 · CEffectPresentationService::Update
// 입력 phase를 Client::Write_EffectFailureDiagnostic에 전달한다.
void Record_ActiveEffectRuntimeFailure(ACTIVE_EFFECT& Effect, const char* phase, const string_view reason) noexcept
{
	// Normal level teardown and scheduled lifetime retirement are not faults.
	// 판단 1. 이미 기록했거나 대체된 실패는 다시 남기지 않는다. 진단 문자열을 만들다 실패해도 효과의 표시와 재시도 상태를 바꾸지 않는다.
	if (Effect.bRuntimeFailureDiagnosticRecorded || Effect.bSupersededRecoveryCue ||
		Effect.iLevelIndex != CGameInstance::Get().Get_CurrentLevelID() ||
		(Client::EFFECT_STOP_POLICY::CUE_END == Effect.eStopPolicy &&
		 (Effect.bExternallySampled && Effect.bPendingInitialSeek ? Effect.fPendingInitialSampleTimeSeconds
																  : Effect.fElapsedCueTimeSeconds) *
				 1000.f >=
			 Effect.iCueDurationMs) ||
		(!Effect.bExternallySampled && Effect.pObject && Effect.pObject->Is_Finished()))
	{
		return;
	}

	Effect.bRuntimeFailureDiagnosticRecorded = true;

	try
	{
		Client::Write_EffectFailureDiagnostic(
			phase,
			"asset=" + Effect.strEffectAssetId + " occurrence=" + Effect.strOccurrenceId + " world_root=" +
				std::to_string(Effect.iWorldRootHandle) + " level=" + std::to_string(Effect.iLevelIndex) +
				" elapsed_s=" + std::to_string(Effect.fElapsedCueTimeSeconds) +
				" pending_s=" + std::to_string(Effect.fPendingInitialSampleTimeSeconds) +
				" anchor=" + Effect.strAnchorSlotId + " action_start_tick=" + std::to_string(Effect.iActionStartTick) +
				" cue_start_ms=" + std::to_string(Effect.iCueStartMs) + " reason=" + string(reason));
	}
	catch (...)
	{
	} // Diagnostics never change visibility, history or retirement.
}

// Service Update는 이미 시작한 외부 시계를 작은 검증 단위로 따라간다.
// 캡처·즉시 제출은 기본 exact 경로를 쓰며, 첫 표본·되감기·저작 변경은 기존 seek를 유지한다.
// 대표 호출 위치 · CEffectPresentationService::Replace_WorldRootPreviews
bool_t Commit_ExternalTransformHistorySample(
	ACTIVE_EFFECT& Effect, string& strOutError, const bool_t bBoundedForwardCatchUp)
{
	if (Effect.ExternalPresentationParameters && !Effect.ExternalPresentationRoot)
	{
		strOutError = "Final particle parameters require a presentation root.";
		return false;
	}

	// 판단 1. 마지막 표시 입력도 이력 변경 전에 검증한다. 실패한 transaction은 기존 표본을 보존한다.
	if (Effect.ExternalPresentationParameters &&
		!Effect.pObject->Validate_ParticleParameters(*Effect.ExternalPresentationParameters, strOutError))
	{
		return false;
	}

	const f32_t fTarget =
		std::clamp(Effect.fPendingInitialSampleTimeSeconds, 0.f, Effect.pObject->Get_PreviewDurationSeconds());
	const f64_t fClock = Effect.pObject->Get_PreviewFixedStepClockSeconds();
	const f64_t fDelta = static_cast<f64_t>(fTarget) - fClock;

	// 긴 실시간 frame은 scrub이 아니다. 한 번에 0.5초만 진행해 Playback의 60-step
	// 사전 검증 한도를 지키고, 나머지는 다음 Update에 남겨 누적 age 전체 재계산을 막는다.
	constexpr f64_t MAX_FORWARD_SECONDS = 0.5;
	const bool_t bSeek = !Effect.bExternalHistorySampled || !std::isfinite(fClock) || fDelta < -0.000001 ||
						 (!bBoundedForwardCatchUp && fDelta > MAX_FORWARD_SECONDS);
	const f64_t fForward = (std::max)(0.0, fDelta);
	const bool_t bCommitted =
		bSeek
			? Effect.pObject->Set_SampleTimeWithTransformHistory(fTarget, Effect.ExternalTransformProvider, strOutError)
			: Effect.pObject->Advance_PreviewWithTransformHistory(
				  static_cast<f32_t>(bBoundedForwardCatchUp ? (std::min)(fForward, MAX_FORWARD_SECONDS) : fForward),
				  Effect.ExternalTransformProvider,
				  strOutError);

	if (!bCommitted)
	{
		return false;
	}

	const f64_t fCommittedClock = Effect.pObject->Get_PreviewFixedStepClockSeconds();
	const bool_t bPending = bBoundedForwardCatchUp && static_cast<f64_t>(fTarget) - fCommittedClock > 0.000001;

	// 판단 2. 미도달 표본을 목표 시각과 같다고 기록하거나 목표 시각의 표시 입력과 섞지 않는다.
	// 같은 target을 유지해도 pending이 남아 다음 Update에서 계속 진행한다.
	if (!bPending)
	{
		if (Effect.ExternalPresentationParameters)
		{
			if (!Effect.pObject->Set_PresentationSample(
					*Effect.ExternalPresentationRoot,
					*Effect.ExternalPresentationParameters,
					strOutError))
			{
				return false;
			}
		}
		else if (Effect.ExternalPresentationRoot)
		{
			Effect.pObject->Set_RootWorld(*Effect.ExternalPresentationRoot);
		}

		if (!Effect.pObject->Set_PresentationPostTransform(
				Effect.ExternalPresentationPostTransform ? &*Effect.ExternalPresentationPostTransform : nullptr,
				strOutError))
		{
			return false;
		}
	}

	Effect.bExternalHistorySampled = true;
	Effect.fElapsedCueTimeSeconds = static_cast<f32_t>(fCommittedClock);
	Effect.bPendingInitialSeek = bPending;

	return true;
}

// 대표 호출 위치 · CEffectPresentationService::Spawn (반환값을 Owner에 저장)
// 생성 설명의 캐릭터·보스·앵커 약한 참조를 잠가 사용할 표현 소유자 묶음을 만든다.
EFFECT_OWNER_VIEW Resolve_Owner(const Client::EFFECT_SPAWN_DESC& Desc)
{
	return {
		Desc.pOwner.lock(),
		Desc.pBossOwner.lock(),
		Desc.bLevelOwned ? Desc.iLevelOwnerIndex : ETOUI(Client::LEVEL::END),
		Desc.bVehicleModelAnchors,
		Desc.pActorAnchorOwner.lock()};
}

// 대표 호출 위치 · CEffectPresentationService::Update (반환값을 Owner에 저장)
// 활성 이펙트에 기록한 소유자 약한 참조들을 잠가 현재 살아 있는 표현 대상을 얻는다.
EFFECT_OWNER_VIEW Resolve_Owner(const ACTIVE_EFFECT& Effect)
{
	return {
		Effect.pOwner.lock(),
		Effect.pBossOwner.lock(),
		Effect.bLevelOwned ? Effect.iLevelIndex : ETOUI(Client::LEVEL::END),
		Effect.bVehicleModelAnchors,
		Effect.pActorAnchorOwner.lock()};
}

// 대표 호출 위치 · EFFECT_SPAWN_FAILURE_DIAGNOSTIC::~EFFECT_SPAWN_FAILURE_DIAGNOSTIC
// pCharacter, pBoss, iLevelIndex 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
bool_t Same_Owner(const EFFECT_OWNER_VIEW& Left, const EFFECT_OWNER_VIEW& Right)
{
	return Left.pCharacter == Right.pCharacter && Left.pBoss == Right.pBoss && Left.iLevelIndex == Right.iLevelIndex;
}

NS_END
