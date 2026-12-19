#pragma once

// 충돌 배치의 기하와 LogicㆍSummon 리소스 참조에 필요한 내부 계약이다. 문서 행과 화면 캐시는 호출자가 소유한다.
#include "KoukuSaydonActionWorkbench_Internal.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client::KoukuWorkbenchCollider)
// 선택 그룹은 서로 다른 anchor를 보존하는 metadata다. 공통 중심의 기하 변환만
// 같은 MAP 또는 Boss/World anchor 좌표계를 요구하므로 Set Group/시간 이동에서는 검사하지 않는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Collider.cpp의 CKoukuSaydonActionWorkbench::Transform_SelectedColliders
bool Can_TransformColliderSelection(
	const vector<Client::KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE>& boxes, string& outStatus);
NS_END

NS_BEGIN(Client::KoukuWorkbenchLogic)
// Logic 리소스의 Preview가 사용할 실제 배치를 고른다. 활성 배치 중 선택한 배치가 우선이며,
// 선택이 없으면 시작 시간이 가장 이른 배치를 쓴다. 같은 시간은 원래 vector 순서를 유지한다.
// 직접 ID가 맞으면 정의 조회 없이 사용하고, 다른 ID만 원본 Logic 별칭을 확인한다.
// 반환 포인터는 pattern.LogicOccurrences를 빌리므로 draft 교체나 배치 편집 뒤에 보관하지 않는다.
// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicResources
const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE* Find_LogicPreviewOccurrence(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const string_view logicId,
	const string_view selectedOccurrenceId);

// Render_LogicOutcomeSlots가 연 콤보에 현재 문서의 공유 RESULT 정의를 순서대로 보여 준다.
// 교체할 행이 있으면 그 위치의 ID를 바꾸고, 추가 콤보에서는 끝에 붙여 Server 적용 순서를 유지한다.
// targets는 한 슬롯의 편집 사본이다. 실제 연결 검증과 문서 교체는 호출자의 Set_LogicBoxOutcomes가 맡는다.
// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicOutcomeSlots (definitions에 m_Draft.Logics 전달)
bool_t Edit_OutcomeResultPicker(
	const vector<KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION>& definitions,
	vector<string>& targets,
	const optional<size_t> replaceIndex);

// 춤 슬롯이 섞이기 전 pose index와 Q/W/E/R 원본 clip의 대응이다. 화면 label이며 저장 ID를 바꾸지 않는다.
inline constexpr array<const char_t*, 4u> DANCE_POSE_LABELS = {
	"0: Q Arms folded (25_03)", "1: W Superman (25_04)", "2: E Arms open (25_05)", "3: R One leg (25_06)"};

// 새 주사위 Box를 추가할 때만 저장된 추적 Duration의 설정을 후보 정의에 복사한다.
// 원본 Pattern이나 공유 주사위 정의는 조회·수정하지 않으며, 성공한 후보는 Append의 기존 ID 발급 경로로 독립 저장한다.
// 일부 값만 입력한 정책은 기본값으로 덮어쓰지 않고 뒤의 문서 검증에서 실패시킨다.
// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Append_LogicBox
bool_t Seed_DicePursuitForAppend(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& definition,
	string& outStatus);

// 일반 SHOWTIME Append가 의존하는 표현 템플릿을 값으로 보관한다. 같은 Pattern에
// Append해도 vector 재할당이나 원본 시간 변경의 영향을 받지 않는 후보 전용 입력이다.
// KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Append_LogicBox에서 지역 선언에 쓰고, KoukuWorkbenchLogic::Append_ShowtimeTemplate에서 매개변수로 받는다.
struct SHOWTIME_APPEND_TEMPLATE final
{
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION Definition;
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE> Rows;
};

// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Append_LogicBox (반환값을 showtime에 저장)
bool_t Is_Showtime(const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& definition);

