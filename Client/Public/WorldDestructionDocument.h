#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "WorldGameplayDocument.h"

NS_BEGIN(Client)

/* Which side of the destruction event blocks navigation.

   The published Valtan navgrid bakes every deploy footprint as walkable, so an
   intact wall has to ADD a blocker and a fractured wall removes it. An arena
   floor is the opposite: it is walkable until it collapses. One boolean cannot
   express both, so the polarity is stored per group. */
enum class DESTRUCTION_NAV_POLARITY
{
	BLOCK_WHILE_INTACT,
	BLOCK_WHILE_FRACTURED,
	END
};

/* What makes a mutation fire inside an authored boss pattern stage.
   STAGE_TIME uses iOffsetMs from the stage start; COLLISION_IMPACT waits for
   the Server to report the boss collider entering the receiver box. */
enum class DESTRUCTION_TRIGGER_KIND
{
	STAGE_ENTER,
	STAGE_TIME,
	STAGE_EXIT,
	COLLISION_IMPACT,
	/* A contact break answers geometry, not a schedule: the wall falls to
	   whichever animation actually reaches its receiver, so the binding names
	   a receiver instead of a pattern and stage. */
	COLLIDER_CONTACT,
	END
};

/* A set of deploy props that always break together, plus the navigation
   regions they own. memberPlacementIds are .deployplacements runtimePlacementId
   values, never vector indices or prototype tags. */
// MapTool_DestructionAuthoring.cpp의 CMapTool::Load_WorldDestruction에서 지역 선언에 쓰고, DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Synchronize_Group에서 매개변수로 받는다.
struct DESTRUCTION_GROUP final
{
	string groupId;
	vector<uint64_t> memberPlacementIds;
	vector<string> navigationRegionIds;
	DESTRUCTION_NAV_POLARITY eNavPolarity = DESTRUCTION_NAV_POLARITY::BLOCK_WHILE_INTACT;
	WORLD_DESTROYABLE_STATE eInitialState = WORLD_DESTROYABLE_STATE::INTACT;
};

/* One authored world change: drive a group to a target state after an optional
   presentation window. The Server owns the commit; iBreakingDurationMs is how
   long BREAKING is shown before collider and navigation flip together. */
// WorldDestructionDocument.cpp의 CWorldDestructionDocument::Load에서 지역 선언에 쓰고, CWorldDestructionDocument::Add_Mutation에서 매개변수로 받는다.
struct DESTRUCTION_MUTATION final
{
	string mutationId;
	string groupId;
	WORLD_DESTROYABLE_STATE eTargetState = WORLD_DESTROYABLE_STATE::FRACTURED;
	uint32_t iBreakingDurationMs = 0;
};

/* Where in the encounter a mutation is requested. patternId and stageId are
   stable IDs owned by Data/Encounters; this document never stores clip names,
   durations or damage. */
// WorldDestructionDocument.cpp의 CWorldDestructionDocument::Load에서 지역 선언에 쓰고, CWorldDestructionDocument::Add_Binding에서 매개변수로 받는다.
struct DESTRUCTION_BINDING final
{
	string bindingId;
	string mutationId;
	string patternId;
	string stageId;
	DESTRUCTION_TRIGGER_KIND eTriggerKind = DESTRUCTION_TRIGGER_KIND::STAGE_TIME;
	uint32_t iOffsetMs = 0;
	string receiverCollisionId;
	bool_t isEnabled = false;
};

/* Authoring document for Data/Encounters/<Boss>/<Boss>WorldEvents.json.

   It owns only stable-ID relationships: which walls break together, what the
   navigation polarity is, and which pattern stage requests the change. Deploy
   transforms stay in .deployplacements, navigation cells stay in .navblockers,
   and stage timing stays in the encounter profile. Nothing here is a runtime
   value; the Server decides when a wall actually breaks. */
