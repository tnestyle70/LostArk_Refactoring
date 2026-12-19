#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "WorldDestructionDocument.h"

NS_BEGIN(Client)

class CDeployPropRuntime;

/* Authoring trigger for one debris element. Collision triggers are preview
   input only; the Server encounter binding remains in WorldEvents.json. */
enum class DESTRUCTION_SIMULATION_TRIGGER_KIND
{
	IMMEDIATE,
	TIMELINE_TIME,
	COLLISION_IMPACT,
	END
};

// DestructionSimulationRuntime.cpp의 CDestructionSimulationRuntime::Advance_Timeline에서 지역 선언에 쓰는 형식이다.
struct DESTRUCTION_SIMULATION_TRIGGER final
{
	DESTRUCTION_SIMULATION_TRIGGER_KIND eKind = DESTRUCTION_SIMULATION_TRIGGER_KIND::IMMEDIATE;
	f32_t fTimeSeconds = 0.f;
	string receiverCollisionId;
};

/* One visible DeployProp participating in a tool-only physics test.
   suppressionAliasPlacementIds are stable, suppress-only source placements:
   they disappear with this emitter but never create duplicate debris bodies.
   Direction is world-space and unit length; the runtime converts direction *
   speed to PhysX linear velocity. gravityScale is an authoring multiplier
   implemented by the physics facade, not a Server gameplay value. */
// DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Load에서 지역 선언에 쓰고, MapTool_Helpers.cpp의 MapToolDetail::HasSharedEmitterAuthoring에서 매개변수로 받는다.
struct DESTRUCTION_SIMULATION_ELEMENT final
{
	string elementId;
	uint64_t sourceRuntimePlacementId = 0u;
	vector<uint64_t> suppressionAliasPlacementIds;
	float3_t vSpawnOffset{};
	float3_t vDirection = {0.f, 1.f, 0.f};
	f32_t fSpeedMetersPerSecond = 8.f;
	f32_t fGravityScale = 1.f;
	f32_t fLifetimeSeconds = 4.f;
	DESTRUCTION_SIMULATION_TRIGGER Trigger{};
};

/* A complete destruction test, analogous to one complete Effect.
   previewGround* creates an editor-only support box centred below this
   profile's DeployProp group. It never becomes Server collision data. */
// MapTool_Area.cpp의 CMapTool::Switch_EditorArea에서 지역 선언에 쓰고, DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Add_Profile에서 매개변수로 받는다.
struct DESTRUCTION_SIMULATION_PROFILE final
{
	string profileId;
	string groupId;
	f32_t fDurationSeconds = 5.f;
	bool_t isPreviewGroundEnabled = true;
	f32_t fPreviewGroundHeight = 0.f;
	float2_t vPreviewGroundHalfExtents = {20.f, 20.f};
	vector<DESTRUCTION_SIMULATION_ELEMENT> Elements;
};

/* Strict authoring-only document. It is intentionally outside the product
   destruction publisher gate: MapTool can tune debris before Server
   replication is admitted. */
class CDestructionSimulationDocument final
{
public:
	static constexpr uint32_t MAX_PROFILE_COUNT = 128u;
	static constexpr uint32_t MAX_ELEMENT_COUNT = 256u;
	static constexpr f32_t MAX_DURATION_SECONDS = 60.f;
	static constexpr f32_t MAX_SPEED_METERS_PER_SECOND = 250.f;
	static constexpr f32_t MAX_GRAVITY_SCALE = 10.f;
	static constexpr f32_t MAX_ABSOLUTE_OFFSET = 1000.f;
	static constexpr f32_t MAX_GROUND_HALF_EXTENT = 1000.f;

public:
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea (expectedAreaId에 descriptor.areaId 전달)
	bool_t Load(const std::filesystem::path& path, const string& expectedAreaId, string& outStatus);
	// 호출 위치 · DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Save_AuthoringPair
	bool_t Save(const std::filesystem::path& path, const string& areaId, string& outStatus) const;
	/* Commits WorldEvents and its debris simulation as one disk transaction.
	   Both documents are staged and cross-validated before either canonical
	   path changes. If the second commit fails, the first file is restored
	   byte-for-byte from its rollback sidecar. */
	// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Save_DestructionAuthoringPair
	static bool_t Save_AuthoringPair(
		const CWorldDestructionDocument& destructionDocument,
		const std::filesystem::path& destructionPath,
		const CDestructionSimulationDocument& simulationDocument,
		const std::filesystem::path& simulationPath,
		const string& areaId,
		const string& encounterId,
		string& outStatus);
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	void Reset_Empty();
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Handle_LevelTransition
	void Clear();

public:
	// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Create_DefaultDestructionSimulationProfile
	bool_t Add_Profile(const DESTRUCTION_SIMULATION_PROFILE& profile, string& outStatus);
	bool_t Update_Profile(const DESTRUCTION_SIMULATION_PROFILE& profile, string& outStatus);
	bool_t Remove_Profile(const string& profileId, string& outStatus);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionGroupEditor
	bool_t Remove_ProfilesForGroup(const string& groupId, string& outStatus);
	bool_t Add_Element(const string& profileId, const DESTRUCTION_SIMULATION_ELEMENT& element, string& outStatus);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationDetail
	bool_t Update_Element(const string& profileId, const DESTRUCTION_SIMULATION_ELEMENT& element, string& outStatus);
	bool_t Remove_Element(const string& profileId, const string& elementId, string& outStatus);

