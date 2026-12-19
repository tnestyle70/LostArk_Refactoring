#pragma once

#include "Client_Defines.h"
#include "Loading_EffectCatalog.h"

NS_BEGIN(Client)

inline constexpr uint32_t EFFECT_RECONSTRUCTED_EXECUTION_PLAN_VERSION = 1u;
inline constexpr uint32_t EFFECT_RECONSTRUCTED_OCCURRENCE_RNG_VERSION = 1u;
inline constexpr uint32_t EFFECT_RECONSTRUCTED_FIXED_STEP_HZ = 60u;
inline constexpr uint32_t EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_VERSION = 1u;
inline constexpr string_view EFFECT_RECONSTRUCTED_SELECTED_OCCURRENCE_RNG_CONTRACT =
	"artist-f.selected-occurrence-xorshift32.v1";

enum class EFFECT_RECONSTRUCTED_VISUAL_SCOPE : uint8_t
{
	/* Product-style Complete output is fail-closed.  Artist 31470 currently has
	   no occurrence whose source fidelity and human review are both sealed. */
	ADMITTED_ONLY,
	/* Explicit V3 test of the shortest defensible main carrier stack.  These
	   rows are conditional review candidates, never restoration claims. */
	V3_MAIN_REVIEW,
	/* V4 keeps the same three-row admission surface while replacing only the
	   Artist-F material-composition revision.  The alias deliberately prevents
	   a new Product or occurrence scope from being inferred. */
	V4_ARTIST_F_MAIN_REVIEW = V3_MAIN_REVIEW,
	/* All occurrence families with enough typed or versioned evidence to merit
	   isolated human review.  They remain excluded from Complete output. */
	CONDITIONAL_REVIEW,
	/* The requested Artist-F visual slice: every MeshParticle, SpriteParticle,
	   DecalParticle, and CascadeRibbon occurrence.  PointLight and ScreenPost
	   stay deferred, and this scope never changes Product admission. */
	CORE_RENDERERS,
	/* Keeps all source occurrences available to explicit Solo/diagnostic
	   tooling without relabelling them as restored or Product-admitted. */
	ALL_DIAGNOSTIC,
	END
};

enum class EFFECT_RECONSTRUCTED_EXECUTION_MODULE_ROLE : uint8_t
{
	REQUIRED_TIMING,
	SPAWN_TIMING,
	LIFETIME,
	LIFETIME_SEEDED,
	DEFERRED_TYPED,
};

enum class EFFECT_RECONSTRUCTED_CPU_EMITTER_PHASE : uint8_t
{
	WAITING_FOR_SCHEDULE,
	WAITING_FOR_DELAY,
	EMITTING,
	COMPLETE,
};

// COMPILED_PLAN_DATA가 Identity 멤버로 함께 보관하는 상태다. iPlanVersion, iOccurrenceRngVersion 값은 이 멤버에 속한다.
struct EFFECT_RECONSTRUCTED_EXECUTION_PLAN_IDENTITY final
{
	uint32_t iPlanVersion = 0u;
	uint32_t iOccurrenceRngVersion = 0u;
	uint32_t iFixedStepHz = 0u;
	uint64_t iCatalogRevision = 0u;
	string strEffectAssetId;
	string strProgramId;
	uint32_t iProgramVersion = 0u;
	string strProgramSha256;
	string strCandidateRawSha256;
	string strSemanticProjectionSha256;
};

// Effect_ReconstructedExecution.cpp의 Compile_Program에서 지역 선언에 쓰는 형식이다.
struct EFFECT_RECONSTRUCTED_EXECUTION_SCHEDULE final
{
	string strScheduleId;
	uint32_t iOrder = 0u;
	string strSourceCueId;
	string strSourceOccurrenceId;
	string strSourceSystemId;
	uint32_t iSourceReceiptEventIndex = 0u;
	double fGlobalTimeSeconds = 0.0;
	double fDurationSeconds = 0.0;
	vector<string> EmitterIds;
};

// Effect_ReconstructedExecution.cpp의 Compile_Program에서 지역 선언에 쓰고, Read_TableValue에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_EXECUTION_DISTRIBUTION final
{
	string strDistributionId;
	string strModuleId;
	string strPropertyId;
	uint32_t iOrder = 0u;
	EFFECT_RUNTIME_DISTRIBUTION_VARIANT eVariant = EFFECT_RUNTIME_DISTRIBUTION_VARIANT::INLINE;
	string strSourceClass;
	string strEvaluatorRegistryId;
	string strEvaluatorImplementationId;
	uint32_t iEvaluatorImplementationVersion = 0u;
	string strEvaluatorImplementationSha256;
	string strEvaluatorConsumerContract;
	bool_t bCpuTimingExecutable = false;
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
};

// Effect_ReconstructedExecution.cpp의 Compile_Program에서 지역 선언에 쓰는 형식이다.
struct EFFECT_RECONSTRUCTED_EXECUTION_SEED_POLICY final
{
	string strSeedPolicyId;
	string strModuleId;
	uint32_t iOrder = 0u;
	string strEvaluatorId;
	vector<int32_t> RandomSeeds;
	optional<string> strParameterName;
	bool_t bGetSeedFromInstance = false;
	bool_t bInstanceSeedIsIndex = false;
	bool_t bResetSeedOnEmitterLooping = false;
	bool_t bRandomlySelectSeedArray = false;
	bool_t bEmptyArrayUsesOccurrenceRandomStream = false;
};

