#pragma once

#include "Client_Defines.h"
#include "EffectDataFormat.h"

NS_BEGIN(Client)

enum class EFFECT_VISUAL_PROGRAM_FAMILY : uint8_t
{
	MESH_PARTICLE,
	SPRITE_PARTICLE,
	DECAL_PARTICLE,
	CASCADE_RIBBON,
	ANIMATION_TRAIL,
	LIGHT_PARTICLE,
	SCREEN_POST,
	END,
};

enum class EFFECT_VISUAL_PROGRAM_DISPOSITION : uint8_t
{
	ADMITTED_BOUNDED,
	FAIL_CLOSED,
	END,
};

enum class EFFECT_VISUAL_PROGRAM_PROJECTION_KIND : uint8_t
{
	SOURCE_RECIPE_OVERLAY_V1,
	ADAPTER_PACKET_V1,
	END,
};

enum class EFFECT_VISUAL_PROGRAM_VALUE_DISPOSITION : uint8_t
{
	CONSUMED,
	SUPPRESSED,
	END,
};

enum class EFFECT_VISUAL_PROGRAM_VALUE_VARIANT : uint8_t
{
	F64,
	F64X4,
	TEXTURE_ID,
	BOOLEAN,
	ENUM_STRING,
	END,
};

// Effect_VisualProgramCorpus.cpp의 Initialize_SourceOwnedSupplementalIdentity에서 strEffectAssetId·strOccurrenceId 필드에 값을 기록한다.
// Effect_VisualProgramCorpus.cpp의 CEffectVisualProgramCorpusCodec::Find_Row에서 strOccurrenceId 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_SELECTOR final
{
	string strEffectAssetId;
	string strOccurrenceId;
	string strSelectorSha256;
};

// EFFECT_VISUAL_PROGRAM_ROW가 SourceIdentity 멤버로 함께 보관하는 상태다. strSourceRowId, strSourceRowSha256 값은 이 멤버에 속한다.
struct EFFECT_VISUAL_PROGRAM_SOURCE_IDENTITY final
{
	string strSourceRowId;
	string strSourceRowSha256;
	string strSourceRecordId;
	string strSourceRecordSha256;
	string strSourceRecipeSha256;
	string strModuleClosureSha256;
	uint32_t iModuleCount = 0u;
};

// Effect_VisualProgramCorpus.cpp의 Initialize_SourceOwnedSupplementalIdentity에서 strTargetElementId·strTargetPayloadRawSha256 필드에 값을 기록한다.
struct EFFECT_VISUAL_PROGRAM_TARGET_IDENTITY final
{
	string strTargetElementId;
	string strTargetRecordSha256;
	string strTargetPayloadRawSha256;
};

// Effect_Tool_CatalogPreview.cpp의 EffectToolDetail::VisualProgramResourceSlotSummary에서 strSlotId 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW final
{
	string strRole;
	string strSlotId;
	string strAssetId;
	string strResolutionStatus;
	string strRawSha256;
	uint64_t iByteCount = 0u;
	string strShaderRegister;
	string strSourceChannel;
};

// EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_PACKET가 Inputs의 원소로 보관한다. 한 원소에는 strInputId, strNormalizedParameterName 값이 함께 들어간다.
struct EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_INPUT final
{
	string strInputId;
	string strNormalizedParameterName;
	string strRowSha256;
	EFFECT_VISUAL_PROGRAM_VALUE_VARIANT eVariant = EFFECT_VISUAL_PROGRAM_VALUE_VARIANT::END;
	EFFECT_VISUAL_PROGRAM_VALUE_DISPOSITION eDisposition = EFFECT_VISUAL_PROGRAM_VALUE_DISPOSITION::END;
	optional<double> fScalarValue;
	optional<array<double, 4u>> vVectorValue;
	string strTextureId;
	optional<uint32_t> iPackedScalarIndex;
	optional<uint32_t> iPackedVectorIndex;
};

// EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_PACKET가 StaticBindings의 원소로 보관한다. 한 원소에는 strBindingId, strNormalizedParameterName 값이 함께 들어간다.
struct EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_STATIC final
{
	string strBindingId;
	string strNormalizedParameterName;
	string strRowSha256;
	string strPolicyRowId;
	bool_t bSourceValue = false;
	bool_t bSelectedValue = false;
};

// EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_PACKET가 RenderBindings의 원소로 보관한다. 한 원소에는 strBindingId, strFieldName 값이 함께 들어간다.
struct EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_RENDER final
{
	string strBindingId;
	string strFieldName;
	string strRowSha256;
	string strSourceStatus;
	string strSourceFidelity;
	EFFECT_VISUAL_PROGRAM_VALUE_VARIANT eVariant = EFFECT_VISUAL_PROGRAM_VALUE_VARIANT::END;
	EFFECT_VISUAL_PROGRAM_VALUE_DISPOSITION eDisposition = EFFECT_VISUAL_PROGRAM_VALUE_DISPOSITION::END;
	optional<bool_t> bValue;
	string strEnumValue;
	optional<double> fValue;
};

// Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_VisualProgramAdapter에서 bSrgb·strAssetId 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_SRV final
{
	string strRole;
	string strAssetId;
	string strRawSha256;
	uint64_t iByteCount = 0u;
	string strShaderRegister;
	string strSourceChannel;
	string strRuntimeSamplerRegister;
	string strSourceSamplerEvidence;
	string strSamplerPolicy;
	string strLinearFormat;
	bool_t bSrgb = false;
	uint32_t iWidth = 0u;
	uint32_t iHeight = 0u;
	uint32_t iMipCount = 0u;
	uint32_t iArraySize = 0u;
};

// Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_VisualProgramAdapter에서 InputConsumedMask·InputSuppressedMask 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_PACKET final
{
	uint32_t iPacketVersion = 0u;
	string strAdapterId;
	bool_t bBoundedSemanticReplay = false;
	bool_t bNativeExecution = false;
	bool_t bNativeVertexFactoryAdmitted = false;
	bool_t bNativeMrtAdmitted = false;
	string strRuntimeCarrier;
	string strNativeVertexFactoryCandidate;
	string strNativeVertexShaderSha256;
	string strNativePixelShaderSha256;
	string strRenderProfile;
	uint32_t iPassIndex = 0u;
	string strRasterizerState;
	string strDepthStencilState;
	string strBlendState;
	uint32_t iStencilReference = 0u;
	uint32_t iOpcode = 0u;
	uint32_t iTextureLaneCount = 0u;
	uint32_t iTextureMask = 0u;
	uint32_t iDynamicConsumedMask = 0u;
	uint32_t iDynamicSuppressedMask = 0u;
	uint32_t iParticleColorPolicy = 0u;
	uint32_t iParticleColorConsumedMask = 0u;
	uint32_t iParticleColorSuppressedMask = 0u;
	array<uint32_t, 2u> InputConsumedMask{};
	array<uint32_t, 2u> InputSuppressedMask{};
	array<uint32_t, 3u> VectorComponentConsumedMask{};
	array<uint32_t, 3u> VectorComponentSuppressedMask{};
	uint32_t iStaticSelectedMask = 0u;
	uint32_t iStaticConsumedMask = 0u;
	uint32_t iStaticSuppressedMask = 0u;
	uint32_t iRenderConsumedMask = 0u;
	uint32_t iRenderSuppressedMask = 0u;
	vector<EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_INPUT> Inputs;
	vector<EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_STATIC> StaticBindings;
	vector<EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_RENDER> RenderBindings;
	array<double, 22u> PackedScalars{};
	array<array<double, 4u>, 3u> PackedVectors{};
	array<EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_SRV, 6u> Srvs{};
	vector<string> PreservedLimitations;
	string strPacketSha256;
};

// Effect_VisualProgramCorpus.cpp의 Copy_SourceRuntimeTiming에서 fAfterImageSeconds·fDissolveStartNormalized 필드에 값을 기록한다.
struct EFFECT_VISUAL_PROGRAM_TRAIL_TIMING final
{
	double fStartDelaySeconds = 0.0;
	double fLifeTimeSeconds = 0.0;
	double fAfterImageSeconds = 0.0;
	double fDissolveStartNormalized = 0.0;
};

