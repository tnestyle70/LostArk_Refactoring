#pragma once

#include "Client_StdDefines.h"

// reader와 문서 검증기가 동일하게 해석해야 하는 버전·상한·행 검증 규칙이다.
#include "KoukuSaydonCompositionDocument.h"
#include "DataJson.h"

NS_BEGIN(Client::KoukuCompositionValidation)
// 파일 형식과 편집 상한을 고정한다. ms 구간은 제품 단계로 확장할 때 30 Hz 경계도 별도로 검사한다.

inline constexpr uint32_t FORMAT_VERSION = 3u;
inline constexpr uint32_t FIXED_TICK_HZ = 30u;
inline constexpr string_view COMPOSITION_ID = "boss.composition.koukusaydon.gate1";
inline constexpr string_view SEQUENCE_COMPOSITION_ID = "boss.composition.koukusaydon.sequencer";
inline constexpr string_view ENCOUNTER_ID = "ENCOUNTER_KOUKUSAYDON_G1";
inline constexpr string_view BOSS_ARCHETYPE_ID = "BOSS_KOUKUSAYDON_G1_KOUKU";
inline constexpr string_view BOSS_PLACEMENT_ID = "boss.koukusaydon.g1.kouku";
inline constexpr string_view AREA_ID = "LV_LUT_MIDNIGHTC_ED";
inline constexpr string_view GENERATED_PATTERN_PREFIX = "KOUKUSAYDON_G1_PATTERN_";
inline constexpr string_view GENERATED_STAGE_PREFIX = "STAGE_";
inline constexpr string_view GENERATED_LOGIC_PREFIX = "koukusaydon.g1.logic.";
inline constexpr size_t MAX_LOGICS = 4096u;
inline constexpr size_t MAX_LOGIC_OCCURRENCES_PER_PATTERN = 1024u;
inline constexpr string_view GENERATED_SUMMON_PREFIX = "koukusaydon.g1.summon.";
inline constexpr size_t MAX_SUMMONS = 4096u;
inline constexpr size_t MAX_SUMMON_OCCURRENCES_PER_PATTERN = 1024u;
inline constexpr size_t MAX_SUMMON_PATTERN_SPAWNS = 16u;
inline constexpr string_view GENERATED_WORLD_PREFIX = "koukusaydon.g1.world.";
inline constexpr size_t MAX_WORLDS = 4096u;
inline constexpr size_t MAX_WORLD_OCCURRENCES_PER_PATTERN = 128u;
inline constexpr string_view GENERATED_SCENE_PROFILE_PREFIX = "koukusaydon.g1.sceneprofile.";
inline constexpr size_t MAX_SCENE_PROFILES = 4096u;
inline constexpr size_t MAX_SCENE_PROFILE_OCCURRENCES_PER_PATTERN = 16u;
inline constexpr uint32_t MAX_MADNESS_MAXIMUM = 1000000u;
inline constexpr double MIN_WORLD_PLAYBACK_SPEED = 0.05;
inline constexpr double MAX_WORLD_PLAYBACK_SPEED = 16.0;
inline constexpr uint32_t MAX_REVISION = (std::numeric_limits<uint32_t>::max)() - 1u;
inline constexpr uint32_t MAX_NEXT_ORDINAL = 1000000u;
inline constexpr uint32_t MAX_TIME_MS = 600000u;
inline constexpr size_t MAX_PATTERNS = 4096u;
inline constexpr size_t MAX_PATTERN_OCCURRENCES = 128u;
inline constexpr size_t MAX_STAGES_PER_PATTERN = 1024u;
inline constexpr size_t MAX_PRODUCT_STAGES_PER_PATTERN = 64u;
inline constexpr size_t MAX_OCCURRENCES_PER_STAGE = 4096u;
inline constexpr size_t MAX_DOCUMENT_OCCURRENCES = 65536u;
inline constexpr std::uintmax_t MAX_COMPOSITION_BYTES = 16u * 1024u * 1024u;
inline constexpr std::uintmax_t MAX_REFERENCE_BYTES = 16u * 1024u * 1024u;

// 대표 호출 위치 · KoukuCompositionParser.cpp의 CKoukuCompositionParser::Parse_Pattern
const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& object, const char_t* const pName, const DATA_JSON_TYPE eType);
// 대표 호출 위치 · KoukuCompositionParser.cpp의 CKoukuCompositionParser::Parse_WorldBoxes
bool_t Has_ExactProperties(const DATA_JSON_VALUE& object, const std::initializer_list<string_view> names);
// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape (value에 logic.strLogicId 전달)
bool_t Is_StableId(const string_view value);
// 호출 위치 · KoukuCompositionParser.cpp의 CKoukuCompositionParser::Parse_StageAnimationBoxes
bool_t Try_ParsePlayRate(const DATA_JSON_VALUE& value, f32_t& outValue);
// 대표 호출 위치 · KoukuCompositionParser.cpp의 CKoukuCompositionParser::Parse_LogicBoxes
bool_t Try_ParseTextList(const DATA_JSON_VALUE* const value, const size_t maximum, vector<string>& outList);
// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 Sample_KoukuSaydonBossMotion
bool Valid_BossMotionKeys(const KOUKU_SAYDON_BOSS_MOTION& motion);
// 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape
bool_t Validate_Folder(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_FOLDER& folder,
	string& status);
// 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape
bool_t Validate_PatternFolder(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	string& status);
// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape
bool_t Validate_SummonPolicy(const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION& summon, string& status);
// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape
bool_t Validate_PatternChildren(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	string& status);
// 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape
bool_t Validate_Bundle(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_BUNDLE& bundle,
	string& status);
// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 CKoukuSaydonCompositionDocument::Validate
bool_t Validate_Shape(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	string& outStatus,
	const bool_t validatePatternLinks = true,
	const bool_t expandedIds = false);
// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Same_CompositionValue
string Preserve_Json(const DATA_JSON_VALUE& value);
NS_END
