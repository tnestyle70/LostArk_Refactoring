// 쿠크 관문, 반복 구간, 도착 위치와 빙고 후속 패턴을 게시 순서대로 검사해 gate 정의에 보관한다.
#include "GameplayBootstrapFields.h"
#include "Server_Defines.h"

using namespace LostArk::Server::GameplayBootstrap;

NS_BEGIN(LostArk::Server)

bool CGameplayCatalog::Parse_KoukuRaidGate(const vector<string_view>& fields)
{
	KOUKU_RAID_GATE_DEFINITION gate;

	// 판단 1. 12~14열에서 확장 참조부터 확인한다. 선택 열이 NONE이 아니면 1관문 전용 stable ID여야 하고, 두 번째 확장 ID도 유효해야 한다.
	//   관문 이름·소유 ID와 양의 시퀀스 리비전 뒤에 입장·완료 패턴과 시간의 짝을 확인한다. NONE은 시간 0과 짝이며 빙고 외 관문은 입장 패턴을 생략할 수 없다.
	//   마지막 ID와 항목 수 1~256, 관문 키 중복까지 검사한다. 이미 등록된 관문을 바꾸는 대신 행을 거절한다.
	if ((fields.size() != 12u && fields.size() != 13u && fields.size() != 14u) ||
		(fields.size() >= 13u && fields[12] != "NONE" && (fields[2] != "GATE1" || !IsStableId(fields[12]))) ||
		(fields.size() == 14u && !IsStableId(fields[13])) || !IsStableId(fields[1]) ||
		(fields[2] != "GATE1" && fields[2] != "GATE2" && fields[2] != "GATE3" && fields[2] != "BINGO") ||
		!IsStableId(fields[3]) || !IsStableId(fields[4]) || !ParseNumber(fields[5], gate.iSequenceRevision) ||
		!gate.iSequenceRevision || (fields[6] != "NONE" && !IsStableId(fields[6])) ||
		!ParseNumber(fields[7], gate.iIntroDurationMs) || gate.iIntroDurationMs > 600000u ||
		((fields[6] == "NONE") != (gate.iIntroDurationMs == 0u)) || (fields[2] != "BINGO" && fields[6] == "NONE") ||
		(fields[8] != "NONE" && !IsStableId(fields[8])) || !ParseNumber(fields[9], gate.iClearDurationMs) ||
		gate.iClearDurationMs > 600000u || ((fields[8] == "NONE") != (gate.iClearDurationMs == 0u)) ||
		!IsStableId(fields[10]) || !ParseNumber(fields[11], gate.iExpectedEntryCount) || !gate.iExpectedEntryCount ||
		gate.iExpectedEntryCount > 256u || m_KoukuRaidGates.contains(string(fields[2])))
	{
		m_strStatus = "Kouku raid gate metadata is invalid or duplicated";
		return false;
	}

	gate.strEncounterId = fields[1];
	gate.strGateId = fields[2];
	gate.strFlowId = fields[3];
	gate.strSequenceCompositionId = fields[4];

	if (fields[6] != "NONE")
	{
		gate.strIntroPatternId = fields[6];
	}

	if (fields[8] != "NONE")
	{
		gate.strClearPatternId = fields[8];
	}

	gate.strPrimaryBossPlacementId = fields[10];

	if (fields.size() >= 13u && fields[12] != "NONE")
	{
		gate.strEntrySequenceInstanceId = fields[12];
	}

	if (fields.size() == 14u)
	{
		gate.strLoopStartEntryId = fields[13];
	}

	m_KoukuRaidGates.emplace(gate.strGateId, std::move(gate));

	return true;
}

bool CGameplayCatalog::Parse_KoukuBingoSpecial(const vector<string_view>& fields)
{
	if (fields.size() != 3u || fields[1] != "BINGO" || !IsStableId(fields[2]))
	{
		m_strStatus = "Bingo special parent reference is invalid";
		return false;
	}

	auto gate = m_KoukuRaidGates.find(string(fields[1]));

	if (gate == m_KoukuRaidGates.end() || !gate->second.strBingoSpecialPatternId.empty())
	{
		m_strStatus = "Bingo special parent owner is missing or duplicated";
		return false;
	}

	gate->second.strBingoSpecialPatternId = fields[2];

	return true;
}

bool CGameplayCatalog::Parse_KoukuRaidFlowStep(const vector<string_view>& fields)
{
	uint32_t index = 0u, wait = 0u;

	if (fields.size() != 7u || !ParseNumber(fields[2], index) || !IsStableId(fields[3]) ||
		(fields[4] != "PATTERN" && fields[4] != "BUNDLE") || !IsStableId(fields[5]) || !ParseNumber(fields[6], wait) ||
		wait > 600000u)
	{
		m_strStatus = "Kouku raid flow step is invalid";
		return false;
	}

	auto gate = m_KoukuRaidGates.find(string(fields[1]));

	if (gate == m_KoukuRaidGates.end() || index != gate->second.Entries.size() ||
		index >= gate->second.iExpectedEntryCount ||
		(std::ranges::find(gate->second.Entries, fields[3], &KOUKU_RAID_FLOW_ENTRY::strEntryId) !=
		 gate->second.Entries.end()))
	{
		m_strStatus = "Kouku raid flow order or identity is invalid";
		return false;
	}

	gate->second.Entries.push_back({string(fields[3]), string(fields[5]), fields[4] == "BUNDLE", wait});

	return true;
}

