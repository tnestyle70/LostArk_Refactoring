#pragma once

#include "Server_Defines.h"
#include "ValtanBrain.h"
#include "BossCombatRuntime.h"

// 발탄 Brain이 한 패턴을 평가할 때 사용하는 서버 전용 계산이다.
NS_BEGIN(LostArk::Server::ValtanPattern)

inline constexpr float RADIANS_TO_DEGREES = 57.2957795f;
inline constexpr float DEGREES_TO_RADIANS = 0.0174532925f;
inline constexpr float MILLISECONDS_TO_SECONDS = 0.001f;
inline constexpr uint32_t SERVER_TICK_HZ = 30u;
inline constexpr uint64_t MILLISECONDS_PER_SECOND = 1000u;
inline constexpr uint8_t MAX_PATTERN_FOLLOWUP_DEPTH = 32u;
inline constexpr float PATH_POINT_STOP_DISTANCE = 0.1f;
inline constexpr uint32_t LEAP_TAKEOFF_STAGE_INDEX = 0u;

// 사용처 · CValtanBrain::Update(ValtanBrain.cpp)
struct VALTAN_PATTERN_SELECTION_RESULT final
{
	const BOSS_PATTERN_DEFINITION* pPattern = nullptr;
	VALTAN_DECISION_TRACE Trace;
};

// 발탄 공격 판정 기준점의 월드 XZ와 yaw(도)를 함께 넘겨 회전된 타격 영역을 계산한다.
struct PATTERN_HIT_TRANSFORM final
{
	float fPositionX = 0.f;
	float fPositionZ = 0.f;
	float fYawDegrees = 0.f;
};

// 패턴 시계와 기믹 실행 기록
bool Is_LeapPattern(const BOSS_PATTERN_DEFINITION& pattern);
bool Is_PortalMotion(const BOSS_PATTERN_STAGE_MOTION_KIND kind);
uint32_t NextServerTickSkippingReservedZero(const uint32_t serverTick);
uint32_t NextBossCombatRevision(const uint32_t revision) noexcept;
void SetPatternBossResponseState(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_BOSS_RESPONSE_KIND kind,
	const uint32_t threshold,
	const uint32_t accumulatedHealthDamage,
	const bool published);
uint64_t StageElapsedTicks(const SERVER_WORLD_ENTITY& boss, const uint32_t serverTick);
bool HasElapsedMilliseconds(const uint64_t elapsedTicks, const uint32_t milliseconds);
bool Is_LeapArcStage(const SERVER_WORLD_ENTITY& boss);
float StageWindowRatio(const SERVER_WORLD_ENTITY& boss, const uint32_t startMs, const uint32_t endMs);
void Advance_ArenaBreakLeap(SERVER_WORLD_ENTITY& boss);
void Transition(SERVER_WORLD_ENTITY& boss, const SERVER_ENTITY_ACTION action, const uint32_t serverTick);
bool ContainsPatternId(const std::vector<std::string>& ids, const std::string& patternId);
SERVER_BOSS_MECHANIC_OCCURRENCE* FindMechanicOccurrence(SERVER_WORLD_ENTITY& boss, const std::string& patternId);
const SERVER_BOSS_MECHANIC_OCCURRENCE* FindMechanicOccurrence(
	const SERVER_WORLD_ENTITY& boss, const std::string& patternId);
void MarkMechanicActive(SERVER_WORLD_ENTITY& boss, const std::string& patternId, const uint32_t serverTick);
void CompleteActiveMechanic(SERVER_WORLD_ENTITY& boss, const std::string& patternId, const uint32_t serverTick);
void FailMechanic(
	SERVER_WORLD_ENTITY& boss,
	const std::string& patternId,
	const SERVER_BOSS_MECHANIC_FAILURE failure,
	const uint32_t serverTick);

// 대상 선택과 추적
bool IsEngageablePlayer(const SERVER_PLAYER& player);
SERVER_PLAYER* SelectNearestEngageableTarget(
	const SERVER_WORLD_ENTITY& boss,
	std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	float* outDistanceSquared = nullptr);
bool IsSamePatternCooldownFamily(const SERVER_BOSS_PATTERN_COOLDOWN& cooldown, const BOSS_PATTERN_DEFINITION& pattern);
uint32_t PatternCooldownRemainingTicks(
	const SERVER_WORLD_ENTITY& boss, const BOSS_PATTERN_DEFINITION& pattern, const uint32_t serverTick);
