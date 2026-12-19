#include "Effect_DocumentRenderer_Internal.h"
#include "Client_StdDefines.h"
#include "Effect_ArtistMaterial.h"
#include "GameInstance.h"
#include "Presentation_Manager.h"
#include "Profiler.h"
#include "Shader.h"
#include "VIBuffer_DynamicTrail.h"
#include "VIBuffer_ParticleRect.h"
#include <d3d11sdklayers.h>
#include <bit>
#include <cctype>
#include <cstring>
#include "Model.h"
#include "Engine_RenderTypes.h"
#include "VIBuffer_Rect.h"

static constexpr size_t WARLORD_GUARDIAN_LIGHT_CAPACITY = 80u;

// native1122/1123의 고정 shader packet만 고른다. 장면/맵의 원본 조명 목록은 바꾸지 않는다.
// 80개 이하는 기존 scene→transient 순서 그대로이고, 초과 때만 방패 owner에 기여하는 빛을 우선한다.
// 포인터는 이번 직렬 Render 호출 중의 차용이며 다음 frame이나 목록 교체 뒤 보관하지 않는다.
// 호출 위치 · CEffectDocumentRenderer::Bind_MaterialInputs
static bool Select_WarlordGuardianLights(
	const span<const Engine::LIGHT_DESC> Scene,
	const span<const Engine::LIGHT_DESC> Transient,
	const float4_t& SourceActorPosition,
	array<const Engine::LIGHT_DESC*, WARLORD_GUARDIAN_LIGHT_CAPACITY>& Selected,
	size_t& Count)
{
	Count = 0u;

	if (Scene.size() <= Selected.size() && Transient.size() <= Selected.size() - Scene.size())
	{
		for (const auto& Light : Scene)
		{
			Selected[Count++] = &Light;
		}

		for (const auto& Light : Transient)
		{
			Selected[Count++] = &Light;
		}

		return true;
	}

	// renderer의 actor 원점은 UE cm(X,-Z,Y)다. Light의 Client m와 비교하려면 역변환이 필요하다.
	const double Owner[3] = {SourceActorPosition.x * .01, SourceActorPosition.z * .01, -SourceActorPosition.y * .01};

	if (!std::all_of(
			std::begin(Owner),
			std::end(Owner),
			[](double Value)
			{
				return std::isfinite(Value);
			}))
	{
		return false;
	}

	// Select_WarlordGuardianLights의 Ranked에서 Light, Influence를 함께 보관한다.
	struct CANDIDATE
	{
		const Engine::LIGHT_DESC* Light = nullptr;
		double Influence = 0., DistanceSquared = 0.;
		size_t Ordinal = 0u;
		bool Directional = false;
	};
	array<CANDIDATE, WARLORD_GUARDIAN_LIGHT_CAPACITY> Ranked{};
	const auto Better = [](const CANDIDATE& Left, const CANDIDATE& Right)
	{
		if (Left.Directional != Right.Directional)
		{
			return Left.Directional;
		}

		if (Left.Influence != Right.Influence)
		{
			return Left.Influence > Right.Influence;
		}

		if (Left.DistanceSquared != Right.DistanceSquared)
		{
			return Left.DistanceSquared < Right.DistanceSquared;
		}

		return Left.Ordinal < Right.Ordinal;
	};
	size_t Ordinal = 0u;
	const auto Consider = [&](const Engine::LIGHT_DESC& Light) -> bool
	{
		CANDIDATE Row;
		Row.Light = &Light;
		Row.Ordinal = Ordinal++;
		Row.Directional = Light.eType == LIGHT::DIRECTIONAL;

		const double Intensity =
			(std::max)({double(Light.vDiffuse.x), double(Light.vDiffuse.y), double(Light.vDiffuse.z), 0.});

		Row.Influence = Intensity;

		if (!Row.Directional)
		{
			if (Light.eType != LIGHT::POINT && Light.eType != LIGHT::SPOT)
			{
				return false;
			}

			const double Delta[3] = {
				Light.vPosition.x - Owner[0],
				Light.vPosition.y - Owner[1],
				Light.vPosition.z - Owner[2]};

			Row.DistanceSquared = Delta[0] * Delta[0] + Delta[1] * Delta[1] + Delta[2] * Delta[2];

			// 판단 1. Row.DistanceSquared가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(Row.DistanceSquared) || !std::isfinite(Light.fRange) || Light.fRange <= 0.f ||
				!std::isfinite(Light.fFalloffExponent) || Light.fFalloffExponent <= 0.f)
			{
				return false;
			}

			const double Distance = std::sqrt(Row.DistanceSquared);
			double Attenuation =
				std::pow(std::clamp((double(Light.fRange) - Distance) / Light.fRange, 0., 1.), Light.fFalloffExponent);

			if (Light.eType == LIGHT::SPOT)
			{
				const double LengthSquared = double(Light.vDirection.x) * Light.vDirection.x +
											 double(Light.vDirection.y) * Light.vDirection.y +
											 double(Light.vDirection.z) * Light.vDirection.z;

				if (!std::isfinite(LengthSquared) || LengthSquared <= 1.e-12 || !std::isfinite(Light.fSpotInnerCos) ||
					!std::isfinite(Light.fSpotOuterCos))
				{
					return false;
				}

				// shader와 같은 cone 감쇠를 owner에서 추정한다. 실제 각 pixel의 BRDF/감쇠는 shader가 유지한다.
				const double Cosine = Distance > 1.e-6
										  ? -(Delta[0] * Light.vDirection.x + Delta[1] * Light.vDirection.y +
											  Delta[2] * Light.vDirection.z) /
												(Distance * std::sqrt(LengthSquared))
										  : 1.;
				const double Cone = std::clamp(
					(Cosine - Light.fSpotOuterCos) /
						(std::max)(double(Light.fSpotInnerCos) - Light.fSpotOuterCos, .0001),
					0.,
					1.);

				Attenuation *= Cone * Cone;
			}

			Row.Influence *= Attenuation;
		}

		if (!std::isfinite(Row.Influence))
		{
			return false;
		}

		size_t Position = 0u;

		while (Position < Count && !Better(Row, Ranked[Position]))
		{
			++Position;
		}

		if (Position == Ranked.size())
		{
			return true;
		}

		const size_t NewCount = (std::min)(Count + 1u, Ranked.size());

		for (size_t i = NewCount - 1u; i > Position; --i)
		{
			Ranked[i] = Ranked[i - 1u];
		}

		Ranked[Position] = Row;
		Count = NewCount;
		return true;
	};

	for (const auto& Light : Scene)
	{
		if (!Consider(Light))
		{
			return false;
		}
	}

	for (const auto& Light : Transient)
	{
		if (!Consider(Light))
		{
			return false;
		}
	}

	// 선정 뒤에는 원래 목록 순서로 bind하여 동점뿐 아니라 누적 연산 순서도 매번 일정하게 유지한다.
	std::sort(
		Ranked.begin(),
		Ranked.begin() + Count,
		[](const CANDIDATE& Left, const CANDIDATE& Right)
		{
			return Left.Ordinal < Right.Ordinal;
		});

	for (size_t i = 0u; i < Count; ++i)
	{
		Selected[i] = Ranked[i].Light;
	}

	return true;
}

NS_BEGIN(Client)
// 호출 위치 · CEffectDocumentRenderer::Bind_Common
// FAILED(hResult) 조건을 만족하는 경우 hResult를 반환한다. 그 밖에는 E_FAIL를 반환한다.
HRESULT CEffectDocumentRenderer::Fail_RenderOperation(
	string strOperation, const HRESULT hResult, const bool_t bObjectLocal)
{
	if (m_strRenderFailureDetail.empty())
	{
		m_strRenderFailureDetail = std::move(strOperation);
	}

	m_bLastRenderFailureObjectLocal = m_bLastRenderFailureObjectLocal || bObjectLocal;

	return FAILED(hResult) ? hResult : E_FAIL;
}

// 직접 호출 · CEffectDocumentRenderer::Render_Decal(Effect_DocumentRenderer_Geometry.cpp)
// eProfile의 EFFECT_RENDER_PROFILE::OPAQUE_BACK_DEPTH_WRITE 분기는 0u로 대응한다. 별도 분기가 없는 값은 UINT32_MAX를 반환한다.
uint32_t CEffectDocumentRenderer::Select_Pass(const EFFECT_RENDER_PROFILE eProfile) const
{
	switch (eProfile)
	{
	case EFFECT_RENDER_PROFILE::OPAQUE_BACK_DEPTH_WRITE:
		return 0u;
	case EFFECT_RENDER_PROFILE::ALPHA_TWO_SIDED_DEPTH_READ:
		return 1u;
	case EFFECT_RENDER_PROFILE::ADDITIVE_TWO_SIDED_DEPTH_READ:
		return 2u;
	case EFFECT_RENDER_PROFILE::ALPHA_ONE_SIDED_DEPTH_READ:
		return 3u;
	case EFFECT_RENDER_PROFILE::ADDITIVE_ONE_SIDED_DEPTH_READ:
		return 4u;
	case EFFECT_RENDER_PROFILE::MULTIPLY_ONE_SIDED_DEPTH_READ:
		return 5u;
	case EFFECT_RENDER_PROFILE::END:
	default:
		return UINT32_MAX;
	}
}

// 직접 호출 · CEffectDocumentRenderer::Render_AfterImages(Effect_DocumentRenderer_Particles.cpp)
// strElementId를 키로 m_pPreparedDocument->ElementResources에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
const Client::CEffectDocumentRenderer::ELEMENT_RESOURCE* CEffectDocumentRenderer::Find_Resource(
	const string& strElementId) const
{
	// 판단 1. m_pPreparedDocument의 멤버 ElementResources에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pPreparedDocument)
	{
		return nullptr;
	}

	const auto Iterator = m_pPreparedDocument->ElementResources.find(strElementId);

	return Iterator == m_pPreparedDocument->ElementResources.end() ? nullptr : &Iterator->second;
}
NS_END

// 호출 위치 · CEffectDocumentRenderer::Bind_MaterialInputs
// m_pActiveOccurrenceStats가 null인 경우 이 단계에서 반환한다.
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
NS_BEGIN(Client)

void CEffectDocumentRenderer::Record_TestMaterialBinding()
{
	// 판단 1. m_pActiveOccurrenceStats의 멤버 iMaterialBindCount에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pActiveOccurrenceStats)
	{
		return;
	}

	++m_pActiveOccurrenceStats->iMaterialBindCount;
	/* Bind_MaterialInputs commits five standard SRVs and seven source SRVs.
	   Missing optional lanes are deliberately bound to typed white/black
	   resources, so every successful call has the same complete shader seam. */
	m_pActiveOccurrenceStats->iTextureSrvBindCount += 12u;
}

