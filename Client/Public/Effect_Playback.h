#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "EffectDataFormat.h"
#include "Effect_Frame.h"
#include "Loading_EffectCatalog.h"
#include "Effect_ReconstructedExecution.h"

NS_BEGIN(Client)

struct EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION;

// Effect_Playback.cpp의 CEffectPlayback::Seek_WithTransformHistory에서 지역 선언에 쓰고, CEffectPlayback::Collect_TransformHistorySample에서 매개변수로 받는다.
struct EFFECT_FIXED_STEP_TRANSFORM_SAMPLE final
{
	float4x4_t RootWorld{};
	unordered_map<string, float4x4_t> SourceAnchorWorlds;
	vector<EFFECT_PARAMETER_INPUT> ParticleParameters;
};

class CEffectObject;

// 고정 스텝 동안만 참조한다. 편집기의 시각과 본 이력을 읽어도 실제 애니메이션 커서는 이동하지 않는다.
class IEffectTransformSource
{
public:
	virtual ~IEffectTransformSource() = default;
	virtual bool_t Is_Available() const
	{
		return true;
	}
	virtual bool_t Sample_Transform(
		f32_t fSeconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& Sample, string& strError) const = 0;
};

// 전투·월드 실행 인스턴스는 이후 프레임까지 필요한 변환 원본을 소유한다.
// 기존 레벨에서 전달하는 함수와 월드 시퀀스의 소유 사본은 동일한 평가 경계를 사용한다.
class EFFECT_FIXED_STEP_TRANSFORM_PROVIDER final : public IEffectTransformSource
{
public:
	bool_t Is_Available() const override
	{
		return m_pSource ? m_pSource->Is_Available() : static_cast<bool_t>(m_Sample);
	}

	explicit operator bool() const
	{
		return Is_Available();
	}
	bool_t Sample_Transform(f32_t fSeconds, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& Sample, string& strError) const override
	{
		if (m_pSource)
		{
			return m_pSource->Sample_Transform(fSeconds, Sample, strError);
		}
		return m_Sample && m_Sample(fSeconds, Sample, strError);
	}

private:
	shared_ptr<const IEffectTransformSource> m_pSource;
	function<bool_t(f32_t, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE&, string&)> m_Sample;

public:
	EFFECT_FIXED_STEP_TRANSFORM_PROVIDER() = default;
	explicit EFFECT_FIXED_STEP_TRANSFORM_PROVIDER(shared_ptr<const IEffectTransformSource> pSource)
		: m_pSource{std::move(pSource)}
	{
	}
	template <typename F>
		requires std::is_invocable_r_v<bool_t, F&, f32_t, EFFECT_FIXED_STEP_TRANSFORM_SAMPLE&, string&>
	EFFECT_FIXED_STEP_TRANSFORM_PROVIDER(F&& Sample) : m_Sample{std::forward<F>(Sample)}
	{
	}
};

// Effect_Object.h의 CEffectObject::Query_ParticleRuntimeProbe의 매개변수 형식으로 쓰인다.
struct EFFECT_PARTICLE_RUNTIME_PROBE final
{
	f32_t fSampleTimeSeconds = 0.f;
	uint32_t iActiveParticleCount = 0u;
	bool_t bMeshRenderer = false;
	float4_t vFirstDynamicParameter{};
	float4_t vMinDynamicParameter{};
	float4_t vMaxDynamicParameter{};
	f32_t fFirstAlpha = 0.f;
	f32_t fMinAlpha = 0.f;
	f32_t fMaxAlpha = 0.f;
	f32_t fFirstNormalizedLife = 0.f;
	f32_t fFirstSubImageIndex = 0.f;
	float3_t vFirstWorldPosition{};
	EFFECT_SUBUV_FRAME_DESC FirstSubUV{};
};

class CEffectPlayback final
{
public:
	struct PREPARED_RESOURCES;