// Effect_ReconstructedExecution.cpp의 Compile_Program에서 지역 선언에 쓰고, Find_ModuleDistribution에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_EXECUTION_MODULE final
{
	string strModuleId;
	string strEmitterId;
	uint32_t iOrder = 0u;
	string strExactSourceClass;
	EFFECT_RUNTIME_MODULE_SELECTION eSelection = EFFECT_RUNTIME_MODULE_SELECTION::SOURCE_HANDLER;
	EFFECT_RECONSTRUCTED_EXECUTION_MODULE_ROLE eRole = EFFECT_RECONSTRUCTED_EXECUTION_MODULE_ROLE::DEFERRED_TYPED;
	string strHandlerRegistryId;
	string strHandlerVariant;
	string strHandlerImplementationId;
	uint32_t iHandlerImplementationVersion = 0u;
	string strHandlerImplementationSha256;
	string strHandlerConsumerContract;
	vector<string> DistributionIds;
	optional<string> strSeedPolicyId;
};

// EFFECT_RECONSTRUCTED_EXECUTION_EMITTER가 Bursts의 원소로 보관한다. 한 원소에는 strBurstId, strSpawnModuleId 값이 함께 들어간다.
struct EFFECT_RECONSTRUCTED_EXECUTION_BURST final
{
	string strBurstId;
	string strSpawnModuleId;
	uint32_t iBurstIndex = 0u;
	double fTimeSeconds = 0.0;
	uint32_t iCountMinimum = 0u;
	uint32_t iCountMaximum = 0u;
};

// Effect_ReconstructedExecution.cpp의 Compile_Program에서 지역 선언에 쓰고, Spawn_TimingParticles에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_EXECUTION_EMITTER final
{
	string strEmitterId;
	uint32_t iOrder = 0u;
	string strScheduleId;
	string strSourceCueId;
	string strSourceOccurrenceId;
	string strSourceSystemId;
	EFFECT_RUNTIME_RENDERER_KIND eRenderer = EFFECT_RUNTIME_RENDERER_KIND::SPRITE_PARTICLE;
	bool_t bVisible = false;
	uint32_t iOperationalMaxParticles = 0u;
	uint32_t iRibbonOperationalMaxPoints = 0u;
	double fEmitterDelaySeconds = 0.0;
	double fEmitterDurationSeconds = 0.0;
	uint32_t iEmitterLoopCount = 0u;
	string strRandomPolicyId;
	uint32_t iEmitterRandomSeed = 0u;
	string strRequiredModuleId;
	string strSpawnModuleId;
	string strLifetimeModuleId;
	string strSpawnRateDistributionId;
	string strSpawnRateScaleDistributionId;
	string strLifetimeDistributionId;
	optional<string> strLifetimeSeedPolicyId;
	vector<EFFECT_RECONSTRUCTED_EXECUTION_BURST> Bursts;
	vector<string> ModuleIds;
};

// COMPILED_PLAN_DATA가 Summary 멤버로 함께 보관하는 상태다. iScheduleCount, iEmitterCount 값은 이 멤버에 속한다.
struct EFFECT_RECONSTRUCTED_EXECUTION_PLAN_SUMMARY final
{
	uint32_t iScheduleCount = 0u;
	uint32_t iEmitterCount = 0u;
	uint32_t iModuleCount = 0u;
	uint32_t iDistributionCount = 0u;
	uint32_t iBurstCount = 0u;
	uint32_t iLifetimeModuleCount = 0u;
	uint32_t iSeededLifetimeModuleCount = 0u;
	uint32_t iOperationalCapSum = 0u;
	uint32_t iOperationalCapMaximum = 0u;
	uint32_t iRibbonOperationalMaxPoints = 0u;
	array<uint32_t, 5u> DistributionVariantCounts{};
};

// COMPILED_PLAN_DATA가 SeededLifetimeAuthority 멤버로 함께 보관하는 상태다. strEmitterId, strModuleId 값은 이 멤버에 속한다.
struct EFFECT_RECONSTRUCTED_EXECUTION_SEEDED_LIFETIME_AUTHORITY final
{
	string strEmitterId;
	string strModuleId;
	string strPropertyId;
	string strDistributionId;
	string strSeedPolicyId;
	string strModuleHandlerRegistryId;
	string strPropertyHandlerRegistryId;
	string strEvaluatorRegistryId;
	string strCapabilityPolicyFamilyId;
	string strCapabilityImplementationId;
	uint32_t iCapabilityImplementationVersion = 0u;
	string strCapabilityImplementationSha256;
	string strCapabilityFamilySemanticSha256;
	string strCapabilityInputSchemaSha256;
	string strCapabilityOutputSchemaSha256;
	string strCapabilityDefaultPolicySha256;
	string strModuleRowSha256;
	string strPropertyRowSha256;
	string strDistributionRowSha256;
	string strSeedPolicyRowSha256;
	string strModuleHandlerRowSha256;
	string strPropertyHandlerRowSha256;
	string strEvaluatorRowSha256;
};

class CEffectReconstructedExecutionPlanCompiler;

