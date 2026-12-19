// Animation Tool이 참조 Action 슬롯으로 구성한 로컬 클립 순서를 읽고 저장한다.
// 판정 Logic과 Server 권위 전투는 Composition 및 게시 데이터의 별도 책임이다.
#include "KoukuSaydonAnimationPatternDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"
#include <Windows.h>
#include <io.h>
#include <charconv>
#include <cstdio>

NS_BEGIN(Client)
// 필수 키와 타입을 함께 검사한다. 반환 포인터는 입력 JSON의 원소를 차용한다.
// 호출 위치 · CKoukuSaydonAnimationPatternDocument::Parse_Text
const DATA_JSON_VALUE* CKoukuSaydonAnimationPatternDocument::Required(
	const DATA_JSON_VALUE& object, const char* name, const DATA_JSON_TYPE type)
{
	const DATA_JSON_VALUE* value = object.Find(name);

	return nullptr != value && value->Get_Type() == type ? value : nullptr;
}

// 필수 키의 누락과 알 수 없는 추가 키를 함께 거절한다.
bool CKoukuSaydonAnimationPatternDocument::Has_ExactProperties(
	const DATA_JSON_VALUE& object, const initializer_list<string_view> names)
{
	if (!object.Is_Object() || object.Get_Object().size() != names.size())
	{
		return false;
	}

	// 판단 1. names의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const string_view name : names)
	{
		if (nullptr == object.Find(name))
		{
			return false;
		}
	}

	return true;
}

// 저장 identity와 클립 이름의 ASCII 문자 및 길이를 검사한다. 점 경로 토큰은 거절한다.
bool CKoukuSaydonAnimationPatternDocument::Is_StableToken(const string_view value)
{
	if (value.empty() || value.size() > 255u)
	{
		return false;
	}

	// 판단 1. 순회 중 조건을 만족한 항목은 false로 반환한다. 항목을 찾지 못했을 때 호출자가 받는 값은 value != "." && value != ".."이다.
	for (const unsigned char character : value)
	{
		if (!(character >= 'a' && character <= 'z') && !(character >= 'A' && character <= 'Z') &&
			!(character >= '0' && character <= '9') && character != '_' && character != '-' && character != '.')
		{
			return false;
		}
	}

	return value != "." && value != "..";
}

// 이 문서가 지원하는 네 쿠크 프로필만 허용한다. 임의 프로필의 파일 경로를 만들지 않는다.
bool CKoukuSaydonAnimationPatternDocument::Is_SupportedProfile(const string_view value)
{
	return value == "MN_RPCT_05" || value == "MN_RPCT_06" || value == "MN_RPCT_07" || value == "MN_RPCZ_00";
}

// 참조 revision이 소문자 16진수 64자리인지 검사한다. 참조 파일을 해시하는 함수는 아니다.
bool CKoukuSaydonAnimationPatternDocument::Is_LowerHexSha256(const string_view value)
{
	if (64u != value.size())
	{
		return false;
	}

	return std::all_of(
		value.begin(),
		value.end(),
		[](const char character)
		{
			return (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f');
		});
}

// 표시 이름의 byte 길이와 제어 문자를 검사한다. UTF-8 전체 바이트열 검증은 하지 않는다.
bool CKoukuSaydonAnimationPatternDocument::Is_DisplayName(const string_view value)
{
	if (value.empty() || value.size() > 1024u)
	{
		return false;
	}

	return std::none_of(
		value.begin(),
		value.end(),
		[](const char character)
		{
			return static_cast<unsigned char>(character) < 0x20u;
		});
}

// 저장된 클립 종료 정책을 알려진 세 가지로 제한한다. 실제 포즈 재생은 Animation Tool이 수행한다.
bool CKoukuSaydonAnimationPatternDocument::Is_EndPolicy(const string_view value)
{
	return value == END_EXACT || value == END_HOLD_LAST_POSE || value == END_LOOP_TO_WINDOW;
}

// 유한하고 범위 안의 정수 값이면 출력한다. 실수 토큰 표기라도 값이 정수이면 이 파서는 허용한다.
bool CKoukuSaydonAnimationPatternDocument::Try_ParseUnsigned(
	const DATA_JSON_VALUE& value, const uint32_t maximum, uint32_t& outValue)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Number())
	{
		return false;
	}

	const double number = value.Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.0 || number > static_cast<double>(maximum) || std::floor(number) != number)
	{
		return false;
	}

	outValue = static_cast<uint32_t>(number);

	return true;
}

