#include "EncounterPatternReference.h"
#include "Client_StdDefines.h"
#include "ValtanPatternTree.h"
#include "DataJson.h"
#include <cctype>

static constexpr const char_t* SCHEMA = "lostark.encounter-profile";
static constexpr uint32_t FORMAT_VERSION = 4u;
static constexpr size_t MAX_STAGE_AUXILIARY_COUNT = 8u;
static constexpr uint32_t MAX_REFERENCE_STAGE_DURATION_MS = 60000u;

// 호출 위치 · CEncounterPatternReference::Load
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

// 필수 키가 모두 있는지 확인한 뒤 키 개수도 비교한다. 그래야 철자가 틀린 선택 키도
// 단순히 누락된 기본값으로 취급하지 않고 작성자에게 알려 줄 수 있다.
static bool_t Is_ExactObjectWithOptional(
	const DATA_JSON_VALUE& value,
	const initializer_list<const char_t*> requiredKeys,
	const initializer_list<const char_t*> optionalKeys)
{
	if (!value.Is_Object())
	{
		return false;
	}

	for (const auto* key : requiredKeys)
	{
		if (!value.Find(key))
		{
			return false;
		}
	}

	size_t expected = requiredKeys.size();

	for (const auto* key : optionalKeys)
	{
		if (value.Find(key))
		{
			++expected;
		}
	}

	return value.Get_Object().size() == expected;
}

static bool_t Is_ExactObject(const DATA_JSON_VALUE& value, const initializer_list<const char_t*> keys)
{
	return Is_ExactObjectWithOptional(value, keys, {});
}

// 대표 호출 위치 · Read_EncounterStageHit (outValue에 stage.stageId 전달)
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

// 대표 호출 위치 · Read_EncounterStageHit (outValue에 stage.iDurationMs 전달)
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

// 호출 위치 · Read_EncounterStageHit (outValues에 stage.hitOffsetsMs 전달)
// 출력 outValues의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
static bool_t Read_OptionalOrderedUnsignedArray(
	const DATA_JSON_VALUE& parent,
	const char_t* key,
	const size_t maximumCount,
	const uint32_t maximumValue,
	vector<uint32_t>& outValues)
{
	outValues.clear();

	const DATA_JSON_VALUE* values = parent.Find(key);

	// 판단 1. values의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == values)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 values의 JSON 형식을 먼저 확인한다.
	if (!values->Is_Array() || values->Get_Array().empty() || values->Get_Array().size() > maximumCount)
	{
		return false;
	}

	uint32_t previous = 0u;

	for (size_t index = 0u; index < values->Get_Array().size(); ++index)
	{
		const DATA_JSON_VALUE& value = values->Get_Array()[index];

		if (!value.Is_Number())
		{
			return false;
		}

		const double number = value.Get_Number();

		// 판단 3. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(number) || std::floor(number) != number || number < 0.0 ||
			number > static_cast<double>(maximumValue))
		{
			return false;
		}

		const uint32_t current = static_cast<uint32_t>(number);

		if (0u != index && current <= previous)
		{
			return false;
		}

		outValues.push_back(current);
		previous = current;
	}

	return true;
}

// 대표 호출 위치 · Read_Float
// key로 지정한 JSON 값을 숫자 형식으로 읽는다.
static bool_t Is_FiniteNumber(const DATA_JSON_VALUE& parent, const char_t* key)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	return nullptr != value && value->Is_Number() && std::isfinite(value->Get_Number());
}

// 대표 호출 위치 · Validate_StageActions
// parent에서 key에 대응하는 항목을 찾는다.
static bool_t Is_Boolean(const DATA_JSON_VALUE& parent, const char_t* key)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	return nullptr != value && value->Is_Boolean();
}

// 대표 호출 위치 · Read_EncounterStageHit (outValue에 stage.fHitOuterRadius 전달)
// JSON 항목에서 숫자 값을 읽어 outValue에 기록한다.
static bool_t Read_Float(const DATA_JSON_VALUE& parent, const char_t* key, f32_t& outValue)
{
	if (!Is_FiniteNumber(parent, key))
	{
		return false;
	}

	outValue = static_cast<f32_t>(parent.Find(key)->Get_Number());

	return true;
}

// 호출 위치 · Read_EncounterPatternHeader
// value가 null인 경우 또는 value가 JSON 배열이 아닌 경우 false를 반환한다. key로 지정한 JSON 값을 배열 형식으로 읽는다.
static bool_t Is_FiniteNumberArray(const DATA_JSON_VALUE& parent, const char_t* key)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array())
	{
		return false;
	}

	for (const auto& element : value->Get_Array())
	{
		if (!element.Is_Number() || !std::isfinite(element.Get_Number()))
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · CEncounterPatternReference::Load
// value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
static bool_t Is_StableId(const string& value)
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

// 대표 호출 위치 · Validate_PatternFinale
// pattern에서 "stages", "patternId" 필드를 찾아 스키마 조건을 검사한다.
static bool_t Validate_FiniteStageGraph(const DATA_JSON_VALUE& pattern)
{
	const DATA_JSON_VALUE* stages = pattern.Find("stages");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 stages의 JSON 형식을 먼저 확인한다.
	if (nullptr == stages || !stages->Is_Array() || stages->Get_Array().empty())
	{
		return false;
	}

	const auto& rows = stages->Get_Array();
	unordered_map<string, size_t> stageByAction;

	for (size_t index = 0u; index < rows.size(); ++index)
	{
		string action;

		// 판단 2. stageByAction의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Read_String(rows[index], "actionId", false, action) || !stageByAction.emplace(action, index).second)
		{
			return false;
		}
	}

	vector<vector<size_t>> successors(rows.size());
	vector<size_t> incoming(rows.size(), 0u);

	for (size_t index = 0u; index < rows.size(); ++index)
	{
		bool hasTimeout = false;
		const DATA_JSON_VALUE* branches = rows[index].Find("branches");

		// 판단 3. branches의 참조를 얻은 경우에만 멤버 Is_Array에 접근한다.
		if (nullptr != branches)
		{
			// 판단 3-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 branches의 JSON 형식을 먼저 확인한다.
			if (!branches->Is_Array())
			{
				return false;
			}

			// 판단 3-2. branches->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
			for (const DATA_JSON_VALUE& branch : branches->Get_Array())
			{
				string outcome;
				const DATA_JSON_VALUE* target = branch.Find("nextActionId");

				// 판단 3-2-1. Read_String도 false를 사용하므로 먼저 Read_String의 결과를 확인한다. 이 경우에는 false를 반환한다.
				if (!Read_String(branch, "outcome", false, outcome) || nullptr == target)
				{
					return false;
				}

				hasTimeout = hasTimeout || outcome == "TIMEOUT";

				if (target->Is_Null())
				{
					continue;
				}

				// 판단 3-2-2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 target의 JSON 형식을 먼저 확인한다.
				if (!target->Is_String())
				{
					return false;
				}

				const auto next = stageByAction.find(target->Get_String());

				// 판단 3-2-3. stageByAction의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
				if (stageByAction.end() == next)
				{
					return false;
				}

				string patternId, sourceStageId, targetStageId;

				// 판단 3-2-4. index가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
				if (Read_String(pattern, "patternId", false, patternId) &&
					Read_String(rows[index], "stageId", false, sourceStageId) &&
					Read_String(rows[next->second], "stageId", false, targetStageId) &&
					(patternId == "VALTAN_TRASH" || patternId == "VALTAN_TRASH_CATCH_IF") &&
					(sourceStageId == "RETRY_EXHAUSTED" || sourceStageId == "CATCH_SLAM" ||
					 sourceStageId == "EXECUTE_TAIL") &&
					targetStageId == "RECHARGE_WAIT_02" && branches->Get_Array().size() == 1u && outcome == "TIMEOUT")
				{
					continue;
				}

				successors[index].push_back(next->second);
				++incoming[next->second];
			}
		}

		if (!hasTimeout && index + 1u < rows.size())
		{
			successors[index].push_back(index + 1u);
			++incoming[index + 1u];
		}
	}

	vector<size_t> ready;

	for (size_t index = 0u; index < incoming.size(); ++index)
	{
		if (0u == incoming[index])
		{
			ready.push_back(index);
		}
	}

	for (size_t index = 0u; index < ready.size(); ++index)
	{
		// 판단 4. ready에 넣을 값은 successors[ready[index]]의 각 항목에서 가져온다.
		for (const size_t next : successors[ready[index]])
		{
			if (0u == --incoming[next])
			{
				ready.push_back(next);
			}
		}
	}

	return ready.size() == rows.size();
}

// 호출 위치 · Read_EncounterPatternExtensions
// pattern에서 "serverMotion", "stages" 필드를 찾아 스키마 조건을 검사한다.
static bool_t Validate_PatternServerMotion(const DATA_JSON_VALUE& pattern)
{
	const DATA_JSON_VALUE* motion = pattern.Find("serverMotion");

	// 판단 1. motion의 멤버 Find에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == motion || motion->Is_Null())
	{
		return true;
	}

	if (!Is_ExactObjectWithOptional(
			*motion,
			{"kind",
			 "anchorId",
			 "landingPosition",
			 "apexHeight",
			 "travelStageId",
			 "takeoffStartMs",
			 "takeoffEndMs",
			 "travelStartMs",
			 "travelEndMs"},
			{"moveToAnchorBeforeTakeoff"}))
	{
		return false;
	}

	string kind, anchorId, travelStageId;
	uint32_t takeoffStart = 0u, takeoffEnd = 0u, travelStart = 0u, travelEnd = 0u;

	// 판단 2. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	// 실패 조건 1. 서버 모션의 종류·앵커와 이동 시각을 문서에서 읽고 지원 형태인지 검사한다.
	// 실패 조건 2. 이동 시작은 끝보다 앞서야 유효한 보간 구간이 된다.
	if (!Read_String(*motion, "kind", false, kind) || (kind != "LEAP_TO_ANCHOR" && kind != "LEAP_TO_TARGET") ||
		!Read_String(*motion, "anchorId", false, anchorId) || !Is_StableId(anchorId) ||
		!Read_String(*motion, "travelStageId", false, travelStageId) || !Is_StableId(travelStageId) ||
		!Is_FiniteNumber(*motion, "apexHeight") || motion->Find("apexHeight")->Get_Number() <= 0.0 ||
		motion->Find("apexHeight")->Get_Number() > 200.0 ||
		!Read_Unsigned(*motion, "takeoffStartMs", UINT32_MAX, takeoffStart) ||
		!Read_Unsigned(*motion, "takeoffEndMs", UINT32_MAX, takeoffEnd) ||
		!Read_Unsigned(*motion, "travelStartMs", UINT32_MAX, travelStart) ||
		!Read_Unsigned(*motion, "travelEndMs", UINT32_MAX, travelEnd) || takeoffStart >= takeoffEnd ||
		travelStart >= travelEnd)
	{
		return false;
	}

	const DATA_JSON_VALUE* approach = motion->Find("moveToAnchorBeforeTakeoff");

	if (nullptr != approach && (!approach->Is_Boolean() || (approach->Get_Boolean() && 0u == takeoffStart)))
	{
		return false;
	}

	const DATA_JSON_VALUE* landing = motion->Find("landingPosition");

	// 판단 3. 뒤의 JSON 접근은 배열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == landing || !landing->Is_Array() || landing->Get_Array().size() != 3u ||
		!std::all_of(
			landing->Get_Array().begin(),
			landing->Get_Array().end(),
			[](const DATA_JSON_VALUE& value)
			{
				return value.Is_Number() && std::isfinite(value.Get_Number()) &&
					   std::abs(value.Get_Number()) <= 100000.0;
			}))
	{
		return false;
	}

	const DATA_JSON_VALUE* stages = pattern.Find("stages");

	// 판단 4. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 stages의 JSON 형식을 먼저 확인한다.
	if (nullptr == stages || !stages->Is_Array() || stages->Get_Array().size() < 2u)
	{
		return false;
	}

	uint32_t firstDuration = 0u;

	if (!Read_Unsigned(stages->Get_Array().front(), "durationMs", UINT32_MAX, firstDuration) ||
		takeoffEnd > firstDuration)
	{
		return false;
	}

	const auto travel = std::find_if(
		stages->Get_Array().begin() + 1u,
		stages->Get_Array().end(),
		[&travelStageId](const DATA_JSON_VALUE& stage)
		{
			const DATA_JSON_VALUE* id = stage.Find("stageId");

			return nullptr != id && id->Is_String() && id->Get_String() == travelStageId;
		});
	uint32_t travelDuration = 0u;

	return stages->Get_Array().end() != travel && Read_Unsigned(*travel, "durationMs", UINT32_MAX, travelDuration) &&
		   travelEnd <= travelDuration;
}

