#include "DestructionSimulationController.h"
#include "Client_StdDefines.h"
#include "DeployPropRuntime.h"
#include "WorldDestructionDocument.h"

NS_BEGIN(Client)
// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Request_StageDestructionSimulation
// request의 내용을 m_StageRequest로 이동해 보관한다.
void CDestructionSimulationController::Request_StageProfile(
	const DESTRUCTION_SIMULATION_PROFILE& profile,
	const string& selectedGroupId,
	const CWorldDestructionDocument& destructionDocument,
	CDeployPropRuntime& deployRuntime,
	const uint32_t levelId)
{
	STAGE_REQUEST request;
	request.profile = profile;
	request.selectedGroupId = selectedGroupId;
	request.pDestructionDocument = &destructionDocument;
	request.pDeployRuntime = &deployRuntime;
	request.levelId = levelId;
	m_StageRequest = std::move(request);
}

// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation
// true 값을 m_requestPlay에 기록한다.
void CDestructionSimulationController::Request_Play()
{
	m_requestPlay = true;
}

// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationTimeline
// true 값을 m_requestPause에 기록한다.
void CDestructionSimulationController::Request_Pause()
{
	m_requestPause = true;
}

// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation
// true 값을 m_requestReset에 기록한다.
void CDestructionSimulationController::Request_Reset()
{
	m_requestReset = true;
}

// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationTimeline
// true 값을 m_requestSingleStep에 기록한다.
void CDestructionSimulationController::Request_SingleStep()
{
	m_requestSingleStep = true;
}

// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Request_StageDestructionSimulation
// sampleTimeSeconds(초)를 m_SeekRequest에 저장해 이 객체의 다음 처리에서도 사용한다.
void CDestructionSimulationController::Request_Seek(const f32_t sampleTimeSeconds)
{
	m_SeekRequest = sampleTimeSeconds;
}

// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Request_StageDestructionSimulation
// scope 값을 m_ScopeRequest에 기록한다.
void CDestructionSimulationController::Request_SetScope(
	const DESTRUCTION_SIMULATION_SCOPE scope, const string& selectedElementId)
{
	m_ScopeRequest = scope;
	m_ScopeElementId = selectedElementId;
}

// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationDetail
// receiverCollisionId를 m_CollisionRequest에 저장해 이 객체의 다음 처리에서도 사용한다.
void CDestructionSimulationController::Request_Collision(const string& receiverCollisionId)
{
	m_CollisionRequest = receiverCollisionId;
}

// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation
// 0.0 값을 m_fAccumulatorSeconds에 대응시켜 기록한다.
void CDestructionSimulationController::Update(const f32_t frameDeltaSeconds)
{
	Consume_Commands();

	if (DESTRUCTION_SIMULATION_PLAYBACK_STATE::PLAYING != m_Snapshot.eState)
	{
		/* Paused time never enters the accumulator. Existing sub-step residual is
		   preserved so resume continues from the same fixed-clock phase. */
		Refresh_Snapshot();
		return;
	}

	// 판단 1. frameDeltaSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(frameDeltaSeconds) || frameDeltaSeconds < 0.f)
	{
		m_Snapshot.status = "Destruction playback ignored invalid frame delta";
		Refresh_Snapshot();
		return;
	}

	m_fAccumulatorSeconds += static_cast<f64_t>((std::min)(frameDeltaSeconds, MAX_FRAME_DELTA_SECONDS));
	uint32_t steps = 0u;

	while (m_fAccumulatorSeconds + 0.000000001 >= static_cast<f64_t>(FIXED_DELTA_SECONDS) &&
		   steps < MAX_STEPS_PER_UPDATE && !m_Runtime.Is_Finished())
	{
		if (!Step_Once())
		{
			m_Snapshot.eState = DESTRUCTION_SIMULATION_PLAYBACK_STATE::PAUSED;
			break;
		}

		m_fAccumulatorSeconds -= static_cast<f64_t>(FIXED_DELTA_SECONDS);
		++steps;
	}

	if (m_fAccumulatorSeconds < 0.0)
	{
		m_fAccumulatorSeconds = 0.0;
	}

	if (steps == MAX_STEPS_PER_UPDATE && m_fAccumulatorSeconds >= static_cast<f64_t>(FIXED_DELTA_SECONDS))
	{
		m_fAccumulatorSeconds = std::fmod(m_fAccumulatorSeconds, static_cast<f64_t>(FIXED_DELTA_SECONDS));
		m_Snapshot.status = "Destruction playback dropped excess catch-up steps";
	}

	if (m_Runtime.Is_Finished())
	{
		string status;

		m_Runtime.Set_PhysicsPaused(true, status);
		m_Snapshot.eState = DESTRUCTION_SIMULATION_PLAYBACK_STATE::FINISHED;
		m_fAccumulatorSeconds = 0.0;
		m_Snapshot.status = "Destruction simulation finished";
	}

	Refresh_Snapshot();
}

// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_SampleActionWorkbenchDestruction
// 0.0 값을 m_fAccumulatorSeconds에 대응시켜 기록한다.
bool_t CDestructionSimulationController::Sample_ExternalTime(const f32_t sampleTimeSeconds, string& outStatus)
{
	Consume_Commands();

	// 판단 1. sampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_Runtime.Is_Staged() || !std::isfinite(sampleTimeSeconds) || sampleTimeSeconds < 0.f)
	{
		outStatus = "Destruction external clock is not staged: " + m_Snapshot.status;
		return false;
	}

	const auto toStep = [](const f32_t seconds)
	{
		return static_cast<uint32_t>(std::llround(static_cast<f64_t>(seconds) / FIXED_DELTA_SECONDS));
	};
	const uint32_t targetStep = toStep((std::min)(sampleTimeSeconds, m_Runtime.Get_DurationSeconds()));
	uint32_t currentStep = toStep(m_Runtime.Get_Frame().fSampleTimeSeconds);

	if (targetStep < currentStep)
	{
		if (!Reset_Internal())
		{
			outStatus = m_Snapshot.status;
			return false;
		}

		currentStep = 0u;
	}

	// Document duration is bounded to 60 seconds, including a seek from zero.
	for (; currentStep < targetStep && !m_Runtime.Is_Finished(); ++currentStep)
	{
		if (!Step_Once())
		{
			outStatus = m_Snapshot.status;
			return false;
		}
	}

	m_fAccumulatorSeconds = 0.0;
	m_Snapshot.eState = m_Runtime.Is_Finished() ? DESTRUCTION_SIMULATION_PLAYBACK_STATE::FINISHED
												: DESTRUCTION_SIMULATION_PLAYBACK_STATE::PAUSED;
	Refresh_Snapshot();
	outStatus = "Wall preview clock " + std::to_string(sampleTimeSeconds) + " s";
	m_Snapshot.status = outStatus;

	return true;
}

// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation
void CDestructionSimulationController::Post_Physics_Update()
{
	// 판단 1. 파괴 시뮬레이션이 준비된 경우에만 물리 단계가 끝난 결과를 런타임에 반영한다.
	if (!m_Runtime.Is_Staged())
	{
		return;
	}

	string status;

	if (!m_Runtime.Post_Physics_Update(status))
	{
		m_Snapshot.status = status;
	}

	Refresh_Snapshot();
}

// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
// m_ScopeElementId, m_CollisionRequest를 비우고 m_requestSingleStep 값을 false로 되돌린다.
void CDestructionSimulationController::Clear()
{
	m_Runtime.Clear();
	m_StageRequest.reset();
	m_SeekRequest.reset();
	m_ScopeRequest.reset();
	m_ScopeElementId.clear();
	m_CollisionRequest.clear();
	m_fAccumulatorSeconds = 0.0;
	m_requestPlay = false;
	m_requestPause = false;
	m_requestReset = false;
	m_requestSingleStep = false;
	m_Snapshot = {};
}

CDestructionSimulationRuntime& CDestructionSimulationController::Get_Runtime()
{
	return m_Runtime;
}

// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation
// 단계 이동·시간 탐색·범위·충돌 요청과 재생·일시정지 등 제어 명령 중 아직 처리할 것이 있는지 확인한다.
bool_t CDestructionSimulationController::Has_PendingCommand() const
{
	return m_StageRequest.has_value() || m_SeekRequest.has_value() || m_ScopeRequest.has_value() ||
		   !m_CollisionRequest.empty() || m_requestPlay || m_requestPause || m_requestReset || m_requestSingleStep;
}

