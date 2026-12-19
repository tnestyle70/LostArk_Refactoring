// 발탄의 체력·페이즈·실행 조건으로 패턴을 선택하고, 단계·이동·명중을 진행하며 선택 근거를 기록한다.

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

using namespace LostArk::Server::ValtanPattern;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// CGameRoom::Predict_GuideContactRisk가 가이드의 후보 위치에서 향후 horizonMs 동안의 위험도를 묻는다.
// 미래 이동을 시뮬레이션하지 않고 현재 확정 위치로 도형을 검사하므로 실제 명중 예측 보장은 아니다.
// boss/players/HP는 바꾸지 않고 임시 sampled와 위험도 합계만 계산한다.
// 호출 · CGameRoom::Predict_GuideContactRisk(GameRoom_GuideThreat.cpp)
float CValtanBrain::Predict_ContactRisk(
	const SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const SERVER_PLAYER& probe,
	const uint32_t serverTick,
	const uint32_t horizonMs)
{
	// 판단 1. 현재 보스의 패턴과 단계에 맞는 정의만 앞으로의 타격 위험을 계산할 수 있다. 끝난 패턴의 경로가 다음 이동 후보를 밀어내지 않게 한다.
	if (!boss.iCurrentHp || boss.strPatternId != pattern.strPatternId ||
		boss.iPatternStageIndex >= pattern.Stages.size() || !boss.iActionStartTick)
	{
		return 0.f;
	}

	// 미래 stage는 현재 확정된 보스 위치를 기준으로 위험도를 추정한다.
	// 이 값은 이동 후보 평가용이며 실제 명중과 피해는 ApplyPatternHit 경로에서 결정한다.
	SERVER_WORLD_ENTITY sampled;
	sampled.fPositionX = boss.fPositionX;
	sampled.fPositionZ = boss.fPositionZ;
	sampled.fYawDegrees = boss.fYawDegrees;

	const float ageMs = static_cast<float>(serverTick - boss.iActionStartTick) * 1000.f / SERVER_TICK_HZ;
	float startMs = -ageMs, risk = 0.f;

	for (size_t index = boss.iPatternStageIndex; index < pattern.Stages.size() && startMs <= horizonMs; ++index)
	{
		const auto& stage = pattern.Stages[index];

		// 판단 2. 개별 공격 접촉 도형이 있으면 단계의 기준점과 오프셋을 먼저 표본에 적용한다. 몸체 중심에 일반 공격 하나만 있는 것으로 위험을 축소하지 않는다.
		if (!stage.AttackContacts.empty())
		{
			sampled.ePatternHitAnchorKind = stage.eHitAnchorKind;
			sampled.fPatternHitAnchorForwardOffsetM = stage.fHitAnchorForwardOffsetM;
			sampled.fPatternHitAnchorRightOffsetM = stage.fHitAnchorRightOffsetM;
			sampled.fPatternHitAnchorYawOffsetDegrees = stage.fHitAnchorYawOffsetDegrees;
			sampled.fPatternStageOriginX = boss.fPositionX;
			sampled.fPatternStageOriginZ = boss.fPositionZ;
			sampled.fPatternStageOriginYawDegrees = boss.fYawDegrees;

			const auto base = ResolvePatternHitTransform(index == boss.iPatternStageIndex ? boss : sampled);
			const auto first = index == boss.iPatternStageIndex ? boss.iAppliedPatternHitCount : 0u;

			for (size_t hit = first; hit < stage.AttackContacts.size(); ++hit)
			{
				const auto& contact = stage.AttackContacts[hit];
				const float at = startMs + contact.iAtMs;

				if (at >= 0.f && at <= horizonMs &&
					ContainsStageContact(contact, probe, ResolveContactTransform(base, contact)))
				{
					risk += 1.f;
				}
			}

			startMs += stage.iDurationMs;
			continue;
		}

		bool impending = false;

		if (stage.eHitActivationKind == BOSS_PATTERN_HIT_ACTIVATION_KIND::ACTIVE_WINDOW)
		{
			const float begin = startMs + stage.iHitActivationStartMs;
			impending = begin <= horizonMs && begin + stage.iHitActivationLifetimeMs >= 0.f;
		}
		else
		{
			const auto first = index == boss.iPatternStageIndex ? boss.iAppliedPatternHitCount : 0u;

			for (uint32_t hit = first; hit < stage.iHitCount; ++hit)
			{
				const float at =
					startMs + (hit < stage.HitOffsetsMs.size() ? stage.HitOffsetsMs[hit]
															   : stage.iHitDelayMs + hit * stage.iHitIntervalMs);

				if (at >= 0.f && at <= horizonMs)
				{
					impending = true;
					break;
				}
			}
		}

		// 판단 3. 곧 활성화되는 공격이라도 도형과 피해 정의가 있는 단계만 위협으로 본다. 진행 중인 단계는 이미 처리한 표적을 다시 미래 피해로 계산하지 않는다.
		if (impending && stage.eHitShape != BOSS_PATTERN_HIT_SHAPE::NONE && !stage.strDamageProfileId.empty())
		{
			// 판단 3-1. 현재 단계는 타격 방식에 맞는 기존 표적 기록을 확인한다. 이미 소비한 명중을 아직 진행하지 않은 다음 단계의 위협과 똑같이 더하지 않는다.
			if (index == boss.iPatternStageIndex)
			{
				const auto& hitTargets = stage.eHitActivationKind == BOSS_PATTERN_HIT_ACTIVATION_KIND::ACTIVE_WINDOW
											 ? boss.PatternActiveWindowHitTargets
											 : boss.PortalStageHitTargets;
				const bool consumed =
					(stage.eHitActivationKind == BOSS_PATTERN_HIT_ACTIVATION_KIND::ACTIVE_WINDOW ||
					 boss.bPortalMotionActive) &&
					std::find(hitTargets.begin(), hitTargets.end(), probe.iNetEntityId) != hitTargets.end();

				if (!consumed && ContainsPatternHit(boss, probe, ResolvePatternHitTransform(boss)))
				{
					risk += 1.f;
				}
			}
			else
			{
				sampled.ePatternHitShape = stage.eHitShape;
				sampled.fPatternHitOuterRadius = stage.fHitOuterRadius;
				sampled.fPatternHitInnerRadius = stage.fHitInnerRadius;
				sampled.fPatternHitAngleDegrees = stage.fHitAngleDegrees;
				sampled.fPatternHitLength = stage.fHitLength;
				sampled.fPatternHitHalfWidth = stage.fHitHalfWidth;
				sampled.ePatternHitAnchorKind = stage.eHitAnchorKind;
				sampled.fPatternHitAnchorForwardOffsetM = stage.fHitAnchorForwardOffsetM;
				sampled.fPatternHitAnchorRightOffsetM = stage.fHitAnchorRightOffsetM;
				sampled.fPatternHitAnchorYawOffsetDegrees = stage.fHitAnchorYawOffsetDegrees;
				sampled.fPatternStageOriginX = boss.fPositionX;
				sampled.fPatternStageOriginZ = boss.fPositionZ;
				sampled.fPatternStageOriginYawDegrees = boss.fYawDegrees;

				if (ContainsPatternHit(sampled, probe, ResolvePatternHitTransform(sampled)))
				{
					risk += 1.f;
				}
			}
		}

		startMs += stage.iDurationMs;
	}

	return risk;
}

// 시간 만료/이동 막힘 분기와 GameRoom 잡기 stage action이 현재 잡힌 명단을 분류한다.
// 살아 있는 대상 수와 현재 보스/sequence/손 부착이 일치하는 수를 따로 센다. 잘못된 부착은 ALL 판정을 막는다.
// 주요 호출 · CValtanBrain::Complete_NavigationBlockedStage, CGameRoom::Prepare_GrabbedPlayerImpact(GameRoom_BossStageActions.cpp)
LostArk::Server::SERVER_BOSS_GRAB_ROSTER CValtanBrain::Classify_GrabbedPlayers(
	const SERVER_WORLD_ENTITY& boss, const map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players)
{
	SERVER_BOSS_GRAB_ROSTER result{};

	for (const auto& [playerId, player] : players)
	{
		if (player.Is_Guide())
		{
			continue;
		}

		(void)playerId;

		const bool alive = 0u != player.iCurrentHp && PLAYER_ACTION_STATE::DEAD != player.eAction &&
						   PLAYER_ACTION_STATE::FALLING != player.eAction;
		const bool hasAttachment = PLAYER_ACTION_STATE::GRABBED == player.eAction ||
								   INVALID_NET_ENTITY_ID != player.iAttachmentOwnerNetEntityId ||
								   PLAYER_ATTACHMENT_SLOT::NONE != player.eAttachmentSlot ||
								   0u != player.iAttachmentPatternSequence;
		const bool owned =
			alive && PLAYER_ACTION_STATE::GRABBED == player.eAction && INVALID_NET_ENTITY_ID != boss.iNetEntityId &&
			player.iAttachmentOwnerNetEntityId == boss.iNetEntityId &&
			PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND == player.eAttachmentSlot && 0u != boss.iPatternSequence &&
			player.iAttachmentPatternSequence == boss.iPatternSequence &&
			INVALID_NET_ENTITY_ID != player.iNetEntityId && player.iPlayerId == playerId &&
			std::isfinite(player.fAttachmentLocalOffsetX) && std::isfinite(player.fAttachmentLocalOffsetY) &&
			std::isfinite(player.fAttachmentLocalOffsetZ) && std::isfinite(player.fAttachmentYawOffsetDegrees);

		result.bHasInvalidAttachment = result.bHasInvalidAttachment || (hasAttachment && !owned);

		if (alive)
		{
			++result.iAliveCount;
		}

		if (owned)
		{
			++result.iGrabbedCount;
		}
	}

	// 판단 1. 살아 있는 인원과 이 보스의 현재 회차가 실제 손에 붙인 인원을 비교한다. 수가 같아도 잘못된 부착 기록이 있으면 전원 잡기로 분류하지 않는다.
	if (0u != result.iGrabbedCount)
	{
		result.eClassification = !result.bHasInvalidAttachment && result.iAliveCount == result.iGrabbedCount
									 ? SERVER_BOSS_GRAB_CLASSIFICATION::ALL
									 : SERVER_BOSS_GRAB_CLASSIFICATION::PARTIAL;
	}

	return result;
}

