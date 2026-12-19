#pragma once

#include "Client_StdDefines.h"

// 월드 오브젝트의 저장 값이다. WorldSequenceDocument가 검증·소유하고 Player는 그 문서의 배치를 샘플한다.
#include "Engine_Typedef.h"

NS_BEGIN(Client)

enum class WORLD_SEQUENCE_TARGET_KIND
{
	MAP_PLACEMENT,
	DEPLOY_PLACEMENT,
	OBJECT_RESOURCE,
};

// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰는 형식이다.
struct WORLD_SEQUENCE_MATERIAL_TEXTURE
{
	// WORLD_SEQUENCE_MATERIAL_TEXTURE의 expressionIndex·assetId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const WORLD_SEQUENCE_MATERIAL_TEXTURE&) const = default;
	uint32_t expressionIndex = 0u;
	string assetId;
	Engine::bool_t srgb = false;
};

// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰고, CWorldSequenceDocument::Build_MaterialOverride에서 매개변수로 받는다.
struct WORLD_SEQUENCE_MATERIAL_PROFILE
{
	// WORLD_SEQUENCE_MATERIAL_PROFILE의 materialName·sourceMaterial 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const WORLD_SEQUENCE_MATERIAL_PROFILE&) const = default;
	string materialName;
	string sourceMaterial;
	string family;
	map<string, array<float, 4>> parameters;
	vector<WORLD_SEQUENCE_MATERIAL_TEXTURE> textures;
};

// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰는 형식이다.
struct WORLD_SEQUENCE_MAP_MATERIAL_BINDING
{
	// WORLD_SEQUENCE_MAP_MATERIAL_BINDING의 materialName·sourceAssetId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const WORLD_SEQUENCE_MAP_MATERIAL_BINDING&) const = default;
	string materialName;
	string sourceAssetId;
	string sourceMaterialName;
	string diffuseTextureAssetId;
	bool unlit = false;
};

// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰는 형식이다.
struct WORLD_SEQUENCE_COMBAT_BODY
{
	uint32_t maxHp = 2000;
	// Local metres after modelPreScale, before resource/occurrence scale.
	Engine::float3_t localCenterM = {};
	Engine::float3_t halfExtentsM = {.5f, .5f, .5f};
	// ELLIPSOID interprets halfExtentsM as semiaxes; omitted authoring stays BOX.
	string shape = "BOX";
	string lifetimePolicy = "UNTIL_DESTROYED";
};

// Authoring organization only; folders never own transforms or playable motions.
// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰는 형식이다.
struct WORLD_SEQUENCE_OBJECT_FOLDER
{
	// WORLD_SEQUENCE_OBJECT_FOLDER의 folderId·displayName 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const WORLD_SEQUENCE_OBJECT_FOLDER&) const = default;
	string folderId;
	string displayName;
	string anchorKind = "WORLD";
	string parentId;
};

// WorldObjectTool.cpp의 CWorldObjectTool::Create_Object에서 지역 선언에 쓰고, CWorldObjectTool::StateIds에서 매개변수로 받는다.
struct WORLD_SEQUENCE_OBJECT_RESOURCE
{
	string objectId;
	string displayName;
	// Optional organizational parent: a folder or another Object resource.
	string parentId;
	string modelAssetId;
	/* Optional clip donor for a skinned body whose clips ship in a separate
	   AnimSet WModel (the Valtan bodies). Attached once at model admission;
	   empty keeps the clips embedded in modelAssetId. */
	string animationSetAssetId;
	/* Optional boss catalog archetype whose product presentation draws this
	   skinned body: the admitted body prototype plus its armour plates and
	   socketed weapon. The body fields above must match that catalog row;
	   empty keeps a single model. */
	string presentationBossArchetypeId;
	// Resource category and default anchor for its authored states.
	string anchorKind = "WORLD";
	// BOSS states follow this replicated actor and BODY bone (empty = root).
	string anchorBossArchetypeId;
	string anchorBone;
	string diffuseTextureAssetId;
	// Immutable source material input shared by every Motion of this resource.
	optional<WORLD_SEQUENCE_MATERIAL_PROFILE> materialProfile;
	optional<WORLD_SEQUENCE_COMBAT_BODY> combatBody;
	// Derived static/skinned objects retain their explicit original material owner.
	string materialSourceModelAssetId;
	// Reuse admitted map surface inputs, without a static placement's baked light.
	vector<WORLD_SEQUENCE_MAP_MATERIAL_BINDING> mapMaterialBindings;
	Engine::f32_t modelPreScale = 0.01f;
	Engine::bool_t animated = false;
	Engine::float3_t scale = {1.f, 1.f, 1.f};
	// Existing placed curtain/roulette aliases name a sequence instead of a model.
	string sequenceInstanceId;
	// Empty means no initial Motion has been chosen; never infer vector order.
	string defaultMotionInstanceId;
	// A model-less Object Resources group references existing map motions.
	vector<string> motionInstanceIds;
};