// Effect_VisualProgramCorpus.cpp의 Copy_SourceRuntimeAttachment에서 bEnabled·bFollow 필드에 값을 기록한다.
// Effect_Playback.cpp의 Matches_TrailAttachment에서 bEnabled 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_TRAIL_ATTACHMENT final
{
	bool_t bEnabled = false;
	bool_t bFollow = false;
	string strSourceAnchorSlotId;
	string strRuntimeAnchorSlotId;
	string strRuntimeBoneName;
	double fSnapshotRootSourceBasisYawDegrees = 0.0;
	array<double, 3u> vPosition{};
	array<double, 3u> vRotationDegrees{};
	array<double, 3u> vScale{1.0, 1.0, 1.0};
};

// Effect_VisualProgramCorpus.cpp의 Copy_SourceRuntimeTrail에서 bFaceCamera·fEndWidth 필드에 값을 기록한다.
// Effect_Playback.cpp의 Matches_TrailGeometry에서 iMaxPoints 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_TRAIL_GEOMETRY final
{
	uint32_t iMaxPoints = 0u;
	double fPointLifeTimeSeconds = 0.0;
	double fSampleIntervalSeconds = 0.0;
	double fMinimumDistance = 0.0;
	double fStartWidth = 0.0;
	double fEndWidth = 0.0;
	bool_t bFaceCamera = false;
};

// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedRuntimeHistory에서 fRelativeTimeSeconds·vControlPointUE3Cm 필드에 값을 기록한다.
// Effect_Playback.cpp의 Interpolate_BakedEdgeHistorySample에서 fRelativeTimeSeconds 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_SAMPLE final
{
	double fRelativeTimeSeconds = 0.0;
	array<double, 3u> vFirstEdgeUE3Cm{};
	array<double, 3u> vControlPointUE3Cm{};
	array<double, 3u> vSecondEdgeUE3Cm{};
};

// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedRuntimeHistory에서 fPlaybackClampSeconds·fSourceEndTimeSeconds 필드에 값을 기록한다.
// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedAnimationTrail에서 fPlaybackClampSeconds·strCoordinateBasis 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_HISTORY final
{
	string strHistoryId;
	string strSourceKind;
	string strSourceArtifactPath;
	string strSourceArtifactRawSha256;
	string strCoordinateBasis;
	double fSourceEndTimeSeconds = 0.0;
	double fPlaybackClampSeconds = 0.0;
	uint32_t iSampleCount = 0u;
	vector<EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_SAMPLE> Samples;
	string strSamplesSha256;
	string strHistorySha256;
};

// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedCascadeRibbon에서 PreservedLimitations·bBoundedSemanticReplay 필드에 값을 기록한다.
// Effect_VisualProgramCorpus.cpp의 Materialize_CascadeRibbonSupplemental에서 Trail·iOperationalMaxPoints 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_CASCADE_RIBBON_PACKET final
{
	uint32_t iPacketVersion = 0u;
	string strAdapterId;
	bool_t bBoundedSemanticReplay = false;
	bool_t bNativeExecution = false;
	string strRuntimeCarrier;
	string strTypeDataStableId;
	string strTypeDataClassName;
	string strTypeDataObjectPath;
	string strTypeDataModuleSha256;
	string strResolvedRendererShape;
	double fTilingDistance = 0.0;
	double fDistanceTessellationStepSize = 0.0;
	double fTangentTessellationScalar = 0.0;
	double fLodValidity = 0.0;
	uint32_t iOperationalMaxPoints = 0u;
	EFFECT_VISUAL_PROGRAM_TRAIL_TIMING Timing;
	EFFECT_VISUAL_PROGRAM_TRAIL_ATTACHMENT Attachment;
	EFFECT_VISUAL_PROGRAM_TRAIL_GEOMETRY Trail;
	string strSourceRecipeSha256;
	string strModuleClosureSha256;
	uint32_t iModuleCount = 0u;
	vector<string> PreservedLimitations;
	string strPacketSha256;
};

// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedAnimationTrail에서 PreservedLimitations·bBoundedSemanticReplay 필드에 값을 기록한다.
// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedAnimationTrail에서 fDurationSeconds·fGlobalTimeSeconds 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_PACKET final
{
	uint32_t iPacketVersion = 0u;
	string strAdapterId;
	bool_t bBoundedSemanticReplay = false;
	bool_t bNativeExecution = false;
	string strRuntimeCarrier;
	string strSourceNotifyType;
	string strSourceEventId;
	string strSourceEventRecordSha256;
	string strSourceAsset;
	string strClip;
	double fLocalTimeSeconds = 0.0;
	double fGlobalTimeSeconds = 0.0;
	double fDurationSeconds = 0.0;
	string strTargetElementId;
	EFFECT_VISUAL_PROGRAM_TRAIL_TIMING TargetTiming;
	EFFECT_VISUAL_PROGRAM_TRAIL_ATTACHMENT Attachment;
	EFFECT_VISUAL_PROGRAM_TRAIL_GEOMETRY Trail;
	string strHistoryId;
	string strHistorySha256;
	double fPlaybackClampSeconds = 0.0;
	string strCoordinateBasis;
	vector<string> PreservedLimitations;
	string strPacketSha256;
};

enum class EFFECT_VISUAL_PROGRAM_BAKED_EDGE_LANE : uint8_t
{
	FIRST_EDGE,
	END,
};

// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedBakedEdgeLight에서 bEnabled·fFalloffExponent 필드에 값을 기록한다.
struct EFFECT_VISUAL_PROGRAM_LIGHT_PROFILE final
{
	bool_t bEnabled = false;
	string strProfileId;
	string strStatus;
	double fRange = 0.0;
	double fIntensity = 0.0;
	array<double, 4u> vColor{};
	array<double, 4u> vAmbient{};
	double fFalloffExponent = 0.0;
};

// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedBakedEdgeLight에서 PreservedLimitations·bBoundedSemanticReplay 필드에 값을 기록한다.
// Effect_VisualProgramCorpus.cpp의 Build_SourceOwnedBakedEdgeLight에서 fActiveDurationSeconds·fActiveStartSeconds 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_BAKED_EDGE_LIGHT_PACKET final
{
	uint32_t iPacketVersion = 0u;
	string strAdapterId;
	bool_t bBoundedSemanticReplay = false;
	bool_t bNativeExecution = false;
	string strRuntimeCarrier;
	string strSourceEventId;
	string strSourceEventRecordSha256;
	string strTargetElementId;
	string strHistoryId;
	string strHistorySha256;
	EFFECT_VISUAL_PROGRAM_BAKED_EDGE_LANE eLane = EFFECT_VISUAL_PROGRAM_BAKED_EDGE_LANE::END;
	double fActiveStartSeconds = 0.0;
	double fActiveDurationSeconds = 0.0;
	double fActiveEndSeconds = 0.0;
	double fHistoryPlaybackClampSeconds = 0.0;
	string strCoordinateBasis;
	string strAttachmentEvidenceStatus;
	EFFECT_VISUAL_PROGRAM_LIGHT_PROFILE TargetLight;
	vector<string> PreservedLimitations;
	string strPacketSha256;
};

// Effect_VisualProgramCorpus.cpp의 CEffectVisualProgramCorpusCodec::Create_DocumentProjection에서 LocalDecalPacket·Selector 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_ROW final
{
	EFFECT_VISUAL_PROGRAM_SELECTOR Selector;
	EFFECT_VISUAL_PROGRAM_FAMILY eFamily = EFFECT_VISUAL_PROGRAM_FAMILY::END;
	EFFECT_VISUAL_PROGRAM_DISPOSITION eDisposition = EFFECT_VISUAL_PROGRAM_DISPOSITION::END;
	string strAdapterId;
	string strPacketLayout;
	string strFidelity;
	bool_t bTuningEligibleTransform = false;
	EFFECT_VISUAL_PROGRAM_SOURCE_IDENTITY SourceIdentity;
	optional<EFFECT_VISUAL_PROGRAM_TARGET_IDENTITY> TargetIdentity;
	vector<EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW> Resources;
	optional<EFFECT_VISUAL_PROGRAM_LOCAL_DECAL_PACKET> LocalDecalPacket;
	vector<string> AdmissionBlockers;
	string strRowSha256;
};