// 호출 위치 · Read_EncounterPatternExtensions
// pattern에서 "finale", "invulnerableWhileRunning", "patternId" 필드를 찾아 스키마 조건을 검사한다.
static bool_t Validate_PatternFinale(
	const DATA_JSON_VALUE& pattern, const DATA_JSON_VALUE::ARRAY& patterns, const string& bossArchetypeId)
{
	const DATA_JSON_VALUE* finale = pattern.Find("finale");

	// 판단 1. finale의 멤버 Find에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == finale)
	{
		return true;
	}

	if (!Is_ExactObjectWithOptional(
			*finale,
			{"kind", "ghostArchetypeId", "ghostPatternIds", "spawnHalfExtentsM", "maximumActiveGhosts"},
			{"auxiliarySpawnIntervalMs", "portalSpawnIntervalMs"}))
	{
		return false;
	}

	for (const char_t* intervalKey : {"auxiliarySpawnIntervalMs", "portalSpawnIntervalMs"})
	{
		uint32_t intervalMs = 0u;

		if (nullptr != finale->Find(intervalKey) &&
			(!Read_Unsigned(*finale, intervalKey, 600000u, intervalMs) ||
			 (intervalMs == 0u && string_view(intervalKey) == "auxiliarySpawnIntervalMs")))
		{
			return false;
		}
	}

	string kind, archetype;
	uint32_t maximumActive = 0u;

	// 판단 2. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Read_String(*finale, "kind", false, kind) || kind != "GHOST_PORTAL_LOOP" ||
		!Read_String(*finale, "ghostArchetypeId", false, archetype) || !Is_StableId(archetype) ||
		archetype == bossArchetypeId || !Read_Unsigned(*finale, "maximumActiveGhosts", 64u, maximumActive) ||
		0u == maximumActive || !Is_Boolean(pattern, "invulnerableWhileRunning") ||
		pattern.Find("invulnerableWhileRunning")->Get_Boolean())
	{
		return false;
	}

	const DATA_JSON_VALUE* extents = finale->Find("spawnHalfExtentsM");
	const DATA_JSON_VALUE* children = finale->Find("ghostPatternIds");

	// 판단 3. 뒤의 JSON 접근은 배열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == extents || !extents->Is_Array() || extents->Get_Array().size() != 2u || nullptr == children ||
		!children->Is_Array() || children->Get_Array().empty() || children->Get_Array().size() > 64u ||
		!std::all_of(
			extents->Get_Array().begin(),
			extents->Get_Array().end(),
			[](const DATA_JSON_VALUE& value)
			{
				return value.Is_Number() && std::isfinite(value.Get_Number()) && value.Get_Number() >= 1.0 &&
					   value.Get_Number() <= 100.0;
			}))
	{
		return false;
	}

	const DATA_JSON_VALUE* ownerId = pattern.Find("patternId");

	if (nullptr != ownerId && ownerId->Is_String() && ownerId->Get_String() == "VALTAN_GHOST_FINALE")
	{
		constexpr array<const char_t*, 6u> supportedPool{
			"VALTAN_WHIRLWIND",
			"VALTAN_FOUR_SLASH",
			"VALTAN_SEQUENCE_FOUR",
			"VALTAN_CROSS",
			"VALTAN_CHARGE",
			"VALTAN_CHARGE_2"};
		const auto& pool = children->Get_Array();

		if (pool.size() != 4u && pool.size() != supportedPool.size())
		{
			return false;
		}

		for (size_t index = 0u; index < pool.size(); ++index)
		{
			if (!pool[index].Is_String() || pool[index].Get_String() != supportedPool[index])
			{
				return false;
			}
		}
	}

	unordered_set<string> childIds;

	// 판단 4. children->Get_Array()에서 id에 대응하는 항목을 찾기 위해 childId를 하나씩 대조한다.
	for (const DATA_JSON_VALUE& childId : children->Get_Array())
	{
		// 판단 4-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 childId의 JSON 형식을 먼저 확인한다.
		if (!childId.Is_String() || !Is_StableId(childId.Get_String()) ||
			!childIds.insert(childId.Get_String()).second ||
			(nullptr != ownerId && ownerId->Is_String() && ownerId->Get_String() == childId.Get_String()))
		{
			return false;
		}

		const auto child = std::find_if(
			patterns.begin(),
			patterns.end(),
			[&childId](const DATA_JSON_VALUE& candidate)
			{
				const DATA_JSON_VALUE* id = candidate.Find("patternId");

				return nullptr != id && id->Is_String() && id->Get_String() == childId.Get_String();
			});

		if (patterns.end() == child || nullptr != child->Find("finale") || !Validate_FiniteStageGraph(*child))
		{
			return false;
		}
	}

	return Validate_FiniteStageGraph(pattern);
}

// 호출 위치 · Read_EncounterPatternStages
// stage에서 "motion" 필드를 찾아 스키마 조건을 검사한다.
static bool_t Validate_StageMotion(const DATA_JSON_VALUE& stage, bool_t& outHasForwardMotion)
{
	outHasForwardMotion = false;

	const DATA_JSON_VALUE* motion = stage.Find("motion");

	// 판단 1. motion의 멤버 Find에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == motion)
	{
		return true;
	}

	string kind;

	if (!Read_String(*motion, "kind", false, kind))
	{
		return false;
	}

	if (kind == "PORTAL_TARGET_RUSH")
	{
		uint32_t stageDurationMs = 0u;
		uint32_t retargetDelayMs = 0u;

		if (!Is_ExactObject(*motion, {"kind", "retargetDelayMs", "speedMps", "distanceM"}) ||
			!Read_Unsigned(stage, "durationMs", MAX_REFERENCE_STAGE_DURATION_MS, stageDurationMs) ||
			0u == stageDurationMs || !Read_Unsigned(*motion, "retargetDelayMs", stageDurationMs, retargetDelayMs) ||
			!Is_FiniteNumber(*motion, "speedMps") || !Is_FiniteNumber(*motion, "distanceM"))
		{
			return false;
		}

		const double speedMps = motion->Find("speedMps")->Get_Number();
		const double distanceM = motion->Find("distanceM")->Get_Number();

		// 판단 2. speedMps는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
		if (speedMps <= 0.0 || speedMps > 1000.0 || distanceM <= 0.0 || distanceM > 1000.0)
		{
			return false;
		}

		const double travelEndMs = static_cast<double>(retargetDelayMs) + distanceM / speedMps * 1000.0;
		outHasForwardMotion = travelEndMs <= static_cast<double>(stageDurationMs) + 0.000001;
		return outHasForwardMotion;
	}

	if (kind == "PORTAL_CROSS_ARENA")
	{
		uint32_t cornerIndex = 0u;
		const DATA_JSON_VALUE* extents = motion->Find("halfExtentsM");

		// 판단 3. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 extents의 JSON 형식을 먼저 확인한다.
		if (!Is_ExactObject(*motion, {"kind", "cornerIndex", "halfExtentsM"}) ||
			!Read_Unsigned(*motion, "cornerIndex", 3u, cornerIndex) || nullptr == extents || !extents->Is_Array() ||
			extents->Get_Array().size() != 2u)
		{
			return false;
		}

		return std::all_of(
			extents->Get_Array().begin(),
			extents->Get_Array().end(),
			[](const DATA_JSON_VALUE& value)
			{
				return value.Is_Number() && std::isfinite(value.Get_Number()) && value.Get_Number() >= 1.0 &&
					   value.Get_Number() <= 100.0;
			});
	}

	if (kind == "TO_ARENA_CENTER")
	{
		return Is_ExactObject(*motion, {"kind"});
	}

	if (!Is_ExactObject(*motion, {"kind", "distance"}) || kind != "FORWARD" || !Is_FiniteNumber(*motion, "distance"))
	{
		return false;
	}

	const double distance = motion->Find("distance")->Get_Number();
	outHasForwardMotion = distance > 0.0 && distance <= 1000.0;

	return outHasForwardMotion;
}

