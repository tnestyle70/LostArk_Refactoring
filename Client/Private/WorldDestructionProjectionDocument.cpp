#include "WorldDestructionProjectionDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include <cctype>
#include <charconv>

static constexpr const char_t* SCHEMA = "lostark.world-destruction-client-projection";
static constexpr uint32_t FORMAT_VERSION = 3u;
static constexpr size_t MAX_GROUP_COUNT = 128u;
static constexpr size_t MAX_MEMBER_COUNT = 4096u;
static constexpr size_t COMBAT_REVISION_HEX_LENGTH = 64u;

// 호출 위치 · CWorldDestructionProjectionDocument::Parse_Text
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

// 호출 위치 · CWorldDestructionProjectionDocument::Parse_Text
// JSON 항목에서 문자열 값을 읽어 outValue에 기록한다.
static bool_t Read_String(const DATA_JSON_VALUE& parent, const char_t* key, string& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_String() || value->Get_String().empty())
	{
		return false;
	}

	outValue = value->Get_String();

	return true;
}

// 호출 위치 · CWorldDestructionProjectionDocument::Parse_Text
// key로 지정한 JSON 값을 진릿값 형식으로 읽는다. 해석된 결과는 outValue에 기록한다.
static bool_t Read_Boolean(const DATA_JSON_VALUE& parent, const char_t* key, bool_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Boolean())
	{
		return false;
	}

	outValue = value->Get_Boolean();

	return true;
}

// 호출 위치 · CWorldDestructionProjectionDocument::Parse_Text
// root에서 "formatVersion" 필드를 찾아 해당 값으로 저작 문서를 구성한다.
static bool_t Read_FormatVersion(const DATA_JSON_VALUE& root)
{
	const DATA_JSON_VALUE* value = root.Find("formatVersion");

	return nullptr != value && value->Is_Number() && value->Get_Number() == static_cast<double>(FORMAT_VERSION);
}

// 호출 위치 · CWorldDestructionProjectionDocument::Parse_Text
// value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool_t Is_StableId(const string_view value)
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

// 호출 위치 · CWorldDestructionProjectionDocument::Parse_Text
// COMBAT_REVISION_HEX_LENGTH 값이 value.size()와 다른 경우 false를 반환한다.
static bool_t Is_Revision(const string_view value)
{
	if (COMBAT_REVISION_HEX_LENGTH != value.size())
	{
		return false;
	}

	bool_t hasNonZero = false;

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 hasNonZero이다.
	for (const unsigned char character : value)
	{
		if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
		{
			return false;
		}

		hasNonZero = hasNonZero || character != '0';
	}

	return hasNonZero;
}

// 호출 위치 · CWorldDestructionProjectionDocument::Parse_Text
// value 값을 인자 outValue에 기록한다.
static bool_t Parse_CanonicalPlacementId(const string_view text, uint64_t& outValue)
{
	// 판단 1. outValue 갱신에 필요한 text의 조건을 먼저 확인한다. text.empty() || ('0' == text.front() && text.size() !=
	// 1u)인 경우에는 false를 반환한다.
	if (text.empty() || ('0' == text.front() && text.size() != 1u))
	{
		return false;
	}

	uint64_t value = 0u;
	const auto result = std::from_chars(text.data(), text.data() + text.size(), value, 10);

	if (result.ec != std::errc{} || result.ptr != text.data() + text.size() || 0u == value)
	{
		return false;
	}

	outValue = value;

	return true;
}

NS_BEGIN(Client)
// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
bool_t CWorldDestructionProjectionDocument::Load(const std::filesystem::path& path, string& outStatus)
{
	ifstream input(path, std::ios::binary);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (path.empty() || !input.is_open())
	{
		outStatus = "World destruction projection is unreadable: " + path.string();
		return false;
	}

	ostringstream buffer;
	buffer << input.rdbuf();

	if (input.bad())
	{
		outStatus = "World destruction projection read failed: " + path.string();
		return false;
	}

	return Parse_Text(buffer.str(), *this, outStatus);
}

