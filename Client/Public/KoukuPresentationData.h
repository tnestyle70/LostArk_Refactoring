#pragma once

#include "Client_StdDefines.h"

// 연출 리소스 ID와 해당 리소스를 참조하는 상자의 시각·부착·음량·콜라이더 조정값을 담는다.
#include "Engine_Typedef.h"

NS_BEGIN(Client)

enum class KOUKU_SAYDON_PRESENTATION_KIND : uint8_t
{
	EFFECT,
	SOUND,
	CAMERA,
	COLLIDER,
	LIGHT,
	WORLD,
	SCENE_PROFILE,
	SUBTITLE
};

// KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE가 Collider 멤버로 함께 보관하는 상태다. strShape, strColliderKind 값은 이 멤버에 속한다.
struct KOUKU_PRESENTATION_RESOURCE_COLLIDER final
{
	// KOUKU_PRESENTATION_RESOURCE_COLLIDER의 strShape·strColliderKind 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_PRESENTATION_RESOURCE_COLLIDER&) const = default;
	string strShape = "BOX";
	string strColliderKind = "GEOMETRY";
	array<double, 3u> HalfExtents{1.0, 1.0, 1.0};
	double fRadiusM = 3.0, fInnerRadiusM = 0.0;
	double fHalfAngleDegrees = 45.0;
};

// 이펙트, 사운드, 카메라, 콜라이더, 조명 등은 stable resource ID로 정의를 참조한다.
// WORLD와 SCENE_PROFILE은 별도 정의 계열을 유지하며 여기의 종류 값은 단발성 리소스 미리보기에도 사용한다.
// EffectCompositionModelPreview.cpp의 Read_ModelProjection에서 지역 선언에 쓰고, EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Collider_Wire에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE final
{
	// 게시 reader와 저작 문서가 같은 UTF-8 자막 규칙을 확인한다. 입력을 읽기만 한다.
	static bool Is_ValidSubtitleText(string_view text) noexcept;

	// KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE의 strResourceId·strDisplayName 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE&) const = default;
	string strResourceId;
	string strDisplayName;
	KOUKU_SAYDON_PRESENTATION_KIND eKind = KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
	string strAssetId;
	// 선택적인 KoukuSaydon 사운드 카탈로그 이벤트다. 허용된 각 변형은 하나의 완전한 원본 이벤트를 담는다.
	string strSoundEvent;
	string strSubtitleText;
	string strSubtitlePosition = "NORMAL";
	string strResourceKind = "GROUP";
	string strElementId;
	string strDefaultAnchorKind = "BOSS";
	uint32_t iDurationMs = 1000u;
	KOUKU_PRESENTATION_RESOURCE_COLLIDER Collider;
};

// KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE가 Transform 멤버로 함께 보관하는 상태다. PositionOffset, RotationDegrees 값은 이 멤버에 속한다.
struct KOUKU_PRESENTATION_BOX_TRANSFORM final
{
	// KOUKU_PRESENTATION_BOX_TRANSFORM의 PositionOffset·RotationDegrees 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_PRESENTATION_BOX_TRANSFORM&) const = default;
	array<double, 3u> PositionOffset{};
	array<double, 3u> RotationDegrees{};
	array<double, 3u> Scale{1.0, 1.0, 1.0};
};

// KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE가 ColliderMotion 멤버로 함께 보관하는 상태다. strColliderMotion, ColliderEndPositionOffset 값은 이 멤버에 속한다.
struct KOUKU_PRESENTATION_BOX_COLLIDER_MOTION final
{
	// KOUKU_PRESENTATION_BOX_COLLIDER_MOTION의 strColliderMotion·ColliderEndPositionOffset 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_PRESENTATION_BOX_COLLIDER_MOTION&) const = default;
	// LINEAR는 이 배치의 수명 동안 콜라이더 위치와 크기를 보간한다.
	string strColliderMotion = "STATIC";
	array<double, 3u> ColliderEndPositionOffset{};
	array<double, 3u> ColliderEndScale{1.0, 1.0, 1.0};
};

// KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE가 Effect 멤버로 함께 보관하는 상태다. iFadeInMs, iFadeOutMs 값은 이 멤버에 속한다.
struct KOUKU_PRESENTATION_BOX_EFFECT final
{
	// KOUKU_PRESENTATION_BOX_EFFECT의 iFadeInMs·iFadeOutMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_PRESENTATION_BOX_EFFECT&) const = default;
	uint32_t iFadeInMs = 0u;
	uint32_t iFadeOutMs = 0u;
	double fDissolveStart = 0.85;
	double fDissolveEnd = 1.0;
	// 공유 이펙트 에셋을 수정하지 않고 원본 재생 시작 시점만 건너뛴다.
	uint32_t iEffectSourceStartMs = 0u;
	// 선택적인 시간 변환 키다. 각 쌍은 배치 내부 경과 ms와 공유 V1/V2 원본의 절대 ms를 담는다.
	// MAP 이펙트에만 허용한다. 원본 에셋과 원본 입자 이력 자체는 수정하지 않는다.
	vector<array<double, 2u>> EffectSourceTimeKeys;
	double fBrightnessMultiplier = 1.0;
	// 반복 횟수를 늘리지 않고 V1 원본 시계를 이 배치의 재생 구간에 맞춘다.
	Engine::bool_t bFitEffectToDuration = false;
	// 이 배치가 살아 있는 동안 원본의 loop-zero emitter를 원래 속도로 계속 실행한다.
	Engine::bool_t bLoopEffectToDuration = false;
};

// KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE가 Sound 멤버로 함께 보관하는 상태다. fVolume, iSoundSourceStartMs 값은 이 멤버에 속한다.
struct KOUKU_PRESENTATION_BOX_SOUND final
{
	// KOUKU_PRESENTATION_BOX_SOUND의 fVolume·iSoundSourceStartMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_PRESENTATION_BOX_SOUND&) const = default;
	double fVolume = 1.0;
	uint32_t iSoundSourceStartMs = 0u;
};

// KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE가 Anchor 멤버로 함께 보관하는 상태다. strAnchorPresentationOccurrenceId, bFollowBoss 값은 이 멤버에 속한다.
struct KOUKU_PRESENTATION_BOX_ANCHOR final
{
	// KOUKU_PRESENTATION_BOX_ANCHOR의 strAnchorPresentationOccurrenceId·bFollowBoss 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_PRESENTATION_BOX_ANCHOR&) const = default;
	string strAnchorPresentationOccurrenceId;
	Engine::bool_t bFollowBoss = true;
	string strBone;
	string strBoneTarget = "BODY";
	// TARGET_YAW는 보스의 방향 기준을 유지하고 본에서는 위치만 가져온다.
	// BONE은 본의 회전도 사용하므로 이펙트가 해당 본을 따라 회전한다.
	string strBoneRotation = "TARGET_YAW";
	string strAnchorKind = "BOSS";
	string strWorldId;
	string strLogicOccurrenceId;
	string strWorldOccurrenceId;
	// 선택적인 WORLD 이펙트 루트다. 지정한 본 변환 다음, Object 배치 변환 전에 적용한다.
	string strWorldEffectTrackId;
	// 이 World 배치의 저작 emission 목록에서 따라갈 행이다. 단일 emitter는 0을 사용한다.
	uint32_t iWorldEmissionIndex = 0u;
};

// KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE가 Card 멤버로 함께 보관하는 상태다. strRegionId, strCardSymbol 값은 이 멤버에 속한다.
struct KOUKU_PRESENTATION_BOX_CARD final
{
	// KOUKU_PRESENTATION_BOX_CARD의 strRegionId·strCardSymbol 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_PRESENTATION_BOX_CARD&) const = default;
	// 재사용 도형과 별개로 각 영역 배치가 자신의 카드 정보를 소유한다.
	string strRegionId;
	string strCardSymbol = "NONE";
	string strCardColor = "NONE";
};

// 타임라인 배치마다 적용할 값이다. 배치 조정은 공유 이펙트 그룹의 자식이나 원본 leaf, 카메라 shot, 음원 파일을 고치지 않는다.
// EffectCompositionModelPreview.cpp의 Read_ModelProjection에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Presentation.cpp의 KoukuWorkbenchPresentation::Edit_EffectFade에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE final
{
	// Box Detail에서 패턴 커서의 원본 시각을 읽는다. 일반 단발 효과의 두 구간 안에서만 값이 있다.
	optional<uint32_t> Get_LinearEffectSourceMs(
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& Resource, uint32_t iCursorMs) const noexcept;

	// 원본을 공유해도 선택한 배치의 편집 사본만 이동한다. Apply와 문서 검증은 워크벤치가 담당한다.
	bool Try_MoveEffectStart(
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& Resource,
		string_view strSelectedId,
		int64_t iNewStartMs,
		uint32_t iPatternDurationMs) noexcept;

	// 재생부가 검증된 시간 키를 보간해 원본 시각 ms를 구한다. 키가 없으면 시작 오프셋을 더한다.
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Sample_Occurrence
	double Effect_SourceTimeMs(double elapsedMs) const noexcept;
	// 원본 시각을 배치 경과 ms로 되돌린다. 구간 밖의 capture 경계를 보존하기 위해 끝 구간으로 외삽한다.
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Resolve_PreviewCaptureClock
	double Effect_ElapsedTimeMs(double sourceMs) const noexcept;
	// 키 개수, 양 축의 엄격한 증가, 수명과 MAP 전용 조건을 검사한다. 시간 변환 호출 전에 만족해야 한다.
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Validate_EffectAnchor (resourceDurationMs에 resource->iDurationMs 전달)
	bool Has_ValidEffectSourceTimeKeys(uint32_t resourceDurationMs) const noexcept;

	// KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE의 strOccurrenceId·strResourceId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE&) const = default;
	string strOccurrenceId;
	string strResourceId;
	uint32_t iStartMs = 0u;
	uint32_t iDurationMs = 1000u;
	// 활성화된 마리오 2단계 trigger에서 파생한 제품용 표시 대상 정보다.
	Engine::bool_t bSuppressLocalMario = false;
	Engine::bool_t bDebugRender = true;
	// 패턴 내부 이펙트 또는 BOSS 콜라이더의 선택 그룹 정보다. 런타임 변환은 계속 각 occurrence가 소유한다.
	string strSelectionGroupId;
	KOUKU_PRESENTATION_BOX_TRANSFORM Transform;
	KOUKU_PRESENTATION_BOX_COLLIDER_MOTION ColliderMotion;
	KOUKU_PRESENTATION_BOX_EFFECT Effect;
	KOUKU_PRESENTATION_BOX_SOUND Sound;
	KOUKU_PRESENTATION_BOX_ANCHOR Anchor;
	KOUKU_PRESENTATION_BOX_CARD Card;
};
NS_END
