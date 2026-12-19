// 단계 진입·후속 분기·종료을 담당한다.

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

NS_BEGIN(LostArk::Server::ValtanPattern)

// 시간 만료만으로는 이벤트 진입 전용 stage에 들어가지 않는다.
// 다음 순번부터 Is_EventEnteredStage인 항목을 건너뛰고 일반 시간 진행 stage를 찾는다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
uint32_t NextClockStageIndex(const BOSS_PATTERN_DEFINITION& pattern, const uint32_t currentStageIndex)
{
	uint32_t next = currentStageIndex + 1u;

	while (next < pattern.Stages.size() && Is_EventEnteredStage(pattern.Stages[next].eStageKind))
	{
		++next;
	}

	return next;
}

// EnterPatternStage가 내부 stage 종류를 기존 복제 action으로 변환한다.
// 호출 · ValtanPattern::EnterPatternStage
SERVER_ENTITY_ACTION ToServerAction(const BOSS_PATTERN_STAGE_KIND kind)
{
	switch (kind)
	{
	case BOSS_PATTERN_STAGE_KIND::WINDUP:
		return SERVER_ENTITY_ACTION::PATTERN_WINDUP;
	case BOSS_PATTERN_STAGE_KIND::ACTIVE:
		return SERVER_ENTITY_ACTION::PATTERN_ACTIVE;
	case BOSS_PATTERN_STAGE_KIND::RECOVERY:
		return SERVER_ENTITY_ACTION::PATTERN_RECOVERY;
	case BOSS_PATTERN_STAGE_KIND::PART_BREAK:
		// PART_BREAK는 공격이 아니라 반응이므로 복제 action은 기존 회복 상태를 사용한다.
		return SERVER_ENTITY_ACTION::PATTERN_RECOVERY;
	case BOSS_PATTERN_STAGE_KIND::GROGGY:
		// GROGGY의 저작 action은 계속 재생하므로 복제 action은 활성 상태를 사용한다.
		// 갑옷 파괴 창 여부는 Server의 별도 stage 상태로 관리한다.
		return SERVER_ENTITY_ACTION::PATTERN_ACTIVE;
	default:
		return SERVER_ENTITY_ACTION::PATTERN_WINDUP;
	}
}

// EnterPatternStage가 이전 돌진 stage의 끝점을 먼저 확정한다. 잠기지 않은 경로나 잘못된 수치는 건너뛴다.
// 호출 · ValtanPattern::EnterPatternStage
void CompletePortalTargetRushAtDeadline(SERVER_WORLD_ENTITY& boss)
{
	if (!boss.bPortalMotionActive || !boss.bPortalRushTargetLocked ||
		BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH != boss.ePatternStageMotionKind ||
		0u == boss.iPatternStageDurationMs || !std::isfinite(boss.fActionElapsedSeconds) ||
		!std::isfinite(boss.fPortalStartX) || !std::isfinite(boss.fPortalStartZ) ||
		!std::isfinite(boss.fPortalRushDistanceM) || boss.fPortalRushDistanceM <= 0.f ||
		!std::isfinite(boss.fYawDegrees))
	{
		return;
	}

	const float durationSeconds = static_cast<float>(boss.iPatternStageDurationMs) * MILLISECONDS_TO_SECONDS;

	if (boss.fActionElapsedSeconds + 0.0001f < durationSeconds)
	{
		return;
	}

	// Brain의 stage 전환은 GameRoom의 일반 이동 처리보다 먼저 일어난다.
	// 마감에 남은 마지막 이동을 여기서 끝점으로 확정하여 다음 stage가 완료 위치에서 시작하게 한다.
	const float yawRadians = boss.fYawDegrees * DEGREES_TO_RADIANS;
	boss.fPositionX = boss.fPortalStartX + std::sin(yawRadians) * boss.fPortalRushDistanceM;
	boss.fPositionZ = boss.fPortalStartZ + std::cos(yawRadians) * boss.fPortalRushDistanceM;
}