// 원본 클립 시계의 배율을 0.01부터 16까지 유한한 값으로 읽는다.
bool CKoukuSaydonAnimationPatternDocument::Try_ParsePlayRate(const DATA_JSON_VALUE& value, f32_t& outValue)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Number())
	{
		return false;
	}

	const double number = value.Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.01 || number > 16.0)
	{
		return false;
	}

	outValue = static_cast<f32_t>(number);

	return std::isfinite(outValue);
}

// 시작 ms, 양수 재생 길이 ms와 배율의 허용 범위를 검사한다. 실제 모델 클립의 끝 시각은 여기서 비교하지 않는다.
bool CKoukuSaydonAnimationPatternDocument::Is_ValidTiming(
	const uint32_t sourceStartMs, const uint32_t playMs, const f32_t playRate)
{
	return sourceStartMs <= MAX_CLIP_TIME_MS && playMs > 0u && playMs <= MAX_CLIP_TIME_MS && std::isfinite(playRate) &&
		   playRate >= 0.01f && playRate <= 16.f;
}

bool CKoukuSaydonAnimationPatternDocument::Try_ParseIdOrdinal(
	const string_view value, const string_view prefix, uint32_t& outOrdinal)
{
	// 판단 1. 저장 ID가 지정 prefix와 양의 십진 번호로 구성되었는지 확인한다. 선행 0과 남는 문자를 거절하며
	// 성공 시에만 번호를 출력한다.
	if (!Is_StableToken(value) || !value.starts_with(prefix) || value.size() == prefix.size())
	{
		return false;
	}

	const string_view suffix = value.substr(prefix.size());

	if (suffix.front() == '0')
	{
		return false;
	}

	uint32_t ordinal = 0u;
	const std::from_chars_result result = std::from_chars(suffix.data(), suffix.data() + suffix.size(), ordinal);

	if (result.ec != std::errc{} || result.ptr != suffix.data() + suffix.size() || 0u == ordinal ||
		ordinal >= MAX_NEXT_ORDINAL)
	{
		return false;
	}

	outOrdinal = ordinal;

	return true;
}

// 프로필별 패턴 ID의 생성 범위를 만든다. UI 목록 index를 저장 identity로 사용하지 않는다.
string CKoukuSaydonAnimationPatternDocument::Build_PatternPrefix(const string_view profileId)
{
	return "koukusaydon." + string(profileId) + ".pattern.";
}

// 배치 ID를 소유 패턴 아래에 두어 다른 패턴의 배치와 섞이지 않게 한다.
string CKoukuSaydonAnimationPatternDocument::Build_OccurrencePrefix(const string_view patternId)
{
	return string(patternId) + ".clip.";
}

// Action ID, Stage ID와 Slot ID를 하나의 참조 키로 결합한다. ID에 허용하지 않는 개행을 구분자로 사용한다.
string CKoukuSaydonAnimationPatternDocument::Build_SourceKey(
	const uint32_t sourceActionId, const string_view stageId, const string_view slotId)
{
	return std::to_string(sourceActionId) + "\n" + string(stageId) + "\n" + string(slotId);
}

// 프로필에 맞는 파일 이름과 점 경로 요소를 검사한다. 프로젝트 루트 내부에 있는지까지 판정하는 함수는 아니다.
bool CKoukuSaydonAnimationPatternDocument::Is_ExpectedPath(
	const std::filesystem::path& path, const string_view profileId)
{
	if (path.empty() || !Is_SupportedProfile(profileId) ||
		path.filename() != std::filesystem::path(string(profileId) + ".patternbindings.json"))
	{
		return false;
	}

	// 판단 1. path의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const std::filesystem::path& component : path)
	{
		if (component == L"." || component == L"..")
		{
			return false;
		}
	}

	return true;
}

