// 방이 소유한 빙고판의 완성 줄·폭탄·망치를 갱신한다.
#include "KoukuSaydonLogicRuntime.h"
#include "Server_Defines.h"

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Activate_KoukuBingoBoard(GameRoom_KoukuPlayerCommands.cpp), CGameRoom::Handle_DebugBingoFill(GameRoom_KoukuPlayerCommands.cpp)
void CKoukuBingoRuntime::Fill(const uint32_t cellMask) noexcept
{
	m_iWhiteMask |= cellMask & KOUKU_BINGO_ALL_CELLS_MASK;
	Promote_Lines();
}

// 호출 · CGameRoom::Update_BombExplode(GameRoom_KoukuPlayerCommands.cpp)
void CKoukuBingoRuntime::Detonate(const uint32_t cellMask) noexcept
{
	/* 완성된 빙고를 보존하도록 빨간 칸을 먼저 영향 범위에서 제외한
	뒤, 현재 보드 상태로 나머지 칸의 변화를 결정한다. */
	const uint32_t affected = (cellMask & KOUKU_BINGO_ALL_CELLS_MASK) & ~m_iRedMask;

	m_iWhiteMask ^= affected;
	Promote_Lines();
}

// 검사 호출 · Run_ServerBingoContractTests(ServerGameplayContractTests_Bingo.cpp)
uint32_t CKoukuBingoRuntime::Count_CompletedRowsAndColumns() const noexcept
{
	uint32_t count = 0u;

	for (uint32_t line = 0u; line < LostArk::Shared::KOUKU_BINGO_SIDE * 2u; ++line)
	{
		const auto mask = LostArk::Shared::Kouku_BingoLineMask(line);

		if ((m_iRedMask & mask) == mask)
		{
			++count;
		}
	}

	return count;
}

// 호출 · CKoukuBingoRuntime::Consume_CompletedRowsAndColumns
uint32_t CKoukuBingoRuntime::Count_UnconsumedRowsAndColumns() const noexcept
{
	uint32_t count = 0u;

	for (uint32_t line = 0u; line < LostArk::Shared::KOUKU_BINGO_SIDE * 2u; ++line)
	{
		const auto mask = LostArk::Shared::Kouku_BingoLineMask(line);

		if (!(m_iConsumedLineMask & (1u << line)) && (m_iRedMask & mask) == mask)
		{
			++count;
		}
	}

	return count;
}

// 호출 · CGameRoom::Update_BombExplode(GameRoom_KoukuPlayerCommands.cpp)
bool CKoukuBingoRuntime::Consume_CompletedRowsAndColumns(const uint32_t count) noexcept
{
	// 판단 1. 완성되고 아직 소비하지 않은 행·열이 요청한 개수만큼 있어야 한다. 미리 수를 검사해 일부 줄만 소비한 뒤 실패하는 경우를 막는다.
	if (!count || Count_UnconsumedRowsAndColumns() < count)
	{
		return false;
	}

	auto remaining = count;

	for (uint32_t line = 0u; line < LostArk::Shared::KOUKU_BINGO_SIDE * 2u && remaining; ++line)
	{
		const auto bit = 1u << line;
		const auto mask = LostArk::Shared::Kouku_BingoLineMask(line);

		if (!(m_iConsumedLineMask & bit) && (m_iRedMask & mask) == mask)
		{
			m_iConsumedLineMask |= bit;
			--remaining;
		}
	}

	return true;
}

// 검사 호출 · Run_ServerBingoContractTests(ServerGameplayContractTests_Bingo.cpp)
bool CKoukuBingoRuntime::Is_Safe(const float x, const float z) const noexcept
{
	const int32_t cell = Kouku_BingoCellAt(x, z);

	if (!Is_KoukuBingoCell(cell))
	{
		return false;
	}

	return 0u != (m_iRedMask & (1u << cell));
}

// 호출 · CGameRoom::Handle_DebugBingoBomb(GameRoom_KoukuPlayerCommands.cpp), CGameRoom::Update_BombMaker(GameRoom_KoukuPlayerCommands.cpp)
bool CKoukuBingoRuntime::Start_Bomb(
	const LostArk::Shared::NET_ENTITY_ID carrier,
	const uint32_t detonateTick,
	const uint32_t markOrdinal,
	const uint32_t dropDelayMs,
	const uint32_t fuseMs) noexcept
{
	if (INVALID_NET_ENTITY_ID == carrier)
	{
		return false;
	}

	size_t freeSlot = m_Bombs.size();

	// 판단 1. 비어 있는 첫 폭탄 슬롯을 기억한 뒤에도 나머지를 확인한다. 같은 운반자가 이미 표시 단계에 있으면 앞에서 빈 슬롯을 찾았어도 새 폭탄을 배정하지 않는다.
	for (size_t slot = 0u; slot < m_Bombs.size(); ++slot)
	{
		const BOMB& bomb = m_Bombs[slot];

		if (BINGO_BOMB_PHASE::NONE == bomb.ePhase && !bomb.iPlantTick)
		{
			if (freeSlot == m_Bombs.size())
			{
				freeSlot = slot;
			}

			continue;
		}

		if (BINGO_BOMB_PHASE::MARKED == bomb.ePhase && bomb.iCarrierNetEntityId == carrier)
		{
			return false;
		}
	}

	if (freeSlot == m_Bombs.size())
	{
		return false;
	}

	BOMB& started = m_Bombs[freeSlot];
	started = {};
	started.ePhase = BINGO_BOMB_PHASE::MARKED;
	started.iCarrierNetEntityId = carrier;
	started.iDetonateTick = detonateTick;
	started.iMarkOrdinal = markOrdinal;
	started.iDropDelayMs = dropDelayMs;
	started.iFuseMs = fuseMs;

	return true;
}