// 선택과 표시가 사용하는 현재 체력 줄을 올림 나눗셈으로 구한다. HP/최대 HP/줄 수가 0이면 0이다.
// 주요 호출 · CValtanBrain::Update, CGameRoom::Evaluate_ValtanTest(GameRoom_ValtanTest.cpp)
uint32_t CValtanBrain::Calculate_HealthBar(const SERVER_WORLD_ENTITY& boss)
{
	if (0u == boss.iCurrentHp || 0u == boss.iMaximumHp || 0u == boss.iMaximumHealthBars)
	{
		return 0u;
	}

	const uint64_t scaled = static_cast<uint64_t>(boss.iCurrentHp) * boss.iMaximumHealthBars;

	return static_cast<uint32_t>((scaled + boss.iMaximumHp - 1u) / boss.iMaximumHp);
}

// GameRoom의 체력 줄 지정 경로가 사용할 HP 경계를 구한다. 범위 밖의 줄 입력은 0을 반환한다.
// 주요 호출 · CGameRoom::Activate_TriggerTarget(GameRoom.cpp), CGameRoom::Stage_ValtanTimelineRowStart(GameRoom_ValtanTest.cpp)
uint64_t CValtanBrain::Resolve_HealthBarHp(const SERVER_WORLD_ENTITY& boss, const uint32_t healthBar)
{
	if (0u == healthBar || 0u == boss.iMaximumHp || 0u == boss.iMaximumHealthBars ||
		healthBar > boss.iMaximumHealthBars)
	{
		return 0u;
	}

	// 최대 HP와 체력 줄 비율의 곱을 64bit로 계산하고 경계 HP는 내림으로 구한다.
	// Calculate_HealthBar는 반대로 올림하며, 유효한 입력의 결과가 0이면 1HP를 반환한다.
	const uint64_t scaled = static_cast<uint64_t>(boss.iMaximumHp) * healthBar;
	const uint64_t resolved = scaled / boss.iMaximumHealthBars;

	return 0u == resolved ? 1u : resolved;
}

// 일반 패턴 후보 필터가 갑옷 plate의 남은 내구도로 착용 여부를 검사한다. 상태는 변경하지 않는다.
// 호출 · ValtanPattern::SelectNormalPattern(ValtanPatternSelection.cpp)
bool CValtanBrain::Is_ArmorRequirementMet(
	const SERVER_WORLD_ENTITY& boss, const BOSS_PATTERN_ARMOR_REQUIREMENT requirement)
{
	if (BOSS_PATTERN_ARMOR_REQUIREMENT::ANY == requirement)
	{
		return true;
	}

	bool wearsAnyPlate = false;

	for (const SERVER_BOSS_ARMOR_PLATE_STATE& plate : boss.ArmorPlates)
	{
		// 판단 1. 한 장이라도 내구도가 남아 있으면 착갑 상태다. 갑옷을 모두 부쉈을 때만 탈갑 전용 패턴이 후보가 될 수 있다.
		if (0u != plate.iRemainingDurability)
		{
			wearsAnyPlate = true;
			break;
		}
	}

	return BOSS_PATTERN_ARMOR_REQUIREMENT::ARMORED == requirement ? wearsAnyPlate : !wearsAnyPlate;
}

// 일반 패턴 후보 필터가 요구 phase를 검사한다. PHASE_TWO는 2 이상을 허용한다.
// 호출 · ValtanPattern::SelectNormalPattern(ValtanPatternSelection.cpp)
bool CValtanBrain::Is_PhaseRequirementMet(
	const SERVER_WORLD_ENTITY& boss, const BOSS_PATTERN_PHASE_REQUIREMENT requirement)
{
	switch (requirement)
	{
	case BOSS_PATTERN_PHASE_REQUIREMENT::ANY:
		return true;
	case BOSS_PATTERN_PHASE_REQUIREMENT::PHASE_ONE:
		return 1u == boss.iPhase;
	case BOSS_PATTERN_PHASE_REQUIREMENT::PHASE_TWO:
		return boss.iPhase >= 2u;
	}

	return false;
}

// GameRoom의 실행 commit 실패가 현재 pattern ID를 지정하여 공통 공개 실패 처리로 전달한다.
// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
void CValtanBrain::Fail_ActiveMechanic(
	SERVER_WORLD_ENTITY& boss, const SERVER_BOSS_MECHANIC_FAILURE failure, const uint32_t serverTick)
{
	Fail_Mechanic(boss, boss.strPatternId, failure, serverTick);
}

// GameRoom의 정의/전환 실패가 지정한 기믹을 실패 처리한다.
// 현재 실행 ID와 일치하면 높이 보정 복구와 취소 기록을 추가하지만 FinishPattern의 전체 초기화를 대신하지는 않는다.
// 주요 호출 · CValtanBrain::Fail_ActiveMechanic, CGameRoom::Apply_BossPatternStageActions(GameRoom_WorldEntities.cpp)
void CValtanBrain::Fail_Mechanic(
	SERVER_WORLD_ENTITY& boss,
	const string& patternId,
	const SERVER_BOSS_MECHANIC_FAILURE failure,
	const uint32_t serverTick)
{
	if (!patternId.empty() && patternId == boss.strPatternId)
	{
		// GameRoom의 사전 검사/commit 실패는 FinishPattern을 거치지 않고 이 공개 실패 경로로 들어올 수 있다.
		// 현재 실행에 속한 높이 보정을 되돌리고 취소 기록을 남긴다.
		RestorePatternVerticalOffset(boss);
		boss.PatternTerminalReceipt.iPatternSequence = boss.iPatternSequence;
		boss.PatternTerminalReceipt.iRootPatternSequence =
			0u == boss.iPatternFollowupDepth ? boss.iPatternSequence : boss.iPatternFollowupRootSequence;
		boss.PatternTerminalReceipt.eResult = SERVER_BOSS_PATTERN_TERMINAL_RESULT::ABORTED;
	}

	FailMechanic(boss, patternId, failure, serverTick);
}

// 링 버퍼에서 보존 중인 가장 오래된 기록을 0으로 하는 index를 조회한다.
// 반환 포인터는 Brain 내부 저장소를 차용하므로 이후 기록에 의해 내용이 덮일 수 있다.
// 호출 · CValtanBrain::Get_LatestDecisionTrace
const LostArk::Server::VALTAN_DECISION_TRACE* CValtanBrain::Get_DecisionTrace(const size_t age) const noexcept
{
	if (age >= m_iDecisionTraceCount)
	{
		return nullptr;
	}

	const size_t oldest =
		(m_iDecisionTraceWriteIndex + MAX_DECISION_TRACE_COUNT - m_iDecisionTraceCount) % MAX_DECISION_TRACE_COUNT;

	return &m_DecisionTraces[(oldest + age) % MAX_DECISION_TRACE_COUNT];
}

// GameRoom의 결정 기록 복제/조회가 최근 항목을 읽는다. 기록이 없으면 nullptr이다.
// 호출 · CGameRoom::Build_ValtanDecisionTraceResponse(GameRoom.cpp), CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
const LostArk::Server::VALTAN_DECISION_TRACE* CValtanBrain::Get_LatestDecisionTrace() const noexcept
{
	return 0u == m_iDecisionTraceCount ? nullptr : Get_DecisionTrace(m_iDecisionTraceCount - 1u);
}

