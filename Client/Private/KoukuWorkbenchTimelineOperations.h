#pragma once

// 패턴과 애니메이션의 배치ㆍ복사ㆍ드래그 시간에 필요한 내부 계약이다. 문서 행과 화면 캐시는 호출자가 소유한다.
#include "KoukuSaydonActionWorkbench_Internal.h"
#include "Client_StdDefines.h"
#include "CompositionTimeline.h"

NS_BEGIN(Client::KoukuWorkbenchAnimation)
// Stage 편집 후보에서 pose 시작 시각을 누적 ms로 다시 계산한다. blend가 같은 두 pose를 잇는지 재검증하며 실패 후보는 호출자가 버린다.
// 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Set_PatternStartOffset
bool_t Retime_AnimationBlendWindows(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& previous,
	KOUKU_SAYDON_COMPOSITION_PATTERN& candidate,
	string& status,
	const bool_t clampToPoseSpan = false);

// 아래 원본 조회 함수들은 reference catalog를 차용한다. document/action/stage/slot의 stable 키를 따라가며
// 없는 키는 nullptr로 알린다. catalog 재로드 후에는 이전 포인터를 재사용하지 않는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 KoukuWorkbenchAnimation::Find_SourceSlot (profileId에 source.strProfileId 전달)
const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT* Find_Reference(
	const KOUKU_SAYDON_ACTION_REFERENCE_SET& references, const string_view profileId);

// 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Is_AppendAdmitted (반환값을 sourceSlot에 저장)
const KOUKU_SAYDON_ANIMATION_ACTION_SLOT_REFERENCE* Find_SourceSlot(
	const KOUKU_SAYDON_ACTION_REFERENCE_SET& references,
	const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& source,
	const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT** const ppReference = nullptr);

// append 대상은 후보 문서에 이미 존재하는 편집 가능한 Pattern이어야 한다.
// 선택 ID와 원본 actor가 일치할 때만 차용 포인터를 반환하며 문서나 영구 ID를 만들지 않는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Append_ActionAsStages (displayName에 action->strDisplayName 전달)
KOUKU_SAYDON_COMPOSITION_PATTERN* Find_AppendPattern(
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& candidate,
	const string_view patternId,
	const string_view sourceProfileId,
	const string_view displayName,
	string& outStatus);

// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Append_ActionToStage
const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE* Find_Action(
	const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference, const uint32_t sourceActionId);

// 원본 slot의 출처·revision·재생 구간을 편집 가능한 값으로 복사한다. occurrence ID와 Stage 내 위치는
// Preview/Append 호출자가 목적지에 맞게 채우므로 여기서는 원본 catalog를 변경하지 않는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Queue_SlotPreview (반환값을 request에 저장)
KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE Build_ReferenceOccurrence(
	const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
	const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE& action,
	const KOUKU_SAYDON_ANIMATION_ACTION_STAGE_REFERENCE& stage,
	const KOUKU_SAYDON_ANIMATION_ACTION_SLOT_REFERENCE& slot);
NS_END

NS_BEGIN(Client::KoukuWorkbenchClipboard)
/* Ctrl+D와 Ctrl+C가 함께 사용하는 소유 관계의 확장이다. Hold 종료 시각, Logic이 지정한
	   Summon occurrence, 선택 그룹, 판정 Logic의 Collider 영역과 Object 동반 자원을 포함한다.
	   오래 유지되는 대상 카드와 검색 담당자는 공유한 채로 둔다. 함께 복사하면 같은 encounter를
	   한 번 더 시작하게 되므로 일반 timeline 자원과 구분한다. */

// 선택 stable ID 집합을 소유 관계가 더 늘지 않을 때까지 확장한다. 단순 위치 겹침이 아닌 typed 참조를 따라 복제에 필요한 행을 수집한다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Copy_TimelineSelection
bool Expand_TimelineClosure(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& source,
	unordered_set<string>& selected,
	string& outStatus);

// 행 복제가 끝난 뒤 원본 그룹의 모든 멤버를 새 occurrence ID로 다시 연결한다.
// 부분 그룹·ID 소진이면 target의 그룹과 ordinal을 보존한다. 호출자는 전체 문서 후보도
// 버리므로 이미 복제한 lane만 남는 부분 commit이 없다. Source와 Target은 값으로 분리돼 있다.
// 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Clone_TimelineSelectionInto
bool Clone_TimelineSelectionGroups(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& source,
	KOUKU_SAYDON_COMPOSITION_PATTERN& target,
	const unordered_map<string, string>& ids,
	string& status);