// 공개 wrapper를 거쳐 GameRoom의 stage action commit에서 호출한다.
// 마지막 대상 위치를 기준으로 방향과 포탈 끝점을 한 번 잠그며 경로가 성립하지 않으면 false다.
//포탈의 시작 위치를 stage가 시작할 때 target의 위치로 고정한다.
// 호출 · CValtanBrain::Lock_PortalTargetRushAtStageStart(ValtanBrain.cpp)
bool LockPortalTargetRushAtStageStart(SERVER_WORLD_ENTITY& boss)
{
	// 판단 1. 이미 boss의 portal rush target이 locked되어있어서, 다시 target을 설정할 필요가 없는 경우
	if (boss.bPortalRushTargetLocked)
	{
		return true;
	}

	//portalmotion이 active되어있지 않거나, pattern stage motion kind가
	//portal target rush가 아니거나, pattern target의 last position을 가지지 못했거나
	//boss의 x z, yaw degrees, pattern target의 last position x z,
	//portal rush speed meter per second portal rush distance가 isfinite가 아닐 경우
	//그리고 boss의 portalrushspeed meter per second가 0.f와 작거나 같을 경우에 return false
	//굳이 이렇게까지? 조건을 걸었으면, 그 근거가 될만한 명분이 반드시 존재해야 하는데,
	//어떤 명분이 존재하는 거지?
	if (!boss.bPortalMotionActive ||
		BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH != boss.ePatternStageMotionKind ||
		!boss.bHasPatternTargetLastPosition || !std::isfinite(boss.fPositionX) || !std::isfinite(boss.fPositionZ) ||
		!std::isfinite(boss.fYawDegrees) || !std::isfinite(boss.fPatternTargetLastPositionX) ||
		!std::isfinite(boss.fPatternTargetLastPositionZ) || !std::isfinite(boss.fPortalRushSpeedMps) ||
		boss.fPortalRushSpeedMps <= 0.f || !std::isfinite(boss.fPortalRushDistanceM) ||
		boss.fPortalRushDistanceM <= 0.f)
	{
		return false;
	}

	// 포탈 쌍이 stage 전환에 맞춰 생성되므로 그 경계를 복제하기 전에 방향과 끝점을 고정한다.
	// retargetDelayMs는 이동과 판정의 시작을 늦추며, 경로 선택 자체를 늦추지는 않는다.
	if (boss.bHasPatternTargetLastPosition)
	{
		//facepoint를 target의 last position x, z로 고정한다.
		FacePoint(boss, boss.fPatternTargetLastPositionX, boss.fPatternTargetLastPositionZ);
	}

	boss.fPortalStartX = boss.fPositionX;
	boss.fPortalStartZ = boss.fPositionZ;

	const float yawRadians = boss.fYawDegrees * DEGREES_TO_RADIANS;
	const float portalEndX = boss.fPortalStartX + std::sin(yawRadians) * boss.fPortalRushDistanceM;
	const float portalEndZ = boss.fPortalStartZ + std::cos(yawRadians) * boss.fPortalRushDistanceM;

	if (!std::isfinite(portalEndX) || !std::isfinite(portalEndZ))
	{
		return false;
	}

	boss.fPortalEndX = portalEndX;
	boss.fPortalEndZ = portalEndZ;
	//이 lasthitsample이 의미하는 바는 뭘까?
	boss.fPortalLastHitSampleX = boss.fPortalStartX;
	boss.fPortalLastHitSampleZ = boss.fPortalStartZ;
	boss.bPortalRushTargetLocked = true;

	return true;
}

