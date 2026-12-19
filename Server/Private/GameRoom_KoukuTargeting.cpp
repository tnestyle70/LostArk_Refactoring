// 쿠크 패턴의 표적 선택·방향 추적과 표적 기반 전투 객체·투사체·폭탄 처리를 룸의 실행 상태에 연결한다.

#include "GameRoom.h"
#include "Server_Defines.h"
#include "GameRoom_Internal.h"
#include "KoukuSaydonLogicRuntime.h"
#include "ServerCombatHitRuntime.h"
#include "Gameplay/KoukuTargetTracking.h"
#include "Gameplay/WorldCollisionContract.h"

using namespace GameRoomDetail;

// 정상 종료와 패턴 중단이 함께 사용한다. 같은 보스·패턴 실행이 만든 몸체만 회수하고 최종 판정은 보존한다.
// 호출 · CGameRoom::Clear_KoukuPlayerTargets, CGameRoom::Update_KoukuPlayerTargets
static void Release_ShowtimeBombBody(
	CCombatObjectRuntime& objects,
	KOUKU_SHOWTIME_BOMB_STATE& bomb,
	const NET_ENTITY_ID ownerId,
	const uint32_t patternSequence)
{
	if (bomb.iBodyObjectId)
	{
		objects.Cancel_OwnedVisualObject(bomb.iBodyObjectId, ownerId, patternSequence);
		bomb.iBodyObjectId = 0u;
	}
}

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

float CGameRoom::Sample_PursuitSeed(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
	KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window,
	uint32_t ordinal)
{
	uint32_t value = boss.iPatternSequence * 747796405u ^ boss.iNetEntityId ^
					 (window.iRandomWaveOrdinal * 2891336453u) ^ (ordinal * 277803737u);

	for (const unsigned char ch : trigger.strTriggerId)
	{
		value = (value ^ ch) * 16777619u;
	}

	value ^= value >> 16u;
	value *= 2246822519u;
	value ^= value >> 13u;

	return float(value & 0x00ffffffu) / 16777216.f;
}

// 대상 창 갱신이 호출한다. 기존 주사위 구속의 해제 대상 또는 유효 플레이어를 골라 추적 투사체 묶음을 준비한다.
// ledger의 다음 발사 tick·wave ordinal은 실제 생성 흐름이 소비하며, Client 표시만으로 표적이나 피해를 결정하지 않는다.
// 호출 · CGameRoom::Update_KoukuPlayerTargets
void CGameRoom::Update_KoukuPursuitProjectiles(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
	KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window,
	const CGameplayCatalog& catalog,
	const uint32_t serverTick)
{
	using Clock = CKoukuSaydonLogicRuntime;

	if ((trigger.iSpawnIntervalMs == 0u && window.iRandomWaveOrdinal != 0u) ||
		!Clock::Has_ReachedTick(serverTick, window.iNextFixedTick))
	{
		return;
	}

	if (trigger.ProjectileVisualIds.empty() || trigger.ProjectileVisualIds.size() > 4u ||
		!trigger.iProjectileCountPerWave || trigger.iProjectileCountPerWave > 16u)
	{
		return;
	}

	SERVER_PLAYER* target = nullptr;
	NET_ENTITY_ID requiredTarget = boss.iPatternTargetEntityId;
	bool diceBinding = false;

	// 판단 1. 추적 발사체는 현재 보스·패턴 회차가 가진 시험 멤버의 열린 창에서만 상태를 가져온다. 닫힌 창이나 이전 실행의 표적을 참조하지 않는다.
	if (const auto* member = Find_KoukuTestMember(boss.iNetEntityId, boss.iPatternSequence))
	{
		for (const auto& binding : member->LogicLedger.Windows)
		{
			if (binding.bOpened && !binding.bClosed && binding.iFreePlayerNetEntityId != INVALID_NET_ENTITY_ID)
			{
				requiredTarget = binding.iFreePlayerNetEntityId;
				diceBinding = true;
				break;
			}
		}
	}

	for (auto& [id, player] : m_Players)
	{
		if (player.Is_Human() && player.iNetEntityId == requiredTarget && (!diceBinding || !player.bPatternBound) &&
			player.isCombatReady && player.iCurrentHp && !player.iMarioStage &&
			player.eAction != PLAYER_ACTION_STATE::DEAD && player.eAction != PLAYER_ACTION_STATE::FALLING &&
			player.eAction != PLAYER_ACTION_STATE::GRABBED)
		{
			target = &player;
			break;
		}
	}

	if (!target && !diceBinding)
	{
		target = Select_BossRandomAliveTarget(boss, trigger.strTriggerId, "pursuit.target", serverTick);
	}

	if (!target)
	{
		return;
	}

	auto transaction = m_CombatObjectRuntime.Begin_Transaction();
	string status;

	for (uint32_t ordinal = 0u; ordinal < trigger.iProjectileCountPerWave; ++ordinal)
	{
		BOSS_COMBAT_OBJECT_DEFINITION definition;
		definition.strEncounterId = boss.strEncounterId;
		definition.strOwnerPatternId = boss.strPatternId;
		definition.strOwnerStageActionId = trigger.strTriggerId;
		definition.strCombatObjectArchetypeId = "combatobject.kouku.pursuit";
		definition.strClientVisualId = trigger.ProjectileVisualIds
										   [(window.iRandomWaveOrdinal * trigger.iProjectileCountPerWave + ordinal) %
											trigger.ProjectileVisualIds.size()];
		definition.iLifeMs = trigger.iProjectileLifetimeMs ? trigger.iProjectileLifetimeMs : 600000u;
		definition.AttackTemplates = trigger.ProjectileHits;
		definition.PresentationPulses.push_back({"combatpresentation.kouku.pursuit.started", 0u});

		if (!m_CombatObjectRuntime.Stage_BossCombatObject(
				transaction,
				boss,
				nullptr,
				definition,
				nullptr,
				catalog,
				1u,
				serverTick,
				status))
		{
			m_strStatus = "Pursuit volley preserved existing objects: " + status;
			return;
		}

		auto& object = transaction.Objects.back();
		object.iLockedTargetNetEntityId = target->iNetEntityId;
		object.bPersistentLifetime = trigger.iProjectileLifetimeMs == 0u;

		// 판단 2. 생성 준비 시의 수명은 저작 단계의 한도다. 수명 전체에 걸친 접촉 판정은 지속
		// 카드가 사라질 때까지 이어가되, 명시적으로 더 짧게 정한 판정 구간은 제때 닫는다.
		if (object.bPersistentLifetime)
		{
			for (auto& hit : object.Hits)
			{
				if (hit.eTrigger == SERVER_COMBAT_OBJECT_HIT_TRIGGER::CONTACT && hit.iEndMs == definition.iLifeMs)
				{
					hit.iEndMs = 0u;
				}
			}
		}

		object.bRoomOwnedTracking = true;
		object.bHoming = trigger.bProjectileHoming;
		object.bExpireOnDistanceEnd = trigger.fProjectileMaxDistanceM > 0.f;
		object.fRemainingDistanceM = trigger.fProjectileSpeedMps * definition.iLifeMs / 1000.f;

		if (object.bExpireOnDistanceEnd)
		{
			object.fRemainingDistanceM = (std::min)(object.fRemainingDistanceM, trigger.fProjectileMaxDistanceM);
		}

		object.fSpeedMps = trigger.fProjectileSpeedMps;
		object.fContactPresentationRadiusM = trigger.fProjectileContactRadiusM;
		object.strContactPresentationId = trigger.strContactVisualId;

		if (trigger.ProjectileCardSymbols.size() == trigger.ProjectileVisualIds.size())
		{
			object.eDamageImmuneCardSymbol =
				trigger.ProjectileCardSymbols
					[(window.iRandomWaveOrdinal * trigger.iProjectileCountPerWave + ordinal) %
					 trigger.ProjectileVisualIds.size()];
		}

		/* 세이튼 모델은 +X를 바라본다. 슬롯 0은 yaw 기준에서 4분의 1바퀴 돌아간 위치이며,
		이전 등 방향 생성 위치와는 180도 반대다. Client/Private/KoukuSaydonPresentationPlayer_LogicPreview.cpp의
		도구 미리보기와 같은 기준을 쓴다. */
		constexpr float PURSUIT_BODY_FRONT_YAW_DEGREES = 90.f;
		const float angle = trigger.bProjectileHoming ? (boss.fYawDegrees + PURSUIT_BODY_FRONT_YAW_DEGREES +
														 360.f * ordinal / trigger.iProjectileCountPerWave)
													  : Sample_PursuitSeed(boss, trigger, window, ordinal) * 360.f;
		const float radians = angle * .0174532925f;
		auto& pose = object.LiveState.CurrentPose;
		pose.fDirectionX = std::sin(radians);
		pose.fDirectionZ = std::cos(radians);
		pose.fYawDegrees = angle;
		pose.fPositionX += pose.fDirectionX * trigger.fProjectileSpawnRadiusM;
		pose.fPositionZ += pose.fDirectionZ * trigger.fProjectileSpawnRadiusM;
		object.LiveState.PreviousPose = pose;
		auto& message = transaction.Spawned.back();
		message.fPositionX = pose.fPositionX;
		message.fPositionZ = pose.fPositionZ;
		message.fYawDegrees = pose.fYawDegrees;
	}

	if (!m_CombatObjectRuntime.Commit(std::move(transaction)))
	{
		m_strStatus = "Pursuit volley preserved existing objects: transaction changed";
		return;
	}

	++window.iRandomWaveOrdinal;

	if (trigger.iSpawnIntervalMs)
	{
		do
		{
			window.iNextFixedTick =
				Clock::Add_Ticks(window.iNextFixedTick, Clock::Ticks_FromMs(trigger.iSpawnIntervalMs));
		} while (Clock::Has_ReachedTick(serverTick, window.iNextFixedTick));
	}
}

