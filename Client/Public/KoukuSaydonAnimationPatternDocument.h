#pragma once

#include "Client_StdDefines.h"
#include "DataJsonFwd.h"

// 참조 Action 슬롯으로 구성하는 쿠크 로컬 Animation 패턴 자료형과 검증·로드·저장 계약을 선언한다.

#include "KoukuSaydonAnimationActionDocument.h"

NS_BEGIN(Client)

// 패턴 안에 배치한 클립 하나다. occurrenceId는 배치의 identity이고 stageId와 slotId는 원본 Action 슬롯의 identity다.
// 시작과 길이는 ms, 배율은 원본 재생 시계에 곱한다. 종료 정책은 EXACT, HOLD_LAST_POSE 또는 LOOP_TO_WINDOW다.
// Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Build_KoukuSaydonPatternFromAction에서 fPlayRate·iPlayMs 필드에 값을 기록한다.
// Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Activate_KoukuSaydonPatternPreviewClip에서 strEndPolicy 값을 읽는다.
struct KOUKU_SAYDON_ANIMATION_PATTERN_CLIP final
{
	// KOUKU_SAYDON_ANIMATION_PATTERN_CLIP의 strOccurrenceId·strStageId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_ANIMATION_PATTERN_CLIP&) const = default;
	string strOccurrenceId;
	string strStageId;
	string strSlotId;
	string strRuntimeClip;
	uint32_t iSourceStartMs = 0u;
	uint32_t iPlayMs = 0u;
	f32_t fPlayRate = 1.f;
	string strEndPolicy;
};

// 참조 Action 하나에서 고른 클립 배치 목록을 소유한다. 같은 원본 슬롯을 여러 배치에서 사용할 수 있다.
// 배치마다 고유 occurrenceId를 사용하며 다음 번호는 삭제 뒤에도 기존 ID를 다시 할당하지 않도록 저장한다.
// Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Build_KoukuSaydonPatternFromAction에서 iNextOccurrenceOrdinal·iSourceActionId 필드에 값을 기록한다.
// Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Start_KoukuSaydonPatternPreview에서 Clips·strPatternId 값을 읽는다.
struct KOUKU_SAYDON_ANIMATION_PATTERN final
{
	// KOUKU_SAYDON_ANIMATION_PATTERN의 strPatternId·strDisplayName 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_ANIMATION_PATTERN&) const = default;
	string strPatternId;
	string strDisplayName;
	uint32_t iSourceActionId = 0u;
	uint32_t iNextOccurrenceOrdinal = 1u;
	// 애니메이션 패턴의 재생 목록이다. 같은 원본 클립도 구간과 발생 ID가 다른 별도 행이므로 입력 순서대로 보관한다.
	vector<KOUKU_SAYDON_ANIMATION_PATTERN_CLIP> Clips;
};

// 하나의 Action 참조 revision을 바탕으로 만든 로컬 애니메이션 조합이다.
// REFERENCE_ONLY만 허용하며 Server의 판정과 보스 PRODUCT 문서를 대신하지 않는다.
// KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Parse_Text에서 strAuthority·strProfileId 필드에 값을 기록한다.
// KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate에서 Patterns 값을 읽는다.
struct KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT final
{
	// KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT의 iFormatVersion·strProfileId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT&) const = default;
	uint32_t iFormatVersion = 1u;
	string strProfileId;
	string strReferenceRevision;
	string strAuthority;
	uint32_t iNextPatternOrdinal = 1u;
	vector<KOUKU_SAYDON_ANIMATION_PATTERN> Patterns;
};

// Animation Tool의 로컬 애니메이션 패턴 파일 경계다. 상태를 가진 서비스가 아니라 입력 문서를 검증하고 읽고 쓰는 정적 API다.
class CKoukuSaydonAnimationPatternDocument final
{
public:
	// 지원하는 네 프로필의 Data/Animation/Authored/KoukuSaydon patternbindings 경로를 만든다.
	// 지원하지 않는 프로필이면 빈 경로를 반환한다.
	// 대표 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Load (반환값을 path에 저장)
	static std::filesystem::path Resolve_Path(string_view profileId);

	// JSON을 임시 문서로 읽고 ID, 카운터, 개수와 시간 범위까지 구조 검증한다.
	// 성공할 때만 출력을 교체한다. Action 참조와 실제 모델의 연결은 별도 Validate가 맡는다.
	// 대표 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Save_Atomic
	// staged의 값을 출력 참조 outDocument로 옮긴다.
	static bool_t Parse_Text(string_view text, KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& outDocument, string& outStatus);

	// Action 참조를 먼저 검증하고 같은 profile과 referenceRevision인지 확인한다.
	// REVIEW_CANDIDATE Action의 슬롯과 실제 availableClips에 연결되어야 하며 HOLDOUT Action은 거절한다.
	// 대표 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Start_KoukuSaydonPatternPreview (expectedProfileId에 pProfile->pProfileId 전달)
	static bool_t Validate(
		const KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& document,
		const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
		string_view expectedProfileId,
		string_view expectedModelAssetId,
		const vector<string>& availableClips,
		string& outStatus);

	// 경로, 파싱, 구조와 원본 슬롯 identity 및 실제 모델의 클립 연결을 모두 검사한다.
	// 임시 문서의 검증이 성공한 뒤에만 outDocument를 교체하므로 실패하면 이전 출력은 보존한다.
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Load
	// staged의 값을 출력 참조 outDocument로 옮긴다.
	static bool_t Load_FromPath(
		const std::filesystem::path& path,
		const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
		string_view expectedProfileId,
		string_view expectedModelAssetId,
		const vector<string>& availableClips,
		KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& outDocument,
		string& outStatus);
	// Animation Tool이 프로필의 기본 경로를 구해 Load_FromPath를 호출하는 진입점이다.
	// 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Load_KoukuSaydonActionBindings (profileId에 pProfile->pProfileId 전달)
	static bool_t Load(
		string_view profileId,
		const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
		string_view expectedModelAssetId,
		const vector<string>& availableClips,
		KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& outDocument,
		string& outStatus);

