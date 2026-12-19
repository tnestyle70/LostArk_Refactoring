// 경로 이동과 피격·엄폐 판정을 담당한다.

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

// Update의 전투 이탈 거리 상한을 위해 정의 목록의 최대 사거리를 구한다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
float MaximumPatternRange(const vector<BOSS_PATTERN_DEFINITION>& patterns)
{
	float maximum = 0.f;

	for (const BOSS_PATTERN_DEFINITION& pattern : patterns)
	{
		maximum = (std::max)(maximum, pattern.fMaximumRange);
	}

	return maximum;
}

static bool Commit_Step(
	SERVER_WORLD_ENTITY& boss, const CServerNavigation& navigation, const float x, const float z, const float detachedY)
{
	// 판단 1. 보행 격자가 없는 실행은 목적 좌표를 직접 반영하는 기존 경로를 쓴다. 격자가 준비된 경우에만 실제 지면과 단차를 확인해 보스 위치를 확정한다.
	if (!navigation.Is_Loaded())
	{
		boss.fPositionX = x;
		boss.fPositionY = detachedY;
		boss.fPositionZ = z;
		return true;
	}

	SERVER_NAV_POINT previous{boss.fPositionX, boss.fPositionY, boss.fPositionZ};
	bool recovering = navigation.Is_PointInVoidRegion(previous.x, previous.z);
	SERVER_NAV_POINT source{};

	if (!(recovering ? navigation.Sample_Position(previous.x, previous.z, source, previous.y)
					 : navigation.Sample_SurfacePosition(previous.x, previous.z, source)) ||
		!navigation.Is_HeightTransitionAllowed(previous.y, source.y))
	{
		return false;
	}

	const float dx = x - previous.x, dz = z - previous.z;
	const float distance = std::hypot(dx, dz);
	const float sampleStep = (std::max)(0.01f, navigation.Get_CellSize() * 0.5f);

	if (!std::isfinite(distance) || !std::isfinite(sampleStep))
	{
		return false;
	}

	const auto count = static_cast<uint32_t>((std::max)(1.f, std::ceil(distance / sampleStep)));

	for (uint32_t sample = 1u; sample <= count; ++sample)
	{
		const float fraction = static_cast<float>(sample) / count;
		const float nextX = boss.fPositionX + dx * fraction;
		const float nextZ = boss.fPositionZ + dz * fraction;
		const bool overVoid = navigation.Is_PointInVoidRegion(nextX, nextZ);
		const bool walkable = navigation.Is_PointWalkableExact(nextX, nextZ, previous.y);
		SERVER_NAV_POINT next{};

		if (!walkable && !(recovering && overVoid))
		{
			return false;
		}

		// 판단 2. 복구 중인 이동은 다음 지점이 기존 지면과 이어지고 높이 차가 허용 범위여야 한다. 같은 XZ에서 먼 층으로 한 번에 뛰는 복구를 승인하지 않는다.
		if (recovering)
		{
			if (!navigation.Sample_Position(nextX, nextZ, next, previous.y) || std::abs(next.y - previous.y) > 1.f)
			{
				return false;
			}

			if (overVoid)
			{
				next.y = previous.y;
			}
			else
			{
				recovering = false;
			}
		}
		else if (
			!navigation.Sample_SurfacePosition(nextX, nextZ, next) ||
			!navigation.Is_HeightTransitionAllowed(previous.y, next.y) ||
			!navigation.Resolve_TraversalStep(previous.x, previous.z, nextX, nextZ, next, previous.y))
		{
			return false;
		}

		previous = next;
	}

	boss.fPositionX = previous.x;
	boss.fPositionY = previous.y;
	boss.fPositionZ = previous.z;

	return true;
}

