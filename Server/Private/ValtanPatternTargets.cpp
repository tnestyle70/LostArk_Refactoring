// 대상 선택과 추적을 담당한다.

#include "ValtanBrain.h"
#include "Server_Defines.h"
#include "BossCombatRuntime.h"
#include "Gameplay/CombatCollisionContract.h"
#include "Gameplay/EstherStrikeContract.h"
#include "Gameplay/KoukuTargetTracking.h"
#include "Gameplay/WorldCollisionContract.h"
#include "PlayerSkillSystem.h"
#include "ServerCombatHitRuntime.h"
#include "ServerCombatGeometry.h"
#include "ValtanPattern.h"

namespace ranges = std::ranges;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server::ValtanPattern)

// 패턴 선택과 대상 부재 판단이 같은 참가 조건을 사용한다.
// 일시적으로 전투 불가능한 플레이어 때문에 인접 tick마다 대기와 공격이 엇갈리는 것을 막는다.
// 호출 · ValtanPattern::SelectNearestEngageableTarget
bool IsEngageablePlayer(const SERVER_PLAYER& player)
{
	return player.Is_Human() && 0u != player.iCurrentHp && player.isCombatReady &&
		   LostArk::Shared::PLAYER_ACTION_STATE::DEAD != player.eAction &&
		   LostArk::Shared::PLAYER_ACTION_STATE::FALLING != player.eAction;
}

// Update와 조준 갱신이 사용할 가장 가까운 참가 가능 플레이어를 XZ 거리 제곱으로 찾는다.
// players의 요소를 차용하며 대상이 없으면 nullptr, 요청된 거리 출력에는 최대 float를 남긴다.
// 주요 호출 · ValtanPattern::BeginPatternTargetAndAim, ValtanPattern::UpdatePatternTargetAndAim
SERVER_PLAYER* SelectNearestEngageableTarget(
	const SERVER_WORLD_ENTITY& boss, map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players, float* outDistanceSquared)
{
	float nearestDistanceSquared = (numeric_limits<float>::max)();
	SERVER_PLAYER* nearest = nullptr;

	if (std::isfinite(boss.fPositionX) && std::isfinite(boss.fPositionZ))
	{
		for (auto& [playerId, player] : players)
		{
			(void)playerId;

			// 판단 1. 참가 불가 상태와 유한하지 않은 플레이어 좌표를 제외한 뒤 XZ 거리 제곱을 비교한다. 한 명도 남지 않으면 대상 포인터는 비어 있다.
			if (!IsEngageablePlayer(player) || !std::isfinite(player.fPositionX) || !std::isfinite(player.fPositionZ))
			{
				continue;
			}

			const float deltaX = player.fPositionX - boss.fPositionX;
			const float deltaZ = player.fPositionZ - boss.fPositionZ;
			const float distanceSquared = deltaX * deltaX + deltaZ * deltaZ;

			if (distanceSquared < nearestDistanceSquared)
			{
				nearest = &player;
				nearestDistanceSquared = distanceSquared;
			}
		}
	}

	if (nullptr != outDistanceSquared)
	{
		*outDistanceSquared = nearestDistanceSquared;
	}

	return nearest;
}

// 같은 원본 주 action ID를 공유하면 재사용 대기를 함께 적용한다.
// 원본 ID가 없는 정의끼리는 stable pattern ID로 구분한다.
// 호출 · ValtanPattern::PatternCooldownRemainingTicks, ValtanPattern::StartPatternCooldown
bool IsSamePatternCooldownFamily(const SERVER_BOSS_PATTERN_COOLDOWN& cooldown, const BOSS_PATTERN_DEFINITION& pattern)
{
	if (0u != pattern.iSourcePrimaryActionId)
	{
		return cooldown.iSourcePrimaryActionId == pattern.iSourcePrimaryActionId;
	}

	return 0u == cooldown.iSourcePrimaryActionId && cooldown.strPatternId == pattern.strPatternId;
}

