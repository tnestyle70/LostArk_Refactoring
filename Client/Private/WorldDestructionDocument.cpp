#include "WorldDestructionDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include <charconv>

static constexpr const char_t* SCHEMA = "lostark.world-destruction-events";
static constexpr uint32_t FORMAT_VERSION = 1u;
/* Every relationship in this document is reconstructed by the team from
	   observed original data, so the whole file carries one provenance value
	   instead of pretending individual rows are extracted truth. */
static constexpr const char_t* PROVENANCE = "PROJECT_TUNED";

// 호출 위치 · CWorldDestructionDocument::Load
// path 경로를 바이너리 스트림 input으로 열어 읽는다. 읽은 데이터를 outText에 기록한다. buffer의 str 결과를 outText에 기록한다.
static bool_t Read_TextFile(const std::filesystem::path& path, string& outText)
{
	ifstream input(path, std::ios::binary);

	// 판단 1. outText 갱신에 필요한 input의 조건을 먼저 확인한다. !input.is_open()인 경우에는 false를 반환한다.
	if (!input.is_open())
	{
		return false;
	}

	ostringstream buffer;
	buffer << input.rdbuf();

	if (input.bad())
	{
		return false;
	}

	outText = buffer.str();

	return true;
}

// 호출 위치 · CWorldDestructionDocument::Load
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

// 호출 위치 · CWorldDestructionDocument::Load (outValue에 group.groupId 전달)
// JSON 항목에서 문자열 값을 읽어 outValue에 기록한다.
static bool_t Read_String(const DATA_JSON_VALUE& parent, const char_t* key, const bool_t allowEmpty, string& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_String() || (!allowEmpty && value->Get_String().empty()))
	{
		return false;
	}

	outValue = value->Get_String();

	return true;
}

// 호출 위치 · CWorldDestructionDocument::Load (outValue에 mutation.iBreakingDurationMs 전달)
// value가 null인 경우 또는 value가 JSON 숫자가 아닌 경우 false를 반환한다. key로 지정한 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 outValue에 기록한다.
static bool_t Read_Unsigned(
	const DATA_JSON_VALUE& parent, const char_t* key, const uint32_t maximum, uint32_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number())
	{
		return false;
	}

	const double number = value->Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || std::floor(number) != number || number < 0.0 || number > static_cast<double>(maximum))
	{
		return false;
	}

	outValue = static_cast<uint32_t>(number);

	return true;
}

// 호출 위치 · CWorldDestructionDocument::Load (outValue에 binding.isEnabled 전달)
// key로 지정한 JSON 값을 진릿값 형식으로 읽는다. 해석된 결과는 outValue에 기록한다.
static bool_t Read_Bool(const DATA_JSON_VALUE& parent, const char_t* key, bool_t& outValue)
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

/* 64-bit deploy identities lose precision as JSON numbers, so they are
	   stored and parsed as decimal strings. */
// 호출 위치 · CWorldDestructionDocument::Load
// parsed 값을 인자 outValue에 기록한다.
static bool_t Parse_Uint64(const string& text, uint64_t& outValue)
{
	// 판단 1. text의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
	if (text.empty() || text.size() > 20u ||
		!std::all_of(
			text.begin(),
			text.end(),
			[](const char_t character)
			{
				return character >= '0' && character <= '9';
			}))
	{
		return false;
	}

	uint64_t parsed = 0u;
	const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);

	if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
	{
		return false;
	}

	outValue = parsed;

	return true;
}

