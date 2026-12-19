#pragma once

#include "EffectElementTransformData.h"
#include "Engine_Defines.h"
#include "Effect_Distribution.h"

NS_BEGIN(Client)

enum class EFFECT_SOURCE_PRESENTATION_STATUS : uint8_t
{
	SOURCE_EXACT,
	RECONSTRUCTED,
	UNRESOLVED,
	END
};

enum class EFFECT_SOURCE_PRESENTATION_PARAMETER_KIND : uint8_t
{
	NUMBER,
	BOOLEAN,
	VECTOR,
	STRING,
	END
};

enum class EFFECT_SOURCE_PRESENTATION_PARAMETER_STATUS : uint8_t
{
	SOURCE_EXPLICIT,
	SOURCE_DISTRIBUTION,
	UNRESOLVED_CLASS_DEFAULT,
	END
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 참조하는 자료형이다.
struct EFFECT_SOURCE_PRESENTATION_PARAMETER_DESC final
{
	string strName;
	EFFECT_SOURCE_PRESENTATION_PARAMETER_KIND eKind = EFFECT_SOURCE_PRESENTATION_PARAMETER_KIND::END;
	EFFECT_SOURCE_PRESENTATION_PARAMETER_STATUS eStatus = EFFECT_SOURCE_PRESENTATION_PARAMETER_STATUS::END;
	string strSourcePropertyPath;
	f64_t fNumberValue = 0.0;
	bool_t bBoolValue = false;
	float4_t vVectorValue{};
	string strStringValue;
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰는 형식이다.
struct EFFECT_SOURCE_PRESENTATION_DESC final
{
	bool_t bEnabled = false;
	string strSchema;
	uint32_t iVersion = 0u;
	string strProfileId;
	EFFECT_SOURCE_PRESENTATION_STATUS eStatus = EFFECT_SOURCE_PRESENTATION_STATUS::END;
	string strSourceObjectPath;
	string strSourceActionCueId;
	string strSourceEventId;
	uint32_t iSourceOccurrenceIndex = 0u;
	f32_t fSourceTimeSeconds = 0.f;
	vector<EFFECT_SOURCE_PRESENTATION_PARAMETER_DESC> Parameters;
};

enum class EFFECT_ATTACHMENT_ORIENTATION : uint32_t
{
	BONE,
	OWNER_YAW,
	CAMERA_VIEW,
	END
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Effect_Playback.cpp의 Matches_TrailAttachment에서 매개변수로 받는다.
struct EFFECT_ACTION_CUE_ATTACHMENT_DESC final
{
	bool_t bEnabled = false;
	bool_t bFollow = false;
	EFFECT_ATTACHMENT_ORIENTATION eOrientation = EFFECT_ATTACHMENT_ORIENTATION::BONE;
	string strSourceAnchorSlotId;
	string strRuntimeAnchorSlotId;
	string strRuntimeBoneName;
	// Empty selects the external character; otherwise this document owns the model.
	string strModelCueId;
	/* Root-snapshot ActionCues are authored in the source character basis.
	   Bone-follow cues already inherit that basis from the prepared model bone,
	   so this correction is valid only for enabled, non-follow attachments. */
	f32_t fSnapshotRootSourceBasisYawDegrees = 0.f;
	EFFECT_TRANSFORM_DESC SocketLocalTransform;
};

// Original Matinee curves remain in UE3 centimetres and Euler XYZ=roll/pitch/yaw.
// Nodes are ordered from the independent actor root to its attached descendants.
enum class EFFECT_SOURCE_TRANSFORM_FRAME : uint8_t
{
	WORLD,
	RELATIVE_TO_INITIAL,
	PARENT,
	END
};

// Effect_Tool_Editing.cpp의 EffectToolDetail::Resolve_ElectricPreviewDestinations에서 지역 선언에 쓰는 형식이다.
struct EFFECT_SOURCE_TRANSFORM_NODE final
{
	string strSourceObjectPath;
	EFFECT_SOURCE_TRANSFORM_FRAME eFrame = EFFECT_SOURCE_TRANSFORM_FRAME::WORLD;
	float3_t vInitialPositionUE3Cm = {0.f, 0.f, 0.f};
	float3_t vInitialEulerDegrees = {0.f, 0.f, 0.f};
	float3_t vScaleUE3 = {1.f, 1.f, 1.f};
	EFFECT_DISTRIBUTION_DESC Position;
	EFFECT_DISTRIBUTION_DESC Euler;
	bool_t bUseQuaternionInterpolation = false;
};

// EFFECT_SOURCE_TRANSFORM_TRACK가 MaterialParameterTracks의 원소로 보관한다. 한 원소에는 strName, bVector 값이 함께 들어간다.
struct EFFECT_SOURCE_MATERIAL_PARAMETER_TRACK final
{
	string strName;
	bool_t bVector = false;
	EFFECT_DISTRIBUTION_DESC Values;
};

// Effect_ArtistMaterial.h의 Apply_ArtistMaterialTrackSamples의 매개변수 형식으로 쓰인다.
struct EFFECT_SOURCE_TRANSFORM_TRACK final
{
	string strSourceOccurrenceId;
	f32_t fSourceTimeOriginSeconds = 0.f;
	float3_t vPreviewOriginUE3Cm = {0.f, 0.f, 0.f};
	vector<EFFECT_SOURCE_TRANSFORM_NODE> Nodes;
	// A direct ParticleParameter driving ColorScaleOverLife alpha at scene time.
	optional<EFFECT_DISTRIBUTION_DESC> AlphaScale;
	// Separate source parameter multipliers retain each original Hermite curve.
	// Repeated factors are meaningful (two modules may consume the same alpha).
	vector<EFFECT_DISTRIBUTION_DESC> AlphaScaleFactors;
	vector<EFFECT_SOURCE_MATERIAL_PARAMETER_TRACK> MaterialParameterTracks;
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰고, Loading_EffectDocumentCodec_DetailIo.cpp의 EffectDocumentCodecDetail::Read_TransformInheritance에서 매개변수로 받는다.
struct EFFECT_TRANSFORM_INHERITANCE_DESC final
{
	bool_t bEnabled = false;
	string strMasterElementId;
};

/* Values the artist re-bound or retuned in the Effect Tool.

   The compiler owns the source recipe, the source material identity and the
   exact resource bindings, and it rewrites all of them on every
   re-materialize. Without this block a Particle carrier has no artist-owned
   material surface at all, so a re-import silently discards every DDS rebind
   and parameter tweak - only Decal carried an exception. Overrides are
   re-applied last, after the compiler stage refreshes the element.

   An override is a tuning decision, never a claim of exactness: it never
   changes graph provenance and never grants product admission. */

NS_END