class EFFECT_RECONSTRUCTED_EXECUTION_PLAN final
{
public:
	// 소유 객체의 m_Identity에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectReconstructedSelectedEvaluator::Prepare(Effect_ReconstructedExecution.cpp)
	const EFFECT_RECONSTRUCTED_EXECUTION_PLAN_IDENTITY& Get_Identity() const
	{
		return m_Identity;
	}
	// 소유 객체의 m_Summary에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 위치 · Build_ReconstructedSourceRuntimeDocument(Effect_Playback.cpp), CEffectReconstructedCpuInspector::Simulate(Effect_ReconstructedExecution.cpp).
	const EFFECT_RECONSTRUCTED_EXECUTION_PLAN_SUMMARY& Get_Summary() const
	{
		return m_Summary;
	}
	// 소유 객체의 m_SeededLifetimeAuthority에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const EFFECT_RECONSTRUCTED_EXECUTION_SEEDED_LIFETIME_AUTHORITY& Get_SeededLifetimeAuthority() const
	{
		return m_SeededLifetimeAuthority;
	}
	// 소유 객체의 m_ScheduleOrder에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Simulate_FixedSteps(Effect_ReconstructedExecution.cpp)
	const vector<string>& Get_ScheduleOrder() const
	{
		return m_ScheduleOrder;
	}
	// 소유 객체의 m_EmitterOrder에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Simulate_FixedSteps(Effect_ReconstructedExecution.cpp)
	const vector<string>& Get_EmitterOrder() const
	{
		return m_EmitterOrder;
	}
	// 소유 객체의 m_ModuleOrder에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<string>& Get_ModuleOrder() const
	{
		return m_ModuleOrder;
	}
	// 소유 객체의 m_DistributionOrder에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<string>& Get_DistributionOrder() const
	{
		return m_DistributionOrder;
	}
	// 소유 객체의 m_SeedPolicyOrder에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<string>& Get_SeedPolicyOrder() const
	{
		return m_SeedPolicyOrder;
	}
	// 소유 객체의 m_Schedules에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Simulate_FixedSteps(Effect_ReconstructedExecution.cpp)
	const map<string, EFFECT_RECONSTRUCTED_EXECUTION_SCHEDULE, std::less<>>& Get_Schedules() const
	{
		return m_Schedules;
	}
	// 소유 객체의 m_Emitters에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Build_DiagnosticSelection(Effect_ReconstructedExecution.cpp)
	const map<string, EFFECT_RECONSTRUCTED_EXECUTION_EMITTER, std::less<>>& Get_Emitters() const
	{
		return m_Emitters;
	}
	// 소유 객체의 m_Modules에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectReconstructedSourceRuntimeFactory::Build_Document(Effect_ReconstructedExecution.cpp)
	const map<string, EFFECT_RECONSTRUCTED_EXECUTION_MODULE, std::less<>>& Get_Modules() const
	{
		return m_Modules;
	}
	// 소유 객체의 m_Distributions에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Bind_ModuleDistributions(Effect_ReconstructedExecution.cpp)
	const map<string, EFFECT_RECONSTRUCTED_EXECUTION_DISTRIBUTION, std::less<>>& Get_Distributions() const
	{
		return m_Distributions;
	}
	// 소유 객체의 m_SeedPolicies에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Simulate_FixedSteps(Effect_ReconstructedExecution.cpp)
	const map<string, EFFECT_RECONSTRUCTED_EXECUTION_SEED_POLICY, std::less<>>& Get_SeedPolicies() const
	{
		return m_SeedPolicies;
	}
	// 대표 호출 위치 · Effect_ReconstructedExecution.cpp의 CEffectReconstructedSelectedEvaluator::Prepare
	// m_pPreparation의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> Get_Preparation() const
	{
		return m_pPreparation;
	}
	// 대표 호출 위치 · Effect_ReconstructedExecution.cpp의 CEffectReconstructedSelectedEvaluator::Prepare
	// m_pProgram의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Get_Program() const
	{
		return m_pProgram;
	}

private:
	friend class CEffectReconstructedExecutionPlanCompiler;
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	EFFECT_RECONSTRUCTED_EXECUTION_PLAN& operator=(const EFFECT_RECONSTRUCTED_EXECUTION_PLAN&) = delete;

private:
	EFFECT_RECONSTRUCTED_EXECUTION_PLAN_IDENTITY m_Identity;
	EFFECT_RECONSTRUCTED_EXECUTION_PLAN_SUMMARY m_Summary;
	EFFECT_RECONSTRUCTED_EXECUTION_SEEDED_LIFETIME_AUTHORITY
	m_SeededLifetimeAuthority;
	vector<string> m_ScheduleOrder;
	vector<string> m_EmitterOrder;
	vector<string> m_ModuleOrder;
	vector<string> m_DistributionOrder;
	vector<string> m_SeedPolicyOrder;
	map<string, EFFECT_RECONSTRUCTED_EXECUTION_SCHEDULE, std::less<>> m_Schedules;
	map<string, EFFECT_RECONSTRUCTED_EXECUTION_EMITTER, std::less<>> m_Emitters;
	map<string, EFFECT_RECONSTRUCTED_EXECUTION_MODULE, std::less<>> m_Modules;
	map<string, EFFECT_RECONSTRUCTED_EXECUTION_DISTRIBUTION, std::less<>> m_Distributions;
	map<string, EFFECT_RECONSTRUCTED_EXECUTION_SEED_POLICY, std::less<>> m_SeedPolicies;
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> m_pPreparation;
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> m_pProgram;

private:
	// 호출 위치 · Effect_ReconstructedExecution.cpp의 CEffectReconstructedExecutionPlanCompiler::Compile_Preparation
	// EFFECT_RECONSTRUCTED_EXECUTION_PLAN의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	EFFECT_RECONSTRUCTED_EXECUTION_PLAN() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	EFFECT_RECONSTRUCTED_EXECUTION_PLAN(const EFFECT_RECONSTRUCTED_EXECUTION_PLAN&) = delete;
};