// 호출 위치 · Read_EncounterPatternStages (currentPatternId에 pattern.patternId 전달)
// stage에서 "actions", "stageId", "actionId" 등의 필드를 찾아 스키마 조건을 검사한다.
static bool_t Validate_StageActions(
	const DATA_JSON_VALUE& stage,
	const string& currentPatternId,
	const bool_t isTerminalStage,
	unordered_set<string>& activeLifetimes,
	bool_t& outHasCounterableEnter,
	bool_t& outHasCounterableExit,
	bool_t& outHasStaggerEnter,
	bool_t& outHasStaggerExit)
{
	outHasCounterableEnter = false;
	outHasCounterableExit = false;
	outHasStaggerEnter = false;
	outHasStaggerExit = false;

	const DATA_JSON_VALUE* actions = stage.Find("actions");

	// 판단 1. actions의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == actions)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 actions의 JSON 형식을 먼저 확인한다.
	if (!actions->Is_Array() || actions->Get_Array().empty() || actions->Get_Array().size() > MAX_STAGE_AUXILIARY_COUNT)
	{
		return false;
	}

	uint32_t stageDurationMs = 0u;

	if (!Read_Unsigned(stage, "durationMs", MAX_REFERENCE_STAGE_DURATION_MS, stageDurationMs) || 0u == stageDurationMs)
	{
		return false;
	}

	unordered_set<string> actionKeys;

	// 판단 3. actions->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& action : actions->Get_Array())
	{
		const DATA_JSON_VALUE* actionKind = action.Find("kind");

		// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 actionKind의 JSON 형식을 먼저 확인한다.
		if (nullptr == actionKind || !actionKind->Is_String())
		{
			return false;
		}

		if (actionKind->Get_String() == "SPAWN_COMBAT_OBJECT_VOLLEY")
		{
			string trigger;
			string targetId;
			string targetingPolicy;
			string layout;
			string arenaAnchorPolicy;
			uint32_t countPerResolvedTarget = 0u;
			uint32_t maximumTotalObjects = 0u;
			uint32_t spawnCount = 0u;
			uint32_t firstSpawnOffsetMs = 0u;
			uint32_t spawnIntervalMs = 0u;
			uint32_t arenaRandomCount = 0u;

			// 판단 3-2. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
			// 실패 조건 1. 단계 동작의 종류가 요구하는 필드와 생성·반복 매개변수를 먼저 읽는다.
			// 실패 조건 2. 한 번의 생성량과 반복 합계가 허용한 객체 수를 넘으면 그 일정을 실행할 수 없다.
			if (!Is_ExactObject(
					action,
					{"trigger",
					 "kind",
					 "targetId",
					 "targetingPolicy",
					 "countPerResolvedTarget",
					 "layout",
					 "radiusM",
					 "startAngleDegrees",
					 "angleStepDegrees",
					 "allowOverlap",
					 "maximumTotalObjects",
					 "spawnCount",
					 "firstSpawnOffsetMs",
					 "spawnIntervalMs",
					 "arenaRandomCount",
					 "arenaRandomRadiusM",
					 "arenaHeightToleranceM",
					 "arenaAnchorPolicy"}) ||
				!Read_String(action, "trigger", false, trigger) || trigger != "ENTER" ||
				!Read_String(action, "targetId", false, targetId) || !Is_StableId(targetId) ||
				!Read_String(action, "targetingPolicy", false, targetingPolicy) ||
				(targetingPolicy != "PER_ALIVE_PLAYER" && targetingPolicy != "BOSS_RELATIVE" &&
				 targetingPolicy != "ARENA_CENTER") ||
				!Read_String(action, "layout", false, layout) ||
				!Read_Unsigned(action, "countPerResolvedTarget", 8u, countPerResolvedTarget) ||
				0u == countPerResolvedTarget ||
				!Read_Unsigned(action, "maximumTotalObjects", 64u, maximumTotalObjects) ||
				!Read_Unsigned(action, "spawnCount", 64u, spawnCount) || 0u == spawnCount ||
				!Read_Unsigned(action, "firstSpawnOffsetMs", MAX_REFERENCE_STAGE_DURATION_MS, firstSpawnOffsetMs) ||
				firstSpawnOffsetMs >= stageDurationMs ||
				!Read_Unsigned(action, "spawnIntervalMs", MAX_REFERENCE_STAGE_DURATION_MS, spawnIntervalMs) ||
				(spawnCount > 1u && 0u == spawnIntervalMs) || (1u == spawnCount && 0u != spawnIntervalMs) ||
				static_cast<uint64_t>(firstSpawnOffsetMs) + static_cast<uint64_t>(spawnCount - 1u) * spawnIntervalMs >=
					static_cast<uint64_t>(stageDurationMs) ||
				!Read_Unsigned(action, "arenaRandomCount", 32u, arenaRandomCount) ||
				!Is_FiniteNumber(action, "radiusM") || !Is_FiniteNumber(action, "startAngleDegrees") ||
				!Is_FiniteNumber(action, "angleStepDegrees") || !Is_Boolean(action, "allowOverlap") ||
				!Is_FiniteNumber(action, "arenaRandomRadiusM") ||
				action.Find("arenaRandomRadiusM")->Get_Number() < 0.0 ||
				action.Find("arenaRandomRadiusM")->Get_Number() > 1000.0 ||
				!Is_FiniteNumber(action, "arenaHeightToleranceM") ||
				action.Find("arenaHeightToleranceM")->Get_Number() < 0.0 ||
				action.Find("arenaHeightToleranceM")->Get_Number() > 1000.0 ||
				!Read_String(action, "arenaAnchorPolicy", false, arenaAnchorPolicy) ||
				maximumTotalObjects < countPerResolvedTarget + arenaRandomCount)
			{
				return false;
			}

			const double radius = action.Find("radiusM")->Get_Number();
			const double startAngle = action.Find("startAngleDegrees")->Get_Number();
			const double angleStep = action.Find("angleStepDegrees")->Get_Number();
			const bool_t allowOverlap = action.Find("allowOverlap")->Get_Boolean();
			const bool_t isSingle = 1u == countPerResolvedTarget;
			const bool_t hasNoArenaSupplement =
				0u == arenaRandomCount && 0.0 == action.Find("arenaRandomRadiusM")->Get_Number() &&
				0.0 == action.Find("arenaHeightToleranceM")->Get_Number() && arenaAnchorPolicy == "NONE";
			const bool_t hasArenaSupplement =
				arenaRandomCount > 0u && action.Find("arenaRandomRadiusM")->Get_Number() > 0.0 &&
				action.Find("arenaHeightToleranceM")->Get_Number() > 0.0 && arenaAnchorPolicy == "BOSS_SPAWN_POSITION";
			const bool_t isPerAliveArenaContract =
				targetingPolicy == "PER_ALIVE_PLAYER" && (hasNoArenaSupplement || hasArenaSupplement);
			const bool_t isBossRelativeContract =
				(targetingPolicy == "BOSS_RELATIVE" || targetingPolicy == "ARENA_CENTER") &&
				countPerResolvedTarget >= 2u && maximumTotalObjects >= countPerResolvedTarget && 1u == spawnCount &&
				0u == spawnIntervalMs && 0u == arenaRandomCount &&
				0.0 == action.Find("arenaRandomRadiusM")->Get_Number() &&
				0.0 == action.Find("arenaHeightToleranceM")->Get_Number() && arenaAnchorPolicy == "NONE" &&
				layout == "RADIAL" && radius > 0.0 && angleStep > 0.0 &&
				angleStep * static_cast<double>(countPerResolvedTarget) <= 360.000001 && !allowOverlap;

			if (radius < 0.0 ||
				(isSingle &&
				 (layout != "SINGLE" || 0.0 != radius || 0.0 != startAngle || 0.0 != angleStep || allowOverlap)) ||
				(!isSingle && (layout != "RADIAL" || radius <= 0.0 || angleStep <= 0.0 ||
							   angleStep * static_cast<double>(countPerResolvedTarget) > 360.000001 || allowOverlap)) ||
				(!isPerAliveArenaContract && !isBossRelativeContract))
			{
				return false;
			}

			if (currentPatternId == "VALTAN_GHOST_PORTAL_ONCE")
			{
				const DATA_JSON_VALUE* stageId = stage.Find("stageId");
				const DATA_JSON_VALUE* actionId = stage.Find("actionId");
				constexpr double PORTAL_TRIANGLE_RADIUS_M = 13.5;

				// 판단 3-3. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
				// 실패 조건 1. 이 동작이 속한 단계와 액션 ID가 허용된 ACTIVE 동작과 대응해야 한다.
				// 실패 조건 2. 서버 판정에 허용하지 않은 아레나 부가 설정이 섞이면 일반 액션으로 승인하지 않는다.
				if (nullptr == stageId || !stageId->Is_String() || stageId->Get_String() != "ACTIVE" ||
					nullptr == actionId || !actionId->Is_String() ||
					actionId->Get_String() != "valtan.ghost.portal-once.active" || actions->Get_Array().size() != 1u ||
					targetId != "combatobject.valtan.ghost.portal-charge" || targetingPolicy != "BOSS_RELATIVE" ||
					3u != countPerResolvedTarget || layout != "RADIAL" ||
					std::fabs(radius - PORTAL_TRIANGLE_RADIUS_M) > 0.000001 || 30.0 != startAngle ||
					120.0 != angleStep || allowOverlap || 3u != maximumTotalObjects || 1u != spawnCount ||
					0u != firstSpawnOffsetMs || 0u != spawnIntervalMs || 0u != arenaRandomCount ||
					!hasNoArenaSupplement)
				{
					return false;
				}
			}

			const string actionKey = trigger + "\n" + targetId;

			// 판단 3-4. actionKeys의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!actionKeys.insert(actionKey).second)
			{
				return false;
			}

			/* A scheduled volley is still owned by one Server stage action.
				   Its repeated spawns do not open a cross-stage lifetime here. */
			continue;
		}

		if (actionKind->Get_String() == "RELEASE_GRABBED_PLAYERS")
		{
			string trigger;
			string targetId;
			string releaseMode;
			uint32_t durationMs = 0u;

			// 실패 조건 1. 보스 플래그 동작은 지원 필드, ENTER 또는 EXIT 트리거와 대상 ID가 필요하다.
			// 실패 조건 2. 요청하는 값·지속 시간도 허용한 범위에 있어야 해당 시점에 플래그를 바꿀 수 있다.
			if (!Is_ExactObject(
					action,
					{"trigger", "kind", "targetId", "releaseMode", "speedMps", "durationMs", "yawOffsetDegrees"}) ||
				!Read_String(action, "trigger", false, trigger) || (trigger != "ENTER" && trigger != "EXIT") ||
				!Read_String(action, "targetId", false, targetId) || targetId != "boss.attachment.left-hand" ||
				!Read_String(action, "releaseMode", false, releaseMode) || !Is_FiniteNumber(action, "speedMps") ||
				!Is_FiniteNumber(action, "yawOffsetDegrees") || !Read_Unsigned(action, "durationMs", 5000u, durationMs))
			{
				return false;
			}

			const double speedMps = action.Find("speedMps")->Get_Number();
			const double yawOffsetDegrees = action.Find("yawOffsetDegrees")->Get_Number();
			const bool_t isHold =
				releaseMode == "HOLD" && 0.0 == speedMps && 0u == durationMs && 0.0 == yawOffsetDegrees;
			const bool_t isKnockback = (releaseMode == "OPPOSITE_KNOCKBACK" || releaseMode == "ARENA_EJECTION") &&
									   speedMps > 0.0 && speedMps <= 50.0 && durationMs > 0u &&
									   (releaseMode == "ARENA_EJECTION" || 0.0 == yawOffsetDegrees);

			if ((!isHold && !isKnockback) || speedMps < 0.0 || speedMps > 50.0 || std::abs(yawOffsetDegrees) > 180.0)
			{
				return false;
			}

			const string actionKey = trigger + "\n" + targetId;

			if (!actionKeys.insert(actionKey).second)
			{
				return false;
			}

			/* Releasing an attachment is an instantaneous Server command. */
			continue;
		}

		string trigger;
		string kind;
		string targetId;
		uint32_t value = 0u;
		uint32_t durationMs = 0u;

		if (!Is_ExactObject(action, {"trigger", "kind", "targetId", "value", "durationMs"}) ||
			!Read_String(action, "trigger", false, trigger) || !Read_String(action, "kind", false, kind) ||
			!Read_String(action, "targetId", false, targetId) || !Is_StableId(targetId) ||
			!Read_Unsigned(action, "value", UINT32_MAX, value) ||
			!Read_Unsigned(action, "durationMs", UINT32_MAX, durationMs) || (trigger != "ENTER" && trigger != "EXIT"))
		{
			return false;
		}

		if (kind == "DAMAGE_GRABBED_PLAYERS" || kind == "EXECUTE_GRABBED_PLAYERS")
		{
			const bool_t validTarget = kind == "EXECUTE_GRABBED_PLAYERS" ? targetId == "boss.attachment.left-hand"
																		 : 0u == targetId.find("damage.");
			const DATA_JSON_VALUE* hitShape = stage.Find("hitShape");

			// 판단 3-5. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (trigger != "ENTER" || 0u != value || 0u != durationMs || !validTarget ||
				actions->Get_Array().size() != 1u || nullptr == hitShape || !hitShape->Is_String() ||
				hitShape->Get_String() != "NONE")
			{
				return false;
			}

			/* These Server-owned impacts are instantaneous, not paired
				   ENTER/EXIT state. Damage-profile membership stays with the
				   publisher and Server catalog, as for ordinary stage damage. */
			continue;
		}

		bool_t validKind = false;

		if (kind == "SET_BOSS_FLAG")
		{
			validKind = (targetId == "boss.flag.groggy" || targetId == "boss.flag.invulnerable" ||
						 targetId == "boss.flag.counterable") &&
						value <= 1u && 0u == durationMs;
		}
		else if (kind == "SET_STAGGER_GAUGE")
		{
			validKind = targetId == "boss.gauge.stagger" && 0u == durationMs;
		}
		else if (kind == "SET_SHIELD")
		{
			validKind = targetId == "boss.gauge.shield" && 0u == durationMs;
		}
		else if (kind == "SET_PLAYER_BIND")
		{
			validKind = targetId == "player.status.bind" &&
						((trigger == "ENTER" && 5000u == value && durationMs >= 100u && durationMs <= 120000u) ||
						 (trigger == "EXIT" && 0u == value && 0u == durationMs));
		}
		else if (kind == "SET_PLAYER_SILENCE")
		{
			validKind = targetId == "player.status.silence" && trigger == "ENTER" && 1u == value &&
						durationMs >= stageDurationMs && durationMs >= 100u && durationMs <= 120000u;
		}
		else if (kind == "SPAWN_COMBAT_OBJECT")
		{
			validKind = trigger == "ENTER" && 1u == value && 0u == durationMs;
		}
		else if (kind == "SET_GAMEPLAY_PHASE")
		{
			validKind = trigger == "ENTER" && targetId == "boss.phase.gameplay" && (2u == value || 3u == value) &&
						0u == durationMs;
		}
		else if (kind == "RETARGET_RANDOM_ALIVE")
		{
			validKind = trigger == "ENTER" &&
						(targetId == "boss.target.pattern" || targetId == "boss.target.nearest") && 1u == value &&
						0u == durationMs;
		}
		else if (kind == "RETURN_TO_ARENA_CENTER")
		{
			validKind = trigger == "ENTER" && targetId == "boss.arena.center" && 1u == value && 0u == durationMs;
		}
		else if (kind == "SUPPRESS_INTER_STEP_PURSUIT")
		{
			const DATA_JSON_VALUE* stageId = stage.Find("stageId");
			const DATA_JSON_VALUE* actionId = stage.Find("actionId");
			const DATA_JSON_VALUE* branches = stage.Find("branches");
			const bool_t hasNoBranches = nullptr == branches || (branches->Is_Array() && branches->Get_Array().empty());
			validKind = trigger == "EXIT" && targetId == "boss.sequence.inter-step-pursuit" && 0u == value &&
						0u == durationMs && isTerminalStage && currentPatternId == "VALTAN_GHOST_DEATH_AUDITION" &&
						nullptr != stageId && stageId->Is_String() && stageId->Get_String() == "STEP_01" &&
						nullptr != actionId && actionId->Is_String() &&
						actionId->Get_String() == "valtan.sequence.dead.step-01" && hasNoBranches;
		}

		if (!validKind || (trigger == "ENTER" ? 0u == value : 0u != value))
		{
			return false;
		}

		const string actionKey = trigger + "\n" + targetId;

		if (!actionKeys.insert(actionKey).second)
		{
			return false;
		}

		if (kind == "SPAWN_COMBAT_OBJECT" || kind == "SET_GAMEPLAY_PHASE" || kind == "RETARGET_RANDOM_ALIVE" ||
			kind == "RETURN_TO_ARENA_CENTER" || kind == "SUPPRESS_INTER_STEP_PURSUIT" ||
			/* Silence is an ENTER-only deadline-latched status. The Server
				   owns expiry, so it intentionally has no paired EXIT action. */
			kind == "SET_PLAYER_SILENCE")
		{
			continue;
		}

		const string lifetimeKey = kind + "\n" + targetId;

		if (trigger == "ENTER")
		{
			if (!activeLifetimes.insert(lifetimeKey).second)
			{
				return false;
			}
		}
		else if (0u == activeLifetimes.erase(lifetimeKey))
		{
			return false;
		}

		const bool_t isCounterable = kind == "SET_BOSS_FLAG" && targetId == "boss.flag.counterable";
		const bool_t isStagger = kind == "SET_STAGGER_GAUGE" && targetId == "boss.gauge.stagger";
		outHasCounterableEnter = outHasCounterableEnter || (isCounterable && trigger == "ENTER");
		outHasCounterableExit = outHasCounterableExit || (isCounterable && trigger == "EXIT");
		outHasStaggerEnter = outHasStaggerEnter || (isStagger && trigger == "ENTER");
		outHasStaggerExit = outHasStaggerExit || (isStagger && trigger == "EXIT");
	}

	return true;
}