// 호출 위치 · CWorldDestructionDocument::Save
// temporary에 준비한 파일을 destination 경로로 교체한다.
static bool_t Commit_TemporaryFile(const std::filesystem::path& destination, const std::filesystem::path& temporary)
{
	error_code existsError;

	if (std::filesystem::exists(destination, existsError) && !existsError &&
		ReplaceFileW(destination.c_str(), temporary.c_str(), nullptr, REPLACEFILE_WRITE_THROUGH, nullptr, nullptr))
	{
		return true;
	}

	return FALSE !=
		   MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

NS_BEGIN(Client)
// text를 JSON 값 root으로 해석한다. 결과의 "groups", "mutations", "bindings" 필드를 확인한다.
bool_t CWorldDestructionDocument::Load(
	const std::filesystem::path& path,
	const string& expectedAreaId,
	const string& expectedEncounterId,
	string& outStatus)
{
	string text;

	// 판단 1. CDataJson::Parse도 text를 사용하므로 먼저 Read_TextFile의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (path.empty() || !Read_TextFile(path, text))
	{
		outStatus = "World destruction document is unreadable: " + path.string();
		return false;
	}

	string parseError;
	DATA_JSON_VALUE root;

	if (!CDataJson::Parse(text, root, parseError))
	{
		outStatus = "World destruction parse failed: " + parseError;
		return false;
	}

	if (!Is_ExactObject(
			root,
			{"schema", "formatVersion", "areaId", "encounterId", "provenance", "groups", "mutations", "bindings"}))
	{
		outStatus = "World destruction root has unexpected properties";
		return false;
	}

	string schema;
	string areaId;
	string encounterId;
	string provenance;
	uint32_t formatVersion = 0u;

	if (!Read_String(root, "schema", false, schema) || SCHEMA != schema ||
		!Read_Unsigned(root, "formatVersion", FORMAT_VERSION, formatVersion) || FORMAT_VERSION != formatVersion ||
		!Read_String(root, "areaId", false, areaId) || areaId != expectedAreaId ||
		!Read_String(root, "encounterId", false, encounterId) || encounterId != expectedEncounterId ||
		!Read_String(root, "provenance", false, provenance) || PROVENANCE != provenance)
	{
		outStatus = "World destruction header does not match this Area";
		return false;
	}

	const DATA_JSON_VALUE* groups = root.Find("groups");
	const DATA_JSON_VALUE* mutations = root.Find("mutations");
	const DATA_JSON_VALUE* bindings = root.Find("bindings");

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 groups의 JSON 형식을 먼저 확인한다.
	if (nullptr == groups || !groups->Is_Array() || groups->Get_Array().size() > MAX_GROUP_COUNT ||
		nullptr == mutations || !mutations->Is_Array() || mutations->Get_Array().size() > MAX_MUTATION_COUNT ||
		nullptr == bindings || !bindings->Is_Array() || bindings->Get_Array().size() > MAX_BINDING_COUNT)
	{
		outStatus = "World destruction arrays are invalid or over limit";
		return false;
	}

	vector<DESTRUCTION_GROUP> stagedGroups;
	vector<DESTRUCTION_MUTATION> stagedMutations;
	vector<DESTRUCTION_BINDING> stagedBindings;
	stagedGroups.reserve(groups->Get_Array().size());
	stagedMutations.reserve(mutations->Get_Array().size());
	stagedBindings.reserve(bindings->Get_Array().size());

	// 판단 3. group.memberPlacementIds에 넣을 값은 groups->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& entry : groups->Get_Array())
	{
		if (!Is_ExactObject(
				entry,
				{"groupId", "memberPlacementIds", "navigationRegionIds", "navPolarity", "initialState"}))
		{
			outStatus = "World destruction group has unexpected properties";
			return false;
		}

		DESTRUCTION_GROUP group;
		string polarity;
		string initialState;

		// 판단 3-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (!Read_String(entry, "groupId", false, group.groupId) || !Is_StableId(group.groupId) ||
			!Read_String(entry, "navPolarity", false, polarity) ||
			!Try_ParseNavPolarity(polarity, group.eNavPolarity) ||
			!Read_String(entry, "initialState", false, initialState) ||
			!CWorldGameplayDocument::Try_ParseDestroyableState(initialState, group.eInitialState))
		{
			outStatus = "World destruction group field is invalid";
			return false;
		}

		const DATA_JSON_VALUE* members = entry.Find("memberPlacementIds");
		const DATA_JSON_VALUE* regions = entry.Find("navigationRegionIds");

		// 판단 3-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 members의 JSON 형식을 먼저 확인한다.
		if (nullptr == members || !members->Is_Array() || members->Get_Array().size() > MAX_MEMBER_COUNT ||
			nullptr == regions || !regions->Is_Array() || regions->Get_Array().size() > MAX_REGION_REF_COUNT)
		{
			outStatus = "World destruction group array is invalid: " + group.groupId;
			return false;
		}

		// 판단 3-3. group.memberPlacementIds에 넣을 값은 members->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& member : members->Get_Array())
		{
			uint64_t placementId = 0u;

			// 판단 3-3-1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (!member.Is_String() || !Parse_Uint64(member.Get_String(), placementId) || 0u == placementId)
			{
				outStatus = "World destruction member ID is invalid: " + group.groupId;
				return false;
			}

			group.memberPlacementIds.push_back(placementId);
		}

		for (const DATA_JSON_VALUE& region : regions->Get_Array())
		{
			if (!region.Is_String() || !Is_StableId(region.Get_String()))
			{
				outStatus = "World destruction region ID is invalid: " + group.groupId;
				return false;
			}

			group.navigationRegionIds.push_back(region.Get_String());
		}

		stagedGroups.push_back(std::move(group));
	}

	for (const DATA_JSON_VALUE& entry : mutations->Get_Array())
	{
		if (!Is_ExactObject(entry, {"mutationId", "groupId", "targetState", "breakingDurationMs"}))
		{
			outStatus = "World destruction mutation has unexpected properties";
			return false;
		}

		DESTRUCTION_MUTATION mutation;
		string targetState;

		if (!Read_String(entry, "mutationId", false, mutation.mutationId) || !Is_StableId(mutation.mutationId) ||
			!Read_String(entry, "groupId", false, mutation.groupId) || !Is_StableId(mutation.groupId) ||
			!Read_String(entry, "targetState", false, targetState) ||
			!CWorldGameplayDocument::Try_ParseDestroyableState(targetState, mutation.eTargetState) ||
			!Read_Unsigned(entry, "breakingDurationMs", MAX_DURATION_MS, mutation.iBreakingDurationMs))
		{
			outStatus = "World destruction mutation field is invalid";
			return false;
		}

		stagedMutations.push_back(std::move(mutation));
	}

	// 판단 4. bindings->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& entry : bindings->Get_Array())
	{
		if (!Is_ExactObject(
				entry,
				{"bindingId",
				 "mutationId",
				 "patternId",
				 "stageId",
				 "triggerKind",
				 "offsetMs",
				 "receiverCollisionId",
				 "enabled"}))
		{
			outStatus = "World destruction binding has unexpected properties";
			return false;
		}

		DESTRUCTION_BINDING binding;
		string triggerKind;

		// 판단 4-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		// 실패 조건 1. 파괴 바인딩에는 배치·원본 요소를 연결할 식별 정보가 필요하다.
		// 실패 조건 2. 연결 조건과 활성 여부까지 읽어야 실행 대상으로 취급할 수 있다.
		if (!Read_String(entry, "bindingId", false, binding.bindingId) || !Is_StableId(binding.bindingId) ||
			!Read_String(entry, "mutationId", false, binding.mutationId) || !Is_StableId(binding.mutationId) ||
			!Read_String(entry, "patternId", true, binding.patternId) ||
			!Read_String(entry, "stageId", true, binding.stageId) ||
			!Read_String(entry, "triggerKind", false, triggerKind) ||
			!Try_ParseTriggerKind(triggerKind, binding.eTriggerKind) ||
			!Read_Unsigned(entry, "offsetMs", MAX_DURATION_MS, binding.iOffsetMs) ||
			!Read_String(entry, "receiverCollisionId", true, binding.receiverCollisionId) ||
			!Read_Bool(entry, "enabled", binding.isEnabled))
		{
			outStatus = "World destruction binding field is invalid";
			return false;
		}

		/* Publish-ValtanWorldDestruction.ps1 states the same rule: a contact
		binding carries no pattern and no stage and cannot delay, and every
		other kind must name both. The Map Tool has to admit exactly what the
		publisher admits or the Area cannot be opened to author it. */
		if (DESTRUCTION_TRIGGER_KIND::COLLIDER_CONTACT == binding.eTriggerKind)
		{
			if (!binding.patternId.empty() || !binding.stageId.empty() || 0u != binding.iOffsetMs)
			{
				outStatus = "Contact binding must carry no pattern, stage "
							"or delay: " +
							binding.bindingId;
				return false;
			}
		}
		else if (!Is_StableId(binding.patternId) || !Is_StableId(binding.stageId))
		{
			outStatus = "World destruction binding field is invalid";
			return false;
		}

		if (!binding.receiverCollisionId.empty() && !Is_StableId(binding.receiverCollisionId))
		{
			outStatus = "World destruction receiver ID is invalid: " + binding.bindingId;
			return false;
		}

		stagedBindings.push_back(std::move(binding));
	}

	CWorldDestructionDocument staged;
	staged.m_Groups = std::move(stagedGroups);
	staged.m_Mutations = std::move(stagedMutations);
	staged.m_Bindings = std::move(stagedBindings);

	if (!staged.Validate_Graph(outStatus))
	{
		return false;
	}

	m_Groups = std::move(staged.m_Groups);
	m_Mutations = std::move(staged.m_Mutations);
	m_Bindings = std::move(staged.m_Bindings);
	m_isReady = true;
	m_isDirty = false;
	outStatus = "Loaded world destruction events: " + std::to_string(m_Groups.size()) + " groups, " +
				std::to_string(m_Mutations.size()) + " mutations, " + std::to_string(m_Bindings.size()) + " bindings";

	return true;
}

