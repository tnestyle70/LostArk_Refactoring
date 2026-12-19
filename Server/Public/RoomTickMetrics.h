#pragma once

#include "Server_Defines.h"
#include "RoomTickSchedule.h"
#include "ServerNavigation.h"

NS_BEGIN(LostArk::Server)

// 수신 큐와 Tick·snapshot 처리의 누적/최근 표본이다. 각 접미 Microseconds는 μs이며 개수는 별도 필드다.
// Get_PerformanceMetrics는 mutex 아래 값을 복사하므로 반환 이후의 계측은 그 복사본에 반영되지 않는다.
// 사용처 · CGameRoom::Report_TickPerformance(GameRoom.cpp)
struct SERVER_ROOM_PERFORMANCE_METRICS final
{
	SERVER_NAVIGATION_PERFORMANCE_METRICS Navigation;
	SERVER_ROOM_SCHEDULER_METRICS Scheduler;

	// 정상 완료와 명시적 조기 중단에서 기록한 Tick 호출의 수·최근/최대 시간이다. 서버 tick 번호와 다르다.
	uint64_t iTickCount = 0;
	uint64_t iLastTickMicroseconds = 0;
	uint64_t iMaximumTickMicroseconds = 0;

	// Tick이 일반/정리 큐를 가져오던 깊이와 소비 후 잔량, 수신 중 최고 깊이를 구분한다.
	size_t iLastIngressDepth = 0;
	size_t iIngressHighWatermark = 0;
	size_t iLastDrainedCommandCount = 0;
	size_t iLastRemainingCommandCount = 0;
	size_t iLastCleanupIngressDepth = 0;
	size_t iCleanupIngressHighWatermark = 0;
	size_t iLastDrainedCleanupCommandCount = 0;
	size_t iLastRemainingCleanupCommandCount = 0;

	// 일반 drain 제한·MOVE/AIM 합치기·용량 거절과 LEAVE 중복/취소를 각각 누적한다.
	uint64_t iDrainLimitedTickCount = 0;
	uint64_t iCoalescedMoveCommandCount = 0;
	uint64_t iCoalescedAimCommandCount = 0;
	uint64_t iDroppedBestEffortCommandCount = 0;
	uint64_t iRejectedReliableCommandCount = 0;
	uint64_t iRejectedCleanupCommandCount = 0;
	uint64_t iDeduplicatedCleanupCommandCount = 0;
	uint64_t iCancelledCommandCountByCleanup = 0;

	// snapshot 조립과 수신자 enqueue를 별도로 측정한다. enqueue 성공은 wire 전송 완료를 뜻하지 않는다.
	uint64_t iSnapshotEncodeCount = 0;
	uint64_t iSnapshotEncodeFailureCount = 0;
	uint64_t iLastSnapshotEncodeMicroseconds = 0;
	uint64_t iMaximumSnapshotEncodeMicroseconds = 0;
	uint64_t iSnapshotEnqueueBatchCount = 0;
	uint64_t iSnapshotRecipientCount = 0;
	uint64_t iSnapshotEnqueueFailureCount = 0;
	uint64_t iLastSnapshotEnqueueMicroseconds = 0;
	uint64_t iMaximumSnapshotEnqueueMicroseconds = 0;
	uint64_t iLastMaximumSessionEnqueueMicroseconds = 0;
	uint64_t iMaximumSessionEnqueueMicroseconds = 0;
};

// Mark_RuntimeFailure가 최초 실패의 당시 서버 tick·출처·상세를 보관하고 조회자에게 복사한다.
// 주요 사용처 · CGameRoom::Mark_RuntimeFailure(GameRoom.cpp), CGameRoom::Try_GetRuntimeFailure(GameRoom.cpp)
struct SERVER_ROOM_RUNTIME_FAILURE final
{
	uint32_t iServerTick = 0u;
	string strSource;
	string strDetail;
};

NS_END