// 일반 선택의 후보 검사에서 남은 재사용 대기 tick을 읽는다. 없거나 준비 시각을 지났으면 0이다.
// 호출 · ValtanPattern::SelectNormalPattern(ValtanPatternSelection.cpp)
uint32_t PatternCooldownRemainingTicks(
	const SERVER_WORLD_ENTITY& boss, const BOSS_PATTERN_DEFINITION& pattern, const uint32_t serverTick)
{
	auto found = boss.PatternCooldowns.begin();

	for (; found != boss.PatternCooldowns.end(); ++found)
	{
		const SERVER_BOSS_PATTERN_COOLDOWN& cooldown = *found;

		if (IsSamePatternCooldownFamily(cooldown, pattern))
		{
			break;
		}
	}

	// 판단 1. 같은 패턴 계열의 기록이 없거나 이미 사용 가능 틱을 지났으면 남은 대기는 0이다. 이후 시각이 남아 있는 기록만 차이를 계산한다.
	if (boss.PatternCooldowns.end() == found || static_cast<int32_t>(serverTick - found->iReadyTick) >= 0)
	{
		return 0u;
	}

	return found->iReadyTick - serverTick;
}

// BeginPattern이 실제 실행을 시작할 때 해당 family의 준비 tick을 추가하거나 갱신한다.
// 호출 · ValtanPattern::BeginPattern(ValtanPatternStages.cpp)
void StartPatternCooldown(SERVER_WORLD_ENTITY& boss, const BOSS_PATTERN_DEFINITION& pattern, const uint32_t serverTick)
{
	if (0u == pattern.iSourceCooldownTicks)
	{
		return;
	}

	const uint32_t readyTick = serverTick + pattern.iSourceCooldownTicks;
	auto found = boss.PatternCooldowns.begin();

	for (; found != boss.PatternCooldowns.end(); ++found)
	{
		const SERVER_BOSS_PATTERN_COOLDOWN& cooldown = *found;

		if (IsSamePatternCooldownFamily(cooldown, pattern))
		{
			break;
		}
	}

	// 판단 1. 같은 계열의 재사용 기록이 있으면 기존 준비 틱을 갱신한다. 처음 쓰는 계열만 새 항목으로 만들어 반복 실행마다 중복 행이 늘어나지 않게 한다.
	if (boss.PatternCooldowns.end() == found)
	{
		SERVER_BOSS_PATTERN_COOLDOWN cooldown{};
		cooldown.iSourcePrimaryActionId = pattern.iSourcePrimaryActionId;

		if (0u == pattern.iSourcePrimaryActionId)
		{
			cooldown.strPatternId = pattern.strPatternId;
		}

		cooldown.iReadyTick = readyTick;
		boss.PatternCooldowns.push_back(std::move(cooldown));
		return;
	}

	found->iReadyTick = readyTick;
}

// 선택/분기/현재 실행 검사가 Catalog에서 받은 정의 목록을 stable pattern ID로 조회한다.
// 반환 포인터는 전달받은 정의 vector의 수명 안에서만 유효하다.
// 주요 호출 · ValtanPattern::CanContinueTargetlessOwnedBindPattern, ValtanPattern::CanContinueTargetlessOwnedGrabPattern
const BOSS_PATTERN_DEFINITION* FindPattern(const vector<BOSS_PATTERN_DEFINITION>& patterns, const string& patternId)
{
	const auto found =
		ranges::find(patterns.begin(), patterns.end(), patternId, &BOSS_PATTERN_DEFINITION::strPatternId);

	return patterns.end() == found ? nullptr : &*found;
}

static bool Is_Trigger(const BOSS_PATTERN_STAGE_ACTION& action)
{
	return BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == action.eTrigger &&
		   BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY == action.eKind &&
		   action.Volley.iSpawnCount > 1u && action.Volley.iArenaRandomCount > 0u;
}

