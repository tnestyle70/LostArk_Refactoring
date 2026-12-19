#include "GameRoom.h"
#include "Server_Defines.h"
#include "GameRoom_Internal.h"
#include "ClientSession.h"
#include "MonsterBrain.h"
#include "ServerCombatHitRuntime.h"
#include "Gameplay/WorldCollisionContract.h"

NS_BEGIN(LostArk::Server)

//개체 하나의 갱신 분기. true는 이 개체 처리 완료·건너뜀, false는 룸 갱신 중단이다.
//m_WorldEntities의 소유권과 순서는 호출자가 유지하며 이 함수는 원소를 추가·삭제하지 않는다.
// 호출 · CGameRoom::Update_WorldEntities(GameRoom_BossSimulation.cpp)
bool CGameRoom::Update_WorldEntity(
	SERVER_WORLD_ENTITY& entity, const float fixedDeltaSeconds, const uint32_t updateTick)
{
	CServerBuffRuntime::Expire(entity.ActiveBuffs, updateTick);

	if (entity.bKoukuGazeClone || entity.eKind == WORLD_BOOTSTRAP_KIND::WORLD_OBJECT)
	{
		return true;
	}

	// 판단 1. 미로 표적은 카드 병사와 같은 모델과 프로필을 쓰지만 이동과 접촉 판정은 미로가 관리한다.
	if (m_KoukuCardMaze.Board.Is_Target(entity.iNetEntityId))
	{
		return true;
	}

	if (entity.isEstherSummon)
	{
		/* 클립에 등장과 퇴장이 모두 들어 있다. 방은 타격 시계만
		진행하고 아래 정리 단계에서 종료 즉시 엔티티를 제거한다. */
		entity.fActionElapsedSeconds += fixedDeltaSeconds;
		Apply_EstherStrikeHits(entity, updateTick);
		return true;
	}

	if (SERVER_DEPENDENT_BOSS_ROLE::PORTAL_RUNNER == entity.eDependentBossRole)
	{
		/* 이 종속 액터의 월드 변환과 수명은 전용 스케줄러가 관리한다.
		일반 보스의 표적 선택·내비게이션·전투에는 참여시키지 않는다. */
		return true;
	}

	// 판단 2. NPC는 원래의 배치와 행동 정의를 찾아 갱신한다. 일반 몬스터의 추적·교전 Brain을 적용해 상호작용용 캐릭터가 공격 대상으로 움직이지 않게 한다.
	if (entity.eKind == WORLD_BOOTSTRAP_KIND::NPC)
	{
		const WORLD_BOOTSTRAP_PLACEMENT* placement = Find_Placement(entity.strPlacementId);

		if (nullptr == placement)
		{
			m_strStatus = "NPC runtime placement disappeared: " + entity.strPlacementId;
			Mark_RuntimeFailure("world-update.npc-placement");
			return false;
		}

		if (!placement->bHasNpcBehavior)
		{
			return true;
		}

		const SERVER_WORLD_ENTITY* lookTarget = nullptr;

		if (!placement->NpcBehavior.strLookTargetPlacementId.empty())
		{
			const auto target = std::ranges::find(
				m_WorldEntities,
				placement->NpcBehavior.strLookTargetPlacementId,
				&SERVER_WORLD_ENTITY::strPlacementId);

			if (target != m_WorldEntities.end())
			{
				lookTarget = &*target;
			}
		}

		if (!m_NpcBehaviorRuntime.Update(
				*placement,
				lookTarget,
				m_ServerNavigation,
				m_ServerCollisionSystem,
				fixedDeltaSeconds,
				updateTick,
				entity,
				m_strStatus))
		{
			Mark_RuntimeFailure("world-update.npc-behavior");
			return false;
		}

		if (!m_ServerCollisionSystem.Update_BlockingBody(
				entity.iNetEntityId,
				entity.fPositionX,
				entity.fPositionY + LostArk::Shared::WorldCollision::PLAYER_CENTER_OFFSET_Y,
				entity.fPositionZ))
		{
			m_strStatus = "NPC blocking body disappeared: " + entity.strPlacementId;
			Mark_RuntimeFailure("world-update.npc-blocking-body");
			return false;
		}

		return true;
	}

	if (entity.eKind == WORLD_BOOTSTRAP_KIND::BOSS && m_ServerNavigation.Is_Loaded())
	{
		return Update_BossWorldEntity(entity, fixedDeltaSeconds, updateTick);
	}

	if (entity.eKind == WORLD_BOOTSTRAP_KIND::MONSTER && m_ServerNavigation.Is_Loaded())
	{
		if (CMonsterBrain::Advance_Knockback(entity, m_ServerNavigation, m_ServerCollisionSystem, fixedDeltaSeconds))
		{
			(void)m_ServerCollisionSystem.Update_BlockingBody(
				entity.iNetEntityId,
				entity.fPositionX,
				entity.fPositionY + entity.fCollisionRadius,
				entity.fPositionZ);
			return true;
		}

		m_MonsterBrain.Update(
			entity,
			m_Players,
			m_GameplayCatalog,
			m_ServerNavigation,
			m_ServerCollisionSystem,
			fixedDeltaSeconds,
			updateTick,
			m_TickDamageEvents);
		/* 고정된 벡터 순서로 처리한다. 뒤쪽 엔티티의 충돌은 같은 고정
		틱에서 먼저 승인한 앞쪽 엔티티의 위치를 사용한다. */
		(void)m_ServerCollisionSystem.Update_BlockingBody(
			entity.iNetEntityId,
			entity.fPositionX,
			entity.fPositionY + entity.fCollisionRadius,
			entity.fPositionZ);
	}

	return true;
}