// 호출 위치 · Validate_StageBranches
// outcome가 "TIMEOUT", "COUNTER_HIT", "STAGGER_BROKEN" 등의 허용 토큰 중 하나인지 확인한다.
static bool_t Is_KnownBranchOutcome(const string& outcome)
{
	return outcome == "TIMEOUT" || outcome == "COUNTER_HIT" || outcome == "STAGGER_BROKEN" ||
		   outcome == "WALL_CONTACT" || outcome == "PART_DESTROYED" || outcome == "PROP_DESTROYED" ||
		   outcome == "SUMMON_DEAD" || outcome == "ALL_PLAYERS_GRABBED" || outcome == "ANY_PLAYER_GRABBED" ||
		   outcome == "NAVIGATION_BLOCKED" || outcome == "HEALTH_DAMAGE_THRESHOLD_REACHED";
}

// 호출 위치 · Read_EncounterPatternStages (currentPatternId에 pattern.patternId 전달)
// stage에서 "branches", "playerResponse", "bossResponse" 등의 필드를 찾아 스키마 조건을 검사한다.
static bool_t Validate_StageBranches(
	const DATA_JSON_VALUE& stage,
	const unordered_set<string>& stageActionIds,
	const unordered_set<string>& patternIds,
	const string& currentPatternId,
	const string& currentActionId,
	const bool_t hasForwardMotion,
	const bool_t hasCounterableEnter,
	const bool_t hasCounterableExit,
	const bool_t hasStaggerEnter,
	const bool_t hasStaggerExit)
{
	const DATA_JSON_VALUE* branches = stage.Find("branches");

	// 판단 1. branches의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == branches)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 branches의 JSON 형식을 먼저 확인한다.
	if (!branches->Is_Array() || branches->Get_Array().empty() ||
		branches->Get_Array().size() > MAX_STAGE_AUXILIARY_COUNT)
	{
		return false;
	}

	unordered_set<string> outcomes;
	bool_t hasTimeout = false;
	bool_t hasWallContact = false;
	bool_t hasCounterHit = false;
	bool_t hasStaggerBroken = false;
	bool_t hasNavigationBlocked = false;
	bool_t hasHealthDamageThreshold = false;

	// 판단 3. branches->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& branch : branches->Get_Array())
	{
		string outcome;

		// 판단 3-1. outcomes의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Is_ExactObjectWithOptional(branch, {"outcome", "nextActionId"}, {"nextPatternId"}) ||
			!Read_String(branch, "outcome", false, outcome) || !Is_KnownBranchOutcome(outcome) ||
			!outcomes.insert(outcome).second)
		{
			return false;
		}

		const DATA_JSON_VALUE* nextActionId = branch.Find("nextActionId");
		const DATA_JSON_VALUE* nextPatternId = branch.Find("nextPatternId");

		// 판단 3-2. nextActionId의 멤버 Is_Null에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == nextActionId)
		{
			return false;
		}

		if (!nextActionId->Is_Null())
		{
			// 판단 3-3. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
			if (!nextActionId->Is_String() || !Is_StableId(nextActionId->Get_String()) ||
				0u == stageActionIds.count(nextActionId->Get_String()) || nextActionId->Get_String() == currentActionId)
			{
				return false;
			}
		}

		// 판단 3-4. nextPatternId의 참조를 얻은 경우에만 멤버 Is_String에 접근한다.
		if (nullptr != nextPatternId)
		{
			// 판단 3-4-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
			if (!nextActionId->Is_Null() || !nextPatternId->Is_String() || !Is_StableId(nextPatternId->Get_String()) ||
				nextPatternId->Get_String() == currentPatternId || 0u == patternIds.count(nextPatternId->Get_String()))
			{
				return false;
			}
		}

		hasTimeout = hasTimeout || outcome == "TIMEOUT";
		hasWallContact = hasWallContact || outcome == "WALL_CONTACT";
		hasCounterHit = hasCounterHit || outcome == "COUNTER_HIT";
		hasStaggerBroken = hasStaggerBroken || outcome == "STAGGER_BROKEN";
		hasNavigationBlocked = hasNavigationBlocked || outcome == "NAVIGATION_BLOCKED";
		hasHealthDamageThreshold = hasHealthDamageThreshold || outcome == "HEALTH_DAMAGE_THRESHOLD_REACHED";
	}

	const DATA_JSON_VALUE* response = stage.Find("playerResponse");
	const DATA_JSON_VALUE* bossResponse = stage.Find("bossResponse");

	if (nullptr == bossResponse)
	{
		if (hasHealthDamageThreshold)
		{
			return false;
		}
	}
	else
	{
		string kind;
		uint32_t threshold = 0u;
		const DATA_JSON_VALUE* stageKind = stage.Find("stageKind");

		// 판단 4. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!Is_ExactObject(*bossResponse, {"kind", "threshold"}) || !Read_String(*bossResponse, "kind", false, kind) ||
			kind != "ACCUMULATED_HEALTH_DAMAGE" || !Read_Unsigned(*bossResponse, "threshold", UINT32_MAX, threshold) ||
			0u == threshold || !hasHealthDamageThreshold || nullptr == stageKind || !stageKind->Is_String() ||
			stageKind->Get_String() != "ACTIVE")
		{
			return false;
		}
	}

	return (!hasNavigationBlocked ||
			(nullptr != response && response->Is_String() && response->Get_String() == "CAPTURE")) &&
		   hasTimeout && (!hasWallContact || hasForwardMotion) &&
		   (!hasCounterHit || (hasCounterableEnter && hasCounterableExit)) &&
		   (!hasStaggerBroken || (hasStaggerEnter && hasStaggerExit));
}

