#pragma once

#include "Client_Defines.h"
#include "DestructionSimulationDocument.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

class CDeployPropRuntime;
class CWorldDestructionDocument;

enum class DESTRUCTION_SIMULATION_SCOPE
{
	ALL_DEBRIS,
	SOLO_SELECTED,
	SOLO_FRAGMENT,
	END
};

enum class DESTRUCTION_SIMULATION_ELEMENT_STATE
{
	WAITING,
	ACTIVE,
	EXPIRED,
	FILTERED,
	END
};

/* Shared admission recipe for the project-authored Valtan stone proxies.
   MapTool admits these Resources-relative CModel assets under the stable
   prototype tags, then the preview runtime clones only those prototypes.
   sourceParticleAssetId remains documented separately because these meshes
   are a project-authored stand-in, not the recovered source particle. */
// DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Stage_Profile에서 assetId·prototypeTag 값을 읽는다.
struct DESTRUCTION_SIMULATION_DEBRIS_MODEL_SPEC final
{
	wstring prototypeTag;
	string assetId;
	f32_t fUniformScale = 1.f;
	/* Empty keeps the generic fallback lane. A non-empty value binds this
	   model to the exact Deploy asset whose fractured geometry was partitioned
	   offline into PROJECT_AUTHORED rigid macro shards. */
	string sourceDeployAssetId;
	/* Derived pivot relative to the source Deploy root after the standard
	   WModel 0.01 import scale, before placement uniform scale/rotation. */
	float3_t vSourceLocalPivotMeters{};
};

// DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Rebuild_Frame에서 eState·elementId 필드에 값을 기록한다.
// MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationOutliner에서 Fragments·elementId 값을 읽는다.
struct DESTRUCTION_SIMULATION_ELEMENT_FRAME final
{
	// DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Rebuild_Frame에서 eState·fNormalizedLife 필드에 값을 기록한다.
	// MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationDetail에서 fragmentId 값을 읽는다.
	struct FRAGMENT_FRAME final
	{
		string fragmentId;
		string modelAssetId;
		uint32_t pieceIndex = 0u;
		DESTRUCTION_SIMULATION_ELEMENT_STATE eState = DESTRUCTION_SIMULATION_ELEMENT_STATE::WAITING;
		float3_t vWorldPosition{};
		float4_t vWorldRotationQuaternion = {0.f, 0.f, 0.f, 1.f};
		float3_t vLinearVelocity{};
		f32_t fNormalizedLife = 0.f;
	};

	string elementId;
	uint64_t sourceRuntimePlacementId = 0u;
	DESTRUCTION_SIMULATION_ELEMENT_STATE eState = DESTRUCTION_SIMULATION_ELEMENT_STATE::WAITING;
	float3_t vWorldPosition{};
	float4_t vWorldRotationQuaternion = {0.f, 0.f, 0.f, 1.f};
	float3_t vLinearVelocity{};
	f32_t fNormalizedLife = 0.f;
	vector<FRAGMENT_FRAME> Fragments;
};

using DESTRUCTION_SIMULATION_FRAGMENT_FRAME = DESTRUCTION_SIMULATION_ELEMENT_FRAME::FRAGMENT_FRAME;

// DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Rebuild_Frame에서 eScope·fDurationSeconds 필드에 값을 기록한다.
struct DESTRUCTION_SIMULATION_FRAME final
{
	string profileId;
	string groupId;
	f32_t fSampleTimeSeconds = 0.f;
	f32_t fDurationSeconds = 0.f;
	DESTRUCTION_SIMULATION_SCOPE eScope = DESTRUCTION_SIMULATION_SCOPE::ALL_DEBRIS;
	string selectedElementId;
	string selectedFragmentId;
	vector<DESTRUCTION_SIMULATION_ELEMENT_FRAME> Elements;
};

/* Owns the preview-only PhysX actors but never owns or reloads a model.
   Visible meshes remain the CDeployPropRuntime objects. MapTool applies this
   frame's poses through the DeployProp preview seam after PostPhysics. */
class CDestructionSimulationRuntime final
{
private:
	class CPhysicsAdapter;
	struct ELEMENT_RUNTIME;

public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CDestructionSimulationRuntime& operator=(const CDestructionSimulationRuntime&) = delete;
	CDestructionSimulationRuntime();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CDestructionSimulationRuntime(const CDestructionSimulationRuntime&) = delete;
	~CDestructionSimulationRuntime();

public:
	static const vector<DESTRUCTION_SIMULATION_DEBRIS_MODEL_SPEC>& Get_ProjectAuthoredDebrisModelSpecs();

