// 패턴 시계와 기믹 실행 기록을 담당한다.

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

NS_BEGIN(LostArk::Server::ValtanPattern)

// 패턴 이름 대신 게시된 이동 종류로 도약 여부를 판정한다.
// 첫 stage에서 상승하고, 지정된 이동 stage에서 하강하며 그 사이에는 정점을 유지한다.
// 호출 · ValtanPattern::BeginPattern(ValtanPatternStages.cpp)
bool Is_LeapPattern(const BOSS_PATTERN_DEFINITION& pattern)
{
	return BOSS_PATTERN_MOTION_KIND::LEAP_TO_ANCHOR == pattern.Motion.eKind ||
		   BOSS_PATTERN_MOTION_KIND::LEAP_TO_TARGET == pattern.Motion.eKind;
}

// Configure_PortalMotion이 현재 stage에 포탈 전용 이동 상태를 열지 결정하는 분류다.
// 호출 · CValtanBrain::Configure_PortalMotion(ValtanBrain.cpp)
bool Is_PortalMotion(const BOSS_PATTERN_STAGE_MOTION_KIND kind)
{
	return BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH == kind ||
		   BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_CROSS_ARENA == kind;
}

// EnterPatternStage가 다음 평가 tick을 예약한다. 미설정을 뜻하는 0은 반환하지 않는다.
// 호출 · ValtanPattern::EnterPatternStage(ValtanPatternStages.cpp)
uint32_t NextServerTickSkippingReservedZero(const uint32_t serverTick)
{
	return (numeric_limits<uint32_t>::max)() == serverTick ? 1u : serverTick + 1u;
}

// 표시되는 누적 피해 진행도가 바뀔 때 전투 snapshot revision을 진행시킨다. 0은 예약한다.
// 호출 · ValtanPattern::SetPatternBossResponseState
uint32_t NextBossCombatRevision(const uint32_t revision) noexcept
{
	return (numeric_limits<uint32_t>::max)() == revision ? 1u : revision + 1u;
}

// stage 진입/패턴 시작/종료가 호출하는 누적 피해 응답 상태의 공통 갱신 경계다.
// 임계값까지 잘라 표시한 진행도나 임계값 자체가 달라질 때만 BossCombat revision을 바꾼다.
// 주요 호출 · CValtanBrain::Update(ValtanBrain.cpp), ValtanPattern::BeginPattern(ValtanPatternStages.cpp)
void SetPatternBossResponseState(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_BOSS_RESPONSE_KIND kind,
	const uint32_t threshold,
	const uint32_t accumulatedHealthDamage,
	const bool published)
{
	const bool previousActive =
		BOSS_PATTERN_BOSS_RESPONSE_KIND::ACCUMULATED_HEALTH_DAMAGE == boss.ePatternBossResponseKind;
	const uint32_t previousThreshold = previousActive ? boss.iPatternBossResponseThreshold : 0u;
	const uint32_t previousProgress =
		previousActive ? (std::min)(boss.iPatternBossResponseAccumulatedHealthDamage, previousThreshold) : 0u;

	boss.ePatternBossResponseKind = kind;
	boss.iPatternBossResponseThreshold = threshold;
	boss.iPatternBossResponseAccumulatedHealthDamage = accumulatedHealthDamage;
	boss.bPatternBossResponsePublished = published;

	const bool currentActive = BOSS_PATTERN_BOSS_RESPONSE_KIND::ACCUMULATED_HEALTH_DAMAGE == kind;
	const uint32_t currentThreshold = currentActive ? threshold : 0u;
	const uint32_t currentProgress = currentActive ? (std::min)(accumulatedHealthDamage, currentThreshold) : 0u;

	if (previousProgress != currentProgress || previousThreshold != currentThreshold)
	{
		boss.BossCombat.iStateRevision = NextBossCombatRevision(boss.BossCombat.iStateRevision);
	}
}