// ID가 이미 Pattern에 귀속되므로 모든 참조가 같은 편집 가능한 Pattern에서 해결되어야 한다.
// gate/actor/boss가 다른 템플릿과 불완전한 set은 추측해서 연결하지 않는다.
// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 KoukuWorkbenchLogic::Resolve_ShowtimeTemplate
bool_t Collect_ShowtimeTemplate(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& target,
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& definition,
	SHOWTIME_APPEND_TEMPLATE& result);

// 예전 일반 Append가 만든 빈 (copy)만 복구 후보로 인정한다. 이름을 한 단계씩 벗긴
// 깊이에서 정책이 정확히 같은 유효 원본 하나가 있어야 하며 모호한 경우 원본을 임의 선택하지 않는다.
// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Append_LogicBox
// candidate의 값을 출력 참조 result로 옮긴다.
bool_t Resolve_ShowtimeTemplate(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& target,
	const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& selected,
	SHOWTIME_APPEND_TEMPLATE& result,
	string& status);

// candidate에만 새 표현 ID를 발급하고 set 순서·피격값·Sound 상대 지연을 보존한다.
// 실패한 후보는 호출자가 버리므로 현재 문서/선택/원본 정의는 변경되지 않는다.
// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Append_LogicBox
bool_t Append_ShowtimeTemplate(
	KOUKU_SAYDON_COMPOSITION_PATTERN& target,
	const SHOWTIME_APPEND_TEMPLATE& source,
	const uint32_t startMs,
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& definition,
	string& status);

// Delete_Logic와 리소스 목록이 사용하는 참조 집계다. 정상 문서는 typed occurrence를, 격리 문서는 보존 JSON을 읽는다.
// outUnresolved는 참조가 없다는 결론을 내릴 수 없는 상태를 별도로 전달해 잘못된 정의 삭제를 막는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicResources
size_t Count_LogicReferences(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const string_view logicId,
	bool_t* const outUnresolved = nullptr);

// 접촉 대상 체크박스의 명시 선택을 현재 Pattern의 배치 목록으로 갱신한다. 다른 Pattern에서
// 가져온 공유 정의의 대상은 화면에 없으므로 새 선택과 섞지 않는다. 문서와 공유 정의는 바꾸지
// 않고 패널 draft만 갱신하며, Append/Apply의 전체 검증은 누락된 대상과 시간창을 그대로 거절한다.
// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicObjectContactValues (targetId에 worldBox.strOccurrenceId 전달)
void Set_ObjectContactTargetSelection(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft,
	const string& targetId,
	const bool selected);

// Render_LogicDefinitionValues가 소유한 편집 draft의 공격 목록을 표시하고 수정한다.
// 여기서는 미완성 값을 경고와 함께 유지한다. 실제 문서 반영은 Apply Values의
// Set_LogicDefinitionValues가 검증하며, 이 UI는 Server 피해 판정을 실행하지 않는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicPursuitValues (hits에 draft.Tracking.ProjectileHits 전달)
void Render_AttackHitTemplates(const char* label, vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>& hits);
NS_END

NS_BEGIN(Client::KoukuWorkbenchSummon)
// Summon 삭제와 리소스 목록이 사용하는 참조 집계다. 정상 Pattern은 typed occurrence를, 격리 Pattern은 보존 원본을 읽는다.
// 원본 형식을 읽을 수 없으면 outUnresolved로 알리며, 참조가 없다는 추정으로 정의를 지우지 않는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonPolicy
size_t Count_SummonReferences(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const string_view summonId,
	bool_t* const outUnresolved = nullptr);

// 이름 전용 Summon의 새 Append에 사용할 저장 배치를 찾는다. 정의에 typed 정책이 있으면 그 정책을
// 우선하며 기존 occurrence는 수정하지 않는다. 같은 child/좌표계/위치/yaw/순서만 한 정책으로 본다.
// spawnId는 각 box의 identity이므로 비교에서 빼고 새 occurrence가 별도로 발급한다.
// 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Append_SummonBox (outSpawns에 box.PatternSpawns 전달)
bool_t Resolve_StoredSummonPatternSpawns(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& owner,
	const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION& summon,
	vector<KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN>& outSpawns,
	string& outStatus);
NS_END