// 패턴 시작/시간 만료/이벤트 분기가 공통으로 호출하는 stage 진입 경계다.
// 이전 stage 결과와 높이를 정리하고 정의를 boss 실행 상태에 복사한 뒤 판정 소비 횟수와 대상 이력을 초기화한다.
// stage ID는 저장 식별자이고 stageIndex는 현재 정의 vector를 읽는 실행 위치다.
// 주요 호출 · ValtanPattern::ApplyStageBranch, ValtanPattern::BeginPattern
void EnterPatternStage(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	const uint32_t stageIndex,
	const uint32_t serverTick,
	const bool evaluatesOnEntryTick)
{
	CompletePortalTargetRushAtDeadline(boss);
	RestorePatternStageVerticalOffset(boss);

	const string previousActionId = boss.strActionId;

	if (!previousActionId.empty())
	{
		CBossCombatRuntime::Discard_PatternOutcomes(boss, previousActionId);
	}

	boss.iPatternStageIndex = stageIndex;
	boss.strPatternStageId = stage.strStageId;
	boss.iPatternStageDurationMs = stage.iDurationMs;
	boss.iPatternAimLastElapsedTicks = 0u;
	boss.iPatternStageFirstEvaluationTick =
		evaluatesOnEntryTick ? serverTick : NextServerTickSkippingReservedZero(serverTick);
	boss.fPatternStageOriginX = boss.fPositionX;
	boss.fPatternStageOriginZ = boss.fPositionZ;
	boss.fPatternStageOriginYawDegrees = boss.fYawDegrees;
	boss.iAppliedPatternStageSpawnWaveCount = 0u;
	boss.ePatternStageMotionKind = stage.Motion.eKind;
	boss.PortalStageHitTargets.clear();
	boss.PatternActiveWindowHitTargets.clear();
	CValtanBrain::Configure_PortalMotion(boss, stage);
	boss.strActionId = stage.strActionId;
	boss.strDamageProfileId = stage.strDamageProfileId;
	boss.ePatternHitShape = stage.eHitShape;
	boss.ePatternPlayerResponse = stage.ePlayerResponse;
	boss.ePatternAttachmentSlot = stage.eAttachmentSlot;
	boss.ePatternPartDamagePolicy = stage.ePartDamagePolicy;
	boss.bPatternHasCounterProxy = stage.bHasCounterProxy;
	boss.ePatternCounterProxyKind = stage.eCounterProxyKind;
	boss.fPatternCounterProxyForwardOffsetM = stage.fCounterProxyForwardOffsetM;
	boss.fPatternCounterProxyRightOffsetM = stage.fCounterProxyRightOffsetM;
	boss.fPatternCounterProxyRadiusM = stage.fCounterProxyRadiusM;
	boss.fPatternCounterProxyArcDegrees = stage.fCounterProxyArcDegrees;
	SetPatternBossResponseState(
		boss,
		stage.eBossResponseKind,
		stage.iBossResponseThreshold,
		boss.iPatternBossResponseAccumulatedHealthDamage,
		boss.bPatternBossResponsePublished);
	boss.fPatternHitOuterRadius = stage.fHitOuterRadius;
	boss.fPatternHitInnerRadius = stage.fHitInnerRadius;
	boss.fPatternHitAngleDegrees = stage.fHitAngleDegrees;
	boss.fPatternHitLength = stage.fHitLength;
	boss.fPatternHitHalfWidth = stage.fHitHalfWidth;
	boss.iPatternHitCount = stage.iHitCount;
	boss.iPatternHitIntervalMs = stage.iHitIntervalMs;
	boss.iPatternHitDelayMs = stage.iHitDelayMs;
	boss.iAppliedPatternHitCount = 0u;
	boss.ePatternHitAnchorKind = stage.eHitAnchorKind;
	boss.fPatternHitAnchorForwardOffsetM = stage.fHitAnchorForwardOffsetM;
	boss.fPatternHitAnchorRightOffsetM = stage.fHitAnchorRightOffsetM;
	boss.fPatternHitAnchorYawOffsetDegrees = stage.fHitAnchorYawOffsetDegrees;
	boss.ePatternHitActivationKind = stage.eHitActivationKind;
	boss.iPatternHitActivationStartMs = stage.iHitActivationStartMs;
	boss.iPatternHitActivationLifetimeMs = stage.iHitActivationLifetimeMs;
	boss.bPatternWallContact = stage.bWallContact;
	boss.bPatternPiercesCover = stage.bPiercesCover;
	boss.fPatternPushRangeM = stage.fPushRangeM;
	boss.iPatternPushMs = stage.iPushMs;
	boss.bPatternKnockdown = stage.bKnockdown;
	boss.iPatternDownMs = stage.iDownMs;
	boss.bPatternGroggy = BOSS_PATTERN_STAGE_KIND::GROGGY == stage.eStageKind;
	boss.bPatternChargeImpact = stage.bChargeImpact;

	const float durationSeconds = static_cast<float>(stage.iDurationMs) * MILLISECONDS_TO_SECONDS;
	boss.fPatternForcedMotionSpeed =
		BOSS_PATTERN_STAGE_MOTION_KIND::FORWARD == stage.Motion.eKind && durationSeconds > 0.f
			? stage.Motion.fDistance / durationSeconds
			: 0.f;
	boss.PatternStageRootMotion = BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH == stage.Motion.eKind
									  ? vector<ROOT_MOTION_SAMPLE>{}
									  : stage.Motion.RootMotion;
	boss.eAction = ToServerAction(stage.eStageKind);
	boss.fActionElapsedSeconds = 0.f;
	boss.iActionStartTick = 0u == serverTick ? 1u : serverTick;

	if (boss.fPatternLeapApexHeight > 0.f && LEAP_TAKEOFF_STAGE_INDEX == stageIndex)
	{
		boss.fLeapOriginX = boss.fPositionX;
		boss.fLeapOriginY = boss.fPositionY;
		boss.fLeapOriginZ = boss.fPositionZ;
		boss.fLeapApexHeight = boss.fPatternLeapApexHeight;
		boss.MovePath.clear();
	}
	else if (boss.fPatternLeapApexHeight > 0.f && stageIndex < boss.iPatternLeapTravelStageIndex)
	{
		// 하강 stage 전까지 공중 대기 stage는 같은 정점 높이와 수평 원점을 유지한다.
		boss.fPositionX = boss.fLeapOriginX;
		boss.fPositionY = boss.fLeapOriginY + boss.fLeapApexHeight;
		boss.fPositionZ = boss.fLeapOriginZ;
	}
	else if (boss.fLeapApexHeight > 0.f && stageIndex > boss.iPatternLeapTravelStageIndex)
	{
		// 하강 stage를 떠날 때 착지점을 한 번 확정한다.
		// 이후 stage마다 이 위치를 다시 적용하면 후속 이동을 되돌리므로 정점 상태도 해제한다.
		boss.fPositionX = boss.fLeapLandingX;
		boss.fPositionY = boss.fLeapLandingY;
		boss.fPositionZ = boss.fLeapLandingZ;
		boss.fLeapApexHeight = 0.f;
	}

	Advance_ArenaBreakLeap(boss);

	if (BOSS_PATTERN_STAGE_MOTION_KIND::TO_ARENA_CENTER == stage.Motion.eKind)
	{
		// 판단 1. 명시적인 조준 시간 구간은 중앙으로 이동하는 동안에도 방향 갱신을 제어한다.
		// 특히 endMs=0인 후속 구간은 stage 진입만으로 다시 목표를 바라보면 안 된다.
		if (!stage.bHasAimEnd && !stage.bHasAimResponseScale)
		{
			FacePoint(boss, boss.fSpawnPositionX, boss.fSpawnPositionZ);
		}

		boss.fPatternStageOriginX = boss.fPositionX;
		boss.fPatternStageOriginZ = boss.fPositionZ;
		boss.fPatternStageOriginYawDegrees = boss.fYawDegrees;
		boss.MovePath.clear();
		boss.PatternStageRootMotion.clear();
	}

	if (0.f != stage.fVerticalOffsetM)
	{
		boss.fPatternStageVerticalBaseY = boss.fPositionY;
		boss.fPositionY = boss.fPatternStageVerticalBaseY + stage.fVerticalOffsetM;
		boss.bPatternStageVerticalOffsetApplied = true;
	}
}

