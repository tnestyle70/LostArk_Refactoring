#pragma once

#include "Loading_BossValtanAnimationBinding.h"
#include "Client_StdDefines.h"

// Valtan Workbench 구현 파일 사이에서만 쓰는 저작 보조 함수 선언이다.
// 문서·preview·저장 상태를 별도로 소유하지 않으며 반환된 행 포인터는 호출 중 차용한다.
// CBalanceTool의 nested draft 타입을 선언에 사용하므로 완전한 클래스 선언이 필요하다.
#include "CompositionEditing.h"
#include "BalanceTool.h"
#include "ValtanActionWorkbench.h"
#include "CompositionTimeline.h"
#include "ValtanPatternTree.h"
#include "ActionPresentationTimeline.h"
#include "imgui.h"
#include "EffectV2_Catalog.h"
#include "ValtanPatternShakeCueDocument.h"

// Boss Tool은 차용 포인터만 공개하므로 전방 선언한다. 중첩 draft 타입을 쓰는 BalanceTool과 필요한 정의 범위가 다르다.
NS_BEGIN(Client)
class CValtanBossTool;
struct EFFECT_DOCUMENT_DESC;
NS_END

// 같은 Workbench의 여러 CPP가 공유하는 구현 전용 이름 공간이다.
// 클래스의 private 상태를 옮기는 장소가 아니며 helper는 필요한 owner·snapshot·draft를 인자로 받는다.
// 각 도메인이 정의한 함수를 여러 패널에서 호출할 때 같은 구현을 사용한다.
NS_BEGIN(Client::ValtanWorkbenchDetail)
// 문서 간 복사와 ID, 미리보기 배치
// 복사·붙여넣기 입력을 값으로 캡처한다. source 행의 주소를 남기면 다음 편집이나 Reload 때 의미가 달라질 수 있다.
// optional은 선택 종류에 해당하는 payload만 존재함을 표현하며 원본 ID와 revision도 함께 남긴다.
// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Capture_CompositionSelection에서 animation·animationSources 필드에 값을 기록한다.
// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_CompositionTransfer에서 actions·animation 값을 읽는다.
struct VALTAN_EDIT_TRANSFER final : Client::COMPOSITION_TRANSFER_SNAPSHOT
{
	// 발탄 발생 단위 전송 자료를 식별할 타입 문자열을 제공한다. 수신 도구는 이 ID로 붙여넣기 형식을 구분한다.
	// 가상 호출 경로 · COMPOSITION_TRANSFER_SNAPSHOT::Type(CompositionEditing.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	string_view Type() const noexcept override
	{
		return "valtan.occurrence.v1";
	}
	Client::CValtanActionWorkbench::DETAIL_OWNER owner{};
	string patternId, stageId, sourceRevision, stableId;
	uint32_t startMs = 0u;
	optional<Client::CBalanceTool::ANIMATION_SLOT_EDIT> animation;
	vector<Client::VALTAN_PRESENTATION_SOURCE_VIEW> animationSources;
	optional<Client::CBalanceTool::PATTERN_STAGE_EDIT> collider;
	optional<Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW> effect;
	optional<Client::EFFECT_V2_BINDING> effectV2;
	optional<Client::VALTAN_PATTERN_SOUND_CUE> sound;
	optional<Client::BOSS_STAGE_SCENE_PROFILE_OCCURRENCE> scene;
	optional<Client::BOSS_STAGE_LIGHT_OCCURRENCE> light;
	optional<Client::VALTAN_CAMERA_INVOCATION_VIEW> camera;
	optional<Client::VALTAN_COMBAT_OBJECT_EFFECT_VIEW> summon;
	vector<Client::VALTAN_STAGE_ACTION_VIEW> actions;
};

// 다른 소유 도구에는 공용 Effect 필드를 전달한다. Valtan으로 돌아올 때는 native 복사본도 사용해
// UI 공용 투영에 없는 정확한 clip·source·종료 정책을 잃지 않는다.
// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Capture_CompositionSelection에서 native 필드에 값을 기록한다.
// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_CompositionTransfer에서 native 값을 읽는다.
struct VALTAN_EFFECT_TRANSFER final : Client::COMPOSITION_EFFECT_TRANSFER
{
	shared_ptr<const VALTAN_EDIT_TRANSFER> native;
};

// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_CompositionTransfer에서 items 값을 읽는다.
struct VALTAN_PRESENTATION_BATCH final : Client::COMPOSITION_TRANSFER_SNAPSHOT
{
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Capture_CompositionSelection에서 effectDurationWallMs·offsetMs 필드에 값을 기록한다.
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_PastedPresentationBoxes에서 effectDurationWallMs·offsetMs 값을 읽는다.
	struct ITEM
	{
		VALTAN_EDIT_TRANSFER value;
		uint32_t offsetMs = 0u;
		double effectDurationWallMs = 0.0;
	};
	// 여러 발탄 연출 항목을 묶은 전송 자료에 valtan.presentation.batch.v1 타입을 부여한다.
	// 가상 호출 경로 · COMPOSITION_TRANSFER_SNAPSHOT::Type(CompositionEditing.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	string_view Type() const noexcept override
	{
		return "valtan.presentation.batch.v1";
	}
	vector<ITEM> items;
};

// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Capture_CompositionSelection에서 extras·extrasFirstMs 필드에 값을 기록한다.
// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Capture_CompositionSelection에서 extras·items 값을 읽는다.
struct VALTAN_STAGE_BATCH final : Client::COMPOSITION_TRANSFER_SNAPSHOT
{
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Capture_CompositionSelection에서 stage 필드에 값을 기록한다.
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_PastedStages에서 stage 값을 읽는다.
	struct ITEM
	{
		Client::VALTAN_STAGE_VIEW stage;
		vector<Client::VALTAN_PATTERN_SOUND_CUE> sounds;
		vector<Client::EFFECT_V2_BINDING> effects;
		vector<Client::VALTAN_PATTERN_SHAKE_CUE> shakes;
	};
	// 발탄 단계 묶음을 편집기 간에 옮길 때 사용하는 valtan.stage.batch.v1 식별 문자열을 반환한다.
	// 가상 호출 경로 · COMPOSITION_TRANSFER_SNAPSHOT::Type(CompositionEditing.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	string_view Type() const noexcept override
	{
		return "valtan.stage.batch.v1";
	}
	vector<ITEM> items;
	Client::COMPOSITION_TRANSFER extras;
	uint32_t firstStageMs = 0u, extrasFirstMs = 0u;
};

// ValtanActionWorkbench.cpp의 ValtanWorkbenchDetail::BuildCompositionDefaultLayout에서 DetailsPos·DetailsSize 필드에 값을 기록한다.
struct COMPOSITION_DEFAULT_LAYOUT final
{
	ImVec2 PatternsPos;
	ImVec2 PatternsSize;
	ImVec2 PreviewPos;
	ImVec2 PreviewSize;
	ImVec2 SequencerPos;
	ImVec2 SequencerSize;
	ImVec2 DetailsPos;
	ImVec2 DetailsSize;
	ImVec2 ResourcesPos;
	ImVec2 ResourcesSize;
	ImVec2 SessionPos;
	ImVec2 SessionSize;
};

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EffectResourceTab
Client::COMPOSITION_TRANSFER CaptureEffectResource(const string& id, const char* kind);

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Open_LaneResources (반환값을 selectedClip에 저장)
const Client::VALTAN_CLIP_OCCURRENCE_VIEW* ResolveEffectAppendClip(
	const Client::VALTAN_STAGE_VIEW& stage,
	const string_view requestedId,
	const string_view selectedId,
	const string_view cursorClipId);

template <class Items>
string_view ResolveAppendCursorClipId(
	const Items& items, const string_view patternId, const string_view stageId, const uint32_t cursorMs);

// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EffectResourceTab
void InsertEffectResourcePaths(
	Client::COMPOSITION_RESOURCE_TREE_NODE& tree,
	const bool v1,
	const bool group,
	const vector<string>& categories,
	const vector<vector<string>>& patternCategories,
	const size_t index);

template <class Rows, class Id> string NextValtanOccurrenceId(const string& prefix, const Rows& rows, Id id);

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SessionWindow (반환값을 Layout에 저장)
// pViewport의 WorkPos·WorkSize 값을 입력으로 사용한다.
COMPOSITION_DEFAULT_LAYOUT BuildCompositionDefaultLayout(const ImGuiViewport* const pViewport);

// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Select_Stage (stageId에 Stage.strStageId 전달)
string NormalizeBranchStableId(const string& stageId, const string& stableId);

