// 룸에서 쿠크 기믹 요청을 확정해 이동·소환을 처리하고, 소환 배우의 판정과 분신 수명을 갱신한다.

#include "GameRoom.h"
#include "Server_Defines.h"
#include "GameRoom_Internal.h"
#include "KoukuSaydonBrain.h"
#include "KoukuSaydonLogicRuntime.h"
#include "ServerCombatHitRuntime.h"
#include "Network/PacketMessages.h"

using namespace GameRoomDetail;

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

bool CGameRoom::Reject_AlbionAirborne(const char* reason)
{
	m_strStatus = string("Albion airborne preserved its pose: ") + reason;
	return false;
}

bool CGameRoom::Is_EligibleAlbionPlayer(const SERVER_PLAYER& player)
{
	return player.Is_Human() && player.isCombatReady && player.iCurrentHp && player.iMarioStage == 0u &&
		   player.eAction != PLAYER_ACTION_STATE::DEAD && player.eAction != PLAYER_ACTION_STATE::FALLING &&
		   player.eAction != PLAYER_ACTION_STATE::GRABBED;
}

SERVER_PLAYER* CGameRoom::Find_SelectedAlbionPlayer(SERVER_ALBION_AIRBORNE_STATE& state)
{
	for (auto& [id, player] : m_Players)
	{
		if (player.iNetEntityId == state.iSelectedPlayer && Is_EligibleAlbionPlayer(player))
		{
			return &player;
		}
	}

	return nullptr;
}

bool CGameRoom::Contains_BossEntity(vector<SERVER_WORLD_ENTITY>& entries, SERVER_WORLD_ENTITY& boss)
{
	for (const auto& body : entries)
	{
		if (&body == &boss)
		{
			return true;
		}
	}

	return false;
}

// 기믹 commit 또는 소환 배우의 시작 trigger가 호출한다. 플레이어 선택·도약·등장·착지를 같은 패턴 실행 상태로 진행한다.
// 보스 사본에서 navigation·몸체·root motion을 검증하고 성공 위치를 본체에 반영한다. 실패 이유는 m_strStatus에 남긴다.
// 호출 · CGameRoom::Commit_KoukuMechanicTriggers, CGameRoom::Update_KoukuSummonTriggers
bool CGameRoom::Commit_KoukuAlbionAirborne(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
	const uint32_t serverTick)
{
	using Phase = ALBION_AIRBORNE_PHASE;

	if (trigger.eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::ALBION_AIRBORNE ||
		boss.strPatternId != pattern.strPatternId || boss.iPatternStageIndex >= pattern.Stages.size() || !serverTick)
	{
		return Reject_AlbionAirborne("owner or stage is unavailable");
	}

	// 현재 boss를 직접 이동하기 전에 후보 상태로 높이와 root 기준을 검증
	auto staged = make_unique<SERVER_WORLD_ENTITY>(boss);
	auto& state = staged->AlbionAirborne;

	if (state.iPatternSequence != boss.iPatternSequence)
	{
		state = {};
		state.iPatternSequence = boss.iPatternSequence;
	}

	if (trigger.eAirbornePhase == Phase::SELECT_PLAYER)
	{
		auto* selected = Select_BossRandomAliveTarget(boss, trigger.strTriggerId, "albion.airborne.player", serverTick);
		state.iSelectedPlayer = selected ? selected->iNetEntityId : INVALID_NET_ENTITY_ID;
		state.bHasSelectedGround = false;

		if (trigger.bCaptureAirborneTargetPosition || !selected)
		{
			// 아레나에 대상이 없어도 고정된 바닥 지점을 사용해 저작 시퀀스를 끝까지
			// 진행한다. 마리오 참가자는 다른 구역에 있으므로 이 기준점을 제공할 수 없다.
			const float x = selected ? selected->fPositionX : boss.fPositionX;
			const float z = selected ? selected->fPositionZ : boss.fPositionZ;

			if (!m_ServerNavigation.Is_Loaded() || !m_ServerNavigation.Is_PointWalkableExact(x, z) ||
				!m_ServerNavigation.Sample_Position(x, z, state.SelectedGround) ||
				!std::isfinite(state.SelectedGround.y))
			{
				return Reject_AlbionAirborne("selected navigation ground is unavailable");
			}

			state.SelectedGround.x = x;
			state.SelectedGround.z = z;
			state.bHasSelectedGround = true;

			// 판단 1. 표적 이펙트를 지정한 공중 기믹은 실제 제품 카탈로그에서 그 표시를 준비한다. 참조가 없는 경우와 잘못된 참조를 구분한다.
			if (!trigger.strSelectedEffectVisualId.empty())
			{
				const auto* catalog = Resolve_KoukuProductCatalog();

				if (!catalog)
				{
					return Reject_AlbionAirborne("selected Effect catalog is unavailable");
				}

				SERVER_COMBAT_OBJECT_LOCKED_TARGET target;
				target.iNetEntityId = state.iSelectedPlayer;
				target.fPositionX = state.SelectedGround.x;
				target.fPositionY = state.SelectedGround.y;
				target.fPositionZ = state.SelectedGround.z;
				BOSS_COMBAT_OBJECT_DEFINITION definition;
				definition.strEncounterId = boss.strEncounterId;
				definition.strOwnerPatternId = pattern.strPatternId;
				definition.strOwnerStageActionId = trigger.strTriggerId;
				definition.strCombatObjectArchetypeId = "combatobject.kouku.showtime.fixed";
				definition.strClientVisualId = trigger.strSelectedEffectVisualId;
				definition.eOriginPolicy = BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER;
				definition.iLifeMs = trigger.iSelectedEffectLifetimeMs;
				definition.AttackTemplates = trigger.FixedHits;
				definition.PresentationPulses.push_back({"combatpresentation.kouku.showtime.started", 0u});

				auto transaction = m_CombatObjectRuntime.Begin_Transaction();
				string status;

				if (!m_CombatObjectRuntime.Stage_BossCombatObject(
						transaction,
						boss,
						&target,
						definition,
						nullptr,
						*catalog,
						1u,
						serverTick,
						status))
				{
					m_strStatus = "Selected airborne Effect preserved capture: " + status;
					return false;
				}

				auto& object = transaction.Objects.back();
				object.LiveState.CurrentPose.fYawDegrees = 0.f;
				object.LiveState.CurrentPose.fDirectionX = 0.f;
				object.LiveState.CurrentPose.fDirectionZ = 1.f;
				object.LiveState.PreviousPose = object.LiveState.CurrentPose;
				transaction.Spawned.back().fYawDegrees = 0.f;

				if (!m_CombatObjectRuntime.Commit(std::move(transaction)))
				{
					return Reject_AlbionAirborne("selected Effect transaction changed");
				}
			}
		}

		boss.AlbionAirborne = state;
		boss.iTargetEntityId = boss.iPatternTargetEntityId = state.iSelectedPlayer;
		return true;
	}

	SERVER_NAV_POINT oldGround{}, newGround{};

	if (!m_ServerNavigation.Is_Loaded() ||
		!m_ServerNavigation.Sample_Position(boss.fPositionX, boss.fPositionZ, oldGround))
	{
		return Reject_AlbionAirborne("current navigation ground is unavailable");
	}

	const double patternMs = CKoukuSaydonBrain::Pattern_ElapsedMs(boss, serverTick);
	const double stageMs = CKoukuSaydonBrain::Stage_RootTimeMs(boss, pattern, serverTick);
	const float sourceUp = CKoukuSaydonBrain::Sample_StageRootMotion(boss.PatternStageRootMotion, stageMs).fUp;
	state.ePhase = trigger.eAirbornePhase;
	state.iStartMs = trigger.iStartMs;
	state.iDurationMs = trigger.iAirborneDurationMs;
	state.iSourceStageIndex = boss.iPatternStageIndex;
	state.fStartHeightM = boss.fPositionY - oldGround.y;
	state.fPhaseHeightM = trigger.fAirborneHeightM;
	state.fLandingProgress = 0.f;
	float x = boss.fPositionX, z = boss.fPositionZ;

	if (state.ePhase == Phase::JUMP)
	{
		if (!std::isfinite(trigger.fAirborneHeightM) || trigger.fAirborneHeightM <= 0.f ||
			trigger.fAirborneHeightM > 100000.f || trigger.iAirborneDurationMs > 600000u)
		{
			return Reject_AlbionAirborne("jump height or duration is invalid");
		}

		state.fJumpHeightM = trigger.fAirborneHeightM;
		// 실제 내비게이션과 몸체 충돌 스윕을 재사용한다. XZ 이동은 기존 원본 모션의 시각을 따른다.
		staged->iPatternStageRootLastTick = 0u;
		string status;

		if (!CKoukuSaydonBrain::Apply_StageRootMotion(
				*staged,
				pattern,
				serverTick,
				m_ServerNavigation,
				m_ServerCollisionSystem,
				status))
		{
			m_strStatus = "Albion jump preserved its pose: " + status;
			return false;
		}
	}
	else
	{
		if (!std::isfinite(state.fJumpHeightM) || state.fJumpHeightM <= 0.f)
		{
			return Reject_AlbionAirborne("initial jump has not committed");
		}

		// 판단 2. 플레이어 위에 다시 나타나는 단계는 유효한 양의 높이를 가져야 한다. 위치를 옮기기 전에 해당 단계의 기준 높이를 확인한다.
		if (state.ePhase == Phase::APPEAR_PLAYER)
		{
			if (state.fPhaseHeightM <= 0.f || !std::isfinite(state.fPhaseHeightM))
			{
				return Reject_AlbionAirborne("appearance height is invalid");
			}

			if (state.bHasSelectedGround)
			{
				x = state.SelectedGround.x;
				z = state.SelectedGround.z;
			}
			else
			{
				auto* selected = Find_SelectedAlbionPlayer(state);

				if (!selected)
				{
					selected =
						Select_BossRandomAliveTarget(boss, trigger.strTriggerId, "albion.airborne.player", serverTick);
				}

				state.iSelectedPlayer = selected ? selected->iNetEntityId : INVALID_NET_ENTITY_ID;

				if (selected)
				{
					x = selected->fPositionX;
					z = selected->fPositionZ;
				}
				else
				{
					state.SelectedGround = oldGround;
					state.SelectedGround.x = x;
					state.SelectedGround.z = z;
					state.bHasSelectedGround = true;
				}
			}
		}
		else if (state.ePhase == Phase::CENTER)
		{
			x = trigger.fTeleportX;
			z = trigger.fTeleportZ;
		}
		// 판단 2-1. 내려찍기의 시간은 현 단계 시작까지의 누적 시간과 원본 이동 표본을 기준으로 잡는다. 다음 단계의 하강 값을 앞선 도약과 혼동하지 않는다.
		else if (state.ePhase == Phase::SLAM)
		{
			uint64_t stageStart = 0u;

			for (uint32_t index = 0u; index < boss.iPatternStageIndex; ++index)
			{
				stageStart += pattern.Stages[index].iDurationMs;
			}

			const double triggerAge = (std::max)(0.0, double(trigger.iStartMs) - double(stageStart));
			state.fSourceUpAtStart =
				CKoukuSaydonBrain::Sample_StageRootMotion(boss.PatternStageRootMotion, triggerAge).fUp;
			state.fSourceUpMinimum = state.fSourceUpAtStart;

			for (const auto& sample : boss.PatternStageRootMotion)
			{
				if (sample.iTimeMs >= triggerAge)
				{
					state.fSourceUpMinimum = (std::min)(state.fSourceUpMinimum, sample.fUp);
				}
			}

			if (state.fSourceUpAtStart - state.fSourceUpMinimum <= .000001f)
			{
				return Reject_AlbionAirborne("source animation has no remaining descent");
			}
		}
		else if (state.ePhase != Phase::DISAPPEAR)
		{
			return Reject_AlbionAirborne("unknown motion phase");
		}

		// 판단 3. 내려찍기 진입에서 사본의 이전 루트 표본 틱을 비운 후 현재 단계의 첫 이동을 평가한다. 다른 단계의 마지막 변위가 이번 착지에 더해지지 않게 한다.
		if (state.ePhase == Phase::SLAM)
		{
			staged->iPatternStageRootLastTick = 0u;
			string status;

			if (!CKoukuSaydonBrain::Apply_StageRootMotion(
					*staged,
					pattern,
					serverTick,
					m_ServerNavigation,
					m_ServerCollisionSystem,
					status))
			{
				m_strStatus = "Albion slam preserved its pose: " + status;
				return false;
			}
		}
		else
		{
			if (!std::isfinite(x) || !std::isfinite(z) || !m_ServerNavigation.Is_PointWalkableExact(x, z) ||
				!m_ServerNavigation.Sample_Position(x, z, newGround))
			{
				return Reject_AlbionAirborne("destination navigation is unavailable");
			}

			if (state.ePhase == Phase::CENTER &&
				(!std::isfinite(trigger.fTeleportY) || std::abs(trigger.fTeleportY - newGround.y) > 1.f))
			{
				return Reject_AlbionAirborne("center reference height does not match navigation");
			}

			float height = 0.f;

			if (!CKoukuSaydonBrain::Sample_AlbionAirborneHeight(
					state,
					patternMs,
					boss.iPatternStageIndex,
					sourceUp,
					height))
			{
				return Reject_AlbionAirborne("phase height is invalid");
			}

			// 판단 3-1. 저장한 지면 지점이 앵커의 전체 위치를 정한다. 지형 높이도 함께 사용한다.
			if (state.ePhase == Phase::APPEAR_PLAYER && state.bHasSelectedGround)
			{
				newGround.y = state.SelectedGround.y;
			}

			const float y = newGround.y + height;

			if (!std::isfinite(y) || !m_ServerCollisionSystem.Is_CirclePositionClear(
										 x,
										 y,
										 z,
										 boss.fCollisionRadius,
										 boss.fCollisionRadius,
										 boss.fCollisionRadius,
										 boss.iNetEntityId))
			{
				return Reject_AlbionAirborne("destination body overlap is invalid");
			}

			// 지형 높이까지 포함해 기존 스테이지 원점을 옮긴다. 다음 모션 표본이
			// 순간이동을 되돌리거나 높이 변위를 한 번 더 적용하지 않도록 한다.
			if (staged->bPatternStageRootOriginCaptured)
			{
				staged->fPatternStageOriginX += x - boss.fPositionX;
				staged->fPatternStageOriginY += y - boss.fPositionY;
				staged->fPatternStageOriginZ += z - boss.fPositionZ;
				staged->fPatternStageRootGroundY += newGround.y - oldGround.y;
			}

			staged->fPositionX = x;
			staged->fPositionY = y;
			staged->fPositionZ = z;
			staged->iPatternStageRootLastTick = serverTick;
		}
	}

	// 검증된 후보를 적용하고 실제 룸 actor일 때만 blocking body 위치를 갱신
	staged->iTargetEntityId = staged->iPatternTargetEntityId = state.iSelectedPlayer;
	boss = std::move(*staged);

	if (Contains_BossEntity(m_WorldEntities, boss))
	{
		(void)m_ServerCollisionSystem.Update_BlockingBody(
			boss.iNetEntityId,
			boss.fPositionX,
			boss.fPositionY + boss.fCollisionRadius,
			boss.fPositionZ);
	}

	return true;
}

