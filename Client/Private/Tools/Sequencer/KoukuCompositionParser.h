#pragma once

#include "Client_StdDefines.h"

// 쿠크 저작 문서의 JSON 순서에 맞춰 정의·배치·패턴 계층을 읽고 같은 형식으로 쓴다.
#include "DataJson.h"
#include "KoukuPatternData.h"

NS_BEGIN(Client)

struct KOUKU_SAYDON_COMPOSITION_DOCUMENT;
struct KOUKU_SAYDON_COMPOSITION_BUNDLE;

class CKoukuCompositionParser final
{
public:
	// 크기·종류·참조 검증이 끝난 임시 문서만 호출자에게 넘긴다.
	// 호출 위치 · KoukuSaydonCompositionDocument.cpp의 CKoukuSaydonCompositionDocument::Parse_Text
	static bool Parse_Document(string_view text, KOUKU_SAYDON_COMPOSITION_DOCUMENT& outDocument, string& outStatus);
	// 오류 행의 원문, 배열 순서와 기본값 생략 규칙을 보존한다.
	// 호출 위치 · KoukuSaydonCompositionDocument.cpp의 CKoukuSaydonCompositionDocument::Serialize
	static string Write_Document(const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);

private:
	// 실패한 카탈로그의 부분 결과는 Parse_Document의 지역 staged와 함께 폐기한다.
	static bool Parse_LogicResources(
		const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus);
	static bool Parse_SummonResources(
		const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus);
	static bool Parse_WorldResources(
		const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus);
	static bool Parse_SceneProfileResources(
		const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus);
	static bool Parse_PresentationResources(
		const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus);
	static bool Parse_MadnessPolicy(
		const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus);

	// Parse_Patterns가 소유한다. 헤더 사본은 배열 순회 동안 유지되며, 수락한 행만 ID 집합에 등록한다.
	struct PATTERN_READ_STATE final
	{
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& validationHeader;
		bool legacyFormat;
		bool legacyHierarchy;
		size_t parsedOccurrences = 0u;
		unordered_set<string> parsedPatternIds;
		unordered_set<string> parsedActionIds;
		unordered_set<string> parsedOccurrenceIds;
	};

	// 한 행의 필수 값과 종류별 배치를 원래 순서로 읽는다. Parse_Patterns가 실패 행의 원문을 보관한다.
	static bool_t Parse_Pattern(
		const DATA_JSON_VALUE& patternValue,
		PATTERN_READ_STATE& state,
		KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern,
		string& outStatus);
	// 구형 입력은 배치의 actorㆍ관문을 추론하고 현행 입력은 명시된 관문ㆍ보스 참조를 읽는다.
	static bool_t Parse_PatternActorAndGate(
		const DATA_JSON_VALUE& patternValue,
		bool legacyFormat,
		bool legacyHierarchy,
		KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern,
		string& outStatus);
	// 패턴이 속한 폴더와 자식 패턴의 배치ㆍ반복 시간창을 읽는다.
	static bool_t Parse_PatternChildren(
		const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus);
	// 타임라인의 선택 그룹과 stable occurrence ID 목록을 저장 순서대로 읽는다.
	static bool_t Parse_PatternSelectionGroups(
		const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus);
	// 현재 행의 구조와 이미 읽은 ID 중복을 확인한다. 전체 문서의 순방향 참조는 뒤에서 검사한다.
	static bool_t Validate_Pattern(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, const PATTERN_READ_STATE& state, string& outStatus);

	static bool Parse_Patterns(
		const DATA_JSON_VALUE::ARRAY& patterns,
		bool legacyFormat,
		bool legacyHierarchy,
		KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged,
		string& outStatus);
	template <class T>
	static void Preserve_HierarchyEntry(
		const DATA_JSON_VALUE& source,
		T& item,
		const char* key,
		const vector<T>& previous,
		string T::* field,
		const string& outStatus);
	static bool Parse_Bundle(
		const DATA_JSON_VALUE& value,
		KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged,
		KOUKU_SAYDON_COMPOSITION_BUNDLE& bundle,
		string& outStatus);
	static bool Parse_Hierarchy(
		const DATA_JSON_VALUE& root,
		const DATA_JSON_VALUE::ARRAY& patterns,
		bool legacyHierarchy,
		KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged,
		string& outStatus);
	static bool Parse_PatternFlows(
		const DATA_JSON_VALUE& root, KOUKU_SAYDON_COMPOSITION_DOCUMENT& staged, string& outStatus);

	// 같은 스트림에 문서 순서대로 쓴다. precision은 문서 시작에서 한 번 정한다.
	static void Write_Header(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);
	static void Write_LogicResources(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);
	static void Write_SummonResources(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);
	static void Write_WorldResources(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);
	static void Write_SceneProfileResources(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);
	static void Write_PresentationResources(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);
	static void Write_Patterns(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);
	static void Write_Folders(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);
	static void Write_Bundles(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);
	static void Write_PatternFlows(ostringstream& output, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);

	// 각 배치 reader는 선택된 Pattern의 지역 사본만 수정한다. 개별 행 실패는 상위 문서가 격리한다.
	static bool_t Read_PresentationText(
		const DATA_JSON_VALUE& object, const char* key, string& value, const bool_t required = false);
	static bool_t Read_PresentationTime(const DATA_JSON_VALUE& object, const char* key, uint32_t& value);
	static bool_t Read_PresentationIndex(
		const DATA_JSON_VALUE& object, const char* key, uint32_t& value, const uint32_t maximum);
	static bool_t Read_PresentationNumber(
		const DATA_JSON_VALUE& object, const char* key, double& value, const double minimum, const double maximum);
	static bool_t Read_PresentationVector(
		const DATA_JSON_VALUE& object,
		const char* key,
		array<double, 3u>& value,
		const double minimum,
		const double maximum);
	static bool_t Parse_PresentationResource(
		const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& row);
	static bool_t Read_OptionalPresentationFlag(const DATA_JSON_VALUE& value, const char* key, bool_t& flag);
	static bool_t Read_EffectSourceTimeKeys(
		const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row);
	static bool_t Read_PresentationLinks(
		const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row);
	static bool_t Read_PresentationTiming(
		const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row);
	static bool_t Read_PresentationPlacement(
		const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row);
	static bool_t Parse_PresentationBox(
		const DATA_JSON_VALUE& value, KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row);
	static bool_t Parse_StageAnimationBoxes(
		const DATA_JSON_VALUE::ARRAY& stages,
		KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern,
		size_t& parsedOccurrences,
		string& outStatus);
	static bool_t Parse_LogicBoxes(
		const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus);
	static bool_t Parse_SummonBoxes(
		const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus);
	static bool_t Parse_WorldBoxes(
		const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus);
	static bool_t Parse_SceneProfileBoxes(
		const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus);
	static bool_t Parse_BossMotionAndCompletion(
		const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus);
	static bool_t Parse_PresentationBoxes(
		const DATA_JSON_VALUE& patternValue, KOUKU_SAYDON_COMPOSITION_PATTERN& stagedPattern, string& outStatus);
	static bool Read_HierarchyText(const DATA_JSON_VALUE& source, const char* name, string& value);
	static bool Read_HierarchyOrdinal(const DATA_JSON_VALUE& source, const char* name, uint32_t& value);
};

NS_END
