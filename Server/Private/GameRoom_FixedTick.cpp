// 쿠크 몸체와 발판은 이동 전, Boss Logic 전후에 다시 평가한다. 공통 전투 단계 사이의 순서는 방이 소유한다.
#include "GameRoom.h"
#include "Shared_Macros.h"
#include "GameRoom_Internal.h"

NS_BEGIN(LostArk::Server)

// 보행면, 플레이어, 전투, 트리거, 월드와 레이드 순서로 진행한다. 발판이나 레이드 실패 시 후속 복제 단계를 건너뛴다.
// fixedDeltaSeconds는 이동·재사용 대기시간 등에 누적하는 초 단위 간격이고, updateTick은 이번 판정과 복제가 공유할 서버 틱 번호다.
// 호출 · CGameRoom::Tick(GameRoom.cpp)
bool CGameRoom::Simulate_FixedTick(const float fFixedDeltaSeconds, const uint32_t iUpdateTick, TICK_WORK& Work)
{
	if (!Update_SupportBeforePlayers(iUpdateTick))
	{
		return false;
	}

	Update_PlayersAndCombatObjects(fFixedDeltaSeconds, iUpdateTick);
	Update_TriggersAndTransfers(iUpdateTick, Work);
	Update_SpawnGroupsAndEsther(fFixedDeltaSeconds);

	if (!Update_BossesAndSupport(fFixedDeltaSeconds, iUpdateTick))
	{
		return false;
	}

	Update_GrabbedPlayers(iUpdateTick);

	return true;
}

// 플레이어 이동에 앞서 이번 틱의 보행면과 차단물을 확정한다. 카드 미로 참가자의 이동 전 XZ는 같은 틱의 미로 판정을 위해 보관한다.
// 호출 · CGameRoom::Simulate_FixedTick
bool CGameRoom::Update_SupportBeforePlayers(const uint32_t iUpdateTick)
{
	// 판단 1. 보행 조회 전에 쿠크 첫 패턴 상태·WORLD 몸체·발판을 준비해 이번 tick의 지면을 반영한다.
	if (m_eWorldId == LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA)
	{
		Prepare_KoukuTestTick(iUpdateTick);
		Update_KoukuWorldBodies(iUpdateTick);

		if (!Refresh_KoukuSupportSurfaces(iUpdateTick))
		{
			return false;
		}
	}

	Refresh_PlayerBlockingBodies();

	if (m_eWorldId != LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA)
	{
		return true;
	}

	for (const auto& [iId, Player] : m_Players)
	{
		if (Player.eCardMazeRole != LostArk::Shared::CARD_MAZE_ROLE::NONE)
		{
			m_KoukuCardMaze.PreviousPositions[iId] = {Player.fPositionX, Player.fPositionZ};
		}
	}

	return true;
}

// 보행면이 확정된 뒤 fixedDeltaSeconds만큼 플레이어와 전투 오브젝트를 진행한다. updateTick에 발생한 피해는 m_TickDamageEvents에 누적한다.
// 호출 · CGameRoom::Simulate_FixedTick
void CGameRoom::Update_PlayersAndCombatObjects(const float fFixedDeltaSeconds, const uint32_t iUpdateTick)
{
	// 경기/안내/상호작용을 먼저 갱신하고 player 이동·발사체·미니게임을 처리한다. 마지막 combat-object 갱신이 피해 목록을 누적한다.
	Update_MaharakaWaterpangMatch(iUpdateTick);
	Update_ColosseumMatch(iUpdateTick);
	Update_Guides(fFixedDeltaSeconds);
	Update_Colosseum(fFixedDeltaSeconds);
	Update_WorldPickups(iUpdateTick, false);
	Update_Players(fFixedDeltaSeconds);
	Update_MaharakaWaterGunShots(iUpdateTick);

	if (m_eWorldId == LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA)
	{
		Update_KoukuCardRainSoldiers(iUpdateTick);
		Update_CardMaze(iUpdateTick);
		Update_KoukuBingo(iUpdateTick);
	}

	m_CombatObjectRuntime
		.Update(m_Players, m_WorldEntities, m_GameplayCatalog, fFixedDeltaSeconds, iUpdateTick, m_TickDamageEvents);
}

