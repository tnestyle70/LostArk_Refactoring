#pragma once

#include "Effect_Playback.h"
#include "Coordinate_UE3.h"
#include "Effect_Distribution.h"
#include "Effect_MaterialTemplate.h"
#include "Effect_VisualProgramCorpus.h"
#include "Profiler.h"

NS_BEGIN(Client::EffectPlaybackDetail)

inline constexpr f32_t FIXED_STEP_SECONDS = 1.f / 60.f;
inline constexpr f64_t FIXED_STEP_SECONDS_EXACT = 1.0 / 60.0;
inline constexpr f64_t FIXED_STEP_EPSILON = 1.0e-9;
// 한 프레임에 최대 1초를 따라간다. 3 FPS에서도 한 번에 20단계를 진행해 동작 시각을 맞춘다.
inline constexpr uint32_t MAX_CATCH_UP_STEPS = 60u;
inline constexpr uint32_t MAX_SOURCE_EVENTS_PER_STEP = 4096u;

inline thread_local bool g_ParticleRootCacheEnabled = true;
struct PARTICLE_ROOT_CACHE_SCOPE;
inline thread_local PARTICLE_ROOT_CACHE_SCOPE* g_ParticleRootScope = nullptr;
// Effect_Playback_Math.cpp의 Inverse_ParticleRoot에서 Profiler 값을 읽는다.
struct PARTICLE_ROOT_CACHE_SCOPE final
{
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	PARTICLE_ROOT_CACHE_SCOPE& operator=(const PARTICLE_ROOT_CACHE_SCOPE&) = delete;
	bool Previous;
	PARTICLE_ROOT_CACHE_SCOPE* PreviousScope;
	Engine::CProfiler* Profiler;
	uint64_t Requests = 0u, ReuseHits = 0u;

public:
	// 이 범위에서 사용할 파티클 루트 캐시 활성값과 현재 스코프를 설치한다.
	explicit PARTICLE_ROOT_CACHE_SCOPE(bool enabled, Engine::CProfiler* profiler)
		: Previous(g_ParticleRootCacheEnabled), PreviousScope(g_ParticleRootScope),
		  Profiler(profiler && profiler->Is_Enabled() ? profiler : nullptr)
	{
		g_ParticleRootCacheEnabled = enabled;
		g_ParticleRootScope = this;
	}
	// 캐시 요청 통계를 프로파일러에 전달한 다음 이전 루트 캐시의 활성 상태와 스코프를 복원한다.
	~PARTICLE_ROOT_CACHE_SCOPE()
	{
		// Only the two totals cross the atomic profiler boundary, once per
		// emitter job/frame rebuild. No atomic counter enters a particle loop.
		if (Profiler && Requests)
		{
			Profiler->Add_Counter(Engine::EProfilerCounter::EffectParticleRootInverseRequests, Requests);
			Profiler->Add_Counter(Engine::EProfilerCounter::EffectParticleRootInverseReuseHits, ReuseHits);
		}
		g_ParticleRootCacheEnabled = Previous;
		g_ParticleRootScope = PreviousScope;
	}
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	PARTICLE_ROOT_CACHE_SCOPE(const PARTICLE_ROOT_CACHE_SCOPE&) = delete;
};
// 동적 머티리얼 파라미터 하나를 복원할 때 함께 찾는 속성 경로다. string_view는 경로 표를 빌리므로 원본 문자열이 살아 있는 동안만 쓴다.
struct DYNAMIC_PARAMETER_PROPERTY_PATHS final
{
	string_view strSpawnTimeOnly;
	string_view strUseEmitterTime;
	string_view strValue;
	string_view strScaleVelocityByValue;
};
inline constexpr array<DYNAMIC_PARAMETER_PROPERTY_PATHS, 4u> DYNAMIC_PARAMETER_PATHS = {
	{{"dynamicparams[0].bspawntimeonly",
	  "dynamicparams[0].buseemittertime",
	  "dynamicparams[0].paramvalue",
	  "dynamicparams[0].bscalevelocitybyparamvalue"},
	 {"dynamicparams[1].bspawntimeonly",
	  "dynamicparams[1].buseemittertime",
	  "dynamicparams[1].paramvalue",
	  "dynamicparams[1].bscalevelocitybyparamvalue"},
	 {"dynamicparams[2].bspawntimeonly",
	  "dynamicparams[2].buseemittertime",
	  "dynamicparams[2].paramvalue",
	  "dynamicparams[2].bscalevelocitybyparamvalue"},
	 {"dynamicparams[3].bspawntimeonly",
	  "dynamicparams[3].buseemittertime",
	  "dynamicparams[3].paramvalue",
	  "dynamicparams[3].bscalevelocitybyparamvalue"}}};
