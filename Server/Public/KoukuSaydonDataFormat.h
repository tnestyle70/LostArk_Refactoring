#pragma once

#include "Server_Defines.h"

// 게시 bootstrap에서 읽어 서버가 관문 진행을 판정하는 쿠크사이돈 레이드 정의다.

NS_BEGIN(LostArk::Server)

// 관문 진행 목록의 한 항목이다. bBundle에 따라 target ID를 패턴 또는 묶음으로 해석하고 완료 뒤 대기 시간을 적용한다.
// 관문 흐름 한 단계의 대상 ID와 패턴·번들 구분, 다음 단계 전까지의 대기 시간(ms)을 보관한다.
struct KOUKU_RAID_FLOW_ENTRY final
{
	string strEntryId, strTargetId;
	bool bBundle = false;
	uint32_t iWaitAfterMs = 0u;
};

// 관문 진입/종료 연출의 플레이어 도착 위치다. 슬롯과 pattern 시계의 시작 ms를 보관한다.
// 사용처 · CGameplayCatalog::Parse_KoukuRaidArrival(GameplayCatalog_KoukuSaydon.cpp)
struct KOUKU_RAID_ARRIVAL final
{
	string strOccurrenceId;
	bool bClear = false;
	uint32_t iSlot = 0u, iStartMs = 0u;
	array<float, 3u> Position{};
};

// 연속된 항목 범위를 체력줄 조건까지 반복한다. bTransitionAtGroupEnd는 조건을 만족해도 그룹 끝까지 진행할지 정한다.
// 사용처 · CGameplayCatalog::Parse_KoukuRaidFlowGroup(GameplayCatalog_KoukuSaydon.cpp)
struct KOUKU_RAID_FLOW_GROUP final
{
	string strGroupId;
	uint32_t iFirstEntry = 0u, iLastEntry = 0u;
	optional<uint32_t> RepeatUntilHealthBars;
	bool bTransitionAtGroupEnd = false;
};

// GameRoom의 Kouku 관문 진행이 읽는 전체 일정이다. 아래 조회 함수는 정의를 바꾸지 않고 다음 index만 계산한다.
// 주요 사용처 · CGameRoom::Begin_KoukuRaidPreparation(GameRoom_KoukuRaidFlow.cpp), CGameRoom::Build_KoukuRaidEntryRequest(GameRoom_KoukuRaidFlow.cpp)
struct KOUKU_RAID_GATE_DEFINITION final
{
	// 아직 시작하지 않은 그룹의 첫 항목에서 체력 조건이 이미 충족되면 그 범위를 건너뛴다.
	// HP 비율은 정수 곱으로 비교하고, 반환값 Entries.size()는 다음 항목이 없다는 표식이다.
	// 호출 · KOUKU_RAID_GATE_DEFINITION::Resolve_NextCompletedEntry, CGameRoom::Start_KoukuRaidEntry(GameRoom_KoukuRaidFlow.cpp)
	uint32_t Resolve_ReadyEntry(uint32_t current, uint64_t hp, uint64_t maximumHp, uint32_t maximumBars) const noexcept
	{
		// 판단 1. 큰 피해가 여러 체력 경계를 넘겨도 아직 시작하지 않은 반복 구간만 건너뛴다.
		// 현재 index가 그룹의 첫 항목일 때만 넘기므로 사이의 독립 기믹 항목을 통째로 생략하지 않는다.
		for (const auto& group : EntryGroups)
		{
			if (group.RepeatUntilHealthBars && current == group.iFirstEntry && maximumHp && maximumBars &&
				static_cast<uint64_t>(hp) * maximumBars <=
					static_cast<uint64_t>(*group.RepeatUntilHealthBars) * maximumHp)
			{
				current = group.iLastEntry + 1u;
			}
		}
		return current < Entries.size() ? current : static_cast<uint32_t>(Entries.size());
	}

	// GameRoom이 현재 occurrence와 동적 후속 실행을 모두 끝낸 뒤 다음 순번을 계산할 때 호출한다.
	// 호출 · CGameRoom::Start_KoukuRaidEntry(GameRoom_KoukuRaidFlow.cpp), CGameRoom::Update_KoukuRaidCombat(GameRoom_KoukuRaidFlow.cpp)
	uint32_t Resolve_NextCompletedEntry(
		uint32_t current, uint64_t hp, uint64_t maximumHp, uint32_t maximumBars) const noexcept
	{
		if (current >= Entries.size())
		{
			return static_cast<uint32_t>(Entries.size());
		}
		for (const auto& group : EntryGroups)
		{
			if (!group.RepeatUntilHealthBars || current < group.iFirstEntry || current > group.iLastEntry)
			{
				continue;
			}
			const bool reached = maximumHp && maximumBars &&
								 static_cast<uint64_t>(hp) * maximumBars <=
									 static_cast<uint64_t>(*group.RepeatUntilHealthBars) * maximumHp;
			// 판단 1. 체력 경계를 지났어도 그룹 끝에서만 전환하는 설정이면 마지막 순번을 기다린다. 아직 전환하지 않는 상태에서 끝에 닿으면 그룹 첫 순번으로 돌아간다.
			if (reached && (!group.bTransitionAtGroupEnd || current == group.iLastEntry))
			{
				return Resolve_ReadyEntry(group.iLastEntry + 1u, hp, maximumHp, maximumBars);
			}
			if (current == group.iLastEntry)
			{
				return group.iFirstEntry;
			}
			break;
		}
		return Resolve_ReadyEntry(current + 1u, hp, maximumHp, maximumBars);
	}
	string strEncounterId, strGateId, strFlowId, strSequenceCompositionId;
	string strIntroPatternId, strClearPatternId, strPrimaryBossPlacementId;
	string strEntrySequenceInstanceId;
	string strLoopStartEntryId;
	string strBingoSpecialPatternId;
	uint32_t iSequenceRevision = 0u, iIntroDurationMs = 0u, iClearDurationMs = 0u, iExpectedEntryCount = 0u;
	vector<KOUKU_RAID_FLOW_ENTRY> Entries;
	vector<KOUKU_RAID_FLOW_GROUP> EntryGroups;
	vector<KOUKU_RAID_ARRIVAL> Arrivals;
};

NS_END