class CEffectReconstructedExecutionPlanCompiler final
{
public:
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Stage_ReconstructedSourceRuntime
	static bool_t Compile_Preparation(
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN>& InOutPlan,
		string& strOutError);

#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
	static bool_t Compile_ProgramForTests(
		const EFFECT_RUNTIME_PROGRAM_CATALOG_IDENTITY& CatalogIdentity,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> pProgram,
		shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN>& InOutPlan,
		string& strOutError);
#endif
};

/* Builds the non-Product Artist F runtime document from the exact immutable
   Catalog preparation.  The native-v14 file is used only as the structural
   carrier; schedule, emitter, renderer and material values are rebound from
   the parsed runtime Program before the document can be staged. */
class CEffectReconstructedSourceRuntimeFactory final
{
public:
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	// StagedDocument의 값을 출력 참조 OutDocument로 옮긴다.
	static bool_t Build_Document(
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		EFFECT_DOCUMENT_DESC& OutDocument,
		string& strOutError,
		EFFECT_RECONSTRUCTED_VISUAL_SCOPE eVisualScope = EFFECT_RECONSTRUCTED_VISUAL_SCOPE::ADMITTED_ONLY);
};

// MUTABLE_EMITTER_STATE가 Public 멤버로 함께 보관하는 상태다. strEmitterId, strScheduleId 값은 이 멤버에 속한다.
struct EFFECT_RECONSTRUCTED_CPU_EMITTER_STATE final
{
	string strEmitterId;
	string strScheduleId;
	EFFECT_RECONSTRUCTED_CPU_EMITTER_PHASE ePhase = EFFECT_RECONSTRUCTED_CPU_EMITTER_PHASE::WAITING_FOR_SCHEDULE;
	uint32_t iLoopIndex = 0u;
	uint32_t iRandomState = 0u;
	uint32_t iLifetimeRandomState = 0u;
	uint64_t iNextSpawnSerial = 0u;
	uint64_t iSpawnedTotal = 0u;
	uint64_t iDroppedByCap = 0u;
	uint32_t iActiveCount = 0u;
};

// Effect_ReconstructedExecution.cpp의 Build_DiagnosticTiming에서 지역 선언에 쓰고, Evaluate_SelectedVisual에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_CPU_OCCURRENCE_PACKET final
{
	string strOccurrenceId;
	string strScheduleId;
	string strEmitterId;
	EFFECT_RUNTIME_RENDERER_KIND eRenderer = EFFECT_RUNTIME_RENDERER_KIND::SPRITE_PARTICLE;
	uint32_t iLoopIndex = 0u;
	uint64_t iSpawnSerial = 0u;
	uint64_t iSpawnStep = 0u;
	uint32_t iOccurrenceRandomValue = 0u;
	uint32_t iLifetimeRandomValue = 0u;
	double fAgeSeconds = 0.0;
	double fLifetimeSeconds = 0.0;
};

enum class EFFECT_RECONSTRUCTED_SELECTED_PACKET_KIND : uint8_t
{
	MESH,
	SPRITE,
	END
};

enum class EFFECT_RECONSTRUCTED_SPRITE_ALIGNMENT : uint8_t
{
	VELOCITY,
	END
};

enum class EFFECT_RECONSTRUCTED_SPRITE_ORIENTATION : uint8_t
{
	CAMERA_BILLBOARD_WITH_VELOCITY_ALIGNMENT,
	END
};

// Effect_ReconstructedExecution.cpp의 Find_ProgramRow의 매개변수 형식으로 쓰인다.
struct EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY final
{
	string strId;
	string strRowSha256;
};

// Effect_ReconstructedExecution.cpp의 Build_DiagnosticHandlers에서 지역 선언에 쓰고, Resolve_ModuleOpcode에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_SELECTED_HANDLER_IDENTITY final
{
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY Module;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY Handler;
	string strExactSourceClass;
	string strImplementationId;
	uint32_t iImplementationVersion = 0u;
	string strImplementationSha256;
	vector<EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY> ImplicitDefaults;
};

// Effect_ReconstructedExecution.cpp의 Build_DiagnosticCylinder에서 지역 선언에 쓰고, Validate_CylinderPolicy에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_SELECTED_CYLINDER_POLICY final
{
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY Module;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY SurfaceOnlyLiteral;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY VelocityLiteral;
	string strAbsentHeightAxisDefault;
};

// Effect_ReconstructedExecution.cpp의 Build_DiagnosticTextureLane에서 지역 선언에 쓰고, Validate_TextureLane에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_SELECTED_TEXTURE_LANE final
{
	string strShaderVariableName;
	optional<EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY> RendererTextureResource;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY MaterialInput;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY MaterialTextureBinding;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY MaterialPolicy;
	optional<EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY> SidecarRendererSlotDecision;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY SidecarTextureBinding;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY SidecarTextureResource;
	string strRuntimeAssetId;
	string strRawSha256;
};

