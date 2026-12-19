#pragma once

#include "Client_StdDefines.h"

// 패턴 단계가 소유하는 애니메이션 원본 참조·재생 배치와 구간을 정의한다.
#include "Engine_Typedef.h"

NS_BEGIN(Client)

// 하나의 단계에 배치한 애니메이션이다. 참조 원본의 identity와 실제 재생 구간을 함께 저장한다.
// 시작 오프셋과 길이는 ms이며, 재생 속도는 원본 시간에 곱하는 배율이다.
// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Apply_KoukuTimeline에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Animation.cpp의 KoukuWorkbenchAnimation::Find_SourceSlot에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE final
{
	// KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE의 strOccurrenceId·strProfileId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE&) const = default;
	string strOccurrenceId;
	string strProfileId;
	// Action 0도 유효한 참조다. 물리 클립을 직접 지정할 때는 Action 0과 RAW 단계를 사용한다.
	uint32_t iSourceActionId = 0u;

	string strSourceStageId;
	string strSourceSlotId;
	string strReferenceRevision;
	string strRuntimeClip;

	uint32_t iStartOffsetMs = 0u;
	uint32_t iSourceStartMs = 0u;
	// 0은 원본 클립의 끝을 뜻하므로 종료 시점을 저장하지 않던 문서와 호환된다.
	uint32_t iSourceEndMs = 0u;

	// 미리보기에서 계산한 포즈 시작 시점이다. 저작 occurrence에는 직렬화하지 않는다.
	uint32_t iPoseStartMs = UINT32_MAX;
	uint32_t iPlayMs = 0u;
	uint32_t iBlendInMs = 0u;
	Engine::f32_t fPlayRate = 1.f;
	string strEndPolicy;
};

// 저작 Logic occurrence의 시간 구간에서 파생한 재생용 블렌드 정보다.
// Source와 Target의 시간 오프셋은 단계 내부 시간이 아니라 패턴 시작 기준 시간이다.
// KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Sample_SourceBones에서 참조하는 자료형이다.
struct KOUKU_SAYDON_ANIMATION_BLEND_WINDOW final
{
	// KOUKU_SAYDON_ANIMATION_BLEND_WINDOW의 strLogicOccurrenceId·iStartMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_ANIMATION_BLEND_WINDOW&) const = default;
	string strLogicOccurrenceId;
	// 시작 지점과 전체 구간
	uint32_t iStartMs = 0u, iDurationMs = 0u;
	//소스가 기준이 되는 애니메이션의 키프레임 정보이고, target이 블렌딩할 마지막 위치의 대상을 의미하는 건가?
	KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE Source, Target;
};

// 패턴이 순서대로 실행하는 단계다. 단계 길이와 애니메이션 목록, 진입 시 대상 재선택 정책을 소유한다.
// KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Add_Stage에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Helpers.cpp의 KoukuWorkbenchDetail::Find_Occurrence에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_STAGE final
{
	// KOUKU_SAYDON_COMPOSITION_STAGE의 strStageId·strActionId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_STAGE&) const = default;
	string strStageId;
	string strActionId;
	string strStageKind;
	uint32_t iDurationMs = 0u;
	vector<KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE> AnimationOccurrences;
	bool bRetargetOnEnter = false;
	// 생략하면 RANDOM_ALIVE 정책을 유지한다. 명시한 값은 저작 문서 저장 시 보존한다.
	optional<string> RetargetTarget;
};
NS_END