// Update_KoukuPlayerTargets가 유효한 yaw와 양수인 경과·잔여 tick을 확인한 뒤 호출한다.
// degree 단위의 새 yaw만 반환한다. 표적 선택, 상태 대입, 종료·정리는 호출자 책임이다.
// 호출 · CGameRoom::Update_KoukuPlayerTargets
float CGameRoom::Compute_KoukuTrackingYaw(
	const float currentYaw,
	const float targetYaw,
	const uint64_t elapsedTicks,
	const uint64_t remainingTicks,
	const float followSpeedScale)
{
	const double turn = std::remainder(double(targetYaw) - currentYaw, 360.0);

	// 이동하며 추적할 때의 회전 속도 상한은 판정 구간의 수명과 독립적이다. 제자리 회전은 같은
	// 목표 방향에 대해 여러 고정 틱을 한꺼번에 처리해도 개별 틱으로 처리한 결과와 일치한다.
	// 이동 허용 추적은 tick당 6도 제한, 제자리 추적은 남은 각도의 응답 비율을 쓴다.
	// 묶음 tick과 개별 tick의 대응은 구간 안의 목표 방향이 같을 때 성립한다.
	const double yawStep =
		followSpeedScale > 0.f
			? (std::clamp)(turn, -6.0 * elapsedTicks, 6.0 * elapsedTicks)
			: turn * LostArk::Shared::KoukuTargetTracking::RotateOnlyFraction(elapsedTicks, remainingTicks);

	return static_cast<float>(std::remainder(double(currentYaw) + yawStep, 360.0));
}

bool CGameRoom::Is_EligibleMechanicTarget(const SERVER_PLAYER& player)
{
	return player.Is_Human() && player.isCombatReady && player.iCurrentHp != 0u && player.iMarioStage == 0u &&
		   player.eAction != PLAYER_ACTION_STATE::DEAD && player.eAction != PLAYER_ACTION_STATE::FALLING;
}