// 호출 위치 · CWorldDestructionProjectionDocument::Load
// text에서 groups, memberPlacementIds, suppressionAliasPlacementIds 등의 값을 committed에 준비한다. 검증에 성공했을 때 완성한 값을 outDocument로 옮긴다.
bool_t CWorldDestructionProjectionDocument::Parse_Text(
	const string_view text, CWorldDestructionProjectionDocument& outDocument, string& outStatus)
{
	DATA_JSON_VALUE root;
	string parseError;
	DATA_JSON_PARSE_LIMITS limits{};
	limits.iMaximumBytes = 1024u * 1024u;
	limits.iMaximumDepth = 12u;
	limits.iMaximumValues = 8192u;

	// 판단 1. Is_ExactObject도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError, limits))
	{
		outStatus = "World destruction projection parse failed: " + parseError;
		return false;
	}

	if (!Is_ExactObject(root, {"schema", "formatVersion", "areaId", "combatRuntimeRevision", "groups"}))
	{
		outStatus = "World destruction projection root has unexpected properties";
		return false;
	}

	string schema;
	string areaId;
	string revision;

	// 판단 2. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Read_String(root, "schema", schema) || SCHEMA != schema || !Read_FormatVersion(root) ||
		!Read_String(root, "areaId", areaId) || !Is_StableId(areaId) ||
		!Read_String(root, "combatRuntimeRevision", revision) || !Is_Revision(revision))
	{
		outStatus = "World destruction projection header is invalid";
		return false;
	}

	const DATA_JSON_VALUE* groups = root.Find("groups");

	// 판단 3. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 groups의 JSON 형식을 먼저 확인한다.
	if (nullptr == groups || !groups->Is_Array() || groups->Get_Array().empty() ||
		groups->Get_Array().size() > MAX_GROUP_COUNT)
	{
		outStatus = "World destruction projection groups are invalid";
		return false;
	}

	vector<WORLD_DESTRUCTION_PROJECTION_GROUP> stagedGroups;
	unordered_set<string> mutationIds;
	unordered_set<uint64_t> placementIds;
	size_t totalMembers = 0u;
	string previousGroupId;

	// 판단 4. groups->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& groupValue : groups->Get_Array())
	{
		if (!Is_ExactObject(
				groupValue,
				{"groupId", "mutationId", "removesGround", "memberPlacementIds", "suppressionAliasPlacementIds"}))
		{
			outStatus = "World destruction projection group has unexpected properties";
			return false;
		}

		WORLD_DESTRUCTION_PROJECTION_GROUP group;

		// 판단 4-1. mutationIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Read_String(groupValue, "groupId", group.strGroupId) || !Is_StableId(group.strGroupId) ||
			(!previousGroupId.empty() && !(previousGroupId < group.strGroupId)) ||
			!Read_String(groupValue, "mutationId", group.strMutationId) || !Is_StableId(group.strMutationId) ||
			!mutationIds.insert(group.strMutationId).second)
		{
			outStatus = "World destruction projection group identity is invalid";
			return false;
		}

		if (!Read_Boolean(groupValue, "removesGround", group.bRemovesGround))
		{
			outStatus = "World destruction projection ground-removal flag is invalid";
			return false;
		}

		previousGroupId = group.strGroupId;

		const DATA_JSON_VALUE* members = groupValue.Find("memberPlacementIds");

		// 판단 4-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 members의 JSON 형식을 먼저 확인한다.
		if (nullptr == members || !members->Is_Array() || members->Get_Array().empty() ||
			totalMembers + members->Get_Array().size() > MAX_MEMBER_COUNT)
		{
			outStatus = "World destruction projection members are invalid";
			return false;
		}

		uint64_t previousPlacementId = 0u;

		// 판단 4-3. group.MemberPlacementIds에 넣을 값은 members->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& memberValue : members->Get_Array())
		{
			uint64_t placementId = 0u;

			// 판단 4-3-1. placementIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!memberValue.Is_String() || !Parse_CanonicalPlacementId(memberValue.Get_String(), placementId) ||
				(0u != previousPlacementId && previousPlacementId >= placementId) ||
				!placementIds.insert(placementId).second)
			{
				outStatus = "World destruction projection placement identity is invalid";
				return false;
			}

			previousPlacementId = placementId;
			group.MemberPlacementIds.push_back(placementId);
		}

		totalMembers += group.MemberPlacementIds.size();

		const DATA_JSON_VALUE* aliases = groupValue.Find("suppressionAliasPlacementIds");

		if (nullptr == aliases || !aliases->Is_Array())
		{
			outStatus = "World destruction projection suppression aliases are invalid";
			return false;
		}

		uint64_t previousAliasId = 0u;

		for (const DATA_JSON_VALUE& aliasValue : aliases->Get_Array())
		{
			uint64_t aliasId = 0u;

			if (!aliasValue.Is_String() || !Parse_CanonicalPlacementId(aliasValue.Get_String(), aliasId) ||
				(0u != previousAliasId && previousAliasId >= aliasId) ||
				!std::binary_search(group.MemberPlacementIds.begin(), group.MemberPlacementIds.end(), aliasId))
			{
				outStatus = "World destruction projection suppression alias identity is invalid";
				return false;
			}

			previousAliasId = aliasId;
			group.SuppressionAliasPlacementIds.push_back(aliasId);
		}

		stagedGroups.push_back(std::move(group));
	}

	CWorldDestructionProjectionDocument committed;
	committed.m_strAreaId = std::move(areaId);
	committed.m_strCombatRuntimeRevision = std::move(revision);
	committed.m_Groups = std::move(stagedGroups);
	committed.m_isReady = true;
	outDocument = std::move(committed);
	outStatus = "Loaded world destruction projection: " + std::to_string(outDocument.m_Groups.size()) + " groups, " +
				std::to_string(totalMembers) + " placements";

	return true;
}

// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
// m_strAreaId, m_strCombatRuntimeRevision, m_Groups를 비우고 m_isReady 값을 false로 되돌린다.
void CWorldDestructionProjectionDocument::Clear()
{
	m_strAreaId.clear();
	m_strCombatRuntimeRevision.clear();
	m_Groups.clear();
	m_isReady = false;
}

// 대표 호출 위치 · WorldDestructionProjectionRuntime.cpp의 CWorldDestructionProjectionRuntime::Stage_Delta
// iter 값이 m_Groups.end()와 다른 경우 그리고 iter->strGroupId 값이 groupId와 같은 경우 &*iter를 반환한다. 그 밖에는 nullptr를 반환한다.
const Client::WORLD_DESTRUCTION_PROJECTION_GROUP* CWorldDestructionProjectionDocument::Find_Group(
	const string_view groupId) const
{
	const auto iter = std::lower_bound(
		m_Groups.begin(),
		m_Groups.end(),
		groupId,
		[](const WORLD_DESTRUCTION_PROJECTION_GROUP& group, const string_view key)
		{
			return group.strGroupId < key;
		});

	return iter != m_Groups.end() && iter->strGroupId == groupId ? &*iter : nullptr;
}
NS_END