// Effect_VisualProgramCorpus.cpp의 Initialize_SourceOwnedSupplementalIdentity에서 bTuningEligibleTransform·eDisposition 필드에 값을 기록한다.
// Effect_VisualProgramCorpus.cpp의 CEffectVisualProgramCorpusCodec::Create_DocumentProjection에서 AnimationTrailPacket·BakedEdgeLightPacket 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT final
{
	EFFECT_VISUAL_PROGRAM_SELECTOR Selector;
	EFFECT_VISUAL_PROGRAM_FAMILY eFamily = EFFECT_VISUAL_PROGRAM_FAMILY::END;
	EFFECT_VISUAL_PROGRAM_DISPOSITION eDisposition = EFFECT_VISUAL_PROGRAM_DISPOSITION::END;
	string strAdapterId;
	string strPacketLayout;
	string strFidelity;
	bool_t bTuningEligibleTransform = false;
	string strSourceRecordId;
	string strSourceRecordSha256;
	string strSourcePayloadRawSha256;
	EFFECT_VISUAL_PROGRAM_TARGET_IDENTITY TargetIdentity;
	string strStageId;
	string strSourceEventId;
	double fSourceTimelineSeconds = 0.0;
	double fLocalTimeSeconds = 0.0;
	double fDurationSeconds = 0.0;
	vector<EFFECT_VISUAL_PROGRAM_RESOURCE_PACKET_ROW> Resources;
	optional<EFFECT_VISUAL_PROGRAM_CASCADE_RIBBON_PACKET> CascadeRibbonPacket;
	optional<EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_PACKET> AnimationTrailPacket;
	optional<EFFECT_VISUAL_PROGRAM_BAKED_EDGE_LIGHT_PACKET> BakedEdgeLightPacket;
	vector<string> AdmissionBlockers;
	string strRowSha256;
};

// Effect_VisualProgramCorpus.cpp의 CEffectVisualProgramCorpusCodec::Create_DocumentProjection에서 BakedEdgeHistories·eProjectionKind 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM final
{
	string strEffectAssetId;
	EFFECT_VISUAL_PROGRAM_PROJECTION_KIND eProjectionKind = EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::END;
	string strBaseDocumentRawSha256;
	string strBaseDocumentCanonicalSha256;
	string strBaseDocumentTypedCodecSha256;
	uint64_t iProjectedDocumentCanonicalByteCount = 0u;
	string strProjectedDocumentSha256;
	string strProjectedDocumentTypedCodecSha256;
	shared_ptr<const EFFECT_DOCUMENT_DESC> pProjectedDocument;
	vector<EFFECT_VISUAL_PROGRAM_ROW> VisualRows;
	vector<EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT> SupplementalElements;
	vector<EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_HISTORY> BakedEdgeHistories;
	string strProgramSha256;
};

// Effect_VisualProgramCorpus.cpp의 CEffectVisualProgramCorpusCodec::Find_Program에서 Programs 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_CORPUS final
{
	uint32_t iFormatVersion = 0u;
	string strRuntimeId;
	string strSourceCorpusArtifactSha256;
	uint32_t iDeclaredProgramCount = 0u;
	uint32_t iDeclaredSourceRecipeOverlayProgramCount = 0u;
	uint32_t iDeclaredAdapterPacketProgramCount = 0u;
	uint32_t iDeclaredVisualRowCount = 0u;
	uint32_t iDeclaredSourceRecipeOverlayCount = 0u;
	uint32_t iDeclaredLocalDecalAdapterPacketCount = 0u;
	uint32_t iDeclaredCascadeRibbonVisualRowCount = 0u;
	uint32_t iDeclaredSupplementalElementCount = 0u;
	uint32_t iDeclaredArtistFCascadeRibbonElementCount = 0u;
	uint32_t iDeclaredArtistTCascadeRibbonElementCount = 0u;
	uint32_t iDeclaredAnimationTrailElementCount = 0u;
	uint32_t iDeclaredBakedEdgeLightElementCount = 0u;
	uint32_t iDeclaredFailClosedCount = 0u;
	uint32_t iDeclaredExtensionCanaryCount = 0u;
	vector<EFFECT_VISUAL_PROGRAM> Programs;
	string strArtifactSha256;
};