int CGameRoom::Get_TriggerPriority(const BOSS_PATTERN_MECHANIC_TRIGGER& t)
{
	return t.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::ALBION_AIRBORNE &&
				   t.eAirbornePhase == ALBION_AIRBORNE_PHASE::SELECT_PLAYER
			   ? 0
			   : 1;
}

bool CGameRoom::Compare_MechanicTriggers(
	const KOUKU_PENDING_MECHANIC_TRIGGER& a, const KOUKU_PENDING_MECHANIC_TRIGGER& b)
{
	if (a.iBossEntityId != b.iBossEntityId)
	{
		return a.iBossEntityId < b.iBossEntityId;
	}

	// 판단 1. 같은 보스의 트리거는 실행 회차로 다시 정렬한다. 서로 다른 회차에 발생한 기믹이 한 묶음의 시간순서처럼 섞이지 않게 한다.
	if (a.iPatternSequence != b.iPatternSequence)
	{
		return a.iPatternSequence < b.iPatternSequence;
	}

	if (a.Trigger.iStartMs != b.Trigger.iStartMs)
	{
		return a.Trigger.iStartMs < b.Trigger.iStartMs;
	}

	return Get_TriggerPriority(a.Trigger) < Get_TriggerPriority(b.Trigger);
}

bool CGameRoom::Is_ProtectedUntil(const uint32_t serverTick, const uint32_t until)
{
	return until && !CKoukuSaydonLogicRuntime::Has_ReachedTick(serverTick, until);
}

bool CGameRoom::Is_EligibleMechanicPlayer(const SERVER_PLAYER& player)
{
	return player.Is_Human() && player.isCombatReady && player.iCurrentHp != 0u && player.iMarioStage == 0u &&
		   player.eAction != PLAYER_ACTION_STATE::DEAD && player.eAction != PLAYER_ACTION_STATE::FALLING;
}

void CGameRoom::Mix_TriggerSeed(uint64_t& seed, const uint64_t value)
{
	for (unsigned shift = 0u; shift < 64u; shift += 8u)
	{
		seed ^= (value >> shift) & 0xffu;
		seed *= 1099511628211ull;
	}
}

