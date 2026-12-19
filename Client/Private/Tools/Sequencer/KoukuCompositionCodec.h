#pragma once

#include "Client_StdDefines.h"
#include "DataJsonFwd.h"
#include "DataFieldReader.h"
#include "KoukuLogicData.h"
#include "KoukuCompositionValidation.h"

NS_BEGIN(LostArk::Shared)
struct ATTACK_HIT_TEMPLATE;
NS_END

NS_BEGIN(Client)

enum class KOUKU_SAYDON_PRESENTATION_KIND : uint8_t;

NS_BEGIN(KoukuCompositionCodec)
// Reader와 writer가 같은 schema와 연출 종류 이름을 사용한다.
inline constexpr string_view COMPOSITION_SCHEMA = "lostark.kouku-saydon-composition";
const char* Presentation_KindName(KOUKU_SAYDON_PRESENTATION_KIND kind);

// 원문 JSON 토큰의 키·정수·유한 범위를 검사한다. 실패한 스칼라는 출력 인자를 바꾸지 않는다.
inline constexpr char BINGO_ACTIVE_MODE_KEY[] = "bingoActiveMode";

// 기본값이 있는 선택 필드다. 읽기는 키 생략을 허용하고 빙고 정의를 저장할 때에는 여섯 값을 모두 기록한다.
inline constexpr UNSIGNED_DATA_FIELD<KOUKU_LOGIC_BINGO> BINGO_FIELDS[] = {
	{"bingoFirstBombDelayMs", &KOUKU_LOGIC_BINGO::iBingoFirstBombDelayMs, 600000u},
	{"bingoBombIntervalMs", &KOUKU_LOGIC_BINGO::iBingoBombIntervalMs, 600000u},
	{"bingoBombMarkMs", &KOUKU_LOGIC_BINGO::iBingoBombMarkMs, 600000u},
	{"bingoBombDropDelayMs", &KOUKU_LOGIC_BINGO::iBingoBombDropDelayMs, 600000u},
	{"bingoBombFuseMs", &KOUKU_LOGIC_BINGO::iBingoBombFuseMs, 80000u},
	{"bingoInitialMarkedCells", &KOUKU_LOGIC_BINGO::iBingoInitialMarkedCells, 25u},
};
inline constexpr auto BINGO_FIELD_KEYS = CDataFieldReader::Keys(BINGO_FIELDS);

// 같은 키가 allowlist, 종류별 검증, 읽기, 쓰기에서 서로 어긋나지 않도록 멤버와 단위를 묶는다.
// 배열은 행 순서와 입력 제한을 보존하는 전용 reader/writer가 이 표의 멤버와 키를 사용한다.
NS_BEGIN(PushFields)
using Owner = KOUKU_LOGIC_PUSH;
inline constexpr DATA_FIELD Range{"pushRangeM", &Owner::fPushRangeM, 0., 100.};
inline constexpr DATA_FIELD Time{"pushMs", &Owner::iPushMs, 0., KoukuCompositionValidation::MAX_TIME_MS};
inline constexpr DATA_FIELD Direction{"pushDirection", &Owner::strPushDirection};
inline constexpr DATA_FIELD Force{"forcePush", &Owner::bForcePush};
inline constexpr DATA_FIELD LeaveArena{"pushCanLeaveArena", &Owner::bPushCanLeaveArena};
inline constexpr DATA_FIELD Height{"pushHeightM", &Owner::fPushHeightM, 0., 100.};
inline constexpr DATA_FIELD Ballistic{"pushBallistic", &Owner::bPushBallistic};
inline constexpr DATA_FIELD Yaw{"pushYawOffsetDegrees", &Owner::fPushYawOffsetDegrees, -360., 360.};
inline constexpr auto Fields = std::tie(Range, Time, Direction, Force, LeaveArena, Height, Ballistic, Yaw);
NS_END