// Update에서 대상이 없어도 이미 시작한 아레나 무작위 연속 생성을 이어갈지 검사한다.
// 현재 action과 stage가 일치하고 ENTER의 다중 volley가 예약된 경우에만 허용한다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
bool CanContinueTargetlessScheduledArenaStage(
	const SERVER_WORLD_ENTITY& boss, const vector<BOSS_PATTERN_DEFINITION>& patterns)
{
	if (SERVER_ENTITY_ACTION::IDLE == boss.eAction || SERVER_ENTITY_ACTION::CHASE == boss.eAction ||
		0u == boss.iActionStartTick || 0u == boss.iAppliedPatternStageSpawnWaveCount)
	{
		return false;
	}

	const BOSS_PATTERN_DEFINITION* pattern = FindPattern(patterns, boss.strPatternId);

	if (nullptr == pattern || boss.iPatternStageIndex >= pattern->Stages.size())
	{
		return false;
	}

	const BOSS_PATTERN_STAGE_DEFINITION& stage = pattern->Stages[boss.iPatternStageIndex];

	// 판단 1. 대상이 없어도 계속할 수 있는 것은 이미 시작한 단계가 예약한 연속 생성이다. 카탈로그 단계와 보스의 현재 액션 ID가 다르면 남은 예약으로 보지 않는다.
	if (stage.strActionId != boss.strActionId)
	{
		return false;
	}

	return stage.Actions.end() != std::find_if(stage.Actions.begin(), stage.Actions.end(), Is_Trigger);
}

static bool Is_Kind(const BOSS_PATTERN_STAGE_ACTION& action)
{
	return BOSS_PATTERN_STAGE_ACTION_KIND::RELEASE_GRABBED_PLAYERS == action.eKind;
}

// 잡기와 해제 action을 함께 가진 패턴인지 검사한다. 잡은 대상을 풀기 전 중단하지 않기 위한 분류다.
// 호출 · ValtanPattern::CanContinueTargetlessOwnedGrabPattern
bool PatternOwnsGrabLifecycle(const BOSS_PATTERN_DEFINITION& pattern)
{
	bool hasCapture = false;
	bool hasRelease = false;

	for (const BOSS_PATTERN_STAGE_DEFINITION& stage : pattern.Stages)
	{
		hasCapture = hasCapture || BOSS_PATTERN_PLAYER_RESPONSE::CAPTURE == stage.ePlayerResponse;

		hasRelease =
			hasRelease || stage.Actions.end() != std::find_if(stage.Actions.begin(), stage.Actions.end(), Is_Kind);
	}

	return hasCapture && hasRelease;
}

static bool Is_GrabEntryTrigger(const BOSS_PATTERN_STAGE_ACTION& action)
{
	return BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == action.eTrigger &&
		   BOSS_PATTERN_STAGE_ACTION_KIND::RELEASE_GRABBED_PLAYERS == action.eKind;
}

// Update가 잡기 패턴을 대상 부재로 취소하기 전에 호출한다.
// 해제 stage, 이미 확정된 잡기 실행 또는 현재 sequence가 소유한 잡힌 플레이어가 있으면 계속한다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
bool CanContinueTargetlessOwnedGrabPattern(
	const SERVER_WORLD_ENTITY& boss,
	const map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const vector<BOSS_PATTERN_DEFINITION>& patterns)
{
	if (players.empty() || boss.strPatternId.empty() || SERVER_ENTITY_ACTION::IDLE == boss.eAction ||
		SERVER_ENTITY_ACTION::CHASE == boss.eAction)
	{
		return false;
	}

	const BOSS_PATTERN_DEFINITION* pattern = FindPattern(patterns, boss.strPatternId);

	if (nullptr == pattern || !PatternOwnsGrabLifecycle(*pattern))
	{
		return false;
	}

	if (boss.iPatternStageIndex < pattern->Stages.size())
	{
		const BOSS_PATTERN_STAGE_DEFINITION& stage = pattern->Stages[boss.iPatternStageIndex];

		const bool ownsReleaseStage =
			stage.strActionId == boss.strActionId &&
			stage.Actions.end() != std::find_if(stage.Actions.begin(), stage.Actions.end(), Is_GrabEntryTrigger);

		// 판단 1. 다음에 조준할 플레이어가 없더라도 이미 잡아 둔 플레이어를 풀어 주는 단계는 진행해야 한다. 현재 패턴이 해제를 소유하는지 먼저 본다.
		if (ownsReleaseStage)
		{
			return true;
		}
	}

	if (boss.iGrabExecutionCommittedPatternSequence == boss.iPatternSequence && 0u != boss.iPatternSequence &&
		boss.iGrabExecutionCommittedStageIndex == boss.iPatternStageIndex)
	{
		return true;
	}

	return 0u != CValtanBrain::Classify_GrabbedPlayers(boss, players).iGrabbedCount;
}

