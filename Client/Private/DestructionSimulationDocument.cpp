#include "DestructionSimulationDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#ifndef DESTRUCTION_SIMULATION_CODEC_ONLY
#include "DeployPropObject.h"
#include "DeployPropRuntime.h"
#endif

#include <cfloat>
#include <charconv>
#include <cwchar>

static constexpr const char_t* SCHEMA = "lostark.destruction-simulation";
static constexpr uint32_t FORMAT_VERSION = 2u;
static constexpr f32_t DIRECTION_LENGTH_TOLERANCE = 0.001f;

// 호출 위치 · CDestructionSimulationDocument::Load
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

// 호출 위치 · CDestructionSimulationDocument::Load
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

// 대표 호출 위치 · CDestructionSimulationDocument::Load (outValue에 profile.profileId 전달)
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

// 호출 위치 · CDestructionSimulationDocument::Load (outValue에 profile.fDurationSeconds 전달)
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

// 호출 위치 · CDestructionSimulationDocument::Load (outValue에 profile.isPreviewGroundEnabled 전달)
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

// 호출 위치 · CDestructionSimulationDocument::Load (outValue에 profile.vPreviewGroundHalfExtents 전달)
// JSON 항목에서 숫자 값을 읽어 outValue에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool_t Read_Float2(const DATA_JSON_VALUE& parent, const char_t* key, float2_t& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || 2u != value->Get_Array().size())
	{
		return false;
	}

	const DATA_JSON_VALUE& x = value->Get_Array()[0u];
	const DATA_JSON_VALUE& y = value->Get_Array()[1u];

	if (!x.Is_Number() || !y.Is_Number() || !std::isfinite(x.Get_Number()) || !std::isfinite(y.Get_Number()) ||
		x.Get_Number() < -static_cast<double>(FLT_MAX) || x.Get_Number() > static_cast<double>(FLT_MAX) ||
		y.Get_Number() < -static_cast<double>(FLT_MAX) || y.Get_Number() > static_cast<double>(FLT_MAX))
	{
		return false;
	}

	outValue = {static_cast<f32_t>(x.Get_Number()), static_cast<f32_t>(y.Get_Number())};

	return std::isfinite(outValue.x) && std::isfinite(outValue.y);
}

// 호출 위치 · CDestructionSimulationDocument::Load (outValue에 element.vSpawnOffset 전달)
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

// 대표 호출 위치 · CDestructionSimulationDocument::Load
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

// 호출 위치 · CDestructionSimulationDocument::Load (outValue에 element.sourceRuntimePlacementId 전달)
// parent, key, false를 Read_String에 넘긴다.
static bool_t Read_Uint64String(const DATA_JSON_VALUE& parent, const char_t* key, uint64_t& outValue)
{
	string text;

	return Read_String(parent, key, false, text) && Parse_Uint64(text, outValue) && 0u != outValue;
}

// 대표 호출 위치 · CDestructionSimulationDocument::Save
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

// 호출 위치 · CDestructionSimulationDocument::Save_AuthoringPair (반환값을 transactionSuffix에 저장)
// 현재 프로세스 ID와 틱 값을 문자열에 포함해 작업별 파일 이름을 구분한다.
static wstring Make_PairTransactionSuffix()
{
	static atomic<uint64_t> sequence{0u};

	return L".destruction-pair." + std::to_wstring(static_cast<uint64_t>(GetCurrentProcessId())) + L"." +
		   std::to_wstring(static_cast<uint64_t>(GetTickCount64())) + L"." +
		   std::to_wstring(sequence.fetch_add(1u, std::memory_order_relaxed) + 1u);
}

// 호출 위치 · CDestructionSimulationDocument::Save_AuthoringPair
// removeError를 비워 등록된 항목을 정리한다.
static void Remove_PairArtifact(const std::filesystem::path& path)
{
	error_code removeError;
	std::filesystem::remove(path, removeError);
	removeError.clear();
	std::filesystem::remove(path.wstring() + L".tmp", removeError);
}

// 호출 위치 · CDestructionSimulationDocument::Validate_Profile (value에 element.vSpawnOffset 전달)
// value.x, value.y, value.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t Is_FiniteFloat3(const float3_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

// 대표 호출 위치 · CDestructionSimulationDocument::Validate_Profile (value에 element.vDirection 전달)
// 3차원 벡터의 세 성분 제곱을 더해 제곱근을 취하기 전의 길이 제곱을 반환한다.
static f32_t Length_Squared(const float3_t& value)
{
	return value.x * value.x + value.y * value.y + value.z * value.z;
}

#ifndef DESTRUCTION_SIMULATION_CODEC_ONLY
// 호출 위치 · CDestructionSimulationDocument::Create_DefaultForGroup (반환값을 entry에 저장)
// entries에서 runtimePlacementId 값이 placementId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
static const DEPLOY_RUNTIME_ENTRY* Find_Entry(const CDeployPropRuntime& runtime, const uint64_t placementId)
{
	const auto& entries = runtime.Get_Entries();
	const auto found = std::find_if(
		entries.begin(),
		entries.end(),
		[placementId](const DEPLOY_RUNTIME_ENTRY& entry)
		{
			return entry.placement.runtimePlacementId == placementId;
		});

	return found == entries.end() ? nullptr : &*found;
}
#endif

