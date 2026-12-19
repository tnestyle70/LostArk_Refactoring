// 애니메이션 참조 카탈로그와 선택적인 슬롯 재정의를 읽고 저장한다.
// 이 문서는 REFERENCE_ONLY이며 보스 PRODUCT의 Server 게시 데이터와 별도 계약이다.
#include "KoukuSaydonAnimationActionDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"
#include <Windows.h>
#include <io.h>
#include <cstdio>

// 참조와 저작 재정의는 서로 다른 schema와 경로를 사용한다. authority는 양쪽 모두 REFERENCE_ONLY다.
static constexpr string_view REFERENCE_SCHEMA = "lostark.kouku-saydon-animation-action-reference";
static constexpr string_view AUTHORED_SCHEMA = "lostark.kouku-saydon-animation-action-bindings";
static constexpr string_view REFERENCE_ONLY = "REFERENCE_ONLY";
static constexpr string_view EXTRACTED_REFERENCE = "EXTRACTED_REFERENCE";
static constexpr string_view PROJECT_AUTHORED = "PROJECT_AUTHORED";
static constexpr uint32_t DOCUMENT_VERSION = 1u;
static constexpr size_t MAX_ACTIONS = 1024u;
static constexpr size_t MAX_STAGES_PER_ACTION = 1024u;
static constexpr size_t MAX_SLOTS_PER_STAGE = 64u;
static constexpr size_t MAX_HOLDOUTS_PER_STAGE = 64u;
static constexpr size_t MAX_AUTHORED_BINDINGS = 16384u;
static constexpr uint32_t MAX_CLIP_TIME_MS = 600000u;
static constexpr std::uintmax_t MAX_REFERENCE_BYTES = 16u * 1024u * 1024u;
static constexpr std::uintmax_t MAX_AUTHORED_BYTES = 8u * 1024u * 1024u;

// 파서가 필수 키와 타입을 확인한다. 반환 포인터는 입력 JSON이 소유하며 호출 중에만 차용한다.
// 대표 호출 위치 · CKoukuSaydonAnimationActionDocument::Parse_AuthoredText (type에 DATA_JSON_TYPE::STRING 전달)
static const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& object, const char* name, const DATA_JSON_TYPE type)
{
	const DATA_JSON_VALUE* value = object.Find(name);

	return nullptr != value && value->Get_Type() == type ? value : nullptr;
}

// 정해진 키 집합만 허용하여 필수 값 누락과 알 수 없는 추가 필드를 함께 거절한다.
// 대표 호출 위치 · CKoukuSaydonAnimationActionDocument::Parse_AuthoredText
static bool Has_ExactProperties(const DATA_JSON_VALUE& object, const initializer_list<string_view> names)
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

// 저장 identity와 클립 이름에 허용한 ASCII 문자와 길이를 검사한다. 점 경로를 의미하는 두 토큰은 제외한다.
// 대표 호출 위치 · CKoukuSaydonAnimationActionDocument::Validate_Authored (value에 binding.strStageId 전달)
static bool Is_StableToken(const string_view value)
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

// 대표 호출 위치 · CKoukuSaydonAnimationActionDocument::Validate_Reference
static bool Is_SafeAssetId(const string_view value)
{
	// 판단 1. 모델 ID를 슬래시로 나눈 상대 경로로 검사한다. 절대 경로, drive 구분자와 점 경로를 허용하지
	// 않는다.
	if (value.empty() || value.size() > 1024u || value.front() == '/' || value.back() == '/' ||
		string_view::npos != value.find('\\') || string_view::npos != value.find(':'))
	{
		return false;
	}

	size_t begin = 0u;

	while (begin < value.size())
	{
		const size_t end = value.find('/', begin);
		const string_view component =
			value.substr(begin, string_view::npos == end ? value.size() - begin : end - begin);

		if (!Is_StableToken(component))
		{
			return false;
		}

		if (string_view::npos == end)
		{
			break;
		}

		begin = end + 1u;
	}

	return true;
}

// 해시 문자열이 소문자 16진수 64자리인지 확인한다. 이 함수가 파일 내용의 해시를 계산하지는 않는다.
// 대표 호출 위치 · CKoukuSaydonAnimationActionDocument::Validate_Reference (value에 document.strSourceEvidenceSha256 전달)
static bool Is_LowerHexSha256(const string_view value)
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

// 표시 이름의 byte 길이와 제어 문자를 검사한다. UTF-8 바이트열 전체의 유효성 검사는 아니다.
// 대표 호출 위치 · CKoukuSaydonAnimationActionDocument::Validate_Reference (value에 action.strDisplayName 전달)
static bool Is_DisplayName(const string_view value)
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

// 유한한 정수 값인지와 최댓값을 확인한 뒤 출력한다. 이 파서는 실수 토큰 표기라도 값이 정수이면 허용한다.
// 대표 호출 위치 · CKoukuSaydonAnimationActionDocument::Parse_AuthoredText (outValue에 stagedBinding.iSourceActionId 전달)
static bool Try_ParseUnsigned(const DATA_JSON_VALUE& value, const uint32_t maximum, uint32_t& outValue)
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

// 재생 길이는 양수 ms여야 한다. 값 0에서는 false지만 하위 파서가 outValue에 0을 쓸 수 있어 임시 행에만 사용한다.
// 대표 호출 위치 · CKoukuSaydonAnimationActionDocument::Parse_AuthoredText (outValue에 stagedBinding.iPlayMs 전달)
static bool Try_ParsePlayMs(const DATA_JSON_VALUE& value, uint32_t& outValue)
{
	return Try_ParseUnsigned(value, MAX_CLIP_TIME_MS, outValue) && 0u != outValue;
}