// Update와 조준 갱신이 공유하는 stage 평가 횟수다.
// 첫 평가 tick부터 현재 tick까지를 세며, 시작 직후 평가 포함 여부는 EnterPatternStage가 정한다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp), ValtanPattern::UpdatePatternTargetAndAim(ValtanPatternTargets.cpp)
uint64_t StageElapsedTicks(const SERVER_WORLD_ENTITY& boss, const uint32_t serverTick)
{
	const uint32_t firstTick = boss.iPatternStageFirstEvaluationTick;

	if (0u == firstTick || 0u == serverTick)
	{
		return 0u;
	}

	// 0은 예약값이므로 UINT32_MAX 다음은 1이다.
	// 이 순환 규칙으로 지난 tick 수를 세고 첫 평가 tick도 포함한다.
	const uint64_t ageTicks =
		serverTick >= firstTick
			? static_cast<uint64_t>(serverTick - firstTick)
			: static_cast<uint64_t>((numeric_limits<uint32_t>::max)() - firstTick) + static_cast<uint64_t>(serverTick);

	return ageTicks + 1u;
}

// 30Hz tick과 저작 ms를 각각 1000 및 30배 해 같은 단위의 정수로 비교한다.
// 예약 판정/마감의 경계에서 소수점 누적 오차를 피하고 곱셈은 64bit로 수행한다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
bool HasElapsedMilliseconds(const uint64_t elapsedTicks, const uint32_t milliseconds)
{
	return static_cast<uint64_t>(elapsedTicks) * MILLISECONDS_PER_SECOND >=
		   static_cast<uint64_t>(milliseconds) * SERVER_TICK_HZ;
}

// Advance_ArenaBreakLeap이 직접 위치를 갱신할 이륙/이동 stage인지 검사한다.
// 호출 · ValtanPattern::Advance_ArenaBreakLeap
bool Is_LeapArcStage(const SERVER_WORLD_ENTITY& boss)
{
	return boss.fPatternLeapApexHeight > 0.f && (LEAP_TAKEOFF_STAGE_INDEX == boss.iPatternStageIndex ||
												 boss.iPatternLeapTravelStageIndex == boss.iPatternStageIndex);
}

// 저작한 부분 시간 구간을 0~1 진행률로 바꾼다.
// 잘못된 구간이나 비유한 경과 시간은 끝값으로 처리하여 나눗셈을 막는다.
// 호출 · ValtanPattern::Advance_ArenaBreakLeap
float StageWindowRatio(const SERVER_WORLD_ENTITY& boss, const uint32_t startMs, const uint32_t endMs)
{
	if (startMs >= endMs)
	{
		return 1.f;
	}

	if (!std::isfinite(boss.fActionElapsedSeconds))
	{
		return 1.f;
	}

	const float elapsedMs = (std::max)(0.f, boss.fActionElapsedSeconds * MILLISECONDS_PER_SECOND);

	return (std::min)(1.f,
					  (std::max)(0.f, (elapsedMs - static_cast<float>(startMs)) / static_cast<float>(endMs - startMs)));
}

// 이륙 stage에서는 제자리에서 상승하고, 이동 stage에서는 착지점으로 가며 내려온다.
// X/Z는 선형 보간하고 Y는 정점에서 착지점까지 제곱 진행률로 보간한다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp), ValtanPattern::EnterPatternStage(ValtanPatternStages.cpp)
void Advance_ArenaBreakLeap(SERVER_WORLD_ENTITY& boss)
{
	if (!Is_LeapArcStage(boss))
	{
		return;
	}

	const float apex = boss.fLeapApexHeight;

	if (LEAP_TAKEOFF_STAGE_INDEX == boss.iPatternStageIndex)
	{
		if (boss.bPatternMoveToAnchorBeforeTakeoff)
		{
			const float elapsedMs = boss.fActionElapsedSeconds * 1000.f;
			const float moveRatio =
				std::clamp(elapsedMs / static_cast<float>(boss.iPatternLeapTakeoffStartMs), 0.f, 1.f);

			boss.fPositionX = boss.fLeapOriginX + (boss.fLeapLandingX - boss.fLeapOriginX) * moveRatio;
			boss.fPositionY = boss.fLeapOriginY + (boss.fLeapLandingY - boss.fLeapOriginY) * moveRatio;
			boss.fPositionZ = boss.fLeapOriginZ + (boss.fLeapLandingZ - boss.fLeapOriginZ) * moveRatio;

			// 판단 1. 이륙 전에 앵커로 이동하는 설정이라면 앵커 도달 전에는 상승을 시작하지 않는다. 이동 구간의 경과를 같은 프레임의 도약 높이에 중복 반영하지 않는다.
			if (moveRatio < 1.f)
			{
				return;
			}

			boss.fLeapOriginX = boss.fLeapLandingX;
			boss.fLeapOriginY = boss.fLeapLandingY;
			boss.fLeapOriginZ = boss.fLeapLandingZ;
		}

		const float ratio = StageWindowRatio(boss, boss.iPatternLeapTakeoffStartMs, boss.iPatternLeapTakeoffEndMs);
		boss.fPositionX = boss.fLeapOriginX;
		boss.fPositionZ = boss.fLeapOriginZ;
		boss.fPositionY = boss.fLeapOriginY + apex * ratio;
		return;
	}

	const float ratio = StageWindowRatio(boss, boss.iPatternLeapTravelStartMs, boss.iPatternLeapTravelEndMs);
	boss.fPositionX = boss.fLeapOriginX + (boss.fLeapLandingX - boss.fLeapOriginX) * ratio;
	boss.fPositionZ = boss.fLeapOriginZ + (boss.fLeapLandingZ - boss.fLeapOriginZ) * ratio;

	const float apexY = boss.fLeapOriginY + apex;
	boss.fPositionY = apexY + (boss.fLeapLandingY - apexY) * ratio * ratio;
}

