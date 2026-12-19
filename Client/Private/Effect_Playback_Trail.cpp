#include "Effect_Playback_Internal.h"

// 최근 위치 또는 사전에 기록한 본 궤적에서 잔상과 연결된 궤적을 생성한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

// 호출 위치 · CEffectPlayback::Step
// State.TrailPoints에 먼저 들어온 항목을 처리한 뒤 큐에서 제거한다.
void CEffectPlayback::Sample_Trail(
	const EFFECT_ELEMENT_DESC& Element, ELEMENT_STATE& State, const f32_t fFixedDelta, const float4x4_t& RootWorld)
{
	if (Element.RuntimeCarrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_BEAM_V1)
	{
		// Target Beam2 is a simultaneous source/target strip, not a history of
		// emitter positions. Its original Target LUT is sampled in emitter seconds.
		State.TrailPoints.clear();

		const float elapsed =
			m_fSampleTimeSeconds - Element.Detail.Timing.fStartDelaySeconds - Element.SourceRecipe.fEmitterDelaySeconds;
		const float duration = Element.SourceRecipe.fEmitterDurationSeconds;
		const float window = Element.SourceRecipe.iEmitterLoopCount == 0u
								 ? Element.Detail.Timing.fLifeTimeSeconds
								 : duration * Element.SourceRecipe.iEmitterLoopCount;

		if (elapsed < 0.f || elapsed >= window || !Can_EvaluateElementWorld(Element))
		{
			return;
		}

		const float emitterTime = duration > 0.f ? std::fmod(elapsed, duration) : elapsed;
		const auto* type = Find_SourceModule(Element, "particlemoduletypedatabeam2");
		const float life = Element.Detail.Trail.fPointLifeTimeSeconds;
		const float age = (std::min)(.999999f, emitterTime / (std::max)(life, .000001f));
		const float random = float(Element.Detail.Particle.iRandomSeed % 65521u) / 65521.f;
		const auto target = CCoordinate_UE3::Convert_Position(
			Evaluate_SourceVector(Element, "particlemodulebeamtarget", "target", emitterTime, random, float3_t{}));
		const auto source = CCoordinate_UE3::Convert_Position(
			Evaluate_SourceVector(Element, "particlemodulelocation", "startlocation", emitterTime, random, float3_t{}));
		auto delta = Add3(target, Scale3(source, -1.f));
		const float distance = std::sqrt(DistanceSquared(source, target));
		const float speed = type ? float(SourceNumber(*type, "speed", 0.0)) * .01f : 0.f;

		if (speed > 0.f && distance > .000001f)
		{
			delta = Scale3(delta, (std::min)(1.f, emitterTime * speed / distance));
		}

		const auto world = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
		const auto matrix = XMLoadFloat4x4(&world);
		const auto startColor =
			Evaluate_SourceVector(Element, "particlemodulecolor", "startcolor", 0.f, random, float3_t(1, 1, 1));
		const auto color =
			Evaluate_SourceVector(Element, "particlemodulecoloroverlife", "coloroverlife", age, random, startColor);
		const auto colorScale = Evaluate_SourceVector(
			Element,
			"particlemodulecolorscaleoverlife",
			"colorscaleoverlife",
			age,
			random,
			float3_t(1, 1, 1));
		const float alpha =
			Evaluate_SourceFloat(
				Element,
				"particlemodulecoloroverlife",
				"alphaoverlife",
				age,
				random,
				Evaluate_SourceFloat(Element, "particlemodulecolor", "startalpha", 0.f, random, 1.f)) *
			Evaluate_SourceFloat(Element, "particlemodulecolorscaleoverlife", "alphascaleoverlife", age, random, 1.f);
		const auto size = Evaluate_SourceVector(Element, "particlemodulesize", "startsize", 0.f, random, float3_t{});
		EFFECT_EVALUATED_TRAIL_POINT first;
		first.vWorldPosition = Transform_Coord(source, matrix);
		first.fNormalizedAge = age;
		first.fSourceWidth = std::abs(size.x) * .01f * XMVectorGetX(XMVector3Length(matrix.r[0]));
		first.vSourceColor = {color.x * colorScale.x, color.y * colorScale.y, color.z * colorScale.z, alpha};
		first.vDynamicParameter = {1.f, 1.f, 1.f, 1.f};
		first.iSourceColorComponentMask = first.iDynamicParameterComponentMask = 0x0fu;

		auto last = first;
		last.vWorldPosition = Transform_Coord(Add3(source, delta), matrix);
		last.fCumulativeDistance = std::sqrt(DistanceSquared(first.vWorldPosition, last.vWorldPosition));

		if (last.fCumulativeDistance > .000001f)
		{
			State.TrailPoints.push_back(first);
			State.TrailPoints.push_back(last);
		}

		return;
	}

	if (Is_PortableAuthoredRibbonCarrier(Element))
	{
		// Cascade ribbon particles own birth time, lifetime, LocationEmitter,
		// velocity, width, color and dynamic parameters through the ordinary
		// ordered particle simulation. Geometry only connects that live stream.
		State.TrailPoints.clear();

		const auto world = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
		const size_t begin = State.Particles.size() > Element.Detail.Trail.iMaxPoints
								 ? State.Particles.size() - Element.Detail.Trail.iMaxPoints
								 : 0u;

		for (size_t index = begin; index < State.Particles.size(); ++index)
		{
			const auto& particle = State.Particles[index];
			const auto matrix = XMLoadFloat4x4(Element.Detail.Particle.bLocalSpace ? &world : &particle.SpawnRootWorld);
			EFFECT_EVALUATED_TRAIL_POINT point;
			point.vWorldPosition = Transform_Coord(particle.vPosition, matrix);
			point.fNormalizedAge =
				(std::min)(.999999f,
						   (particle.bSourceZeroLifetime ? 0.f : particle.fAgeSeconds / particle.fLifeTimeSeconds));
			point.fSourceWidth = std::abs(particle.vSize.x) * XMVectorGetX(XMVector3Length(matrix.r[0]));
			point.vSourceColor = particle.vColor;
			point.vDynamicParameter = particle.vDynamicParameter;
			point.iSourceColorComponentMask = point.iDynamicParameterComponentMask = 0x0fu;

			// 판단 1. State.TrailPoints에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			if (!State.TrailPoints.empty())
			{
				point.fCumulativeDistance =
					State.TrailPoints.back().fCumulativeDistance +
					std::sqrt(DistanceSquared(point.vWorldPosition, State.TrailPoints.back().vWorldPosition));
			}

			State.TrailPoints.push_back(point);
		}

		return;
	}

	const bool_t bDirectAuthoredFlowRibbon01 =
		!Is_SourceVisualProgramElementAdmitted(Element) && Has_EffectFlowRibbon01TrailContract(Element);
	const auto* SourceTrailProgram = Find_ArtistProgram(Element.Material.SourceMaterial.strRuntimeShaderProfileId);
	const bool_t bKoukuNativeRibbon =
		Is_CascadeRibbonTarget(Element) && SourceTrailProgram && SourceTrailProgram->strRendererShape == "ribbon" &&
		Element.RuntimeCarrier.eKind == EFFECT_AUTHORED_RUNTIME_CARRIER_KIND::CASCADE_RIBBON_V1;
	bool_t bCascadeRibbon = bDirectAuthoredFlowRibbon01 || bKoukuNativeRibbon;
	bool_t bAnimationTrail = false;
	bool_t bBakedEdgeAnimationTrail = false;

	if (Is_SourceVisualProgramElementAdmitted(Element))
	{
		/* Reconstructed Artist and admitted BA documents share this consumer.
		   Reconstructed execution owns its already-validated source closure;
		   generic visual programs additionally require the immutable row/target
		   family match established during token staging. */
		if (m_bReconstructedSourceRuntimeActive)
		{
			bCascadeRibbon = Is_CascadeRibbonTarget(Element);
		}

		// 판단 2. m_pSourceVisualProgramProjection의 참조를 얻은 경우에만 멤버 Find_RowByTargetElementId에 접근한다.
		if (nullptr != m_pSourceVisualProgramProjection)
		{
			const EFFECT_VISUAL_PROGRAM_ROW* const pRow =
				m_pSourceVisualProgramProjection->Find_RowByTargetElementId(Element.strElementId);
			const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT* const pSupplemental =
				m_pSourceVisualProgramProjection->Find_SupplementalElementByTargetElementId(Element.strElementId);

			bCascadeRibbon =
				bCascadeRibbon || (nullptr != pRow && pRow->eFamily == EFFECT_VISUAL_PROGRAM_FAMILY::CASCADE_RIBBON) ||
				(nullptr != pSupplemental && pSupplemental->eFamily == EFFECT_VISUAL_PROGRAM_FAMILY::CASCADE_RIBBON);
			bAnimationTrail =
				nullptr != pSupplemental && pSupplemental->eFamily == EFFECT_VISUAL_PROGRAM_FAMILY::ANIMATION_TRAIL;
			bBakedEdgeAnimationTrail = bAnimationTrail && pSupplemental->AnimationTrailPacket.has_value() &&
									   2u == pSupplemental->AnimationTrailPacket->iPacketVersion;
		}
	}

	const bool_t bSourceVisualTrail = bCascadeRibbon || bAnimationTrail;
	const bool_t bFlowRibbon01 = bCascadeRibbon && Has_EffectFlowRibbon01TrailContract(Element);
	const bool_t bRibbonLiquid01ParentDefault =
		Element.SourceRecipe.bEnabled && Element.Material.Execution.bEnabled &&
		Element.Material.Execution.eBackend == EFFECT_MATERIAL_EXECUTION_BACKEND::RUNTIME_MATERIAL_V2 &&
		Element.Material.Execution.iOpcode == 20u;

	if (bBakedEdgeAnimationTrail)
	{
		State.TrailPoints.clear();
		State.fTrailSampleAccumulator = 0.f;
		State.fTrailCumulativeDistance = 0.f;
		return;
	}

	constexpr f32_t SOURCE_VISUAL_RIBBON_TIME_EPSILON_SECONDS = 1e-6f;
	// 이 단계에서만 원본 모듈과 리본 종류를 빌린다. 기존 점과 새 점에 같은 색·폭 계산을 사용한다.
	struct TRAIL_POINT_SAMPLER final
	{
		bool EvaluateDeterministicFloat(
			const char_t* pModuleClass, string_view PropertyPath, f32_t fTime, f32_t& fOutValue) const
		{
			const EFFECT_SOURCE_MODULE_DESC* pModule = Find_SourceModule(Element, pModuleClass);
			const EFFECT_DISTRIBUTION_DESC* pDistribution = Find_SourceDistribution(pModule, PropertyPath);

			if (nullptr == pDistribution || 1u != pDistribution->iOperation ||
				Uses_ImplicitAlphaIdentity(*pDistribution, PropertyPath))
			{
				return false;
			}

			const f32_t fValue = CEffectDistribution::Evaluate(*pDistribution, fTime, float4_t{}).x;

			// 판단 1. fValue가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(fValue))
			{
				return false;
			}

			fOutValue = fValue;

			return true;
		}

		bool EvaluateDeterministicVector(
			const char_t* pModuleClass,
			string_view PropertyPath,
			f32_t fTime,
			const float3_t& Fallback,
			float3_t& vOutValue) const
		{
			const EFFECT_SOURCE_MODULE_DESC* pModule = Find_SourceModule(Element, pModuleClass);
			const EFFECT_DISTRIBUTION_DESC* pDistribution = Find_SourceDistribution(pModule, PropertyPath);

			// 판단 1. pDistribution의 멤버 LookupTable에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == pDistribution || 1u != pDistribution->iOperation)
			{
				return false;
			}

			const bool_t bImplicitIdentity =
				pDistribution->LookupTable.empty() && pDistribution->Keys.empty() &&
				pDistribution->vDefaultMinimum.x == 0.f && pDistribution->vDefaultMinimum.y == 0.f &&
				pDistribution->vDefaultMinimum.z == 0.f && pDistribution->vDefaultMaximum.x == 0.f &&
				pDistribution->vDefaultMaximum.y == 0.f && pDistribution->vDefaultMaximum.z == 0.f;

			if (bImplicitIdentity)
			{
				vOutValue = Fallback;
				return true;
			}

			const float4_t Value = CEffectDistribution::Evaluate(*pDistribution, fTime, float4_t{});

			// 판단 2. Value.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(Value.x) || !std::isfinite(Value.y) || !std::isfinite(Value.z))
			{
				return false;
			}

			vOutValue = {Value.x, Value.y, Value.z};

			return true;
		}

		bool EvaluateIdentityFloat(
			const char_t* pModuleClass, string_view PropertyPath, f32_t fTime, f32_t fFallback, f32_t& fOutValue) const
		{
			const EFFECT_SOURCE_MODULE_DESC* pModule = Find_SourceModule(Element, pModuleClass);
			const EFFECT_DISTRIBUTION_DESC* pDistribution = Find_SourceDistribution(pModule, PropertyPath);

			if (nullptr == pDistribution || 1u != pDistribution->iOperation)
			{
				return false;
			}

			if (Uses_ImplicitAlphaIdentity(*pDistribution, PropertyPath))
			{
				fOutValue = fFallback;
				return true;
			}

			const f32_t fValue = CEffectDistribution::Evaluate(*pDistribution, fTime, float4_t{}).x;

			// 판단 1. fValue가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(fValue))
			{
				return false;
			}

			fOutValue = fValue;

			return true;
		}

		void Apply_WidthScale(float3_t& WidthScale, const char_t* pClass, const char_t* pProperty, f32_t fTime) const
		{
			float3_t Scale{};

			if (EvaluateDeterministicVector(pClass, pProperty, fTime, float3_t(1.f, 1.f, 1.f), Scale))
			{
				WidthScale = Multiply3(WidthScale, Scale);
			}
		}

		void Update_Payload(EFFECT_EVALUATED_TRAIL_POINT& Point) const
		{
			Point.vSourceColor = {1.f, 1.f, 1.f, 1.f};
			Point.vDynamicParameter = {};
			Point.fSourceWidth = 0.f;
			Point.iSourceColorComponentMask = 0u;
			Point.iDynamicParameterComponentMask = 0u;

			if (bFlowRibbon01 || bKoukuNativeRibbon)
			{
				float3_t StartColor{};
				float3_t ColorScale{};
				f32_t fStartAlpha = 0.f;
				f32_t fAlphaScale = 0.f;
				const bool_t bColorExact =
					EvaluateDeterministicVector(
						"particlemodulecolor",
						"startcolor",
						0.f,
						float3_t(1.f, 1.f, 1.f),
						StartColor) &&
					EvaluateDeterministicVector(
						"particlemodulecolorscaleoverlife",
						"colorscaleoverlife",
						Point.fNormalizedAge,
						float3_t(1.f, 1.f, 1.f),
						ColorScale) &&
					EvaluateIdentityFloat("particlemodulecolor", "startalpha", 0.f, 1.f, fStartAlpha) &&
					EvaluateIdentityFloat(
						"particlemodulecolorscaleoverlife",
						"alphascaleoverlife",
						Point.fNormalizedAge,
						1.f,
						fAlphaScale);

				if (bColorExact)
				{
					Point.vSourceColor = {
						StartColor.x * ColorScale.x,
						StartColor.y * ColorScale.y,
						StartColor.z * ColorScale.z,
						fStartAlpha * fAlphaScale};

					if (std::isfinite(Point.vSourceColor.x) && std::isfinite(Point.vSourceColor.y) &&
						std::isfinite(Point.vSourceColor.z) && std::isfinite(Point.vSourceColor.w))
					{
						Point.iSourceColorComponentMask = 0x0fu;
					}
				}

				float3_t StartSize{};
				float3_t WidthScale(1.f, 1.f, 1.f);

				if (EvaluateDeterministicVector("particlemodulesize", "startsize", 0.f, float3_t{}, StartSize))
				{
					Apply_WidthScale(
						WidthScale,
						"particlemodulesizescalebytime",
						"sizescalebytime",
						Point.fNormalizedAge * Element.Detail.Trail.fPointLifeTimeSeconds);
					Apply_WidthScale(WidthScale, "particlemodulesizescale", "sizescale", Point.fNormalizedAge);
					Apply_WidthScale(
						WidthScale,
						"particlemodulesizemultiplylife",
						"lifemultiplier",
						Point.fNormalizedAge);
					Point.fSourceWidth = std::abs(StartSize.x * WidthScale.x) * 0.01f;
				}
			}
			else
			{
				f32_t fStartAlpha = 0.f;
				f32_t fAlphaScale = 0.f;
				const bool_t bStartAlphaValid =
					bRibbonLiquid01ParentDefault
						? EvaluateIdentityFloat("particlemodulecolor", "startalpha", 0.f, 1.f, fStartAlpha)
						: EvaluateDeterministicFloat("particlemodulecolor", "startalpha", 0.f, fStartAlpha);
				const bool_t bAlphaScaleValid = bRibbonLiquid01ParentDefault ? EvaluateIdentityFloat(
																				   "particlemodulecolorscaleoverlife",
																				   "alphascaleoverlife",
																				   Point.fNormalizedAge,
																				   1.f,
																				   fAlphaScale)
																			 : EvaluateDeterministicFloat(
																				   "particlemodulecolorscaleoverlife",
																				   "alphascaleoverlife",
																				   Point.fNormalizedAge,
																				   fAlphaScale);

				if (bStartAlphaValid && bAlphaScaleValid && std::isfinite(fStartAlpha * fAlphaScale))
				{
					Point.vSourceColor.w = fStartAlpha * fAlphaScale;
					Point.iSourceColorComponentMask = 1u << 3u;
				}
			}

			if (!bFlowRibbon01 && !Element.SourceRecipe.bEnabled && Element.Material.Execution.bEnabled &&
				Element.Material.Execution.eBackend == EFFECT_MATERIAL_EXECUTION_BACKEND::RUNTIME_MATERIAL_V2 &&
				Element.Material.Execution.iOpcode == 9u &&
				(Element.Material.Execution.iParticleColorConsumedMask & 0x08u) != 0u)
			{
				/* Ordinary authored Ribbon points do not own the reconstructed source
				   modules.  Supply the bounded generic alpha carrier that opcode 9
				   consumes without manufacturing any suppressed DynamicParameter lane. */
				const EFFECT_COLOR_DESC Color = Playback.Evaluate_Color(Element, Point.fNormalizedAge);
				Point.vSourceColor.w =
					(std::max)(0.f, Color.vColorMultiply.w) * (std::max)(0.f, 1.f - Point.fNormalizedAge);
				Point.iSourceColorComponentMask |= 0x08u;
			}

			const EFFECT_SOURCE_MODULE_DESC* pDynamic = Find_SourceModule(Element, "particlemoduleparameterdynamic");

			if (nullptr == pDynamic)
			{
				return;
			}

			f32_t* const pValues = &Point.vDynamicParameter.x;

			for (uint32_t iParameter = 0u; iParameter < 4u; ++iParameter)
			{
				const DYNAMIC_PARAMETER_PROPERTY_PATHS& Paths = DYNAMIC_PARAMETER_PATHS[iParameter];

				/* These branches require particle spawn/emitter time or velocity state;
				   a geometry-only trail point cannot manufacture that authority. */
				if (SourceBool(*pDynamic, Paths.strSpawnTimeOnly, false) ||
					SourceBool(*pDynamic, Paths.strUseEmitterTime, false) ||
					SourceBool(*pDynamic, Paths.strScaleVelocityByValue, false))
				{
					continue;
				}

				f32_t fValue = 0.f;

				// 판단 1. 트레일 점의 동적 매개변수는 해당 시각의 원본 분포에서 값을 구한 성분만 기록한다. 함께 설정하는 비트가 실제로 읽을 수 있는 성분을 렌더러에 알려 준다.
				if (EvaluateDeterministicFloat(
						"particlemoduleparameterdynamic",
						Paths.strValue,
						Point.fNormalizedAge,
						fValue))
				{
					pValues[iParameter] = fValue;
					Point.iDynamicParameterComponentMask |= 1u << iParameter;
				}
			}
		}
		CEffectPlayback& Playback;
		const EFFECT_ELEMENT_DESC& Element;
		bool_t bFlowRibbon01;
		bool_t bKoukuNativeRibbon;
		bool_t bRibbonLiquid01ParentDefault;
	};
	const TRAIL_POINT_SAMPLER sampler{*this, Element, bFlowRibbon01, bKoukuNativeRibbon, bRibbonLiquid01ParentDefault};

	for (EFFECT_EVALUATED_TRAIL_POINT& Point : State.TrailPoints)
	{
		Point.fNormalizedAge += fFixedDelta / Element.Detail.Trail.fPointLifeTimeSeconds;
	}

	const f32_t fTrailExpiryEpsilon = bSourceVisualTrail ? SOURCE_VISUAL_RIBBON_TIME_EPSILON_SECONDS : 0.f;

	// 판단 3. State.TrailPoints에 남은 항목을 하나씩 꺼낸다. 빈 상태가 되면 더 읽을 항목이 없다.
	while (!State.TrailPoints.empty() && State.TrailPoints.front().fNormalizedAge + fTrailExpiryEpsilon >= 1.f)
	{
		State.TrailPoints.pop_front();
	}

	for (EFFECT_EVALUATED_TRAIL_POINT& Point : State.TrailPoints)
	{
		sampler.Update_Payload(Point);
	}

	if (State.TrailPoints.empty())
	{
		State.fTrailCumulativeDistance = 0.f;
	}

	const f32_t fLocalTime = m_fSampleTimeSeconds - Element.Detail.Timing.fStartDelaySeconds;
	const f32_t fEmitterElapsed = bSourceVisualTrail && Element.SourceRecipe.bEnabled
									  ? fLocalTime - Element.SourceRecipe.fEmitterDelaySeconds
									  : fLocalTime;
	const f32_t fEmissionDuration = bDirectAuthoredFlowRibbon01
										? Element.Detail.Timing.fLifeTimeSeconds
										: (bSourceVisualTrail && Element.SourceRecipe.fEmitterDurationSeconds > 0.f
											   ? (0u == Element.SourceRecipe.iEmitterLoopCount
													  ? Element.Detail.Timing.fLifeTimeSeconds
													  : Element.SourceRecipe.fEmitterDurationSeconds *
															static_cast<f32_t>(Element.SourceRecipe.iEmitterLoopCount))
											   : Element.Detail.Timing.fLifeTimeSeconds);

	if (fEmitterElapsed < 0.f || fEmitterElapsed > fEmissionDuration)
	{
		return;
	}

	State.fTrailSampleAccumulator += fFixedDelta;

	if (State.fTrailSampleAccumulator + (bSourceVisualTrail ? SOURCE_VISUAL_RIBBON_TIME_EPSILON_SECONDS : 0.f) <
		Element.Detail.Trail.fSampleIntervalSeconds)
	{
		return;
	}

	if (bSourceVisualTrail)
	{
		/* Keep the fractional remainder.  Resetting to zero quantizes the
		   typed 40 Hz Ribbon to 30 Hz on the 60 Hz fixed simulation clock. */
		State.fTrailSampleAccumulator =
			(std::max)(0.f, State.fTrailSampleAccumulator - Element.Detail.Trail.fSampleIntervalSeconds);
	}
	else
	{
		/* Preserve the legacy Trail cadence outside source-visual program
		   admission until that public contract has its own regression evidence. */
		State.fTrailSampleAccumulator = 0.f;
	}

	if (!Can_EvaluateElementWorld(Element))
	{
		return;
	}

	const float4x4_t World = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
	const float3_t Position = Get_Translation(World);

	if (!State.TrailPoints.empty() && DistanceSquared(Position, State.TrailPoints.back().vWorldPosition) <
										  Element.Detail.Trail.fMinimumDistance * Element.Detail.Trail.fMinimumDistance)
	{
		return;
	}

	if (!State.TrailPoints.empty())
	{
		const f32_t fSegmentDistance = std::sqrt(DistanceSquared(Position, State.TrailPoints.back().vWorldPosition));

		if (!std::isfinite(fSegmentDistance))
		{
			return;
		}

		State.fTrailCumulativeDistance += fSegmentDistance;
	}

	EFFECT_EVALUATED_TRAIL_POINT Point;
	Point.vWorldPosition = Position;
	Point.fCumulativeDistance = State.fTrailCumulativeDistance;
	sampler.Update_Payload(Point);
	State.TrailPoints.push_back(std::move(Point));

	while (State.TrailPoints.size() > Element.Detail.Trail.iMaxPoints)
	{
		State.TrailPoints.pop_front();
	}
}

