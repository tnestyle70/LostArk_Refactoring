#include "SpawnGroupDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include <cctype>

static constexpr const char_t* SCHEMA = "lostark.world-spawn-groups";
static constexpr uint32_t FORMAT_VERSION = 1;
static constexpr uint32_t MAX_DELAY_MS = 600000;

// 호출 위치 · CSpawnGroupDocument::Load
// 입력 숫자를 내림값과 비교해 소수 부분이 있는지 확인한다. 정수 조건을 통과한 값만 이후 처리에 사용한다.
static bool_t Is_Integer(const DATA_JSON_VALUE* value, const double minimum, const double maximum)
{
	return nullptr != value && value->Is_Number() && std::isfinite(value->Get_Number()) &&
		   std::floor(value->Get_Number()) == value->Get_Number() && value->Get_Number() >= minimum &&
		   value->Get_Number() <= maximum;
}

// 호출 위치 · CSpawnGroupDocument::Load
static bool_t Is_ExactObject(const DATA_JSON_VALUE& value, const initializer_list<const char_t*> keys)
{
	// 판단 1. keys의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
	if (!value.Is_Object() || value.Get_Object().size() != keys.size())
	{
		return false;
	}

	return std::all_of(
		keys.begin(),
		keys.end(),
		[&value](const char_t* key)
		{
			return nullptr != value.Find(key);
		});
}

// 호출 위치 · CSpawnGroupDocument::Load
// JSON 항목에서 숫자 값을 읽어 outPosition에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool_t Read_Position(const DATA_JSON_VALUE* value, float3_t& outPosition)
{
	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || 3u != value->Get_Array().size())
	{
		return false;
	}

	const auto& array = value->Get_Array();

	if (!array[0].Is_Number() || !array[1].Is_Number() || !array[2].Is_Number())
	{
		return false;
	}

	outPosition = float3_t(
		static_cast<f32_t>(array[0].Get_Number()),
		static_cast<f32_t>(array[1].Get_Number()),
		static_cast<f32_t>(array[2].Get_Number()));

	return std::isfinite(outPosition.x) && std::isfinite(outPosition.y) && std::isfinite(outPosition.z) &&
		   std::abs(outPosition.x) <= 100000.f && std::abs(outPosition.y) <= 100000.f &&
		   std::abs(outPosition.z) <= 100000.f;
}