const BOSS_PATTERN_ROTATION_DEFINITION* CValtanBrain::Find_UpdateRotation(
	SERVER_WORLD_ENTITY& boss,
	const CGameplayCatalog& catalog,
	const BOSS_BATTLE_PREVIEW_DEFINITION*& battlePreview,
	const uint32_t phase,
	const uint32_t bars)
{
	return nullptr != battlePreview ? battlePreview->Find_Rotation(phase, bars)
									: catalog.Find_BossPatternRotation(boss.strEncounterId, phase, bars);
}

void CValtanBrain::Refresh_EnteredStageAim(
	SERVER_WORLD_ENTITY& boss,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const uint32_t serverTick,
	const BOSS_PATTERN_DEFINITION*& currentPattern)
{
	if (boss.strPatternId == currentPattern->strPatternId && boss.iPatternStageIndex < currentPattern->Stages.size() &&
		(currentPattern->Stages[boss.iPatternStageIndex].bTrackNearestTarget ||
		 currentPattern->Stages[boss.iPatternStageIndex].bTrackPatternTarget))
	{
		UpdatePatternTargetAndAim(boss, *currentPattern, players, nullptr, serverTick);
	}
}

// Update가 사망을 확인한 시점이다. 먼저 현재 패턴과 후속 패턴의 시작 번호를 보존해야
// 방이 나중에 읽는 종료 기록으로 어떤 실행이 중단됐는지 알 수 있다.
void CValtanBrain::Abort_PatternOnDeath(SERVER_WORLD_ENTITY& boss, const uint32_t serverTick)
{
	RestorePatternVerticalOffset(boss);

	if (!boss.strPatternId.empty())
	{
		boss.PatternTerminalReceipt.iPatternSequence = boss.iPatternSequence;
		boss.PatternTerminalReceipt.iRootPatternSequence =
			0u == boss.iPatternFollowupDepth ? boss.iPatternSequence : boss.iPatternFollowupRootSequence;
		boss.PatternTerminalReceipt.eResult = SERVER_BOSS_PATTERN_TERMINAL_RESULT::ABORTED;
	}

	// 기믹 실패를 기록할 때는 아직 패턴 ID가 필요하다. 기록을 끝낸 뒤 ID를 비운다.
	boss.iGrabExecutionCommittedPatternSequence = 0u;
	boss.iGrabExecutionCommittedStageIndex = 0u;
	boss.PendingPatternFollowup = {};
	boss.iPatternFollowupDepth = 0u;
	boss.iPatternFollowupRootSequence = 0u;
	FailMechanic(boss, boss.strPatternId, SERVER_BOSS_MECHANIC_FAILURE::BOSS_DIED, serverTick);
	boss.iCurrentHp = 0u;
	boss.strPatternId.clear();
	boss.iPatternStartTick = 0u;

	// 판단 1. 자동 재생 도중 죽었다면 진행하던 순서의 이력을 그대로 재개할 수 없다.
	if (boss.bAutomaticPatternSequenceStepRunning)
	{
		boss.bAutomaticPatternSequenceStepRunning = false;
		boss.iAutomaticPatternSequencePursuitTicksRemaining = 0u;
		boss.bMechanicLedgerRequiresReset = true;
	}

	boss.bAutomaticPatternSequencePausedForRevive = false;
	boss.iAutomaticPatternSequencePauseLastTick = 0u;

	// 사망 자세에 이전 단계의 반격 범위와 포털 이동이 남지 않게 비운다.
	boss.strPatternStageId.clear();
	boss.strActionId.clear();
	boss.bPatternHasCounterProxy = false;
	boss.ePatternCounterProxyKind = BOSS_PATTERN_COUNTER_PROXY_KIND::NONE;
	boss.fPatternCounterProxyForwardOffsetM = 0.f;
	boss.fPatternCounterProxyRightOffsetM = 0.f;
	boss.fPatternCounterProxyRadiusM = 0.f;
	boss.fPatternCounterProxyArcDegrees = 0.f;
	SetPatternBossResponseState(boss, BOSS_PATTERN_BOSS_RESPONSE_KIND::NONE, 0u, 0u, false);
	boss.ePatternStageMotionKind = BOSS_PATTERN_STAGE_MOTION_KIND::NONE;
	boss.PatternStageRootMotion.clear();
	boss.bPortalMotionActive = false;
	boss.bPortalRushTargetLocked = false;
	boss.PortalStageHitTargets.clear();
	boss.fPortalLastHitSampleX = 0.f;
	boss.fPortalLastHitSampleZ = 0.f;
	Transition(boss, SERVER_ENTITY_ACTION::DEAD, serverTick);
	boss.MovePath.clear();
}

// Update에서 이번 틱에 공격을 고르지 못한 경우다. 추격 여부와 경로 계산을 패턴 선택과 분리해
// 사거리 조건을 기다리는 입장 공격이 목표를 따라 움직이지 않게 한다.
void CValtanBrain::Update_Pursuit(
	SERVER_WORLD_ENTITY& boss,
	const SERVER_PLAYER* target,
	const BOSS_PATTERN_SEQUENCE_DEFINITION* automaticSequence,
	const CServerNavigation& navigation,
	const float fixedDeltaSeconds,
	const uint32_t serverTick)
{
	// 판단 1. 기믹 이력 재설정, 첫 공격 대기, 시험 재생 정지 중에는 경로를 비운다.
	if (boss.bMechanicLedgerRequiresReset || !boss.bIntroPatternConsumed || boss.bAutomaticPatternSequenceTestHold)
	{
		Transition(boss, SERVER_ENTITY_ACTION::IDLE, serverTick);
		boss.MovePath.clear();
		return;
	}

	// 판단 2. 같은 순서의 마지막 항목까지 소비했거나 목표가 없으면 추격할 이유가 없다.
	const bool sequenceFinished =
		!boss.bScriptedPatternPlayback && nullptr != automaticSequence &&
		boss.strRotationId == automaticSequence->strSequenceId &&
		boss.iRotationStepIndex >= static_cast<uint32_t>(automaticSequence->PatternIds.size());

	if (sequenceFinished || nullptr == target)
	{
		Transition(boss, SERVER_ENTITY_ACTION::IDLE, serverTick);
		boss.MovePath.clear();
		return;
	}

	// 판단 3. 목표의 XZ가 마지막 목적지에서 1m 넘게 벗어나거나 남은 경로가 없을 때만 길을 다시 찾는다.
	Transition(boss, SERVER_ENTITY_ACTION::CHASE, serverTick);

	const float pathDeltaX = target->fPositionX - boss.fLastPathGoalX;
	const float pathDeltaZ = target->fPositionZ - boss.fLastPathGoalZ;

	if (boss.MovePath.empty() || pathDeltaX * pathDeltaX + pathDeltaZ * pathDeltaZ > 1.f)
	{
		vector<SERVER_NAV_POINT> path;
		SERVER_NAV_POINT start{boss.fPositionX, boss.fPositionY, boss.fPositionZ};
		const bool recovering = navigation.Is_Loaded() && navigation.Is_PointInVoidRegion(start.x, start.z);
		const bool admittedStart =
			!recovering || (navigation.Project_PointOnSameLevel(start.x, start.z, start, boss.fPositionY) &&
							std::abs(start.y - boss.fPositionY) <= 1.f);
		const bool found =
			admittedStart &&
			navigation.Find_Path(start.x, start.z, target->fPositionX, target->fPositionZ, path, start.y);

		// Find_Path는 시작 위치를 투영하고 첫 셀을 결과에서 생략한다.
		// 붕괴 지형의 보스는 그 복구 시작점까지 먼저 걸어가도록 경로 맨 앞에 넣는다.
		// 목표까지의 전체 경로를 찾지 못해도 허용된 복구 구간은 사용할 수 있다.
		if (admittedStart && recovering)
		{
			path.insert(path.begin(), start);
		}

		if (found || (admittedStart && recovering))
		{
			boss.MovePath = std::move(path);
			boss.iMovePathIndex = 0;
			boss.fLastPathGoalX = target->fPositionX;
			boss.fLastPathGoalZ = target->fPositionZ;
		}
	}

	// 새 경로와 복구 시작점 모두 얻지 못했으면 기존 경로를 유지한 채 이동을 시도한다.
	MoveAlongPath(boss, navigation, fixedDeltaSeconds);
}

