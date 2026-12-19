#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// MapTool_WorldGameplay.cpp의 CMapTool::Try_PlaceSpawnAnchor에서 anchorId·position 필드에 값을 기록한다.
// MapTool_WorldGameplay.cpp의 CMapTool::Stage_SpawnAnchorBoxes에서 anchorId·position 값을 읽는다.
struct SPAWN_ANCHOR_RECORD
{
	string anchorId;
	float3_t position = {};
	f32_t yawDegrees = 0.f;
};

// MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel에서 anchorId·archetypeId 필드에 값을 기록한다.
struct SPAWN_WAVE_ENTRY_RECORD
{
	string archetypeId;
	uint32_t count = 1;
	string anchorId;
	uint32_t initialDelayMs = 0;
	uint32_t spawnIntervalMs = 250;
};

// MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel에서 startDelayMs·waveId 필드에 값을 기록한다.
// MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel에서 entries·waveId 값을 읽는다.
struct SPAWN_WAVE_RECORD
{
	string waveId;
	uint32_t startDelayMs = 0;
	/* false = ALL_DEAD, the wave ends when everything it spawned is dead.
	true = TIMER, it ends on nextWaveDelayMs from its own start so the next wave
	can open while this one is still standing. */
	bool_t usesTimerNextWave = false;
	uint32_t nextWaveDelayMs = 0;
	vector<SPAWN_WAVE_ENTRY_RECORD> entries;
};

// MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel에서 maxAlive·requiredCompletedGroupId 필드에 값을 기록한다.
// MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel에서 requiredCompletedGroupId·spawnGroupId 값을 읽는다.
struct SPAWN_GROUP_RECORD
{
	string spawnGroupId;
	string requiredCompletedGroupId;
	uint32_t maxAlive = 8;
	/* false = ONCE. true = REPEAT, the group restarts at its first wave once the
	field is clear and repeatDelayMs has passed. */
	bool_t repeats = false;
	uint32_t repeatDelayMs = 0;
	vector<SPAWN_WAVE_RECORD> waves;
};

class CSpawnGroupDocument final
{
public:
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea (expectedAreaId에 descriptor.areaId 전달)
	bool_t Load(const std::filesystem::path& path, const string& expectedAreaId, string& outStatus);
	// 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Save_SpawnGroups
	bool_t Save(const std::filesystem::path& path, const string& areaId, string& outStatus) const;
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Handle_LevelTransition
	void Reset();

	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel (반환값을 selectedAnchor에 저장)
	SPAWN_ANCHOR_RECORD* Find_Anchor(const string& anchorId);
	const SPAWN_ANCHOR_RECORD* Find_Anchor(const string& anchorId) const;
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Save_WorldGameplay (spawnGroupId에 event.targetId 전달)
	SPAWN_GROUP_RECORD* Find_Group(const string& spawnGroupId);
	const SPAWN_GROUP_RECORD* Find_Group(const string& spawnGroupId) const;
	// 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Try_PlaceSpawnAnchor
	bool_t Add_Anchor(const SPAWN_ANCHOR_RECORD& anchor, string& outStatus);
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Try_PlaceSpawnAnchor
	bool_t Remove_Anchor(const string& anchorId, string& outStatus);
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel
	bool_t Add_Group(const SPAWN_GROUP_RECORD& group, string& outStatus);
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel
	bool_t Remove_Group(const string& spawnGroupId, string& outStatus);

	// 소유 객체의 m_Anchors에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<SPAWN_ANCHOR_RECORD>& Get_Anchors() const
	{
		return m_Anchors;
	}
	// 소유 객체의 m_Anchors에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	vector<SPAWN_ANCHOR_RECORD>& Get_Anchors();
	// 소유 객체의 m_Groups에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<SPAWN_GROUP_RECORD>& Get_Groups() const
	{
		return m_Groups;
	}
	// 소유 객체의 m_Groups에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	vector<SPAWN_GROUP_RECORD>& Get_Groups();
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel
	// 이 객체에 저장된 m_iRevision 값을 반환한다.
	uint32_t Get_Revision() const
	{
		return m_iRevision;
	}
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel
	// 스폰 그룹 문서를 편집한 뒤 리비전을 1 올려 이전에 읽은 문서 상태와 구분한다.
	void Mark_Edited();

	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel
	static bool_t Is_ValidStableId(const string& value);
	static constexpr uint32_t MAX_ANCHOR_COUNT = 128;
	static constexpr uint32_t MAX_GROUP_COUNT = 32;
	static constexpr uint32_t MAX_WAVE_COUNT = 16;
	static constexpr uint32_t MAX_ENTRY_COUNT = 16;
	static constexpr uint32_t MAX_TOTAL_SPAWN_COUNT = 1000;

private:
	bool_t Validate(string& outStatus) const;

private:
	vector<SPAWN_ANCHOR_RECORD> m_Anchors;
	vector<SPAWN_GROUP_RECORD> m_Groups;
	uint32_t m_iRevision = 1;
};

NS_END