// 호출 위치 · CSpawnGroupDocument::Save
// temporary에 준비한 파일을 destination 경로로 교체한다.
static bool_t CommitTemporaryFile(const std::filesystem::path& destination, const std::filesystem::path& temporary)
{
	error_code existsError;

	if (std::filesystem::exists(destination, existsError) &&
		ReplaceFileW(destination.c_str(), temporary.c_str(), nullptr, REPLACEFILE_WRITE_THROUGH, nullptr, nullptr))
	{
		return true;
	}

	return MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

NS_BEGIN(Client)
// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Load_SpawnGroups
// path 경로를 바이너리 스트림 input으로 열어 읽는다. root에서 "schema"에 대응하는 항목을 찾는다.
bool_t CSpawnGroupDocument::Load(const std::filesystem::path& path, const string& expectedAreaId, string& outStatus)
{
	error_code existsError;

	if (!std::filesystem::exists(path, existsError))
	{
		if (existsError)
		{
			outStatus = "Could not inspect spawn group document";
			return false;
		}

		Reset();
		outStatus = "No spawn group document; starting empty";
		return true;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		outStatus = "Could not open spawn group document: " + path.string();
		return false;
	}

	const string text((std::istreambuf_iterator<char_t>(input)), std::istreambuf_iterator<char_t>());
	DATA_JSON_VALUE root;
	string parseError;

	if (!CDataJson::Parse(text, root, parseError) ||
		!Is_ExactObject(root, {"schema", "formatVersion", "areaId", "revision", "anchors", "spawnGroups"}))
	{
		outStatus = "Spawn group JSON root is invalid: " + parseError;
		return false;
	}

	const auto* schema = root.Find("schema");
	const auto* version = root.Find("formatVersion");
	const auto* areaId = root.Find("areaId");
	const auto* revision = root.Find("revision");
	const auto* anchors = root.Find("anchors");
	const auto* groups = root.Find("spawnGroups");

	// 판단 1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == schema || !schema->Is_String() || schema->Get_String() != SCHEMA ||
		!Is_Integer(version, FORMAT_VERSION, FORMAT_VERSION) || nullptr == areaId || !areaId->Is_String() ||
		areaId->Get_String() != expectedAreaId || !Is_Integer(revision, 1, UINT32_MAX) || nullptr == anchors ||
		!anchors->Is_Array() || anchors->Get_Array().size() > MAX_ANCHOR_COUNT || nullptr == groups ||
		!groups->Is_Array() || groups->Get_Array().size() > MAX_GROUP_COUNT)
	{
		outStatus = "Spawn group JSON header is invalid or belongs to another area";
		return false;
	}

	vector<SPAWN_ANCHOR_RECORD> stagedAnchors;
	vector<SPAWN_GROUP_RECORD> stagedGroups;

	// 판단 2. anchors->Get_Array()에서 id에 대응하는 항목을 찾기 위해 value를 하나씩 대조한다.
	for (const DATA_JSON_VALUE& value : anchors->Get_Array())
	{
		if (!Is_ExactObject(value, {"anchorId", "position", "yawDegrees"}))
		{
			outStatus = "Spawn anchor has missing or unknown fields";
			return false;
		}

		const auto* id = value.Find("anchorId");
		const auto* yaw = value.Find("yawDegrees");
		SPAWN_ANCHOR_RECORD anchor;

		// 판단 2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 id의 JSON 형식을 먼저 확인한다.
		if (nullptr == id || !id->Is_String() || nullptr == yaw || !yaw->Is_Number() ||
			!Read_Position(value.Find("position"), anchor.position))
		{
			outStatus = "Spawn anchor field type is invalid";
			return false;
		}

		anchor.anchorId = id->Get_String();
		anchor.yawDegrees = static_cast<f32_t>(yaw->Get_Number());
		stagedAnchors.push_back(std::move(anchor));
	}

	// 판단 3. groups->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : groups->Get_Array())
	{
		if (!Is_ExactObject(
				value,
				{"spawnGroupId",
				 "requiredCompletedGroupId",
				 "maxAlive",
				 "repeatPolicy",
				 "repeatDelayMs",
				 "completionPolicy",
				 "waves"}))
		{
			outStatus = "Spawn group has missing or unknown fields";
			return false;
		}

		const auto* groupId = value.Find("spawnGroupId");
		const auto* prerequisite = value.Find("requiredCompletedGroupId");
		const auto* maxAlive = value.Find("maxAlive");
		const auto* repeat = value.Find("repeatPolicy");
		const auto* repeatDelay = value.Find("repeatDelayMs");
		const auto* completion = value.Find("completionPolicy");
		const auto* waves = value.Find("waves");
		const bool_t repeats = nullptr != repeat && repeat->Is_String() && repeat->Get_String() == "REPEAT";

		// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 groupId의 JSON 형식을 먼저 확인한다.
		if (nullptr == groupId || !groupId->Is_String() || nullptr == prerequisite ||
			(!prerequisite->Is_Null() && !prerequisite->Is_String()) || !Is_Integer(maxAlive, 1, 64) ||
			nullptr == repeat || !repeat->Is_String() || (repeat->Get_String() != "ONCE" && !repeats) ||
			!Is_Integer(repeatDelay, 0, MAX_DELAY_MS) || nullptr == completion || !completion->Is_String() ||
			completion->Get_String() != "ALL_WAVES_CLEARED" || nullptr == waves || !waves->Is_Array() ||
			waves->Get_Array().empty() || waves->Get_Array().size() > MAX_WAVE_COUNT)
		{
			outStatus = "Spawn group header is invalid";
			return false;
		}

		/* The delay belongs to REPEAT alone, so the two have to agree or the
		document means two things at once. */
		if (repeats != (0 != static_cast<uint32_t>(repeatDelay->Get_Number())))
		{
			outStatus = "Spawn group repeat delay contradicts its policy";
			return false;
		}

		SPAWN_GROUP_RECORD group;
		group.spawnGroupId = groupId->Get_String();
		group.requiredCompletedGroupId = prerequisite->Is_String() ? prerequisite->Get_String() : string{};
		group.maxAlive = static_cast<uint32_t>(maxAlive->Get_Number());
		group.repeats = repeats;
		group.repeatDelayMs = static_cast<uint32_t>(repeatDelay->Get_Number());

		// 판단 3-2. waves->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& waveValue : waves->Get_Array())
		{
			if (!Is_ExactObject(waveValue, {"waveId", "startDelayMs", "nextWavePolicy", "nextWaveDelayMs", "entries"}))
			{
				outStatus = "Spawn wave has missing or unknown fields";
				return false;
			}

			const auto* waveId = waveValue.Find("waveId");
			const auto* startDelay = waveValue.Find("startDelayMs");
			const auto* nextPolicy = waveValue.Find("nextWavePolicy");
			const auto* nextDelay = waveValue.Find("nextWaveDelayMs");
			const auto* entries = waveValue.Find("entries");
			const bool_t usesTimer =
				nullptr != nextPolicy && nextPolicy->Is_String() && nextPolicy->Get_String() == "TIMER";

			// 판단 3-2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 waveId의 JSON 형식을 먼저 확인한다.
			if (nullptr == waveId || !waveId->Is_String() || !Is_Integer(startDelay, 0, MAX_DELAY_MS) ||
				nullptr == nextPolicy || !nextPolicy->Is_String() ||
				(nextPolicy->Get_String() != "ALL_DEAD" && !usesTimer) || !Is_Integer(nextDelay, 0, MAX_DELAY_MS) ||
				nullptr == entries || !entries->Is_Array() || entries->Get_Array().empty() ||
				entries->Get_Array().size() > MAX_ENTRY_COUNT)
			{
				outStatus = "Spawn wave header is invalid";
				return false;
			}

			if (usesTimer != (0 != static_cast<uint32_t>(nextDelay->Get_Number())))
			{
				outStatus = "Spawn wave delay contradicts its policy";
				return false;
			}

			SPAWN_WAVE_RECORD wave;
			wave.waveId = waveId->Get_String();
			wave.startDelayMs = static_cast<uint32_t>(startDelay->Get_Number());
			wave.usesTimerNextWave = usesTimer;
			wave.nextWaveDelayMs = static_cast<uint32_t>(nextDelay->Get_Number());

			// 판단 3-2-2. wave.entries에 넣을 값은 entries->Get_Array()의 각 항목에서 가져온다.
			for (const DATA_JSON_VALUE& entryValue : entries->Get_Array())
			{
				if (!Is_ExactObject(
						entryValue,
						{"archetypeId", "count", "anchorId", "initialDelayMs", "spawnIntervalMs"}))
				{
					outStatus = "Spawn entry has missing or unknown fields";
					return false;
				}

				const auto* archetypeId = entryValue.Find("archetypeId");
				const auto* count = entryValue.Find("count");
				const auto* anchorId = entryValue.Find("anchorId");
				const auto* initialDelay = entryValue.Find("initialDelayMs");
				const auto* interval = entryValue.Find("spawnIntervalMs");

				// 판단 3-2-2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 archetypeId의 JSON 형식을 먼저 확인한다.
				if (nullptr == archetypeId || !archetypeId->Is_String() ||
					!Is_Integer(count, 1, MAX_TOTAL_SPAWN_COUNT) || nullptr == anchorId || !anchorId->Is_String() ||
					!Is_Integer(initialDelay, 0, MAX_DELAY_MS) || !Is_Integer(interval, 0, MAX_DELAY_MS))
				{
					outStatus = "Spawn entry field type is invalid";
					return false;
				}

				SPAWN_WAVE_ENTRY_RECORD entry;
				entry.archetypeId = archetypeId->Get_String();
				entry.count = static_cast<uint32_t>(count->Get_Number());
				entry.anchorId = anchorId->Get_String();
				entry.initialDelayMs = static_cast<uint32_t>(initialDelay->Get_Number());
				entry.spawnIntervalMs = static_cast<uint32_t>(interval->Get_Number());
				wave.entries.push_back(std::move(entry));
			}

			group.waves.push_back(std::move(wave));
		}

		stagedGroups.push_back(std::move(group));
	}

	CSpawnGroupDocument staged;
	staged.m_Anchors = std::move(stagedAnchors);
	staged.m_Groups = std::move(stagedGroups);
	staged.m_iRevision = static_cast<uint32_t>(revision->Get_Number());

	if (!staged.Validate(outStatus))
	{
		return false;
	}

	m_Anchors = std::move(staged.m_Anchors);
	m_Groups = std::move(staged.m_Groups);
	m_iRevision = staged.m_iRevision;
	outStatus = "Loaded spawn groups: " + std::to_string(m_Groups.size());

	return true;
}