// 발생별 진단 통계가 활성인 동안 m_pActiveOccurrenceStats의 iSamplerBindCount를 한 번 올려 시험에서 제출 횟수를 확인하게 한다.
// 직접 호출 위치 · CEffectDocumentRenderer::Render_Decal(Effect_DocumentRenderer_Geometry.cpp), CEffectDocumentRenderer::Render_Mesh(Effect_DocumentRenderer_Geometry.cpp), CEffectDocumentRenderer::Render_Rect(Effect_DocumentRenderer_Geometry.cpp).
void CEffectDocumentRenderer::Record_TestSamplerBinding()
{
	// 판단 1. m_pActiveOccurrenceStats의 참조를 얻은 경우에만 멤버 iSamplerBindCount에 접근한다.
	if (nullptr != m_pActiveOccurrenceStats)
	{
		++m_pActiveOccurrenceStats->iSamplerBindCount;
	}
}

// 발생별 진단 통계가 활성인 동안 m_pActiveOccurrenceStats의 iShaderPassApplyCount를 한 번 올려 시험에서 제출 횟수를 확인하게 한다.
// 직접 호출 위치 · CEffectDocumentRenderer::Render_Decal(Effect_DocumentRenderer_Geometry.cpp), CEffectDocumentRenderer::Render_Mesh(Effect_DocumentRenderer_Geometry.cpp), CEffectDocumentRenderer::Render_Rect(Effect_DocumentRenderer_Geometry.cpp).
void CEffectDocumentRenderer::Record_TestShaderPassApplication()
{
	// 판단 1. m_pActiveOccurrenceStats의 참조를 얻은 경우에만 멤버 iShaderPassApplyCount에 접근한다.
	if (nullptr != m_pActiveOccurrenceStats)
	{
		++m_pActiveOccurrenceStats->iShaderPassApplyCount;
		/* CShader::Begin applies the selected Effect pass, including its compiled
		   LinearSampler state. RuntimeMaterialV2 may then replace that PS sampler;
		   its successful override is recorded independently below. */
		++m_pActiveOccurrenceStats->iSamplerBindCount;
	}
}

// 발생별 진단 통계가 활성인 동안 m_pActiveOccurrenceStats의 iGeometryUploadCount를 한 번 올려 시험에서 제출 횟수를 확인하게 한다.
// 직접 호출 위치 · CEffectDocumentRenderer::Render_Particles(Effect_DocumentRenderer_Particles.cpp), CEffectDocumentRenderer::Try_RenderNativeMeshParticles(Effect_DocumentRenderer_Particles.cpp).
void CEffectDocumentRenderer::Record_TestGeometryUpload()
{
	// 판단 1. m_pActiveOccurrenceStats의 참조를 얻은 경우에만 멤버 iGeometryUploadCount에 접근한다.
	if (nullptr != m_pActiveOccurrenceStats)
	{
		++m_pActiveOccurrenceStats->iGeometryUploadCount;
	}
}

// 발생별 통계가 활성인 동안 업로드한 트레일 정점 쌍의 폭을 측정해 최종 기하 진단에 기록한다.
// 직접 호출 위치 · CEffectDocumentRenderer::Render_Trails(Effect_DocumentRenderer_Particles.cpp).
void CEffectDocumentRenderer::Record_TestTrailGeometryUpload(const span<const Engine::VTXEFFECT_TRAIL> Vertices)
{
	// 판단 1. m_pActiveOccurrenceStats의 멤버 iGeometryUploadCount에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pActiveOccurrenceStats)
	{
		return;
	}

	++m_pActiveOccurrenceStats->iGeometryUploadCount;
	m_pActiveOccurrenceStats->iFinalTrailUploadedVertexCount += Vertices.size();

	for (size_t iVertex = 0u; iVertex + 1u < Vertices.size(); iVertex += 2u)
	{
		const float3_t& Left = Vertices[iVertex].vPosition;
		const float3_t& Right = Vertices[iVertex + 1u].vPosition;
		const float3_t Center = {(Left.x + Right.x) * 0.5f, (Left.y + Right.y) * 0.5f, (Left.z + Right.z) * 0.5f};
		const f32_t DeltaX = Right.x - Left.x;
		const f32_t DeltaY = Right.y - Left.y;
		const f32_t DeltaZ = Right.z - Left.z;
		const f32_t Width = std::sqrt(DeltaX * DeltaX + DeltaY * DeltaY + DeltaZ * DeltaZ);

		if (!m_pActiveOccurrenceStats->bHasFinalTrailPairCenter)
		{
			m_pActiveOccurrenceStats->vFinalTrailPairCenterMin = Center;
			m_pActiveOccurrenceStats->vFinalTrailPairCenterMax = Center;
			m_pActiveOccurrenceStats->fFinalTrailPairWidthMin = Width;
			m_pActiveOccurrenceStats->fFinalTrailPairWidthMax = Width;
			m_pActiveOccurrenceStats->bHasFinalTrailPairCenter = true;
			continue;
		}

		m_pActiveOccurrenceStats->vFinalTrailPairCenterMin.x =
			(std::min)(m_pActiveOccurrenceStats->vFinalTrailPairCenterMin.x, Center.x);
		m_pActiveOccurrenceStats->vFinalTrailPairCenterMin.y =
			(std::min)(m_pActiveOccurrenceStats->vFinalTrailPairCenterMin.y, Center.y);
		m_pActiveOccurrenceStats->vFinalTrailPairCenterMin.z =
			(std::min)(m_pActiveOccurrenceStats->vFinalTrailPairCenterMin.z, Center.z);
		m_pActiveOccurrenceStats->vFinalTrailPairCenterMax.x =
			(std::max)(m_pActiveOccurrenceStats->vFinalTrailPairCenterMax.x, Center.x);
		m_pActiveOccurrenceStats->vFinalTrailPairCenterMax.y =
			(std::max)(m_pActiveOccurrenceStats->vFinalTrailPairCenterMax.y, Center.y);
		m_pActiveOccurrenceStats->vFinalTrailPairCenterMax.z =
			(std::max)(m_pActiveOccurrenceStats->vFinalTrailPairCenterMax.z, Center.z);
		m_pActiveOccurrenceStats->fFinalTrailPairWidthMin =
			(std::min)(m_pActiveOccurrenceStats->fFinalTrailPairWidthMin, Width);
		m_pActiveOccurrenceStats->fFinalTrailPairWidthMax =
			(std::max)(m_pActiveOccurrenceStats->fFinalTrailPairWidthMax, Width);
	}
}

// 발생별 진단 통계가 활성인 동안 m_pActiveOccurrenceStats의 iVIBufferBindCount를 한 번 올려 시험에서 제출 횟수를 확인하게 한다.
// 직접 호출 위치 · CEffectDocumentRenderer::Render_Decal(Effect_DocumentRenderer_Geometry.cpp), CEffectDocumentRenderer::Render_Mesh(Effect_DocumentRenderer_Geometry.cpp), CEffectDocumentRenderer::Render_Rect(Effect_DocumentRenderer_Geometry.cpp).
void CEffectDocumentRenderer::Record_TestVIBufferBinding()
{
	// 판단 1. m_pActiveOccurrenceStats의 참조를 얻은 경우에만 멤버 iVIBufferBindCount에 접근한다.
	if (nullptr != m_pActiveOccurrenceStats)
	{
		++m_pActiveOccurrenceStats->iVIBufferBindCount;
	}
}

// 발생별 통계가 활성인 동안 선택한 그리기 방식을 기록하고 선택 횟수를 증가시킨다.
// 직접 호출 위치 · CEffectDocumentRenderer::Render_Decal(Effect_DocumentRenderer_Geometry.cpp), CEffectDocumentRenderer::Render_Mesh(Effect_DocumentRenderer_Geometry.cpp), CEffectDocumentRenderer::Render_Rect(Effect_DocumentRenderer_Geometry.cpp).
void CEffectDocumentRenderer::Record_TestDrawSelection(
	const EFFECT_GPU_RENDER_CARRIER eCarrier, const uint32_t iSelectedPassIndex)
{
	// 판단 1. m_pActiveOccurrenceStats의 멤버 iDrawSelectionCount에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pActiveOccurrenceStats)
	{
		return;
	}

	if (0u == m_pActiveOccurrenceStats->iDrawSelectionCount)
	{
		m_pActiveOccurrenceStats->eCarrier = eCarrier;
		m_pActiveOccurrenceStats->iSelectedPassIndex = iSelectedPassIndex;
	}
	else if (
		m_pActiveOccurrenceStats->eCarrier != eCarrier ||
		m_pActiveOccurrenceStats->iSelectedPassIndex != iSelectedPassIndex)
	{
		m_pActiveOccurrenceStats->bDrawSelectionDiverged = true;
	}

	if (EFFECT_GPU_RENDER_CARRIER::END == eCarrier || UINT32_MAX == iSelectedPassIndex)
	{
		m_pActiveOccurrenceStats->bDrawSelectionDiverged = true;
	}

	++m_pActiveOccurrenceStats->iDrawSelectionCount;
}

// 발생별 진단 통계가 활성인 동안 m_pActiveOccurrenceStats의 iCompiledAdapterPipelineValidationCount를 한 번 올려 시험에서 제출 횟수를 확인하게 한다.
// 직접 호출 위치 · CEffectDocumentRenderer::Render_Decal(Effect_DocumentRenderer_Geometry.cpp), CEffectDocumentRenderer::Render_Mesh(Effect_DocumentRenderer_Geometry.cpp), CEffectDocumentRenderer::Render_Particles(Effect_DocumentRenderer_Particles.cpp).
void CEffectDocumentRenderer::Record_TestCompiledAdapterPipelineValidation()
{
	// 판단 1. m_pActiveOccurrenceStats의 참조를 얻은 경우에만 멤버 iCompiledAdapterPipelineValidationCount에 접근한다.
	if (nullptr != m_pActiveOccurrenceStats)
	{
		++m_pActiveOccurrenceStats->iCompiledAdapterPipelineValidationCount;
	}
}

NS_END

// 호출 위치 · CEffectDocumentRenderer::Record_TestIssuedDraw
// 실제 제출한 위치로 발생별 최소·최대 위치를 확장해 해당 그리기의 공간 범위를 기록한다.
static void Extend_SubmittedPosition(Client::EFFECT_GPU_RENDER_OCCURRENCE_STATS& Stats, const float3_t& Position)
{
	if (!Stats.bHasSubmittedPosition)
	{
		Stats.vSubmittedPositionMin = Position;
		Stats.vSubmittedPositionMax = Position;
		Stats.bHasSubmittedPosition = true;
		return;
	}

	Stats.vSubmittedPositionMin.x = (std::min)(Stats.vSubmittedPositionMin.x, Position.x);
	Stats.vSubmittedPositionMin.y = (std::min)(Stats.vSubmittedPositionMin.y, Position.y);
	Stats.vSubmittedPositionMin.z = (std::min)(Stats.vSubmittedPositionMin.z, Position.z);
	Stats.vSubmittedPositionMax.x = (std::max)(Stats.vSubmittedPositionMax.x, Position.x);
	Stats.vSubmittedPositionMax.y = (std::max)(Stats.vSubmittedPositionMax.y, Position.y);
	Stats.vSubmittedPositionMax.z = (std::max)(Stats.vSubmittedPositionMax.z, Position.z);
}