// Update_WorldEntities의 entity 순회가 끝난 뒤 호출한다. Logic이 보관한 owner ID·sequence를 다시 확인해 기믹을 반영한다.
// 소환은 m_WorldEntities를 늘릴 수 있으므로 순회 중 실행하지 않는다. 실패한 요청은 기존 상태 보존 경계에서 건너뛴다.
// 본체와 detached tail의 권한을 구분하고, 모든 pending 요청 처리 뒤 큐를 비운다.
// 호출 · CGameRoom::Update_WorldEntities(GameRoom_BossSimulation.cpp)
void CGameRoom::Commit_KoukuMechanicTriggers(const uint32_t serverTick)
{
	// 플레이어 선택과 보스 출현의 시각이 같으면 저작 행의 나열 순서와 무관하게 표적을 먼저 고른다.

	std::stable_sort(
		m_PendingKoukuMechanicTriggers.begin(),
		m_PendingKoukuMechanicTriggers.end(),
		Compare_MechanicTriggers);

	// 판단 1. 보스를 참조하는 월드 순회가 끝난 뒤 실행한다. 엔티티 벡터가 늘어나도 순회 중인 보스 참조가 무효화되지 않는다.
	for (const auto& pending : m_PendingKoukuMechanicTriggers)
	{
		auto liveOwner = m_WorldEntities.begin();

		for (; liveOwner != m_WorldEntities.end(); ++liveOwner)
		{
			const SERVER_WORLD_ENTITY& entity = *liveOwner;

			if (entity.iNetEntityId == pending.iBossEntityId)
			{
				break;
			}
		}

		auto* owner = Find_KoukuOccurrenceOwner(pending.iBossEntityId, pending.iPatternSequence);

		if (!owner || liveOwner == m_WorldEntities.end())
		{
			continue;
		}

		const bool detached = owner != &*liveOwner;
		const auto& trigger = pending.Trigger;

		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_RANDOM_TARGET ||
			trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_RANDOM_TARGET_PRESENTATION)
		{
			// 트리거는 표적을 한 번만 고른다. 다음 패턴이 액터를 넘겨받은 뒤에는 이전
			// 패턴의 잔여 동작이 해당 액터의 표적을 바꾸지 못하게 한다.
			if (detached || !owner->iCurrentHp || owner->eAction == SERVER_ENTITY_ACTION::DEAD)
			{
				continue;
			}

			const auto* selected = Select_BossRandomAliveTarget(
				*owner,
				trigger.strTriggerId,
				trigger.iStartMs == 0u ? "boss.target.pattern" : "boss.target.random.next",
				serverTick);

			owner->iTargetEntityId = owner->iPatternTargetEntityId =
				selected ? selected->iNetEntityId : INVALID_NET_ENTITY_ID;
			owner->bHasPatternTargetLastPosition = selected != nullptr;

			// 판단 1-1. 보여 주기 위한 무작위 표적 전환은 이전 표시 조준부터 복구하고 제품 정의로 새 표시를 만든다. 실제 공격 표적 선택과 다른 경로다.
			if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_RANDOM_TARGET_PRESENTATION)
			{
				owner->Restore_KoukuPresentationAim();

				const auto* product = Resolve_KoukuProductCatalog();
				string status;
				const auto* pattern =
					product ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(*product, owner->strPatternId, status)
							: nullptr;

				// 판단 1-1-1. 보스 개체와 패턴 회차가 맞는 시험 멤버에서만 열린 표적 창을 정리한다. 같은 보스의 이전 회차에 남은 표시가 새 회차를 변경하지 않는다.
				if (auto* member = Find_KoukuTestMember(owner->iNetEntityId, owner->iPatternSequence))
				{
					for (auto& window : member->LogicLedger.PlayerTargetWindows)
					{
						if (!pattern || window.iTriggerIndex >= pattern->MechanicTriggers.size() ||
							pattern->MechanicTriggers[window.iTriggerIndex].strTriggerId != trigger.strTriggerId)
						{
							continue;
						}

						window.iSelectedTargetNetEntityId = selected ? selected->iNetEntityId : INVALID_NET_ENTITY_ID;

						if (selected)
						{
							window.LastSelectedTargetPosition =
								array<float, 3u>{selected->fPositionX, selected->fPositionY, selected->fPositionZ};
						}
					}
				}
			}

			if (!selected)
			{
				continue;
			}

			owner->fPatternTargetLastPositionX = selected->fPositionX;
			owner->fPatternTargetLastPositionY = selected->fPositionY;
			owner->fPatternTargetLastPositionZ = selected->fPositionZ;

			// END에서 선택 지점을 고정하기 전에는 추적을 화면 표현에만
			// 사용한다. 이후 지속 구간과 패턴 종료 시 몸체의 기존 기준 자세를 복원한다.
			if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_RANDOM_TARGET_PRESENTATION)
			{
				continue;
			}

			const float dx = selected->fPositionX - owner->fPositionX, dz = selected->fPositionZ - owner->fPositionZ;

			if (dx * dx + dz * dz > .000001f)
			{
				owner->fYawDegrees = std::atan2(dx, dz) * RADIANS_TO_DEGREES;

				if (owner->strArchetypeId == "BOSS_KOUKUSAYDON_G2_BIG_SAYDON" ||
					owner->strArchetypeId == "BOSS_KOUKUSAYDON_G2_KOUKU")
				{
					owner->fYawDegrees -= 90.f;
				}
			}

			continue;
		}

		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_BOARD)
		{
			Begin_KoukuBingoDuration(*owner, trigger, serverTick);
			continue;
		}

		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_DETONATION)
		{
			const auto* catalog = Resolve_KoukuProductCatalog();

			if (!catalog || detached || owner->strArchetypeId != "BOSS_KOUKUSAYDON_BINGO_SAYDON" ||
				!owner->iMaximumHealthBars)
			{
				continue;
			}

			for (auto& [id, player] : m_Players)
			{
				if (!player.iCurrentHp || player.eAction == PLAYER_ACTION_STATE::DEAD)
				{
					continue;
				}

				if (m_KoukuRaid.Is_Running() &&
					std::find(m_KoukuRaid.Get_Run().PlayerIds.begin(), m_KoukuRaid.Get_Run().PlayerIds.end(), id) ==
						m_KoukuRaid.Get_Run().PlayerIds.end())
				{
					continue;
				}

				// 획득 후 아직 유효한 선이나 이난나 구역만 이 기믹의 성공
				// 조건이다. 일반 면역과 아이템 보호는 실패 판정을 성공으로 바꾸지 않는다.

				if (Is_ProtectedUntil(serverTick, player.iKoukuBingoLineProtectionEndTick) ||
					Is_ProtectedUntil(serverTick, player.iEstherZoneProtectionEndTick))
				{
					// 안전 구역 판정과 같은 중복 제거 경로로 전투 문구를 한 번 표시한다.
					player.iInvulnerabilityZoneContactTick = serverTick;
					player.iInvulnerabilityZonePulseTick = serverTick;
					continue;
				}

				SERVER_WORLD_TO_PLAYER_HIT wipe{};
				wipe.iRawDamage = player.iCurrentHp;
				wipe.iServerTick = serverTick;
				wipe.bEncounterWipe = true;
				wipe.fSourceX = owner->fPositionX;
				wipe.fSourceZ = owner->fPositionZ;
				(void)CServerCombatHitRuntime::Apply_WorldToPlayer(player, wipe, *catalog, m_TickDamageEvents);
			}

			if (!m_KoukuBingo.Duration.bLastLineCompletionSucceeded)
			{
				continue;
			}

			const auto damage =
				(std::min)(owner->iCurrentHp,
						   LostArk::Shared::Scale_HealthValue(owner->iMaximumHp, 13u, owner->iMaximumHealthBars));

			owner->iCurrentHp -= damage;

			// 판단 1-2. 실제 피해가 계산된 경우만 개체 ID와 수치를 넣은 피해 사건을 남긴다. 피해가 없는 표시 기믹을 별도 HP 감소로 보내지 않는다.
			if (damage)
			{
				DAMAGE_EVENT event;
				event.iTargetNetEntityId = owner->iNetEntityId;
				event.iAmount = damage;
				event.fPositionX = owner->fPositionX;
				event.fPositionY = owner->fPositionY;
				event.fPositionZ = owner->fPositionZ;
				event.isOutgoing = true;
				m_TickDamageEvents.push_back(event);
			}

			if (!owner->iCurrentHp)
			{
				owner->eAction = SERVER_ENTITY_ACTION::DEAD;
				Notify_KoukuRaidBossDeath(*owner, serverTick);
			}

			continue;
		}

		// 판단 1-3. 공중 트리거는 제품 카탈로그의 패턴과 현재 비행 단계 정의를 함께 찾아야 실행할 수 있다. 표시 시각만 보고 위치 변화를 시작하지 않는다.
		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::ALBION_AIRBORNE)
		{
			const auto* catalog = Resolve_KoukuProductCatalog();
			string status;
			const auto* pattern =
				catalog ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, owner->strPatternId, status) : nullptr;

			if (!pattern)
			{
				m_strStatus = "Albion airborne preserved its pose: pinned pattern is unavailable: " + status;
				continue;
			}

			(void)Commit_KoukuAlbionAirborne(*owner, *pattern, trigger, serverTick);
			continue;
		}

		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::MARIO_PHASE2_PLAYERS)
		{
			(void)Commit_KoukuMarioPhasePlayers(*owner, trigger, serverTick);
			continue;
		}

		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TELEPORT_XZ ||
			trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TELEPORT_GROUNDED ||
			trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TELEPORT_FACE_CENTER)
		{
			SERVER_NAV_POINT oldGround{}, newGround{};
			const bool faceCenter = trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TELEPORT_FACE_CENTER;
			const bool grounded = trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TELEPORT_GROUNDED;

			// 착지 높이에는 기존 FaceCenter와 알비온 중앙 바닥 검증에 쓰는 1 m 허용 오차를 적용한다.
			constexpr float destinationHeightToleranceM = 1.f;
			const float referenceY = (faceCenter || grounded) ? trigger.fTeleportY : owner->fPositionY;

			if (!std::isfinite(referenceY) || !std::isfinite(trigger.fTeleportX) ||
				!std::isfinite(trigger.fTeleportZ) ||
				!m_ServerNavigation.Is_PointWalkableExact(trigger.fTeleportX, trigger.fTeleportZ) ||
				!m_ServerNavigation.Sample_Position(owner->fPositionX, owner->fPositionZ, oldGround) ||
				!m_ServerNavigation.Sample_Position(trigger.fTeleportX, trigger.fTeleportZ, newGround) ||
				((faceCenter || grounded) && std::abs(referenceY - newGround.y) > destinationHeightToleranceM))
			{
				m_strStatus = "Boss teleport preserved its pose: destination navigation or height is invalid";
				continue;
			}

			const float destinationY = grounded ? newGround.y : referenceY;

			if (!m_ServerCollisionSystem.Is_CirclePositionClear(
					trigger.fTeleportX,
					destinationY + owner->fCollisionRadius,
					trigger.fTeleportZ,
					owner->fCollisionRadius,
					owner->fCollisionRadius,
					owner->fCollisionRadius,
					owner->iNetEntityId))
			{
				m_strStatus = "Boss XZ teleport preserved its pose: destination navigation or body overlap is invalid";
				continue;
			}

			const float rootX = owner->fPatternStageOriginX + trigger.fTeleportX - owner->fPositionX;
			const float rootZ = owner->fPatternStageOriginZ + trigger.fTeleportZ - owner->fPositionZ;
			const float rootGroundY = owner->fPatternStageRootGroundY + newGround.y - oldGround.y;
			const float rootY = owner->fPatternStageOriginY + (grounded ? destinationY - owner->fPositionY : 0.f);

			if (owner->bPatternStageRootOriginCaptured && (!std::isfinite(rootX) || !std::isfinite(rootZ) ||
														   !std::isfinite(rootY) || !std::isfinite(rootGroundY)))
			{
				m_strStatus = "Boss XZ teleport preserved its pose: root origin is invalid";
				continue;
			}

			// XZ만 옮길 때는 루트의 수직 이동을 유지한다. 지면 이동에서는 확정한 바닥 높이 차만큼 Y의
			// 기준을 옮긴다. 어느 쪽도 stage·행동 시간을 초기화하지 않고 같은 루트 곡선에서 이어간다.
			if (owner->bPatternStageRootOriginCaptured)
			{
				owner->fPatternStageOriginX = rootX;
				owner->fPatternStageOriginZ = rootZ;
				owner->fPatternStageRootGroundY = rootGroundY;

				if (grounded)
				{
					owner->fPatternStageOriginY = rootY;
				}
			}

			if (grounded)
			{
				owner->bPatternRootGrounded = true;
			}

			owner->fPositionX = trigger.fTeleportX;
			owner->fPositionZ = trigger.fTeleportZ;

			if (grounded)
			{
				owner->fPositionY = destinationY;
			}

			// 판단 1-4. 중앙을 향하는 순간이동은 이동 뒤 바라볼 중심도 계산한다. 빙고 보스는 자기 경기장의 중심을 쓰므로 일반 관문과 같은 기준점을 가정하지 않는다.
			if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TELEPORT_FACE_CENTER)
			{
				owner->fPositionY = trigger.fTeleportY;

				const bool bingo = owner->strArchetypeId == "BOSS_KOUKUSAYDON_BINGO_SAYDON";
				const float dx = owner->fSpawnPositionX - owner->fPositionX,
							dz = owner->fSpawnPositionZ - owner->fPositionZ;

				if (dx * dx + dz * dz > .000001f)
				{
					owner->fYawDegrees = std::atan2(dx, dz) * RADIANS_TO_DEGREES -
										 (bingo || owner->strArchetypeId == "BOSS_KOUKUSAYDON_G1_SAYDON" ||
												  owner->strArchetypeId == "BOSS_KOUKUSAYDON_G3_SAYDON" ||
												  owner->strArchetypeId == "BOSS_KOUKUSAYDON_G2_BIG_SAYDON"
											  ? 90.f
											  : 0.f);
				}

				owner->fPatternStageOriginYawDegrees = owner->fYawDegrees;
			}

			if (!detached)
			{
				m_ServerCollisionSystem.Update_BlockingBody(
					owner->iNetEntityId,
					owner->fPositionX,
					owner->fPositionY + owner->fCollisionRadius,
					owner->fPositionZ);
			}

			continue;
		}

		// 판단 1-5. 십자 분신은 네 방향의 자식 실행을 동시에 준비한다. 현재 제품 정의와 보스가 고정한 세대를 대조해 다른 회차의 패턴을 섞지 않는다.
		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CROSS_DIRECTION_CLONES)
		{
			const auto* catalog = Resolve_KoukuProductCatalog();
			const auto* baseCatalog = m_GameplayCatalog.Resolve(owner->PinnedDefinitionRevision);
			string status;
			const auto* parent =
				catalog ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, owner->strPatternId, status) : nullptr;
			size_t selected = 0u;
			array<uint32_t, 4u> cloneDurations{};

			if (!parent || !baseCatalog || owner->KoukuDirectionPlayback ||
				owner->iOwnerBossNetEntityId != INVALID_NET_ENTITY_ID || !m_ServerNavigation.Is_Loaded() ||
				!CKoukuSaydonBrain::Select_CrossDirection(
					*owner,
					*parent,
					trigger,
					*catalog,
					selected,
					cloneDurations,
					status))
			{
				m_strStatus = "Cross direction preserved all actors: " + status;
				continue;
			}

			auto real = std::make_shared<SERVER_WORLD_ENTITY>(*owner);

			m_KoukuSaydonBrain.Abort_Pattern(*real, serverTick);

			const auto* realPattern =
				CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, trigger.DirectionPatternIds[selected], status);

			if (!realPattern ||
				!m_KoukuSaydonBrain
					 .Begin_Pattern(*real, *realPattern, owner->PinnedDefinitionRevision, serverTick, status))
			{
				m_strStatus = "Cross direction preserved all actors: " + status;
				continue;
			}

			vector<SERVER_WORLD_ENTITY> clones;
			NET_ENTITY_ID nextId = m_iNextNetEntityId;

			for (size_t index = 0u; index < 4u; ++index)
			{
				if (index == selected)
				{
					continue;
				}

				const auto* child =
					CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, trigger.DirectionPatternIds[index], status);
				WORLD_BOOTSTRAP_PLACEMENT placement{};
				placement.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
				placement.strPlacementId = owner->strPlacementId + ".cross." + std::to_string(owner->iPatternSequence) +
										   "." + std::to_string(index);
				placement.strArchetypeId = owner->strArchetypeId;
				placement.strEncounterId = owner->strEncounterId;
				placement.fPositionX = owner->fPositionX;
				placement.fPositionY = owner->fPositionY;
				placement.fPositionZ = owner->fPositionZ;
				placement.fYawDegrees = owner->fYawDegrees;
				SERVER_WORLD_ENTITY clone{};

				if (!child || nextId == INVALID_NET_ENTITY_ID ||
					!Build_WorldEntity(
						placement,
						nextId,
						clone,
						baseCatalog,
						owner->iNetEntityId,
						owner->iPatternSequence))
				{
					status = "a cross direction clone failed dependent-owner admission";
					break;
				}

				clone.fPositionX = clone.fSpawnPositionX = placement.fPositionX;
				clone.fPositionY = clone.fSpawnPositionY = placement.fPositionY;
				clone.fPositionZ = clone.fSpawnPositionZ = placement.fPositionZ;
				clone.fYawDegrees = placement.fYawDegrees;
				clone.bKoukuGazeClone = clone.bKoukuSummonClone = true;
				clone.iKoukuCloneOwnerSequence = owner->iPatternSequence;
				clone.iKoukuCloneEndTick = CKoukuSaydonLogicRuntime::Add_Ticks(
					serverTick,
					CKoukuSaydonLogicRuntime::Ticks_FromMs(cloneDurations[index]));

				if (!m_KoukuSaydonBrain
						 .Begin_Pattern(clone, *child, owner->PinnedDefinitionRevision, serverTick, status))
				{
					break;
				}

				vector<uint8_t> payload;

				if (!Build_WorldEntitySpawnedPayload(clone, payload))
				{
					status = "a cross direction clone failed spawn serialization";
					break;
				}

				clones.push_back(std::move(clone));
				++nextId;
			}

			if (clones.size() != 3u)
			{
				m_strStatus = "Cross direction preserved all actors: " + status;
				continue;
			}

			const auto ownerIndex = static_cast<size_t>(std::distance(m_WorldEntities.begin(), liveOwner));

			m_WorldEntities.reserve(m_WorldEntities.size() + clones.size());
			auto& committedOwner = detached ? *owner : m_WorldEntities[ownerIndex];
			committedOwner.KoukuDirectionPlayback = std::move(real);
			committedOwner.bKoukuDirectionPlaybackComplete = false;
			committedOwner.iKoukuDirectionEndTick = CKoukuSaydonLogicRuntime::Add_Ticks(
				committedOwner.iPatternStartTick,
				CKoukuSaydonLogicRuntime::Ticks_FromMs(trigger.iStartMs + trigger.iDurationMs));

			for (auto& clone : clones)
			{
				m_WorldEntities.push_back(std::move(clone));
				Broadcast_WorldEntitySpawned(m_WorldEntities.back());
			}

			m_iNextNetEntityId = nextId;
			m_strStatus = "Cross direction selected real Pattern " + trigger.DirectionPatternIds[selected] +
						  "; three clones end at " + trigger.strCloneEndStageId;
			continue;
		}

		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_RAIN_SOLDIERS)
		{
			if (!detached)
			{
				(void)Spawn_KoukuCardRainSoldiers(owner->iNetEntityId, serverTick, &trigger);
			}

			continue;
		}

		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SUMMON_PATTERNS)
		{
			const auto* catalog = Resolve_KoukuProductCatalog();
			const auto* baseCatalog = m_GameplayCatalog.Resolve(owner->PinnedDefinitionRevision);
			string status;
			const auto* ownerPattern =
				catalog ? CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, owner->strPatternId, status) : nullptr;

			if (!ownerPattern || !baseCatalog || owner->iOwnerBossNetEntityId != INVALID_NET_ENTITY_ID ||
				!m_ServerNavigation.Is_Loaded() || trigger.PatternSpawns.empty() ||
				trigger.PatternSpawns.size() > KOUKU_SUMMON_MAX_PATTERN_SPAWNS)
			{
				m_strStatus =
					"Summon Patterns preserved all actors: owner, catalog or spawn list is unavailable: " + status;
				continue;
			}

			auto authoredTrigger = ownerPattern->MechanicTriggers.begin();

			for (; authoredTrigger != ownerPattern->MechanicTriggers.end(); ++authoredTrigger)
			{
				const auto& row = *authoredTrigger;

				if (row.strTriggerId == trigger.strTriggerId &&
					row.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SUMMON_PATTERNS)
				{
					break;
				}
			}

			if (authoredTrigger == ownerPattern->MechanicTriggers.end())
			{
				m_strStatus = "Summon Patterns preserved all actors: the owning occurrence is unavailable";
				continue;
			}

			const float yaw = owner->fYawDegrees * 0.01745329251994329577f;
			vector<SERVER_WORLD_ENTITY> clones;
			NET_ENTITY_ID nextId = m_iNextNetEntityId;
			bool admitted = true;

			for (const auto& spawn : trigger.PatternSpawns)
			{
				const auto* childPattern =
					CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, spawn.strPatternId, status);

				if (!childPattern ||
					!CKoukuSaydonBrain::Validate_SummonedPattern(*ownerPattern, *childPattern, status, true))
				{
					admitted = false;
					break;
				}

				uint64_t childDurationMs = 0u;

				for (const auto& stage : childPattern->Stages)
				{
					childDurationMs += stage.iDurationMs;
				}

				// 자식의 대기 시간은 Parent의 절대 마감까지만 남긴다. 자식을
				// 받아들일 때는 틱으로 반올림하기 전의 원래 저작 시간과 비교한다.
				if (childDurationMs > authoredTrigger->iDurationMs)
				{
					status = "a summoned Pattern exceeds its occurrence lifetime";
					admitted = false;
					break;
				}

				WORLD_BOOTSTRAP_PLACEMENT placement{};
				placement.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
				placement.strPlacementId = owner->strPlacementId + ".summon." +
										   std::to_string(owner->iPatternSequence) + "." + trigger.strTriggerId + "." +
										   spawn.strSpawnId;
				placement.strArchetypeId = owner->strArchetypeId;
				placement.strEncounterId = owner->strEncounterId;

				const bool mapAnchor = spawn.eAnchorKind == BOSS_PATTERN_SUMMON_ANCHOR_KIND::MAP;
				placement.fPositionX = mapAnchor ? spawn.PositionOffset[0]
												 : owner->fPositionX + spawn.PositionOffset[0] * std::cos(yaw) +
													   spawn.PositionOffset[2] * std::sin(yaw);
				placement.fPositionY =
					mapAnchor ? spawn.PositionOffset[1] : owner->fPositionY + spawn.PositionOffset[1];
				placement.fPositionZ = mapAnchor ? spawn.PositionOffset[2]
												 : owner->fPositionZ - spawn.PositionOffset[0] * std::sin(yaw) +
													   spawn.PositionOffset[2] * std::cos(yaw);
				placement.fYawDegrees =
					std::remainder((mapAnchor ? 0.f : owner->fYawDegrees) + spawn.fYawOffsetDegrees, 360.f);
				SERVER_NAV_POINT mapGround{};

				if (mapAnchor &&
					(!m_ServerNavigation.Sample_Position(placement.fPositionX, placement.fPositionZ, mapGround) ||
					 !std::isfinite(mapGround.y) || std::abs(mapGround.y - placement.fPositionY) > 1.f))
				{
					status = "a MAP summon position does not match its navigation floor";
					admitted = false;
					break;
				}

				SERVER_WORLD_ENTITY clone{};

				if (nextId == INVALID_NET_ENTITY_ID || !std::isfinite(placement.fPositionX) ||
					!std::isfinite(placement.fPositionY) || !std::isfinite(placement.fPositionZ) ||
					!std::isfinite(placement.fYawDegrees) ||
					!m_ServerNavigation.Is_PointWalkableExact(placement.fPositionX, placement.fPositionZ) ||
					!Build_WorldEntity(
						placement,
						nextId,
						clone,
						baseCatalog,
						owner->iNetEntityId,
						owner->iPatternSequence))
				{
					status = "a summoned actor failed navigation or dependent-owner admission";
					admitted = false;
					break;
				}

				clone.fPositionX = clone.fSpawnPositionX = placement.fPositionX;
				clone.fPositionY = clone.fSpawnPositionY = placement.fPositionY;
				clone.fPositionZ = clone.fSpawnPositionZ = placement.fPositionZ;
				clone.fYawDegrees = placement.fYawDegrees;
				// 이 분신도 기존 종속 분신과 같은 수명 규칙을 사용하고 주 보스의 갱신 대상에서 제외한다.
				clone.bKoukuGazeClone = true;
				clone.bKoukuSummonClone = true;
				clone.iKoukuCloneOwnerSequence = owner->iPatternSequence;
				clone.iKoukuCloneEndTick = CKoukuSaydonLogicRuntime::Add_Ticks(
					serverTick,
					CKoukuSaydonLogicRuntime::Ticks_FromMs(trigger.iDurationMs));

				if (!m_KoukuSaydonBrain
						 .Begin_Pattern(clone, *childPattern, owner->PinnedDefinitionRevision, serverTick, status) ||
					!CKoukuSaydonBrain::Apply_StageRootMotion(
						clone,
						*childPattern,
						serverTick,
						m_ServerNavigation,
						m_ServerCollisionSystem,
						status) ||
					!Update_KoukuSummonTriggers(clone, *childPattern, serverTick))
				{
					if (status.empty())
					{
						status = m_strStatus;
					}

					admitted = false;
					break;
				}

				vector<uint8_t> payload;

				if (!Build_WorldEntitySpawnedPayload(clone, payload))
				{
					status = "a summoned actor failed spawn wire validation";
					admitted = false;
					break;
				}

				clones.push_back(std::move(clone));
				++nextId;
			}

			if (!admitted || clones.size() != trigger.PatternSpawns.size())
			{
				m_strStatus = "Summon Patterns preserved all actors: " + status;
				continue;
			}

			m_WorldEntities.reserve(m_WorldEntities.size() + clones.size());

			for (auto& clone : clones)
			{
				m_WorldEntities.push_back(std::move(clone));
				Broadcast_WorldEntitySpawned(m_WorldEntities.back());
			}

			m_iNextNetEntityId = nextId;
			m_strStatus = "Summon Patterns started " + std::to_string(trigger.PatternSpawns.size()) +
						  " independently animated clones";
			continue;
		}

		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::ALBION_BLUE_CIRCLE)
		{
			const CGameplayCatalog* catalog = m_GameplayCatalog.Resolve(owner->PinnedDefinitionRevision);

			// 판단 1-6. 알비온 배치는 카탈로그와 보행 격자가 필요하다. 1인당 1~8개 중 한 개일 때만 반경은 0이고 무작위 한 사람을 고르면 개수도 하나여야 한다.
			//   경기장 난수 위치는 최대 32개다. 없으면 반경·높이 허용·최소 간격은 모두 0, 있으면 세 값이 각각 허용 상한 안의 양수여야 한다.
			//   이펙트 수명도 1~600000ms 안에 있어야 한다. 실패하면 기존 개체를 보존한다는 상태를 남기고 다음 트리거로 넘어간다.
			if (!catalog || !m_ServerNavigation.Is_Loaded() || trigger.iCountPerPlayer < 1u ||
				trigger.iCountPerPlayer > 8u || !std::isfinite(trigger.fPlayerEffectRadiusM) ||
				trigger.fPlayerEffectRadiusM < 0.f || trigger.fPlayerEffectRadiusM > 20.f ||
				((trigger.iCountPerPlayer == 1u) != (trigger.fPlayerEffectRadiusM == 0.f)) ||
				(trigger.bRandomPlayerOnly && trigger.iCountPerPlayer != 1u) || trigger.iArenaRandomCount > 32u ||
				!std::isfinite(trigger.fArenaRandomRadiusM) || !std::isfinite(trigger.fArenaHeightToleranceM) ||
				!std::isfinite(trigger.fArenaMinimumSpacingM) ||
				(trigger.iArenaRandomCount == 0u
					 ? (trigger.fArenaRandomRadiusM != 0.f || trigger.fArenaHeightToleranceM != 0.f ||
						trigger.fArenaMinimumSpacingM != 0.f)
					 : (trigger.fArenaRandomRadiusM <= 0.f || trigger.fArenaRandomRadiusM > 100.f ||
						trigger.fArenaHeightToleranceM <= 0.f || trigger.fArenaHeightToleranceM > 10.f ||
						trigger.fArenaMinimumSpacingM <= 0.f || trigger.fArenaMinimumSpacingM > 20.f)) ||
				trigger.iEffectLifetimeMs < 1u || trigger.iEffectLifetimeMs > 600000u)
			{
				m_strStatus = "Albion volley preserved existing objects: invalid catalog, navigation or layout";
				continue;
			}

			BOSS_COMBAT_OBJECT_DEFINITION definition{};
			definition.strEncounterId = owner->strEncounterId;
			definition.strOwnerPatternId = owner->strPatternId;
			definition.strOwnerStageActionId = trigger.strTriggerId;
			definition.strCombatObjectArchetypeId = "combatobject.kouku.albion.bluecircle";
			definition.strClientVisualId = "combatvisual.kouku.albion.bluecircle";
			definition.eOriginPolicy = BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER;
			definition.iLifeMs = trigger.iEffectLifetimeMs;
			// 적중 템플릿들은 서버가 확정한 같은 원형 영역과 그 영역의 경고 시각을 공유한다.
			definition.AttackTemplates = trigger.FixedHits;
			definition.PresentationPulses.push_back({"combatpresentation.kouku.albion.started", 0u});
			BOSS_COMBAT_OBJECT_VOLLEY volley{};
			volley.ePolicy = BOSS_COMBAT_OBJECT_VOLLEY_POLICY::PER_ALIVE_PLAYER;
			volley.iCountPerResolvedTarget = trigger.iCountPerPlayer;
			volley.iMaximumTotalObjects = 64u;
			volley.fRadiusM = trigger.fPlayerEffectRadiusM;
			volley.iArenaRandomCount = trigger.iArenaRandomCount;
			volley.fArenaRandomRadiusM = trigger.fArenaRandomRadiusM;
			volley.fArenaHeightToleranceM = trigger.fArenaHeightToleranceM;

			if (trigger.iArenaRandomCount != 0u)
			{
				volley.eArenaAnchorPolicy = BOSS_COMBAT_OBJECT_ARENA_ANCHOR_POLICY::BOSS_SPAWN_POSITION;
			}

			if (trigger.iCountPerPlayer > 1u)
			{
				volley.eLayout = BOSS_COMBAT_OBJECT_LAYOUT_KIND::RADIAL;
				volley.fAngleStepDegrees = 360.f / static_cast<float>(trigger.iCountPerPlayer);
			}

			PLAYER_ID selectedPlayerId = INVALID_PLAYER_ID;

			// 판단 1-7. 한 명만 고르는 트리거는 발생 ID와 실행 정보로 선택 시드를 만든다. 현재 후보 목록에서 같은 실행을 다시 평가할 때 표적이 임의로 바뀌지 않게 한다.
			if (trigger.bRandomPlayerOnly)
			{
				const uint64_t seed = Mix_DeterministicRandom(
					Hash_StableId(trigger.strTriggerId) ^ (static_cast<uint64_t>(owner->iNetEntityId) << 32u) ^
					owner->iPatternSequence);
				uint64_t selectedRank = (numeric_limits<uint64_t>::max)();

				for (const auto& [playerId, player] : m_Players)
				{
					if (!Is_EligibleMechanicPlayer(player))
					{
						continue;
					}

					const uint64_t rank = Mix_DeterministicRandom(seed ^ static_cast<uint64_t>(playerId));

					if (selectedPlayerId == INVALID_PLAYER_ID || rank < selectedRank)
					{
						selectedPlayerId = playerId;
						selectedRank = rank;
					}
				}
			}

			BOSS_PATTERN_STAGE_ACTION arenaAction{};
			arenaAction.strTargetId = trigger.strTriggerId;
			arenaAction.Volley = volley;
			vector<SERVER_COMBAT_OBJECT_LOCKED_TARGET> arenaOrigins;

			if (!Resolve_ArenaRandomVolleyOrigins(
					*owner,
					arenaAction,
					definition,
					0u,
					arenaOrigins,
					trigger.fArenaMinimumSpacingM))
			{
				m_strStatus = "Albion volley preserved existing objects: " + m_strStatus;
				continue;
			}

			auto transaction = m_CombatObjectRuntime.Begin_Transaction();
			string failure;
			bool admitted = true;

			for (const auto& [playerId, player] : m_Players)
			{
				if (!Is_EligibleMechanicPlayer(player) || (trigger.bRandomPlayerOnly && playerId != selectedPlayerId))
				{
					continue;
				}

				SERVER_COMBAT_OBJECT_LOCKED_TARGET target{};
				target.iNetEntityId = player.iNetEntityId;
				target.fPositionX = player.fPositionX;
				target.fPositionY = player.fPositionY;
				target.fPositionZ = player.fPositionZ;
				target.bTrackUntilFirstPulse = false;

				if (transaction.Objects.size() + trigger.iCountPerPlayer + arenaOrigins.size() >
					volley.iMaximumTotalObjects)
				{
					failure = "the resolved volley exceeds the object limit";
					admitted = false;
					break;
				}

				if (!m_CombatObjectRuntime.Stage_BossCombatObject(
						transaction,
						*owner,
						&target,
						definition,
						&volley,
						*catalog,
						trigger.iCountPerPlayer,
						serverTick,
						failure))
				{
					admitted = false;
					break;
				}
			}

			if (admitted && transaction.Objects.empty())
			{
				// 아레나에 플레이어가 없으면 보스가 선 바닥에서 저작된 대인 일제 공격을
				// 생성한다. 이렇게 생성한 객체는 이후 플레이어나 보스의 이동을 따라가지 않는다.
				SERVER_COMBAT_OBJECT_LOCKED_TARGET fallback{};
				fallback.fPositionX = owner->fPositionX;
				fallback.fPositionY = owner->fPositionY;
				fallback.fPositionZ = owner->fPositionZ;
				admitted = m_CombatObjectRuntime.Stage_BossCombatObject(
					transaction,
					*owner,
					&fallback,
					definition,
					&volley,
					*catalog,
					trigger.iCountPerPlayer,
					serverTick,
					failure);
			}

			for (const auto& origin : arenaOrigins)
			{
				if (!admitted)
				{
					break;
				}

				if (!m_CombatObjectRuntime.Stage_BossCombatObject(
						transaction,
						*owner,
						&origin,
						definition,
						nullptr,
						*catalog,
						1u,
						serverTick,
						failure))
				{
					admitted = false;
					break;
				}
			}

			// 계획한 방사형 배치의 실제 자세를 검사한 뒤, 생성과 재접속 표본 모두 같은 바닥 높이를 쓰도록 저장한다.
			for (size_t index = 0u; admitted && index < transaction.Objects.size(); ++index)
			{
				auto& object = transaction.Objects[index];
				auto& pose = object.LiveState.CurrentPose;
				SERVER_NAV_POINT ground{};

				if (!m_ServerNavigation.Is_PointWalkableExact(pose.fPositionX, pose.fPositionZ) ||
					!m_ServerNavigation.Sample_Position(pose.fPositionX, pose.fPositionZ, ground) ||
					!std::isfinite(ground.y))
				{
					failure = "a staged point is outside navigable ground";
					admitted = false;
					break;
				}

				pose.fPositionY = ground.y;
				object.LiveState.PreviousPose = pose;
				transaction.Spawned[index].fPositionY = ground.y;
			}

			if (!admitted)
			{
				m_strStatus = "Albion volley preserved existing objects: " + failure;
				continue;
			}

			if (!transaction.Objects.empty() && !m_CombatObjectRuntime.Commit(std::move(transaction)))
			{
				m_strStatus = "Albion volley preserved existing objects: transaction revision changed";
			}

			continue;
		}

		const CGameplayCatalog* catalog = Resolve_KoukuProductCatalog();
		const CGameplayCatalog* baseCatalog = m_GameplayCatalog.Resolve(owner->PinnedDefinitionRevision);
		string status;
		const BOSS_PATTERN_DEFINITION* clonePattern =
			nullptr == catalog
				? nullptr
				: CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, trigger.strClonePatternId, status);

		if (nullptr == clonePattern || nullptr == baseCatalog || trigger.ClockHours.size() != 3u ||
			std::find(
				clonePattern->TestBossArchetypeIds.begin(),
				clonePattern->TestBossArchetypeIds.end(),
				owner->strArchetypeId) == clonePattern->TestBossArchetypeIds.end())
		{
			m_strStatus = "KoukuSaydon teleport preserved the boss: clone pattern/body is unavailable: " + status;
			continue;
		}

		// 진짜 세이튼의 저작 위치를 원의 기준점으로 삼고 가짜 세 배우의 상대 시계 방향을 계산
		const float dx = trigger.fTeleportX - owner->fSpawnPositionX;
		const float dz = trigger.fTeleportZ - owner->fSpawnPositionZ;
		const float radius = std::sqrt(dx * dx + dz * dz);

		if (!std::isfinite(radius) || radius <= 0.01f ||
			(m_ServerNavigation.Is_Loaded() &&
			 !m_ServerNavigation.Is_PointWalkableExact(trigger.fTeleportX, trigger.fTeleportZ)))
		{
			m_strStatus = "KoukuSaydon teleport preserved the boss: target is not walkable";
			continue;
		}

		const float anchor = std::atan2(dx, dz);

		// Logic이 소유한 네 후보 좌표를 먼저 고정한다. slot 0은 기존 진짜 위치이며 clockHours는 절대 재정렬하지 않는다.
		array<array<float, 3u>, 4u> candidates{};
		candidates[0] = {trigger.fTeleportX, trigger.fTeleportY, trigger.fTeleportZ};

		for (size_t index = 0u; index < trigger.ClockHours.size(); ++index)
		{
			const float angle = anchor + static_cast<float>(trigger.ClockHours[index] - 1u) * 0.52359877559829887f;
			candidates[index + 1u] = {
				owner->fSpawnPositionX + std::sin(angle) * radius,
				trigger.fTeleportY,
				owner->fSpawnPositionZ + std::cos(angle) * radius};
		}

		size_t realSlot = 0u;

		if (trigger.bRandomRealSlot)
		{
			// 방의 실행 identity로 한 번 고르는 난수다. 지연 처리 tick이나 재시도 횟수를 섞지 않아 같은 실행의 선택은 유지한다.
			uint64_t seed = 14695981039346656037ull;

			Mix_TriggerSeed(seed, owner->iNetEntityId);
			Mix_TriggerSeed(seed, owner->iPatternSequence);
			Mix_TriggerSeed(seed, owner->iPatternStartTick);

			for (const unsigned char value : trigger.strTriggerId)
			{
				seed ^= value;
				seed *= 1099511628211ull;
			}

			seed ^= seed >> 30u;
			seed *= 0xbf58476d1ce4e5b9ull;
			seed ^= seed >> 27u;
			seed *= 0x94d049bb133111ebull;
			seed ^= seed >> 31u;
			realSlot = static_cast<size_t>(seed & 3u);
		}

		vector<SERVER_WORLD_ENTITY> clones;
		NET_ENTITY_ID nextId = m_iNextNetEntityId;
		bool admitted = true;

		for (size_t slot = 0u; slot < candidates.size(); ++slot)
		{
			if (slot == realSlot)
			{
				continue;
			}

			const uint32_t hour = slot == 0u ? 1u : trigger.ClockHours[slot - 1u];
			WORLD_BOOTSTRAP_PLACEMENT placement{};
			placement.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
			placement.strPlacementId =
				owner->strPlacementId + ".gaze." + std::to_string(owner->iPatternSequence) + "." + std::to_string(hour);
			placement.strArchetypeId = owner->strArchetypeId;
			placement.strEncounterId = owner->strEncounterId;
			placement.fPositionX = candidates[slot][0];
			placement.fPositionY = candidates[slot][1];
			placement.fPositionZ = candidates[slot][2];
			placement.fYawDegrees = std::atan2(
										owner->fSpawnPositionX - placement.fPositionX,
										owner->fSpawnPositionZ - placement.fPositionZ) *
										57.29577951308232f +
									trigger.fFaceCenterYawOffsetDegrees;
			SERVER_WORLD_ENTITY clone{};

			if (INVALID_NET_ENTITY_ID == nextId ||
				(m_ServerNavigation.Is_Loaded() &&
				 !m_ServerNavigation.Is_PointWalkableExact(placement.fPositionX, placement.fPositionZ)) ||
				!Build_WorldEntity(placement, nextId, clone, baseCatalog, owner->iNetEntityId, owner->iPatternSequence))
			{
				admitted = false;
				break;
			}

			// 정적 배치는 진입 검사에서 셀 중심으로 투영된다. 여기서는 검사에 통과한 원형 영역의 정확한 위치와 크기를 보존한다.
			clone.fPositionX = clone.fSpawnPositionX = placement.fPositionX;
			clone.fPositionY = clone.fSpawnPositionY = placement.fPositionY;
			clone.fPositionZ = clone.fSpawnPositionZ = placement.fPositionZ;
			clone.fYawDegrees = placement.fYawDegrees;
			clone.bKoukuGazeClone = true;
			clone.iKoukuCloneOwnerSequence = owner->iPatternSequence;
			clone.iKoukuCloneEndTick = CKoukuSaydonLogicRuntime::Add_Ticks(
				serverTick,
				CKoukuSaydonLogicRuntime::Ticks_FromMs(trigger.iDurationMs));
			clone.PinnedDefinitionRevision = owner->PinnedDefinitionRevision;

			if (!m_KoukuSaydonBrain
					 .Begin_Pattern(clone, *clonePattern, owner->PinnedDefinitionRevision, serverTick, status))
			{
				admitted = false;
				break;
			}

			vector<uint8_t> payload;

			if (!Build_WorldEntitySpawnedPayload(clone, payload))
			{
				admitted = false;
				break;
			}

			clones.push_back(std::move(clone));
			++nextId;
		}

		if (m_ServerNavigation.Is_Loaded() &&
			!m_ServerNavigation.Is_PointWalkableExact(candidates[realSlot][0], candidates[realSlot][2]))
		{
			admitted = false;
		}

		if (!admitted || clones.size() != 3u)
		{
			m_strStatus = "KoukuSaydon teleport preserved all actors: clone admission failed: " + status;
			continue;
		}

		const auto ownerIndex = static_cast<size_t>(std::distance(m_WorldEntities.begin(), liveOwner));

		m_WorldEntities.reserve(m_WorldEntities.size() + clones.size());
		auto& committedOwner = detached ? *owner : m_WorldEntities[ownerIndex];
		// reserve 뒤 다시 찾은 본체에 저작 위치를 적용하고 준비된 세 분신을 추가
		committedOwner.fPositionX = candidates[realSlot][0];
		committedOwner.fPositionY = candidates[realSlot][1];
		committedOwner.fPositionZ = candidates[realSlot][2];
		committedOwner.fYawDegrees =
			(realSlot == 0u ? std::atan2(-dx, -dz)
							: std::atan2(
								  committedOwner.fSpawnPositionX - committedOwner.fPositionX,
								  committedOwner.fSpawnPositionZ - committedOwner.fPositionZ)) *
				57.29577951308232f +
			trigger.fFaceCenterYawOffsetDegrees;

		for (auto& clone : clones)
		{
			m_WorldEntities.push_back(std::move(clone));
			Broadcast_WorldEntitySpawned(m_WorldEntities.back());
		}

		m_iNextNetEntityId = nextId;
		m_strStatus = "KoukuSaydon real boss teleported; three inward-facing clones started";
	}

	m_PendingKoukuMechanicTriggers.clear();
	Commit_KoukuMarioEntries();
}

