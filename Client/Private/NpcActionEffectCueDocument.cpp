#include "NpcActionEffectCueDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "Loading_EffectCatalog.h"
#include "ProjectDataRoot.h"
#include <cctype>

// 호출 위치 · EstherSummon.cpp의 CEstherSummon::Arm_ActionEffectCues
// strClip에 보관한 항목을 비운다.

void Client::NPC_ACTION_EFFECT_PLAYBACK_STATE::Reset()
{
	strClip.clear();
	fElapsedSeconds = 0.f;
	iNextCue = 0u;
	bActive = false;
}

static unordered_map<string, vector<NPC_ACTION_EFFECT_CUE>> g_Cues;
/* A document that failed stays failed with its reason. Without this a
	   rejected parse would be cached as an empty success on the next call. */
static unordered_map<string, string> g_Failures;
static const vector<NPC_ACTION_EFFECT_CUE> g_Empty;

// 호출 위치 · CNpcActionEffectCueDocument::Load
// value가 비어 있는 경우 또는 value.size() 값이 128u 초과인 경우 false를 반환한다. value에 empty를 전달한다.
static bool_t IsStableId(const string& value)
{
	if (value.empty() || value.size() > 128u)
	{
		return false;
	}

	for (const unsigned char character : value)
	{
		// 판단 1. 문서와 런타임이 같은 키를 다시 읽어야 한다. 길이와 함께 허용 문자 범위를 검사해 구분자 등이 저장 ID에 섞이지 않게 한다.
		if (!std::isalnum(character) && '_' != character && '-' != character && '.' != character)
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CNpcActionEffectCueDocument::Load
// JSON 항목에서 문자열 값을 읽어 output에 기록한다.
static bool_t ReadString(const DATA_JSON_VALUE& object, const char_t* key, string& output)
{
	const DATA_JSON_VALUE* value = object.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_String())
	{
		return false;
	}

	output = value->Get_String();

	return true;
}

// 호출 위치 · CNpcActionEffectCueDocument::Load
// value가 null인 경우 또는 value가 JSON 숫자가 아닌 경우 false를 반환한다. key로 지정한 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 output에 기록한다.
static bool_t Read_UInt(const DATA_JSON_VALUE& object, const char_t* key, const uint32_t maximum, uint32_t& output)
{
	const DATA_JSON_VALUE* value = object.Find(key);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number())
	{
		return false;
	}

	const f64_t raw = value->Get_Number();

	// 판단 2. raw가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(raw) || raw < 0.0 || raw > static_cast<f64_t>(maximum))
	{
		return false;
	}

	/* Milliseconds are whole. Truncating instead would silently move a
		   source time such as 2299.9999523 to 2299, so round to the nearest
		   millisecond and refuse a value that is not one. */
	const f64_t rounded = static_cast<f64_t>(std::llround(raw));

	if (std::abs(rounded - raw) > 0.001 || rounded < 0.0 || rounded > static_cast<f64_t>(maximum))
	{
		return false;
	}

	output = static_cast<uint32_t>(rounded);

	return true;
}