// CEncounterPatternReference는 배치와 원본을 찾는 읽기 전용 목록이다.
// 편집 중인 원본은 BalanceTool이 소유한다. 이곳에서 읽지 않은 서버 전용 키도 허용 형식은 확인한다.
static bool_t Read_PatternIdentity(const DATA_JSON_VALUE& entry, ENCOUNTER_PATTERN_REFERENCE& pattern)
{
	// 판단 1. patternId는 액션·연출 문서가 공유하는 키다. 표시 이름을 바꿔도 같은 패턴을 찾아야 한다.
	if (!Read_String(entry, "patternId", false, pattern.patternId) ||
		!Read_String(entry, "displayName", false, pattern.displayName) ||
		!Read_String(entry, "actionId", false, pattern.actionId))
	{
		return false;
	}

	// 판단 2. selectionMode는 이후 도구에서 구분한다. category와 phase 범위는 문서 검사용으로만 쓴다.
	string category;

	if (!Read_String(entry, "selectionMode", false, pattern.selectionMode) ||
		!Read_String(entry, "category", false, category))
	{
		return false;
	}

	if (category != "NORMAL" && category != "IMPORTANT" && category != "MECHANIC")
	{
		return false;
	}

	uint32_t minimumPhase = 0u;
	uint32_t maximumPhase = 0u;

	if (!Read_Unsigned(entry, "minimumPhase", 3u, minimumPhase) ||
		!Read_Unsigned(entry, "maximumPhase", 3u, maximumPhase))
	{
		return false;
	}

	return minimumPhase > 0u && minimumPhase <= maximumPhase;
}

static bool_t Read_TargetAndAim(const DATA_JSON_VALUE& entry, ENCOUNTER_PATTERN_REFERENCE& pattern)
{
	// 대상 선택과 바라보는 방향은 별도 정책이다. 타깃 위치에 붙는 연출은 이 정보로 연결 가능 여부를 검사한다.
	if (!Read_String(entry, "targetPolicy", false, pattern.targetPolicy))
	{
		return false;
	}

	const auto& target = pattern.targetPolicy;

	if (target != "NONE" && target != "NEAREST_EACH_TICK" && target != "LOCK_NEAREST_ON_START" &&
		target != "LOCK_RANDOM_ALIVE_ON_START" && target != "LOCK_RANDOM_ALIVE_BEHIND_ON_START")
	{
		return false;
	}

	if (!Read_String(entry, "aimPolicy", false, pattern.aimPolicy))
	{
		return false;
	}

	const auto& aim = pattern.aimPolicy;

	return aim == "NONE" || aim == "TRACK_TARGET_EACH_TICK" || aim == "LOCK_FACING_ON_START" ||
		   aim == "FACE_MOTION_ANCHOR";
}

static bool_t Read_PatternRequirements(const DATA_JSON_VALUE& entry, ENCOUNTER_PATTERN_REFERENCE& pattern)
{
	// 판단 1. 표시할 발동 줄만 참조 목록에 보관한다. 후보 HP 범위와 동률 순서는 서버가 게시된 PATTERN에서 읽는다.
	uint32_t minimumHealthBar = 0u;
	uint32_t maximumHealthBar = 0u;
	uint32_t triggerOrder = 0u;

	if (!Read_Unsigned(entry, "minimumHealthBar", 1000u, minimumHealthBar) ||
		!Read_Unsigned(entry, "maximumHealthBar", 1000u, maximumHealthBar))
	{
		return false;
	}

	if (!Read_Unsigned(entry, "triggerHealthBar", 1000u, pattern.iTriggerHealthBar) ||
		!Read_Unsigned(entry, "triggerOrder", 1000u, triggerOrder))
	{
		return false;
	}

	// 판단 2. 장갑 상태와 전투 단계는 서로 다른 조건이다. 모르는 문자열을 ANY로 해석하지 않는다.
	string armor;

	if (!Read_String(entry, "armorRequirement", false, armor) ||
		(armor != "ANY" && armor != "ARMORED" && armor != "STRIPPED"))
	{
		return false;
	}

	string phase;

	if (!Read_String(entry, "phaseRequirement", false, phase) ||
		(phase != "ANY" && phase != "PHASE_ONE" && phase != "PHASE_TWO"))
	{
		return false;
	}

	if (!Is_Boolean(entry, "invulnerableWhileRunning"))
	{
		return false;
	}

	uint32_t selectionWeight = 0u;
	uint32_t maximumConsecutiveUses = 0u;

	if (!Read_Unsigned(entry, "selectionWeight", 1000u, selectionWeight) ||
		!Read_Unsigned(entry, "maximumConsecutiveUses", 1000u, maximumConsecutiveUses))
	{
		return false;
	}

	return Is_FiniteNumber(entry, "minimumRange") && Is_FiniteNumber(entry, "maximumRange");
}

// 선택 정책과 원본 action ID를 편집기용 패턴에 복사한다. 서버 전용 속성도 허용한 형식인지 확인한다.
// 호출 위치 · CEncounterPatternReference::Load
static bool_t Read_EncounterPatternHeader(
	const DATA_JSON_VALUE& entry, ENCOUNTER_PATTERN_REFERENCE& pattern, string& outStatus)
{
	// 판단 조건 1. 패턴 헤더는 정해진 필수 필드를 모두 갖추고 지정된 선택 필드만 더 가질 수 있다. 다른 속성이 섞이면 값 해석 전에 헤더 오류를 반환한다.
	if (!Is_ExactObjectWithOptional(
			entry,
			{"patternId",
			 "displayName",
			 "actionId",
			 "sourceActionIds",
			 "selectionMode",
			 "category",
			 "minimumPhase",
			 "maximumPhase",
			 "targetPolicy",
			 "aimPolicy",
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
			{"serverMotion", "finale", "verticalOffsetM"}))
	{
		outStatus = "Encounter pattern has unexpected properties";
		return false;
	}

	// 판단 1. 호출자가 이 패턴에만 쓰는 지역 사본을 넘긴다. 어느 항목이든 실패하면 Load가 기존 목록을 유지한다.
	if (!Read_PatternIdentity(entry, pattern) || !Read_TargetAndAim(entry, pattern) ||
		!Read_PatternRequirements(entry, pattern))
	{
		outStatus = "Encounter pattern field is invalid";
		return false;
	}

	// 판단 2. 원본 동작 번호 목록은 타임라인의 액션 연결에 쓰인다. 선택 속성인 높이 보정은
	// 누락을 허용하지만 명시했다면 0이 아닌 ±100m 안의 유한한 값이어야 한다.
	if (!Is_FiniteNumberArray(entry, "sourceActionIds"))
	{
		outStatus = "Encounter pattern field is invalid";
		return false;
	}

	const auto* height = entry.Find("verticalOffsetM");

	if (height && (!height->Is_Number() || !std::isfinite(height->Get_Number()) || height->Get_Number() == 0.0 ||
				   std::fabs(height->Get_Number()) > 100.0))
	{
		outStatus = "Encounter pattern field is invalid";
		return false;
	}

	for (const auto& sourceId : entry.Find("sourceActionIds")->Get_Array())
	{
		pattern.sourceActionIds.push_back(static_cast<uint32_t>(sourceId.Get_Number()));
	}

	return true;
}

// 단계의 식별자와 시간·형상·피해 프로필을 읽는다. 아직 패턴의 시간축에는 추가하지 않는다.
// 호출 위치 · Read_EncounterPatternStages
static bool_t Read_EncounterStageHit(
	const DATA_JSON_VALUE& stageEntry, const string& patternId, ENCOUNTER_STAGE_REFERENCE& stage, string& outStatus)
{
	// 판단 조건 1. 단계의 필수 항목 누락과 허용하지 않은 속성 추가를 같은 스키마 검증에서 거절한다. 이 지점이 실패하면 해당 패턴의 단계를 해석하지 않는다.
	if (!Is_ExactObjectWithOptional(
			stageEntry,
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
			 "downMs"},
			{"hitOffsetsMs",
			 "motion",
			 "actions",
			 "branches",
			 "playerResponse",
			 "attachmentSlot",
			 "partDamagePolicy",
			 "gripLocalOffset",
			 "counterProxy",
			 "bossResponse",
			 "hitAnchor",
			 "hitActivation",
			 "verticalOffsetM",
			 "attackContacts",
			 "aim"}))
	{
		outStatus = "Encounter stage has unexpected properties: " + patternId;
		return false;
	}

	// 판단 1. 한 단계는 actionId로 자세를 찾고 stageId로 박스와 분기를 연결한다.
	if (!Read_String(stageEntry, "stageId", false, stage.stageId) ||
		!Read_String(stageEntry, "actionId", false, stage.actionId) ||
		!Read_String(stageEntry, "stageKind", false, stage.stageKind))
	{
		outStatus = "Encounter stage field is invalid: " + patternId;
		return false;
	}

	// 판단 2. durationMs는 자세 전체의 길이다. hitDelayMs와 hitIntervalMs는 첫 타격과 후속 타격의 간격이다.
	constexpr auto maxMs = CEncounterPatternReference::MAX_STAGE_DURATION_MS;

	if (!Read_Unsigned(stageEntry, "durationMs", maxMs, stage.iDurationMs) ||
		!Read_String(stageEntry, "hitShape", false, stage.hitShape))
	{
		outStatus = "Encounter stage field is invalid: " + patternId;
		return false;
	}

	if (!Read_Unsigned(stageEntry, "hitCount", 1000u, stage.iHitCount) ||
		!Read_Unsigned(stageEntry, "hitIntervalMs", maxMs, stage.iHitIntervalMs) ||
		!Read_Unsigned(stageEntry, "hitDelayMs", maxMs, stage.iHitDelayMs))
	{
		outStatus = "Encounter stage field is invalid: " + patternId;
		return false;
	}

	// 판단 2-1. 불규칙한 타격은 오프셋 배열로 저장한다. 같은 시각이 두 번 들어가거나 역행하면 거절한다.
	if (!Read_OptionalOrderedUnsignedArray(stageEntry, "hitOffsetsMs", 1000u, maxMs, stage.hitOffsetsMs) ||
		!Parse_ValtanStageAttackContacts(stageEntry.Find("attackContacts"), stage.AttackContacts))
	{
		outStatus = "Encounter stage field is invalid: " + patternId;
		return false;
	}

	// 판단 3. 피해 프로필은 참조 ID다. 도구의 판정 범위를 바꿔도 여기서 피해나 피격자를 결정하지 않는다.
	if (!Read_String(stageEntry, "serverDamageProfileId", true, stage.serverDamageProfileId))
	{
		outStatus = "Encounter stage field is invalid: " + patternId;
		return false;
	}

	if (!Read_Float(stageEntry, "hitOuterRadius", stage.fHitOuterRadius) ||
		!Read_Float(stageEntry, "hitInnerRadius", stage.fHitInnerRadius) ||
		!Read_Float(stageEntry, "hitAngleDegrees", stage.fHitAngleDegrees))
	{
		outStatus = "Encounter stage field is invalid: " + patternId;
		return false;
	}

	if (!Read_Float(stageEntry, "hitLength", stage.fHitLength) ||
		!Read_Float(stageEntry, "hitHalfWidth", stage.fHitHalfWidth))
	{
		outStatus = "Encounter stage field is invalid: " + patternId;
		return false;
	}

	return true;
}