// 소환 배우와 교차 방향 배우 갱신이 호출한다. 배우가 소유한 접촉 ledger를 준비해 실제 actor 위치로 Logic을 평가한다.
// 정의는 pinned catalog에서 차용하고 ledger는 actor에 남긴다. 일반 본체의 test ledger와 합치지 않는다.
// 호출 · CGameRoom::Update_KoukuGazeClones, CGameRoom::Update_KoukuPatternPose(GameRoom_KoukuSimulation.cpp)
void CGameRoom::Update_KoukuActorContacts(
	SERVER_WORLD_ENTITY& actor,
	const BOSS_PATTERN_DEFINITION& pattern,
	const CGameplayCatalog& product,
	const uint32_t serverTick)
{
	// 판단 1. 판정 창과 기믹 트리거가 모두 없는 패턴은 검사할 플레이어 접촉이 없다. 해당 배우의 위치만으로 별도 기믹을 발생시키지 않는다.
	if (pattern.LogicWindows.empty() && pattern.MechanicTriggers.empty())
	{
		return;
	}

	const auto* base = m_GameplayCatalog.Resolve(actor.PinnedDefinitionRevision);

	if (!base)
	{
		return;
	}

	if (!actor.KoukuContactLedger)
	{
		actor.KoukuContactLedger = std::make_shared<KOUKUSAYDON_LOGIC_LEDGER>();
		CKoukuSaydonLogicRuntime::Build(pattern, actor, actor.iPatternStartTick, *actor.KoukuContactLedger);
	}

	// 루트 모션으로 이 몸체의 위치는 이미 확정됐다. 보스 기준 접촉을 검사할 때에는 이
	// 액터만 자신의 표적을 향하게 하고 같은 소환으로 생긴 다른 액터의 yaw는 유지한다.
	Update_KoukuPlayerTargets(actor, pattern, *actor.KoukuContactLedger, *base, serverTick);
	KOUKUSAYDON_LOGIC_OUTPUT output;
	// 소환된 자식은 자기 방향 전환과 접촉 피해만 확정할 수 있다. 방 전환, 후속
	// 패턴, WORLD 변경, 플레이어 소유권 변경은 제출할 수 없다.
	CKoukuSaydonLogicRuntime::Update(
		actor,
		pattern,
		*actor.KoukuContactLedger,
		m_Players,
		*base,
		product.Find_KoukuMadnessPolicy(actor.strEncounterId),
		serverTick,
		m_TickDamageEvents,
		output,
		&m_ServerNavigation,
		&m_ServerCollisionSystem);
}

