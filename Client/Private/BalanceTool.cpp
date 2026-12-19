#include "ValtanPatternTree.h"
#include "Client_StdDefines.h"
#include "Loading_BossValtanAnimationBinding.h"

// 밸런스와 발탄 패턴 초안을 편집·검증하고 저장·게시 작업 및 서버 시험 명령을 연결한다.

#if !defined(LOSTARK_BALANCE_TOOL_CONTRACT_TEST)
#include "imgui.h"
#include "ToolProcessRunner.h"
#endif

#include "BalanceTool.h"
#include "BalanceTestPanel.h"
#include "Gameplay/BalanceNumericContract.h"
#include "DataJson.h"
#include "Loading_EffectCatalog.h"
#include "NetworkManager.h"
#include "ProjectDataRoot.h"
#include "ValtanPatternEffectCueAuthoring.h"
#include "ValtanPatternFlowDocument.h"
#include "ValtanTuningCommandService.h"
#if !defined(LOSTARK_BALANCE_TOOL_CONTRACT_TEST)
#include "ActorCatalog.h"
#include "CombatHUDViewModel.h"
#include "GameInstance.h"
#endif

#include <Windows.h>
#include <charconv>
#include <cctype>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <io.h>

using namespace LostArk::Shared;

static constexpr char VALTAN_GAMEPLAY_SOURCE_PATH[] = "Data/Valtan/Valtan.gameplay.json";
static constexpr char VALTAN_PRESENTATION_SOURCE_PATH[] = "Data/Valtan/Valtan.presentation.json";
static constexpr uint32_t VALTAN_CANONICAL_SAVE_LOCK_TIMEOUT_SECONDS = 30u;
static constexpr array<const char*, 8u> VALTAN_WARP_RUSH_STAGE_IDS = {
	"STEP_02", "STEP_03", "STEP_04", "STEP_05", "STEP_06", "STEP_07", "STEP_08", "STEP_09"};

// 호출 위치 · CBalanceTool::Reload
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
static bool ReadJson(const std::filesystem::path& relativePath, DATA_JSON_VALUE& output, string& status)
{
	const std::filesystem::path path = CProjectDataRoot::Resolve(relativePath);
	ifstream input(path, std::ios::binary);

	if (path.empty() || !input)
	{
		status = "Missing data document: " + relativePath.string();
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};

	return CDataJson::Parse(text, output, status) && output.Is_Object();
}

// 대표 호출 위치 · CBalanceTool::Reload (type에 DATA_JSON_TYPE::STRING 전달)
// value가 유효한 경우 그리고 value->Get_Type() 값이 type와 같은 경우 value를 반환한다. 그 밖에는 nullptr를 반환한다.
static const DATA_JSON_VALUE* Field(const DATA_JSON_VALUE& object, const char* name, const DATA_JSON_TYPE type)
{
	const DATA_JSON_VALUE* value = object.Find(name);

	return nullptr != value && value->Get_Type() == type ? value : nullptr;
}

// 대표 호출 위치 · CBalanceTool::Reload (output에 row.characterClass 전달)
// JSON 항목에서 문자열 값을 읽어 output에 기록한다.
static bool ReadString(const DATA_JSON_VALUE& object, const char* name, string& output)
{
	const DATA_JSON_VALUE* value = Field(object, name, DATA_JSON_TYPE::STRING);

	// 판단 1. value의 멤버 Get_String에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == value)
	{
		return false;
	}

	output = value->Get_String();

	return true;
}

// 대표 호출 위치 · CBalanceTool::Reload (output에 row.maximumHp 전달)
// JSON 항목에서 숫자 값을 읽어 output에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool ReadU32(const DATA_JSON_VALUE& object, const char* name, uint32_t& output)
{
	const DATA_JSON_VALUE* value = Field(object, name, DATA_JSON_TYPE::NUMBER);

	// 판단 1. value의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == value || !std::isfinite(value->Get_Number()) ||
		std::floor(value->Get_Number()) != value->Get_Number() || value->Get_Number() < 0.0 ||
		value->Get_Number() > static_cast<double>((numeric_limits<uint32_t>::max)()))
	{
		return false;
	}

	output = static_cast<uint32_t>(value->Get_Number());

	return true;
}

// 보스 저작값과 저장 스냅샷을 읽는다. JSON double의 정확 정수 범위만 U64로 옮기고 실패 시 출력을 보존한다.
// 대표 호출 위치 · CBalanceTool::Reload (output에 row.maximumHp 전달)
static bool Read_BossHp(const DATA_JSON_VALUE& object, const char* name, uint64_t& output)
{
	const DATA_JSON_VALUE* value = Field(object, name, DATA_JSON_TYPE::NUMBER);

	// 판단 1. value의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == value || !std::isfinite(value->Get_Number()) ||
		std::floor(value->Get_Number()) != value->Get_Number() || value->Get_Number() < 1.0 ||
		value->Get_Number() > static_cast<double>(LostArk::Shared::MAX_BOSS_HP))
	{
		return false;
	}

	output = static_cast<uint64_t>(value->Get_Number());

	return true;
}

// 대표 호출 위치 · CBalanceTool::Reload (output에 row.moveSpeed 전달)
// JSON 항목에서 숫자 값을 읽어 output에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool Read_Double(const DATA_JSON_VALUE& object, const char* name, double& output)
{
	const DATA_JSON_VALUE* value = Field(object, name, DATA_JSON_TYPE::NUMBER);

	// 판단 1. value의 멤버 Get_Number에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == value)
	{
		return false;
	}

	output = value->Get_Number();

	return std::isfinite(output);
}

// 대표 호출 위치 · Parse_ValtanPipelineResult (output에 output.ok 전달)
// value가 null인 경우 false를 반환한다. name로 지정한 JSON 값을 진릿값 형식으로 읽는다. 해석된 결과는 output에 기록한다.
static bool Read_Boolean(const DATA_JSON_VALUE& object, const char* name, bool& output)
{
	const DATA_JSON_VALUE* value = Field(object, name, DATA_JSON_TYPE::BOOLEAN);

	// 판단 1. value의 멤버 Get_Boolean에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == value)
	{
		return false;
	}

	output = value->Get_Boolean();

	return true;
}

// 대표 호출 위치 · CBalanceTool::Reload
// value가 JSON 객체가 아닌 경우 false를 반환한다. 입력 JSON 값을 객체 형식으로 읽는다.
static bool IsExactObject(
	const DATA_JSON_VALUE& value,
	const initializer_list<const char*> keys,
	const initializer_list<const char*> optionalKeys = {})
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Object())
	{
		return false;
	}

	const size_t expectedSize = keys.size() + static_cast<size_t>(std::count_if(
												  optionalKeys.begin(),
												  optionalKeys.end(),
												  [&value](const char* key)
												  {
													  return nullptr != value.Find(key);
												  }));

	if (value.Get_Object().size() != expectedSize)
	{
		return false;
	}

	return std::all_of(
		keys.begin(),
		keys.end(),
		[&value](const char* key)
		{
			return nullptr != value.Find(key);
		});
}

// 대표 호출 위치 · CBalanceTool::Reload
// root에서 "schema" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
static bool Has_SchemaVersion(const DATA_JSON_VALUE& root, const char* schema, const uint32_t version)
{
	string actualSchema;
	uint32_t actualVersion = 0u;

	return ReadString(root, "schema", actualSchema) && actualSchema == schema &&
		   ReadU32(root, "formatVersion", actualVersion) && actualVersion == version;
}

#if !defined(LOSTARK_BALANCE_TOOL_CONTRACT_TEST)
// 대표 호출 위치 · CBalanceTool::RenderBossEditor (value에 pattern.minimumHealthBar 전달)
// label 편집 컨트롤을 value에 연결한다. 반환값으로 이번 조작에서 값이 변경됐는지 알린다.
static bool Edit_U32(const char* label, uint32_t& value, const uint32_t minimum, const uint32_t maximum)
{
	const bool changed = ImGui::InputScalar(label, ImGuiDataType_U32, &value, nullptr, nullptr, "%u");
	value = (std::clamp)(value, minimum, maximum);

	return changed;
}

// 대표 호출 위치 · CBalanceTool::RenderBossEditor
// label 편집 컨트롤을 value에 연결한다. 반환값으로 이번 조작에서 값이 변경됐는지 알린다.
static bool Edit_Double(
	const char* label,
	double& value,
	const float speed,
	const double minimum,
	const double maximum,
	const char* format = "%.3f")
{
	const bool changed = ImGui::DragScalar(label, ImGuiDataType_Double, &value, speed, &minimum, &maximum, format);
	value = (std::clamp)(value, minimum, maximum);

	return changed;
}

// 호출 위치 · CBalanceTool::RenderValtanManagedPattern
// label 편집 컨트롤을 value에 연결한다. 반환값으로 이번 조작에서 값이 변경됐는지 알린다.
static bool Edit_Float(
	const char* label,
	float& value,
	const float speed,
	const float minimum,
	const float maximum,
	const char* format = "%.3f")
{
	const bool changed = ImGui::DragFloat(label, &value, speed, minimum, maximum, format);
	value = (std::clamp)(value, minimum, maximum);

	return changed;
}

// 호출 위치 · CBalanceTool::RenderValtanDecisionTrace (source에 trace.eSource 전달)
// 열거값을 SOURCE::NONE → "NONE", SOURCE::INTRO → "INTRO" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
static const char* Describe_ValtanDecisionSource(const LostArk::Shared::VALTAN_DECISION_TRACE_SOURCE source)
{
	using SOURCE = LostArk::Shared::VALTAN_DECISION_TRACE_SOURCE;

	// 판단 1. source의 각 값에 대응하는 문자열을 여기서 선택한다. SOURCE::NONE에는 "NONE"이 대응한다.
	switch (source)
	{
	case SOURCE::NONE:
		return "NONE";
	case SOURCE::INTRO:
		return "INTRO";
	case SOURCE::FORCED_HEALTH_BAR:
		return "FORCED_HEALTH_BAR";
	case SOURCE::FORCED_TEST:
		return "FORCED_TEST";
	case SOURCE::ORDERED:
		return "ORDERED";
	case SOURCE::WEIGHTED:
		return "WEIGHTED";
	case SOURCE::GLOBAL:
		return "GLOBAL";
	default:
		return "UNKNOWN";
	}
}

// 호출 위치 · CBalanceTool::RenderValtanDecisionTrace (result에 trace.eResult 전달)
// 열거값을 RESULT::SELECTED → "SELECTED", RESULT::WAITING_FOR_INTRO_RANGE → "WAITING_FOR_INTRO_RANGE" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
static const char* Describe_ValtanDecisionResult(const LostArk::Shared::VALTAN_DECISION_TRACE_RESULT result)
{
	using RESULT = LostArk::Shared::VALTAN_DECISION_TRACE_RESULT;

	// 판단 1. result의 각 값에 대응하는 문자열을 여기서 선택한다. RESULT::SELECTED에는 "SELECTED"이 대응한다.
	switch (result)
	{
	case RESULT::SELECTED:
		return "SELECTED";
	case RESULT::WAITING_FOR_INTRO_RANGE:
		return "WAITING_FOR_INTRO_RANGE";
	case RESULT::NO_ELIGIBLE_PATTERN:
		return "NO_ELIGIBLE_PATTERN";
	case RESULT::NO_VALID_TARGET:
		return "NO_VALID_TARGET";
	case RESULT::CATALOG_UNAVAILABLE:
		return "CATALOG_UNAVAILABLE";
	case RESULT::MECHANIC_RESET_REQUIRED:
		return "MECHANIC_RESET_REQUIRED";
	default:
		return "UNKNOWN";
	}
}

// 호출 위치 · CBalanceTool::RenderValtanDecisionTrace (result에 state.eLatestResponse 전달)
// 열거값을 RESULT::TRACE → "TRACE", RESULT::UNCHANGED → "UNCHANGED" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
static const char* Describe_ValtanDecisionQueryResult(const LostArk::Shared::VALTAN_DECISION_TRACE_QUERY_RESULT result)
{
	using RESULT = LostArk::Shared::VALTAN_DECISION_TRACE_QUERY_RESULT;

	// 판단 1. result의 각 값에 대응하는 문자열을 여기서 선택한다. RESULT::TRACE에는 "TRACE"이 대응한다.
	switch (result)
	{
	case RESULT::TRACE:
		return "TRACE";
	case RESULT::UNCHANGED:
		return "UNCHANGED";
	case RESULT::REJECTED_RELEASE_BUILD:
		return "REJECTED_RELEASE_BUILD";
	case RESULT::REJECTED_WRONG_WORLD:
		return "REJECTED_WRONG_WORLD";
	case RESULT::REJECTED_NO_BOSS:
		return "REJECTED_NO_BOSS";
	case RESULT::NO_TRACE:
		return "NO_TRACE";
	default:
		return "UNKNOWN";
	}
}

// 호출 위치 · CBalanceTool::RenderValtanDecisionTrace (mask에 candidate.iExclusionMask 전달)
// VALTAN_DECISION_TRACE_EXCLUDE_NONE 값이 mask와 같은 경우 "ELIGIBLE"를 반환한다.
static string Describe_ValtanDecisionExclusions(const uint32_t mask)
{
	// 판단 1. 서버는 후보 하나에 여러 제외 사유를 함께 보낸다. 비트가 모두 비었을 때만 ELIGIBLE을 표시하고, 켜진
	// 비트는 각각 붙여 거리와 재사용 대기가 동시에 걸린 경우도 보여 준다.
	if (VALTAN_DECISION_TRACE_EXCLUDE_NONE == mask)
	{
		return "ELIGIBLE";
	}

	string result;
	const auto append = [&result](const char* label)
	{
		if (!result.empty())
		{
			result += " | ";
		}

		result += label;
	};

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_WRONG_SELECTION_KIND))
	{
		append("WRONG_KIND");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_INTRO_ROW))
	{
		append("INTRO_ROW");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_NOT_IN_SELECTION_SET))
	{
		append("NOT_IN_SET");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_ARMOR_MISMATCH))
	{
		append("ARMOR");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_PHASE_REQUIREMENT))
	{
		append("PHASE_REQUIREMENT");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_PHASE_RANGE))
	{
		append("PHASE_RANGE");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_HEALTH_BAR_RANGE))
	{
		append("HEALTH_BAR");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_NO_TARGET))
	{
		append("NO_TARGET");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_BELOW_MINIMUM_RANGE))
	{
		append("BELOW_RANGE");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_ABOVE_MAXIMUM_RANGE))
	{
		append("ABOVE_RANGE");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_COOLDOWN))
	{
		append("COOLDOWN");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_SOFT_REPEAT_BLOCKED))
	{
		append("REPEAT_BLOCKED");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_SOFT_REPEAT_RELAXED))
	{
		append("REPEAT_RELAXED");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_DISABLED))
	{
		append("DISABLED");
	}

	if (0u != (mask & VALTAN_DECISION_TRACE_EXCLUDE_UNRESOLVED_DEFINITION))
	{
		append("UNRESOLVED");
	}

	return result;
}
#endif

// 대표 호출 위치 · CBalanceTool::Save (value에 p.characterClass 전달)
// value를 CDataJson::Escape로 이스케이프한 뒤 양쪽에 큰따옴표를 붙여 JSON 문자열 리터럴을 만든다.
static string Quote(const string& value)
{
	return "\"" + CDataJson::Escape(value) + "\"";
}

// BuildValtanDraftPatch는 편집한 트리와 처음 읽은 트리를 이 함수로 각각 직렬화한다.
// HEALTH_BAR_ROTATIONS에서 두 결과가 다를 때만 SET_BATTLE_PATTERNS 한 건을 저장 명령에 추가한다.
static string SerializeValtanBattlePatterns(const Client::VALTAN_PATTERN_TREE_VIEW& tree)
{
	// 판단 1. 일반 패턴 후보, 체력 구간, 기믹을 함께 보내야 한 패턴을 다른 역할로 옮기는 도중의 상태가 저장되지 않는다.
	ostringstream text;
	text << "{\"op\":\"SET_BATTLE_PATTERNS\",\"selectionSets\":[";

	for (size_t index = 0u; index < tree.SelectionSets.size(); ++index)
	{
		if (index)
		{
			text << ',';
		}

		const auto& set = tree.SelectionSets[index];
		text << "{\"selectionSetId\":" << Quote(set.strSelectionSetId) << ",\"patternIds\":[";

		for (size_t step = 0u; step < set.PatternIds.size(); ++step)
		{
			if (step)
			{
				text << ',';
			}

			text << Quote(set.PatternIds[step]);
		}

		text << "]}";
	}

	// 일반 패턴은 최대 줄을 포함하고 최소 줄을 제외한다. 경계를 공유하는 두 구간이 같은 줄에서 겹치지 않는다.
	text << "],\"selectionWindows\":[";

	for (size_t index = 0u; index < tree.SelectionWindows.size(); ++index)
	{
		if (index)
		{
			text << ',';
		}

		const auto& window = tree.SelectionWindows[index];
		text << "{\"windowId\":" << Quote(window.strWindowId)
			 << ",\"maximumHealthBarInclusive\":" << window.iMaximumHealthBarInclusive
			 << ",\"minimumHealthBarExclusive\":" << window.iMinimumHealthBarExclusive << '}';
	}

	// 기믹의 줄 수는 패턴 이름에서 추론하지 않는다. 예를 들어 VALTAN_ARENA_BREAK_109의 편집값이 115라면
	// 이 명령의 mechanics[].healthBar에 115를 쓴다. 저장 도구가 Valtan.gameplay.json의
	// decisionModel.mechanics[].trigger.healthBar로 옮기고, 생성된 Encounter에는 triggerHealthBar로 들어간다.
	text << "],\"mechanics\":[";

	for (size_t index = 0u; index < tree.Mechanics.size(); ++index)
	{
		if (index)
		{
			text << ',';
		}

		const auto& row = tree.Mechanics[index];
		text << "{\"mechanicId\":" << Quote(row.strMechanicId) << ",\"patternId\":" << Quote(row.strPatternId)
			 << ",\"healthBar\":" << row.iHealthBar << ",\"triggerOrder\":" << row.iTriggerOrder << '}';
	}

	text << "]}";

	return text.str();
}

// 대표 호출 위치 · CBalanceTool::Save (value에 p.moveSpeed 전달)
// 0.0 값을 value에 대응시켜 기록한다.
static string Format_JsonNumber(double value)
{
	// 판단 1. 같은 0을 저장할 때 부호 때문에 JSON이 달라지지 않도록 -0.0도 0.0으로 쓴다. 숫자를 버퍼로 변환할
	// 수 없을 때의 출력도 유효한 JSON 숫자 0이다.
	if (0.0 == value)
	{
		value = 0.0;
	}

	char buffer[64]{};
	const auto converted = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general);

	if (std::errc{} != converted.ec)
	{
		return "0";
	}

	return string(buffer, converted.ptr);
}

// 대표 호출 위치 · CBalanceTool::RunValtanDraftCommand (text에 pOwnerDrafts->effectV2ReadSetBytes 전달)
// 해당 검증에서 처리를 중단할 때 status에 “Could not open balance staging file.”를 기록하고 해당 요청을 종료한다.
static bool DurableWrite(const std::filesystem::path& path, const string& text, string& status)
{
	FILE* file = nullptr;

	if (0 != _wfopen_s(&file, path.c_str(), L"wb") || nullptr == file)
	{
		status = "Could not open balance staging file.";
		return false;
	}

	const bool wrote = text.size() == fwrite(text.data(), 1u, text.size(), file);
	const bool flushed = 0 == fflush(file) && 0 == _commit(_fileno(file));
	const bool closed = 0 == fclose(file);

	// 판단 1. 원본 교체에 쓸 임시 파일이므로 전체 바이트 쓰기, 디스크 반영, 닫기가 모두 성공해야 한다. 하나라도
	// 실패하면 불완전한 파일을 지운다.
	if (!wrote || !flushed || !closed)
	{
		error_code error;
		std::filesystem::remove(path, error);
		status = "Could not durably write balance staging file.";
		return false;
	}

	return true;
}

// 호출 위치 · CBalanceTool::Save
// text를 JSON 값 root으로 해석한다. 해석 오류는 status에 전달한다.
static bool Parse_StagedJson(const std::filesystem::path& path, string& status)
{
	ifstream input(path, std::ios::binary);

	if (!input)
	{
		status = "Balance staging file disappeared.";
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	DATA_JSON_VALUE root;

	return CDataJson::Parse(text, root, status) && root.Is_Object();
}

// 대표 호출 위치 · CBalanceTool::Reload (반환값을 bytes에 저장)
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
static string ReadTextFile(const std::filesystem::path& path)
{
	ifstream input(path, std::ios::binary);

	if (!input)
	{
		return {};
	}

	return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

// 대표 호출 위치 · SummarizePipelineOutput (반환값을 trimmed에 저장)
// 앞뒤의 공백 문자를 찾아 실제 내용 범위만 잘라 반환한다.
static string Trim_Whitespace(string value)
{
	const auto isWhitespace = [](const unsigned char character)
	{
		return 0 != std::isspace(character);
	};
	const auto begin = std::find_if_not(value.begin(), value.end(), isWhitespace);
	const auto end = std::find_if_not(value.rbegin(), value.rend(), isWhitespace).base();

	return begin < end ? string(begin, end) : string{};
}

// 대표 호출 위치 · CBalanceTool::Update_ValtanSaveJob (반환값을 raw에 저장)
// 캡처한 파이프라인 출력의 앞뒤 공백과 줄 구분을 정리해 상태 표시에 쓸 한 줄 요약을 만든다.
static string SummarizePipelineOutput(const string& captured)
{
	const string trimmed = Trim_Whitespace(captured);
	string flattened;
	flattened.reserve((std::min)(trimmed.size(), size_t{1200u}));
	bool previousWhitespace = false;

	// 판단 1. flattened에 넣을 값은 trimmed의 각 항목에서 가져온다.
	for (const unsigned char character : trimmed)
	{
		const bool whitespace = 0 != std::isspace(character);

		if (whitespace)
		{
			if (!previousWhitespace)
			{
				flattened.push_back(' ');
			}
		}
		else
		{
			flattened.push_back(static_cast<char>(character));
		}

		previousWhitespace = whitespace;

		if (flattened.size() >= 1200u)
		{
			flattened += " ...";
			break;
		}
	}

	return flattened;
}

// 대표 호출 위치 · CBalanceTool::Update_ValtanSaveJob (value에 result.sourceRevision 전달)
// SHA-256 문자열이 64자리인지 확인하고 각 문자가 허용된 16진수 표기인지 검사한다.
static bool IsLowerSha256(const string& value)
{
	return 64u == value.size() && std::all_of(
									  value.begin(),
									  value.end(),
									  [](const unsigned char character)
									  {
										  return (character >= '0' && character <= '9') ||
												 (character >= 'a' && character <= 'f');
									  });
}

// 호출 위치 · Is_PathInsideOrEqual
static bool EqualPathComponent(const std::filesystem::path& left, const std::filesystem::path& right)
{
	const wstring leftValue = left.native();
	const wstring rightValue = right.native();

	// 판단 1. leftValue.size() 값이 rightValue.size()와 다른 경우 false를 반환한다.
	if (leftValue.size() != rightValue.size())
	{
		return false;
	}

	for (size_t index = 0u; index < leftValue.size(); ++index)
	{
		if (std::towlower(leftValue[index]) != std::towlower(rightValue[index]))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · Resolve_FixedValtanAuthoringPath
// 경로 구성요소를 루트부터 비교해 후보 경로가 기준 루트 자체이거나 그 하위에 있는지 확인한다.
static bool Is_PathInsideOrEqual(const std::filesystem::path& root, const std::filesystem::path& candidate)
{
	auto rootIterator = root.begin();
	auto candidateIterator = candidate.begin();

	// 판단 1. 루트와 같은 경로 또는 그 아래 경로만 허용한다. 이름이 같은 글자로 시작하는 형제 폴더를 허용하지 않도록
	// 디렉터리 성분을 하나씩 맞춘다.
	for (; rootIterator != root.end(); ++rootIterator, ++candidateIterator)
	{
		if (candidateIterator == candidate.end() || !EqualPathComponent(*rootIterator, *candidateIterator))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · CBalanceTool::QueryValtanSourceRevision
// candidate 값을 인자 output에 기록한다.
static bool Resolve_FixedValtanAuthoringPath(
	const std::filesystem::path& repositoryRoot,
	const std::filesystem::path& relativePath,
	std::filesystem::path& output,
	string& status)
{
	if (repositoryRoot.empty() || relativePath.empty() || relativePath.is_absolute() || relativePath.has_root_path())
	{
		status = "Saved Valtan authoring path is not a fixed repository-relative path.";
		return false;
	}

	for (const std::filesystem::path& component : relativePath)
	{
		if (component == L".." || component == L".")
		{
			status = "Saved Valtan authoring path contains a traversal component.";
			return false;
		}
	}

	error_code error;
	const std::filesystem::path canonicalRoot = std::filesystem::weakly_canonical(repositoryRoot, error);

	if (error || canonicalRoot.empty())
	{
		status = "Could not canonicalize the fixed repository root.";
		return false;
	}

	const DWORD rootAttributes = GetFileAttributesW(canonicalRoot.c_str());

	if (INVALID_FILE_ATTRIBUTES == rootAttributes || 0u != (rootAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
	{
		status = "The fixed repository root is missing or is a reparse point.";
		return false;
	}

	std::filesystem::path current = canonicalRoot;

	for (const std::filesystem::path& component : relativePath)
	{
		current /= component;

		const DWORD attributes = GetFileAttributesW(current.c_str());

		if (INVALID_FILE_ATTRIBUTES == attributes)
		{
			const DWORD pathError = GetLastError();

			if (ERROR_FILE_NOT_FOUND == pathError || ERROR_PATH_NOT_FOUND == pathError)
			{
				break;
			}

			status = "Could not inspect saved Valtan authoring path (Win32 " + std::to_string(pathError) + ").";
			return false;
		}

		if (0u != (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
		{
			status = "Saved Valtan authoring path crosses a symlink or reparse point.";
			return false;
		}
	}

	const std::filesystem::path candidate = std::filesystem::weakly_canonical(canonicalRoot / relativePath, error);

	// 판단 1. output 갱신에 필요한 candidate의 조건을 먼저 확인한다. error || candidate.empty() ||
	// !Is_PathInsideOrEqual(canonicalRoot, candidate)인 경우에는 false를 반환한다.
	if (error || candidate.empty() || !Is_PathInsideOrEqual(canonicalRoot, candidate))
	{
		status = "Saved Valtan authoring path escapes the fixed repository root.";
		return false;
	}

	output = candidate;

	return true;
}

// 호출 위치 · CBalanceTool::RestoreValtanSavedAuthoring
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
static bool Read_AbsoluteJsonObject(const std::filesystem::path& path, DATA_JSON_VALUE& output, string& status)
{
	ifstream input(path, std::ios::binary);

	if (!input)
	{
		status = "Missing saved Valtan authoring document: " + path.string();
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};

	// 판단 1. 파일을 열었더라도 발탄 저작 문서의 최상위 값은 객체여야 한다. 잘못된 JSON과 예상 밖의 루트 값을 이
	// 경로의 오류로 돌려주고, 파일을 못 연 경우와 구분한다.
	if (!CDataJson::Parse(text, output, status) || !output.Is_Object())
	{
		status = "Invalid saved Valtan authoring JSON at " + path.string() + ": " + status;
		return false;
	}

	return true;
}

// BalanceTool.cpp의 ParseValtanPipelineResult에서 applyClass·authoringRevision 필드에 값을 기록한다.
// BalanceTool.cpp의 CBalanceTool::QueryValtanSourceRevision에서 authoringRevision·diagnostic 값을 읽는다.
struct VALTAN_PIPELINE_RESULT final
{
	bool ok = false;
	string command;
	string sourceRevision;
	string repositorySourceRevision;
	string authoringRevision;
	string candidateRevision;
	string applyClass;
	string diagnostic;
	bool hasAuthoringRevisionField = false;
	bool hasApplyClassField = false;
	string gameplaySourceRevision;
	string presentationSourceRevision;
	bool hasSplitJoinValidatedField = false;
	bool splitJoinValidated = false;
	bool hasOperationCountField = false;
	uint32_t operationCount = 0u;
	bool hasArtifactCountField = false;
	uint32_t artifactCount = 0u;
	bool hasChangedCountField = false;
	uint32_t changedCount = 0u;
	bool hasRuntimeActivationField = false;
	string runtimeActivation;
};

// 대표 호출 위치 · CBalanceTool::Update_ValtanSaveJob
// text를 JSON 값 root으로 해석한다. 결과의 "sourceRevision", "candidateRevision" 필드를 확인한다.
static bool Parse_ValtanPipelineResult(const string& captured, VALTAN_PIPELINE_RESULT& output, string& status)
{
	DATA_JSON_VALUE root;
	const string text = Trim_Whitespace(captured);

	// 판단 1. Field도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, status) || !root.Is_Object() ||
		!Has_SchemaVersion(root, "lostark.valtan-tuning-command-result", 1u) ||
		!ReadString(root, "command", output.command) || !Read_Boolean(root, "ok", output.ok))
	{
		status = "Valtan pipeline returned a malformed structured result: " + status;
		return false;
	}

	const DATA_JSON_VALUE* sourceRevision = root.Find("sourceRevision");
	const DATA_JSON_VALUE* candidateRevision = root.Find("candidateRevision");
	const DATA_JSON_VALUE* payload = Field(root, "payload", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE* errors = Field(root, "errors", DATA_JSON_TYPE::ARRAY);

	// 판단 2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 sourceRevision의 JSON 형식을 먼저 확인한다.
	if (nullptr == sourceRevision || (!sourceRevision->Is_Null() && !sourceRevision->Is_String()) ||
		nullptr == candidateRevision || (!candidateRevision->Is_Null() && !candidateRevision->Is_String()) ||
		nullptr == payload || nullptr == errors)
	{
		status = "Valtan pipeline result fields are incomplete.";
		return false;
	}

	if (sourceRevision->Is_String())
	{
		output.sourceRevision = sourceRevision->Get_String();
	}

	if (candidateRevision->Is_String())
	{
		output.candidateRevision = candidateRevision->Get_String();
	}

	if (const DATA_JSON_VALUE* repositorySourceRevision = payload->Find("sourceManifestId");
		nullptr != repositorySourceRevision)
	{
		if (!repositorySourceRevision->Is_String() || !IsLowerSha256(repositorySourceRevision->Get_String()))
		{
			status = "Valtan pipeline repository source revision is invalid.";
			return false;
		}

		output.repositorySourceRevision = repositorySourceRevision->Get_String();
	}

	const DATA_JSON_VALUE* authoringRevision = payload->Find("authoringRevision");

	// 판단 3. authoringRevision의 참조를 얻은 경우에만 멤버 Is_String에 접근한다.
	if (nullptr != authoringRevision)
	{
		output.hasAuthoringRevisionField = true;

		// 판단 3-1. authoringRevision의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
		if (authoringRevision->Is_String())
		{
			output.authoringRevision = authoringRevision->Get_String();
		}
		else if (!authoringRevision->Is_Null())
		{
			status = "Valtan pipeline authoringRevision is neither null nor a string.";
			return false;
		}
	}

	const DATA_JSON_VALUE* applyClass = payload->Find("applyClass");

	if (nullptr != applyClass)
	{
		output.hasApplyClassField = true;

		if (!applyClass->Is_String())
		{
			status = "Valtan pipeline applyClass is not a string.";
			return false;
		}

		output.applyClass = applyClass->Get_String();

		if (output.applyClass != "HOT_RELOAD" && output.applyClass != "ENCOUNTER_RESET" &&
			output.applyClass != "SERVER_RESTART")
		{
			status = "Valtan pipeline applyClass is not recognized.";
			return false;
		}
	}

	if (output.command != "PUBLISH_CANDIDATE" && output.hasApplyClassField)
	{
		status = "Valtan pipeline returned applyClass for a non-publish command.";
		return false;
	}

	if (output.ok && output.command == "PUBLISH_CANDIDATE" && !output.hasApplyClassField)
	{
		status = "Valtan pipeline publish result is missing applyClass.";
		return false;
	}

	const DATA_JSON_VALUE* files = payload->Find("files");

	if (nullptr != files)
	{
		if (!files->Is_Array())
		{
			status = "Valtan pipeline source files field is not an array.";
			return false;
		}

		// 판단 4. files->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& file : files->Get_Array())
		{
			string path;
			string revision;

			// 판단 4-1. IsLowerSha256도 revision를 사용하므로 먼저 ReadString의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!file.Is_Object() || !ReadString(file, "path", path) || !ReadString(file, "sha256", revision))
			{
				status = "Valtan pipeline source file identity is malformed.";
				return false;
			}

			string* target = nullptr;

			if (path == VALTAN_GAMEPLAY_SOURCE_PATH)
			{
				target = &output.gameplaySourceRevision;
			}
			else if (path == VALTAN_PRESENTATION_SOURCE_PATH)
			{
				target = &output.presentationSourceRevision;
			}

			// 판단 4-2. target의 멤버 empty에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (nullptr == target)
			{
				continue;
			}

			if (!target->empty() || !IsLowerSha256(revision))
			{
				status = "Valtan split source identity is duplicated or invalid: " + path;
				return false;
			}

			*target = std::move(revision);
		}
	}

	const DATA_JSON_VALUE* splitJoinValidated = payload->Find("splitJoinValidated");

	if (nullptr != splitJoinValidated)
	{
		output.hasSplitJoinValidatedField = true;

		if (!splitJoinValidated->Is_Boolean())
		{
			status = "Valtan pipeline splitJoinValidated is not a boolean.";
			return false;
		}

		output.splitJoinValidated = splitJoinValidated->Get_Boolean();
	}

	const auto ReadOptionalCount = [&payload, &status](const char* const name, bool& hasField, uint32_t& value) -> bool
	{
		if (nullptr == payload->Find(name))
		{
			return true;
		}

		hasField = true;

		if (!ReadU32(*payload, name, value))
		{
			status = string("Valtan pipeline ") + name + " is not an unsigned 32-bit integer.";
			return false;
		}

		return true;
	};

	if (!ReadOptionalCount("operationCount", output.hasOperationCountField, output.operationCount) ||
		!ReadOptionalCount("artifactCount", output.hasArtifactCountField, output.artifactCount) ||
		!ReadOptionalCount("changedCount", output.hasChangedCountField, output.changedCount))
	{
		return false;
	}

	if (const DATA_JSON_VALUE* runtimeActivation = payload->Find("runtimeActivation"); nullptr != runtimeActivation)
	{
		output.hasRuntimeActivationField = true;

		if (!runtimeActivation->Is_String())
		{
			status = "Valtan pipeline runtimeActivation is not a string.";
			return false;
		}

		output.runtimeActivation = runtimeActivation->Get_String();
	}

	if (!errors->Get_Array().empty())
	{
		const DATA_JSON_VALUE& error = errors->Get_Array().front();
		string document;
		string path;
		string patternId;
		string stageId;
		string field;
		string errorCode;
		string message;

		ReadString(error, "document", document);
		ReadString(error, "path", path);
		ReadString(error, "patternId", patternId);
		ReadString(error, "stageId", stageId);
		ReadString(error, "field", field);
		ReadString(error, "errorCode", errorCode);
		ReadString(error, "message", message);
		output.diagnostic = errorCode + " | " + document;

		if (!path.empty())
		{
			output.diagnostic += " | " + path;
		}

		if (!patternId.empty())
		{
			output.diagnostic += " | " + patternId;
		}

		if (!stageId.empty())
		{
			output.diagnostic += "/" + stageId;
		}

		if (!field.empty())
		{
			output.diagnostic += " | " + field;
		}

		if (!message.empty())
		{
			output.diagnostic += " | " + message;
		}
	}

	status.clear();

	return true;
}

// BalanceTool.cpp의 CBalanceTool::Update_ValtanSaveJob에서 applyClass·candidateRevision 값을 읽는다.
struct VALTAN_SAVE_COMMAND_RESULT final
{
	bool ok = false;
	bool canonicalCommitted = false;
	string expectedSourceRevision;
	string sourceRevision;
	string candidateRevision;
	string applyClass;
	uint32_t changedCount = 0u;
	string failureClass;
	string diagnostic;
};

// 호출 위치 · CBalanceTool::Update_ValtanSaveJob (반환값을 parsed에 저장)
// text를 JSON 값 root으로 해석한다. 해석 오류는 status에 전달한다.
static bool Parse_ValtanSaveCommandResult(const string& captured, VALTAN_SAVE_COMMAND_RESULT& output, string& status)
{
	DATA_JSON_VALUE root;
	const string text = Trim_Whitespace(captured);

	// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	// 실패 조건 1. 자식 프로세스 출력이 JSON 객체이고 저장 영수증의 식별값을 읽을 수 있어야 한다.
	// 실패 조건 2. 상태·리비전·진단을 갖춘 실제 영수증이어야 비동기 저장 결과로 채택한다.
	if (!CDataJson::Parse(text, root, status) || !root.Is_Object() ||
		!IsExactObject(
			root,
			{"schema",
			 "formatVersion",
			 "ok",
			 "expectedSourceRevision",
			 "canonicalCommitted",
			 "sourceRevision",
			 "candidateRevision",
			 "applyClass",
			 "changedCount",
			 "failureClass",
			 "diagnostic"}) ||
		!Has_SchemaVersion(root, "lostark.valtan-authoring-save-job-result", 1u) ||
		!Read_Boolean(root, "ok", output.ok) || !Read_Boolean(root, "canonicalCommitted", output.canonicalCommitted) ||
		!ReadString(root, "expectedSourceRevision", output.expectedSourceRevision) ||
		!ReadString(root, "sourceRevision", output.sourceRevision) ||
		!ReadU32(root, "changedCount", output.changedCount) || !ReadString(root, "diagnostic", output.diagnostic))
	{
		status = "Valtan Save child returned a malformed durable receipt: " + status;
		return false;
	}

	const auto ReadNullableString = [&root, &status](const char* const name, string& value) -> bool
	{
		const DATA_JSON_VALUE* field = root.Find(name);

		// 판단 2. field의 멤버 Is_Null에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == field)
		{
			status = string("Valtan Save receipt is missing ") + name + ".";
			return false;
		}

		if (field->Is_Null())
		{
			value.clear();
			return true;
		}

		// 판단 3. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 field의 JSON 형식을 먼저 확인한다.
		if (!field->Is_String())
		{
			status = string("Valtan Save receipt field is invalid: ") + name + ".";
			return false;
		}

		value = field->Get_String();
		return true;
	};

	if (!ReadNullableString("candidateRevision", output.candidateRevision) ||
		!ReadNullableString("applyClass", output.applyClass) ||
		!ReadNullableString("failureClass", output.failureClass))
	{
		return false;
	}

	status.clear();

	return true;
}

// 대표 호출 위치 · CBalanceTool::BuildValtanDraftPatch (patternId에 pattern.strPatternId 전달)
// group->begin()에서 strPatternId 값이 patternId와 일치하는 항목을 찾는다.
static const VALTAN_PATTERN_VIEW* Find_ValtanPattern(const VALTAN_PATTERN_TREE_VIEW& tree, const string& patternId)
{
	// 판단 1. { &tree.Gimmicks, &tree.Rotation }의 항목이 조건을 만족하면 pattern.strPatternId == patternId을 돌려준다.
	// 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const auto* group : {&tree.Gimmicks, &tree.Rotation})
	{
		const auto found = std::find_if(
			group->begin(),
			group->end(),
			[&](const VALTAN_PATTERN_VIEW& pattern)
			{
				return pattern.strPatternId == patternId;
			});

		if (group->end() != found)
		{
			return &*found;
		}
	}

	return nullptr;
}

// 대표 호출 위치 · CBalanceTool::RenderLiveVerification (patternId에 boss.strPatternId 전달)
// group->begin()에서 strPatternId 값이 patternId와 일치하는 항목을 찾는다.
static VALTAN_PATTERN_VIEW* Find_ValtanPattern(VALTAN_PATTERN_TREE_VIEW& tree, const string& patternId)
{
	// 판단 1. { &tree.Gimmicks, &tree.Rotation }의 항목이 조건을 만족하면 pattern.strPatternId == patternId을 돌려준다.
	// 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (auto* group : {&tree.Gimmicks, &tree.Rotation})
	{
		const auto found = std::find_if(
			group->begin(),
			group->end(),
			[&](const VALTAN_PATTERN_VIEW& pattern)
			{
				return pattern.strPatternId == patternId;
			});

		if (group->end() != found)
		{
			return &*found;
		}
	}

	return nullptr;
}

// 대표 호출 위치 · CBalanceTool::RestoreValtanSavedAuthoring
// 패턴 트리의 기믹·일반 등 관리 그룹을 순회해 편집 대상 발탄 패턴 수를 센다.
static size_t Count_ManagedValtanPatterns(const VALTAN_PATTERN_TREE_VIEW& tree)
{
	size_t count = 0u;

	for (const auto* group : {&tree.Gimmicks, &tree.Rotation})
	{
		count += static_cast<size_t>(std::count_if(
			group->begin(),
			group->end(),
			[](const VALTAN_PATTERN_VIEW& pattern)
			{
				return pattern.bAuthoringMasterManaged;
			}));
	}

	return count;
}

// 대표 호출 위치 · CBalanceTool::BuildValtanDraftPatch (stageId에 currentStage.strStageId 전달)
// pattern.Stages에서 strStageId 값이 stageId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
static const VALTAN_STAGE_VIEW* Find_ValtanStage(const VALTAN_PATTERN_VIEW& pattern, const string& stageId)
{
	const auto found = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&](const VALTAN_STAGE_VIEW& stage)
		{
			return stage.strStageId == stageId;
		});

	return pattern.Stages.end() == found ? nullptr : &*found;
}

// 대표 호출 위치 · CBalanceTool::BuildValtanDraftPatch (stageId에 currentStage.strStageId 전달)
// pattern.Stages에서 strStageId 값이 stageId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
static VALTAN_STAGE_VIEW* Find_ValtanStage(VALTAN_PATTERN_VIEW& pattern, const string& stageId)
{
	const auto found = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&](const VALTAN_STAGE_VIEW& stage)
		{
			return stage.strStageId == stageId;
		});

	return pattern.Stages.end() == found ? nullptr : &*found;
}

// 대표 호출 위치 · CBalanceTool::BuildValtanDraftPatch (sourceStageId에 stage.strStageId 전달)
// pattern.Stages에서 strStageId 값이 sourceStageId와 일치하는 항목을 찾는다.
static bool Is_ForwardValtanStageActionTarget(
	const VALTAN_PATTERN_VIEW& pattern, const string& sourceStageId, const string& targetActionId)
{
	const auto source = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&sourceStageId](const VALTAN_STAGE_VIEW& stage)
		{
			return stage.strStageId == sourceStageId;
		});
	const auto target = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&targetActionId](const VALTAN_STAGE_VIEW& stage)
		{
			return stage.strActionId == targetActionId;
		});

	return source != pattern.Stages.end() && target != pattern.Stages.end() && target > source;
}

// 호출 위치 · CBalanceTool::Get_ValtanCombatObjectRingHitDraft
// stage.CombatObjectEffects에서 strCombatObjectArchetypeId 값이 archetypeId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
static const VALTAN_COMBAT_OBJECT_EFFECT_VIEW* Find_ValtanCombatObject(
	const VALTAN_STAGE_VIEW& stage, const string& archetypeId)
{
	const auto found = std::find_if(
		stage.CombatObjectEffects.begin(),
		stage.CombatObjectEffects.end(),
		[&](const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& object)
		{
			return object.strCombatObjectArchetypeId == archetypeId;
		});

	return stage.CombatObjectEffects.end() == found ? nullptr : &*found;
}

// 대표 호출 위치 · CBalanceTool::Set_ValtanCombatObjectRingHitDraft (archetypeId에 hit.combatObjectArchetypeId 전달)
// stage.CombatObjectEffects에서 strCombatObjectArchetypeId 값이 archetypeId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
static VALTAN_COMBAT_OBJECT_EFFECT_VIEW* Find_ValtanCombatObject(VALTAN_STAGE_VIEW& stage, const string& archetypeId)
{
	const auto found = std::find_if(
		stage.CombatObjectEffects.begin(),
		stage.CombatObjectEffects.end(),
		[&](const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& object)
		{
			return object.strCombatObjectArchetypeId == archetypeId;
		});

	return stage.CombatObjectEffects.end() == found ? nullptr : &*found;
}

// 호출 위치 · CBalanceTool::Get_ValtanCombatObjectRingHitDraft
// object.Hits에서 strHitId 값이 hitId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
static const VALTAN_COMBAT_OBJECT_HIT_VIEW* Find_ValtanCombatObjectHit(
	const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& object, const string& hitId)
{
	const auto found = std::find_if(
		object.Hits.begin(),
		object.Hits.end(),
		[&](const VALTAN_COMBAT_OBJECT_HIT_VIEW& hit)
		{
			return hit.strHitId == hitId;
		});

	return object.Hits.end() == found ? nullptr : &*found;
}

// 대표 호출 위치 · CBalanceTool::Set_ValtanCombatObjectImpactDraft (hitId에 hit.strHitId 전달)
// object.Hits에서 strHitId 값이 hitId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
static VALTAN_COMBAT_OBJECT_HIT_VIEW* Find_ValtanCombatObjectHit(
	VALTAN_COMBAT_OBJECT_EFFECT_VIEW& object, const string& hitId)
{
	const auto found = std::find_if(
		object.Hits.begin(),
		object.Hits.end(),
		[&](const VALTAN_COMBAT_OBJECT_HIT_VIEW& hit)
		{
			return hit.strHitId == hitId;
		});

	return object.Hits.end() == found ? nullptr : &*found;
}

// 대표 호출 위치 · CBalanceTool::Upsert_ValtanSummonDraft (value에 value.strCombatObjectArchetypeId 전달)
// value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool Is_ValtanStableAuthoringId(const string& value)
{
	return !value.empty() && value.size() <= 160u &&
		   std::all_of(
			   value.begin(),
			   value.end(),
			   [](const unsigned char ch)
			   {
				   return 0 != std::isalnum(ch) || '_' == ch || '.' == ch || '-' == ch;
			   });
}

// 대표 호출 위치 · CBalanceTool::Insert_ValtanManualStageAfter
// role가 "ACTIVE", "WINDUP", "GROGGY" 등의 허용 토큰 중 하나인지 확인한다.
static bool Is_ValtanManualStageRole(const string& role)
{
	return "ACTIVE" == role || "WINDUP" == role || "GROGGY" == role || "WAIT" == role;
}

// 호출 위치 · Is_ValtanManualStageTopologyLinear (patternId에 pattern.strPatternId 전달)
// patternId가 "VALTAN_TRASH_CATCH_IF", "VALTAN_TRASH_CATCH_SUCCESS", "VALTAN_TRASH_CATCH_FAIL" 허용 토큰 중 하나인지 확인한다.
static bool Is_ValtanSharedCaptureFragmentPatternId(const string& patternId)
{
	return "VALTAN_TRASH_CATCH_IF" == patternId || "VALTAN_TRASH_CATCH_SUCCESS" == patternId ||
		   "VALTAN_TRASH_CATCH_FAIL" == patternId;
}

static void Add_ValtanClosedFlagActions(VALTAN_STAGE_VIEW& stage, const string& flagId);

// 대표 호출 위치 · CBalanceTool::Remove_ValtanManualStage (stageId에 found->strStageId 전달)
// 반환할 stage의 strStageId에 stageId를 기록한다. strSequenceRole에는 stageRole를 대응시킨다.
static VALTAN_STAGE_VIEW Build_ValtanManualStage(
	const string& stageId, const string& actionId, const string& stageRole, const uint32_t durationMs)
{
	VALTAN_STAGE_VIEW stage;
	stage.strStageId = stageId;
	stage.strSequenceRole = stageRole;
	stage.strActionId = actionId;
	/* WAIT is an authoring semantic over the existing Server vocabulary: an
		   ACTIVE Stage with an explicit clock and no animation occurrence. */
	stage.strStageKind = "WAIT" == stageRole ? "ACTIVE" : stageRole;
	stage.iDurationMs = durationMs;
	stage.iAuthoringRepeatCount = 0u;
	stage.strAnimationEndPolicy = "NONE";
	stage.bSuppressAnimation = true;
	stage.strHitShape = "NONE";

	if ("GROGGY" == stageRole)
	{
		Add_ValtanClosedFlagActions(stage, "boss.flag.groggy");
	}

	return stage;
}

// 대표 호출 위치 · CBalanceTool::Move_ValtanManualStage
// Is_ValtanSharedCaptureFragmentPatternId(pattern.strPatternId) 검사를 통과한 경우 false를 반환한다.
static bool Is_ValtanManualStageTopologyLinear(const VALTAN_PATTERN_VIEW& pattern, string& status)
{
	if (!pattern.bManualServerTest || pattern.Stages.empty() ||
		pattern.strEntryActionId != pattern.Stages.front().strActionId)
	{
		status = "Manual Stage topology is not an admitted ordered default path: " + pattern.strPatternId + ".";
		return false;
	}

	if (Is_ValtanSharedCaptureFragmentPatternId(pattern.strPatternId))
	{
		status = "Manual Stage topology is owned by the VALTAN_TRASH parent graph, not its shared capture fragment: " +
				 pattern.strPatternId + ".";
		return false;
	}

	for (size_t index = 0u; index < pattern.Stages.size(); ++index)
	{
		const VALTAN_STAGE_VIEW& stage = pattern.Stages[index];
		const optional<string> expectedNext =
			index + 1u < pattern.Stages.size() ? optional<string>{pattern.Stages[index + 1u].strActionId} : nullopt;
		const auto Timeout = std::find_if(
			stage.Branches.begin(),
			stage.Branches.end(),
			[](const VALTAN_STAGE_BRANCH_VIEW& branch)
			{
				return "TIMEOUT" == branch.strOutcome;
			});

		// 판단 1. stage.Branches의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (Timeout == stage.Branches.end())
		{
			continue;
		}

		const bool counterOwnsTimeout =
			stage.CounterProxy.has_value() || stage.Branches.end() != std::find_if(
																		  stage.Branches.begin(),
																		  stage.Branches.end(),
																		  [](const VALTAN_STAGE_BRANCH_VIEW& branch)
																		  {
																			  return "COUNTER_HIT" == branch.strOutcome;
																		  });
		const auto timeoutTarget = !Timeout->strNextActionId.has_value()
									   ? pattern.Stages.end()
									   : std::find_if(
											 pattern.Stages.begin(),
											 pattern.Stages.end(),
											 [&Timeout](const VALTAN_STAGE_VIEW& candidate)
											 {
												 return candidate.strActionId == *Timeout->strNextActionId;
											 });

		if (std::find_if(
				std::next(Timeout),
				stage.Branches.end(),
				[](const VALTAN_STAGE_BRANCH_VIEW& branch)
				{
					return "TIMEOUT" == branch.strOutcome;
				}) != stage.Branches.end() ||
			(!counterOwnsTimeout && Timeout->strNextActionId != expectedNext) ||
			(counterOwnsTimeout && (pattern.Stages.end() == timeoutTarget ||
									static_cast<size_t>(timeoutTarget - pattern.Stages.begin()) <= index)))
		{
			status = "Manual Stage topology has an invalid linear/default or forward Counter TIMEOUT edge: " +
					 pattern.strPatternId + "/" + stage.strStageId + ".";
			return false;
		}
	}

	status.clear();

	return true;
}

// 대표 호출 위치 · CBalanceTool::Remove_ValtanManualStage
// branch.strOutcome가 "TIMEOUT"인 분기에서는 branch.strNextActionId에 nextAction를 기록한다.
static void Refresh_ValtanManualLinearTopology(VALTAN_PATTERN_VIEW& pattern)
{
	pattern.strEntryActionId = pattern.Stages.empty() ? string{} : pattern.Stages.front().strActionId;

	for (size_t index = 0u; index < pattern.Stages.size(); ++index)
	{
		const optional<string> nextAction =
			index + 1u < pattern.Stages.size() ? optional<string>{pattern.Stages[index + 1u].strActionId} : nullopt;

		// 판단 1. 단계를 재배열하면 일반 TIMEOUT은 새 목록의 다음 행동을 가리킨다. 카운터 프록시나 COUNTER_HIT
		// 분기가 있는 단계는 카운터와 짝이 되는 타임아웃 목적지를 유지한다.
		const bool counterOwnsTimeout =
			pattern.Stages[index].CounterProxy.has_value() ||
			pattern.Stages[index].Branches.end() != std::find_if(
														pattern.Stages[index].Branches.begin(),
														pattern.Stages[index].Branches.end(),
														[](const VALTAN_STAGE_BRANCH_VIEW& branch)
														{
															return "COUNTER_HIT" == branch.strOutcome;
														});

		for (VALTAN_STAGE_BRANCH_VIEW& branch : pattern.Stages[index].Branches)
		{
			if ("TIMEOUT" == branch.strOutcome && !counterOwnsTimeout)
			{
				branch.strNextActionId = nextAction;
			}
		}
	}
}

static int ValtanFlagContractState(const VALTAN_STAGE_VIEW& stage, string_view flagId);

// 대표 호출 위치 · CBalanceTool::Remove_ValtanManualStage
// 해당 검증에서 처리를 중단할 때 status에 “Stage removal requires a manual test Pattern.”를 기록하고 해당 요청을 종료한다.
static bool Can_RemoveValtanManualStage(
	const VALTAN_PATTERN_TREE_VIEW& tree,
	const VALTAN_PATTERN_VIEW& pattern,
	const VALTAN_STAGE_VIEW& stage,
	string& status)
{
	// 판단 1. strStageId 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
	if (!pattern.bManualServerTest || pattern.Stages.empty())
	{
		status = "Stage removal requires a manual test Pattern.";
		return false;
	}

	const bool referencedByBranch = std::any_of(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&stage](const VALTAN_STAGE_VIEW& owner)
		{
			const bool counterOwnsTimeout =
				owner.CounterProxy.has_value() || std::any_of(
													  owner.Branches.begin(),
													  owner.Branches.end(),
													  [](const auto& branch)
													  {
														  return "COUNTER_HIT" == branch.strOutcome;
													  });

			return std::any_of(
				owner.Branches.begin(),
				owner.Branches.end(),
				[&stage, counterOwnsTimeout](const VALTAN_STAGE_BRANCH_VIEW& branch)
				{
					return branch.strNextActionId.has_value() && *branch.strNextActionId == stage.strActionId &&
						   ("TIMEOUT" != branch.strOutcome || counterOwnsTimeout);
				});
		});
	const bool referencedByPattern =
		(pattern.ServerMotion.has_value() && pattern.ServerMotion->strTravelStageId == stage.strStageId) ||
		std::any_of(
			pattern.Reactions.begin(),
			pattern.Reactions.end(),
			[&stage](const auto& row)
			{
				return row.strStageId == stage.strStageId;
			}) ||
		std::any_of(
			pattern.WorldEventTriggerRefs.begin(),
			pattern.WorldEventTriggerRefs.end(),
			[&stage](const auto& row)
			{
				return row.strStageId == stage.strStageId;
			});
	const bool referencedByTree =
		std::any_of(
			tree.CounterReactionLayers.begin(),
			tree.CounterReactionLayers.end(),
			[&pattern, &stage](const auto& row)
			{
				return row.strOwnerPatternId == pattern.strPatternId && row.strOwnerStageId == stage.strStageId;
			}) ||
		std::any_of(
			tree.IndependentEffects.begin(),
			tree.IndependentEffects.end(),
			[&pattern, &stage](const auto& row)
			{
				return row.strOwnerPatternId == pattern.strPatternId && row.strOwnerStageId == stage.strStageId;
			});
	const bool ownsOnlyClosedGroggyFlag =
		"GROGGY" == stage.strStageKind && 1 == ValtanFlagContractState(stage, "boss.flag.groggy") &&
		2u == stage.Actions.size() &&
		std::all_of(
			stage.Actions.begin(),
			stage.Actions.end(),
			[](const auto& action)
			{
				return "SET_BOSS_FLAG" == action.strKind && "boss.flag.groggy" == action.strTargetId;
			});
	const bool ownsSharedGameplay = (!stage.Actions.empty() && !ownsOnlyClosedGroggyFlag) ||
									stage.CounterProxy.has_value() || stage.BossResponse.has_value() ||
									std::any_of(
										stage.Branches.begin(),
										stage.Branches.end(),
										[](const auto& branch)
										{
											return "TIMEOUT" != branch.strOutcome;
										}) ||
									!stage.CombatObjectEffects.empty() || !stage.IndependentEffectIds.empty();

	if (referencedByBranch || referencedByPattern || referencedByTree || ownsSharedGameplay)
	{
		status =
			"Stage Delete preserved the draft: " + pattern.strPatternId + "/" + stage.strStageId +
			" still owns or is referenced by a Counter, World, shared effect, or gameplay flag. Remove that explicit dependency first.";
		return false;
	}

	// Animation, Collider, local motion, Camera and V1 Effect belong to this
	// Stage. Removing their owner removes them together; intake stays intact
	// in the separate reference document. Sound and V2 use the UI transaction.
	return true;
}

// 대표 호출 위치 · CBalanceTool::Append_ValtanAnimationClip
// pattern.Stages.end() 값이 anchor와 같은 경우 false를 반환한다. 입력 pattern를 RefreshValtanManualLinearTopology에 전달한다.
static bool InsertValtanManualStageAfter(
	VALTAN_PATTERN_VIEW& pattern, const string& afterStageId, VALTAN_STAGE_VIEW stage, string& status)
{
	const auto anchor = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&afterStageId](const VALTAN_STAGE_VIEW& candidate)
		{
			return candidate.strStageId == afterStageId;
		});

	if (pattern.Stages.end() == anchor)
	{
		status = "Manual Stage insertion anchor is stale or missing: " + afterStageId + ".";
		return false;
	}

	pattern.Stages.insert(std::next(anchor), std::move(stage));
	Refresh_ValtanManualLinearTopology(pattern);

	return true;
}

// 대표 호출 위치 · CBalanceTool::Move_ValtanManualStage
// stageId 값이 anchorStageId와 같은 경우 false를 반환한다. 입력 pattern를 RefreshValtanManualLinearTopology에 전달한다.
static bool MoveValtanManualStage(
	VALTAN_PATTERN_VIEW& pattern,
	const string& stageId,
	const string& anchorStageId,
	const bool beforeAnchor,
	string& status)
{
	if (stageId == anchorStageId)
	{
		status = "Manual Stage move requires two different stable Stage IDs.";
		return false;
	}

	const auto stage = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&stageId](const VALTAN_STAGE_VIEW& candidate)
		{
			return candidate.strStageId == stageId;
		});
	const auto anchor = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&anchorStageId](const VALTAN_STAGE_VIEW& candidate)
		{
			return candidate.strStageId == anchorStageId;
		});

	// 판단 1. pattern.Stages의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (pattern.Stages.end() == stage || pattern.Stages.end() == anchor)
	{
		status = "Manual Stage move contains a stale Stage or anchor ID.";
		return false;
	}

	VALTAN_STAGE_VIEW moved = *stage;
	pattern.Stages.erase(stage);

	const auto relocatedAnchor = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&anchorStageId](const VALTAN_STAGE_VIEW& candidate)
		{
			return candidate.strStageId == anchorStageId;
		});
	auto destination = beforeAnchor ? relocatedAnchor : std::next(relocatedAnchor);
	pattern.Stages.insert(destination, std::move(moved));
	Refresh_ValtanManualLinearTopology(pattern);

	return true;
}

// 호출 위치 · CBalanceTool::BuildValtanDraftPatch
// loaded 값을 인자 baseline에 기록한다.
static bool Build_ValtanManualStageTopologyPatch(
	const VALTAN_PATTERN_TREE_VIEW& dependencyTree,
	const VALTAN_PATTERN_VIEW& current,
	const VALTAN_PATTERN_VIEW& loaded,
	vector<string>& preCounterOperations,
	vector<string>& postCounterOperations,
	VALTAN_PATTERN_VIEW& baseline,
	string& status)
{
	baseline = loaded;

	if (!current.bManualServerTest || !loaded.bManualServerTest || current.Stages.empty() ||
		current.Stages.size() > 64u)
	{
		status = "Manual Stage topology patch requires one admitted MANUAL_SERVER_TEST with 1..64 Stages.";
		return false;
	}

	/* Complex authored boss graphs may still be exposed as manual Server
		   tests even though their TIMEOUT edges are intentionally not one
		   linear Stage chain.  Animation/effect/sound-only Save must not try to
		   reinterpret that unchanged graph as a manual topology edit. */
	const bool stableTopology = current.Stages.size() == loaded.Stages.size() &&
								std::equal(
									current.Stages.begin(),
									current.Stages.end(),
									loaded.Stages.begin(),
									[](const VALTAN_STAGE_VIEW& currentStage, const VALTAN_STAGE_VIEW& loadedStage)
									{
										return currentStage.strStageId == loadedStage.strStageId &&
											   currentStage.strActionId == loadedStage.strActionId;
									});

	if (stableTopology)
	{
		status.clear();
		return true;
	}

	string topologyStatus;

	if (!Is_ValtanManualStageTopologyLinear(current, topologyStatus) ||
		!Is_ValtanManualStageTopologyLinear(loaded, topologyStatus))
	{
		status = "Manual Stage topology patch rejected before serialization: " + topologyStatus;
		return false;
	}

	unordered_set<string> currentStageIds;
	unordered_set<string> currentActionIds;

	for (const VALTAN_STAGE_VIEW& stage : current.Stages)
	{
		// 판단 1. currentStageIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Is_ValtanStableAuthoringId(stage.strStageId) || !Is_ValtanStableAuthoringId(stage.strActionId) ||
			!currentStageIds.insert(stage.strStageId).second || !currentActionIds.insert(stage.strActionId).second)
		{
			status = "Manual Stage topology contains an invalid or duplicate stable Stage/Action ID: " +
					 current.strPatternId + ".";
			return false;
		}
	}

	/* Add new identities while an admitted anchor is still present.  A later
		   MOVE operation restores the exact requested order, including a new
		   first Stage, without inventing an INSERT_BEFORE runtime vocabulary. */
	for (size_t index = 0u; index < current.Stages.size(); ++index)
	{
		const VALTAN_STAGE_VIEW& stage = current.Stages[index];

		if (nullptr != Find_ValtanStage(baseline, stage.strStageId))
		{
			continue;
		}

		string anchorStageId;

		for (size_t previous = index; previous > 0u; --previous)
		{
			const string& candidate = current.Stages[previous - 1u].strStageId;

			if (nullptr != Find_ValtanStage(baseline, candidate))
			{
				anchorStageId = candidate;
				break;
			}
		}

		if (anchorStageId.empty())
		{
			for (size_t next = index + 1u; next < current.Stages.size(); ++next)
			{
				const string& candidate = current.Stages[next].strStageId;

				if (nullptr != Find_ValtanStage(baseline, candidate))
				{
					anchorStageId = candidate;
					break;
				}
			}
		}

		if (anchorStageId.empty() && !baseline.Stages.empty())
		{
			anchorStageId = baseline.Stages.front().strStageId;
		}

		const string role = stage.strSequenceRole;

		if (anchorStageId.empty() || !Is_ValtanManualStageRole(role) ||
			("WAIT" == role && "ACTIVE" != stage.strStageKind) || stage.iDurationMs < 1u || stage.iDurationMs > 600000u)
		{
			status = "New manual Stage has no admitted insertion anchor or has an invalid role/clock: " +
					 current.strPatternId + "/" + stage.strStageId + ".";
			return false;
		}

		ostringstream operation;
		operation << "    { \"op\": \"INSERT_MANUAL_STAGE_AFTER\", "
					 "\"patternId\": "
				  << Quote(current.strPatternId) << ", \"afterStageId\": " << Quote(anchorStageId)
				  << ", \"stageId\": " << Quote(stage.strStageId) << ", \"actionId\": " << Quote(stage.strActionId)
				  << ", \"stageRole\": " << Quote(role) << ", \"durationMs\": " << stage.iDurationMs << " }";
		preCounterOperations.push_back(operation.str());

		if (!InsertValtanManualStageAfter(
				baseline,
				anchorStageId,
				Build_ValtanManualStage(stage.strStageId, stage.strActionId, role, stage.iDurationMs),
				status))
		{
			return false;
		}
	}

	// 판단 2. postCounterOperations에 넣을 값은 loaded.Stages의 각 항목에서 가져온다.
	for (const VALTAN_STAGE_VIEW& loadedStage : loaded.Stages)
	{
		if (nullptr != Find_ValtanStage(current, loadedStage.strStageId))
		{
			continue;
		}

		const VALTAN_STAGE_VIEW* const stagedStage = Find_ValtanStage(baseline, loadedStage.strStageId);

		if (nullptr == stagedStage || !Can_RemoveValtanManualStage(dependencyTree, current, *stagedStage, status))
		{
			return false;
		}

		ostringstream operation;
		operation << "    { \"op\": \"REMOVE_MANUAL_STAGE\", "
					 "\"patternId\": "
				  << Quote(current.strPatternId) << ", \"stageId\": " << Quote(loadedStage.strStageId) << " }";
		postCounterOperations.push_back(operation.str());
		std::erase_if(
			baseline.Stages,
			[&loadedStage](const VALTAN_STAGE_VIEW& candidate)
			{
				return candidate.strStageId == loadedStage.strStageId;
			});
		Refresh_ValtanManualLinearTopology(baseline);

		for (auto& remaining : baseline.Stages)
		{
			for (auto& occurrence : remaining.ClipOccurrences)
			{
				occurrence.strMappingBasis = "SOURCE_REVIEWED_DELTA";
			}
		}
	}

	for (size_t index = 0u; index < current.Stages.size(); ++index)
	{
		// 판단 3. index가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
		if (index < baseline.Stages.size() && baseline.Stages[index].strStageId == current.Stages[index].strStageId)
		{
			continue;
		}

		// 판단 4. index를 baseline.Stages의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
		if (index >= baseline.Stages.size())
		{
			status = "Manual Stage topology replay lost a stable Stage identity.";
			return false;
		}

		const string stageId = current.Stages[index].strStageId;
		const string anchorStageId = baseline.Stages[index].strStageId;
		ostringstream operation;
		operation << "    { \"op\": \"MOVE_MANUAL_STAGE\", "
					 "\"patternId\": "
				  << Quote(current.strPatternId) << ", \"stageId\": " << Quote(stageId)
				  << ", \"anchorStageId\": " << Quote(anchorStageId) << ", \"placement\": \"BEFORE\" }";
		postCounterOperations.push_back(operation.str());

		if (!MoveValtanManualStage(baseline, stageId, anchorStageId, true, status))
		{
			return false;
		}
	}

	// 실패 조건 1. 기준·현재 단계 수가 다르면 같은 토폴로지를 재현하지 못했다.
	// 실패 조건 2. 개수가 같아도 안정적인 단계 순서가 다르면 수동 편집을 재적용한 결과로 승인하지 않는다.
	if (baseline.Stages.size() != current.Stages.size() ||
		!std::equal(
			baseline.Stages.begin(),
			baseline.Stages.end(),
			current.Stages.begin(),
			[](const VALTAN_STAGE_VIEW& left, const VALTAN_STAGE_VIEW& right)
			{
				return left.strStageId == right.strStageId && left.strActionId == right.strActionId;
			}))
	{
		status = "Manual Stage topology replay did not converge to the current stable order.";
		return false;
	}

	return true;
}

// 대표 호출 위치 · CBalanceTool::Insert_ValtanStageCopyAfter (actionId에 copy.strActionId 전달)
// pattern.Stages에서 strActionId 값이 actionId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
static const VALTAN_STAGE_VIEW* Find_ValtanStageByAction(const VALTAN_PATTERN_VIEW& pattern, const string& actionId)
{
	const auto found = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&](const VALTAN_STAGE_VIEW& stage)
		{
			return stage.strActionId == actionId;
		});

	return pattern.Stages.end() == found ? nullptr : &*found;
}

// 대표 호출 위치 · CBalanceTool::RenderValtanManagedPattern (stageKind에 candidate.strStageKind 전달)
// stageKind가 "WINDUP", "GROGGY", "RECOVERY" 허용 토큰 중 하나인지 확인한다.
static bool Is_ValtanCounterSuccessStageKind(const string_view stageKind)
{
	return "WINDUP" == stageKind || "GROGGY" == stageKind || "RECOVERY" == stageKind;
}

// 대표 호출 위치 · CBalanceTool::Set_ValtanStageDraft (반환값을 counterFlagState에 저장)
// 0u 값이 total와 같은 경우 0을 반환한다.
static int ValtanFlagContractState(const VALTAN_STAGE_VIEW& stage, const string_view flagId)
{
	uint32_t total = 0u;
	uint32_t entered = 0u;
	uint32_t exited = 0u;

	for (const VALTAN_STAGE_ACTION_VIEW& action : stage.Actions)
	{
		// 판단 1. flagId와 action.strTargetId가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if ("SET_BOSS_FLAG" != action.strKind || flagId != action.strTargetId)
		{
			continue;
		}

		++total;

		if ("ENTER" == action.strTrigger && 1.f == action.fValue)
		{
			++entered;
		}

		if ("EXIT" == action.strTrigger && 0.f == action.fValue)
		{
			++exited;
		}
	}

	if (0u == total)
	{
		return 0;
	}

	return 2u == total && 1u == entered && 1u == exited ? 1 : -1;
}

// 대표 호출 위치 · CBalanceTool::BuildValtanDraftPatch
// 1u 값이 counterBranches.size()와 다른 경우 또는 1u 값이 timeoutBranches.size()와 다른 경우 false를 반환한다. output.enabled에 true 값을 기록한다. 입력 pattern를 FindValtanStageByAction에 전달한다.
static bool ReadValtanCounterWindow(
	const VALTAN_PATTERN_TREE_VIEW& tree,
	const VALTAN_PATTERN_VIEW& pattern,
	const VALTAN_STAGE_VIEW& stage,
	CBalanceTool::VALTAN_COUNTER_WINDOW_EDIT& output,
	string& status)
{
	output = {};
	vector<const VALTAN_STAGE_BRANCH_VIEW*> counterBranches;
	vector<const VALTAN_STAGE_BRANCH_VIEW*> timeoutBranches;

	// 판단 1. counterBranches에 넣을 값은 stage.Branches의 각 항목에서 가져온다.
	for (const VALTAN_STAGE_BRANCH_VIEW& branch : stage.Branches)
	{
		if ("COUNTER_HIT" == branch.strOutcome)
		{
			counterBranches.push_back(&branch);
		}

		if ("TIMEOUT" == branch.strOutcome)
		{
			timeoutBranches.push_back(&branch);
		}
	}

	const int counterState = ValtanFlagContractState(stage, "boss.flag.counterable");

	// 판단 2. counterBranches에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (counterBranches.empty())
	{
		if (0 != counterState)
		{
			status =
				"Counter draft has an unowned counterable flag: " + pattern.strPatternId + "/" + stage.strStageId + ".";
			return false;
		}

		if (stage.CounterProxy.has_value() &&
			(1u != timeoutBranches.size() || !timeoutBranches.front()->strNextActionId.has_value()))
		{
			status = "Dormant Counter draft must preserve exactly one typed TIMEOUT branch: " + pattern.strPatternId +
					 "/" + stage.strStageId + ".";
			return false;
		}

		if (1u == timeoutBranches.size() && timeoutBranches.front()->strNextActionId.has_value())
		{
			const VALTAN_STAGE_VIEW* const timeoutTarget =
				Find_ValtanStageByAction(pattern, *timeoutBranches.front()->strNextActionId);

			// 판단 2-1. timeoutTarget의 참조를 얻은 경우에만 멤버 strStageId에 접근한다.
			if (nullptr != timeoutTarget)
			{
				output.timeoutStageId = timeoutTarget->strStageId;
				output.timeoutActionId = timeoutTarget->strActionId;
			}
			else if (stage.CounterProxy.has_value())
			{
				status = "Dormant Counter TIMEOUT target is missing from the same Pattern: " + pattern.strPatternId +
						 "/" + stage.strStageId + ".";
				return false;
			}
		}

		return true;
	}

	if (1u != counterBranches.size() || 1u != timeoutBranches.size())
	{
		status = "Counter draft requires exactly one COUNTER_HIT and TIMEOUT branch: " + pattern.strPatternId + "/" +
				 stage.strStageId + ".";
		return false;
	}

	const VALTAN_STAGE_BRANCH_VIEW& counterBranch = *counterBranches.front();
	const VALTAN_STAGE_BRANCH_VIEW& timeoutBranch = *timeoutBranches.front();
	const bool counterUsesLocalSuccess =
		counterBranch.strNextActionId.has_value() && !counterBranch.strNextPatternId.has_value();
	const bool counterUsesPatternSuccess =
		!counterBranch.strNextActionId.has_value() && counterBranch.strNextPatternId.has_value();
	const bool validSourceKind =
		"WINDUP" == stage.strStageKind || ("ACTIVE" == stage.strStageKind && stage.CounterProxy.has_value() &&
										   "BOSS_FORWARD_ARC" == stage.CounterProxy->strKind);

	// 판단 3. timeoutBranch.strNextActionId가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (1 != counterState || !validSourceKind || counterUsesLocalSuccess == counterUsesPatternSuccess ||
		!timeoutBranch.strNextActionId.has_value() || timeoutBranch.strNextPatternId.has_value())
	{
		status =
			"Counter draft requires one paired typed window plus exactly one local/cross-Pattern COUNTER_HIT and local TIMEOUT branch: " +
			pattern.strPatternId + "/" + stage.strStageId + ".";
		return false;
	}

	const VALTAN_PATTERN_VIEW* targetPattern = &pattern;
	const VALTAN_STAGE_VIEW* target = nullptr;

	if (counterUsesLocalSuccess)
	{
		target = Find_ValtanStageByAction(pattern, *counterBranch.strNextActionId);
	}
	else
	{
		targetPattern = Find_ValtanPattern(tree, *counterBranch.strNextPatternId);

		if (nullptr != targetPattern && targetPattern != &pattern && !targetPattern->strEntryActionId.empty())
		{
			target = Find_ValtanStageByAction(*targetPattern, targetPattern->strEntryActionId);
		}
	}

	const VALTAN_STAGE_VIEW* timeoutTarget = Find_ValtanStageByAction(pattern, *timeoutBranch.strNextActionId);

	// 판단 4. target의 멤버 strStageKind에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == target || nullptr == timeoutTarget || !Is_ValtanCounterSuccessStageKind(target->strStageKind))
	{
		status =
			"Counter success/timeout must resolve to a typed local/cross-Pattern success and local timeout Stage: " +
			pattern.strPatternId + "/" + stage.strStageId + ".";
		return false;
	}

	const int groggyState = ValtanFlagContractState(*target, "boss.flag.groggy");

	if (("GROGGY" == target->strStageKind && 1 != groggyState) ||
		("GROGGY" != target->strStageKind && 0 != groggyState))
	{
		status = "Counter success target has an invalid conditional Groggy flag transition: " + pattern.strPatternId +
				 "/" + stage.strStageId + ".";
		return false;
	}

	output.enabled = true;
	output.successPatternId = counterUsesPatternSuccess ? targetPattern->strPatternId : string{};
	output.successStageId = target->strStageId;
	output.successActionId = target->strActionId;
	output.timeoutStageId = timeoutTarget->strStageId;
	output.timeoutActionId = timeoutTarget->strActionId;

	return true;
}

// 대표 호출 위치 · CBalanceTool::Move_ValtanManualStage
// 입력 tree와 pattern, source를 ReadValtanCounterWindow에 전달한다.
static bool Is_ValtanCounterTopologyFiniteForward(
	const VALTAN_PATTERN_TREE_VIEW& tree, const VALTAN_PATTERN_VIEW& pattern, string& status)
{
	for (size_t sourceIndex = 0u; sourceIndex < pattern.Stages.size(); ++sourceIndex)
	{
		const VALTAN_STAGE_VIEW& source = pattern.Stages[sourceIndex];
		CBalanceTool::VALTAN_COUNTER_WINDOW_EDIT counter;

		// 판단 1. std::find_if도 pattern를 사용하므로 먼저 ReadValtanCounterWindow의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!ReadValtanCounterWindow(tree, pattern, source, counter, status))
		{
			return false;
		}

		const auto IsLaterStage = [&](const string& targetStageId)
		{
			const auto target = std::find_if(
				pattern.Stages.begin(),
				pattern.Stages.end(),
				[&targetStageId](const VALTAN_STAGE_VIEW& candidate)
				{
					return candidate.strStageId == targetStageId;
				});

			return pattern.Stages.end() != target && static_cast<size_t>(target - pattern.Stages.begin()) > sourceIndex;
		};
		const bool dormantCounterTimeout = !counter.enabled && source.CounterProxy.has_value();

		if (!counter.enabled && !dormantCounterTimeout)
		{
			continue;
		}

		if ((counter.enabled && ((counter.successPatternId.empty() && !IsLaterStage(counter.successStageId)) ||
								 !IsLaterStage(counter.timeoutStageId))) ||
			(dormantCounterTimeout && !IsLaterStage(counter.timeoutStageId)))
		{
			status =
				"Counter topology rejected: local success/TIMEOUT targets must remain later same-Pattern Stages; a typed cross-Pattern success is validated by the canonical graph: " +
				pattern.strPatternId + "/" + source.strStageId + " -> " + counter.successStageId + " / " +
				counter.timeoutStageId + ".";
			return false;
		}
	}

	status.clear();

	return true;
}

// 대표 호출 위치 · CBalanceTool::Set_ValtanStageDraft
// stage.Actions에서 조건에 맞는 항목만 골라 제거하고 나머지 항목은 유지한다.
static void Remove_ValtanFlagActions(VALTAN_STAGE_VIEW& stage, const string_view flagId)
{
	std::erase_if(
		stage.Actions,
		[flagId](const VALTAN_STAGE_ACTION_VIEW& action)
		{
			return "SET_BOSS_FLAG" == action.strKind && flagId == action.strTargetId;
		});
}

// 대표 호출 위치 · CBalanceTool::Set_ValtanStageDraft
// 발탄 단계 진입·종료에서 전투 플래그를 닫는 행동을 구성해 해당 단계에 추가한다.
static void Add_ValtanClosedFlagActions(VALTAN_STAGE_VIEW& stage, const string& flagId)
{
	VALTAN_STAGE_ACTION_VIEW enter;
	enter.strTrigger = "ENTER";
	enter.strKind = "SET_BOSS_FLAG";
	enter.strTargetId = flagId;
	enter.fValue = 1.f;
	stage.Actions.push_back(std::move(enter));
	VALTAN_STAGE_ACTION_VIEW exit;
	exit.strTrigger = "EXIT";
	exit.strKind = "SET_BOSS_FLAG";
	exit.strTargetId = flagId;
	exit.fValue = 0.f;
	stage.Actions.push_back(std::move(exit));
}

// 호출 위치 · CollectValtanNonCounterActions
// 행동이 SET_BOSS_FLAG이고 카운터 가능 상태 등 카운터 소유 플래그를 다루는지 판정한다.
static bool Is_ValtanCounterOwnedAction(const VALTAN_STAGE_ACTION_VIEW& action)
{
	return "SET_BOSS_FLAG" == action.strKind &&
		   ("boss.flag.counterable" == action.strTargetId || "boss.flag.groggy" == action.strTargetId);
}

// 호출 위치 · CBalanceTool::BuildValtanDraftPatch (반환값을 actions에 저장)
// 단계의 행동 목록에서 카운터 전용 행동을 제외한 항목의 주소를 모은다.
static vector<const VALTAN_STAGE_ACTION_VIEW*> CollectValtanNonCounterActions(const VALTAN_STAGE_VIEW& stage)
{
	vector<const VALTAN_STAGE_ACTION_VIEW*> rows;

	// 판단 1. rows에 넣을 값은 stage.Actions의 각 항목에서 가져온다.
	for (const VALTAN_STAGE_ACTION_VIEW& action : stage.Actions)
	{
		if (!Is_ValtanCounterOwnedAction(action) && action.strKind != "SPAWN_COMBAT_OBJECT" &&
			action.strKind != "SPAWN_COMBAT_OBJECT_VOLLEY")
		{
			rows.push_back(&action);
		}
	}

	return rows;
}

// 호출 위치 · CBalanceTool::BuildValtanDraftPatch (반환값을 branches에 저장)
// 단계의 분기 목록에서 카운터 전용 분기를 제외한 항목의 주소를 모은다.
static vector<const VALTAN_STAGE_BRANCH_VIEW*> CollectValtanNonCounterBranches(
	const VALTAN_STAGE_VIEW& stage, const bool counterOwnsTimeout)
{
	vector<const VALTAN_STAGE_BRANCH_VIEW*> rows;

	// 판단 1. rows에 넣을 값은 stage.Branches의 각 항목에서 가져온다.
	for (const VALTAN_STAGE_BRANCH_VIEW& branch : stage.Branches)
	{
		if ("COUNTER_HIT" != branch.strOutcome && (!counterOwnsTimeout || "TIMEOUT" != branch.strOutcome))
		{
			rows.push_back(&branch);
		}
	}

	return rows;
}

// 호출 위치 · CBalanceTool::BuildValtanDraftPatch (left에 stage.CounterProxy 전달)
static bool EqualValtanCounterProxy(
	const optional<VALTAN_COUNTER_PROXY_VIEW>& left, const optional<VALTAN_COUNTER_PROXY_VIEW>& right)
{
	// 판단 1. left.has_value() 값이 right.has_value()와 다른 경우 false를 반환한다. left에 has_value를 전달한다.
	if (left.has_value() != right.has_value())
	{
		return false;
	}

	return !left.has_value() || (left->strSpace == right->strSpace && left->fForwardOffsetM == right->fForwardOffsetM &&
								 left->fRightOffsetM == right->fRightOffsetM && left->fRadiusM == right->fRadiusM);
}

// 호출 위치 · CBalanceTool::BuildValtanDraftPatch (left에 stage.Motion 전달)
static bool EqualValtanStageMotion(
	const optional<VALTAN_STAGE_MOTION_VIEW>& left, const optional<VALTAN_STAGE_MOTION_VIEW>& right)
{
	// 판단 1. left.has_value() 값이 right.has_value()와 다른 경우 false를 반환한다. left에 has_value를 전달한다.
	if (left.has_value() != right.has_value())
	{
		return false;
	}

	return !left.has_value() ||
		   (left->strKind == right->strKind && left->iRetargetDelayMs == right->iRetargetDelayMs &&
			left->fSpeedMps == right->fSpeedMps && left->fDistance == right->fDistance &&
			left->iCornerIndex == right->iCornerIndex && left->HalfExtentsM == right->HalfExtentsM);
}

// 대표 호출 위치 · CBalanceTool::Get_ValtanStageDraft
// 반환할 draft의 stageId에 stage.strStageId를 기록한다. actionId에는 stage.strActionId를 대응시킨다.
static CBalanceTool::PATTERN_STAGE_EDIT BuildValtanStageDraft(
	const VALTAN_PATTERN_VIEW& pattern, const VALTAN_STAGE_VIEW& stage)
{
	CBalanceTool::PATTERN_STAGE_EDIT draft{};
	draft.stageId = stage.strStageId;
	draft.actionId = stage.strActionId;
	draft.stageKind = stage.strStageKind;
	draft.durationMs = stage.iDurationMs;
	draft.hitShape = stage.strHitShape;
	draft.hitOuterRadius = stage.fHitOuterRadius;
	draft.hitInnerRadius = stage.fHitInnerRadius;
	draft.hitAngleDegrees = stage.fHitAngleDegrees;
	draft.hitLength = stage.fHitLength;
	draft.hitHalfWidth = stage.fHitHalfWidth;
	draft.hitCount = stage.iHitCount;
	draft.hitIntervalMs = stage.iHitIntervalMs;
	draft.hitDelayMs = stage.iHitDelayMs;
	draft.hitOffsetsMs = stage.HitOffsetsMs;
	draft.attackContacts = stage.AttackContacts;
	draft.hasHitAnchor = stage.bHasHitAnchor;
	draft.hitAnchorKind = stage.strHitAnchorKind;
	draft.hitAnchorForwardOffsetM = stage.fHitAnchorForwardOffsetM;
	draft.hitAnchorRightOffsetM = stage.fHitAnchorRightOffsetM;
	draft.hitAnchorYawOffsetDegrees = stage.fHitAnchorYawOffsetDegrees;
	draft.hasHitActivation = stage.bHasHitActivation;
	draft.hitActivationStartMs = stage.iHitActivationStartMs;
	draft.hitActivationLifetimeMs = stage.iHitActivationLifetimeMs;
	draft.damageProfileId = stage.strServerDamageProfileId;
	draft.pushRangeM = stage.fPushRangeM;
	draft.pushMs = stage.iPushMs;
	draft.knockdown = stage.bKnockdown;
	draft.downMs = stage.iDownMs;
	draft.playerResponse = stage.strPlayerResponse;
	draft.attachmentSlot = stage.strAttachmentSlot;
	draft.hasGripLocalOffset = stage.GripLocalOffset.has_value();

	if (stage.GripLocalOffset.has_value())
	{
		draft.gripForwardM = stage.GripLocalOffset->fForwardM;
		draft.gripUpM = stage.GripLocalOffset->fUpM;
		draft.gripRightM = stage.GripLocalOffset->fRightM;
	}

	if (stage.Motion.has_value())
	{
		draft.motionKind = stage.Motion->strKind;
		draft.portalRetargetDelayMs = stage.Motion->iRetargetDelayMs;
		draft.portalSpeedMps = stage.Motion->fSpeedMps;
		draft.portalDistanceM = stage.Motion->fDistance;
	}

	draft.aimTargetPolicy = stage.strAimTargetPolicy;
	draft.bHasAimEnd = stage.bHasAimEnd;
	draft.iAimEndMs = stage.iAimEndMs;
	draft.bHasAimResponseScale = stage.bHasAimResponseScale;
	draft.fAimResponseScale = stage.fAimResponseScale;
	draft.actions = stage.Actions;
	draft.productCues = stage.ProductCues;
	draft.animationEndPolicy = stage.strAnimationEndPolicy;
	draft.animationRepeatCount = stage.iAuthoringRepeatCount;

	// 판단 1. draft.animationSlots에 넣을 값은 stage.ClipOccurrences의 각 항목에서 가져온다.
	for (const VALTAN_CLIP_OCCURRENCE_VIEW& occurrence : stage.ClipOccurrences)
	{
		CBalanceTool::ANIMATION_SLOT_EDIT slot{};
		slot.clipOccurrenceId = occurrence.strClipOccurrenceId;
		slot.clip = occurrence.strClipName;
		slot.mappingBasis = occurrence.strMappingBasis;
		slot.sourceStartMs = occurrence.iSourceStartMs;
		slot.playMs = occurrence.iPlayMs;
		slot.playRate = occurrence.fPlayRate;
		slot.repeatUntilStageEnd = occurrence.bLoop;
		draft.animationSlots.push_back(std::move(slot));
	}

	const bool isWaitStage = "WAIT" == stage.strSequenceRole;
	draft.stageKindEditable = pattern.bManualServerTest && !isWaitStage;
	/* A promoted manual test owns a real Server Stage clock.  The
		   selection/range contract remains locked, but its existing clock and
		   presentation slots are the core Action Composition authoring unit. */
	draft.durationEditable = true;

	const bool hasCollider = "NONE" != stage.strHitShape;
	draft.colliderAddAdmitted = !isWaitStage && pattern.bManualServerTest && !hasCollider;
	draft.colliderTuneAdmitted = !isWaitStage && hasCollider && stage.AttackContacts.empty();
	draft.colliderRemoveAdmitted = !isWaitStage && pattern.bManualServerTest && hasCollider &&
								   stage.AttackContacts.empty() && "CAPTURE" != stage.strPlayerResponse;
	/* Compatibility for Animation Tool's existing in-place geometry editor.
		   It must never inherit Add/Remove authority from this mirror. */
	draft.hitEditable = draft.colliderTuneAdmitted;
	draft.portalRushMotionEditable = !isWaitStage && "VALTAN_WARP" == pattern.strPatternId &&
									 stage.Motion.has_value() && "PORTAL_TARGET_RUSH" == stage.Motion->strKind;
	/* Animation NONE is also the reversible result of deleting the last
		   canonical occurrence. Keep Sequence assignment available without
		   granting authority over the Stage's gameplay topology. */
	draft.animationEditable = !isWaitStage;

	return draft;
}

// 호출 위치 · CBalanceTool::Set_ValtanStageDraft 내부 람다
// clipOccurrenceId, clip, mappingBasis, sourceStartMs 등의 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
static bool EqualValtanAnimationSlot(
	const CBalanceTool::ANIMATION_SLOT_EDIT& left, const CBalanceTool::ANIMATION_SLOT_EDIT& right)
{
	return left.clipOccurrenceId == right.clipOccurrenceId && left.clip == right.clip &&
		   left.mappingBasis == right.mappingBasis && left.sourceStartMs == right.sourceStartMs &&
		   left.playMs == right.playMs && left.playRate == right.playRate &&
		   left.repeatUntilStageEnd == right.repeatUntilStageEnd;
}

// 호출 위치 · CBalanceTool::BuildValtanDraftPatch
static bool EqualValtanAnimation(const VALTAN_STAGE_VIEW& left, const VALTAN_STAGE_VIEW& right)
{
	// 판단 1. strAnimationEndPolicy, iAuthoringRepeatCount, bSuppressAnimation, strClipOccurrenceId 등의 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
	if (left.strAnimationEndPolicy != right.strAnimationEndPolicy ||
		left.iAuthoringRepeatCount != right.iAuthoringRepeatCount ||
		left.bSuppressAnimation != right.bSuppressAnimation ||
		left.ClipOccurrences.size() != right.ClipOccurrences.size())
	{
		return false;
	}

	for (size_t index = 0u; index < left.ClipOccurrences.size(); ++index)
	{
		const VALTAN_CLIP_OCCURRENCE_VIEW& a = left.ClipOccurrences[index];
		const VALTAN_CLIP_OCCURRENCE_VIEW& b = right.ClipOccurrences[index];

		if (a.strClipOccurrenceId != b.strClipOccurrenceId || a.strClipName != b.strClipName ||
			a.strMappingBasis != b.strMappingBasis || a.iSourceStartMs != b.iSourceStartMs || a.iPlayMs != b.iPlayMs ||
			a.fPlayRate != b.fPlayRate || a.bLoop != b.bLoop)
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CBalanceTool::Set_ValtanStageDraft
// strTrigger, strKind, strTargetId, fValue 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
static bool EqualValtanActionStableFields(const VALTAN_STAGE_ACTION_VIEW& left, const VALTAN_STAGE_ACTION_VIEW& right)
{
	return left.strTrigger == right.strTrigger && left.strKind == right.strKind &&
		   left.strTargetId == right.strTargetId && left.fValue == right.fValue;
}

// 대표 호출 위치 · CBalanceTool::Set_ValtanStageDraft
// strBindingId, strOccurrenceId, strPatternId, strStageId 등의 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
static bool EqualValtanCueExceptLocalYaw(
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& left, const VALTAN_PRODUCT_EFFECT_CUE_VIEW& right)
{
	return left.strBindingId == right.strBindingId && left.strOccurrenceId == right.strOccurrenceId &&
		   left.strPatternId == right.strPatternId && left.strStageId == right.strStageId &&
		   left.strActionId == right.strActionId && left.strClipOccurrenceId == right.strClipOccurrenceId &&
		   left.strEffectAssetId == right.strEffectAssetId && left.strV1EffectAssetId == right.strV1EffectAssetId &&
		   left.strAnchorSlotId == right.strAnchorSlotId && left.eFollowPolicy == right.eFollowPolicy &&
		   left.eStopPolicy == right.eStopPolicy && left.strFollowPolicy == right.strFollowPolicy &&
		   left.strStopPolicy == right.strStopPolicy && left.strRepeatPolicy == right.strRepeatPolicy &&
		   left.eScalePolicy == right.eScalePolicy && left.strScalePolicy == right.strScalePolicy &&
		   left.vWorldScale.x == right.vWorldScale.x && left.vWorldScale.y == right.vWorldScale.y &&
		   left.vWorldScale.z == right.vWorldScale.z && left.bHasExplicitScalePolicy == right.bHasExplicitScalePolicy &&
		   left.bUsesStageClock == right.bUsesStageClock && left.iStageOffsetMs == right.iStageOffsetMs &&
		   left.iSourceStartMs == right.iSourceStartMs && left.bHasPlaybackOffset == right.bHasPlaybackOffset &&
		   (!left.bHasPlaybackOffset || left.iPlaybackOffsetMs == right.iPlaybackOffsetMs) &&
		   left.iSourceEndMs == right.iSourceEndMs && left.iStageDurationMs == right.iStageDurationMs &&
		   left.bHasSourceEnd == right.bHasSourceEnd &&
		   left.LocalTransform.vPosition.x == right.LocalTransform.vPosition.x &&
		   left.LocalTransform.vPosition.y == right.LocalTransform.vPosition.y &&
		   left.LocalTransform.vPosition.z == right.LocalTransform.vPosition.z &&
		   left.LocalTransform.vRotationDegrees.x == right.LocalTransform.vRotationDegrees.x &&
		   left.LocalTransform.vRotationDegrees.z == right.LocalTransform.vRotationDegrees.z &&
		   left.LocalTransform.vScale.x == right.LocalTransform.vScale.x &&
		   left.LocalTransform.vScale.y == right.LocalTransform.vScale.y &&
		   left.LocalTransform.vScale.z == right.LocalTransform.vScale.z;
}

// 호출 위치 · CBalanceTool::BuildValtanDraftPatch
// left, right를 EqualValtanCueExceptLocalYaw에 넘긴다.
static bool EqualValtanCue(const VALTAN_PRODUCT_EFFECT_CUE_VIEW& left, const VALTAN_PRODUCT_EFFECT_CUE_VIEW& right)
{
	return EqualValtanCueExceptLocalYaw(left, right) &&
		   left.LocalTransform.vRotationDegrees.y == right.LocalTransform.vRotationDegrees.y;
}

// 호출 위치 · CBalanceTool::BuildValtanDraftPatch (반환값을 cues에 저장)
// 발탄 단계의 제품 이펙트 큐를 순회해 원본 항목을 가리키는 목록을 만든다.
static vector<const VALTAN_PRODUCT_EFFECT_CUE_VIEW*> CollectValtanProductCues(const VALTAN_STAGE_VIEW& stage)
{
	vector<const VALTAN_PRODUCT_EFFECT_CUE_VIEW*> cues;
	cues.reserve(stage.ProductCues.size());
	unordered_set<string> occurrenceIds;

	// 판단 1. cues에 넣을 값은 stage.ProductCues의 각 항목에서 가져온다.
	for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue : stage.ProductCues)
	{
		if (occurrenceIds.insert(cue.strOccurrenceId).second)
		{
			cues.push_back(&cue);
		}
	}

	return cues;
}

// 호출 위치 · CBalanceTool::Set_ValtanStageDraft
static bool Is_ValtanStageGeometryValid(const CBalanceTool::PATTERN_STAGE_EDIT& stage)
{
	const bool finite = std::isfinite(stage.hitOuterRadius) && std::isfinite(stage.hitInnerRadius) &&
						std::isfinite(stage.hitAngleDegrees) && std::isfinite(stage.hitLength) &&
						std::isfinite(stage.hitHalfWidth);

	if (!finite)
	{
		return false;
	}

	// 판단 1. stage.hitLength, stage.hitHalfWidth, 0.0 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
	if ("NONE" == stage.hitShape)
	{
		return 0.0 == stage.hitOuterRadius && 0.0 == stage.hitInnerRadius && 0.0 == stage.hitAngleDegrees &&
			   0.0 == stage.hitLength && 0.0 == stage.hitHalfWidth;
	}

	if ("CIRCLE" == stage.hitShape)
	{
		return stage.hitOuterRadius > 0.0 && stage.hitOuterRadius <= 1000.0 && 0.0 == stage.hitInnerRadius &&
			   0.0 == stage.hitAngleDegrees && 0.0 == stage.hitLength && 0.0 == stage.hitHalfWidth;
	}

	if ("RING" == stage.hitShape)
	{
		return stage.hitInnerRadius > 0.0 && stage.hitOuterRadius > stage.hitInnerRadius &&
			   stage.hitOuterRadius <= 1000.0 && 0.0 == stage.hitAngleDegrees && 0.0 == stage.hitLength &&
			   0.0 == stage.hitHalfWidth;
	}

	if ("CONE" == stage.hitShape)
	{
		return stage.hitAngleDegrees > 0.0 && stage.hitAngleDegrees <= 180.0 && stage.hitLength > 0.0 &&
			   stage.hitLength <= 1000.0 && 0.0 == stage.hitOuterRadius && 0.0 == stage.hitInnerRadius &&
			   0.0 == stage.hitHalfWidth;
	}

	const bool boxLike = "BOX" == stage.hitShape || "CROSS" == stage.hitShape || "SIX_DIRECTIONS" == stage.hitShape;

	return boxLike && stage.hitLength > 0.0 && stage.hitLength <= 1000.0 && stage.hitHalfWidth > 0.0 &&
		   stage.hitHalfWidth <= 1000.0 && 0.0 == stage.hitOuterRadius && 0.0 == stage.hitInnerRadius &&
		   0.0 == stage.hitAngleDegrees;
}

// 호출 위치 · CBalanceTool::Get_ValtanWarpRushDraft
// 해당 검증에서 처리를 중단할 때 status에 “Portal-rush trailing gap cannot be recovered from an invalid motion.”를 기록하고 해당 요청을 종료한다.
static bool DerivePortalRushTrailingGapMs(
	const CBalanceTool::PATTERN_STAGE_EDIT& stage, uint32_t& trailingGapMs, string& status)
{
	// 판단 1. stage.portalSpeedMps가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(stage.portalSpeedMps) || !std::isfinite(stage.portalDistanceM) || stage.portalSpeedMps <= 0.0)
	{
		status = "Portal-rush trailing gap cannot be recovered from an invalid motion.";
		return false;
	}

	const double travelMs = stage.portalDistanceM / stage.portalSpeedMps * 1000.0;
	const double remainderMs =
		static_cast<double>(stage.durationMs) - static_cast<double>(stage.portalRetargetDelayMs) - travelMs;

	if (!std::isfinite(remainderMs) || remainderMs < -1.0 || remainderMs > 120001.0)
	{
		status = "Portal-rush Stage clock cannot represent delay + travel + trailing gap.";
		return false;
	}

	/* durationMs stores ceil(delay + travel + integer gap).  Try the
		   mathematical floor and its two floating-point neighbours, then accept
		   only the candidate that reconstructs the exact saved Stage clock. */
	const int64_t floorGap = static_cast<int64_t>(std::floor(remainderMs));

	for (const int64_t candidateGap : {floorGap, floorGap - 1, floorGap + 1})
	{
		if (candidateGap < 0 || candidateGap > 120000)
		{
			continue;
		}

		CBalanceTool::PATTERN_STAGE_EDIT normalized = stage;
		string normalizeStatus;

		if (CBalanceTool::Normalize_ValtanPortalRushDraft(
				normalized,
				static_cast<uint32_t>(candidateGap),
				normalizeStatus) &&
			normalized.durationMs == stage.durationMs)
		{
			trailingGapMs = static_cast<uint32_t>(candidateGap);
			status.clear();
			return true;
		}
	}

	status = "Portal-rush Stage clock is not the derived ceil(delay + travel + trailing gap) value.";

	return false;
}

// 대표 호출 위치 · CBalanceTool::Get_ValtanWarpRushDraft (stageDurationMs에 draft.durationMs 전달)
// loop가 null인 경우 또는 knownWallMs 값이 stageDurationMs 이상인 경우 false를 반환한다.
static bool RetargetPortalRushLoopToStageEnd(
	VALTAN_STAGE_VIEW& stage, const uint32_t stageDurationMs, bool& changed, string& status)
{
	if ("LOOP_TO_STAGE_END" != stage.strAnimationEndPolicy || stage.ClipOccurrences.empty())
	{
		status = "Portal-rush presentation must use LOOP_TO_STAGE_END.";
		return false;
	}

	VALTAN_CLIP_OCCURRENCE_VIEW* loop = nullptr;
	uint64_t knownWallMs = 0u;

	for (VALTAN_CLIP_OCCURRENCE_VIEW& occurrence : stage.ClipOccurrences)
	{
		if (occurrence.bLoop)
		{
			if (nullptr != loop || 0u != occurrence.iPlayMs)
			{
				status = "Portal-rush presentation must contain exactly one open LOOP_TO_STAGE_END occurrence.";
				return false;
			}

			loop = &occurrence;
			continue;
		}

		if (0u == occurrence.iAuthoringWallMs || occurrence.iAuthoringWallMs > 120000u ||
			knownWallMs + occurrence.iAuthoringWallMs > 120000u)
		{
			status = "Portal-rush presentation has an invalid finite animation wall.";
			return false;
		}

		knownWallMs += occurrence.iAuthoringWallMs;
	}

	// 판단 1. loop의 멤버 iAuthoringWallMs에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == loop || knownWallMs >= stageDurationMs)
	{
		status = "Portal-rush LOOP_TO_STAGE_END presentation does not fit the derived Stage clock.";
		return false;
	}

	const uint32_t loopWallMs = static_cast<uint32_t>(static_cast<uint64_t>(stageDurationMs) - knownWallMs);
	changed = changed || loop->iAuthoringWallMs != loopWallMs;
	loop->iAuthoringWallMs = loopWallMs;
	status.clear();

	return true;
}

NS_BEGIN(Client)
bool CBalanceTool::Ensure_Initialized()
{
	// 판단 1. 도구를 다시 여는 명시 호출은 일시적인 최초 읽기 실패를 재시도한다.
	// 성공한 세션은 재사용하고, 실패 뒤에도 남아 있는 편집 draft는 자동 Reload로 버리지 않는다.
	if (m_initialized)
	{
		return true;
	}

	if (m_initializationAttempted && m_dirty)
	{
		return false;
	}

	if (!Reload() && !CValtanTuningCommandService::Get().Has_GameplaySourceActivationExpectation())
	{
		CValtanTuningCommandService::Get().Record_GameplaySourceActivationExpectation(
			{},
			{},
			"Valtan source admission failed while initializing the Complete Play revision gate: " + m_status);
	}

	return m_initialized;
}

// true 값을 m_commonVisible에 기록한다.
void CBalanceTool::Open()
{
#if !defined(LOSTARK_BALANCE_TOOL_CONTRACT_TEST)
	if (!m_commonPanel)
	{
		m_commonPanel = std::make_shared<CBalanceTestPanel>();
	}
	m_commonVisible = true;
#else
	(void)Ensure_Initialized();
#endif
	m_open = true;
	m_focusPending = true;
}

// 공통·플레이어 창을 숨기고 보스 도구에 포커스를 요청한다.
void CBalanceTool::Open_Valtan()
{
	// 판단 1. 준비한 보스 목록에 발탄이 있으면 해당 항목을 선택한다.
	(void)Ensure_Initialized();
	m_commonVisible = false;
	m_open = true;
	m_focusPending = true;
	m_showPlayers = false;

	const auto found = std::find_if(
		m_bosses.begin(),
		m_bosses.end(),
		[](const BOSS_EDIT& boss)
		{
			return "BOSS_VALTAN" == boss.archetypeId;
		});

	if (m_bosses.end() != found)
	{
		m_selectedBoss = static_cast<size_t>(std::distance(m_bosses.begin(), found));
	}
}

// m_valtanPatternTree.Get_PatternCount() 값이 0u와 같은 경우 또는 m_valtanSourceRevision가 비어 있는 경우 false를 반환한다. m_valtanPatternTree 값을 인자 view에 기록한다.
bool CBalanceTool::Get_ValtanAuthoringView(VALTAN_PATTERN_TREE_VIEW& view, string& status) const
{
	if (m_valtanPatternTree.Get_PatternCount() == 0u || m_valtanSourceRevision.empty())
	{
		status = "Valtan source inventory is unavailable.";
		return false;
	}

	view = m_valtanPatternTree;
	status = "Valtan source inventory; Product readiness is checked on Publish.";

	return true;
}

// stage->CombatObjectEffects에서 strCombatObjectArchetypeId 값이 value.strCombatObjectArchetypeId와 일치하는 항목을 찾는다.
bool CBalanceTool::Upsert_ValtanSummonDraft(
	const string& patternId, const string& stageId, const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& value, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Summon edit", status))
	{
		return false;
	}

	auto* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	auto* stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);

	// 판단 2. stage의 멤버 CombatObjectEffects에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == stage || !pattern->bAuthoringMasterManaged)
	{
		status = "The authoring Stage is unavailable.";
		return false;
	}

	auto found = std::find_if(
		stage->CombatObjectEffects.begin(),
		stage->CombatObjectEffects.end(),
		[&value](const auto& row)
		{
			return row.strCombatObjectArchetypeId == value.strCombatObjectArchetypeId &&
				   row.strTrigger == value.strTrigger;
		});

	if (!Is_ValtanStableAuthoringId(value.strCombatObjectArchetypeId) || value.strTrigger != "ENTER" ||
		value.iSpawnValue == 0u || value.iSpawnValue > 64u || value.iLifetimeMs == 0u || value.iLifetimeMs > 600000u ||
		value.iSpawnScheduleCount > 8u || (value.iSpawnScheduleCount > 1u && value.iSpawnIntervalMs == 0u) ||
		static_cast<uint64_t>(value.iFirstSpawnOffsetMs) +
				(value.iSpawnScheduleCount > 0u ? value.iSpawnScheduleCount - 1u : 0u) *
					static_cast<uint64_t>(value.iSpawnIntervalMs) >=
			stage->iDurationMs)
	{
		status = "Summon count, spawn clock or shared lifetime is invalid.";
		return false;
	}

	bool known = false;

	for (const auto& clone : m_valtanSummonClones)
	{
		known = known || clone.archetypeId == value.strCombatObjectArchetypeId;
	}

	for (const auto* group : {&m_loadedValtanPatternTree.Gimmicks, &m_loadedValtanPatternTree.Rotation})
	{
		for (const auto& owner : *group)
		{
			for (const auto& sourceStage : owner.Stages)
			{
				for (const auto& row : sourceStage.CombatObjectEffects)
				{
					known = known || row.strCombatObjectArchetypeId == value.strCombatObjectArchetypeId;
				}
			}
		}
	}

	if (!known)
	{
		status = "Summon must reference an existing admitted combat-object resource.";
		return false;
	}

	// 판단 3. stage->CombatObjectEffects의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 stage->CombatObjectEffects에 결과를
	// 추가한다.
	if (found == stage->CombatObjectEffects.end())
	{
		stage->CombatObjectEffects.push_back(value);
	}
	else
	{
		*found = value;
	}

	// Lifetime belongs to the shared archetype definition; show the same value at every occurrence.
	for (auto* group : {&m_valtanPatternTree.Gimmicks, &m_valtanPatternTree.Rotation})
	{
		for (auto& owner : *group)
		{
			for (auto& sourceStage : owner.Stages)
			{
				for (auto& row : sourceStage.CombatObjectEffects)
				{
					if (row.strCombatObjectArchetypeId == value.strCombatObjectArchetypeId)
					{
						row.iLifetimeMs = value.iLifetimeMs;
					}
				}
			}
		}
	}

	MarkDirty(true);
	status.clear();

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Apply_CompositionTransfer(ValtanActionWorkbench.cpp)
// clones의 내용을 m_valtanSummonClones로 이동해 보관한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Clone_ValtanSummonDraft(
	const string& patternId,
	const string& stageId,
	const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& source,
	const string& sourceRevision,
	const uint32_t startMs,
	VALTAN_COMBAT_OBJECT_EFFECT_VIEW& created,
	string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Summon copy", status))
	{
		return false;
	}

	if (sourceRevision != m_valtanAuthoringRevision)
	{
		status = "The copied Summon belongs to a different source revision; copy it again.";
		return false;
	}

	auto* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	auto* stage = pattern ? Find_ValtanStage(*pattern, stageId) : nullptr;

	// 판단 2. stage의 멤버 CombatObjectEffects에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!stage || !pattern->bAuthoringMasterManaged || stage->CombatObjectEffects.size() >= 8u ||
		source.strTrigger != "ENTER" || !source.iLifetimeMs || source.iLifetimeMs > 600000u ||
		startMs >= stage->iDurationMs || !source.iSpawnValue || source.iSpawnValue > 8u ||
		source.iSpawnScheduleCount > 8u ||
		(source.iSpawnScheduleCount > 1u &&
		 (!source.iSpawnIntervalMs ||
		  uint64_t(startMs) + uint64_t(source.iSpawnScheduleCount - 1u) * source.iSpawnIntervalMs >=
			  stage->iDurationMs)))
	{
		status = "The copied Summon count or spawn schedule does not fit the destination Stage.";
		return false;
	}

	string original = source.strCombatObjectArchetypeId;

	for (const auto& clone : m_valtanSummonClones)
	{
		if (clone.archetypeId == original)
		{
			original = clone.sourceArchetypeId;
			break;
		}
	}

	bool known = false;
	unordered_set<string> used;

	for (const auto& clone : m_valtanSummonClones)
	{
		used.insert(clone.archetypeId);
	}

	for (const auto* group : {&m_loadedValtanPatternTree.Gimmicks, &m_loadedValtanPatternTree.Rotation})
	{
		for (const auto& owner : *group)
		{
			for (const auto& ownerStage : owner.Stages)
			{
				for (const auto& row : ownerStage.CombatObjectEffects)
				{
					known |= row.strCombatObjectArchetypeId == original;
					used.insert(row.strCombatObjectArchetypeId);
					used.insert(row.strClientVisualId);
				}
			}
		}
	}

	for (const auto* group : {&m_valtanPatternTree.Gimmicks, &m_valtanPatternTree.Rotation})
	{
		for (const auto& owner : *group)
		{
			for (const auto& ownerStage : owner.Stages)
			{
				for (const auto& row : ownerStage.CombatObjectEffects)
				{
					used.insert(row.strCombatObjectArchetypeId);
					used.insert(row.strClientVisualId);
				}
			}
		}
	}

	if (!known)
	{
		status = "The copied Summon has no admitted typed definition.";
		return false;
	}

	auto row = source;

	for (uint32_t ordinal = 1u;; ++ordinal)
	{
		row.strCombatObjectArchetypeId = "combatobject.valtan.composition.copy." + std::to_string(ordinal);
		row.strClientVisualId = "combatobject.visual.valtan.composition.copy." + std::to_string(ordinal);

		if (!used.contains(row.strCombatObjectArchetypeId) && !used.contains(row.strClientVisualId))
		{
			break;
		}
	}

	row.iFirstSpawnOffsetMs = startMs;

	if (startMs && row.strVolleyPolicy.empty())
	{
		status = "This immediate Summon resource has no delayed-volley policy; paste at the Stage start.";
		return false;
	}

	for (size_t index = 0u; index < row.HitIds.size(); ++index)
	{
		row.HitIds[index] = row.strCombatObjectArchetypeId + ".hit." + std::to_string(index + 1u);
	}

	for (size_t index = 0u; index < row.Hits.size(); ++index)
	{
		row.Hits[index].strHitId = row.strCombatObjectArchetypeId + ".hit." + std::to_string(index + 1u);
	}

	auto clones = m_valtanSummonClones;
	clones.push_back({original, row.strCombatObjectArchetypeId});

	auto objects = stage->CombatObjectEffects;
	objects.push_back(row);
	created = row;
	stage->CombatObjectEffects = std::move(objects);
	m_valtanSummonClones = std::move(clones);
	MarkDirty(true);
	status = "Copied the Summon with independent definition, visual and occurrence identities.";

	return true;
}

// found 값이 stage->CombatObjectEffects.end()와 같은 경우 false를 반환한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Remove_ValtanSummonDraft(
	const string& patternId, const string& stageId, const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& value, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Summon edit", status))
	{
		return false;
	}

	auto* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	auto* stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);

	// 판단 2. stage의 멤버 CombatObjectEffects에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == stage || !pattern->bAuthoringMasterManaged)
	{
		status = "The authoring Stage is unavailable.";
		return false;
	}

	auto found = std::find_if(
		stage->CombatObjectEffects.begin(),
		stage->CombatObjectEffects.end(),
		[&value](const auto& row)
		{
			return row.strCombatObjectArchetypeId == value.strCombatObjectArchetypeId &&
				   row.strTrigger == value.strTrigger;
		});

	// 판단 3. stage->CombatObjectEffects의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == stage->CombatObjectEffects.end())
	{
		status = "Summon occurrence no longer exists.";
		return false;
	}

	stage->CombatObjectEffects.erase(found);
	MarkDirty(true);
	status.clear();

	return true;
}

// 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Set_ValtanStageLightOccurrences(
	const string& patternId,
	const string& stageId,
	const vector<BOSS_STAGE_LIGHT_OCCURRENCE>& occurrences,
	string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Light edit", status))
	{
		return false;
	}

	auto* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	auto* stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);

	// 판단 2. stage의 멤버 SceneProfileOccurrences에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == stage || !pattern->bAuthoringMasterManaged)
	{
		status = "The authoring Stage is unavailable.";
		return false;
	}

	DATA_JSON_VALUE parsed;
	vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE> scenes;
	vector<BOSS_STAGE_LIGHT_OCCURRENCE> lights;

	if (!CDataJson::Parse(
			Serialize_BossStageEnvironment(stage->SceneProfileOccurrences, occurrences),
			parsed,
			status) ||
		!Parse_BossStageEnvironment(parsed, scenes, lights, status, stage->iDurationMs))
	{
		return false;
	}

	stage->SceneProfileOccurrences = std::move(scenes);
	stage->LightOccurrences = std::move(lights);
	MarkDirty(true);
	status.clear();

	return true;
}

// Serialize_BossStageEnvironment(occurrences, stage->LightOccurrences)를 JSON 값 parsed으로 해석한다. 해석 오류는 status에 전달한다.
bool CBalanceTool::Set_ValtanStageSceneProfileOccurrences(
	const string& patternId,
	const string& stageId,
	const vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE>& occurrences,
	string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan SceneProfile edit", status))
	{
		return false;
	}

	auto* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	auto* stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);

	// 판단 2. stage의 멤버 LightOccurrences에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == stage || !pattern->bAuthoringMasterManaged)
	{
		status = "The authoring Stage is unavailable.";
		return false;
	}

	DATA_JSON_VALUE parsed;
	vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE> scenes;
	vector<BOSS_STAGE_LIGHT_OCCURRENCE> lights;

	if (!CDataJson::Parse(Serialize_BossStageEnvironment(occurrences, stage->LightOccurrences), parsed, status) ||
		!Parse_BossStageEnvironment(parsed, scenes, lights, status, stage->iDurationMs))
	{
		return false;
	}

	stage->SceneProfileOccurrences = std::move(scenes);
	stage->LightOccurrences = std::move(lights);
	MarkDirty(true);
	status.clear();

	return true;
}

// stage->Actions에서 strTrigger 값이 value.strTrigger와 일치하는 항목을 찾는다.
bool CBalanceTool::Upsert_ValtanStageActionDraft(
	const string& patternId, const string& stageId, const VALTAN_STAGE_ACTION_VIEW& value, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan StageAction edit", status))
	{
		return false;
	}

	auto* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	auto* stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);

	// 판단 2. stage의 멤버 iDurationMs에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == stage || !pattern->bAuthoringMasterManaged)
	{
		status = "The authoring Stage is unavailable.";
		return false;
	}

	const array<const char*, 12> supported = {
		"SET_BOSS_FLAG",
		"SET_STAGGER_GAUGE",
		"SET_PLAYER_BIND",
		"SET_PLAYER_SILENCE",
		"SET_GAMEPLAY_PHASE",
		"RETARGET_RANDOM_ALIVE",
		"RETURN_TO_ARENA_CENTER",
		"SUPPRESS_INTER_STEP_PURSUIT",
		"DAMAGE_GRABBED_PLAYERS",
		"EXECUTE_GRABBED_PLAYERS",
		"RELEASE_GRABBED_PLAYERS",
		"TRIGGER_WORLD_EVENT_SET"};

	// 판단 3. value.fValue가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (std::find(supported.begin(), supported.end(), value.strKind) == supported.end() ||
		(value.strTrigger != "ENTER" && value.strTrigger != "EXIT") || !Is_ValtanStableAuthoringId(value.strTargetId) ||
		!std::isfinite(value.fValue) || !std::isfinite(value.fSpeedMps) || !std::isfinite(value.fYawOffsetDegrees) ||
		value.iDurationMs > 600000u)
	{
		status = "This action has an unsupported kind, identity or typed value.";
		return false;
	}

	if (value.strKind == "SET_BOSS_FLAG" && value.strTargetId == "boss.flag.counterable")
	{
		status = "Counter actions are owned by the Counter window editor.";
		return false;
	}

	const bool enter = value.strTrigger == "ENTER";
	bool typed = true;

	if (value.strKind == "SET_BOSS_FLAG")
	{
		typed = (value.fValue == 0.f || value.fValue == 1.f) && value.iDurationMs == 0u;
	}
	else if (value.strKind == "SET_STAGGER_GAUGE")
	{
		typed = value.strTargetId == "boss.gauge.stagger" && std::floor(value.fValue) == value.fValue &&
				value.fValue >= 0.f && value.fValue <= 100000.f && enter == (value.fValue > 0.f) &&
				value.iDurationMs == 0u;
	}
	else if (value.strKind == "SET_PLAYER_BIND")
	{
		typed = value.strTargetId == "player.status.bind" &&
				(enter ? value.fValue == 5000.f && value.iDurationMs == stage->iDurationMs &&
							 value.iDurationMs >= 100u && value.iDurationMs <= 120000u
					   : value.fValue == 0.f && value.iDurationMs == 0u);
	}
	else if (value.strKind == "SET_PLAYER_SILENCE")
	{
		typed = value.strTargetId == "player.status.silence" && enter && value.fValue == 1.f &&
				value.iDurationMs >= stage->iDurationMs && value.iDurationMs >= 100u && value.iDurationMs <= 120000u;
	}
	else if (value.strKind == "SET_GAMEPLAY_PHASE")
	{
		typed = value.strTargetId == "boss.phase.gameplay" && enter && value.iDurationMs == 0u &&
				((patternId == "VALTAN_ARENA_BREAK_109" && stageId == "IMPACT" && value.fValue == 2.f) ||
				 (patternId == "VALTAN_GHOST_RESPAWN_AUDITION" && stageId == "STEP_01" && value.fValue == 3.f));
	}
	else if (value.strKind == "RETARGET_RANDOM_ALIVE" || value.strKind == "RETURN_TO_ARENA_CENTER")
	{
		typed = enter && value.iDurationMs == 0u && value.fValue == 1.f &&
				value.strTargetId ==
					(value.strKind == "RETURN_TO_ARENA_CENTER" ? "boss.arena.center" : "boss.target.pattern");
	}
	else if (value.strKind == "SUPPRESS_INTER_STEP_PURSUIT")
	{
		typed = !enter && patternId == "VALTAN_GHOST_DEATH_AUDITION" && stageId == "STEP_01" &&
				value.strTargetId == "boss.sequence.inter-step-pursuit" && value.fValue == 0.f &&
				value.iDurationMs == 0u;
	}
	else if (value.strKind == "DAMAGE_GRABBED_PLAYERS")
	{
		typed = enter && value.strTargetId.starts_with("damage.") && value.fValue == 0.f && value.iDurationMs == 0u;
	}
	else if (value.strKind == "EXECUTE_GRABBED_PLAYERS")
	{
		typed =
			enter && value.strTargetId == "boss.attachment.left-hand" && value.fValue == 0.f && value.iDurationMs == 0u;
	}
	else if (value.strKind == "RELEASE_GRABBED_PLAYERS")
	{
		typed = value.strTargetId == "boss.attachment.left-hand" &&
				((value.strReleaseMode == "HOLD" && value.fSpeedMps == 0.f && value.iDurationMs == 0u &&
				  value.fYawOffsetDegrees == 0.f) ||
				 ((value.strReleaseMode == "OPPOSITE_KNOCKBACK" || value.strReleaseMode == "ARENA_EJECTION") &&
				  value.fSpeedMps > 0.f && value.fSpeedMps <= 50.f && value.iDurationMs > 0u &&
				  value.iDurationMs <= 5000u && std::abs(value.fYawOffsetDegrees) <= 180.f &&
				  (value.strReleaseMode == "ARENA_EJECTION" || value.fYawOffsetDegrees == 0.f)));
	}
	else if (value.strKind == "TRIGGER_WORLD_EVENT_SET")
	{
		typed = false;

		for (const auto* group : {&m_loadedValtanPatternTree.Gimmicks, &m_loadedValtanPatternTree.Rotation})
		{
			for (const auto& owner : *group)
			{
				for (const auto& sourceStage : owner.Stages)
				{
					for (const auto& row : sourceStage.Actions)
					{
						typed = typed || (row.strKind == value.strKind && row.strTargetId == value.strTargetId);
					}
				}
			}
		}

		typed = typed && enter && value.iDurationMs == 0u;
	}

	if (!typed)
	{
		status = "Action values do not satisfy their existing Server kind/owner contract.";
		return false;
	}

	auto found = std::find_if(
		stage->Actions.begin(),
		stage->Actions.end(),
		[&value](const auto& row)
		{
			return row.strTrigger == value.strTrigger && row.strKind == value.strKind &&
				   row.strTargetId == value.strTargetId;
		});

	// 판단 4. stage->Actions의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 stage->Actions에 결과를 추가한다.
	if (found == stage->Actions.end())
	{
		stage->Actions.push_back(value);
	}
	else
	{
		*found = value;
	}

	MarkDirty(true);
	status.clear();

	return true;
}

// found 값이 stage->Actions.end()와 같은 경우 false를 반환한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Remove_ValtanStageActionDraft(
	const string& patternId, const string& stageId, const VALTAN_STAGE_ACTION_VIEW& value, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan StageAction edit", status))
	{
		return false;
	}

	auto* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	auto* stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);

	// 판단 2. stage의 멤버 Actions에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == stage || !pattern->bAuthoringMasterManaged)
	{
		status = "The authoring Stage is unavailable.";
		return false;
	}

	if (value.strKind == "SET_BOSS_FLAG" && value.strTargetId == "boss.flag.counterable")
	{
		status = "Counter actions are owned by the Counter window editor.";
		return false;
	}

	auto found = std::find_if(
		stage->Actions.begin(),
		stage->Actions.end(),
		[&value](const auto& row)
		{
			return row.strTrigger == value.strTrigger && row.strKind == value.strKind &&
				   row.strTargetId == value.strTargetId;
		});

	// 판단 3. stage->Actions의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == stage->Actions.end())
	{
		status = "The selected occurrence no longer exists.";
		return false;
	}

	stage->Actions.erase(found);
	MarkDirty(true);
	status.clear();

	return true;
}

// stage->CameraInvocations에서 strCameraInvocationId 값이 value.strCameraInvocationId와 일치하는 항목을 찾는다.
bool CBalanceTool::Upsert_ValtanCameraInvocationDraft(
	const string& patternId, const string& stageId, const VALTAN_CAMERA_INVOCATION_VIEW& value, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan CameraInvocation edit", status))
	{
		return false;
	}

	auto* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	auto* stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);

	// 판단 2. stage의 멤버 iDurationMs에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == stage || !pattern->bAuthoringMasterManaged)
	{
		status = "The authoring Stage is unavailable.";
		return false;
	}

	if (!Is_ValtanStableAuthoringId(value.strCameraInvocationId) || !Is_ValtanStableAuthoringId(value.strCameraCueId) ||
		value.strTrigger != "ENTER" || value.strDurationPolicy != "EXPLICIT" || value.iDurationMs == 0u ||
		static_cast<uint64_t>(value.iStartOffsetMs) + value.iDurationMs > stage->iDurationMs)
	{
		status = "Camera invocation must fit inside the Stage with stable cue/invocation IDs.";
		return false;
	}

	auto found = std::find_if(
		stage->CameraInvocations.begin(),
		stage->CameraInvocations.end(),
		[&value](const auto& row)
		{
			return row.strCameraInvocationId == value.strCameraInvocationId;
		});

	// 판단 3. stage->CameraInvocations의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 stage->CameraInvocations에 결과를 추가한다.
	if (found == stage->CameraInvocations.end())
	{
		stage->CameraInvocations.push_back(value);
	}
	else
	{
		*found = value;
	}

	MarkDirty(true);
	status.clear();

	return true;
}

// found 값이 stage->CameraInvocations.end()와 같은 경우 false를 반환한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Remove_ValtanCameraInvocationDraft(
	const string& patternId, const string& stageId, const VALTAN_CAMERA_INVOCATION_VIEW& value, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan CameraInvocation edit", status))
	{
		return false;
	}

	auto* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	auto* stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);

	// 판단 2. stage의 멤버 CameraInvocations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == stage || !pattern->bAuthoringMasterManaged)
	{
		status = "The authoring Stage is unavailable.";
		return false;
	}

	auto found = std::find_if(
		stage->CameraInvocations.begin(),
		stage->CameraInvocations.end(),
		[&value](const auto& row)
		{
			return row.strCameraInvocationId == value.strCameraInvocationId;
		});

	// 판단 3. stage->CameraInvocations의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == stage->CameraInvocations.end())
	{
		status = "The selected occurrence no longer exists.";
		return false;
	}

	stage->CameraInvocations.erase(found);
	MarkDirty(true);
	status.clear();

	return true;
}

// 호출 위치 · CBalanceTool::Upsert_ValtanStageActionDraft
bool CBalanceTool::Require_ValtanAuthoringAdmission(const char* const operation, string& status) const
{
	// 판단 1. VALTAN_SAVE_JOB_STATE::IDLE 값이 m_valtanSaveJobState와 다른 경우 false를 반환한다.
	if (VALTAN_SAVE_JOB_STATE::IDLE != m_valtanSaveJobState)
	{
		status = string(nullptr == operation ? "Valtan authoring" : operation) +
				 " blocked: an asynchronous Save receipt is still active.";
		return false;
	}

	if (Is_ServerRuntimeSetPublishRunning())
	{
		status =
			string(nullptr == operation ? "Valtan authoring" : operation) +
			" blocked: PUBLISH_BUSY protects the canonical generation while the full DataOnly publisher is running or unobservable.";
		return false;
	}

	if (Can_MutateValtanView(m_eValtanViewAdmission) &&
		VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED == m_valtanSourceJoin.state && !m_valtanSourceRevision.empty())
	{
		return true;
	}

	status = string(nullptr == operation ? "Valtan authoring" : operation) +
			 " blocked: the split gameplay/presentation source is not ADMITTED. "
			 "A stale-preserved graph is display-only; reload an exact validated "
			 "source revision before editing.";

	return false;
}

// 생성 위치 · CActionWorkbenchSessions::Ensure_Balance(ActionWorkbenchSessions.cpp)에서 이 형식의 소유 객체를 생성한다.
CBalanceTool::CBalanceTool(const bool loadImmediately)
{
	// 판단 1. loadImmediately가 켜지면 패널을 열고 즉시 초기화를 시도한다. 꺼진 상태에서는 닫힌 채로 생성한다.
	m_open = loadImmediately;

	if (loadImmediately)
	{
		(void)Ensure_Initialized();
	}
}

CBalanceTool::~CBalanceTool()
{
	if (nullptr != m_pCatalogProcess)
	{
		CloseHandle(static_cast<HANDLE>(m_pCatalogProcess));
		m_pCatalogProcess = nullptr;
	}

	// 판단 1. 게시 자식 프로세스가 원본 쓰기 권한과 실패 시 복구를 맡는다. 도구가 닫혀도 그 작업을 끝낼 수 있게 관찰용
	// 핸들만 닫고 진단 로그를 남긴다.
	if (nullptr != m_publishJobProcess)
	{
		CloseHandle(static_cast<HANDLE>(m_publishJobProcess));
		m_publishJobProcess = nullptr;
	}

	// 판단 2. 별도 저장 프로세스도 작업을 계속한다. 복구에 쓸 당시 입력과 로그는 Intermediate/Logs에 두고
	// 이 도구가 보유한 핸들만 닫는다.
	if (nullptr != m_valtanSaveJobProcess)
	{
		CloseHandle(static_cast<HANDLE>(m_valtanSaveJobProcess));
		m_valtanSaveJobProcess = nullptr;
	}

	m_valtanSaveJobReadAdmission.reset();
}
NS_END

// CValtanActionWorkbench::EDIT_HISTORY_VALUES의 balance에서 shared_ptr로 수명을 공유한다.
struct Client::CBalanceTool::VALTAN_EDIT_SNAPSHOT final
{
	VALTAN_PATTERN_TREE_VIEW tree;
	vector<SUMMON_CLONE> summonClones;
	vector<DAMAGE_EDIT> damage;
	vector<BOSS_EDIT> bosses;
	VALTAN_AXE_VOLLEY_EDIT axe;
};

NS_BEGIN(Client)
bool CBalanceTool::Reload_ValtanSource(string& status)
{
	if (m_dirty)
	{
		status = "Valtan source reload blocked: save or discard the current Balance Tool draft first.";
		return false;
	}

	if (!Reload())
	{
		status = m_status.empty() ? "Valtan split source reload failed; the previous admitted draft was preserved."
								  : m_status;
		return false;
	}

	// 판단 1. VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED 값이 m_valtanSourceJoin.state와 다른 경우 false를 반환한다.
	if (VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED != m_valtanSourceJoin.state)
	{
		status = "Valtan source reload did not admit the joined gameplay/presentation closure: " +
				 m_valtanSourceJoin.diagnostic;
		return false;
	}

	status = "Reloaded the exact joined Valtan source into the shared Balance/Workbench draft.";

	return true;
}

// m_valtanHistorySnapshot 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
shared_ptr<const Client::CBalanceTool::VALTAN_EDIT_SNAPSHOT> CBalanceTool::Capture_ValtanEditHistory() const
{
	if (!m_valtanHistorySnapshot || m_valtanHistoryGeneration != m_valtanDraftGeneration)
	{
		auto value = std::make_shared<VALTAN_EDIT_SNAPSHOT>();
		value->tree = m_valtanPatternTree;
		value->summonClones = m_valtanSummonClones;
		value->damage = m_damageProfiles;
		value->bosses = m_bosses;
		value->axe = m_valtanAxeVolley;
		m_valtanHistorySnapshot = std::move(value);
		m_valtanHistoryGeneration = m_valtanDraftGeneration;
	}

	return m_valtanHistorySnapshot;
}

// patch를 JSON 값 parsed으로 해석한다. 결과의 "operations" 필드를 확인한다.
bool CBalanceTool::Restore_ValtanEditHistory(const VALTAN_EDIT_SNAPSHOT& state, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Undo / Redo", status) || Is_ValtanSaveJobBlockingAuthoring() ||
		Is_ServerRuntimeSetPublishRunning())
	{
		return false;
	}

	const auto previous = Capture_ValtanEditHistory();

	// Baselines, disk revisions and save receipts belong to the current owner.
	// Restore only editable values and validate the resulting stable-ID patch.
	m_valtanPatternTree = state.tree;
	m_valtanSummonClones = state.summonClones;
	m_damageProfiles = state.damage;
	m_bosses = state.bosses;
	m_valtanAxeVolley = state.axe;
	string patch;
	DATA_JSON_VALUE parsed;

	if (!ValidateDraft(status) || !BuildValtanDraftPatch(patch, status) || !CDataJson::Parse(patch, parsed, status))
	{
		m_valtanPatternTree = previous->tree;
		m_valtanSummonClones = previous->summonClones;
		m_damageProfiles = previous->damage;
		m_bosses = previous->bosses;
		m_valtanAxeVolley = previous->axe;
		return false;
	}

	const auto* operations = parsed.Find("operations");

	m_dirty = !operations || !operations->Is_Array() || !operations->Get_Array().empty();
	++m_valtanDraftGeneration;
	m_valtanDraftValidated = false;
	m_valtanCandidateRevision.clear();
	m_valtanCandidateApplyClass.clear();
	m_valtanHistorySnapshot.reset();

	return true;
}

// 발탄 저작 권한을 확인하고 합성 초안의 변경을 같은 트랜잭션으로 검증해 반영한다.
bool CBalanceTool::Apply_ValtanCompositionDraftTransaction(const function<bool(string&)>& edit, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan composition transaction", status))
	{
		return false;
	}

	const auto tree = m_valtanPatternTree;
	const auto summonClones = m_valtanSummonClones;
	const auto damage = m_damageProfiles;
	const auto bosses = m_bosses;
	const auto axe = m_valtanAxeVolley;
	const auto generation = m_valtanDraftGeneration;
	const bool dirty = m_dirty, validated = m_valtanDraftValidated;
	const auto revision = m_valtanCandidateRevision, applyClass = m_valtanCandidateApplyClass;
	const auto rollback = [&]()
	{
		m_valtanPatternTree = tree;
		m_valtanSummonClones = summonClones;
		m_damageProfiles = damage;
		m_bosses = bosses;
		m_valtanAxeVolley = axe;
		m_valtanHistorySnapshot.reset();
		m_valtanDraftGeneration = generation;
		m_dirty = dirty;
		m_valtanDraftValidated = validated;
		m_valtanCandidateRevision = revision;
		m_valtanCandidateApplyClass = applyClass;
	};

	try
	{
		if (!edit(status))
		{
			rollback();
			return false;
		}
	}
	catch (...)
	{
		rollback();
		throw;
	}

	if (m_valtanDraftGeneration != generation)
	{
		m_valtanDraftGeneration = generation + 1u;
	}

	return true;
}

bool CBalanceTool::Discard_ValtanCompositionDraftAndReload(string& status)
{
	const bool bDiscardedDraft = m_dirty;

	if (!Reload())
	{
		status =
			m_status.empty()
				? "Valtan composition discard/reload failed before commit; the previous Balance draft was preserved."
				: m_status;
		return false;
	}

	// 판단 1. VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED 값이 m_valtanSourceJoin.state와 다른 경우 false를 반환한다.
	if (VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED != m_valtanSourceJoin.state)
	{
		status = "Valtan composition discard/reload did not admit the joined gameplay/presentation closure: " +
				 m_valtanSourceJoin.diagnostic;
		return false;
	}

	status = bDiscardedDraft
				 ? "Discarded the unsaved Balance-owned Valtan composition draft and reloaded the physical source."
				 : "Reloaded the Balance-owned Valtan composition source; no draft required discard.";

	return true;
}

// admission.Validate_StillCurrent에 AdmissionStatus를 인자로 전달한다.
bool CBalanceTool::Verify_ValtanCanonicalSourceRevision_WhileAdmitted(
	const CValtanCanonicalProductReadAdmission& admission,
	const string& expectedRepositoryRevision,
	string& status) const
{
	string AdmissionStatus;

	if (!admission.Is_Acquired() || !admission.Validate_StillCurrent(AdmissionStatus) ||
		!IsLowerSha256(expectedRepositoryRevision))
	{
		status =
			"Canonical source identity verification requires one current shared read admission and a valid expected repository revision: " +
			AdmissionStatus;
		return false;
	}

	string EffectiveRevision;
	string AuthoringRevision;
	VALTAN_SOURCE_JOIN_STATUS SourceJoin;

	if (!QueryValtanSourceRevision(EffectiveRevision, AuthoringRevision, SourceJoin, status))
	{
		return false;
	}

	// 판단 1. 초안이 기억한 저장소 해시와 두 원본을 결합해 검증한 해시가 같아야 한다. 조회 도중 읽기 권한이 바뀌었을
	// 수도 있어 결과를 넘기기 직전에도 권한을 다시 확인한다.
	if (VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED != SourceJoin.state ||
		SourceJoin.repositoryRevision != expectedRepositoryRevision)
	{
		status =
			"Canonical source identity changed between the Balance draft and canonical tree reload: expected " +
			expectedRepositoryRevision.substr(0u, 12u) + ", current " +
			(SourceJoin.repositoryRevision.empty() ? string("NONE") : SourceJoin.repositoryRevision.substr(0u, 12u)) +
			".";
		return false;
	}

	if (!admission.Validate_StillCurrent(AdmissionStatus))
	{
		status = "Canonical source identity changed before the joined Workbench view could commit: " + AdmissionStatus;
		return false;
	}

	status = "Canonical tree and Balance draft share repository generation " +
			 expectedRepositoryRevision.substr(0u, 12u) + ".";

	return true;
}

// patternId와 stageId로 찾아낸 단계 초안의 지속 시간(밀리초)을 반환한다.
bool CBalanceTool::Get_ValtanStageDurationDraft(
	const string& patternId, const string& stageId, uint32_t& durationMs, string& status) const
{
	// 판단 1. 단계 조회가 실패하면 durationMs를 갱신하지 않는다.
	PATTERN_STAGE_EDIT stage{};

	if (!Get_ValtanStageDraft(patternId, stageId, stage, status))
	{
		return false;
	}

	durationMs = stage.durationMs;

	return true;
}

// 기존 단계 초안을 읽은 뒤 지속 시간(밀리초)만 바꾸어 Set_ValtanStageDraft로 되돌려 보낸다.
bool CBalanceTool::Set_ValtanStageDurationDraft(
	const string& patternId, const string& stageId, const uint32_t durationMs, string& status)
{
	PATTERN_STAGE_EDIT stage{};

	// 판단 1. stage.durationMs 갱신에 필요한 patternId의 조건을 먼저 확인한다. !Get_ValtanStageDraft(patternId, stageId,
	// stage, status)인 경우에는 false를 반환한다.
	if (!Get_ValtanStageDraft(patternId, stageId, stage, status))
	{
		return false;
	}

	stage.durationMs = durationMs;

	return Set_ValtanStageDraft(patternId, stageId, stage, status);
}

// admitted가 null인 경우 false를 반환한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Get_ValtanStageDraft(
	const string& patternId, const string& stageId, PATTERN_STAGE_EDIT& stage, string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Stage draft", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);

	if (nullptr == pattern || !pattern->bAuthoringMasterManaged)
	{
		status = "Valtan draft pattern is not authoring-master managed: " + patternId + ".";
		return false;
	}

	const VALTAN_STAGE_VIEW* admitted = Find_ValtanStage(*pattern, stageId);

	if (nullptr == admitted)
	{
		status = "Valtan draft stage is not admitted: " + patternId + "/" + stageId + ".";
		return false;
	}

	stage = BuildValtanStageDraft(*pattern, *admitted);
	status.clear();

	return true;
}

// 1u 값이 objectCount와 다른 경우 또는 1u 값이 hitCount와 다른 경우 false를 반환한다. hit.combatObjectArchetypeId에 combatObjectArchetypeId 값을 기록한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Get_ValtanCombatObjectRingHitDraft(
	const string& patternId,
	const string& stageId,
	const string& combatObjectArchetypeId,
	const string& hitId,
	VALTAN_COMBAT_OBJECT_RING_HIT_EDIT& hit,
	string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan combat-object RING hit draft", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* const pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	const VALTAN_STAGE_VIEW* const stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);
	const VALTAN_COMBAT_OBJECT_EFFECT_VIEW* const object =
		nullptr == stage ? nullptr : Find_ValtanCombatObject(*stage, combatObjectArchetypeId);
	const VALTAN_COMBAT_OBJECT_HIT_VIEW* const admitted =
		nullptr == object ? nullptr : Find_ValtanCombatObjectHit(*object, hitId);

	if (nullptr == pattern || !pattern->bAuthoringMasterManaged || nullptr == stage || nullptr == object ||
		nullptr == admitted || "RING" != admitted->strHitShape)
	{
		status = "Valtan combat-object RING hit is not admitted exactly at " + patternId + "/" + stageId + "/" +
				 combatObjectArchetypeId + "/" + hitId + ".";
		return false;
	}

	const size_t objectCount = static_cast<size_t>(std::count_if(
		stage->CombatObjectEffects.begin(),
		stage->CombatObjectEffects.end(),
		[&](const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& candidate)
		{
			return candidate.strCombatObjectArchetypeId == combatObjectArchetypeId;
		}));
	const size_t hitCount = static_cast<size_t>(std::count_if(
		object->Hits.begin(),
		object->Hits.end(),
		[&](const VALTAN_COMBAT_OBJECT_HIT_VIEW& candidate)
		{
			return candidate.strHitId == hitId;
		}));

	if (1u != objectCount || 1u != hitCount)
	{
		status = "Valtan combat-object RING stable identity is duplicated.";
		return false;
	}

	hit.combatObjectArchetypeId = combatObjectArchetypeId;
	hit.hitId = hitId;
	hit.innerRadiusM = admitted->fInnerRadiusM;
	hit.outerRadiusM = admitted->fOuterRadiusM;
	status.clear();

	return true;
}

// staged의 내용을 m_valtanPatternTree로 이동해 보관한다. 입력 patternId와 staged를 FindValtanPattern에 전달한다.
bool CBalanceTool::Set_ValtanCombatObjectImpactDraft(
	const string& patternId,
	const string& stageId,
	const string& archetypeId,
	const VALTAN_COMBAT_OBJECT_HIT_VIEW& hit,
	uint32_t chainDelayMs,
	string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Object impact edit", status))
	{
		return false;
	}

	auto staged = m_valtanPatternTree;
	auto* pattern = Find_ValtanPattern(staged, patternId);
	auto* stage = pattern ? Find_ValtanStage(*pattern, stageId) : nullptr;
	auto* object = stage ? Find_ValtanCombatObject(*stage, archetypeId) : nullptr;
	auto* saved = object ? Find_ValtanCombatObjectHit(*object, hit.strHitId) : nullptr;

	// 판단 2. hit.fInnerRadiusM가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 실패 조건 1. 편집 대상이 관리하는 원본 패턴과 정확한 전투 객체에 속해야 한다.
	// 실패 조건 2. 원·고리의 범위와 타이밍, 소유 타격 체인이 허용하는 지연 안에서만 충돌 초안을 바꾼다.
	if (!pattern || !pattern->bAuthoringMasterManaged || !saved || hit.strHitShape != saved->strHitShape ||
		hit.strTriggerKind != "TIMED" || hit.strTriggerKind != saved->strTriggerKind ||
		hit.iRepeatCount != saved->iRepeatCount || hit.iRepeatIntervalMs != saved->iRepeatIntervalMs ||
		hit.iRepeatCount == 0u || (hit.strHitShape != "CIRCLE" && hit.strHitShape != "RING") ||
		!std::isfinite(hit.fInnerRadiusM) || !std::isfinite(hit.fOuterRadiusM) || hit.fInnerRadiusM < 0.f ||
		hit.fInnerRadiusM >= hit.fOuterRadiusM || hit.fOuterRadiusM > 1000.f ||
		(hit.strHitShape == "CIRCLE" && hit.fInnerRadiusM != 0.f) ||
		hit.strServerDamageProfileId != saved->strServerDamageProfileId || !std::isfinite(hit.fPushRangeM) ||
		hit.fPushRangeM < 0.f || hit.fPushRangeM > 1000.f || hit.iPushMs > 600000u || hit.iDownMs > 600000u ||
		uint64_t(hit.iAtMs) + uint64_t(hit.iRepeatCount - 1u) * hit.iRepeatIntervalMs >= object->iLifetimeMs ||
		(object->OwnerHitChain ? (chainDelayMs == 0u || uint64_t(chainDelayMs) + hit.iAtMs >= object->iLifetimeMs)
							   : chainDelayMs != 0u))
	{
		status = "Impact edit requires the exact timed circle/ring owner, finite geometry and an in-lifetime clock.";
		return false;
	}

	int64_t preparationDelta = 0;

	if (!object->OwnerHitChain && !object->strPreparationEventId.empty())
	{
		const auto prep = std::find_if(
			object->PresentationEvents.begin(),
			object->PresentationEvents.end(),
			[&](const auto& event)
			{
				return event.strPresentationEventId == object->strPreparationEventId;
			});

		preparationDelta = int64_t(hit.iAtMs) - saved->iAtMs;

		// 판단 3. object->PresentationEvents의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (object->Hits.size() != 1u || prep == object->PresentationEvents.end() || prep->iAtMs >= saved->iAtMs ||
			int64_t(prep->iAtMs) + preparationDelta < 0)
		{
			status = "Impact would truncate the original Effect preparation.";
			return false;
		}
	}

	// One archetype owns the hit, even when several patterns summon it.
	for (auto* group : {&staged.Gimmicks, &staged.Rotation})
	{
		for (auto& owner : *group)
		{
			for (auto& part : owner.Stages)
			{
				for (auto& row : part.CombatObjectEffects)
				{
					if (row.strCombatObjectArchetypeId == archetypeId)
					{
						for (size_t i = 0u; i < row.Hits.size(); ++i)
						{
							if (row.Hits[i].strHitId == hit.strHitId)
							{
								row.Hits[i] = hit;

								if (i < row.HitOffsetsMs.size())
								{
									row.HitOffsetsMs[i] = hit.iAtMs;
								}
							}
						}

						if (row.OwnerHitChain)
						{
							row.OwnerHitChain->iDelayMs = chainDelayMs;
						}
						else
						{
							for (auto& event : row.PresentationEvents)
							{
								if (event.strPresentationEventId == row.strPreparationEventId)
								{
									event.iAtMs = static_cast<uint32_t>(int64_t(event.iAtMs) + preparationDelta);
								}
							}
						}
					}
				}
			}
		}
	}

	m_valtanPatternTree = std::move(staged);
	MarkDirty(true);
	status = "Staged Object impact. Save publishes the collider, knockback and shared Effect/Sound hit clock.";

	return true;
}

// 1u 값이 objectCount와 다른 경우 또는 1u 값이 hitCount와 다른 경우 false를 반환한다. staged의 내용을 m_valtanPatternTree로 이동해 보관한다. 입력 patternId와 staged를 FindValtanPattern에 전달한다.
bool CBalanceTool::Set_ValtanCombatObjectRingHitDraft(
	const string& patternId, const string& stageId, const VALTAN_COMBAT_OBJECT_RING_HIT_EDIT& hit, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan combat-object RING hit edit", status))
	{
		return false;
	}

	// 판단 2. hit.innerRadiusM가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Is_ValtanStableAuthoringId(hit.combatObjectArchetypeId) || !Is_ValtanStableAuthoringId(hit.hitId) ||
		!std::isfinite(hit.innerRadiusM) || !std::isfinite(hit.outerRadiusM) || hit.innerRadiusM < 0.0 ||
		hit.innerRadiusM >= hit.outerRadiusM || hit.outerRadiusM > 100000.0)
	{
		status = "Combat-object RING radii require finite 0 <= inner < outer <= 100000 metres.";
		return false;
	}

	VALTAN_PATTERN_TREE_VIEW staged = m_valtanPatternTree;
	VALTAN_PATTERN_VIEW* const pattern = Find_ValtanPattern(staged, patternId);
	VALTAN_STAGE_VIEW* const stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);
	VALTAN_COMBAT_OBJECT_EFFECT_VIEW* const object =
		nullptr == stage ? nullptr : Find_ValtanCombatObject(*stage, hit.combatObjectArchetypeId);
	VALTAN_COMBAT_OBJECT_HIT_VIEW* const admitted =
		nullptr == object ? nullptr : Find_ValtanCombatObjectHit(*object, hit.hitId);

	if (nullptr == pattern || !pattern->bAuthoringMasterManaged || nullptr == stage || nullptr == object ||
		nullptr == admitted || "RING" != admitted->strHitShape)
	{
		status = "Combat-object RING edit did not resolve its exact Pattern/Stage/object/hit owner.";
		return false;
	}

	const size_t objectCount = static_cast<size_t>(std::count_if(
		stage->CombatObjectEffects.begin(),
		stage->CombatObjectEffects.end(),
		[&](const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& candidate)
		{
			return candidate.strCombatObjectArchetypeId == hit.combatObjectArchetypeId;
		}));
	const size_t hitCount = static_cast<size_t>(std::count_if(
		object->Hits.begin(),
		object->Hits.end(),
		[&](const VALTAN_COMBAT_OBJECT_HIT_VIEW& candidate)
		{
			return candidate.strHitId == hit.hitId;
		}));

	if (1u != objectCount || 1u != hitCount)
	{
		status = "Combat-object RING edit rejected a duplicated stable identity.";
		return false;
	}

	const f32_t inner = static_cast<f32_t>(hit.innerRadiusM);
	const f32_t outer = static_cast<f32_t>(hit.outerRadiusM);

	if (!std::isfinite(inner) || !std::isfinite(outer) || inner < 0.f || inner >= outer || outer > 100000.f)
	{
		status = "Combat-object RING radii are not representable by the canonical float contract.";
		return false;
	}

	if (admitted->fInnerRadiusM == inner && admitted->fOuterRadiusM == outer)
	{
		status = "Combat-object RING radii are unchanged.";
		return true;
	}

	admitted->fInnerRadiusM = inner;
	admitted->fOuterRadiusM = outer;
	m_valtanPatternTree = std::move(staged);
	MarkDirty(true);
	status = "Staged SET_COMBAT_OBJECT_RING_HIT for " + patternId + "/" + stageId + "/" + hit.combatObjectArchetypeId +
			 "/" + hit.hitId + ". Press Save to validate and apply the Product revision.";

	return true;
}

// 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Get_ValtanPatternDraft(const string& patternId, VALTAN_PATTERN_VIEW& pattern, string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Pattern draft", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* const admitted = Find_ValtanPattern(m_valtanPatternTree, patternId);

	if (nullptr == admitted || !admitted->bAuthoringMasterManaged)
	{
		status = "Valtan Pattern draft is not authoring-master managed: " + patternId + ".";
		return false;
	}

	pattern = *admitted;
	status.clear();

	return true;
}

bool CBalanceTool::Get_ValtanAuthoringState(string& sourceRevision, bool_t& dirty, string& status) const
{
	sourceRevision = m_valtanSourceRevision;
	dirty = m_dirty;

	// 판단 1. VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED 값이 m_valtanSourceJoin.state와 다른 경우 또는 sourceRevision가 비어 있는 경우 false를 반환한다. m_valtanSourceRevision 값을 인자 sourceRevision에 기록한다.
	if (VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED != m_valtanSourceJoin.state || sourceRevision.empty())
	{
		status = "Valtan split gameplay/presentation source is not joined: " + m_valtanSourceJoin.diagnostic;
		return false;
	}

	status =
		dirty ? "Effective joined authoring draft has unsaved changes." : "Effective joined authoring source is clean.";

	return true;
}

// 발탄 저작 권한과 스크립트 시퀀스 정의를 확인한 뒤 현재 편집할 시퀀스의 값과 전환 시간을 출력한다.
bool CBalanceTool::Get_ValtanScriptedSequenceDraft(
	vector<string>& patternIds,
	uint32_t& interStepPursuitMs,
	vector<uint32_t>& transitionPursuitMs,
	string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan scripted sequence draft", status))
	{
		return false;
	}

	if (m_valtanPatternTree.strScriptedSequenceId.empty() ||
		(m_valtanPatternTree.strScriptedSequenceMode != "ORDERED_ONCE_THEN_IDLE" &&
		 m_valtanPatternTree.strScriptedSequenceMode != "HEALTH_BAR_ROTATIONS") ||
		m_valtanPatternTree.ScriptedSequencePatternIds.empty() ||
		m_valtanPatternTree.iScriptedSequenceInterStepPursuitMs < 100u ||
		m_valtanPatternTree.iScriptedSequenceInterStepPursuitMs > 10000u)
	{
		status = "Valtan gameplay scriptedSequence is not admitted.";
		return false;
	}

	patternIds = m_valtanPatternTree.ScriptedSequencePatternIds;
	interStepPursuitMs = m_valtanPatternTree.iScriptedSequenceInterStepPursuitMs;
	transitionPursuitMs = m_valtanPatternTree.ScriptedSequenceTransitionPursuitMs;
	status = "Valtan gameplay scriptedSequence draft is ready.";

	return true;
}

// 직접 호출 · CValtanBossTool::Save_FlowDocument(ValtanBossTool.cpp)
// patternIds 값을 m_valtanPatternTree.ScriptedSequencePatternIds에 기록한다. FindValtanPattern에 m_valtanPatternTree, patternId를 인자로 전달한다.
bool CBalanceTool::Set_ValtanScriptedSequenceDraft(
	const vector<string>& patternIds,
	const uint32_t interStepPursuitMs,
	const vector<uint32_t>& transitionPursuitMs,
	string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan scripted sequence edit", status))
	{
		return false;
	}

	if (patternIds.empty() || patternIds.size() > 255u || interStepPursuitMs < 100u || interStepPursuitMs > 10000u)
	{
		status = "Valtan scriptedSequence requires 1..255 Patterns and a 100..10000 ms pursuit interval.";
		return false;
	}

	if (transitionPursuitMs.size() + 1u != patternIds.size() || !std::all_of(
																	transitionPursuitMs.begin(),
																	transitionPursuitMs.end(),
																	[](const uint32_t pursuitMs)
																	{
																		return pursuitMs <= 10000u;
																	}))
	{
		status = "Valtan scriptedSequence requires one valid pursuit interval for every adjacent Pattern transition.";
		return false;
	}

	for (size_t index = 0u; index < patternIds.size(); ++index)
	{
		const string& patternId = patternIds[index];

		if (!Is_ValtanStableAuthoringId(patternId) || nullptr == Find_ValtanPattern(m_valtanPatternTree, patternId))
		{
			status = "Valtan scriptedSequence Pattern is not in the canonical gameplay inventory: " + patternId + ".";
			return false;
		}

		if ("VALTAN_ENTRANCE_CINEMATIC" == patternId &&
			(0u != index || 1u != static_cast<size_t>(std::count(patternIds.begin(), patternIds.end(), patternId))))
		{
			status = "VALTAN_ENTRANCE_CINEMATIC may occur exactly once at scriptedSequence Pattern 01.";
			return false;
		}
	}

	if (m_valtanPatternTree.ScriptedSequencePatternIds == patternIds &&
		m_valtanPatternTree.iScriptedSequenceInterStepPursuitMs == interStepPursuitMs &&
		m_valtanPatternTree.ScriptedSequenceTransitionPursuitMs == transitionPursuitMs)
	{
		status = "Valtan gameplay scriptedSequence is unchanged.";
		return true;
	}

	m_valtanPatternTree.ScriptedSequencePatternIds = patternIds;
	m_valtanPatternTree.iScriptedSequenceInterStepPursuitMs = interStepPursuitMs;
	m_valtanPatternTree.ScriptedSequenceTransitionPursuitMs = transitionPursuitMs;
	MarkDirty(true);
	status =
		"Staged the Valtan gameplay scriptedSequence. Save commits this order with the Pattern definitions and generated Products.";

	return true;
}

// Battle Patterns와 기존 Balance 창은 같은 선택 draft를 쓴다. 저장 패치는
// stable set/window ID와 순서만 전송하며, 역할 재분류와 원본 lineage는 게시자가 검증한다.
bool CBalanceTool::Get_ValtanBattlePatternsDraft(
	vector<VALTAN_SELECTION_SET_VIEW>& sets,
	vector<VALTAN_SELECTION_WINDOW_VIEW>& windows,
	vector<VALTAN_MECHANIC_VIEW>& mechanics,
	string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Battle Patterns", status))
	{
		// 판단 1-1. 목록을 가리는 공통 admission 안내만으로는 최초 Reload 실패 원인을 알 수 없다.
		// Balance가 보존한 실제 진단을 함께 전달하며, 여기서 문서를 다시 읽거나 draft를 변경하지 않는다.
		if (!m_status.empty())
		{
			status += "\nLast source status: " + m_status;
		}

		return false;
	}

	if (m_valtanPatternTree.strScriptedSequenceMode != "HEALTH_BAR_ROTATIONS")
	{
		status = "Battle Patterns requires the saved HEALTH_BAR_ROTATIONS mode.";
		return false;
	}

	sets = m_valtanPatternTree.SelectionSets;
	windows = m_valtanPatternTree.SelectionWindows;
	mechanics = m_valtanPatternTree.Mechanics;

	return true;
}

// Boss Tool의 Play Pattern Flow는 저장 전의 순서/HP만 복사한다. 패턴 본문이나
// 보스 수치 draft를 섞어 게시된 정의를 대신했다고 오인하지 않도록 기존 typed patch를 검사한다.
// 성공 시 호출자가 DTO와 SHA를 자원 준비부터 Server 제출까지 소유하며, 실패하면 이전 출력은 유지한다.
bool CBalanceTool::Get_ValtanBattlePatternsPreview(
	LostArk::Shared::VALTAN_BATTLE_PREVIEW_WIRE& preview, string& previewRevision, string& status) const
{
	vector<VALTAN_SELECTION_SET_VIEW> sets;
	vector<VALTAN_SELECTION_WINDOW_VIEW> windows;
	vector<VALTAN_MECHANIC_VIEW> mechanics;

	if (!Get_ValtanBattlePatternsDraft(sets, windows, mechanics, status))
	{
		return false;
	}

	if (Is_ValtanSaveJobBlockingAuthoring() || Is_ServerRuntimeSetPublishRunning())
	{
		status = "Wait for the current Save or Publish before Play Pattern Flow.";
		return false;
	}

	string patch;
	DATA_JSON_VALUE parsed;

	if (!BuildValtanDraftPatch(patch, status) || !CDataJson::Parse(patch, parsed, status))
	{
		return false;
	}

	const auto* operations = parsed.Find("operations");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 operations의 JSON 형식을 먼저 확인한다.
	if (!operations || !operations->Is_Array())
	{
		status = "Pattern Flow preview could not validate the current edit transaction.";
		return false;
	}

	for (const auto& operation : operations->Get_Array())
	{
		const auto* kind = operation.Find("op");

		if (!kind || !kind->Is_String() || kind->Get_String() != "SET_BATTLE_PATTERNS")
		{
			status =
				"Play Pattern Flow previews order and HP edits. Apply or discard other Valtan Pattern/body edits first; the draft was preserved.";
			return false;
		}
	}

	LostArk::Shared::VALTAN_BATTLE_PREVIEW_WIRE staged;

	// 판단 2. staged.Windows에 넣을 값은 windows의 각 항목에서 가져온다.
	for (const auto& window : windows)
	{
		const auto set = std::find_if(
			sets.begin(),
			sets.end(),
			[&](const auto& row)
			{
				return row.strSelectionSetId == window.strSelectionSetId;
			});

		if (set == sets.end() || set->strMode != "ORDERED_LOOP")
		{
			status = "A Pattern Flow section has no ordered repeat list.";
			return false;
		}

		LostArk::Shared::VALTAN_BATTLE_PREVIEW_WINDOW_WIRE row;
		row.strWindowId = window.strWindowId;
		row.strSelectionSetId = window.strSelectionSetId;
		row.strCompatibilityRotationId = window.strCompatibilityRotationId;
		row.iGameplayPhase = window.iGameplayPhase;
		row.iMaximumHealthBarInclusive = window.iMaximumHealthBarInclusive;
		row.iMinimumHealthBarExclusive = window.iMinimumHealthBarExclusive;
		row.PatternIds = set->PatternIds;
		staged.Windows.push_back(std::move(row));
	}

	for (const auto& mechanic : mechanics)
	{
		LostArk::Shared::VALTAN_BATTLE_PREVIEW_MECHANIC_WIRE row;
		row.strMechanicId = mechanic.strMechanicId;
		row.strPatternId = mechanic.strPatternId;
		row.iHealthBar = mechanic.iHealthBar;
		row.iTriggerOrder = mechanic.iTriggerOrder;
		staged.Mechanics.push_back(std::move(row));
	}

	string revision;

	// 판단 3. 저장 원본의 세대와 전체 현재 Flow 값을 함께 고정한다. 저장 여부와 별개로
	// 같은 SHA를 가진 재시도는 같은 순서/HP만 뜻하며, 다른 draft로 바뀌지 않는다.
	if (!CValtanPatternFlowDocument::Compute_SourceRevision(
			m_valtanSourceRevision + "\n" + SerializeValtanBattlePatterns(m_valtanPatternTree),
			revision))
	{
		status = "Pattern Flow preview identity could not be prepared.";
		return false;
	}

	preview = std::move(staged);
	previewRevision = std::move(revision);
	status.clear();

	return true;
}

// 전체 후보를 검사한 뒤 세 목록을 함께 교체한다. 실패한 Append/역할 이동은
// 이전 목록, dirty와 revision을 건드리지 않는다. 정본·runtime 저장은 기존 Save가 맡는다.
bool CBalanceTool::Set_ValtanBattlePatternsDraft(
	const vector<VALTAN_SELECTION_SET_VIEW>& sets,
	const vector<VALTAN_SELECTION_WINDOW_VIEW>& windows,
	const vector<VALTAN_MECHANIC_VIEW>& mechanics,
	string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Battle Patterns edit", status))
	{
		return false;
	}

	if (Is_ValtanSaveJobBlockingAuthoring() || Is_ServerRuntimeSetPublishRunning())
	{
		status = "Wait for the current Save or Publish transaction before editing Battle Patterns.";
		return false;
	}

	const auto boss = std::find_if(
		m_bosses.begin(),
		m_bosses.end(),
		[](const BOSS_EDIT& row)
		{
			return row.archetypeId == "BOSS_VALTAN";
		});

	// 판단 2. m_bosses의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (boss == m_bosses.end())
	{
		status = "The admitted Valtan boss health profile is unavailable.";
		return false;
	}

	if (m_valtanPatternTree.strScriptedSequenceMode != "HEALTH_BAR_ROTATIONS" ||
		sets.size() != m_loadedValtanPatternTree.SelectionSets.size() ||
		windows.size() != m_loadedValtanPatternTree.SelectionWindows.size() || mechanics.empty() ||
		mechanics.size() > 64u)
	{
		status = "Battle Patterns preserves existing health bands and requires 1..64 HP mechanics.";
		return false;
	}

	set<string> normalIds, setIds, windowIds, mechanicIds, mechanicPatterns;

	for (const VALTAN_SELECTION_SET_VIEW& set : sets)
	{
		const auto loaded = std::find_if(
			m_loadedValtanPatternTree.SelectionSets.begin(),
			m_loadedValtanPatternTree.SelectionSets.end(),
			[&set](const auto& row)
			{
				return row.strSelectionSetId == set.strSelectionSetId;
			});

		// 판단 3. setIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (loaded == m_loadedValtanPatternTree.SelectionSets.end() || set.strMode != "ORDERED_LOOP" ||
			loaded->strMode != set.strMode || !set.Candidates.empty() || !setIds.insert(set.strSelectionSetId).second ||
			set.PatternIds.empty() || set.PatternIds.size() > 32u)
		{
			status = "Each repeat band requires 1..32 Patterns; band identity and mode cannot change.";
			return false;
		}

		for (const string& id : set.PatternIds)
		{
			if (nullptr == Find_ValtanPattern(m_loadedValtanPatternTree, id) || id == "VALTAN_ENTRANCE_CINEMATIC")
			{
				status = "The selected Pattern is not an admitted battle definition: " + id;
				return false;
			}

			normalIds.insert(id);
		}
	}

	for (const VALTAN_SELECTION_WINDOW_VIEW& window : windows)
	{
		const auto loaded = std::find_if(
			m_loadedValtanPatternTree.SelectionWindows.begin(),
			m_loadedValtanPatternTree.SelectionWindows.end(),
			[&window](const auto& row)
			{
				return row.strWindowId == window.strWindowId;
			});

		if (loaded == m_loadedValtanPatternTree.SelectionWindows.end() ||
			!windowIds.insert(window.strWindowId).second || window.strSelectionSetId != loaded->strSelectionSetId ||
			window.strCompatibilityRotationId != loaded->strCompatibilityRotationId ||
			window.iGameplayPhase != loaded->iGameplayPhase ||
			window.iMaximumHealthBarInclusive <= window.iMinimumHealthBarExclusive ||
			window.iMaximumHealthBarInclusive > boss->maximumHealthBars)
		{
			status = "The selected health band is empty or its stable identity changed.";
			return false;
		}

		const auto set = std::find_if(
			sets.begin(),
			sets.end(),
			[&window](const auto& row)
			{
				return row.strSelectionSetId == window.strSelectionSetId;
			});

		if (set == sets.end())
		{
			status = "The health band lost its repeat list.";
			return false;
		}

		for (const string& id : set->PatternIds)
		{
			const VALTAN_PATTERN_VIEW* pattern = Find_ValtanPattern(m_loadedValtanPatternTree, id);

			if (window.iGameplayPhase < pattern->iMinimumPhase || window.iGameplayPhase > pattern->iMaximumPhase)
			{
				status = "This Pattern does not support the selected gameplay phase: " + id;
				return false;
			}
		}
	}

	set<pair<uint32_t, uint32_t>> triggers;

	for (const VALTAN_MECHANIC_VIEW& mechanic : mechanics)
	{
		// 실패 조건 1. 저장된 패턴의 안정적인 ID를 확인하고 같은 기믹 ID가 반복되면 거절한다.
		// 실패 조건 2. HP와 실행 순번 조합도 하나여야 서버가 같은 구간에서 다음 패턴을 하나로 결정할 수 있다.
		if (!Is_ValtanStableAuthoringId(mechanic.strMechanicId) || !mechanicIds.insert(mechanic.strMechanicId).second ||
			!mechanicPatterns.insert(mechanic.strPatternId).second || normalIds.contains(mechanic.strPatternId) ||
			nullptr == Find_ValtanPattern(m_loadedValtanPatternTree, mechanic.strPatternId) ||
			mechanic.strPatternId == "VALTAN_ENTRANCE_CINEMATIC" || mechanic.strTriggerKind != "HEALTH_BAR_CROSSING" ||
			!mechanic.bOncePerEncounter || mechanic.strFailurePolicy != "ABORT_ENCOUNTER_REQUIRE_RESET" ||
			mechanic.iHealthBar == 0u || mechanic.iHealthBar > boss->maximumHealthBars ||
			mechanic.iTriggerOrder == 0u || mechanic.iTriggerOrder > 100000u ||
			!triggers.emplace(mechanic.iHealthBar, mechanic.iTriggerOrder).second)
		{
			status =
				"HP mechanics require unique saved Patterns, distinct HP/order, and one automatic role per Pattern.";
			return false;
		}

		const VALTAN_PATTERN_VIEW* pattern = Find_ValtanPattern(m_loadedValtanPatternTree, mechanic.strPatternId);

		if (std::none_of(
				windows.begin(),
				windows.end(),
				[&](const auto& window)
				{
					return window.iGameplayPhase >= pattern->iMinimumPhase &&
						   window.iGameplayPhase <= pattern->iMaximumPhase &&
						   window.iMinimumHealthBarExclusive <= mechanic.iHealthBar &&
						   window.iMaximumHealthBarInclusive >= mechanic.iHealthBar;
				}))
		{
			status = "This HP does not belong to a supported gameplay phase for " + mechanic.strPatternId;
			return false;
		}
	}

	for (const char* required : {"VALTAN_ARENA_BREAK_109", "VALTAN_STRUGGLING"})
	{
		const auto before = std::find_if(
			m_loadedValtanPatternTree.Mechanics.begin(),
			m_loadedValtanPatternTree.Mechanics.end(),
			[required](const auto& row)
			{
				return row.strPatternId == required;
			});
		const auto after = std::find_if(
			mechanics.begin(),
			mechanics.end(),
			[required](const auto& row)
			{
				return row.strPatternId == required;
			});

		if (before == m_loadedValtanPatternTree.Mechanics.end() || after == mechanics.end() ||
			before->strMechanicId != after->strMechanicId ||
			(after->strPatternId == "VALTAN_STRUGGLING" && before->iHealthBar != after->iHealthBar))
		{
			status = "Required transition identity and final ghost transition HP must remain: " + string(required);
			return false;
		}
	}

	// UI의 HP 변경 후보를 저장/Server와 같은 연속 구간으로 검증한 뒤 한 번만 교체한다.
	// 1->2 경계는 이동할 수 있지만 phase 전환 패턴과 ghost HP reset은 그대로 유지한다.
	array<vector<const VALTAN_SELECTION_WINDOW_VIEW*>, 4u> phases;

	for (size_t index = 0u; index < windows.size(); ++index)
	{
		const auto& window = windows[index];
		const auto& loaded = m_loadedValtanPatternTree.SelectionWindows[index];

		if (window.strWindowId != loaded.strWindowId || window.iGameplayPhase < 1u || window.iGameplayPhase > 3u ||
			(window.iGameplayPhase == 3u && (window.iMaximumHealthBarInclusive != loaded.iMaximumHealthBarInclusive ||
											 window.iMinimumHealthBarExclusive != loaded.iMinimumHealthBarExclusive)))
		{
			status = "Pattern Flow preserves band order, gameplay phases, and the final ghost HP band.";
			return false;
		}

		auto& phase = phases[window.iGameplayPhase];

		if (!phase.empty() && phase.back()->iMinimumHealthBarExclusive != window.iMaximumHealthBarInclusive)
		{
			status = "Adjacent repeat sections must share one HP boundary without gaps or overlaps.";
			return false;
		}

		phase.push_back(&window);
	}

	const auto arena = std::find_if(
		mechanics.begin(),
		mechanics.end(),
		[](const auto& row)
		{
			return row.strPatternId == "VALTAN_ARENA_BREAK_109";
		});
	const auto final = std::find_if(
		mechanics.begin(),
		mechanics.end(),
		[](const auto& row)
		{
			return row.strPatternId == "VALTAN_STRUGGLING";
		});

	if (phases[1].empty() || phases[2].empty() || phases[3].size() != 1u ||
		phases[1].front()->iMaximumHealthBarInclusive != boss->maximumHealthBars ||
		phases[1].back()->iMinimumHealthBarExclusive != arena->iHealthBar ||
		phases[2].front()->iMaximumHealthBarInclusive != arena->iHealthBar ||
		phases[2].back()->iMinimumHealthBarExclusive != final->iHealthBar)
	{
		status = "Phase-transition HP must match both adjacent repeat sections; the draft was preserved.";
		return false;
	}

	m_valtanPatternTree.SelectionSets = sets;
	m_valtanPatternTree.SelectionWindows = windows;
	m_valtanPatternTree.Mechanics = mechanics;
	std::sort(
		m_valtanPatternTree.Mechanics.begin(),
		m_valtanPatternTree.Mechanics.end(),
		[](const auto& left, const auto& right)
		{
			return left.iHealthBar != right.iHealthBar ? left.iHealthBar > right.iHealthBar
													   : left.iTriggerOrder < right.iTriggerOrder;
		});
	MarkDirty(true);
	status = "Battle Patterns staged. Save validates role changes and publishes the same canonical gameplay revision.";

	return true;
}

// m_valtanSourceJoin.repositoryRevision 값을 인자 repositoryRevision에 기록한다.
bool CBalanceTool::Get_ValtanCanonicalSourceRevision(string& repositoryRevision, string& status) const
{
	repositoryRevision = m_valtanSourceJoin.repositoryRevision;

	if (VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED != m_valtanSourceJoin.state || !IsLowerSha256(repositoryRevision))
	{
		status = "Valtan canonical repository source identity is not admitted: " + m_valtanSourceJoin.diagnostic;
		return false;
	}

	status = "Valtan canonical repository source identity is pinned.";

	return true;
}

// stage가 null인 경우 false를 반환한다.
bool CBalanceTool::Set_ValtanStageDraft(
	const string& patternId, const string& stageId, const PATTERN_STAGE_EDIT& candidate, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Stage edit", status))
	{
		return false;
	}

	VALTAN_PATTERN_VIEW* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);

	// 판단 2. pattern의 멤버 bManualServerTest에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pattern || !pattern->bAuthoringMasterManaged)
	{
		status = "Valtan stage edit rejected: pattern is not authoring-master managed: " + patternId + ".";
		return false;
	}

	VALTAN_STAGE_VIEW* stage = Find_ValtanStage(*pattern, stageId);

	// 판단 3. stage의 멤버 strSequenceRole에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == stage)
	{
		status = "Valtan stage edit rejected: stage is not admitted: " + patternId + "/" + stageId + ".";
		return false;
	}

	const PATTERN_STAGE_EDIT current = BuildValtanStageDraft(*pattern, *stage);
	const bool isWaitStage = "WAIT" == stage->strSequenceRole;

	if (isWaitStage && ("ACTIVE" != current.stageKind || "NONE" != current.animationEndPolicy ||
						!current.animationSlots.empty() || "NONE" != current.hitShape || !current.motionKind.empty() ||
						!current.aimTargetPolicy.empty() || !current.actions.empty() || !current.productCues.empty()))
	{
		status =
			"Valtan WAIT Stage edit rejected: the admitted WAIT contract is malformed; reload a validated source before editing.";
		return false;
	}

	const bool stageKindChanged = candidate.stageKind != current.stageKind;
	const bool durationChanged = candidate.durationMs != current.durationMs;
	const bool animationChanged = candidate.animationEndPolicy != current.animationEndPolicy ||
								  candidate.animationRepeatCount != current.animationRepeatCount ||
								  candidate.animationSlots.size() != current.animationSlots.size() ||
								  !std::equal(
									  candidate.animationSlots.begin(),
									  candidate.animationSlots.end(),
									  current.animationSlots.begin(),
									  current.animationSlots.end(),
									  [](const ANIMATION_SLOT_EDIT& left, const ANIMATION_SLOT_EDIT& right)
									  {
										  return EqualValtanAnimationSlot(left, right);
									  });
	const bool portalRushMotion = current.portalRushMotionEditable && "PORTAL_TARGET_RUSH" == current.motionKind;
	const bool hitOffsetsChanged = candidate.hitOffsetsMs != current.hitOffsetsMs;
	const bool responseChanged =
		candidate.playerResponse != current.playerResponse || candidate.attachmentSlot != current.attachmentSlot;
	const bool gripLocalOffsetChanged =
		candidate.hasGripLocalOffset != current.hasGripLocalOffset || candidate.gripForwardM != current.gripForwardM ||
		candidate.gripUpM != current.gripUpM || candidate.gripRightM != current.gripRightM;

	// 실패 조건 1. 단계 편집으로 기존 단계·행동의 저장 ID를 바꿀 수 없다.
	// 실패 조건 2. 원본에서 결정한 동작 종류·입장 조건·편집 가능 범위가 달라진 초안도 거절한다.
	if (candidate.stageId != current.stageId || candidate.actionId != current.actionId ||
		candidate.attackContacts != current.attackContacts || candidate.motionKind != current.motionKind ||
		candidate.aimTargetPolicy != current.aimTargetPolicy || candidate.bHasAimEnd != current.bHasAimEnd ||
		candidate.iAimEndMs != current.iAimEndMs || candidate.bHasAimResponseScale != current.bHasAimResponseScale ||
		candidate.fAimResponseScale != current.fAimResponseScale ||
		candidate.stageKindEditable != current.stageKindEditable ||
		candidate.durationEditable != current.durationEditable ||
		candidate.colliderAddAdmitted != current.colliderAddAdmitted ||
		candidate.colliderTuneAdmitted != current.colliderTuneAdmitted ||
		candidate.colliderRemoveAdmitted != current.colliderRemoveAdmitted ||
		candidate.hitEditable != current.hitEditable || candidate.animationEditable != current.animationEditable ||
		candidate.portalRushMotionEditable != current.portalRushMotionEditable)
	{
		status =
			"Valtan stage edit rejected: stable identity, derived admission, motion kind, and aim are read-only in this Stage editor.";
		return false;
	}

	if (stageKindChanged)
	{
		const bool validManualKind =
			"ACTIVE" == candidate.stageKind || "WINDUP" == candidate.stageKind || "GROGGY" == candidate.stageKind;

		if (!pattern->bManualServerTest || !current.stageKindEditable || !validManualKind)
		{
			status =
				"Valtan Stage kind edit rejected: only a MANUAL_SERVER_TEST Stage admits ACTIVE, WINDUP, or GROGGY.";
			return false;
		}

		const bool ownsCounterBranch = std::any_of(
			stage->Branches.begin(),
			stage->Branches.end(),
			[](const VALTAN_STAGE_BRANCH_VIEW& branch)
			{
				return "COUNTER_HIT" == branch.strOutcome;
			});
		const int counterFlagState = ValtanFlagContractState(*stage, "boss.flag.counterable");

		if ((ownsCounterBranch || 0 != counterFlagState) && "WINDUP" != candidate.stageKind)
		{
			status =
				"Valtan Stage kind edit rejected: disable this Stage's Counter window before changing its WINDUP kind.";
			return false;
		}

		const bool isCounterTarget = std::any_of(
			pattern->Stages.begin(),
			pattern->Stages.end(),
			[stage](const VALTAN_STAGE_VIEW& owner)
			{
				return std::any_of(
					owner.Branches.begin(),
					owner.Branches.end(),
					[stage](const VALTAN_STAGE_BRANCH_VIEW& branch)
					{
						return "COUNTER_HIT" == branch.strOutcome && branch.strNextActionId.has_value() &&
							   *branch.strNextActionId == stage->strActionId;
					});
			});
		const int groggyFlagState = ValtanFlagContractState(*stage, "boss.flag.groggy");

		if (("GROGGY" == current.stageKind && 1 != groggyFlagState) ||
			("GROGGY" != current.stageKind && 0 != groggyFlagState))
		{
			status = "Valtan Stage kind edit rejected: the admitted Stage kind and Groggy flag transition disagree.";
			return false;
		}

		if (isCounterTarget && "GROGGY" != candidate.stageKind)
		{
			status =
				"Valtan Stage kind edit rejected: disable every Counter window targeting this GROGGY Stage before changing its kind.";
			return false;
		}
	}

	const bool animationClockChanged =
		animationChanged || (durationChanged && current.animationEditable &&
							 (!current.animationSlots.empty() || !candidate.animationSlots.empty()));

	if (animationClockChanged)
	{
		const bool bAnimationNone = candidate.animationSlots.empty();
		const bool bAnimationPolicyInvalid =
			bAnimationNone
				? (isWaitStage || "NONE" != candidate.animationEndPolicy || 0u != candidate.animationRepeatCount)
				: (candidate.animationSlots.size() > MAX_BOSS_PATTERN_ANIMATION_CLIPS ||
				   candidate.animationRepeatCount < 1u ||
				   candidate.animationRepeatCount > MAX_BOSS_PATTERN_ANIMATION_CLIPS ||
				   ("EXACT" != candidate.animationEndPolicy && "HOLD_LAST_POSE" != candidate.animationEndPolicy &&
					"LOOP_TO_STAGE_END" != candidate.animationEndPolicy));

		if (!current.animationEditable || bAnimationPolicyInvalid)
		{
			status =
				"Valtan Animation slot edit rejected: Animation NONE requires a non-WAIT Stage, and Sequence mode requires a valid non-empty policy.";
			return false;
		}

		unordered_set<string> OccurrenceIds;

		if (!bAnimationNone)
		{
			const auto IsStableId = [](const string& value)
			{
				return !value.empty() && value.size() <= 160u &&
					   std::all_of(
						   value.begin(),
						   value.end(),
						   [](const unsigned char ch)
						   {
							   return 0 != std::isalnum(ch) || '_' == ch || '.' == ch || '-' == ch;
						   });
			};
			const unordered_set<string> AllowedMappingBases = {
				"CURRENT_PRODUCT_BASELINE",
				"PATTERN_PR_REFERENCE",
				"ANIMATION_PR_127",
				"SOURCE_REVIEWED_DELTA",
				"PROJECT_AUTHORED",
				"LEGACY_V1_MIGRATION"};
			uint64_t iKnownWallMs = 0u;
			size_t iZeroPlay = 0u;
			size_t iLoops = 0u;

			for (const ANIMATION_SLOT_EDIT& slot : candidate.animationSlots)
			{
				// 판단 4. slot.playRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
				if (!IsStableId(slot.clipOccurrenceId) || !IsStableId(slot.clip) ||
					!OccurrenceIds.insert(slot.clipOccurrenceId).second ||
					AllowedMappingBases.end() == AllowedMappingBases.find(slot.mappingBasis) ||
					slot.sourceStartMs > 600000u || slot.playMs > 600000u || !std::isfinite(slot.playRate) ||
					slot.playRate <= 0.0 || slot.playRate > 16.0)
				{
					status =
						"Valtan Animation slot edit rejected: a slot identity, clip, mapping or source clock is invalid.";
					return false;
				}

				if (0u == slot.playMs)
				{
					++iZeroPlay;
				}
				else
				{
					iKnownWallMs +=
						static_cast<uint64_t>(std::llround(static_cast<double>(slot.playMs) / slot.playRate));
				}

				if (slot.repeatUntilStageEnd)
				{
					++iLoops;
				}
			}

			const uint64_t iDurationMs = candidate.durationMs;
			const bool bRepeatedClipContract = 1u == candidate.animationRepeatCount ||
											   (candidate.animationRepeatCount == candidate.animationSlots.size() &&
												std::all_of(
													candidate.animationSlots.begin() + 1u,
													candidate.animationSlots.end(),
													[&candidate](const ANIMATION_SLOT_EDIT& slot)
													{
														return slot.clip == candidate.animationSlots.front().clip;
													}));
			const bool bBudgetValid =
				("EXACT" == candidate.animationEndPolicy && 0u == iZeroPlay && 0u == iLoops &&
				 (iKnownWallMs > iDurationMs ? iKnownWallMs - iDurationMs : iDurationMs - iKnownWallMs) <= 2u &&
				 static_cast<int64_t>(static_cast<uint64_t>(std::llround(
					 static_cast<double>(candidate.animationSlots.back().playMs) /
					 candidate.animationSlots.back().playRate))) +
						 static_cast<int64_t>(iDurationMs) - static_cast<int64_t>(iKnownWallMs) >
					 0) ||
				("HOLD_LAST_POSE" == candidate.animationEndPolicy && iZeroPlay <= 1u && 0u == iLoops &&
				 iKnownWallMs < iDurationMs + 2u && (0u == iZeroPlay || iKnownWallMs < iDurationMs)) ||
				("LOOP_TO_STAGE_END" == candidate.animationEndPolicy && 1u == iZeroPlay && 1u == iLoops &&
				 iKnownWallMs < iDurationMs);

			if (!bRepeatedClipContract || !bBudgetValid)
			{
				status =
					!bRepeatedClipContract
						? "Valtan Animation slot edit rejected: repeatCount must describe explicit repetitions of one clip."
						: "Valtan Animation slot edit rejected: the slot wall clock does not match the Stage duration/end policy.";
				return false;
			}
		}

		for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue : current.productCues)
		{
			if (!cue.strClipOccurrenceId.empty() && OccurrenceIds.end() == OccurrenceIds.find(cue.strClipOccurrenceId))
			{
				status = "Valtan Animation slot edit rejected: Effect cue " + cue.strOccurrenceId +
						 " still references removed slot " + cue.strClipOccurrenceId + ".";
				return false;
			}
		}
	}

	if (candidate.actions.size() != current.actions.size() ||
		candidate.productCues.size() != current.productCues.size())
	{
		status = "Valtan stage edit rejected: joined action/effect inventory is read-only.";
		return false;
	}

	bool releaseChanged = false;

	for (size_t index = 0u; index < current.actions.size(); ++index)
	{
		const VALTAN_STAGE_ACTION_VIEW& savedAction = current.actions[index];
		const VALTAN_STAGE_ACTION_VIEW& draftAction = candidate.actions[index];

		if (!EqualValtanActionStableFields(savedAction, draftAction))
		{
			status = "Valtan stage action edit rejected: trigger, kind, target and stable value are read-only.";
			return false;
		}

		const bool isRelease = "RELEASE_GRABBED_PLAYERS" == savedAction.strKind;

		if (!isRelease)
		{
			if (draftAction.strReleaseMode != savedAction.strReleaseMode ||
				draftAction.fSpeedMps != savedAction.fSpeedMps || draftAction.iDurationMs != savedAction.iDurationMs ||
				draftAction.fYawOffsetDegrees != savedAction.fYawOffsetDegrees)
			{
				status = "Only RELEASE_GRABBED_PLAYERS policy is editable in Workbench.";
				return false;
			}

			continue;
		}

		const bool hold = "HOLD" == draftAction.strReleaseMode && 0.f == draftAction.fSpeedMps &&
						  0u == draftAction.iDurationMs && 0.f == draftAction.fYawOffsetDegrees;
		const bool launchDirectionValid =
			("OPPOSITE_KNOCKBACK" == draftAction.strReleaseMode && 0.f == draftAction.fYawOffsetDegrees) ||
			("ARENA_EJECTION" == draftAction.strReleaseMode && std::isfinite(draftAction.fYawOffsetDegrees) &&
			 std::abs(draftAction.fYawOffsetDegrees) <= 180.f);
		const bool launch = launchDirectionValid && draftAction.fSpeedMps > 0.f && draftAction.fSpeedMps <= 50.f &&
							draftAction.iDurationMs > 0u && draftAction.iDurationMs <= 5000u;

		if (!std::isfinite(draftAction.fSpeedMps) || (!hold && !launch))
		{
			status = "Grabbed-player release mode, speed, duration or yaw is invalid.";
			return false;
		}

		releaseChanged = releaseChanged || draftAction.strReleaseMode != savedAction.strReleaseMode ||
						 draftAction.fSpeedMps != savedAction.fSpeedMps ||
						 draftAction.iDurationMs != savedAction.iDurationMs ||
						 draftAction.fYawOffsetDegrees != savedAction.fYawOffsetDegrees;
	}

	bool effectYawChanged = false;

	for (size_t index = 0u; index < current.productCues.size(); ++index)
	{
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& savedCue = current.productCues[index];
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& draftCue = candidate.productCues[index];

		if (!EqualValtanCueExceptLocalYaw(savedCue, draftCue) || draftCue.strOccurrenceId.empty() ||
			draftCue.strPatternId != patternId || draftCue.strStageId != stageId)
		{
			status =
				"Valtan Effect cue edit rejected: stable occurrence, asset, anchor, policies, timing and non-Y transform are read-only.";
			return false;
		}

		const float yaw = draftCue.LocalTransform.vRotationDegrees.y;

		if (!std::isfinite(yaw) || std::abs(yaw) > 180.f)
		{
			status = "Valtan Effect local Y rotation must be finite and within -180..180 degrees.";
			return false;
		}

		effectYawChanged = effectYawChanged || yaw != savedCue.LocalTransform.vRotationDegrees.y;
	}

	if (candidate.durationMs < 1u || candidate.durationMs > 600000u)
	{
		status = "Valtan stage duration must be between 1 and 600000 ms.";
		return false;
	}

	if (!current.durationEditable && durationChanged)
	{
		status = "Valtan Stage duration is locked by its typed gameplay policy: " + patternId + "/" + stageId + ".";
		return false;
	}

	const bool portalRushMotionChanged = candidate.portalRetargetDelayMs != current.portalRetargetDelayMs ||
										 candidate.portalSpeedMps != current.portalSpeedMps ||
										 candidate.portalDistanceM != current.portalDistanceM;
	const bool portalRushSweepChanged = candidate.hitCount != current.hitCount ||
										candidate.hitIntervalMs != current.hitIntervalMs ||
										candidate.hitDelayMs != current.hitDelayMs || hitOffsetsChanged;

	if (portalRushMotion && (durationChanged || portalRushMotionChanged || portalRushSweepChanged))
	{
		status = "VALTAN_WARP Stage clock, rush motion, and swept-hit timing are owned by Warp Rush — All 8 Legs.";
		return false;
	}

	if (portalRushMotion)
	{
		const bool finiteMotion = std::isfinite(candidate.portalSpeedMps) && std::isfinite(candidate.portalDistanceM);
		const double travelEndMs = finiteMotion && candidate.portalSpeedMps > 0.0
									   ? static_cast<double>(candidate.portalRetargetDelayMs) +
											 candidate.portalDistanceM / candidate.portalSpeedMps * 1000.0
									   : numeric_limits<double>::infinity();
		bool sweptOffsetsValid = !candidate.hitOffsetsMs.empty();
		uint32_t expectedOffsetMs = candidate.portalRetargetDelayMs;

		for (const uint32_t offsetMs : candidate.hitOffsetsMs)
		{
			sweptOffsetsValid =
				sweptOffsetsValid && offsetMs == expectedOffsetMs && static_cast<double>(offsetMs) < travelEndMs;
			expectedOffsetMs += 50u;
		}

		sweptOffsetsValid = sweptOffsetsValid && static_cast<double>(expectedOffsetMs) + 0.000001 >= travelEndMs;

		if (!finiteMotion || candidate.portalSpeedMps <= 0.0 || candidate.portalSpeedMps > 1000.0 ||
			candidate.portalDistanceM <= 0.0 || candidate.portalDistanceM > 1000.0 ||
			travelEndMs > static_cast<double>(candidate.durationMs) + 0.000001 || !sweptOffsetsValid)
		{
			status =
				"Valtan portal rush requires finite delay/speed/distance inside the stage clock and 50 ms swept-hit offsets beginning at the retarget delay.";
			return false;
		}
	}
	else if (
		candidate.portalRetargetDelayMs != current.portalRetargetDelayMs ||
		candidate.portalSpeedMps != current.portalSpeedMps || candidate.portalDistanceM != current.portalDistanceM)
	{
		status = "Valtan non-portal motion fields are read-only in Workbench.";
		return false;
	}

	const bool hitChanged =
		candidate.hitShape != current.hitShape || candidate.hitOuterRadius != current.hitOuterRadius ||
		candidate.hitInnerRadius != current.hitInnerRadius || candidate.hitAngleDegrees != current.hitAngleDegrees ||
		candidate.hitLength != current.hitLength || candidate.hitHalfWidth != current.hitHalfWidth ||
		candidate.hitCount != current.hitCount || candidate.hitIntervalMs != current.hitIntervalMs ||
		candidate.hitDelayMs != current.hitDelayMs || hitOffsetsChanged ||
		candidate.hasHitAnchor != current.hasHitAnchor || candidate.hitAnchorKind != current.hitAnchorKind ||
		candidate.hitAnchorForwardOffsetM != current.hitAnchorForwardOffsetM ||
		candidate.hitAnchorRightOffsetM != current.hitAnchorRightOffsetM ||
		candidate.hitAnchorYawOffsetDegrees != current.hitAnchorYawOffsetDegrees ||
		candidate.hasHitActivation != current.hasHitActivation ||
		candidate.hitActivationStartMs != current.hitActivationStartMs ||
		candidate.hitActivationLifetimeMs != current.hitActivationLifetimeMs ||
		candidate.damageProfileId != current.damageProfileId || candidate.pushRangeM != current.pushRangeM ||
		candidate.pushMs != current.pushMs || candidate.knockdown != current.knockdown ||
		candidate.downMs != current.downMs || responseChanged || gripLocalOffsetChanged;

	if (!current.attackContacts.empty() && hitChanged)
	{
		status =
			"Valtan per-contact Collider is read-only in the common Stage editor; edit its typed contact owner to change shape, timing, or damage.";
		return false;
	}

	if (isWaitStage && (stageKindChanged || animationChanged || hitChanged || portalRushMotionChanged ||
						releaseChanged || effectYawChanged))
	{
		status =
			"Valtan WAIT Stage owns only its Server clock. Stage kind, Animation, Collider, motion, action, and Effect edits are rejected.";
		return false;
	}

	const bool currentHasCollider = "NONE" != current.hitShape;
	const bool candidateHasCollider = "NONE" != candidate.hitShape;
	const bool colliderAdded = hitChanged && !currentHasCollider && candidateHasCollider;
	const bool colliderTuned = hitChanged && currentHasCollider && candidateHasCollider;
	const bool colliderRemoved = hitChanged && currentHasCollider && !candidateHasCollider;
	const string admissionState = pattern->strAdmissionState.empty() ? "UNSPECIFIED" : pattern->strAdmissionState;

	if (colliderAdded && !current.colliderAddAdmitted)
	{
		status =
			"Valtan collider Add rejected: " + patternId + " admission is " + admissionState +
			". New collider Add requires a non-WAIT MANUAL_SERVER_TEST Stage. Create a manual test Pattern from this Sequence first.";
		return false;
	}

	if (colliderTuned && !current.colliderTuneAdmitted)
	{
		status = "Valtan collider Tune rejected: " + patternId + "/" + stageId + " admission is " + admissionState +
				 " and does not own an existing non-WAIT collider.";
		return false;
	}

	if (colliderRemoved && "CAPTURE" == current.playerResponse)
	{
		status =
			"Valtan capture collider removal is a multi-owner transaction: its grab branches, held-player attachment, and release actions must be removed together. Geometry-only removal is blocked.";
		return false;
	}

	if (colliderRemoved && !current.colliderRemoveAdmitted)
	{
		status =
			"Valtan collider Remove rejected: " + patternId + " admission is " + admissionState +
			". Collider Remove requires a non-WAIT MANUAL_SERVER_TEST Stage; canonical colliders may only be tuned in place.";
		return false;
	}

	if (hitChanged && !colliderAdded && !colliderTuned && !colliderRemoved)
	{
		status =
			"Valtan collider edit rejected: the draft does not describe one admitted Add, Tune, or Remove transition.";
		return false;
	}

	if (!Is_ValtanStageGeometryValid(candidate))
	{
		status = "Valtan stage collider geometry is invalid: " + patternId + "/" + stageId + ".";
		return false;
	}

	const bool finiteHitAnchor = std::isfinite(candidate.hitAnchorForwardOffsetM) &&
								 std::isfinite(candidate.hitAnchorRightOffsetM) &&
								 std::isfinite(candidate.hitAnchorYawOffsetDegrees);
	const bool hitAnchorValid =
		candidate.hasHitAnchor
			? (candidateHasCollider && finiteHitAnchor &&
			   ("BOSS_CURRENT" == candidate.hitAnchorKind || "STAGE_ORIGIN" == candidate.hitAnchorKind) &&
			   std::abs(candidate.hitAnchorForwardOffsetM) <= 1000.0 &&
			   std::abs(candidate.hitAnchorRightOffsetM) <= 1000.0 &&
			   std::abs(candidate.hitAnchorYawOffsetDegrees) <= 360.0)
			: ("BOSS_CURRENT" == candidate.hitAnchorKind && 0.0 == candidate.hitAnchorForwardOffsetM &&
			   0.0 == candidate.hitAnchorRightOffsetM && 0.0 == candidate.hitAnchorYawOffsetDegrees);

	if (!hitAnchorValid)
	{
		status = "Valtan stage hit anchor is invalid: " + patternId + "/" + stageId + ".";
		return false;
	}

	const bool hitActivationValid =
		candidate.hasHitActivation
			? (candidateHasCollider && 0u == candidate.hitCount && 0u == candidate.hitIntervalMs &&
			   0u == candidate.hitDelayMs && candidate.hitOffsetsMs.empty() &&
			   candidate.hitActivationLifetimeMs >= 1u &&
			   static_cast<uint64_t>(candidate.hitActivationStartMs) + candidate.hitActivationLifetimeMs <=
				   candidate.durationMs)
			: (0u == candidate.hitActivationStartMs && 0u == candidate.hitActivationLifetimeMs);

	if (!hitActivationValid)
	{
		status =
			"Valtan ACTIVE_WINDOW requires a non-NONE collider, a zeroed pulse schedule, and start + lifetime inside the Stage clock: " +
			patternId + "/" + stageId + ".";
		return false;
	}

	if ("NONE" == candidate.hitShape)
	{
		if ("CAPTURE" == current.playerResponse && "NONE" != current.hitShape)
		{
			status =
				"Valtan capture collider removal is a multi-owner transaction: its grab branches, held-player attachment, and release actions must be removed together. Geometry-only removal is blocked.";
			return false;
		}

		// 판단 5. candidate.hitOffsetsMs에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
		// 실패 조건 1. 판정 종류가 NONE인 단계에는 타격 횟수·간격·시작 지연을 붙일 수 없다.
		// 실패 조건 2. 밀침·다운·잡기 같은 플레이어 반응 값도 남기지 않아야 판정 없는 단계로 복원된다.
		if (0u != candidate.hitCount || 0u != candidate.hitIntervalMs || 0u != candidate.hitDelayMs ||
			!candidate.hitOffsetsMs.empty() || candidate.hasHitAnchor || candidate.hasHitActivation ||
			!candidate.damageProfileId.empty() || 0.0 != candidate.pushRangeM || 0u != candidate.pushMs ||
			candidate.knockdown || 0u != candidate.downMs || "DAMAGE" != candidate.playerResponse ||
			"NONE" != candidate.attachmentSlot || candidate.hasGripLocalOffset || 0.0 != candidate.gripForwardM ||
			0.0 != candidate.gripUpM || 0.0 != candidate.gripRightM)
		{
			status = "Valtan NONE stage cannot own a hit schedule or player reaction.";
			return false;
		}
	}
	else
	{
		const bool damageProfileKnown = std::any_of(
			m_damageProfiles.begin(),
			m_damageProfiles.end(),
			[&candidate](const DAMAGE_EDIT& profile)
			{
				return profile.damageProfileId == candidate.damageProfileId &&
					   0u == profile.damageProfileId.rfind("damage.valtan.", 0u);
			});
		const bool explicitOffsets = !candidate.hitOffsetsMs.empty();
		const bool explicitScheduleValid =
			explicitOffsets && candidate.hitOffsetsMs.size() <= 64u &&
			candidate.hitCount == candidate.hitOffsetsMs.size() && 0u == candidate.hitIntervalMs &&
			0u == candidate.hitDelayMs && candidate.hitOffsetsMs.back() < candidate.durationMs &&
			candidate.hitOffsetsMs.end() == std::adjacent_find(
												candidate.hitOffsetsMs.begin(),
												candidate.hitOffsetsMs.end(),
												[](const uint32_t left, const uint32_t right)
												{
													return left >= right;
												});
		const uint64_t finalIntervalHit =
			static_cast<uint64_t>(candidate.hitDelayMs) +
			static_cast<uint64_t>(candidate.hitCount - (0u == candidate.hitCount ? 0u : 1u)) * candidate.hitIntervalMs;
		const bool intervalScheduleValid =
			!explicitOffsets && candidate.hitCount > 0u && candidate.hitCount <= 64u &&
			(1u == candidate.hitCount ? 0u == candidate.hitIntervalMs : candidate.hitIntervalMs > 0u) &&
			finalIntervalHit < candidate.durationMs;
		const bool validPush = std::isfinite(candidate.pushRangeM) && std::abs(candidate.pushRangeM) <= 20.0 &&
							   candidate.pushMs <= 600000u && candidate.downMs <= 600000u &&
							   ((0.0 == candidate.pushRangeM) == (0u == candidate.pushMs)) &&
							   (candidate.knockdown == (0u != candidate.downMs));
		const bool finiteGripLocalOffset =
			std::isfinite(candidate.gripForwardM) && std::isfinite(candidate.gripUpM) &&
			std::isfinite(candidate.gripRightM) &&
			std::abs(candidate.gripForwardM) <= CPlayerHandGripTransform::MAX_GRIP_OFFSET_COMPONENT_M &&
			std::abs(candidate.gripUpM) <= CPlayerHandGripTransform::MAX_GRIP_OFFSET_COMPONENT_M &&
			std::abs(candidate.gripRightM) <= CPlayerHandGripTransform::MAX_GRIP_OFFSET_COMPONENT_M;
		const bool typedResponseValid =
			("DAMAGE" == candidate.playerResponse && "NONE" == candidate.attachmentSlot &&
			 !candidate.hasGripLocalOffset && 0.0 == candidate.gripForwardM && 0.0 == candidate.gripUpM &&
			 0.0 == candidate.gripRightM) ||
			("CAPTURE" == candidate.playerResponse && "BOSS_LEFT_HAND" == candidate.attachmentSlot &&
			 candidate.hasGripLocalOffset && finiteGripLocalOffset);
		const bool captureReactionValid =
			"CAPTURE" != candidate.playerResponse ||
			(0.0 == candidate.pushRangeM && 0u == candidate.pushMs && !candidate.knockdown && 0u == candidate.downMs);
		const bool pulseScheduleValid = !candidate.hasHitActivation && (explicitScheduleValid || intervalScheduleValid);

		if ((!candidate.hasHitActivation && !pulseScheduleValid) ||
			(candidate.hasHitActivation && (!candidate.hitOffsetsMs.empty() || 0u != candidate.hitCount ||
											0u != candidate.hitIntervalMs || 0u != candidate.hitDelayMs)) ||
			candidate.damageProfileId.empty() || !damageProfileKnown || !validPush || !typedResponseValid ||
			!captureReactionValid)
		{
			status = "Valtan stage hit schedule or player reaction is invalid: " + patternId + "/" + stageId + ".";
			return false;
		}
	}

	if (responseChanged)
	{
		const bool ownsRelease = std::any_of(
			pattern->Stages.begin(),
			pattern->Stages.end(),
			[](const VALTAN_STAGE_VIEW& owner)
			{
				return owner.Actions.end() != std::find_if(
												  owner.Actions.begin(),
												  owner.Actions.end(),
												  [](const VALTAN_STAGE_ACTION_VIEW& action)
												  {
													  return "RELEASE_GRABBED_PLAYERS" == action.strKind;
												  });
			});
		const bool addCapture = "DAMAGE" == current.playerResponse && "CAPTURE" == candidate.playerResponse &&
								"BOSS_LEFT_HAND" == candidate.attachmentSlot && ownsRelease;

		if (!addCapture)
		{
			status =
				"Valtan Collider response edit rejected: only Damage -> Grab inside an existing typed left-hand capture/release Pattern is admitted. Removing Capture requires the whole grab topology transaction.";
			return false;
		}
	}

	if (!LostArk::Shared::Validate_StageAttackContacts(
			candidate.attackContacts,
			candidate.durationMs,
			candidate.hitOffsetsMs,
			candidate.hitCount,
			candidate.hitDelayMs,
			candidate.hitIntervalMs) ||
		(!candidate.attackContacts.empty() &&
		 (candidate.hasHitActivation || candidate.playerResponse != "DAMAGE" || candidate.hitShape == "NONE")))
	{
		status = "Valtan stage edit rejected: preserve the admitted per-contact hit schedule and authority.";
		return false;
	}

	if (!stageKindChanged && !durationChanged && !hitChanged && !portalRushMotionChanged && !releaseChanged &&
		!effectYawChanged && !animationChanged)
	{
		status = "Valtan stage draft is unchanged.";
		return true;
	}

	stage->strStageKind = candidate.stageKind;
	stage->iDurationMs = candidate.durationMs;
	stage->strHitShape = candidate.hitShape;
	stage->fHitOuterRadius = static_cast<float>(candidate.hitOuterRadius);
	stage->fHitInnerRadius = static_cast<float>(candidate.hitInnerRadius);
	stage->fHitAngleDegrees = static_cast<float>(candidate.hitAngleDegrees);
	stage->fHitLength = static_cast<float>(candidate.hitLength);
	stage->fHitHalfWidth = static_cast<float>(candidate.hitHalfWidth);
	stage->iHitCount = candidate.hitCount;
	stage->iHitIntervalMs = candidate.hitIntervalMs;
	stage->iHitDelayMs = candidate.hitDelayMs;
	stage->HitOffsetsMs = candidate.hitOffsetsMs;
	stage->AttackContacts = candidate.attackContacts;
	stage->bHasHitAnchor = candidate.hasHitAnchor;
	stage->strHitAnchorKind = candidate.hitAnchorKind;
	stage->fHitAnchorForwardOffsetM = static_cast<float>(candidate.hitAnchorForwardOffsetM);
	stage->fHitAnchorRightOffsetM = static_cast<float>(candidate.hitAnchorRightOffsetM);
	stage->fHitAnchorYawOffsetDegrees = static_cast<float>(candidate.hitAnchorYawOffsetDegrees);
	stage->bHasHitActivation = candidate.hasHitActivation;
	stage->iHitActivationStartMs = candidate.hitActivationStartMs;
	stage->iHitActivationLifetimeMs = candidate.hitActivationLifetimeMs;
	stage->strServerDamageProfileId = candidate.damageProfileId;
	stage->fPushRangeM = static_cast<float>(candidate.pushRangeM);
	stage->iPushMs = candidate.pushMs;
	stage->bKnockdown = candidate.knockdown;
	stage->iDownMs = candidate.downMs;
	stage->strPlayerResponse = candidate.playerResponse;
	stage->strAttachmentSlot = candidate.attachmentSlot;
	stage->GripLocalOffset.reset();

	if (candidate.hasGripLocalOffset)
	{
		PLAYER_HAND_GRIP_LOCAL_OFFSET offset;
		offset.fForwardM = static_cast<float>(candidate.gripForwardM);
		offset.fUpM = static_cast<float>(candidate.gripUpM);
		offset.fRightM = static_cast<float>(candidate.gripRightM);
		stage->GripLocalOffset = offset;
	}

	if (portalRushMotion && stage->Motion.has_value())
	{
		stage->Motion->iRetargetDelayMs = candidate.portalRetargetDelayMs;
		stage->Motion->fSpeedMps = static_cast<float>(candidate.portalSpeedMps);
		stage->Motion->fDistance = static_cast<float>(candidate.portalDistanceM);
	}

	stage->Actions = candidate.actions;

	if (stageKindChanged && "GROGGY" != current.stageKind && "GROGGY" == candidate.stageKind)
	{
		/* Entering GROGGY is independently saveable before a Counter edge is
		   authored, so the Stage kind owns its closed flag transition. */
		Add_ValtanClosedFlagActions(*stage, "boss.flag.groggy");
	}
	else if (stageKindChanged && "GROGGY" == current.stageKind && "GROGGY" != candidate.stageKind)
	{
		/* Apply the draft Actions first, then remove the paired Groggy flag.
		   Otherwise the unmodified candidate would restore the flag that this
		   typed Stage-kind transition owns.  The Python transaction applies the
		   same rule to its staged document. */
		Remove_ValtanFlagActions(*stage, "boss.flag.groggy");
	}

	const auto ApplyCueYaw = [&candidate](VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue)
	{
		const auto found = std::find_if(
			candidate.productCues.begin(),
			candidate.productCues.end(),
			[&cue](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& draftCue)
			{
				return draftCue.strOccurrenceId == cue.strOccurrenceId;
			});

		if (candidate.productCues.end() != found)
		{
			cue.LocalTransform.vRotationDegrees.y = found->LocalTransform.vRotationDegrees.y;
		}
	};

	for (VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue : stage->ProductCues)
	{
		ApplyCueYaw(cue);
	}

	for (VALTAN_CLIP_OCCURRENCE_VIEW& occurrence : stage->ClipOccurrences)
	{
		for (VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue : occurrence.ProductCues)
		{
			ApplyCueYaw(cue);
		}
	}

	if (animationClockChanged)
	{
		if (candidate.animationSlots.empty())
		{
			stage->ClipOccurrences.clear();
			stage->strAnimationEndPolicy = "NONE";
			stage->iAuthoringRepeatCount = 0u;
			stage->bSuppressAnimation = true;
		}
		else
		{
			vector<VALTAN_CLIP_OCCURRENCE_VIEW> Slots;
			Slots.reserve(candidate.animationSlots.size());
			uint64_t iKnownWallMs = 0u;

			// 판단 6. Slots에 넣을 값은 candidate.animationSlots의 각 항목에서 가져온다.
			for (const ANIMATION_SLOT_EDIT& source : candidate.animationSlots)
			{
				VALTAN_CLIP_OCCURRENCE_VIEW slot{};
				slot.strClipOccurrenceId = source.clipOccurrenceId;
				slot.strClipName = source.clip;
				slot.strMappingBasis = source.mappingBasis;
				slot.iSourceStartMs = source.sourceStartMs;
				slot.iPlayMs = source.playMs;
				slot.fPlayRate = static_cast<float>(source.playRate);
				slot.bLoop = source.repeatUntilStageEnd;

				if (0u != source.playMs)
				{
					slot.iAuthoringWallMs =
						static_cast<uint32_t>((std::min)(static_cast<uint64_t>(std::llround(
															 static_cast<double>(source.playMs) / source.playRate)),
														 static_cast<uint64_t>((numeric_limits<uint32_t>::max)())));
					iKnownWallMs += slot.iAuthoringWallMs;
				}
				else
				{
					slot.iAuthoringWallMs = 0u;
				}

				const auto Existing = std::find_if(
					stage->ClipOccurrences.begin(),
					stage->ClipOccurrences.end(),
					[&source](const VALTAN_CLIP_OCCURRENCE_VIEW& candidateSlot)
					{
						return candidateSlot.strClipOccurrenceId == source.clipOccurrenceId;
					});

				// 판단 6-1. Existing가 stage->ClipOccurrences의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
				if (Existing != stage->ClipOccurrences.end())
				{
					slot.ProductCues = Existing->ProductCues;
				}

				Slots.push_back(std::move(slot));
			}

			const auto Unknown = std::find_if(
				Slots.begin(),
				Slots.end(),
				[](const VALTAN_CLIP_OCCURRENCE_VIEW& Slot)
				{
					return 0u == Slot.iPlayMs;
				});

			if ("LOOP_TO_STAGE_END" == candidate.animationEndPolicy)
			{
				Unknown->iAuthoringWallMs =
					static_cast<uint32_t>(static_cast<uint64_t>(candidate.durationMs) - iKnownWallMs);
				iKnownWallMs = candidate.durationMs;
			}
			else if ("HOLD_LAST_POSE" == candidate.animationEndPolicy)
			{
				// 판단 7. Unknown가 Slots의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
				if (Unknown != Slots.end())
				{
					Unknown->iAuthoringWallMs =
						static_cast<uint32_t>(static_cast<uint64_t>(candidate.durationMs) - iKnownWallMs);
				}
				else if (iKnownWallMs < candidate.durationMs)
				{
					Slots.back().iAuthoringWallMs +=
						static_cast<uint32_t>(static_cast<uint64_t>(candidate.durationMs) - iKnownWallMs);
				}

				iKnownWallMs = candidate.durationMs;
			}
			else
			{
				const int64_t iDifference =
					static_cast<int64_t>(candidate.durationMs) - static_cast<int64_t>(iKnownWallMs);

				Slots.back().iAuthoringWallMs =
					static_cast<uint32_t>(static_cast<int64_t>(Slots.back().iAuthoringWallMs) + iDifference);
				iKnownWallMs = candidate.durationMs;
			}

			stage->ClipOccurrences = std::move(Slots);
			stage->strAnimationEndPolicy = candidate.animationEndPolicy;
			stage->iAuthoringRepeatCount = candidate.animationRepeatCount;
			stage->bSuppressAnimation = false;
		}
	}

	MarkDirty(true);
	status = "Staged typed Server gameplay edit for " + patternId + "/" + stageId +
			 ". Press Save to validate the joined revision before Product generation.";

	return true;
}

// true 값을 m_dirty에 기록한다. 입력 patternId와 sourceStageId, sourceStage를 Set_ValtanStageDraft에 전달한다.
bool CBalanceTool::Set_ValtanAnimationTransferDrafts(
	const string& patternId,
	const string& sourceStageId,
	const PATTERN_STAGE_EDIT& sourceStage,
	const string& targetStageId,
	const PATTERN_STAGE_EDIT& targetStage,
	string& status)
{
	if (sourceStageId.empty() || targetStageId.empty() || sourceStageId == targetStageId)
	{
		status = "Animation transfer requires two distinct stable Stage owners.";
		return false;
	}

	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Animation Stage transfer", status))
	{
		return false;
	}

	VALTAN_PATTERN_VIEW* const pPattern = Find_ValtanPattern(m_valtanPatternTree, patternId);

	if (nullptr == pPattern || !pPattern->bAuthoringMasterManaged ||
		nullptr == Find_ValtanStage(*pPattern, sourceStageId) || nullptr == Find_ValtanStage(*pPattern, targetStageId))
	{
		status = "Animation transfer requires two admitted Stages in one authoring-master Pattern: " + patternId + ".";
		return false;
	}

	/* Both ordinary setters are fail-before-mutation for their own Stage.  Keep
	   the enclosing Pattern plus dirty metadata so the two-Stage command also
	   has rollback semantics if the second admission ever rejects. */
	const VALTAN_PATTERN_VIEW PatternBefore = *pPattern;
	const bool bDirtyBefore = m_dirty;
	const uint64_t iDraftGenerationBefore = m_valtanDraftGeneration;
	const bool bValidatedBefore = m_valtanDraftValidated;
	const string CandidateRevisionBefore = m_valtanCandidateRevision;
	const string CandidateApplyClassBefore = m_valtanCandidateApplyClass;
	string SourceStatus;

	if (!Set_ValtanStageDraft(patternId, sourceStageId, sourceStage, SourceStatus))
	{
		status = "Animation transfer source rejected: " + SourceStatus;
		return false;
	}

	string TargetStatus;

	if (!Set_ValtanStageDraft(patternId, targetStageId, targetStage, TargetStatus))
	{
		VALTAN_PATTERN_VIEW* const pRollbackPattern = Find_ValtanPattern(m_valtanPatternTree, patternId);

		if (nullptr != pRollbackPattern)
		{
			*pRollbackPattern = PatternBefore;
		}

		m_dirty = bDirtyBefore;
		m_valtanDraftGeneration = iDraftGenerationBefore;
		m_valtanDraftValidated = bValidatedBefore;
		m_valtanCandidateRevision = CandidateRevisionBefore;
		m_valtanCandidateApplyClass = CandidateApplyClassBefore;
		status = "Animation transfer target rejected; the source Stage was restored: " + TargetStatus;
		return false;
	}

	/* One drag is one document command even though two Stage setters performed
	   the value validation. */
	m_dirty = true;
	m_valtanDraftGeneration = iDraftGenerationBefore + 1u;
	m_valtanDraftValidated = false;
	m_valtanCandidateRevision.clear();
	m_valtanCandidateApplyClass.clear();
	status = "Staged one atomic cross-Stage Animation occurrence transfer.";

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Stage_PastedPresentationBoxes(ValtanActionWorkbench.cpp)
// 0u 값이 sourceActionId와 같은 경우 또는 sourceSequenceIndex 값이 4096u 초과인 경우 false를 반환한다. 입력 patternId와 stageId, candidate를 Set_ValtanStageDraft에 전달한다.
bool CBalanceTool::Set_ValtanStageSequenceDraft(
	const string& patternId,
	const string& stageId,
	const uint32_t sourceActionId,
	const uint32_t sourceSequenceIndex,
	const PATTERN_STAGE_EDIT& candidate,
	string& status)
{
	if (0u == sourceActionId || sourceSequenceIndex > 4096u)
	{
		status = "Valtan Sequence source requires action 1..UINT32 and sequence 0..4096.";
		return false;
	}

	VALTAN_PATTERN_VIEW* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);

	// 판단 1. pattern의 멤버 PresentationSources에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pattern || !pattern->bAuthoringMasterManaged)
	{
		status = "Valtan Sequence assignment requires one authoring-master Pattern: " + patternId + ".";
		return false;
	}

	const auto ExistingSource = std::find_if(
		pattern->PresentationSources.begin(),
		pattern->PresentationSources.end(),
		[sourceActionId, sourceSequenceIndex](const VALTAN_PRESENTATION_SOURCE_VIEW& Source)
		{
			return Source.iSourceActionId == sourceActionId && Source.iSequenceIndex == sourceSequenceIndex;
		});
	const bool_t bSourceAlreadyDeclared = pattern->PresentationSources.end() != ExistingSource;
	const bool_t bFirstSource =
		pattern->bManualServerTest && pattern->SourceActionIds.empty() && pattern->PresentationSources.empty();
	const string strRole =
		bFirstSource ? "PRIMARY"
					 : "REFERENCE_" + std::to_string(sourceActionId) + "_" + std::to_string(sourceSequenceIndex);

	if (!bSourceAlreadyDeclared && std::any_of(
									   pattern->PresentationSources.begin(),
									   pattern->PresentationSources.end(),
									   [&strRole](const VALTAN_PRESENTATION_SOURCE_VIEW& Source)
									   {
										   return Source.strRole == strRole;
									   }))
	{
		status = "Valtan Sequence source role collides with another exact tuple: " + strRole + ".";
		return false;
	}

	/* Set_ValtanStageDraft validates its value copy and mutates only after every
	   Stage/dependency check succeeds.  Source insertion below is prevalidated
	   and cannot fail, so the two changes form one in-memory transaction. */
	if (!Set_ValtanStageDraft(patternId, stageId, candidate, status))
	{
		return false;
	}

	if (!bSourceAlreadyDeclared)
	{
		if (pattern->SourceActionIds.end() ==
			std::find(pattern->SourceActionIds.begin(), pattern->SourceActionIds.end(), sourceActionId))
		{
			pattern->SourceActionIds.push_back(sourceActionId);
		}

		VALTAN_PRESENTATION_SOURCE_VIEW Source;
		Source.iSourceActionId = sourceActionId;
		Source.iSequenceIndex = sourceSequenceIndex;
		Source.strRole = strRole;
		pattern->PresentationSources.push_back(std::move(Source));

		if (bFirstSource)
		{
			pattern->iSourceSequenceIndex = sourceSequenceIndex;
		}

		MarkDirty(true);
		status += " Added exact Sequence provenance " + std::to_string(sourceActionId) + "/" +
				  std::to_string(sourceSequenceIndex) + ".";
	}

	return true;
}

// 호출 위치 · DerivePortalRushTrailingGapMs
// stage.portalSpeedMps가 유한하지 않은 경우 또는 stage.portalDistanceM가 유한하지 않은 경우 false를 반환한다. stage.hitIntervalMs에 0u 값을 기록한다.
bool CBalanceTool::Normalize_ValtanPortalRushDraft(
	PATTERN_STAGE_EDIT& stage, const uint32_t trailingGapMs, string& status)
{
	if (!stage.portalRushMotionEditable || "PORTAL_TARGET_RUSH" != stage.motionKind)
	{
		status = "Portal-rush normalization requires an admitted PORTAL_TARGET_RUSH Stage.";
		return false;
	}

	// 판단 1. stage.portalSpeedMps가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(stage.portalSpeedMps) || !std::isfinite(stage.portalDistanceM))
	{
		status = "Portal-rush speed and distance must be finite.";
		return false;
	}

	if (stage.portalRetargetDelayMs > 120000u || trailingGapMs > 120000u || stage.portalSpeedMps < 0.1 ||
		stage.portalSpeedMps > 1000.0 || stage.portalDistanceM <= 0.0 || stage.portalDistanceM > 1000.0)
	{
		status =
			"Portal-rush inputs require delay/gap 0..120000 ms, speed 0.1..1000 m/s, and distance greater than 0 up to 1000 m.";
		return false;
	}

	/* Motion persists as float in the canonical tree. Normalize calculations
	   from those exact stored values so save/reload cannot change a ceil edge. */
	stage.portalSpeedMps = static_cast<double>(static_cast<float>(stage.portalSpeedMps));
	stage.portalDistanceM = static_cast<double>(static_cast<float>(stage.portalDistanceM));

	const double travelMs = stage.portalDistanceM / stage.portalSpeedMps * 1000.0;
	const double totalMs =
		static_cast<double>(stage.portalRetargetDelayMs) + travelMs + static_cast<double>(trailingGapMs);

	if (!std::isfinite(travelMs) || !std::isfinite(totalMs) || travelMs <= 0.0 || totalMs <= 0.0 || totalMs > 120000.0)
	{
		status = "Portal-rush delay + distance/speed travel + gap must fit a finite 1..120000 ms Stage clock.";
		return false;
	}

	const double ceiledDurationMs = std::ceil(totalMs);

	if (!std::isfinite(ceiledDurationMs) || ceiledDurationMs < 1.0 || ceiledDurationMs > 120000.0)
	{
		status = "Portal-rush derived Stage clock overflowed the 120000 ms limit.";
		return false;
	}

	stage.durationMs = static_cast<uint32_t>(ceiledDurationMs);

	const double travelEndMs = static_cast<double>(stage.portalRetargetDelayMs) + travelMs;

	stage.hitOffsetsMs.clear();
	uint64_t offsetMs = stage.portalRetargetDelayMs;

	for (; static_cast<double>(offsetMs) < travelEndMs && stage.hitOffsetsMs.size() < 64u; offsetMs += 50u)
	{
		stage.hitOffsetsMs.push_back(static_cast<uint32_t>(offsetMs));
	}

	if (static_cast<double>(offsetMs) < travelEndMs)
	{
		status = "Portal-rush travel exceeds the 64-sample 50 ms swept-hit contract (maximum 3200 ms).";
		return false;
	}

	// 판단 2. stage.hitOffsetsMs에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (stage.hitOffsetsMs.empty())
	{
		status = "Portal-rush normalization did not produce a swept-hit sample.";
		return false;
	}

	stage.hitCount = static_cast<uint32_t>(stage.hitOffsetsMs.size());
	stage.hitIntervalMs = 0u;
	stage.hitDelayMs = 0u;
	status.clear();

	return true;
}

// aggregate 값을 인자 rush에 기록한다.
bool CBalanceTool::Get_ValtanWarpRushDraft(VALTAN_WARP_RUSH_EDIT& rush, string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan WARP rush draft", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* const pattern = Find_ValtanPattern(m_valtanPatternTree, "VALTAN_WARP");

	if (nullptr == pattern || !pattern->bAuthoringMasterManaged)
	{
		status = "VALTAN_WARP is not admitted by the authoring master.";
		return false;
	}

	VALTAN_WARP_RUSH_EDIT aggregate{};
	uint32_t firstLegDurationMs = 0u;
	bool first = true;
	bool firstRepeat = true;

	for (const char* const stageId : VALTAN_WARP_RUSH_STAGE_IDS)
	{
		const VALTAN_STAGE_VIEW* const stage = Find_ValtanStage(*pattern, stageId);

		// 판단 2. stage의 멤버 bHasBodyHiddenWindow에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == stage)
		{
			status = string("VALTAN_WARP is missing required rush leg ") + stageId + ".";
			return false;
		}

		PATTERN_STAGE_EDIT draft = BuildValtanStageDraft(*pattern, *stage);
		uint32_t stageTrailingGapMs = 0u;
		string normalizeStatus;

		if (!DerivePortalRushTrailingGapMs(draft, stageTrailingGapMs, normalizeStatus))
		{
			status =
				string("VALTAN_WARP rush leg has no valid authored trailing gap: ") + stageId + ". " + normalizeStatus;
			return false;
		}

		if (0u != stageTrailingGapMs)
		{
			status = string("VALTAN_WARP rush leg retains a visible post-arrival Stage gap: ") + stageId +
					 ". The cadence requires arrival to own the Stage boundary.";
			return false;
		}

		PATTERN_STAGE_EDIT normalized = draft;

		if (!Normalize_ValtanPortalRushDraft(normalized, 0u, normalizeStatus) ||
			normalized.durationMs != draft.durationMs || normalized.hitOffsetsMs != draft.hitOffsetsMs ||
			normalized.hitCount != draft.hitCount || 0u != draft.hitIntervalMs || 0u != draft.hitDelayMs)
		{
			status = string("VALTAN_WARP rush leg is not a normalized 50 ms Server sweep: ") + stageId + ". " +
					 normalizeStatus;
			return false;
		}

		if (!stage->bHasBodyHiddenWindow || 0u != stage->iBodyHiddenFromMs ||
			stage->iBodyHiddenToMs != draft.portalRetargetDelayMs)
		{
			status = string("VALTAN_WARP rush leg body visibility does not cover its hidden handoff: ") + stageId + ".";
			return false;
		}

		VALTAN_STAGE_VIEW presentation = *stage;
		bool loopWallChanged = false;

		if (!RetargetPortalRushLoopToStageEnd(presentation, draft.durationMs, loopWallChanged, normalizeStatus) ||
			loopWallChanged)
		{
			status = string("VALTAN_WARP rush leg presentation does not follow its Stage clock: ") + stageId + ". " +
					 normalizeStatus;
			return false;
		}

		if (first)
		{
			firstLegDurationMs = draft.durationMs;
			aggregate.retargetDelayMs = draft.portalRetargetDelayMs;
			aggregate.speedMps = draft.portalSpeedMps;
			aggregate.distanceM = draft.portalDistanceM;
			aggregate.hitCount = draft.hitCount;
			first = false;
		}
		else
		{
			if (draft.portalRetargetDelayMs < aggregate.retargetDelayMs)
			{
				status = string("VALTAN_WARP cadence leg starts before the first portal lead: ") + stageId + ".";
				return false;
			}

			const uint32_t portalGapMs = draft.portalRetargetDelayMs - aggregate.retargetDelayMs;

			if (firstRepeat)
			{
				aggregate.legDurationMs = draft.durationMs;
				aggregate.trailingGapMs = portalGapMs;
				firstRepeat = false;
			}

			// 판단 3. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
			if (aggregate.legDurationMs != draft.durationMs || aggregate.trailingGapMs != portalGapMs ||
				std::abs(aggregate.speedMps - draft.portalSpeedMps) > 0.000001 ||
				std::abs(aggregate.distanceM - draft.portalDistanceM) > 0.000001 ||
				aggregate.hitCount != draft.hitCount)
			{
				status =
					"VALTAN_WARP STEP_03..STEP_09 do not share one repeated portal cadence; reload or repair the canonical source before all-leg tuning.";
				return false;
			}
		}
	}

	if (first || firstRepeat || aggregate.legDurationMs != firstLegDurationMs + aggregate.trailingGapMs)
	{
		status = "VALTAN_WARP first/repeated Stage clocks do not encode one portal-gap cadence.";
		return false;
	}

	const VALTAN_STAGE_VIEW* const recovery = Find_ValtanStage(*pattern, "STEP_10");

	if (nullptr == recovery || !recovery->bHasBodyHiddenWindow || 0u != recovery->iBodyHiddenFromMs ||
		recovery->iBodyHiddenToMs != aggregate.trailingGapMs)
	{
		status = "VALTAN_WARP recovery must keep the boss hidden through the final portal linger.";
		return false;
	}

	aggregate.travelMs = aggregate.distanceM / aggregate.speedMps * 1000.0;
	rush = aggregate;
	status.clear();

	return true;
}

// recovery가 null인 경우 false를 반환한다. staged의 내용을 m_valtanPatternTree로 이동해 보관한다. 입력 status와 current를 Get_ValtanWarpRushDraft에 전달한다.
bool CBalanceTool::Set_ValtanWarpRushDraft(const VALTAN_WARP_RUSH_EDIT& rush, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan WARP all-leg edit", status))
	{
		return false;
	}

	VALTAN_WARP_RUSH_EDIT current{};

	if (!Get_ValtanWarpRushDraft(current, status))
	{
		status = "VALTAN_WARP all-leg edit rejected before mutation: " + status;
		return false;
	}

	if (rush.legDurationMs != current.legDurationMs)
	{
		status =
			"VALTAN_WARP all-leg edit rejected before mutation: the aggregate Stage clock changed; refresh Details and retry.";
		return false;
	}

	VALTAN_PATTERN_TREE_VIEW staged = m_valtanPatternTree;
	VALTAN_PATTERN_VIEW* const pattern = Find_ValtanPattern(staged, "VALTAN_WARP");

	if (nullptr == pattern || !pattern->bAuthoringMasterManaged)
	{
		status = "VALTAN_WARP all-leg edit rejected: Pattern is not authoring-master managed.";
		return false;
	}

	bool changed = false;
	bool firstLeg = true;

	for (const char* const stageId : VALTAN_WARP_RUSH_STAGE_IDS)
	{
		VALTAN_STAGE_VIEW* const stage = Find_ValtanStage(*pattern, stageId);

		// 판단 2. stage의 멤버 Motion에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == stage)
		{
			status = string("VALTAN_WARP all-leg edit rejected before mutation: missing ") + stageId + ".";
			return false;
		}

		PATTERN_STAGE_EDIT draft = BuildValtanStageDraft(*pattern, *stage);

		if (!draft.portalRushMotionEditable || "PORTAL_TARGET_RUSH" != draft.motionKind || !stage->Motion.has_value())
		{
			status = string("VALTAN_WARP all-leg edit rejected before mutation: stale or malformed rush leg ") +
					 stageId + ".";
			return false;
		}

		const uint64_t stageDelayMs =
			static_cast<uint64_t>(rush.retargetDelayMs) + (firstLeg ? 0u : static_cast<uint64_t>(rush.trailingGapMs));

		if (stageDelayMs > 120000u)
		{
			status =
				string(
					"VALTAN_WARP all-leg edit rejected before mutation: delay plus portal gap exceeds 120000 ms for ") +
				stageId + ".";
			return false;
		}

		draft.portalRetargetDelayMs = static_cast<uint32_t>(stageDelayMs);
		draft.portalSpeedMps = rush.speedMps;
		draft.portalDistanceM = rush.distanceM;
		string normalizeStatus;

		// 판단 3. RetargetPortalRushLoopToStageEnd도 draft를 사용하므로 먼저 Normalize_ValtanPortalRushDraft의 결과를
		// 확인한다. 이 경우에는 false를 반환한다.
		if (!Normalize_ValtanPortalRushDraft(draft, 0u, normalizeStatus))
		{
			status = string("VALTAN_WARP all-leg edit rejected before mutation: ") + normalizeStatus;
			return false;
		}

		bool loopWallChanged = false;

		if (!RetargetPortalRushLoopToStageEnd(*stage, draft.durationMs, loopWallChanged, normalizeStatus))
		{
			status = string("VALTAN_WARP all-leg edit rejected before mutation: ") + stageId + " " + normalizeStatus;
			return false;
		}

		changed = changed || stage->iDurationMs != draft.durationMs || loopWallChanged ||
				  !stage->bHasBodyHiddenWindow || 0u != stage->iBodyHiddenFromMs ||
				  stage->iBodyHiddenToMs != draft.portalRetargetDelayMs ||
				  stage->Motion->iRetargetDelayMs != draft.portalRetargetDelayMs ||
				  std::abs(stage->Motion->fSpeedMps - static_cast<float>(draft.portalSpeedMps)) > 0.000001f ||
				  std::abs(stage->Motion->fDistance - static_cast<float>(draft.portalDistanceM)) > 0.000001f ||
				  stage->HitOffsetsMs != draft.hitOffsetsMs || stage->iHitCount != draft.hitCount ||
				  0u != stage->iHitIntervalMs || 0u != stage->iHitDelayMs;
		stage->iDurationMs = draft.durationMs;
		stage->bHasBodyHiddenWindow = 0u < draft.portalRetargetDelayMs;
		stage->iBodyHiddenFromMs = 0u;
		stage->iBodyHiddenToMs = draft.portalRetargetDelayMs;
		stage->Motion->iRetargetDelayMs = draft.portalRetargetDelayMs;
		stage->Motion->fSpeedMps = static_cast<float>(draft.portalSpeedMps);
		stage->Motion->fDistance = static_cast<float>(draft.portalDistanceM);
		stage->HitOffsetsMs = draft.hitOffsetsMs;
		stage->iHitCount = draft.hitCount;
		stage->iHitIntervalMs = 0u;
		stage->iHitDelayMs = 0u;
		firstLeg = false;
	}

	VALTAN_STAGE_VIEW* const recovery = Find_ValtanStage(*pattern, "STEP_10");

	if (nullptr == recovery)
	{
		status = "VALTAN_WARP all-leg edit rejected before mutation: missing STEP_10 recovery.";
		return false;
	}

	changed = changed || !recovery->bHasBodyHiddenWindow || 0u != recovery->iBodyHiddenFromMs ||
			  recovery->iBodyHiddenToMs != rush.trailingGapMs;
	recovery->bHasBodyHiddenWindow = 0u < rush.trailingGapMs;
	recovery->iBodyHiddenFromMs = 0u;
	recovery->iBodyHiddenToMs = rush.trailingGapMs;

	if (!changed)
	{
		status = "VALTAN_WARP all eight rush legs are unchanged.";
		return true;
	}

	/* This is the only live-tree mutation: every required Stage was found and
	   normalized in the value copy above before the aggregate is committed. */
	m_valtanPatternTree = std::move(staged);
	MarkDirty(true);
	status =
		"Staged VALTAN_WARP portal lead/speed/distance/next-portal offset, arrival-aligned Stage clocks, hidden handoffs, loop presentation, and 50 ms travel sweeps atomically for STEP_02..STEP_09. Use Save & Apply to validate and activate the data.";

	return true;
}

// 입력 patternId와 m_valtanPatternTree, stageId를 CValtanPatternEffectCueAuthoring::Add에 전달한다.
bool CBalanceTool::Add_ValtanStageEffectCue(
	const string& patternId,
	const string& stageId,
	const string& actionId,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue,
	string& status)
{
	string admissionStatus;
	const bool_t admitted = Require_ValtanAuthoringAdmission("Valtan Effect invocation add", admissionStatus);
	VALTAN_EFFECT_CUE_AUTHORING_CONTEXT context;
	context.eAdmission = admitted ? VALTAN_EFFECT_CUE_AUTHORING_ADMISSION::ADMITTED
								  : VALTAN_EFFECT_CUE_AUTHORING_ADMISSION::DISPLAY_ONLY;
	context.QuerySourceMembership = [](const string& effectAssetId, bool_t& contains, string& queryStatus)
	{
		return CEffectCatalog::Try_ContainsSourceRegistrationFresh(effectAssetId, contains, queryStatus);
	};
	bool_t changed = false;

	// 판단 1. 열람 전용인지와 이펙트가 현재 원본 목록에 있는지를 편집기에 전달한다. 추가를 거부하면 권한 사유를 돌려주고,
	// 성공해도 실제 패턴 트리가 바뀐 경우에만 저장이 필요해진다.
	if (!CValtanPatternEffectCueAuthoring::Add(
			m_valtanPatternTree,
			patternId,
			stageId,
			actionId,
			cue,
			context,
			changed,
			status))
	{
		if (!admitted && !admissionStatus.empty())
		{
			status = admissionStatus;
		}

		return false;
	}

	MarkDirty(changed);

	return true;
}

bool CBalanceTool::Update_ValtanStageEffectCue(
	const string& patternId,
	const string& stageId,
	const string& actionId,
	const string& cueId,
	const string& occurrenceId,
	const VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue,
	string& status)
{
	// 판단 1. 저작 뷰의 권한과 단계·큐 대상을 확인한 뒤 선택한 이펙트 큐의 편집값을 갱신한다.
	string admissionStatus;
	const bool_t admitted = Require_ValtanAuthoringAdmission("Valtan Effect invocation update", admissionStatus);
	VALTAN_EFFECT_CUE_AUTHORING_CONTEXT context;
	context.eAdmission = admitted ? VALTAN_EFFECT_CUE_AUTHORING_ADMISSION::ADMITTED
								  : VALTAN_EFFECT_CUE_AUTHORING_ADMISSION::DISPLAY_ONLY;
	context.QuerySourceMembership = [](const string& effectAssetId, bool_t& contains, string& queryStatus)
	{
		return CEffectCatalog::Try_ContainsSourceRegistrationFresh(effectAssetId, contains, queryStatus);
	};
	bool_t changed = false;

	if (!CValtanPatternEffectCueAuthoring::Update(
			m_valtanPatternTree,
			patternId,
			stageId,
			actionId,
			cueId,
			occurrenceId,
			cue,
			context,
			changed,
			status))
	{
		if (!admitted && !admissionStatus.empty())
		{
			status = admissionStatus;
		}

		return false;
	}

	MarkDirty(changed);

	return true;
}

// 입력 patternId와 m_valtanPatternTree, stageId를 CValtanPatternEffectCueAuthoring::Remove에 전달한다.
bool CBalanceTool::Remove_ValtanStageEffectCue(
	const string& patternId,
	const string& stageId,
	const string& actionId,
	const string& cueId,
	const string& occurrenceId,
	const string& effectAssetId,
	const string& clipOccurrenceId,
	string& status)
{
	string admissionStatus;
	const bool_t admitted = Require_ValtanAuthoringAdmission("Valtan Effect invocation remove", admissionStatus);
	VALTAN_EFFECT_CUE_AUTHORING_CONTEXT context;
	context.eAdmission = admitted ? VALTAN_EFFECT_CUE_AUTHORING_ADMISSION::ADMITTED
								  : VALTAN_EFFECT_CUE_AUTHORING_ADMISSION::DISPLAY_ONLY;
	context.QuerySourceMembership = [](const string& requestedEffectAssetId, bool_t& contains, string& queryStatus)
	{
		return CEffectCatalog::Try_ContainsSourceRegistrationFresh(requestedEffectAssetId, contains, queryStatus);
	};
	bool_t changed = false;

	// 판단 1. 한 단계에서 같은 이펙트가 여러 번 쓰일 수 있다. 큐·발생·클립 ID를 함께 전달해 삭제 대상을 좁히고
	// 실제로 지운 경우에만 초안을 수정 상태로 표시한다.
	if (!CValtanPatternEffectCueAuthoring::Remove(
			m_valtanPatternTree,
			patternId,
			stageId,
			actionId,
			cueId,
			occurrenceId,
			effectAssetId,
			clipOccurrenceId,
			context,
			changed,
			status))
	{
		if (!admitted && !admissionStatus.empty())
		{
			status = admissionStatus;
		}

		return false;
	}

	MarkDirty(changed);

	return true;
}

// 호출 위치 · CBalanceTool::Append_ValtanAnimationClip
// stage->ClipOccurrences가 비어 있지 않은 경우 그리고 stage->iAuthoringRepeatCount 값이 1u 초과인 경우 false를 반환한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Can_AppendValtanAnimationClip(
	const string& patternId,
	const string& stageId,
	const string& clip,
	const uint32_t durationMs,
	const bool asNewStage,
	string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan animation append", status))
	{
		return false;
	}

	if (!Is_ValtanStableAuthoringId(clip) || durationMs < 1u || durationMs > 600000u)
	{
		status = "The physical clip name or native duration is outside the Valtan document contract.";
		return false;
	}

	const VALTAN_PATTERN_VIEW* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	const VALTAN_STAGE_VIEW* stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);

	// 판단 2. pattern의 멤버 Stages에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pattern || nullptr == stage || !pattern->bAuthoringMasterManaged)
	{
		status = "Select a Valtan authoring Pattern and Stage before appending an animation.";
		return false;
	}

	if (asNewStage)
	{
		if (pattern->Stages.size() >= 64u || !Is_ValtanManualStageTopologyLinear(*pattern, status))
		{
			if (pattern->Stages.size() >= 64u)
			{
				status = "The Pattern already has 64 Stages.";
			}

			return false;
		}

		status.clear();
		return true;
	}

	const PATTERN_STAGE_EDIT draft = BuildValtanStageDraft(*pattern, *stage);

	if (!draft.animationEditable || stage->ClipOccurrences.size() >= MAX_BOSS_PATTERN_ANIMATION_CLIPS)
	{
		status = "Select an editable non-WAIT Stage with fewer than 256 animation slots.";
		return false;
	}

	uint64_t wallMs = durationMs;

	for (const VALTAN_CLIP_OCCURRENCE_VIEW& slot : stage->ClipOccurrences)
	{
		// 판단 3. slot.fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (slot.bLoop || slot.iPlayMs == 0u || slot.iPlayMs > 600000u || !std::isfinite(slot.fPlayRate) ||
			slot.fPlayRate <= 0.f || slot.fPlayRate > 16.f)
		{
			status = "Give existing slots an exact Play Duration before appending after them.";
			return false;
		}

		const double slotWallMs = static_cast<double>(slot.iPlayMs) / slot.fPlayRate;

		if (!std::isfinite(slotWallMs) || slotWallMs < 1.0 || slotWallMs > 600000.0)
		{
			status = "An existing animation slot has an invalid wall-clock duration.";
			return false;
		}

		wallMs += static_cast<uint64_t>(std::llround(slotWallMs));
	}

	// Append after the finite clip sequence, consuming any trailing last-pose
	// hold before extending the Stage. Existing clip cuts and event clocks stay
	// unchanged; a repeated sequence still needs an explicit Stage boundary.
	if (!stage->ClipOccurrences.empty() && stage->iAuthoringRepeatCount > 1u)
	{
		status = "This Stage has a repeated sequence. Use Append as Stage to preserve its timing.";
		return false;
	}

	if (wallMs > 600000u || stage->iDurationMs > 600000u)
	{
		status = "The appended animation would exceed the 600-second Stage clock.";
		return false;
	}

	if (draft.portalRushMotionEditable && wallMs > stage->iDurationMs)
	{
		status = "The Warp Rush owner controls this Stage clock; append within its existing duration.";
		return false;
	}

	status.clear();

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Apply_CompositionResourceAppend(ValtanActionWorkbench.cpp)
// Can_AppendValtanAnimationClip에서 patternId, stageId, clip를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool CBalanceTool::Append_ValtanAnimationClip(
	const string& patternId,
	const string& stageId,
	const string& clip,
	const uint32_t durationMs,
	const bool asNewStage,
	VALTAN_PATTERN_VIEW& outPattern,
	string& outStageId,
	string& outOccurrenceId,
	string& status)
{
	if (!Can_AppendValtanAnimationClip(patternId, stageId, clip, durationMs, asNewStage, status))
	{
		return false;
	}

	VALTAN_PATTERN_VIEW* const current = Find_ValtanPattern(m_valtanPatternTree, patternId);
	VALTAN_PATTERN_VIEW candidate = *current;
	string targetStageId = stageId;
	uint64_t identityHash = 1469598103934665603ull;

	for (const unsigned char ch : patternId)
	{
		identityHash ^= ch;
		identityHash *= 1099511628211ull;
	}

	const string identityPrefix = "valtan.resource." + std::to_string(identityHash);

	if (asNewStage)
	{
		bool allocated = false;

		for (uint32_t ordinal = 1u; ordinal <= 9999u && !allocated; ++ordinal)
		{
			targetStageId = "RESOURCE_" + std::to_string(ordinal);

			const string actionId = identityPrefix + ".stage." + std::to_string(ordinal);

			if (nullptr != Find_ValtanStage(candidate, targetStageId))
			{
				continue;
			}

			bool actionExists = false;

			for (const auto* group : {&m_valtanPatternTree.Gimmicks, &m_valtanPatternTree.Rotation})
			{
				for (const VALTAN_PATTERN_VIEW& owner : *group)
				{
					actionExists |= nullptr != Find_ValtanStageByAction(owner, actionId);
				}
			}

			if (actionExists)
			{
				continue;
			}

			if (!InsertValtanManualStageAfter(
					candidate,
					stageId,
					Build_ValtanManualStage(targetStageId, actionId, "ACTIVE", durationMs),
					status))
			{
				return false;
			}

			allocated = true;
		}

		if (!allocated)
		{
			status = "No free stable resource Stage identity remains.";
			return false;
		}
	}

	VALTAN_STAGE_VIEW* const stage = Find_ValtanStage(candidate, targetStageId);

	// 판단 1. stage의 멤버 ClipOccurrences에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == stage)
	{
		status = "The target Stage was lost while preparing the animation; no draft changed.";
		return false;
	}

	identityHash ^= static_cast<unsigned char>('/');
	identityHash *= 1099511628211ull;

	for (const unsigned char ch : targetStageId)
	{
		identityHash ^= ch;
		identityHash *= 1099511628211ull;
	}

	const string occurrencePrefix = "valtan.resource.clip." + std::to_string(identityHash) + ".";
	string occurrenceId;

	for (size_t ordinal = 0u; ordinal <= stage->ClipOccurrences.size(); ++ordinal)
	{
		const string id = occurrencePrefix + std::to_string(ordinal);
		const bool exists = std::any_of(
			stage->ClipOccurrences.begin(),
			stage->ClipOccurrences.end(),
			[&id](const VALTAN_CLIP_OCCURRENCE_VIEW& slot)
			{
				return slot.strClipOccurrenceId == id;
			});

		if (!exists && Is_ValtanStableAuthoringId(id))
		{
			occurrenceId = id;
			break;
		}
	}

	// 판단 2. 빈 배치 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (occurrenceId.empty())
	{
		status = "No free stable animation occurrence identity remains; no draft changed.";
		return false;
	}

	uint64_t wallMs = durationMs;

	for (VALTAN_CLIP_OCCURRENCE_VIEW& slot : stage->ClipOccurrences)
	{
		const auto clipWallMs = static_cast<uint32_t>(std::llround(static_cast<double>(slot.iPlayMs) / slot.fPlayRate));
		slot.iAuthoringWallMs = clipWallMs;
		wallMs += clipWallMs;
	}

	VALTAN_CLIP_OCCURRENCE_VIEW added;
	added.strClipOccurrenceId = occurrenceId;
	added.strClipName = clip;
	added.strMappingBasis = "PROJECT_AUTHORED";
	added.iPlayMs = durationMs;
	added.iAuthoringWallMs = durationMs;
	stage->ClipOccurrences.push_back(std::move(added));
	stage->iDurationMs = (std::max)(stage->iDurationMs, static_cast<uint32_t>(wallMs));
	stage->strAnimationEndPolicy = wallMs == stage->iDurationMs ? "EXACT" : "HOLD_LAST_POSE";
	stage->ClipOccurrences.back().iAuthoringWallMs += stage->iDurationMs - static_cast<uint32_t>(wallMs);
	stage->iAuthoringRepeatCount = 1u;
	stage->bSuppressAnimation = false;

	// Build every output before the single commit. Failed allocation, identity or
	// topology work above leaves the original Pattern, dirty state and revision intact.
	outPattern = candidate;
	outStageId = targetStageId;
	outOccurrenceId = occurrenceId;
	*current = std::move(candidate);
	MarkDirty(true);
	status = "Appended physical animation to the Valtan draft. Save writes the source document.";

	return true;
}

// staged의 내용을 m_valtanPatternTree로 이동해 보관한다.
bool CBalanceTool::Insert_ValtanStageCopyAfter(
	const string& patternId,
	const string& afterStageId,
	const VALTAN_STAGE_VIEW& source,
	VALTAN_STAGE_VIEW& outStage,
	string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Stage Paste", status))
	{
		return false;
	}

	const auto* current = Find_ValtanPattern(m_valtanPatternTree, patternId);

	if (!current || !current->bAuthoringMasterManaged || !current->bManualServerTest || current->Stages.size() >= 64u ||
		!Find_ValtanStage(*current, afterStageId) || !Is_ValtanManualStageTopologyLinear(*current, status))
	{
		status =
			"Stage Paste requires a manual test destination with a selected Stage and fewer than 64 Stages. " + status;
		return false;
	}

	const bool closedGroggy = source.strStageKind == "GROGGY" &&
							  ValtanFlagContractState(source, "boss.flag.groggy") == 1 && source.Actions.size() == 2u;

	if ((!source.Actions.empty() && !closedGroggy) || source.CounterProxy || source.BossResponse || source.Motion ||
		!source.strAimTargetPolicy.empty() || source.strPlayerResponse != "DAMAGE" || !source.AttackContacts.empty() ||
		!source.CombatObjectEffects.empty() || !source.IndependentEffectIds.empty() ||
		std::any_of(
			source.Branches.begin(),
			source.Branches.end(),
			[](const auto& branch)
			{
				return branch.strOutcome != "TIMEOUT";
			}) ||
		(source.strStageKind != "ACTIVE" && source.strStageKind != "WINDUP" && source.strStageKind != "GROGGY") ||
		source.iDurationMs < 1u || source.iDurationMs > 600000u ||
		source.ClipOccurrences.size() > MAX_BOSS_PATTERN_ANIMATION_CLIPS)
	{
		status =
			"Stage Paste preserves shared gameplay: copy ordinary Animation/Effect/Sound/Collider Stages. Counter, World, capture, per-contact and special motion owners require their typed editor.";
		return false;
	}

	uint64_t hash = 1469598103934665603ull;

	for (const unsigned char ch : patternId)
	{
		hash ^= ch;
		hash *= 1099511628211ull;
	}

	const string prefix = "valtan.copy." + std::to_string(hash);
	VALTAN_STAGE_VIEW copy = source;
	bool allocated = false;

	for (unsigned ordinal = 1u; ordinal <= 9999u; ++ordinal)
	{
		copy.strStageId = "COPY_" + std::to_string(ordinal);
		copy.strActionId = prefix + ".stage." + std::to_string(ordinal);

		if (Find_ValtanStage(*current, copy.strStageId))
		{
			continue;
		}

		bool exists = false;

		for (const auto* group : {&m_valtanPatternTree.Gimmicks, &m_valtanPatternTree.Rotation})
		{
			for (const auto& pattern : *group)
			{
				exists |= Find_ValtanStageByAction(pattern, copy.strActionId) != nullptr;
			}
		}

		if (!exists)
		{
			allocated = true;
			break;
		}
	}

	if (!allocated)
	{
		status = "No free Stage identity remains for Paste.";
		return false;
	}

	copy.strSequenceRole = source.strSequenceRole == "WAIT" ? "WAIT" : copy.strStageKind;
	copy.Branches.clear();
	copy.Actions.clear();

	if (closedGroggy)
	{
		Add_ValtanClosedFlagActions(copy, "boss.flag.groggy");
	}

	unordered_map<string, string> clips;

	for (size_t index = 0u; index < copy.ClipOccurrences.size(); ++index)
	{
		auto& clip = copy.ClipOccurrences[index];
		const auto id = copy.strActionId + ".clip." + std::to_string(index + 1u);

		// 판단 2. clips의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!clips.emplace(clip.strClipOccurrenceId, id).second)
		{
			status = "Stage Paste found duplicate source clip identities.";
			return false;
		}

		clip.strClipOccurrenceId = id;
		clip.strMappingBasis = "SOURCE_REVIEWED_DELTA";
		clip.ProductCues.clear();
	}

	for (size_t index = 0u; index < copy.ProductCues.size(); ++index)
	{
		auto& cue = copy.ProductCues[index];
		cue.strPatternId = patternId;
		cue.strStageId = copy.strStageId;
		cue.strActionId = copy.strActionId;
		cue.strBindingId = "cue.valtan.composition." + copy.strActionId + ".effect." + std::to_string(index + 1u);
		cue.strOccurrenceId = cue.strBindingId + ".occurrence.1";

		if (!cue.strClipOccurrenceId.empty())
		{
			const auto clip = clips.find(cue.strClipOccurrenceId);

			// 판단 3. clips의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
			if (clip == clips.end())
			{
				status = "Stage Paste found an Effect referencing a missing source clip.";
				return false;
			}

			cue.strClipOccurrenceId = clip->second;
		}

		cue.iStageDurationMs = copy.iDurationMs;
		bool registered = false;

		if (!CEffectCatalog::Try_ContainsSourceRegistrationFresh(cue.strEffectAssetId, registered, status) ||
			!registered)
		{
			status = "Stage Paste could not resolve Effect " + cue.strEffectAssetId + ". " + status;
			return false;
		}

		// 판단 4. clip.ProductCues에 넣을 값은 copy.ClipOccurrences의 각 항목에서 가져온다.
		for (auto& clip : copy.ClipOccurrences)
		{
			if (clip.strClipOccurrenceId == cue.strClipOccurrenceId)
			{
				clip.ProductCues.push_back(cue);
			}
		}
	}

	copy.ProductCue =
		copy.ProductCues.empty() ? nullopt : optional<VALTAN_PRODUCT_EFFECT_CUE_VIEW>{copy.ProductCues.front()};
	copy.Effects.clear();

	for (size_t index = 0u; index < copy.CameraInvocations.size(); ++index)
	{
		copy.CameraInvocations[index].strCameraInvocationId =
			copy.strActionId + ".camera." + std::to_string(index + 1u);
	}

	for (size_t index = 0u; index < copy.SceneProfileOccurrences.size(); ++index)
	{
		copy.SceneProfileOccurrences[index].strOccurrenceId = copy.strActionId + ".scene." + std::to_string(index + 1u);
	}

	for (size_t index = 0u; index < copy.LightOccurrences.size(); ++index)
	{
		copy.LightOccurrences[index].strOccurrenceId = copy.strActionId + ".light." + std::to_string(index + 1u);
	}

	VALTAN_PATTERN_TREE_VIEW staged = m_valtanPatternTree;
	auto* target = Find_ValtanPattern(staged, patternId);

	if (!target || !InsertValtanManualStageAfter(*target, afterStageId, copy, status))
	{
		return false;
	}

	outStage = copy;
	m_valtanPatternTree = std::move(staged);
	MarkDirty(true);
	status = "Pasted Stage " + copy.strStageId + " with new stable resource identities.";

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Stage_AppendedEffect(ValtanActionWorkbench.cpp)
// Is_ValtanManualStageTopologyLinear(*current, status) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 m_valtanPatternTree로 이동해 보관한다. 입력 stageId와 actionId, stageRole를 BuildValtanManualStage에 전달한다.
bool CBalanceTool::Insert_ValtanManualStageAfter(
	const string& patternId,
	const string& afterStageId,
	const string& stageId,
	const string& actionId,
	const string& stageRole,
	const uint32_t durationMs,
	string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Manual Valtan Stage insertion", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* const current = Find_ValtanPattern(m_valtanPatternTree, patternId);

	// 판단 2. current의 멤버 Stages에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == current || !current->bAuthoringMasterManaged || !current->bManualServerTest)
	{
		status =
			"Manual Stage insertion rejected: only a MANUAL_SERVER_TEST Pattern admits topology edits: " + patternId +
			".";
		return false;
	}

	if (!Is_ValtanManualStageTopologyLinear(*current, status))
	{
		status = "Manual Stage insertion rejected before the draft changed: " + status;
		return false;
	}

	if (!Is_ValtanStableAuthoringId(stageId) || !Is_ValtanStableAuthoringId(actionId) ||
		!Is_ValtanManualStageRole(stageRole) || durationMs < 1u || durationMs > 600000u ||
		current->Stages.size() >= 64u)
	{
		status =
			"Manual Stage insertion rejected: stable IDs, ACTIVE/WINDUP/GROGGY/WAIT role, duration 1..600000 ms, or the 64-Stage bound is invalid.";
		return false;
	}

	if (nullptr != Find_ValtanStage(*current, stageId) || nullptr == Find_ValtanStage(*current, afterStageId))
	{
		status = "Manual Stage insertion rejected: Stage ID already exists or the insertion anchor is stale.";
		return false;
	}

	for (const auto* const group : {&m_valtanPatternTree.Gimmicks, &m_valtanPatternTree.Rotation})
	{
		for (const VALTAN_PATTERN_VIEW& pattern : *group)
		{
			if (nullptr != Find_ValtanStageByAction(pattern, actionId))
			{
				status = "Manual Stage insertion rejected: actionId already exists in the joined Pattern graph: " +
						 actionId + ".";
				return false;
			}
		}
	}

	VALTAN_PATTERN_TREE_VIEW staged = m_valtanPatternTree;
	VALTAN_PATTERN_VIEW* const pattern = Find_ValtanPattern(staged, patternId);

	if (nullptr == pattern || !InsertValtanManualStageAfter(
								  *pattern,
								  afterStageId,
								  Build_ValtanManualStage(stageId, actionId, stageRole, durationMs),
								  status))
	{
		return false;
	}

	m_valtanPatternTree = std::move(staged);
	MarkDirty(true);
	status = "Inserted manual " + stageRole + " Stage " + stageId + " after " + afterStageId +
			 ". WAIT uses the existing ACTIVE Server clock with animation NONE.";

	return true;
}

// Is_ValtanManualStageTopologyLinear(*current, status) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 m_valtanPatternTree로 이동해 보관한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Promote_ValtanManualWaitStage(
	const string& patternId, const string& stageId, const string& stageRole, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Manual Valtan WAIT Stage promotion", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* const current = Find_ValtanPattern(m_valtanPatternTree, patternId);
	const VALTAN_STAGE_VIEW* const currentStage = nullptr == current ? nullptr : Find_ValtanStage(*current, stageId);

	if (nullptr == current || nullptr == currentStage || !current->bAuthoringMasterManaged ||
		!current->bManualServerTest)
	{
		status = "Manual WAIT promotion rejected: Pattern/Stage is stale or is not a MANUAL_SERVER_TEST.";
		return false;
	}

	if (!Is_ValtanManualStageTopologyLinear(*current, status))
	{
		status = "Manual WAIT promotion rejected before the draft changed: " + status;
		return false;
	}

	if ("WAIT" != currentStage->strSequenceRole ||
		("ACTIVE" != stageRole && "WINDUP" != stageRole && "GROGGY" != stageRole))
	{
		status = "Manual WAIT promotion requires an exact WAIT owner and an ACTIVE, WINDUP, or GROGGY target role.";
		return false;
	}

	const bool waitContractValid =
		"ACTIVE" == currentStage->strStageKind && currentStage->bSuppressAnimation &&
		currentStage->ClipOccurrences.empty() && "NONE" == currentStage->strAnimationEndPolicy &&
		0u == currentStage->iAuthoringRepeatCount && !currentStage->Has_HitShape() &&
		!currentStage->Motion.has_value() && currentStage->Actions.empty() && currentStage->Branches.empty() &&
		!currentStage->CounterProxy.has_value() && currentStage->CameraInvocations.empty() &&
		currentStage->ProductCues.empty() && currentStage->CombatObjectEffects.empty() &&
		currentStage->Effects.empty() && currentStage->IndependentEffectIds.empty() &&
		"NORMAL" == currentStage->strPartDamagePolicy;

	if (!waitContractValid)
	{
		status =
			"Manual WAIT promotion rejected: WAIT must remain a dependency-free ACTIVE Server clock with Animation NONE before promotion.";
		return false;
	}

	VALTAN_PATTERN_TREE_VIEW staged = m_valtanPatternTree;
	VALTAN_PATTERN_VIEW* const stagedPattern = Find_ValtanPattern(staged, patternId);
	VALTAN_STAGE_VIEW* const stagedStage =
		nullptr == stagedPattern ? nullptr : Find_ValtanStage(*stagedPattern, stageId);

	// 판단 2. stagedStage의 멤버 strSequenceRole에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == stagedStage)
	{
		status = "Manual WAIT promotion failed while staging the stable Pattern/Stage identity.";
		return false;
	}

	stagedStage->strSequenceRole = stageRole;
	stagedStage->strStageKind = stageRole;

	if ("GROGGY" == stageRole)
	{
		Add_ValtanClosedFlagActions(*stagedStage, "boss.flag.groggy");
	}

	m_valtanPatternTree = std::move(staged);
	MarkDirty(true);
	status = "Promoted manual WAIT Stage " + patternId + "/" + stageId + " to " + stageRole +
			 " while preserving its stable IDs and Server clock. Assign an exact Animation Sequence, then Save.";

	return true;
}

// *pattern, status를 IsValtanManualStageTopologyLinear에 넘긴다.
bool CBalanceTool::Can_Edit_ValtanManualStageTopology(const string& patternId, string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Manual Valtan Stage topology", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* const pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);

	if (nullptr == pattern || !pattern->bAuthoringMasterManaged || !pattern->bManualServerTest)
	{
		status = "Manual Stage topology is limited to one admitted MANUAL_SERVER_TEST Pattern: " + patternId + ".";
		return false;
	}

	return Is_ValtanManualStageTopologyLinear(*pattern, status);
}

// Is_ValtanManualStageTopologyLinear(*current, status) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 m_valtanPatternTree로 이동해 보관한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Remove_ValtanManualStage(const string& patternId, const string& stageId, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Manual Valtan Stage removal", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* const current = Find_ValtanPattern(m_valtanPatternTree, patternId);
	const VALTAN_STAGE_VIEW* const stage = nullptr == current ? nullptr : Find_ValtanStage(*current, stageId);

	if (nullptr == current || nullptr == stage || !current->bAuthoringMasterManaged || !current->bManualServerTest)
	{
		status = "Manual Stage removal rejected: Pattern/Stage is stale or is not a MANUAL_SERVER_TEST.";
		return false;
	}

	if (!Is_ValtanManualStageTopologyLinear(*current, status))
	{
		status = "Manual Stage removal rejected before the draft changed: " + status;
		return false;
	}

	if (!Can_RemoveValtanManualStage(m_valtanPatternTree, *current, *stage, status))
	{
		return false;
	}

	VALTAN_PATTERN_TREE_VIEW staged = m_valtanPatternTree;
	VALTAN_PATTERN_VIEW* const pattern = Find_ValtanPattern(staged, patternId);

	// 판단 2. pattern의 멤버 Stages에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pattern)
	{
		status = "Manual Stage removal failed while staging the stable Pattern ID.";
		return false;
	}

	const auto found = std::find_if(
		pattern->Stages.begin(),
		pattern->Stages.end(),
		[&stageId](const VALTAN_STAGE_VIEW& candidate)
		{
			return candidate.strStageId == stageId;
		});

	// 판단 3. pattern->Stages의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (pattern->Stages.end() == found)
	{
		status = "Manual Stage removal failed while staging the stable Stage ID.";
		return false;
	}

	const bool clearLastStage = 1u == pattern->Stages.size();

	if (clearLastStage)
	{
		const string role = found->strSequenceRole;
		*found = Build_ValtanManualStage(found->strStageId, found->strActionId, found->strStageKind, 1000u);
		found->strSequenceRole = role;
	}
	else
	{
		pattern->Stages.erase(found);
	}

	Refresh_ValtanManualLinearTopology(*pattern);

	for (auto& remaining : pattern->Stages)
	{
		for (auto& occurrence : remaining.ClipOccurrences)
		{
			occurrence.strMappingBasis = "SOURCE_REVIEWED_DELTA";
		}
	}

	m_valtanPatternTree = std::move(staged);
	MarkDirty(true);
	status = (clearLastStage ? "Cleared the final Stage to an empty 1000 ms draft: "
							 : "Deleted Stage and its owned clips/resources: ") +
			 patternId + "/" + stageId + ".";

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Stage_ReorderedTimelineStages(ValtanActionWorkbench.cpp)
// Is_ValtanManualStageTopologyLinear(*current, status) 검사를 통과하지 못한 경우 false를 반환한다. staged의 내용을 m_valtanPatternTree로 이동해 보관한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Move_ValtanManualStage(
	const string& patternId,
	const string& stageId,
	const string& anchorStageId,
	const bool beforeAnchor,
	string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Manual Valtan Stage reorder", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* const current = Find_ValtanPattern(m_valtanPatternTree, patternId);

	if (nullptr == current || !current->bAuthoringMasterManaged || !current->bManualServerTest ||
		nullptr == Find_ValtanStage(*current, stageId) || nullptr == Find_ValtanStage(*current, anchorStageId))
	{
		status =
			"Manual Stage reorder rejected: Pattern, Stage, or anchor is stale, or the Pattern is not a MANUAL_SERVER_TEST.";
		return false;
	}

	if (!Is_ValtanManualStageTopologyLinear(*current, status))
	{
		status = "Manual Stage reorder rejected before the draft changed: " + status;
		return false;
	}

	VALTAN_PATTERN_TREE_VIEW staged = m_valtanPatternTree;
	VALTAN_PATTERN_VIEW* const pattern = Find_ValtanPattern(staged, patternId);

	if (nullptr == pattern || !MoveValtanManualStage(*pattern, stageId, anchorStageId, beforeAnchor, status))
	{
		return false;
	}

	if (!Is_ValtanCounterTopologyFiniteForward(staged, *pattern, status))
	{
		status = "Manual Stage reorder rejected before the draft changed: " + status;
		return false;
	}

	m_valtanPatternTree = std::move(staged);
	MarkDirty(true);
	status = "Moved manual Stage " + stageId + (beforeAnchor ? " before " : " after ") + anchorStageId + ".";

	return true;
}

// Result 항목을 정렬해 후속 작업에 넘긴다.
vector<string> CBalanceTool::Get_ValtanDamageProfileIds() const
{
	vector<string> Result;

	// 판단 1. Result에 넣을 값은 m_damageProfiles의 각 항목에서 가져온다.
	for (const DAMAGE_EDIT& Profile : m_damageProfiles)
	{
		if (0u == Profile.damageProfileId.rfind("damage.valtan.", 0u))
		{
			Result.push_back(Profile.damageProfileId);
		}
	}

	std::sort(Result.begin(), Result.end());
	Result.erase(std::unique(Result.begin(), Result.end()), Result.end());

	return Result;
}

// rate가 null인 경우 false를 반환한다. 입력 damageProfileId를 FindDamageRate에 전달한다.
bool CBalanceTool::Get_ValtanDamageRateDraft(const string& damageProfileId, uint32_t& ratePercent, string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan DamageProfile draft", status))
	{
		return false;
	}

	if (0u != damageProfileId.rfind("damage.valtan.", 0u))
	{
		status = "Valtan DamageProfile draft requires a damage.valtan.* stable ID.";
		return false;
	}

	const uint32_t* const rate = FindDamageRate(damageProfileId);

	if (nullptr == rate)
	{
		status = "Valtan DamageProfile draft is not admitted: " + damageProfileId + ".";
		return false;
	}

	ratePercent = *rate;
	status = "Valtan DamageProfile draft is ready: " + damageProfileId + ".";

	return true;
}

// count 값을 인자 stageUserCount에 기록한다. 입력 damageProfileId를 FindDamageRate에 전달한다.
bool CBalanceTool::Get_ValtanDamageProfileStageUserCountDraft(
	const string& damageProfileId, size_t& stageUserCount, string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan DamageProfile Stage-user draft", status))
	{
		return false;
	}

	if (0u != damageProfileId.rfind("damage.valtan.", 0u))
	{
		status = "Valtan DamageProfile Stage-user draft requires a damage.valtan.* stable ID.";
		return false;
	}

	if (nullptr == FindDamageRate(damageProfileId))
	{
		status = "Valtan DamageProfile Stage-user draft is not admitted: " + damageProfileId + ".";
		return false;
	}

	size_t count = 0u;

	for (const auto* const patterns : {&m_valtanPatternTree.Gimmicks, &m_valtanPatternTree.Rotation})
	{
		for (const VALTAN_PATTERN_VIEW& pattern : *patterns)
		{
			count += static_cast<size_t>(std::count_if(
				pattern.Stages.begin(),
				pattern.Stages.end(),
				[&damageProfileId](const VALTAN_STAGE_VIEW& stage)
				{
					return stage.strServerDamageProfileId == damageProfileId;
				}));
		}
	}

	stageUserCount = count;
	status = "Valtan DamageProfile Stage-user draft is ready: " + damageProfileId + " has " + std::to_string(count) +
			 " Stage user(s).";

	return true;
}

// 직접 호출 · CValtanActionWorkbench::Render_GameplayStageDetails(ValtanActionWorkbench_Details.cpp)
// ratePercent 값이 1u 미만인 경우 또는 ratePercent 값이 100000u 초과인 경우 false를 반환한다. 입력 damageProfileId를 FindDamageRate에 전달한다.
bool CBalanceTool::Set_ValtanDamageRateDraft(const string& damageProfileId, const uint32_t ratePercent, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan DamageProfile edit", status))
	{
		return false;
	}

	if (0u != damageProfileId.rfind("damage.valtan.", 0u))
	{
		status = "Valtan DamageProfile edit requires a damage.valtan.* stable ID.";
		return false;
	}

	/* Publish-GameplayBalance is the Product boundary and admits 1..100000.
	   Reject a broader tuning-pipeline-only value before mutating the draft. */
	if (ratePercent < 1u || ratePercent > 100000u)
	{
		status = "Valtan damage rate must be between 1 and 100000 percent.";
		return false;
	}

	uint32_t* const rate = FindDamageRate(damageProfileId);

	if (nullptr == rate)
	{
		status = "Valtan DamageProfile edit is not admitted: " + damageProfileId + ".";
		return false;
	}

	if (*rate == ratePercent)
	{
		status = "Valtan DamageProfile draft is unchanged: " + damageProfileId + ".";
		return true;
	}

	*rate = ratePercent;
	MarkDirty(true);
	status =
		"Staged SET_DAMAGE_RATE for " + damageProfileId + ". Press Save to validate and apply the Product revision.";

	return true;
}

// 해당 검증에서 처리를 중단할 때 status에 “Valtan boss attack-power draft is unavailable.”를 기록하고 해당 요청을 종료한다.
bool CBalanceTool::Get_ValtanBossAttackPowerDraft(uint32_t& attackPower, string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan boss attack-power draft", status))
	{
		return false;
	}

	const auto boss = std::find_if(
		m_bosses.begin(),
		m_bosses.end(),
		[](const BOSS_EDIT& candidate)
		{
			return "BOSS_VALTAN" == candidate.archetypeId;
		});
	const size_t matchCount = static_cast<size_t>(std::count_if(
		m_bosses.begin(),
		m_bosses.end(),
		[](const BOSS_EDIT& candidate)
		{
			return "BOSS_VALTAN" == candidate.archetypeId;
		}));

	if (m_bosses.end() == boss || 1u != matchCount || 0u == boss->attackPower)
	{
		status = "Valtan boss attack-power draft is unavailable.";
		return false;
	}

	attackPower = boss->attackPower;
	status = "Valtan boss attack-power draft is ready.";

	return true;
}

// stage가 null인 경우 false를 반환한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Get_ValtanCounterWindowDraft(
	const string& patternId, const string& stageId, VALTAN_COUNTER_WINDOW_EDIT& counter, string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Counter draft", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);

	if (nullptr == pattern || !pattern->bAuthoringMasterManaged)
	{
		status = "Valtan counter draft pattern is not authoring-master managed: " + patternId + ".";
		return false;
	}

	const VALTAN_STAGE_VIEW* stage = Find_ValtanStage(*pattern, stageId);

	if (nullptr == stage)
	{
		status = "Valtan counter draft stage is stale or missing: " + patternId + "/" + stageId + ".";
		return false;
	}

	if (!ReadValtanCounterWindow(m_valtanPatternTree, *pattern, *stage, counter, status))
	{
		return false;
	}

	status.clear();

	return true;
}

// currentStage가 null인 경우 false를 반환한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Set_ValtanCounterWindowDraft(
	const string& patternId, const string& stageId, const VALTAN_COUNTER_WINDOW_EDIT& counter, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Counter edit", status))
	{
		return false;
	}

	VALTAN_PATTERN_VIEW* currentPattern = Find_ValtanPattern(m_valtanPatternTree, patternId);

	if (nullptr == currentPattern || !currentPattern->bAuthoringMasterManaged)
	{
		status = "Valtan counter edit rejected: pattern is not authoring-master managed: " + patternId + ".";
		return false;
	}

	VALTAN_STAGE_VIEW* currentStage = Find_ValtanStage(*currentPattern, stageId);

	// 판단 2. currentStage의 멤버 strStageKind에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == currentStage)
	{
		status = "Valtan counter edit rejected: source stage is stale or missing: " + patternId + "/" + stageId + ".";
		return false;
	}

	VALTAN_COUNTER_WINDOW_EDIT current;

	if (!ReadValtanCounterWindow(m_valtanPatternTree, *currentPattern, *currentStage, current, status))
	{
		return false;
	}

	if (counter.enabled == current.enabled &&
		(!counter.enabled ||
		 (counter.successPatternId == current.successPatternId && counter.successStageId == current.successStageId &&
		  counter.successActionId == current.successActionId && counter.timeoutStageId == current.timeoutStageId &&
		  counter.timeoutActionId == current.timeoutActionId)))
	{
		status = "Valtan counter window draft is unchanged.";
		return true;
	}

	if (!current.successPatternId.empty())
	{
		status = "Cross-Pattern Counter windows are preserved read-only by this local Stage editor: " + patternId +
				 "/" + stageId + " -> " + current.successPatternId + ".";
		return false;
	}

	if (!counter.successPatternId.empty())
	{
		status = "Valtan counter edit rejected: the local Stage editor cannot author a cross-Pattern success target.";
		return false;
	}

	if ("WINDUP" != currentStage->strStageKind)
	{
		status = "Valtan counter edit rejected: only an existing WINDUP stage can own a Counter window: " + patternId +
				 "/" + stageId + ".";
		return false;
	}

	// 판단 조건 1. 카운터가 비활성인 경우와 이미 활성인 기존 설정을 구별한다.
	// 판단 조건 2. 비활성 전환에 남은 성공·실패 패턴 ID가 현재 기본값과 모순되면 이전 타깃을 적용할 수 없다.
	if (!counter.enabled && current.enabled &&
		((!counter.successPatternId.empty() && counter.successPatternId != current.successPatternId) ||
		 (!counter.successStageId.empty() && counter.successStageId != current.successStageId) ||
		 (!counter.successActionId.empty() && counter.successActionId != current.successActionId) ||
		 (!counter.timeoutStageId.empty() && counter.timeoutStageId != current.timeoutStageId) ||
		 (!counter.timeoutActionId.empty() && counter.timeoutActionId != current.timeoutActionId)))
	{
		status = "Valtan counter edit rejected: disabled target IDs are stale.";
		return false;
	}

	VALTAN_PATTERN_TREE_VIEW stagedTree = m_valtanPatternTree;
	VALTAN_PATTERN_VIEW* stagedPattern = Find_ValtanPattern(stagedTree, patternId);
	VALTAN_STAGE_VIEW* stagedStage = nullptr == stagedPattern ? nullptr : Find_ValtanStage(*stagedPattern, stageId);

	if (nullptr == stagedPattern || nullptr == stagedStage)
	{
		status = "Valtan counter edit rejected while staging stable IDs.";
		return false;
	}

	Remove_ValtanFlagActions(*stagedStage, "boss.flag.counterable");
	std::erase_if(
		stagedStage->Branches,
		[](const VALTAN_STAGE_BRANCH_VIEW& branch)
		{
			return "COUNTER_HIT" == branch.strOutcome;
		});

	if (counter.enabled)
	{
		VALTAN_STAGE_VIEW* target = Find_ValtanStage(*stagedPattern, counter.successStageId);
		VALTAN_STAGE_VIEW* timeoutTarget = Find_ValtanStage(*stagedPattern, counter.timeoutStageId);

		if (nullptr == target || target == stagedStage || target->strActionId != counter.successActionId ||
			!Is_ValtanCounterSuccessStageKind(target->strStageKind) || nullptr == timeoutTarget ||
			timeoutTarget == stagedStage || timeoutTarget->strActionId != counter.timeoutActionId)
		{
			status =
				"Valtan counter edit rejected: success and timeout stable IDs must resolve to same-pattern typed Stages.";
			return false;
		}

		const int groggyState = ValtanFlagContractState(*target, "boss.flag.groggy");

		if (("GROGGY" == target->strStageKind && groggyState < 0) ||
			("GROGGY" != target->strStageKind && 0 != groggyState))
		{
			status =
				"Valtan counter edit rejected: selected success target has an invalid conditional Groggy flag transition.";
			return false;
		}

		auto timeout = std::find_if(
			stagedStage->Branches.begin(),
			stagedStage->Branches.end(),
			[](const VALTAN_STAGE_BRANCH_VIEW& row)
			{
				return "TIMEOUT" == row.strOutcome;
			});

		// 판단 3. stagedStage->Branches의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (stagedStage->Branches.end() != timeout &&
			stagedStage->Branches.end() != std::find_if(
											   std::next(timeout),
											   stagedStage->Branches.end(),
											   [](const VALTAN_STAGE_BRANCH_VIEW& row)
											   {
												   return "TIMEOUT" == row.strOutcome;
											   }))
		{
			status = "Valtan counter edit rejected: source Stage owns duplicate TIMEOUT branches.";
			return false;
		}

		Add_ValtanClosedFlagActions(*stagedStage, "boss.flag.counterable");
		VALTAN_STAGE_BRANCH_VIEW branch;
		branch.strOutcome = "COUNTER_HIT";
		branch.strNextActionId = target->strActionId;

		if (stagedStage->Branches.end() == timeout)
		{
			stagedStage->Branches.push_back(std::move(branch));
			VALTAN_STAGE_BRANCH_VIEW timeoutBranch;
			timeoutBranch.strOutcome = "TIMEOUT";
			timeoutBranch.strNextActionId = timeoutTarget->strActionId;
			stagedStage->Branches.push_back(std::move(timeoutBranch));
		}
		else
		{
			timeout->strNextActionId = timeoutTarget->strActionId;
			stagedStage->Branches.insert(timeout, std::move(branch));
		}

		if ("GROGGY" == target->strStageKind && 0 == groggyState)
		{
			Add_ValtanClosedFlagActions(*target, "boss.flag.groggy");
		}

		if (!stagedStage->CounterProxy.has_value())
		{
			VALTAN_COUNTER_PROXY_VIEW proxy;
			proxy.strSpace = "BOSS_LOCAL";
			proxy.fForwardOffsetM = 1.f;
			proxy.fRightOffsetM = 0.f;
			proxy.fRadiusM = 2.25f;
			stagedStage->CounterProxy = std::move(proxy);
		}
	}

	/* CounterProxy is an authoring geometry preset. Disabling removes only the
	   authoritative flag/branch; Product projection omits the dormant preset. */

	for (const VALTAN_STAGE_VIEW& candidateStage : stagedPattern->Stages)
	{
		VALTAN_COUNTER_WINDOW_EDIT ignored;

		// 판단 4. ValtanFlagContractState도 candidateStage를 사용하므로 먼저 ReadValtanCounterWindow의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (!ReadValtanCounterWindow(stagedTree, *stagedPattern, candidateStage, ignored, status))
		{
			return false;
		}

		const int groggyState = ValtanFlagContractState(candidateStage, "boss.flag.groggy");

		if (("GROGGY" == candidateStage.strStageKind && 1 != groggyState) ||
			("GROGGY" != candidateStage.strStageKind && 0 != groggyState))
		{
			status = "Valtan counter edit rejected: staged Groggy flag closure is invalid: " + patternId + "/" +
					 candidateStage.strStageId + ".";
			return false;
		}
	}

	if (!Is_ValtanCounterTopologyFiniteForward(stagedTree, *stagedPattern, status))
	{
		status = "Valtan counter edit rejected before the draft changed: " + status;
		return false;
	}

	*currentPattern = std::move(*stagedPattern);
	MarkDirty(true);
	status = "Staged typed Counter window for " + patternId + "/" + stageId +
			 (counter.enabled ? " -> " + counter.successStageId + "/" + counter.successActionId + " | timeout -> " +
									counter.timeoutStageId + "/" + counter.timeoutActionId
							  : " -> DISABLED") +
			 ". Press Save to validate and publish the Server-authoritative branch.";

	return true;
}

bool CBalanceTool::Get_ValtanStageBranchDrafts(
	const string& patternId,
	const string& stageId,
	vector<VALTAN_STAGE_BRANCH_EDIT>& branches,
	vector<string>& targetActionIds,
	string& status) const
{
	branches.clear();
	targetActionIds.clear();

	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan branch draft", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);

	// 판단 2. pattern의 멤버 Stages에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pattern || !pattern->bAuthoringMasterManaged)
	{
		status = "Valtan branch draft pattern is not authoring-master managed: " + patternId + ".";
		return false;
	}

	const auto source = std::find_if(
		pattern->Stages.begin(),
		pattern->Stages.end(),
		[&stageId](const VALTAN_STAGE_VIEW& candidate)
		{
			return candidate.strStageId == stageId;
		});

	// 판단 3. pattern->Stages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (source == pattern->Stages.end())
	{
		status = "Valtan branch draft stage is stale or missing: " + patternId + "/" + stageId + ".";
		return false;
	}

	// 판단 4. branches에 넣을 값은 source->Branches의 각 항목에서 가져온다.
	for (const VALTAN_STAGE_BRANCH_VIEW& branch : source->Branches)
	{
		VALTAN_STAGE_BRANCH_EDIT edit;
		edit.outcome = branch.strOutcome;
		edit.nextActionId = branch.strNextActionId.value_or(string());
		edit.crossPattern = branch.strNextPatternId.has_value();
		branches.push_back(std::move(edit));
	}

	auto candidate = source;

	for (++candidate; candidate != pattern->Stages.end(); ++candidate)
	{
		targetActionIds.push_back(candidate->strActionId);
	}

	status.clear();

	return true;
}

// stage가 null인 경우 false를 반환한다. 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Set_ValtanStageBranchDraft(
	const string& patternId, const string& stageId, const VALTAN_STAGE_BRANCH_EDIT& branch, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan branch edit", status))
	{
		return false;
	}

	VALTAN_PATTERN_VIEW* pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);

	if (nullptr == pattern || !pattern->bAuthoringMasterManaged)
	{
		status = "Valtan branch edit rejected: pattern is not authoring-master managed: " + patternId + ".";
		return false;
	}

	VALTAN_STAGE_VIEW* stage = Find_ValtanStage(*pattern, stageId);

	// 판단 2. stage의 멤버 Branches에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == stage)
	{
		status = "Valtan branch edit rejected: stage is stale or missing: " + patternId + "/" + stageId + ".";
		return false;
	}

	if ("COUNTER_HIT" == branch.outcome)
	{
		status = "Valtan branch edit rejected: COUNTER_HIT is owned by the typed Counter window editor.";
		return false;
	}

	if ("TIMEOUT" == branch.outcome)
	{
		status = "Valtan branch edit rejected: TIMEOUT is owned by the typed Counter or Stage topology editor.";
		return false;
	}

	const auto matching = std::count_if(
		stage->Branches.begin(),
		stage->Branches.end(),
		[&branch](const VALTAN_STAGE_BRANCH_VIEW& candidate)
		{
			return candidate.strOutcome == branch.outcome;
		});

	if (1 != matching)
	{
		status = "Valtan branch edit rejected: outcome does not resolve exactly once: " + patternId + "/" + stageId +
				 "/" + branch.outcome + ".";
		return false;
	}

	VALTAN_STAGE_BRANCH_VIEW& target = *std::find_if(
		stage->Branches.begin(),
		stage->Branches.end(),
		[&branch](const VALTAN_STAGE_BRANCH_VIEW& candidate)
		{
			return candidate.strOutcome == branch.outcome;
		});

	if (target.strNextPatternId.has_value())
	{
		status = "Valtan branch edit rejected: cross-pattern follow-up branches are read-only here.";
		return false;
	}

	if (!branch.nextActionId.empty())
	{
		if (branch.nextActionId == stage->strActionId)
		{
			status = "Valtan branch edit rejected: a Stage cannot branch to itself.";
			return false;
		}

		if (!Is_ForwardValtanStageActionTarget(*pattern, stageId, branch.nextActionId))
		{
			status = "Valtan branch edit rejected: target is not a forward same-pattern Stage action: " +
					 branch.nextActionId + ".";
			return false;
		}
	}

	const string currentTarget = target.strNextActionId.value_or(string());

	// 판단 3. 요청한 식별자와 이미 적용한 식별자가 같으면 대상 교체 작업을 반복할 필요가 없다.
	if (currentTarget == branch.nextActionId)
	{
		status = "Valtan branch draft is unchanged.";
		return true;
	}

	if (branch.nextActionId.empty())
	{
		target.strNextActionId.reset();
	}
	else
	{
		target.strNextActionId = branch.nextActionId;
	}

	MarkDirty(true);
	status = "Staged branch " + patternId + "/" + stageId + "/" + branch.outcome + " -> " +
			 (branch.nextActionId.empty() ? "(pattern end)" : branch.nextActionId) +
			 ". Press Save to validate the graph (cycles and dangling targets are rejected there) and publish.";

	return true;
}

// 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Get_ValtanCounterProxyDraft(
	const string& patternId, const string& stageId, VALTAN_COUNTER_PROXY_EDIT& proxy, string& status) const
{
	proxy = {};

	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Counter area draft", status))
	{
		return false;
	}

	const VALTAN_PATTERN_VIEW* const pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	const VALTAN_STAGE_VIEW* const stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);

	if (nullptr == pattern || !pattern->bAuthoringMasterManaged || nullptr == stage)
	{
		status = "Counter area is unavailable for the selected Pattern/Stage.";
		return false;
	}

	if (stage->CounterProxy.has_value())
	{
		proxy.exists = true;
		proxy.forwardOffsetM = stage->CounterProxy->fForwardOffsetM;
		proxy.rightOffsetM = stage->CounterProxy->fRightOffsetM;
		proxy.radiusM = stage->CounterProxy->fRadiusM;
	}

	status.clear();

	return true;
}

// 입력 patternId와 m_valtanPatternTree를 FindValtanPattern에 전달한다.
bool CBalanceTool::Set_ValtanCounterProxyDraft(
	const string& patternId, const string& stageId, const VALTAN_COUNTER_PROXY_EDIT& proxy, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan Counter area edit", status))
	{
		return false;
	}

	VALTAN_PATTERN_VIEW* const pattern = Find_ValtanPattern(m_valtanPatternTree, patternId);
	VALTAN_STAGE_VIEW* const stage = nullptr == pattern ? nullptr : Find_ValtanStage(*pattern, stageId);

	if (nullptr == pattern || !pattern->bAuthoringMasterManaged || nullptr == stage)
	{
		status = "Counter area edit lost the selected Pattern/Stage.";
		return false;
	}

	VALTAN_COUNTER_WINDOW_EDIT counter;

	if (!ReadValtanCounterWindow(m_valtanPatternTree, *pattern, *stage, counter, status) || !counter.enabled ||
		"WINDUP" != stage->strStageKind)
	{
		if (status.empty())
		{
			status = "Counter area requires an enabled Counter box on a WINDUP Stage.";
		}

		return false;
	}

	// 판단 2. proxy.forwardOffsetM가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!proxy.exists || !std::isfinite(proxy.forwardOffsetM) || !std::isfinite(proxy.rightOffsetM) ||
		!std::isfinite(proxy.radiusM) || proxy.forwardOffsetM < -20.f || proxy.forwardOffsetM > 20.f ||
		proxy.rightOffsetM < -20.f || proxy.rightOffsetM > 20.f || proxy.radiusM < 0.1f || proxy.radiusM > 20.f)
	{
		status = "Counter area requires finite offsets -20..20 m and radius 0.1..20 m.";
		return false;
	}

	if (stage->CounterProxy.has_value() && stage->CounterProxy->fForwardOffsetM == proxy.forwardOffsetM &&
		stage->CounterProxy->fRightOffsetM == proxy.rightOffsetM && stage->CounterProxy->fRadiusM == proxy.radiusM)
	{
		status = "Counter area is unchanged.";
		return true;
	}

	VALTAN_COUNTER_PROXY_VIEW changed;
	changed.strSpace = "BOSS_LOCAL";
	changed.fForwardOffsetM = proxy.forwardOffsetM;
	changed.fRightOffsetM = proxy.rightOffsetM;
	changed.fRadiusM = proxy.radiusM;
	stage->CounterProxy = std::move(changed);
	MarkDirty(true);
	status = "Counter Box area staged for " + patternId + "/" + stageId + ".";

	return true;
}

// m_valtanAxeVolley.countPerResolvedTarget 값을 인자 draftCount에 기록한다.
bool CBalanceTool::Get_ValtanHighJumpAxeCountDraft(
	uint32_t& draftCount,
	uint32_t& savedCount,
	uint32_t& arenaRandomCount,
	uint32_t& maximumTotalObjects,
	string& status) const
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan axe-volley draft", status))
	{
		return false;
	}

	if ("VALTAN_HIGH_JUMP" != m_valtanAxeVolley.patternId || "AIRBORNE" != m_valtanAxeVolley.stageId ||
		"event.valtan.high-jump.airborne.spawn-target-axe" != m_valtanAxeVolley.eventId ||
		m_valtanSourceRevision.empty() || m_valtanAxeVolley.countPerResolvedTarget < 1u ||
		m_valtanAxeVolley.countPerResolvedTarget > 8u)
	{
		status = "Valtan high-jump axe-volley draft is unavailable.";
		return false;
	}

	draftCount = m_valtanAxeVolley.countPerResolvedTarget;
	savedCount = m_loadedValtanAxeVolley.countPerResolvedTarget;
	arenaRandomCount = m_valtanAxeVolley.arenaRandomCount;
	maximumTotalObjects = m_valtanAxeVolley.maximumTotalObjects;
	status = "Valtan high-jump axe-volley draft is ready.";

	return true;
}

// 호출 위치 · CBalanceTool::RenderValtanManagedPattern
// countPerAlivePlayer 값이 1u 미만인 경우 또는 countPerAlivePlayer 값이 8u 초과인 경우 false를 반환한다. candidate의 내용을 m_valtanAxeVolley로 이동해 보관한다.
bool CBalanceTool::Set_ValtanHighJumpAxeCountDraft(const uint32_t countPerAlivePlayer, string& status)
{
	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!Require_ValtanAuthoringAdmission("Valtan axe-volley edit", status))
	{
		return false;
	}

	if (countPerAlivePlayer < 1u || countPerAlivePlayer > 8u)
	{
		status = "Axes per alive player must be in the inclusive range 1..8.";
		return false;
	}

	if (countPerAlivePlayer == m_valtanAxeVolley.countPerResolvedTarget)
	{
		status = "Valtan high-jump axe count is unchanged.";
		return true;
	}

	VALTAN_AXE_VOLLEY_EDIT candidate = m_valtanAxeVolley;
	const uint32_t previousCount = candidate.countPerResolvedTarget;
	candidate.countPerResolvedTarget = countPerAlivePlayer;

	if (1u == countPerAlivePlayer)
	{
		candidate.layoutKind = "TARGET_CENTER";
		candidate.radiusM = 0.0;
		candidate.startAngleDegrees = 0.0;
		candidate.angleStepDegrees = 0.0;
	}
	else if (1u == previousCount)
	{
		candidate.layoutKind = "RADIAL_AROUND_TARGET";
		candidate.radiusM = 3.0;
		candidate.angleStepDegrees = 360.0 / static_cast<double>(countPerAlivePlayer);
	}

	const uint32_t requiredCapacity = countPerAlivePlayer + candidate.arenaRandomCount;

	if (requiredCapacity > 64u)
	{
		status = "Valtan high-jump axe capacity exceeds the Product limit.";
		return false;
	}

	candidate.maximumTotalObjects = (std::max)(candidate.maximumTotalObjects, requiredCapacity);
	m_valtanAxeVolley = std::move(candidate);
	MarkDirty(true);
	status =
		"Staged SET_AXE_VOLLEY for VALTAN_HIGH_JUMP/AIRBORNE. Press Save to validate and apply the Product revision.";

	return true;
}

bool CBalanceTool::Save_ValtanProduct(string& status)
{
	// 판단 1. VALTAN_SAVE_JOB_STATE::IDLE 값이 m_valtanSaveJobState와 다른 경우 false를 반환한다. Publish_ValtanCandidate에 stepStatus를 인자로 전달한다.
	if (VALTAN_SAVE_JOB_STATE::IDLE != m_valtanSaveJobState)
	{
		status = "SAVE_BUSY: a Valtan Save receipt is already active.";
		return false;
	}

	if (Is_ServerRuntimeSetPublishRunning())
	{
		status = "PUBLISH_BUSY: Save cannot overlap the full DataOnly publisher.";
		return false;
	}

	string stepStatus;

	if (m_dirty && !m_valtanCommittedRevisionPendingReopen.empty())
	{
		status =
			"Save & Apply will not repeat an already committed Valtan source write. Use Retry Product Publish / Apply to reopen that exact commit, or explicitly discard/save newer edits.";
		return false;
	}

	const bool hadDirtyDraft = m_dirty;

	if (hadDirtyDraft)
	{
		if (!Save_ValtanCanonicalProduct(stepStatus))
		{
			status =
				"Save & Apply could not commit the canonical Pattern JSON/Product closure; the previous admitted generation remains active: " +
				stepStatus;
			return false;
		}

		if (0u == stepStatus.rfind("COMMIT_SUCCEEDED_REOPEN_FAILED:", 0u))
		{
			status =
				"Canonical Pattern source/Product files were committed, but their exact editor reopen did not complete. No candidate was published or applied; use Retry Product Publish / Apply after fixing the diagnostic. " +
				stepStatus;
			return true;
		}
	}
	else if (!Validate_ValtanDraft(stepStatus))
	{
		status = "Save & Apply validation failed; source and active runtime were preserved: " + stepStatus;
		return false;
	}

	if (!Publish_ValtanCandidate(stepStatus))
	{
		if (hadDirtyDraft)
		{
			CValtanTuningCommandService::Get().Record_GameplaySourceActivationExpectation({}, {}, stepStatus);
		}

		status =
			hadDirtyDraft
				? "Canonical Pattern JSON/Product data was saved, but Server apply preparation failed. The active runtime is unchanged; press Save & Apply again after fixing the diagnostic: " +
					  stepStatus
				: "Server apply preparation failed; source and active runtime are unchanged: " + stepStatus;
		return false;
	}

	const string revisionLabel =
		m_valtanCandidateRevision.empty() ? string("UNKNOWN") : m_valtanCandidateRevision.substr(0u, 12u);
	CValtanTuningCommandService& TuningService = CValtanTuningCommandService::Get();
	TuningService.Record_GameplaySourceActivationExpectation(
		m_valtanCandidateRevision,
		m_valtanCandidateApplyClass,
		stepStatus);

	if ("HOT_RELOAD" != m_valtanCandidateApplyClass)
	{
		status = "Saved Product revision " + revisionLabel + ". This change requires " +
				 (m_valtanCandidateApplyClass.empty() ? string("SERVER_RESTART") : m_valtanCandidateApplyClass) +
				 "; the currently running encounter was left unchanged.";
		return true;
	}

	const CNetworkManager::GAMEPLAY_REVISION_CLIENT_STATE& revisionState =
		CNetworkManager::Get().Get_GameplayRevisionState();

	if (!CNetworkManager::Get().Is_Connected() || !revisionState.ServerActiveRevision.Is_Valid())
	{
		status =
			"Saved Product revision " + revisionLabel +
			". No admitted Debug Server revision is connected, so it will be active after Server restart/re-entry.";
		return true;
	}

	if (TuningService.Has_PendingCommand())
	{
		string QueueStatus;

		if (!TuningService.Queue_GameplaySourceCandidateAfterPending(
				m_valtanCandidateRevision,
				m_valtanCandidateApplyClass,
				QueueStatus))
		{
			status =
				"Saved Product revision " + revisionLabel +
				". The previous live-update transaction is still pending and the latest candidate could not be queued: " +
				QueueStatus;
			return true;
		}

		status = "Saved Product revision " + revisionLabel + ". " + QueueStatus;
		return true;
	}

	if (!Apply_ValtanRevision(stepStatus))
	{
		CValtanTuningCommandService::Get().Record_GameplaySourceActivationExpectation(
			m_valtanCandidateRevision,
			m_valtanCandidateApplyClass,
			stepStatus);
		status = "Saved Product revision " + revisionLabel +
				 ". Live apply was not submitted and the active runtime was preserved: " + stepStatus;
		return true;
	}

	status =
		"Saved Product revision " + revisionLabel +
		" and submitted the Server/Client tick-boundary live update. Runtime becomes active only after the coordinator reports COMMITTED.";

	return true;
}

bool CBalanceTool::Apply_CommittedValtanProduct(string& status)
{
	/* Route every post-commit continuation through the receipt-aware retry.
	   In particular, COMMIT_SUCCEEDED_REOPEN_FAILED deliberately retains the
	   pre-reopen dirty snapshot and cannot pass Save_ValtanProduct's clean gate
	   until this path reopens the exact durable commit receipt. */
	return Retry_ValtanProductPublishApply(status);
}

bool CBalanceTool::Publish_ServerRuntimeSet(const string& expectedValtanSourceRevision, string& status)
{
	// 판단 1. VALTAN_SAVE_JOB_STATE::IDLE 값이 m_valtanSaveJobState와 다른 경우 false를 반환한다. outputPath의 내용을 m_publishJobOutputPath로 이동해 보관한다. Get_ValtanPublishSourceRevision에 publishableRevision, revisionStatus를 인자로 전달한다.
	if (VALTAN_SAVE_JOB_STATE::IDLE != m_valtanSaveJobState)
	{
		status = "SAVE_BUSY: runtime publish cannot overlap an active or unobservable canonical Save transaction.";
		return false;
	}

	if (SERVER_RUNTIME_PUBLISH_STATE::RUNNING == m_publishJobState ||
		SERVER_RUNTIME_PUBLISH_STATE::OBSERVATION_LOST == m_publishJobState)
	{
		status =
			SERVER_RUNTIME_PUBLISH_STATE::OBSERVATION_LOST == m_publishJobState
				? "The previous runtime publisher can no longer be observed and may still own its transaction. This Client will not start a duplicate job; inspect the durable log and restart the Client only after that child exits."
				: "A Server runtime publish is already running; wait for it to finish.";
		return false;
	}

	if (!IsLowerSha256(expectedValtanSourceRevision))
	{
		status = "Runtime publish requires one exact lowercase SHA-256 Valtan source revision.";
		return false;
	}

	string publishableRevision;
	string revisionStatus;

	if (!Get_ValtanPublishSourceRevision(publishableRevision, revisionStatus) ||
		publishableRevision != expectedValtanSourceRevision)
	{
		status = "STALE_REVISION: runtime publish expected Valtan source " +
				 expectedValtanSourceRevision.substr(0u, 12u) + ", but the current durable publish receipt is " +
				 (publishableRevision.empty() ? string("unavailable") : publishableRevision.substr(0u, 12u)) + ". " +
				 revisionStatus;
		return false;
	}

	void* processHandle = nullptr;
	std::filesystem::path outputPath;
	const wstring arguments = L"-DataOnly -ExpectedValtanSourceRevision " +
							  wstring(expectedValtanSourceRevision.begin(), expectedValtanSourceRevision.end());

	m_publishJobExpectedRevision = expectedValtanSourceRevision;
	m_publishJobOutputPath.clear();

	if (!LaunchPipelineProcess(L"Build\\Run-FullPipeline.ps1", arguments.c_str(), processHandle, outputPath, status))
	{
		m_publishJobState = SERVER_RUNTIME_PUBLISH_STATE::FAILED;
		m_publishJobStatus = status;
		return false;
	}

	m_publishJobProcess = processHandle;
	m_publishJobOutputPath = std::move(outputPath);
	m_publishJobStartTick = GetTickCount64();
	m_publishJobWarned = false;
	m_publishJobState = SERVER_RUNTIME_PUBLISH_STATE::RUNNING;
	m_publishJobStatus = "Publishing all canonical data domains for exact Valtan source " +
						 expectedValtanSourceRevision.substr(0u, 12u) +
						 " in the background. Durable log: " + m_publishJobOutputPath.string();
	status = m_publishJobStatus;

	return true;
}

void CBalanceTool::Update_ServerRuntimeSetPublishJob()
{
	// 판단 1. SERVER_RUNTIME_PUBLISH_STATE::RUNNING 값이 m_publishJobState와 다른 경우 또는 m_publishJobProcess가 null인 경우 이 단계에서 반환한다.
	if (SERVER_RUNTIME_PUBLISH_STATE::RUNNING != m_publishJobState || nullptr == m_publishJobProcess)
	{
		return;
	}

	const HANDLE process = static_cast<HANDLE>(m_publishJobProcess);
	const DWORD wait = WaitForSingleObject(process, 0u);

	if (WAIT_TIMEOUT == wait)
	{
		const uint64_t elapsedMs = GetTickCount64() - m_publishJobStartTick;

		if (!m_publishJobWarned && elapsedMs >= 180000u)
		{
			/* A warning only: the transactional publisher must finish or roll
			   back by itself, so it is never terminated from here. */
			m_publishJobWarned = true;
			m_publishJobStatus =
				"Server runtime publish is still running after 180 s; it will finish or roll back on its own.";
		}

		return;
	}

	if (WAIT_FAILED == wait)
	{
		const DWORD waitError = GetLastError();

		CloseHandle(process);
		m_publishJobProcess = nullptr;
		m_publishJobState = SERVER_RUNTIME_PUBLISH_STATE::OBSERVATION_LOST;
		m_publishJobStatus =
			"Runtime publisher observation failed (Win32 " + std::to_string(waitError) +
			"). The child was not terminated and this Client will not start a duplicate transaction. Durable log: " +
			m_publishJobOutputPath.string();
		return;
	}

	DWORD exitCode = 1u;
	const bool readExitCode = WAIT_OBJECT_0 == wait && 0 != GetExitCodeProcess(process, &exitCode);

	CloseHandle(process);
	m_publishJobProcess = nullptr;

	const string output = ReadTextFile(m_publishJobOutputPath);
	const string tail = output.size() > 600u ? output.substr(output.size() - 600u) : output;
	const string expectedReceipt = "FULL_PIPELINE_SOURCE_REVISION\t" + m_publishJobExpectedRevision;
	const bool exactReceipt = !m_publishJobExpectedRevision.empty() && string::npos != output.find(expectedReceipt);

	if (readExitCode && 0u == exitCode && exactReceipt)
	{
		m_publishJobState = SERVER_RUNTIME_PUBLISH_STATE::SUCCEEDED;
		m_publishJobStatus = "Published all canonical data domains for exact Valtan source " +
							 m_publishJobExpectedRevision.substr(0u, 12u) +
							 "; restart Server.exe to load it. Durable log: " + m_publishJobOutputPath.string();
	}
	else if (!readExitCode || 0u != exitCode)
	{
		m_publishJobState = SERVER_RUNTIME_PUBLISH_STATE::FAILED;
		m_publishJobStatus = "Server runtime publish failed (exit " +
							 std::to_string(readExitCode ? exitCode : 0xFFFFFFFFu) + "). " + tail +
							 " Durable log: " + m_publishJobOutputPath.string();
	}
	else
	{
		m_publishJobState = SERVER_RUNTIME_PUBLISH_STATE::FAILED;
		m_publishJobStatus =
			"STALE_REVISION: runtime publisher exited successfully without the exact source receipt " +
			m_publishJobExpectedRevision.substr(0u, 12u) +
			"; runtime activation was not acknowledged. Durable log: " + m_publishJobOutputPath.string();
	}
}

// 호출 위치 · CBalanceTool::Render
// 현재 서버 런타임 세트 게시 상태와 상태 문구를 반환하고 요청한 호출자에게 기대 발탄 원본 리비전도 전달한다.
Client::CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE CBalanceTool::Get_ServerRuntimeSetPublishState(
	string& status, double& elapsedSeconds, string* const expectedValtanSourceRevision) const
{
	status = m_publishJobStatus;

	if (nullptr != expectedValtanSourceRevision)
	{
		*expectedValtanSourceRevision = m_publishJobExpectedRevision;
	}

	elapsedSeconds = SERVER_RUNTIME_PUBLISH_STATE::RUNNING == m_publishJobState
						 ? static_cast<double>(GetTickCount64() - m_publishJobStartTick) / 1000.0
						 : 0.0;

	return m_publishJobState;
}

// sourceRevision, status를 Get_ValtanCanonicalSourceRevision에 넘긴다.
bool CBalanceTool::Get_ValtanPublishSourceRevision(string& sourceRevision, string& status) const
{
	if (!m_valtanCommittedRevisionPendingReopen.empty())
	{
		// 판단 1. 저장은 끝났지만 다시 열지 못한 경우에는 당시 영수증의 원본만 게시할 수 있다. 그 뒤 새 편집이 있으면
		// 오래된 영수증과 최신 초안을 모두 보존한 채 게시를 거절한다.
		if (m_valtanDraftGeneration != m_valtanCommittedReopenDraftGeneration)
		{
			status =
				"A newer Valtan draft exists after the committed source receipt; publish was rejected without discarding either revision.";
			return false;
		}

		sourceRevision = m_valtanCommittedRevisionPendingReopen;

		if (!IsLowerSha256(sourceRevision))
		{
			status = "The pending Valtan commit receipt is invalid.";
			return false;
		}

		status = "Pinned the exact Valtan source receipt whose editor reopen is pending.";
		return true;
	}

	if (m_dirty)
	{
		status = "Runtime publish requires a saved Valtan source; unsaved edits were preserved.";
		return false;
	}

	return Get_ValtanCanonicalSourceRevision(sourceRevision, status);
}

bool CBalanceTool::Begin_ValtanProductSave(uint64_t& jobId, string& status)
{
	return Begin_ValtanSaveJob(m_dirty, true, nullptr, jobId, status);
}

// CValtanActionWorkbench::Save_Reload가 소유 문서별 초안과 저장 후 게시 여부를 넘긴다.
// 패턴 변경은 BuildValtanDraftPatch로, 소리·이펙트 등 함께 바꾼 문서는 ownerDrafts로 같은 저장 작업에 전달한다.
// 성공 시 jobId로 시작한 작업을 추적한다. 실제 원본 반영 여부는 Update_ValtanSaveJob이 결과 파일과 리비전을 대조해 확인한다.
bool CBalanceTool::Begin_ValtanCompositionSave(
	const VALTAN_COMPOSITION_OWNER_DRAFTS& ownerDrafts, const bool publishAfterSave, uint64_t& jobId, string& status)
{
	return Begin_ValtanSaveJob(true, publishAfterSave, &ownerDrafts, jobId, status, true);
}

// 직접 호출 · CValtanActionWorkbench::Publish_AfterSave(ValtanActionWorkbench_Publish.cpp)
// false, publishAfterSave, nullptr를 Begin_ValtanSaveJob에 넘긴다.
bool CBalanceTool::Begin_ValtanProductPublishRetry(const bool publishAfterSave, uint64_t& jobId, string& status)
{
	if (m_dirty && m_valtanCommittedRevisionPendingReopen.empty())
	{
		status = "Retry requires a clean saved Valtan source; unsaved edits were preserved.";
		return false;
	}

	return Begin_ValtanSaveJob(false, publishAfterSave, nullptr, jobId, status);
}

// VALTAN_SAVE_JOB_STATE::RUNNING 값이 m_valtanSaveJobState와 다른 경우 이 단계에서 반환한다. VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED 값을 m_valtanVerifiedReloadSourceJoin.state에 기록한다.
void CBalanceTool::Update_ValtanSaveJob()
{
	if (VALTAN_SAVE_JOB_STATE::RUNNING != m_valtanSaveJobState)
	{
		return;
	}

	if (VALTAN_SAVE_JOB_PHASE::WAITING_RELOAD_MANIFEST_ADMISSION == m_valtanSaveJobPhase)
	{
		string launchStatus;

		if (!TryLaunch_ValtanSaveReloadManifest(launchStatus))
		{
			Fail_ValtanSaveJob(std::move(launchStatus));
			return;
		}

		m_valtanSaveJobStatus = std::move(launchStatus);
		return;
	}

	if (nullptr == m_valtanSaveJobProcess)
	{
		Fail_ValtanSaveJob("Valtan Save state lost its child process handle.");
		return;
	}

	const HANDLE process = static_cast<HANDLE>(m_valtanSaveJobProcess);
	const DWORD wait = WaitForSingleObject(process, 0u);

	if (WAIT_TIMEOUT == wait)
	{
		if (!m_valtanSaveJobWarned && GetTickCount64() - m_valtanSaveJobStartTick >= 180000u)
		{
			m_valtanSaveJobWarned = true;
			m_valtanSaveJobStatus =
				"Valtan Save is still running after 180 s; the child remains responsible for commit or rollback.";
		}

		return;
	}

	if (WAIT_FAILED == wait)
	{
		const DWORD waitError = GetLastError();

		CloseHandle(process);
		m_valtanSaveJobProcess = nullptr;
		Fail_ValtanSaveJob(
			"OBSERVATION_LOST: Valtan Save child wait failed (Win32 " + std::to_string(waitError) +
				"). The child was not terminated and another writer will not start.",
			true);
		return;
	}

	DWORD exitCode = 1u;
	const bool readExitCode = WAIT_OBJECT_0 == wait && 0 != GetExitCodeProcess(process, &exitCode);

	CloseHandle(process);
	m_valtanSaveJobProcess = nullptr;

	const string output = ReadTextFile(m_valtanSaveJobCurrentOutputPath);

	if (VALTAN_SAVE_JOB_PHASE::SAVE_COMMAND_RUNNING == m_valtanSaveJobPhase)
	{
		const string receiptText = ReadTextFile(m_valtanSaveJobResultPath);
		VALTAN_SAVE_COMMAND_RESULT result;
		string parseStatus;
		const bool parsed = Parse_ValtanSaveCommandResult(receiptText, result, parseStatus);

		if (parsed && result.expectedSourceRevision == m_valtanSaveJobExpectedSourceRevision &&
			IsLowerSha256(result.sourceRevision) && result.canonicalCommitted)
		{
			m_valtanSaveJobCanonicalCommitted = true;
			m_valtanSaveJobCommittedSourceRevision = result.sourceRevision;
			m_valtanCommittedRevisionPendingReopen = result.sourceRevision;
			m_valtanCommittedReopenDraftGeneration = m_valtanSaveJobDraftGeneration;

			if (0u != result.changedCount)
			{
				CValtanTuningCommandService::Get().Record_GameplaySourceActivationExpectation(
					{},
					"NOT_ACTIVATED",
					"Pattern data was saved asynchronously. Its exact Product/runtime publication is still pending.");
			}
		}

		const bool invalidCandidateReceipt =
			m_valtanSaveJobPublishAfterSave
				? (!IsLowerSha256(result.candidateRevision) ||
				   (result.applyClass != "HOT_RELOAD" && result.applyClass != "ENCOUNTER_RESET" &&
					result.applyClass != "SERVER_RESTART"))
				: (!result.candidateRevision.empty() || !result.applyClass.empty());

		// 실패 조건 1. 자식 프로세스가 정상 종료하고 응답 본문과 영수증을 해석할 수 있어야 한다.
		// 실패 조건 2. 영수증이 방금 만든 후보와 일치하지 않으면 저장 작업을 실패로 끝내고 하위 프로세스의 진단을 남긴다.
		if (!readExitCode || 0u != exitCode || !parsed || !result.ok ||
			result.expectedSourceRevision != m_valtanSaveJobExpectedSourceRevision ||
			result.canonicalCommitted != m_valtanSaveJobCommitCanonicalRequested ||
			!IsLowerSha256(result.sourceRevision) ||
			(!m_valtanSaveJobCommitCanonicalRequested &&
			 result.sourceRevision != m_valtanSaveJobExpectedSourceRevision) ||
			invalidCandidateReceipt)
		{
			const string raw = SummarizePipelineOutput(output);

			Fail_ValtanSaveJob(
				(parsed && !result.failureClass.empty()
					 ? result.failureClass + ": " + result.diagnostic
					 : (!parseStatus.empty()
							? parseStatus
							: "Valtan Save child failed (exit " +
								  std::to_string(readExitCode ? exitCode : 0xFFFFFFFFu) + "): " + raw)));
			return;
		}

		m_valtanSaveJobCommittedSourceRevision = result.sourceRevision;
		m_valtanSaveJobCandidateRevision = result.candidateRevision;
		m_valtanSaveJobApplyClass = result.applyClass;
		m_valtanSaveJobPhase = VALTAN_SAVE_JOB_PHASE::WAITING_RELOAD_MANIFEST_ADMISSION;
		m_valtanSaveJobStatus = "Candidate receipt is complete; waiting to reopen exact canonical source " +
								result.sourceRevision.substr(0u, 12u) + ".";
		return;
	}

	VALTAN_PIPELINE_RESULT manifest;
	string parseStatus;

	// 판단 1. m_valtanVerifiedReloadSourceRevision 갱신은 Parse_ValtanPipelineResult 단계를 통과한 뒤에 실행한다. 앞 단계가
	// 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	// 실패 조건 1. 후보 생성 이후 수행한 원본 재검사가 정상적으로 끝났는지 확인한다.
	// 실패 조건 2. 원본·게시 리비전과 해시가 기대한 조합이어야 새 파일을 검증한 것으로 처리한다.
	if (!readExitCode || 0u != exitCode || !Parse_ValtanPipelineResult(output, manifest, parseStatus) || !manifest.ok ||
		manifest.command != "SOURCE_MANIFEST" || manifest.sourceRevision != m_valtanSaveJobCommittedSourceRevision ||
		manifest.repositorySourceRevision != m_valtanSaveJobCommittedSourceRevision ||
		!manifest.hasAuthoringRevisionField || !manifest.authoringRevision.empty() ||
		!manifest.hasSplitJoinValidatedField || !manifest.splitJoinValidated ||
		!IsLowerSha256(manifest.gameplaySourceRevision) || !IsLowerSha256(manifest.presentationSourceRevision))
	{
		Fail_ValtanSaveJob(
			"STALE_REVISION: exact post-candidate source verification failed: " +
			(!parseStatus.empty() ? parseStatus : SummarizePipelineOutput(output)));
		return;
	}

	if (m_valtanDraftGeneration != m_valtanSaveJobDraftGeneration)
	{
		Fail_ValtanSaveJob(
			"DRAFT_ADVANCED: the immutable Save finished, but a newer in-memory draft exists; canonical reload was not allowed to discard it.");
		return;
	}

	m_valtanVerifiedReloadSourceRevision = manifest.sourceRevision;
	m_valtanVerifiedReloadSourceJoin = {};
	m_valtanVerifiedReloadSourceJoin.gameplaySourcePath = VALTAN_GAMEPLAY_SOURCE_PATH;
	m_valtanVerifiedReloadSourceJoin.presentationSourcePath = VALTAN_PRESENTATION_SOURCE_PATH;
	m_valtanVerifiedReloadSourceJoin.gameplayRevision = manifest.gameplaySourceRevision;
	m_valtanVerifiedReloadSourceJoin.presentationRevision = manifest.presentationSourceRevision;
	m_valtanVerifiedReloadSourceJoin.repositoryRevision = manifest.repositorySourceRevision;
	m_valtanVerifiedReloadSourceJoin.joinedRevision = manifest.sourceRevision;
	m_valtanVerifiedReloadSourceJoin.state = VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED;
	m_valtanVerifiedReloadSourceJoin.diagnostic =
		"Strict join was reverified under the Save job's shared canonical read admission.";

	const bool reloaded = Reload();

	m_valtanVerifiedReloadSourceRevision.clear();
	m_valtanVerifiedReloadSourceJoin = {};
	m_valtanSaveJobReadAdmission.reset();

	// 판단 2. m_valtanCandidateRevision 갱신에 필요한 m_valtanSaveJobCommittedSourceRevision의 조건을 먼저 확인한다.
	// !reloaded || m_valtanSourceRevision != m_valtanSaveJobCommittedSourceRevision인 경우에는 이 호출을 끝낸다.
	if (!reloaded || m_valtanSourceRevision != m_valtanSaveJobCommittedSourceRevision)
	{
		Fail_ValtanSaveJob(
			"COMMIT_SUCCEEDED_REOPEN_FAILED: exact canonical reload failed after candidate publication: " + m_status);
		return;
	}

	string publishableRevision;
	string publishableStatus;

	if (!Get_ValtanPublishSourceRevision(publishableRevision, publishableStatus) ||
		publishableRevision != m_valtanSaveJobCommittedSourceRevision)
	{
		Fail_ValtanSaveJob(
			"STALE_REVISION: the canonical reload does not match Save receipt " +
			m_valtanSaveJobCommittedSourceRevision.substr(0u, 12u) + ". " + publishableStatus);
		return;
	}

	if (!m_valtanSaveJobPublishAfterSave)
	{
		m_valtanSaveJobPhase = VALTAN_SAVE_JOB_PHASE::NONE;
		m_valtanSaveJobState = VALTAN_SAVE_JOB_STATE::SUCCEEDED;
		m_valtanSaveJobStatus = "Saved and reopened exact Valtan source " +
								m_valtanSaveJobCommittedSourceRevision.substr(0u, 12u) +
								". Automatic candidate/runtime publish is disabled for this Save.";
		return;
	}

	m_valtanCandidateRevision = m_valtanSaveJobCandidateRevision;
	m_valtanCandidateApplyClass = m_valtanSaveJobApplyClass;
	string activationStatus;

	if (!Complete_ValtanCandidateActivation(activationStatus))
	{
		Fail_ValtanSaveJob("ACTIVATION_PREPARATION_FAILED: " + activationStatus);
		return;
	}

	m_valtanSaveJobPhase = VALTAN_SAVE_JOB_PHASE::NONE;
	m_valtanSaveJobState = VALTAN_SAVE_JOB_STATE::SUCCEEDED;
	m_valtanSaveJobStatus =
		"Saved and reopened exact Valtan source " + m_valtanSaveJobCommittedSourceRevision.substr(0u, 12u) +
		", published candidate " + m_valtanSaveJobCandidateRevision.substr(0u, 12u) + ". " + activationStatus +
		" Accept local owner bytes, consume this receipt, reopen Composition/Boss graphs, then start Full DataOnly for the same source revision.";
}

// receipt.jobId에 m_valtanSaveJobId 값을 기록한다.
Client::CBalanceTool::VALTAN_SAVE_JOB_STATE CBalanceTool::Get_ValtanSaveJobState(VALTAN_SAVE_JOB_RECEIPT& receipt) const
{
	receipt = {};
	receipt.jobId = m_valtanSaveJobId;
	receipt.state = m_valtanSaveJobState;
	receipt.canonicalCommitted = m_valtanSaveJobCanonicalCommitted;
	receipt.runtimePublishRequested = m_valtanSaveJobPublishAfterSave;
	receipt.expectedSourceRevision = m_valtanSaveJobExpectedSourceRevision;
	receipt.committedSourceRevision = m_valtanSaveJobCommittedSourceRevision;
	receipt.candidateRevision = m_valtanSaveJobCandidateRevision;
	receipt.applyClass = m_valtanSaveJobApplyClass;
	receipt.status = m_valtanSaveJobStatus;

	// 판단 1. receipt.durableLogs에 넣을 값은 m_valtanSaveJobOutputPaths의 각 항목에서 가져온다.
	for (const std::filesystem::path& path : m_valtanSaveJobOutputPaths)
	{
		receipt.durableLogs.push_back(path.string());
	}

	return m_valtanSaveJobState;
}

// 직접 호출 · CValtanActionWorkbench::Update_SaveState(ValtanActionWorkbench_Publish.cpp)
// 0u 값이 jobId와 같은 경우 또는 jobId 값이 m_valtanSaveJobId와 다른 경우 false를 반환한다. 입력 receipt를 Get_ValtanSaveJobState에 전달한다.
bool CBalanceTool::Consume_ValtanSaveJobReceipt(const uint64_t jobId, VALTAN_SAVE_JOB_RECEIPT& receipt, string& status)
{
	if (0u == jobId || jobId != m_valtanSaveJobId)
	{
		status = "Valtan Save receipt job id is stale or unknown.";
		return false;
	}

	if (VALTAN_SAVE_JOB_STATE::RUNNING == m_valtanSaveJobState || VALTAN_SAVE_JOB_STATE::IDLE == m_valtanSaveJobState)
	{
		status = "Valtan Save receipt is not terminal yet.";
		return false;
	}

	// 판단 1. VALTAN_SAVE_JOB_STATE::OBSERVATION_LOST인 경우의 반환값은 false이다. 다른 상태에서 사용하는
	// Get_ValtanSaveJobState 호출까지 진행하지 않는다.
	if (VALTAN_SAVE_JOB_STATE::OBSERVATION_LOST == m_valtanSaveJobState)
	{
		status =
			"OBSERVATION_LOST receipt cannot be consumed while its child may still own the writer; inspect the durable log and restart only after it exits.";
		return false;
	}

	(void)Get_ValtanSaveJobState(receipt);
	status = receipt.status;
	Reset_ValtanSaveJob();

	return true;
}

// 저장 작업이나 서버 데이터 게시가 이미 진행 중이면 중복 저장을 거부한다.
bool CBalanceTool::Save_ValtanCompositionProduct(const VALTAN_COMPOSITION_OWNER_DRAFTS& ownerDrafts, string& status)
{
	// 판단 1. 각 저장 단계의 실패 원인은 status로 전달한다.
	if (VALTAN_SAVE_JOB_STATE::IDLE != m_valtanSaveJobState || Is_ServerRuntimeSetPublishRunning())
	{
		status = Is_ServerRuntimeSetPublishRunning()
					 ? "PUBLISH_BUSY: Composition Save cannot overlap the full DataOnly publisher."
					 : "SAVE_BUSY: Composition Save cannot overlap an asynchronous Save receipt.";
		return false;
	}

	string stepStatus;

	if (!RunValtanDraftCommand(L"CommitCanonicalDraft", stepStatus, &ownerDrafts))
	{
		status = "Composition Save failed; Pattern, Sound, and Effect V2 files were preserved: " + stepStatus;
		return false;
	}

	status = std::move(stepStatus);

	return true;
}

bool CBalanceTool::Save_ValtanCanonicalProduct(string& status)
{
	if (VALTAN_SAVE_JOB_STATE::IDLE != m_valtanSaveJobState || Is_ServerRuntimeSetPublishRunning())
	{
		status = Is_ServerRuntimeSetPublishRunning()
					 ? "PUBLISH_BUSY: canonical Save cannot overlap the full DataOnly publisher."
					 : "SAVE_BUSY: canonical Save cannot overlap an asynchronous Save receipt.";
		return false;
	}

	string stepStatus;

	// 판단 1. 게시나 비동기 저장이 진행 중이면 새 쓰기를 시작하지 않는다. 초안 검증을 통과한 뒤에만 원본과
	// Product를 함께 교체하는 저장 명령으로 넘긴다.
	if (!Validate_ValtanDraft(stepStatus))
	{
		status = "Canonical Save validation failed; every source/Product owner was preserved: " + stepStatus;
		return false;
	}

	if (!RunValtanDraftCommand(L"CommitCanonicalDraft", stepStatus))
	{
		status =
			"Canonical source/Product commit failed; the previous admitted generation was preserved: " + stepStatus;
		return false;
	}

	status = std::move(stepStatus);

	return true;
}

// Save_ValtanProduct에 RetryStatus를 인자로 전달한다.
bool CBalanceTool::Retry_ValtanProductPublishApply(string& status)
{
	if (VALTAN_SAVE_JOB_STATE::IDLE != m_valtanSaveJobState || Is_ServerRuntimeSetPublishRunning())
	{
		status = Is_ServerRuntimeSetPublishRunning() ? "PUBLISH_BUSY: Retry cannot overlap the full DataOnly publisher."
													 : "SAVE_BUSY: Retry cannot overlap an asynchronous Save receipt.";
		return false;
	}

	// 판단 1. CommitCanonicalDraft가 원본을 이미 저장해도 편집기에서 새 Product 열기에 실패할 수
	// 있다. 이후 편집이 없을 때만 그 영수증의 리비전을 다시 열어 게시를 이어 간다.
	if (!m_valtanCommittedRevisionPendingReopen.empty())
	{
		if (m_valtanDraftGeneration != m_valtanCommittedReopenDraftGeneration)
		{
			status =
				"Retry Publish / Apply preserved newer unsaved Valtan edits. Save or discard those edits before reopening the earlier committed revision.";
			return false;
		}

		const string ExpectedRevision = m_valtanCommittedRevisionPendingReopen;

		if (!Reload())
		{
			status =
				"Retry Publish / Apply could not reopen the already committed Valtan revision; no source file was rewritten: " +
				m_status;
			return false;
		}

		if (m_valtanSourceRevision != ExpectedRevision ||
			VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED != m_valtanSourceJoin.state)
		{
			status =
				"Retry Publish / Apply reopened a different canonical Valtan revision; no candidate was published or applied.";
			return false;
		}
	}
	else if (m_dirty)
	{
		status = "Retry Publish / Apply requires a clean saved Valtan source. Existing unsaved edits were preserved.";
		return false;
	}

	// 판단 2. Save_ValtanProduct는 초안이 수정된 경우에만 원본을 쓴다. 위에서 저장본과 편집 상태를
	// 대조했으므로 재시도는 그 저장본을 게시하고 적용하는 데서 이어진다.
	string RetryStatus;

	if (!Save_ValtanProduct(RetryStatus))
	{
		status = "Retry Publish / Apply failed without rewriting the saved Valtan source: " + RetryStatus;
		return false;
	}

	status =
		"Retry Publish / Apply reused the clean saved Valtan source without another canonical commit. " + RetryStatus;

	return true;
}

bool CBalanceTool::Validate_ValtanDraft(string& status)
{
	return RunValtanDraftCommand(L"ValidateDraft", status);
}

bool CBalanceTool::Save_ValtanAuthoring(string& status)
{
	return RunValtanDraftCommand(L"SaveAuthoring", status);
}

bool CBalanceTool::Publish_ValtanCandidate(string& status)
{
	return RunValtanDraftCommand(L"PublishCandidate", status);
}

// m_valtanCandidateRevision가 비어 있는 경우 false를 반환한다. status를 RequestValtanHotReload에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool CBalanceTool::Apply_ValtanRevision(string& status)
{
	if (m_dirty)
	{
		status = "Apply Revision blocked: save the current Valtan authoring draft first.";
		return false;
	}

	if (m_valtanCandidateRevision.empty())
	{
		status = "Apply Revision blocked: publish a candidate first.";
		return false;
	}

	// 판단 1. 저장한 초안으로 게시 후보를 만들었어도 실행 중인 서버에 적용할 수 있는지는 후보의 적용 등급이 정한다.
	// HOT_RELOAD인 경우에만 서버에 교체를 요청한다.
	if ("HOT_RELOAD" != m_valtanCandidateApplyClass)
	{
		status = "Apply Revision blocked: candidate apply class is " +
				 (m_valtanCandidateApplyClass.empty() ? string("NONE") : m_valtanCandidateApplyClass) + ".";
		return false;
	}

	return RequestValtanHotReload(status);
}

// 구형 Encounter의 serverMotion 한 건이다. 이동을 선언한 패턴만 이 경로에 들어온다.
// 착지점과 각 구간의 시각은 같은 이동에 속한다. 일부만 읽은 값은 호출자의 임시 패턴과 함께 폐기한다.
bool CBalanceTool::Read_LegacyServerMotion(const DATA_JSON_VALUE& value, SERVER_MOTION_EDIT& motion)
{
	// 판단 1. 첫 단계에서 이륙하고 travelStageId가 가리키는 단계에서 이동한다.
	// 각 시간 구간이 실제 단계 길이 안에 들어오는지는 단계 목록이 완성된 뒤 ValidateDraft가 검사한다.
	if (!IsExactObject(
			value,
			{"kind",
			 "anchorId",
			 "landingPosition",
			 "apexHeight",
			 "travelStageId",
			 "takeoffStartMs",
			 "takeoffEndMs",
			 "travelStartMs",
			 "travelEndMs"}) ||
		!ReadString(value, "kind", motion.kind) || !ReadString(value, "anchorId", motion.anchorId) ||
		!ReadString(value, "travelStageId", motion.travelStageId))
	{
		return false;
	}

	if (!ReadU32(value, "takeoffStartMs", motion.takeoffStartMs) ||
		!ReadU32(value, "takeoffEndMs", motion.takeoffEndMs) ||
		!ReadU32(value, "travelStartMs", motion.travelStartMs) || !ReadU32(value, "travelEndMs", motion.travelEndMs))
	{
		return false;
	}

	// 판단 2. 착지점은 X, Y, Z 순서로 저장된다. 일부 축을 기본값으로 대체하면 다른 곳에 착지하므로 세 축을 모두 요구한다.
	const DATA_JSON_VALUE* landing = Field(value, "landingPosition", DATA_JSON_TYPE::ARRAY);

	if (nullptr == landing || 3u != landing->Get_Array().size())
	{
		return false;
	}

	const auto& coordinates = landing->Get_Array();

	for (const DATA_JSON_VALUE& axis : coordinates)
	{
		if (!axis.Is_Number() || !std::isfinite(axis.Get_Number()))
		{
			return false;
		}
	}

	if (!Read_Double(value, "apexHeight", motion.apexHeight))
	{
		return false;
	}

	motion.landingX = coordinates[0].Get_Number();
	motion.landingY = coordinates[1].Get_Number();
	motion.landingZ = coordinates[2].Get_Number();
	motion.enabled = true;

	return true;
}

// 단계 순서가 곧 행동 순서다. 한 단계 안에서 언제, 어디를, 어떤 피해와 반응으로 타격할지 읽는다.
bool CBalanceTool::Read_LegacyPatternStage(const DATA_JSON_VALUE& value, PATTERN_STAGE_EDIT& stage)
{
	if (!IsExactObject(
			value,
			{"stageId",
			 "actionId",
			 "stageKind",
			 "durationMs",
			 "hitShape",
			 "hitOuterRadius",
			 "hitInnerRadius",
			 "hitAngleDegrees",
			 "hitLength",
			 "hitHalfWidth",
			 "hitCount",
			 "hitIntervalMs",
			 "hitDelayMs",
			 "serverDamageProfileId",
			 "pushRangeM",
			 "pushMs",
			 "knockdown",
			 "downMs"}))
	{
		return false;
	}

	// 판단 1. 단계 ID는 서버 이동 구간을 찾는 키다. actionId는 이 단계에서 재생할 동작을 가리킨다.
	if (!ReadString(value, "stageId", stage.stageId) || !ReadString(value, "actionId", stage.actionId) ||
		!ReadString(value, "stageKind", stage.stageKind) || !ReadU32(value, "durationMs", stage.durationMs))
	{
		return false;
	}

	// 판단 2. 모양별로 사용하지 않는 치수도 문서에 남아 있다. 여기서는 값을 보존하고 ValidateDraft에서 모양과 대조한다.
	if (!ReadString(value, "hitShape", stage.hitShape) || !Read_Double(value, "hitOuterRadius", stage.hitOuterRadius) ||
		!Read_Double(value, "hitInnerRadius", stage.hitInnerRadius) ||
		!Read_Double(value, "hitAngleDegrees", stage.hitAngleDegrees) ||
		!Read_Double(value, "hitLength", stage.hitLength) || !Read_Double(value, "hitHalfWidth", stage.hitHalfWidth))
	{
		return false;
	}

	// 판단 3. 타격 횟수와 시각은 단계 기준이다. 실제 피해율을 찾는 키는 serverDamageProfileId에서 가져온다.
	if (!ReadU32(value, "hitCount", stage.hitCount) || !ReadU32(value, "hitIntervalMs", stage.hitIntervalMs) ||
		!ReadU32(value, "hitDelayMs", stage.hitDelayMs) ||
		!ReadString(value, "serverDamageProfileId", stage.damageProfileId))
	{
		return false;
	}

	return Read_Double(value, "pushRangeM", stage.pushRangeM) && ReadU32(value, "pushMs", stage.pushMs) &&
		   ReadU32(value, "downMs", stage.downMs) && Read_Boolean(value, "knockdown", stage.knockdown);
}

// Reload의 구형 patterns 배열에서 한 행을 읽는다. 원본 JSON의 주소를 남기지 않고 편집에 필요한 값만 보관한다.
bool CBalanceTool::Read_LegacyPattern(const DATA_JSON_VALUE& value, PATTERN_EDIT& row)
{
	// 판단 1. 선택 필드는 serverMotion 하나다. v4 전용 정보를 모른 채 버리지 않도록 나머지 키는 정확히 대조한다.
	if (!IsExactObject(
			value,
			{"patternId",
			 "displayName",
			 "actionId",
			 "sourceActionIds",
			 "selectionMode",
			 "minimumHealthBar",
			 "maximumHealthBar",
			 "triggerHealthBar",
			 "triggerOrder",
			 "armorRequirement",
			 "phaseRequirement",
			 "invulnerableWhileRunning",
			 "selectionWeight",
			 "maximumConsecutiveUses",
			 "minimumRange",
			 "maximumRange",
			 "stages"},
			{"serverMotion"}))
	{
		return false;
	}

	const DATA_JSON_VALUE* sourceActions = Field(value, "sourceActionIds", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* stages = Field(value, "stages", DATA_JSON_TYPE::ARRAY);

	if (nullptr == sourceActions || sourceActions->Get_Array().empty() || nullptr == stages ||
		stages->Get_Array().empty())
	{
		return false;
	}

	// 판단 2. 표시 이름은 편집 화면에 쓰고, 패턴과 행동을 다시 찾을 때는 문자열 ID를 쓴다.
	if (!ReadString(value, "patternId", row.patternId) || !ReadString(value, "displayName", row.displayName) ||
		!ReadString(value, "actionId", row.actionId))
	{
		return false;
	}

	// 판단 3. 체력 범위와 기믹 발동 줄을 모두 보존한다. 사용하지 않는 값이 0인지, 보스의 전체 줄 수를 넘는지는
	// ValidateDraft가 해당 보스의 maximumHealthBars를 찾은 뒤 Is_ValidPatternSelection에서 확인한다.
	if (!ReadString(value, "selectionMode", row.selectionMode) ||
		!ReadU32(value, "minimumHealthBar", row.minimumHealthBar) ||
		!ReadU32(value, "maximumHealthBar", row.maximumHealthBar) ||
		!ReadU32(value, "triggerHealthBar", row.triggerHealthBar) || !ReadU32(value, "triggerOrder", row.triggerOrder))
	{
		return false;
	}

	// 판단 4. 갑옷과 페이즈는 독립된 조건이다. 알 수 없는 값을 ANY로 바꾸면 원래 금지한 상태에서도 선택된다.
	if (!ReadString(value, "armorRequirement", row.armorRequirement) ||
		(row.armorRequirement != "ANY" && row.armorRequirement != "ARMORED" && row.armorRequirement != "STRIPPED"))
	{
		return false;
	}

	if (!ReadString(value, "phaseRequirement", row.phaseRequirement) ||
		(row.phaseRequirement != "ANY" && row.phaseRequirement != "PHASE_ONE" && row.phaseRequirement != "PHASE_TWO"))
	{
		return false;
	}

	if (!Read_Boolean(value, "invulnerableWhileRunning", row.invulnerableWhileRunning) ||
		!ReadU32(value, "selectionWeight", row.selectionWeight) ||
		!ReadU32(value, "maximumConsecutiveUses", row.maximumConsecutiveUses) ||
		!Read_Double(value, "minimumRange", row.minimumRange) || !Read_Double(value, "maximumRange", row.maximumRange))
	{
		return false;
	}

	// 판단 5. 생략한 이동은 기본값인 비활성 상태다. 이동 키가 있는데 내용이 잘못된 경우에는 패턴 전체를 거절한다.
	const DATA_JSON_VALUE* serverMotion = value.Find("serverMotion");

	if (nullptr != serverMotion && !Read_LegacyServerMotion(*serverMotion, row.serverMotion))
	{
		return false;
	}

	// 판단 6. 원본 행동 ID는 1부터 시작하는 정수다. 변환 전에 소수와 범위를 검사해 다른 ID로 바뀌는 일을 막는다.
	row.sourceActionIds.reserve(sourceActions->Get_Array().size());

	for (const DATA_JSON_VALUE& sourceAction : sourceActions->Get_Array())
	{
		if (!sourceAction.Is_Number())
		{
			return false;
		}

		const double id = sourceAction.Get_Number();

		if (!std::isfinite(id) || std::floor(id) != id || id <= 0.0 ||
			id > static_cast<double>((numeric_limits<uint32_t>::max)()))
		{
			return false;
		}

		row.sourceActionIds.push_back(static_cast<uint32_t>(id));
	}

	row.stages.reserve(stages->Get_Array().size());

	for (const DATA_JSON_VALUE& stageValue : stages->Get_Array())
	{
		PATTERN_STAGE_EDIT stage{};

		if (!Read_LegacyPatternStage(stageValue, stage))
		{
			return false;
		}

		row.stages.push_back(std::move(stage));
	}

	return true;
}

// 각 문서를 임시 목록에 읽고 발탄 저작 트리까지 확인한 뒤 편집 상태를 교체한다.
bool CBalanceTool::Reload()
{
	m_initializationAttempted = true;
	m_initialized = false;

	if (VALTAN_SAVE_JOB_STATE::IDLE != m_valtanSaveJobState && m_valtanVerifiedReloadSourceRevision.empty())
	{
		m_status =
			"SAVE_BUSY: canonical reload is blocked until the asynchronous Save receipt is terminal and consumed.";
		return false;
	}

	if (Is_ServerRuntimeSetPublishRunning())
	{
		m_status =
			"PUBLISH_BUSY: canonical reload is blocked while the full DataOnly publisher is running or cannot be observed.";
		return false;
	}

	/* Revoke write authority before any I/O. Every early return below keeps the
	   prior committed vectors intact, but they are diagnostic-only until this
	   exact parse/validate/stage transaction reaches the final commit. */
	const bool_t bHadDisplayableValtanView = Can_DisplayValtanView(m_eValtanViewAdmission);

	m_eValtanViewAdmission =
		bHadDisplayableValtanView ? VALTAN_VIEW_ADMISSION::STALE_PRESERVED : VALTAN_VIEW_ADMISSION::REJECTED;
	CValtanCanonicalProductReadAdmission CanonicalAdmission;
	VALTAN_CANONICAL_READ_DIAGNOSTIC CanonicalDiagnostic;

	if (!CanonicalAdmission.Acquire(CanonicalDiagnostic))
	{
		m_status = "Reload failed before staging; the previous Balance/Workbench draft was preserved: " +
				   CanonicalDiagnostic.strStatus;
		return false;
	}

	DATA_JSON_VALUE playerRoot;
	DATA_JSON_VALUE skillRoot;
	DATA_JSON_VALUE damageRoot;
	DATA_JSON_VALUE bossRoot;
	DATA_JSON_VALUE encounterRoot;
	DATA_JSON_VALUE receiptRoot;
	string status;

	// 판단 1. IsExactObject도 skillRoot를 사용하므로 먼저 ReadJson의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!ReadJson(L"Balance/PlayerProfiles.json", playerRoot, status) ||
		!ReadJson(L"Balance/PlayerSkills.json", skillRoot, status) ||
		!ReadJson(L"Balance/DamageProfiles.json", damageRoot, status) ||
		!ReadJson(L"Balance/BossProfiles.json", bossRoot, status) ||
		!ReadJson(L"Encounters/Valtan/ValtanEncounter.json", encounterRoot, status) ||
		!ReadJson(L"Balance/Reference/Official/2026-08-05.balance-provenance.receipt.json", receiptRoot, status))
	{
		m_status = "Reload failed: " + status;
		return false;
	}

	uint32_t bossFormatVersion = 0u;
	uint32_t encounterFormatVersion = 0u;

	// 실패 조건 1. 플레이어·스킬·보스 등 각 문서의 루트에는 해당 종류가 소유한 필드만 허용한다.
	// 실패 조건 2. 스키마와 형식 버전을 모두 대조해야 서로 다른 버전의 문서를 한 묶음으로 읽지 않는다.
	if (!IsExactObject(playerRoot, {"schema", "formatVersion", "players"}) ||
		!Has_SchemaVersion(playerRoot, "lostark.player-profiles", 2u) ||
		!IsExactObject(skillRoot, {"schema", "formatVersion", "skills"}) ||
		!Has_SchemaVersion(skillRoot, "lostark.player-skills", 3u) ||
		!IsExactObject(damageRoot, {"schema", "formatVersion", "profiles"}) ||
		!Has_SchemaVersion(damageRoot, "lostark.damage-profiles", 2u) ||
		!IsExactObject(bossRoot, {"schema", "formatVersion", "bosses"}) ||
		!ReadU32(bossRoot, "formatVersion", bossFormatVersion) ||
		(bossFormatVersion != 3u && bossFormatVersion != 4u) ||
		nullptr == Field(bossRoot, "schema", DATA_JSON_TYPE::STRING) ||
		bossRoot.Find("schema")->Get_String() != "lostark.boss-profiles" ||
		!IsExactObject(
			encounterRoot,
			{"schema",
			 "formatVersion",
			 "encounterId",
			 "bossArchetypeId",
			 "authority",
			 "fixedTickHz",
			 "introPatternId",
			 "states",
			 "patterns"}) ||
		!ReadU32(encounterRoot, "formatVersion", encounterFormatVersion) || encounterFormatVersion != 4u ||
		nullptr == Field(encounterRoot, "schema", DATA_JSON_TYPE::STRING) ||
		encounterRoot.Find("schema")->Get_String() != "lostark.encounter-profile" ||
		!IsExactObject(
			receiptRoot,
			{"schema",
			 "formatVersion",
			 "sourceBuildId",
			 "referenceSkillLevel",
			 "extractorSha256",
			 "sourceFiles",
			 "coverage",
			 "entries"}) ||
		!Has_SchemaVersion(receiptRoot, "lostark.balance-provenance-receipt", 1u))
	{
		m_status = "Reload failed: schema/version or root fields are not exact.";
		return false;
	}

	vector<PLAYER_EDIT> players;
	vector<SKILL_EDIT> skills;
	vector<DAMAGE_EDIT> damageProfiles;
	vector<BOSS_EDIT> bosses;
	vector<PATTERN_EDIT> patterns;
	vector<ENCOUNTER_STATE_EDIT> states;
	VALTAN_PATTERN_TREE_VIEW valtanPatternTree;
	vector<LEGACY_PATTERN_SUMMARY> legacyPatterns;
	string valtanPatternStatus;
	VALTAN_AXE_VOLLEY_EDIT valtanAxeVolley;
	unordered_map<string, string> bases;
	const DATA_JSON_VALUE* playerArray = Field(playerRoot, "players", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* skillArray = Field(skillRoot, "skills", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* damageArray = Field(damageRoot, "profiles", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* bossArray = Field(bossRoot, "bosses", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* productPatternArray = Field(encounterRoot, "patterns", DATA_JSON_TYPE::ARRAY);

	// 발탄의 실제 patterns는 생성된 Encounter v4에 속한다. 아래 ReloadValtanPatternAuthoring이 이를 저작 트리와 대조한다.
	// 구형 PATTERN_EDIT에는 v4 전용 필드가 없어 다시 쓰면 정보가 사라진다. 구형 읽기 경로는 빈 배열로 유지한다.
	const DATA_JSON_VALUE emptyPatternArray = DATA_JSON_VALUE::Array(DATA_JSON_VALUE::ARRAY{});
	const DATA_JSON_VALUE* patternArray = &emptyPatternArray;
	const DATA_JSON_VALUE* stateArray = Field(encounterRoot, "states", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* receiptArray = Field(receiptRoot, "entries", DATA_JSON_TYPE::ARRAY);

	// 판단 2. playerArray의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == playerArray || nullptr == skillArray || nullptr == damageArray || nullptr == bossArray ||
		nullptr == productPatternArray || nullptr == stateArray || nullptr == receiptArray)
	{
		m_status = "Reload failed: balance array is missing.";
		return false;
	}

	// 판단 3. players에 넣을 값은 playerArray->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& value : playerArray->Get_Array())
	{
		PLAYER_EDIT row{};

		// 실패 조건 1. 캐릭터 프로필에 필요한 HP·자원·공격·방어 항목이 빠지거나 다른 타입이면 거절한다.
		// 실패 조건 2. 이동·아이덴티티·자세의 값도 같은 프로필에서 읽어야 부분적으로만 채운 프로필이 등록되지 않는다.
		if (!IsExactObject(
				value,
				{"characterClass",
				 "maximumHp",
				 "maximumResource",
				 "resourceRegenPerSecond",
				 "attackPower",
				 "defense",
				 "moveSpeed",
				 "defenseStanceMoveSpeedScale",
				 "maximumIdentity",
				 "identityRegenPerSecond",
				 "identityDrainPerSecond",
				 "identityStanceSwitchCost",
				 "identityCyclic",
				 "defaultStance"}) ||
			!ReadString(value, "characterClass", row.characterClass) || !ReadU32(value, "maximumHp", row.maximumHp) ||
			!ReadU32(value, "maximumResource", row.maximumResource) ||
			!ReadU32(value, "resourceRegenPerSecond", row.resourceRegenPerSecond) ||
			!ReadU32(value, "attackPower", row.attackPower) || !ReadU32(value, "defense", row.defense) ||
			!Read_Double(value, "moveSpeed", row.moveSpeed) ||
			!Read_Double(value, "defenseStanceMoveSpeedScale", row.defenseStanceMoveSpeedScale) ||
			!ReadU32(value, "maximumIdentity", row.maximumIdentity) ||
			!ReadU32(value, "identityRegenPerSecond", row.identityRegenPerSecond) ||
			!ReadU32(value, "identityDrainPerSecond", row.identityDrainPerSecond) ||
			!ReadU32(value, "identityStanceSwitchCost", row.identityStanceSwitchCost) ||
			!ReadU32(value, "identityCyclic", row.identityCyclic) ||
			!ReadString(value, "defaultStance", row.defaultStance))
		{
			m_status = "Reload failed: invalid player profile.";
			return false;
		}

		players.push_back(std::move(row));
	}

	for (const DATA_JSON_VALUE& value : skillArray->Get_Array())
	{
		SKILL_EDIT row{};
		const DATA_JSON_VALUE* stagesValue = Field(value, "comboStages", DATA_JSON_TYPE::ARRAY);

		// 실패 조건 1. 스킬 ID·입력 슬롯·시간·비용 등 필수 항목을 먼저 읽는다.
		// 실패 조건 2. 행동·효과와 콤보 단계 자료가 있어야 해당 스킬을 편집할 수 있다. 오류에는 가능한 경우 실제 스킬 ID를 남긴다.
		if (!IsExactObject(
				value,
				{"skillId",
				 "staggerDamage",
				 "partDamage",
				 "counterPower",
				 "characterClass",
				 "inputSlot",
				 "displayName",
				 "actionId",
				 "skillKind",
				 "cooldownMs",
				 "actionDurationMs",
				 "hitTimeMs",
				 "resourceCost",
				 "identityCost",
				 "movementDistance",
				 "maximumRange",
				 "serverDamageProfileId",
				 "effectId",
				 "requiredStance",
				 "setsStance",
				 "comboStages"},
				{"rootMotionScale"}) ||
			!ReadU32(value, "skillId", row.skillId) || !ReadU32(value, "staggerDamage", row.staggerDamage) ||
			!ReadU32(value, "partDamage", row.partDamage) || !ReadU32(value, "counterPower", row.counterPower) ||
			!ReadString(value, "characterClass", row.characterClass) ||
			!ReadString(value, "inputSlot", row.inputSlot) || !ReadString(value, "displayName", row.displayName) ||
			!ReadString(value, "actionId", row.actionId) || !ReadString(value, "skillKind", row.skillKind) ||
			!ReadU32(value, "cooldownMs", row.cooldownMs) ||
			!ReadU32(value, "actionDurationMs", row.actionDurationMs) || !ReadU32(value, "hitTimeMs", row.hitTimeMs) ||
			!ReadU32(value, "resourceCost", row.resourceCost) || !ReadU32(value, "identityCost", row.identityCost) ||
			!Read_Double(value, "movementDistance", row.movementDistance) ||
			!Read_Double(value, "maximumRange", row.maximumRange) ||
			!ReadString(value, "serverDamageProfileId", row.damageProfileId) ||
			!ReadString(value, "effectId", row.effectId) || !ReadString(value, "requiredStance", row.requiredStance) ||
			!ReadString(value, "setsStance", row.setsStance) || nullptr == stagesValue)
		{
			uint32_t rejectedSkillId = 0u;
			(void)ReadU32(value, "skillId", rejectedSkillId);
			m_status = "Reload failed: invalid skill definition (skillId=" + std::to_string(rejectedSkillId) + ").";
			return false;
		}

		if (nullptr != value.Find("rootMotionScale"))
		{
			double scale = 0.0;

			if (!Read_Double(value, "rootMotionScale", scale) || scale <= 0.0 || scale > 8.0 || scale == 1.0)
			{
				m_status = "Reload failed: invalid rootMotionScale for skill " + std::to_string(row.skillId) +
						   ". Expected 0 < scale <= 8, excluding 1.";
				return false;
			}

			row.rootMotionScale = scale;
		}

		for (const DATA_JSON_VALUE& stageValue : stagesValue->Get_Array())
		{
			COMBO_STAGE_EDIT stage{};

			if (!IsExactObject(
					stageValue,
					{"actionDurationMs", "hitTimeMs", "comboAdvanceMs", "inputOpenMs", "inputCloseMs"}) ||
				!ReadU32(stageValue, "actionDurationMs", stage.actionDurationMs) ||
				!ReadU32(stageValue, "hitTimeMs", stage.hitTimeMs) ||
				!ReadU32(stageValue, "comboAdvanceMs", stage.comboAdvanceMs) ||
				!ReadU32(stageValue, "inputOpenMs", stage.inputOpenMs) ||
				!ReadU32(stageValue, "inputCloseMs", stage.inputCloseMs))
			{
				m_status = "Reload failed: invalid combo stage.";
				return false;
			}

			row.comboStages.push_back(stage);
		}

		skills.push_back(std::move(row));
	}

	for (const DATA_JSON_VALUE& value : damageArray->Get_Array())
	{
		DAMAGE_EDIT row{};

		if (!IsExactObject(value, {"damageProfileId", "damageRatePercent"}) ||
			!ReadString(value, "damageProfileId", row.damageProfileId) ||
			!ReadU32(value, "damageRatePercent", row.damageRatePercent))
		{
			return false;
		}

		damageProfiles.push_back(std::move(row));
	}

	for (const DATA_JSON_VALUE& value : bossArray->Get_Array())
	{
		BOSS_EDIT row{};

		if (!ReadString(value, "archetypeId", row.archetypeId) || !ReadString(value, "encounterId", row.encounterId) ||
			!ReadString(value, "displayName", row.displayName) || !Read_BossHp(value, "maximumHp", row.maximumHp) ||
			!ReadU32(value, "maximumHealthBars", row.maximumHealthBars) ||
			!ReadU32(value, "attackPower", row.attackPower) ||
			!Read_Double(value, "collisionRadius", row.collisionRadius) ||
			!Read_Double(value, "engageDistance", row.engageDistance) ||
			!Read_Double(value, "moveSpeed", row.moveSpeed))
		{
			return false;
		}

		const DATA_JSON_VALUE* phasePolicy = value.Find("phasePolicy");

		if (4u == bossFormatVersion)
		{
			if (nullptr == phasePolicy || !phasePolicy->Is_Object() ||
				!ReadString(*phasePolicy, "kind", row.phasePolicyKind))
			{
				return false;
			}

			if (row.phasePolicyKind == "AUTHORED_PATTERN_EVENT")
			{
				if (!IsExactObject(*phasePolicy, {"kind"}))
				{
					return false;
				}
			}
			else if (row.phasePolicyKind == "HEALTH_PERCENT_THRESHOLD")
			{
				if (!IsExactObject(*phasePolicy, {"kind", "thresholdPercent"}) ||
					!ReadU32(*phasePolicy, "thresholdPercent", row.phasePolicyThresholdPercent))
				{
					return false;
				}
			}
			else
			{
				return false;
			}
		}
		else
		{
			row.phasePolicyKind = "HEALTH_PERCENT_THRESHOLD";

			if (!ReadU32(value, "phaseTwoHpPercent", row.phasePolicyThresholdPercent))
			{
				return false;
			}
		}

		bosses.push_back(std::move(row));
	}

	// 구형 목록은 한 행의 선택 조건, 서버 이동, 모든 단계가 유효해야만 그 행을 임시 목록에 넣는다.
	for (const DATA_JSON_VALUE& value : patternArray->Get_Array())
	{
		PATTERN_EDIT row{};

		if (!Read_LegacyPattern(value, row))
		{
			return false;
		}

		patterns.push_back(std::move(row));
	}

	for (const DATA_JSON_VALUE& value : stateArray->Get_Array())
	{
		ENCOUNTER_STATE_EDIT row{};

		if (!IsExactObject(value, {"id", "actionId", "next"}) || !ReadString(value, "id", row.id) ||
			!ReadString(value, "actionId", row.actionId))
		{
			return false;
		}

		const DATA_JSON_VALUE* next = value.Find("next");

		if (nullptr == next || (!next->Is_Null() && !next->Is_String()))
		{
			return false;
		}

		row.hasNext = next->Is_String();

		if (row.hasNext)
		{
			row.next = next->Get_String();
		}

		states.push_back(std::move(row));
	}

	string encounterId;
	string bossArchetypeId;
	string authority;
	string introPatternId;
	uint32_t fixedTickHz = 0;

	if (!ReadString(encounterRoot, "encounterId", encounterId) ||
		!ReadString(encounterRoot, "bossArchetypeId", bossArchetypeId) ||
		!ReadString(encounterRoot, "authority", authority) ||
		!ReadString(encounterRoot, "introPatternId", introPatternId) ||
		!ReadU32(encounterRoot, "fixedTickHz", fixedTickHz))
	{
		return false;
	}

	for (const DATA_JSON_VALUE& value : receiptArray->Get_Array())
	{
		string document;
		string targetId;
		string field;
		string basis;

		if (!ReadString(value, "targetDocument", document) || !ReadString(value, "targetId", targetId) ||
			!ReadString(value, "targetField", field) || !ReadString(value, "basis", basis))
		{
			return false;
		}

		bases.emplace(document + "#" + targetId + "." + field, basis);
	}

	if (!ReloadValtanPatternAuthoring(
			CanonicalAdmission,
			encounterRoot,
			valtanPatternTree,
			legacyPatterns,
			valtanPatternStatus,
			status))
	{
		m_status = "Reload failed: " + status;
		return false;
	}

	if (const VALTAN_PATTERN_VIEW* highJump = Find_ValtanPattern(valtanPatternTree, valtanAxeVolley.patternId))
	{
		if (const VALTAN_STAGE_VIEW* airborne = Find_ValtanStage(*highJump, valtanAxeVolley.stageId))
		{
			const auto object = std::find_if(
				airborne->CombatObjectEffects.begin(),
				airborne->CombatObjectEffects.end(),
				[](const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& candidate)
				{
					return candidate.strCombatObjectArchetypeId == "combatobject.valtan.high-jump.target-axe";
				});

			if (airborne->CombatObjectEffects.end() != object)
			{
				valtanAxeVolley.countPerResolvedTarget = object->iSpawnValue;
				valtanAxeVolley.layoutKind =
					object->strVolleyLayout == "SINGLE" ? "TARGET_CENTER" : "RADIAL_AROUND_TARGET";
				valtanAxeVolley.radiusM = object->fVolleyRadiusM;
				valtanAxeVolley.startAngleDegrees = object->fVolleyStartAngleDegrees;
				valtanAxeVolley.angleStepDegrees = object->fVolleyAngleStepDegrees;
				valtanAxeVolley.allowOverlap = object->bVolleyAllowOverlap;
				valtanAxeVolley.maximumTotalObjects = object->iVolleyMaximumTotalObjects;
				valtanAxeVolley.spawnScheduleKind = "INTERVAL";
				valtanAxeVolley.spawnCount = object->iSpawnScheduleCount;
				valtanAxeVolley.spawnFirstOffsetMs = object->iFirstSpawnOffsetMs;
				valtanAxeVolley.spawnIntervalMs = object->iSpawnIntervalMs;
				valtanAxeVolley.arenaRandomKind = object->strArenaRandomKind;
				valtanAxeVolley.arenaAnchor = object->strArenaAnchor;
				valtanAxeVolley.arenaRandomCount = object->iArenaRandomCount;
				valtanAxeVolley.arenaRandomRadiusM = object->fArenaRandomRadiusM;
				valtanAxeVolley.arenaHeightToleranceM = object->fArenaHeightToleranceM;
			}
		}
	}

	string valtanSourceRevision;
	string valtanAuthoringRevision;
	VALTAN_SOURCE_JOIN_STATUS valtanSourceJoin;

	if (!m_valtanVerifiedReloadSourceRevision.empty())
	{
		// 실패 조건 1. 비동기 저장이 반환한 원본 리비전과 영수증이 유효한지 먼저 검사한다.
		// 실패 조건 2. 같은 원본의 재읽기 권한을 여전히 소유할 때만 저장본을 편집기로 되가져온다.
		if (!IsLowerSha256(m_valtanVerifiedReloadSourceRevision) ||
			VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED != m_valtanVerifiedReloadSourceJoin.state ||
			m_valtanVerifiedReloadSourceJoin.repositoryRevision != m_valtanVerifiedReloadSourceRevision ||
			m_valtanVerifiedReloadSourceJoin.joinedRevision != m_valtanVerifiedReloadSourceRevision ||
			!IsLowerSha256(m_valtanVerifiedReloadSourceJoin.gameplayRevision) ||
			!IsLowerSha256(m_valtanVerifiedReloadSourceJoin.presentationRevision) ||
			nullptr == m_valtanSaveJobReadAdmission || !m_valtanSaveJobReadAdmission->Is_Acquired())
		{
			m_status = "Reload failed: the asynchronous Save supplied an invalid or unlocked source receipt.";
			return false;
		}

		valtanSourceRevision = m_valtanVerifiedReloadSourceRevision;
		valtanSourceJoin = m_valtanVerifiedReloadSourceJoin;
	}
	else if (!QueryValtanSourceRevision(valtanSourceRevision, valtanAuthoringRevision, valtanSourceJoin, status))
	{
		m_status = "Reload failed: Valtan source revision admission failed: " + status;
		return false;
	}

	if (!valtanAuthoringRevision.empty() && !RestoreValtanSavedAuthoring(
												damageProfiles,
												bosses,
												valtanPatternTree,
												valtanAxeVolley,
												valtanSourceRevision,
												valtanAuthoringRevision,
												status))
	{
		m_status = "Reload failed: saved Valtan authoring revision was rejected: " + status;
		return false;
	}

	unordered_map<string, string> sourceBaselines;

	for (const char* relative :
		 {"Data/Valtan/Valtan.gameplay.json",
		  "Data/Valtan/Valtan.presentation.json",
		  "Data/Valtan/Valtan.combatobjects.json",
		  "Data/Actors/BossCatalog.json"})
	{
		const auto path = CProjectDataRoot::Get().parent_path() / relative;

		const string bytes = ReadTextFile(path);

		if (bytes.empty())
		{
			m_status = "Source Reload baseline is missing: " + string(relative);
			return false;
		}

		sourceBaselines.emplace(relative, bytes);
	}

	if (!CanonicalAdmission.Validate_StillCurrent(CanonicalDiagnostic))
	{
		m_status = "Reload failed before commit; the previous Balance/Workbench draft was preserved: " +
				   CanonicalDiagnostic.strStatus;
		return false;
	}

	m_players = std::move(players);
	m_skills = std::move(skills);
	m_damageProfiles = std::move(damageProfiles);
	m_bosses = std::move(bosses);
	m_patterns = std::move(patterns);
	m_encounterStates = std::move(states);
	m_encounterId = std::move(encounterId);
	m_encounterBossArchetypeId = std::move(bossArchetypeId);
	m_encounterAuthority = std::move(authority);
	m_encounterIntroPatternId = std::move(introPatternId);
	m_fixedTickHz = fixedTickHz;
	m_basisByField = std::move(bases);
	m_valtanPatternTree = std::move(valtanPatternTree);
	m_legacyPatterns = std::move(legacyPatterns);
	m_valtanPatternStatus = std::move(valtanPatternStatus);
	m_valtanAxeVolley = std::move(valtanAxeVolley);
	m_loadedDamageProfiles = m_damageProfiles;
	m_loadedBosses = m_bosses;
	m_loadedValtanPatternTree = m_valtanPatternTree;
	m_valtanSummonClones.clear();
	m_valtanSourceOwnerBaselines = std::move(sourceBaselines);
	m_loadedValtanAxeVolley = m_valtanAxeVolley;
	m_selectedPlayer = (std::min)(m_selectedPlayer, m_players.empty() ? 0u : m_players.size() - 1u);
	m_selectedBoss = (std::min)(m_selectedBoss, m_bosses.empty() ? 0u : m_bosses.size() - 1u);
	m_dirty = false;
	++m_valtanDraftGeneration;
	m_valtanDraftValidated =
		!valtanAuthoringRevision.empty() && VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED == valtanSourceJoin.state;
	m_valtanSourceRevision = std::move(valtanSourceRevision);
	m_valtanAuthoringRevision = std::move(valtanAuthoringRevision);
	m_valtanSourceJoin = std::move(valtanSourceJoin);
	m_eValtanViewAdmission =
		VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED == m_valtanSourceJoin.state && !m_valtanSourceRevision.empty()
			? VALTAN_VIEW_ADMISSION::ADMITTED
			: VALTAN_VIEW_ADMISSION::REJECTED;
	m_valtanCandidateRevision.clear();
	m_valtanCandidateApplyClass.clear();
	m_valtanCommittedRevisionPendingReopen.clear();
	m_valtanCommittedReopenDraftGeneration = 0u;

	if (!m_valtanAuthoringRevision.empty() &&
		!CValtanTuningCommandService::Get().Has_GameplaySourceActivationExpectation())
	{
		CValtanTuningCommandService::Get().Record_GameplaySourceActivationExpectation(
			{},
			{},
			"A saved Valtan authoring head was resumed in this process. Press Save once to publish its exact Product candidate and confirm the Server-active revision before Complete Play.");
	}

	if (VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED != m_valtanSourceJoin.state)
	{
		m_status = "Loaded Valtan transition data, but the Server Gameplay / Pattern "
				   "Presentation strict join is not validated. Save, Publish, and Hot "
				   "Reload remain blocked. " +
				   m_valtanSourceJoin.diagnostic;
	}
	else if (m_valtanAuthoringRevision.empty())
	{
		m_status = "Loaded repository Valtan joined source closure at " + m_valtanSourceRevision.substr(0u, 12u) +
				   ". Generated Encounter v4 is read-only.";
	}
	else
	{
		m_status = "Resumed immutable Valtan authoring revision " + m_valtanAuthoringRevision.substr(0u, 12u) +
				   " after strict pointer, manifest, hash, source, and empty-draft admission.";
	}

	m_initialized = true;

	return true;
}

// 0.0 값을 stage.hitOuterRadius에 대응시켜 기록한다.
void CBalanceTool::NormalizePatternStageForShape(PATTERN_STAGE_EDIT& stage)
{
	const bool none = "NONE" == stage.hitShape;
	const bool circle = "CIRCLE" == stage.hitShape;
	const bool ring = "RING" == stage.hitShape;
	const bool cone = "CONE" == stage.hitShape;
	const bool boxLike = "BOX" == stage.hitShape || "CROSS" == stage.hitShape || "SIX_DIRECTIONS" == stage.hitShape;

	// 판단 1. 형상을 바꾸면 이전 형상의 반지름·각도·길이가 초안에 남을 수 있다. 새 형상에서 읽는 치수만 유지하고
	// NONE에서는 타격 시각과 피해·부착 설정까지 지운다.
	if (!circle && !ring)
	{
		stage.hitOuterRadius = 0.0;
	}

	if (!ring)
	{
		stage.hitInnerRadius = 0.0;
	}

	if (!cone)
	{
		stage.hitAngleDegrees = 0.0;
	}

	if (!cone && !boxLike)
	{
		stage.hitLength = 0.0;
	}

	if (!boxLike)
	{
		stage.hitHalfWidth = 0.0;
	}

	if (none)
	{
		stage.hitCount = 0u;
		stage.hitIntervalMs = 0u;
		stage.hitDelayMs = 0u;
		stage.hitOffsetsMs.clear();
		stage.hasHitAnchor = false;
		stage.hitAnchorKind = "BOSS_CURRENT";
		stage.hitAnchorForwardOffsetM = 0.0;
		stage.hitAnchorRightOffsetM = 0.0;
		stage.hitAnchorYawOffsetDegrees = 0.0;
		stage.hasHitActivation = false;
		stage.hitActivationStartMs = 0u;
		stage.hitActivationLifetimeMs = 0u;
		stage.damageProfileId.clear();
		stage.playerResponse = "DAMAGE";
		stage.attachmentSlot = "NONE";
		stage.hasGripLocalOffset = false;
		stage.gripForwardM = 0.0;
		stage.gripUpM = 0.0;
		stage.gripRightM = 0.0;
	}

	NormalizePatternStagePush(stage);
}

// 0.0 값을 stage.pushRangeM에 대응시켜 기록한다.
void CBalanceTool::NormalizePatternStagePush(PATTERN_STAGE_EDIT& stage)
{
	// 판단 1. 피해 프로필이 없는 단계에는 밀침과 다운을 남기지 않는다. 밀침 거리가 있거나 다운이 켜진 단계는 해당 지속
	// 시간이 0이면 1 ms로 맞춰 켜진 반응에 시간이 생기게 한다.
	if (stage.damageProfileId.empty())
	{
		stage.pushRangeM = 0.0;
		stage.pushMs = 0u;
		stage.knockdown = false;
		stage.downMs = 0u;
		return;
	}

	if (0.0 == stage.pushRangeM)
	{
		stage.pushMs = 0u;
	}
	else if (0u == stage.pushMs)
	{
		stage.pushMs = 1u;
	}

	if (!stage.knockdown)
	{
		stage.downMs = 0u;
	}
	else if (0u == stage.downMs)
	{
		stage.downMs = 1u;
	}
}

// 호출 위치 · CBalanceTool::Begin_ValtanProductSave
// VALTAN_SAVE_JOB_STATE::IDLE 값이 m_valtanSaveJobState와 다른 경우 false를 반환한다. 0u 값을 인자 jobId에 기록한다.
bool CBalanceTool::Begin_ValtanSaveJob(
	const bool commitCanonical,
	const bool publishAfterSave,
	const VALTAN_COMPOSITION_OWNER_DRAFTS* const ownerDrafts,
	uint64_t& jobId,
	string& status,
	const bool sourceOnly)
{
	jobId = 0u;

	if (VALTAN_SAVE_JOB_STATE::IDLE != m_valtanSaveJobState)
	{
		status = "SAVE_BUSY: consume the existing Valtan Save receipt before starting another transaction.";
		return false;
	}

	if (Is_ServerRuntimeSetPublishRunning())
	{
		status =
			"PUBLISH_BUSY: canonical Save is blocked while the full DataOnly publisher is running or cannot be observed.";
		return false;
	}

	const bool retryingPendingCommit = !commitCanonical && !m_valtanCommittedRevisionPendingReopen.empty();

	// 판단 1. 발탄 편집 권한을 확인한 호출만 현재 문서를 변경할 수 있다. 거절된 호출은 편집 처리를 시작하지 않는다.
	if (!retryingPendingCommit && !Require_ValtanAuthoringAdmission("Valtan asynchronous Save", status))
	{
		return false;
	}

	if (commitCanonical && !m_valtanCommittedRevisionPendingReopen.empty())
	{
		status = "Save will not repeat an already committed source write; retry its exact publish receipt first.";
		return false;
	}

	if (!commitCanonical && !m_valtanCommittedRevisionPendingReopen.empty() &&
		m_valtanDraftGeneration != m_valtanCommittedReopenDraftGeneration)
	{
		status = "Retry preserved a newer in-memory draft and will not reopen an earlier committed revision.";
		return false;
	}

	const string expectedSourceRevision = !commitCanonical && !m_valtanCommittedRevisionPendingReopen.empty()
											  ? m_valtanCommittedRevisionPendingReopen
											  : m_valtanSourceRevision;

	if (!IsLowerSha256(expectedSourceRevision))
	{
		status = "Save requires one admitted lowercase SHA-256 source revision.";
		return false;
	}

	const uint64_t requestedId = m_valtanSaveJobNextId++;

	m_valtanSaveJobId = requestedId;
	m_valtanSaveJobExpectedSourceRevision = expectedSourceRevision;
	m_valtanSaveJobCommittedSourceRevision = commitCanonical ? string{} : expectedSourceRevision;
	m_valtanSaveJobCandidateRevision.clear();
	m_valtanSaveJobApplyClass.clear();
	m_valtanSaveJobCommitCanonicalRequested = commitCanonical;
	m_valtanSaveJobCanonicalCommitted = !commitCanonical && !m_valtanCommittedRevisionPendingReopen.empty();
	m_valtanSaveJobPublishAfterSave = publishAfterSave;
	m_valtanSaveJobSourceOnly = sourceOnly;
	m_valtanSaveJobDraftGeneration = m_valtanDraftGeneration;
	m_valtanSaveJobOutputPaths.clear();
	m_valtanSaveJobWarned = false;
	m_valtanSaveJobReadAdmission.reset();
	m_valtanVerifiedReloadSourceRevision.clear();
	m_valtanVerifiedReloadSourceJoin = {};

	const std::filesystem::path projectRoot = CProjectDataRoot::Get().parent_path();

	m_valtanSaveJobDirectory = projectRoot / L"Intermediate" / L"Logs" / L"ValtanAuthoringSave" /
							   (L"job-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(requestedId) +
								L"-" + std::to_wstring(GetTickCount64()));
	error_code directoryError;
	std::filesystem::create_directories(m_valtanSaveJobDirectory, directoryError);

	if (directoryError)
	{
		status = "Could not create the durable Valtan Save job directory: " + directoryError.message() + ".";
		Reset_ValtanSaveJob();
		return false;
	}

	m_valtanSaveJobResultPath = m_valtanSaveJobDirectory / L"save-result.json";

	if (!Launch_ValtanSaveCommand(commitCanonical, ownerDrafts, status))
	{
		Reset_ValtanSaveJob();
		return false;
	}

	m_valtanSaveJobState = VALTAN_SAVE_JOB_STATE::RUNNING;
	m_valtanSaveJobPhase = VALTAN_SAVE_JOB_PHASE::SAVE_COMMAND_RUNNING;
	m_valtanSaveJobStatus = "Valtan Save job " + std::to_string(requestedId) + " is running for exact source " +
							expectedSourceRevision.substr(0u, 12u) +
							". Durable log: " + m_valtanSaveJobCurrentOutputPath.string();
	jobId = requestedId;
	status = m_valtanSaveJobStatus;

	return true;
}

// 호출 위치 · CBalanceTool::Begin_ValtanSaveJob
// outputPath의 내용을 m_valtanSaveJobCurrentOutputPath로 이동해 보관한다. m_valtanSaveJobCurrentOutputPath 항목을 m_valtanSaveJobOutputPaths 끝에 추가해 수집한 순서를 보존한다.
bool CBalanceTool::Launch_ValtanSaveCommand(
	const bool commitCanonical, const VALTAN_COMPOSITION_OWNER_DRAFTS* const ownerDrafts, string& status)
{
	wstring arguments =
		L"-ExpectedSourceRevision " +
		wstring(m_valtanSaveJobExpectedSourceRevision.begin(), m_valtanSaveJobExpectedSourceRevision.end()) +
		L" -ResultPath \"" + m_valtanSaveJobResultPath.wstring() + L"\"";

	if (!m_valtanSaveJobPublishAfterSave)
	{
		arguments += L" -CommitOnly";
	}

	if (commitCanonical && m_valtanSaveJobSourceOnly)
	{
		const std::filesystem::path baselineRoot = m_valtanSaveJobDirectory / L"source-baselines";

		for (const auto& owner : m_valtanSourceOwnerBaselines)
		{
			const auto target = baselineRoot / std::filesystem::path(owner.first);
			error_code error;
			std::filesystem::create_directories(target.parent_path(), error);

			if (error || !DurableWrite(target, owner.second, status))
			{
				status = "Could not stage the source Reload baseline: " + status;
				return false;
			}
		}

		arguments += L" -SourceOnly -SourceBaselineRoot \"" + baselineRoot.wstring() + L"\"";
	}

	if (commitCanonical)
	{
		string patchText;

		// 판단 1. DurableWrite도 patchText를 사용하므로 먼저 BuildValtanDraftPatch의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!BuildValtanDraftPatch(patchText, status))
		{
			return false;
		}

		const std::filesystem::path patchPath = m_valtanSaveJobDirectory / L"draft-patch.json";

		if (!DurableWrite(patchPath, patchText, status))
		{
			return false;
		}

		arguments += L" -DraftPatchPath \"" + patchPath.wstring() + L"\"";
	}

	// 판단 2. ownerDrafts의 참조를 얻은 경우에만 멤버 patternSoundBaselineBytes에 접근한다.
	if (nullptr != ownerDrafts)
	{
		const bool hasSoundBaseline = !ownerDrafts->patternSoundBaselineBytes.empty();
		const bool hasSoundCandidate = !ownerDrafts->patternSoundCandidateBytes.empty();
		const bool hasCombatObjectSoundBaseline = !ownerDrafts->combatObjectSoundBaselineBytes.empty();
		const bool hasCombatObjectSoundCandidate = !ownerDrafts->combatObjectSoundCandidateBytes.empty();
		const bool hasShakeBaseline = !ownerDrafts->patternShakeBaselineBytes.empty();
		const bool hasShakeCandidate = !ownerDrafts->patternShakeCandidateBytes.empty();
		const bool hasEffectBaseline = !ownerDrafts->effectV2BaselineBytes.empty();
		const bool hasEffectCandidate = !ownerDrafts->effectV2CandidateBytes.empty();
		const bool hasEffectReadSet = !ownerDrafts->effectV2ReadSetBytes.empty();

		if (hasSoundBaseline != hasSoundCandidate || hasCombatObjectSoundBaseline != hasCombatObjectSoundCandidate ||
			hasShakeBaseline != hasShakeCandidate || hasEffectBaseline != hasEffectCandidate ||
			hasEffectBaseline != hasEffectReadSet)
		{
			status =
				"Composition owner payloads are incomplete; Sound/Shake require baseline and candidate, and Effect V2 also requires its matching resource read-set. Rebuild and restart the Client if this persists; the draft was preserved.";
			return false;
		}

		const auto StageOwnerPair = [&](const wchar_t* const stem,
										const string& baseline,
										const string& candidate,
										const wchar_t* const baselineArgument,
										const wchar_t* const candidateArgument) -> bool
		{
			if (baseline.empty())
			{
				return true;
			}

			const std::filesystem::path baselinePath = m_valtanSaveJobDirectory / (wstring(stem) + L"-baseline.json");
			const std::filesystem::path candidatePath = m_valtanSaveJobDirectory / (wstring(stem) + L"-candidate.json");

			if (!DurableWrite(baselinePath, baseline, status) || !DurableWrite(candidatePath, candidate, status))
			{
				return false;
			}

			arguments += L" ";
			arguments += baselineArgument;
			arguments += L" \"" + baselinePath.wstring() + L"\" ";
			arguments += candidateArgument;
			arguments += L" \"" + candidatePath.wstring() + L"\"";
			return true;
		};

		// 실패 조건 1. 패턴 사운드부터 각 저작 원본과 후보 파일을 한 쌍씩 준비한다.
		// 실패 조건 2. 앞의 쌍을 준비하지 못하면 뒤의 효과 문서를 별도로 게시할 수 없다.
		if (!StageOwnerPair(
				L"pattern-sound",
				ownerDrafts->patternSoundBaselineBytes,
				ownerDrafts->patternSoundCandidateBytes,
				L"-PatternSoundBaselinePath",
				L"-PatternSoundCandidatePath") ||
			!StageOwnerPair(
				L"combat-object-sound",
				ownerDrafts->combatObjectSoundBaselineBytes,
				ownerDrafts->combatObjectSoundCandidateBytes,
				L"-CombatObjectSoundBaselinePath",
				L"-CombatObjectSoundCandidatePath") ||
			!StageOwnerPair(
				L"pattern-shake",
				ownerDrafts->patternShakeBaselineBytes,
				ownerDrafts->patternShakeCandidateBytes,
				L"-PatternShakeBaselinePath",
				L"-PatternShakeCandidatePath") ||
			!StageOwnerPair(
				L"effect-v2",
				ownerDrafts->effectV2BaselineBytes,
				ownerDrafts->effectV2CandidateBytes,
				L"-EffectV2BaselinePath",
				L"-EffectV2CandidatePath"))
		{
			return false;
		}

		if (hasEffectReadSet)
		{
			const std::filesystem::path readSetPath = m_valtanSaveJobDirectory / L"effect-v2-read-set.json";

			if (!DurableWrite(readSetPath, ownerDrafts->effectV2ReadSetBytes, status))
			{
				return false;
			}

			arguments += L" -EffectV2ReadSetPath \"" + readSetPath.wstring() + L"\"";
		}
	}

	void* processHandle = nullptr;
	std::filesystem::path outputPath;

	if (!LaunchPipelineProcess(
			L"ValtanPipeline\\Run-ValtanAuthoringSaveJob.ps1",
			arguments.c_str(),
			processHandle,
			outputPath,
			status))
	{
		return false;
	}

	m_valtanSaveJobProcess = processHandle;
	m_valtanSaveJobCurrentOutputPath = std::move(outputPath);
	m_valtanSaveJobOutputPaths.push_back(m_valtanSaveJobCurrentOutputPath);
	m_valtanSaveJobStartTick = GetTickCount64();

	return true;
}

// outputPath의 내용을 m_valtanSaveJobCurrentOutputPath로 이동해 보관한다. m_valtanSaveJobCurrentOutputPath 항목을 m_valtanSaveJobOutputPaths 끝에 추가해 수집한 순서를 보존한다.
bool CBalanceTool::TryLaunch_ValtanSaveReloadManifest(string& status)
{
	m_valtanSaveJobReadAdmission = std::make_unique<CValtanCanonicalProductReadAdmission>();
	VALTAN_CANONICAL_READ_DIAGNOSTIC diagnostic;

	// 판단 1. m_valtanSaveJobProcess 갱신은 Acquire 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_valtanSaveJobReadAdmission->Acquire(diagnostic))
	{
		m_valtanSaveJobReadAdmission.reset();

		if (diagnostic.Is_AutomaticRetryable())
		{
			status = "Waiting for the exact committed Product read admission: " + diagnostic.strStatus;
			return true;
		}

		status = "COMMIT_SUCCEEDED_REOPEN_FAILED: canonical read admission was rejected: " + diagnostic.strStatus;
		return false;
	}

	void* processHandle = nullptr;
	std::filesystem::path outputPath;

	if (!LaunchPipelineProcess(
			L"ValtanPipeline\\Publish-ValtanTuningRuntimeSet.ps1",
			L"-Mode SourceManifest",
			processHandle,
			outputPath,
			status))
	{
		m_valtanSaveJobReadAdmission.reset();
		return false;
	}

	m_valtanSaveJobProcess = processHandle;
	m_valtanSaveJobCurrentOutputPath = std::move(outputPath);
	m_valtanSaveJobOutputPaths.push_back(m_valtanSaveJobCurrentOutputPath);
	m_valtanSaveJobStartTick = GetTickCount64();
	m_valtanSaveJobWarned = false;
	m_valtanSaveJobPhase = VALTAN_SAVE_JOB_PHASE::RELOAD_MANIFEST_RUNNING;
	status = "Verifying the committed source under one shared canonical read admission.";

	return true;
}

// 호출 위치 · CBalanceTool::Update_ValtanSaveJob
// VALTAN_SAVE_JOB_PHASE::NONE 값을 m_valtanSaveJobPhase에 기록한다.
void CBalanceTool::Fail_ValtanSaveJob(string status, const bool observationLost)
{
	m_valtanSaveJobReadAdmission.reset();
	m_valtanSaveJobProcess = nullptr;
	m_valtanSaveJobPhase = VALTAN_SAVE_JOB_PHASE::NONE;
	m_valtanSaveJobState = observationLost ? VALTAN_SAVE_JOB_STATE::OBSERVATION_LOST : VALTAN_SAVE_JOB_STATE::FAILED;

	if (!m_valtanSaveJobCurrentOutputPath.empty())
	{
		status += " Durable log: " + m_valtanSaveJobCurrentOutputPath.string();
	}

	m_valtanSaveJobStatus = std::move(status);
}

// m_valtanSaveJobDirectory, m_valtanSaveJobResultPath, m_valtanSaveJobCurrentOutputPath를 비우고 m_valtanSaveJobSourceOnly 값을 false로 되돌린다.
void CBalanceTool::Reset_ValtanSaveJob()
{
	if (nullptr != m_valtanSaveJobProcess)
	{
		CloseHandle(static_cast<HANDLE>(m_valtanSaveJobProcess));
		m_valtanSaveJobProcess = nullptr;
	}

	m_valtanSaveJobReadAdmission.reset();
	m_valtanSaveJobDirectory.clear();
	m_valtanSaveJobResultPath.clear();
	m_valtanSaveJobCurrentOutputPath.clear();
	m_valtanSaveJobOutputPaths.clear();
	m_valtanSaveJobId = 0u;
	m_valtanSaveJobDraftGeneration = 0u;
	m_valtanSaveJobStartTick = 0u;
	m_valtanSaveJobWarned = false;
	m_valtanSaveJobCommitCanonicalRequested = false;
	m_valtanSaveJobCanonicalCommitted = false;
	m_valtanSaveJobPublishAfterSave = true;
	m_valtanSaveJobSourceOnly = false;
	m_valtanSaveJobExpectedSourceRevision.clear();
	m_valtanSaveJobCommittedSourceRevision.clear();
	m_valtanSaveJobCandidateRevision.clear();
	m_valtanSaveJobApplyClass.clear();
	m_valtanSaveJobStatus.clear();
	m_valtanSaveJobState = VALTAN_SAVE_JOB_STATE::IDLE;
	m_valtanSaveJobPhase = VALTAN_SAVE_JOB_PHASE::NONE;
	m_valtanVerifiedReloadSourceRevision.clear();
	m_valtanVerifiedReloadSourceJoin = {};
}

// 저장된 후보 리비전 해시와 적용 분류를 확인해 발탄 서버의 전환 기대값을 기록한다.
bool CBalanceTool::Complete_ValtanCandidateActivation(string& status)
{
	// 판단 1. 즉시 재로드·전투 초기화·재시작 조건에 맞춰 상태를 알린다.
	if (!IsLowerSha256(m_valtanCandidateRevision) ||
		(m_valtanCandidateApplyClass != "HOT_RELOAD" && m_valtanCandidateApplyClass != "ENCOUNTER_RESET" &&
		 m_valtanCandidateApplyClass != "SERVER_RESTART"))
	{
		status = "Candidate activation requires one exact candidate receipt and apply class.";
		return false;
	}

	const string revisionLabel = m_valtanCandidateRevision.substr(0u, 12u);
	CValtanTuningCommandService& tuningService = CValtanTuningCommandService::Get();

	string expectationStatus;
	tuningService.Record_GameplaySourceActivationExpectation(
		m_valtanCandidateRevision,
		m_valtanCandidateApplyClass,
		expectationStatus);

	if ("HOT_RELOAD" != m_valtanCandidateApplyClass)
	{
		status = "Saved Product revision " + revisionLabel + ". This change requires " + m_valtanCandidateApplyClass +
				 "; the currently running encounter was left unchanged.";
		return true;
	}

	const CNetworkManager::GAMEPLAY_REVISION_CLIENT_STATE& revisionState =
		CNetworkManager::Get().Get_GameplayRevisionState();

	if (!CNetworkManager::Get().Is_Connected() || !revisionState.ServerActiveRevision.Is_Valid())
	{
		status =
			"Saved Product revision " + revisionLabel +
			". No admitted Debug Server revision is connected, so it will be active after Server restart/re-entry.";
		return true;
	}

	if (tuningService.Has_PendingCommand())
	{
		string queueStatus;

		if (!tuningService.Queue_GameplaySourceCandidateAfterPending(
				m_valtanCandidateRevision,
				m_valtanCandidateApplyClass,
				queueStatus))
		{
			status =
				"Saved Product revision " + revisionLabel +
				". The previous live-update transaction is still pending and the latest candidate could not be queued: " +
				queueStatus;
			return true;
		}

		status = "Saved Product revision " + revisionLabel + ". " + queueStatus;
		return true;
	}

	string applyStatus;

	if (!Apply_ValtanRevision(applyStatus))
	{
		tuningService.Record_GameplaySourceActivationExpectation(
			m_valtanCandidateRevision,
			m_valtanCandidateApplyClass,
			applyStatus);
		status = "Saved Product revision " + revisionLabel +
				 ". Live apply was not submitted and the active runtime was preserved: " + applyStatus;
		return true;
	}

	status =
		"Saved Product revision " + revisionLabel +
		" and submitted the Server/Client tick-boundary live update. Runtime becomes active only after the coordinator reports COMMITTED.";

	return true;
}

bool CBalanceTool::ReloadValtanPatternAuthoring(
	const CValtanCanonicalProductReadAdmission& canonicalAdmission,
	const DATA_JSON_VALUE& encounterRoot,
	VALTAN_PATTERN_TREE_VIEW& patternTree,
	vector<LEGACY_PATTERN_SUMMARY>& legacyPatterns,
	string& patternStatus,
	string& status)
{
	VALTAN_PATTERN_TREE_VIEW stagedTree;
	string treeStatus;

	// This owner consumes the source inventory. The source loader replaces the
	// complete view, so a Product load here adds no data and delays every Save.
	// Strict Product admission remains with the Boss/Effect playback owners.
	// 판단 1. managedPatternIds.reserve도 stagedTree를 사용하므로 먼저 Load_Authoring_WhileAdmitted의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!CValtanPatternTree::Load_Authoring_WhileAdmitted(canonicalAdmission, stagedTree, treeStatus))
	{
		status = "Valtan source inventory failed: " + treeStatus;
		return false;
	}

	unordered_set<string> managedPatternIds;
	managedPatternIds.reserve(stagedTree.Get_PatternCount());

	for (const auto* group : {&stagedTree.Gimmicks, &stagedTree.Rotation})
	{
		for (const VALTAN_PATTERN_VIEW& pattern : *group)
		{
			if (pattern.bAuthoringMasterManaged)
			{
				managedPatternIds.insert(pattern.strPatternId);
			}
		}
	}

	vector<LEGACY_PATTERN_SUMMARY> stagedLegacy;
	const DATA_JSON_VALUE* productPatterns = Field(encounterRoot, "patterns", DATA_JSON_TYPE::ARRAY);

	// 판단 2. productPatterns의 멤버 Get_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == productPatterns)
	{
		status = "Generated Valtan Encounter has no Product pattern array.";
		return false;
	}

	// 판단 3. stagedLegacy에 넣을 값은 productPatterns->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& value : productPatterns->Get_Array())
	{
		LEGACY_PATTERN_SUMMARY row{};

		// 판단 3-1. ReadString도 value를 사용하므로 먼저 ReadString의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!ReadString(value, "patternId", row.patternId))
		{
			status = "Generated Valtan Encounter contains a pattern without a stable ID.";
			return false;
		}

		if (managedPatternIds.contains(row.patternId))
		{
			continue;
		}

		if (!ReadString(value, "displayName", row.displayName) || !ReadString(value, "actionId", row.actionId) ||
			!ReadString(value, "selectionMode", row.selectionMode) ||
			!ReadString(value, "phaseRequirement", row.phaseRequirement) ||
			!ReadU32(value, "selectionWeight", row.selectionWeight))
		{
			status = "Generated legacy pattern summary is malformed: " + row.patternId;
			return false;
		}

		const DATA_JSON_VALUE* stages = Field(value, "stages", DATA_JSON_TYPE::ARRAY);

		// 판단 3-2. stages의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == stages || stages->Get_Array().empty() ||
			stages->Get_Array().size() > static_cast<size_t>((numeric_limits<uint32_t>::max)()))
		{
			status = "Generated legacy pattern has no valid stages: " + row.patternId;
			return false;
		}

		row.stageCount = static_cast<uint32_t>(stages->Get_Array().size());
		stagedLegacy.push_back(std::move(row));
	}

	patternTree = std::move(stagedTree);
	legacyPatterns = std::move(stagedLegacy);
	patternStatus = treeStatus + " | managed=" + std::to_string(Count_ManagedValtanPatterns(patternTree)) +
					", legacy read-only=" + std::to_string(legacyPatterns.size()) + ".";

	return true;
}

bool CBalanceTool::RestoreValtanSavedAuthoring(
	vector<DAMAGE_EDIT>& damageProfiles,
	vector<BOSS_EDIT>& bosses,
	VALTAN_PATTERN_TREE_VIEW& patternTree,
	VALTAN_AXE_VOLLEY_EDIT& axeVolley,
	const string& sourceRevision,
	const string& authoringRevision,
	string& status) const
{
	status.clear();

	if (!IsLowerSha256(sourceRevision) || !IsLowerSha256(authoringRevision) || sourceRevision != authoringRevision)
	{
		status = "Saved Valtan authoring source identity is not one exact lowercase SHA-256.";
		return false;
	}

	error_code pathError;
	const std::filesystem::path repositoryRoot =
		std::filesystem::weakly_canonical(CProjectDataRoot::Get().parent_path(), pathError);

	if (pathError || repositoryRoot.empty())
	{
		status = "Could not resolve the fixed repository root for saved Valtan authoring.";
		return false;
	}

	const std::filesystem::path authoringRelative = L"Intermediate/ValtanTuningAuthoring";
	std::filesystem::path authoringRoot;
	std::filesystem::path pointerPath;

	// 판단 1. ReadAbsoluteJsonObject도 pointerPath를 사용하므로 먼저 ResolveFixedValtanAuthoringPath의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (!Resolve_FixedValtanAuthoringPath(repositoryRoot, authoringRelative, authoringRoot, status) ||
		!Resolve_FixedValtanAuthoringPath(
			repositoryRoot,
			authoringRelative / L"current-authoring.json",
			pointerPath,
			status) ||
		!std::filesystem::is_directory(authoringRoot) || !std::filesystem::is_regular_file(pointerPath))
	{
		if (status.empty())
		{
			status = "Saved Valtan authoring pointer is missing or is not a regular file.";
		}

		return false;
	}

	DATA_JSON_VALUE pointer;

	if (!Read_AbsoluteJsonObject(pointerPath, pointer, status) ||
		!IsExactObject(pointer, {"schema", "formatVersion", "revisionId", "manifest", "activeRuntimeChanged"}))
	{
		if (status.empty())
		{
			status = "Saved Valtan authoring pointer fields are not exact.";
		}

		return false;
	}

	string pointerSchema;
	string pointerRevision;
	string pointerManifest;
	uint32_t pointerVersion = 0u;
	bool activeRuntimeChanged = true;

	// 실패 조건 1. 저장 포인터 문서의 스키마·리비전·경로가 요청한 복원 대상과 일치해야 한다.
	// 실패 조건 2. 활성 런타임이 도중에 교체됐다면 이전 리비전의 포인터로 복구하지 않는다.
	if (!ReadString(pointer, "schema", pointerSchema) || pointerSchema != "lostark.valtan-tuning-authoring-pointer" ||
		!ReadU32(pointer, "formatVersion", pointerVersion) || 1u != pointerVersion ||
		!ReadString(pointer, "revisionId", pointerRevision) || pointerRevision != authoringRevision ||
		!ReadString(pointer, "manifest", pointerManifest) ||
		pointerManifest != "revisions/" + authoringRevision + "/authoring-manifest.json" ||
		!Read_Boolean(pointer, "activeRuntimeChanged", activeRuntimeChanged) || activeRuntimeChanged)
	{
		status = "Saved Valtan authoring pointer identity does not match the admitted revision.";
		return false;
	}

	const string admittedPointerBytes = ReadTextFile(pointerPath);

	if (admittedPointerBytes.empty())
	{
		status = "Saved Valtan authoring pointer could not be captured for commit guarding.";
		return false;
	}

	const string emptyPatch = "{\n  \"schema\": \"lostark.valtan-tuning-draft-patch\",\n"
							  "  \"formatVersion\": 1,\n  \"sourceRevision\": " +
							  Quote(authoringRevision) + ",\n  \"operations\": []\n}\n";
	const std::filesystem::path temporaryDirectory = std::filesystem::temp_directory_path(pathError);

	if (pathError)
	{
		status = "Could not resolve a temporary saved-authoring validation directory: " + pathError.message() + ".";
		return false;
	}

	const std::filesystem::path patchPath =
		temporaryDirectory / (L"LostArk.ValtanResume." + std::to_wstring(GetCurrentProcessId()) + L"." +
							  std::to_wstring(GetTickCount64()) + L".json");

	if (!DurableWrite(patchPath, emptyPatch, status))
	{
		return false;
	}

	const wstring arguments = L"-Mode ValidateDraft -DraftPatchPath \"" + patchPath.wstring() + L"\"";
	string captured;
	string processStatus;
	const bool processSucceeded =
		RunPipeline(L"ValtanPipeline\\Publish-ValtanTuningRuntimeSet.ps1", arguments.c_str(), processStatus, &captured);

	std::filesystem::remove(patchPath, pathError);
	VALTAN_PIPELINE_RESULT validationResult;
	string parseStatus;

	if (!Parse_ValtanPipelineResult(captured, validationResult, parseStatus) || !processSucceeded ||
		!validationResult.ok || validationResult.command != "VALIDATE_DRAFT" ||
		!validationResult.hasAuthoringRevisionField || validationResult.sourceRevision != authoringRevision ||
		validationResult.authoringRevision != authoringRevision || !validationResult.candidateRevision.empty())
	{
		const string rawFailure = SummarizePipelineOutput(captured);
		status = !validationResult.diagnostic.empty()
					 ? validationResult.diagnostic
					 : (!processSucceeded && !rawFailure.empty()
							? "Valtan pipeline failed before structured JSON: " + rawFailure
							: (!parseStatus.empty()
								   ? parseStatus
								   : "Saved Valtan authoring empty-draft validation failed: " + processStatus));
		return false;
	}

	const std::filesystem::path revisionRelative =
		authoringRelative / L"revisions" / std::filesystem::path(authoringRevision);
	std::filesystem::path revisionRoot;
	std::filesystem::path gameplayPath;
	std::filesystem::path presentationPath;
	std::filesystem::path bossPath;
	std::filesystem::path damagePath;

	// 실패 조건 1. 리비전 산출물은 정해진 원본 루트 안의 경로로 해석할 수 있어야 한다.
	// 실패 조건 2. 경로가 맞아도 필요한 파일 중 하나가 실제 일반 파일이 아니면 불완전한 저장본이다.
	if (!Resolve_FixedValtanAuthoringPath(repositoryRoot, revisionRelative, revisionRoot, status) ||
		!Resolve_FixedValtanAuthoringPath(
			repositoryRoot,
			revisionRelative / L"Data/Valtan/Valtan.gameplay.json",
			gameplayPath,
			status) ||
		!Resolve_FixedValtanAuthoringPath(
			repositoryRoot,
			revisionRelative / L"Data/Valtan/Valtan.presentation.json",
			presentationPath,
			status) ||
		!Resolve_FixedValtanAuthoringPath(
			repositoryRoot,
			revisionRelative / L"Data/Balance/BossProfiles.json",
			bossPath,
			status) ||
		!Resolve_FixedValtanAuthoringPath(
			repositoryRoot,
			revisionRelative / L"Data/Balance/DamageProfiles.json",
			damagePath,
			status) ||
		!std::filesystem::is_directory(revisionRoot) || !std::filesystem::is_regular_file(gameplayPath) ||
		!std::filesystem::is_regular_file(presentationPath) || !std::filesystem::is_regular_file(bossPath) ||
		!std::filesystem::is_regular_file(damagePath))
	{
		if (status.empty())
		{
			status = "Saved Valtan authoring revision artifacts are missing or not regular files.";
		}

		return false;
	}

	VALTAN_PATTERN_TREE_VIEW savedPatternTree;
	string splitTreeStatus;

	if (!CValtanPatternTree::Load_FromAuthoringPaths(
			gameplayPath,
			presentationPath,
			savedPatternTree,
			splitTreeStatus,
			VALTAN_PATTERN_TREE_LOAD_POLICY::RESTORE_AUTHORING_SNAPSHOT))
	{
		status = "Saved Valtan split gameplay/presentation join failed: " + splitTreeStatus;
		return false;
	}

	/* Balance Tool edits only gameplay fields, but the immutable presentation
	   artifact is part of admission.  Stage the fully joined saved tree so its
	   read-only presentation references survive restart exactly as saved. */
	patternTree = std::move(savedPatternTree);

	DATA_JSON_VALUE gameplayRoot;
	DATA_JSON_VALUE savedBossRoot;
	DATA_JSON_VALUE savedDamageRoot;

	if (!Read_AbsoluteJsonObject(gameplayPath, gameplayRoot, status) ||
		!Read_AbsoluteJsonObject(bossPath, savedBossRoot, status) ||
		!Read_AbsoluteJsonObject(damagePath, savedDamageRoot, status))
	{
		return false;
	}

	const auto readBoundedU32 = [&status](
									const DATA_JSON_VALUE& object,
									const char* field,
									const uint32_t minimum,
									const uint32_t maximum,
									uint32_t& output)
	{
		if (!ReadU32(object, field, output) || output < minimum || output > maximum)
		{
			status = string("Saved Valtan authoring integer is out of bounds: ") + field + ".";
			return false;
		}

		return true;
	};
	const auto readBoundedDouble = [&status](
									   const DATA_JSON_VALUE& object,
									   const char* field,
									   const double minimum,
									   const double maximum,
									   double& output)
	{
		if (!Read_Double(object, field, output) || output < minimum || output > maximum)
		{
			status = string("Saved Valtan authoring number is out of bounds: ") + field + ".";
			return false;
		}

		return true;
	};

	if (!IsExactObject(savedBossRoot, {"schema", "formatVersion", "bosses"}) ||
		!Has_SchemaVersion(savedBossRoot, "lostark.boss-profiles", 4u))
	{
		status = "Saved Valtan BossProfiles root is not the admitted v4 contract.";
		return false;
	}

	const DATA_JSON_VALUE* savedBosses = Field(savedBossRoot, "bosses", DATA_JSON_TYPE::ARRAY);

	// 판단 2. savedBosses의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == savedBosses || savedBosses->Get_Array().size() != bosses.size())
	{
		status = "Saved Valtan BossProfiles stable-ID set does not match the loaded baseline.";
		return false;
	}

	unordered_set<string> savedBossIds;

	for (const DATA_JSON_VALUE& value : savedBosses->Get_Array())
	{
		string bossId;

		// 판단 3. savedBossIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!ReadString(value, "archetypeId", bossId) || !savedBossIds.insert(bossId).second)
		{
			status = "Saved Valtan BossProfiles contains a missing or duplicate stable ID.";
			return false;
		}

		const auto target = std::find_if(
			bosses.begin(),
			bosses.end(),
			[&](const BOSS_EDIT& row)
			{
				return row.archetypeId == bossId;
			});

		// 판단 4. bosses의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (bosses.end() == target)
		{
			status = "Saved Valtan BossProfiles contains an unknown stable ID: " + bossId;
			return false;
		}

		if (bossId != "BOSS_VALTAN")
		{
			continue;
		}

		string encounterId;
		string phaseKind;
		const DATA_JSON_VALUE* phasePolicy = Field(value, "phasePolicy", DATA_JSON_TYPE::OBJECT);

		// 실패 조건 1. 저장된 전투가 발탄의 encounter인지 먼저 확인한다.
		// 실패 조건 2. HP·이동 속도 등 보스 기본 수치가 허용 범위여야 실행 가능한 프로필로 복원한다.
		if (!ReadString(value, "encounterId", encounterId) || encounterId != "ENCOUNTER_VALTAN" ||
			nullptr == phasePolicy || !IsExactObject(*phasePolicy, {"kind"}) ||
			!ReadString(*phasePolicy, "kind", phaseKind) || phaseKind != "AUTHORED_PATTERN_EVENT" ||
			// 저장 스냅샷도 Server와 동일한 안전 정수 범위로 복원해 63억 HP를 보존한다.
			!Read_BossHp(value, "maximumHp", target->maximumHp) ||
			!readBoundedU32(value, "maximumHealthBars", 1u, 1000u, target->maximumHealthBars) ||
			!readBoundedU32(value, "attackPower", 0u, 0x7fffffffu, target->attackPower) ||
			!readBoundedDouble(value, "collisionRadius", 0.01, 1000.0, target->collisionRadius) ||
			!readBoundedDouble(value, "engageDistance", 0.0, 10000.0, target->engageDistance) ||
			!readBoundedDouble(value, "moveSpeed", 0.0, 1000.0, target->moveSpeed))
		{
			if (status.empty())
			{
				status = "Saved BOSS_VALTAN base fields are malformed.";
			}

			return false;
		}
	}

	if (!IsExactObject(savedDamageRoot, {"schema", "formatVersion", "profiles"}) ||
		!Has_SchemaVersion(savedDamageRoot, "lostark.damage-profiles", 2u))
	{
		status = "Saved Valtan DamageProfiles root is not the admitted v2 contract.";
		return false;
	}

	const DATA_JSON_VALUE* savedDamageProfiles = Field(savedDamageRoot, "profiles", DATA_JSON_TYPE::ARRAY);

	if (nullptr == savedDamageProfiles || savedDamageProfiles->Get_Array().size() != damageProfiles.size())
	{
		status = "Saved Valtan DamageProfiles stable-ID set does not match the loaded baseline.";
		return false;
	}

	unordered_set<string> savedDamageIds;

	for (const DATA_JSON_VALUE& value : savedDamageProfiles->Get_Array())
	{
		string damageId;
		uint32_t rate = 0u;

		if (!IsExactObject(value, {"damageProfileId", "damageRatePercent"}) ||
			!ReadString(value, "damageProfileId", damageId) || !savedDamageIds.insert(damageId).second ||
			!readBoundedU32(value, "damageRatePercent", 0u, 0x7fffffffu, rate))
		{
			if (status.empty())
			{
				status = "Saved Valtan DamageProfiles contains an invalid or duplicate row.";
			}

			return false;
		}

		const auto target = std::find_if(
			damageProfiles.begin(),
			damageProfiles.end(),
			[&](const DAMAGE_EDIT& row)
			{
				return row.damageProfileId == damageId;
			});

		if (damageProfiles.end() == target)
		{
			status = "Saved Valtan DamageProfiles contains an unknown stable ID: " + damageId;
			return false;
		}

		target->damageRatePercent = rate;
	}

	if (!IsExactObject(
			gameplayRoot,
			{"schema",
			 "formatVersion",
			 "bossArchetypeId",
			 "encounterId",
			 "scope",
			 "previewPaths",
			 "retiredPatternIds",
			 "decisionModel",
			 "counterReactionLayers",
			 "patterns"}) ||
		!Has_SchemaVersion(gameplayRoot, "lostark.valtan-gameplay-authoring", 1u))
	{
		status = "Saved Valtan gameplay root is not the admitted split authoring contract.";
		return false;
	}

	string gameplayBossId;
	string gameplayEncounterId;

	if (!ReadString(gameplayRoot, "bossArchetypeId", gameplayBossId) || gameplayBossId != "BOSS_VALTAN" ||
		!ReadString(gameplayRoot, "encounterId", gameplayEncounterId) || gameplayEncounterId != "ENCOUNTER_VALTAN")
	{
		status = "Saved Valtan gameplay authoring identity is invalid.";
		return false;
	}

	const DATA_JSON_VALUE* decisionModel = Field(gameplayRoot, "decisionModel", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE* patternArray = Field(gameplayRoot, "patterns", DATA_JSON_TYPE::ARRAY);

	if (nullptr == decisionModel || nullptr == patternArray ||
		patternArray->Get_Array().size() != Count_ManagedValtanPatterns(patternTree))
	{
		status = "Saved Valtan gameplay arrays do not match the strict joined tree.";
		return false;
	}

	/* CValtanPatternTree already parsed and validated the saved decisionModel
	   into typed sets/windows/mechanics before committing patternTree.  Do not
	   flatten it back through one per-pattern weight here: that would reject or
	   destroy intentionally different values in two health windows. */

	unordered_set<string> savedPatternIds;
	const DATA_JSON_VALUE* savedAxeEvent = nullptr;
	uint32_t savedAxeStageDurationMs = 0u;

	for (const DATA_JSON_VALUE& value : patternArray->Get_Array())
	{
		string patternId;
		const DATA_JSON_VALUE* eligibility = Field(value, "eligibility", DATA_JSON_TYPE::OBJECT);
		const DATA_JSON_VALUE* stages = Field(value, "stages", DATA_JSON_TYPE::ARRAY);

		if (!ReadString(value, "patternId", patternId) || !savedPatternIds.insert(patternId).second ||
			nullptr == eligibility || nullptr == stages)
		{
			status = "Saved Valtan pattern identity is missing or duplicate.";
			return false;
		}

		VALTAN_PATTERN_VIEW* targetPattern = Find_ValtanPattern(patternTree, patternId);

		if (nullptr == targetPattern || !targetPattern->bAuthoringMasterManaged ||
			stages->Get_Array().size() != targetPattern->Stages.size())
		{
			status = "Saved Valtan pattern is unknown or changed its stable stage set: " + patternId;
			return false;
		}

		const DATA_JSON_VALUE* repeatPolicy = Field(*eligibility, "repeatPolicy", DATA_JSON_TYPE::OBJECT);
		string repeatKind;
		uint32_t repeatLimit = 0u;
		double minimumRange = 0.0;
		double maximumRange = 0.0;

		if (nullptr == repeatPolicy || !IsExactObject(*repeatPolicy, {"kind", "limit"}) ||
			!ReadString(*repeatPolicy, "kind", repeatKind) || repeatKind != "SOFT_AVOID_UNLESS_ONLY_ELIGIBLE" ||
			!readBoundedU32(*repeatPolicy, "limit", 0u, 64u, repeatLimit) ||
			!readBoundedDouble(*eligibility, "minimumRangeM", 0.0, 1000.0, minimumRange) ||
			!readBoundedDouble(*eligibility, "maximumRangeM", 0.0, 1000.0, maximumRange) || minimumRange > maximumRange)
		{
			if (status.empty())
			{
				status = "Saved Valtan pattern repeat/range contract is invalid: " + patternId;
			}

			return false;
		}

		targetPattern->iMaximumConsecutiveUses = repeatLimit;
		targetPattern->fMinimumRange = static_cast<float>(minimumRange);
		targetPattern->fMaximumRange = static_cast<float>(maximumRange);

		unordered_set<string> savedStageIds;

		for (const DATA_JSON_VALUE& stageValue : stages->Get_Array())
		{
			string stageId;
			uint32_t durationMs = 0u;
			const DATA_JSON_VALUE* hit = Field(stageValue, "hit", DATA_JSON_TYPE::OBJECT);

			if (!ReadString(stageValue, "stageId", stageId) || !savedStageIds.insert(stageId).second ||
				nullptr == hit || !readBoundedU32(stageValue, "durationMs", 1u, 600000u, durationMs))
			{
				if (status.empty())
				{
					status = "Saved Valtan stage identity/duration is invalid: " + patternId;
				}

				return false;
			}

			VALTAN_STAGE_VIEW* targetStage = Find_ValtanStage(*targetPattern, stageId);

			// 판단 5. targetStage의 멤버 iDurationMs에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (nullptr == targetStage)
			{
				status = "Saved Valtan stage has an unknown stable ID: " + patternId + "/" + stageId;
				return false;
			}

			if (targetStage->iDurationMs != durationMs)
			{
				status =
					"Saved Valtan stage clock does not match its validated joined tree: " + patternId + "/" + stageId;
				return false;
			}

			const DATA_JSON_VALUE* shape = Field(*hit, "shape", DATA_JSON_TYPE::OBJECT);
			string shapeKind;

			if (nullptr == shape || !ReadString(*shape, "kind", shapeKind))
			{
				status = "Saved Valtan stage is missing its typed hit-shape identity: " + patternId + "/" + stageId;
				return false;
			}

			/* Load_FromAuthoringPaths already parsed and validated the complete
			   joined hit authority.  The legacy overlay below exists for the older
			   pulse-only editable fields; it must not erase newer anchor, active
			   window, or capture ownership while resuming a saved revision. */
			const bool_t bJoinedTreeOwnsExtendedHit =
				nullptr != hit->Find("anchor") || nullptr != hit->Find("activation") ||
				nullptr != hit->Find("playerResponse") || nullptr != hit->Find("attachmentSlot") ||
				nullptr != hit->Find("gripLocalOffset") || nullptr != hit->Find("contacts");

			if (!bJoinedTreeOwnsExtendedHit)
			{
				targetStage->fHitOuterRadius = 0.f;
				targetStage->fHitInnerRadius = 0.f;
				targetStage->fHitAngleDegrees = 0.f;
				targetStage->fHitLength = 0.f;
				targetStage->fHitHalfWidth = 0.f;
				targetStage->iHitCount = 0u;
				targetStage->iHitIntervalMs = 0u;
				targetStage->iHitDelayMs = 0u;
				targetStage->HitOffsetsMs.clear();
				targetStage->strServerDamageProfileId.clear();
				targetStage->fPushRangeM = 0.f;
				targetStage->iPushMs = 0u;
				targetStage->bKnockdown = false;
				targetStage->iDownMs = 0u;
			}

			const auto readShapeNumber = [&](const char* field, const double maximum, float& output)
			{
				double value = 0.0;

				if (!readBoundedDouble(*shape, field, 0.0, maximum, value))
				{
					return false;
				}

				output = static_cast<float>(value);
				return true;
			};

			if (bJoinedTreeOwnsExtendedHit)
			{
				if (targetStage->strHitShape != shapeKind)
				{
					status =
						"Saved Valtan hit shape does not match its validated joined tree: " + patternId + "/" + stageId;
					return false;
				}
			}
			else if (shapeKind == "NONE")
			{
				if (!IsExactObject(*hit, {"shape"}) || !IsExactObject(*shape, {"kind"}))
				{
					status = "Saved Valtan NONE hit contains hidden fields: " + patternId + "/" + stageId;
					return false;
				}
			}
			else
			{
				if (!IsExactObject(
						*hit,
						{"shape", "schedule", "serverDamageProfileId", "pushRangeM", "pushMs", "knockdown", "downMs"}))
				{
					status = "Saved Valtan hit fields are not exact: " + patternId + "/" + stageId;
					return false;
				}

				bool validShape = false;

				if (shapeKind == "CIRCLE")
				{
					validShape = IsExactObject(*shape, {"kind", "outerRadiusM"}) &&
								 readShapeNumber("outerRadiusM", 1000.0, targetStage->fHitOuterRadius);
				}
				else if (shapeKind == "RING")
				{
					validShape = IsExactObject(*shape, {"kind", "innerRadiusM", "outerRadiusM"}) &&
								 readShapeNumber("innerRadiusM", 1000.0, targetStage->fHitInnerRadius) &&
								 readShapeNumber("outerRadiusM", 1000.0, targetStage->fHitOuterRadius) &&
								 targetStage->fHitInnerRadius < targetStage->fHitOuterRadius;
				}
				else if (shapeKind == "CONE")
				{
					validShape = IsExactObject(*shape, {"kind", "angleDegrees", "lengthM"}) &&
								 readShapeNumber("angleDegrees", 180.0, targetStage->fHitAngleDegrees) &&
								 readShapeNumber("lengthM", 1000.0, targetStage->fHitLength);
				}
				else if (shapeKind == "BOX" || shapeKind == "CROSS" || shapeKind == "SIX_DIRECTIONS")
				{
					validShape = IsExactObject(*shape, {"kind", "lengthM", "halfWidthM"}) &&
								 readShapeNumber("lengthM", 1000.0, targetStage->fHitLength) &&
								 readShapeNumber("halfWidthM", 1000.0, targetStage->fHitHalfWidth);
				}

				if (!validShape)
				{
					if (status.empty())
					{
						status = "Saved Valtan hit shape is invalid: " + patternId + "/" + stageId;
					}

					return false;
				}

				const DATA_JSON_VALUE* schedule = Field(*hit, "schedule", DATA_JSON_TYPE::OBJECT);
				string scheduleKind;

				if (nullptr == schedule || !ReadString(*schedule, "kind", scheduleKind))
				{
					status = "Saved Valtan hit schedule is missing: " + patternId + "/" + stageId;
					return false;
				}

				if (scheduleKind == "EXPLICIT_OFFSETS")
				{
					const DATA_JSON_VALUE* offsets = Field(*schedule, "offsetsMs", DATA_JSON_TYPE::ARRAY);

					if (!IsExactObject(*schedule, {"kind", "offsetsMs"}) || nullptr == offsets ||
						offsets->Get_Array().empty() || offsets->Get_Array().size() > 64u)
					{
						status = "Saved Valtan explicit hit schedule is invalid: " + patternId + "/" + stageId;
						return false;
					}

					uint32_t previous = 0u;
					bool hasPrevious = false;

					// 판단 6. targetStage->HitOffsetsMs에 넣을 값은 offsets->Get_Array()의 각 항목에서 가져온다.
					for (const DATA_JSON_VALUE& offsetValue : offsets->Get_Array())
					{
						// 판단 6-1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 offsetValue의 JSON 형식을 먼저 확인한다.
						if (!offsetValue.Is_Number() || !std::isfinite(offsetValue.Get_Number()) ||
							std::floor(offsetValue.Get_Number()) != offsetValue.Get_Number() ||
							offsetValue.Get_Number() < 0.0 || offsetValue.Get_Number() >= durationMs)
						{
							status = "Saved Valtan explicit hit offset is out of bounds: " + patternId + "/" + stageId;
							return false;
						}

						const uint32_t offset = static_cast<uint32_t>(offsetValue.Get_Number());

						if (hasPrevious && offset <= previous)
						{
							status = "Saved Valtan explicit hit offsets are not strictly ordered: " + patternId + "/" +
									 stageId;
							return false;
						}

						targetStage->HitOffsetsMs.push_back(offset);
						previous = offset;
						hasPrevious = true;
					}

					targetStage->iHitCount = static_cast<uint32_t>(targetStage->HitOffsetsMs.size());
				}
				else if (scheduleKind == "INTERVAL")
				{
					uint32_t count = 0u;
					uint32_t firstOffset = 0u;
					uint32_t interval = 0u;

					// 실패 조건 1. 타격 일정은 종류와 횟수·오프셋·간격이 함께 맞아야 한다.
					// 실패 조건 2. 마지막 타격 시각은 넓은 정수로 계산해 단계 끝을 넘거나 중간 곱셈이 넘치는 경우를 구별한다.
					if (!IsExactObject(*schedule, {"kind", "count", "firstOffsetMs", "intervalMs"}) ||
						!readBoundedU32(*schedule, "count", 1u, 64u, count) ||
						!readBoundedU32(*schedule, "firstOffsetMs", 0u, durationMs - 1u, firstOffset) ||
						!readBoundedU32(*schedule, "intervalMs", 0u, durationMs, interval) ||
						(count > 1u && 0u == interval) ||
						static_cast<uint64_t>(firstOffset) + static_cast<uint64_t>(count - 1u) * interval >= durationMs)
					{
						if (status.empty())
						{
							status = "Saved Valtan interval hit schedule is invalid: " + patternId + "/" + stageId;
						}

						return false;
					}

					targetStage->iHitCount = count;
					targetStage->iHitDelayMs = firstOffset;
					targetStage->iHitIntervalMs = interval;
				}
				else
				{
					status = "Saved Valtan hit schedule kind is unsupported: " + patternId + "/" + stageId;
					return false;
				}

				string damageId;
				double pushRange = 0.0;
				uint32_t pushMs = 0u;
				uint32_t downMs = 0u;
				bool knockdown = false;

				// 실패 조건 1. 피해 프로필 ID는 발탄의 실제 피해 계약을 가리켜야 한다.
				// 실패 조건 2. 밀림·다운 반응은 허용 거리·시간과 일치해야 하며 다운 유무와 지속 시간이 모순되면 거절한다.
				if (!ReadString(*hit, "serverDamageProfileId", damageId) ||
					0u != damageId.rfind("damage.valtan.", 0u) || !savedDamageIds.contains(damageId) ||
					!readBoundedDouble(*hit, "pushRangeM", -20.0, 20.0, pushRange) ||
					!readBoundedU32(*hit, "pushMs", 0u, 600000u, pushMs) ||
					!Read_Boolean(*hit, "knockdown", knockdown) ||
					!readBoundedU32(*hit, "downMs", 0u, 600000u, downMs) || ((0.0 == pushRange) != (0u == pushMs)) ||
					(knockdown ? 0u == downMs : 0u != downMs))
				{
					if (status.empty())
					{
						status = "Saved Valtan hit damage/push/down contract is invalid: " + patternId + "/" + stageId;
					}

					return false;
				}

				targetStage->strServerDamageProfileId = std::move(damageId);
				targetStage->fPushRangeM = static_cast<float>(pushRange);
				targetStage->iPushMs = pushMs;
				targetStage->bKnockdown = knockdown;
				targetStage->iDownMs = downMs;
			}

			if (patternId == axeVolley.patternId && stageId == axeVolley.stageId)
			{
				savedAxeStageDurationMs = durationMs;

				const DATA_JSON_VALUE* events = Field(stageValue, "events", DATA_JSON_TYPE::ARRAY);

				if (nullptr == events)
				{
					status = "Saved Valtan axe stage has no typed events array.";
					return false;
				}

				for (const DATA_JSON_VALUE& event : events->Get_Array())
				{
					string eventId;

					if (ReadString(event, "eventId", eventId) && eventId == axeVolley.eventId)
					{
						if (nullptr != savedAxeEvent)
						{
							status = "Saved Valtan axe-volley event ID is duplicated.";
							return false;
						}

						savedAxeEvent = &event;
					}
				}
			}
		}
	}

	if (savedPatternIds.size() != Count_ManagedValtanPatterns(patternTree))
	{
		status = "Saved Valtan pattern stable-ID set is incomplete.";
		return false;
	}

	if (nullptr == savedAxeEvent || !IsExactObject(
										*savedAxeEvent,
										{"eventId",
										 "trigger",
										 "kind",
										 "combatObjectArchetypeId",
										 "volleyPolicy",
										 "countPerResolvedTarget",
										 "layout",
										 "allowOverlap",
										 "maximumTotalObjects",
										 "spawnSchedule",
										 "arenaRandom"}))
	{
		status = "Saved Valtan axe-volley event is missing or has hidden fields.";
		return false;
	}

	string axeEventId;
	string axeTrigger;
	string axeKind;
	string axeArchetype;
	string axePolicy;
	uint32_t axeCount = 0u;
	uint32_t axeMaximum = 0u;
	bool axeOverlap = true;
	const DATA_JSON_VALUE* layout = Field(*savedAxeEvent, "layout", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE* spawnSchedule = Field(*savedAxeEvent, "spawnSchedule", DATA_JSON_TYPE::OBJECT);
	const DATA_JSON_VALUE* arenaRandom = Field(*savedAxeEvent, "arenaRandom", DATA_JSON_TYPE::OBJECT);

	// 실패 조건 1. 도끼 이벤트 ID가 복구할 원본의 이벤트와 일치해야 한다.
	// 실패 조건 2. 발사량·방향·범위 수치를 허용 범위에서 읽은 경우에만 해당 이벤트에 반영한다.
	if (!ReadString(*savedAxeEvent, "eventId", axeEventId) || axeEventId != axeVolley.eventId ||
		!ReadString(*savedAxeEvent, "trigger", axeTrigger) || axeTrigger != "ENTER" ||
		!ReadString(*savedAxeEvent, "kind", axeKind) || axeKind != "SPAWN_COMBAT_OBJECT_VOLLEY" ||
		!ReadString(*savedAxeEvent, "combatObjectArchetypeId", axeArchetype) ||
		axeArchetype != "combatobject.valtan.high-jump.target-axe" ||
		!ReadString(*savedAxeEvent, "volleyPolicy", axePolicy) || axePolicy != "PER_ALIVE_PLAYER" ||
		nullptr == layout || nullptr == spawnSchedule || nullptr == arenaRandom ||
		!readBoundedU32(*savedAxeEvent, "countPerResolvedTarget", 1u, 8u, axeCount) ||
		!Read_Boolean(*savedAxeEvent, "allowOverlap", axeOverlap) || axeOverlap ||
		!readBoundedU32(*savedAxeEvent, "maximumTotalObjects", 1u, 64u, axeMaximum))
	{
		if (status.empty())
		{
			status = "Saved Valtan axe-volley identity or bounds are invalid.";
		}

		return false;
	}

	string layoutKind;

	if (!ReadString(*layout, "kind", layoutKind))
	{
		status = "Saved Valtan axe-volley layout kind is missing.";
		return false;
	}

	double radiusM = 0.0;
	double startAngleDegrees = 0.0;
	double angleStepDegrees = 0.0;

	if (layoutKind == "TARGET_CENTER")
	{
		if (!IsExactObject(*layout, {"kind"}) || 1u != axeCount)
		{
			status = "Saved Valtan TARGET_CENTER volley must contain exactly one axe.";
			return false;
		}
	}
	else if (layoutKind == "RADIAL_AROUND_TARGET")
	{
		if (!IsExactObject(*layout, {"kind", "radiusM", "startAngleDegrees", "angleStepDegrees"}) || axeCount < 2u ||
			!readBoundedDouble(*layout, "radiusM", 0.01, 1000.0, radiusM) ||
			!readBoundedDouble(*layout, "startAngleDegrees", -360000.0, 360000.0, startAngleDegrees) ||
			!readBoundedDouble(*layout, "angleStepDegrees", 0.000001, 360.0, angleStepDegrees) ||
			angleStepDegrees * axeCount > 360.000001)
		{
			if (status.empty())
			{
				status = "Saved Valtan radial axe-volley layout is invalid.";
			}

			return false;
		}
	}
	else
	{
		status = "Saved Valtan axe-volley layout kind is unsupported.";
		return false;
	}

	string spawnScheduleKind;
	uint32_t spawnCount = 0u;
	uint32_t spawnFirstOffsetMs = 0u;
	uint32_t spawnIntervalMs = 0u;

	// 실패 조건 1. 길이가 없는 단계나 일정 필드가 빠진 경우에는 도끼 생성 시각을 정할 수 없다.
	// 실패 조건 2. 마지막 생성이 단계 안인지 넓은 정수 연산으로 확인한다.
	if (0u == savedAxeStageDurationMs ||
		!IsExactObject(*spawnSchedule, {"kind", "count", "firstOffsetMs", "intervalMs"}) ||
		!ReadString(*spawnSchedule, "kind", spawnScheduleKind) || spawnScheduleKind != "INTERVAL" ||
		!readBoundedU32(*spawnSchedule, "count", 1u, 8u, spawnCount) ||
		!readBoundedU32(*spawnSchedule, "firstOffsetMs", 0u, savedAxeStageDurationMs - 1u, spawnFirstOffsetMs) ||
		0u != spawnFirstOffsetMs ||
		!readBoundedU32(*spawnSchedule, "intervalMs", 0u, savedAxeStageDurationMs, spawnIntervalMs) ||
		(spawnCount > 1u && 0u == spawnIntervalMs) || (1u == spawnCount && 0u != spawnIntervalMs) ||
		static_cast<uint64_t>(spawnFirstOffsetMs) + static_cast<uint64_t>(spawnCount - 1u) * spawnIntervalMs >=
			savedAxeStageDurationMs)
	{
		if (status.empty())
		{
			status = "Saved Valtan axe-volley spawn schedule is invalid.";
		}

		return false;
	}

	string arenaRandomKind;
	string arenaAnchor;
	uint32_t arenaRandomCount = 0u;
	double arenaRandomRadiusM = 0.0;
	double arenaHeightToleranceM = 0.0;
	const bool noArenaSupplement = IsExactObject(*arenaRandom, {"kind"}) &&
								   ReadString(*arenaRandom, "kind", arenaRandomKind) && "NONE" == arenaRandomKind;
	const bool hasArenaSupplement =
		IsExactObject(*arenaRandom, {"kind", "anchor", "count", "radiusM", "heightToleranceM"}) &&
		ReadString(*arenaRandom, "kind", arenaRandomKind) && "RANDOM_NAVIGABLE_CIRCLE" == arenaRandomKind &&
		ReadString(*arenaRandom, "anchor", arenaAnchor) && "BOSS_SPAWN_POSITION" == arenaAnchor &&
		readBoundedU32(*arenaRandom, "count", 1u, 32u, arenaRandomCount) &&
		readBoundedDouble(*arenaRandom, "radiusM", 0.01, 1000.0, arenaRandomRadiusM) &&
		readBoundedDouble(*arenaRandom, "heightToleranceM", 0.0, 1000.0, arenaHeightToleranceM);

	if ((!noArenaSupplement && !hasArenaSupplement) || axeMaximum < axeCount + arenaRandomCount)
	{
		if (status.empty())
		{
			status = "Saved Valtan axe-volley arena random contract is invalid.";
		}

		return false;
	}

	axeVolley.countPerResolvedTarget = axeCount;
	axeVolley.layoutKind = std::move(layoutKind);
	axeVolley.radiusM = radiusM;
	axeVolley.startAngleDegrees = startAngleDegrees;
	axeVolley.angleStepDegrees = angleStepDegrees;
	axeVolley.allowOverlap = false;
	axeVolley.maximumTotalObjects = axeMaximum;
	axeVolley.spawnScheduleKind = std::move(spawnScheduleKind);
	axeVolley.spawnCount = spawnCount;
	axeVolley.spawnFirstOffsetMs = spawnFirstOffsetMs;
	axeVolley.spawnIntervalMs = spawnIntervalMs;
	axeVolley.arenaRandomKind = std::move(arenaRandomKind);
	axeVolley.arenaAnchor = std::move(arenaAnchor);
	axeVolley.arenaRandomCount = arenaRandomCount;
	axeVolley.arenaRandomRadiusM = arenaRandomRadiusM;
	axeVolley.arenaHeightToleranceM = arenaHeightToleranceM;

	if (VALTAN_PATTERN_VIEW* highJump = Find_ValtanPattern(patternTree, axeVolley.patternId))
	{
		if (VALTAN_STAGE_VIEW* airborne = Find_ValtanStage(*highJump, axeVolley.stageId))
		{
			const auto object = std::find_if(
				airborne->CombatObjectEffects.begin(),
				airborne->CombatObjectEffects.end(),
				[&](const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& candidate)
				{
					return candidate.strCombatObjectArchetypeId == axeArchetype;
				});

			if (airborne->CombatObjectEffects.end() == object)
			{
				status = "Saved Valtan axe-volley visual join is missing from the loaded tree.";
				return false;
			}

			object->iSpawnValue = axeCount;
			object->strVolleyLayout = "TARGET_CENTER" == axeVolley.layoutKind ? "SINGLE" : "RADIAL";
			object->fVolleyRadiusM = static_cast<f32_t>(axeVolley.radiusM);
			object->fVolleyStartAngleDegrees = static_cast<f32_t>(axeVolley.startAngleDegrees);
			object->fVolleyAngleStepDegrees = static_cast<f32_t>(axeVolley.angleStepDegrees);
			object->bVolleyAllowOverlap = axeVolley.allowOverlap;
			object->iVolleyMaximumTotalObjects = axeVolley.maximumTotalObjects;
			object->iSpawnScheduleCount = axeVolley.spawnCount;
			object->iFirstSpawnOffsetMs = axeVolley.spawnFirstOffsetMs;
			object->iSpawnIntervalMs = axeVolley.spawnIntervalMs;
			object->strArenaRandomKind = axeVolley.arenaRandomKind;
			object->strArenaAnchor = axeVolley.arenaAnchor;
			object->iArenaRandomCount = axeVolley.arenaRandomCount;
			object->fArenaRandomRadiusM = static_cast<f32_t>(axeVolley.arenaRandomRadiusM);
			object->fArenaHeightToleranceM = static_cast<f32_t>(axeVolley.arenaHeightToleranceM);
		}
	}

	if (ReadTextFile(pointerPath) != admittedPointerBytes)
	{
		status = "Saved Valtan authoring pointer changed while Reload was staging.";
		return false;
	}

	status = "Saved Valtan authoring revision restored into an isolated editable snapshot.";

	return true;
}

// m_damageProfiles에서 damageProfileId 값이 damageProfileId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
uint32_t* CBalanceTool::FindDamageRate(const string& damageProfileId)
{
	const auto found = std::find_if(
		m_damageProfiles.begin(),
		m_damageProfiles.end(),
		[&](const DAMAGE_EDIT& row)
		{
			return row.damageProfileId == damageProfileId;
		});

	return m_damageProfiles.end() == found ? nullptr : &found->damageRatePercent;
}

// m_damageProfiles에서 damageProfileId 값이 damageProfileId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const uint32_t* CBalanceTool::FindDamageRate(const string& damageProfileId) const
{
	const auto found = std::find_if(
		m_damageProfiles.begin(),
		m_damageProfiles.end(),
		[&](const DAMAGE_EDIT& row)
		{
			return row.damageProfileId == damageProfileId;
		});

	return m_damageProfiles.end() == found ? nullptr : &found->damageRatePercent;
}

// 호출 위치 · CBalanceTool::Upsert_ValtanStageActionDraft
void CBalanceTool::MarkDirty(const bool changed)
{
	// 판단 1. 실제 변경이 있을 때만 발탄 초안 세대를 올리고 미저장 상태로 표시한다. 이전 검증과 후보 리비전·적용 분류는 무효화한다.
	if (changed)
	{
		++m_valtanDraftGeneration;
		m_dirty = true;
		m_valtanDraftValidated = false;
		m_valtanCandidateRevision.clear();
		m_valtanCandidateApplyClass.clear();
	}
}
NS_END

// 문서·대상 ID·필드로 편집 근거를 조회하고 등록된 근거 문구가 있을 때만 같은 줄에 표시한다.
#if !defined(LOSTARK_BALANCE_TOOL_CONTRACT_TEST)
NS_BEGIN(Client)

void CBalanceTool::RenderBasis(const string& document, const string& targetId, const string& field) const
{
	const auto found = m_basisByField.find(document + "#" + targetId + "." + field);

	if (m_basisByField.end() != found)
	{
		ImGui::SameLine();
		ImGui::TextDisabled("[%s]", found->second.c_str());
	}
}

// 선택한 플레이어 직업의 수치와 스킬 바인딩을 밸런스 패널에 표시한다. 플레이어 목록이 비었으면 편집 화면을 열지 않는다.
void CBalanceTool::RenderPlayerEditor()
{
	if (m_players.empty())
	{
		return;
	}

	PLAYER_EDIT& player = m_players[m_selectedPlayer];
	const string profileTarget = "player:" + player.characterClass;
	ImGui::Text("%s", player.characterClass.c_str());
	ImGui::SameLine();
	ImGui::TextDisabled("Reference row: level 10; fixed single-level skills use level 1");
	ImGui::SeparatorText("Basic stats");
	MarkDirty(Edit_U32("Maximum HP", player.maximumHp, 1u, 100000000u));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "maximumHp");
	MarkDirty(Edit_U32("Attack power", player.attackPower, 1u, 1000000u));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "attackPower");
	MarkDirty(Edit_U32("Defense", player.defense, 1u, 1000000u));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "defense");
	MarkDirty(Edit_U32("Maximum resource", player.maximumResource, 1u, 1000000u));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "maximumResource");
	MarkDirty(Edit_U32("Resource / sec", player.resourceRegenPerSecond, 1u, player.maximumResource));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "resourceRegenPerSecond");
	ImGui::SeparatorText("Movement");
	MarkDirty(Edit_Double("Move speed", player.moveSpeed, 0.01f, 0.01, 100.0, "%.2f"));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "moveSpeed");
	MarkDirty(Edit_Double("Defense stance speed scale", player.defenseStanceMoveSpeedScale, 0.01f, 0.01, 1.0, "%.2f"));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "defenseStanceMoveSpeedScale");
	ImGui::SeparatorText("Identity");
	MarkDirty(Edit_U32("Maximum identity", player.maximumIdentity, 0u, 1000000u));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "maximumIdentity");
	MarkDirty(Edit_U32("Identity / sec", player.identityRegenPerSecond, 0u, player.maximumIdentity));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "identityRegenPerSecond");
	MarkDirty(Edit_U32("Identity drain / sec", player.identityDrainPerSecond, 0u, player.maximumIdentity));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "identityDrainPerSecond");
	MarkDirty(Edit_U32("Stance switch identity cost", player.identityStanceSwitchCost, 0u, player.maximumIdentity));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "identityStanceSwitchCost");
	MarkDirty(Edit_U32("Cyclic identity", player.identityCyclic, 0u, 1u));
	RenderBasis("Data/Balance/PlayerProfiles.json", profileTarget, "identityCyclic");
	ImGui::SeparatorText("Skills");

	for (SKILL_EDIT& skill : m_skills)
	{
		if (skill.characterClass != player.characterClass)
		{
			continue;
		}

		ImGui::PushID(static_cast<int>(skill.skillId));

		const string label = "[" + skill.inputSlot + "] " + skill.displayName + "##" + std::to_string(skill.skillId);

		if (ImGui::CollapsingHeader(label.c_str()))
		{
			const string target = "skill:" + std::to_string(skill.skillId);
			ImGui::TextDisabled("skillId %u | %s | %s", skill.skillId, skill.skillKind.c_str(), skill.actionId.c_str());
			MarkDirty(Edit_U32("Cooldown ms", skill.cooldownMs, skill.skillKind == "COMBO" ? 0u : 1u, 600000u));
			RenderBasis("Data/Balance/PlayerSkills.json", target, "cooldownMs");
			MarkDirty(Edit_U32("Resource cost", skill.resourceCost, 0u, player.maximumResource));
			RenderBasis("Data/Balance/PlayerSkills.json", target, "resourceCost");
			MarkDirty(Edit_U32("Identity cost", skill.identityCost, 0u, player.maximumIdentity));
			RenderBasis("Data/Balance/PlayerSkills.json", target, "identityCost");
			uint32_t* damageRate = FindDamageRate(skill.damageProfileId);

			if (nullptr != damageRate)
			{
				MarkDirty(Edit_U32("Damage rate %", *damageRate, 1u, 100000u));
				RenderBasis("Data/Balance/DamageProfiles.json", "damage:" + skill.damageProfileId, "damageRatePercent");

				const uint64_t expected = static_cast<uint64_t>(player.attackPower) * *damageRate / 100ull;
				ImGui::TextDisabled(
					"Expected raw hit: %llu",
					static_cast<unsigned long long>((std::max<uint64_t>)(1ull, expected)));
			}

			MarkDirty(Edit_U32("Action duration ms", skill.actionDurationMs, 1u, 600000u));
			MarkDirty(Edit_U32("Hit time ms", skill.hitTimeMs, 0u, skill.actionDurationMs));
			MarkDirty(Edit_Double("Maximum range", skill.maximumRange, 0.1f, 0.1, 1000.0));
			MarkDirty(Edit_Double("Skill movement distance", skill.movementDistance, 0.1f, 0.0, 1000.0));

			// 판단 1. ‘Staged action timing’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
			if (!skill.comboStages.empty() && ImGui::TreeNode("Staged action timing"))
			{
				for (size_t index = 0; index < skill.comboStages.size(); ++index)
				{
					COMBO_STAGE_EDIT& stage = skill.comboStages[index];
					ImGui::PushID(static_cast<int>(index));
					ImGui::SeparatorText(("Stage " + std::to_string(index + 1u)).c_str());
					MarkDirty(Edit_U32("Duration", stage.actionDurationMs, 1u, 600000u));
					MarkDirty(Edit_U32("Hit", stage.hitTimeMs, 0u, stage.actionDurationMs));
					MarkDirty(Edit_U32("Combo advance", stage.comboAdvanceMs, stage.hitTimeMs, stage.actionDurationMs));
					MarkDirty(Edit_U32("Input open", stage.inputOpenMs, 0u, stage.actionDurationMs));
					MarkDirty(Edit_U32("Input close", stage.inputCloseMs, 0u, stage.actionDurationMs));
					ImGui::PopID();
				}

				ImGui::TreePop();
			}

			ImGui::TextDisabled("Effect binding: %s", skill.effectId.empty() ? "not authored" : skill.effectId.c_str());
		}

		ImGui::PopID();
	}
}

// 화면의 “Knockdown” 값을 바꾸면 NormalizePatternStagePush를 호출해 편집 명령을 적용한다.
void CBalanceTool::RenderBossEditor()
{
	if (m_bosses.empty())
	{
		return;
	}

	BOSS_EDIT& boss = m_bosses[m_selectedBoss];
	const string target = "boss:" + boss.archetypeId;
	ImGui::Text("%s (%s)", boss.displayName.c_str(), boss.archetypeId.c_str());
	ImGui::TextDisabled(
		"Base HP %llu | Attack power %u | Health bars %u",
		static_cast<unsigned long long>(boss.maximumHp),
		boss.attackPower,
		boss.maximumHealthBars);
	ImGui::TextWrapped(
		"Edit shared base values in F1 > Balance Test. Encounter patterns below retain their typed authoring owner.");
	ImGui::SeparatorText("Phase");
	ImGui::TextWrapped(
		"Valtan phase 2 is committed by the authored 109 IMPACT/ENTER event. "
		"An HP-percent phase control is intentionally not exposed here.");

	if (boss.archetypeId == "BOSS_VALTAN")
	{
		RenderValtanPatternAuthoring();
		return;
	}

	ImGui::SeparatorText("Patterns");

	const HUD_BOSS_STATE& liveBoss = CCombatHUDViewModel::Get().Get_Boss();

	uint32_t liveHealthBar = 0u;

	if (liveBoss.isValid && liveBoss.iCurrentHp > 0u && liveBoss.iMaximumHp > 0u)
	{
		const uint64_t scaled = static_cast<uint64_t>(liveBoss.iCurrentHp) * boss.maximumHealthBars;
		liveHealthBar = static_cast<uint32_t>((scaled + liveBoss.iMaximumHp - 1u) / liveBoss.iMaximumHp);
	}

	for (size_t index = 0; index < m_patterns.size(); ++index)
	{
		PATTERN_EDIT& pattern = m_patterns[index];
		ImGui::PushID(static_cast<int>(index));

		const string header = pattern.displayName + "##" + pattern.patternId;

		if (ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
		{
			ImGui::TextDisabled("Pattern ID: %s", pattern.patternId.c_str());
			ImGui::TextDisabled("Semantic action: %s", pattern.actionId.c_str());
			ostringstream sourceActions;

			for (size_t sourceIndex = 0; sourceIndex < pattern.sourceActionIds.size(); ++sourceIndex)
			{
				if (sourceIndex > 0u)
				{
					sourceActions << ", ";
				}

				sourceActions << pattern.sourceActionIds[sourceIndex];
			}

			ImGui::TextWrapped("Original Actions: %s", sourceActions.str().c_str());

			const bool manualTest = pattern.selectionMode == "AUDITION_ONLY";

			if (manualTest)
			{
				ImGui::TextDisabled("Selection: Manual Server test (automatic rotation disabled)");
			}
			else
			{
				int selectionMode = pattern.selectionMode == "HEALTH_BAR" ? 1 : 0;

				// 판단 1. ‘Selection mode’의 값이 실제로 바뀐 경우에만 pattern.selectionMode에 0 == selectionMode ? "NORMAL" :
				// "HEALTH_BAR" 값을 저장한다.
				if (ImGui::Combo("Selection mode", &selectionMode, "Normal pool\0Health bar trigger\0"))
				{
					pattern.selectionMode = 0 == selectionMode ? "NORMAL" : "HEALTH_BAR";
					m_dirty = true;
				}
			}

			if (pattern.selectionMode == "NORMAL")
			{
				MarkDirty(Edit_U32("Minimum health bar", pattern.minimumHealthBar, 1u, boss.maximumHealthBars));
				MarkDirty(Edit_U32(
					"Maximum health bar",
					pattern.maximumHealthBar,
					pattern.minimumHealthBar,
					boss.maximumHealthBars));
				MarkDirty(Edit_U32("Selection weight", pattern.selectionWeight, 1u, 100000u));
				MarkDirty(Edit_U32("Maximum consecutive uses", pattern.maximumConsecutiveUses, 1u, 100u));

				if (liveBoss.isValid)
				{
					uint64_t eligibleWeight = 0u;

					for (const PATTERN_EDIT& candidate : m_patterns)
					{
						if (candidate.selectionMode == "NORMAL" && liveHealthBar >= candidate.minimumHealthBar &&
							liveHealthBar <= candidate.maximumHealthBar)
						{
							eligibleWeight += candidate.selectionWeight;
						}
					}

					const bool barEligible =
						liveHealthBar >= pattern.minimumHealthBar && liveHealthBar <= pattern.maximumHealthBar;

					ImGui::TextDisabled(
						"Live decision: bar gate %s | weight %.1f%% | target range checked on Server",
						barEligible ? "PASS" : "BLOCK",
						barEligible && eligibleWeight > 0u
							? 100.0 * static_cast<double>(pattern.selectionWeight) / static_cast<double>(eligibleWeight)
							: 0.0);
				}
			}
			else if (pattern.selectionMode == "HEALTH_BAR")
			{
				MarkDirty(Edit_U32("Trigger health bar", pattern.triggerHealthBar, 1u, boss.maximumHealthBars));
				MarkDirty(Edit_U32("Trigger order", pattern.triggerOrder, 1u, 100u));

				if (liveBoss.isValid)
				{
					ImGui::TextDisabled(
						"Live decision: threshold %s | once-only queue order %u",
						liveHealthBar > pattern.triggerHealthBar ? "ARMED" : "REACHED",
						pattern.triggerOrder);
				}
			}

			if (!manualTest)
			{
				MarkDirty(Edit_Double("Minimum range", pattern.minimumRange, 0.1f, 0.0, 1000.0));
				MarkDirty(Edit_Double("Maximum range", pattern.maximumRange, 0.1f, 0.0, 1000.0));
			}

			ImGui::SeparatorText("Server stages");

			for (size_t stageIndex = 0; stageIndex < pattern.stages.size(); ++stageIndex)
			{
				PATTERN_STAGE_EDIT& stage = pattern.stages[stageIndex];
				ImGui::PushID(static_cast<int>(stageIndex));

				const string stageHeader = stage.stageId + " | " + stage.actionId;

				if (ImGui::TreeNode(stageHeader.c_str()))
				{
					int stageKind = stage.stageKind == "ACTIVE" ? 1 : (stage.stageKind == "RECOVERY" ? 2 : 0);

					if (ImGui::Combo("Kind", &stageKind, "Windup\0Active\0Recovery\0"))
					{
						stage.stageKind = 0 == stageKind ? "WINDUP" : (1 == stageKind ? "ACTIVE" : "RECOVERY");
						m_dirty = true;
					}

					MarkDirty(Edit_U32("Duration ms", stage.durationMs, 1u, 600000u));
					int hitShape = 0;

					if (stage.hitShape == "CIRCLE")
					{
						hitShape = 1;
					}
					else if (stage.hitShape == "RING")
					{
						hitShape = 2;
					}
					else if (stage.hitShape == "CONE")
					{
						hitShape = 3;
					}
					else if (stage.hitShape == "BOX")
					{
						hitShape = 4;
					}
					else if (stage.hitShape == "CROSS")
					{
						hitShape = 5;
					}
					else if (stage.hitShape == "SIX_DIRECTIONS")
					{
						hitShape = 6;
					}

					if (ImGui::Combo("Collider", &hitShape, "None\0Circle\0Ring\0Cone\0Box\0Cross\0Six directions\0"))
					{
						static const char* shapes[] =
							{"NONE", "CIRCLE", "RING", "CONE", "BOX", "CROSS", "SIX_DIRECTIONS"};

						stage.hitShape = shapes[hitShape];
						NormalizePatternStageForShape(stage);
						m_dirty = true;
					}

					if (stage.hitShape == "CIRCLE" || stage.hitShape == "RING")
					{
						MarkDirty(Edit_Double("Outer radius", stage.hitOuterRadius, 0.1f, 0.0, 1000.0));
					}

					if (stage.hitShape == "RING")
					{
						MarkDirty(Edit_Double("Inner radius", stage.hitInnerRadius, 0.1f, 0.0, 1000.0));
					}

					if (stage.hitShape == "CONE")
					{
						MarkDirty(Edit_Double("Angle degrees", stage.hitAngleDegrees, 1.f, 1.0, 180.0));
					}

					if (stage.hitShape == "CONE" || stage.hitShape == "BOX" || stage.hitShape == "CROSS" ||
						stage.hitShape == "SIX_DIRECTIONS")
					{
						MarkDirty(Edit_Double("Length", stage.hitLength, 0.1f, 0.0, 1000.0));
					}

					if (stage.hitShape == "BOX" || stage.hitShape == "CROSS" || stage.hitShape == "SIX_DIRECTIONS")
					{
						MarkDirty(Edit_Double("Half width", stage.hitHalfWidth, 0.1f, 0.0, 1000.0));
					}

					if (stage.hitShape != "NONE")
					{
						MarkDirty(Edit_U32("Hit count", stage.hitCount, 1u, 100u));
						MarkDirty(
							Edit_U32("Hit interval ms", stage.hitIntervalMs, 1u == stage.hitCount ? 0u : 1u, 600000u));
						MarkDirty(Edit_U32("Hit delay ms", stage.hitDelayMs, 0u, 600000u));
						uint32_t* rate = FindDamageRate(stage.damageProfileId);

						if (nullptr != rate)
						{
							MarkDirty(Edit_U32("Damage rate %", *rate, 1u, 100000u));
							RenderBasis(
								"Data/Balance/DamageProfiles.json",
								"damage:" + stage.damageProfileId,
								"damageRatePercent");
						}

						const bool pushRangeChanged =
							Edit_Double("Push range m (neg pulls)", stage.pushRangeM, 0.1f, -20.0, 20.0);

						if (pushRangeChanged)
						{
							NormalizePatternStagePush(stage);
							m_dirty = true;
						}

						MarkDirty(Edit_U32("Push ms", stage.pushMs, 0.0 == stage.pushRangeM ? 0u : 1u, 600000u));

						if (ImGui::Checkbox("Knockdown", &stage.knockdown))
						{
							NormalizePatternStagePush(stage);
							m_dirty = true;
						}

						MarkDirty(Edit_U32("Down ms", stage.downMs, stage.knockdown ? 1u : 0u, 600000u));
					}

					ImGui::TreePop();
				}

				ImGui::PopID();
			}

			ImGui::TextDisabled("Authority: Server 30 Hz | target: nearest alive player | geometry: XZ plane");

			if (liveBoss.isValid && liveBoss.strPatternId == pattern.patternId)
			{
				ImGui::TextColored(ImVec4(0.4f, 1.f, 0.4f, 1.f), "LIVE: selected by Server snapshot");
			}
		}

		ImGui::PopID();
	}
}

// 호출 위치 · CBalanceTool::RenderValtanPatternAuthoring
// “Counter window (Server authority)” 편집 컨트롤을 enabled에 연결해 입력값이 바뀐 프레임에 반영한다.
void CBalanceTool::RenderValtanManagedPattern(
	VALTAN_PATTERN_VIEW& pattern, const char* const groupLabel, const size_t stableIndex)
{
	ImGui::PushID(groupLabel);
	ImGui::PushID(static_cast<int>(stableIndex));

	const string header = pattern.strDisplayName + "##" + pattern.strPatternId;

	if (ImGui::CollapsingHeader(header.c_str()))
	{
		const bool_t bManualTest = pattern.bManualServerTest;
		ImGui::TextDisabled("MANAGED | %s | %s", groupLabel, pattern.strPatternId.c_str());

		if (bManualTest)
		{
			ImGui::TextDisabled(
				"Manual Server test | phase %u | source chain %s | automatic selection disabled",
				pattern.iAuthoringPhase,
				pattern.strSourceAnimationChainId.c_str());
		}

		ImGui::SeparatorText(
			bManualTest ? "Server Gameplay manual test (hit authoring)" : "Server Gameplay canonical (editable)");
		ImGui::TextDisabled("Source: %s", m_valtanSourceJoin.gameplaySourcePath.c_str());
		ImGui::TextWrapped(
			"Action %s | category %s | phase %u..%u",
			pattern.strActionId.c_str(),
			pattern.strCategory.c_str(),
			pattern.iMinimumPhase,
			pattern.iMaximumPhase);
		ImGui::TextWrapped(
			"Selection %s | armor %s | phase gate %s | compatibility fallback weight %u | max repeat %u",
			Client::Get_ValtanPatternModeLabel(pattern.strSelectionMode),
			pattern.strArmorRequirement.c_str(),
			pattern.strPhaseRequirement.c_str(),
			pattern.iSelectionWeight,
			pattern.iMaximumConsecutiveUses);
		ImGui::TextWrapped(
			"Health bars %d..%d | trigger %d order %u | range %.2f..%.2f m",
			pattern.iMinimumHealthBar,
			pattern.iMaximumHealthBar,
			pattern.iTriggerHealthBar,
			pattern.iTriggerOrder,
			pattern.fMinimumRange,
			pattern.fMaximumRange);
		ImGui::TextWrapped(
			"Target %s | aim %s | invulnerable %s",
			pattern.strTargetPolicy.c_str(),
			pattern.strAimPolicy.c_str(),
			pattern.bInvulnerableWhileRunning ? "YES" : "NO");
		ImGui::SeparatorText(bManualTest ? "Server decision contract (locked)" : "Server decision tuning");

		if (bManualTest)
		{
			ImGui::TextDisabled(
				"TEST_ONLY keeps selection, repeat, and target range read-only until explicit rotation promotion.");
		}
		else
		{
			if ("NORMAL" == pattern.strSelectionMode)
			{
				ImGui::TextDisabled("Compatibility fallback is read-only and independent of window weights above.");
			}

			MarkDirty(Edit_U32("Soft repeat avoidance limit", pattern.iMaximumConsecutiveUses, 0u, 64u));
			MarkDirty(Edit_Float("Minimum target range m", pattern.fMinimumRange, 0.1f, 0.f, 1000.f));
			MarkDirty(Edit_Float("Maximum target range m", pattern.fMaximumRange, 0.1f, 0.f, 1000.f));

			if (pattern.fMinimumRange > pattern.fMaximumRange)
			{
				ImGui::TextColored(
					ImVec4(1.f, 0.45f, 0.3f, 1.f),
					"Invalid draft: minimum range exceeds maximum range.");
			}
		}

		ImGui::TextDisabled(
			"Server replay is available in Valtan Boss Tool and Effect Tool; Repeat and Revive remain in Valtan Boss Tool.");

		if (pattern.ServerMotion.has_value())
		{
			const VALTAN_PATTERN_SERVER_MOTION_VIEW& motion = *pattern.ServerMotion;
			ImGui::TextWrapped(
				"Server motion %s | anchor %s | landing [%.3f, %.3f, %.3f] | apex %.2f | TAKEOFF %u..%u ms | %s %u..%u ms",
				motion.strKind.c_str(),
				motion.strAnchorId.c_str(),
				motion.LandingPosition[0],
				motion.LandingPosition[1],
				motion.LandingPosition[2],
				motion.fApexHeight,
				motion.iTakeoffStartMs,
				motion.iTakeoffEndMs,
				motion.strTravelStageId.c_str(),
				motion.iTravelStartMs,
				motion.iTravelEndMs);
		}

		if (!pattern.WorldEventTriggerRefs.empty())
		{
			ImGui::TextDisabled("World event projection (read-only before G09):");

			for (const auto& ref : pattern.WorldEventTriggerRefs)
			{
				ImGui::BulletText(
					"%s / %s / %s",
					ref.strPatternId.c_str(),
					ref.strStageId.c_str(),
					ref.strTriggerKind.c_str());
			}
		}

		ImGui::SeparatorText("Pattern Presentation references (read-only)");
		ImGui::TextDisabled(
			"Source: %s | edit through Animation/Effect Tool",
			m_valtanSourceJoin.presentationSourcePath.c_str());

		if (!pattern.CameraCueIds.empty())
		{
			ImGui::TextDisabled("Camera cues: %zu", pattern.CameraCueIds.size());

			for (const string& cueId : pattern.CameraCueIds)
			{
				ImGui::BulletText("%s", cueId.c_str());
			}
		}

		ImGui::SeparatorText(
			bManualTest ? "Server Gameplay stage timeline (Action Composition editable)"
						: "Server Gameplay canonical stage timeline (editable)");

		for (size_t stageIndex = 0u; stageIndex < pattern.Stages.size(); ++stageIndex)
		{
			VALTAN_STAGE_VIEW& stage = pattern.Stages[stageIndex];
			ImGui::PushID(static_cast<int>(stageIndex));

			const string stageLabel = stage.strStageId + " | " + stage.strActionId + "##stage";

			if (ImGui::TreeNode(stageLabel.c_str()))
			{
				if (bManualTest)
				{
					ImGui::TextDisabled(
						"Duration %u ms | edit Stage kind, Sequence slots, and gap in Composition Actions > Boss > Valtan",
						stage.iDurationMs);
				}
				else
				{
					MarkDirty(Edit_U32("Duration ms", stage.iDurationMs, 1u, 600000u));
				}

				ImGui::TextWrapped(
					"%s | %u ms | role %s | repeat %u | animation end %s",
					stage.strStageKind.c_str(),
					stage.iDurationMs,
					stage.strSequenceRole.c_str(),
					stage.iAuthoringRepeatCount,
					stage.strAnimationEndPolicy.c_str());

				if ("WINDUP" == stage.strStageKind)
				{
					VALTAN_COUNTER_WINDOW_EDIT counter;
					string counterStatus;

					if (Get_ValtanCounterWindowDraft(pattern.strPatternId, stage.strStageId, counter, counterStatus))
					{
						const auto firstSuccess = std::find_if(
							pattern.Stages.begin() + static_cast<ptrdiff_t>(stageIndex + 1u),
							pattern.Stages.end(),
							[](const VALTAN_STAGE_VIEW& candidate)
							{
								return Is_ValtanCounterSuccessStageKind(candidate.strStageKind);
							});
						const auto firstTimeout = stageIndex + 1u < pattern.Stages.size()
													  ? pattern.Stages.begin() + static_cast<ptrdiff_t>(stageIndex + 1u)
													  : pattern.Stages.end();
						bool enabled = counter.enabled;
						ImGui::BeginDisabled(
							!enabled && (pattern.Stages.end() == firstSuccess || pattern.Stages.end() == firstTimeout));

						// 판단 1. ‘Counter window (Server authority)’의 값이 실제로 바뀐 경우에만 counter.enabled에 enabled 값을 저장한다.
						if (ImGui::Checkbox("Counter window (Server authority)", &enabled))
						{
							counter.enabled = enabled;

							if (enabled && counter.successStageId.empty() && pattern.Stages.end() != firstSuccess)
							{
								counter.successStageId = firstSuccess->strStageId;
								counter.successActionId = firstSuccess->strActionId;
							}

							if (enabled && counter.timeoutStageId.empty() && pattern.Stages.end() != firstTimeout)
							{
								counter.timeoutStageId = firstTimeout->strStageId;
								counter.timeoutActionId = firstTimeout->strActionId;
							}

							const bool staged = Set_ValtanCounterWindowDraft(
								pattern.strPatternId,
								stage.strStageId,
								counter,
								counterStatus);

							m_status = std::move(counterStatus);

							if (staged)
							{
								ImGui::EndDisabled();
								ImGui::TreePop();
								ImGui::PopID();
								ImGui::PopID();
								ImGui::PopID();
								return;
							}
						}

						ImGui::EndDisabled();

						if (counter.enabled)
						{
							const string preview = counter.successStageId + " / " + counter.successActionId;

							if (ImGui::BeginCombo("Counter success stage/action", preview.c_str()))
							{
								for (size_t candidateIndex = stageIndex + 1u; candidateIndex < pattern.Stages.size();
									 ++candidateIndex)
								{
									const VALTAN_STAGE_VIEW& candidate = pattern.Stages[candidateIndex];

									if (!Is_ValtanCounterSuccessStageKind(candidate.strStageKind))
									{
										continue;
									}

									const bool selected = candidate.strStageId == counter.successStageId &&
														  candidate.strActionId == counter.successActionId;
									const string label = candidate.strStageKind + " | " + candidate.strStageId + " / " +
														 candidate.strActionId;

									if (ImGui::Selectable(label.c_str(), selected))
									{
										VALTAN_COUNTER_WINDOW_EDIT changed = counter;
										changed.successStageId = candidate.strStageId;
										changed.successActionId = candidate.strActionId;

										const bool staged = Set_ValtanCounterWindowDraft(
											pattern.strPatternId,
											stage.strStageId,
											changed,
											counterStatus);

										m_status = std::move(counterStatus);

										if (staged)
										{
											ImGui::EndCombo();
											ImGui::TreePop();
											ImGui::PopID();
											ImGui::PopID();
											ImGui::PopID();
											return;
										}
									}

									if (selected)
									{
										ImGui::SetItemDefaultFocus();
									}
								}

								ImGui::EndCombo();
							}

							const string timeoutPreview = counter.timeoutStageId + " / " + counter.timeoutActionId;

							if (ImGui::BeginCombo("Counter timeout stage/action", timeoutPreview.c_str()))
							{
								for (size_t candidateIndex = stageIndex + 1u; candidateIndex < pattern.Stages.size();
									 ++candidateIndex)
								{
									const VALTAN_STAGE_VIEW& candidate = pattern.Stages[candidateIndex];
									const bool selected = candidate.strStageId == counter.timeoutStageId &&
														  candidate.strActionId == counter.timeoutActionId;
									const string label = candidate.strStageKind + " | " + candidate.strStageId + " / " +
														 candidate.strActionId;

									if (ImGui::Selectable(label.c_str(), selected))
									{
										VALTAN_COUNTER_WINDOW_EDIT changed = counter;
										changed.timeoutStageId = candidate.strStageId;
										changed.timeoutActionId = candidate.strActionId;

										const bool staged = Set_ValtanCounterWindowDraft(
											pattern.strPatternId,
											stage.strStageId,
											changed,
											counterStatus);

										m_status = std::move(counterStatus);

										if (staged)
										{
											ImGui::EndCombo();
											ImGui::TreePop();
											ImGui::PopID();
											ImGui::PopID();
											ImGui::PopID();
											return;
										}
									}

									if (selected)
									{
										ImGui::SetItemDefaultFocus();
									}
								}

								ImGui::EndCombo();
							}
						}
						else
						{
							ImGui::TextDisabled("Enable to select forward success and timeout Stage actions.");
						}
					}
					else
					{
						ImGui::TextColored(
							ImVec4(1.f, 0.45f, 0.3f, 1.f),
							"Counter contract invalid: %s",
							counterStatus.c_str());
					}
				}

				ImGui::TextWrapped(
					"Hit %s | damage %s | push %.2f/%u ms | knockdown %s/%u ms",
					stage.strHitShape.c_str(),
					stage.strServerDamageProfileId.empty() ? "NONE" : stage.strServerDamageProfileId.c_str(),
					stage.fPushRangeM,
					stage.iPushMs,
					stage.bKnockdown ? "YES" : "NO",
					stage.iDownMs);

				if (stage.Has_HitShape())
				{
					if (stage.bHasHitActivation)
					{
						ImGui::Text(
							"Timing ACTIVE_WINDOW | start %u ms | lifetime %u ms | per target ONCE",
							stage.iHitActivationStartMs,
							stage.iHitActivationLifetimeMs);
					}
					else if (stage.HitOffsetsMs.empty())
					{
						ImGui::Text(
							"Timing INTERVAL | count %u | first %u ms | interval %u ms",
							stage.iHitCount,
							stage.iHitDelayMs,
							stage.iHitIntervalMs);
					}
					else
					{
						ostringstream Offsets;

						for (size_t offsetIndex = 0u; offsetIndex < stage.HitOffsetsMs.size(); ++offsetIndex)
						{
							if (0u != offsetIndex)
							{
								Offsets << ", ";
							}

							Offsets << stage.HitOffsetsMs[offsetIndex];
						}

						ImGui::TextWrapped("Timing EXPLICIT_OFFSETS | %s ms", Offsets.str().c_str());
					}

					if (const uint32_t* rate = FindDamageRate(stage.strServerDamageProfileId))
					{
						ImGui::Text("Damage rate: %u%%", *rate);
					}

					ImGui::TextDisabled(
						"Collider geometry, timing, response, and damage are written only in Box Detail for Composition Actions > Boss > Valtan.");
				}

				for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& object : stage.CombatObjectEffects)
				{
					const bool isAxeVolley =
						object.strCombatObjectArchetypeId == "combatobject.valtan.high-jump.target-axe";

					ImGui::BulletText(
						"Server combat-object spawn %s x%u per target",
						object.strCombatObjectArchetypeId.c_str(),
						isAxeVolley ? m_valtanAxeVolley.countPerResolvedTarget : object.iSpawnValue);

					if (isAxeVolley)
					{
						uint32_t candidateCount = m_valtanAxeVolley.countPerResolvedTarget;

						if (Edit_U32("Axes per alive player", candidateCount, 1u, 8u))
						{
							string axeStatus;
							(void)Set_ValtanHighJumpAxeCountDraft(candidateCount, axeStatus);
							m_status = std::move(axeStatus);
						}

						if (m_valtanAxeVolley.countPerResolvedTarget > 1u)
						{
							MarkDirty(Edit_Double("Volley radius m", m_valtanAxeVolley.radiusM, 0.1f, 0.01, 1000.0));
							MarkDirty(Edit_Double(
								"Volley start angle",
								m_valtanAxeVolley.startAngleDegrees,
								1.f,
								-360000.0,
								360000.0));
							MarkDirty(Edit_Double(
								"Volley angle step",
								m_valtanAxeVolley.angleStepDegrees,
								1.f,
								0.000001,
								360.0));
						}

						MarkDirty(Edit_U32(
							"Maximum total axe objects",
							m_valtanAxeVolley.maximumTotalObjects,
							m_valtanAxeVolley.countPerResolvedTarget + m_valtanAxeVolley.arenaRandomCount,
							64u));
						ImGui::TextDisabled("PER_ALIVE_PLAYER | overlap forbidden | atomic Server preflight");
					}
				}

				for (const VALTAN_STAGE_ACTION_VIEW& action : stage.Actions)
				{
					ImGui::BulletText(
						"Event %s / %s -> %s (value %.3f, %u ms)",
						action.strTrigger.c_str(),
						action.strKind.c_str(),
						action.strTargetId.c_str(),
						action.fValue,
						action.iDurationMs);
				}

				for (const VALTAN_STAGE_BRANCH_VIEW& branch : stage.Branches)
				{
					ImGui::BulletText(
						"Branch %s -> %s",
						branch.strOutcome.c_str(),
						branch.strNextActionId.has_value() ? branch.strNextActionId->c_str() : "PATTERN_END");
				}

				ImGui::SeparatorText("Pattern Presentation references (read-only)");
				ImGui::TextDisabled(
					"Edit animation occurrences and Effect cue bindings in their owning tools; this panel only joins stable IDs.");

				for (const VALTAN_CLIP_OCCURRENCE_VIEW& clip : stage.ClipOccurrences)
				{
					ImGui::BulletText(
						"Animation %s | %s | source %u ms | play %u ms @ %.3fx | loop %s",
						clip.strClipOccurrenceId.c_str(),
						clip.strClipName.c_str(),
						clip.iSourceStartMs,
						clip.iPlayMs,
						clip.fPlayRate,
						clip.bLoop ? "YES" : "NO");
				}

				for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue : stage.ProductCues)
				{
					if (VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE == cue.eScalePolicy)
					{
						const BOSS_ACTOR_ENTRY* const pValtanActor = CActorCatalog::Find_Boss("BOSS_VALTAN");

						// 판단 2. pValtanActor의 참조를 얻은 경우에만 멤버 presentationScale에 접근한다.
						if (nullptr != pValtanActor)
						{
							ImGui::BulletText(
								"Effect %s | asset %s | anchor %s | %s/%s | repeat %s | scale OWNER %.2fx",
								cue.strBindingId.c_str(),
								cue.strEffectAssetId.c_str(),
								cue.strAnchorSlotId.c_str(),
								cue.strFollowPolicy.c_str(),
								cue.strStopPolicy.c_str(),
								cue.strRepeatPolicy.c_str(),
								pValtanActor->presentationScale);
						}
						else
						{
							ImGui::BulletText(
								"Effect %s | asset %s | anchor %s | %s/%s | repeat %s | scale OWNER (BossCatalog unavailable)",
								cue.strBindingId.c_str(),
								cue.strEffectAssetId.c_str(),
								cue.strAnchorSlotId.c_str(),
								cue.strFollowPolicy.c_str(),
								cue.strStopPolicy.c_str(),
								cue.strRepeatPolicy.c_str());
						}
					}
					else
					{
						const char* const scaleSpace =
							VALTAN_PATTERN_EFFECT_SCALE_POLICY::ARENA_ABSOLUTE == cue.eScalePolicy ? "ARENA" : "WORLD";

						ImGui::BulletText(
							"Effect %s | asset %s | anchor %s | %s/%s | repeat %s | scale %s [%.2f, %.2f, %.2f]",
							cue.strBindingId.c_str(),
							cue.strEffectAssetId.c_str(),
							cue.strAnchorSlotId.c_str(),
							cue.strFollowPolicy.c_str(),
							cue.strStopPolicy.c_str(),
							cue.strRepeatPolicy.c_str(),
							scaleSpace,
							cue.vWorldScale.x,
							cue.vWorldScale.y,
							cue.vWorldScale.z);
					}
				}

				for (const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& object : stage.CombatObjectEffects)
				{
					ImGui::BulletText(
						"Combat-object presentation %s | visual %s | Effect %s",
						object.strCombatObjectArchetypeId.c_str(),
						object.strClientVisualId.c_str(),
						object.strEffectAssetId.c_str());
				}

				if (!stage.IndependentEffectIds.empty())
				{
					for (const string& independentId : stage.IndependentEffectIds)
					{
						ImGui::BulletText("Independent presentation %s", independentId.c_str());
					}
				}

				ImGui::TreePop();
			}

			ImGui::PopID();
		}
	}

	ImGui::PopID();
	ImGui::PopID();
}

// 현재 도구 창에 “Valtan source ownership and strict join” 항목을 구성해 표시한다.
void CBalanceTool::RenderValtanSourceJoinStatus() const
{
	const char* state = "INVALID";
	ImVec4 color{1.f, 0.45f, 0.3f, 1.f};

	// 판단 1. 서버 판정 원본과 연출 원본이 모두 있어도 패턴·단계·행동 ID가 결합 검증을 통과해야 편집기가 녹색으로
	// 표시한다. 각 원본의 리비전도 함께 보여 어느 쪽이 달라졌는지 확인할 수 있다.
	switch (m_valtanSourceJoin.state)
	{
	case VALTAN_SOURCE_JOIN_STATE::SPLIT_SOURCE_INCOMPLETE:
		state = "SPLIT SOURCE INCOMPLETE";
		break;
	case VALTAN_SOURCE_JOIN_STATE::SPLIT_SOURCE_UNVERIFIED:
		state = "SPLIT SOURCE UNVERIFIED";
		color = ImVec4(1.f, 0.75f, 0.25f, 1.f);
		break;
	case VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED:
		state = "JOINED / VALIDATED";
		color = ImVec4(0.4f, 1.f, 0.4f, 1.f);
		break;
	case VALTAN_SOURCE_JOIN_STATE::END:
	default:
		break;
	}

	const auto shortRevision = [](const string& revision)
	{
		return revision.empty() ? string("NONE") : revision.substr(0u, 12u);
	};

	ImGui::SeparatorText("Valtan source ownership and strict join");
	ImGui::TextWrapped("Server Gameplay canonical (editable here): %s", m_valtanSourceJoin.gameplaySourcePath.c_str());
	ImGui::TextDisabled("Gameplay source revision: %s", shortRevision(m_valtanSourceJoin.gameplayRevision).c_str());
	ImGui::TextWrapped(
		"Pattern Presentation canonical (read-only here; edit in Animation/Effect Tool): %s",
		m_valtanSourceJoin.presentationSourcePath.c_str());
	ImGui::TextDisabled(
		"Presentation source revision: %s",
		shortRevision(m_valtanSourceJoin.presentationRevision).c_str());
	ImGui::TextColored(
		color,
		"Join status: %s | joined revision: %s",
		state,
		shortRevision(m_valtanSourceJoin.joinedRevision).c_str());

	if (!m_valtanSourceJoin.diagnostic.empty())
	{
		ImGui::TextWrapped("Join diagnostic: %s", m_valtanSourceJoin.diagnostic.c_str());
	}

	ImGui::TextDisabled(
		"Join key: patternId + stageId + actionId. Product Encounter/bindings/cues are generated verification outputs, not editable sources.");
}

// 화면의 “Enabled” 값을 바꾸면 MarkDirty를 호출해 편집 명령을 적용한다.
void CBalanceTool::RenderValtanPatternAuthoring()
{
	RenderValtanSourceJoinStatus();
	ImGui::TextWrapped("%s", m_valtanPatternStatus.c_str());
	ImGui::TextDisabled(
		"Balance Tool edits only the Server Gameplay lane. Animation occurrences, Effect cues, and camera references remain presentation-owned and read-only in this panel.");

	const bool_t bAuthoringAdmitted =
		VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED == m_valtanSourceJoin.state && !m_valtanSourceRevision.empty();

	if (!bAuthoringAdmitted)
	{
		ImGui::TextColored(
			ImVec4(1.f, 0.75f, 0.25f, 1.f),
			"STALE PRESERVED / READ ONLY: reload an exact joined source revision before mutation.");
	}

	ImGui::BeginDisabled(!bAuthoringAdmitted);

	// 판단 1. ‘Phase and selection structure’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::TreeNode("Phase and selection structure"))
	{
		for (const VALTAN_PHASE_VIEW& phase : m_valtanPatternTree.Phases)
		{
			ImGui::BulletText(
				"Phase %u | bars %d..%d | gate %s @ %d | gimmicks %zu | rotation refs %zu",
				phase.iPhaseNumber,
				phase.iBandTopHealthBar,
				phase.iBandBottomHealthBar,
				phase.strGatePatternId.empty() ? "NONE" : phase.strGatePatternId.c_str(),
				phase.iGateTriggerHealthBar,
				phase.GimmickIndices.size(),
				phase.RotationIndices.size());
		}

		ImGui::TreePop();
	}

	ImGui::SeparatorText("Managed selection windows (next Server decision)");

	for (size_t windowIndex = 0u; windowIndex < m_valtanPatternTree.SelectionWindows.size(); ++windowIndex)
	{
		VALTAN_SELECTION_WINDOW_VIEW& window = m_valtanPatternTree.SelectionWindows[windowIndex];
		auto selectionSet = std::find_if(
			m_valtanPatternTree.SelectionSets.begin(),
			m_valtanPatternTree.SelectionSets.end(),
			[&window](const VALTAN_SELECTION_SET_VIEW& candidate)
			{
				return candidate.strSelectionSetId == window.strSelectionSetId;
			});

		if (m_valtanPatternTree.SelectionSets.end() == selectionSet)
		{
			continue;
		}

		ImGui::PushID(static_cast<int>(windowIndex));

		const string label = window.strWindowId + "##selection-window";

		if (ImGui::TreeNode(label.c_str()))
		{
			ImGui::TextWrapped(
				"Phase %u | bars [%u..%u) | set %s | Product %s",
				window.iGameplayPhase,
				window.iMaximumHealthBarInclusive,
				window.iMinimumHealthBarExclusive,
				window.strSelectionSetId.c_str(),
				window.strCompatibilityRotationId.c_str());

			if ("ORDERED_LOOP" == selectionSet->strMode)
			{
				ImGui::TextUnformatted("Repeat in this order after each health mechanic:");

				for (size_t step = 0u; step < selectionSet->PatternIds.size(); ++step)
				{
					ImGui::BulletText("%zu. %s", step + 1u, selectionSet->PatternIds[step].c_str());
				}
			}

			uint64_t enabledWeight = 0u;
			size_t enabledCount = 0u;

			for (const VALTAN_SELECTION_CANDIDATE_VIEW& candidate : selectionSet->Candidates)
			{
				if (candidate.bEnabled)
				{
					enabledWeight += candidate.iWeight;
					++enabledCount;
				}
			}

			for (size_t candidateIndex = 0u; candidateIndex < selectionSet->Candidates.size(); ++candidateIndex)
			{
				VALTAN_SELECTION_CANDIDATE_VIEW& candidate = selectionSet->Candidates[candidateIndex];
				ImGui::PushID(static_cast<int>(candidateIndex));
				ImGui::TextUnformatted(candidate.strPatternId.c_str());
				ImGui::SameLine();

				const bool_t blockLastDisable = candidate.bEnabled && 1u == enabledCount;
				ImGui::BeginDisabled(blockLastDisable);

				if (ImGui::Checkbox("Enabled", &candidate.bEnabled))
				{
					MarkDirty(true);
				}

				ImGui::EndDisabled();
				MarkDirty(Edit_U32("Weight", candidate.iWeight, 1u, 100000u));
				ImGui::TextDisabled(
					"Enabled share %.2f%%",
					candidate.bEnabled && enabledWeight > 0u
						? 100.0 * candidate.iWeight / static_cast<double>(enabledWeight)
						: 0.0);
				ImGui::PopID();
			}

			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::SeparatorText("Managed health mechanics (next crossing evaluation)");
	uint32_t maximumHealthBars = 1000u;
	const auto valtanBoss = std::find_if(
		m_bosses.begin(),
		m_bosses.end(),
		[](const BOSS_EDIT& boss)
		{
			return "BOSS_VALTAN" == boss.archetypeId;
		});

	if (m_bosses.end() != valtanBoss)
	{
		maximumHealthBars = valtanBoss->maximumHealthBars;
	}

	for (size_t mechanicIndex = 0u; mechanicIndex < m_valtanPatternTree.Mechanics.size(); ++mechanicIndex)
	{
		VALTAN_MECHANIC_VIEW& mechanic = m_valtanPatternTree.Mechanics[mechanicIndex];
		ImGui::PushID(static_cast<int>(mechanicIndex));
		ImGui::TextWrapped(
			"%s | %s | %s",
			mechanic.strMechanicId.c_str(),
			mechanic.strPatternId.c_str(),
			mechanic.strTriggerKind.c_str());

		const bool phaseBoundaryLocked = "VALTAN_ARENA_BREAK_109" == mechanic.strPatternId;
		ImGui::BeginDisabled(phaseBoundaryLocked);

		const bool barChanged = Edit_U32("Health bar", mechanic.iHealthBar, 1u, maximumHealthBars);
		ImGui::EndDisabled();

		if (phaseBoundaryLocked)
		{
			ImGui::TextDisabled(
				"Phase boundary health is read-only until windows and legacy rotation topology can change atomically.");
		}

		const bool orderChanged = Edit_U32("Same-bar trigger order", mechanic.iTriggerOrder, 1u, 100000u);

		if (barChanged || orderChanged)
		{
			if (VALTAN_PATTERN_VIEW* pattern = Find_ValtanPattern(m_valtanPatternTree, mechanic.strPatternId))
			{
				pattern->iTriggerHealthBar = static_cast<int32_t>(mechanic.iHealthBar);
				pattern->iTriggerOrder = mechanic.iTriggerOrder;
			}

			MarkDirty(true);
		}

		ImGui::TextDisabled(
			"Health descending is primary; order breaks same-bar ties. %s",
			mechanic.bOncePerEncounter ? "Once per encounter" : "REARMABLE");
		ImGui::PopID();
	}

	if (!m_valtanPatternTree.LegacyRotations.empty())
	{
		ImGui::SeparatorText("Post-109 legacy rotations (read-only)");
		ImGui::TextDisabled(
			"These rows preserve Product order/duplicates but have no promoted stable selection-set IDs yet.");

		for (const VALTAN_LEGACY_ROTATION_VIEW& rotation : m_valtanPatternTree.LegacyRotations)
		{
			ImGui::BulletText(
				"%s | bars %u..%u | %s",
				rotation.strRotationId.c_str(),
				rotation.iFromHealthBar,
				rotation.iToHealthBar,
				Client::Get_ValtanPatternModeLabel(rotation.strSelectionMode));

			for (size_t patternIndex = 0u; patternIndex < rotation.PatternIds.size(); ++patternIndex)
			{
				ImGui::TextDisabled("  %zu. %s", patternIndex + 1u, rotation.PatternIds[patternIndex].c_str());
			}
		}
	}

	ImGui::SeparatorText("Managed mechanics");

	for (size_t index = 0u; index < m_valtanPatternTree.Gimmicks.size(); ++index)
	{
		if (!m_valtanPatternTree.Gimmicks[index].bAuthoringMasterManaged)
		{
			continue;
		}

		RenderValtanManagedPattern(m_valtanPatternTree.Gimmicks[index], "MECHANIC", index);
	}

	ImGui::SeparatorText("Managed manual Server tests");

	for (size_t index = 0u; index < m_valtanPatternTree.Rotation.size(); ++index)
	{
		VALTAN_PATTERN_VIEW& pattern = m_valtanPatternTree.Rotation[index];

		if (!pattern.bAuthoringMasterManaged || !pattern.bManualServerTest)
		{
			continue;
		}

		RenderValtanManagedPattern(pattern, "MANUAL TEST", index);
	}

	ImGui::SeparatorText("Managed rotation");

	for (size_t index = 0u; index < m_valtanPatternTree.Rotation.size(); ++index)
	{
		VALTAN_PATTERN_VIEW& pattern = m_valtanPatternTree.Rotation[index];

		if (!pattern.bAuthoringMasterManaged || pattern.bManualServerTest)
		{
			continue;
		}

		RenderValtanManagedPattern(pattern, "ROTATION", index);
	}

	ImGui::SeparatorText("Independent presentation");

	for (const VALTAN_INDEPENDENT_EFFECT_VIEW& effect : m_valtanPatternTree.IndependentEffects)
	{
		ImGui::BulletText(
			"%s | %s | owner %s/%s | Effect %s | combat object %s",
			effect.strIndependentEffectId.c_str(),
			effect.strOwnership.c_str(),
			effect.strOwnerPatternId.c_str(),
			effect.strOwnerStageId.c_str(),
			effect.strEffectAssetId.c_str(),
			effect.strCombatObjectArchetypeId.c_str());
	}

	ImGui::SeparatorText("Legacy Product patterns (read-only until Promote)");

	for (size_t index = 0u; index < m_legacyPatterns.size(); ++index)
	{
		const LEGACY_PATTERN_SUMMARY& pattern = m_legacyPatterns[index];
		ImGui::PushID(static_cast<int>(index));

		const string label = pattern.displayName + "##legacy." + pattern.patternId;

		if (ImGui::TreeNode(label.c_str()))
		{
			ImGui::TextWrapped(
				"%s | action %s | %s/%s | weight %u | stages %u",
				pattern.patternId.c_str(),
				pattern.actionId.c_str(),
				pattern.selectionMode.c_str(),
				pattern.phaseRequirement.c_str(),
				pattern.selectionWeight,
				pattern.stageCount);
			ImGui::TextDisabled("Read-only legacy row. Use Valtan Boss Tool or Effect Tool for Server replay.");
			ImGui::TreePop();
		}

		ImGui::PopID();
	}

	ImGui::EndDisabled();
}

// 호출 위치 · CBalanceTool::RenderLiveVerification
// 화면의 “Refresh decision trace” 항목의 입력 분기에서 RequestValtanDecisionTrace를 호출해 편집 명령을 적용한다.
void CBalanceTool::RenderValtanDecisionTrace(const uint32_t serverTick)
{
	const bool valtanView =
		!m_showPlayers && !m_bosses.empty() && m_bosses[m_selectedBoss].archetypeId == "BOSS_VALTAN";

	if (!valtanView)
	{
		return;
	}

	RequestValtanDecisionTrace(serverTick, false, nullptr);
	CNetworkManager& network = CNetworkManager::Get();

	const CNetworkManager::VALTAN_DECISION_TRACE_CLIENT_STATE& state = network.Get_ValtanDecisionTraceState();
	ImGui::SeparatorText("Server decision trace");

	// 판단 1. ‘Refresh decision trace’에 선택 입력이 들어온 프레임에만 RequestValtanDecisionTrace을 호출한다.
	if (ImGui::Button("Refresh decision trace"))
	{
		string status;

		RequestValtanDecisionTrace(serverTick, true, &status);
		m_status = std::move(status);
	}

	ImGui::SameLine();

	if (state.isQueryPending)
	{
		ImGui::TextDisabled("QUERY PENDING #%u", state.iSubmittedRequestSequence);
	}
	else if (state.hasLatestResponse)
	{
		ImGui::TextDisabled(
			"%s #%u",
			Describe_ValtanDecisionQueryResult(state.eLatestResponse),
			state.iLatestResponseRequestSequence);
	}
	else
	{
		ImGui::TextDisabled("NO SERVER RESPONSE");
	}

	if (!state.hasLatestTrace)
	{
		ImGui::TextWrapped(
			"No Server-authored selector trace is available. Release builds answer this known query with a typed rejection.");
		return;
	}

	const LostArk::Shared::VALTAN_DECISION_TRACE_WIRE& trace = state.LatestTrace;
	const string revision = LostArk::Shared::Format_GameplayDataRevision(state.LatestDefinitionRevision);
	ImGui::Text(
		"Trace %llu | tick %u | definition %.12s",
		static_cast<unsigned long long>(trace.iTraceSequence),
		trace.iServerTick,
		revision.empty() ? "NONE" : revision.c_str());
	ImGui::Text(
		"Decision %s -> %s",
		Describe_ValtanDecisionSource(trace.eSource),
		Describe_ValtanDecisionResult(trace.eResult));
	ImGui::TextWrapped(
		"Selected %s | pending %s (%s)",
		trace.strSelectedPatternId.empty() ? "-" : trace.strSelectedPatternId.c_str(),
		trace.strPendingPatternId.empty() ? "-" : trace.strPendingPatternId.c_str(),
		Describe_ValtanDecisionSource(trace.ePendingSource));
	ImGui::TextWrapped(
		"Rotation %s step %u | pattern sequence %u -> %u",
		trace.strRotationId.empty() ? "-" : trace.strRotationId.c_str(),
		trace.iRotationStepIndex,
		trace.iPatternSequenceBeforeDecision,
		trace.iExpectedPatternSequence);
	ImGui::Text(
		"HP %llu / %llu | bar %u | phase %u",
		static_cast<unsigned long long>(trace.iCurrentHp),
		static_cast<unsigned long long>(trace.iMaximumHp),
		trace.iHealthBar,
		static_cast<unsigned int>(trace.iGameplayPhase));
	ImGui::Text(
		"Target %u | distance %.2f | intro %s",
		trace.iTargetNetEntityId,
		trace.fTargetDistance,
		trace.isIntroPatternConsumed ? "CONSUMED" : "PENDING");
	ImGui::Text(
		"RNG ticket %llu / total %llu",
		static_cast<unsigned long long>(trace.iRandomTicket),
		static_cast<unsigned long long>(trace.iTotalWeight));
	ImGui::TextDisabled(
		"raw %016llx | mixed %016llx",
		static_cast<unsigned long long>(trace.iRawRandomInput),
		static_cast<unsigned long long>(trace.iMixedRandomValue));

	if (trace.isMaximumConsecutiveRelaxed)
	{
		ImGui::TextDisabled("Soft repeat cap relaxed: every otherwise eligible candidate was blocked.");
	}

	if (trace.areCandidatesTruncated)
	{
		ImGui::TextDisabled("Candidate list truncated by the Server trace bound.");
	}

	constexpr ImGuiTableFlags TABLE_FLAGS = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX |
											ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit;

	// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##ValtanDecisionCandidates", 7, TABLE_FLAGS, ImVec2(0.f, 240.f), 900.f))
	{
		ImGui::TableSetupColumn("Pattern", ImGuiTableColumnFlags_WidthFixed, 170.f);
		ImGui::TableSetupColumn("Pick", ImGuiTableColumnFlags_WidthFixed, 38.f);
		ImGui::TableSetupColumn("Exclusion", ImGuiTableColumnFlags_WidthFixed, 250.f);
		ImGui::TableSetupColumn("Auth / Eff", ImGuiTableColumnFlags_WidthFixed, 82.f);
		ImGui::TableSetupColumn("Effective %", ImGuiTableColumnFlags_WidthFixed, 80.f);
		ImGui::TableSetupColumn("Ticket interval", ImGuiTableColumnFlags_WidthFixed, 130.f);
		ImGui::TableSetupColumn("Cooldown / Repeat", ImGuiTableColumnFlags_WidthFixed, 140.f);
		ImGui::TableHeadersRow();

		for (const LostArk::Shared::VALTAN_DECISION_TRACE_CANDIDATE_WIRE& candidate : trace.Candidates)
		{
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::TextUnformatted(candidate.strPatternId.c_str());
			ImGui::TableSetColumnIndex(1);
			ImGui::TextUnformatted(candidate.isSelected ? "YES" : "-");
			ImGui::TableSetColumnIndex(2);

			const string exclusions = Describe_ValtanDecisionExclusions(candidate.iExclusionMask);
			ImGui::TextUnformatted(exclusions.c_str());
			ImGui::TableSetColumnIndex(3);
			ImGui::Text("%u / %u", candidate.iAuthoredWeight, candidate.iEffectiveWeight);
			ImGui::TableSetColumnIndex(4);

			if (0u == trace.iTotalWeight)
			{
				ImGui::TextUnformatted("-");
			}
			else
			{
				ImGui::Text(
					"%.2f%%",
					static_cast<double>(candidate.iEffectiveWeight) * 100.0 / static_cast<double>(trace.iTotalWeight));
			}

			ImGui::TableSetColumnIndex(5);

			if (0u == candidate.iEffectiveWeight)
			{
				ImGui::TextUnformatted("-");
			}
			else
			{
				ImGui::Text(
					"[%llu, %llu)",
					static_cast<unsigned long long>(candidate.iWeightBeginInclusive),
					static_cast<unsigned long long>(candidate.iWeightEndExclusive));
			}

			ImGui::TableSetColumnIndex(6);

			if (0u == candidate.iMaximumConsecutiveUses)
			{
				ImGui::Text("%u ticks / %u / INF", candidate.iCooldownRemainingTicks, candidate.iConsecutiveUses);
			}
			else
			{
				ImGui::Text(
					"%u ticks / %u / %u",
					candidate.iCooldownRemainingTicks,
					candidate.iConsecutiveUses,
					candidate.iMaximumConsecutiveUses);
			}
		}

		ImGui::EndTable();
	}
}

// 호출 위치 · CBalanceTool::RenderValtanDecisionTrace
// serverTick 값을 m_valtanDecisionLastQueryServerTick에 기록한다. network가 관리하는 상태의 조회를 Get_ValtanDecisionTraceState에 맡긴다.
bool CBalanceTool::RequestValtanDecisionTrace(const uint32_t serverTick, const bool force, string* status)
{
	const bool valtanView =
		!m_showPlayers && !m_bosses.empty() && m_bosses[m_selectedBoss].archetypeId == "BOSS_VALTAN";
	const bool inValtanArena = ETOUI(LEVEL::VALTAN_ARENA) == CGameInstance::Get().Get_CurrentLevelID();

	CNetworkManager& network = CNetworkManager::Get();

	const CNetworkManager::VALTAN_DECISION_TRACE_CLIENT_STATE& state = network.Get_ValtanDecisionTraceState();

	// 판단 1. 연결이 없으면 명령을 보낼 세션도 없다. 패킷을 쓰거나 송신 큐에 넣기 전에 이 요청을 종료한다.
	if (!valtanView || !inValtanArena || !network.Is_Connected())
	{
		if (nullptr != status)
		{
			*status = "Server decision trace requires a connected Valtan Arena.";
		}

		return false;
	}

	if (state.isQueryPending)
	{
		if (nullptr != status)
		{
			*status = "A Server decision trace query is already pending.";
		}

		return false;
	}

	constexpr uint32_t POLL_INTERVAL_TICKS = 15u;

	if (!force && 0u != m_valtanDecisionLastQueryServerTick &&
		static_cast<uint32_t>(serverTick - m_valtanDecisionLastQueryServerTick) < POLL_INTERVAL_TICKS)
	{
		return false;
	}

	m_valtanDecisionTraceRequestSequence = (numeric_limits<uint32_t>::max)() == m_valtanDecisionTraceRequestSequence
											   ? 1u
											   : m_valtanDecisionTraceRequestSequence + 1u;

	const uint64_t afterTraceSequence = state.hasLatestTrace ? state.LatestTrace.iTraceSequence : 0u;

	if (!network.Send_ValtanDecisionTraceQuery(
			m_valtanDecisionTraceRequestSequence,
			"boss.valtan.center",
			afterTraceSequence))
	{
		if (nullptr != status)
		{
			*status = "Could not submit the typed Server decision trace query.";
		}

		return false;
	}

	m_valtanDecisionLastQueryServerTick = serverTick;

	if (nullptr != status)
	{
		*status = "Server decision trace query submitted.";
	}

	return true;
}

// 현재 도구 창에 “Server snapshot”, “Boss live state”, “Damage events” 항목을 구성해 표시한다.
void CBalanceTool::RenderLiveVerification()
{
	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	const HUD_BOSS_STATE& boss = CCombatHUDViewModel::Get().Get_Boss();
	ImGui::TextUnformatted("Server snapshot");
	ImGui::Separator();

	if (player.isValid)
	{
		ImGui::Text("Player HP %u / %u", player.iCurrentHp, player.iMaximumHp);
		ImGui::Text("Resource %u / %u", player.iCurrentResource, player.iMaximumResource);
		ImGui::Text("Server tick %u", player.iServerTick);
		ImGui::Text("Combat ready: %s", player.isCombatReady ? "YES" : "PROTECTED");

		if (0u == player.iCurrentHp)
		{
			ImGui::TextDisabled("Revive is available in F1 -> Valtan Boss Tool.");
		}
	}
	else
	{
		ImGui::TextDisabled("No replicated player snapshot");
	}

	if (boss.isValid)
	{
		ImGui::SeparatorText("Boss live state");
		uint32_t currentHealthBar = 0u;

		// 판단 1. 서버 스냅샷의 현재 HP를 선택한 보스의 설정 줄 수로 환산한다. 남은 HP가 한 줄보다 작아도 1줄로
		// 보이도록 올림하고, 최대 HP나 줄 수 설정을 사용할 수 없으면 0줄로 둔다.
		if (!m_bosses.empty() && boss.iCurrentHp > 0u && boss.iMaximumHp > 0u)
		{
			const uint64_t scaled = static_cast<uint64_t>(boss.iCurrentHp) * m_bosses[m_selectedBoss].maximumHealthBars;
			currentHealthBar = static_cast<uint32_t>((scaled + boss.iMaximumHp - 1u) / boss.iMaximumHp);
		}

		ImGui::Text(
			"%s  HP %llu / %llu | bars %u / %u",
			boss.strDisplayName.c_str(),
			static_cast<unsigned long long>(boss.iCurrentHp),
			static_cast<unsigned long long>(boss.iMaximumHp),
			currentHealthBar,
			m_bosses.empty() ? 0u : m_bosses[m_selectedBoss].maximumHealthBars);
		ImGui::Text(
			"Phase %u | pattern %s",
			boss.iPhase,
			boss.strPatternId.empty() ? "IDLE" : boss.strPatternId.c_str());
		ImGui::Text(
			"Sequence %u | stage %u | action %s",
			boss.iPatternSequence,
			boss.iPatternStageIndex,
			boss.strActionId.empty() ? "-" : boss.strActionId.c_str());

		if (const VALTAN_PATTERN_VIEW* selected = Find_ValtanPattern(m_valtanPatternTree, boss.strPatternId);
			nullptr != selected && selected->bAuthoringMasterManaged)
		{
			ImGui::Text(
				"Selected managed pattern: %s (%s)",
				selected->strDisplayName.c_str(),
				Client::Get_ValtanPatternModeLabel(selected->strSelectionMode));
		}
		else
		{
			const auto legacy = std::find_if(
				m_legacyPatterns.begin(),
				m_legacyPatterns.end(),
				[&boss](const LEGACY_PATTERN_SUMMARY& pattern)
				{
					return pattern.patternId == boss.strPatternId;
				});

			if (m_legacyPatterns.end() != legacy)
			{
				ImGui::Text(
					"Selected legacy pattern: %s (%s)",
					legacy->displayName.c_str(),
					legacy->selectionMode.c_str());
			}
		}
	}
	else
	{
		ImGui::TextDisabled("No replicated boss snapshot");
	}

	RenderValtanDecisionTrace(player.iServerTick);
	ImGui::SeparatorText("Damage events");

	const auto& events = CCombatHUDViewModel::Get().Get_DamageEvents();

	const size_t begin = events.size() > 16u ? events.size() - 16u : 0u;

	for (size_t index = events.size(); index > begin; --index)
	{
		const HUD_DAMAGE_EVENT& event = events[index - 1u];
		ImGui::Text(
			"t%u %s %llu -> entity %u",
			event.iServerTick,
			event.Event.isOutgoing ? "OUT" : "IN",
			static_cast<unsigned long long>(event.Event.iAmount),
			event.Event.iTargetNetEntityId);
	}

	if (events.empty())
	{
		ImGui::TextDisabled("Use a server-approved skill or let Valtan hit a player.");
	}

	ImGui::SeparatorText("Apply policy");
	ImGui::TextWrapped(
		"Save is the only author action. Internally it validates stable-ID joins, persists authoring, builds Product data, then requests a fail-closed live update when supported. A failed stage preserves the active runtime and reports the exact stopping point.");
}

NS_END
#endif

NS_BEGIN(Client)
// 구형 패턴 보존용 문자열을 만든다. 이동을 생략한 행에 빈 객체를 추가하면 다음 읽기에서 착지점과 시간이 누락된 행이 된다.
void CBalanceTool::Write_LegacyServerMotion(std::ostream& encounter, const SERVER_MOTION_EDIT& motion)
{
	encounter << ",\n      \"serverMotion\": {\n"
			  << "        \"kind\": " << Quote(motion.kind) << ",\n        \"anchorId\": " << Quote(motion.anchorId)
			  << ",\n        \"landingPosition\": [" << Format_JsonNumber(motion.landingX) << ", "
			  << Format_JsonNumber(motion.landingY) << ", " << Format_JsonNumber(motion.landingZ)
			  << "],\n        \"apexHeight\": " << Format_JsonNumber(motion.apexHeight)
			  << ",\n        \"travelStageId\": " << Quote(motion.travelStageId)
			  << ",\n        \"takeoffStartMs\": " << motion.takeoffStartMs
			  << ",\n        \"takeoffEndMs\": " << motion.takeoffEndMs
			  << ",\n        \"travelStartMs\": " << motion.travelStartMs
			  << ",\n        \"travelEndMs\": " << motion.travelEndMs << "\n      }";
}

// Read_LegacyPatternStage가 읽는 순서에 맞춘다. 피해율은 별도 문서가 소유하므로 이곳에는 참조 ID만 기록한다.
void CBalanceTool::Write_LegacyPatternStage(std::ostream& encounter, const PATTERN_STAGE_EDIT& stage)
{
	encounter << "        { \"stageId\": " << Quote(stage.stageId) << ", \"actionId\": " << Quote(stage.actionId)
			  << ", \"stageKind\": " << Quote(stage.stageKind) << ", \"durationMs\": " << stage.durationMs
			  << ", \"hitShape\": " << Quote(stage.hitShape)
			  << ", \"hitOuterRadius\": " << Format_JsonNumber(stage.hitOuterRadius)
			  << ", \"hitInnerRadius\": " << Format_JsonNumber(stage.hitInnerRadius)
			  << ", \"hitAngleDegrees\": " << Format_JsonNumber(stage.hitAngleDegrees)
			  << ", \"hitLength\": " << Format_JsonNumber(stage.hitLength)
			  << ", \"hitHalfWidth\": " << Format_JsonNumber(stage.hitHalfWidth) << ", \"hitCount\": " << stage.hitCount
			  << ", \"hitIntervalMs\": " << stage.hitIntervalMs << ", \"hitDelayMs\": " << stage.hitDelayMs
			  << ", \"serverDamageProfileId\": " << Quote(stage.damageProfileId)
			  << ", \"pushRangeM\": " << Format_JsonNumber(stage.pushRangeM) << ", \"pushMs\": " << stage.pushMs
			  << ", \"knockdown\": " << (stage.knockdown ? "true" : "false") << ", \"downMs\": " << stage.downMs
			  << " }";
}

// 한 패턴의 본문만 쓴다. 바깥 배열에서 필요한 쉼표와 개행은 Save가 붙인다.
void CBalanceTool::Write_LegacyPattern(std::ostream& encounter, const PATTERN_EDIT& pattern)
{
	encounter << "    {\n      \"patternId\": " << Quote(pattern.patternId)
			  << ",\n      \"displayName\": " << Quote(pattern.displayName)
			  << ",\n      \"actionId\": " << Quote(pattern.actionId) << ",\n      \"sourceActionIds\": [";

	for (size_t sourceIndex = 0; sourceIndex < pattern.sourceActionIds.size(); ++sourceIndex)
	{
		if (sourceIndex > 0u)
		{
			encounter << ", ";
		}

		encounter << pattern.sourceActionIds[sourceIndex];
	}

	// 선택 방식이 달라도 같은 키를 유지한다. 쓰지 않는 조건은 Is_ValidPatternSelection에서 0인지 확인했다.
	encounter << "],\n      \"selectionMode\": " << Quote(pattern.selectionMode)
			  << ",\n      \"minimumHealthBar\": " << pattern.minimumHealthBar
			  << ",\n      \"maximumHealthBar\": " << pattern.maximumHealthBar
			  << ",\n      \"triggerHealthBar\": " << pattern.triggerHealthBar
			  << ",\n      \"triggerOrder\": " << pattern.triggerOrder
			  << ",\n      \"armorRequirement\": " << Quote(pattern.armorRequirement)
			  << ",\n      \"phaseRequirement\": " << Quote(pattern.phaseRequirement)
			  << ",\n      \"invulnerableWhileRunning\": " << (pattern.invulnerableWhileRunning ? "true" : "false")
			  << ",\n      \"selectionWeight\": " << pattern.selectionWeight
			  << ",\n      \"maximumConsecutiveUses\": " << pattern.maximumConsecutiveUses
			  << ",\n      \"minimumRange\": " << Format_JsonNumber(pattern.minimumRange)
			  << ",\n      \"maximumRange\": " << Format_JsonNumber(pattern.maximumRange);

	// 판단 1. 이동이 있는 행만 serverMotion 키를 쓴다. 단계 ID는 이 이동의 시간 범위를 다시 찾는 데 쓰인다.
	if (pattern.serverMotion.enabled)
	{
		Write_LegacyServerMotion(encounter, pattern.serverMotion);
	}

	encounter << ",\n      \"stages\": [\n";

	for (size_t stageIndex = 0; stageIndex < pattern.stages.size(); ++stageIndex)
	{
		Write_LegacyPatternStage(encounter, pattern.stages[stageIndex]);
		encounter << (stageIndex + 1u == pattern.stages.size() ? "\n" : ",\n");
	}

	encounter << "      ]\n    }";
}

// 구형 v3 문서의 문자열을 readOnlyCapture로 돌려주는 경로다. 현재 발탄 v4를 이 형식으로 덮어쓰지 않도록
// 파일 저장 요청은 입구에서 차단한다. 실제 발탄 저장은 Begin_ValtanCompositionSave가 시작한다.
bool CBalanceTool::Save(SERIALIZED_DRAFT_DOCUMENTS* const readOnlyCapture)
{
	if (nullptr == readOnlyCapture)
	{
		m_status = "Save blocked: this legacy serializer would rewrite generated "
				   "ValtanEncounter v4 and omit owned Boss/Pattern fields. Use the "
				   "lossless Valtan authoring transaction after it validates.";
		return false;
	}

	if (nullptr == readOnlyCapture && !m_dirty)
	{
		m_status = "No balance changes to save; authoring bytes were left untouched.";
		return true;
	}

	string status;

	if (!ValidateDraft(status))
	{
		m_status = status;
		return false;
	}

	ostringstream players;
	players << "{\n  \"schema\": \"lostark.player-profiles\",\n  \"formatVersion\": 2,\n  \"players\": [\n";

	for (size_t i = 0; i < m_players.size(); ++i)
	{
		const PLAYER_EDIT& p = m_players[i];
		players << "    {\n      \"characterClass\": " << Quote(p.characterClass)
				<< ",\n      \"maximumHp\": " << p.maximumHp << ",\n      \"maximumResource\": " << p.maximumResource
				<< ",\n      \"resourceRegenPerSecond\": " << p.resourceRegenPerSecond
				<< ",\n      \"attackPower\": " << p.attackPower << ",\n      \"defense\": " << p.defense
				<< ",\n      \"moveSpeed\": " << Format_JsonNumber(p.moveSpeed)
				<< ",\n      \"defenseStanceMoveSpeedScale\": " << Format_JsonNumber(p.defenseStanceMoveSpeedScale)
				<< ",\n      \"maximumIdentity\": " << p.maximumIdentity
				<< ",\n      \"identityRegenPerSecond\": " << p.identityRegenPerSecond
				<< ",\n      \"identityDrainPerSecond\": " << p.identityDrainPerSecond
				<< ",\n      \"identityStanceSwitchCost\": " << p.identityStanceSwitchCost
				<< ",\n      \"identityCyclic\": " << p.identityCyclic
				<< ",\n      \"defaultStance\": " << Quote(p.defaultStance) << "\n    }"
				<< (i + 1u == m_players.size() ? "\n" : ",\n");
	}

	players << "  ]\n}\n";

	ostringstream damage;
	damage << "{\n  \"schema\": \"lostark.damage-profiles\",\n  \"formatVersion\": 2,\n  \"profiles\": [\n";

	for (size_t i = 0; i < m_damageProfiles.size(); ++i)
	{
		const DAMAGE_EDIT& p = m_damageProfiles[i];
		damage << "    { \"damageProfileId\": " << Quote(p.damageProfileId)
			   << ", \"damageRatePercent\": " << p.damageRatePercent << " }"
			   << (i + 1u == m_damageProfiles.size() ? "\n" : ",\n");
	}

	damage << "  ]\n}\n";

	ostringstream skills;
	skills << "{\n  \"schema\": \"lostark.player-skills\",\n  \"formatVersion\": 3,\n  \"skills\": [\n";

	for (size_t i = 0; i < m_skills.size(); ++i)
	{
		const SKILL_EDIT& s = m_skills[i];
		skills << "    {\n      \"skillId\": " << s.skillId << ",\n      \"staggerDamage\": " << s.staggerDamage
			   << ",\n      \"partDamage\": " << s.partDamage << ",\n      \"counterPower\": " << s.counterPower
			   << ",\n      \"characterClass\": " << Quote(s.characterClass)
			   << ",\n      \"inputSlot\": " << Quote(s.inputSlot)
			   << ",\n      \"displayName\": " << Quote(s.displayName) << ",\n      \"actionId\": " << Quote(s.actionId)
			   << ",\n      \"skillKind\": " << Quote(s.skillKind) << ",\n      \"cooldownMs\": " << s.cooldownMs
			   << ",\n      \"actionDurationMs\": " << s.actionDurationMs << ",\n      \"hitTimeMs\": " << s.hitTimeMs
			   << ",\n      \"resourceCost\": " << s.resourceCost << ",\n      \"identityCost\": " << s.identityCost
			   << ",\n      \"movementDistance\": " << Format_JsonNumber(s.movementDistance)
			   << ",\n      \"maximumRange\": " << Format_JsonNumber(s.maximumRange)
			   << ",\n      \"serverDamageProfileId\": " << Quote(s.damageProfileId)
			   << ",\n      \"effectId\": " << Quote(s.effectId)
			   << ",\n      \"requiredStance\": " << Quote(s.requiredStance)
			   << ",\n      \"setsStance\": " << Quote(s.setsStance);

		if (s.rootMotionScale.has_value())
		{
			skills << ",\n      \"rootMotionScale\": " << Format_JsonNumber(*s.rootMotionScale);
		}

		skills << ",\n      \"comboStages\": [";

		if (!s.comboStages.empty())
		{
			skills << "\n";
		}

		for (size_t stageIndex = 0; stageIndex < s.comboStages.size(); ++stageIndex)
		{
			const COMBO_STAGE_EDIT& stage = s.comboStages[stageIndex];
			skills << "        { \"actionDurationMs\": " << stage.actionDurationMs
				   << ", \"hitTimeMs\": " << stage.hitTimeMs << ", \"comboAdvanceMs\": " << stage.comboAdvanceMs
				   << ", \"inputOpenMs\": " << stage.inputOpenMs << ", \"inputCloseMs\": " << stage.inputCloseMs << " }"
				   << (stageIndex + 1u == s.comboStages.size() ? "\n" : ",\n");
		}

		skills << "      ]\n    }" << (i + 1u == m_skills.size() ? "\n" : ",\n");
	}

	skills << "  ]\n}\n";

	ostringstream bosses;
	bosses << "{\n  \"schema\": \"lostark.boss-profiles\",\n  \"formatVersion\": 4,\n  \"bosses\": [\n";

	for (size_t i = 0; i < m_bosses.size(); ++i)
	{
		const BOSS_EDIT& b = m_bosses[i];
		bosses << "    {\n      \"archetypeId\": " << Quote(b.archetypeId)
			   << ",\n      \"encounterId\": " << Quote(b.encounterId)
			   << ",\n      \"displayName\": " << Quote(b.displayName) << ",\n      \"maximumHp\": " << b.maximumHp
			   << ",\n      \"maximumHealthBars\": " << b.maximumHealthBars
			   << ",\n      \"attackPower\": " << b.attackPower
			   << ",\n      \"collisionRadius\": " << Format_JsonNumber(b.collisionRadius)
			   << ",\n      \"engageDistance\": " << Format_JsonNumber(b.engageDistance)
			   << ",\n      \"moveSpeed\": " << Format_JsonNumber(b.moveSpeed)
			   << ",\n      \"phasePolicy\": { \"kind\": " << Quote(b.phasePolicyKind);

		if (b.phasePolicyKind == "HEALTH_PERCENT_THRESHOLD")
		{
			bosses << ", \"thresholdPercent\": " << b.phasePolicyThresholdPercent;
		}

		bosses << " }\n    }" << (i + 1u == m_bosses.size() ? "\n" : ",\n");
	}

	bosses << "  ]\n}\n";

	ostringstream encounter;
	encounter << "{\n  \"schema\": \"lostark.encounter-profile\",\n  \"formatVersion\": 3,"
			  << "\n  \"encounterId\": " << Quote(m_encounterId)
			  << ",\n  \"bossArchetypeId\": " << Quote(m_encounterBossArchetypeId)
			  << ",\n  \"authority\": " << Quote(m_encounterAuthority) << ",\n  \"fixedTickHz\": " << m_fixedTickHz
			  << ",\n  \"introPatternId\": " << Quote(m_encounterIntroPatternId) << ",\n  \"states\": [\n";

	for (size_t i = 0; i < m_encounterStates.size(); ++i)
	{
		const ENCOUNTER_STATE_EDIT& state = m_encounterStates[i];
		encounter << "    { \"id\": " << Quote(state.id) << ", \"actionId\": " << Quote(state.actionId)
				  << ", \"next\": " << (state.hasNext ? Quote(state.next) : "null") << " }"
				  << (i + 1u == m_encounterStates.size() ? "\n" : ",\n");
	}

	encounter << "  ],\n  \"patterns\": [\n";

	for (size_t i = 0; i < m_patterns.size(); ++i)
	{
		Write_LegacyPattern(encounter, m_patterns[i]);
		encounter << (i + 1u == m_patterns.size() ? "\n" : ",\n");
	}

	encounter << "  ]\n}\n";

	// 호출자가 요청한 문자열 다섯 개만 넘긴다. 파일 교체나 게시를 실행하지 않는다.
	if (nullptr != readOnlyCapture)
	{
		readOnlyCapture->players = players.str();
		readOnlyCapture->skills = skills.str();
		readOnlyCapture->damage = damage.str();
		readOnlyCapture->bosses = bosses.str();
		readOnlyCapture->encounter = encounter.str();
		return true;
	}

	// CBalanceTool::Save의 writes에서 relative, text를 함께 보관한다.
	struct WRITE final
	{
		std::filesystem::path relative;
		string text;
	};
	const vector<WRITE> writes{
		{L"Balance/PlayerProfiles.json", players.str()},
		{L"Balance/PlayerSkills.json", skills.str()},
		{L"Balance/DamageProfiles.json", damage.str()},
		{L"Balance/BossProfiles.json", bosses.str()},
		{L"Encounters/Valtan/ValtanEncounter.json", encounter.str()}};
	vector<std::filesystem::path> temporaries;
	vector<std::filesystem::path> backups;
	size_t promotedCount = 0u;
	const wstring suffix = L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());

	// 판단 2. temporaries에 넣을 값은 writes의 각 항목에서 가져온다.
	for (const WRITE& write : writes)
	{
		const std::filesystem::path destination = CProjectDataRoot::Resolve(write.relative);
		std::filesystem::path temporary = destination;
		temporary += L".balance.tmp" + suffix;

		// 판단 2-1. temporaries.push_back도 temporary를 사용하므로 먼저 ParseStagedJson의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (destination.empty() || !DurableWrite(temporary, write.text, status) || !Parse_StagedJson(temporary, status))
		{
			for (const auto& path : temporaries)
			{
				error_code error;
				std::filesystem::remove(path, error);
			}

			m_status = "Save failed before commit: " + status;
			return false;
		}

		temporaries.push_back(temporary);
	}

	for (size_t i = 0; i < writes.size(); ++i)
	{
		const std::filesystem::path destination = CProjectDataRoot::Resolve(writes[i].relative);
		std::filesystem::path backup = destination;
		backup += L".balance.rollback" + suffix;

		if (!CopyFileW(destination.c_str(), backup.c_str(), TRUE))
		{
			status = "Could not create balance rollback copy.";
			break;
		}

		backups.push_back(backup);

		if (!MoveFileExW(
				temporaries[i].c_str(),
				destination.c_str(),
				MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			status = "Could not promote balance staging file.";
			break;
		}

		++promotedCount;
	}

	if (promotedCount != writes.size())
	{
		for (size_t i = 0; i < backups.size(); ++i)
		{
			const std::filesystem::path destination = CProjectDataRoot::Resolve(writes[i].relative);

			MoveFileExW(backups[i].c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
		}

		for (const auto& path : temporaries)
		{
			error_code error;
			std::filesystem::remove(path, error);
		}

		m_status = "Save rolled back: " + status;
		return false;
	}

	const std::filesystem::path receipt =
		CProjectDataRoot::Resolve(L"Balance/Reference/Official/2026-08-05.balance-provenance.receipt.json");
	std::filesystem::path receiptBackup = receipt;
	receiptBackup += L".balance.rollback" + suffix;

	if (receipt.empty() || !CopyFileW(receipt.c_str(), receiptBackup.c_str(), TRUE))
	{
		for (size_t i = 0; i < backups.size(); ++i)
		{
			const std::filesystem::path destination = CProjectDataRoot::Resolve(writes[i].relative);

			MoveFileExW(backups[i].c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
		}

		m_status = "Save rolled back: could not protect the provenance receipt.";
		return false;
	}

	if (!RunPipeline(L"GameplayPipeline\\Update-BalanceProvenanceReceipt.ps1", L"", status) ||
		!RunPipeline(L"GameplayPipeline\\Publish-BalanceRuntimeSet.ps1", L"-Mode Validate", status))
	{
		for (size_t i = 0; i < backups.size(); ++i)
		{
			const std::filesystem::path destination = CProjectDataRoot::Resolve(writes[i].relative);

			MoveFileExW(backups[i].c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
		}

		MoveFileExW(receiptBackup.c_str(), receipt.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
		m_status = "Save rolled back after provenance/validation failure: " + status;
		return false;
	}

	for (const auto& path : backups)
	{
		error_code error;
		std::filesystem::remove(path, error);
	}

	{
		error_code error;
		std::filesystem::remove(receiptBackup, error);
	}
	m_dirty = false;
	m_status = "Saved authoring, synchronized changed fields to PROJECT_TUNED, and validated.";
	Reload();

	return true;
}

// ValidateDraft가 찾은 보스의 전체 체력 줄 수로 구형 패턴의 선택 조건을 확인한다.
// 일반 선택에 쓰는 범위·가중치와 특정 체력에서의 발동 조건은 동시에 사용할 수 없다.
bool CBalanceTool::Is_ValidPatternSelection(const PATTERN_EDIT& pattern, const uint32_t maximumHealthBars)
{
	const bool hasNoTrigger = 0u == pattern.triggerHealthBar && 0u == pattern.triggerOrder;
	const bool hasNoRange = 0u == pattern.minimumHealthBar && 0u == pattern.maximumHealthBar;
	const bool hasNoWeight = 0u == pattern.selectionWeight && 0u == pattern.maximumConsecutiveUses;

	// 판단 1. 일반 패턴은 양 끝을 포함한 체력 구간 안에서 뽑는다. 가중치와 연속 사용 한도는 모두 양수여야 한다.
	if ("NORMAL" == pattern.selectionMode)
	{
		return pattern.minimumHealthBar >= 1u && pattern.maximumHealthBar >= pattern.minimumHealthBar &&
			   pattern.maximumHealthBar <= maximumHealthBars && hasNoTrigger && pattern.selectionWeight > 0u &&
			   pattern.maximumConsecutiveUses > 0u;
	}

	// 판단 2. 특정 체력에서 시작하는 기믹은 발동 줄과 순서가 필요하다. 일반 패턴의 추첨 조건을 남겨 두지 않는다.
	if ("HEALTH_BAR" == pattern.selectionMode)
	{
		return hasNoRange && hasNoWeight && pattern.triggerHealthBar >= 1u &&
			   pattern.triggerHealthBar <= maximumHealthBars && pattern.triggerOrder > 0u;
	}

	// 판단 3. 수동 시험용 패턴은 자동으로 선택될 조건이 없어야 한다. 알 수 없는 선택 방식도 거절한다.
	return "AUDITION_ONLY" == pattern.selectionMode && hasNoRange && hasNoTrigger && hasNoWeight;
}

// 편집 중인 목록에서 보스와 패턴, 단계 및 피해 프로필 간 참조를 검사한다. 첫 실패의 ID를 status로 돌려준다.
bool CBalanceTool::ValidateDraft(string& status) const
{
	if (m_players.empty() || m_skills.empty() || m_damageProfiles.empty() || m_bosses.empty() || m_patterns.empty())
	{
		status = "Draft requires non-empty Player, Skill, Damage, Boss, and Pattern collections.";
		return false;
	}

	const auto isKnownStance = [](const string& value)
	{
		return value == "NONE" || value == "LANCE_MASTER_LONG_SPEAR" || value == "LANCE_MASTER_SHORT_SPEAR" ||
			   value == "WARLORD_NORMAL" || value == "WARLORD_DEFENSE" || value == "GUARDIANKNIGHT_HUMAN" ||
			   value == "GUARDIANKNIGHT_DRAGON";
	};
	uint32_t maximumPlayerResource = 0u;
	uint32_t maximumPlayerIdentity = 0u;
	unordered_set<string> playerClasses;

	for (const PLAYER_EDIT& player : m_players)
	{
		// 판단 1. player.moveSpeed가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		// 실패 조건 1. 직업명이 비어 있거나 중복되면 초안의 소유자를 하나로 정할 수 없다.
		// 실패 조건 2. 프로필 수치·아이덴티티와 기본 자세가 지원하는 계약에 들어야 한다.
		if (player.characterClass.empty() || !playerClasses.insert(player.characterClass).second ||
			0u == player.maximumHp || 0u == player.maximumResource || 0u == player.resourceRegenPerSecond ||
			0u == player.attackPower || 0u == player.defense ||
			player.resourceRegenPerSecond > player.maximumResource || !std::isfinite(player.moveSpeed) ||
			player.moveSpeed <= 0.f || !std::isfinite(player.defenseStanceMoveSpeedScale) ||
			player.defenseStanceMoveSpeedScale <= 0.f || player.defenseStanceMoveSpeedScale > 1.f ||
			player.identityCyclic > 1u || player.identityStanceSwitchCost > player.maximumIdentity ||
			(0u == player.maximumIdentity &&
			 (0u != player.identityRegenPerSecond || 0u != player.identityDrainPerSecond ||
			  0u != player.identityStanceSwitchCost || 0u != player.identityCyclic)) ||
			(0u != player.identityCyclic &&
			 (0u == player.identityRegenPerSecond || 0u != player.identityDrainPerSecond ||
			  0u != player.identityStanceSwitchCost)) ||
			!isKnownStance(player.defaultStance))
		{
			status = "Player draft is invalid: " + player.characterClass;
			return false;
		}

		maximumPlayerResource = (std::max)(maximumPlayerResource, player.maximumResource);
		maximumPlayerIdentity = (std::max)(maximumPlayerIdentity, player.maximumIdentity);
	}

	unordered_set<uint32_t> skillIds;
	unordered_set<string> classesWithIdentityCost;

	for (const SKILL_EDIT& skill : m_skills)
	{
		const bool dealsDamage = !skill.damageProfileId.empty();
		const bool isActive = "ACTIVE" == skill.skillKind;
		const bool isCombo = "COMBO" == skill.skillKind;
		const bool isHold = "HOLD" == skill.skillKind;
		const bool isCounter = "COUNTER" == skill.skillKind;
		const bool isStandup = "STANDUP" == skill.skillKind;

		// 실패 조건 1. 스킬 ID·직업·슬롯이 유효해야 하고 행동 시간과 타격 시각이 해당 스킬 안에 있어야 한다.
		// 실패 조건 2. 비용과 범위, 요구·설정 자세까지 맞아야 이번 초안을 서버 설정에 사용할 수 있다.
		if (0u == skill.skillId || 0u == skill.actionDurationMs || !skillIds.insert(skill.skillId).second ||
			skill.characterClass.empty() || !playerClasses.contains(skill.characterClass) || skill.inputSlot.empty() ||
			skill.displayName.empty() || skill.actionId.empty() || skill.hitTimeMs > skill.actionDurationMs ||
			skill.resourceCost > maximumPlayerResource || skill.identityCost > maximumPlayerIdentity ||
			!std::isfinite(skill.maximumRange) || !std::isfinite(skill.movementDistance) ||
			skill.movementDistance < 0.f ||
			(skill.rootMotionScale.has_value() &&
			 (!std::isfinite(*skill.rootMotionScale) || *skill.rootMotionScale <= 0.0 || *skill.rootMotionScale > 8.0 ||
			  *skill.rootMotionScale == 1.0)) ||
			(dealsDamage && (nullptr == FindDamageRate(skill.damageProfileId) || skill.maximumRange <= 0.f)) ||
			(!dealsDamage && (skill.maximumRange != 0.f || 0u != skill.hitTimeMs)) ||
			!(isActive || isCombo || isHold || isCounter || isStandup) ||
			((isActive || isStandup) && (0u == skill.cooldownMs || !skill.comboStages.empty())) ||
			(isStandup && (dealsDamage || "NONE" != skill.requiredStance || "NONE" != skill.setsStance)) ||
			(isCombo && (skill.comboStages.size() < 2u || skill.comboStages.size() > 8u)) ||
			(isHold && (0u == skill.cooldownMs || 3u != skill.comboStages.size())) ||
			(isCounter && (0u == skill.cooldownMs || 2u != skill.comboStages.size())) ||
			!isKnownStance(skill.requiredStance) || !isKnownStance(skill.setsStance))
		{
			status = "Skill draft is invalid: " + std::to_string(skill.skillId);
			return false;
		}

		if (0u != skill.identityCost)
		{
			classesWithIdentityCost.insert(skill.characterClass);
		}

		uint64_t stagedDurationMs = 0u;

		for (size_t index = 0; index < skill.comboStages.size(); ++index)
		{
			const COMBO_STAGE_EDIT& stage = skill.comboStages[index];
			const bool isFinalStage = index + 1u == skill.comboStages.size();
			const bool isAutomaticComboStage =
				isCombo && !isFinalStage && 0u == stage.inputOpenMs && 0u == stage.inputCloseMs;
			const bool basicTimingInvalid = 0u == stage.actionDurationMs || stage.hitTimeMs > stage.comboAdvanceMs ||
											stage.comboAdvanceMs > stage.actionDurationMs;
			const bool comboWindowInvalid =
				isCombo &&
				((isAutomaticComboStage && stage.comboAdvanceMs != stage.actionDurationMs) ||
				 (!isFinalStage && !isAutomaticComboStage &&
				  (stage.inputOpenMs >= stage.inputCloseMs || stage.inputCloseMs > stage.actionDurationMs)) ||
				 (isFinalStage && (stage.comboAdvanceMs != stage.actionDurationMs || 0u != stage.inputOpenMs ||
								   0u != stage.inputCloseMs)));
			const bool holdStageInvalid =
				isHold && (0u != stage.inputOpenMs || 0u != stage.inputCloseMs ||
						   ((index + 1u == skill.comboStages.size()) != (0u != stage.hitTimeMs)));
			const bool counterStageInvalid =
				isCounter &&
				((0u == index && (0u != stage.hitTimeMs || stage.inputOpenMs >= stage.inputCloseMs ||
								  stage.inputCloseMs > stage.actionDurationMs)) ||
				 (1u == index && (0u == stage.hitTimeMs || 0u != stage.inputOpenMs || 0u != stage.inputCloseMs)));

			if (basicTimingInvalid || comboWindowInvalid || holdStageInvalid || counterStageInvalid)
			{
				status = "Staged skill draft is invalid: " + std::to_string(skill.skillId);
				return false;
			}

			stagedDurationMs += stage.actionDurationMs;
		}

		if (isHold && stagedDurationMs != skill.actionDurationMs)
		{
			status = "Hold stage duration sum is invalid: " + std::to_string(skill.skillId);
			return false;
		}
	}

	for (const PLAYER_EDIT& player : m_players)
	{
		if (0u != player.maximumIdentity && 0u == player.identityDrainPerSecond &&
			0u == player.identityStanceSwitchCost && 0u == player.identityCyclic &&
			classesWithIdentityCost.end() == classesWithIdentityCost.find(player.characterClass))
		{
			status = "Player identity gauge has no spending path: " + player.characterClass;
			return false;
		}
	}

	unordered_set<string> damageProfileIds;

	for (const DAMAGE_EDIT& damage : m_damageProfiles)
	{
		// 판단 2. damageProfileIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (damage.damageProfileId.empty() || !damageProfileIds.insert(damage.damageProfileId).second ||
			0u == damage.damageRatePercent)
		{
			status = "Damage profile draft is invalid: " + damage.damageProfileId;
			return false;
		}
	}

	unordered_set<string> bossArchetypeIds;

	for (const BOSS_EDIT& boss : m_bosses)
	{
		// 실패 조건 1. 보스 원형 ID가 비어 있거나 중복되면 하나의 상태를 선택할 수 없다.
		// 실패 조건 2. 단계 전환 정책과 HP 기준이 서로 맞는지도 확인한다.
		if (boss.archetypeId.empty() || !bossArchetypeIds.insert(boss.archetypeId).second || boss.encounterId.empty() ||
			0u == boss.maximumHp || 0u == boss.maximumHealthBars || boss.maximumHealthBars > 1000u ||
			0u == boss.attackPower || !std::isfinite(boss.collisionRadius) || boss.collisionRadius <= 0.f ||
			!std::isfinite(boss.engageDistance) || boss.engageDistance <= 0.f || !std::isfinite(boss.moveSpeed) ||
			boss.moveSpeed <= 0.f ||
			(boss.phasePolicyKind != "AUTHORED_PATTERN_EVENT" && boss.phasePolicyKind != "HEALTH_PERCENT_THRESHOLD") ||
			(boss.phasePolicyKind == "AUTHORED_PATTERN_EVENT" && boss.archetypeId != "BOSS_VALTAN") ||
			(boss.phasePolicyKind == "HEALTH_PERCENT_THRESHOLD" &&
			 (boss.phasePolicyThresholdPercent < 1u || boss.phasePolicyThresholdPercent > 99u)))
		{
			status = "Boss draft is invalid: " + boss.archetypeId;
			return false;
		}
	}

	// 체력 구간을 검사할 때 현재 전투가 가리키는 보스의 전체 줄 수가 필요하다.
	const auto encounterBoss = std::ranges::find(m_bosses, m_encounterBossArchetypeId, &BOSS_EDIT::archetypeId);

	if (m_encounterId.empty() || m_encounterBossArchetypeId.empty() || "server" != m_encounterAuthority ||
		30u != m_fixedTickHz || m_encounterIntroPatternId.empty() || m_bosses.end() == encounterBoss ||
		m_encounterId != encounterBoss->encounterId)
	{
		status = "Encounter draft header is invalid.";
		return false;
	}

	unordered_set<string> patternIds;
	unordered_set<string> serverMotionAnchorIds;
	bool foundIntroPattern = false;

	for (const PATTERN_EDIT& pattern : m_patterns)
	{
		foundIntroPattern =
			foundIntroPattern || (pattern.patternId == m_encounterIntroPatternId && pattern.selectionMode == "NORMAL");

		const bool validSelection = Is_ValidPatternSelection(pattern, encounterBoss->maximumHealthBars);

		if (pattern.patternId.empty() || !patternIds.insert(pattern.patternId).second || pattern.displayName.empty() ||
			pattern.actionId.empty() || pattern.sourceActionIds.empty() || pattern.stages.empty() || !validSelection ||
			!std::isfinite(pattern.minimumRange) || pattern.minimumRange < 0.f ||
			!std::isfinite(pattern.maximumRange) || pattern.maximumRange <= pattern.minimumRange)
		{
			status = "Pattern draft is invalid: " + pattern.patternId;
			return false;
		}

		// 판단 조건 1. 서버 이동이 활성화된 경우에만 이 이동 계약을 검사한다.
		// 판단 조건 2. 도약 종류·앵커·단계·시간 범위가 서로 맞지 않으면 패턴이 사용할 유효한 궤적이 없다.
		if (pattern.serverMotion.enabled &&
			(("LEAP_TO_ANCHOR" != pattern.serverMotion.kind && "LEAP_TO_TARGET" != pattern.serverMotion.kind) ||
			 pattern.serverMotion.anchorId.empty() || pattern.serverMotion.travelStageId.empty() ||
			 !serverMotionAnchorIds.insert(pattern.serverMotion.anchorId).second ||
			 !std::isfinite(pattern.serverMotion.landingX) || !std::isfinite(pattern.serverMotion.landingY) ||
			 !std::isfinite(pattern.serverMotion.landingZ) || std::abs(pattern.serverMotion.landingX) > 100000.f ||
			 std::abs(pattern.serverMotion.landingY) > 100000.f || std::abs(pattern.serverMotion.landingZ) > 100000.f ||
			 !std::isfinite(pattern.serverMotion.apexHeight) || pattern.serverMotion.apexHeight <= 0.f ||
			 pattern.serverMotion.apexHeight > 200.f ||
			 pattern.serverMotion.takeoffStartMs >= pattern.serverMotion.takeoffEndMs ||
			 pattern.serverMotion.travelStartMs >= pattern.serverMotion.travelEndMs))
		{
			status = "Pattern server motion draft is invalid: " + pattern.patternId;
			return false;
		}

		if (pattern.serverMotion.enabled)
		{
			const auto travelStage = std::find_if(
				pattern.stages.begin(),
				pattern.stages.end(),
				[&pattern](const PATTERN_STAGE_EDIT& stage)
				{
					return stage.stageId == pattern.serverMotion.travelStageId;
				});

			if (travelStage == pattern.stages.begin() ||
				pattern.stages.front().durationMs < pattern.serverMotion.takeoffEndMs ||
				travelStage == pattern.stages.end() || travelStage->durationMs < pattern.serverMotion.travelEndMs)
			{
				status = "Pattern server motion window is outside its stage: " + pattern.patternId;
				return false;
			}
		}

		for (const PATTERN_STAGE_EDIT& stage : pattern.stages)
		{
			const bool none = stage.hitShape == "NONE";
			const bool circle = stage.hitShape == "CIRCLE";
			const bool ring = stage.hitShape == "RING";
			const bool cone = stage.hitShape == "CONE";
			const bool box = stage.hitShape == "BOX";
			const bool cross = stage.hitShape == "CROSS";
			const bool sixDirections = stage.hitShape == "SIX_DIRECTIONS";
			const bool validKind =
				stage.stageKind == "WINDUP" || stage.stageKind == "ACTIVE" || stage.stageKind == "RECOVERY";
			const bool finiteGeometry = std::isfinite(stage.hitOuterRadius) && std::isfinite(stage.hitInnerRadius) &&
										std::isfinite(stage.hitAngleDegrees) && std::isfinite(stage.hitLength) &&
										std::isfinite(stage.hitHalfWidth);
			const bool validGeometry =
				none ? (0.0 == stage.hitOuterRadius && 0.0 == stage.hitInnerRadius && 0.0 == stage.hitAngleDegrees &&
						0.0 == stage.hitLength && 0.0 == stage.hitHalfWidth)
					 : (circle ? stage.hitOuterRadius > 0.0 && 0.0 == stage.hitInnerRadius &&
									 0.0 == stage.hitAngleDegrees && 0.0 == stage.hitLength && 0.0 == stage.hitHalfWidth
							   : (ring ? stage.hitInnerRadius > 0.0 && stage.hitOuterRadius > stage.hitInnerRadius &&
											 0.0 == stage.hitAngleDegrees && 0.0 == stage.hitLength &&
											 0.0 == stage.hitHalfWidth
									   : (cone ? stage.hitAngleDegrees > 0.0 && stage.hitAngleDegrees <= 180.0 &&
													 stage.hitLength > 0.0 && 0.0 == stage.hitOuterRadius &&
													 0.0 == stage.hitInnerRadius && 0.0 == stage.hitHalfWidth
											   : ((box || cross || sixDirections)
													  ? stage.hitLength > 0.0 && stage.hitHalfWidth > 0.0 &&
															0.0 == stage.hitOuterRadius &&
															0.0 == stage.hitInnerRadius && 0.0 == stage.hitAngleDegrees
													  : false))));
			const bool validHit =
				none ? (0u == stage.hitCount && 0u == stage.hitIntervalMs && 0u == stage.hitDelayMs &&
						stage.damageProfileId.empty())
					 : (stage.hitCount > 0u &&
						(1u == stage.hitCount ? 0u == stage.hitIntervalMs : stage.hitIntervalMs > 0u) &&
						stage.hitDelayMs < stage.durationMs &&
						static_cast<uint64_t>(stage.hitCount - 1u) * stage.hitIntervalMs < stage.durationMs &&
						nullptr != FindDamageRate(stage.damageProfileId));
			const bool validPush = std::isfinite(stage.pushRangeM) && std::abs(stage.pushRangeM) <= 20.0 &&
								   ((0.0 == stage.pushRangeM) == (0u == stage.pushMs)) &&
								   (stage.knockdown == (0u != stage.downMs)) &&
								   (!stage.damageProfileId.empty() || (0.0 == stage.pushRangeM && !stage.knockdown));

			if (stage.stageId.empty() || stage.actionId.empty() || !validKind || 0u == stage.durationMs ||
				!finiteGeometry || !validGeometry || !validHit || !validPush)
			{
				status = "Pattern stage draft is invalid: " + pattern.patternId + "/" + stage.stageId;
				return false;
			}
		}
	}

	if (!foundIntroPattern)
	{
		status = "Encounter intro pattern does not exist.";
		return false;
	}

	status = "Draft validation passed.";

	return true;
}

// 호출 위치 · CBalanceTool::RestoreValtanSavedAuthoring
bool CBalanceTool::RunPipeline(
	const wchar_t* scriptName, const wchar_t* arguments, string& status, string* const capturedOutput) const
{
	HANDLE process = nullptr;
	std::filesystem::path outputPath;

	if (!LaunchPipelineProcess(
			scriptName,
			arguments,
			process,
			outputPath,
			status,
			PIPELINE_LOG_STORAGE::TEMPORARY_CAPTURE))
	{
		return false;
	}

	// 동기 호출자는 반환된 프로세스와 임시 로그를 소유한다. 종료 코드를 수거한 뒤 출력 복사와 정리를 끝낸다.
	error_code pathError;
	const DWORD wait = WaitForSingleObject(process, 120000u);

	// 판단 1. 동기 실행이 120초 안에 끝나지 않으면 이 호출이 시작한 프로세스를 종료하고 남은 출력을 회수한다. 대기
	// API 자체가 실패한 경우에는 Win32 오류를 따로 보고한다.
	if (WAIT_TIMEOUT == wait)
	{
		TerminateProcess(process, 124u);
		WaitForSingleObject(process, 5000u);
		CloseHandle(process);

		const string output = ReadTextFile(outputPath);
		std::filesystem::remove(outputPath, pathError);

		if (nullptr != capturedOutput)
		{
			*capturedOutput = output;
		}

		status = "Balance pipeline timed out and its owned process was terminated.";
		return false;
	}

	if (WAIT_FAILED == wait)
	{
		const DWORD waitError = GetLastError();

		CloseHandle(process);

		const string output = ReadTextFile(outputPath);
		std::filesystem::remove(outputPath, pathError);

		if (nullptr != capturedOutput)
		{
			*capturedOutput = output;
		}

		status = "Could not wait for the balance pipeline (Win32 " + std::to_string(waitError) + ").";
		return false;
	}

	DWORD exitCode = 1u;
	const bool readExitCode = 0 != GetExitCodeProcess(process, &exitCode);

	CloseHandle(process);

	const string output = ReadTextFile(outputPath);
	std::filesystem::remove(outputPath, pathError);

	if (nullptr != capturedOutput)
	{
		*capturedOutput = output;
	}

	const bool succeeded = readExitCode && 0u == exitCode;
	status = succeeded ? "Balance pipeline succeeded."
					   : "Balance pipeline failed with exit code " + std::to_string(exitCode) + ".";

	return succeeded;
}

// 호출 위치 · CBalanceTool::Publish_ServerRuntimeSet
bool CBalanceTool::LaunchPipelineProcess(
	const wchar_t* scriptName,
	const wchar_t* arguments,
	void*& outProcessHandle,
	std::filesystem::path& outOutputPath,
	string& status,
	const PIPELINE_LOG_STORAGE logStorage) const
{
	outProcessHandle = nullptr;
	outOutputPath.clear();

	const std::filesystem::path projectRoot = CProjectDataRoot::Get().parent_path();

	const std::filesystem::path script = projectRoot / L"Tools" / scriptName;

	if (!std::filesystem::is_regular_file(script))
	{
		status = "Pipeline script is missing.";
		return false;
	}

	wstring command = L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + script.wstring() + L"\"";

	if (nullptr != arguments && L'\0' != arguments[0])
	{
		command += L" " + wstring(arguments);
	}

	error_code pathError;
	std::filesystem::path outputDirectory;
	DWORD outputAttributes = FILE_ATTRIBUTE_NORMAL;

	// 판단 1. 디렉터리와 파일 속성은 로그의 보관 수명이 정한다. 시작에 실패하면 두 경로 모두 생성한 로그를 회수한다.
	if (logStorage == PIPELINE_LOG_STORAGE::TEMPORARY_CAPTURE)
	{
		outputDirectory = std::filesystem::temp_directory_path(pathError);

		if (pathError)
		{
			status = "Could not resolve temporary pipeline output: " + pathError.message() + ".";
			return false;
		}

		outputAttributes = FILE_ATTRIBUTE_TEMPORARY;
	}
	else
	{
		outputDirectory = projectRoot / L"Intermediate" / L"Logs" / L"ValtanRuntimePublish";
		std::filesystem::create_directories(outputDirectory, pathError);

		if (pathError)
		{
			status = "Could not create durable runtime publish log directory: " + pathError.message() + ".";
			return false;
		}
	}

	const std::filesystem::path outputPath =
		outputDirectory / (L"LostArk.ValtanBalancePipeline." + std::to_wstring(GetCurrentProcessId()) + L"." +
						   std::to_wstring(GetTickCount64()) + L".log");
	Client::CToolProcessRunner runner;
	const auto logStatus =
		runner.Open_Log(outputPath.c_str(), FILE_SHARE_READ | FILE_SHARE_DELETE, CREATE_ALWAYS, outputAttributes);

	if (logStatus == Client::TOOL_PROCESS_LOG_STATUS::OUTPUT_FAILED)
	{
		status = "Could not create pipeline output capture (Win32 " + std::to_string(runner.Get_LogError()) + ").";
		return false;
	}

	if (logStatus == Client::TOOL_PROCESS_LOG_STATUS::INPUT_FAILED)
	{
		const DWORD error = runner.Get_LogError();
		std::filesystem::remove(outputPath, pathError);
		status = "Could not create pipeline input handle (Win32 " + std::to_string(error) + ").";
		return false;
	}

	const auto process = runner.Start(command, projectRoot.c_str());

	if (!process.hProcess)
	{
		std::filesystem::remove(outputPath, pathError);
		status = "Could not start the balance pipeline (Win32 " + std::to_string(process.iError) + ").";
		return false;
	}

	outProcessHandle = process.hProcess;
	outOutputPath = outputPath;

	return true;
}

bool CBalanceTool::Process_ValtanReadablePatterns(bool bApply, const string& expectedRevision, string& status) const
{
	if (Is_ValtanSaveJobBlockingAuthoring() || Is_ServerRuntimeSetPublishRunning() ||
		(bApply && (m_dirty || !IsLowerSha256(expectedRevision))))
	{
		status = "Wait for Save / Publish and resolve unsaved edits before applying pattern files.";
		return false;
	}

	// 명령줄에는 확인된 세대만 전달한다. 경로와 대상 목록은 저장 도구가 직접 결정한다.
	wstring arguments = L"-Mode CheckReadable";

	if (bApply)
	{
		arguments = L"-Mode ApplyReadable -AuthoringRevision ";
		arguments.append(expectedRevision.begin(), expectedRevision.end());
	}

	string captured;
	string processStatus;
	const bool bSucceeded =
		RunPipeline(L"ValtanPipeline\\Publish-ValtanTuningRuntimeSet.ps1", arguments.c_str(), processStatus, &captured);

	status = SummarizePipelineOutput(captured);

	if (status.empty())
	{
		status = processStatus;
	}

	return bSucceeded;
}

// result.sourceRevision 값을 인자 sourceRevision에 기록한다.
bool CBalanceTool::QueryValtanSourceRevision(
	string& sourceRevision, string& authoringRevision, VALTAN_SOURCE_JOIN_STATUS& sourceJoin, string& status) const
{
	string captured;
	string processStatus;
	const bool processSucceeded = RunPipeline(
		L"ValtanPipeline\\Publish-ValtanTuningRuntimeSet.ps1",
		L"-Mode SourceManifest",
		processStatus,
		&captured);
	VALTAN_PIPELINE_RESULT result;

	if (!Parse_ValtanPipelineResult(captured, result, status))
	{
		if (!processSucceeded)
		{
			const string rawFailure = SummarizePipelineOutput(captured);
			status =
				rawFailure.empty() ? processStatus : "Valtan pipeline failed before structured JSON: " + rawFailure;
		}

		return false;
	}

	if (!processSucceeded || !result.ok || result.command != "SOURCE_MANIFEST" || !result.hasAuthoringRevisionField ||
		!IsLowerSha256(result.sourceRevision) || !IsLowerSha256(result.repositorySourceRevision) ||
		(!result.authoringRevision.empty() &&
		 (!IsLowerSha256(result.authoringRevision) || result.authoringRevision != result.sourceRevision)))
	{
		status = !result.diagnostic.empty() ? result.diagnostic
											: "Valtan source-manifest result identity is invalid: " + processStatus;
		return false;
	}

	error_code pathError;
	const std::filesystem::path repositoryRoot =
		std::filesystem::weakly_canonical(CProjectDataRoot::Get().parent_path(), pathError);

	std::filesystem::path pointerPath;

	// 판단 1. std::filesystem::exists도 pointerPath를 사용하므로 먼저 ResolveFixedValtanAuthoringPath의 결과를 확인한다. 이
	// 경우에는 false를 반환한다.
	if (pathError || repositoryRoot.empty() ||
		!Resolve_FixedValtanAuthoringPath(
			repositoryRoot,
			L"Intermediate/ValtanTuningAuthoring/current-authoring.json",
			pointerPath,
			status))
	{
		if (status.empty())
		{
			status = "Could not inspect the fixed Valtan authoring pointer path.";
		}

		return false;
	}

	/* source-manifest deliberately reports authoringRevision=null when a
	   durable pointer names an older repository source generation.  That
	   pointer is historical state, not an admitted overlay.  Reject malformed
	   pointer documents in the pipeline, but do not reinterpret a validated
	   stale pointer as the active owner here. */
	(void)std::filesystem::exists(pointerPath, pathError);

	if (pathError)
	{
		status = "Could not inspect the fixed Valtan authoring pointer: " + pathError.message() + ".";
		return false;
	}

	sourceRevision = result.sourceRevision;
	authoringRevision = result.authoringRevision;
	sourceJoin = {};
	sourceJoin.gameplaySourcePath = VALTAN_GAMEPLAY_SOURCE_PATH;
	sourceJoin.presentationSourcePath = VALTAN_PRESENTATION_SOURCE_PATH;
	sourceJoin.gameplayRevision = result.gameplaySourceRevision;
	sourceJoin.presentationRevision = result.presentationSourceRevision;
	sourceJoin.repositoryRevision = result.repositorySourceRevision;

	const bool hasGameplaySource = !sourceJoin.gameplayRevision.empty();
	const bool hasPresentationSource = !sourceJoin.presentationRevision.empty();

	if (!hasGameplaySource || !hasPresentationSource)
	{
		sourceJoin.state = VALTAN_SOURCE_JOIN_STATE::SPLIT_SOURCE_INCOMPLETE;
		sourceJoin.diagnostic =
			"Split-source transition is incomplete; gameplay=" + string(hasGameplaySource ? "PRESENT" : "MISSING") +
			", presentation=" + string(hasPresentationSource ? "PRESENT" : "MISSING") +
			". No joined revision is claimed.";
	}
	else if (!result.hasSplitJoinValidatedField || !result.splitJoinValidated)
	{
		sourceJoin.state = VALTAN_SOURCE_JOIN_STATE::SPLIT_SOURCE_UNVERIFIED;
		sourceJoin.diagnostic = "Both split source hashes are present, but the pipeline did not "
								"prove their strict stable-ID join. No joined revision is claimed.";
	}
	else
	{
		sourceJoin.state = VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED;
		sourceJoin.joinedRevision = result.sourceRevision;
		sourceJoin.diagnostic = "Strict gameplay/presentation stable-ID join admitted by the pipeline.";
	}

	status = authoringRevision.empty()
				 ? "Valtan repository source manifest loaded; split join state is reported separately."
				 : "Valtan saved authoring head loaded; split join state is reported separately.";

	return true;
}

bool CBalanceTool::BuildValtanDraftPatch(string& output, string& status) const
{
	if (!IsLowerSha256(m_valtanSourceRevision))
	{
		status = "Valtan draft has no admitted source revision.";
		return false;
	}

	vector<string> operations;
	unordered_set<string> emittedObjectImpactHits;
	vector<string> counterDisableOperations;
	vector<string> manualStagePreCounterTopologyOperations;
	vector<string> manualStagePostCounterTopologyOperations;
	vector<string> stageRoleOperations;
	vector<string> counterEnableOperations;
	vector<string> effectCueRemoveOperations;
	vector<string> effectCueUpsertOperations;
	const auto append = [&operations](ostringstream& operation)
	{
		operations.push_back(operation.str());
	};
	const auto appendTopology = [](vector<string>& phase, ostringstream& operation)
	{
		phase.push_back(operation.str());
	};
	const auto appendBossField = [&](const char* field, const string& value)
	{
		ostringstream operation;
		operation << "    { \"op\": \"SET_BOSS_BASE_FIELD\", "
					 "\"bossArchetypeId\": \"BOSS_VALTAN\", \"field\": "
				  << Quote(field) << ", \"value\": " << value << " }";
		append(operation);
	};

	if (m_valtanPatternTree.strScriptedSequenceId != m_loadedValtanPatternTree.strScriptedSequenceId ||
		m_valtanPatternTree.strScriptedSequenceMode != m_loadedValtanPatternTree.strScriptedSequenceMode ||
		m_valtanPatternTree.strEntranceCinematicPatternId != m_loadedValtanPatternTree.strEntranceCinematicPatternId ||
		m_valtanPatternTree.strScriptedSequenceId.empty() ||
		(m_valtanPatternTree.strScriptedSequenceMode != "ORDERED_ONCE_THEN_IDLE" &&
		 m_valtanPatternTree.strScriptedSequenceMode != "HEALTH_BAR_ROTATIONS"))
	{
		status = "Valtan scriptedSequence stable identity changed during editing.";
		return false;
	}

	if (m_valtanPatternTree.ScriptedSequencePatternIds != m_loadedValtanPatternTree.ScriptedSequencePatternIds ||
		m_valtanPatternTree.iScriptedSequenceInterStepPursuitMs !=
			m_loadedValtanPatternTree.iScriptedSequenceInterStepPursuitMs ||
		m_valtanPatternTree.ScriptedSequenceTransitionPursuitMs !=
			m_loadedValtanPatternTree.ScriptedSequenceTransitionPursuitMs)
	{
		ostringstream operation;
		operation << "    { \"op\": \"SET_SCRIPTED_SEQUENCE\", "
					 "\"sequenceId\": "
				  << Quote(m_valtanPatternTree.strScriptedSequenceId)
				  << ", \"mode\": " << Quote(m_valtanPatternTree.strScriptedSequenceMode)
				  << ", \"interStepPursuitMs\": " << m_valtanPatternTree.iScriptedSequenceInterStepPursuitMs
				  << ", \"patternIds\": [";

		for (size_t index = 0u; index < m_valtanPatternTree.ScriptedSequencePatternIds.size(); ++index)
		{
			if (0u != index)
			{
				operation << ", ";
			}

			operation << Quote(m_valtanPatternTree.ScriptedSequencePatternIds[index]);
		}

		operation << "], \"transitionPursuitMs\": [";

		for (size_t index = 0u; index < m_valtanPatternTree.ScriptedSequenceTransitionPursuitMs.size(); ++index)
		{
			if (0u != index)
			{
				operation << ", ";
			}

			operation << m_valtanPatternTree.ScriptedSequenceTransitionPursuitMs[index];
		}

		operation << "] }";
		append(operation);
	}

	const auto currentBoss = std::find_if(
		m_bosses.begin(),
		m_bosses.end(),
		[](const BOSS_EDIT& boss)
		{
			return boss.archetypeId == "BOSS_VALTAN";
		});
	const auto loadedBoss = std::find_if(
		m_loadedBosses.begin(),
		m_loadedBosses.end(),
		[](const BOSS_EDIT& boss)
		{
			return boss.archetypeId == "BOSS_VALTAN";
		});

	if (m_bosses.end() == currentBoss || m_loadedBosses.end() == loadedBoss)
	{
		status = "Valtan boss base row is missing from the loaded draft.";
		return false;
	}

	if (currentBoss->maximumHp != loadedBoss->maximumHp)
	{
		appendBossField("maximumHp", std::to_string(currentBoss->maximumHp));
	}

	if (currentBoss->maximumHealthBars != loadedBoss->maximumHealthBars)
	{
		appendBossField("maximumHealthBars", std::to_string(currentBoss->maximumHealthBars));
	}

	if (currentBoss->attackPower != loadedBoss->attackPower)
	{
		appendBossField("attackPower", std::to_string(currentBoss->attackPower));
	}

	if (currentBoss->collisionRadius != loadedBoss->collisionRadius)
	{
		appendBossField("collisionRadius", Format_JsonNumber(currentBoss->collisionRadius));
	}

	if (currentBoss->engageDistance != loadedBoss->engageDistance)
	{
		appendBossField("engageDistance", Format_JsonNumber(currentBoss->engageDistance));
	}

	if (currentBoss->moveSpeed != loadedBoss->moveSpeed)
	{
		appendBossField("moveSpeed", Format_JsonNumber(currentBoss->moveSpeed));
	}

	for (const DAMAGE_EDIT& damage : m_damageProfiles)
	{
		// 판단 1. 0u와 damage.damageProfileId.rfind가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (0u != damage.damageProfileId.rfind("damage.valtan.", 0u))
		{
			continue;
		}

		const auto loaded = std::find_if(
			m_loadedDamageProfiles.begin(),
			m_loadedDamageProfiles.end(),
			[&](const DAMAGE_EDIT& candidate)
			{
				return candidate.damageProfileId == damage.damageProfileId;
			});

		if (m_loadedDamageProfiles.end() == loaded)
		{
			status = "Loaded damage snapshot is missing " + damage.damageProfileId + ".";
			return false;
		}

		if (damage.damageRatePercent == loaded->damageRatePercent)
		{
			continue;
		}

		ostringstream operation;
		operation << "    { \"op\": \"SET_DAMAGE_RATE\", "
					 "\"damageProfileId\": "
				  << Quote(damage.damageProfileId) << ", \"value\": " << damage.damageRatePercent << " }";
		append(operation);
	}

	const bool bBattleMode = m_valtanPatternTree.strScriptedSequenceMode == "HEALTH_BAR_ROTATIONS";

	if (bBattleMode)
	{
		const string battle = SerializeValtanBattlePatterns(m_valtanPatternTree);

		if (battle != SerializeValtanBattlePatterns(m_loadedValtanPatternTree))
		{
			operations.push_back(battle);
		}
	}

	if (m_valtanPatternTree.SelectionSets.size() != m_loadedValtanPatternTree.SelectionSets.size() ||
		m_valtanPatternTree.SelectionWindows.size() != m_loadedValtanPatternTree.SelectionWindows.size() ||
		(!bBattleMode && m_valtanPatternTree.Mechanics.size() != m_loadedValtanPatternTree.Mechanics.size()) ||
		m_valtanPatternTree.ManualTests.size() != m_loadedValtanPatternTree.ManualTests.size())
	{
		status = "Valtan decision-model stable inventory changed during editing.";
		return false;
	}

	for (const VALTAN_MANUAL_TEST_VIEW& manual : m_valtanPatternTree.ManualTests)
	{
		const auto loaded = std::find_if(
			m_loadedValtanPatternTree.ManualTests.begin(),
			m_loadedValtanPatternTree.ManualTests.end(),
			[&manual](const VALTAN_MANUAL_TEST_VIEW& candidate)
			{
				return candidate.strPatternId == manual.strPatternId;
			});

		if (m_loadedValtanPatternTree.ManualTests.end() == loaded ||
			loaded->strSourceChainId != manual.strSourceChainId || loaded->iAuthoringPhase != manual.iAuthoringPhase ||
			loaded->strAdmissionState != manual.strAdmissionState)
		{
			status = "Loaded Valtan manual test identity changed: " + manual.strPatternId;
			return false;
		}
	}

	if (!bBattleMode)
	{
		for (const VALTAN_SELECTION_SET_VIEW& selectionSet : m_valtanPatternTree.SelectionSets)
		{
			const auto loadedSet = std::find_if(
				m_loadedValtanPatternTree.SelectionSets.begin(),
				m_loadedValtanPatternTree.SelectionSets.end(),
				[&selectionSet](const VALTAN_SELECTION_SET_VIEW& candidate)
				{
					return candidate.strSelectionSetId == selectionSet.strSelectionSetId;
				});

			if (m_loadedValtanPatternTree.SelectionSets.end() == loadedSet ||
				loadedSet->strMode != selectionSet.strMode ||
				loadedSet->Candidates.size() != selectionSet.Candidates.size() ||
				loadedSet->PatternIds != selectionSet.PatternIds)
			{
				status = "Loaded Valtan selection set is missing or changed shape: " + selectionSet.strSelectionSetId;
				return false;
			}

			for (const VALTAN_SELECTION_CANDIDATE_VIEW& candidate : selectionSet.Candidates)
			{
				const auto loadedCandidate = std::find_if(
					loadedSet->Candidates.begin(),
					loadedSet->Candidates.end(),
					[&candidate](const VALTAN_SELECTION_CANDIDATE_VIEW& loaded)
					{
						return loaded.strPatternId == candidate.strPatternId;
					});

				if (loadedSet->Candidates.end() == loadedCandidate)
				{
					status = "Loaded Valtan selection candidate is missing: " + selectionSet.strSelectionSetId + "/" +
							 candidate.strPatternId;
					return false;
				}

				if (candidate.iWeight != loadedCandidate->iWeight)
				{
					ostringstream operation;
					operation << "    { \"op\": \"SET_PATTERN_WEIGHT\", "
								 "\"selectionSetId\": "
							  << Quote(selectionSet.strSelectionSetId)
							  << ", \"patternId\": " << Quote(candidate.strPatternId)
							  << ", \"value\": " << candidate.iWeight << " }";
					append(operation);
				}

				if (candidate.bEnabled != loadedCandidate->bEnabled)
				{
					ostringstream operation;
					operation << "    { \"op\": \"SET_PATTERN_ENABLED\", "
								 "\"selectionSetId\": "
							  << Quote(selectionSet.strSelectionSetId)
							  << ", \"patternId\": " << Quote(candidate.strPatternId)
							  << ", \"value\": " << (candidate.bEnabled ? "true" : "false") << " }";
					append(operation);
				}
			}
		}

		for (const VALTAN_MECHANIC_VIEW& mechanic : m_valtanPatternTree.Mechanics)
		{
			const auto loaded = std::find_if(
				m_loadedValtanPatternTree.Mechanics.begin(),
				m_loadedValtanPatternTree.Mechanics.end(),
				[&mechanic](const VALTAN_MECHANIC_VIEW& candidate)
				{
					return candidate.strMechanicId == mechanic.strMechanicId &&
						   candidate.strPatternId == mechanic.strPatternId;
				});

			// 판단 2. m_loadedValtanPatternTree.Mechanics의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (m_loadedValtanPatternTree.Mechanics.end() == loaded)
			{
				status = "Loaded Valtan mechanic is missing: " + mechanic.strMechanicId;
				return false;
			}

			if (mechanic.iHealthBar != loaded->iHealthBar || mechanic.iTriggerOrder != loaded->iTriggerOrder)
			{
				ostringstream operation;
				operation << "    { \"op\": \"SET_MECHANIC_TRIGGER\", "
							 "\"mechanicId\": "
						  << Quote(mechanic.strMechanicId) << ", \"patternId\": " << Quote(mechanic.strPatternId)
						  << ", \"healthBar\": " << mechanic.iHealthBar
						  << ", \"triggerOrder\": " << mechanic.iTriggerOrder << " }";
				append(operation);
			}
		}
	}

	for (const auto* group : {&m_valtanPatternTree.Gimmicks, &m_valtanPatternTree.Rotation})
	{
		for (const VALTAN_PATTERN_VIEW& pattern : *group)
		{
			if (!pattern.bAuthoringMasterManaged)
			{
				continue;
			}

			const VALTAN_PATTERN_VIEW* loaded = Find_ValtanPattern(m_loadedValtanPatternTree, pattern.strPatternId);

			// 판단 3. loaded의 멤버 strSelectionMode에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == loaded || !loaded->bAuthoringMasterManaged ||
				pattern.bManualServerTest != loaded->bManualServerTest)
			{
				status = "Loaded pattern snapshot is missing " + pattern.strPatternId + ".";
				return false;
			}

			const bool_t bManualTest = pattern.bManualServerTest;

			// 판단 조건 1. 수동 테스트에서만 서버 선택 규칙을 고정한다.
			// 판단 조건 2. 선택 방식·반복 조건·사거리가 로드한 패턴과 다르면 그 항목을 수동 패치로 게시하지 않는다.
			if (bManualTest &&
				(pattern.strSelectionMode != loaded->strSelectionMode ||
				 pattern.iMinimumHealthBar != loaded->iMinimumHealthBar ||
				 pattern.iMaximumHealthBar != loaded->iMaximumHealthBar ||
				 pattern.iTriggerHealthBar != loaded->iTriggerHealthBar ||
				 pattern.iTriggerOrder != loaded->iTriggerOrder ||
				 pattern.iSelectionWeight != loaded->iSelectionWeight ||
				 pattern.iMaximumConsecutiveUses != loaded->iMaximumConsecutiveUses ||
				 pattern.fMinimumRange != loaded->fMinimumRange || pattern.fMaximumRange != loaded->fMaximumRange))
			{
				status = "Manual Server test selection/repeat/range is locked: " + pattern.strPatternId + ".";
				return false;
			}

			if (pattern.iMaximumConsecutiveUses != loaded->iMaximumConsecutiveUses)
			{
				ostringstream operation;
				operation << "    { \"op\": \"SET_PATTERN_REPEAT_LIMIT\", "
							 "\"patternId\": "
						  << Quote(pattern.strPatternId) << ", \"value\": " << pattern.iMaximumConsecutiveUses << " }";
				append(operation);
			}

			if (pattern.fMinimumRange != loaded->fMinimumRange || pattern.fMaximumRange != loaded->fMaximumRange)
			{
				ostringstream operation;
				operation << "    { \"op\": \"SET_PATTERN_RANGE\", "
							 "\"patternId\": "
						  << Quote(pattern.strPatternId)
						  << ", \"minimumRangeM\": " << Format_JsonNumber(pattern.fMinimumRange)
						  << ", \"maximumRangeM\": " << Format_JsonNumber(pattern.fMaximumRange) << " }";
				append(operation);
			}

			const bool_t bSourceActionPrefixPreserved =
				pattern.SourceActionIds.size() >= loaded->SourceActionIds.size() &&
				std::equal(
					loaded->SourceActionIds.begin(),
					loaded->SourceActionIds.end(),
					pattern.SourceActionIds.begin());
			const bool_t bPresentationSourcePrefixPreserved =
				pattern.PresentationSources.size() >= loaded->PresentationSources.size() &&
				std::equal(
					loaded->PresentationSources.begin(),
					loaded->PresentationSources.end(),
					pattern.PresentationSources.begin(),
					[](const VALTAN_PRESENTATION_SOURCE_VIEW& Left, const VALTAN_PRESENTATION_SOURCE_VIEW& Right)
					{
						return Left.iSourceActionId == Right.iSourceActionId &&
							   Left.iSequenceIndex == Right.iSequenceIndex && Left.strRole == Right.strRole;
					});

			if (!bSourceActionPrefixPreserved || !bPresentationSourcePrefixPreserved)
			{
				status =
					"Valtan Sequence provenance edit may append exact sources but cannot remove, reorder, or rewrite an existing source: " +
					pattern.strPatternId + ".";
				return false;
			}

			for (size_t iSource = loaded->PresentationSources.size(); iSource < pattern.PresentationSources.size();
				 ++iSource)
			{
				const VALTAN_PRESENTATION_SOURCE_VIEW& Source = pattern.PresentationSources[iSource];
				const bool_t bFirstSource = bManualTest && 0u == iSource && loaded->SourceActionIds.empty() &&
											loaded->PresentationSources.empty();
				const string strExpectedRole = bFirstSource ? "PRIMARY"
															: "REFERENCE_" + std::to_string(Source.iSourceActionId) +
																  "_" + std::to_string(Source.iSequenceIndex);

				if (Source.strRole != strExpectedRole ||
					pattern.SourceActionIds.end() == std::find(
														 pattern.SourceActionIds.begin(),
														 pattern.SourceActionIds.end(),
														 Source.iSourceActionId))
				{
					status =
						"Valtan appended Sequence provenance requires its deterministic exact-tuple role and matching gameplay sourceActionId: " +
						pattern.strPatternId + ".";
					return false;
				}

				ostringstream operation;
				operation << "    { \"op\": \"ADD_PATTERN_SEQUENCE_SOURCE\", "
							 "\"patternId\": "
						  << Quote(pattern.strPatternId) << ", \"sourceActionId\": " << Source.iSourceActionId
						  << ", \"sequenceIndex\": " << Source.iSequenceIndex << ", \"role\": " << Quote(Source.strRole)
						  << " }";
				append(operation);
			}

			for (size_t iSource = loaded->SourceActionIds.size(); iSource < pattern.SourceActionIds.size(); ++iSource)
			{
				const uint32_t iSourceActionId = pattern.SourceActionIds[iSource];
				const bool_t bHasAppendedPresentationSource = std::any_of(
					pattern.PresentationSources.begin() + loaded->PresentationSources.size(),
					pattern.PresentationSources.end(),
					[iSourceActionId](const VALTAN_PRESENTATION_SOURCE_VIEW& Source)
					{
						return Source.iSourceActionId == iSourceActionId;
					});

				if (!bHasAppendedPresentationSource)
				{
					status = "Valtan appended gameplay sourceActionId has no exact presentation source tuple: " +
							 pattern.strPatternId + "/" + std::to_string(iSourceActionId) + ".";
					return false;
				}
			}

			VALTAN_PATTERN_VIEW topologyBaseline;
			const VALTAN_PATTERN_VIEW* loadedTopology = loaded;

			if (bManualTest)
			{
				/* Stage 연결 구조를 계산하기 전에 기존 Stage의 카운터 변경을
				   작업 사본에 반영한다. 카운터를 끄면 이전 연결을 제거한다. 켠 채
				   대상을 바꾸면 카운터 분기를 새 대상으로 연결한 뒤, 최종 연결 관계를
				   기준으로 이전 대상을 삭제할 수 있는지 검사한다. 변경 명령을 내보낼 때는
				   해제를 먼저 보내고 대상 변경은 INSERT 및 역할 변경 뒤에 보낸다. */
				VALTAN_PATTERN_VIEW counterNormalizedLoaded = *loaded;

				for (const VALTAN_STAGE_VIEW& currentStage : pattern.Stages)
				{
					const VALTAN_STAGE_VIEW* const originalLoadedStage =
						Find_ValtanStage(*loaded, currentStage.strStageId);

					if (nullptr == originalLoadedStage)
					{
						continue;
					}

					VALTAN_COUNTER_WINDOW_EDIT currentCounter;
					VALTAN_COUNTER_WINDOW_EDIT loadedCounter;

					if (!ReadValtanCounterWindow(m_valtanPatternTree, pattern, currentStage, currentCounter, status) ||
						!ReadValtanCounterWindow(
							m_loadedValtanPatternTree,
							*loaded,
							*originalLoadedStage,
							loadedCounter,
							status))
					{
						return false;
					}

					const bool targetChanged = currentCounter.enabled && loadedCounter.enabled &&
											   (currentCounter.successPatternId != loadedCounter.successPatternId ||
												currentCounter.successStageId != loadedCounter.successStageId ||
												currentCounter.successActionId != loadedCounter.successActionId ||
												currentCounter.timeoutStageId != loadedCounter.timeoutStageId ||
												currentCounter.timeoutActionId != loadedCounter.timeoutActionId);

					if ((!currentCounter.successPatternId.empty() || !loadedCounter.successPatternId.empty()) &&
						(currentCounter.enabled != loadedCounter.enabled || targetChanged))
					{
						status = "Cross-Pattern Counter windows are preserved read-only during canonical Save: " +
								 pattern.strPatternId + "/" + currentStage.strStageId + ".";
						return false;
					}

					if (loadedCounter.enabled && !currentCounter.enabled)
					{
						ostringstream operation;
						operation << "    { \"op\": \"SET_STAGE_COUNTER_WINDOW\", "
									 "\"patternId\": "
								  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(currentStage.strStageId)
								  << ", \"enabled\": false"
								  << ", \"successStageId\": " << Quote(loadedCounter.successStageId)
								  << ", \"successActionId\": " << Quote(loadedCounter.successActionId)
								  << ", \"timeoutStageId\": " << Quote(loadedCounter.timeoutStageId)
								  << ", \"timeoutActionId\": " << Quote(loadedCounter.timeoutActionId) << " }";
						appendTopology(counterDisableOperations, operation);
						VALTAN_STAGE_VIEW* const normalizedStage =
							Find_ValtanStage(counterNormalizedLoaded, currentStage.strStageId);

						// 판단 4. normalizedStage의 멤버 Branches에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
						if (nullptr == normalizedStage)
						{
							status = "Counter disable baseline lost its stable source Stage: " + pattern.strPatternId +
									 "/" + currentStage.strStageId + ".";
							return false;
						}

						Remove_ValtanFlagActions(*normalizedStage, "boss.flag.counterable");
						std::erase_if(
							normalizedStage->Branches,
							[](const VALTAN_STAGE_BRANCH_VIEW& branch)
							{
								return "COUNTER_HIT" == branch.strOutcome;
							});
						continue;
					}

					if (!currentCounter.enabled || (loadedCounter.enabled && !targetChanged))
					{
						continue;
					}

					ostringstream operation;
					operation << "    { \"op\": \"SET_STAGE_COUNTER_WINDOW\", "
								 "\"patternId\": "
							  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(currentStage.strStageId)
							  << ", \"enabled\": true"
							  << ", \"successStageId\": " << Quote(currentCounter.successStageId)
							  << ", \"successActionId\": " << Quote(currentCounter.successActionId)
							  << ", \"timeoutStageId\": " << Quote(currentCounter.timeoutStageId)
							  << ", \"timeoutActionId\": " << Quote(currentCounter.timeoutActionId) << " }";
					appendTopology(counterEnableOperations, operation);

					if (targetChanged)
					{
						VALTAN_STAGE_VIEW* const normalizedStage =
							Find_ValtanStage(counterNormalizedLoaded, currentStage.strStageId);

						if (nullptr == normalizedStage)
						{
							status = "Counter retarget baseline lost its stable source edge: " + pattern.strPatternId +
									 "/" + currentStage.strStageId + ".";
							return false;
						}

						const auto branch = std::find_if(
							normalizedStage->Branches.begin(),
							normalizedStage->Branches.end(),
							[](const VALTAN_STAGE_BRANCH_VIEW& candidate)
							{
								return "COUNTER_HIT" == candidate.strOutcome;
							});

						if (normalizedStage->Branches.end() == branch)
						{
							status = "Counter retarget baseline lost its stable source edge: " + pattern.strPatternId +
									 "/" + currentStage.strStageId + ".";
							return false;
						}

						branch->strNextActionId = currentCounter.successActionId;

						const auto timeout = std::find_if(
							normalizedStage->Branches.begin(),
							normalizedStage->Branches.end(),
							[](const VALTAN_STAGE_BRANCH_VIEW& candidate)
							{
								return "TIMEOUT" == candidate.strOutcome;
							});

						if (normalizedStage->Branches.end() == timeout)
						{
							status = "Counter retarget baseline lost its stable timeout edge: " + pattern.strPatternId +
									 "/" + currentStage.strStageId + ".";
							return false;
						}

						timeout->strNextActionId = currentCounter.timeoutActionId;
					}
				}

				/* A dependency-free Counter source may itself be removed after the
				   user disables it.  It no longer exists in the current Stage loop,
				   so replay the loaded enabled edge explicitly before topology
				   removal.  Remove_ValtanManualStage admitted the deletion only after
				   the current source had no flag/branch dependency. */
				for (const VALTAN_STAGE_VIEW& loadedStage : loaded->Stages)
				{
					if (nullptr != Find_ValtanStage(pattern, loadedStage.strStageId))
					{
						continue;
					}

					VALTAN_COUNTER_WINDOW_EDIT loadedCounter;

					// 판단 5. Quote도 loadedStage를 사용하므로 먼저 ReadValtanCounterWindow의 결과를 확인한다. 이 경우에는 false를 반환한다.
					if (!ReadValtanCounterWindow(
							m_loadedValtanPatternTree,
							*loaded,
							loadedStage,
							loadedCounter,
							status))
					{
						return false;
					}

					if (!loadedCounter.enabled)
					{
						continue;
					}

					if (!loadedCounter.successPatternId.empty())
					{
						status =
							"Cross-Pattern Counter source removal requires an explicit canonical topology migration: " +
							pattern.strPatternId + "/" + loadedStage.strStageId + ".";
						return false;
					}

					ostringstream operation;
					operation << "    { \"op\": \"SET_STAGE_COUNTER_WINDOW\", "
								 "\"patternId\": "
							  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(loadedStage.strStageId)
							  << ", \"enabled\": false"
							  << ", \"successStageId\": " << Quote(loadedCounter.successStageId)
							  << ", \"successActionId\": " << Quote(loadedCounter.successActionId)
							  << ", \"timeoutStageId\": " << Quote(loadedCounter.timeoutStageId)
							  << ", \"timeoutActionId\": " << Quote(loadedCounter.timeoutActionId) << " }";
					appendTopology(counterDisableOperations, operation);
					VALTAN_STAGE_VIEW* const normalizedStage =
						Find_ValtanStage(counterNormalizedLoaded, loadedStage.strStageId);

					if (nullptr == normalizedStage)
					{
						status = "Counter disable baseline lost its removed source Stage: " + pattern.strPatternId +
								 "/" + loadedStage.strStageId + ".";
						return false;
					}

					Remove_ValtanFlagActions(*normalizedStage, "boss.flag.counterable");
					std::erase_if(
						normalizedStage->Branches,
						[](const VALTAN_STAGE_BRANCH_VIEW& branch)
						{
							return "COUNTER_HIT" == branch.strOutcome;
						});
				}

				if (!Build_ValtanManualStageTopologyPatch(
						m_valtanPatternTree,
						pattern,
						counterNormalizedLoaded,
						manualStagePreCounterTopologyOperations,
						manualStagePostCounterTopologyOperations,
						topologyBaseline,
						status))
				{
					return false;
				}

				loadedTopology = &topologyBaseline;
			}
			else
			{
				const bool stableTopology =
					pattern.Stages.size() == loaded->Stages.size() &&
					std::equal(
						pattern.Stages.begin(),
						pattern.Stages.end(),
						loaded->Stages.begin(),
						[](const VALTAN_STAGE_VIEW& currentStage, const VALTAN_STAGE_VIEW& loadedStage)
						{
							return currentStage.strStageId == loadedStage.strStageId &&
								   currentStage.strActionId == loadedStage.strActionId;
						});

				if (!stableTopology)
				{
					status = "Canonical Pattern Stage topology is read-only: " + pattern.strPatternId + ".";
					return false;
				}
			}

			for (const VALTAN_STAGE_VIEW& stage : pattern.Stages)
			{
				const VALTAN_STAGE_VIEW* loadedStage = Find_ValtanStage(*loadedTopology, stage.strStageId);

				if (nullptr == loadedStage)
				{
					status = "Loaded stage snapshot is missing " + pattern.strPatternId + "/" + stage.strStageId + ".";
					return false;
				}

				bool promotedManualWait = false;

				if (stage.strSequenceRole != loadedStage->strSequenceRole)
				{
					const bool validPromotion =
						bManualTest && "WAIT" == loadedStage->strSequenceRole &&
						("ACTIVE" == stage.strSequenceRole || "WINDUP" == stage.strSequenceRole ||
						 "GROGGY" == stage.strSequenceRole) &&
						stage.strStageKind == stage.strSequenceRole;

					if (!validPromotion)
					{
						status =
							"Only a dependency-free MANUAL_SERVER_TEST WAIT may promote its sequence role while preserving stable IDs: " +
							pattern.strPatternId + "/" + stage.strStageId + ".";
						return false;
					}

					ostringstream operation;
					operation << "    { \"op\": \"PROMOTE_MANUAL_WAIT_STAGE\", "
								 "\"patternId\": "
							  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
							  << ", \"stageRole\": " << Quote(stage.strSequenceRole) << " }";
					appendTopology(stageRoleOperations, operation);
					promotedManualWait = true;
				}

				if (!promotedManualWait && stage.strStageKind != loadedStage->strStageKind)
				{
					if (!bManualTest || ("ACTIVE" != stage.strStageKind && "WINDUP" != stage.strStageKind &&
										 "GROGGY" != stage.strStageKind))
					{
						status = "Only a MANUAL_SERVER_TEST Stage admits ACTIVE, WINDUP, or GROGGY kind authoring: " +
								 pattern.strPatternId + "/" + stage.strStageId + ".";
						return false;
					}

					ostringstream operation;
					operation << "    { \"op\": \"SET_STAGE_KIND\", "
								 "\"patternId\": "
							  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
							  << ", \"stageKind\": " << Quote(stage.strStageKind) << " }";
					appendTopology(stageRoleOperations, operation);
				}

				if (stage.iDurationMs != loadedStage->iDurationMs)
				{
					ostringstream operation;
					operation << "    { \"op\": \"SET_STAGE_DURATION\", "
								 "\"patternId\": "
							  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
							  << ", \"durationMs\": " << stage.iDurationMs << " }";
					append(operation);
				}

				for (const VALTAN_STAGE_BRANCH_VIEW& branch : stage.Branches)
				{
					/* COUNTER_HIT/TIMEOUT and cross-pattern follow-ups keep their
					   typed owners; only an ordinary forward same-pattern retarget
					   is a SET_STAGE_BRANCH edit. */
					if ("COUNTER_HIT" == branch.strOutcome || "TIMEOUT" == branch.strOutcome ||
						branch.strNextPatternId.has_value())
					{
						continue;
					}

					const auto loadedBranch = std::find_if(
						loadedStage->Branches.begin(),
						loadedStage->Branches.end(),
						[&branch](const VALTAN_STAGE_BRANCH_VIEW& candidate)
						{
							return candidate.strOutcome == branch.strOutcome;
						});

					if (loadedStage->Branches.end() == loadedBranch || loadedBranch->strNextPatternId.has_value() ||
						loadedBranch->strNextActionId == branch.strNextActionId)
					{
						continue;
					}

					if (branch.strNextActionId.has_value() &&
						!Is_ForwardValtanStageActionTarget(pattern, stage.strStageId, *branch.strNextActionId))
					{
						status = "Branch retarget target must be a forward same-pattern Stage action: " +
								 pattern.strPatternId + "/" + stage.strStageId + "/" + branch.strOutcome + ".";
						return false;
					}

					ostringstream operation;
					operation << "    { \"op\": \"SET_STAGE_BRANCH\", "
								 "\"patternId\": "
							  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
							  << ", \"outcome\": " << Quote(branch.strOutcome) << ", \"nextActionId\": ";

					if (branch.strNextActionId.has_value())
					{
						operation << Quote(*branch.strNextActionId);
					}
					else
					{
						operation << "null";
					}

					operation << " }";
					append(operation);
				}

				if (!EqualValtanAnimation(stage, *loadedStage))
				{
					if (stage.bSuppressAnimation || stage.ClipOccurrences.empty())
					{
						if ("WAIT" == stage.strSequenceRole || !stage.bSuppressAnimation ||
							!stage.ClipOccurrences.empty() || "NONE" != stage.strAnimationEndPolicy ||
							0u != stage.iAuthoringRepeatCount)
						{
							status = "Animation NONE requires a non-WAIT Stage with no occurrence slots: " +
									 pattern.strPatternId + "/" + stage.strStageId + ".";
							return false;
						}

						ostringstream operation;
						operation << "    { \"op\": \"SET_STAGE_ANIMATION\", "
									 "\"patternId\": "
								  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
								  << ", \"animation\": { \"mode\": \"NONE\" } }";
						append(operation);
					}
					else
					{
						ostringstream animation;
						animation << "{ \"endPolicy\": " << Quote(stage.strAnimationEndPolicy)
								  << ", \"repeatCount\": " << stage.iAuthoringRepeatCount << ", \"occurrences\": [";

						for (size_t slotIndex = 0u; slotIndex < stage.ClipOccurrences.size(); ++slotIndex)
						{
							const VALTAN_CLIP_OCCURRENCE_VIEW& slot = stage.ClipOccurrences[slotIndex];

							if (0u != slotIndex)
							{
								animation << ", ";
							}

							animation << "{ \"clipOccurrenceId\": " << Quote(slot.strClipOccurrenceId)
									  << ", \"clip\": " << Quote(slot.strClipName)
									  << ", \"mappingBasis\": " << Quote(slot.strMappingBasis)
									  << ", \"sourceStartMs\": " << slot.iSourceStartMs
									  << ", \"playMs\": " << slot.iPlayMs
									  << ", \"playRate\": " << Format_JsonNumber(slot.fPlayRate)
									  << ", \"repeatUntilStageEnd\": " << (slot.bLoop ? "true" : "false") << " }";
						}

						animation << "] }";
						ostringstream operation;
						operation << "    { \"op\": \"SET_STAGE_ANIMATION\", "
									 "\"patternId\": "
								  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
								  << ", \"animation\": " << animation.str() << " }";
						append(operation);
					}
				}

				/* Existing source Stages were compared against the original loaded
				   Counter edge before topology replay.  Only an inserted source can
				   first acquire a Counter edge from this synthetic baseline. */
				if (nullptr == Find_ValtanStage(*loaded, stage.strStageId))
				{
					VALTAN_COUNTER_WINDOW_EDIT counter;

					if (!ReadValtanCounterWindow(m_valtanPatternTree, pattern, stage, counter, status))
					{
						return false;
					}

					if (counter.enabled)
					{
						if (!counter.successPatternId.empty())
						{
							status = "Inserted manual Counter Stages cannot invent a cross-Pattern follow-up.";
							return false;
						}

						ostringstream operation;
						operation << "    { \"op\": \"SET_STAGE_COUNTER_WINDOW\", "
									 "\"patternId\": "
								  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
								  << ", \"enabled\": true"
								  << ", \"successStageId\": " << Quote(counter.successStageId)
								  << ", \"successActionId\": " << Quote(counter.successActionId)
								  << ", \"timeoutStageId\": " << Quote(counter.timeoutStageId)
								  << ", \"timeoutActionId\": " << Quote(counter.timeoutActionId) << " }";
						appendTopology(counterEnableOperations, operation);
					}
				}

				if (!EqualValtanCounterProxy(stage.CounterProxy, loadedStage->CounterProxy))
				{
					// 판단 6. stage.CounterProxy가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
					if (!stage.CounterProxy.has_value())
					{
						status = "Counter Box area removal is not supported; delete the Counter box to disable it.";
						return false;
					}

					VALTAN_COUNTER_WINDOW_EDIT counter;

					if (!ReadValtanCounterWindow(m_valtanPatternTree, pattern, stage, counter, status) ||
						!counter.enabled)
					{
						status = "Counter Box area can change only while its Counter window is enabled: " +
								 pattern.strPatternId + "/" + stage.strStageId + ".";
						return false;
					}

					const VALTAN_COUNTER_PROXY_VIEW& proxy = *stage.CounterProxy;
					ostringstream operation;
					operation << "    { \"op\": \"SET_STAGE_COUNTER_PROXY\", "
								 "\"patternId\": "
							  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
							  << ", \"forwardOffsetM\": " << Format_JsonNumber(proxy.fForwardOffsetM)
							  << ", \"rightOffsetM\": " << Format_JsonNumber(proxy.fRightOffsetM)
							  << ", \"radiusM\": " << Format_JsonNumber(proxy.fRadiusM) << " }";
					append(operation);
				}

				const bool counterOwnsTimeout =
					stage.CounterProxy.has_value() || loadedStage->CounterProxy.has_value() ||
					stage.Branches.end() != std::find_if(
												stage.Branches.begin(),
												stage.Branches.end(),
												[](const VALTAN_STAGE_BRANCH_VIEW& branch)
												{
													return "COUNTER_HIT" == branch.strOutcome;
												}) ||
					loadedStage->Branches.end() != std::find_if(
													   loadedStage->Branches.begin(),
													   loadedStage->Branches.end(),
													   [](const VALTAN_STAGE_BRANCH_VIEW& branch)
													   {
														   return "COUNTER_HIT" == branch.strOutcome;
													   });
				const vector<const VALTAN_STAGE_BRANCH_VIEW*> branches =
					CollectValtanNonCounterBranches(stage, counterOwnsTimeout);
				const vector<const VALTAN_STAGE_BRANCH_VIEW*> loadedBranches =
					CollectValtanNonCounterBranches(*loadedStage, counterOwnsTimeout);

				if (branches.size() != loadedBranches.size())
				{
					status = "Loaded non-Counter branch inventory changed: " + pattern.strPatternId + "/" +
							 stage.strStageId + ".";
					return false;
				}

				for (size_t branchIndex = 0u; branchIndex < branches.size(); ++branchIndex)
				{
					const VALTAN_STAGE_BRANCH_VIEW& branch = *branches[branchIndex];
					const VALTAN_STAGE_BRANCH_VIEW& loadedBranch = *loadedBranches[branchIndex];
					const bool_t bImmutableTarget =
						"TIMEOUT" == branch.strOutcome || branch.strNextPatternId.has_value();

					if (branch.strOutcome != loadedBranch.strOutcome ||
						branch.strNextPatternId != loadedBranch.strNextPatternId ||
						(bImmutableTarget && branch.strNextActionId != loadedBranch.strNextActionId))
					{
						status = "Loaded non-Counter branch stable identity changed: " + pattern.strPatternId + "/" +
								 stage.strStageId + ".";
						return false;
					}
				}

				const vector<const VALTAN_STAGE_ACTION_VIEW*> actions = CollectValtanNonCounterActions(stage);
				const vector<const VALTAN_STAGE_ACTION_VIEW*> loadedActions =
					CollectValtanNonCounterActions(*loadedStage);
				const auto actionKey = [](const VALTAN_STAGE_ACTION_VIEW& row)
				{
					return row.strTrigger + "/" + row.strKind + "/" + row.strTargetId;
				};
				const auto serializeAction = [&](const VALTAN_STAGE_ACTION_VIEW& row)
				{
					ostringstream json;
					json << "{ \"trigger\": " << Quote(row.strTrigger) << ", \"kind\": " << Quote(row.strKind)
						 << ", \"targetId\": " << Quote(row.strTargetId)
						 << ", \"value\": " << Format_JsonNumber(row.fValue) << ", \"durationMs\": " << row.iDurationMs
						 << ", \"releaseMode\": " << Quote(row.strReleaseMode)
						 << ", \"speedMps\": " << Format_JsonNumber(row.fSpeedMps)
						 << ", \"yawOffsetDegrees\": " << Format_JsonNumber(row.fYawOffsetDegrees) << " }";
					return json.str();
				};

				for (const auto* saved : loadedActions)
				{
					if (std::none_of(
							actions.begin(),
							actions.end(),
							[&](const auto* row)
							{
								return actionKey(*row) == actionKey(*saved);
							}))
					{
						ostringstream op;
						op << "    { \"op\": \"REMOVE_STAGE_ACTION\", \"patternId\": " << Quote(pattern.strPatternId)
						   << ", \"stageId\": " << Quote(stage.strStageId)
						   << ", \"action\": " << serializeAction(*saved) << " }";
						append(op);
					}
				}

				for (const auto* row : actions)
				{
					const auto saved = std::find_if(
						loadedActions.begin(),
						loadedActions.end(),
						[&](const auto* previous)
						{
							return actionKey(*row) == actionKey(*previous);
						});

					if (saved == loadedActions.end() || serializeAction(*row) != serializeAction(**saved))
					{
						ostringstream op;
						op << "    { \"op\": \"UPSERT_STAGE_ACTION\", \"patternId\": " << Quote(pattern.strPatternId)
						   << ", \"stageId\": " << Quote(stage.strStageId) << ", \"action\": " << serializeAction(*row)
						   << " }";
						append(op);
					}
				}

				const auto serializeCameras = [&](const vector<VALTAN_CAMERA_INVOCATION_VIEW>& rows)
				{
					ostringstream json;
					json << "[";

					for (size_t i = 0; i < rows.size(); ++i)
					{
						const auto& row = rows[i];

						if (i)
						{
							json << ",";
						}

						json << "{\"cameraInvocationId\":" << Quote(row.strCameraInvocationId)
							 << ",\"cameraCueId\":" << Quote(row.strCameraCueId)
							 << ",\"trigger\":" << Quote(row.strTrigger) << ",\"startOffsetMs\":" << row.iStartOffsetMs
							 << ",\"durationPolicy\":" << Quote(row.strDurationPolicy)
							 << ",\"durationMs\":" << row.iDurationMs << "}";
					}

					json << "]";
					return json.str();
				};

				if (serializeCameras(stage.CameraInvocations) != serializeCameras(loadedStage->CameraInvocations))
				{
					ostringstream op;
					op << "    { \"op\": \"SET_STAGE_CAMERAS\", \"patternId\": " << Quote(pattern.strPatternId)
					   << ", \"stageId\": " << Quote(stage.strStageId)
					   << ", \"invocations\": " << serializeCameras(stage.CameraInvocations) << " }";
					append(op);
				}

				const auto appendEnvironment = [&](const char* operation, const char* field, const string& json)
				{
					const string scenePrefix = "{\"sceneProfileOccurrences\":";
					const string lightPrefix = ",\"lightOccurrences\":";
					const auto split = json.find(lightPrefix);
					const string rows =
						string(field) == "sceneProfileOccurrences"
							? json.substr(scenePrefix.size(), split - scenePrefix.size())
							: json.substr(split + lightPrefix.size(), json.size() - split - lightPrefix.size() - 1u);
					ostringstream op;
					op << "    { \"op\": " << Quote(operation) << ", \"patternId\": " << Quote(pattern.strPatternId)
					   << ", \"stageId\": " << Quote(stage.strStageId) << ", \"occurrences\": " << rows << " }";
					append(op);
				};
				const vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE> noScenes;
				const vector<BOSS_STAGE_LIGHT_OCCURRENCE> noLights;
				const auto sceneJson = Serialize_BossStageEnvironment(stage.SceneProfileOccurrences, noLights);
				const auto lightJson = Serialize_BossStageEnvironment(noScenes, stage.LightOccurrences);

				if (sceneJson != Serialize_BossStageEnvironment(loadedStage->SceneProfileOccurrences, noLights))
				{
					appendEnvironment("SET_STAGE_SCENE_PROFILES", "sceneProfileOccurrences", sceneJson);
				}

				if (lightJson != Serialize_BossStageEnvironment(noScenes, loadedStage->LightOccurrences))
				{
					appendEnvironment("SET_STAGE_LIGHTS", "lightOccurrences", lightJson);
				}

				if (stage.strAimTargetPolicy != loadedStage->strAimTargetPolicy ||
					stage.bHasAimEnd != loadedStage->bHasAimEnd || stage.iAimEndMs != loadedStage->iAimEndMs ||
					stage.bHasAimResponseScale != loadedStage->bHasAimResponseScale ||
					stage.fAimResponseScale != loadedStage->fAimResponseScale)
				{
					status = "Stage aim is read-only in this authoring patch: " + pattern.strPatternId + "/" +
							 stage.strStageId + ".";
					return false;
				}

				if (!EqualValtanStageMotion(stage.Motion, loadedStage->Motion))
				{
					const bool typedPortalRush = "VALTAN_WARP" == pattern.strPatternId && stage.Motion.has_value() &&
												 loadedStage->Motion.has_value() &&
												 "PORTAL_TARGET_RUSH" == stage.Motion->strKind &&
												 "PORTAL_TARGET_RUSH" == loadedStage->Motion->strKind;

					if (!typedPortalRush)
					{
						status = "Stage motion changed outside the typed VALTAN_WARP portal-rush owner: " +
								 pattern.strPatternId + "/" + stage.strStageId + ".";
						return false;
					}

					ostringstream operation;
					operation << "    { \"op\": \"SET_STAGE_PORTAL_RUSH_MOTION\", "
								 "\"patternId\": "
							  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
							  << ", \"retargetDelayMs\": " << stage.Motion->iRetargetDelayMs
							  << ", \"speedMps\": " << Format_JsonNumber(stage.Motion->fSpeedMps)
							  << ", \"distanceM\": " << Format_JsonNumber(stage.Motion->fDistance) << " }";
					append(operation);
				}

				const vector<const VALTAN_PRODUCT_EFFECT_CUE_VIEW*> cues = CollectValtanProductCues(stage);
				const vector<const VALTAN_PRODUCT_EFFECT_CUE_VIEW*> loadedCues = CollectValtanProductCues(*loadedStage);
				const auto buildCueJson = [&](const VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue, string& json) -> bool
				{
					const auto clip = std::find_if(
						stage.ClipOccurrences.begin(),
						stage.ClipOccurrences.end(),
						[&cue](const VALTAN_CLIP_OCCURRENCE_VIEW& candidate)
						{
							return candidate.strClipOccurrenceId == cue.strClipOccurrenceId;
						});

					if ((!cue.bUsesStageClock && stage.ClipOccurrences.end() == clip) || !cue.bHasExplicitScalePolicy)
					{
						status = "Effect cue serialization lost its exact clip occurrence or explicit scale policy: " +
								 cue.strOccurrenceId + ".";
						return false;
					}

					ostringstream cueJson;
					const string playbackOffset =
						cue.bHasPlaybackOffset ? ", \"playbackOffsetMs\": " + std::to_string(cue.iPlaybackOffsetMs)
											   : "";

					cueJson << "{ \"cueId\": " << Quote(cue.strBindingId)
							<< ", \"occurrenceId\": " << Quote(cue.strOccurrenceId)
							<< ", \"effectAssetId\": " << Quote(cue.strEffectAssetId);

					if (cue.bUsesStageClock)
					{
						cueJson << ", \"timingBasis\": \"STAGE_CLOCK\", \"stageOffsetMs\": " << cue.iStageOffsetMs;

						if (cue.bHasSourceEnd)
						{
							cueJson << ", \"stageEndMs\": " << cue.iSourceEndMs;
						}

						cueJson << playbackOffset;
					}
					else
					{
						cueJson << ", \"clipOccurrenceId\": " << Quote(cue.strClipOccurrenceId)
								<< ", \"sourceStartMs\": " << cue.iSourceStartMs << playbackOffset
								<< ", \"sourceEndMs\": "
								<< (cue.bHasSourceEnd ? std::to_string(cue.iSourceEndMs) : string("null"));
					}

					cueJson << ", \"anchorSlotId\": " << Quote(cue.strAnchorSlotId)
							<< ", \"followPolicy\": " << Quote(cue.strFollowPolicy)
							<< ", \"stopPolicy\": " << Quote(cue.strStopPolicy)
							<< ", \"repeatPolicy\": " << Quote(cue.strRepeatPolicy)
							<< ", \"localTransform\": { \"position\": ["
							<< Format_JsonNumber(cue.LocalTransform.vPosition.x) << ", "
							<< Format_JsonNumber(cue.LocalTransform.vPosition.y) << ", "
							<< Format_JsonNumber(cue.LocalTransform.vPosition.z) << "], \"rotationDegrees\": ["
							<< Format_JsonNumber(cue.LocalTransform.vRotationDegrees.x) << ", "
							<< Format_JsonNumber(cue.LocalTransform.vRotationDegrees.y) << ", "
							<< Format_JsonNumber(cue.LocalTransform.vRotationDegrees.z) << "], \"scale\": ["
							<< Format_JsonNumber(cue.LocalTransform.vScale.x) << ", "
							<< Format_JsonNumber(cue.LocalTransform.vScale.y) << ", "
							<< Format_JsonNumber(cue.LocalTransform.vScale.z)
							<< "] }, "
							   "\"scalePolicy\": { \"kind\": "
							<< Quote(cue.strScalePolicy);

					if ("OWNER_RELATIVE" != cue.strScalePolicy)
					{
						cueJson << ", \"worldScale\": [" << Format_JsonNumber(cue.vWorldScale.x) << ", "
								<< Format_JsonNumber(cue.vWorldScale.y) << ", " << Format_JsonNumber(cue.vWorldScale.z)
								<< "]";
					}

					cueJson << " }";

					if (!cue.bUsesStageClock)
					{
						cueJson << ", \"mappingBasis\": " << Quote(clip->strMappingBasis);
					}

					cueJson << " }";
					json = cueJson.str();
					return true;
				};

				for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW* const loadedCue : loadedCues)
				{
					const auto currentCue = std::find_if(
						cues.begin(),
						cues.end(),
						[loadedCue](const VALTAN_PRODUCT_EFFECT_CUE_VIEW* const row)
						{
							return row->strBindingId == loadedCue->strBindingId &&
								   row->strOccurrenceId == loadedCue->strOccurrenceId;
						});

					if (cues.end() != currentCue)
					{
						continue;
					}

					ostringstream operation;
					operation << "    { \"op\": \"REMOVE_EFFECT_CUE\", "
								 "\"patternId\": "
							  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
							  << ", \"actionId\": " << Quote(stage.strActionId)
							  << ", \"cueId\": " << Quote(loadedCue->strBindingId)
							  << ", \"occurrenceId\": " << Quote(loadedCue->strOccurrenceId)
							  << ", \"effectAssetId\": " << Quote(loadedCue->strEffectAssetId)
							  << ", \"clipOccurrenceId\": " << Quote(loadedCue->strClipOccurrenceId) << " }";
					effectCueRemoveOperations.push_back(operation.str());
				}

				for (const VALTAN_PRODUCT_EFFECT_CUE_VIEW* const cue : cues)
				{
					const auto loadedCue = std::find_if(
						loadedCues.begin(),
						loadedCues.end(),
						[cue](const VALTAN_PRODUCT_EFFECT_CUE_VIEW* const row)
						{
							return row->strBindingId == cue->strBindingId &&
								   row->strOccurrenceId == cue->strOccurrenceId;
						});

					if (loadedCues.end() != loadedCue && EqualValtanCue(**loadedCue, *cue))
					{
						continue;
					}

					if (loadedCues.end() != loadedCue && EqualValtanCueExceptLocalYaw(**loadedCue, *cue))
					{
						ostringstream operation;
						operation << "    { \"op\": \"SET_EFFECT_CUE_LOCAL_YAW\", "
									 "\"patternId\": "
								  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
								  << ", \"occurrenceId\": " << Quote(cue->strOccurrenceId) << ", \"localYawDegrees\": "
								  << Format_JsonNumber(cue->LocalTransform.vRotationDegrees.y) << " }";
						effectCueUpsertOperations.push_back(operation.str());
						continue;
					}

					string cueJson;

					if (!buildCueJson(*cue, cueJson))
					{
						return false;
					}

					ostringstream operation;

					if (loadedCues.end() == loadedCue)
					{
						operation << "    { \"op\": \"ADD_EFFECT_CUE\", "
									 "\"patternId\": "
								  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
								  << ", \"actionId\": " << Quote(stage.strActionId) << ", \"cue\": " << cueJson << " }";
					}
					else
					{
						operation << "    { \"op\": \"UPDATE_EFFECT_CUE\", "
									 "\"patternId\": "
								  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
								  << ", \"actionId\": " << Quote(stage.strActionId)
								  << ", \"cueId\": " << Quote(cue->strBindingId)
								  << ", \"occurrenceId\": " << Quote(cue->strOccurrenceId) << ", \"cue\": " << cueJson
								  << " }";
					}

					effectCueUpsertOperations.push_back(operation.str());
				}

				/* Combat-object geometry belongs to Valtan.combatobjects.json, but its
				   Pattern/Stage ownership is joined here.  Preserve every other object
				   field and emit only exact stable-ID RING radius edits. */
				const auto serializeSummons = [&](const vector<VALTAN_COMBAT_OBJECT_EFFECT_VIEW>& rows)
				{
					ostringstream json;
					json << "[";

					for (size_t i = 0; i < rows.size(); ++i)
					{
						const auto& row = rows[i];

						if (i)
						{
							json << ",";
						}

						json << "{\"combatObjectArchetypeId\":" << Quote(row.strCombatObjectArchetypeId)
							 << ",\"trigger\":" << Quote(row.strTrigger) << ",\"count\":" << row.iSpawnValue
							 << ",\"volleyPolicy\":" << Quote(row.strVolleyPolicy)
							 << ",\"volleyLayout\":" << Quote(row.strVolleyLayout)
							 << ",\"radiusM\":" << Format_JsonNumber(row.fVolleyRadiusM)
							 << ",\"startAngleDegrees\":" << Format_JsonNumber(row.fVolleyStartAngleDegrees)
							 << ",\"angleStepDegrees\":" << Format_JsonNumber(row.fVolleyAngleStepDegrees)
							 << ",\"maximumTotalObjects\":" << row.iVolleyMaximumTotalObjects
							 << ",\"spawnCount\":" << row.iSpawnScheduleCount
							 << ",\"firstSpawnOffsetMs\":" << row.iFirstSpawnOffsetMs
							 << ",\"spawnIntervalMs\":" << row.iSpawnIntervalMs << ",\"lifetimeMs\":" << row.iLifetimeMs
							 << "}";
					}

					json << "]";
					return json.str();
				};

				for (const auto& object : stage.CombatObjectEffects)
				{
					const auto clone = std::find_if(
						m_valtanSummonClones.begin(),
						m_valtanSummonClones.end(),
						[&](const auto& row)
						{
							return row.archetypeId == object.strCombatObjectArchetypeId;
						});

					// 판단 7. m_valtanSummonClones의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
					if (clone == m_valtanSummonClones.end())
					{
						continue;
					}

					ostringstream op;
					op << "    {\"op\":\"CLONE_COMBAT_OBJECT\",\"patternId\":" << Quote(pattern.strPatternId)
					   << ",\"stageId\":" << Quote(stage.strStageId) << ",\"actionId\":" << Quote(stage.strActionId)
					   << ",\"sourceCombatObjectArchetypeId\":" << Quote(clone->sourceArchetypeId)
					   << ",\"combatObjectArchetypeId\":" << Quote(object.strCombatObjectArchetypeId)
					   << ",\"clientVisualId\":" << Quote(object.strClientVisualId)
					   << ",\"eventId\":" << Quote("event." + object.strCombatObjectArchetypeId)
					   << ",\"lifetimeMs\":" << object.iLifetimeMs << ",\"hitShapes\":[";

					for (size_t index = 0; index < object.Hits.size(); ++index)
					{
						if (index)
						{
							op << ',';
						}

						const auto& hit = object.Hits[index];
						op << "{\"shape\":" << Quote(hit.strHitShape)
						   << ",\"innerRadiusM\":" << Format_JsonNumber(hit.fInnerRadiusM)
						   << ",\"outerRadiusM\":" << Format_JsonNumber(hit.fOuterRadiusM) << '}';
					}

					op << "]}";
					append(op);
				}

				if (serializeSummons(stage.CombatObjectEffects) != serializeSummons(loadedStage->CombatObjectEffects))
				{
					ostringstream op;
					op << "    { \"op\": \"SET_STAGE_SUMMONS\", \"patternId\": " << Quote(pattern.strPatternId)
					   << ", \"stageId\": " << Quote(stage.strStageId)
					   << ", \"summons\": " << serializeSummons(stage.CombatObjectEffects) << " }";
					append(op);
				}

				for (const auto& object : stage.CombatObjectEffects)
				{
					const auto foundObject = std::find_if(
						loadedStage->CombatObjectEffects.begin(),
						loadedStage->CombatObjectEffects.end(),
						[&](const auto& saved)
						{
							return saved.strCombatObjectArchetypeId == object.strCombatObjectArchetypeId &&
								   saved.strTrigger == object.strTrigger;
						});

					if (foundObject == loadedStage->CombatObjectEffects.end())
					{
						continue;
					}

					const auto& loadedObject = *foundObject;
					const bool objectIdentityChanged =
						object.strCombatObjectArchetypeId != loadedObject.strCombatObjectArchetypeId ||
						object.strClientVisualId != loadedObject.strClientVisualId ||
						object.strEffectAssetId != loadedObject.strEffectAssetId ||
						object.strTrigger != loadedObject.strTrigger || object.strKind != loadedObject.strKind ||
						object.strOriginPolicy != loadedObject.strOriginPolicy ||
						object.strDirectionPolicy != loadedObject.strDirectionPolicy ||
						object.fSpeedMps != loadedObject.fSpeedMps ||
						object.fMaximumDistanceM != loadedObject.fMaximumDistanceM ||
						object.HitIds != loadedObject.HitIds || object.Hits.size() != loadedObject.Hits.size() ||
						object.PresentationEvents.size() != loadedObject.PresentationEvents.size() ||
						object.bHasHitAnchor != loadedObject.bHasHitAnchor ||
						object.strHitAnchorKind != loadedObject.strHitAnchorKind ||
						object.fHitAnchorForwardOffsetM != loadedObject.fHitAnchorForwardOffsetM ||
						object.fHitAnchorRightOffsetM != loadedObject.fHitAnchorRightOffsetM ||
						object.fHitAnchorYawOffsetDegrees != loadedObject.fHitAnchorYawOffsetDegrees ||
						object.bHasHitActivation != loadedObject.bHasHitActivation ||
						object.iHitActivationStartMs != loadedObject.iHitActivationStartMs ||
						object.iHitActivationLifetimeMs != loadedObject.iHitActivationLifetimeMs;

					if (objectIdentityChanged)
					{
						status =
							"Combat-object stable fields changed outside their typed owner: " + pattern.strPatternId +
							"/" + stage.strStageId + ".";
						return false;
					}

					for (size_t eventIndex = 0u; eventIndex < object.PresentationEvents.size(); ++eventIndex)
					{
						if (object.PresentationEvents[eventIndex].strPresentationEventId !=
								loadedObject.PresentationEvents[eventIndex].strPresentationEventId ||
							(object.PresentationEvents[eventIndex].iAtMs !=
								 loadedObject.PresentationEvents[eventIndex].iAtMs &&
							 !(object.PresentationEvents[eventIndex].strPresentationEventId ==
								   object.strPreparationEventId &&
							   !object.OwnerHitChain && object.Hits.size() == 1u && loadedObject.Hits.size() == 1u &&
							   int64_t(object.PresentationEvents[eventIndex].iAtMs) -
									   loadedObject.PresentationEvents[eventIndex].iAtMs ==
								   int64_t(object.Hits[0].iAtMs) - loadedObject.Hits[0].iAtMs)))
						{
							status = "Combat-object presentation event changed outside its typed owner.";
							return false;
						}
					}

					for (size_t hitIndex = 0u; hitIndex < object.Hits.size(); ++hitIndex)
					{
						const VALTAN_COMBAT_OBJECT_HIT_VIEW& objectHit = object.Hits[hitIndex];
						const VALTAN_COMBAT_OBJECT_HIT_VIEW& loadedHit = loadedObject.Hits[hitIndex];

						if (objectHit.strHitId != loadedHit.strHitId || objectHit.strHitShape != loadedHit.strHitShape)
						{
							status = "Combat-object hit stable identity changed outside its typed owner.";
							return false;
						}

						const uint32_t chainDelay = object.OwnerHitChain ? object.OwnerHitChain->iDelayMs : 0u;
						const uint32_t loadedChainDelay =
							loadedObject.OwnerHitChain ? loadedObject.OwnerHitChain->iDelayMs : 0u;

						if (objectHit.iAtMs != loadedHit.iAtMs || objectHit.fPushRangeM != loadedHit.fPushRangeM ||
							objectHit.iPushMs != loadedHit.iPushMs || objectHit.bKnockdown != loadedHit.bKnockdown ||
							objectHit.iDownMs != loadedHit.iDownMs || chainDelay != loadedChainDelay ||
							(objectHit.strHitShape == "CIRCLE" && objectHit.fOuterRadiusM != loadedHit.fOuterRadiusM))
						{
							ostringstream operation;
							operation << "    { \"op\": \"SET_COMBAT_OBJECT_IMPACT\", \"patternId\": "
									  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
									  << ", \"combatObjectArchetypeId\": " << Quote(object.strCombatObjectArchetypeId)
									  << ", \"hitId\": " << Quote(objectHit.strHitId)
									  << ", \"atMs\": " << objectHit.iAtMs
									  << ", \"innerRadiusM\": " << Format_JsonNumber(objectHit.fInnerRadiusM)
									  << ", \"outerRadiusM\": " << Format_JsonNumber(objectHit.fOuterRadiusM)
									  << ", \"pushRangeM\": " << Format_JsonNumber(objectHit.fPushRangeM)
									  << ", \"pushMs\": " << objectHit.iPushMs
									  << ", \"knockdown\": " << (objectHit.bKnockdown ? "true" : "false")
									  << ", \"downMs\": " << objectHit.iDownMs << ", \"chainDelayMs\": " << chainDelay
									  << " }";

							if (emittedObjectImpactHits
									.insert(object.strCombatObjectArchetypeId + "\n" + objectHit.strHitId)
									.second)
							{
								append(operation);
							}

							continue;
						}

						const bool radiiChanged = objectHit.fInnerRadiusM != loadedHit.fInnerRadiusM ||
												  objectHit.fOuterRadiusM != loadedHit.fOuterRadiusM;

						if (!radiiChanged)
						{
							continue;
						}

						// 판단 8. objectHit.fInnerRadiusM가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
						if ("RING" != objectHit.strHitShape || !std::isfinite(objectHit.fInnerRadiusM) ||
							!std::isfinite(objectHit.fOuterRadiusM) || objectHit.fInnerRadiusM < 0.f ||
							objectHit.fInnerRadiusM >= objectHit.fOuterRadiusM || objectHit.fOuterRadiusM > 100000.f)
						{
							status = "Combat-object RING radii are invalid or a non-RING hit changed.";
							return false;
						}

						ostringstream operation;
						operation << "    { \"op\": \"SET_COMBAT_OBJECT_RING_HIT\", "
									 "\"patternId\": "
								  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
								  << ", \"combatObjectArchetypeId\": " << Quote(object.strCombatObjectArchetypeId)
								  << ", \"hitId\": " << Quote(objectHit.strHitId)
								  << ", \"innerRadiusM\": " << Format_JsonNumber(objectHit.fInnerRadiusM)
								  << ", \"outerRadiusM\": " << Format_JsonNumber(objectHit.fOuterRadiusM) << " }";
						append(operation);
					}
				}

				const bool hitChanged =
					stage.strHitShape != loadedStage->strHitShape ||
					stage.fHitOuterRadius != loadedStage->fHitOuterRadius ||
					stage.fHitInnerRadius != loadedStage->fHitInnerRadius ||
					stage.fHitAngleDegrees != loadedStage->fHitAngleDegrees ||
					stage.fHitLength != loadedStage->fHitLength || stage.fHitHalfWidth != loadedStage->fHitHalfWidth ||
					stage.iHitCount != loadedStage->iHitCount || stage.iHitIntervalMs != loadedStage->iHitIntervalMs ||
					stage.iHitDelayMs != loadedStage->iHitDelayMs || stage.HitOffsetsMs != loadedStage->HitOffsetsMs ||
					stage.AttackContacts != loadedStage->AttackContacts ||
					stage.bHasHitAnchor != loadedStage->bHasHitAnchor ||
					stage.strHitAnchorKind != loadedStage->strHitAnchorKind ||
					stage.fHitAnchorForwardOffsetM != loadedStage->fHitAnchorForwardOffsetM ||
					stage.fHitAnchorRightOffsetM != loadedStage->fHitAnchorRightOffsetM ||
					stage.fHitAnchorYawOffsetDegrees != loadedStage->fHitAnchorYawOffsetDegrees ||
					stage.bHasHitActivation != loadedStage->bHasHitActivation ||
					stage.iHitActivationStartMs != loadedStage->iHitActivationStartMs ||
					stage.iHitActivationLifetimeMs != loadedStage->iHitActivationLifetimeMs ||
					stage.strServerDamageProfileId != loadedStage->strServerDamageProfileId ||
					stage.fPushRangeM != loadedStage->fPushRangeM || stage.iPushMs != loadedStage->iPushMs ||
					stage.bKnockdown != loadedStage->bKnockdown || stage.iDownMs != loadedStage->iDownMs ||
					stage.strPlayerResponse != loadedStage->strPlayerResponse ||
					stage.strAttachmentSlot != loadedStage->strAttachmentSlot;

				if (!hitChanged)
				{
					continue;
				}

				ostringstream hit;
				hit << "{ \"shape\": { \"kind\": " << Quote(stage.strHitShape);

				if (stage.strHitShape == "CIRCLE")
				{
					hit << ", \"outerRadiusM\": " << Format_JsonNumber(stage.fHitOuterRadius);
				}
				else if (stage.strHitShape == "RING")
				{
					hit << ", \"innerRadiusM\": " << Format_JsonNumber(stage.fHitInnerRadius)
						<< ", \"outerRadiusM\": " << Format_JsonNumber(stage.fHitOuterRadius);
				}
				else if (stage.strHitShape == "CONE")
				{
					hit << ", \"angleDegrees\": " << Format_JsonNumber(stage.fHitAngleDegrees)
						<< ", \"lengthM\": " << Format_JsonNumber(stage.fHitLength);
				}
				else if (
					stage.strHitShape == "BOX" || stage.strHitShape == "CROSS" || stage.strHitShape == "SIX_DIRECTIONS")
				{
					hit << ", \"lengthM\": " << Format_JsonNumber(stage.fHitLength)
						<< ", \"halfWidthM\": " << Format_JsonNumber(stage.fHitHalfWidth);
				}

				hit << " }";

				if (stage.strHitShape != "NONE")
				{
					if (stage.bHasHitActivation)
					{
						hit << ", \"activation\": { \"kind\": \"ACTIVE_WINDOW\", "
							   "\"startMs\": "
							<< stage.iHitActivationStartMs << ", \"lifetimeMs\": " << stage.iHitActivationLifetimeMs
							<< ", \"perTargetPolicy\": \"ONCE\" }";
					}
					else if (!stage.HitOffsetsMs.empty())
					{
						hit << ", \"schedule\": { \"kind\": \"EXPLICIT_OFFSETS\", \"offsetsMs\": [";

						for (size_t offset = 0u; offset < stage.HitOffsetsMs.size(); ++offset)
						{
							if (0u != offset)
							{
								hit << ", ";
							}

							hit << stage.HitOffsetsMs[offset];
						}

						hit << "] }";
					}
					else
					{
						hit << ", \"schedule\": { \"kind\": \"INTERVAL\", "
							   "\"count\": "
							<< stage.iHitCount << ", \"firstOffsetMs\": " << stage.iHitDelayMs
							<< ", \"intervalMs\": " << stage.iHitIntervalMs << " }";
					}

					if (!stage.AttackContacts.empty())
					{
						hit << ", \"contacts\": " << Serialize_ValtanStageAttackContacts(stage.AttackContacts);
					}

					if (stage.bHasHitAnchor)
					{
						hit << ", \"anchor\": { \"kind\": " << Quote(stage.strHitAnchorKind)
							<< ", \"forwardOffsetM\": " << Format_JsonNumber(stage.fHitAnchorForwardOffsetM)
							<< ", \"rightOffsetM\": " << Format_JsonNumber(stage.fHitAnchorRightOffsetM)
							<< ", \"yawOffsetDegrees\": " << Format_JsonNumber(stage.fHitAnchorYawOffsetDegrees)
							<< " }";
					}

					hit << ", \"serverDamageProfileId\": " << Quote(stage.strServerDamageProfileId)
						<< ", \"pushRangeM\": " << Format_JsonNumber(stage.fPushRangeM)
						<< ", \"pushMs\": " << stage.iPushMs
						<< ", \"knockdown\": " << (stage.bKnockdown ? "true" : "false")
						<< ", \"downMs\": " << stage.iDownMs;

					if ("CAPTURE" == stage.strPlayerResponse)
					{
						hit << ", \"playerResponse\": \"CAPTURE\""
							<< ", \"attachmentSlot\": " << Quote(stage.strAttachmentSlot);

						if (stage.GripLocalOffset.has_value())
						{
							hit << ", \"gripLocalOffset\": { \"forwardM\": "
								<< Format_JsonNumber(stage.GripLocalOffset->fForwardM)
								<< ", \"upM\": " << Format_JsonNumber(stage.GripLocalOffset->fUpM)
								<< ", \"rightM\": " << Format_JsonNumber(stage.GripLocalOffset->fRightM) << " }";
						}
					}
				}

				hit << " }";
				ostringstream operation;
				operation << "    { \"op\": \"SET_STAGE_HIT\", "
							 "\"patternId\": "
						  << Quote(pattern.strPatternId) << ", \"stageId\": " << Quote(stage.strStageId)
						  << ", \"hit\": " << hit.str() << " }";
				append(operation);
			}
		}
	}

	const bool volleyChanged =
		m_valtanAxeVolley.countPerResolvedTarget != m_loadedValtanAxeVolley.countPerResolvedTarget ||
		m_valtanAxeVolley.layoutKind != m_loadedValtanAxeVolley.layoutKind ||
		m_valtanAxeVolley.radiusM != m_loadedValtanAxeVolley.radiusM ||
		m_valtanAxeVolley.startAngleDegrees != m_loadedValtanAxeVolley.startAngleDegrees ||
		m_valtanAxeVolley.angleStepDegrees != m_loadedValtanAxeVolley.angleStepDegrees ||
		m_valtanAxeVolley.allowOverlap != m_loadedValtanAxeVolley.allowOverlap ||
		m_valtanAxeVolley.maximumTotalObjects != m_loadedValtanAxeVolley.maximumTotalObjects ||
		m_valtanAxeVolley.spawnScheduleKind != m_loadedValtanAxeVolley.spawnScheduleKind ||
		m_valtanAxeVolley.spawnCount != m_loadedValtanAxeVolley.spawnCount ||
		m_valtanAxeVolley.spawnFirstOffsetMs != m_loadedValtanAxeVolley.spawnFirstOffsetMs ||
		m_valtanAxeVolley.spawnIntervalMs != m_loadedValtanAxeVolley.spawnIntervalMs ||
		m_valtanAxeVolley.arenaRandomKind != m_loadedValtanAxeVolley.arenaRandomKind ||
		m_valtanAxeVolley.arenaAnchor != m_loadedValtanAxeVolley.arenaAnchor ||
		m_valtanAxeVolley.arenaRandomCount != m_loadedValtanAxeVolley.arenaRandomCount ||
		m_valtanAxeVolley.arenaRandomRadiusM != m_loadedValtanAxeVolley.arenaRandomRadiusM ||
		m_valtanAxeVolley.arenaHeightToleranceM != m_loadedValtanAxeVolley.arenaHeightToleranceM;

	if (volleyChanged)
	{
		ostringstream operation;
		operation << "    { \"op\": \"SET_AXE_VOLLEY\", "
					 "\"patternId\": "
				  << Quote(m_valtanAxeVolley.patternId) << ", \"stageId\": " << Quote(m_valtanAxeVolley.stageId)
				  << ", \"eventId\": " << Quote(m_valtanAxeVolley.eventId)
				  << ", \"countPerResolvedTarget\": " << m_valtanAxeVolley.countPerResolvedTarget
				  << ", \"layout\": { \"kind\": " << Quote(m_valtanAxeVolley.layoutKind);

		if (m_valtanAxeVolley.layoutKind == "RADIAL_AROUND_TARGET")
		{
			operation << ", \"radiusM\": " << Format_JsonNumber(m_valtanAxeVolley.radiusM)
					  << ", \"startAngleDegrees\": " << Format_JsonNumber(m_valtanAxeVolley.startAngleDegrees)
					  << ", \"angleStepDegrees\": " << Format_JsonNumber(m_valtanAxeVolley.angleStepDegrees);
		}

		operation << " }, \"allowOverlap\": " << (m_valtanAxeVolley.allowOverlap ? "true" : "false")
				  << ", \"maximumTotalObjects\": " << m_valtanAxeVolley.maximumTotalObjects
				  << ", \"spawnSchedule\": { \"kind\": " << Quote(m_valtanAxeVolley.spawnScheduleKind)
				  << ", \"count\": " << m_valtanAxeVolley.spawnCount
				  << ", \"firstOffsetMs\": " << m_valtanAxeVolley.spawnFirstOffsetMs
				  << ", \"intervalMs\": " << m_valtanAxeVolley.spawnIntervalMs
				  << " }, \"arenaRandom\": { \"kind\": " << Quote(m_valtanAxeVolley.arenaRandomKind);

		if ("RANDOM_NAVIGABLE_CIRCLE" == m_valtanAxeVolley.arenaRandomKind)
		{
			operation << ", \"anchor\": " << Quote(m_valtanAxeVolley.arenaAnchor)
					  << ", \"count\": " << m_valtanAxeVolley.arenaRandomCount
					  << ", \"radiusM\": " << Format_JsonNumber(m_valtanAxeVolley.arenaRandomRadiusM)
					  << ", \"heightToleranceM\": " << Format_JsonNumber(m_valtanAxeVolley.arenaHeightToleranceM);
		}

		operation << " } }";
		append(operation);
	}

	/* Counter and manual Stage topology are not per-field serialization.
	   Disable old edges, add stable identities, retag their roles, then
	   enable/retarget before removing or moving old identities.  This keeps an
	   old success target alive until its Counter branch has moved away. */
	vector<string> orderedOperations;
	orderedOperations.reserve(
		counterDisableOperations.size() + manualStagePreCounterTopologyOperations.size() + stageRoleOperations.size() +
		counterEnableOperations.size() + effectCueRemoveOperations.size() +
		manualStagePostCounterTopologyOperations.size() + operations.size() + effectCueUpsertOperations.size());
	orderedOperations.insert(orderedOperations.end(), counterDisableOperations.begin(), counterDisableOperations.end());
	orderedOperations.insert(
		orderedOperations.end(),
		manualStagePreCounterTopologyOperations.begin(),
		manualStagePreCounterTopologyOperations.end());
	orderedOperations.insert(orderedOperations.end(), stageRoleOperations.begin(), stageRoleOperations.end());
	orderedOperations.insert(orderedOperations.end(), counterEnableOperations.begin(), counterEnableOperations.end());
	orderedOperations.insert(
		orderedOperations.end(),
		effectCueRemoveOperations.begin(),
		effectCueRemoveOperations.end());
	orderedOperations.insert(
		orderedOperations.end(),
		manualStagePostCounterTopologyOperations.begin(),
		manualStagePostCounterTopologyOperations.end());
	orderedOperations.insert(orderedOperations.end(), operations.begin(), operations.end());
	orderedOperations.insert(
		orderedOperations.end(),
		effectCueUpsertOperations.begin(),
		effectCueUpsertOperations.end());
	operations = std::move(orderedOperations);

	ostringstream document;
	document << "{\n  \"schema\": \"lostark.valtan-tuning-draft-patch\",\n"
				"  \"formatVersion\": 1,\n  \"sourceRevision\": "
			 << Quote(m_valtanSourceRevision) << ",\n  \"operations\": [\n";

	for (size_t index = 0u; index < operations.size(); ++index)
	{
		document << operations[index] << (index + 1u == operations.size() ? "\n" : ",\n");
	}

	document << "  ]\n}\n";
	output = document.str();
	status = "Valtan stable-ID draft contains " + std::to_string(operations.size()) + " operation(s).";

	return true;
}

// 호출 위치 · CBalanceTool::Save_ValtanCanonicalProduct
// result.command 값이 expectedCommand와 다른 경우 false를 반환한다.
bool CBalanceTool::RunValtanDraftCommand(
	const wchar_t* const mode, string& status, const VALTAN_COMPOSITION_OWNER_DRAFTS* const pOwnerDrafts)
{
	if (nullptr == mode ||
		(0 != std::wcscmp(mode, L"ValidateDraft") && 0 != std::wcscmp(mode, L"SaveAuthoring") &&
		 0 != std::wcscmp(mode, L"CommitCanonicalDraft") && 0 != std::wcscmp(mode, L"PublishCandidate")))
	{
		status = "Unsupported Valtan draft command.";
		return false;
	}

	const bool writesCanonicalOrCandidate = 0 == std::wcscmp(mode, L"SaveAuthoring") ||
											0 == std::wcscmp(mode, L"CommitCanonicalDraft") ||
											0 == std::wcscmp(mode, L"PublishCandidate");

	if (writesCanonicalOrCandidate && Is_ServerRuntimeSetPublishRunning())
	{
		status =
			"PUBLISH_BUSY: the synchronous Valtan writer is blocked while the full DataOnly publisher is running or unobservable.";
		return false;
	}

	if (writesCanonicalOrCandidate && VALTAN_SAVE_JOB_STATE::IDLE != m_valtanSaveJobState)
	{
		status = "SAVE_BUSY: the legacy synchronous writer cannot overlap an asynchronous Valtan Save receipt.";
		return false;
	}

	const bool requiresValidatedSplitJoin = 0 == std::wcscmp(mode, L"SaveAuthoring") ||
											0 == std::wcscmp(mode, L"CommitCanonicalDraft") ||
											0 == std::wcscmp(mode, L"PublishCandidate");

	if (requiresValidatedSplitJoin && VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED != m_valtanSourceJoin.state)
	{
		status = "Command blocked: Server Gameplay and Pattern Presentation split "
				 "sources do not have a pipeline-validated strict join.";
		return false;
	}

	string patchText;

	if (!BuildValtanDraftPatch(patchText, status))
	{
		return false;
	}

	error_code pathError;
	const std::filesystem::path temporaryDirectory = std::filesystem::temp_directory_path(pathError);

	if (pathError)
	{
		status = "Could not resolve a temporary Valtan draft directory: " + pathError.message() + ".";
		return false;
	}

	const wstring temporaryStem =
		L"LostArk.ValtanDraft." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
	const std::filesystem::path patchPath = temporaryDirectory / (temporaryStem + L".json");
	vector<std::filesystem::path> temporaryPaths{patchPath};
	const auto CleanupTemporaryPaths = [&temporaryPaths]()
	{
		for (const std::filesystem::path& path : temporaryPaths)
		{
			error_code cleanupError;
			std::filesystem::remove(path, cleanupError);
		}
	};

	if (!DurableWrite(patchPath, patchText, status))
	{
		return false;
	}

	wstring arguments = L"-Mode " + wstring(mode) + L" -DraftPatchPath \"" + patchPath.wstring() + L"\"";

	if (0 == std::wcscmp(mode, L"CommitCanonicalDraft"))
	{
		arguments += L" -LockTimeoutSeconds " + std::to_wstring(VALTAN_CANONICAL_SAVE_LOCK_TIMEOUT_SECONDS);
	}

	// 판단 1. pOwnerDrafts의 참조를 얻은 경우에만 멤버 patternSoundBaselineBytes에 접근한다.
	if (nullptr != pOwnerDrafts)
	{
		if (0 != std::wcscmp(mode, L"CommitCanonicalDraft"))
		{
			CleanupTemporaryPaths();
			status = "Composition owner drafts are valid only for one canonical Save.";
			return false;
		}

		const bool hasPatternSoundBaseline = !pOwnerDrafts->patternSoundBaselineBytes.empty();
		const bool hasPatternSoundCandidate = !pOwnerDrafts->patternSoundCandidateBytes.empty();
		const bool hasCombatObjectSoundBaseline = !pOwnerDrafts->combatObjectSoundBaselineBytes.empty();
		const bool hasCombatObjectSoundCandidate = !pOwnerDrafts->combatObjectSoundCandidateBytes.empty();
		const bool hasPatternShakeBaseline = !pOwnerDrafts->patternShakeBaselineBytes.empty();
		const bool hasPatternShakeCandidate = !pOwnerDrafts->patternShakeCandidateBytes.empty();
		const bool hasEffectV2Baseline = !pOwnerDrafts->effectV2BaselineBytes.empty();
		const bool hasEffectV2Candidate = !pOwnerDrafts->effectV2CandidateBytes.empty();
		const bool hasEffectV2ReadSet = !pOwnerDrafts->effectV2ReadSetBytes.empty();

		if (hasPatternSoundBaseline != hasPatternSoundCandidate ||
			hasCombatObjectSoundBaseline != hasCombatObjectSoundCandidate ||
			hasPatternShakeBaseline != hasPatternShakeCandidate || hasEffectV2Baseline != hasEffectV2Candidate ||
			hasEffectV2Baseline != hasEffectV2ReadSet)
		{
			CleanupTemporaryPaths();
			status =
				"Composition owner payloads are incomplete; Sound/Shake require baseline and candidate, and Effect V2 also requires its matching resource read-set. Rebuild and restart the Client if this persists; the draft was preserved.";
			return false;
		}

		const auto StageOwnerPair = [&](const wchar_t* const label,
										const string& baselineBytes,
										const string& candidateBytes,
										const wchar_t* const baselineArgument,
										const wchar_t* const candidateArgument) -> bool_t
		{
			if (baselineBytes.empty())
			{
				return true;
			}

			const std::filesystem::path baselinePath =
				temporaryDirectory / (temporaryStem + L"." + label + L".baseline.json");
			const std::filesystem::path candidatePath =
				temporaryDirectory / (temporaryStem + L"." + label + L".candidate.json");

			temporaryPaths.push_back(baselinePath);
			temporaryPaths.push_back(candidatePath);

			if (!DurableWrite(baselinePath, baselineBytes, status) ||
				!DurableWrite(candidatePath, candidateBytes, status))
			{
				return false;
			}

			arguments += L" ";
			arguments += baselineArgument;
			arguments += L" \"" + baselinePath.wstring() + L"\" ";
			arguments += candidateArgument;
			arguments += L" \"" + candidatePath.wstring() + L"\"";
			return true;
		};

		// 실패 조건 1. 패턴 사운드·전투 객체 사운드·이펙트의 소유 파일과 초안을 순서대로 준비한다.
		// 실패 조건 2. 한 쌍이라도 실패하면 임시 파일을 정리하고 불완전한 명령을 실행하지 않는다.
		if (!StageOwnerPair(
				L"PatternSound",
				pOwnerDrafts->patternSoundBaselineBytes,
				pOwnerDrafts->patternSoundCandidateBytes,
				L"-PatternSoundBaselinePath",
				L"-PatternSoundCandidatePath") ||
			!StageOwnerPair(
				L"CombatObjectSound",
				pOwnerDrafts->combatObjectSoundBaselineBytes,
				pOwnerDrafts->combatObjectSoundCandidateBytes,
				L"-CombatObjectSoundBaselinePath",
				L"-CombatObjectSoundCandidatePath") ||
			!StageOwnerPair(
				L"PatternShake",
				pOwnerDrafts->patternShakeBaselineBytes,
				pOwnerDrafts->patternShakeCandidateBytes,
				L"-PatternShakeBaselinePath",
				L"-PatternShakeCandidatePath") ||
			!StageOwnerPair(
				L"EffectV2",
				pOwnerDrafts->effectV2BaselineBytes,
				pOwnerDrafts->effectV2CandidateBytes,
				L"-EffectV2BaselinePath",
				L"-EffectV2CandidatePath"))
		{
			CleanupTemporaryPaths();
			return false;
		}

		if (hasEffectV2ReadSet)
		{
			const std::filesystem::path readSetPath = temporaryDirectory / (temporaryStem + L".EffectV2.read-set.json");
			temporaryPaths.push_back(readSetPath);

			if (!DurableWrite(readSetPath, pOwnerDrafts->effectV2ReadSetBytes, status))
			{
				CleanupTemporaryPaths();
				return false;
			}

			arguments += L" -EffectV2ReadSetPath \"" + readSetPath.wstring() + L"\"";
		}
	}

	string captured;
	string processStatus;
	const bool processSucceeded =
		RunPipeline(L"ValtanPipeline\\Publish-ValtanTuningRuntimeSet.ps1", arguments.c_str(), processStatus, &captured);

	CleanupTemporaryPaths();
	VALTAN_PIPELINE_RESULT result;
	string parseStatus;

	if (!Parse_ValtanPipelineResult(captured, result, parseStatus))
	{
		if (!processSucceeded)
		{
			const string rawFailure = SummarizePipelineOutput(captured);
			status =
				rawFailure.empty() ? processStatus : "Valtan pipeline failed before structured JSON: " + rawFailure;
		}
		else
		{
			status = parseStatus;
		}

		return false;
	}

	if (!processSucceeded || !result.ok)
	{
		status = !result.diagnostic.empty() ? result.diagnostic : processStatus;
		return false;
	}

	const string expectedCommand = 0 == std::wcscmp(mode, L"ValidateDraft")          ? "VALIDATE_DRAFT"
								   : 0 == std::wcscmp(mode, L"SaveAuthoring")        ? "SAVE_AUTHORING"
								   : 0 == std::wcscmp(mode, L"CommitCanonicalDraft") ? "COMMIT_CANONICAL_DRAFT"
																					 : "PUBLISH_CANDIDATE";

	if (result.command != expectedCommand)
	{
		status = "Valtan pipeline result command does not match the request.";
		return false;
	}

	if (0 == std::wcscmp(mode, L"ValidateDraft"))
	{
		m_valtanDraftValidated = VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED == m_valtanSourceJoin.state;

		if (!m_valtanDraftValidated)
		{
			status = "Valtan draft operations are structurally valid, but the split "
					 "gameplay/presentation join is not validated. The draft remains "
					 "unadmitted.";
		}
		else
		{
			status =
				"Valtan draft validation passed against joined source " + m_valtanSourceRevision.substr(0u, 12u) + ".";
		}

		return true;
	}

	if (0 == std::wcscmp(mode, L"SaveAuthoring"))
	{
		if (!IsLowerSha256(result.authoringRevision))
		{
			status = "Save Authoring returned no valid immutable authoring revision.";
			return false;
		}

		m_valtanAuthoringRevision = result.authoringRevision;
		m_valtanSourceRevision = result.authoringRevision;
		m_loadedDamageProfiles = m_damageProfiles;
		m_loadedBosses = m_bosses;
		m_loadedValtanPatternTree = m_valtanPatternTree;
		m_valtanSummonClones.clear();
		m_loadedValtanAxeVolley = m_valtanAxeVolley;
		m_dirty = false;
		m_valtanDraftValidated = true;
		m_valtanCandidateRevision.clear();
		m_valtanCandidateApplyClass.clear();

		if (VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED == m_valtanSourceJoin.state)
		{
			m_valtanSourceJoin.joinedRevision = m_valtanAuthoringRevision;
			m_valtanSourceJoin.diagnostic = "Saved immutable authoring overlay passed the same strict "
											"gameplay/presentation join transaction.";
		}

		status = "Saved immutable Valtan authoring revision " + m_valtanAuthoringRevision.substr(0u, 12u) + ".";
		return true;
	}

	if (0 == std::wcscmp(mode, L"CommitCanonicalDraft"))
	{
		if (!IsLowerSha256(result.sourceRevision) || !result.candidateRevision.empty() ||
			!result.hasOperationCountField || !result.hasChangedCountField || !result.hasRuntimeActivationField ||
			result.runtimeActivation != "NOT_ACTIVATED")
		{
			status = "Pattern Save returned an invalid transaction result.";
			return false;
		}

		const string committedRevision = result.sourceRevision;

		/* The durable source receipt must gate Server replay even when the
		   following editor reopen fails. Candidate publication will replace this
		   revision-less NOT_ACTIVATED expectation with its exact Product hash. */
		if (0u != result.changedCount)
		{
			CValtanTuningCommandService::Get().Record_GameplaySourceActivationExpectation(
				{},
				"NOT_ACTIVATED",
				"Pattern data was saved locally. Retry Product Publish / Apply, restart, or re-enter the Server arena before playback.");
		}

		m_valtanCommittedRevisionPendingReopen = committedRevision;
		m_valtanCommittedReopenDraftGeneration = m_valtanDraftGeneration;

		if (!Reload())
		{
			status = "COMMIT_SUCCEEDED_REOPEN_FAILED: Pattern files were saved, but the editor could not load them: " +
					 m_status;
			/* The typed command receipt is the durable commit boundary.  A
			   subsequent editor reopen failure must not be reported as
			   "Nothing was saved" or invite the caller to repeat a write that
			   already committed.  Keep the current in-memory draft available for
			   diagnosis and let the caller retry only the canonical reload. */
			return true;
		}

		if (m_valtanSourceRevision != committedRevision ||
			VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED != m_valtanSourceJoin.state)
		{
			status =
				"COMMIT_SUCCEEDED_REOPEN_FAILED: Pattern files were saved, but the editor loaded a different saved revision than " +
				committedRevision.substr(0u, 12u) + ". Reload the current files before editing again.";
			return true;
		}

		status = "COMMITTED_AND_RELOADED: Saved Valtan Pattern data " + committedRevision.substr(0u, 12u) +
				 (0u == result.changedCount
					  ? " with no file changes."
					  : " and loaded it back into the editor. Restart or re-enter the Server arena to use it there.");
		return true;
	}

	if (!IsLowerSha256(result.candidateRevision) || !result.hasApplyClassField)
	{
		status = "Publish Candidate returned no valid candidate revision/apply class.";
		return false;
	}

	m_valtanCandidateRevision = result.candidateRevision;
	m_valtanCandidateApplyClass = result.applyClass;

	if (m_valtanCandidateApplyClass == "HOT_RELOAD")
	{
		status = "Published immutable Valtan candidate " + m_valtanCandidateRevision.substr(0u, 12u) +
				 ". Runtime active pointer is unchanged until Hot Reload commit.";
	}
	else
	{
		status = "Published immutable Valtan candidate " + m_valtanCandidateRevision.substr(0u, 12u) +
				 " with apply class " + m_valtanCandidateApplyClass +
				 ". Apply Hot Reload is blocked; use the future controlled reset/restart path.";
	}

	return true;
}

bool CBalanceTool::RequestValtanHotReload(string& status)
{
	// 판단 1. VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED 값이 m_valtanSourceJoin.state와 다른 경우 false를 반환한다.
	if (VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED != m_valtanSourceJoin.state)
	{
		status = "Hot Reload blocked: the split gameplay/presentation source join is not validated.";
		return false;
	}

	return CValtanTuningCommandService::Get().ApplyCandidate(
		m_valtanCandidateRevision,
		m_valtanCandidateApplyClass,
		status);
}
NS_END

// 검증 하네스에서 밸런스 도메인과 보스·스킬 항목을 다시 읽어 왕복 결과를 대조한다. 실패한 항목의 이유를 status로 넘긴다.
#if defined(LOSTARK_BALANCE_TOOL_CONTRACT_TEST)
NS_BEGIN(Client)

bool CBalanceTool::Run_ReadOnlyRoundTripContractTest(string& status)
{
	{
		CBalanceTool safetyTool(nullptr);

		if (!safetyTool.Reload())
		{
			status = "Balance Tool safety admission failed: " + safetyTool.m_status;
			return false;
		}

		VALTAN_TOOL_TEST_INVENTORY playableInventory;
		string inventoryStatus;

		if (!CValtanPatternTree::Build_PlayablePatternInventory(
				safetyTool.m_valtanPatternTree,
				playableInventory,
				inventoryStatus))
		{
			status = "Balance Tool playable inventory admission failed: " + inventoryStatus;
			return false;
		}

		const size_t expectedManagedPatternCount = playableInventory.Get_PatternCount();
		const size_t managedPatternCount = Count_ManagedValtanPatterns(safetyTool.m_valtanPatternTree);

		if (expectedManagedPatternCount != managedPatternCount ||
			safetyTool.m_patterns.size() != managedPatternCount + safetyTool.m_legacyPatterns.size())
		{
			status = "Balance Tool did not preserve the dynamic managed / legacy "
					 "Valtan identity partition.";
			return false;
		}

		const std::filesystem::path productPath = CProjectDataRoot::Resolve(L"Encounters/Valtan/ValtanEncounter.json");
		ifstream beforeInput(productPath, std::ios::binary);
		const string before{std::istreambuf_iterator<char>(beforeInput), std::istreambuf_iterator<char>()};

		if (before.empty() || safetyTool.Save(nullptr))
		{
			status = "Unsafe generated Encounter disk Save was not rejected.";
			return false;
		}

		ifstream afterInput(productPath, std::ios::binary);
		const string after{std::istreambuf_iterator<char>(afterInput), std::istreambuf_iterator<char>()};

		if (before != after)
		{
			status = "Rejected Save still changed generated Encounter bytes.";
			return false;
		}

		status = "Balance Tool admitted Encounter v4, exposed " + std::to_string(managedPatternCount) + " managed / " +
				 std::to_string(safetyTool.m_legacyPatterns.size()) +
				 " legacy Valtan patterns, and rejected the lossy generated Product Save.";
		return true;
	}

	CBalanceTool tool(nullptr);
	string validationStatus;

	if (!tool.Reload() || !tool.ValidateDraft(validationStatus))
	{
		status = "Balance Tool could not load/validate current authoring: " +
				 (tool.m_status.empty() ? validationStatus : tool.m_status);
		return false;
	}

	SERIALIZED_DRAFT_DOCUMENTS serialized;

	if (!tool.Save(&serialized))
	{
		status = "Balance Tool read-only serialization failed: " + tool.m_status;
		return false;
	}

	const auto parseRoot = [&status](const string& text, DATA_JSON_VALUE& root, const char* name)
	{
		string parseStatus;

		// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!CDataJson::Parse(text, root, parseStatus) || !root.Is_Object())
		{
			status = string(name) + " serialization is invalid JSON: " + parseStatus;
			return false;
		}

		return true;
	};

	DATA_JSON_VALUE playerRoot;
	DATA_JSON_VALUE skillRoot;
	DATA_JSON_VALUE damageRoot;
	DATA_JSON_VALUE bossRoot;
	DATA_JSON_VALUE encounterRoot;

	if (!parseRoot(serialized.players, playerRoot, "PlayerProfiles") ||
		!parseRoot(serialized.skills, skillRoot, "PlayerSkills") ||
		!parseRoot(serialized.damage, damageRoot, "DamageProfiles") ||
		!parseRoot(serialized.bosses, bossRoot, "BossProfiles") ||
		!parseRoot(serialized.encounter, encounterRoot, "ValtanEncounter"))
	{
		return false;
	}

	const auto semanticallyEqual =
		[](const auto& self, const DATA_JSON_VALUE& left, const DATA_JSON_VALUE& right) -> bool
	{
		if (left.Get_Type() != right.Get_Type())
		{
			return false;
		}

		switch (left.Get_Type())
		{
		case DATA_JSON_TYPE::NULL_VALUE:
			return true;
		case DATA_JSON_TYPE::BOOLEAN:
			return left.Get_Boolean() == right.Get_Boolean();
		case DATA_JSON_TYPE::NUMBER:
			return left.Get_Number() == right.Get_Number();
		case DATA_JSON_TYPE::STRING:
			return left.Get_String() == right.Get_String();
		case DATA_JSON_TYPE::ARRAY:
		{
			if (left.Get_Array().size() != right.Get_Array().size())
			{
				return false;
			}

			for (size_t index = 0u; index < left.Get_Array().size(); ++index)
			{
				if (!self(self, left.Get_Array()[index], right.Get_Array()[index]))
				{
					return false;
				}
			}

			return true;
		}
		case DATA_JSON_TYPE::OBJECT:
		{
			if (left.Get_Object().size() != right.Get_Object().size())
			{
				return false;
			}

			for (const auto& [key, value] : left.Get_Object())
			{
				const DATA_JSON_VALUE* other = right.Find(key);

				if (nullptr == other || !self(self, value, *other))
				{
					return false;
				}
			}

			return true;
		}
		default:
			return false;
		}
	};
	DATA_JSON_VALUE originalPlayerRoot;
	DATA_JSON_VALUE originalSkillRoot;
	DATA_JSON_VALUE originalDamageRoot;
	DATA_JSON_VALUE originalBossRoot;
	DATA_JSON_VALUE originalEncounterRoot;
	string readStatus;

	// 실패 조건 1. 원본을 각각 다시 읽을 수 있어야 직렬화 결과를 대조할 수 있다.
	// 실패 조건 2. 다섯 저작 문서의 의미가 모두 일치해야 왕복 성공이다. 파일 하나만 일치해도 전체 성공으로 간주하지 않는다.
	if (!ReadJson(L"Balance/PlayerProfiles.json", originalPlayerRoot, readStatus) ||
		!ReadJson(L"Balance/PlayerSkills.json", originalSkillRoot, readStatus) ||
		!ReadJson(L"Balance/DamageProfiles.json", originalDamageRoot, readStatus) ||
		!ReadJson(L"Balance/BossProfiles.json", originalBossRoot, readStatus) ||
		!ReadJson(L"Encounters/Valtan/ValtanEncounter.json", originalEncounterRoot, readStatus) ||
		!semanticallyEqual(semanticallyEqual, originalPlayerRoot, playerRoot) ||
		!semanticallyEqual(semanticallyEqual, originalSkillRoot, skillRoot) ||
		!semanticallyEqual(semanticallyEqual, originalDamageRoot, damageRoot) ||
		!semanticallyEqual(semanticallyEqual, originalBossRoot, bossRoot) ||
		!semanticallyEqual(semanticallyEqual, originalEncounterRoot, encounterRoot))
	{
		status = "Balance Tool serializer did not preserve all five authoring documents: " + readStatus;
		return false;
	}

	const DATA_JSON_VALUE* players = Field(playerRoot, "players", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* skills = Field(skillRoot, "skills", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* damageProfiles = Field(damageRoot, "profiles", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* bosses = Field(bossRoot, "bosses", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* patterns = Field(encounterRoot, "patterns", DATA_JSON_TYPE::ARRAY);

	// 판단 2. players의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == players || players->Get_Array().size() != tool.m_players.size() || nullptr == skills ||
		skills->Get_Array().size() != tool.m_skills.size() || nullptr == damageProfiles ||
		damageProfiles->Get_Array().size() != tool.m_damageProfiles.size() || nullptr == bosses ||
		bosses->Get_Array().size() != tool.m_bosses.size() || nullptr == patterns ||
		patterns->Get_Array().size() != tool.m_patterns.size())
	{
		status = "Balance Tool round-trip changed collection membership or Pattern identities.";
		return false;
	}

	for (size_t index = 0; index < tool.m_players.size(); ++index)
	{
		const PLAYER_EDIT& expected = tool.m_players[index];
		const DATA_JSON_VALUE& actual = players->Get_Array()[index];
		double stanceScale = 0.0;
		uint32_t maximumIdentity = 0u;
		uint32_t regen = 0u;
		uint32_t drain = 0u;
		uint32_t switchCost = 0u;
		uint32_t cyclic = 0u;

		// 판단 3. ReadDouble도 actual를 사용하므로 먼저 ReadDouble의 결과를 확인한다. 이 경우에는 false를 반환한다.
		// 실패 조건 1. 이동 배율과 최대 아이덴티티 등 필드를 원래 수치 타입으로 읽을 수 있어야 한다.
		// 실패 조건 2. 읽기 성공 후에도 기대 수치 및 순환 플래그와 대조해 저장 중 의미가 달라졌는지 검출한다.
		if (!Read_Double(actual, "defenseStanceMoveSpeedScale", stanceScale) ||
			!ReadU32(actual, "maximumIdentity", maximumIdentity) || !ReadU32(actual, "identityRegenPerSecond", regen) ||
			!ReadU32(actual, "identityDrainPerSecond", drain) ||
			!ReadU32(actual, "identityStanceSwitchCost", switchCost) || !ReadU32(actual, "identityCyclic", cyclic) ||
			stanceScale != expected.defenseStanceMoveSpeedScale || maximumIdentity != expected.maximumIdentity ||
			regen != expected.identityRegenPerSecond || drain != expected.identityDrainPerSecond ||
			switchCost != expected.identityStanceSwitchCost || cyclic != expected.identityCyclic)
		{
			status = "Balance Tool round-trip changed player identity fields.";
			return false;
		}
	}

	size_t activeCount = 0u;
	size_t comboCount = 0u;
	size_t holdCount = 0u;
	size_t counterCount = 0u;
	size_t standupCount = 0u;
	bool artistMoonCost = false;
	bool artistSunCost = false;

	for (size_t index = 0; index < tool.m_skills.size(); ++index)
	{
		const SKILL_EDIT& expected = tool.m_skills[index];
		const DATA_JSON_VALUE& actual = skills->Get_Array()[index];
		const bool hasRootMotionScale = nullptr != actual.Find("rootMotionScale");
		double rootMotionScale = 0.0;

		if (hasRootMotionScale != expected.rootMotionScale.has_value() ||
			(hasRootMotionScale && (!Read_Double(actual, "rootMotionScale", rootMotionScale) ||
									rootMotionScale != *expected.rootMotionScale)))
		{
			status = "Balance Tool round-trip changed optional rootMotionScale.";
			return false;
		}

		uint32_t skillId = 0u;
		uint32_t identityCost = 0u;
		const DATA_JSON_VALUE* stages = Field(actual, "comboStages", DATA_JSON_TYPE::ARRAY);

		if (!ReadU32(actual, "skillId", skillId) || skillId != expected.skillId ||
			!ReadU32(actual, "identityCost", identityCost) || identityCost != expected.identityCost ||
			nullptr == stages || stages->Get_Array().size() != expected.comboStages.size())
		{
			status = "Balance Tool round-trip changed skill identity/stage fields.";
			return false;
		}

		for (size_t stageIndex = 0; stageIndex < expected.comboStages.size(); ++stageIndex)
		{
			uint32_t comboAdvanceMs = 0u;

			if (!ReadU32(stages->Get_Array()[stageIndex], "comboAdvanceMs", comboAdvanceMs) ||
				comboAdvanceMs != expected.comboStages[stageIndex].comboAdvanceMs)
			{
				status = "Balance Tool round-trip changed comboAdvanceMs.";
				return false;
			}
		}

		activeCount += "ACTIVE" == expected.skillKind ? 1u : 0u;
		comboCount += "COMBO" == expected.skillKind ? 1u : 0u;
		holdCount += "HOLD" == expected.skillKind ? 1u : 0u;
		counterCount += "COUNTER" == expected.skillKind ? 1u : 0u;
		standupCount += "STANDUP" == expected.skillKind ? 1u : 0u;
		artistMoonCost = artistMoonCost || (31110u == expected.skillId && 33u == identityCost);
		artistSunCost = artistSunCost || (31050u == expected.skillId && 66u == identityCost);
	}

	if (76u != activeCount || 11u != comboCount || 2u != holdCount || 1u != counterCount || 4u != standupCount ||
		!artistMoonCost || !artistSunCost)
	{
		status = "Balance Tool did not preserve all skill kinds/identity costs.";
		return false;
	}

	string introPatternId;

	if (!ReadString(encounterRoot, "introPatternId", introPatternId) ||
		introPatternId != tool.m_encounterIntroPatternId)
	{
		status = "Balance Tool round-trip changed introPatternId.";
		return false;
	}

	size_t serverMotionCount = 0u;

	for (size_t index = 0; index < tool.m_patterns.size(); ++index)
	{
		const PATTERN_EDIT& expected = tool.m_patterns[index];
		const DATA_JSON_VALUE* motion = patterns->Get_Array()[index].Find("serverMotion");

		if (expected.serverMotion.enabled)
		{
			++serverMotionCount;

			if (nullptr == motion || !motion->Is_Object())
			{
				status = "Balance Tool round-trip changed serverMotion.";
				return false;
			}

			string kind;
			string anchorId;
			string travelStageId;
			double apexHeight = 0.0;
			uint32_t takeoffStartMs = 0u;
			uint32_t takeoffEndMs = 0u;
			uint32_t travelStartMs = 0u;
			uint32_t travelEndMs = 0u;
			const DATA_JSON_VALUE* landing = Field(*motion, "landingPosition", DATA_JSON_TYPE::ARRAY);
			const bool exactLanding = nullptr != landing && 3u == landing->Get_Array().size() &&
									  landing->Get_Array()[0].Is_Number() && landing->Get_Array()[1].Is_Number() &&
									  landing->Get_Array()[2].Is_Number() &&
									  landing->Get_Array()[0].Get_Number() == expected.serverMotion.landingX &&
									  landing->Get_Array()[1].Get_Number() == expected.serverMotion.landingY &&
									  landing->Get_Array()[2].Get_Number() == expected.serverMotion.landingZ;

			// 실패 조건 1. 모션 종류·앵커·이동 단계와 시각을 원본과 같은 필드에서 읽는다.
			// 실패 조건 2. 착지점과 정점 높이까지 기대 궤적과 일치해야 왕복 후 동일한 서버 모션이다.
			if (!ReadString(*motion, "kind", kind) || !ReadString(*motion, "anchorId", anchorId) ||
				!ReadString(*motion, "travelStageId", travelStageId) ||
				!ReadU32(*motion, "takeoffStartMs", takeoffStartMs) ||
				!ReadU32(*motion, "takeoffEndMs", takeoffEndMs) || !ReadU32(*motion, "travelStartMs", travelStartMs) ||
				!ReadU32(*motion, "travelEndMs", travelEndMs) || !Read_Double(*motion, "apexHeight", apexHeight) ||
				!exactLanding || kind != expected.serverMotion.kind || anchorId != expected.serverMotion.anchorId ||
				travelStageId != expected.serverMotion.travelStageId ||
				takeoffStartMs != expected.serverMotion.takeoffStartMs ||
				takeoffEndMs != expected.serverMotion.takeoffEndMs ||
				travelStartMs != expected.serverMotion.travelStartMs ||
				travelEndMs != expected.serverMotion.travelEndMs || apexHeight != expected.serverMotion.apexHeight)
			{
				status = "Balance Tool round-trip changed serverMotion.";
				return false;
			}
		}
		else if (nullptr != motion)
		{
			status = "Balance Tool invented an optional serverMotion.";
			return false;
		}
	}

	if (6u != serverMotionCount)
	{
		status = "Balance Tool did not preserve all six authored serverMotion rows.";
		return false;
	}

	size_t normalizedPatternIndex = tool.m_patterns.size();
	size_t normalizedStageIndex = 0u;

	for (size_t patternIndex = 0u; patternIndex < tool.m_patterns.size(); ++patternIndex)
	{
		for (size_t stageIndex = 0u; stageIndex < tool.m_patterns[patternIndex].stages.size(); ++stageIndex)
		{
			const PATTERN_STAGE_EDIT& candidate = tool.m_patterns[patternIndex].stages[stageIndex];

			if ("NONE" != candidate.hitShape && !candidate.damageProfileId.empty())
			{
				normalizedPatternIndex = patternIndex;
				normalizedStageIndex = stageIndex;
				break;
			}
		}

		// 판단 4. normalizedPatternIndex가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
		if (normalizedPatternIndex != tool.m_patterns.size())
		{
			break;
		}
	}

	if (normalizedPatternIndex == tool.m_patterns.size())
	{
		status = "Balance Tool normalization test could not find a damage stage.";
		return false;
	}

	PATTERN_STAGE_EDIT& normalizedStage = tool.m_patterns[normalizedPatternIndex].stages[normalizedStageIndex];
	const PATTERN_STAGE_EDIT originalStage = normalizedStage;
	normalizedStage.hitShape = "CONE";
	normalizedStage.hitOuterRadius = 123.0;
	normalizedStage.hitInnerRadius = 45.0;
	normalizedStage.hitAngleDegrees = 73.25;
	normalizedStage.hitLength = 4.75;
	normalizedStage.hitHalfWidth = 67.0;
	NormalizePatternStageForShape(normalizedStage);
	normalizedStage.pushRangeM = 0.0;
	normalizedStage.pushMs = 999u;
	normalizedStage.knockdown = false;
	normalizedStage.downMs = 999u;
	NormalizePatternStagePush(normalizedStage);
	SERIALIZED_DRAFT_DOCUMENTS normalizedDocuments;

	if (!tool.Save(&normalizedDocuments))
	{
		status = "A publisher-compatible collider/push edit was rejected: " + tool.m_status;
		return false;
	}

	DATA_JSON_VALUE normalizedEncounter;

	if (!parseRoot(normalizedDocuments.encounter, normalizedEncounter, "Normalized ValtanEncounter"))
	{
		return false;
	}

	const DATA_JSON_VALUE* normalizedPatterns = Field(normalizedEncounter, "patterns", DATA_JSON_TYPE::ARRAY);
	const DATA_JSON_VALUE* normalizedStages = nullptr;

	if (nullptr != normalizedPatterns && normalizedPatternIndex < normalizedPatterns->Get_Array().size())
	{
		normalizedStages =
			Field(normalizedPatterns->Get_Array()[normalizedPatternIndex], "stages", DATA_JSON_TYPE::ARRAY);
	}

	double outer = -1.0;
	double inner = -1.0;
	double angle = -1.0;
	double length = -1.0;
	double halfWidth = -1.0;
	double pushRange = -1.0;
	uint32_t hitDelayMs = (numeric_limits<uint32_t>::max)();
	uint32_t pushMs = 1u;
	uint32_t downMs = 1u;
	const DATA_JSON_VALUE* normalizedStageValue =
		nullptr != normalizedStages && normalizedStageIndex < normalizedStages->Get_Array().size()
			? &normalizedStages->Get_Array()[normalizedStageIndex]
			: nullptr;
	const DATA_JSON_VALUE* knockdownValue =
		nullptr == normalizedStageValue ? nullptr : normalizedStageValue->Find("knockdown");
	const bool normalizedRoundTrip =
		nullptr != normalizedStageValue && Read_Double(*normalizedStageValue, "hitOuterRadius", outer) &&
		Read_Double(*normalizedStageValue, "hitInnerRadius", inner) &&
		Read_Double(*normalizedStageValue, "hitAngleDegrees", angle) &&
		Read_Double(*normalizedStageValue, "hitLength", length) &&
		Read_Double(*normalizedStageValue, "hitHalfWidth", halfWidth) &&
		ReadU32(*normalizedStageValue, "hitDelayMs", hitDelayMs) &&
		Read_Double(*normalizedStageValue, "pushRangeM", pushRange) &&
		ReadU32(*normalizedStageValue, "pushMs", pushMs) && ReadU32(*normalizedStageValue, "downMs", downMs) &&
		nullptr != knockdownValue && knockdownValue->Is_Boolean() && 0.0 == outer && 0.0 == inner && 73.25 == angle &&
		4.75 == length && 0.0 == halfWidth && 0.0 == pushRange && hitDelayMs == originalStage.hitDelayMs &&
		0u == pushMs && !knockdownValue->Get_Boolean() && 0u == downMs;
	PATTERN_STAGE_EDIT noneStage = originalStage;
	noneStage.hitShape = "NONE";
	noneStage.hitOuterRadius = 1.0;
	noneStage.hitInnerRadius = 1.0;
	noneStage.hitAngleDegrees = 1.0;
	noneStage.hitLength = 1.0;
	noneStage.hitHalfWidth = 1.0;
	noneStage.hitDelayMs = 1u;
	noneStage.pushRangeM = 1.0;
	noneStage.pushMs = 1u;
	noneStage.knockdown = true;
	noneStage.downMs = 1u;
	NormalizePatternStageForShape(noneStage);

	const bool noneWasCleared =
		0.0 == noneStage.hitOuterRadius && 0.0 == noneStage.hitInnerRadius && 0.0 == noneStage.hitAngleDegrees &&
		0.0 == noneStage.hitLength && 0.0 == noneStage.hitHalfWidth && 0u == noneStage.hitCount &&
		0u == noneStage.hitIntervalMs && 0u == noneStage.hitDelayMs && noneStage.damageProfileId.empty() &&
		0.0 == noneStage.pushRangeM && 0u == noneStage.pushMs && !noneStage.knockdown && 0u == noneStage.downMs;
	PATTERN_STAGE_EDIT pairedPush = originalStage;
	pairedPush.pushRangeM = 1.0;
	pairedPush.pushMs = 0u;
	pairedPush.knockdown = true;
	pairedPush.downMs = 0u;
	NormalizePatternStagePush(pairedPush);

	const bool pushWasPaired = 1u == pairedPush.pushMs && 1u == pairedPush.downMs;
	PATTERN_STAGE_EDIT hiddenGeometry = originalStage;
	hiddenGeometry.hitShape = "CIRCLE";
	hiddenGeometry.hitOuterRadius = 2.0;
	hiddenGeometry.hitInnerRadius = 0.0;
	hiddenGeometry.hitAngleDegrees = 45.0;
	hiddenGeometry.hitLength = 0.0;
	hiddenGeometry.hitHalfWidth = 0.0;
	normalizedStage = hiddenGeometry;

	const bool hiddenGeometryRejected = !tool.ValidateDraft(validationStatus);
	PATTERN_STAGE_EDIT unpairedPush = originalStage;
	unpairedPush.pushRangeM = 0.0;
	unpairedPush.pushMs = 50u;
	normalizedStage = unpairedPush;

	const bool unpairedPushRejected = !tool.ValidateDraft(validationStatus);
	normalizedStage = originalStage;

	if (!normalizedRoundTrip || !noneWasCleared || !pushWasPaired || !hiddenGeometryRejected || !unpairedPushRejected)
	{
		status = "Balance Tool collider/push normalization did not round-trip exactly.";
		return false;
	}

	auto dimensionMaster = std::find_if(
		tool.m_skills.begin(),
		tool.m_skills.end(),
		[](const SKILL_EDIT& skill)
		{
			return 2050010u == skill.skillId;
		});

	// 판단 5. dimensionMaster->comboStages에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (tool.m_skills.end() == dimensionMaster || dimensionMaster->comboStages.empty())
	{
		status = "DimensionMaster BA was absent from the Balance Tool draft.";
		return false;
	}

	dimensionMaster->comboStages.front().actionDurationMs = 1300u;
	dimensionMaster->comboStages.front().comboAdvanceMs = 1300u;
	SERIALIZED_DRAFT_DOCUMENTS edited;

	if (!tool.Save(&edited))
	{
		status = "A valid automatic combo timing edit was rejected.";
		return false;
	}

	DATA_JSON_VALUE editedSkillRoot;

	if (!parseRoot(edited.skills, editedSkillRoot, "Edited PlayerSkills"))
	{
		return false;
	}

	const DATA_JSON_VALUE* editedSkills = Field(editedSkillRoot, "skills", DATA_JSON_TYPE::ARRAY);
	bool foundEditedAdvance = false;

	// 판단 6. editedSkills의 참조를 얻은 경우에만 멤버 Get_Array에 접근한다.
	if (nullptr != editedSkills)
	{
		for (const DATA_JSON_VALUE& value : editedSkills->Get_Array())
		{
			uint32_t skillId = 0u;

			// 판단 6-1. Field도 value를 사용하므로 먼저 ReadU32의 결과를 확인한다. 이 항목은 건너뛴다.
			if (!ReadU32(value, "skillId", skillId) || 2050010u != skillId)
			{
				continue;
			}

			const DATA_JSON_VALUE* stages = Field(value, "comboStages", DATA_JSON_TYPE::ARRAY);
			uint32_t duration = 0u;
			uint32_t advance = 0u;
			foundEditedAdvance = nullptr != stages && !stages->Get_Array().empty() &&
								 ReadU32(stages->Get_Array().front(), "actionDurationMs", duration) &&
								 ReadU32(stages->Get_Array().front(), "comboAdvanceMs", advance) && 1300u == duration &&
								 1300u == advance;
			break;
		}
	}

	if (!foundEditedAdvance)
	{
		status = "A valid automatic combo timing edit was not serialized.";
		return false;
	}

	dimensionMaster->comboStages.front().comboAdvanceMs = dimensionMaster->comboStages.front().hitTimeMs - 1u;

	if (tool.ValidateDraft(validationStatus))
	{
		status = "An invalid comboAdvanceMs edit was accepted.";
		return false;
	}

	status = "Balance Tool read-only round-trip preserved " + std::to_string(tool.m_patterns.size()) +
			 " loaded Valtan patterns plus manual tests, all balance domains, "
			 "identityCost, all skill kinds, comboAdvanceMs, introPatternId, and serverMotion.";

	return true;
}

NS_END
#else
NS_BEGIN(Client)

// 하네스용 검사가 없는 빌드에서는 상태에 그 이유를 기록하고 false로 반환한다.
bool CBalanceTool::Run_ReadOnlyRoundTripContractTest(string& status)
{
	status = "Balance Tool read-only contract test is harness-only.";
	return false;
}

NS_END
#endif

// 공용 패널이 만들어져 있고 이번 프레임에 갱신을 요청했을 때만 Update를 실행한다.
#if !defined(LOSTARK_BALANCE_TOOL_CONTRACT_TEST)
NS_BEGIN(Client)

void CBalanceTool::Update_EmbeddedPanel()
{
	if (m_commonPanel && m_commonPanel->Needs_FrameUpdate())
	{
		m_commonPanel->Update();
	}

	if (nullptr == m_pCatalogProcess)
	{
		return;
	}

	// 진단이 긴 전투 데이터도 대화창을 막거나 시간 제한으로 저장 도중 중단하지 않는다.
	const HANDLE hProcess = static_cast<HANDLE>(m_pCatalogProcess);
	DWORD iExitCode = STILL_ACTIVE;

	if (!GetExitCodeProcess(hProcess, &iExitCode))
	{
		m_strCatalogStatus =
			"Cannot read the catalog job status. The log is in Intermediate/Logs/ValtanRuntimePublish.";
		return;
	}

	if (STILL_ACTIVE == iExitCode)
	{
		return;
	}

	CloseHandle(hProcess);
	m_pCatalogProcess = nullptr;

	if (0u != iExitCode)
	{
		m_strCatalogStatus = "Catalog operation failed. " + ReadTextFile(m_CatalogLog);
		return;
	}

	m_strCatalogStatus = m_bCatalogSave ? "Catalog files saved. Reopen changed documents before Publish."
										: "Catalog validation succeeded.";
}

// 도구에서 편집 중인 패턴을 강제로 새로 고치지 않는다. 저장본은 다음에 문서를 열 때 적용된다.
void CBalanceTool::Render_CatalogCommands()
{
	if (!ImGui::TreeNode("Data / Catalog"))
	{
		return;
	}

	ImGui::TextWrapped(
		"Characters, combat, items, actors, effects and sequences. Save merges files on disk. Publish is separate.");
	ImGui::BeginDisabled(
		nullptr != m_pCatalogProcess || m_dirty || Is_ServerRuntimeSetPublishRunning() ||
		Is_ValtanSaveJobBlockingAuthoring());

	const bool bValidate = ImGui::Button("Validate JSON##Catalog");
	ImGui::SameLine();

	const bool bSave = ImGui::Button("Save JSON##Catalog");
	ImGui::EndDisabled();

	if (bValidate || bSave)
	{
		m_bCatalogSave = bSave;

		if (LaunchPipelineProcess(
				L"ReadableData\\Invoke-Catalog.ps1",
				bSave ? L"-Mode Save" : L"-Mode Validate",
				m_pCatalogProcess,
				m_CatalogLog,
				m_strCatalogStatus))
		{
			m_strCatalogStatus = bSave ? "Saving catalog files..." : "Validating catalog files...";
		}
	}

	if (!m_strCatalogStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strCatalogStatus.c_str());
	}

	ImGui::TreePop();
}

// 화면의 “Open Shared Balance Test” 항목의 입력 분기에서 Open를 호출해 편집 명령을 적용한다.
void CBalanceTool::Render()
{
	if (!m_open)
	{
		return;
	}

	if (m_focusPending)
	{
		ImGui::SetNextWindowCollapsed(false, ImGuiCond_Always);
		ImGui::SetNextWindowFocus();
		m_focusPending = false;
	}

	if (m_commonVisible && m_commonPanel)
	{
		m_commonPanel->Render(m_open);
		return;
	}

	ImGui::SetNextWindowSize(ImVec2(1180.f, 760.f), ImGuiCond_FirstUseEver);

	if (!ImGui::Begin("Valtan Authoring", &m_open))
	{
		ImGui::End();
		return;
	}

	m_showPlayers = false;
	ImGui::TextUnformatted("Valtan encounter authoring");
	ImGui::SameLine();

	// 판단 1. ‘Open Shared Balance Test’에 선택 입력이 들어온 프레임에만 Open을 호출한다.
	if (ImGui::Button("Open Shared Balance Test"))
	{
		Open();
	}

	ImGui::SameLine();
	ImGui::TextDisabled("skill L10 / fixed L1 | %s", m_dirty ? "UNSAVED" : "saved");
	ImGui::SameLine();

	if (ImGui::Button("Reload"))
	{
		if (m_dirty)
		{
			m_reloadConfirmationOpen = true;
		}
		else
		{
			Reload();
		}
	}

	Render_CatalogCommands();

	if (m_reloadConfirmationOpen)
	{
		ImGui::OpenPopup("Discard unsaved Balance draft?");
		m_reloadConfirmationOpen = false;
	}

	if (ImGui::BeginPopupModal("Discard unsaved Balance draft?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextWrapped("Reload will discard the current in-memory draft. Source files have not been changed.");

		if (ImGui::Button("Discard and Reload"))
		{
			Reload();
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	ImGui::SameLine();

	const bool valtanView =
		!m_showPlayers && !m_bosses.empty() && m_bosses[m_selectedBoss].archetypeId == "BOSS_VALTAN";

	if (valtanView)
	{
		const bool splitJoinValidated = VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED == m_valtanSourceJoin.state;
		const bool hasCommittedReopen = !m_valtanCommittedRevisionPendingReopen.empty();
		const bool canRetryProduct =
			!m_dirty || (hasCommittedReopen && m_valtanDraftGeneration == m_valtanCommittedReopenDraftGeneration);

		ImGui::BeginDisabled(m_valtanSourceRevision.empty() || !splitJoinValidated || hasCommittedReopen);

		if (ImGui::Button("Save & Apply##ValtanBalance"))
		{
			string status;
			const bool applied = Save_ValtanProduct(status);

			m_status = std::move(status);

			if (applied && m_valtanCommittedRevisionPendingReopen.empty())
			{
				/* Same refresh as Publish Server Data, so the next Server start
				   loads the revision that was just saved and applied. */
				string publishStatus;
				string publishRevision;
				string revisionStatus;

				if (!Get_ValtanPublishSourceRevision(publishRevision, revisionStatus))
				{
					m_status += " [Publish] FAILED: " + revisionStatus;
				}
				else
				{
					m_status += Publish_ServerRuntimeSet(publishRevision, publishStatus)
									? " [Publish] " + publishStatus
									: " [Publish] FAILED: " + publishStatus;
				}
			}
			else if (applied)
			{
				m_status +=
					" [Publish] PENDING: reopen the exact committed revision with Retry Product Publish / Apply before publishing runtime data.";
			}
		}

		ImGui::EndDisabled();

		// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"One action: validate joined stable IDs, save authoring, build Product data, and request a fail-closed live update when supported.");
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(m_valtanSourceRevision.empty() || !splitJoinValidated || !canRetryProduct);

		if (ImGui::Button("Retry Product Publish / Apply##ValtanBalance"))
		{
			string status;
			const bool_t retried = Retry_ValtanProductPublishApply(status);

			m_status = std::move(status);

			if (retried)
			{
				string publishRevision;
				string revisionStatus;
				string publishStatus;

				if (!Get_ValtanPublishSourceRevision(publishRevision, revisionStatus))
				{
					m_status += " [Publish] FAILED: " + revisionStatus;
				}
				else
				{
					m_status += Publish_ServerRuntimeSet(publishRevision, publishStatus)
									? " [Publish] " + publishStatus
									: " [Publish] FAILED: " + publishStatus;
				}
			}
		}

		ImGui::EndDisabled();

		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"Reopen a completed canonical commit when needed, then retry only Product publication/runtime apply. It never repeats the source write and never discards newer edits.");
		}

		const CNetworkManager::GAMEPLAY_REVISION_CLIENT_STATE& revisionState =
			CNetworkManager::Get().Get_GameplayRevisionState();

		const bool candidateIsHotReload = m_valtanCandidateApplyClass == "HOT_RELOAD";
		const ImVec4 applyClassColor =
			m_valtanCandidateApplyClass.empty()
				? ImVec4(0.55f, 0.55f, 0.55f, 1.f)
				: (candidateIsHotReload ? ImVec4(0.35f, 0.85f, 0.45f, 1.f) : ImVec4(1.f, 0.70f, 0.20f, 1.f));

		ImGui::TextColored(
			applyClassColor,
			"Runtime activation: %s",
			m_valtanCandidateApplyClass.empty() ? "NONE" : m_valtanCandidateApplyClass.c_str());

		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(
				candidateIsHotReload
					? "Save submits the current tick-boundary Server/Client transaction when a Debug Server is connected."
					: "This saved Product revision becomes active only after the required encounter reset or Server restart.");
		}

		ImGui::TextDisabled(
			"Source %s | Authoring %s | Product %s | Draft %s",
			m_valtanSourceRevision.empty() ? "NONE" : m_valtanSourceRevision.substr(0u, 12u).c_str(),
			m_valtanAuthoringRevision.empty() ? "NONE" : m_valtanAuthoringRevision.substr(0u, 12u).c_str(),
			m_valtanCandidateRevision.empty() ? "NONE" : m_valtanCandidateRevision.substr(0u, 12u).c_str(),
			m_valtanDraftValidated ? "VALIDATED" : "UNVALIDATED");

		const char* sourceJoinState =
			VALTAN_SOURCE_JOIN_STATE::JOINED_VALIDATED == m_valtanSourceJoin.state          ? "JOINED / VALIDATED"
			: VALTAN_SOURCE_JOIN_STATE::SPLIT_SOURCE_UNVERIFIED == m_valtanSourceJoin.state ? "UNVERIFIED"
																							: "INCOMPLETE";

		ImGui::TextDisabled(
			"Gameplay %s | Presentation %s | Joined %s | Split join %s",
			m_valtanSourceJoin.gameplayRevision.empty() ? "NONE"
														: m_valtanSourceJoin.gameplayRevision.substr(0u, 12u).c_str(),
			m_valtanSourceJoin.presentationRevision.empty()
				? "NONE"
				: m_valtanSourceJoin.presentationRevision.substr(0u, 12u).c_str(),
			m_valtanSourceJoin.joinedRevision.empty() ? "NONE"
													  : m_valtanSourceJoin.joinedRevision.substr(0u, 12u).c_str(),
			sourceJoinState);

		const string activeRevision = LostArk::Shared::Format_GameplayDataRevision(revisionState.ServerActiveRevision);
		ImGui::TextDisabled(
			"Runtime active %s | prepare %s | result %s",
			activeRevision.empty() ? "NONE" : activeRevision.substr(0u, 12u).c_str(),
			revisionState.hasLatestPrepare
				? (LostArk::Shared::DATA_REVISION_PREPARE_STATUS::NACK == revisionState.eLatestPrepareResponse
					   ? "NACK"
					   : "READY")
				: "NONE",
			revisionState.hasLatestResult
				? (LostArk::Shared::DATA_REVISION_RESULT::COMMITTED == revisionState.eLatestResult ? "COMMITTED"
																								   : "ABORTED")
				: "NONE");

		if (!revisionState.strLatestTransactionReason.empty())
		{
			ImGui::TextWrapped("Revision coordinator: %s", revisionState.strLatestTransactionReason.c_str());
		}
	}
	else
	{
		ImGui::BeginDisabled(true);

		if (ImGui::Button("Save + Validate (Valtan transaction only)"))
		{
			Save();
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (ImGui::Button("Validate"))
		{
			string status;

			m_status = RunPipeline(L"GameplayPipeline\\Publish-BalanceRuntimeSet.ps1", L"-Mode Validate", status)
						   ? "Validation succeeded."
						   : status;
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(m_dirty);

		if (ImGui::Button("Publish Server Data"))
		{
			string status;
			string publishRevision;
			string revisionStatus;

			if (!Get_ValtanPublishSourceRevision(publishRevision, revisionStatus))
			{
				status = std::move(revisionStatus);
			}
			else
			{
				(void)Publish_ServerRuntimeSet(publishRevision, status);
			}

			m_status = std::move(status);
		}

		ImGui::EndDisabled();
	}

	ImGui::TextWrapped("%s", m_status.c_str());
	{
		string publishStatus;
		double publishElapsed = 0.0;
		const SERVER_RUNTIME_PUBLISH_STATE publishState =
			Get_ServerRuntimeSetPublishState(publishStatus, publishElapsed);

		if (SERVER_RUNTIME_PUBLISH_STATE::IDLE != publishState)
		{
			ImGui::TextColored(
				(SERVER_RUNTIME_PUBLISH_STATE::FAILED == publishState ||
				 SERVER_RUNTIME_PUBLISH_STATE::OBSERVATION_LOST == publishState)
					? ImVec4(1.f, 0.45f, 0.35f, 1.f)
					: (SERVER_RUNTIME_PUBLISH_STATE::RUNNING == publishState ? ImVec4(1.f, 0.72f, 0.25f, 1.f)
																			 : ImVec4(0.35f, 0.86f, 0.45f, 1.f)),
				"Runtime publish: %s%s",
				SERVER_RUNTIME_PUBLISH_STATE::RUNNING == publishState ? "running " : "",
				publishStatus.c_str());

			if (SERVER_RUNTIME_PUBLISH_STATE::RUNNING == publishState)
			{
				ImGui::SameLine();
				ImGui::Text("(%.0f s)", publishElapsed);
			}
		}
	}

	const float liveWidth = 300.f;
	ImGui::BeginChild("##ValtanEncounterEditor", ImVec2(-liveWidth - 8.f, 0.f), true);

	if (!m_bosses.empty() && m_selectedBoss < m_bosses.size() && m_bosses[m_selectedBoss].archetypeId == "BOSS_VALTAN")
	{
		RenderBossEditor();
	}

	ImGui::EndChild();
	ImGui::SameLine();
	ImGui::BeginChild("##BalanceLive", ImVec2(0.f, 0.f), true);
	RenderLiveVerification();
	ImGui::EndChild();
	ImGui::End();
}

NS_END
#endif