// Update_WorldEntities가 사망한 본체를 제거하기 전에 호출한다.
void CGameRoom::Grant_ValtanRaidClearRewards()
{
	for (SERVER_WORLD_ENTITY& entity : m_WorldEntities)
	{
		if (!Is_UnrewardedValtanMainBossDeath(entity))
		{
			continue;
		}

		// 사망 상태가 다음 틱까지 남아도 같은 본체의 보상을 다시 지급하지 않는다.
		entity.bLootGranted = true;
		m_bValtanRaidCleared = true;

		Settle_ValtanRaidMvp(entity);
		Grant_ValtanItemsAndSendInventory();
	}
}

// 직업 선택에서 소환한 발탄과 본체에 종속된 유령도 BOSS이므로 월드와 배치까지 확인한다.
bool CGameRoom::Is_UnrewardedValtanMainBossDeath(const SERVER_WORLD_ENTITY& entity) const
{
	return LostArk::Shared::WORLD_ID::VALTAN_ARENA == m_eWorldId && WORLD_BOOTSTRAP_KIND::BOSS == entity.eKind &&
		   LostArk::Shared::INVALID_NET_ENTITY_ID == entity.iOwnerBossNetEntityId &&
		   "BOSS_VALTAN" == entity.strArchetypeId && "boss.valtan.center" == entity.strPlacementId &&
		   SERVER_ENTITY_ACTION::DEAD == entity.eAction && !entity.bLootGranted;
}

// 발탄은 단일 관문이므로 이번 본체의 전투 기록만 합산해 1관문 결과를 보낸다.
void CGameRoom::Settle_ValtanRaidMvp(SERVER_WORLD_ENTITY& entity)
{
	m_GateMvpLedger.clear();
	Merge_MvpLedger(entity);
	Broadcast_RaidMvpResult(1u);
}