// 패턴을 고르지 못한 CHASE 상태가 이번 고정 시간만큼 navigation 경로를 진행한다.
// 허용된 이동을 한 번 수행하면 true, 경로 완료/구간 실패 때는 경로를 비우고 false다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
bool MoveAlongPath(SERVER_WORLD_ENTITY& boss, const CServerNavigation& navigation, const float fixedDeltaSeconds)
{
	// 경로를 만든 뒤 바닥이 붕괴할 수 있으므로 이번 이동 구간을 현재 navigation으로 다시 검사한다.
	// 붕괴 구역 위의 보스는 이전 높이를 유지하며 같은 높이의 복구 지점으로 이동한다.
	// 모든 중간 샘플이 통과한 뒤에만 몸체 위치를 확정한다.

	while (boss.iMovePathIndex < boss.MovePath.size())
	{
		const SERVER_NAV_POINT& point = boss.MovePath[boss.iMovePathIndex];
		const float deltaX = point.x - boss.fPositionX;
		const float deltaZ = point.z - boss.fPositionZ;
		const float distance = std::sqrt(deltaX * deltaX + deltaZ * deltaZ);

		// 판단 1. 현재 길점에 충분히 가까우면 보행면으로 마지막 짧은 이동을 확정한 뒤에만 다음 점으로 넘어간다. 실패한 셀을 통과한 것으로 처리하지 않는다.
		if (distance <= PATH_POINT_STOP_DISTANCE)
		{
			if (!Commit_Step(boss, navigation, point.x, point.z, point.y))
			{
				break;
			}

			++boss.iMovePathIndex;
			continue;
		}

		const float step = (std::min)(boss.fMoveSpeed * fixedDeltaSeconds, distance);

		if (!Commit_Step(
				boss,
				navigation,
				boss.fPositionX + deltaX / distance * step,
				boss.fPositionZ + deltaZ / distance * step,
				boss.fPositionY))
		{
			break;
		}

		boss.fYawDegrees = std::atan2(deltaX, deltaZ) * RADIANS_TO_DEGREES;
		return true;
	}

	boss.MovePath.clear();
	boss.iMovePathIndex = 0;

	return false;
}

// 아래 판정 원점/방향은 피해 도형과 엄폐 검사가 함께 사용한다.
// 엄폐는 판정 원점에서 플레이어까지의 선분과 살아 있는 엄폐 원의 교차로 검사한다.

// 현재 boss 위치 또는 stage 시작 위치 중 선언된 기준을 골라 도형 원점을 만든다.
// 전방/오른쪽 offset은 m, yaw offset은 degree이며 결과는 명중과 엄폐 검사에서 공유한다.
// 주요 호출 · ValtanPattern::ApplyPatternHit, CValtanBrain::Predict_ContactRisk(ValtanBrain.cpp)
PATTERN_HIT_TRANSFORM ResolvePatternHitTransform(const SERVER_WORLD_ENTITY& boss)
{
	const bool stageOrigin = BOSS_PATTERN_HIT_ANCHOR_KIND::STAGE_ORIGIN == boss.ePatternHitAnchorKind;
	const float basisX = stageOrigin ? boss.fPatternStageOriginX : boss.fPositionX;
	const float basisZ = stageOrigin ? boss.fPatternStageOriginZ : boss.fPositionZ;
	const float basisYaw = stageOrigin ? boss.fPatternStageOriginYawDegrees : boss.fYawDegrees;
	const float yawRadians = basisYaw * DEGREES_TO_RADIANS;
	const float forwardX = std::sin(yawRadians);
	const float forwardZ = std::cos(yawRadians);
	const float rightX = std::cos(yawRadians);
	const float rightZ = -std::sin(yawRadians);

	return {
		basisX + forwardX * boss.fPatternHitAnchorForwardOffsetM + rightX * boss.fPatternHitAnchorRightOffsetM,
		basisZ + forwardZ * boss.fPatternHitAnchorForwardOffsetM + rightZ * boss.fPatternHitAnchorRightOffsetM,
		basisYaw + boss.fPatternHitAnchorYawOffsetDegrees};
}

