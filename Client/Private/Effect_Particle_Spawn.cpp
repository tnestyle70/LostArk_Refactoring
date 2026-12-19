#include "Effect_Playback_Internal.h"

// 방출할 개수, 간격, 위치와 속도를 계산해 새 입자를 만든다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

// 호출 위치 · CEffectPlayback::Step
// SpawnSample.fRingAzimuthRadians를 라디안에서 도로 변환해 이 단계의 회전 계산에 사용한다.
void CEffectPlayback::Spawn_Particles(
	const EFFECT_ELEMENT_DESC& Element,
	ELEMENT_STATE& State,
	const uint32_t iCount,
	const float4x4_t& RootWorld,
	const SOURCE_PARTICLE_EVENT* pSourceEvent,
	const bool_t bAuthoredFixedBurst,
	const float4x4_t* pSpawnWorldOverride)
{
	const EFFECT_PARTICLE_DESC& Desc = Element.Detail.Particle;

	/* Preserve the count ceiling and RNG stream, but do not evaluate matrices
	   for zero births. Spawn/loop accumulator random draws occur at the caller. */
	const uint32_t iMaxParticles = Scale_SourceCount(Element, Desc.iMaxParticles);
	const uint32_t iAvailable =
		iMaxParticles > State.Particles.size() ? iMaxParticles - static_cast<uint32_t>(State.Particles.size()) : 0u;
	const uint32_t iSpawnCount = (std::min)(iCount, iAvailable);

	// 판단 1. 남은 수용량까지 생성 수를 줄인다. 새로 만들 입자가 없거나 월드 변환을 구할 수 없으면 행렬 계산과 입자별 난수 소비에 들어가지 않는다.
	if (0u == iSpawnCount || !Can_EvaluateElementWorld(Element))
	{
		return;
	}

	const float4x4_t ElementWorld = nullptr != pSpawnWorldOverride
										? *pSpawnWorldOverride
										: Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
	const matrix_t InverseElementWorld = XMMatrixInverse(nullptr, XMLoadFloat4x4(&ElementWorld));
	const SOURCE_SPAWN_RECIPE& PreparedRecipe = m_pPreparedResources->SourceSpawnRecipes.at(Element.strElementId);

	for (uint32_t iParticle = 0u; iParticle < iSpawnCount; ++iParticle)
	{
		PARTICLE_STATE Particle;
		/* Manual particles keep the document birth clock for authored scale
		   animation. Source modules replace it with their emitter-local clock. */
		Particle.fSpawnEmitterTimeSeconds = m_fSampleTimeSeconds;
		Particle.fDistributionRandom = static_cast<f32_t>(Next_Random(State)) / static_cast<f32_t>(UINT32_MAX);

		if (Element.SourceRecipe.bEnabled)
		{
			/* LocationDirect supplies the child emitter's absolute local position.
			   A spawn event is only its trigger: adding the parent's event position
			   again doubles a falling card's height. Other event receivers retain
			   the original event origin and ordinary source spawn modules. */
			const bool_t bEventDirectLocation =
				nullptr != pSourceEvent && ranges::find(
											   PreparedRecipe.Modules,
											   SOURCE_SPAWN_MODULE_KIND::LOCATION_DIRECT,
											   &SOURCE_SPAWN_RECIPE::MODULE::eKind) != PreparedRecipe.Modules.end();

			Particle.vPosition = nullptr == pSourceEvent || bEventDirectLocation
									 ? float3_t{}
									 : Transform_Coord(pSourceEvent->vPosition, InverseElementWorld);
			Particle.vVelocity =
				nullptr == pSourceEvent ? float3_t{} : Transform_Normal(pSourceEvent->vVelocity, InverseElementWorld);
			Particle.vBaseSize = {};
			Particle.vSize = {};
			Particle.vBaseColor = {1.f, 1.f, 1.f, 1.f};
			Particle.vColor = Particle.vBaseColor;
			Particle.fLifeTimeSeconds = 0.f;

			/* The trim slides the emitter's own delay so one Element can be
			   pushed later inside the cue without editing the cue itself. */
			const f32_t fEmitterElapsed =
				(std::max)(0.f,
						   m_fSampleTimeSeconds - Element.Detail.Timing.fStartDelaySeconds -
							   Element.SourceRecipe.fEmitterDelaySeconds * Desc.SourceScale.fSpawnDelay);
			const f32_t fEmitterDuration = Element.SourceRecipe.fEmitterDurationSeconds > 0.f
											   ? Element.SourceRecipe.fEmitterDurationSeconds
											   : Element.Detail.Timing.fLifeTimeSeconds;
			const f32_t fEmitterTime =
				fEmitterDuration > 0.f ? std::fmod(fEmitterElapsed, fEmitterDuration) : fEmitterElapsed;

			Particle.fSpawnEmitterTimeSeconds = fEmitterTime;
			Apply_SourceSpawnModules(Element, State, Particle, fEmitterTime, ElementWorld, RootWorld, PreparedRecipe);

			if (!Particle.bSourceEmitterLocationResolved)
			{
				continue;
			}

			/* Authored trim over what the modules just produced.  Scaling the
			   base size here carries through Apply_SourceUpdateModules, which
			   re-derives vSize from vBaseSize every step, and scaling the
			   lifetime stretches the whole over-life evolution with it. */
			if (!Desc.SourceScale.Is_Default())
			{
				Particle.vBaseSize = Scale3(Particle.vBaseSize, Desc.SourceScale.fSize);
				Particle.vSize = Scale3(Particle.vSize, Desc.SourceScale.fSize);
				Particle.fLifeTimeSeconds *= Desc.SourceScale.fLifeTime;
				/* Velocity is scaled on both the live and the base copy so the
				   update modules that re-derive from vBaseVelocity keep the
				   trimmed speed instead of snapping back on the next step. */
				Particle.vVelocity = Scale3(Particle.vVelocity, Desc.SourceScale.fSpeed);
				Particle.vBaseVelocity = Scale3(Particle.vBaseVelocity, Desc.SourceScale.fSpeed);
				/* Source rotation modules have already converted UE3 turns to
				   degrees.  Scale their initial sprite and mesh results exactly
				   once here; update rates are scaled at their integration sites
				   after per-frame module scales have been rebuilt. */
				Particle.vRotationDegrees = Scale3(Particle.vRotationDegrees, Desc.SourceScale.fRotation);
				Particle.vSourceMeshRotationDegrees =
					Scale3(Particle.vSourceMeshRotationDegrees, Desc.SourceScale.fRotation);
				Particle.vBaseColor.w *= Desc.SourceScale.fAlpha;
				Particle.vColor.w = Particle.vBaseColor.w;
			}
		}
		else
		{
			const AUTHORED_PARTICLE_SPAWN_SAMPLE SpawnSample =
				Sample_AuthoredSpawnPosition(Desc, State, iParticle, iSpawnCount, bAuthoredFixedBurst);

			Particle.vPosition = SpawnSample.vPosition;

			/* Orientation belongs to the birth pose in both simulation spaces.
			   World-space particles retain it through their SpawnRootWorld. */
			if (SpawnSample.bHasRingAzimuth && Element.eKind == EFFECT_ELEMENT_KIND::PARTICLE &&
				!Is_MeshParticle(Element) && !Desc.bBillboard &&
				EFFECT_PARTICLE_ORIENTATION_MODE::FIXED != Desc.InitialOrientation.eMode)
			{
				f32_t fYawDegrees = -XMConvertToDegrees(SpawnSample.fRingAzimuthRadians);
				bool_t bApplyOrientation = true;

				switch (Desc.InitialOrientation.eMode)
				{
				case EFFECT_PARTICLE_ORIENTATION_MODE::GROUND_RADIAL_INWARD:
					fYawDegrees += 180.f;
					break;
				case EFFECT_PARTICLE_ORIENTATION_MODE::GROUND_TANGENT_CLOCKWISE:
					fYawDegrees -= 90.f;
					break;
				case EFFECT_PARTICLE_ORIENTATION_MODE::GROUND_TANGENT_COUNTER_CLOCKWISE:
					fYawDegrees += 90.f;
					break;
				case EFFECT_PARTICLE_ORIENTATION_MODE::GROUND_RADIAL_OUTWARD:
					break;
				case EFFECT_PARTICLE_ORIENTATION_MODE::FIXED:
				case EFFECT_PARTICLE_ORIENTATION_MODE::END:
				default:
					bApplyOrientation = false;
					break;
				}

				if (bApplyOrientation)
				{
					Particle.vRotationDegrees = {-90.f, fYawDegrees + Desc.InitialOrientation.fOffsetDegrees, 0.f};
				}
			}

			Particle.vVelocity = Sample_AuthoredInitialVelocity(Desc, State, Particle.vPosition);
			Particle.vBaseSize =
				float3_t(Desc.vStartSize.x, Desc.vStartSize.y, 0.5f * (Desc.vStartSize.x + Desc.vStartSize.y));
			Particle.vSize = Particle.vBaseSize;
			Particle.fLifeTimeSeconds = Random_Range(State, Desc.vLifeTimeSeconds.x, Desc.vLifeTimeSeconds.y);

			/* Default ranges must not advance the established emitter stream. */
			if (Desc.vRotationRangeDegrees.x != 0.f || Desc.vRotationRangeDegrees.y != 0.f)
			{
				Particle.vRotationDegrees.z +=
					Random_Range(State, Desc.vRotationRangeDegrees.x, Desc.vRotationRangeDegrees.y);
			}

			if (Desc.vSpinRangeDegreesPerSecond.x != 0.f || Desc.vSpinRangeDegreesPerSecond.y != 0.f)
			{
				Particle.vRotationRateDegreesPerSecond.z =
					Random_Range(State, Desc.vSpinRangeDegreesPerSecond.x, Desc.vSpinRangeDegreesPerSecond.y);
			}

			Particle.vDynamicParameter = {};

			const f32_t* pDynamicStart = &Desc.vDynamicParameterStart.x;
			f32_t* pParticleDynamic = &Particle.vDynamicParameter.x;

			for (uint32_t iComponent = 0u; iComponent < 4u; ++iComponent)
			{
				if (0u != (Desc.iDynamicParameterComponentMask & (1u << iComponent)))
				{
					pParticleDynamic[iComponent] = pDynamicStart[iComponent];
				}
			}
		}

		Particle.vVelocity = Apply_ParticleEmissionModifier(Particle.vVelocity);
		Particle.vVelocity = Add3(Particle.vVelocity, Particle.vInheritedParentVelocity);
		Particle.vBaseVelocity = Particle.vVelocity;
		// UE Lifetime=0 retains RelativeTime=0 until the owning system stops.
		// Keep a finite storage bound for existing kill/death comparisons; all
		// normalized-age consumers use the explicit source lifetime state.
		Particle.bSourceZeroLifetime = Element.SourceRecipe.bEnabled && Particle.fLifeTimeSeconds <= 0.f;

		if (Particle.bSourceZeroLifetime)
		{
			Particle.fLifeTimeSeconds = (numeric_limits<f32_t>::max)();
		}
		else if (Particle.fLifeTimeSeconds <= 0.f)
		{
			Particle.fLifeTimeSeconds = Random_Range(State, Desc.vLifeTimeSeconds.x, Desc.vLifeTimeSeconds.y);
		}

		Particle.fLifeTimeSeconds = (std::max)(0.001f, Particle.fLifeTimeSeconds);
		Particle.iSpawnSimulationStep = m_iSimulationStep;
		Particle.SpawnRootWorld = ElementWorld;
		Particle.vSpawnPosition = Particle.vPosition;

		const f32_t fSpawnEmitterTimeSeconds = Particle.fSpawnEmitterTimeSeconds;
		State.Particles.push_back(std::move(Particle));
		Queue_ParticleEvents(
			Element,
			State,
			State.Particles.back(),
			ElementWorld,
			"epet_spawn",
			fSpawnEmitterTimeSeconds);
	}
}

