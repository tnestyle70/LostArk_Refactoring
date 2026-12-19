// 행을 모두 모은 후 실행할 수 있는 단계 전이와 유한한 후속 패턴인지 판정한다.
#include "GameplayPatternRules.h"
#include "Server_Defines.h"
#include "GameplayBootstrapFields.h"

NS_BEGIN(LostArk::Server::GameplayBootstrap)

// 호출 · CGameplayCatalog::Parse_BootstrapRows(GameplayCatalog.cpp), CGameplayCatalog::Validate_BootstrapBossPatterns(GameplayCatalog.cpp)
bool IsValidBossPatternStageAction(
	const LostArk::Server::BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
	const LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND kind,
	const string_view targetId,
	const uint32_t value,
	const uint32_t durationMs,
	const LostArk::Server::BOSS_GRABBED_RELEASE_MODE releaseMode,
	const float releaseSpeedMps,
	const float releaseYawOffsetDegrees)
{
	using LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND;
	using LostArk::Server::BOSS_PATTERN_STAGE_ACTION_TRIGGER;
	using LostArk::Server::BOSS_GRABBED_RELEASE_MODE;

	if (!std::isfinite(releaseSpeedMps) || releaseSpeedMps < 0.f || releaseSpeedMps > 50.f ||
		!std::isfinite(releaseYawOffsetDegrees) || std::abs(releaseYawOffsetDegrees) > 180.f)
	{
		return false;
	}

	// 판단 1. 잡힌 플레이어를 풀어주는 행동은 부착 대상과 방출 방식이 함께 맞아야 한다. 다른 종류의 단계 행동에 붙는 수치를 같은 규칙으로 해석하지 않는다.
	if (BOSS_PATTERN_STAGE_ACTION_KIND::RELEASE_GRABBED_PLAYERS == kind)
	{
		if ("boss.attachment.left-hand" != targetId || 0u != value)
		{
			return false;
		}

		if (BOSS_GRABBED_RELEASE_MODE::HOLD == releaseMode)
		{
			return 0.f == releaseSpeedMps && 0u == durationMs && 0.f == releaseYawOffsetDegrees;
		}

		return (BOSS_GRABBED_RELEASE_MODE::OPPOSITE_KNOCKBACK == releaseMode ||
				BOSS_GRABBED_RELEASE_MODE::ARENA_EJECTION == releaseMode) &&
			   releaseSpeedMps > 0.f && durationMs > 0u && durationMs <= 5000u &&
			   (BOSS_GRABBED_RELEASE_MODE::ARENA_EJECTION == releaseMode || 0.f == releaseYawOffsetDegrees);
	}

	if (BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_BIND == kind)
	{
		return BOSS_GRABBED_RELEASE_MODE::NONE == releaseMode && 0.f == releaseSpeedMps &&
			   0.f == releaseYawOffsetDegrees && "player.status.bind" == targetId &&
			   ((BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger && 5000u == value && durationMs >= 100u &&
				 durationMs <= 120000u) ||
				(BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT == trigger && 0u == value && 0u == durationMs));
	}

	if (BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_SILENCE == kind)
	{
		return BOSS_GRABBED_RELEASE_MODE::NONE == releaseMode && 0.f == releaseSpeedMps &&
			   0.f == releaseYawOffsetDegrees && "player.status.silence" == targetId &&
			   BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger && 1u == value && durationMs >= 100u &&
			   durationMs <= 120000u;
	}

	if (BOSS_GRABBED_RELEASE_MODE::NONE != releaseMode || 0.f != releaseSpeedMps || 0.f != releaseYawOffsetDegrees ||
		0u != durationMs)
	{
		return false;
	}

	if (BOSS_PATTERN_STAGE_ACTION_KIND::RETURN_TO_ARENA_CENTER == kind)
	{
		return BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger && "boss.arena.center" == targetId && 1u == value;
	}

	if (BOSS_PATTERN_STAGE_ACTION_KIND::RETARGET_RANDOM_ALIVE == kind)
	{
		return BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger &&
			   ("boss.target.pattern" == targetId || "boss.target.nearest" == targetId) && 1u == value;
	}

	if (BOSS_PATTERN_STAGE_ACTION_KIND::DAMAGE_GRABBED_PLAYERS == kind ||
		BOSS_PATTERN_STAGE_ACTION_KIND::EXECUTE_GRABBED_PLAYERS == kind)
	{
		return BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger && 0u == value &&
			   (BOSS_PATTERN_STAGE_ACTION_KIND::EXECUTE_GRABBED_PLAYERS == kind
					? "boss.attachment.left-hand" == targetId
					: 0u == targetId.find("damage."));
	}

	if (BOSS_PATTERN_STAGE_ACTION_KIND::SUPPRESS_INTER_STEP_PURSUIT == kind)
	{
		return BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT == trigger && "boss.sequence.inter-step-pursuit" == targetId &&
			   0u == value && 0u == durationMs && BOSS_GRABBED_RELEASE_MODE::NONE == releaseMode &&
			   0.f == releaseSpeedMps && 0.f == releaseYawOffsetDegrees;
	}

	const bool isSet = BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == trigger;

	if ((isSet && 0u == value) || (!isSet && 0u != value))
	{
		return false;
	}

	switch (kind)
	{
	case BOSS_PATTERN_STAGE_ACTION_KIND::SET_BOSS_FLAG:
		return value <= 1u && ("boss.flag.groggy" == targetId || "boss.flag.invulnerable" == targetId ||
							   "boss.flag.counterable" == targetId);
	case BOSS_PATTERN_STAGE_ACTION_KIND::SET_STAGGER_GAUGE:
		return "boss.gauge.stagger" == targetId;
	case BOSS_PATTERN_STAGE_ACTION_KIND::SET_SHIELD:
		return "boss.gauge.shield" == targetId;
	case BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_BIND:
	case BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_SILENCE:
		return false;
	case BOSS_PATTERN_STAGE_ACTION_KIND::SET_GAMEPLAY_PHASE:
		return isSet && "boss.phase.gameplay" == targetId && (2u == value || 3u == value);
	case BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT:
		return isSet && 1u == value && IsStableId(targetId);
	case BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY:
		return false;
	case BOSS_PATTERN_STAGE_ACTION_KIND::RETURN_TO_ARENA_CENTER:
	case BOSS_PATTERN_STAGE_ACTION_KIND::RETARGET_RANDOM_ALIVE:
	case BOSS_PATTERN_STAGE_ACTION_KIND::RELEASE_GRABBED_PLAYERS:
	case BOSS_PATTERN_STAGE_ACTION_KIND::DAMAGE_GRABBED_PLAYERS:
	case BOSS_PATTERN_STAGE_ACTION_KIND::EXECUTE_GRABBED_PLAYERS:
	case BOSS_PATTERN_STAGE_ACTION_KIND::SUPPRESS_INTER_STEP_PURSUIT:
		return false;
	}

	return false;
}

