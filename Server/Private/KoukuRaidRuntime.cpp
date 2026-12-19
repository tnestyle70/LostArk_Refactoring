#include "KoukuRaidRuntime.h"
#include "Server_Defines.h"

using namespace LostArk::Shared;

NS_BEGIN(LostArk::Server)

KOUKU_RAID_RUN& CKoukuRaidRuntime::Get_Run() noexcept
{
	return m_Run;
}

// 호출 · CGameRoom::Begin_KoukuRaidPreparation(GameRoom_KoukuRaidFlow.cpp)
void CKoukuRaidRuntime::Commit_PreparedRun(KOUKU_RAID_RUN&& staged)
{
	++m_iNextEpoch;
	m_Run = std::move(staged);
}

void CKoukuRaidRuntime::Reset_Run()
{
	m_Run = {};
}

// 주요 호출 · CKoukuRaidRuntime::Is_InputBlocked, CGameRoom::Leave(GameRoom_Admission.cpp)
bool CKoukuRaidRuntime::Is_Running() const
{
	const auto phase = m_Run.State.ePhase;

	return phase == KOUKUSAYDON_RAID_PHASE::PREPARING || phase == KOUKUSAYDON_RAID_PHASE::CINEMATIC ||
		   phase == KOUKUSAYDON_RAID_PHASE::COMBAT || phase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE ||
		   phase == KOUKUSAYDON_RAID_PHASE::WAIT_MINIGAME || phase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY;
}

// 주요 호출 · CGameRoom::Handle_UseItem(GameRoom_Inventory.cpp), CGameRoom::Execute_PlayerMove(GameRoom_PlayerCommands.cpp)
bool CKoukuRaidRuntime::Is_InputBlocked() const
{
	const auto phase = m_Run.State.ePhase;

	return Is_Running() && ((phase == KOUKUSAYDON_RAID_PHASE::PREPARING && m_Run.bClearedBossPreparation) ||
							phase == KOUKUSAYDON_RAID_PHASE::CINEMATIC || phase == KOUKUSAYDON_RAID_PHASE::WAIT_ENTRY ||
							(phase == KOUKUSAYDON_RAID_PHASE::WAIT_GATE && m_Run.State.strGateId == "GATE3" &&
							 m_Run.State.iEndTick != 0u));
}

// 선택 관문의 미리보기 정의와 게시된 나머지 관문을 동일한 실행의 고정 catalog에서 찾는다.
// 주요 호출 · CGameRoom::Enter_KoukuRaidCombat(GameRoom_GateProgress.cpp), CGameRoom::Advance_KoukuRaidGate(GameRoom_KoukuRaidFlow.cpp)
const KOUKU_RAID_GATE_DEFINITION* CKoukuRaidRuntime::Resolve_Gate(const string& gateId) const
{
	if (m_Run.FlowPreview && m_Run.FlowPreview->strGateId == gateId)
	{
		return &*m_Run.FlowPreview;
	}

	return m_Run.pCatalog ? m_Run.pCatalog->Find_KoukuRaidGate(gateId) : nullptr;
}

// 호출 · CGameRoom::Build_PlayerEntryFrames(GameRoom_Admission.cpp)
bool CKoukuRaidRuntime::Build_Snapshot(uint32_t serverTick, S2C_KOUKUSAYDON_RAID_STATE& state) const
{
	if (!m_Run.State.iRunEpoch)
	{
		return false;
	}

	state = m_Run.State;
	state.iServerTick = serverTick;
	state.bPatternFlowPreview = m_Run.FlowPreview.has_value();

	return true;
}

// 호출 · CKoukuRaidRuntime::Last_RequestSequence, CGameRoom::Handle_KoukuRaidRequest(GameRoom_KoukuRaidFlow.cpp)
const KOUKU_RAID_RECEIPT* CKoukuRaidRuntime::Find_Receipt(SESSION_ID sessionId) const
{
	const auto found = m_Receipts.find(sessionId);

	return found == m_Receipts.end() ? nullptr : &found->second;
}

// 주요 호출 · CGameRoom::Advance_Gate(GameRoom_GateProgress.cpp), CGameRoom::Notify_KoukuRaidBossDeath(GameRoom_KoukuRaidFlow.cpp)
uint32_t CKoukuRaidRuntime::Last_RequestSequence(SESSION_ID sessionId) const
{
	const auto* receipt = Find_Receipt(sessionId);

	return receipt ? receipt->Request.iRequestSequence : 0u;
}

// 호출 · CGameRoom::Begin_KoukuRaidPreparation(GameRoom_KoukuRaidFlow.cpp), CGameRoom::Handle_KoukuRaidRequest(GameRoom_KoukuRaidFlow.cpp)
void CKoukuRaidRuntime::Record_Response(
	SESSION_ID sessionId, const C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request, const S2C_KOUKUSAYDON_RAID_STATE& state)
{
	m_Receipts[sessionId] = {request, state};
}

// 호출 · CGameRoom::Broadcast_KoukuRaidState(GameRoom_KoukuRaidFlow.cpp)
void CKoukuRaidRuntime::Refresh_OwnerResponse(const S2C_KOUKUSAYDON_RAID_STATE& state)
{
	const auto found = m_Receipts.find(m_Run.iOwnerSessionId);

	if (found != m_Receipts.end())
	{
		found->second.State = state;
	}
}

void CKoukuRaidRuntime::Forget_Session(SESSION_ID sessionId)
{
	m_Receipts.erase(sessionId);
}

void CKoukuRaidRuntime::Clear_Receipts()
{
	m_Receipts.clear();
}

NS_END
