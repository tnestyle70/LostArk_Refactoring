#pragma once

// 발탄 패턴 상태와 카메라 cue로 연출 위치·주시점·추적·진입 및 복귀 전환을 계산하는 제어기를 선언한다.

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "CinematicCameraTypes.h"

NS_BEGIN(Client)

class CValtanCinematicCameraDocument;

// CameraTool.cpp의 CCameraTool::Apply_PreviewPose에서 지역 선언에 쓰고, CCameraTool::Build_TrackingInput에서 매개변수로 받는다.
struct VALTAN_CINEMATIC_CAMERA_INPUT final
{
	bool_t isValid = false;
	uint64_t iNetEntityId = 0u;
	uint32_t iServerTick = 0u;
	string strPatternId;
	string strStageId;
	string strStageActionId;
	uint32_t iPatternSequence = 0u;
	uint32_t iStageIndex = 0u;
	uint32_t iActionStartTick = 0u;
	/* Last committed Server snapshot pose. A tracking cue translates only from
	   this replicated value and never reads a Client GameObject transform. */
	float3_t vBossPosition = {};
	f32_t fBossYawDegrees = 0.f;
	/* PLAYER_BOSS_FRAME is the one intentional local presentation input. It is
	   sampled by Level_ValtanArena from the replicated local Character and only
	   affects the camera pose; Server targeting and boss motion remain authoritative. */
	bool_t hasLocalPlayerPosition = false;
	float3_t vLocalPlayerPosition = {};
	/* Death has no pattern to key on, so the clear shot is selected by this flag
	   and still runs off the authoritative action start tick. */
	bool_t isBossDead = false;
	// Cached with the primary identity for reliable final DEAD despawn fallback.
	bool_t isFinalBossPhase = false;
	bool_t hasStageCameraInvocations = false;
	string strInvokedCameraCueId;
	uint32_t iCameraStartOffsetMs = 0u, iCameraDurationMs = 0u;
};

