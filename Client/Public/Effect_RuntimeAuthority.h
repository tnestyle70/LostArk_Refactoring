#pragma once

#include "Client_Defines.h"
#include "DataJson.h"

NS_BEGIN(Client)

inline constexpr uint32_t EFFECT_RUNTIME_CATALOG_DERIVED_VERSION = 3u;
inline constexpr uint32_t EFFECT_RUNTIME_AUTHORITY_FORMAT_VERSION = 1u;
inline constexpr uint32_t EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM_FORMAT_VERSION = 1u;

enum class EFFECT_RUNTIME_HANDLER_KIND : uint8_t
{
	SOURCE_MODULE,
	SOURCE_PROPERTY,
	SOURCE_PRIMITIVE,
	RECONSTRUCTED_MODULE,
	DISTRIBUTION,
	MATERIAL_EVALUATOR,
	MATERIAL_POLICY,
};

enum class EFFECT_RUNTIME_MODULE_SELECTION : uint8_t
{
	SOURCE_HANDLER,
	RECONSTRUCTED_HANDLER,
};

enum class EFFECT_RUNTIME_RENDERER_KIND : uint8_t
{
	SPRITE_PARTICLE,
	MESH_PARTICLE,
	DECAL_PARTICLE,
	CASCADE_RIBBON,
	SCREEN_POST,
	LIGHT_PARTICLE,
};

enum class EFFECT_RUNTIME_LITERAL_VARIANT : uint8_t
{
	BOOLEAN,
	F64,
	ENUM_STRING,
};

enum class EFFECT_RUNTIME_DISTRIBUTION_VARIANT : uint8_t
{
	INLINE,
	FLOAT_PARAMETER,
	VECTOR_PARAMETER,
	FLOAT_CURVE,
	EF_MULTIPLY,
};

enum class EFFECT_RUNTIME_MATERIAL_VALUE_VARIANT : uint8_t
{
	BOOLEAN,
	F64,
	F64X4,
	TEXTURE_ID,
	ENUM_STRING,
	SAMPLER_DESCRIPTOR,
};

enum class EFFECT_RUNTIME_MATERIAL_POLICY_DOMAIN : uint8_t
{
	RENDER_STATE,
	STATIC_PERMUTATION,
	SAMPLER_DESCRIPTOR,
};

enum class EFFECT_RUNTIME_TEXTURE_RESOLUTION_STATUS : uint8_t
{
	RESOLVED_EXACT_RUNTIME_ASSET,
	UNRESOLVED_RUNTIME_ASSET,
};

enum class EFFECT_RUNTIME_ACTION_CUE_VALUE_KIND : uint8_t
{
	SCALAR,
	VECTOR,
};

enum class EFFECT_RUNTIME_IMPLICIT_DEFAULT_VARIANT : uint8_t
{
	BOOLEAN,
	RIBBON_DEFAULTS,
	DECAL_DEFAULTS,
	SCREEN_POST_IRRELEVANT,
	POINT_LIGHT_OWNER_REFERENCE,
};

enum class EFFECT_RUNTIME_POINT_LIGHT_VALUE_VARIANT : uint8_t
{
	BOOLEAN,
	F64,
	COLOR_RGBA8,
	GUID128,
};

enum class EFFECT_RUNTIME_EMITTER_DELAY_POLICY : uint8_t
{
	EXPLICIT_REQUIRED_LITERAL,
	RECONSTRUCTED_UE3_ZERO_DISTRIBUTION_DEFAULT,
};

enum class EFFECT_RUNTIME_EMITTER_DURATION_POLICY : uint8_t
{
	EXPLICIT_REQUIRED_LITERAL,
	CURRENT_REVISION_CDO_RECONSTRUCTED_DEFAULT,
};

enum class EFFECT_RUNTIME_DISTRIBUTION_CURVE_INTERPOLATION : uint8_t
{
	CUBIC,
	LINEAR,
};

enum class EFFECT_RUNTIME_DISTRIBUTION_SAMPLE_DOMAIN : uint8_t
{
	DISTRIBUTION_EVALUATOR,
	PARTICLE_PARAMETER_BRANCH,
};

enum class EFFECT_RUNTIME_DISTRIBUTION_SAMPLE_INPUT_VARIANT : uint8_t
{
	TIME_RANDOM_UNITS,
	PARTICLE_PARAMETER_INPUT,
};

enum class EFFECT_RUNTIME_DISTRIBUTION_SAMPLE_BRANCH : uint8_t
{
	PARAMETER_INPUT,
	CONSTANT_FALLBACK,
};

enum class EFFECT_RUNTIME_D3D_DESCRIPTOR_KIND : uint8_t
{
	DEPTH_STENCIL,
	RASTERIZER,
	SAMPLER,
};

// EFFECT_RUNTIME_PROGRAM_POLICY_ROUTE가 SourceExecutionFamilies의 원소로 보관한다. 한 원소에는 strUpstreamClusterId, strUpstreamNativeFamily 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_SOURCE_POLICY_FAMILY final
{
	string strUpstreamClusterId;
	string strUpstreamNativeFamily;
	string strPolicyFamilyId;
	string strClosureBasis;
	uint32_t iModuleOccurrenceCount = 0u;
	vector<string> RequiredMutatedOutputs;
	vector<string> RequiredOracleIds;
	bool_t bSourceExact = false;
	bool_t bExecutionAdmission = false;
};

