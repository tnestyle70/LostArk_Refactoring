#include "Effect_Playback_Internal.h"
#include "GameInstance.h"
#include "Physics_Manager.h"

// 기존 입자의 이동, 충돌과 텍스처 프레임을 한 시뮬레이션 단계만큼 갱신한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

template <class Particle> static bool Has_ZeroLifetime(const Particle& Value)
{
	return Value.bSourceZeroLifetime;
}

template <class Particle> static bool Is_Expired(const Particle& Value)
{
	return Value.fAgeSeconds >= Value.fLifeTimeSeconds;
}

// 직접 호출 · CEffectPlayback::Step
// State.Particles가 비어 있는 경우 이 단계에서 반환한다. 입력 Element와 fEmitterTime를 Prepare_SourceVectorFieldUpdates에 전달한다.
void CEffectPlayback::Update_Particles(
	const EFFECT_ELEMENT_DESC& Element, ELEMENT_STATE& State, const f32_t fFixedDelta, const float4x4_t& RootWorld)
{
	if (State.Particles.empty())
	{
		return;
	}

	// Zero-Lifetime particles have no natural death, but their original
	// occurrence still ends at its authored notify boundary. Owner-sustained
	// ambience instead ends through the existing runtime owner contract.
	const f32_t fSourceZeroEnd = m_fSourceLoopEndSeconds > 0.f
									 ? m_fSourceLoopEndSeconds
									 : (m_bOwnerSustainedSourceLoops ? (numeric_limits<f32_t>::max)()
																	 : Element.Detail.Timing.fStartDelaySeconds +
																		   Element.Detail.Timing.fLifeTimeSeconds);

	// 판단 1. 수명이 0인 원본 입자는 자연 소멸 시각이 없다. 발생 구간 끝에서 정리하되, 소유자가 유지하는 반복 효과에는 소유자 수명 정책을 적용한다.
	if (m_fSampleTimeSeconds >= fSourceZeroEnd)
	{
		erase_if(State.Particles, Has_ZeroLifetime<PARTICLE_STATE>);
	}

	const f32_t fEmitterElapsed =
		(std::max)(0.f,
				   m_fSampleTimeSeconds - Element.Detail.Timing.fStartDelaySeconds -
					   (Element.SourceRecipe.bEnabled ? Element.SourceRecipe.fEmitterDelaySeconds : 0.f));
	const f32_t fEmitterDuration = Element.SourceRecipe.fEmitterDurationSeconds > 0.f
									   ? Element.SourceRecipe.fEmitterDurationSeconds
									   : Element.Detail.Timing.fLifeTimeSeconds;
	f32_t fEmitterTime = fEmitterElapsed;

	if (Element.SourceRecipe.bEnabled && fEmitterDuration > 0.f)
	{
		const bool_t bFiniteComplete =
			0u != Element.SourceRecipe.iEmitterLoopCount &&
			fEmitterElapsed >= fEmitterDuration * static_cast<f32_t>(Element.SourceRecipe.iEmitterLoopCount);

		fEmitterTime = bFiniteComplete ? fEmitterDuration : std::fmod(fEmitterElapsed, fEmitterDuration);
	}

	const EFFECT_PARTICLE_DESC& NativeParticle = Element.Detail.Particle;

	/* These optional native dynamics were introduced for V2 sprite-particle
	   reuse. V2 updates the particles present at the beginning of a tick and
	   appends births afterwards, so an enhanced native birth exports its exact
	   spawn state once. Legacy documents retain their historical birth-step
	   integration while every extension remains at its default. */
	const bool_t bDeferEnhancedNativeBirthIntegration =
		!Element.SourceRecipe.bEnabled &&
		(NativeParticle.fDrag > 0.f || NativeParticle.vRotationRangeDegrees.x != 0.f ||
		 NativeParticle.vRotationRangeDegrees.y != 0.f || NativeParticle.vSpinRangeDegreesPerSecond.x != 0.f ||
		 NativeParticle.vSpinRangeDegreesPerSecond.y != 0.f || NativeParticle.bSubUVOverLife ||
		 NativeParticle.InitialVelocity.bUniformSolidAngle);

	const bool_t bGeneratesDeath =
		m_pPreparedResources->SourceDeathEventGeneratorElementIds.contains(Element.strElementId);

	/* A particle's spawn-owning step evaluates age zero.  On later steps,
	   reject the terminal age before running another module update, then commit
	   the next age before evaluating distributions.  This keeps the normalized
	   age exported by Rebuild_Frame identical to the age used by ParameterDynamic
	   and the other over-life modules without changing the existing per-step
	   velocity/position integration count. */
	if (!bGeneratesDeath)
	{
		// 사망 이벤트를 보내지 않는 방출기에서만 수명이 끝날 입자를 미리 제외한다.
		auto next = State.Particles.begin();

		for (auto current = State.Particles.begin(); current != State.Particles.end(); ++current)
		{
			if (current->iSpawnSimulationStep != m_iSimulationStep &&
				current->fAgeSeconds + fFixedDelta >= current->fLifeTimeSeconds)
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

	if (State.Particles.empty() || !Can_EvaluateElementWorld(Element))
	{
		return;
	}

	// Every particle in this emitter uses the same evaluated root for this tick.
	const float4x4_t ElementWorld = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
	const auto FieldModules = m_pPreparedResources->SourceVectorFieldModuleIndices.find(Element.strElementId);
	const auto VectorFieldUpdates = FieldModules == m_pPreparedResources->SourceVectorFieldModuleIndices.end()
										? std::vector<SOURCE_VECTOR_FIELD_UPDATE>{}
										: Prepare_SourceVectorFieldUpdates(Element, fEmitterTime, FieldModules->second);
	const auto& SourceUpdateModules = m_pPreparedResources->SourceUpdateModules.at(Element.strElementId);

	for (size_t iParticle = 0u; iParticle < State.Particles.size(); ++iParticle)
	{
		PARTICLE_STATE& Particle = State.Particles[iParticle];
		Particle.vSourceCollisionPreviousPosition = Particle.vPosition;

		const auto PreviousRotation = Particle.vRotationDegrees;
		const auto PreviousMeshRotation = Particle.vSourceMeshRotationDegrees;
		const auto PreviousOrbitOffset = Particle.vOrbitOffset;
		const bool_t bBirthStep = Particle.iSpawnSimulationStep == m_iSimulationStep;
		const f32_t fParticleDelta =
			bGeneratesDeath
				? (bBirthStep
					   ? 0.f
					   : (std::min)(fFixedDelta, (std::max)(0.f, Particle.fLifeTimeSeconds - Particle.fAgeSeconds)))
				: fFixedDelta;

		if (!bBirthStep)
		{
			Particle.fAgeSeconds = bGeneratesDeath
									   ? (std::min)(Particle.fLifeTimeSeconds, Particle.fAgeSeconds + fParticleDelta)
									   : Particle.fAgeSeconds + fFixedDelta;
		}

		if (bBirthStep && bDeferEnhancedNativeBirthIntegration)
		{
			continue;
		}

		const f32_t fNormalizedAge =
			Clamp01((Particle.bSourceZeroLifetime ? 0.f : Particle.fAgeSeconds / Particle.fLifeTimeSeconds));

		if (Element.SourceRecipe.bEnabled)
		{
			Apply_SourceUpdateModules(
				Element,
				State,
				Particle,
				fEmitterTime,
				fNormalizedAge,
				fParticleDelta,
				ElementWorld,
				VectorFieldUpdates,
				SourceUpdateModules);
		}
		else
		{
			Particle.vVelocityScale = {1.f, 1.f, 1.f};
			Particle.vVelocity =
				Add3(Particle.vVelocity, Scale3(Element.Detail.Particle.vAcceleration, fParticleDelta));

			if (Element.Detail.Particle.fDrag > 0.f)
			{
				Particle.vVelocity =
					Scale3(Particle.vVelocity, (std::max)(0.f, 1.f - Element.Detail.Particle.fDrag * fParticleDelta));
			}
		}

		const float3_t EffectiveVelocity =
			Particle.bSourceCollisionMovementFrozen ? float3_t{}
			: fParticleDelta > 0.f
				? Apply_TargetAttractor(Element, Particle, fNormalizedAge, fParticleDelta, ElementWorld, RootWorld)
				: Multiply3(Particle.vVelocity, Particle.vVelocityScale);

		Particle.vPosition = Add3(Particle.vPosition, Scale3(EffectiveVelocity, fParticleDelta));

		if (Particle.bSourceCollisionMovementFrozen)
		{
			// Cascade FreezeMovement stops translation and rotation only.
			// Source color, size, SubUV and lifetime modules still update above.
			Particle.vPosition = Particle.vSourceCollisionPreviousPosition;
			Particle.vRotationDegrees = PreviousRotation;
			Particle.vSourceMeshRotationDegrees = PreviousMeshRotation;
			Particle.vOrbitOffset = PreviousOrbitOffset;
		}

		if (Particle.bSourceCollisionRotationFrozen)
		{
			Particle.vRotationDegrees = PreviousRotation;
			Particle.vSourceMeshRotationDegrees = PreviousMeshRotation;
		}

		// 판단 1-1. 죽음 이벤트가 필요한 입자는 목록에서 지우기 전에 마지막 위치·속도로 이벤트를 만든다. 뒤따르는 이펙트가 소멸 직전의 운동을 이어받을 수 있다.
		if (bGeneratesDeath && Particle.fAgeSeconds >= Particle.fLifeTimeSeconds)
		{
			// Preserve the terminal world position and effective velocity before removal.
			PARTICLE_STATE Terminal = Particle;
			Terminal.vVelocity = EffectiveVelocity;
			Queue_ParticleEvents(Element, State, Terminal, ElementWorld, "epet_death", fEmitterTime);
		}
	}

	erase_if(State.Particles, Is_Expired<PARTICLE_STATE>);
}

// 역행렬을 구한다. 계산 입력은 nullptr, XMLoadFloat4x4(&targetRoot)이다.
void CEffectPlayback::Apply_SourceEmitterDirectLocations(const float4x4_t& RootWorld)
{
	for (const auto& [elementIndex, moduleIndex] : m_pPreparedResources->SourceDirectLocationModules)
	{
		const auto& element = Get_StagedDocument().Elements[elementIndex];

		if (!Is_PlaybackElementAdmitted(element) || !Can_EvaluateElementWorld(element))
		{
			continue;
		}

		const auto& module = element.SourceRecipe.Modules[moduleIndex];
		const string providerId(SourceString(module, "runtime.providerelementid"));
		const auto providerIndex = m_pPreparedResources->ParticleProviderElementIndices.find(providerId);
		const auto providerState = m_States.find(providerId);
		const auto state = m_States.find(element.strElementId);

		// 판단 1. m_pPreparedResources->ParticleProviderElementIndices의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저
		// 처리한다.
		if (providerIndex == m_pPreparedResources->ParticleProviderElementIndices.end() ||
			providerState == m_States.end() || state == m_States.end())
		{
			continue;
		}

		const auto& provider = Get_StagedDocument().Elements[providerIndex->second];

		if (!Can_EvaluateElementWorld(provider))
		{
			continue;
		}

		const auto providerWorld = Evaluate_ElementWorld(provider, m_fSampleTimeSeconds, RootWorld);
		const auto elementWorld = Evaluate_ElementWorld(element, m_fSampleTimeSeconds, RootWorld);
		const auto count = (std::min)(state->second.Particles.size(), providerState->second.Particles.size());

		for (size_t index = 0u; index < count; ++index)
		{
			auto& particle = state->second.Particles[index];

			if (particle.bSourceCollisionMovementFrozen)
			{
				continue;
			}

			const auto& source = providerState->second.Particles[index];

			// DirectLoc binds the same live index for the particle's life; it neither
			// picks another random source nor adds another frame of velocity motion.
			const auto& sourceRoot = provider.Detail.Particle.bLocalSpace ? providerWorld : source.SpawnRootWorld;
			const auto& targetRoot = element.Detail.Particle.bLocalSpace ? elementWorld : particle.SpawnRootWorld;
			particle.vPosition = Transform_Coord(
				Transform_Coord(source.vPosition, XMLoadFloat4x4(&sourceRoot)),
				XMMatrixInverse(nullptr, XMLoadFloat4x4(&targetRoot)));
		}
	}
}

// m_pPreparedResources->SourceWorldCollisionModules가 비어 있는 경우 이 단계에서 반환한다.
void CEffectPlayback::Apply_SourceWorldCollisions(const float4x4_t& RootWorld)
{
	if (m_pPreparedResources->SourceWorldCollisionModules.empty())
	{
		return;
	}

	auto& Game = CGameInstance::Get();

	auto* Physics = Game.Get_PhysicsManager();

	if (!Physics)
	{
		return;
	}

	const auto* View = Game.Get_Transform(D3DTS::VIEW);
	const auto CameraMatrix = View ? XMMatrixInverse(nullptr, XMLoadFloat4x4(View)) : XMMatrixIdentity();
	float3_t Camera{};

	XMStoreFloat3(&Camera, CameraMatrix.r[3]);

	for (const auto& [ElementIndex, ModuleIndex] : m_pPreparedResources->SourceWorldCollisionModules)
	{
		const auto& Element = Get_StagedDocument().Elements[ElementIndex];

		if (!Is_PlaybackElementAdmitted(Element) || !Can_EvaluateElementWorld(Element))
		{
			continue;
		}

		const auto StateIt = m_States.find(Element.strElementId);

		// 판단 1. m_States의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (StateIt == m_States.end())
		{
			continue;
		}

		const auto& Module = Element.SourceRecipe.Modules[ModuleIndex];
		const auto CurrentRoot = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);

		for (auto& Particle : StateIt->second.Particles)
		{
			if (Particle.bSourceCollisionMovementFrozen || Particle.bSourceCollisionRotationFrozen ||
				Particle.fAgeSeconds < Particle.fSourceCollisionDelay)
			{
				continue;
			}

			const auto& Root = Element.Detail.Particle.bLocalSpace ? CurrentRoot : Particle.SpawnRootWorld;
			const matrix_t Matrix = XMLoadFloat4x4(&Root);
			const auto Start = Transform_Coord(Particle.vSourceCollisionPreviousPosition, Matrix);
			const auto End = Transform_Coord(Particle.vPosition, Matrix);

			if (View && Length3(Subtract3(Start, Camera)) > .01f * SourceNumber(Module, "maxcollisiondistance", 1000.f))
			{
				continue;
			}

			const auto LocalHalf = Scale3(Particle.vSize, .5f * SourceNumber(Module, "dirscalar", 1.f));
			const float3_t Half(
				std::fabs(LocalHalf.x * Root._11) + std::fabs(LocalHalf.y * Root._21) +
					std::fabs(LocalHalf.z * Root._31),
				std::fabs(LocalHalf.x * Root._12) + std::fabs(LocalHalf.y * Root._22) +
					std::fabs(LocalHalf.z * Root._32),
				std::fabs(LocalHalf.x * Root._13) + std::fabs(LocalHalf.y * Root._23) +
					std::fabs(LocalHalf.z * Root._33));
			Engine::PHYSICS_STATIC_SWEEP_HIT Hit;

			if (!Physics->Sweep_StaticBox(Start, End, Half, Hit))
			{
				continue;
			}

			// The existing bounded event queue receives the actual contact
			// before collision completion or bounce changes the source particle.
			// Collision receivers currently admit location-only spawning.
			PARTICLE_STATE Impact = Particle;
			Impact.vPosition =
				Transform_Coord(Lerp3Clamped(Start, End, Hit.fTravelFraction), XMMatrixInverse(nullptr, Matrix));

			const f32_t EmitterElapsed = (std::max)(0.f,
													m_fSampleTimeSeconds - Element.Detail.Timing.fStartDelaySeconds -
														Element.SourceRecipe.fEmitterDelaySeconds);
			const f32_t EmitterDuration = Element.SourceRecipe.fEmitterDurationSeconds > 0.f
											  ? Element.SourceRecipe.fEmitterDurationSeconds
											  : Element.Detail.Timing.fLifeTimeSeconds;
			const bool_t FiniteComplete = Element.SourceRecipe.iEmitterLoopCount != 0u &&
										  EmitterElapsed >= EmitterDuration * Element.SourceRecipe.iEmitterLoopCount;
			const f32_t EmitterTime = EmitterDuration <= 0.f ? EmitterElapsed
									  : FiniteComplete       ? EmitterDuration
															 : std::fmod(EmitterElapsed, EmitterDuration);

			Queue_ParticleEvents(Element, StateIt->second, Impact, CurrentRoot, "epet_collision", EmitterTime);

			if (Particle.iSourceCollisionsRemaining == 0u)
			{
				if (SourceString(Module, "collisioncompletionoption") == "epcc_freezemovement")
				{
					const auto Contact =
						Add3(Lerp3Clamped(Start, End, Hit.fTravelFraction), Scale3(Hit.vNormal, 1.e-4f));

					Particle.vPosition = Transform_Coord(Contact, XMMatrixInverse(nullptr, Matrix));
					Particle.vVelocity = {};
					Particle.vBaseVelocity = {};
					Particle.vTargetAttractorWorldVelocity = {};
					Particle.bSourceCollisionMovementFrozen = true;
				}
				else if (SourceString(Module, "collisioncompletionoption") == "epcc_freezerotation")
				{
					Particle.bSourceCollisionRotationFrozen = true;
				}
				else
				{
					Particle.fAgeSeconds = Particle.fLifeTimeSeconds;
				}

				continue;
			}

			--Particle.iSourceCollisionsRemaining;

			const matrix_t Inverse = XMMatrixInverse(nullptr, Matrix);
			const auto Contact = Add3(Lerp3Clamped(Start, End, Hit.fTravelFraction), Scale3(Hit.vNormal, 1.e-4f));
			Particle.vPosition = Transform_Coord(Contact, Inverse);

			const auto WorldVelocity = Transform_Normal(Particle.vVelocity, Matrix);
			const float Dot =
				WorldVelocity.x * Hit.vNormal.x + WorldVelocity.y * Hit.vNormal.y + WorldVelocity.z * Hit.vNormal.z;
			const auto Reflected = Subtract3(WorldVelocity, Scale3(Hit.vNormal, 2.f * Dot));
			Particle.vVelocity = Transform_Normal(Multiply3(Reflected, Particle.vSourceCollisionDamping), Inverse);
			Particle.vBaseVelocity = Particle.vVelocity;
			Particle.vRotationRateDegreesPerSecond =
				Multiply3(Particle.vRotationRateDegreesPerSecond, Particle.vSourceCollisionRotationDamping);
			Particle.vSourceMeshRotationRateDegreesPerSecond =
				Multiply3(Particle.vSourceMeshRotationRateDegreesPerSecond, Particle.vSourceCollisionRotationDamping);
		}

		erase_if(StateIt->second.Particles, Is_Expired<PARTICLE_STATE>);
	}
}

// 호출 위치 · CEffectPlayback::Apply_SourceSpawnModules
// std::floor(Tile.x) 값을 0.f~Columns - 1.f 범위로 제한해 계산한다.
void CEffectPlayback::Apply_SourceSubUV(
	const EFFECT_ELEMENT_DESC& Element,
	ELEMENT_STATE& State,
	PARTICLE_STATE& Particle,
	const EFFECT_SOURCE_MODULE_DESC& Module,
	const f32_t fNormalizedAge,
	const bool_t bSpawn,
	const f32_t fEmitterTimeSeconds,
	const f32_t fFixedDelta,
	const SOURCE_UPDATE_MODULE* pPreparedModule)
{
	// 판단 1. 이미 준비한 모듈에는 갱신 허용 여부가 저장돼 있다. 준비 자료가 없으면 원본 모듈에서 이번 단계가 생성인지 갱신인지에 해당하는 플래그를 읽는다.
	if (!(pPreparedModule != nullptr ? pPreparedModule->bUpdateEnabled
									 : SourceBool(
										   Module,
										   bSpawn ? "bspawnmodule" : "bupdatemodule",
										   !bSpawn || !SourceClass_Matches(Module, "particlemodulesubuvselect"))))
	{
		return;
	}

	const auto* Required = pPreparedModule != nullptr
							   ? (pPreparedModule->iRequiredModuleIndex == SOURCE_UPDATE_MODULE::MISSING_INDEX
									  ? nullptr
									  : &Element.SourceRecipe.Modules[pPreparedModule->iRequiredModuleIndex])
							   : Find_SourceModule(Element, "particlemodulerequired");

	if (SourceClass_Matches(Module, "particlemodulesubuvselect"))
	{
		// Cascade selects horizontal/vertical tile coordinates at relative age.
		const float Columns = Required ? SourceNumber(*Required, "subimages_horizontal", 1.f) : 1.f;
		const float Rows = Required ? SourceNumber(*Required, "subimages_vertical", 1.f) : 1.f;
		const auto Tile = Evaluate_ModuleVector(
			State,
			Module,
			pPreparedModule ? pPreparedModule->Distribution(Module, 0u)
							: Find_SourceDistribution(&Module, "subimageselect"),
			fNormalizedAge,
			float3_t{});

		Particle.bSourceRandomSubUV = false;
		Particle.fSubImageIndex = std::clamp(std::floor(Tile.x), 0.f, Columns - 1.f) +
								  std::clamp(std::floor(Tile.y), 0.f, Rows - 1.f) * Columns;
		return;
	}

	if (pPreparedModule != nullptr ? pPreparedModule->bSubUVMovie
								   : SourceClass_Matches(Module, "particlemodulesubuvmovie"))
	{
		const uint32_t Columns =
			pPreparedModule
				? pPreparedModule->iSubUVCount
				: (Required ? static_cast<uint32_t>(SourceNumber(*Required, "subimages_horizontal", 1.f)) : 1u);
		const uint32_t Rows =
			pPreparedModule
				? 1u
				: (Required ? static_cast<uint32_t>(SourceNumber(*Required, "subimages_vertical", 1.f)) : 1u);
		const uint32_t Count = (std::max)(1u, Columns * Rows);

		if (bSpawn)
		{
			const f32_t StartingFrame = SourceNumber(Module, "startingframe", 1.f);
			// UE3 uses one-based explicit frames; zero chooses once at birth.
			Particle.fSubImageIndex =
				StartingFrame == 0.f
					? static_cast<f32_t>(
						  (std::min)(Count - 1u, static_cast<uint32_t>(Next_ModuleRandom(State, Module) * Count)))
					: std::fmod(StartingFrame - 1.f, static_cast<f32_t>(Count));
		}
		else
		{
			const f32_t RateTime =
				(pPreparedModule ? pPreparedModule->UseEmitterTime[0u] : SourceBool(Module, "buseemittertime", false))
					? fEmitterTimeSeconds
					: fNormalizedAge;
			const f32_t Rate = Evaluate_ModuleFloat(
				State,
				Module,
				pPreparedModule ? pPreparedModule->Distribution(Module, 0u)
								: Find_SourceDistribution(&Module, "framerate"),
				RateTime,
				0.f);
			const f32_t FrameCount = static_cast<f32_t>(Count);
			Particle.fSubImageIndex = std::fmod(Particle.fSubImageIndex + Rate * fFixedDelta, FrameCount);

			if (Particle.fSubImageIndex < 0.f)
			{
				Particle.fSubImageIndex += FrameCount;
			}
		}

		return;
	}

	if (bSpawn)
	{
		const auto& Profile = Element.Material.SourceMaterial.strRuntimeShaderProfileId;
		Particle.bSourceRandomSubUV =
			Required && SourceString(*Required, "interpolationmethod") == "psuvim_random" &&
			(Find_ArtistProgram(Profile) || Find_WarlordNativeProgram(Profile) || Find_LanceMasterVAProgram(Profile));
	}

	if (!Particle.bSourceRandomSubUV || !Required)
	{
		Particle.fSubImageIndex = Evaluate_ModuleFloat(
			State,
			Module,
			pPreparedModule ? pPreparedModule->Distribution(Module, 0u)
							: Find_SourceDistribution(&Module, "subimageindex"),
			fNormalizedAge,
			0.f);
		return;
	}

	// UE3 Random chooses at birth. Changes==0 holds that image for life.
	// The cooked RandomImageTime is a relative-age interval, not seconds.
	if (!bSpawn && (pPreparedModule ? pPreparedModule->fRandomImageChanges
									: SourceNumber(*Required, "randomimagechanges", 0.f)) == 0.f)
	{
		return;
	}

	const f32_t Interval =
		pPreparedModule ? pPreparedModule->fRandomImageTime : SourceNumber(*Required, "randomimagetime", 1.f);

	// 판단 2. 무작위 타일은 생성 시점과 첫 표본에서 고른다. 변경 간격이 양수이면 그 시간이 지난 뒤에만 다시 뽑으므로 같은 입자의 아틀라스 그림이 틱마다 바뀌지 않는다.
	if (bSpawn || Interval == 0.f || Particle.fSourceSubUVLastRandomAge == 0.f ||
		fNormalizedAge - Particle.fSourceSubUVLastRandomAge > Interval)
	{
		const uint32_t Columns = pPreparedModule
									 ? pPreparedModule->iSubUVCount
									 : static_cast<uint32_t>(SourceNumber(*Required, "subimages_horizontal", 1.f));
		const uint32_t Rows =
			pPreparedModule ? 1u : static_cast<uint32_t>(SourceNumber(*Required, "subimages_vertical", 1.f));
		const uint32_t Count = (std::max)(1u, Columns * Rows);
		Particle.fSubImageIndex =
			static_cast<f32_t>((std::min)(Count - 1u, static_cast<uint32_t>(Next_ModuleRandom(State, Module) * Count)));
		Particle.fSourceSubUVLastRandomAge = fNormalizedAge;
	}
}

NS_END