/* One authored emission of an Object motion. Offset and yaw sit in the motion's
   local frame before the WORLD placement, so every row replays the same keys,
   physics and revolution from its own lane, heading and delay instead of a
   copied motion. */
// WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail에서 지역 선언에 쓰는 형식이다.
struct WORLD_SEQUENCE_OBJECT_EMISSION
{
	Engine::float3_t positionOffset = {};
	Engine::f32_t yawDegrees = 0.f;
	uint32_t startDelayMs = 0u;
};

// WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail에서 지역 선언에 쓰고, WorldSequenceDocument.cpp의 Is_ValidEmissionList에서 매개변수로 받는다.
struct WORLD_SEQUENCE_OBJECT_MOTION
{
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Select_State
	// emissions가 비어 있는 경우 count를 반환한다. 그 밖에는 static_cast<std::uint32_t>(emissions.size())를 반환한다.
	uint32_t EmissionCount() const noexcept
	{
		return emissions.empty() ? count : static_cast<uint32_t>(emissions.size());
	}
	// 대표 호출 위치 · WorldObjectTool.cpp의 WorldObjectToolEditing::SynchronizeEmissionReferences (emitter에 source.Anchor.iWorldEmissionIndex 전달)
	// emissions가 비어 있는 경우 emitter * intervalMs를 반환한다.
	uint32_t EmissionDelayMs(const uint32_t emitter) const noexcept
	{
		// 판단 1. emissions에서 처리할 원소가 하나도 없을 때 반환할 값은 emitter * intervalMs이다. 이 경우 순회를 시작할 필요가 없다.
		if (emissions.empty())
		{
			return emitter * intervalMs;
		}
		return emissions[(std::min)(static_cast<size_t>(emitter), emissions.size() - 1u)].startDelayMs;
	}
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail (반환값을 beforeDelay에 저장)
	// emissions가 비어 있는 경우 (count - 1u) * intervalMs를 반환한다.
	uint32_t LastEmissionDelayMs() const noexcept
	{
		// 판단 1. emissions에서 처리할 원소가 하나도 없을 때 반환할 값은 (count - 1u) * intervalMs이다. 이 경우 순회를 시작할 필요가 없다.
		if (emissions.empty())
		{
			return (count - 1u) * intervalMs;
		}
		uint32_t last = 0u;
		for (const auto& emission : emissions)
		{
			last = (std::max)(last, emission.startDelayMs);
		}
		return last;
	}
	Engine::float3_t velocity = {};
	Engine::float3_t acceleration = {};
	Engine::float3_t angularVelocityDegrees = {};
	Engine::float3_t revolutionDegreesPerSecond = {};
	Engine::float3_t revolutionOffset = {};
	// Per-emitter position range around its captured origin, in local metres.
	Engine::float3_t spawnHalfExtents = {};
	uint32_t count = 1u;
	uint32_t intervalMs = 0u;
	Engine::f32_t spreadDegrees = 0.f;
	uint32_t seed = 1u;
	/* Empty keeps the seeded count/interval/spread emitter. Authored rows own
	   the count (count == emissions.size()) and force interval/spread to 0. */
	vector<WORLD_SEQUENCE_OBJECT_EMISSION> emissions;
};

