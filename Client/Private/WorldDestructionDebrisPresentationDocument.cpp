#include "WorldDestructionDebrisPresentationDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "WorldDestructionProjectionDocument.h"
#include <cctype>
#include <cfloat>
#include <charconv>

static constexpr const char_t* SCHEMA = "lostark.world-destruction-debris-presentation";
static constexpr uint32_t FORMAT_VERSION = 1u;
static constexpr size_t MAX_PROFILE_COUNT = 128u;
static constexpr size_t MAX_EMITTER_COUNT = 4096u;
static constexpr size_t MAX_PROFILE_EMITTER_COUNT = 256u;
static constexpr size_t COMBAT_REVISION_HEX_LENGTH = 64u;
static constexpr f32_t MAX_ABSOLUTE_OFFSET = 1000.f;
static constexpr f32_t MAX_SPEED_METERS_PER_SECOND = 250.f;
static constexpr f32_t MAX_GRAVITY_SCALE = 10.f;
static constexpr f32_t MAX_LIFETIME_SECONDS = 60.f;
static constexpr f32_t DIRECTION_LENGTH_TOLERANCE = 0.001f;

// 호출 위치 · CWorldDestructionDebrisPresentationDocument::Parse_Text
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

// 호출 위치 · CWorldDestructionDebrisPresentationDocument::Parse_Text (outValue에 profile.strGroupId 전달)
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

// 호출 위치 · CWorldDestructionDebrisPresentationDocument::Parse_Text (outValue에 emitter.fSpeedMetersPerSecond 전달)
// JSON 항목에서 숫자 값을 읽어 outValue에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool_t Read_Number(const DATA_JSON_VALUE& parent, const char_t* key, f32_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number() || !std::isfinite(value->Get_Number()) ||
		value->Get_Number() < -static_cast<double>(FLT_MAX) || value->Get_Number() > static_cast<double>(FLT_MAX))
	{
		return false;
	}

	outValue = static_cast<f32_t>(value->Get_Number());

	return std::isfinite(outValue);
}

// 호출 위치 · CWorldDestructionDebrisPresentationDocument::Parse_Text (outValue에 emitter.vSpawnOffset 전달)
// JSON 항목에서 숫자 값을 읽어 outValue에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool_t Read_Float3(const DATA_JSON_VALUE& parent, const char_t* key, float3_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || 3u != value->Get_Array().size())
	{
		return false;
	}

	// 판단 2. value->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& component : value->Get_Array())
	{
		// 판단 2-1. 뒤의 JSON 접근은 숫자 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
			component.Get_Number() < -static_cast<double>(FLT_MAX) ||
			component.Get_Number() > static_cast<double>(FLT_MAX))
		{
			return false;
		}
	}

	outValue = {
		static_cast<f32_t>(value->Get_Array()[0u].Get_Number()),
		static_cast<f32_t>(value->Get_Array()[1u].Get_Number()),
		static_cast<f32_t>(value->Get_Array()[2u].Get_Number())};

	return std::isfinite(outValue.x) && std::isfinite(outValue.y) && std::isfinite(outValue.z);
}

// 호출 위치 · CWorldDestructionDebrisPresentationDocument::Parse_Text
// root에서 "formatVersion" 필드를 찾아 해당 값으로 저작 문서를 구성한다.
static bool_t Read_FormatVersion(const DATA_JSON_VALUE& root)
{
	const DATA_JSON_VALUE* value = root.Find("formatVersion");

	return nullptr != value && value->Is_Number() && value->Get_Number() == static_cast<double>(FORMAT_VERSION);
}

// 호출 위치 · CWorldDestructionDebrisPresentationDocument::Parse_Text (value에 profile.strGroupId 전달)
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

// 호출 위치 · CWorldDestructionDebrisPresentationDocument::Parse_Text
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

