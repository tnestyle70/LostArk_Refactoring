#pragma once

#include "Server_Defines.h"
#include "Network/PacketMessages.h"
#include "ServerIds.h"

NS_BEGIN(LostArk::Server)

// 주요 사용처 · CGameRoom::Adopt_ValtanLiveNextPattern(GameRoom_ValtanPatternPlayback.cpp), CGameRoom::Evaluate_ValtanNextPatternControl(GameRoom_ValtanPatternPlayback.cpp)
struct VALTAN_NEXT_PATTERN_RESERVATION final
{
	SESSION_ID iOwnerSessionId = INVALID_SESSION_ID;
	LostArk::Shared::NET_ENTITY_ID iBossEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	uint32_t iRequestSequence = 0u;
	uint32_t iRoomTestEpoch = 0u;
	uint32_t iPredecessorPatternSequence = 0u;
	uint32_t iExpectedPatternSequence = 0u;
	string strBossPlacementId;
	string strPatternId;
	LostArk::Shared::GameplayDataRevision PinnedDefinitionRevision{};
	bool bReportedWaitingForPlayer = false;
};

// 사용처 · CGameRoom::Evaluate_ValtanNextPatternControl(GameRoom_ValtanPatternPlayback.cpp), CValtanNextPatternRuntime::Record_Result(ValtanNextPatternRuntime.cpp)
struct VALTAN_NEXT_PATTERN_COMMAND_RECEIPT final
{
	// 요청 번호와 교체할 선행 패턴·세대를 함께 비교해 정확히 같은 명령에만 이전 결과를 반환한다.
	bool Matches_Retry(const LostArk::Shared::C2S_VALTAN_TEST_REQUEST& request) const;
	LostArk::Shared::C2S_VALTAN_TEST_REQUEST Request;
	LostArk::Shared::VALTAN_TEST_RESULT Result = LostArk::Shared::VALTAN_TEST_RESULT::REJECTED_STALE_REQUEST;
	uint32_t iCurrentHealthBar = 0u;
};

// 각 발탄 방의 후속 패턴 한 건과 세션별 마지막 명령 결과다. 큐 예약이 소진돼도 같은 명령의 응답은 유지한다.
class CValtanNextPatternRuntime final
{
public:
	const VALTAN_NEXT_PATTERN_RESERVATION* Get_Reservation() const;
	VALTAN_NEXT_PATTERN_RESERVATION* Get_Reservation();
	void Reserve(VALTAN_NEXT_PATTERN_RESERVATION&& reservation);

	// 호출 · CGameRoom::Cancel_ValtanNextPatternReservation(GameRoom_ValtanPatternPlayback.cpp), CGameRoom::Try_PromoteValtanNextPattern(GameRoom_ValtanPatternPlayback.cpp)
	void Clear_Reservation();

	const VALTAN_NEXT_PATTERN_COMMAND_RECEIPT* Find_Receipt(SESSION_ID sessionId) const;
	void Record_Result(SESSION_ID sessionId, VALTAN_NEXT_PATTERN_COMMAND_RECEIPT receipt);

	// 호출 · CGameRoom::Leave(GameRoom_Admission.cpp)
	void Forget_Session(SESSION_ID sessionId);

	// 호출 · CGameRoom::Reset_ReplayableArenaWhenEmpty(GameRoom_WorldEntities.cpp)
	void Clear_Receipts();

private:
	optional<VALTAN_NEXT_PATTERN_RESERVATION> m_Reservation;
	unordered_map<SESSION_ID, VALTAN_NEXT_PATTERN_COMMAND_RECEIPT> m_Receipts;
};

NS_END