// 선택 성공 또는 피날레 재시작이 실행 revision과 새 sequence를 확정하고 첫 stage에 진입한다.
// Catalog에서 검증된 비어 있지 않은 Stages가 입력 전제이며, 재사용 대기는 선택 시도가 아닌 이 지점에서 시작한다.
// 호출 · CValtanBrain::Restart_FinaleCycle(ValtanBrain.cpp), CValtanBrain::Update(ValtanBrain.cpp)
void BeginPattern(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	SERVER_PLAYER* nearestTarget,
	const LostArk::Shared::GameplayDataRevision& definitionRevision,
	const uint32_t serverTick)
{
	// 이전 실행이 취소되었더라도 높이 보정과 반응 누적 상태를 새 패턴에 넘기지 않는다.
	// 일반 종료는 FinishPattern에서 정리하며, 여기서는 직접 재진입 경로도 같은 초기 상태로 맞춘다.
	RestorePatternVerticalOffset(boss);
	SetPatternBossResponseState(boss, BOSS_PATTERN_BOSS_RESPONSE_KIND::NONE, 0u, 0u, false);
	boss.bAutomaticPatternSequencePausedForRevive = false;
	boss.iAutomaticPatternSequencePauseLastTick = 0u;
	boss.PinnedDefinitionRevision = definitionRevision;
	boss.PatternTerminalReceipt = {};
	boss.iGrabExecutionCommittedPatternSequence = 0u;
	boss.iGrabExecutionCommittedStageIndex = 0u;
	boss.strPatternId = pattern.strPatternId;
	boss.iPatternStartTick = 0u == serverTick ? 1u : serverTick;
	boss.bPatternInvulnerable = pattern.bInvulnerableWhileRunning;
	boss.bPatternMoveToAnchorBeforeTakeoff = pattern.Motion.bMoveToAnchorBeforeTakeoff;
	boss.fPatternMinimumRange = pattern.fMinimumRange;
	boss.fPatternMaximumRange = pattern.fMaximumRange;

	if (0.f != pattern.fVerticalOffsetM)
	{
		boss.fPatternVerticalBaseY = boss.fPositionY;
		boss.fPositionY = boss.fPatternVerticalBaseY + pattern.fVerticalOffsetM;
		boss.bPatternVerticalOffsetApplied = true;
	}

	StartPatternCooldown(boss, pattern, serverTick);
	boss.iPatternSequence =
		boss.iPatternSequence == (numeric_limits<uint32_t>::max)() ? 1u : boss.iPatternSequence + 1u;
	MarkMechanicActive(boss, pattern.strPatternId, serverTick);

	if (boss.strLastPatternId == pattern.strPatternId)
	{
		++boss.iConsecutivePatternUses;
	}
	else
	{
		boss.strLastPatternId = pattern.strPatternId;
		boss.iConsecutivePatternUses = 1u;
	}

	// 대상 위치로 도약하는 패턴은 먼저 대상을 선택해야 그 위치를 착지점으로 저장할 수 있다.
	BeginPatternTargetAndAim(boss, pattern, players, nearestTarget);

	// 판단 1. LEAP_TO_TARGET은 저장한 대상 위치를, 나머지 도약은 저작된 착지 anchor를 사용한다.
	// 대상 위치가 없는 도약도 저작 anchor로 진행한다. 비도약 패턴은 도약 상태를 초기화한다.
	if (BOSS_PATTERN_MOTION_KIND::LEAP_TO_TARGET == pattern.Motion.eKind && boss.bHasPatternTargetLastPosition)
	{
		boss.fLeapLandingX = boss.fPatternTargetLastPositionX;
		boss.fLeapLandingY = boss.fPatternTargetLastPositionY;
		boss.fLeapLandingZ = boss.fPatternTargetLastPositionZ;
		boss.fPatternLeapApexHeight = pattern.Motion.fApexHeight;
		boss.iPatternLeapTravelStageIndex = pattern.Motion.iTravelStageIndex;
		boss.iPatternLeapTakeoffStartMs = pattern.Motion.iTakeoffStartMs;
		boss.iPatternLeapTakeoffEndMs = pattern.Motion.iTakeoffEndMs;
		boss.iPatternLeapTravelStartMs = pattern.Motion.iTravelStartMs;
		boss.iPatternLeapTravelEndMs = pattern.Motion.iTravelEndMs;
	}
	// 판단 1-1. 도약 패턴에서는 시작 때 착지 목표와 관련 높이를 보스 실행 상태에 보관한다. 이후 각 틱의 자세가 바뀌어도 같은 도약의 도착 기준을 사용한다.
	else if (Is_LeapPattern(pattern))
	{
		boss.fLeapLandingX = pattern.Motion.fLandingX;
		boss.fLeapLandingY = pattern.Motion.fLandingY;
		boss.fLeapLandingZ = pattern.Motion.fLandingZ;
		boss.fPatternLeapApexHeight = pattern.Motion.fApexHeight;
		boss.iPatternLeapTravelStageIndex = pattern.Motion.iTravelStageIndex;
		boss.iPatternLeapTakeoffStartMs = pattern.Motion.iTakeoffStartMs;
		boss.iPatternLeapTakeoffEndMs = pattern.Motion.iTakeoffEndMs;
		boss.iPatternLeapTravelStartMs = pattern.Motion.iTravelStartMs;
		boss.iPatternLeapTravelEndMs = pattern.Motion.iTravelEndMs;
	}
	else
	{
		boss.fLeapLandingX = boss.fSpawnPositionX;
		boss.fLeapLandingY = boss.fSpawnPositionY;
		boss.fLeapLandingZ = boss.fSpawnPositionZ;
		boss.fPatternLeapApexHeight = 0.f;
		boss.iPatternLeapTravelStageIndex = 1u;
		boss.iPatternLeapTakeoffStartMs = 0u;
		boss.iPatternLeapTakeoffEndMs = 0u;
		boss.iPatternLeapTravelStartMs = 0u;
		boss.iPatternLeapTravelEndMs = 0u;
	}

	// BeginPattern 뒤에도 같은 Update가 계속되므로 첫 stage는 진입 tick에 평가한다.
	// 그 밖의 stage 전환은 현재 Update를 끝내거나 마지막에 발생하므로 다음 tick부터 평가한다.
	EnterPatternStage(boss, pattern.Stages.front(), 0u, serverTick, true);
}

