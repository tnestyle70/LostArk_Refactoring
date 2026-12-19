#include "Effect_Playback_Internal.h"

// 방출기 간 이벤트를 모은 뒤 같은 고정 단계에서 소비한다.

NS_BEGIN(Client)

using namespace EffectPlaybackDetail;

// 호출 위치 · CEffectPlayback::Spawn_Particles
// Event 항목을 m_PendingSourceEvents 끝에 추가해 수집한 순서를 보존한다.
void CEffectPlayback::Queue_ParticleEvents(
	const EFFECT_ELEMENT_DESC& Element,
	ELEMENT_STATE& State,
	const PARTICLE_STATE& Particle,
	const float4x4_t& ElementWorld,
	const string_view strEventType,
	const f32_t fEmitterTimeSeconds)
{
	if (!m_pPreparedResources->SourceSpawnRecipes.at(Element.strElementId).bHasEventGenerator)
	{
		return;
	}

	// 판단 1. m_PendingSourceEvents에 넣을 값은 Element.SourceRecipe.Modules의 각 항목에서 가져온다.
	for (const EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
	{
		if (!SourceModule_Enabled(Module) || !SourceClass_Matches(Module, "particlemoduleeventgenerator"))
		{
			continue;
		}

		for (uint32_t iEvent = 0u; iEvent < 64u; ++iEvent)
		{
			const string Prefix = "events[" + std::to_string(iEvent) + "].";
			const string_view Type = SourceString(Module, Prefix + "type");

			if (Type.empty())
			{
				if (0u == iEvent)
				{
					continue;
				}

				break;
			}

			if (Type != strEventType)
			{
				continue;
			}

			const string CounterId = Module.strStableId + ":" + std::to_string(iEvent) + ":" + string(strEventType);
			const uint32_t iTrackingCount = ++State.EventTrackingCounts[CounterId];
			const uint32_t iFrequency =
				static_cast<uint32_t>((std::max)(0.f, SourceNumber(Module, Prefix + "frequency", 0.f)));

			if (0u != iFrequency && 0u != iTrackingCount % iFrequency)
			{
				continue;
			}

			const float4x4_t& ParticleRoot =
				Element.Detail.Particle.bLocalSpace ? ElementWorld : Particle.SpawnRootWorld;
			float3_t EventPosition = Particle.vPosition;

			if (SourceBool(Module, Prefix + "buseorbitoffset", false))
			{
				EventPosition = Add3(EventPosition, Evaluate_SourceOrbitOffset(Particle));
			}

			SOURCE_PARTICLE_EVENT Event;
			Event.strType = string(Type);
			Event.strName = string(SourceString(Module, Prefix + "customname"));
			Event.fEmitterTimeSeconds = fEmitterTimeSeconds;
			Event.vPosition = Transform_Coord(EventPosition, XMLoadFloat4x4(&ParticleRoot));
			Event.vVelocity = Transform_Normal(Particle.vVelocity, XMLoadFloat4x4(&ParticleRoot));

			if (m_PendingSourceEvents.size() >= MAX_SOURCE_EVENTS_PER_STEP)
			{
				m_bSourceEventQueueOverflow = true;
				return;
			}

			m_PendingSourceEvents.push_back(std::move(Event));
		}
	}
}

// 호출 위치 · CEffectPlayback::Step
// m_bSourceEventQueueOverflow 조건이 켜진 경우 false를 반환한다. 입력 RootWorld와 Element, State를 Spawn_Particles에 전달한다.
bool_t CEffectPlayback::Dispatch_SourceEvents(
	const f32_t fFixedDelta, const float4x4_t& RootWorld, const size_t iFirstEvent)
{
	UNREFERENCED_PARAMETER(fFixedDelta);

	if (m_bSourceEventQueueOverflow)
	{
		return false;
	}

	// 판단 1. 이벤트 수신자가 새 입자를 만들면 같은 큐에 후속 이벤트가 추가될 수 있다. 처음 처리할 인덱스부터 순회하되 틱당 허용량과 넘침 상태를 확인해 연쇄 발생을 제한한다.
	for (size_t iEvent = iFirstEvent; iEvent < m_PendingSourceEvents.size() && iEvent < MAX_SOURCE_EVENTS_PER_STEP;
		 ++iEvent)
	{
		const SOURCE_PARTICLE_EVENT Event = m_PendingSourceEvents[iEvent];

		for (const EFFECT_ELEMENT_DESC& Element : Get_StagedDocument().Elements)
		{
			if (!Element.bVisible ||
				!Is_ParticleSimulationElement(Element, Is_SourceVisualProgramElementAdmitted(Element)))
			{
				continue;
			}

			ELEMENT_STATE& State = m_States[Element.strElementId];

			for (const EFFECT_SOURCE_MODULE_DESC& Module : Element.SourceRecipe.Modules)
			{
				if (!SourceModule_Enabled(Module) || !SourceClass_Matches(Module, "particlemoduleeventreceiverspawn"))
				{
					continue;
				}

				const string_view EventName = SourceString(Module, "eventname");
				const string_view EventType = SourceString(Module, "eventgeneratortype");

				if (EventName != Event.strName || EventType != Event.strType ||
					(EventType != "epet_spawn" && EventType != "epet_death" && EventType != "epet_collision"))
				{
					continue;
				}

				const int32_t iCount = static_cast<int32_t>(
					std::lround(Evaluate_ModuleFloat(State, Module, "spawncount", Event.fEmitterTimeSeconds, 0.f)));

				if (iCount <= 0)
				{
					continue;
				}

				SOURCE_PARTICLE_EVENT Forced = Event;

				if (SourceBool(Module, "busepsyslocation", false))
				{
					Forced.vPosition = Get_Translation(RootWorld);
				}

				if (!SourceBool(Module, "binheritvelocity", false))
				{
					Forced.vVelocity = {};
				}
				else
				{
					Forced.vVelocity = Multiply3(
						Forced.vVelocity,
						CCoordinate_UE3::Convert_AxisScale(Evaluate_ModuleVector(
							State,
							Module,
							"inheritvelocityscale",
							Event.fEmitterTimeSeconds,
							float3_t(1.f, 1.f, 1.f))));
				}

				Spawn_Particles(Element, State, static_cast<uint32_t>(iCount), RootWorld, &Forced);

				if (m_bSourceEventQueueOverflow)
				{
					return false;
				}
			}
		}
	}

	return !m_bSourceEventQueueOverflow;
}

NS_END