// 대기/추적/사망 action이 달라질 때만 경과 시간을 초기화한다.
// 같은 action으로의 반복 요청은 시작 tick을 다시 쓰지 않는다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp), ValtanPattern::FinishPattern(ValtanPatternStages.cpp)
void Transition(SERVER_WORLD_ENTITY& boss, const SERVER_ENTITY_ACTION action, const uint32_t serverTick)
{
	if (boss.eAction == action)
	{
		return;
	}

	boss.eAction = action;
	boss.fActionElapsedSeconds = 0.f;
	boss.iActionStartTick = 0u == serverTick ? 1u : serverTick;
}

// FailMechanic이 재예약 전에 대기열 안의 동일 stable pattern ID를 검사한다.
// 호출 · ValtanPattern::FailMechanic
bool ContainsPatternId(const vector<string>& ids, const string& patternId)
{
	return ids.end() != std::find(ids.begin(), ids.end(), patternId);
}

// 기믹 상태 전이와 선택 기록이 boss 소유의 실행 기록을 pattern ID로 찾는다.
// 반환 포인터는 해당 vector 요소를 차용하며 vector 재배치 이후까지 보관하면 안 된다.
// 실행 중인 보스에서 지정한 발생 기록을 찾아 후속 판정에 돌려준다. 수정 가능한 포인터는 보스 상태가 소유한다.
SERVER_BOSS_MECHANIC_OCCURRENCE* FindMechanicOccurrence(SERVER_WORLD_ENTITY& boss, const string& patternId)
{
	const auto found = ranges::find(
		boss.MechanicOccurrences.begin(),
		boss.MechanicOccurrences.end(),
		patternId,
		&SERVER_BOSS_MECHANIC_OCCURRENCE::strPatternId);

	return boss.MechanicOccurrences.end() == found ? nullptr : &*found;
}

// 기믹 상태 전이와 선택 기록이 boss 소유의 실행 기록을 pattern ID로 찾는다.
// 반환 포인터는 해당 vector 요소를 차용하며 vector 재배치 이후까지 보관하면 안 된다.
// 보스 상태를 변경하지 않는 경로에서 같은 기믹 발생을 찾는다. 결과는 보스가 소유하는 기록의 const 포인터다.
const SERVER_BOSS_MECHANIC_OCCURRENCE* FindMechanicOccurrence(const SERVER_WORLD_ENTITY& boss, const string& patternId)
{
	const auto found = ranges::find(
		boss.MechanicOccurrences.begin(),
		boss.MechanicOccurrences.end(),
		patternId,
		&SERVER_BOSS_MECHANIC_OCCURRENCE::strPatternId);

	return boss.MechanicOccurrences.end() == found ? nullptr : &*found;
}