// SET_PLAYER_BIND의 ENTER와 EXIT를 모두 가진 정의만 묶기 생명주기를 소유한 것으로 본다.
// 호출 · ValtanPattern::CanContinueTargetlessOwnedBindPattern
bool PatternOwnsBindLifecycle(const BOSS_PATTERN_DEFINITION& pattern)
{
	bool hasEnter = false;
	bool hasExit = false;

	for (const BOSS_PATTERN_STAGE_DEFINITION& stage : pattern.Stages)
	{
		for (const BOSS_PATTERN_STAGE_ACTION& action : stage.Actions)
		{
			// 판단 1. 결박 설정 동작만 골라 진입과 이탈 양쪽에 정의가 있는지 확인한다. 한쪽만 있는 패턴을 결박의 전체 생애주기를 소유한 것으로 판단하지 않는다.
			if (BOSS_PATTERN_STAGE_ACTION_KIND::SET_PLAYER_BIND != action.eKind)
			{
				continue;
			}

			hasEnter = hasEnter || BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == action.eTrigger;
			hasExit = hasExit || BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT == action.eTrigger;
		}
	}

	return hasEnter && hasExit;
}

static bool Matches_PatternBound(
	const SERVER_WORLD_ENTITY& boss, const std::pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry)
{
	const SERVER_PLAYER& player = entry.second;

	return player.bPatternBound && 0u != player.iCurrentHp && PLAYER_ACTION_STATE::DEAD != player.eAction &&
		   PLAYER_ACTION_STATE::FALLING != player.eAction && player.iPatternBindOwnerNetEntityId == boss.iNetEntityId &&
		   player.iPatternBindSequence == boss.iPatternSequence;
}

static auto Find_PatternBound(
	const std::map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries, const SERVER_WORLD_ENTITY& boss)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& entry = *it;

		if (Matches_PatternBound(boss, entry))
		{
			return it;
		}
	}

	return std::end(entries);
}

// 살아 있는 플레이어의 묶기 owner와 sequence가 이 보스의 현재 실행과 일치하는지 검사한다.
// 묶어서 일반 대상이 없어졌다는 이유로 해제까지의 패턴을 취소하지 않기 위한 조건이다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
bool CanContinueTargetlessOwnedBindPattern(
	const SERVER_WORLD_ENTITY& boss,
	const map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const vector<BOSS_PATTERN_DEFINITION>& patterns)
{
	if (players.empty() || boss.strPatternId.empty() || SERVER_ENTITY_ACTION::IDLE == boss.eAction ||
		SERVER_ENTITY_ACTION::CHASE == boss.eAction)
	{
		return false;
	}

	const BOSS_PATTERN_DEFINITION* pattern = FindPattern(patterns, boss.strPatternId);

	if (nullptr == pattern || !PatternOwnsBindLifecycle(*pattern))
	{
		return false;
	}

	return players.end() != Find_PatternBound(players, boss);
}

// ApplyStageBranch가 같은 패턴 안의 다음 action을 stage와 index로 해석한다.
// 못 찾으면 nullptr을 반환하며 outStageIndex는 갱신하지 않는다.
// 호출 · ValtanPattern::ApplyStageBranch(ValtanPatternStages.cpp)
const BOSS_PATTERN_STAGE_DEFINITION* FindStageByActionId(
	const BOSS_PATTERN_DEFINITION& pattern, const string& actionId, uint32_t& outStageIndex)
{
	for (size_t index = 0u; index < pattern.Stages.size(); ++index)
	{
		if (pattern.Stages[index].strActionId != actionId)
		{
			continue;
		}

		outStageIndex = static_cast<uint32_t>(index);
		return &pattern.Stages[index];
	}

	return nullptr;
}

// 고정/무작위 대상 재조회에는 참가 조건 외에 GRABBED도 제외한다. IsEngageablePlayer와 적용 위치가 다르다.
// 주요 호출 · ValtanPattern::FindPatternTarget, ValtanPattern::SelectRandomTarget
bool IsTargetable(const SERVER_PLAYER& player)
{
	return player.Is_Human() && 0u != player.iCurrentHp && player.isCombatReady &&
		   LostArk::Shared::PLAYER_ACTION_STATE::DEAD != player.eAction &&
		   LostArk::Shared::PLAYER_ACTION_STATE::FALLING != player.eAction &&
		   LostArk::Shared::PLAYER_ACTION_STATE::GRABBED != player.eAction;
}