// stage 시작부터 누적된 전방 이동 거리(m)를 양쪽 시간 샘플 사이에서 선형 보간한다.
// 첫/마지막 시간 밖에서는 끝 샘플 값을 유지한다.
// 호출 · CValtanBrain::Try_BuildStageMotion(ValtanBrain.cpp)
void Sample_StageRootMotionForward(
	const vector<ROOT_MOTION_SAMPLE>& samples, const float elapsedSeconds, float& outForward)
{
	outForward = 0.f;

	if (samples.empty() || !std::isfinite(elapsedSeconds))
	{
		return;
	}

	const float elapsedMs = (std::max)(0.f, elapsedSeconds) * 1000.f;

	// 판단 1. 전진 변위는 첫 키 이전에 첫 값을 사용하고 마지막 이후에 끝값을 사용한다. 두 키 사이에서만 시간 비율로 계산해 도약 전후에 변위를 외삽하지 않는다.
	if (elapsedMs <= static_cast<float>(samples.front().iTimeMs))
	{
		outForward = samples.front().fForward;
		return;
	}

	for (size_t index = 1u; index < samples.size(); ++index)
	{
		const ROOT_MOTION_SAMPLE& previous = samples[index - 1u];
		const ROOT_MOTION_SAMPLE& current = samples[index];

		if (elapsedMs > static_cast<float>(current.iTimeMs))
		{
			continue;
		}

		const float span = static_cast<float>(current.iTimeMs - previous.iTimeMs);

		if (span <= 0.f)
		{
			outForward = current.fForward;
			return;
		}

		const float ratio = (elapsedMs - static_cast<float>(previous.iTimeMs)) / span;
		outForward = previous.fForward + (current.fForward - previous.fForward) * ratio;
		return;
	}

	outForward = samples.back().fForward;
}