// Effect_ReconstructedExecution.cpp의 Build_DiagnosticStateBinding에서 지역 선언에 쓰고, Validate_StateBinding에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_SELECTED_STATE_BINDING final
{
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY ProgramBinding;
	optional<EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY> ProgramPolicy;
	optional<EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY> SidecarDecision;
};

// Effect_ReconstructedExecution.cpp의 Build_DiagnosticGeometry에서 지역 선언에 쓰고, Validate_GeometryBinding에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_SELECTED_GEOMETRY_BINDING final
{
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY GeometryUse;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY GeometryCarrier;
	string strRuntimeAssetId;
	uint32_t iCandidateResourceByteSize = 0u;
	string strCandidateResourceSha256;
	string strPayloadSha256;
	string strMetadataIdentitySha256;
	string strCacheIdentitySha256;
	string strExpectedTupleSha256;
	string strApprovalGeometryRowSha256;
	string strPreparedCacheIdentitySha256;
	double fGeometryPreScale = 0.0;
	uint32_t iSubmeshCount = 0u;
	uint32_t iVertexCount = 0u;
	uint32_t iIndexCount = 0u;
};

// Effect_ReconstructedExecution.cpp의 Build_DiagnosticSpriteSink에서 지역 선언에 쓰고, Validate_SpriteSink에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_SELECTED_SPRITE_SINK final
{
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY RequiredModule;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY ScreenAlignmentProperty;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY ScreenAlignmentLiteral;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY AllowImageFlippingProperty;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY AllowImageFlippingLiteral;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY OffsetCenterEnabledProperty;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY OffsetCenterEnabledLiteral;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY OffsetCenterXProperty;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY OffsetCenterXLiteral;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY OffsetCenterYProperty;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY OffsetCenterYLiteral;
	EFFECT_RECONSTRUCTED_SPRITE_ALIGNMENT eAlignment = EFFECT_RECONSTRUCTED_SPRITE_ALIGNMENT::END;
	EFFECT_RECONSTRUCTED_SPRITE_ORIENTATION eOrientation = EFFECT_RECONSTRUCTED_SPRITE_ORIENTATION::END;
	bool_t bAllowImageFlipping = false;
	bool_t bOffsetCenter = false;
	array<double, 2u> vPivotCenter{};
	bool_t bBillboard = false;
	double fBillboardRollDegrees = 0.0;
};

// Effect_ReconstructedExecution.cpp의 Validate_MaterialConstants의 매개변수 형식으로 쓰인다.
struct EFFECT_RECONSTRUCTED_SELECTED_MATERIAL_CONSTANTS final
{
	array<double, 2u> vUvScale{};
	array<double, 4u> vPanRotationAux{};
	array<double, 4u> vColor{};
	array<double, 4u> vParams0{};
	array<double, 4u> vParams1{};
};

// EFFECT_RECONSTRUCTED_SELECTED_MATERIAL_BINDING가 Shader 멤버로 함께 보관하는 상태다. strShaderAssetId, strTechniqueName 값은 이 멤버에 속한다.
struct EFFECT_RECONSTRUCTED_SELECTED_SHADER_BINDING final
{
	string strShaderAssetId;
	string strTechniqueName;
	string strPassName;
	uint32_t iPassIndex = 0u;
	string strEvaluatorEnabledVariable;
	string strFeatureMaskVariable;
	string strUvScaleVariable;
	string strPanRotationAuxVariable;
	string strColorVariable;
	string strParams0Variable;
	string strParams1Variable;
};

// Effect_ReconstructedExecution.cpp의 Build_DiagnosticMaterial에서 지역 선언에 쓰고, Validate_MaterialBinding에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_SELECTED_MATERIAL_BINDING final
{
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY Occurrence;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY Recipe;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY Family;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY RecipeTextureDecision;
	string strEvaluatorId;
	uint32_t iEvaluatorVersion = 0u;
	string strEvaluatorSha256;
	uint32_t iFeatureMask = 0u;
	array<EFFECT_RECONSTRUCTED_SELECTED_TEXTURE_LANE, 2u> TextureLanes;
	EFFECT_RECONSTRUCTED_SELECTED_STATE_BINDING BlendState;
	EFFECT_RECONSTRUCTED_SELECTED_STATE_BINDING RasterizerState;
	EFFECT_RECONSTRUCTED_SELECTED_STATE_BINDING DepthStencilState;
	EFFECT_RECONSTRUCTED_SELECTED_MATERIAL_CONSTANTS Constants;
	EFFECT_RECONSTRUCTED_SELECTED_SHADER_BINDING Shader;
};

// Effect_ReconstructedExecution.cpp의 Build_DiagnosticSelection에서 지역 선언에 쓰고, Build_DiagnosticTiming에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_SELECTED_EMITTER_SELECTION final
{
	EFFECT_RECONSTRUCTED_SELECTED_PACKET_KIND eKind = EFFECT_RECONSTRUCTED_SELECTED_PACKET_KIND::END;
	EFFECT_RUNTIME_RENDERER_KIND eRenderer = EFFECT_RUNTIME_RENDERER_KIND::SPRITE_PARTICLE;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY Schedule;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY Emitter;
	uint32_t iEmitterOrder = 0u;
	bool_t bLocalSpace = false;
	string strSizeUnitPolicy;
	uint32_t iExpectedVisualRandomDrawCount = 0u;
	uint32_t iExpectedFinalRandomState = 0u;
	uint32_t iExpectedOccurrenceRandomValue = 0u;
	uint32_t iExpectedLifetimeRandomValue = 0u;
	double fExpectedLifetimeSeconds = 0.0;
	vector<EFFECT_RECONSTRUCTED_SELECTED_HANDLER_IDENTITY> Handlers;
	optional<EFFECT_RECONSTRUCTED_SELECTED_CYLINDER_POLICY> Cylinder;
	optional<EFFECT_RECONSTRUCTED_SELECTED_GEOMETRY_BINDING> Geometry;
	optional<EFFECT_RECONSTRUCTED_SELECTED_SPRITE_SINK> SpriteSink;
	EFFECT_RECONSTRUCTED_SELECTED_MATERIAL_BINDING Material;
};

