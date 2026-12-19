#include "Effect_Playback_Internal.h"
#include "Effect_ParticleUpdatePool.h"
#include "GameInstance.h"
#include "Engine_RenderTypes.h"

// 60Hz 한 단계에서 방출, 기존 입자 갱신과 이벤트 실행 순서를 결정한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

// 호출 위치 · CEffectPlayback::Update
// true 값을 m_bFrameInputsDirty에 기록한다. m_ParticleUpdateTasks 항목을 정렬해 후속 작업에 넘긴다.
bool_t CEffectPlayback::Step(const f32_t fFixedDelta, const float4x4_t& RootWorld)
{
	m_bFrameInputsDirty = true;

	// Engine::CProfilerScope profile(
	// CGameInstance::Get().Get_Profiler(), "Effect.Playback.FixedStep");
	const f32_t fNextSampleTime =
		static_cast<f32_t>(static_cast<f64_t>(m_iSimulationStep + 1u) * FIXED_STEP_SECONDS_EXACT);

	if (!Refresh_ModelCueAnchors(fNextSampleTime, RootWorld))
	{
		return false;
	}

	// 생성 이벤트와 사망 이벤트가 같은 단계를 공유한다. 어느 쪽에서 넘쳐도 단계 시작 시점으로 복구한다.
	struct STEP_SNAPSHOT final
	{
		void Restore() const
		{
			if (Playback.m_bHasPortableSourceEvents)
			{
				Playback.m_States = States;
			}

			Playback.m_iSimulationStep = SimulationStep;
			Playback.m_fSampleTimeSeconds = SampleTimeSeconds;
			Playback.m_vPreviousRootPosition = PreviousRootPosition;
			Playback.m_vParentVelocity = ParentVelocity;
			Playback.m_bPreviousRootPositionInitialized = RootInitialized;
			Playback.m_PendingSourceEvents.clear();
			Playback.m_bSourceEventQueueOverflow = false;
			Playback.m_strSourceVisualProgramStatus =
				"Portable source event queue overflow rolled back the fixed step.";
		}
		CEffectPlayback& Playback;
		unordered_map<string, ELEMENT_STATE> States;
		uint64_t SimulationStep;
		f32_t SampleTimeSeconds;
		float3_t PreviousRootPosition;
		float3_t ParentVelocity;
		bool_t RootInitialized;
	};
	const STEP_SNAPSHOT Previous{
		*this,
		m_bHasPortableSourceEvents ? m_States : unordered_map<string, ELEMENT_STATE>{},
		m_iSimulationStep,
		m_fSampleTimeSeconds,
		m_vPreviousRootPosition,
		m_vParentVelocity,
		m_bPreviousRootPositionInitialized};
	const float3_t CurrentRootPosition = Get_Translation(RootWorld);

	if (m_bPreviousRootPositionInitialized)
	{
		m_vParentVelocity = Scale3(Subtract3(CurrentRootPosition, m_vPreviousRootPosition), 1.f / fFixedDelta);
	}
	else
	{
		m_vParentVelocity = {};
	}

	m_vPreviousRootPosition = CurrentRootPosition;
	m_bPreviousRootPositionInitialized = true;
	++m_iSimulationStep;
	m_fSampleTimeSeconds = static_cast<f32_t>(static_cast<f64_t>(m_iSimulationStep) * FIXED_STEP_SECONDS_EXACT);
	m_PendingSourceEvents.clear();
	m_bSourceEventQueueOverflow = false;

	// Track only source-motion emitters that consume inherited velocity. Sampling
	// before their activation delay preserves the actual previous fixed-step pose.
	for (const size_t iElement : m_pPreparedResources->SourceTransformVelocityElementIndices)
	{
		const auto& Element = Get_StagedDocument().Elements[iElement];

		if (!Is_PlaybackElementAdmitted(Element))
		{
			continue;
		}

		auto& State = m_States[Element.strElementId];
		State.vSourceTransformVelocity = {};

		if (!Can_EvaluateElementWorld(Element))
		{
			State.bSourceTransformVelocityInitialized = false;
			continue;
		}

		const auto Origin = Get_Translation(Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld));

		if (State.bSourceTransformVelocityInitialized)
		{
			State.vSourceTransformVelocity =
				Scale3(Subtract3(Origin, State.vPreviousSourceTransformOrigin), 1.f / fFixedDelta);
		}

		State.vPreviousSourceTransformOrigin = Origin;
		State.bSourceTransformVelocityInitialized = true;
	}

	{
		// Engine::CProfilerScope particleProfile(
		// CGameInstance::Get().Get_Profiler(), "Effect.Particle.Spawn");
		for (const EFFECT_ELEMENT_DESC& Element : Get_StagedDocument().Elements)
		{
			if (!Is_PlaybackElementAdmitted(Element))
			{
				continue;
			}

			ELEMENT_STATE& State = m_States[Element.strElementId];
			const f32_t fLocalTime = m_fSampleTimeSeconds - Element.Detail.Timing.fStartDelaySeconds;

			if (fLocalTime < 0.f)
			{
				continue;
			}

			if (Element.ActionCueAttachment.bEnabled && !Element.ActionCueAttachment.bFollow &&
				!State.bActionRootCaptured)
			{
				State.ActionRootWorld = RootWorld;
				State.bActionRootCaptured = true;
			}

			if (!Can_EvaluateElementWorld(Element))
			{
				continue;
			}

			const f32_t fEmitterElapsed =
				Element.SourceRecipe.bEnabled ? fLocalTime - Element.SourceRecipe.fEmitterDelaySeconds : fLocalTime;
			const f32_t fSourceEmissionDuration =
				Element.SourceRecipe.bEnabled && Element.SourceRecipe.fEmitterDurationSeconds > 0.f
					? (0u == Element.SourceRecipe.iEmitterLoopCount
						   ? Element.Detail.Timing.fLifeTimeSeconds
						   : Element.SourceRecipe.fEmitterDurationSeconds *
								 static_cast<f32_t>(Element.SourceRecipe.iEmitterLoopCount))
					: Element.Detail.Timing.fLifeTimeSeconds;
			const bool_t bBoundedSourceLoop = m_fSourceLoopEndSeconds > 0.f && Element.SourceRecipe.bEnabled &&
											  Element.SourceRecipe.iEmitterLoopCount == 0u;
			const bool_t bFirstManualBurstStep =
				!State.bBurstSpawned &&
				Is_ManualBurstOnlyParticle(Element, Is_SourceVisualProgramElementAdmitted(Element)) &&
				m_iSimulationStep == Calculate_ManualBurstFirstSpawnStep(Element.Detail.Timing.fStartDelaySeconds);

			if (Is_ParticleSimulationElement(Element, Is_SourceVisualProgramElementAdmitted(Element)) &&
				fEmitterElapsed >= 0.f &&
				((bBoundedSourceLoop ? m_fSampleTimeSeconds < m_fSourceLoopEndSeconds
									 : fEmitterElapsed <= fSourceEmissionDuration) ||
				 bFirstManualBurstStep ||
				 (m_bOwnerSustainedSourceLoops && Element.SourceRecipe.bEnabled &&
				  Element.SourceRecipe.iEmitterLoopCount == 0u)))
			{
				if (Is_PortableAuthoredParticleCarrier(Element) &&
					Element.Detail.Particle.fFixedCenterSpacingWorldUnits > 0.f)
				{
					// Authored spacing owns births; source modules own each particle payload.
					// Do not also consume the recipe burst/rate at the same lattice points.
					Spawn_FixedCenterSpacingParticles(Element, State, RootWorld);
				}
				else if (Element.SourceRecipe.bEnabled)
				{
					const EFFECT_CASCADE_RECIPE_DESC& Recipe = Element.SourceRecipe;
					const f32_t fEmitterDuration = Recipe.fEmitterDurationSeconds > 0.f
													   ? Recipe.fEmitterDurationSeconds
													   : Element.Detail.Timing.fLifeTimeSeconds;
					const uint32_t iLoopIndex =
						fEmitterDuration > 0.f ? static_cast<uint32_t>(std::floor(fEmitterElapsed / fEmitterDuration))
											   : 0u;
					const bool_t bLoopAllowed = 0u == Recipe.iEmitterLoopCount || iLoopIndex < Recipe.iEmitterLoopCount;

					if (bLoopAllowed)
					{
						const f32_t fEmitterTime =
							fEmitterDuration > 0.f ? fEmitterElapsed - static_cast<f32_t>(iLoopIndex) * fEmitterDuration
												   : fLocalTime;

						if (iLoopIndex != State.iSourceLoopIndex)
						{
							State.iSourceLoopIndex = iLoopIndex;
							State.iNextSourceBurst = 0u;
							State.fSpawnAccumulator = 0.f;

							// A looping ribbon remains one connected distance stream. Clearing
							// its residual here discards travel at every emitter-loop boundary.
							if (!Is_PortableAuthoredRibbonCarrier(Element))
							{
								State.fSourceSpawnPerUnitAccumulator = 0.f;
								State.bSourceSpawnPerUnitOriginInitialized = false;
							}

							Reset_LoopingModuleRandomStates(State);
						}

						while (State.iNextSourceBurst < Recipe.Bursts.size() &&
							   Recipe.Bursts[State.iNextSourceBurst].fTimeSeconds <= fEmitterTime + 0.5f * fFixedDelta)
						{
							const EFFECT_PARTICLE_BURST_DESC& Burst = Recipe.Bursts[State.iNextSourceBurst++];
							const uint32_t iCount =
								Burst.iCountMaximum <= Burst.iCountMinimum
									? Burst.iCountMaximum
									: Burst.iCountMinimum +
										  Next_Random(State) % (Burst.iCountMaximum - Burst.iCountMinimum + 1u);

							/* The random draw happens first either way, so trimming
						   the burst does not shift the emitter random stream. */
							Spawn_Particles(Element, State, Scale_SourceCount(Element, iCount), RootWorld);
						}

						if (Is_PortableAuthoredRibbonCarrier(Element) && !State.bBurstSpawned)
						{
							const auto* ribbon = Find_SourceModule(Element, "particlemoduletypedataribbon");

							if (ribbon && SourceBool(*ribbon, "bspawninitialparticle", false))
							{
								Spawn_Particles(Element, State, 1u, RootWorld);
							}

							State.bBurstSpawned = true;
						}

						const EFFECT_SOURCE_MODULE_DESC* pSpawnModule =
							Find_SourceModule(Element, "particlemodulespawn");
						const f32_t fRate = nullptr == pSpawnModule ? Element.Detail.Particle.fSpawnRatePerSecond
																	: Evaluate_ModuleFloat(
																		  State,
																		  *pSpawnModule,
																		  "rate",
																		  fEmitterTime,
																		  Element.Detail.Particle.fSpawnRatePerSecond);
						const EFFECT_DISTRIBUTION_DESC* pRateScaleDistribution =
							Find_SourceDistribution(pSpawnModule, "ratescale");

						/* Cascade's null CDO RateScale is multiplicative identity.  It must
					   neither collapse Rate to zero nor advance the emitter random stream. */
						const f32_t fRateScale =
							nullptr == pRateScaleDistribution ||
									Is_SourceNullCdoDistribution(*pRateScaleDistribution, 1u)
								? 1.f
								: Evaluate_ModuleFloat(State, *pSpawnModule, "ratescale", fEmitterTime, 1.f);

						State.fSpawnAccumulator += (std::max)(0.f, fRate * fRateScale) * fFixedDelta *
												   Element.Detail.Particle.SourceScale.fCount;

						const uint32_t iSpawnCount = static_cast<uint32_t>(std::floor(State.fSpawnAccumulator));
						State.fSpawnAccumulator -= static_cast<f32_t>(iSpawnCount);
						Spawn_Particles(Element, State, iSpawnCount, RootWorld);

						const float3_t PreviousDistanceOrigin = State.vSourceSpawnPerUnitPreviousOrigin;
						const f32_t fPreviousDistanceFraction = State.fSourceSpawnPerUnitAccumulator;
						f64_t fDistanceSpawnContribution = 0.0;
						const uint32_t iSpawnPerUnitCount = Consume_SourceSpawnPerUnit(
							Element,
							State,
							fEmitterTime,
							RootWorld,
							&fDistanceSpawnContribution);

						if (Is_PortableAuthoredRibbonCarrier(Element) && !Element.Detail.Particle.bLocalSpace &&
							iSpawnPerUnitCount > 0u && fDistanceSpawnContribution > 0.0)
						{
							// SpawnPerUnit counts crossings along the actual fixed-step bone
							// motion; placing them all at its endpoint makes duplicate knots
							// and long holes. Reuse source spawning at each distance crossing.
							float4x4_t SpawnWorld = Evaluate_ElementWorld(Element, m_fSampleTimeSeconds, RootWorld);
							const float3_t DistanceDelta =
								Subtract3(State.vSourceSpawnPerUnitPreviousOrigin, PreviousDistanceOrigin);

							for (uint32_t iBirth = 0u; iBirth < iSpawnPerUnitCount; ++iBirth)
							{
								const f32_t fRatio = static_cast<f32_t>(std::clamp(
									(1.0 - fPreviousDistanceFraction + iBirth) / fDistanceSpawnContribution,
									0.0,
									1.0));
								const float3_t Origin = Add3(PreviousDistanceOrigin, Scale3(DistanceDelta, fRatio));
								SpawnWorld._41 = Origin.x;
								SpawnWorld._42 = Origin.y;
								SpawnWorld._43 = Origin.z;
								Spawn_Particles(Element, State, 1u, RootWorld, nullptr, false, &SpawnWorld);
							}
						}
						else
						{
							Spawn_Particles(Element, State, iSpawnPerUnitCount, RootWorld);
						}
					}
				}
				else
				{
					if (Element.Detail.Particle.fFixedCenterSpacingWorldUnits > 0.f)
					{
						Spawn_FixedCenterSpacingParticles(Element, State, RootWorld);
					}
					else
					{
						if (!State.bBurstSpawned)
						{
							Spawn_Particles(
								Element,
								State,
								Element.Detail.Particle.iBurstCount,
								RootWorld,
								nullptr,
								true);
							State.bBurstSpawned = true;
						}

						State.fSpawnAccumulator += Element.Detail.Particle.fSpawnRatePerSecond * fFixedDelta;

						const uint32_t iSpawnCount = static_cast<uint32_t>(std::floor(State.fSpawnAccumulator));
						State.fSpawnAccumulator -= static_cast<f32_t>(iSpawnCount);
						Spawn_Particles(Element, State, iSpawnCount, RootWorld);
					}
				}
			}
		}
	}

	if (!Dispatch_SourceEvents(fFixedDelta, RootWorld, 0u))
	{
		Previous.Restore();
		return false;
	}

	const size_t iDispatchedSpawnEvents = m_PendingSourceEvents.size();

	{
		// Engine::CProfilerScope particleProfile(
		// CGameInstance::Get().Get_Profiler(), "Effect.Particle.Update");
		m_ParticleUpdateTasks.clear();
		size_t iParticleCount = 0u;

		// 판단 1. m_ParticleUpdateTasks에 넣을 값은 Get_StagedDocument().Elements의 각 항목에서 가져온다.
		for (const EFFECT_ELEMENT_DESC& Element : Get_StagedDocument().Elements)
		{
			if (!Is_PlaybackElementAdmitted(Element))
			{
				continue;
			}

			ELEMENT_STATE& State = m_States[Element.strElementId];

			if (State.Particles.empty())
			{
				continue;
			}

			iParticleCount += State.Particles.size();
			m_ParticleUpdateTasks.push_back(
				{&Element, &State, State.Particles.size() * (1u + Element.SourceRecipe.Modules.size())});
		}

		// CEffectPlayback::Step의 Context에서 pPlayback, fFixedDelta를 함께 보관한다.
		struct UPDATE_CONTEXT final
		{
			static void Execute(void* pContext, size_t iTask)
			{
				const auto& Batch = *static_cast<const UPDATE_CONTEXT*>(pContext);
				PARTICLE_ROOT_CACHE_SCOPE rootCache(Batch.RootCacheEnabled, Batch.Profiler);
				const auto& Task = Batch.pPlayback->m_ParticleUpdateTasks[iTask];
				Batch.pPlayback->Update_Particles(*Task.pElement, *Task.pState, Batch.fFixedDelta, *Batch.pRootWorld);
			}
			CEffectPlayback* pPlayback;
			f32_t fFixedDelta;
			const float4x4_t* pRootWorld;
			bool RootCacheEnabled;
			Engine::CProfiler* Profiler;
		};
		UPDATE_CONTEXT Context{
			this,
			fFixedDelta,
			&RootWorld,
			CGameInstance::Get().Get_RenderOptimizationSettings().ParticleRootCacheEnabled,
			CGameInstance::Get().Get_Profiler()};

		// 판단 2. 각 작업이 독립적인 난수 상태와 입자 배열을 가질 때만 병렬로 갱신한다.
		// Run이 끝날 때까지 Context와 루트 행렬은 살아 있다. 사망 이벤트는 문서 순서대로 처리한다.
		if (!m_bHasPortableSourceEvents && m_pPreparedResources->SourceDeathEventGeneratorElementIds.empty() &&
			m_ParticleUpdateTasks.size() >= 4u && iParticleCount >= 512u)
		{
			// 작업량이 큰 방출기를 먼저 배정한다. 최종 프레임은 원래 문서 순서로 조립한다.
			std::ranges::sort(m_ParticleUpdateTasks, std::greater<>{}, &PARTICLE_UPDATE_TASK::iWork);
			Run_EffectParticleUpdates(
				m_ParticleUpdateTasks.size(),
				&Context,
				UPDATE_CONTEXT::Execute,
				CGameInstance::Get().Get_Profiler());
		}
		else
		{
			for (size_t iTask = 0u; iTask < m_ParticleUpdateTasks.size(); ++iTask)
			{
				UPDATE_CONTEXT::Execute(&Context, iTask);
			}
		}
	}
	// Cross-emitter DirectLoc reads only after every independent update job has joined.
	Apply_SourceEmitterDirectLocations(RootWorld);
	Apply_SourceWorldCollisions(RootWorld);

	if (!Dispatch_SourceEvents(fFixedDelta, RootWorld, iDispatchedSpawnEvents))
	{
		Previous.Restore();
		return false;
	}

	{
		// Engine::CProfilerScope historyProfile(
		// CGameInstance::Get().Get_Profiler(),
		// "Effect.TrailAfterimage.Simulate");
		for (const EFFECT_ELEMENT_DESC& Element : Get_StagedDocument().Elements)
		{
			if (!Is_PlaybackElementAdmitted(Element))
			{
				continue;
			}

			ELEMENT_STATE& State = m_States[Element.strElementId];

			// 판단 3. EFFECT_ELEMENT_KIND::TRAIL 상태에 들어온 경우의 동작은 Sample_Trail 호출로 처리한다.
			if (EFFECT_ELEMENT_KIND::TRAIL == Element.eKind)
			{
				Sample_Trail(Element, State, fFixedDelta, RootWorld);
			}

			if ((EFFECT_ELEMENT_KIND::MESH == Element.eKind || EFFECT_ELEMENT_KIND::SPRITE == Element.eKind) &&
				Element.Detail.Timing.fAfterImageSeconds > 0.f && Element.Detail.AfterImage.iMaxCopies > 0u)
			{
				Sample_AfterImages(Element, State, fFixedDelta, RootWorld);
			}
		}
	}
	return true;
}

NS_END