bool CGameRoom::Spawn_BombVisual(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const CGameplayCatalog& catalog,
	const uint32_t serverTick,
	const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
	const string& visualId,
	const uint32_t lifeMs,
	const uint32_t birthTick,
	LostArk::Shared::COMBAT_OBJECT_ID& objectId)
{
	const auto& bomb = *trigger.ShowtimeBomb;

	BOSS_COMBAT_OBJECT_DEFINITION definition;
	definition.strEncounterId = boss.strEncounterId;
	definition.strOwnerPatternId = pattern.strPatternId;
	definition.strOwnerStageActionId = trigger.strTriggerId;
	definition.strCombatObjectArchetypeId = "combatobject.kouku.showtime.fixed";
	definition.strClientVisualId = visualId;
	definition.iLifeMs = lifeMs;
	definition.eOriginPolicy = BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER;
	definition.PresentationPulses.push_back({"combatpresentation.kouku.showtime.started", 0u});

	SERVER_COMBAT_OBJECT_LOCKED_TARGET origin;
	origin.fPositionX = bomb.BodyPosition[0];
	origin.fPositionY = bomb.BodyPosition[1];
	origin.fPositionZ = bomb.BodyPosition[2];

	auto transaction = m_CombatObjectRuntime.Begin_Transaction();
	string failure;

	if (!m_CombatObjectRuntime
			 .Stage_BossCombatObject(transaction, boss, &origin, definition, nullptr, catalog, 1u, serverTick, failure))
	{
		m_strStatus = "Showtime bomb preserved its verdict: " + failure;
		return false;
	}

	auto& object = transaction.Objects.back();
	const auto stagedId = object.iCombatObjectId;
	// 평가가 늦어져도 원래 생성 틱을 사용한다. 몸체의 정확한 종료는
	// 방이 결정하므로 부동소수점 수명에는 한 틱의 여유를 둔다.
	object.iSpawnTick = birthTick;
	object.LiveState.CurrentPose.fYawDegrees = 0.f;
	object.LiveState.CurrentPose.fDirectionX = 0.f;
	object.LiveState.CurrentPose.fDirectionZ = 1.f;
	object.LiveState.PreviousPose = object.LiveState.CurrentPose;
	transaction.Spawned.back().iSpawnTick = birthTick;
	transaction.Spawned.back().fYawDegrees = 0.f;

	if (!m_CombatObjectRuntime.Commit(std::move(transaction)))
	{
		m_strStatus = "Showtime bomb preserved its verdict: visual transaction changed";
		return false;
	}

	objectId = stagedId;

	return true;
}

bool CGameRoom::Matches_CurrentTarget(
	KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window, const pair<const LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entry)
{
	const auto& player = entry.second;

	return player.iNetEntityId == window.iSelectedTargetNetEntityId && Is_EligibleMechanicTarget(player) &&
		   std::isfinite(player.fPositionX) && std::isfinite(player.fPositionY) && std::isfinite(player.fPositionZ);
}

auto CGameRoom::Find_CurrentTarget(
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries, KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& entry = *it;

		if (Matches_CurrentTarget(window, entry))
		{
			return it;
		}
	}

	return std::end(entries);
}

bool CGameRoom::Has_EligibleMechanicTarget(map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& entries)
{
	for (const auto& entry : entries)
	{
		if (Is_EligibleMechanicTarget(entry.second))
		{
			return true;
		}
	}

	return false;
}

SERVER_PLAYER* CGameRoom::Find_FacingTarget(const LostArk::Shared::NET_ENTITY_ID id)
{
	for (auto& [playerId, player] : m_Players)
	{
		if (player.iNetEntityId == id && Is_EligibleMechanicTarget(player) &&
			player.eAction != PLAYER_ACTION_STATE::GRABBED)
		{
			return &player;
		}
	}

	return nullptr;
}

size_t CGameRoom::Remove_ExpiredAttacks(
	vector<LostArk::Shared::ATTACK_HIT_TEMPLATE>& entries, BOSS_COMBAT_OBJECT_DEFINITION& definition)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& hit = *it;

		// 판단 1. 개체 수명과 같거나 더 늦게 예정된 타격에는 실행할 시간이 없다. 후속 타격 목록에서 빼 수명 밖 판정을 남기지 않는다.
		if (hit.iAtMs >= definition.iLifeMs)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

