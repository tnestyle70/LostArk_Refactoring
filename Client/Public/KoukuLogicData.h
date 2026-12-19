#pragma once

#include "Client_StdDefines.h"

// Logic의 재사용 정의와 타임라인 배치, 결과 연결 규칙을 함께 둔다.
#include "Gameplay/AttackHitTemplate.h"
#include "Engine_Typedef.h"

NS_BEGIN(Client)

// DURATION의 판정 종류와 RESULT의 결과 종류는 Server가 소비하는 문자열 계약이다.
// 이름만 만든 정의는 종류를 비워 둘 수 있으며 완성된 실행 정의와 구분해 DRAFT로 편집한다.
inline constexpr array<const Engine::char_t*, 20u> KOUKU_SAYDON_JUDGEMENT_KINDS = {
	"CARD_DICE_BIND",     "ROULETTE_CARD_MATCH",      "GAZE_REAL_BOSS",
	"POSE_INPUT",         "STAGGER_WINDOW",           "COUNTER_WINDOW",
	"AREA_OVERLAP",       "OBJECT_OVERLAP",           "EXTERNAL_SIGNAL",
	"ATTACHMENT_HOLD",    "PATTERN_COMPLETION_COUNT", "SHOWTIME_PLAYER_TARGETS",
	"BOSS_TRACK_TARGET",  "CROSS_DIRECTION_CLONES",   "PURSUIT_PROJECTILES",
	"BINGO_BOARD",        "INVULNERABILITY_ZONE",     "BINGO_COMPLETED_LINES",
	"BOSS_RANDOM_TARGET", "BOSS_DAMAGE_REDUCTION"};
inline constexpr array<const Engine::char_t*, 15u> KOUKU_SAYDON_OUTCOME_KINDS = {
	"INSTANT_DEATH",
	"MAX_HP_PERCENT_DAMAGE",
	"FIXED_DAMAGE",
	"MADNESS_GAUGE_ADD_PERCENT",
	"CLOWN_TRANSFORM",
	"FEAR",
	"FOLLOWUP_PATTERN",
	"PLAY_WORLD_OBJECT_MOTION",
	"PLAY_CONTACT_WORLD_OBJECT_MOTION",
	"COMPLETE_LOGIC_WINDOW",
	"CAPTURE_PLAYER",
	"GRAB_TO_WORLD_OBJECT",
	"MARIO_ENTER",
	"PLAYER_INVULNERABILITY",
	"RAID_WIPE"};
inline constexpr array<const Engine::char_t*, 4u> KOUKU_SAYDON_CARD_SYMBOLS = {"HEART", "SPADE", "CLUB", "DIAMOND"};
inline constexpr size_t KOUKU_SAYDON_MAX_OUTCOMES_PER_SLOT = 4u;
inline constexpr uint32_t KOUKU_SAYDON_DANCE_POSE_COUNT = 4u;

enum class KOUKU_SAYDON_OUTCOME_SLOT : uint8_t
{
	SUCCESS,
	FAIL,
	TIMEOUT,
};