// Update의 지속 판정과 예약 판정이 공통으로 호출한다. 플레이어의 피해는 ApplyPatternHit이 이미 처리했다.
// 방은 이 도형을 받아 보스가 소유한 전투 오브젝트와의 연쇄만 추가로 검사한다.
void CValtanBrain::Append_OwnerCone(
	const SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_STAGE_DEFINITION& stage,
	const LostArk::Shared::ATTACK_HIT_TEMPLATE* contact,
	vector<SERVER_BOSS_PATTERN_HIT>* outOwnerHits)
{
	// 판단 1. 호출자가 연쇄를 요청하지 않았으면 도형도 계산하지 않는다.
	if (nullptr == outOwnerHits)
	{
		return;
	}

	// 판단 2. 개별 판정이 있다면 단계의 기본 도형보다 우선한다. 다른 모양을 부채꼴로 바꾸지 않는다.
	const bool isCone = contact ? contact->strShape == "CONE" : BOSS_PATTERN_HIT_SHAPE::CONE == boss.ePatternHitShape;

	if (!isCone)
	{
		return;
	}

	// 회전은 +Z 전방 기준 각도다. 라디안으로 바꿔 XZ 방향 벡터를 만들고 길이(m)와 각도(도)를 함께 남긴다.
	const auto pose = contact ? ResolveContactTransform(ResolvePatternHitTransform(boss), *contact)
							  : ResolvePatternHitTransform(boss);
	SERVER_BOSS_PATTERN_HIT hit;
	hit.iSourceNetEntityId = boss.iNetEntityId;
	hit.iPatternSequence = boss.iPatternSequence;
	hit.strPatternId = boss.strPatternId;
	hit.strActionId = stage.strActionId;
	hit.Cone = {
		pose.fPositionX,
		pose.fPositionZ,
		std::sin(pose.fYawDegrees * DEGREES_TO_RADIANS),
		std::cos(pose.fYawDegrees * DEGREES_TO_RADIANS),
		contact ? static_cast<float>(contact->fLengthM) : boss.fPatternHitLength,
		contact ? static_cast<float>(contact->fAngleDegrees) : boss.fPatternHitAngleDegrees};
	outOwnerHits->push_back(std::move(hit));
}