// fSegmentLength가 유한하지 않은 경우 이 단계에서 반환한다. State.vFixedCenterSpacingPreviousOrigin에 CurrentOrigin 값을 기록한다.
void CEffectPlayback::Spawn_FixedCenterSpacingParticles(
	const EFFECT_ELEMENT_DESC& Element, ELEMENT_STATE& State, const float4x4_t& RootWorld)
{
	const f64_t fSpacing = static_cast<f64_t>(Element.Detail.Particle.fFixedCenterSpacingWorldUnits);

	if (!std::isfinite(fSpacing) || fSpacing <= 0.0 || !Can_EvaluateElementWorld(Element))
	{
		return;
	}

	const float4x4_t CurrentWorld = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
	const float3_t CurrentOrigin = Get_Translation(CurrentWorld);

	// 판단 1. CurrentOrigin.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(CurrentOrigin.x) || !std::isfinite(CurrentOrigin.y) || !std::isfinite(CurrentOrigin.z))
	{
		State.bFixedCenterSpacingInitialized = false;
		State.fFixedCenterSpacingResidualWorldUnits = 0.0;
		return;
	}

	if (!State.bFixedCenterSpacingInitialized)
	{
		State.bFixedCenterSpacingInitialized = true;
		State.vFixedCenterSpacingPreviousOrigin = CurrentOrigin;
		State.fFixedCenterSpacingResidualWorldUnits = 0.0;
		/* The first lattice point is the first eligible carrier pose.  Later
		   points are distance crossings along the sampled world path. */
		Spawn_Particles(Element, State, 1u, RootWorld, nullptr, false, &CurrentWorld);
		return;
	}

	const float3_t Segment = Subtract3(CurrentOrigin, State.vFixedCenterSpacingPreviousOrigin);
	const f64_t fSegmentLength =
		std::sqrt(static_cast<f64_t>(DistanceSquared(CurrentOrigin, State.vFixedCenterSpacingPreviousOrigin)));

	if (!std::isfinite(fSegmentLength))
	{
		State.bFixedCenterSpacingInitialized = false;
		State.fFixedCenterSpacingResidualWorldUnits = 0.0;
		return;
	}

	if (fSegmentLength <= 1.0e-9)
	{
		State.vFixedCenterSpacingPreviousOrigin = CurrentOrigin;
		return;
	}

	const f64_t fResidual = std::clamp(State.fFixedCenterSpacingResidualWorldUnits, 0.0, fSpacing);
	const f64_t fTravel = fResidual + fSegmentLength;
	const f64_t fCrossingCount = std::floor((fTravel + 1.0e-9) / fSpacing);
	const uint32_t iMaxParticles = Scale_SourceCount(Element, Element.Detail.Particle.iMaxParticles);
	const uint32_t iAvailable =
		iMaxParticles > State.Particles.size() ? iMaxParticles - static_cast<uint32_t>(State.Particles.size()) : 0u;
	const uint32_t iSpawnCount = static_cast<uint32_t>((std::min)(fCrossingCount, static_cast<f64_t>(iAvailable)));
	const f64_t fFirstCrossingDistance = fSpacing - fResidual;

	for (uint32_t iCrossing = 0u; iCrossing < iSpawnCount; ++iCrossing)
	{
		const f64_t fDistance = fFirstCrossingDistance + static_cast<f64_t>(iCrossing) * fSpacing;
		const f32_t T = static_cast<f32_t>(std::clamp(fDistance / fSegmentLength, 0.0, 1.0));
		const float3_t SpawnOrigin = Add3(State.vFixedCenterSpacingPreviousOrigin, Scale3(Segment, T));
		float4x4_t SpawnWorld = CurrentWorld;
		SpawnWorld._41 = SpawnOrigin.x;
		SpawnWorld._42 = SpawnOrigin.y;
		SpawnWorld._43 = SpawnOrigin.z;
		Spawn_Particles(Element, State, 1u, RootWorld, nullptr, false, &SpawnWorld);
	}

	/* Crossings skipped because Max Particles is saturated are consumed.  They
	   must not be replayed later as a clump after older particles expire. */
	State.fFixedCenterSpacingResidualWorldUnits = std::fmod(fTravel, fSpacing);

	if (State.fFixedCenterSpacingResidualWorldUnits < 1.0e-9 ||
		fSpacing - State.fFixedCenterSpacingResidualWorldUnits < 1.0e-9)
	{
		State.fFixedCenterSpacingResidualWorldUnits = 0.0;
	}

	State.vFixedCenterSpacingPreviousOrigin = CurrentOrigin;
}