NS_BEGIN(Client)
// text를 JSON 값 root으로 해석한다. 결과의 "profiles" 필드를 확인한다.
bool_t CDestructionSimulationDocument::Load(
	const std::filesystem::path& path, const string& expectedAreaId, string& outStatus)
{
	string text;

	// 판단 1. CDataJson::Parse도 text를 사용하므로 먼저 Read_TextFile의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (path.empty() || expectedAreaId.empty() || !Read_TextFile(path, text))
	{
		outStatus = "Destruction simulation document is unreadable: " + path.string();
		return false;
	}

	DATA_JSON_VALUE root;
	string parseError;

	if (!CDataJson::Parse(text, root, parseError))
	{
		outStatus = "Destruction simulation parse failed: " + parseError;
		return false;
	}

	if (!Is_ExactObject(root, {"schema", "formatVersion", "areaId", "profiles"}))
	{
		outStatus = "Destruction simulation root has unexpected properties";
		return false;
	}

	string schema;
	string areaId;
	f32_t formatVersion = 0.f;

	if (!Read_String(root, "schema", false, schema) || SCHEMA != schema ||
		!Read_Number(root, "formatVersion", formatVersion) || static_cast<f32_t>(FORMAT_VERSION) != formatVersion ||
		!Read_String(root, "areaId", false, areaId) || areaId != expectedAreaId)
	{
		outStatus = "Destruction simulation header does not match this Area";
		return false;
	}

	const DATA_JSON_VALUE* profiles = root.Find("profiles");

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 profiles의 JSON 형식을 먼저 확인한다.
	if (nullptr == profiles || !profiles->Is_Array() || profiles->Get_Array().size() > MAX_PROFILE_COUNT)
	{
		outStatus = "Destruction simulation profiles are invalid or over limit";
		return false;
	}

	vector<DESTRUCTION_SIMULATION_PROFILE> stagedProfiles;
	stagedProfiles.reserve(profiles->Get_Array().size());

	// 판단 3. profiles->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& profileValue : profiles->Get_Array())
	{
		if (!Is_ExactObject(
				profileValue,
				{"profileId",
				 "groupId",
				 "durationSeconds",
				 "previewGroundEnabled",
				 "previewGroundHeight",
				 "previewGroundHalfExtents",
				 "elements"}))
		{
			outStatus = "Destruction simulation profile has unexpected properties";
			return false;
		}

		DESTRUCTION_SIMULATION_PROFILE profile;

		// 실패 조건 1. 파괴 시뮬레이션 프로필의 저장 ID와 물리 입력을 한 프로필로 읽는다.
		// 실패 조건 2. 벡터 성분이나 수치가 규격에 맞지 않으면 불완전한 프로필을 설치하지 않는다.
		if (!Read_String(profileValue, "profileId", false, profile.profileId) ||
			!Read_String(profileValue, "groupId", false, profile.groupId) ||
			!Read_Number(profileValue, "durationSeconds", profile.fDurationSeconds) ||
			!Read_Bool(profileValue, "previewGroundEnabled", profile.isPreviewGroundEnabled) ||
			!Read_Number(profileValue, "previewGroundHeight", profile.fPreviewGroundHeight) ||
			!Read_Float2(profileValue, "previewGroundHalfExtents", profile.vPreviewGroundHalfExtents))
		{
			outStatus = "Destruction simulation profile field is invalid";
			return false;
		}

		const DATA_JSON_VALUE* elements = profileValue.Find("elements");

		// 판단 3-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 elements의 JSON 형식을 먼저 확인한다.
		if (nullptr == elements || !elements->Is_Array() || elements->Get_Array().size() > MAX_ELEMENT_COUNT)
		{
			outStatus = "Destruction simulation elements are invalid or over limit";
			return false;
		}

		profile.Elements.reserve(elements->Get_Array().size());

		// 판단 3-2. elements->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& elementValue : elements->Get_Array())
		{
			if (!Is_ExactObject(
					elementValue,
					{"elementId",
					 "sourceRuntimePlacementId",
					 "suppressionAliasPlacementIds",
					 "spawnOffset",
					 "direction",
					 "speedMetersPerSecond",
					 "gravityScale",
					 "lifetimeSeconds",
					 "trigger"}))
			{
				outStatus = "Destruction simulation element has unexpected properties";
				return false;
			}

			DESTRUCTION_SIMULATION_ELEMENT element;

			// 실패 조건 1. 물리 파편을 만들 정의에는 요소 ID와 해당 프로필의 필수 항목이 있어야 한다.
			// 실패 조건 2. 각 요소의 변환·수치 필드까지 읽은 뒤에만 시뮬레이션 입력으로 쓴다.
			if (!Read_String(elementValue, "elementId", false, element.elementId) ||
				!Read_Uint64String(elementValue, "sourceRuntimePlacementId", element.sourceRuntimePlacementId) ||
				!Read_Float3(elementValue, "spawnOffset", element.vSpawnOffset) ||
				!Read_Float3(elementValue, "direction", element.vDirection) ||
				!Read_Number(elementValue, "speedMetersPerSecond", element.fSpeedMetersPerSecond) ||
				!Read_Number(elementValue, "gravityScale", element.fGravityScale) ||
				!Read_Number(elementValue, "lifetimeSeconds", element.fLifetimeSeconds))
			{
				outStatus = "Destruction simulation element field is invalid";
				return false;
			}

			const DATA_JSON_VALUE* suppressionAliases = elementValue.Find("suppressionAliasPlacementIds");

			// 판단 3-2-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 suppressionAliases의 JSON 형식을 먼저 확인한다.
			if (nullptr == suppressionAliases || !suppressionAliases->Is_Array() ||
				suppressionAliases->Get_Array().size() > MAX_ELEMENT_COUNT)
			{
				outStatus = "Destruction simulation suppression aliases are "
							"invalid or over limit";
				return false;
			}

			element.suppressionAliasPlacementIds.reserve(suppressionAliases->Get_Array().size());

			// 판단 3-2-2. element.suppressionAliasPlacementIds에 넣을 값은 suppressionAliases->Get_Array()의 각 항목에서
			// 가져온다.
			for (const DATA_JSON_VALUE& aliasValue : suppressionAliases->Get_Array())
			{
				uint64_t aliasPlacementId = 0u;

				// 판단 3-2-2-1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
				if (!aliasValue.Is_String() || !Parse_Uint64(aliasValue.Get_String(), aliasPlacementId) ||
					0u == aliasPlacementId)
				{
					outStatus = "Destruction simulation suppression alias is invalid";
					return false;
				}

				element.suppressionAliasPlacementIds.push_back(aliasPlacementId);
			}

			const DATA_JSON_VALUE* trigger = elementValue.Find("trigger");

			if (nullptr == trigger || !Is_ExactObject(*trigger, {"kind", "timeSeconds", "receiverCollisionId"}))
			{
				outStatus = "Destruction simulation trigger has unexpected properties";
				return false;
			}

			string triggerKind;

			if (!Read_String(*trigger, "kind", false, triggerKind) ||
				!Try_ParseTriggerKind(triggerKind, element.Trigger.eKind) ||
				!Read_Number(*trigger, "timeSeconds", element.Trigger.fTimeSeconds) ||
				!Read_String(*trigger, "receiverCollisionId", true, element.Trigger.receiverCollisionId))
			{
				outStatus = "Destruction simulation trigger field is invalid";
				return false;
			}

			profile.Elements.push_back(std::move(element));
		}

		stagedProfiles.push_back(std::move(profile));
	}

	CDestructionSimulationDocument staged;
	staged.m_Profiles = std::move(stagedProfiles);
	staged.m_isReady = true;

	if (!staged.Validate_Document(outStatus))
	{
		return false;
	}

	m_Profiles = std::move(staged.m_Profiles);
	m_isReady = true;
	m_isDirty = false;
	outStatus = "Loaded destruction simulations: " + std::to_string(m_Profiles.size()) + " profiles";

	return true;
}