// 선택 속성은 카운터 형상·판정 기준점·활성 구간을 바꾼다. 높이 보정은 부모 패턴의 이동 정책과 함께 검사한다.
// 호출 위치 · Read_EncounterPatternStages
static bool_t Read_EncounterStageHitModifiers(
	const DATA_JSON_VALUE& stageEntry,
	const DATA_JSON_VALUE& entry,
	const string& patternId,
	ENCOUNTER_STAGE_REFERENCE& stage,
	string& outStatus)
{
	const DATA_JSON_VALUE* partDamagePolicy = stageEntry.Find("partDamagePolicy");

	// 판단 1. partDamagePolicy의 참조를 얻은 경우에만 멤버 Is_String에 접근한다.
	if (nullptr != partDamagePolicy)
	{
		// 판단 1-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 partDamagePolicy의 JSON 형식을 먼저 확인한다.
		if (!partDamagePolicy->Is_String() || "DESTROY_FIRST_ELIGIBLE" != partDamagePolicy->Get_String())
		{
			outStatus = "Encounter part-damage policy is invalid: " + patternId + "/" + stage.stageId;
			return false;
		}

		stage.partDamagePolicy = partDamagePolicy->Get_String();
	}

	const DATA_JSON_VALUE* stageVerticalOffset = stageEntry.Find("verticalOffsetM");

	if (nullptr != stageVerticalOffset)
	{
		const DATA_JSON_VALUE* stageMotion = stageEntry.Find("motion");
		const DATA_JSON_VALUE* patternMotion = entry.Find("serverMotion");

		// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 stageVerticalOffset의 JSON 형식을 먼저 확인한다.
		if (!stageVerticalOffset->Is_Number() || !std::isfinite(stageVerticalOffset->Get_Number()) ||
			0.0 == stageVerticalOffset->Get_Number() || std::fabs(stageVerticalOffset->Get_Number()) > 100.0 ||
			(nullptr != stageMotion && !stageMotion->Is_Null()) ||
			(nullptr != patternMotion && !patternMotion->Is_Null()))
		{
			outStatus = "Encounter stage v4 field is invalid: " + patternId + "/" + stage.stageId;
			return false;
		}

		stage.fVerticalOffsetM = static_cast<f32_t>(stageVerticalOffset->Get_Number());
	}

	const DATA_JSON_VALUE* counterProxy = stageEntry.Find("counterProxy");

	if (nullptr != counterProxy)
	{
		string kind;

		// 판단 3. Read_String도 false를 사용하므로 먼저 Read_String의 결과를 확인한다. 이 경우에는 false를 반환한다.
		// 실패 조건 1. 카운터 프록시가 지원하는 모양과 정확한 필드를 먼저 확인한다.
		// 실패 조건 2. 오프셋·범위가 모양의 기준과 맞아야 한다. 전방 호에서 허용하지 않은 축의 값도 거절한다.
		if (!Is_ExactObject(*counterProxy, {"kind", "forwardOffsetM", "rightOffsetM", "radiusM", "arcDegrees"}) ||
			!Read_String(*counterProxy, "kind", false, kind) ||
			(kind != "BOSS_LOCAL_CIRCLE" && kind != "BOSS_FORWARD_ARC") ||
			!Read_Float(*counterProxy, "forwardOffsetM", stage.fCounterProxyForwardOffsetM) ||
			!Read_Float(*counterProxy, "rightOffsetM", stage.fCounterProxyRightOffsetM) ||
			!Read_Float(*counterProxy, "radiusM", stage.fCounterProxyRadiusM) ||
			!Read_Float(*counterProxy, "arcDegrees", stage.fCounterProxyArcDegrees) ||
			std::fabs(stage.fCounterProxyForwardOffsetM) > 20.f || std::fabs(stage.fCounterProxyRightOffsetM) > 20.f ||
			(kind == "BOSS_LOCAL_CIRCLE" && (stage.fCounterProxyRadiusM <= 0.f || stage.fCounterProxyRadiusM > 20.f ||
											 0.f != stage.fCounterProxyArcDegrees)) ||
			(kind == "BOSS_FORWARD_ARC" &&
			 (0.f != stage.fCounterProxyForwardOffsetM || 0.f != stage.fCounterProxyRightOffsetM ||
			  0.f != stage.fCounterProxyRadiusM || 180.f != stage.fCounterProxyArcDegrees)))
		{
			outStatus = "Encounter counter proxy is invalid: " + patternId + "/" + stage.stageId;
			return false;
		}

		stage.counterProxyKind = std::move(kind);
		stage.bHasCounterProxy = true;
	}

	const DATA_JSON_VALUE* hitAnchor = stageEntry.Find("hitAnchor");

	if (nullptr != hitAnchor)
	{
		// 실패 조건 1. 타격 앵커는 종류와 로컬 오프셋이 있어야 위치를 복원할 수 있다.
		// 실패 조건 2. 회전 오프셋이 허용 각도를 벗어나면 범위를 넘긴 앵커를 사용하지 않는다.
		if (!Is_ExactObject(*hitAnchor, {"kind", "forwardOffsetM", "rightOffsetM", "yawOffsetDegrees"}) ||
			!Read_String(*hitAnchor, "kind", false, stage.hitAnchorKind) ||
			("BOSS_CURRENT" != stage.hitAnchorKind && "STAGE_ORIGIN" != stage.hitAnchorKind) ||
			!Read_Float(*hitAnchor, "forwardOffsetM", stage.fHitAnchorForwardOffsetM) ||
			!Read_Float(*hitAnchor, "rightOffsetM", stage.fHitAnchorRightOffsetM) ||
			!Read_Float(*hitAnchor, "yawOffsetDegrees", stage.fHitAnchorYawOffsetDegrees) ||
			std::fabs(stage.fHitAnchorForwardOffsetM) > 1000.f || std::fabs(stage.fHitAnchorRightOffsetM) > 1000.f ||
			std::fabs(stage.fHitAnchorYawOffsetDegrees) > 360.f)
		{
			outStatus = "Encounter stage hit anchor is invalid: " + patternId + "/" + stage.stageId;
			return false;
		}

		stage.bHasHitAnchor = true;
	}

	const DATA_JSON_VALUE* hitActivation = stageEntry.Find("hitActivation");

	if (nullptr != hitActivation)
	{
		string kind;
		string perTargetPolicy;

		// 실패 조건 1. 타격 활성 구간은 지원 종류와 시작·수명으로만 구성할 수 있다.
		// 실패 조건 2. 넓은 정수로 끝 시각을 계산해 단계 경계를 넘는 구간을 거절한다.
		if (!Is_ExactObject(*hitActivation, {"kind", "startMs", "lifetimeMs", "perTargetPolicy"}) ||
			!Read_String(*hitActivation, "kind", false, kind) || "ACTIVE_WINDOW" != kind ||
			!Read_String(*hitActivation, "perTargetPolicy", false, perTargetPolicy) || "ONCE" != perTargetPolicy ||
			!Read_Unsigned(
				*hitActivation,
				"startMs",
				CEncounterPatternReference::MAX_STAGE_DURATION_MS,
				stage.iHitActivationStartMs) ||
			!Read_Unsigned(
				*hitActivation,
				"lifetimeMs",
				CEncounterPatternReference::MAX_STAGE_DURATION_MS,
				stage.iHitActivationLifetimeMs) ||
			0u == stage.iHitActivationLifetimeMs ||
			static_cast<uint64_t>(stage.iHitActivationStartMs) + stage.iHitActivationLifetimeMs > stage.iDurationMs)
		{
			outStatus = "Encounter stage hit activation is invalid: " + patternId + "/" + stage.stageId;
			return false;
		}

		stage.bHasHitActivation = true;
	}

	return true;
}