// Effect_ReconstructedExecution.cpp의 Build_DiagnosticRequest에서 지역 선언에 쓰고, CEffectReconstructedSelectedEvaluator::Prepare에서 매개변수로 받는다.
struct EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_REQUEST final
{
	uint32_t iEvaluatorVersion = 0u;
	string strOccurrenceRngContract;
	uint32_t iOccurrenceRngVersion = 0u;
	uint64_t iRequiredFixedStepIndex = 0u;
	uint64_t iRequiredSpawnSerial = 0u;
	uint32_t iExpectedConsumedHandlerCount = 0u;
	vector<EFFECT_RECONSTRUCTED_SELECTED_EMITTER_SELECTION> Emitters;
};

// Effect_ReconstructedExecution.cpp의 Build_DiagnosticRequest의 매개변수 형식으로 쓰인다.
struct EFFECT_RECONSTRUCTED_SELECTED_DIAGNOSTIC_SELECTOR final
{
	string strScheduleId;
	string strMeshEmitterId;
	string strSpriteEmitterId;
	uint64_t iFixedStepIndex = 0u;
	uint64_t iSpawnSerial = 0u;
};

// Effect_ReconstructedExecution.cpp의 CEffectReconstructedSelectedEvaluator::Evaluate에서 지역 선언에 쓰는 형식이다.
struct EFFECT_RECONSTRUCTED_SELECTED_HANDLER_CONSUMPTION final
{
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY Module;
	EFFECT_RECONSTRUCTED_SELECTED_ROW_IDENTITY Handler;
	string strImplementationId;
	uint32_t iImplementationVersion = 0u;
	string strImplementationSha256;
};

// SELECTED_VISUAL_RESULT가 Values 멤버로 함께 보관하는 상태다. vMeshDimensionlessScaleXzy, vSpriteSignedWorldSizeXzy 값은 이 멤버에 속한다.
struct EFFECT_RECONSTRUCTED_SELECTED_PARTICLE_VALUES final
{
	optional<array<double, 3u>> vMeshDimensionlessScaleXzy;
	optional<array<double, 3u>> vSpriteSignedWorldSizeXzy;
	array<double, 3u> vLocalPosition{};
	array<double, 3u> vVelocityPerSecond{};
	array<double, 3u> vAccelerationPerSecondSquared{};
	array<double, 4u> vColor{};
	array<double, 4u> vDynamicParameter{};
	double fRotationDegrees = 0.0;
	double fRotationRateDegreesPerSecond = 0.0;
};

struct EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_PREPARED_DATA;
class CEffectReconstructedSelectedEvaluator;

class EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_PREPARATION final
{
public:
	// 호출 위치 · Effect_ReconstructedExecution.cpp의 CEffectReconstructedSelectedEvaluator::Evaluate
	// m_pPlan의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> Get_Plan() const
	{
		return m_pPlan;
	}
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedDiagnostic
	// m_pRuntimePreparation의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> Get_RuntimePreparation() const
	{
		return m_pRuntimePreparation;
	}
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedDiagnostic
	// m_pCatalogEntry의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> Get_CatalogEntry() const
	{
		return m_pCatalogEntry;
	}
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedDiagnostic
	// m_pProgram의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Get_Program() const
	{
		return m_pProgram;
	}
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedDiagnostic
	// m_pRenderResourceAuthority의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY> Get_RenderResourceAuthority() const
	{
		return m_pRenderResourceAuthority;
	}
	// 소유 객체의 m_Request에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectReconstructedSelectedEvaluator::Evaluate(Effect_ReconstructedExecution.cpp)
	const EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_REQUEST& Get_Request() const
	{
		return m_Request;
	}

private:
	friend class CEffectReconstructedSelectedEvaluator;
	shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> m_pPlan;
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> m_pRuntimePreparation;
	shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> m_pCatalogEntry;
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> m_pProgram;
	shared_ptr<const EFFECT_RECONSTRUCTED_RENDER_RESOURCE_AUTHORITY> m_pRenderResourceAuthority;
	EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_REQUEST m_Request;
	shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_PREPARED_DATA> m_pPreparedData;
};