// m_pSourceVisualProgramProjection가 null인 경우 false를 반환한다. 입력 Element와 m_fSampleTimeSeconds, RootWorld를 Evaluate_ElementWorld에 전달한다.
bool_t CEffectPlayback::Build_BakedAnimationTrail(
	const EFFECT_ELEMENT_DESC& Element, const float4x4_t& RootWorld, EFFECT_EVALUATED_TRAIL& OutTrail) const
{
	// 판단 1. m_pSourceVisualProgramProjection의 멤버 Find_SupplementalElementByTargetElementId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pSourceVisualProgramProjection)
	{
		return false;
	}

	const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT* const pSupplemental =
		m_pSourceVisualProgramProjection->Find_SupplementalElementByTargetElementId(Element.strElementId);

	// 판단 2. pSupplemental->AnimationTrailPacket가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (nullptr == pSupplemental || pSupplemental->eFamily != EFFECT_VISUAL_PROGRAM_FAMILY::ANIMATION_TRAIL ||
		!pSupplemental->AnimationTrailPacket.has_value() || 2u != pSupplemental->AnimationTrailPacket->iPacketVersion)
	{
		return false;
	}

	const EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_PACKET& Packet = *pSupplemental->AnimationTrailPacket;
	const EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_HISTORY* const pHistory =
		m_pSourceVisualProgramProjection->Find_BakedEdgeHistory(Packet.strHistoryId);

	OutTrail = {};
	OutTrail.pElement = &Element;

	// 판단 3. pHistory의 멤버 Samples에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pHistory || pHistory->Samples.size() < 2u || pHistory->strHistorySha256 != Packet.strHistorySha256)
	{
		return true;
	}

	const bool_t bKoukuNative =
		Element.Material.SourceMaterial.bEnabled &&
		Element.Material.SourceMaterial.strRuntimeShaderProfileId.starts_with("effect.ue3.kouku-");
	const double fLocalTime = static_cast<double>(m_fSampleTimeSeconds) - Packet.fLocalTimeSeconds;
	const double fNativeTail = bKoukuNative ? static_cast<double>(Element.Detail.Trail.fPointLifeTimeSeconds) : 0.0;

	if (fLocalTime < 0.0 || fLocalTime > Packet.fPlaybackClampSeconds + fNativeTail + 1e-6)
	{
		return true;
	}

	const double fClampedTime = (std::min)(fLocalTime, Packet.fPlaybackClampSeconds);
	const auto Upper = std::ranges::upper_bound(
		pHistory->Samples,
		fClampedTime,
		{},
		&EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_SAMPLE::fRelativeTimeSeconds);
	const size_t iCompleteSampleCount = static_cast<size_t>(std::distance(pHistory->Samples.begin(), Upper));
	OutTrail.EdgePairs.reserve(iCompleteSampleCount + 1u);

	const float4x4_t ElementWorld = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
	const matrix_t WorldMatrix = XMLoadFloat4x4(&ElementWorld);

	/* Module identities, distributions and flags cannot change during this
	   frame. Resolve once for all baked edges, including absent/seeded modules;
	   per-edge age, random, WORLD parameters and curve evaluation stay live. */
	array<const EFFECT_DISTRIBUTION_DESC*, 6u> ColorDistributions{};
	array<const EFFECT_DISTRIBUTION_DESC*, 4u> DynamicDistributions{};
	array<bool_t, 4u> DynamicSpawnTimeOnly{};
	array<bool_t, 4u> DynamicUseEmitterTime{};
	const EFFECT_SOURCE_MODULE_DESC* pDynamic = nullptr;
	uint32_t iElementSeed = 0u;

	if (bKoukuNative)
	{
		ColorDistributions = {
			Resolve_SourceDistribution(Element, "particlemodulecolor", "startcolor"),
			Resolve_SourceDistribution(Element, "particlemodulecoloroverlife", "coloroverlife"),
			Resolve_SourceDistribution(Element, "particlemodulecolorscaleoverlife", "colorscaleoverlife"),
			Resolve_SourceDistribution(Element, "particlemodulecolor", "startalpha"),
			Resolve_SourceDistribution(Element, "particlemodulecoloroverlife", "alphaoverlife"),
			Resolve_SourceDistribution(Element, "particlemodulecolorscaleoverlife", "alphascaleoverlife")};
		iElementSeed = Hash_RuntimeRandomIdentity(Element) ^ Element.Detail.Particle.iRandomSeed;
		pDynamic = Find_SourceModule(Element, "particlemoduleparameterdynamic");

		if (nullptr != pDynamic)
		{
			for (uint32_t iParameter = 0u; iParameter < 4u; ++iParameter)
			{
				const auto& Paths = DYNAMIC_PARAMETER_PATHS[iParameter];
				DynamicSpawnTimeOnly[iParameter] = SourceBool(*pDynamic, Paths.strSpawnTimeOnly, false);
				DynamicUseEmitterTime[iParameter] = SourceBool(*pDynamic, Paths.strUseEmitterTime, false);
				DynamicDistributions[iParameter] =
					Resolve_SourceDistribution(Element, "particlemoduleparameterdynamic", Paths.strValue.data());
			}
		}
	}

	// 판단 4. 이미 지난 표본 뒤에 현재 시각의 보간점 하나만 더 붙인다. 마지막 표본을 넘어가면 외삽하지 않는다.
	for (size_t iSample = 0u; iSample <= iCompleteSampleCount; ++iSample)
	{
		EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_SAMPLE Interpolated;

		if (iSample == iCompleteSampleCount)
		{
			if (Upper == pHistory->Samples.end() || iSample == 0u ||
				!(fClampedTime > pHistory->Samples[iSample - 1u].fRelativeTimeSeconds + 1e-9) ||
				!Interpolate_BakedEdgeHistorySample(*pHistory, fClampedTime, Interpolated))
			{
				break;
			}
		}

		const auto& Sample = iSample == iCompleteSampleCount ? Interpolated : pHistory->Samples[iSample];
		EFFECT_EVALUATED_TRAIL_EDGE_PAIR Pair;
		Pair.vFirstEdgeWorld = Transform_BakedEdgeUE3Cm(Sample.vFirstEdgeUE3Cm, WorldMatrix);
		Pair.vControlPointWorld = Transform_BakedEdgeUE3Cm(Sample.vControlPointUE3Cm, WorldMatrix);
		Pair.vSecondEdgeWorld = Transform_BakedEdgeUE3Cm(Sample.vSecondEdgeUE3Cm, WorldMatrix);
		Pair.Payload.vWorldPosition = Pair.vControlPointWorld;

		const double fPointLifeTime = (std::max)(1e-6, static_cast<double>(Element.Detail.Trail.fPointLifeTimeSeconds));
		const double fAge = ((bKoukuNative ? fLocalTime : fClampedTime) - Sample.fRelativeTimeSeconds) / fPointLifeTime;

		if (bKoukuNative && fAge >= 1.0)
		{
			continue;
		}

		Pair.Payload.fNormalizedAge = static_cast<f32_t>((std::min)(0.999999, (std::max)(0.0, fAge)));

		// 판단 4-1. OutTrail.EdgePairs에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (!OutTrail.EdgePairs.empty())
		{
			const float3_t& Previous = OutTrail.EdgePairs.back().vControlPointWorld;
			const f32_t fDistance = std::sqrt(DistanceSquared(Pair.vControlPointWorld, Previous));

			if (std::isfinite(fDistance))
			{
				Pair.Payload.fCumulativeDistance = OutTrail.EdgePairs.back().Payload.fCumulativeDistance + fDistance;
			}
		}

		const EFFECT_COLOR_DESC Color = Evaluate_Color(Element, Pair.Payload.fNormalizedAge);
		Pair.Payload.vSourceColor.w = (std::max)(0.f, Color.vColorMultiply.w) * (1.f - Pair.Payload.fNormalizedAge);
		Pair.Payload.iSourceColorComponentMask = 0x08u;

		if (bKoukuNative)
		{
			// Baked geometry still owns the source point's module parameters.
			// Keep the same deterministic draw when Seek rebuilds the frame.
			uint32_t iSeed = iElementSeed ^ static_cast<uint32_t>(Sample.fRelativeTimeSeconds * 1000000.0);
			const f32_t fRandom = UE_RandomFraction(iSeed);
			const f32_t fSpawn = static_cast<f32_t>(Sample.fRelativeTimeSeconds);
			const f32_t fLife = Pair.Payload.fNormalizedAge;
			const float3_t Start =
				Evaluate_SourceVector(ColorDistributions[0u], fSpawn, fRandom, float3_t(1.f, 1.f, 1.f));
			const float3_t Over = Evaluate_SourceVector(ColorDistributions[1u], fLife, fRandom, Start);
			const float3_t Scale =
				Evaluate_SourceVector(ColorDistributions[2u], fLife, fRandom, float3_t(1.f, 1.f, 1.f));
			const f32_t fStartAlpha = Evaluate_SourceFloat(ColorDistributions[3u], "startalpha", fSpawn, fRandom, 1.f);
			const f32_t fAlpha =
				Evaluate_SourceFloat(ColorDistributions[4u], "alphaoverlife", fLife, fRandom, fStartAlpha) *
				Evaluate_SourceFloat(ColorDistributions[5u], "alphascaleoverlife", fLife, fRandom, 1.f);

			Pair.Payload.vSourceColor = {
				Over.x * Scale.x * Color.vColorMultiply.x,
				Over.y * Scale.y * Color.vColorMultiply.y,
				Over.z * Scale.z * Color.vColorMultiply.z,
				fAlpha * Color.vColorMultiply.w};
			Pair.Payload.iSourceColorComponentMask = 0x0fu;
			Pair.Payload.vDynamicParameter = {1.f, 1.f, 1.f, 1.f};
			Pair.Payload.iDynamicParameterComponentMask = 0x0fu;

			if (nullptr != pDynamic)
			{
				for (uint32_t iParameter = 0u; iParameter < 4u; ++iParameter)
				{
					const auto& Paths = DYNAMIC_PARAMETER_PATHS[iParameter];
					const f32_t fTime = DynamicSpawnTimeOnly[iParameter]    ? fSpawn
										: DynamicUseEmitterTime[iParameter] ? static_cast<f32_t>(fLocalTime)
																			: fLife;

					(&Pair.Payload.vDynamicParameter.x)[iParameter] = Evaluate_SourceFloat(
						DynamicDistributions[iParameter],
						Paths.strValue.data(),
						fTime,
						fRandom,
						1.f);
				}
			}
		}

		OutTrail.EdgePairs.push_back(std::move(Pair));
	}

	return true;
}