	/* Builds a useful first test directly from the selected destruction
	   group. Every group member becomes one element, directions fan out from
	   the group centre, and the preview ground is fitted to loaded bounds. */
	// 대표 호출 위치 · DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Synchronize_Group
	// staged의 값을 출력 참조 outProfile로 옮긴다.
	static bool_t Create_DefaultForGroup(
		const DESTRUCTION_GROUP& group,
		const CDeployPropRuntime& deployRuntime,
		DESTRUCTION_SIMULATION_PROFILE& outProfile,
		string& outStatus);
	/* Preserves tuned elements and suppress-only aliases, removes stale members,
	   and appends defaults only for members not projected by either source or
	   alias as one document transaction. */
	// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Modify_DestructionGroupMember
	bool_t Synchronize_Group(
		const DESTRUCTION_GROUP& group, const CDeployPropRuntime& deployRuntime, string& outStatus);
	/* Every complete profile must project each referenced group member exactly
	   once, either as an emitting source or as a suppress-only alias. */
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	bool_t Validate_GroupReferences(const CWorldDestructionDocument& destructionDocument, string& outStatus) const;

public:
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	// 현재 m_isReady 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Ready() const
	{
		return m_isReady;
	}
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Save_AllAuthoring
	// 현재 m_isDirty 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Dirty() const
	{
		return m_isDirty;
	}
	// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Save_DestructionAuthoringPair
	// m_isDirty를 false로 되돌린다.
	void Clear_Dirty();
	// 소유 객체의 m_Profiles에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Switch_EditorArea(MapTool_Area.cpp)
	const vector<DESTRUCTION_SIMULATION_PROFILE>& Get_Profiles() const
	{
		return m_Profiles;
	}
	// 대표 호출 위치 · DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Find_Element (반환값을 profile에 저장)
	const DESTRUCTION_SIMULATION_PROFILE* Find_Profile(const string& profileId) const;
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Load_WorldDestruction
	DESTRUCTION_SIMULATION_PROFILE* Find_Profile(const string& profileId);
	// 대표 호출 위치 · DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Add_Element
	const DESTRUCTION_SIMULATION_ELEMENT* Find_Element(const string& profileId, const string& elementId) const;

	// 대표 호출 위치 · DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Validate_Profile (value에 profile.profileId 전달)
	static bool_t Is_StableId(const string& value);
	// 호출 위치 · DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Save (kind에 element.Trigger.eKind 전달)
	static const char_t* TriggerKind_ToString(DESTRUCTION_SIMULATION_TRIGGER_KIND kind);
	// 호출 위치 · DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Load (outKind에 element.Trigger.eKind 전달)
	static bool_t Try_ParseTriggerKind(const string& value, DESTRUCTION_SIMULATION_TRIGGER_KIND& outKind);
	// 대표 호출 위치 · DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Add_Profile
	static bool_t Validate_Profile(const DESTRUCTION_SIMULATION_PROFILE& profile, string& outStatus);

private:
	// 대표 호출 위치 · DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Load
	bool_t Validate_Document(string& outStatus) const;

private:
	vector<DESTRUCTION_SIMULATION_PROFILE> m_Profiles;
	bool_t m_isReady = false;
	bool_t m_isDirty = false;
};

NS_END