// Validate_Graph(outStatus) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t CWorldDestructionDocument::Save(
	const std::filesystem::path& path, const string& areaId, const string& encounterId, string& outStatus) const
{
	if (path.empty() || areaId.empty() || encounterId.empty())
	{
		outStatus = "World destruction save header is invalid";
		return false;
	}

	if (!Validate_Graph(outStatus))
	{
		return false;
	}

	error_code directoryError;
	std::filesystem::create_directories(path.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create world destruction directory";
		return false;
	}

	const std::filesystem::path temporary = path.wstring() + L".tmp";
	ofstream output(temporary, std::ios::binary | std::ios::trunc);

	if (!output)
	{
		outStatus = "Could not create world destruction temporary file";
		return false;
	}

	output << "{\n"
		   << "  \"schema\": \"" << SCHEMA << "\",\n"
		   << "  \"formatVersion\": " << FORMAT_VERSION << ",\n"
		   << "  \"areaId\": \"" << CDataJson::Escape(areaId) << "\",\n"
		   << "  \"encounterId\": \"" << CDataJson::Escape(encounterId) << "\",\n"
		   << "  \"provenance\": \"" << PROVENANCE << "\",\n"
		   << "  \"groups\": [";

	for (size_t index = 0; index < m_Groups.size(); ++index)
	{
		const DESTRUCTION_GROUP& group = m_Groups[index];
		output << (0u == index ? "\n" : ",\n") << "    {\n"
			   << "      \"groupId\": \"" << CDataJson::Escape(group.groupId) << "\",\n"
			   << "      \"memberPlacementIds\": [";

		for (size_t member = 0; member < group.memberPlacementIds.size(); ++member)
		{
			output << (0u == member ? "" : ", ") << '"' << group.memberPlacementIds[member] << '"';
		}

		output << "],\n      \"navigationRegionIds\": [";

		for (size_t region = 0; region < group.navigationRegionIds.size(); ++region)
		{
			output << (0u == region ? "" : ", ") << '"' << CDataJson::Escape(group.navigationRegionIds[region]) << '"';
		}

		output << "],\n"
			   << "      \"navPolarity\": \"" << NavPolarity_ToString(group.eNavPolarity) << "\",\n"
			   << "      \"initialState\": \"" << CWorldGameplayDocument::DestroyableState_ToString(group.eInitialState)
			   << "\"\n    }";
	}

	output << (m_Groups.empty() ? "],\n" : "\n  ],\n") << "  \"mutations\": [";

	for (size_t index = 0; index < m_Mutations.size(); ++index)
	{
		const DESTRUCTION_MUTATION& mutation = m_Mutations[index];
		output << (0u == index ? "\n" : ",\n") << "    { \"mutationId\": \"" << CDataJson::Escape(mutation.mutationId)
			   << "\", \"groupId\": \"" << CDataJson::Escape(mutation.groupId) << "\", \"targetState\": \""
			   << CWorldGameplayDocument::DestroyableState_ToString(mutation.eTargetState)
			   << "\", \"breakingDurationMs\": " << mutation.iBreakingDurationMs << " }";
	}

	output << (m_Mutations.empty() ? "],\n" : "\n  ],\n") << "  \"bindings\": [";

	for (size_t index = 0; index < m_Bindings.size(); ++index)
	{
		const DESTRUCTION_BINDING& binding = m_Bindings[index];
		output << (0u == index ? "\n" : ",\n") << "    {\n"
			   << "      \"bindingId\": \"" << CDataJson::Escape(binding.bindingId) << "\",\n"
			   << "      \"mutationId\": \"" << CDataJson::Escape(binding.mutationId) << "\",\n"
			   << "      \"patternId\": \"" << CDataJson::Escape(binding.patternId) << "\",\n"
			   << "      \"stageId\": \"" << CDataJson::Escape(binding.stageId) << "\",\n"
			   << "      \"triggerKind\": \"" << TriggerKind_ToString(binding.eTriggerKind) << "\",\n"
			   << "      \"offsetMs\": " << binding.iOffsetMs << ",\n"
			   << "      \"receiverCollisionId\": \"" << CDataJson::Escape(binding.receiverCollisionId) << "\",\n"
			   << "      \"enabled\": " << (binding.isEnabled ? "true" : "false") << "\n    }";
	}

	output << (m_Bindings.empty() ? "]\n" : "\n  ]\n") << "}\n";
	output.flush();

	const bool_t writeSucceeded = output.good();
	output.close();

	/* Reparse the staged file before it replaces the destination so a broken
	   writer can never leave an unreadable authoring document behind. */
	CWorldDestructionDocument verify;
	string verifyStatus;

	// 판단 1. Commit_TemporaryFile도 temporary를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!writeSucceeded || !verify.Load(temporary, areaId, encounterId, verifyStatus))
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		outStatus = writeSucceeded ? "World destruction reload check failed: " + verifyStatus
								   : "World destruction write failed";
		return false;
	}

	if (!Commit_TemporaryFile(path, temporary))
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		outStatus = "World destruction atomic replace failed";
		return false;
	}

	outStatus = "Saved world destruction events: " + std::to_string(m_Groups.size()) + " groups, " +
				std::to_string(m_Bindings.size()) + " bindings";

	return true;
}

