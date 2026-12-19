#include "CharacterActionCombatDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"
#include <Windows.h>

using Json = DATA_JSON_VALUE;
using Row = CHARACTER_ACTION_COMBAT_ROW;

// 호출 위치 · Text
// value에서 name 필드를 찾는다. 필수 필드가 빠지면 예외로 거부한다.
static const Json& Field(const Json& value, const char* name)
{
	const auto* found = value.Find(name);

	// 판단 1. 필수 입력을 읽지 못한 상태에서는 정상값을 만들어 반환할 수 없다. 이 함수의 실패 계약에 따라 예외를 전달한다.
	if (!found)
	{
		throw runtime_error(string("Missing combat field: ") + name);
	}

	return *found;
}
// 대표 호출 위치 · Decode
// name로 지정한 JSON 값을 문자열 형식으로 읽는다.
static string Text(const Json& value, const char* name)
{
	const auto& found = Field(value, name);

	if (!found.Is_String())
	{
		throw runtime_error(string("Invalid combat text: ") + name);
	}

	return found.Get_String();
}
// 대표 호출 위치 · Integer
// name로 지정한 JSON 값을 숫자 형식으로 읽는다.
static double Number(const Json& value, const char* name)
{
	const auto& found = Field(value, name);

	if (!found.Is_Number() || !std::isfinite(found.Get_Number()))
	{
		throw runtime_error(string("Invalid combat number: ") + name);
	}

	return found.Get_Number();
}
// 대표 호출 위치 · Decode
// n 값을 static_cast<std::uint32_t>에 전달해 호출자가 사용할 결과 형식으로 변환한다.
static uint32_t Integer(const Json& value, const char* name)
{
	const double n = Number(value, name);

	if (n < 0.0 || n > UINT32_MAX || std::floor(n) != n)
	{
		throw runtime_error(string("Invalid combat integer: ") + name);
	}

	return static_cast<uint32_t>(n);
}
// 호출 위치 · Decode
// name로 지정한 JSON 값을 배열 형식으로 읽는다.
static const Json::ARRAY& Array(const Json& value, const char* name)
{
	const auto& found = Field(value, name);

	if (!found.Is_Array())
	{
		throw runtime_error(string("Invalid combat array: ") + name);
	}

	return found.Get_Array();
}
// 대표 호출 위치 · CCharacterActionCombatDocument::Reload
// path 경로를 바이너리 스트림 stream으로 열어 읽는다.
static bool Read(const std::filesystem::path& path, string& text)
{
	ifstream stream(path, std::ios::binary);

	if (!stream)
	{
		return false;
	}

	text.assign(std::istreambuf_iterator<char>(stream), {});

	return !stream.bad();
}
// 대표 호출 위치 · Validate (id에 row.strColliderId 전달)
// id의 길이를 128 기준으로 제한하고 허용 문자 집합 밖의 문자가 있는지 검사한다.
static bool Stable(const string& id)
{
	return !id.empty() && id.size() <= 128u &&
		   id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == string::npos;
}
// 대표 호출 위치 · CCharacterActionCombatDocument::Save_Atomic
// 입력 숫자를 내림값과 비교해 소수 부분이 있는지 확인한다. 정수 조건을 통과한 값만 이후 처리에 사용한다.
static void Validate(const Row& row)
{
	// 판단 1. row.fRange가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 실패 조건 1. 충돌체·로직·결과 ID와 결과 종류가 올바르게 연결되어야 한다.
	// 실패 조건 2. 타격 시각과 모양별 길이·반경·각도가 모순되면 판정 재현이 불가능해 해당 충돌체 ID로 오류를 전달한다.
	if (!Stable(row.strColliderId) || !Stable(row.strLogicId) || !Stable(row.strResultId) ||
		(row.strResultKind != "DAMAGE" && row.strResultKind != "STAGGER" && row.strResultKind != "COUNTER") ||
		row.iSkillId == 0u || row.iAreaType < 1u || row.iAreaType > 3u || row.iTimeMs > 600000u ||
		row.iRepeatCount == 0u || row.iRepeatCount > 64u || row.iRepeatMs > 100000u ||
		(row.iRepeatCount > 1u && row.iRepeatMs == 0u) || (row.bContact && row.iTimeMs != 0u) || row.iPushMs > 10000u ||
		row.iMaxTargets > 64u || !std::isfinite(row.fRange) || row.fRange <= 0.0 || row.fRange > 1000.0 ||
		!std::isfinite(row.fAngleDegrees) || row.fAngleDegrees < 0.0 || row.fAngleDegrees > 360.0 ||
		std::floor(row.fAngleDegrees) != row.fAngleDegrees || !std::isfinite(row.fWidth) || row.fWidth < 0.0 ||
		row.fWidth > 1000.0 || !std::isfinite(row.fHeight) || row.fHeight < 0.0 || row.fHeight > 1000.0 ||
		!std::isfinite(row.fOffset) || std::abs(row.fOffset) > 1000.0 || !std::isfinite(row.fInner) ||
		row.fInner < 0.0 || row.fInner >= row.fRange || !std::isfinite(row.fPushRange) ||
		std::abs(row.fPushRange) > 50.0 || (row.iPushMs == 0u && row.fPushRange != 0.0) ||
		(row.iAreaType == 2u && row.fWidth <= 0.0) || (row.iAreaType != 2u && row.fWidth != 0.0) ||
		(row.iAreaType != 3u && row.fAngleDegrees != 0.0) || (row.iAreaType == 2u && row.fInner != 0.0) ||
		(row.iAreaType == 3u && row.fAngleDegrees <= 0.0))
	{
		throw runtime_error("Invalid collider schedule, shape, or Result: " + row.strColliderId);
	}
}
// 대표 호출 위치 · CCharacterActionCombatDocument::Reload (반환값을 rows에 저장)
// root에서 "schema", "skills" 필드를 찾아 해당 값으로 저작 문서를 구성한다.
static vector<Row> Decode(const Json& root)
{
	if (Text(root, "schema") != "lostark.animation-hit-shapes" || Integer(root, "formatVersion") != 4u)
	{
		throw runtime_error("Character combat requires imported HitShapes v4");
	}

	vector<Row> rows;
	unordered_set<string> ids;

	for (const auto& skill : Array(root, "skills"))
	{
		const auto skillId = Integer(skill, "skillId");
		auto append =
			[&](const Json& owner, const uint32_t stage, const uint32_t projectile, const uint32_t projectileStart)
		{
			uint32_t repeatTotal = 0u;
			const auto& hits = Array(owner, "hits");

			if (hits.size() > (projectile == UINT32_MAX ? 192u : 48u))
			{
				throw runtime_error("Too many character colliders");
			}

			for (const auto& hit : hits)
			{
				Row row;
				row.iSkillId = skillId;
				row.iStageIndex = stage;
				row.iProjectileIndex = projectile;
				row.iProjectileStartMs = projectileStart;
				row.strColliderId = Text(hit, "colliderId");

				const auto& logic = Field(hit, "logic");
				const auto& result = Field(hit, "result");
				row.strLogicId = Text(logic, "logicId");
				row.strResultId = Text(result, "resultId");
				row.strResultKind = Text(result, "resultKind");

				if (Text(logic, "logicType") != "DURATION" || Text(logic, "judgementKind") != "AREA_OVERLAP" ||
					Text(result, "logicType") != "RESULT" || Text(logic, "colliderId") != row.strColliderId ||
					Text(logic, "resultId") != row.strResultId || !ids.insert(row.strColliderId).second ||
					!ids.insert(row.strLogicId).second || !ids.insert(row.strResultId).second)
				{
					throw runtime_error("Collider / Logic / Result identity join failed: " + row.strColliderId);
				}

				const bool isProjectile = projectile != UINT32_MAX;
				row.iTimeMs = Integer(hit, isProjectile ? "atMs" : "timeMs");
				row.iRepeatCount = Integer(hit, isProjectile ? "count" : "repeatCount");
				row.iRepeatMs = Integer(hit, isProjectile ? "everyMs" : "repeatMs");

				if (isProjectile)
				{
					const auto trigger = Text(hit, "trigger");

					if (trigger != "CONTACT" && trigger != "TIMED")
					{
						throw runtime_error("Unknown projectile trigger");
					}

					row.bContact = trigger == "CONTACT";
				}

				row.iAreaType = Integer(hit, "areaType");
				row.iMaxTargets = Integer(hit, "maxTargets");
				row.iPushMs = Integer(hit, "pushMs");
				row.fRange = Number(hit, "range");
				row.fAngleDegrees = Number(hit, "angle");
				row.fWidth = Number(hit, "width");
				row.fHeight = Number(hit, "height");
				row.fOffset = Number(hit, "offset");
				row.fInner = Number(hit, "inner");
				row.fPushRange = Number(hit, "pushRange");
				Validate(row);

				if (!row.bContact)
				{
					repeatTotal += row.iRepeatCount;
				}

				rows.push_back(std::move(row));
			}

			if (repeatTotal > 192u)
			{
				throw runtime_error("Collider repeats exceed the bounded runtime mask");
			}
		};
		auto stage = [&](const Json& owner, uint32_t stageIndex)
		{
			append(owner, stageIndex, UINT32_MAX, 0u);

			if (const auto* projectiles = owner.Find("projectiles"))
			{
				// 판단 1. 뒤의 JSON 접근은 배열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
				if (!projectiles->Is_Array())
				{
					throw runtime_error("Invalid projectile array");
				}

				uint32_t index = 0u;

				for (const auto& projectile : projectiles->Get_Array())
				{
					append(projectile, stageIndex, index++, Integer(projectile, "timeMs"));
				}
			}
		};

		if (const auto* stages = skill.Find("stages"))
		{
			if (!stages->Is_Array())
			{
				throw runtime_error("Invalid combat stages");
			}

			for (const auto& item : stages->Get_Array())
			{
				stage(item, Integer(item, "stageIndex"));
			}
		}
		else
		{
			stage(skill, 0u);
		}
	}

	return rows;
}
// 호출 위치 · CCharacterActionCombatDocument::Save_Atomic (반환값을 candidate에 저장)
// JSON 배열과 객체를 재귀적으로 복사하면서 충돌 판정 행을 교체하고 해당 배열을 안정 정렬한다. 객체 키의 삽입 순서는 유지한다.
static Json ReplaceRows(const Json& value, const unordered_map<string, const Row*>& rows)
{
	// 판단 1. value의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
	if (value.Is_Array())
	{
		Json::ARRAY values;

		// 판단 1-1. values에 넣을 값은 value.Get_Array()의 각 항목에서 가져온다.
		for (const auto& item : value.Get_Array())
		{
			values.push_back(ReplaceRows(item, rows));
		}

		// A collider's stable identity survives timeline moves and source order changes.
		if (!values.empty() && values.front().Find("colliderId") && values.front().Find("result"))
		{
			std::stable_sort(
				values.begin(),
				values.end(),
				[](const Json& a, const Json& b)
				{
					const bool projectile = a.Find("trigger") != nullptr;
					const bool contactA = projectile && Text(a, "trigger") == "CONTACT";
					const bool contactB = projectile && Text(b, "trigger") == "CONTACT";

					if (contactA != contactB)
					{
						return contactA;
					}

					return Number(a, projectile ? "atMs" : "timeMs") < Number(b, projectile ? "atMs" : "timeMs");
				});
		}

		return Json::Array(std::move(values));
	}

	if (!value.Is_Object())
	{
		return value;
	}

	auto fields = value.Get_Object();

	if (value.Find("colliderId") && value.Find("result"))
	{
		const auto& row = *rows.at(Text(value, "colliderId"));
		const bool projectile = row.iProjectileIndex != UINT32_MAX;
		auto number = [&](const char* name, double n)
		{
			fields.insert_or_assign(name, Json::Number(n));
		};

		number(projectile ? "atMs" : "timeMs", row.iTimeMs);
		number(projectile ? "count" : "repeatCount", row.iRepeatCount);
		number(projectile ? "everyMs" : "repeatMs", row.iRepeatMs);
		number("areaType", row.iAreaType);
		number("range", row.fRange);
		number("angle", row.fAngleDegrees);
		number("width", row.fWidth);
		number("height", row.fHeight);
		number("offset", row.fOffset);
		number("inner", row.fInner);
		number("maxTargets", row.iMaxTargets);
		number("pushMs", row.iPushMs);
		number("pushRange", row.fPushRange);
	}
	else
	{
		for (auto& [name, item] : fields)
		{
			item = ReplaceRows(item, rows);
		}
	}

	return Json::Object(std::move(fields), value.Get_ObjectInsertionOrder());
}
// 호출 위치 · Restructure
// JSON 객체의 projectiles가 하나 이상의 항목을 가진 배열일 때 투사체가 정의된 것으로 판단한다.
static bool Carries_Projectiles(const Json& owner)
{
	const auto* projectiles = owner.Find("projectiles");

	return projectiles && projectiles->Is_Array() && !projectiles->Get_Array().empty();
}
// Which collider identities the file on disk already carries. Everything the
// draft holds beyond this set was created by Insert_CasterHit.
// 호출 위치 · CCharacterActionCombatDocument::Save_Atomic
// value가 JSON 객체가 아닌 경우 이 단계에서 반환한다. 입력 ids와 item를 Collect_ColliderIds에 전달한다.
static void Collect_ColliderIds(const Json& value, unordered_set<string>& ids)
{
	// 판단 1. value의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
	if (value.Is_Array())
	{
		for (const auto& item : value.Get_Array())
		{
			Collect_ColliderIds(item, ids);
		}

		return;
	}

	if (!value.Is_Object())
	{
		return;
	}

	if (value.Find("colliderId") && value.Find("result"))
	{
		ids.insert(Text(value, "colliderId"));
		return;
	}

	for (const auto& [name, item] : value.Get_Object())
	{
		Collect_ColliderIds(item, ids);
	}
}
// Exactly the v4 caster hit field set the existing publisher asserts.
// 대표 호출 위치 · Restructure
// std::move(hit)를 Json::Object에 넘긴다.
static Json New_CasterHit(const Row& row)
{
	Json::OBJECT logic{
		{"logicId", Json::String(row.strLogicId)},
		{"logicType", Json::String("DURATION")},
		{"judgementKind", Json::String("AREA_OVERLAP")},
		{"colliderId", Json::String(row.strColliderId)},
		{"resultId", Json::String(row.strResultId)}};
	Json::OBJECT result{
		{"resultId", Json::String(row.strResultId)},
		{"logicType", Json::String("RESULT")},
		{"resultKind", Json::String(row.strResultKind)}};
	Json::OBJECT hit{
		{"timeMs", Json::Number(row.iTimeMs)},
		{"repeatCount", Json::Number(row.iRepeatCount)},
		{"repeatMs", Json::Number(row.iRepeatMs)},
		{"areaType", Json::Number(row.iAreaType)},
		{"range", Json::Number(row.fRange)},
		{"angle", Json::Number(row.fAngleDegrees)},
		{"width", Json::Number(row.fWidth)},
		{"height", Json::Number(row.fHeight)},
		{"offset", Json::Number(row.fOffset)},
		{"inner", Json::Number(row.fInner)},
		{"maxTargets", Json::Number(row.iMaxTargets)},
		{"pushMs", Json::Number(row.iPushMs)},
		{"pushRange", Json::Number(row.fPushRange)},
		{"colliderId", Json::String(row.strColliderId)},
		{"logic", Json::Object(std::move(logic), {"logicId", "logicType", "judgementKind", "colliderId", "resultId"})},
		{"result", Json::Object(std::move(result), {"resultId", "logicType", "resultKind"})}};

	return Json::Object(
		std::move(hit),
		{"timeMs",
		 "repeatCount",
		 "repeatMs",
		 "areaType",
		 "range",
		 "angle",
		 "width",
		 "height",
		 "offset",
		 "inner",
		 "maxTargets",
		 "pushMs",
		 "pushRange",
		 "colliderId",
		 "logic",
		 "result"});
}
using PENDING_HITS = map<pair<uint32_t, uint32_t>, vector<const Row*>>;
// 호출 위치 · Restructure (반환값을 hits에 저장)
// hit 항목을 hits 끝에 추가해 수집한 순서를 보존한다.
static Json::ARRAY Rebuild_Hits(
	const Json& owner,
	const unordered_map<string, const Row*>& rows,
	PENDING_HITS& pending,
	const uint32_t skillId,
	const uint32_t stageIndex)
{
	Json::ARRAY hits;

	// 판단 1. hits에 넣을 값은 Array(owner, "hits")의 각 항목에서 가져온다.
	for (const auto& hit : Array(owner, "hits"))
	{
		if (rows.contains(Text(hit, "colliderId")))
		{
			hits.push_back(hit);
		}
	}

	const auto created = pending.find({skillId, stageIndex});

	// 판단 2. pending의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 호출자에게 hits를 반환한다.
	if (created == pending.end())
	{
		return hits;
	}

	for (const auto* row : created->second)
	{
		hits.push_back(New_CasterHit(*row));
	}

	pending.erase(created);

	return hits;
}
// Adds the caster hits Insert_CasterHit created and drops the ones
// Remove_CasterHit retired. Every other field, projectiles included, is
// carried verbatim; ReplaceRows then rewrites the numbers and re-sorts.
// 호출 위치 · CCharacterActionCombatDocument::Save_Atomic
// 입력 rows와 skill, pending를 Rebuild_Hits에 전달한다.
static Json Restructure(
	const Json& root,
	const unordered_map<string, const Row*>& rows,
	const unordered_set<string>& carried,
	const unordered_map<uint32_t, size_t>& comboStages)
{
	PENDING_HITS pending;

	for (const auto& [id, row] : rows)
	{
		if (carried.contains(id))
		{
			continue;
		}

		if (row->iProjectileIndex != UINT32_MAX)
		{
			throw runtime_error("Only caster hits can be created here: " + id);
		}

		pending[{row->iSkillId, row->iStageIndex}].push_back(row);
	}

	for (auto& [owner, created] : pending)
	{
		std::stable_sort(
			created.begin(),
			created.end(),
			[](const Row* left, const Row* right)
			{
				return left->strColliderId < right->strColliderId;
			});
	}

	Json::ARRAY skills;

	// 판단 1. rebuilt에 넣을 값은 Array(root, "skills")의 각 항목에서 가져온다.
	for (const auto& skill : Array(root, "skills"))
	{
		const auto skillId = Integer(skill, "skillId");
		auto fields = skill.Get_Object();

		if (const auto* stages = skill.Find("stages"))
		{
			if (!stages->Is_Array())
			{
				throw runtime_error("Invalid combat stages");
			}

			Json::ARRAY rebuilt;

			// 판단 1-1. rebuilt에 넣을 값은 stages->Get_Array()의 각 항목에서 가져온다.
			for (const auto& stage : stages->Get_Array())
			{
				const auto stageIndex = Integer(stage, "stageIndex");
				auto stageFields = stage.Get_Object();
				auto hits = Rebuild_Hits(stage, rows, pending, skillId, stageIndex);

				if (hits.empty() && !Carries_Projectiles(stage))
				{
					throw runtime_error("A combat stage keeps at least one hit or projectile");
				}

				stageFields.insert_or_assign("hits", Json::Array(std::move(hits)));
				rebuilt.push_back(Json::Object(std::move(stageFields), stage.Get_ObjectInsertionOrder()));
			}

			// 판단 1-2. pending에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 item에 이어 받는다.
			for (auto item = pending.begin(); item != pending.end();)
			{
				// 판단 1-2-1. item->first.first와 skillId가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
				if (item->first.first != skillId)
				{
					++item;
					continue;
				}

				Json::ARRAY hits;

				// 판단 1-2-2. hits에 넣을 값은 item->second의 각 항목에서 가져온다.
				for (const auto* row : item->second)
				{
					hits.push_back(New_CasterHit(*row));
				}

				Json::OBJECT stage{
					{"stageIndex", Json::Number(item->first.second)},
					{"hits", Json::Array(std::move(hits))}};

				rebuilt.push_back(Json::Object(std::move(stage), {"stageIndex", "hits"}));
				item = pending.erase(item);
			}

			fields.insert_or_assign("stages", Json::Array(std::move(rebuilt)));
		}
		else
		{
			auto hits = Rebuild_Hits(skill, rows, pending, skillId, 0u);

			if (hits.empty() && !Carries_Projectiles(skill))
			{
				throw runtime_error("A combat skill keeps at least one hit or projectile");
			}

			for (const auto& [owner, created] : pending)
			{
				if (owner.first == skillId)
				{
					throw runtime_error(
						"Skill " + std::to_string(skillId) + " stores one combat stage; stage " +
						std::to_string(owner.second) + " has no HitShapes owner yet");
				}
			}

			fields.insert_or_assign("hits", Json::Array(std::move(hits)));
		}

		skills.push_back(Json::Object(std::move(fields), skill.Get_ObjectInsertionOrder()));
	}

	// Skills the document does not carry yet. A combo skill owns stages; any
	// other skill owns the single flat hits array the publisher expects.
	while (!pending.empty())
	{
		const auto skillId = pending.begin()->first.first;
		const auto staged = comboStages.find(skillId);

		// 판단 2. comboStages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 호출자에게 예외로 전달한다.
		if (staged == comboStages.end())
		{
			throw runtime_error("Unknown combat skill ID");
		}

		Json::OBJECT fields{{"skillId", Json::Number(skillId)}};
		Json::ARRAY stages, flat;

		// 판단 3. pending에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 item에 이어 받는다.
		for (auto item = pending.begin(); item != pending.end();)
		{
			// 판단 3-1. item->first.first와 skillId가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
			if (item->first.first != skillId)
			{
				++item;
				continue;
			}

			Json::ARRAY hits;

			// 판단 3-2. hits에 넣을 값은 item->second의 각 항목에서 가져온다.
			for (const auto* row : item->second)
			{
				hits.push_back(New_CasterHit(*row));
			}

			if (staged->second != 0u)
			{
				Json::OBJECT stage{
					{"stageIndex", Json::Number(item->first.second)},
					{"hits", Json::Array(std::move(hits))}};

				stages.push_back(Json::Object(std::move(stage), {"stageIndex", "hits"}));
			}
			else if (item->first.second != 0u)
			{
				throw runtime_error("Unknown combat stage");
			}
			else
			{
				flat = std::move(hits);
			}

			item = pending.erase(item);
		}

		if (staged->second != 0u)
		{
			fields.emplace("stages", Json::Array(std::move(stages)));
		}
		else
		{
			fields.emplace("hits", Json::Array(std::move(flat)));
		}

		skills.push_back(Json::Object(std::move(fields), {"skillId", staged->second != 0u ? "stages" : "hits"}));
	}

	auto rootFields = root.Get_Object();
	rootFields.insert_or_assign("skills", Json::Array(std::move(skills)));

	return Json::Object(std::move(rootFields), root.Get_ObjectInsertionOrder());
}
// 호출 위치 · CCharacterActionCombatDocument::Save_Atomic
// JSON 객체·배열·문자열·수치 등의 값을 재귀적으로 직렬화해 output에 기록한다. indent는 중첩 필드에 적용할 들여쓰기 기준이다.
static void Serialize(const Json& value, ostringstream& output, int indent = 0)
{
	// 판단 1. value의 JSON 태그를 검사한 뒤 Get_Object로 값을 읽는다.
	if (value.Is_Object())
	{
		output << "{";
		bool first = true;

		// 판단 1-1. value.Get_Object()의 각 [name, item]를 순서대로 출력에 기록한다. 이 순서가 직렬화된 목록의 항목 순서가 된다.
		for (const auto& [name, item] : value.Get_Object())
		{
			output << (first ? "\n" : ",\n") << string(indent + 2, ' ') << '"' << CDataJson::Escape(name) << "\": ";
			Serialize(item, output, indent + 2);
			first = false;
		}

		if (!first)
		{
			output << '\n' << string(indent, ' ');
		}

		output << "}";
	}
	// 판단 1-2. value의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
	else if (value.Is_Array())
	{
		output << "[";
		bool first = true;

		// 판단 1-2-1. value.Get_Array()의 각 item를 순서대로 출력에 기록한다. 이 순서가 직렬화된 목록의 항목 순서가 된다.
		for (const auto& item : value.Get_Array())
		{
			output << (first ? "\n" : ",\n") << string(indent + 2, ' ');
			Serialize(item, output, indent + 2);
			first = false;
		}

		if (!first)
		{
			output << '\n' << string(indent, ' ');
		}

		output << "]";
	}
	// 판단 1-2-2. value의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
	else if (value.Is_String())
	{
		output << '"' << CDataJson::Escape(value.Get_String()) << '"';
	}
	// 판단 1-2-2-1. value의 JSON 태그를 검사한 뒤 Get_Number로 값을 읽는다.
	else if (value.Is_Number())
	{
		output << std::setprecision(17) << value.Get_Number();
	}
	// 판단 1-2-2-1-1. value의 JSON 태그를 검사한 뒤 Get_Boolean로 값을 읽는다.
	else if (value.Is_Boolean())
	{
		output << (value.Get_Boolean() ? "true" : "false");
	}
	else
	{
		output << "null";
	}
}