// 판정 창이 끝나는 시점에 결과를 정하는 종류를 구분한다. 결과 슬롯별 허용 여부는 아래 함수가 별도로 판단한다.
inline Engine::bool_t Kouku_IsEndTickJudgement(const string_view judgementKind)
{
	return judgementKind == "ROULETTE_CARD_MATCH" || judgementKind == "GAZE_REAL_BOSS" ||
		   judgementKind == "AREA_OVERLAP";
}
// Workbench의 결과 연결과 문서 검증이 공유하는 허용 규칙이다. 주어진 판정 종류와 결과 슬롯만 읽는다.
// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape (gazeDuringWindow에 owner.Judgement.bGazeDuringWindow 전달)
inline Engine::bool_t Kouku_IsOutcomeSlotAllowed(
	const string_view judgementKind,
	const KOUKU_SAYDON_OUTCOME_SLOT slot,
	const Engine::bool_t gazeDuringWindow = false)
{
	if (judgementKind == "GAZE_REAL_BOSS" && gazeDuringWindow)
	{
		return slot == KOUKU_SAYDON_OUTCOME_SLOT::FAIL;
	}
	// 예외 1. 카드 주사위·붙잡기·쇼타임 선택·추적/무작위 대상·분신·추적 탄환·빙고·무적 영역·보스 피해 감소는 이 함수의
	// 결과 슬롯을 만들지 않는다.
	// 예외 2. 종류 중 하나라도 매치되면 즉시 false다. 아래 SUCCESS/FAIL/TIMEOUT 규칙은 이 목록에 속하지
	// 않는 판정에만 적용한다.
	if (judgementKind == "CARD_DICE_BIND" || judgementKind == "ATTACHMENT_HOLD" ||
		judgementKind == "SHOWTIME_PLAYER_TARGETS" || judgementKind == "BOSS_TRACK_TARGET" ||
		judgementKind == "BOSS_RANDOM_TARGET" || judgementKind == "CROSS_DIRECTION_CLONES" ||
		judgementKind == "PURSUIT_PROJECTILES" || judgementKind == "BINGO_BOARD" ||
		judgementKind == "INVULNERABILITY_ZONE" || judgementKind == "BOSS_DAMAGE_REDUCTION")
	{
		return false;
	}
	if (judgementKind == "PATTERN_COMPLETION_COUNT")
	{
		return slot == KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS;
	}
	if (KOUKU_SAYDON_OUTCOME_SLOT::TIMEOUT == slot)
	{
		return judgementKind != "GAZE_REAL_BOSS" && judgementKind != "OBJECT_CONTACT";
	}
	// 판단 1. 구간 중 시선 판정은 FAIL만, 종료 판정이나 접촉 판정은 각 종류가 실제로 낼 수 있는 결과만 연결한다.
	if (KOUKU_SAYDON_OUTCOME_SLOT::FAIL == slot)
	{
		return judgementKind != "STAGGER_WINDOW" && judgementKind != "COUNTER_WINDOW" &&
			   judgementKind != "ENTER_AREA" && judgementKind != "OBJECT_CONTACT" && judgementKind != "EXTERNAL_SIGNAL";
	}
	return true;
}

// 접촉한 World occurrence에 어떤 motion을 실행할지 연결한다. 실제 대상은 stable ID로 다시 찾는다.
// KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicContactMotionValues에서 참조하는 자료형이다.
struct KOUKU_SAYDON_CONTACT_MOTION final
{
	// KOUKU_SAYDON_CONTACT_MOTION의 strTargetWorldOccurrenceId·strMotionInstanceId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_CONTACT_MOTION&) const = default;
	string strTargetWorldOccurrenceId;
	string strMotionInstanceId;
};

// BossCompositionDocumentContractTests.cpp의 Verify_KoukuBingoFields에서 지역 선언에 쓰는 형식이다.
struct KOUKU_LOGIC_BINGO final
{
	// KOUKU_LOGIC_BINGO의 strBingoActiveMode·iBingoFirstBombDelayMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_BINGO&) const = default;
	// BINGO_BOARD 정책은 occurrence들이 공유한다. WINDOW 모드는 각 배치 상자의 시간 구간을 사용한다.
	string strBingoActiveMode = "ENCOUNTER";
	uint32_t iBingoFirstBombDelayMs = 30000u;
	uint32_t iBingoBombIntervalMs = 20000u;
	uint32_t iBingoBombMarkMs = 6000u;
	uint32_t iBingoBombDropDelayMs = 2000u;
	uint32_t iBingoBombFuseMs = 4000u;
	uint32_t iBingoInitialMarkedCells = 2u;
};

// BossCompositionDocumentContractTests.cpp의 Verify_KoukuLogicFieldGroups에서 지역 선언에 쓰는 형식이다.
struct KOUKU_LOGIC_BOMB final
{
	// KOUKU_LOGIC_BOMB의 strBombPresentationOccurrenceId·strBombExplosionPresentationOccurrenceId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_BOMB&) const = default;
	// 선택적인 회전 폭탄 시험에서 참조하는 배치 ID다. 해당 배치는 계속 편집 가능한 템플릿으로 남는다.
	string strBombPresentationOccurrenceId;
	string strBombExplosionPresentationOccurrenceId;
	string strBombSectorPresentationOccurrenceId;
	double fBombSectorRadiusM = 0.0;
	double fBombSectorHalfAngleDegrees = 0.0;
};