// m_pSourceVisualProgramProjection가 null인 경우 false를 반환한다. 입력 Element와 m_fSampleTimeSeconds, RootWorld를 Evaluate_ElementWorld에 전달한다.
bool_t CEffectPlayback::Evaluate_BakedEdgeLightWorldPosition(
	const EFFECT_ELEMENT_DESC& Element, const float4x4_t& RootWorld, float3_t& vOutWorldPosition) const
{
	// 판단 1. m_pSourceVisualProgramProjection의 멤버 Find_SupplementalElementByTargetElementId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pSourceVisualProgramProjection)
	{
		return false;
	}

	const EFFECT_VISUAL_PROGRAM_SUPPLEMENTAL_ELEMENT* const pSupplemental =
		m_pSourceVisualProgramProjection->Find_SupplementalElementByTargetElementId(Element.strElementId);

	// 판단 2. pSupplemental->BakedEdgeLightPacket가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (nullptr == pSupplemental || pSupplemental->eFamily != EFFECT_VISUAL_PROGRAM_FAMILY::LIGHT_PARTICLE ||
		!pSupplemental->BakedEdgeLightPacket.has_value())
	{
		return false;
	}

	const EFFECT_VISUAL_PROGRAM_BAKED_EDGE_LIGHT_PACKET& Packet = *pSupplemental->BakedEdgeLightPacket;
	const double fActionTimeSeconds = static_cast<double>(m_fSampleTimeSeconds);

	if (fActionTimeSeconds < Packet.fActiveStartSeconds - 1e-6 ||
		fActionTimeSeconds > Packet.fActiveEndSeconds + 1e-6 ||
		Packet.eLane != EFFECT_VISUAL_PROGRAM_BAKED_EDGE_LANE::FIRST_EDGE)
	{
		return false;
	}

	const EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_HISTORY* const pHistory =
		m_pSourceVisualProgramProjection->Find_BakedEdgeHistory(Packet.strHistoryId);

	if (nullptr == pHistory || pHistory->strHistorySha256 != Packet.strHistorySha256 ||
		pHistory->strCoordinateBasis != Packet.strCoordinateBasis)
	{
		return false;
	}

	EFFECT_VISUAL_PROGRAM_ANIMATION_TRAIL_EDGE_SAMPLE Sample;
	const double fHistoryTimeSeconds = (std::min)(fActionTimeSeconds, Packet.fHistoryPlaybackClampSeconds);

	if (!Interpolate_BakedEdgeHistorySample(*pHistory, fHistoryTimeSeconds, Sample))
	{
		return false;
	}

	const float4x4_t ElementWorld = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
	vOutWorldPosition = Transform_BakedEdgeUE3Cm(Sample.vFirstEdgeUE3Cm, XMLoadFloat4x4(&ElementWorld));

	return std::isfinite(vOutWorldPosition.x) && std::isfinite(vOutWorldPosition.y) &&
		   std::isfinite(vOutWorldPosition.z);
}

