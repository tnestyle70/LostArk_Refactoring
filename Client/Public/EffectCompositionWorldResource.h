#pragma once

#include "Client_StdDefines.h"

// 이펙트 도구가 사용할 월드 오브젝트·모션 자료형과 이를 이펙트 배치로 변환하는 계약을 정의한다.

#include "EffectV2_Document.h"
#include "WorldSequenceDocument.h"

NS_BEGIN(Client)

// EffectCompositionWorldResource.cpp의 Read_EffectCompositionWorldResources에서 displayName·instanceId 필드에 값을 기록한다.
// EffectCompositionWorldResource.cpp의 Apply_WorldMotionToEffect에서 animationTracks·error 값을 읽는다.
struct EFFECT_COMPOSITION_WORLD_MOTION final
{
	string objectId, instanceId, templateId, displayName, slotId;
	uint32_t durationMs = 0u, startDelayMs = 0u;
	float playbackSpeed = 1.f;
	vector<WORLD_SEQUENCE_ANIMATION_TRACK> animationTracks;
	WORLD_SEQUENCE_OBJECT_MOTION objectMotion;
	vector<WORLD_SEQUENCE_TRACK> tracks;
	string anchorKind = "WORLD";
	float3_t position = {};
	WORLD_SEQUENCE_MOTION_END motionEnd = WORLD_SEQUENCE_MOTION_END::STOP;
	string nextMotionId, error;
};

// EffectCompositionWorldResource.cpp의 Read_EffectCompositionWorldResources에서 error 필드에 값을 기록한다.
// EffectCompositionWorldResource.cpp의 Read_EffectCompositionWorldResources에서 error·motions 값을 읽는다.
struct EFFECT_COMPOSITION_WORLD_RESOURCE final
{
	WORLD_SEQUENCE_OBJECT_RESOURCE resource;
	vector<EFFECT_COMPOSITION_WORLD_MOTION> motions;
	string error;
};

// Reads only saved Object/Template/Instance fields. No placement admission,
// publisher, GPU model load or World Object writer participates.
// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_WorldObjectResourceGrid (status에 m_Sequencer.strAuthoringWorldStatus 전달)
// staged의 값을 출력 참조 resources로 옮긴다.
bool Read_EffectCompositionWorldResources(
	const string& areaId,
	vector<EFFECT_COMPOSITION_WORLD_RESOURCE>& resources,
	uint32_t& sourceRevision,
	string& status);

// Applies supported fields to CPU drafts transactionally. IDs and unrelated
// Effect look settings are retained; unsupported source behavior is reported.
// 호출 위치 · EffectCompositionWorkbench.cpp의 CEffectCompositionWorkbench::Render_Resources
// staged의 값을 출력 참조 effect로 옮긴다.
bool Apply_WorldMotionToEffect(
	const EFFECT_COMPOSITION_WORLD_RESOURCE& resource,
	const EFFECT_COMPOSITION_WORLD_MOTION& motion,
	EFFECT_V2_DOCUMENT& effect,
	EFFECT_V2_GROUP_CHILD& child,
	string& status);
NS_END