// m_Groups, m_Mutations, m_Bindings를 비우고 m_isDirty 값을 false로 되돌린다.
void CWorldDestructionDocument::Reset_Empty()
{
	m_Groups.clear();
	m_Mutations.clear();
	m_Bindings.clear();
	m_isReady = true;
	m_isDirty = false;
}

// m_Groups, m_Mutations, m_Bindings를 비우고 m_isDirty 값을 false로 되돌린다.
void CWorldDestructionDocument::Clear()
{
	m_Groups.clear();
	m_Mutations.clear();
	m_Bindings.clear();
	m_isReady = false;
	m_isDirty = false;
}

// group를 m_Groups의 끝에 추가한다. group 항목을 m_Groups 끝에 추가해 수집한 순서를 보존한다.
bool_t CWorldDestructionDocument::Add_Group(const string& groupId, string& outStatus)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableId(groupId) || m_Groups.size() >= MAX_GROUP_COUNT || nullptr != Find_Group(groupId))
	{
		outStatus = "Group ID is invalid, duplicate, or over limit";
		return false;
	}

	DESTRUCTION_GROUP group;
	group.groupId = groupId;
	m_Groups.push_back(std::move(group));
	m_isReady = true;
	m_isDirty = true;
	outStatus = "Added destruction group: " + groupId;

	return true;
}

bool_t CWorldDestructionDocument::Remove_Group(const string& groupId, string& outStatus)
{
	const auto referencing = std::find_if(
		m_Mutations.begin(),
		m_Mutations.end(),
		[&groupId](const DESTRUCTION_MUTATION& mutation)
		{
			return mutation.groupId == groupId;
		});

	// 판단 1. m_Mutations.end() 값이 referencing와 다른 경우 false를 반환한다. m_Groups에서 iter에 해당하는 항목을 제거한다.
	if (m_Mutations.end() != referencing)
	{
		outStatus = "Remove the mutations that target this group first: " + referencing->mutationId;
		return false;
	}

	const auto iter = std::find_if(
		m_Groups.begin(),
		m_Groups.end(),
		[&groupId](const DESTRUCTION_GROUP& group)
		{
			return group.groupId == groupId;
		});

	if (m_Groups.end() == iter)
	{
		outStatus = "Unknown destruction group: " + groupId;
		return false;
	}

	m_Groups.erase(iter);
	m_isDirty = true;
	outStatus = "Removed destruction group: " + groupId;

	return true;
}

// 직접 호출 · CLevel_ValtanArena::Debug_PrepareActionWorkbenchDestruction(Level_ValtanArena.cpp)
// 0u 값이 runtimePlacementId와 같은 경우 false를 반환한다. true 값을 m_isDirty에 기록한다. 입력 runtimePlacementId를 Find_GroupOfMember에 전달한다.
bool_t CWorldDestructionDocument::Add_Member(
	const string& groupId, const uint64_t runtimePlacementId, string& outStatus)
{
	if (0u == runtimePlacementId)
	{
		outStatus = "Deploy placement ID is invalid";
		return false;
	}

	const DESTRUCTION_GROUP* owner = Find_GroupOfMember(runtimePlacementId);

	// 판단 1. owner의 참조를 얻은 경우에만 멤버 groupId에 접근한다.
	if (nullptr != owner)
	{
		outStatus = "Deploy placement already belongs to " + owner->groupId;
		return false;
	}

	DESTRUCTION_GROUP* group = Find_GroupInternal(groupId);

	// 판단 2. group의 멤버 memberPlacementIds에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == group || group->memberPlacementIds.size() >= MAX_MEMBER_COUNT)
	{
		outStatus = "Unknown group or member limit reached: " + groupId;
		return false;
	}

	group->memberPlacementIds.push_back(runtimePlacementId);
	m_isDirty = true;
	outStatus = "Added member " + std::to_string(runtimePlacementId) + " to " + groupId;

	return true;
}