class EFFECT_RECONSTRUCTED_SELECTED_PACKET final
{
public:
	// 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_ReconstructedDiagnostic
	// m_pPreparation의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_PREPARATION> Get_Preparation() const
	{
		return m_pPreparation;
	}
	// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Stage_ReconstructedDiagnostic (반환값을 iSelection에 저장)
	// 이 객체에 저장된 m_iSelectionIndex 값을 반환한다.
	uint32_t Get_SelectionIndex() const
	{
		return m_iSelectionIndex;
	}
	// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Stage_ReconstructedDiagnostic
	// 이 객체에 저장된 m_eKind 값을 반환한다.
	EFFECT_RECONSTRUCTED_SELECTED_PACKET_KIND Get_Kind() const
	{
		return m_eKind;
	}
	// 소유 객체의 m_Timing에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Compute_SelectedFrameProjection(Effect_ReconstructedExecution.cpp)
	const EFFECT_RECONSTRUCTED_CPU_OCCURRENCE_PACKET& Get_Timing() const
	{
		return m_Timing;
	}
	// 호출 위치 · Effect_ReconstructedExecution.cpp의 Compute_SelectedFrameProjection
	// 이 객체에 저장된 m_iFinalRandomState 값을 반환한다.
	uint32_t Get_FinalRandomState() const
	{
		return m_iFinalRandomState;
	}
	// 호출 위치 · Effect_ReconstructedExecution.cpp의 Compute_SelectedFrameProjection
	// 이 객체에 저장된 m_iRandomDrawCount 값을 반환한다.
	uint32_t Get_RandomDrawCount() const
	{
		return m_iRandomDrawCount;
	}
	// 소유 객체의 m_Values에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Compute_SelectedFrameProjection(Effect_ReconstructedExecution.cpp)
	const EFFECT_RECONSTRUCTED_SELECTED_PARTICLE_VALUES& Get_Values() const
	{
		return m_Values;
	}
	// 소유 객체의 m_ConsumedHandlers에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Compute_SelectedFrameProjection(Effect_ReconstructedExecution.cpp)
	const vector<EFFECT_RECONSTRUCTED_SELECTED_HANDLER_CONSUMPTION>& Get_ConsumedHandlers() const
	{
		return m_ConsumedHandlers;
	}
	// 소유 객체의 m_SpriteSink에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectDocumentRenderer::Render_ReconstructedDiagnostic(Effect_DocumentRenderer_Rendering.cpp)
	const optional<EFFECT_RECONSTRUCTED_SELECTED_SPRITE_SINK>& Get_SpriteSink() const
	{
		return m_SpriteSink;
	}

private:
	friend class CEffectReconstructedSelectedEvaluator;
	shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_PREPARATION> m_pPreparation;
	uint32_t m_iSelectionIndex = 0u;
	EFFECT_RECONSTRUCTED_SELECTED_PACKET_KIND m_eKind = EFFECT_RECONSTRUCTED_SELECTED_PACKET_KIND::END;
	EFFECT_RECONSTRUCTED_CPU_OCCURRENCE_PACKET m_Timing;
	uint32_t m_iFinalRandomState = 0u;
	uint32_t m_iRandomDrawCount = 0u;
	EFFECT_RECONSTRUCTED_SELECTED_PARTICLE_VALUES m_Values;
	optional<EFFECT_RECONSTRUCTED_SELECTED_SPRITE_SINK> m_SpriteSink;
	vector<EFFECT_RECONSTRUCTED_SELECTED_HANDLER_CONSUMPTION> m_ConsumedHandlers;
};

class EFFECT_RECONSTRUCTED_SELECTED_FRAME final
{
public:
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedDiagnostic (반환값을 pSelectedPreparation에 저장)
	// m_pPreparation의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_PREPARATION> Get_Preparation() const
	{
		return m_pPreparation;
	}
	// 호출 위치 · Effect_ReconstructedExecution.cpp의 Compute_SelectedFrameProjection
	// 이 객체에 저장된 m_iFixedStepIndex 값을 반환한다.
	uint64_t Get_FixedStepIndex() const
	{
		return m_iFixedStepIndex;
	}
	// 대표 호출 위치 · Effect_ReconstructedExecution.cpp의 Compute_SelectedFrameProjection
	// 이 객체에 저장된 m_fSampleTimeSeconds(초) 값을 반환한다.
	double Get_SampleTimeSeconds() const
	{
		return m_fSampleTimeSeconds;
	}
	// 소유 객체의 m_strOccurrenceRngContract에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Compute_SelectedFrameProjection(Effect_ReconstructedExecution.cpp)
	const string& Get_OccurrenceRngContract() const
	{
		return m_strOccurrenceRngContract;
	}
	// 호출 위치 · Effect_ReconstructedExecution.cpp의 Compute_SelectedFrameProjection
	// 이 객체에 저장된 m_iOccurrenceRngVersion 값을 반환한다.
	uint32_t Get_OccurrenceRngVersion() const
	{
		return m_iOccurrenceRngVersion;
	}
	// 소유 객체의 m_Packets에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Compute_SelectedFrameProjection(Effect_ReconstructedExecution.cpp)
	const vector<EFFECT_RECONSTRUCTED_SELECTED_PACKET>& Get_Packets() const
	{
		return m_Packets;
	}
	// 호출 위치 · Effect_ReconstructedExecution.cpp의 Compute_SelectedFrameProjection
	// 이 객체에 저장된 m_iConsumedHandlerCount 값을 반환한다.
	uint32_t Get_ConsumedHandlerCount() const
	{
		return m_iConsumedHandlerCount;
	}
	// 소유 객체의 m_strProjectionSha256에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_ProjectionSha256() const
	{
		return m_strProjectionSha256;
	}

private:
	friend class CEffectReconstructedSelectedEvaluator;
	shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_PREPARATION> m_pPreparation;
	uint64_t m_iFixedStepIndex = 0u;
	double m_fSampleTimeSeconds = 0.0;
	string m_strOccurrenceRngContract;
	uint32_t m_iOccurrenceRngVersion = 0u;
	uint32_t m_iConsumedHandlerCount = 0u;
	vector<EFFECT_RECONSTRUCTED_SELECTED_PACKET> m_Packets;
	string m_strProjectionSha256;
};