// Validate_Document(outStatus) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t CDestructionSimulationDocument::Save(
	const std::filesystem::path& path, const string& areaId, string& outStatus) const
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (path.empty() || areaId.empty() || !Is_StableId(areaId))
	{
		outStatus = "Destruction simulation save header is invalid";
		return false;
	}

	if (!Validate_Document(outStatus))
	{
		return false;
	}

	error_code directoryError;
	std::filesystem::create_directories(path.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create destruction simulation directory";
		return false;
	}

	const std::filesystem::path temporary = path.wstring() + L".tmp";
	ofstream output(temporary, std::ios::binary | std::ios::trunc);

	if (!output)
	{
		outStatus = "Could not create destruction simulation temporary file";
		return false;
	}

	output << std::setprecision(numeric_limits<f32_t>::max_digits10);
	output << "{\n"
		   << "  \"schema\": \"" << SCHEMA << "\",\n"
		   << "  \"formatVersion\": " << FORMAT_VERSION << ",\n"
		   << "  \"areaId\": \"" << CDataJson::Escape(areaId) << "\",\n"
		   << "  \"profiles\": [";

	for (size_t profileIndex = 0u; profileIndex < m_Profiles.size(); ++profileIndex)
	{
		const DESTRUCTION_SIMULATION_PROFILE& profile = m_Profiles[profileIndex];
		output << (0u == profileIndex ? "\n" : ",\n") << "    {\n"
			   << "      \"profileId\": \"" << CDataJson::Escape(profile.profileId) << "\",\n"
			   << "      \"groupId\": \"" << CDataJson::Escape(profile.groupId) << "\",\n"
			   << "      \"durationSeconds\": " << profile.fDurationSeconds << ",\n"
			   << "      \"previewGroundEnabled\": " << (profile.isPreviewGroundEnabled ? "true" : "false") << ",\n"
			   << "      \"previewGroundHeight\": " << profile.fPreviewGroundHeight << ",\n"
			   << "      \"previewGroundHalfExtents\": [" << profile.vPreviewGroundHalfExtents.x << ", "
			   << profile.vPreviewGroundHalfExtents.y << "],\n"
			   << "      \"elements\": [";

		for (size_t elementIndex = 0u; elementIndex < profile.Elements.size(); ++elementIndex)
		{
			const DESTRUCTION_SIMULATION_ELEMENT& element = profile.Elements[elementIndex];
			output << (0u == elementIndex ? "\n" : ",\n") << "        {\n"
				   << "          \"elementId\": \"" << CDataJson::Escape(element.elementId) << "\",\n"
				   << "          \"sourceRuntimePlacementId\": \"" << element.sourceRuntimePlacementId << "\",\n"
				   << "          \"suppressionAliasPlacementIds\": [";

			for (size_t aliasIndex = 0u; aliasIndex < element.suppressionAliasPlacementIds.size(); ++aliasIndex)
			{
				output << (0u == aliasIndex ? "" : ", ") << '"' << element.suppressionAliasPlacementIds[aliasIndex]
					   << '"';
			}

			output << "],\n"
				   << "          \"spawnOffset\": [" << element.vSpawnOffset.x << ", " << element.vSpawnOffset.y << ", "
				   << element.vSpawnOffset.z << "],\n"
				   << "          \"direction\": [" << element.vDirection.x << ", " << element.vDirection.y << ", "
				   << element.vDirection.z << "],\n"
				   << "          \"speedMetersPerSecond\": " << element.fSpeedMetersPerSecond << ",\n"
				   << "          \"gravityScale\": " << element.fGravityScale << ",\n"
				   << "          \"lifetimeSeconds\": " << element.fLifetimeSeconds << ",\n"
				   << "          \"trigger\": { \"kind\": \"" << TriggerKind_ToString(element.Trigger.eKind)
				   << "\", \"timeSeconds\": " << element.Trigger.fTimeSeconds << ", \"receiverCollisionId\": \""
				   << CDataJson::Escape(element.Trigger.receiverCollisionId) << "\" }\n"
				   << "        }";
		}

		output << (profile.Elements.empty() ? "]\n" : "\n      ]\n") << "    }";
	}

	output << (m_Profiles.empty() ? "]\n" : "\n  ]\n") << "}\n";
	output.flush();

	const bool_t writeSucceeded = output.good();
	output.close();

	CDestructionSimulationDocument verify;
	string verifyStatus;

	// 판단 2. Commit_TemporaryFile도 temporary를 사용하므로 먼저 Load의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!writeSucceeded || !verify.Load(temporary, areaId, verifyStatus))
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		outStatus = writeSucceeded ? "Destruction simulation reload check failed: " + verifyStatus
								   : "Destruction simulation write failed";
		return false;
	}

	if (!Commit_TemporaryFile(path, temporary))
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		outStatus = "Destruction simulation atomic replace failed";
		return false;
	}

	outStatus = "Saved destruction simulations: " + std::to_string(m_Profiles.size()) + " profiles";

	return true;
}