// 원본 클립 시계의 배율을 0.01부터 16까지의 유한한 값으로 읽는다.
// 대표 호출 위치 · CKoukuSaydonAnimationActionDocument::Parse_AuthoredText (outValue에 stagedBinding.fPlayRate 전달)
static bool Try_ParsePlayRate(const DATA_JSON_VALUE& value, f32_t& outValue)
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

// 문서에 저장한 시작 ms, 양수 길이 ms와 배율의 한계를 검사한다. 실제 클립 끝 시각과의 비교는 여기서 하지 않는다.
// 대표 호출 위치 · CKoukuSaydonAnimationActionDocument::Validate_Authored (sourceStartMs에 binding.iSourceStartMs 전달)
static bool Is_ValidTiming(const uint32_t sourceStartMs, const uint32_t playMs, const f32_t playRate)
{
	return sourceStartMs <= MAX_CLIP_TIME_MS && playMs > 0u && playMs <= MAX_CLIP_TIME_MS && std::isfinite(playRate) &&
		   playRate >= 0.01f && playRate <= 16.f;
}

// 대표 호출 위치 · Load_ReferenceFromPath
// staged의 값을 출력 참조 outText로 옮긴다.
static bool Read_Text(
	const std::filesystem::path& path,
	const std::uintmax_t maximumBytes,
	string& outText,
	string& outStatus,
	const string_view label)
{
	// 판단 1. 크기를 확인한 파일을 임시 문자열로 읽는다. 크기와 읽기 상태가 맞을 때만 outText를 교체한다.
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

// 재정의의 identity는 Action ID, Stage ID와 Slot ID의 조합이다. ID에 허용되지 않는 개행으로 구분하여 결합 충돌을 피한다.
// 호출 위치 · CKoukuSaydonAnimationActionDocument::Validate_Authored (sourceActionId에 action.iSourceActionId 전달)
// 원본 액션 번호와 단계 ID 등을 조합해 같은 애니메이션 슬롯을 다시 찾을 키를 만든다.
static string Build_SlotKey(const uint32_t sourceActionId, const string_view stageId, const string_view slotId)
{
	return std::to_string(sourceActionId) + "\n" + string(stageId) + "\n" + string(slotId);
}

// 재정의 목록만 JSON으로 쓴다. float가 재파싱 후 같은 값으로 돌아오도록 필요한 자릿수를 유지한다.
// PROJECT_AUTHORED는 연결 근거이며 문서와 행의 실행 권한은 계속 REFERENCE_ONLY다.
// 호출 위치 · CKoukuSaydonAnimationActionDocument::Save_Atomic (반환값을 serialized에 저장)
static string Serialize_Authored(const KOUKU_SAYDON_ANIMATION_ACTION_AUTHORED_DOCUMENT& document)
{
	ostringstream output;
	output << std::setprecision(numeric_limits<f32_t>::max_digits10);
	output << "{\n"
		   << "  \"schema\": \"" << AUTHORED_SCHEMA << "\",\n"
		   << "  \"formatVersion\": 1,\n"
		   << "  \"authority\": \"" << REFERENCE_ONLY << "\",\n"
		   << "  \"profileId\": \"" << CDataJson::Escape(document.strProfileId) << "\",\n"
		   << "  \"referenceRevision\": \"" << CDataJson::Escape(document.strReferenceRevision) << "\",\n"
		   << "  \"bindings\": [\n";

	for (size_t index = 0u; index < document.Bindings.size(); ++index)
	{
		const KOUKU_SAYDON_ANIMATION_ACTION_BINDING& binding = document.Bindings[index];
		output << "    {\n"
			   << "      \"sourceActionId\": " << binding.iSourceActionId << ",\n"
			   << "      \"stageId\": \"" << CDataJson::Escape(binding.strStageId) << "\",\n"
			   << "      \"slotId\": \"" << CDataJson::Escape(binding.strSlotId) << "\",\n"
			   << "      \"runtimeClip\": \"" << CDataJson::Escape(binding.strRuntimeClip) << "\",\n"
			   << "      \"sourceStartMs\": " << binding.iSourceStartMs << ",\n"
			   << "      \"playMs\": " << binding.iPlayMs << ",\n"
			   << "      \"playRate\": " << binding.fPlayRate << ",\n"
			   << "      \"loop\": " << (binding.bLoop ? "true" : "false") << ",\n"
			   << "      \"mappingBasis\": \"" << PROJECT_AUTHORED << "\",\n"
			   << "      \"authority\": \"" << REFERENCE_ONLY << "\"\n"
			   << "    }" << (index + 1u < document.Bindings.size() ? "," : "") << "\n";
	}

	output << "  ]\n}\n";

	return output.str();
}

// Load와 Save가 참조 파일을 읽고 엄격하게 검증하는 공통 경로다. 성공한 임시 문서만 outReference에 넘긴다.
// 대표 호출 위치 · CKoukuSaydonAnimationActionDocument::Save_Atomic
// staged의 값을 출력 참조 outReference로 옮긴다.
static bool Load_ReferenceFromPath(
	const std::filesystem::path& path,
	const string_view expectedProfileId,
	const string_view expectedModelAssetId,
	const vector<string>& availableClips,
	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& outReference,
	string& outStatus)
{
	string text;
	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT staged;

	if (!Read_Text(path, MAX_REFERENCE_BYTES, text, outStatus, "KoukuSaydon reference") ||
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

// 저장 실패로 남은 임시 파일을 정리한다. 정리 실패가 원래 실패를 새 예외로 가리지 않게 error_code를 사용한다.
// 호출 위치 · CKoukuSaydonAnimationActionDocument::Save_Atomic
static void Remove_Temporary(const std::filesystem::path& path)
{
	error_code cleanupError;
	std::filesystem::remove(path, cleanupError);
}

NS_BEGIN(Client)
// 안전한 프로필 ID로 프로젝트 Data 루트의 참조 경로를 만든다. 알 수 없는 파일의 존재 확인은 하지 않는다.
// 호출 위치 · CKoukuSaydonAnimationActionDocument::Load
std::filesystem::path CKoukuSaydonAnimationActionDocument::Resolve_ReferencePath(const string_view profileId)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableToken(profileId))
	{
		return {};
	}

	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation/Reference/KoukuSaydon") /
		std::filesystem::path(string(profileId) + ".actionreference.json"));
}