// Effect_Particle_VectorField.cpp의 Load_VectorFieldFromDisk에서 iSizeX·iSizeY 필드에 값을 기록한다.
// Effect_Particle_VectorField.cpp의 Sample_VectorField에서 iSizeX·iSizeY 값을 읽는다.
struct SOURCE_VECTOR_FIELD final
{
	uint32_t iSizeX = 0u;
	uint32_t iSizeY = 0u;
	uint32_t iSizeZ = 0u;
	std::vector<float3_t> Samples;
};
enum class SOURCE_SPAWN_MODULE_KIND : uint8_t
{
	NONE,
	LOCATION_EMITTER,
	LIFETIME,
	LOCATION,
	LOCATION_DIRECT,
	LOCATION_ON_GROUND,
	LOCATION_BONE_SOCKET,
	LOCATION_PRIMITIVE_SPHERE,
	LOCATION_PRIMITIVE_CYLINDER,
	LOCATION_PRIMITIVE_CYLINDER_SPIN,
	LOCATION_CIRCLE_SURFACE,
	VELOCITY,
	VELOCITY_CONE,
	VELOCITY_INHERIT_PARENT,
	VECTOR_FIELD_SCALE,
	SIZE,
	SIZE_MULTIPLY_LIFE,
	SIZE_MULTIPLY_VELOCITY,
	COLOR,
	COLOR_OVER_LIFE,
	COLOR_SCALE_OVER_LIFE,
	ROTATION,
	MESH_ROTATION,
	ROTATION_RATE,
	MESH_ROTATION_RATE,
	CAMERA_OFFSET,
	SUB_UV,
	SUB_UV_MOVIE,
	COLLISION,
	PARAMETER_DYNAMIC,
	ORBIT,
};
enum class SOURCE_UPDATE_MODULE_KIND : uint8_t
{
	NONE,
	LOCATION_DIRECT,
	LOCATION_BONE_SOCKET,
	LOCAL_VECTOR_FIELD,
	ACCELERATION,
	VELOCITY_OVER_LIFETIME,
	SIZE_MULTIPLY_LIFE,
	SIZE_MULTIPLY_VELOCITY,
	SIZE_SCALE_BY_TIME,
	SIZE_SCALE,
	COLOR_OVER_LIFE,
	COLOR_SCALE_OVER_LIFE,
	MESH_ROTATION_RATE_MULTIPLY_LIFE,
	ROTATION_RATE_MULTIPLY_LIFE,
	MESH_ROTATION_RATE_OVER_LIFE,
	CAMERA_OFFSET,
	SUB_UV,
	PARAMETER_DYNAMIC,
	ORBIT,
	VORTEX,
	KILL_HEIGHT,
	KILL_LENGTH,
	ATTRACTOR_POINT,
};

// 입자와 궤적에서 공통으로 쓰는 벡터 계산과 루트 행렬 캐시를 관리한다.
matrix_t Inverse_ParticleRoot(const float4x4_t& Root);
bool_t Same_SourceAnchorWorlds(
	const unordered_map<string, float4x4_t>& Left, const unordered_map<string, float4x4_t>& Right);
bool_t Is_FiniteAffineMatrix(const float4x4_t& Matrix);
uint32_t Hash_RuntimeRandomIdentity(const Client::EFFECT_ELEMENT_DESC& Element);
f32_t Clamp01(const f32_t Value);
float3_t Lerp3(const float3_t& A, const float3_t& B, const f32_t T);
bool_t Compose_ManualParticleScaleLerpRoot(
	const Client::EFFECT_DETAIL_DESC& Detail,
	const f32_t fSpawnSampleTimeSeconds,
	const f32_t fSampleTimeSeconds,
	const float4x4_t& SpawnRootWorld,
	float4x4_t& OutRootWorld);