// 호출 위치 · CEffectPlayback::Step
// fDistance가 유한하지 않은 경우 또는 fDistance 값이 0.f 미만인 경우 0을 반환한다. State.vSourceSpawnPerUnitPreviousOrigin에 CurrentOrigin 값을 기록한다.
uint32_t CEffectPlayback::Consume_SourceSpawnPerUnit(
	const EFFECT_ELEMENT_DESC& Element,
	ELEMENT_STATE& State,
	const f32_t fEmitterTimeSeconds,
	const float4x4_t& RootWorld,
	f64_t* pOutSpawnContribution)
{
	if (pOutSpawnContribution)
	{
		*pOutSpawnContribution = 0.0;
	}

	if (!Is_SourceVisualProgramElementAdmitted(Element) && !Is_PortableAuthoredEmitterCarrier(Element))
	{
		return 0u;
	}

	const auto found = m_pPreparedResources->SourceSpawnPerUnitModuleIndices.find(Element.strElementId);

	if (found == m_pPreparedResources->SourceSpawnPerUnitModuleIndices.end() || found->second.empty() ||
		!Can_EvaluateElementWorld(Element))
	{
		return 0u;
	}

	const float3_t CurrentOrigin = Get_Translation(Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld));

	// 판단 1. CurrentOrigin.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(CurrentOrigin.x) || !std::isfinite(CurrentOrigin.y) || !std::isfinite(CurrentOrigin.z))
	{
		m_strSourceVisualProgramStatus = "SpawnPerUnit rejected a nonfinite emitter origin: " + Element.strElementId;
		State.bSourceSpawnPerUnitOriginInitialized = false;
		State.fSourceSpawnPerUnitAccumulator = 0.f;
		return 0u;
	}

	if (!State.bSourceSpawnPerUnitOriginInitialized)
	{
		State.vSourceSpawnPerUnitPreviousOrigin = CurrentOrigin;
		State.bSourceSpawnPerUnitOriginInitialized = true;
		return 0u;
	}

	const f32_t fDistance = Length3(Subtract3(CurrentOrigin, State.vSourceSpawnPerUnitPreviousOrigin));
	State.vSourceSpawnPerUnitPreviousOrigin = CurrentOrigin;

	if (!std::isfinite(fDistance) || fDistance < 0.f)
	{
		m_strSourceVisualProgramStatus = "SpawnPerUnit rejected a nonfinite movement distance: " + Element.strElementId;
		State.fSourceSpawnPerUnitAccumulator = 0.f;
		return 0u;
	}

	double SpawnContribution = 0.0;

	for (const size_t moduleIndex : found->second)
	{
		const auto* pModule = &Element.SourceRecipe.Modules[moduleIndex];
		const f32_t fUnitScalarUeCentimeters = SourceNumber(*pModule, "unitscalar", 0.f);
		const f32_t fSpawnPerUnit = Evaluate_ModuleFloat(State, *pModule, "spawnperunit", fEmitterTimeSeconds, 0.f);
		const f32_t fUnitScalarClient = 0.01f * fUnitScalarUeCentimeters;

		if (!std::isfinite(fUnitScalarClient) || fUnitScalarClient <= 0.f || !std::isfinite(fSpawnPerUnit) ||
			fSpawnPerUnit < 0.f)
		{
			m_strSourceVisualProgramStatus = "SpawnPerUnit rejected invalid rate/unitScalar: " + Element.strElementId;
			State.fSourceSpawnPerUnitAccumulator = 0.f;
			return 0u;
		}

		SpawnContribution += static_cast<double>(fDistance) * static_cast<double>(fSpawnPerUnit) /
							 static_cast<double>(fUnitScalarClient);
	}

	const double Accumulated = static_cast<double>(State.fSourceSpawnPerUnitAccumulator) + SpawnContribution;

	if (!std::isfinite(Accumulated) || Accumulated < 0.0 ||
		Accumulated > static_cast<double>((numeric_limits<uint32_t>::max)()))
	{
		m_strSourceVisualProgramStatus = "SpawnPerUnit rejected an unbounded accumulator: " + Element.strElementId;
		State.fSourceSpawnPerUnitAccumulator = 0.f;
		return 0u;
	}

	const uint32_t iWholeParticles = static_cast<uint32_t>(std::floor(Accumulated));
	State.fSourceSpawnPerUnitAccumulator = static_cast<f32_t>(Accumulated - static_cast<double>(iWholeParticles));

	if (pOutSpawnContribution)
	{
		*pOutSpawnContribution = SpawnContribution;
	}

	return (std::min)(iWholeParticles, Element.Detail.Particle.iMaxParticles);
}
// 보관한 난수 상태에 비트 시프트와 XOR을 적용해 다음 상태로 전진하고 그 상태에서 새 난수를 반환한다.
uint32_t CEffectPlayback::Next_Random(ELEMENT_STATE& State) const
{
	uint32_t Value = State.iRandomState;
	Value ^= Value << 13u;
	Value ^= Value >> 17u;
	Value ^= Value << 5u;
	State.iRandomState = 0u == Value ? 1u : Value;

	return State.iRandomState;
}