// ApplyPatternHit이 엄폐 관통이 아닌 공격에만 호출한다. 판정 원점과 플레이어 사이를 막는 원이 하나라도 있는지 읽는다.
// 호출 · ValtanPattern::ApplyPatternHit
bool IsShieldedByCover(
	const PATTERN_HIT_TRANSFORM& hitTransform,
	const SERVER_PLAYER& player,
	const vector<LostArk::Shared::CombatCollision::CIRCLE_XZ>& coverCircles)
{
	for (const LostArk::Shared::CombatCollision::CIRCLE_XZ& circle : coverCircles)
	{
		if (LostArk::Shared::CombatCollision::Segment_IntersectsCircle(
				hitTransform.fPositionX,
				hitTransform.fPositionZ,
				player.fPositionX,
				player.fPositionZ,
				circle))
		{
			return true;
		}
	}

	return false;
}

// 기존 stage 공통 도형과 플레이어 몸체 원의 XZ 교차를 검사한다. HP나 판정 횟수는 변경하지 않는다.
// 포탈 BOX는 마지막 판정 위치부터 현재 위치까지의 전진 구간을 길이에 포함한다.
// 호출 · ValtanPattern::ApplyPatternHit, CValtanBrain::Predict_ContactRisk(ValtanBrain.cpp)
bool ContainsPatternHit(
	const SERVER_WORLD_ENTITY& boss, const SERVER_PLAYER& player, const PATTERN_HIT_TRANSFORM& hitTransform)
{
	const LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ playerBody{
		player.fPositionX,
		player.fPositionZ,
		LostArk::Shared::WorldCollision::PLAYER_HALF_EXTENT_X};
	const float yawRadians = hitTransform.fYawDegrees * DEGREES_TO_RADIANS;
	const float forwardX = std::sin(yawRadians);
	const float forwardZ = std::cos(yawRadians);

	switch (boss.ePatternHitShape)
	{
	case BOSS_PATTERN_HIT_SHAPE::CIRCLE:
		return LostArk::Shared::CombatCollision::Circles_Overlap(
			LostArk::Shared::CombatCollision::CIRCLE_XZ{
				hitTransform.fPositionX,
				hitTransform.fPositionZ,
				boss.fPatternHitOuterRadius},
			playerBody);
	case BOSS_PATTERN_HIT_SHAPE::RING:
		return LostArk::Shared::CombatCollision::Circle_IntersectsRing(
			playerBody,
			hitTransform.fPositionX,
			hitTransform.fPositionZ,
			boss.fPatternHitInnerRadius,
			boss.fPatternHitOuterRadius);
	case BOSS_PATTERN_HIT_SHAPE::CONE:
		return LostArk::Shared::CombatCollision::Circle_IntersectsCone(
			playerBody,
			hitTransform.fPositionX,
			hitTransform.fPositionZ,
			forwardX,
			forwardZ,
			boss.fPatternHitLength,
			boss.fPatternHitAngleDegrees);
	case BOSS_PATTERN_HIT_SHAPE::BOX:
	{
		const float portalTravel = boss.bPortalMotionActive
									   ? (std::max)(0.f,
													(boss.fPositionX - boss.fPortalLastHitSampleX) * forwardX +
														(boss.fPositionZ - boss.fPortalLastHitSampleZ) * forwardZ)
									   : 0.f;

		return LostArk::Shared::CombatCollision::Circle_IntersectsForwardBox(
			playerBody,
			boss.bPortalMotionActive ? boss.fPortalLastHitSampleX : hitTransform.fPositionX,
			boss.bPortalMotionActive ? boss.fPortalLastHitSampleZ : hitTransform.fPositionZ,
			forwardX,
			forwardZ,
			boss.fPatternHitLength + portalTravel,
			boss.fPatternHitHalfWidth);
	}
	case BOSS_PATTERN_HIT_SHAPE::CROSS:
		return LostArk::Shared::CombatCollision::Circle_IntersectsCross(
			playerBody,
			hitTransform.fPositionX,
			hitTransform.fPositionZ,
			forwardX,
			forwardZ,
			boss.fPatternHitLength,
			boss.fPatternHitHalfWidth);
	case BOSS_PATTERN_HIT_SHAPE::SIX_DIRECTIONS:
		return LostArk::Shared::CombatCollision::Circle_IntersectsSixDirections(
			playerBody,
			hitTransform.fPositionX,
			hitTransform.fPositionZ,
			forwardX,
			forwardZ,
			boss.fPatternHitLength,
			boss.fPatternHitHalfWidth);
	default:
		return false;
	}
}