// 호출 위치 · CWorldDestructionDebrisPresentationDocument::Parse_Text (outValue에 emitter.iSourceRuntimePlacementId 전달)
// value 값을 인자 outValue에 기록한다.
static bool_t Parse_CanonicalPlacementId(const string_view text, uint64_t& outValue)
{
	// 판단 1. outValue 갱신에 필요한 text의 조건을 먼저 확인한다. text.empty() || text.size() > 20u || ('0' ==
	// text.front() && text.size() != 1u)인 경우에는 false를 반환한다.
	if (text.empty() || text.size() > 20u || ('0' == text.front() && text.size() != 1u))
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

// 호출 위치 · CWorldDestructionDebrisPresentationDocument::Parse_Text
static bool_t Is_ValidEmitterVectors(const WORLD_DESTRUCTION_DEBRIS_EMITTER& emitter)
{
	// 판단 1. directionLength에 NaN·무한대가 없는지 허용 범위와 함께 검사한다.
	if (std::abs(emitter.vSpawnOffset.x) > MAX_ABSOLUTE_OFFSET ||
		std::abs(emitter.vSpawnOffset.y) > MAX_ABSOLUTE_OFFSET ||
		std::abs(emitter.vSpawnOffset.z) > MAX_ABSOLUTE_OFFSET)
	{
		return false;
	}

	const f32_t directionLength = std::sqrt(
		emitter.vDirection.x * emitter.vDirection.x + emitter.vDirection.y * emitter.vDirection.y +
		emitter.vDirection.z * emitter.vDirection.z);

	return std::isfinite(directionLength) && std::abs(directionLength - 1.f) <= DIRECTION_LENGTH_TOLERANCE;
}

NS_BEGIN(Client)
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
bool_t CWorldDestructionDebrisPresentationDocument::Load(const std::filesystem::path& path, string& outStatus)
{
	ifstream input(path, std::ios::binary);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (path.empty() || !input.is_open())
	{
		outStatus = "World destruction debris presentation is unreadable: " + path.string();
		return false;
	}

	ostringstream buffer;
	buffer << input.rdbuf();

	if (input.bad())
	{
		outStatus = "World destruction debris presentation read failed: " + path.string();
		return false;
	}

	return Parse_Text(buffer.str(), *this, outStatus);
}

// 호출 위치 · CWorldDestructionDebrisPresentationDocument::Load
// text에서 profiles, emitters, suppressionAliasPlacementIds 등의 값을 committed에 준비한다. 검증에 성공했을 때 완성한 값을 outDocument로 옮긴다.
bool_t CWorldDestructionDebrisPresentationDocument::Parse_Text(
	const string_view text, CWorldDestructionDebrisPresentationDocument& outDocument, string& outStatus)
{
	DATA_JSON_VALUE root;
	string parseError;
	DATA_JSON_PARSE_LIMITS limits{};
	limits.iMaximumBytes = 2u * 1024u * 1024u;
	limits.iMaximumDepth = 12u;
	limits.iMaximumValues = 65536u;

	// 판단 1. Is_ExactObject도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError, limits))
	{
		outStatus = "World destruction debris presentation parse failed: " + parseError;
		return false;
	}

	if (!Is_ExactObject(root, {"schema", "formatVersion", "areaId", "combatRuntimeRevision", "profiles"}))
	{
		outStatus = "World destruction debris presentation root has unexpected properties";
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
		outStatus = "World destruction debris presentation header is invalid";
		return false;
	}

	const DATA_JSON_VALUE* profiles = root.Find("profiles");

	// 판단 3. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 profiles의 JSON 형식을 먼저 확인한다.
	if (nullptr == profiles || !profiles->Is_Array() || profiles->Get_Array().empty() ||
		profiles->Get_Array().size() > MAX_PROFILE_COUNT)
	{
		outStatus = "World destruction debris presentation profiles are invalid";
		return false;
	}

	vector<WORLD_DESTRUCTION_DEBRIS_PROFILE> stagedProfiles;
	unordered_set<string> mutationIds;
	unordered_set<string> bindingIds;
	unordered_set<uint64_t> projectedPlacementIds;
	size_t totalEmitters = 0u;
	string previousGroupId;

	// 판단 4. profiles->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& profileValue : profiles->Get_Array())
	{
		if (!Is_ExactObject(profileValue, {"groupId", "mutationId", "bindingId", "emitters"}))
		{
			outStatus = "World destruction debris profile has unexpected properties";
			return false;
		}

		WORLD_DESTRUCTION_DEBRIS_PROFILE profile;

		// 판단 4-1. mutationIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Read_String(profileValue, "groupId", profile.strGroupId) || !Is_StableId(profile.strGroupId) ||
			(!previousGroupId.empty() && !(previousGroupId < profile.strGroupId)) ||
			!Read_String(profileValue, "mutationId", profile.strMutationId) || !Is_StableId(profile.strMutationId) ||
			!mutationIds.insert(profile.strMutationId).second ||
			!Read_String(profileValue, "bindingId", profile.strBindingId) || !Is_StableId(profile.strBindingId) ||
			!bindingIds.insert(profile.strBindingId).second)
		{
			outStatus = "World destruction debris profile identity is invalid";
			return false;
		}

		previousGroupId = profile.strGroupId;

		const DATA_JSON_VALUE* emitters = profileValue.Find("emitters");

		// 판단 4-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 emitters의 JSON 형식을 먼저 확인한다.
		if (nullptr == emitters || !emitters->Is_Array() || emitters->Get_Array().empty() ||
			emitters->Get_Array().size() > MAX_PROFILE_EMITTER_COUNT ||
			totalEmitters + emitters->Get_Array().size() > MAX_EMITTER_COUNT)
		{
			outStatus = "World destruction debris emitters are invalid";
			return false;
		}

		uint64_t previousSourcePlacementId = 0u;

		// 판단 4-3. emitters->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& emitterValue : emitters->Get_Array())
		{
			if (!Is_ExactObject(
					emitterValue,
					{"sourceRuntimePlacementId",
					 "suppressionAliasPlacementIds",
					 "spawnOffset",
					 "direction",
					 "speedMetersPerSecond",
					 "gravityScale",
					 "lifetimeSeconds"}))
			{
				outStatus = "World destruction debris emitter has unexpected properties";
				return false;
			}

			WORLD_DESTRUCTION_DEBRIS_EMITTER emitter;
			string sourcePlacementId;

			// 판단 4-3-1. projectedPlacementIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!Read_String(emitterValue, "sourceRuntimePlacementId", sourcePlacementId) ||
				!Parse_CanonicalPlacementId(sourcePlacementId, emitter.iSourceRuntimePlacementId) ||
				(0u != previousSourcePlacementId && previousSourcePlacementId >= emitter.iSourceRuntimePlacementId) ||
				!projectedPlacementIds.insert(emitter.iSourceRuntimePlacementId).second)
			{
				outStatus = "World destruction debris source placement is invalid";
				return false;
			}

			previousSourcePlacementId = emitter.iSourceRuntimePlacementId;

			const DATA_JSON_VALUE* aliases = emitterValue.Find("suppressionAliasPlacementIds");

			// 판단 4-3-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 aliases의 JSON 형식을 먼저 확인한다.
			if (nullptr == aliases || !aliases->Is_Array() || aliases->Get_Array().size() > MAX_PROFILE_EMITTER_COUNT)
			{
				outStatus = "World destruction debris suppression aliases are invalid";
				return false;
			}

			uint64_t previousAliasPlacementId = 0u;

			// 판단 4-3-3. emitter.SuppressionAliasPlacementIds에 넣을 값은 aliases->Get_Array()의 각 항목에서 가져온다.
			for (const DATA_JSON_VALUE& aliasValue : aliases->Get_Array())
			{
				uint64_t aliasPlacementId = 0u;

				// 판단 4-3-3-1. projectedPlacementIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (!aliasValue.Is_String() || !Parse_CanonicalPlacementId(aliasValue.Get_String(), aliasPlacementId) ||
					(0u != previousAliasPlacementId && previousAliasPlacementId >= aliasPlacementId) ||
					!projectedPlacementIds.insert(aliasPlacementId).second)
				{
					outStatus = "World destruction debris suppression alias is invalid";
					return false;
				}

				previousAliasPlacementId = aliasPlacementId;
				emitter.SuppressionAliasPlacementIds.push_back(aliasPlacementId);
			}

			// 실패 조건 1. 파편 방출의 위치 오프셋과 물리 수치는 실제 시뮬레이션에 쓸 범위여야 한다.
			// 실패 조건 2. 수명이 지원 상한을 넘으면 해당 방출 정의를 등록하지 않는다.
			if (!Read_Float3(emitterValue, "spawnOffset", emitter.vSpawnOffset) ||
				!Read_Float3(emitterValue, "direction", emitter.vDirection) ||
				!Read_Number(emitterValue, "speedMetersPerSecond", emitter.fSpeedMetersPerSecond) ||
				!Read_Number(emitterValue, "gravityScale", emitter.fGravityScale) ||
				!Read_Number(emitterValue, "lifetimeSeconds", emitter.fLifetimeSeconds) ||
				!Is_ValidEmitterVectors(emitter) || emitter.fSpeedMetersPerSecond < 0.f ||
				emitter.fSpeedMetersPerSecond > MAX_SPEED_METERS_PER_SECOND || emitter.fGravityScale < 0.f ||
				emitter.fGravityScale > MAX_GRAVITY_SCALE || emitter.fLifetimeSeconds <= 0.f ||
				emitter.fLifetimeSeconds > MAX_LIFETIME_SECONDS)
			{
				outStatus = "World destruction debris emitter physics values are invalid";
				return false;
			}

			profile.Emitters.push_back(std::move(emitter));
		}

		totalEmitters += profile.Emitters.size();
		stagedProfiles.push_back(std::move(profile));
	}

	CWorldDestructionDebrisPresentationDocument committed;
	committed.m_strAreaId = std::move(areaId);
	committed.m_strCombatRuntimeRevision = std::move(revision);
	committed.m_Profiles = std::move(stagedProfiles);
	committed.m_isReady = true;
	outDocument = std::move(committed);
	outStatus = "Loaded world destruction debris presentation: " + std::to_string(outDocument.m_Profiles.size()) +
				" profiles, " + std::to_string(totalEmitters) + " emitters, " +
				std::to_string(projectedPlacementIds.size()) + " placements";

	return true;
}