// 정상 완료/중도 취소가 사용하는 공통 정리다. 완료 기록, 기믹 기록, 순서 커서를 갱신한 뒤 실행 상태를 비운다.
// 대상 부재는 같은 항목 재시도를 보존하지만 그 밖의 순서형 실패는 reset을 요구한다.
// 플레이어 잡기 부착의 실제 해제나 stage action commit은 이 함수를 호출한 GameRoom의 후속 책임이다.
// 호출 · ValtanPattern::ApplyStageBranch, CValtanBrain::Update(ValtanBrain.cpp)
void FinishPattern(
	SERVER_WORLD_ENTITY& boss,
	const uint32_t serverTick,
	const bool completed,
	const SERVER_BOSS_MECHANIC_FAILURE failure)
{
	RestorePatternVerticalOffset(boss);

	if (!boss.strPatternId.empty())
	{
		boss.PatternTerminalReceipt.iPatternSequence = boss.iPatternSequence;
		boss.PatternTerminalReceipt.iRootPatternSequence =
			0u == boss.iPatternFollowupDepth ? boss.iPatternSequence : boss.iPatternFollowupRootSequence;
		boss.PatternTerminalReceipt.eResult =
			completed ? SERVER_BOSS_PATTERN_TERMINAL_RESULT::COMPLETED : SERVER_BOSS_PATTERN_TERMINAL_RESULT::ABORTED;
	}

	boss.iGrabExecutionCommittedPatternSequence = 0u;
	boss.iGrabExecutionCommittedStageIndex = 0u;
	boss.bAutomaticPatternSequencePausedForRevive = false;
	boss.iAutomaticPatternSequencePauseLastTick = 0u;

	const bool waitForTarget = !completed && SERVER_BOSS_MECHANIC_FAILURE::NO_VALID_TARGET == failure;

	if (completed)
	{
		CompleteActiveMechanic(boss, boss.strPatternId, serverTick);
	}
	else
	{
		FailMechanic(boss, boss.strPatternId, failure, serverTick);
	}

	if (boss.bAutomaticPatternSequenceStepRunning)
	{
		if (completed && !boss.strPatternId.empty() && boss.iRotationStepIndex < (numeric_limits<uint32_t>::max)())
		{
			++boss.iRotationStepIndex;
			boss.iAutomaticPatternSequencePursuitTicksRemaining = boss.iAutomaticPatternSequenceInterStepPursuitTicks;
		}
		// 판단 1. 일시적인 대상 부재로 실행을 멈춘 경우에는 자동 순서의 커서를 현재 항목에 둔다. 대상이 다시 생기면 건너뛴 다음 항목이 아니라 같은 항목을 재시도한다.
		else if (waitForTarget)
		{
			// 순서형 커서를 현재 실행 항목에 둔다.
			// 새로 허용된 대상이 생기면 같은 항목을 다시 시작하며 일시적인 대상 부재를 정의 오류로 보지 않는다.
			boss.iAutomaticPatternSequencePursuitTicksRemaining = 0u;
		}
		else
		{
			// 그 밖의 순서형 실행 실패는 다음 항목으로 건너뛰지 않고 reset 필요 상태로 남긴다.
			boss.bMechanicLedgerRequiresReset = true;
			boss.iAutomaticPatternSequencePursuitTicksRemaining = 0u;
		}

		boss.bAutomaticPatternSequenceStepRunning = false;
	}

	if (boss.fLeapApexHeight > 0.f)
	{
		// 도약이 취소되어도 몸체가 공중에 남지 않도록 저장된 착지점에 놓는다.
		boss.fPositionX = boss.fLeapLandingX;
		boss.fPositionY = boss.fLeapLandingY;
		boss.fPositionZ = boss.fLeapLandingZ;
		boss.fLeapApexHeight = 0.f;
	}

	boss.strPatternId.clear();
	boss.iPatternStartTick = 0u;
	boss.strPatternStageId.clear();
	boss.strActionId.clear();
	boss.strDamageProfileId.clear();
	boss.iPatternStageIndex = 0u;
	boss.iPatternStageDurationMs = 0u;
	boss.iPatternStageFirstEvaluationTick = 0u;
	boss.fPatternForcedMotionSpeed = 0.f;
	boss.iPatternLeapTravelStageIndex = 1u;
	boss.ePatternStageMotionKind = BOSS_PATTERN_STAGE_MOTION_KIND::NONE;
	boss.PatternStageRootMotion.clear();
	boss.bPortalMotionActive = false;
	boss.bPortalRushTargetLocked = false;
	boss.PortalStageHitTargets.clear();
	boss.PatternActiveWindowHitTargets.clear();
	boss.fPortalLastHitSampleX = 0.f;
	boss.fPortalLastHitSampleZ = 0.f;
	boss.bPatternMoveToAnchorBeforeTakeoff = false;
	boss.ePatternHitShape = BOSS_PATTERN_HIT_SHAPE::NONE;
	boss.ePatternPlayerResponse = BOSS_PATTERN_PLAYER_RESPONSE::DAMAGE;
	boss.ePatternAttachmentSlot = LostArk::Shared::PLAYER_ATTACHMENT_SLOT::NONE;
	boss.ePatternPartDamagePolicy = BOSS_PATTERN_PART_DAMAGE_POLICY::NORMAL;
	boss.bPatternHasCounterProxy = false;
	boss.ePatternCounterProxyKind = BOSS_PATTERN_COUNTER_PROXY_KIND::NONE;
	boss.fPatternCounterProxyForwardOffsetM = 0.f;
	boss.fPatternCounterProxyRightOffsetM = 0.f;
	boss.fPatternCounterProxyRadiusM = 0.f;
	boss.fPatternCounterProxyArcDegrees = 0.f;
	SetPatternBossResponseState(boss, BOSS_PATTERN_BOSS_RESPONSE_KIND::NONE, 0u, 0u, false);
	boss.iPatternHitCount = 0u;
	boss.iPatternHitDelayMs = 0u;
	boss.iAppliedPatternHitCount = 0u;
	boss.ePatternHitAnchorKind = BOSS_PATTERN_HIT_ANCHOR_KIND::BOSS_CURRENT;
	boss.fPatternHitAnchorForwardOffsetM = 0.f;
	boss.fPatternHitAnchorRightOffsetM = 0.f;
	boss.fPatternHitAnchorYawOffsetDegrees = 0.f;
	boss.ePatternHitActivationKind = BOSS_PATTERN_HIT_ACTIVATION_KIND::PULSE_SCHEDULE;
	boss.iPatternHitActivationStartMs = 0u;
	boss.iPatternHitActivationLifetimeMs = 0u;
	boss.fPatternStageOriginX = 0.f;
	boss.fPatternStageOriginZ = 0.f;
	boss.fPatternStageOriginYawDegrees = 0.f;
	boss.bPatternWallContact = false;
	boss.bPatternPiercesCover = false;
	boss.fPatternPushRangeM = 0.f;
	boss.iPatternPushMs = 0u;
	boss.bPatternKnockdown = false;
	boss.iPatternDownMs = 0u;
	boss.bPatternGroggy = false;
	boss.bPatternChargeImpact = false;
	boss.bPatternInvulnerable = false;
	boss.bPendingArmorBreakReaction = false;
	// 종료는 대상과 이동 경로의 소유 경계이기도 하다.
	// 잡기 실패 뒤에 잠근 대상이나 이전 추적 경로가 남지 않도록 모두 해제한다.
	// 다음 Update가 현재 Server 위치를 기준으로 대상을 다시 찾고 경로를 계산한다.
	boss.iTargetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	boss.iPatternTargetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	ClearPatternTargetPosition(boss);
	boss.MovePath.clear();
	boss.iMovePathIndex = 0u;
	CBossCombatRuntime::Clear_PatternOutcomes(boss);
	Transition(boss, SERVER_ENTITY_ACTION::IDLE, serverTick);
}

