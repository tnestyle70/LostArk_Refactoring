#pragma once
#include "Effect_ShaderFamily.h"
#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Engine_VertexTypes.h"
#include "EffectDataFormat.h"
#include "Effect_Playback.h"
#include "SkeletalAfterimage.h"

NS_BEGIN(Engine)
class CModel;
class CShader;
class IPresentationScreenPostMaterial;
class CVIBuffer_Rect;
class CVIBuffer_ParticleRect;
class CVIBuffer_DynamicTrail;
struct VTXEFFECT_PARTICLE;
struct VTXEFFECT_TRAIL;
NS_END

NS_BEGIN(Client)

class CEffectMaterialProgramRegistry;
struct EFFECT_RUNTIME_PROGRAM_EMITTER;
struct EFFECT_SCENE_CAPTURE_STATE;
struct EFFECT_VISUAL_PROGRAM_ROW;
struct EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION;

// Slot 1 payload for native mesh particles; vertex geometry remains CModel VTXMESH.
// Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Try_RenderNativeMeshParticles에서 지역 선언에 쓰는 형식이다.
struct EFFECT_NATIVE_MESH_INSTANCE final
{
	float4x4_t World;
	float4x4_t NormalMatrix;
	float4_t Color;
	float4_t DynamicParameter;
	float4_t SubUVCurrent;
	float4_t SubUVNext;
	float2_t LifeBlend;
};
static_assert(sizeof(EFFECT_NATIVE_MESH_INSTANCE) == 200u);
static_assert(offsetof(EFFECT_NATIVE_MESH_INSTANCE, Color) == 128u);
static_assert(offsetof(EFFECT_NATIVE_MESH_INSTANCE, LifeBlend) == 192u);

enum class RECONSTRUCTED_DIAGNOSTIC_SOLO : uint8_t
{
	MESH,
	SPRITE,
	END
};

// Effect_DocumentRenderer_Catalog.cpp의 CEffectDocumentRenderer::Get_PrewarmProbe에서 지역 선언에 쓰는 형식이다.
struct EFFECT_RENDER_PREWARM_PROBE final
{
	uint64_t iCoreBuildCount = 0u;
	uint64_t iCoreBuildFailureCount = 0u;
	uint64_t iCoreBuildMaximumMicroseconds = 0u;
	uint64_t iTargetPrepareCount = 0u;
	uint64_t iTargetPrepareMaximumMicroseconds = 0u;
	uint64_t iTargetCommitCount = 0u;
	uint64_t iTargetCommitMaximumMicroseconds = 0u;
	uint64_t iCatalogCommitCount = 0u;
	uint64_t iPreparedDocumentBuildCount = 0u;
	uint64_t iModelDiskLoadCount = 0u;
	uint64_t iTextureDiskLoadCount = 0u;
	uint64_t iVectorFieldDiskLoadCount = 0u;
	uint64_t iPreparedAttachCount = 0u;
	uint64_t iPreparedIdentityLookupCount = 0u;
	uint64_t iMutableInstanceBufferBuildCount = 0u;
	uint64_t iSynchronousDocumentStageCount = 0u;
	uint64_t iPreparedLookupMissCount = 0u;
	uint64_t iCatalogRevision = 0u;
	uint64_t iMaterialProgramRegistryGeneration = 0u;
	uint32_t iPreparedDocumentCount = 0u;
	uint32_t iMaterialProgramBindingCount = 0u;
	uint32_t iMaterialProgramResolvedElementCount = 0u;
};

// Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Decal에서 지역 선언에 쓰고, Effect_DocumentRenderer.h의 CEffectDocumentRenderer::Resolve_DecalShaderProjection에서 매개변수로 받는다.
struct EFFECT_DECAL_SHADER_PROJECTION_DESC final
{
	float4_t vSourceProjection = {-50.f, 50.f, 100.f, 0.f};
	float2_t vSize = {1.f, 1.f};
	f32_t fDepth = 1.f;
	f32_t fEdgeFade = 0.f;
	float3_t vUp = {0.f, 1.f, 0.f};
	f32_t fNormalCutoff = -1.f;
};

// CEffectDocumentRenderer::Resolve_ParticleSpriteScale에서 지역 선언에 쓰는 형식이다.
struct EFFECT_PARTICLE_SPRITE_SCALE_DESC final
{
	float3_t vScale = {1.f, 1.f, 1.f};
};

// Effect_DocumentRenderer_Catalog.cpp의 CEffectDocumentRenderer::Prepare_Catalog에서 참조하는 자료형이다.
struct EFFECT_RENDER_PREWARM_TARGET final
{
	string strEffectAssetId;
	shared_ptr<const EFFECT_DOCUMENT_DESC> pDocument;
	shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProgramProjection;
	shared_ptr<const CEffectMaterialProgramRegistry> pMaterialProgramRegistry;
};

enum class EFFECT_GPU_RENDER_FAMILY : uint8_t
{
	MESH,
	SPRITE,
	DECAL,
	RIBBON,
	END
};

enum class EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND : uint8_t
{
	ALL,
	FAMILY,
	OCCURRENCE,
	ELEMENT_SET,
	END
};

/* Object-local Tool preview control.  It never changes the immutable source
   document or evaluator scope; it only selects which already-evaluated Core
   renderer occurrences may reach their GPU draw carrier. */
// Effect_Object.cpp의 CEffectObject::Set_PreviewElementIsolation에서 지역 선언에 쓰고, CEffectObject::Set_PreviewSubmissionIsolation에서 매개변수로 받는다.
struct EFFECT_PREVIEW_SUBMISSION_ISOLATION final
{
	EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND eKind = EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::ALL;
	EFFECT_GPU_RENDER_FAMILY eFamily = EFFECT_GPU_RENDER_FAMILY::END;
	string strElementId;
	vector<string> ElementIds;
};

// Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_CompositionPhase에서 지역 선언에 쓰는 형식이다.
struct EFFECT_GPU_RENDER_FAMILY_STATS final
{
	uint64_t iConfigured = 0u;
	uint64_t iEvaluated = 0u;
	uint64_t iActive = 0u;
	uint64_t iCandidate = 0u;
	uint64_t iZeroCandidate = 0u;
	uint64_t iAttempted = 0u;
	uint64_t iSubmitted = 0u;
	uint64_t iSuppressed = 0u;
	uint64_t iFailed = 0u;
};

#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
enum class EFFECT_GPU_RENDER_CARRIER : uint8_t
{
	MESH_CMODEL,
	SPRITE_RECT,
	SPRITE_INSTANCE,
	DECAL_RECT,
	RIBBON_DYNAMIC_TRAIL,
	END
};

/* Focused execution evidence for one stable renderer occurrence.  These rows
   are compiled only into the executable harness; production rendering keeps
   the same code path without retaining per-draw diagnostic strings. */