// 재정의 저장 파일의 경로를 만든다. 읽기 전용 참조와 같은 파일에 쓰지 않는다.
// 저작 데이터의 경로 표기를 실제 파일을 조회할 경로로 해석하며 해석할 수 없으면 빈 경로를 반환한다.
std::filesystem::path CKoukuSaydonAnimationActionDocument::Resolve_AuthoredPath(const string_view profileId)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableToken(profileId))
	{
		return {};
	}

	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation/Authored/KoukuSaydon") /
		std::filesystem::path(string(profileId) + ".actionbindings.json"));
}

// 호출 위치 · AnimationToolDetail::Resolve_ActionCompositionCategory(Animation_Tool_Helpers.cpp)
const char_t* CKoukuSaydonAnimationActionDocument::Resolve_ActionCategory(
	const string_view profileId, const string_view displayName)
{
	// 원본 JSON에 있는 큰 쿠크 접두사를 UTF-8 byte로 적어 소스 문자셋과 무관하게 같은 값을 비교한다.
	// 판단 1. Animation Tool과 Composition Workbench에 표시할 분류를 정적 문자열로 반환한다.
	// 반환 포인터는 해제하지 않는다.
	constexpr string_view LARGE_KOUKU_PREFIX = "\xEB\x8C\x80\xED\x98\x95 \xEC\xBF\xA0\xED\x81\xAC_";

	if ("MN_RPCZ_00" == profileId && 0u == displayName.find(LARGE_KOUKU_PREFIX))
	{
		return "Large Kouku";
	}

	if ("MN_RPCZ_00" == profileId || "MN_RPCT_07" == profileId)
	{
		return "Kouku";
	}

	return "Saydon";
}