	// 재생 객체마다 독립적인 시계와 파티클 상태를 갖는다. 한 프레임에 한 경로만 진행한다.
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Seek
	void Reset();
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_RootWorld
	void Update(f32_t fTimeDelta, const float4x4_t& RootWorld);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Reset
	void Seek(f32_t fSampleTimeSeconds, const float4x4_t& RootWorld);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Advance_PreviewWithTransformHistory
	bool_t Update_WithTransformHistory(
		f32_t fTimeDelta, const IEffectTransformSource& TransformProvider, string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_SampleTimeWithTransformHistory
	bool_t Seek_WithTransformHistory(
		f32_t fSampleTimeSeconds, const IEffectTransformSource& TransformProvider, string& strOutError);
	// 소유 객체의 m_Frame에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectObject::Advance_PreviewWithTransformHistory(Effect_Object.cpp)
	const EFFECT_EVALUATED_FRAME& Get_Frame() const
	{
		return m_Frame;
	}

public:
	// 움직이는 소유자의 본과 파라미터를 고정 시간 간격으로 샘플링한다.
	// 대표 호출 위치 · Effect_Playback_History.cpp의 CEffectPlayback::Collect_TransformHistorySample (Inputs에 Staged.ParticleParameters 전달)
	bool_t Validate_ParticleParameters(const vector<EFFECT_PARAMETER_INPUT>& Inputs, string& strOutError) const;
	// Installs current presentation inputs without advancing or resetting particles.
	// 대표 호출 위치 · Effect_Playback_History.cpp의 CEffectPlayback::Seek_WithTransformHistory (Inputs에 Sample.ParticleParameters 전달)
	bool_t Set_CurrentParticleParameters(const vector<EFFECT_PARAMETER_INPUT>& Inputs, string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_SourceAnchorWorlds
	void Set_SourceAnchorWorlds(const unordered_map<string, float4x4_t>& SourceAnchorWorlds);
	// 대표 호출 위치 · Effect_Playback_History.cpp의 CEffectPlayback::Refresh_ModelCueAnchors
	void Set_SourceAnchorWorlds(unordered_map<string, float4x4_t>&& SourceAnchorWorlds);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Use_ExternalModelCueAnchors
	void Set_ModelCueOwner(CEffectObject* pOwner);

public:
	// 호출 위치 · Effect_Object.h의 CEffectObject::Query_ParticleRuntimeProbe
	bool_t Query_ParticleRuntimeProbe(string_view strElementId, EFFECT_PARTICLE_RUNTIME_PROBE& OutProbe) const;
	// Runtime owner-lifetime contract; authored finite previews retain their duration.
	// 호출 위치 · Effect_Object.h의 CEffectObject::Enable_OwnerSustainedSourceLoops
	bool_t Enable_OwnerSustainedSourceLoops(string& strOutError);
	// Per-instance occurrence clock; zero keeps the immutable document lifetime.
	// 호출 위치 · Effect_Object.h의 CEffectObject::Set_SourceLoopEndSeconds
	bool_t Set_SourceLoopEndSeconds(f32_t fEndSeconds, string& strOutError);
	// 호출 위치 · Effect_Object.h의 CEffectObject::Has_InfiniteSourceEmitters
	// 준비한 문서에서 재생이 허용된 원본 방출기를 확인한다. 원본 레시피가 활성 상태이고 반복 횟수가 0인 방출기가 하나라도 있으면 무한 반복으로 본다.
	bool_t Has_InfiniteSourceEmitters() const
	{
		// 판단 1. Get_StagedDocument().Elements의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
		for (const auto& element : Get_StagedDocument().Elements)
		{
			if (Is_PlaybackElementAdmitted(element) && element.SourceRecipe.bEnabled &&
				element.SourceRecipe.iEmitterLoopCount == 0u)
			{
				return true;
			}
		}
		return false;
	}
	// 호출 위치 · Effect_Object.h의 CEffectObject::Is_Finished
	bool_t Is_Finished() const;
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Seek
	// 일반 재생 길이와 원본 방출기의 반복 종료 시각 중 큰 값을 초 단위 재생 길이로 제공한다.
	f32_t Get_DurationSeconds() const
	{
		return (std::max)(m_fDurationSeconds, m_fSourceLoopEndSeconds);
	}
	// 호출 위치 · Effect_Object.h의 CEffectObject::Get_PreviewFixedStepClockSeconds
	f64_t Get_FixedStepClockSeconds() const;
	// 호출 위치 · Effect_Object.h의 CEffectObject::Get_PreviewSimulationStep
	// 이 객체에 저장된 m_iSimulationStep 값을 반환한다.
	uint64_t Get_SimulationStep() const
	{
		return m_iSimulationStep;
	}
	// 현재 m_bReconstructedSourceRuntimeActive 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_ReconstructedSourceRuntimeActive() const
	{
		return m_bReconstructedSourceRuntimeActive;
	}
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_PrevalidatedVisualProgramDocument (반환값을 bSourceVisualProgramActive에 저장)
	// 현재 m_bSourceVisualProgramActive 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_SourceVisualProgramActive() const
	{
		return m_bSourceVisualProgramActive;
	}
	// 소유 객체의 m_pSourceVisualProgramProjection에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectObject::Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(Effect_Object.cpp)
	const shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& Get_SourceVisualProgramProjection() const
	{
		return m_pSourceVisualProgramProjection;
	}
	// 소유 객체의 m_strSourceVisualProgramStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_ReconstructedSourceRuntimeStatus() const
	{
		return m_strSourceVisualProgramStatus;
	}
	// 소유 객체의 m_strSourceVisualProgramStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_SourceVisualProgramStatus() const
	{
		return m_strSourceVisualProgramStatus;
	}
	// 대표 호출 위치 · Effect_DocumentRenderer_GeometryHelpers.cpp의 EffectDocumentRendererDetail::Resolve_SubUVFrames (fFrameValue에 Particle.fSubImageIndex 전달)
	static EFFECT_SUBUV_FRAME_DESC Resolve_SourceSubUVFrame(
		uint32_t iColumns,
		uint32_t iRows,
		f32_t fFrameValue,
		bool_t bAllowFlip,
		bool_t bSquareFlip,
		f32_t fDistributionRandom,
		bool_t bLinearBlend);
	// 대표 호출 위치 · Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_Particles
	static bool_t Resolve_ParticleSpriteSubUV(
		const EFFECT_EVALUATED_PARTICLE& Particle,
		const EFFECT_SUBUV_FRAME_DESC& SourceSubUV,
		EFFECT_SUBUV_FRAME_DESC& OutSubUV);
	// 호출 위치 · Effect_DocumentRenderer_Catalog.cpp의 CEffectDocumentRenderer::Get_PrewarmProbe
	static uint64_t Get_VectorFieldDiskLoadCount();
	// m_ReconstructedRuntimeBoundary.Get_CatalogEntry에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<const EFFECT_RUNTIME_PROGRAM_CATALOG_ENTRY> Get_ReconstructedRuntimeEntry() const
	{
		return m_ReconstructedRuntimeBoundary.Get_CatalogEntry();
	}
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedDiagnostic
	// m_ReconstructedRuntimeBoundary.Get_Preparation에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> Get_ReconstructedRuntimePreparation() const
	{
		return m_ReconstructedRuntimeBoundary.Get_Preparation();
	}
	// 호출 위치 · Effect_Object.h의 CEffectObject::Get_PlaybackReconstructedRuntimeProgram
	// m_ReconstructedRuntimeBoundary.Get_Program에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Get_ReconstructedRuntimeProgram() const
	{
		return m_ReconstructedRuntimeBoundary.Get_Program();
	}
	// m_pReconstructedExecutionPlan의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> Get_ReconstructedExecutionPlan() const
	{
		return m_pReconstructedExecutionPlan;
	}

public:
	// 원본 검증과 리소스 준비가 끝난 뒤 실행할 문서를 교체한다.
	// Shared source clock/frame evaluation for effect and owned-model transforms.
	// 호출 위치 · Effect_Playback_Transform.cpp의 CEffectPlayback::Evaluate_ElementWorld (반환값을 SourceWorld에 저장)
	static float4x4_t Sample_SourceTransformTrack(const EFFECT_SOURCE_TRANSFORM_TRACK& Track, f32_t fSampleTimeSeconds);
	/* Shared strict gate used by reconstructed-plan staging and focused
	   execution-contract harnesses.  It performs no runtime mutation. */
	// Validate_ReconstructedSourceModuleExecutionContract에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Validate_ReconstructedSourceModuleExecution(
		const EFFECT_SOURCE_MODULE_DESC& Module, string& strOutError);
	/* Conservative world sphere at RootWorld translation for a stationary,
	   self-contained source loop and a rigid unit-scale camera. The caller must
	   preserve both conditions; unsupported/unsafe data returns false. */
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate (RootWorld에 Desc.WorldRoot 전달)
	static bool_t Try_GetStaticSourceLoopBounds(
		const EFFECT_DOCUMENT_DESC& Document, const float4x4_t& RootWorld, f32_t& outWorldRadius);
	// 대표 호출 위치 · Loading_EffectDocumentCodec_Validation.cpp의 CEffectDocumentCodec::Validate
	static bool_t Validate_SourceParticleProviders(const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
	// 대표 호출 위치 · Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument (OutPrepared에 Staged->pPlaybackResources 전달)
	static bool_t Prepare_DocumentResources(
		const EFFECT_DOCUMENT_DESC& Document,
		shared_ptr<const PREPARED_RESOURCES>& OutPrepared,
		string& strOutError,
		shared_ptr<const EFFECT_DOCUMENT_DESC> pImmutableDocument = nullptr,
		bool_t bRequireCanonicalIdentity = true);
	/* Validated Element timing shared by playback staging and authoring UI. */
	static f32_t Calculate_ElementEndSeconds(const EFFECT_ELEMENT_DESC& Element, bool_t bSourceVisualElementActive);
	// Copies evaluated presentation only; fixed-step state and birth roots stay unchanged.
	// Invalid affine input or a non-finite result preserves outFrame.
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_PresentationPostTransform
	// candidate의 값을 출력 참조 outFrame로 옮긴다.
	static bool_t Build_PresentationFrame(
		const EFFECT_EVALUATED_FRAME& source, const float4x4_t& postTransform, EFFECT_EVALUATED_FRAME& outFrame);
	/* owner_yaw keeps the animated bone position but replaces its imported
	   basis/scale with the actual gameplay owner's unit orientation.  This
	   shared, mutation-free calculation is used by product, Tool, and harness. */
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Build_SourceAnchorWorlds (PresentationRoot에 view.BoneRoot 전달)
	static bool_t Build_OwnerYawBoneAnchorWorld(
		const float4x4_t& RawBone,
		const float4x4_t& PresentationRoot,
		const float4x4_t& OwnerWorld,
		float4x4_t& OutWorld);
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Preview_EffectDocument
	bool_t Stage_Document(const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
	// 대표 호출 위치 · Effect_Playback_Prepare.cpp의 CEffectPlayback::Stage_Document
	// Stage_PrevalidatedDocumentInternal에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Stage_PrevalidatedDocument(
		const EFFECT_DOCUMENT_DESC& Document,
		shared_ptr<const PREPARED_RESOURCES> pPreparedResources,
		string& strOutError);
	// 대표 호출 위치 · Effect_Playback_Prepare.cpp의 CEffectPlayback::Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter
	// pPreparedResources의 pImmutableDocument·strDocumentCanonicalSha256·strEffectAssetId 값을 입력으로 사용한다.
	bool_t Stage_PrevalidatedVisualProgramDocument(
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
		shared_ptr<const PREPARED_RESOURCES> pPreparedResources,
		string& strOutError);
	// 대표 호출 위치 · Effect_Playback_Prepare.cpp의 CEffectPlayback::Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter
	bool_t Stage_ReconstructedSourceRuntime(
		const EFFECT_DOCUMENT_DESC& Document,
		shared_ptr<const PREPARED_RESOURCES> pPreparedResources,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter
	// pPreparedResources의 strDocumentCanonicalSha256·strEffectAssetId 값을 입력으로 사용한다.
	bool_t Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
		shared_ptr<const PREPARED_RESOURCES> pPreparedResources,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		string& strOutError);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedDiagnostic
	bool_t Stage_ReconstructedRuntimeProgram(
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation, string& strOutError);

private:
	struct SOURCE_VECTOR_FIELD_UPDATE;
	struct SOURCE_UPDATE_MODULE;
	struct SOURCE_SPAWN_RECIPE;
	// Effect_Particle_Spawn.cpp의 CEffectPlayback::Spawn_Particles에서 지역 선언에 쓰는 형식이다.
	struct AUTHORED_PARTICLE_SPAWN_SAMPLE final
	{
		float3_t vPosition{};
		f32_t fRingAzimuthRadians = 0.f;
		bool_t bHasRingAzimuth = false;
	};

	// CEffectPlayback::PARTICLE_STATE가 SourceOrbitPhases의 원소로 보관한다. 한 원소에는 vOffset, vRotationDegrees 값이 함께 들어간다.
	struct SOURCE_ORBIT_PHASE final
	{
		float3_t vOffset{};
		float3_t vRotationDegrees{};
		float3_t vRotationRateDegreesPerSecond{};
		bool_t bLink = false;
	};
	// CEffectPlayback::PARTICLE_STATE가 SourceColorOperations의 원소로 보관한다. 한 원소에는 pColor, pAlpha 값이 함께 들어간다.
	struct SOURCE_COLOR_OPERATION final
	{
		const EFFECT_DISTRIBUTION_DESC* pColor = nullptr;
		const EFFECT_DISTRIBUTION_DESC* pAlpha = nullptr;
		float4_t value{};
		bool_t multiply = false;
	};
	// Effect_Particle_Spawn.cpp의 CEffectPlayback::Spawn_Particles에서 지역 선언에 쓰고, CEffectPlayback::Apply_SourceSubUV에서 매개변수로 받는다.
	struct PARTICLE_STATE final
	{
		float3_t vPosition{};
		float3_t vVelocity{};
		float3_t vBaseVelocity{};
		/* LocationDirect is an update module, not a spawn-only offset.  Preserve
		   its last exact contribution so each normalized-life sample can replace
		   that contribution without erasing other Location/Velocity modules. */
		float3_t vSourceDirectLocationContribution{};
		float3_t vSourceDirectDirectionContribution{};
		float3_t vInheritedParentVelocity{};
		float3_t vVelocityScale = {1.f, 1.f, 1.f};
		/* Additive steering is kept in world metres per second.  It must never
		   absorb VelocityOverLife's transient per-step scale into vVelocity. */
		float3_t vTargetAttractorWorldVelocity{};
		float3_t vBaseSize = {1.f, 1.f, 1.f};
		float3_t vSize = {1.f, 1.f, 1.f};
		float3_t vRotationDegrees{};
		float3_t vRotationRateDegreesPerSecond{};
		float3_t vRotationRateScale = {1.f, 1.f, 1.f};
		float3_t vSourceMeshRotationDegrees{};
		float3_t vSourceMeshRotationRateDegreesPerSecond{};
		float3_t vSourceMeshRotationRateScale = {1.f, 1.f, 1.f};
		float4_t vBaseColor = {1.f, 1.f, 1.f, 1.f};
		float4_t vColor = {1.f, 1.f, 1.f, 1.f};
		// Captured update results keep random lanes and spawn color unchanged when held.
		vector<SOURCE_COLOR_OPERATION> SourceColorOperations;
		float4_t vDynamicParameter{};
		float3_t vOrbitOffset{};
		float3_t vBaseOrbitOffset{};
		vector<SOURCE_ORBIT_PHASE> SourceOrbitPhases;
		float3_t vSourceOrbitRotationDegrees{};
		float3_t vSourceOrbitRotationRateDegreesPerSecond{};
		f32_t fVectorFieldScale = 1.f;
		f32_t fCameraOffset = 0.f;
		f32_t fSubImageIndex = 0.f;
		f32_t fSourceSubUVLastRandomAge = 0.f;
		bool_t bSourceRandomSubUV = false;
		f32_t fDistributionRandom = 0.f;
		f32_t fSpawnEmitterTimeSeconds = 0.f;
		f32_t fAgeSeconds = 0.f;
		f32_t fLifeTimeSeconds = 1.f;
		bool_t bSourceZeroLifetime = false;
		uint64_t iSpawnSimulationStep = 0u;
		float3_t vSourceCollisionPreviousPosition{};
		float3_t vSourceCollisionDamping{};
		float3_t vSourceCollisionRotationDamping{};
		uint32_t iSourceCollisionsRemaining = 0u;
		f32_t fSourceCollisionDelay = 0.f;
		bool_t bSourceCollisionMovementFrozen = false;
		bool_t bSourceCollisionRotationFrozen = false;
		bool_t bSourceEmitterLocationResolved = true;
		string strSourceAnchorName;
		float3_t vSourceAnchorOffset{};
		bool_t bUpdateSourceAnchor = false;
		float4x4_t SpawnRootWorld{};
		// KillLength measures how far the particle has left its spawn point.
		float3_t vSpawnPosition{};
	};

	// Effect_Playback.cpp의 CEffectPlayback::Initialize_ModuleRandomStates에서 지역 선언에 쓰는 형식이다.
	struct MODULE_RANDOM_STATE final
	{
		uint32_t iInitialSeed = 0u;
		uint32_t iCurrentSeed = 0u;
		bool_t bResetOnEmitterLoop = true;
	};

	// Effect_Playback.cpp의 CEffectPlayback::Queue_ParticleEvents에서 지역 선언에 쓰고, CEffectPlayback::Spawn_Particles에서 매개변수로 받는다.
	struct SOURCE_PARTICLE_EVENT final
	{
		string strType;
		string strName;
		f32_t fEmitterTimeSeconds = 0.f;
		float3_t vPosition{};
		float3_t vVelocity{};
	};

	// Effect_Playback_Frame.cpp의 CEffectPlayback::Rebuild_Frame에서 참조하는 자료형이다.
	struct AFTERIMAGE_STATE final
	{
		float4x4_t World{};
		f32_t fAgeSeconds = 0.f;
	};

	// Effect_Playback.cpp의 CEffectPlayback::Seek에서 지역 선언에 쓰고, CEffectPlayback::Next_Random에서 매개변수로 받는다.
	struct ELEMENT_STATE final
	{
		bool_t bWorldParameterColor = false;
		uint32_t iRandomState = 1u;
		f32_t fSpawnAccumulator = 0.f;
		bool_t bFixedCenterSpacingInitialized = false;
		float3_t vFixedCenterSpacingPreviousOrigin{};
		f64_t fFixedCenterSpacingResidualWorldUnits = 0.0;
		f32_t fSourceSpawnPerUnitAccumulator = 0.f;
		f32_t fTrailSampleAccumulator = 0.f;
		f32_t fTrailCumulativeDistance = 0.f;
		f32_t fAfterImageAccumulator = 0.f;
		bool_t bBurstSpawned = false;
		bool_t bSourceSpawnPerUnitOriginInitialized = false;
		float3_t vSourceSpawnPerUnitPreviousOrigin{};
		bool_t bSourceTransformVelocityInitialized = false;
		float3_t vPreviousSourceTransformOrigin{};
		float3_t vSourceTransformVelocity{};
		bool_t bActionRootCaptured = false;
		float4x4_t ActionRootWorld{};
		uint32_t iSourceLoopIndex = 0u;
		size_t iNextSourceBurst = 0u;
		unordered_map<string, MODULE_RANDOM_STATE> ModuleRandomStates;
		unordered_map<string, uint32_t> EventTrackingCounts;
		unordered_map<string, uint32_t> BoneSocketNextIndices;
		unordered_map<string, uint32_t> LocationEmitterNextIndices;
		vector<PARTICLE_STATE> Particles;
		deque<EFFECT_EVALUATED_TRAIL_POINT> TrailPoints;
		deque<AFTERIMAGE_STATE> AfterImages;
	};

private:
	const EFFECT_DOCUMENT_DESC& Get_StagedDocument() const;
	// 대표 호출 위치 · Effect_Playback_Prepare.cpp의 CEffectPlayback::Stage_PrevalidatedDocument
	// pPreparedResources의 VectorFields·pImmutableDocument 값을 입력으로 사용한다.
	bool_t Stage_PrevalidatedDocumentInternal(
		const EFFECT_DOCUMENT_DESC& Document,
		shared_ptr<const PREPARED_RESOURCES> pPreparedResources,
		bool_t bSourceVisualProgramActive,
		bool_t bRequireSourceVisualTargetClosure,
		unordered_set<string> SourceVisualTargetElementIds,
		string& strOutError);
	// 대표 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	bool_t Is_SourceVisualProgramElementAdmitted(const EFFECT_ELEMENT_DESC& Element) const;
	// 대표 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	bool_t Is_PlaybackElementAdmitted(const EFFECT_ELEMENT_DESC& Element) const;
	// 대표 호출 위치 · Effect_Playback_History.cpp의 CEffectPlayback::Seek_WithTransformHistory
	// Staged의 값을 출력 참조 OutSample로 옮긴다.
	bool_t Collect_TransformHistorySample(
		f32_t fSampleTimeSeconds,
		const IEffectTransformSource& TransformProvider,
		EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample,
		string& strOutError) const;
	// 대표 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	bool_t Refresh_ModelCueAnchors(f32_t fSampleTimeSeconds, const float4x4_t& RootWorld);
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Seek
	bool_t Step(f32_t fFixedDelta, const float4x4_t& RootWorld);
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Seek
	void Rebuild_Frame(
		const float4x4_t& RootWorld, const unordered_set<const EFFECT_ELEMENT_DESC*>* pParticleSelection = nullptr);
	// 대표 호출 위치 · Effect_Playback_Frame.cpp의 CEffectPlayback::Capture_MissedShowtimeBursts
	bool_t Is_UnpresentedShowtimeBurst(const EFFECT_ELEMENT_DESC& Element) const;
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Update
	void Capture_MissedShowtimeBursts(const float4x4_t& RootWorld);
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Update
	void Append_MissedShowtimeBursts();
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Seek
	void Mark_ShowtimeBurstsPresented();
	// 대표 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	// pSourceEvent의 vPosition·vVelocity 값을 입력으로 사용한다.
	void Spawn_Particles(
		const EFFECT_ELEMENT_DESC& Element,
		ELEMENT_STATE& State,
		uint32_t iCount,
		const float4x4_t& RootWorld,
		const SOURCE_PARTICLE_EVENT* pSourceEvent = nullptr,
		bool_t bAuthoredFixedBurst = false,
		const float4x4_t* pSpawnWorldOverride = nullptr);
	// 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	void Spawn_FixedCenterSpacingParticles(
		const EFFECT_ELEMENT_DESC& Element, ELEMENT_STATE& State, const float4x4_t& RootWorld);
	// 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step (반환값을 iSpawnPerUnitCount에 저장)
	uint32_t Consume_SourceSpawnPerUnit(
		const EFFECT_ELEMENT_DESC& Element,
		ELEMENT_STATE& State,
		f32_t fEmitterTimeSeconds,
		const float4x4_t& RootWorld,
		f64_t* pOutSpawnContribution = nullptr);
	// 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step 내부 람다
	void Update_Particles(
		const EFFECT_ELEMENT_DESC& Element, ELEMENT_STATE& State, f32_t fFixedDelta, const float4x4_t& RootWorld);
	// 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	void Apply_SourceEmitterDirectLocations(const float4x4_t& RootWorld);
	// 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	void Apply_SourceWorldCollisions(const float4x4_t& RootWorld);
	// 대표 호출 위치 · Effect_Particle_SpawnModules.cpp의 CEffectPlayback::Apply_SourceSpawnModules
	// pPreparedModule의 UseEmitterTime·bSubUVMovie·bUpdateEnabled 값을 입력으로 사용한다.
	void Apply_SourceSubUV(
		const EFFECT_ELEMENT_DESC& Element,
		ELEMENT_STATE& State,
		PARTICLE_STATE& Particle,
		const EFFECT_SOURCE_MODULE_DESC& Module,
		f32_t fNormalizedAge,
		bool_t bSpawn,
		f32_t fEmitterTimeSeconds,
		f32_t fFixedDelta,
		const SOURCE_UPDATE_MODULE* pPreparedModule = nullptr);
	// 호출 위치 · Effect_Particle_Spawn.cpp의 CEffectPlayback::Spawn_Particles
	void Apply_SourceSpawnModules(
		const EFFECT_ELEMENT_DESC& Element,
		ELEMENT_STATE& State,
		PARTICLE_STATE& Particle,
		f32_t fEmitterTimeSeconds,
		const float4x4_t& ElementWorld,
		const float4x4_t& RootWorld,
		const SOURCE_SPAWN_RECIPE& PreparedRecipe);
	// 호출 위치 · Effect_Particle_Update.cpp의 CEffectPlayback::Update_Particles (ModuleIndices에 FieldModules->second 전달)
	vector<SOURCE_VECTOR_FIELD_UPDATE> Prepare_SourceVectorFieldUpdates(
		const EFFECT_ELEMENT_DESC& Element, f32_t fEmitterTimeSeconds, span<const size_t> ModuleIndices) const;
	// 호출 위치 · Effect_Playback_Frame.cpp의 CEffectPlayback::Rebuild_Frame
	bool_t Evaluate_CurrentParticleColor(const PARTICLE_STATE& Particle, float4_t& OutColor, string& strOutError) const;
	// 호출 위치 · Effect_Particle_Update.cpp의 CEffectPlayback::Update_Particles
	void Apply_SourceUpdateModules(
		const EFFECT_ELEMENT_DESC& Element,
		ELEMENT_STATE& State,
		PARTICLE_STATE& Particle,
		f32_t fEmitterTimeSeconds,
		f32_t fNormalizedAge,
		f32_t fFixedDelta,
		const float4x4_t& ElementWorld,
		const vector<SOURCE_VECTOR_FIELD_UPDATE>& VectorFieldUpdates,
		const vector<SOURCE_UPDATE_MODULE>& UpdateModules);
	// 호출 위치 · Effect_Particle_Update.cpp의 CEffectPlayback::Update_Particles
	float3_t Apply_TargetAttractor(
		const EFFECT_ELEMENT_DESC& Element,
		PARTICLE_STATE& Particle,
		f32_t fNormalizedAge,
		f32_t fFixedDelta,
		const float4x4_t& ElementWorld,
		const float4x4_t& RootWorld);
	// 대표 호출 위치 · Effect_Playback.cpp의 CEffectPlayback::Reset
	void Initialize_ModuleRandomStates(const EFFECT_ELEMENT_DESC& Element, ELEMENT_STATE& State);
	// 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	void Reset_LoopingModuleRandomStates(ELEMENT_STATE& State);
	// 대표 호출 위치 · Effect_Particle_Update.cpp의 CEffectPlayback::Apply_SourceSubUV
	f32_t Next_ModuleRandom(ELEMENT_STATE& State, const EFFECT_SOURCE_MODULE_DESC& Module);
	// 대표 호출 위치 · Effect_Particle_Events.cpp의 CEffectPlayback::Dispatch_SourceEvents (fTime에 Event.fEmitterTimeSeconds 전달)
	f32_t Evaluate_ModuleFloat(
		ELEMENT_STATE& State,
		const EFFECT_SOURCE_MODULE_DESC& Module,
		string_view PropertyPath,
		f32_t fTime,
		f32_t fFallback);
	// 대표 호출 위치 · Effect_Particle_Update.cpp의 CEffectPlayback::Apply_SourceSubUV (반환값을 Rate에 저장)
	// pDistribution의 eParameterBinding·iOperation·strPropertyPath 값을 입력으로 사용한다.
	f32_t Evaluate_ModuleFloat(
		ELEMENT_STATE& State,
		const EFFECT_SOURCE_MODULE_DESC& Module,
		const EFFECT_DISTRIBUTION_DESC* pDistribution,
		f32_t fTime,
		f32_t fFallback);
	// 대표 호출 위치 · Effect_Particle_Events.cpp의 CEffectPlayback::Dispatch_SourceEvents (fTime에 Event.fEmitterTimeSeconds 전달)
	float3_t Evaluate_ModuleVector(
		ELEMENT_STATE& State,
		const EFFECT_SOURCE_MODULE_DESC& Module,
		string_view PropertyPath,
		f32_t fTime,
		const float3_t& Fallback);
	// 대표 호출 위치 · Effect_Particle_UpdateModules.cpp의 CEffectPlayback::Apply_SourceUpdateModules (fTime에 Particle.fAgeSeconds 전달)
	// pDistribution의 eParameterBinding·iComponentCount·iOperation 값을 입력으로 사용한다.
	float3_t Evaluate_ModuleVector(
		ELEMENT_STATE& State,
		const EFFECT_SOURCE_MODULE_DESC& Module,
		const EFFECT_DISTRIBUTION_DESC* pDistribution,
		f32_t fTime,
		const float3_t& Fallback);
	// 대표 호출 위치 · Effect_Particle_Update.cpp의 CEffectPlayback::Apply_SourceWorldCollisions (State에 StateIt->second 전달)
	void Queue_ParticleEvents(
		const EFFECT_ELEMENT_DESC& Element,
		ELEMENT_STATE& State,
		const PARTICLE_STATE& Particle,
		const float4x4_t& ElementWorld,
		string_view strEventType,
		f32_t fEmitterTimeSeconds);
	// 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step 내부 람다
	bool_t Dispatch_SourceEvents(f32_t fFixedDelta, const float4x4_t& RootWorld, size_t iFirstEvent = 0u);
	// 대표 호출 위치 · Effect_Playback_Frame.cpp의 CEffectPlayback::Rebuild_Frame (fFallback에 Post.fSecondaryIntensity 전달)
	f32_t Evaluate_SourceFloat(
		const EFFECT_ELEMENT_DESC& Element,
		const char_t* pModuleClass,
		const char_t* pPropertyPath,
		f32_t fTime,
		f32_t fRandomUnit,
		f32_t fFallback) const;
	// 대표 호출 위치 · Effect_Playback_Trail.cpp의 CEffectPlayback::Sample_Trail
	float3_t Evaluate_SourceVector(
		const EFFECT_ELEMENT_DESC& Element,
		const char_t* pModuleClass,
		const char_t* pPropertyPath,
		f32_t fTime,
		f32_t fRandomUnit,
		const float3_t& Fallback) const;
	// 대표 호출 위치 · Effect_Particle_Distribution.cpp의 CEffectPlayback::Evaluate_SourceFloat
	// pDistribution의 eParameterBinding 값을 입력으로 사용한다.
	f32_t Evaluate_SourceFloat(
		const EFFECT_DISTRIBUTION_DESC* pDistribution,
		string_view PropertyPath,
		f32_t fTime,
		f32_t fRandomUnit,
		f32_t fFallback) const;
	// 대표 호출 위치 · Effect_Particle_Distribution.cpp의 CEffectPlayback::Evaluate_SourceVector
	// pDistribution의 eParameterBinding 값을 입력으로 사용한다.
	float3_t Evaluate_SourceVector(
		const EFFECT_DISTRIBUTION_DESC* pDistribution, f32_t fTime, f32_t fRandomUnit, const float3_t& Fallback) const;
	// 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	void Sample_Trail(
		const EFFECT_ELEMENT_DESC& Element, ELEMENT_STATE& State, f32_t fFixedDelta, const float4x4_t& RootWorld);
	// 호출 위치 · Effect_Playback_Frame.cpp의 CEffectPlayback::Rebuild_Frame
	bool_t Build_BakedAnimationTrail(
		const EFFECT_ELEMENT_DESC& Element, const float4x4_t& RootWorld, EFFECT_EVALUATED_TRAIL& OutTrail) const;
	// 호출 위치 · Effect_Playback_Frame.cpp의 CEffectPlayback::Rebuild_Frame (vOutWorldPosition에 Light.vWorldPosition 전달)
	bool_t Evaluate_BakedEdgeLightWorldPosition(
		const EFFECT_ELEMENT_DESC& Element, const float4x4_t& RootWorld, float3_t& vOutWorldPosition) const;
	// 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	void Sample_AfterImages(
		const EFFECT_ELEMENT_DESC& Element, ELEMENT_STATE& State, f32_t fFixedDelta, const float4x4_t& RootWorld);
	// 대표 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	bool_t Can_EvaluateElementWorld(const EFFECT_ELEMENT_DESC& Element) const;
	// 대표 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	float4x4_t Evaluate_ElementWorld(
		const EFFECT_ELEMENT_DESC& Element, f32_t fSampleTimeSeconds, const float4x4_t& RootWorld) const;
	// 호출 위치 · Effect_Particle_Spawn.cpp의 CEffectPlayback::Spawn_Particles (Velocity에 Particle.vVelocity 전달)
	float3_t Apply_ParticleEmissionModifier(const float3_t& Velocity) const;
	// 대표 호출 위치 · Effect_Playback_Frame.cpp의 CEffectPlayback::Rebuild_Frame
	EFFECT_COLOR_DESC Evaluate_Color(const EFFECT_ELEMENT_DESC& Element, f32_t fNormalizedLife) const;
	// 대표 호출 위치 · Effect_Playback_Step.cpp의 CEffectPlayback::Step
	uint32_t Next_Random(ELEMENT_STATE& State) const;
	// 대표 호출 위치 · Effect_Particle_Spawn.cpp의 CEffectPlayback::Spawn_Particles (fMin에 Desc.vLifeTimeSeconds.x 전달)
	f32_t Random_Range(ELEMENT_STATE& State, f32_t fMin, f32_t fMax) const;
	/* Authored spawn geometry.  Both keep the historical min/max box when the
	   Element still declares POINT and FIXED, so documents written before the
	   spawnShape/initialVelocity blocks existed spawn exactly as they did. */
	// 호출 위치 · Effect_Particle_Spawn.cpp의 CEffectPlayback::Spawn_Particles (반환값을 SpawnSample에 저장)
	AUTHORED_PARTICLE_SPAWN_SAMPLE Sample_AuthoredSpawnPosition(
		const EFFECT_PARTICLE_DESC& Desc,
		ELEMENT_STATE& State,
		uint32_t iParticleIndex,
		uint32_t iParticleCount,
		bool_t bAuthoredFixedBurst) const;
	// 호출 위치 · Effect_Particle_Spawn.cpp의 CEffectPlayback::Spawn_Particles (vSpawnPosition에 Particle.vPosition 전달)
	float3_t Sample_AuthoredInitialVelocity(
		const EFFECT_PARTICLE_DESC& Desc, ELEMENT_STATE& State, const float3_t& vSpawnPosition) const;