// stage 판정 기준 위에 개별 contact의 지역 offset과 yaw를 더한다. 입력 base는 값 복사라 원본 boss는 바뀌지 않는다.
// 주요 호출 · ValtanPattern::ApplyPatternHit, CValtanBrain::Predict_ContactRisk(ValtanBrain.cpp)
PATTERN_HIT_TRANSFORM ResolveContactTransform(
	PATTERN_HIT_TRANSFORM base, const LostArk::Shared::ATTACK_HIT_TEMPLATE& contact)
{
	const float yaw = base.fYawDegrees * DEGREES_TO_RADIANS;
	base.fPositionX += std::sin(yaw) * float(contact.fOffsetForwardM) + std::cos(yaw) * float(contact.fOffsetRightM);
	base.fPositionZ += std::cos(yaw) * float(contact.fOffsetForwardM) - std::sin(yaw) * float(contact.fOffsetRightM);
	base.fYawDegrees += float(contact.fYawOffsetDegrees);

	return base;
}

// 개별 AttackContacts 도형을 공용 ServerCombatGeometry 형식으로 옮겨 몸체와 교차 검사한다.
// contact의 저장 시간/범위 검증은 Catalog 진입에서 끝났다는 전제로 도형을 선택한다.
// 호출 · ValtanPattern::ApplyPatternHit, CValtanBrain::Predict_ContactRisk(ValtanBrain.cpp)
bool ContainsStageContact(
	const LostArk::Shared::ATTACK_HIT_TEMPLATE& contact, const SERVER_PLAYER& player, const PATTERN_HIT_TRANSFORM& pose)
{
	SERVER_COMBAT_SHAPE_XZ shape{};
	shape.eKind = contact.strShape == "CIRCLE" ? SERVER_COMBAT_SHAPE_KIND::CIRCLE
				  : contact.strShape == "RING" ? SERVER_COMBAT_SHAPE_KIND::RING
				  : contact.strShape == "BOX"  ? SERVER_COMBAT_SHAPE_KIND::FORWARD_BOX
											   : SERVER_COMBAT_SHAPE_KIND::CONE;

	if (contact.strShape == "CIRCLE" || contact.strShape == "RING")
	{
		shape.fOuterRadius = float(contact.fRadiusM);
	}

	// 판단 1. 고리와 원뿔은 비어 있는 안쪽 범위를 가질 수 있어 안쪽 반경도 공용 판정 도형에 넘긴다. 상자나 일반 원에는 이 빈 중심을 적용하지 않는다.
	if (contact.strShape == "RING" || contact.strShape == "CONE")
	{
		shape.fInnerRadius = float(contact.fInnerRadiusM);
	}

	if (contact.strShape == "BOX" || contact.strShape == "CONE")
	{
		shape.fLength = float(contact.fLengthM);
	}

	if (contact.strShape == "BOX")
	{
		shape.fHalfWidth = float(contact.fHalfWidthM);
	}

	if (contact.strShape == "CONE")
	{
		shape.fAngleDegrees = float(contact.fAngleDegrees);
	}

	const float yaw = pose.fYawDegrees * DEGREES_TO_RADIANS;

	return CServerCombatGeometry::Overlaps_Pose(
		shape,
		pose.fPositionX,
		pose.fPositionZ,
		std::sin(yaw),
		std::cos(yaw),
		{player.fPositionX, player.fPositionZ, LostArk::Shared::WorldCollision::PLAYER_HALF_EXTENT_X});
}