float4_t Lerp4(const float4_t& A, const float4_t& B, const f32_t T);
float3_t Add3(const float3_t& A, const float3_t& B);
float3_t Scale3(const float3_t& Value, const f32_t Scale);
bool_t Is_MeshParticle(const Client::EFFECT_ELEMENT_DESC& Element);
float3_t UE3_SizeToClient(const Client::EFFECT_ELEMENT_DESC& Element, const float3_t& Value);
float3_t UE3_StartSizeToClient(const Client::EFFECT_ELEMENT_DESC& Element, const float3_t& Value);
f32_t DistanceSquared(const float3_t& A, const float3_t& B);
bool_t Interpolate_BakedEdgeHistorySample(
	const Client::EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_HISTORY& History,
	const double fTimeSeconds,
	Client::EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_SAMPLE& Out);
float3_t Transform_BakedEdgeUE3Cm(const array<double, 3u>& Source, const matrix_t& WorldMatrix);
float3_t Get_Translation(const float4x4_t& Matrix);
float3_t Multiply3(const float3_t& A, const float3_t& B);
float3_t Subtract3(const float3_t& A, const float3_t& B);
float3_t Lerp3Clamped(const float3_t& A, const float3_t& B, const f32_t fRatio);
f32_t Length3(const float3_t& Value);
float3_t Normalize3(const float3_t& Value);
f32_t UE_RandomFraction(uint32_t& iSeed);
float3_t Transform_Coord(const float3_t& Value, const matrix_t& Matrix);
float3_t Transform_Normal(const float3_t& Value, const matrix_t& Matrix);

// 원본 모듈의 종류와 분포, 원본 값의 해석 규칙을 공유한다.
const Client::EFFECT_SOURCE_MODULE_DESC* Find_SourceModule(
	const Client::EFFECT_ELEMENT_DESC& Element, const char_t* pClassName);
const Client::EFFECT_DISTRIBUTION_DESC* Find_SourceDistribution(
	const Client::EFFECT_SOURCE_MODULE_DESC* pModule, const string_view PropertyPath);
const Client::EFFECT_DISTRIBUTION_DESC* Resolve_SourceDistribution(
	const Client::EFFECT_ELEMENT_DESC& Element, const char_t* pModuleClass, const char_t* pPropertyPath);
bool_t Uses_ImplicitAlphaIdentity(const Client::EFFECT_DISTRIBUTION_DESC& Distribution, const string_view PropertyPath);
bool_t Is_SourceNullCdoDistribution(
	const Client::EFFECT_DISTRIBUTION_DESC& Distribution, const uint32_t iExpectedComponentCount);
bool_t Is_Warlord17090ChainTypedScaleIdentity(
	const Client::EFFECT_ELEMENT_DESC& Element, const Client::EFFECT_SOURCE_MODULE_DESC& Module);
bool_t SourceClass_Matches(const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view BaseClass);
bool Is_SourceEmitterDirect(const Client::EFFECT_SOURCE_MODULE_DESC& Module);
SOURCE_SPAWN_MODULE_KIND Classify_SourceSpawnModule(const Client::EFFECT_SOURCE_MODULE_DESC& Module);
SOURCE_UPDATE_MODULE_KIND Classify_SourceUpdateModule(const Client::EFFECT_SOURCE_MODULE_DESC& Module);
const Client::EFFECT_ELEMENT_DESC* Find_ElementById(
	const Client::EFFECT_DOCUMENT_DESC& Document, const string_view strElementId);
const Client::EFFECT_SOURCE_LITERAL_DESC* Find_SourceLiteral(
	const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view PropertyPath);
bool_t SourceBool(
	const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view PropertyPath, const bool_t bFallback);
f32_t SourceNumber(
	const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view PropertyPath, const f32_t fFallback);
float3_t Apply_SourceSizeVelocity(
	const Client::EFFECT_ELEMENT_DESC& Element,
	const float3_t& CurrentSize,
	const float3_t& CurrentVelocity,
	const float3_t& SourceMultiplier,
	const float3_t& Mask,
	const float3_t& CapMin,
	const float3_t& CapMax);
float3_t Apply_SourceSizeVelocity(
	const Client::EFFECT_ELEMENT_DESC& Element,
	const Client::EFFECT_SOURCE_MODULE_DESC& Module,
	const float3_t& CurrentSize,
	const float3_t& CurrentVelocity,
	const float3_t& SourceMultiplier);