// Parse_Text와 Validate가 공유하는 문서 구조 검사다. 실제 참조와 모델 없이 ID, 카운터, 개수와 재생 값만 확인한다.
bool CKoukuSaydonAnimationPatternDocument::Validate_DocumentShape(
	const KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& document, string& outStatus)
{
	if (document.iFormatVersion != DOCUMENT_VERSION || !Is_SupportedProfile(document.strProfileId) ||
		!Is_LowerHexSha256(document.strReferenceRevision) || document.strAuthority != REFERENCE_ONLY ||
		document.iNextPatternOrdinal < 1u || document.iNextPatternOrdinal > MAX_NEXT_ORDINAL ||
		document.Patterns.size() > MAX_PATTERNS)
	{
		outStatus = "KoukuSaydon animation pattern header or next-pattern ordinal is invalid.";
		return false;
	}

	const string patternPrefix = Build_PatternPrefix(document.strProfileId);

	// 패턴과 배치 ID의 중복을 따로 검사한다. totalClips는 문서 전체의 누적 상한을 검사하는 데 사용한다.
	unordered_set<string> patternIds;
	unordered_set<string> occurrenceIds;
	size_t totalClips = 0u;

	for (const KOUKU_SAYDON_ANIMATION_PATTERN& pattern : document.Patterns)
	{
		uint32_t patternOrdinal = 0u;

		// 판단 1. 패턴 ID는 자기 접두어로 발급한 번호여야 하고 다음 발급 번호보다 작으며 목록에서 유일해야 한다.
		// 예외 2. 표시 이름·다음 발생 번호가 유효하고 클립이 패턴·문서의 허용 개수를 지켜야 한다. 어느 조건이든 어긋나면 해당
		// 패턴 문서를 거절한다.
		if (!Try_ParseIdOrdinal(pattern.strPatternId, patternPrefix, patternOrdinal) ||
			patternOrdinal >= document.iNextPatternOrdinal || !patternIds.insert(pattern.strPatternId).second ||
			!Is_DisplayName(pattern.strDisplayName) || pattern.iNextOccurrenceOrdinal < 1u ||
			pattern.iNextOccurrenceOrdinal > MAX_NEXT_ORDINAL || pattern.Clips.empty() ||
			pattern.Clips.size() > MAX_CLIPS_PER_PATTERN || pattern.Clips.size() > MAX_DOCUMENT_CLIPS - totalClips)
		{
			outStatus = "KoukuSaydon animation pattern identity, counter, or clip count is invalid.";
			return false;
		}

		totalClips += pattern.Clips.size();

		const string occurrencePrefix = Build_OccurrencePrefix(pattern.strPatternId);

		for (const KOUKU_SAYDON_ANIMATION_PATTERN_CLIP& clip : pattern.Clips)
		{
			uint32_t occurrenceOrdinal = 0u;

			// 예외 1. 클립 발생 번호는 소유 패턴이 발급했고 현재 목록에서 유일해야 한다. 원본 단계·슬롯·실행 클립도 안정 ID로
			// 찾을 수 있어야 한다.
			// 예외 2. 시작·재생 ms와 속도, 종료 정책 중 하나라도 유효하지 않으면 발생을 정상 클립으로 채택하지 않는다.
			if (!Try_ParseIdOrdinal(clip.strOccurrenceId, occurrencePrefix, occurrenceOrdinal) ||
				occurrenceOrdinal >= pattern.iNextOccurrenceOrdinal ||
				!occurrenceIds.insert(clip.strOccurrenceId).second || !Is_StableToken(clip.strStageId) ||
				!Is_StableToken(clip.strSlotId) || !Is_StableToken(clip.strRuntimeClip) ||
				!Is_ValidTiming(clip.iSourceStartMs, clip.iPlayMs, clip.fPlayRate) || !Is_EndPolicy(clip.strEndPolicy))
			{
				outStatus = "KoukuSaydon animation pattern clip identity, timing, or end policy is invalid.";
				return false;
			}
		}
	}

	outStatus = "Validated KoukuSaydon animation pattern document structure.";

	return true;
}

bool CKoukuSaydonAnimationPatternDocument::Read_Text(
	const std::filesystem::path& path,
	const std::uintmax_t maximumBytes,
	string& outText,
	string& outStatus,
	const string_view label)
{
	// 판단 1. 파일 크기를 먼저 확인한 뒤 임시 문자열로 읽는다. 완전한 읽기에 성공했을 때만 outText를 교체한다.
	error_code fileError;
	const std::uintmax_t fileBytes = std::filesystem::file_size(path, fileError);

	if (path.empty() || fileError || fileBytes > maximumBytes)
	{
		outStatus = string(label) + " document is missing or exceeds its size limit: " + path.string();
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		outStatus = string(label) + " document could not be opened: " + path.string();
		return false;
	}

	string staged{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};

	if (input.bad() || staged.size() != fileBytes)
	{
		outStatus = string(label) + " document could not be read completely: " + path.string();
		return false;
	}

	outText = std::move(staged);

	return true;
}

// 저장 시점의 Action 참조를 읽고 엄격한 파싱 및 모델 검증을 수행한다. 성공한 임시 문서만 outReference에 교체한다.
bool CKoukuSaydonAnimationPatternDocument::Load_ReferenceFromPath(
	const std::filesystem::path& path,
	const string_view expectedProfileId,
	const string_view expectedModelAssetId,
	const vector<string>& availableClips,
	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& outReference,
	string& outStatus)
{
	string text;
	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT staged;

	if (!Read_Text(path, MAX_REFERENCE_BYTES, text, outStatus, "KoukuSaydon animation action reference") ||
		!CKoukuSaydonAnimationActionDocument::Parse_ReferenceText(text, staged, outStatus) ||
		!CKoukuSaydonAnimationActionDocument::Validate_Reference(
			staged,
			expectedProfileId,
			expectedModelAssetId,
			availableClips,
			outStatus))
	{
		return false;
	}

	outReference = std::move(staged);

	return true;
}