// 직접 호출 · CMapTool::Modify_DestructionGroupMember(MapTool_DestructionAuthoring.cpp)
// group가 null인 경우 false를 반환한다. true 값을 m_isDirty에 기록한다. 입력 groupId를 Find_GroupInternal에 전달한다.
bool_t CWorldDestructionDocument::Remove_Member(const string& groupId, const uint64_t runtimePlacementId)
{
	DESTRUCTION_GROUP* group = Find_GroupInternal(groupId);

	// 판단 1. group의 멤버 memberPlacementIds에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == group)
	{
		return false;
	}

	const auto iter = std::find(group->memberPlacementIds.begin(), group->memberPlacementIds.end(), runtimePlacementId);

	if (group->memberPlacementIds.end() == iter)
	{
		return false;
	}

	group->memberPlacementIds.erase(iter);
	m_isDirty = true;

	return true;
}

// 직접 호출 · CMapTool::Render_DestructionGroupEditor(MapTool_DestructionPanels.cpp)
// group가 null인 경우 또는 DESTRUCTION_NAV_POLARITY::END 값이 polarity와 같은 경우 false를 반환한다. true 값을 m_isDirty에 기록한다. 입력 groupId를 Find_GroupInternal에 전달한다.
bool_t CWorldDestructionDocument::Set_NavPolarity(const string& groupId, const DESTRUCTION_NAV_POLARITY polarity)
{
	DESTRUCTION_GROUP* group = Find_GroupInternal(groupId);

	// 판단 1. group의 멤버 eNavPolarity에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == group || DESTRUCTION_NAV_POLARITY::END == polarity)
	{
		return false;
	}

	if (group->eNavPolarity == polarity)
	{
		return true;
	}

	group->eNavPolarity = polarity;
	m_isDirty = true;

	return true;
}

// 직접 호출 · CMapTool::Render_DestructionGroupEditor(MapTool_DestructionPanels.cpp)
// group가 null인 경우 또는 WORLD_DESTROYABLE_STATE::END 값이 state와 같은 경우 false를 반환한다. true 값을 m_isDirty에 기록한다. 입력 groupId를 Find_GroupInternal에 전달한다.
bool_t CWorldDestructionDocument::Set_InitialState(const string& groupId, const WORLD_DESTROYABLE_STATE state)
{
	DESTRUCTION_GROUP* group = Find_GroupInternal(groupId);

	// 판단 1. group의 멤버 eInitialState에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == group || WORLD_DESTROYABLE_STATE::END == state)
	{
		return false;
	}

	if (group->eInitialState == state)
	{
		return true;
	}

	group->eInitialState = state;
	m_isDirty = true;

	return true;
}

// true 값을 m_isDirty에 기록한다. 입력 groupId를 Find_GroupInternal에 전달한다.
bool_t CWorldDestructionDocument::Add_NavigationRegion(const string& groupId, const string& regionId, string& outStatus)
{
	DESTRUCTION_GROUP* group = Find_GroupInternal(groupId);

	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (nullptr == group || !Is_StableId(regionId) || group->navigationRegionIds.size() >= MAX_REGION_REF_COUNT)
	{
		outStatus = "Unknown group, invalid region ID, or limit reached";
		return false;
	}

	if (group->navigationRegionIds.end() !=
		std::find(group->navigationRegionIds.begin(), group->navigationRegionIds.end(), regionId))
	{
		outStatus = "Region is already linked: " + regionId;
		return false;
	}

	group->navigationRegionIds.push_back(regionId);
	m_isDirty = true;
	outStatus = "Linked navigation region: " + regionId;

	return true;
}

// group가 null인 경우 false를 반환한다. true 값을 m_isDirty에 기록한다. 입력 groupId를 Find_GroupInternal에 전달한다.
bool_t CWorldDestructionDocument::Remove_NavigationRegion(const string& groupId, const string& regionId)
{
	DESTRUCTION_GROUP* group = Find_GroupInternal(groupId);

	// 판단 1. group의 멤버 navigationRegionIds에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == group)
	{
		return false;
	}

	const auto iter = std::find(group->navigationRegionIds.begin(), group->navigationRegionIds.end(), regionId);

	if (group->navigationRegionIds.end() == iter)
	{
		return false;
	}

	group->navigationRegionIds.erase(iter);
	m_isDirty = true;

	return true;
}

// mutation를 m_Mutations의 끝에 추가한다. mutation 항목을 m_Mutations 끝에 추가해 수집한 순서를 보존한다.
bool_t CWorldDestructionDocument::Add_Mutation(const DESTRUCTION_MUTATION& mutation, string& outStatus)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (m_Mutations.size() >= MAX_MUTATION_COUNT || !Is_StableId(mutation.mutationId) ||
		nullptr != Find_Mutation(mutation.mutationId) || nullptr == Find_Group(mutation.groupId) ||
		mutation.iBreakingDurationMs > MAX_DURATION_MS ||
		(WORLD_DESTROYABLE_STATE::FRACTURED != mutation.eTargetState &&
		 WORLD_DESTROYABLE_STATE::DESPAWNED != mutation.eTargetState))
	{
		outStatus = "Mutation is invalid, duplicate, or over limit";
		return false;
	}

	m_Mutations.push_back(mutation);
	m_isDirty = true;
	outStatus = "Added mutation: " + mutation.mutationId;

	return true;
}