// 게시된 결과/시간 만료/외부 충돌이 선택한 분기를 실행한다.
// 다음 action, 후속 pattern 또는 종료 중 하나로 연결하며, 잘못된 목적지는 공통 취소 경로로 정리한다.
// true는 분기를 처리했다는 뜻으로 정상 완료만을 뜻하지 않는다.
// 주요 호출 · ValtanPattern::ApplyPublishedOutcomeBranch, ValtanPattern::ApplyTimeoutBranch
bool ApplyStageBranch(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const BOSS_PATTERN_STAGE_BRANCH& branch,
	const uint32_t serverTick)
{
	// 판단 1. 한 분기가 다음 액션과 다음 패턴을 동시에 가리키면 목적지를 하나로 정할 수 없다. 이력을 재설정 대상으로 표시하고 현재 패턴을 취소한다.
	if (!branch.strNextActionId.empty() && !branch.strNextPatternId.empty())
	{
		boss.bMechanicLedgerRequiresReset = true;
		FinishPattern(boss, serverTick, false, SERVER_BOSS_MECHANIC_FAILURE::INVALID_RUNNING_DEFINITION);
		return true;
	}

	if (!branch.strNextPatternId.empty())
	{
		const uint32_t nextDepth = static_cast<uint32_t>(boss.iPatternFollowupDepth) + 1u;

		if (boss.PendingPatternFollowup.Is_Pending() || !boss.PinnedDefinitionRevision.Is_Valid() ||
			nextDepth > MAX_PATTERN_FOLLOWUP_DEPTH || 0u == boss.iPatternSequence)
		{
			boss.bMechanicLedgerRequiresReset = true;
			FinishPattern(boss, serverTick, false, SERVER_BOSS_MECHANIC_FAILURE::INVALID_RUNNING_DEFINITION);
			return true;
		}

		boss.PendingPatternFollowup.strPatternId = branch.strNextPatternId;
		boss.PendingPatternFollowup.PinnedDefinitionRevision = boss.PinnedDefinitionRevision;
		boss.PendingPatternFollowup.iSourcePatternSequence = boss.iPatternSequence;
		boss.PendingPatternFollowup.iRootPatternSequence =
			0u == boss.iPatternFollowupDepth ? boss.iPatternSequence : boss.iPatternFollowupRootSequence;
		boss.PendingPatternFollowup.iDepth = static_cast<uint8_t>(nextDepth);
		// 순서형 커서는 FinishPattern이 한 번 진행한다.
		// 후속 패턴은 다음 tick에 정확한 완료 기록을 확인해 선택하므로 같은 커서를 다시 진행하지 않는다.
		FinishPattern(boss, serverTick, true);
		return true;
	}

	if (branch.strNextActionId.empty())
	{
		FinishPattern(boss, serverTick, true);
		return true;
	}

	uint32_t nextStageIndex = 0u;
	const BOSS_PATTERN_STAGE_DEFINITION* next = FindStageByActionId(pattern, branch.strNextActionId, nextStageIndex);

	if (nullptr == next)
	{
		// 분기 목적 stage를 찾지 못하면 현재 패턴을 취소한다.
		// 끝나지 않는 stage에 머무르지 않도록 공통 종료 경로로 상태를 정리한다.
		FinishPattern(boss, serverTick, false, SERVER_BOSS_MECHANIC_FAILURE::INVALID_RUNNING_DEFINITION);
		return true;
	}

	EnterPatternStage(boss, *next, nextStageIndex, serverTick);

	return true;
}

// Update가 BossCombatRuntime에 게시된 현재 action의 결과를 정의 순서로 소비한다.
// 잡힌 인원과 TIMEOUT 분기는 여기서 제외하고 stage 마감 경로에서 처리한다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
bool ApplyPublishedOutcomeBranch(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	const uint32_t serverTick)
{
	// 판단 1. 게시된 판정 결과는 같은 tick의 시간 만료보다 먼저 처리한다.
	// TIMEOUT은 이 Update에서 시간과 공격 판정을 처리한 뒤 검사한다.
	for (const BOSS_PATTERN_STAGE_BRANCH& branch : stage.Branches)
	{
		if (BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT == branch.eOutcome ||
			BOSS_PATTERN_STAGE_OUTCOME::ANY_PLAYER_GRABBED == branch.eOutcome ||
			BOSS_PATTERN_STAGE_OUTCOME::ALL_PLAYERS_GRABBED == branch.eOutcome ||
			!CBossCombatRuntime::Consume_PatternOutcome(boss, stage.strActionId, branch.eOutcome))
		{
			continue;
		}

		if (BOSS_PATTERN_STAGE_OUTCOME::PART_DESTROYED == branch.eOutcome)
		{
			// PART_DESTROYED 분기가 같은 파괴 결과를 소비했다.
			// PlayerSkillSystem이 남긴 기존 갑옷 파괴 반응 플래그도 함께 해제한다.
			boss.bPendingArmorBreakReaction = false;
		}

		return ApplyStageBranch(boss, pattern, branch, serverTick);
	}

	return false;
}

static bool Is_Outcome(const BOSS_PATTERN_STAGE_BRANCH& branch)
{
	return BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT == branch.eOutcome;
}