float3_t Apply_SourceSizeLife(
	const Client::EFFECT_ELEMENT_DESC& Element,
	const array<bool_t, 3u>& MultiplyAxis,
	const float3_t& CurrentSize,
	const float3_t& SourceMultiplier);
float3_t Apply_SourceSizeLife(
	const Client::EFFECT_ELEMENT_DESC& Element,
	const Client::EFFECT_SOURCE_MODULE_DESC& Module,
	const float3_t& CurrentSize,
	const float3_t& SourceMultiplier);
string_view SourceString(const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view PropertyPath);
bool_t SourceModule_Enabled(const Client::EFFECT_SOURCE_MODULE_DESC& Module);

// 문서에 연결된 궤적과 방출기, 입자 이벤트가 함께 실행 가능한지 확인한다.
bool_t Nearly_EqualTrailValue(const double fLeft, const double fRight);
bool_t Is_CascadeRibbonTarget(const Client::EFFECT_ELEMENT_DESC& Target);
bool_t Validate_CascadeRibbonPacket(
	const Client::EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Supplemental,
	const Client::EFFECT_ELEMENT_DESC& Target,
	string& strOutError);
bool_t Validate_AnimationTrailPacket(
	const Client::EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Supplemental,
	const Client::EFFECT_ELEMENT_DESC& Target,
	string& strOutError);
bool_t Validate_BakedEdgeLightPacket(
	const Client::EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT& Supplemental,
	const Client::EFFECT_ELEMENT_DESC& Target,
	string& strOutError);
bool_t Is_PortableAuthoredParticleCarrier(const Client::EFFECT_ELEMENT_DESC& Element);
bool_t Is_PortableAuthoredRibbonCarrier(const Client::EFFECT_ELEMENT_DESC& Element);
bool_t Is_PortableAuthoredEmitterCarrier(const Client::EFFECT_ELEMENT_DESC& Element);
bool_t Is_SourceVisualDecalParticle(
	const Client::EFFECT_ELEMENT_DESC& Element, const bool_t bSourceVisualProgramActive);
bool_t Is_ParticleSimulationElement(
	const Client::EFFECT_ELEMENT_DESC& Element, const bool_t bSourceVisualProgramActive);
bool_t Is_ManualBurstOnlyParticle(const Client::EFFECT_ELEMENT_DESC& Element, const bool_t bSourceVisualElementActive);
uint64_t Calculate_ManualBurstFirstSpawnStep(const f32_t fStartDelaySeconds);
f32_t Calculate_ManualParticleEndSeconds(const uint64_t iSpawnSimulationStep, const f32_t fLifeTimeSeconds);
uint32_t Scale_SourceCount(const Client::EFFECT_ELEMENT_DESC& Element, const uint32_t iCount);
bool_t Is_GpuVisualOccurrence(const Client::EFFECT_ELEMENT_DESC& Element);
bool_t Validate_PortableSourceEventRoutes(
	const Client::EFFECT_DOCUMENT_DESC& Document, bool_t& bOutHasEvents, string& strOutError);

// 준비 단계에서 벡터장 파일을 읽고 입자 갱신 중에는 메모리에 있는 격자만 보간한다.
shared_ptr<const SOURCE_VECTOR_FIELD> Load_VectorFieldFromDisk(const string_view AssetId);
float3_t Sample_VectorField(const SOURCE_VECTOR_FIELD& Field, const float3_t& UV, const float3_t& Tiling);

// 복원 문서의 모듈과 매개변수 계약을 검사하고 실행할 문서를 구성한다.
bool_t Validate_ReconstructedSourceModuleExecutionContract(
	const Client::EFFECT_SOURCE_MODULE_DESC& Module, string& strOutError);
bool_t Build_ReconstructedSourceRuntimeDocument(
	const Client::EFFECT_DOCUMENT_DESC& SourceDocument,
	const Client::EFFECT_RECONSTRUCTED_EXECUTION_PLAN& Plan,
	Client::EFFECT_DOCUMENT_DESC& OutDocument,
	string& strOutError);