NS_BEGIN(Client)
// bytes를 JSON 값 root으로 해석한다. 해석 오류는 status에 전달한다.
bool CCharacterActionCombatDocument::Reload(string_view asset, string& status)
{
	try
	{
		if (!Stable(string(asset)))
		{
			throw runtime_error("Invalid animation asset ID");
		}

		const auto path = CProjectDataRoot::Resolve(
			std::filesystem::path("Animation/HitShapes") / (string(asset) + ".hitshapes.json"));
		string bytes;
		Json root;

		// 판단 1. Text도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 호출자에게 예외를 전달한다.
		if (!Read(path, bytes) || !CDataJson::Parse(bytes, root, status))
		{
			throw runtime_error("Cannot read combat document: " + status);
		}

		if (Text(root, "animationAssetId") != asset)
		{
			throw runtime_error("Combat asset owner mismatch");
		}

		auto rows = Decode(root);

		m_Path = path;
		m_Baseline = std::move(bytes);
		m_Rows = std::move(rows);
		status = "Character Collider / Logic / Result loaded";
		return true;
	}
	catch (const exception& error)
	{
		status = error.what();
		return false;
	}
}

// 직접 호출 · CCharacterActionWorkbench::Add_Collider(CharacterActionWorkbench.cpp)
// row.strColliderId 값을 인자 createdColliderId에 기록한다.
bool CCharacterActionCombatDocument::Insert_CasterHit(
	const uint32_t skillId, const uint32_t stageIndex, const Row& prototype, string& createdColliderId, string& error)
{
	try
	{
		// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 호출자에게 예외를 전달한다.
		if (m_Path.empty())
		{
			throw runtime_error("Load a Character combat document before adding a collider");
		}

		if (skillId == 0u || stageIndex > 15u)
		{
			throw runtime_error("Invalid combat skill or stage for a new collider");
		}

		// The prototype supplies shape and schedule only; the caster owner and a
		// fresh unused identity belong to this owner.
		Row row = prototype;
		row.iSkillId = skillId;
		row.iStageIndex = stageIndex;
		row.iProjectileIndex = UINT32_MAX;
		row.iProjectileStartMs = 0u;
		row.bContact = false;

		if (row.strResultKind != "STAGGER" && row.strResultKind != "COUNTER")
		{
			row.strResultKind = "DAMAGE";
		}

		if (row.iRepeatCount == 0u)
		{
			row.iRepeatCount = 1u;
		}

		const char* const kind = row.strResultKind == "STAGGER"   ? "stagger"
								 : row.strResultKind == "COUNTER" ? "counter"
																  : "damage";
		unordered_set<string> used;

		for (const auto& existing : m_Rows)
		{
			used.insert(existing.strColliderId);
			used.insert(existing.strLogicId);
			used.insert(existing.strResultId);
		}

		const string prefix = "skill" + std::to_string(skillId) + ".stage" + std::to_string(stageIndex) + ".caster.hit";
		row.strColliderId.clear();
		row.strLogicId.clear();
		row.strResultId.clear();

		for (uint32_t ordinal = 1u; ordinal <= 192u; ++ordinal)
		{
			const string base = prefix + std::to_string(ordinal) + "." + kind + ".";

			if (used.contains(base + "collider") || used.contains(base + "logic") || used.contains(base + "result"))
			{
				continue;
			}

			row.strColliderId = base + "collider";
			row.strLogicId = base + "logic";
			row.strResultId = base + "result";
			break;
		}

		if (row.strColliderId.empty())
		{
			throw runtime_error("No free caster hit ordinal remains for this skill stage");
		}

		Validate(row);
		m_Rows.push_back(row);
		createdColliderId = row.strColliderId;
		error = "Added " + row.strColliderId + "; Save Combat writes it to the HitShapes owner.";
		return true;
	}
	catch (const exception& failure)
	{
		error = failure.what();
		return false;
	}
}