// destructionDocument가 준비되지 않은 경우 또는 simulationDocument가 준비되지 않은 경우 false를 반환한다. 입력 destructionPath와 destructionStage를 Commit_TemporaryFile에 전달한다.
bool_t CDestructionSimulationDocument::Save_AuthoringPair(
	const CWorldDestructionDocument& destructionDocument,
	const std::filesystem::path& destructionPath,
	const CDestructionSimulationDocument& simulationDocument,
	const std::filesystem::path& simulationPath,
	const string& areaId,
	const string& encounterId,
	string& outStatus)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (destructionPath.empty() || simulationPath.empty() || areaId.empty() || encounterId.empty() ||
		!Is_StableId(areaId) || !CWorldDestructionDocument::Is_StableId(encounterId))
	{
		outStatus = "Destruction authoring pair save header is invalid";
		return false;
	}

	error_code destructionAbsoluteError;
	error_code simulationAbsoluteError;
	const std::filesystem::path normalizedDestructionPath =
		std::filesystem::absolute(destructionPath, destructionAbsoluteError).lexically_normal();
	const std::filesystem::path normalizedSimulationPath =
		std::filesystem::absolute(simulationPath, simulationAbsoluteError).lexically_normal();

	if (destructionAbsoluteError || simulationAbsoluteError ||
		0 == _wcsicmp(normalizedDestructionPath.c_str(), normalizedSimulationPath.c_str()))
	{
		outStatus = "Destruction authoring pair paths are invalid";
		return false;
	}

	if (!destructionDocument.Is_Ready() || !simulationDocument.Is_Ready())
	{
		outStatus = "Destruction authoring pair is not ready";
		return false;
	}

	if (!simulationDocument.Validate_GroupReferences(destructionDocument, outStatus))
	{
		return false;
	}

	const wstring transactionSuffix = Make_PairTransactionSuffix();
	const std::filesystem::path destructionStage = destructionPath.wstring() + transactionSuffix + L".stage";
	const std::filesystem::path simulationStage = simulationPath.wstring() + transactionSuffix + L".stage";
	const std::filesystem::path destructionRollback = destructionPath.wstring() + transactionSuffix + L".rollback";

	string stageStatus;

	if (!destructionDocument.Save(destructionStage, areaId, encounterId, stageStatus))
	{
		Remove_PairArtifact(destructionStage);
		Remove_PairArtifact(simulationStage);
		Remove_PairArtifact(destructionRollback);
		outStatus = "World destruction pair staging failed: " + stageStatus;
		return false;
	}

	if (!simulationDocument.Save(simulationStage, areaId, stageStatus))
	{
		Remove_PairArtifact(destructionStage);
		Remove_PairArtifact(simulationStage);
		Remove_PairArtifact(destructionRollback);
		outStatus = "Destruction simulation pair staging failed: " + stageStatus;
		return false;
	}

	error_code inspectError;
	const bool_t destructionExisted = std::filesystem::exists(destructionPath, inspectError);

	if (inspectError)
	{
		Remove_PairArtifact(destructionStage);
		Remove_PairArtifact(simulationStage);
		Remove_PairArtifact(destructionRollback);
		outStatus = "Could not inspect world destruction destination";
		return false;
	}

	if (destructionExisted)
	{
		error_code backupError;
		const bool_t backedUp = std::filesystem::copy_file(
			destructionPath,
			destructionRollback,
			std::filesystem::copy_options::none,
			backupError);

		if (!backedUp || backupError)
		{
			Remove_PairArtifact(destructionStage);
			Remove_PairArtifact(simulationStage);
			Remove_PairArtifact(destructionRollback);
			outStatus = "Could not back up world destruction destination";
			return false;
		}
	}

	/* The first destination needs a rollback copy. The second destination is
	   still byte-exact until its single final replace succeeds, so a no-share
	   lock on it can fail closed without opening or copying that canonical. */
	if (!Commit_TemporaryFile(destructionPath, destructionStage))
	{
		Remove_PairArtifact(destructionStage);
		Remove_PairArtifact(simulationStage);
		Remove_PairArtifact(destructionRollback);
		outStatus = "World destruction pair commit failed";
		return false;
	}

	if (!Commit_TemporaryFile(simulationPath, simulationStage))
	{
		bool_t rollbackSucceeded = false;

		if (destructionExisted)
		{
			rollbackSucceeded = Commit_TemporaryFile(destructionPath, destructionRollback);
		}
		else
		{
			error_code rollbackError;
			rollbackSucceeded = std::filesystem::remove(destructionPath, rollbackError) && !rollbackError;
		}

		Remove_PairArtifact(destructionStage);
		Remove_PairArtifact(simulationStage);

		if (rollbackSucceeded)
		{
			Remove_PairArtifact(destructionRollback);
			outStatus = "Destruction simulation pair commit failed; "
						"original documents restored";
		}
		else
		{
			outStatus = "Destruction simulation pair commit failed and world "
						"destruction rollback failed; rollback sidecar retained";
		}

		return false;
	}

	Remove_PairArtifact(destructionRollback);
	outStatus = "Saved world destruction and simulations as one transaction";

	return true;
}

// m_Profiles를 비우고 m_isDirty 값을 false로 되돌린다.
void CDestructionSimulationDocument::Reset_Empty()
{
	m_Profiles.clear();
	m_isReady = true;
	m_isDirty = false;
}

// m_Profiles를 비우고 m_isDirty 값을 false로 되돌린다.
void CDestructionSimulationDocument::Clear()
{
	m_Profiles.clear();
	m_isReady = false;
	m_isDirty = false;
}

// m_isReady 조건이 꺼진 경우 false를 반환한다. profile를 m_Profiles의 끝에 추가한다. profile 항목을 m_Profiles 끝에 추가해 수집한 순서를 보존한다.
bool_t CDestructionSimulationDocument::Add_Profile(const DESTRUCTION_SIMULATION_PROFILE& profile, string& outStatus)
{
	if (!m_isReady)
	{
		outStatus = "Destruction simulation document is not ready";
		return false;
	}

	if (m_Profiles.size() >= MAX_PROFILE_COUNT)
	{
		outStatus = "Destruction simulation profile count is at its limit";
		return false;
	}

	if (nullptr != Find_Profile(profile.profileId))
	{
		outStatus = "Duplicate destruction simulation profile: " + profile.profileId;
		return false;
	}

	// 판단 1. m_Profiles.push_back도 profile를 사용하므로 먼저 Validate_Profile의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_Profile(profile, outStatus))
	{
		return false;
	}

	m_Profiles.push_back(profile);
	m_isDirty = true;
	outStatus = "Added destruction simulation profile: " + profile.profileId;

	return true;
}

// profileId로 기존 파괴 시뮬레이션 프로필을 찾아 수정하고 결과를 상태 문구에 기록한다.
bool_t CDestructionSimulationDocument::Update_Profile(const DESTRUCTION_SIMULATION_PROFILE& profile, string& outStatus)
{
	DESTRUCTION_SIMULATION_PROFILE* destination = Find_Profile(profile.profileId);

	if (nullptr == destination)
	{
		outStatus = "Destruction simulation profile is unknown: " + profile.profileId;
		return false;
	}

	// 판단 1. m_isDirty 갱신에 필요한 profile의 조건을 먼저 확인한다. !Validate_Profile(profile, outStatus)인 경우에는 false를
	// 반환한다.
	if (!Validate_Profile(profile, outStatus))
	{
		return false;
	}

	*destination = profile;
	m_isDirty = true;
	outStatus = "Updated destruction simulation profile: " + profile.profileId;

	return true;
}

// 지정한 profileId를 문서의 프로필 목록에서 찾아 제거한다. 다른 프로필은 삭제 대상에 포함되지 않는다.
bool_t CDestructionSimulationDocument::Remove_Profile(const string& profileId, string& outStatus)
{
	const auto found = std::find_if(
		m_Profiles.begin(),
		m_Profiles.end(),
		[&profileId](const DESTRUCTION_SIMULATION_PROFILE& profile)
		{
			return profile.profileId == profileId;
		});

	// 판단 1. m_Profiles의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == m_Profiles.end())
	{
		outStatus = "Destruction simulation profile is unknown: " + profileId;
		return false;
	}

	m_Profiles.erase(found);
	m_isDirty = true;
	outStatus = "Removed destruction simulation profile: " + profileId;

	return true;
}