// 저장된 NetEntityId를 이번 tick의 players에서 다시 찾아 유효성을 검사한다. 포인터를 장기 저장하지 않는다.
// 호출 · ValtanPattern::UpdatePatternTargetAndAim
SERVER_PLAYER* FindPatternTarget(
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players, const LostArk::Shared::NET_ENTITY_ID netEntityId)
{
	for (auto& [playerId, player] : players)
	{
		(void)playerId;

		if (player.iNetEntityId == netEntityId && IsTargetable(player))
		{
			return &player;
		}
	}

	return nullptr;
}

// 선택/조준 갱신 시 대상을 마지막으로 확인한 위치를 boss에 복사한다. 도약 착지와 포탈 경로가 소비한다.
// 호출 · ValtanPattern::BeginPatternTargetAndAim, ValtanPattern::UpdatePatternTargetAndAim
void RememberPatternTargetPosition(SERVER_WORLD_ENTITY& boss, const SERVER_PLAYER& target)
{
	boss.bHasPatternTargetLastPosition = true;
	boss.fPatternTargetLastPositionX = target.fPositionX;
	boss.fPatternTargetLastPositionY = target.fPositionY;
	boss.fPatternTargetLastPositionZ = target.fPositionZ;
}

// 대상 선택 실패나 패턴 종료 시 마지막 위치의 유효 플래그와 좌표를 함께 비운다.
// 주요 호출 · ValtanPattern::BeginPatternTargetAndAim, ValtanPattern::UpdatePatternTargetAndAim
void ClearPatternTargetPosition(SERVER_WORLD_ENTITY& boss)
{
	boss.bHasPatternTargetLastPosition = false;
	boss.fPatternTargetLastPositionX = 0.f;
	boss.fPatternTargetLastPositionY = 0.f;
	boss.fPatternTargetLastPositionZ = 0.f;
}

// stage 전환 또는 패턴 정리 때 적용했던 stage 높이 보정의 기준 Y로 되돌린다.
// 호출 · ValtanPattern::RestorePatternVerticalOffset, ValtanPattern::EnterPatternStage(ValtanPatternStages.cpp)
void RestorePatternStageVerticalOffset(SERVER_WORLD_ENTITY& boss)
{
	if (boss.bPatternStageVerticalOffsetApplied && std::isfinite(boss.fPatternStageVerticalBaseY))
	{
		boss.fPositionY = boss.fPatternStageVerticalBaseY;
	}

	boss.bPatternStageVerticalOffsetApplied = false;
	boss.fPatternStageVerticalBaseY = 0.f;
}

// stage 보정을 먼저 제거한 뒤 pattern 보정을 제거한다. 진입 때 쌓인 두 보정을 역순으로 해제한다.
// 주요 호출 · CValtanBrain::Fail_Mechanic(ValtanBrain.cpp), CValtanBrain::Update(ValtanBrain.cpp)
void RestorePatternVerticalOffset(SERVER_WORLD_ENTITY& boss)
{
	RestorePatternStageVerticalOffset(boss);

	if (boss.bPatternVerticalOffsetApplied && std::isfinite(boss.fPatternVerticalBaseY))
	{
		boss.fPositionY = boss.fPatternVerticalBaseY;
	}

	boss.bPatternVerticalOffsetApplied = false;
	boss.fPatternVerticalBaseY = 0.f;
}

// 입력한 월드 XZ 지점을 향한 yaw(degree)를 갱신한다. 같은 위치에 가까우면 기존 방향을 유지한다.
// 주요 호출 · ValtanPattern::BeginPatternTargetAndAim, ValtanPattern::UpdatePatternTargetAndAim
void FacePoint(SERVER_WORLD_ENTITY& boss, const float x, const float z)
{
	const float deltaX = x - boss.fPositionX;
	const float deltaZ = z - boss.fPositionZ;

	if (deltaX * deltaX + deltaZ * deltaZ <= 0.000001f)
	{
		return;
	}

	//boss의 yawdegrees를 atan2로 입력 매개 변수로 받은 x, z를 사용해서
	//boss의 yaw degrees를 갱신한다.
	boss.fYawDegrees = std::atan2(deltaX, deltaZ) * RADIANS_TO_DEGREES;
}