// Update가 피해 도형 없는 카운터 창을 일반 플레이어/보스 카운터 경로에 연결한다.
// 플레이어 복사본에서 스킬 응답을 검사하고 보스 승인 후에만 원본 플레이어를 교체한다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
bool TryConsumeDamageLessCounterProxy(
	SERVER_WORLD_ENTITY& boss,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const CGameplayCatalog& catalog,
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	const uint32_t serverTick,
	vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents)
{

	const bool ownsCounterBranch = std::any_of(stage.Branches.begin(), stage.Branches.end(), Is_Outcome);

	// 판단 1. counter proxy는 일반 피해 도형이 없는 stage에서 방어형 COUNTER 상호작용을 연결한다.
	// 카운터 허용 여부와 도형 판단은 기존 Apply_PlayerHit 경로가 소유한다.
	// stage 정의와 현재 실행 상태가 일치할 때만 이 무피해 입력을 전달한다.
	if (!ownsCounterBranch || BOSS_PATTERN_HIT_SHAPE::NONE != stage.eHitShape || !stage.bHasCounterProxy ||
		!boss.bPatternHasCounterProxy || boss.strActionId != stage.strActionId ||
		boss.ePatternCounterProxyKind != stage.eCounterProxyKind ||
		boss.fPatternCounterProxyForwardOffsetM != stage.fCounterProxyForwardOffsetM ||
		boss.fPatternCounterProxyRightOffsetM != stage.fCounterProxyRightOffsetM ||
		boss.fPatternCounterProxyRadiusM != stage.fCounterProxyRadiusM ||
		boss.fPatternCounterProxyArcDegrees != stage.fCounterProxyArcDegrees ||
		!CBossCombatRuntime::Has_Flag(boss.BossCombat, SERVER_BOSS_COMBAT_FLAG::COUNTERABLE))
	{
		return false;
	}

	const BOSS_RUNTIME_PROFILE* bossProfile = catalog.Find_Boss(
		boss.bGhostPhasePatternLoopActive && boss.strArchetypeId == "BOSS_VALTAN" ? "BOSS_VALTAN_GHOST"
																				  : boss.strArchetypeId);

	if (nullptr == bossProfile || !std::isfinite(bossProfile->fCollisionRadius) || bossProfile->fCollisionRadius <= 0.f)
	{
		return false;
	}

	for (auto& [playerId, player] : players)
	{
		(void)playerId;

		if (player.Is_Guide() || 0u == player.iCurrentHp || !player.isCombatReady ||
			!std::isfinite(player.fPositionX) || !std::isfinite(player.fPositionZ))
		{
			continue;
		}

		const PLAYER_SKILL_DEFINITION* skill = catalog.Find_Skill(player.iCurrentSkillId);

		if (nullptr == skill || 0u == skill->iCounterPower ||
			LostArk::Shared::PLAYER_SKILL_KIND::COUNTER != skill->eSkillKind || !std::isfinite(skill->fMaximumRange) ||
			skill->fMaximumRange <= 0.f ||
			!LostArk::Shared::CombatCollision::Circles_Overlap(
				LostArk::Shared::CombatCollision::CIRCLE_XZ{player.fPositionX, player.fPositionZ, skill->fMaximumRange},
				LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ{
					boss.fPositionX,
					boss.fPositionZ,
					bossProfile->fCollisionRadius}))
		{
			continue;
		}

		// Try_Counter는 플레이어 action을 바꾸므로 우선 복사본에서 수행한다.
		// 보스의 기존 카운터 처리도 성공한 뒤에만 실제 플레이어에 반영한다.
		SERVER_PLAYER stagedPlayer = player;

		if (!CPlayerSkillSystem::Try_Counter(stagedPlayer, catalog, serverTick))
		{
			continue;
		}

		BOSS_INCOMING_HIT counterInteraction{};
		counterInteraction.iSourcePlayerId = player.iPlayerId;
		counterInteraction.iSkillId = skill->iSkillId;
		counterInteraction.iCounterPower = skill->iCounterPower;
		counterInteraction.bCounterFromPrimarySlot = Is_PrimaryCounterSkill(*skill);
		counterInteraction.bCounterFromActiveGuard = true;
		counterInteraction.iServerTick = serverTick;
		counterInteraction.fSourceX = player.fPositionX;
		counterInteraction.fSourceZ = player.fPositionZ;

		if (!CBossCombatRuntime::Apply_PlayerHit(boss, counterInteraction).bCounterTriggered)
		{
			continue;
		}

		// 판단 2. 피해가 없는 대리 카운터도 정해진 발탄 패턴에서 성공 사건을 낼 수 있다. 이번 틱 사건 목록에 여유가 있을 때만 추가해 정상 명중 사건의 개수 상한을 지킨다.
		if (outDamageEvents.size() < LostArk::Shared::MAX_DAMAGE_EVENTS &&
			(boss.strPatternId == "VALTAN_TRASH" || boss.strPatternId == "VALTAN_TRIPLE_COUNTER"))
		{
			LostArk::Shared::DAMAGE_EVENT success{};
			success.iTargetNetEntityId = boss.iNetEntityId;
			success.iSourcePlayerId = player.iPlayerId;
			success.fPositionX = boss.fPositionX;
			success.fPositionY = boss.fPositionY;
			success.fPositionZ = boss.fPositionZ;
			success.isOutgoing = true;
			success.isCounterSuccess = true;
			outDamageEvents.push_back(success);
		}

		player = std::move(stagedPlayer);
		return true;
	}

	return false;
}

// stage 마감에서 확정된 잡기 명단을 먼저 정의 순서로 검사하고, 해당 분기가 없으면 TIMEOUT을 찾는다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
bool ApplyTimeoutBranch(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	const map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t serverTick)
{
	// 잡힌 인원에 따른 분기는 stage의 마감에서 평가한다.
	// 이전 tick의 잡기 확정 결과를 사용하며 잡기 성공만으로 저작된 돌진 시간을 생략하지 않는다.
	const SERVER_BOSS_GRAB_ROSTER roster = CValtanBrain::Classify_GrabbedPlayers(boss, players);

	for (const BOSS_PATTERN_STAGE_BRANCH& candidate : stage.Branches)
	{
		const bool all = BOSS_PATTERN_STAGE_OUTCOME::ALL_PLAYERS_GRABBED == candidate.eOutcome &&
						 SERVER_BOSS_GRAB_CLASSIFICATION::ALL == roster.eClassification;
		const bool any =
			BOSS_PATTERN_STAGE_OUTCOME::ANY_PLAYER_GRABBED == candidate.eOutcome && 0u != roster.iGrabbedCount;

		// 판단 1. 단계 마감에 실제로 잡힌 명단이 전원·일부 조건을 만족하면 그 분기를 먼저 적용한다. 일치하는 잡기 분기가 없을 때 정의된 시간 만료 분기를 찾는다.
		if (all || any)
		{
			return ApplyStageBranch(boss, pattern, candidate, serverTick);
		}
	}

	auto branch = stage.Branches.begin();

	for (; branch != stage.Branches.end(); ++branch)
	{
		const BOSS_PATTERN_STAGE_BRANCH& candidate = *branch;

		if (BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT == candidate.eOutcome)
		{
			break;
		}
	}

	return stage.Branches.end() != branch && ApplyStageBranch(boss, pattern, *branch, serverTick);
}

NS_END