// CGameRoom::Update_WorldEntities가 고정 tick마다 보스와 방의 플레이어 상태를 전달한다.
// catalog은 현재 실행 정의, activeThresholdCatalog는 새 체력 기믹 평가에 사용할 수 있는 정의다.
// 사망/대기/정의/대상 검사를 먼저 하고, IDLE/CHASE에서 선택한 뒤 실행 stage의 조준/판정/분기를 진행한다.
// 피해는 공용 hit runtime으로 적용하고 잡기/owner hit 요청은 출력에 모아 호출자가 후속 처리한다.
// 호출 · CGameRoom::Advance_ValtanPatternBrain(GameRoom_ValtanSimulation.cpp)
void CValtanBrain::Update(
	SERVER_WORLD_ENTITY& boss,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const CGameplayCatalog& catalog,
	const CServerNavigation& navigation,
	const float fixedDeltaSeconds,
	const uint32_t serverTick,
	const vector<LostArk::Shared::CombatCollision::CIRCLE_XZ>& coverCircles,
	vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents,
	const CGameplayCatalog* activeThresholdCatalog,
	const uint16_t activeThresholdGenerationEpoch,
	vector<SERVER_PLAYER_CAPTURE_REQUEST>* outCaptureRequests,
	const BOSS_PATTERN_SEQUENCE_DEFINITION* automaticSequenceOverride,
	vector<SERVER_BOSS_PATTERN_HIT>* outOwnerHits,
	const BOSS_BATTLE_PREVIEW_DEFINITION* battlePreview) const
{
	if (WORLD_BOOTSTRAP_KIND::BOSS != boss.eKind)
	{
		return;
	}

	// 판단 1. 죽은 보스는 남은 수직 보정을 복구하고 진행하던 패턴의 종료 근거를 남긴다. 사망한 뒤에도 마지막 자세나 패턴 회차가 계속 활성으로 보이지 않게 한다.
	if (0u == boss.iCurrentHp || SERVER_ENTITY_ACTION::DEAD == boss.eAction)
	{
		Abort_PatternOnDeath(boss, serverTick);
		return;
	}

	const BOSS_RUNTIME_PROFILE* bossProfile = catalog.Find_Boss(
		boss.bGhostPhasePatternLoopActive && boss.strArchetypeId == "BOSS_VALTAN" ? "BOSS_VALTAN_GHOST"
																				  : boss.strArchetypeId);
	const auto* patterns =
		nullptr != battlePreview ? &battlePreview->Patterns : catalog.Find_BossPatterns(boss.strEncounterId);

	if (nullptr == bossProfile || nullptr == patterns || patterns->empty())
	{
		VALTAN_DECISION_TRACE trace = MakeDecisionTraceHeader(boss, serverTick, Calculate_HealthBar(boss));
		trace.eResult = VALTAN_DECISION_RESULT::CATALOG_UNAVAILABLE;
		Record_DecisionTrace(std::move(trace));
		return;
	}

	// 판단 2. 완료된 Debug 시험 재생의 대기는 Server 상태다.
	// 다음 tick의 체력 경계 평가나 자동 선택이 이 상태를 덮지 않도록 먼저 반환한다.
	if (boss.bAutomaticPatternSequenceTestHold)
	{
		boss.bAutomaticPatternSequencePausedForRevive = false;
		boss.iAutomaticPatternSequencePauseLastTick = 0u;
		boss.iTargetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		boss.MovePath.clear();
		Transition(boss, SERVER_ENTITY_ACTION::IDLE, serverTick);
		return;
	}

	if (BOSS_PHASE_POLICY_KIND::HEALTH_PERCENT_THRESHOLD == bossProfile->PhasePolicy.eKind && boss.iMaximumHp > 0u &&
		bossProfile->PhasePolicy.iThresholdPercent > 0u &&
		static_cast<uint64_t>(boss.iCurrentHp) * 100u <=
			static_cast<uint64_t>(boss.iMaximumHp) * bossProfile->PhasePolicy.iThresholdPercent)
	{
		// phase는 보스 전투 snapshot의 일부이며 별도 revision 관리가 필요하다.
		// 그 revision을 관리하는 CBossCombatRuntime을 통해 갱신한다.
		(void)CBossCombatRuntime::Set_GameplayPhase(boss, 2u);
	}

	// 현재 공격의 정의와 이번에 지난 체력 경계를 읽을 정의를 구분한다. 새 기믹은 지금 예약하고
	// IDLE 또는 CHASE에서 다음 패턴을 선택할 때 꺼낸다. 이미 시작한 공격은 아래에서 계속 진행한다.
	const uint32_t currentHealthBar = Calculate_HealthBar(boss);
	const bool ownsPinnedProductSequence =
		nullptr == automaticSequenceOverride && boss.ProductSequencePinnedDefinitionRevision.Is_Valid() &&
		!boss.bScriptedPatternPlayback && !boss.bAutomaticPatternSequenceTestOverride;
	const CGameplayCatalog& thresholdCatalog =
		ownsPinnedProductSequence || nullptr == activeThresholdCatalog ? catalog : *activeThresholdCatalog;
	const auto* thresholdPatterns =
		nullptr != battlePreview ? &battlePreview->Patterns : thresholdCatalog.Find_BossPatterns(boss.strEncounterId);
	const BOSS_PATTERN_SEQUENCE_DEFINITION* thresholdSequence =
		nullptr != automaticSequenceOverride ? automaticSequenceOverride
											 : thresholdCatalog.Find_BossPatternSequence(boss.strEncounterId);

	if (nullptr == thresholdPatterns)
	{
		boss.bMechanicLedgerRequiresReset = true;
	}
	else if (
		nullptr != thresholdSequence &&
		BOSS_PATTERN_SEQUENCE_MODE::ORDERED_ONCE_THEN_IDLE == thresholdSequence->eMode &&
		!boss.bAutomaticPatternSequenceTestOverride)
	{
		// ORDERED_ONCE_THEN_IDLE은 HP로 자동 항목을 추가하거나 순서를 바꾸지 않는다.
		// 정의 갱신 뒤 과거 체력 경계를 다시 예약하지 않도록 마지막 평가 기록만 갱신한다.
		boss.iLastEvaluatedHealthBar = currentHealthBar;
		boss.iLastHealthMechanicGenerationEpoch = activeThresholdGenerationEpoch;
	}
	else
	{
		QueueCrossedHealthBarPatterns(
			boss,
			*thresholdPatterns,
			currentHealthBar,
			thresholdCatalog.Get_ActiveRevision(),
			activeThresholdGenerationEpoch,
			serverTick,
			battlePreview);
	}

	// 판단 3. 기믹 장부에 재설정이 필요하면 부활을 기다리는 자동 순서의 일시 정지 상태도 함께 정리한다. 잘못된 실행 이력을 이어서 다음 패턴을 고르지 않는다.
	if (boss.bMechanicLedgerRequiresReset)
	{
		boss.bAutomaticPatternSequencePausedForRevive = false;
		boss.iAutomaticPatternSequencePauseLastTick = 0u;
		VALTAN_DECISION_TRACE trace = MakeDecisionTraceHeader(boss, serverTick, currentHealthBar);
		trace.eResult = VALTAN_DECISION_RESULT::MECHANIC_RESET_REQUIRED;
		trace.eSource = trace.ePendingSource;
		Record_DecisionTrace(std::move(trace));
		boss.iTargetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		boss.MovePath.clear();
		Transition(boss, SERVER_ENTITY_ACTION::IDLE, serverTick);
		return;
	}

	float targetDistanceSquared = (numeric_limits<float>::max)();
	SERVER_PLAYER* target = SelectNearestEngageableTarget(boss, players, &targetDistanceSquared);
	const float engageDistance = (std::max)(boss.fEngageDistance, MaximumPatternRange(*patterns));
	const BOSS_PATTERN_SEQUENCE_DEFINITION* automaticSequence =
		nullptr != automaticSequenceOverride ? automaticSequenceOverride
											 : catalog.Find_BossPatternSequence(boss.strEncounterId);
	const bool sequenceIgnoresEngageDistance =
		nullptr != automaticSequence &&
		BOSS_PATTERN_SEQUENCE_MODE::ORDERED_ONCE_THEN_IDLE == automaticSequence->eMode &&
		!boss.bScriptedPatternPlayback && !boss.bAutomaticPatternSequenceTestOverride;
	const bool continueTargetlessScheduledArenaStage =
		nullptr == target && CanContinueTargetlessScheduledArenaStage(boss, *patterns);
	const bool continueTargetlessOwnedGrabPattern =
		nullptr == target && CanContinueTargetlessOwnedGrabPattern(boss, players, *patterns);
	const bool continueTargetlessOwnedBindPattern =
		nullptr == target && CanContinueTargetlessOwnedBindPattern(boss, players, *patterns);
	const bool continueTargetlessPatternFollowup =
		nullptr == target &&
		(boss.PendingPatternFollowup.Is_Pending() || (boss.iPatternFollowupDepth > 0u && !boss.strPatternId.empty()));
	const auto* runningDefinition = FindPattern(*patterns, boss.strPatternId);

	// 마지막 stage의 예약 판정 기회를 모두 처리했다면 남은 종료 시간을 진행할 수 있다.
	// 마지막 대상을 처치한 뒤에도 NO_VALID_TARGET으로 취소하지 않기 위한 조건이다.
	const bool terminalStageDamageCommitted = nullptr == target && !players.empty() && nullptr != runningDefinition &&
											  boss.iPatternStageIndex + 1u == runningDefinition->Stages.size() &&
											  0u != boss.iPatternHitCount &&
											  boss.iAppliedPatternHitCount >= boss.iPatternHitCount;
	const bool floorWipe = "VALTAN_FLOOR_WIPE_130" == boss.strPatternId;
	const bool highJump = "VALTAN_HIGH_JUMP" == boss.strPatternId;
	const bool finalHitCommitted = 0u != boss.iPatternHitCount && boss.iAppliedPatternHitCount >= boss.iPatternHitCount;

	// 이 마지막 타격들은 순서형 실행과 ID 지정 시험 재생 모두에서 남은 이동/회복을 끝낸다.
	// 마지막 대상을 처치한 경우도 포함한다.
	const bool continueTargetlessCommittedFinalStrike =
		nullptr == target && !players.empty() && (floorWipe || highJump) &&
		("RECOVERY" == boss.strPatternStageId ||
		 (finalHitCommitted &&
		  ((floorWipe && "SECOND_SMASH" == boss.strPatternStageId) || (highJump && "LAND" == boss.strPatternStageId))));
	const bool independentFinaleOrChild =
		!players.empty() && (LostArk::Shared::INVALID_NET_ENTITY_ID != boss.iOwnerBossNetEntityId ||
							 (nullptr != runningDefinition &&
							  BOSS_PATTERN_FINALE_KIND::GHOST_PORTAL_LOOP == runningDefinition->Finale.eKind));
	const bool continueTargetlessRunningStage =
		continueTargetlessScheduledArenaStage || continueTargetlessOwnedGrabPattern ||
		continueTargetlessOwnedBindPattern || continueTargetlessCommittedFinalStrike || terminalStageDamageCommitted ||
		continueTargetlessPatternFollowup || independentFinaleOrChild;

	// 판단 4. 위에서 허용한 독립 진행 조건 외에 대상이 없거나 사거리를 벗어나면 현재 패턴을 끝낸다.
	// NO_VALID_TARGET은 재시도 가능한 대기로 처리하며, FinishPattern이 순서형 커서나 체력 기믹 대기열을 보존한다.
	if ((!continueTargetlessRunningStage && nullptr == target) ||
		(!sequenceIgnoresEngageDistance && nullptr != target &&
		 targetDistanceSquared > engageDistance * engageDistance))
	{
		VALTAN_DECISION_TRACE trace = MakeDecisionTraceHeader(boss, serverTick, currentHealthBar);
		trace.Candidates.reserve((std::min)(patterns->size(), MAX_DECISION_CANDIDATE_COUNT));

		const BOSS_PATTERN_ROTATION_DEFINITION* noTargetRotation =
			Find_UpdateRotation(boss, catalog, battlePreview, boss.iPhase, currentHealthBar);
		const BOSS_PATTERN_ROTATION_DEFINITION* managedNoTargetRotation =
			nullptr != noTargetRotation &&
					BOSS_PATTERN_ROTATION_SELECTION_MODE::WEIGHTED_POOL == noTargetRotation->eSelectionMode
				? noTargetRotation
				: nullptr;
		VALTAN_PATTERN_SELECTION_RESULT evaluated = SelectNormalPattern(
			boss,
			*patterns,
			catalog.Find_IntroPatternId(boss.strEncounterId),
			currentHealthBar,
			0.f,
			serverTick,
			std::move(trace),
			VALTAN_DECISION_SOURCE::NONE,
			managedNoTargetRotation,
			false);

		trace = std::move(evaluated.Trace);
		trace.eSource = VALTAN_DECISION_SOURCE::NONE;
		trace.eResult = VALTAN_DECISION_RESULT::NO_VALID_TARGET;
		trace.strSelectedPatternId.clear();
		trace.iTotalWeight = 0u;
		trace.iRawRandomInput = 0u;
		trace.iMixedRandomValue = 0u;
		trace.iRandomTicket = 0u;
		Record_DecisionTrace(std::move(trace));
		FinishPattern(boss, serverTick, false, SERVER_BOSS_MECHANIC_FAILURE::NO_VALID_TARGET);
		boss.iTargetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		boss.MovePath.clear();
		return;
	}

	if (nullptr == target)
	{
		boss.iTargetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		boss.MovePath.clear();
	}
	else
	{
		boss.iTargetEntityId = target->iNetEntityId;
	}

	const float distance = nullptr == target ? 0.f : std::sqrt(targetDistanceSquared);

	if (SERVER_ENTITY_ACTION::IDLE == boss.eAction || SERVER_ENTITY_ACTION::CHASE == boss.eAction)
	{
		VALTAN_DECISION_TRACE trace = MakeDecisionTraceHeader(boss, serverTick, currentHealthBar);
		trace.iTargetNetEntityId = nullptr == target ? LostArk::Shared::INVALID_NET_ENTITY_ID : target->iNetEntityId;
		trace.fTargetDistance = distance;
		trace.Candidates.reserve((std::min)(patterns->size(), MAX_DECISION_CANDIDATE_COUNT));

		const bool selectingPatternFollowup = boss.PendingPatternFollowup.Is_Pending();
		const BOSS_PATTERN_DEFINITION* selected = SelectPattern(
			boss,
			*patterns,
			catalog.Get_ActiveRevision(),
			catalog.Find_IntroPatternId(boss.strEncounterId),
			automaticSequence,
			Find_UpdateRotation(boss, catalog, battlePreview, boss.iPhase, currentHealthBar),
			currentHealthBar,
			distance,
			serverTick,
			trace);

		Record_DecisionTrace(std::move(trace));

		if (nullptr == selected)
		{
			Update_Pursuit(boss, target, automaticSequence, navigation, fixedDeltaSeconds, serverTick);
			return;
		}

		boss.MovePath.clear();

		// 사방 공격은 저작된 시작 방향을 유지한다.
		// BeginPattern의 조준 정책 적용 전에도 최근접 대상 방향으로 미리 회전시키지 않는다.
		if (nullptr != target && selected->strPatternId != "VALTAN_SEQUENCE_FOUR" &&
			BOSS_PATTERN_TARGET_POLICY::LOCK_RANDOM_ALIVE_BEHIND_ON_START != selected->eTargetPolicy)
		{
			const float deltaX = target->fPositionX - boss.fPositionX;
			const float deltaZ = target->fPositionZ - boss.fPositionZ;
			boss.fYawDegrees = std::atan2(deltaX, deltaZ) * RADIANS_TO_DEGREES;
		}

		if (nullptr == automaticSequenceOverride && boss.bAutomaticPatternSequenceStepRunning &&
			!boss.ProductSequencePinnedDefinitionRevision.Is_Valid())
		{
			boss.ProductSequencePinnedDefinitionRevision = catalog.Get_ActiveRevision();
		}

		if (!selectingPatternFollowup)
		{
			boss.iPatternFollowupDepth = 0u;
			boss.iPatternFollowupRootSequence = 0u;
		}

		BeginPattern(boss, *selected, players, target, catalog.Get_ActiveRevision(), serverTick);
	}

	const BOSS_PATTERN_DEFINITION* currentPattern = FindPattern(*patterns, boss.strPatternId);

	if (nullptr == currentPattern || boss.iPatternStageIndex >= currentPattern->Stages.size())
	{
		FinishPattern(boss, serverTick, false, SERVER_BOSS_MECHANIC_FAILURE::INVALID_RUNNING_DEFINITION);
		return;
	}

	UpdatePatternTargetAndAim(boss, *currentPattern, players, target, serverTick);

	const BOSS_PATTERN_STAGE_DEFINITION& currentStage = currentPattern->Stages[boss.iPatternStageIndex];
	(void)TryConsumeDamageLessCounterProxy(boss, players, catalog, currentStage, serverTick, outDamageEvents);

	if (ApplyPublishedOutcomeBranch(boss, *currentPattern, currentStage, serverTick))
	{
		Refresh_EnteredStageAim(boss, players, serverTick, currentPattern);
		return;
	}

	// 갑옷 파괴 반응이 대기 중이면 현재 패턴에 선언된 PART_BREAK stage를 찾는다.
	// 일반 시간 진행으로 우연히 다음에 놓인 stage를 반응으로 사용하지 않는다.
	if (boss.bPendingArmorBreakReaction)
	{
		boss.bPendingArmorBreakReaction = false;

		for (uint32_t reactionIndex = 0u; reactionIndex < currentPattern->Stages.size(); ++reactionIndex)
		{
			if (BOSS_PATTERN_STAGE_KIND::PART_BREAK != currentPattern->Stages[reactionIndex].eStageKind)
			{
				continue;
			}

			EnterPatternStage(boss, currentPattern->Stages[reactionIndex], reactionIndex, serverTick);
			Refresh_EnteredStageAim(boss, players, serverTick, currentPattern);
			return;
		}
	}

	const uint64_t elapsedStageTicks = StageElapsedTicks(boss, serverTick);
	// 표시/이동용 초 단위 시간도 같은 정수 stage tick에서 계산한다.
	// 예약 판정과 stage 마감은 누적 float delta 대신 정수 시간 비교를 사용한다.
	boss.fActionElapsedSeconds = static_cast<float>(elapsedStageTicks) / static_cast<float>(SERVER_TICK_HZ);
	Advance_ArenaBreakLeap(boss);

	if (BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_CROSS_ARENA == boss.ePatternStageMotionKind &&
		boss.iPatternStageDurationMs > 0u)
	{
		const float ratio = std::clamp(
			boss.fActionElapsedSeconds * 1000.f / static_cast<float>(boss.iPatternStageDurationMs),
			0.f,
			1.f);

		boss.fPositionX = boss.fPortalStartX + (boss.fPortalEndX - boss.fPortalStartX) * ratio;
		boss.fPositionZ = boss.fPortalStartZ + (boss.fPortalEndZ - boss.fPortalStartZ) * ratio;
		boss.fPositionY = boss.fSpawnPositionY;
	}

	// 판단 5. 지속 판정은 시작 시각을 포함하고 종료 시각을 제외한다.
	// 예를 들어 [100, 200)ms라면 30Hz에서 단계 경과 3, 4, 5틱에만 이 블록에 들어온다.
	if (BOSS_PATTERN_HIT_ACTIVATION_KIND::ACTIVE_WINDOW == boss.ePatternHitActivationKind &&
		HasElapsedMilliseconds(elapsedStageTicks, boss.iPatternHitActivationStartMs) &&
		!HasElapsedMilliseconds(
			elapsedStageTicks,
			boss.iPatternHitActivationStartMs + boss.iPatternHitActivationLifetimeMs))
	{
		ApplyPatternHit(boss, players, catalog, serverTick, coverCircles, outDamageEvents, outCaptureRequests);
		Append_OwnerCone(boss, currentStage, nullptr, outOwnerHits);
	}

	// 판단 6. 예약 판정은 아직 소비하지 않은 시각부터 차례로 검사한다.
	// iAppliedPatternHitCount는 처리한 기회 수다.
	// 한 tick에 여러 시각이 지났으면 while로 모두 소비하지만 과거 위치를 재현하지는 않는다.
	// 각 ApplyPatternHit은 지금의 boss/players 위치로 검사하며 miss여도 아래 카운터가 증가한다.
	while (boss.iAppliedPatternHitCount < boss.iPatternHitCount)
	{
		const uint32_t hitOffsetMs =
			currentStage.HitOffsetsMs.empty()
				? boss.iPatternHitDelayMs + boss.iAppliedPatternHitCount * boss.iPatternHitIntervalMs
				: currentStage.HitOffsetsMs[boss.iAppliedPatternHitCount];

		if (!HasElapsedMilliseconds(elapsedStageTicks, hitOffsetMs))
		{
			break;
		}

		const auto* contact = boss.iAppliedPatternHitCount < currentStage.AttackContacts.size()
								  ? &currentStage.AttackContacts[boss.iAppliedPatternHitCount]
								  : nullptr;

		ApplyPatternHit(boss, players, catalog, serverTick, coverCircles, outDamageEvents, outCaptureRequests, contact);
		Append_OwnerCone(boss, currentStage, contact, outOwnerHits);

		if (boss.bPortalMotionActive)
		{
			boss.fPortalLastHitSampleX = boss.fPositionX;
			boss.fPortalLastHitSampleZ = boss.fPositionZ;
		}

		// 이번 기회가 피해를 주지 못했어도 다시 시도하지 않는다. 다음 stage 진입 시 0으로 초기화한다.
		++boss.iAppliedPatternHitCount;
	}

	if (!HasElapsedMilliseconds(elapsedStageTicks, boss.iPatternStageDurationMs))
	{
		return;
	}

	// 이번 tick에 만든 잡기 요청은 Brain 반환 뒤 GameRoom이 확정한다.
	// 일반 마감에서는 미확정 요청을 잡기 실패로 분류하지 않도록 다음 tick까지 기다린다.
	// 이미 소비한 예약 판정 기회는 그 대기 tick에 다시 적용하지 않는다.
	if (BOSS_PATTERN_PLAYER_RESPONSE::CAPTURE == currentStage.ePlayerResponse && nullptr != outCaptureRequests &&
		!outCaptureRequests->empty())
	{
		return;
	}

	if (ApplyTimeoutBranch(boss, *currentPattern, currentStage, players, serverTick))
	{
		Refresh_EnteredStageAim(boss, players, serverTick, currentPattern);
		return;
	}

	const uint32_t nextStageIndex = NextClockStageIndex(*currentPattern, boss.iPatternStageIndex);

	if (nextStageIndex >= currentPattern->Stages.size())
	{
		FinishPattern(boss, serverTick, true);
		return;
	}

	EnterPatternStage(boss, currentPattern->Stages[nextStageIndex], nextStageIndex, serverTick);
	// 새 조준 stage의 대상도 진입 snapshot에 맞춰 갱신한다.
	// 시간 0부터 대상을 따르는 cue가 첫 snapshot에서 대상을 놓치지 않도록 한다.
	Refresh_EnteredStageAim(boss, players, serverTick, currentPattern);
}