// 본체·분신·끝난 패턴 tail이 각자 보유한 ledger를 전달한다. 창별 시간, 표적, 표시 회전, 이동, 폭탄과 투사체를 갱신한다.
// 룸 스레드가 boss/ledger/player를 직렬 수정한다. 참조는 이 호출에서만 사용하며 각 창의 실패는 기존 정리·재시도 경계를 따른다.
// 주요 호출 · CGameRoom::Update_KoukuPatternTails(GameRoom_KoukuTest.cpp), CGameRoom::Update_KoukuSaydonBoss(GameRoom_KoukuSimulation.cpp)
void CGameRoom::Update_KoukuPlayerTargets(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	const CGameplayCatalog& catalog,
	const uint32_t serverTick)
{
	using Clock = CKoukuSaydonLogicRuntime;

	// 판단 1. 플레이어 대상 창은 해당 패턴 ID와 실행 회차에 귀속된다. 이전 회차의 장부로 새 패턴의 표적·폭탄 상태를 갱신하지 않는다.
	if (ledger.strPatternId != pattern.strPatternId || ledger.iPatternSequence != boss.iPatternSequence)
	{
		return;
	}

	// 저작된 1초 플레이어 추적만 접촉 시 패턴을 끝낸다. 다른 추적
	// 창은 접촉해도 공격·착지·다음 패턴의 시계를 계속 진행한다.
	const bool completeOnPlayerContact = pattern.strPatternId == "KOUKUSAYDON_G1_PATTERN_104";

	// 판단 2. 장부의 창을 하나씩 진행하되 같은 틱을 이미 처리했거나 닫힌 창은 건너뛴다. 한 틱에 접촉 결과가 중복 누적되지 않게 한다.
	for (auto& window : ledger.PlayerTargetWindows)
	{
		if (window.bClosed || window.iLastUpdateTick == serverTick ||
			window.iTriggerIndex >= pattern.MechanicTriggers.size())
		{
			continue;
		}

		if (window.iLastUpdateTick != 0u && !Clock::Has_ReachedTick(serverTick, window.iLastUpdateTick))
		{
			continue;
		}

		const auto& trigger = pattern.MechanicTriggers[window.iTriggerIndex];

		// 폭탄 몸체는 추적 시작 전부터 같은 패턴 실행에 속한다.
		auto& bombState = window.ShowtimeBomb;

		if (trigger.ShowtimeBomb && !bombState.iBodyObjectId &&
			Clock::Has_ReachedTick(serverTick, bombState.iBodyStartTick) &&
			!Clock::Has_ReachedTick(serverTick, window.iEndTick))
		{
			const auto remaining = Elapsed_ServerTicksSkippingReservedZero(serverTick, window.iEndTick);
			const auto life = static_cast<uint32_t>((remaining * 1000u + 29u) / 30u + 34u);
			(void)Spawn_BombVisual(
				boss,
				pattern,
				catalog,
				serverTick,
				trigger,
				trigger.ShowtimeBomb->strBodyVisualId,
				life,
				bombState.iBodyStartTick,
				bombState.iBodyObjectId);
		}

		if (!Clock::Has_ReachedTick(serverTick, window.iStartTick))
		{
			continue;
		}

		const uint32_t previousUpdateTick = window.iLastUpdateTick;

		window.iLastUpdateTick = serverTick;

		//랜덤 타겟 추적 duration이 지금 진행하고 있는 serverTick 내에 있는지 여부를 판단하는 거 맞나?
		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_RANDOM_TARGET_PRESENTATION)
		{
			// 선택한 대상의 ID를 보존한다. 퇴장하거나 죽으면 마지막
			// 유효 위치를 유지하고 다른 플레이어를 다시 뽑지 않는다.

			const auto selected = Find_CurrentTarget(m_Players, window);

			if (selected != m_Players.end())
			{
				window.LastSelectedTargetPosition = array<float, 3u>{
					selected->second.fPositionX,
					selected->second.fPositionY,
					selected->second.fPositionZ};
			}

			if (!Clock::Has_ReachedTick(serverTick, window.iEndTick))
			{
				continue;
			}

			if (window.LastSelectedTargetPosition)
			{
				const auto& point = *window.LastSelectedTargetPosition;
				boss.iTargetEntityId = boss.iPatternTargetEntityId = window.iSelectedTargetNetEntityId;
				boss.bHasPatternTargetLastPosition = true;
				boss.fPatternTargetLastPositionX = point[0];
				boss.fPatternTargetLastPositionY = point[1];
				boss.fPatternTargetLastPositionZ = point[2];

				if (!boss.Has_KoukuPresentationAim())
				{
					boss.KoukuPresentationAimRestoreYawDegrees = boss.fYawDegrees;
					boss.iKoukuPresentationAimSequence = boss.iPatternSequence;
				}

				//타겟 플레이어의 위치와 보스의 X Z 위치를 뺀 값을 atan2(dx, dz)로 회전값을 구하고, 보스의 몸체를 돌린다.
				const float dx = point[0] - boss.fPositionX, dz = point[2] - boss.fPositionZ;

				if (dx * dx + dz * dz > .000001f)
				{
					boss.fYawDegrees = std::atan2(dx, dz) * RADIANS_TO_DEGREES;

					if (boss.strArchetypeId == "BOSS_KOUKUSAYDON_G2_BIG_SAYDON" ||
						boss.strArchetypeId == "BOSS_KOUKUSAYDON_G2_KOUKU")
					{
						boss.fYawDegrees -= 90.f;
					}
				}
			}

			window.bClosed = true;
			continue;
		}

		if (Clock::Has_ReachedTick(serverTick, window.iEndTick))
		{
			if (trigger.ShowtimeBomb)
			{
				const auto& bomb = *trigger.ShowtimeBomb;
				using Verdict = KOUKU_SHOWTIME_BOMB_STATE::VERDICT;

				// 추적은 종료 틱 직전까지다. 폭발이 다음 틱에 생성되더라도 판정은 마지막 팬 방향을 따른다.
				if (bombState.eVerdict == Verdict::PENDING)
				{
					const bool inside =
						Clock::Is_PointInsideRegion(bomb.FanRegion, boss, bomb.BodyPosition[0], bomb.BodyPosition[2]);

					bombState.eVerdict = inside ? Verdict::INSIDE_FAN : Verdict::OUTSIDE_FAN;
				}

				if (bombState.eVerdict == Verdict::OUTSIDE_FAN)
				{
					COMBAT_OBJECT_ID explosion = 0u;

					// 판단 2-1. 폭탄 표시 개체의 생성에 실패하면 표시가 있는 것으로 이후 판정을 진행하지 않는다. 생성 결과를 확인한 뒤 다음 단계로 넘긴다.
					if (!Spawn_BombVisual(
							boss,
							pattern,
							catalog,
							serverTick,
							trigger,
							bomb.strExplosionVisualId,
							bomb.iExplosionLifetimeMs,
							serverTick,
							explosion))
					{
						continue;
					}

					for (auto& [playerId, player] : m_Players)
					{
						if (!player.iCurrentHp || player.eAction == PLAYER_ACTION_STATE::DEAD ||
							(m_KoukuRaid.Is_Running() && std::find(
															 m_KoukuRaid.Get_Run().PlayerIds.begin(),
															 m_KoukuRaid.Get_Run().PlayerIds.end(),
															 playerId) == m_KoukuRaid.Get_Run().PlayerIds.end()))
						{
							continue;
						}

						SERVER_WORLD_TO_PLAYER_HIT wipe{};
						wipe.bEncounterWipe = true;
						wipe.bIgnoreDefense = true;
						wipe.bIgnoreCounter = true;
						wipe.iRawDamage = player.iCurrentHp;
						wipe.iServerTick = serverTick;
						wipe.fSourceX = bomb.BodyPosition[0];
						wipe.fSourceZ = bomb.BodyPosition[2];
						(void)CServerCombatHitRuntime::Apply_WorldToPlayer(player, wipe, catalog, m_TickDamageEvents);
					}
				}

				Release_ShowtimeBombBody(m_CombatObjectRuntime, bombState, boss.iNetEntityId, ledger.iPatternSequence);
				m_strStatus = bombState.eVerdict == Verdict::INSIDE_FAN
								  ? "Showtime bomb defused inside the final fan"
								  : "Showtime bomb missed the final fan; raid wiped";
			}

			for (const auto& [playerId, objectId] : window.TrackingObjects)
			{
				m_CombatObjectRuntime.Cancel_OwnedVisualObject(objectId, boss.iNetEntityId, ledger.iPatternSequence);
			}

			window.TrackingObjects.clear();
			window.bClosed = true;
			continue;
		}

		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::PURSUIT_PROJECTILES)
		{
			Update_KoukuPursuitProjectiles(boss, trigger, window, catalog, serverTick);
			continue;
		}

		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SHOWTIME_PLAYER_TARGETS &&
			trigger.strFixedVisualId.empty() && trigger.strTrackingVisualId.empty() && !trigger.RandomVolleys.empty())
		{
			const bool hasAlivePlayers = Has_EligibleMechanicTarget(m_Players);

			Update_KoukuRandomVolley(boss, trigger, window, catalog, serverTick, hasAlivePlayers);
			continue;
		}

		const bool rotateOnly = trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TRACK_TARGET;

		// RPCT_05와 RPCT_06 모델의 정면은 모든 추적 방식에서 +X다.
		// 쇼타임의 고정 몸체와 이동하는 추적체가 같은 축으로 목표를 향해야 한다.
		const bool saydon = boss.strArchetypeId == "BOSS_KOUKUSAYDON_G1_SAYDON" ||
							boss.strArchetypeId == "BOSS_KOUKUSAYDON_G3_SAYDON" ||
							boss.strArchetypeId == "BOSS_KOUKUSAYDON_BINGO_SAYDON" ||
							boss.strArchetypeId == "BOSS_KOUKUSAYDON_G2_BIG_SAYDON";
		const float forwardYawOffset = saydon ? 90.f : 0.f;

		if (!rotateOnly && (trigger.eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SHOWTIME_PLAYER_TARGETS ||
							trigger.iSpawnIntervalMs == 0u || trigger.strFixedVisualId == trigger.strTrackingVisualId ||
							trigger.strFixedVisualId.empty() != (trigger.iFixedLifetimeMs == 0u) ||
							!std::isfinite(trigger.fFollowSpeedScale) || trigger.fFollowSpeedScale < .01f ||
							trigger.fFollowSpeedScale > 10.f))
		{
			m_strStatus = "Showtime target window lost its validated definition";
			continue;
		}

		// 고정 낙하는 각 플레이어의 위치를 저장하되 저작된 보스 자세를 돌리지
		// 않는다. 표적을 계속 추적하는 표현과 제자리 회전에는 기존 방향 규칙을 쓴다.
		const bool tracksFacing =
			rotateOnly || trigger.strFixedVisualId.empty() || !trigger.strTrackingVisualId.empty();

		auto* facingTarget = tracksFacing ? Find_FacingTarget(boss.iPatternTargetEntityId) : nullptr;
		const bool instantFacing = rotateOnly && trigger.iDurationMs <= 34u && trigger.fFollowSpeedScale == 0.f;

		// 판단 2-2. 즉시 조준을 요청한 경우 현재 참가자의 실제 위치에서 가까운 표적을 다시 구한다. 예전 틱의 추적 표적과 이번 회차 조준을 구분한다.
		if (instantFacing)
		{
			facingTarget = nullptr;
			float nearestSquared = (numeric_limits<float>::max)();

			for (auto& [id, player] : m_Players)
			{
				if (!Is_EligibleMechanicTarget(player) || player.eAction == PLAYER_ACTION_STATE::GRABBED ||
					(m_KoukuRaid.Is_Running() &&
					 std::find(m_KoukuRaid.Get_Run().PlayerIds.begin(), m_KoukuRaid.Get_Run().PlayerIds.end(), id) ==
						 m_KoukuRaid.Get_Run().PlayerIds.end()))
				{
					continue;
				}

				const float dx = player.fPositionX - boss.fPositionX, dz = player.fPositionZ - boss.fPositionZ;

				const float distanceSquared = dx * dx + dz * dz;

				if (std::isfinite(distanceSquared) &&
					(distanceSquared < nearestSquared || (distanceSquared == nearestSquared && facingTarget &&
														  player.iNetEntityId < facingTarget->iNetEntityId)))
				{
					nearestSquared = distanceSquared;
					facingTarget = &player;
				}
			}
		}

		//패턴이 기억한 표적 ID로 조회
		if (!instantFacing && tracksFacing && !facingTarget)
		{
			facingTarget = Find_FacingTarget(boss.iTargetEntityId);
		}

		//못 찾았을 경우 랜덤 선택 함수 호출
		if (!instantFacing && tracksFacing && !facingTarget)
		{
			facingTarget = Select_BossRandomAliveTarget(boss, trigger.strTriggerId, "boss.target.pattern", serverTick);
		}

		//표적을 찾았을 경우 ID와 마지막 유효 위치를 기억한다.
		if (facingTarget)
		{
			boss.iTargetEntityId = boss.iPatternTargetEntityId = facingTarget->iNetEntityId;
			boss.bHasPatternTargetLastPosition = true;

			boss.fPatternTargetLastPositionX = facingTarget->fPositionX;
			boss.fPatternTargetLastPositionY = facingTarget->fPositionY;
			boss.fPatternTargetLastPositionZ = facingTarget->fPositionZ;

			const float dx = facingTarget->fPositionX - boss.fPositionX,
						dz = facingTarget->fPositionZ - boss.fPositionZ;

			// 방향이 정의되지 않는 입력은 회전만 보류한다. 아래의 구간 종료·이동 처리는 계속한다.
			if (std::isfinite(dx) && std::isfinite(dz) && dx * dx + dz * dz > .000001f)
			{
				float targetYaw = std::atan2(dx, dz) * RADIANS_TO_DEGREES;
				targetYaw -= forwardYawOffset;

				// 두 방식은 같은 경과 고정 틱 수를 사용한다. 제자리 추적은
				// 남은 각도에 비례하는 기존 10배 응답을 쓰고, 이동
				// 추적은 초당 180도 상한으로 회전한다.
				const auto totalTicks = Elapsed_ServerTicksSkippingReservedZero(window.iStartTick, window.iEndTick);
				const auto previousTicks =
					previousUpdateTick == 0u
						? 0u
						: Elapsed_ServerTicksSkippingReservedZero(window.iStartTick, previousUpdateTick) + 1u;
				const auto currentTicks = Elapsed_ServerTicksSkippingReservedZero(window.iStartTick, serverTick) + 1u;

				if (!rotateOnly || instantFacing)
				{
					boss.fYawDegrees = targetYaw;
				}
				// 즉시 조준은 위에서 직접 대입한다. 보간에만 기존 yaw와 양수 tick 차이가 필요하다.
				else if (std::isfinite(boss.fYawDegrees) && totalTicks > previousTicks && currentTicks > previousTicks)
				{
					boss.fYawDegrees = Compute_KoukuTrackingYaw(
						boss.fYawDegrees,
						targetYaw,
						currentTicks - previousTicks,
						totalTicks - previousTicks,
						trigger.fFollowSpeedScale);
				}
			}
		}
		else if (tracksFacing)
		{
			boss.iTargetEntityId = boss.iPatternTargetEntityId = INVALID_NET_ENTITY_ID;
			boss.bHasPatternTargetLastPosition = false;
		}

		// 순간 발동 트리거는 대상 목록이 비었을 때도 이번 표본 한 번으로 처리한다.
		if (instantFacing)
		{
			window.bClosed = true;
		}

		if (rotateOnly)
		{
			if (facingTarget && trigger.fFollowSpeedScale > 0.f &&
				std::hypot(facingTarget->fPositionX - boss.fPositionX, facingTarget->fPositionZ - boss.fPositionZ) <=
					boss.fCollisionRadius + WorldCollision::PLAYER_HALF_EXTENT_X + .5f)
			{
				if (completeOnPlayerContact)
				{
					window.bClosed = true;
					ledger.bTrackingTargetReached = true;
				}

				// 표적과 접촉한 동안에는 공격 이동을 멈춘다. 저작된 창이
				// 닫히기 전에 플레이어가 멀어지면 다시 따라간다.
				continue;
			}

			/* 추종 배율이 양수이면 이번 틱에 계산한 yaw 방향으로 표적 플레이어의
			   이동 속도에 배율을 적용해 몸체를 움직인다. 보스에 부착된 이펙트도
			   함께 이동·회전한다. 배율 0이면 기존처럼 제자리 회전만 한다. */
			SERVER_NAV_POINT startGround{};
			const float followStep = facingTarget && trigger.fFollowSpeedScale > 0.f
										 ? Resolve_PlayerMoveSpeed(*facingTarget) * trigger.fFollowSpeedScale / 30.f
										 : 0.f;

			if (followStep <= 0.f || !std::isfinite(followStep) || !std::isfinite(boss.fYawDegrees))
			{
				continue;
			}

			if (!m_ServerNavigation.Sample_Position(boss.fPositionX, boss.fPositionZ, startGround))
			{
				m_strStatus = "Boss tracking follow lost its current ground";
				continue;
			}

			// 지면의 기준 높이는 지형이 정하고 그 위에 더할 높이는 원본 클립이 정한다.
			const float followHeight = boss.fPositionY - startGround.y;

			if (!std::isfinite(followHeight))
			{
				continue;
			}

			const float followRadians = (boss.fYawDegrees + forwardYawOffset) * .0174532925f;
			SERVER_NAV_POINT destination{
				boss.fPositionX + std::sin(followRadians) * followStep,
				boss.fPositionY,
				boss.fPositionZ + std::cos(followRadians) * followStep};

			if (!m_ServerNavigation.Resolve_TraversalStep(
					boss.fPositionX,
					boss.fPositionZ,
					destination.x,
					destination.z,
					destination))
			{
				m_strStatus = "Boss tracking follow stopped at the navigation boundary";
				continue;
			}

			destination.y += followHeight;
			bool followBlocked = false;
			SERVER_NAV_POINT followGround{};

			if (!m_ServerCollisionSystem.Resolve_CircleMove(
					boss.fPositionX,
					boss.fPositionY,
					boss.fPositionZ,
					destination.x,
					destination.y,
					destination.z,
					boss.fCollisionRadius,
					boss.fCollisionRadius,
					boss.fCollisionRadius,
					destination.x,
					destination.y,
					destination.z,
					followBlocked,
					boss.iNetEntityId,
					false) ||
				!m_ServerNavigation.Resolve_TraversalStep(
					boss.fPositionX,
					boss.fPositionZ,
					destination.x,
					destination.z,
					followGround))
			{
				m_strStatus = "Boss tracking follow preserved its pose at the collision boundary";
				continue;
			}

			const float followY = followGround.y + followHeight;

			if (!std::isfinite(destination.x) || !std::isfinite(followY) || !std::isfinite(destination.z))
			{
				continue;
			}

			/* 스테이지 시계는 저장한 원점에서 베이크한 루트 모션을 진행한다.
			   원점과 기준 지면을 같은 변위로 옮겨 originY -
			   rootGroundY를 유지하면 다음 표본도 이 위치에서 이어진다. */
			if (boss.bPatternStageRootOriginCaptured)
			{
				boss.fPatternStageOriginX += destination.x - boss.fPositionX;
				boss.fPatternStageOriginY += followY - boss.fPositionY;
				boss.fPatternStageOriginZ += destination.z - boss.fPositionZ;
				boss.fPatternStageRootGroundY += followGround.y - startGround.y;
			}

			boss.fPositionX = destination.x;
			boss.fPositionY = followY;
			boss.fPositionZ = destination.z;

			if (Contains_BossEntity(m_WorldEntities, boss))
			{
				(void)m_ServerCollisionSystem.Update_BlockingBody(
					boss.iNetEntityId,
					boss.fPositionX,
					boss.fPositionY + boss.fCollisionRadius,
					boss.fPositionZ);
			}

			if (followBlocked)
			{
				m_strStatus = "Boss tracking follow stopped at the collision boundary";
			}

			continue;
		}

		for (auto it = window.TrackingObjects.begin(); it != window.TrackingObjects.end();)
		{
			const auto player = m_Players.find(it->first);
			const auto& live = m_CombatObjectRuntime.Get_LiveObjects();
			auto object = live.begin();

			for (; object != live.end(); ++object)
			{
				const auto& row = *object;

				if (row.iCombatObjectId == it->second)
				{
					break;
				}
			}

			if (player == m_Players.end() || !Is_EligibleMechanicTarget(player->second) || object == live.end() ||
				object->iLockedTargetNetEntityId != player->second.iNetEntityId)
			{
				m_CombatObjectRuntime.Cancel_OwnedVisualObject(it->second, boss.iNetEntityId, ledger.iPatternSequence);
				it = window.TrackingObjects.erase(it);
				continue;
			}

			const auto& pose = object->LiveState.CurrentPose;
			const float dx = player->second.fPositionX - pose.fPositionX,
						dz = player->second.fPositionZ - pose.fPositionZ;
			const float distance = std::hypot(dx, dz);
			const float step = Resolve_PlayerMoveSpeed(player->second) * trigger.fFollowSpeedScale / 30.f;

			if (!std::isfinite(distance) || !std::isfinite(step) || step < 0.f)
			{
				m_strStatus = "Showtime tracking preserved its pose: non-finite target or speed";
				++it;
				continue;
			}

			const float ratio = distance > 0.f ? (std::min)(1.f, step / distance) : 0.f;
			const float x = pose.fPositionX + dx * ratio, z = pose.fPositionZ + dz * ratio;
			SERVER_NAV_POINT ground{};

			if (m_ServerNavigation.Sample_Position(x, z, ground) && std::isfinite(ground.y))
			{
				m_CombatObjectRuntime
					.Set_OwnedVisualPosition(it->second, boss.iNetEntityId, ledger.iPatternSequence, x, ground.y, z);
			}
			else
			{
				m_strStatus = "Showtime tracking preserved its pose: ground is unavailable";
			}

			++it;
		}

		const bool fixedDue =
			!trigger.strFixedVisualId.empty() && Clock::Has_ReachedTick(serverTick, window.iNextFixedTick);
		size_t playerCount = 0u;

		for (const auto& [playerId, player] : m_Players)
		{
			if (Is_EligibleMechanicTarget(player))
			{
				++playerCount;
			}
		}

		if (playerCount > 4u)
		{
			m_strStatus = "Showtime target window exceeds four living players";
			continue;
		}

		Update_KoukuRandomVolley(boss, trigger, window, catalog, serverTick, playerCount != 0u);

		auto transaction = m_CombatObjectRuntime.Begin_Transaction();
		vector<pair<PLAYER_ID, COMBAT_OBJECT_ID>> createdTrackers;
		bool admitted = true;
		string failure;

		for (const auto& [playerId, player] : m_Players)
		{
			if (!Is_EligibleMechanicTarget(player))
			{
				continue;
			}

			const bool newTracker = !trigger.strTrackingVisualId.empty() && !window.TrackingObjects.contains(playerId);

			if (!fixedDue && !newTracker)
			{
				continue;
			}

			for (const bool tracking : {false, true})
			{
				if ((tracking && !newTracker) || (!tracking && !fixedDue))
				{
					continue;
				}

				// 살아 있는 플레이어마다 추적체를 저작된 아레나 중심에 생성한다.
				// 추적 대상은 생성 위치와 별개로 해당 플레이어의 엔티티에 고정한다.
				const float originX = tracking ? boss.fSpawnPositionX : player.fPositionX;
				const float originZ = tracking ? boss.fSpawnPositionZ : player.fPositionZ;
				SERVER_NAV_POINT ground{};

				if (!m_ServerNavigation.Sample_Position(originX, originZ, ground) || !std::isfinite(ground.y))
				{
					admitted = false;
					failure = "the selected player or arena-centre ground is unavailable";
					break;
				}

				SERVER_COMBAT_OBJECT_LOCKED_TARGET target;
				target.iNetEntityId = player.iNetEntityId;
				target.fPositionX = originX;
				target.fPositionY = ground.y;
				target.fPositionZ = originZ;
				BOSS_COMBAT_OBJECT_DEFINITION definition;
				definition.strEncounterId = boss.strEncounterId;
				definition.strOwnerPatternId = pattern.strPatternId;
				definition.strOwnerStageActionId = trigger.strTriggerId;
				definition.strCombatObjectArchetypeId =
					tracking ? "combatobject.kouku.showtime.tracking" : "combatobject.kouku.showtime.fixed";
				definition.strClientVisualId = tracking ? trigger.strTrackingVisualId : trigger.strFixedVisualId;
				definition.eOriginPolicy = BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER;

				// 추적 오브젝트는 추적 구간이 끝나는 서버 틱에 정리한다. 수명 타이머가 먼저 끝나지 않도록 남은 구간을 밀리초로 올림한 값에 한 틱의 여유를 더한다.
				const auto remainingTicks = static_cast<uint32_t>(window.iEndTick - serverTick);
				definition.iLifeMs =
					tracking ? static_cast<uint32_t>((static_cast<uint64_t>(remainingTicks) * 1000u + 29u) / 30u + 34u)
							 : trigger.iFixedLifetimeMs;
				definition.AttackTemplates = tracking ? trigger.TrackingHits : trigger.FixedHits;

				// 판단 2-3. 추적형 발사는 지난 공격 템플릿을 먼저 제거한 뒤 살아 있는 타격의 상태를 조정한다. 이미 끝난 공격이 새 추적 위치에서 다시 명중하지 않게 한다.
				if (tracking)
				{
					Remove_ExpiredAttacks(definition.AttackTemplates, definition);

					for (auto& hit : definition.AttackTemplates)
					{
						if (hit.strTrigger == "CONTACT")
						{
							hit.iEndMs = (std::min)(hit.iEndMs, definition.iLifeMs);
						}
					}
				}

				definition.PresentationPulses.push_back({"combatpresentation.kouku.showtime.started", 0u});

				if (!m_CombatObjectRuntime.Stage_BossCombatObject(
						transaction,
						boss,
						&target,
						definition,
						nullptr,
						catalog,
						1u,
						serverTick,
						failure))
				{
					admitted = false;
					break;
				}

				// 그룹 TRS는 맵 축 기준이다. 현재 보스가 향한 방향을 다시 곱하지 않는다.
				auto& object = transaction.Objects.back();
				object.bRoomOwnedTracking = true;
				object.LiveState.CurrentPose.fYawDegrees = 0.f;
				object.LiveState.CurrentPose.fDirectionX = 0.f;
				object.LiveState.CurrentPose.fDirectionZ = 1.f;
				object.LiveState.PreviousPose = object.LiveState.CurrentPose;
				transaction.Spawned.back().fYawDegrees = 0.f;

				if (tracking)
				{
					createdTrackers.emplace_back(playerId, object.iCombatObjectId);
				}
			}

			if (!admitted)
			{
				break;
			}
		}

		if (!admitted)
		{
			m_strStatus = "Showtime targets preserved existing objects: " + failure;
			continue;
		}

		// 판단 2-4. 새 전투 객체가 있는 경우만 준비한 묶음을 확정한다. 확정 실패 시 기존에 살아 있는 전투 객체를 성공한 새 표적으로 보고하지 않는다.
		if (!transaction.Objects.empty())
		{
			if (!m_CombatObjectRuntime.Commit(std::move(transaction)))
			{
				m_strStatus = "Showtime targets preserved existing objects: transaction changed";
				continue;
			}

			for (const auto& [playerId, objectId] : createdTrackers)
			{
				window.TrackingObjects.emplace(playerId, objectId);
			}
		}

		if (fixedDue)
		{
			// 검사를 통과한 시간 간격만 소비한다. 밀린 틱의 행동을 한 번에 몰아서 재생하지 않는다.
			do
			{
				window.iNextFixedTick =
					Clock::Add_Ticks(window.iNextFixedTick, Clock::Ticks_FromMs(trigger.iSpawnIntervalMs));
			} while (Clock::Has_ReachedTick(serverTick, window.iNextFixedTick));
		}
	}
}

