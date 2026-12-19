#pragma once

#include "Client_StdDefines.h"

// 패턴 한 장의 트랙·단계·배치, 자식 패턴과 선택 그룹을 소유한다.
#include "KoukuAnimationData.h"
#include "KoukuLogicData.h"
#include "KoukuSummonData.h"
#include "KoukuWorldData.h"
#include "KoukuPresentationData.h"
#include "Engine_Typedef.h"

NS_BEGIN(Client)

// 패턴 시작 기준 시각 ms와 절대 월드 위치 표본이다. 정렬과 중복 시간 검증 뒤 보간에 사용한다.
// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot에서 지역 선언에 쓰는 형식이다.
struct KOUKU_SAYDON_BOSS_MOTION_KEY final
{
	// KOUKU_SAYDON_BOSS_MOTION_KEY의 iTimeMs·Position 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_BOSS_MOTION_KEY&) const = default;
	uint32_t iTimeMs = 0u;
	array<double, 3u> Position{};
};

// 보스의 절대 월드 기준 위치와 방향이다. 애니메이션 자체의 수직 포즈와 구분한다.
// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot에서 지역 선언에 쓰고, KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Valid_BossMotionKeys에서 매개변수로 받는다.
struct KOUKU_SAYDON_BOSS_MOTION final
{
	// KOUKU_SAYDON_BOSS_MOTION의 iStartMs·iEndMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_BOSS_MOTION&) const = default;
	uint32_t iStartMs = 0u;
	uint32_t iEndMs = 1u;
	array<double, 3u> StartPosition{};
	array<double, 3u> EndPosition{};
	double fYawDegrees = 0.0;
	// 키가 없으면 시작점과 끝점 사이의 직선 이동을 사용한다. 키를 쓰면 절대 위치 표본을 2~512개 저장한다.
	vector<KOUKU_SAYDON_BOSS_MOTION_KEY> Keys;
};

// 부모 패턴에 배치한 자식 패턴 참조다. stable occurrence ID로 반복 배치들을 서로 구분한다.
// KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Build_CompositionTimeline에서 지역 선언에 쓰는 형식이다.
struct KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE final
{
	// KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE의 strOccurrenceId·strPatternId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE&) const = default;
	string strOccurrenceId;
	string strPatternId;
	uint32_t iStartMs = 0u;
	uint32_t iDurationMs = 1000u;
	Engine::bool_t bRepeat = false;
};

// 로컬 Parent 펼치기에서만 만드는 자식 시작 시점의 위치·방향 초기화다.
// 원래 자식/배치 ID와 시각을 값으로 소유하며 저장·Server 게시 대상이 아니다.
// KoukuSaydonCompositionDocument.cpp의 CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument에서 지역 선언에 쓰는 형식이다.
struct KOUKU_SAYDON_PREVIEW_CHILD_RESET final
{
	// KOUKU_SAYDON_PREVIEW_CHILD_RESET의 strEventId·iStartMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_PREVIEW_CHILD_RESET&) const = default;
	string strEventId;
	uint32_t iStartMs = 0u;
	Engine::bool_t bResetPosition = false;
	optional<double> YawDegrees;
};

// 저작 도구의 선택 묶음이다. 같은 Pattern의 stable occurrence ID만 소유하며 실행 기믹 그룹과 분리한다.
// KoukuSaydonActionWorkbench_Clipboard.cpp의 KoukuWorkbenchClipboard::Clone_TimelineSelectionGroups에서 지역 선언에 쓰는 형식이다.
struct KOUKU_SAYDON_COMPOSITION_TIMELINE_SELECTION_GROUP final
{
	// KOUKU_SAYDON_COMPOSITION_TIMELINE_SELECTION_GROUP의 strGroupId·OccurrenceIds 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_TIMELINE_SELECTION_GROUP&) const = default;
	string strGroupId;
	vector<string> OccurrenceIds;
};