// 복사 결과는 종류별 개수를 연결한 상태 문구이며 마지막 마침표는 붙이지 않는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Copy_TimelineSelection
string Format_ClipboardSummary(const char* verb, const array<size_t, 10u>& counts);
NS_END

NS_BEGIN(Client::KoukuWorkbenchPatterns)
inline constexpr array<const char_t*, 3u> ACTOR_PROFILES = {"MN_RPCZ_00", "MN_RPCT_05", "MN_RPCT_06"};

// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Select_BingoParentBox
pair<const KOUKU_SAYDON_COMPOSITION_PATTERN*, const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE*> Find_BingoBoard(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);

// 마지막 Logic 박스 끝을 구한다. Pattern lifetime은 이 시각보다 줄일 수 없다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 KoukuWorkbenchPatterns::Stage_SequentialParent
uint32_t Pattern_LogicEndMs(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);

// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 KoukuWorkbenchPatterns::Stage_SequentialParent
uint32_t Pattern_SummonEndMs(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);

/* World 박스는 시작점만 Pattern 안에 있으면 되지만 Scene Profile 박스는
	   전체 시간 구간이 Pattern 안에 있어야 한다. */
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 KoukuWorkbenchPatterns::Stage_SequentialParent
uint32_t Pattern_LaneEndMs(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);

// 자식이 없는 Parent의 첫 Append는 prefix Stage와 공통 행을 보존하며 순차 실행을 시작한다.
// 이미 자식이 있는 자유 배치와 반복 Parent는 명시적 전환 없이 모드를 바꾸지 않는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Append_PatternBox
bool Is_ParentForFirstSequentialAppend(const KOUKU_SAYDON_COMPOSITION_PATTERN& parent);

// Resources의 예약 표시와 실제 Append가 같은 계산을 사용한다. 순차 자식은 prefix와 기존 자식 뒤에서 전체 수명을 소비한다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Append_PatternBox
bool Resolve_SequentialAppendWindow(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& parent,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& child,
	const uint32_t cursorMs,
	uint32_t& startMs,
	uint32_t& durationMs,
	string& status);

// 명시적 모드 전환만 원본 자식의 전체 길이를 복원하고 겹치는 빈 Stage 꼬리를 제거한다.
// 시작 시각과 공통 lane은 유지한다. 반복, 의미 있는 Stage, 새 길이 충돌은 후보 전체를 거절한다.
// 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternReferenceControls
// staged의 값을 출력 참조 parent로 옮긴다.
bool Stage_SequentialParent(
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, KOUKU_SAYDON_COMPOSITION_PATTERN& parent, string& status);

// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Append_PatternBox
bool Stage_ParentTimeline(
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& candidate,
	const string_view folderId,
	const string_view actorProfileId,
	string& patternId,
	string& status);
NS_END

NS_BEGIN(Client::KoukuWorkbenchTimeline)
inline constexpr ImU32 TIMELINE_LOGIC_COLOR = CompositionTimeline::LogicColor;

inline constexpr ImU32 TIMELINE_SUMMON_COLOR = CompositionTimeline::SummonColor;

inline constexpr ImU32 TIMELINE_WORLD_COLOR = CompositionTimeline::WorldColor;

inline constexpr ImU32 TIMELINE_SCENE_PROFILE_COLOR = CompositionTimeline::SceneProfileColor;

// 한 프레임의 입력을 다음 프레임의 드래그에서도 재사용한다. 저장 문서의 종류나 배치 ID와는 별도다.
NS_BEGIN(DragMode)
constexpr int Inactive = -1;
constexpr int MoveBox = 0;
constexpr int TrimStart = 1;
constexpr int TrimEnd = 2;
constexpr int ResizeStage = 3;
constexpr int MoveSelection = 4;
NS_END

bool Is_BoxTimeDrag(const int mode);

// 박스의 양끝 6픽셀은 자르기, 가운데는 이동이다. 그룹을 잡은 경우 박스 전체를 이동 손잡이로 쓴다.
int Pick_BoxDragMode(const float mouseX, const float leftX, const float width, const bool allowTrim = true);
NS_END