// 패턴 종료·tail 정리가 호출한다. 이 ledger의 owner/sequence로 만든 추적 오브젝트만 취소하고 창 상태를 닫는다.
// boss와 ledger는 호출 중 차용하며 combat object의 실제 수명은 룸의 m_CombatObjectRuntime이 소유한다.
// 주요 호출 · CGameRoom::Clear_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp), CGameRoom::Prepare_KoukuTestTick(GameRoom_KoukuTest.cpp)
void CGameRoom::Clear_KoukuPlayerTargets(SERVER_WORLD_ENTITY& boss, KOUKUSAYDON_LOGIC_LEDGER& ledger)
{
	for (auto& window : ledger.PlayerTargetWindows)
	{
		for (const auto& [playerId, objectId] : window.TrackingObjects)
		{
			m_CombatObjectRuntime.Cancel_OwnedVisualObject(objectId, boss.iNetEntityId, ledger.iPatternSequence);
		}

		window.TrackingObjects.clear();

		Release_ShowtimeBombBody(
			m_CombatObjectRuntime,
			window.ShowtimeBomb,
			boss.iNetEntityId,
			ledger.iPatternSequence);
		window.bClosed = true;
	}
}

void CGameRoom::Advance_TargetDeadline(
	const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
	KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window,
	const uint32_t serverTick)
{
	do
	{
		window.iNextRandomTick = CKoukuSaydonLogicRuntime::Add_Ticks(
			window.iNextRandomTick,
			CKoukuSaydonLogicRuntime::Ticks_FromMs(trigger.iRandomSpawnIntervalMs));
	} while (CKoukuSaydonLogicRuntime::Has_ReachedTick(serverTick, window.iNextRandomTick));
}