// BossCompositionDocumentContractTests.cpp의 Verify_KoukuLogicFieldGroups에서 지역 선언에 쓰는 형식이다.
struct KOUKU_LOGIC_RANDOM_VOLLEY final
{
	// KOUKU_LOGIC_RANDOM_VOLLEY의 RandomVolleyHits·RandomVolleyOccurrenceSets 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_RANDOM_VOLLEY&) const = default;
	vector<vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>> RandomVolleyHits;
	// 완전한 이펙트 묶음을 순서대로 저장한다. Server는 아레나 생성 간격마다 한 묶음씩 순환한다.
	vector<vector<string>> RandomVolleyOccurrenceSets;
	uint32_t iRandomSpawnIntervalMs = 0u;
	double fRandomArenaRadiusM = 0.0;
	double fRandomArenaHeightToleranceM = 0.0;
	string strRandomAnchorKind = "BOSS_SPAWN";
	double fRandomScaleMin = 1.0, fRandomScaleMax = 1.0;
};

// BossCompositionDocumentContractTests.cpp의 Verify_KoukuLogicFieldGroups에서 지역 선언에 쓰는 형식이다.
struct KOUKU_LOGIC_AIRBORNE final
{
	// KOUKU_LOGIC_AIRBORNE의 strAirbornePhase·strAirborneTargetPositionPolicy 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_AIRBORNE&) const = default;
	string strAirbornePhase;
	string strAirborneTargetPositionPolicy = "APPEAR";
	double fAirborneHeightM = 0.0;
	uint32_t iAirborneDurationMs = 0u;
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 SelectedFlight 멤버로 함께 보관하는 상태다. strSelectedEffectGroupId, iSelectedFlightMs 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_SELECTED_FLIGHT final
{
	// KOUKU_LOGIC_SELECTED_FLIGHT의 strSelectedEffectGroupId·iSelectedFlightMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_SELECTED_FLIGHT&) const = default;
	string strSelectedEffectGroupId;
	uint32_t iSelectedFlightMs = 0u;
	double fSelectedFlightArcHeightM = 0.0;
	array<double, 3u> SelectedFlightSourceOffset{0.0, 0.0, 0.0};
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 Soldiers 멤버로 함께 보관하는 상태다. SoldierCounts, iSoldierMaxHp 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_SOLDIERS final
{
	// KOUKU_LOGIC_SOLDIERS의 SoldierCounts·iSoldierMaxHp 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_SOLDIERS&) const = default;
	// CARD_RAIN_SOLDIERS의 기본값은 클럽, 하트, 다이아몬드 병사 생성 수를 유지한다.
	array<uint32_t, 3u> SoldierCounts{1u, 1u, 1u};
	// 0이면 몬스터 프로필 값을 사용한다. 카드 비 병사에만 별도 값을 적용한다.
	uint32_t iSoldierMaxHp = 0u, iSoldierDamage = 0u;
	double fSpawnRadiusMinM = 3.0, fSpawnRadiusMaxM = 6.0;
};

// BossCompositionDocumentContractTests.cpp의 Verify_KoukuLogicFieldGroups에서 지역 선언에 쓰는 형식이다.
struct KOUKU_LOGIC_PUSH final
{
	// KOUKU_LOGIC_PUSH의 fPushRangeM·fPushHeightM 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_PUSH&) const = default;
	double fPushRangeM = 0.0;
	double fPushHeightM = 0.0;
	string strPushDirection = "AWAY_FROM_BOSS";
	uint32_t iPushMs = 0u;
	Engine::bool_t bForcePush = false;
	Engine::bool_t bPushCanLeaveArena = false;
	Engine::bool_t bPushBallistic = false;
	double fPushYawOffsetDegrees = 0.0;
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 Pursuit 멤버로 함께 보관하는 상태다. PursuitVisualIds, PursuitCardSymbols 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_PURSUIT final
{
	// KOUKU_LOGIC_PURSUIT의 PursuitVisualIds·PursuitCardSymbols 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_PURSUIT&) const = default;
	// 이펙트 리소스 ID다. 투사체의 이동, 접촉과 수명은 Server가 결정한다.
	vector<string> PursuitVisualIds;
	vector<string>
		PursuitCardSymbols; // 선택적인 표시 슬롯의 카드 문양이다. 문양이 맞는 플레이어는 해당 카드 피해에서 제외된다.
	string strContactVisualId;
	double fPursuitMaxDistanceM = 0.0; // 0이면 별도 거리 제한 없이 수명이나 접촉으로 이동을 끝낸다.
	double fPursuitSpeedMps = 0.0, fContactRadiusM = 0.0, fSpawnRadiusM = 0.0;
	uint32_t iPursuitLifetimeMs = 0u, iCountPerWave = 0u;
	Engine::bool_t bPursuitHoming = false;
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 Contact 멤버로 함께 보관하는 상태다. strColliderDamageContactRole, bRearmOnExit 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_CONTACT final
{
	// KOUKU_LOGIC_CONTACT의 strColliderDamageContactRole·bRearmOnExit 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_CONTACT&) const = default;
	// Collider의 피해와 넉백 접촉 기본값을 구분하는 저작용 역할이다.
	string strColliderDamageContactRole;
	Engine::bool_t bRearmOnExit = false;
	Engine::bool_t bRepeatAfterKnockback = false;
	uint32_t iRepeatIntervalMs = 0u;
	string strContactGroupId;
	uint32_t iContactPriority = 0u;
	vector<KOUKU_SAYDON_CONTACT_MOTION> ContactMotions;
	string strContactTargetWorldOccurrenceId;
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 Tracking 멤버로 함께 보관하는 상태다. strFixedSelectionGroupId, strTrackingPresentationOccurrenceId 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_TRACKING final
{
	// KOUKU_LOGIC_TRACKING의 strFixedSelectionGroupId·strTrackingPresentationOccurrenceId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_TRACKING&) const = default;
	string strFixedSelectionGroupId;
	string strTrackingPresentationOccurrenceId;
	uint32_t iSpawnIntervalMs = 0u;
	double fFollowSpeedScale = 0.0;
	vector<LostArk::Shared::ATTACK_HIT_TEMPLATE> FixedHits, TrackingHits, ProjectileHits;
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 Clones 멤버로 함께 보관하는 상태다. DirectionPatternIds, strCloneEndStageId 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_CLONES final
{
	// KOUKU_LOGIC_CLONES의 DirectionPatternIds·strCloneEndStageId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_CLONES&) const = default;
	// 앞, 뒤, 왼쪽, 오른쪽 순서의 패턴 후보다. 실제 방향 선택은 Server가 한다.
	vector<string> DirectionPatternIds;
	string strCloneEndStageId;
	string strClonePatternId;
	vector<uint32_t> ClockHours;
	double fFaceCenterYawOffsetDegrees = 0.0;
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 PatternCompletion 멤버로 함께 보관하는 상태다. strSummonOccurrenceId, PatternIds 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_PATTERN_COMPLETION final
{
	// KOUKU_LOGIC_PATTERN_COMPLETION의 strSummonOccurrenceId·PatternIds 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_PATTERN_COMPLETION&) const = default;
	string strSummonOccurrenceId;
	vector<string> PatternIds;
	uint32_t iCompletionCount = 0u;
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 Region 멤버로 함께 보관하는 상태다. iSectorCount, SectorSymbols 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_REGION final
{
	// KOUKU_LOGIC_REGION의 iSectorCount·SectorSymbols 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_REGION&) const = default;
	uint32_t iSectorCount = 0u;
	vector<string> SectorSymbols;
	vector<string> RegionIds;
	double fCenterX = 0.0;
	double fCenterZ = 0.0;
	double fOuterRadiusM = 0.0;
	string strWorldSequenceInstanceId;
	double fHalfAngleDegrees = 0.0;
	double fMaxDistanceM = 0.0;
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 Judgement 멤버로 함께 보관하는 상태다. bGazeDuringWindow, iPoseIndex 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_JUDGEMENT final
{
	// KOUKU_LOGIC_JUDGEMENT의 bGazeDuringWindow·iPoseIndex 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_JUDGEMENT&) const = default;
	Engine::bool_t bGazeDuringWindow = false;
	uint32_t iPoseIndex = 0u;
	uint32_t iThreshold = 0u;
	double fShieldArcDegrees = 0.0;
	Engine::bool_t bEndsPatternOnSuccess = false;
	double fNormalYawOffsetDegrees = 0.0;
	string strInsideOutcome = "SUCCESS";
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 Outcome 멤버로 함께 보관하는 상태다. iPercent, iDamageAmount 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_OUTCOME final
{
	// KOUKU_LOGIC_OUTCOME의 iPercent·iDamageAmount 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_OUTCOME&) const = default;
	uint32_t iPercent = 0u;
	uint32_t iDamageAmount = 0u; // FIXED_DAMAGE의 HP 값이다. 최대 HP에 대한 비율과 구분한다.
	uint32_t iDurationMs = 0u;
	string strFollowupPatternId;
	uint32_t iMarioEntryStage = 0u; // MARIO_ENTER에서만 사용한다. 0이면 현재 방의 진행 횟수를 따른다.
	string strSceneProfileId;
	string strEffectResourceId;
	string strLightResourceId;
	string strSoundResourceId; // FEAR에서 선택적으로 재생하는 SOUND다. iEffectDelayMs 이후 시작한다.
	uint32_t iEffectDelayMs = 0u;
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 Attachment 멤버로 함께 보관하는 상태다. strAttachmentSlot, GripLocalOffset 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_ATTACHMENT final
{
	// KOUKU_LOGIC_ATTACHMENT의 strAttachmentSlot·GripLocalOffset 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_ATTACHMENT&) const = default;
	string strAttachmentSlot;
	// 소유자의 전방, 위쪽, 오른쪽 기준으로 기록한 m 단위 오프셋이다.
	array<double, 3u> GripLocalOffset{};
	string strTargetWorldInstanceId;
	string strMotionInstanceId;
	double fTargetRadiusM = 0.0;
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 PlayerEffects 멤버로 함께 보관하는 상태다. PlayerEntryEffectOccurrenceIds, iCountPerPlayer 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_PLAYER_EFFECTS final
{
	// KOUKU_LOGIC_PLAYER_EFFECTS의 PlayerEntryEffectOccurrenceIds·iCountPerPlayer 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_PLAYER_EFFECTS&) const = default;
	// 같은 패턴의 MAP 이펙트 ID를 순서대로 저장한다. 게시 단계에서 해당 배치의 위치를 해석한다.
	vector<string> PlayerEntryEffectOccurrenceIds;
	uint32_t iCountPerPlayer = 0u;
	double fPlayerEffectRadiusM = 0.0;
	uint32_t iEffectLifetimeMs = 0u;
	uint32_t iArenaRandomCount = 0u;
	double fArenaRandomRadiusM = 0.0;
	double fArenaHeightToleranceM = 0.0;
	double fArenaMinimumSpacingM = 0.0;
	Engine::bool_t bRandomPlayerOnly = false;
};

// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION가 BossMovement 멤버로 함께 보관하는 상태다. fBossChargeDistanceM, fChargeYawOffsetDegrees 값은 이 멤버에 속한다.
struct KOUKU_LOGIC_BOSS_MOVEMENT final
{
	// KOUKU_LOGIC_BOSS_MOVEMENT의 fBossChargeDistanceM·fChargeYawOffsetDegrees 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_LOGIC_BOSS_MOVEMENT&) const = default;
	double fBossChargeDistanceM = 0.0;
	double fChargeYawOffsetDegrees = 0.0;
	string strHudMode;
	array<double, 3> TeleportPosition{};
	vector<string> TargetWorldOccurrenceIds;
	string strTargetLogicOccurrenceId;
};

// 문서가 소유하는 재사용 Logic 정의다. ID, 이름과 타입을 먼저 만들고 종류별 값을 나중에 채울 수 있다.
// 배치 시간과 결과 연결은 occurrence가 소유한다. 이 정의를 수정하면 해당 ID를 참조하는 배치들이 공유한다.
// RaidArenaControls.cpp의 CKoukuArenaDebugPanel::Render_Sight에서 지역 선언에 쓰고, KoukuLogicData.h의 Kouku_LogicOwnsOutcomes에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION final
{
	// KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION의 strLogicId·strDisplayName 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION&) const = default;
	string strLogicId;
	string strDisplayName;
	string strLogicType;
	// DURATION 정의의 값이다. strJudgementKind에 해당하는 필드만 해석한다.
	string strJudgementKind;
	// RESULT 정의의 값이다. strOutcomeKind에 따라 피해, 상태 변화 또는 후속 동작에 사용한다.
	string strOutcomeKind;
	// TRIGGER 정의의 값이다. 게시 단계에서 Server의 기믹 cue로 변환한다.
	string strTriggerKind;
	// 자동 배치 정의의 원본 카탈로그 ID다. 배치별 연결은 독립 저장하고 Resources에는 원본만 표시한다.
	string strSourceLogicId;

	KOUKU_LOGIC_BINGO Bingo;
	KOUKU_LOGIC_BOMB Bomb;
	KOUKU_LOGIC_RANDOM_VOLLEY RandomVolley;
	KOUKU_LOGIC_AIRBORNE Airborne;
	KOUKU_LOGIC_SELECTED_FLIGHT SelectedFlight;
	KOUKU_LOGIC_SOLDIERS Soldiers;
	KOUKU_LOGIC_PUSH Push;
	KOUKU_LOGIC_PURSUIT Pursuit;
	KOUKU_LOGIC_CONTACT Contact;
	KOUKU_LOGIC_TRACKING Tracking;
	KOUKU_LOGIC_CLONES Clones;
	KOUKU_LOGIC_PATTERN_COMPLETION PatternCompletion;
	KOUKU_LOGIC_REGION Region;
	KOUKU_LOGIC_JUDGEMENT Judgement;
	KOUKU_LOGIC_OUTCOME Outcome;
	KOUKU_LOGIC_ATTACHMENT Attachment;
	KOUKU_LOGIC_PLAYER_EFFECTS PlayerEffects;
	KOUKU_LOGIC_BOSS_MOVEMENT BossMovement;
};

// 문서 검증·저장·Preview가 같은 추적 정책 소유자를 판별한다. 값의 유효성은 별도 검증한다.
// CARD_DICE_BIND의 값 없는 구형 정의는 속박만 유지하고, 명시한 카드 목록이 있을 때만 발사를 소유한다.
// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape
inline Engine::bool_t Kouku_LogicHasPursuitPolicy(const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic)
{
	return (logic.strLogicType == "DURATION" &&
			(logic.strJudgementKind == "PURSUIT_PROJECTILES" ||
			 (logic.strJudgementKind == "CARD_DICE_BIND" && !logic.Pursuit.PursuitVisualIds.empty()))) ||
		   (logic.strLogicType == "TRIGGER" && logic.strTriggerKind == "PURSUIT_PROJECTILES");
}

// Workbench와 Validate_Shape가 결과 연결을 소유할 수 있는 Logic 종류인지 확인한다.
// 결과 슬롯이 없는 지속 정책은 제외하고 구간 판정 및 접촉 trigger의 연결만 허용한다.
// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape
inline Engine::bool_t Kouku_LogicOwnsOutcomes(const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic)
{
	return (logic.strLogicType == "DURATION" && logic.strJudgementKind != "CARD_DICE_BIND" &&
			logic.strJudgementKind != "ATTACHMENT_HOLD" && logic.strJudgementKind != "SHOWTIME_PLAYER_TARGETS" &&
			logic.strJudgementKind != "BOSS_TRACK_TARGET" && logic.strJudgementKind != "BOSS_RANDOM_TARGET" &&
			logic.strJudgementKind != "CROSS_DIRECTION_CLONES" && logic.strJudgementKind != "PURSUIT_PROJECTILES" &&
			logic.strJudgementKind != "BINGO_BOARD" && logic.strJudgementKind != "INVULNERABILITY_ZONE" &&
			logic.strJudgementKind != "BOSS_DAMAGE_REDUCTION") ||
		   (logic.strLogicType == "TRIGGER" &&
			(logic.strTriggerKind == "ENTER_AREA" || logic.strTriggerKind == "OBJECT_CONTACT"));
}
// Workbench의 콜라이더 연결 UI와 문서 검증이 같은 규칙을 사용한다.
// 자체 정책으로 동작하는 종류는 제외하며, 결과 연결 허용 여부와는 서로 다른 조건이다.
// 대표 호출 위치 · KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Shape
inline Engine::bool_t Kouku_LogicAcceptsColliders(const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic)
{
	return (logic.strLogicType == "DURATION" && logic.strJudgementKind != "CARD_DICE_BIND" &&
			logic.strJudgementKind != "PATTERN_COMPLETION_COUNT" && logic.strJudgementKind != "EXTERNAL_SIGNAL" &&
			logic.strJudgementKind != "COUNTER_WINDOW" && logic.strJudgementKind != "ATTACHMENT_HOLD" &&
			logic.strJudgementKind != "SHOWTIME_PLAYER_TARGETS" && logic.strJudgementKind != "BOSS_TRACK_TARGET" &&
			logic.strJudgementKind != "BOSS_RANDOM_TARGET" && logic.strJudgementKind != "CROSS_DIRECTION_CLONES" &&
			logic.strJudgementKind != "PURSUIT_PROJECTILES" && logic.strJudgementKind != "BINGO_BOARD") ||
		   (logic.strLogicType == "TRIGGER" &&
			(logic.strTriggerKind == "ENTER_AREA" || logic.strTriggerKind == "OBJECT_CONTACT"));
}
// 결과 연결 검사가 사용할 종류 문자열을 입력 정의에서 차용한다. 입력 Logic보다 오래 보관하지 않는다.
// 직접 호출 · CKoukuSaydonActionWorkbench::Render_LogicOutcomeSlots(KoukuSaydonActionWorkbench_Logic.cpp)
inline const string& Kouku_LogicOutcomeKind(const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic)
{
	return logic.strLogicType == "TRIGGER" ? logic.strTriggerKind : logic.strJudgementKind;
}

// 시퀀스의 플레이어 슬롯과 도착 월드 위치를 기록한다. 클라이언트에서 즉시 플레이어를 이동시키는 명령은 아니다.
// KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Append_LogicBox에서 지역 선언에 쓰는 형식이다.
struct KOUKU_SAYDON_ROOM_PLAYER_ARRIVAL final
{
	// KOUKU_SAYDON_ROOM_PLAYER_ARRIVAL의 iPlayerSlot·Position 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_ROOM_PLAYER_ARRIVAL&) const = default;
	uint32_t iPlayerSlot = 0u;
	array<double, 3> Position{};
};

// 타임라인에 배치한 Logic 하나다. 시간 구간은 패턴 시작 기준이므로 여러 단계와 반복 클립에 걸칠 수 있다.
// KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::Random_TargetWindow에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Helpers.cpp의 KoukuWorkbenchDetail::Find_LogicBox에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE final
{
	// 편집기가 슬롯에 해당하는 ID 목록을 직접 수정하도록 차용한다. occurrence의 수명과 컨테이너 변경에 유의한다.
	vector<string>& Outcomes(const KOUKU_SAYDON_OUTCOME_SLOT slot)
	{
		return KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS == slot
				   ? OnSuccessLogicIds
				   : (KOUKU_SAYDON_OUTCOME_SLOT::FAIL == slot ? OnFailLogicIds : OnTimeoutLogicIds);
	}
	// 검증과 표시에서 같은 슬롯 선택 규칙으로 읽기 전용 목록을 차용한다.
	const vector<string>& Outcomes(const KOUKU_SAYDON_OUTCOME_SLOT slot) const
	{
		return KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS == slot
				   ? OnSuccessLogicIds
				   : (KOUKU_SAYDON_OUTCOME_SLOT::FAIL == slot ? OnFailLogicIds : OnTimeoutLogicIds);
	}

	// KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE의 strOccurrenceId·strLogicId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE&) const = default;
	string strOccurrenceId;
	string strLogicId;
	Engine::bool_t bEnabled = true;
	// 확장된 실행 문서에서 종료 시 취소가 필요한지 계산한 값이다. 저작 문서에는 저장하지 않는다.
	Engine::bool_t bCancelAtEnd = false;
	uint32_t iStartMs = 0u;
	uint32_t iDurationMs = 0u;
	// 배치가 결과 연결을 소유한다. 각 슬롯의 RESULT Logic ID는 최대 네 개이며 목록 순서로 적용한다.
	// 같은 정의를 재사용해도 성공, 실패, 시간 만료의 연결은 배치마다 다를 수 있다.
	vector<string> OnSuccessLogicIds;
	vector<string> OnFailLogicIds;
	vector<string> OnTimeoutLogicIds;
	// 시퀀스에서 요청하는 플레이어 배치다. 실제 적용은 현재 Server 방의 승인을 거친다.
	optional<KOUKU_SAYDON_ROOM_PLAYER_ARRIVAL> RoomPlayerArrival;
	// ENTER_AREA 포획이 유지될 기한을 같은 패턴의 ATTACHMENT_HOLD occurrence로 연결한다.
	string strHoldLogicOccurrenceId;
};

// DURATION은 구간 판정, TRIGGER는 지정한 시점의 기믹 동작, RESULT는 연결된 판정 결과를 표현한다.
inline constexpr array<const Engine::char_t*, 3u> KOUKU_SAYDON_LOGIC_TYPES = {"DURATION", "TRIGGER", "RESULT"};
NS_END