// GameRoom이 Brain Update 뒤에 요청하는 XZ 이동 제안이다. 실제 위치 commit과 충돌 처리는 호출자가 맡는다.
// 직접 위치 갱신 중인 도약/횡단을 제외하고 중앙 이동, 포탈 돌진, 루트모션, 고정 전진을 순서대로 검사한다.
// 실패 시 출력이 일부 계산되었을 수 있으므로 true일 때만 제안값을 사용한다.
// 호출 · CGameRoom::Update_ValtanStageMotion(GameRoom_ValtanSimulation.cpp)
bool CValtanBrain::Try_BuildStageMotion(
	const SERVER_WORLD_ENTITY& boss, const float fixedDeltaSeconds, float& outProposedX, float& outProposedZ) const
{
	if (!std::isfinite(fixedDeltaSeconds) || fixedDeltaSeconds <= 0.f)
	{
		return false;
	}

	// 판단 1. 도약 곡선이나 아레나 횡단이 직접 X/Z를 갱신하는 동안에는 별도 이동을 제안하지 않는다.
	// 여기에 클립 루트모션까지 더하면 시작 위치와 착지점이 달라지기 때문이다.
	// 도약 정점 상태가 해제된 후속 stage는 자기 루트모션을 사용할 수 있다.
	if (boss.fLeapApexHeight > 0.f ||
		BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_CROSS_ARENA == boss.ePatternStageMotionKind)
	{
		return false;
	}

	// 중앙 이동의 제안값은 GameRoom이 실제 이동 처리에 사용한다.
	// 다음 고정 간격까지 포함한 진행률로 끝점을 계산하며, 이 경로에는 클립 루트모션을 더하지 않는다.
	if (BOSS_PATTERN_STAGE_MOTION_KIND::TO_ARENA_CENTER == boss.ePatternStageMotionKind)
	{
		if (0u == boss.iPatternStageDurationMs || !std::isfinite(boss.fActionElapsedSeconds) ||
			!std::isfinite(boss.fPatternStageOriginX) || !std::isfinite(boss.fPatternStageOriginZ) ||
			!std::isfinite(boss.fSpawnPositionX) || !std::isfinite(boss.fSpawnPositionZ))
		{
			return false;
		}

		const float ratio = std::clamp(
			(boss.fActionElapsedSeconds + fixedDeltaSeconds) * 1000.f /
				static_cast<float>(boss.iPatternStageDurationMs),
			0.f,
			1.f);

		outProposedX = boss.fPatternStageOriginX + (boss.fSpawnPositionX - boss.fPatternStageOriginX) * ratio;
		outProposedZ = boss.fPatternStageOriginZ + (boss.fSpawnPositionZ - boss.fPatternStageOriginZ) * ratio;
		return std::isfinite(outProposedX) && std::isfinite(outProposedZ);
	}

	// 포탈 대상 돌진은 저작된 지연 뒤에 정해진 속도와 거리로 진행한다.
	// 이 분기가 남은 클립 루트모션보다 우선하므로 두 이동을 중복 적용하지 않는다.
	if (BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH == boss.ePatternStageMotionKind)
	{
		if (!boss.bPortalRushTargetLocked || !std::isfinite(boss.fPortalRushSpeedMps) ||
			boss.fPortalRushSpeedMps <= 0.f || !std::isfinite(boss.fPortalRushDistanceM) ||
			boss.fPortalRushDistanceM <= 0.f)
		{
			return false;
		}

		const float delaySeconds = static_cast<float>(boss.iPortalRushRetargetDelayMs) * MILLISECONDS_TO_SECONDS;
		const float travelSeconds = boss.fPortalRushDistanceM / boss.fPortalRushSpeedMps;
		const float previousStageSeconds = (std::max)(0.f, boss.fActionElapsedSeconds - fixedDeltaSeconds);
		const float previousTravelSeconds = std::clamp(previousStageSeconds - delaySeconds, 0.f, travelSeconds);
		const float currentTravelSeconds = std::clamp(boss.fActionElapsedSeconds - delaySeconds, 0.f, travelSeconds);
		const float distance = (currentTravelSeconds - previousTravelSeconds) * boss.fPortalRushSpeedMps;

		if (!std::isfinite(distance) || distance <= 0.f)
		{
			return false;
		}

		const float yawRadians = boss.fYawDegrees * DEGREES_TO_RADIANS;
		outProposedX = boss.fPositionX + std::sin(yawRadians) * distance;
		outProposedZ = boss.fPositionZ + std::cos(yawRadians) * distance;
		return std::isfinite(outProposedX) && std::isfinite(outProposedZ);
	}

	// 루트모션 샘플이 있으면 이전 tick과 현재 tick의 누적 거리 차를 이번 이동량으로 사용한다.
	// 샘플이 없고 FORWARD 이동이 선언된 경우에는 stage 거리/시간으로 구한 속도를 사용한다.
	float distance = 0.f;

	// 판단 2. 실행 단계에 실제 루트 키가 있으면 이전 경과와 현재 경과의 차이를 이동량으로 쓴다. 누적 전진 거리를 한 프레임의 이동으로 다시 더하지 않는다.
	if (!boss.PatternStageRootMotion.empty())
	{
		const float previousSeconds = (std::max)(0.f, boss.fActionElapsedSeconds - fixedDeltaSeconds);
		float previousForward = 0.f;
		float currentForward = 0.f;

		Sample_StageRootMotionForward(boss.PatternStageRootMotion, previousSeconds, previousForward);
		Sample_StageRootMotionForward(boss.PatternStageRootMotion, boss.fActionElapsedSeconds, currentForward);
		distance = currentForward - previousForward;

		if (0.f == distance)
		{
			return false;
		}
	}
	else
	{
		if (BOSS_PATTERN_STAGE_MOTION_KIND::FORWARD != boss.ePatternStageMotionKind ||
			!std::isfinite(boss.fPatternForcedMotionSpeed) || boss.fPatternForcedMotionSpeed <= 0.f)
		{
			return false;
		}

		distance = boss.fPatternForcedMotionSpeed * fixedDeltaSeconds;
	}

	if (!std::isfinite(distance))
	{
		return false;
	}

	const float yawRadians = boss.fYawDegrees * DEGREES_TO_RADIANS;
	outProposedX = boss.fPositionX + std::sin(yawRadians) * distance;
	outProposedZ = boss.fPositionZ + std::cos(yawRadians) * distance;

	return std::isfinite(outProposedX) && std::isfinite(outProposedZ);
}