// 잡기·피격 응답과 타격 시각이 함께 성립하는지 확인한다. 손상된 한 단계만으로도 현재 후보를 거절한다.
// 호출 위치 · Read_EncounterPatternStages
static bool_t Read_EncounterStageHitResponse(
	const DATA_JSON_VALUE& stageEntry, const string& patternId, ENCOUNTER_STAGE_REFERENCE& stage, string& outStatus)
{
	const DATA_JSON_VALUE* playerResponse = stageEntry.Find("playerResponse");
	const DATA_JSON_VALUE* attachmentSlot = stageEntry.Find("attachmentSlot");
	const DATA_JSON_VALUE* gripLocalOffset = stageEntry.Find("gripLocalOffset");

	// 판단 1. playerResponse의 멤버 Is_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if ((nullptr == playerResponse) != (nullptr == attachmentSlot) ||
		(nullptr == playerResponse) != (nullptr == gripLocalOffset))
	{
		outStatus = "Encounter capture hit fields are incomplete: " + patternId + "/" + stage.stageId;
		return false;
	}

	// 판단 2. playerResponse의 참조를 얻은 경우에만 멤버 Is_String에 접근한다.
	if (nullptr != playerResponse)
	{
		uint32_t pushMs = 0u;
		uint32_t downMs = 0u;
		const DATA_JSON_VALUE* knockdown = stageEntry.Find("knockdown");
		PLAYER_HAND_GRIP_LOCAL_OFFSET gripOffset;

		// 판단 2-1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		// 실패 조건 1. 플레이어 반응 값이 잡기 계약의 지원하는 문자열이어야 한다.
		// 실패 조건 2. 잡기의 부착·반응 설정을 함께 확인한다. 다른 반응용 데이터를 잡기 판정에 섞지 않는다.
		if (!playerResponse->Is_String() || !attachmentSlot->Is_String() ||
			!Is_ExactObject(*gripLocalOffset, {"forwardM", "upM", "rightM"}) ||
			!Read_Float(*gripLocalOffset, "forwardM", gripOffset.fForwardM) ||
			!Read_Float(*gripLocalOffset, "upM", gripOffset.fUpM) ||
			!Read_Float(*gripLocalOffset, "rightM", gripOffset.fRightM) ||
			!CPlayerHandGripTransform::Is_ValidGripLocalOffset(gripOffset) ||
			"CAPTURE" != playerResponse->Get_String() || "BOSS_LEFT_HAND" != attachmentSlot->Get_String() ||
			"NONE" == stage.hitShape || !Is_FiniteNumber(stageEntry, "pushRangeM") ||
			0.0 != stageEntry.Find("pushRangeM")->Get_Number() ||
			!Read_Unsigned(stageEntry, "pushMs", CEncounterPatternReference::MAX_STAGE_DURATION_MS, pushMs) ||
			0u != pushMs ||
			!Read_Unsigned(stageEntry, "downMs", CEncounterPatternReference::MAX_STAGE_DURATION_MS, downMs) ||
			0u != downMs || nullptr == knockdown || !knockdown->Is_Boolean() || knockdown->Get_Boolean())
		{
			outStatus = "Encounter capture hit contract is invalid: " + patternId + "/" + stage.stageId;
			return false;
		}

		stage.gripLocalOffset = gripOffset;
	}

	const auto* motion = stageEntry.Find("motion");
	const auto* motionKind = motion ? motion->Find("kind") : nullptr;
	const bool_t hasCenterMotion =
		motionKind && motionKind->Is_String() && motionKind->Get_String() == "TO_ARENA_CENTER";

	if (!LostArk::Shared::Validate_StageAttackContacts(
			stage.AttackContacts,
			stage.iDurationMs,
			stage.hitOffsetsMs,
			stage.iHitCount,
			stage.iHitDelayMs,
			stage.iHitIntervalMs) ||
		(!stage.AttackContacts.empty() &&
		 (stage.bHasHitActivation || stage.gripLocalOffset.has_value() ||
		  (motion && !motion->Is_Null() && !hasCenterMotion) || stage.hitShape == "NONE")))
	{
		outStatus = "Encounter stage attackContacts contract is invalid: " + patternId + "/" + stage.stageId;
		return false;
	}

	const bool_t hasExplicitHitOffsets = !stage.hitOffsetsMs.empty();
	const bool_t validExplicitHitSchedule = hasExplicitHitOffsets && stage.hitOffsetsMs.size() == stage.iHitCount &&
											0u == stage.iHitIntervalMs && 0u == stage.iHitDelayMs &&
											stage.hitOffsetsMs.back() < stage.iDurationMs;
	const bool_t validLegacyHitSchedule =
		!hasExplicitHitOffsets && stage.iHitCount > 0u &&
		(1u == stage.iHitCount ? 0u == stage.iHitIntervalMs : stage.iHitIntervalMs > 0u) &&
		static_cast<uint64_t>(stage.iHitDelayMs) + static_cast<uint64_t>(stage.iHitCount - 1u) * stage.iHitIntervalMs <
			stage.iDurationMs;
	const bool_t validEmptyHitSchedule =
		0u == stage.iHitCount && !hasExplicitHitOffsets && 0u == stage.iHitIntervalMs && 0u == stage.iHitDelayMs;
	const bool_t validActiveWindow = stage.bHasHitActivation && validEmptyHitSchedule && "NONE" != stage.hitShape;

	if ((!stage.bHasHitActivation && !validExplicitHitSchedule && !validLegacyHitSchedule && !validEmptyHitSchedule) ||
		(stage.bHasHitActivation && !validActiveWindow) ||
		("NONE" == stage.hitShape && (stage.bHasHitAnchor || stage.bHasHitActivation)))
	{
		outStatus = "Encounter stage hit schedule is invalid: " + patternId + "/" + stage.stageId;
		return false;
	}

	return true;
}

// 단계 ID를 먼저 모아 뒤에 나오는 분기도 찾을 수 있게 한다. 읽은 순서대로 시작 시각을 누적하고 단계 목록에 넣는다.
// 호출 위치 · CEncounterPatternReference::Load
static bool_t Read_EncounterPatternStages(
	const DATA_JSON_VALUE& entry,
	const unordered_set<string>& allPatternIds,
	ENCOUNTER_PATTERN_REFERENCE& pattern,
	string& outStatus)
{
	const DATA_JSON_VALUE* stages = entry.Find("stages");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 stages의 JSON 형식을 먼저 확인한다.
	if (nullptr == stages || !stages->Is_Array() || stages->Get_Array().empty() ||
		stages->Get_Array().size() > CEncounterPatternReference::MAX_STAGE_COUNT)
	{
		outStatus = "Encounter pattern stage array is invalid: " + pattern.patternId;
		return false;
	}

	unordered_set<string> stageIds;
	unordered_set<string> stageActionIds;

	// 판단 2. stages->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& stageEntry : stages->Get_Array())
	{
		string stageActionId;

		// 판단 2-1. stageActionIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Read_String(stageEntry, "actionId", false, stageActionId) || !Is_StableId(stageActionId) ||
			!stageActionIds.insert(stageActionId).second)
		{
			outStatus = "Encounter pattern stage action identity is invalid: " + pattern.patternId;
			return false;
		}
	}

	unordered_set<string> activeStageActionLifetimes;

	for (const DATA_JSON_VALUE& stageEntry : stages->Get_Array())
	{
		ENCOUNTER_STAGE_REFERENCE stage;

		// 판단 3. stageIds.insert도 stage를 사용하므로 먼저 Read_EncounterStageHit의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Read_EncounterStageHit(stageEntry, pattern.patternId, stage, outStatus) ||
			!Read_EncounterStageHitModifiers(stageEntry, entry, pattern.patternId, stage, outStatus) ||
			!Read_EncounterStageHitResponse(stageEntry, pattern.patternId, stage, outStatus))
		{
			return false;
		}

		// 판단 4. stageIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!stageIds.insert(stage.stageId).second)
		{
			outStatus = "Duplicate encounter stage: " + pattern.patternId + "/" + stage.stageId;
			return false;
		}

		if (const DATA_JSON_VALUE* aim = stageEntry.Find("aim"))
		{
			stage.bHasAimEnd = nullptr != aim->Find("endMs");
			stage.bHasAimResponseScale = nullptr != aim->Find("responseScale");

			// 실패 조건 1. 조준 설정에는 대상 선택 정책이 필요하고, 끝 시각·응답 배율은 허용된 선택 항목이다.
			// 실패 조건 2. 읽은 값의 종류와 범위를 확인해야 현재 단계의 조준 상태로 쓸 수 있다.
			if (!Is_ExactObjectWithOptional(*aim, {"targetPolicy"}, {"endMs", "responseScale"}) ||
				!Read_String(*aim, "targetPolicy", false, stage.aimTargetPolicy) ||
				(stage.aimTargetPolicy != "NEAREST_EACH_TICK" && stage.aimTargetPolicy != "PATTERN_TARGET") ||
				(stage.bHasAimEnd && !Read_Unsigned(*aim, "endMs", stage.iDurationMs, stage.iAimEndMs)) ||
				(stage.bHasAimResponseScale && (!Read_Float(*aim, "responseScale", stage.fAimResponseScale) ||
												stage.fAimResponseScale < 0.01f || stage.fAimResponseScale > 10.f)))
			{
				outStatus = "Encounter stage aim is invalid: " + pattern.patternId + "/" + stage.stageId;
				return false;
			}
		}

		bool_t hasForwardMotion = false;
		bool_t hasCounterableEnter = false;
		bool_t hasCounterableExit = false;
		bool_t hasStaggerEnter = false;
		bool_t hasStaggerExit = false;

		if (!Validate_StageMotion(stageEntry, hasForwardMotion))
		{
			outStatus = "Encounter stage v4 motion is invalid: " + pattern.patternId + "/" + stage.stageId;
			return false;
		}

		if (const DATA_JSON_VALUE* stageMotion = stageEntry.Find("motion"))
		{
			stage.motionKind = stageMotion->Find("kind")->Get_String();
		}

		if (!Validate_StageActions(
				stageEntry,
				pattern.patternId,
				&stageEntry == &stages->Get_Array().back(),
				activeStageActionLifetimes,
				hasCounterableEnter,
				hasCounterableExit,
				hasStaggerEnter,
				hasStaggerExit))
		{
			outStatus = "Encounter stage v4 actions are invalid: " + pattern.patternId + "/" + stage.stageId;
			return false;
		}

		if (!Validate_StageBranches(
				stageEntry,
				stageActionIds,
				allPatternIds,
				pattern.patternId,
				stage.actionId,
				hasForwardMotion,
				hasCounterableEnter,
				hasCounterableExit,
				hasStaggerEnter,
				hasStaggerExit))
		{
			outStatus = "Encounter stage v4 branches are invalid: " + pattern.patternId + "/" + stage.stageId;
			return false;
		}

		if (0.f != stage.fVerticalOffsetM && nullptr == stageEntry.Find("bossResponse"))
		{
			const auto* staggerBranches = stageEntry.Find("branches");
			const bool_t hasStaggerOutcome =
				nullptr != staggerBranches && staggerBranches->Is_Array() &&
				std::any_of(
					staggerBranches->Get_Array().begin(),
					staggerBranches->Get_Array().end(),
					[](const DATA_JSON_VALUE& branch)
					{
						const auto* outcome = branch.Find("outcome");

						return nullptr != outcome && outcome->Is_String() && outcome->Get_String() == "STAGGER_BROKEN";
					});

			if (!hasStaggerEnter || !hasStaggerExit || !hasStaggerOutcome)
			{
				outStatus = "Encounter stage vertical offset has no active response: " + pattern.patternId + "/" +
							stage.stageId;
				return false;
			}
		}

		const DATA_JSON_VALUE* branches = stageEntry.Find("branches");

		// 판단 5. branches의 참조를 얻은 경우에만 멤버 Get_Array에 접근한다.
		if (nullptr != branches)
		{
			stage.bHasCounterHitBranch = std::any_of(
				branches->Get_Array().begin(),
				branches->Get_Array().end(),
				[](const DATA_JSON_VALUE& branch)
				{
					const DATA_JSON_VALUE* outcome = branch.Find("outcome");

					return nullptr != outcome && outcome->Is_String() && "COUNTER_HIT" == outcome->Get_String();
				});
		}

		stage.iStartOffsetMs = pattern.iTotalDurationMs;
		pattern.iTotalDurationMs += stage.iDurationMs;
		pattern.stages.push_back(std::move(stage));
	}

	if (!activeStageActionLifetimes.empty())
	{
		outStatus = "Encounter stage action lifetime is not closed: " + pattern.patternId;
		return false;
	}

	return true;
}