// 호출 위치 · ValtanActionWorkbench.cpp의 ValtanWorkbenchDetail::BuildNextCompositionSlotId (반환값을 candidate에 저장)
string BuildCompositionSlotId(const string& patternId, const string& stageId, const size_t ordinal);

// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SoundResourceTab (반환값을 Segments에 저장)
vector<string> SplitResourcePath(const string_view value);

const char_t* EffectV2TypeLabel(const int32_t iType);

// 호출 위치 · ValtanActionWorkbench.cpp의 ValtanWorkbenchDetail::BuildNextCompositionEffectCueId (value에 pattern.strPatternId 전달)
string StableEffectIdFragment(string value);

// 호출 위치 · ValtanActionWorkbench.cpp의 ValtanWorkbenchDetail::SetValtanStageDraftWithSoundDependencyAdmission (반환값을 CandidateStage에 저장)
Client::VALTAN_STAGE_VIEW BuildPatternSoundCandidateStage(
	const Client::VALTAN_STAGE_VIEW& BaselineStage, const Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft);

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Validate_TimelineDependencyWindows
bool_t ValidateClipSourceDependencyWindow(
	const Client::VALTAN_STAGE_VIEW& CandidateStage,
	const string& strClipOccurrenceId,
	const uint32_t iSourceStartMs,
	const bool_t bHasSourceEnd,
	const uint32_t iSourceEndMs,
	const bool_t bRequireLoop,
	const string& strDependencyLabel,
	string& Status,
	const bool_t bAllowEffectTail);

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Select_Stage
Client::VALTAN_PATTERN_PREVIEW_PATH InitialPreviewPath(const Client::VALTAN_PATTERN_VIEW& Pattern);

inline constexpr double CANONICAL_RELOAD_RETRY_SECONDS = 0.25;

inline constexpr float COMPOSITION_LEFT_COLUMN_WIDTH_RATIO = 0.18f;

inline constexpr float COMPOSITION_RIGHT_COLUMN_WIDTH_RATIO = 0.20f;

// 애니메이션 clip 교체와 재생 길이
// 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Apply_SelectedSequenceToStage (clip에 Clip.strClipName 전달)
string ClipReplacementRole(const string& clip);

// 대표 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Apply_SelectedSequenceToStage (반환값을 bDeterministicHoldChain에 저장)
bool_t IsRoleAwareHoldReplacementChain(const vector<string>& Roles);

// 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Apply_SelectedSequenceToStage (iStageDurationMs에 Draft.durationMs 전달)
bool_t FitCompositionSequenceCutsToStage(
	const vector<uint32_t>& RequestedCutsMs,
	const vector<string>& Roles,
	const uint32_t iStageDurationMs,
	vector<uint32_t>& OutFittedCutsMs,
	string& Status);

// Boss Pattern 그래프 좌표와 Stage 연결
// 호출 위치 · ValtanActionWorkbench_Blueprint.cpp의 CValtanActionWorkbench::Render_BossPatternStageTopologyControls 내부 람다
bool_t BuildNextBossPatternStageIdentity(
	const Client::VALTAN_PATTERN_VIEW& Pattern, string& strOutStageId, string& strOutActionId);

// 호출 위치 · ValtanActionWorkbench_Blueprint.cpp의 CValtanActionWorkbench::Render_BossPatternPane (Path에 Graph.SelectedPath 전달)
bool PathContainsNode(const Client::ACTION_COMPOSITION_GRAPH_PATH& Path, const size_t iNode);

// 호출 위치 · ValtanActionWorkbench_Blueprint.cpp의 CValtanActionWorkbench::Render_BossPatternPane (Path에 Graph.SelectedPath 전달)
bool PathContainsEdge(const Client::ACTION_COMPOSITION_GRAPH_PATH& Path, const size_t iEdge);

// 대표 호출 위치 · ValtanActionWorkbench_Blueprint.cpp의 ValtanWorkbenchDetail::DrawEdgeArrow (반환값을 Tip에 저장)
ImVec2 GraphToScreen(
	const Client::ACTION_COMPOSITION_GRAPH_POINT& Point,
	const ImVec2& Origin,
	const float fPanX,
	const float fPanY,
	const float fZoom);

// 호출 위치 · ValtanActionWorkbench_Blueprint.cpp의 CValtanActionWorkbench::Render_BossPatternPane (Point에 ImGui::GetMousePos() 전달)
Client::ACTION_COMPOSITION_GRAPH_POINT ScreenToGraph(
	const ImVec2& Point, const ImVec2& Origin, const float fPanX, const float fPanY, const float fZoom);