// 호출 위치 · CEffectPlayback::Spawn_Particles
// 다음 난수 정수를 정규화해 fMin과 fMax 사이로 선형 변환한다.
f32_t CEffectPlayback::Random_Range(ELEMENT_STATE& State, const f32_t fMin, const f32_t fMax) const
{
	const f32_t T = static_cast<f32_t>(Next_Random(State)) / static_cast<f32_t>(UINT32_MAX);

	return fMin + (fMax - fMin) * T;
}

// 호출 위치 · CEffectPlayback::Spawn_Particles
CEffectPlayback::AUTHORED_PARTICLE_SPAWN_SAMPLE CEffectPlayback::Sample_AuthoredSpawnPosition(
	const EFFECT_PARTICLE_DESC& Desc,
	ELEMENT_STATE& State,
	const uint32_t iParticleIndex,
	const uint32_t iParticleCount,
	const bool_t bAuthoredFixedBurst) const
{
	AUTHORED_PARTICLE_SPAWN_SAMPLE Sample;

	/* The min/max box is the only spawn volume the authored Detail had before
	   spawnShape existed, so POINT has to keep drawing exactly the same three
	   randoms in the same order.  The other kinds add the volume Cascade
	   expressed through particlemodulelocationprimitive*, on top of that box so
	   an authored offset still applies. */
	const float3_t vBoxOffset(
		Random_Range(State, Desc.vInitialPositionMin.x, Desc.vInitialPositionMax.x),
		Random_Range(State, Desc.vInitialPositionMin.y, Desc.vInitialPositionMax.y),
		Random_Range(State, Desc.vInitialPositionMin.z, Desc.vInitialPositionMax.z));
	const EFFECT_PARTICLE_SPAWN_SHAPE_DESC& Shape = Desc.SpawnShape;

	if (EFFECT_PARTICLE_SPAWN_SHAPE::POINT == Shape.eKind)
	{
		Sample.vPosition = vBoxOffset;
		return Sample;
	}

	const f32_t fArcDegrees = std::clamp(Shape.fArcDegrees, 0.f, 360.f);

	// 판단 1. fArcDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
	const f32_t fArc = XMConvertToRadians(fArcDegrees);
	const f32_t fRandomAngle = Random_Range(State, -0.5f * fArc, 0.5f * fArc);
	f32_t fAngle = fRandomAngle;

	if (bAuthoredFixedBurst && EFFECT_PARTICLE_SPAWN_SHAPE::RING == Shape.eKind &&
		EFFECT_PARTICLE_SPAWN_DISTRIBUTION::EVEN == Shape.eDistribution)
	{
		if (iParticleCount <= 1u)
		{
			fAngle = 0.f;
		}
		else
		{
			const bool_t bFullCircle = fArcDegrees >= 360.f;
			const f32_t fCohortT = static_cast<f32_t>(iParticleIndex) /
								   static_cast<f32_t>(bFullCircle ? iParticleCount : iParticleCount - 1u);

			fAngle = -0.5f * fArc + fArc * fCohortT;
		}
	}

	switch (Shape.eKind)
	{
	case EFFECT_PARTICLE_SPAWN_SHAPE::SPHERE:
	{
		/* Uniform by volume between the inner shell and the radius: the cube root
		   keeps particles from clustering at the centre. */
		const f32_t fUnit = Random_Range(State, 0.f, 1.f);
		const f32_t fInnerCube = Shape.fInnerRadius * Shape.fInnerRadius * Shape.fInnerRadius;
		const f32_t fOuterCube = Shape.fRadius * Shape.fRadius * Shape.fRadius;
		const f32_t fRadius = std::cbrt(fInnerCube + (fOuterCube - fInnerCube) * fUnit);
		const f32_t fCosPolar = Random_Range(State, -1.f, 1.f);
		const f32_t fSinPolar = std::sqrt((std::max)(0.f, 1.f - fCosPolar * fCosPolar));
		Sample.vPosition = Add3(
			vBoxOffset,
			float3_t(
				fRadius * fSinPolar * std::cos(fAngle),
				fRadius * fCosPolar,
				fRadius * fSinPolar * std::sin(fAngle)));
		return Sample;
	}
	case EFFECT_PARTICLE_SPAWN_SHAPE::RING:
	{
		/* Uniform by area on the XZ annulus; the square root plays the same role
		   the cube root plays for the sphere. */
		const f32_t fUnit = Random_Range(State, 0.f, 1.f);
		const f32_t fInnerSquare = Shape.fInnerRadius * Shape.fInnerRadius;
		const f32_t fOuterSquare = Shape.fRadius * Shape.fRadius;
		const f32_t fRadius = std::sqrt(fInnerSquare + (fOuterSquare - fInnerSquare) * fUnit);
		Sample.vPosition = Add3(vBoxOffset, float3_t(fRadius * std::cos(fAngle), 0.f, fRadius * std::sin(fAngle)));
		Sample.fRingAzimuthRadians = fAngle;
		Sample.bHasRingAzimuth = true;
		return Sample;
	}
	case EFFECT_PARTICLE_SPAWN_SHAPE::BOX:
		Sample.vPosition = Add3(
			vBoxOffset,
			float3_t(
				Random_Range(State, -Shape.vExtents.x, Shape.vExtents.x),
				Random_Range(State, -Shape.vExtents.y, Shape.vExtents.y),
				Random_Range(State, -Shape.vExtents.z, Shape.vExtents.z)));
		return Sample;
	case EFFECT_PARTICLE_SPAWN_SHAPE::POINT:
	case EFFECT_PARTICLE_SPAWN_SHAPE::END:
	default:
		Sample.vPosition = vBoxOffset;
		return Sample;
	}
}