/* Only CEffectVisualProgramCorpusCodec can construct this token.  Playback
   accepts the token rather than a caller-provided boolean so an ordinary
   authoring document cannot opt itself into source-module execution. */
// Effect_VisualProgramCorpus.cpp의 CEffectVisualProgramCorpusCodec::Create_DocumentProjection에서 m_AdmittedRows·m_AdmittedSelectors 필드에 값을 기록한다.
struct EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION final
{
public:
	// 직접 호출 · CEffectVisualProgramCorpusCodec::Build_ElementAuthoringPresetStage(Effect_VisualProgramCorpus.cpp)
	// 투영 객체가 공유 소유하는 이펙트 문서를 읽기 전용 참조로 제공한다. 유효한 문서가 연결된 상태에서 이 참조를 사용한다.
	const EFFECT_DOCUMENT_DESC& Get_Document() const
	{
		return *m_pDocument;
	}
	// 소유 객체의 m_pDocument에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectVisualProgramCorpusCodec::Create_DocumentOwnedRuntimeProjection(Effect_VisualProgramCorpus.cpp)
	const shared_ptr<const EFFECT_DOCUMENT_DESC>& Get_DocumentShared() const
	{
		return m_pDocument;
	}
	// 소유 객체의 m_strEffectAssetId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectVisualProgramCorpusCodec::Build_ElementAuthoringPresetStage(Effect_VisualProgramCorpus.cpp)
	const string& Get_EffectAssetId() const
	{
		return m_strEffectAssetId;
	}
	// 소유 객체의 m_strProgramSha256에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectVisualProgramCorpusCodec::Derive_TransformTunedProjection(Effect_VisualProgramCorpus.cpp)
	const string& Get_ProgramSha256() const
	{
		return m_strProgramSha256;
	}
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_BindResource
	// 이 객체에 저장된 m_eProjectionKind 값을 반환한다.
	EFFECT_VISUAL_PROGRAM_PROJECTION_KIND Get_ProjectionKind() const
	{
		return m_eProjectionKind;
	}
	// 소유 객체의 m_strBaseDocumentCanonicalSha256에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectVisualProgramCorpusCodec::Create_DocumentOwnedRuntimeProjection(Effect_VisualProgramCorpus.cpp)
	const string& Get_BaseDocumentCanonicalSha256() const
	{
		return m_strBaseDocumentCanonicalSha256;
	}
	// 소유 객체의 m_strProjectedDocumentSha256에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectVisualProgramCorpusCodec::Create_DocumentOwnedRuntimeProjection(Effect_VisualProgramCorpus.cpp)
	const string& Get_ProjectedDocumentSha256() const
	{
		return m_strProjectedDocumentSha256;
	}
	// 소유 객체의 m_strAdmissionTokenSha256에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectVisualProgramCorpusCodec::Derive_TransformTunedProjection(Effect_VisualProgramCorpus.cpp)
	const string& Get_AdmissionTokenSha256() const
	{
		return m_strAdmissionTokenSha256;
	}
	// 소유 객체의 m_AdmittedSelectors에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectVisualProgramCorpusCodec::Derive_TransformTunedProjection(Effect_VisualProgramCorpus.cpp)
	const vector<EFFECT_VISUAL_PROGRAM_SELECTOR>& Get_AdmittedSelectors() const
	{
		return m_AdmittedSelectors;
	}
	// 소유 객체의 m_AdmittedRows에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectVisualProgramCorpusCodec::Build_ElementAuthoringPresetStage(Effect_VisualProgramCorpus.cpp)
	const vector<EFFECT_VISUAL_PROGRAM_ROW>& Get_AdmittedRows() const
	{
		return m_AdmittedRows;
	}
	// 소유 객체의 m_AdmittedSupplementalElements에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectVisualProgramCorpusCodec::Build_ElementAuthoringPresetStage(Effect_VisualProgramCorpus.cpp)
	const vector<EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT>& Get_AdmittedSupplementalElements() const
	{
		return m_AdmittedSupplementalElements;
	}
	// 소유 객체의 m_BakedEdgeHistories에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectVisualProgramCorpusCodec::Derive_TransformTunedProjection(Effect_VisualProgramCorpus.cpp)
	const vector<EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_HISTORY>& Get_BakedEdgeHistories() const
	{
		return m_BakedEdgeHistories;
	}
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Build_BakedAnimationTrail
	const EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_HISTORY* Find_BakedEdgeHistory(string_view strHistoryId) const;
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence
	const EFFECT_VISUAL_PROGRAM_ROW* Find_RowByOccurrenceId(string_view strOccurrenceId) const;
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Sample_Trail (strTargetElementId에 Element.strElementId 전달)
	const EFFECT_VISUAL_PROGRAM_ROW* Find_RowByTargetElementId(string_view strTargetElementId) const;
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_SelectVisualOccurrence
	const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT* Find_SupplementalElementByOccurrenceId(
		string_view strOccurrenceId) const;
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Sample_Trail (strTargetElementId에 Element.strElementId 전달)
	const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT* Find_SupplementalElementByTargetElementId(
		string_view strTargetElementId) const;
	// 대표 호출 위치 · Loading_EffectCatalog.cpp의 CEffectCatalog::Stage_ProductLoadTarget
	// m_pDocument가 유효한 경우 그리고 m_eProjectionKind 값이 EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::END와 다른 경우 그리고 m_strAdmissionTokenSha256가 비어 있지 않은 경우 true를 반환한다.
	bool_t Is_Valid() const
	{
		return nullptr != m_pDocument && m_eProjectionKind != EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::END &&
			   !m_strAdmissionTokenSha256.empty();
	}

private:
	friend class CEffectVisualProgramCorpusCodec;
	shared_ptr<const EFFECT_DOCUMENT_DESC> m_pDocument;
	EFFECT_VISUAL_PROGRAM_PROJECTION_KIND m_eProjectionKind = EFFECT_VISUAL_PROGRAM_PROJECTION_KIND::END;
	string m_strEffectAssetId;
	string m_strProgramSha256;
	string m_strBaseDocumentCanonicalSha256;
	string m_strProjectedDocumentSha256;
	string m_strAdmissionTokenSha256;
	vector<EFFECT_VISUAL_PROGRAM_SELECTOR> m_AdmittedSelectors;
	vector<EFFECT_VISUAL_PROGRAM_ROW> m_AdmittedRows;
	vector<EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT> m_AdmittedSupplementalElements;
	vector<EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_HISTORY> m_BakedEdgeHistories;
};

// Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft에서 strEffectAssetId·strOccurrenceId 필드에 값을 기록한다.
// Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_OpenVisualProgramElementForAuthoring에서 strEffectAssetId·strOccurrenceId 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_ELEMENT_PRESET_REQUEST final
{
	string strEffectAssetId;
	string strOccurrenceId;
	string strRowSha256;
	string strTargetElementId;
	string strSourceRecordId;
};

// Effect_VisualProgramCorpus.cpp의 CEffectVisualProgramCorpusCodec::Build_ElementAuthoringPresetStage에서 Element·Identity 필드에 값을 기록한다.
// Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_OpenVisualProgramElementForAuthoring에서 Identity·pProjection 값을 읽는다.
struct EFFECT_VISUAL_PROGRAM_ELEMENT_PRESET_STAGE final
{
	// 호출 위치 · Effect_VisualProgramCorpus.cpp의 CEffectVisualProgramCorpusCodec::Build_ElementAuthoringPresetStage
	// 투영과 원본 계열이 유효하고 에셋·발생 위치·행 해시·원본 기록 ID가 있는지 확인한다. 복원한 요소 ID도 요청한 대상 요소와 일치해야 한다.
	bool_t Is_Valid() const
	{
		return nullptr != pProjection && pProjection->Is_Valid() &&
			   eSourceFamily != EFFECT_VISUAL_PROGRAM_FAMILY::END && !Identity.strEffectAssetId.empty() &&
			   !Identity.strOccurrenceId.empty() && !Identity.strRowSha256.empty() &&
			   !Identity.strTargetElementId.empty() && !Identity.strSourceRecordId.empty() &&
			   Element.strElementId == Identity.strTargetElementId;
	}
	EFFECT_ELEMENT_DESC Element;
	EFFECT_VISUAL_PROGRAM_FAMILY eSourceFamily = EFFECT_VISUAL_PROGRAM_FAMILY::END;
	bool_t bSupplemental = false;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection;
	EFFECT_VISUAL_PROGRAM_ELEMENT_PRESET_REQUEST Identity;
};