// 패턴 간 참조를 확인하고, 전용 비행 단계가 있으면 클라이언트가 쓸 착지 정보를 구성한다.
// 호출 위치 · CEncounterPatternReference::Load
static bool_t Read_EncounterPatternExtensions(
	const DATA_JSON_VALUE& entry,
	const DATA_JSON_VALUE::ARRAY& patternEntries,
	const string& bossArchetypeId,
	ENCOUNTER_PATTERN_REFERENCE& pattern,
	string& outStatus)
{
	const bool_t isTrash = pattern.patternId == "VALTAN_TRASH" || pattern.patternId == "VALTAN_TRASH_CATCH_IF" ||
						   pattern.patternId == "VALTAN_TRASH_CATCH_SUCCESS" ||
						   pattern.patternId == "VALTAN_TRASH_CATCH_FAIL";

	if (!Validate_PatternServerMotion(entry) || !Validate_PatternFinale(entry, patternEntries, bossArchetypeId) ||
		(isTrash && !Validate_FiniteStageGraph(entry)))
	{
		outStatus = "Encounter pattern extensions are invalid: " + pattern.patternId;
		return false;
	}

	const DATA_JSON_VALUE* serverMotion = entry.Find("serverMotion");

	// 판단 1. serverMotion의 JSON 태그를 검사한 뒤 Get_Object로 값을 읽는다.
	if (nullptr != serverMotion && serverMotion->Is_Object())
	{
		ENCOUNTER_PATTERN_SERVER_MOTION_REFERENCE projectedMotion;
		projectedMotion.kind = serverMotion->Find("kind")->Get_String();
		projectedMotion.anchorId = serverMotion->Find("anchorId")->Get_String();

		const DATA_JSON_VALUE::ARRAY& landing = serverMotion->Find("landingPosition")->Get_Array();

		for (size_t coordinate = 0u; coordinate < projectedMotion.landingPosition.size(); ++coordinate)
		{
			projectedMotion.landingPosition[coordinate] = static_cast<f32_t>(landing[coordinate].Get_Number());
		}

		const DATA_JSON_VALUE* moveToAnchor = serverMotion->Find("moveToAnchorBeforeTakeoff");
		projectedMotion.bMoveToAnchorBeforeTakeoff = nullptr != moveToAnchor && moveToAnchor->Get_Boolean();
		pattern.serverMotion = std::move(projectedMotion);
	}

	return true;
}

NS_BEGIN(Client)
bool_t CEncounterPatternReference::Load(const std::filesystem::path& path, string& outStatus)
{
	string text;

	// 판단 1. CDataJson::Parse도 text를 사용하므로 먼저 Read_TextFile의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (path.empty() || !Read_TextFile(path, text))
	{
		outStatus = "Encounter reference is unreadable: " + path.string();
		return false;
	}

	string parseError;
	DATA_JSON_VALUE root;

	if (!CDataJson::Parse(text, root, parseError))
	{
		outStatus = "Encounter reference parse failed: " + parseError;
		return false;
	}

	if (!Is_ExactObjectWithOptional(
			root,
			{"schema",
			 "formatVersion",
			 "encounterId",
			 "bossArchetypeId",
			 "authority",
			 "fixedTickHz",
			 "states",
			 "patterns"},
			{"introPatternId"}))
	{
		outStatus = "Encounter reference root has unexpected properties";
		return false;
	}

	string schema;
	string encounterId;
	string bossArchetypeId;
	string authority;
	uint32_t formatVersion = 0u;
	uint32_t fixedTickHz = 0u;

	// 판단 2. 버전이 다르면 같은 키를 다른 단위로 해석할 수 있어 패턴 목록에 들어가기 전에 중단한다.
	if (!Read_String(root, "schema", false, schema) || schema != SCHEMA ||
		!Read_Unsigned(root, "formatVersion", FORMAT_VERSION, formatVersion) || formatVersion != FORMAT_VERSION)
	{
		outStatus = "Encounter reference header is invalid";
		return false;
	}

	if (!Read_String(root, "encounterId", false, encounterId) ||
		!Read_String(root, "bossArchetypeId", false, bossArchetypeId) ||
		!Read_String(root, "authority", false, authority))
	{
		outStatus = "Encounter reference header is invalid";
		return false;
	}

	// 판단 2-1. 단계의 밀리초를 To_ServerTick에서 서버 틱으로 바꾸려면 양수인 기준 주파수가 필요하다.
	if (!Read_Unsigned(root, "fixedTickHz", MAX_FIXED_TICK_HZ, fixedTickHz) || fixedTickHz == 0u)
	{
		outStatus = "Encounter reference header is invalid";
		return false;
	}

	const DATA_JSON_VALUE* states = root.Find("states");
	const DATA_JSON_VALUE* patterns = root.Find("patterns");

	// 판단 2. 뒤의 JSON 접근은 배열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == states || !states->Is_Array() || nullptr == patterns || !patterns->Is_Array() ||
		patterns->Get_Array().empty() || patterns->Get_Array().size() > MAX_PATTERN_COUNT)
	{
		outStatus = "Encounter reference pattern array is invalid";
		return false;
	}

	vector<ENCOUNTER_PATTERN_REFERENCE> staged;
	staged.reserve(patterns->Get_Array().size());

	// 뒤쪽 패턴을 가리키는 분기도 처리할 수 있게, ID 누락과 중복을 세부 파싱 전에 거절한다.
	unordered_set<string> allPatternIds;

	// 판단 3. patterns->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& entry : patterns->Get_Array())
	{
		string patternId;

		// 판단 3-1. allPatternIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Read_String(entry, "patternId", false, patternId) || !Is_StableId(patternId) ||
			!allPatternIds.insert(patternId).second)
		{
			outStatus = "Encounter pattern identity is invalid or duplicated";
			return false;
		}
	}

	// 판단 4. 패턴 하나를 완성한 뒤 임시 목록에 넣는다. 뒤의 단계나 분기가 잘못돼도 현재 도구의 선택 목록은 남는다.
	for (const DATA_JSON_VALUE& entry : patterns->Get_Array())
	{
		ENCOUNTER_PATTERN_REFERENCE pattern;

		if (!Read_EncounterPatternHeader(entry, pattern, outStatus) ||
			!Read_EncounterPatternStages(entry, allPatternIds, pattern, outStatus) ||
			!Read_EncounterPatternExtensions(entry, patterns->Get_Array(), bossArchetypeId, pattern, outStatus))
		{
			return false;
		}

		staged.push_back(std::move(pattern));
	}

	m_EncounterId = std::move(encounterId);
	m_BossArchetypeId = std::move(bossArchetypeId);
	m_iFixedTickHz = fixedTickHz;
	m_Patterns = std::move(staged);
	m_isReady = true;
	outStatus =
		"Loaded encounter reference: " + m_EncounterId + " (" + std::to_string(m_Patterns.size()) + " patterns)";

	return true;
}

// m_EncounterId, m_BossArchetypeId, m_Patterns를 비우고 m_isReady 값을 false로 되돌린다.
void CEncounterPatternReference::Clear()
{
	m_EncounterId.clear();
	m_BossArchetypeId.clear();
	m_iFixedTickHz = 0u;
	m_Patterns.clear();
	m_isReady = false;
}

// 직접 호출 · CCameraTool::Get_MaximumCueDuration(CameraTool.cpp)
// m_Patterns에서 patternId 값이 patternId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::ENCOUNTER_PATTERN_REFERENCE* CEncounterPatternReference::Find_Pattern(const string& patternId) const
{
	for (const auto& pattern : m_Patterns)
	{
		if (pattern.patternId == patternId)
		{
			return &pattern;
		}
	}

	return nullptr;
}

// 호출 위치 · CMapTool::Render_DestructionTimeline(MapTool_DestructionPanels.cpp)
// 1초는 1000ms다. 정수 나눗셈 전에 999를 더해 올림하므로 연출 경계가 지정한 시각보다 빨리 열리지 않는다.
uint32_t CEncounterPatternReference::To_ServerTick(const uint32_t milliseconds, const uint32_t fixedTickHz)
{
	if (0u == fixedTickHz)
	{
		return 0u;
	}

	const uint64_t numerator = static_cast<uint64_t>(milliseconds) * static_cast<uint64_t>(fixedTickHz) + 999ull;

	return static_cast<uint32_t>(numerator / 1000ull);
}
NS_END
