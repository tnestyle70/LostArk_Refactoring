#pragma once

// 세션과 시퀀서가 공유하는 Stage 종류, 표시 기준과 서버 시계 선택 함수를 선언한다.
#include "KoukuSaydonActionWorkbench_Internal.h"
#include "CompositionTimeline.h"

NS_BEGIN(Client::KoukuWorkbenchSession)

// 선택지가 고정된 Stage 종류는 크기를 타입에 담는 array로 순서를 보존한다. 문자열 리터럴은 프로그램 수명 동안 살아 있어 포인터만 보관한다.
inline constexpr array<const char_t*, 3u> STAGE_KINDS = {"WINDUP", "ACTIVE", "RECOVERY"};

NS_END

NS_BEGIN(Client::KoukuWorkbenchHelpers)

inline constexpr f32_t TIMELINE_LANE_HEIGHT = CompositionTimeline::LaneHeight;

inline constexpr f32_t TIMELINE_LABEL_WIDTH = 92.f;

inline constexpr const char_t* DEFAULT_BOSS_VARIANT_LABEL =
	"\xEC\x84\xB8\xEC\x9D\xB4\xED\x8A\xBC - 1\xEA\xB4\x80\xEB\xAC\xB8";

// 호출 위치 · KoukuSaydonActionWorkbench_Helpers.cpp의 KoukuWorkbenchHelpers::Follows_ServerClock
bool_t Has_CompletionChain(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Document, const KOUKU_SAYDON_COMPOSITION_PATTERN& Pattern);

// Server의 진입 조건과 같이 활성 ENTER_AREA 박스의 유일한 Success가 MARIO_ENTER Result인지 확인한다.
// 해당 결과는 Server에서 Mario 진입으로 처리하므로 로컬 preview만으로 표현할 수 없다.
// 호출 위치 · KoukuSaydonActionWorkbench_Helpers.cpp의 KoukuWorkbenchHelpers::Has_ServerMarioEntry
bool_t Owns_ServerMarioEntry(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Document, const KOUKU_SAYDON_COMPOSITION_PATTERN& Pattern);

// 부모의 자식 박스는 occurrence별 Logic ID를 부여한 확장 timeline에 들어 있다.
// 자식의 Mario 진입을 보려면 확장이 필요하며 문서를 복사하므로 클릭 처리에서만 호출한다.
// 호출 위치 · KoukuSaydonActionWorkbench_Helpers.cpp의 KoukuWorkbenchHelpers::Follows_ServerClock
bool_t Has_ServerMarioEntry(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Document, const KOUKU_SAYDON_COMPOSITION_PATTERN& Pattern);

// Server에서만 결과가 생기는 Pattern은 Server 시계를 따라 표시한다.
bool_t Follows_ServerClock(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Document, const KOUKU_SAYDON_COMPOSITION_PATTERN& Pattern);

using TIMELINE_DISPLAY_INTERVAL = CompositionTimeline::DISPLAY_INTERVAL;

using TIMELINE_DISPLAY_LAYOUT = CompositionTimeline::DISPLAY_LAYOUT;
NS_END