// 이 helper는 검증이나 파일 교체를 하지 않는다.
string CKoukuSaydonAnimationPatternDocument::Serialize(const KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& document)
{
	// 판단 1. 저작한 클립 목록을 같은 순서의 JSON으로 쓴다. float 재파싱의 값 보존을 위해 충분한 자릿수를
	// 사용한다.
	ostringstream output;
	output << std::setprecision(numeric_limits<f32_t>::max_digits10);
	output << "{\n"
		   << "  \"schema\": \"" << PATTERN_SCHEMA << "\",\n"
		   << "  \"formatVersion\": 1,\n"
		   << "  \"profileId\": \"" << CDataJson::Escape(document.strProfileId) << "\",\n"
		   << "  \"referenceRevision\": \"" << CDataJson::Escape(document.strReferenceRevision) << "\",\n"
		   << "  \"authority\": \"" << REFERENCE_ONLY << "\",\n"
		   << "  \"nextPatternOrdinal\": " << document.iNextPatternOrdinal << ",\n"
		   << "  \"patterns\": [\n";

	for (size_t patternIndex = 0u; patternIndex < document.Patterns.size(); ++patternIndex)
	{
		const KOUKU_SAYDON_ANIMATION_PATTERN& pattern = document.Patterns[patternIndex];
		output << "    {\n"
			   << "      \"patternId\": \"" << CDataJson::Escape(pattern.strPatternId) << "\",\n"
			   << "      \"displayName\": \"" << CDataJson::Escape(pattern.strDisplayName) << "\",\n"
			   << "      \"sourceActionId\": " << pattern.iSourceActionId << ",\n"
			   << "      \"nextOccurrenceOrdinal\": " << pattern.iNextOccurrenceOrdinal << ",\n"
			   << "      \"clips\": [\n";

		for (size_t clipIndex = 0u; clipIndex < pattern.Clips.size(); ++clipIndex)
		{
			const KOUKU_SAYDON_ANIMATION_PATTERN_CLIP& clip = pattern.Clips[clipIndex];
			output << "        {\n"
				   << "          \"occurrenceId\": \"" << CDataJson::Escape(clip.strOccurrenceId) << "\",\n"
				   << "          \"stageId\": \"" << CDataJson::Escape(clip.strStageId) << "\",\n"
				   << "          \"slotId\": \"" << CDataJson::Escape(clip.strSlotId) << "\",\n"
				   << "          \"runtimeClip\": \"" << CDataJson::Escape(clip.strRuntimeClip) << "\",\n"
				   << "          \"sourceStartMs\": " << clip.iSourceStartMs << ",\n"
				   << "          \"playMs\": " << clip.iPlayMs << ",\n"
				   << "          \"playRate\": " << clip.fPlayRate << ",\n"
				   << "          \"endPolicy\": \"" << CDataJson::Escape(clip.strEndPolicy) << "\"\n"
				   << "        }" << (clipIndex + 1u < pattern.Clips.size() ? "," : "") << "\n";
		}

		output << "      ]\n"
			   << "    }" << (patternIndex + 1u < document.Patterns.size() ? "," : "") << "\n";
	}

	output << "  ]\n}\n";

	return output.str();
}

// 저장에 실패한 임시 파일을 정리한다. error_code를 사용해 정리 실패가 원래 오류를 가리지 않게 한다.
void CKoukuSaydonAnimationPatternDocument::Remove_Temporary(const std::filesystem::path& path)
{
	error_code cleanupError;
	std::filesystem::remove(path, cleanupError);
}
// 지원 프로필의 저작 patternbindings 경로를 프로젝트 Data 루트에서 구한다. Bin 게시 파일을 선택하지 않는다.
// 호출 위치 · CKoukuSaydonAnimationPatternDocument::Load
std::filesystem::path CKoukuSaydonAnimationPatternDocument::Resolve_Path(const string_view profileId)
{
	if (!Is_SupportedProfile(profileId))
	{
		return {};
	}

	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation/Authored/KoukuSaydon") /
		std::filesystem::path(string(profileId) + ".patternbindings.json"));
}