// 패턴 시작/추적이 사용할 조준 원점을 결정하고 대상 방향으로 boss yaw를 갱신한다.
// 호출 · ValtanPattern::BeginPatternTargetAndAim, ValtanPattern::UpdatePatternTargetAndAim
void FacePatternTarget(SERVER_WORLD_ENTITY& boss, const BOSS_PATTERN_DEFINITION& pattern, const SERVER_PLAYER& target)
{
	float originX = boss.fPositionX;
	float originZ = boss.fPositionZ;

	if (BOSS_PATTERN_MOTION_KIND::LEAP_TO_ANCHOR == pattern.Motion.eKind && pattern.Motion.bMoveToAnchorBeforeTakeoff)
	{
		// 이륙 전에 중앙 anchor로 이동하는 패턴은 그 anchor를 조준 기준으로 삼는다.
		// 몸체가 이동하는 동안에도 중앙을 기준으로 하는 판정 방향의 원점이 흔들리지 않게 한다.
		originX = pattern.Motion.fLandingX;
		originZ = pattern.Motion.fLandingZ;
	}

	if (!std::isfinite(originX) || !std::isfinite(originZ) || !std::isfinite(target.fPositionX) ||
		!std::isfinite(target.fPositionZ))
	{
		return;
	}

	const float deltaX = target.fPositionX - originX;
	const float deltaZ = target.fPositionZ - originZ;

	// 판단 1. 대상과 조준 원점의 수평 위치가 거의 같으면 방향을 정할 벡터가 없다. 현재 보스가 보던 각도를 그대로 둔다.
	if (deltaX * deltaX + deltaZ * deltaZ <= 0.000001f)
	{
		return;
	}

	boss.fYawDegrees = std::atan2(deltaX, deltaZ) * RADIANS_TO_DEGREES;
}

static bool Compare_PlayerId(const SERVER_PLAYER* left, const SERVER_PLAYER* right)
{
	return left->iPlayerId < right->iPlayerId;
}

// 차용한 후보 포인터 목록을 PlayerId로 정렬한 뒤 patternSequence로 하나를 선택한다.
// 같은 후보 집합과 sequence는 같은 결과를 만들며 암호학적 난수를 제공하는 함수는 아니다.
// 호출 · ValtanPattern::SelectRandomTarget, ValtanPattern::SelectRandomTargetBehind
SERVER_PLAYER* SelectDeterministicRandomTarget(vector<SERVER_PLAYER*>& candidates, const uint32_t patternSequence)
{
	if (candidates.empty())
	{
		return nullptr;
	}

	std::sort(candidates.begin(), candidates.end(), Compare_PlayerId);
	uint64_t random = static_cast<uint64_t>(patternSequence) + 0x9e3779b97f4a7c15ull;
	random ^= random >> 30u;
	random *= 0xbf58476d1ce4e5b9ull;
	random ^= random >> 27u;
	random *= 0x94d049bb133111ebull;
	random ^= random >> 31u;

	return candidates[static_cast<size_t>(random % candidates.size())];
}

// 패턴 시작 시 현재 대상 가능 플레이어만 모아 sequence 기반 선택 함수에 전달한다.
// 호출 · ValtanPattern::BeginPatternTargetAndAim, ValtanPattern::SelectRandomTargetBehind
SERVER_PLAYER* SelectRandomTarget(
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players, const uint32_t patternSequence)
{
	vector<SERVER_PLAYER*> candidates;

	for (auto& [playerId, player] : players)
	{
		(void)playerId;

		if (IsTargetable(player))
		{
			candidates.push_back(&player);
		}
	}

	return SelectDeterministicRandomTarget(candidates, patternSequence);
}