// 직업별 보상을 먼저 반영한다. 변경된 인벤토리를 보내지 못한 세션만 종료를 요청한다.
void CGameRoom::Grant_ValtanItemsAndSendInventory()
{
	for (const auto& [sessionId, playerId] : m_PlayerIdBySessionId)
	{
		const auto playerIter = m_Players.find(playerId);

		if (playerIter == m_Players.end())
		{
			continue;
		}

		for (const string& itemId : m_ValtanClearRewards.Get_ItemIds(playerIter->second.eCharacterClass))
		{
			(void)Grant_Item(playerIter->second, itemId, 1u);
		}

		const shared_ptr<CClientSession> session = Find_Session(sessionId);

		// 판단 1. 직업별 보상을 반영한 후 새 인벤토리를 보내지 못하면 그 연결에 종료를 요청한다. 한 세션에서 생긴 전송 실패로 다른 참가자의 보상 순회를 끝내지 않는다.
		if (nullptr != session && !Send_InventorySnapshot(session, 0u, playerIter->second))
		{
			session->Request_Close();
		}
	}
}

//종료 개체의 부착·공격 객체·복제를 정리한 뒤 vector에서 제거
//lifecycle 송신 실패는 현재 원소를 지우지 않고 기존 룸 실패 정책으로 중단한다.
// 호출 · CGameRoom::Update_WorldEntities(GameRoom_BossSimulation.cpp)
bool CGameRoom::Despawn_FinishedWorldEntities(const uint32_t updateTick)
{
	for (auto iter = m_WorldEntities.begin(); iter != m_WorldEntities.end();)
	{
		const bool shouldDespawn =
			(WORLD_BOOTSTRAP_KIND::BOSS == iter->eKind &&
			 (0u == iter->iCurrentHp || SERVER_ENTITY_ACTION::DEAD == iter->eAction)) ||
			(WORLD_BOOTSTRAP_KIND::MONSTER == iter->eKind && SERVER_ENTITY_ACTION::DEAD == iter->eAction &&
			 iter->fActionElapsedSeconds * 1000.f >= static_cast<float>(iter->iDeadDespawnMs)) ||
			(iter->isEstherSummon && iter->fActionElapsedSeconds * 1000.f >= static_cast<float>(iter->iEstherStrikeMs));

		if (!shouldDespawn)
		{
			++iter;
			continue;
		}

		if (WORLD_BOOTSTRAP_KIND::BOSS == iter->eKind)
		{
			/* 관문 클리어를 판정하기 전에 보스의 보상 기록을 방으로 넘긴다. */
			// 판단 1. 사라지는 보스가 관문 배치에 속하면 일반 개체 소멸 외에 관문 진행 기록도 갱신해야 한다. 소멸 전에 배치 ID로 관문 여부를 찾는다.
			if (Gate_IndexOfPlacement(iter->strPlacementId) >= 0)
			{
				Merge_MvpLedger(*iter);
			}

			Notify_KoukuRaidBossDeath(*iter, updateTick);

			if (LostArk::Shared::WORLD_ID::VALTAN_ARENA == m_eWorldId && "ENCOUNTER_VALTAN" == iter->strEncounterId &&
				"BOSS_VALTAN" == iter->strArchetypeId)
			{
				GameRoomDetail::Clear_ValtanGhostRelocationState(*iter);
			}

			(void)Release_PlayerAttachments(iter->iNetEntityId, 0.f, 0u, false, 0u, updateTick);
		}

		m_CombatObjectRuntime.Cancel_Source(iter->iNetEntityId);

		if (!Broadcast_CombatObjectLifecycle())
		{
			Mark_RuntimeFailure("world-update.dead-entity-combat-object-lifecycle");
			return false;
		}

		Broadcast_WorldEntityDespawned(
			iter->iNetEntityId,
			WORLD_BOOTSTRAP_KIND::BOSS == iter->eKind ? LostArk::Shared::WORLD_ENTITY_DESPAWN_REASON::DEAD
													  : LostArk::Shared::WORLD_ENTITY_DESPAWN_REASON::REMOVED);

		/* 해당 관문의 마지막 주 보스가 사망하면 그 관문을 완료한다. */
		if (WORLD_BOOTSTRAP_KIND::BOSS == iter->eKind)
		{
			Notify_GateBossDeath(*iter);
		}

		iter = m_WorldEntities.erase(iter);
	}

	return true;
}

NS_END