// EFFECT_GPU_RENDER_SUBMISSION_STATS가 Occurrences의 원소로 보관한다. 한 원소에는 strElementId, eFamily 값이 함께 들어간다.
struct EFFECT_GPU_RENDER_OCCURRENCE_STATS final
{
	string strElementId;
	EFFECT_GPU_RENDER_FAMILY eFamily = EFFECT_GPU_RENDER_FAMILY::END;
	EFFECT_COMPOSITION_LAYER eCompositionLayer = EFFECT_COMPOSITION_LAYER::NORMAL;
	uint64_t iFirstIssuedDrawOrdinal = UINT64_MAX;
	uint64_t iConfigured = 0u;
	uint64_t iEvaluated = 0u;
	uint64_t iActive = 0u;
	uint64_t iCandidateRowCount = 0u;
	uint64_t iAttempted = 0u;
	uint64_t iMaterialBindCount = 0u;
	uint64_t iTextureSrvBindCount = 0u;
	uint64_t iSamplerBindCount = 0u;
	uint64_t iShaderPassApplyCount = 0u;
	uint64_t iVIBufferBindCount = 0u;
	uint64_t iVIBufferDrawCount = 0u;
	uint64_t iGeometryUploadCount = 0u;
	uint64_t iIssuedDrawCallCount = 0u;
	uint64_t iDrawSelectionCount = 0u;
	uint64_t iCompiledAdapterPipelineValidationCount = 0u;
	uint64_t iSubmitted = 0u;
	uint64_t iSuppressed = 0u;
	uint64_t iFailed = 0u;
	uint32_t iSelectedPassIndex = UINT32_MAX;
	uint32_t iSourceMaterialProfile = UINT32_MAX;
	uint32_t iSourceTextureMask = 0u;
	EFFECT_GPU_RENDER_CARRIER eCarrier = EFFECT_GPU_RENDER_CARRIER::END;
	bool_t bSourceMaterialFallbackBlocked = false;
	bool_t bDrawSelectionDiverged = false;
	float3_t vSubmittedPositionMin{};
	float3_t vSubmittedPositionMax{};
	bool_t bHasSubmittedPosition = false;
	float4x4_t FirstSubmittedParticleWorld{};
	bool_t bHasFirstSubmittedParticleWorld = false;
	uint64_t iFinalTrailUploadedVertexCount = 0u;
	float3_t vFinalTrailPairCenterMin{};
	float3_t vFinalTrailPairCenterMax{};
	f32_t fFinalTrailPairWidthMin = 0.f;
	f32_t fFinalTrailPairWidthMax = 0.f;
	bool_t bHasFinalTrailPairCenter = false;
};

// Probe_ModelCueCloneAnimationForTests가 원형·복제본의 재생 길이(초)와 트랙 샘플 위치(틱)를 기록해 모델 큐의 복제 결과를 비교한다.
struct EFFECT_MODEL_CUE_ANIMATION_PROBE final
{
	f32_t fPrototypeDurationSeconds = 0.f;
	f32_t fCloneDurationSeconds = 0.f;
	f32_t fMidTrackPositionTicks = 0.f;
	f32_t fTailTrackPositionTicks = 0.f;
	f32_t fTrackDurationTicks = 0.f;
	f32_t fWitnessBoneMaximumDelta = 0.f;
};
#endif

// 마지막 렌더 제출 통계를 이펙트 계열별로 모은다. Get_LastRenderSubmissionStats를 통해 어떤 계열의 제출이 기록됐는지 읽는다.
struct EFFECT_GPU_RENDER_SUBMISSION_STATS final
{
	array<EFFECT_GPU_RENDER_FAMILY_STATS, static_cast<size_t>(EFFECT_GPU_RENDER_FAMILY::END)> Families{};
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
	vector<EFFECT_GPU_RENDER_OCCURRENCE_STATS> Occurrences;
#endif
	bool_t bCompleted = false;
	bool_t bCommitted = false;
};

