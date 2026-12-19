#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Network/PacketType.h"

NS_BEGIN(Client)

enum class WORLD_PLACEMENT_KIND
{
	PLAYER_SPAWN,
	NPC,
	BOSS,
	TRIGGER_BOX,
	COLLISION_BOX,
	DESTROYABLE,
	END
};

enum class WORLD_TRIGGER_EVENT_KIND
{
	MOVE_PLAYER,
	CHANGE_LEVEL,
	ACTIVATE_SPAWN_GROUP,
	ACTIVATE_ENCOUNTER,
	/* Starts one authored world sequence instance by its stable ID. The
	   sequence itself owns what moves; the trigger only owns when. */
	PLAY_SEQUENCE,
	SET_CONDITION,
	SET_DESTROYABLE_STATE,
	/* Claims the card maze telescope for the interacting player. Only an
	   interact-gated Kouku box may carry it; the Server deals the suits. */
	CLAIM_CARD_MAZE_TELESCOPE,
	END
};

enum class WORLD_DESTROYABLE_STATE
{
	INTACT,
	FRACTURED,
	DESPAWNED,
	END
};

enum class WORLD_NPC_BEHAVIOR_MODE
{
	STATIONARY,
	PATROL,
	WANDER,
	END
};

enum class WORLD_NPC_ROUTE_MODE
{
	LOOP,
	PING_PONG,
	ONCE,
	END
};

enum class WORLD_NPC_ACTION_SELECTION
{
	SEQUENCE,
	WEIGHTED,
	END
};

// WorldGameplayDocument.cpp의 CWorldGameplayDocument::Save에서 지역 선언에 쓰고, MapTool_WorldGameplay.cpp의 CMapTool::Try_PickWorldNpcWaypoint에서 매개변수로 받는다.
struct WORLD_NPC_WAYPOINT
{
	string waypointId;
	float3_t position = {};
	uint32_t waitMs = 0;
	optional<f32_t> lookYawDegrees;
};

// WorldGameplayDocument.cpp의 CWorldGameplayDocument::Save에서 지역 선언에 쓰고, MapTool_WorldGameplay.cpp의 CMapTool::Stage_WorldNpcPreviews에서 매개변수로 받는다.
struct WORLD_NPC_ACTION
{
	string actionId;
	string clipName;
	bool_t loop = false;
	uint32_t durationMs = 0;
	uint32_t waitAfterMs = 0;
	uint32_t weight = 1;
	f32_t playbackRate = 1.f;
	f32_t blendSeconds = 0.15f;
};

// WorldGameplayDocument.cpp의 CWorldGameplayDocument::Save에서 지역 선언에 쓰고, CWorldGameplayDocument::Is_ValidNpcBehavior에서 매개변수로 받는다.
struct WORLD_NPC_BEHAVIOR
{
	WORLD_NPC_BEHAVIOR_MODE eMode = WORLD_NPC_BEHAVIOR_MODE::STATIONARY;
	WORLD_NPC_ROUTE_MODE eRouteMode = WORLD_NPC_ROUTE_MODE::LOOP;
	WORLD_NPC_ACTION_SELECTION eActionSelection = WORLD_NPC_ACTION_SELECTION::SEQUENCE;
	string walkClip;
	f32_t moveSpeed = 1.5f;
	f32_t wanderRadius = 0.f;
	uint32_t randomSeed = 1;
	uint32_t startDelayMs = 0;
	uint32_t idleMinMs = 1000;
	uint32_t idleMaxMs = 3000;
	string lookTargetPlacementId;
	vector<WORLD_NPC_WAYPOINT> waypoints;
	vector<WORLD_NPC_ACTION> actions;
};

// WorldGameplayDocument.cpp의 CWorldGameplayDocument::Load에서 지역 선언에 쓰고, CWorldGameplayDocument::Is_Valid에서 매개변수로 받는다.
struct WORLD_TRIGGER_EVENT
{
	// WorldGameplayDocument.cpp의 CWorldGameplayDocument::Load에서 지역 선언에 쓰고, CWorldGameplayDocument::Is_Valid에서 매개변수로 받는다.
	struct TRACK_MOVE_SAMPLE
	{
		uint32_t timeMs = 0u;
		float3_t position = {};
	};

	WORLD_TRIGGER_EVENT_KIND eKind = WORLD_TRIGGER_EVENT_KIND::MOVE_PLAYER;
	float3_t targetPosition = {};
	f32_t durationSeconds = 0.8f;
	f32_t arcHeight = 0.f;
	// Optional mode committed by the Server when this move reaches its destination.
	string koukuHudMode;
	/* Optional original TrackMove.  This is authoring data; the publisher
	serializes it into the Server bootstrap, which alone advances the player. */
	string trackMoveStyle;
	f32_t trackMoveFacingYawDegrees = 0.f;
	vector<TRACK_MOVE_SAMPLE> trackMoveSamples;
	LostArk::Shared::WORLD_ID eTargetWorldId = LostArk::Shared::WORLD_ID::END;
	string targetId;
	bool_t conditionValue = false;
	WORLD_DESTROYABLE_STATE eDestroyableState = WORLD_DESTROYABLE_STATE::FRACTURED;
};

