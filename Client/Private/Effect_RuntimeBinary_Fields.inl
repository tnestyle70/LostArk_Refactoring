// schema-sha256: 0ae49266f644e8b40bd288498c1376fd16a785683847009500a7c499ab8bf5b9
// Tools/RuntimeData/generate_effect_fields.py로 생성한다. 읽기와 쓰기가 같은 필드 순서를 사용한다.
inline constexpr std::array<unsigned char, 32> SCHEMA_HASH
{
	0x0a, 0xe4, 0x92, 0x66, 0xf6, 0x44, 0xe8, 0xb4,
	0x0b, 0xd2, 0x88, 0x49, 0x8c, 0x13, 0x76, 0xfd,
	0x16, 0xa7, 0x85, 0x68, 0x38, 0x47, 0x00, 0x95,
	0x00, 0xa7, 0xc4, 0x99, 0xab, 0x8b, 0xf5, 0xb9,
};

template<class T> inline constexpr size_t MIN_RECORD_BYTES = 0;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_AUTHORED_RUNTIME_EDGE_HISTORY_DESC> = 17u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_AUTHORED_RUNTIME_EDGE_SAMPLE_DESC> = 40u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_AUTHORING_COLOR_OVERRIDE_DESC> = 36u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC> = 12u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC> = 12u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_DISTRIBUTION_DESC> = 107u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_DISTRIBUTION_KEY_DESC> = 101u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_ELEMENT_DESC> = 1603u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_MATERIAL_SCALAR_PARAMETER_DESC> = 12u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_MATERIAL_TEXTURE_LANE_DESC> = 62u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_MATERIAL_VECTOR_PARAMETER_DESC> = 24u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_MODEL_CUE_DESC> = 156u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_NAMED_BOOL_DESC> = 9u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_NAMED_FLOAT4_DESC> = 24u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_NAMED_FLOAT_DESC> = 12u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_NAMED_TEXTURE_DESC> = 23u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_OWNER_CONTROL_DESC> = 33u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_OWNER_CONTROL_KEY> = 20u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_PARAMETER_MODE> = 1u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_PARTICLE_BURST_DESC> = 12u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_RESOURCE_BINDING_DESC> = 8u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_LITERAL_DESC> = 18u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_LOCAL_REFERENCE_BINDING_DESC> = 41u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_MATERIAL_PARAMETER_TRACK> = 112u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_MATERIAL_SLOT_DESC> = 253u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_MODEL_ANIMATION> = 24u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_MODULE_COVERAGE_DESC> = 25u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_MODULE_DESC> = 20u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_MODULE_REFERENCE_DESC> = 20u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_PARAMETER_OVERRIDE_DESC> = 44u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_PRESENTATION_PARAMETER_DESC> = 39u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_PROPERTY_COVERAGE_DESC> = 17u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_TRANSFORM_NODE> = 256u;
template<> inline constexpr size_t MIN_RECORD_BYTES<EFFECT_SOURCE_TYPED_FIELD_DESC> = 34u;
template<> inline constexpr size_t MIN_RECORD_BYTES<WORLD_SEQUENCE_MATERIAL_TEXTURE> = 9u;
template<> inline constexpr size_t MIN_RECORD_BYTES<f32_t> = 4u;
template<> inline constexpr size_t MIN_RECORD_BYTES<string> = 4u;

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_ACTION_CUE_ATTACHMENT_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.bFollow) &&
		io.Field(value.eOrientation) &&
		io.Field(value.strSourceAnchorSlotId) &&
		io.Field(value.strRuntimeAnchorSlotId) &&
		io.Field(value.strRuntimeBoneName) &&
		io.Field(value.strModelCueId) &&
		io.Field(value.fSnapshotRootSourceBasisYawDegrees) &&
		io.Field(value.SocketLocalTransform);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_AFTERIMAGE_DESC>)
{
	return io.Field(value.fSampleIntervalSeconds) &&
		io.Field(value.iMaxCopies) &&
		io.Field(value.fAlphaExponent);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_ATTACHMENT_ORIENTATION>)
{
	return static_cast<uint8_t>(EFFECT_ATTACHMENT_ORIENTATION::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_AUTHORED_RUNTIME_BAKED_EDGE_LANE>)
{
	return static_cast<uint8_t>(EFFECT_AUTHORED_RUNTIME_BAKED_EDGE_LANE::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_AUTHORED_RUNTIME_CARRIER_ADMISSION>)
{
	return static_cast<uint8_t>(EFFECT_AUTHORED_RUNTIME_CARRIER_ADMISSION::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_AUTHORED_RUNTIME_CARRIER_DESC>)
{
	return io.Field(value.iFormatVersion) &&
		io.Field(value.eKind) &&
		io.Field(value.eAdmission) &&
		io.Field(value.strTypeDataModuleStableId) &&
		io.Field(value.strHistoryId) &&
		io.Field(value.eEdgeLane);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_AUTHORED_RUNTIME_CARRIER_KIND>)
{
	return static_cast<uint8_t>(EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_AUTHORED_RUNTIME_COORDINATE_BASIS>)
{
	return static_cast<uint8_t>(EFFECT_AUTHORED_RUNTIME_COORDINATE_BASIS::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_AUTHORED_RUNTIME_EDGE_HISTORY_DESC>)
{
	return io.Field(value.strHistoryId) &&
		io.Field(value.eCoordinateBasis) &&
		io.Field(value.fSourceEndTimeSeconds) &&
		io.Field(value.fPlaybackClampSeconds) &&
		io.Field(value.Samples);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_AUTHORED_RUNTIME_EDGE_SAMPLE_DESC>)
{
	return io.Field(value.fRelativeTimeSeconds) &&
		io.Field(value.vFirstEdgeUE3Cm) &&
		io.Field(value.vControlPointUE3Cm) &&
		io.Field(value.vSecondEdgeUE3Cm);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_AUTHORED_RUNTIME_EXTENSIONS_DESC>)
{
	return io.Field(value.iFormatVersion) &&
		io.Field(value.BakedEdgeHistories);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_AUTHORING_COLOR_OVERRIDE_DESC>)
{
	return io.Field(value.strName) &&
		io.Field(value.vValue) &&
		io.Field(value.vCompilerValue);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_AUTHORING_OVERRIDES_DESC>)
{
	return io.Field(value.ResourceBindings) &&
		io.Field(value.Scalars) &&
		io.Field(value.Colors);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_AUTHORING_RESOURCE_OVERRIDE_DESC>)
{
	return io.Field(value.strSlotId) &&
		io.Field(value.strAssetId) &&
		io.Field(value.strCompilerAssetId);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_AUTHORING_SCALAR_OVERRIDE_DESC>)
{
	return io.Field(value.strName) &&
		io.Field(value.fValue) &&
		io.Field(value.fCompilerValue);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_CASCADE_RECIPE_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.bSimulationOnly) &&
		io.Field(value.strParticleSystemOccurrenceId) &&
		io.Field(value.strEmitterName) &&
		io.Field(value.bAuthoredModuleOverrides) &&
		io.Field(value.strRendererShape) &&
		io.Field(value.strSourceContractProfileId) &&
		io.Field(value.strSourceContractSha256) &&
		io.Field(value.strSourceGraphSha256) &&
		io.Field(value.strSourceClosureSha256) &&
		io.Field(value.strSourceMaterialClosureSha256) &&
		io.Field(value.iSourcePeakActiveParticles) &&
		io.Field(value.fEmitterDelaySeconds) &&
		io.Field(value.fEmitterDurationSeconds) &&
		io.Field(value.iEmitterLoopCount) &&
		io.Field(value.Bursts) &&
		io.Field(value.Modules) &&
		io.Field(value.LocalReferenceBindings) &&
		io.Field(value.ModuleCoverage) &&
		io.Field(value.CompilerEvidence) &&
		io.Field(value.CompiledExecutionAdmission) &&
		io.Field(value.MaterialAdmission) &&
		io.Field(value.GeometryBinding);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_COLOR_DESC>)
{
	return io.Field(value.vColorOffset) &&
		io.Field(value.vColorMultiply) &&
		io.Field(value.fColorClip) &&
		io.Field(value.fEmissiveIntensity) &&
		io.Field(value.fDistortionIntensity) &&
		io.Field(value.bDistortionOnBaseMaterial) &&
		io.Field(value.fRadialTime) &&
		io.Field(value.fRadialIntensity);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_COMPOSITION_LAYER>)
{
	return static_cast<uint8_t>(EFFECT_COMPOSITION_LAYER::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_DECAL_DETAIL_DESC>)
{
	return io.Field(value.vSize) &&
		io.Field(value.fDepth) &&
		io.Field(value.eReceiverMode) &&
		io.Field(value.fNormalCutoff) &&
		io.Field(value.fEdgeFade);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_DECAL_RECEIVER_MODE>)
{
	return static_cast<uint8_t>(EFFECT_DECAL_RECEIVER_MODE::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_DETAIL_DESC>)
{
	return io.Field(value.Transform) &&
		io.Field(value.Color) &&
		io.Field(value.UV) &&
		io.Field(value.Timing) &&
		io.Field(value.Mesh) &&
		io.Field(value.Sprite) &&
		io.Field(value.Decal) &&
		io.Field(value.LinearLerp) &&
		io.Field(value.Particle) &&
		io.Field(value.Trail) &&
		io.Field(value.AfterImage) &&
		io.Field(value.Light) &&
		io.Field(value.ScreenPost);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_DISTRIBUTION_DESC>)
{
	return io.Field(value.strPropertyPath) &&
		io.Field(value.strReferenceId) &&
		io.Field(value.strOccurrenceId) &&
		io.Field(value.strPayloadStatus) &&
		io.Field(value.strFidelity) &&
		io.Field(value.ExecutionAdmission) &&
		io.Field(value.strSourceClass) &&
		io.Field(value.strSourceObjectPath) &&
		io.Field(value.strParameterName) &&
		io.Field(value.eParameterBinding) &&
		io.Field(value.ParameterMapping) &&
		io.Field(value.iComponentCount) &&
		io.Field(value.iOperation) &&
		io.Field(value.iRandomLockAxes) &&
		io.Field(value.iLookupTableChunkSize) &&
		io.Field(value.iLookupTableNumElements) &&
		io.Field(value.fLookupTableTimeScale) &&
		io.Field(value.fLookupTableStartTime) &&
		io.Field(value.vDefaultMinimum) &&
		io.Field(value.vDefaultMaximum) &&
		io.Field(value.LookupTable) &&
		io.Field(value.Keys);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_DISTRIBUTION_INTERPOLATION>)
{
	return static_cast<uint8_t>(EFFECT_DISTRIBUTION_INTERPOLATION::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_DISTRIBUTION_KEY_DESC>)
{
	return io.Field(value.fTime) &&
		io.Field(value.vMinimum) &&
		io.Field(value.vMaximum) &&
		io.Field(value.vArriveTangentMinimum) &&
		io.Field(value.vLeaveTangentMinimum) &&
		io.Field(value.vArriveTangentMaximum) &&
		io.Field(value.vLeaveTangentMaximum) &&
		io.Field(value.eInterpolation);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_DISTRIBUTION_PARAMETER_BINDING>)
{
	return static_cast<uint8_t>(EFFECT_DISTRIBUTION_PARAMETER_BINDING::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_DOCUMENT_DESC>)
{
	return io.Field(value.iFormatVersion) &&
		io.Field(value.iLoadedFormatVersion) &&
		io.Field(value.bSourceContract) &&
		io.Field(value.strEffectAssetId) &&
		io.Field(value.strDisplayName) &&
		io.Field(value.fBloomIntensity) &&
		io.Field(value.ParticleSystem) &&
		io.Field(value.ModelCues) &&
		io.Field(value.SourceModelPreview) &&
		io.Field(value.OwnerControls) &&
		io.Field(value.RuntimeExtensions) &&
		io.Field(value.Elements);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_ELEMENT_DESC>)
{
	return io.Field(value.strElementId) &&
		io.Field(value.strDisplayName) &&
		io.Field(value.strGroupId) &&
		io.Field(value.strSourceNode) &&
		io.Field(value.bVisible) &&
		io.Field(value.eKind) &&
		io.Field(value.RuntimeCarrier) &&
		io.Field(value.eCompositionLayer) &&
		io.Field(value.Renderer) &&
		io.Field(value.ResourceBindings) &&
		io.Field(value.UnboundSourceResources) &&
		io.Field(value.Material) &&
		io.Field(value.ActionCueAttachment) &&
		io.Field(value.TransformInheritance) &&
		io.Field(value.SourceTransformTrack) &&
		io.Field(value.Detail) &&
		io.Field(value.SourceRecipe) &&
		io.Field(value.SourcePresentation) &&
		io.Field(value.AuthoringOverrides);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_ELEMENT_KIND>)
{
	return static_cast<uint8_t>(EFFECT_ELEMENT_KIND::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_LIGHT_DETAIL_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.eProfile) &&
		io.Field(value.eStatus) &&
		io.Field(value.fRange) &&
		io.Field(value.fIntensity) &&
		io.Field(value.vColor) &&
		io.Field(value.vAmbient) &&
		io.Field(value.fFalloffExponent) &&
		io.Field(value.vDirection) &&
		io.Field(value.fInnerConeDegrees) &&
		io.Field(value.fOuterConeDegrees) &&
		io.Field(value.fSpecularIntensity);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_LIGHT_PROFILE>)
{
	return static_cast<uint8_t>(EFFECT_LIGHT_PROFILE::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_LINEAR_LERP_DESC>)
{
	return io.Field(value.bPosition) &&
		io.Field(value.vEndPosition) &&
		io.Field(value.bRotation) &&
		io.Field(value.vEndRotationDegrees) &&
		io.Field(value.bRevolution) &&
		io.Field(value.vEndRevolutionDegreesPerSecond) &&
		io.Field(value.bScale) &&
		io.Field(value.vEndScale) &&
		io.Field(value.bVelocity) &&
		io.Field(value.vEndVelocityPerSecond) &&
		io.Field(value.bColorOffset) &&
		io.Field(value.vEndColorOffset) &&
		io.Field(value.bColorMultiply) &&
		io.Field(value.vEndColorMultiply) &&
		io.Field(value.bEmissiveIntensity) &&
		io.Field(value.fEndEmissiveIntensity) &&
		io.Field(value.bRingFillProgress) &&
		io.Field(value.fEndRingFillProgress);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_LINEAR_REVEAL_AXIS>)
{
	return static_cast<uint8_t>(EFFECT_LINEAR_REVEAL_AXIS::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_LINEAR_REVEAL_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.eAxis) &&
		io.Field(value.bInvert) &&
		io.Field(value.fStartSeconds) &&
		io.Field(value.fDurationSeconds) &&
		io.Field(value.fEdgeWidth) &&
		io.Field(value.fSoftness) &&
		io.Field(value.vEdgeColor) &&
		io.Field(value.fEdgeEmissive);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_MATERIAL_COMPARISON_FUNCTION>)
{
	return static_cast<uint8_t>(EFFECT_MATERIAL_COMPARISON_FUNCTION::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_MATERIAL_DESC>)
{
	return io.Field(value.strTemplateId) &&
		io.Field(value.strSourceMaterialPath) &&
		io.Field(value.bColorTexturesSRGB) &&
		io.Field(value.eRenderProfile) &&
		io.Field(value.SourceMaterial) &&
		io.Field(value.Execution);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_MATERIAL_EXECUTION_BACKEND>)
{
	return static_cast<uint8_t>(EFFECT_MATERIAL_EXECUTION_BACKEND::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_MATERIAL_EXECUTION_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.bFailClosed) &&
		io.Field(value.bAuthoringApproximate) &&
		io.Field(value.eFidelity) &&
		io.Field(value.iVersion) &&
		io.Field(value.eBackend) &&
		io.Field(value.iOpcode) &&
		io.Field(value.iPassIndex) &&
		io.Field(value.strRasterizerState) &&
		io.Field(value.strDepthStencilState) &&
		io.Field(value.strBlendState) &&
		io.Field(value.iStencilReference) &&
		io.Field(value.iTextureLaneCount) &&
		io.Field(value.iTextureMask) &&
		io.Field(value.TextureLanes) &&
		io.Field(value.StandardColorV1) &&
		io.Field(value.iDynamicConsumedMask) &&
		io.Field(value.iDynamicSuppressedMask) &&
		io.Field(value.iParticleColorPolicy) &&
		io.Field(value.iParticleColorConsumedMask) &&
		io.Field(value.iParticleColorSuppressedMask) &&
		io.Field(value.iScalarCount) &&
		io.Field(value.iVectorCount) &&
		io.Field(value.iInputCount) &&
		io.Field(value.InputConsumedMask) &&
		io.Field(value.InputSuppressedMask) &&
		io.Field(value.VectorComponentConsumedMask) &&
		io.Field(value.VectorComponentSuppressedMask) &&
		io.Field(value.iStaticInputCount) &&
		io.Field(value.iStaticSelectedMask) &&
		io.Field(value.iStaticConsumedMask) &&
		io.Field(value.iStaticSuppressedMask) &&
		io.Field(value.iRenderInputCount) &&
		io.Field(value.iRenderConsumedMask) &&
		io.Field(value.iRenderSuppressedMask) &&
		io.Field(value.Scalars) &&
		io.Field(value.Vectors) &&
		io.Field(value.ArtistParameters) &&
		io.Field(value.Colors);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_MATERIAL_EXECUTION_FIDELITY>)
{
	return static_cast<uint8_t>(EFFECT_MATERIAL_EXECUTION_FIDELITY::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_MATERIAL_SAMPLER_DESC>)
{
	return io.Field(value.eFilter) &&
		io.Field(value.eAddressU) &&
		io.Field(value.eAddressV) &&
		io.Field(value.eAddressW) &&
		io.Field(value.fMipLodBias) &&
		io.Field(value.iMaxAnisotropy) &&
		io.Field(value.eComparison) &&
		io.Field(value.vBorderColor) &&
		io.Field(value.fMinLod) &&
		io.Field(value.fMaxLod);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_MATERIAL_SCALAR_PARAMETER_DESC>)
{
	return io.Field(value.strName) &&
		io.Field(value.iPackedIndex) &&
		io.Field(value.fValue);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE>)
{
	return static_cast<uint8_t>(EFFECT_MATERIAL_TEXTURE_ADDRESS_MODE::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_MATERIAL_TEXTURE_FILTER>)
{
	return static_cast<uint8_t>(EFFECT_MATERIAL_TEXTURE_FILTER::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_MATERIAL_TEXTURE_LANE_DESC>)
{
	return io.Field(value.strLaneId) &&
		io.Field(value.strRole) &&
		io.Field(value.strAssetId) &&
		io.Field(value.iTextureRegister) &&
		io.Field(value.iSamplerRegister) &&
		io.Field(value.strSourceChannel) &&
		io.Field(value.eColorSpace) &&
		io.Field(value.Sampler);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_MATERIAL_VECTOR_PARAMETER_DESC>)
{
	return io.Field(value.strName) &&
		io.Field(value.iPackedIndex) &&
		io.Field(value.vValue);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_MESH_DETAIL_DESC>)
{
	return io.Field(value.bUseModelMaterial) &&
		io.Field(value.bInheritParentRotation) &&
		io.Field(value.fModelPreScale) &&
		io.Field(value.vSourceTypeDataRotationDegrees) &&
		io.Field(value.RingFill) &&
		io.Field(value.SourceMaterialSlots);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_MESH_RING_FILL_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.fProgress) &&
		io.Field(value.eDirection) &&
		io.Field(value.fFeather) &&
		io.Field(value.bInvert);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_MODEL_CUE_AFTERIMAGE_DESC>)
{
	return io.Field(value.fEmissionStartSeconds) &&
		io.Field(value.fEmissionEndSeconds) &&
		io.Field(value.fSampleIntervalSeconds) &&
		io.Field(value.fSampleLifetimeSeconds) &&
		io.Field(value.iMaxSamples) &&
		io.Field(value.strAppearanceBasis) &&
		io.Field(value.bLiveOwnerPose) &&
		io.Field(value.bOnlyLocalPlayer) &&
		io.Field(value.bCaptureInitialPose) &&
		io.Field(value.iSourcePartType) &&
		io.Field(value.EndColor) &&
		io.Field(value.fSourceColorIntensity);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_MODEL_CUE_ALPHA_MODE>)
{
	return static_cast<uint8_t>(EFFECT_MODEL_CUE_ALPHA_MODE::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_MODEL_CUE_DESC>)
{
	return io.Field(value.strCueId) &&
		io.Field(value.strModelAssetId) &&
		io.Field(value.strAnimationSetAssetId) &&
		io.Field(value.strClipName) &&
		io.Field(value.strSuppressHorizontalRootMotionBone) &&
		io.Field(value.iRootMotionVerticalAxis) &&
		io.Field(value.fRootMotionVerticalScale) &&
		io.Field(value.Afterimage) &&
		io.Field(value.fStartDelaySeconds) &&
		io.Field(value.fDurationSeconds) &&
		io.Field(value.fClipPlayRate) &&
		io.Field(value.LocalTransform) &&
		io.Field(value.vAssetPreScale) &&
		io.Field(value.vAssetPreRotationDegrees) &&
		io.Field(value.vColorMultiply) &&
		io.Field(value.fOpacity) &&
		io.Field(value.eAlphaMode) &&
		io.Field(value.bHoldLastFrame) &&
		io.Field(value.bLoop) &&
		io.Field(value.bVisible) &&
		io.Field(value.bCastsShadow) &&
		io.Field(value.Material) &&
		io.Field(value.SourceMaterialProfile) &&
		io.Field(value.MaterialParameterTracks);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_NAMED_BOOL_DESC>)
{
	return io.Field(value.strName) &&
		io.Field(value.strGroup) &&
		io.Field(value.bValue);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_NAMED_FLOAT4_DESC>)
{
	return io.Field(value.strName) &&
		io.Field(value.strGroup) &&
		io.Field(value.vValue);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_NAMED_FLOAT_DESC>)
{
	return io.Field(value.strName) &&
		io.Field(value.strGroup) &&
		io.Field(value.fValue);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_NAMED_TEXTURE_DESC>)
{
	return io.Field(value.strName) &&
		io.Field(value.strGroup) &&
		io.Field(value.strSourceObjectPath) &&
		io.Field(value.strAssetId) &&
		io.Field(value.eAddressU) &&
		io.Field(value.eAddressV) &&
		io.Field(value.eColorSpace) &&
		io.Field(value.strSamplingEvidence);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_OWNER_CONTROL_DESC>)
{
	return io.Field(value.strControlId) &&
		io.Field(value.strKind) &&
		io.Field(value.strParameter) &&
		io.Field(value.strMappingBasis) &&
		io.Field(value.iSourceTargetType) &&
		io.Field(value.bOnlyLocalPlayer) &&
		io.Field(value.fStartSeconds) &&
		io.Field(value.Keys) &&
		io.Field(value.SourceValues);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_OWNER_CONTROL_KEY>)
{
	return io.Field(value.fSeconds) &&
		io.Field(value.Value);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_OWNER_RADIAL_MASK_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.vCenterXZ) &&
		io.Field(value.fRadius) &&
		io.Field(value.fFeather);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_PARAMETER_MAPPING_DESC>)
{
	return io.Field(value.Modes) &&
		io.Field(value.vMinInput) &&
		io.Field(value.vMaxInput) &&
		io.Field(value.vMinOutput) &&
		io.Field(value.vMaxOutput);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_PARAMETER_MODE>)
{
	return static_cast<uint8_t>(EFFECT_PARAMETER_MODE::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_PARTICLE_ATTRACTOR_TARGET_SPACE>)
{
	return static_cast<uint8_t>(EFFECT_PARTICLE_ATTRACTOR_TARGET_SPACE::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_PARTICLE_BURST_DESC>)
{
	return io.Field(value.fTimeSeconds) &&
		io.Field(value.iCountMinimum) &&
		io.Field(value.iCountMaximum);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_PARTICLE_DESC>)
{
	return io.Field(value.iMaxParticles) &&
		io.Field(value.fSpawnRatePerSecond) &&
		io.Field(value.fFixedCenterSpacingWorldUnits) &&
		io.Field(value.iBurstCount) &&
		io.Field(value.iRandomSeed) &&
		io.Field(value.vLifeTimeSeconds) &&
		io.Field(value.vInitialPositionMin) &&
		io.Field(value.vInitialPositionMax) &&
		io.Field(value.vInitialVelocityMin) &&
		io.Field(value.vInitialVelocityMax) &&
		io.Field(value.vAcceleration) &&
		io.Field(value.vStartSize) &&
		io.Field(value.vEndSize) &&
		io.Field(value.bLocalSpace) &&
		io.Field(value.bBillboard) &&
		io.Field(value.fDrag) &&
		io.Field(value.vRotationRangeDegrees) &&
		io.Field(value.vSpinRangeDegreesPerSecond) &&
		io.Field(value.bSubUVOverLife) &&
		io.Field(value.iDynamicParameterComponentMask) &&
		io.Field(value.vDynamicParameterStart) &&
		io.Field(value.vDynamicParameterEnd) &&
		io.Field(value.SpawnShape) &&
		io.Field(value.InitialOrientation) &&
		io.Field(value.InitialVelocity) &&
		io.Field(value.TargetAttractor) &&
		io.Field(value.SourceScale);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_PARTICLE_INITIAL_ORIENTATION_DESC>)
{
	return io.Field(value.eMode) &&
		io.Field(value.fOffsetDegrees);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_PARTICLE_INITIAL_VELOCITY_DESC>)
{
	return io.Field(value.eMode) &&
		io.Field(value.vSpeedRange) &&
		io.Field(value.fConeAngleDegrees) &&
		io.Field(value.bUniformSolidAngle);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_PARTICLE_ORIENTATION_MODE>)
{
	return static_cast<uint8_t>(EFFECT_PARTICLE_ORIENTATION_MODE::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_PARTICLE_SOURCE_SCALE_DESC>)
{
	return io.Field(value.fCount) &&
		io.Field(value.fSize) &&
		io.Field(value.fLifeTime) &&
		io.Field(value.fSpeed) &&
		io.Field(value.fRotation) &&
		io.Field(value.fAlpha) &&
		io.Field(value.fSpawnDelay);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_PARTICLE_SPAWN_DISTRIBUTION>)
{
	return static_cast<uint8_t>(EFFECT_PARTICLE_SPAWN_DISTRIBUTION::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_PARTICLE_SPAWN_SHAPE>)
{
	return static_cast<uint8_t>(EFFECT_PARTICLE_SPAWN_SHAPE::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_PARTICLE_SPAWN_SHAPE_DESC>)
{
	return io.Field(value.eKind) &&
		io.Field(value.eDistribution) &&
		io.Field(value.fRadius) &&
		io.Field(value.fInnerRadius) &&
		io.Field(value.vExtents) &&
		io.Field(value.fArcDegrees);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_PARTICLE_SYSTEM_DESC>)
{
	return io.Field(value.fUniformScaleMultiplier) &&
		io.Field(value.fYawOffsetDegrees) &&
		io.Field(value.fDirectionYawDegrees) &&
		io.Field(value.fInitialSpeedMultiplier);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_PARTICLE_TARGET_ATTRACTOR_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.eTargetSpace) &&
		io.Field(value.vTargetOffset) &&
		io.Field(value.vActiveNormalized) &&
		io.Field(value.fRadialAcceleration) &&
		io.Field(value.fTangentialAcceleration) &&
		io.Field(value.fMaximumSpeed) &&
		io.Field(value.fConvergenceRadius) &&
		io.Field(value.fArrivalDamping);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_PARTICLE_VELOCITY_MODE>)
{
	return static_cast<uint8_t>(EFFECT_PARTICLE_VELOCITY_MODE::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_PRESENTATION_RUNTIME_STATUS>)
{
	return static_cast<uint8_t>(EFFECT_PRESENTATION_RUNTIME_STATUS::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_RENDERER_DESC>)
{
	return io.Field(value.eType) &&
		io.Field(value.eSourceSpace);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_RENDERER_TYPE>)
{
	return static_cast<uint8_t>(EFFECT_RENDERER_TYPE::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_RENDER_PROFILE>)
{
	return static_cast<uint8_t>(EFFECT_RENDER_PROFILE::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_RESOURCE_BINDING_DESC>)
{
	return io.Field(value.strSlotId) &&
		io.Field(value.strAssetId);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_RING_FILL_DIRECTION>)
{
	return static_cast<uint8_t>(EFFECT_RING_FILL_DIRECTION::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SCREEN_POST_DETAIL_DESC>)
{
	return io.Field(value.strCaptureTargetModelCueId) &&
		io.Field(value.fCaptureShrinkSeconds) &&
		io.Field(value.vCaptureEdgeSpeed) &&
		io.Field(value.vCaptureDestinationOffsetUV) &&
		io.Field(value.fCaptureRotationDegrees) &&
		io.Field(value.bCaptureSquare) &&
		io.Field(value.fCaptureBackgroundDim) &&
		io.Field(value.bCaptureUseModelCenter) &&
		io.Field(value.bEnabled) &&
		io.Field(value.eProfile) &&
		io.Field(value.eStatus) &&
		io.Field(value.fIntensity) &&
		io.Field(value.bIntensityLerp) &&
		io.Field(value.fIntensityEnd) &&
		io.Field(value.fSecondaryIntensity) &&
		io.Field(value.fFrequency) &&
		io.Field(value.vTint) &&
		io.Field(value.iRandomSeed);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_SCREEN_POST_PROFILE>)
{
	return static_cast<uint8_t>(EFFECT_SCREEN_POST_PROFILE::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_ADMISSION_DESC>)
{
	return io.Field(value.bAllowed) &&
		io.Field(value.Blockers);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_SOURCE_BLEND_CLASS>)
{
	return static_cast<uint8_t>(EFFECT_SOURCE_BLEND_CLASS::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_COMPILER_EVIDENCE_DESC>)
{
	return io.Field(value.strArtifactFileSha256) &&
		io.Field(value.strArtifactSelfSha256) &&
		io.Field(value.strEvidenceId) &&
		io.Field(value.strSourceEvidenceStatus) &&
		io.Field(value.strSourceCueId) &&
		io.Field(value.strSourceOccurrenceId) &&
		io.Field(value.strSourceSystemId) &&
		io.Field(value.strSourceEmitterPath) &&
		io.Field(value.strSourceEmitterNodeId) &&
		io.Field(value.strLodSelectionPolicy) &&
		io.Field(value.strSelectedLodPath) &&
		io.Field(value.strSelectedLodNodeId) &&
		io.Field(value.iSelectedLodArrayIndex) &&
		io.Field(value.strSelectedLodLevelProvenance) &&
		io.Field(value.strSelectedLodEnabledProvenance) &&
		io.Field(value.iNonSelectedLodCount) &&
		io.Field(value.ModuleReferenceOrder) &&
		io.Field(value.vCueSourcePositionUeUnits) &&
		io.Field(value.CueLocalTransform) &&
		io.Field(value.ParameterOverrides) &&
		io.Field(value.CompositionOrder) &&
		io.Field(value.strLocalReferenceClosureFileSha256) &&
		io.Field(value.strLocalReferenceClosureSelfSha256) &&
		io.Field(value.strGeometryParityFileSha256) &&
		io.Field(value.strGeometryParitySelfSha256);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_SOURCE_COVERAGE_STATUS>)
{
	return static_cast<uint8_t>(EFFECT_SOURCE_COVERAGE_STATUS::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_GEOMETRY_BINDING_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.strAssetId) &&
		io.Field(value.strReceiptFileSha256) &&
		io.Field(value.strReceiptSelfSha256) &&
		io.Field(value.fCarrierGeometryPreScale) &&
		io.Field(value.strParticleScaleSemantics) &&
		io.Field(value.strStatus) &&
		io.Field(value.Blockers);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_LITERAL_DESC>)
{
	return io.Field(value.strPropertyPath) &&
		io.Field(value.eKind) &&
		io.Field(value.bBoolean) &&
		io.Field(value.fNumber) &&
		io.Field(value.strString);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_SOURCE_LITERAL_KIND>)
{
	return static_cast<uint8_t>(EFFECT_SOURCE_LITERAL_KIND::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_LOCAL_REFERENCE_BINDING_DESC>)
{
	return io.Field(value.strReferenceKind) &&
		io.Field(value.strReferenceId) &&
		io.Field(value.strDefinitionId) &&
		io.Field(value.strOccurrenceId) &&
		io.Field(value.strModuleStableId) &&
		io.Field(value.strPropertyPath) &&
		io.Field(value.strProvenance) &&
		io.Field(value.ExactPayload) &&
		io.Field(value.CurrentDefaultEvidence) &&
		io.Field(value.ExecutionAdmission);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_MATERIAL_ADMISSION_DESC>)
{
	return io.Field(value.strStatus) &&
		io.Field(value.SourceMaterialPaths) &&
		io.Field(value.strMaterialRecipeId) &&
		io.Field(value.strRenderStateRecipeId) &&
		io.Field(value.Blockers);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_MATERIAL_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.strProfileId) &&
		io.Field(value.strRuntimeShaderProfileId) &&
		io.Field(value.strParentMaterialPath) &&
		io.Field(value.eStatus) &&
		io.Field(value.eSourceBlendClass) &&
		io.Field(value.Textures) &&
		io.Field(value.Scalars) &&
		io.Field(value.Vectors) &&
		io.Field(value.StaticSwitches) &&
		io.Field(value.DynamicParameterSemantics) &&
		io.Field(value.strSubUVMode);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_MATERIAL_PARAMETER_TRACK>)
{
	return io.Field(value.strName) &&
		io.Field(value.bVector) &&
		io.Field(value.Values);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_MATERIAL_SLOT_DESC>)
{
	return io.Field(value.iSourceMaterialIndex) &&
		io.Field(value.Material);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_SOURCE_MATERIAL_STATUS>)
{
	return static_cast<uint8_t>(EFFECT_SOURCE_MATERIAL_STATUS::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_MODEL_ANIMATION>)
{
	return io.Field(value.strRuntimeClip) &&
		io.Field(value.iStartOffsetMs) &&
		io.Field(value.iSourceStartMs) &&
		io.Field(value.iPlayMs) &&
		io.Field(value.fPlayRate) &&
		io.Field(value.strEndPolicy);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_MODEL_PREVIEW>)
{
	return io.Field(value.strGateId) &&
		io.Field(value.strActorProfileId) &&
		io.Field(value.strTargetBossPlacementId) &&
		io.Field(value.Animations);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_MODULE_COVERAGE_DESC>)
{
	return io.Field(value.strModuleStableId) &&
		io.Field(value.strExactSourceClass) &&
		io.Field(value.strAliasId) &&
		io.Field(value.strNormalizedClass) &&
		io.Field(value.eStatus) &&
		io.Field(value.Blockers) &&
		io.Field(value.Properties);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_MODULE_DESC>)
{
	return io.Field(value.strStableId) &&
		io.Field(value.strClassName) &&
		io.Field(value.strObjectPath) &&
		io.Field(value.Literals) &&
		io.Field(value.Distributions);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_MODULE_REFERENCE_DESC>)
{
	return io.Field(value.iOrder) &&
		io.Field(value.iSourceReferenceIndex) &&
		io.Field(value.strRole) &&
		io.Field(value.strSourceObjectId) &&
		io.Field(value.strSourceRecordSha256);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_PARAMETER_OVERRIDE_DESC>)
{
	return io.Field(value.iSourceIndex) &&
		io.Field(value.strName) &&
		io.Field(value.iSourceTypeCode) &&
		io.Field(value.iSourceRecordByteOffset) &&
		io.Field(value.strType) &&
		io.Field(value.fScalarValue) &&
		io.Field(value.vVectorValue) &&
		io.Field(value.iSourceValueByteOffset);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_PRESENTATION_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.strSchema) &&
		io.Field(value.iVersion) &&
		io.Field(value.strProfileId) &&
		io.Field(value.eStatus) &&
		io.Field(value.strSourceObjectPath) &&
		io.Field(value.strSourceActionCueId) &&
		io.Field(value.strSourceEventId) &&
		io.Field(value.iSourceOccurrenceIndex) &&
		io.Field(value.fSourceTimeSeconds) &&
		io.Field(value.Parameters);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_PRESENTATION_PARAMETER_DESC>)
{
	return io.Field(value.strName) &&
		io.Field(value.eKind) &&
		io.Field(value.eStatus) &&
		io.Field(value.strSourcePropertyPath) &&
		io.Field(value.fNumberValue) &&
		io.Field(value.bBoolValue) &&
		io.Field(value.vVectorValue) &&
		io.Field(value.strStringValue);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_SOURCE_PRESENTATION_PARAMETER_KIND>)
{
	return static_cast<uint8_t>(EFFECT_SOURCE_PRESENTATION_PARAMETER_KIND::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_SOURCE_PRESENTATION_PARAMETER_STATUS>)
{
	return static_cast<uint8_t>(EFFECT_SOURCE_PRESENTATION_PARAMETER_STATUS::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_SOURCE_PRESENTATION_STATUS>)
{
	return static_cast<uint8_t>(EFFECT_SOURCE_PRESENTATION_STATUS::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_PROPERTY_COVERAGE_DESC>)
{
	return io.Field(value.strPropertyPath) &&
		io.Field(value.strStorage) &&
		io.Field(value.strProvenance) &&
		io.Field(value.eStatus) &&
		io.Field(value.Blockers);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_SOURCE_SPACE>)
{
	return static_cast<uint8_t>(EFFECT_SOURCE_SPACE::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_SOURCE_TRANSFORM_FRAME>)
{
	return static_cast<uint8_t>(EFFECT_SOURCE_TRANSFORM_FRAME::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_TRANSFORM_NODE>)
{
	return io.Field(value.strSourceObjectPath) &&
		io.Field(value.eFrame) &&
		io.Field(value.vInitialPositionUE3Cm) &&
		io.Field(value.vInitialEulerDegrees) &&
		io.Field(value.vScaleUE3) &&
		io.Field(value.Position) &&
		io.Field(value.Euler) &&
		io.Field(value.bUseQuaternionInterpolation);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_TRANSFORM_TRACK>)
{
	return io.Field(value.strSourceOccurrenceId) &&
		io.Field(value.fSourceTimeOriginSeconds) &&
		io.Field(value.vPreviewOriginUE3Cm) &&
		io.Field(value.Nodes) &&
		io.Field(value.AlphaScale) &&
		io.Field(value.AlphaScaleFactors) &&
		io.Field(value.MaterialParameterTracks);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SOURCE_TYPED_FIELD_DESC>)
{
	return io.Field(value.strPropertyPath) &&
		io.Field(value.eKind) &&
		io.Field(value.bBoolean) &&
		io.Field(value.fNumber) &&
		io.Field(value.strString) &&
		io.Field(value.vVector);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_SOURCE_TYPED_FIELD_KIND>)
{
	return static_cast<uint8_t>(EFFECT_SOURCE_TYPED_FIELD_KIND::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_SPRITE_DETAIL_DESC>)
{
	return io.Field(value.bBillboard) &&
		io.Field(value.bFollowEmitterAxisRotation) &&
		io.Field(value.bTwoSided) &&
		io.Field(value.fBillboardRollDegrees) &&
		io.Field(value.fBillboardRollDegreesPerSecond) &&
		io.Field(value.LinearReveal) &&
		io.Field(value.OwnerRadialMask);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_STANDARD_COLOR_CHANNEL>)
{
	return static_cast<uint8_t>(EFFECT_STANDARD_COLOR_CHANNEL::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_STANDARD_COLOR_DISSOLVE_MODE>)
{
	return static_cast<uint8_t>(EFFECT_STANDARD_COLOR_DISSOLVE_MODE::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_STANDARD_COLOR_EMISSIVE_MODE>)
{
	return static_cast<uint8_t>(EFFECT_STANDARD_COLOR_EMISSIVE_MODE::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_STANDARD_COLOR_LIFETIME_ENVELOPE>)
{
	return static_cast<uint8_t>(EFFECT_STANDARD_COLOR_LIFETIME_ENVELOPE::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_STANDARD_COLOR_MISSING_LANE_POLICY>)
{
	return static_cast<uint8_t>(EFFECT_STANDARD_COLOR_MISSING_LANE_POLICY::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_STANDARD_COLOR_V1_DESC>)
{
	return io.Field(value.iPacketVersion) &&
		io.Field(value.strBaseRadianceLaneId) &&
		io.Field(value.eBaseRadianceChannel) &&
		io.Field(value.strCoverageLaneId) &&
		io.Field(value.eCoverageChannel) &&
		io.Field(value.eEmissiveMode) &&
		io.Field(value.eLifetimeEnvelope) &&
		io.Field(value.eDissolveMode) &&
		io.Field(value.strDissolveLaneId) &&
		io.Field(value.eDissolveChannel) &&
		io.Field(value.fDissolveSoftness) &&
		io.Field(value.eMissingLanePolicy);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_TEXTURE_ADDRESS_MODE>)
{
	return static_cast<uint8_t>(EFFECT_TEXTURE_ADDRESS_MODE::END);
}

static constexpr uint8_t Last_Enum(std::type_identity<EFFECT_TEXTURE_COLOR_SPACE>)
{
	return static_cast<uint8_t>(EFFECT_TEXTURE_COLOR_SPACE::END);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_TIMING_DESC>)
{
	return io.Field(value.fStartDelaySeconds) &&
		io.Field(value.fLifeTimeSeconds) &&
		io.Field(value.fTransformMotionDurationSeconds) &&
		io.Field(value.fAfterImageSeconds) &&
		io.Field(value.fDissolveStartNormalized);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_TRAIL_DESC>)
{
	return io.Field(value.iMaxPoints) &&
		io.Field(value.fPointLifeTimeSeconds) &&
		io.Field(value.fSampleIntervalSeconds) &&
		io.Field(value.fMinimumDistance) &&
		io.Field(value.fStartWidth) &&
		io.Field(value.fEndWidth) &&
		io.Field(value.fTilingDistanceWorldUnits) &&
		io.Field(value.fDistanceTessellationStepWorldUnits) &&
		io.Field(value.bFaceCamera);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_TRANSFORM_DESC>)
{
	return io.Field(value.vPosition) &&
		io.Field(value.vRotationDegrees) &&
		io.Field(value.vRevolutionDegreesPerSecond) &&
		io.Field(value.vScale) &&
		io.Field(value.vVelocityPerSecond);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_TRANSFORM_INHERITANCE_DESC>)
{
	return io.Field(value.bEnabled) &&
		io.Field(value.strMasterElementId);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<EFFECT_UV_DESC>)
{
	return io.Field(value.vStart) &&
		io.Field(value.vSpeed) &&
		io.Field(value.bWave) &&
		io.Field(value.vWaveAmplitude) &&
		io.Field(value.fWaveFrequency) &&
		io.Field(value.bSequence) &&
		io.Field(value.bLoop) &&
		io.Field(value.fSequenceTerm) &&
		io.Field(value.iTileColumns) &&
		io.Field(value.iTileRows) &&
		io.Field(value.iTileIndex);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<WORLD_SEQUENCE_MATERIAL_PROFILE>)
{
	return io.Field(value.materialName) &&
		io.Field(value.sourceMaterial) &&
		io.Field(value.family) &&
		io.Field(value.parameters) &&
		io.Field(value.textures);
}

template<class Archive, class Record>
static bool Transfer_Fields(Archive& io, Record& value, std::type_identity<WORLD_SEQUENCE_MATERIAL_TEXTURE>)
{
	return io.Field(value.expressionIndex) &&
		io.Field(value.assetId) &&
		io.Field(value.srgb);
}