NS_BEGIN(Client)
// 대표 호출 위치 · EstherSummon.cpp의 CEstherSummon::Arm_ActionEffectCues
// path 경로를 바이너리 스트림 input으로 열어 읽는다. root에서 "formatVersion"에 대응하는 항목을 찾는다.
bool_t CNpcActionEffectCueDocument::Load(const string& strArchetypeId, string& strOutStatus)
{
	if (g_Cues.contains(strArchetypeId))
	{
		return true;
	}

	if (const auto failed = g_Failures.find(strArchetypeId); g_Failures.end() != failed)
	{
		strOutStatus = failed->second;
		return false;
	}

	if (!IsStableId(strArchetypeId))
	{
		strOutStatus = "archetype id is not a stable id";
		return false;
	}

	/* Nothing is cached before the document parses. A malformed document
	   commits its reason to g_Failures instead of an empty cue list, so the
	   next call repeats the same failure rather than reporting success. */
	const auto reject = [&strArchetypeId, &strOutStatus](string reason)
	{
		strOutStatus = std::move(reason);
		g_Failures[strArchetypeId] = strOutStatus;
		return false;
	};
	const std::filesystem::path path = CProjectDataRoot::Resolve(
		std::filesystem::path("Effects/NpcActionCues") / (strArchetypeId + ".npcactioncues.json"));
	error_code error;

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!std::filesystem::is_regular_file(path, error))
	{
		/* An archetype with no document is normal: it keeps the existing
		   binding path. */
		g_Cues.emplace(strArchetypeId, vector<NPC_ACTION_EFFECT_CUE>{});
		return true;
	}

	ifstream input(path, std::ios::binary);
	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	DATA_JSON_VALUE root;
	string status;

	if (!CDataJson::Parse(text, root, status) || !root.Is_Object())
	{
		return reject("npc action cue document is not valid JSON: " + status);
	}

	string schema, archetype;
	const DATA_JSON_VALUE* version = root.Find("formatVersion");
	const DATA_JSON_VALUE* rows = root.Find("cues");

	/* Version 2 adds the source sound notify. Version 1 documents keep their
	   exact meaning; any other version is refused rather than guessed. */
	const bool_t bVersionSupported =
		nullptr != version && version->Is_Number() && (1.0 == version->Get_Number() || 2.0 == version->Get_Number());

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 rows의 JSON 형식을 먼저 확인한다.
	if (!ReadString(root, "schema", schema) || schema != "lostark.npc-action-effect-cues" || !bVersionSupported ||
		!ReadString(root, "archetypeId", archetype) || archetype != strArchetypeId || nullptr == rows ||
		!rows->Is_Array())
	{
		return reject("npc action cue header is invalid");
	}

	const bool_t bSoundSupported = 2.0 == version->Get_Number();

	vector<NPC_ACTION_EFFECT_CUE> staged;
	vector<string> seenCueIds;

	// 판단 3. seenCueIds에 넣을 값은 rows->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& row : rows->Get_Array())
	{
		NPC_ACTION_EFFECT_CUE cue;

		// 판단 3-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!row.Is_Object() || !ReadString(row, "cueId", cue.strCueId) || !IsStableId(cue.strCueId) ||
			!ReadString(row, "effectAssetId", cue.strEffectAssetId) ||
			(!cue.strEffectAssetId.empty() && !IsStableId(cue.strEffectAssetId)) ||
			!ReadString(row, "clip", cue.strClip) || cue.strClip.empty() ||
			!Read_UInt(row, "startMs", 600000u, cue.iStartMs) ||
			!Read_UInt(row, "durationMs", 600000u, cue.iDurationMs) || !ReadString(row, "bone", cue.strBone))
		{
			return reject("npc action cue row is invalid");
		}

		/* A repeated cue id would make the spawned placement id ambiguous,
		   which the live-cue bookkeeping relies on being unique. */
		if (seenCueIds.end() != std::find(seenCueIds.begin(), seenCueIds.end(), cue.strCueId))
		{
			return reject("npc action cue id is repeated: " + cue.strCueId);
		}

		seenCueIds.push_back(cue.strCueId);

		if (const DATA_JSON_VALUE* follow = row.Find("followBone"))
		{
			// 판단 3-2. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 follow의 JSON 형식을 먼저 확인한다.
			if (!follow->Is_Boolean())
			{
				return reject("npc action cue followBone is invalid");
			}

			cue.bFollowBone = follow->Get_Boolean();
		}

		if (const DATA_JSON_VALUE* sound = row.Find("sound"))
		{
			/* The sound block is the version 2 addition. A version 1 document
			   carrying one is a generation mismatch, not a field to ignore. */
			if (!bSoundSupported)
			{
				return reject("npc action cue sound needs formatVersion 2");
			}

			if (!sound->Is_Object() || !ReadString(*sound, "soundClass", cue.strSoundClass) ||
				cue.strSoundClass.empty() || !ReadString(*sound, "event", cue.strSoundEvent) ||
				cue.strSoundEvent.empty())
			{
				return reject("npc action cue sound is invalid");
			}

			const DATA_JSON_VALUE* alternate = sound->Find("alternateEvent");
			const DATA_JSON_VALUE* suffix = sound->Find("alternateModelTagSuffix");

			/* The original condition needs both halves: which event and what
			   selects it. One without the other cannot be evaluated. */
			if ((nullptr == alternate) != (nullptr == suffix))
			{
				return reject("npc action cue sound alternate is incomplete");
			}

			if (nullptr != alternate &&
				(!ReadString(*sound, "alternateEvent", cue.strSoundEventAlternate) ||
				 cue.strSoundEventAlternate.empty() ||
				 !ReadString(*sound, "alternateModelTagSuffix", cue.strSoundAlternateModelTagSuffix) ||
				 cue.strSoundAlternateModelTagSuffix.empty()))
			{
				return reject("npc action cue sound alternate is invalid");
			}
		}

		/* A row with neither a visual nor a sound carries nothing. An empty
		   asset is only meaningful for the sound-only notifies that the source
		   schedules where no particle exists. */
		if (cue.strEffectAssetId.empty() && cue.strSoundEvent.empty())
		{
			return reject("npc action cue row has no effect and no sound");
		}

		/* A cue whose document is absent from the catalog is dropped rather
		   than failing the archetype: a partially restored library still
		   plays what it has. A sound-only row has no catalog entry to match. */
		if (!cue.strEffectAssetId.empty() && !CEffectCatalog::Contains(cue.strEffectAssetId))
		{
			continue;
		}

		staged.push_back(std::move(cue));
	}

	std::stable_sort(
		staged.begin(),
		staged.end(),
		[](const NPC_ACTION_EFFECT_CUE& left, const NPC_ACTION_EFFECT_CUE& right)
		{
			return left.iStartMs < right.iStartMs;
		});
	g_Cues[strArchetypeId] = std::move(staged);

	return true;
}

// 호출 위치 · CNpcActionEffectCueDocument::Has_Clip
// strArchetypeId를 키로 g_Cues에서 대응 항목을 찾는다.
const vector<NPC_ACTION_EFFECT_CUE>& CNpcActionEffectCueDocument::Get_Cues(const string& strArchetypeId)
{
	const auto iterator = g_Cues.find(strArchetypeId);

	return g_Cues.end() == iterator ? g_Empty : iterator->second;
}

// 호출 위치 · EstherSummon.cpp의 CEstherSummon::Arm_ActionEffectCues
// 입력 strArchetypeId를 Get_Cues에 전달한다.
bool_t CNpcActionEffectCueDocument::Has_Clip(const string& strArchetypeId, const string& strClip)
{
	// 판단 1. Get_Cues(strArchetypeId)의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const NPC_ACTION_EFFECT_CUE& cue : Get_Cues(strArchetypeId))
	{
		if (cue.strClip == strClip)
		{
			return true;
		}
	}

	return false;
}
NS_END