// m_isReady 조건이 꺼진 경우 또는 Is_StableId(groupId) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t CDestructionSimulationDocument::Remove_ProfilesForGroup(const string& groupId, string& outStatus)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!m_isReady || !Is_StableId(groupId))
	{
		outStatus = "Simulation group ID is invalid";
		return false;
	}

	const size_t previousCount = m_Profiles.size();

	m_Profiles.erase(
		std::remove_if(
			m_Profiles.begin(),
			m_Profiles.end(),
			[&groupId](const DESTRUCTION_SIMULATION_PROFILE& profile)
			{
				return profile.groupId == groupId;
			}),
		m_Profiles.end());

	const size_t removedCount = previousCount - m_Profiles.size();

	if (0u != removedCount)
	{
		m_isDirty = true;
	}

	outStatus = "Removed " + std::to_string(removedCount) + " simulation profiles for " + groupId;

	return true;
}

// profileId를 먼저 확인하고 해당 프로필에 파괴 요소를 추가한다. 변경 상태에는 추가한 요소 ID를 기록한다.
bool_t CDestructionSimulationDocument::Add_Element(
	const string& profileId, const DESTRUCTION_SIMULATION_ELEMENT& element, string& outStatus)
{
	DESTRUCTION_SIMULATION_PROFILE* profile = Find_Profile(profileId);

	if (nullptr == profile || profile->Elements.size() >= MAX_ELEMENT_COUNT ||
		nullptr != Find_Element(profileId, element.elementId))
	{
		outStatus = "Destruction simulation element cannot be added";
		return false;
	}

	DESTRUCTION_SIMULATION_PROFILE staged = *profile;
	staged.Elements.push_back(element);

	// 판단 1. m_isDirty 갱신에 필요한 staged의 조건을 먼저 확인한다. !Validate_Profile(staged, outStatus)인 경우에는 false를
	// 반환한다.
	if (!Validate_Profile(staged, outStatus))
	{
		return false;
	}

	*profile = std::move(staged);
	m_isDirty = true;
	outStatus = "Added destruction simulation element: " + element.elementId;

	return true;
}

// profile가 null인 경우 false를 반환한다. true 값을 m_isDirty에 기록한다. 입력 profileId를 Find_Profile에 전달한다.
bool_t CDestructionSimulationDocument::Update_Element(
	const string& profileId, const DESTRUCTION_SIMULATION_ELEMENT& element, string& outStatus)
{
	DESTRUCTION_SIMULATION_PROFILE* profile = Find_Profile(profileId);

	if (nullptr == profile)
	{
		outStatus = "Destruction simulation profile is unknown: " + profileId;
		return false;
	}

	DESTRUCTION_SIMULATION_PROFILE staged = *profile;
	const auto found = std::find_if(
		staged.Elements.begin(),
		staged.Elements.end(),
		[&element](const DESTRUCTION_SIMULATION_ELEMENT& candidate)
		{
			return candidate.elementId == element.elementId;
		});

	// 판단 1. staged.Elements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == staged.Elements.end())
	{
		outStatus = "Destruction simulation element is unknown: " + element.elementId;
		return false;
	}

	*found = element;

	if (!Validate_Profile(staged, outStatus))
	{
		return false;
	}

	*profile = std::move(staged);
	m_isDirty = true;
	outStatus = "Updated destruction simulation element: " + element.elementId;

	return true;
}

// profileId로 범위를 정한 뒤 elementId에 해당하는 파괴 요소를 제거하고 결과를 기록한다.
bool_t CDestructionSimulationDocument::Remove_Element(
	const string& profileId, const string& elementId, string& outStatus)
{
	DESTRUCTION_SIMULATION_PROFILE* profile = Find_Profile(profileId);

	// 판단 1. profile의 멤버 Elements에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == profile || profile->Elements.size() <= 1u)
	{
		outStatus = "A simulation profile must keep at least one element";
		return false;
	}

	const auto found = std::find_if(
		profile->Elements.begin(),
		profile->Elements.end(),
		[&elementId](const DESTRUCTION_SIMULATION_ELEMENT& element)
		{
			return element.elementId == elementId;
		});

	// 판단 2. profile->Elements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == profile->Elements.end())
	{
		outStatus = "Destruction simulation element is unknown: " + elementId;
		return false;
	}

	profile->Elements.erase(found);
	m_isDirty = true;
	outStatus = "Removed destruction simulation element: " + elementId;

	return true;
}

// m_Profiles에서 profileId 값이 profileId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::DESTRUCTION_SIMULATION_PROFILE* CDestructionSimulationDocument::Find_Profile(
	const string& profileId) const
{
	const auto found = std::find_if(
		m_Profiles.begin(),
		m_Profiles.end(),
		[&profileId](const DESTRUCTION_SIMULATION_PROFILE& profile)
		{
			return profile.profileId == profileId;
		});

	return found == m_Profiles.end() ? nullptr : &*found;
}

// m_Profiles에서 profileId 값이 profileId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
Client::DESTRUCTION_SIMULATION_PROFILE* CDestructionSimulationDocument::Find_Profile(const string& profileId)
{
	const auto found = std::find_if(
		m_Profiles.begin(),
		m_Profiles.end(),
		[&profileId](const DESTRUCTION_SIMULATION_PROFILE& profile)
		{
			return profile.profileId == profileId;
		});

	return found == m_Profiles.end() ? nullptr : &*found;
}

// 호출 위치 · CDestructionSimulationDocument::Add_Element
// profile가 null인 경우 nullptr를 반환한다. 입력 profileId를 Find_Profile에 전달한다.
const Client::DESTRUCTION_SIMULATION_ELEMENT* CDestructionSimulationDocument::Find_Element(
	const string& profileId, const string& elementId) const
{
	const DESTRUCTION_SIMULATION_PROFILE* profile = Find_Profile(profileId);

	// 판단 1. profile의 멤버 Elements에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == profile)
	{
		return nullptr;
	}

	const auto found = std::find_if(
		profile->Elements.begin(),
		profile->Elements.end(),
		[&elementId](const DESTRUCTION_SIMULATION_ELEMENT& element)
		{
			return element.elementId == elementId;
		});

	return found == profile->Elements.end() ? nullptr : &*found;
}

void CDestructionSimulationDocument::Clear_Dirty()
{
	m_isDirty = false;
}

// value가 비어 있는 경우 또는 value.size() 값이 128u 초과인 경우 false를 반환한다.
bool_t CDestructionSimulationDocument::Is_StableId(const string& value)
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

