#pragma once

#include "Server_Defines.h"
#include "GameplayCatalog.h"
#include "ServerIds.h"

NS_BEGIN(LostArk::Server)

// 주요 사용처 · CGameRoom::Begin_KoukuRaidPreparation(GameRoom_KoukuRaidFlow.cpp), CGameRoom::Reset_KoukuGateParticipants(GameRoom_KoukuRaidFlow.cpp)
struct KOUKU_RAID_RUN final
{
	SESSION_ID iOwnerSessionId = INVALID_SESSION_ID;
	LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST Request;
	LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE State;
	shared_ptr<const CGameplayCatalog> pCatalog;
	// 한 관문의 일정만 이 run이 소유한다. 게시 catalog 캐시와 다른 관문에는 쓰지 않는다.
	optional<KOUKU_RAID_GATE_DEFINITION> FlowPreview;
	optional<LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_PATTERN_TEST_REQUEST> PriorTestRequest;
	optional<LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_RESULT> PriorTestResult;
	optional<LostArk::Shared::S2C_DEBUG_KOUKUSAYDON_PATTERN_TEST_LIFECYCLE> PriorTestLifecycle;
	vector<LostArk::Shared::PLAYER_ID> PlayerIds;
	string strEntryTriggerSequenceId;
	// 입장 연출 한 회차에서 끝난 occurrence ID를 보관해 다음 틱에 같은 도착을 다시 처리하지 않는다. 같은 자산을 쓰는 두 배치도 occurrence ID로 구분한다.
	set<string> CompletedArrivals;
	LostArk::Shared::NET_ENTITY_ID iPrimaryBossId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	uint32_t iTestRequestSequence = 0u, iTestEpoch = 0u, iNextEntryTick = 0u;
	bool bClearCinematic = false, bEntryRunning = false, bGate3CombatEntered = false;
	bool bClearedBossPreparation = false;
	bool bGateVoteEntry = false;
	bool bBingoSpecialRunning = false;
	uint32_t iGate3ClearTick = 0u;
};

// 쿠크 레이드 제어 요청이 남긴 결과를 실행 상태와 별도로 보관한다. 요청과 응답을 대응시킬 때 사용한다.
struct KOUKU_RAID_RECEIPT final
{
	LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST Request;
	LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE State;
};

// 각 방의 쿠크 레이드 실행과 세션별 재전송 응답을 보관한다. 보스 개체·송신·관문 전환 승인은 룸이 수행한다.
class CKoukuRaidRuntime final
{
public:
	// 룸 worker가 고정 tick에서 참가자·보스 검증을 마친 뒤 실행 상태를 갱신한다.
	// 주요 호출 · CGameRoom::Commit_NumericBalance(GameRoom.cpp), CGameRoom::Report_TickPerformance(GameRoom.cpp)
	KOUKU_RAID_RUN& Get_Run() noexcept;

	// 호출 · CGameRoom::Collect_KoukuEntryParticipants(GameRoom_GateProgress.cpp), CGameRoom::Resolve_CurrentKoukuGate(GameRoom_GateProgress.cpp)
	const KOUKU_RAID_RUN& Get_Run() const noexcept
	{
		return m_Run;
	}

	// 호출 · CGameRoom::Begin_KoukuRaidPreparation(GameRoom_KoukuRaidFlow.cpp)
	uint32_t Get_NextEpoch() const noexcept
	{
		return m_iNextEpoch;
	}

	void Commit_PreparedRun(KOUKU_RAID_RUN&& staged);

	// 호출 · CGameRoom::Reset_ReplayableArenaWhenEmpty(GameRoom_WorldEntities.cpp)
	void Reset_Run();

	bool Is_Running() const;
	bool Is_InputBlocked() const;
	const KOUKU_RAID_GATE_DEFINITION* Resolve_Gate(const string& gateId) const;
	bool Build_Snapshot(uint32_t serverTick, LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& state) const;

	const KOUKU_RAID_RECEIPT* Find_Receipt(SESSION_ID sessionId) const;
	uint32_t Last_RequestSequence(SESSION_ID sessionId) const;
	void Record_Response(
		SESSION_ID sessionId,
		const LostArk::Shared::C2S_DEBUG_KOUKUSAYDON_RAID_REQUEST& request,
		const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& state);
	void Refresh_OwnerResponse(const LostArk::Shared::S2C_KOUKUSAYDON_RAID_STATE& state);

	// 호출 · CGameRoom::Leave(GameRoom_Admission.cpp)
	void Forget_Session(SESSION_ID sessionId);

	// 호출 · CGameRoom::Reset_ReplayableArenaWhenEmpty(GameRoom_WorldEntities.cpp)
	void Clear_Receipts();

private:
	KOUKU_RAID_RUN m_Run;
	// 중단·빈 방 처리에서 실행만 정리해도 새 실행 번호가 이미 사용한 값으로 되돌아가지 않는다.
	uint32_t m_iNextEpoch = 1u;
	// 같은 세션의 새 응답은 이전 요청·응답 쌍을 덮어쓴다. 재전송을 추적할 때 세션 키의 마지막 sequence를 보고, 퇴장한 세션의 기록은 지운다.
	map<SESSION_ID, KOUKU_RAID_RECEIPT> m_Receipts;
};

NS_END