bool_t CWorldDestructionDocument::Remove_Mutation(const string& mutationId, string& outStatus)
{
	const auto referencing = std::find_if(
		m_Bindings.begin(),
		m_Bindings.end(),
		[&mutationId](const DESTRUCTION_BINDING& binding)
		{
			return binding.mutationId == mutationId;
		});

	// 판단 1. m_Bindings.end() 값이 referencing와 다른 경우 false를 반환한다. m_Mutations에서 iter에 해당하는 항목을 제거한다.
	if (m_Bindings.end() != referencing)
	{
		outStatus = "Remove the bindings that use this mutation first: " + referencing->bindingId;
		return false;
	}

	const auto iter = std::find_if(
		m_Mutations.begin(),
		m_Mutations.end(),
		[&mutationId](const DESTRUCTION_MUTATION& mutation)
		{
			return mutation.mutationId == mutationId;
		});

	if (m_Mutations.end() == iter)
	{
		outStatus = "Unknown mutation: " + mutationId;
		return false;
	}

	m_Mutations.erase(iter);
	m_isDirty = true;
	outStatus = "Removed mutation: " + mutationId;

	return true;
}

// true 값을 m_isDirty에 기록한다. Find_Group에 mutation.groupId를 인자로 전달한다.
bool_t CWorldDestructionDocument::Update_Mutation(const DESTRUCTION_MUTATION& mutation, string& outStatus)
{
	const auto iter = std::find_if(
		m_Mutations.begin(),
		m_Mutations.end(),
		[&mutation](const DESTRUCTION_MUTATION& value)
		{
			return value.mutationId == mutation.mutationId;
		});

	// 판단 1. m_Mutations의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (m_Mutations.end() == iter || nullptr == Find_Group(mutation.groupId) ||
		mutation.iBreakingDurationMs > MAX_DURATION_MS ||
		(WORLD_DESTROYABLE_STATE::FRACTURED != mutation.eTargetState &&
		 WORLD_DESTROYABLE_STATE::DESPAWNED != mutation.eTargetState))
	{
		outStatus = "Mutation update is invalid";
		return false;
	}

	*iter = mutation;
	m_isDirty = true;
	outStatus = "Updated mutation: " + mutation.mutationId;

	return true;
}

// probe.m_Bindings의 내용을 m_Bindings로 이동해 보관한다. 입력 outStatus를 probe.Validate_Graph에 전달한다.
bool_t CWorldDestructionDocument::Add_Binding(const DESTRUCTION_BINDING& binding, string& outStatus)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (m_Bindings.size() >= MAX_BINDING_COUNT || !Is_StableId(binding.bindingId) ||
		nullptr != Find_Binding(binding.bindingId) || nullptr == Find_Mutation(binding.mutationId))
	{
		outStatus = "Binding is invalid, duplicate, or over limit";
		return false;
	}

	vector<DESTRUCTION_BINDING> staged = m_Bindings;
	staged.push_back(binding);
	CWorldDestructionDocument probe;
	probe.m_Groups = m_Groups;
	probe.m_Mutations = m_Mutations;
	probe.m_Bindings = std::move(staged);

	if (!probe.Validate_Graph(outStatus))
	{
		return false;
	}

	m_Bindings = std::move(probe.m_Bindings);
	m_isDirty = true;
	outStatus = "Added binding: " + binding.bindingId;

	return true;
}

// m_Bindings.end() 값이 iter와 같은 경우 false를 반환한다. m_Bindings에서 iter에 해당하는 항목을 제거한다.
bool_t CWorldDestructionDocument::Remove_Binding(const string& bindingId)
{
	const auto iter = std::find_if(
		m_Bindings.begin(),
		m_Bindings.end(),
		[&bindingId](const DESTRUCTION_BINDING& binding)
		{
			return binding.bindingId == bindingId;
		});

	if (m_Bindings.end() == iter)
	{
		return false;
	}

	m_Bindings.erase(iter);
	m_isDirty = true;

	return true;
}

// probe.m_Bindings의 내용을 m_Bindings로 이동해 보관한다. 입력 outStatus를 probe.Validate_Graph에 전달한다.
bool_t CWorldDestructionDocument::Update_Binding(const DESTRUCTION_BINDING& binding, string& outStatus)
{
	const auto iter = std::find_if(
		m_Bindings.begin(),
		m_Bindings.end(),
		[&binding](const DESTRUCTION_BINDING& value)
		{
			return value.bindingId == binding.bindingId;
		});

	if (m_Bindings.end() == iter || nullptr == Find_Mutation(binding.mutationId))
	{
		outStatus = "Binding update is invalid";
		return false;
	}

	CWorldDestructionDocument probe;
	probe.m_Groups = m_Groups;
	probe.m_Mutations = m_Mutations;
	probe.m_Bindings = m_Bindings;
	probe.m_Bindings[static_cast<size_t>(std::distance(m_Bindings.begin(), iter))] = binding;

	// 판단 1. m_Bindings 갱신은 Validate_Graph 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!probe.Validate_Graph(outStatus))
	{
		return false;
	}

	m_Bindings = std::move(probe.m_Bindings);
	m_isDirty = true;
	outStatus = "Updated binding: " + binding.bindingId;

	return true;
}

// 호출 위치 · CWorldDestructionDocument::Add_Group
// m_Groups에서 groupId 값이 groupId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::DESTRUCTION_GROUP* CWorldDestructionDocument::Find_Group(const string& groupId) const
{
	const auto iter = std::find_if(
		m_Groups.begin(),
		m_Groups.end(),
		[&groupId](const DESTRUCTION_GROUP& group)
		{
			return group.groupId == groupId;
		});

	return m_Groups.end() == iter ? nullptr : &(*iter);
}

