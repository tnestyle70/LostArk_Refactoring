#pragma once

#include "Engine_Defines.h"
#include "Effect_Distribution.h"

NS_BEGIN(Client)

/* Cascade owns the spawn volume in particlemodulelocation*; the authored Detail
   only had an axis-aligned min/max box, so a ring or a sphere shell could not be
   written by hand at all.  POINT keeps the historical box, which is what every
   document written before this field existed still means. */
enum class EFFECT_PARTICLE_SPAWN_SHAPE : uint8_t
{
	POINT,
	SPHERE,
	RING,
	BOX,
	END
};

enum class EFFECT_PARTICLE_SPAWN_DISTRIBUTION : uint8_t
{
	RANDOM,
	EVEN,
	END
};

/* Cascade owns the emission direction in particlemodulevelocity* and in the
   velocity flag of the location primitives.  FIXED keeps the historical
   component-wise min/max velocity box. */
enum class EFFECT_PARTICLE_VELOCITY_MODE : uint8_t
{
	FIXED,
	OUTWARD,
	INWARD,
	CONE,
	END
};

/* The attractor is an authored motion layer, not a recovered Cascade module.
   ROOT_LOCAL lets several independently transformed occurrences converge on
   one effect/caster centre. ELEMENT_LOCAL keeps a self-contained carrier
   centred on its own authored transform. */