// BeginPattern이 pattern sequence를 발급한 뒤 QUEUED 기록을 ACTIVE로 전환한다.
// 해당 기록이 없거나 이미 다른 상태이면 변경하지 않는다.
// 호출 · ValtanPattern::BeginPattern(ValtanPatternStages.cpp)
void MarkMechanicActive(SERVER_WORLD_ENTITY& boss, const string& patternId, const uint32_t serverTick)
{
	SERVER_BOSS_MECHANIC_OCCURRENCE* occurrence = FindMechanicOccurrence(boss, patternId);

	if (nullptr == occurrence || SERVER_BOSS_MECHANIC_STATE::QUEUED != occurrence->eState)
	{
		return;
	}

	occurrence->eState = SERVER_BOSS_MECHANIC_STATE::ACTIVE;
	occurrence->iStartedTick = serverTick;
	occurrence->iPatternSequence = boss.iPatternSequence;
}

// FinishPattern이 정상 종료한 현재 sequence와 일치하는 ACTIVE 기록만 완료한다.
// 이전 실행이나 다른 sequence의 기록을 완료 처리하지 않는다.
// 호출 · ValtanPattern::FinishPattern(ValtanPatternStages.cpp)
void CompleteActiveMechanic(SERVER_WORLD_ENTITY& boss, const string& patternId, const uint32_t serverTick)
{
	SERVER_BOSS_MECHANIC_OCCURRENCE* occurrence = FindMechanicOccurrence(boss, patternId);

	if (nullptr == occurrence || SERVER_BOSS_MECHANIC_STATE::ACTIVE != occurrence->eState ||
		occurrence->iPatternSequence != boss.iPatternSequence)
	{
		return;
	}

	occurrence->eState = SERVER_BOSS_MECHANIC_STATE::COMPLETED;
	occurrence->eFailure = SERVER_BOSS_MECHANIC_FAILURE::NONE;
	occurrence->iFinishedTick = serverTick;
}

// 패턴 취소와 외부 실패 통지가 공유하는 기믹 기록 갱신이다.
// 대상 부재는 재예약하고, 그 밖의 기록된 실패는 reset이 필요한 상태로 남긴다.
// 주요 호출 · CValtanBrain::Fail_Mechanic(ValtanBrain.cpp), CValtanBrain::Update(ValtanBrain.cpp)
void FailMechanic(
	SERVER_WORLD_ENTITY& boss,
	const string& patternId,
	const SERVER_BOSS_MECHANIC_FAILURE failure,
	const uint32_t serverTick)
{
	SERVER_BOSS_MECHANIC_OCCURRENCE* occurrence = FindMechanicOccurrence(boss, patternId);

	if (SERVER_BOSS_MECHANIC_FAILURE::NO_VALID_TARGET == failure)
	{
		// 판단 1. 대상이 일시적으로 없어진 경우에는 기믹 정의 손상으로 기록하지 않는다.
		// 소유 중인 체력 기믹은 대기열 맨 앞에 다시 넣고, 순서형 커서는 FinishPattern이 보존한다.
		// 이후 대상이 다시 허용되면 같은 실행 항목을 재시도한다.
		if (nullptr != occurrence && (SERVER_BOSS_MECHANIC_STATE::ACTIVE == occurrence->eState ||
									  SERVER_BOSS_MECHANIC_STATE::QUEUED == occurrence->eState))
		{
			occurrence->eState = SERVER_BOSS_MECHANIC_STATE::QUEUED;
			occurrence->eFailure = SERVER_BOSS_MECHANIC_FAILURE::NONE;
			occurrence->iStartedTick = 0u;
			occurrence->iFinishedTick = 0u;
			occurrence->iPatternSequence = 0u;

			if (!ContainsPatternId(boss.PendingPatternIds, patternId))
			{
				boss.PendingPatternIds.insert(boss.PendingPatternIds.begin(), patternId);
			}
		}

		return;
	}

	if (nullptr == occurrence || SERVER_BOSS_MECHANIC_STATE::FAILED_REQUIRES_RESET == occurrence->eState)
	{
		return;
	}

	occurrence->eState = SERVER_BOSS_MECHANIC_STATE::FAILED_REQUIRES_RESET;
	occurrence->eFailure = failure;
	occurrence->iFinishedTick = serverTick;
	boss.bMechanicLedgerRequiresReset = true;
}

NS_END
