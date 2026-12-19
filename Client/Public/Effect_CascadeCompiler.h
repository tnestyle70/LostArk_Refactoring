#pragma once

#include "Client_Defines.h"
#include "EffectDataFormat.h"

NS_BEGIN(Client)

inline constexpr uint32_t EFFECT_CASCADE_INSPECTION_COMPILER_REVISION = 3u;

enum class EFFECT_CASCADE_OPCODE : uint8_t
{
	ACCELERATION,
	CAMERA_OFFSET,
	COLOR,
	COLOR_OVER_LIFE,
	COLOR_SCALE_OVER_LIFE,
	LIFETIME,
	LOCATION,
	LOCATION_DIRECT,
	LOCATION_ON_GROUND,
	LOCATION_PRIMITIVE_CYLINDER,
	LOCATION_PRIMITIVE_CYLINDER_SPIN,
	LOCATION_PRIMITIVE_SPHERE,
	MESH_ROTATION,
	MESH_ROTATION_RATE,
	MESH_ROTATION_RATE_MULTIPLY_LIFE,
	MESH_ROTATION_RATE_OVER_LIFE,
	ORIENTATION_AXIS_LOCK,
	PARAMETER_DYNAMIC,
	REQUIRED,
	ROTATION,
	ROTATION_RATE,
	SIZE,
	SIZE_MULTIPLY_LIFE,
	SPAWN,
	SPAWN_PER_UNIT,
	SUBUV,
	TYPE_DATA_DECAL,
	TYPE_DATA_LIGHT,
	TYPE_DATA_MESH,
	TYPE_DATA_RIBBON,
	VELOCITY,
	VELOCITY_OVER_LIFE,
	UNKNOWN_EXACT_CLASS_QUARANTINE,
	END
};

enum class EFFECT_CASCADE_PROPERTY_STORAGE : uint8_t
{
	LITERAL,
	DISTRIBUTION,
	END
};

enum class EFFECT_CASCADE_MODULE_ROLE : uint8_t
{
	REQUIRED,
	MODULE,
	SPAWN,
	TYPE_DATA,
	END
};

enum class EFFECT_CASCADE_PROPERTY_PROVENANCE : uint8_t
{
	SOURCE_TAGGED_PRIMITIVE,
	RAW_DISTRIBUTION_TO_TYPED_SOURCE_RECIPE,
	DETERMINISTIC_REFERENCE_METADATA_JOIN,
	OPAQUE_HEX_METADATA_ONLY,
	OBJECT_REFERENCE_TARGET_OR_CLASS_DEFAULT_UNRESOLVED,
	SEED_ARRAY_SOURCE_DECODED_CONSUMPTION_UNRESOLVED,
	MODULE_DEFAULT_OR_NATIVE_TAIL_UNRESOLVED,
	PINNED_SOURCE_RECORD_PHYSICAL_ABSENT,
	RECORD_DECODED_PACKAGE_IDENTITY_UNPINNED,
	SOURCE_EXACT_PHYSICAL_PACKAGE,
	END
};

enum class EFFECT_CASCADE_LOD_SELECTION_POLICY : uint8_t
{
	FIRST_LOD_ONLY,
	END
};

enum class EFFECT_CASCADE_LOD_FIELD_PROVENANCE : uint8_t
{
	UNRESOLVED_CLASS_DEFAULT,
	END
};

enum class EFFECT_CASCADE_HANDLER_RESULT : uint8_t
{
	STRUCTURE_CONSUMED_EXECUTION_BLOCKED,
	END
};

enum class EFFECT_CASCADE_BLOCKER_REQUIREMENT : uint8_t
{
	BLOCKERS_PROHIBITED,
	MODULE_BLOCKERS_REQUIRED,
	PROPERTY_BLOCKERS_REQUIRED,
	END
};

