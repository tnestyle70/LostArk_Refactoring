#pragma once

#include "Client_Defines.h"
#include "DestructionSimulationRuntime.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

class CDeployPropRuntime;
class CWorldDestructionDocument;

enum class DESTRUCTION_SIMULATION_PLAYBACK_STATE
{
	STOPPED,
	PLAYING,
	PAUSED,
	FINISHED,
	END
};

// MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation에서 지역 선언에 쓰는 형식이다.
struct DESTRUCTION_SIMULATION_CONTROLLER_SNAPSHOT final
{
	DESTRUCTION_SIMULATION_PLAYBACK_STATE eState = DESTRUCTION_SIMULATION_PLAYBACK_STATE::STOPPED;
	f32_t fSampleTimeSeconds = 0.f;
	f32_t fDurationSeconds = 0.f;
	DESTRUCTION_SIMULATION_SCOPE eScope = DESTRUCTION_SIMULATION_SCOPE::ALL_DEBRIS;
	string selectedElementId;
	string selectedFragmentId;
	string status = "Destruction simulation is not staged";
};

/* UI methods only latch commands. CMapTool::Update consumes them here, so
   ImGui rendering never creates actors or mutates the world directly. */
class CDestructionSimulationController final
{
private:
	// Request_StageProfile이 받은 파괴 시뮬레이션 명세·선택 그룹과 적용 대상을 보관한다. Consume_Commands가 보류 중인 요청을 처리한다.
	struct STAGE_REQUEST final
	{
		DESTRUCTION_SIMULATION_PROFILE profile;
		string selectedGroupId;
		const CWorldDestructionDocument* pDestructionDocument = nullptr;
		CDeployPropRuntime* pDeployRuntime = nullptr;
		uint32_t levelId = ETOUI(LEVEL::END);
	};

public:
	static constexpr f32_t FIXED_DELTA_SECONDS = 1.f / 60.f;
	static constexpr f32_t MAX_FRAME_DELTA_SECONDS = 0.25f;
	static constexpr uint32_t MAX_STEPS_PER_UPDATE = 16u;

public:
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_SampleActionWorkbenchDestruction (selectedGroupId에 m_PendingWorkbenchDestruction->groupId 전달)
	void Request_StageProfile(
		const DESTRUCTION_SIMULATION_PROFILE& profile,
		const string& selectedGroupId,
		const CWorldDestructionDocument& destructionDocument,
		CDeployPropRuntime& deployRuntime,
		uint32_t levelId);
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation
	void Request_Play();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationTimeline
	void Request_Pause();
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation
	void Request_Reset();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationTimeline
	void Request_SingleStep();
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Request_StageDestructionSimulation
	void Request_Seek(f32_t sampleTimeSeconds);
	/* selectedElementId is the wall ID for SOLO_SELECTED and the stable
	   fragment ID for SOLO_FRAGMENT. */
	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationDetail (selectedElementId에 selectedFragment->fragmentId 전달)
	void Request_SetScope(DESTRUCTION_SIMULATION_SCOPE scope, const string& selectedElementId = {});
	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationDetail
	void Request_Collision(const string& receiverCollisionId);

	// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation
	void Update(f32_t frameDeltaSeconds);
	/* External editor transport owns time; repeated samples do not step physics. */
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_SampleActionWorkbenchDestruction
	bool_t Sample_ExternalTime(f32_t sampleTimeSeconds, string& outStatus);
	// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation
	void Post_Physics_Update();
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	void Clear();

public:
	// 소유 객체의 m_Runtime에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const CDestructionSimulationRuntime& Get_Runtime() const
	{
		return m_Runtime;
	}
	// 소유 객체의 m_Runtime에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	CDestructionSimulationRuntime& Get_Runtime();
	// 소유 객체의 m_Snapshot에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Request_StageDestructionSimulation(MapTool_DestructionAuthoring.cpp)
	const DESTRUCTION_SIMULATION_CONTROLLER_SNAPSHOT& Get_Snapshot() const
	{
		return m_Snapshot;
	}
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation
	bool_t Has_PendingCommand() const;

private:
	void Consume_Commands();
	bool_t Reset_Internal();
	bool_t Seek_Internal(f32_t sampleTimeSeconds);
	bool_t Step_Once();
	void Refresh_Snapshot();

private:
	CDestructionSimulationRuntime m_Runtime;
	DESTRUCTION_SIMULATION_CONTROLLER_SNAPSHOT m_Snapshot;
	optional<STAGE_REQUEST> m_StageRequest;
	optional<f32_t> m_SeekRequest;
	optional<DESTRUCTION_SIMULATION_SCOPE> m_ScopeRequest;
	string m_ScopeElementId;
	string m_CollisionRequest;
	f64_t m_fAccumulatorSeconds = 0.0;
	bool_t m_requestPlay = false;
	bool_t m_requestPause = false;
	bool_t m_requestReset = false;
	bool_t m_requestSingleStep = false;
};

NS_END