// 시작 방향과 대상 방향의 내적이 음수인 뒤쪽 후보를 먼저 고른다.
// 뒤쪽 후보가 없으면 전체 대상 가능 플레이어의 무작위 선택으로 이어진다.
// 호출 · ValtanPattern::BeginPatternTargetAndAim
SERVER_PLAYER* SelectRandomTargetBehind(
	const SERVER_WORLD_ENTITY& boss,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t patternSequence)
{
	vector<SERVER_PLAYER*> candidates;

	if (std::isfinite(boss.fYawDegrees) && std::isfinite(boss.fPositionX) && std::isfinite(boss.fPositionZ))
	{
		const float yawRadians = boss.fYawDegrees * DEGREES_TO_RADIANS;
		const float forwardX = std::sin(yawRadians);
		const float forwardZ = std::cos(yawRadians);

		for (auto& [playerId, player] : players)
		{
			(void)playerId;

			if (!IsTargetable(player) || !std::isfinite(player.fPositionX) || !std::isfinite(player.fPositionZ))
			{
				continue;
			}

			const float deltaX = player.fPositionX - boss.fPositionX;
			const float deltaZ = player.fPositionZ - boss.fPositionZ;

			// 판단 1. 보스 전방과 대상 위치 방향의 내적이 음수인 참가자만 뒤쪽 후보로 모은다. 그 중에서 고를 대상이 없을 때 전체 대상 가능 목록의 선택으로 돌아간다.
			if (deltaX * forwardX + deltaZ * forwardZ < 0.f)
			{
				candidates.push_back(&player);
			}
		}
	}

	SERVER_PLAYER* selected = SelectDeterministicRandomTarget(candidates, patternSequence);

	return nullptr == selected ? SelectRandomTarget(players, patternSequence) : selected;
}

// BeginPattern이 한 실행의 대상 ID/마지막 위치/시작 방향을 확정한다.
// 대상 정책과 조준 정책은 별개이므로 대상 선택 후 anchor 조준 또는 대상 조준을 적용한다.
// 호출 · ValtanPattern::BeginPattern(ValtanPatternStages.cpp)
void BeginPatternTargetAndAim(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	SERVER_PLAYER* nearestTarget)
{
	SERVER_PLAYER* selected = nullptr;

	switch (pattern.eTargetPolicy)
	{
	case BOSS_PATTERN_TARGET_POLICY::NEAREST_EACH_TICK:
	case BOSS_PATTERN_TARGET_POLICY::LOCK_NEAREST_ON_START:
		selected = nullptr == nearestTarget ? SelectNearestEngageableTarget(boss, players) : nearestTarget;
		break;
	case BOSS_PATTERN_TARGET_POLICY::LOCK_RANDOM_ALIVE_ON_START:
		selected = SelectRandomTarget(players, boss.iPatternSequence);
		break;
	case BOSS_PATTERN_TARGET_POLICY::LOCK_RANDOM_ALIVE_BEHIND_ON_START:
		selected = SelectRandomTargetBehind(boss, players, boss.iPatternSequence);
		break;
	default:
		break;
	}

	boss.iPatternTargetEntityId = nullptr == selected ? LostArk::Shared::INVALID_NET_ENTITY_ID : selected->iNetEntityId;

	if (nullptr != selected)
	{
		RememberPatternTargetPosition(boss, *selected);
	}
	else
	{
		ClearPatternTargetPosition(boss);
	}

	// 판단 1. 표적 ID를 확정했어도 도약의 시선 정책이 앵커를 가리키면 착지점 방향을 사용한다. 표적 선정과 보스가 바라보는 방향은 별개다.
	if (BOSS_PATTERN_AIM_POLICY::FACE_MOTION_ANCHOR == pattern.eAimPolicy &&
		BOSS_PATTERN_MOTION_KIND::LEAP_TO_ANCHOR == pattern.Motion.eKind)
	{
		FacePoint(boss, pattern.Motion.fLandingX, pattern.Motion.fLandingZ);
	}
	else if (
		nullptr != selected && (BOSS_PATTERN_AIM_POLICY::TRACK_TARGET_EACH_TICK == pattern.eAimPolicy ||
								BOSS_PATTERN_AIM_POLICY::LOCK_FACING_ON_START == pattern.eAimPolicy))
	{
		FacePatternTarget(boss, pattern, *selected);
	}
}