enum class EFFECT_CASCADE_CLASS_CLASSIFICATION : uint8_t
{
	SUPPORTED_RECEIPT_OPCODE_SCHEMA,
	KNOWN_LEGACY_MIGRATION_GAP,
	UNKNOWN_REJECTED,
	END
};

enum class EFFECT_CASCADE_CLASS_LINEAGE_STATUS : uint8_t
{
	RECEIPT_NORMALIZED_ONLY,
	EXACT_SOURCE_CLASS,
	EXACT_CLASS_HANDLER_QUARANTINED,
	EXPLICIT_ALIAS_EXECUTION_UNAPPROVED,
	END
};

enum class EFFECT_CASCADE_EXTERNAL_SOURCE_IDENTITY_KIND : uint8_t
{
	SOURCE_RECEIPT_SHA256,
	CANDIDATE_SHA256,
	END
};

enum class EFFECT_CASCADE_EXTERNAL_IDENTITY_STATUS : uint8_t
{
	SELF_CONSISTENT_UNAUTHENTICATED,
	END
};

enum class EFFECT_CASCADE_PROPERTY_HANDLER_RESULT : uint8_t
{
	SCHEMA_FIELD_CONSUMED_EXECUTION_BLOCKED,
	QUARANTINED_FIELD_PRESERVED_EXECUTION_BLOCKED,
	END
};

// Effect_CascadeCompiler.cpp의 Build_EmitterIdentity에서 iStableReference·strCanonicalId 필드에 값을 기록한다.
// Effect_CascadeCompiler.cpp의 Build_EmitterIdentity에서 iStableReference·strSourceSystemId 값을 읽는다.
struct EFFECT_CASCADE_EMITTER_IDENTITY final
{
	string strSourceSystemId;
	string strSourceOccurrenceId;
	string strElementId;
	string strCanonicalId;
	uint64_t iStableReference = 0u;
};

// Effect_CascadeCompiler.cpp의 Build_ModuleReference에서 iOrder·iSourceReferenceIndex 필드에 값을 기록한다.
// Effect_CascadeCompiler.cpp의 Build_ModuleReference에서 iStableReference 값을 읽는다.
struct EFFECT_CASCADE_MODULE_REFERENCE final
{
	uint32_t iOrder = 0u;
	uint32_t iSourceReferenceIndex = 0u;
	EFFECT_CASCADE_MODULE_ROLE eRole = EFFECT_CASCADE_MODULE_ROLE::END;
	string strReceiptRole;
	string strSourceObjectId;
	string strSourceRecordSha256;
	string strModuleStableId;
	string strCanonicalId;
	uint64_t iStableReference = 0u;
};