// 돌진 충돌 contract test에서 강제 속도로 다음 XZ 위치를 계산하는 공개 함수다.
// boss를 변경하지 않으며 false인 경우 출력 좌표를 사용하면 안 된다.
// 검사 호출 · CServerGameplayContractRunner::Run(ServerGameplayContractTests_Runner.cpp)
bool CValtanBrain::Try_BuildImpactMotion(
	const SERVER_WORLD_ENTITY& boss, const float fixedDeltaSeconds, float& outProposedX, float& outProposedZ) const
{
	if (!boss.bPatternChargeImpact || !std::isfinite(boss.fPatternForcedMotionSpeed) ||
		boss.fPatternForcedMotionSpeed <= 0.f || !std::isfinite(fixedDeltaSeconds) || fixedDeltaSeconds <= 0.f)
	{
		return false;
	}

	const float yawRadians = boss.fYawDegrees * DEGREES_TO_RADIANS;
	const float distance = boss.fPatternForcedMotionSpeed * fixedDeltaSeconds;
	outProposedX = boss.fPositionX + std::sin(yawRadians) * distance;
	outProposedZ = boss.fPositionZ + std::cos(yawRadians) * distance;

	return std::isfinite(outProposedX) && std::isfinite(outProposedZ);
}

// GameRoom이 벽 충돌을 확정한 뒤 현재 stage의 WALL_CONTACT 분기를 적용한다.
// 분기를 처리하면 강제 이동 속도를 0으로 두며, 벽 파괴/후속 stage action의 transaction은 GameRoom이 소유한다.
// 호출 · CGameRoom::Update_ValtanStageMotion(GameRoom_ValtanSimulation.cpp)
bool CValtanBrain::Complete_ImpactStage(
	SERVER_WORLD_ENTITY& boss, const CGameplayCatalog& catalog, const uint32_t serverTick) const
{
	if (!boss.bPatternChargeImpact)
	{
		return false;
	}

	const auto* patterns = catalog.Find_BossPatterns(boss.strEncounterId);
	const BOSS_PATTERN_DEFINITION* pattern = nullptr;

	if (nullptr != patterns)
	{
		pattern = FindPattern(*patterns, boss.strPatternId);
	}

	if (nullptr == pattern || boss.iPatternStageIndex >= pattern->Stages.size())
	{
		return false;
	}

	const BOSS_PATTERN_STAGE_DEFINITION& stage = pattern->Stages[boss.iPatternStageIndex];
	auto branch = stage.Branches.begin();

	for (; branch != stage.Branches.end(); ++branch)
	{
		const BOSS_PATTERN_STAGE_BRANCH& candidate = *branch;

		if (BOSS_PATTERN_STAGE_OUTCOME::WALL_CONTACT == candidate.eOutcome)
		{
			break;
		}
	}

	// 판단 1. 돌진 충돌이 실제로 일어났어도 현재 단계에 벽 접촉 분기가 있고 이를 적용해야 단계를 끝낸다. 일반 시간 만료 분기로 대체하지 않는다.
	if (stage.Branches.end() == branch || !ApplyStageBranch(boss, *pattern, *branch, serverTick))
	{
		return false;
	}

	boss.fPatternForcedMotionSpeed = 0.f;

	return true;
}

auto CValtanBrain::Find_Outcome(
	const vector<BOSS_PATTERN_STAGE_BRANCH>& entries, const BOSS_PATTERN_STAGE_OUTCOME outcome)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& candidate = *it;

		if (outcome == candidate.eOutcome)
		{
			return it;
		}
	}

	return std::end(entries);
}