class CWorldDestructionDocument final
{
public:
	static constexpr uint32_t MAX_GROUP_COUNT = 128u;
	static constexpr uint32_t MAX_MEMBER_COUNT = 256u;
	static constexpr uint32_t MAX_REGION_REF_COUNT = 64u;
	static constexpr uint32_t MAX_MUTATION_COUNT = 256u;
	static constexpr uint32_t MAX_BINDING_COUNT = 256u;
	static constexpr uint32_t MAX_DURATION_MS = 60000u;

public:
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea (path에 descriptor.worldEventsDocument 전달)
	bool_t Load(
		const std::filesystem::path& path,
		const string& expectedAreaId,
		const string& expectedEncounterId,
		string& outStatus);
	// 호출 위치 · DestructionSimulationDocument.cpp의 CDestructionSimulationDocument::Save_AuthoringPair
	bool_t Save(
		const std::filesystem::path& path, const string& areaId, const string& encounterId, string& outStatus) const;
	/* Prepares an empty but valid document so a first Save can create the file
	   for an Area that has no world events yet. */
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	void Reset_Empty();
	void Clear();

public:
	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionGroupEditor
	bool_t Add_Group(const string& groupId, string& outStatus);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionGroupEditor
	bool_t Remove_Group(const string& groupId, string& outStatus);
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Modify_DestructionGroupMember
	bool_t Add_Member(const string& groupId, uint64_t runtimePlacementId, string& outStatus);
	// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Modify_DestructionGroupMember
	bool_t Remove_Member(const string& groupId, uint64_t runtimePlacementId);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionGroupEditor
	bool_t Set_NavPolarity(const string& groupId, DESTRUCTION_NAV_POLARITY polarity);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionGroupEditor
	bool_t Set_InitialState(const string& groupId, WORLD_DESTROYABLE_STATE state);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionGroupEditor
	bool_t Add_NavigationRegion(const string& groupId, const string& regionId, string& outStatus);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionGroupEditor
	bool_t Remove_NavigationRegion(const string& groupId, const string& regionId);

	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionBindingEditor
	bool_t Add_Mutation(const DESTRUCTION_MUTATION& mutation, string& outStatus);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionBindingEditor
	bool_t Remove_Mutation(const string& mutationId, string& outStatus);
	// 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Apply_SimpleDestructionAuthoring
	bool_t Update_Mutation(const DESTRUCTION_MUTATION& mutation, string& outStatus);

	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionBindingEditor
	bool_t Add_Binding(const DESTRUCTION_BINDING& binding, string& outStatus);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionBindingEditor
	bool_t Remove_Binding(const string& bindingId);
	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionBindingEditor
	bool_t Update_Binding(const DESTRUCTION_BINDING& binding, string& outStatus);

public:
	// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Save_Navigation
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

	// 소유 객체의 m_Groups에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEffect_Tool::Render_ValtanEtherPickupSection(Effect_Tool_ValtanWorld.cpp)
	const vector<DESTRUCTION_GROUP>& Get_Groups() const
	{
		return m_Groups;
	}
	// 소유 객체의 m_Mutations에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Apply_SimpleDestructionAuthoring(MapTool_DestructionAuthoring.cpp)
	const vector<DESTRUCTION_MUTATION>& Get_Mutations() const
	{
		return m_Mutations;
	}
	// 소유 객체의 m_Bindings에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_ValtanArena::Debug_PrepareActionWorkbenchDestruction(Level_ValtanArena.cpp)
	const vector<DESTRUCTION_BINDING>& Get_Bindings() const
	{
		return m_Bindings;
	}
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Load_WorldDestruction
	const DESTRUCTION_GROUP* Find_Group(const string& groupId) const;
	// 대표 호출 위치 · WorldDestructionDocument.cpp의 CWorldDestructionDocument::Add_Binding
	const DESTRUCTION_MUTATION* Find_Mutation(const string& mutationId) const;
	// 대표 호출 위치 · WorldDestructionDocument.cpp의 CWorldDestructionDocument::Add_Binding
	const DESTRUCTION_BINDING* Find_Binding(const string& bindingId) const;
	/* A deploy placement belongs to at most one group; the panel uses this to
	   refuse a second membership instead of silently moving the wall. */
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Select_DestructionWall (반환값을 owner에 저장)
	const DESTRUCTION_GROUP* Find_GroupOfMember(uint64_t runtimePlacementId) const;

	// 대표 호출 위치 · WorldDestructionDocument.cpp의 CWorldDestructionDocument::Load (value에 group.groupId 전달)
	static bool_t Is_StableId(const string& value);
	// 대표 호출 위치 · WorldDestructionDocument.cpp의 CWorldDestructionDocument::Save (polarity에 group.eNavPolarity 전달)
	static const char_t* NavPolarity_ToString(DESTRUCTION_NAV_POLARITY polarity);
	// 호출 위치 · WorldDestructionDocument.cpp의 CWorldDestructionDocument::Load (outPolarity에 group.eNavPolarity 전달)
	static bool_t Try_ParseNavPolarity(const string& value, DESTRUCTION_NAV_POLARITY& outPolarity);
	// 대표 호출 위치 · WorldDestructionDocument.cpp의 CWorldDestructionDocument::Save (kind에 binding.eTriggerKind 전달)
	static const char_t* TriggerKind_ToString(DESTRUCTION_TRIGGER_KIND kind);
	// 호출 위치 · WorldDestructionDocument.cpp의 CWorldDestructionDocument::Load (outKind에 binding.eTriggerKind 전달)
	static bool_t Try_ParseTriggerKind(const string& value, DESTRUCTION_TRIGGER_KIND& outKind);

private:
	// 대표 호출 위치 · WorldDestructionDocument.cpp의 CWorldDestructionDocument::Add_Member (반환값을 group에 저장)
	DESTRUCTION_GROUP* Find_GroupInternal(const string& groupId);
	// 대표 호출 위치 · WorldDestructionDocument.cpp의 CWorldDestructionDocument::Load
	bool_t Validate_Graph(string& outStatus) const;

private:
	vector<DESTRUCTION_GROUP> m_Groups;
	vector<DESTRUCTION_MUTATION> m_Mutations;
	vector<DESTRUCTION_BINDING> m_Bindings;
	bool_t m_isReady = false;
	bool_t m_isDirty = false;
};

NS_END