// 월드 본체 순회 전에 호출한다. owner 실행과 수명이 유효한 분신의 애니메이션·root motion·접촉을 진행한다.
// 유효하지 않거나 재생이 실패한 분신은 기존 despawn 알림 뒤 현재 iterator로 제거해 다음 actor를 안전하게 계속한다.
// 호출 · CGameRoom::Update_WorldEntities(GameRoom_BossSimulation.cpp)
void CGameRoom::Update_KoukuGazeClones(const uint32_t serverTick)
{
	// 판단 1. 분신이 사라질 때 월드 배열에서도 행이 지워진다. 지운 뒤의 iterator로 계속해 다음 분신의 수명이나 충돌 검사를 건너뛰지 않는다.
	for (auto clone = m_WorldEntities.begin(); clone != m_WorldEntities.end();)
	{
		if (!clone->bKoukuGazeClone)
		{
			++clone;
			continue;
		}

		const auto* owner = Find_KoukuOccurrenceOwner(clone->iOwnerBossNetEntityId, clone->iKoukuCloneOwnerSequence);
		bool live = owner != nullptr && owner->iCurrentHp > 0u &&
					!CKoukuSaydonLogicRuntime::Has_ReachedTick(serverTick, clone->iKoukuCloneEndTick);
		const auto* catalog = Resolve_KoukuProductCatalog();

		// 판단 1-1. 분신이 살아 있고 고정한 패턴 정의를 찾을 때만 해당 패턴을 갱신한다. 원본 보스와 소환 분신이 동일한 동작 자료를 가졌다고 가정하지 않는다.
		if (live && nullptr != catalog && !clone->strPatternId.empty())
		{
			string status;

			// 판단 1-1-1. 소환 분신은 애니메이션 전용으로 허용된 패턴을 찾아야 한다. 일반 보스 패턴에 붙는 별도 전투 기믹까지 함께 발동하지 않는다.
			if (clone->bKoukuSummonClone)
			{
				const auto* pattern =
					CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, clone->strPatternId, status);

				live = pattern && CKoukuSaydonBrain::Apply_StageRootMotion(
									  *clone,
									  *pattern,
									  serverTick,
									  m_ServerNavigation,
									  m_ServerCollisionSystem,
									  status);

				if (live)
				{
					Update_KoukuActorContacts(*clone, *pattern, *catalog, serverTick);
				}
			}

			// 판단 1-1-2. 단계 준비가 끝난 살아 있는 분신만 Brain을 진행한다. 갱신 결과에 따라 계속 재생할 분신과 끝났거나 실패한 분신을 나눈다.
			if (live)
			{
				const auto result = m_KoukuSaydonBrain.Update(*clone, *catalog, serverTick, status);
				live = KOUKUSAYDON_BRAIN_UPDATE_RESULT::ABORTED_INVALID_DEFINITION != result &&
					   KOUKUSAYDON_BRAIN_UPDATE_RESULT::ABORTED_BOSS_DEAD != result;

				if (live && clone->bKoukuSummonClone && !clone->strPatternId.empty())
				{
					const auto* pattern =
						CKoukuSaydonBrain::Find_AnimationOnlyPattern(*catalog, clone->strPatternId, status);

					live = pattern && Update_KoukuSummonTriggers(*clone, *pattern, serverTick);

					if (!live && status.empty())
					{
						status = m_strStatus;
					}
				}
			}

			if (!live)
			{
				m_strStatus = "KoukuSaydon clone playback failed: " + status;
			}
		}

		if (live)
		{
			++clone;
			continue;
		}

		Broadcast_WorldEntityDespawned(clone->iNetEntityId);
		clone = m_WorldEntities.erase(clone);
	}
}