// 파티클과 요소의 현재 상태를 렌더러에 넘길 프레임으로 모은다. 짧은 방출도 첫 표시까지 보존한다.
void Resolve_SourceSpritePresentation(
	const Client::EFFECT_ELEMENT_DESC& Element,
	Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT& eOutAlignment,
	float2_t& vOutPivot,
	bool_t& bOutAllowImageFlipping);

// 연속 Orbit 모듈은 링크 경계마다 누적한 회전과 이동을 한 번만 반영한다.
inline void Flush_Orbit(float3_t& Offset, float3_t& Rotation, float3_t& Rate, f32_t fAge, float3_t& Result)
{
	const auto Angle = Add3(Rotation, Scale3(Rate, fAge));
	Result = Add3(Result, Transform_Normal(Offset, CCoordinate_UE3::Convert_Rotation(Angle)));
	Offset = {};
	Rotation = {};
	Rate = {};
}

// Events and drawing must consume the same terminal Orbit position, including
// linked phases. A raw orbit offset has not yet had its source rotation applied.
// 호출 위치 · CEffectPlayback::Queue_ParticleEvents
// Add3에 Particle.vSourceOrbitRotationDegrees를 인자로 전달한다.
template <class ParticleType> float3_t Evaluate_SourceOrbitOffset(const ParticleType& Particle)
{
	const float3_t SourceOrbitRotation = Add3(
		Particle.vSourceOrbitRotationDegrees,
		Scale3(Particle.vSourceOrbitRotationRateDegreesPerSecond, Particle.fAgeSeconds));
	float3_t OrbitOffset =
		Transform_Normal(Particle.vOrbitOffset, CCoordinate_UE3::Convert_Rotation(SourceOrbitRotation));
	if (Particle.SourceOrbitPhases.size() > 1u)
	{
		float3_t ChainOffset{}, ChainRotation{}, ChainRate{};
		OrbitOffset = {};

		for (const auto& Phase : Particle.SourceOrbitPhases)
		{
			// 판단 1. 궤도 모듈에 연결 표시가 있으면 앞 단계의 회전과 새 오프셋의 관계를 살려 누적한다. 그리기와 이벤트가 같은 최종 입자 위치를 사용하도록 한다.
			if (Phase.bLink)
			{
				Flush_Orbit(ChainOffset, ChainRotation, ChainRate, Particle.fAgeSeconds, OrbitOffset);
			}
			ChainOffset = Add3(ChainOffset, Phase.vOffset);
			ChainRotation = Add3(ChainRotation, Phase.vRotationDegrees);
			ChainRate = Add3(ChainRate, Phase.vRotationRateDegreesPerSecond);
		}
		Flush_Orbit(ChainOffset, ChainRotation, ChainRate, Particle.fAgeSeconds, OrbitOffset);
	}
	return OrbitOffset;
}

NS_END

NS_BEGIN(Client)

// CEffectPlayback::PREPARED_RESOURCES가 SourceUpdateModules의 원소로 보관한다. 한 원소에는 MISSING_INDEX, iModuleIndex 값이 함께 들어간다.
struct CEffectPlayback::SOURCE_UPDATE_MODULE final
{
	// 대표 호출 위치 · CEffectPlayback::Apply_SourceSubUV
	// Index 값이 MISSING_INDEX와 같은 경우 nullptr를 반환한다. 그 밖에는 &Module.Distributions[Index]를 반환한다.
	const EFFECT_DISTRIBUTION_DESC* Distribution(const EFFECT_SOURCE_MODULE_DESC& Module, const size_t iSlot) const
	{
		const size_t Index = DistributionIndices[iSlot];
		return Index == MISSING_INDEX ? nullptr : &Module.Distributions[Index];
	}