// work는 Tick의 지역 저장소다. 진입 판정으로 생긴 안내 신호는 전송하고, 유효한 세션의 전환 요청은 다음 처리까지 방의 대기열에 옮긴다.
// 호출 · CGameRoom::Simulate_FixedTick
void CGameRoom::Update_TriggersAndTransfers(const uint32_t iUpdateTick, TICK_WORK& Work)
{
	// trigger 평가의 전환/안내 결과는 지역 목록에 받는다. 발탄 timeline 시험 중에는 일반 진입 trigger 평가를 생략한다.
	const bool bEvaluatePlayerTriggers = m_eWorldId != LostArk::Shared::WORLD_ID::VALTAN_ARENA ||
										 m_ValtanTimelineTest.ePhase == VALTAN_TIMELINE_TEST_PHASE::INACTIVE;

	if (bEvaluatePlayerTriggers)
	{
		m_ServerTriggerSystem.Evaluate_Entries(*this, m_Players, iUpdateTick, Work.Transfers, Work.PromptEdges);
	}

	for (auto& [iPlayerId, Player] : m_Players)
	{
		(void)iPlayerId;
		Update_MarioControlState(Player);
	}

	for (const SERVER_INTERACT_PROMPT_EDGE& Edge : Work.PromptEdges)
	{
		Send_InteractPrompt(Edge);
	}

	if (m_eWorldId == LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA)
	{
		Cleanup_EmptyMarioStages();
	}

	// 판단 1. 현재 룸 session이며 아직 같은 session의 요청이 대기하지 않는 경우만 전환 FIFO에 추가한다. ServerApp이 tick 뒤 목적지를 검증한다.
	for (SERVER_WORLD_TRANSFER_REQUEST& Transfer : Work.Transfers)
	{
		if (!m_PlayerIdBySessionId.contains(Transfer.iSessionId))
		{
			continue;
		}

		const bool bAlreadyStaged =
			(std::ranges::find(
				 m_PendingWorldTransfers,
				 Transfer.iSessionId,
				 &SERVER_WORLD_TRANSFER_REQUEST::iSessionId) != m_PendingWorldTransfers.end());

		if (!bAlreadyStaged)
		{
			m_PendingWorldTransfers.push_back(std::move(Transfer));
		}
	}
}

// fixedDeltaSeconds로 스폰 대기시간과 에스더 게이지 시계를 진행한다. 실제 개체 수와 생성 결과는 룸이 결정한다.
// 호출 · CGameRoom::Simulate_FixedTick
void CGameRoom::Update_SpawnGroupsAndEsther(const float fFixedDeltaSeconds)
{
	m_SpawnGroupRuntime.Update(*this, fFixedDeltaSeconds, m_SpawnGroupBootstrap);
	m_EstherSkillSystem.Update(fFixedDeltaSeconds, Count_HumanPlayers() != 0u);
}

// 보스 갱신 전후에 월드 몸체를 다시 평가한다. 발판 갱신 실패 또는 룸 준비 해제 시 false로 이번 틱의 부착 보정과 복제를 중단한다.
// 호출 · CGameRoom::Simulate_FixedTick
bool CGameRoom::Update_BossesAndSupport(const float fFixedDeltaSeconds, const uint32_t iUpdateTick)
{
	// Player/Esther 처리로 이번 tick의 WORLD 몸체가 파괴됐을 수 있으므로 boss Logic 전에 다시 정리한다.
	// 파괴된 소유자의 접촉 판정이 이후 boss 피해/광기 처리에 남지 않게 하는 갱신 순서다.
	const bool bKoukuArena = m_eWorldId == LostArk::Shared::WORLD_ID::KOUKUSAYDON_ARENA;

	if (bKoukuArena)
	{
		Update_KoukuWorldBodies(iUpdateTick);
	}

	Update_WorldEntities(fFixedDeltaSeconds);

	if (bKoukuArena)
	{
		Update_KoukuWorldBodies(iUpdateTick);

		// 판단 1. 보스가 이 단계에서 패턴을 마치면 같은 틱에 발판 높이를 확정한다.
		if (!Refresh_KoukuSupportSurfaces(iUpdateTick))
		{
			return false;
		}
	}

	// 다른 방에서도 잔여 변신과 슬롯을 정리하므로 플레이어 모드 수명은 계속 진행한다.
	Update_KoukuPlayerModes(iUpdateTick);

	if (bKoukuArena)
	{
		Update_KoukuRaid(iUpdateTick);
	}

	if (!m_isReady)
	{
		return false;
	}

	return true;
}

// 보스의 이번 틱 이동이 끝난 뒤 붙잡힌 플레이어만 최종 부착 위치에 맞춘다. 뒤이은 스냅샷이 보정된 위치를 읽는다.
// 호출 · CGameRoom::Simulate_FixedTick
void CGameRoom::Update_GrabbedPlayers(const uint32_t iUpdateTick)
{
	// 판단 1. 일반 player 갱신 뒤에 boss root motion이 확정되므로 GRABBED player의 부착 위치를 한 번 더 계산한다.
	// 반환값은 여기서 무시하며 이 재계산 이후의 값을 snapshot이 소비한다.
	for (auto& [iPlayerId, Player] : m_Players)
	{
		(void)iPlayerId;

		if (Player.eAction == LostArk::Shared::PLAYER_ACTION_STATE::GRABBED)
		{
			(void)Update_PlayerAttachment(Player, iUpdateTick);
		}
	}
}

NS_END