class CEffectVisualProgramCorpusCodec final
{
public:
	// 호출 위치 · Effect_VisualProgramCorpus.cpp의 CEffectVisualProgramCorpusCodec::Create_DocumentProjection
	static bool_t Validate(const EFFECT_VISUAL_PROGRAM_CORPUS& Corpus, string& strOutError);
	// 대표 호출 위치 · Effect_VisualProgramCorpus.cpp의 CEffectVisualProgramCorpusCodec::Find_Row (반환값을 Program에 저장)
	static const EFFECT_VISUAL_PROGRAM* Find_Program(
		const EFFECT_VISUAL_PROGRAM_CORPUS& Corpus, string_view strEffectAssetId);
	static const EFFECT_VISUAL_PROGRAM_ROW* Find_Row(
		const EFFECT_VISUAL_PROGRAM_CORPUS& Corpus, const EFFECT_VISUAL_PROGRAM_SELECTOR& Selector);
	static const EFFECT_VISUAL_PROGRAM_ROW* Find_RowByTargetElementId(
		const EFFECT_VISUAL_PROGRAM_CORPUS& Corpus, string_view strEffectAssetId, string_view strTargetElementId);
	static const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT* Find_SupplementalElement(
		const EFFECT_VISUAL_PROGRAM_CORPUS& Corpus, const EFFECT_VISUAL_PROGRAM_SELECTOR& Selector);
	static const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT* Find_SupplementalElementByTargetElementId(
		const EFFECT_VISUAL_PROGRAM_CORPUS& Corpus, string_view strEffectAssetId, string_view strTargetElementId);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Ensure_ArtistFSourceSnapshotForAuthoring
	static bool_t Create_DocumentProjection(
		const EFFECT_VISUAL_PROGRAM_CORPUS& Corpus,
		const EFFECT_DOCUMENT_DESC& BaseDocument,
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& InOutProjection,
		string& strOutError);
	/* Builds the transient packet view carried by an authored v15 document.
	   No visual-program corpus or generated sidecar participates: the returned
	   projection retains the exact supplied document shared_ptr as both its
	   base and projected document identity. */
	// 대표 호출 위치 · Loading_EffectCatalog.cpp의 CEffectCatalog::Stage_ProductLoadTarget (InOutProjection에 Staged->pVisualProjection 전달)
	static bool_t Create_DocumentOwnedRuntimeProjection(
		const shared_ptr<const EFFECT_DOCUMENT_DESC>& pDocument,
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& InOutProjection,
		string& strOutError);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Stage_RuntimeOccurrenceTuningPreview
	static bool_t Derive_TransformTunedProjection(
		const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION& SourceProjection,
		const EFFECT_DOCUMENT_DESC& TunedDocument,
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& InOutProjection,
		string& strOutError);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_CreateArtistFUnifiedDraft
	// Candidate의 값을 출력 참조 InOutStage로 옮긴다.
	static bool_t Build_ElementAuthoringPresetStage(
		const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& pProjection,
		const EFFECT_VISUAL_PROGRAM_ELEMENT_PRESET_REQUEST& Request,
		EFFECT_VISUAL_PROGRAM_ELEMENT_PRESET_STAGE& InOutStage,
		string& strOutError);
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Prepare_DocumentResources
	static string Compute_DocumentCanonicalSha256(const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
};

NS_END