// 호출 위치 · CWorldDestructionDocument::Add_Mutation
// m_Mutations에서 mutationId 값이 mutationId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::DESTRUCTION_MUTATION* CWorldDestructionDocument::Find_Mutation(const string& mutationId) const
{
	const auto iter = std::find_if(
		m_Mutations.begin(),
		m_Mutations.end(),
		[&mutationId](const DESTRUCTION_MUTATION& mutation)
		{
			return mutation.mutationId == mutationId;
		});

	return m_Mutations.end() == iter ? nullptr : &(*iter);
}

// 호출 위치 · CWorldDestructionDocument::Add_Binding
// m_Bindings에서 bindingId 값이 bindingId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::DESTRUCTION_BINDING* CWorldDestructionDocument::Find_Binding(const string& bindingId) const
{
	const auto iter = std::find_if(
		m_Bindings.begin(),
		m_Bindings.end(),
		[&bindingId](const DESTRUCTION_BINDING& binding)
		{
			return binding.bindingId == bindingId;
		});

	return m_Bindings.end() == iter ? nullptr : &(*iter);
}

// 호출 위치 · CWorldDestructionDocument::Add_Member
// m_Groups를 순회해 조건에 맞는 항목의 &group를 반환한다. 찾지 못하면 nullptr다.
const Client::DESTRUCTION_GROUP* CWorldDestructionDocument::Find_GroupOfMember(const uint64_t runtimePlacementId) const
{
	// 판단 1. m_Groups의 항목이 조건을 만족하면 &group을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const DESTRUCTION_GROUP& group : m_Groups)
	{
		if (group.memberPlacementIds.end() !=
			std::find(group.memberPlacementIds.begin(), group.memberPlacementIds.end(), runtimePlacementId))
		{
			return &group;
		}
	}

	return nullptr;
}

void CWorldDestructionDocument::Clear_Dirty()
{
	m_isDirty = false;
}

// value가 비어 있는 경우 또는 value.size() 값이 128u 초과인 경우 false를 반환한다.
bool_t CWorldDestructionDocument::Is_StableId(const string& value)
{
	// 판단 1. value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
	if (value.empty() || value.size() > 128u)
	{
		return false;
	}

	return std::all_of(
		value.begin(),
		value.end(),
		[](const char_t character)
		{
			return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
				   (character >= '0' && character <= '9') || '.' == character || '_' == character || '-' == character;
		});
}

// polarity의 열거값을 문자열 표기로 바꾼다. 예를 들어 DESTRUCTION_NAV_POLARITY::BLOCK_WHILE_INTACT은 "BLOCK_WHILE_INTACT"에 대응한다.
// 호출 위치 · CWorldDestructionDocument::Save
const char_t* CWorldDestructionDocument::NavPolarity_ToString(const DESTRUCTION_NAV_POLARITY polarity)
{
	switch (polarity)
	{
	case DESTRUCTION_NAV_POLARITY::BLOCK_WHILE_INTACT:
		return "BLOCK_WHILE_INTACT";
	case DESTRUCTION_NAV_POLARITY::BLOCK_WHILE_FRACTURED:
		return "BLOCK_WHILE_FRACTURED";
	default:
		return "";
	}
}

// value의 "BLOCK_WHILE_INTACT" 토큰을 DESTRUCTION_NAV_POLARITY::BLOCK_WHILE_INTACT로 해석해 outPolarity에 기록한다.
bool_t CWorldDestructionDocument::Try_ParseNavPolarity(const string& value, DESTRUCTION_NAV_POLARITY& outPolarity)
{
	if ("BLOCK_WHILE_INTACT" == value)
	{
		outPolarity = DESTRUCTION_NAV_POLARITY::BLOCK_WHILE_INTACT;
	}
	else if ("BLOCK_WHILE_FRACTURED" == value)
	{
		outPolarity = DESTRUCTION_NAV_POLARITY::BLOCK_WHILE_FRACTURED;
	}
	else
	{
		return false;
	}

	return true;
}

// kind의 열거값을 문자열 표기로 바꾼다. 예를 들어 DESTRUCTION_TRIGGER_KIND::STAGE_ENTER은 "STAGE_ENTER"에 대응한다.
// 호출 위치 · CWorldDestructionDocument::Save
const char_t* CWorldDestructionDocument::TriggerKind_ToString(const DESTRUCTION_TRIGGER_KIND kind)
{
	// 판단 1. kind의 각 값에 대응하는 문자열을 여기서 선택한다. DESTRUCTION_TRIGGER_KIND::STAGE_ENTER에는 "STAGE_ENTER"이 대응한다.
	switch (kind)
	{
	case DESTRUCTION_TRIGGER_KIND::STAGE_ENTER:
		return "STAGE_ENTER";
	case DESTRUCTION_TRIGGER_KIND::STAGE_TIME:
		return "STAGE_TIME";
	case DESTRUCTION_TRIGGER_KIND::STAGE_EXIT:
		return "STAGE_EXIT";
	case DESTRUCTION_TRIGGER_KIND::COLLISION_IMPACT:
		return "COLLISION_IMPACT";
	case DESTRUCTION_TRIGGER_KIND::COLLIDER_CONTACT:
		return "COLLIDER_CONTACT";
	default:
		return "";
	}
}