// 파편 표현 문서의 Area·전투 리비전·그룹과 구성원이 파괴 상태 투영 문서와 일치하는지 대조하고 첫 불일치의 사유를 반환한다.
bool_t CWorldDestructionDebrisPresentationDocument::Validate_Against(
	const CWorldDestructionProjectionDocument& projection, string& outStatus) const
{
	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!m_isReady || !projection.Is_Ready() || m_strAreaId != projection.Get_AreaId() ||
		m_strCombatRuntimeRevision != projection.Get_CombatRuntimeRevision() ||
		m_Profiles.size() > projection.Get_Groups().size())
	{
		outStatus = "World destruction debris presentation/projection header mismatch";
		return false;
	}

	/* Persistent destruction projection owns every gameplay state. Debris is an
	optional, one-shot presentation layer: state-only floor collapses deliberately
	have no debris profile. Every profile that does exist still has to join one
	projection group exactly and cover that group's members without guessing. */
	// 판단 2. projectedMembers에 넣을 값은 m_Profiles의 각 항목에서 가져온다.
	for (const WORLD_DESTRUCTION_DEBRIS_PROFILE& profile : m_Profiles)
	{
		const WORLD_DESTRUCTION_PROJECTION_GROUP* group = projection.Find_Group(profile.strGroupId);

		// 판단 2-1. group의 멤버 MemberPlacementIds에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == group || profile.strMutationId != group->strMutationId)
		{
			outStatus = "World destruction debris presentation group mismatch: " + profile.strGroupId;
			return false;
		}

		vector<uint64_t> projectedMembers;
		vector<uint64_t> suppressionAliases;

		// 판단 2-2. projectedMembers에 넣을 값은 profile.Emitters의 각 항목에서 가져온다.
		for (const WORLD_DESTRUCTION_DEBRIS_EMITTER& emitter : profile.Emitters)
		{
			projectedMembers.push_back(emitter.iSourceRuntimePlacementId);
			projectedMembers.insert(
				projectedMembers.end(),
				emitter.SuppressionAliasPlacementIds.begin(),
				emitter.SuppressionAliasPlacementIds.end());
			suppressionAliases.insert(
				suppressionAliases.end(),
				emitter.SuppressionAliasPlacementIds.begin(),
				emitter.SuppressionAliasPlacementIds.end());
		}

		std::sort(projectedMembers.begin(), projectedMembers.end());
		std::sort(suppressionAliases.begin(), suppressionAliases.end());

		if (projectedMembers != group->MemberPlacementIds || suppressionAliases != group->SuppressionAliasPlacementIds)
		{
			outStatus = "World destruction debris presentation coverage/alias mismatch: " + profile.strGroupId;
			return false;
		}
	}

	outStatus = "Validated " + std::to_string(m_Profiles.size()) + " debris profiles against " +
				std::to_string(projection.Get_Groups().size()) + " projection groups";

	return true;
}

// m_strAreaId, m_strCombatRuntimeRevision, m_Profiles를 비우고 m_isReady 값을 false로 되돌린다.
void CWorldDestructionDebrisPresentationDocument::Clear()
{
	m_strAreaId.clear();
	m_strCombatRuntimeRevision.clear();
	m_Profiles.clear();
	m_isReady = false;
}

// 직접 호출 · CLevel_ValtanArena::Debug_PrepareActionWorkbenchDestruction(Level_ValtanArena.cpp)
// iter 값이 m_Profiles.end()와 다른 경우 그리고 iter->strGroupId 값이 groupId와 같은 경우 &*iter를 반환한다. 그 밖에는 nullptr를 반환한다.
const Client::WORLD_DESTRUCTION_DEBRIS_PROFILE* CWorldDestructionDebrisPresentationDocument::Find_Group(
	const string_view groupId) const
{
	const auto iter = std::lower_bound(
		m_Profiles.begin(),
		m_Profiles.end(),
		groupId,
		[](const WORLD_DESTRUCTION_DEBRIS_PROFILE& profile, const string_view key)
		{
			return profile.strGroupId < key;
		});

	return iter != m_Profiles.end() && iter->strGroupId == groupId ? &*iter : nullptr;
}
NS_END