// 호출 위치 · ValtanActionWorkbench_Blueprint.cpp의 CValtanActionWorkbench::Render_BossPatternPane
void DrawEdgeArrow(
	ImDrawList* const pDrawList,
	const vector<Client::ACTION_COMPOSITION_GRAPH_POINT>& Polyline,
	const ImVec2& Origin,
	const float fPanX,
	const float fPanY,
	const float fZoom,
	const ImU32 Color);

// 호출 위치 · ValtanActionWorkbench_Blueprint.cpp의 CValtanActionWorkbench::Render_BossPatternPane
bool_t MatchesBossPatternEdgeSource(
	const Client::ACTION_COMPOSITION_GRAPH_EDGE& Edge,
	const Client::ACTION_COMPOSITION_GRAPH_NODE& Source,
	const Client::VALTAN_PATTERN_VIEW& Pattern,
	const Client::VALTAN_STAGE_VIEW& Stage);

inline constexpr float BOSS_PATTERN_MIN_ZOOM = 0.35f;

inline constexpr float BOSS_PATTERN_MAX_ZOOM = 2.50f;

inline constexpr float BOSS_PATTERN_CANVAS_MIN_HEIGHT = 220.f;

// 저장된 cue와 편집 후보 비교
// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
bool_t SameSavedValtanEffectCue(
	const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& left, const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& right);

// Stage clock, 경계 탐색과 환경 occurrence 이동
// stage는 입력 Pattern 안의 주소이고 startMs/endMs는 선택 preview 경로 시작을 0으로 한 누적 ms다.
// Stage-local clock과 Pattern-global clock을 같이 보관해 이동 때 올바른 원점을 사용할 수 있게 한다.
struct STAGE_CLOCK final
{
	const VALTAN_STAGE_VIEW* stage = nullptr;
	uint32_t startMs = 0u;
	uint32_t endMs = 0u;
};

// NearestBoundary가 가장 가까운 단계의 시계, 트리거와 경계 시각(밀리초)을 함께 반환한다. 발탄 워크벤치는 이를 보조 행의 타이밍 편집에 쓴다.
struct ACTION_BOUNDARY final
{
	const STAGE_CLOCK* clock = nullptr;
	string trigger;
	uint32_t timeMs = 0u;
};

bool BuildStageClocks(
	const VALTAN_PATTERN_VIEW& pattern,
	VALTAN_PATTERN_PREVIEW_PATH path,
	vector<STAGE_CLOCK>& clocks,
	string& status);

const STAGE_CLOCK* FindContainingStage(
	const vector<STAGE_CLOCK>& clocks, uint32_t startMs, uint32_t endMs, bool requireEnd);

ACTION_BOUNDARY NearestBoundary(
	const vector<STAGE_CLOCK>& clocks,
	uint32_t requestedMs,
	const string& preferredTrigger,
	const string& preferredStage,
	bool preserveTrigger);

bool SameActionIdentity(const VALTAN_STAGE_ACTION_VIEW& left, const VALTAN_STAGE_ACTION_VIEW& right);

template <typename T, typename Setter>
bool MoveEnvironmentOccurrence(
	CBalanceTool& balance,
	const VALTAN_PATTERN_VIEW& pattern,
	const STAGE_CLOCK& source,
	const STAGE_CLOCK& target,
	const string& occurrenceId,
	uint32_t newStartMs,
	uint32_t newEndMs,
	const vector<T>& sourceRows,
	const vector<T>& targetRows,
	Setter setter,
	string& status);

// 사운드 반복 구간의 시간표 표시
template <class ResolveDuration>
bool ResolveValtanSoundTimelineSpan(
	const Client::VALTAN_PATTERN_SOUND_CUE& cue,
	const vector<Client::ACTION_PRESENTATION_CLIP_TIMING>& timings,
	const size_t clipIndex,
	const uint32_t stageDurationMs,
	const vector<string>& variants,
	ResolveDuration&& resolveDuration,
	uint32_t& startMs,
	uint32_t& endMs);

// 대표 호출 위치 · ValtanActionWorkbench_Preview.cpp의 CValtanActionWorkbench::Set_PlayheadMs
bool IsValtanServerPlaybackBusy(const Client::CValtanBossTool* boss);

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_Browser (text에 pPattern->strPatternId 전달)
bool ContainsInsensitive(const string_view text, const string_view query);