// 편집할 패턴 한 개의 단계와 여러 타임라인 목록을 값으로 소유한다.
// ID는 저장 연결에 사용하고 vector 위치는 편집 중 바뀔 수 있으므로 영구 참조로 저장하지 않는다.
// KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Add_Stage에서 지역 선언에 쓰고, KoukuSaydonCompositionDocument.cpp의 Sample_KoukuSaydonBossMotion에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_PATTERN final
{
	// KOUKU_SAYDON_COMPOSITION_PATTERN의 strPatternId·strActorProfileId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_PATTERN&) const = default;
	string strPatternId;
	string strActorProfileId;
	string strGateId = "GATE1";
	string strTargetBossPlacementId;
	// 패턴 자체의 폴더 위치다. 번들 소속은 별도의 Members가 관리한다.
	string strFolderId;
	string strDisplayName;
	string strAuthoringStatus;
	string strCategory;
	uint32_t iNextStageOrdinal = 1u;
	uint32_t iNextAnimationOrdinal = 1u;
	uint32_t iNextLogicOccurrenceOrdinal = 1u;
	uint32_t iNextSummonOccurrenceOrdinal = 1u;
	uint32_t iNextWorldOccurrenceOrdinal = 1u;
	uint32_t iNextSceneProfileOccurrenceOrdinal = 1u;
	uint32_t iNextPresentationOccurrenceOrdinal = 1u;
	uint32_t iNextPatternOccurrenceOrdinal = 1u;
	// 삭제한 선택 그룹 ID를 다시 발급하지 않는 저작 watermark다. runtime 확장에는 전달하지 않는다.
	uint32_t iNextTimelineSelectionGroupOrdinal = 1u;
	vector<KOUKU_SAYDON_COMPOSITION_TIMELINE_SELECTION_GROUP> TimelineSelectionGroups;
	// 0이면 기존 문서처럼 단계 길이의 합을 패턴 길이로 사용한다.
	uint32_t iDurationMs = 0u;
	vector<KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE> PatternOccurrences;
	// Server가 실행하는 자식 시퀀스다. 앞부분을 한 번 실행한 뒤 지정한 자식부터 끝까지 반복한다.
	string strLoopStartPatternOccurrenceId;
	Engine::bool_t bPlayChildrenSequentially = false;
	// 입장 시퀀스용이다. 재생이 끝나면 F1과 같은 Server 관문 입장을 요청한다.
	Engine::bool_t bEnterCombatOnFinish = false;
	Engine::bool_t bResetBossToSpawn = false;
	optional<double> ResetBossYawDegrees;
	optional<KOUKU_SAYDON_BOSS_MOTION> BossMotion;
	double fAnimationRootVerticalScale = 1.0;
	double fAnimationRootHorizontalScale = 1.0;
	vector<KOUKU_SAYDON_COMPOSITION_STAGE> Stages;
	// 실행 스냅샷에서만 사용한다. Try_ResolveAnimationBlendWindows가 Logic 정의와 배치에서 계산하며 Serialize는 저장하지 않는다.
	vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> AnimationBlendWindows;
	// 로컬 미리보기 스냅샷의 자식 경계다. Serialize/Parse는 이 목록을 저장하거나 읽지 않는다.
	vector<KOUKU_SAYDON_PREVIEW_CHILD_RESET> PreviewChildResets;
	vector<KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE> LogicOccurrences;
	vector<KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE> SummonOccurrences;
	vector<KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE> WorldOccurrences;
	vector<KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE> SceneProfileOccurrences;
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE> PresentationOccurrences;
	// 잘못된 패턴도 편집 목록에서 확인할 수 있고 무관한 저장 때문에 사라지지 않게 한다.
	// 편집기의 오류 상태와 보존한 JSON이다. Serialize는 오류 행의 보존 JSON을 다시 기록한다.
	string strLoadError;
	string strPreservedJson;
};

// 시간 구간 밖에서는 시작점이나 끝점을 유지한다. false이면 출력 위치와 방향을 변경하지 않는다.
// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_BundlePreview
bool Sample_KoukuSaydonBossMotion(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	double patternTimeMs,
	array<double, 3u>& outPosition,
	double& outYawDegrees) noexcept;
NS_END