NS_BEGIN(AirborneFields)
using Owner = KOUKU_LOGIC_AIRBORNE;
inline constexpr DATA_FIELD Phase{"airbornePhase", &Owner::strAirbornePhase};
inline constexpr DATA_FIELD Height{"airborneHeightM", &Owner::fAirborneHeightM, 0., 100000.};
inline constexpr DATA_FIELD Duration{
	"airborneDurationMs", &Owner::iAirborneDurationMs, 0., KoukuCompositionValidation::MAX_TIME_MS};
inline constexpr DATA_FIELD Policy{"airborneTargetPositionPolicy", &Owner::strAirborneTargetPositionPolicy};
inline constexpr auto Fields = std::tie(Phase, Height, Duration, Policy);
inline constexpr auto Required = std::tie(Phase, Height, Duration);
NS_END

NS_BEGIN(BombFields)
using Owner = KOUKU_LOGIC_BOMB;
inline constexpr DATA_FIELD Presentation{"bombPresentationOccurrenceId", &Owner::strBombPresentationOccurrenceId};
inline constexpr DATA_FIELD Explosion{
	"bombExplosionPresentationOccurrenceId", &Owner::strBombExplosionPresentationOccurrenceId};
inline constexpr DATA_FIELD Sector{"bombSectorPresentationOccurrenceId", &Owner::strBombSectorPresentationOccurrenceId};
inline constexpr DATA_FIELD Radius{"bombSectorRadiusM", &Owner::fBombSectorRadiusM, 0., 1000.};
inline constexpr DATA_FIELD HalfAngle{"bombSectorHalfAngleDegrees", &Owner::fBombSectorHalfAngleDegrees, 0., 180.};
inline constexpr auto Fields = std::tie(Presentation, Explosion, Sector, Radius, HalfAngle);
NS_END

NS_BEGIN(RandomVolleyFields)
using Owner = KOUKU_LOGIC_RANDOM_VOLLEY;
inline constexpr DATA_FIELD Interval{
	"randomSpawnIntervalMs", &Owner::iRandomSpawnIntervalMs, 0., KoukuCompositionValidation::MAX_TIME_MS};
inline constexpr DATA_FIELD Radius{"randomArenaRadiusM", &Owner::fRandomArenaRadiusM, 0., 1000.};
inline constexpr DATA_FIELD HeightTolerance{
	"randomArenaHeightToleranceM", &Owner::fRandomArenaHeightToleranceM, 0., 10.};
inline constexpr DATA_FIELD Anchor{"randomAnchorKind", &Owner::strRandomAnchorKind};
inline constexpr DATA_FIELD ScaleMin{"randomScaleMin", &Owner::fRandomScaleMin, .01, 10.};
inline constexpr DATA_FIELD ScaleMax{"randomScaleMax", &Owner::fRandomScaleMax, .01, 10.};
inline constexpr DATA_FIELD Hits{"randomVolleyHits", &Owner::RandomVolleyHits};
inline constexpr DATA_FIELD Occurrences{"randomVolleyOccurrenceSets", &Owner::RandomVolleyOccurrenceSets};
inline constexpr auto Fields = std::tie(Interval, Radius, HeightTolerance, Anchor, ScaleMin, ScaleMax);
NS_END

inline constexpr auto LOGIC_FIELD_KEYS = CDataFieldReader::Keys(
	std::tuple_cat(
		PushFields::Fields,
		AirborneFields::Fields,
		BombFields::Fields,
		RandomVolleyFields::Fields,
		std::tie(RandomVolleyFields::Hits, RandomVolleyFields::Occurrences)));

bool Try_ParseFinite(const DATA_JSON_VALUE& value, double minimum, double maximum, double& outValue);

// 네 공격 목록을 같은 wire 규칙으로 읽는다. 호출자가 stage 중인 문서에만 추가한다.
bool Parse_AttackHits(const DATA_JSON_VALUE* value, vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>& hits);
NS_END
NS_END