// 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Save_SpawnGroups
// areaId가 비어 있는 경우 또는 Validate(outStatus) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t CSpawnGroupDocument::Save(const std::filesystem::path& path, const string& areaId, string& outStatus) const
{
	// 판단 1. 영역 ID와 문서 참조가 유효해야 그 영역 경로에 저장할 수 있다. 파일을 열기 전에 현재 정의 전체를 검증한다.
	if (areaId.empty() || !Validate(outStatus))
	{
		return false;
	}

	vector<SPAWN_ANCHOR_RECORD> anchors = m_Anchors;
	vector<SPAWN_GROUP_RECORD> groups = m_Groups;
	std::sort(
		anchors.begin(),
		anchors.end(),
		[](const auto& left, const auto& right)
		{
			return left.anchorId < right.anchorId;
		});
	std::sort(
		groups.begin(),
		groups.end(),
		[](const auto& left, const auto& right)
		{
			return left.spawnGroupId < right.spawnGroupId;
		});

	error_code directoryError;
	std::filesystem::create_directories(path.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create spawn group authoring directory";
		return false;
	}

	const std::filesystem::path temporary = path.wstring() + L".tmp";
	ofstream output(temporary, std::ios::binary | std::ios::trunc);

	if (!output)
	{
		outStatus = "Could not create spawn group temporary file";
		return false;
	}

	output << std::setprecision(9) << "{\n  \"schema\": \"" << SCHEMA << "\",\n"
		   << "  \"formatVersion\": " << FORMAT_VERSION << ",\n"
		   << "  \"areaId\": \"" << CDataJson::Escape(areaId) << "\",\n"
		   << "  \"revision\": " << m_iRevision << ",\n  \"anchors\": [";

	for (size_t index = 0; index < anchors.size(); ++index)
	{
		const auto& anchor = anchors[index];
		output << (0u == index ? "\n" : ",\n") << "    { \"anchorId\": \"" << CDataJson::Escape(anchor.anchorId)
			   << "\", \"position\": [" << anchor.position.x << ", " << anchor.position.y << ", " << anchor.position.z
			   << "], \"yawDegrees\": " << anchor.yawDegrees << " }";
	}

	output << (anchors.empty() ? "],\n" : "\n  ],\n") << "  \"spawnGroups\": [";

	for (size_t groupIndex = 0; groupIndex < groups.size(); ++groupIndex)
	{
		const auto& group = groups[groupIndex];
		output << (0u == groupIndex ? "\n" : ",\n") << "    {\n      \"spawnGroupId\": \""
			   << CDataJson::Escape(group.spawnGroupId) << "\",\n      \"requiredCompletedGroupId\": ";

		if (group.requiredCompletedGroupId.empty())
		{
			output << "null";
		}
		else
		{
			output << '"' << CDataJson::Escape(group.requiredCompletedGroupId) << '"';
		}

		output << ",\n      \"maxAlive\": " << group.maxAlive << ",\n      \"repeatPolicy\": \""
			   << (group.repeats ? "REPEAT" : "ONCE") << "\",\n      \"repeatDelayMs\": " << group.repeatDelayMs
			   << ",\n      \"completionPolicy\": \"ALL_WAVES_CLEARED\",\n"
			   << "      \"waves\": [";

		for (size_t waveIndex = 0; waveIndex < group.waves.size(); ++waveIndex)
		{
			const auto& wave = group.waves[waveIndex];
			output << (0u == waveIndex ? "\n" : ",\n") << "        {\n          \"waveId\": \""
				   << CDataJson::Escape(wave.waveId) << "\",\n          \"startDelayMs\": " << wave.startDelayMs
				   << ",\n          \"nextWavePolicy\": \"" << (wave.usesTimerNextWave ? "TIMER" : "ALL_DEAD")
				   << "\",\n          \"nextWaveDelayMs\": " << wave.nextWaveDelayMs << ",\n          \"entries\": [";

			for (size_t entryIndex = 0; entryIndex < wave.entries.size(); ++entryIndex)
			{
				const auto& entry = wave.entries[entryIndex];
				output << (0u == entryIndex ? "\n" : ",\n") << "            { \"archetypeId\": \""
					   << CDataJson::Escape(entry.archetypeId) << "\", \"count\": " << entry.count
					   << ", \"anchorId\": \"" << CDataJson::Escape(entry.anchorId)
					   << "\", \"initialDelayMs\": " << entry.initialDelayMs
					   << ", \"spawnIntervalMs\": " << entry.spawnIntervalMs << " }";
			}

			output << "\n          ]\n        }";
		}

		output << "\n      ]\n    }";
	}

	output << (groups.empty() ? "]\n" : "\n  ]\n") << "}\n";
	output.flush();

	const bool_t writeSucceeded = output.good();
	output.close();

	if (!writeSucceeded || !CommitTemporaryFile(path, temporary))
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		outStatus = "Failed to commit spawn group document atomically";
		return false;
	}

	outStatus = "Saved spawn groups: " + std::to_string(groups.size());

	return true;
}