// 플레이어 대상 창 갱신이 호출한다. 서버 tick에 도달한 무작위 일제 사격의 원점·크기를 준비하고 transaction으로 생성한다.
// 빈 방은 시간표만 진행한다. 후보 생성 실패와 commit 실패의 기존 기한/오브젝트 처리 순서를 유지한다.
// 호출 · CGameRoom::Update_KoukuPlayerTargets
void CGameRoom::Update_KoukuRandomVolley(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
	KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE& window,
	const CGameplayCatalog& catalog,
	const uint32_t serverTick,
	const bool hasAlivePlayers)
{
	using Clock = CKoukuSaydonLogicRuntime;

	if (trigger.RandomVolleys.empty() || !Clock::Has_ReachedTick(serverTick, window.iNextRandomTick))
	{
		return;
	}

	if (trigger.iRandomSpawnIntervalMs == 0u || trigger.iRandomSpawnIntervalMs > 600000u)
	{
		return;
	}

	// 판단 1. 대상이 없어도 시계는 전진한다. 다음 저작 일제 공격을 예약하되, 빈 시간에
	// 밀린 공격을 쌓아 두었다가 표적이 생기는 순간 한꺼번에 발사하지 않는다.
	if (!hasAlivePlayers)
	{
		Advance_TargetDeadline(trigger, window, serverTick);
		return;
	}

	const auto& selected = trigger.RandomVolleys[window.iRandomWaveOrdinal % trigger.RandomVolleys.size()];
	BOSS_COMBAT_OBJECT_DEFINITION definition;
	definition.strEncounterId = boss.strEncounterId;
	definition.strOwnerPatternId = boss.strPatternId;
	definition.strOwnerStageActionId = trigger.strTriggerId;
	definition.strCombatObjectArchetypeId = "combatobject.kouku.showtime.fixed";
	definition.strClientVisualId = selected.strClientVisualId;
	definition.eOriginPolicy = BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER;
	definition.iLifeMs = selected.iLifetimeMs;
	definition.AttackTemplates = selected.Hits;
	uint32_t scaleSeed =
		boss.iPatternSequence * 747796405u ^ boss.iNetEntityId ^ (window.iRandomWaveOrdinal * 2891336453u);

	for (const unsigned char ch : trigger.strTriggerId)
	{
		scaleSeed = (scaleSeed ^ ch) * 16777619u;
	}

	scaleSeed ^= scaleSeed >> 16u;
	scaleSeed *= 2246822519u;
	scaleSeed ^= scaleSeed >> 13u;

	const float uniformScale = trigger.fRandomScaleMin + (trigger.fRandomScaleMax - trigger.fRandomScaleMin) *
															 float(scaleSeed & 0x00ffffffu) / 16777215.f;

	for (auto& hit : definition.AttackTemplates)
	{
		hit.fRadiusM *= uniformScale;
		hit.fInnerRadiusM *= uniformScale;
		hit.fLengthM *= uniformScale;
		hit.fHalfWidthM *= uniformScale;
		hit.fOffsetForwardM *= uniformScale;
		hit.fOffsetRightM *= uniformScale;
	}

	definition.PresentationPulses.push_back({"combatpresentation.kouku.showtime.started", 0u});
	BOSS_PATTERN_STAGE_ACTION randomAction;
	randomAction.strTargetId = trigger.strTriggerId + ".random";
	randomAction.Volley.iArenaRandomCount = 1u;
	randomAction.Volley.eArenaAnchorPolicy = BOSS_COMBAT_OBJECT_ARENA_ANCHOR_POLICY::BOSS_SPAWN_POSITION;
	randomAction.Volley.fArenaRandomRadiusM = trigger.fRandomArenaRadiusM;
	randomAction.Volley.fArenaHeightToleranceM = trigger.fRandomArenaHeightToleranceM;
	vector<SERVER_COMBAT_OBJECT_LOCKED_TARGET> origins;

	// 기존 샘플러로 아레나 바닥에서 실제로 걸을 수 있는 중심점을 확정한다. 중심 하나를 고르므로
	// 같은 파동 안의 간격을 검사할 필요가 없고, 이 단계에서 플레이어와 겹쳐도 적중으로 판정하지 않는다.
	SERVER_NAV_POINT currentAnchor{};
	const SERVER_NAV_POINT* anchorOverride = nullptr;

	if (trigger.strRandomAnchorKind == "BOSS")
	{
		if (!m_ServerNavigation.Sample_Position(boss.fPositionX, boss.fPositionZ, currentAnchor))
		{
			return;
		}

		anchorOverride = &currentAnchor;
	}

	if (!Resolve_ArenaRandomVolleyOrigins(
			boss,
			randomAction,
			definition,
			window.iRandomWaveOrdinal,
			origins,
			1.f,
			anchorOverride))
	{
		return;
	}

	auto transaction = m_CombatObjectRuntime.Begin_Transaction();
	string status;

	if (origins.size() != 1u || !m_CombatObjectRuntime.Stage_BossCombatObject(
									transaction,
									boss,
									&origins.front(),
									definition,
									nullptr,
									catalog,
									1u,
									serverTick,
									status))
	{
		m_strStatus = "Showtime random volley preserved its interval: " + status;
		return;
	}

	auto& pose = transaction.Objects.back().LiveState.CurrentPose;
	pose.fYawDegrees = 0.f;
	pose.fDirectionX = 0.f;
	pose.fDirectionZ = 1.f;
	transaction.Objects.back().LiveState.PreviousPose = pose;
	transaction.Spawned.back().fYawDegrees = 0.f;
	transaction.Objects.back().fUniformScale = uniformScale;
	transaction.Spawned.back().fUniformScale = uniformScale;

	if (!m_CombatObjectRuntime.Commit(std::move(transaction)))
	{
		m_strStatus = "Showtime random volley preserved its interval: transaction changed";
		return;
	}

	++window.iRandomWaveOrdinal;
	Advance_TargetDeadline(trigger, window, serverTick);
}

NS_END