private:
	EFFECT_DOCUMENT_DESC m_Document;
	shared_ptr<const PREPARED_RESOURCES> m_pPreparedResources;
	CEffectReconstructedRuntimeBoundary m_ReconstructedRuntimeBoundary;
	shared_ptr<const EFFECT_RECONSTRUCTED_EXECUTION_PLAN> m_pReconstructedExecutionPlan;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> m_pSourceVisualProgramProjection;
	unordered_map<string, ELEMENT_STATE> m_States;
	// Effect_Playback_Step.cpp의 CEffectPlayback::Step 내부 람다의 매개변수 형식으로 쓰인다.
	struct PARTICLE_UPDATE_TASK final
	{
		const EFFECT_ELEMENT_DESC* pElement;
		ELEMENT_STATE* pState;
		size_t iWork;
	};
	// Main thread rebuilds this list before a synchronous independent-emitter update.
	vector<PARTICLE_UPDATE_TASK> m_ParticleUpdateTasks;
	unordered_map<string, size_t> m_TransformMasterIndices;
	unordered_map<string, float4x4_t> m_SourceAnchorWorlds;
	// 재생기를 멤버로 소유한 객체만 참조한다. 해제 시 객체에서 연결을 끊는다.
	CEffectObject* m_pModelCueOwner = nullptr;
	vector<EFFECT_PARAMETER_INPUT> m_ParticleParameters;
	unordered_map<const EFFECT_DISTRIBUTION_DESC*, float4_t> m_WorldParameterValues;
	vector<const EFFECT_DISTRIBUTION_DESC*> m_WorldParameterDistributions;
	string m_strWorldParameterContractError;
	vector<SOURCE_PARTICLE_EVENT> m_PendingSourceEvents;
	float3_t m_vPreviousRootPosition{};
	float3_t m_vParentVelocity{};
	EFFECT_EVALUATED_FRAME m_Frame;
	// Transient draw candidates only: source birth/death clocks remain untouched.
	unordered_map<const EFFECT_ELEMENT_DESC*, vector<EFFECT_EVALUATED_PARTICLE>> m_MissedShowtimeBursts;
	unordered_set<const EFFECT_ELEMENT_DESC*> m_PresentedShowtimeBursts;
	bool_t m_bShowtimeBurstPresentation = false;
	// State/anchor writers invalidate CPU rows; render camera work stays separate.
	bool_t m_bFrameInputsDirty = true;
	f32_t m_fSampleTimeSeconds = 0.f;
	f64_t m_fAccumulatorSeconds = 0.0;
	f32_t m_fDurationSeconds = 0.f;
	f32_t m_fSourceLoopEndSeconds = 0.f;
	bool_t m_bOwnerSustainedSourceLoops = false;
	uint64_t m_iSimulationStep = 0u;
	bool_t m_bSourceVisualProgramActive = false;
	bool_t m_bPreviousRootPositionInitialized = false;
	bool_t m_bHasPortableSourceEvents = false;
	bool_t m_bSourceEventQueueOverflow = false;
	bool_t m_bRequireSourceVisualTargetClosure = false;
	bool_t m_bReconstructedSourceRuntimeActive = false;
	unordered_set<string> m_SourceVisualTargetElementIds;
	string m_strSourceVisualProgramStatus;
};

NS_END