void StartPatternCooldown(SERVER_WORLD_ENTITY& boss, const BOSS_PATTERN_DEFINITION& pattern, const uint32_t serverTick);
const BOSS_PATTERN_DEFINITION* FindPattern(
	const std::vector<BOSS_PATTERN_DEFINITION>& patterns, const std::string& patternId);
bool CanContinueTargetlessScheduledArenaStage(
	const SERVER_WORLD_ENTITY& boss, const std::vector<BOSS_PATTERN_DEFINITION>& patterns);
bool PatternOwnsGrabLifecycle(const BOSS_PATTERN_DEFINITION& pattern);
bool CanContinueTargetlessOwnedGrabPattern(
	const SERVER_WORLD_ENTITY& boss,
	const std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const std::vector<BOSS_PATTERN_DEFINITION>& patterns);
bool PatternOwnsBindLifecycle(const BOSS_PATTERN_DEFINITION& pattern);
bool CanContinueTargetlessOwnedBindPattern(
	const SERVER_WORLD_ENTITY& boss,
	const std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const std::vector<BOSS_PATTERN_DEFINITION>& patterns);
const BOSS_PATTERN_STAGE_DEFINITION* FindStageByActionId(
	const BOSS_PATTERN_DEFINITION& pattern, const std::string& actionId, uint32_t& outStageIndex);
bool IsTargetable(const SERVER_PLAYER& player);
SERVER_PLAYER* FindPatternTarget(
	std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players, const LostArk::Shared::NET_ENTITY_ID netEntityId);
void RememberPatternTargetPosition(SERVER_WORLD_ENTITY& boss, const SERVER_PLAYER& target);
void ClearPatternTargetPosition(SERVER_WORLD_ENTITY& boss);
void RestorePatternStageVerticalOffset(SERVER_WORLD_ENTITY& boss);
void RestorePatternVerticalOffset(SERVER_WORLD_ENTITY& boss);
void FacePoint(SERVER_WORLD_ENTITY& boss, const float x, const float z);
void FacePatternTarget(SERVER_WORLD_ENTITY& boss, const BOSS_PATTERN_DEFINITION& pattern, const SERVER_PLAYER& target);
SERVER_PLAYER* SelectDeterministicRandomTarget(std::vector<SERVER_PLAYER*>& candidates, const uint32_t patternSequence);
SERVER_PLAYER* SelectRandomTarget(
	std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players, const uint32_t patternSequence);
SERVER_PLAYER* SelectRandomTargetBehind(
	const SERVER_WORLD_ENTITY& boss,
	std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t patternSequence);
void BeginPatternTargetAndAim(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	SERVER_PLAYER* nearestTarget);
void UpdatePatternTargetAndAim(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	SERVER_PLAYER* nearestTarget,
	const uint32_t serverTick);

// 체력 구간과 다음 패턴 선택
void QueueCrossedHealthBarPatterns(
	SERVER_WORLD_ENTITY& boss,
	const std::vector<BOSS_PATTERN_DEFINITION>& patterns,
	const uint32_t currentHealthBar,
	const LostArk::Shared::GameplayDataRevision& definitionRevision,
	const uint16_t definitionGenerationEpoch,
	const uint32_t serverTick,
	const BOSS_BATTLE_PREVIEW_DEFINITION* battlePreview);
uint64_t MixDecisionRandom(uint64_t value);
VALTAN_DECISION_TRACE MakeDecisionTraceHeader(
	const SERVER_WORLD_ENTITY& boss, const uint32_t serverTick, const uint32_t currentHealthBar);
VALTAN_PATTERN_SELECTION_RESULT SelectNormalPattern(
	const SERVER_WORLD_ENTITY& boss,
	const std::vector<BOSS_PATTERN_DEFINITION>& patterns,
	const std::string& introPatternId,
	const uint32_t currentHealthBar,
	const float targetDistance,
	const uint32_t serverTick,
	VALTAN_DECISION_TRACE trace,
	const VALTAN_DECISION_SOURCE source,
	const BOSS_PATTERN_ROTATION_DEFINITION* managedRotation = nullptr,
	const bool hasValidTarget = true);