// 대표 호출 위치 · ValtanActionWorkbench_TimelineLayout.cpp의 CValtanActionWorkbench::Build_Timeline (반환값을 strTarget에 저장)
string BuildBranchTargetLabel(const Client::VALTAN_STAGE_BRANCH_VIEW& Branch);

// 대표 호출 위치 · ValtanActionWorkbench_TimelineLayout.cpp의 CValtanActionWorkbench::Build_Timeline (stageId에 Stage.strStageId 전달)
string BuildBranchStableId(const string& stageId, const string& outcome);

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_CompositionTransfer (Slots에 draft.animationSlots 전달)
string BuildNextCompositionSlotId(
	const string& patternId,
	const string& stageId,
	const vector<Client::CBalanceTool::ANIMATION_SLOT_EDIT>& Slots);

// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
string BuildEffectV2BindingStableId(
	const Client::EFFECT_V2_BINDING& Binding, const string_view strClipOccurrenceId = {});

// 반환 포인터는 Snapshot 내부 binding을 차용한다. Snapshot 소유권을 넘기거나 새 binding을 할당하지 않는다.
// 호출자가 snapshot을 보유한 동안만 사용하고 catalog 교체 뒤에는 stable ID로 다시 조회한다. 빈 clip ID는 기본 조회 조건이다.
// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionMove (strClipOccurrenceId에 Item.strEffectV2ClipOccurrenceId 전달)
const Client::EFFECT_V2_BINDING* ResolveEffectV2Binding(
	const Client::EFFECT_V2_CATALOG_SNAPSHOT& Snapshot,
	const string_view strStableId,
	const string_view strClipOccurrenceId = {});

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_Browser
string StageSequenceRoleLabel(const Client::VALTAN_STAGE_VIEW& Stage);

// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
string BuildNextCompositionEffectCueId(
	const Client::VALTAN_PATTERN_VIEW& pattern, const Client::VALTAN_STAGE_VIEW& stage);

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 ValtanWorkbenchDetail::ApplyStageClockPolicy
bool_t ComputeExactAnimationWallMs(const Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft, uint32_t& iOutWallMs);

// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
bool_t ApplyStageClockPolicy(
	Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft, const uint32_t iRequestedDurationMs, string& Status);

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Request_LaneAuthoring
bool_t InitializeDefaultValtanColliderBoxDraft(
	Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft,
	const vector<string>& DamageProfiles,
	const int32_t iRequestedDamageProfile,
	string& Status);

// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails
bool_t SameValtanColliderDraft(
	const Client::CBalanceTool::PATTERN_STAGE_EDIT& Left, const Client::CBalanceTool::PATTERN_STAGE_EDIT& Right);

// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
bool_t ValidateValtanEffectInvocationClock(
	Client::CAnimation_Tool* animation,
	const Client::VALTAN_STAGE_VIEW& stage,
	const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue,
	string& status);

// Details·timeline 등 여러 입력 경로가 같은 Stage 변경 검증을 사용하도록 모은 함수다.
// Pattern/Stage/Draft는 읽기 입력이고 포인터 owner의 API에 변경을 요청한다. bValidateOnly이면 검증만 한다.
// Sound·Effect·Shake의 연결 시각을 먼저 대조해 한 pane만 종속 검증을 생략하지 않게 한다.
// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_PastedPresentationBoxes
// pPatternShakes의 Cues 값을 입력으로 사용한다.
bool_t SetValtanStageDraftWithSoundDependencyAdmission(
	Client::CAnimation_Tool* const pAnimationTool,
	Client::CBalanceTool* const pBalanceTool,
	const Client::VALTAN_PATTERN_SHAKE_CUE_DOCUMENT* const pPatternShakes,
	const Client::VALTAN_PATTERN_VIEW& BaselinePattern,
	const Client::VALTAN_STAGE_VIEW& BaselineStage,
	const Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft,
	string& Status,
	const uint32_t iSourceActionId = 0u,
	const uint32_t iSourceSequenceIndex = 0u,
	const bool_t bValidateOnly = false);

// 대표 호출 위치 · ValtanActionWorkbench_Preview.cpp의 CValtanActionWorkbench::Render_Preview
const char* PreviewPathLabel(const Client::VALTAN_PATTERN_PREVIEW_PATH ePath);