NS_BEGIN(Client)

// 발생별 통계가 활성인 동안 실제 그리기 제출과 월드 행렬의 위치 성분을 해당 발생에 기록한다.
void CEffectDocumentRenderer::Record_TestIssuedDraw(const float4x4_t& World)
{
	// 판단 1. m_pActiveOccurrenceStats의 멤버 iFirstIssuedDrawOrdinal에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pActiveOccurrenceStats)
	{
		return;
	}

	if (UINT64_MAX == m_pActiveOccurrenceStats->iFirstIssuedDrawOrdinal)
	{
		m_pActiveOccurrenceStats->iFirstIssuedDrawOrdinal = m_iTestIssuedDrawOrdinal;
	}

	++m_iTestIssuedDrawOrdinal;
	++m_pActiveOccurrenceStats->iVIBufferDrawCount;
	++m_pActiveOccurrenceStats->iIssuedDrawCallCount;

	if (!m_pActiveOccurrenceStats->bHasFirstSubmittedParticleWorld)
	{
		m_pActiveOccurrenceStats->FirstSubmittedParticleWorld = World;
		m_pActiveOccurrenceStats->bHasFirstSubmittedParticleWorld = true;
	}

	Extend_SubmittedPosition(*m_pActiveOccurrenceStats, {World._41, World._42, World._43});
}

// 인스턴스별 월드 행렬의 위치를 발생별 통계에 기록해 실제 제출된 위치를 추적한다.
void CEffectDocumentRenderer::Record_TestIssuedDraw(const span<const Engine::VTXEFFECT_PARTICLE> Instances)
{
	// 판단 1. m_pActiveOccurrenceStats의 멤버 iFirstIssuedDrawOrdinal에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pActiveOccurrenceStats)
	{
		return;
	}

	if (UINT64_MAX == m_pActiveOccurrenceStats->iFirstIssuedDrawOrdinal)
	{
		m_pActiveOccurrenceStats->iFirstIssuedDrawOrdinal = m_iTestIssuedDrawOrdinal;
	}

	++m_iTestIssuedDrawOrdinal;
	++m_pActiveOccurrenceStats->iVIBufferDrawCount;
	++m_pActiveOccurrenceStats->iIssuedDrawCallCount;

	for (const Engine::VTXEFFECT_PARTICLE& Instance : Instances)
	{
		if (!m_pActiveOccurrenceStats->bHasFirstSubmittedParticleWorld)
		{
			m_pActiveOccurrenceStats->FirstSubmittedParticleWorld = Instance.World;
			m_pActiveOccurrenceStats->bHasFirstSubmittedParticleWorld = true;
		}

		Extend_SubmittedPosition(
			*m_pActiveOccurrenceStats,
			{Instance.World._41, Instance.World._42, Instance.World._43});
	}
}

// 제출한 정점 위치를 발생별 통계에 기록한다. 활성 진단 대상이 없으면 상태를 바꾸지 않는다.
void CEffectDocumentRenderer::Record_TestIssuedDraw(const span<const Engine::VTXEFFECT_TRAIL> Vertices)
{
	// 판단 1. m_pActiveOccurrenceStats의 멤버 iFirstIssuedDrawOrdinal에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pActiveOccurrenceStats)
	{
		return;
	}

	if (UINT64_MAX == m_pActiveOccurrenceStats->iFirstIssuedDrawOrdinal)
	{
		m_pActiveOccurrenceStats->iFirstIssuedDrawOrdinal = m_iTestIssuedDrawOrdinal;
	}

	++m_iTestIssuedDrawOrdinal;
	++m_pActiveOccurrenceStats->iVIBufferDrawCount;
	++m_pActiveOccurrenceStats->iIssuedDrawCallCount;

	for (const Engine::VTXEFFECT_TRAIL& Vertex : Vertices)
	{
		Extend_SubmittedPosition(*m_pActiveOccurrenceStats, Vertex.vPosition);
	}
}

NS_END
#endif

NS_BEGIN(Client)
// 준비한 요소의 색상·로컬 시간·월드 정보와 선택한 재질 오버라이드를 상세 공통 셰이더 바인딩으로 전달한다.
// 직접 호출 위치 · CEffectDocumentRenderer::Render_Mesh(Effect_DocumentRenderer_Geometry.cpp), CEffectDocumentRenderer::Render_Trails(Effect_DocumentRenderer_Particles.cpp).
HRESULT CEffectDocumentRenderer::Bind_Common(
	const shared_ptr<Engine::CShader>& pShader,
	const EFFECT_EVALUATED_ELEMENT& Element,
	const ELEMENT_RESOURCE& Resource,
	const f32_t fAlphaScale,
	const EFFECT_MATERIAL_DESC* pMaterialOverride,
	const EFFECT_SHADER_PROGRAM_DESC* pShaderProgram)
{
	return Bind_Common(
		pShader,
		*Element.pElement,
		Element.Color,
		Element.fLocalTimeSeconds,
		Element.fNormalizedLife,
		Resource,
		fAlphaScale,
		pMaterialOverride,
		pShaderProgram);
}

// 셰이더가 없으면 실패 사유를 남긴다. 유효한 경우 전달된 자원·알파 배율·재질 정보로 공통 매개변수를 바인딩한다.
// 직접 호출 위치 · CEffectDocumentRenderer::Render_Particles(Effect_DocumentRenderer_Particles.cpp).
HRESULT CEffectDocumentRenderer::Bind_Common(
	const shared_ptr<Engine::CShader>& pShader,
	const EFFECT_ELEMENT_DESC& Element,
	const EFFECT_COLOR_DESC& Color,
	const f32_t fLocalTimeSeconds,
	const f32_t fNormalizedLife,
	const ELEMENT_RESOURCE& Resource,
	const f32_t fAlphaScale,
	const EFFECT_MATERIAL_DESC* pMaterialOverride,
	const EFFECT_SHADER_PROGRAM_DESC* pShaderProgram)
{
	// 판단 1. pShader의 멤버 Bind_Matrix에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pShader)
	{
		return Fail_RenderOperation("Common shader bind failed: shader is null.", E_POINTER);
	}

	HRESULT hResult = pShader->Bind_Matrix("g_ViewMatrix", CGameInstance::Get().Get_Transform(D3DTS::VIEW));

	if (FAILED(hResult))
	{
		return Fail_RenderOperation("Common shader bind failed: g_ViewMatrix.", hResult);
	}

	hResult = pShader->Bind_Matrix("g_ProjMatrix", CGameInstance::Get().Get_Transform(D3DTS::PROJ));

	if (FAILED(hResult))
	{
		return Fail_RenderOperation("Common shader bind failed: g_ProjMatrix.", hResult);
	}

	if ((nullptr != pShaderProgram && pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::PARTICLE))
	{
		const float4_t CameraPosition = *CGameInstance::Get().Get_CamPosition();
		hResult = pShader->Bind_RawValue("g_CameraPosition", &CameraPosition, sizeof(CameraPosition));

		if (FAILED(hResult))
		{
			return Fail_RenderOperation("Particle camera-position shader binding failed.", hResult);
		}
	}

	return Bind_MaterialInputs(
		pShader,
		Element,
		Color,
		fLocalTimeSeconds,
		fNormalizedLife,
		Resource,
		fAlphaScale,
		pMaterialOverride,
		pShaderProgram);
}