// found 값이 m_Rows.end()와 같은 경우 false를 반환한다. m_Rows에서 found에 해당하는 항목을 제거한다.
bool CCharacterActionCombatDocument::Remove_CasterHit(const string& colliderId, string& error)
{
	const auto found = std::find_if(
		m_Rows.begin(),
		m_Rows.end(),
		[&](const Row& row)
		{
			return row.strColliderId == colliderId;
		});

	// 판단 1. m_Rows의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == m_Rows.end())
	{
		error = "Unknown collider ID: " + colliderId;
		return false;
	}

	if (found->iProjectileIndex != UINT32_MAX)
	{
		error = "Projectile hits are owned by the projectile intake, not this editor: " + colliderId;
		return false;
	}

	// Publish-GameplayBalance refuses a skill or stage that ends with neither
	// hits nor projectiles, so the last caster hit of a stage stays.
	size_t casterHits = 0u, projectiles = 0u;

	for (const auto& row : m_Rows)
	{
		// 판단 2. 이번 순회가 찾는 스킬 ID는 found다. row.iSkillId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (row.iSkillId != found->iSkillId || row.iStageIndex != found->iStageIndex)
		{
			continue;
		}

		if (row.iProjectileIndex == UINT32_MAX)
		{
			++casterHits;
		}
		else
		{
			++projectiles;
		}
	}

	if (casterHits <= 1u && projectiles == 0u)
	{
		error = "This is the last hit of the stage; the publisher rejects a stage with neither hits nor projectiles.";
		return false;
	}

	m_Rows.erase(found);
	error = "Removed " + colliderId + "; Save Combat rewrites the HitShapes owner.";

	return true;
}