// GameRoom이 잡기 돌진의 navigation 막힘을 확인한 뒤 호출한다.
// NAVIGATION_BLOCKED 분기가 있어야 진입하며, 확정 명단에 맞는 ALL/ANY 잡기 분기를 우선 적용한다.
// 호출 · CGameRoom::Update_ValtanStageMotion(GameRoom_ValtanSimulation.cpp)
bool CValtanBrain::Complete_NavigationBlockedStage(
	SERVER_WORLD_ENTITY& boss,
	const map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const CGameplayCatalog& catalog,
	const uint32_t serverTick) const
{
	const auto* patterns = catalog.Find_BossPatterns(boss.strEncounterId);
	const auto* pattern = nullptr == patterns ? nullptr : FindPattern(*patterns, boss.strPatternId);

	// 판단 1. 길이 막힌 보스가 실행하던 패턴과 단계가 유효해야 막힘 결과로 전환할 수 있다. 이미 바뀐 패턴에서 다음 단계를 임의로 시작하지 않는다.
	if (nullptr == pattern || boss.iPatternStageIndex >= pattern->Stages.size())
	{
		return false;
	}

	const auto& stage = pattern->Stages[boss.iPatternStageIndex];
	auto blocked = stage.Branches.begin();

	for (; blocked != stage.Branches.end(); ++blocked)
	{
		const BOSS_PATTERN_STAGE_BRANCH& branch = *blocked;

		if (BOSS_PATTERN_STAGE_OUTCOME::NAVIGATION_BLOCKED == branch.eOutcome)
		{
			break;
		}
	}

	if (blocked == stage.Branches.end())
	{
		return false;
	}

	const SERVER_BOSS_GRAB_ROSTER roster = Classify_GrabbedPlayers(boss, players);

	for (const auto outcome :
		 {BOSS_PATTERN_STAGE_OUTCOME::ALL_PLAYERS_GRABBED, BOSS_PATTERN_STAGE_OUTCOME::ANY_PLAYER_GRABBED})
	{
		const bool eligible = BOSS_PATTERN_STAGE_OUTCOME::ALL_PLAYERS_GRABBED == outcome
								  ? SERVER_BOSS_GRAB_CLASSIFICATION::ALL == roster.eClassification
								  : roster.iGrabbedCount > 0u;

		if (!eligible)
		{
			continue;
		}

		const auto branch = Find_Outcome(stage.Branches, outcome);

		if (branch != stage.Branches.end())
		{
			return ApplyStageBranch(boss, *pattern, *branch, serverTick);
		}
	}

	return ApplyStageBranch(boss, *pattern, *blocked, serverTick);
}

// GameRoom의 피날레 반복 처리에서 같은 고정 revision의 패턴을 새 sequence로 다시 시작한다.
// 피날레 종류/생존/시간/sequence 조건이 맞지 않으면 상태를 바꾸지 않고 false다.
// 호출 · CGameRoom::Update_ValtanWorldEntity(GameRoom_ValtanSimulation.cpp)
bool CValtanBrain::Restart_FinaleCycle(
	SERVER_WORLD_ENTITY& boss,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const BOSS_PATTERN_DEFINITION& pattern,
	const uint32_t serverTick) const
{
	if (BOSS_PATTERN_FINALE_KIND::GHOST_PORTAL_LOOP != pattern.Finale.eKind || pattern.Stages.empty() ||
		0u == boss.iCurrentHp || 0u == serverTick || (numeric_limits<uint32_t>::max)() == boss.iPatternSequence)
	{
		return false;
	}

	const auto revision = boss.PinnedDefinitionRevision;

	// 재시작 호출에는 미리 계산한 최근접 대상이 없다.
	// BeginPattern의 같은 대상 정책을 다시 거쳐 현재 보스 위치를 기준으로 선택한다.
	BeginPattern(boss, pattern, players, nullptr, revision, serverTick);

	return true;
}

// EnterPatternStage가 새 이동 정의를 boss의 포탈 실행 상태로 복사한다.
// 대상 돌진은 시작점만 준비하고 별도 잠금 호출이 경로를 확정한다. 횡단은 모서리와 반대 경계로 위치를 설정한다.
// 호출 · CGameRoom::Commit_BossPatternPlayerStageActions(GameRoom_BossStageActions.cpp), ValtanPattern::EnterPatternStage(ValtanPatternStages.cpp)
void CValtanBrain::Configure_PortalMotion(SERVER_WORLD_ENTITY& boss, const BOSS_PATTERN_STAGE_DEFINITION& stage)
{
	boss.bPortalMotionActive = Is_PortalMotion(stage.Motion.eKind);
	boss.bPortalRushTargetLocked = false;
	boss.iPortalRushRetargetDelayMs = 0u;
	boss.fPortalRushSpeedMps = 0.f;
	boss.fPortalRushDistanceM = 0.f;

	if (!boss.bPortalMotionActive)
	{
		return;
	}

	boss.MovePath.clear();

	// 판단 1. 대상 돌진은 진입할 때 시작점과 재조준 지연부터 보관하고 경로 고정은 뒤에 한다. 모서리에서 반대편으로 횡단하는 포탈의 끝점 계산과 구분한다.
	if (BOSS_PATTERN_STAGE_MOTION_KIND::PORTAL_TARGET_RUSH == stage.Motion.eKind)
	{
		boss.iPortalRushRetargetDelayMs = stage.Motion.iRetargetDelayMs;
		boss.fPortalRushSpeedMps = stage.Motion.fSpeedMps;
		boss.fPortalRushDistanceM = stage.Motion.fDistance;
		boss.fPortalStartX = boss.fPositionX;
		boss.fPortalStartZ = boss.fPositionZ;
		boss.fPortalEndX = boss.fPortalStartX;
		boss.fPortalEndZ = boss.fPortalStartZ;
		boss.fPortalLastHitSampleX = boss.fPositionX;
		boss.fPortalLastHitSampleZ = boss.fPositionZ;
		return;
	}

	const float signX = 0u == stage.Motion.iCornerIndex || 3u == stage.Motion.iCornerIndex ? -1.f : 1.f;
	const float signZ = stage.Motion.iCornerIndex < 2u ? -1.f : 1.f;
	boss.fPortalStartX = boss.fSpawnPositionX + signX * stage.Motion.fHalfExtentsX;
	boss.fPortalStartZ = boss.fSpawnPositionZ + signZ * stage.Motion.fHalfExtentsZ;
	float deltaX = boss.bHasPatternTargetLastPosition ? boss.fPatternTargetLastPositionX - boss.fPortalStartX
													  : -signX * stage.Motion.fHalfExtentsX;
	float deltaZ = boss.bHasPatternTargetLastPosition ? boss.fPatternTargetLastPositionZ - boss.fPortalStartZ
													  : -signZ * stage.Motion.fHalfExtentsZ;

	if (deltaX * signX >= -0.001f || deltaZ * signZ >= -0.001f)
	{
		deltaX = -signX * stage.Motion.fHalfExtentsX;
		deltaZ = -signZ * stage.Motion.fHalfExtentsZ;
	}

	const float scale = (std::min)(2.f * stage.Motion.fHalfExtentsX / std::fabs(deltaX),
								   2.f * stage.Motion.fHalfExtentsZ / std::fabs(deltaZ));

	boss.fPortalEndX = boss.fPortalStartX + deltaX * scale;
	boss.fPortalEndZ = boss.fPortalStartZ + deltaZ * scale;
	boss.fPositionX = boss.fPortalStartX;
	boss.fPositionY = boss.fSpawnPositionY;
	boss.fPositionZ = boss.fPortalStartZ;
	boss.fYawDegrees = std::atan2(deltaX, deltaZ) * RADIANS_TO_DEGREES;
	boss.fPortalLastHitSampleX = boss.fPositionX;
	boss.fPortalLastHitSampleZ = boss.fPositionZ;
}

// GameRoom의 stage action commit이 대상 재선택 이후 호출하는 공개 진입점이다. 내부 경로 잠금 결과를 전달한다.
// 호출 · CGameRoom::Commit_BossPatternPlayerStageActions(GameRoom_BossStageActions.cpp)
bool CValtanBrain::Lock_PortalTargetRushAtStageStart(SERVER_WORLD_ENTITY& boss)
{
	return LockPortalTargetRushAtStageStart(boss);
}

// Update가 만든 선택 결과를 고정 크기 링 버퍼에 이동 저장한다.
// 기록 상한을 넘으면 오래된 항목을 덮으며, 게임플레이 상태와 별도로 진단 sequence를 진행한다.
// 호출 · CValtanBrain::Update
void CValtanBrain::Record_DecisionTrace(VALTAN_DECISION_TRACE&& trace) const
{
	trace.iTraceSequence = m_iNextDecisionTraceSequence;
	m_iNextDecisionTraceSequence =
		(numeric_limits<uint64_t>::max)() == m_iNextDecisionTraceSequence ? 1u : m_iNextDecisionTraceSequence + 1u;
	m_DecisionTraces[m_iDecisionTraceWriteIndex] = std::move(trace);
	m_iDecisionTraceWriteIndex = (m_iDecisionTraceWriteIndex + 1u) % MAX_DECISION_TRACE_COUNT;
	m_iDecisionTraceCount = (std::min)(m_iDecisionTraceCount + 1u, MAX_DECISION_TRACE_COUNT);
}

NS_END