static void Apply_Response(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_STAGE_DEFINITION*& stage,
	uint64_t& previousTicks,
	uint64_t& elapsedTicks,
	uint64_t& endTicks,
	const float previousYaw)
{
	if (stage && stage->bHasAimResponseScale && endTicks > previousTicks)
	{
		boss.fYawDegrees = static_cast<float>(LostArk::Shared::KoukuTargetTracking::RotateOnlyYaw(
			previousYaw,
			boss.fYawDegrees,
			elapsedTicks - previousTicks,
			endTicks - previousTicks,
			stage->fAimResponseScale));
	}
}

// Update와 stage 진입 직후 갱신이 현재 정의의 대상/조준 정책을 적용한다.
// stage의 최근접 추적이 우선하며, 조준 종료 tick을 지났으면 저장된 방향을 유지한다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
void UpdatePatternTargetAndAim(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	SERVER_PLAYER* nearestTarget,
	const uint32_t serverTick)
{
	const auto* stage =
		boss.iPatternStageIndex < pattern.Stages.size() ? &pattern.Stages[boss.iPatternStageIndex] : nullptr;
	uint64_t previousTicks = boss.iPatternAimLastElapsedTicks;
	uint64_t elapsedTicks = previousTicks;
	uint64_t endTicks = 0u;

	// 판단 1. 단계 자체에 조준 종료나 반응 배율을 지정했으면 경과 틱으로 단계별 방향을 갱신한다. 패턴 공통 조준만 고집해 단계 동작을 무시하지 않는다.
	if (stage && (stage->bHasAimEnd || stage->bHasAimResponseScale))
	{
		// stage 진입 직후의 조준 갱신은 경과 tick을 0으로 본다.
		// 첫 시뮬레이션 평가는 별도로 세며, 정수 tick의 순환도 StageElapsedTicks가 처리한다.
		elapsedTicks = serverTick == boss.iActionStartTick && boss.iPatternStageFirstEvaluationTick != serverTick
						   ? 0u
						   : StageElapsedTicks(boss, serverTick);

		const auto endMs = stage->bHasAimEnd ? stage->iAimEndMs : stage->iDurationMs;
		endTicks = (static_cast<uint64_t>(endMs) * SERVER_TICK_HZ + 999u) / 1000u;

		if (elapsedTicks >= endTicks)
		{
			return;
		}

		previousTicks = (std::min)(previousTicks, elapsedTicks);
		boss.iPatternAimLastElapsedTicks = elapsedTicks;
	}

	if (boss.iPatternStageIndex < pattern.Stages.size() && pattern.Stages[boss.iPatternStageIndex].bTrackNearestTarget)
	{
		// stage의 최근접 조준은 중앙 이동이 끝난 위치를 포함한 현재 몸체 원점을 사용한다.
		SERVER_PLAYER* selected = SelectNearestEngageableTarget(boss, players);
		boss.iPatternTargetEntityId =
			nullptr == selected ? LostArk::Shared::INVALID_NET_ENTITY_ID : selected->iNetEntityId;

		if (nullptr != selected)
		{
			RememberPatternTargetPosition(boss, *selected);

			const float previousYaw = boss.fYawDegrees;

			FacePoint(boss, selected->fPositionX, selected->fPositionZ);
			Apply_Response(boss, stage, previousTicks, elapsedTicks, endTicks, previousYaw);
		}
		else
		{
			ClearPatternTargetPosition(boss);
		}

		return;
	}

	if (BOSS_PATTERN_TARGET_POLICY::NEAREST_EACH_TICK == pattern.eTargetPolicy)
	{
		boss.iPatternTargetEntityId =
			nullptr == nearestTarget ? LostArk::Shared::INVALID_NET_ENTITY_ID : nearestTarget->iNetEntityId;
	}

	SERVER_PLAYER* patternTarget = FindPatternTarget(players, boss.iPatternTargetEntityId);

	if (nullptr != patternTarget)
	{
		RememberPatternTargetPosition(boss, *patternTarget);
	}

	if (((stage && stage->bTrackPatternTarget) ||
		 BOSS_PATTERN_AIM_POLICY::TRACK_TARGET_EACH_TICK == pattern.eAimPolicy) &&
		nullptr != patternTarget)
	{
		const float previousYaw = boss.fYawDegrees;

		FacePatternTarget(boss, pattern, *patternTarget);
		Apply_Response(boss, stage, previousTicks, elapsedTicks, endTicks, previousYaw);
	}
}

NS_END