// 호출 위치 · CEffectPlayback::Step
// State.AfterImages에 먼저 들어온 항목을 처리한 뒤 큐에서 제거한다.
void CEffectPlayback::Sample_AfterImages(
	const EFFECT_ELEMENT_DESC& Element, ELEMENT_STATE& State, const f32_t fFixedDelta, const float4x4_t& RootWorld)
{
	for (AFTERIMAGE_STATE& AfterImage : State.AfterImages)
	{
		AfterImage.fAgeSeconds += fFixedDelta;
	}

	// 판단 1. State.AfterImages에 남은 항목을 하나씩 꺼낸다. 빈 상태가 되면 더 읽을 항목이 없다.
	while (!State.AfterImages.empty() &&
		   State.AfterImages.front().fAgeSeconds >= Element.Detail.Timing.fAfterImageSeconds)
	{
		State.AfterImages.pop_front();
	}

	const f32_t fLocalTime = m_fSampleTimeSeconds - Element.Detail.Timing.fStartDelaySeconds;

	if (fLocalTime < 0.f || fLocalTime > Element.Detail.Timing.fLifeTimeSeconds)
	{
		return;
	}

	State.fAfterImageAccumulator += fFixedDelta;

	if (State.fAfterImageAccumulator < Element.Detail.AfterImage.fSampleIntervalSeconds)
	{
		return;
	}

	State.fAfterImageAccumulator = 0.f;

	if (!Can_EvaluateElementWorld(Element))
	{
		return;
	}

	State.AfterImages.push_back({Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld), 0.f});

	while (State.AfterImages.size() > Element.Detail.AfterImage.iMaxCopies)
	{
		State.AfterImages.pop_front();
	}
}

NS_END