// WorldGameplayDocument.cpp의 CWorldGameplayDocument::Add에서 지역 선언에 쓰고, CWorldGameplayDocument::Is_Valid에서 매개변수로 받는다.
struct WORLD_GAMEPLAY_PLACEMENT
{
	string placementId;
	WORLD_PLACEMENT_KIND eKind = WORLD_PLACEMENT_KIND::END;
	string archetypeId;
	string encounterId;
	string npcIdleClip;
	optional<WORLD_NPC_BEHAVIOR> npcBehavior;
	float3_t position = {};
	f32_t yawDegrees = {};
	bool_t isEnabled = true;
	float3_t halfExtents = float3_t(1.f, 1.f, 1.f);
	bool_t isTriggerOnce = true;
	/* Optional on a trigger box. A gated box offers a prompt on entry
	   and runs its action only once the Server accepts the interact
	   request, so a document written before this field reads as false. */
	bool_t requiresInteract = false;
	/* Optional on a gated trigger box: which retail MasterKey action the prompt shows
	("godown", "climb", "tightrope", "jump", "check", "move", "lever"). Empty means the prompt reads the
	box's own movePlayer height the way it did before this field existed -- a box whose
	action is not a move, or whose move does not describe what the player is doing, names
	it here instead. */
	string strInteractAction;
	vector<WORLD_TRIGGER_EVENT> triggerEvents;
	uint64_t deployRuntimePlacementId = 0;
	WORLD_DESTROYABLE_STATE eInitialState = WORLD_DESTROYABLE_STATE::INTACT;
};

class CWorldGameplayDocument final
{
public:
	bool_t Load(const std::filesystem::path& path, const string& expectedAreaId, string& outStatus);
	// 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Save_WorldGameplay
	bool_t Save(const std::filesystem::path& path, const string& areaId, string& outStatus) const;

	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Place_WorldNpcBatch
	bool_t Add(const WORLD_GAMEPLAY_PLACEMENT& placement, string& outStatus);
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
	bool_t Remove(const string& placementId);
	WORLD_GAMEPLAY_PLACEMENT* Find(const string& placementId);
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Validate_DestructionExternalReferences (placementId에 binding.receiverCollisionId 전달)
	const WORLD_GAMEPLAY_PLACEMENT* Find(const string& placementId) const;

	// 소유 객체의 m_Placements에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CInteractKeyPromptView::Initialize(InteractKeyPromptView.cpp)
	const vector<WORLD_GAMEPLAY_PLACEMENT>& Get_Placements() const
	{
		return m_Placements;
	}

	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Place_WorldNpcBatch
	// 이 객체에 저장된 m_iRevision 값을 반환한다.
	uint32_t Get_Revision() const
	{
		return m_iRevision;
	}
	// 대표 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Add
	// 월드 게임플레이 문서의 편집 리비전을 1 올려 변경 전 상태와 구분한다.
	void Mark_Edited();

	// 대표 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Add
	static bool_t Is_Valid(const WORLD_GAMEPLAY_PLACEMENT& placement);
	// 대표 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Save (kind에 record.eKind 전달)
	static const char_t* Kind_ToString(WORLD_PLACEMENT_KIND kind);
	// 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Load (outKind에 record.eKind 전달)
	static bool_t Try_ParseKind(const string& value, WORLD_PLACEMENT_KIND& outKind);
	// 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Save (kind에 event.eKind 전달)
	static const char_t* TriggerEventKind_ToString(WORLD_TRIGGER_EVENT_KIND kind);
	// 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Load (outKind에 event.eKind 전달)
	static bool_t Try_ParseTriggerEventKind(const string& value, WORLD_TRIGGER_EVENT_KIND& outKind);
	// 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Save (worldId에 event.eTargetWorldId 전달)
	static const char_t* WorldId_ToString(LostArk::Shared::WORLD_ID worldId);
	// 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Load (outWorldId에 event.eTargetWorldId 전달)
	static bool_t Try_ParseWorldId(const string& value, LostArk::Shared::WORLD_ID& outWorldId);
	// 대표 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Save (state에 event.eDestroyableState 전달)
	static const char_t* DestroyableState_ToString(WORLD_DESTROYABLE_STATE state);
	// 대표 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Load (outState에 event.eDestroyableState 전달)
	static bool_t Try_ParseDestroyableState(const string& value, WORLD_DESTROYABLE_STATE& outState);
	// 대표 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Save (mode에 behavior.eMode 전달)
	static const char_t* NpcBehaviorMode_ToString(WORLD_NPC_BEHAVIOR_MODE mode);
	// 호출 위치 · WorldGameplayDocument.cpp의 Read_NpcBehavior (outMode에 behavior.eMode 전달)
	static bool_t Try_ParseNpcBehaviorMode(const string& value, WORLD_NPC_BEHAVIOR_MODE& outMode);
	// 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Save (mode에 behavior.eRouteMode 전달)
	static const char_t* NpcRouteMode_ToString(WORLD_NPC_ROUTE_MODE mode);
	// 호출 위치 · WorldGameplayDocument.cpp의 Read_NpcBehavior (outMode에 behavior.eRouteMode 전달)
	static bool_t Try_ParseNpcRouteMode(const string& value, WORLD_NPC_ROUTE_MODE& outMode);
	// 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Save (selection에 behavior.eActionSelection 전달)
	static const char_t* NpcActionSelection_ToString(WORLD_NPC_ACTION_SELECTION selection);
	// 호출 위치 · WorldGameplayDocument.cpp의 Read_NpcBehavior (outSelection에 behavior.eActionSelection 전달)
	static bool_t Try_ParseNpcActionSelection(const string& value, WORLD_NPC_ACTION_SELECTION& outSelection);
	// 대표 호출 위치 · WorldGameplayDocument.cpp의 CWorldGameplayDocument::Is_Valid
	static bool_t Is_ValidNpcBehavior(const WORLD_NPC_BEHAVIOR& behavior);
	static constexpr uint32_t MAX_PLACEMENT_COUNT = 4096;

private:
	vector<WORLD_GAMEPLAY_PLACEMENT> m_Placements;
	uint32_t m_iRevision = 1;
};

NS_END