// value의 "STAGE_ENTER" 토큰을 DESTRUCTION_TRIGGER_KIND::STAGE_ENTER로 해석해 outKind에 기록한다.
bool_t CWorldDestructionDocument::Try_ParseTriggerKind(const string& value, DESTRUCTION_TRIGGER_KIND& outKind)
{
	// 판단 1. 단계 시작·시각 도달·종료와 실제 충돌은 서로 다른 발생 조건이다. 저장한 종류를 재생 시 검사할 이벤트로 변환한다.
	if ("STAGE_ENTER" == value)
	{
		outKind = DESTRUCTION_TRIGGER_KIND::STAGE_ENTER;
	}
	else if ("STAGE_TIME" == value)
	{
		outKind = DESTRUCTION_TRIGGER_KIND::STAGE_TIME;
	}
	else if ("STAGE_EXIT" == value)
	{
		outKind = DESTRUCTION_TRIGGER_KIND::STAGE_EXIT;
	}
	else if ("COLLISION_IMPACT" == value)
	{
		outKind = DESTRUCTION_TRIGGER_KIND::COLLISION_IMPACT;
	}
	else if ("COLLIDER_CONTACT" == value)
	{
		outKind = DESTRUCTION_TRIGGER_KIND::COLLIDER_CONTACT;
	}
	else
	{
		return false;
	}

	return true;
}

// 호출 위치 · CWorldDestructionDocument::Add_Member
// m_Groups에서 groupId 값이 groupId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
Client::DESTRUCTION_GROUP* CWorldDestructionDocument::Find_GroupInternal(const string& groupId)
{
	const auto iter = std::find_if(
		m_Groups.begin(),
		m_Groups.end(),
		[&groupId](const DESTRUCTION_GROUP& group)
		{
			return group.groupId == groupId;
		});

	return m_Groups.end() == iter ? nullptr : &(*iter);
}

// 파괴 그룹·멤버의 식별자와 참조를 대조해 문서 그래프에 중복 또는 유효하지 않은 연결이 있는지 검사한다.
bool_t CWorldDestructionDocument::Validate_Graph(string& outStatus) const
{
	unordered_set<string> groupIds;
	unordered_set<uint64_t> memberIds;

	for (const DESTRUCTION_GROUP& group : m_Groups)
	{
		// 판단 1. groupIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Is_StableId(group.groupId) || !groupIds.insert(group.groupId).second)
		{
			outStatus = "Duplicate or invalid destruction group: " + group.groupId;
			return false;
		}

		if (DESTRUCTION_NAV_POLARITY::END == group.eNavPolarity || WORLD_DESTROYABLE_STATE::END == group.eInitialState)
		{
			outStatus = "Destruction group has an unset enum: " + group.groupId;
			return false;
		}

		unordered_set<string> regionIds;

		for (const string& regionId : group.navigationRegionIds)
		{
			if (!Is_StableId(regionId) || !regionIds.insert(regionId).second)
			{
				outStatus = "Duplicate or invalid navigation region in " + group.groupId;
				return false;
			}
		}

		/* A deploy prop may belong to exactly one group, otherwise two groups
		   could drive the same wall to different states in the same tick. */
		for (const uint64_t placementId : group.memberPlacementIds)
		{
			if (0u == placementId || !memberIds.insert(placementId).second)
			{
				outStatus = "Deploy placement is in more than one group: " + std::to_string(placementId);
				return false;
			}
		}
	}

	unordered_set<string> mutationIds;

	for (const DESTRUCTION_MUTATION& mutation : m_Mutations)
	{
		if (!Is_StableId(mutation.mutationId) || !mutationIds.insert(mutation.mutationId).second)
		{
			outStatus = "Duplicate or invalid destruction mutation: " + mutation.mutationId;
			return false;
		}

		if (WORLD_DESTROYABLE_STATE::END == mutation.eTargetState ||
			WORLD_DESTROYABLE_STATE::INTACT == mutation.eTargetState)
		{
			outStatus = "Mutation must target FRACTURED or DESPAWNED: " + mutation.mutationId;
			return false;
		}

		if (0u == groupIds.count(mutation.groupId))
		{
			outStatus = "Mutation references an unknown group: " + mutation.mutationId;
			return false;
		}
	}

	unordered_set<string> bindingIds;

	for (const DESTRUCTION_BINDING& binding : m_Bindings)
	{
		if (!Is_StableId(binding.bindingId) || !bindingIds.insert(binding.bindingId).second)
		{
			outStatus = "Duplicate or invalid destruction binding: " + binding.bindingId;
			return false;
		}

		if (DESTRUCTION_TRIGGER_KIND::END == binding.eTriggerKind)
		{
			outStatus = "Binding has an unset trigger kind: " + binding.bindingId;
			return false;
		}

		if (0u == mutationIds.count(binding.mutationId))
		{
			outStatus = "Binding references an unknown mutation: " + binding.bindingId;
			return false;
		}

		const bool_t needsReceiver = DESTRUCTION_TRIGGER_KIND::COLLISION_IMPACT == binding.eTriggerKind ||
									 DESTRUCTION_TRIGGER_KIND::COLLIDER_CONTACT == binding.eTriggerKind;

		if (needsReceiver == binding.receiverCollisionId.empty())
		{
			outStatus = needsReceiver ? "Impact or contact binding needs a receiver: " + binding.bindingId
									  : "Only an impact or contact binding may set a receiver: " + binding.bindingId;
			return false;
		}

		if (DESTRUCTION_TRIGGER_KIND::STAGE_TIME != binding.eTriggerKind && 0u != binding.iOffsetMs)
		{
			outStatus = "Only STAGE_TIME may set offsetMs: " + binding.bindingId;
			return false;
		}

		/* An enabled binding is a request the Server will have to honour, so a
		   draft without its target resolved stays disabled instead of being
		   silently accepted. */
		if (binding.isEnabled && binding.patternId.empty() &&
			DESTRUCTION_TRIGGER_KIND::COLLIDER_CONTACT != binding.eTriggerKind)
		{
			outStatus = "Enabled binding needs a pattern: " + binding.bindingId;
			return false;
		}
	}

	return true;
}
NS_END