float3_t CEffectPlayback::Sample_AuthoredInitialVelocity(
	const EFFECT_PARTICLE_DESC& Desc, ELEMENT_STATE& State, const float3_t& vSpawnPosition) const
{
	const EFFECT_PARTICLE_INITIAL_VELOCITY_DESC& Emission = Desc.InitialVelocity;

	if (EFFECT_PARTICLE_VELOCITY_MODE::FIXED == Emission.eMode)
	{
		return float3_t(
			Random_Range(State, Desc.vInitialVelocityMin.x, Desc.vInitialVelocityMax.x),
			Random_Range(State, Desc.vInitialVelocityMin.y, Desc.vInitialVelocityMax.y),
			Random_Range(State, Desc.vInitialVelocityMin.z, Desc.vInitialVelocityMax.z));
	}

	const f32_t fSpeed = Random_Range(State, Emission.vSpeedRange.x, Emission.vSpeedRange.y);
	float3_t vDirection{};

	if (EFFECT_PARTICLE_VELOCITY_MODE::CONE == Emission.eMode)
	{
		/* The cone opens around the Element +Y axis, which is the axis the
		   authored Transform rotation already aims. */
		// 판단 1. Emission.fConeAngleDegrees 값을 0.f~180.f 범위로 제한해 계산한다.
		const f32_t fHalfAngle = XMConvertToRadians(std::clamp(Emission.fConeAngleDegrees, 0.f, 180.f));
		const f32_t fPolar = Emission.bUniformSolidAngle ? 0.f : Random_Range(State, 0.f, fHalfAngle);
		const f32_t fCosPolar =
			Emission.bUniformSolidAngle ? Random_Range(State, 1.f, std::cos(fHalfAngle)) : std::cos(fPolar);
		const f32_t fAzimuth = Random_Range(State, 0.f, XM_2PI);
		const f32_t fSinPolar =
			Emission.bUniformSolidAngle ? std::sqrt((std::max)(0.f, 1.f - fCosPolar * fCosPolar)) : std::sin(fPolar);

		vDirection = float3_t(fSinPolar * std::cos(fAzimuth), fCosPolar, fSinPolar * std::sin(fAzimuth));
	}
	else
	{
		/* OUTWARD and INWARD are radial about the Element origin.  A particle that
		   spawned exactly on the origin has no radial direction to inherit, so it
		   takes a random one rather than silently emitting nothing. */
		vDirection = vSpawnPosition;

		if (DistanceSquared(vDirection, float3_t{}) <= 1.0e-12f)
		{
			const f32_t fCosPolar = Random_Range(State, -1.f, 1.f);
			const f32_t fAzimuth = Random_Range(State, 0.f, XM_2PI);
			const f32_t fSinPolar = std::sqrt((std::max)(0.f, 1.f - fCosPolar * fCosPolar));
			vDirection = float3_t(fSinPolar * std::cos(fAzimuth), fCosPolar, fSinPolar * std::sin(fAzimuth));
		}

		vDirection = Normalize3(vDirection);

		if (EFFECT_PARTICLE_VELOCITY_MODE::INWARD == Emission.eMode)
		{
			vDirection = Scale3(vDirection, -1.f);
		}
	}

	return Scale3(vDirection, fSpeed);
}

NS_END