// 대표 호출 위치 · CSpawnGroupDocument::Load
// m_Anchors, m_Groups에 보관한 항목을 비운다.
void CSpawnGroupDocument::Reset()
{
	m_Anchors.clear();
	m_Groups.clear();
	m_iRevision = 1;
}

// m_Anchors에서 anchorId 값이 anchorId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
SPAWN_ANCHOR_RECORD* CSpawnGroupDocument::Find_Anchor(const string& anchorId)
{
	const auto iter = std::find_if(
		m_Anchors.begin(),
		m_Anchors.end(),
		[&](const auto& value)
		{
			return value.anchorId == anchorId;
		});

	return m_Anchors.end() == iter ? nullptr : &*iter;
}

// m_Anchors에서 anchorId 값이 anchorId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const SPAWN_ANCHOR_RECORD* CSpawnGroupDocument::Find_Anchor(const string& anchorId) const
{
	const auto iter = std::find_if(
		m_Anchors.begin(),
		m_Anchors.end(),
		[&](const auto& value)
		{
			return value.anchorId == anchorId;
		});

	return m_Anchors.end() == iter ? nullptr : &*iter;
}

// m_Groups에서 spawnGroupId 값이 spawnGroupId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
SPAWN_GROUP_RECORD* CSpawnGroupDocument::Find_Group(const string& spawnGroupId)
{
	const auto iter = std::find_if(
		m_Groups.begin(),
		m_Groups.end(),
		[&](const auto& value)
		{
			return value.spawnGroupId == spawnGroupId;
		});

	return m_Groups.end() == iter ? nullptr : &*iter;
}