// 대표 호출 위치 · CDestructionSimulationController::Update
// 0.0 값을 m_fAccumulatorSeconds에 대응시켜 기록한다.
void CDestructionSimulationController::Consume_Commands()
{
	if (m_StageRequest.has_value())
	{
		STAGE_REQUEST request = std::move(*m_StageRequest);

		m_StageRequest.reset();
		string status;

		if (nullptr == request.pDestructionDocument || nullptr == request.pDeployRuntime ||
			!m_Runtime.Stage_Profile(
				request.profile,
				request.selectedGroupId,
				*request.pDestructionDocument,
				*request.pDeployRuntime,
				request.levelId,
				status))
		{
			const string failureStatus = status.empty() ? "Destruction simulation stage request is stale" : status;

			/* Stage-dependent requests are one command transaction. A failed
			   replacement must not resume the previously staged profile or hide
			   the validation error behind a later Play/Scope status. */
			m_Runtime.Clear();
			m_ScopeRequest.reset();
			m_ScopeElementId.clear();
			m_SeekRequest.reset();
			m_CollisionRequest.clear();
			m_requestPlay = false;
			m_requestPause = false;
			m_requestReset = false;
			m_requestSingleStep = false;
			m_fAccumulatorSeconds = 0.0;
			m_Snapshot.status = failureStatus;
			m_Snapshot.eState = DESTRUCTION_SIMULATION_PLAYBACK_STATE::STOPPED;
			Refresh_Snapshot();
			return;
		}
		else
		{
			m_Runtime.Set_PhysicsPaused(true, status);
			m_fAccumulatorSeconds = 0.0;
			m_Snapshot.eState = DESTRUCTION_SIMULATION_PLAYBACK_STATE::PAUSED;
			m_Snapshot.status = status;
		}
	}

	if (m_ScopeRequest.has_value())
	{
		const DESTRUCTION_SIMULATION_SCOPE scope = *m_ScopeRequest;
		const bool_t resumeAfterScope = DESTRUCTION_SIMULATION_PLAYBACK_STATE::PLAYING == m_Snapshot.eState;

		m_ScopeRequest.reset();
		string status;

		if (m_Runtime.Set_Scope(scope, m_ScopeElementId, status))
		{
			m_Runtime.Set_PhysicsPaused(!resumeAfterScope, status);
			m_fAccumulatorSeconds = 0.0;
			m_Snapshot.eState = resumeAfterScope ? DESTRUCTION_SIMULATION_PLAYBACK_STATE::PLAYING
												 : DESTRUCTION_SIMULATION_PLAYBACK_STATE::PAUSED;
		}

		m_Snapshot.status = status;
		m_ScopeElementId.clear();
	}

	if (m_requestReset)
	{
		m_requestReset = false;
		Reset_Internal();
	}

	if (m_SeekRequest.has_value())
	{
		const f32_t sampleTime = *m_SeekRequest;

		m_SeekRequest.reset();
		Seek_Internal(sampleTime);
	}

	if (!m_CollisionRequest.empty())
	{
		string status;

		m_Runtime.Notify_Collision(m_CollisionRequest, status);
		m_Snapshot.status = status;
		m_CollisionRequest.clear();
	}

	if (m_requestPause)
	{
		m_requestPause = false;
		m_requestPlay = false;
		string status;

		if (m_Runtime.Set_PhysicsPaused(true, status))
		{
			m_Snapshot.eState = DESTRUCTION_SIMULATION_PLAYBACK_STATE::PAUSED;
		}

		m_Snapshot.status = status;
	}
	else if (m_requestPlay)
	{
		m_requestPlay = false;

		// 판단 1. DESTRUCTION_SIMULATION_PLAYBACK_STATE::FINISHED 상태에 들어온 경우의 동작은 Reset_Internal 호출로 처리한다.
		if (DESTRUCTION_SIMULATION_PLAYBACK_STATE::FINISHED == m_Snapshot.eState)
		{
			Reset_Internal();
		}

		string status;

		if (m_Runtime.Set_PhysicsPaused(false, status))
		{
			m_Snapshot.eState = DESTRUCTION_SIMULATION_PLAYBACK_STATE::PLAYING;
		}

		m_Snapshot.status = status;
	}

	if (m_requestSingleStep)
	{
		m_requestSingleStep = false;

		if (DESTRUCTION_SIMULATION_PLAYBACK_STATE::PAUSED != m_Snapshot.eState)
		{
			m_Snapshot.status = "Single step requires paused destruction playback";
		}
		else if (Step_Once())
		{
			m_Snapshot.status = "Advanced one 1/60 destruction physics step";

			if (m_Runtime.Is_Finished())
			{
				m_Snapshot.eState = DESTRUCTION_SIMULATION_PLAYBACK_STATE::FINISHED;
			}
		}
	}
}

