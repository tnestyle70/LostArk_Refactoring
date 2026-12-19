#include "Effect_Playback_Internal.h"
#include "GameInstance.h"
#include "Engine_RenderTypes.h"
#include <cstring>

// 파티클과 요소의 현재 상태를 렌더러에 넘길 프레임으로 모은다. 짧은 방출도 첫 표시까지 보존한다.

NS_BEGIN(Client::EffectPlaybackDetail)

// 대표 호출 위치 · CEffectPlayback::Rebuild_Frame
// false 값을 인자 bOutAllowImageFlipping에 기록한다.
void Resolve_SourceSpritePresentation(
	const Client::EFFECT_ELEMENT_DESC& Element,
	Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT& eOutAlignment,
	float2_t& vOutPivot,
	bool_t& bOutAllowImageFlipping)
{
	eOutAlignment = Element.SourceRecipe.bEnabled ? Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::CAMERA_SQUARE
												  : Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::CAMERA_RECTANGLE;
	vOutPivot = {0.5f, 0.5f};
	bOutAllowImageFlipping = false;

	// 판단 1. 기본 카메라 정렬을 세운 뒤 활성화된 원본 모듈의 화면 정렬·피벗·축 고정을 반영한다. 꺼진 모듈이 과거에 갖고 있던 방향을 남기지 않는다.
	for (const Client::EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
	{
		if (!SourceModule_Enabled(Module))
		{
			continue;
		}

		if (SourceClass_Matches(Module, "particlemodulerequired"))
		{
			const string_view Alignment = SourceString(Module, "screenalignment");

			if (Alignment.ends_with("psa_rectangle"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::CAMERA_RECTANGLE;
			}
			else if (Alignment.ends_with("psa_velocity"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::CAMERA_VELOCITY;
			}
			else if (Alignment.ends_with("psa_square"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::CAMERA_SQUARE;
			}

			if (SourceBool(Module, "boffsetcenter", false))
			{
				vOutPivot.x = SourceNumber(Module, "offsetcenterx", 0.5f);
				vOutPivot.y = SourceNumber(Module, "offsetcentery", 0.5f);
			}

			bOutAllowImageFlipping = SourceBool(Module, "ballowimageflipping", false);
		}
		else if (SourceClass_Matches(Module, "particlemoduleorientationaxislock"))
		{
			const string_view Axis = SourceString(Module, "lockaxisflags");

			if (Axis.ends_with("epal_negative_x"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_NEGATIVE_X;
			}
			else if (Axis.ends_with("epal_negative_y"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_POSITIVE_Z;
			}
			else if (Axis.ends_with("epal_negative_z"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_NEGATIVE_Y;
			}
			else if (Axis.ends_with("epal_rotate_x"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::ROTATE_X;
			}
			else if (Axis.ends_with("epal_rotate_y"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::ROTATE_Z;
			}
			else if (Axis.ends_with("epal_rotate_z"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::ROTATE_Y;
			}
			else if (Axis.ends_with("epal_x"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_POSITIVE_X;
			}
			else if (Axis.ends_with("epal_y"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_NEGATIVE_Z;
			}
			else if (Axis.ends_with("epal_z"))
			{
				eOutAlignment = Client::EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_POSITIVE_Y;
			}
		}
	}
}

NS_END

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

static bool Is_FiniteFrameMatrix(const float4x4_t& value)
{
	// 판단 1. value.m의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& row : value.m)
	{
		for (float cell : row)
		{
			// 판단 1-1. cell가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(cell))
			{
				return false;
			}
		}
	}

	return true;
}

// 한 프레임 안에서만 빌리는 후처리 행렬이다. 위치에는 이동을 적용하지만 방향과 속도에는 적용하지 않는다.
struct FRAME_TRANSFORM final
{
	bool Apply_Matrix(float4x4_t& value) const
	{
		XMStoreFloat4x4(&value, XMLoadFloat4x4(&value) * Post);
		return Is_FiniteFrameMatrix(value);
	}

	bool Apply_Vector(float3_t& value, bool point) const
	{
		XMStoreFloat3(
			&value,
			point ? XMVector3TransformCoord(XMLoadFloat3(&value), Post)
				  : XMVector3TransformNormal(XMLoadFloat3(&value), Post));
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
	}

	bool Apply_Extent(float& value) const
	{
		value *= ExtentScale;
		return std::isfinite(value);
	}
	const matrix_t& Post;
	float ExtentScale;
};

bool_t CEffectPlayback::Build_PresentationFrame(
	const EFFECT_EVALUATED_FRAME& source, const float4x4_t& postTransform, EFFECT_EVALUATED_FRAME& outFrame)
{
	if (!Is_FiniteFrameMatrix(postTransform) || std::abs(postTransform._14) > 1.e-6f ||
		std::abs(postTransform._24) > 1.e-6f || std::abs(postTransform._34) > 1.e-6f ||
		std::abs(postTransform._44 - 1.f) > 1.e-6f)
	{
		return false;
	}

	const auto post = XMLoadFloat4x4(&postTransform);
	const float determinant = XMVectorGetX(XMMatrixDeterminant(post));

	// 판단 1. determinant가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(determinant) || std::abs(determinant) < 1.e-8f)
	{
		return false;
	}

	// 정확한 행렬을 보존하면서 반경과 폭에는 보수적인 배율 상한을 적용한다.
	const auto gram = post * XMMatrixTranspose(post);
	float extentSquared = 0.f;

	for (int row = 0; row < 3; ++row)
	{
		float sum = 0.f;

		for (int column = 0; column < 3; ++column)
		{
			sum += std::abs(XMVectorGetByIndex(gram.r[row], column));
		}

		extentSquared = (std::max)(extentSquared, sum);
	}

	const float extentScale = std::sqrt(extentSquared);

	if (!std::isfinite(extentScale))
	{
		return false;
	}

	const FRAME_TRANSFORM Transform{post, extentScale};
	auto candidate = source;

	if (!Transform.Apply_Matrix(candidate.RootWorld))
	{
		return false;
	}

	for (auto& element : candidate.Elements)
	{
		if (!Transform.Apply_Matrix(element.World))
		{
			return false;
		}
	}

	for (auto& particle : candidate.Particles)
	{
		if (!Transform.Apply_Matrix(particle.World) || !Transform.Apply_Matrix(particle.SourceEmitterWorld) ||
			!Transform.Apply_Vector(particle.vWorldVelocity, false))
		{
			return false;
		}

		if (particle.bSourceMacroUV && (!Transform.Apply_Vector(particle.vSourceMacroUVWorldCenter, true) ||
										!Transform.Apply_Extent(particle.fSourceMacroUVWorldRadius)))
		{
			return false;
		}
	}

	for (auto& trail : candidate.Trails)
	{
		for (auto& point : trail.Points)
		{
			if (!Transform.Apply_Vector(point.vWorldPosition, true) || !Transform.Apply_Extent(point.fSourceWidth) ||
				!Transform.Apply_Extent(point.fCumulativeDistance))
			{
				return false;
			}
		}

		for (auto& edge : trail.EdgePairs)
		{
			if (!Transform.Apply_Vector(edge.vFirstEdgeWorld, true) ||
				!Transform.Apply_Vector(edge.vControlPointWorld, true) ||
				!Transform.Apply_Vector(edge.vSecondEdgeWorld, true) ||
				!Transform.Apply_Vector(edge.Payload.vWorldPosition, true) ||
				!Transform.Apply_Extent(edge.Payload.fSourceWidth) ||
				!Transform.Apply_Extent(edge.Payload.fCumulativeDistance))
			{
				return false;
			}
		}
	}

	for (auto& afterimage : candidate.AfterImages)
	{
		if (!Transform.Apply_Matrix(afterimage.World))
		{
			return false;
		}
	}

	for (auto& light : candidate.Lights)
	{
		if (!Transform.Apply_Vector(light.vWorldPosition, true) ||
			!Transform.Apply_Vector(light.vWorldDirection, false) || !Transform.Apply_Extent(light.fRange))
		{
			return false;
		}

		const auto direction = XMLoadFloat3(&light.vWorldDirection);

		if (XMVectorGetX(XMVector3LengthSq(direction)) > 1.e-12f)
		{
			XMStoreFloat3(&light.vWorldDirection, XMVector3Normalize(direction));
		}
	}

	for (auto& screen : candidate.ScreenPosts)
	{
		if (!Transform.Apply_Matrix(screen.SourceWorld) || !Transform.Apply_Matrix(screen.SourceEmitterWorld))
		{
			return false;
		}
	}

	// GpuOccurrences carry counts/element identity only; renderer candidate rows above own placement.
	outFrame = std::move(candidate);

	return true;
}
// Result에 Current, Next, fBlend 값을 모아 결과로 반환한다.
static float4_t Make_SubUVTransform(
	uint32_t frame, uint32_t columns, f32_t scaleX, f32_t scaleY, bool flipX, bool flipY)
{
	const uint32_t column = frame % columns;
	const uint32_t row = frame / columns;

	// 판단 1. 현재 atlas 셀과 다음 셀에 같은 방향을 적용해 보간 도중 텍스처가 뒤집히지 않게 한다.
	return {
		flipX ? -scaleX : scaleX,
		flipY ? -scaleY : scaleY,
		static_cast<f32_t>(column + (flipX ? 1u : 0u)) * scaleX,
		static_cast<f32_t>(row + (flipY ? 1u : 0u)) * scaleY};
}

Client::EFFECT_SUBUV_FRAME_DESC CEffectPlayback::Resolve_SourceSubUVFrame(
	uint32_t iColumns,
	uint32_t iRows,
	f32_t fFrameValue,
	bool_t bAllowFlip,
	bool_t bSquareFlip,
	f32_t fDistributionRandom,
	bool_t bLinearBlend)
{
	iColumns = (std::max)(1u, iColumns);
	iRows = (std::max)(1u, iRows);

	const uint32_t iFrameCount = iColumns * iRows;
	fFrameValue = (std::max)(0.f, fFrameValue);

	const uint32_t iFrame = static_cast<uint32_t>(std::floor(fFrameValue)) % iFrameCount;
	const uint32_t iNextFrame = (iFrame + 1u) % iFrameCount;
	const f32_t fScaleX = 1.f / static_cast<f32_t>(iColumns);
	const f32_t fScaleY = 1.f / static_cast<f32_t>(iRows);
	const bool_t bFlipX = bAllowFlip && fDistributionRandom >= 0.5f;
	const bool_t bFlipY = bAllowFlip && bSquareFlip && fDistributionRandom >= 0.75f;
	EFFECT_SUBUV_FRAME_DESC Result;
	Result.Current = Make_SubUVTransform(iFrame, iColumns, fScaleX, fScaleY, bFlipX, bFlipY);
	Result.Next = Make_SubUVTransform(iNextFrame, iColumns, fScaleX, fScaleY, bFlipX, bFlipY);
	Result.fBlend = bLinearBlend ? fFrameValue - std::floor(fFrameValue) : 0.f;

	return Result;
}

// 메시의 부호는 모델 변환이 처리한다. 스프라이트는 셀 경계 안에서만 UV를 뒤집는다.
bool_t CEffectPlayback::Resolve_ParticleSpriteSubUV(
	const EFFECT_EVALUATED_PARTICLE& Particle,
	const EFFECT_SUBUV_FRAME_DESC& SourceSubUV,
	EFFECT_SUBUV_FRAME_DESC& OutSubUV)
{
	EFFECT_SUBUV_FRAME_DESC Staged = SourceSubUV;

	if (nullptr != Particle.pElement && Particle.pElement->Detail.Particle.bSubUVOverLife)
	{
		const EFFECT_ELEMENT_DESC& Element = *Particle.pElement;
		const EFFECT_UV_DESC& UV = Element.Detail.UV;
		const int64_t iFrameCount = static_cast<int64_t>(UV.iTileColumns) * UV.iTileRows;

		// 판단 1. Particle.fNormalizedLife가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (Element.SourceRecipe.bEnabled || Element.Material.Execution.bEnabled ||
			Element.eKind != EFFECT_ELEMENT_KIND::PARTICLE || Is_MeshParticle(Element) || UV.iTileColumns <= 0 ||
			UV.iTileRows <= 0 || iFrameCount <= 1 || iFrameCount > UINT32_MAX || UV.bSequence || UV.bLoop ||
			UV.iTileIndex != 0 || !std::isfinite(Particle.fNormalizedLife))
		{
			return false;
		}

		const double Frame = std::floor(
			static_cast<double>(std::clamp(Particle.fNormalizedLife, 0.f, 1.f)) * static_cast<double>(iFrameCount));
		const uint32_t iFrame = static_cast<uint32_t>((std::min)(Frame, static_cast<double>(iFrameCount - 1)));
		const f32_t fScaleX = 1.f / static_cast<f32_t>(UV.iTileColumns);
		const f32_t fScaleY = 1.f / static_cast<f32_t>(UV.iTileRows);
		Staged.Current = {
			fScaleX,
			fScaleY,
			static_cast<f32_t>(iFrame % static_cast<uint32_t>(UV.iTileColumns)) * fScaleX,
			static_cast<f32_t>(iFrame / static_cast<uint32_t>(UV.iTileColumns)) * fScaleY};
		Staged.Next = Staged.Current;
		Staged.fBlend = 0.f;
	}

	/* Mesh particles retain their signed model transform.  Cascade image
	   flipping is a Sprite renderer contract and must not mirror mesh UVs. */
	if (!Particle.bSourceImageFlipping || (nullptr != Particle.pElement && Is_MeshParticle(*Particle.pElement)))
	{
		OutSubUV = Staged;
		return true;
	}

	const auto& sign = Particle.vSourceImageFlipSign;

	if ((sign.x != -1.f && sign.x != 1.f) || (sign.y != -1.f && sign.y != 1.f))
	{
		return false;
	}

	for (float4_t* transform : {&Staged.Current, &Staged.Next})
	{
		if (sign.x < 0.f)
		{
			transform->z += transform->x;
			transform->x = -transform->x;
		}

		if (sign.y < 0.f)
		{
			transform->w += transform->y;
			transform->y = -transform->y;
		}
	}

	OutSubUV = Staged;

	return true;
}
void CEffectPlayback::Rebuild_Frame(
	const float4x4_t& RootWorld, const unordered_set<const EFFECT_ELEMENT_DESC*>* pParticleSelection)
{
	PARTICLE_ROOT_CACHE_SCOPE rootCache(
		CGameInstance::Get().Get_RenderOptimizationSettings().ParticleRootCacheEnabled,
		CGameInstance::Get().Get_Profiler());

	// Engine::CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Playback.FrameRebuild");
	// A provider may change or reject anchors even at the same effect time.
	// Always consume that result before deciding whether evaluated rows match.
	if (!pParticleSelection && !Refresh_ModelCueAnchors(m_fSampleTimeSeconds, RootWorld))
	{
		m_bFrameInputsDirty = true;
		return;
	}

	if (!pParticleSelection && !m_bFrameInputsDirty && m_Frame.fSampleTimeSeconds == m_fSampleTimeSeconds &&
		0 == std::memcmp(&m_Frame.RootWorld, &RootWorld, sizeof(RootWorld)))
	{
		return;
	}

	m_bFrameInputsDirty = true;

	const EFFECT_DOCUMENT_DESC& Document = Get_StagedDocument();

	/* Rebuild runs for every active Effect.  Keep the retained row storage so
	   a stable particle/trail population does not free and reallocate all
	   frame vectors every render frame.  Stage/reset paths still replace the
	   complete frame when the document lifetime changes. */
	m_Frame.GpuOccurrences.clear();
	m_Frame.Elements.clear();
	m_Frame.Particles.clear();
	m_Frame.Trails.clear();
	m_Frame.AfterImages.clear();
	m_Frame.Lights.clear();
	m_Frame.ScreenPosts.clear();
	m_Frame.fSampleTimeSeconds = m_fSampleTimeSeconds;
	m_Frame.RootWorld = RootWorld;

	for (size_t iElement = 0u; iElement < Document.Elements.size(); ++iElement)
	{
		const EFFECT_ELEMENT_DESC& Element = Document.Elements[iElement];

		if (pParticleSelection && !pParticleSelection->contains(&Element))
		{
			continue;
		}

		if (!Element.bVisible || Is_EffectSimulationOnlyParticle(Element))
		{
			continue;
		}

		/* GPU occurrence denominators describe every visible carrier in document
		   order, including fail-closed rows that are intentionally dormant.  Keep
		   those rows inactive while restricting simulation/evaluated draw rows to
		   the admitted target closure. */
		if (!Is_PlaybackElementAdmitted(Element))
		{
			if (Is_GpuVisualOccurrence(Element))
			{
				m_Frame.GpuOccurrences.push_back({&Element, false, 0u});
			}

			continue;
		}

		const f32_t fLocalTime = m_fSampleTimeSeconds - Element.Detail.Timing.fStartDelaySeconds;
		const f32_t fPresentationTime =
			fLocalTime - (Element.SourceRecipe.bEnabled ? Element.SourceRecipe.fEmitterDelaySeconds : 0.f);
		const f32_t fStableRandom =
			static_cast<f32_t>(Hash_RuntimeRandomIdentity(Element) ^ Element.Detail.Particle.iRandomSeed) /
			static_cast<f32_t>(UINT32_MAX);
		f32_t fPresentationLifeTimeSeconds = Element.Detail.Timing.fLifeTimeSeconds;
		const bool_t bSourceVisualLightOrPost =
			Is_SourceVisualProgramElementAdmitted(Element) && Element.SourceRecipe.bEnabled &&
			((EFFECT_ELEMENT_KIND::LIGHT == Element.eKind && Element.SourceRecipe.strRendererShape == "light") ||
			 (EFFECT_ELEMENT_KIND::SCREEN_POST == Element.eKind &&
			  Element.SourceRecipe.strRendererShape == "screenPost"));

		if (bSourceVisualLightOrPost)
		{
			fPresentationLifeTimeSeconds = (std::max)(0.f,
													  Evaluate_SourceFloat(
														  Element,
														  "particlemodulelifetime",
														  "lifetime",
														  0.f,
														  fStableRandom,
														  fPresentationLifeTimeSeconds));
		}

		const f32_t T =
			fPresentationLifeTimeSeconds > 0.f ? Clamp01(fPresentationTime / fPresentationLifeTimeSeconds) : 1.f;
		ELEMENT_STATE& State = m_States[Element.strElementId];
		const bool_t bManualBurstOnly =
			Is_ManualBurstOnlyParticle(Element, Is_SourceVisualProgramElementAdmitted(Element));

		if (bManualBurstOnly)
		{
			// 고정 단계 사이에서 탐색을 멈추면 연속 방출 시계를 진행하지 않고 만료된 입자만 정리한다.
			auto next = State.Particles.begin();

			for (auto current = State.Particles.begin(); current != State.Particles.end(); ++current)
			{
				if (m_fSampleTimeSeconds >=
					Calculate_ManualParticleEndSeconds(current->iSpawnSimulationStep, current->fLifeTimeSeconds))
				{
					continue;
				}

				if (next != current)
				{
					*next = move(*current);
				}

				++next;
			}

			State.Particles.erase(next, State.Particles.end());
		}

		const bool_t bPresentationActive =
			bManualBurstOnly ? !State.Particles.empty()
							 : fPresentationTime >= 0.f &&
								   (fPresentationTime < fPresentationLifeTimeSeconds || m_bOwnerSustainedSourceLoops ||
									(m_fSourceLoopEndSeconds > 0.f && Element.SourceRecipe.bEnabled &&
									 m_fSampleTimeSeconds < m_fSourceLoopEndSeconds));
		const bool_t bGpuVisualOccurrence = Is_GpuVisualOccurrence(Element);
		const size_t iGpuOccurrence = m_Frame.GpuOccurrences.size();

		if (bGpuVisualOccurrence)
		{
			m_Frame.GpuOccurrences.push_back({&Element, bPresentationActive, 0u});
		}

		const size_t iElementRowBegin = m_Frame.Elements.size();
		const size_t iParticleRowBegin = m_Frame.Particles.size();
		const size_t iTrailRowBegin = m_Frame.Trails.size();
		const size_t iAfterImageRowBegin = m_Frame.AfterImages.size();

		if (!Can_EvaluateElementWorld(Element))
		{
			continue;
		}

		const bool_t bSourceVisualDecalParticle =
			Is_SourceVisualDecalParticle(Element, Is_SourceVisualProgramElementAdmitted(Element));
		const bool_t bParticleSimulationElement =
			Is_ParticleSimulationElement(Element, Is_SourceVisualProgramElementAdmitted(Element));

		if (bPresentationActive && !bParticleSimulationElement && EFFECT_ELEMENT_KIND::TRAIL != Element.eKind &&
			EFFECT_ELEMENT_KIND::LIGHT != Element.eKind && EFFECT_ELEMENT_KIND::SCREEN_POST != Element.eKind)
		{
			m_Frame.Elements.push_back(
				{&Element,
				 Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld),
				 Evaluate_Color(Element, T),
				 fLocalTime,
				 T});
		}

		if (bPresentationActive && EFFECT_ELEMENT_KIND::LIGHT == Element.eKind && Element.Detail.Light.bEnabled &&
			Element.Detail.Light.eProfile < EFFECT_LIGHT_PROFILE::END &&
			Element.Detail.Light.eStatus == EFFECT_PRESENTATION_RUNTIME_STATUS::RECONSTRUCTED_PROFILE)
		{
			const float4x4_t World = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
			const float3_t ColorOverLife = Evaluate_SourceVector(
				Element,
				"particlemodulecoloroverlife",
				"coloroverlife",
				T,
				fStableRandom,
				float3_t(1.f, 1.f, 1.f));
			const float3_t ColorScaleOverLife = Evaluate_SourceVector(
				Element,
				"particlemodulecolorscaleoverlife",
				"colorscaleoverlife",
				T,
				fStableRandom,
				float3_t(1.f, 1.f, 1.f));
			const f32_t fAlpha =
				Evaluate_SourceFloat(Element, "particlemodulecoloroverlife", "alphaoverlife", T, fStableRandom, 1.f) *
				Evaluate_SourceFloat(
					Element,
					"particlemodulecolorscaleoverlife",
					"alphascaleoverlife",
					T,
					fStableRandom,
					1.f);
			EFFECT_EVALUATED_LIGHT Light;
			Light.pElement = &Element;

			const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT* const pLightSupplemental =
				nullptr != m_pSourceVisualProgramProjection
					? m_pSourceVisualProgramProjection->Find_SupplementalElementByTargetElementId(Element.strElementId)
					: nullptr;
			const bool_t bBakedEdgeLight =
				nullptr != pLightSupplemental && pLightSupplemental->BakedEdgeLightPacket.has_value();

			if (bBakedEdgeLight)
			{
				if (!Evaluate_BakedEdgeLightWorldPosition(Element, RootWorld, Light.vWorldPosition))
				{
					continue;
				}
			}
			else
			{
				XMStoreFloat3(
					&Light.vWorldPosition,
					XMVector3TransformCoord(
						XMLoadFloat3(&Element.Detail.Particle.vInitialPositionMin),
						XMLoadFloat4x4(&World)));
			}

			Light.eProfile = Element.Detail.Light.eProfile;
			Light.fSpecularIntensity = Element.Detail.Light.fSpecularIntensity;

			if (Light.eProfile != EFFECT_LIGHT_PROFILE::POINT_RECONSTRUCTED_V1)
			{
				XMStoreFloat3(
					&Light.vWorldDirection,
					XMVector3TransformNormal(XMLoadFloat3(&Element.Detail.Light.vDirection), XMLoadFloat4x4(&World)));
				Light.fInnerConeDegrees = Element.Detail.Light.fInnerConeDegrees;
				Light.fOuterConeDegrees = Element.Detail.Light.fOuterConeDegrees;
			}

			Light.fRange = Element.Detail.Light.fRange;

			//Light도 현재 수명의 Color Multiply를 소비해야 Lerp가 일반 carrier와 일치한다.
			const float4_t LightMultiply = Evaluate_Color(Element, T).vColorMultiply;
			Light.fIntensity =
				Element.Detail.Light.fIntensity * (std::max)(0.f, fAlpha) * (std::max)(0.f, LightMultiply.w);
			Light.vColor = {
				Element.Detail.Light.vColor.x * LightMultiply.x * ColorOverLife.x * ColorScaleOverLife.x,
				Element.Detail.Light.vColor.y * LightMultiply.y * ColorOverLife.y * ColorScaleOverLife.y,
				Element.Detail.Light.vColor.z * LightMultiply.z * ColorOverLife.z * ColorScaleOverLife.z,
				Element.Detail.Light.vColor.w * LightMultiply.w};
			Light.vAmbient = Element.Detail.Light.vAmbient;
			Light.fFalloffExponent = Element.Detail.Light.fFalloffExponent;
			Light.fNormalizedLife = T;
			m_Frame.Lights.push_back(Light);
		}
		else if (
			bPresentationActive && EFFECT_ELEMENT_KIND::SCREEN_POST == Element.eKind &&
			Element.Detail.ScreenPost.bEnabled &&
			Element.Detail.ScreenPost.eProfile < EFFECT_SCREEN_POST_PROFILE::END &&
			Element.Detail.ScreenPost.eStatus == EFFECT_PRESENTATION_RUNTIME_STATUS::RECONSTRUCTED_PROFILE)
		{
			EFFECT_EVALUATED_SCREEN_POST Post;
			Post.pElement = &Element;
			Post.eProfile = Element.Detail.ScreenPost.eProfile;
			Post.iSourceOrder = static_cast<uint32_t>(iElement);
			Post.iRandomSeed = Element.Detail.ScreenPost.iRandomSeed;
			Post.fSampleTimeSeconds = fPresentationTime;

			const EFFECT_SCREEN_POST_DETAIL_DESC& PostDetail = Element.Detail.ScreenPost;
			Post.fIntensity = PostDetail.bIntensityLerp
								  ? PostDetail.fIntensity + (PostDetail.fIntensityEnd - PostDetail.fIntensity) * T
								  : PostDetail.fIntensity;
			Post.fSecondaryIntensity = Element.Detail.ScreenPost.fSecondaryIntensity;
			Post.fFrequency = Element.Detail.ScreenPost.fFrequency;
			Post.vTint = Element.Detail.ScreenPost.vTint;
			Post.fNormalizedLife = T;

			const float3_t SourceColor = Evaluate_SourceVector(
				Element,
				"particlemodulecoloroverlife",
				"coloroverlife",
				T,
				fStableRandom,
				float3_t(1.f, 1.f, 1.f));
			const float3_t SourceScale = Evaluate_SourceVector(
				Element,
				"particlemodulecolorscaleoverlife",
				"colorscaleoverlife",
				T,
				fStableRandom,
				float3_t(1.f, 1.f, 1.f));
			const float4_t& AuthoredColor = Element.Detail.Color.vColorMultiply;
			Post.vSourceColor = {
				SourceColor.x * SourceScale.x * AuthoredColor.x,
				SourceColor.y * SourceScale.y * AuthoredColor.y,
				SourceColor.z * SourceScale.z * AuthoredColor.z,
				Evaluate_SourceFloat(Element, "particlemodulecoloroverlife", "alphaoverlife", T, fStableRandom, 1.f) *
					Evaluate_SourceFloat(
						Element,
						"particlemodulecolorscaleoverlife",
						"alphascaleoverlife",
						T,
						fStableRandom,
						1.f) *
					AuthoredColor.w};
			Post.SourceWorld = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
			XMStoreFloat4x4(
				&Post.SourceEmitterWorld,
				Element.Detail.Particle.bLocalSpace ? XMLoadFloat4x4(&Post.SourceWorld) : XMMatrixIdentity());

			const float3_t SourceLocation = CCoordinate_UE3::Convert_Position(Evaluate_SourceVector(
				Element,
				"particlemodulelocation",
				"startlocation",
				0.f,
				fStableRandom,
				float3_t{}));

			XMStoreFloat4x4(
				&Post.SourceWorld,
				XMMatrixTranslation(SourceLocation.x, SourceLocation.y, SourceLocation.z) *
					XMLoadFloat4x4(&Post.SourceWorld));
			Post.fSourceCameraOffset =
				.01f *
				Evaluate_SourceFloat(Element, "particlemodulecameraoffset", "cameraoffset", T, fStableRandom, 0.f);

			for (const auto& Module : Element.SourceRecipe.Modules)
			{
				if (!SourceClass_Matches(Module, "particlemoduleparameterdynamic"))
				{
					continue;
				}

				for (uint32_t iParameter = 0u; iParameter < 4u; ++iParameter)
				{
					const auto& Paths = DYNAMIC_PARAMETER_PATHS[iParameter];
					const f32_t fTime = SourceBool(Module, Paths.strSpawnTimeOnly, false)    ? 0.f
										: SourceBool(Module, Paths.strUseEmitterTime, false) ? fPresentationTime
																							 : T;

					(&Post.vSourceDynamicParameter.x)[iParameter] = Evaluate_SourceFloat(
						Element,
						"particlemoduleparameterdynamic",
						Paths.strValue.data(),
						fTime,
						fStableRandom,
						1.f);
				}
			}

			if (EFFECT_SCREEN_POST_PROFILE::RGB_NOISE_RECONSTRUCTED_V1 == Post.eProfile)
			{
				Post.fSecondaryIntensity = Evaluate_SourceFloat(
					Element,
					"particlemoduleparameterdynamic",
					"dynamicparams[0].paramvalue",
					T,
					fStableRandom,
					Post.fSecondaryIntensity);
				Post.fIntensity = Evaluate_SourceFloat(
					Element,
					"particlemoduleparameterdynamic",
					"dynamicparams[1].paramvalue",
					T,
					fStableRandom,
					Post.fIntensity);
			}
			else if (EFFECT_SCREEN_POST_PROFILE::ZOOM_BLUR_RECONSTRUCTED_V1 == Post.eProfile)
			{
				Post.fIntensity = Evaluate_SourceFloat(
					Element,
					"particlemoduleparameterdynamic",
					"dynamicparams[0].paramvalue",
					T,
					fStableRandom,
					Post.fIntensity);
			}

			Post.fIntensity *= (std::max)(0.f,
										  Evaluate_SourceFloat(
											  Element,
											  "particlemodulecoloroverlife",
											  "alphaoverlife",
											  T,
											  fStableRandom,
											  1.f));
			m_Frame.ScreenPosts.push_back(Post);
		}

		const EFFECT_ELEMENT_DESC* pManualScaleElement = nullptr;

		if (!State.Particles.empty() && !Element.SourceRecipe.bEnabled && !Element.Detail.Particle.bLocalSpace)
		{
			pManualScaleElement = &Element;

			for (size_t iDepth = 0u; iDepth < Document.Elements.size(); ++iDepth)
			{
				const auto Master = m_TransformMasterIndices.find(pManualScaleElement->strElementId);

				// 판단 1. Master->second를 Document.Elements의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
				if (Master == m_TransformMasterIndices.end() || Master->second >= Document.Elements.size())
				{
					break;
				}

				pManualScaleElement = &Document.Elements[Master->second];
			}

			if (!pManualScaleElement->Detail.LinearLerp.bScale)
			{
				pManualScaleElement = nullptr;
			}
		}

		/* These source presentation inputs are immutable within an element.
		   Keep signed Size and age-dependent values in the particle loop. */
		const bool_t bHasParticles = !State.Particles.empty();
		const bool_t bMeshParticle = bHasParticles && Is_MeshParticle(Element);
		const matrix_t TypeDataPreRotation =
			bMeshParticle ? CCoordinate_UE3::Convert_Rotation(Element.Detail.Mesh.vSourceTypeDataRotationDegrees)
						  : XMMatrixIdentity();
		EFFECT_PARTICLE_SPRITE_ALIGNMENT eSpriteAlignment{};
		float2_t vSpritePivot{};
		bool_t bSourceImageFlipping = false;

		if (bHasParticles)
		{
			Resolve_SourceSpritePresentation(Element, eSpriteAlignment, vSpritePivot, bSourceImageFlipping);
		}

		float4x4_t ParticleElementWorld{};
		matrix_t InverseParticleElementWorld = XMMatrixIdentity();

		if (bHasParticles && Element.Detail.Particle.bLocalSpace)
		{
			ParticleElementWorld = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
			// Local-space particles share this exact root, including invalid results.
			// World-space particles retain their individual frozen birth roots.
			InverseParticleElementWorld = XMMatrixInverse(nullptr, XMLoadFloat4x4(&ParticleElementWorld));
		}

		bool_t bSourceMacroUV = false;
		float3_t SourceMacroUVWorldCenter{};
		f32_t fSourceMacroUVWorldRadius = 0.f;

		if (bHasParticles && Element.SourceRecipe.bEnabled)
		{
			const auto* Required = Find_SourceModule(Element, "particlemodulerequired");

			if (Required && SourceModule_Enabled(*Required) &&
				Find_SourceLiteral(*Required, "runtime.macrouv.radiuscm"))
			{
				const float3_t LocalPosition = CCoordinate_UE3::Convert_Position(float3_t(
					SourceNumber(*Required, "runtime.macrouv.position.x", 0.f),
					SourceNumber(*Required, "runtime.macrouv.position.y", 0.f),
					SourceNumber(*Required, "runtime.macrouv.position.z", 0.f)));
				const float4x4_t OccurrenceWorld =
					Element.Detail.Particle.bLocalSpace
						? ParticleElementWorld
						: Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);

				SourceMacroUVWorldCenter = Transform_Coord(LocalPosition, XMLoadFloat4x4(&OccurrenceWorld));
				// The source radius is already world-space: convert units only.
				fSourceMacroUVWorldRadius = SourceNumber(*Required, "runtime.macrouv.radiuscm", 0.f) * .01f;
				bSourceMacroUV = std::isfinite(SourceMacroUVWorldCenter.x) &&
								 std::isfinite(SourceMacroUVWorldCenter.y) &&
								 std::isfinite(SourceMacroUVWorldCenter.z) &&
								 std::isfinite(fSourceMacroUVWorldRadius) && fSourceMacroUVWorldRadius > 0.f;
			}
		}

		if (!Is_PortableAuthoredRibbonCarrier(Element))
		{
			for (const PARTICLE_STATE& Particle : State.Particles)
			{
				const f32_t ParticleT =
					Clamp01((Particle.bSourceZeroLifetime ? 0.f : Particle.fAgeSeconds / Particle.fLifeTimeSeconds));
				const float3_t Size =
					Element.SourceRecipe.bEnabled
						? Particle.vSize
						: float3_t(
							  Element.Detail.Particle.vStartSize.x +
								  (Element.Detail.Particle.vEndSize.x - Element.Detail.Particle.vStartSize.x) *
									  ParticleT,
							  Element.Detail.Particle.vStartSize.y +
								  (Element.Detail.Particle.vEndSize.y - Element.Detail.Particle.vStartSize.y) *
									  ParticleT,
							  0.f);
				float4x4_t AnimatedSpawnRoot{};

				if (nullptr != pManualScaleElement && !Compose_ManualParticleScaleLerpRoot(
														  pManualScaleElement->Detail,
														  Particle.fSpawnEmitterTimeSeconds,
														  m_fSampleTimeSeconds,
														  Particle.SpawnRootWorld,
														  AnimatedSpawnRoot))
				{
					m_strSourceVisualProgramStatus =
						"manual world-space scale lerp rejected an invalid scale: " + Element.strElementId;
					continue;
				}

				/* A world-space birth freezes the emitter position and orientation.
			   Its authored scale curve remains a visual animation at that origin. */
				const float4x4_t& ParticleRoot = Element.Detail.Particle.bLocalSpace ? ParticleElementWorld
												 : nullptr != pManualScaleElement    ? AnimatedSpawnRoot
																					 : Particle.SpawnRootWorld;
				const f32_t fDepthScale =
					bMeshParticle ? (Element.SourceRecipe.bEnabled ? Size.z : 0.5f * (Size.x + Size.y)) : 1.f;
				const float3_t WorldScale = bSourceVisualDecalParticle
												? float3_t(Size.x, Element.Detail.Decal.fDepth, Size.y)
												: float3_t(Size.x, Size.y, fDepthScale);
				const float3_t OrbitOffset = Evaluate_SourceOrbitOffset(Particle);
				const float3_t Position = Add3(Particle.vPosition, OrbitOffset);
				const matrix_t ParticleRotation =
					bMeshParticle ? CCoordinate_UE3::Convert_Rotation(Particle.vSourceMeshRotationDegrees) *
										XMMatrixRotationRollPitchYaw(
											XMConvertToRadians(Particle.vRotationDegrees.x),
											XMConvertToRadians(Particle.vRotationDegrees.y),
											XMConvertToRadians(Particle.vRotationDegrees.z))
								  : XMMatrixRotationRollPitchYaw(
										XMConvertToRadians(Particle.vRotationDegrees.x),
										XMConvertToRadians(Particle.vRotationDegrees.y),
										XMConvertToRadians(Particle.vRotationDegrees.z));
				const matrix_t World = TypeDataPreRotation * XMMatrixScaling(WorldScale.x, WorldScale.y, WorldScale.z) *
									   ParticleRotation * XMMatrixTranslation(Position.x, Position.y, Position.z) *
									   XMLoadFloat4x4(&ParticleRoot);
				EFFECT_EVALUATED_PARTICLE Evaluated;
				Evaluated.pElement = &Element;
				Evaluated.bSourceMacroUV = bSourceMacroUV;
				Evaluated.vSourceMacroUVWorldCenter = SourceMacroUVWorldCenter;
				Evaluated.fSourceMacroUVWorldRadius = fSourceMacroUVWorldRadius;
				XMStoreFloat4x4(&Evaluated.World, World);
				XMStoreFloat4x4(
					&Evaluated.SourceEmitterWorld,
					Element.Detail.Particle.bLocalSpace ? XMLoadFloat4x4(&ParticleElementWorld)
					: Element.Detail.Sprite.bFollowEmitterAxisRotation && Element.SourceRecipe.bEnabled &&
							eSpriteAlignment >= EFFECT_PARTICLE_SPRITE_ALIGNMENT::AXIS_POSITIVE_X &&
							eSpriteAlignment <= EFFECT_PARTICLE_SPRITE_ALIGNMENT::ROTATE_Z
						? XMLoadFloat4x4(&ParticleRoot)
						: XMMatrixIdentity());

				const float4_t ElementColor = Evaluate_Color(Element, ParticleT).vColorMultiply;

				if (Element.SourceRecipe.bEnabled)
				{
					float4_t currentColor{};

					if (!Evaluate_CurrentParticleColor(Particle, currentColor, m_strSourceVisualProgramStatus))
					{
						continue;
					}

					Evaluated.Color = {
						ElementColor.x * currentColor.x,
						ElementColor.y * currentColor.y,
						ElementColor.z * currentColor.z,
						ElementColor.w * currentColor.w};
				}
				else
				{
					Evaluated.Color = ElementColor;

					/* Ring Fill and Linear Reveal alpha are explicitly authored. The
				   legacy implicit particle fade would dim their completed carrier
				   before the authored dissolve window owns disappearance. */
					if (!Element.Detail.Mesh.RingFill.bEnabled && !Element.Detail.Sprite.LinearReveal.bEnabled)
					{
						Evaluated.Color.w *= 1.f - ParticleT;
					}
				}

				Evaluated.vDynamicParameter = Particle.vDynamicParameter;

				if (!Element.SourceRecipe.bEnabled)
				{
					const EFFECT_PARTICLE_DESC& ParticleDesc = Element.Detail.Particle;
					const f32_t* pStart = &ParticleDesc.vDynamicParameterStart.x;
					const f32_t* pEnd = &ParticleDesc.vDynamicParameterEnd.x;
					f32_t* pEvaluated = &Evaluated.vDynamicParameter.x;

					for (uint32_t iComponent = 0u; iComponent < 4u; ++iComponent)
					{
						if (0u != (ParticleDesc.iDynamicParameterComponentMask & (1u << iComponent)))
						{
							pEvaluated[iComponent] =
								pStart[iComponent] + (pEnd[iComponent] - pStart[iComponent]) * ParticleT;
						}
					}
				}

				/* A billboard is rebuilt from the camera each frame, so this roll is
			   the only rotation it has. The authored rate turns the constant
			   offset into an actual spin over the particle's own age. */
				Evaluated.fSpriteRotationDegrees =
					Particle.vRotationDegrees.z +
					(!Element.SourceRecipe.bEnabled ? Particle.vRotationRateDegreesPerSecond.z * Particle.fAgeSeconds
													: 0.f) +
					Element.Detail.Sprite.fBillboardRollDegrees +
					Element.Detail.Sprite.fBillboardRollDegreesPerSecond * Particle.fAgeSeconds;
				Evaluated.fCameraOffset = Particle.fCameraOffset;
				Evaluated.eSpriteAlignment = eSpriteAlignment;
				Evaluated.vSpritePivot = vSpritePivot;
				Evaluated.bSourceImageFlipping = bSourceImageFlipping;

				if (Evaluated.bSourceImageFlipping)
				{
					Evaluated.vSourceImageFlipSign = {Size.x < 0.f ? -1.f : 1.f, Size.y < 0.f ? -1.f : 1.f};
				}

				const float3_t SourceVelocity = Multiply3(Particle.vVelocity, Particle.vVelocityScale);
				const float3_t EvaluatedVelocity = Add3(
					SourceVelocity,
					Transform_Normal(
						Particle.vTargetAttractorWorldVelocity,
						Element.Detail.Particle.bLocalSpace ? InverseParticleElementWorld
															: Inverse_ParticleRoot(ParticleRoot)));

				XMStoreFloat3(
					&Evaluated.vWorldVelocity,
					XMVector3TransformNormal(XMLoadFloat3(&EvaluatedVelocity), XMLoadFloat4x4(&ParticleRoot)));
				Evaluated.fSubImageIndex = Particle.fSubImageIndex;
				Evaluated.fDistributionRandom = Particle.fDistributionRandom;
				Evaluated.fNormalizedLife = ParticleT;

				if (bSourceVisualDecalParticle)
				{
					EFFECT_EVALUATED_ELEMENT DecalParticle;
					DecalParticle.pElement = &Element;
					DecalParticle.World = Evaluated.World;

					const auto* DecalType = Find_SourceModule(Element, "efparticlemoduletypedatadecal");

					if (nullptr != DecalType &&
						Element.Material.SourceMaterial.strRuntimeShaderProfileId.starts_with("effect.ue3.kouku-"))
					{
						// The existing ground projector rays along -Y. Its normalized cube
						// is centered between the source near/far planes (UE centimeters).
						const f32_t Near = SourceNumber(*DecalType, "nearplane", 0.f);
						const f32_t Far = SourceNumber(*DecalType, "farplane", 0.f);
						const f32_t CenterY = -.005f * (Near + Far);
						const f32_t SourceRoll = SourceNumber(*DecalType, "rotation.degrees.roll", 0.f);
						const matrix_t Root = XMLoadFloat4x4(&ParticleRoot);
						vector_t RootScale{}, RootRotation{}, RootTranslation{};

						if (!(Far > Near) || !XMMatrixDecompose(&RootScale, &RootRotation, &RootTranslation, Root))
						{
							continue;
						}

						const f32_t RootYaw = std::atan2(-ParticleRoot._13, ParticleRoot._11);

						// Yaw-only affects projector orientation, while the particle origin
						// still uses the full original bone transform and source position.
						const vector_t Origin = XMVector3TransformCoord(XMLoadFloat3(&Position), Root);
						const matrix_t DecalWorld =
							XMMatrixScaling(Size.x, (Far - Near) * .01f, Size.y) *
							XMMatrixRotationY(XMConvertToRadians(Particle.vRotationDegrees.y + SourceRoll)) *
							XMMatrixTranslation(0.f, CenterY, 0.f) * XMMatrixScalingFromVector(RootScale) *
							XMMatrixRotationY(RootYaw) * XMMatrixTranslationFromVector(Origin);

						XMStoreFloat4x4(&DecalParticle.World, DecalWorld);
					}

					DecalParticle.Color = Element.Detail.Color;
					DecalParticle.Color.vColorMultiply = Evaluated.Color;
					DecalParticle.fLocalTimeSeconds = Particle.fAgeSeconds;
					DecalParticle.fNormalizedLife = ParticleT;
					DecalParticle.bWorldOwnsDecalProjectionVolume = true;
					m_Frame.Elements.push_back(std::move(DecalParticle));
				}
				else
				{
					m_Frame.Particles.push_back(Evaluated);
				}
			}
		}

		EFFECT_EVALUATED_TRAIL BakedTrail;

		if (Build_BakedAnimationTrail(Element, RootWorld, BakedTrail))
		{
			if (BakedTrail.EdgePairs.size() >= 2u)
			{
				m_Frame.Trails.push_back(std::move(BakedTrail));
			}
		}
		else if (!State.TrailPoints.empty())
		{
			EFFECT_EVALUATED_TRAIL Trail;
			Trail.pElement = &Element;
			Trail.Points.assign(State.TrailPoints.begin(), State.TrailPoints.end());

			const auto* ribbon = Is_PortableAuthoredRibbonCarrier(Element)
									 ? Find_SourceModule(Element, "particlemoduletypedataribbon")
									 : nullptr;
			const float elapsed = m_fSampleTimeSeconds - Element.Detail.Timing.fStartDelaySeconds -
								  Element.SourceRecipe.fEmitterDelaySeconds;
			const float emissionWindow = Element.SourceRecipe.iEmitterLoopCount == 0u
											 ? Element.Detail.Timing.fLifeTimeSeconds
											 : Element.SourceRecipe.fEmitterDurationSeconds *
												   static_cast<float>(Element.SourceRecipe.iEmitterLoopCount);
			const bool boundedLoop = m_fSourceLoopEndSeconds > 0.f && Element.SourceRecipe.iEmitterLoopCount == 0u;
			const bool emissionActive = elapsed >= 0.f && (boundedLoop ? m_fSampleTimeSeconds < m_fSourceLoopEndSeconds
																	   : elapsed < emissionWindow);

			// The explicit source segment is presentation geometry, not a birth.
			// Sample at the final render clock so it also vanishes exactly at end;
			// source particles, RNG, distance accumulation and tails stay unchanged.
			if (ribbon && !SourceBool(*ribbon, "bclipsourcesegement", true) && emissionActive)
			{
				const float3_t headPosition =
					Get_Translation(Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld));
				const float distanceSquared = DistanceSquared(headPosition, Trail.Points.back().vWorldPosition);
				const size_t maxPoints = (std::min)(size_t{512u}, static_cast<size_t>(Element.Detail.Trail.iMaxPoints));

				if (distanceSquared > 1.e-10f && std::isfinite(distanceSquared) && maxPoints >= 2u)
				{
					auto head = Trail.Points.back();
					head.vWorldPosition = headPosition;
					head.fCumulativeDistance += std::sqrt(distanceSquared);
					Trail.Points.push_back(head);

					if (Trail.Points.size() > maxPoints)
					{
						Trail.Points.erase(Trail.Points.begin(), Trail.Points.end() - maxPoints);
					}
				}
			}

			m_Frame.Trails.push_back(std::move(Trail));
		}

		// 판단 2. m_Frame.AfterImages에 넣을 값은 State.AfterImages의 각 항목에서 가져온다.
		for (const AFTERIMAGE_STATE& AfterImage : State.AfterImages)
		{
			const f32_t Age = Clamp01(AfterImage.fAgeSeconds / Element.Detail.Timing.fAfterImageSeconds);

			m_Frame.AfterImages.push_back(
				{&Element, AfterImage.World, std::pow(1.f - Age, Element.Detail.AfterImage.fAlphaExponent)});
		}

		if (bGpuVisualOccurrence)
		{
			const size_t iCandidateRowCount =
				(m_Frame.Elements.size() - iElementRowBegin) + (m_Frame.Particles.size() - iParticleRowBegin) +
				(m_Frame.Trails.size() - iTrailRowBegin) + (m_Frame.AfterImages.size() - iAfterImageRowBegin);
			EFFECT_EVALUATED_GPU_OCCURRENCE& Occurrence = m_Frame.GpuOccurrences[iGpuOccurrence];
			Occurrence.iCandidateRowCount = static_cast<uint32_t>(iCandidateRowCount);
			Occurrence.bActive = Occurrence.bActive || 0u < iCandidateRowCount;
		}
	}

	m_bFrameInputsDirty = pParticleSelection != nullptr;
}

// Element.SourceRecipe.Modules의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
bool_t CEffectPlayback::Is_UnpresentedShowtimeBurst(const EFFECT_ELEMENT_DESC& Element) const
{
	const auto& recipe = Element.SourceRecipe;

	if (!m_bShowtimeBurstPresentation || !recipe.bEnabled || recipe.strRendererShape != "sprite" ||
		recipe.iEmitterLoopCount != 1u || recipe.Bursts.size() != 1u || recipe.Bursts.front().fTimeSeconds != 0.f ||
		recipe.Bursts.front().iCountMaximum > 64u || Element.Detail.Particle.fSpawnRatePerSecond != 0.f ||
		m_PresentedShowtimeBursts.contains(&Element))
	{
		return false;
	}

	bool source = false;

	for (const auto& module : recipe.Modules)
	{
		if (module.strClassName == "particlemodulerequired" &&
			(module.strObjectPath.starts_with("fx_mn_rpct_07_v.par_v_rpct_signature_01_1_loc_int.") ||
			 module.strObjectPath.starts_with("fx_mn_rpct_07_v.par_v_rpct_signalshot_01_loc_int.")))
		{
			source = true;
			break;
		}
	}

	const auto state = m_States.find(Element.strElementId);

	// 판단 1. m_States의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (!source || state == m_States.end() || state->second.Particles.empty() || state->second.Particles.size() > 64u)
	{
		return false;
	}

	// 판단 2. state->second.Particles의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& particle : state->second.Particles)
	{
		if (!(particle.fLifeTimeSeconds > 0.f && particle.fLifeTimeSeconds <= .075f))
		{
			return false;
		}
	}

	return true;
}

// m_bShowtimeBurstPresentation 조건이 꺼진 경우 이 단계에서 반환한다. 입력 RootWorld와 &selected를 Rebuild_Frame에 전달한다.
void CEffectPlayback::Capture_MissedShowtimeBursts(const float4x4_t& RootWorld)
{
	if (!m_bShowtimeBurstPresentation)
	{
		return;
	}

	unordered_set<const EFFECT_ELEMENT_DESC*> selected;

	for (const auto& element : Get_StagedDocument().Elements)
	{
		if (Is_UnpresentedShowtimeBurst(element))
		{
			selected.insert(&element);
		}
	}

	if (selected.empty())
	{
		return;
	}

	// Only the selected short bursts evaluate here; smoke, trails, lights and
	// the rest of the document still rebuild once at the final display clock.
	Rebuild_Frame(RootWorld, &selected);

	// 판단 1. candidates에 넣을 값은 selected의 각 항목에서 가져온다.
	for (const auto* element : selected)
	{
		std::vector<EFFECT_EVALUATED_PARTICLE> candidates;
		float score = 0.f;

		// 판단 1-1. candidates에 넣을 값은 m_Frame.Particles의 각 항목에서 가져온다.
		for (const auto& particle : m_Frame.Particles)
		{
			if (particle.pElement == element && particle.Color.w > 0.f)
			{
				auto& snapshot = candidates.emplace_back(particle);
				snapshot.fMaterialSampleTimeSeconds = m_fSampleTimeSeconds;
				score += particle.Color.w;
			}
		}

		// 판단 1-2. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (candidates.empty())
		{
			continue;
		}

		size_t otherRows = 0u;

		for (const auto& [other, rows] : m_MissedShowtimeBursts)
		{
			if (other != element)
			{
				otherRows += rows.size();
			}
		}

		if (otherRows + candidates.size() > 256u)
		{
			continue;
		}

		auto& retained = m_MissedShowtimeBursts[element];
		float previousScore = 0.f;

		for (const auto& particle : retained)
		{
			previousScore += particle.Color.w;
		}

		if (score > previousScore)
		{
			retained = std::move(candidates);
		}
	}
}

// m_bShowtimeBurstPresentation 조건이 꺼진 경우 이 단계에서 반환한다.
void CEffectPlayback::Append_MissedShowtimeBursts()
{
	if (!m_bShowtimeBurstPresentation)
	{
		return;
	}

	for (const auto& source : Get_StagedDocument().Elements)
	{
		const auto* element = &source;
		const auto retained = m_MissedShowtimeBursts.find(element);

		// 판단 1. m_MissedShowtimeBursts의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (retained == m_MissedShowtimeBursts.end())
		{
			continue;
		}

		const auto& candidates = retained->second;
		bool visible = false;

		for (const auto& particle : m_Frame.Particles)
		{
			if (particle.pElement == element && particle.Color.w > 0.f)
			{
				visible = true;
				break;
			}
		}

		if (!visible)
		{
			// 같은 요소의 투명한 마지막 행을 지우고 문서 순서에 맞게 보존한 표본을 넣는다.
			auto& particles = m_Frame.Particles;
			const auto removed = std::ranges::remove(particles, element, &EFFECT_EVALUATED_PARTICLE::pElement);
			particles.erase(removed.begin(), removed.end());

			auto insertion = particles.begin();

			while (insertion != particles.end() && (!insertion->pElement || insertion->pElement <= element))
			{
				++insertion;
			}

			m_Frame.Particles.insert(insertion, candidates.begin(), candidates.end());

			for (auto& occurrence : m_Frame.GpuOccurrences)
			{
				if (occurrence.pElement == element)
				{
					occurrence.bActive = true;
					occurrence.iCandidateRowCount = static_cast<uint32_t>(candidates.size());
				}
			}
		}

		m_PresentedShowtimeBursts.insert(element);
	}

	Mark_ShowtimeBurstsPresented();
}

// m_bShowtimeBurstPresentation 조건이 꺼진 경우 이 단계에서 반환한다.
void CEffectPlayback::Mark_ShowtimeBurstsPresented()
{
	if (!m_bShowtimeBurstPresentation)
	{
		return;
	}

	for (const auto& particle : m_Frame.Particles)
	{
		// 판단 1. 화면에 실제로 표시 가능한 알파를 가진 버스트만 재생 이력에 기록한다. 투명한 표본이 나왔다는 이유로 다음 유효한 버스트까지 이미 본 것으로 표시하지 않는다.
		if (particle.pElement && particle.Color.w > 0.f && Is_UnpresentedShowtimeBurst(*particle.pElement))
		{
			m_PresentedShowtimeBursts.insert(particle.pElement);
		}
	}
}

NS_END