enum class EFFECT_PARTICLE_ATTRACTOR_TARGET_SPACE : uint8_t
{
	ROOT_LOCAL,
	ELEMENT_LOCAL,
	END
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_ParticleSpawnShape에서 매개변수로 받는다.
struct EFFECT_PARTICLE_SPAWN_SHAPE_DESC final
{
	EFFECT_PARTICLE_SPAWN_SHAPE eKind = EFFECT_PARTICLE_SPAWN_SHAPE::POINT;
	EFFECT_PARTICLE_SPAWN_DISTRIBUTION eDistribution = EFFECT_PARTICLE_SPAWN_DISTRIBUTION::RANDOM;
	/* Outer radius in Client metres for SPHERE and RING. */
	f32_t fRadius = 0.f;
	/* Inner radius in Client metres.  RING uses it as the hole, SPHERE as the
	   shell floor; must stay at or below fRadius. */
	f32_t fInnerRadius = 0.f;
	/* Half-extents in Client metres for BOX. */
	float3_t vExtents = {0.f, 0.f, 0.f};
	/* Angular span the shape is allowed to occupy, centred on +X of the Element.
	   360 is the whole circle or sphere. */
	f32_t fArcDegrees = 360.f;
};

enum class EFFECT_PARTICLE_ORIENTATION_MODE : uint8_t
{
	FIXED,
	GROUND_RADIAL_OUTWARD,
	GROUND_RADIAL_INWARD,
	GROUND_TANGENT_CLOCKWISE,
	GROUND_TANGENT_COUNTER_CLOCKWISE,
	END
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_ParticleInitialOrientation에서 매개변수로 받는다.
struct EFFECT_PARTICLE_INITIAL_ORIENTATION_DESC final
{
	// 대표 호출 위치 · Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Write_Detail
	// eMode 값이 EFFECT_PARTICLE_ORIENTATION_MODE::FIXED와 같은 경우 그리고 fOffsetDegrees 값이 0.f와 같은 경우 true를 반환한다.
	bool_t Is_Default() const
	{
		return eMode == EFFECT_PARTICLE_ORIENTATION_MODE::FIXED && fOffsetDegrees == 0.f;
	}
	EFFECT_PARTICLE_ORIENTATION_MODE eMode = EFFECT_PARTICLE_ORIENTATION_MODE::FIXED;
	f32_t fOffsetDegrees = 0.f;
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_ParticleInitialVelocity에서 매개변수로 받는다.
struct EFFECT_PARTICLE_INITIAL_VELOCITY_DESC final
{
	EFFECT_PARTICLE_VELOCITY_MODE eMode = EFFECT_PARTICLE_VELOCITY_MODE::FIXED;
	/* Metres per second, [minimum, maximum]; ignored while eMode is FIXED. */
	float2_t vSpeedRange = {0.f, 0.f};
	/* Half-angle of the CONE around the Element +Y axis, in degrees. */
	f32_t fConeAngleDegrees = 0.f;
	/* Optional uniform solid-angle sampling; false keeps the historical
	   uniform-polar-angle distribution and random stream. */
	bool_t bUniformSolidAngle = false;
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_ParticleTargetAttractor에서 매개변수로 받는다.
struct EFFECT_PARTICLE_TARGET_ATTRACTOR_DESC final
{
	// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
	// vTargetOffset.x, vTargetOffset.y, vTargetOffset.z 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
	bool_t Is_Default() const
	{
		return !bEnabled && eTargetSpace == EFFECT_PARTICLE_ATTRACTOR_TARGET_SPACE::ROOT_LOCAL &&
			   vTargetOffset.x == 0.f && vTargetOffset.y == 0.f && vTargetOffset.z == 0.f &&
			   vActiveNormalized.x == 0.f && vActiveNormalized.y == 1.f && fRadialAcceleration == 0.f &&
			   fTangentialAcceleration == 0.f && fMaximumSpeed == 1.f && fConvergenceRadius == 0.05f &&
			   fArrivalDamping == 0.f;
	}
	bool_t bEnabled = false;
	EFFECT_PARTICLE_ATTRACTOR_TARGET_SPACE eTargetSpace = EFFECT_PARTICLE_ATTRACTOR_TARGET_SPACE::ROOT_LOCAL;
	/* Metres in the selected target space. */
	float3_t vTargetOffset = {0.f, 0.f, 0.f};
	/* Particle-normalized active interval. */
	float2_t vActiveNormalized = {0.f, 1.f};
	/* World metres per second squared. Tangential acceleration is signed around
	   world +Y, independent of Element pitch and non-uniform scale. */
	f32_t fRadialAcceleration = 0.f;
	f32_t fTangentialAcceleration = 0.f;
	/* World metres per second; required and positive while enabled. */
	f32_t fMaximumSpeed = 1.f;
	/* World-metre radius. Entering it captures the particle at the target. */
	f32_t fConvergenceRadius = 0.05f;
	/* Per-second damping, weighted by the physically derived braking radius. */
	f32_t fArrivalDamping = 0.f;
};

/* Authored trim over a source-owned Element.

   Clearing SourceRecipe.bEnabled is not a per-axis gate: it swaps the whole
   simulator, and only 109 of the 4,609 source-owned particle Elements in the
   corpus have a module stack the authored schema can express.  The other 4,500
   carry rotation, mesh rotation, camera offset, sub-UV, orbit or a shader
   dynamic parameter that the flip would silently stop running.

   These factors multiply the source's own count, size, lifetime, velocity,
   rotation, alpha and emitter delay instead of replacing the source recipe,
   which leaves every module the authored schema does not understand running. */
// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_ParticleSourceScale에서 매개변수로 받는다.
struct EFFECT_PARTICLE_SOURCE_SCALE_DESC final
{
	// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_SizeDetail
	// f 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
	bool_t Is_Default() const
	{
		return 1.f == fCount && 1.f == fSize && 1.f == fLifeTime && 1.f == fSpeed && 1.f == fRotation &&
			   1.f == fAlpha && 1.f == fSpawnDelay;
	}
	/* Scales the source spawn rate and burst count together. */
	f32_t fCount = 1.f;
	/* Scales the source start size on both axes. */
	f32_t fSize = 1.f;
	/* Scales the source particle lifetime. */
	f32_t fLifeTime = 1.f;
	/* Scales the source spawn velocity, so the burst reaches further or
	   nearer without touching the modules that produced its direction. */
	f32_t fSpeed = 1.f;
	/* Scales source-owned initial rotation and update rotation rates for both
	   the sprite roll and the mesh particle spin. */
	f32_t fRotation = 1.f;
	/* Scales the source colour alpha. The RGB the modules chose is kept. */
	f32_t fAlpha = 1.f;
	/* Scales the emitter's own start delay, which slides this Element inside
	   the cue without editing the cue. */
	f32_t fSpawnDelay = 1.f;
};

// Effect_Playback.cpp의 CEffectPlayback::Rebuild_Frame에서 지역 선언에 쓰고, CEffectPlayback::Sample_AuthoredSpawnPosition에서 매개변수로 받는다.
struct EFFECT_PARTICLE_DESC final
{
	uint32_t iMaxParticles = 256u;
	f32_t fSpawnRatePerSecond = 20.f;
	/* Opt-in direct-authored world-space lattice.  Zero preserves the legacy
	   time-rate emitter; a positive value places birth centres by travelled
	   world distance and therefore ignores random position ranges. */
	f32_t fFixedCenterSpacingWorldUnits = 0.f;
	uint32_t iBurstCount = 0u;
	uint32_t iRandomSeed = 1u;
	float2_t vLifeTimeSeconds = {0.5f, 1.f};
	float3_t vInitialPositionMin = {0.f, 0.f, 0.f};
	float3_t vInitialPositionMax = {0.f, 0.f, 0.f};
	float3_t vInitialVelocityMin = {-0.5f, 1.f, -0.5f};
	float3_t vInitialVelocityMax = {0.5f, 2.f, 0.5f};
	float3_t vAcceleration = {0.f, -1.f, 0.f};
	float2_t vStartSize = {0.2f, 0.2f};
	float2_t vEndSize = {0.f, 0.f};
	bool_t bLocalSpace = true;
	bool_t bBillboard = true;
	/* Direct-authored sprite dynamics. Defaults do not consume extra randoms
	   or change the existing emitter-clock UV animation. */
	f32_t fDrag = 0.f;
	float2_t vRotationRangeDegrees = {0.f, 0.f};
	float2_t vSpinRangeDegreesPerSecond = {0.f, 0.f};
	bool_t bSubUVOverLife = false;
	uint32_t iDynamicParameterComponentMask = 0u;
	float4_t vDynamicParameterStart{};
	float4_t vDynamicParameterEnd{};
	/* These descriptors default to the historical POINT/random/FIXED behaviour,
	   so a document that omits them spawns exactly as it did before the fields
	   existed. */
	EFFECT_PARTICLE_SPAWN_SHAPE_DESC SpawnShape;
	EFFECT_PARTICLE_INITIAL_ORIENTATION_DESC InitialOrientation;
	EFFECT_PARTICLE_INITIAL_VELOCITY_DESC InitialVelocity;
	EFFECT_PARTICLE_TARGET_ATTRACTOR_DESC TargetAttractor;
	/* Read only while SourceRecipe.bEnabled; all ones means untouched. */
	EFFECT_PARTICLE_SOURCE_SCALE_DESC SourceScale;
};

NS_END