// kind의 열거값을 문자열 표기로 바꾼다. 예를 들어 DESTRUCTION_SIMULATION_TRIGGER_KIND::IMMEDIATE은 "IMMEDIATE"에 대응한다.
// 호출 위치 · CDestructionSimulationDocument::Save
const char_t* CDestructionSimulationDocument::TriggerKind_ToString(const DESTRUCTION_SIMULATION_TRIGGER_KIND kind)
{
	switch (kind)
	{
	case DESTRUCTION_SIMULATION_TRIGGER_KIND::IMMEDIATE:
		return "IMMEDIATE";
	case DESTRUCTION_SIMULATION_TRIGGER_KIND::TIMELINE_TIME:
		return "TIMELINE_TIME";
	case DESTRUCTION_SIMULATION_TRIGGER_KIND::COLLISION_IMPACT:
		return "COLLISION_IMPACT";
	default:
		return "";
	}
}

// value의 "IMMEDIATE" 토큰을 DESTRUCTION_SIMULATION_TRIGGER_KIND::IMMEDIATE로 해석해 outKind에 기록한다.
bool_t CDestructionSimulationDocument::Try_ParseTriggerKind(
	const string& value, DESTRUCTION_SIMULATION_TRIGGER_KIND& outKind)
{
	// 판단 1. 즉시 실행, 타임라인 시각 도달, 충돌은 서로 다른 실행 조건이다. 문서 문자열이 지원하는 트리거로 해석된 경우에만 결과를 돌려준다.
	if ("IMMEDIATE" == value)
	{
		outKind = DESTRUCTION_SIMULATION_TRIGGER_KIND::IMMEDIATE;
	}
	else if ("TIMELINE_TIME" == value)
	{
		outKind = DESTRUCTION_SIMULATION_TRIGGER_KIND::TIMELINE_TIME;
	}
	else if ("COLLISION_IMPACT" == value)
	{
		outKind = DESTRUCTION_SIMULATION_TRIGGER_KIND::COLLISION_IMPACT;
	}
	else
	{
		return false;
	}

	return true;
}

// Is_StableId(profile.profileId) 검사를 통과하지 못한 경우 또는 Is_StableId(profile.groupId) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t CDestructionSimulationDocument::Validate_Profile(
	const DESTRUCTION_SIMULATION_PROFILE& profile, string& outStatus)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableId(profile.profileId) || !Is_StableId(profile.groupId))
	{
		outStatus = "Destruction simulation profile has an invalid stable ID";
		return false;
	}

	// 판단 2. profile.fDurationSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(profile.fDurationSeconds) || profile.fDurationSeconds < 1.f / 60.f ||
		profile.fDurationSeconds > MAX_DURATION_SECONDS)
	{
		outStatus = "Destruction simulation duration is out of range: " + profile.profileId;
		return false;
	}

	if (!std::isfinite(profile.fPreviewGroundHeight) || std::abs(profile.fPreviewGroundHeight) > MAX_ABSOLUTE_OFFSET ||
		!std::isfinite(profile.vPreviewGroundHalfExtents.x) || !std::isfinite(profile.vPreviewGroundHalfExtents.y) ||
		profile.vPreviewGroundHalfExtents.x <= 0.f || profile.vPreviewGroundHalfExtents.y <= 0.f ||
		profile.vPreviewGroundHalfExtents.x > MAX_GROUND_HALF_EXTENT ||
		profile.vPreviewGroundHalfExtents.y > MAX_GROUND_HALF_EXTENT)
	{
		outStatus = "Destruction simulation preview ground is invalid: " + profile.profileId;
		return false;
	}

	if (profile.Elements.empty() || profile.Elements.size() > MAX_ELEMENT_COUNT)
	{
		outStatus = "Destruction simulation profile needs 1.." + std::to_string(MAX_ELEMENT_COUNT) +
					" elements: " + profile.profileId;
		return false;
	}

	unordered_set<string> elementIds;
	unordered_set<uint64_t> projectedPlacementIds;

	for (const DESTRUCTION_SIMULATION_ELEMENT& element : profile.Elements)
	{
		// 판단 3. elementIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Is_StableId(element.elementId) || !elementIds.insert(element.elementId).second ||
			0u == element.sourceRuntimePlacementId ||
			!projectedPlacementIds.insert(element.sourceRuntimePlacementId).second)
		{
			outStatus = "Destruction simulation element has a duplicate or invalid "
						"identity: " +
						element.elementId;
			return false;
		}

		if (element.suppressionAliasPlacementIds.size() > MAX_ELEMENT_COUNT)
		{
			outStatus = "Destruction simulation suppression alias count is over "
						"limit: " +
						element.elementId;
			return false;
		}

		for (const uint64_t aliasPlacementId : element.suppressionAliasPlacementIds)
		{
			if (0u == aliasPlacementId || !projectedPlacementIds.insert(aliasPlacementId).second)
			{
				outStatus = "Destruction simulation suppression alias has a "
							"duplicate or invalid identity: " +
							element.elementId;
				return false;
			}
		}

		if (projectedPlacementIds.size() > MAX_ELEMENT_COUNT)
		{
			outStatus = "Destruction simulation projected member count is over "
						"limit: " +
						profile.profileId;
			return false;
		}

		if (!Is_FiniteFloat3(element.vSpawnOffset) || std::abs(element.vSpawnOffset.x) > MAX_ABSOLUTE_OFFSET ||
			std::abs(element.vSpawnOffset.y) > MAX_ABSOLUTE_OFFSET ||
			std::abs(element.vSpawnOffset.z) > MAX_ABSOLUTE_OFFSET || !Is_FiniteFloat3(element.vDirection))
		{
			outStatus = "Destruction simulation vector is invalid: " + element.elementId;
			return false;
		}

		const f32_t directionLength = std::sqrt(Length_Squared(element.vDirection));

		if (!std::isfinite(directionLength) || std::abs(directionLength - 1.f) > DIRECTION_LENGTH_TOLERANCE)
		{
			outStatus = "Destruction simulation direction must be normalized: " + element.elementId;
			return false;
		}

		if (!std::isfinite(element.fSpeedMetersPerSecond) || element.fSpeedMetersPerSecond < 0.f ||
			element.fSpeedMetersPerSecond > MAX_SPEED_METERS_PER_SECOND || !std::isfinite(element.fGravityScale) ||
			element.fGravityScale < 0.f || element.fGravityScale > MAX_GRAVITY_SCALE ||
			!std::isfinite(element.fLifetimeSeconds) || element.fLifetimeSeconds <= 0.f ||
			element.fLifetimeSeconds > profile.fDurationSeconds)
		{
			outStatus = "Destruction simulation scalar is out of range: " + element.elementId;
			return false;
		}

		if (DESTRUCTION_SIMULATION_TRIGGER_KIND::END == element.Trigger.eKind ||
			!std::isfinite(element.Trigger.fTimeSeconds) || element.Trigger.fTimeSeconds < 0.f ||
			element.Trigger.fTimeSeconds > profile.fDurationSeconds)
		{
			outStatus = "Destruction simulation trigger is invalid: " + element.elementId;
			return false;
		}

		const bool_t needsReceiver = DESTRUCTION_SIMULATION_TRIGGER_KIND::COLLISION_IMPACT == element.Trigger.eKind;

		if (needsReceiver == element.Trigger.receiverCollisionId.empty() ||
			(!element.Trigger.receiverCollisionId.empty() && !Is_StableId(element.Trigger.receiverCollisionId)))
		{
			outStatus = needsReceiver ? "COLLISION_IMPACT simulation element needs a receiver: " + element.elementId
									  : "Only COLLISION_IMPACT may set a receiver: " + element.elementId;
			return false;
		}

		if (DESTRUCTION_SIMULATION_TRIGGER_KIND::TIMELINE_TIME != element.Trigger.eKind &&
			0.f != element.Trigger.fTimeSeconds)
		{
			outStatus = "Only TIMELINE_TIME may set trigger time: " + element.elementId;
			return false;
		}

		if (DESTRUCTION_SIMULATION_TRIGGER_KIND::COLLISION_IMPACT != element.Trigger.eKind &&
			element.Trigger.fTimeSeconds + element.fLifetimeSeconds > profile.fDurationSeconds + 0.000001f)
		{
			outStatus = "Element lifetime exceeds the profile timeline: " + element.elementId;
			return false;
		}
	}

	return true;
}

