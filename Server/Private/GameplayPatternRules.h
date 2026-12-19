#pragma once

#include "Server_Defines.h"
#include "GameplayCatalog.h"

// 패턴과 단계의 입력 문자열을 enum으로 읽고, 아직 commit하지 않은 정의의 전이·후속 그래프를 검증한다.
NS_BEGIN(LostArk::Server::GameplayBootstrap)

// 행을 읽을 때 필요한 보스, 피격, 전투 오브젝트, 타임라인 값이다.
bool ParseBossPatternSelection(const std::string_view value, LostArk::Server::BOSS_PATTERN_SELECTION& output);
bool ParseBossPatternRotationSelectionMode(
	const std::string_view value, LostArk::Server::BOSS_PATTERN_ROTATION_SELECTION_MODE& output);
bool ParseBossPatternArmorRequirement(
	const std::string_view value, LostArk::Server::BOSS_PATTERN_ARMOR_REQUIREMENT& output);
bool ParseBossPatternPhaseRequirement(
	const std::string_view value, LostArk::Server::BOSS_PATTERN_PHASE_REQUIREMENT& output);
bool ParseBossPatternHitShape(const std::string_view value, LostArk::Server::BOSS_PATTERN_HIT_SHAPE& output);
bool ParseBossPatternPlayerResponse(
	const std::string_view value, LostArk::Server::BOSS_PATTERN_PLAYER_RESPONSE& output);
bool ParseBossPatternBossResponseKind(
	const std::string_view value, LostArk::Server::BOSS_PATTERN_BOSS_RESPONSE_KIND& output);
bool ParseBossPatternCounterProxyKind(
	const std::string_view value, LostArk::Server::BOSS_PATTERN_COUNTER_PROXY_KIND& output);
bool ParseBossPatternHitAnchorKind(const std::string_view value, LostArk::Server::BOSS_PATTERN_HIT_ANCHOR_KIND& output);
bool ParseBossPatternHitActivationKind(
	const std::string_view value, LostArk::Server::BOSS_PATTERN_HIT_ACTIVATION_KIND& output);
bool ParsePlayerAttachmentSlot(const std::string_view value, LostArk::Shared::PLAYER_ATTACHMENT_SLOT& output);
bool ParseBossPatternStageKind(const std::string_view value, LostArk::Server::BOSS_PATTERN_STAGE_KIND& output);
bool ParsePatternStageHitShape(
	const std::vector<std::string_view>& fields, LostArk::Server::BOSS_PATTERN_STAGE_DEFINITION& stage);
bool ParsePatternStageHitSchedule(
	const std::vector<std::string_view>& fields, LostArk::Server::BOSS_PATTERN_STAGE_DEFINITION& stage);
bool ParsePatternStagePlayerResponse(
	const std::vector<std::string_view>& fields, LostArk::Server::BOSS_PATTERN_STAGE_DEFINITION& stage);
bool ParseBossCombatObjectKind(const std::string_view value, LostArk::Server::BOSS_COMBAT_OBJECT_KIND& output);
bool ParseBossCombatObjectOriginPolicy(
	const std::string_view value, LostArk::Server::BOSS_COMBAT_OBJECT_ORIGIN_POLICY& output);
bool ParseBossCombatObjectDirectionPolicy(
	const std::string_view value, LostArk::Server::BOSS_COMBAT_OBJECT_DIRECTION_POLICY& output);
bool ParseBossCombatObjectHitTrigger(
	const std::string_view value, LostArk::Server::BOSS_COMBAT_OBJECT_HIT_TRIGGER& output);
bool ParseBossPatternCategory(const std::string_view value, LostArk::Server::BOSS_PATTERN_CATEGORY& output);
bool ParseBossPatternTargetPolicy(const std::string_view value, LostArk::Server::BOSS_PATTERN_TARGET_POLICY& output);
bool ParseBossPatternPartDamagePolicy(
	const std::string_view value, LostArk::Server::BOSS_PATTERN_PART_DAMAGE_POLICY& output);
bool ParseBossPatternAimPolicy(const std::string_view value, LostArk::Server::BOSS_PATTERN_AIM_POLICY& output);
bool ParseBossPatternLogicKind(const std::string_view value, LostArk::Server::BOSS_PATTERN_LOGIC_KIND& output);
bool ParseBossPatternLogicResultKind(
	const std::string_view value, LostArk::Server::BOSS_PATTERN_LOGIC_RESULT_KIND& output);
bool ParseMechanicCardSymbol(const std::string_view value, LostArk::Shared::MECHANIC_CARD_SYMBOL& output);
bool ParseMechanicCardSymbols(
	const std::string_view packed, std::vector<LostArk::Shared::MECHANIC_CARD_SYMBOL>& output);
bool ParseBossPatternStageOutcome(const std::string_view value, LostArk::Server::BOSS_PATTERN_STAGE_OUTCOME& output);
bool ParseBossPatternStageActionTrigger(
	const std::string_view value, LostArk::Server::BOSS_PATTERN_STAGE_ACTION_TRIGGER& output);
bool ParseBossPatternStageActionKind(
	const std::string_view value, LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND& output);
bool ParseBossGrabbedReleaseMode(const std::string_view value, LostArk::Server::BOSS_GRABBED_RELEASE_MODE& output);
bool ParseBossPhasePolicyKind(const std::string_view value, LostArk::Server::BOSS_PHASE_POLICY_KIND& output);
bool ParseBossPartDamageCondition(const std::string_view value, LostArk::Server::BOSS_PART_DAMAGE_CONDITION& output);
bool ParseValtanTimelineArenaState(const std::string_view value, LostArk::Server::VALTAN_TIMELINE_ARENA_STATE& output);
uint32_t Calculate_ValtanTimelineCommandId(const std::string_view rowId);
bool ParseValtanTimelinePropState(const std::string_view value, LostArk::Server::VALTAN_TIMELINE_PROP_STATE& output);
bool ParseValtanTimelineEntryType(const std::string_view value, LostArk::Server::VALTAN_TIMELINE_ENTRY_TYPE& output);

// 모든 행을 읽은 뒤 단계 행동과 유한한 후속 패턴을 검증한다.
bool IsValidBossPatternStageAction(
	const LostArk::Server::BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
	const LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND kind,
	const std::string_view targetId,
	const uint32_t value,
	const uint32_t durationMs,
	const LostArk::Server::BOSS_GRABBED_RELEASE_MODE releaseMode,
	const float releaseSpeedMps,
	const float releaseYawOffsetDegrees);
bool IsStatefulBossPatternStageAction(const LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND kind);
bool HasFiniteBossStageGraph(const LostArk::Server::BOSS_PATTERN_DEFINITION& pattern);
bool HasFiniteBossPatternFollowupGraph(const std::vector<LostArk::Server::BOSS_PATTERN_DEFINITION>& patterns);
std::string BuildBossPatternStageActionStateKey(
	const LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND kind, const std::string_view targetId);
NS_END