// 호출 · CGameplayCatalog::Validate_BootstrapBossPatterns(GameplayCatalog.cpp)
bool IsStatefulBossPatternStageAction(const LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND kind)
{
	return LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT != kind &&
		   LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY != kind &&
		   LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND::SET_GAMEPLAY_PHASE != kind &&
		   LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND::RETARGET_RANDOM_ALIVE != kind &&
		   LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND::RELEASE_GRABBED_PLAYERS != kind &&
		   LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND::DAMAGE_GRABBED_PLAYERS != kind &&
		   LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND::EXECUTE_GRABBED_PLAYERS != kind &&
		   LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND::SUPPRESS_INTER_STEP_PURSUIT != kind &&
		   /* 침묵은 ENTER가 Server 만료 시각을 정하는 player 상태다. 같은 pattern occurrence의 EXIT로 해제하지 않는다. */
		   LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_SILENCE != kind &&
		   LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND::RETURN_TO_ARENA_CENTER != kind;
}

static bool Visit_StageBranches(
	const BOSS_PATTERN_DEFINITION& pattern, std::vector<uint8_t>& visited, const std::size_t index)
{
	if (1u == visited[index])
	{
		return false;
	}

	if (2u == visited[index])
	{
		return true;
	}

	visited[index] = 1u;

	for (const auto& branch : pattern.Stages[index].Branches)
	{
		if (branch.strNextActionId.empty())
		{
			continue;
		}

		auto next = pattern.Stages.begin();

		for (; next != pattern.Stages.end(); ++next)
		{
			const auto& stage = *next;

			if (stage.strActionId == branch.strNextActionId)
			{
				break;
			}
		}

		if (next == pattern.Stages.end())
		{
			return false;
		}

		const auto& source = pattern.Stages[index];

		// 판단 1. 아래 Trash의 명시적 재시도 edge만 순환을 허용한다.
		if ((pattern.strPatternId == "VALTAN_TRASH" || pattern.strPatternId == "VALTAN_TRASH_CATCH_IF") &&
			(source.strStageId == "RETRY_EXHAUSTED" || source.strStageId == "CATCH_SLAM" ||
			 source.strStageId == "EXECUTE_TAIL") &&
			next->strStageId == "RECHARGE_WAIT_02" && source.Branches.size() == 1u &&
			branch.eOutcome == LostArk::Server::BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT)
		{
			continue;
		}

		if (!Visit_StageBranches(pattern, visited, static_cast<size_t>(next - pattern.Stages.begin())))
		{
			return false;
		}
	}

	visited[index] = 2u;

	return true;
}