// 호출 · CGameRoom::Plant_BingoBomb(GameRoom_KoukuPlayerCommands.cpp)
void CKoukuBingoRuntime::Plant_Bomb(const size_t slot, const float x, const float z, const uint32_t fuseTick) noexcept
{
	if (slot >= m_Bombs.size() || (BINGO_BOMB_PHASE::MARKED != m_Bombs[slot].ePhase && !m_Bombs[slot].iPlantTick))
	{
		return;
	}

	BOMB& bomb = m_Bombs[slot];
	bomb.ePhase = BINGO_BOMB_PHASE::PLANTED;
	bomb.iCarrierNetEntityId = INVALID_NET_ENTITY_ID;
	bomb.fPositionX = x;
	bomb.fPositionZ = z;
	bomb.iDetonateTick = fuseTick;
	bomb.iPlantTick = 0u;
}

// 호출 · CGameRoom::Update_BombCarry(GameRoom_KoukuPlayerCommands.cpp)
void CKoukuBingoRuntime::Queue_BombPlant(
	const size_t slot, const float x, const float z, const uint32_t plantTick) noexcept
{
	if (slot >= m_Bombs.size() || m_Bombs[slot].ePhase != BINGO_BOMB_PHASE::MARKED || !plantTick)
	{
		return;
	}

	auto& bomb = m_Bombs[slot];
	bomb.ePhase = BINGO_BOMB_PHASE::NONE;
	bomb.iCarrierNetEntityId = INVALID_NET_ENTITY_ID;
	bomb.fPositionX = x;
	bomb.fPositionZ = z;
	bomb.iPlantTick = plantTick;
	bomb.iDetonateTick = 0u;
}

// 호출 · CGameRoom::Update_BombCarry(GameRoom_KoukuPlayerCommands.cpp), CGameRoom::Update_BombExplode(GameRoom_KoukuPlayerCommands.cpp)
void CKoukuBingoRuntime::Clear_Bomb(const size_t slot) noexcept
{
	if (slot < m_Bombs.size())
	{
		m_Bombs[slot] = {};
	}
}

// 호출 · CGameRoom::Handle_DebugBingoHammer(GameRoom_KoukuPlayerCommands.cpp)
bool CKoukuBingoRuntime::Start_Hammer(const int32_t anchor, const uint32_t startTick, const uint32_t endTick) noexcept
{
	if (BINGO_HAMMER_PHASE::NONE != m_Hammer.ePhase || !Is_KoukuBingoHammerAnchor(anchor) || endTick <= startTick)
	{
		return false;
	}

	m_Hammer.iAnchor = anchor;
	m_Hammer.ePhase = BINGO_HAMMER_PHASE::RAISED;
	m_Hammer.iPhaseStartTick = startTick;
	m_Hammer.iPhaseEndTick = endTick;

	return true;
}

uint32_t CKoukuBingoRuntime::Ticks_For(const uint32_t milliseconds)
{
	return (milliseconds * 30u + 999u) / 1000u;
}

// 호출 · CGameRoom::Update_KoukuBingo(GameRoom_KoukuPlayerCommands.cpp)
bool CKoukuBingoRuntime::Advance_Hammer(const uint32_t tick) noexcept
{
	if (BINGO_HAMMER_PHASE::NONE == m_Hammer.ePhase)
	{
		return false;
	}

	// 판단 1. 현재 단계의 종료 틱 전이면 망치 상태를 유지한 채 진행 중이라고 반환한다. 종료 틱에 도달한 호출에서만 다음 움직임으로 넘어간다.
	if (tick < m_Hammer.iPhaseEndTick)
	{
		return true;
	}

	/* 각 단계의 종료 틱을 다음 단계의 시작 틱으로 넘긴다. 이번 틱 처리가
	늦어도 세 구간의 경계가 끊기거나 겹치지 않는다. */

	m_Hammer.iPhaseStartTick = m_Hammer.iPhaseEndTick;

	if (BINGO_HAMMER_PHASE::RAISED == m_Hammer.ePhase)
	{
		m_Hammer.ePhase = BINGO_HAMMER_PHASE::DESCENDING;
		m_Hammer.iPhaseEndTick += Ticks_For(KOUKU_BINGO_HAMMER_DESCEND_MS);
		return true;
	}

	if (BINGO_HAMMER_PHASE::DESCENDING == m_Hammer.ePhase)
	{
		m_Hammer.ePhase = BINGO_HAMMER_PHASE::SWEEPING;
		m_Hammer.iPhaseEndTick += Ticks_For(KOUKU_BINGO_HAMMER_SWEEP_MS);
		return true;
	}

	m_Hammer = {};

	return false;
}

// 호출 · CKoukuBingoRuntime::Detonate, CKoukuBingoRuntime::Fill
void CKoukuBingoRuntime::Promote_Lines() noexcept
{
	for (int32_t line = 0; line < KOUKU_BINGO_SIDE * 2; ++line)
	{
		const uint32_t lineMask = Kouku_BingoLineMask(line);

		if (0u != lineMask && lineMask == (m_iWhiteMask & lineMask))
		{
			m_iRedMask |= lineMask;
		}
	}
}

NS_END