// 호출 위치 · CEffectDocumentRenderer::Bind_Common
HRESULT CEffectDocumentRenderer::Bind_MaterialInputs(
	const shared_ptr<Engine::CShader>& pShader,
	const EFFECT_ELEMENT_DESC& Element,
	const EFFECT_COLOR_DESC& Color,
	const f32_t fLocalTimeSeconds,
	const f32_t fNormalizedLife,
	const ELEMENT_RESOURCE& Resource,
	const f32_t fAlphaScale,
	const EFFECT_MATERIAL_DESC* pMaterialOverride,
	const EFFECT_SHADER_PROGRAM_DESC* pShaderProgram)
{
	// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Effect.Material.Bind");
	if (FAILED(Bind_BloomInputs(pShader)))
	{
		return E_FAIL;
	}

	const EFFECT_MATERIAL_DESC& Material = nullptr != pMaterialOverride ? *pMaterialOverride : Element.Material;

	if (nullptr == pShader)
	{
		return Fail_RenderOperation("Material bind failed: shader is null.", E_INVALIDARG);
	}

	HRESULT hFirstBindFailure = S_OK;
	const auto BindFailed = [&hFirstBindFailure](const HRESULT hResult)
	{
		// 판단 1. hResult의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 false를 반환한다.
		if (SUCCEEDED(hResult))
		{
			return false;
		}

		if (SUCCEEDED(hFirstBindFailure))
		{
			hFirstBindFailure = hResult;
		}

		return true;
	};
	array<float4_t, 32u> animatedArtistParameters;
	const auto* artistParameters = &Resource.ArtistSourceMaterialParameters;

	if (!Resource.ArtistMaterialTrackBindings.empty())
	{
		if (!Element.SourceTransformTrack)
		{
			return Fail_RenderOperation("Native material parameter track is unavailable.", E_INVALIDARG);
		}

		animatedArtistParameters = Resource.ArtistSourceMaterialParameters;

		if (!Apply_ArtistMaterialTrackSamples(
				*Element.SourceTransformTrack,
				Resource.ArtistMaterialTrackBindings,
				m_fSourceTrackSampleSeconds,
				animatedArtistParameters))
		{
			return Fail_RenderOperation("Native material parameter track sample is invalid.", E_INVALIDARG);
		}

		artistParameters = &animatedArtistParameters;
	}

	// Fixed decal/trail carriers share the admitted native parameter packet.
	const bool bKoukuFixedNative = nullptr == pShaderProgram &&
								   nullptr != Find_ArtistNativeCarrierProgram(Resource.iSourceMaterialProfile) &&
								   (pShader == m_pDecalShader || pShader == m_pTrailShader);

	if (bKoukuFixedNative)
	{
		if (BindFailed(pShader->Bind_RawValue(
				"g_ArtistSourceMaterialParameters",
				artistParameters->data(),
				sizeof(*artistParameters))) ||
			BindFailed(
				pShader->Bind_RawValue("g_ArtistSourceMaterialTime", &fLocalTimeSeconds, sizeof(fLocalTimeSeconds))))
		{
			return Fail_RenderOperation("Kouku native fixed-carrier parameter binding failed.", hFirstBindFailure);
		}

		if (Resource.bSourceRequiresSceneDepth &&
			BindFailed(CGameInstance::Get().Bind_RT_SRV(TEXT("Target_Depth"), pShader, "g_EffectSceneDepthTexture")))
		{
			return Fail_RenderOperation("Kouku fixed-carrier source depth is unavailable.", hFirstBindFailure);
		}

		if (Resource.bSourceRequiresSceneColor &&
			(BindFailed(
				 CGameInstance::Get()
					 .Bind_RT_SRV(TEXT("Target_EffectSceneColor"), pShader, "g_EffectSceneColorTexture")) ||
			 BindFailed(
				 CGameInstance::Get()
					 .Bind_RT_SRV(TEXT("Target_EffectSceneBloom"), pShader, "g_EffectSceneBloomTexture"))))
		{
			return Fail_RenderOperation("Kouku fixed-carrier source scene color is unavailable.", hFirstBindFailure);
		}

		if (pShader == m_pTrailShader)
		{
			// Native ribbon distortion projects source world centimeters once.
			const matrix_t SourceToClient =
				XMMatrixSet(.01f, 0.f, 0.f, 0.f, 0.f, 0.f, -.01f, 0.f, 0.f, .01f, 0.f, 0.f, 0.f, 0.f, 0.f, 1.f);
			float4x4_t SourceProjection;

			XMStoreFloat4x4(
				&SourceProjection,
				SourceToClient * XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::VIEW)) *
					XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::PROJ)));

			for (auto& Row : SourceProjection.m)
			{
				for (auto& Value : Row)
				{
					Value *= 100.f;
				}
			}

			if (BindFailed(pShader->Bind_Matrix("g_KoukuSourceProjection", &SourceProjection)))
			{
				return Fail_RenderOperation("Kouku ribbon source projection binding failed.", hFirstBindFailure);
			}
		}

		if (pShader == m_pDecalShader)
		{
			// Match the existing native model/mesh adapter: committed scene ambient;
			// UE skylight hemispheres have no scene owner and remain disabled.
			float4_t Ambient{0.f, 0.f, 0.f, 1.f};

			for (const auto& Light : CGameInstance::Get().Get_SceneLights())
			{
				if (Light.eType == LIGHT::DIRECTIONAL)
				{
					Ambient.x += Light.vAmbient.x;
					Ambient.y += Light.vAmbient.y;
					Ambient.z += Light.vAmbient.z;
				}
			}

			if (BindFailed(pShader->Bind_RawValue("g_KoukuDecalAmbient", &Ambient, sizeof(Ambient))))
			{
				return Fail_RenderOperation("Kouku decal ambient binding failed.", hFirstBindFailure);
			}
		}
	}

	const bool_t bGenericCarrierShader =
		nullptr != pShaderProgram && pShaderProgram->eFamily == EFFECT_SHADER_FAMILY::GENERIC;

	// The native ARTIST particle programs consume their source packet and
	// shared UV/color inputs, but never the generic material textures/effects.
	// Match the selected executable, not an authored native-profile flag: mesh
	// and fixed carriers continue to receive the complete common packet.
	const bool_t bNativeArtistParticle = nullptr != pShaderProgram &&
										 pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::PARTICLE &&
										 pShaderProgram->eFamily == EFFECT_SHADER_FAMILY::ARTIST &&
										 pShaderProgram == Get_EffectShaderProgram(Resource.iShaderProgramIndex) &&
										 Resource.iShaderProgramIndex < m_ShaderPrograms.size() &&
										 pShader == m_ShaderPrograms[Resource.iShaderProgramIndex] &&
										 Resource.iSourceMaterialProfile >= pShaderProgram->iFirstProfile &&
										 Resource.iSourceMaterialProfile <= pShaderProgram->iLastProfile;

	if ((nullptr != pShaderProgram && pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::MESH) ||
		(nullptr != pShaderProgram && pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::PARTICLE))
	{
		const auto BindNativePacket = [&](const char* pParameters, const char* pTime, const auto& Parameters)
		{
			return BindFailed(pShader->Bind_RawValue(
					   pParameters,
					   Parameters.data(),
					   static_cast<uint32_t>(sizeof(Parameters)))) ||
				   BindFailed(pShader->Bind_RawValue(pTime, &fLocalTimeSeconds, sizeof(fLocalTimeSeconds)));
		};
		bool NativeBindFailed = false;

		switch (pShaderProgram->eFamily)
		{
		case EFFECT_SHADER_FAMILY::GENERIC:
			break;
		case EFFECT_SHADER_FAMILY::DIMENSIONMASTER_Q:
			NativeBindFailed = BindNativePacket(
				"g_QSourceMaterialParameters",
				"g_QSourceMaterialTime",
				Resource.QSourceMaterialParameters);
			break;
		case EFFECT_SHADER_FAMILY::DIMENSIONMASTER_V:
		case EFFECT_SHADER_FAMILY::DIMENSIONMASTER_WR:
		case EFFECT_SHADER_FAMILY::DIMENSIONMASTER_SD:
			NativeBindFailed = BindNativePacket(
				"g_VSourceMaterialParameters",
				"g_VSourceMaterialTime",
				Resource.VSourceMaterialParameters);
			break;
		case EFFECT_SHADER_FAMILY::DIMENSIONMASTER_ALTV:
			NativeBindFailed = BindNativePacket(
				"g_ALTVSourceMaterialParameters",
				"g_ALTVSourceMaterialTime",
				Resource.ALTVSourceMaterialParameters);
			break;
		case EFFECT_SHADER_FAMILY::ARTIST:
		{
			NativeBindFailed =
				BindNativePacket("g_ArtistSourceMaterialParameters", "g_ArtistSourceMaterialTime", *artistParameters);

			if (nullptr != Find_ArtistNativeCarrierProgram(Resource.iSourceMaterialProfile))
			{
				float4_t SceneAmbient{0.f, 0.f, 0.f, 1.f};

				for (const auto& Light : CGameInstance::Get().Get_SceneLights())
				{
					if (Light.eType == LIGHT::DIRECTIONAL)
					{
						SceneAmbient.x += Light.vAmbient.x;
						SceneAmbient.y += Light.vAmbient.y;
						SceneAmbient.z += Light.vAmbient.z;
					}
				}

				if (Resource.iSourceMaterialProfile == 2893u && pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::MESH)
				{
					// Native lit paper exports material MRTs; this forward carrier
					// must receive direct lighting in addition to its RT0 ambient.
					array<float4_t, 16> Directions{}, Colors{};
					uint32_t Count = 0u;

					for (const auto& Light : CGameInstance::Get().Get_SceneLights())
					{
						if (Light.eType != LIGHT::DIRECTIONAL || Light.eReceiver == LIGHT_RECEIVER::SOURCE_CHARACTER)
						{
							continue;
						}

						if (Count == Directions.size())
						{
							NativeBindFailed = true;
							break;
						}

						// Client to UE source basis; source world/view use it too.
						Directions[Count] = {Light.vDirection.x, -Light.vDirection.z, Light.vDirection.y, 0.f};
						Colors[Count] = Light.vDiffuse;
						++Count;
					}

					NativeBindFailed =
						BindFailed(pShader->Bind_RawValue("g_KoukuDoveDirectionalCount", &Count, sizeof(Count))) ||
						NativeBindFailed;
					NativeBindFailed = BindFailed(pShader->Bind_RawValue(
										   "g_KoukuDoveDirectionalDirections",
										   Directions.data(),
										   sizeof(Directions))) ||
									   NativeBindFailed;
					NativeBindFailed =
						BindFailed(
							pShader->Bind_RawValue("g_KoukuDoveDirectionalColors", Colors.data(), sizeof(Colors))) ||
						NativeBindFailed;
				}

				NativeBindFailed =
					BindFailed(pShader->Bind_RawValue("g_KoukuSourceAmbient", &SceneAmbient, sizeof(SceneAmbient))) ||
					NativeBindFailed;
				NativeBindFailed = BindFailed(pShader->Bind_RawValue(
									   "g_KoukuSourceActorPosition",
									   &m_vSourceActorPosition,
									   sizeof(m_vSourceActorPosition))) ||
								   NativeBindFailed;

				// UE source world is centimeters in X,Z,-Y. Source clip W is
				// likewise centimeters, matching the native depth adapters.
				const matrix_t SourceToClient =
					XMMatrixSet(.01f, 0.f, 0.f, 0.f, 0.f, 0.f, -.01f, 0.f, 0.f, .01f, 0.f, 0.f, 0.f, 0.f, 0.f, 1.f);
				float4x4_t SourceProjection;

				XMStoreFloat4x4(
					&SourceProjection,
					SourceToClient * XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::VIEW)) *
						XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::PROJ)));

				for (auto& Row : SourceProjection.m)
				{
					for (auto& Value : Row)
					{
						Value *= 100.f;
					}
				}

				NativeBindFailed =
					BindFailed(pShader->Bind_Matrix("g_KoukuSourceProjection", &SourceProjection)) || NativeBindFailed;
			}

			break;
		}
		case EFFECT_SHADER_FAMILY::LANCE_MASTER:
		{
			NativeBindFailed = BindNativePacket(
				"g_LanceVASourceMaterialParameters",
				"g_LanceVASourceMaterialTime",
				Resource.LanceVASourceMaterialParameters);

			if (pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::MESH && Resource.iSourceMaterialProfile >= 782u &&
				Resource.iSourceMaterialProfile <= 800u)
			{
				// The authored ALT V static backdrop consumes the committed scene
				// ambient through the same native lighting input as model cues.
				float4_t SceneAmbient{};

				for (const auto& Light : CGameInstance::Get().Get_SceneLights())
				{
					if (Light.eType == LIGHT::DIRECTIONAL)
					{
						SceneAmbient.x += Light.vAmbient.x;
						SceneAmbient.y += Light.vAmbient.y;
						SceneAmbient.z += Light.vAmbient.z;
					}
				}

				NativeBindFailed =
					BindFailed(pShader->Bind_RawValue("g_LanceVAStaticAmbient", &SceneAmbient, sizeof(SceneAmbient))) ||
					NativeBindFailed;
			}

			break;
		}
		case EFFECT_SHADER_FAMILY::WARLORD:
		{
			NativeBindFailed = BindNativePacket(
				"g_WarlordSourceMaterialParameters",
				"g_WarlordSourceMaterialTime",
				Resource.VSourceMaterialParameters);
			float4_t SceneAmbient{0.f, 0.f, 0.f, 1.f};
			const float4_t NoHemisphere{};

			for (const auto& Light : CGameInstance::Get().Get_SceneLights())
			{
				if (Light.eType == LIGHT::DIRECTIONAL)
				{
					SceneAmbient.x += Light.vAmbient.x;
					SceneAmbient.y += Light.vAmbient.y;
					SceneAmbient.z += Light.vAmbient.z;
				}
			}

			NativeBindFailed =
				BindFailed(pShader->Bind_RawValue("g_WarlordSkyUpper", &NoHemisphere, sizeof(NoHemisphere))) ||
				NativeBindFailed;
			NativeBindFailed =
				BindFailed(pShader->Bind_RawValue("g_WarlordSkyLower", &NoHemisphere, sizeof(NoHemisphere))) ||
				NativeBindFailed;
			NativeBindFailed =
				BindFailed(pShader->Bind_RawValue("g_WarlordAmbient", &SceneAmbient, sizeof(SceneAmbient))) ||
				NativeBindFailed;

			if (Resource.iSourceMaterialProfile == 1122u || Resource.iSourceMaterialProfile == 1123u)
			{
				// 맵 조명은 64개보다 많을 수 있다. 이 native PBR packet의 용량만 지키며 전체 장면 조명은 보존한다.
				array<float4_t, WARLORD_GUARDIAN_LIGHT_CAPACITY> Directions{};
				array<float4_t, WARLORD_GUARDIAN_LIGHT_CAPACITY> Positions{};
				array<float4_t, WARLORD_GUARDIAN_LIGHT_CAPACITY> Colors{};
				array<float4_t, WARLORD_GUARDIAN_LIGHT_CAPACITY> SpotCones{};
				uint32_t iLightCount = 0u;
				const auto AppendLight = [&](const LIGHT_DESC& Light) -> HRESULT
				{
					if (iLightCount == Directions.size())
					{
						return Fail_RenderOperation(
							"Guardian PBR selected packet exceeds its 80-light shader capacity.",
							E_INVALIDARG);
					}

					float4_t Direction{};

					if (Light.eType == LIGHT::DIRECTIONAL || Light.eType == LIGHT::SPOT)
					{
						const float fLengthSquared = Light.vDirection.x * Light.vDirection.x +
													 Light.vDirection.y * Light.vDirection.y +
													 Light.vDirection.z * Light.vDirection.z;

						if (!std::isfinite(fLengthSquared) || fLengthSquared <= 1.e-12f)
						{
							return Fail_RenderOperation("Guardian PBR light has an invalid direction.", E_INVALIDARG);
						}

						const float fInverseLength = 1.f / std::sqrt(fLengthSquared);
						const float fSign = Light.eType == LIGHT::DIRECTIONAL ? -1.f : 1.f;
						Direction = float4_t(
							Light.vDirection.x * fInverseLength * fSign,
							Light.vDirection.y * fInverseLength * fSign,
							Light.vDirection.z * fInverseLength * fSign,
							0.f);
					}
					else if (Light.eType != LIGHT::POINT)
					{
						return Fail_RenderOperation("Guardian PBR light has an unsupported type.", E_INVALIDARG);
					}

					Direction.w = Light.eType == LIGHT::DIRECTIONAL ? 0.f : (Light.eType == LIGHT::POINT ? 1.f : 2.f);
					Directions[iLightCount] = Direction;
					Positions[iLightCount] =
						float4_t(Light.vPosition.x, Light.vPosition.y, Light.vPosition.z, Light.fRange);
					Colors[iLightCount] =
						float4_t(Light.vDiffuse.x, Light.vDiffuse.y, Light.vDiffuse.z, Light.fFalloffExponent);
					SpotCones[iLightCount] = float4_t(Light.fSpotInnerCos, Light.fSpotOuterCos, 0.f, 0.f);
					++iLightCount;
					return S_OK;
				};
				array<const Engine::LIGHT_DESC*, WARLORD_GUARDIAN_LIGHT_CAPACITY> Selected{};
				size_t SelectedCount = 0u;

				if (!Select_WarlordGuardianLights(
						CGameInstance::Get().Get_SceneLights(),
						CPresentation_Manager::Get().Get_TransientLights(),
						m_vSourceActorPosition,
						Selected,
						SelectedCount))
				{
					return Fail_RenderOperation("Guardian PBR light selection input is invalid.", E_INVALIDARG, true);
				}

				for (size_t i = 0u; i < SelectedCount; ++i)
				{
					if (FAILED(AppendLight(*Selected[i])))
					{
						return E_INVALIDARG;
					}
				}

				NativeBindFailed =
					BindFailed(
						pShader->Bind_RawValue("g_WarlordGuardianLightCount", &iLightCount, sizeof(iLightCount))) ||
					NativeBindFailed;
				NativeBindFailed = BindFailed(pShader->Bind_RawValue(
									   "g_WarlordGuardianDirections",
									   Directions.data(),
									   static_cast<uint32_t>(sizeof(Directions)))) ||
								   NativeBindFailed;
				NativeBindFailed = BindFailed(pShader->Bind_RawValue(
									   "g_WarlordGuardianPositions",
									   Positions.data(),
									   static_cast<uint32_t>(sizeof(Positions)))) ||
								   NativeBindFailed;
				NativeBindFailed = BindFailed(pShader->Bind_RawValue(
									   "g_WarlordGuardianColors",
									   Colors.data(),
									   static_cast<uint32_t>(sizeof(Colors)))) ||
								   NativeBindFailed;
				NativeBindFailed = BindFailed(pShader->Bind_RawValue(
									   "g_WarlordGuardianSpotCones",
									   SpotCones.data(),
									   static_cast<uint32_t>(sizeof(SpotCones)))) ||
								   NativeBindFailed;
			}

			break;
		}
		default:
			return Fail_RenderOperation("Native shader family is invalid.", E_INVALIDARG, true);
		}

		if (NativeBindFailed)
		{
			return Fail_RenderOperation("Selected native family material parameter binding failed.", hFirstBindFailure);
		}

		if (bGenericCarrierShader)
		{
			// 판단 1-1. 복구 평가기와 Artist V4가 읽을 기능 비트·UV·색·파라미터를 같은 draw 전에 바인딩한다.
			// 처음 실패한 HRESULT를 보존해 불완전한 상수로 그리지 않는다.
			if (BindFailed(pShader->Bind_RawValue(
					"g_ReconstructedMaterialEvaluatorEnabled",
					&Resource.iReconstructedMaterialEvaluatorEnabled,
					sizeof(Resource.iReconstructedMaterialEvaluatorEnabled))) ||
				BindFailed(pShader->Bind_RawValue(
					"g_ReconstructedMaterialFeatureMask",
					&Resource.iReconstructedMaterialFeatureMask,
					sizeof(Resource.iReconstructedMaterialFeatureMask))) ||
				BindFailed(pShader->Bind_RawValue(
					"g_ReconstructedUVScale",
					&Resource.vReconstructedUVScale,
					sizeof(Resource.vReconstructedUVScale))) ||
				BindFailed(pShader->Bind_RawValue(
					"g_ReconstructedPanRotationAux",
					&Resource.vReconstructedPanRotationAux,
					sizeof(Resource.vReconstructedPanRotationAux))) ||
				BindFailed(pShader->Bind_RawValue(
					"g_ReconstructedColor",
					&Resource.vReconstructedColor,
					sizeof(Resource.vReconstructedColor))) ||
				BindFailed(pShader->Bind_RawValue(
					"g_ReconstructedParams0",
					&Resource.vReconstructedParams0,
					sizeof(Resource.vReconstructedParams0))) ||
				BindFailed(pShader->Bind_RawValue(
					"g_ReconstructedParams1",
					&Resource.vReconstructedParams1,
					sizeof(Resource.vReconstructedParams1))) ||
				BindFailed(pShader->Bind_RawValue(
					"g_ArtistVisualV4Opcode",
					&Resource.iArtistVisualV4Opcode,
					sizeof(Resource.iArtistVisualV4Opcode))) ||
				BindFailed(pShader->Bind_RawValue(
					"g_ArtistVisualV4TextureMask",
					&Resource.iArtistVisualV4TextureMask,
					sizeof(Resource.iArtistVisualV4TextureMask))) ||
				BindFailed(pShader->Bind_RawValue(
					"g_ArtistVisualV4Params",
					Resource.ArtistVisualV4Params.data(),
					sizeof(Resource.ArtistVisualV4Params))) ||
				BindFailed(pShader->Bind_RawValue(
					"g_ArtistVisualV4Colors",
					Resource.ArtistVisualV4Colors.data(),
					sizeof(Resource.ArtistVisualV4Colors))))
			{
				return Fail_RenderOperation("Material bind failed: reconstructed evaluator block.", hFirstBindFailure);
			}
		}
	}

	const bool_t bRuntimeMaterialV2Shader =
		bGenericCarrierShader || pShader == m_pDecalShader || pShader == m_pTrailShader || pShader == m_pRectShader;

	if (bRuntimeMaterialV2Shader)
	{
		// 판단 1-2. RuntimeMaterialV2가 사용할 opcode·텍스처와 소비하거나 억제할 채널 마스크를 스칼라·시간 블록과 함께 채운다.
		// 첫 바인딩 실패에서 멈추고 그 HRESULT를 돌려준다.
		if (BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2Enabled",
				&Resource.iRuntimeMaterialV2Enabled,
				sizeof(Resource.iRuntimeMaterialV2Enabled))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2Opcode",
				&Resource.iRuntimeMaterialV2Opcode,
				sizeof(Resource.iRuntimeMaterialV2Opcode))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2TextureLaneCount",
				&Resource.iRuntimeMaterialV2TextureLaneCount,
				sizeof(Resource.iRuntimeMaterialV2TextureLaneCount))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2TextureMask",
				&Resource.iRuntimeMaterialV2TextureMask,
				sizeof(Resource.iRuntimeMaterialV2TextureMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2DynamicConsumedMask",
				&Resource.iRuntimeMaterialV2DynamicConsumedMask,
				sizeof(Resource.iRuntimeMaterialV2DynamicConsumedMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2DynamicSuppressedMask",
				&Resource.iRuntimeMaterialV2DynamicSuppressedMask,
				sizeof(Resource.iRuntimeMaterialV2DynamicSuppressedMask))) ||
			// 입자 색 정책과 소비·억제 마스크를 함께 넘겨 셰이더가 같은 색을 두 번 곱하지 않도록 한다.
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2ParticleColorPolicy",
				&Resource.iRuntimeMaterialV2ParticleColorPolicy,
				sizeof(Resource.iRuntimeMaterialV2ParticleColorPolicy))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2ParticleColorConsumedMask",
				&Resource.iRuntimeMaterialV2ParticleColorConsumedMask,
				sizeof(Resource.iRuntimeMaterialV2ParticleColorConsumedMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2ParticleColorSuppressedMask",
				&Resource.iRuntimeMaterialV2ParticleColorSuppressedMask,
				sizeof(Resource.iRuntimeMaterialV2ParticleColorSuppressedMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2ScalarCount",
				&Resource.iRuntimeMaterialV2ScalarCount,
				sizeof(Resource.iRuntimeMaterialV2ScalarCount))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2VectorCount",
				&Resource.iRuntimeMaterialV2VectorCount,
				sizeof(Resource.iRuntimeMaterialV2VectorCount))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2InputCount",
				&Resource.iRuntimeMaterialV2InputCount,
				sizeof(Resource.iRuntimeMaterialV2InputCount))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2InputConsumedMask",
				Resource.RuntimeMaterialV2InputConsumedMask.data(),
				sizeof(Resource.RuntimeMaterialV2InputConsumedMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2InputSuppressedMask",
				Resource.RuntimeMaterialV2InputSuppressedMask.data(),
				sizeof(Resource.RuntimeMaterialV2InputSuppressedMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2StaticInputCount",
				&Resource.iRuntimeMaterialV2StaticInputCount,
				sizeof(Resource.iRuntimeMaterialV2StaticInputCount))) ||
			// 고정 스위치와 렌더 입력은 실제 선택된 채널을 기록한다.
			// 앞서 바인딩한 동적 채널과 별도로 읽힌다.
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2StaticSelectedMask",
				&Resource.iRuntimeMaterialV2StaticSelectedMask,
				sizeof(Resource.iRuntimeMaterialV2StaticSelectedMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2StaticConsumedMask",
				&Resource.iRuntimeMaterialV2StaticConsumedMask,
				sizeof(Resource.iRuntimeMaterialV2StaticConsumedMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2StaticSuppressedMask",
				&Resource.iRuntimeMaterialV2StaticSuppressedMask,
				sizeof(Resource.iRuntimeMaterialV2StaticSuppressedMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2RenderInputCount",
				&Resource.iRuntimeMaterialV2RenderInputCount,
				sizeof(Resource.iRuntimeMaterialV2RenderInputCount))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2RenderConsumedMask",
				&Resource.iRuntimeMaterialV2RenderConsumedMask,
				sizeof(Resource.iRuntimeMaterialV2RenderConsumedMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2RenderSuppressedMask",
				&Resource.iRuntimeMaterialV2RenderSuppressedMask,
				sizeof(Resource.iRuntimeMaterialV2RenderSuppressedMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2ScalarBlocks",
				Resource.RuntimeMaterialV2ScalarBlocks.data(),
				sizeof(Resource.RuntimeMaterialV2ScalarBlocks))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2VectorComponentConsumedMask",
				Resource.RuntimeMaterialV2VectorComponentConsumedMask.data(),
				sizeof(Resource.RuntimeMaterialV2VectorComponentConsumedMask))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2VectorComponentSuppressedMask",
				Resource.RuntimeMaterialV2VectorComponentSuppressedMask.data(),
				sizeof(Resource.RuntimeMaterialV2VectorComponentSuppressedMask))) ||
			// 입자 생애의 정규화 시간과 이펙트의 로컬 초는 단위가 달라 두 상수를 따로 전달한다.
			BindFailed(pShader->Bind_RawValue(
				"g_RuntimeMaterialV2NormalizedLife",
				&fNormalizedLife,
				sizeof(fNormalizedLife))) ||
			BindFailed(pShader->Bind_RawValue("g_EffectLocalTime", &fLocalTimeSeconds, sizeof(fLocalTimeSeconds))))
		{
			return Fail_RenderOperation("Material bind failed: RuntimeMaterialV2 scalar block.", hFirstBindFailure);
		}
	}

	if (bRuntimeMaterialV2Shader && BindFailed(pShader->Bind_RawValue(
										"g_RuntimeMaterialV2Vectors",
										Resource.RuntimeMaterialV2Vectors.data(),
										sizeof(Resource.RuntimeMaterialV2Vectors))))
	{
		return Fail_RenderOperation("Material bind failed: RuntimeMaterialV2 vector block.", hFirstBindFailure);
	}

	const bool_t bStandardColorV1Shader =
		bGenericCarrierShader || pShader == m_pDecalShader || pShader == m_pTrailShader;

	// 판단 1-3. StandardColorV1 셰이더는 헤더·색/커버리지·용해·스칼라를 한 패킷으로 읽는다.
	// 이 셰이더에서 한 블록이라도 빠지면 해당 바인딩 오류로 종료한다.
	if (bStandardColorV1Shader && (BindFailed(pShader->Bind_RawValue(
									   "g_StandardColorV1Enabled",
									   &Resource.iStandardColorV1Enabled,
									   sizeof(Resource.iStandardColorV1Enabled))) ||
								   BindFailed(pShader->Bind_RawValue(
									   "g_StandardColorV1Header",
									   Resource.StandardColorV1Header.data(),
									   sizeof(Resource.StandardColorV1Header))) ||
								   BindFailed(pShader->Bind_RawValue(
									   "g_StandardColorV1BaseCoverage",
									   Resource.StandardColorV1BaseCoverage.data(),
									   sizeof(Resource.StandardColorV1BaseCoverage))) ||
								   BindFailed(pShader->Bind_RawValue(
									   "g_StandardColorV1Dissolve",
									   Resource.StandardColorV1Dissolve.data(),
									   sizeof(Resource.StandardColorV1Dissolve))) ||
								   BindFailed(pShader->Bind_RawValue(
									   "g_StandardColorV1Policies",
									   Resource.StandardColorV1Policies.data(),
									   sizeof(Resource.StandardColorV1Policies))) ||
								   BindFailed(pShader->Bind_RawValue(
									   "g_StandardColorV1Scalars",
									   &Resource.vStandardColorV1Scalars,
									   sizeof(Resource.vStandardColorV1Scalars)))))
	{
		return Fail_RenderOperation("Material bind failed: StandardColorV1 packet.", hFirstBindFailure);
	}

	const string_view strSourceSubUVMode = SourceLiteralString(Element, "interpolationmethod");
	const uint32_t iSourceSubUVColumns =
		static_cast<uint32_t>((std::max)(1.f, SourceLiteralNumber(Element, "subimages_horizontal", 1.f)));
	const uint32_t iSourceSubUVRows =
		static_cast<uint32_t>((std::max)(1.f, SourceLiteralNumber(Element, "subimages_vertical", 1.f)));
	const uint64_t iSourceSubUVFrameCount = static_cast<uint64_t>(iSourceSubUVColumns) * iSourceSubUVRows;
	const bool_t bSourceSubUV = Element.SourceRecipe.bEnabled && iSourceSubUVFrameCount > 1u &&
								iSourceSubUVFrameCount <= UINT32_MAX && !strSourceSubUVMode.empty() &&
								strSourceSubUVMode != "none" && strSourceSubUVMode != "psuvim_none";
	const bool_t bParticleLifeSubUV =
		(nullptr != pShaderProgram && pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::PARTICLE) &&
		!Element.SourceRecipe.bEnabled && Element.Detail.Particle.bSubUVOverLife;
	const bool_t bParticleOwnsAtlas = bSourceSubUV || bParticleLifeSubUV;

	float2_t UVOffset(
		Element.Detail.UV.vStart.x + Element.Detail.UV.vSpeed.x * fLocalTimeSeconds,
		Element.Detail.UV.vStart.y + Element.Detail.UV.vSpeed.y * fLocalTimeSeconds);

	if (Element.Detail.UV.bWave)
	{
		const f32_t Wave = std::sin(XM_2PI * Element.Detail.UV.fWaveFrequency * fLocalTimeSeconds);
		UVOffset.x += Element.Detail.UV.vWaveAmplitude.x * Wave;
		UVOffset.y += Element.Detail.UV.vWaveAmplitude.y * Wave;
	}

	int32_t iTileIndex = Element.Detail.UV.iTileIndex;

	if (!bParticleOwnsAtlas && Element.Detail.UV.bSequence)
	{
		const int32_t iTileCount = Element.Detail.UV.iTileColumns * Element.Detail.UV.iTileRows;
		const int32_t iFrame =
			static_cast<int32_t>(fLocalTimeSeconds / Element.Detail.UV.fSequenceTerm) + Element.Detail.UV.iTileIndex;

		iTileIndex = Element.Detail.UV.bLoop ? ((iFrame % iTileCount) + iTileCount) % iTileCount
											 : std::clamp(iFrame, 0, iTileCount - 1);
	}

	const float2_t UVScale = bParticleOwnsAtlas
								 ? float2_t(1.f, 1.f)
								 : float2_t(1.f / Element.Detail.UV.iTileColumns, 1.f / Element.Detail.UV.iTileRows);

	if (!bParticleOwnsAtlas)
	{
		UVOffset.x += static_cast<f32_t>(iTileIndex % Element.Detail.UV.iTileColumns) * UVScale.x;
		UVOffset.y += static_cast<f32_t>(iTileIndex / Element.Detail.UV.iTileColumns) * UVScale.y;
	}

	const f32_t Dissolve = bNativeArtistParticle || Element.Detail.Timing.fDissolveStartNormalized >= 1.f
							   ? 0.f
							   : std::clamp(
									 (fNormalizedLife - Element.Detail.Timing.fDissolveStartNormalized) /
										 (1.f - Element.Detail.Timing.fDissolveStartNormalized),
									 0.f,
									 1.f);

	const float4_t AuthoredColorMultiply =
		bNativeArtistParticle ? float4_t{} : Evaluate_CommonColor(Element, fNormalizedLife).vColorMultiply;
	float4_t ColorMultiply = Color.vColorMultiply;
	ColorMultiply.w *= fAlphaScale;

	const uint32_t iHasNoise =
		!bNativeArtistParticle && nullptr != Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::NOISE_TEXTURE) ? 1u
																												  : 0u;
	const uint32_t iHasMask =
		!bNativeArtistParticle && nullptr != Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::MASK_TEXTURE) ? 1u
																												 : 0u;
	const uint32_t iHasEmissive =
		!bNativeArtistParticle && nullptr != Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::EMISSIVE_TEXTURE)
			? 1u
			: 0u;
	const uint32_t iHasDissolve =
		!bNativeArtistParticle && nullptr != Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::DISSOLVE_TEXTURE)
			? 1u
			: 0u;
	const uint32_t iHasBase2 =
		!bNativeArtistParticle && nullptr != Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::BASE2_TEXTURE) ? 1u
																												  : 0u;
	const uint32_t iHasMask2 =
		!bNativeArtistParticle && nullptr != Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::MASK2_TEXTURE) ? 1u
																												  : 0u;
	const uint32_t iHasNoise2 =
		!bNativeArtistParticle && nullptr != Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::NOISE2_TEXTURE) ? 1u
																												   : 0u;
	const uint32_t iDistortionOnBase = Element.Detail.Color.bDistortionOnBaseMaterial ? 1u : 0u;

	// 판단 1-4. 범용 carrier와 trail 셰이더는 원본 스칼라·벡터, 노이즈·틴트, 시간·동적 채널을 함께 사용한다.
	// 첫 실패 이후의 바인딩은 수행하지 않고 원래 오류를 전한다.
	if ((bGenericCarrierShader || pShader == m_pTrailShader) &&
		(BindFailed(pShader->Bind_RawValue(
			 "g_SourceMaterialProfile",
			 &Resource.iSourceMaterialProfile,
			 sizeof(Resource.iSourceMaterialProfile))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_AuthoredColorMultiply",
			 &AuthoredColorMultiply,
			 sizeof(AuthoredColorMultiply))) ||
		 BindFailed(
			 pShader->Bind_RawValue("g_SourceScalars0", &Resource.vSourceScalars0, sizeof(Resource.vSourceScalars0))) ||
		 BindFailed(
			 pShader->Bind_RawValue("g_SourceScalars1", &Resource.vSourceScalars1, sizeof(Resource.vSourceScalars1))) ||
		 BindFailed(
			 pShader->Bind_RawValue("g_SourceVector0", &Resource.vSourceVector0, sizeof(Resource.vSourceVector0))) ||
		 BindFailed(
			 pShader->Bind_RawValue("g_SourceVector1", &Resource.vSourceVector1, sizeof(Resource.vSourceVector1))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_TypedTrailParameters",
			 Resource.TypedTrailParameters.data(),
			 sizeof(Resource.TypedTrailParameters))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_SourceTextureMask",
			 &Resource.iSourceTextureMask,
			 sizeof(Resource.iSourceTextureMask))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_LinearFlowParameters",
			 Resource.LinearFlowParameters.data(),
			 sizeof(Resource.LinearFlowParameters))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_LinearFlowMaskAColor",
			 &Resource.vLinearFlowMaskAColor,
			 sizeof(Resource.vLinearFlowMaskAColor))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_LinearFlowMaskBColor",
			 &Resource.vLinearFlowMaskBColor,
			 sizeof(Resource.vLinearFlowMaskBColor))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_BlacklineParameters",
			 Resource.BlacklineParameters.data(),
			 sizeof(Resource.BlacklineParameters))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_BlacklineDiffuseColor",
			 &Resource.vBlacklineDiffuseColor,
			 sizeof(Resource.vBlacklineDiffuseColor))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_BlacklineMaskColor",
			 &Resource.vBlacklineMaskColor,
			 sizeof(Resource.vBlacklineMaskColor))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_LocalCrackParameters",
			 Resource.LocalCrackParameters.data(),
			 sizeof(Resource.LocalCrackParameters))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_LocalCrackOutColor",
			 &Resource.vLocalCrackOutColor,
			 sizeof(Resource.vLocalCrackOutColor))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_LocalCrackInColor",
			 &Resource.vLocalCrackInColor,
			 sizeof(Resource.vLocalCrackInColor))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_LocalCrackReflectionColor",
			 &Resource.vLocalCrackReflectionColor,
			 sizeof(Resource.vLocalCrackReflectionColor))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_SourceTextureClampUMask",
			 &Resource.iSourceTextureClampUMask,
			 sizeof(Resource.iSourceTextureClampUMask))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_SourceTextureClampVMask",
			 &Resource.iSourceTextureClampVMask,
			 sizeof(Resource.iSourceTextureClampVMask))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_GroupedUVScalePan",
			 &Resource.GroupedConstants.vUVScalePan,
			 sizeof(Resource.GroupedConstants.vUVScalePan))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_GroupedAlphaEmissive",
			 &Resource.GroupedConstants.vAlphaEmissive,
			 sizeof(Resource.GroupedConstants.vAlphaEmissive))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_GroupedNoiseDissolve",
			 &Resource.GroupedConstants.vNoiseDissolve,
			 sizeof(Resource.GroupedConstants.vNoiseDissolve))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_GroupedTint",
			 &Resource.GroupedConstants.vTint,
			 sizeof(Resource.GroupedConstants.vTint))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_GroupedMaterialFlags",
			 &Resource.GroupedConstants.iFlags,
			 sizeof(Resource.GroupedConstants.iFlags))) ||
		 BindFailed(pShader->Bind_RawValue("g_EffectLocalTime", &fLocalTimeSeconds, sizeof(fLocalTimeSeconds))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_DynamicParameterSemantics",
			 Resource.DynamicParameterSemantics.data(),
			 sizeof(Resource.DynamicParameterSemantics)))))
	{
		return Fail_RenderOperation("Material bind failed: source-profile block.", hFirstBindFailure);
	}

	if (((nullptr != pShaderProgram && !bGenericCarrierShader) || pShader == m_pDecalShader) &&
		(BindFailed(pShader->Bind_RawValue(
			 "g_SourceMaterialProfile",
			 &Resource.iSourceMaterialProfile,
			 sizeof(Resource.iSourceMaterialProfile))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_SourceTextureMask",
			 &Resource.iSourceTextureMask,
			 sizeof(Resource.iSourceTextureMask))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_SourceTextureClampUMask",
			 &Resource.iSourceTextureClampUMask,
			 sizeof(Resource.iSourceTextureClampUMask))) ||
		 BindFailed(pShader->Bind_RawValue(
			 "g_SourceTextureClampVMask",
			 &Resource.iSourceTextureClampVMask,
			 sizeof(Resource.iSourceTextureClampVMask)))))
	{
		return Fail_RenderOperation("Material bind failed: native source texture profile block.", hFirstBindFailure);
	}

	if (pShader == m_pRectShader && 0u != Resource.iRuntimeMaterialV2Enabled &&
		BindFailed(pShader->Bind_RawValue(
			"g_SourceTextureMask",
			&Resource.iSourceTextureMask,
			sizeof(Resource.iSourceTextureMask))))
	{
		return Fail_RenderOperation("Material bind failed: typed sprite rect source texture mask.", hFirstBindFailure);
	}

	if (bGenericCarrierShader && pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::MESH)
	{
		// 공유 shader의 이전 draw 상태가 다른 CubeSample 재질로 새지 않도록 매번 선택한다.
		const auto& effectId = Get_StagedDocument().strEffectAssetId;
		const auto& elementId = Element.strElementId;
		const bool alphaOver = Material.eRenderProfile == EFFECT_RENDER_PROFILE::ALPHA_ONE_SIDED_DEPTH_READ ||
							   Material.eRenderProfile == EFFECT_RENDER_PROFILE::ALPHA_TWO_SIDED_DEPTH_READ;
		const bool selectedCube = alphaOver && Resource.iSourceMaterialProfile == 42u &&
								  ((effectId == "effect.dimensionmaster.skill.2050100.tuning.restore" &&
									elementId == "authored.source-particle.b4984eeabefb0fc93783ecda") ||
								   (effectId == "effect.dimensionmaster.skill.2050180.tuning.restore" &&
									elementId == "authored.tuning.dimensionmaster.r.purple-glass-sequence") ||
								   (effectId == "effect.dimensionmaster.skill.2050210.a1.full.restore" &&
									(elementId == "authored.composition.dimensionmaster.a.hit-1-purple-cube" ||
									 elementId == "authored.composition.dimensionmaster.a.hit-2-purple-cube" ||
									 elementId == "authored.composition.dimensionmaster.a.hit-3-purple-cube" ||
									 elementId == "authored.composition.dimensionmaster.a.hit-4-purple-cube")));
		const int32_t cubeColorResponse = selectedCube ? 1 : 0;

		if (BindFailed(
				pShader->Bind_RawValue("g_CubeColorResponseEnabled", &cubeColorResponse, sizeof(cubeColorResponse))) ||
			(selectedCube && BindFailed(CGameInstance::Get().Bind_ActiveSceneColorTransform(pShader.get()))))
		{
			return Fail_RenderOperation("Cube color response binding failed.", hFirstBindFailure);
		}

		uint32_t iRingFillEnabled = 0u;
		uint32_t iRingFillDirection = 0u;
		uint32_t iRingFillInvert = 0u;
		f32_t fRingFillProgress = 1.f;
		f32_t fRingFillFeather = 0.f;
		const EFFECT_MESH_RING_FILL_DESC& RingFill = Element.Detail.Mesh.RingFill;
		const bool_t bGenericManualMeshParticle =
			RingFill.bEnabled && Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE &&
			nullptr != Find_Binding(Element, EFFECT_RESOURCE_SLOT::MESH_MODEL) && nullptr != Resource.pModel &&
			!Element.SourceRecipe.bEnabled && Material.strTemplateId == EFFECT_STANDARD_MATERIAL_TEMPLATE_ID &&
			Material.eRenderProfile != EFFECT_RENDER_PROFILE::OPAQUE_BACK_DEPTH_WRITE &&
			!Material.SourceMaterial.bEnabled && !Material.Execution.bEnabled &&
			0u == Resource.iSourceMaterialProfile && 0u == Resource.iReconstructedMaterialEvaluatorEnabled &&
			0u == Resource.iArtistVisualV4Opcode && 0u == Resource.iRuntimeMaterialV2Enabled &&
			0u == Resource.iStandardColorV1Enabled;

		if (bGenericManualMeshParticle)
		{
			iRingFillEnabled = 1u;
			iRingFillDirection = static_cast<uint32_t>(RingFill.eDirection);
			iRingFillInvert = RingFill.bInvert ? 1u : 0u;
			fRingFillProgress = RingFill.fProgress;

			const EFFECT_LINEAR_LERP_DESC& LinearLerp = Element.Detail.LinearLerp;

			if (LinearLerp.bRingFillProgress)
			{
				/* Ring Fill is an Element timeline, not an implicit particle fade.
				   Fixed bursts are born on the first simulation step, so particle
				   age cannot reach one at the authored completion-wave boundary. */
				const f32_t fLifeT =
					Element.Detail.Timing.fLifeTimeSeconds > 0.f
						? std::clamp(fLocalTimeSeconds / Element.Detail.Timing.fLifeTimeSeconds, 0.f, 1.f)
						: std::clamp(fNormalizedLife, 0.f, 1.f);

				fRingFillProgress += (LinearLerp.fEndRingFillProgress - fRingFillProgress) * fLifeT;
			}

			fRingFillProgress = std::clamp(fRingFillProgress, 0.f, 1.f);
			fRingFillFeather = std::clamp(RingFill.fFeather, 0.f, 0.5f);
		}

		// 판단 1-5. 링 마스크에는 채움 방향·반전 여부와 진행량·경계 폭이 함께 필요하다.
		// 한 상수라도 바인딩되지 않으면 첫 실패 결과를 돌려준다.
		if (BindFailed(pShader->Bind_RawValue("g_RingFillEnabled", &iRingFillEnabled, sizeof(iRingFillEnabled))) ||
			BindFailed(
				pShader->Bind_RawValue("g_RingFillDirection", &iRingFillDirection, sizeof(iRingFillDirection))) ||
			BindFailed(pShader->Bind_RawValue("g_RingFillInvert", &iRingFillInvert, sizeof(iRingFillInvert))) ||
			BindFailed(pShader->Bind_RawValue("g_RingFillProgress", &fRingFillProgress, sizeof(fRingFillProgress))) ||
			BindFailed(pShader->Bind_RawValue("g_RingFillFeather", &fRingFillFeather, sizeof(fRingFillFeather))))
		{
			return Fail_RenderOperation("Material bind failed: generic mesh Ring Fill block.", hFirstBindFailure);
		}
	}

	if ((bGenericCarrierShader && pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::PARTICLE) ||
		pShader == m_pRectShader)
	{
		uint32_t iLinearRevealEnabled = 0u;
		uint32_t iLinearRevealAxis = 1u;
		uint32_t iLinearRevealInvert = 1u;
		f32_t fLinearRevealStartSeconds = 0.f;
		f32_t fLinearRevealDurationSeconds = 0.55f;
		f32_t fLinearRevealEdgeWidth = 0.045f;
		f32_t fLinearRevealSoftness = 0.03f;
		float4_t vLinearRevealEdgeColor = {1.f, 1.f, 1.f, 1.f};
		f32_t fLinearRevealEdgeEmissive = 7.f;
		const EFFECT_LINEAR_REVEAL_DESC& LinearReveal = Element.Detail.Sprite.LinearReveal;
		const bool_t bDirectHandAuthored =
			Element.strSourceNode.empty() || Element.strSourceNode.starts_with("authored-copy:");
		const bool_t bExpectedSpriteCarrier =
			((nullptr != pShaderProgram && pShaderProgram->eCarrier == EFFECT_SHADER_CARRIER::PARTICLE) &&
			 Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE &&
			 nullptr == Find_Binding(Element, EFFECT_RESOURCE_SLOT::MESH_MODEL) && nullptr == Resource.pModel) ||
			(pShader == m_pRectShader && Element.eKind == EFFECT_ELEMENT_KIND::SPRITE);
		const bool_t bGenericManualSprite =
			LinearReveal.bEnabled && bExpectedSpriteCarrier && bDirectHandAuthored &&
			Element.Renderer.eType == EFFECT_RENDERER_TYPE::END && !Element.SourceRecipe.bEnabled &&
			!Element.SourcePresentation.bEnabled && Material.strTemplateId == EFFECT_STANDARD_MATERIAL_TEMPLATE_ID &&
			Material.strSourceMaterialPath.empty() && !Material.SourceMaterial.bEnabled &&
			!Material.Execution.bEnabled && !Material.Execution.bFailClosed &&
			!Material.Execution.bAuthoringApproximate &&
			Material.eRenderProfile != EFFECT_RENDER_PROFILE::OPAQUE_BACK_DEPTH_WRITE &&
			0u == Resource.iSourceMaterialProfile && 0u == Resource.iReconstructedMaterialEvaluatorEnabled &&
			0u == Resource.iArtistVisualV4Opcode && 0u == Resource.iRuntimeMaterialV2Enabled &&
			0u == Resource.iStandardColorV1Enabled;

		if (bGenericManualSprite)
		{
			iLinearRevealEnabled = 1u;
			iLinearRevealAxis = static_cast<uint32_t>(LinearReveal.eAxis);
			iLinearRevealInvert = LinearReveal.bInvert ? 1u : 0u;
			fLinearRevealStartSeconds = std::clamp(LinearReveal.fStartSeconds, 0.f, 30.f);
			fLinearRevealDurationSeconds = std::clamp(LinearReveal.fDurationSeconds, 0.0001f, 30.f);
			fLinearRevealEdgeWidth = std::clamp(LinearReveal.fEdgeWidth, 0.f, 0.5f);
			fLinearRevealSoftness =
				std::clamp(LinearReveal.fSoftness, 0.f, (std::max)(0.f, 0.5f - fLinearRevealEdgeWidth));
			vLinearRevealEdgeColor = {
				std::clamp(LinearReveal.vEdgeColor.x, 0.f, 1.f),
				std::clamp(LinearReveal.vEdgeColor.y, 0.f, 1.f),
				std::clamp(LinearReveal.vEdgeColor.z, 0.f, 1.f),
				std::clamp(LinearReveal.vEdgeColor.w, 0.f, 1.f)};
			fLinearRevealEdgeEmissive = std::clamp(LinearReveal.fEdgeEmissive, 0.f, 100.f);
		}

		// 판단 1-6. 선형 노출은 축·방향, 시작·지속 시간, 경계 폭·색·발광을 함께 사용한다.
		// 일부만 새 값인 상태로 그리지 않도록 첫 실패에서 멈춘다.
		if (BindFailed(
				pShader->Bind_RawValue("g_LinearRevealEnabled", &iLinearRevealEnabled, sizeof(iLinearRevealEnabled))) ||
			BindFailed(pShader->Bind_RawValue("g_LinearRevealAxis", &iLinearRevealAxis, sizeof(iLinearRevealAxis))) ||
			BindFailed(
				pShader->Bind_RawValue("g_LinearRevealInvert", &iLinearRevealInvert, sizeof(iLinearRevealInvert))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_LinearRevealStartSeconds",
				&fLinearRevealStartSeconds,
				sizeof(fLinearRevealStartSeconds))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_LinearRevealDurationSeconds",
				&fLinearRevealDurationSeconds,
				sizeof(fLinearRevealDurationSeconds))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_LinearRevealEdgeWidth",
				&fLinearRevealEdgeWidth,
				sizeof(fLinearRevealEdgeWidth))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_LinearRevealSoftness",
				&fLinearRevealSoftness,
				sizeof(fLinearRevealSoftness))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_LinearRevealEdgeColor",
				&vLinearRevealEdgeColor,
				sizeof(vLinearRevealEdgeColor))) ||
			BindFailed(pShader->Bind_RawValue(
				"g_LinearRevealEdgeEmissive",
				&fLinearRevealEdgeEmissive,
				sizeof(fLinearRevealEdgeEmissive))))
		{
			return Fail_RenderOperation("Material bind failed: generic sprite Linear Reveal block.", hFirstBindFailure);
		}
	}

	const bool_t bBindFailed =
		BindFailed(pShader->Bind_RawValue("g_UVScale", &UVScale, sizeof(UVScale))) ||
		BindFailed(pShader->Bind_RawValue("g_UVOffset", &UVOffset, sizeof(UVOffset))) ||
		BindFailed(pShader->Bind_RawValue("g_ColorOffset", &Color.vColorOffset, sizeof(Color.vColorOffset))) ||
		BindFailed(pShader->Bind_RawValue("g_ColorMultiply", &ColorMultiply, sizeof(ColorMultiply))) ||
		BindFailed(pShader->Bind_RawValue("g_ColorClip", &Color.fColorClip, sizeof(Color.fColorClip))) ||
		BindFailed(pShader->Bind_RawValue(
			"g_EmissiveIntensity",
			&Color.fEmissiveIntensity,
			sizeof(Color.fEmissiveIntensity))) ||
		(!bNativeArtistParticle &&
		 (BindFailed(pShader->Bind_RawValue(
			  "g_DistortionIntensity",
			  &Color.fDistortionIntensity,
			  sizeof(Color.fDistortionIntensity))) ||
		  BindFailed(
			  pShader->Bind_RawValue("g_DistortionOnBaseMaterial", &iDistortionOnBase, sizeof(iDistortionOnBase))) ||
		  BindFailed(pShader->Bind_RawValue("g_RadialTime", &Color.fRadialTime, sizeof(Color.fRadialTime))) ||
		  BindFailed(
			  pShader->Bind_RawValue("g_RadialIntensity", &Color.fRadialIntensity, sizeof(Color.fRadialIntensity))) ||
		  BindFailed(pShader->Bind_RawValue("g_DissolveAmount", &Dissolve, sizeof(Dissolve))) ||
		  BindFailed(pShader->Bind_RawValue("g_HasNoise", &iHasNoise, sizeof(iHasNoise))) ||
		  BindFailed(pShader->Bind_RawValue("g_HasMask", &iHasMask, sizeof(iHasMask))) ||
		  BindFailed(pShader->Bind_RawValue("g_HasEmissive", &iHasEmissive, sizeof(iHasEmissive))) ||
		  BindFailed(pShader->Bind_RawValue("g_HasDissolve", &iHasDissolve, sizeof(iHasDissolve))) ||
		  BindFailed(pShader->Bind_RawValue("g_HasBase2", &iHasBase2, sizeof(iHasBase2))) ||
		  BindFailed(pShader->Bind_RawValue("g_HasMask2", &iHasMask2, sizeof(iHasMask2))) ||
		  BindFailed(pShader->Bind_RawValue("g_HasNoise2", &iHasNoise2, sizeof(iHasNoise2))) ||
		  BindFailed(pShader->Bind_Texture(
			  "g_Base2Texture",
			  iHasBase2 ? Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::BASE2_TEXTURE) : m_pWhiteTexture)) ||
		  BindFailed(pShader->Bind_Texture(
			  "g_Mask2Texture",
			  iHasMask2 ? Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::MASK2_TEXTURE) : m_pWhiteTexture)) ||
		  BindFailed(pShader->Bind_Texture(
			  "g_Noise2Texture",
			  iHasNoise2 ? Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::NOISE2_TEXTURE) : m_pBlackTexture)) ||
		  BindFailed(pShader->Bind_Texture(
			  "g_BaseTexture",
			  nullptr != Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::BASE_TEXTURE)
				  ? Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::BASE_TEXTURE)
				  : m_pWhiteTexture)) ||
		  BindFailed(pShader->Bind_Texture(
			  "g_NoiseTexture",
			  iHasNoise ? Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::NOISE_TEXTURE) : m_pBlackTexture)) ||
		  BindFailed(pShader->Bind_Texture(
			  "g_MaskTexture",
			  iHasMask ? Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::MASK_TEXTURE) : m_pWhiteTexture)) ||
		  BindFailed(pShader->Bind_Texture(
			  "g_EmissiveTexture",
			  iHasEmissive ? Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::EMISSIVE_TEXTURE)
						   : m_pBlackTexture)) ||
		  BindFailed(pShader->Bind_Texture(
			  "g_DissolveTexture",
			  iHasDissolve ? Find_Texture(Resource.Textures, EFFECT_RESOURCE_SLOT::DISSOLVE_TEXTURE)
						   : m_pBlackTexture)))) ||
		BindFailed(pShader->Bind_Texture(
			"g_SourceTexture0",
			Resource.SourceTextures[0] ? Resource.SourceTextures[0] : m_pBlackTexture)) ||
		BindFailed(pShader->Bind_Texture(
			"g_SourceTexture1",
			Resource.SourceTextures[1] ? Resource.SourceTextures[1] : m_pBlackTexture)) ||
		BindFailed(pShader->Bind_Texture(
			"g_SourceTexture2",
			Resource.SourceTextures[2] ? Resource.SourceTextures[2] : m_pBlackTexture)) ||
		BindFailed(pShader->Bind_Texture(
			"g_SourceTexture3",
			Resource.SourceTextures[3] ? Resource.SourceTextures[3] : m_pBlackTexture)) ||
		BindFailed(pShader->Bind_Texture(
			"g_SourceTexture4",
			Resource.SourceTextures[4] ? Resource.SourceTextures[4] : m_pBlackTexture)) ||
		BindFailed(pShader->Bind_Texture(
			"g_SourceTexture5",
			Resource.SourceTextures[5] ? Resource.SourceTextures[5] : m_pBlackTexture)) ||
		BindFailed(pShader->Bind_Texture(
			"g_SourceTexture6",
			Resource.SourceTextures[6] ? Resource.SourceTextures[6] : m_pBlackTexture)) ||
		BindFailed(pShader->Bind_Texture(
			"g_SourceTexture7",
			Resource.SourceTextures[7] ? Resource.SourceTextures[7] : m_pBlackTexture)) ||
		BindFailed(pShader->Bind_Texture(
			"g_SourceTexture8",
			Resource.SourceTextures[8] ? Resource.SourceTextures[8] : m_pBlackTexture)) ||
		BindFailed(pShader->Bind_Texture(
			"g_SourceTexture9",
			Resource.SourceTextures[9] ? Resource.SourceTextures[9] : m_pBlackTexture));

	if (bBindFailed)
	{
		return Fail_RenderOperation("Material bind failed: common constants/textures block.", hFirstBindFailure);
	}
#if defined(LOSTARK_EFFECT_RECONSTRUCTED_EXECUTION_TESTS)
	Record_TestMaterialBinding();
#endif
	return S_OK;
}
NS_END