// 호출 · CGameplayCatalog::Collect_BootstrapDependentBosses(GameplayCatalog.cpp), CGameplayCatalog::Validate_BootstrapBossPatterns(GameplayCatalog.cpp)
bool HasFiniteBossStageGraph(const LostArk::Server::BOSS_PATTERN_DEFINITION& pattern)
{
	vector<uint8_t> visited(pattern.Stages.size(), 0u);

	for (size_t index = 0u; index < pattern.Stages.size(); ++index)
	{
		if (!Visit_StageBranches(pattern, visited, index))
		{
			return false;
		}
	}

	return !pattern.Stages.empty();
}

static bool Visit_PatternFollowups(
	const std::vector<BOSS_PATTERN_DEFINITION>& patterns,
	const std::size_t MAX_FOLLOWUP_DEPTH,
	std::unordered_map<std::string, std::size_t>& patternIndexById,
	std::vector<uint8_t>& visited,
	std::vector<std::size_t>& longestDepth,
	const std::size_t index)
{
	// 판단 1. 후속 패턴을 따라가다 현재 경로에서 방문 중인 패턴을 다시 만나면 순환이다. 이미 끝까지 검증한 패턴을 재참조하는 경우와 구분한다.
	if (1u == visited[index])
	{
		return false;
	}

	if (2u == visited[index])
	{
		return true;
	}

	visited[index] = 1u;
	size_t maximumChildDepth = 0u;

	for (const auto& stage : patterns[index].Stages)
	{
		for (const auto& branch : stage.Branches)
		{
			if (branch.strNextPatternId.empty())
			{
				continue;
			}

			const auto target = patternIndexById.find(branch.strNextPatternId);

			if (patternIndexById.end() == target || !Visit_PatternFollowups(
														patterns,
														MAX_FOLLOWUP_DEPTH,
														patternIndexById,
														visited,
														longestDepth,
														target->second))
			{
				return false;
			}

			maximumChildDepth = (std::max)(maximumChildDepth, 1u + longestDepth[target->second]);

			if (maximumChildDepth > MAX_FOLLOWUP_DEPTH)
			{
				return false;
			}
		}
	}

	longestDepth[index] = maximumChildDepth;
	visited[index] = 2u;

	return true;
}

// 호출 · CGameplayCatalog::Validate_BootstrapBossPatterns(GameplayCatalog.cpp)
bool HasFiniteBossPatternFollowupGraph(const vector<LostArk::Server::BOSS_PATTERN_DEFINITION>& patterns)
{
	constexpr size_t MAX_FOLLOWUP_DEPTH = 32u;
	unordered_map<string, size_t> patternIndexById;

	for (size_t index = 0u; index < patterns.size(); ++index)
	{
		// 판단 1. 후속 패턴은 ID로 연결되므로 같은 ID가 두 행에 있으면 탐색 시작점이 모호하다. 중복을 먼저 거절한 뒤 각 시작점에서 이어지는 깊이를 검사한다.
		if (!patternIndexById.emplace(patterns[index].strPatternId, index).second)
		{
			return false;
		}
	}

	vector<uint8_t> visited(patterns.size(), 0u);
	vector<size_t> longestDepth(patterns.size(), 0u);

	for (size_t index = 0u; index < patterns.size(); ++index)
	{
		if (!Visit_PatternFollowups(patterns, MAX_FOLLOWUP_DEPTH, patternIndexById, visited, longestDepth, index))
		{
			return false;
		}
	}

	return true;
}

// 호출 · CGameplayCatalog::Validate_BootstrapBossPatterns(GameplayCatalog.cpp)
string BuildBossPatternStageActionStateKey(
	const LostArk::Server::BOSS_PATTERN_STAGE_ACTION_KIND kind, const string_view targetId)
{
	return std::to_string(static_cast<uint32_t>(kind)) + "\n" + string(targetId);
}

NS_END
