#include "../../Build/Tool_Defines.h"
#include <Windows.h>
#include <ObjIdl.h>
#include "ActionPresentationTimeline.h"
#include "CameraShakeService.h"
#include "EncounterPatternReference.h"
#include "MonsterPresentationContract.h"
#include "ValtanCinematicCameraController.h"
#include "ValtanCinematicCameraDocument.h"

using Client::ACTION_PRESENTATION_CLIP_TIMING;
using Client::ACTION_PRESENTATION_CUE_PREVIEW_SAMPLE;
using Client::ACTION_PRESENTATION_CUE_PREVIEW_TIMING;
using Client::ACTION_PRESENTATION_SAMPLE;
using Client::CActionPresentationTimeline;

NS_BEGIN(ValtanPresentationTestsDetail)
constexpr float EPSILON = 0.00001f;

// 대표 호출 위치 · EqualCameraCue (Left에 Left.fShakeAmplitude 전달)
// 호출자에게 돌려주는 결과는 std::fabs(Left - Right) <= EPSILON이다.
static bool NearlyEqual(const float Left, const float Right)
{
	return std::fabs(Left - Right) <= EPSILON;
}
static bool NearlyEqualPosition(const float3_t& Left, const float3_t& Right);

// 대표 호출 위치 · VerifyProductPreviewClock (Condition에 Sample.bVisible 전달)
// 호출자가 준 조건을 평가해 실패 시 진단을 출력하고 결과를 반환한다.
static bool Require(const bool Condition, const char* pMessage)
{
	if (Condition)
	{
		return true;
	}

	cerr << "ValtanPresentationContracts: " << pMessage << '\n';

	return false;
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 검사 조건 중 !NewBoss.Is_Complete()가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool VerifyFiniteDeathPresentationClock()
{
	Client::CDeathPresentationClock Clock;
	Clock.Advance(5.f);

	if (!Require(!Clock.Has_Started() && !Clock.Is_Complete(), "an unstarted death presentation acquired a lifetime") ||
		!Require(Clock.Start(true, 2.f), "a finite death clip did not start"))
	{
		return false;
	}

	Clock.Advance(0.5f);

	// 판단 1. 이미 사망 연출이 진행된 뒤 같은 DEAD 스냅숏이나 소멸 통지가 와도 시계가 다시 시작되지 않아야 유한한 연출이 끝날 수 있다.
	if (!Require(
			!Clock.Is_Complete() && !Clock.Start(true, 200.f),
			"a duplicate DEAD snapshot/despawn restarted the death clip"))
	{
		return false;
	}

	Clock.Advance(1.5f);

	if (!Require(
			Clock.Is_Complete() && !Clock.Start(true, 2.f),
			"a completed death clip did not retire or was resurrected"))
	{
		return false;
	}

	Client::CDeathPresentationClock Missing;

	if (!Require(
			Missing.Start(false, 2.f) && Missing.Is_Complete(),
			"a missing/failed model clip kept a death presentation alive"))
	{
		return false;
	}

	for (const float Duration : {0.f, -1.f, (numeric_limits<float>::infinity)(), (numeric_limits<float>::quiet_NaN)()})
	{
		Client::CDeathPresentationClock Invalid;

		if (!Require(
				Invalid.Start(true, Duration) && Invalid.Is_Complete(),
				"an invalid clip duration retained an unbounded death presentation"))
		{
			return false;
		}
	}

	for (const float Delta : {-1.f, (numeric_limits<float>::infinity)(), (numeric_limits<float>::quiet_NaN)()})
	{
		Client::CDeathPresentationClock InvalidDelta;
		InvalidDelta.Start(true, 2.f);
		InvalidDelta.Advance(Delta);

		if (!Require(InvalidDelta.Is_Complete(), "an invalid presentation tick left a death tail stuck"))
		{
			return false;
		}
	}

	Client::CDeathPresentationClock LargeDelta;
	LargeDelta.Start(true, (numeric_limits<float>::max)());
	LargeDelta.Advance((numeric_limits<float>::max)());

	if (!Require(LargeDelta.Is_Complete(), "a large finite update overflowed the bounded death clock"))
	{
		return false;
	}

	Client::CDeathPresentationClock NewBoss;
	NewBoss.Start(true, 2.f);

	return Require(!NewBoss.Is_Complete(), "a newly spawned boss inherited the previous death lifetime");
}

// 음수 주파수의 부호가 진폭으로 옮겨져도 같은 시각의 원래 파형은 유지되어야 한다.
static bool VerifySignedShakeFrequency()
{
	using Client::CAMERA_SHAKE_SAMPLE;
	using Client::CAMERA_SHAKE_SPEC;
	using Client::CCameraShakeService;

	CAMERA_SHAKE_SPEC Spec;
	CAMERA_SHAKE_SAMPLE Sample;
	string Status;
	constexpr float Elapsed = 0.025f;

	if (!Require(
			CCameraShakeService::Parse_PayloadSpec(
				"dur=0.5;in=0;out=0.2;x=5,-60;y=5,60;z=8,70;fov=-20,1",
				Spec,
				Status),
			"negative forward frequency did not parse") ||
		!Require(
			NearlyEqual(Spec.Forward.fAmplitude, -5.f) && NearlyEqual(Spec.Forward.fFrequency, 60.f) &&
				NearlyEqual(Spec.Right.fAmplitude, 5.f) && NearlyEqual(Spec.Right.fFrequency, 60.f) &&
				CCameraShakeService::Evaluate(Spec, Elapsed, Sample) &&
				NearlyEqual(Sample.fForward, 5.f * std::sin(-60.f * Elapsed)) &&
				NearlyEqual(Sample.fRight, -Sample.fForward),
			"signed forward frequency changed the wave or the adjacent axis"))
	{
		return false;
	}

	// GuardianKnight의 ddk_sk_deepimpact_03에서 250ms에 시작하는 실제 FOV 입력이다.
	return Require(
		CCameraShakeService::Parse_PayloadSpec("dur=0.8;in=0;out=0.5;x=7,55;y=7,55;z=14,55;fov=5,-1", Spec, Status) &&
			NearlyEqual(Spec.Fov.fAmplitude, -5.f) && NearlyEqual(Spec.Fov.fFrequency, 1.f) &&
			CCameraShakeService::Evaluate(Spec, Elapsed, Sample) &&
			NearlyEqual(Sample.fFovDeltaDegrees, 5.f * std::sin(-Elapsed)),
		"signed authored FOV frequency changed its waveform");
}

// 파싱 실패 때는 같은 수치가 유지되어야 한다. 구조체의 정렬용 바이트는 비교하지 않는다.
static bool EqualShakeSpec(const Client::CAMERA_SHAKE_SPEC& Left, const Client::CAMERA_SHAKE_SPEC& Right)
{
	const auto EqualAxis = [](const Client::CAMERA_SHAKE_OSCILLATOR& A, const Client::CAMERA_SHAKE_OSCILLATOR& B)
	{
		return A.fAmplitude == B.fAmplitude && A.fFrequency == B.fFrequency;
	};

	return Left.fDurationSeconds == Right.fDurationSeconds && Left.fStopAfterSeconds == Right.fStopAfterSeconds &&
		   Left.fBlendInSeconds == Right.fBlendInSeconds && Left.fBlendOutSeconds == Right.fBlendOutSeconds &&
		   EqualAxis(Left.Forward, Right.Forward) && EqualAxis(Left.Right, Right.Right) &&
		   EqualAxis(Left.Up, Right.Up) && EqualAxis(Left.Fov, Right.Fov);
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 검사 조건 중 !CCameraShakeService::Parse_PayloadSpec( pPayload, Parsed, Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool VerifyCameraShakeSpec()
{
	using Client::CAMERA_SHAKE_SAMPLE;
	using Client::CAMERA_SHAKE_SPEC;
	using Client::CCameraShakeService;

	CAMERA_SHAKE_SPEC Spec;
	string Status;

	// 판단 1. 문자열을 실제 흔들림 명세로 파싱한 뒤 지속시간 0.5초와 페이드 인/아웃 0·0.2초를 확인한다.
	//   순서대로 전방·상방·FOV의 진폭과 주파수를 대조한다. 파싱부터 실패하면 필드를 읽지 않고, 값이 다르면 이미 읽은 명세를 기준으로 실패를 기록한다.
	if (!Require(
			CCameraShakeService::Parse_PayloadSpec("dur=0.5;in=0;out=0.2;x=5,60;y=5,60;z=8,70;fov=-20,1", Spec, Status),
			"authored SHAKE payload did not parse") ||
		!Require(
			NearlyEqual(Spec.fDurationSeconds, 0.5f) && NearlyEqual(Spec.fBlendInSeconds, 0.f) &&
				NearlyEqual(Spec.fBlendOutSeconds, 0.2f) && NearlyEqual(Spec.Forward.fAmplitude, 5.f) &&
				NearlyEqual(Spec.Forward.fFrequency, 60.f) && NearlyEqual(Spec.Up.fAmplitude, 8.f) &&
				NearlyEqual(Spec.Up.fFrequency, 70.f) && NearlyEqual(Spec.Fov.fAmplitude, -20.f) &&
				NearlyEqual(Spec.Fov.fFrequency, 1.f),
			"SHAKE payload fields changed"))
	{
		return false;
	}

	// 실패 입력과 다른 초기값을 넣어 일부 필드만 덮어쓴 경우에도 검출한다.
	CAMERA_SHAKE_SPEC Untouched;

	if (!Require(
			CCameraShakeService::Parse_PayloadSpec(
				"dur=0.8;stop=0.7;in=0.1;out=0.3;x=1,10;y=2,20;z=3,30;fov=4,40",
				Untouched,
				Status),
			"SHAKE preservation baseline did not parse"))
	{
		return false;
	}

	const char* const InvalidPayloads[] = {
		"",
		"dur=0.5;in=0;out=0.2;x=5,60;y=5,60;z=8,70",
		"dur=0.5;in=0;out=0.2;x=5,60;y=5,60;z=8,70;fov=-20,1;fov=0,0",
		"dur=0;in=0;out=0.2;x=5,60;y=5,60;z=8,70;fov=-20,1",
		"dur=0.5;in=0;out=0.2;x=5;y=5,60;z=8,70;fov=-20,1",
		"dur=0.5;in=0;out=0.2;x=5,-inf;y=5,60;z=8,70;fov=-20,1",
		"dur=0.5;in=0;out=0.2;x=5,nan;y=5,60;z=8,70;fov=-20,1",
		"dur=0.5;in=0;out=0.2;x=5,60,70;y=5,60;z=8,70;fov=-20,1",
		"dur=0.5;in=0;out=0.2;x=5,60;y=5,60;z=8,70;fov=-20,1;rot=1,1",
		"dur=abc;in=0;out=0.2;x=5,60;y=5,60;z=8,70;fov=-20,1",
	};

	// 판단 2. 잘못된 카메라 흔들림 문자열을 하나씩 기존 설정에 읽힌다. 거절 여부와 함께 파싱 실패가 직전 설정을 보존하는지 확인한다.
	for (const char* pPayload : InvalidPayloads)
	{
		CAMERA_SHAKE_SPEC Parsed = Untouched;
		Status.clear();

		if (!Require(
				!CCameraShakeService::Parse_PayloadSpec(pPayload, Parsed, Status),
				"invalid SHAKE payload was accepted") ||
			!Require(!Status.empty(), "failed SHAKE parse omitted a diagnostic") ||
			!Require(EqualShakeSpec(Parsed, Untouched), "failed SHAKE parse modified the output spec"))
		{
			cerr << "SHAKE input [" << pPayload << "]\n";
			return false;
		}
	}

	CAMERA_SHAKE_SAMPLE Sample;
	const float fQuarterForward = 3.14159265f / (2.f * 60.f);

	// 판단 3. 시작 시각에는 변위 0, 전방 사분 주기에는 전방·오른쪽 진폭 5, 0.4초에는 페이드 아웃 절반의 전방·FOV 파형이어야 한다.
	//   종료 시각 0.5초에는 샘플이 비활성이고 전방 변위도 0, 음수 시간도 거절해야 한다. 같은 Sample이 호출마다 갱신되므로 실패하면 뒤 시각의 평가를 멈춘다.
	if (!Require(
			CCameraShakeService::Evaluate(Spec, 0.f, Sample) && NearlyEqual(Sample.fForward, 0.f) &&
				NearlyEqual(Sample.fFovDeltaDegrees, 0.f),
			"shake at t=0 is not at zero phase") ||
		!Require(
			CCameraShakeService::Evaluate(Spec, fQuarterForward, Sample) && std::fabs(Sample.fForward - 5.f) < 0.001f &&
				fabs(Sample.fRight - 5.f) < 0.001f,
			"forward/right quarter-period amplitude changed") ||
		!Require(
			CCameraShakeService::Evaluate(Spec, 0.4f, Sample) &&
				std::fabs(Sample.fForward - 5.f * std::sin(60.f * 0.4f) * 0.5f) < 0.001f &&
				fabs(Sample.fFovDeltaDegrees - -20.f * std::sin(0.4f) * 0.5f) < 0.001f,
			"blend-out envelope at half fade changed") ||
		!Require(
			!CCameraShakeService::Evaluate(Spec, 0.5f, Sample) && NearlyEqual(Sample.fForward, 0.f),
			"expired shake still produced an offset") ||
		!Require(!CCameraShakeService::Evaluate(Spec, -0.1f, Sample), "negative elapsed time was evaluated"))
	{
		return false;
	}

	CAMERA_SHAKE_SPEC Overlapping;

	if (!Require(
			CCameraShakeService::Parse_PayloadSpec(
				"dur=0.3;in=0.3;out=0.3;x=0,0;y=0,0;z=0,0;fov=10,0.5",
				Overlapping,
				Status),
			"overlapping blend payload did not parse") ||
		!Require(
			CCameraShakeService::Evaluate(Overlapping, 0.15f, Sample) &&
				std::fabs(Sample.fFovDeltaDegrees - 10.f * std::sin(0.5f * 0.15f) * 0.5f * 0.5f) < 0.001f,
			"in+out>dur envelope product changed"))
	{
		return false;
	}

	CCameraShakeService::Clear();
	CAMERA_SHAKE_SAMPLE Summed;

	if (!Require(!CCameraShakeService::Sample(0.016f, Summed), "empty shake service reported activity"))
	{
		return false;
	}

	CCameraShakeService::Trigger(Spec, 0.f);
	CCameraShakeService::Trigger(Spec, fQuarterForward);
	CCameraShakeService::Trigger(Spec, 0.5f);

	if (!Require(
			CCameraShakeService::Sample(0.f, Summed) && std::fabs(Summed.fForward - 5.f) < 0.001f,
			"two active shakes did not sum (and the expired one was queued)") ||
		!Require(
			!CCameraShakeService::Sample(0.5f, Summed) && NearlyEqual(Summed.fForward, 0.f),
			"advancing past the duration did not retire every shake"))
	{
		return false;
	}

	CCameraShakeService::Trigger(Spec, 0.f);
	CCameraShakeService::Clear();

	if (!Require(!CCameraShakeService::Sample(0.f, Summed), "Clear left an active shake"))
	{
		return false;
	}

	return true;
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 검사 조건 중 CActionPresentationTimeline::Resolve_ClipDuration( Clips[0], fSourceDuration, fWallDuration)가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool VerifyAdjacentExplicitSourceWindows()
{
	const array<ACTION_PRESENTATION_CLIP_TIMING, 2u> Clips{
		ACTION_PRESENTATION_CLIP_TIMING{0.6f, 300u, 1.f, false, 0.f},
		ACTION_PRESENTATION_CLIP_TIMING{0.6f, 300u, 1.f, false, 0.3f}};

	float fSourceDuration = 0.f;
	float fWallDuration = 0.f;

	// 판단 1. 첫 원본 구간을 해석한 직후 원본 길이와 실제 재생 길이 둘 다 0.3초인지 본다. 같은 출력 변수는 다음 호출에서 바뀐다.
	//   첫 구간이 맞아야 두 번째 구간을 계산해 두 길이를 다시 비교한다. 어느 하나라도 틀리면 이후 구간 확인으로 첫 실패를 가리지 않는다.
	if (!Require(
			CActionPresentationTimeline::Resolve_ClipDuration(Clips[0], fSourceDuration, fWallDuration),
			"first explicit source window did not resolve") ||
		!Require(
			NearlyEqual(fSourceDuration, 0.3f) && NearlyEqual(fWallDuration, 0.3f),
			"first explicit source window duration changed") ||
		!Require(
			CActionPresentationTimeline::Resolve_ClipDuration(Clips[1], fSourceDuration, fWallDuration),
			"second explicit source window did not resolve") ||
		!Require(
			NearlyEqual(fSourceDuration, 0.3f) && NearlyEqual(fWallDuration, 0.3f),
			"second explicit source window duration changed"))
	{
		return false;
	}

	ACTION_PRESENTATION_SAMPLE Sample;

	// 판단 2. 연속한 클립의 원본 구간 경계를 표본화해 정확히 이웃 클립으로 넘어가는지 본다. 총 길이만으로는 잘못된 원본 샘플 위치가 드러나지 않는다.
	if (!Require(
			CActionPresentationTimeline::Resolve_Sample(
				span<const ACTION_PRESENTATION_CLIP_TIMING>(Clips),
				0.3f,
				Sample),
			"shared wall-time boundary did not resolve") ||
		!Require(
			1u == Sample.iClipIndex && NearlyEqual(Sample.fClipSourceTimeSeconds, 0.3f),
			"shared wall-time boundary did not select the second slice"))
	{
		return false;
	}

	float fCueWallOffset = 0.f;

	// 판단 3. 첫 구간의 0.299초는 내부 시점이고 0.3초는 일반 큐 시작으로는 제외된다. 유한 큐의 종료로는 0.3초를 허용하되 0.302초는 거절해야 한다.
	//   다음 구간의 시작 0.3초는 포함하고 그 끝 0.6초는 제외한다. 각 성공 직후 돌려받은 실제 시간값을 확인한 뒤 다음 호출이 출력을 바꾸게 한다.
	if (!Require(
			CActionPresentationTimeline::Resolve_CueWallOffset(
				span<const ACTION_PRESENTATION_CLIP_TIMING>(Clips),
				0u,
				0.299f,
				0u,
				fCueWallOffset),
			"cue inside the first explicit slice was rejected") ||
		!Require(NearlyEqual(fCueWallOffset, 0.299f), "first-slice cue wall offset changed") ||
		!Require(
			!CActionPresentationTimeline::Resolve_CueWallOffset(
				span<const ACTION_PRESENTATION_CLIP_TIMING>(Clips),
				0u,
				0.3f,
				0u,
				fCueWallOffset),
			"first explicit slice claimed its half-open end") ||
		!Require(
			CActionPresentationTimeline::Resolve_CueEndWallOffset(
				span<const ACTION_PRESENTATION_CLIP_TIMING>(Clips),
				0u,
				0.3f,
				0u,
				fCueWallOffset),
			"finite cue end rejected its explicit slice boundary") ||
		!Require(NearlyEqual(fCueWallOffset, 0.3f), "finite cue-end wall offset changed") ||
		!Require(
			!CActionPresentationTimeline::Resolve_CueEndWallOffset(
				span<const ACTION_PRESENTATION_CLIP_TIMING>(Clips),
				0u,
				0.302f,
				0u,
				fCueWallOffset),
			"finite cue end escaped its explicit source slice") ||
		!Require(
			CActionPresentationTimeline::Resolve_CueWallOffset(
				span<const ACTION_PRESENTATION_CLIP_TIMING>(Clips),
				1u,
				0.3f,
				0u,
				fCueWallOffset),
			"second explicit slice rejected its inclusive start") ||
		!Require(NearlyEqual(fCueWallOffset, 0.3f), "second-slice boundary cue wall offset changed") ||
		!Require(
			!CActionPresentationTimeline::Resolve_CueWallOffset(
				span<const ACTION_PRESENTATION_CLIP_TIMING>(Clips),
				1u,
				0.6f,
				0u,
				fCueWallOffset),
			"second explicit slice claimed its half-open end"))
	{
		return false;
	}

	return true;
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 원본 애니메이션 구간의 시작·끝과 남은 밀리초를 바꾸며 유효 구간 판정과 거절 조건을 검증한다.
static bool VerifyStrictNativeAuthoringWindows()
{
	uint32_t iRemainingMs = 999u;

	// 판단 1. 110프레임/30Hz의 끝은 3667ms로 반올림한다. 정확한 끝 길이를 허용하고 1ms 초과는 거절한 뒤, 시작 1000ms에서는 2667ms가 남는지 본다.
	//   반올림된 끝에서 시작하는 창은 거절해야 한다. 재생 길이를 생략한 2배속 창은 남은 원본 시간으로 열 수 있어야 하며 첫 실패에서 후속 평가를 멈춘다.
	if (!Require(
			CActionPresentationTimeline::Validate_AuthoredSourceWindow(110.f, 30.f, 0u, 3667u, 1.f, iRemainingMs) &&
				3667u == iRemainingMs,
			"positive-half-away native boundary was rejected") ||
		!Require(
			!CActionPresentationTimeline::Validate_AuthoredSourceWindow(110.f, 30.f, 0u, 3668u, 1.f, iRemainingMs),
			"explicit play escaped the rounded native boundary") ||
		!Require(
			CActionPresentationTimeline::Validate_AuthoredSourceWindow(110.f, 30.f, 1000u, 2667u, 1.f, iRemainingMs) &&
				2667u == iRemainingMs,
			"source-start remainder was not rounded deterministically") ||
		!Require(
			!CActionPresentationTimeline::Validate_AuthoredSourceWindow(110.f, 30.f, 3667u, 0u, 1.f, iRemainingMs),
			"source start at the rounded native end was accepted") ||
		!Require(
			CActionPresentationTimeline::Validate_AuthoredSourceWindow(110.f, 30.f, 1000u, 0u, 2.f, iRemainingMs),
			"native-remainder loop source window was rejected"))
	{
		return false;
	}

	// 판단 2. 길이·속도·원본 프레임 수가 잘못된 조합에서 남은 시간의 기존 값을 먼저 넣는다. 거절이 출력값까지 바꾸는지 확인한다.
	for (const array<float, 3u>& Invalid : {
			 array<float, 3u>{0.f, 30.f, 1.f},
			 array<float, 3u>{110.f, 0.f, 1.f},
			 array<float, 3u>{110.f, 30.f, 0.f},
			 array<float, 3u>{(numeric_limits<float>::quiet_NaN)(), 30.f, 1.f},
			 array<float, 3u>{110.f, (numeric_limits<float>::infinity)(), 1.f},
			 array<float, 3u>{110.f, 30.f, (numeric_limits<float>::quiet_NaN)()},
		 })
	{
		iRemainingMs = 999u;

		if (!Require(
				!CActionPresentationTimeline::Validate_AuthoredSourceWindow(
					Invalid[0],
					Invalid[1],
					0u,
					1u,
					Invalid[2],
					iRemainingMs) &&
					0u == iRemainingMs,
				"invalid native timing/rate did not fail closed"))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 검사 조건 중 NearlyEqual(fCueWallOffset, 0.6f)가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool VerifyLegacyNaturalEndCompatibility()
{
	const array<ACTION_PRESENTATION_CLIP_TIMING, 1u> Clips{ACTION_PRESENTATION_CLIP_TIMING{0.6f, 0u, 1.f, false, 0.f}};
	float fCueWallOffset = 0.f;

	return Require(
			   CActionPresentationTimeline::Resolve_CueWallOffset(
				   span<const ACTION_PRESENTATION_CLIP_TIMING>(Clips),
				   0u,
				   0.6f,
				   0u,
				   fCueWallOffset),
			   "legacy natural clip no longer accepts a cue at model end") &&
		   Require(NearlyEqual(fCueWallOffset, 0.6f), "legacy natural-end cue wall offset changed");
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 검사 조건 중 !CActionPresentationTimeline::Requires_ClipOccurrenceTransition( 0u, 0u, Animation, Animation)가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool VerifyClipOccurrenceTransitions()
{
	constexpr uint32_t Animation = 42u;
	constexpr uint32_t OtherAnimation = 43u;
	const size_t InvalidOccurrence = (numeric_limits<size_t>::max)();

	return Require(
			   !CActionPresentationTimeline::Requires_ClipOccurrenceTransition(0u, 0u, Animation, Animation),
			   "unchanged occurrence and animation requested a transition") &&
		   Require(
			   CActionPresentationTimeline::Requires_ClipOccurrenceTransition(0u, 1u, Animation, Animation),
			   "repeated model clip did not transition at its next occurrence") &&
		   Require(
			   CActionPresentationTimeline::Requires_ClipOccurrenceTransition(0u, 0u, Animation, OtherAnimation),
			   "changed model animation did not request a transition") &&
		   Require(
			   CActionPresentationTimeline::Requires_ClipOccurrenceTransition(
				   InvalidOccurrence,
				   0u,
				   Animation,
				   Animation),
			   "uninitialized occurrence did not request its first transition");
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 애니메이션 완료 시 재생 시계를 해제할 수 있는 조건을 검사한다.
static bool VerifyCompletedAnimationClockRelease()
{
	return Require(
			   CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				   true,
				   false,
				   true,
				   false,
				   true,
				   0.3333f,
				   0.3333f),
			   "final explicit non-loop clip did not release its completed clock") &&
		   Require(
			   CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				   true,
				   false,
				   false,
				   true,
				   true,
				   0.3333f,
				   0.3333f),
			   "non-final authored end-pose hold kept ownership of a stopped animation clock") &&
		   Require(
			   !CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				   true,
				   false,
				   false,
				   false,
				   true,
				   0.3333f,
				   0.3333f),
			   "ordinary non-final clip released without an authored hold") &&
		   Require(
			   !CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				   true,
				   true,
				   false,
				   true,
				   true,
				   0.3333f,
				   0.3333f),
			   "looping clip released its animation clock") &&
		   Require(
			   !CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				   true,
				   false,
				   false,
				   true,
				   true,
				   0.2f,
				   0.3333f),
			   "incomplete authored hold released its animation clock") &&
		   Require(
			   !CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				   true,
				   false,
				   false,
				   true,
				   false,
				   0.3333f,
				   0.3333f),
			   "actively playing authored hold released its animation clock") &&
		   Require(
			   !CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				   false,
				   false,
				   true,
				   true,
				   true,
				   0.3333f,
				   0.3333f),
			   "implicit clip policy released a completed animation clock");
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 유한 루프의 연출 구간이 끝나면 남은 원본 길이와 관계없이 해당 시계를 해제할 수 있는지 검사한다.
static bool VerifyFiniteLoopAnimationClockRelease()
{
	/* VALTAN_ARENA_BREAK_109 RECOVERY owns 870 ms of a 2.6333-second
		   source clip. source.89ca138f47de123afb95 keeps a natural Effect tail
		   after the full branch ends at 6.27 seconds. */
	constexpr float RECOVERY_START_SECONDS = 5.4f;
	constexpr float RECOVERY_WALL_SECONDS = 0.87f;
	constexpr float RECOVERY_SOURCE_SECONDS = 2.6333f;
	constexpr float EFFECT_DURATION_SECONDS = 0.66772002f + 10.f + 0.600000024f;
	float fPreviewDuration = 0.f;

	// 판단 1. 반복 애니메이션이 붙어도 큐 미리보기에는 회복 구간의 유한한 종료 시점이 필요하다. 그 기준을 현재 클립 시계와 대조한다.
	//   자연 종료 이펙트의 미리보기 길이를 먼저 계산해 6.27초 회복 분기 뒤의 꼬리를 포함한 16.66772초인지 대조한다.
	//   그 값이 맞아야 마지막 유한 반복에 명시한 실제 재생 시간을 채웠을 때 모델이 멈춰도 애니메이션 시계가 해제되는지 확인한다.
	if (!Require(
			CActionPresentationTimeline::Resolve_CuePreviewDuration(
				{},
				RECOVERY_START_SECONDS,
				RECOVERY_START_SECONDS + RECOVERY_WALL_SECONDS,
				EFFECT_DURATION_SECONDS,
				fPreviewDuration) &&
				NearlyEqual(fPreviewDuration, 16.66772f),
			"109 recovery natural Effect preview lost its tail after the 6.27-second branch") ||
		!Require(
			CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				true,
				true,
				true,
				false,
				true,
				RECOVERY_WALL_SECONDS,
				RECOVERY_SOURCE_SECONDS,
				RECOVERY_WALL_SECONDS,
				RECOVERY_WALL_SECONDS),
			"final finite loop froze at 6.27 seconds before its source clip ended"))
	{
		return false;
	}

	/* A finite budget may end in a later epoch, and the source clock may
		   run faster than wall time. This is the same conversion as the Tool. */
	constexpr float LOOP_SOURCE_SECONDS = 0.6666f;
	constexpr float LOOP_PLAY_RATE = 2.f;
	constexpr float CURRENT_SOURCE_SECONDS = 0.4068f;
	constexpr float CURRENT_WALL_SECONDS =
		2.f * (LOOP_SOURCE_SECONDS / LOOP_PLAY_RATE) + CURRENT_SOURCE_SECONDS / LOOP_PLAY_RATE;

	if (!Require(
			NearlyEqual(CURRENT_WALL_SECONDS, RECOVERY_WALL_SECONDS) &&
				CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
					true,
					true,
					true,
					false,
					true,
					CURRENT_SOURCE_SECONDS,
					LOOP_SOURCE_SECONDS,
					CURRENT_WALL_SECONDS,
					RECOVERY_WALL_SECONDS),
			"completed finite loop lost its epoch or playRate when releasing the clock"))
	{
		return false;
	}

	// 판단 2. 마지막 반복이 아니거나 사용자가 중간에서 일시정지했거나 모델이 아직 재생 중일 때는 완료 시계 해제를 허용하지 않는다.
	//   명시적 반복 정책이 없거나 과거 형식처럼 실제 재생시간 예산이 없을 때도 해제하지 않아야 한다. 순서대로 검사해 잘못 허용한 첫 조건에서 실패한다.
	if (!Require(
			!CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				true,
				true,
				false,
				true,
				true,
				RECOVERY_WALL_SECONDS,
				RECOVERY_SOURCE_SECONDS,
				RECOVERY_WALL_SECONDS,
				RECOVERY_WALL_SECONDS),
			"non-final loop bypassed its normal occurrence transition") ||
		!Require(
			!CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				true,
				true,
				true,
				false,
				true,
				0.4f,
				RECOVERY_SOURCE_SECONDS,
				0.4f,
				RECOVERY_WALL_SECONDS),
			"user pause inside a finite loop released its animation clock") ||
		!Require(
			!CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				true,
				true,
				true,
				false,
				false,
				RECOVERY_WALL_SECONDS,
				RECOVERY_SOURCE_SECONDS,
				RECOVERY_WALL_SECONDS,
				RECOVERY_WALL_SECONDS),
			"actively playing finite loop released before the model was held") ||
		!Require(
			!CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				false,
				true,
				true,
				false,
				true,
				RECOVERY_WALL_SECONDS,
				RECOVERY_SOURCE_SECONDS,
				RECOVERY_WALL_SECONDS,
				RECOVERY_WALL_SECONDS),
			"implicit loop policy released a finite animation clock") ||
		!Require(
			!CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
				true,
				true,
				true,
				false,
				true,
				RECOVERY_SOURCE_SECONDS,
				RECOVERY_SOURCE_SECONDS),
			"legacy final loop without an explicit wall budget released its clock"))
	{
		return false;
	}

	const float fNaN = (numeric_limits<float>::quiet_NaN)();
	const float fInfinity = (numeric_limits<float>::infinity)();

	for (const float fInvalidWall : {0.f, -1.f, fNaN, fInfinity})
	{
		if (!Require(
				!CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
					true,
					true,
					true,
					false,
					true,
					RECOVERY_WALL_SECONDS,
					RECOVERY_SOURCE_SECONDS,
					RECOVERY_WALL_SECONDS,
					fInvalidWall),
				"unbounded or invalid authored loop wall released its clock"))
		{
			return false;
		}
	}

	for (const float fInvalidCurrentWall : {-1.f, fNaN, fInfinity})
	{
		if (!Require(
				!CActionPresentationTimeline::Should_ReleaseCompletedAnimationClock(
					true,
					true,
					true,
					false,
					true,
					RECOVERY_WALL_SECONDS,
					RECOVERY_SOURCE_SECONDS,
					fInvalidCurrentWall,
					RECOVERY_WALL_SECONDS),
				"invalid current loop wall released its clock"))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 검사 조건 중 CActionPresentationTimeline::Resolve_CuePreviewSample( Timing, 0.075f, Sample)가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool VerifyProductPreviewClock()
{
	ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing;
	Timing.fClipSourceStartSeconds = 0.3f;
	Timing.fPlayRate = 2.f;
	Timing.fCueSourceStartSeconds = 0.4f;
	Timing.fCueSourceEndSeconds = 0.5f;
	Timing.bHasCueSourceEnd = true;

	ACTION_PRESENTATION_CUE_PREVIEW_SAMPLE Sample;

	// 판단 1. 잘라낸 클립의 실제 0.075초를 표본화한 뒤, 원본 시작·재생 속도를 반영해 큐의 실제 구간이 0.05~0.1초인지 본다.
	//   그 안에서 이펙트의 로컬 시각은 0.05초이고 화면에 보여야 한다. 샘플 생성 실패면 값을 읽지 않고, 생성됐으면 시간과 가시성의 첫 불일치에서 멈춘다.
	if (!Require(
			CActionPresentationTimeline::Resolve_CuePreviewSample(Timing, 0.075f, Sample),
			"trimmed Product preview clock did not resolve") ||
		!Require(
			NearlyEqual(Sample.fCueWallStartSeconds, 0.05f),
			"Product cue wall start ignored sourceStart/playRate") ||
		!Require(NearlyEqual(Sample.fCueWallEndSeconds, 0.1f), "Product cue wall end ignored sourceStart/playRate") ||
		!Require(NearlyEqual(Sample.fEffectSampleSeconds, 0.05f), "Product effect sample clock ignored playRate") ||
		!Require(Sample.bVisible, "Product cue was hidden inside its wall-time window"))
	{
		return false;
	}

	if (!Require(
			CActionPresentationTimeline::Resolve_CuePreviewSample(Timing, 0.1f, Sample),
			"Product preview end boundary did not resolve") ||
		!Require(!Sample.bVisible, "Product cue claimed its half-open wall-time end"))
	{
		return false;
	}

	return true;
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 편집기 요소의 시작 시각을 타임라인 좌표로 옮긴 뒤 다시 되돌려 기준 시각이 보존되는지 검사한다.
static bool VerifyElementStartTimelineRoundTrip()
{
	// 검사 코드의 VerifyElementStartTimelineRoundTrip에서 같은 값으로 묶이는 Timing, fClipOffset, fLocalDelay를 이 형식으로 전달한다.
	struct START_CASE final
	{
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing;
		float fClipOffset;
		float fLocalDelay;
		float fExpectedTimeline;
	};
	const array<START_CASE, 7u> Cases{
		START_CASE{{}, 2.3f, 0.f, 2.3f},
		START_CASE{{}, 2.3f, 1.f, 3.3f},
		START_CASE{{}, 2.3f, 6.85f, 9.15f},
		START_CASE{{0.2f, 1.f, 0.2f, 0.f, false}, 3.4f, 0.f, 3.4f},
		START_CASE{{0.2f, 1.f, 0.2f, 0.f, false}, 3.4f, 0.230894f, 3.630894f},
		START_CASE{{0.3f, 2.f, 0.7f, 0.f, false}, 1.25f, 0.8f, 1.85f},
		START_CASE{{0.3f, 0.5f, 0.7f, 0.f, false}, 1.25f, 0.8f, 3.65f}};

	// 판단 1. 큐 시작과 클립 오프셋이 다른 입력들을 같은 변환 경로로 왕복한다. 요소 시작 시간이 원본·타임라인 시간 사이에서 밀리는 경우를 찾는다.
	for (const START_CASE& Case : Cases)
	{
		float fTimeline = -1.f;
		ACTION_PRESENTATION_CUE_PREVIEW_SAMPLE Sample;

		if (!Require(
				CActionPresentationTimeline::Resolve_CuePreviewTimelineTime(
					Case.Timing,
					Case.fClipOffset,
					Case.fLocalDelay,
					fTimeline) &&
					NearlyEqual(fTimeline, Case.fExpectedTimeline),
				"Element Start Delay did not use the complete animation Timeline") ||
			!Require(
				CActionPresentationTimeline::Resolve_CuePreviewSample(
					Case.Timing,
					fTimeline - Case.fClipOffset,
					Sample) &&
					NearlyEqual(Sample.fEffectSampleSeconds, Case.fLocalDelay),
				"Timeline Start Delay edit changed the serialized Effect-local delay"))
		{
			return false;
		}
	}

	const float fNaN = (numeric_limits<float>::quiet_NaN)();
	const float fInfinity = (numeric_limits<float>::infinity)();

	for (const float fInvalid : {-1.f, fNaN, fInfinity})
	{
		float fTimeline = -1.f;

		if (!Require(
				!CActionPresentationTimeline::Resolve_CuePreviewTimelineTime({}, fInvalid, 0.f, fTimeline) &&
					0.f == fTimeline,
				"invalid clip offset produced a valid Element start") ||
			!Require(
				!CActionPresentationTimeline::Resolve_CuePreviewTimelineTime({}, 0.f, fInvalid, fTimeline) &&
					0.f == fTimeline,
				"invalid local delay produced a valid Element start"))
		{
			return false;
		}
	}

	float fTimeline = -1.f;

	return Require(
		!CActionPresentationTimeline::Resolve_CuePreviewTimelineTime({0.f, 0.f, 0.f, 0.f, false}, 0.f, 0.f, fTimeline),
		"invalid play rate was accepted by the Element start conversion");
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 입력한 클립 구간과 큐 시각으로 계산한 미리보기 길이를 기대값과 대조한다.
static bool VerifyCuePreviewDuration()
{
	// 검사 코드의 VerifyCuePreviewDuration에서 같은 값으로 묶이는 Timing, fClipOffset, fTimelineDuration를 이 형식으로 전달한다.
	struct DURATION_CASE final
	{
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing;
		float fClipOffset;
		float fTimelineDuration;
		float fEffectDuration;
		float fExpectedDuration;
		const char* pMessage;
	};
	const array<DURATION_CASE, 7u> Cases{
		DURATION_CASE{
			{0.2f, 1.f, 0.2f, 0.f, false},
			3.4f,
			4.4f,
			5.f,
			8.4f,
			"terrain-3 natural Effect tail was truncated at its 4.4-second branch end"},
		DURATION_CASE{
			{0.2f, 2.f, 0.2f, 0.f, false},
			3.4f,
			4.4f,
			5.f,
			5.9f,
			"natural Effect duration did not convert source seconds by playRate"},
		DURATION_CASE{
			{0.2f, 1.f, 0.2f, 1.2f, true},
			3.4f,
			4.4f,
			5.f,
			4.4f,
			"bounded Effect duration escaped its cue end or shortened the branch"},
		DURATION_CASE{
			{0.2f, 1.f, 0.2f, 2.2f, true},
			3.4f,
			4.4f,
			5.f,
			5.4f,
			"bounded cue did not extend the preview only as far as its source end"},
		DURATION_CASE{
			{0.3f, 2.f, 0.7f, 0.f, false},
			1.25f,
			1.5f,
			0.8f,
			1.85f,
			"preview duration double-counted clip trim or lost the cue start offset"},
		DURATION_CASE{
			{0.3f, 2.f, 0.7f, 2.7f, true},
			1.25f,
			1.5f,
			0.8f,
			1.85f,
			"short Effect lifetime was extended to the longer bounded cue end"},
		DURATION_CASE{{}, 0.f, 0.f, 0.f, 0.f, "zero-duration preview was rejected or gained an artificial tail"}};

	// 판단 1. 큐마다 클립 타이밍과 잔여 길이를 달리해 계산된 미리보기 지속시간을 기대값과 비교한다. 한 길이만 맞는 예외를 놓치지 않는다.
	for (const DURATION_CASE& Case : Cases)
	{
		float fDuration = -1.f;

		if (!Require(
				CActionPresentationTimeline::Resolve_CuePreviewDuration(
					Case.Timing,
					Case.fClipOffset,
					Case.fTimelineDuration,
					Case.fEffectDuration,
					fDuration) &&
					NearlyEqual(fDuration, Case.fExpectedDuration),
				Case.pMessage))
		{
			return false;
		}
	}

	const float fNaN = (numeric_limits<float>::quiet_NaN)();
	const float fInfinity = (numeric_limits<float>::infinity)();
	const ACTION_PRESENTATION_CUE_PREVIEW_TIMING Timing{0.2f, 1.f, 0.2f, 0.f, false};

	for (const float fInvalid : {-1.f, fNaN, fInfinity})
	{
		float fDuration = 1.f;

		if (!Require(
				!CActionPresentationTimeline::Resolve_CuePreviewDuration(Timing, fInvalid, 4.4f, 5.f, fDuration) &&
					0.f == fDuration,
				"invalid owning clip offset did not fail with a cleared duration"))
		{
			return false;
		}

		fDuration = 1.f;

		if (!Require(
				!CActionPresentationTimeline::Resolve_CuePreviewDuration(Timing, 3.4f, fInvalid, 5.f, fDuration) &&
					0.f == fDuration,
				"invalid timeline duration did not fail with a cleared duration"))
		{
			return false;
		}

		fDuration = 1.f;

		if (!Require(
				!CActionPresentationTimeline::Resolve_CuePreviewDuration(Timing, 3.4f, 4.4f, fInvalid, fDuration) &&
					0.f == fDuration,
				"invalid Effect duration did not fail with a cleared duration"))
		{
			return false;
		}
	}

	const array<ACTION_PRESENTATION_CUE_PREVIEW_TIMING, 11u> InvalidTimings{
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING{-0.2f, 1.f, 0.2f, 0.f, false},
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING{0.2f, 0.f, 0.2f, 0.f, false},
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING{0.2f, -1.f, 0.2f, 0.f, false},
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING{0.2f, 1.f, 0.1f, 0.f, false},
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING{0.2f, 1.f, 0.2f, 0.2f, true},
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING{0.2f, 1.f, 0.2f, 0.1f, true},
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING{fNaN, 1.f, 0.2f, 0.f, false},
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING{0.2f, fNaN, 0.2f, 0.f, false},
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING{0.2f, 1.f, fNaN, 0.f, false},
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING{0.2f, 1.f, 0.2f, fNaN, true},
		ACTION_PRESENTATION_CUE_PREVIEW_TIMING{0.2f, fInfinity, 0.2f, 0.f, false}};

	for (const ACTION_PRESENTATION_CUE_PREVIEW_TIMING& Invalid : InvalidTimings)
	{
		float fDuration = 1.f;

		if (!Require(
				!CActionPresentationTimeline::Resolve_CuePreviewDuration(Invalid, 3.4f, 4.4f, 5.f, fDuration) &&
					0.f == fDuration,
				"invalid cue timing bypassed sample validation or retained an output"))
		{
			return false;
		}
	}

	const float fMax = (numeric_limits<float>::max)();
	float fDuration = 1.f;

	if (!Require(
			!CActionPresentationTimeline::Resolve_CuePreviewDuration(Timing, fMax, 4.4f, fMax, fDuration) &&
				0.f == fDuration,
			"overflowing timeline end did not fail with a cleared duration"))
	{
		return false;
	}

	ACTION_PRESENTATION_CUE_PREVIEW_TIMING SlowTiming = Timing;
	SlowTiming.fPlayRate = 0.5f;
	fDuration = 1.f;

	return Require(
		!CActionPresentationTimeline::Resolve_CuePreviewDuration(SlowTiming, 0.f, 4.4f, fMax, fDuration) &&
			0.f == fDuration,
		"overflowing source-to-wall duration did not fail with a cleared output");
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 검사 조건 중 CActionPresentationTimeline::Resolve_ClipDuration( Willowrend, fSourceDuration, fClipWallDuration)가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool VerifyNaturalProductPreviewDurationFloor()
{
	const ACTION_PRESENTATION_CLIP_TIMING Willowrend{2.767f, 0u, 1.f, false, 0.f};
	float fSourceDuration = 0.f;
	float fClipWallDuration = 0.f;

	if (!Require(
			CActionPresentationTimeline::Resolve_ClipDuration(Willowrend, fSourceDuration, fClipWallDuration),
			"natural Product clip duration floor did not resolve") ||
		!Require(
			NearlyEqual(fSourceDuration, 2.767f) && NearlyEqual(fClipWallDuration, 2.767f),
			"natural Product clip duration floor lost the full source clip"))
	{
		return false;
	}

	const float fShortOccurrencePreview = 1.3f;
	float fPreviewDuration = 0.f;

	return Require(
		CActionPresentationTimeline::Resolve_CuePreviewDuration(
			{},
			0.f,
			fClipWallDuration,
			fShortOccurrencePreview,
			fPreviewDuration) &&
			NearlyEqual(fPreviewDuration, 2.767f),
		"short Product occurrence truncated the full animation preview");
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 검사 조건 중 !idleAgain.shouldRestartClip가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool VerifyMonsterActionOccurrenceProjection()
{
	using Client::CMonsterPresentationContract;
	using Client::MONSTER_PRESENTATION_ACTION_KIND;
	using Client::MONSTER_PRESENTATION_ACTION_STATE;
	using LostArk::Shared::WORLD_ENTITY_ACTION;

	MONSTER_PRESENTATION_ACTION_STATE state{};
	const auto idle = CMonsterPresentationContract::Project(WORLD_ENTITY_ACTION::IDLE, 10u, state);
	const auto idleAgain = CMonsterPresentationContract::Project(WORLD_ENTITY_ACTION::IDLE, 10u, state);
	const auto chase = CMonsterPresentationContract::Project(WORLD_ENTITY_ACTION::CHASE, 20u, state);
	const auto windup = CMonsterPresentationContract::Project(WORLD_ENTITY_ACTION::PATTERN_WINDUP, 30u, state);
	const auto active = CMonsterPresentationContract::Project(WORLD_ENTITY_ACTION::PATTERN_ACTIVE, 31u, state);
	const auto recovery = CMonsterPresentationContract::Project(WORLD_ENTITY_ACTION::PATTERN_RECOVERY, 32u, state);
	const auto nextWindup = CMonsterPresentationContract::Project(WORLD_ENTITY_ACTION::PATTERN_WINDUP, 40u, state);
	const auto dead = CMonsterPresentationContract::Project(WORLD_ENTITY_ACTION::DEAD, 50u, state);

	MONSTER_PRESENTATION_ACTION_STATE lateJoinState{};
	const auto lateActive =
		CMonsterPresentationContract::Project(WORLD_ENTITY_ACTION::PATTERN_ACTIVE, 70u, lateJoinState);
	const auto lateRecovery =
		CMonsterPresentationContract::Project(WORLD_ENTITY_ACTION::PATTERN_RECOVERY, 71u, lateJoinState);
	const size_t firstAttack = CMonsterPresentationContract::Select_AttackPresentation(77u, 30u, 3u);
	const size_t repeatedAttack = CMonsterPresentationContract::Select_AttackPresentation(77u, 30u, 3u);
	const size_t nextAttack = CMonsterPresentationContract::Select_AttackPresentation(77u, 40u, 3u);

	return Require(
			   idle.shouldRestartClip && idle.isLoop && MONSTER_PRESENTATION_ACTION_KIND::IDLE == idle.eKind,
			   "monster idle edge did not start its loop") &&
		   Require(!idleAgain.shouldRestartClip, "unchanged monster idle snapshot restarted its clip") &&
		   Require(
			   chase.shouldRestartClip && chase.isLoop && MONSTER_PRESENTATION_ACTION_KIND::CHASE == chase.eKind,
			   "monster chase edge did not start its loop") &&
		   Require(
			   windup.shouldRestartClip && !windup.isLoop && 30u == windup.iOccurrenceStartTick,
			   "monster windup did not start an attack occurrence") &&
		   Require(
			   !active.shouldRestartClip && 30u == active.iOccurrenceStartTick,
			   "monster ACTIVE restarted or replaced the windup occurrence") &&
		   Require(
			   !recovery.shouldRestartClip && 30u == recovery.iOccurrenceStartTick,
			   "monster RECOVERY restarted or replaced the attack occurrence") &&
		   Require(
			   nextWindup.shouldRestartClip && 40u == nextWindup.iOccurrenceStartTick,
			   "next monster windup did not restart the same attack clip") &&
		   Require(
			   dead.shouldRestartClip && !dead.isLoop && MONSTER_PRESENTATION_ACTION_KIND::DEAD == dead.eKind,
			   "monster dead edge did not start its one-shot clip") &&
		   Require(
			   lateActive.shouldRestartClip && 70u == lateActive.iOccurrenceStartTick &&
				   !lateRecovery.shouldRestartClip && 70u == lateRecovery.iOccurrenceStartTick,
			   "late-join ACTIVE did not start exactly one attack occurrence") &&
		   Require(
			   firstAttack < 3u && firstAttack == repeatedAttack && firstAttack != nextAttack &&
				   0u == CMonsterPresentationContract::Select_AttackPresentation(77u, 30u, 0u),
			   "monster attack presentation selection was not bounded and deterministic");
}

// 대표 호출 위치 · EqualCameraCue (Left에 Left.vTrackingOrigin 전달)
// 두 위치의 x·y·z를 각각 같은 오차 판정으로 비교한다.
static bool NearlyEqualPosition(const float3_t& Left, const float3_t& Right)
{
	return NearlyEqual(Left.x, Right.x) && NearlyEqual(Left.y, Right.y) && NearlyEqual(Left.z, Right.z);
}

// 호출 위치 · VerifyValtanCinematicTracking (반환값을 TrackingCue에 저장)
// 호출자에게 돌려주는 결과는 Cues.end() == Found ? nullptr : &*Found이다.
static const Client::VALTAN_CINEMATIC_CAMERA_CUE* Find_CueById(
	const Client::CValtanCinematicCameraDocument& Document, const string_view CueId)
{
	const auto& Cues = Document.Get_Cues();
	const auto Found = ranges::find(Cues, CueId, &Client::VALTAN_CINEMATIC_CAMERA_CUE::strCueId);

	return Cues.end() == Found ? nullptr : &*Found;
}

// 대표 호출 위치 · Run_ValtanPresentationContractTests
// 검사 조건 중 CValtanCinematicCameraController::Build_ViewRebaseTransform(source,viewer,rebase)가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool VerifyCameraViewRebase()
{
	using Client::VALTAN_CINEMATIC_CAMERA_POSE;
	using Client::CValtanCinematicCameraController;
	const array<VALTAN_CINEMATIC_CAMERA_POSE, 3> sources = {
		{{{-9.605593f, 12.260625f, 950.01242f},
		  {-4.607508f, 5.189559f, 945.01050f},
		  29.394958f,
		  {.499808f, .707107f, -.500192f},
		  true},
		 {{-7.724598f, 14.926277f, 948.12991f},
		  {.772145f, 2.905464f, 939.62665f},
		  29.394958f,
		  {.499808f, .707107f, -.500192f},
		  true},
		 {{3.f, 8.f, -4.f}, {0.f, 1.f, 0.f}, 72.f}}};
	const array<VALTAN_CINEMATIC_CAMERA_POSE, 4> viewers = {
		{{{-20.f, 18.f, 902.f}, {-12.f, 0.f, 890.f}, 45.f},
		 {{30.f, 25.f, 920.f}, {20.f, 0.f, 900.f}, 60.f, {.3f, 1.f, .2f}, true},
		 {{-8.f, 40.f, 960.f}, {0.f, 0.f, 940.f}, 29.394958f},
		 {{9.f, 8.f, 878.f}, {12.f, 1.f, 886.f}, 85.f, {-.2f, 1.f, .4f}, true}}};
	const auto view = [](const auto& pose)
	{
		return XMMatrixLookAtLH(
			XMLoadFloat3(&pose.vEye),
			XMLoadFloat3(&pose.vLookAt),
			pose.hasUp ? XMLoadFloat3(&pose.vUp) : XMVectorSet(0.f, 1.f, 0.f, 0.f));
	};

	for (const auto& source : sources)
	{
		// 판단 1. 같은 원본 카메라도 관찰자 위치가 달라질 수 있다. 각 원본과 관찰자 조합에서 변환을 다시 계산해 시점 보정이 특정 위치에만 맞지 않는지 본다.
		for (const auto& viewer : viewers)
		{
			float4x4_t rebase;

			if (!Require(
					CValtanCinematicCameraController::Build_ViewRebaseTransform(source, viewer, rebase),
					"valid player camera could not rebase its cinematic actor"))
			{
				return false;
			}

			const auto sourceView = view(source), targetView = view(viewer);
			const auto sourceProjection =
				XMMatrixPerspectiveFovLH(XMConvertToRadians(source.fFovYDegrees), 16.f / 9.f, .1f, 2000.f);
			const auto targetProjection =
				XMMatrixPerspectiveFovLH(XMConvertToRadians(viewer.fFovYDegrees), 16.f / 9.f, .1f, 2000.f);

			for (const auto& point :
				 array<float3_t, 4>{{{0.f, 0.f, 2.f}, {1.f, -.5f, 3.f}, {-2.f, 1.f, 6.f}, {3.f, 2.f, 20.f}}})
			{
				const auto world = XMVector3TransformCoord(XMLoadFloat3(&point), XMMatrixInverse(nullptr, sourceView));
				const auto original = XMVector3TransformCoord(world, sourceView * sourceProjection);
				const auto relocated =
					XMVector3TransformCoord(world, XMLoadFloat4x4(&rebase) * targetView * targetProjection);
				const auto error = XMVectorAbs(original - relocated);

				if (!Require(
						XMVectorGetX(error) < .001f && XMVectorGetY(error) < .001f && XMVectorGetZ(error) < .001f,
						"cinematic rebase changed screen position, size or depth for a player's FOV/roll"))
				{
					return false;
				}
			}
		}
	}

	float4x4_t lastGood;

	XMStoreFloat4x4(&lastGood, XMMatrixTranslation(12.f, 34.f, 56.f));

	for (int invalid = 0; invalid < 4; ++invalid)
	{
		auto bad = sources.front();

		if (invalid == 0)
		{
			bad.vEye.x = numeric_limits<float>::quiet_NaN();
		}

		if (invalid == 1)
		{
			bad.vLookAt = bad.vEye;
		}

		if (invalid == 2)
		{
			bad.fFovYDegrees = 0.f;
		}

		if (invalid == 3)
		{
			bad.hasUp = true;
			bad.vUp = {0.f, 0.f, 0.f};
		}

		if (!Require(
				!CValtanCinematicCameraController::Build_ViewRebaseTransform(bad, viewers.front(), lastGood) &&
					!CValtanCinematicCameraController::Build_ViewRebaseTransform(viewers.front(), bad, lastGood) &&
					lastGood._41 == 12.f && lastGood._42 == 34.f && lastGood._43 == 56.f,
				"invalid cinematic/player pose overwrote the last valid rebase"))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · Run_ValtanPresentationContractTests
// 시작·끝 카메라 자세와 시간을 대입해 전환 표본이 구간 경계에서 기대하는 자세를 유지하는지 검사한다.
static bool VerifyBoundedCameraTransitionSampler()
{
	const Client::VALTAN_CINEMATIC_CAMERA_POSE From{float3_t(0.f, 2.f, -8.f), float3_t(0.f, 1.f, 0.f), 40.f};
	const Client::VALTAN_CINEMATIC_CAMERA_POSE To{float3_t(10.f, 6.f, 4.f), float3_t(4.f, 2.f, 1.f), 60.f};
	Client::VALTAN_CINEMATIC_CAMERA_POSE Sample{};

	// 판단 1. 400ms 전환의 시작에서 이전 눈·주시점·FOV를 보존해야 한다. 절반 시점의 위치와 FOV 50도, 끝 시점의 목표 자세를 차례로 비교한다.
	//   정상 세 표본이 전부 맞은 뒤에만 허용 최대 시간을 넘긴 요청의 거절을 검사한다. 같은 출력 표본은 성공한 평가마다 갱신된다.
	if (!Require(
			Client::CValtanCinematicCameraController::Sample_BoundedTransition(From, To, 400u, 0.f, Sample) &&
				NearlyEqualPosition(Sample.vEye, From.vEye) && NearlyEqualPosition(Sample.vLookAt, From.vLookAt) &&
				NearlyEqual(Sample.fFovYDegrees, From.fFovYDegrees),
			"bounded camera transition did not preserve its outgoing pose") ||
		!Require(
			Client::CValtanCinematicCameraController::Sample_BoundedTransition(From, To, 400u, 0.2f, Sample) &&
				NearlyEqualPosition(Sample.vEye, float3_t(5.f, 4.f, -2.f)) &&
				NearlyEqualPosition(Sample.vLookAt, float3_t(2.f, 1.5f, 0.5f)) &&
				NearlyEqual(Sample.fFovYDegrees, 50.f),
			"bounded camera transition midpoint changed") ||
		!Require(
			Client::CValtanCinematicCameraController::Sample_BoundedTransition(From, To, 400u, 0.4f, Sample) &&
				NearlyEqualPosition(Sample.vEye, To.vEye) && NearlyEqualPosition(Sample.vLookAt, To.vLookAt) &&
				NearlyEqual(Sample.fFovYDegrees, To.fFovYDegrees),
			"bounded camera transition did not converge to its target") ||
		!Require(
			!Client::CValtanCinematicCameraController::Sample_BoundedTransition(
				From,
				To,
				Client::CValtanCinematicCameraController::MAX_BOUNDED_TRANSITION_MS + 1u,
				0.f,
				Sample),
			"over-bound camera transition duration was admitted"))
	{
		return false;
	}

	if (!Require(
			Client::CValtanCinematicCameraController::Sample_BoundedTransition(
				From,
				To,
				10000u,
				2.5f,
				Sample,
				Client::VALTAN_CINEMATIC_CAMERA_EASING::LINEAR) &&
				NearlyEqualPosition(Sample.vEye, float3_t(2.5f, 3.f, -5.f)) &&
				NearlyEqualPosition(Sample.vLookAt, float3_t(1.f, 1.25f, .25f)) &&
				NearlyEqual(Sample.fFovYDegrees, 45.f),
			"linear Camera transition must move one quarter at one quarter time") ||
		!Require(
			!Client::CValtanCinematicCameraController::Sample_BoundedTransition(
				From,
				To,
				1000u,
				.5f,
				Sample,
				Client::VALTAN_CINEMATIC_CAMERA_EASING::HOLD),
			"Camera entry/return must reject HOLD easing"))
	{
		return false;
	}

	return true;
}

// 호출 위치 · VerifyValtanCinematicTracking
// 합성 전후 카메라 큐의 안정 ID·패턴·스테이지와 연출 값을 비교한다.
static bool EqualCameraCue(
	const Client::VALTAN_CINEMATIC_CAMERA_CUE& Left, const Client::VALTAN_CINEMATIC_CAMERA_CUE& Right)
{
	// 판단 1. 큐·패턴·단계·동작 ID와 단계 순번으로 같은 발생인지 확인한 뒤 시간·입출 전환·보간·완급·추적 방식을 비교한다.
	//   추적 기준 원점, 흔들림 진폭·길이, 키 수까지 맞아야 아래에서 대응 키를 읽을 수 있다. 한 필드라도 다르면 비교를 중단한다.
	if (Left.strCueId != Right.strCueId || Left.strPatternId != Right.strPatternId ||
		Left.strStageId != Right.strStageId || Left.strStageActionId != Right.strStageActionId ||
		Left.iStageIndex != Right.iStageIndex || Left.iDurationMs != Right.iDurationMs ||
		Left.iTransitionInMs != Right.iTransitionInMs || Left.iTransitionOutMs != Right.iTransitionOutMs ||
		Left.eInterpolation != Right.eInterpolation || Left.eEasing != Right.eEasing ||
		Left.eTrackingMode != Right.eTrackingMode ||
		!NearlyEqualPosition(Left.vTrackingOrigin, Right.vTrackingOrigin) ||
		!NearlyEqual(Left.fShakeAmplitude, Right.fShakeAmplitude) || Left.iShakeDurationMs != Right.iShakeDurationMs ||
		Left.Keyframes.size() != Right.Keyframes.size())
	{
		return false;
	}

	// 판단 2. 같은 카메라 큐 ID와 개수만으로 경로가 같은 것은 아니다. 각 키프레임을 순서대로 비교해 카메라 움직임의 저장 손실을 찾는다.
	for (size_t Index = 0u; Index < Left.Keyframes.size(); ++Index)
	{
		const auto& A = Left.Keyframes[Index];
		const auto& B = Right.Keyframes[Index];

		if (A.strSceneId != B.strSceneId || A.iTimeMs != B.iTimeMs || !NearlyEqualPosition(A.vEye, B.vEye) ||
			!NearlyEqualPosition(A.vLookAt, B.vLookAt) || !NearlyEqual(A.fFovYDegrees, B.fFovYDegrees) ||
			A.hasUp != B.hasUp || A.cutBefore != B.cutBefore || (A.hasUp && !NearlyEqualPosition(A.vUp, B.vUp)))
		{
			return false;
		}
	}

	return true;
}

static bool Has_CameraUpVector(const Client::VALTAN_CINEMATIC_CAMERA_KEYFRAME& Key)
{
	return Key.hasUp;
}

// Map Tool의 절대 좌표를 보스 이동이나 구간별 전환으로 한 번 더 바꾸면 원본 궤적에서 벗어난다.
static bool Is_SourceWorldCurve(
	const Client::VALTAN_CINEMATIC_CAMERA_CUE& Cue, const uint32_t DurationMs, const size_t KeyCount)
{
	return Cue.eTrackingMode == Client::VALTAN_CINEMATIC_TRACKING_MODE::WORLD && Cue.iTransitionInMs == 0u &&
		   Cue.iTransitionOutMs == 0u && Cue.eInterpolation == Client::VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR &&
		   Cue.eEasing == Client::VALTAN_CINEMATIC_CAMERA_EASING::LINEAR && Cue.iDurationMs == DurationMs &&
		   Cue.Keyframes.size() == KeyCount && !Cue.Keyframes.empty() && Cue.Keyframes.front().iTimeMs == 0u &&
		   Cue.Keyframes.back().iTimeMs == DurationMs;
}

// 컷 직전에는 이전 구도를 유지하고 정확히 컷 시각에 새 구도로 바뀐다.
static bool VerifySourceCut(const Client::VALTAN_CINEMATIC_CAMERA_CUE& Cue, const uint32_t CutMs, const bool HasRoll)
{
	const auto Cut = std::find_if(
		Cue.Keyframes.begin(),
		Cue.Keyframes.end(),
		[](const auto& Key)
		{
			return Key.cutBefore;
		});

	if (Cut == Cue.Keyframes.end() || Cut == Cue.Keyframes.begin() || Cut->iTimeMs != CutMs || Cut->hasUp != HasRoll ||
		std::count_if(
			Cue.Keyframes.begin(),
			Cue.Keyframes.end(),
			[](const auto& Key)
			{
				return Key.cutBefore;
			}) != 1)
	{
		return false;
	}

	const auto& Previous = *(Cut - 1);
	Client::VALTAN_CINEMATIC_CAMERA_POSE Before{}, AtCut{};

	return Client::CValtanCinematicCameraController::Sample_Cue(
			   Cue,
			   (static_cast<f32_t>(CutMs) - .5f) * .001f,
			   Before) &&
		   Client::CValtanCinematicCameraController::Sample_Cue(Cue, static_cast<f32_t>(CutMs) * .001f, AtCut) &&
		   NearlyEqualPosition(Before.vEye, Previous.vEye) && NearlyEqual(Before.fFovYDegrees, Previous.fFovYDegrees) &&
		   NearlyEqualPosition(AtCut.vEye, Cut->vEye) && NearlyEqual(AtCut.fFovYDegrees, Cut->fFovYDegrees) &&
		   AtCut.hasUp == HasRoll && (!HasRoll || NearlyEqualPosition(AtCut.vUp, Cut->vUp));
}

// 호출 위치 · Run_ValtanPresentationContractTests
// 검사 조건 중 Client::CValtanCinematicCameraDocument::Parse_Text( Serialized, Encounter, RoundTripped, Status)가 참인지 확인해 이 경로의 회귀를 검출한다.
static bool VerifyValtanCinematicTracking(const filesystem::path& RepositoryRoot)
{
	const filesystem::path EncounterPath =
		RepositoryRoot / L"Data" / L"Encounters" / L"Valtan" / L"ValtanEncounter.json";
	const filesystem::path CameraPath =
		RepositoryRoot / L"Data" / L"Encounters" / L"Valtan" / L"ValtanCinematicCamera.json";
	Client::CEncounterPatternReference Encounter;
	Client::CValtanCinematicCameraDocument Document;
	string Status;

	if (!Encounter.Load(EncounterPath, Status))
	{
		cerr << "ValtanPresentationContracts: Valtan encounter "
				"reference did not load: "
			 << Status << '\n';
		return false;
	}

	// 판단 1. 카메라 큐는 실제 발탄 조우의 패턴과 단계에 속한다. 조우를 읽은 뒤 그 참조로 카메라 문서를 해석해야 유효한 추적을 검증할 수 있다.
	if (!Document.Load(CameraPath, Encounter, Status))
	{
		cerr << "ValtanPresentationContracts: Valtan cinematic "
				"camera document did not load: "
			 << Status << '\n';
		return false;
	}

	string Serialized;
	Client::CValtanCinematicCameraDocument RoundTripped;

	if (!Require(Document.Serialize_Text(Serialized, Status), "camera document did not serialize") ||
		!Require(
			Client::CValtanCinematicCameraDocument::Parse_Text(Serialized, Encounter, RoundTripped, Status),
			"serialized camera document did not strict-reparse") ||
		!Require(
			Document.Get_EncounterId() == RoundTripped.Get_EncounterId() &&
				Document.Get_Cues().size() == RoundTripped.Get_Cues().size() &&
				Document.Has_DeathCue() == RoundTripped.Has_DeathCue(),
			"camera v6 root/cue/death shape changed on roundtrip"))
	{
		return false;
	}

	for (size_t Index = 0u; Index < Document.Get_Cues().size(); ++Index)
	{
		if (!Require(
				EqualCameraCue(Document.Get_Cues()[Index], RoundTripped.Get_Cues()[Index]),
				"camera cue semantics changed on roundtrip"))
		{
			return false;
		}
	}

	if (Document.Has_DeathCue() && !Require(
									   EqualCameraCue(*Document.Find_DeathCue(), *RoundTripped.Find_DeathCue()),
									   "camera death cue semantics changed on roundtrip"))
	{
		return false;
	}

	string ReSerialized;

	if (!Require(
			RoundTripped.Serialize_Text(ReSerialized, Status) && Serialized == ReSerialized,
			"camera canonical serialization is not idempotent"))
	{
		return false;
	}

	/* v6 adds stable scene IDs and product path interpolation. Any older
		   header and the retired skyCues payload must both fail before replacing
		   a ready target. */
	string LegacyV4 = Serialized;
	const size_t VersionOffset = LegacyV4.find("\"formatVersion\": 6");

	if (!Require(string::npos != VersionOffset, "camera v6 serialization omitted its version"))
	{
		return false;
	}

	LegacyV4.replace(VersionOffset, string("\"formatVersion\": 6").size(), "\"formatVersion\": 5");

	const size_t ReadyCueCount = RoundTripped.Get_Cues().size();

	if (!Require(
			!Client::CValtanCinematicCameraDocument::Parse_Text(LegacyV4, Encounter, RoundTripped, Status),
			"legacy camera formatVersion 5 was admitted") ||
		!Require(
			RoundTripped.Is_Ready() && RoundTripped.Get_Cues().size() == ReadyCueCount,
			"rejected legacy camera document replaced the ready target"))
	{
		return false;
	}

	string FloatingVersion = Serialized;
	const size_t FloatingVersionOffset = FloatingVersion.find("\"formatVersion\": 6");
	FloatingVersion.replace(FloatingVersionOffset, string("\"formatVersion\": 6").size(), "\"formatVersion\": 6.0");

	if (!Require(
			!Client::CValtanCinematicCameraDocument::Parse_Text(FloatingVersion, Encounter, RoundTripped, Status),
			"floating-point token was admitted for an integer camera field") ||
		!Require(
			RoundTripped.Is_Ready() && RoundTripped.Get_Cues().size() == ReadyCueCount,
			"rejected floating camera integer replaced the ready target"))
	{
		return false;
	}

	string NullDeathCue = Serialized;
	const size_t NullDeathOffset = NullDeathCue.find("  \"deathCue\":");
	const size_t NullDeathColon = NullDeathCue.find(':', NullDeathOffset);
	const size_t NullDeathRootClose = NullDeathCue.rfind("\n}");

	if (!Require(
			string::npos != NullDeathOffset && string::npos != NullDeathColon && string::npos != NullDeathRootClose &&
				NullDeathColon < NullDeathRootClose,
			"camera v6 serialization cannot stage a null deathCue test"))
	{
		return false;
	}

	NullDeathCue.replace(NullDeathColon + 1u, NullDeathRootClose - (NullDeathColon + 1u), " null");

	if (!Require(
			!Client::CValtanCinematicCameraDocument::Parse_Text(NullDeathCue, Encounter, RoundTripped, Status),
			"null deathCue was admitted instead of an object") ||
		!Require(
			RoundTripped.Is_Ready() && RoundTripped.Get_Cues().size() == ReadyCueCount,
			"rejected null deathCue replaced the ready camera target"))
	{
		return false;
	}

	string RetiredSkyPayload = Serialized;
	const size_t DeathOffset = RetiredSkyPayload.find("  \"deathCue\":");

	if (!Require(string::npos != DeathOffset, "camera v6 serialization omitted deathCue"))
	{
		return false;
	}

	RetiredSkyPayload.insert(DeathOffset, "  \"skyCues\": [],\n");

	if (!Require(
			!Client::CValtanCinematicCameraDocument::Parse_Text(RetiredSkyPayload, Encounter, RoundTripped, Status),
			"retired skyCues payload was admitted by camera v6") ||
		!Require(
			RoundTripped.Is_Ready() && RoundTripped.Get_Cues().size() == ReadyCueCount,
			"rejected sky payload replaced the ready camera target"))
	{
		return false;
	}

	vector<Client::VALTAN_CINEMATIC_CAMERA_CUE> InvalidIdDraft = Document.Get_Cues();
	InvalidIdDraft.front().strCueId = "camera cue with spaces";
	Client::CValtanCinematicCameraDocument RejectedDraft;
	string RejectedText;

	if (!Require(
			!Document.Stage_CameraDraft(
				InvalidIdDraft,
				Document.Has_DeathCue(),
				Document.Has_DeathCue() ? *Document.Find_DeathCue() : Client::VALTAN_CINEMATIC_CAMERA_CUE{},
				Encounter,
				RejectedDraft,
				RejectedText,
				Status),
			"unstable camera cue ID was admitted by authoring validation") ||
		!Require(
			Document.Is_Ready() && !Document.Get_Cues().empty(),
			"rejected camera draft replaced the loaded document"))
	{
		return false;
	}

	vector<Client::VALTAN_CINEMATIC_CAMERA_CUE> DuplicateSceneDraft = Document.Get_Cues();
	DuplicateSceneDraft[1u].Keyframes.front().strSceneId = DuplicateSceneDraft.front().Keyframes.front().strSceneId;

	if (!Require(
			!Document.Stage_CameraDraft(
				DuplicateSceneDraft,
				Document.Has_DeathCue(),
				Document.Has_DeathCue() ? *Document.Find_DeathCue() : Client::VALTAN_CINEMATIC_CAMERA_CUE{},
				Encounter,
				RejectedDraft,
				RejectedText,
				Status),
			"duplicate stable camera scene ID was admitted") ||
		!Require(
			Document.Is_Ready() && !Document.Get_Cues().empty(),
			"rejected duplicate scene draft replaced the loaded document"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_CUE DuplicateDeathCue = *Document.Find_DeathCue();
	DuplicateDeathCue.strCueId = Document.Get_Cues().front().strCueId;

	if (!Require(
			!Document.Stage_CameraDraft(
				Document.Get_Cues(),
				true,
				DuplicateDeathCue,
				Encounter,
				RejectedDraft,
				RejectedText,
				Status),
			"death cue ID duplicated a normal camera cue ID") ||
		!Require(
			Document.Is_Ready() && !Document.Get_Cues().empty(),
			"rejected duplicate death cue replaced the loaded document"))
	{
		return false;
	}

	vector<Client::VALTAN_CINEMATIC_CAMERA_CUE> InvalidTransitionDraft = Document.Get_Cues();
	const auto InvalidTransition = ranges::find(
		InvalidTransitionDraft,
		"camera.valtan.arena-break-109.recovery",
		&Client::VALTAN_CINEMATIC_CAMERA_CUE::strCueId);

	if (!Require(
			InvalidTransitionDraft.end() != InvalidTransition,
			"109 recovery cue is missing from transition validation"))
	{
		return false;
	}

	InvalidTransition->iTransitionInMs = InvalidTransition->iDurationMs + 1u;

	if (!Require(
			!Document.Stage_CameraDraft(
				InvalidTransitionDraft,
				Document.Has_DeathCue(),
				Document.Has_DeathCue() ? *Document.Find_DeathCue() : Client::VALTAN_CINEMATIC_CAMERA_CUE{},
				Encounter,
				RejectedDraft,
				RejectedText,
				Status),
			"camera entry transition longer than its cue was admitted") ||
		!Require(
			Document.Is_Ready() && !Document.Get_Cues().empty(),
			"rejected transition draft replaced the loaded document"))
	{
		return false;
	}

	vector<Client::VALTAN_CINEMATIC_CAMERA_CUE> InvalidExitTransitionDraft = Document.Get_Cues();
	const auto InvalidExitTransition = ranges::find(
		InvalidExitTransitionDraft,
		"camera.valtan.arena-break-109.recovery",
		&Client::VALTAN_CINEMATIC_CAMERA_CUE::strCueId);

	if (!Require(
			InvalidExitTransitionDraft.end() != InvalidExitTransition,
			"109 recovery cue is missing from exit transition validation"))
	{
		return false;
	}

	InvalidExitTransition->iTransitionOutMs = Client::VALTAN_CINEMATIC_CAMERA_CUE::MAX_TRANSITION_IN_MS + 1u;

	if (!Require(
			!Document.Stage_CameraDraft(
				InvalidExitTransitionDraft,
				Document.Has_DeathCue(),
				Document.Has_DeathCue() ? *Document.Find_DeathCue() : Client::VALTAN_CINEMATIC_CAMERA_CUE{},
				Encounter,
				RejectedDraft,
				RejectedText,
				Status),
			"over-bound camera exit transition was admitted") ||
		!Require(
			Document.Is_Ready() && !Document.Get_Cues().empty(),
			"rejected exit transition draft replaced the loaded document"))
	{
		return false;
	}

	const set<string> ExpectedCameraStages = {"TAKEOFF", "YELLOW_ZONE"};
	set<string> CameraStages;
	bool AllCameraCuesTrackBossXZ = true;

	for (const Client::VALTAN_CINEMATIC_CAMERA_CUE& Cue : Document.Get_Cues())
	{
		if ("VALTAN_FOUR_PILLARS_105" != Cue.strPatternId)
		{
			continue;
		}

		CameraStages.insert(Cue.strStageId);
		AllCameraCuesTrackBossXZ =
			AllCameraCuesTrackBossXZ && Client::VALTAN_CINEMATIC_TRACKING_MODE::BOSS_XZ == Cue.eTrackingMode;
	}

	if (!Require(ExpectedCameraStages == CameraStages, "100-bar camera stages are not exactly TAKEOFF,YELLOW_ZONE") ||
		!Require(AllCameraCuesTrackBossXZ, "a 100-bar camera stage is not boss-XZ tracked"))
	{
		return false;
	}

	const Client::VALTAN_CINEMATIC_CAMERA_CUE* TrackingCue =
		Find_CueById(Document, "camera.valtan.four-pillars-105.takeoff");
	const Client::VALTAN_CINEMATIC_CAMERA_CUE* WorldCue =
		Find_CueById(Document, "camera.valtan.arena-break-109.takeoff");
	const Client::VALTAN_CINEMATIC_CAMERA_CUE* SplineCue = Find_CueById(Document, "camera.valtan.arena-break-109.drop");
	const Client::VALTAN_CINEMATIC_CAMERA_CUE* BossFacingCue =
		Find_CueById(Document, "camera.valtan.arena-break-109.wide-reveal");
	const Client::VALTAN_CINEMATIC_CAMERA_CUE* PlayerBossCue =
		Find_CueById(Document, "camera.valtan.arena-break-109.recovery");
	const Client::VALTAN_CINEMATIC_CAMERA_CUE* PizzaLandingCue =
		Find_CueById(Document, "camera.valtan.six-pizza-106.landing");
	const Client::VALTAN_CINEMATIC_CAMERA_CUE* EntranceEstablishCue =
		Find_CueById(Document, "camera.valtan.entrance.establish");

	// 100줄은 보스 수평 이동을 따른다. 벽 파괴와 포효는 원본에 이미 월드 위치가 들어 있다.
	if (!Require(
			nullptr != TrackingCue && nullptr != WorldCue && nullptr != SplineCue && nullptr != BossFacingCue &&
				nullptr != PlayerBossCue && nullptr != EntranceEstablishCue,
			"required Valtan camera cues are missing") ||
		!Require(
			Client::VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR == EntranceEstablishCue->eInterpolation &&
				Client::VALTAN_CINEMATIC_CAMERA_EASING::LINEAR == EntranceEstablishCue->eEasing,
			"source entrance camera must preserve sampled linear time") ||
		!Require(
			Client::VALTAN_CINEMATIC_TRACKING_MODE::BOSS_XZ == TrackingCue->eTrackingMode,
			"100-bar camera cue is not boss-XZ tracked") ||
		!Require(
			Client::VALTAN_CINEMATIC_TRACKING_MODE::WORLD == WorldCue->eTrackingMode,
			"legacy 109 camera cue stopped being world-space") ||
		!Require(
			BossFacingCue->strPatternId == "VALTAN_ARENA_BREAK_109" && BossFacingCue->strStageId == "WIDE_REVEAL" &&
				Is_SourceWorldCurve(*BossFacingCue, 2300u, 63u),
			"109 wide reveal lost the WORLD source500..2800 curve") ||
		!Require(
			PlayerBossCue->strPatternId == "VALTAN_ARENA_BREAK_109" && PlayerBossCue->strStageId == "RECOVERY" &&
				Is_SourceWorldCurve(*PlayerBossCue, 2700u, 28u),
			"109 recovery lost the WORLD source2800..5500 curve") ||
		!Require(
			nullptr == PizzaLandingCue &&
				nullptr ==
					Document.Find_Cue("VALTAN_SIX_PIZZA_106", 2u, "valtan.sequence.center-six-pizza-charge.step-03") &&
				2 == ranges::count(
						 Document.Get_Cues(),
						 "VALTAN_SIX_PIZZA_106",
						 &Client::VALTAN_CINEMATIC_CAMERA_CUE::strPatternId),
			"Six Pizza must retain only its two source wall-break camera stages"))
	{
		return false;
	}

	const auto* SourceImpactHold = Find_CueById(Document, "camera.valtan.arena-break-109.impact-hold");
	const auto SameSourcePose = [](const auto& Left, const auto& Right)
	{
		return NearlyEqualPosition(Left.vEye, Right.vEye) && NearlyEqualPosition(Left.vLookAt, Right.vLookAt) &&
			   Left.hasUp && Right.hasUp && NearlyEqualPosition(Left.vUp, Right.vUp) &&
			   NearlyEqual(Left.fFovYDegrees, Right.fFovYDegrees);
	};

	if (!Require(
			SourceImpactHold && SourceImpactHold->strPatternId == "VALTAN_ARENA_BREAK_109" &&
				SourceImpactHold->strStageId == "IMPACT_HOLD" && Is_SourceWorldCurve(*SourceImpactHold, 1100u, 17u) &&
				VerifySourceCut(*SourceImpactHold, 600u, true) &&
				SameSourcePose(SourceImpactHold->Keyframes.back(), BossFacingCue->Keyframes.front()) &&
				SameSourcePose(BossFacingCue->Keyframes.back(), PlayerBossCue->Keyframes.front()) &&
				NearlyEqualPosition(
					PlayerBossCue->Keyframes.back().vEye,
					float3_t(124.475091f, 57.684300f, -89.673707f)),
			"original SCENE02A/52 camera joins, roll, or 5500ms endpoint drifted"))
	{
		return false;
	}

	for (const auto* Cue : {SourceImpactHold, BossFacingCue, PlayerBossCue})
	{
		if (!Require(
				std::all_of(Cue->Keyframes.begin(), Cue->Keyframes.end(), Has_CameraUpVector),
				"phase2 source camera lost its original roll"))
		{
			return false;
		}
	}

	// 포효 카메라는 5000ms에 끝난다. 남은 배우와 효과 재생 시간을 카메라로 늘리지 않는다.
	const auto* RoarStart = Find_CueById(Document, "camera.valtan.source.wall-break.step-04");
	const auto* RoarEnd = Find_CueById(Document, "camera.valtan.source.wall-break.step-05");

	if (!Require(
			RoarStart && RoarStart->strPatternId == "VALTAN_SIX_PIZZA_106" && RoarStart->strStageId == "STEP_04" &&
				Is_SourceWorldCurve(*RoarStart, 2800u, 464u) && VerifySourceCut(*RoarStart, 1461u, false),
			"roar source0..2800 curve or Director cut changed") ||
		!Require(
			RoarEnd && RoarEnd->strPatternId == "VALTAN_SIX_PIZZA_106" && RoarEnd->strStageId == "STEP_05" &&
				Is_SourceWorldCurve(*RoarEnd, 2200u, 200u) && VerifySourceCut(*RoarEnd, 821u, false),
			"roar source2800..5000 curve or Director cut changed"))
	{
		return false;
	}

	const auto& LastRoarStart = RoarStart->Keyframes.back();
	const auto& FirstRoarEnd = RoarEnd->Keyframes.front();

	if (!Require(
			NearlyEqualPosition(LastRoarStart.vEye, FirstRoarEnd.vEye) &&
				NearlyEqualPosition(LastRoarStart.vLookAt, FirstRoarEnd.vLookAt) &&
				NearlyEqual(LastRoarStart.fFovYDegrees, FirstRoarEnd.fFovYDegrees),
			"roar camera jumped between the two stages at source2800"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_CUE CatmullCue = *SplineCue;
	CatmullCue.eInterpolation = Client::VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM;
	Client::VALTAN_CINEMATIC_CAMERA_POSE CatmullStart{};
	Client::VALTAN_CINEMATIC_CAMERA_POSE CatmullMiddle{};
	Client::VALTAN_CINEMATIC_CAMERA_POSE CatmullEnd{};

	// 판단 3. 키가 셋 이상인 곡선의 시작·0.215초·마지막 시각을 차례로 실제 샘플러에 넣는다. 앞 단계가 실패하면 남은 시각을 평가하지 않는다.
	//   눈과 주시점이 양 끝의 저작 키와 같고 중간 위치가 유한해야 Catmull-Rom 표본을 인정한다. 샘플이 생성돼도 좌표가 다르면 실패한다.
	if (!Require(
			CatmullCue.Keyframes.size() >= 3u &&
				Client::CValtanCinematicCameraController::Sample_Cue(CatmullCue, 0.f, CatmullStart) &&
				Client::CValtanCinematicCameraController::Sample_Cue(CatmullCue, 0.215f, CatmullMiddle) &&
				Client::CValtanCinematicCameraController::Sample_Cue(
					CatmullCue,
					static_cast<f32_t>(CatmullCue.iDurationMs) * 0.001f,
					CatmullEnd),
			"Catmull-Rom product sampler rejected a valid camera curve") ||
		!Require(
			NearlyEqualPosition(CatmullStart.vEye, CatmullCue.Keyframes.front().vEye) &&
				NearlyEqualPosition(CatmullStart.vLookAt, CatmullCue.Keyframes.front().vLookAt) &&
				NearlyEqualPosition(CatmullEnd.vEye, CatmullCue.Keyframes.back().vEye) &&
				NearlyEqualPosition(CatmullEnd.vLookAt, CatmullCue.Keyframes.back().vLookAt) &&
				std::isfinite(CatmullMiddle.vEye.x) && std::isfinite(CatmullMiddle.vLookAt.z),
			"Catmull-Rom camera endpoints or middle sample drifted"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_CUE CrossingSpline{};
	CrossingSpline.iDurationMs = 3000u;
	CrossingSpline.eInterpolation = Client::VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM;
	CrossingSpline.eEasing = Client::VALTAN_CINEMATIC_CAMERA_EASING::LINEAR;
	CrossingSpline.Keyframes = {
		{"camera.test.scene.0", 0u, float3_t(0.f, 0.f, 0.f), float3_t(0.f, 0.f, 1.f), 60.f},
		{"camera.test.scene.1", 1000u, float3_t(0.f, 0.f, 0.f), float3_t(0.f, 0.f, 1.f), 60.f},
		{"camera.test.scene.2", 2000u, float3_t(0.f, 0.f, 0.f), float3_t(0.f, 0.f, 1.f), 60.f},
		{"camera.test.scene.3", 3000u, float3_t(0.f, 0.f, 0.f), float3_t(0.f, 0.f, 17.f), 60.f}};
	Client::VALTAN_CINEMATIC_CAMERA_POSE CrossingPose{};

	if (!Require(
			Client::CValtanCinematicCameraController::Sample_Cue(CrossingSpline, 1.5f, CrossingPose) &&
				NearlyEqual(CrossingPose.vLookAt.z, 1.f),
			"invalid Catmull Eye/LookAt crossing did not fall back to its linear segment"))
	{
		return false;
	}

	const auto BuildInput =
		[](const Client::VALTAN_CINEMATIC_CAMERA_CUE& Cue, const float3_t& BossPosition, const uint32_t ServerTick)
	{
		Client::VALTAN_CINEMATIC_CAMERA_INPUT Input{};
		Input.isValid = true;
		Input.iNetEntityId = 91u;
		Input.iServerTick = ServerTick;
		Input.strPatternId = Cue.strPatternId;
		Input.strStageId = Cue.strStageId;
		Input.strStageActionId = Cue.strStageActionId;
		Input.iPatternSequence = 7u;
		Input.iStageIndex = Cue.iStageIndex;
		Input.iActionStartTick = ServerTick;
		Input.vBossPosition = BossPosition;
		Input.fBossYawDegrees = 0.f;
		Input.hasLocalPlayerPosition = true;
		Input.vLocalPlayerPosition = float3_t(BossPosition.x, BossPosition.y, BossPosition.z - 8.f);
		return Input;
	};
	const float3_t Origin = TrackingCue->vTrackingOrigin;
	const float3_t ShiftedBoss(Origin.x + 10.f, Origin.y + 46.f, Origin.z - 7.f);
	Client::CValtanCinematicCameraController BaseController;
	Client::CValtanCinematicCameraController ShiftedController;
	Client::VALTAN_CINEMATIC_CAMERA_POSE BasePose{};
	Client::VALTAN_CINEMATIC_CAMERA_POSE ShiftedPose{};
	const Client::VALTAN_CINEMATIC_CAMERA_INPUT BaseInput = BuildInput(*TrackingCue, Origin, 300u);
	const Client::VALTAN_CINEMATIC_CAMERA_INPUT ShiftedInput = BuildInput(*TrackingCue, ShiftedBoss, 300u);

	/* Product playback advances on every render frame.  A delayed 0.5-second
		   Server snapshot may correct the clock rate, but must never snap the
		   camera backwards to that quantized authoritative sample. */
	Client::CValtanCinematicCameraController ContinuousClockController;
	Client::VALTAN_CINEMATIC_CAMERA_INPUT ContinuousClockInput =
		BuildInput(*EntranceEstablishCue, EntranceEstablishCue->vTrackingOrigin, 1000u);
	Client::VALTAN_CINEMATIC_CAMERA_POSE ContinuousClockPose{};

	if (!Require(
			ContinuousClockController.Initialize(&Document, Encounter.Get_FixedTickHz()) &&
				ContinuousClockController.Update(ContinuousClockInput, 0.f, ContinuousClockPose),
			"entrance continuous render clock did not initialize"))
	{
		return false;
	}

	for (uint32_t Frame = 0u; Frame < 40u; ++Frame)
	{
		if (!ContinuousClockController.Update(ContinuousClockInput, 0.016f, ContinuousClockPose))
		{
			return false;
		}
	}

	const f32_t BeforeDelayedSnapshot = ContinuousClockController.Get_ElapsedSeconds();
	ContinuousClockInput.iServerTick += Encounter.Get_FixedTickHz() / 2u;

	if (!Require(
			ContinuousClockController.Update(ContinuousClockInput, 0.016f, ContinuousClockPose) &&
				ContinuousClockController.Get_ElapsedSeconds() > BeforeDelayedSnapshot,
			"a delayed Server snapshot quantized the entrance camera backwards"))
	{
		return false;
	}

	// 판단 4. 기준/이동 컨트롤러를 모두 초기화한 뒤 같은 0초에서 두 장면 자세를 계산한다. 중간 실패 시 이미 초기화하거나 갱신한 컨트롤러는 그 상태다.
	//   보스 XZ 추적에서는 눈·주시점 모두 X가 +10, Z가 -7이어야 하고 Y는 같아야 한다. 어느 차이가 다르면 추적 회귀로 종료한다.
	if (!Require(
			BaseController.Initialize(&Document, Encounter.Get_FixedTickHz()) &&
				ShiftedController.Initialize(&Document, Encounter.Get_FixedTickHz()),
			"camera tracking controllers did not initialize") ||
		!Require(
			BaseController.Update(BaseInput, 0.f, BasePose) && ShiftedController.Update(ShiftedInput, 0.f, ShiftedPose),
			"100-bar tracked camera pose did not resolve") ||
		!Require(
			NearlyEqual(ShiftedPose.vEye.x - BasePose.vEye.x, 10.f) &&
				NearlyEqual(ShiftedPose.vEye.y, BasePose.vEye.y) &&
				NearlyEqual(ShiftedPose.vEye.z - BasePose.vEye.z, -7.f) &&
				NearlyEqual(ShiftedPose.vLookAt.x - BasePose.vLookAt.x, 10.f) &&
				NearlyEqual(ShiftedPose.vLookAt.y, BasePose.vLookAt.y) &&
				NearlyEqual(ShiftedPose.vLookAt.z - BasePose.vLookAt.z, -7.f),
			"boss-XZ camera tracking changed Y or lost horizontal displacement"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_POSE ToolSample{};

	// 판단 5. 도구가 쓰는 공용 샘플러로 0초 자세를 얻어 제품의 기준 눈·주시점·FOV와 먼저 맞춘다.
	//   그 자세에 이동된 보스의 추적을 적용한 뒤 제품 재생의 이동 결과와 다시 대조한다. 앞의 샘플이나 비교가 실패하면 추적 적용은 생략한다.
	if (!Require(
			Client::CValtanCinematicCameraController::Sample_Cue(*TrackingCue, 0.f, ToolSample),
			"public product camera sampler rejected the tool clock") ||
		!Require(
			NearlyEqualPosition(ToolSample.vEye, BasePose.vEye) &&
				NearlyEqualPosition(ToolSample.vLookAt, BasePose.vLookAt) &&
				NearlyEqual(ToolSample.fFovYDegrees, BasePose.fFovYDegrees),
			"Camera Tool sampler diverged from product base pose") ||
		!Require(
			Client::CValtanCinematicCameraController::Apply_CueTracking(*TrackingCue, ShiftedInput, ToolSample),
			"Camera Tool actor-tracking seam rejected the replicated frame") ||
		!Require(
			NearlyEqualPosition(ToolSample.vEye, ShiftedPose.vEye) &&
				NearlyEqualPosition(ToolSample.vLookAt, ShiftedPose.vLookAt) &&
				NearlyEqual(ToolSample.fFovYDegrees, ShiftedPose.fFovYDegrees),
			"Camera Tool actor-tracking sample diverged from product playback"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_POSE BossXzRoundTrip{};

	// 판단 6. 원본을 샘플링하고 BOSS_XZ 추적을 적용한 다음 같은 입력으로 제거한다. 앞 단계가 실패하면 변환을 더 진행하지 않는다.
	//   되돌린 눈과 주시점이 첫 저작 키와 일치해야 캡처 역변환이 맞다. 마지막 비교 실패는 왕복을 실제로 수행한 뒤의 불일치다.
	if (!Require(
			Client::CValtanCinematicCameraController::Sample_Cue(*TrackingCue, 0.f, BossXzRoundTrip) &&
				Client::CValtanCinematicCameraController::Apply_CueTracking(
					*TrackingCue,
					ShiftedInput,
					BossXzRoundTrip) &&
				Client::CValtanCinematicCameraController::Remove_CueTracking(
					*TrackingCue,
					ShiftedInput,
					BossXzRoundTrip),
			"BOSS_XZ tracking roundtrip failed") ||
		!Require(
			NearlyEqualPosition(BossXzRoundTrip.vEye, TrackingCue->Keyframes.front().vEye) &&
				NearlyEqualPosition(BossXzRoundTrip.vLookAt, TrackingCue->Keyframes.front().vLookAt),
			"BOSS_XZ capture inverse did not restore authored coordinates"))
	{
		return false;
	}

	Client::CValtanCinematicCameraController WorldBaseController;
	Client::CValtanCinematicCameraController WorldShiftedController;
	Client::VALTAN_CINEMATIC_CAMERA_POSE WorldBasePose{};
	Client::VALTAN_CINEMATIC_CAMERA_POSE WorldShiftedPose{};
	Client::VALTAN_CINEMATIC_CAMERA_INPUT WorldBaseInput = BuildInput(*WorldCue, Origin, 400u);
	Client::VALTAN_CINEMATIC_CAMERA_INPUT WorldShiftedInput = BuildInput(*WorldCue, ShiftedBoss, 400u);

	if (!Require(
			WorldBaseController.Initialize(&Document, Encounter.Get_FixedTickHz()) &&
				WorldShiftedController.Initialize(&Document, Encounter.Get_FixedTickHz()) &&
				WorldBaseController.Update(WorldBaseInput, 0.f, WorldBasePose) &&
				WorldShiftedController.Update(WorldShiftedInput, 0.f, WorldShiftedPose),
			"legacy world-space camera poses did not resolve") ||
		!Require(
			NearlyEqualPosition(WorldBasePose.vEye, WorldShiftedPose.vEye) &&
				NearlyEqualPosition(WorldBasePose.vLookAt, WorldShiftedPose.vLookAt),
			"legacy world-space camera moved with the boss"))
	{
		return false;
	}

	// 실제 WORLD 카메라의 무전환 설정과 별개로 방향 추적·플레이어 기준·400ms 전환을 검사한다.
	vector<Client::VALTAN_CINEMATIC_CAMERA_CUE> ModeCues = Document.Get_Cues();

	for (auto& Cue : ModeCues)
	{
		if (Cue.strCueId == BossFacingCue->strCueId)
		{
			Cue.eTrackingMode = Client::VALTAN_CINEMATIC_TRACKING_MODE::BOSS_FACING;
			Cue.vTrackingOrigin = float3_t(156.03f, 22.99751f, -122.06f);
			Cue.iTransitionInMs = 250u;
			Cue.eEasing = Client::VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP;
			Cue.Keyframes = {
				{"camera.test.facing.0", 0u, float3_t(156.03f, 61.f, -88.06f), float3_t(156.03f, 23.f, -122.06f), 60.f},
				{"camera.test.facing.1",
				 Cue.iDurationMs,
				 float3_t(156.03f, 65.f, -82.06f),
				 float3_t(156.03f, 23.f, -122.06f),
				 62.f}};
		}
		else if (Cue.strCueId == PlayerBossCue->strCueId)
		{
			Cue.eTrackingMode = Client::VALTAN_CINEMATIC_TRACKING_MODE::PLAYER_BOSS_FRAME;
			Cue.iTransitionInMs = 400u;
			Cue.iTransitionOutMs = 400u;
			Cue.vTrackingOrigin = float3_t(0.f, 0.f, 0.f);
			Cue.eEasing = Client::VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP;
			Cue.Keyframes = {
				{"camera.test.player-boss.0", 0u, float3_t(0.f, 14.f, -22.f), float3_t(0.f, 2.5f, 0.f), 62.f},
				{"camera.test.player-boss.1",
				 Cue.iDurationMs,
				 float3_t(.4f, 8.f, -10.f),
				 float3_t(0.f, 2.f, 1.5f),
				 62.f}};
		}
	}

	Client::CValtanCinematicCameraDocument ModeDocument;
	string ModeText;

	if (!Require(
			Document.Stage_CameraDraft(
				ModeCues,
				Document.Has_DeathCue(),
				Document.Has_DeathCue() ? *Document.Find_DeathCue() : Client::VALTAN_CINEMATIC_CAMERA_CUE{},
				Encounter,
				ModeDocument,
				ModeText,
				Status),
			"independent tracking-mode camera fixtures were not admitted"))
	{
		return false;
	}

	BossFacingCue = Find_CueById(ModeDocument, "camera.valtan.arena-break-109.wide-reveal");
	PlayerBossCue = Find_CueById(ModeDocument, "camera.valtan.arena-break-109.recovery");
	Client::CValtanCinematicCameraController FacingBaseController;
	Client::CValtanCinematicCameraController FacingRotatedController;
	Client::VALTAN_CINEMATIC_CAMERA_POSE FacingBasePose{};
	Client::VALTAN_CINEMATIC_CAMERA_POSE FacingRotatedPose{};
	Client::VALTAN_CINEMATIC_CAMERA_INPUT FacingBaseInput =
		BuildInput(*BossFacingCue, BossFacingCue->vTrackingOrigin, 500u);
	Client::VALTAN_CINEMATIC_CAMERA_INPUT FacingRotatedInput = FacingBaseInput;
	FacingRotatedInput.fBossYawDegrees = 90.f;

	// 판단 7. 기본·회전 보스 컨트롤러를 준비한 뒤 각각의 보스 방향에서 첫 자세를 만든다. 하나라도 실패하면 회전 오프셋 비교를 생략한다.
	//   기준 눈이 첫 키와 같고 회전 위치에서 X/Z가 기준 오프셋의 Z/-X로 바뀌어야 한다. 보스 위치만 따라가고 방향을 빠뜨린 경우를 구별한다.
	if (!Require(
			FacingBaseController.Initialize(&ModeDocument, Encounter.Get_FixedTickHz()) &&
				FacingRotatedController.Initialize(&ModeDocument, Encounter.Get_FixedTickHz()) &&
				FacingBaseController.Update(FacingBaseInput, 0.f, FacingBasePose) &&
				FacingRotatedController.Update(FacingRotatedInput, 0.f, FacingRotatedPose),
			"boss-facing camera poses did not resolve") ||
		!Require(
			NearlyEqualPosition(FacingBasePose.vEye, BossFacingCue->Keyframes.front().vEye) &&
				NearlyEqual(
					FacingRotatedPose.vEye.x - FacingRotatedInput.vBossPosition.x,
					FacingBasePose.vEye.z - BossFacingCue->vTrackingOrigin.z) &&
				NearlyEqual(
					FacingRotatedPose.vEye.z - FacingRotatedInput.vBossPosition.z,
					-(FacingBasePose.vEye.x - BossFacingCue->vTrackingOrigin.x)),
			"boss-facing camera did not rotate authored offsets by boss yaw"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_POSE BossFacingRoundTrip{};

	// 판단 8. 첫 키를 샘플링해 회전된 보스 추적을 적용한 뒤 제거한다. 같은 출력 자세가 각 변환의 입력이 된다.
	//   되돌린 눈과 주시점이 원래 키와 같은지 확인한다. 도중에 실패하면 다음 변환은 생략하고, 적용한 이전 변환까지 자동으로 복구하지 않는다.
	if (!Require(
			Client::CValtanCinematicCameraController::Sample_Cue(*BossFacingCue, 0.f, BossFacingRoundTrip) &&
				Client::CValtanCinematicCameraController::Apply_CueTracking(
					*BossFacingCue,
					FacingRotatedInput,
					BossFacingRoundTrip) &&
				Client::CValtanCinematicCameraController::Remove_CueTracking(
					*BossFacingCue,
					FacingRotatedInput,
					BossFacingRoundTrip),
			"BOSS_FACING tracking roundtrip failed") ||
		!Require(
			NearlyEqualPosition(BossFacingRoundTrip.vEye, BossFacingCue->Keyframes.front().vEye) &&
				NearlyEqualPosition(BossFacingRoundTrip.vLookAt, BossFacingCue->Keyframes.front().vLookAt),
			"BOSS_FACING capture inverse drifted authored coordinates"))
	{
		return false;
	}

	Client::CValtanCinematicCameraController PlayerBossController;
	Client::VALTAN_CINEMATIC_CAMERA_POSE PlayerBossPose{};
	Client::VALTAN_CINEMATIC_CAMERA_INPUT PlayerBossInput = BuildInput(*PlayerBossCue, float3_t(10.f, 2.f, 0.f), 600u);
	PlayerBossInput.vLocalPlayerPosition = float3_t(-10.f, 1.f, 0.f);

	// 판단 9. 플레이어·보스 구도 컨트롤러를 초기화하고 실제 입력으로 자세를 만들 수 있어야 수치 확인을 시작한다.
	//   주시점 XZ는 두 배우의 중간이고 눈은 지정한 플레이어 쪽 거리와 보스보다 높은 위치를 가져야 한다. 한 조건이라도 틀리면 구도 보존 검증을 실패시킨다.
	if (!Require(
			PlayerBossController.Initialize(&ModeDocument, Encounter.Get_FixedTickHz()) &&
				PlayerBossController.Update(PlayerBossInput, 0.f, PlayerBossPose),
			"player-boss framed camera pose did not resolve") ||
		!Require(
			NearlyEqual(PlayerBossPose.vLookAt.x, 0.f) && NearlyEqual(PlayerBossPose.vLookAt.z, 0.f) &&
				PlayerBossPose.vEye.x < PlayerBossInput.vLocalPlayerPosition.x &&
				PlayerBossPose.vEye.y > PlayerBossInput.vBossPosition.y,
			"player-boss frame did not use midpoint, separation, and height"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_POSE PlayerBossRoundTrip{};

	// 판단 10. 플레이어·보스 구도로 첫 키를 추적 공간에 옮긴 뒤 같은 입력과 경로로 추적을 제거한다. 샘플 → 적용 → 제거 순서를 모두 통과해야 한다.
	//   다시 얻은 눈과 주시점이 원래 첫 키와 다르면 거리·높이 보정을 포함한 역변환이 틀렸다. 출력 자세는 중간 평가를 거친 상태다.
	if (!Require(
			Client::CValtanCinematicCameraController::Sample_Cue(*PlayerBossCue, 0.f, PlayerBossRoundTrip) &&
				Client::CValtanCinematicCameraController::Apply_CueTracking(
					*PlayerBossCue,
					PlayerBossInput,
					PlayerBossRoundTrip) &&
				Client::CValtanCinematicCameraController::Remove_CueTracking(
					*PlayerBossCue,
					PlayerBossInput,
					PlayerBossRoundTrip),
			"PLAYER_BOSS_FRAME tracking roundtrip failed") ||
		!Require(
			NearlyEqualPosition(PlayerBossRoundTrip.vEye, PlayerBossCue->Keyframes.front().vEye) &&
				NearlyEqualPosition(PlayerBossRoundTrip.vLookAt, PlayerBossCue->Keyframes.front().vLookAt),
			"PLAYER_BOSS_FRAME capture inverse drifted authored coordinates"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_POSE ToolPlayerBossPose{};

	// 판단 11. 도구의 기본 샘플을 얻은 뒤 실제 플레이어·보스 입력을 그 샘플에 적용한다. 두 호출 중 실패한 지점 이후는 실행하지 않는다.
	//   결과의 눈·주시점·FOV가 제품 컨트롤러 자세와 모두 같아야 한다. 대상 구도가 맞아 보여도 FOV만 달라지는 경우를 실패로 잡는다.
	if (!Require(
			Client::CValtanCinematicCameraController::Sample_Cue(*PlayerBossCue, 0.f, ToolPlayerBossPose) &&
				Client::CValtanCinematicCameraController::Apply_CueTracking(
					*PlayerBossCue,
					PlayerBossInput,
					ToolPlayerBossPose),
			"Camera Tool player/boss tracking sample did not resolve") ||
		!Require(
			NearlyEqualPosition(ToolPlayerBossPose.vEye, PlayerBossPose.vEye) &&
				NearlyEqualPosition(ToolPlayerBossPose.vLookAt, PlayerBossPose.vLookAt) &&
				NearlyEqual(ToolPlayerBossPose.fFovYDegrees, PlayerBossPose.fFovYDegrees),
			"Camera Tool PLAYER_BOSS_FRAME diverged from product playback"))
	{
		return false;
	}

	/* The explicit regression fixture changes from a boss-facing pose into the dynamic
		   player/boss frame. The first recovery frame must be the exact pose that
		   was actually output by the prior stage, then converge to the normally
		   sampled incoming pose within the authored bound. */
	const uint32_t FixedTickHz = Encounter.Get_FixedTickHz();
	const uint32_t OutgoingServerTick = 900u;
	Client::VALTAN_CINEMATIC_CAMERA_INPUT OutgoingInput =
		BuildInput(*BossFacingCue, BossFacingCue->vTrackingOrigin, OutgoingServerTick);

	OutgoingInput.iActionStartTick = OutgoingServerTick - FixedTickHz;
	OutgoingInput.fBossYawDegrees = 35.f;
	OutgoingInput.vLocalPlayerPosition = float3_t(
		BossFacingCue->vTrackingOrigin.x - 12.f,
		BossFacingCue->vTrackingOrigin.y,
		BossFacingCue->vTrackingOrigin.z - 8.f);
	Client::VALTAN_CINEMATIC_CAMERA_INPUT RecoveryStartInput =
		BuildInput(*PlayerBossCue, BossFacingCue->vTrackingOrigin, OutgoingServerTick + 1u);

	RecoveryStartInput.iPatternSequence = OutgoingInput.iPatternSequence;
	RecoveryStartInput.fBossYawDegrees = OutgoingInput.fBossYawDegrees;
	RecoveryStartInput.vLocalPlayerPosition = OutgoingInput.vLocalPlayerPosition;

	Client::CValtanCinematicCameraController TransitionController;
	Client::CValtanCinematicCameraController DirectStartController;
	Client::VALTAN_CINEMATIC_CAMERA_POSE OutgoingPose{};
	Client::VALTAN_CINEMATIC_CAMERA_POSE RecoveryStartPose{};
	Client::VALTAN_CINEMATIC_CAMERA_POSE DirectRecoveryStartPose{};

	// 판단 12. 전환 경로와 직접 시작 경로를 따로 초기화한다. 직전 자세와 회복 첫 자세가 실제로 달라야 좌표계 점프를 검사할 표본이 된다.
	//   그런 입력으로 회복 전환을 시작한 첫 프레임은 직전 눈·주시점·FOV를 보존해야 한다. 앞 검사에서 실패한 경우 뒤 컨트롤러 갱신을 실행하지 않는다.
	if (!Require(
			TransitionController.Initialize(&ModeDocument, FixedTickHz) &&
				DirectStartController.Initialize(&ModeDocument, FixedTickHz),
			"109 transition controllers did not initialize") ||
		!Require(
			TransitionController.Update(OutgoingInput, 0.f, OutgoingPose),
			"109 outgoing boss-facing pose did not resolve") ||
		!Require(
			DirectStartController.Update(RecoveryStartInput, 0.f, DirectRecoveryStartPose),
			"109 direct recovery pose did not resolve") ||
		!Require(
			!NearlyEqualPosition(OutgoingPose.vEye, DirectRecoveryStartPose.vEye),
			"109 transition fixture does not contain a coordinate-frame jump") ||
		!Require(
			TransitionController.Update(RecoveryStartInput, 0.f, RecoveryStartPose),
			"109 recovery transition did not start") ||
		!Require(
			NearlyEqualPosition(RecoveryStartPose.vEye, OutgoingPose.vEye) &&
				NearlyEqualPosition(RecoveryStartPose.vLookAt, OutgoingPose.vLookAt) &&
				NearlyEqual(RecoveryStartPose.fFovYDegrees, OutgoingPose.fFovYDegrees),
			"109 recovery first frame jumped away from the outgoing pose"))
	{
		return false;
	}

	const uint32_t HalfTransitionTicks = (std::max)(1u, (PlayerBossCue->iTransitionInMs * FixedTickHz) / 2000u);
	Client::VALTAN_CINEMATIC_CAMERA_INPUT RecoveryMidInput = RecoveryStartInput;
	RecoveryMidInput.iServerTick = RecoveryMidInput.iActionStartTick + HalfTransitionTicks;
	Client::CValtanCinematicCameraController DirectMidController;
	Client::VALTAN_CINEMATIC_CAMERA_POSE RecoveryMidPose{};
	Client::VALTAN_CINEMATIC_CAMERA_POSE DirectRecoveryMidPose{};

	if (!Require(
			DirectMidController.Initialize(&ModeDocument, FixedTickHz) &&
				TransitionController.Update(RecoveryMidInput, 0.f, RecoveryMidPose) &&
				DirectMidController.Update(RecoveryMidInput, 0.f, DirectRecoveryMidPose),
			"109 recovery midpoint did not resolve"))
	{
		return false;
	}

	const f32_t MidAgeSeconds = static_cast<f32_t>(HalfTransitionTicks) / static_cast<f32_t>(FixedTickHz);
	const f32_t RawMidAlpha =
		(std::clamp)(MidAgeSeconds / (static_cast<f32_t>(PlayerBossCue->iTransitionInMs) * 0.001f), 0.f, 1.f);
	const f32_t MidAlpha = RawMidAlpha * RawMidAlpha * (3.f - 2.f * RawMidAlpha);
	const auto BlendPosition = [](const float3_t& From, const float3_t& To, const f32_t Alpha)
	{
		return float3_t(
			From.x + (To.x - From.x) * Alpha,
			From.y + (To.y - From.y) * Alpha,
			From.z + (To.z - From.z) * Alpha);
	};
	const float3_t ExpectedMidEye = BlendPosition(OutgoingPose.vEye, DirectRecoveryMidPose.vEye, MidAlpha);
	const float3_t ExpectedMidLookAt = BlendPosition(OutgoingPose.vLookAt, DirectRecoveryMidPose.vLookAt, MidAlpha);
	const f32_t ExpectedMidFov =
		OutgoingPose.fFovYDegrees + (DirectRecoveryMidPose.fFovYDegrees - OutgoingPose.fFovYDegrees) * MidAlpha;

	if (!Require(
			RawMidAlpha > 0.f && RawMidAlpha < 1.f && NearlyEqualPosition(RecoveryMidPose.vEye, ExpectedMidEye) &&
				NearlyEqualPosition(RecoveryMidPose.vLookAt, ExpectedMidLookAt) &&
				NearlyEqual(RecoveryMidPose.fFovYDegrees, ExpectedMidFov),
			"109 recovery midpoint did not use the bounded outgoing-pose lerp"))
	{
		return false;
	}

	const uint32_t CompleteTransitionTicks = (PlayerBossCue->iTransitionInMs * FixedTickHz + 999u) / 1000u;
	Client::VALTAN_CINEMATIC_CAMERA_INPUT RecoveryCompleteInput = RecoveryStartInput;
	RecoveryCompleteInput.iServerTick = RecoveryCompleteInput.iActionStartTick + CompleteTransitionTicks;
	Client::CValtanCinematicCameraController DirectCompleteController;
	Client::VALTAN_CINEMATIC_CAMERA_POSE RecoveryCompletePose{};
	Client::VALTAN_CINEMATIC_CAMERA_POSE DirectRecoveryCompletePose{};

	// 판단 13. 직접 완료 컨트롤러를 초기화한 뒤 전환 경로와 직접 경로를 같은 회복 완료 시각으로 각각 갱신한다.
	//   두 결과의 눈·주시점·FOV가 모두 같으면 전환이 약속된 시간 안에 목표로 수렴한 것이다. 먼저 실패한 경로에서 이후 비교를 중지한다.
	if (!Require(
			DirectCompleteController.Initialize(&ModeDocument, FixedTickHz) &&
				TransitionController.Update(RecoveryCompleteInput, 0.f, RecoveryCompletePose) &&
				DirectCompleteController.Update(RecoveryCompleteInput, 0.f, DirectRecoveryCompletePose),
			"109 recovery transition completion did not resolve") ||
		!Require(
			NearlyEqualPosition(RecoveryCompletePose.vEye, DirectRecoveryCompletePose.vEye) &&
				NearlyEqualPosition(RecoveryCompletePose.vLookAt, DirectRecoveryCompletePose.vLookAt) &&
				NearlyEqual(RecoveryCompletePose.fFovYDegrees, DirectRecoveryCompletePose.fFovYDegrees),
			"109 recovery transition did not converge within its authored bound"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_INPUT RecoveryLastFrameInput = RecoveryCompleteInput;
	const uint32_t LastRecoveryTickOffset = (PlayerBossCue->iDurationMs * FixedTickHz - 1u) / 1000u;
	RecoveryLastFrameInput.iServerTick = RecoveryLastFrameInput.iActionStartTick + LastRecoveryTickOffset;
	Client::VALTAN_CINEMATIC_CAMERA_POSE RecoveryLastPose{};

	if (!Require(
			TransitionController.Update(RecoveryLastFrameInput, 0.f, RecoveryLastPose),
			"109 recovery last in-bound pose did not resolve"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_INPUT RecoveryEndedInput = RecoveryLastFrameInput;
	const uint32_t RecoveryEndTickOffset = (PlayerBossCue->iDurationMs * FixedTickHz + 999u) / 1000u;
	RecoveryEndedInput.iServerTick = RecoveryEndedInput.iActionStartTick + RecoveryEndTickOffset;
	Client::VALTAN_CINEMATIC_CAMERA_POSE IgnoredEndedPose{};

	if (!Require(
			!TransitionController.Update(RecoveryEndedInput, 0.f, IgnoredEndedPose) &&
				TransitionController.Is_ExitTransitionActive(),
			"109 recovery completion did not retain an exit handoff"))
	{
		return false;
	}

	const Client::VALTAN_CINEMATIC_CAMERA_POSE FollowPose{float3_t(18.f, 9.f, -6.f), float3_t(14.f, 3.f, 1.f), 60.f};
	Client::VALTAN_CINEMATIC_CAMERA_POSE ExitStartPose{};

	if (!Require(
			TransitionController.Update_ExitTransition(FollowPose, 0.f, ExitStartPose) &&
				NearlyEqualPosition(ExitStartPose.vEye, RecoveryLastPose.vEye) &&
				NearlyEqualPosition(ExitStartPose.vLookAt, RecoveryLastPose.vLookAt) &&
				NearlyEqual(ExitStartPose.fFovYDegrees, RecoveryLastPose.fFovYDegrees),
			"109 exit handoff did not begin at the actual outgoing pose"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_POSE ExitQuarterPose{};
	Client::VALTAN_CINEMATIC_CAMERA_POSE ExitMidPose{};

	if (!Require(
			TransitionController.Update_ExitTransition(FollowPose, 0.1f, ExitQuarterPose) &&
				TransitionController.Update_ExitTransition(FollowPose, 0.1f, ExitMidPose),
			"109 exit handoff midpoint did not resolve"))
	{
		return false;
	}

	Client::VALTAN_CINEMATIC_CAMERA_POSE ExpectedExitMidPose{};

	// 판단 14. 회복 마지막 자세와 일반 추적 자세 사이의 0.2초 값을 공용 제한시간 샘플러로 계산한다.
	//   그 호출이 성공한 뒤 실제 이탈 중간 프레임의 눈·주시점·FOV를 차례로 비교한다. 어느 값이라도 다르면 제품 인계가 공용 곡선을 벗어난 것으로 판정한다.
	if (!Require(
			Client::CValtanCinematicCameraController::Sample_BoundedTransition(
				RecoveryLastPose,
				FollowPose,
				PlayerBossCue->iTransitionOutMs,
				0.2f,
				ExpectedExitMidPose) &&
				NearlyEqualPosition(ExitMidPose.vEye, ExpectedExitMidPose.vEye) &&
				NearlyEqualPosition(ExitMidPose.vLookAt, ExpectedExitMidPose.vLookAt) &&
				NearlyEqual(ExitMidPose.fFovYDegrees, ExpectedExitMidPose.fFovYDegrees),
			"109 exit handoff midpoint left the bounded sampler"))
	{
		return false;
	}

	const Client::VALTAN_CINEMATIC_CAMERA_POSE MovedFollowPose{
		float3_t(20.f, 9.f, -4.f),
		float3_t(16.f, 3.f, 3.f),
		60.f};
	Client::VALTAN_CINEMATIC_CAMERA_POSE ExitThreeQuarterPose{};
	Client::VALTAN_CINEMATIC_CAMERA_POSE ExitCompletePose{};

	// 판단 15. 움직인 추적 카메라를 목표로 0.1초씩 두 번 진행해 400ms 안에 전환이 끝났는지 확인한다. 각 호출은 컨트롤러 시계를 실제로 전진시킨다.
	//   완료 플래그만으로는 충분하지 않다. 마지막 눈·주시점·FOV까지 현재 추적 자세와 같아야 성공하고, 중간 실패면 뒤 갱신과 비교를 생략한다.
	if (!Require(
			TransitionController.Update_ExitTransition(MovedFollowPose, 0.1f, ExitThreeQuarterPose) &&
				TransitionController.Update_ExitTransition(MovedFollowPose, 0.1f, ExitCompletePose) &&
				!TransitionController.Is_ExitTransitionActive(),
			"109 exit handoff did not complete inside 400 ms") ||
		!Require(
			NearlyEqualPosition(ExitCompletePose.vEye, MovedFollowPose.vEye) &&
				NearlyEqualPosition(ExitCompletePose.vLookAt, MovedFollowPose.vLookAt) &&
				NearlyEqual(ExitCompletePose.fFovYDegrees, MovedFollowPose.fFovYDegrees),
			"109 exit handoff did not converge to the live follow pose"))
	{
		return false;
	}

	Client::CValtanCinematicCameraController MissingPlayerController;
	Client::VALTAN_CINEMATIC_CAMERA_POSE MissingPlayerPose{};
	PlayerBossInput.hasLocalPlayerPosition = false;

	if (!Require(
			MissingPlayerController.Initialize(&ModeDocument, Encounter.Get_FixedTickHz()) &&
				!MissingPlayerController.Update(PlayerBossInput, 0.f, MissingPlayerPose),
			"PLAYER_BOSS_FRAME accepted a missing local player position"))
	{
		return false;
	}

	ifstream Input(CameraPath, ios::binary);
	ostringstream Buffer;
	Buffer << Input.rdbuf();
	string InvalidText = Buffer.str();
	const string ValidMode = "\"BOSS_XZ\"";
	const size_t ModeAt = InvalidText.find(ValidMode);

	if (!Require(Input.good() || Input.eof(), "camera document text could not be read for rollback test") ||
		!Require(string::npos != ModeAt, "camera tracking field was not found for rollback test"))
	{
		return false;
	}

	InvalidText.replace(ModeAt, ValidMode.size(), "\"BOSS_Y\"");

	const size_t CueCountBeforeFailure = Document.Get_Cues().size();

	if (!Require(
			!Client::CValtanCinematicCameraDocument::Parse_Text(InvalidText, Encounter, Document, Status),
			"unknown cinematic tracking mode was accepted") ||
		!Require(
			Document.Is_Ready() && CueCountBeforeFailure == Document.Get_Cues().size() &&
				nullptr != Find_CueById(Document, "camera.valtan.four-pillars-105.takeoff"),
			"failed tracking parse replaced the committed camera document"))
	{
		return false;
	}

	return true;
}
NS_END
using namespace ValtanPresentationTestsDetail;

// 호출 위치 · Main.cpp의 main
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_CinematicViewRebaseContractTests()
{
	if (!VerifyCameraViewRebase() || !VerifyBoundedCameraTransitionSampler())
	{
		return 1;
	}

	cout << "PASS: cinematic view rebase and bounded camera transitions\n";

	return 0;
}

// 호출 위치 · Main.cpp의 main
// 이 계약 검사 묶음을 실행하고 나온 정수 결과를 상위 테스트 실행기에 전달한다.
int Run_ValtanPresentationContractTests()
{
	// 판단 1. 사망 시계·원본 구간·흔들림·구형 자연 종료와 클립 전환부터 확인한 뒤, 완료/반복 시계 해제와 미리보기 표본·타임라인 왕복·지속시간을 검사한다.
	//   그다음 카메라 기준 변환·시간제 전환과 몬스터 동작 투영, 실제 저장소의 발탄 카메라 추적을 확인한다. 최초 false에서 종료 코드 1을 내므로 그 뒤 테스트는 이 실행에서 수행되지 않는다.
	if (!VerifyFiniteDeathPresentationClock() || !VerifyAdjacentExplicitSourceWindows() ||
		!VerifyStrictNativeAuthoringWindows() || !VerifySignedShakeFrequency() || !VerifyCameraShakeSpec() ||
		!VerifyLegacyNaturalEndCompatibility() || !VerifyClipOccurrenceTransitions() ||
		!VerifyCompletedAnimationClockRelease() || !VerifyFiniteLoopAnimationClockRelease() ||
		!VerifyProductPreviewClock() || !VerifyElementStartTimelineRoundTrip() || !VerifyCuePreviewDuration() ||
		!VerifyNaturalProductPreviewDurationFloor() || !VerifyCameraViewRebase() ||
		!VerifyBoundedCameraTransitionSampler() || !VerifyMonsterActionOccurrenceProjection() ||
		!VerifyValtanCinematicTracking(filesystem::current_path()))
	{
		return 1;
	}

	cout << "Valtan presentation contracts: PASS\n";

	return 0;
}