class CEffectReconstructedSelectedEvaluator final
{
public:
	// 호출 위치 · Effect_ReconstructedExecution.cpp의 CEffectReconstructedSelectedDiagnosticFactory::Prepare
	static bool_t Prepare(
		shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> pPlan,
		const EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_REQUEST& Request,
		shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_PREPARATION>& InOutPreparation,
		string& strOutError);
	// pPreparation의 m_pPreparedData 값을 입력으로 사용한다.
	static bool_t Evaluate(
		shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_PREPARATION> pPreparation,
		uint64_t iFixedStepIndex,
		uint64_t iSpawnSerial,
		shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_FRAME>& InOutFrame,
		string& strOutError);
};

class CEffectReconstructedSelectedDiagnosticFactory final
{
public:
	static bool_t Prepare(
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pRuntimePreparation,
		const EFFECT_RECONSTRUCTED_SELECTED_DIAGNOSTIC_SELECTOR& Selector,
		shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_EVALUATOR_PREPARATION>& InOutPreparation,
		string& strOutError);
};

class CEffectReconstructedCpuInspector;

class EFFECT_RECONSTRUCTED_CPU_INSPECTION_STATE final
{
public:
	// m_pPlan의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	// 직접 호출 위치 · Compute_StateProjection(Effect_ReconstructedExecution.cpp).
	shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> Get_Plan() const
	{
		return m_pPlan;
	}
	// 이 객체에 저장된 m_iFixedStepIndex 값을 반환한다.
	// 직접 호출 위치 · Compute_StateProjection(Effect_ReconstructedExecution.cpp).
	uint64_t Get_FixedStepIndex() const
	{
		return m_iFixedStepIndex;
	}
	// 이 객체에 저장된 m_fSampleTimeSeconds(초) 값을 반환한다.
	// 직접 호출 위치 · Compute_StateProjection(Effect_ReconstructedExecution.cpp).
	double Get_SampleTimeSeconds() const
	{
		return m_fSampleTimeSeconds;
	}
	// 소유 객체의 m_Emitters에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 위치 · Compute_StateProjection(Effect_ReconstructedExecution.cpp).
	const vector<EFFECT_RECONSTRUCTED_CPU_EMITTER_STATE>& Get_Emitters() const
	{
		return m_Emitters;
	}
	// 소유 객체의 m_strProjectionSha256에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_ProjectionSha256() const
	{
		return m_strProjectionSha256;
	}

private:
	friend class CEffectReconstructedCpuInspector;
	shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> m_pPlan;
	uint64_t m_iFixedStepIndex = 0u;
	double m_fSampleTimeSeconds = 0.0;
	vector<EFFECT_RECONSTRUCTED_CPU_EMITTER_STATE> m_Emitters;
	string m_strProjectionSha256;
};

class EFFECT_RECONSTRUCTED_CPU_INSPECTION_FRAME final
{
public:
	// m_pPlan의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	// 직접 호출 위치 · Compute_FrameProjection(Effect_ReconstructedExecution.cpp).
	shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> Get_Plan() const
	{
		return m_pPlan;
	}
	// 이 객체에 저장된 m_iFixedStepIndex 값을 반환한다.
	// 직접 호출 위치 · Compute_FrameProjection(Effect_ReconstructedExecution.cpp).
	uint64_t Get_FixedStepIndex() const
	{
		return m_iFixedStepIndex;
	}
	// 이 객체에 저장된 m_fSampleTimeSeconds(초) 값을 반환한다.
	// 직접 호출 위치 · Compute_FrameProjection(Effect_ReconstructedExecution.cpp).
	double Get_SampleTimeSeconds() const
	{
		return m_fSampleTimeSeconds;
	}
	// 소유 객체의 m_ActiveOccurrences에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 위치 · Compute_FrameProjection(Effect_ReconstructedExecution.cpp).
	const vector<EFFECT_RECONSTRUCTED_CPU_OCCURRENCE_PACKET>& Get_ActiveOccurrences() const
	{
		return m_ActiveOccurrences;
	}
	// 소유 객체의 m_strProjectionSha256에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_ProjectionSha256() const
	{
		return m_strProjectionSha256;
	}

private:
	friend class CEffectReconstructedCpuInspector;
	shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> m_pPlan;
	uint64_t m_iFixedStepIndex = 0u;
	double m_fSampleTimeSeconds = 0.0;
	vector<EFFECT_RECONSTRUCTED_CPU_OCCURRENCE_PACKET> m_ActiveOccurrences;
	string m_strProjectionSha256;
};

#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
class CEffectReconstructedCpuInspector final
{
public:
	static bool_t Simulate(
		shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> pPlan,
		double fSampleTimeSeconds,
		shared_ptr<const EFFECT_RECONSTRUCTED_CPU_INSPECTION_STATE>& InOutState,
		shared_ptr<const EFFECT_RECONSTRUCTED_CPU_INSPECTION_FRAME>& InOutFrame,
		string& strOutError);
};
#endif

NS_END