class CEffectDocumentRenderer final
{
public:
	struct PREPARED_DOCUMENT;
	struct PRODUCT_PREWARM_SESSION;
	struct PRODUCT_TARGET_STAGE;

private:
	struct ELEMENT_RESOURCE;
	struct SOURCE_MATERIAL_SLOT_RESOURCE;
	// Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument에서 지역 선언에 쓰는 형식이다.
	struct MODEL_CUE_RESOURCE final
	{
		shared_ptr<Engine::CModel> pModel;
		shared_ptr<const ELEMENT_RESOURCE> pMaterialResource;
		uint32_t iAnimationIndex = 0u;
		f32_t fTicksPerSecond = 0.f;
		f32_t fDurationSeconds = 0.f;
		// Instance-local pose reuse; prepared/clone construction starts invalid.
		uint32_t iSampledAnimationIndex = UINT32_MAX;
		f32_t fSampledTrackRequest = 0.f;
		bool_t bHasSampledPose = false;
		CSkeletalAfterimage Afterimage;
		unordered_map<const Engine::CModel*, CSkeletalAfterimage> OwnerAfterimages;
		f32_t fAfterimageSampleTime = -1.f;
	};

public:
	static bool_t Prepare_Catalog(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint64_t iCatalogRevision,
		const vector<pair<string, shared_ptr<const EFFECT_DOCUMENT_DESC>>>& Documents,
		string& strOutError);
	// 대표 호출 위치 · Effect_DocumentRenderer_Catalog.cpp의 CEffectDocumentRenderer::Prepare_Catalog
	static bool_t Prepare_VisualProgramCatalog(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint64_t iCatalogRevision,
		const vector<EFFECT_RENDER_PREWARM_TARGET>& Targets,
		string& strOutError);
	/* Main-thread-only Product step.  A successful call merges exactly one
	   target while preserving the other targets and the shared asset session. */
	// 호출 위치 · Effect_Presentation.cpp의 Prepare_ProductTarget (strOutError에 Result.strStatus 전달)
	static bool_t Prepare_VisualProgramTarget(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint64_t iCatalogRevision,
		const EFFECT_RENDER_PREWARM_TARGET& Target,
		string& strOutError);
	/* Loading worker seam.  Stage performs immutable file/CPU work and only
	   D3D11 device-object creation; it never calls the immediate context or
	   publishes a prepared target.  Commit is an owner-thread generation CAS
	   followed by swaps of the already-complete candidate maps. */
	// 대표 호출 위치 · Loading_Effect.cpp의 CLoading_Effect::Prepare_Target (OutStage에 Candidate->pRendererStage 전달)
	// Stage의 값을 출력 참조 OutStage로 옮긴다.
	static bool_t Stage_VisualProgramTarget(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContextIdentity,
		uint64_t iCatalogRevision,
		const EFFECT_RENDER_PREWARM_TARGET& Target,
		shared_ptr<PRODUCT_TARGET_STAGE>& OutStage,
		string& strOutError);
	// Worker-only: merge an independently prepared target after earlier FIFO ACKs.
	// Owner Commit still requires an exact generation match and swaps only.
	// 호출 위치 · Loading_Effect.cpp의 CLoading_Effect::Run_ProductPreparationWorker (pStage에 Staged->pRendererStage 전달)
	static bool_t Rebase_VisualProgramTargetStage(const shared_ptr<PRODUCT_TARGET_STAGE>& pStage, string& strOutError);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Advance_LoadingProductCuePreparation (pStage에 Staged->pRendererStage 전달)
	static bool_t Commit_VisualProgramTargetStage(const shared_ptr<PRODUCT_TARGET_STAGE>& pStage, string& strOutError);
	/* Main-thread-only authoring handoff.  The candidate is fully prepared
	   before the cache lock is reacquired, then every prepared entry for only
	   this Effect ID/revision is replaced in one commit.  Existing EffectObject
	   instances retain their shared prepared document; only subsequent lookups
	   can observe the candidate.  Failure leaves the prior cache untouched. */
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Replace_ProductPreparedTarget
	static bool_t Replace_VisualProgramTarget(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint64_t iCatalogRevision,
		const EFFECT_RENDER_PREWARM_TARGET& Target,
		string& strOutError);
	// 호출 위치 · Effect_Presentation.cpp의 Find_ProductPrepared
	static shared_ptr<const PREPARED_DOCUMENT> Find_Prepared(
		uint64_t iCatalogRevision,
		const string& strEffectAssetId,
		const EFFECT_DOCUMENT_DESC& Document,
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProgramProjection = nullptr,
		shared_ptr<const CEffectMaterialProgramRegistry> pMaterialProgramRegistry = nullptr);
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_PreparedDocument (반환값을 pPlaybackResources에 저장)
	static shared_ptr<const CEffectPlayback::PREPARED_RESOURCES> Get_PlaybackResources(
		const shared_ptr<const PREPARED_DOCUMENT>& pPrepared);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate (반환값을 ProbeBefore에 저장)
	static EFFECT_RENDER_PREWARM_PROBE Get_PrewarmProbe();
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
	/* Read the eight prepared standard-material SRV formats without rendering;
	   unbound slots are DXGI_FORMAT_UNKNOWN. */
	bool_t Read_AuthoredTextureFormatsForTests(
		string_view strElementId, array<DXGI_FORMAT, 8u>& OutFormats, string& strOutError) const;
	/* Harness-only Binding0 half of the dual-resolve proof.  It prepares the
	   same immutable authored/projection document without installing a material
	   registry; Product preparation never calls this path. */
	static bool_t Prepare_UnboundMaterialProgramDocumentForTests(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		shared_ptr<const EFFECT_DOCUMENT_DESC> pDocument,
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProgramProjection,
		shared_ptr<const PREPARED_DOCUMENT>& OutPrepared,
		string& strOutError);
	/* Proves that Binding0 and Binding1 materialize the same execution packet
	   and prepared snapshot for one stable occurrence. */
	static bool_t Validate_MaterialProgramPreparedComparisonForTests(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const shared_ptr<const PREPARED_DOCUMENT>& pUnboundPrepared,
		const shared_ptr<const PREPARED_DOCUMENT>& pBoundPrepared,
		string_view strElementId,
		string& strOutError);
	/* Exercises the product prototype-to-instance clone seam and proves that a
	   hold-last Model Cue can advance a named skeletal witness before clamping
	   at the source clip tail. */
	static bool_t Probe_ModelCueCloneAnimationForTests(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const shared_ptr<const PREPARED_DOCUMENT>& pPrepared,
		string_view strCueId,
		string_view strWitnessBoneName,
		EFFECT_MODEL_CUE_ANIMATION_PROBE& OutProbe,
		string& strOutError);
#endif
	// 호출 위치 · Effect_DocumentRenderer_GeometryHelpers.cpp의 EffectDocumentRendererDetail::Make_ParticleSpriteWorld
	// Staged 값을 인자 OutScale에 기록한다.
	static bool_t Resolve_ParticleSpriteScale(
		const EFFECT_EVALUATED_PARTICLE& Particle,
		const float3_t& vDecomposedMagnitude,
		EFFECT_PARTICLE_SPRITE_SCALE_DESC& OutScale)
	{
		// 판단 1. vDecomposedMagnitude.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(vDecomposedMagnitude.x) || !std::isfinite(vDecomposedMagnitude.y) ||
			!std::isfinite(vDecomposedMagnitude.z) || vDecomposedMagnitude.x < 0.f || vDecomposedMagnitude.y < 0.f ||
			vDecomposedMagnitude.z < 0.f)
		{
			return false;
		}
		EFFECT_PARTICLE_SPRITE_SCALE_DESC Staged;
		Staged.vScale = vDecomposedMagnitude;
		if (EFFECT_PARTICLE_SPRITE_ALIGNMENT::CAMERA_SQUARE == Particle.eSpriteAlignment)
		{
			Staged.vScale.y = Staged.vScale.x;
		}
		else
		{
			const bool_t bFixedAxis = EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_POSITIVE_X == Particle.eSpriteAlignment ||
									  EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_NEGATIVE_X == Particle.eSpriteAlignment ||
									  EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_POSITIVE_Y == Particle.eSpriteAlignment ||
									  EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_NEGATIVE_Y == Particle.eSpriteAlignment ||
									  EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_POSITIVE_Z == Particle.eSpriteAlignment ||
									  EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_NEGATIVE_Z == Particle.eSpriteAlignment;
			/* Cascade fixed-axis sprites commonly author a single StartSize X
			   component and use it for both dimensions of the renderer plane.
			   Preserving literal Y=0 collapses the shared rect before the pixel
			   shader.  Expand only this source-evidenced one-component form;
			   rectangular and rotating presentations keep their authored axes. */
			if (bFixedAxis && Staged.vScale.x > 1.e-6f && Staged.vScale.y <= 1.e-6f)
			{
				Staged.vScale.y = Staged.vScale.x;
			}
		}
		OutScale = Staged;
		return true;
	}
	// 호출 위치 · Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Decal
	// Element.pElement가 null인 경우 또는 EFFECT_ELEMENT_KIND::DECAL 값이 Element.pElement->eKind와 다른 경우 false를 반환한다. Staged 값을 인자 OutProjection에 기록한다. ReadPlane에 "nearplane", 0.f, Near를 인자로 전달한다.
	static bool_t Resolve_DecalShaderProjection(
		const EFFECT_EVALUATED_ELEMENT& Element, EFFECT_DECAL_SHADER_PROJECTION_DESC& OutProjection)
	{
		// 판단 1. Element.pElement의 멤버 Detail에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == Element.pElement || EFFECT_ELEMENT_KIND::DECAL != Element.pElement->eKind)
		{
			return false;
		}
		EFFECT_DECAL_SHADER_PROJECTION_DESC Staged{};
		if (Element.bWorldOwnsDecalProjectionVolume)
		{
			/* Reconstructed Cascade decals already bake source size and depth
			   into Element.World.  The shader must therefore receive identity
			   projection constants; leaving the value-initialized zeros here
			   rejects the otherwise valid draw, while reusing authored sizes
			   would apply the volume twice. */
			Staged.vSize = {1.f, 1.f};
			Staged.fDepth = 1.f;
		}
		else
		{
			Staged.vSize = Element.pElement->Detail.Decal.vSize;
			Staged.fDepth = Element.pElement->Detail.Decal.fDepth;
		}
		const EFFECT_DECAL_DETAIL_DESC& Decal = Element.pElement->Detail.Decal;
		Staged.fEdgeFade = Decal.fEdgeFade;
		Staged.fNormalCutoff =
			Decal.eReceiverMode == EFFECT_DECAL_RECEIVER_MODE::UPWARD_SURFACES ? Decal.fNormalCutoff : -1.f;
		const vector_t WorldUp =
			XMVector3TransformNormal(XMVectorSet(0.f, 1.f, 0.f, 0.f), XMLoadFloat4x4(&Element.World));
		const f32_t fWorldUpLength = XMVectorGetX(XMVector3Length(WorldUp));
		// 판단 2. fWorldUpLength가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(fWorldUpLength) || fWorldUpLength <= 0.000001f)
		{
			return false;
		}
		XMStoreFloat3(&Staged.vUp, XMVectorScale(WorldUp, 1.f / fWorldUpLength));
		if (!std::isfinite(Staged.vSize.x) || !std::isfinite(Staged.vSize.y) || !std::isfinite(Staged.fDepth) ||
			!std::isfinite(Staged.fEdgeFade) || !std::isfinite(Staged.fNormalCutoff) || Staged.vSize.x <= 0.f ||
			Staged.vSize.y <= 0.f || Staged.fDepth <= 0.f || Staged.fEdgeFade < 0.f || Staged.fEdgeFade > 1.f ||
			Staged.fNormalCutoff < -1.f || Staged.fNormalCutoff > 1.f)
		{
			return false;
		}
		if (Element.pElement->Material.SourceMaterial.strRuntimeShaderProfileId.starts_with("effect.ue3.kouku-"))
		{
			const EFFECT_SOURCE_MODULE_DESC* TypeData = nullptr;
			for (const auto& Module : Element.pElement->SourceRecipe.Modules)
			{
				if (Module.strClassName == "efparticlemoduletypedatadecal")
				{
					if (TypeData)
					{
						return false;
					}
					TypeData = &Module;
				}
			}
			if (!TypeData || !Element.bWorldOwnsDecalProjectionVolume)
			{
				return false;
			}
			const auto ReadPlane = [&](string_view Name, float Default, float& Value)
			{
				Value = Default;
				bool Found = false;
				// 판단 3. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 std::isfinite(Value)이다.
				for (const auto& Literal : TypeData->Literals)
				{
					if (Literal.strPropertyPath == Name)
					{
						// 판단 3-1. Literal.fNumber가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
						if (Found || Literal.eKind != EFFECT_SOURCE_LITERAL_KIND::NUMBER ||
							!std::isfinite(Literal.fNumber))
						{
							return false;
						}
						Value = static_cast<float>(Literal.fNumber);
						Found = true;
					}
				}
				return std::isfinite(Value);
			};
			float Near = 0.f, Far = 0.f;
			if (!ReadPlane("nearplane", 0.f, Near) || !ReadPlane("farplane", 0.f, Far) || Far <= Near)
			{
				return false;
			}
			Staged.vSourceProjection = {Near, Far, Far - Near, (Near + Far) * .5f};
		}
		OutProjection = Staged;
		return true;
	}
	// 호출 위치 · Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Decal (반환값을 WorldStatus에 저장)
	// Element.pElement가 null인 경우 또는 EFFECT_ELEMENT_KIND::DECAL 값이 Element.pElement->eKind와 다른 경우 E_INVALIDARG를 반환한다.
	static HRESULT Validate_DecalProjectionWorld(const EFFECT_EVALUATED_ELEMENT& Element)
	{
		if (nullptr == Element.pElement || EFFECT_ELEMENT_KIND::DECAL != Element.pElement->eKind)
		{
			return E_INVALIDARG;
		}
		if (!Element.bWorldOwnsDecalProjectionVolume)
		{
			return S_OK;
		}
		const f32_t* const pWorldValues = &Element.World._11;
		if (!std::all_of(
				pWorldValues,
				pWorldValues + 16u,
				[](const f32_t fValue)
				{
					return std::isfinite(fValue);
				}))
		{
			return E_INVALIDARG;
		}
		const f32_t fDeterminant = XMVectorGetX(XMMatrixDeterminant(XMLoadFloat4x4(&Element.World)));
		// 판단 1. fDeterminant가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(fDeterminant))
		{
			return E_INVALIDARG;
		}
		return std::abs(fDeterminant) <= 0.00000001f ? S_FALSE : S_OK;
	}
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Release_PreparedResources
	static void Clear_Prepared_Catalog();
	// 호출 위치 · Effect_DocumentRenderer_Catalog.cpp의 CEffectDocumentRenderer::Bake_ReconstructedMaterialExecutionSnapshots
	static bool_t Prepare_ReconstructedSourceRuntime(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		const EFFECT_DOCUMENT_DESC& Document,
		shared_ptr<const PREPARED_DOCUMENT>& OutPrepared,
		string& strOutError);
	// Tool-owned immutable preparation; never replaces a Product catalog target.
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Prepare_WorldPreviewTarget
	static bool_t Prepare_AuthoringDocument(
		ComPtr<ID3D11Device> device,
		ComPtr<ID3D11DeviceContext> context,
		const EFFECT_DOCUMENT_DESC& document,
		shared_ptr<const PREPARED_DOCUMENT>& prepared,
		string& error);
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Stage_WorldPreview
	static bool_t Prepare_VisualProgramDocument(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
		shared_ptr<const PREPARED_DOCUMENT>& OutPrepared,
		string& strOutError);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Prepare_ReconstructedArtist31470
	static bool_t Prepare_ReconstructedSourceRuntimeWithVisualProgramAdapter(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
		shared_ptr<const PREPARED_DOCUMENT>& OutPrepared,
		string& strOutError);
	/* One-way authoring bridge.  It executes the existing immutable Track A
	   preparation once, then returns self-contained per-Element material
	   snapshots.  Runtime Stage_Document consumes only those snapshots. */
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Ensure_ArtistFMaterialExecutionSnapshots
	// Staged의 값을 출력 참조 OutSnapshots로 옮긴다.
	static bool_t Bake_ReconstructedMaterialExecutionSnapshots(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const EFFECT_DOCUMENT_DESC& SourceDocument,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		unordered_map<string, EFFECT_MATERIAL_EXECUTION_DESC>& OutSnapshots,
		string& strOutError);

	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_Presentation (OutMaterial에 Post.pMaterial 전달)
	HRESULT Build_NativeScreenPost(
		const EFFECT_EVALUATED_FRAME& Frame,
		const EFFECT_EVALUATED_SCREEN_POST& Evaluated,
		shared_ptr<const Engine::IPresentationScreenPostMaterial>& OutMaterial,
		string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Has_CapturedScreenPost
	bool_t Has_CapturedScreenPost(const string& elementId) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Has_CapturedScreenPost
	HRESULT Get_ScreenPostCaptureResult(const string& elementId) const;
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_ScreenPostCaptureAllowed
	// allowed 값을 m_bScreenPostCaptureAllowed에 보관한다.
	void Set_ScreenPostCaptureAllowed(bool_t allowed)
	{
		m_bScreenPostCaptureAllowed = allowed;
	}
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_ScreenPostPlaybackEnd
	// endSeconds 값을 m_fScreenPostPlaybackEndSeconds에 보관한다.
	void Set_ScreenPostPlaybackEnd(f32_t endSeconds)
	{
		m_fScreenPostPlaybackEndSeconds = endSeconds;
	}
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Build_NativeScreenPost (centerUV에 snapshot.vCaptureDestinationUV 전달)
	bool Try_ProjectCaptureTargetBounds(
		const EFFECT_EVALUATED_FRAME& Frame,
		const string& cueId,
		f32_t targetTimeSeconds,
		float2_t& centerUV,
		float2_t& sizeUV) const;
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Preserve_StartingSceneCapture
	void Preserve_StartingSceneCapture(const CEffectDocumentRenderer& Previous);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_PreparedDocument
	// Stage_PreparedInternal에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Stage_Prepared(
		const EFFECT_DOCUMENT_DESC& Document, shared_ptr<const PREPARED_DOCUMENT> pPrepared, string& strOutError);
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveSelectedAdapterElementAsGenericAuthoredCopy
	bool_t Stage_Document(const EFFECT_DOCUMENT_DESC& Document, string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedRuntimeEntry
	bool_t Stage_ReconstructedRuntimeProgram(
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation, string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_PrevalidatedVisualProgramDocument
	// pPrepared의 ResourceDocument·iCatalogRevision·iMaterialProgramRegistryGeneration 값을 입력으로 사용한다.
	bool_t Stage_PrevalidatedVisualProgramDocument(
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
		shared_ptr<const PREPARED_DOCUMENT> pPrepared,
		string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedSourceRuntime
	// pPrepared의 ResourceDocument·iResourceSignature·pReconstructedRuntimePreparation 값을 입력으로 사용한다.
	bool_t Stage_ReconstructedSourceRuntime(
		const EFFECT_DOCUMENT_DESC& Document,
		shared_ptr<const PREPARED_DOCUMENT> pPrepared,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter
	// pPrepared의 ResourceDocument·iResourceSignature·iVisualProgramAdapterCount 값을 입력으로 사용한다.
	bool_t Stage_ReconstructedSourceRuntimeWithVisualProgramAdapter(
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pProjection,
		shared_ptr<const PREPARED_DOCUMENT> pPrepared,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation,
		string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Stage_ReconstructedDiagnostic
	bool_t Stage_ReconstructedDiagnostic(
		shared_ptr<const EFFECT_RECONSTRUCTED_SELECTED_FRAME> pFrame, string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Bind_ModelCueAnchorProvider 내부 람다
	bool_t Collect_ModelCueAnchorWorlds(
		f32_t fSampleTimeSeconds,
		const float4x4_t& RootWorld,
		unordered_map<string, float4x4_t>& InOutAnchorWorlds,
		string& strOutError);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Use_ExternalModelCueAnchors
	// enabled 값을 m_bModelCueRenderingEnabled에 기록한다.
	void Set_ModelCueRenderingEnabled(bool_t enabled)
	{
		m_bModelCueRenderingEnabled = enabled;
		if (!enabled)
		{
			Reset_ModelCueAfterimages();
		}
	}
	using AFTERIMAGE_OWNER_PROVIDER = function<bool_t(uint32_t, bool_t, vector<CSkeletalAfterimage::MODEL_VIEW>&)>;
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_AfterimageOwnerProvider
	// provider의 내용을 m_AfterimageOwnerProvider로 이동해 보관한다.
	void Set_AfterimageOwnerProvider(AFTERIMAGE_OWNER_PROVIDER provider)
	{
		m_AfterimageOwnerProvider = std::move(provider);
		Reset_ModelCueAfterimages();
	}
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_RenderGroups
	bool_t Has_NonBlendModelCues() const;
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_RenderGroups
	bool_t Has_ShadowModelCues(const EFFECT_EVALUATED_FRAME& Frame) const;
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Render_Shadow
	HRESULT Render_ShadowModelCues(const EFFECT_EVALUATED_FRAME& Frame);
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render (반환값을 bHasWorldMarks에 저장)
	bool_t Has_WorldMarkElements() const;
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Submit_RenderGroups
	bool_t Has_ActiveSceneBackdrop(const EFFECT_EVALUATED_FRAME& Frame) const;
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Render_NonBlendModelCues
	HRESULT Render_NonBlendModelCues(const EFFECT_EVALUATED_FRAME& Frame);
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render (반환값을 hWorldMarkResult에 저장)
	HRESULT Render_WorldMarks(const EFFECT_EVALUATED_FRAME& Frame, uint64_t iSubmissionSerial = 0u);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Render
	HRESULT Render(const EFFECT_EVALUATED_FRAME& Frame, uint64_t iSubmissionSerial = 0u);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Render
	HRESULT Render_ReconstructedDiagnostic(const float4x4_t& RootWorld, RECONSTRUCTED_DIAGNOSTIC_SOLO eSolo);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Select_OccurrenceElement
	bool_t Select_OccurrenceElement(string_view elementId, string& status);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_SubmissionElementSet
	bool_t Set_SubmissionElementSet(vector<string> elementIds, string& error);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_PreviewSubmissionIsolation
	bool_t Set_PreviewSubmissionIsolation(const EFFECT_PREVIEW_SUBMISSION_ISOLATION& Isolation, string& strOutError);
	// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Clear
	void Reset_PreviewSubmissionIsolation();
	// 소유 객체의 m_PreviewSubmissionIsolation에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectObject::Should_SubmitPreviewElement(Effect_Object.cpp)
	const EFFECT_PREVIEW_SUBMISSION_ISOLATION& Get_PreviewSubmissionIsolation() const
	{
		return m_PreviewSubmissionIsolation;
	}
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Set_BloomIntensity
	bool_t Set_BloomIntensity(f32_t value, string& error);
	// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Bind_BloomInputs (반환값을 intensity에 저장)
	// m_BloomIntensityOverride.value_or에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	f32_t Get_BloomIntensity() const;
	// 대표 호출 위치 · Effect_Object.cpp의 CEffectObject::Reset
	void Reset_ModelCueAfterimages();
	void Clear();
	// 소유 객체의 m_strStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffectObject::Render(Effect_Object.cpp)
	const string& Get_Status() const
	{
		return m_strStatus;
	}
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Complete_RenderResult
	// 현재 m_bLastRenderFailureObjectLocal 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_LastRenderFailureObjectLocal() const
	{
		return m_bLastRenderFailureObjectLocal;
	}
	// 소유 객체의 m_LastRenderSubmissionStats에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 위치 · CEffectObject::Get_LastRenderSubmissionStats(Effect_Object.h).
	const EFFECT_GPU_RENDER_SUBMISSION_STATS& Get_LastRenderSubmissionStats() const
	{
		return m_LastRenderSubmissionStats;
	}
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
	// 호출 위치 · Effect_Object.h의 CEffectObject::Get_RendererReconstructedRuntimeProgram
	// m_ReconstructedRuntimeBoundary.Get_Program에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PROGRAM> Get_ReconstructedRuntimeProgram() const
	{
		return m_ReconstructedRuntimeBoundary.Get_Program();
	}

private:
	struct PREWARM_ASSET_CACHE;
	struct RECONSTRUCTED_DIAGNOSTIC_COMPOSITE;

	// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Stage_Document
	// CaptureView의 값을 출력 참조 OutCapture로 옮긴다.
	bool_t Capture_StartingSceneTarget(
		const wchar_t* targetTag, ComPtr<ID3D11ShaderResourceView>& OutCapture, string& strOutError) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Stage_Prepared
	// pPrepared의 ResourceDocument·iCatalogRevision·iMaterialProgramRegistryGeneration 값을 입력으로 사용한다.
	bool_t Stage_PreparedInternal(
		const EFFECT_DOCUMENT_DESC& Document, shared_ptr<const PREPARED_DOCUMENT> pPrepared, string& strOutError);
	// 대표 호출 위치 · Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument
	// Staged의 값을 출력 참조 OutResource로 옮긴다.
	HRESULT Stage_ElementResource(
		const EFFECT_ELEMENT_DESC& Element,
		ELEMENT_RESOURCE& OutResource,
		string& strOutError,
		PREWARM_ASSET_CACHE* pSharedAssets = nullptr,
		f32_t fModelPreScale = 1.f) const;
	// 호출 위치 · Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_ElementResource
	bool_t Stage_AuthoredMaterialExecution(
		const EFFECT_ELEMENT_DESC& Element,
		ELEMENT_RESOURCE& InOutResource,
		string& strOutError,
		PREWARM_ASSET_CACHE* pSharedAssets = nullptr) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_VisualProgramAdapter
	bool_t Capture_MaterialExecutionLane(
		ELEMENT_RESOURCE& InOutResource,
		size_t iLane,
		string strAssetId,
		string strRole,
		string strSourceChannel,
		EFFECT_TEXTURE_COLOR_SPACE eColorSpace,
		const ComPtr<ID3D11SamplerState>& pSampler,
		string& strOutError) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_Catalog.cpp의 CEffectDocumentRenderer::Bake_ReconstructedMaterialExecutionSnapshots (Resource에 ResourceIt->second 전달)
	// Staged의 값을 출력 참조 OutSnapshot로 옮긴다.
	bool_t Build_MaterialExecutionSnapshot(
		const EFFECT_ELEMENT_DESC& Element,
		const ELEMENT_RESOURCE& Resource,
		EFFECT_MATERIAL_EXECUTION_DESC& OutSnapshot,
		string& strOutError) const;
	// 호출 위치 · Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument
	bool_t Stage_VisualProgramAdapter(
		const EFFECT_VISUAL_PROGRAM_ROW& Row,
		const EFFECT_ELEMENT_DESC& Element,
		ELEMENT_RESOURCE& InOutResource,
		string& strOutError,
		PREWARM_ASSET_CACHE* pSharedAssets = nullptr) const;
	// 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_ModelCues
	HRESULT Bind_ModelCueNativeMaterial(
		const EFFECT_MODEL_CUE_DESC& Cue, const ELEMENT_RESOURCE& Resource, f32_t fLocalTimeSeconds);
	// 호출 위치 · Effect_DocumentRenderer_PreparedDocument.cpp의 CEffectDocumentRenderer::Build_PreparedDocument
	HRESULT Stage_ModelCueResource(
		const EFFECT_MODEL_CUE_DESC& Cue,
		MODEL_CUE_RESOURCE& OutResource,
		string& strOutError,
		PREWARM_ASSET_CACHE* pSharedAssets = nullptr) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Stage_Document
	bool_t Build_PreparedDocument(
		uint64_t iCatalogRevision,
		const string& strEffectAssetId,
		const EFFECT_DOCUMENT_DESC& Document,
		PREWARM_ASSET_CACHE* pSharedAssets,
		shared_ptr<const PREPARED_DOCUMENT>& OutPrepared,
		string& strOutError,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation = nullptr,
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProgramProjection = nullptr,
		shared_ptr<const EFFECT_DOCUMENT_DESC> pImmutableDocument = nullptr,
		shared_ptr<const CEffectMaterialProgramRegistry> pMaterialProgramRegistry = nullptr) const;
	// Build_PreparedDocument가 맞춘 emitter와 Element로 재질 자원을 준비한다. pPreparation과 캐시는 호출 중에만 빌린다.
	// 처리할 재질이 없는 성공은 bOutStaged가 false다. 오류는 strOutError에 남겨 문서 교체를 중단시킨다.
	bool_t Stage_ReconstructedMaterialEvaluator(
		const EFFECT_RUNTIME_PROGRAM_EMITTER& Emitter,
		const EFFECT_ELEMENT_DESC& Element,
		const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION* pPreparation,
		PREWARM_ASSET_CACHE* pSharedAssets,
		ELEMENT_RESOURCE& Resource,
		bool_t& bOutStaged,
		string& strOutError) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Stage_PreparedInternal
	// Staged의 값을 출력 참조 OutResources로 옮긴다.
	bool_t Clone_ModelCueResources(
		const PREPARED_DOCUMENT& Prepared,
		unordered_map<string, MODEL_CUE_RESOURCE>& OutResources,
		string& strOutError) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Stage_Document
	bool_t Validate_PreparedInstanceBuffers(
		const EFFECT_DOCUMENT_DESC& Document, const PREPARED_DOCUMENT& Prepared, string& strOutError) const;
	// 호출 위치 · Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_ElementResource
	// Staged의 값을 출력 참조 OutSRV로 옮긴다.
	HRESULT Load_Texture(
		const string& strAssetId,
		ComPtr<ID3D11ShaderResourceView>& OutSRV,
		PREWARM_ASSET_CACHE* pSharedAssets = nullptr) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_ResourceStaging.cpp의 CEffectDocumentRenderer::Stage_ElementResource
	// Staged의 값을 출력 참조 OutSRV로 옮긴다.
	HRESULT Load_SourceTexture(
		const EFFECT_NAMED_TEXTURE_DESC& Texture,
		ComPtr<ID3D11ShaderResourceView>& OutSRV,
		PREWARM_ASSET_CACHE* pSharedAssets = nullptr) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Mesh
	HRESULT Bind_Common(
		const shared_ptr<Engine::CShader>& pShader,
		const EFFECT_EVALUATED_ELEMENT& Element,
		const ELEMENT_RESOURCE& Resource,
		f32_t fAlphaScale = 1.f,
		const EFFECT_MATERIAL_DESC* pMaterialOverride = nullptr,
		const EFFECT_SHADER_PROGRAM_DESC* pShaderProgram = nullptr);
	// 대표 호출 위치 · Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_Trails
	// pShaderProgram의 eCarrier 값을 입력으로 사용한다.
	HRESULT Bind_Common(
		const shared_ptr<Engine::CShader>& pShader,
		const EFFECT_ELEMENT_DESC& Element,
		const EFFECT_COLOR_DESC& Color,
		f32_t fLocalTimeSeconds,
		f32_t fNormalizedLife,
		const ELEMENT_RESOURCE& Resource,
		f32_t fAlphaScale = 1.f,
		const EFFECT_MATERIAL_DESC* pMaterialOverride = nullptr,
		const EFFECT_SHADER_PROGRAM_DESC* pShaderProgram = nullptr);
	// 대표 호출 위치 · Effect_DocumentRenderer_MaterialBinding.cpp의 CEffectDocumentRenderer::Bind_Common
	// pShaderProgram의 eCarrier·eFamily·iFirstProfile 값을 입력으로 사용한다.
	HRESULT Bind_MaterialInputs(
		const shared_ptr<Engine::CShader>& pShader,
		const EFFECT_ELEMENT_DESC& Element,
		const EFFECT_COLOR_DESC& Color,
		f32_t fLocalTimeSeconds,
		f32_t fNormalizedLife,
		const ELEMENT_RESOURCE& Resource,
		f32_t fAlphaScale = 1.f,
		const EFFECT_MATERIAL_DESC* pMaterialOverride = nullptr,
		const EFFECT_SHADER_PROGRAM_DESC* pShaderProgram = nullptr);
	// 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_CompositionPhase (반환값을 hElementResult에 저장)
	HRESULT Render_Element(const EFFECT_EVALUATED_ELEMENT& Element, const ELEMENT_RESOURCE& Resource);
	// 대표 호출 위치 · Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Mesh (eCarrier에 EFFECT_SHADER_CARRIER::MESH 전달)
	shared_ptr<Engine::CShader> Resolve_DrawShader(
		const ELEMENT_RESOURCE& Resource,
		EFFECT_SHADER_CARRIER eCarrier,
		const EFFECT_SHADER_PROGRAM_DESC*& pOutProgram) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_AfterImages
	HRESULT Render_Mesh(
		const EFFECT_EVALUATED_ELEMENT& Element,
		const ELEMENT_RESOURCE& Resource,
		f32_t fAlphaScale = 1.f,
		const float4x4_t* pWorldOverride = nullptr,
		const float4_t* pDynamicParameter = nullptr,
		const EFFECT_SUBUV_FRAME_DESC* pSubUVOverride = nullptr,
		const EFFECT_MATERIAL_DESC* pMaterialOverride = nullptr,
		uint32_t iSourceMaterialIndex = UINT32_MAX,
		span<const EFFECT_NATIVE_MESH_INSTANCE> Instances = {},
		uint32_t iInstanceByteOffset = 0u,
		uint32_t iOrderedGeometryHandle = UINT32_MAX);
	// 대표 호출 위치 · Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_Particles
	void Apply_StartingCaptureCameraFraming(
		const EFFECT_EVALUATED_FRAME& Frame,
		const EFFECT_EVALUATED_PARTICLE& Particle,
		const Engine::CModel& Model,
		float4x4_t& World);
	// 호출 위치 · Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_Particles (반환값을 hNativeBatch에 저장)
	HRESULT Try_RenderNativeMeshParticles(
		const EFFECT_EVALUATED_FRAME& Frame,
		span<const EFFECT_EVALUATED_PARTICLE> Particles,
		const ELEMENT_RESOURCE& Resource,
		bool_t& bOutHandled);
	// 대표 호출 위치 · Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_AfterImages (fAlphaScale에 AfterImage.fAlpha 전달)
	HRESULT Render_Rect(
		const EFFECT_EVALUATED_ELEMENT& Element,
		const ELEMENT_RESOURCE& Resource,
		f32_t fAlphaScale = 1.f,
		const float4x4_t* pWorldOverride = nullptr);
	// 호출 위치 · Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Element
	HRESULT Render_Decal(const EFFECT_EVALUATED_ELEMENT& Element, const ELEMENT_RESOURCE& Resource);
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_CompositionPhase
	HRESULT Render_Particles(const EFFECT_EVALUATED_FRAME& Frame, span<const EFFECT_EVALUATED_PARTICLE> Particles);
	// 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_CompositionPhase
	HRESULT Render_Trails(const EFFECT_EVALUATED_FRAME& Frame, span<const EFFECT_EVALUATED_TRAIL> Trails);
	// 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_CompositionPhase
	HRESULT Render_AfterImages(
		const EFFECT_EVALUATED_FRAME& Frame, span<const EFFECT_EVALUATED_AFTERIMAGE> AfterImages);
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_ModelCues (Resource에 Resource->second 전달)
	bool_t Sample_ModelCuePose(
		const EFFECT_MODEL_CUE_DESC& Cue,
		MODEL_CUE_RESOURCE& Resource,
		f32_t fSampleTimeSeconds,
		const float4x4_t& RootWorld,
		float4x4_t& OutWorld,
		string& strOutError);
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_ModelCues
	HRESULT Apply_ModelCueSourceMaterialTracks(
		const EFFECT_MODEL_CUE_DESC& Cue, Engine::CModel& Model, f32_t fLocalTime);
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_CompositionPhase
	HRESULT Render_ModelCues(const EFFECT_EVALUATED_FRAME& Frame, bool_t bNonBlendSurfaceOnly);
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render (ePhase에 EFFECT_COMPOSITION_LAYER::NORMAL 전달)
	HRESULT Render_CompositionPhase(
		const EFFECT_EVALUATED_FRAME& Frame,
		EFFECT_COMPOSITION_LAYER ePhase,
		bool_t bBeginSubmission,
		bool_t bFinalizeSubmission,
		uint64_t iSubmissionSerial);
	// 대표 호출 위치 · Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Mesh
	HRESULT Fail_RenderOperation(string strOperation, HRESULT hResult = E_FAIL, bool_t bObjectLocal = false);
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
	void Record_TestMaterialBinding();
	void Record_TestSamplerBinding();
	void Record_TestShaderPassApplication();
	void Record_TestGeometryUpload();
	void Record_TestTrailGeometryUpload(span<const Engine::VTXEFFECT_TRAIL> Vertices);
	void Record_TestVIBufferBinding();
	void Record_TestDrawSelection(EFFECT_GPU_RENDER_CARRIER eCarrier, uint32_t iSelectedPassIndex);
	void Record_TestCompiledAdapterPipelineValidation();
	void Record_TestIssuedDraw(const float4x4_t& World);
	void Record_TestIssuedDraw(span<const Engine::VTXEFFECT_PARTICLE> Instances);
	void Record_TestIssuedDraw(span<const Engine::VTXEFFECT_TRAIL> Vertices);
#endif
	// 대표 호출 위치 · Effect_DocumentRenderer_Geometry.cpp의 CEffectDocumentRenderer::Render_Mesh (eProfile에 Material.eRenderProfile 전달)
	uint32_t Select_Pass(EFFECT_RENDER_PROFILE eProfile) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_Particles.cpp의 CEffectDocumentRenderer::Render_Trails (반환값을 pResource에 저장)
	const ELEMENT_RESOURCE* Find_Resource(const string& strElementId) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_CompositionPhase
	bool_t Should_SubmitPreviewOccurrence(const EFFECT_ELEMENT_DESC& Element, EFFECT_GPU_RENDER_FAMILY eFamily) const;
	// 대표 호출 위치 · Effect_DocumentRenderer_Rendering.cpp의 CEffectDocumentRenderer::Render_ModelCues
	HRESULT Bind_BloomInputs(const shared_ptr<Engine::CShader>& shader);
	const EFFECT_DOCUMENT_DESC& Get_StagedDocument() const;

private:
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	optional<f32_t> m_BloomIntensityOverride;
	EFFECT_DOCUMENT_DESC m_Document;
	shared_ptr<const PREPARED_DOCUMENT> m_pPreparedDocument;
	unique_ptr<RECONSTRUCTED_DIAGNOSTIC_COMPOSITE> m_pReconstructedDiagnostic;
	CEffectReconstructedRuntimeBoundary m_ReconstructedRuntimeBoundary;
	unordered_map<string, MODEL_CUE_RESOURCE> m_ModelCueResources;
	bool_t m_bModelCueRenderingEnabled = true;
	AFTERIMAGE_OWNER_PROVIDER m_AfterimageOwnerProvider;
	array<shared_ptr<Engine::CShader>, EFFECT_SHADER_PROGRAMS.size()> m_ShaderPrograms;
	shared_ptr<Engine::CShader> m_pMeshShader;
	shared_ptr<Engine::CShader> m_pAnimatedModelShader;
	shared_ptr<Engine::CShader> m_pNativeScreenPostShader;
	shared_ptr<Engine::CShader> m_pRectShader;
	shared_ptr<Engine::CShader> m_pParticleShader;
	shared_ptr<Engine::CShader> m_pTrailShader;
	shared_ptr<Engine::CShader> m_pDecalShader;
	shared_ptr<Engine::CVIBuffer_Rect> m_pRect;
	shared_ptr<Engine::CVIBuffer_ParticleRect> m_pParticleBuffer;
	shared_ptr<Engine::CVIBuffer_DynamicTrail> m_pTrailBuffer;
	/* Frame evaluation keeps its own vectors alive, but the renderer used to
	   allocate three additional transient vectors for every active particle or
	   trail occurrence.  One renderer instance is consumed serially, so retain
	   these capacities across frames without changing draw order or payloads. */
	vector<Engine::VTXEFFECT_PARTICLE> m_ParticleInstanceScratch;
	vector<EFFECT_NATIVE_MESH_INSTANCE> m_NativeMeshInstanceScratch;
	vector<uint32_t> m_NativeMeshPassScratch;
	ComPtr<ID3D11Buffer> m_pNativeMeshInstanceBuffer;
	uint32_t m_iNativeMeshInstanceCapacity = 0u;
	vector<EFFECT_EVALUATED_TRAIL_POINT> m_TrailPointScratch;
	vector<Engine::VTXEFFECT_TRAIL> m_TrailVertexScratch;
	vector<uint32_t> m_TrailIndexScratch;
	// Per playback occurrence; never retained by the shared prepared-resource cache.
	bool_t m_bScreenPostCaptureAllowed = true;
	f32_t m_fScreenPostPlaybackEndSeconds = 0.f;
	unordered_map<string, shared_ptr<EFFECT_SCENE_CAPTURE_STATE>> m_ScreenPostCaptures;
	ComPtr<ID3D11ShaderResourceView> m_pStartingSceneCapture;
	ComPtr<ID3D11ShaderResourceView> m_pStartingSceneBloomCapture;
	ComPtr<ID3D11ShaderResourceView> m_pWhiteTexture;
	ComPtr<ID3D11ShaderResourceView> m_pBlackTexture;
	bool_t m_bReconstructedSourceRuntimeActive = false;
	bool_t m_bSourceVisualProgramActive = false;
	EFFECT_PREVIEW_SUBMISSION_ISOLATION m_PreviewSubmissionIsolation;
	bool_t m_bOccurrenceElementSelected = false;
	EFFECT_GPU_RENDER_SUBMISSION_STATS m_LastRenderSubmissionStats;
	float4_t m_vSourceActorPosition{};
	f32_t m_fSourceTrackSampleSeconds = 0.f;
	bool_t m_bWorldMarkSubmissionPending = false;
	uint64_t m_iWorldMarkSubmissionSerial = 0u;
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
	EFFECT_GPU_RENDER_OCCURRENCE_STATS* m_pActiveOccurrenceStats = nullptr;
	uint64_t m_iTestIssuedDrawOrdinal = 0u;
#endif
	string m_strStatus;
	uint64_t m_iStatusEvaluated = (numeric_limits<uint64_t>::max)();
	uint64_t m_iStatusActive = (numeric_limits<uint64_t>::max)();
	uint64_t m_iStatusSubmitted = (numeric_limits<uint64_t>::max)();
	uint64_t m_iStatusSuppressed = (numeric_limits<uint64_t>::max)();
	string m_strRenderFailureDetail;
	bool_t m_bLastRenderFailureObjectLocal = false;

public:
	CEffectDocumentRenderer(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	~CEffectDocumentRenderer();
	// 대표 호출 위치 · Effect_DocumentRenderer_Staging.cpp의 CEffectDocumentRenderer::Stage_ReconstructedDiagnostic
	HRESULT Initialize();
};

NS_END