// Update가 예약 기회 또는 활성 구간마다 호출하는 실제 타격 경로다.
// 개별 contact가 있으면 그 도형/피해/밀기 정의를 사용하고 없으면 boss의 stage 공통 정의를 사용한다.
// 대상별 중복/도형/엄폐/카운터 검사 후 ServerCombatHitRuntime이 HP와 피해 event를 처리한다.
// 잡기 요청은 출력 vector에 모으고 GameRoom이 확정하며, 이 함수는 예약 기회 카운터를 증가시키지 않는다.
// 호출 · CValtanBrain::Update(ValtanBrain.cpp)
void ApplyPatternHit(
	SERVER_WORLD_ENTITY& boss,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const CGameplayCatalog& catalog,
	const uint32_t serverTick,
	const vector<LostArk::Shared::CombatCollision::CIRCLE_XZ>& coverCircles,
	vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents,
	vector<SERVER_PLAYER_CAPTURE_REQUEST>* outCaptureRequests,
	const LostArk::Shared::ATTACK_HIT_TEMPLATE* contact)
{
	if (nullptr == contact &&
		(BOSS_PATTERN_HIT_SHAPE::NONE == boss.ePatternHitShape || boss.strDamageProfileId.empty()))
	{
		return;
	}

	const BOSS_RUNTIME_PROFILE* bossProfile = catalog.Find_Boss(
		boss.bGhostPhasePatternLoopActive && boss.strArchetypeId == "BOSS_VALTAN" ? "BOSS_VALTAN_GHOST"
																				  : boss.strArchetypeId);
	const bool encounterWipe = ("VALTAN_TRIPLE_COUNTER" == boss.strPatternId && "FAIL_3" == boss.strPatternStageId) ||
							   ("VALTAN_STAGGER_SLOT" == boss.strPatternId && "FINAL_ATTACK" == boss.strPatternStageId);
	const auto& damageProfile = contact ? contact->strDamageProfileId : boss.strDamageProfileId;
	const bool ignoreDefense = contact && contact->strDamageKind != "PROFILE";
	const bool instantDeath =
		contact && (contact->strDamageKind == "INSTANT_DEATH" ||
					(contact->strDamageKind == "MAX_HP_PERCENT" && contact->iDamagePercent >= 100u));
	const uint32_t rawDamage = CGameplayCatalog::Resolve_Damage(
		nullptr == bossProfile ? 0u : bossProfile->iAttackPower,
		catalog.Find_DamageRatePercent(damageProfile));
	const PATTERN_HIT_TRANSFORM hitTransform = contact
												   ? ResolveContactTransform(ResolvePatternHitTransform(boss), *contact)
												   : ResolvePatternHitTransform(boss);
	const bool activeWindow = BOSS_PATTERN_HIT_ACTIVATION_KIND::ACTIVE_WINDOW == boss.ePatternHitActivationKind;

	for (auto& [playerId, player] : players)
	{
		(void)playerId;

		const bool alreadyHit =
			activeWindow ? boss.PatternActiveWindowHitTargets.end() != std::find(
																		   boss.PatternActiveWindowHitTargets.begin(),
																		   boss.PatternActiveWindowHitTargets.end(),
																		   player.iNetEntityId)
						 : (boss.bPortalMotionActive &&
							boss.PortalStageHitTargets.end() != std::find(
																	boss.PortalStageHitTargets.begin(),
																	boss.PortalStageHitTargets.end(),
																	player.iNetEntityId));

		// 판단 1. 일반 카운터가 성공하면 피해 대신 응답한 것이므로 피해 적용보다 먼저 검사한다.
		if (0u == player.iCurrentHp || (encounterWipe && player.Is_Guide()) ||
			(!encounterWipe && ((!instantDeath && !player.isCombatReady) || alreadyHit ||
								!(contact ? ContainsStageContact(*contact, player, hitTransform)
										  : ContainsPatternHit(boss, player, hitTransform)) ||
								(!boss.bPatternPiercesCover && IsShieldedByCover(hitTransform, player, coverCircles)))))
		{
			continue;
		}

		if (!encounterWipe && !ignoreDefense && player.Is_Human() &&
			CPlayerSkillSystem::Try_Counter(player, catalog, serverTick))
		{
			(void)CBossCombatRuntime::Try_TriggerCounter(boss, serverTick);
			continue;
		}

		SERVER_WORLD_TO_PLAYER_HIT incoming{};
		incoming.iRawDamage =
			!ignoreDefense ? rawDamage
			: contact->strDamageKind == "INSTANT_DEATH"
				? player.iMaximumHp
				: (std::max)(1u, static_cast<uint32_t>(uint64_t(player.iMaximumHp) * contact->iDamagePercent / 100u));
		incoming.bEncounterWipe = encounterWipe;
		incoming.bInstantDeath = instantDeath;
		incoming.bIgnoreDefense = ignoreDefense;
		incoming.bIgnoreCounter = ignoreDefense;
		incoming.fSourceX = hitTransform.fPositionX;
		incoming.fSourceZ = hitTransform.fPositionZ;
		incoming.fPushRangeM = boss.fPatternPushRangeM;
		incoming.iPushMs = boss.iPatternPushMs;
		incoming.bKnockdown = boss.bPatternKnockdown;
		incoming.iDownMs = boss.iPatternDownMs;

		// 판단 2. 개별 접촉이 제공되면 밀리는 거리와 시간·높이도 그 접촉 정의에서 읽는다. 한 패턴 안의 다른 타격과 같은 넉백을 강제로 적용하지 않는다.
		if (contact)
		{
			incoming.fPushRangeM = float(contact->fPushRangeM);
			incoming.iPushMs = contact->iPushMs;
			incoming.fPushHeightM = float(contact->fRiseHeightM);
			incoming.bPushBallistic = contact->fRiseHeightM > 0.0;
			incoming.bForcePush = contact->ForcePush.value_or(contact->fRiseHeightM > 0.0);
			incoming.bKnockdown = false;
			incoming.iDownMs = 0u;

			if (contact->strPushDirection == "AWAY_FROM_BOSS")
			{
				incoming.fSourceX = boss.fPositionX;
				incoming.fSourceZ = boss.fPositionZ;
			}
		}

		incoming.iServerTick = serverTick;
		incoming.bEstherGuardBlockable =
			LostArk::Shared::EstherStrike::Is_GuardBlockedDamageProfile(damageProfile.c_str());

		const SERVER_COMBAT_HIT_RESULT hitResult =
			CServerCombatHitRuntime::Apply_WorldToPlayer(player, incoming, catalog, outDamageEvents);

		if (boss.bPortalMotionActive && SERVER_COMBAT_HIT_RESULT::LANDED == hitResult)
		{
			boss.PortalStageHitTargets.push_back(player.iNetEntityId);
		}

		if (activeWindow && SERVER_COMBAT_HIT_RESULT::LANDED == hitResult)
		{
			boss.PatternActiveWindowHitTargets.push_back(player.iNetEntityId);
		}

		if (SERVER_COMBAT_HIT_RESULT::LANDED == hitResult &&
			BOSS_PATTERN_PLAYER_RESPONSE::CAPTURE == boss.ePatternPlayerResponse &&
			LostArk::Shared::PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND == boss.ePatternAttachmentSlot &&
			nullptr != outCaptureRequests)
		{
			outCaptureRequests->push_back({player.iNetEntityId, boss.ePatternAttachmentSlot});
		}
	}
}

NS_END