bool CGameplayCatalog::Parse_KoukuRaidFlowGroup(const vector<string_view>& fields)
{
	KOUKU_RAID_FLOW_GROUP group;
	uint32_t index = 0u, threshold = 0u;

	if (fields.size() != 8u || !ParseNumber(fields[2], index) || !IsStableId(fields[3]) || !IsStableId(fields[4]) ||
		!IsStableId(fields[5]) || (fields[6] != "NONE" && (!ParseNumber(fields[6], threshold) || threshold > 1000u)) ||
		(fields[7] != "PATTERN_END" && fields[7] != "GROUP_END") || (fields[6] == "NONE" && fields[7] != "PATTERN_END"))
	{
		m_strStatus = "Kouku raid flow group properties are invalid";
		return false;
	}

	auto gate = m_KoukuRaidGates.find(string(fields[1]));

	// 판단 1. 흐름 그룹은 소속 관문이 있어야 하고 해당 관문의 다음 순번에 추가돼야 한다. 누락되거나 재사용된 그룹 번호로 흐름이 엇갈리지 않게 한다.
	if (gate == m_KoukuRaidGates.end() || index != gate->second.EntryGroups.size() || index >= 64u)
	{
		m_strStatus = "Kouku raid flow group owner or order is invalid";
		return false;
	}

	const auto& entries = gate->second.Entries;
	auto first = entries.begin();

	for (; first != entries.end(); ++first)
	{
		const auto& row = *first;

		if (row.strEntryId == fields[4])
		{
			break;
		}
	}

	auto last = entries.begin();

	for (; last != entries.end(); ++last)
	{
		const auto& row = *last;

		if (row.strEntryId == fields[5])
		{
			break;
		}
	}

	if (first == entries.end() || last == entries.end() || first > last ||
		(!gate->second.EntryGroups.empty() &&
		 static_cast<uint32_t>(first - entries.begin()) <= gate->second.EntryGroups.back().iLastEntry) ||
		(std::ranges::find(gate->second.EntryGroups, fields[3], &KOUKU_RAID_FLOW_GROUP::strGroupId) !=
		 gate->second.EntryGroups.end()) ||
		(fields[6] != "NONE" && !gate->second.strLoopStartEntryId.empty()))
	{
		m_strStatus = "Kouku raid flow group ranges must be ordered and disjoint saved entries";
		return false;
	}

	group.strGroupId = fields[3];
	group.iFirstEntry = static_cast<uint32_t>(first - entries.begin());
	group.iLastEntry = static_cast<uint32_t>(last - entries.begin());

	if (fields[6] != "NONE")
	{
		group.RepeatUntilHealthBars = threshold;
	}

	group.bTransitionAtGroupEnd = fields[7] == "GROUP_END";
	gate->second.EntryGroups.push_back(std::move(group));

	return true;
}

bool CGameplayCatalog::Is_InvalidCoordinate(float v)
{
	return !std::isfinite(v) || std::abs(v) > 100000.f;
}

bool CGameplayCatalog::Has_OccurrenceId(vector<KOUKU_RAID_ARRIVAL>& entries, KOUKU_RAID_ARRIVAL& arrival)
{
	for (const auto& a : entries)
	{
		if (a.strOccurrenceId == arrival.strOccurrenceId || (a.bClear == arrival.bClear && a.iSlot == arrival.iSlot))
		{
			return true;
		}
	}

	return false;
}

bool CGameplayCatalog::Parse_KoukuRaidArrival(const vector<string_view>& fields)
{
	KOUKU_RAID_ARRIVAL arrival;

	if (fields.size() != 9u || (fields[2] != "INTRO" && fields[2] != "CLEAR") || !IsStableId(fields[3]) ||
		!ParseNumber(fields[4], arrival.iSlot) || arrival.iSlot > 3u || !ParseNumber(fields[5], arrival.iStartMs) ||
		!ParseNumber(fields[6], arrival.Position[0]) || !ParseNumber(fields[7], arrival.Position[1]) ||
		!ParseNumber(fields[8], arrival.Position[2]))
	{
		m_strStatus = "Kouku raid arrival is invalid";
		return false;
	}

	auto gate = m_KoukuRaidGates.find(string(fields[1]));
	arrival.bClear = fields[2] == "CLEAR";
	arrival.strOccurrenceId = fields[3];

	if (gate == m_KoukuRaidGates.end() ||
		arrival.iStartMs > (arrival.bClear ? gate->second.iClearDurationMs : gate->second.iIntroDurationMs) ||
		(arrival.bClear && gate->second.strClearPatternId.empty()) ||
		std::any_of(arrival.Position.begin(), arrival.Position.end(), Is_InvalidCoordinate) ||
		Has_OccurrenceId(gate->second.Arrivals, arrival))
	{
		m_strStatus = "Kouku raid arrival owner, time, or slot is invalid";
		return false;
	}

	gate->second.Arrivals.push_back(std::move(arrival));

	return true;
}

NS_END