// EFFECT_RUNTIME_PROGRAM_POLICY_ROUTE가 MaterialExecutionFamilies의 원소로 보관한다. 한 원소에는 strPolicyFamilyId, strClosureBasis 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_MATERIAL_POLICY_FAMILY final
{
	string strPolicyFamilyId;
	string strClosureBasis;
	vector<string> RequiredOracleIds;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 PolicyRoute 멤버로 함께 보관하는 상태다. strApprovalPolicyId, iApprovalPolicyVersion 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_POLICY_ROUTE final
{
	string strApprovalPolicyId;
	uint32_t iApprovalPolicyVersion = 0u;
	string strApprovalReceiptSha256;
	vector<EFFECT_RUNTIME_PROGRAM_SOURCE_POLICY_FAMILY> SourceExecutionFamilies;
	vector<EFFECT_RUNTIME_PROGRAM_MATERIAL_POLICY_FAMILY> MaterialExecutionFamilies;
	uint32_t iSourcePolicyRowCount = 0u;
	uint32_t iMaterialPolicyRowCount = 0u;
	uint32_t iMaterialArithmeticRowCount = 0u;
	uint32_t iGeometryPolicyRowCount = 0u;
	string strSourceExecutionFamilyProjectionSha256;
	string strSourcePolicyRowProjectionSha256;
	string strMaterialExecutionFamilyProjectionSha256;
	string strMaterialPolicyRowProjectionSha256;
	string strMaterialArithmeticRowProjectionSha256;
	string strGeometryPolicyRowProjectionSha256;
	string strSourceCapabilityReceiptSha256;
	string strSourceCapabilityCanonicalSha256;
	string strMaterialPolicyReceiptSha256;
	string strMaterialPolicyCanonicalSha256;
	string strBindingSha256;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 ParticleSystemPolicy 멤버로 함께 보관하는 상태다. fUniformScaleMultiplier, fYawOffsetDegrees 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_PARTICLE_POLICY final
{
	double fUniformScaleMultiplier = 1.0;
	double fYawOffsetDegrees = 0.0;
	double fDirectionYawDegrees = 0.0;
	double fInitialSpeedMultiplier = 1.0;
	string strPolicySha256;
};

// EFFECT_RUNTIME_PROGRAM_MATERIAL_EVALUATOR_CONTRACT가 InputSamples의 원소로 보관한다. 한 원소에는 strSampleId, fTime 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_MATERIAL_EVALUATOR_INPUT final
{
	string strSampleId;
	double fTime = 0.0;
	array<double, 2u> vUvScale{};
	array<double, 4u> vPanRotationAux{};
	array<double, 4u> vTexture0{};
	array<double, 4u> vTexture1{};
	array<double, 4u> vColor{};
	array<double, 4u> vParams0{};
	array<double, 4u> vParams1{};
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 MaterialEvaluatorOracleContract 멤버로 함께 보관하는 상태다. iVersion, OperationOrder 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_MATERIAL_EVALUATOR_CONTRACT final
{
	uint32_t iVersion = 0u;
	array<string, 10u> OperationOrder{};
	vector<EFFECT_RUNTIME_PROGRAM_MATERIAL_EVALUATOR_INPUT> InputSamples;
	double fNumericTolerance = 0.0;
	string strFidelity;
	bool_t bSourceExact = false;
	string strContractSha256;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 Identity 멤버로 함께 보관하는 상태다. strBuilderAuthorityCommitId, strBuilderAuthorityTreeId 값은 이 멤버에 속한다.
struct EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM_IDENTITY final
{
	string strBuilderAuthorityCommitId;
	string strBuilderAuthorityTreeId;
	string strCandidateRawSha256;
	string strProgramId;
	uint32_t iProgramVersion = 0u;
	string strProgramSha256;
};

// EFFECT_RUNTIME_PROGRAM_INPUT_ARTIFACT가 Row 멤버로 함께 보관하는 상태다. strId, iOrder 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY final
{
	string strId;
	uint32_t iOrder = 0u;
	string strRowSha256;
	bool_t bSourceExact = false;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 InputArtifacts의 원소로 보관한다. 한 원소에는 Row, strPath 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_INPUT_ARTIFACT final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strPath;
	string strAuthorityCommitId;
	string strAuthorityTreeId;
	string strBlobId;
	string strSchema;
	string strVersionField;
	uint32_t iVersionValue = 0u;
	string strHashDomain;
	string strTrackedTextSha256;
	string strCanonicalJsonSha256;
	string strSelfHashField;
	string strSelfSha256;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 Handlers의 원소로 보관한다. 한 원소에는 Row, eKind 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_HANDLER final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	EFFECT_RUNTIME_HANDLER_KIND eKind = EFFECT_RUNTIME_HANDLER_KIND::SOURCE_MODULE;
	string strImplementationId;
	uint32_t iImplementationVersion = 0u;
	string strImplementationSha256;
	string strExactSourceClass;
	string strVariant;
	string strConsumerContract;
	string strContractSha256;
};

// EFFECT_RECONSTRUCTED_EXECUTION_DISTRIBUTION가 ActionCueBindings의 원소로 보관한다. 한 원소에는 strName, eKind 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_ACTION_CUE_VALUE final
{
	string strName;
	EFFECT_RUNTIME_ACTION_CUE_VALUE_KIND eKind = EFFECT_RUNTIME_ACTION_CUE_VALUE_KIND::SCALAR;
	optional<double> fScalarValue;
	vector<double> VectorValue;
	int32_t iSourceIndex = 0;
	int32_t iSourceValueByteOffset = 0;
};

// EFFECT_RUNTIME_PROGRAM_ATTACHMENT가 SocketLocalTransform 멤버로 함께 보관하는 상태다. vPosition, vRotationDegrees 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_SOCKET_TRANSFORM final
{
	array<double, 3u> vPosition{};
	array<double, 3u> vRotationDegrees{};
	array<double, 3u> vScale{};
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 CueLocalTransform 멤버로 함께 보관하는 상태다. vSourcePositionUeUnits, vPosition 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_CUE_TRANSFORM final
{
	array<double, 3u> vSourcePositionUeUnits{};
	array<double, 3u> vPosition{};
	array<double, 3u> vRotationDegrees{};
	array<double, 3u> vScale{};
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 DetailTransform 멤버로 함께 보관하는 상태다. vPosition, vRotationDegrees 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_DETAIL_TRANSFORM final
{
	array<double, 3u> vPosition{};
	array<double, 3u> vRotationDegrees{};
	array<double, 3u> vRevolutionDegreesPerSecond{};
	array<double, 3u> vScale{};
	array<double, 3u> vVelocityPerSecond{};
	string strDecision;
	string strConsumptionPolicy;
	string strProjectionSha256;
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 ActionCueAttachment 멤버로 함께 보관하는 상태다. bEnabled, bFollow 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_ATTACHMENT final
{
	bool_t bEnabled = false;
	bool_t bFollow = false;
	string strSourceAnchorSlotId;
	string strRuntimeAnchorSlotId;
	string strRuntimeBoneName;
	double fSnapshotRootSourceBasisYawDegrees = 0.0;
	EFFECT_RUNTIME_PROGRAM_SOCKET_TRANSFORM SocketLocalTransform;
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 TransformInheritance 멤버로 함께 보관하는 상태다. bEnabled, strMasterEmitterId 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_TRANSFORM_INHERITANCE final
{
	bool_t bEnabled = false;
	string strMasterEmitterId;
	string strDecision;
	string strConsumptionPolicy;
	string strProjectionSha256;
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 AnchorRequests의 원소로 보관한다. 한 원소에는 strAnchorRequestId, iOrder 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_ANCHOR_REQUEST final
{
	string strAnchorRequestId;
	uint32_t iOrder = 0u;
	string strSourceKind;
	string strSourceModuleId;
	string strSourceAnchorSlotId;
	string strRuntimeAnchorSlotId;
	string strRuntimeBoneName;
	EFFECT_RUNTIME_PROGRAM_SOCKET_TRANSFORM SocketLocalTransform;
	bool_t bFollow = false;
};

// EFFECT_RUNTIME_PROGRAM_RENDERER_CONFIG가 Color에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_RENDERER_COLOR final
{
	array<double, 4u> vOffset{};
	array<double, 4u> vMultiply{};
	double fClip = 0.0;
	double fEmissiveIntensity = 0.0;
	double fDistortionIntensity = 0.0;
	bool_t bDistortionOnBaseMaterial = false;
	double fRadialTime = 0.0;
	double fRadialIntensity = 0.0;
};

// EFFECT_RUNTIME_PROGRAM_RENDERER_CONFIG가 Uv에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_RENDERER_UV final
{
	array<double, 2u> vStart{};
	array<double, 2u> vSpeed{};
	bool_t bWave = false;
	array<double, 2u> vWaveAmplitude{};
	double fWaveFrequency = 0.0;
	bool_t bSequence = false;
	bool_t bLoop = false;
	double fSequenceTerm = 0.0;
	uint32_t iTileColumns = 0u;
	uint32_t iTileRows = 0u;
	uint32_t iTileIndex = 0u;
};

// EFFECT_RUNTIME_PROGRAM_RENDERER_CONFIG가 LinearLerp에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_RENDERER_LINEAR_LERP final
{
	bool_t bPosition = false;
	array<double, 3u> vEndPosition{};
	bool_t bRotation = false;
	array<double, 3u> vEndRotationDegrees{};
	bool_t bRevolution = false;
	array<double, 3u> vEndRevolutionDegreesPerSecond{};
	bool_t bScale = false;
	array<double, 3u> vEndScale{};
	bool_t bVelocity = false;
	array<double, 3u> vEndVelocityPerSecond{};
	bool_t bColorOffset = false;
	array<double, 4u> vEndColorOffset{};
	bool_t bColorMultiply = false;
	array<double, 4u> vEndColorMultiply{};
	bool_t bEmissiveIntensity = false;
	double fEndEmissiveIntensity = 0.0;
};

// EFFECT_RUNTIME_PROGRAM_RENDERER_CONFIG가 Mesh에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_RENDERER_MESH final
{
	bool_t bUseModelMaterial = false;
	array<double, 3u> vSourceTypeDataRotationDegrees{};
};

// EFFECT_RUNTIME_PROGRAM_RENDERER_CONFIG가 Sprite에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_RENDERER_SPRITE final
{
	bool_t bBillboard = false;
	double fBillboardRollDegrees = 0.0;
};

// EFFECT_RUNTIME_PROGRAM_RENDERER_CONFIG가 Decal에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_RENDERER_DECAL final
{
	array<double, 2u> vSize{};
	double fDepth = 0.0;
};

// EFFECT_RUNTIME_PROGRAM_RENDERER_CONFIG가 Trail에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_RENDERER_TRAIL final
{
	uint32_t iMaxPoints = 0u;
	double fPointLifeTimeSeconds = 0.0;
	double fSampleIntervalSeconds = 0.0;
	double fMinimumDistance = 0.0;
	double fStartWidth = 0.0;
	double fEndWidth = 0.0;
	bool_t bFaceCamera = false;
};

// EFFECT_RUNTIME_PROGRAM_RENDERER_CONFIG가 AfterImage에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_RENDERER_AFTER_IMAGE final
{
	double fSampleIntervalSeconds = 0.0;
	uint32_t iMaxCopies = 0u;
	double fAlphaExponent = 0.0;
};

// EFFECT_RUNTIME_PROGRAM_RENDERER_CONFIG가 ScreenPost에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_RENDERER_SCREEN_POST final
{
	bool_t bEnabled = false;
	string strProfileId;
	string strStatus;
	double fIntensity = 0.0;
	double fSecondaryIntensity = 0.0;
	double fFrequency = 0.0;
	array<double, 4u> vTint{};
	uint32_t iRandomSeed = 0u;
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 RendererRuntimeConfig 멤버로 함께 보관하는 상태다. Color, Uv 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_RENDERER_CONFIG final
{
	optional<EFFECT_RUNTIME_PROGRAM_RENDERER_COLOR> Color;
	optional<EFFECT_RUNTIME_PROGRAM_RENDERER_UV> Uv;
	optional<EFFECT_RUNTIME_PROGRAM_RENDERER_LINEAR_LERP> LinearLerp;
	optional<EFFECT_RUNTIME_PROGRAM_RENDERER_MESH> Mesh;
	optional<EFFECT_RUNTIME_PROGRAM_RENDERER_SPRITE> Sprite;
	optional<EFFECT_RUNTIME_PROGRAM_RENDERER_DECAL> Decal;
	optional<EFFECT_RUNTIME_PROGRAM_RENDERER_TRAIL> Trail;
	optional<EFFECT_RUNTIME_PROGRAM_RENDERER_AFTER_IMAGE> AfterImage;
	optional<EFFECT_RUNTIME_PROGRAM_RENDERER_SCREEN_POST> ScreenPost;
	string strSourceProjectionSha256;
	string strFidelity;
	bool_t bSourceExact = false;
	string strConsumptionPolicy;
	vector<string> Blockers;
};

// EFFECT_RUNTIME_PROGRAM_TIMING가 Bursts의 원소로 보관한다. 한 원소에는 strSpawnModuleId, iBurstIndex 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_BURST final
{
	string strSpawnModuleId;
	uint32_t iBurstIndex = 0u;
	double fTimeSeconds = 0.0;
	uint32_t iCountMinimum = 0u;
	uint32_t iCountMaximum = 0u;
	string strSourceLiteralProjectionSha256;
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 Timing 멤버로 함께 보관하는 상태다. strRequiredModuleId, strSpawnModuleId 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_TIMING final
{
	string strRequiredModuleId;
	string strSpawnModuleId;
	string strLifetimeModuleId;
	double fEmitterDelaySeconds = 0.0;
	EFFECT_RUNTIME_EMITTER_DELAY_POLICY eEmitterDelayPolicy =
		EFFECT_RUNTIME_EMITTER_DELAY_POLICY::EXPLICIT_REQUIRED_LITERAL;
	double fEmitterDurationSeconds = 0.0;
	EFFECT_RUNTIME_EMITTER_DURATION_POLICY eEmitterDurationPolicy =
		EFFECT_RUNTIME_EMITTER_DURATION_POLICY::EXPLICIT_REQUIRED_LITERAL;
	uint32_t iEmitterLoopCount = 0u;
	vector<EFFECT_RUNTIME_PROGRAM_BURST> Bursts;
	string strSourceProjectionSha256;
	string strFidelity;
	bool_t bSourceExact = false;
	vector<string> Blockers;
	string strTimingSha256;
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 Random 멤버로 함께 보관하는 상태다. strPolicyId, strSeedDerivationInputSha256 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_RANDOM final
{
	string strPolicyId;
	string strSeedDerivationInputSha256;
	uint32_t iEmitterRandomSeed = 0u;
	bool_t bSourceExact = false;
	vector<string> Blockers;
	string strPolicySha256;
};

// EFFECT_RUNTIME_PROGRAM_SCREEN_POST_ADAPTER가 Common 멤버로 함께 보관하는 상태다. strAdapterId, bEnabled 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_ADAPTER final
{
	string strAdapterId;
	bool_t bEnabled = false;
	bool_t bSourceExact = false;
	vector<string> Blockers;
	string strAdapterSha256;
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 ScreenPostAdapter에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_SCREEN_POST_ADAPTER final
{
	EFFECT_RUNTIME_PROGRAM_ADAPTER Common;
	string strOccurrenceId;
	string strMaterialOccurrenceId;
	string strRecipeId;
	string strFamilyId;
	string strIntensityDistributionId;
	string strAlphaDistributionId;
	double fSecondaryIntensity = 0.0;
	string strFrequencyPolicy;
	array<double, 4u> vTint{};
	string strSourceSpace;
	string strFidelity;
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 LightAdapter에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_LIGHT_ADAPTER final
{
	EFFECT_RUNTIME_PROGRAM_ADAPTER Common;
	string strModuleId;
	vector<string> FieldIds;
	string strPositionSourcePolicy;
	double fUeUnitScale = 0.0;
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 DecalAdapter에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_DECAL_ADAPTER final
{
	EFFECT_RUNTIME_PROGRAM_ADAPTER Common;
	string strModuleId;
	string strDefaultId;
	string strSizeDistributionId;
	double fNearPlane = 0.0;
	double fFarPlane = 0.0;
	array<double, 2u> vDefaultSize{};
	array<double, 2u> vBlendRange{};
	bool_t bYawOnlyCdoDefault = false;
	bool_t bYawOnlyCapabilityOutput = false;
	string strYawOnlyDecision;
	bool_t bExecutionAdmission = false;
	bool_t bSupports3dDrawMode = false;
	double fDepthWorldUnits = 0.0;
	double fDepthRuntimeUnits = 0.0;
	string strFidelity;
};

// EFFECT_RUNTIME_PROGRAM_EMITTER가 RibbonAdapter에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_RIBBON_ADAPTER final
{
	EFFECT_RUNTIME_PROGRAM_ADAPTER Common;
	string strTypeDataModuleId;
	string strDefaultId;
	string strSpawnModuleId;
	string strLifetimeModuleId;
	string strSizeModuleId;
	vector<string> ColorModuleIds;
	string strDynamicParameterModuleId;
	vector<string> SpawnDistributionIds;
	vector<string> LifetimeDistributionIds;
	vector<string> SizeDistributionIds;
	vector<string> ColorDistributionIds;
	vector<string> DynamicDistributionIds;
	double fTilingDistance = 0.0;
	double fDistanceTessellationStepSize = 0.0;
	uint32_t iTypedMaxParticleInTrailCount = 0u;
	uint32_t iOperationalMaxPoints = 0u;
	string strWidthPolicy;
	string strGeometryPolicy;
	string strOrientationPolicy;
	string strFidelity;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 Emitters의 원소로 보관한다. 한 원소에는 Row, strEvidenceId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_EMITTER final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strEvidenceId;
	string strSourceOccurrenceId;
	string strSourceSystemId;
	string strSourceEmitterPath;
	string strSourceEmitterNodeId;
	string strSourceCueId;
	string strSourceElementId;
	string strSourceNode;
	string strSourceActionCueProjectionSha256;
	bool_t bVisible = false;
	EFFECT_RUNTIME_RENDERER_KIND eRenderer = EFFECT_RUNTIME_RENDERER_KIND::SPRITE_PARTICLE;
	string strRendererSourceSpace;
	string strSelectedLodPath;
	string strSelectedLodNodeId;
	string strSelectedLodRecordSha256;
	string strSelectedLodDecision;
	string strSelectedLodOracleId;
	bool_t bSourceRecipeEnabled = false;
	bool_t bLocalSpace = false;
	string strSizeUnitPolicy;
	uint32_t iOperationalMaxParticles = 0u;
	uint32_t iSourcePeakActiveParticles = 0u;
	string strSpawnRateFallbackPolicy;
	string strLifetimeFallbackPolicy;
	string strOperationalCapPolicy;
	string strOperationalCapProjectionSha256;
	vector<string> OperationalCapBlockers;
	EFFECT_RUNTIME_PROGRAM_RENDERER_CONFIG RendererRuntimeConfig;
	optional<EFFECT_RUNTIME_PROGRAM_SCREEN_POST_ADAPTER> ScreenPostAdapter;
	optional<EFFECT_RUNTIME_PROGRAM_LIGHT_ADAPTER> LightAdapter;
	optional<EFFECT_RUNTIME_PROGRAM_DECAL_ADAPTER> DecalAdapter;
	optional<EFFECT_RUNTIME_PROGRAM_RIBBON_ADAPTER> RibbonAdapter;
	EFFECT_RUNTIME_PROGRAM_TIMING Timing;
	EFFECT_RUNTIME_PROGRAM_RANDOM Random;
	EFFECT_RUNTIME_PROGRAM_CUE_TRANSFORM CueLocalTransform;
	EFFECT_RUNTIME_PROGRAM_DETAIL_TRANSFORM DetailTransform;
	EFFECT_RUNTIME_PROGRAM_ATTACHMENT ActionCueAttachment;
	EFFECT_RUNTIME_PROGRAM_TRANSFORM_INHERITANCE TransformInheritance;
	vector<string> TransformCompositionOrder;
	vector<EFFECT_RUNTIME_PROGRAM_ANCHOR_REQUEST> AnchorRequests;
	vector<string> ModuleIds;
	vector<EFFECT_RUNTIME_PROGRAM_ACTION_CUE_VALUE> ActionCueParameterInputs;
	string strScheduleId;
	optional<string> strMaterialOccurrenceId;
	vector<string> TextureResourceIds;
	optional<string> strGeometryUseId;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 ActionSchedules의 원소로 보관한다. 한 원소에는 Row, strSourceCueId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_ACTION_SCHEDULE final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strSourceCueId;
	string strSourceOccurrenceId;
	string strSourceSystemId;
	uint32_t iSourceReceiptEventIndex = 0u;
	double fGlobalTimeSeconds = 0.0;
	double fDurationSeconds = 0.0;
	string strSourceCueRowSha256;
};

// EFFECT_RUNTIME_PROGRAM_MODULE가 CapabilityNumericSamples의 원소로 보관한다. 한 원소에는 strSampleId, iOrder 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_CAPABILITY_SAMPLE final
{
	string strSampleId;
	uint32_t iOrder = 0u;
	string strOwnerModuleId;
	double fTime = 0.0;
	int32_t iFixedSeed = 0;
	string strFixedSeedSource;
	array<double, 4u> RandomUnits{};
	string strInputVariant;
	string strInputLiteralProjectionSha256;
	string strInputDistributionProjectionSha256;
	vector<double> InputValues;
	string strOutputVariant;
	vector<double> OutputValues;
	string strTypedInputSha256;
	string strOutputSha256;
	double fAbsoluteTolerance = 0.0;
	double fRelativeTolerance = 0.0;
};

// EFFECT_RUNTIME_PROGRAM_MODULE가 ApprovalSourceReceipt에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_APPROVAL_SOURCE_RECEIPT final
{
	string strPolicyRowId;
	string strUpstreamIdentitySha256;
	string strPolicyBindingSha256;
	string strExactSourceClass;
	string strModuleOccurrenceId;
	string strUpstreamClusterId;
	string strRequiredMutatedOutput;
	string strUpstreamDecision;
	string strPolicyFamilyId;
	string strEvidenceFidelity;
	string strExecutionFidelity;
	bool_t bSourceExact = false;
	vector<string> PreservedEvidenceBlockers;
	vector<string> PolicyFidelityGuards;
	vector<string> RequiredOracleIds;
	vector<string> ExecutionBlockers;
	bool_t bExecutionAdmission = false;
	bool_t bProductAdmission = false;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 Modules의 원소로 보관한다. 한 원소에는 Row, strEmitterId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_MODULE final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strEmitterId;
	string strSourceObjectId;
	string strSourceRecordSha256;
	string strExactSourceClass;
	EFFECT_RUNTIME_MODULE_SELECTION eSelection = EFFECT_RUNTIME_MODULE_SELECTION::SOURCE_HANDLER;
	string strHandlerRegistryId;
	string strHandlerVariant;
	string strCapabilityPolicyFamilyId;
	string strCapabilityImplementationId;
	uint32_t iCapabilityImplementationVersion = 0u;
	string strCapabilityImplementationSha256;
	string strCapabilityFamilySemanticSha256;
	string strCapabilityInputSchemaSha256;
	string strCapabilityOutputSchemaSha256;
	string strCapabilityDefaultPolicySha256;
	vector<EFFECT_RUNTIME_PROGRAM_CAPABILITY_SAMPLE> CapabilityNumericSamples;
	string strCapabilitySourceRowSha256;
	string strCapabilityLiteralBindingsSha256;
	string strCapabilityDistributionBindingsSha256;
	string strCapabilityPropertyConsumptionSha256;
	string strCapabilitySeedBindingSha256;
	vector<string> CapabilityActionCueInputNames;
	string strCapabilityActionCueInputsSha256;
	string strApprovalPolicyRowId;
	string strApprovalUpstreamIdentitySha256;
	string strApprovalPolicyBindingSha256;
	string strApprovalRequiredMutatedOutput;
	int32_t iApprovalSourceOrder = -1;
	vector<string> ApprovalRequiredOracleIds;
	vector<string> ApprovalExecutionBlockers;
	optional<EFFECT_RUNTIME_PROGRAM_APPROVAL_SOURCE_RECEIPT> ApprovalSourceReceipt;
	string strApprovalSourceRowSha256;
	vector<string> PropertyIds;
	vector<string> PrimitiveLeafIds;
	vector<string> LiteralIds;
	vector<string> DistributionIds;
	string strSeedPolicyId;
	vector<string> ImplicitDefaultIds;
	string strSourceDecision;
	vector<string> PreservedBlockers;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 Properties의 원소로 보관한다. 한 원소에는 Row, strModuleId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_PROPERTY final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strModuleId;
	string strPropertyPath;
	string strHandlerRegistryId;
	string strConsumptionDecision;
	string strIrrelevanceOracleId;
	vector<string> PayloadLiteralIds;
	vector<string> PayloadDistributionIds;
	vector<string> SemanticDistributionIds;
	string strSourceFidelity;
	string strCapabilityConsumptionDecision;
	string strSemanticRole;
	bool_t bOutputDependencyRequired = false;
	string strCapabilitySourceRowSha256;
	vector<string> PreservedBlockers;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 PrimitiveLeaves의 원소로 보관한다. 한 원소에는 Row, strModuleId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_PRIMITIVE_LEAF final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strModuleId;
	string strPropertyId;
	string strPropertyPath;
	string strTopLevelPropertyPath;
	string strLiteralId;
	EFFECT_RUNTIME_LITERAL_VARIANT eValueVariant = EFFECT_RUNTIME_LITERAL_VARIANT::F64;
	string strHandlerRegistryId;
	string strConsumptionDecision;
	vector<string> PreservedBlockers;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 Literals의 원소로 보관한다. 한 원소에는 Row, strModuleId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_LITERAL final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strModuleId;
	string strPropertyId;
	string strPropertyPath;
	EFFECT_RUNTIME_LITERAL_VARIANT eVariant = EFFECT_RUNTIME_LITERAL_VARIANT::F64;
	optional<bool_t> bValue;
	optional<double> fValue;
	string strEnumValue;
};

// EFFECT_RECONSTRUCTED_EXECUTION_DISTRIBUTION가 CurveKeys의 원소로 보관한다. 한 원소에는 fTime, vMinimum 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_DISTRIBUTION_CURVE_KEY final
{
	double fTime = 0.0;
	array<double, 4u> vMinimum{};
	array<double, 4u> vMaximum{};
	array<double, 4u> vArriveTangentMinimum{};
	array<double, 4u> vLeaveTangentMinimum{};
	array<double, 4u> vArriveTangentMaximum{};
	array<double, 4u> vLeaveTangentMaximum{};
	EFFECT_RUNTIME_DISTRIBUTION_CURVE_INTERPOLATION eInterpolation =
		EFFECT_RUNTIME_DISTRIBUTION_CURVE_INTERPOLATION::CUBIC;
};

// EFFECT_RUNTIME_PROGRAM_DISTRIBUTION가 FieldProvenance의 원소로 보관한다. 한 원소에는 strFieldPath, strProvenanceTier 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_DISTRIBUTION_FIELD_PROVENANCE final
{
	string strFieldPath;
	string strProvenanceTier;
	string strEvidenceStatus;
	string strValueSha256;
	string strTypedValueBindingSha256;
};

// EFFECT_RUNTIME_PROGRAM_DISTRIBUTION_SAMPLE가 ParameterInput에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_PARAMETER_INPUT final
{
	string strName;
	EFFECT_RUNTIME_ACTION_CUE_VALUE_KIND eKind = EFFECT_RUNTIME_ACTION_CUE_VALUE_KIND::SCALAR;
	optional<double> fScalarValue;
	vector<double> VectorValue;
	int32_t iSourceIndex = 0;
	int32_t iSourceValueByteOffset = 0;
};

// EFFECT_RUNTIME_PROGRAM_DISTRIBUTION가 Samples의 원소로 보관한다. 한 원소에는 strSampleId, eDomain 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_DISTRIBUTION_SAMPLE final
{
	string strSampleId;
	EFFECT_RUNTIME_DISTRIBUTION_SAMPLE_DOMAIN eDomain =
		EFFECT_RUNTIME_DISTRIBUTION_SAMPLE_DOMAIN::DISTRIBUTION_EVALUATOR;
	EFFECT_RUNTIME_DISTRIBUTION_SAMPLE_INPUT_VARIANT eInputVariant =
		EFFECT_RUNTIME_DISTRIBUTION_SAMPLE_INPUT_VARIANT::TIME_RANDOM_UNITS;
	double fTime = 0.0;
	vector<double> RandomUnits;
	optional<string> strSourceCueId;
	optional<EFFECT_RUNTIME_DISTRIBUTION_SAMPLE_BRANCH> eBranch;
	optional<EFFECT_RUNTIME_PROGRAM_PARAMETER_INPUT> ParameterInput;
	optional<double> fDiagnosticStandardBaseValue;
	optional<bool_t> bBlocked;
	string strActionCueBindingsSha256;
	string strInputSha256;
	string strOutputSha256;
	vector<double> OutputValues;
	double fAbsoluteTolerance = 0.0;
	double fRelativeTolerance = 0.0;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 Distributions의 원소로 보관한다. 한 원소에는 Row, strModuleId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_DISTRIBUTION final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strModuleId;
	string strPropertyId;
	EFFECT_RUNTIME_DISTRIBUTION_VARIANT eVariant = EFFECT_RUNTIME_DISTRIBUTION_VARIANT::INLINE;
	string strEvaluatorRegistryId;
	string strPayloadDistributionId;
	string strPropertyPath;
	string strSourceClass;
	string strSourceObjectPath;
	string strReferenceId;
	string strOccurrenceId;
	string strPayloadStatus;
	string strFidelity;
	uint32_t iComponentCount = 0u;
	optional<uint32_t> iOperation;
	optional<uint32_t> iRandomLockAxes;
	optional<uint32_t> iLookupTableChunkSize;
	optional<uint32_t> iLookupTableNumElements;
	optional<double> fLookupTableTimeScale;
	optional<double> fLookupTableStartTime;
	vector<double> DefaultMinimum;
	vector<double> DefaultMaximum;
	vector<double> LookupTable;
	vector<EFFECT_RUNTIME_PROGRAM_DISTRIBUTION_CURVE_KEY> CurveKeys;
	string strParameterName;
	vector<string> ParamModes;
	vector<double> MinimumInput;
	vector<double> MaximumInput;
	vector<double> MinimumOutput;
	vector<double> MaximumOutput;
	vector<double> ConstantValues;
	optional<bool_t> bIsDirty;
	vector<EFFECT_RUNTIME_PROGRAM_ACTION_CUE_VALUE> ActionCueBindings;
	vector<EFFECT_RUNTIME_PROGRAM_DISTRIBUTION_FIELD_PROVENANCE> FieldProvenance;
	vector<EFFECT_RUNTIME_PROGRAM_DISTRIBUTION_SAMPLE> Samples;
	string strCapabilityImplementationId;
	uint32_t iCapabilityImplementationVersion = 0u;
	string strCapabilityImplementationSha256;
	vector<string> PreservedBlockers;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 SeedPolicies의 원소로 보관한다. 한 원소에는 Row, strModuleId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_SEED_POLICY final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strModuleId;
	string strEvaluatorId;
	vector<int32_t> RandomSeeds;
	optional<string> strParameterName;
	bool_t bGetSeedFromInstance = false;
	bool_t bInstanceSeedIsIndex = false;
	bool_t bResetSeedOnEmitterLooping = false;
	bool_t bRandomlySelectSeedArray = false;
	bool_t bEmptyArrayUsesOccurrenceRandomStream = false;
	string strCurrentCdoEvidenceKey;
	string strSource;
	string strSourceFidelity;
};

// EFFECT_RUNTIME_PROGRAM_IMPLICIT_DEFAULT가 RibbonValues에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_RIBBON_DEFAULTS final
{
	uint32_t iMaxTessellationBetweenParticles = 0u;
	uint32_t iSheetsPerTrail = 0u;
	uint32_t iMaxTrailCount = 0u;
	uint32_t iMaxParticleInTrailCount = 0u;
	bool_t bDeadTrailsOnDeactivate = false;
	bool_t bDeadTrailsOnSourceLoss = false;
	bool_t bClipSourceSegment = false;
	bool_t bEnablePreviousTangentRecalculation = false;
	bool_t bRenderGeometry = false;
	double fDistanceTessellationStepSize = 0.0;
	double fTangentTessellationScalar = 0.0;
};

// EFFECT_RUNTIME_PROGRAM_IMPLICIT_DEFAULT가 DecalValues에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_DECAL_DEFAULTS final
{
	array<double, 2u> vDefaultSize{};
	double fFarPlane = 0.0;
	array<double, 2u> vBlendRange{};
	bool_t bOnlyCalculateRotationYaw = false;
	bool_t bSupports3dDrawMode = false;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 ImplicitDefaults의 원소로 보관한다. 한 원소에는 Row, strModuleId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_IMPLICIT_DEFAULT final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strModuleId;
	string strFamily;
	string strFieldPath;
	EFFECT_RUNTIME_IMPLICIT_DEFAULT_VARIANT eVariant = EFFECT_RUNTIME_IMPLICIT_DEFAULT_VARIANT::BOOLEAN;
	optional<bool_t> bValue;
	optional<EFFECT_RUNTIME_PROGRAM_RIBBON_DEFAULTS> RibbonValues;
	optional<EFFECT_RUNTIME_PROGRAM_DECAL_DEFAULTS> DecalValues;
	string strDecision;
	string strProvenance;
	string strReason;
	vector<string> ValuesOwnedBy;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 PointLightFields의 원소로 보관한다. 한 원소에는 Row, strModuleId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_POINT_LIGHT_FIELD final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strModuleId;
	string strFieldPath;
	EFFECT_RUNTIME_POINT_LIGHT_VALUE_VARIANT eVariant = EFFECT_RUNTIME_POINT_LIGHT_VALUE_VARIANT::BOOLEAN;
	optional<bool_t> bValue;
	optional<double> fValue;
	optional<array<uint32_t, 4u>> ColorRgba8Value;
	string strGuid128Value;
	string strSourceTier;
	string strSourceFidelity;
	string strDecision;
	string strOracleId;
};

// EFFECT_RUNTIME_PROGRAM_MATERIAL_FAMILY가 NumericSamples의 원소로 보관한다. 한 원소에는 strSampleId, iOrder 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_MATERIAL_FAMILY_SAMPLE final
{
	string strSampleId;
	uint32_t iOrder = 0u;
	string strInputSha256;
	array<double, 4u> vExpected{};
};

// EFFECT_RUNTIME_PROGRAM_MATERIAL_RECIPE가 NumericBindingSamples의 원소로 보관한다. 한 원소에는 strSampleId, iOrder 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_MATERIAL_RECIPE_SAMPLE final
{
	string strSampleId;
	uint32_t iOrder = 0u;
	double fTime = 0.0;
	array<double, 2u> vUvScale{};
	array<double, 4u> vPanRotationAux{};
	array<double, 4u> vTexture0{};
	array<double, 4u> vTexture1{};
	array<double, 4u> vColor{};
	array<double, 4u> vParams0{};
	array<double, 4u> vParams1{};
	string strInputSha256;
	array<double, 4u> vExpected{};
};

// EFFECT_RUNTIME_PROGRAM_MATERIAL_FAMILY가 ApprovalArithmeticReceipt 멤버로 함께 보관하는 상태다. strPolicyRowId, strUpstreamFamilyId 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_APPROVAL_ARITHMETIC_RECEIPT final
{
	string strPolicyRowId;
	string strUpstreamFamilyId;
	string strFamilyIdentitySha256;
	string strEvaluatorId;
	uint32_t iEvaluatorVersion = 0u;
	string strEvaluatorSha256;
	string strPolicyFamilyId;
	string strEvidenceFidelity;
	bool_t bSourceExact = false;
	bool_t bCpuNumericOracleVerified = false;
	bool_t bHlslNumericOracleVerified = false;
	vector<string> PreservedEvidenceBlockers;
	vector<string> RequiredOracleIds;
	vector<string> ExecutionBlockers;
	bool_t bExecutionAdmission = false;
	bool_t bProductAdmission = false;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 MaterialFamilies의 원소로 보관한다. 한 원소에는 Row, strFamilyIdentitySha256 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_MATERIAL_FAMILY final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strFamilyIdentitySha256;
	string strEvaluatorRegistryId;
	string strEvaluatorId;
	uint32_t iEvaluatorVersion = 0u;
	string strEvaluatorSha256;
	vector<string> RendererShapes;
	uint32_t iFeatureMask = 0u;
	vector<string> Features;
	string strGraphProvenance;
	bool_t bCpuNumericOracleVerified = false;
	bool_t bHlslNumericOracleVerified = false;
	vector<EFFECT_RUNTIME_PROGRAM_MATERIAL_FAMILY_SAMPLE> NumericSamples;
	string strSampleProjectionSha256;
	string strApprovalPolicyRowId;
	uint32_t iApprovalArithmeticOrder = 0u;
	string strApprovalPolicyFamilyId;
	vector<string> ApprovalRequiredOracleIds;
	vector<string> ApprovalExecutionBlockers;
	EFFECT_RUNTIME_PROGRAM_APPROVAL_ARITHMETIC_RECEIPT ApprovalArithmeticReceipt;
	string strApprovalArithmeticRowSha256;
	vector<string> PreservedBlockers;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 MaterialRecipes의 원소로 보관한다. 한 원소에는 Row, strSourceMaterialPath 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_MATERIAL_RECIPE final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strSourceMaterialPath;
	string strSourceRecipeCompositionSha256;
	string strFamilyId;
	string strEvaluatorRegistryId;
	vector<string> InputIds;
	vector<string> StaticBindingIds;
	vector<string> RenderBindingIds;
	vector<EFFECT_RUNTIME_PROGRAM_MATERIAL_RECIPE_SAMPLE> NumericBindingSamples;
	string strBindingSha256;
	vector<string> PreservedBlockers;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 MaterialInputs의 원소로 보관한다. 한 원소에는 Row, strRecipeId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_MATERIAL_VALUE final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strRecipeId;
	EFFECT_RUNTIME_MATERIAL_VALUE_VARIANT eVariant = EFFECT_RUNTIME_MATERIAL_VALUE_VARIANT::F64;
	optional<bool_t> bValue;
	optional<double> fValue;
	array<double, 4u> vValue{};
	string strStringValue;
	string strPolicyRowId;
	string strFieldKind;
	string strBindingRole;
	string strBindingOrigin;
	string strSourceSection;
	uint32_t iSourceSectionIndex = 0u;
	string strParameterName;
	string strNormalizedParameterName;
	string strSelectionRole;
	optional<bool_t> bSourceValue;
	optional<bool_t> bSelectedValue;
	string strFieldName;
	string strSourceStatus;
	string strSourceFidelity;
	string strSourceRecordSha256;
	string strSourceBlocker;
	string strTypedValueSha256;
	string strSourceFieldValueSha256;
	string strSourceLineageSha256;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 MaterialOccurrences의 원소로 보관한다. 한 원소에는 Row, strEmitterId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_MATERIAL_OCCURRENCE final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strEmitterId;
	string strCueId;
	EFFECT_RUNTIME_RENDERER_KIND eRenderer = EFFECT_RUNTIME_RENDERER_KIND::SPRITE_PARTICLE;
	string strRecipeId;
	string strFamilyId;
	string strEvaluatorRegistryId;
	string strSourceOccurrenceIdentitySha256;
	string strBindingSha256;
	string strSourceOccurrenceBindingSha256;
	vector<string> PreservedBlockers;
};

// EFFECT_RUNTIME_PROGRAM_MATERIAL_POLICY가 SamplerDescriptor에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_SAMPLER_DESCRIPTOR final
{
	string strType;
	string strFilterUe3;
	uint32_t iFilterD3d11 = 0u;
	string strAddressUUe3;
	uint32_t iAddressUD3d11 = 0u;
	string strAddressVUe3;
	uint32_t iAddressVD3d11 = 0u;
	string strAddressWUe3;
	uint32_t iAddressWD3d11 = 0u;
	double fMipLodBias = 0.0;
	uint32_t iMaxAnisotropy = 0u;
	string strComparisonFuncName;
	uint32_t iComparisonFuncD3d11 = 0u;
	array<double, 4u> vBorderColor{};
	double fMinLod = 0.0;
	double fMaxLod = 0.0;
	bool_t bSrgb = false;
	string strSrvColorSpace;
	string strLodGroup;
};

// EFFECT_RUNTIME_PROGRAM_D3D_DEPTH_STENCIL가 FrontFace 멤버로 함께 보관하는 상태다. iStencilFailOp, iStencilDepthFailOp 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_D3D_STENCIL_FACE final
{
	uint32_t iStencilFailOp = 0u;
	uint32_t iStencilDepthFailOp = 0u;
	uint32_t iStencilPassOp = 0u;
	uint32_t iStencilFunc = 0u;
};

// EFFECT_RUNTIME_PROGRAM_D3D_DESCRIPTOR가 DepthStencil에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_D3D_DEPTH_STENCIL final
{
	bool_t bDepthEnable = false;
	uint32_t iDepthWriteMask = 0u;
	uint32_t iDepthFunc = 0u;
	bool_t bStencilEnable = false;
	uint32_t iStencilReadMask = 0u;
	uint32_t iStencilWriteMask = 0u;
	EFFECT_RUNTIME_PROGRAM_D3D_STENCIL_FACE FrontFace;
	EFFECT_RUNTIME_PROGRAM_D3D_STENCIL_FACE BackFace;
};

// EFFECT_RUNTIME_PROGRAM_D3D_DESCRIPTOR가 Rasterizer에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_D3D_RASTERIZER final
{
	uint32_t iFillMode = 0u;
	uint32_t iCullMode = 0u;
	bool_t bFrontCounterClockwise = false;
	int32_t iDepthBias = 0;
	double fDepthBiasClamp = 0.0;
	double fSlopeScaledDepthBias = 0.0;
	bool_t bDepthClipEnable = false;
	bool_t bScissorEnable = false;
	bool_t bMultisampleEnable = false;
	bool_t bAntialiasedLineEnable = false;
};

// EFFECT_RUNTIME_PROGRAM_D3D_DESCRIPTOR가 Sampler에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_D3D_SAMPLER final
{
	uint32_t iFilter = 0u;
	uint32_t iAddressU = 0u;
	uint32_t iAddressV = 0u;
	uint32_t iAddressW = 0u;
	double fMipLodBias = 0.0;
	uint32_t iMaxAnisotropy = 0u;
	uint32_t iComparisonFunc = 0u;
	array<double, 4u> vBorderColor{};
	double fMinLod = 0.0;
	double fMaxLod = 0.0;
};

// EFFECT_RUNTIME_PROGRAM_D3D_DESCRIPTOR_ORACLE가 Expected 멤버로 함께 보관하는 상태다. eKind, DepthStencil 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_D3D_DESCRIPTOR final
{
	EFFECT_RUNTIME_D3D_DESCRIPTOR_KIND eKind = EFFECT_RUNTIME_D3D_DESCRIPTOR_KIND::DEPTH_STENCIL;
	optional<EFFECT_RUNTIME_PROGRAM_D3D_DEPTH_STENCIL> DepthStencil;
	optional<EFFECT_RUNTIME_PROGRAM_D3D_RASTERIZER> Rasterizer;
	optional<EFFECT_RUNTIME_PROGRAM_D3D_SAMPLER> Sampler;
};

// EFFECT_RUNTIME_PROGRAM_MATERIAL_POLICY가 D3dDescriptorOracle에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_D3D_DESCRIPTOR_ORACLE final
{
	string strPolicyRowId;
	EFFECT_RUNTIME_D3D_DESCRIPTOR_KIND eKind = EFFECT_RUNTIME_D3D_DESCRIPTOR_KIND::DEPTH_STENCIL;
	EFFECT_RUNTIME_PROGRAM_D3D_DESCRIPTOR Expected;
	EFFECT_RUNTIME_PROGRAM_D3D_DESCRIPTOR Actual;
	double fNumericTolerance = 0.0;
	string strDecision;
};

// EFFECT_RUNTIME_PROGRAM_D3D_SRV_ORACLE가 Expected 멤버로 함께 보관하는 상태다. iFormat, iViewDimension 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_D3D_SRV final
{
	uint32_t iFormat = 0u;
	uint32_t iViewDimension = 0u;
	uint32_t iMostDetailedMip = 0u;
	uint32_t iMipLevels = 0u;
	string strColorSpace;
};

// EFFECT_RUNTIME_PROGRAM_MATERIAL_POLICY가 D3dSrvOracle에 선택적으로 보관한다. 값이 설정된 경우에만 이 상태가 존재한다.
struct EFFECT_RUNTIME_PROGRAM_D3D_SRV_ORACLE final
{
	string strPolicyRowId;
	EFFECT_RUNTIME_PROGRAM_D3D_SRV Expected;
	EFFECT_RUNTIME_PROGRAM_D3D_SRV Actual;
	double fNumericTolerance = 0.0;
	string strDecision;
};

// EFFECT_RUNTIME_PROGRAM_MATERIAL_POLICY가 ApprovalMaterialReceipt 멤버로 함께 보관하는 상태다. strPolicyRowId, strUpstreamIdentitySha256 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_APPROVAL_MATERIAL_RECEIPT final
{
	string strPolicyRowId;
	string strUpstreamIdentitySha256;
	string strPolicyBindingSha256;
	string strDomain;
	string strUpstreamMatrixRowId;
	string strMaterialRecipeId;
	vector<string> MaterialOccurrenceIds;
	string strFieldId;
	string strFieldKind;
	string strBindingOrigin;
	string strUpstreamDecision;
	string strPolicyFamilyId;
	string strEvidenceFidelity;
	string strExecutionFidelity;
	bool_t bSourceValueAcquired = false;
	vector<string> PartialSourceExactFields;
	optional<string> PreviousSamplerAdmission;
	bool_t bFullDescriptorSourceExact = false;
	bool_t bSourceExact = false;
	vector<string> PreservedEvidenceBlockers;
	vector<string> PolicyFidelityGuards;
	vector<string> RequiredOracleIds;
	vector<string> ExecutionBlockers;
	bool_t bExecutionAdmission = false;
	bool_t bProductAdmission = false;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 MaterialPolicies의 원소로 보관한다. 한 원소에는 Row, eDomain 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_MATERIAL_POLICY final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	EFFECT_RUNTIME_MATERIAL_POLICY_DOMAIN eDomain = EFFECT_RUNTIME_MATERIAL_POLICY_DOMAIN::RENDER_STATE;
	string strSourceMatrixRowId;
	string strRecipeId;
	vector<string> MaterialOccurrenceIds;
	string strFieldId;
	string strFieldKind;
	string strBindingOrigin;
	string strEvidenceOwnerRecipeId;
	string strPolicyFidelity;
	bool_t bPolicySelectionAdmission = false;
	string strImplementationRegistryId;
	string strImplementationId;
	uint32_t iImplementationVersion = 0u;
	string strConsumerContract;
	EFFECT_RUNTIME_MATERIAL_VALUE_VARIANT eValueVariant = EFFECT_RUNTIME_MATERIAL_VALUE_VARIANT::F64;
	optional<bool_t> bValue;
	optional<double> fValue;
	string strEnumType;
	string strEnumValue;
	optional<uint32_t> iEnumOrdinal;
	optional<EFFECT_RUNTIME_PROGRAM_SAMPLER_DESCRIPTOR> SamplerDescriptor;
	string strProviderBasisSha256;
	string strNumericOracleSha256;
	string strD3dStateOracleId;
	optional<EFFECT_RUNTIME_PROGRAM_D3D_DESCRIPTOR_ORACLE> D3dDescriptorOracle;
	optional<EFFECT_RUNTIME_PROGRAM_D3D_SRV_ORACLE> D3dSrvOracle;
	string strApprovalPolicyRowId;
	string strApprovalUpstreamIdentitySha256;
	string strApprovalPolicyBindingSha256;
	string strApprovalPolicyFamilyId;
	uint32_t iApprovalMaterialOrder = 0u;
	vector<string> ApprovalRequiredOracleIds;
	vector<string> EvidenceBlockers;
	vector<string> ApprovalExecutionBlockers;
	EFFECT_RUNTIME_PROGRAM_APPROVAL_MATERIAL_RECEIPT ApprovalMaterialReceipt;
	string strApprovalMaterialRowSha256;
	string strSourceRowSha256;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 MaterialTextureBindings의 원소로 보관한다. 한 원소에는 Row, strRecipeId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_TEXTURE_BINDING final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strRecipeId;
	string strMaterialInputFieldId;
	string strLogicalTexturePath;
	string strSamplerPolicyRowId;
	vector<string> MaterialOccurrenceIds;
	string strSourceBindingId;
	string strSourceBindingRowSha256;
	string strSourceTextureResourceId;
	string strSourceTextureResourceRowSha256;
	string strSourceProvisioningProposalId;
	string strSourceProvisioningProposalRowSha256;
	string strSourceDeploymentRowId;
	string strSourceDeploymentRowSha256;
	string strSourceReceiptStatus;
	optional<string> strRuntimeAssetId;
	EFFECT_RUNTIME_TEXTURE_RESOLUTION_STATUS eResolutionStatus =
		EFFECT_RUNTIME_TEXTURE_RESOLUTION_STATUS::RESOLVED_EXACT_RUNTIME_ASSET;
	string strBindingBasis;
	vector<string> Blockers;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 RendererTextureResources의 원소로 보관한다. 한 원소에는 Row, strEmitterId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_RENDERER_TEXTURE final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strEmitterId;
	string strSourceNode;
	string strMaterialOccurrenceId;
	string strSourceMaterialPath;
	string strSlotId;
	string strAssetId;
	string strSourceResourceProjectionSha256;
	string strProjectionRole;
	vector<string> Blockers;
};

// EFFECT_RUNTIME_PROGRAM_GEOMETRY_SUBMESH가 ChannelCounts 멤버로 함께 보관하는 상태다. iPosition, iNormal 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_GEOMETRY_CHANNEL_COUNTS final
{
	uint32_t iPosition = 0u;
	uint32_t iNormal = 0u;
	uint32_t iTangentXyz = 0u;
	uint32_t iTangentW = 0u;
	uint32_t iUv0 = 0u;
	uint32_t iColor0 = 0u;
};

// EFFECT_RUNTIME_PROGRAM_GEOMETRY_SUBMESH가 ChannelSha256 멤버로 함께 보관하는 상태다. strPosition, strNormal 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_GEOMETRY_CHANNEL_HASHES final
{
	string strPosition;
	string strNormal;
	string strTangentXyz;
	string strTangentW;
	string strUv0;
	optional<string> strColor0;
	string strIndicesU32;
};

// EFFECT_RUNTIME_PROGRAM_GEOMETRY_CARRIER가 Submeshes의 원소로 보관한다. 한 원소에는 strName, iMaterialIndex 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_GEOMETRY_SUBMESH final
{
	string strName;
	uint32_t iMaterialIndex = 0u;
	uint32_t iVertexCount = 0u;
	uint32_t iIndexCount = 0u;
	EFFECT_RUNTIME_PROGRAM_GEOMETRY_CHANNEL_COUNTS ChannelCounts;
	EFFECT_RUNTIME_PROGRAM_GEOMETRY_CHANNEL_HASHES ChannelSha256;
	array<string, 10u> BoundsF32Hex{};
};

// EFFECT_RUNTIME_PROGRAM_GEOMETRY_CARRIER가 ApprovalGeometryReceipt 멤버로 함께 보관하는 상태다. strAssetId, strSourceObject 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_APPROVAL_GEOMETRY_RECEIPT final
{
	string strAssetId;
	string strSourceObject;
	string strCandidateResourceSha256;
	string strPayloadSha256;
	string strMetadataIdentitySha256;
	double fGeometryPreScale = 0.0;
	string strArtifactBindingIntegrity;
	string strSourceFidelity;
	bool_t bSourceExact = false;
	vector<string> ExecutionBlockers;
	bool_t bExecutionAdmission = false;
	bool_t bProductAdmission = false;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 GeometryCarriers의 원소로 보관한다. 한 원소에는 Row, strBindingId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_GEOMETRY_CARRIER final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strBindingId;
	string strSourceObject;
	string strAssetId;
	string strFormatVersion;
	uint32_t iCandidateResourceByteSize = 0u;
	string strCandidateResourceSha256;
	string strPayloadSha256;
	string strProvenanceSha256;
	string strProvenanceRole;
	string strMetadataIdentitySha256;
	string strCacheIdentitySha256;
	double fGeometryPreScale = 0.0;
	string strGeometryPreScaleF32Hex;
	uint32_t iChannelMask = 0u;
	uint32_t iEvidenceFlags = 0u;
	string strExpectedTupleSha256;
	vector<EFFECT_RUNTIME_PROGRAM_GEOMETRY_SUBMESH> Submeshes;
	uint32_t iApprovalGeometryOrder = 0u;
	EFFECT_RUNTIME_PROGRAM_APPROVAL_GEOMETRY_RECEIPT ApprovalGeometryReceipt;
	string strApprovalGeometryRowSha256;
	string strPreparedCacheIdentitySha256;
	bool_t bPreScaleConsumed = false;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 GeometryUses의 원소로 보관한다. 한 원소에는 Row, strEmitterId 값이 함께 들어간다.
struct EFFECT_RUNTIME_PROGRAM_GEOMETRY_USE final
{
	EFFECT_RUNTIME_PROGRAM_ROW_IDENTITY Row;
	string strEmitterId;
	string strModuleId;
	string strSourceEmitterPath;
	int32_t iSourceMeshPackageRef = 0;
	string strCarrierId;
	string strAssetId;
	string strSizeSemantics;
	string strPreScaleApplication;
	bool_t bPreScaleConsumed = false;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 BlockerOwnership 멤버로 함께 보관하는 상태다. iVersion, iFieldCount 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_BLOCKER_OWNERSHIP final
{
	uint32_t iVersion = 0u;
	uint32_t iFieldCount = 0u;
	uint32_t iTokenOccurrenceCount = 0u;
	string strProjectionSha256;
};

// EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM가 Admission 멤버로 함께 보관하는 상태다. bArtifactBinding, bPolicyRoute 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_PROGRAM_ADMISSION final
{
	bool_t bArtifactBinding = false;
	bool_t bPolicyRoute = false;
	bool_t bSourceHandlerSelection = false;
	bool_t bDistributionEvaluatorSelection = false;
	bool_t bMaterialPolicySelection = false;
	bool_t bGeometryBinding = false;
	bool_t bSourceExact = false;
	bool_t bRuntimeExecution = false;
	bool_t bProduct = false;
	vector<string> Blockers;
};

// EffectDocumentCodecDetail::InspectArtist31470TrackAUpgrade(Loading_EffectDocumentCodec_Artist31470.cpp)가 Program로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM final
{
	EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM_IDENTITY Identity;
	string strCharacterClass;
	uint32_t iSkillId = 0u;
	string strInputSlot;
	string strPolicyTargetId;
	string strSourceCandidateId;
	string strGeometryBindingAssetId;
	string strRuntimeCatalogAssetId;
	string strIdentityRouteId;
	string strPolicyRouteBindingSha256;
	string strParticleSystemPolicySha256;
	string strMaterialEvaluatorOracleContractSha256;
	EFFECT_RUNTIME_PROGRAM_POLICY_ROUTE PolicyRoute;
	EFFECT_RUNTIME_PROGRAM_PARTICLE_POLICY ParticleSystemPolicy;
	EFFECT_RUNTIME_PROGRAM_MATERIAL_EVALUATOR_CONTRACT
	MaterialEvaluatorOracleContract;
	EFFECT_RUNTIME_PROGRAM_BLOCKER_OWNERSHIP BlockerOwnership;
	EFFECT_RUNTIME_PROGRAM_ADMISSION Admission;
	vector<EFFECT_RUNTIME_PROGRAM_INPUT_ARTIFACT> InputArtifacts;
	vector<EFFECT_RUNTIME_PROGRAM_HANDLER> Handlers;
	vector<EFFECT_RUNTIME_PROGRAM_EMITTER> Emitters;
	vector<EFFECT_RUNTIME_PROGRAM_ACTION_SCHEDULE> ActionSchedules;
	vector<EFFECT_RUNTIME_PROGRAM_MODULE> Modules;
	vector<EFFECT_RUNTIME_PROGRAM_PROPERTY> Properties;
	vector<EFFECT_RUNTIME_PROGRAM_PRIMITIVE_LEAF> PrimitiveLeaves;
	vector<EFFECT_RUNTIME_PROGRAM_LITERAL> Literals;
	vector<EFFECT_RUNTIME_PROGRAM_DISTRIBUTION> Distributions;
	vector<EFFECT_RUNTIME_PROGRAM_SEED_POLICY> SeedPolicies;
	vector<EFFECT_RUNTIME_PROGRAM_IMPLICIT_DEFAULT> ImplicitDefaults;
	vector<EFFECT_RUNTIME_PROGRAM_POINT_LIGHT_FIELD> PointLightFields;
	vector<EFFECT_RUNTIME_PROGRAM_MATERIAL_FAMILY> MaterialFamilies;
	vector<EFFECT_RUNTIME_PROGRAM_MATERIAL_RECIPE> MaterialRecipes;
	vector<EFFECT_RUNTIME_PROGRAM_MATERIAL_VALUE> MaterialInputs;
	vector<EFFECT_RUNTIME_PROGRAM_MATERIAL_VALUE> MaterialStaticBindings;
	vector<EFFECT_RUNTIME_PROGRAM_MATERIAL_VALUE> MaterialRenderBindings;
	vector<EFFECT_RUNTIME_PROGRAM_MATERIAL_OCCURRENCE> MaterialOccurrences;
	vector<EFFECT_RUNTIME_PROGRAM_MATERIAL_POLICY> MaterialPolicies;
	vector<EFFECT_RUNTIME_PROGRAM_TEXTURE_BINDING> MaterialTextureBindings;
	vector<EFFECT_RUNTIME_PROGRAM_RENDERER_TEXTURE> RendererTextureResources;
	vector<EFFECT_RUNTIME_PROGRAM_GEOMETRY_CARRIER> GeometryCarriers;
	vector<EFFECT_RUNTIME_PROGRAM_GEOMETRY_USE> GeometryUses;
};

// EFFECT_RUNTIME_AUTHORITY_IDENTITY가 Derived 멤버로 함께 보관하는 상태다. strSourceContractHash, strSourceSemanticClosureHash 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_DERIVED_IDENTITY final
{
	string strSourceContractHash;
	string strSourceSemanticClosureHash;
	string strGeometryContractHash;
	string strMaterialContractHash;
	string strResourceBindingHash;
	string strCompilerInputHash;
};

// EFFECT_RUNTIME_HANDLER_RECEIPT가 ExecutionContract 멤버로 함께 보관하는 상태다. ArtifactBindingBlockers, ExecutionBlockers 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_EXECUTION_CONTRACT final
{
	vector<string> ArtifactBindingBlockers;
	vector<string> ExecutionBlockers;
	bool_t bExecutionAdmission = false;
};

// EFFECT_COMPILED_RUNTIME_DOCUMENT가 HandlerReceipts의 원소로 보관한다. 한 원소에는 strHandlerId, strHandlerSha256 값이 함께 들어간다.
struct EFFECT_RUNTIME_HANDLER_RECEIPT final
{
	string strHandlerId;
	string strHandlerSha256;
	EFFECT_RUNTIME_EXECUTION_CONTRACT ExecutionContract;
};

// EFFECT_COMPILED_RUNTIME_DOCUMENT가 Identity 멤버로 함께 보관하는 상태다. strEffectAssetId, iArtifactRevision 값은 이 멤버에 속한다.
struct EFFECT_RUNTIME_AUTHORITY_IDENTITY final
{
	string strEffectAssetId;
	uint32_t iArtifactRevision = 0u;
	string strCompilerRevision;
	EFFECT_RUNTIME_DERIVED_IDENTITY Derived;
	string strAuthoringCarrierSha256;
	string strAssemblySha256;
	string strCompiledArtifactSha256;
	string strCompiledReceiptSha256;
	string strCompiledIrSha256;
	string strCompilerReceiptTokenSha256;
};

// CEffectRuntimeAuthorityCodec::Parse_DerivedEntry(Effect_RuntimeAuthority.cpp)가 OutDocument로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct EFFECT_COMPILED_RUNTIME_DOCUMENT final
{
	EFFECT_RUNTIME_AUTHORITY_IDENTITY Identity;
	EFFECT_RUNTIME_EXECUTION_CONTRACT ExecutionContract;
	vector<EFFECT_RUNTIME_HANDLER_RECEIPT> HandlerReceipts;
	uint32_t iOpcodeCount = 0u;
	uint32_t iResourceBindingCount = 0u;
	bool_t bArtifactBindingSelfConsistent = false;
	bool_t bExternalIdentityAuthenticated = false;
	bool_t bArtifactExecutionAdmission = false;
	bool_t bTypedProgramMaterialized = false;
	bool_t bRuntimeExecutionAdmission = false;
	bool_t bProductAdmission = false;
	vector<string> RuntimeBlockers;
};

class CEffectRuntimeAuthorityCodec final
{
public:
	static bool_t Parse_DerivedEntry(
		const DATA_JSON_VALUE& Value,
		shared_ptr<const EFFECT_COMPILED_RUNTIME_DOCUMENT>& OutDocument,
		string& strOutError);
	static string Serialize_CanonicalJson(const DATA_JSON_VALUE& Value);
	static string Serialize_PrettyJson(const DATA_JSON_VALUE& Value);
	static string Compute_Sha256Hex(string_view Value);
	static EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM_IDENTITY Get_FrozenArtist31470FProgramIdentity();
	static bool_t Parse_ReconstructedRuntimeProgram(
		string_view Utf8Json,
		const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM_IDENTITY& ExpectedIdentity,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM>& InOutProgram,
		string& strOutError);
};

NS_END