// m_Groups에서 spawnGroupId 값이 spawnGroupId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const SPAWN_GROUP_RECORD* CSpawnGroupDocument::Find_Group(const string& spawnGroupId) const
{
	const auto iter = std::find_if(
		m_Groups.begin(),
		m_Groups.end(),
		[&](const auto& value)
		{
			return value.spawnGroupId == spawnGroupId;
		});

	return m_Groups.end() == iter ? nullptr : &*iter;
}

// 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Try_PlaceSpawnAnchor
// anchor를 m_Anchors의 끝에 추가한다. anchor 항목을 m_Anchors 끝에 추가해 수집한 순서를 보존한다.
bool_t CSpawnGroupDocument::Add_Anchor(const SPAWN_ANCHOR_RECORD& anchor, string& outStatus)
{
	// 판단 1. anchor.position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (m_Anchors.size() >= MAX_ANCHOR_COUNT || nullptr != Find_Anchor(anchor.anchorId) ||
		!Is_ValidStableId(anchor.anchorId) || !std::isfinite(anchor.position.x) || !std::isfinite(anchor.position.y) ||
		!std::isfinite(anchor.position.z) || !std::isfinite(anchor.yawDegrees))
	{
		outStatus = "Spawn anchor is invalid, duplicate, or over limit";
		return false;
	}

	m_Anchors.push_back(anchor);
	Mark_Edited();
	outStatus = "Added spawn anchor: " + anchor.anchorId;

	return true;
}

// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Try_PlaceSpawnAnchor
// m_Anchors.end() 값이 iter와 같은 경우 false를 반환한다. m_Anchors에서 iter에 해당하는 항목을 제거한다.
bool_t CSpawnGroupDocument::Remove_Anchor(const string& anchorId, string& outStatus)
{
	for (const auto& group : m_Groups)
	{
		for (const auto& wave : group.waves)
		{
			for (const auto& entry : wave.entries)
			{
				// 판단 1. 웨이브 항목은 앵커의 저장 ID를 참조한다. 삭제 전에 어느 항목이 그 ID를 사용하는지 검사해 끊긴 배치 참조를 막는다.
				if (entry.anchorId == anchorId)
				{
					outStatus = "Spawn anchor is still referenced: " + anchorId;
					return false;
				}
			}
		}
	}

	const auto iter = std::remove_if(
		m_Anchors.begin(),
		m_Anchors.end(),
		[&](const auto& value)
		{
			return value.anchorId == anchorId;
		});

	if (m_Anchors.end() == iter)
	{
		return false;
	}

	m_Anchors.erase(iter, m_Anchors.end());
	Mark_Edited();
	outStatus = "Removed spawn anchor: " + anchorId;

	return true;
}

// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel
// group를 m_Groups의 끝에 추가한다.
bool_t CSpawnGroupDocument::Add_Group(const SPAWN_GROUP_RECORD& group, string& outStatus)
{
	// 판단 1. group 항목을 m_Groups 끝에 추가해 수집한 순서를 보존한다.
	if (m_Groups.size() >= MAX_GROUP_COUNT || nullptr != Find_Group(group.spawnGroupId) ||
		!Is_ValidStableId(group.spawnGroupId) || group.maxAlive < 1u || group.maxAlive > 64u ||
		(!group.requiredCompletedGroupId.empty() && nullptr == Find_Group(group.requiredCompletedGroupId)))
	{
		outStatus = "Spawn group is invalid, duplicate, or over limit";
		return false;
	}

	m_Groups.push_back(group);
	Mark_Edited();
	outStatus = "Added spawn group: " + group.spawnGroupId;

	return true;
}

// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel
// m_Groups.end() 값이 iter와 같은 경우 false를 반환한다. m_Groups에서 iter에 해당하는 항목을 제거한다.
bool_t CSpawnGroupDocument::Remove_Group(const string& spawnGroupId, string& outStatus)
{
	for (const auto& group : m_Groups)
	{
		// 판단 1. 다른 그룹이 이 그룹의 완료를 선행 조건으로 사용할 수 있다. 그룹을 제거하기 전에 의존하는 그룹을 찾는다.
		if (group.requiredCompletedGroupId == spawnGroupId)
		{
			outStatus = "Spawn group is still a prerequisite: " + spawnGroupId;
			return false;
		}
	}

	const auto iter = std::remove_if(
		m_Groups.begin(),
		m_Groups.end(),
		[&](const auto& value)
		{
			return value.spawnGroupId == spawnGroupId;
		});

	if (m_Groups.end() == iter)
	{
		return false;
	}

	m_Groups.erase(iter, m_Groups.end());
	Mark_Edited();
	outStatus = "Removed spawn group: " + spawnGroupId;

	return true;
}

vector<SPAWN_ANCHOR_RECORD>& CSpawnGroupDocument::Get_Anchors()
{
	return m_Anchors;
}