// m_isReady 조건이 꺼진 경우 false를 반환한다. 입력 outStatus와 profile를 Validate_Profile에 전달한다.
bool_t CDestructionSimulationDocument::Validate_Document(string& outStatus) const
{
	if (!m_isReady)
	{
		outStatus = "Destruction simulation document is not ready";
		return false;
	}

	if (m_Profiles.size() > MAX_PROFILE_COUNT)
	{
		outStatus = "Destruction simulation profile count is over limit";
		return false;
	}

	unordered_set<string> profileIds;

	for (const DESTRUCTION_SIMULATION_PROFILE& profile : m_Profiles)
	{
		// 판단 1. profileIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!profileIds.insert(profile.profileId).second)
		{
			outStatus = "Duplicate destruction simulation profile: " + profile.profileId;
			return false;
		}

		if (!Validate_Profile(profile, outStatus))
		{
			return false;
		}
	}

	return true;
}
NS_END

#ifndef DESTRUCTION_SIMULATION_CODEC_ONLY
NS_BEGIN(Client)

bool_t CDestructionSimulationDocument::Create_DefaultForGroup(
	const DESTRUCTION_GROUP& group,
	const CDeployPropRuntime& deployRuntime,
	DESTRUCTION_SIMULATION_PROFILE& outProfile,
	string& outStatus)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableId(group.groupId) || group.memberPlacementIds.empty() ||
		group.memberPlacementIds.size() > MAX_ELEMENT_COUNT || !deployRuntime.Is_Loaded())
	{
		outStatus = "Default simulation requires a loaded, non-empty group";
		return false;
	}

	float3_t centre{};

	for (const uint64_t placementId : group.memberPlacementIds)
	{
		const DEPLOY_RUNTIME_ENTRY* entry = Find_Entry(deployRuntime, placementId);

		// 판단 2. entry의 멤버 placement에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == entry || nullptr == entry->object)
		{
			outStatus = "Default simulation member is not loaded: " + std::to_string(placementId);
			return false;
		}

		centre.x += entry->placement.position.x;
		centre.y += entry->placement.position.y;
		centre.z += entry->placement.position.z;
	}

	const f32_t inverseCount = 1.f / static_cast<f32_t>(group.memberPlacementIds.size());
	centre.x *= inverseCount;
	centre.y *= inverseCount;
	centre.z *= inverseCount;

	DESTRUCTION_SIMULATION_PROFILE staged;
	staged.profileId = group.groupId + ".preview";
	staged.groupId = group.groupId;
	staged.fDurationSeconds = 5.f;
	staged.isPreviewGroundEnabled = true;
	f32_t groundHeight = FLT_MAX;
	f32_t halfExtentX = 1.f;
	f32_t halfExtentZ = 1.f;
	staged.Elements.reserve(group.memberPlacementIds.size());

	// 판단 3. staged.Elements에 넣을 값은 group.memberPlacementIds의 각 항목에서 가져온다.
	for (const uint64_t placementId : group.memberPlacementIds)
	{
		const DEPLOY_RUNTIME_ENTRY* entry = Find_Entry(deployRuntime, placementId);
		float3_t boundsCentre{};
		float3_t boundsHalfExtents{};

		// 판단 3-1. entry의 멤버 placement에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == entry || nullptr == entry->object ||
			!entry->object->Get_WorldBounds(boundsCentre, boundsHalfExtents))
		{
			outStatus = "Default simulation needs baked model bounds: " + std::to_string(placementId);
			return false;
		}

		groundHeight = (std::min)(groundHeight, boundsCentre.y - boundsHalfExtents.y);
		halfExtentX = (std::max)(halfExtentX, std::abs(boundsCentre.x - centre.x) + boundsHalfExtents.x + 2.f);
		halfExtentZ = (std::max)(halfExtentZ, std::abs(boundsCentre.z - centre.z) + boundsHalfExtents.z + 2.f);

		float3_t direction = {entry->placement.position.x - centre.x, 0.35f, entry->placement.position.z - centre.z};
		const f32_t length = std::sqrt(Length_Squared(direction));

		// 판단 3-2. length가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(length) || length <= 0.000001f)
		{
			direction = {0.f, 1.f, 0.f};
		}
		else
		{
			direction.x /= length;
			direction.y /= length;
			direction.z /= length;
		}

		DESTRUCTION_SIMULATION_ELEMENT element;
		element.elementId = "debris." + std::to_string(placementId);
		element.sourceRuntimePlacementId = placementId;
		element.vDirection = direction;
		element.fSpeedMetersPerSecond = 8.f;
		element.fGravityScale = 1.f;
		element.fLifetimeSeconds = 4.f;
		element.Trigger.eKind = DESTRUCTION_SIMULATION_TRIGGER_KIND::TIMELINE_TIME;
		element.Trigger.fTimeSeconds = 0.25f;
		staged.Elements.push_back(std::move(element));
	}

	staged.fPreviewGroundHeight = groundHeight;
	staged.vPreviewGroundHalfExtents = {halfExtentX, halfExtentZ};

	if (!Validate_Profile(staged, outStatus))
	{
		return false;
	}

	outProfile = std::move(staged);
	outStatus = "Built default destruction simulation for " + group.groupId + ": " +
				std::to_string(outProfile.Elements.size()) + " elements";

	return true;
}

