#include "ValtanNextPatternRuntime.h"
#include "Shared_Macros.h"

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Evaluate_ValtanNextPatternControl(GameRoom_ValtanPatternPlayback.cpp)
bool VALTAN_NEXT_PATTERN_COMMAND_RECEIPT::Matches_Retry(const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request) const
{
	return request.iRequestSequence == Request.iRequestSequence && request.eOperation == Request.eOperation &&
		   request.iTargetHealthBar == Request.iTargetHealthBar &&
		   request.strBossPlacementId == Request.strBossPlacementId && request.strPatternId == Request.strPatternId &&
		   request.iPredecessorRoomTestEpoch == Request.iPredecessorRoomTestEpoch &&
		   request.iPredecessorPatternSequence == Request.iPredecessorPatternSequence &&
		   request.iExpectedNextRequestSequence == Request.iExpectedNextRequestSequence &&
		   request.ExpectedDefinitionRevision == Request.ExpectedDefinitionRevision;
}

// 호출 · CGameRoom::Build_RequiredPinnedGameplayRevisions(GameRoom_ValtanTest.cpp), CGameRoom::Is_ValtanPatternIdTestRunning(GameRoom_ValtanPatternPlayback.cpp)
const VALTAN_NEXT_PATTERN_RESERVATION* CValtanNextPatternRuntime::Get_Reservation() const
{
	return m_Reservation ? &*m_Reservation : nullptr;
}

// 주요 호출 · CGameRoom::Evaluate_ValtanTest(GameRoom_ValtanTest.cpp), CGameRoom::Evaluate_ValtanPatternFlowStart(GameRoom_ValtanTest.cpp)
VALTAN_NEXT_PATTERN_RESERVATION* CValtanNextPatternRuntime::Get_Reservation()
{
	return m_Reservation ? &*m_Reservation : nullptr;
}

// 호출 · CGameRoom::Adopt_ValtanLiveNextPattern(GameRoom_ValtanPatternPlayback.cpp), CGameRoom::Evaluate_ValtanNextPatternControl(GameRoom_ValtanPatternPlayback.cpp)
void CValtanNextPatternRuntime::Reserve(VALTAN_NEXT_PATTERN_RESERVATION&& reservation)
{
	m_Reservation = std::move(reservation);
}

void CValtanNextPatternRuntime::Clear_Reservation()
{
	m_Reservation.reset();
}

// 호출 · CGameRoom::Evaluate_ValtanNextPatternControl(GameRoom_ValtanPatternPlayback.cpp)
const VALTAN_NEXT_PATTERN_COMMAND_RECEIPT* CValtanNextPatternRuntime::Find_Receipt(SESSION_ID sessionId) const
{
	const auto found = m_Receipts.find(sessionId);

	return found == m_Receipts.end() ? nullptr : &found->second;
}

// 호출 · CGameRoom::Evaluate_ValtanNextPatternControl(GameRoom_ValtanPatternPlayback.cpp)
void CValtanNextPatternRuntime::Record_Result(SESSION_ID sessionId, VALTAN_NEXT_PATTERN_COMMAND_RECEIPT receipt)
{
	m_Receipts.insert_or_assign(sessionId, std::move(receipt));
}

void CValtanNextPatternRuntime::Forget_Session(SESSION_ID sessionId)
{
	m_Receipts.erase(sessionId);
}

void CValtanNextPatternRuntime::Clear_Receipts()
{
	m_Receipts.clear();
}

NS_END