// 직접 호출 · CCharacterActionWorkbench::Save_Combat(CharacterActionWorkbench.cpp)
// 변경 내용을 temporary 임시 파일에 쓴 뒤 m_Path 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
bool CCharacterActionCombatDocument::Save_Atomic(const vector<Row>& rows, string& status)
{
	std::filesystem::path temporary;

	try
	{
		string bytes;

		if (m_Path.empty() || !Read(m_Path, bytes) || bytes != m_Baseline)
		{
			throw runtime_error("Combat file changed outside this draft; preserve the draft and reload explicitly");
		}

		unordered_map<string, const Row*> changes;

		for (const auto& row : rows)
		{
			Validate(row);

			// 판단 1. changes의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 같은 키를 다시 넣으려 하면 예외를 전달한다.
			if (!changes.emplace(row.strColliderId, &row).second)
			{
				throw runtime_error("Duplicate collider ID");
			}
		}

		// Rows are added and retired only through Insert_CasterHit /
		// Remove_CasterHit, so the identity rule compares IDs, not counts: every
		// row this owner still holds must come back with the same identity.
		for (const auto& baseline : m_Rows)
		{
			const auto staged = changes.find(baseline.strColliderId);

			// 판단 2. changes의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 호출자에게 예외로 전달한다.
			if (staged == changes.end())
			{
				throw runtime_error("Combat rows must retain their imported identities: " + baseline.strColliderId);
			}

			Row identity = *staged->second;
			identity.iTimeMs = baseline.iTimeMs;
			identity.iRepeatCount = baseline.iRepeatCount;
			identity.iRepeatMs = baseline.iRepeatMs;
			identity.iAreaType = baseline.iAreaType;
			identity.iMaxTargets = baseline.iMaxTargets;
			identity.iPushMs = baseline.iPushMs;
			identity.fRange = baseline.fRange;
			identity.fAngleDegrees = baseline.fAngleDegrees;
			identity.fWidth = baseline.fWidth;
			identity.fHeight = baseline.fHeight;
			identity.fOffset = baseline.fOffset;
			identity.fInner = baseline.fInner;
			identity.fPushRange = baseline.fPushRange;

			if (identity != baseline)
			{
				throw runtime_error("Collider / Logic / Result owner cannot be reassigned");
			}
		}

		if (changes.size() != m_Rows.size())
		{
			throw runtime_error("Unknown collider in the combat draft; create it with Add Collider first");
		}

		Json root;

		if (!CDataJson::Parse(bytes, root, status))
		{
			throw runtime_error(status);
		}

		// The existing balance owner supplies action/stage duration and combo cutoffs.
		string skillBytes;
		Json skills;

		// 판단 3. Array도 skills를 사용하므로 먼저 Parse의 결과를 확인한다. 호출자에게 예외를 전달한다.
		if (!Read(CProjectDataRoot::Resolve("Balance/PlayerSkills.json"), skillBytes) ||
			!CDataJson::Parse(skillBytes, skills, status))
		{
			throw runtime_error("Cannot validate combat schedules against PlayerSkills");
		}

		unordered_map<uint32_t, size_t> comboStages;

		for (const auto& skill : Array(skills, "skills"))
		{
			const auto* stages = skill.Find("comboStages");
			comboStages.emplace(
				Integer(skill, "skillId"),
				stages && stages->Is_Array() ? stages->Get_Array().size() : size_t{0u});
		}

		unordered_set<string> carried;

		Collect_ColliderIds(root, carried);

		auto candidate = ReplaceRows(Restructure(root, changes, carried, comboStages), changes);
		auto admitted = Decode(candidate);

		for (const auto& row : admitted)
		{
			const Json* owner = nullptr;

			for (const auto& skill : Array(skills, "skills"))
			{
				if (Integer(skill, "skillId") == row.iSkillId)
				{
					owner = &skill;
					break;
				}
			}

			// 판단 4. owner의 멤버 Find에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (!owner)
			{
				throw runtime_error("Unknown combat skill ID");
			}

			const auto& stages = Array(*owner, "comboStages");
			const Json* timing = owner;

			if (!stages.empty())
			{
				// 판단 5. row.iStageIndex를 stages의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
				if (row.iStageIndex >= stages.size())
				{
					throw runtime_error("Unknown combat stage");
				}

				timing = &stages[row.iStageIndex];
			}
			else if (row.iStageIndex != 0u)
			{
				throw runtime_error("Unknown combat stage");
			}

			if (!carried.contains(row.strColliderId))
			{
				// The publisher refuses HitShapes on a skill with no Server damage profile.
				const auto* damage = owner->Find("serverDamageProfileId");

				if (!damage || !damage->Is_String() || damage->Get_String().empty())
				{
					throw runtime_error(
						"A new collider needs a Server damage profile on its skill: " + row.strColliderId);
				}
			}

			const auto limit = Integer(*timing, "actionDurationMs");
			const auto finalTime =
				static_cast<uint64_t>(row.iTimeMs) + static_cast<uint64_t>(row.iRepeatCount - 1u) * row.iRepeatMs;

			if (row.iProjectileIndex == UINT32_MAX &&
				(finalTime > limit ||
				 (Text(*owner, "skillKind") == "COMBO" && finalTime > Integer(*timing, "comboAdvanceMs"))))
			{
				throw runtime_error("Collider exceeds its Server action/stage duration: " + row.strColliderId);
			}
		}

		ostringstream encoded;

		Serialize(candidate, encoded);
		encoded << '\n';

		const auto output = encoded.str();
		temporary = m_Path;
		temporary += L".action-combat." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
		HANDLE file =
			CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);

		if (file == INVALID_HANDLE_VALUE)
		{
			throw runtime_error("Cannot create combat save temporary");
		}

		DWORD written = 0u;
		const bool writtenOk = WriteFile(file, output.data(), static_cast<DWORD>(output.size()), &written, nullptr) &&
							   written == output.size() && FlushFileBuffers(file);

		CloseHandle(file);

		if (!writtenOk)
		{
			throw runtime_error("Cannot flush combat save temporary");
		}

		string reopened;
		Json verified;

		if (!Read(temporary, reopened) || reopened != output || !CDataJson::Parse(reopened, verified, status))
		{
			throw runtime_error("Combat save verification failed");
		}

		(void)Decode(verified);

		if (!Read(m_Path, bytes) || bytes != m_Baseline)
		{
			throw runtime_error("Combat baseline changed during Save");
		}

		if (!MoveFileExW(temporary.c_str(), m_Path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			throw runtime_error("Cannot atomically replace combat document");
		}

		m_Baseline = output;
		m_Rows = std::move(admitted);
		status = "Collider / Logic / Result saved; publish Gameplay and restart Server to apply combat";
		return true;
	}
	catch (const exception& error)
	{
		if (!temporary.empty())
		{
			error_code ignored;
			std::filesystem::remove(temporary, ignored);
		}

		status = error.what();
		return false;
	}
}
NS_END