void CGameRoom::Order_AlbionTriggers(vector<size_t>& entries, const BOSS_PATTERN_DEFINITION& pattern)
{
	using ENTRY = pair<pair<uint32_t, bool>, size_t>;
	vector<ENTRY> ordered;
	ordered.reserve(entries.size());

	for (const auto& item : entries)
	{
		ordered.emplace_back(
			pair{
				pattern.MechanicTriggers[item].iStartMs,
				pattern.MechanicTriggers[item].eAirbornePhase != ALBION_AIRBORNE_PHASE::JUMP},
			item);
	}

	std::ranges::stable_sort(ordered, std::less{}, &ENTRY::first);

	for (size_t index = 0; index < entries.size(); ++index)
	{
		entries[index] = ordered[index].second;
	}
}

// 소환 생성·분신 갱신이 호출한다. 시작 시각에 도달한 미실행 trigger를 정렬하고 성공한 항목만 실행 목록에 기록한다.
// clone의 시작 목록이 중복 실행을 막으며, 실패는 false로 상위 소환/수명 처리에 전달한다.
// 호출 · CGameRoom::Commit_KoukuMechanicTriggers, CGameRoom::Update_KoukuGazeClones
bool CGameRoom::Update_KoukuSummonTriggers(
	SERVER_WORLD_ENTITY& clone, const BOSS_PATTERN_DEFINITION& pattern, const uint32_t serverTick)
{
	using Clock = CKoukuSaydonLogicRuntime;
	vector<size_t> due;

	for (size_t index = 0u; index < pattern.MechanicTriggers.size(); ++index)
	{
		const auto& trigger = pattern.MechanicTriggers[index];

		// 판단 1. 액터의 판정 기록에서 방향 전환 트리거를 먼저 적용한 뒤 접촉 창을 검사한다.
		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TRACK_TARGET && trigger.iDurationMs > 0u &&
			trigger.iDurationMs <= 34u && trigger.fFollowSpeedScale == 0.f)
		{
			continue;
		}

		if (std::find(clone.KoukuSummonStartedTriggers.begin(), clone.KoukuSummonStartedTriggers.end(), index) ==
				clone.KoukuSummonStartedTriggers.end() &&
			Clock::Has_ReachedTick(
				serverTick,
				Clock::Add_Ticks(clone.iPatternStartTick, Clock::Ticks_FromMs(trigger.iStartMs))))
		{
			due.push_back(index);
		}
	}

	Order_AlbionTriggers(due, pattern);

	for (const auto index : due)
	{
		const auto& trigger = pattern.MechanicTriggers[index];

		if (trigger.eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::ALBION_AIRBORNE ||
			(trigger.eAirbornePhase != ALBION_AIRBORNE_PHASE::JUMP &&
			 trigger.eAirbornePhase != ALBION_AIRBORNE_PHASE::SLAM) ||
			!Commit_KoukuAlbionAirborne(clone, pattern, trigger, serverTick))
		{
			return false;
		}

		clone.KoukuSummonStartedTriggers.push_back(index);
	}

	return true;
}

NS_END