class CValtanCinematicCameraController final
{
public:
	/* Camera Tool preview and product playback must not grow separate easing
	   implementations. This samples the authored base pose on the cue clock;
	   product tracking is applied afterwards from replicated boss state. */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_CameraShots (cue에 shot->CameraTrack 전달)
	static bool_t Sample_Cue(
		const VALTAN_CINEMATIC_CAMERA_CUE& cue, f32_t elapsedSeconds, VALTAN_CINEMATIC_CAMERA_POSE& outPose);
	// 큐 끝점과 컷, 무비 저작 키 검증은 같은 단일 자세 판정을 사용한다.
	static bool_t Sample_Keyframe(const VALTAN_CINEMATIC_CAMERA_KEYFRAME& key, VALTAN_CINEMATIC_CAMERA_POSE& outPose);
	/* Camera Tool actor-tracking preview and product playback share this exact
	   coordinate-frame projection. The caller must first Sample_Cue so no
	   second authored-keyframe or tracking implementation can diverge. */
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Apply_PreviewPose
	static bool_t Apply_CueTracking(
		const VALTAN_CINEMATIC_CAMERA_CUE& cue,
		const VALTAN_CINEMATIC_CAMERA_INPUT& input,
		VALTAN_CINEMATIC_CAMERA_POSE& inOutPose);
	/* Camera capture starts from the resolved world pose. Authoring must remove
	   the same replicated tracking frame before saving or the runtime would
	   apply that transform a second time. */
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Capture_CurrentPose
	static bool_t Remove_CueTracking(
		const VALTAN_CINEMATIC_CAMERA_CUE& cue,
		const VALTAN_CINEMATIC_CAMERA_INPUT& input,
		VALTAN_CINEMATIC_CAMERA_POSE& inOutPose);
	/* Keep an authored actor's screen framing while displaying another fixed
	   camera. The result post-multiplies its world transform; neither pose changes.
	   Invalid input preserves outTransform. Both views use the same viewport. */
	// 대표 호출 위치 · ValtanPresentationContractTests.cpp의 VerifyCameraViewRebase
	static bool_t Build_ViewRebaseTransform(
		const VALTAN_CINEMATIC_CAMERA_POSE& authoredPose,
		const VALTAN_CINEMATIC_CAMERA_POSE& heldPose,
		float4x4_t& outTransform);
	/* Entry and gameplay-handoff blends share one bounded sampler. Keeping this
	   independent of camera ownership lets the Level retain the override until
	   it has submitted the exact final follow pose. */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Sample_CompositionCamera (durationMs에 found->iBlendInMs 전달)
	static bool_t Sample_BoundedTransition(
		const VALTAN_CINEMATIC_CAMERA_POSE& fromPose,
		const VALTAN_CINEMATIC_CAMERA_POSE& toPose,
		uint32_t durationMs,
		f32_t elapsedSeconds,
		VALTAN_CINEMATIC_CAMERA_POSE& outPose,
		VALTAN_CINEMATIC_CAMERA_EASING easing = VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_CinematicCamera (반환값을 hasCameraPose에 저장)
	bool_t Update(const VALTAN_CINEMATIC_CAMERA_INPUT& input, f32_t timeDelta, VALTAN_CINEMATIC_CAMERA_POSE& outPose);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_CinematicCameraExitTransition
	bool_t Update_ExitTransition(
		const VALTAN_CINEMATIC_CAMERA_POSE& followPose, f32_t timeDelta, VALTAN_CINEMATIC_CAMERA_POSE& outPose);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::End_CinematicCameraOverride
	void Cancel_ExitTransition();
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Ready_CinematicCamera
	void Reset();

	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Begin_ReferenceCamera
	// 현재 실행 중인 카메라 큐가 있는지 포인터로 확인한다.
	bool_t Is_Active() const
	{
		return nullptr != m_pActiveCue;
	}
	// 현재 m_didFinishCueNaturally 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Did_FinishCueNaturally() const
	{
		return m_didFinishCueNaturally;
	}
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_CinematicCamera
	// 현재 m_isExitTransitionActive 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_ExitTransitionActive() const
	{
		return m_isExitTransitionActive;
	}
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_SourceCinematic
	// 이 객체에 저장된 m_fElapsedSeconds(초) 값을 반환한다.
	f32_t Get_ElapsedSeconds() const
	{
		return m_fElapsedSeconds;
	}
	static constexpr uint32_t MAX_BOUNDED_TRANSITION_MS = 10000u;

private:
	bool_t Sample_ActiveCue(f32_t elapsedSeconds, VALTAN_CINEMATIC_CAMERA_POSE& outPose) const;
	bool_t Apply_Tracking(const VALTAN_CINEMATIC_CAMERA_INPUT& input, VALTAN_CINEMATIC_CAMERA_POSE& outPose) const;
	void Apply_CueTransition(f32_t elapsedSeconds, VALTAN_CINEMATIC_CAMERA_POSE& inOutPose);
	void Begin_ExitTransition(const VALTAN_CINEMATIC_CAMERA_CUE& outgoingCue);

private:
	const CValtanCinematicCameraDocument* m_pDocument = nullptr;
	const VALTAN_CINEMATIC_CAMERA_CUE* m_pActiveCue = nullptr;
	uint32_t m_iFixedTickHz = 0u;
	uint64_t m_iNetEntityId = 0u;
	uint32_t m_iPatternSequence = 0u;
	uint32_t m_iStageIndex = 0u;
	uint32_t m_iActionStartTick = 0u;
	uint32_t m_iLastServerTick = 0u;
	f32_t m_fElapsedSeconds = 0.f;
	string m_strCueId;
	uint32_t m_iCameraInvocationStartMs = 0u;
	bool_t m_hasCueKey = false;
	bool_t m_isCueFinished = false;
	bool_t m_didFinishCueNaturally = false;
	/* Stored after tracking and any active blend, so a coordinate-frame change
	   starts from the pose that was actually submitted on the prior frame. */
	VALTAN_CINEMATIC_CAMERA_POSE m_LastOutputPose;
	VALTAN_CINEMATIC_CAMERA_POSE m_TransitionFromPose;
	bool_t m_hasLastOutputPose = false;
	bool_t m_isTransitionActive = false;
	VALTAN_CINEMATIC_CAMERA_POSE m_ExitTransitionFromPose;
	uint32_t m_iExitTransitionMs = 0u;
	f32_t m_fExitTransitionElapsedSeconds = 0.f;
	bool_t m_isExitTransitionActive = false;

public:
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Ready_CinematicCamera
	bool_t Initialize(const CValtanCinematicCameraDocument* document, uint32_t fixedTickHz);
};

NS_END