	// 호출 위치 · CEffectPlayback::Stage_PrevalidatedDocumentInternal
	// 반환할 Result의 iModuleIndex에 iModule를 기록한다.
	static SOURCE_UPDATE_MODULE Prepare(const EFFECT_ELEMENT_DESC& Element, const size_t iModule);
	static constexpr size_t MISSING_INDEX = (numeric_limits<size_t>::max)();
	size_t iModuleIndex = 0u;
	EffectPlaybackDetail::SOURCE_UPDATE_MODULE_KIND eKind = EffectPlaybackDetail::SOURCE_UPDATE_MODULE_KIND::NONE;
	// Slots follow each module's source evaluation order; only indices survive staging.
	array<size_t, 4u> DistributionIndices = {MISSING_INDEX, MISSING_INDEX, MISSING_INDEX, MISSING_INDEX};
	array<bool_t, 4u> Process = {true, true, true, true};
	array<bool_t, 4u> UseEmitterTime{};
	array<bool_t, 4u> ScaleVelocityByValue{};
	array<bool_t, 3u> MultiplyAxis = {true, true, true};
	bool_t bUpdateEnabled = true;
	bool_t bWorldSpace = false;
	bool_t bAbsoluteVelocity = false;
	bool_t bEffectAcceleration = false;
	bool_t bDirectScaleIdentity = false;
	bool_t bSubUVMovie = false;
	size_t iRequiredModuleIndex = MISSING_INDEX;
	uint32_t iSubUVCount = 1u;
	f32_t fRandomImageChanges = 0.f;
	f32_t fRandomImageTime = 1.f;
	uint8_t iCameraMethod = 0u; // 0=set, 1=additive, 2=scalar, as the source suffix rule.
	f32_t fPower = 1.f;
	float3_t SizeVelocityMask{};
	float3_t SizeCapMin{};
	float3_t SizeCapMax{};
};

// CEffectPlayback::PREPARED_RESOURCES가 SourceSpawnRecipes의 키와 값 사이 대응을 보관할 때 사용하는 자료형이다.
struct CEffectPlayback::SOURCE_SPAWN_RECIPE final
{
	// Effect_Playback.cpp의 CEffectPlayback::Spawn_Particles에서 eKind 값을 읽는다.
	struct MODULE final
	{
		size_t iModuleIndex = 0u;
		EffectPlaybackDetail::SOURCE_SPAWN_MODULE_KIND eKind = EffectPlaybackDetail::SOURCE_SPAWN_MODULE_KIND::NONE;
	};

	// 호출 위치 · CEffectPlayback::Stage_PrevalidatedDocumentInternal
	// 반환할 Result의 bNullDynamicParameter에 true를 기록한다. bHasEventGenerator에는 true를 대응시킨다.
	static SOURCE_SPAWN_RECIPE Prepare(const EFFECT_ELEMENT_DESC& Element);
	std::vector<MODULE> Modules;
	bool_t bNullDynamicParameter = false;
	bool_t bHasStartSize = false;
	bool_t bHasEventGenerator = false;
};

// CEffectDocumentRenderer::PREPARED_DOCUMENT의 pPlaybackResources에서 shared_ptr로 수명을 공유한다.
struct CEffectPlayback::PREPARED_RESOURCES final
{
	string strEffectAssetId;
	string strDocumentCanonicalSha256;
	shared_ptr<const EFFECT_DOCUMENT_DESC> pImmutableDocument;
	unordered_map<string, shared_ptr<const EffectPlaybackDetail::SOURCE_VECTOR_FIELD>> VectorFields;
	unordered_map<string, std::vector<SOURCE_UPDATE_MODULE>> SourceUpdateModules;
	unordered_map<string, SOURCE_SPAWN_RECIPE> SourceSpawnRecipes;
	std::vector<size_t> SourceTransformVelocityElementIndices;
	unordered_map<string, std::vector<size_t>> SourceVectorFieldModuleIndices;
	unordered_map<string, std::vector<size_t>> SourceSpawnPerUnitModuleIndices;
	unordered_set<string> SourceDeathEventGeneratorElementIds;
	unordered_map<string, size_t> ParticleProviderElementIndices;
	std::vector<pair<size_t, size_t>> SourceDirectLocationModules;
	std::vector<pair<size_t, size_t>> SourceWorldCollisionModules;
};

// CEffectPlayback::Apply_SourceUpdateModules가 VectorFieldUpdates로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct CEffectPlayback::SOURCE_VECTOR_FIELD_UPDATE final
{
	const EFFECT_SOURCE_MODULE_DESC* pModule = nullptr;
	shared_ptr<const EffectPlaybackDetail::SOURCE_VECTOR_FIELD> pField;
	float4x4_t FieldRotation{};
	float4x4_t EmitterToField{};
	float3_t vTiling{};
	float3_t vVolumeSize{};
	f32_t fIntensity = 1.f;
	f32_t fTightness = 0.f;
	std::vector<const EFFECT_SOURCE_MODULE_DESC*> ScaleModules;
};

NS_END