	// 호출 위치 · DestructionSimulationController.cpp의 CDestructionSimulationController::Consume_Commands
	bool_t Stage_Profile(
		const DESTRUCTION_SIMULATION_PROFILE& profile,
		const string& selectedGroupId,
		const CWorldDestructionDocument& destructionDocument,
		CDeployPropRuntime& deployRuntime,
		uint32_t levelId,
		string& outStatus);
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Stage_Profile
	void Clear();
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Set_Scope
	bool_t Reset(string& outStatus);
	/* selectedElementId carries an element ID for SOLO_SELECTED and an exact
	   `<element>.fragment.NN` ID for SOLO_FRAGMENT. ALL_DEBRIS ignores it. */
	// 호출 위치 · DestructionSimulationController.cpp의 CDestructionSimulationController::Consume_Commands
	bool_t Set_Scope(DESTRUCTION_SIMULATION_SCOPE scope, const string& selectedElementId, string& outStatus);
	// 호출 위치 · DestructionSimulationController.cpp의 CDestructionSimulationController::Step_Once
	bool_t Advance_Timeline(f32_t fixedDeltaSeconds, string& outStatus);
	// 대표 호출 위치 · DestructionSimulationController.cpp의 CDestructionSimulationController::Step_Once
	bool_t Post_Physics_Update(string& outStatus);
	// 호출 위치 · DestructionSimulationController.cpp의 CDestructionSimulationController::Consume_Commands
	bool_t Notify_Collision(string_view receiverCollisionId, string& outStatus);
	// 호출 위치 · DestructionSimulationController.cpp의 CDestructionSimulationController::Step_Once
	bool_t Simulate_PhysicsSteps(uint32_t stepCount, string& outStatus);
	// 대표 호출 위치 · DestructionSimulationController.cpp의 CDestructionSimulationController::Update
	bool_t Set_PhysicsPaused(bool_t isPaused, string& outStatus);
	static constexpr uint32_t PROJECT_AUTHORED_DEBRIS_PIECES_PER_ELEMENT = 12u;
	static constexpr const char_t* PROJECT_AUTHORED_SOURCE_PARTICLE_ID = "FX_ITR_02315.Par_G_Fracture_Dust_02_01";

public:
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Update_DestructionSimulation
	// 현재 m_isStaged 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Staged() const
	{
		return m_isStaged;
	}
	// 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Advance_Timeline
	bool_t Is_Finished() const;
	// 대표 호출 위치 · DestructionSimulationController.cpp의 CDestructionSimulationController::Seek_Internal
	// 이 객체에 저장된 m_Profile.fDurationSeconds(초) 값을 반환한다.
	f32_t Get_DurationSeconds() const
	{
		return m_Profile.fDurationSeconds;
	}
	// 소유 객체의 m_Frame에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDestructionSimulationController::Refresh_Snapshot(DestructionSimulationController.cpp)
	const DESTRUCTION_SIMULATION_FRAME& Get_Frame() const
	{
		return m_Frame;
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDestructionSimulationController::Refresh_Snapshot(DestructionSimulationController.cpp)
	const string& Get_Status() const
	{
		return m_Status;
	}

private:
	// 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Stage_Profile
	bool_t Validate_Stage(
		const DESTRUCTION_SIMULATION_PROFILE& profile,
		const string& selectedGroupId,
		const CWorldDestructionDocument& destructionDocument,
		const CDeployPropRuntime& deployRuntime,
		string& outStatus) const;
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Advance_Timeline
	bool_t Activate_Element(ELEMENT_RUNTIME& runtime, string& outStatus);
	// 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Advance_Timeline
	void Expire_Element(ELEMENT_RUNTIME& runtime);
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Destroy_Actors
	bool_t Restore_SuppressionAliases(ELEMENT_RUNTIME& runtime, string* outStatus = nullptr);
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Clear
	bool_t Destroy_Actors(string* outStatus = nullptr);
	// 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Clear
	void Release_DebrisPreviews();
	// 대표 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Reset
	void Rebuild_Frame();
	// 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Reset
	bool_t Is_ElementInScope(const string& elementId) const;
	// 호출 위치 · DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Reset
	bool_t Is_FragmentInScope(const string& fragmentId) const;

private:
	unique_ptr<CPhysicsAdapter> m_pPhysics;
	DESTRUCTION_SIMULATION_PROFILE m_Profile;
	vector<ELEMENT_RUNTIME> m_Elements;
	DESTRUCTION_SIMULATION_FRAME m_Frame;
	CDeployPropRuntime* m_pDeployRuntime = nullptr;
	uint32_t m_iLevelId = ETOUI(LEVEL::END);
	f32_t m_fSampleTimeSeconds = 0.f;
	DESTRUCTION_SIMULATION_SCOPE m_eScope = DESTRUCTION_SIMULATION_SCOPE::ALL_DEBRIS;
	string m_SelectedElementId;
	string m_SelectedFragmentId;
	string m_Status = "Destruction simulation is not staged";
	bool_t m_isStaged = false;
	bool_t m_isPhysicsPaused = true;

};

NS_END