uint32_t ResolveSequencePursuitTicksAfter(const BOSS_PATTERN_SEQUENCE_DEFINITION& sequence, const uint32_t stepIndex);
const BOSS_PATTERN_DEFINITION* SelectPattern(
	SERVER_WORLD_ENTITY& boss,
	const std::vector<BOSS_PATTERN_DEFINITION>& patterns,
	const LostArk::Shared::GameplayDataRevision& definitionRevision,
	const std::string& introPatternId,
	const BOSS_PATTERN_SEQUENCE_DEFINITION* scriptedSequence,
	const BOSS_PATTERN_ROTATION_DEFINITION* rotation,
	const uint32_t currentHealthBar,
	const float targetDistance,
	const uint32_t serverTick,
	VALTAN_DECISION_TRACE& trace);

// 단계 진입·후속 분기·종료
uint32_t NextClockStageIndex(const BOSS_PATTERN_DEFINITION& pattern, const uint32_t currentStageIndex);
SERVER_ENTITY_ACTION ToServerAction(const BOSS_PATTERN_STAGE_KIND kind);
void CompletePortalTargetRushAtDeadline(SERVER_WORLD_ENTITY& boss);
bool LockPortalTargetRushAtStageStart(SERVER_WORLD_ENTITY& boss);
void EnterPatternStage(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	const uint32_t stageIndex,
	const uint32_t serverTick,
	const bool evaluatesOnEntryTick = false);
void BeginPattern(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	SERVER_PLAYER* nearestTarget,
	const LostArk::Shared::GameplayDataRevision& definitionRevision,
	const uint32_t serverTick);
void Sample_StageRootMotionForward(
	const std::vector<ROOT_MOTION_SAMPLE>& samples, const float elapsedSeconds, float& outForward);
void FinishPattern(
	SERVER_WORLD_ENTITY& boss,
	const uint32_t serverTick,
	const bool completed = false,
	const SERVER_BOSS_MECHANIC_FAILURE failure = SERVER_BOSS_MECHANIC_FAILURE::NONE);
bool ApplyStageBranch(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const BOSS_PATTERN_STAGE_BRANCH& branch,
	const uint32_t serverTick);
bool ApplyPublishedOutcomeBranch(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	const uint32_t serverTick);
bool TryConsumeDamageLessCounterProxy(
	SERVER_WORLD_ENTITY& boss,
	std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const CGameplayCatalog& catalog,
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	const uint32_t serverTick,
	std::vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents);
bool ApplyTimeoutBranch(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	const std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t serverTick);

// 경로 이동과 피격·엄폐 판정
float MaximumPatternRange(const std::vector<BOSS_PATTERN_DEFINITION>& patterns);
bool MoveAlongPath(SERVER_WORLD_ENTITY& boss, const CServerNavigation& navigation, const float fixedDeltaSeconds);
PATTERN_HIT_TRANSFORM ResolvePatternHitTransform(const SERVER_WORLD_ENTITY& boss);
bool IsShieldedByCover(
	const PATTERN_HIT_TRANSFORM& hitTransform,
	const SERVER_PLAYER& player,
	const std::vector<LostArk::Shared::CombatCollision::CIRCLE_XZ>& coverCircles);
bool ContainsPatternHit(
	const SERVER_WORLD_ENTITY& boss, const SERVER_PLAYER& player, const PATTERN_HIT_TRANSFORM& hitTransform);
PATTERN_HIT_TRANSFORM ResolveContactTransform(
	PATTERN_HIT_TRANSFORM base, const LostArk::Shared::ATTACK_HIT_TEMPLATE& contact);
bool ContainsStageContact(
	const LostArk::Shared::ATTACK_HIT_TEMPLATE& contact,
	const SERVER_PLAYER& player,
	const PATTERN_HIT_TRANSFORM& pose);
void ApplyPatternHit(
	SERVER_WORLD_ENTITY& boss,
	std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const CGameplayCatalog& catalog,
	const uint32_t serverTick,
	const std::vector<LostArk::Shared::CombatCollision::CIRCLE_XZ>& coverCircles,
	std::vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents,
	std::vector<SERVER_PLAYER_CAPTURE_REQUEST>* outCaptureRequests,
	const LostArk::Shared::ATTACK_HIT_TEMPLATE* contact = nullptr);
NS_END