// m_isReady 조건이 꺼진 경우 false를 반환한다.
bool_t CDestructionSimulationDocument::Synchronize_Group(
	const DESTRUCTION_GROUP& group, const CDeployPropRuntime& deployRuntime, string& outStatus)
{
	if (!m_isReady)
	{
		outStatus = "Destruction simulation document is not ready";
		return false;
	}

	const bool_t hasMatchingProfile = std::any_of(
		m_Profiles.begin(),
		m_Profiles.end(),
		[&group](const DESTRUCTION_SIMULATION_PROFILE& profile)
		{
			return profile.groupId == group.groupId;
		});

	if (!hasMatchingProfile)
	{
		outStatus = "No simulation profile needs group synchronization";
		return true;
	}

	DESTRUCTION_SIMULATION_PROFILE defaults;

	if (!Create_DefaultForGroup(group, deployRuntime, defaults, outStatus))
	{
		return false;
	}

	CDestructionSimulationDocument staged = *this;
	bool_t changed = false;

	for (DESTRUCTION_SIMULATION_PROFILE& profile : staged.m_Profiles)
	{
		// 판단 1. 이번 순회의 ID 기준은 group이다. profile.groupId 값이 다르면 이 항목을 건너뛴다.
		if (profile.groupId != group.groupId)
		{
			continue;
		}

		const auto staleBegin = std::remove_if(
			profile.Elements.begin(),
			profile.Elements.end(),
			[&group](const DESTRUCTION_SIMULATION_ELEMENT& element)
			{
				return group.memberPlacementIds.end() == std::find(
															 group.memberPlacementIds.begin(),
															 group.memberPlacementIds.end(),
															 element.sourceRuntimePlacementId);
			});

		if (staleBegin != profile.Elements.end())
		{
			profile.Elements.erase(staleBegin, profile.Elements.end());
			changed = true;
		}

		for (DESTRUCTION_SIMULATION_ELEMENT& element : profile.Elements)
		{
			const auto staleAliasBegin = std::remove_if(
				element.suppressionAliasPlacementIds.begin(),
				element.suppressionAliasPlacementIds.end(),
				[&group](const uint64_t placementId)
				{
					return group.memberPlacementIds.end() ==
						   std::find(group.memberPlacementIds.begin(), group.memberPlacementIds.end(), placementId);
				});

			if (staleAliasBegin != element.suppressionAliasPlacementIds.end())
			{
				element.suppressionAliasPlacementIds.erase(staleAliasBegin, element.suppressionAliasPlacementIds.end());
				changed = true;
			}
		}

		unordered_set<uint64_t> projectedPlacementIds;

		for (const DESTRUCTION_SIMULATION_ELEMENT& element : profile.Elements)
		{
			projectedPlacementIds.insert(element.sourceRuntimePlacementId);
			projectedPlacementIds.insert(
				element.suppressionAliasPlacementIds.begin(),
				element.suppressionAliasPlacementIds.end());
		}

		// 판단 2. profile.Elements에 넣을 값은 defaults.Elements의 각 항목에서 가져온다.
		for (const DESTRUCTION_SIMULATION_ELEMENT& defaultElement : defaults.Elements)
		{
			if (projectedPlacementIds.end() != projectedPlacementIds.find(defaultElement.sourceRuntimePlacementId))
			{
				continue;
			}

			DESTRUCTION_SIMULATION_ELEMENT appended = defaultElement;
			const f32_t minimumLife = 1.f / 60.f;
			appended.Trigger.fTimeSeconds =
				(std::min)(appended.Trigger.fTimeSeconds, (std::max)(0.f, profile.fDurationSeconds - minimumLife));
			appended.fLifetimeSeconds =
				(std::min)(appended.fLifetimeSeconds, profile.fDurationSeconds - appended.Trigger.fTimeSeconds);
			profile.Elements.push_back(std::move(appended));
			projectedPlacementIds.insert(defaultElement.sourceRuntimePlacementId);
			changed = true;
		}

		if (!Validate_Profile(profile, outStatus))
		{
			return false;
		}
	}

	if (!staged.Validate_Document(outStatus))
	{
		return false;
	}

	if (changed)
	{
		m_Profiles = std::move(staged.m_Profiles);
		m_isDirty = true;
	}

	outStatus = changed ? "Synchronized simulation elements with destruction group " + group.groupId
						: "Simulation elements already match destruction group " + group.groupId;

	return true;
}

NS_END
#endif

NS_BEGIN(Client)
// m_isReady 조건이 꺼진 경우 또는 destructionDocument가 준비되지 않은 경우 false를 반환한다. destructionDocument.Find_Group에 profile.groupId를 인자로 전달한다.
bool_t CDestructionSimulationDocument::Validate_GroupReferences(
	const CWorldDestructionDocument& destructionDocument, string& outStatus) const
{
	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!m_isReady || !destructionDocument.Is_Ready())
	{
		outStatus = "Destruction documents are not ready for cross-validation";
		return false;
	}

	for (const DESTRUCTION_SIMULATION_PROFILE& profile : m_Profiles)
	{
		const DESTRUCTION_GROUP* group = destructionDocument.Find_Group(profile.groupId);

		// 판단 2. group의 멤버 memberPlacementIds에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == group)
		{
			outStatus = "Simulation profile references an unknown group: " + profile.groupId;
			return false;
		}

		unordered_set<uint64_t> projectedPlacementIds;

		for (const DESTRUCTION_SIMULATION_ELEMENT& element : profile.Elements)
		{
			projectedPlacementIds.insert(element.sourceRuntimePlacementId);
			projectedPlacementIds.insert(
				element.suppressionAliasPlacementIds.begin(),
				element.suppressionAliasPlacementIds.end());
		}

		if (projectedPlacementIds.size() != group->memberPlacementIds.size())
		{
			outStatus = "Simulation profile/member count mismatch: " + profile.profileId;
			return false;
		}

		for (const uint64_t placementId : group->memberPlacementIds)
		{
			if (projectedPlacementIds.end() == projectedPlacementIds.find(placementId))
			{
				outStatus = "Simulation profile is missing group member " + std::to_string(placementId) + ": " +
							profile.profileId;
				return false;
			}
		}
	}

	outStatus = "Destruction simulation group references are valid";

	return true;
}
NS_END