// Clip 교체·Collider·타임라인은 같은 Stage 시간을 계산하므로 같은 단위와 경계 검사를 사용한다.
template <typename T> T SaturatingU32(const T value)
{
	return (std::min)(value, static_cast<T>((std::numeric_limits<uint32_t>::max)()));
}

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 ValtanWorkbenchDetail::ContainsInsensitive
string Lower(string value);

// 대표 호출 위치 · ValtanActionWorkbench_TimelineLayout.cpp의 CValtanActionWorkbench::Build_Timeline (반환값을 span에 저장)
uint32_t ResolveEffectDocumentSpanMs(const Client::EFFECT_DOCUMENT_DESC& Document);

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_CompositionTransfer
bool_t NormalizeAnimationSlotDraftClock(
	Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft, const bool_t bGrowStageToFit, string& Status);

// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionTrim
bool_t ResolveValtanColliderScheduleEndpoints(
	const Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft,
	uint32_t& iOutFirstMs,
	uint32_t& iOutLastMs,
	string& Status);

// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionMove
bool_t TranslateValtanColliderSchedule(
	Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft, const int64_t iRequestedDeltaMs, string& Status);

// 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionTrim
bool_t ResizeValtanColliderScheduleEndpoint(
	Client::CBalanceTool::PATTERN_STAGE_EDIT& Draft,
	const bool_t bResizeStart,
	const uint32_t iRequestedEndpointMs,
	string& Status);

// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Clear_EditableCollider
void CopyValtanColliderFields(
	const Client::CBalanceTool::PATTERN_STAGE_EDIT& source, Client::CBalanceTool::PATTERN_STAGE_EDIT& target);

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_TimelineGroupEdit
bool BuildValtanColliderPasteDraft(
	const Client::CBalanceTool::PATTERN_STAGE_EDIT& source,
	const uint32_t atMs,
	Client::CBalanceTool::PATTERN_STAGE_EDIT& target,
	string& status);

// 대표 호출 위치 · ValtanActionWorkbench_TimelineLayout.cpp의 CValtanActionWorkbench::Build_Timeline (반환값을 sourceSeek에 저장)
uint32_t ResolveEffectPlaybackOffsetMs(const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue);

// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionTrim (fixedPatternEndMs에 Item.iEndMs 전달)
bool_t MoveValtanEffectInvocation(
	Client::CAnimation_Tool* animation,
	Client::CBalanceTool* balance,
	const Client::VALTAN_PATTERN_VIEW& pattern,
	const Client::VALTAN_STAGE_VIEW& sourceStage,
	const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& current,
	const vector<Client::CValtanActionWorkbench::TIMELINE_ITEM>& items,
	const uint32_t patternStartMs,
	string& targetStageId,
	string& targetOccurrenceId,
	string& status,
	const optional<uint32_t> fixedPatternEndMs = std::nullopt);

constexpr float TIMELINE_LANE_LABEL_WIDTH = CompositionTimeline::LabelWidth;
constexpr float TIMELINE_CANVAS_END_PADDING_PX = 24.f;
/* 잘못된 행이나 참조 전용 행 때문에 ImGui 눈금 반복이 무제한 늘어나지 않도록 상한을 둔다.
	   편집 clock에 적용하는 10분 제한을 표시 눈금 계산에도 사용한다. */
constexpr uint32_t MAX_TIMELINE_RENDER_DURATION_MS = 600000u;

// ValtanActionWorkbench_TimelineLayout.cpp의 CValtanActionWorkbench::Build_Timeline에서 bResolved 필드에 값을 기록한다.
// ValtanActionWorkbench_TimelineLayout.cpp의 ValtanWorkbenchDetail::ResolveEffectV2TimelineEndMs에서 bResolved·bUnbounded 값을 읽는다.
struct EFFECT_V2_TIMELINE_SPAN final
{
	double fMilliseconds = 0.0;
	bool bResolved = true;
	bool bUnbounded = false;
};

// 대표 호출 위치 · ValtanActionWorkbench_TimelineLayout.cpp의 CValtanActionWorkbench::Build_Timeline (반환값을 span에 저장)
EFFECT_V2_TIMELINE_SPAN ResolveEffectV2ResourceSpanMs(
	const Client::EFFECT_V2_CATALOG_SNAPSHOT& snapshot,
	const Client::EFFECT_V2_BINDING& binding,
	const double clipStopMs = -1.0);
NS_END