	// Animation Tool이 검증한 패턴을 같은 디렉터리의 임시 파일로 쓰고 재파싱하여 원문서와 비교한다.
	// Action 참조의 현재 내용도 다시 확인한 뒤 목적 파일을 원자적으로 교체한다.
	// 참조 비교는 목적 pattern 파일의 변경 감시나 초안 병합을 뜻하지 않는다.
	// 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Save_KoukuSaydonAnimationPatterns (expectedProfileId에 pProfile->pProfileId 전달)
	static bool_t Save_Atomic(
		const KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& document,
		const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
		string_view expectedProfileId,
		string_view expectedModelAssetId,
		const vector<string>& availableClips,
		string& outStatus);

private:
	// 참조·저장 검증도 같은 ID와 시간 제한을 사용하므로 문서 소유자의 private 계약에 둔다.
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Parse_Text (type에 DATA_JSON_TYPE::STRING 전달)
	static const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& object, const char* name, const DATA_JSON_TYPE type);
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Parse_Text
	static bool Has_ExactProperties(const DATA_JSON_VALUE& object, const initializer_list<string_view> names);
	// 대표 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate_DocumentShape (value에 clip.strStageId 전달)
	static bool Is_StableToken(const string_view value);
	// 대표 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate_DocumentShape (value에 document.strProfileId 전달)
	static bool Is_SupportedProfile(const string_view value);
	// 대표 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate_DocumentShape (value에 document.strReferenceRevision 전달)
	static bool Is_LowerHexSha256(const string_view value);
	// 대표 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate_DocumentShape (value에 pattern.strDisplayName 전달)
	static bool Is_DisplayName(const string_view value);
	// 대표 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate_DocumentShape (value에 clip.strEndPolicy 전달)
	static bool Is_EndPolicy(const string_view value);
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Parse_Text (outValue에 staged.iFormatVersion 전달)
	static bool Try_ParseUnsigned(const DATA_JSON_VALUE& value, const uint32_t maximum, uint32_t& outValue);
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Parse_Text (outValue에 stagedClip.fPlayRate 전달)
	static bool Try_ParsePlayRate(const DATA_JSON_VALUE& value, f32_t& outValue);
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate_DocumentShape (sourceStartMs에 clip.iSourceStartMs 전달)
	static bool Is_ValidTiming(const uint32_t sourceStartMs, const uint32_t playMs, const f32_t playRate);
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate_DocumentShape (value에 pattern.strPatternId 전달)
	static bool Try_ParseIdOrdinal(const string_view value, const string_view prefix, uint32_t& outOrdinal);
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate_DocumentShape (profileId에 document.strProfileId 전달)
	static string Build_PatternPrefix(const string_view profileId);
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate_DocumentShape (patternId에 pattern.strPatternId 전달)
	static string Build_OccurrencePrefix(const string_view patternId);
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate (sourceActionId에 action.iSourceActionId 전달)
	static string Build_SourceKey(const uint32_t sourceActionId, const string_view stageId, const string_view slotId);
	// 대표 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Save_Atomic
	static bool Is_ExpectedPath(const std::filesystem::path& path, const string_view profileId);
	// 대표 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Validate
	static bool Validate_DocumentShape(const KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& document, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Save_Atomic
	// staged의 값을 출력 참조 outText로 옮긴다.
	static bool Read_Text(
		const std::filesystem::path& path,
		const std::uintmax_t maximumBytes,
		string& outText,
		string& outStatus,
		const string_view label);
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Save_Atomic
	// staged의 값을 출력 참조 outReference로 옮긴다.
	static bool Load_ReferenceFromPath(
		const std::filesystem::path& path,
		const string_view expectedProfileId,
		const string_view expectedModelAssetId,
		const vector<string>& availableClips,
		KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& outReference,
		string& outStatus);
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Save_Atomic (반환값을 serialized에 저장)
	static string Serialize(const KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT& document);
	// 호출 위치 · KoukuSaydonAnimationPatternDocument.cpp의 CKoukuSaydonAnimationPatternDocument::Save_Atomic
	static void Remove_Temporary(const std::filesystem::path& path);
	// 애니메이션 패턴 schema와 편집 상한이다. 원본 Action 참조 및 보스 Composition 문서와 구분한다.
	static constexpr string_view PATTERN_SCHEMA = "lostark.kouku-saydon-animation-pattern-bindings";
	static constexpr string_view REFERENCE_ONLY = "REFERENCE_ONLY";
	static constexpr string_view END_EXACT = "EXACT";
	static constexpr string_view END_HOLD_LAST_POSE = "HOLD_LAST_POSE";
	static constexpr string_view END_LOOP_TO_WINDOW = "LOOP_TO_WINDOW";
	static constexpr uint32_t DOCUMENT_VERSION = 1u;
	static constexpr size_t MAX_PATTERNS = 4096u;
	static constexpr size_t MAX_CLIPS_PER_PATTERN = 4096u;
	static constexpr size_t MAX_DOCUMENT_CLIPS = 16384u;
	static constexpr uint32_t MAX_CLIP_TIME_MS = 600000u;
	static constexpr uint32_t MAX_NEXT_ORDINAL = 1000000u;
	static constexpr std::uintmax_t MAX_PATTERN_BYTES = 8u * 1024u * 1024u;
	static constexpr std::uintmax_t MAX_REFERENCE_BYTES = 16u * 1024u * 1024u;
};
NS_END