enum class WORLD_SEQUENCE_INTERPOLATION
{
	LINEAR,
	SMOOTH_STEP,
};

// EffectCompositionWorldResource.cpp의 Apply_WorldMotionToEffect에서 지역 선언에 쓰고, WorldSequenceDocument.cpp의 Is_FiniteTransform에서 매개변수로 받는다.
struct WORLD_SEQUENCE_TRANSFORM_KEY
{
	uint32_t timeMs = 0;
	Engine::float3_t positionOffset = {};
	Engine::float4_t rotationQuaternion = Engine::float4_t(0.f, 0.f, 0.f, 1.f);
	Engine::float3_t scaleMultiplier = Engine::float3_t(1.f, 1.f, 1.f);
	Engine::bool_t visible = true;
};

// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Save에서 지역 선언에 쓰고, WorldSequencePlayer.cpp의 CWorldSequencePlayer::Sample_Track에서 매개변수로 받는다.
struct WORLD_SEQUENCE_TRACK
{
	string slotId;
	vector<WORLD_SEQUENCE_TRANSFORM_KEY> keys;
};

// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Save에서 지역 선언에 쓰고, WorldSequenceObject.cpp의 CWorldSequenceObject::Sample에서 매개변수로 받는다.
struct WORLD_SEQUENCE_ANIMATION_TRACK
{
	string slotId;
	/* Several tracks may share one slot to play clips back to back. Each owns
	   the window from its own startMs to the next one's, so a cutscene beat
	   list stays one instance driving one target instead of several instances
	   fighting over it. Slot starts must increase; the first may be delayed. */
	uint32_t startMs = 0;
	string clipName;
	Engine::f32_t playbackRate = 1.f;
	Engine::bool_t loop = false;
	Engine::bool_t holdLastFrame = true;
	// Authoring label only; clipName remains the model animation lookup key.
	string displayName;
	// Native clip milliseconds before playbackRate; independent of timeline startMs.
	uint32_t sourceStartMs = 0;
	// Zero preserves the native end; otherwise loop/hold is bounded by this source out.
	uint32_t sourceEndMs = 0;
};

// Curves share the object's explicit native material profile and motion clock.
// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰는 형식이다.
struct WORLD_SEQUENCE_MATERIAL_KEY
{
	// WORLD_SEQUENCE_MATERIAL_KEY의 timeMs·value 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const WORLD_SEQUENCE_MATERIAL_KEY&) const = default;
	uint32_t timeMs = 0u;
	array<float, 4> value{};
	bool constant = false;
};
// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰는 형식이다.
struct WORLD_SEQUENCE_MATERIAL_CURVE
{
	// WORLD_SEQUENCE_MATERIAL_CURVE의 parameter·keys 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const WORLD_SEQUENCE_MATERIAL_CURVE&) const = default;
	string parameter;
	vector<WORLD_SEQUENCE_MATERIAL_KEY> keys;
};
// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰고, CWorldSequenceDocument::Try_SampleMaterialParameters에서 매개변수로 받는다.
struct WORLD_SEQUENCE_MATERIAL_TRACK
{
	// WORLD_SEQUENCE_MATERIAL_TRACK의 slotId·curves 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const WORLD_SEQUENCE_MATERIAL_TRACK&) const = default;
	string slotId, materialName;
	vector<WORLD_SEQUENCE_MATERIAL_CURVE> curves;
};

// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰고, WorldSequenceDocument.h의 WORLD_SEQUENCE_TEMPLATE::EffectStartMs에서 매개변수로 받는다.
struct WORLD_SEQUENCE_EFFECT_TRACK
{
	string effectTrackId;
	string slotId;
	string resourceKind = "GROUP";
	string resourceId;
	// V1_EFFECT uses the same authored catalog as the Effect and Sequence tools.
	Engine::bool_t followObject = false;
	// Keep emission/placement facing while excluding the model key rotation and self-spin.
	Engine::bool_t inheritObjectRotation = true;
	Engine::bool_t fitEffectToDuration = false;
	// Repeat finite V1 sources at their native speed, or bound native infinite emitters.
	Engine::bool_t loopEffectToDuration = false;
	string bone;
	string timing = "MOTION_END";
	uint32_t startMs = 0;
	uint32_t durationMs = 1000;
	Engine::float3_t positionOffset = {};
	Engine::float3_t rotationDegrees = {};
	Engine::float3_t scale = {1.f, 1.f, 1.f};
};

// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰고, WorldSequencePlayer_Objects.cpp의 Sample_ObjectCollider에서 매개변수로 받는다.
struct WORLD_SEQUENCE_COLLIDER_TRACK
{
	string colliderTrackId;
	string slotId;
	uint32_t startMs = 0;
	uint32_t durationMs = 1000;
	Engine::float3_t positionOffset = {};
	// CYLINDER uses [radius, halfHeight, radius]; omitted shape remains BOX.
	Engine::float3_t halfExtents = {.5f, .5f, .5f};
	string shape = "BOX";
	// Ground collider yaw is independent of the visual mesh spin.
	Engine::f32_t yawDegrees = 0.f;
	string behavior = "DAMAGE";
	Engine::f32_t damagePercent = 20.f;
	// Bone-local metres: after model import scale, before object placement scale.
	Engine::float3_t gripLocalOffset = {};
	string attachmentBone;
};

// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰는 형식이다.
struct WORLD_SEQUENCE_SOUND_TRACK
{
	// WORLD_SEQUENCE_SOUND_TRACK의 soundTrackId·assetId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const WORLD_SEQUENCE_SOUND_TRACK&) const = default;
	string soundTrackId;
	string assetId;
	uint32_t startMs = 0u;
	uint32_t durationMs = 1u;
	Engine::f32_t volume = 1.f;
	Engine::bool_t loopToDuration = false;
	// Native WAV milliseconds skipped before this occurrence starts.
	uint32_t sourceStartMs = 0u;
};

// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰는 형식이다.
struct WORLD_SEQUENCE_SUBTITLE_TRACK
{
	// WORLD_SEQUENCE_SUBTITLE_TRACK의 subtitleTrackId·stringId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const WORLD_SEQUENCE_SUBTITLE_TRACK&) const = default;
	string subtitleTrackId;
	string stringId;
	string text;
	string position = "NORMAL";
	string slotId;
	uint32_t startMs = 0u;
	uint32_t durationMs = 1u;
};

// WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play에서 지역 선언에 쓰고, WorldObjectTool.cpp의 CWorldObjectTool::Build_State에서 매개변수로 받는다.
struct WORLD_SEQUENCE_TEMPLATE
{
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CutsceneActorSection
	// effect.timing == "MOTION_END" 조건을 만족하는 경우 durationMs를 반환한다. 그 밖에는 effect.startMs를 반환한다.
	uint32_t EffectStartMs(const WORLD_SEQUENCE_EFFECT_TRACK& effect) const noexcept
	{
		return effect.timing == "MOTION_END" ? durationMs : effect.startMs;
	}
	// 호출 위치 · WORLD_SEQUENCE_INSTANCE::CycleSpanMs
	// durationMs + (effectTracks.empty() 조건을 만족하는 경우 0u를 반환한다. 그 밖에는 objectMotion.LastEmissionDelayMs())를 반환한다.
	uint32_t ObjectSpanMs() const noexcept
	{
		return durationMs + (effectTracks.empty() ? 0u : objectMotion.LastEmissionDelayMs());
	}
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::SpanMs
	uint32_t PresentationSpanMs() const noexcept
	{
		uint32_t span = durationMs;
		// 판단 1. span + (effectTracks.empty() 조건을 만족하는 경우 0u를 반환한다. 그 밖에는 objectMotion.LastEmissionDelayMs())를 반환한다.
		for (const auto& effect : effectTracks)
		{
			span = (std::max)(span, EffectStartMs(effect) + effect.durationMs);
		}
		// Finite audio tails retain their own handles without extending the visual owner.
		return span + (effectTracks.empty() ? 0u : objectMotion.LastEmissionDelayMs());
	}
	string sequenceId;
	string displayName;
	string category = "World";
	uint32_t durationMs = 1000;
	WORLD_SEQUENCE_INTERPOLATION interpolation = WORLD_SEQUENCE_INTERPOLATION::SMOOTH_STEP;
	vector<WORLD_SEQUENCE_TRACK> tracks;
	vector<WORLD_SEQUENCE_ANIMATION_TRACK> animationTracks;
	vector<WORLD_SEQUENCE_EFFECT_TRACK> effectTracks;
	vector<WORLD_SEQUENCE_MATERIAL_TRACK> materialTracks;
	vector<WORLD_SEQUENCE_COLLIDER_TRACK> colliderTracks;
	vector<WORLD_SEQUENCE_SOUND_TRACK> soundTracks;
	vector<WORLD_SEQUENCE_SUBTITLE_TRACK> subtitleTracks;
	WORLD_SEQUENCE_OBJECT_MOTION objectMotion;
};

// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Save에서 지역 선언에 쓰고, WorldSequencePlayer.cpp의 CWorldSequencePlayer::Try_ParseTargetId에서 매개변수로 받는다.
struct WORLD_SEQUENCE_BINDING
{
	string slotId;
	WORLD_SEQUENCE_TARGET_KIND targetKind = WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT;
	string targetId;
	// One occurrence replaces only this server NPC's rendering in a live editor.
	string previewNpcPlacementId;
};

enum class WORLD_SEQUENCE_MOTION_END
{
	STOP,
	HOLD,
	LOOP,
	NEXT,
};

// A horizontal circle in the bound placement local space, measured after model import scale.
// WorldSequenceDocument.cpp의 CWorldSequenceDocument::Load_Text에서 지역 선언에 쓰는 형식이다.
struct WORLD_SEQUENCE_WALKABLE_SURFACE
{
	Engine::f32_t radiusM = 1.f;
	Engine::f32_t localHeightM = 0.f;
};

// WorldSequencePlayer.cpp의 CWorldSequencePlayer::Play에서 지역 선언에 쓰고, WorldObjectTool.cpp의 CWorldObjectTool::Build_State에서 매개변수로 받는다.
struct WORLD_SEQUENCE_INSTANCE
{
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	// 완전한 연출을 반복하는 LOOP이면 오브젝트와 연출 중 긴 쪽을 한 주기의 밀리초로 사용한다. 다른 종료 정책에서는 오브젝트 모션 길이를 반환한다.
	uint32_t CycleSpanMs(const WORLD_SEQUENCE_TEMPLATE& sequence) const noexcept
	{
		return motionEnd == WORLD_SEQUENCE_MOTION_END::LOOP && loopFullPresentation
				   ? (std::max)(sequence.ObjectSpanMs(), sequence.PresentationSpanMs())
				   : sequence.ObjectSpanMs();
	}
	string instanceId;
	string templateId;
	Engine::bool_t enabled = true;
	uint32_t startDelayMs = 0;
	Engine::f32_t playbackSpeed = 1.f;
	vector<WORLD_SEQUENCE_BINDING> bindings;
	string anchorKind = "WORLD";
	Engine::float3_t position = {};
	WORLD_SEQUENCE_MOTION_END motionEnd = WORLD_SEQUENCE_MOTION_END::STOP;
	Engine::bool_t loopFullPresentation = false;
	string nextMotionId;
	optional<WORLD_SEQUENCE_WALKABLE_SURFACE> walkableSurface;
};
NS_END