vector<SPAWN_GROUP_RECORD>& CSpawnGroupDocument::Get_Groups()
{
	return m_Groups;
}

void CSpawnGroupDocument::Mark_Edited()
{
	++m_iRevision;
}

// 대표 호출 위치 · CSpawnGroupDocument::Validate
// value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t CSpawnGroupDocument::Is_ValidStableId(const string& value)
{
	return !value.empty() && value.size() <= 128u &&
		   std::all_of(
			   value.begin(),
			   value.end(),
			   [](const unsigned char character)
			   {
				   return 0 != std::isalnum(character) || character == '_' || character == '-' || character == '.';
			   });
}

// 대표 호출 위치 · CSpawnGroupDocument::Load
// m_Anchors.size() 값이 MAX_ANCHOR_COUNT 초과인 경우 또는 m_Groups.size() 값이 MAX_GROUP_COUNT 초과인 경우 false를 반환한다.
bool_t CSpawnGroupDocument::Validate(string& outStatus) const
{
	if (m_Anchors.size() > MAX_ANCHOR_COUNT || m_Groups.size() > MAX_GROUP_COUNT)
	{
		outStatus = "Spawn group document exceeds its limits";
		return false;
	}

	unordered_set<string> anchorIds;

	for (const auto& anchor : m_Anchors)
	{
		// 판단 1. anchor.position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!Is_ValidStableId(anchor.anchorId) || !anchorIds.insert(anchor.anchorId).second ||
			!std::isfinite(anchor.position.x) || !std::isfinite(anchor.position.y) ||
			!std::isfinite(anchor.position.z) || !std::isfinite(anchor.yawDegrees))
		{
			outStatus = "Spawn anchor is invalid or duplicate: " + anchor.anchorId;
			return false;
		}
	}

	unordered_set<string> groupIds;

	for (const auto& group : m_Groups)
	{
		// 판단 2. groupIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Is_ValidStableId(group.spawnGroupId) || !groupIds.insert(group.spawnGroupId).second)
		{
			outStatus = "Spawn group ID is invalid or duplicate: " + group.spawnGroupId;
			return false;
		}
	}

	for (const auto& group : m_Groups)
	{
		if (group.maxAlive < 1u || group.maxAlive > 64u || group.waves.empty() || group.waves.size() > MAX_WAVE_COUNT ||
			(!group.requiredCompletedGroupId.empty() && 0u == groupIds.count(group.requiredCompletedGroupId)))
		{
			outStatus = "Spawn group references an invalid prerequisite or limit: " + group.spawnGroupId;
			return false;
		}

		unordered_set<string> waveIds;
		uint32_t totalCount = 0;

		for (const auto& wave : group.waves)
		{
			if (!Is_ValidStableId(wave.waveId) || !waveIds.insert(wave.waveId).second ||
				wave.startDelayMs > MAX_DELAY_MS || wave.entries.empty() || wave.entries.size() > MAX_ENTRY_COUNT)
			{
				outStatus = "Spawn wave is invalid or duplicate: " + wave.waveId;
				return false;
			}

			for (const auto& entry : wave.entries)
			{
				if (!Is_ValidStableId(entry.archetypeId) || 0u == anchorIds.count(entry.anchorId) ||
					0u == entry.count || entry.initialDelayMs > MAX_DELAY_MS || entry.spawnIntervalMs > MAX_DELAY_MS ||
					totalCount > MAX_TOTAL_SPAWN_COUNT - entry.count)
				{
					outStatus = "Spawn entry is invalid or references an unknown anchor";
					return false;
				}

				totalCount += entry.count;
			}
		}
	}

	for (const auto& group : m_Groups)
	{
		unordered_set<string> chain;
		const SPAWN_GROUP_RECORD* cursor = &group;

		while (nullptr != cursor && !cursor->requiredCompletedGroupId.empty())
		{
			if (!chain.insert(cursor->spawnGroupId).second)
			{
				outStatus = "Spawn group prerequisite cycle detected: " + group.spawnGroupId;
				return false;
			}

			cursor = Find_Group(cursor->requiredCompletedGroupId);
		}
	}

	outStatus = "Spawn group document is valid";

	return true;
}
NS_END