// Effect_CascadeCompiler.cpp의 Build_PropertyKey에서 iStableReference·iStableSemantic 필드에 값을 기록한다.
// Effect_CascadeCompiler.cpp의 Build_PropertyKey에서 iStableReference·iStableSemantic 값을 읽는다.
struct EFFECT_CASCADE_PROPERTY_KEY final
{
	string strCanonicalPath;
	string strCanonicalReferenceId;
	uint64_t iStableSemantic = 0u;
	uint64_t iStableReference = 0u;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 Blockers·eCoverageStatus 필드에 값을 기록한다.
// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 Blockers·Property 값을 읽는다.
struct EFFECT_CASCADE_PROPERTY_EVIDENCE final
{
	EFFECT_CASCADE_PROPERTY_KEY Property;
	EFFECT_CASCADE_PROPERTY_STORAGE eStorage = EFFECT_CASCADE_PROPERTY_STORAGE::END;
	EFFECT_SOURCE_COVERAGE_STATUS eCoverageStatus = EFFECT_SOURCE_COVERAGE_STATUS::END;
	EFFECT_CASCADE_PROPERTY_PROVENANCE eProvenance = EFFECT_CASCADE_PROPERTY_PROVENANCE::END;
	EFFECT_CASCADE_BLOCKER_REQUIREMENT eBlockerRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::END;
	string strReceiptProvenanceToken;
	vector<string> Blockers;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 Blockers·Property 필드에 값을 기록한다.
struct EFFECT_CASCADE_DISTRIBUTION_EVIDENCE final
{
	EFFECT_CASCADE_PROPERTY_KEY Property;
	EFFECT_SOURCE_COVERAGE_STATUS eCoverageStatus = EFFECT_SOURCE_COVERAGE_STATUS::END;
	EFFECT_CASCADE_PROPERTY_PROVENANCE eProvenance = EFFECT_CASCADE_PROPERTY_PROVENANCE::END;
	bool_t bRawPayloadRead = false;
	bool_t bExecutionAllowed = false;
	vector<string> Blockers;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 Property·bRequired 필드에 값을 기록한다.
struct EFFECT_CASCADE_PROPERTY_HANDLER_RECEIPT final
{
	EFFECT_CASCADE_PROPERTY_KEY Property;
	EFFECT_CASCADE_PROPERTY_STORAGE eStorage = EFFECT_CASCADE_PROPERTY_STORAGE::END;
	EFFECT_CASCADE_PROPERTY_HANDLER_RESULT eResult = EFFECT_CASCADE_PROPERTY_HANDLER_RESULT::END;
	string strHandlerFieldId;
	bool_t bRequired = false;
};

// Effect_CascadeCompiler.cpp의 Is_ExpectedSourceIdentity에서 eKind 값을 읽는다.
struct EFFECT_CASCADE_EXPECTED_SOURCE_IDENTITY final
{
	EFFECT_CASCADE_EXTERNAL_SOURCE_IDENTITY_KIND eKind = EFFECT_CASCADE_EXTERNAL_SOURCE_IDENTITY_KIND::END;
	string strExpectedCanonicalDocumentIdentity;
	string strExpectedExternalIdentityToken;
};

// Effect_CascadeCompiler.cpp의 Validate_ClassLineage에서 bExactClassLineagePreserved·eClassLineageStatus 필드에 값을 기록한다.
struct EFFECT_CASCADE_HANDLER_RECEIPT final
{
	EFFECT_CASCADE_HANDLER_RESULT eResult = EFFECT_CASCADE_HANDLER_RESULT::END;
	EFFECT_SOURCE_COVERAGE_STATUS eModuleCoverageStatus = EFFECT_SOURCE_COVERAGE_STATUS::END;
	EFFECT_CASCADE_BLOCKER_REQUIREMENT eAggregateBlockerRequirement = EFFECT_CASCADE_BLOCKER_REQUIREMENT::END;
	string strReceiptNormalizedClass;
	string strExactSourceClass;
	string strAliasId;
	EFFECT_CASCADE_CLASS_LINEAGE_STATUS eClassLineageStatus = EFFECT_CASCADE_CLASS_LINEAGE_STATUS::END;
	string strOpcodeSchemaId;
	bool_t bExactClassLineagePreserved = false;
	bool_t bPayloadAccessAllowed = false;
	vector<EFFECT_CASCADE_PROPERTY_HANDLER_RECEIPT> PropertyConsumption;
	vector<string> RequiredPropertyReferenceIds;
	vector<string> ConsumedPropertyReferenceIds;
	vector<string> Blockers;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 eOpcode 필드에 값을 기록한다.
struct EFFECT_CASCADE_INSPECTION_OPCODE final
{
	EFFECT_CASCADE_OPCODE eOpcode = EFFECT_CASCADE_OPCODE::END;
	EFFECT_CASCADE_MODULE_REFERENCE Reference;
	vector<EFFECT_CASCADE_PROPERTY_EVIDENCE> Properties;
	vector<uint32_t> DistributionEvidenceIndices;
	EFFECT_CASCADE_HANDLER_RECEIPT HandlerReceipt;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 bExecutionFidelityProven·bIdentityPreserved 필드에 값을 기록한다.
struct EFFECT_CASCADE_SELECTED_LOD_EVIDENCE final
{
	uint32_t iArrayIndex = 0u;
	EFFECT_CASCADE_LOD_SELECTION_POLICY ePolicy = EFFECT_CASCADE_LOD_SELECTION_POLICY::END;
	string strEmitterPath;
	string strEmitterNodeId;
	string strSelectedLodPath;
	string strSelectedLodNodeId;
	string strCanonicalLineageId;
	uint64_t iStableReference = 0u;
	EFFECT_CASCADE_LOD_FIELD_PROVENANCE eLevelProvenance = EFFECT_CASCADE_LOD_FIELD_PROVENANCE::END;
	EFFECT_CASCADE_LOD_FIELD_PROVENANCE eEnabledProvenance = EFFECT_CASCADE_LOD_FIELD_PROVENANCE::END;
	bool_t bIdentityPreserved = false;
	bool_t bExecutionFidelityProven = false;
	vector<string> Blockers;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 eSourceSpace·eType 필드에 값을 기록한다.
// Effect_CascadeCompiler.cpp의 Is_SourceRendererIdentity에서 eType 값을 읽는다.
struct EFFECT_CASCADE_RENDERER_EVIDENCE final
{
	EFFECT_RENDERER_TYPE eType = EFFECT_RENDERER_TYPE::END;
	EFFECT_SOURCE_SPACE eSourceSpace = EFFECT_SOURCE_SPACE::END;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 ChannelConsumptionBlockers·fGeometryPreScale 필드에 값을 기록한다.
struct EFFECT_CASCADE_GEOMETRY_EVIDENCE final
{
	string strAssetId;
	string strReceiptFileSha256;
	string strReceiptSelfSha256;
	f32_t fGeometryPreScale = 1.f;
	string strScaleSemantics;
	string strSourceStatus;
	bool_t bPayloadIntegrityValid = false;
	bool_t bRuntimeConsumerReady = false;
	vector<string> EvidenceFlags;
	vector<string> ChannelConsumptionBlockers;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 Geometry·bSourceExecutionAdmission 필드에 값을 기록한다.
// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 Identity 값을 읽는다.
struct EFFECT_CASCADE_INSPECTION_EMITTER final
{
	EFFECT_CASCADE_EMITTER_IDENTITY Identity;
	EFFECT_ELEMENT_KIND eElementKind = EFFECT_ELEMENT_KIND::END;
	EFFECT_CASCADE_SELECTED_LOD_EVIDENCE SelectedLOD;
	EFFECT_CASCADE_RENDERER_EVIDENCE Renderer;
	vector<EFFECT_CASCADE_INSPECTION_OPCODE> OrderedOpcodes;
	vector<EFFECT_CASCADE_DISTRIBUTION_EVIDENCE> Distributions;
	optional<EFFECT_CASCADE_GEOMETRY_EVIDENCE> Geometry;
	bool_t bSourceRecipeEnabled = false;
	bool_t bSourceExecutionAdmission = false;
	vector<string> Blockers;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 iStableSemantic·strSourceSystemId 필드에 값을 기록한다.
// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Matches_InputIdentity에서 Emitters 값을 읽는다.
struct EFFECT_CASCADE_INSPECTION_SYSTEM final
{
	string strSourceSystemId;
	uint64_t iStableSemantic = 0u;
	vector<EFFECT_CASCADE_INSPECTION_EMITTER> Emitters;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Classify_ReceiptClass에서 eClassification·strOpcodeSchemaId 필드에 값을 기록한다.
struct EFFECT_CASCADE_CLASS_REPORT final
{
	string strReceiptClassKey;
	EFFECT_CASCADE_CLASS_CLASSIFICATION eClassification = EFFECT_CASCADE_CLASS_CLASSIFICATION::END;
	string strOpcodeSchemaId;
	string strReasonCode;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 iBlockerCount·iDeclaredSourceElementCount 필드에 값을 기록한다.
struct EFFECT_CASCADE_CONSUMPTION_RECEIPT final
{
	uint32_t iSystemCount = 0u;
	uint32_t iDeclaredSourceElementCount = 0u;
	uint32_t iDisabledSourceRecipeCount = 0u;
	uint32_t iEmitterCount = 0u;
	uint32_t iOrderedOpcodeCount = 0u;
	uint32_t iDistributionEvidenceCount = 0u;
	uint32_t iRequiredPropertyCount = 0u;
	uint32_t iConsumedPropertyCount = 0u;
	uint32_t iUnknownClassCount = 0u;
	uint32_t iQuarantinedExactClassCount = 0u;
	uint32_t iUnconsumedRequiredPropertyCount = 0u;
	uint32_t iHandlerPropertyReceiptCount = 0u;
	uint32_t iRawPayloadReadCount = 0u;
	uint32_t iExecutableOpcodeCount = 0u;
	uint32_t iBlockerCount = 0u;
	array<uint32_t, static_cast<size_t>(EFFECT_RENDERER_TYPE::END)> RendererCounts{};
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection에서 bExecutable·bExternalIdentityAuthenticated 필드에 값을 기록한다.
// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Matches_InputIdentity에서 Systems·strInspectionHash 값을 읽는다.
struct EFFECT_CASCADE_INSPECTION_IR final
{
	uint32_t iCompilerRevision = EFFECT_CASCADE_INSPECTION_COMPILER_REVISION;
	string strEffectAssetId;
	string strCanonicalDocumentIdentity;
	EFFECT_CASCADE_EXTERNAL_SOURCE_IDENTITY_KIND eExternalIdentityKind =
		EFFECT_CASCADE_EXTERNAL_SOURCE_IDENTITY_KIND::END;
	EFFECT_CASCADE_EXTERNAL_IDENTITY_STATUS eExternalIdentityStatus = EFFECT_CASCADE_EXTERNAL_IDENTITY_STATUS::END;
	string strExpectedExternalIdentityToken;
	bool_t bExternalIdentityAuthenticated = false;
	string strInspectionHash;
	vector<EFFECT_CASCADE_INSPECTION_SYSTEM> Systems;
	EFFECT_CASCADE_CONSUMPTION_RECEIPT Consumption;
	vector<string> Blockers;
	bool_t bExecutable = false;
	bool_t bProductAdmission = false;
};

// Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Get_Probe에서 iCompileAttemptCount·iCompileFailureCount 필드에 값을 기록한다.
struct EFFECT_CASCADE_INSPECTION_COMPILER_PROBE final
{
	uint64_t iCompileAttemptCount = 0u;
	uint64_t iCompileSuccessCount = 0u;
	uint64_t iCompileFailureCount = 0u;
};

class CEffectCascadeCompiler final
{
public:
	static bool_t Compile_SourceInspection(
		const EFFECT_DOCUMENT_DESC& Document,
		const EFFECT_CASCADE_EXPECTED_SOURCE_IDENTITY& ExpectedIdentity,
		shared_ptr<const EFFECT_CASCADE_INSPECTION_IR>& OutInspection,
		string& strOutError);
	// 호출 위치 · Effect_CascadeCompiler.cpp의 CEffectCascadeCompiler::Compile_SourceInspection (반환값을 CanonicalDocumentIdentity에 저장)
	static string Build_CanonicalDocumentIdentity(const EFFECT_DOCUMENT_DESC& Document);
	static bool_t Matches_InputIdentity(
		const EFFECT_CASCADE_INSPECTION_IR& Inspection,
		const EFFECT_CASCADE_EXPECTED_SOURCE_IDENTITY& ExpectedIdentity);
	static EFFECT_CASCADE_CLASS_REPORT Classify_ReceiptClass(string_view ReceiptClassKey);
	static EFFECT_CASCADE_INSPECTION_COMPILER_PROBE Get_Probe();
};

NS_END
