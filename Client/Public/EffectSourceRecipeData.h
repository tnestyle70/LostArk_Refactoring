#pragma once

#include "EffectElementTransformData.h"
#include "Engine_Defines.h"
#include "Effect_Distribution.h"

NS_BEGIN(Client)

enum class EFFECT_SOURCE_LITERAL_KIND : uint8_t
{
	BOOLEAN,
	NUMBER,
	STRING,
	END
};

enum class EFFECT_SOURCE_COVERAGE_STATUS : uint8_t
{
	SOURCE_DECODED,
	DETERMINISTIC_CONVERSION,
	METADATA_ONLY,
	UNRESOLVED,
	END
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 참조하는 자료형이다.
struct EFFECT_SOURCE_PROPERTY_COVERAGE_DESC final
{
	string strPropertyPath;
	string strStorage;
	string strProvenance;
	EFFECT_SOURCE_COVERAGE_STATUS eStatus = EFFECT_SOURCE_COVERAGE_STATUS::END;
	vector<string> Blockers;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 지역 선언에 쓰고, Validate_ClassLineage에서 매개변수로 받는다.
struct EFFECT_SOURCE_MODULE_COVERAGE_DESC final
{
	string strModuleStableId;
	string strExactSourceClass;
	string strAliasId;
	string strNormalizedClass;
	EFFECT_SOURCE_COVERAGE_STATUS eStatus = EFFECT_SOURCE_COVERAGE_STATUS::END;
	vector<string> Blockers;
	vector<EFFECT_SOURCE_PROPERTY_COVERAGE_DESC> Properties;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 지역 선언에 쓰고, Build_ModuleReference에서 매개변수로 받는다.
struct EFFECT_SOURCE_MODULE_REFERENCE_DESC final
{
	uint32_t iOrder = 0u;
	uint32_t iSourceReferenceIndex = 0u;
	string strRole;
	string strSourceObjectId;
	string strSourceRecordSha256;
};

// EFFECT_SOURCE_COMPILER_EVIDENCE_DESC가 ParameterOverrides의 원소로 보관한다. 한 원소에는 iSourceIndex, strName 값이 함께 들어간다.
struct EFFECT_SOURCE_PARAMETER_OVERRIDE_DESC final
{
	uint32_t iSourceIndex = 0u;
	string strName;
	uint32_t iSourceTypeCode = 0u;
	uint32_t iSourceRecordByteOffset = 0u;
	string strType;
	f64_t fScalarValue = 0.0;
	float3_t vVectorValue = {0.f, 0.f, 0.f};
	uint32_t iSourceValueByteOffset = 0u;
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰는 형식이다.
struct EFFECT_SOURCE_COMPILER_EVIDENCE_DESC final
{
	string strArtifactFileSha256;
	string strArtifactSelfSha256;
	string strEvidenceId;
	string strSourceEvidenceStatus;
	string strSourceCueId;
	string strSourceOccurrenceId;
	string strSourceSystemId;
	string strSourceEmitterPath;
	string strSourceEmitterNodeId;
	string strLodSelectionPolicy;
	string strSelectedLodPath;
	string strSelectedLodNodeId;
	uint32_t iSelectedLodArrayIndex = 0u;
	string strSelectedLodLevelProvenance;
	string strSelectedLodEnabledProvenance;
	uint32_t iNonSelectedLodCount = 0u;
	vector<EFFECT_SOURCE_MODULE_REFERENCE_DESC> ModuleReferenceOrder;
	float3_t vCueSourcePositionUeUnits = {0.f, 0.f, 0.f};
	EFFECT_TRANSFORM_DESC CueLocalTransform;
	vector<EFFECT_SOURCE_PARAMETER_OVERRIDE_DESC> ParameterOverrides;
	vector<string> CompositionOrder;
	string strLocalReferenceClosureFileSha256;
	string strLocalReferenceClosureSelfSha256;
	string strGeometryParityFileSha256;
	string strGeometryParitySelfSha256;
};

// EFFECT_CASCADE_RECIPE_DESC가 MaterialAdmission 멤버로 함께 보관하는 상태다. strStatus, SourceMaterialPaths 값은 이 멤버에 속한다.
struct EFFECT_SOURCE_MATERIAL_ADMISSION_DESC final
{
	string strStatus;
	vector<string> SourceMaterialPaths;
	string strMaterialRecipeId;
	string strRenderStateRecipeId;
	vector<string> Blockers;
};

// Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate에서 지역 선언에 쓰는 형식이다.
struct EFFECT_SOURCE_GEOMETRY_BINDING_DESC final
{
	bool_t bEnabled = false;
	string strAssetId;
	string strReceiptFileSha256;
	string strReceiptSelfSha256;
	f32_t fCarrierGeometryPreScale = 1.f;
	string strParticleScaleSemantics;
	string strStatus;
	vector<string> Blockers;
};

// Effect_Playback.cpp의 SourceBool에서 지역 선언에 쓰고, Effect_MaterialTemplate.h의 Has_EffectFlowRibbon01TrailContract에서 매개변수로 받는다.
struct EFFECT_SOURCE_LITERAL_DESC final
{
	string strPropertyPath;
	EFFECT_SOURCE_LITERAL_KIND eKind = EFFECT_SOURCE_LITERAL_KIND::END;
	bool_t bBoolean = false;
	f64_t fNumber = 0.0;
	string strString;
};

enum class EFFECT_SOURCE_TYPED_FIELD_KIND : uint8_t
{
	BOOLEAN,
	NUMBER,
	STRING,
	VECTOR,
	END
};

// EFFECT_SOURCE_LOCAL_REFERENCE_BINDING_DESC가 ExactPayload의 원소로 보관한다. 한 원소에는 strPropertyPath, eKind 값이 함께 들어간다.
struct EFFECT_SOURCE_TYPED_FIELD_DESC final
{
	string strPropertyPath;
	EFFECT_SOURCE_TYPED_FIELD_KIND eKind = EFFECT_SOURCE_TYPED_FIELD_KIND::END;
	bool_t bBoolean = false;
	f64_t fNumber = 0.0;
	string strString;
	float4_t vVector = {0.f, 0.f, 0.f, 0.f};
};

// EFFECT_CASCADE_RECIPE_DESC가 LocalReferenceBindings의 원소로 보관한다. 한 원소에는 strReferenceKind, strReferenceId 값이 함께 들어간다.
struct EFFECT_SOURCE_LOCAL_REFERENCE_BINDING_DESC final
{
	string strReferenceKind;
	string strReferenceId;
	string strDefinitionId;
	string strOccurrenceId;
	string strModuleStableId;
	string strPropertyPath;
	string strProvenance;
	vector<EFFECT_SOURCE_TYPED_FIELD_DESC> ExactPayload;
	vector<EFFECT_SOURCE_TYPED_FIELD_DESC> CurrentDefaultEvidence;
	EFFECT_SOURCE_ADMISSION_DESC ExecutionAdmission;
};

// Effect_Playback.cpp의 CEffectPlayback::Step에서 지역 선언에 쓰고, SourceBool에서 매개변수로 받는다.
struct EFFECT_SOURCE_MODULE_DESC final
{
	string strStableId;
	string strClassName;
	string strObjectPath;
	vector<EFFECT_SOURCE_LITERAL_DESC> Literals;
	vector<EFFECT_DISTRIBUTION_DESC> Distributions;
};

// Effect_Playback.cpp의 CEffectPlayback::Step에서 지역 선언에 쓰는 형식이다.
struct EFFECT_PARTICLE_BURST_DESC final
{
	f32_t fTimeSeconds = 0.f;
	uint32_t iCountMinimum = 0u;
	uint32_t iCountMaximum = 0u;
};

// Effect_Playback.cpp의 CEffectPlayback::Step에서 지역 선언에 쓰고, Effect_DocumentRenderer_MaterialHelpers.cpp의 EffectDocumentRendererDetail::Same_TypedDynamicParameterResourceSignature에서 매개변수로 받는다.
struct EFFECT_CASCADE_RECIPE_DESC final
{
	bool_t bEnabled = false;
	// Native ERM_None emitters still own live particles used by sibling emitters.
	bool_t bSimulationOnly = false;
	string strParticleSystemOccurrenceId;
	string strEmitterName;
	/* Explicit authoring ownership of portable module values. The source
	   simulator and material contract remain active; native evidence stays read-only. */
	bool_t bAuthoredModuleOverrides = false;
	string strRendererShape;
	string strSourceContractProfileId;
	string strSourceContractSha256;
	string strSourceGraphSha256;
	string strSourceClosureSha256;
	string strSourceMaterialClosureSha256;
	uint32_t iSourcePeakActiveParticles = 0u;
	f32_t fEmitterDelaySeconds = 0.f;
	f32_t fEmitterDurationSeconds = 0.f;
	uint32_t iEmitterLoopCount = 1u;
	vector<EFFECT_PARTICLE_BURST_DESC> Bursts;
	vector<EFFECT_SOURCE_MODULE_DESC> Modules;
	vector<EFFECT_SOURCE_LOCAL_REFERENCE_BINDING_DESC> LocalReferenceBindings;
	vector<EFFECT_SOURCE_MODULE_COVERAGE_DESC> ModuleCoverage;
	EFFECT_SOURCE_COMPILER_EVIDENCE_DESC CompilerEvidence;
	EFFECT_SOURCE_ADMISSION_DESC CompiledExecutionAdmission;
	EFFECT_SOURCE_MATERIAL_ADMISSION_DESC MaterialAdmission;
	EFFECT_SOURCE_GEOMETRY_BINDING_DESC GeometryBinding;
};

NS_END
