// 쿠크 Workbench의 편집 문서를 읽고 검증하고 저장하는 계층이다.
// 저작 JSON의 정의와 배치를 다루며 Server 게시와 전투 시뮬레이션은 이 파일에서 실행하지 않는다.
// 이 구현이 읽고 검증할 저작 값 타입과 문서 객체의 저장 상태를 선언한다.
#include "KoukuSaydonCompositionDocument.h"
#include "Client_StdDefines.h"
#include "Tools/Sequencer/KoukuCompositionCodec.h"
#include "Tools/Sequencer/KoukuCompositionParser.h"
#include "Tools/Sequencer/KoukuCompositionValidation.h"

// JSON 값의 형식 조회·파싱과 문자열 이스케이프를 사용한다.
#include "DataJson.h"
// 보스/시퀀서 원본 문서를 프로젝트 Data 루트 아래에서 찾는다.
#include "ProjectDataRoot.h"

// 저장 잠금 파일의 HANDLE, 임시 파일 이름용 process/thread 정보와 최종 파일 교체를 사용한다.
#include <Windows.h>
// C 파일 스트림의 descriptor를 얻고 _commit으로 저장 버퍼 반영을 요청한다.
#include <io.h>

// 정의와 참조를 검색하고 시각 순서를 정렬하며 각 원소의 유효 조건을 검사한다.

// 고정 프로필 표·XYZ/시간 표본과 병합 중 세 문서의 목록을 배열로 보관한다.
// 자동 생성 ID의 접미 순번을 문자열 끝까지 정수로 해석한다.
#include <charconv>
// 기존 표준 헤더 포함 관계를 유지한다. 현재 본문에는 cctype 문자 분류 함수의 직접 호출이 없다.
#include <cctype>
// 좌표·시간·배율의 유한값, 범위와 수학 연산을 검사한다.
#include <cmath>
// 임시 JSON 파일을 C 스트림으로 열고 bytes 쓰기·flush·close 결과를 확인한다.
#include <cstdio>
// 크기가 제한된 원본/검증 파일을 binary 입력 스트림으로 읽는다.
// double 값을 JSON에 쓸 때 max_digits10 정밀도를 지정한다.

// 입력 스트림의 bytes를 반복자로 읽어 임시 문자열을 만든다.

// 정수 상한과 double의 재출력 정밀도에 표준 수치 한계를 사용한다.
// 문서 병합의 키·순서 제약을 정렬된 집합으로 합친다.
// JSON 수치와 문서 전체를 메모리 출력 스트림에서 문자열로 조립한다.
// 정의/배치 ID로 값을 찾고 소유 관계와 참조를 임시 역색인한다.
// 문서 ID 중복과 종류별 참조·소유 집합을 검사한다.

NS_BEGIN(Client::KoukuCompositionValidation)
using Client::KoukuCompositionCodec::COMPOSITION_SCHEMA;
using Client::KoukuCompositionCodec::Try_ParseFinite;
using Client::KoukuCompositionCodec::Parse_AttackHits;
using Client::KoukuCompositionCodec::Presentation_KindName;

// 프로필과 실제 모델의 연결은 고정 테이블이 소유한다. 반환하는 포인터와 string_view는 이 정적 수명을 차용한다.
// KoukuCompositionValidation::Find_Profile 내부 람다의 매개변수 형식으로 쓰인다.
struct ACTION_PROFILE_CONTRACT final
{
	const char_t* pProfileId;
	const char_t* pModelAssetId;
};

constexpr array<ACTION_PROFILE_CONTRACT, 4u> ACTION_PROFILES = {{
	{"MN_RPCT_05", "Character/KoukuSaton/MN_RPCT_05/MN_RPCT_05"},
	{"MN_RPCT_06", "Character/KoukuSaton/MN_RPCT_06/MN_RPCT_06"},
	{"MN_RPCT_07", "Character/KoukuSaton/MN_RPCT_05/MN_RPCT_05"},
	{"MN_RPCZ_00", "Character/KoukuSaton/MN_RPCZ_00/MN_RPCZ_00"},
}};

// BossCatalog의 아레나 보스가 사용하는 몸체인지 Workbench에서 미리 확인한다.
// PRODUCT 후보는 이 몸체에서 재생해야 한다. 게시 도구는 실제 카탈로그 연결을 별도로 검사한다.
// 호출 위치 · KoukuCompositionValidation::Validate_Shape (actorProfileId에 pattern.strActorProfileId 전달)
bool_t Is_ArenaBossBodyProfile(const string_view actorProfileId)
{
	return actorProfileId == "MN_RPCZ_00" || actorProfileId == "MN_RPCT_05" || actorProfileId == "MN_RPCT_06";
}

// 파서가 필수 키와 JSON 타입을 함께 확인한다. 반환 포인터는 입력 JSON을 차용하며 소유권을 넘기지 않는다.
// 직접 호출 · CKoukuCompositionParser::Parse_Document(KoukuCompositionParser.cpp)
const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& object, const char_t* const pName, const DATA_JSON_TYPE eType)
{
	const DATA_JSON_VALUE* const pValue = object.Find(pName);

	return nullptr != pValue && pValue->Get_Type() == eType ? pValue : nullptr;
}

// 정확한 키 집합을 요구하는 작은 객체에 사용한다. 누락과 알 수 없는 추가 키를 함께 거절한다.
bool_t Has_ExactProperties(const DATA_JSON_VALUE& object, const initializer_list<string_view> names)
{
	if (!object.Is_Object() || object.Get_Object().size() != names.size())
	{
		return false;
	}

	return std::all_of(
		names.begin(),
		names.end(),
		[&object](const string_view name)
		{
			return nullptr != object.Find(name);
		});
}

// 저장 참조용 ASCII ID의 문자와 길이를 제한한다. 표시 이름의 검사와 분리한다.
bool_t Is_StableId(const string_view value)
{
	if (value.empty() || value.size() > 128u || value == "." || value == "..")
	{
		return false;
	}

	return std::all_of(
		value.begin(),
		value.end(),
		[](const unsigned char value)
		{
			return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') || (value >= '0' && value <= '9') ||
				   value == '_' || value == '-' || value == '.';
		});
}

// 표시 이름의 byte 길이와 제어 문자를 검사한다. 여기서 UTF-8 전체의 유효성까지 확인하지는 않는다.
// 대표 호출 위치 · KoukuCompositionValidation::Validate_Shape (value에 logic.strDisplayName 전달)
bool_t Is_DisplayName(const string_view value)
{
	return !value.empty() && value.size() <= 255u &&
		   std::none_of(
			   value.begin(),
			   value.end(),
			   [](const unsigned char value)
			   {
				   return value < 0x20u;
			   });
}

// 참조 revision으로 쓰는 SHA-256의 소문자 16진수 형식만 검사한다. 파일 해시를 새로 계산하지 않는다.
// 호출 위치 · KoukuCompositionValidation::Validate_Shape (value에 occurrence.strReferenceRevision 전달)
bool_t Is_LowerSha256(const string_view value)
{
	return 64u == value.size() && std::all_of(
									  value.begin(),
									  value.end(),
									  [](const unsigned char value)
									  {
										  return (value >= '0' && value <= '9') || (value >= 'a' && value <= 'f');
									  });
}

// 원본 애니메이션 시계에 곱할 양수 재생 배율을 읽는다. 허용 범위는 0.01부터 16까지다.
bool_t Try_ParsePlayRate(const DATA_JSON_VALUE& value, f32_t& outValue)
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

// 자동 생성 ID이면 접미 번호가 다음 할당 번호보다 작은지 검사한다. 다른 prefix의 ID는 이 검사에서 통과한다.
// 대표 호출 위치 · KoukuCompositionValidation::Validate_Shape (value에 logic.strLogicId 전달)
bool_t Try_ParseGeneratedOrdinal(const string_view value, const string_view prefix, const uint32_t nextOrdinal)
{
	// 판단 1. 예약 접두어를 쓰지 않은 이름은 생성 번호와 무관하다. 접두어가 있는 이름은 빈 숫자나 앞자리 0을 허용하지
	// 않아 같은 번호의 표기가 둘이 되지 않게 한다.
	if (!value.starts_with(prefix))
	{
		return true;
	}

	const string_view suffix = value.substr(prefix.size());

	if (suffix.empty() || suffix.front() == '0')
	{
		return false;
	}

	uint32_t ordinal = 0u;
	const std::from_chars_result parsed = std::from_chars(suffix.data(), suffix.data() + suffix.size(), ordinal);

	return parsed.ec == std::errc{} && parsed.ptr == suffix.data() + suffix.size() && ordinal > 0u &&
		   ordinal < nextOrdinal;
}

// 아래 문자열 판정은 저작 JSON의 enum 계약이다. UI 이름이나 임의의 새 문자열로 대체하지 않는다.
// 대표 호출 위치 · KoukuCompositionValidation::Validate_Shape (value에 pattern.strAuthoringStatus 전달)
bool_t Is_AuthoringStatus(const string_view value)
{
	return value == "DRAFT" || value == "PRODUCT";
}

// 호출 위치 · KoukuCompositionValidation::Validate_Shape (value에 pattern.strCategory 전달)
// 문서에 기록된 패턴 카테고리 문자열이 지원 목록에 있는지 검사한다.
bool_t Is_Category(const string_view value)
{
	return value == "NORMAL" || value == "MECHANIC";
}

// 호출 위치 · KoukuCompositionValidation::Validate_Shape (value에 stage.strStageKind 전달)
// 단계의 종류 문자열이 쿠크 조합 문서에서 허용되는 값인지 검사한다.
bool_t Is_StageKind(const string_view value)
{
	return value == "WINDUP" || value == "ACTIVE" || value == "RECOVERY";
}

// 호출 위치 · KoukuCompositionValidation::Validate_Shape (value에 occurrence.strEndPolicy 전달)
// 단계가 끝날 때 사용할 정책 문자열을 허용 목록과 비교한다.
bool_t Is_EndPolicy(const string_view value)
{
	return value == "EXACT" || value == "HOLD_LAST_POSE" || value == "LOOP_TO_WINDOW";
}

// 호출 위치 · KoukuCompositionValidation::Validate_Shape (value에 logic.strLogicType 전달)
// 로직 종류가 제품 조합 문서에서 해석할 수 있는 값인지 검사한다.
bool_t Is_LogicType(const string_view value)
{
	return std::any_of(
		KOUKU_SAYDON_LOGIC_TYPES.begin(),
		KOUKU_SAYDON_LOGIC_TYPES.end(),
		[value](const char_t* const type)
		{
			return value == type;
		});
}

// 호출 위치 · KoukuCompositionValidation::Validate_LogicDefinitionValues (value에 logic.strJudgementKind 전달)
// 판정 종류 문자열을 허용 목록과 비교해 알 수 없는 판정 정의를 거른다.
bool_t Is_JudgementKind(const string_view value)
{
	return std::any_of(
		KOUKU_SAYDON_JUDGEMENT_KINDS.begin(),
		KOUKU_SAYDON_JUDGEMENT_KINDS.end(),
		[value](const char_t* const kind)
		{
			return value == kind;
		});
}

// 호출 위치 · KoukuCompositionValidation::Validate_LogicDefinitionValues (value에 logic.strOutcomeKind 전달)
// 결과 분기를 나타내는 문자열이 지원되는 결과 종류인지 검사한다.
bool_t Is_OutcomeKind(const string_view value)
{
	return std::any_of(
		KOUKU_SAYDON_OUTCOME_KINDS.begin(),
		KOUKU_SAYDON_OUTCOME_KINDS.end(),
		[value](const char_t* const kind)
		{
			return value == kind;
		});
}

// 호출 위치 · KoukuCompositionValidation::Validate_LogicDefinitionValues 내부 람다
// 카드 기믹에 사용할 기호가 문서가 허용하는 값인지 확인한다.
bool_t Is_CardSymbol(const string_view value)
{
	return std::any_of(
		KOUKU_SAYDON_CARD_SYMBOLS.begin(),
		KOUKU_SAYDON_CARD_SYMBOLS.end(),
		[value](const char_t* const symbol)
		{
			return value == symbol;
		});
}

// 결과 슬롯의 RESULT Logic ID 목록을 읽는다. 빈 문자열은 제거하여 비운 선택 칸을 남기지 않는다.
// 처음에 출력을 비우며 실패 도중 일부 항목이 남을 수 있으므로 호출자는 임시 문서에만 사용한다.
bool_t Try_ParseTextList(const DATA_JSON_VALUE* const value, const size_t maximum, vector<string>& outList)
{
	outList.clear();

	// 판단 1. value의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == value)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value->Is_Array() || value->Get_Array().size() > maximum)
	{
		return false;
	}

	// 판단 3. outList에 넣을 값은 value->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& item : value->Get_Array())
	{
		// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 item의 JSON 형식을 먼저 확인한다.
		if (!item.Is_String())
		{
			return false;
		}

		if (!item.Get_String().empty())
		{
			outList.push_back(item.Get_String());
		}
	}

	return true;
}

// Validate_Shape가 Logic의 종류와 값 조합을 검사한다. 다른 종류의 필드가 섞이면 거절한다.
// 이는 Client 편집 계약의 검사이며 게시 도구의 전체 참조 검사나 Server 실행 성공을 보장하지 않는다.
// 대표 호출 위치 · KoukuCompositionValidation::Validate_Shape
bool_t Validate_LogicDefinitionValues(const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic, string& outStatus)
{
	// 판단 1. Collider 역할과 공격 템플릿을 먼저 확인한다. 역할 이름만 맞고 다른 종류의 값이 섞인 정의도 거절한다.
	if (!logic.Contact.strColliderDamageContactRole.empty())
	{
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION plain;
		plain.strLogicId = logic.strLogicId;
		plain.strDisplayName = logic.strDisplayName;
		plain.strLogicType = "TRIGGER";
		plain.strTriggerKind = "ENTER_AREA";
		plain.Contact.strColliderDamageContactRole = logic.Contact.strColliderDamageContactRole;
		plain.Contact.bRearmOnExit = logic.Contact.bRearmOnExit;
		plain.Contact.bRepeatAfterKnockback = logic.Contact.bRepeatAfterKnockback;
		plain.Contact.iRepeatIntervalMs = logic.Contact.iRepeatIntervalMs;

		if ((logic.Contact.strColliderDamageContactRole != "DAMAGE" &&
			 logic.Contact.strColliderDamageContactRole != "KNOCKBACK") ||
			logic != plain)
		{
			outStatus = "Collider contact role requires a plain ENTER_AREA Trigger and DAMAGE/KNOCKBACK role.";
			return false;
		}
	}

	const bool bingoBoard = logic.strLogicType == "DURATION" && logic.strJudgementKind == "BINGO_BOARD";
	const bool hasBingoValues = logic.Bingo.strBingoActiveMode != "ENCOUNTER" ||
								logic.Bingo.iBingoFirstBombDelayMs != 30000u ||
								logic.Bingo.iBingoBombIntervalMs != 20000u || logic.Bingo.iBingoBombMarkMs != 6000u ||
								logic.Bingo.iBingoBombDropDelayMs != 2000u || logic.Bingo.iBingoBombFuseMs != 4000u ||
								logic.Bingo.iBingoInitialMarkedCells != 2u;
	const auto bingoTicks = [](const uint32_t ms)
	{
		return (uint64_t(ms) * 30u + 999u) / 1000u;
	};

	// 예외 1. 빙고 보드는 ENCOUNTER 범위의 WINDOW와 정해진 활성 모드에서만 유효하다. 폭탄 표시·투하·폭발까지의
	// ms는 허용 범위와 틱 순서를 만족해야 한다.
	// 예외 2. 초기 표시 칸은 0~25개다. 이 범위나 폭탄 주기 조합이 어긋나면 보드를 실행할 수 없어 로직 검증이 실패한다.
	if ((!bingoBoard && hasBingoValues) ||
		(bingoBoard &&
		 ((logic.Bingo.strBingoActiveMode != "ENCOUNTER" && logic.Bingo.strBingoActiveMode != "WINDOW") ||
		  logic.Bingo.iBingoFirstBombDelayMs > MAX_TIME_MS || !logic.Bingo.iBingoBombIntervalMs ||
		  logic.Bingo.iBingoBombIntervalMs > MAX_TIME_MS || !logic.Bingo.iBingoBombMarkMs ||
		  logic.Bingo.iBingoBombMarkMs > MAX_TIME_MS || !logic.Bingo.iBingoBombDropDelayMs ||
		  logic.Bingo.iBingoBombDropDelayMs > MAX_TIME_MS || logic.Bingo.iBingoBombFuseMs < 250u ||
		  logic.Bingo.iBingoBombFuseMs > 80000u || logic.Bingo.iBingoInitialMarkedCells > 25u ||
		  uint64_t(logic.Bingo.iBingoBombMarkMs) + logic.Bingo.iBingoBombDropDelayMs + logic.Bingo.iBingoBombFuseMs >
			  4ull * logic.Bingo.iBingoBombIntervalMs ||
		  bingoTicks(logic.Bingo.iBingoBombMarkMs) + bingoTicks(logic.Bingo.iBingoBombDropDelayMs) +
				  bingoTicks(logic.Bingo.iBingoBombFuseMs) >
			  4ull * bingoTicks(logic.Bingo.iBingoBombIntervalMs))))
	{
		outStatus =
			"BINGO_BOARD requires ENCOUNTER/WINDOW, bounded bomb timing, 0..25 initial cells and at most four simultaneous bombs.";
		return false;
	}

	const bool hitShowtime = logic.strLogicType == "DURATION" && logic.strJudgementKind == "SHOWTIME_PLAYER_TARGETS";
	const bool hitPursuit = Kouku_LogicHasPursuitPolicy(logic);
	const bool hitAlbion = logic.strLogicType == "TRIGGER" && logic.strTriggerKind == "ALBION_BLUE_CIRCLE";
	const bool hitSelected = logic.strLogicType == "TRIGGER" && logic.strTriggerKind == "ALBION_AIRBORNE" &&
							 logic.Airborne.strAirbornePhase == "SELECT_PLAYER" &&
							 logic.Airborne.strAirborneTargetPositionPolicy == "SELECT" &&
							 !logic.SelectedFlight.strSelectedEffectGroupId.empty();

	// 판단 2. logic.SelectedFlight.fSelectedFlightArcHeightM가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로
	// 걸러지지 않는다.
	if ((logic.SelectedFlight.iSelectedFlightMs || logic.SelectedFlight.fSelectedFlightArcHeightM != 0.0 ||
		 logic.SelectedFlight.SelectedFlightSourceOffset != array<double, 3u>{0.0, 0.0, 0.0}) &&
		(!hitSelected || !logic.SelectedFlight.iSelectedFlightMs || logic.SelectedFlight.iSelectedFlightMs > 600000u ||
		 !std::isfinite(logic.SelectedFlight.fSelectedFlightArcHeightM) ||
		 logic.SelectedFlight.fSelectedFlightArcHeightM < 0.0 ||
		 logic.SelectedFlight.fSelectedFlightArcHeightM > 1000.0 ||
		 std::any_of(
			 logic.SelectedFlight.SelectedFlightSourceOffset.begin(),
			 logic.SelectedFlight.SelectedFlightSourceOffset.end(),
			 [](double value)
			 {
				 return !std::isfinite(value) || std::abs(value) > 1000.0;
			 })))
	{
		outStatus = "Selected flight requires a captured Effect group and finite bounded geometry.";
		return false;
	}

	// 예외 1. 고정·추적·투사체·무작위 일제 사격은 자기 종류의 로직과 유효한 소유 그룹 또는 발생에 연결되어야 한다. 일제
	// 사격의 타격 묶음 수와 발생 묶음 수도 맞춘다.
	// 예외 2. 각 목록의 형상·시각·피해 값은 Shared 검증에 넘긴다. 로직 소유자를 확인하지 못했거나 타격 하나라도
	// 실패하면 템플릿 전체를 거절한다.
	if ((!hitShowtime && (!logic.Tracking.TrackingHits.empty() || !logic.RandomVolley.RandomVolleyHits.empty())) ||
		(!hitShowtime && !hitAlbion && !hitSelected && !logic.Tracking.FixedHits.empty()) ||
		(!hitPursuit && !logic.Tracking.ProjectileHits.empty()) ||
		(!hitAlbion && !hitSelected && !logic.Tracking.FixedHits.empty() &&
		 logic.Tracking.strFixedSelectionGroupId.empty()) ||
		(!logic.Tracking.TrackingHits.empty() && logic.Tracking.strTrackingPresentationOccurrenceId.empty()) ||
		(!logic.RandomVolley.RandomVolleyHits.empty() &&
		 logic.RandomVolley.RandomVolleyHits.size() != logic.RandomVolley.RandomVolleyOccurrenceSets.size()) ||
		!LostArk::Shared::Validate_AttackHitTemplates(
			logic.Tracking.FixedHits,
			hitAlbion ? logic.PlayerEffects.iEffectLifetimeMs : 600000u) ||
		!LostArk::Shared::Validate_AttackHitTemplates(logic.Tracking.TrackingHits) ||
		!LostArk::Shared::Validate_AttackHitTemplates(logic.Tracking.ProjectileHits) ||
		std::any_of(
			logic.RandomVolley.RandomVolleyHits.begin(),
			logic.RandomVolley.RandomVolleyHits.end(),
			[](const auto& hits)
			{
				return !LostArk::Shared::Validate_AttackHitTemplates(hits);
			}))
	{
		outStatus = "Attack template shape, timing, damage or dynamic owner is invalid.";
		return false;
	}

	// 종류별로 사용한 필드 묶음을 계산하여 의미 없는 다른 종류의 필드가 남아 있는지 검사한다.
	const bool airborne = logic.strLogicType == "TRIGGER" && logic.strTriggerKind == "ALBION_AIRBORNE";
	const bool hasAirborneValues = !logic.Airborne.strAirbornePhase.empty() || logic.Airborne.fAirborneHeightM != 0.0 ||
								   logic.Airborne.iAirborneDurationMs != 0u ||
								   logic.Airborne.strAirborneTargetPositionPolicy != "APPEAR" ||
								   !logic.SelectedFlight.strSelectedEffectGroupId.empty();

	if (hasAirborneValues && !airborne)
	{
		outStatus = "Airborne phase values belong to ALBION_AIRBORNE.";
		return false;
	}

	const bool_t hasRandomVolleys = !logic.RandomVolley.RandomVolleyOccurrenceSets.empty();
	const bool_t hasRandomValues =
		hasRandomVolleys || logic.RandomVolley.iRandomSpawnIntervalMs != 0u ||
		logic.RandomVolley.fRandomArenaRadiusM != 0.0 || logic.RandomVolley.fRandomArenaHeightToleranceM != 0.0 ||
		logic.RandomVolley.strRandomAnchorKind != "BOSS_SPAWN" || logic.RandomVolley.fRandomScaleMin != 1.0 ||
		logic.RandomVolley.fRandomScaleMax != 1.0;

	if (hasRandomValues)
	{
		if (!hasRandomVolleys ||
			(logic.RandomVolley.strRandomAnchorKind != "BOSS_SPAWN" &&
			 logic.RandomVolley.strRandomAnchorKind != "BOSS") ||
			!std::isfinite(logic.RandomVolley.fRandomScaleMin) || !std::isfinite(logic.RandomVolley.fRandomScaleMax) ||
			logic.RandomVolley.fRandomScaleMin < .01 || logic.RandomVolley.fRandomScaleMax > 10.0 ||
			logic.RandomVolley.fRandomScaleMax < logic.RandomVolley.fRandomScaleMin ||
			logic.RandomVolley.RandomVolleyOccurrenceSets.size() > 32u ||
			logic.RandomVolley.iRandomSpawnIntervalMs < 1u || logic.RandomVolley.iRandomSpawnIntervalMs > MAX_TIME_MS ||
			!std::isfinite(logic.RandomVolley.fRandomArenaRadiusM) || logic.RandomVolley.fRandomArenaRadiusM <= 0.0 ||
			logic.RandomVolley.fRandomArenaRadiusM > 1000.0 ||
			!std::isfinite(logic.RandomVolley.fRandomArenaHeightToleranceM) ||
			logic.RandomVolley.fRandomArenaHeightToleranceM <= 0.0 ||
			logic.RandomVolley.fRandomArenaHeightToleranceM > 10.0)
		{
			outStatus =
				"SHOWTIME random volleys require 1..32 sets, interval 1..600000 ms, radius (0,1000] and height tolerance (0,10].";
			return false;
		}

		for (const auto& volley : logic.RandomVolley.RandomVolleyOccurrenceSets)
		{
			unordered_set<string> ids;

			// 판단 3. 빈 set은 수치·피격 정책을 보존하는 미연결 Draft 입력이다. 실제 배치의
			// Product 여부는 아래 Pattern 검사가 확인하며 명시한 ID는 계속 엄격히 검사한다.
			if (volley.size() > 64u)
			{
				outStatus = "SHOWTIME random volley supports at most 64 Effect occurrence IDs.";
				return false;
			}

			for (const auto& id : volley)
			{
				// 판단 4. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (!Is_StableId(id) || !ids.insert(id).second)
				{
					outStatus = "SHOWTIME random volley has an invalid or duplicate occurrence ID.";
					return false;
				}
			}
		}
	}

	const bool pursuit = Kouku_LogicHasPursuitPolicy(logic);
	const bool hasPursuitValues = !logic.Pursuit.PursuitVisualIds.empty() ||
								  !logic.Pursuit.PursuitCardSymbols.empty() ||
								  !logic.Pursuit.strContactVisualId.empty() || logic.Pursuit.fPursuitSpeedMps != 0.0 ||
								  logic.Pursuit.fPursuitMaxDistanceM != 0.0 || logic.Pursuit.fContactRadiusM != 0.0 ||
								  logic.Pursuit.fSpawnRadiusM != 0.0 || logic.Pursuit.iPursuitLifetimeMs != 0u ||
								  logic.Pursuit.iCountPerWave != 0u || logic.Pursuit.bPursuitHoming;

	// 판단 5. 주사위 복합 정책은 속박에서 정한 대상과 문양을 추적한다. 직선 카드나 문양 없는 설정은
	// 일반 PURSUIT_PROJECTILES에서 편집하며 주사위의 선택/해제 계약과 혼합하지 않는다.
	if (pursuit && logic.strJudgementKind == "CARD_DICE_BIND" &&
		(!logic.Pursuit.bPursuitHoming ||
		 logic.Pursuit.PursuitCardSymbols.size() != logic.Pursuit.PursuitVisualIds.size()))
	{
		outStatus = "CARD_DICE_BIND pursuit requires homing and one card symbol per visual.";
		return false;
	}

	unordered_set<string> pursuitIds;

	// 예외 1. 추적 탄환 전용 설정은 다른 로직에 둘 수 없다. 효과 ID 1~4개는 유일해야 하고 카드 무늬를 쓰면 각 효과와
	// 대응하며 접촉 이펙트 ID도 유효해야 한다.
	// 예외 2. 속도·접촉 반경·생성 반경·거리·간격·한 번에 생성할 수와 수명이 허용 범위여야 한다. 무기한 수명은 간격과 거리
	// 한도가 없는 단발 유도일 때만 허용한다.
	if ((!pursuit && hasPursuitValues) ||
		(pursuit && (logic.Pursuit.PursuitVisualIds.empty() || logic.Pursuit.PursuitVisualIds.size() > 4u ||
					 (!logic.Pursuit.PursuitCardSymbols.empty() &&
					  (logic.Pursuit.PursuitCardSymbols.size() != logic.Pursuit.PursuitVisualIds.size() ||
					   !std::all_of(
						   logic.Pursuit.PursuitCardSymbols.begin(),
						   logic.Pursuit.PursuitCardSymbols.end(),
						   [](const auto& symbol)
						   {
							   return symbol == "HEART" || symbol == "SPADE" || symbol == "CLUB" || symbol == "DIAMOND";
						   }))) ||
					 !std::all_of(
						 logic.Pursuit.PursuitVisualIds.begin(),
						 logic.Pursuit.PursuitVisualIds.end(),
						 [&](const auto& id)
						 {
							 return Is_StableId(id) && pursuitIds.insert(id).second;
						 }) ||
					 !Is_StableId(logic.Pursuit.strContactVisualId) || !std::isfinite(logic.Pursuit.fPursuitSpeedMps) ||
					 logic.Pursuit.fPursuitSpeedMps < .01 || logic.Pursuit.fPursuitSpeedMps > 100.0 ||
					 !std::isfinite(logic.Pursuit.fContactRadiusM) || logic.Pursuit.fContactRadiusM < .01 ||
					 logic.Pursuit.fContactRadiusM > 10.0 || !std::isfinite(logic.Pursuit.fSpawnRadiusM) ||
					 logic.Pursuit.fSpawnRadiusM < 0.0 || logic.Pursuit.fSpawnRadiusM > 100.0 ||
					 !std::isfinite(logic.Pursuit.fPursuitMaxDistanceM) || logic.Pursuit.fPursuitMaxDistanceM < 0.0 ||
					 logic.Pursuit.fPursuitMaxDistanceM > 1000.0 || logic.Tracking.iSpawnIntervalMs > MAX_TIME_MS ||
					 logic.Pursuit.iPursuitLifetimeMs > MAX_TIME_MS || logic.Pursuit.iCountPerWave > 16u ||
					 (logic.Pursuit.iPursuitLifetimeMs == 0u &&
					  (!logic.Pursuit.bPursuitHoming || logic.Tracking.iSpawnIntervalMs != 0u ||
					   logic.Pursuit.fPursuitMaxDistanceM != 0.0)))))
	{
		outStatus =
			"PURSUIT_PROJECTILES requires Effect IDs, finite speed/radii and bounded lifetime; infinite life requires one homing volley.";
		return false;
	}

	// BOSS_TRACK_TARGET은 회전할 몸체의 이동에도 플레이어 속도 배율을 사용한다.
	// 배율 0은 이동 없이 회전만 하는 기존 구간을 유지한다.
	const bool_t trackTarget = logic.strLogicType == "DURATION" && logic.strJudgementKind == "BOSS_TRACK_TARGET";
	const bool_t randomTarget = logic.strLogicType == "DURATION" && logic.strJudgementKind == "BOSS_RANDOM_TARGET";

	// 판단 6. 미연결 정의는 Draft 편집 단계에서 보존한다. 실제 배치의 Product/Effect 계약은 아래 Pattern 검사가 맡는다.
	if (randomTarget && !logic.Tracking.strTrackingPresentationOccurrenceId.empty() &&
		!Is_StableId(logic.Tracking.strTrackingPresentationOccurrenceId))
	{
		outStatus = "Random target Duration needs a following Boss Effect occurrence.";
		return false;
	}

	const bool_t hasShowtimeValues = hasRandomValues || !logic.Tracking.strFixedSelectionGroupId.empty() ||
									 (!randomTarget && !logic.Tracking.strTrackingPresentationOccurrenceId.empty()) ||
									 (!pursuit && logic.Tracking.iSpawnIntervalMs != 0u) ||
									 (!trackTarget && logic.Tracking.fFollowSpeedScale != 0.0);
	const bool_t showtime = logic.strLogicType == "DURATION" && logic.strJudgementKind == "SHOWTIME_PLAYER_TARGETS";

	if ((hasShowtimeValues && !showtime) ||
		(showtime &&
		 ((!logic.Tracking.strFixedSelectionGroupId.empty() && !Is_StableId(logic.Tracking.strFixedSelectionGroupId)) ||
		  (!logic.Tracking.strTrackingPresentationOccurrenceId.empty() &&
		   !Is_StableId(logic.Tracking.strTrackingPresentationOccurrenceId)) ||
		  logic.Tracking.iSpawnIntervalMs < 1u || logic.Tracking.iSpawnIntervalMs > MAX_TIME_MS ||
		  !std::isfinite(logic.Tracking.fFollowSpeedScale) || logic.Tracking.fFollowSpeedScale < .01 ||
		  logic.Tracking.fFollowSpeedScale > 10.0)))
	{
		outStatus =
			"SHOWTIME_PLAYER_TARGETS requires stable template references, interval 1..600000 ms and speed scale .01..10.";
		return false;
	}

	if (trackTarget && logic.Tracking.fFollowSpeedScale != 0.0 &&
		(!std::isfinite(logic.Tracking.fFollowSpeedScale) || logic.Tracking.fFollowSpeedScale < .01 ||
		 logic.Tracking.fFollowSpeedScale > 10.0))
	{
		outStatus =
			"BOSS_TRACK_TARGET follow speed is 0 for rotate-only, or .01..10 of the target player's move speed.";
		return false;
	}

	const bool bomb = !logic.Bomb.strBombPresentationOccurrenceId.empty() ||
					  !logic.Bomb.strBombExplosionPresentationOccurrenceId.empty() ||
					  !logic.Bomb.strBombSectorPresentationOccurrenceId.empty() ||
					  logic.Bomb.fBombSectorRadiusM != 0.0 || logic.Bomb.fBombSectorHalfAngleDegrees != 0.0;

	if (bomb && (!trackTarget || logic.Tracking.fFollowSpeedScale != 0.0 ||
				 !Is_StableId(logic.Bomb.strBombPresentationOccurrenceId) ||
				 !Is_StableId(logic.Bomb.strBombExplosionPresentationOccurrenceId) ||
				 !Is_StableId(logic.Bomb.strBombSectorPresentationOccurrenceId) ||
				 !std::isfinite(logic.Bomb.fBombSectorRadiusM) || logic.Bomb.fBombSectorRadiusM <= 0.0 ||
				 logic.Bomb.fBombSectorRadiusM > 1000.0 || !std::isfinite(logic.Bomb.fBombSectorHalfAngleDegrees) ||
				 logic.Bomb.fBombSectorHalfAngleDegrees <= 0.0 || logic.Bomb.fBombSectorHalfAngleDegrees >= 180.0))
	{
		outStatus =
			"Bomb test requires rotate-only BOSS_TRACK_TARGET, three Effect references, radius (0,1000] and half-angle (0,180).";
		return false;
	}

	const bool cross = logic.strLogicType == "DURATION" && logic.strJudgementKind == "CROSS_DIRECTION_CLONES";
	unordered_set<string> directionIds;

	// 판단 7. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if ((cross && (logic.Clones.DirectionPatternIds.size() != 4u || !Is_StableId(logic.Clones.strCloneEndStageId) ||
				   !Is_StableId(logic.PatternCompletion.strSummonOccurrenceId) ||
				   !std::all_of(
					   logic.Clones.DirectionPatternIds.begin(),
					   logic.Clones.DirectionPatternIds.end(),
					   [&](const auto& id)
					   {
						   return Is_StableId(id) && directionIds.insert(id).second;
					   }))) ||
		(!cross && (!logic.Clones.DirectionPatternIds.empty() || !logic.Clones.strCloneEndStageId.empty() ||
					!logic.PatternCompletion.strSummonOccurrenceId.empty())))
	{
		outStatus =
			"Cross direction Logic needs four unique Pattern IDs, a clone end Stage ID and its Summon occurrence.";
		return false;
	}

	// DURATION, RESULT, TRIGGER가 각각 소유하는 값을 구분한다. 기본값과 달라진 값은 해당 종류에서만 허용한다.
	const bool_t hasDurationValues =
		(hasPursuitValues && logic.strLogicType != "TRIGGER") || !logic.Clones.DirectionPatternIds.empty() ||
		!logic.Clones.strCloneEndStageId.empty() || !logic.PatternCompletion.strSummonOccurrenceId.empty() ||
		hasShowtimeValues || !logic.PatternCompletion.PatternIds.empty() ||
		logic.PatternCompletion.iCompletionCount != 0u || !logic.strJudgementKind.empty() ||
		0u != logic.Region.iSectorCount || !logic.Region.SectorSymbols.empty() || !logic.Region.RegionIds.empty() ||
		0.0 != logic.Region.fCenterX || 0.0 != logic.Region.fCenterZ || 0.0 != logic.Region.fOuterRadiusM ||
		!logic.Region.strWorldSequenceInstanceId.empty() || 0.0 != logic.Region.fHalfAngleDegrees ||
		0.0 != logic.Region.fMaxDistanceM || logic.Judgement.bGazeDuringWindow || 0u != logic.Judgement.iPoseIndex ||
		0u != logic.Judgement.iThreshold || 0.0 != logic.Judgement.fShieldArcDegrees ||
		logic.Judgement.bEndsPatternOnSuccess || logic.Judgement.fNormalYawOffsetDegrees != 0.0 ||
		logic.Judgement.strInsideOutcome != "SUCCESS" ||
		(logic.Attachment.fTargetRadiusM != 0.0 && logic.strTriggerKind != "OBJECT_CONTACT");

	if ((logic.Judgement.strInsideOutcome != "SUCCESS" && logic.Judgement.strInsideOutcome != "FAIL") ||
		(logic.Judgement.strInsideOutcome != "SUCCESS" &&
		 (logic.strLogicType != "DURATION" ||
		  (logic.strJudgementKind != "AREA_OVERLAP" && logic.strJudgementKind != "OBJECT_OVERLAP" &&
		   logic.strJudgementKind != "GAZE_REAL_BOSS"))))
	{
		outStatus = "Only AREA_OVERLAP/OBJECT_OVERLAP/GAZE_REAL_BOSS takes an inside outcome of SUCCESS or FAIL: " +
					logic.strLogicId;
		return false;
	}

	if (logic.Judgement.bGazeDuringWindow &&
		(logic.strLogicType != "DURATION" || logic.strJudgementKind != "GAZE_REAL_BOSS" ||
		 logic.Judgement.strInsideOutcome != "FAIL"))
	{
		outStatus = "Gaze during window requires DURATION GAZE_REAL_BOSS with facing outcome FAIL.";
		return false;
	}

	const bool_t hasResultValues =
		!logic.strOutcomeKind.empty() || 0u != logic.Outcome.iDamageAmount || 0u != logic.Outcome.iPercent ||
		0u != logic.Outcome.iDurationMs || logic.Push.fPushRangeM != 0.0 || logic.Push.fPushHeightM != 0.0 ||
		logic.Push.iPushMs != 0u || logic.Push.bForcePush || logic.Push.bPushCanLeaveArena ||
		logic.Push.bPushBallistic || logic.Push.fPushYawOffsetDegrees != 0.0 ||
		!logic.Outcome.strFollowupPatternId.empty() ||
		(!logic.Attachment.strTargetWorldInstanceId.empty() && logic.strJudgementKind != "OBJECT_OVERLAP") ||
		!logic.Attachment.strMotionInstanceId.empty() || !logic.Outcome.strSceneProfileId.empty() ||
		!logic.Outcome.strEffectResourceId.empty() || !logic.Outcome.strLightResourceId.empty() ||
		!logic.Outcome.strSoundResourceId.empty() || logic.Outcome.iEffectDelayMs != 0u ||
		!logic.Attachment.strAttachmentSlot.empty() || logic.Attachment.GripLocalOffset != array<double, 3u>{} ||
		!logic.Contact.ContactMotions.empty() || !logic.BossMovement.strTargetLogicOccurrenceId.empty() ||
		!logic.Contact.strContactTargetWorldOccurrenceId.empty() || logic.Outcome.iMarioEntryStage != 0u;
	const bool_t hasContactValues = !logic.BossMovement.TargetWorldOccurrenceIds.empty() ||
									!logic.Contact.strContactGroupId.empty() || logic.Contact.iContactPriority != 0u;

	if (hasContactValues && (logic.strLogicType != "TRIGGER" || logic.strTriggerKind != "OBJECT_CONTACT"))
	{
		outStatus = "Only OBJECT_CONTACT carries target placements and contact priority.";
		return false;
	}

	if (!std::isfinite(logic.BossMovement.fBossChargeDistanceM) || logic.BossMovement.fBossChargeDistanceM < 0.0 ||
		logic.BossMovement.fBossChargeDistanceM > 1000.0 ||
		!std::isfinite(logic.BossMovement.fChargeYawOffsetDegrees) ||
		std::abs(logic.BossMovement.fChargeYawOffsetDegrees) > 360.0 ||
		(logic.BossMovement.fChargeYawOffsetDegrees != 0.0 && logic.BossMovement.fBossChargeDistanceM <= 0.0) ||
		(logic.BossMovement.fBossChargeDistanceM != 0.0 &&
		 (logic.strLogicType != "TRIGGER" || logic.strTriggerKind != "ENTER_AREA")))
	{
		outStatus =
			"Only ENTER_AREA accepts a boss charge distance of 0..1000 m and charge yaw of -360..360 degrees; nonzero yaw requires positive distance.";
		return false;
	}

	const bool areaPulse = logic.strLogicType == "DURATION" && logic.strJudgementKind == "AREA_OVERLAP";

	if (((logic.Contact.bRearmOnExit || logic.Contact.bRepeatAfterKnockback) &&
		 (logic.strLogicType != "TRIGGER" || logic.strTriggerKind != "ENTER_AREA")) ||
		(logic.Contact.iRepeatIntervalMs &&
		 ((!areaPulse && (logic.strLogicType != "TRIGGER" || logic.strTriggerKind != "ENTER_AREA")) ||
		  logic.Contact.iRepeatIntervalMs < 34u)) ||
		(logic.Contact.bRearmOnExit && logic.Contact.bRepeatAfterKnockback) ||
		(logic.Contact.iRepeatIntervalMs && (logic.Contact.bRearmOnExit || logic.Contact.bRepeatAfterKnockback ||
											 logic.Contact.iRepeatIntervalMs > MAX_TIME_MS)))
	{
		outStatus =
			"ENTER_AREA accepts one contact repeat policy; AREA_OVERLAP accepts a 34..600000 ms pulse interval.";
		return false;
	}

	// 예외 1. 피해 RESULT의 밀침 거리와 지속 ms는 함께 켜고 끈다. 일반 수평은 20 m, 탄도 수평·높이는 100
	// m가 상한이며 탄도 시간은 100~5000 ms다.
	// 예외 2. 허용된 세 방향에서만 밀 수 있고 각도 보정은 실제 BOSS_FORWARD 이동에만 쓴다. 유한하지 않은
	// 값·±360도 초과·이동 없는 강제/장외 설정 또는 피해 결과 이외의 밀침은 거절한다.
	if (!std::isfinite(logic.Push.fPushHeightM) || logic.Push.fPushHeightM < 0.0 || logic.Push.fPushHeightM > 100.0 ||
		(logic.Push.fPushHeightM > 0.0 && !logic.Push.bPushBallistic) || !std::isfinite(logic.Push.fPushRangeM) ||
		logic.Push.fPushRangeM < 0.0 || logic.Push.fPushRangeM > (logic.Push.bPushBallistic ? 100.0 : 20.0) ||
		(logic.Push.strPushDirection != "AWAY_FROM_BOSS" && logic.Push.strPushDirection != "BOSS_FORWARD" &&
		 logic.Push.strPushDirection != "AWAY_FROM_CONTACT") ||
		(logic.Push.strPushDirection != "AWAY_FROM_BOSS" &&
		 (logic.Push.fPushRangeM <= 0.0 && logic.Push.fPushHeightM <= 0.0)) ||
		(logic.Push.bPushBallistic && ((logic.Push.fPushRangeM <= 0.0 && logic.Push.fPushHeightM <= 0.0) ||
									   logic.Push.iPushMs < 100u || logic.Push.iPushMs > 5000u)) ||
		!std::isfinite(logic.Push.fPushYawOffsetDegrees) || std::abs(logic.Push.fPushYawOffsetDegrees) > 360.0 ||
		(logic.Push.fPushYawOffsetDegrees != 0.0 &&
		 (logic.Push.strPushDirection != "BOSS_FORWARD" ||
		  (logic.Push.fPushRangeM <= 0.0 && logic.Push.fPushHeightM <= 0.0))) ||
		((logic.Push.bForcePush || logic.Push.bPushCanLeaveArena) &&
		 (logic.Push.fPushRangeM <= 0.0 && logic.Push.fPushHeightM <= 0.0)) ||
		logic.Push.iPushMs > MAX_TIME_MS ||
		((logic.Push.fPushRangeM == 0.0 && logic.Push.fPushHeightM == 0.0) != (logic.Push.iPushMs == 0u)) ||
		((logic.Push.fPushRangeM != 0.0 || logic.Push.fPushHeightM != 0.0 || logic.Push.iPushMs != 0u) &&
		 (logic.strLogicType != "RESULT" ||
		  (logic.strOutcomeKind != "MAX_HP_PERCENT_DAMAGE" && logic.strOutcomeKind != "FIXED_DAMAGE"))))
	{
		outStatus =
			"Damage knockback needs paired distance/time: ordinary 0..20 m and 0..600000 ms; ballistic >0..100 m and 100..5000 ms with optional arena exit. Only BOSS_FORWARD accepts yaw.";
		return false;
	}

	const bool_t hasPlayerEffectValues =
		logic.PlayerEffects.iCountPerPlayer != 0u || logic.PlayerEffects.fPlayerEffectRadiusM != 0.0 ||
		logic.PlayerEffects.iEffectLifetimeMs != 0u || logic.PlayerEffects.iArenaRandomCount != 0u ||
		logic.PlayerEffects.fArenaRandomRadiusM != 0.0 || logic.PlayerEffects.fArenaHeightToleranceM != 0.0 ||
		logic.PlayerEffects.fArenaMinimumSpacingM != 0.0 || logic.PlayerEffects.bRandomPlayerOnly;

	if (hasPlayerEffectValues && (logic.strLogicType != "TRIGGER" || logic.strTriggerKind != "ALBION_BLUE_CIRCLE"))
	{
		outStatus = "Player effect layout belongs to ALBION_BLUE_CIRCLE.";
		return false;
	}

	const bool stagePlayers = logic.strLogicType == "TRIGGER" && logic.strTriggerKind == "CARD_MAZE_STAGE_PLAYERS";

	if (!stagePlayers && !logic.PlayerEffects.PlayerEntryEffectOccurrenceIds.empty())
	{
		outStatus = "Player entry Effect references belong to CARD_MAZE_STAGE_PLAYERS.";
		return false;
	}

	const bool cardSoldiers = logic.strLogicType == "TRIGGER" && logic.strTriggerKind == "CARD_RAIN_SOLDIERS";
	const auto soldierTotal =
		uint64_t(logic.Soldiers.SoldierCounts[0]) + logic.Soldiers.SoldierCounts[1] + logic.Soldiers.SoldierCounts[2];

	if (!std::isfinite(logic.Soldiers.fSpawnRadiusMinM) || !std::isfinite(logic.Soldiers.fSpawnRadiusMaxM) ||
		logic.Soldiers.fSpawnRadiusMinM < 0.0 || logic.Soldiers.fSpawnRadiusMaxM < logic.Soldiers.fSpawnRadiusMinM ||
		logic.Soldiers.fSpawnRadiusMaxM > 100.0 ||
		!std::all_of(
			logic.Soldiers.SoldierCounts.begin(),
			logic.Soldiers.SoldierCounts.end(),
			[](auto count)
			{
				return count <= 32u;
			}) ||
		soldierTotal < 1u || soldierTotal > 64u ||
		(!cardSoldiers && (logic.Soldiers.SoldierCounts != array<uint32_t, 3u>{1u, 1u, 1u} ||
						   logic.Soldiers.fSpawnRadiusMinM != 3.0 || logic.Soldiers.fSpawnRadiusMaxM != 6.0)))
	{
		outStatus = "Card soldier counts need 0..32 each / 1..64 total and an ordered 0..100 m spawn radius.";
		return false;
	}

	if (logic.Soldiers.iSoldierMaxHp > 2000000000u || logic.Soldiers.iSoldierDamage > 2000000000u ||
		(!cardSoldiers && (logic.Soldiers.iSoldierMaxHp || logic.Soldiers.iSoldierDamage)))
	{
		outStatus = "Card soldier HP/damage overrides require CARD_RAIN_SOLDIERS and 0..2000000000.";
		return false;
	}

	const bool_t hasTriggerValues =
		!logic.PlayerEffects.PlayerEntryEffectOccurrenceIds.empty() || hasPlayerEffectValues ||
		logic.Contact.bRearmOnExit || logic.Contact.bRepeatAfterKnockback ||
		(logic.Contact.iRepeatIntervalMs != 0u && !areaPulse) || logic.BossMovement.fBossChargeDistanceM != 0.0 ||
		hasContactValues || !logic.strTriggerKind.empty() || !logic.BossMovement.strHudMode.empty() ||
		!logic.Clones.strClonePatternId.empty() || !logic.Clones.ClockHours.empty() ||
		logic.Clones.fFaceCenterYawOffsetDegrees != 0.0 ||
		std::any_of(
			logic.BossMovement.TeleportPosition.begin(),
			logic.BossMovement.TeleportPosition.end(),
			[](double x)
			{
				return x != 0.0;
			});

	if (!std::isfinite(logic.Judgement.fNormalYawOffsetDegrees) ||
		std::abs(logic.Judgement.fNormalYawOffsetDegrees) > 360.0 ||
		!std::isfinite(logic.Clones.fFaceCenterYawOffsetDegrees) ||
		std::abs(logic.Clones.fFaceCenterYawOffsetDegrees) > 360.0)
	{
		outStatus = "Logic yaw offsets must be finite -360..360 degrees.";
		return false;
	}

	if (logic.strLogicType != "TRIGGER" && hasTriggerValues)
	{
		outStatus = "Non-trigger Logic carries trigger values: " + logic.strLogicId;
		return false;
	}

	if ("DURATION" == logic.strLogicType)
	{
		if (hasResultValues)
		{
			outStatus = "A DURATION Logic carries RESULT values: " + logic.strLogicId;
			return false;
		}

		// 판단 8. logic.strJudgementKind에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
		if (logic.strJudgementKind.empty())
		{
			if (hasDurationValues)
			{
				outStatus = "A DURATION Logic carries judgement values without a judgement kind: " + logic.strLogicId;
				return false;
			}

			return true;
		}

		if (!Is_JudgementKind(logic.strJudgementKind))
		{
			outStatus = "Unknown judgement kind on " + logic.strLogicId + ": " + logic.strJudgementKind;
			return false;
		}

		const string_view kind = logic.strJudgementKind;
		const bool_t chain = kind == "PATTERN_COMPLETION_COUNT";
		unordered_set<string> chainIds;

		if ((chain && (logic.PatternCompletion.PatternIds.empty() || logic.PatternCompletion.PatternIds.size() > 16u ||
					   logic.PatternCompletion.iCompletionCount < 1u ||
					   logic.PatternCompletion.iCompletionCount > logic.PatternCompletion.PatternIds.size() ||
					   !std::all_of(
						   logic.PatternCompletion.PatternIds.begin(),
						   logic.PatternCompletion.PatternIds.end(),
						   [&](const auto& id)
						   {
							   return Is_StableId(id) && chainIds.insert(id).second;
						   }))) ||
			(!chain && (!logic.PatternCompletion.PatternIds.empty() || logic.PatternCompletion.iCompletionCount)))
		{
			outStatus = "Pattern completion count requires 1..16 unique candidate IDs and count within the pool.";
			return false;
		}

		const bool_t roulette = "ROULETTE_CARD_MATCH" == kind;
		const bool_t gaze = "GAZE_REAL_BOSS" == kind;
		const bool_t pose = "POSE_INPUT" == kind;
		const bool_t stagger = "STAGGER_WINDOW" == kind;
		const bool bingoLines = "BINGO_COMPLETED_LINES" == kind;
		const bool invulnerabilityZone = "INVULNERABILITY_ZONE" == kind;
		const bool_t objectOverlap = "OBJECT_OVERLAP" == kind;

		if ((objectOverlap && (!Is_StableId(logic.Attachment.strTargetWorldInstanceId) ||
							   !std::isfinite(logic.Attachment.fTargetRadiusM) ||
							   logic.Attachment.fTargetRadiusM < .01 || logic.Attachment.fTargetRadiusM > 1000.0)) ||
			(!objectOverlap && logic.Attachment.fTargetRadiusM != 0.0))
		{
			outStatus = "OBJECT_OVERLAP needs a saved target instance and a radius of .01..1000 m.";
			return false;
		}

		const bool_t foreignValues =
			(!roulette &&
			 (0u != logic.Region.iSectorCount || !logic.Region.SectorSymbols.empty() ||
			  !logic.Region.RegionIds.empty() || 0.0 != logic.Region.fCenterX || 0.0 != logic.Region.fCenterZ ||
			  0.0 != logic.Region.fOuterRadiusM || !logic.Region.strWorldSequenceInstanceId.empty())) ||
			(!gaze && (0.0 != logic.Region.fHalfAngleDegrees || 0.0 != logic.Region.fMaxDistanceM)) ||
			(!pose && 0u != logic.Judgement.iPoseIndex) ||
			(!stagger &&
			 ((!bingoLines && !invulnerabilityZone && 0u != logic.Judgement.iThreshold) ||
			  0.0 != logic.Judgement.fShieldArcDegrees ||
			  (logic.Judgement.bEndsPatternOnSuccess && kind != "EXTERNAL_SIGNAL" && kind != "COUNTER_WINDOW") ||
			  logic.Judgement.fNormalYawOffsetDegrees != 0.0));

		if (foreignValues)
		{
			outStatus = "Logic carries values of another judgement kind: " + logic.strLogicId;
			return false;
		}

		if (roulette &&
			(logic.Region.iSectorCount != 0u || !logic.Region.SectorSymbols.empty() ||
			 !logic.Region.strWorldSequenceInstanceId.empty()) &&
			(logic.Region.iSectorCount < 2u || logic.Region.iSectorCount > 64u ||
			 logic.Region.SectorSymbols.size() != logic.Region.iSectorCount ||
			 !std::all_of(
				 logic.Region.SectorSymbols.begin(),
				 logic.Region.SectorSymbols.end(),
				 [](const string& symbol)
				 {
					 return Is_CardSymbol(symbol);
				 }) ||
			 logic.Region.fOuterRadiusM < 0.1 || logic.Region.fOuterRadiusM > 1000.0 ||
			 std::fabs(logic.Region.fCenterX) > 100000.0 || std::fabs(logic.Region.fCenterZ) > 100000.0 ||
			 !Is_StableId(logic.Region.strWorldSequenceInstanceId)))
		{
			outStatus =
				"Roulette Logic needs 2..64 card sectors, a centre, a radius and its world sequence instance: " +
				logic.strLogicId;
			return false;
		}

		if (roulette)
		{
			unordered_set<string> ids;

			if (logic.Region.RegionIds.size() > 8u || !std::all_of(
														  logic.Region.RegionIds.begin(),
														  logic.Region.RegionIds.end(),
														  [&](const auto& id)
														  {
															  return Is_StableId(id) && ids.insert(id).second;
														  }))
			{
				outStatus = "Roulette region references must be up to eight unique stable IDs: " + logic.strLogicId;
				return false;
			}
		}

		if (gaze && (logic.Region.fHalfAngleDegrees < 1.0 || logic.Region.fHalfAngleDegrees > 180.0 ||
					 logic.Region.fMaxDistanceM < 0.0 || logic.Region.fMaxDistanceM > 1000.0))
		{
			outStatus =
				"Gaze Logic needs a half angle of 1..180 degrees and a distance of 0..1000 m: " + logic.strLogicId;
			return false;
		}

		if (pose && logic.Judgement.iPoseIndex >= KOUKU_SAYDON_DANCE_POSE_COUNT)
		{
			outStatus = "Pose Logic needs a pose index of 0..3: " + logic.strLogicId;
			return false;
		}

		if (invulnerabilityZone && logic.Judgement.iThreshold > 4u)
		{
			outStatus = "Invulnerability zone exact player count must be 0..4 (0: unrestricted).";
			return false;
		}

		if (bingoLines && (logic.Judgement.iThreshold < 1u || logic.Judgement.iThreshold > 10u))
		{
			outStatus = "Bingo needs 1..10 completed red rows/columns.";
			return false;
		}

		if (stagger && (0u == logic.Judgement.iThreshold || logic.Judgement.fShieldArcDegrees < 0.0 ||
						logic.Judgement.fShieldArcDegrees > 360.0))
		{
			outStatus =
				"Stagger Logic needs a damage threshold and a shield arc of 0..360 degrees: " + logic.strLogicId;
			return false;
		}

		return true;
	}

	if ("RESULT" == logic.strLogicType)
	{
		if (hasDurationValues)
		{
			outStatus = "A RESULT Logic carries judgement values: " + logic.strLogicId;
			return false;
		}

		if (logic.strOutcomeKind.empty())
		{
			if (hasResultValues)
			{
				outStatus = "A RESULT Logic carries outcome values without an outcome kind: " + logic.strLogicId;
				return false;
			}

			return true;
		}

		if (!Is_OutcomeKind(logic.strOutcomeKind))
		{
			outStatus = "Unknown outcome kind on " + logic.strLogicId + ": " + logic.strOutcomeKind;
			return false;
		}

		const string_view kind = logic.strOutcomeKind;
		const bool_t capture = kind == "CAPTURE_PLAYER";

		if ((capture && (logic.Attachment.strAttachmentSlot != "BOSS_LEFT_HAND" ||
						 !std::all_of(
							 logic.Attachment.GripLocalOffset.begin(),
							 logic.Attachment.GripLocalOffset.end(),
							 [](double value)
							 {
								 return std::isfinite(value) && std::abs(value) <= 10.0;
							 }))) ||
			(!capture &&
			 (!logic.Attachment.strAttachmentSlot.empty() || logic.Attachment.GripLocalOffset != array<double, 3u>{})))
		{
			outStatus = "CAPTURE_PLAYER owns BOSS_LEFT_HAND and finite grip offsets of -10..10 m.";
			return false;
		}

		const bool_t percentKind = "MAX_HP_PERCENT_DAMAGE" == kind || "MADNESS_GAUGE_ADD_PERCENT" == kind;

		if ((kind == "FIXED_DAMAGE" &&
			 (logic.Outcome.iDamageAmount == 0u || logic.Outcome.iDamageAmount > 1000000000u)) ||
			(kind != "FIXED_DAMAGE" && logic.Outcome.iDamageAmount != 0u))
		{
			outStatus = "Only FIXED_DAMAGE takes damageAmount, in 1..1000000000 HP.";
			return false;
		}

		const bool_t followup = "FOLLOWUP_PATTERN" == kind;
		const bool_t worldMotion = "PLAY_WORLD_OBJECT_MOTION" == kind;

		if ((worldMotion && (!Is_StableId(logic.Attachment.strTargetWorldInstanceId) ||
							 !Is_StableId(logic.Attachment.strMotionInstanceId))) ||
			(!worldMotion &&
			 (!logic.Attachment.strTargetWorldInstanceId.empty() || !logic.Attachment.strMotionInstanceId.empty())))
		{
			outStatus =
				"A World Object motion outcome needs its target and saved motion instance IDs: " + logic.strLogicId;
			return false;
		}

		const bool contactMotion = kind == "PLAY_CONTACT_WORLD_OBJECT_MOTION";
		const bool completeWindow = kind == "COMPLETE_LOGIC_WINDOW";
		unordered_set<string> contactIds;

		if ((contactMotion && (logic.Contact.ContactMotions.empty() || logic.Contact.ContactMotions.size() > 64u ||
							   !std::all_of(
								   logic.Contact.ContactMotions.begin(),
								   logic.Contact.ContactMotions.end(),
								   [&](const auto& row)
								   {
									   return Is_StableId(row.strTargetWorldOccurrenceId) &&
											  Is_StableId(row.strMotionInstanceId) &&
											  contactIds.insert(row.strTargetWorldOccurrenceId).second;
								   }))) ||
			(!contactMotion && !logic.Contact.ContactMotions.empty()))
		{
			outStatus = "Contact motion Result needs 1..64 unique target placement to saved motion mappings.";
			return false;
		}

		if ((completeWindow && (!Is_StableId(logic.BossMovement.strTargetLogicOccurrenceId) ||
								(!logic.Contact.strContactTargetWorldOccurrenceId.empty() &&
								 !Is_StableId(logic.Contact.strContactTargetWorldOccurrenceId)))) ||
			(!completeWindow && (!logic.BossMovement.strTargetLogicOccurrenceId.empty() ||
								 !logic.Contact.strContactTargetWorldOccurrenceId.empty())))
		{
			outStatus = "Complete window Result needs a target Logic window and an optional contact target placement.";
			return false;
		}

		if (logic.Outcome.iPercent > 100u || ("MAX_HP_PERCENT_DAMAGE" == kind && 0u == logic.Outcome.iPercent) ||
			(!percentKind && 0u != logic.Outcome.iPercent))
		{
			outStatus =
				"HP damage needs 1..100 percent; madness takes 0..100 (zero suppresses automatic gain); other outcomes take none: " +
				logic.strLogicId;
			return false;
		}

		if (("CLOWN_TRANSFORM" != kind && "FEAR" != kind && "PLAYER_INVULNERABILITY" != kind &&
			 0u != logic.Outcome.iDurationMs) ||
			logic.Outcome.iDurationMs > MAX_TIME_MS)
		{
			outStatus = "Only clown transform, fear and player invulnerability take a duration: " + logic.strLogicId;
			return false;
		}

		if (kind == "PLAYER_INVULNERABILITY" && logic.Outcome.iDurationMs == 0u)
		{
			outStatus = "Player invulnerability requires durationMs 1..600000.";
			return false;
		}

		if (logic.Outcome.iMarioEntryStage > 4u || ("MARIO_ENTER" != kind && logic.Outcome.iMarioEntryStage != 0u))
		{
			outStatus = "Only MARIO_ENTER takes a Mario stage of 0..4: " + logic.strLogicId;
			return false;
		}

		if ((kind == "FEAR" &&
			 (logic.Outcome.iDurationMs == 0u || logic.Outcome.iEffectDelayMs >= logic.Outcome.iDurationMs ||
			  (!logic.Outcome.strSceneProfileId.empty() && !Is_StableId(logic.Outcome.strSceneProfileId)) ||
			  (!logic.Outcome.strEffectResourceId.empty() && !Is_StableId(logic.Outcome.strEffectResourceId)) ||
			  (!logic.Outcome.strLightResourceId.empty() && !Is_StableId(logic.Outcome.strLightResourceId)) ||
			  (!logic.Outcome.strSoundResourceId.empty() && !Is_StableId(logic.Outcome.strSoundResourceId)) ||
			  (logic.Outcome.strEffectResourceId.empty() && logic.Outcome.iEffectDelayMs != 0u))) ||
			(kind != "FEAR" &&
			 (!logic.Outcome.strSceneProfileId.empty() || !logic.Outcome.strEffectResourceId.empty() ||
			  !logic.Outcome.strLightResourceId.empty() || !logic.Outcome.strSoundResourceId.empty() ||
			  logic.Outcome.iEffectDelayMs != 0u)))
		{
			outStatus =
				"FEAR requires a duration and valid optional Scene Profile/Effect/Light/Sound references and delay.";
			return false;
		}

		if ((kind != "MARIO_ENTER" && followup != !logic.Outcome.strFollowupPatternId.empty()) ||
			(!logic.Outcome.strFollowupPatternId.empty() && !Is_StableId(logic.Outcome.strFollowupPatternId)))
		{
			outStatus = "A follow-up outcome names exactly one Pattern: " + logic.strLogicId;
			return false;
		}

		return true;
	}

	if (hasDurationValues || hasResultValues)
	{
		outStatus = "A TRIGGER Logic carries duration/result values: " + logic.strLogicId;
		return false;
	}

	if (logic.strTriggerKind.empty())
	{
		if (hasTriggerValues)
		{
			outStatus = "Trigger values need a triggerKind.";
			return false;
		}
	}
	else if (logic.strTriggerKind == "PURSUIT_PROJECTILES")
	{
		if (logic.Tracking.iSpawnIntervalMs != 0u || hasPlayerEffectValues || hasContactValues ||
			logic.Contact.bRearmOnExit || logic.Contact.bRepeatAfterKnockback ||
			logic.Contact.iRepeatIntervalMs != 0u || logic.BossMovement.fBossChargeDistanceM != 0.0 ||
			!logic.BossMovement.strHudMode.empty() || !logic.Clones.strClonePatternId.empty() ||
			!logic.Clones.ClockHours.empty() || logic.Clones.fFaceCenterYawOffsetDegrees != 0.0 ||
			logic.BossMovement.TeleportPosition != array<double, 3>{})
		{
			outStatus = "PURSUIT_PROJECTILES Trigger spawns once and carries only projectile values.";
			return false;
		}
	}
	else if (stagePlayers)
	{
		unordered_set<string> ids;

		if (logic.PlayerEffects.PlayerEntryEffectOccurrenceIds.empty() ||
			logic.PlayerEffects.PlayerEntryEffectOccurrenceIds.size() > 4u ||
			!std::all_of(
				logic.PlayerEffects.PlayerEntryEffectOccurrenceIds.begin(),
				logic.PlayerEffects.PlayerEntryEffectOccurrenceIds.end(),
				[&](const auto& id)
				{
					return Is_StableId(id) && ids.insert(id).second;
				}) ||
			hasPlayerEffectValues || hasContactValues || logic.Contact.bRearmOnExit ||
			logic.Contact.bRepeatAfterKnockback || logic.Contact.iRepeatIntervalMs != 0u ||
			logic.BossMovement.fBossChargeDistanceM != 0.0 || !logic.BossMovement.strHudMode.empty() ||
			!logic.Clones.strClonePatternId.empty() || !logic.Clones.ClockHours.empty() ||
			logic.Clones.fFaceCenterYawOffsetDegrees != 0.0 ||
			logic.BossMovement.TeleportPosition != array<double, 3>{})
		{
			outStatus = "CARD_MAZE_STAGE_PLAYERS needs only 1..4 unique player entry Effect occurrence IDs.";
			return false;
		}
	}
	else if (
		logic.strTriggerKind == "ANIMATION_BLEND" || logic.strTriggerKind == "ROOM_PLAYER_ARRIVAL" ||
		logic.strTriggerKind == "BOSS_TRACK_TARGET" || logic.strTriggerKind == "BOSS_RANDOM_TARGET" ||
		logic.strTriggerKind == "BINGO_DETONATION")
	{
		if (hasPlayerEffectValues || hasContactValues || logic.Contact.bRearmOnExit ||
			logic.Contact.bRepeatAfterKnockback || logic.Contact.iRepeatIntervalMs != 0u ||
			logic.BossMovement.fBossChargeDistanceM != 0.0 || !logic.BossMovement.strHudMode.empty() ||
			!logic.Clones.strClonePatternId.empty() || !logic.Clones.ClockHours.empty() ||
			logic.Clones.fFaceCenterYawOffsetDegrees != 0.0 ||
			logic.BossMovement.TeleportPosition != array<double, 3>{})
		{
			outStatus = "This Trigger carries only its triggerKind; its Logic box owns the values.";
			return false;
		}
	}
	else if (airborne)
	{
		const auto& phase = logic.Airborne.strAirbornePhase;

		// 예외 1. 알비온 공중 단계 종류와 대상 선택 정책이 일치해야 한다. SELECT_PLAYER만 선택 그룹을 가질 수 있고
		// JUMP·APPEAR_PLAYER만 양의 높이를, JUMP만 지속 ms를 가질 수 있다.
		// 예외 2. CENTER만 유한한 범위 안의 이동 좌표를 사용한다. 다른 단계의 좌표나 플레이어 효과·접촉·돌진·HUD·분신
		// 설정이 섞이면 이 공중 단계로 승인하지 않는다.
		if ((phase != "SELECT_PLAYER" && phase != "JUMP" && phase != "APPEAR_PLAYER" && phase != "DISAPPEAR" &&
			 phase != "CENTER" && phase != "SLAM") ||
			!std::isfinite(logic.Airborne.fAirborneHeightM) || logic.Airborne.fAirborneHeightM < 0.0 ||
			logic.Airborne.fAirborneHeightM > 100000.0 || logic.Airborne.iAirborneDurationMs > MAX_TIME_MS ||
			(logic.Airborne.strAirborneTargetPositionPolicy != "APPEAR" &&
			 logic.Airborne.strAirborneTargetPositionPolicy != "SELECT") ||
			(phase != "SELECT_PLAYER" && (logic.Airborne.strAirborneTargetPositionPolicy != "APPEAR" ||
										  !logic.SelectedFlight.strSelectedEffectGroupId.empty())) ||
			(!logic.SelectedFlight.strSelectedEffectGroupId.empty() &&
			 (logic.Airborne.strAirborneTargetPositionPolicy != "SELECT" ||
			  !Is_StableId(logic.SelectedFlight.strSelectedEffectGroupId))) ||
			(phase == "JUMP" && logic.Airborne.fAirborneHeightM <= 0.0) ||
			(phase == "APPEAR_PLAYER" && logic.Airborne.fAirborneHeightM <= 0.0) ||
			(phase != "JUMP" && logic.Airborne.iAirborneDurationMs != 0u) ||
			(phase != "JUMP" && phase != "APPEAR_PLAYER" && logic.Airborne.fAirborneHeightM != 0.0) ||
			!std::all_of(
				logic.BossMovement.TeleportPosition.begin(),
				logic.BossMovement.TeleportPosition.end(),
				[](double v)
				{
					return std::isfinite(v) && std::abs(v) <= 100000.0;
				}) ||
			(phase != "CENTER" && logic.BossMovement.TeleportPosition != array<double, 3>{}) || hasPlayerEffectValues ||
			hasContactValues || logic.Contact.bRearmOnExit || logic.Contact.bRepeatAfterKnockback ||
			logic.Contact.iRepeatIntervalMs != 0u || logic.BossMovement.fBossChargeDistanceM != 0.0 ||
			!logic.BossMovement.strHudMode.empty() || !logic.Clones.strClonePatternId.empty() ||
			!logic.Clones.ClockHours.empty() || logic.Clones.fFaceCenterYawOffsetDegrees != 0.0)
		{
			outStatus =
				"ALBION_AIRBORNE needs a valid phase, phase-specific height/duration, and CENTER-only finite XYZ.";
			return false;
		}
	}
	else if (logic.strTriggerKind == "ALBION_BLUE_CIRCLE")
	{
		if (logic.PlayerEffects.iCountPerPlayer < 1u || logic.PlayerEffects.iCountPerPlayer > 8u ||
			!std::isfinite(logic.PlayerEffects.fPlayerEffectRadiusM) ||
			logic.PlayerEffects.fPlayerEffectRadiusM < 0.0 || logic.PlayerEffects.fPlayerEffectRadiusM > 20.0 ||
			((logic.PlayerEffects.iCountPerPlayer == 1u) != (logic.PlayerEffects.fPlayerEffectRadiusM == 0.0)) ||
			logic.PlayerEffects.iEffectLifetimeMs < 1u || logic.PlayerEffects.iEffectLifetimeMs > MAX_TIME_MS ||
			!logic.BossMovement.strHudMode.empty() || !logic.Clones.strClonePatternId.empty() ||
			!logic.Clones.ClockHours.empty() || logic.Clones.fFaceCenterYawOffsetDegrees != 0.0 ||
			logic.BossMovement.TeleportPosition != array<double, 3>{})
		{
			outStatus =
				"Albion needs 1..8 per player, radius 0 for one or (0,20] for a ring, and effect lifetime 1..600000 ms.";
			return false;
		}

		if (logic.PlayerEffects.iArenaRandomCount > 32u || !std::isfinite(logic.PlayerEffects.fArenaRandomRadiusM) ||
			logic.PlayerEffects.fArenaRandomRadiusM < 0.0 || logic.PlayerEffects.fArenaRandomRadiusM > 100.0 ||
			!std::isfinite(logic.PlayerEffects.fArenaHeightToleranceM) ||
			logic.PlayerEffects.fArenaHeightToleranceM < 0.0 || logic.PlayerEffects.fArenaHeightToleranceM > 10.0 ||
			!std::isfinite(logic.PlayerEffects.fArenaMinimumSpacingM) ||
			logic.PlayerEffects.fArenaMinimumSpacingM < 0.0 || logic.PlayerEffects.fArenaMinimumSpacingM > 20.0 ||
			(logic.PlayerEffects.iArenaRandomCount == 0u &&
			 (logic.PlayerEffects.fArenaRandomRadiusM != 0.0 || logic.PlayerEffects.fArenaHeightToleranceM != 0.0 ||
			  logic.PlayerEffects.fArenaMinimumSpacingM != 0.0)) ||
			(logic.PlayerEffects.iArenaRandomCount > 0u &&
			 (logic.PlayerEffects.fArenaRandomRadiusM <= 0.0 || logic.PlayerEffects.fArenaHeightToleranceM <= 0.0 ||
			  logic.PlayerEffects.fArenaMinimumSpacingM <= 0.0)) ||
			(logic.PlayerEffects.bRandomPlayerOnly &&
			 (logic.PlayerEffects.iCountPerPlayer != 1u || logic.PlayerEffects.fPlayerEffectRadiusM != 0.0)))
		{
			outStatus =
				"Albion accepts 0..32 arena circles; enabled placement needs radius (0,100], height tolerance (0,10] and spacing (0,20] m. Disabled placement uses zeros. One random player requires one circle at that player's position.";
			return false;
		}
	}
	else if (logic.strTriggerKind == "OBJECT_CONTACT")
	{
		unordered_set<string> ids;

		if (logic.BossMovement.TargetWorldOccurrenceIds.empty() ||
			logic.BossMovement.TargetWorldOccurrenceIds.size() > 64u ||
			!std::all_of(
				logic.BossMovement.TargetWorldOccurrenceIds.begin(),
				logic.BossMovement.TargetWorldOccurrenceIds.end(),
				[&](const auto& id)
				{
					return Is_StableId(id) && ids.insert(id).second;
				}) ||
			!std::isfinite(logic.Attachment.fTargetRadiusM) || logic.Attachment.fTargetRadiusM < .01 ||
			logic.Attachment.fTargetRadiusM > 1000.0 ||
			(!logic.Contact.strContactGroupId.empty() && !Is_StableId(logic.Contact.strContactGroupId)) ||
			logic.Contact.iContactPriority > 1000u || !logic.BossMovement.strHudMode.empty() ||
			!logic.Clones.strClonePatternId.empty() || !logic.Clones.ClockHours.empty() ||
			logic.Clones.fFaceCenterYawOffsetDegrees != 0.0 ||
			std::any_of(
				logic.BossMovement.TeleportPosition.begin(),
				logic.BossMovement.TeleportPosition.end(),
				[](double x)
				{
					return x != 0.0;
				}))
		{
			outStatus = "OBJECT_CONTACT needs 1..64 unique WORLD placements, radius .01..1000 and priority 0..1000.";
			return false;
		}
	}
	else if (logic.strTriggerKind == "ENTER_AREA")
	{
		if (!logic.BossMovement.strHudMode.empty() || !logic.Clones.strClonePatternId.empty() ||
			!logic.Clones.ClockHours.empty() || logic.Clones.fFaceCenterYawOffsetDegrees != 0.0 ||
			std::any_of(
				logic.BossMovement.TeleportPosition.begin(),
				logic.BossMovement.TeleportPosition.end(),
				[](double x)
				{
					return x != 0.0;
				}))
		{
			outStatus = "ENTER_AREA geometry belongs to its linked Collider occurrence.";
			return false;
		}
	}
	else if (
		logic.strTriggerKind == "CARD_RAIN_SOLDIERS" || logic.strTriggerKind == "CARD_MAZE_HIDE_NEXT" ||
		logic.strTriggerKind == "CARD_MAZE_ENTER" ||
		((logic.strTriggerKind == "BOSS_TELEPORT_XZ" || logic.strTriggerKind == "BOSS_TELEPORT_GROUNDED") ||
		 logic.strTriggerKind == "BOSS_TELEPORT_FACE_CENTER" || logic.strTriggerKind == "MARIO_PHASE2_PLAYERS"))
	{
		if (!logic.BossMovement.strHudMode.empty() || !logic.Clones.strClonePatternId.empty() ||
			!logic.Clones.ClockHours.empty() || logic.Clones.fFaceCenterYawOffsetDegrees != 0.0 ||
			!std::all_of(
				logic.BossMovement.TeleportPosition.begin(),
				logic.BossMovement.TeleportPosition.end(),
				[](double x)
				{
					return std::isfinite(x) && std::abs(x) <= 100000.0;
				}) ||
			((logic.strTriggerKind == "CARD_MAZE_HIDE_NEXT" || logic.strTriggerKind == "CARD_RAIN_SOLDIERS") &&
			 std::any_of(
				 logic.BossMovement.TeleportPosition.begin(),
				 logic.BossMovement.TeleportPosition.end(),
				 [](double x)
				 {
					 return x != 0.0;
				 })))
		{
			outStatus =
				"Hide has no values; maze entry and boss XZ teleport accept only finite bounded teleportPosition.";
			return false;
		}
	}
	else if (logic.strTriggerKind == "HUD_ENTER")
	{
		const auto& mode = logic.BossMovement.strHudMode;

		if ((mode != "NONE" && mode != "POLYMORPH" && mode != "MARIO" && mode != "DANCE" && mode != "MAZE") ||
			!logic.Clones.strClonePatternId.empty() || !logic.Clones.ClockHours.empty() ||
			logic.Clones.fFaceCenterYawOffsetDegrees != 0.0 ||
			std::any_of(
				logic.BossMovement.TeleportPosition.begin(),
				logic.BossMovement.TeleportPosition.end(),
				[](double x)
				{
					return x != 0.0;
				}))
		{
			outStatus = "HUD_ENTER has invalid or foreign values.";
			return false;
		}
	}
	else if (logic.strTriggerKind == "REAL_GAZE_TELEPORT")
	{
		unordered_set<uint32_t> hours;

		if (!logic.BossMovement.strHudMode.empty() || !Is_StableId(logic.Clones.strClonePatternId) ||
			logic.Clones.ClockHours.size() != 3u ||
			!std::all_of(
				logic.BossMovement.TeleportPosition.begin(),
				logic.BossMovement.TeleportPosition.end(),
				[](double x)
				{
					return std::isfinite(x) && std::abs(x) <= 100000.0;
				}))
		{
			outStatus = "Real Saydon teleport needs a position and three clone clock positions.";
			return false;
		}

		for (auto hour : logic.Clones.ClockHours)
		{
			if (hour < 1u || hour > 12u || hour == 1u || !hours.insert(hour).second)
			{
				outStatus = "Clone clock positions must be unique and exclude 1 o'clock.";
				return false;
			}
		}
	}
	else
	{
		outStatus = "Unknown trigger kind: " + logic.strTriggerKind;
		return false;
	}

	return true;
}

// 프로필 조회는 고정 테이블의 원소를 차용한다. 알 수 없는 ID이면 nullptr를 반환한다.
// 대표 호출 위치 · CKoukuSaydonCompositionDocument::Is_KnownProfile
const ACTION_PROFILE_CONTRACT* Find_Profile(const string_view profileId)
{
	const auto found = std::find_if(
		ACTION_PROFILES.begin(),
		ACTION_PROFILES.end(),
		[profileId](const ACTION_PROFILE_CONTRACT& profile)
		{
			return profileId == profile.pProfileId;
		});

	return found == ACTION_PROFILES.end() ? nullptr : &*found;
}

// 대표 호출 위치 · CKoukuSaydonCompositionDocument::Save_Atomic
// staged의 값을 출력 참조 outText로 옮긴다.
bool_t Read_Raw(
	const std::filesystem::path& path,
	const std::uintmax_t maximumBytes,
	string& outText,
	string& outStatus,
	const string_view label)
{
	// 판단 1. Reload와 Save 검증이 제한 크기 안의 파일을 임시 버퍼로 읽는다. 읽기 성공 뒤에만 outText를
	// 교체한다.
	error_code error;
	const std::uintmax_t size = std::filesystem::file_size(path, error);

	if (path.empty() || error || size > maximumBytes)
	{
		outStatus = string(label) + " is missing or exceeds its bounded size: " + path.string();
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		outStatus = string(label) + " could not be opened: " + path.string();
		return false;
	}

	string staged{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};

	if (input.bad() || staged.size() != size)
	{
		outStatus = string(label) + " could not be read completely: " + path.string();
		return false;
	}

	outText = std::move(staged);

	return true;
}

// 허용된 파일 이름과 점 경로 요소를 검사한다. 프로젝트 루트 내부 여부까지 판정하는 함수는 아니다.
// 대표 호출 위치 · CKoukuSaydonCompositionDocument::Reload_FromPath
bool_t Is_ExpectedCompositionPath(const std::filesystem::path& path)
{
	if (path.empty() || (path.filename() != L"KoukuSaydonComposition.json" &&
						 path.filename() != L"KoukuSaydonSequenceComposition.json"))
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

// 일반 Composition과 Sequence Composition의 파일 이름이 문서 identity와 맞는지 확인한다.
// 대표 호출 위치 · CKoukuSaydonCompositionDocument::Save_Atomic
bool_t Matches_CompositionPath(
	const std::filesystem::path& path, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, string& outStatus)
{
	const auto expectedId =
		path.filename() == L"KoukuSaydonSequenceComposition.json" ? SEQUENCE_COMPOSITION_ID : COMPOSITION_ID;

	if (!Is_ExpectedCompositionPath(path) || document.strCompositionId != expectedId)
	{
		outStatus = "Composition identity does not match its Action or Sequence authoring path.";
		return false;
	}

	return true;
}

// 각 축이 유한하고 주어진 절댓값 한계 안에 있는지 확인한다.
// 보충 설명(현재 코드): 절댓값을 취하지 않고 각 축의 유한 여부와
// minimum 이상·maximum 이하를 검사한다. 호출자가 양수 하한을 줄 수도 있다.
// 대표 호출 위치 · KoukuCompositionValidation::Validate_Shape (value에 world.AnchorPosition 전달)
bool_t Valid_PresentationVector(const array<double, 3u>& value, const double minimum, const double maximum)
{
	return std::all_of(
		value.begin(),
		value.end(),
		[=](const double number)
		{
			return std::isfinite(number) && number >= minimum && number <= maximum;
		});
}

// 키가 없으면 양 끝점 보간을 허용한다. 키가 있으면 개수, 시각 순서와 이동 구간의 양 끝 일치를 검사한다.
bool Valid_BossMotionKeys(const KOUKU_SAYDON_BOSS_MOTION& motion)
{
	// 판단 1. motion.Keys에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (motion.Keys.empty())
	{
		return true;
	}

	if (motion.Keys.size() < 2u || motion.Keys.size() > 512u || motion.Keys.front().iTimeMs != motion.iStartMs ||
		motion.Keys.back().iTimeMs != motion.iEndMs || motion.Keys.front().Position != motion.StartPosition ||
		motion.Keys.back().Position != motion.EndPosition)
	{
		return false;
	}

	for (size_t i = 0u; i < motion.Keys.size(); ++i)
	{
		if (!Valid_PresentationVector(motion.Keys[i].Position, -100000.0, 100000.0) ||
			(i && motion.Keys[i].iTimeMs <= motion.Keys[i - 1u].iTimeMs))
		{
			return false;
		}
	}

	return true;
}

// 폴더 identity와 관문, 선택 timeline 패턴 연결을 검사한다. 이미 격리된 오류 행은 보존을 위해 통과시킨다.
bool_t Validate_Folder(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_FOLDER& folder, string& status)
{
	if (!folder.strLoadError.empty())
	{
		DATA_JSON_VALUE preserved;

		return Is_StableId(folder.strFolderId) && !folder.strPreservedJson.empty() &&
			   CDataJson::Parse(folder.strPreservedJson, preserved, status);
	}

	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableId(folder.strFolderId) ||
		!Try_ParseGeneratedOrdinal(folder.strFolderId, "koukusaydon.folder.", document.iNextFolderOrdinal) ||
		!CKoukuSaydonCompositionDocument::Is_KnownGate(folder.strGateId) || !Is_DisplayName(folder.strDisplayName))
	{
		status = "Invalid folder identity, Gate or display name: " + folder.strFolderId;
		return false;
	}

	if (!folder.strTimelinePatternId.empty())
	{
		const auto target = std::find_if(
			document.Patterns.begin(),
			document.Patterns.end(),
			[&](const auto& row)
			{
				return row.strPatternId == folder.strTimelinePatternId;
			});

		if (!Is_StableId(folder.strTimelinePatternId) || target == document.Patterns.end() ||
			target->strGateId != folder.strGateId || target->strFolderId != folder.strFolderId)
		{
			status = "Parent timeline requires a same-folder, same-Gate Pattern: " + folder.strFolderId;
			return false;
		}
	}

	return true;
}

// 정상 패턴의 선택 폴더가 존재하며 같은 관문인지 검사한다. 오류 행과 폴더 미지정은 보존한다.
bool_t Validate_PatternFolder(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, string& status)
{
	if (!pattern.strLoadError.empty() || pattern.strFolderId.empty())
	{
		return true;
	}

	const auto folder = std::find_if(
		document.Folders.begin(),
		document.Folders.end(),
		[&](const auto& row)
		{
			return row.strFolderId == pattern.strFolderId;
		});

	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableId(pattern.strFolderId) || folder == document.Folders.end() || !folder->strLoadError.empty() ||
		folder->strGateId != pattern.strGateId)
	{
		status = "Pattern " + pattern.strPatternId + " requires a valid same-Gate Parent: " + pattern.strFolderId;
		return false;
	}

	return true;
}

// 대표 호출 위치 · KoukuCompositionValidation::Validate_RealGazeSummons
uint64_t Pattern_Lifetime(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	// 판단 1. 명시한 패턴 길이를 우선하고 없으면 단계 길이를 합한다. 중간 합은 uint64_t로 계산한다.
	if (pattern.iDurationMs)
	{
		return pattern.iDurationMs;
	}

	uint64_t duration = 0u;

	for (const auto& stage : pattern.Stages)
	{
		duration += stage.iDurationMs;
	}

	return duration;
}

// 재사용 소환 정책만 검사한다. 생성 시각과 수명 및 개별 자식 연결은 occurrence 검증에서 확인한다.
bool_t Validate_SummonPolicy(const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION& summon, string& status)
{
	const bool cross = summon.strSummonKind == "CROSS_DIRECTION_CLONES";
	const bool gaze = summon.strSummonKind == "REAL_GAZE_CLONES";

	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if ((gaze && !Is_StableId(summon.strSourceLogicId)) ||
		(!gaze && (!summon.strSourceLogicId.empty() || summon.bRandomRealSlot)))
	{
		status =
			"Real gaze Summon requires a source Logic ID; its random slot option belongs only to REAL_GAZE_CLONES.";
		return false;
	}

	unordered_set<string> ids;

	if ((!summon.strSummonKind.empty() && !cross && !gaze) ||
		(cross && (summon.DirectionPatternIds.size() != 4u || !Is_StableId(summon.strCloneEndStageId) ||
				   !std::all_of(
					   summon.DirectionPatternIds.begin(),
					   summon.DirectionPatternIds.end(),
					   [&](const auto& id)
					   {
						   return Is_StableId(id) && ids.insert(id).second;
					   }))) ||
		(!summon.strRealPatternId.empty() &&
		 (!cross ||
		  std::find(summon.DirectionPatternIds.begin(), summon.DirectionPatternIds.end(), summon.strRealPatternId) ==
			  summon.DirectionPatternIds.end())) ||
		(!cross && (!summon.DirectionPatternIds.empty() || !summon.strCloneEndStageId.empty())))
	{
		status = "Cross direction Summon needs four unique Pattern IDs and a clone end Stage ID: " + summon.strSummonId;
		return false;
	}

	return true;
}

// typed Summon 또는 이전 Logic 연결에서 방향별 자식 실행 구간을 만든다. 성공한 임시 목록만 출력에 교체한다.
// 대표 호출 위치 · KoukuCompositionValidation::Validate_CrossDirectionWindows
// staged의 값을 출력 참조 windows로 옮긴다.
bool_t Resolve_CrossDirectionWindows(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	vector<KOUKU_SAYDON_COMPOSITION_CROSS_DIRECTION_WINDOW>& windows,
	string& status)
{
	vector<KOUKU_SAYDON_COMPOSITION_CROSS_DIRECTION_WINDOW> staged;
	const auto findSummon = [&](const string& id)
	{
		return std::find_if(
			document.Summons.begin(),
			document.Summons.end(),
			[&](const auto& row)
			{
				return row.strSummonId == id;
			});
	};

	// typed Summon 정의가 방향 분할 종류이면 배치의 시각과 방향 ID를 지역 목록에 옮긴다.
	// 같은 Summon이 독립 PatternSpawns까지 가지는 조합은 거절한다.
	// 판단 1. staged에 넣을 값은 pattern.SummonOccurrences의 각 항목에서 가져온다.
	for (const auto& box : pattern.SummonOccurrences)
	{
		const auto summon = findSummon(box.strSummonId);

		// 판단 1-1. document.Summons의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (summon == document.Summons.end())
		{
			status = "Summon definition is missing: " + box.strSummonId;
			return false;
		}

		if (!Validate_SummonPolicy(*summon, status))
		{
			return false;
		}

		if (summon->strSummonKind != "CROSS_DIRECTION_CLONES")
		{
			continue;
		}

		if (!box.PatternSpawns.empty())
		{
			status = "A cross direction Summon cannot also own independent Pattern spawns: " + box.strOccurrenceId;
			return false;
		}

		staged.push_back(
			{box.strOccurrenceId,
			 box.iStartMs,
			 box.iDurationMs,
			 summon->DirectionPatternIds,
			 summon->strCloneEndStageId,
			 summon->strRealPatternId});
	}

	// 판단 2. 이전 Logic 경로는 활성 box만 받는다. 연결한 이름의 Summon이 같은 시각에 시작하고
	// Logic 수명을 덮어야 하며 typed Summon과 제어가 겹치는 조합은 거절한다.
	for (const auto& box : pattern.LogicOccurrences)
	{
		if (!box.bEnabled)
		{
			continue;
		}

		const auto logic = std::find_if(
			document.Logics.begin(),
			document.Logics.end(),
			[&](const auto& row)
			{
				return row.strLogicId == box.strLogicId;
			});

		// 판단 2-1. document.Logics의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (logic == document.Logics.end() || logic->strJudgementKind != "CROSS_DIRECTION_CLONES")
		{
			continue;
		}

		if (!Validate_LogicDefinitionValues(*logic, status))
		{
			return false;
		}

		const auto summon = std::find_if(
			pattern.SummonOccurrences.begin(),
			pattern.SummonOccurrences.end(),
			[&](const auto& row)
			{
				return row.strOccurrenceId == logic->PatternCompletion.strSummonOccurrenceId;
			});

		if (summon == pattern.SummonOccurrences.end() || !summon->PatternSpawns.empty() ||
			summon->iStartMs != box.iStartMs ||
			uint64_t(summon->iStartMs) + summon->iDurationMs < uint64_t(box.iStartMs) + box.iDurationMs)
		{
			status = "Cross direction Logic needs a matching named Summon covering its duration.";
			return false;
		}

		const auto definition = findSummon(summon->strSummonId);

		if (definition == document.Summons.end() || !definition->strSummonKind.empty())
		{
			status = "Cross direction Logic cannot also control a typed Summon.";
			return false;
		}

		staged.push_back(
			{box.strOccurrenceId,
			 box.iStartMs,
			 box.iDurationMs,
			 logic->Clones.DirectionPatternIds,
			 logic->Clones.strCloneEndStageId});
	}

	// typed 목록 다음 Logic 목록의 수집 순서를 유지한다. 전체 해석이 성공한 뒤만 출력 목록을 교체한다.
	windows = std::move(staged);

	return true;
}

// 방향별 소환이 사용할 자식, 종료 단계와 보스 소유 구간을 검사한다. 부모와 다른 이동 소유자의 충돌도 거절한다.
// 대표 호출 위치 · KoukuCompositionValidation::Validate_PatternChildren
bool_t Validate_CrossDirectionWindows(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, string& status)
{
	const auto fail = [&](const string& reason)
	{
		status = "Cross direction Summon/Logic in " + pattern.strPatternId + ": " + reason;
		return false;
	};
	const auto findLogic = [&](const string& id) -> const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION*
	{
		const auto row = std::find_if(
			document.Logics.begin(),
			document.Logics.end(),
			[&](const auto& value)
			{
				return value.strLogicId == id;
			});

		return row == document.Logics.end() ? nullptr : &*row;
	};
	vector<KOUKU_SAYDON_COMPOSITION_CROSS_DIRECTION_WINDOW> resolved;

	// 판단 1. Pattern_Lifetime도 pattern를 사용하므로 먼저 Resolve_CrossDirectionWindows의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!Resolve_CrossDirectionWindows(document, pattern, resolved, status))
	{
		return false;
	}

	// 해석된 각 구간과 자식을 검증한다. 절대 BossMotion이 있으면 시간상 비겹침 여부와 무관하게 거절한다.
	vector<pair<uint64_t, uint64_t>> windows;

	// 판단 2. resolved에서 id에 대응하는 항목을 찾기 위해 box를 하나씩 대조한다.
	for (const auto& box : resolved)
	{
		const uint64_t end = uint64_t(box.iStartMs) + box.iDurationMs;

		if (!box.iDurationMs || end > Pattern_Lifetime(pattern) || pattern.BossMotion)
		{
			return fail("its window must fit the Parent and cannot share absolute Boss Motion.");
		}

		// 판단 2-1. box.DirectionPatternIds에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
		for (const auto& id : box.DirectionPatternIds)
		{
			const auto child = std::find_if(
				document.Patterns.begin(),
				document.Patterns.end(),
				[&](const auto& row)
				{
					return row.strPatternId == id;
				});

			if (child == document.Patterns.end() || !child->strLoadError.empty() || id == pattern.strPatternId ||
				child->strGateId != pattern.strGateId || child->strActorProfileId != pattern.strActorProfileId ||
				child->strTargetBossPlacementId != pattern.strTargetBossPlacementId ||
				child->strCategory != "MECHANIC" || !child->PatternOccurrences.empty() ||
				!child->SummonOccurrences.empty() || !child->WorldOccurrences.empty() ||
				!child->SceneProfileOccurrences.empty() || child->BossMotion || child->bResetBossToSpawn ||
				child->ResetBossYawDegrees || child->bEnterCombatOnFinish ||
				std::any_of(
					document.Folders.begin(),
					document.Folders.end(),
					[&](const auto& folder)
					{
						return folder.strTimelinePatternId == id;
					}))
			{
				return fail(
					"each direction must be a leaf animation/effect Pattern for the same actor, Gate and boss: " + id);
			}

			if (!child->iDurationMs || Pattern_Lifetime(*child) > box.iDurationMs)
			{
				return fail("each direction needs an explicit Duration within the Summon/Logic window: " + id);
			}

			// clone 종료 stage는 마지막보다 앞에 있고 애니메이션을 가져야 한다. 자식의 retarget은
			// 모든 stage에서 금지하며 허용 Logic과 표현 종류는 별도 검사한다.
			const auto cutoff = std::find_if(
				child->Stages.begin(),
				child->Stages.end(),
				[&](const auto& stage)
				{
					return stage.strStageId == box.strCloneEndStageId;
				});

			if (cutoff == child->Stages.end() || std::next(cutoff) == child->Stages.end() ||
				cutoff->AnimationOccurrences.empty() ||
				std::any_of(
					child->Stages.begin(),
					child->Stages.end(),
					[](const auto& stage)
					{
						return stage.bRetargetOnEnter;
					}))
			{
				return fail("each direction needs the clone end Stage and cannot retarget: " + id);
			}

			// 판단 2-1-1. std::find_if도 document를 사용하므로 먼저 Validate_CrossDirectionChildLogic의 결과를 확인한다. 이 경우에는
			// false를 반환한다.
			if (!CKoukuSaydonCompositionDocument::Validate_CrossDirectionChildLogic(document, *child, status))
			{
				return false;
			}

			for (const auto& occurrence : child->PresentationOccurrences)
			{
				const auto resource = std::find_if(
					document.PresentationResources.begin(),
					document.PresentationResources.end(),
					[&](const auto& row)
					{
						return row.strResourceId == occurrence.strResourceId;
					});

				if (resource == document.PresentationResources.end() ||
					(resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
					 resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::SOUND &&
					 resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER))
				{
					return fail("direction children support Animation, Effect, Sound and contact Collider only: " + id);
				}

				if (resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND &&
					(occurrence.Anchor.strAnchorKind != "BOSS" || !occurrence.Anchor.strLogicOccurrenceId.empty() ||
					 !occurrence.Anchor.strWorldOccurrenceId.empty() || !occurrence.Anchor.strWorldId.empty()))
				{
					return fail("direction child Sound must use its actor clock and anchor: " + id);
				}
			}
		}

		// 판단 2-2. 부모 자식 배치·애니메이션·retarget 및 다른 활성 이동/포즈 Logic과의 구간 충돌을 검사한다.
		// 부모의 모든 Logic을 무조건 금지하는 것은 아니며 아래 열거된 제어 종류만 거절한다.
		for (const auto& row : pattern.PatternOccurrences)
		{
			if (row.iStartMs < end && box.iStartMs < uint64_t(row.iStartMs) + row.iDurationMs)
			{
				return fail("a Pattern row overlaps the selected body's action window.");
			}
		}

		uint64_t origin = 0u;

		for (const auto& stage : pattern.Stages)
		{
			if (stage.bRetargetOnEnter && origin >= box.iStartMs && origin < end)
			{
				return fail("the Parent cannot retarget during the body's action window.");
			}

			for (const auto& animation : stage.AnimationOccurrences)
			{
				if (origin + animation.iStartOffsetMs < end &&
					origin + animation.iStartOffsetMs + animation.iPlayMs > box.iStartMs)
				{
					return fail("a Parent Animation overlaps the selected body's action window.");
				}
			}

			origin += stage.iDurationMs;
		}

		for (const auto& other : pattern.LogicOccurrences)
		{
			if (!other.bEnabled || other.strOccurrenceId == box.strOccurrenceId)
			{
				continue;
			}

			const auto* otherLogic = findLogic(other.strLogicId);

			// 판단 2-3. otherLogic의 멤버 strJudgementKind에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!otherLogic || other.iStartMs >= end ||
				uint64_t(other.iStartMs) + (std::max)(1u, other.iDurationMs) <= box.iStartMs)
			{
				continue;
			}

			if (otherLogic->strJudgementKind == "BOSS_TRACK_TARGET" ||
				otherLogic->strJudgementKind == "PATTERN_COMPLETION_COUNT" ||
				otherLogic->strTriggerKind == "REAL_GAZE_TELEPORT" ||
				(otherLogic->strTriggerKind == "BOSS_TELEPORT_XZ" ||
				 otherLogic->strTriggerKind == "BOSS_TELEPORT_GROUNDED") ||
				otherLogic->strTriggerKind == "ALBION_AIRBORNE" || otherLogic->strTriggerKind == "ANIMATION_BLEND" ||
				otherLogic->BossMovement.fBossChargeDistanceM > 0.0)
			{
				return fail("another Logic controls the body during this window.");
			}
		}

		windows.emplace_back(box.iStartMs, end);
	}

	// 방향 실행 구간끼리도 정렬 후 겹침을 거절한다. 끝점만 맞닿는 구간은 허용한다.
	std::sort(windows.begin(), windows.end());

	for (size_t index = 1u; index < windows.size(); ++index)
	{
		if (windows[index].first < windows[index - 1u].second)
		{
			return fail("direction windows overlap; the boss has one action owner.");
		}
	}

	return true;
}

// 모든 단계가 이동을 사용하는 BOSS_TRACK_TARGET 구간으로 덮이는지 검사한다. 회전 전용 배율 0은 이동 소유자가 아니다.
// 호출 위치 · CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument
bool Tracking_OwnsAllStages(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	// 판단 1. pattern.Stages에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (pattern.Stages.empty())
	{
		return false;
	}

	uint64_t origin = 0u;

	for (const auto& stage : pattern.Stages)
	{
		const auto end = origin + stage.iDurationMs;
		const bool covered = std::any_of(
			pattern.LogicOccurrences.begin(),
			pattern.LogicOccurrences.end(),
			[&](const auto& box)
			{
				if (!box.bEnabled || box.iStartMs > origin || uint64_t(box.iStartMs) + box.iDurationMs < end)
				{
					return false;
				}

				return std::any_of(
					document.Logics.begin(),
					document.Logics.end(),
					[&](const auto& logic)
					{
						return logic.strLogicId == box.strLogicId && logic.strJudgementKind == "BOSS_TRACK_TARGET" &&
							   logic.Tracking.fFollowSpeedScale > 0.0;
					});
			});

		if (!covered)
		{
			return false;
		}

		origin = end;
	}

	return true;
}

// Summon이 참조한 기존 순간이동 Logic을 실제 배치 시간창에서 검사한다.
// 본체 이동 소유자가 겹치거나 자식 생성에 실패할 입력은 문서 commit 전에 거절한다.
// 호출 위치 · KoukuCompositionValidation::Validate_PatternChildren
bool_t Validate_RealGazeSummons(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, string& status)
{
	const auto findLogic = [&](const string& id)
	{
		return std::find_if(
			document.Logics.begin(),
			document.Logics.end(),
			[&](const auto& logic)
			{
				return logic.strLogicId == id;
			});
	};
	const auto overlaps = [](const auto& first, const auto& second)
	{
		return uint64_t(first.iStartMs) < uint64_t(second.iStartMs) + second.iDurationMs &&
			   uint64_t(second.iStartMs) < uint64_t(first.iStartMs) + first.iDurationMs;
	};

	for (const auto& box : pattern.SummonOccurrences)
	{
		const auto summon = std::find_if(
			document.Summons.begin(),
			document.Summons.end(),
			[&](const auto& row)
			{
				return row.strSummonId == box.strSummonId;
			});

		if (summon == document.Summons.end() || summon->strSummonKind != "REAL_GAZE_CLONES")
		{
			continue;
		}

		const auto fail = [&](const string& reason)
		{
			status = "Real gaze Summon " + box.strOccurrenceId + ": " + reason;
			return false;
		};
		const auto source = findLogic(summon->strSourceLogicId);

		if (source == document.Logics.end() || source->strLogicType != "TRIGGER" ||
			source->strTriggerKind != "REAL_GAZE_TELEPORT")
		{
			return fail("choose a saved REAL_GAZE_TELEPORT Logic.");
		}

		if (!box.PatternSpawns.empty() || pattern.BossMotion || !box.iDurationMs ||
			uint64_t(box.iStartMs) + box.iDurationMs > Pattern_Lifetime(pattern))
		{
			return fail("its window must fit the Pattern and cannot share independent spawns or absolute Boss Motion.");
		}

		// 판단 1. std::find_if도 document를 사용하므로 먼저 Validate_SummonPatternTarget의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (!CKoukuSaydonCompositionDocument::Validate_SummonPatternTarget(
				document,
				pattern,
				source->Clones.strClonePatternId,
				status))
		{
			return false;
		}

		// 기존 gaze clone은 판정/월드 상태를 실행하지 않는 시각 actor다.
		// 일반 Summon의 접촉/airborne 지원을 이 경로까지 지원하는 것으로 저장하지 않는다.
		const auto child = std::find_if(
			document.Patterns.begin(),
			document.Patterns.end(),
			[&](const auto& row)
			{
				return row.strPatternId == source->Clones.strClonePatternId;
			});

		// 판단 2. child가 document.Patterns의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (child != document.Patterns.end())
		{
			if (!child->LogicOccurrences.empty())
			{
				return fail("decoy Pattern supports Animation, Effect and Sound without gameplay Logic.");
			}

			for (const auto& presentation : child->PresentationOccurrences)
			{
				const auto resource = std::find_if(
					document.PresentationResources.begin(),
					document.PresentationResources.end(),
					[&](const auto& row)
					{
						return row.strResourceId == presentation.strResourceId;
					});

				if (resource != document.PresentationResources.end() &&
					resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
					resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::SOUND)
				{
					return fail("decoy Pattern supports only Effect and Sound presentation.");
				}
			}
		}

		for (const auto& other : pattern.SummonOccurrences)
		{
			const auto definition = std::find_if(
				document.Summons.begin(),
				document.Summons.end(),
				[&](const auto& row)
				{
					return row.strSummonId == other.strSummonId;
				});

			if (other.strOccurrenceId != box.strOccurrenceId && overlaps(box, other) &&
				definition != document.Summons.end() && !definition->strSummonKind.empty())
			{
				return fail("another typed Summon owns the same boss window.");
			}
		}

		for (const auto& other : pattern.LogicOccurrences)
		{
			if (!other.bEnabled || !overlaps(box, other))
			{
				continue;
			}

			const auto logic = findLogic(other.strLogicId);

			if (logic != document.Logics.end() &&
				(logic->strTriggerKind == "REAL_GAZE_TELEPORT" || logic->strTriggerKind == "BOSS_TELEPORT_XZ" ||
				 logic->strTriggerKind == "BOSS_TELEPORT_GROUNDED" ||
				 logic->strTriggerKind == "BOSS_TELEPORT_FACE_CENTER" || logic->strTriggerKind == "BOSS_TRACK_TARGET" ||
				 logic->strTriggerKind == "BOSS_RANDOM_TARGET" || logic->strTriggerKind == "ALBION_AIRBORNE" ||
				 logic->BossMovement.fBossChargeDistanceM > 0.0 || logic->strJudgementKind == "BOSS_TRACK_TARGET" ||
				 logic->strJudgementKind == "CROSS_DIRECTION_CLONES"))
			{
				return fail("disable or move the overlapping boss teleport/charge/clone Logic first.");
			}
		}

		uint64_t stageStartMs = 0u;

		for (const auto& stage : pattern.Stages)
		{
			if (stage.bRetargetOnEnter && box.iStartMs <= stageStartMs &&
				stageStartMs < uint64_t(box.iStartMs) + box.iDurationMs)
			{
				return fail("a parent Stage retargets during the Summon window.");
			}

			stageStartMs += stage.iDurationMs;
		}

		for (const auto& child : pattern.PatternOccurrences)
		{
			if (overlaps(box, child))
			{
				return fail("a child Pattern owns the same boss window.");
			}
		}
	}

	return true;
}

// Load/Save와 후보 검증이 공유한다. 그룹은 자기 Pattern의 occurrence만 묶고 Stage나 실행 기믹 ID를 소유하지 않는다.
// 입력을 바꾸지 않으며 오류는 호출자가 기존 문서 또는 격리 원본을 보존하도록 전달한다.
// 호출 위치 · KoukuCompositionValidation::Validate_Shape
bool Validate_TimelineSelectionGroups(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, string& status)
{
	if (!pattern.iNextTimelineSelectionGroupOrdinal || pattern.iNextTimelineSelectionGroupOrdinal > MAX_NEXT_ORDINAL ||
		pattern.TimelineSelectionGroups.size() > 4096u)
	{
		status = "Timeline selection group count or ordinal is invalid.";
		return false;
	}

	// 판단 1. pattern.TimelineSelectionGroups에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (pattern.TimelineSelectionGroups.empty())
	{
		return true;
	}

	unordered_set<string> ownIds, stageIds, legacyIds, groupIds, assigned;
	const auto collect = [&](const auto& rows)
	{
		for (const auto& row : rows)
		{
			ownIds.insert(row.strOccurrenceId);
		}
	};

	for (const auto& stage : pattern.Stages)
	{
		stageIds.insert(stage.strStageId);
		collect(stage.AnimationOccurrences);
	}

	collect(pattern.LogicOccurrences);
	collect(pattern.SummonOccurrences);
	collect(pattern.WorldOccurrences);
	collect(pattern.SceneProfileOccurrences);
	collect(pattern.PresentationOccurrences);
	collect(pattern.PatternOccurrences);

	for (const auto& row : pattern.PresentationOccurrences)
	{
		if (!row.strSelectionGroupId.empty())
		{
			legacyIds.insert(row.strSelectionGroupId);
		}
	}

	const string prefix = pattern.strPatternId + ".timelinegroup.";

	for (const auto& group : pattern.TimelineSelectionGroups)
	{
		// 판단 2. groupIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Is_StableId(group.strGroupId) || !group.strGroupId.starts_with(prefix) ||
			!Try_ParseGeneratedOrdinal(group.strGroupId, prefix, pattern.iNextTimelineSelectionGroupOrdinal) ||
			!groupIds.insert(group.strGroupId).second || ownIds.contains(group.strGroupId) ||
			stageIds.contains(group.strGroupId) || legacyIds.contains(group.strGroupId) ||
			group.OccurrenceIds.size() < 2u || group.OccurrenceIds.size() > MAX_DOCUMENT_OCCURRENCES)
		{
			status = "Timeline selection group identity or member count is invalid: " + group.strGroupId;
			return false;
		}

		for (const auto& id : group.OccurrenceIds)
		{
			if (!Is_StableId(id) || !ownIds.contains(id) || stageIds.contains(id) || !assigned.insert(id).second)
			{
				status = "Timeline selection member is absent, a Stage, or already grouped: " + id;
				return false;
			}
		}
	}

	return true;
}

// 확장한 runtime 사본에는 선택용 메타데이터를 남기지 않는다. 원본 저작 문서와 기믹 selectionGroupId는 유지한다.
// 호출 위치 · CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument
void Clear_TimelineSelectionGroups(KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	for (auto& pattern : document.Patterns)
	{
		pattern.TimelineSelectionGroups.clear();
		pattern.iNextTimelineSelectionGroupOrdinal = 1u;
	}
}

// 부모가 참조하는 자식의 관문, actor와 수명을 검사한다. 순차 반복과 시간 배치의 서로 다른 제약을 나누어 적용한다.
bool_t Validate_PatternChildren(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, string& status)
{
	if (!pattern.strLoadError.empty())
	{
		return true;
	}

	if (!Validate_RealGazeSummons(document, pattern, status) ||
		!Validate_CrossDirectionWindows(document, pattern, status))
	{
		return false;
	}

	if (!pattern.strLoopStartPatternOccurrenceId.empty() || pattern.bPlayChildrenSequentially)
	{
		const bool loop = !pattern.strLoopStartPatternOccurrenceId.empty();
		const auto reject = [&](const string& reason)
		{
			status = "Parent " + pattern.strPatternId + ": " + reason;
			return false;
		};

		if (loop &&
			(pattern.strGateId != "BINGO" || pattern.strTargetBossPlacementId != "boss.koukusaydon.bingo.saydon" ||
			 pattern.PatternOccurrences.empty() || pattern.BossMotion || pattern.bResetBossToSpawn ||
			 pattern.bEnterCombatOnFinish || !pattern.SummonOccurrences.empty() || !pattern.WorldOccurrences.empty() ||
			 !pattern.PresentationOccurrences.empty() || !pattern.SceneProfileOccurrences.empty()))
		{
			return reject("Looping Parent owns the Bingo board; place actor actions on its children.");
		}

		if (loop && std::any_of(
						pattern.Stages.begin(),
						pattern.Stages.end(),
						[&](const auto& stage)
						{
							return stage.strActionId != pattern.strPatternId + ".parent-owner" ||
								   stage.iDurationMs != 34u;
						}))
		{
			return reject("Looping Parent cannot own Animation stages.");
		}

		if (loop && (pattern.LogicOccurrences.size() != 1u || !pattern.LogicOccurrences.front().bEnabled ||
					 pattern.LogicOccurrences.front().iStartMs != 0u ||
					 pattern.LogicOccurrences.front().iDurationMs != pattern.iDurationMs))
		{
			return reject("Looping Parent needs one continuous Bingo board Logic.");
		}

		const auto board = std::find_if(
			document.Logics.begin(),
			document.Logics.end(),
			[&](const auto& logic)
			{
				return !pattern.LogicOccurrences.empty() &&
					   logic.strLogicId == pattern.LogicOccurrences.front().strLogicId &&
					   logic.strJudgementKind == "BINGO_BOARD";
			});

		if (loop && board == document.Logics.end())
		{
			return reject("Looping Parent board Logic is missing.");
		}

		auto rows = pattern.PatternOccurrences;
		std::sort(
			rows.begin(),
			rows.end(),
			[](const auto& a, const auto& b)
			{
				return a.iStartMs < b.iStartMs;
			});
		bool foundLoop = !loop;
		uint64_t end = 0u;

		if (!loop)
		{
			for (const auto& stage : pattern.Stages)
			{
				end += stage.iDurationMs;
			}
		}

		if (rows.empty())
		{
			return reject("Sequential Parent requires children.");
		}

		for (const auto& row : rows)
		{
			foundLoop = foundLoop || row.strOccurrenceId == pattern.strLoopStartPatternOccurrenceId;

			const auto child = std::find_if(
				document.Patterns.begin(),
				document.Patterns.end(),
				[&](const auto& p)
				{
					return p.strPatternId == row.strPatternId;
				});

			if (child == document.Patterns.end() || !child->strLoadError.empty() ||
				child->strPatternId == pattern.strPatternId || !child->PatternOccurrences.empty() ||
				!child->strLoopStartPatternOccurrenceId.empty() || child->bPlayChildrenSequentially ||
				child->strGateId != pattern.strGateId || child->strActorProfileId != pattern.strActorProfileId ||
				child->strTargetBossPlacementId != pattern.strTargetBossPlacementId || row.bRepeat ||
				row.iStartMs < end)
			{
				return reject(
					"Child " + row.strOccurrenceId + " needs an ordered independent Pattern on the same boss.");
			}

			if (row.iDurationMs != Pattern_Lifetime(*child))
			{
				return reject(
					"Child " + row.strOccurrenceId + " references " + child->strPatternId + " for " +
					std::to_string(row.iDurationMs) + " ms, but its complete lifetime is " +
					std::to_string(Pattern_Lifetime(*child)) + " ms.");
			}

			for (const auto& box : child->LogicOccurrences)
			{
				if (box.bEnabled)
				{
					for (const auto& definition : document.Logics)
					{
						if (definition.strLogicId == box.strLogicId &&
							definition.strJudgementKind == "PATTERN_COMPLETION_COUNT")
						{
							return reject("Looping Parent cannot contain a dynamic child chain.");
						}

						for (const auto* outcomes :
							 {&box.OnSuccessLogicIds, &box.OnFailLogicIds, &box.OnTimeoutLogicIds})
						{
							if (std::find(outcomes->begin(), outcomes->end(), definition.strLogicId) !=
									outcomes->end() &&
								((loop && definition.strOutcomeKind == "FOLLOWUP_PATTERN") ||
								 definition.strOutcomeKind == "MARIO_ENTER"))
							{
								return reject("Looping Parent cannot contain dynamic follow-up children.");
							}
						}
					}
				}
			}

			end = uint64_t(row.iStartMs) + row.iDurationMs;
		}

		if (!foundLoop || end != pattern.iDurationMs)
		{
			return reject("Parent loop start or first-pass duration is invalid.");
		}

		return true;
	}

	// 판단 1. pattern.PatternOccurrences에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (pattern.PatternOccurrences.empty())
	{
		return true;
	}

	const auto fail = [&](const string& reason)
	{
		status = "Parent " + pattern.strPatternId + ": " + reason;
		return false;
	};

	if (std::none_of(
			document.Folders.begin(),
			document.Folders.end(),
			[&](const auto& folder)
			{
				return folder.strTimelinePatternId == pattern.strPatternId;
			}))
	{
		return fail("Pattern row requires an executable Parent timeline.");
	}

	const auto lifetime = Pattern_Lifetime(pattern);

	if (pattern.BossMotion)
	{
		return fail("Parent Boss Motion cannot share a child actor.");
	}

	vector<pair<uint64_t, uint64_t>> windows;

	for (const auto& row : pattern.PatternOccurrences)
	{
		const auto child = std::find_if(
			document.Patterns.begin(),
			document.Patterns.end(),
			[&](const auto& candidate)
			{
				return candidate.strPatternId == row.strPatternId;
			});

		if (child == document.Patterns.end() || !child->strLoadError.empty())
		{
			return fail("Missing or invalid child Pattern: " + row.strPatternId);
		}

		if (child->strPatternId == pattern.strPatternId || !child->PatternOccurrences.empty() ||
			!child->strLoopStartPatternOccurrenceId.empty())
		{
			return fail("Nested Parent or cyclic Pattern reference: " + row.strPatternId);
		}

		const bool encore =
			pattern.strGateId == "BINGO" && pattern.strTargetBossPlacementId == "boss.koukusaydon.bingo.saydon" &&
			child->strGateId == "GATE3" && child->strTargetBossPlacementId == "boss.koukusaydon.g3.saydon" &&
			child->strActorProfileId == "MN_RPCT_05" && pattern.strActorProfileId == "MN_RPCT_05";

		if (!encore &&
			(child->strGateId != pattern.strGateId || child->strActorProfileId != pattern.strActorProfileId ||
			 child->strTargetBossPlacementId != pattern.strTargetBossPlacementId))
		{
			return fail("Child requires the same Gate, actor and target boss: " + row.strPatternId);
		}

		if (!Pattern_Lifetime(*child) || Pattern_Lifetime(*child) > MAX_TIME_MS || !row.iDurationMs ||
			uint64_t(row.iStartMs) + row.iDurationMs > lifetime)
		{
			return fail("Child or occurrence duration is invalid: " + row.strOccurrenceId);
		}

		if (child->BossMotion)
		{
			if (pattern.PatternOccurrences.size() != 1u || row.bRepeat || row.iDurationMs != Pattern_Lifetime(*child) ||
				pattern.bResetBossToSpawn || pattern.ResetBossYawDegrees ||
				std::any_of(
					pattern.Stages.begin(),
					pattern.Stages.end(),
					[](const auto& stage)
					{
						return !stage.AnimationOccurrences.empty() || stage.bRetargetOnEnter;
					}))
			{
				return fail(
					"Moving child needs one complete non-repeated Pattern and no Parent animation, retarget or spawn reset.");
			}

			for (const auto& box : pattern.LogicOccurrences)
			{
				if (!box.bEnabled)
				{
					continue;
				}

				const auto definition = std::find_if(
					document.Logics.begin(),
					document.Logics.end(),
					[&](const auto& logic)
					{
						return logic.strLogicId == box.strLogicId;
					});

				if (definition != document.Logics.end() && (definition->strTriggerKind == "REAL_GAZE_TELEPORT" ||
															(definition->strTriggerKind == "BOSS_TELEPORT_XZ" ||
															 definition->strTriggerKind == "BOSS_TELEPORT_GROUNDED") ||
															(definition->strTriggerKind == "ENTER_AREA" &&
															 definition->BossMovement.fBossChargeDistanceM > 0.0)))
				{
					return fail("Moving child cannot share Parent teleport or charge Logic.");
				}
			}
		}

		windows.emplace_back(row.iStartMs, uint64_t(row.iStartMs) + row.iDurationMs);
	}

	std::sort(windows.begin(), windows.end());

	for (size_t i = 1; i < windows.size(); ++i)
	{
		if (windows[i].first < windows[i - 1].second)
		{
			return fail("Pattern windows overlap; the boss has one action owner.");
		}
	}

	uint64_t origin = 0u;

	for (const auto& stage : pattern.Stages)
	{
		for (const auto& animation : stage.AnimationOccurrences)
		{
			for (const auto& window : windows)
			{
				if (origin + animation.iStartOffsetMs < window.second &&
					origin + animation.iStartOffsetMs + animation.iPlayMs > window.first)
				{
					return fail("Own Animation overlaps a child Pattern window: " + animation.strOccurrenceId);
				}
			}
		}

		origin += stage.iDurationMs;
	}

	return true;
}

// 번들의 멤버와 공유 상태 소유권을 검사한다. 조건부 후속 패턴은 시작 시각을 확정할 수 없어 더 엄격히 제한한다.
bool_t Validate_Bundle(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_BUNDLE& bundle, string& status)
{
	if (!bundle.strLoadError.empty())
	{
		DATA_JSON_VALUE preserved;

		return Is_StableId(bundle.strBundleId) && !bundle.strPreservedJson.empty() &&
			   CDataJson::Parse(bundle.strPreservedJson, preserved, status);
	}

	const auto fail = [&](const string& reason)
	{
		status = "Bundle " + bundle.strBundleId + ": " + reason;
		return false;
	};
	const auto folder = std::find_if(
		document.Folders.begin(),
		document.Folders.end(),
		[&](const auto& value)
		{
			return value.strFolderId == bundle.strFolderId;
		});

	if (!Is_StableId(bundle.strBundleId) ||
		!Try_ParseGeneratedOrdinal(bundle.strBundleId, "koukusaydon.bundle.", document.iNextBundleOrdinal) ||
		!Is_DisplayName(bundle.strDisplayName) || !CKoukuSaydonCompositionDocument::Is_KnownGate(bundle.strGateId) ||
		!Is_AuthoringStatus(bundle.strAuthoringStatus) || folder == document.Folders.end() ||
		!folder->strLoadError.empty() || folder->strGateId != bundle.strGateId)
	{
		return fail("invalid identity, Gate, folder or status");
	}

	if (!bundle.iNextMemberOrdinal || bundle.iNextMemberOrdinal > MAX_NEXT_ORDINAL ||
		!bundle.iNextSceneProfileOccurrenceOrdinal || bundle.iNextSceneProfileOccurrenceOrdinal > MAX_NEXT_ORDINAL ||
		!bundle.iNextPresentationOccurrenceOrdinal || bundle.iNextPresentationOccurrenceOrdinal > MAX_NEXT_ORDINAL ||
		bundle.Members.size() > 8u || bundle.SceneProfileOccurrences.size() > 16u ||
		bundle.PresentationOccurrences.size() > 16u)
	{
		return fail("invalid bounded counters or rows");
	}

	const bool product = bundle.strAuthoringStatus == "PRODUCT";

	if (product && bundle.Members.empty())
	{
		return fail("PRODUCT needs at least one member");
	}

	unordered_set<string> memberIds, patternIds, placements, occurrenceIds;
	unordered_set<string> statefulMembers;
	unordered_map<string, string> worldOwners;
	// KoukuCompositionValidation::Validate_Bundle의 windows에서 kind, start를 함께 보관한다.
	struct GLOBAL_WINDOW
	{
		string kind, owner;
		uint64_t start, end;
	};
	vector<GLOBAL_WINDOW> windows;
	unordered_map<string, unordered_set<string>> globalOwners, followupGlobalOwners;
	const auto addGlobalOwners = [&](const auto& scenes, const auto& presentation, const string& owner, bool followup)
	{
		const auto add = [&](const string& kind)
		{
			globalOwners[kind].insert(owner);

			if (followup)
			{
				followupGlobalOwners[kind].insert(owner);
			}
		};

		if (!scenes.empty())
		{
			add("SCENE_PROFILE");
		}

		for (const auto& row : presentation)
		{
			const auto resource = std::find_if(
				document.PresentationResources.begin(),
				document.PresentationResources.end(),
				[&](const auto& value)
				{
					return value.strResourceId == row.strResourceId;
				});

			if (resource != document.PresentationResources.end() &&
				resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::CAMERA)
			{
				add("CAMERA");
			}
		}
	};
	uint64_t span = 0;
	const auto addWindows = [&](const auto& scenes, const auto& presentation, uint64_t offset, const string& owner)
	{
		// 멤버 시작 오프셋만 Server와 같이 30 Hz로 올림하고 연출 행의 저작 ms는 유지한다.
		// ms * 30 단위 정수로 비교하여 반열린 구간의 경계가 부동소수점 반올림에 흔들리지 않게 한다.
		const uint64_t offsetUnits = ((offset * 30u + 999u) / 1000u) * 1000u;

		// 판단 1. windows에 넣을 값은 scenes의 각 항목에서 가져온다.
		for (const auto& row : scenes)
		{
			windows.push_back(
				{"SCENE_PROFILE",
				 owner,
				 offsetUnits + uint64_t(row.iStartMs) * 30u,
				 offsetUnits + (uint64_t(row.iStartMs) + row.iDurationMs) * 30u});
		}

		for (const auto& row : presentation)
		{
			const auto resource = std::find_if(
				document.PresentationResources.begin(),
				document.PresentationResources.end(),
				[&](const auto& value)
				{
					return value.strResourceId == row.strResourceId;
				});

			if (resource != document.PresentationResources.end() &&
				resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::CAMERA)
			{
				windows.push_back(
					{"CAMERA",
					 owner,
					 offsetUnits + uint64_t(row.iStartMs) * 30u,
					 offsetUnits + (uint64_t(row.iStartMs) + row.iDurationMs) * 30u});
			}
		}
	};

	// 판단 2. bundle.Members에서 id에 대응하는 항목을 찾기 위해 member를 하나씩 대조한다.
	for (const auto& member : bundle.Members)
	{
		const auto pattern = std::find_if(
			document.Patterns.begin(),
			document.Patterns.end(),
			[&](const auto& value)
			{
				return value.strPatternId == member.strPatternId;
			});

		if (!Is_StableId(member.strMemberId) ||
			!Try_ParseGeneratedOrdinal(
				member.strMemberId,
				bundle.strBundleId + ".member.",
				bundle.iNextMemberOrdinal) ||
			!memberIds.insert(member.strMemberId).second || !patternIds.insert(member.strPatternId).second ||
			member.iStartOffsetMs > MAX_TIME_MS || pattern == document.Patterns.end() ||
			!pattern->strLoadError.empty() || pattern->strGateId != bundle.strGateId ||
			!placements.insert(pattern->strTargetBossPlacementId).second ||
			(product && pattern->strAuthoringStatus != "PRODUCT"))
		{
			return fail("member is missing, duplicated, cross-Gate, corrupt, or not PRODUCT: " + member.strMemberId);
		}

		uint64_t duration = 0;

		for (const auto& stage : pattern->Stages)
		{
			duration += stage.iDurationMs;
		}

		if (pattern->iDurationMs)
		{
			duration = pattern->iDurationMs;
		}

		span = (std::max)(span, duration + member.iStartOffsetMs);
		addWindows(
			pattern->SceneProfileOccurrences,
			pattern->PresentationOccurrences,
			member.iStartOffsetMs,
			member.strMemberId);
		addGlobalOwners(pattern->SceneProfileOccurrences, pattern->PresentationOccurrences, member.strMemberId, false);
		vector<const KOUKU_SAYDON_COMPOSITION_PATTERN*> pending{&*pattern};
		unordered_set<string> visited;
		const auto findLogic = [&](const string& id) -> const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION*
		{
			const auto found = std::find_if(
				document.Logics.begin(),
				document.Logics.end(),
				[&](const auto& row)
				{
					return row.strLogicId == id;
				});

			return found == document.Logics.end() ? nullptr : &*found;
		};

		// 판단 2-1. pending에 남은 항목을 하나씩 꺼낸다. 빈 상태가 되면 더 읽을 항목이 없다.
		while (!pending.empty())
		{
			// 도달 가능한 후속 패턴을 스택으로 순회한다. visited가 순환 참조의 중복 방문을 막는다.
			const auto* current = pending.back();
			pending.pop_back();

			// 판단 2-1-1. visited의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (!visited.insert(current->strPatternId).second)
			{
				continue;
			}

			if (!current->strLoadError.empty() || current->strGateId != bundle.strGateId ||
				current->strTargetBossPlacementId != pattern->strTargetBossPlacementId ||
				(product && current->strAuthoringStatus != "PRODUCT"))
			{
				return fail("follow-up must retain Gate, target and Product status");
			}

			// 판단 2-1-2. pending에 넣을 값은 current->LogicOccurrences의 각 항목에서 가져온다.
			for (const auto& box : current->LogicOccurrences)
			{
				if (!box.bEnabled)
				{
					continue;
				}

				const auto* logic = findLogic(box.strLogicId);

				// 판단 2-1-2-1. logic의 멤버 strJudgementKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
				if (!logic)
				{
					return fail("member Logic reference is missing");
				}

				if (logic->strJudgementKind == "POSE_INPUT" || logic->strJudgementKind == "ROULETTE_CARD_MATCH" ||
					(logic->strTriggerKind == "HUD_ENTER" || logic->strTriggerKind == "CARD_MAZE_HIDE_NEXT" ||
					 logic->strTriggerKind == "CARD_MAZE_ENTER" || logic->strTriggerKind == "CARD_MAZE_STAGE_PLAYERS"))
				{
					statefulMembers.insert(member.strMemberId);
				}

				for (const auto* outcomes : {&box.OnSuccessLogicIds, &box.OnFailLogicIds, &box.OnTimeoutLogicIds})
				{
					// 판단 2-1-2-2. pending에 넣을 값은 *outcomes의 각 항목에서 가져온다.
					for (const auto& id : *outcomes)
					{
						const auto* outcome = findLogic(id);

						// 판단 2-1-2-2-1. outcome의 멤버 strOutcomeKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
						if (!outcome)
						{
							return fail("member outcome reference is missing");
						}

						if (outcome->strOutcomeKind == "CLOWN_TRANSFORM")
						{
							statefulMembers.insert(member.strMemberId);
						}

						if (!outcome->Outcome.strFollowupPatternId.empty())
						{
							const auto followup = std::find_if(
								document.Patterns.begin(),
								document.Patterns.end(),
								[&](const auto& row)
								{
									return row.strPatternId == outcome->Outcome.strFollowupPatternId;
								});

							// 판단 2-1-2-2-2. document.Patterns의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
							if (followup == document.Patterns.end())
							{
								return fail("member follow-up Pattern is missing");
							}

							addGlobalOwners(
								followup->SceneProfileOccurrences,
								followup->PresentationOccurrences,
								member.strMemberId,
								true);
							pending.push_back(&*followup);
						}
					}
				}
			}

			for (const auto& box : current->WorldOccurrences)
			{
				const auto world = std::find_if(
					document.Worlds.begin(),
					document.Worlds.end(),
					[&](const auto& row)
					{
						return row.strWorldId == box.strWorldId;
					});

				// 판단 2-1-3. document.Worlds의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
				if (world == document.Worlds.end())
				{
					return fail("member WORLD reference is missing");
				}

				const auto owner = worldOwners.find(world->strSequenceInstanceId);

				if (owner != worldOwners.end() && owner->second != member.strMemberId)
				{
					return fail("members share a live WORLD sequence instance");
				}

				worldOwners[world->strSequenceInstanceId] = member.strMemberId;
			}
		}
	}

	if (statefulMembers.size() > 1u)
	{
		return fail("multiple owners of shared player mode (POSE/ROULETTE/HUD/CLOWN)");
	}

	for (const auto& row : bundle.SceneProfileOccurrences)
	{
		const auto profile = std::find_if(
			document.SceneProfiles.begin(),
			document.SceneProfiles.end(),
			[&](const auto& value)
			{
				return value.strSceneProfileId == row.strSceneProfileId;
			});
		const uint64_t end = uint64_t(row.iStartMs) + row.iDurationMs;

		if (!Is_StableId(row.strOccurrenceId) ||
			!Try_ParseGeneratedOrdinal(
				row.strOccurrenceId,
				bundle.strBundleId + ".sceneprofile.",
				bundle.iNextSceneProfileOccurrenceOrdinal) ||
			!occurrenceIds.insert(row.strOccurrenceId).second || profile == document.SceneProfiles.end() ||
			!row.iDurationMs || end > MAX_TIME_MS || row.iBlendMs > MAX_TIME_MS)
		{
			return fail("invalid common Scene Profile: " + row.strOccurrenceId);
		}

		span = (std::max)(span, end);
	}

	for (const auto& row : bundle.PresentationOccurrences)
	{
		const auto resource = std::find_if(
			document.PresentationResources.begin(),
			document.PresentationResources.end(),
			[&](const auto& value)
			{
				return value.strResourceId == row.strResourceId;
			});
		const uint64_t end = uint64_t(row.iStartMs) + row.iDurationMs;

		// 예외 1. 묶음 공통 연출은 자기 발생 ID를 가진 독립 카메라만 받는다. 자원·지속·페이드·변환·음량·디졸브가 유효해야
		// 하고 밝기는 기본값이어야 한다.
		// 예외 2. 월드·로직·본·다른 연출·선택 그룹·카드에 붙인 설정은 독립 카메라로 옮길 수 없다. 해당 행을 발견하면 공통
		// 연출을 거절한다.
		if (!Is_StableId(row.strOccurrenceId) ||
			!Try_ParseGeneratedOrdinal(
				row.strOccurrenceId,
				bundle.strBundleId + ".presentation.",
				bundle.iNextPresentationOccurrenceOrdinal) ||
			!occurrenceIds.insert(row.strOccurrenceId).second || resource == document.PresentationResources.end() ||
			resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::CAMERA || row.Effect.iEffectSourceStartMs ||
			!row.iDurationMs || end > MAX_TIME_MS ||
			uint64_t(row.Effect.iFadeInMs) + row.Effect.iFadeOutMs > row.iDurationMs ||
			!Valid_PresentationVector(row.Transform.PositionOffset, -100000., 100000.) ||
			!Valid_PresentationVector(row.Transform.RotationDegrees, -36000., 36000.) ||
			!Valid_PresentationVector(row.Transform.Scale, .001, 10000.) || !std::isfinite(row.Sound.fVolume) ||
			row.Sound.fVolume < 0. || row.Sound.fVolume > 1. || !std::isfinite(row.Effect.fDissolveStart) ||
			!std::isfinite(row.Effect.fDissolveEnd) || row.Effect.fDissolveStart < 0. || row.Effect.fDissolveEnd > 1. ||
			row.Effect.fDissolveStart > row.Effect.fDissolveEnd || row.Effect.fBrightnessMultiplier != 1. ||
			row.Anchor.strAnchorKind != "BOSS" || !row.Anchor.strBone.empty() || row.Anchor.strBoneTarget != "BODY" ||
			row.Anchor.strBoneRotation != "TARGET_YAW" || !row.Anchor.strWorldEffectTrackId.empty() ||
			!row.Anchor.strAnchorPresentationOccurrenceId.empty() || !row.Anchor.strWorldId.empty() ||
			!row.Card.strRegionId.empty() || !row.Anchor.strLogicOccurrenceId.empty() ||
			!row.Anchor.strWorldOccurrenceId.empty() || !row.strSelectionGroupId.empty() ||
			row.Card.strCardSymbol != "NONE" || row.Card.strCardColor != "NONE")
		{
			return fail("common presentation supports unbound Camera only: " + row.strOccurrenceId);
		}

		span = (std::max)(span, end);
	}

	if (span > MAX_TIME_MS)
	{
		return fail("offset or common track exceeds 600 seconds");
	}

	addWindows(bundle.SceneProfileOccurrences, bundle.PresentationOccurrences, 0, bundle.strBundleId);
	addGlobalOwners(bundle.SceneProfileOccurrences, bundle.PresentationOccurrences, bundle.strBundleId, false);

	for (const auto& [kind, owners] : followupGlobalOwners)
	{
		if (!owners.empty() && globalOwners[kind].size() > 1u)
		{
			return fail(
				"conditional follow-up global " + kind + " conflicts with another owner; its start time is not fixed");
		}
	}

	for (size_t a = 0; a < windows.size(); ++a)
	{
		for (size_t b = a + 1; b < windows.size(); ++b)
		{
			if (windows[a].kind == windows[b].kind && windows[a].owner != windows[b].owner &&
				windows[a].start < windows[b].end && windows[b].start < windows[a].end)
			{
				return fail(
					"overlapping global " + windows[a].kind + " owners: " + windows[a].owner + " / " +
					windows[b].owner);
			}
		}
	}

	return true;
}

// Parse_Text, Validate와 패턴 확장이 문서 전체의 ID, 범위 및 참조 관계를 검사할 때 사용하는 공통 경계다.
// 입력 문서는 바꾸지 않으며 조회 표의 포인터는 이 호출 동안 문서의 원소를 차용한다.
// 패턴 한 개를 읽는 중에는 validatePatternLinks를 꺼서 일부 문서 간 참조 검사를 미룬다.
// expandedIds는 부모 확장으로 만든 ID의 일부 생성 접두사/순번 검사를 생략하며 나머지 형식 검증은 유지한다.
bool_t Validate_Shape(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	string& outStatus,
	const bool_t validatePatternLinks,
	const bool_t expandedIds)
{
	// 예외 1. 버전·리비전과 조합/시퀀스 ID, Encounter·보스·배치·지역·고정 틱이 현재 도메인과 같아야 한다.
	// 예외 2. 각 자원 종류의 다음 발급 번호와 배열 크기, 광기 최댓값과 광대 유지 ms가 상한을 지켜야 한다. 헤더에서
	// 실패하면 개별 패턴까지 읽지 않는다.
	if (document.iFormatVersion != FORMAT_VERSION || document.iRevision < 1u || document.iRevision > MAX_REVISION ||
		(document.strCompositionId != COMPOSITION_ID && document.strCompositionId != SEQUENCE_COMPOSITION_ID) ||
		document.strEncounterId != ENCOUNTER_ID || document.strBossArchetypeId != BOSS_ARCHETYPE_ID ||
		document.strBossPlacementId != BOSS_PLACEMENT_ID || document.strAreaId != AREA_ID ||
		document.iFixedTickHz != FIXED_TICK_HZ || document.iNextPatternOrdinal < 1u ||
		document.iNextPatternOrdinal > MAX_NEXT_ORDINAL || document.iNextLogicOrdinal < 1u ||
		document.iNextLogicOrdinal > MAX_NEXT_ORDINAL || document.Logics.size() > MAX_LOGICS ||
		document.iNextSummonOrdinal < 1u || document.iNextSummonOrdinal > MAX_NEXT_ORDINAL ||
		document.Summons.size() > MAX_SUMMONS || document.iNextWorldOrdinal < 1u ||
		document.iNextWorldOrdinal > MAX_NEXT_ORDINAL || document.Worlds.size() > MAX_WORLDS ||
		document.iNextSceneProfileOrdinal < 1u || document.iNextSceneProfileOrdinal > MAX_NEXT_ORDINAL ||
		document.SceneProfiles.size() > MAX_SCENE_PROFILES || 0u == document.MadnessPolicy.iMaximum ||
		document.MadnessPolicy.iMaximum > MAX_MADNESS_MAXIMUM || document.MadnessPolicy.iClownHoldMs > MAX_TIME_MS ||
		document.iNextFolderOrdinal < 1u || document.iNextFolderOrdinal > MAX_NEXT_ORDINAL ||
		document.iNextBundleOrdinal < 1u || document.iNextBundleOrdinal > MAX_NEXT_ORDINAL ||
		document.Folders.size() > 4096u || document.Bundles.size() > 4096u || document.PatternFlows.size() > 4u ||
		document.Patterns.size() > MAX_PATTERNS || document.PlayAllPatternIds.size() > MAX_PATTERNS)
	{
		outStatus = "KoukuSaydon composition header or bounded collection size is invalid.";
		return false;
	}

	// stable ID 집합은 중복을 거절하고 조회 표는 occurrence가 참조하는 정의를 찾는 데 사용한다.
	unordered_set<string> logicIds;
	unordered_map<string, const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION*> logicById;

	for (const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic : document.Logics)
	{
		// 판단 1. logicIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Is_StableId(logic.strLogicId) || (!expandedIds && !logic.strLogicId.starts_with(GENERATED_LOGIC_PREFIX)) ||
			(!expandedIds &&
			 !Try_ParseGeneratedOrdinal(logic.strLogicId, GENERATED_LOGIC_PREFIX, document.iNextLogicOrdinal)) ||
			!logicIds.insert(logic.strLogicId).second || !Is_DisplayName(logic.strDisplayName) ||
			!Is_LogicType(logic.strLogicType))
		{
			outStatus = "KoukuSaydon Logic definition identity, name, or type is invalid: " + logic.strLogicId;
			return false;
		}

		// 판단 2. logicById.emplace도 logic를 사용하므로 먼저 Validate_LogicDefinitionValues의 결과를 확인한다. 이 경우에는 false를
		// 반환한다.
		if (!Validate_LogicDefinitionValues(logic, outStatus))
		{
			return false;
		}

		logicById.emplace(logic.strLogicId, &logic);
	}

	// 판단 3. 출처는 자동 SHOWTIME 배치 정의에서 원본 카탈로그를 한 번만 가리킨다.
	// self/chain/다른 종류를 허용하면 Resources와 삭제 보호가 잘못된 원본을 숨길 수 있다.
	for (const auto& logic : document.Logics)
	{
		// 판단 3-1. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (logic.strSourceLogicId.empty())
		{
			continue;
		}

		const auto found = logicById.find(logic.strSourceLogicId);

		// 판단 3-2. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (!Is_StableId(logic.strSourceLogicId) || logic.strSourceLogicId == logic.strLogicId ||
			found == logicById.end() || !found->second->strSourceLogicId.empty() || logic.strLogicType != "DURATION" ||
			logic.strJudgementKind != "SHOWTIME_PLAYER_TARGETS" || found->second->strLogicType != "DURATION" ||
			found->second->strJudgementKind != "SHOWTIME_PLAYER_TARGETS")
		{
			outStatus = "SHOWTIME placement sourceLogicId must reference an original SHOWTIME catalog definition: " +
						logic.strLogicId;
			return false;
		}
	}

	// 결과 슬롯에는 RESULT 정의만 연결한다. 결과를 소유할 수 있는 종류는 아래 공용 판정 함수를 따른다.
	// DURATION뿐 아니라 허용된 ENTER_AREA와 OBJECT_CONTACT도 연결을 가질 수 있다.
	const auto findLogic = [&logicById](const string& logicId) -> const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION*
	{
		const auto found = logicById.find(logicId);

		return found == logicById.end() ? nullptr : found->second;
	};
	const auto isResultReference = [&findLogic](const string& logicId)
	{
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* const logic = findLogic(logicId);

		return nullptr != logic && "RESULT" == logic->strLogicType;
	};

	// 소환 정의는 ID·이름을 등록한 뒤 자체 소환 정책을 검사한다.
	// 패턴의 실제 소환 배치와 자식 패턴 참조는 뒤에서 이 정의 집합에 연결한다.
	unordered_set<string> summonIds;

	for (const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION& summon : document.Summons)
	{
		if (!Is_StableId(summon.strSummonId) || !summon.strSummonId.starts_with(GENERATED_SUMMON_PREFIX) ||
			(!expandedIds &&
			 !Try_ParseGeneratedOrdinal(summon.strSummonId, GENERATED_SUMMON_PREFIX, document.iNextSummonOrdinal)) ||
			!summonIds.insert(summon.strSummonId).second || !Is_DisplayName(summon.strDisplayName))
		{
			outStatus = "KoukuSaydon Summon definition identity or name is invalid: " + summon.strSummonId;
			return false;
		}

		if (!Validate_SummonPolicy(summon, outStatus))
		{
			return false;
		}

		if (summon.strSummonKind == "REAL_GAZE_CLONES")
		{
			const auto* source = findLogic(summon.strSourceLogicId);

			if (!source || source->strLogicType != "TRIGGER" || source->strTriggerKind != "REAL_GAZE_TELEPORT")
			{
				outStatus = "Real gaze Summon source must be a saved REAL_GAZE_TELEPORT Logic: " + summon.strSummonId;
				return false;
			}
		}
	}

	unordered_set<string> worldIds;
	unordered_map<string, string> worldInstanceIds;

	for (const KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION& world : document.Worlds)
	{
		// Gate 2 원본 importer의 actor 의미 ID를 유지한다.
		// 해당 World 리소스와 설치 인스턴스는 같은 접미사를 가져야 한다.
		constexpr string_view sourceWorldPrefix = "world.kouku.gate2.intro.";
		const bool sourceWorld = world.strWorldId.starts_with(sourceWorldPrefix) &&
								 world.strWorldId.size() > sourceWorldPrefix.size() &&
								 world.strSequenceInstanceId == "world.sequence.instance.kouku.gate2.intro." +
																	world.strWorldId.substr(sourceWorldPrefix.size());

		// 예외 1. 월드 정의 ID가 소스 또는 해당 문서에서 발급한 ID여야 하고 중복될 수 없다. 표시 이름·시퀀스 인스턴스·선택
		// 자원 ID도 확인한다.
		// 예외 2. 앵커는 NONE 또는 BOSS_SPAWN이며 위치·오프셋은 유한한 좌표 범위 안에 있어야 한다. 하나라도 벗어나면
		// 이 월드 정의를 거절한다.
		if (!Is_StableId(world.strWorldId) ||
			(!sourceWorld &&
			 (!world.strWorldId.starts_with(GENERATED_WORLD_PREFIX) ||
			  (!expandedIds &&
			   !Try_ParseGeneratedOrdinal(world.strWorldId, GENERATED_WORLD_PREFIX, document.iNextWorldOrdinal)))) ||
			!worldIds.insert(world.strWorldId).second || !Is_DisplayName(world.strDisplayName) ||
			!Is_StableId(world.strSequenceInstanceId) ||
			(!world.strObjectResourceId.empty() && !Is_StableId(world.strObjectResourceId)) ||
			(world.strAnchorKind != "NONE" && world.strAnchorKind != "BOSS_SPAWN") ||
			!Valid_PresentationVector(world.AnchorPosition, -100000.0, 100000.0) ||
			!std::all_of(
				world.PositionOffset.begin(),
				world.PositionOffset.end(),
				[](const double value)
				{
					return std::isfinite(value) && std::abs(value) <= 100000.0;
				}))
		{
			outStatus =
				"KoukuSaydon World definition identity, name, or sequence instance is invalid: " + world.strWorldId;
			return false;
		}

		worldInstanceIds.emplace(world.strWorldId, world.strSequenceInstanceId);
	}

	// Scene Profile 정의에서는 문서 ID와 렌더링 profile ID의 형식을 확인한다.
	// 렌더링 문서를 여기서 로드하거나 적용하지는 않는다.
	unordered_set<string> sceneProfileIds;

	for (const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION& profile : document.SceneProfiles)
	{
		if (!Is_StableId(profile.strSceneProfileId) ||
			!profile.strSceneProfileId.starts_with(GENERATED_SCENE_PROFILE_PREFIX) ||
			(!expandedIds && !Try_ParseGeneratedOrdinal(
								 profile.strSceneProfileId,
								 GENERATED_SCENE_PROFILE_PREFIX,
								 document.iNextSceneProfileOrdinal)) ||
			!sceneProfileIds.insert(profile.strSceneProfileId).second || !Is_DisplayName(profile.strDisplayName) ||
			!Is_StableId(profile.strRenderingProfileId))
		{
			outStatus = "KoukuSaydon Scene Profile definition identity, name, or rendering profile is invalid: " +
						profile.strSceneProfileId;
			return false;
		}
	}

	// 표현 리소스 카탈로그를 종류별로 검사한 뒤 ID로 차용한다.
	// asset 문자열/형상/수치의 구조 검증이며 외부 이펙트·카메라 파일의 로드 성공을 확인하지 않는다.
	unordered_map<string, const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE*> presentationResources;

	if (document.iNextPresentationResourceOrdinal == 0u ||
		document.iNextPresentationResourceOrdinal > MAX_NEXT_ORDINAL || document.PresentationResources.size() > 4096u)
	{
		outStatus = "Invalid presentation resource count.";
		return false;
	}

	for (const auto& row : document.PresentationResources)
	{
		// 판단 4. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (!row.strSoundEvent.empty() &&
			(row.eKind != KOUKU_SAYDON_PRESENTATION_KIND::SOUND || !Is_StableId(row.strSoundEvent)))
		{
			outStatus = "Sound event requires a SOUND resource and a stable catalog identity.";
			return false;
		}

		if ((row.eKind == KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE &&
			 !CKoukuSaydonCompositionDocument::Is_ValidSubtitleText(row.strSubtitleText)) ||
			(row.eKind != KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE && !row.strSubtitleText.empty()) ||
			(row.strSubtitlePosition != "NORMAL" && row.strSubtitlePosition != "UPPER") ||
			(row.eKind != KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE && row.strSubtitlePosition != "NORMAL"))
		{
			outStatus = "Subtitle text/position requires a valid SUBTITLE resource.";
			return false;
		}

		bool_t validAsset = false;

		switch (row.eKind)
		{
		case KOUKU_SAYDON_PRESENTATION_KIND::EFFECT:
			validAsset =
				Is_StableId(row.strAssetId) &&
				(row.strResourceKind == "GROUP" || row.strResourceKind == "LEAF" ||
				 row.strResourceKind == "V1_EFFECT" || row.strResourceKind == "V1_ELEMENT") &&
				(row.strResourceKind == "V1_ELEMENT" ? Is_StableId(row.strElementId) : row.strElementId.empty());
			break;
		case KOUKU_SAYDON_PRESENTATION_KIND::LIGHT:
			validAsset = Is_StableId(row.strAssetId) && row.strResourceKind.empty() &&
						 (row.strDefaultAnchorKind == "MAP" || row.strDefaultAnchorKind == "PLAYER" ||
						  row.strDefaultAnchorKind == "BOSS");
			break;
		case KOUKU_SAYDON_PRESENTATION_KIND::CAMERA:
			validAsset = Is_StableId(row.strAssetId);
			break;
		case KOUKU_SAYDON_PRESENTATION_KIND::SOUND:
		{
			const std::filesystem::path assetPath(row.strAssetId);
			validAsset = row.strAssetId.starts_with("Sound/") && !assetPath.is_absolute() &&
						 row.strAssetId.find(':') == string::npos && row.strAssetId.find('\\') == string::npos &&
						 std::none_of(
							 assetPath.begin(),
							 assetPath.end(),
							 [](const auto& part)
							 {
								 return part == "..";
							 });
			break;
		}
		case KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE:
			validAsset = Is_StableId(row.strAssetId) && row.strResourceKind.empty() && row.strElementId.empty() &&
						 row.strDefaultAnchorKind == "MAP";
			break;
		case KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER:
			validAsset =
				row.strAssetId.empty() && (row.Collider.strShape == "BOX" || row.Collider.strShape == "SECTOR" ||
										   row.Collider.strShape == "REVERSE_SECTOR" ||
										   row.Collider.strShape == "CIRCLE" || row.Collider.strShape == "CYLINDER");
			break;
		default:
			break;
		}

		// 예외 1. 자원 ID·발급 세대·표시 이름·실제 자산을 확인한다. 카드 영역 콜라이더 종류는 콜라이더 자원에서만 쓸 수
		// 있다.
		// 예외 2. 길이 ms, 반크기, 안쪽·바깥 반경, 반각을 검증한다. 내반경이 외반경 이상이거나 지원하지 않는 모양에 들어간
		// 경우 등은 해당 리소스에서 거절한다.
		if (!Is_StableId(row.strResourceId) ||
			(!expandedIds && !Try_ParseGeneratedOrdinal(
								 row.strResourceId,
								 "koukusaydon.g1.presentation.",
								 document.iNextPresentationResourceOrdinal)) ||
			!presentationResources.emplace(row.strResourceId, &row).second || !Is_DisplayName(row.strDisplayName) ||
			!validAsset ||
			(row.Collider.strColliderKind != "GEOMETRY" && row.Collider.strColliderKind != "ROULETTE_CARD_REGION") ||
			(row.eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER && row.Collider.strColliderKind != "GEOMETRY") ||
			row.iDurationMs == 0u || row.iDurationMs > MAX_TIME_MS ||
			!Valid_PresentationVector(row.Collider.HalfExtents, 0.001, 10000.0) ||
			!std::isfinite(row.Collider.fRadiusM) || row.Collider.fRadiusM <= 0.0 || row.Collider.fRadiusM > 10000.0 ||
			!std::isfinite(row.Collider.fInnerRadiusM) || row.Collider.fInnerRadiusM < 0.0 ||
			row.Collider.fInnerRadiusM >= row.Collider.fRadiusM ||
			(row.Collider.fInnerRadiusM > 0.0 &&
			 (row.eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER ||
			  (row.Collider.strShape != "CIRCLE" && row.Collider.strShape != "SECTOR"))) ||
			!std::isfinite(row.Collider.fHalfAngleDegrees) ||
			(row.Collider.strShape == "REVERSE_SECTOR" ? row.Collider.fHalfAngleDegrees < 0.0
													   : row.Collider.fHalfAngleDegrees <= 0.0) ||
			row.Collider.fHalfAngleDegrees > 180.0)
		{
			outStatus = "Invalid presentation resource: " + row.strResourceId;
			return false;
		}
	}

	// 판단 6. World에 동반 이펙트가 지정됐으면 위 카탈로그의 EFFECT 정의여야 한다.
	// 패턴별 World 배치와 이펙트 배치의 실제 짝은 다음 순회에서 검사한다.
	for (const auto& world : document.Worlds)
	{
		if (!world.strCompanionEffectResourceId.empty())
		{
			const auto effect = presentationResources.find(world.strCompanionEffectResourceId);

			// 판단 6-1. presentationResources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (effect == presentationResources.end() ||
				effect->second->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT)
			{
				outStatus = "World companion must name an EFFECT resource: " + world.strWorldId;
				return false;
			}
		}
	}

	unordered_set<string> patternIds;
	unordered_set<string> actionIds;
	unordered_set<string> occurrenceIds;
	size_t totalOccurrences = 0u;

	// 판단 7. 추적 투사체와 FEAR의 부가 리소스는 카탈로그 종류까지 연결한다.
	// 이 검사는 Logic 정의 참조를 읽을 뿐 대상 선택이나 공포 효과를 실행하지 않는다.
	for (const auto& logic : document.Logics)
	{
		if (Kouku_LogicHasPursuitPolicy(logic))
		{
			auto ids = logic.Pursuit.PursuitVisualIds;
			ids.push_back(logic.Pursuit.strContactVisualId);

			for (const auto& id : ids)
			{
				const auto resource = presentationResources.find(id);

				// 판단 7-1. presentationResources의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
				if (resource == presentationResources.end() ||
					resource->second->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
					resource->second->strResourceKind != "V1_EFFECT")
				{
					outStatus = "PURSUIT_PROJECTILES references a missing Effect resource: " + id;
					return false;
				}
			}
		}

		if (logic.strOutcomeKind != "FEAR")
		{
			continue;
		}

		const auto effect = presentationResources.find(logic.Outcome.strEffectResourceId);
		const auto light = presentationResources.find(logic.Outcome.strLightResourceId);
		const auto sound = presentationResources.find(logic.Outcome.strSoundResourceId);

		if ((!logic.Outcome.strSceneProfileId.empty() && !sceneProfileIds.contains(logic.Outcome.strSceneProfileId)) ||
			(!logic.Outcome.strEffectResourceId.empty() &&
			 (effect == presentationResources.end() ||
			  effect->second->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT)))
		{
			outStatus = "FEAR references a missing Scene Profile or Effect resource: " + logic.strLogicId;
			return false;
		}

		if (!logic.Outcome.strLightResourceId.empty() &&
			(light == presentationResources.end() || light->second->eKind != KOUKU_SAYDON_PRESENTATION_KIND::LIGHT ||
			 light->second->strDefaultAnchorKind != "PLAYER"))
		{
			outStatus = "FEAR requires a PLAYER Light resource: " + logic.strLogicId;
			return false;
		}

		if (!logic.Outcome.strSoundResourceId.empty() &&
			(sound == presentationResources.end() || sound->second->eKind != KOUKU_SAYDON_PRESENTATION_KIND::SOUND))
		{
			outStatus = "FEAR references a missing Sound resource: " + logic.strLogicId;
			return false;
		}
	}

	for (const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern : document.Patterns)
	{
		// 판단 8. 이미 격리한 오류 패턴은 ID 형식·중복과 보존 JSON의 파싱 가능성만 검사하고 건너뛴다.
		// 격리 행을 실행 가능한 정상 패턴으로 승인하는 경로는 아니다.
		if (!pattern.strLoadError.empty())
		{
			DATA_JSON_VALUE preserved;

			// 판단 8-1. patternIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!Is_StableId(pattern.strPatternId) || !patternIds.insert(pattern.strPatternId).second ||
				pattern.strPreservedJson.empty() || !CDataJson::Parse(pattern.strPreservedJson, preserved, outStatus))
			{
				outStatus = "Isolated KoukuSaydon Pattern has lost its preserved JSON.";
				return false;
			}

			continue;
		}

		// 예외 1. 패턴 ID·발급 번호와 관문·배우 프로필·실제 배치가 맞아야 한다. PRODUCT는 아레나 보스 몸체여야 하며
		// 이름·저작 상태·분류도 유효해야 한다.
		// 예외 2. 각 트랙의 다음 발생 번호와 행 개수, 패턴 수명과 단계 수를 확인한다. 제품 패턴에는 별도의 단계 수 상한을
		// 적용한다.
		if (!Is_StableId(pattern.strPatternId) || !patternIds.insert(pattern.strPatternId).second ||
			(!expandedIds && !Try_ParseGeneratedOrdinal(
								 pattern.strPatternId,
								 GENERATED_PATTERN_PREFIX,
								 document.iNextPatternOrdinal)) ||
			!CKoukuSaydonCompositionDocument::Is_KnownGate(pattern.strGateId) ||
			CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(pattern.strGateId, pattern.strActorProfileId) !=
				pattern.strTargetBossPlacementId ||
			pattern.strTargetBossPlacementId.empty() || pattern.strActorProfileId.empty() ||
			CKoukuSaydonCompositionDocument::Resolve_ActorProfileId(pattern.strActorProfileId) !=
				pattern.strActorProfileId ||
			(pattern.strAuthoringStatus == "PRODUCT" && !Is_ArenaBossBodyProfile(pattern.strActorProfileId)) ||
			!Is_DisplayName(pattern.strDisplayName) || !Is_AuthoringStatus(pattern.strAuthoringStatus) ||
			!Is_Category(pattern.strCategory) || pattern.iNextStageOrdinal < 1u ||
			pattern.iNextStageOrdinal > MAX_NEXT_ORDINAL || pattern.iNextAnimationOrdinal < 1u ||
			pattern.iNextAnimationOrdinal > MAX_NEXT_ORDINAL || pattern.iNextLogicOccurrenceOrdinal < 1u ||
			pattern.iNextLogicOccurrenceOrdinal > MAX_NEXT_ORDINAL ||
			pattern.LogicOccurrences.size() > MAX_LOGIC_OCCURRENCES_PER_PATTERN ||
			pattern.iNextSummonOccurrenceOrdinal < 1u || pattern.iNextSummonOccurrenceOrdinal > MAX_NEXT_ORDINAL ||
			pattern.SummonOccurrences.size() > MAX_SUMMON_OCCURRENCES_PER_PATTERN ||
			pattern.iNextWorldOccurrenceOrdinal < 1u || pattern.iNextWorldOccurrenceOrdinal > MAX_NEXT_ORDINAL ||
			pattern.WorldOccurrences.size() > MAX_WORLD_OCCURRENCES_PER_PATTERN ||
			pattern.iNextSceneProfileOccurrenceOrdinal < 1u ||
			pattern.iNextSceneProfileOccurrenceOrdinal > MAX_NEXT_ORDINAL ||
			pattern.SceneProfileOccurrences.size() > MAX_SCENE_PROFILE_OCCURRENCES_PER_PATTERN ||
			pattern.iNextPatternOccurrenceOrdinal == 0u || pattern.iNextPatternOccurrenceOrdinal > MAX_NEXT_ORDINAL ||
			pattern.iDurationMs > MAX_TIME_MS || pattern.PatternOccurrences.size() > MAX_PATTERN_OCCURRENCES ||
			pattern.iNextPresentationOccurrenceOrdinal == 0u ||
			pattern.iNextPresentationOccurrenceOrdinal > MAX_NEXT_ORDINAL ||
			pattern.PresentationOccurrences.size() > 1024u || pattern.Stages.size() > MAX_STAGES_PER_PATTERN ||
			(pattern.strAuthoringStatus == "PRODUCT" && pattern.Stages.size() > MAX_PRODUCT_STAGES_PER_PATTERN))
		{
			outStatus =
				"KoukuSaydon Pattern identity, state, counter, or Stage count is invalid: " + pattern.strPatternId;
			return false;
		}

		if (!Validate_TimelineSelectionGroups(pattern, outStatus))
		{
			return false;
		}

		if (pattern.bEnterCombatOnFinish && pattern.strGateId != "GATE1" && pattern.strGateId != "GATE2" &&
			pattern.strGateId != "GATE3" && pattern.strGateId != "BINGO")
		{
			outStatus = "Combat entry sequences require GATE1, GATE2, GATE3, or BINGO.";
			return false;
		}

		if (!std::isfinite(pattern.fAnimationRootVerticalScale) || pattern.fAnimationRootVerticalScale < 0.0 ||
			pattern.fAnimationRootVerticalScale > 1.0)
		{
			outStatus = "Animation root vertical scale must be finite 0..1.";
			return false;
		}

		if (!std::isfinite(pattern.fAnimationRootHorizontalScale) || pattern.fAnimationRootHorizontalScale < 0.0 ||
			pattern.fAnimationRootHorizontalScale > 1.0)
		{
			outStatus = "Animation root horizontal scale must be finite 0..1.";
			return false;
		}

		if (pattern.ResetBossYawDegrees &&
			(!pattern.bResetBossToSpawn || !std::isfinite(*pattern.ResetBossYawDegrees) ||
			 std::abs(*pattern.ResetBossYawDegrees) > 360.0))
		{
			outStatus = "Pattern reset yaw needs spawn reset and finite -360..360 degrees.";
			return false;
		}

		// 단계 길이를 uint64 ms로 합산하고 stage ID는 패턴 안에서, action ID는 문서 전체에서 중복을 막는다.
		// 애니메이션 occurrence는 단계 시작 기준 offset과 재생 길이로 끝 시각을 검사한다.
		uint64_t patternDurationMs = 0u;
		unordered_set<string> stageIds;
		const string occurrencePrefix = pattern.strPatternId + ".animation.";

		for (const KOUKU_SAYDON_COMPOSITION_STAGE& stage : pattern.Stages)
		{
			if (stage.RetargetTarget && (!stage.bRetargetOnEnter || (*stage.RetargetTarget != "RANDOM_ALIVE" &&
																	 *stage.RetargetTarget != "NEAREST_ALIVE")))
			{
				outStatus = "Stage retargetTarget requires retargetOnEnter and RANDOM_ALIVE or NEAREST_ALIVE.";
				return false;
			}

			patternDurationMs += stage.iDurationMs;

			if (patternDurationMs > MAX_TIME_MS)
			{
				outStatus = "Pattern exceeds 600 seconds.";
				return false;
			}

			// 예외 1. 단계·행동 ID는 각각 유일해야 하며 생성 단계는 번호 소유 범위를 벗어날 수 없다.
			// 예외 2. 단계 종류와 지속 ms가 유효하고 단계·문서 전체가 허용하는 애니메이션 행 수 이내여야 한다. 하나라도 실패하면
			// 단계 오류로 반환한다.
			if (!Is_StableId(stage.strStageId) || !stageIds.insert(stage.strStageId).second ||
				(!expandedIds &&
				 !Try_ParseGeneratedOrdinal(stage.strStageId, GENERATED_STAGE_PREFIX, pattern.iNextStageOrdinal)) ||
				!Is_StableId(stage.strActionId) || !actionIds.insert(stage.strActionId).second ||
				!Is_StageKind(stage.strStageKind) || 0u == stage.iDurationMs || stage.iDurationMs > MAX_TIME_MS ||
				stage.AnimationOccurrences.size() > MAX_OCCURRENCES_PER_STAGE ||
				stage.AnimationOccurrences.size() > MAX_DOCUMENT_OCCURRENCES - totalOccurrences)
			{
				outStatus = "KoukuSaydon Stage identity, clock, or animation count is invalid: " + stage.strStageId;
				return false;
			}

			totalOccurrences += stage.AnimationOccurrences.size();

			for (const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence : stage.AnimationOccurrences)
			{
				const uint64_t endMs = static_cast<uint64_t>(occurrence.iStartOffsetMs) + occurrence.iPlayMs;

				// 예외 1. 발생 ID·배우 프로필·원본 단계와 슬롯이 맞아야 한다. RAW는 원본 행동 번호 0을 쓰며 그 외에는 유효한
				// 참조 리비전이 필요하다.
				// 예외 2. 재생 구간은 정방향이고 단계 안에 있어야 한다. 시작·길이·종료·속도 및 최대 1000 ms인 블렌드가 유효하지
				// 않으면 이 발생을 거절한다.
				if (!Is_StableId(occurrence.strOccurrenceId) ||
					!occurrenceIds.insert(occurrence.strOccurrenceId).second ||
					(!expandedIds && !Try_ParseGeneratedOrdinal(
										 occurrence.strOccurrenceId,
										 occurrencePrefix,
										 pattern.iNextAnimationOrdinal)) ||
					CKoukuSaydonCompositionDocument::Resolve_ActorProfileId(occurrence.strProfileId) !=
						pattern.strActorProfileId ||
					(occurrence.strSourceStageId == "RAW" && 0u != occurrence.iSourceActionId) ||
					!Is_StableId(occurrence.strSourceStageId) || !Is_StableId(occurrence.strSourceSlotId) ||
					(occurrence.strSourceStageId != "RAW" && !Is_LowerSha256(occurrence.strReferenceRevision)) ||
					!Is_StableId(occurrence.strRuntimeClip) || occurrence.iStartOffsetMs > MAX_TIME_MS ||
					occurrence.iSourceStartMs > MAX_TIME_MS || occurrence.iSourceEndMs > MAX_TIME_MS ||
					(occurrence.iSourceEndMs && occurrence.iSourceEndMs <= occurrence.iSourceStartMs) ||
					0u == occurrence.iPlayMs || occurrence.iPlayMs > MAX_TIME_MS || occurrence.iBlendInMs > 1000u ||
					occurrence.iBlendInMs > occurrence.iPlayMs || !std::isfinite(occurrence.fPlayRate) ||
					occurrence.fPlayRate < 0.01f || occurrence.fPlayRate > 16.f ||
					!Is_EndPolicy(occurrence.strEndPolicy) || endMs > stage.iDurationMs)
				{
					outStatus =
						"KoukuSaydon animation occurrence identity or timing is invalid: " + occurrence.strOccurrenceId;
					return false;
				}
			}
		}

		if (pattern.iDurationMs && patternDurationMs > pattern.iDurationMs)
		{
			outStatus = "Explicit Pattern duration is shorter than its Stages: " + pattern.strPatternId;
			return false;
		}

		// 명시한 패턴 길이가 있으면 그것을 사용하고, 없으면 단계 길이 합을 사용한다.
		// 자식 패턴 배치는 여기서 ID/시간 형식만 보고 참조 대상의 존재는 후속 연결 검사에 맡긴다.
		const auto lifetime = pattern.iDurationMs ? pattern.iDurationMs : patternDurationMs;

		for (const auto& row : pattern.PatternOccurrences)
		{
			if (!Is_StableId(row.strOccurrenceId) ||
				(!expandedIds && !Try_ParseGeneratedOrdinal(
									 row.strOccurrenceId,
									 pattern.strPatternId + ".pattern.",
									 pattern.iNextPatternOccurrenceOrdinal)) ||
				!occurrenceIds.insert(row.strOccurrenceId).second || !Is_StableId(row.strPatternId) ||
				!row.iDurationMs || uint64_t(row.iStartMs) + row.iDurationMs > lifetime)
			{
				outStatus = "Invalid Pattern occurrence identity or window: " + row.strOccurrenceId;
				return false;
			}
		}

		// 애니메이션 시작 시각을 패턴 시계로 모아 정렬한다. blend-in이 있는 행은
		// 정렬상 바로 앞 행의 종료와 시작이 같아야 하며, 이 표는 입력 배열 순서를 바꾸지 않는다.
		vector<pair<uint64_t, const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE*>> animationOrder;
		uint64_t stageOrigin = 0u;

		// 판단 9. animationOrder에 넣을 값은 pattern.Stages의 각 항목에서 가져온다.
		for (const auto& stage : pattern.Stages)
		{
			// 판단 9-1. animationOrder에 넣을 값은 stage.AnimationOccurrences의 각 항목에서 가져온다.
			for (const auto& row : stage.AnimationOccurrences)
			{
				animationOrder.emplace_back(stageOrigin + row.iStartOffsetMs, &row);
			}

			stageOrigin += stage.iDurationMs;
		}

		std::sort(
			animationOrder.begin(),
			animationOrder.end(),
			[](const auto& a, const auto& b)
			{
				return a.first < b.first;
			});

		for (size_t i = 0; i < animationOrder.size(); ++i)
		{
			if (!animationOrder[i].second->iBlendInMs)
			{
				continue;
			}

			if (i == 0 ||
				animationOrder[i - 1].first + animationOrder[i - 1].second->iPlayMs != animationOrder[i].first)
			{
				outStatus = "Animation blend requires an adjacent previous occurrence: " +
							animationOrder[i].second->strOccurrenceId;
				return false;
			}
		}
	}

	// Logic 구간은 패턴 시작 기준이다. 명시한 패턴 길이가 있으면 그 길이, 없으면 단계 길이의 합으로 검사한다.
	// PRODUCT의 실행 정의와 이름만 만든 DRAFT 정의를 구분하여 미완성 판정을 제품 패턴에 넣지 않는다.
	vector<pair<string, string>> followupTargets;

	for (const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern : document.Patterns)
	{
		if (!pattern.strLoadError.empty())
		{
			continue;
		}

		const bool_t product = "PRODUCT" == pattern.strAuthoringStatus;
		uint64_t lifetimeMs = 0u;

		for (const KOUKU_SAYDON_COMPOSITION_STAGE& stage : pattern.Stages)
		{
			lifetimeMs += stage.iDurationMs;
		}

		if (pattern.iDurationMs)
		{
			lifetimeMs = pattern.iDurationMs;
		}

		// 절대 Boss Motion은 시작/끝·키·고정 yaw를 사용하므로 단계 진입 재선택과 spawn reset을 함께 허용하지 않는다.
		// 키가 없는 직선 경로는 양 끝 Y가 같아야 한다.
		if (pattern.BossMotion)
		{
			const auto& motion = *pattern.BossMotion;

			if (std::any_of(
					pattern.Stages.begin(),
					pattern.Stages.end(),
					[](const auto& stage)
					{
						return stage.bRetargetOnEnter;
					}))
			{
				outStatus = "Stage retargetOnEnter cannot share a Pattern with fixed-yaw Boss Motion.";
				return false;
			}

			if (pattern.bResetBossToSpawn || pattern.ResetBossYawDegrees || motion.iStartMs >= motion.iEndMs ||
				motion.iEndMs > lifetimeMs || !Valid_PresentationVector(motion.StartPosition, -100000.0, 100000.0) ||
				!Valid_PresentationVector(motion.EndPosition, -100000.0, 100000.0) ||
				(motion.Keys.empty() && motion.StartPosition[1] != motion.EndPosition[1]) ||
				!Valid_BossMotionKeys(motion) || !std::isfinite(motion.fYawDegrees) ||
				std::abs(motion.fYawDegrees) > 360.0)
			{
				outStatus =
					"Boss Motion needs a valid interval, matching ordered key endpoints (or equal linear base Y), and no spawn reset.";
				return false;
			}
		}

		if (pattern.PatternOccurrences.empty())
		{
			vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> blendWindows;

			if (!CKoukuSaydonCompositionDocument::Try_ResolveAnimationBlendWindows(
					document,
					pattern,
					blendWindows,
					outStatus))
			{
				return false;
			}
		}

		// 표현 배치를 먼저 검사해 region과 선택 그룹을 모은 뒤 Logic에서 참조한다.
		// 고정 SHOWTIME 그룹 이름은 비활성 Logic 배치도 포함해 수집한다.
		unordered_set<string> regionIds;
		unordered_set<string> companionWorldBoxes;
		unordered_map<string, pair<const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE*, size_t>> selectionGroups;
		unordered_set<string> fixedSoundGroups, groupsWithSound;

		for (const auto& box : pattern.LogicOccurrences)
		{
			const auto* owner = findLogic(box.strLogicId);

			if (owner && owner->strLogicType == "DURATION" && owner->strJudgementKind == "SHOWTIME_PLAYER_TARGETS" &&
				!owner->Tracking.strFixedSelectionGroupId.empty())
			{
				fixedSoundGroups.insert(owner->Tracking.strFixedSelectionGroupId);
			}
		}

		// 판단 10. 표현 배치의 공통 시간·TRS·fade·리소스 참조를 먼저 검사한다.
		// 이후 종류별 부착 규칙은 여기서 찾은 리소스와 같은 패턴의 배치들을 차용한다.
		for (const auto& row : pattern.PresentationOccurrences)
		{
			const uint64_t endMs = static_cast<uint64_t>(row.iStartMs) + row.iDurationMs;

			if (row.Sound.iSoundSourceStartMs &&
				(row.Sound.iSoundSourceStartMs > MAX_TIME_MS || !presentationResources.contains(row.strResourceId) ||
				 presentationResources.at(row.strResourceId)->eKind != KOUKU_SAYDON_PRESENTATION_KIND::SOUND))
			{
				outStatus = "Sound Source In belongs only to SOUND occurrences.";
				return false;
			}

			// 예외 1. 연출 발생은 실제 자원과 유일한 ID에 연결돼야 한다. 양의 길이, 패턴 수명 안의 끝 시각, 그 길이를 넘지
			// 않는 페이드를 차례로 확인한다.
			// 예외 2. 위치·회전·배율, 디졸브 시작/끝, 음량과 밝기가 범위 안에 있어야 한다. 본 대상은 BODY나 WEAPON이며
			// 본 이름을 지정했으면 안정 ID여야 한다.
			if (!Is_StableId(row.strOccurrenceId) ||
				(!expandedIds && !Try_ParseGeneratedOrdinal(
									 row.strOccurrenceId,
									 pattern.strPatternId + ".presentation.",
									 pattern.iNextPresentationOccurrenceOrdinal)) ||
				!occurrenceIds.insert(row.strOccurrenceId).second ||
				!presentationResources.contains(row.strResourceId) || row.iDurationMs == 0u || endMs > lifetimeMs ||
				endMs > MAX_TIME_MS ||
				static_cast<uint64_t>(row.Effect.iFadeInMs) + row.Effect.iFadeOutMs > row.iDurationMs ||
				!Valid_PresentationVector(row.Transform.PositionOffset, -100000.0, 100000.0) ||
				!Valid_PresentationVector(row.Transform.RotationDegrees, -36000.0, 36000.0) ||
				!Valid_PresentationVector(row.Transform.Scale, 0.001, 10000.0) ||
				!std::isfinite(row.Effect.fDissolveStart) || row.Effect.fDissolveStart < 0.0 ||
				row.Effect.fDissolveStart > 1.0 || !std::isfinite(row.Effect.fDissolveEnd) ||
				row.Effect.fDissolveEnd < row.Effect.fDissolveStart || row.Effect.fDissolveEnd > 1.0 ||
				!std::isfinite(row.Sound.fVolume) || row.Sound.fVolume < 0.0 || row.Sound.fVolume > 1.0 ||
				!std::isfinite(row.Effect.fBrightnessMultiplier) || row.Effect.fBrightnessMultiplier < 0.0 ||
				row.Effect.fBrightnessMultiplier > 16.0 ||
				(row.Anchor.strBoneTarget != "BODY" && row.Anchor.strBoneTarget != "WEAPON") ||
				(!row.Anchor.strBone.empty() && !Is_StableId(row.Anchor.strBone)))
			{
				outStatus = "Invalid presentation occurrence or window: " + row.strOccurrenceId;
				return false;
			}

			const bool_t knownSymbol =
				row.Card.strCardSymbol == "NONE" || std::any_of(
														KOUKU_SAYDON_CARD_SYMBOLS.begin(),
														KOUKU_SAYDON_CARD_SYMBOLS.end(),
														[&](const char* symbol)
														{
															return row.Card.strCardSymbol == symbol;
														});

			// 판단 10-2. regionIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if ((!row.Card.strRegionId.empty() &&
				 (!Is_StableId(row.Card.strRegionId) || !regionIds.insert(row.Card.strRegionId).second)) ||
				!knownSymbol ||
				(row.Card.strCardColor != "NONE" && row.Card.strCardColor != "RED" &&
				 row.Card.strCardColor != "BLACK") ||
				(row.Anchor.strAnchorKind != "BOSS" && row.Anchor.strAnchorKind != "WORLD" &&
				 row.Anchor.strAnchorKind != "PLAYER" && row.Anchor.strAnchorKind != "MAP") ||
				(!row.Anchor.strWorldId.empty() && !worldIds.contains(row.Anchor.strWorldId)) ||
				(row.Anchor.strAnchorKind != "WORLD" && !row.Anchor.strWorldId.empty()))
			{
				outStatus = "Invalid region identity, card or anchor: " + row.strOccurrenceId;
				return false;
			}

			const auto* resource = presentationResources.at(row.strResourceId);

			if (row.Effect.iEffectSourceStartMs && (resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
													row.Effect.iEffectSourceStartMs >= resource->iDurationMs ||
													row.Effect.iEffectSourceStartMs > MAX_TIME_MS))
			{
				outStatus = "Effect Source In must be inside an Effect resource lifetime.";
				return false;
			}

			if (!row.Effect.EffectSourceTimeKeys.empty() &&
				(resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
				 (resource->strResourceKind != "GROUP" && resource->strResourceKind != "LEAF" &&
				  resource->strResourceKind != "V1_EFFECT" && resource->strResourceKind != "V1_ELEMENT") ||
				 !row.Has_ValidEffectSourceTimeKeys(resource->iDurationMs)))
			{
				outStatus = "Effect source clock requires monotonic keys covering a fixed MAP occurrence.";
				return false;
			}

			// 판단 10-3. 출생 위치를 다른 표현 배치에서 빌리면 같은 패턴의 독립 고정 BOSS Effect를 요구한다.
			// 원본 시작은 현재 시작보다 늦을 수 없고, 원본이 다시 다른 출생 anchor를 참조할 수는 없다.
			if (!row.Anchor.strAnchorPresentationOccurrenceId.empty())
			{
				const auto source = std::find_if(
					pattern.PresentationOccurrences.begin(),
					pattern.PresentationOccurrences.end(),
					[&](const auto& other)
					{
						return other.strOccurrenceId == row.Anchor.strAnchorPresentationOccurrenceId;
					});

				// 판단 10-3-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
				if (!Is_StableId(row.Anchor.strAnchorPresentationOccurrenceId) ||
					(resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER &&
					 resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT) ||
					row.Anchor.strAnchorPresentationOccurrenceId == row.strOccurrenceId ||
					row.Anchor.strAnchorKind != "BOSS" || row.Anchor.bFollowBoss || !row.Anchor.strBone.empty() ||
					row.Anchor.strBoneTarget != "BODY" || source == pattern.PresentationOccurrences.end() ||
					!presentationResources.contains(source->strResourceId) ||
					presentationResources.at(source->strResourceId)->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
					source->Anchor.strAnchorKind != "BOSS" || source->Anchor.bFollowBoss ||
					!source->Anchor.strBone.empty() || source->Anchor.strBoneTarget != "BODY" ||
					source->iStartMs > row.iStartMs || !source->Anchor.strAnchorPresentationOccurrenceId.empty())
				{
					outStatus =
						"Birth anchor source requires an earlier independent fixed BOSS Effect in the same Pattern: " +
						row.strOccurrenceId;
					return false;
				}
			}

			// 선형 Collider에는 종료 위치/크기를 요구한다. LINEAR CIRCLE/CYLINDER는 시작·끝 X/Z 배율을 맞춘다.
			// 속이 빈 형상은 시작 X/Z를 맞추고 LINEAR일 때 끝 X/Z도 검사한다. 여기서 충돌을 계산하지 않는다.
			if ((row.ColliderMotion.strColliderMotion != "STATIC" &&
				 row.ColliderMotion.strColliderMotion != "LINEAR") ||
				(row.ColliderMotion.strColliderMotion == "LINEAR" &&
				 (resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER ||
				  !Valid_PresentationVector(row.ColliderMotion.ColliderEndPositionOffset, -100000.0, 100000.0) ||
				  !Valid_PresentationVector(row.ColliderMotion.ColliderEndScale, 0.001, 10000.0) ||
				  ((resource->Collider.strShape == "CIRCLE" || resource->Collider.strShape == "CYLINDER") &&
				   (std::abs(row.Transform.Scale[0] - row.Transform.Scale[2]) > .0001 ||
					std::abs(row.ColliderMotion.ColliderEndScale[0] - row.ColliderMotion.ColliderEndScale[2]) >
						.0001)) ||
				  (resource->Collider.fInnerRadiusM > 0.0 &&
				   std::abs(row.ColliderMotion.ColliderEndScale[0] - row.ColliderMotion.ColliderEndScale[2]) > .0001))))
			{
				outStatus = "Collider motion requires valid end position and positive end size.";
				return false;
			}

			if (resource->Collider.fInnerRadiusM > 0.0 &&
				std::abs(row.Transform.Scale[0] - row.Transform.Scale[2]) > .0001)
			{
				outStatus = "Hollow Collider requires equal X/Z scale: " + row.strOccurrenceId;
				return false;
			}

			// 판단 10-4. Camera shot은 월드 좌표를 소유하고 Sound는 Object에 부착하지 않는다.
			// V1 이펙트의 길이 맞춤과 반복 옵션은 서로 배타적이다.
			// 이 검사 뒤에서 표현 종류마다 실제로 허용하는 anchor와 부착 필드를 좁힌다.
			if ((row.Effect.bFitEffectToDuration || row.Effect.bLoopEffectToDuration) &&
				(resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
				 (resource->strResourceKind != "V1_EFFECT" && resource->strResourceKind != "V1_ELEMENT")))
			{
				outStatus = "Effect lifetime controls require a V1 Effect resource.";
				return false;
			}

			if (row.Effect.bFitEffectToDuration && row.Effect.bLoopEffectToDuration)
			{
				outStatus = "Effect lifetime cannot stretch and loop simultaneously.";
				return false;
			}

			const bool objectAnchored = resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
										resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::LIGHT ||
										resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER;

			if (objectAnchored && row.Anchor.strAnchorKind == "WORLD" && row.Anchor.strWorldId.empty())
			{
				outStatus =
					"World Object anchor requires a worldId; fixed world coordinates use MAP: " + row.strOccurrenceId;
				return false;
			}

			// 판단 10-5. 선택 그룹은 선택과 시간 이동에 쓰는 저작 메타데이터다. Collider마다 본·추종·시작 프레임을
			// 유지하며 공통 좌표계 검사는 geometry 편집에서만 한다. 고정 SHOWTIME의 종류 혼합 예외는 유지한다.
			if (!row.strSelectionGroupId.empty())
			{
				const bool fixedSound = resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND &&
										fixedSoundGroups.contains(row.strSelectionGroupId) &&
										row.Anchor.strAnchorKind == "MAP" && !row.Anchor.bFollowBoss;

				// 판단 10-5-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
				if ((resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER &&
					 resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
					 resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::SOUND) ||
					!Is_StableId(row.strSelectionGroupId))
				{
					outStatus = "Selection Group requires Effect, Collider or Sound: " + row.strOccurrenceId;
					return false;
				}

				if (fixedSound)
				{
					groupsWithSound.insert(row.strSelectionGroupId);
				}

				auto& group = selectionGroups[row.strSelectionGroupId];

				if (nullptr == group.first)
				{
					group.first = &row;
				}

				const auto& first = *group.first;
				const auto* firstResource = presentationResources.at(first.strResourceId);
				const bool fixedVisualMix = firstResource && fixedSoundGroups.contains(row.strSelectionGroupId) &&
											(firstResource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
											 firstResource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND) &&
											(resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
											 resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND);

				if (!firstResource || (firstResource->eKind != resource->eKind && !fixedVisualMix))
				{
					outStatus = "Selection Group cannot mix resource kinds outside fixed SHOWTIME groups: " +
								row.strSelectionGroupId;
					return false;
				}

				++group.second;
			}

			// 무기 본·World 본·본 회전 정책을 따로 검사한다. World 본은 추종 BODY Collider여야 하며
			// World 이펙트 track을 지정하면 정확한 World 배치 ID와 BONE 회전도 필요하다.
			if (row.Anchor.strBoneTarget != "BODY" &&
				((resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER &&
				  resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT) ||
				 row.Anchor.strAnchorKind != "BOSS" || row.Anchor.strBone.empty()))
			{
				outStatus = "WEAPON Bone anchors require a boss Collider and an explicit weapon bone.";
				return false;
			}

			const bool worldBoneCollider = resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER &&
										   row.Anchor.strAnchorKind == "WORLD" && row.Anchor.bFollowBoss &&
										   row.Anchor.strBoneTarget == "BODY" && !row.Anchor.strBone.empty();

			// 판단 10-6. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
			if (!row.Anchor.strWorldEffectTrackId.empty() &&
				(!Is_StableId(row.Anchor.strWorldEffectTrackId) || !worldBoneCollider ||
				 row.Anchor.strBoneRotation != "BONE" || row.Anchor.strWorldOccurrenceId.empty()))
			{
				outStatus =
					"World Effect track requires an exact World occurrence and following WORLD BODY bone Collider with BONE rotation: " +
					row.strOccurrenceId;
				return false;
			}

			if (row.Anchor.strAnchorKind == "WORLD" && !row.Anchor.strBone.empty() && !worldBoneCollider)
			{
				outStatus = "WORLD bones require a following BODY Collider.";
				return false;
			}

			if (row.Anchor.strBoneRotation != "TARGET_YAW" &&
				(row.Anchor.strBoneRotation != "BONE" ||
				 (resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
				  resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER) ||
				 (row.Anchor.strAnchorKind != "BOSS" && !worldBoneCollider) || row.Anchor.strBone.empty() ||
				 (resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER && !row.Anchor.bFollowBoss)))
			{
				outStatus = "Bone rotation requires a boss Effect or following Collider with an explicit bone: " +
							row.strOccurrenceId;
				return false;
			}

			// Light의 밝기/배율/PLAYER 추종 조건, Subtitle의 고정 MAP 조건과
			// MAP Effect/Collider/Sound의 비부착 조건을 각 종류에 맞춰 검사한다.
			if ((resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::LIGHT &&
				 (row.Anchor.strAnchorKind == "PLAYER" ||
				  (row.Anchor.strAnchorKind == "MAP" && resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
				   resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER &&
				   resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE &&
				   resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::SOUND) ||
				  row.Effect.fBrightnessMultiplier != 1.0)) ||
				(resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::LIGHT &&
				 (row.Transform.Scale != array<double, 3u>{1.0, 1.0, 1.0} ||
				  (row.Anchor.strAnchorKind != "BOSS" && !row.Anchor.strBone.empty()) ||
				  (row.Anchor.strAnchorKind == "PLAYER" && !row.Anchor.bFollowBoss))))
			{
				outStatus = "Invalid Light anchor, scale, bone or brightness: " + row.strOccurrenceId;
				return false;
			}

			if (resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE &&
				(row.Anchor.strAnchorKind != "MAP" || row.Anchor.bFollowBoss || !row.Anchor.strBone.empty() ||
				 !row.Anchor.strWorldId.empty() || !row.Anchor.strWorldOccurrenceId.empty() ||
				 row.Anchor.iWorldEmissionIndex != 0u))
			{
				outStatus = "Subtitle requires a fixed MAP anchor without a bone or World occurrence.";
				return false;
			}

			if ((resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
				 resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER ||
				 resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND) &&
				row.Anchor.strAnchorKind == "MAP" &&
				(row.Anchor.bFollowBoss || !row.Anchor.strBone.empty() || row.Anchor.strBoneTarget != "BODY" ||
				 !row.Anchor.strWorldId.empty() || !row.Anchor.strWorldOccurrenceId.empty() ||
				 ((resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER ||
				   resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND) &&
				  row.Anchor.iWorldEmissionIndex != 0u)))
			{
				outStatus = "MAP Effect/Collider/Sound requires a fixed position without a bone or World occurrence.";
				return false;
			}

			// 판단 10-7. World 배치를 지정한 표현은 같은 패턴에서 해당 배치와 World 정의를 찾는다.
			// 비 WORLD Effect는 World 배치마다 같은 동반 리소스로 한 번만 연결하고, WORLD 부착은 정의와 anchor를 맞춘다.
			if (!row.Anchor.strWorldOccurrenceId.empty())
			{
				const auto owner = std::find_if(
					pattern.WorldOccurrences.begin(),
					pattern.WorldOccurrences.end(),
					[&](const auto& box)
					{
						return box.strOccurrenceId == row.Anchor.strWorldOccurrenceId;
					});
				const auto world = owner == pattern.WorldOccurrences.end()
									   ? document.Worlds.end()
									   : std::find_if(
											 document.Worlds.begin(),
											 document.Worlds.end(),
											 [&](const auto& value)
											 {
												 return value.strWorldId == owner->strWorldId;
											 });

				// 판단 10-7-1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
				if (!Is_StableId(row.Anchor.strWorldOccurrenceId) || world == document.Worlds.end())
				{
					outStatus =
						"Presentation needs an existing World occurrence in the same Pattern: " + row.strOccurrenceId;
					return false;
				}

				if (resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT && row.Anchor.strAnchorKind != "WORLD")
				{
					// 판단 10-7-2. companionWorldBoxes의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
					if (world->strCompanionEffectResourceId != row.strResourceId ||
						!companionWorldBoxes.insert(row.Anchor.strWorldOccurrenceId).second)
					{
						outStatus = "Effect companion needs one matching World box/resource in the same Pattern: " +
									row.strOccurrenceId;
						return false;
					}
				}
				else if (
					(resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER &&
					 resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::LIGHT &&
					 resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT) ||
					row.Anchor.strAnchorKind != "WORLD" || row.Anchor.strWorldId != owner->strWorldId)
				{
					outStatus = "WORLD presentation occurrence must match its World definition and anchor.";
					return false;
				}
			}

			// WORLD Light는 지정한 World ID와 선택 배치 ID로 정확히 하나의 배치를 찾을 수 있어야 한다.
			if (resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::LIGHT && row.Anchor.strAnchorKind == "WORLD")
			{
				const auto matches = std::count_if(
					pattern.WorldOccurrences.begin(),
					pattern.WorldOccurrences.end(),
					[&](const auto& worldBox)
					{
						return worldBox.strWorldId == row.Anchor.strWorldId &&
							   (row.Anchor.strWorldOccurrenceId.empty() ||
								worldBox.strOccurrenceId == row.Anchor.strWorldOccurrenceId);
					});

				if (row.Anchor.strWorldId.empty() || matches != 1)
				{
					outStatus = "WORLD Light needs one exact World occurrence in this Pattern.";
					return false;
				}
			}

			// Logic에 연결한 Collider는 허용된 판정 종류와 시작/기간이 정확히 같아야 한다.
			// 무적 영역과 접촉 trigger는 이 공통 연결 조건에 고정 MAP 또는 추종/World 조건을 추가한다.
			if (!row.Anchor.strLogicOccurrenceId.empty())
			{
				const auto linked = std::find_if(
					pattern.LogicOccurrences.begin(),
					pattern.LogicOccurrences.end(),
					[&](const auto& box)
					{
						return box.strOccurrenceId == row.Anchor.strLogicOccurrenceId;
					});
				const auto* owner = linked == pattern.LogicOccurrences.end() ? nullptr : findLogic(linked->strLogicId);

				// 판단 10-8. owner의 멤버 strJudgementKind에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER || nullptr == owner ||
					!Kouku_LogicAcceptsColliders(*owner) || linked->iStartMs != row.iStartMs ||
					linked->iDurationMs != row.iDurationMs)
				{
					outStatus = "Collider link needs an existing Duration/Trigger window with identical timing: " +
								row.strOccurrenceId;
					return false;
				}

				if (owner->strJudgementKind == "INVULNERABILITY_ZONE" &&
					(row.Anchor.strAnchorKind != "MAP" || row.Anchor.bFollowBoss || !row.Anchor.strBone.empty() ||
					 row.Anchor.strBoneTarget != "BODY"))
				{
					outStatus = "INVULNERABILITY_ZONE requires fixed MAP Colliders.";
					return false;
				}

				if (owner->strTriggerKind == "OBJECT_CONTACT" &&
					((row.Anchor.strAnchorKind == "WORLD" &&
					  (!row.Anchor.strBone.empty() || row.Anchor.strBoneTarget != "BODY")) ||
					 (row.Anchor.strAnchorKind == "BOSS" && !row.Anchor.bFollowBoss)))
				{
					outStatus =
						"OBJECT_CONTACT Collider must follow its boss Bone/pivot or use a WORLD track without a Bone.";
					return false;
				}
			}

			const bool_t rouletteRegion = resource->Collider.strColliderKind == "ROULETTE_CARD_REGION";

			if (product && ((objectAnchored && row.Anchor.strAnchorKind == "WORLD" && row.Anchor.strWorldId.empty()) ||
							(rouletteRegion && (row.Card.strRegionId.empty() || row.Card.strCardSymbol == "NONE" ||
												row.Card.strCardColor == "NONE" ||
												row.Anchor.strAnchorKind != "WORLD" || row.Anchor.strWorldId.empty()))))
			{
				outStatus = "PRODUCT roulette region needs an explicit World, region ID, symbol and color: " +
							row.strOccurrenceId;
				return false;
			}
		}

		// 그룹의 첫 리소스가 Collider/Sound이면 두 배치 이상을 요구한다.
		// 고정 SHOWTIME Sound가 있던 그룹에는 고정 MAP Effect도 하나 이상 있어야 한다.
		for (const auto& [groupId, group] : selectionGroups)
		{
			const auto groupKind = presentationResources.at(group.first->strResourceId)->eKind;

			if (group.second < 2u && (groupKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER ||
									  groupKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND))
			{
				outStatus = "Collider/Sound Selection Group requires at least two boxes in one Pattern: " + groupId;
				return false;
			}

			if (groupsWithSound.contains(groupId) &&
				std::none_of(
					pattern.PresentationOccurrences.begin(),
					pattern.PresentationOccurrences.end(),
					[&](const auto& member)
					{
						return member.strSelectionGroupId == groupId && member.Anchor.strAnchorKind == "MAP" &&
							   !member.Anchor.bFollowBoss &&
							   presentationResources.at(member.strResourceId)->eKind ==
								   KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
					}))
			{
				outStatus = "Fixed SHOWTIME Sound group requires at least one MAP Effect.";
				return false;
			}
		}

		// 다음 순회는 Logic 배치의 ID·수명과 참조 정의를 확인하고 종류별 소유 관계를 검사한다.
		// 잡기 offset·돌진 구간·룰렛 World 목록은 현재 패턴 안에서만 누적한다.
		unordered_set<string> logicBoxIds;
		optional<array<double, 3u>> captureGrip;
		vector<string> rouletteInstances;
		vector<pair<uint64_t, uint64_t>> chargeWindows;
		const string logicPrefix = pattern.strPatternId + ".logic.";

		// 판단 11. pattern.LogicOccurrences에서 id에 대응하는 항목을 찾기 위해 box를 하나씩 대조한다.
		for (const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& box : pattern.LogicOccurrences)
		{
			const uint64_t boxEndMs = static_cast<uint64_t>(box.iStartMs) + box.iDurationMs;

			// 판단 11-1. logicBoxIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!Is_StableId(box.strOccurrenceId) || (!expandedIds && !box.strOccurrenceId.starts_with(logicPrefix)) ||
				(!expandedIds &&
				 !Try_ParseGeneratedOrdinal(box.strOccurrenceId, logicPrefix, pattern.iNextLogicOccurrenceOrdinal)) ||
				!logicBoxIds.insert(box.strOccurrenceId).second || !logicIds.contains(box.strLogicId) ||
				box.iStartMs > MAX_TIME_MS || 0u == box.iDurationMs || boxEndMs > MAX_TIME_MS || boxEndMs > lifetimeMs)
			{
				outStatus =
					"KoukuSaydon Logic box identity, Logic reference, or window exceeds the Pattern lifetime: " +
					box.strOccurrenceId;
				return false;
			}

			const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& owner = *findLogic(box.strLogicId);

			// 판단 11-2. 입장 이펙트 ID는 같은 패턴의 고정 MAP Effect여야 하며 해당 trigger보다 먼저 시작할 수 없다.
			for (const auto& id : owner.PlayerEffects.PlayerEntryEffectOccurrenceIds)
			{
				const auto row = std::find_if(
					pattern.PresentationOccurrences.begin(),
					pattern.PresentationOccurrences.end(),
					[&](const auto& value)
					{
						return value.strOccurrenceId == id;
					});

				// 판단 11-2-1. pattern.PresentationOccurrences의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
				if (row == pattern.PresentationOccurrences.end() ||
					!presentationResources.contains(row->strResourceId) ||
					presentationResources.at(row->strResourceId)->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
					row->Anchor.strAnchorKind != "MAP" || row->Anchor.bFollowBoss || !row->Anchor.strBone.empty() ||
					row->Anchor.strBoneTarget != "BODY" || !row->Anchor.strWorldId.empty() ||
					!row->Anchor.strWorldOccurrenceId.empty() || row->Anchor.iWorldEmissionIndex != 0u ||
					!row->Anchor.strLogicOccurrenceId.empty() || row->iStartMs < box.iStartMs)
				{
					outStatus =
						"Card maze entry requires same-pattern fixed MAP Effects starting at or after the staging Trigger: " +
						id;
					return false;
				}
			}

			// 폭탄 시험은 서로 다른 body/explosion/sector 템플릿을 같은 패턴에서 찾는다.
			// body와 explosion은 같은 고정 MAP 위치, sector는 본 없는 BOSS 추종 Effect여야 한다.
			if (!owner.Bomb.strBombPresentationOccurrenceId.empty())
			{
				const auto findRow = [&](const string& id) -> const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE*
				{
					const auto found = std::find_if(
						pattern.PresentationOccurrences.begin(),
						pattern.PresentationOccurrences.end(),
						[&](const auto& row)
						{
							return row.strOccurrenceId == id;
						});

					return found == pattern.PresentationOccurrences.end() ? nullptr : &*found;
				};
				const auto* body = findRow(owner.Bomb.strBombPresentationOccurrenceId);
				const auto* explosion = findRow(owner.Bomb.strBombExplosionPresentationOccurrenceId);
				const auto* sector = findRow(owner.Bomb.strBombSectorPresentationOccurrenceId);
				const auto eligible = [&](const auto* row, const bool following)
				{
					// 판단 11-3. row의 멤버 strResourceId에 접근하기 전에 참조할 대상이 있는지 확인한다.
					if (!row || !presentationResources.contains(row->strResourceId))
					{
						return false;
					}

					const auto* resource = presentationResources.at(row->strResourceId);

					return resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
						   (resource->strResourceKind == "V1_EFFECT" || resource->strResourceKind == "V1_ELEMENT") &&
						   row->Anchor.strAnchorKind == (following ? "BOSS" : "MAP") &&
						   row->Anchor.bFollowBoss == following && row->Anchor.strBone.empty() &&
						   row->Anchor.strBoneTarget == "BODY" && row->Anchor.strWorldId.empty() &&
						   row->Anchor.strWorldOccurrenceId.empty() && row->Anchor.iWorldEmissionIndex == 0u &&
						   row->Anchor.strLogicOccurrenceId.empty() &&
						   row->Anchor.strAnchorPresentationOccurrenceId.empty();
				};

				if (!eligible(body, false) || !eligible(explosion, false) || !eligible(sector, true) ||
					body == explosion || body == sector || explosion == sector ||
					body->Transform.PositionOffset != explosion->Transform.PositionOffset)
				{
					outStatus =
						"Bomb test needs distinct same-pattern V1 body/explosion at one fixed MAP position and a following BOSS sector.";
					return false;
				}

				// 판단 11-4. 폭탄 구간은 34ms보다 길고 끝 취소가 없어야 한다. sector는 전체 Logic 구간을 덮고
				// 수평 방향을 유지하며 정의 반경×축 배율과 위치 offset을 1000m 안으로 제한한다.
				if (box.iDurationMs <= 34u || box.bCancelAtEnd || body->iStartMs >= boxEndMs ||
					sector->iStartMs > box.iStartMs || uint64_t(sector->iStartMs) + sector->iDurationMs < boxEndMs ||
					sector->Transform.RotationDegrees[0] != 0.0 || sector->Transform.RotationDegrees[2] != 0.0 ||
					owner.Bomb.fBombSectorRadiusM * sector->Transform.Scale[0] > 1000.0 ||
					owner.Bomb.fBombSectorRadiusM * sector->Transform.Scale[2] > 1000.0 ||
					std::any_of(
						sector->Transform.PositionOffset.begin(),
						sector->Transform.PositionOffset.end(),
						[](double v)
						{
							return std::abs(v) > 1000.0;
						}))
				{
					outStatus =
						"Bomb sector requires an unclipped Duration >34 ms, an existing bomb, full-window upright sector, axes and local position within 1000 m.";
					return false;
				}

				// 판단 11-5. 폭탄 body/explosion의 다른 선택 소유자와 SHOWTIME 중복을 검사하고 세 템플릿의 폭탄 소유도 독점시킨다.
				// 활성 조건은 검사마다 다르다. 일반 선택 소유와 다른 폭탄 참조는 상대 배치의 비활성만으로 제외하지 않는다.
				for (const auto& other : pattern.LogicOccurrences)
				{
					if (&other == &box)
					{
						continue;
					}

					const auto* definition = findLogic(other.strLogicId);

					// 판단 11-5-1. definition의 멤버 SelectedFlight에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
					if (!definition)
					{
						continue;
					}

					if (box.bEnabled)
					{
						for (const auto* visual : {body, explosion})
						{
							const bool selected =
								!visual->strSelectionGroupId.empty() &&
								definition->SelectedFlight.strSelectedEffectGroupId == visual->strSelectionGroupId;
							const bool showtime =
								other.bEnabled && definition->strJudgementKind == "SHOWTIME_PLAYER_TARGETS" &&
								((!visual->strSelectionGroupId.empty() &&
								  definition->Tracking.strFixedSelectionGroupId == visual->strSelectionGroupId) ||
								 definition->Tracking.strTrackingPresentationOccurrenceId == visual->strOccurrenceId ||
								 std::any_of(
									 definition->RandomVolley.RandomVolleyOccurrenceSets.begin(),
									 definition->RandomVolley.RandomVolleyOccurrenceSets.end(),
									 [&](const auto& volley)
									 {
										 return std::find(volley.begin(), volley.end(), visual->strOccurrenceId) !=
												volley.end();
									 }));

							if (selected || showtime)
							{
								outStatus = "Bomb Effect cannot also belong to another targeted visual owner.";
								return false;
							}
						}
					}

					for (const auto* id :
						 {&definition->Bomb.strBombPresentationOccurrenceId,
						  &definition->Bomb.strBombExplosionPresentationOccurrenceId,
						  &definition->Bomb.strBombSectorPresentationOccurrenceId})
					{
						if (!id->empty() && (*id == body->strOccurrenceId || *id == explosion->strOccurrenceId ||
											 *id == sector->strOccurrenceId))
						{
							outStatus = "Bomb Effect references require one exclusive Logic window owner.";
							return false;
						}
					}
				}
			}

			// 판단 11-6. 연결 전 Draft만 빈 Effect 참조를 보존한다. 명시한 참조와 Product는 전체 구간을 덮는 BOSS 추종 Effect가 필요하다.
			// 양쪽 배치가 활성화된 무작위 대상 구간끼리만 시간 겹침을 거부한다.
			if (owner.strJudgementKind == "BOSS_RANDOM_TARGET")
			{
				const auto tracking = std::find_if(
					pattern.PresentationOccurrences.begin(),
					pattern.PresentationOccurrences.end(),
					[&](const auto& row)
					{
						return row.strOccurrenceId == owner.Tracking.strTrackingPresentationOccurrenceId;
					});
				const bool_t unlinkedDraft = !product && owner.Tracking.strTrackingPresentationOccurrenceId.empty();

				if (!unlinkedDraft &&
					(tracking == pattern.PresentationOccurrences.end() ||
					 presentationResources.at(tracking->strResourceId)->eKind !=
						 KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
					 tracking->Anchor.strAnchorKind != "BOSS" || !tracking->Anchor.bFollowBoss ||
					 !tracking->Anchor.strBone.empty() || !tracking->Anchor.strAnchorPresentationOccurrenceId.empty() ||
					 tracking->iStartMs > box.iStartMs ||
					 uint64_t(tracking->iStartMs) + tracking->iDurationMs < uint64_t(box.iStartMs) + box.iDurationMs))
				{
					outStatus =
						"Random target Duration requires a following, bone-free Boss Effect covering its window.";
					return false;
				}

				if (box.bEnabled)
				{
					for (const auto& other : pattern.LogicOccurrences)
					{
						const auto* otherLogic = findLogic(other.strLogicId);

						if (&other != &box && other.bEnabled && otherLogic &&
							otherLogic->strJudgementKind == "BOSS_RANDOM_TARGET" &&
							box.iStartMs < uint64_t(other.iStartMs) + other.iDurationMs &&
							other.iStartMs < uint64_t(box.iStartMs) + box.iDurationMs)
						{
							outStatus = "Random target Duration windows cannot overlap.";
							return false;
						}
					}
				}
			}

			// 판단 11-7. 추적 SHOWTIME의 참조가 Sound이면 거부한다. 아래 선택 Effect 그룹은
			// 고정 MAP 구성원과 시작 시각을 검사하고 다른 위치 소유자가 같은 그룹을 쓰지 못하게 한다.
			if (!owner.Tracking.strTrackingPresentationOccurrenceId.empty())
			{
				const auto tracking = std::find_if(
					pattern.PresentationOccurrences.begin(),
					pattern.PresentationOccurrences.end(),
					[&](const auto& row)
					{
						return row.strOccurrenceId == owner.Tracking.strTrackingPresentationOccurrenceId;
					});

				if (tracking != pattern.PresentationOccurrences.end() &&
					presentationResources.at(tracking->strResourceId)->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND)
				{
					outStatus = "Tracking SHOWTIME cannot loop a Sound occurrence.";
					return false;
				}
			}

			if (!owner.SelectedFlight.strSelectedEffectGroupId.empty())
			{
				size_t members = 0u;

				for (const auto& row : pattern.PresentationOccurrences)
				{
					// 판단 11-8. 이번 순회의 ID 기준은 owner이다. row.strSelectionGroupId 값이 다르면 이 항목을 건너뛴다.
					if (row.strSelectionGroupId != owner.SelectedFlight.strSelectedEffectGroupId)
					{
						continue;
					}

					++members;

					if (presentationResources.at(row.strResourceId)->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
						row.Anchor.strAnchorKind != "MAP" || row.Anchor.bFollowBoss || !row.Anchor.strBone.empty() ||
						row.Anchor.strBoneTarget != "BODY" || !row.Anchor.strWorldId.empty() ||
						!row.Anchor.strWorldOccurrenceId.empty() || row.Anchor.iWorldEmissionIndex ||
						!row.Anchor.strLogicOccurrenceId.empty() || row.iStartMs < box.iStartMs)
					{
						outStatus = "Selected Effect group requires fixed MAP Effects after the SELECT capture.";
						return false;
					}
				}

				if (members < 1u)
				{
					outStatus = "Selected Effect group is missing or has no members.";
					return false;
				}

				for (const auto& other : pattern.LogicOccurrences)
				{
					if (&other == &box)
					{
						continue;
					}

					const auto* definition = findLogic(other.strLogicId);

					if (definition && (definition->SelectedFlight.strSelectedEffectGroupId ==
										   owner.SelectedFlight.strSelectedEffectGroupId ||
									   (other.bEnabled && definition->Tracking.strFixedSelectionGroupId ==
															  owner.SelectedFlight.strSelectedEffectGroupId)))
					{
						outStatus = "Selected Effect group requires one exclusive position owner.";
						return false;
					}
				}
			}

			// 판단 11-9. 무작위 volley마다 참조된 표현 종류와 부착 방식을 확인한다.
			// 고정 MAP Sound를 섞을 수 있지만 위치 기준이 될 MAP Effect는 하나 이상 있어야 한다.
			for (const auto& volley : owner.RandomVolley.RandomVolleyOccurrenceSets)
			{
				// 판단 11-9-1. 일반 Append 뒤 사용자가 현재 Pattern의 표현을 연결할 때까지 빈 set을
				// Draft에만 보존한다. Product는 비활성 box라도 연결을 완료해야 한다.
				if (volley.empty() && !product)
				{
					continue;
				}

				bool hasMap = false;

				// 판단 11-9-2. volley에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
				for (const auto& id : volley)
				{
					const auto row = std::find_if(
						pattern.PresentationOccurrences.begin(),
						pattern.PresentationOccurrences.end(),
						[&](const auto& value)
						{
							return value.strOccurrenceId == id;
						});

					if (row == pattern.PresentationOccurrences.end() ||
						!presentationResources.contains(row->strResourceId) ||
						(presentationResources.at(row->strResourceId)->eKind !=
							 KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
						 !(presentationResources.at(row->strResourceId)->eKind ==
							   KOUKU_SAYDON_PRESENTATION_KIND::SOUND &&
						   row->Anchor.strAnchorKind == "MAP" && !row->Anchor.bFollowBoss)) ||
						!row->Anchor.strBone.empty() || row->Anchor.strBoneTarget != "BODY" ||
						!row->Anchor.strWorldId.empty() || !row->Anchor.strWorldOccurrenceId.empty() ||
						row->Anchor.iWorldEmissionIndex != 0u || !row->Anchor.strLogicOccurrenceId.empty() ||
						!((row->Anchor.strAnchorKind == "MAP" && !row->Anchor.bFollowBoss) ||
						  (row->Anchor.strAnchorKind == "BOSS" && row->Anchor.bFollowBoss)))
					{
						outStatus =
							"SHOWTIME random volley requires Effect rows with MAP/following BOSS anchors or fixed MAP Sound cues: " +
							id;
						return false;
					}

					hasMap |=
						row->Anchor.strAnchorKind == "MAP" &&
						presentationResources.at(row->strResourceId)->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
				}

				if (!hasMap)
				{
					outStatus = "SHOWTIME random volley needs a MAP anchor marker.";
					return false;
				}
			}

			// 방 플레이어 도착 정보는 해당 trigger에만 붙고 시퀀서 문서의 슬롯 0~3을 사용한다.
			// ENTER_AREA의 hold 참조는 ATTACHMENT_HOLD를 가리키며 활성 PRODUCT에서는 전체 구간을 덮어야 한다.
			const bool roomArrival = owner.strTriggerKind == "ROOM_PLAYER_ARRIVAL";

			if (roomArrival != box.RoomPlayerArrival.has_value() ||
				(roomArrival &&
				 (document.strCompositionId != SEQUENCE_COMPOSITION_ID || box.RoomPlayerArrival->iPlayerSlot > 3u ||
				  !std::all_of(
					  box.RoomPlayerArrival->Position.begin(),
					  box.RoomPlayerArrival->Position.end(),
					  [](double v)
					  {
						  return std::isfinite(v) && std::abs(v) <= 100000.0;
					  }))))
			{
				outStatus = "ROOM_PLAYER_ARRIVAL requires a Sequence box with slot 0..3 and finite XYZ.";
				return false;
			}

			if (!box.strHoldLogicOccurrenceId.empty())
			{
				const auto hold = std::find_if(
					pattern.LogicOccurrences.begin(),
					pattern.LogicOccurrences.end(),
					[&](const auto& row)
					{
						return row.strOccurrenceId == box.strHoldLogicOccurrenceId;
					});
				const auto* holdLogic = hold == pattern.LogicOccurrences.end() ? nullptr : findLogic(hold->strLogicId);

				if (owner.strTriggerKind != "ENTER_AREA" || !holdLogic || holdLogic->strLogicType != "DURATION" ||
					holdLogic->strJudgementKind != "ATTACHMENT_HOLD")
				{
					outStatus = "ENTER_AREA Hold must reference an ATTACHMENT_HOLD window in this Pattern.";
					return false;
				}

				if (product && box.bEnabled &&
					(!hold->bEnabled || hold->iStartMs > box.iStartMs ||
					 uint64_t(hold->iStartMs) + hold->iDurationMs < boxEndMs))
				{
					outStatus = "Capture Hold must be enabled and cover the complete Trigger window.";
					return false;
				}
			}

			if (std::count_if(
					box.OnSuccessLogicIds.begin(),
					box.OnSuccessLogicIds.end(),
					[&](const auto& id)
					{
						const auto* result = findLogic(id);

						return result && result->strOutcomeKind == "CAPTURE_PLAYER";
					}) > 1)
			{
				outStatus = "One Trigger may apply at most one CAPTURE_PLAYER Result.";
				return false;
			}

			// 절대 Boss Motion은 활성 순간이동·활성 돌진과 시각이 달라도 함께 사용할 수 없다.
			// 활성 돌진끼리는 시간 겹침을 막고 자신의 반열린 구간 안에서 단계 진입 재선택이 일어나면 거부한다.
			if (pattern.BossMotion && box.bEnabled &&
				(owner.strTriggerKind == "REAL_GAZE_TELEPORT" ||
				 (owner.strTriggerKind == "BOSS_TELEPORT_XZ" || owner.strTriggerKind == "BOSS_TELEPORT_GROUNDED") ||
				 owner.strTriggerKind == "ALBION_AIRBORNE"))
			{
				outStatus = "Boss Motion cannot also teleport the boss.";
				return false;
			}

			if (box.bEnabled && owner.BossMovement.fBossChargeDistanceM > 0.0)
			{
				if (pattern.BossMotion || std::any_of(
											  chargeWindows.begin(),
											  chargeWindows.end(),
											  [&](const auto& interval)
											  {
												  return interval.first < boxEndMs && box.iStartMs < interval.second;
											  }))
				{
					outStatus = "Boss charge windows cannot overlap or share absolute Boss Motion.";
					return false;
				}

				uint64_t stageStartMs = 0u;

				for (const auto& stage : pattern.Stages)
				{
					if (stage.bRetargetOnEnter && box.iStartMs <= stageStartMs && stageStartMs < boxEndMs)
					{
						outStatus = "Boss charge direction cannot retarget during its window.";
						return false;
					}

					stageStartMs += stage.iDurationMs;
				}

				chargeWindows.emplace_back(box.iStartMs, boxEndMs);
			}

			// OBJECT_OVERLAP은 동일 World 인스턴스의 배치를 둘 이상 허용하지 않고 PRODUCT에서는 하나를 요구한다.
			// 여러 배치를 구별하는 OBJECT_CONTACT는 아래에서 배치 ID와 전체 수명으로 따로 검사한다.
			if (owner.strJudgementKind == "OBJECT_OVERLAP")
			{
				const auto count = std::count_if(
					pattern.WorldOccurrences.begin(),
					pattern.WorldOccurrences.end(),
					[&](const auto& worldBox)
					{
						const auto found = worldInstanceIds.find(worldBox.strWorldId);

						return found != worldInstanceIds.end() &&
							   found->second == owner.Attachment.strTargetWorldInstanceId;
					});

				if (count > 1 || (product && count != 1))
				{
					outStatus =
						"OBJECT_OVERLAP uses one target WORLD box; use OBJECT_CONTACT to distinguish multiple placements.";
					return false;
				}
			}

			// 판단 11-10. 접촉 trigger는 Success만 소유하고 contact motion 결과는 최대 하나다.
			// 접촉 대상 World 배치는 모두 같은 패턴에 존재하며 trigger 전체 구간을 덮어야 한다.
			if (owner.strTriggerKind == "OBJECT_CONTACT")
			{
				if (!box.OnFailLogicIds.empty() || !box.OnTimeoutLogicIds.empty())
				{
					outStatus =
						"OBJECT_CONTACT owns only contact Success outcomes; its expiry does not fail the search.";
					return false;
				}

				if (std::count_if(
						box.OnSuccessLogicIds.begin(),
						box.OnSuccessLogicIds.end(),
						[&](const auto& id)
						{
							const auto* result = findLogic(id);

							return result && result->strOutcomeKind == "PLAY_CONTACT_WORLD_OBJECT_MOTION";
						}) > 1)
				{
					outStatus = "One contact Trigger may apply at most one card Motion Result.";
					return false;
				}

				for (const auto& id : owner.BossMovement.TargetWorldOccurrenceIds)
				{
					const auto target = std::find_if(
						pattern.WorldOccurrences.begin(),
						pattern.WorldOccurrences.end(),
						[&](const auto& item)
						{
							return item.strOccurrenceId == id;
						});

					if (target == pattern.WorldOccurrences.end() || target->iStartMs > box.iStartMs ||
						static_cast<uint64_t>(target->iStartMs) + target->iDurationMs < boxEndMs)
					{
						outStatus =
							"Contact target WORLD placement must exist in this Pattern and cover its whole Trigger window: " +
							id;
						return false;
					}
				}

				// 판단 11-10-1. 같은 접촉 그룹의 활성 구간은 ceil(startMs × 30 / 1000)으로 Server 시작 tick을 비교한다.
				// 같은 tick이면 원본 시작/기간은 같고 우선순위는 달라야 한다.
				if (!owner.Contact.strContactGroupId.empty())
				{
					for (const auto& other : pattern.LogicOccurrences)
					{
						if (other.strOccurrenceId == box.strOccurrenceId || !other.bEnabled || !box.bEnabled)
						{
							continue;
						}

						const auto* otherLogic = findLogic(other.strLogicId);

						if (otherLogic && otherLogic->strTriggerKind == "OBJECT_CONTACT" &&
							otherLogic->Contact.strContactGroupId == owner.Contact.strContactGroupId &&
							(static_cast<uint64_t>(other.iStartMs) * 30u + 999u) / 1000u ==
								(static_cast<uint64_t>(box.iStartMs) * 30u + 999u) / 1000u &&
							(other.iStartMs != box.iStartMs || other.iDurationMs != box.iDurationMs ||
							 otherLogic->Contact.iContactPriority == owner.Contact.iContactPriority))
						{
							outStatus =
								"Contact windows with the same strike group and Server start tick need identical source times and distinct priorities.";
							return false;
						}
					}
				}
			}

			// 결과 소유 가능 여부와 슬롯별 허용 여부는 공통 helper를 따른다.
			// 각 슬롯은 최대 네 RESULT 정의를 참조하며, 이어 결과 종류별 대상 연결을 더 검사한다.
			const bool_t hasOutcome =
				!box.OnSuccessLogicIds.empty() || !box.OnFailLogicIds.empty() || !box.OnTimeoutLogicIds.empty();

			if (hasOutcome && !Kouku_LogicOwnsOutcomes(owner))
			{
				outStatus =
					"KoukuSaydon Logic box outcomes belong to a DURATION or ENTER_AREA box: " + box.strOccurrenceId;
				return false;
			}

			for (const KOUKU_SAYDON_OUTCOME_SLOT slot :
				 {KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS,
				  KOUKU_SAYDON_OUTCOME_SLOT::FAIL,
				  KOUKU_SAYDON_OUTCOME_SLOT::TIMEOUT})
			{
				const vector<string>& targets = box.Outcomes(slot);

				if (targets.size() > KOUKU_SAYDON_MAX_OUTCOMES_PER_SLOT)
				{
					outStatus =
						"KoukuSaydon Logic box outcome slot holds more than four RESULT Logics: " + box.strOccurrenceId;
					return false;
				}

				if (!targets.empty() && !Kouku_LogicOutcomeKind(owner).empty() &&
					!Kouku_IsOutcomeSlotAllowed(Kouku_LogicOutcomeKind(owner), slot, owner.Judgement.bGazeDuringWindow))
				{
					outStatus = "KoukuSaydon Logic box wires an outcome slot its judgement kind never ends in: " +
								box.strOccurrenceId;
					return false;
				}

				for (const string& target : targets)
				{
					if (!isResultReference(target))
					{
						outStatus = "KoukuSaydon Logic box outcomes must name RESULT Logics: " + box.strOccurrenceId;
						return false;
					}

					const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& result = *findLogic(target);

					if (result.strOutcomeKind == "GRAB_TO_WORLD_OBJECT" &&
						(owner.strTriggerKind != "ENTER_AREA" || slot != KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS))
					{
						outStatus = "GRAB_TO_WORLD_OBJECT belongs to ENTER_AREA Success only.";
						return false;
					}

					// 판단 11-11. CAPTURE_PLAYER는 ENTER_AREA의 유일한 Success 결과여야 한다.
					// 활성 PRODUCT에서는 hold 참조를 요구하고 패턴 내 잡기 결과의 local grip offset도 같게 제한한다.
					if (result.strOutcomeKind == "CAPTURE_PLAYER")
					{
						if (owner.strTriggerKind != "ENTER_AREA" || slot != KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS)
						{
							outStatus = "CAPTURE_PLAYER belongs to ENTER_AREA Success only.";
							return false;
						}

						if (box.OnSuccessLogicIds.size() != 1u)
						{
							outStatus =
								"CAPTURE_PLAYER must be the only Success Result so capture can commit atomically.";
							return false;
						}

						if (product && box.bEnabled)
						{
							// 판단 11-11-1. 빈 배치 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
							if (box.strHoldLogicOccurrenceId.empty())
							{
								outStatus = "Capture Trigger requires an ATTACHMENT_HOLD window.";
								return false;
							}

							if (captureGrip && *captureGrip != result.Attachment.GripLocalOffset)
							{
								outStatus = "A Pattern must use one consistent capture grip offset.";
								return false;
							}

							captureGrip = result.Attachment.GripLocalOffset;
						}
					}

					// 판단 11-12. 겹침 결과는 같은 World 인스턴스의 motion을 요구한다. 종류를 지정한 접촉 결과는 contact motion/완료 신호만 허용한다.
					// contact motion은 해당 trigger의 모든 대상 배치와 정확히 대응해야 한다.
					if (owner.strJudgementKind == "OBJECT_OVERLAP" &&
						(result.strOutcomeKind != "PLAY_WORLD_OBJECT_MOTION" ||
						 result.Attachment.strTargetWorldInstanceId != owner.Attachment.strTargetWorldInstanceId))
					{
						outStatus = "OBJECT_OVERLAP Result must apply a motion to the same target World Object.";
						return false;
					}

					const bool contactMotion = result.strOutcomeKind == "PLAY_CONTACT_WORLD_OBJECT_MOTION";
					const bool signal = result.strOutcomeKind == "COMPLETE_LOGIC_WINDOW";

					if ((contactMotion || signal) &&
						(owner.strTriggerKind != "OBJECT_CONTACT" || slot != KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS))
					{
						outStatus = "Contact motion and completion Results belong to OBJECT_CONTACT Success only.";
						return false;
					}

					if (owner.strTriggerKind == "OBJECT_CONTACT" && !result.strOutcomeKind.empty() && !contactMotion &&
						!signal)
					{
						outStatus = "OBJECT_CONTACT Success accepts card motion or completion Results only.";
						return false;
					}

					if (contactMotion &&
						(result.Contact.ContactMotions.size() != owner.BossMovement.TargetWorldOccurrenceIds.size() ||
						 !std::all_of(
							 owner.BossMovement.TargetWorldOccurrenceIds.begin(),
							 owner.BossMovement.TargetWorldOccurrenceIds.end(),
							 [&](const auto& id)
							 {
								 return std::any_of(
									 result.Contact.ContactMotions.begin(),
									 result.Contact.ContactMotions.end(),
									 [&](const auto& row)
									 {
										 return row.strTargetWorldOccurrenceId == id;
									 });
							 })))
					{
						outStatus =
							"Contact motion mappings must cover exactly this Trigger's target WORLD placements.";
						return false;
					}

					// 완료 신호는 같은 패턴의 활성 EXTERNAL_SIGNAL 구간을 찾는다.
					// 수신 구간이 trigger 전체를 덮어야 하고 선택적인 접촉 대상도 trigger의 대상 집합 안에 있어야 한다.
					if (signal)
					{
						const auto receiver = std::find_if(
							pattern.LogicOccurrences.begin(),
							pattern.LogicOccurrences.end(),
							[&](const auto& item)
							{
								return item.strOccurrenceId == result.BossMovement.strTargetLogicOccurrenceId;
							});
						const auto* receiverLogic =
							receiver == pattern.LogicOccurrences.end() ? nullptr : findLogic(receiver->strLogicId);

						if (!receiverLogic || receiverLogic->strLogicType != "DURATION" ||
							receiverLogic->strJudgementKind != "EXTERNAL_SIGNAL" || !receiver->bEnabled ||
							receiver->iStartMs > box.iStartMs ||
							static_cast<uint64_t>(receiver->iStartMs) + receiver->iDurationMs < boxEndMs ||
							(!result.Contact.strContactTargetWorldOccurrenceId.empty() &&
							 std::find(
								 owner.BossMovement.TargetWorldOccurrenceIds.begin(),
								 owner.BossMovement.TargetWorldOccurrenceIds.end(),
								 result.Contact.strContactTargetWorldOccurrenceId) ==
								 owner.BossMovement.TargetWorldOccurrenceIds.end()))
						{
							outStatus =
								"Complete window Result needs an enabled EXTERNAL_SIGNAL window covering the Trigger and an optional selected contact target.";
							return false;
						}
					}

					// 판단 11-13. 후속 패턴 결과는 허용된 판정 종류에서만 모은다. 대상 패턴 존재 여부는
					// 모든 패턴 ID를 확보한 뒤 validatePatternLinks가 켜진 경우에 확인한다.
					if ("FOLLOWUP_PATTERN" == result.strOutcomeKind)
					{
						if ("STAGGER_WINDOW" != owner.strJudgementKind && "COUNTER_WINDOW" != owner.strJudgementKind &&
							"EXTERNAL_SIGNAL" != owner.strJudgementKind &&
							"PATTERN_COMPLETION_COUNT" != owner.strJudgementKind)
						{
							outStatus = "A follow-up Pattern outcome belongs to a stagger or external-signal window: " +
										box.strOccurrenceId;
							return false;
						}

						followupTargets.emplace_back(box.strOccurrenceId, result.Outcome.strFollowupPatternId);
					}
					else if (result.strOutcomeKind == "MARIO_ENTER" && !result.Outcome.strFollowupPatternId.empty())
					{
						followupTargets.emplace_back(box.strOccurrenceId, result.Outcome.strFollowupPatternId);
					}

					if (product && result.strOutcomeKind.empty())
					{
						outStatus = "KoukuSaydon PRODUCT Pattern wires a RESULT Logic without an outcome kind: " +
									box.strOccurrenceId + " -> " + target;
						return false;
					}
				}
			}

			// 판단 11-14. PRODUCT에서는 이름만 있고 종류가 비어 있는 판정을 거부한다.
			// 활성 무적 영역과 룰렛은 각각 연결 Collider 개수와 여덟 World region 참조를 추가로 요구한다.
			if (product && "DURATION" == owner.strLogicType && owner.strJudgementKind.empty())
			{
				outStatus =
					"KoukuSaydon PRODUCT Pattern owns a DURATION box without a judgement kind: " + box.strOccurrenceId;
				return false;
			}

			if (product && box.bEnabled && "INVULNERABILITY_ZONE" == owner.strJudgementKind)
			{
				const auto count = std::count_if(
					pattern.PresentationOccurrences.begin(),
					pattern.PresentationOccurrences.end(),
					[&](const auto& row)
					{
						return row.Anchor.strLogicOccurrenceId == box.strOccurrenceId;
					});

				if (count == 0 || count > 64)
				{
					outStatus = "INVULNERABILITY_ZONE needs 1..64 linked Colliders.";
					return false;
				}
			}

			if (product && box.bEnabled && "ROULETTE_CARD_MATCH" == owner.strJudgementKind)
			{
				if (owner.Region.RegionIds.size() != 8u)
				{
					outStatus = "PRODUCT roulette needs eight explicitly mapped region IDs: " + box.strOccurrenceId;
					return false;
				}

				// 판단 11-15. rouletteInstances에 넣을 값은 owner.Region.RegionIds의 각 항목에서 가져온다.
				for (const auto& regionId : owner.Region.RegionIds)
				{
					const auto region = std::find_if(
						pattern.PresentationOccurrences.begin(),
						pattern.PresentationOccurrences.end(),
						[&](const auto& occurrence)
						{
							return occurrence.Card.strRegionId == regionId;
						});

					if (region == pattern.PresentationOccurrences.end() || region->Anchor.strAnchorKind != "WORLD" ||
						region->Anchor.strWorldId.empty() ||
						presentationResources.at(region->strResourceId)->Collider.strColliderKind !=
							"ROULETTE_CARD_REGION")
					{
						outStatus = "PRODUCT roulette region is missing or not bound to a World: " + regionId;
						return false;
					}

					rouletteInstances.push_back(worldInstanceIds.at(region->Anchor.strWorldId));
				}
			}
		}

		// 선택적인 actor 재생 목록은 배치마다 소유하고 재사용할 이름 정의는 공유한다.
		unordered_set<string> summonBoxIds;
		const string summonPrefix = pattern.strPatternId + ".summon.";

		for (const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE& box : pattern.SummonOccurrences)
		{
			const uint64_t boxEndMs = static_cast<uint64_t>(box.iStartMs) + box.iDurationMs;

			if (!Is_StableId(box.strOccurrenceId) || (!expandedIds && !box.strOccurrenceId.starts_with(summonPrefix)) ||
				(!expandedIds &&
				 !Try_ParseGeneratedOrdinal(box.strOccurrenceId, summonPrefix, pattern.iNextSummonOccurrenceOrdinal)) ||
				!summonBoxIds.insert(box.strOccurrenceId).second || !summonIds.contains(box.strSummonId) ||
				box.iStartMs > MAX_TIME_MS || 0u == box.iDurationMs || boxEndMs > MAX_TIME_MS || boxEndMs > lifetimeMs)
			{
				outStatus =
					"KoukuSaydon Summon box identity, Summon reference, or window exceeds the Pattern lifetime: " +
					box.strOccurrenceId;
				return false;
			}

			if (box.PatternSpawns.size() > MAX_SUMMON_PATTERN_SPAWNS)
			{
				outStatus = "A Summon box supports at most sixteen Pattern spawns: " + box.strOccurrenceId;
				return false;
			}

			unordered_set<string> spawnIds;

			for (const auto& spawn : box.PatternSpawns)
			{
				if (!Is_StableId(spawn.strSpawnId) || !spawnIds.insert(spawn.strSpawnId).second ||
					!Is_StableId(spawn.strPatternId) ||
					(spawn.strAnchorKind != "BOSS" && spawn.strAnchorKind != "MAP") ||
					!Valid_PresentationVector(
						spawn.PositionOffset,
						spawn.strAnchorKind == "MAP" ? -100000.0 : -1000.0,
						spawn.strAnchorKind == "MAP" ? 100000.0 : 1000.0) ||
					!std::isfinite(spawn.fYawOffsetDegrees) || spawn.fYawOffsetDegrees < -360.0 ||
					spawn.fYawOffsetDegrees > 360.0)
				{
					outStatus = "Invalid Summon Pattern spawn identity or transform: " + box.strOccurrenceId;
					return false;
				}
			}
		}

		// World 시퀀스는 패턴 시계에서 시작한 뒤 자신의 수명으로 실행한다.
		// 따라서 시작점은 패턴 안에 있어야 하지만 종료점까지 패턴 끝으로 제한하지 않는다.
		unordered_set<string> worldBoxIds;
		const string worldPrefix = pattern.strPatternId + ".world.";
		unordered_set<string> playedInstances;

		for (const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& box : pattern.WorldOccurrences)
		{
			const uint64_t boxEndMs = static_cast<uint64_t>(box.iStartMs) + box.iDurationMs;

			// 예외 1. 월드 박스의 ID와 발급 번호가 소유 패턴에 맞아야 하며 이미 등록한 월드 정의를 참조해야 한다.
			// 예외 2. 시작 ms가 수명 안에 있고 양의 길이와 유한한 재생률이 허용 범위여야 한다. 참조나 시간 중 먼저 실패한 곳에서
			// 검증을 끝낸다.
			if (!Is_StableId(box.strOccurrenceId) || (!expandedIds && !box.strOccurrenceId.starts_with(worldPrefix)) ||
				(!expandedIds &&
				 !Try_ParseGeneratedOrdinal(box.strOccurrenceId, worldPrefix, pattern.iNextWorldOccurrenceOrdinal)) ||
				!worldBoxIds.insert(box.strOccurrenceId).second || !worldIds.contains(box.strWorldId) ||
				box.iStartMs > MAX_TIME_MS || 0u == box.iDurationMs || boxEndMs > MAX_TIME_MS ||
				static_cast<uint64_t>(box.iStartMs) > lifetimeMs || !std::isfinite(box.fPlaybackSpeed) ||
				box.fPlaybackSpeed < static_cast<f32_t>(MIN_WORLD_PLAYBACK_SPEED) ||
				box.fPlaybackSpeed > static_cast<f32_t>(MAX_WORLD_PLAYBACK_SPEED))
			{
				outStatus = "KoukuSaydon World box identity, World reference, start, or playback speed is invalid: " +
							box.strOccurrenceId;
				return false;
			}

			if (box.Placement && (!Valid_PresentationVector(box.Placement->Position, -100000.0, 100000.0) ||
								  !Valid_PresentationVector(box.Placement->RotationDegrees, -36000.0, 36000.0) ||
								  !Valid_PresentationVector(box.Placement->Scale, 0.001, 1000.0)))
			{
				outStatus = "World occurrence placement must contain finite position, rotation and positive scale: " +
							box.strOccurrenceId;
				return false;
			}

			playedInstances.insert(worldInstanceIds.at(box.strWorldId));
		}

		for (const string& instanceId : rouletteInstances)
		{
			if (!playedInstances.contains(instanceId))
			{
				outStatus = "KoukuSaydon PRODUCT roulette window needs a World box playing " + instanceId + ": " +
							pattern.strPatternId;
				return false;
			}
		}

		// Scene Profile 배치는 정의 참조와 패턴 안의 전체 구간을 검사한다.
		// blendMs는 공통 최대 시간과 비교하며 여기서 배치 기간 이하까지 강제하지는 않는다.
		unordered_set<string> sceneBoxIds;
		const string scenePrefix = pattern.strPatternId + ".sceneprofile.";

		for (const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE& box : pattern.SceneProfileOccurrences)
		{
			const uint64_t boxEndMs = static_cast<uint64_t>(box.iStartMs) + box.iDurationMs;

			if (!Is_StableId(box.strOccurrenceId) || (!expandedIds && !box.strOccurrenceId.starts_with(scenePrefix)) ||
				(!expandedIds && !Try_ParseGeneratedOrdinal(
									 box.strOccurrenceId,
									 scenePrefix,
									 pattern.iNextSceneProfileOccurrenceOrdinal)) ||
				!sceneBoxIds.insert(box.strOccurrenceId).second || !sceneProfileIds.contains(box.strSceneProfileId) ||
				box.iStartMs > MAX_TIME_MS || 0u == box.iDurationMs || boxEndMs > MAX_TIME_MS ||
				boxEndMs > lifetimeMs || box.iBlendMs > MAX_TIME_MS)
			{
				outStatus = "KoukuSaydon Scene Profile box identity, reference, window, or blend is invalid: " +
							box.strOccurrenceId;
				return false;
			}
		}
	}

	// 판단 12. 모아 둔 후속 패턴 ID를 전체 패턴 집합에 연결한다. 한 패턴만 읽는 중에는
	// 이 확인과 아래 폴더·자식·번들 연결 검사를 미루지만 개별 배치 형식 검사는 이미 수행했다.
	for (const auto& [boxId, target] : followupTargets)
	{
		if (validatePatternLinks && !patternIds.contains(target))
		{
			outStatus = "KoukuSaydon follow-up outcome names an unknown Pattern: " + boxId + " -> " + target;
			return false;
		}
	}

	// 판단 13. 전체 연결 검사에서는 폴더·완료 개수 chain·Mario 진입·자식·소환 대상·번들을 대조한다.
	// 실제 재생이나 게시를 수행하는 것이 아니라 저작 문서 사이의 참조 계약을 검사한다.
	if (validatePatternLinks)
	{
		unordered_set<string> folders, bundles;

		for (const auto& folder : document.Folders)
		{
			// 판단 13-1. folders의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!folders.insert(folder.strFolderId).second || !Validate_Folder(document, folder, outStatus))
			{
				return false;
			}
		}

		// 판단 13-2. document.Patterns에서 id에 대응하는 항목을 찾기 위해 pattern를 하나씩 대조한다.
		for (const auto& pattern : document.Patterns)
		{
			const auto chainCount = std::count_if(
				pattern.LogicOccurrences.begin(),
				pattern.LogicOccurrences.end(),
				[&](const auto& box)
				{
					const auto* logic = findLogic(box.strLogicId);

					return box.bEnabled && logic && logic->strJudgementKind == "PATTERN_COMPLETION_COUNT";
				});

			if (chainCount > 1)
			{
				outStatus = "One Pattern may own only one completion chain.";
				return false;
			}

			// 판단 13-2-1. pattern.LogicOccurrences에서 id에 대응하는 항목을 찾기 위해 box를 하나씩 대조한다.
			for (const auto& box : pattern.LogicOccurrences)
			{
				if (!box.bEnabled)
				{
					continue;
				}

				const auto* owner = findLogic(box.strLogicId);

				// 판단 13-2-1-1. owner의 멤버 strJudgementKind에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
				if (!owner)
				{
					continue;
				}

				if (owner->strJudgementKind == "PATTERN_COMPLETION_COUNT")
				{
					const auto* result =
						box.OnSuccessLogicIds.size() == 1u ? findLogic(box.OnSuccessLogicIds.front()) : nullptr;

					if (box.OnSuccessLogicIds.size() > 1u ||
						(!box.OnSuccessLogicIds.empty() && (!result || result->strOutcomeKind != "FOLLOWUP_PATTERN")) ||
						!box.OnFailLogicIds.empty() || !box.OnTimeoutLogicIds.empty())
					{
						outStatus = "Completion count accepts at most one Success followup and no Fail/Timeout.";
						return false;
					}

					// 판단 13-2-1-2. owner->PatternCompletion.PatternIds에서 id에 대응하는 항목을 찾기 위해 id를 하나씩 대조한다.
					for (const auto& id : owner->PatternCompletion.PatternIds)
					{
						const auto child = std::find_if(
							document.Patterns.begin(),
							document.Patterns.end(),
							[&](const auto& row)
							{
								return row.strPatternId == id;
							});

						if (child != document.Patterns.end() && !child->strLoadError.empty())
						{
							outStatus = "Completion candidate " + id + " is unavailable: " + child->strLoadError;
							return false;
						}

						// 게시 도구가 시간이 있는 부모를 실행용 idle 단계로 확장한다.
						if (child == document.Patterns.end() || id == pattern.strPatternId ||
							(child->Stages.empty() && !child->iDurationMs) || child->strGateId != pattern.strGateId ||
							child->strTargetBossPlacementId != pattern.strTargetBossPlacementId ||
							child->strActorProfileId != pattern.strActorProfileId)
						{
							outStatus =
								"Completion candidate must be a distinct playable Pattern for the same Gate and boss.";
							return false;
						}

						for (const auto& childBox : child->LogicOccurrences)
						{
							if (!childBox.bEnabled)
							{
								continue;
							}

							const auto* childLogic = findLogic(childBox.strLogicId);

							if (childLogic && childLogic->strJudgementKind == "PATTERN_COMPLETION_COUNT")
							{
								outStatus = "Completion candidates cannot contain another chain.";
								return false;
							}

							for (const auto slot :
								 {KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS,
								  KOUKU_SAYDON_OUTCOME_SLOT::FAIL,
								  KOUKU_SAYDON_OUTCOME_SLOT::TIMEOUT})
							{
								for (const auto& outcomeId : childBox.Outcomes(slot))
								{
									const auto* outcome = findLogic(outcomeId);

									if (outcome && (outcome->strOutcomeKind == "FOLLOWUP_PATTERN" ||
													outcome->strOutcomeKind == "MARIO_ENTER"))
									{
										outStatus =
											"Completion candidates cannot insert another Pattern or Mario entry.";
										return false;
									}
								}
							}
						}
					}
				}

				for (const auto slot :
					 {KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS,
					  KOUKU_SAYDON_OUTCOME_SLOT::FAIL,
					  KOUKU_SAYDON_OUTCOME_SLOT::TIMEOUT})
				{
					for (const auto& id : box.Outcomes(slot))
					{
						const auto* result = findLogic(id);

						// 완료 후 연결은 선택 사항이다. 일반 Gate 3 패턴도 자체 구간으로 진입할 수 있다.
						if (result && result->strOutcomeKind == "MARIO_ENTER" &&
							(pattern.strGateId != "GATE3" || owner->strTriggerKind != "ENTER_AREA" ||
							 slot != KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS || box.OnSuccessLogicIds.size() != 1u))
						{
							outStatus = "Mario entry is the sole ENTER_AREA Success of a Gate 3 Pattern.";
							return false;
						}
					}
				}
			}
		}

		for (const auto& pattern : document.Patterns)
		{
			if (!Validate_PatternFolder(document, pattern, outStatus) ||
				!Validate_PatternChildren(document, pattern, outStatus))
			{
				return false;
			}
		}

		for (const auto& pattern : document.Patterns)
		{
			if (!pattern.strLoadError.empty())
			{
				continue;
			}

			for (const auto& box : pattern.SummonOccurrences)
			{
				for (const auto& spawn : box.PatternSpawns)
				{
					if (!CKoukuSaydonCompositionDocument::Validate_SummonPatternTarget(
							document,
							pattern,
							spawn.strPatternId,
							outStatus))
					{
						return false;
					}
				}
			}
		}

		for (const auto& bundle : document.Bundles)
		{
			if (!bundles.insert(bundle.strBundleId).second || !Validate_Bundle(document, bundle, outStatus))
			{
				return false;
			}
		}
	}

	// 관문별 Flow의 identity·엔트리·루프·그룹 형식은 validatePatternLinks와 관계없이 검사한다.
	// 대상 패턴/번들의 존재와 관문 연결만 플래그가 켜졌을 때 추가 확인한다.
	unordered_set<string> flowIds, flowGates;

	for (const auto& flow : document.PatternFlows)
	{
		if (!Is_StableId(flow.strFlowId) || !flowIds.insert(flow.strFlowId).second ||
			!flowGates.insert(flow.strGateId).second || !Is_DisplayName(flow.strDisplayName) ||
			(flow.strGateId != "GATE1" && flow.strGateId != "GATE2" && flow.strGateId != "GATE3" &&
			 flow.strGateId != "BINGO") ||
			flow.Entries.size() > 256u)
		{
			outStatus = "Pattern Flow requires one bounded, named stable flow per Gate.";
			return false;
		}

		if ((!flow.strIntroSequenceId.empty() && !Is_StableId(flow.strIntroSequenceId)) ||
			(!flow.strClearSequenceId.empty() && !Is_StableId(flow.strClearSequenceId)))
		{
			outStatus = "Gate sequence references require stable IDs.";
			return false;
		}

		if (!flow.strBingoSpecialPatternId.empty())
		{
			if (flow.strGateId != "BINGO" || !Is_StableId(flow.strBingoSpecialPatternId))
			{
				outStatus = "Bingo special Pattern is a stable reference owned only by BINGO.";
				return false;
			}

			if (validatePatternLinks && std::none_of(
											document.Patterns.begin(),
											document.Patterns.end(),
											[&](const auto& row)
											{
												return row.strPatternId == flow.strBingoSpecialPatternId &&
													   row.strGateId == "BINGO" &&
													   row.strTargetBossPlacementId == "boss.koukusaydon.bingo.saydon";
											}))
			{
				outStatus = "Bingo special Pattern is missing or belongs to another boss.";
				return false;
			}
		}

		unordered_set<string> entries;

		for (const auto& entry : flow.Entries)
		{
			if (!Is_StableId(entry.strEntryId) || !entries.insert(entry.strEntryId).second ||
				!Is_StableId(entry.strTargetId) || entry.iWaitAfterMs > MAX_TIME_MS ||
				(entry.strKind != "PATTERN" && entry.strKind != "BUNDLE"))
			{
				outStatus = "Pattern Flow entry identity, kind, target or wait is invalid: " + entry.strEntryId;
				return false;
			}

			// 판단 14. 미완성 참조 행은 편집 가능한 채로 둔다. 실제 재생 가능 여부는 게시 데이터 기준으로 별도 검사한다.
			if (validatePatternLinks)
			{
				const bool exists =
					entry.strKind == "PATTERN"
						? std::any_of(
							  document.Patterns.begin(),
							  document.Patterns.end(),
							  [&](const auto& row)
							  {
								  return row.strPatternId == entry.strTargetId && row.strGateId == flow.strGateId;
							  })
						: std::any_of(
							  document.Bundles.begin(),
							  document.Bundles.end(),
							  [&](const auto& row)
							  {
								  return row.strBundleId == entry.strTargetId && row.strGateId == flow.strGateId;
							  });

				if (!exists)
				{
					outStatus = "Pattern Flow target is missing or belongs to another Gate: " + entry.strTargetId;
					return false;
				}
			}
		}

		if (!flow.strLoopStartEntryId.empty() &&
			(!Is_StableId(flow.strLoopStartEntryId) || !entries.contains(flow.strLoopStartEntryId)))
		{
			outStatus = "Pattern Flow loop start must reference an entry in this flow.";
			return false;
		}

		// Flow 그룹은 저장된 엔트리 배열 순서에서 겹치지 않는 정방향 구간이어야 한다.
		// 체력 반복 조건은 전체 loop 시작과 함께 쓰지 못하고, 그룹 종료 전환에는 체력 반복 조건이 필요하다.
		unordered_set<string> groupIds;
		size_t nextGroupStart = 0u;

		if (flow.EntryGroups.size() > 64u)
		{
			outStatus = "Pattern Flow supports at most 64 entry groups.";
			return false;
		}

		for (const auto& group : flow.EntryGroups)
		{
			const auto first = std::find_if(
				flow.Entries.begin(),
				flow.Entries.end(),
				[&](const auto& row)
				{
					return row.strEntryId == group.strStartEntryId;
				});
			const auto last = std::find_if(
				flow.Entries.begin(),
				flow.Entries.end(),
				[&](const auto& row)
				{
					return row.strEntryId == group.strEndEntryId;
				});

			if (!Is_StableId(group.strGroupId) || !groupIds.insert(group.strGroupId).second ||
				!Is_DisplayName(group.strDisplayName) || first == flow.Entries.end() || last == flow.Entries.end() ||
				first > last || static_cast<size_t>(first - flow.Entries.begin()) < nextGroupStart ||
				(group.RepeatUntilHealthBars &&
				 (*group.RepeatUntilHealthBars > 1000u || !flow.strLoopStartEntryId.empty())) ||
				(!group.RepeatUntilHealthBars && group.bTransitionAtGroupEnd))
			{
				outStatus =
					"Pattern Flow groups require ordered, disjoint saved entry ranges and a valid HP repeat condition.";
				return false;
			}

			nextGroupStart = static_cast<size_t>(last - flow.Entries.begin()) + 1u;
		}
	}

	outStatus = "Validated KoukuSaydon composition structure.";

	return true;
}

// 격리할 오류 행과 병합 비교를 위해 JSON 값을 다시 직렬화한다. 배열 순서와 타입은 유지하되 원본 공백과 숫자 철자는 정규화한다.
string Preserve_Json(const DATA_JSON_VALUE& value)
{
	if (value.Is_Null())
	{
		return "null";
	}

	// 판단 1. value의 JSON 태그를 검사한 뒤 Get_Boolean로 값을 읽는다.
	if (value.Is_Boolean())
	{
		return value.Get_Boolean() ? "true" : "false";
	}

	if (value.Is_String())
	{
		return "\"" + CDataJson::Escape(value.Get_String()) + "\"";
	}

	if (value.Is_Number())
	{
		ostringstream out;
		out << std::setprecision(numeric_limits<double>::max_digits10) << value.Get_Number();
		string number = out.str();

		if (value.Was_FloatingPointToken() && number.find_first_of(".eE") == string::npos)
		{
			number += ".0";
		}

		return number;
	}

	string result = value.Is_Array() ? "[" : "{";
	bool first = true;

	if (value.Is_Array())
	{
		for (const auto& item : value.Get_Array())
		{
			if (!first)
			{
				result += ",";
			}

			first = false;
			result += Preserve_Json(item);
		}
	}
	else
	{
		for (const auto& [key, item] : value.Get_Object())
		{
			if (!first)
			{
				result += ",";
			}

			first = false;
			result += "\"" + CDataJson::Escape(key) + "\":" + Preserve_Json(item);
		}
	}

	return result + (value.Is_Array() ? "]" : "}");
}

// 분할 저작 파일은 저장소 경계에서만 변환한다. Parser와 전투 코드는 종전의 ID와 밀리초를 받는다.
NS_BEGIN(ReadableKouku)
using Path = std::filesystem::path;
using Json = DATA_JSON_VALUE;
using Object = Json::OBJECT;
using Array = Json::ARRAY;
constexpr char SCHEMA[] = "lostark.kouku.authoring.v1";
constexpr const char* COMMON[] = {
	"madnessPolicy",
	"playAllPatternIds",
	"summons",
	"worlds",
	"sceneProfiles",
	"presentationResources",
	"folders",
	"bundles",
	"patternFlows",
	"logics"};

void Require(bool ok, const string& message)
{
	if (!ok)
	{
		throw std::runtime_error(message);
	}
}

Path Root(const Path& path)
{
	if (path.filename() != L"KoukuSaydonComposition.json" || path.parent_path().filename() != L"KoukuSaydon")
	{
		return {};
	}

	const auto root = path.parent_path().parent_path() / L"Bosses/KoukuSaydon";
	error_code error;
	const auto type = std::filesystem::symlink_status(root, error).type();

	return type == std::filesystem::file_type::not_found ? Path{} : root;
}

Path Utf8(const string& value)
{
	return Path(std::u8string(reinterpret_cast<const char8_t*>(value.data()), value.size()));
}

void Check_Path(const Path& path)
{
	const auto attributes = GetFileAttributesW(path.c_str());

	if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
	{
		const auto label = path.u8string();
		throw std::runtime_error(
			"Missing or linked Kouku authoring path: " +
			string(reinterpret_cast<const char*>(label.data()), label.size()));
	}
}

Json Parse(const string& bytes)
{
	Json json;
	string status;

	if (!CDataJson::Parse(bytes, json, status) || !json.Is_Object())
	{
		throw std::runtime_error("Invalid Kouku sheet: " + status);
	}

	return json;
}

string Read_Bytes(const Path& path)
{
	Check_Path(path);
	string bytes, status;

	if (!Read_Raw(path, MAX_COMPOSITION_BYTES, bytes, status, "Kouku sheet"))
	{
		throw std::runtime_error(status);
	}

	return bytes;
}

uint32_t Number(const Json& value)
{
	const double number = value.Get_Number();

	Require(
		value.Is_Number() && !value.Was_FloatingPointToken() && number >= 1 && number <= UINT32_MAX &&
			std::floor(number) == number,
		"Invalid Kouku revision.");

	return static_cast<uint32_t>(number);
}

Path Generation(const Path& root, const Object& active)
{
	Require(active.at("schema").Get_String() == SCHEMA, "Invalid Kouku Active.json.");

	const auto edition = active.contains("edition") ? Number(active.at("edition")) : 1u;

	return root / ("Revision_" + std::to_string(Number(active.at("revision"))) +
				   (edition == 1u ? "" : "_" + std::to_string(edition)));
}

string Gate(const string& gate)
{
	if (gate == "GATE1")
	{
		return "Gate1";
	}

	if (gate == "GATE2")
	{
		return "Gate2";
	}

	if (gate == "GATE3")
	{
		return "Gate3";
	}

	if (gate == "BINGO")
	{
		return "Gate3/Bingo";
	}

	throw std::runtime_error("Unknown gate for Kouku pattern.");
}

bool Opaque(const string& text)
{
	size_t digits = 0;

	for (const unsigned char c : text)
	{
		digits = std::isxdigit(c) ? digits + 1 : 0;

		if (digits >= 12u)
		{
			return true;
		}
	}

	return text.starts_with('@') || text.find("KOUKUSAYDON_G1") != string::npos ||
		   text.find("koukusaydon.g1") != string::npos;
}

// 이름표는 한 ID당 하나다. 같은 연출을 여러 번 놓아도 occurrenceId는 각각 복원한다.
struct Names final
{
	Object refs;
	map<string, string> aliases;

	explicit Names(const Json& source)
	{
		Require(source.Is_Object(), "Missing Kouku references.");
		refs = source.Get_Object();

		for (const auto& [alias, id] : refs)
		{
			Require(
				alias.starts_with('@') && !id.Get_String().empty() && aliases.emplace(id.Get_String(), alias).second,
				"Invalid Kouku alias: " + alias);
		}
	}

	Json Convert(const Json& value, const bool encode, const string_view key = {})
	{
		if (value.Is_Array())
		{
			Array array;

			for (const auto& item : value.Get_Array())
			{
				array.push_back(Convert(item, encode, key));
			}

			return Json::Array(std::move(array));
		}

		if (value.Is_Object())
		{
			Object result;

			for (const auto& [name, item] : value.Get_Object())
			{
				result.emplace(name, Convert(item, encode, name));
			}

			return Json::Object(std::move(result));
		}

		const auto& text = value.Get_String();

		if (!value.Is_String() || text.empty() || key == "gateId" ||
			!(key.ends_with("Id") || key.ends_with("Ids") || key.ends_with("Revision") || key == "soundEvent" ||
			  key == "visuals" || key == "randomVolleyOccurrenceSets" || (key == "displayName" && Opaque(text))))
		{
			return value;
		}

		if (!encode)
		{
			const auto found = refs.find(text);

			if (found == refs.end())
			{
				throw std::runtime_error("Unknown Kouku reference: " + text);
			}

			return found->second;
		}

		if (!aliases.contains(text))
		{
			size_t ordinal = refs.size() + 1;
			string alias;

			do
			{
				alias = "@" + string(key) + " " + std::to_string(ordinal++);
			} while (refs.contains(alias));

			aliases.emplace(text, alias);
			refs.emplace(alias, value);
		}

		return Json::String(aliases.at(text));
	}
};

const Array& Rows(const Json& json)
{
	Require(json.Is_Array(), "Expected Kouku array.");
	return json.Get_Array();
}

Json Ordered(const Array& parts, const Json& order, const string& key)
{
	map<string, Json> index;

	for (const auto& item : parts)
	{
		const auto& id = item.Get_Object().at(key).Get_String();

		Require(!id.empty() && index.emplace(id, item).second, "Duplicate Kouku definition: " + id);
	}

	Array rows;

	for (const auto& id : Rows(order))
	{
		auto entry = index.extract(id.Get_String());

		Require(!entry.empty(), "Missing Kouku definition: " + id.Get_String());
		rows.push_back(std::move(entry.mapped()));
	}

	Require(index.empty(), "Extra Kouku definition.");

	return Json::Array(std::move(rows));
}

string Assemble(const Path& root, const string& pointer)
{
	const auto active = Parse(pointer).Get_Object();
	const auto generation = Generation(root, active);

	Check_Path(generation);
	size_t remaining = 32u * 1024u * 1024u;
	const auto read = [&](const string& relative)
	{
		Require(
			relative.find_first_of("\\:") == string::npos && relative.find('\0') == string::npos,
			"Invalid Kouku relative path.");

		auto path = generation;

		for (const auto& component : Utf8(relative))
		{
			Require(
				!component.empty() && !component.has_root_path() && component != L".." && component != L"." &&
					!component.native().ends_with(L'.') && !component.native().ends_with(L' '),
				"Invalid Kouku sheet path.");
			path /= component;
			Check_Path(path);
		}

		const auto data = Read_Bytes(path);

		Require(data.size() <= remaining, "Kouku authoring input too large.");
		remaining -= data.size();
		return Parse(data);
	};
	const auto bindings = read("_internal/Bindings.json").Get_Object();
	Object document = bindings.at("header").Get_Object();

	Require(
		Number(document.at("revision")) == Number(active.at("revision")) &&
			document.at("schema").Get_String() == "lostark.kouku-saydon-composition",
		"Kouku header mismatch.");
	Names names(bindings.at("references"));
	const auto part = [&](const string& path, const string& key)
	{
		const auto wrapper = names.Convert(read(path), false);

		Require(wrapper.Get_Object().size() == 1u, "Invalid Kouku wrapper: " + path);
		return wrapper.Get_Object().at(key);
	};

	for (const string key : COMMON)
	{
		document.emplace(key, part("Common/" + key + ".json", key));
	}

	Array logics = Rows(document.at("logics"));
	Array resources = Rows(document.at("presentationResources"));
	Array patterns;
	set<string> folders;

	for (const auto& name : Rows(bindings.at("patterns")))
	{
		const auto& folder = name.Get_String();

		Require(folders.emplace(folder).second && !folder.empty(), "Duplicate Kouku pattern folder.");

		auto row = names.Convert(read(folder + "/Pattern.json"), false).Get_Object();

		Require(
			folder.substr(0, folder.rfind('/')) == Gate(row.at("gateId").Get_String()) && !row.contains("stages") &&
				!row.contains("presentationOccurrences"),
			"Invalid Kouku pattern: " + folder);

		for (const auto& logic : Rows(row.at("logics")))
		{
			logics.push_back(logic);
		}

		row.erase("logics");
		row.emplace("stages", part(folder + "/Motion.json", "stages"));

		const auto visual = names.Convert(read(folder + "/Presentation.json"), false).Get_Object();

		Require(visual.size() == 2u, "Invalid Kouku presentation sheet: " + folder);

		for (const auto& resource : Rows(visual.at("presentationResources")))
		{
			resources.push_back(resource);
		}

		row.emplace("presentationOccurrences", visual.at("presentationOccurrences"));
		patterns.push_back(Json::Object(std::move(row)));
	}

	document["patterns"] = Json::Array(std::move(patterns));
	document["logics"] = Ordered(logics, bindings.at("logicOrder"), "logicId");
	document["presentationResources"] = Ordered(resources, bindings.at("resourceOrder"), "resourceId");
	string bytes = Preserve_Json(Json::Object(std::move(document)));

	Require(bytes.size() <= MAX_COMPOSITION_BYTES, "Kouku composition too large.");

	return bytes;
}

// 문서 제목과 판정 시각을 정의 앞에 둔다. 정규화 비교에서는 객체의 순서를 사용하지 않는다.
string Pretty(const Json& json, const string& pad = {})
{
	if (!json.Is_Object() && !json.Is_Array())
	{
		return Preserve_Json(json);
	}

	const string next = pad + "  ";
	string result = json.Is_Array() ? "[" : "{";
	const auto item = [&](const string& key, const Json& value)
	{
		if (result.size() > 1u)
		{
			result += ",";
		}

		result += "\n" + next;

		if (json.Is_Object())
		{
			result += "\"" + CDataJson::Escape(key) + "\": ";
		}

		result += Pretty(value, next);
	};

	if (json.Is_Array())
	{
		for (const auto& value : json.Get_Array())
		{
			item({}, value);
		}
	}
	else
	{
		constexpr string_view first[] = {
			"displayName",
			"gateId",
			"patternId",
			"logicOccurrences",
			"logics",
			"occurrenceId",
			"logicId",
			"resourceId",
			"startMs",
			"durationMs",
			"kind"};

		for (const auto key : first)
		{
			if (const auto* value = json.Find(key))
			{
				item(string(key), *value);
			}
		}

		for (const auto& [key, value] : json.Get_Object())
		{
			if (std::find(std::begin(first), std::end(first), key) == std::end(first))
			{
				item(key, value);
			}
		}
	}

	if (result.size() > 1u)
	{
		result += "\n" + pad;
	}

	return result + (json.Is_Array() ? "]" : "}");
}

void Write(const Path& path, const Json& json)
{
	const string bytes = Pretty(json) + "\n";
	std::filesystem::create_directories(path.parent_path());
	FILE* file = nullptr;

	Require(_wfopen_s(&file, path.c_str(), L"wbx") == 0 && file != nullptr, "Cannot create Kouku sheet.");

	const bool written = fwrite(bytes.data(), 1u, bytes.size(), file) == bytes.size() && fflush(file) == 0 &&
						 _commit(_fileno(file)) == 0;
	const bool closed = fclose(file) == 0;

	Require(written && closed, "Cannot flush Kouku sheet.");
}

string Folder(const Object& row)
{
	const auto& id = row.at("patternId").Get_String();
	string number = id.substr(id.rfind('_') + 1);

	Require(!number.empty() && number.find_first_not_of("0123456789") == string::npos, "Invalid pattern ordinal.");

	while (number.size() < 3u)
	{
		number.insert(number.begin(), '0');
	}

	string title;
	size_t count = 0;

	for (const char c : row.at("displayName").Get_String())
	{
		if ((c & 0xc0) != 0x80 && ++count > 40u)
		{
			break;
		}

		title +=
			static_cast<unsigned char>(c) < 32u || string_view("<>:\"/\\|?*").find(c) != string_view::npos ? '_' : c;
	}

	while (!title.empty() && (title.back() == '.' || title.back() == ' '))
	{
		title.pop_back();
	}

	return Gate(row.at("gateId").Get_String()) + "/" + number + "_" + title;
}

// 한 패턴 안에서 같은 정의를 여러 번 사용해도 그 패턴 소유다. 둘 이상이 참조하면 Common으로 옮긴다.
struct Definitions final
{
	Array order;
	map<string, Array> parts;

	Definitions(const Object& data, const string& definitions, const string& occurrences, const string& key)
	{
		map<string, set<string>> owners;

		for (const auto& row : Rows(data.at("patterns")))
		{
			const auto& pattern = row.Get_Object();

			for (const auto& occurrence : Rows(pattern.at(occurrences)))
			{
				owners[occurrence.Get_Object().at(key).Get_String()].insert(pattern.at("patternId").Get_String());
			}
		}

		for (const auto& row : Rows(data.at(definitions)))
		{
			const auto& id = row.Get_Object().at(key);
			order.push_back(id);

			const auto& users = owners[id.Get_String()];
			parts[users.size() == 1u ? *users.begin() : ""].push_back(row);
		}
	}
};

// 불완전한 세대와 이전 정상본은 활성 포인터가 가리키지 않는다. 재시도는 빈 폴더만 선점한다.
string Stage(const Path& root, const string& previous, const string& serialized)
{
	const auto source = Parse(serialized);
	auto header = source.Get_Object();
	auto active = Parse(previous).Get_Object();
	const auto current = Generation(root, active);

	Check_Path(current);
	Check_Path(current / L"_internal");

	const auto bindings = Parse(Read_Bytes(current / L"_internal/Bindings.json")).Get_Object();
	Names names(bindings.at("references"));

	Require(Number(active.at("revision")) + 1u == Number(header.at("revision")), "Stale Kouku revision.");
	active["revision"] = header.at("revision");
	active.erase("edition");
	Path generation = Generation(root, active);

	for (uint32_t edition = 2; !std::filesystem::create_directory(generation); ++edition)
	{
		Require(edition <= 10000u, "Too many inactive Kouku generations.");
		active["edition"] = Json::Number(edition);
		generation = Generation(root, active);
	}

	Definitions logics(header, "logics", "logicOccurrences", "logicId");
	Definitions effects(header, "presentationResources", "presentationOccurrences", "resourceId");
	Array folders;
	const auto save = [&](const string& relative, Object fields)
	{
		Write(generation / Utf8(relative), names.Convert(Json::Object(std::move(fields)), true));
	};

	for (const auto& pattern : Rows(header.at("patterns")))
	{
		auto row = pattern.Get_Object();
		const auto folder = Folder(row);
		const auto& id = row.at("patternId").Get_String();
		folders.push_back(Json::String(folder));
		save(folder + "/Motion.json", {{"stages", row.at("stages")}});
		save(
			folder + "/Presentation.json",
			{{"presentationOccurrences", row.at("presentationOccurrences")},
			 {"presentationResources", Json::Array(std::move(effects.parts[id]))}});
		row.erase("stages");
		row.erase("presentationOccurrences");
		row.emplace("logics", Json::Array(std::move(logics.parts[id])));
		save(folder + "/Pattern.json", std::move(row));
	}

	header.erase("patterns");
	header["logics"] = Json::Array(std::move(logics.parts[""]));
	header["presentationResources"] = Json::Array(std::move(effects.parts[""]));

	for (const string key : COMMON)
	{
		save("Common/" + key + ".json", {{key, header.at(key)}});
		header.erase(key);
	}

	Write(
		generation / L"_internal/Bindings.json",
		Json::Object(
			{{"header", Json::Object(std::move(header))},
			 {"patterns", Json::Array(std::move(folders))},
			 {"references", Json::Object(std::move(names.refs))},
			 {"logicOrder", Json::Array(std::move(logics.order))},
			 {"resourceOrder", Json::Array(std::move(effects.order))}}));

	const auto pointer = Pretty(Json::Object(std::move(active))) + "\n";
	const auto bytes = Assemble(root, pointer);
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate;
	string status;

	Require(
		bytes == Preserve_Json(source) && CKoukuSaydonCompositionDocument::Parse_Text(bytes, candidate, status) &&
			CKoukuSaydonCompositionDocument::Serialize(candidate) == serialized,
		"New Kouku generation verification failed.");

	return pointer;
}
NS_END

bool_t Read_Text(
	const std::filesystem::path& path,
	const std::uintmax_t limit,
	string& outText,
	string& status,
	const string_view label,
	string* outPointer = nullptr)
{
	try
	{
		const auto root = ReadableKouku::Root(path);

		if (root.empty())
		{
			if (outPointer)
			{
				outPointer->clear();
			}

			return Read_Raw(path, limit, outText, status, label);
		}

		ReadableKouku::Check_Path(root.parent_path());
		ReadableKouku::Check_Path(root);

		const auto active = root / L"Active.json";
		const auto pointer = ReadableKouku::Read_Bytes(active);
		auto staged = ReadableKouku::Assemble(root, pointer);
		ReadableKouku::Require(pointer == ReadableKouku::Read_Bytes(active), "Kouku generation changed during load.");

		if (outPointer)
		{
			*outPointer = pointer;
		}

		outText = std::move(staged);
		return true;
	}
	catch (const std::exception& error)
	{
		status = string(label) + ": " + error.what();
		return false;
	}
}

// 정규화한 JSON 표현을 비교한다. 수치의 부동소수점 토큰 여부도 구분하지만 원본 공백과 표기 전체를 보존하지는 않는다.
// 호출 위치 · KoukuCompositionValidation::Merge_CompositionValue
bool Same_CompositionValue(const DATA_JSON_VALUE* left, const DATA_JSON_VALUE* right)
{
	return (!left || !right) ? left == right : Preserve_Json(*left) == Preserve_Json(*right);
}

// 행별로 병합할 수 있는 배열만 stable ID 키를 지정한다. 나머지 배열은 순서와 값 전체를 하나의 변경으로 비교한다.
// 호출 위치 · KoukuCompositionValidation::Merge_CompositionValue (반환값을 identity에 저장)
string_view Composition_ArrayIdentity(const string_view field)
{
	if (field == "patterns")
	{
		return "patternId";
	}

	if (field == "stages")
	{
		return "stageId";
	}

	if (field == "logics")
	{
		return "logicId";
	}

	if (field == "summons")
	{
		return "summonId";
	}

	if (field == "worlds")
	{
		return "worldId";
	}

	if (field == "sceneProfiles")
	{
		return "sceneProfileId";
	}

	if (field == "presentationResources")
	{
		return "resourceId";
	}

	if (field == "folders")
	{
		return "folderId";
	}

	if (field == "bundles")
	{
		return "bundleId";
	}

	if (field == "members")
	{
		return "memberId";
	}

	if (field == "patternFlows")
	{
		return "flowId";
	}

	if (field == "entries")
	{
		return "entryId";
	}

	if (field == "timelineSelectionGroups")
	{
		return "groupId";
	}

	if (field == "patternSpawns")
	{
		return "spawnId";
	}

	if (field == "animationOccurrences" || field == "logicOccurrences" || field == "presentationOccurrences" ||
		field == "summonOccurrences" || field == "worldOccurrences" || field == "sceneProfileOccurrences" ||
		field == "patternOccurrences")
	{
		return "occurrenceId";
	}

	// 판단 1. 좌표, 순서 있는 문자열 참조 목록과 알 수 없는 payload 배열은 원소별 병합 없이 하나의 값으로 취급한다.
	return {};
}

// 호출 위치 · KoukuCompositionValidation::Merge_CompositionValue
bool Is_CompositionAllocationWatermark(const string& path, const string_view field)
{
	// 판단 1. 다음 ID 번호를 담는 알려진 위치만 할당 메타데이터로 인정한다. 이름만 비슷한 임의 필드에는 최댓값 병합을
	// 적용하지 않는다.
	const auto listed = [field](initializer_list<string_view> names)
	{
		return std::find(names.begin(), names.end(), field) != names.end();
	};

	if (path == "$." + string(field))
	{
		return listed(
			{"nextPatternOrdinal",
			 "nextFolderOrdinal",
			 "nextBundleOrdinal",
			 "nextLogicOrdinal",
			 "nextSummonOrdinal",
			 "nextWorldOrdinal",
			 "nextSceneProfileOrdinal",
			 "nextPresentationResourceOrdinal"});
	}

	const auto rowEnd = path.find("].");

	if (rowEnd == string::npos || path.substr(rowEnd + 2u) != field)
	{
		return false;
	}

	if (path.starts_with("$.patterns[patternId="))
	{
		return listed(
			{"nextStageOrdinal",
			 "nextAnimationOrdinal",
			 "nextLogicOccurrenceOrdinal",
			 "nextSummonOccurrenceOrdinal",
			 "nextWorldOccurrenceOrdinal",
			 "nextSceneProfileOccurrenceOrdinal",
			 "nextPresentationOccurrenceOrdinal",
			 "nextPatternOccurrenceOrdinal",
			 "nextTimelineSelectionGroupOrdinal"});
	}

	return path.starts_with("$.bundles[bundleId=") &&
		   listed({"nextMemberOrdinal", "nextSceneProfileOccurrenceOrdinal", "nextPresentationOccurrenceOrdinal"});
}

// Save_Atomic의 기준본, 편집 초안과 최신 디스크 값을 재귀적으로 비교한다. 입력 JSON은 모두 읽기 전용으로 차용한다.
// 같은 필드의 서로 다른 수정, 삭제와 수정 또는 양립할 수 없는 순서는 충돌로 보고한다.
// 호출 위치 · KoukuCompositionValidation::Merge_CompositionDraft
bool Merge_CompositionValue(
	const DATA_JSON_VALUE* base,
	const DATA_JSON_VALUE* draft,
	const DATA_JSON_VALUE* current,
	const string& path,
	const string_view field,
	optional<DATA_JSON_VALUE>& result,
	string& status)
{
	const auto take = [&](const DATA_JSON_VALUE* value)
	{
		result = value ? optional<DATA_JSON_VALUE>(*value) : nullopt;
		return true;
	};

	if (Same_CompositionValue(draft, current))
	{
		return take(draft);
	}

	if (Same_CompositionValue(draft, base))
	{
		return take(current);
	}

	if (Same_CompositionValue(current, base))
	{
		return take(draft);
	}

	const auto conflict = [&](const string_view reason)
	{
		status = string(reason) + " at " + path;
		return false;
	};

	if (!base || !draft || !current)
	{
		return conflict("Conflicting addition or deletion versus edit");
	}

	// 판단 1. 다음 ID 번호는 저작 값이 아니라 할당 메타데이터다. 두 편집의 최댓값으로 이미 사용한 번호를 예약한다.
	// 같은 stable ID 행의 내용 충돌은 이 처리로 숨기지 않고 아래 병합에서 계속 검사한다.
	if (Is_CompositionAllocationWatermark(path, field) && base->Is_Number() && draft->Is_Number() &&
		current->Is_Number() && draft->Get_Number() >= base->Get_Number() &&
		current->Get_Number() >= base->Get_Number())
	{
		result = DATA_JSON_VALUE::Number((std::max)(draft->Get_Number(), current->Get_Number()));
		return true;
	}

	// 판단 2. base의 JSON 태그를 검사한 뒤 Get_Object로 값을 읽는다.
	if (base->Is_Object() && draft->Is_Object() && current->Is_Object())
	{
		set<string> keys;

		for (const auto* object : {base, draft, current})
		{
			for (const auto& [key, value] : object->Get_Object())
			{
				keys.insert(key);
			}
		}

		DATA_JSON_VALUE::OBJECT merged;

		for (const auto& key : keys)
		{
			optional<DATA_JSON_VALUE> value;

			if (!Merge_CompositionValue(
					base->Find(key),
					draft->Find(key),
					current->Find(key),
					path + "." + key,
					key,
					value,
					status))
			{
				return false;
			}

			if (value)
			{
				merged.emplace(key, std::move(*value));
			}
		}

		result = DATA_JSON_VALUE::Object(std::move(merged));
		return true;
	}

	const auto identity = Composition_ArrayIdentity(field);

	if (!base->Is_Array() || !draft->Is_Array() || !current->Is_Array() || identity.empty())
	{
		return conflict("Different edits to the same field");
	}

	using ROWS = map<string, const DATA_JSON_VALUE*, std::less<>>;
	array<ROWS, 3> rows;
	array<vector<string>, 3> orders;
	const DATA_JSON_VALUE* arrays[] = {base, draft, current};

	for (size_t side = 0; side < rows.size(); ++side)
	{
		for (const auto& value : arrays[side]->Get_Array())
		{
			const auto* id = value.Is_Object() ? value.Find(identity) : nullptr;

			if (!id || !id->Is_String() || id->Get_String().empty() ||
				!rows[side].emplace(id->Get_String(), &value).second)
			{
				return conflict("Missing or duplicate stable array identity");
			}

			orders[side].push_back(id->Get_String());
		}
	}

	set<string> ids;

	for (const auto& side : rows)
	{
		for (const auto& [id, value] : side)
		{
			ids.insert(id);
		}
	}

	DATA_JSON_VALUE::OBJECT mergedRows;

	for (const auto& id : ids)
	{
		const auto find = [&](size_t side) -> const DATA_JSON_VALUE*
		{
			const auto found = rows[side].find(id);

			return found == rows[side].end() ? nullptr : found->second;
		};
		optional<DATA_JSON_VALUE> value;

		if (!Merge_CompositionValue(
				find(0),
				find(1),
				find(2),
				path + "[" + string(identity) + "=" + id + "]",
				{},
				value,
				status))
		{
			return false;
		}

		if (value)
		{
			mergedRows.emplace(id, std::move(*value));
		}
	}

	array<vector<string>, 3> retainedOrder;

	for (size_t side = 0; side < rows.size(); ++side)
	{
		for (const auto& id : orders[side])
		{
			if (rows[0].contains(id) && mergedRows.contains(id))
			{
				retainedOrder[side].push_back(id);
			}
		}
	}

	const bool draftReordered = retainedOrder[1] != retainedOrder[0];
	const bool currentReordered = retainedOrder[2] != retainedOrder[0];

	if (draftReordered && currentReordered && retainedOrder[1] != retainedOrder[2])
	{
		return conflict("Conflicting stable-ID order changes");
	}

	const auto& retained = draftReordered ? retainedOrder[1] : retainedOrder[2];

	// 기존 행의 선택된 순서와 양쪽에서 새 행을 삽입한 위치 관계를 모두 간선으로 보존한다.
	// 순환이 생기면 실제 순서 충돌로 거절하며 어느 행도 임의로 버리지 않는다.
	map<string, set<string>, std::less<>> edges;
	map<string, size_t, std::less<>> incoming, rank;

	for (const auto& [id, value] : mergedRows)
	{
		incoming.emplace(id, 0u);
	}

	const auto edge = [&](const string& from, const string& to)
	{
		if (edges[from].insert(to).second)
		{
			++incoming.at(to);
		}
	};

	for (size_t index = 1; index < retained.size(); ++index)
	{
		edge(retained[index - 1], retained[index]);
	}

	for (const auto side : {1u, 2u})
	{
		string previous;

		for (const auto& id : orders[side])
		{
			if (!mergedRows.contains(id))
			{
				continue;
			}

			if (!rank.contains(id))
			{
				rank.emplace(id, rank.size());
			}

			if (!previous.empty() && (!rows[0].contains(previous) || !rows[0].contains(id)))
			{
				edge(previous, id);
			}

			previous = id;
		}
	}

	set<pair<size_t, string>> ready;

	for (const auto& [id, count] : incoming)
	{
		if (!count)
		{
			ready.emplace(rank.at(id), id);
		}
	}

	DATA_JSON_VALUE::ARRAY merged;

	while (!ready.empty())
	{
		const string id = ready.begin()->second;
		ready.erase(ready.begin());
		merged.push_back(std::move(mergedRows.at(id)));

		for (const auto& successor : edges[id])
		{
			if (--incoming.at(successor) == 0u)
			{
				ready.emplace(rank.at(successor), successor);
			}
		}
	}

	if (merged.size() != mergedRows.size())
	{
		return conflict("Conflicting insertion anchors or row order");
	}

	result = DATA_JSON_VALUE::Array(std::move(merged));

	return true;
}

// 키 병합 뒤 새로 격리된 행이 생기면 저장을 거절한다. 기존 오류는 원본 JSON이 바이트 단위로 같은 행만 유지한다.
// 호출 위치 · KoukuCompositionValidation::Merge_CompositionDraft
template <class Row>
bool Validate_MergedIsolation(
	const vector<Row>& mergedRows,
	const vector<Row>& baselineRows,
	const vector<Row>& draftRows,
	const vector<Row>& currentRows,
	string_view collection,
	string_view identity,
	string Row::* member,
	string& status)
{
	for (const auto& row : mergedRows)
	{
		if (row.strLoadError.empty())
		{
			continue;
		}

		// 판단 1. 이 실패 행의 보존 JSON만 세 후보에서 검색한다. 벡터 주소와 순서는 비교에서 제외한다.
		const auto alreadyIsolated = [&row](const vector<Row>& rows)
		{
			return std::any_of(
				rows.begin(),
				rows.end(),
				[&row](const Row& previous)
				{
					return !previous.strLoadError.empty() && previous.strPreservedJson == row.strPreservedJson;
				});
		};

		if (!alreadyIsolated(baselineRows) && !alreadyIsolated(draftRows) && !alreadyIsolated(currentRows))
		{
			status = "Merged validation failed at $." + string(collection) + "[" + string(identity) + "=" +
					 (row.*member) + "]: " + row.strLoadError;
			return false;
		}
	}

	return true;
}

// 저장 직전의 세 문서를 JSON 필드별로 병합한 뒤 다시 파싱한다. 새 오류 행이 생기면 병합을 거절한다.
// 실패 전에 merged에 파싱 결과가 들어갈 수 있으므로 Save_Atomic은 별도 임시 문서를 전달한다.
// 호출 위치 · CKoukuSaydonCompositionDocument::Save_Atomic
bool Merge_CompositionDraft(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& baseline,
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& draft,
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& current,
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& merged,
	string& status)
{
	auto baseProjection = baseline;
	auto draftProjection = draft;
	// 판단 1. revision은 잠금을 얻은 저장자가 정한다. 저작 필드의 변경은 revision과 분리해 병합한다.
	baseProjection.iRevision = draftProjection.iRevision = current.iRevision;
	DATA_JSON_VALUE baseJson, draftJson, currentJson;

	if (!CDataJson::Parse(CKoukuSaydonCompositionDocument::Serialize(baseProjection), baseJson, status) ||
		!CDataJson::Parse(CKoukuSaydonCompositionDocument::Serialize(draftProjection), draftJson, status) ||
		!CDataJson::Parse(CKoukuSaydonCompositionDocument::Serialize(current), currentJson, status))
	{
		return false;
	}

	optional<DATA_JSON_VALUE> mergedJson;

	if (!Merge_CompositionValue(&baseJson, &draftJson, &currentJson, "$", {}, mergedJson, status) || !mergedJson ||
		!CKoukuSaydonCompositionDocument::Parse_Text(Preserve_Json(*mergedJson), merged, status))
	{
		return false;
	}

	return Validate_MergedIsolation(
			   merged.Patterns,
			   baseline.Patterns,
			   draft.Patterns,
			   current.Patterns,
			   "patterns",
			   "patternId",
			   &KOUKU_SAYDON_COMPOSITION_PATTERN::strPatternId,
			   status) &&
		   Validate_MergedIsolation(
			   merged.Folders,
			   baseline.Folders,
			   draft.Folders,
			   current.Folders,
			   "folders",
			   "folderId",
			   &KOUKU_SAYDON_COMPOSITION_FOLDER::strFolderId,
			   status) &&
		   Validate_MergedIsolation(
			   merged.Bundles,
			   baseline.Bundles,
			   draft.Bundles,
			   current.Bundles,
			   "bundles",
			   "bundleId",
			   &KOUKU_SAYDON_COMPOSITION_BUNDLE::strBundleId,
			   status);
}

// 저장에 실패한 임시 파일만 제거한다. 정리 실패는 별도 예외를 던지지 않고 원래 실패 결과를 유지한다.
// 호출 위치 · CKoukuSaydonCompositionDocument::Save_Atomic
void Remove_Temporary(const std::filesystem::path& path)
{
	error_code ignored;
	std::filesystem::remove(path, ignored);
}

// Save_Atomic 호출 동안 잠금 파일 핸들을 단독 소유한다. 소멸 시 닫혀 파일도 삭제되는 프로세스 간 저장 잠금이다.
// 문서 객체의 메모리에 대한 스레드 동기화를 대신하지 않는다.
class COMPOSITION_WRITER_LOCK final
{
public:
	// 동일 경로의 다른 저장자가 있으면 기다리지 않고 실패한다. 삭제 가능한 고아 잠금만 한 번 정리하여 다시 시도한다.
	// 호출 위치 · CKoukuSaydonCompositionDocument::Save_Atomic
	bool_t Acquire(const std::filesystem::path& destination, string& outStatus)
	{
		m_Path = destination;
		m_Path += L".writer.lock";

		const auto createLock = [this]()
		{
			return CreateFileW(
				m_Path.c_str(),
				GENERIC_READ | GENERIC_WRITE,
				0u,
				nullptr,
				CREATE_NEW,
				FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
				nullptr);
		};

		m_hFile = createLock();

		const DWORD firstError = INVALID_HANDLE_VALUE == m_hFile ? GetLastError() : ERROR_SUCCESS;

		if (INVALID_HANDLE_VALUE == m_hFile &&
			(firstError == ERROR_FILE_EXISTS || firstError == ERROR_ALREADY_EXISTS) && DeleteFileW(m_Path.c_str()))
		{
			// 판단 1. 살아 있는 저장자는 삭제 공유를 허용하지 않는다. 삭제 성공은 이전 구현이 남긴 고아 잠금 파일 복구에만 해당한다.
			// 현재 저장 중인 다른 핸들을 강제로 해제하지 않는다.
			m_hFile = createLock();
		}

		if (INVALID_HANDLE_VALUE == m_hFile)
		{
			outStatus = "KoukuSaydon composition writer lock is already held or unavailable.";
			m_Path.clear();
			return false;
		}

		return true;
	}

private:
	std::filesystem::path m_Path;
	HANDLE m_hFile = INVALID_HANDLE_VALUE;

public:
	// 객체의 수명이 끝날 때 m_hFile에 CloseHandle 적용으로 획득한 자원을 정리한다.
	~COMPOSITION_WRITER_LOCK()
	{
		if (INVALID_HANDLE_VALUE != m_hFile)
		{
			CloseHandle(m_hFile);
		}
	}
};
NS_END

using namespace Client::KoukuCompositionValidation;

NS_BEGIN(Client)
// 문서 객체가 경로를 소유한다. 생성만으로 디스크를 읽거나 편집 상태를 초기 문서로 확정하지 않는다.
CKoukuSaydonCompositionDocument::CKoukuSaydonCompositionDocument(std::filesystem::path path) : m_Path(std::move(path))
{
}

// Workbench의 기본 보스 편집 문서를 프로젝트 Data 루트에서 찾는다. Bin 게시 데이터 경로와 구분한다.
std::filesystem::path CKoukuSaydonCompositionDocument::Resolve_Path()
{
	return CProjectDataRoot::Resolve(std::filesystem::path(L"KoukuSaydon/KoukuSaydonComposition.json"));
}

bool_t CKoukuSaydonCompositionDocument::Read_Source(
	const std::filesystem::path& path, string& outText, string& outStatus)
{
	return Read_Text(path, MAX_COMPOSITION_BYTES, outText, outStatus, "KoukuSaydon composition");
}

std::filesystem::path CKoukuSaydonCompositionDocument::Source_Target(const std::filesystem::path& path)
{
	const auto root = ReadableKouku::Root(path);

	return root.empty() ? path : root / L"Active.json";
}

bool_t CKoukuSaydonCompositionDocument::Stage_LinkedSave(
	const string& serialized, const string& before, string& after, string& status) const
{
	try
	{
		string current, pointer;

		if (!m_bHasLastGood ||
			!Read_Text(m_Path, MAX_COMPOSITION_BYTES, current, status, "Linked Kouku composition", &pointer))
		{
			return false;
		}

		ReadableKouku::Require(
			current == m_strBaselineSourceBytes && m_bSplitSource == !pointer.empty() &&
				before == (m_bSplitSource ? pointer : current),
			"Linked Kouku baseline changed.");
		after = m_bSplitSource ? ReadableKouku::Stage(Source_Target(m_Path).parent_path(), pointer, serialized)
							   : serialized;
		string latest, active;

		return Read_Text(m_Path, MAX_COMPOSITION_BYTES, latest, status, "Linked Kouku source", &active) &&
			   active == pointer && latest == current;
	}
	catch (const exception& error)
	{
		status = error.what();
		return false;
	}
}

// 시퀀서용 저작 문서를 같은 프로젝트 Data 루트에서 찾는다.
std::filesystem::path CKoukuSaydonCompositionDocument::Resolve_SequencePath()
{
	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Compositions/Sequences/KoukuSaydonSequenceComposition.json"));
}

// 고정 프로필 목록에 존재하는지 확인한다. 실제 파일의 로드 성공 여부를 반환하지는 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Is_AppendAdmitted(KoukuSaydonActionWorkbench_Animation.cpp)
bool_t CKoukuSaydonCompositionDocument::Is_KnownProfile(const string_view profileId)
{
	return nullptr != Find_Profile(profileId);
}

// 자막 입력에만 엄격한 UTF-8과 제어 문자 검사를 적용한다. 개행은 허용하지만 꺾쇠와 다른 제어 문자는 거절한다.
// 호출 위치 · KoukuCompositionValidation::Validate_Shape
bool_t CKoukuSaydonCompositionDocument::Is_ValidSubtitleText(const string_view text)
{
	return KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE::Is_ValidSubtitleText(text);
}

// 원본 프로필 07은 실제 actor 몸체 05에 대응시킨다. 반환 view는 정적 문자열을 차용하며 모르는 ID는 비어 있다.
// 호출 위치 · KoukuCompositionValidation::Validate_Shape
string_view CKoukuSaydonCompositionDocument::Resolve_ActorProfileId(const string_view sourceProfileId)
{
	const auto* const profile = Find_Profile(sourceProfileId);

	// 판단 1. profile의 멤버 pProfileId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == profile)
	{
		return {};
	}

	return sourceProfileId == "MN_RPCT_07" ? "MN_RPCT_05" : profile->pProfileId;
}

NS_END

NS_BEGIN(Client::KoukuCompositionValidation)
// 관문, actor와 Server의 stable placement 및 archetype 연결이다. 아래 조회의 view는 이 정적 테이블을 차용한다.
struct BOSS_PLACEMENT_CONTRACT
{
	string_view gate, actor, placement, archetype;
};

constexpr array<BOSS_PLACEMENT_CONTRACT, 6u> BOSS_PLACEMENTS = {{
	{"GATE1", "MN_RPCZ_00", "boss.koukusaydon.g1.kouku", "BOSS_KOUKUSAYDON_G1_KOUKU"},
	{"GATE1", "MN_RPCT_05", "boss.koukusaydon.g1.saydon", "BOSS_KOUKUSAYDON_G1_SAYDON"},
	{"GATE2", "MN_RPCZ_00", "boss.koukusaydon.g2.kouku", "BOSS_KOUKUSAYDON_G2_KOUKU"},
	{"GATE2", "MN_RPCT_06", "boss.koukusaydon.g2.big-saydon", "BOSS_KOUKUSAYDON_G2_BIG_SAYDON"},
	{"GATE3", "MN_RPCT_05", "boss.koukusaydon.g3.saydon", "BOSS_KOUKUSAYDON_G3_SAYDON"},
	{"BINGO", "MN_RPCT_05", "boss.koukusaydon.bingo.saydon", "BOSS_KOUKUSAYDON_BINGO_SAYDON"},
}};
NS_END

NS_BEGIN(Client)
// 저작 문서가 지원하는 관문 문자열만 허용한다.
// 호출 위치 · KoukuCompositionValidation::Validate_Folder
bool_t CKoukuSaydonCompositionDocument::Is_KnownGate(const string_view gateId)
{
	return gateId == "GATE1" || gateId == "GATE2" || gateId == "GATE3" || gateId == "BINGO";
}

// 관문과 actor에 맞는 기본 배치를 찾는다. 대응이 없으면 빈 view로 실패를 알린다. <- string_view 매개변수의 의미는 뭘까? 왜 string_view를 사용할까?
//string과 string_view의 차이점이 뭘까?
// 호출 위치 · KoukuCompositionValidation::Validate_Shape
string_view CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(
	const string_view gateId, const string_view actorProfileId)
{
	// 판단 1. BOSS_PLACEMENTS의 항목이 조건을 만족하면 value.placement을 돌려준다. 끝까지 일치하지 않을 때의 결과는 {}이다.
	for (const auto& value : BOSS_PLACEMENTS)
	{
		if (value.gate == gateId && value.actor == actorProfileId)
		{
			return value.placement;
		}
	}

	return {};
}

// 배치 ID에서 생성 정의의 archetype ID를 찾는다. 객체를 생성하거나 Server 상태를 바꾸지 않는다.
// 호출 위치 · Collect_ActorWorldProps(EffectCompositionModelPreview.cpp)
string_view CKoukuSaydonCompositionDocument::Resolve_BossArchetypeId(const string_view placementId)
{
	// 판단 1. BOSS_PLACEMENTS의 항목이 조건을 만족하면 value.archetype을 돌려준다. 끝까지 일치하지 않을 때의 결과는 {}이다.
	for (const auto& value : BOSS_PLACEMENTS)
	{
		if (value.placement == placementId)
		{
			return value.archetype;
		}
	}

	return {};
}

// 배치 ID에서 저작할 actor 프로필을 찾는다. 등록되지 않은 배치는 빈 view를 반환한다.
// 호출 위치 · Read_ModelProjection(EffectCompositionModelPreview.cpp)
string_view CKoukuSaydonCompositionDocument::Resolve_ActorProfileForPlacement(const string_view placementId)
{
	// 판단 1. BOSS_PLACEMENTS의 항목이 조건을 만족하면 value.actor을 돌려준다. 끝까지 일치하지 않을 때의 결과는 {}이다.
	for (const auto& value : BOSS_PLACEMENTS)
	{
		if (value.placement == placementId)
		{
			return value.actor;
		}
	}

	return {};
}

bool CKoukuSaydonCompositionDocument::Parse_Text(
	string_view text, KOUKU_SAYDON_COMPOSITION_DOCUMENT& outDocument, string& outStatus)
{
	return CKoukuCompositionParser::Parse_Document(text, outDocument, outStatus);
}

// Reload가 네 프로필의 읽기 전용 Action 참조를 각각 읽는다. 한 참조가 실패해도 다른 참조와 Composition 편집은 유지한다.
// 반환 true는 시도 완료를 뜻하며 모든 참조의 로드 성공을 뜻하지 않는다. 개별 오류는 outStatus에 모은다.
bool_t CKoukuSaydonCompositionDocument::Load_ImmutableActionReferences(
	KOUKU_SAYDON_ACTION_REFERENCE_SET& outReferences, string& outStatus)
{
	KOUKU_SAYDON_ACTION_REFERENCE_SET staged;
	string errors;

	for (size_t index = 0u; index < ACTION_PROFILES.size(); ++index)
	{
		const auto& profile = ACTION_PROFILES[index];
		string bytes, status;
		auto& reference = staged.Documents[index];

		// 판단 1. 이번 순회의 ID 기준은 profile이다. reference.strProfileId 값이 다르면 이 항목을 건너뛴다.
		if (!Read_Text(
				CKoukuSaydonAnimationActionDocument::Resolve_ReferencePath(profile.pProfileId),
				MAX_REFERENCE_BYTES,
				bytes,
				status,
				"KoukuSaydon action reference") ||
			!CKoukuSaydonAnimationActionDocument::Parse_ReferenceText(bytes, reference, status, true) ||
			reference.strProfileId != profile.pProfileId || reference.strModelAssetId != profile.pModelAssetId)
		{
			reference = {};
			errors += string(profile.pProfileId) + ": " + status + "\n";
			continue;
		}

		staged.SourceBytes[index] = std::move(bytes);
	}

	// 일부 참조 리소스의 실패는 Composition 편집과 다른 프로필의 로드를 취소하지 않는다.
	outReferences = std::move(staged);
	outStatus = errors.empty() ? "Loaded KoukuSaydon resources." : errors;

	return true;
}

// 방향별 소환 자식의 Logic을 검사한다. 허용된 즉시 방향 전환과 HP 또는 광기 접촉 결과로 범위를 제한한다.
bool_t CKoukuSaydonCompositionDocument::Validate_CrossDirectionChildLogic(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const KOUKU_SAYDON_COMPOSITION_PATTERN& child, string& status)
{
	// 방향 자식 선택 목록과 소환 구간 검증이 호출한다. 문서/자식은 읽기만 하며
	// 성공 시 status를 비우지는 않는다. 전체 문서 형태 검증은 별도 단계다.
	const auto findLogic = [&](const string& id) -> const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION*
	{
		const auto row = std::find_if(
			document.Logics.begin(),
			document.Logics.end(),
			[&](const auto& value)
			{
				return value.strLogicId == id;
			});

		return row == document.Logics.end() ? nullptr : &*row;
	};

	// 판단 1. 이 검사는 enabled에 따라 행을 생략하지 않는다. 이동 배율 0의 1..34ms 방향 전환은
	// 세 결과 목록이 모두 비어 있을 때만 즉시 방향 전환으로 인정한다.
	for (const auto& contact : child.LogicOccurrences)
	{
		const auto* definition = findLogic(contact.strLogicId);
		const bool instantFacing =
			definition && definition->strLogicType == "TRIGGER" && definition->strTriggerKind == "BOSS_TRACK_TARGET" &&
			definition->Tracking.fFollowSpeedScale == 0.0 && contact.iDurationMs >= 1u && contact.iDurationMs <= 34u &&
			contact.OnSuccessLogicIds.empty() && contact.OnFailLogicIds.empty() && contact.OnTimeoutLogicIds.empty();

		if (instantFacing)
		{
			continue;
		}

		if (!definition ||
			(definition->strJudgementKind != "AREA_OVERLAP" && definition->strTriggerKind != "ENTER_AREA"))
		{
			status = "Direction child " + child.strPatternId + " Logic " + contact.strOccurrenceId +
					 " must be an overlap contact or an instant facing Trigger (1..34 ms, no movement/results).";
			return false;
		}

		// 접촉 Logic의 세 결과 목록은 각각 정의를 찾아 결과 종류를 제한한다.
		// 이 함수는 종류 문자열을 확인하며 RESULT 타입 여부까지 별도로 확인하지 않는다.
		for (const auto* outcomes : {&contact.OnSuccessLogicIds, &contact.OnFailLogicIds, &contact.OnTimeoutLogicIds})
		{
			for (const auto& outcome : *outcomes)
			{
				const auto* result = findLogic(outcome);

				if (!result ||
					(result->strOutcomeKind != "FIXED_DAMAGE" && result->strOutcomeKind != "MAX_HP_PERCENT_DAMAGE" &&
					 result->strOutcomeKind != "MADNESS_GAUGE_ADD_PERCENT"))
				{
					status = "Direction child Result must change contact HP or madness: " + child.strPatternId;
					return false;
				}
			}
		}
	}

	return true;
}

// 방향별 자식 구간을 검증한 뒤 해석한다. 성공한 구간 목록만 반환하며 실패하면 기존 출력 목록을 보존한다.
bool_t CKoukuSaydonCompositionDocument::Try_ResolveCrossDirectionWindows(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	vector<KOUKU_SAYDON_COMPOSITION_CROSS_DIRECTION_WINDOW>& outWindows,
	string& outStatus)
{
	// Workbench의 표시와 PresentationPlayer의 clone 준비가 사용한다. 검증 helper가 한 번
	// 해석한 뒤 실제 출력용으로 다시 해석하며, 두 단계 성공 뒤 오류 문자열을 비운다.
	// 판단 1. Resolve_CrossDirectionWindows도 pattern를 사용하므로 먼저 Validate_CrossDirectionWindows의 결과를 확인한다.
	// 이 경우에는 false를 반환한다.
	if (!Validate_CrossDirectionWindows(document, pattern, outStatus))
	{
		return false;
	}

	if (!Resolve_CrossDirectionWindows(document, pattern, outWindows, outStatus))
	{
		return false;
	}

	outStatus.clear();

	return true;
}

// 소환 배치가 가리키는 같은 actor와 관문의 독립적인 자식 패턴을 검사한다. 중첩 소환과 공유 상태 제어는 제한한다.
// 호출 위치 · KoukuCompositionValidation::Validate_RealGazeSummons
bool_t CKoukuSaydonCompositionDocument::Validate_SummonPatternTarget(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& owner,
	const string_view targetPatternId,
	string& outStatus)
{
	// Workbench 소환 후보와 문서 검증이 사용한다. 같은 관문·actor·boss의 다른 MECHANIC만 받고
	// 명시적인 실패는 진단 문자열만 바꾸며 document/owner/대상 패턴은 변경하지 않는다.
	const auto target = std::find_if(
		document.Patterns.begin(),
		document.Patterns.end(),
		[&](const auto& row)
		{
			return row.strPatternId == targetPatternId;
		});
	const auto fail = [&](const char* reason)
	{
		outStatus = "Summon Pattern " + string(targetPatternId) + ": " + reason;
		return false;
	};

	if (target == document.Patterns.end() || !target->strLoadError.empty())
	{
		return fail("target is missing or invalid.");
	}

	if (target->strPatternId == owner.strPatternId || target->strGateId != owner.strGateId ||
		target->strActorProfileId != owner.strActorProfileId || target->strCategory != "MECHANIC" ||
		target->strTargetBossPlacementId != owner.strTargetBossPlacementId)
	{
		return fail("choose another MECHANIC Pattern with the same Gate, actor and boss target.");
	}

	// 판단 1. 대상이 다시 다른 자식/소환/World/Scene을 소유하거나 절대 BossMotion·spawn 복귀·전투 진입·부모 timeline을 제어하면 거절한다.
	// 단계의 retarget도 이 독립 소환 actor 경계에서 허용하지 않는다.
	if (!target->PatternOccurrences.empty() || !target->SummonOccurrences.empty() ||
		!target->WorldOccurrences.empty() || !target->SceneProfileOccurrences.empty() || target->BossMotion ||
		target->bEnterCombatOnFinish || target->bResetBossToSpawn || target->ResetBossYawDegrees ||
		std::any_of(
			document.Folders.begin(),
			document.Folders.end(),
			[&](const auto& folder)
			{
				return folder.strTimelinePatternId == target->strPatternId;
			}) ||
		std::any_of(
			target->Stages.begin(),
			target->Stages.end(),
			[](const auto& stage)
			{
				return stage.bRetargetOnEnter;
			}))
	{
		return fail("nested Summon, Parent, World, Scene and boss movement overrides are unavailable.");
	}

	// 판단 2. 소환 actor의 표현은 BOSS anchor의 Effect/Sound/Collider만 받는다.
	// World 연결은 허용하지 않으며 Logic 배치 연결은 Collider에만 허용한다.
	for (const auto& box : target->PresentationOccurrences)
	{
		const auto resource = std::find_if(
			document.PresentationResources.begin(),
			document.PresentationResources.end(),
			[&](const auto& row)
			{
				return row.strResourceId == box.strResourceId;
			});

		if (resource == document.PresentationResources.end() ||
			(resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
			 resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::SOUND &&
			 resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER) ||
			box.Anchor.strAnchorKind != "BOSS" || !box.Anchor.strWorldId.empty() ||
			!box.Anchor.strWorldOccurrenceId.empty() ||
			(!box.Anchor.strLogicOccurrenceId.empty() && resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER))
		{
			return fail("spawned presentation supports actor-bound BOSS Effect, Sound and contact Collider rows.");
		}
	}

	// 판단 3. 대상의 Logic은 enabled와 무관하게 검사한다. 접촉 종류는 세 결과 목록의 RESULT 타입과
	// 피해/광기 결과를 확인하고, 그 외에는 결과 없는 ALBION_AIRBORNE JUMP/SLAM만 허용한다.
	for (const auto& box : target->LogicOccurrences)
	{
		const auto logic = std::find_if(
			document.Logics.begin(),
			document.Logics.end(),
			[&](const auto& row)
			{
				return row.strLogicId == box.strLogicId;
			});

		// 판단 3-1. document.Logics의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (logic != document.Logics.end() &&
			(logic->strJudgementKind == "AREA_OVERLAP" || logic->strTriggerKind == "ENTER_AREA"))
		{
			const auto supported = [&](const vector<string>& ids)
			{
				return std::all_of(
					ids.begin(),
					ids.end(),
					[&](const auto& id)
					{
						const auto result = std::find_if(
							document.Logics.begin(),
							document.Logics.end(),
							[&](const auto& row)
							{
								return row.strLogicId == id;
							});

						return result != document.Logics.end() && result->strLogicType == "RESULT" &&
							   (result->strOutcomeKind == "FIXED_DAMAGE" ||
								result->strOutcomeKind == "MAX_HP_PERCENT_DAMAGE" ||
								result->strOutcomeKind == "MADNESS_GAUGE_ADD_PERCENT");
					});
			};

			if (!supported(box.OnSuccessLogicIds) || !supported(box.OnFailLogicIds) ||
				!supported(box.OnTimeoutLogicIds))
			{
				return fail("spawned contact Results must change contact HP or madness.");
			}

			continue;
		}

		if (logic == document.Logics.end() || logic->strLogicType != "TRIGGER" ||
			logic->strTriggerKind != "ALBION_AIRBORNE" ||
			(logic->Airborne.strAirbornePhase != "JUMP" && logic->Airborne.strAirbornePhase != "SLAM") ||
			!logic->SelectedFlight.strSelectedEffectGroupId.empty() || !box.OnSuccessLogicIds.empty() ||
			!box.OnFailLogicIds.empty() || !box.OnTimeoutLogicIds.empty())
		{
			return fail("spawned Logic supports only actor-local airborne JUMP and SLAM without outcomes.");
		}
	}

	// 대상에는 양수 수명과 적어도 하나의 애니메이션 행이 필요하다. 이미 owner의 소환 목록에서
	// 이 대상을 쓰는 각 배치가 전체 자식 수명을 덮는지도 확인하되 새 배치를 여기서 만들지는 않는다.
	if (!Pattern_Lifetime(*target) || std::none_of(
										  target->Stages.begin(),
										  target->Stages.end(),
										  [](const auto& stage)
										  {
											  return !stage.AnimationOccurrences.empty();
										  }))
	{
		return fail("target needs a nonempty Animation timeline.");
	}

	for (const auto& box : owner.SummonOccurrences)
	{
		for (const auto& spawn : box.PatternSpawns)
		{
			if (spawn.strPatternId == targetPatternId && box.iDurationMs < Pattern_Lifetime(*target))
			{
				return fail("the Summon lifetime must cover the complete child Pattern.");
			}
		}
	}

	outStatus.clear();

	return true;
}

// 빙고 특수 패턴 후보가 유한한 부모와 자식인지 검사한다. 활성 폭발 trigger가 전체에서 정확히 하나여야 한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_BingoParentDetails(KoukuSaydonActionWorkbench_Patterns.cpp)
bool_t CKoukuSaydonCompositionDocument::Validate_BingoSpecialPatternTarget(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, const string_view patternId, string& outStatus)
{
	// Workbench 후보 선택과 BossTool의 Flow 준비가 요청한 ID를 검사한다.
	// 여기서는 특수 부모/자식 제약과 폭발 수만 확인하며 전체 문서의 수치/참조 검증을 대신하지 않는다.
	const auto parent = std::find_if(
		document.Patterns.begin(),
		document.Patterns.end(),
		[&](const auto& row)
		{
			return row.strPatternId == patternId;
		});
	const auto reject = [&](const char* message)
	{
		outStatus = message;
		return false;
	};

	if (parent == document.Patterns.end() || !parent->strLoadError.empty() || parent->strGateId != "BINGO" ||
		parent->strTargetBossPlacementId != "boss.koukusaydon.bingo.saydon" || parent->PatternOccurrences.empty() ||
		!parent->strLoopStartPatternOccurrenceId.empty())
	{
		return reject("Bingo special requires a finite Parent on the Bingo boss.");
	}

	// 부모 포인터 뒤에 배치별 자식 포인터를 넣는다. 모두 document가 소유한 행을 호출 동안만 차용하며
	// 같은 자식이 여러 배치에 있으면 목록에서 중복 제거하지 않는다.
	vector<const KOUKU_SAYDON_COMPOSITION_PATTERN*> owners{&*parent};

	// 판단 1. owners에 넣을 값은 parent->PatternOccurrences의 각 항목에서 가져온다.
	for (const auto& box : parent->PatternOccurrences)
	{
		const auto child = std::find_if(
			document.Patterns.begin(),
			document.Patterns.end(),
			[&](const auto& row)
			{
				return row.strPatternId == box.strPatternId;
			});

		if (child == document.Patterns.end() || !child->strLoadError.empty() || child == parent || box.bRepeat ||
			!child->PatternOccurrences.empty() || child->strGateId != parent->strGateId ||
			child->strTargetBossPlacementId != parent->strTargetBossPlacementId ||
			child->strActorProfileId != parent->strActorProfileId)
		{
			return reject("Bingo special children must be finite Patterns on the same Gate and boss.");
		}

		owners.push_back(&*child);
	}

	// 부모와 각 자식 배치가 참조하는 활성 BINGO_DETONATION을 센다.
	// 종류만 같은 비활성 box는 제외하며 합계가 정확히 하나인 경우에만 성공한다.
	size_t detonations = 0u;

	for (const auto* owner : owners)
	{
		for (const auto& box : owner->LogicOccurrences)
		{
			if (box.bEnabled)
			{
				for (const auto& logic : document.Logics)
				{
					if (logic.strLogicId == box.strLogicId && logic.strLogicType == "TRIGGER" &&
						logic.strTriggerKind == "BINGO_DETONATION")
					{
						++detonations;
					}
				}
			}
		}
	}

	if (detonations != 1u)
	{
		return reject("Bingo special requires exactly one enabled BINGO_DETONATION across its Parent and children.");
	}

	outStatus.clear();

	return true;
}

// 편집 문서의 형태와 연결을 검사하는 공개 API다. 현재 references 인자는 검사 조건에 사용하지 않는다.
// 이 성공을 게시 데이터 생성이나 Server 전투 실행 성공으로 해석하지 않는다.
bool_t CKoukuSaydonCompositionDocument::Validate(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_ACTION_REFERENCE_SET& references,
	string& outStatus)
{
	if (!Validate_Shape(document, outStatus))
	{
		return false;
	}

	(void)references;
	outStatus = "Validated KoukuSaydon composition editing bounds.";

	return true;
}

string CKoukuSaydonCompositionDocument::Serialize(const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	return CKoukuCompositionParser::Write_Document(document);
}

// 명시적으로 선택한 경로가 있으면 그 경로를, 없으면 기본 Composition 경로를 다시 읽는다.
bool_t CKoukuSaydonCompositionDocument::Reload(string& outStatus)
{
	const std::filesystem::path path = m_Path.empty() ? Resolve_Path() : m_Path;

	return Reload_FromPath(path, outStatus);
}

// Workbench가 선택한 파일을 임시 문서로 읽고 검증한다. 성공하면 문서, 참조, 기준 bytes와 generation을 함께 교체한다.
// 실패하면 마지막 정상 문서와 경로는 보존하되 Fresh와 상태 메시지로 최근 로드 실패를 표시한다.
bool_t CKoukuSaydonCompositionDocument::Reload_FromPath(const std::filesystem::path& path, string& outStatus)
{
	string bytes, pointer;

	KOUKU_SAYDON_COMPOSITION_DOCUMENT stagedDocument;
	KOUKU_SAYDON_ACTION_REFERENCE_SET stagedReferences;

	string status;

	// 판단 1. Load_ImmutableActionReferences도 stagedReferences를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Is_ExpectedCompositionPath(path) ||
		!Read_Text(path, MAX_COMPOSITION_BYTES, bytes, status, "KoukuSaydon composition", &pointer) ||
		!Parse_Text(bytes, stagedDocument, status) || !Matches_CompositionPath(path, stagedDocument, status) ||
		!Validate(stagedDocument, stagedReferences, status))
	{
		m_bFresh = false;
		m_strStatus = m_bHasLastGood ? "Reload rejected; last-good KoukuSaydon composition preserved: " + status
									 : "KoukuSaydon composition is not admitted yet: " + status;
		outStatus = m_strStatus;

		return false;
	}

	// Action 참조는 프로필별로 읽고 실패한 참조는 비우며 상태 문자열에 원인을 남긴다. 아래 Fresh=true는
	// Composition을 새로 받아들였다는 뜻이며 네 Action 참조가 전부 준비됐다는 보장은 아니다.
	string referenceStatus;

	Load_ImmutableActionReferences(stagedReferences, referenceStatus);
	m_Path = path;
	m_bSplitSource = !pointer.empty();
	m_LastGood = std::move(stagedDocument);
	m_References = std::move(stagedReferences);
	m_strBaselineSourceBytes = std::move(bytes);
	m_bHasLastGood = true;
	m_bFresh = true;
	++m_iGeneration;
	m_strStatus =
		"Loaded KoukuSaydon composition revision " + std::to_string(m_LastGood.iRevision) + ". " + referenceStatus;
	outStatus = m_strStatus;

	return true;
}

// Workbench 초안을 마지막 정상 문서와 비교해 저장한다. 최신 디스크 변경이 있으면 stable ID와 필드별로 병합한다.
// 잠금, 임시 파일 재검증과 교체 직전 bytes 비교를 거쳐 최종 파일을 교체한다. 성공하면 이 객체의 정상 문서와 기준 bytes도 갱신한다.
// Server 게시와 Workbench 초안 교체는 호출자가 별도로 수행한다.
// 교체 뒤 재열기 실패는 false여도 디스크 교체가 이미 끝난 상태이므로 COMMIT_SUCCEEDED_REOPEN_FAILED로 구분한다.
bool_t CKoukuSaydonCompositionDocument::Save_Atomic(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& candidate, string& outStatus)
{
	// 판단 1. 현재 객체가 보유한 기준 문서와 같은 revision의 후보만 저장할 수 있다.
	// 이 사전 거절은 상태 메시지만 바꾸며 모든 실패에서 Fresh를 false로 만드는 것은 아니다.
	if (!m_bHasLastGood || m_Path.empty())
	{
		outStatus = "KoukuSaydon composition Save requires a last-good baseline.";
		m_strStatus = outStatus;
		return false;
	}

	if (candidate.iRevision != m_LastGood.iRevision || candidate.iRevision >= MAX_REVISION)
	{
		outStatus = "KoukuSaydon composition candidate revision is stale or exhausted.";
		m_strStatus = outStatus;
		return false;
	}

	string status;

	if (!Matches_CompositionPath(m_Path, candidate, status) || !Validate(candidate, m_References, status))
	{
		outStatus = "KoukuSaydon composition Save validation rejected the candidate: " + status;
		m_strStatus = outStatus;
		return false;
	}

	// 동일 파일의 협력 저장자를 잠금으로 배제한다. 잠금은 함수가 끝날 때 자동으로 해제된다.
	COMPOSITION_WRITER_LOCK writerLock;

	// 판단 2. Read_Text도 m_Path를 사용하므로 먼저 Acquire의 결과를 확인한다. 이 경우에는 false를 반환한다.
	const auto target = Source_Target(m_Path);

	if (m_bSplitSource != (target != m_Path) || !writerLock.Acquire(target, status))
	{
		outStatus = status;
		m_strStatus = outStatus;
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT staged = candidate;
	string currentBytes, pointer;

	if (!Read_Text(m_Path, MAX_COMPOSITION_BYTES, currentBytes, status, "Current KoukuSaydon composition", &pointer) ||
		m_bSplitSource != !pointer.empty())
	{
		outStatus = m_strStatus = "Could not read the current Composition before Save. Draft preserved. " + status;
		m_bFresh = false;
		return false;
	}

	// 판단 3. 저장자가 처음 읽었던 bytes와 현재 디스크를 비교한다. 바뀌었다면 revision 진행도 확인하고 세 문서를 병합한다.
	if (currentBytes != m_strBaselineSourceBytes)
	{
		KOUKU_SAYDON_COMPOSITION_DOCUMENT current;
		const auto reject = [&](const string& reason)
		{
			outStatus = m_strStatus =
				"Composition changed before Save: " + reason + " Current file and unsaved draft are preserved.";
			m_bFresh = false;
			return false;
		};

		// 판단 3-1. Validate도 m_References를 사용하므로 먼저 Validate의 결과를 확인한다. 이 경우에는 reject(status)를 반환한다.
		if (!Parse_Text(currentBytes, current, status) || !Matches_CompositionPath(m_Path, current, status) ||
			!Validate(current, m_References, status))
		{
			return reject(status);
		}

		if (current.iRevision <= m_LastGood.iRevision || current.iRevision >= MAX_REVISION)
		{
			return reject("external revision did not advance or is exhausted");
		}

		if (!Merge_CompositionDraft(m_LastGood, candidate, current, staged, status) ||
			!Matches_CompositionPath(m_Path, staged, status) || !Validate(staged, m_References, status))
		{
			return reject(status);
		}
	}

	// 외부 병합이 있었으면 병합된 현재 revision을, 없으면 후보 revision을 하나 올린다.
	// 이 시점에는 지역 staged만 바뀌고 메모리 정상 문서·목적 파일은 아직 그대로다.
	++staged.iRevision;

	// 새 revision의 문자열을 고유한 임시 파일에 쓴다. flush와 commit 및 close 결과를 모두 확인한다.
	const string serialized = Serialize(staged);
	string payload;

	try
	{
		payload = m_bSplitSource ? ReadableKouku::Stage(target.parent_path(), pointer, serialized) : serialized;
	}
	catch (const exception& error)
	{
		outStatus = m_strStatus = string("Kouku generation not activated: ") + error.what();
		return false;
	}

	std::filesystem::path temporary = target;
	temporary += L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetCurrentThreadId()) +
				 L"." + std::to_wstring(GetTickCount64());
	FILE* file = nullptr;

	if (0 != _wfopen_s(&file, temporary.c_str(), L"wb") || nullptr == file)
	{
		outStatus = "Could not open the temporary KoukuSaydon composition.";
		m_strStatus = outStatus;
		return false;
	}

	const bool_t wrote = payload.size() == fwrite(payload.data(), 1u, payload.size(), file);
	const bool_t flushed = 0 == fflush(file) && 0 == _commit(_fileno(file));
	const bool_t closed = 0 == fclose(file);

	if (!wrote || !flushed || !closed)
	{
		Remove_Temporary(temporary);
		outStatus = "Could not durably write the temporary KoukuSaydon composition.";
		m_strStatus = outStatus;
		return false;
	}

	// 임시 파일을 다시 읽어 bytes, 파싱과 재직렬화 결과를 모두 비교한다. 실패하면 목적 파일을 교체하지 않는다.
	string verificationBytes;
	KOUKU_SAYDON_COMPOSITION_DOCUMENT reparsed;

	if (!Read_Text(temporary, MAX_COMPOSITION_BYTES, verificationBytes, status, "Temporary KoukuSaydon composition") ||
		verificationBytes != payload || !Parse_Text(serialized, reparsed, status) ||
		!Matches_CompositionPath(m_Path, reparsed, status) || !Validate(reparsed, m_References, status) ||
		Serialize(reparsed) != serialized)
	{
		Remove_Temporary(temporary);
		outStatus = "KoukuSaydon composition temp verification failed: " + status;
		m_strStatus = outStatus;
		return false;
	}

	// 교체 직전에 목적 파일을 다시 읽어 저장 준비 도중의 외부 변경을 검사한다. 변경을 발견하면 임시 파일만 정리한다.
	string finalCurrentBytes, finalPointer;

	if (!Read_Text(
			m_Path,
			MAX_COMPOSITION_BYTES,
			finalCurrentBytes,
			status,
			"Current KoukuSaydon composition",
			&finalPointer) ||
		finalCurrentBytes != currentBytes || finalPointer != pointer || Source_Target(m_Path) != target)
	{
		Remove_Temporary(temporary);
		outStatus = "KoukuSaydon composition CAS changed during Save; destination preserved. " + status;
		m_strStatus = outStatus;
		m_bFresh = false;
		return false;
	}

	// 판단 4. 검증한 임시 파일로 목적 파일을 원자적으로 교체한다. 이 성공 뒤에는 디스크가 새 revision을 소유한다.
	if (!MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		Remove_Temporary(temporary);
		outStatus = "Could not atomically replace the KoukuSaydon composition.";
		m_strStatus = outStatus;
		return false;
	}

	// 교체한 파일을 재열어 메모리 기준본으로 확정한다. 여기서 실패하면 디스크를 되돌리지 않고 실패 종류를 구분해 보고한다.
	string reopenedBytes, reopenedPointer;
	KOUKU_SAYDON_COMPOSITION_DOCUMENT reopened;

	if (!Read_Text(
			m_Path,
			MAX_COMPOSITION_BYTES,
			reopenedBytes,
			status,
			"Committed KoukuSaydon composition",
			&reopenedPointer) ||
		(m_bSplitSource ? reopenedPointer != payload : reopenedBytes != serialized) ||
		!Parse_Text(reopenedBytes, reopened, status) || !Matches_CompositionPath(m_Path, reopened, status) ||
		!Validate(reopened, m_References, status) || Serialize(reopened) != serialized)
	{
		m_bFresh = false;
		outStatus = "KoukuSaydon composition COMMIT_SUCCEEDED_REOPEN_FAILED; source was not rewritten: " + status;
		m_strStatus = outStatus;
		return false;
	}

	// 디스크 교체와 재열기 검증이 모두 끝난 뒤 정상 문서·기준 bytes·generation을 갱신한다.
	// 이 저장 함수는 읽기 전용 Action 참조를 다시 로드하거나 Workbench의 draft를 직접 교체하지 않는다.
	m_LastGood = std::move(reopened);
	m_strBaselineSourceBytes = std::move(reopenedBytes);
	m_bFresh = true;
	++m_iGeneration;
	m_strStatus = "Saved and reopened KoukuSaydon composition revision " + std::to_string(m_LastGood.iRevision) + ".";
	outStatus = m_strStatus;

	return true;
}
NS_END

// 연출부가 검증된 절대 보스 경로에서 현재 패턴 시각의 위치와 방향을 샘플링한다. 실패하면 출력은 그대로 둔다.
// 키가 있으면 인접 키 선형 보간, 없으면 시작점과 끝점 사이의 보간을 사용한다.
// 직접 호출 · CKoukuSaydonPresentationPlayer::Sample_BundlePreview(KoukuSaydonPresentationPlayer.cpp)
bool Client::Sample_KoukuSaydonBossMotion(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const double patternTimeMs,
	array<double, 3u>& outPosition,
	double& outYawDegrees) noexcept
{
	// 판단 1. patternTimeMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!pattern.BossMotion || !std::isfinite(patternTimeMs))
	{
		return false;
	}

	const auto& motion = *pattern.BossMotion;

	if (motion.iEndMs <= motion.iStartMs)
	{
		return false;
	}

	// 판단 2. 키 경로는 키 수·끝점·정렬/위치를 검사한 뒤 양끝 밖 시각을 끝 위치에 고정한다.
	// 중간 시각만 인접 위치를 선형 보간하며 yaw는 구간에 관계없이 저장한 degree 값을 사용한다.
	if (!motion.Keys.empty())
	{
		if (!Valid_BossMotionKeys(motion))
		{
			return false;
		}

		const auto right = std::upper_bound(
			motion.Keys.begin(),
			motion.Keys.end(),
			patternTimeMs,
			[](double timeMs, const auto& key)
			{
				return timeMs < key.iTimeMs;
			});

		if (right == motion.Keys.begin())
		{
			outPosition = right->Position;
		}
		// 판단 2-1. motion.Keys의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 outPosition에 motion.Keys.back().Position 값을
		// 저장한다.
		else if (right == motion.Keys.end())
		{
			outPosition = motion.Keys.back().Position;
		}
		else
		{
			const auto& left = *std::prev(right);
			const double alpha = (patternTimeMs - left.iTimeMs) / double(right->iTimeMs - left.iTimeMs);

			for (size_t axis = 0u; axis < outPosition.size(); ++axis)
			{
				outPosition[axis] = left.Position[axis] + (right->Position[axis] - left.Position[axis]) * alpha;
			}
		}

		outYawDegrees = motion.fYawDegrees;
		return true;
	}

	// 키가 없으면 비율을 0..1로 제한해 시작/끝 위치를 보간한다. 이 분기는 위치나 yaw의
	// 유한성·범위를 다시 검사하지 않으므로 문서 검증을 통과한 motion을 입력으로 받는다.
	const double alpha =
		std::clamp((patternTimeMs - motion.iStartMs) / static_cast<double>(motion.iEndMs - motion.iStartMs), 0.0, 1.0);

	for (size_t axis = 0u; axis < outPosition.size(); ++axis)
	{
		outPosition[axis] =
			motion.StartPosition[axis] + (motion.EndPosition[axis] - motion.StartPosition[axis]) * alpha;
	}

	outYawDegrees = motion.fYawDegrees;

	return true;
}

NS_BEGIN(Client)
// 편집 미리보기가 경과 ms와 배율을 원본 클립 시각으로 바꾼다. 반복은 fmod, 단발은 끝 시각 제한을 사용한다.
// 입력이나 구간이 잘못되면 기존 outSourceMs를 바꾸지 않는다.
// 호출 위치 · CAnimation_Tool::Start_PendingKoukuSaydonCompositionPreview(Animation_Tool_KoukuPlayback.cpp)
bool_t CKoukuSaydonCompositionDocument::Try_SampleAnimationSourceMs(
	const uint32_t sourceStartMs,
	const uint32_t sourceEndMs,
	const double elapsedMs,
	const double playRate,
	const double nativeDurationMs,
	const bool_t loop,
	double& outSourceMs)
{
	// 판단 1. elapsedMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(elapsedMs) || !std::isfinite(playRate) || playRate <= 0.0 || !std::isfinite(nativeDurationMs) ||
		nativeDurationMs <= 0.0 ||
		(sourceEndMs && (sourceEndMs <= sourceStartMs || sourceEndMs > nativeDurationMs + 1.0)))
	{
		return false;
	}

	// 원본 끝 0은 native 끝을 뜻하고, 허용된 끝도 실제 native 길이에 제한한다.
	// 음수 경과 시간은 0으로 만든 뒤 playRate를 곱하며 모든 시간 입력/출력 단위는 ms다.
	const double start = (std::min)(double(sourceStartMs), nativeDurationMs);
	const double end = sourceEndMs ? (std::min)(double(sourceEndMs), nativeDurationMs) : nativeDurationMs;
	const double age = (std::max)(0.0, elapsedMs) * playRate;

	if (!std::isfinite(age) || end < start || (loop && end <= start))
	{
		return false;
	}

	// 반복은 양수 길이에 대한 나머지이므로 정확히 한 주기 끝이면 시작으로 돌아간다.
	// 단발은 끝에 멈추며 길이 0도 허용한다. 검사가 끝난 뒤에만 출력 ms를 쓴다.
	outSourceMs = loop ? start + std::fmod(age, end - start) : (std::min)(end, start + age);

	return true;
}

// 타임라인 핸들의 앞 또는 뒤 이동을 임시 occurrence에 계산한다. 유효한 창이 남을 때만 원본 occurrence를 교체한다.
// 반복 창을 자르는 처리와 단발 원본 구간을 자르는 처리를 구분한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Resolve_CompositionBoxChange(KoukuSaydonActionWorkbench_Timeline.cpp)
bool_t CKoukuSaydonCompositionDocument::Trim_AnimationWindow(
	KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence,
	const int64_t deltaMs,
	const bool_t front,
	const uint32_t stageDurationMs,
	const uint32_t nativeDurationMs)
{
	// 판단 1. occurrence.fPlayRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!occurrence.iPlayMs || !std::isfinite(occurrence.fPlayRate) || occurrence.fPlayRate <= 0.f ||
		uint64_t(occurrence.iStartOffsetMs) + occurrence.iPlayMs > stageDurationMs)
	{
		return false;
	}

	const double rate = occurrence.fPlayRate;

	// Workbench가 드래그 원점으로 만든 occurrence를 임시 복사한다. 이후 조기 반환은
	// 원본을 보존하고 실제 재생·모델 상태는 이 편집 계산에서 바꾸지 않는다.
	auto staged = occurrence;
	const bool loop = occurrence.strEndPolicy == "LOOP_TO_WINDOW";
	const double previousEnd = occurrence.iSourceEndMs ? occurrence.iSourceEndMs
													   : (loop ? double(nativeDurationMs)
															   : occurrence.iSourceStartMs + occurrence.iPlayMs * rate);

	// 판단 2. 반복의 앞 손잡이는 stage 안 시작/길이만 바꾸고 원본 클립 구간을 자르지 않는다.
	if (front && loop)
	{
		const auto trim = std::clamp(deltaMs, -int64_t(occurrence.iStartOffsetMs), int64_t(occurrence.iPlayMs) - 1);
		staged.iStartOffsetMs = uint32_t(int64_t(occurrence.iStartOffsetMs) + trim);
		staged.iPlayMs = uint32_t(int64_t(occurrence.iPlayMs) - trim);
	}
	else if (front)
	{
		// 단발 앞 손잡이는 stage 시작과 원본 시작을 함께 이동한다. playRate로 원본 ms를 환산하고
		// 이전 끝에서 1ms를 뺀 값을 원본 상한으로 사용해 정수 이동량을 계산한다.
		const auto minDelta =
			(std::max)(-int64_t(occurrence.iStartOffsetMs), -int64_t(std::floor(occurrence.iSourceStartMs / rate)));
		const double sourceLimit = previousEnd > 0.0 ? previousEnd - 1.0 : 600000.0;
		const auto maxDelta = (std::min)(int64_t(occurrence.iPlayMs) - 1,
										 int64_t(std::floor((sourceLimit - occurrence.iSourceStartMs) / rate)));

		if (maxDelta < minDelta)
		{
			return false;
		}

		const auto trim = std::clamp(deltaMs, minDelta, maxDelta);
		staged.iStartOffsetMs = uint32_t(int64_t(occurrence.iStartOffsetMs) + trim);
		staged.iSourceStartMs = uint32_t(int64_t(occurrence.iSourceStartMs) + std::llround(trim * rate));
		staged.iPlayMs = uint32_t(int64_t(occurrence.iPlayMs) - trim);

		if (!loop && previousEnd <= 600000.0)
		{
			staged.iSourceEndMs = uint32_t(
				std::llround(nativeDurationMs ? (std::min)(previousEnd, double(nativeDurationMs)) : previousEnd));
		}
	}
	else
	{
		// 뒤 손잡이는 stage 남은 길이에 맞춰 재생 길이를 제한한다. 단발일 때만 원본 끝을
		// playRate로 다시 계산하고, native 길이가 주어졌으면 그 끝을 넘지 않게 한다.
		staged.iPlayMs = uint32_t(
			std::clamp(
				int64_t(occurrence.iPlayMs) + deltaMs,
				int64_t(1),
				int64_t(stageDurationMs) - occurrence.iStartOffsetMs));

		if (!loop)
		{
			double end = occurrence.iSourceStartMs + staged.iPlayMs * rate;

			if (nativeDurationMs)
			{
				end = (std::min)(end, double(nativeDurationMs));
			}

			if (end > 600000.0)
			{
				return false;
			}

			staged.iSourceEndMs = uint32_t(std::llround(end));
		}
	}

	// blend-in을 새 길이에 제한하고 빈 원본 구간을 처리한다. HOLD_LAST_POSE만 끝 0으로
	// 돌릴 수 있고 다른 종료 정책은 거절한다. 마지막 이동 대입 전까지 원본은 유지된다.
	staged.iBlendInMs = (std::min)(staged.iBlendInMs, staged.iPlayMs);

	if (staged.iSourceEndMs && staged.iSourceEndMs <= staged.iSourceStartMs)
	{
		if (staged.strEndPolicy == "HOLD_LAST_POSE")
		{
			staged.iSourceEndMs = 0u;
		}
		else
		{
			return false;
		}
	}

	occurrence = std::move(staged);

	return true;
}
NS_END

// 자식 패턴 경계에서 남길 원본 구간과 목적 시각은 모두 ms다.
struct EXPANSION_STAGE_RANGE final
{
	uint32_t origin, begin, end, destination;
};
// 확장된 각 단계에 시작 시각을 붙인다. 원본 단계와 같은 내용을 재사용하면서도 재생 순서에서 어느 시각에 배치할지 알 수 있다.
struct TIMED_EXPANSION_STAGE final
{
	uint32_t start;
	KOUKU_SAYDON_COMPOSITION_STAGE stage;
};
// 한 실행 사본 안에서만 쓰는 stage 순번과 30 Hz 끝 tick이다. 원문의 쓰기 권한은 갖지 않는다.
struct EXPANDED_STAGE_WRITER final
{
	bool Append_Stage(KOUKU_SAYDON_COMPOSITION_STAGE stage);
	bool Append_Gap(uint32_t duration);
	void Append_IdleAnimation(
		KOUKU_SAYDON_COMPOSITION_STAGE& stage, uint64_t stageStart, uint64_t begin, uint64_t end, uint32_t& part) const;
	const KOUKU_SAYDON_COMPOSITION_PATTERN& selected;
	KOUKU_SAYDON_COMPOSITION_PATTERN& result;
	const string& idleClip;
	const vector<KOUKU_SAYDON_COMPOSITION_CROSS_DIRECTION_WINDOW>& previewCloneWindows;
	bool localPreview;
	string& status;
	uint32_t stageOrdinal = 0u;
	uint64_t emittedDuration = 0u;
	uint64_t emittedEndTick = 0u;
};

// 남길 원본 [begin,end)만 목적 ms로 옮긴다. 애니메이션 시작을 자르거나 64단계를 넘기면 오류를 돌려준다.
static bool Append_StageSegment(
	vector<TIMED_EXPANSION_STAGE>& stages,
	const KOUKU_SAYDON_COMPOSITION_STAGE& original,
	EXPANSION_STAGE_RANGE range,
	const string& animationScope,
	size_t& animationIndex,
	string_view parentId,
	string& status)
{
	const auto [origin, begin, end, destination] = range;

	if (begin >= end)
	{
		return true;
	}

	if (stages.size() >= MAX_PRODUCT_STAGES_PER_PATTERN)
	{
		status = "Parent expansion " + string(parentId) + ": Expanded timeline exceeds 64 Stages.";
		return false;
	}

	TIMED_EXPANSION_STAGE item{destination, original};
	item.stage.iDurationMs = end - begin;
	item.stage.bRetargetOnEnter = original.bRetargetOnEnter && begin == origin;

	if (!item.stage.bRetargetOnEnter)
	{
		item.stage.RetargetTarget.reset();
	}

	item.stage.AnimationOccurrences.clear();

	// 판단 1. item.stage.AnimationOccurrences에 넣을 값은 original.AnimationOccurrences의 각 항목에서 가져온다.
	for (const auto& originalAnimation : original.AnimationOccurrences)
	{
		const auto index = ++animationIndex;
		const auto start = uint64_t(origin) + originalAnimation.iStartOffsetMs;
		const auto finish = start + originalAnimation.iPlayMs;

		if (start >= end || finish <= begin)
		{
			continue;
		}

		if (start < begin)
		{
			status = "Parent expansion " + string(parentId) + ": Animation starts before its retained Stage segment.";
			return false;
		}

		auto animation = originalAnimation;
		animation.iStartOffsetMs = static_cast<uint32_t>(start - begin);
		animation.iPlayMs = static_cast<uint32_t>((std::min)(finish, uint64_t(end)) - start);
		animation.iBlendInMs = (std::min)(animation.iBlendInMs, animation.iPlayMs);
		animation.iPoseStartMs = UINT32_MAX;

		if (!animationScope.empty())
		{
			animation.strOccurrenceId = animationScope + ".animation." + std::to_string(index);
		}

		item.stage.AnimationOccurrences.push_back(std::move(animation));
	}

	stages.push_back(std::move(item));

	return true;
}

// 한 stage의 idle을 실제 pose가 비는 [begin,end)에만 붙인다. part는 이 stage에서 생성된 idle 순번이다.
void EXPANDED_STAGE_WRITER::Append_IdleAnimation(
	KOUKU_SAYDON_COMPOSITION_STAGE& stage, uint64_t stageStart, uint64_t begin, uint64_t end, uint32_t& part) const
{
	if (begin >= end)
	{
		return;
	}

	KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE idle;
	idle.strOccurrenceId = selected.strPatternId + ".idle." + std::to_string(stageOrdinal);

	if (part++)
	{
		idle.strOccurrenceId += ".part." + std::to_string(part);
	}

	idle.strProfileId = selected.strActorProfileId;
	idle.strSourceStageId = "RAW";
	idle.strSourceSlotId = idleClip;
	idle.strRuntimeClip = idleClip;
	idle.iStartOffsetMs = static_cast<uint32_t>(begin - stageStart);

	// 판단 1. clone 뒤 첫 idle도 실제 시작부터만 pose를 소유한다. 기존 transient clock을 사용해 15ms tail도 보존한다.
	if (localPreview)
	{
		idle.iPoseStartMs = static_cast<uint32_t>(begin);
	}

	idle.iPlayMs = static_cast<uint32_t>(end - begin);
	idle.strEndPolicy = "LOOP_TO_WINDOW";
	stage.AnimationOccurrences.push_back(std::move(idle));
}

// 서로 다른 단계 끝이 같은 30 Hz tick으로 합쳐지지 않는지 확인한다. ms만 양수인 너무 짧은 단계도 여기서 거절한다.
// 누적 끝 시각을 ceil(ms*30/1000)으로 바꾸어 이전 끝 tick보다 뒤에 있는지 검사한다.
// 허용한 stage에는 새 순번을 부여하고 애니메이션이 없으면 전 구간 idle을 넣는다.
bool EXPANDED_STAGE_WRITER::Append_Stage(KOUKU_SAYDON_COMPOSITION_STAGE stage)
{
	if (stageOrdinal >= MAX_PRODUCT_STAGES_PER_PATTERN)
	{
		status = "Parent expansion " + selected.strPatternId + ": Expanded timeline exceeds 64 Stages.";
		return false;
	}

	const auto endTick = ((emittedDuration + stage.iDurationMs) * FIXED_TICK_HZ + 999u) / 1000u;

	if (endTick <= emittedEndTick)
	{
		status = "Parent expansion " + selected.strPatternId +
				 ": Parent Stage boundaries must occupy distinct 30 Hz Server ticks; extend the short gap.";
		return false;
	}

	emittedDuration += stage.iDurationMs;
	emittedEndTick = endTick;
	++stageOrdinal;
	stage.strStageId = "STAGE_" + std::to_string(stageOrdinal);
	stage.strActionId = selected.strPatternId + "_ACTION_" + std::to_string(stageOrdinal);

	if (stage.AnimationOccurrences.empty())
	{
		const auto stageStart = emittedDuration - stage.iDurationMs;
		auto idleStart = stageStart;
		uint32_t part = 0u;

		for (const auto& window : previewCloneWindows)
		{
			const auto windowEnd = uint64_t(window.iStartMs) + window.iDurationMs;

			if (windowEnd <= idleStart || window.iStartMs >= emittedDuration)
			{
				continue;
			}

			Append_IdleAnimation(
				stage,
				stageStart,
				idleStart,
				(std::min)(uint64_t(window.iStartMs), emittedDuration),
				part);
			idleStart = (std::max)(idleStart, (std::min)(windowEnd, emittedDuration));
		}

		Append_IdleAnimation(stage, stageStart, idleStart, emittedDuration, part);
	}

	// 판단 1. 이전 클립이 배치 경계에 남아 있어야 블렌드가 의미를 가진다.
	// idle 구간을 건너는 암묵적인 블렌드는 만들지 않는다.
	for (auto& animation : stage.AnimationOccurrences)
	{
		if (!animation.iBlendInMs)
		{
			continue;
		}

		// 판단 1-1. result.Stages에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
		if (animation.iStartOffsetMs || result.Stages.empty())
		{
			animation.iBlendInMs = 0u;
			continue;
		}

		const auto& previous = result.Stages.back();
		const bool adjacent = std::any_of(
			previous.AnimationOccurrences.begin(),
			previous.AnimationOccurrences.end(),
			[&](const auto& row)
			{
				return uint64_t(row.iStartOffsetMs) + row.iPlayMs == previous.iDurationMs;
			});

		if (!adjacent)
		{
			animation.iBlendInMs = 0u;
		}
	}

	result.Stages.push_back(std::move(stage));

	return true;
}

// 시각이 비는 구간은 ACTIVE idle stage로 채운다. 0ms gap은 추가하지 않는다.
bool EXPANDED_STAGE_WRITER::Append_Gap(uint32_t duration)
{
	if (!duration)
	{
		return true;
	}

	KOUKU_SAYDON_COMPOSITION_STAGE idle;
	idle.strStageKind = "ACTIVE";
	idle.iDurationMs = duration;

	return Append_Stage(std::move(idle));
}

NS_BEGIN(Client)
// Workbench 재생 준비가 선택 패턴의 자식 배치를 실행용 문서로 만든다. 저작 source는 변경하지 않는다.
// 순차 실행, 반복 예약과 자식 없는 패턴은 각각의 조기 반환 경로를 사용한다.
// 일반 자식 펼치기 분기에서는 임시 문서의 ID를 다시 연결하고 소유권과 30 Hz 단계 경계를 검사한 뒤 출력을 교체한다.
// MainApp의 서버 시퀀스 준비/재생도 같은 확장을 사용한다. 명시적인 false는 기존 outDocument를 보존하며
// 복사·컨테이너 할당 예외를 이 함수가 bool 실패로 변환하지는 않는다.
// 호출 위치 · KoukuWorkbenchHelpers::Has_ServerMarioEntry(KoukuSaydonActionWorkbench_Helpers.cpp)
bool_t CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& source,
	const string_view patternId,
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& outDocument,
	string& outStatus,
	const bool_t localPreview)
{
	const auto selected = std::find_if(
		source.Patterns.begin(),
		source.Patterns.end(),
		[&](const auto& row)
		{
			return row.strPatternId == patternId;
		});
	const auto fail = [&](const string& reason)
	{
		outStatus = "Parent expansion " + string(patternId) + ": " + reason;
		return false;
	};

	// 판단 1. source.Patterns의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (selected == source.Patterns.end())
	{
		return fail("Pattern is missing.");
	}

	if (!selected->strLoadError.empty())
	{
		return fail(selected->strLoadError);
	}

	// 판단 2. Validate_PatternChildren도 source를 사용하므로 먼저 Validate_Shape의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_Shape(source, outStatus))
	{
		return false;
	}

	if (!Validate_PatternChildren(source, *selected, outStatus))
	{
		return false;
	}

	// 판단 3. 로컬 미리보기는 한 배우의 기존 lane 소비자를 재사용하므로 일반 Parent의 소유권 제한도 검사한다.
	// 검사용 사본만 바꿔 다중 BossMotion 덮어쓰기를 막고 원본의 순차 예약 계약은 보존한다.
	if (localPreview && selected->bPlayChildrenSequentially && selected->strLoopStartPatternOccurrenceId.empty())
	{
		auto previewParent = *selected;
		previewParent.bPlayChildrenSequentially = false;

		if (!Validate_PatternChildren(source, previewParent, outStatus))
		{
			return false;
		}
	}

	// Server 호출은 자식 예약 정보를 보존하고, 로컬 호출만 아래의 기존 stage·lane 확장을 사용한다.
	const auto lifetime = Pattern_Lifetime(*selected);

	if (!localPreview && selected->bPlayChildrenSequentially && selected->strLoopStartPatternOccurrenceId.empty())
	{
		outDocument = source;
		Clear_TimelineSelectionGroups(outDocument);
		outStatus.clear();
		return true;
	}

	if (!selected->strLoopStartPatternOccurrenceId.empty())
	{
		if (localPreview)
		{
			return fail("Looping Parent needs Play Pattern; local preview requires a finite authored timeline.");
		}

		// Server가 기존 test 멤버 경로로 자식 패턴을 예약한다.
		// 저작한 참조와 자식별 root motion 소유권을 그대로 남긴다.
		auto staged = source;

		Clear_TimelineSelectionGroups(staged);
		auto& owner = staged.Patterns[static_cast<size_t>(selected - source.Patterns.begin())];

		// 반복 부모에는 34ms의 단일 idle stage를 둔다. 기존 자식 참조와 보드 Logic은 유지하며
		// 일반 자식 펼치기와 마지막 blend window 계산을 거치지 않고 이 문서를 반환한다.
		KOUKU_SAYDON_COMPOSITION_STAGE stage;
		stage.strStageId = "STAGE_1";
		stage.strActionId = owner.strPatternId + ".parent-owner";
		stage.strStageKind = "ACTIVE";
		stage.iDurationMs = 34u;
		KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE animation;
		animation.strOccurrenceId = owner.strPatternId + ".idle.1";
		animation.strProfileId = owner.strActorProfileId;
		animation.strSourceStageId = "RAW";
		animation.strSourceSlotId = animation.strRuntimeClip = "rpct00_idle_battle_1";
		animation.iPlayMs = 34u;
		animation.fPlayRate = 1.f;
		animation.strEndPolicy = "LOOP_TO_WINDOW";
		stage.AnimationOccurrences.push_back(std::move(animation));
		owner.Stages = {std::move(stage)};
		owner.iNextStageOrdinal = (std::max)(2u, owner.iNextStageOrdinal);
		owner.iNextAnimationOrdinal = (std::max)(2u, owner.iNextAnimationOrdinal);
		outDocument = std::move(staged);
		outStatus.clear();
		return true;
	}

	if (lifetime > MAX_TIME_MS)
	{
		return fail("Timeline exceeds 600 seconds.");
	}

	// 판단 4. 자식이 없으면 복사본의 선택 패턴에 파생 blend window만 계산한다. 계산 실패는 복사본을 버린다.
	if (selected->PatternOccurrences.empty())
	{
		auto staged = source;

		Clear_TimelineSelectionGroups(staged);
		auto& pattern = staged.Patterns[static_cast<size_t>(selected - source.Patterns.begin())];

		// 각 행의 끝이 더 늦어도 저작한 단계와 애니메이션 시계를 늘리지 않는다.
		if (!Try_ResolveAnimationBlendWindows(staged, pattern, pattern.AnimationBlendWindows, outStatus))
		{
			return false;
		}

		outDocument = std::move(staged);
		outStatus.clear();
		return true;
	}

	if (!lifetime)
	{
		return fail("Timeline needs a positive duration.");
	}

	// 이후 생성하는 stage·Logic 정의·배치는 모두 지역 복사본에 모은다. 원본 참조는 복사본의
	// 선택 패턴과 구분하며, 최종 검증 이전에는 outDocument를 교체하지 않는다.
	KOUKU_SAYDON_COMPOSITION_DOCUMENT staged = source;

	Clear_TimelineSelectionGroups(staged);
	auto& result = staged.Patterns[static_cast<size_t>(selected - source.Patterns.begin())];

	// Logic 정의에서 참조하는 고정/선택 이펙트 그룹 이름을 모은다. 이 수집 자체는 box의 enabled를 검사하지 않는다.
	const auto showtimeGroups = [&](const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
	{
		unordered_set<string> groups;

		for (const auto& box : pattern.LogicOccurrences)
		{
			for (const auto& definition : source.Logics)
			{
				if (definition.strLogicId == box.strLogicId &&
					definition.strJudgementKind == "SHOWTIME_PLAYER_TARGETS" &&
					!definition.Tracking.strFixedSelectionGroupId.empty())
				{
					groups.insert(definition.Tracking.strFixedSelectionGroupId);
				}
			}
		}

		for (const auto& box : pattern.LogicOccurrences)
		{
			for (const auto& definition : source.Logics)
			{
				if (definition.strLogicId == box.strLogicId &&
					!definition.SelectedFlight.strSelectedEffectGroupId.empty())
				{
					groups.insert(definition.SelectedFlight.strSelectedEffectGroupId);
				}
			}
		}

		return groups;
	};

	// 부모 표현 행의 연결되지 않은 선택 그룹을 비우고 자식 목록과 stage를 다시 구성할 준비를 한다.
	// 부모의 다른 lane은 복사본에 남기고 자식 lane을 뒤에서 덧붙인다.
	const auto parentShowtimeGroups = showtimeGroups(result);

	for (auto& row : result.PresentationOccurrences)
	{
		if (!parentShowtimeGroups.contains(row.strSelectionGroupId))
		{
			row.strSelectionGroupId.clear();
		}
	}

	result.PatternOccurrences.clear();
	result.bPlayChildrenSequentially = false;
	result.PreviewChildResets.clear();
	result.iNextPatternOccurrenceOrdinal = 1u;
	result.iDurationMs = static_cast<uint32_t>(lifetime);
	result.Stages.clear();

	vector<TIMED_EXPANSION_STAGE> stages;
	vector<KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE> slots = selected->PatternOccurrences;
	std::sort(
		slots.begin(),
		slots.end(),
		[](const auto& a, const auto& b)
		{
			return a.iStartMs < b.iStartMs;
		});

	// 자식은 배치 구간 전체에서 보스 포즈를 소유한다. 부모의 다른 lane은 유지한다.
	// 부모 단계 중 애니메이션이 없는 부분만 자식 단계로 대체한다.
	uint32_t origin = 0u;

	for (const auto& stage : selected->Stages)
	{
		if (!stage.iDurationMs || uint64_t(origin) + stage.iDurationMs > lifetime)
		{
			return fail("Own Stage duration is outside the timeline.");
		}

		const auto end = origin + stage.iDurationMs;
		auto cursor = origin;

		for (const auto& slot : slots)
		{
			const auto slotEnd = slot.iStartMs + slot.iDurationMs;

			if (slotEnd <= cursor || slot.iStartMs >= end)
			{
				continue;
			}

			size_t index = 0u;

			if (!Append_StageSegment(
					stages,
					stage,
					{origin, cursor, (std::min)(end, slot.iStartMs), cursor},
					{},
					index,
					patternId,
					outStatus))
			{
				return false;
			}

			cursor = (std::min)(end, slotEnd);
		}

		size_t index = 0u;

		if (!Append_StageSegment(stages, stage, {origin, cursor, end, cursor}, {}, index, patternId, outStatus))
		{
			return false;
		}

		origin = end;
	}

	// 검증된 자식 ID로 원본을 찾는다. 일반 확장은 자식의 spawn reset·완료 시 전투 진입을 허용하지 않는다.
	for (const auto& slot : slots)
	{
		const auto childIt = std::find_if(
			source.Patterns.begin(),
			source.Patterns.end(),
			[&](const auto& row)
			{
				return row.strPatternId == slot.strPatternId;
			});
		const auto& child = *childIt;

		// 판단 5. Server의 전투 진입/종료 명령은 로컬 표현 투영에서 실행하지 않고 원본 자식에 보존한다.
		if (!localPreview && (child.bResetBossToSpawn || child.ResetBossYawDegrees || child.bEnterCombatOnFinish))
		{
			return fail("Child spawn reset or combat-entry completion is unsupported: " + child.strPatternId);
		}

		if (child.BossMotion)
		{
			// 검증은 반복하지 않는 완전한 actor 소유자 하나만 허용한다.
			// 절대 경로의 위치는 유지하고 키 시각만 부모 패턴의 시계로 옮긴다.
			auto motion = *child.BossMotion;
			motion.iStartMs += slot.iStartMs;
			motion.iEndMs += slot.iStartMs;

			for (auto& key : motion.Keys)
			{
				key.iTimeMs += slot.iStartMs;
			}

			result.BossMotion = motion;
		}

		// 판단 6. 수직 root 배율은 부모와 같아야 한다. 수평 배율은 같거나, 자식이 0이고 모든 stage를
		// 이동 가능한 tracking Logic이 덮을 때만 허용한다.
		if (child.fAnimationRootVerticalScale != selected->fAnimationRootVerticalScale)
		{
			return fail("Child animation root vertical scale differs from Parent: " + child.strPatternId);
		}

		if (child.fAnimationRootHorizontalScale != selected->fAnimationRootHorizontalScale &&
			!(child.fAnimationRootHorizontalScale == 0.0 && Tracking_OwnsAllStages(source, child)))
		{
			return fail("Child animation root horizontal scale differs from Parent: " + child.strPatternId);
		}

		const auto childDuration = static_cast<uint32_t>(Pattern_Lifetime(child));
		const auto slotEnd = slot.iStartMs + slot.iDurationMs;
		uint32_t cycleStart = slot.iStartMs;
		uint32_t repeatIndex = 0u;

		// 판단 7. 자식 반복마다 부모 배치 안에 남은 길이와 자식 수명 중 작은 값을 사용한다.
		// 반복 순번을 ID 범위에 넣고 64회 및 범위 문자열 길이 상한을 검사한다.
		while (cycleStart < slotEnd)
		{
			if (repeatIndex >= MAX_PRODUCT_STAGES_PER_PATTERN)
			{
				return fail("Expanded timeline exceeds 64 child repetitions.");
			}

			const auto available = (std::min)(childDuration, slotEnd - cycleStart);
			const string scope = slot.strOccurrenceId + ".r" + std::to_string(repeatIndex);

			if (scope.size() > 96u)
			{
				return fail("Child occurrence namespace exceeds the stable-ID limit.");
			}

			// 판단 7-1. 자식의 최초 위치 보정을 부모 첫 프레임으로 옮기지 않고 원래 경계에 남긴다.
			// 기존 root-motion sampler가 이 이벤트를 절대 시각으로 소비하므로 seek/역seek도 같은 포즈를 얻는다.
			if (localPreview && (child.bResetBossToSpawn || child.ResetBossYawDegrees))
			{
				KOUKU_SAYDON_PREVIEW_CHILD_RESET reset;
				reset.strEventId = scope + ".spawn-reset";
				reset.iStartMs = cycleStart;
				reset.bResetPosition = child.bResetBossToSpawn;
				reset.YawDegrees = child.ResetBossYawDegrees;
				result.PreviewChildResets.push_back(std::move(reset));
			}

			unordered_map<string, string> ids;

			// 자식의 각 반복마다 독립적인 ID 범위를 만든다. 원래 ID의 내부 연결은 아래 remap으로 같은 범위 안에서 유지한다.
			const auto mapRows = [&](const auto& rows, const string& kind)
			{
				for (size_t i = 0u; i < rows.size(); ++i)
				{
					ids.emplace(rows[i].strOccurrenceId, scope + "." + kind + "." + std::to_string(i + 1u));
				}
			};

			mapRows(child.LogicOccurrences, "logic");
			mapRows(child.SummonOccurrences, "summon");
			mapRows(child.WorldOccurrences, "world");
			mapRows(child.SceneProfileOccurrences, "sceneprofile");
			mapRows(child.PresentationOccurrences, "presentation");

			const auto childShowtimeGroups = showtimeGroups(child);

			// 활성 Logic이 사용하는 무작위/고정/선택 그룹·추적·폭탄 표현을 템플릿 집합으로 모은다.
			// 이 템플릿은 아래 일반 lane 자르기로 수명을 줄이지 않고 잘릴 경우 거절한다.
			unordered_set<string> childShowtimeTemplateIds;

			for (const auto& box : child.LogicOccurrences)
			{
				if (!box.bEnabled)
				{
					continue;
				}

				const auto definition = std::find_if(
					source.Logics.begin(),
					source.Logics.end(),
					[&](const auto& row)
					{
						return row.strLogicId == box.strLogicId;
					});

				// 판단 7-2. source.Logics의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
				if (definition == source.Logics.end())
				{
					continue;
				}

				if (!definition->SelectedFlight.strSelectedEffectGroupId.empty())
				{
					for (const auto& row : child.PresentationOccurrences)
					{
						if (row.strSelectionGroupId == definition->SelectedFlight.strSelectedEffectGroupId)
						{
							childShowtimeTemplateIds.insert(row.strOccurrenceId);
						}
					}
				}

				if (!definition->Bomb.strBombPresentationOccurrenceId.empty())
				{
					childShowtimeTemplateIds.insert(definition->Bomb.strBombPresentationOccurrenceId);
					childShowtimeTemplateIds.insert(definition->Bomb.strBombExplosionPresentationOccurrenceId);
					childShowtimeTemplateIds.insert(definition->Bomb.strBombSectorPresentationOccurrenceId);
				}

				if (definition->strJudgementKind != "SHOWTIME_PLAYER_TARGETS")
				{
					continue;
				}

				for (const auto& volley : definition->RandomVolley.RandomVolleyOccurrenceSets)
				{
					childShowtimeTemplateIds.insert(volley.begin(), volley.end());
				}

				if (!definition->Tracking.strTrackingPresentationOccurrenceId.empty())
				{
					childShowtimeTemplateIds.insert(definition->Tracking.strTrackingPresentationOccurrenceId);
				}

				for (const auto& row : child.PresentationOccurrences)
				{
					if (!definition->Tracking.strFixedSelectionGroupId.empty() &&
						row.strSelectionGroupId == definition->Tracking.strFixedSelectionGroupId)
					{
						childShowtimeTemplateIds.insert(row.strOccurrenceId);
					}
				}
			}

			for (const auto& row : child.PresentationOccurrences)
			{
				if (childShowtimeTemplateIds.contains(row.strOccurrenceId) &&
					uint64_t(row.iStartMs) + row.iDurationMs > available)
				{
					return fail(
						"Parent slot would truncate a SHOWTIME Effect template; extend its child window: " +
						row.strOccurrenceId);
				}
			}

			// 판단 7-3. 이펙트 그룹과 region도 반복별 ID로 연결한다. 같은 원래 이름의 emplace는 최초 대응을 유지한다.
			for (size_t i = 0u; i < child.PresentationOccurrences.size(); ++i)
			{
				if (const auto& group = child.PresentationOccurrences[i].strSelectionGroupId;
					childShowtimeGroups.contains(group))
				{
					ids.emplace(group, scope + ".effectgroup." + std::to_string(i + 1u));
				}
			}

			for (size_t i = 0u; i < child.PresentationOccurrences.size(); ++i)
			{
				if (!child.PresentationOccurrences[i].Card.strRegionId.empty())
				{
					ids.emplace(
						child.PresentationOccurrences[i].Card.strRegionId,
						scope + ".region." + std::to_string(i + 1u));
				}
			}

			// 일반 remap은 대응표에 없는 ID를 유지한다. 원본 카탈로그 참조처럼 재명명 대상이 아닐 수 있다.
			const auto remap = [&](string& id)
			{
				const auto found = ids.find(id);

				if (found != ids.end())
				{
					id = found->second;
				}
			};

			// 필수 내부 참조는 빈 값만 그대로 허용한다. 비어 있지 않은 이름이 대응표에 없으면
			// 자식 범위 밖 연결로 거절하며 이후 참조를 임의로 지우지 않는다.
			const auto remapRequired = [&](string& id) -> bool
			{
				// 판단 7-4. id에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
				if (id.empty())
				{
					return true;
				}

				const auto found = ids.find(id);

				if (found == ids.end())
				{
					return fail("Child refers outside its own occurrences: " + id);
				}

				id = found->second;
				return true;
			};

			// 자식 Logic 배치의 정의와 성공/실패/timeout 결과 정의를 모아 반복별 복제 ID를 예약한다.
			// 원본 정의가 없는 참조는 복제를 시작하기 전에 거절한다.
			unordered_set<string> usedLogic;

			for (const auto& row : child.LogicOccurrences)
			{
				usedLogic.insert(row.strLogicId);

				for (const auto* list : {&row.OnSuccessLogicIds, &row.OnFailLogicIds, &row.OnTimeoutLogicIds})
				{
					usedLogic.insert(list->begin(), list->end());
				}
			}

			for (size_t i = 0; i < source.Logics.size(); ++i)
			{
				if (usedLogic.contains(source.Logics[i].strLogicId))
				{
					ids.emplace(source.Logics[i].strLogicId, scope + ".definition." + std::to_string(i + 1u));
				}
			}

			for (const auto& id : usedLogic)
			{
				if (!ids.contains(id))
				{
					return fail("Child Logic definition is missing: " + id);
				}
			}

			// 판단 7-5. 필요한 정의만 복제하되 전체 패턴 전환·지속 HUD 변경은 거절한다. 내부 배치/그룹 참조를
			// 새 ID로 다시 연결하고 contact group도 같은 반복 안에서 최초 대응을 공유한다.
			for (const auto& sourceLogic : source.Logics)
			{
				if (!usedLogic.contains(sourceLogic.strLogicId))
				{
					continue;
				}

				// 로컬 재생은 성공/후속 명령을 실행하지 않고 저작 window 전체를 보여 준다.
				// 지속 HUD 상태를 바꾸는 정의는 같은 배우의 표현 투영으로 대체할 수 없다.
				if ((!localPreview && (sourceLogic.Judgement.bEndsPatternOnSuccess ||
									   sourceLogic.strOutcomeKind == "FOLLOWUP_PATTERN")) ||
					sourceLogic.strTriggerKind == "HUD_ENTER" || sourceLogic.strTriggerKind == "CARD_MAZE_HIDE_NEXT" ||
					sourceLogic.strTriggerKind == "CARD_MAZE_ENTER" ||
					sourceLogic.strTriggerKind == "CARD_MAZE_STAGE_PLAYERS")
				{
					return fail("Child Logic changes the whole Pattern or persistent HUD: " + sourceLogic.strLogicId);
				}

				auto definition = sourceLogic;

				remap(definition.strLogicId);

				if (!remapRequired(definition.SelectedFlight.strSelectedEffectGroupId) ||
					!remapRequired(definition.Tracking.strFixedSelectionGroupId) ||
					!remapRequired(definition.Tracking.strTrackingPresentationOccurrenceId) ||
					!remapRequired(definition.Bomb.strBombPresentationOccurrenceId) ||
					!remapRequired(definition.Bomb.strBombExplosionPresentationOccurrenceId) ||
					!remapRequired(definition.Bomb.strBombSectorPresentationOccurrenceId) ||
					!remapRequired(definition.PatternCompletion.strSummonOccurrenceId))
				{
					return false;
				}

				for (auto& volley : definition.RandomVolley.RandomVolleyOccurrenceSets)
				{
					for (auto& id : volley)
					{
						if (!remapRequired(id))
						{
							return false;
						}
					}
				}

				for (auto& id : definition.Region.RegionIds)
				{
					if (!remapRequired(id))
					{
						return false;
					}
				}

				for (auto& id : definition.BossMovement.TargetWorldOccurrenceIds)
				{
					if (!remapRequired(id))
					{
						return false;
					}
				}

				for (auto& motion : definition.Contact.ContactMotions)
				{
					if (!remapRequired(motion.strTargetWorldOccurrenceId))
					{
						return false;
					}
				}

				if (!remapRequired(definition.BossMovement.strTargetLogicOccurrenceId) ||
					!remapRequired(definition.Contact.strContactTargetWorldOccurrenceId))
				{
					return false;
				}

				remap(definition.Attachment.strTargetWorldInstanceId);

				if (!definition.Contact.strContactGroupId.empty())
				{
					const auto [contact, inserted] = ids.emplace(
						definition.Contact.strContactGroupId,
						scope + ".contact." +
							std::to_string(static_cast<size_t>(&sourceLogic - source.Logics.data()) + 1u));

					definition.Contact.strContactGroupId = contact->second;
				}

				staged.Logics.push_back(std::move(definition));

				if (staged.Logics.size() > MAX_LOGICS)
				{
					return fail("Expanded Logic definitions exceed 4096.");
				}
			}

			// 자식 stage의 시계는 자식 시작 기준으로 검증하고 부모의 cycleStart를 더해 배치한다.
			// 이번 반복에 남은 길이 뒤의 stage는 복사하지 않는다.
			uint32_t childOrigin = 0u;
			size_t animationIndex = 0u;

			for (const auto& stage : child.Stages)
			{
				if (!stage.iDurationMs || uint64_t(childOrigin) + stage.iDurationMs > childDuration)
				{
					return fail("Invalid child Stage duration: " + child.strPatternId);
				}

				if (childOrigin >= available)
				{
					break;
				}

				if (!Append_StageSegment(
						stages,
						stage,
						{childOrigin,
						 childOrigin,
						 (std::min)(childOrigin + stage.iDurationMs, available),
						 cycleStart + childOrigin},
						scope,
						animationIndex,
						patternId,
						outStatus))
				{
					return false;
				}

				childOrigin += stage.iDurationMs;
			}

			// 공통 lane 복사는 남은 구간 밖 시작을 생략하고 끝을 잘라 부모 ms로 이동한다.
			// 종류별 adjust가 성공한 행만 지역 결과에 추가하며 실패 시 전체 확장 출력을 교체하지 않는다.
			const auto copyLane = [&](const auto& from, auto& destination, const auto& adjust) -> bool
			{
				// 판단 7-6. destination에 넣을 값은 from의 각 항목에서 가져온다.
				for (const auto& sourceRow : from)
				{
					if (sourceRow.iStartMs >= available)
					{
						continue;
					}

					auto row = sourceRow;
					const bool clipped = uint64_t(row.iStartMs) + row.iDurationMs > available;
					row.iDurationMs = (std::min)(row.iDurationMs, available - row.iStartMs);
					row.iStartMs += cycleStart;
					remap(row.strOccurrenceId);

					if (!adjust(row, clipped))
					{
						return false;
					}

					destination.push_back(std::move(row));
				}

				return true;
			};

			// 판단 7-7. 잘린 돌진은 거절한다. 다른 Logic은 결과 정의/hold 참조를 재연결하고
			// 실제로 잘렸는지를 bCancelAtEnd에 기록한다.
			// 예외 1. 자식 패턴을 펼칠 때 돌진 동작의 유효 구간을 잘라서는 안 된다. 다른 로직은 잘린 경우 종료 취소 여부를
			// 복사본에 기록한다.
			// 예외 2. 성공·실패·시간 초과 및 유지 참조를 펼쳐진 발생 ID로 다시 연결한다. 복사나 필수 참조 치환 하나라도 실패하면
			// 확장을 중단한다.
			if (!copyLane(
					child.LogicOccurrences,
					result.LogicOccurrences,
					[&](auto& row, const bool clipped)
					{
						const auto definition = std::find_if(
							source.Logics.begin(),
							source.Logics.end(),
							[&](const auto& item)
							{
								return item.strLogicId == row.strLogicId;
							});

						if (clipped && definition != source.Logics.end() &&
							definition->BossMovement.fBossChargeDistanceM > 0.0)
						{
							return fail(
								"Child charge cannot be truncated; extend its Pattern window: " + row.strOccurrenceId);
						}

						remap(row.strLogicId);

						for (auto* list : {&row.OnSuccessLogicIds, &row.OnFailLogicIds, &row.OnTimeoutLogicIds})
						{
							for (auto& id : *list)
							{
								remap(id);
							}
						}

						row.bCancelAtEnd = clipped;
						return remapRequired(row.strHoldLogicOccurrenceId);
					}))
			{
				return false;
			}

			if (!copyLane(
					child.SummonOccurrences,
					result.SummonOccurrences,
					[](auto&, bool)
					{
						return true;
					}))
			{
				return false;
			}

			if (!copyLane(
					child.WorldOccurrences,
					result.WorldOccurrences,
					[](auto&, bool)
					{
						return true;
					}))
			{
				return false;
			}

			if (!copyLane(
					child.SceneProfileOccurrences,
					result.SceneProfileOccurrences,
					[](auto& row, bool)
					{
						row.iBlendMs = (std::min)(row.iBlendMs, row.iDurationMs);
						return true;
					}))
			{
				return false;
			}

			// 판단 7-8. 표현 행의 그룹·region·내부 부착 참조를 재연결한다. fade-in을 기간에 제한한 뒤
			// fade-out은 남은 기간에 제한하므로 두 fade의 합이 잘린 기간을 넘지 않는다.
			// 예외 1. 연출을 자식 시간창으로 복사하면 두 페이드의 합이 새 길이를 넘지 않게 자른다. 선택 그룹과 카드 영역도 새 발생
			// 공간에 대응해야 한다.
			// 예외 2. 로직·월드·다른 연출을 가리키는 앵커가 새 ID로 이어지지 않으면 일부만 옮긴 패턴을 승인하지 않는다.
			if (!copyLane(
					child.PresentationOccurrences,
					result.PresentationOccurrences,
					[&](auto& row, bool)
					{
						// 판단 7-8-1. Server 시각 템플릿에서도 확장 범위에 맞춘 그룹 참조를 유지한다.
						if (childShowtimeGroups.contains(row.strSelectionGroupId))
						{
							remap(row.strSelectionGroupId);
						}
						else
						{
							row.strSelectionGroupId.clear();
						}

						remap(row.Card.strRegionId);
						row.Effect.iFadeInMs = (std::min)(row.Effect.iFadeInMs, row.iDurationMs);
						row.Effect.iFadeOutMs =
							(std::min)(row.Effect.iFadeOutMs, row.iDurationMs - row.Effect.iFadeInMs);
						return remapRequired(row.Anchor.strLogicOccurrenceId) &&
							   remapRequired(row.Anchor.strWorldOccurrenceId) &&
							   remapRequired(row.Anchor.strAnchorPresentationOccurrenceId);
					}))
			{
				return false;
			}

			// 판단 7-9. 이번 반복을 붙인 뒤 종류별 기존 최대 행 수를 검사한다. 반복하지 않는 slot은 한 번만 처리한다.
			if (result.LogicOccurrences.size() > MAX_LOGIC_OCCURRENCES_PER_PATTERN ||
				result.SummonOccurrences.size() > MAX_SUMMON_OCCURRENCES_PER_PATTERN ||
				result.WorldOccurrences.size() > MAX_WORLD_OCCURRENCES_PER_PATTERN ||
				result.SceneProfileOccurrences.size() > MAX_SCENE_PROFILE_OCCURRENCES_PER_PATTERN ||
				result.PresentationOccurrences.size() > 1024u)
			{
				return fail("Expanded child lanes exceed the existing Pattern capacity.");
			}

			if (!slot.bRepeat)
			{
				break;
			}

			cycleStart += available;
			++repeatIndex;
		}
	}

	// 수집한 stage를 시작 ms로 정렬하고 actor별 idle clip을 선택한다. 빈 구간도 stage로 채우므로
	// 뒤의 최종 stage 수와 30Hz 경계 검사에는 채워 넣은 idle도 포함된다.
	std::sort(
		stages.begin(),
		stages.end(),
		[](const auto& a, const auto& b)
		{
			return a.start < b.start;
		});

	const string idleClip = selected->strActorProfileId == "MN_RPCT_05"   ? "rpct00_idle_battle_1"
							: selected->strActorProfileId == "MN_RPCT_06" ? "mn_rpct_06_sk.ao_idle_battle_1"
							: selected->strActorProfileId == "MN_RPCZ_00" ? "rpcz00_idle_battle_1"
																		  : "";

	if (idleClip.empty())
	{
		return fail("Actor has no supported idle clip.");
	}

	// 방향 복제의 실제 본체 애니메이션은 기존 clone-split preview가 채운다.
	// 이 구간에 자동 idle을 더하면 서로 다른 포즈 소유자가 겹치므로 로컬 합성 행에서만 제외한다.
	vector<KOUKU_SAYDON_COMPOSITION_CROSS_DIRECTION_WINDOW> previewCloneWindows;

	if (localPreview && !Resolve_CrossDirectionWindows(staged, result, previewCloneWindows, outStatus))
	{
		return false;
	}

	std::sort(
		previewCloneWindows.begin(),
		previewCloneWindows.end(),
		[](const auto& a, const auto& b)
		{
			return a.iStartMs < b.iStartMs;
		});
	EXPANDED_STAGE_WRITER writer{*selected, result, idleClip, previewCloneWindows, localPreview, outStatus};
	uint32_t cursor = 0u;

	for (auto& item : stages)
	{
		if (item.start < cursor)
		{
			return fail("Expanded Stage intervals overlap.");
		}

		if (!writer.Append_Gap(item.start - cursor) || !writer.Append_Stage(std::move(item.stage)))
		{
			return false;
		}

		cursor = item.start + result.Stages.back().iDurationMs;
	}

	if (!writer.Append_Gap(static_cast<uint32_t>(lifetime) - cursor))
	{
		return false;
	}

	result.iNextStageOrdinal = writer.stageOrdinal + 1u;

	// 판단 8. 최종 형태 검증은 패턴 참조 검사를 유지하면서 파생 ID를 허용하는 옵션으로 실행한다.
	// 이 호출이 파일 리소스를 로드하거나 서버에 문서를 게시하지는 않는다.
	if (!Validate_Shape(staged, outStatus, true, true))
	{
		return false;
	}

	// 이 소비자는 occurrence마다 별도 상태를 두지 않고 보스, HUD 또는 카메라 상태 하나를 공유한다.
	// 서로 독립적인 lane은 허용하되 서로 다른 소유자의 공유 상태 구간이 겹치면 거절한다.
	struct ExclusiveWindow
	{
		uint32_t start, end;
		string owner;
	};
	unordered_map<string, vector<ExclusiveWindow>> exclusiveWindows;

	// 종류별 반열린 시간 구간을 모아 다른 owner와의 겹침을 거절한다.
	// owner는 occurrence ID의 logic/sceneprofile/presentation 접미 범위에서 추정하며 같은 owner의 겹침은 여기서 거절하지 않는다.
	const auto admitExclusive = [&](const string& kind, const auto& row) -> bool
	{
		auto& windows = exclusiveWindows[kind];
		const auto end = row.iStartMs + row.iDurationMs;
		auto ownerEnd = string::npos;

		for (const auto* family : {".logic.", ".sceneprofile.", ".presentation."})
		{
			const auto found = row.strOccurrenceId.rfind(family);

			if (found != string::npos)
			{
				ownerEnd = found;
			}
		}

		const auto owner = row.strOccurrenceId.substr(0, ownerEnd);

		if (std::any_of(
				windows.begin(),
				windows.end(),
				[&](const auto& previous)
				{
					return previous.owner != owner && previous.start < end && row.iStartMs < previous.end;
				}))
		{
			return fail("Overlapping " + kind + " windows would share one runtime owner: " + row.strOccurrenceId);
		}

		windows.push_back({row.iStartMs, end, owner});
		return true;
	};

	// 활성 STAGGER/COUNTER/POSE_INPUT Logic, 모든 Scene Profile 및 CAMERA 표현을
	// 각 종류의 공유 상태 검사에 넣는다. 다른 lane을 이 검사에 일괄 포함하지 않는다.
	for (const auto& row : result.LogicOccurrences)
	{
		if (!row.bEnabled)
		{
			continue;
		}

		const auto definition = std::find_if(
			staged.Logics.begin(),
			staged.Logics.end(),
			[&](const auto& item)
			{
				return item.strLogicId == row.strLogicId;
			});

		if (definition == staged.Logics.end())
		{
			return fail("Expanded Logic definition is missing.");
		}

		const auto& kind = definition->strJudgementKind;

		if ((kind == "STAGGER_WINDOW" || kind == "COUNTER_WINDOW" || kind == "POSE_INPUT") &&
			!admitExclusive(kind, row))
		{
			return false;
		}
	}

	for (const auto& row : result.SceneProfileOccurrences)
	{
		if (!admitExclusive("SCENE_PROFILE", row))
		{
			return false;
		}
	}

	for (const auto& row : result.PresentationOccurrences)
	{
		const auto resource = std::find_if(
			staged.PresentationResources.begin(),
			staged.PresentationResources.end(),
			[&](const auto& item)
			{
				return item.strResourceId == row.strResourceId;
			});

		if (resource != staged.PresentationResources.end() &&
			resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::CAMERA && !admitExclusive("CAMERA", row))
		{
			return false;
		}
	}

	// 판단 9. blend window까지 계산한 문서만 출력으로 이동한다. 성공하면 이전 오류 메시지를 비운다.
	if (!Try_ResolveAnimationBlendWindows(staged, result, result.AnimationBlendWindows, outStatus))
	{
		return false;
	}

	outDocument = std::move(staged);
	outStatus.clear();

	return true;
}

// ANIMATION_BLEND 구간과 실제로 연속한 두 포즈 소유자를 연결한다. 모델과 시간 범위가 맞고 전환이 하나일 때만 허용한다.
// 성공한 정렬 결과만 outWindows에 교체하므로 실패하면 이전 출력 목록을 보존한다.
bool_t CKoukuSaydonCompositionDocument::Try_ResolveAnimationBlendWindows(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW>& outWindows,
	string& status)
{
	// 검증과 미리보기 소비가 파생 blend window를 요청한다. 애니메이션은 지역 배열로 복사하고
	// 실패하면 outWindows는 보존하며 status에 원인을 남긴다.
	vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> staged;
	vector<KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE> animations;
	uint64_t origin = 0u;

	// 판단 1. animations에 넣을 값은 pattern.Stages의 각 항목에서 가져온다.
	for (const auto& stage : pattern.Stages)
	{
		// 각 stage에서 가장 이른 offset/ID의 행은 stage 시작부터 포즈를 소유한다.
		// 나머지는 자기 offset부터 소유하며 재생 시작과 pose 시작 시각을 별도로 패턴 ms로 바꾼다.
		const auto first = std::min_element(
			stage.AnimationOccurrences.begin(),
			stage.AnimationOccurrences.end(),
			[](const auto& a, const auto& b)
			{
				return a.iStartOffsetMs != b.iStartOffsetMs ? a.iStartOffsetMs < b.iStartOffsetMs
															: a.strOccurrenceId < b.strOccurrenceId;
			});

		// 판단 1-1. animations에 넣을 값은 stage.AnimationOccurrences의 각 항목에서 가져온다.
		for (auto row : stage.AnimationOccurrences)
		{
			if (origin + row.iStartOffsetMs > MAX_TIME_MS)
			{
				status = "Animation blend timeline exceeds 600 seconds.";
				return false;
			}

			// 판단 1-1-1. 로컬 투영이 명시한 clone 이후 idle clock은 stage 첫 row의 암묵적인 pose 소유보다 우선한다.
			if (row.iPoseStartMs == UINT32_MAX)
			{
				row.iPoseStartMs =
					uint32_t(origin) + (row.strOccurrenceId == first->strOccurrenceId ? 0u : row.iStartOffsetMs);
			}

			row.iStartOffsetMs += uint32_t(origin);
			animations.push_back(std::move(row));
		}

		origin += stage.iDurationMs;
	}

	// 명시 수명이 있으면 이를 사용하고 없으면 stage 합계를 사용한다.
	// 포즈 소유자를 시작 시각·ID 순으로 정렬한 뒤 활성 ANIMATION_BLEND Logic만 검사한다.
	const auto lifetime = pattern.iDurationMs ? pattern.iDurationMs : origin;
	std::sort(
		animations.begin(),
		animations.end(),
		[](const auto& a, const auto& b)
		{
			return a.iPoseStartMs != b.iPoseStartMs ? a.iPoseStartMs < b.iPoseStartMs
													: a.strOccurrenceId < b.strOccurrenceId;
		});

	for (const auto& box : pattern.LogicOccurrences)
	{
		if (!box.bEnabled)
		{
			continue;
		}

		const auto logic = std::find_if(
			document.Logics.begin(),
			document.Logics.end(),
			[&](const auto& value)
			{
				return value.strLogicId == box.strLogicId;
			});

		if (logic == document.Logics.end() || logic->strTriggerKind != "ANIMATION_BLEND")
		{
			continue;
		}

		// blend box는 수명 안의 1..1000ms 구간이어야 한다. 끝점을 포함해 그 안에 드는
		// 후속 포즈 시작이 정확히 하나여야 앞/뒤 소유자 쌍을 정할 수 있다.
		const auto fail = [&](const string& reason)
		{
			status = "Animation blend " + box.strOccurrenceId + ": " + reason;
			return false;
		};
		const uint64_t end = uint64_t(box.iStartMs) + box.iDurationMs;

		if (!box.iDurationMs || box.iDurationMs > 1000u || end > lifetime)
		{
			return fail("the existing clip transition requires a 1..1000 ms box inside this Pattern.");
		}

		size_t target = animations.size(), count = 0u;

		for (size_t i = 1u; i < animations.size(); ++i)
		{
			if (box.iStartMs <= animations[i].iPoseStartMs && animations[i].iPoseStartMs <= end)
			{
				target = i;
				++count;
			}
		}

		if (count != 1u)
		{
			return fail("the box must contain exactly one transition between consecutive pose owners.");
		}

		// 동일 시각의 모호한 포즈, box보다 늦게 시작하는 source, box 끝 이내의 세 번째 포즈를 거절한다.
		// source/destination은 같은 actor 모델로 해석되어야 한다.
		const auto& source = animations[target - 1u];
		const auto& destination = animations[target];

		if (source.iPoseStartMs >= destination.iPoseStartMs || box.iStartMs < source.iPoseStartMs ||
			(target + 1u < animations.size() && end >= animations[target + 1u].iPoseStartMs))
		{
			return fail("the source/target pair is ambiguous or another pose owner enters this window.");
		}

		if (Resolve_ActorProfileId(source.strProfileId) != Resolve_ActorProfileId(destination.strProfileId))
		{
			return fail("both clips must belong to the same actor model.");
		}

		// 판단 2. clip의 기존 blendInMs 구간 또는 먼저 받은 Logic blend 구간과의 양수 길이 겹침을 거절한다.
		// 서로 끝과 시작만 맞닿는 경우는 이 겹침 조건에 포함하지 않는다.
		for (const auto& row : animations)
		{
			if (row.iBlendInMs && uint64_t(row.iStartOffsetMs) < end &&
				uint64_t(box.iStartMs) < uint64_t(row.iStartOffsetMs) + row.iBlendInMs)
			{
				return fail("the Logic window overlaps an existing clip blendInMs.");
			}
		}

		if (std::any_of(
				staged.begin(),
				staged.end(),
				[&](const auto& previous)
				{
					return previous.iStartMs < end && box.iStartMs < uint64_t(previous.iStartMs) + previous.iDurationMs;
				}))
		{
			return fail("two Logic blend windows overlap.");
		}

		staged.push_back({box.strOccurrenceId, box.iStartMs, box.iDurationMs, source, destination});
	}

	// 완성한 window를 시작 ms로 정렬한 뒤 한 번에 출력으로 옮긴다. 호출자는 pattern의
	// AnimationBlendWindows를 출력으로 전달할 수도 있으며 원본 애니메이션/Logic 배치 목록은 다시 쓰지 않는다.
	std::sort(
		staged.begin(),
		staged.end(),
		[](const auto& a, const auto& b)
		{
			return a.iStartMs < b.iStartMs;
		});
	outWindows = std::move(staged);
	status.clear();

	return true;
}
NS_END