// Composition 편집은 allowPartial로 읽고 Animation Tool의 엄격한 Load는 기본 false로 읽는다.
// 오류 시 기존 outDocument를 보존하며 부분 허용 모드에서는 잘못된 Action, Stage, 보류 이름 또는 Slot만 건너뛴다.
// 성공 후에도 중복 identity, 단계 순서와 실제 모델의 클립 연결은 Validate_Reference에서 별도로 검사해야 한다.
// 호출 위치 · Load_ReferenceFromPath
bool_t CKoukuSaydonAnimationActionDocument::Parse_ReferenceText(
	const string_view text,
	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& outDocument,
	string& outStatus,
	const bool_t allowPartial)
{
	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError) || !Has_ExactProperties(
														 root,
														 {"schema",
														  "formatVersion",
														  "profileId",
														  "modelAssetId",
														  "sourceEvidenceSha256",
														  "referenceRevision",
														  "authority",
														  "actions"}))
	{
		outStatus = "KoukuSaydon action reference JSON is malformed: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* profile = Required(root, "profileId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* model = Required(root, "modelAssetId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* sourceHash = Required(root, "sourceEvidenceSha256", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* revision = Required(root, "referenceRevision", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* authority = Required(root, "authority", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* actions = Required(root, "actions", DATA_JSON_TYPE::ARRAY);
	uint32_t parsedVersion = 0u;

	// 예외 1. 스키마·버전·프로필·모델 경로가 없거나 예상과 다르면 헤더를 거절한다. 포인터 존재를 먼저 확인한 다음 값을
	// 읽는다.
	// 예외 2. 원본과 리비전은 소문자 SHA-256이어야 하고 권위는 REFERENCE_ONLY여야 한다. 행동 배열이 비었거나
	// 최대 개수를 넘으면 문서를 읽지 않는다.
	if (nullptr == schema || schema->Get_String() != REFERENCE_SCHEMA || nullptr == version ||
		!Try_ParseUnsigned(*version, DOCUMENT_VERSION, parsedVersion) || parsedVersion != DOCUMENT_VERSION ||
		nullptr == profile || !Is_StableToken(profile->Get_String()) || nullptr == model ||
		!Is_SafeAssetId(model->Get_String()) || nullptr == sourceHash || !Is_LowerHexSha256(sourceHash->Get_String()) ||
		nullptr == revision || !Is_LowerHexSha256(revision->Get_String()) || nullptr == authority ||
		authority->Get_String() != REFERENCE_ONLY || nullptr == actions || actions->Get_Array().empty() ||
		actions->Get_Array().size() > MAX_ACTIONS)
	{
		outStatus = "KoukuSaydon action reference header is invalid.";
		return false;
	}

	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT staged;
	staged.iFormatVersion = parsedVersion;
	staged.strProfileId = profile->Get_String();
	staged.strModelAssetId = model->Get_String();
	staged.strSourceEvidenceSha256 = sourceHash->Get_String();
	staged.strReferenceRevision = revision->Get_String();
	staged.strAuthority = authority->Get_String();
	staged.Actions.reserve(actions->Get_Array().size());

	// 건너뛴 하위 행 수를 보고한다. 부모 행이 남아도 내용이 비어 있을 수 있으므로 부분 파싱 성공을 엄격한 검증 성공으로 보지 않는다.
	size_t skippedRows = 0u;

	// 판단 3. actions->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& actionValue : actions->Get_Array())
	{
		if (!Has_ExactProperties(actionValue, {"sourceActionId", "displayName", "reviewStatus", "authority", "stages"}))
		{
			outStatus = "KoukuSaydon action reference row has unexpected properties.";

			if (allowPartial)
			{
				++skippedRows;
				continue;
			}

			return false;
		}

		const DATA_JSON_VALUE* actionId = Required(actionValue, "sourceActionId", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* displayName = Required(actionValue, "displayName", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* reviewStatus = Required(actionValue, "reviewStatus", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* actionAuthority = Required(actionValue, "authority", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* stages = Required(actionValue, "stages", DATA_JSON_TYPE::ARRAY);

		KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE stagedAction;

		// 예외 1. 행동 번호와 표시 이름이 유효해야 하고 검토 상태는 REVIEW_CANDIDATE 또는 HOLDOUT이어야 한다.
		// 예외 2. REFERENCE_ONLY 권위나 1개 이상인 단계 목록 및 상한을 만족하지 못하면 부분 읽기에서는 이 행만 세고
		// 건너뛴다. 엄격한 읽기에서는 문서 전체가 실패한다.
		if (nullptr == actionId ||
			!Try_ParseUnsigned(*actionId, (numeric_limits<uint32_t>::max)(), stagedAction.iSourceActionId) ||
			nullptr == displayName || !Is_DisplayName(displayName->Get_String()) || nullptr == reviewStatus ||
			(reviewStatus->Get_String() != "REVIEW_CANDIDATE" && reviewStatus->Get_String() != "HOLDOUT") ||
			nullptr == actionAuthority || actionAuthority->Get_String() != REFERENCE_ONLY || nullptr == stages ||
			stages->Get_Array().empty() || stages->Get_Array().size() > MAX_STAGES_PER_ACTION)
		{
			outStatus = "KoukuSaydon action reference row is invalid.";

			if (allowPartial)
			{
				++skippedRows;
				continue;
			}

			return false;
		}

		stagedAction.strDisplayName = displayName->Get_String();
		stagedAction.strReviewStatus = reviewStatus->Get_String();
		stagedAction.strAuthority = actionAuthority->Get_String();
		stagedAction.Stages.reserve(stages->Get_Array().size());

		// 판단 3-1. stagedStage.HoldoutClipNames에 넣을 값은 stages->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& stageValue : stages->Get_Array())
		{
			if (!Has_ExactProperties(stageValue, {"stageId", "stageOrdinal", "holdoutClipNames", "slots"}))
			{
				outStatus = "KoukuSaydon action stage has unexpected properties.";

				if (allowPartial)
				{
					++skippedRows;
					continue;
				}

				return false;
			}

			const DATA_JSON_VALUE* stageId = Required(stageValue, "stageId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* stageOrdinal = Required(stageValue, "stageOrdinal", DATA_JSON_TYPE::NUMBER);
			const DATA_JSON_VALUE* holdouts = Required(stageValue, "holdoutClipNames", DATA_JSON_TYPE::ARRAY);
			const DATA_JSON_VALUE* slots = Required(stageValue, "slots", DATA_JSON_TYPE::ARRAY);

			KOUKU_SAYDON_ANIMATION_ACTION_STAGE_REFERENCE stagedStage;

			// 판단 3-1-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
			if (nullptr == stageId || !Is_StableToken(stageId->Get_String()) || nullptr == stageOrdinal ||
				!Try_ParseUnsigned(
					*stageOrdinal,
					static_cast<uint32_t>(MAX_STAGES_PER_ACTION - 1u),
					stagedStage.iStageOrdinal) ||
				nullptr == holdouts || holdouts->Get_Array().size() > MAX_HOLDOUTS_PER_STAGE || nullptr == slots ||
				slots->Get_Array().size() > MAX_SLOTS_PER_STAGE)
			{
				outStatus = "KoukuSaydon action stage is invalid.";

				if (allowPartial)
				{
					++skippedRows;
					continue;
				}

				return false;
			}

			stagedStage.strStageId = stageId->Get_String();
			stagedStage.HoldoutClipNames.reserve(holdouts->Get_Array().size());

			// 판단 3-1-2. stagedStage.HoldoutClipNames에 넣을 값은 holdouts->Get_Array()의 각 항목에서 가져온다.
			for (const DATA_JSON_VALUE& holdout : holdouts->Get_Array())
			{
				// 판단 3-1-2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 holdout의 JSON 형식을 먼저 확인한다.
				if (!holdout.Is_String() || !Is_StableToken(holdout.Get_String()))
				{
					outStatus = "KoukuSaydon action holdout clip name is invalid.";

					if (allowPartial)
					{
						++skippedRows;
						continue;
					}

					return false;
				}

				stagedStage.HoldoutClipNames.push_back(holdout.Get_String());
			}

			stagedStage.Slots.reserve(slots->Get_Array().size());

			// 판단 3-1-3. slots->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
			for (const DATA_JSON_VALUE& slotValue : slots->Get_Array())
			{
				if (!Has_ExactProperties(
						slotValue,
						{"slotId",
						 "extractedClip",
						 "runtimeClip",
						 "sourceStartMs",
						 "playMs",
						 "playRate",
						 "loop",
						 "mappingBasis",
						 "authority"}))
				{
					outStatus = "KoukuSaydon action slot has unexpected properties.";

					if (allowPartial)
					{
						++skippedRows;
						continue;
					}

					return false;
				}

				const DATA_JSON_VALUE* slotId = Required(slotValue, "slotId", DATA_JSON_TYPE::STRING);
				const DATA_JSON_VALUE* extractedClip = Required(slotValue, "extractedClip", DATA_JSON_TYPE::STRING);
				const DATA_JSON_VALUE* runtimeClip = Required(slotValue, "runtimeClip", DATA_JSON_TYPE::STRING);
				const DATA_JSON_VALUE* sourceStartMs = Required(slotValue, "sourceStartMs", DATA_JSON_TYPE::NUMBER);
				const DATA_JSON_VALUE* playMs = Required(slotValue, "playMs", DATA_JSON_TYPE::NUMBER);
				const DATA_JSON_VALUE* playRate = Required(slotValue, "playRate", DATA_JSON_TYPE::NUMBER);
				const DATA_JSON_VALUE* loop = Required(slotValue, "loop", DATA_JSON_TYPE::BOOLEAN);
				const DATA_JSON_VALUE* mappingBasis = Required(slotValue, "mappingBasis", DATA_JSON_TYPE::STRING);
				const DATA_JSON_VALUE* slotAuthority = Required(slotValue, "authority", DATA_JSON_TYPE::STRING);

				KOUKU_SAYDON_ANIMATION_ACTION_SLOT_REFERENCE stagedSlot;

				// 예외 1. 슬롯·추출 클립·실행 클립 ID와 시작 ms·재생 길이·속도를 먼저 확인한다. 누락된 값을 역참조하지 않는다.
				// 예외 2. 반복 설정과 EXTRACTED_REFERENCE 출처, REFERENCE_ONLY 권위가 어긋나도 같은 슬롯
				// 오류다. 부분 읽기일 때만 해당 슬롯을 건너뛴다.
				if (nullptr == slotId || !Is_StableToken(slotId->Get_String()) || nullptr == extractedClip ||
					!Is_StableToken(extractedClip->Get_String()) || nullptr == runtimeClip ||
					!Is_StableToken(runtimeClip->Get_String()) || nullptr == sourceStartMs ||
					!Try_ParseUnsigned(*sourceStartMs, MAX_CLIP_TIME_MS, stagedSlot.iSourceStartMs) ||
					nullptr == playMs || !Try_ParsePlayMs(*playMs, stagedSlot.iPlayMs) || nullptr == playRate ||
					!Try_ParsePlayRate(*playRate, stagedSlot.fPlayRate) || nullptr == loop || nullptr == mappingBasis ||
					mappingBasis->Get_String() != EXTRACTED_REFERENCE || nullptr == slotAuthority ||
					slotAuthority->Get_String() != REFERENCE_ONLY)
				{
					outStatus = "KoukuSaydon action slot is invalid.";

					if (allowPartial)
					{
						++skippedRows;
						continue;
					}

					return false;
				}

				stagedSlot.strSlotId = slotId->Get_String();
				stagedSlot.strExtractedClip = extractedClip->Get_String();
				stagedSlot.strRuntimeClip = runtimeClip->Get_String();
				stagedSlot.bLoop = loop->Get_Boolean();
				stagedSlot.strMappingBasis = mappingBasis->Get_String();
				stagedSlot.strAuthority = slotAuthority->Get_String();
				stagedStage.Slots.push_back(std::move(stagedSlot));
			}

			stagedAction.Stages.push_back(std::move(stagedStage));
		}

		staged.Actions.push_back(std::move(stagedAction));
	}

	outDocument = std::move(staged);
	outStatus = "Parsed KoukuSaydon animation reference; skipped invalid rows: " + std::to_string(skippedRows);

	return true;
}

// 저작 JSON을 별도 임시 문서로 파싱한다. 모든 binding의 필수 값이 맞아야 출력을 교체하며 중간 실패는 기존 출력을 유지한다.
// 호출 위치 · CKoukuSaydonAnimationActionDocument::Load_FromPaths
bool_t CKoukuSaydonAnimationActionDocument::Parse_AuthoredText(
	const string_view text, KOUKU_SAYDON_ANIMATION_ACTION_AUTHORED_DOCUMENT& outDocument, string& outStatus)
{
	DATA_JSON_VALUE root;
	string parseError;

	// 판단 1. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, parseError) ||
		!Has_ExactProperties(
			root,
			{"schema", "formatVersion", "authority", "profileId", "referenceRevision", "bindings"}))
	{
		outStatus = "KoukuSaydon authored action JSON is malformed: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const DATA_JSON_VALUE* authority = Required(root, "authority", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* profile = Required(root, "profileId", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* revision = Required(root, "referenceRevision", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* bindings = Required(root, "bindings", DATA_JSON_TYPE::ARRAY);
	uint32_t parsedVersion = 0u;

	if (nullptr == schema || schema->Get_String() != AUTHORED_SCHEMA || nullptr == version ||
		!Try_ParseUnsigned(*version, DOCUMENT_VERSION, parsedVersion) || parsedVersion != DOCUMENT_VERSION ||
		nullptr == authority || authority->Get_String() != REFERENCE_ONLY || nullptr == profile ||
		!Is_StableToken(profile->Get_String()) || nullptr == revision || !Is_LowerHexSha256(revision->Get_String()) ||
		nullptr == bindings || bindings->Get_Array().size() > MAX_AUTHORED_BINDINGS)
	{
		outStatus = "KoukuSaydon authored action header is invalid.";
		return false;
	}

	KOUKU_SAYDON_ANIMATION_ACTION_AUTHORED_DOCUMENT staged;
	staged.iFormatVersion = parsedVersion;
	staged.strAuthority = authority->Get_String();
	staged.strProfileId = profile->Get_String();
	staged.strReferenceRevision = revision->Get_String();
	staged.Bindings.reserve(bindings->Get_Array().size());

	// 판단 2. bindings->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& bindingValue : bindings->Get_Array())
	{
		if (!Has_ExactProperties(
				bindingValue,
				{"sourceActionId",
				 "stageId",
				 "slotId",
				 "runtimeClip",
				 "sourceStartMs",
				 "playMs",
				 "playRate",
				 "loop",
				 "mappingBasis",
				 "authority"}))
		{
			outStatus = "KoukuSaydon authored binding has unexpected properties.";
			return false;
		}

		const DATA_JSON_VALUE* actionId = Required(bindingValue, "sourceActionId", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* stageId = Required(bindingValue, "stageId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* slotId = Required(bindingValue, "slotId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* runtimeClip = Required(bindingValue, "runtimeClip", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* sourceStartMs = Required(bindingValue, "sourceStartMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* playMs = Required(bindingValue, "playMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* playRate = Required(bindingValue, "playRate", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* loop = Required(bindingValue, "loop", DATA_JSON_TYPE::BOOLEAN);
		const DATA_JSON_VALUE* mappingBasis = Required(bindingValue, "mappingBasis", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* bindingAuthority = Required(bindingValue, "authority", DATA_JSON_TYPE::STRING);

		KOUKU_SAYDON_ANIMATION_ACTION_BINDING stagedBinding;

		// 예외 1. 행동 번호와 단계·슬롯·실행 클립 ID가 없거나 잘못되면 바인딩 대상을 확정할 수 없다.
		// 예외 2. 시작 시각·재생 길이·속도·반복도 유효해야 한다. PROJECT_AUTHORED 매핑과 REFERENCE_ONLY
		// 권위가 맞지 않으면 이 사용자 바인딩을 거절한다.
		if (nullptr == actionId ||
			!Try_ParseUnsigned(*actionId, (numeric_limits<uint32_t>::max)(), stagedBinding.iSourceActionId) ||
			nullptr == stageId || !Is_StableToken(stageId->Get_String()) || nullptr == slotId ||
			!Is_StableToken(slotId->Get_String()) || nullptr == runtimeClip ||
			!Is_StableToken(runtimeClip->Get_String()) || nullptr == sourceStartMs ||
			!Try_ParseUnsigned(*sourceStartMs, MAX_CLIP_TIME_MS, stagedBinding.iSourceStartMs) || nullptr == playMs ||
			!Try_ParsePlayMs(*playMs, stagedBinding.iPlayMs) || nullptr == playRate ||
			!Try_ParsePlayRate(*playRate, stagedBinding.fPlayRate) || nullptr == loop || nullptr == mappingBasis ||
			mappingBasis->Get_String() != PROJECT_AUTHORED || nullptr == bindingAuthority ||
			bindingAuthority->Get_String() != REFERENCE_ONLY)
		{
			outStatus = "KoukuSaydon authored binding is invalid.";
			return false;
		}

		stagedBinding.strStageId = stageId->Get_String();
		stagedBinding.strSlotId = slotId->Get_String();
		stagedBinding.strRuntimeClip = runtimeClip->Get_String();
		stagedBinding.bLoop = loop->Get_Boolean();
		stagedBinding.strMappingBasis = mappingBasis->Get_String();
		stagedBinding.strAuthority = bindingAuthority->Get_String();
		staged.Bindings.push_back(std::move(stagedBinding));
	}

	outDocument = std::move(staged);
	outStatus = "Parsed KoukuSaydon animation action overrides.";

	return true;
}

// Load와 재정의 검증이 예상 프로필, 모델과 실제 클립 목록을 참조 문서에 대조한다. 입력은 읽기 전용이다.
bool_t CKoukuSaydonAnimationActionDocument::Validate_Reference(
	const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& document,
	const string_view expectedProfileId,
	const string_view expectedModelAssetId,
	const vector<string>& availableClips,
	string& outStatus)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableToken(expectedProfileId) || !Is_SafeAssetId(expectedModelAssetId) ||
		document.iFormatVersion != DOCUMENT_VERSION || document.strProfileId != expectedProfileId ||
		document.strModelAssetId != expectedModelAssetId || !Is_LowerHexSha256(document.strSourceEvidenceSha256) ||
		!Is_LowerHexSha256(document.strReferenceRevision) || document.strAuthority != REFERENCE_ONLY ||
		document.Actions.empty() || document.Actions.size() > MAX_ACTIONS)
	{
		outStatus = "KoukuSaydon reference profile, model, revision, or authority is invalid.";
		return false;
	}

	// 모델이 제공한 클립 이름을 집합으로 바꾸어 각 슬롯이 실제 재생 가능한 이름을 가리키는지 확인한다.
	unordered_set<string> availableClipSet;
	availableClipSet.reserve(availableClips.size());

	for (const string& clip : availableClips)
	{
		availableClipSet.insert(clip);
	}

	unordered_set<uint32_t> actionIds;

	for (const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE& action : document.Actions)
	{
		// 판단 2. actionIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!actionIds.insert(action.iSourceActionId).second || !Is_DisplayName(action.strDisplayName) ||
			(action.strReviewStatus != "REVIEW_CANDIDATE" && action.strReviewStatus != "HOLDOUT") ||
			action.strAuthority != REFERENCE_ONLY || action.Stages.empty() ||
			action.Stages.size() > MAX_STAGES_PER_ACTION)
		{
			outStatus = "KoukuSaydon reference has a duplicate or invalid action.";
			return false;
		}

		bool_t hasHoldout = false;
		unordered_set<string> stageIds;

		for (size_t stageIndex = 0u; stageIndex < action.Stages.size(); ++stageIndex)
		{
			const KOUKU_SAYDON_ANIMATION_ACTION_STAGE_REFERENCE& stage = action.Stages[stageIndex];

			if (!Is_StableToken(stage.strStageId) || stage.iStageOrdinal != stageIndex ||
				!stageIds.insert(stage.strStageId).second || stage.HoldoutClipNames.size() > MAX_HOLDOUTS_PER_STAGE ||
				stage.Slots.size() > MAX_SLOTS_PER_STAGE)
			{
				outStatus = "KoukuSaydon reference has an invalid or duplicate stage.";
				return false;
			}

			unordered_set<string> holdoutNames;

			for (const string& holdout : stage.HoldoutClipNames)
			{
				hasHoldout = true;

				if (!Is_StableToken(holdout) || !holdoutNames.insert(holdout).second)
				{
					outStatus = "KoukuSaydon reference has an invalid holdout clip.";
					return false;
				}
			}

			unordered_set<string> slotIds;

			for (const KOUKU_SAYDON_ANIMATION_ACTION_SLOT_REFERENCE& slot : stage.Slots)
			{
				if (!Is_StableToken(slot.strSlotId) || !slotIds.insert(slot.strSlotId).second ||
					!Is_StableToken(slot.strExtractedClip) || !Is_StableToken(slot.strRuntimeClip) ||
					slot.strMappingBasis != EXTRACTED_REFERENCE || slot.strAuthority != REFERENCE_ONLY ||
					!Is_ValidTiming(slot.iSourceStartMs, slot.iPlayMs, slot.fPlayRate) ||
					!availableClipSet.contains(slot.strRuntimeClip))
				{
					outStatus = "KoukuSaydon reference slot does not resolve to the target model.";
					return false;
				}
			}
		}

		if (hasHoldout != (action.strReviewStatus == "HOLDOUT"))
		{
			outStatus = "KoukuSaydon action review status does not match its holdouts.";
			return false;
		}
	}

	outStatus = "Validated " + std::to_string(document.Actions.size()) + " KoukuSaydon animation action reference(s).";

	return true;
}

// 참조 전체를 먼저 검사한 뒤 revision과 정확한 슬롯 조합을 맞춘다. 같은 슬롯의 중복 재정의도 거절한다.
bool_t CKoukuSaydonAnimationActionDocument::Validate_Authored(
	const KOUKU_SAYDON_ANIMATION_ACTION_AUTHORED_DOCUMENT& document,
	const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
	const string_view expectedProfileId,
	const string_view expectedModelAssetId,
	const vector<string>& availableClips,
	string& outStatus)
{
	if (!Validate_Reference(reference, expectedProfileId, expectedModelAssetId, availableClips, outStatus))
	{
		return false;
	}

	if (document.iFormatVersion != DOCUMENT_VERSION || document.strProfileId != expectedProfileId ||
		document.strReferenceRevision != reference.strReferenceRevision || document.strAuthority != REFERENCE_ONLY ||
		document.Bindings.size() > MAX_AUTHORED_BINDINGS)
	{
		outStatus = "KoukuSaydon authored profile, reference revision, or authority is stale.";
		return false;
	}

	// 벡터 index 대신 저장된 세 identity의 조합으로 연결한다. 참조 목록의 순서가 달라도 같은 슬롯을 찾는다.
	unordered_set<string> referenceSlots;

	for (const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE& action : reference.Actions)
	{
		for (const KOUKU_SAYDON_ANIMATION_ACTION_STAGE_REFERENCE& stage : action.Stages)
		{
			for (const KOUKU_SAYDON_ANIMATION_ACTION_SLOT_REFERENCE& slot : stage.Slots)
			{
				referenceSlots.insert(Build_SlotKey(action.iSourceActionId, stage.strStageId, slot.strSlotId));
			}
		}
	}

	unordered_set<string> availableClipSet(availableClips.begin(), availableClips.end());
	unordered_set<string> claimedSlots;
	claimedSlots.reserve(document.Bindings.size());

	for (const KOUKU_SAYDON_ANIMATION_ACTION_BINDING& binding : document.Bindings)
	{
		const string key = Build_SlotKey(binding.iSourceActionId, binding.strStageId, binding.strSlotId);

		// 판단 1. 단계·슬롯이 실제 참조에 있어야 하며 같은 연결을 두 번 덮을 수 없다. 실행 클립은 현재 모델의 클립 집합에서
		// 확인한다.
		// 예외 2. 이름이 있어도 구간·재생률·매핑 출처·권위가 맞지 않으면 오래된 덮어쓰기로 보고 검증을 멈춘다.
		if (!Is_StableToken(binding.strStageId) || !Is_StableToken(binding.strSlotId) ||
			!referenceSlots.contains(key) || !claimedSlots.insert(key).second ||
			!Is_StableToken(binding.strRuntimeClip) || !availableClipSet.contains(binding.strRuntimeClip) ||
			!Is_ValidTiming(binding.iSourceStartMs, binding.iPlayMs, binding.fPlayRate) ||
			binding.strMappingBasis != PROJECT_AUTHORED || binding.strAuthority != REFERENCE_ONLY)
		{
			outStatus = "KoukuSaydon authored override is duplicate, stale, or missing from the target model.";
			return false;
		}
	}

	outStatus =
		"Validated " + std::to_string(document.Bindings.size()) + " sparse KoukuSaydon animation action override(s).";

	return true;
}

// 참조와 재정의를 각각 임시 문서로 읽는다. 둘의 검증이 모두 성공하기 전에는 호출자의 기존 출력을 바꾸지 않는다.
// 지정된 저작 문서들을 읽고 슬롯 참조를 구성해 성공한 결과만 출력으로 이동한다.
bool_t CKoukuSaydonAnimationActionDocument::Load_FromPaths(
	const std::filesystem::path& referencePath,
	const std::filesystem::path& authoredPath,
	const string_view expectedProfileId,
	const string_view expectedModelAssetId,
	const vector<string>& availableClips,
	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& outReference,
	KOUKU_SAYDON_ANIMATION_ACTION_AUTHORED_DOCUMENT& outAuthored,
	string& outStatus)
{
	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT stagedReference;

	// 판단 1. Validate_Authored도 stagedReference를 사용하므로 먼저 Load_ReferenceFromPath의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Load_ReferenceFromPath(
			referencePath,
			expectedProfileId,
			expectedModelAssetId,
			availableClips,
			stagedReference,
			outStatus))
	{
		return false;
	}

	string authoredText;
	KOUKU_SAYDON_ANIMATION_ACTION_AUTHORED_DOCUMENT stagedAuthored;

	if (!Read_Text(authoredPath, MAX_AUTHORED_BYTES, authoredText, outStatus, "KoukuSaydon authored") ||
		!Parse_AuthoredText(authoredText, stagedAuthored, outStatus) ||
		!Validate_Authored(
			stagedAuthored,
			stagedReference,
			expectedProfileId,
			expectedModelAssetId,
			availableClips,
			outStatus))
	{
		return false;
	}

	outReference = std::move(stagedReference);
	outAuthored = std::move(stagedAuthored);
	outStatus = "Loaded KoukuSaydon animation action reference and sparse overrides.";

	return true;
}

// Animation Tool의 프로필 선택에서 사용하는 기본 로드다. 경로를 만든 뒤 동일한 검증 경로로 위임한다.
// 호출 위치 · CAnimation_Tool::Load_KoukuSaydonActionBindings(Animation_Tool_KoukuPlayback.cpp)
bool_t CKoukuSaydonAnimationActionDocument::Load(
	const string_view profileId,
	const string_view expectedModelAssetId,
	const vector<string>& availableClips,
	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& outReference,
	KOUKU_SAYDON_ANIMATION_ACTION_AUTHORED_DOCUMENT& outAuthored,
	string& outStatus)
{
	const std::filesystem::path referencePath = Resolve_ReferencePath(profileId);
	const std::filesystem::path authoredPath = Resolve_AuthoredPath(profileId);

	if (referencePath.empty() || authoredPath.empty())
	{
		outStatus = "KoukuSaydon animation action profile path is invalid.";
		return false;
	}

	return Load_FromPaths(
		referencePath,
		authoredPath,
		profileId,
		expectedModelAssetId,
		availableClips,
		outReference,
		outAuthored,
		outStatus);
}

// Animation Tool이 편집한 슬롯 재정의만 저장한다. 입력 참조가 최신 파일과 같은지 확인하고 임시 파일을 검증한 뒤 교체한다.
// Composition의 세 문서 병합이나 목적 파일 bytes CAS는 하지 않는다. 이 함수는 참조 파일을 수정하지 않는다.
bool_t CKoukuSaydonAnimationActionDocument::Save_Atomic(
	const KOUKU_SAYDON_ANIMATION_ACTION_AUTHORED_DOCUMENT& document,
	const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
	const string_view expectedProfileId,
	const string_view expectedModelAssetId,
	const vector<string>& availableClips,
	string& outStatus)
{
	// 판단 1. Load_ReferenceFromPath도 availableClips를 사용하므로 먼저 Validate_Authored의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!Validate_Authored(document, reference, expectedProfileId, expectedModelAssetId, availableClips, outStatus))
	{
		return false;
	}

	const std::filesystem::path referencePath = Resolve_ReferencePath(expectedProfileId);
	const std::filesystem::path destination = Resolve_AuthoredPath(expectedProfileId);

	if (referencePath.empty() || destination.empty())
	{
		outStatus = "KoukuSaydon authored destination is invalid.";
		return false;
	}

	// 사용자가 보던 참조와 현재 디스크 참조가 달라졌으면 stale 재정의를 저장하지 않는다.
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
		outStatus = "KoukuSaydon reference changed since the authored document was loaded.";
		return false;
	}

	error_code directoryError;
	std::filesystem::create_directories(destination.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create the KoukuSaydon authored directory.";
		return false;
	}

	// 같은 디렉터리에 프로세스, 스레드와 tick으로 구분한 임시 파일을 만든다. write, flush, commit과 close를 모두 확인한다.
	std::filesystem::path temporary = destination;
	temporary += L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetCurrentThreadId()) +
				 L"." + std::to_wstring(GetTickCount64());

	const string serialized = Serialize_Authored(document);
	FILE* file = nullptr;

	if (0 != _wfopen_s(&file, temporary.c_str(), L"wb") || nullptr == file)
	{
		outStatus = "Could not open the temporary KoukuSaydon authored document.";
		return false;
	}

	const bool_t wrote = serialized.size() == fwrite(serialized.data(), 1u, serialized.size(), file);
	const bool_t flushed = 0 == fflush(file) && 0 == _commit(_fileno(file));
	const bool_t closed = 0 == fclose(file);

	if (!wrote || !flushed || !closed)
	{
		Remove_Temporary(temporary);
		outStatus = "Could not durably write the temporary KoukuSaydon authored document.";
		return false;
	}

	// 임시 파일을 재파싱하고 참조 연결 및 구조체 전체 동등성을 검사한다. 실패하면 목적 파일을 바꾸지 않는다.
	string verificationText;
	KOUKU_SAYDON_ANIMATION_ACTION_AUTHORED_DOCUMENT reparsed;
	string verificationStatus;

	if (!Read_Text(
			temporary,
			MAX_AUTHORED_BYTES,
			verificationText,
			verificationStatus,
			"Temporary KoukuSaydon authored") ||
		!Parse_AuthoredText(verificationText, reparsed, verificationStatus) ||
		!Validate_Authored(
			reparsed,
			currentReference,
			expectedProfileId,
			expectedModelAssetId,
			availableClips,
			verificationStatus) ||
		reparsed != document)
	{
		Remove_Temporary(temporary);
		outStatus = "KoukuSaydon authored temp verification failed: " + verificationStatus;
		return false;
	}

	// 임시 파일을 쓰는 동안 참조가 바뀌었는지 교체 직전에 다시 확인한다. 비교 대상은 목적 binding 파일이 아닌 참조 문서다.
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
		outStatus = "KoukuSaydon reference revalidation failed during authored save: " + verificationStatus;
		return false;
	}

	if (finalReference != currentReference)
	{
		Remove_Temporary(temporary);
		outStatus = "KoukuSaydon reference changed during authored save.";
		return false;
	}

	// 판단 2. 모든 검사가 끝난 임시 파일로 재정의 파일을 원자적으로 교체한다. 이후에는 재열기 단계 없이 성공을 반환한다.
	if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		Remove_Temporary(temporary);
		outStatus = "Could not atomically replace the KoukuSaydon authored document.";
		return false;
	}

	outStatus = "Saved " + std::to_string(document.Bindings.size()) +
				" sparse KoukuSaydon animation action override(s) to " + destination.string();

	return true;
}
NS_END