// 대표 호출 위치 · CDestructionSimulationController::Seek_Internal
// DESTRUCTION_SIMULATION_PLAYBACK_STATE::PAUSED 값을 m_Snapshot.eState에 기록한다. 0.0 값을 m_fAccumulatorSeconds에 대응시켜 기록한다.
bool_t CDestructionSimulationController::Reset_Internal()
{
	string status;

	// 판단 1. CDestructionSimulationController::Sample_ExternalTime에서 이 반환값을 받으면 outStatus 값을 갱신한다.
	if (!m_Runtime.Reset(status) || !m_Runtime.Set_PhysicsPaused(true, status))
	{
		m_Snapshot.status = status;
		return false;
	}

	m_fAccumulatorSeconds = 0.0;
	m_Snapshot.eState = DESTRUCTION_SIMULATION_PLAYBACK_STATE::PAUSED;
	m_Snapshot.status = status;

	return true;
}

// 호출 위치 · CDestructionSimulationController::Consume_Commands
// 0.0 값을 m_fAccumulatorSeconds에 대응시켜 기록한다.
bool_t CDestructionSimulationController::Seek_Internal(const f32_t sampleTimeSeconds)
{
	// 판단 1. sampleTimeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_Runtime.Is_Staged() || !std::isfinite(sampleTimeSeconds))
	{
		m_Snapshot.status = "Destruction seek needs a finite staged time";
		return false;
	}

	const f32_t clamped = (std::clamp)(sampleTimeSeconds, 0.f, m_Runtime.Get_DurationSeconds());
	const uint32_t targetStep =
		static_cast<uint32_t>(std::llround(static_cast<f64_t>(clamped) / static_cast<f64_t>(FIXED_DELTA_SECONDS)));

	if (!Reset_Internal())
	{
		return false;
	}

	for (uint32_t step = 0u; step < targetStep && !m_Runtime.Is_Finished(); ++step)
	{
		if (!Step_Once())
		{
			return false;
		}
	}

	m_fAccumulatorSeconds = 0.0;
	m_Snapshot.eState = m_Runtime.Is_Finished() ? DESTRUCTION_SIMULATION_PLAYBACK_STATE::FINISHED
												: DESTRUCTION_SIMULATION_PLAYBACK_STATE::PAUSED;
	m_Snapshot.status = "Deterministically replayed destruction preview to " +
						std::to_string(m_Runtime.Get_Frame().fSampleTimeSeconds) + " s";

	return true;
}

// 대표 호출 위치 · CDestructionSimulationController::Update
// m_Runtime.Advance_Timeline에 FIXED_DELTA_SECONDS, status를 인자로 전달한다. m_Runtime에 Reset를 호출해 내부 상태를 초기화한다.
bool_t CDestructionSimulationController::Step_Once()
{
	// 판단 1. 입력에는 rollbackStatus를 사용한다.
	string status;

	if (!m_Runtime.Advance_Timeline(FIXED_DELTA_SECONDS, status) || !m_Runtime.Simulate_PhysicsSteps(1u, status) ||
		!m_Runtime.Post_Physics_Update(status))
	{
		const string failureStatus = status.empty() ? "Destruction simulation fixed step failed" : status;
		string rollbackStatus;
		const bool_t rolledBack = !m_Runtime.Is_Staged() || m_Runtime.Reset(rollbackStatus);

		m_Snapshot.status = failureStatus;

		if (!rolledBack)
		{
			m_Snapshot.status += "; rollback failed: " + rollbackStatus;
		}

		return false;
	}

	return true;
}

// 대표 호출 위치 · CDestructionSimulationController::Update
// frame.fSampleTimeSeconds 값을 m_Snapshot.fSampleTimeSeconds에 대응시켜 기록한다.
void CDestructionSimulationController::Refresh_Snapshot()
{
	const DESTRUCTION_SIMULATION_FRAME& frame = m_Runtime.Get_Frame();

	m_Snapshot.fSampleTimeSeconds = frame.fSampleTimeSeconds;
	m_Snapshot.fDurationSeconds = frame.fDurationSeconds;
	m_Snapshot.eScope = frame.eScope;
	m_Snapshot.selectedElementId = frame.selectedElementId;
	m_Snapshot.selectedFragmentId = frame.selectedFragmentId;

	if (m_Snapshot.status.empty())
	{
		m_Snapshot.status = m_Runtime.Get_Status();
	}
}
NS_END