// Load와 저장 재검증이 JSON을 임시 문서로 파싱한다. 마지막 구조 검증까지 성공한 경우에만 출력을 교체한다.
// 실패하면 기존 outDocument를 유지하며 개별 오류 행을 남기는 Composition의 부분 격리 방식은 사용하지 않는다.
// 호출 위치 · CKoukuSaydonAnimationPatternDocument::Load_FromPath
bool_t CKoukuSaydonAnimationPatternDocument::Parse_Text(
	const string_view text, KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& outDocument, string& outStatus)
{
	if (text.empty() || text.size() > MAX_PATTERN_BYTES)
	{
		outStatus = "KoukuSaydon animation pattern text exceeds its size limit.";
		return false;
	}

	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError) || !Has_ExactProperties(
														 root,
														 {"schema",
														  "formatVersion",
														  "profileId",
														  "referenceRevision",
														  "authority",
														  "nextPatternOrdinal",
														  "patterns"}))
	{
		outStatus = "KoukuSaydon animation pattern JSON is malformed: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* profile = Required(root, "profileId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* revision = Required(root, "referenceRevision", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* authority = Required(root, "authority", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* nextPatternOrdinal = Required(root, "nextPatternOrdinal", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* patterns = Required(root, "patterns", DATA_JSON_TYPE::ARRAY);

	KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT staged;

	// 예외 1. 문서 형식·버전·지원 프로필과 원본 리비전 해시를 확인한 뒤에만 참조를 읽는다.
	// 예외 2. 권위가 REFERENCE_ONLY가 아니거나 다음 패턴 번호가 0·상한 밖이거나 목록이 너무 크면 헤더 오류로
	// 끝낸다.
	if (nullptr == schema || schema->Get_String() != PATTERN_SCHEMA || nullptr == version ||
		!Try_ParseUnsigned(*version, DOCUMENT_VERSION, staged.iFormatVersion) ||
		staged.iFormatVersion != DOCUMENT_VERSION || nullptr == profile ||
		!Is_SupportedProfile(profile->Get_String()) || nullptr == revision ||
		!Is_LowerHexSha256(revision->Get_String()) || nullptr == authority ||
		authority->Get_String() != REFERENCE_ONLY || nullptr == nextPatternOrdinal ||
		!Try_ParseUnsigned(*nextPatternOrdinal, MAX_NEXT_ORDINAL, staged.iNextPatternOrdinal) ||
		0u == staged.iNextPatternOrdinal || nullptr == patterns || patterns->Get_Array().size() > MAX_PATTERNS)
	{
		outStatus = "KoukuSaydon animation pattern header is invalid.";
		return false;
	}

	staged.strProfileId = profile->Get_String();
	staged.strReferenceRevision = revision->Get_String();
	staged.strAuthority = authority->Get_String();
	staged.Patterns.reserve(patterns->Get_Array().size());

	// 패턴마다의 클립 상한과 별도로 문서 전체의 누적 개수를 제한한다.
	size_t parsedClipCount = 0u;

	// 판단 2. patterns->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& patternValue : patterns->Get_Array())
	{
		if (!Has_ExactProperties(
				patternValue,
				{"patternId", "displayName", "sourceActionId", "nextOccurrenceOrdinal", "clips"}))
		{
			outStatus = "KoukuSaydon animation pattern row has unexpected properties.";
			return false;
		}

		const DATA_JSON_VALUE* patternId = Required(patternValue, "patternId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* displayName = Required(patternValue, "displayName", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* sourceActionId = Required(patternValue, "sourceActionId", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* nextOccurrenceOrdinal =
			Required(patternValue, "nextOccurrenceOrdinal", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* clips = Required(patternValue, "clips", DATA_JSON_TYPE::ARRAY);

		KOUKU_SAYDON_ANIMATION_PATTERN stagedPattern;

		// 예외 1. 패턴 ID·표시 이름·원본 행동 번호가 없거나 잘못되면 행을 만들 수 없다.
		// 예외 2. 다음 발생 번호는 허용된 양수여야 하고 클립은 비어 있지 않아야 한다. 패턴당 또는 남은 문서 전체 한도를 넘으면
		// 이 행에서 읽기를 중단한다.
		if (nullptr == patternId || !Is_StableToken(patternId->Get_String()) || nullptr == displayName ||
			!Is_DisplayName(displayName->Get_String()) || nullptr == sourceActionId ||
			!Try_ParseUnsigned(*sourceActionId, (numeric_limits<uint32_t>::max)(), stagedPattern.iSourceActionId) ||
			nullptr == nextOccurrenceOrdinal ||
			!Try_ParseUnsigned(*nextOccurrenceOrdinal, MAX_NEXT_ORDINAL, stagedPattern.iNextOccurrenceOrdinal) ||
			0u == stagedPattern.iNextOccurrenceOrdinal || nullptr == clips || clips->Get_Array().empty() ||
			clips->Get_Array().size() > MAX_CLIPS_PER_PATTERN ||
			clips->Get_Array().size() > MAX_DOCUMENT_CLIPS - parsedClipCount)
		{
			outStatus = "KoukuSaydon animation pattern row is invalid.";
			return false;
		}

		parsedClipCount += clips->Get_Array().size();
		stagedPattern.strPatternId = patternId->Get_String();
		stagedPattern.strDisplayName = displayName->Get_String();
		stagedPattern.Clips.reserve(clips->Get_Array().size());

		// 판단 2-2. clips->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& clipValue : clips->Get_Array())
		{
			if (!Has_ExactProperties(
					clipValue,
					{"occurrenceId",
					 "stageId",
					 "slotId",
					 "runtimeClip",
					 "sourceStartMs",
					 "playMs",
					 "playRate",
					 "endPolicy"}))
			{
				outStatus = "KoukuSaydon animation pattern clip has unexpected properties.";
				return false;
			}

			const DATA_JSON_VALUE* occurrenceId = Required(clipValue, "occurrenceId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* stageId = Required(clipValue, "stageId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* slotId = Required(clipValue, "slotId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* runtimeClip = Required(clipValue, "runtimeClip", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* sourceStartMs = Required(clipValue, "sourceStartMs", DATA_JSON_TYPE::NUMBER);
			const DATA_JSON_VALUE* playMs = Required(clipValue, "playMs", DATA_JSON_TYPE::NUMBER);
			const DATA_JSON_VALUE* playRate = Required(clipValue, "playRate", DATA_JSON_TYPE::NUMBER);
			const DATA_JSON_VALUE* endPolicy = Required(clipValue, "endPolicy", DATA_JSON_TYPE::STRING);

			KOUKU_SAYDON_ANIMATION_PATTERN_CLIP stagedClip;

			// 예외 1. 클립 발생·단계·슬롯·실행 클립 ID가 없거나 불안정하면 원본 슬롯에 연결할 수 없다.
			// 예외 2. 원본 시작점, 재생 ms·속도, 반복·종료 정책이 유효해야 하며 실패한 클립은 후보에 추가하지 않는다.
			if (nullptr == occurrenceId || !Is_StableToken(occurrenceId->Get_String()) || nullptr == stageId ||
				!Is_StableToken(stageId->Get_String()) || nullptr == slotId || !Is_StableToken(slotId->Get_String()) ||
				nullptr == runtimeClip || !Is_StableToken(runtimeClip->Get_String()) || nullptr == sourceStartMs ||
				!Try_ParseUnsigned(*sourceStartMs, MAX_CLIP_TIME_MS, stagedClip.iSourceStartMs) || nullptr == playMs ||
				!Try_ParseUnsigned(*playMs, MAX_CLIP_TIME_MS, stagedClip.iPlayMs) || 0u == stagedClip.iPlayMs ||
				nullptr == playRate || !Try_ParsePlayRate(*playRate, stagedClip.fPlayRate) || nullptr == endPolicy ||
				!Is_EndPolicy(endPolicy->Get_String()))
			{
				outStatus = "KoukuSaydon animation pattern clip is invalid.";
				return false;
			}

			stagedClip.strOccurrenceId = occurrenceId->Get_String();
			stagedClip.strStageId = stageId->Get_String();
			stagedClip.strSlotId = slotId->Get_String();
			stagedClip.strRuntimeClip = runtimeClip->Get_String();
			stagedClip.strEndPolicy = endPolicy->Get_String();
			stagedPattern.Clips.push_back(std::move(stagedClip));
		}

		staged.Patterns.push_back(std::move(stagedPattern));
	}

	string shapeStatus;

	if (!Validate_DocumentShape(staged, shapeStatus))
	{
		outStatus = "KoukuSaydon animation pattern structure is invalid: " + shapeStatus;
		return false;
	}

	outDocument = std::move(staged);
	outStatus = "Parsed KoukuSaydon animation pattern document.";

	return true;
}

// 참조 문서를 먼저 검증하고 profile과 revision을 맞춘다. 다음으로 각 패턴의 원본 슬롯과 모델 클립을 연결한다.
// 입력 문서는 읽기 전용이며 성공해도 Server PRODUCT 권한을 부여하지 않는다.
// 호출 위치 · CKoukuSaydonAnimationPatternDocument::Load_FromPath
bool_t CKoukuSaydonAnimationPatternDocument::Validate(
	const KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& document,
	const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
	const string_view expectedProfileId,
	const string_view expectedModelAssetId,
	const vector<string>& availableClips,
	string& outStatus)
{
	// 판단 1. Is_SupportedProfile도 expectedProfileId를 사용하므로 먼저 Validate_Reference의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!CKoukuSaydonAnimationActionDocument::Validate_Reference(
			reference,
			expectedProfileId,
			expectedModelAssetId,
			availableClips,
			outStatus))
	{
		return false;
	}

	if (!Validate_DocumentShape(document, outStatus))
	{
		return false;
	}

	if (!Is_SupportedProfile(expectedProfileId) || document.strProfileId != expectedProfileId ||
		document.strReferenceRevision != reference.strReferenceRevision)
	{
		outStatus = "KoukuSaydon animation pattern profile or reference revision is stale.";
		return false;
	}

	// REVIEW_CANDIDATE Action만 원본으로 허용한다. HOLDOUT Action의 슬롯은 연결 후보 집합에 넣지 않는다.
	unordered_set<uint32_t> reviewCandidateActions;
	unordered_set<string> referenceSlots;

	for (const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE& action : reference.Actions)
	{
		if (action.strReviewStatus != "REVIEW_CANDIDATE")
		{
			continue;
		}

		reviewCandidateActions.insert(action.iSourceActionId);

		for (const KOUKU_SAYDON_ANIMATION_ACTION_STAGE_REFERENCE& stage : action.Stages)
		{
			for (const KOUKU_SAYDON_ANIMATION_ACTION_SLOT_REFERENCE& slot : stage.Slots)
			{
				referenceSlots.insert(Build_SourceKey(action.iSourceActionId, stage.strStageId, slot.strSlotId));
			}
		}
	}

	const unordered_set<string> availableClipSet(availableClips.begin(), availableClips.end());

	for (const KOUKU_SAYDON_ANIMATION_PATTERN& pattern : document.Patterns)
	{
		if (!reviewCandidateActions.contains(pattern.iSourceActionId))
		{
			outStatus = "KoukuSaydon animation pattern source action is not a REVIEW_CANDIDATE.";
			return false;
		}

		for (const KOUKU_SAYDON_ANIMATION_PATTERN_CLIP& clip : pattern.Clips)
		{
			const string key = Build_SourceKey(pattern.iSourceActionId, clip.strStageId, clip.strSlotId);

			if (!referenceSlots.contains(key) || !availableClipSet.contains(clip.strRuntimeClip))
			{
				outStatus = "KoukuSaydon animation pattern clip is stale or absent from the target model.";
				return false;
			}
		}
	}

	outStatus = "Validated " + std::to_string(document.Patterns.size()) + " KoukuSaydon animation pattern(s).";

	return true;
}

// 호출 위치 · CKoukuSaydonAnimationPatternDocument::Load
bool_t CKoukuSaydonAnimationPatternDocument::Load_FromPath(
	const std::filesystem::path& path,
	const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
	const string_view expectedProfileId,
	const string_view expectedModelAssetId,
	const vector<string>& availableClips,
	KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& outDocument,
	string& outStatus)
{
	// 판단 1. 경로, 읽기, 파싱과 참조 연결을 차례로 확인한다. 임시 문서가 모두 통과한 뒤에만 기존 출력과 교체한다.
	if (!Is_ExpectedPath(path, expectedProfileId))
	{
		outStatus = "KoukuSaydon animation pattern path or profile is invalid.";
		return false;
	}

	string text;
	KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT staged;

	if (!Read_Text(path, MAX_PATTERN_BYTES, text, outStatus, "KoukuSaydon animation pattern") ||
		!Parse_Text(text, staged, outStatus) ||
		!Validate(staged, reference, expectedProfileId, expectedModelAssetId, availableClips, outStatus))
	{
		return false;
	}

	outDocument = std::move(staged);
	outStatus = "Loaded KoukuSaydon animation pattern document.";

	return true;
}

// Animation Tool의 프로필 선택에서 기본 경로를 구해 동일한 Load_FromPath 경로로 위임한다.
// 호출 위치 · CAnimation_Tool::Load_KoukuSaydonActionBindings(Animation_Tool_KoukuPlayback.cpp)
bool_t CKoukuSaydonAnimationPatternDocument::Load(
	const string_view profileId,
	const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
	const string_view expectedModelAssetId,
	const vector<string>& availableClips,
	KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& outDocument,
	string& outStatus)
{
	const std::filesystem::path path = Resolve_Path(profileId);

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (path.empty())
	{
		outStatus = "KoukuSaydon animation pattern profile path is invalid.";
		return false;
	}

	return Load_FromPath(path, reference, profileId, expectedModelAssetId, availableClips, outDocument, outStatus);
}

// Animation Tool이 편집한 로컬 패턴만 저장한다. Action 참조의 변경을 저장 준비와 최종 교체 전에 검사한다.
// 목적 pattern 파일의 bytes CAS나 세 문서 병합은 하지 않으며 참조 파일 자체도 수정하지 않는다.
// 호출 위치 · CAnimation_Tool::Save_KoukuSaydonAnimationPatterns(Animation_Tool_KoukuPlayback.cpp)
bool_t CKoukuSaydonAnimationPatternDocument::Save_Atomic(
	const KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& document,
	const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
	const string_view expectedProfileId,
	const string_view expectedModelAssetId,
	const vector<string>& availableClips,
	string& outStatus)
{
	// 판단 1. Load_ReferenceFromPath도 availableClips를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate(document, reference, expectedProfileId, expectedModelAssetId, availableClips, outStatus))
	{
		return false;
	}

	const std::filesystem::path referencePath =
		CKoukuSaydonAnimationActionDocument::Resolve_ReferencePath(expectedProfileId);
	const std::filesystem::path destination = Resolve_Path(expectedProfileId);

	if (referencePath.empty() || destination.empty() || !Is_ExpectedPath(destination, expectedProfileId))
	{
		outStatus = "KoukuSaydon animation pattern destination is invalid.";
		return false;
	}

	// 사용자가 보던 Action 참조가 최신 파일과 같아야 저장 준비를 계속한다.
	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT currentReference;

	if (!Load_ReferenceFromPath(
			referencePath,
			expectedProfileId,
			expectedModelAssetId,
			availableClips,
			currentReference,
			outStatus))
	{
		return false;
	}

	if (currentReference != reference)
	{
		outStatus = "KoukuSaydon animation action reference changed before pattern save.";
		return false;
	}

	error_code directoryError;
	std::filesystem::create_directories(destination.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create the KoukuSaydon animation pattern directory.";
		return false;
	}

	// 같은 디렉터리의 고유 임시 파일에 쓰고 write, flush, commit과 close 결과를 확인한다.
	std::filesystem::path temporary = destination;
	temporary += L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetCurrentThreadId()) +
				 L"." + std::to_wstring(GetTickCount64());

	const string serialized = Serialize(document);
	FILE* file = nullptr;

	if (0 != _wfopen_s(&file, temporary.c_str(), L"wb") || nullptr == file)
	{
		outStatus = "Could not open the temporary KoukuSaydon animation pattern document.";
		return false;
	}

	const bool_t wrote = serialized.size() == fwrite(serialized.data(), 1u, serialized.size(), file);
	const bool_t flushed = 0 == fflush(file) && 0 == _commit(_fileno(file));
	const bool_t closed = 0 == fclose(file);

	if (!wrote || !flushed || !closed)
	{
		Remove_Temporary(temporary);
		outStatus = "Could not durably write the temporary KoukuSaydon animation pattern document.";
		return false;
	}

	// 임시 파일을 재파싱하여 의미 연결을 검사하고 원문서와 구조체 값이 같은지도 확인한다.
	string verificationText;
	KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT reparsed;
	string verificationStatus;

	if (!Read_Text(
			temporary,
			MAX_PATTERN_BYTES,
			verificationText,
			verificationStatus,
			"Temporary KoukuSaydon animation pattern") ||
		!Parse_Text(verificationText, reparsed, verificationStatus) ||
		!Validate(
			reparsed,
			currentReference,
			expectedProfileId,
			expectedModelAssetId,
			availableClips,
			verificationStatus) ||
		reparsed != document)
	{
		Remove_Temporary(temporary);
		outStatus = "KoukuSaydon animation pattern temp verification failed: " + verificationStatus;
		return false;
	}

	// 임시 파일을 만드는 동안 Action 참조가 바뀌었으면 목적 파일을 교체하지 않는다. 비교 대상은 저장할 pattern 파일이 아니다.
	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT finalReference;

	if (!Load_ReferenceFromPath(
			referencePath,
			expectedProfileId,
			expectedModelAssetId,
			availableClips,
			finalReference,
			verificationStatus))
	{
		Remove_Temporary(temporary);
		outStatus =
			"KoukuSaydon animation action reference revalidation failed during pattern save: " + verificationStatus;
		return false;
	}

	if (finalReference != currentReference)
	{
		Remove_Temporary(temporary);
		outStatus = "KoukuSaydon animation action reference changed during pattern save.";
		return false;
	}

	// 검증한 임시 파일로 목적 파일을 원자적으로 교체한다. 교체 성공 뒤 별도의 재열기 없이 true를 반환한다.
	if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		Remove_Temporary(temporary);
		outStatus = "Could not atomically replace the KoukuSaydon animation pattern document.";
		return false;
	}

	outStatus = "Saved " + std::to_string(document.Patterns.size()) + " KoukuSaydon animation pattern(s) to " +
				destination.string();

	return true;
}
NS_END
