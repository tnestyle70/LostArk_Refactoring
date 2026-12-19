// 이전 레인 구성은 비교 기준으로 고정한다. 현재 구현은 테스트 실행 시 제품 CPP에서 그대로 가져온다.
#include "CompositionModel.h"
#include "../../Build/Tool_Defines.h"
#include "layout_test_access.h"
#include "CompositionTimeline.h"

NS_BEGIN(Client)
void CCompositionSequencer::Rebuild_Reference(const COMPOSITION_TIMELINE& timeline, const uint64_t iMinimumBoxMs)
{
	m_Lanes.clear();
	m_Groups.clear();
	m_BoxRows.assign(timeline.Boxes.size(), HIDDEN_ROW);

	const uint32_t iTrackMask = Get_CompositionCategoryInfo(timeline.eCategory).iTrackMask;

	m_bHasStageRow = !timeline.Stages.empty() || 0u != (iTrackMask & Get_CompositionTrackBit(COMPOSITION_TRACK::STAGE));
	size_t iNextRow = m_bHasStageRow ? 1u : 0u;

	// 트랙별 박스 순번과 표시 끝 시각
	array<vector<size_t>, COMPOSITION_TRACK_COUNT> trackBoxes;

	m_iContentEndMs = timeline.iDurationMs;

	for (const COMPOSITION_STAGE& stage : timeline.Stages)
	{
		m_iContentEndMs = (std::max)(m_iContentEndMs, static_cast<uint64_t>(stage.iStartMs) + stage.iDurationMs);
	}

	for (size_t iBox = 0u; iBox < timeline.Boxes.size(); ++iBox)
	{
		const COMPOSITION_BOX& box = timeline.Boxes[iBox];
		const size_t iTrack = static_cast<size_t>(box.eTrack);

		if (iTrack >= COMPOSITION_TRACK_COUNT || box.eTrack == COMPOSITION_TRACK::STAGE)
		{
			continue;
		}

		trackBoxes[iTrack].push_back(iBox);
		m_iContentEndMs =
			(std::max)(m_iContentEndMs, static_cast<uint64_t>(box.iStartMs) + box.iDurationMs + box.iTailMs);
	}

	for (size_t iTrack = 0u; iTrack < COMPOSITION_TRACK_COUNT; ++iTrack)
	{
		const COMPOSITION_TRACK eTrack = static_cast<COMPOSITION_TRACK>(iTrack);

		if (eTrack == COMPOSITION_TRACK::STAGE)
		{
			continue;
		}

		const bool bSupported = 0u != (iTrackMask & Get_CompositionTrackBit(eTrack));
		const vector<size_t>& boxes = trackBoxes[iTrack];

		if (!bSupported && boxes.empty())
		{
			continue;
		}

		const char* pTrackLabel = Get_CompositionTrackInfo(eTrack).pLabel;

		// 판단 1. 접혔거나 박스가 없는 트랙은 이름표 한 행만 남긴다.
		if (m_Collapsed[iTrack] || boxes.empty())
		{
			LANE_BLOCK& lane = m_Lanes.emplace_back();
			lane.eTrack = eTrack;
			lane.strLabel = pTrackLabel;
			lane.bFirstOfTrack = true;
			lane.iFirstRow = iNextRow++;
			lane.iRowCount = 1u;
			continue;
		}

		vector<string> laneKeys;

		for (const size_t iBox : boxes)
		{
			const auto& key = timeline.Boxes[iBox].strLaneKey;

			if (std::find(laneKeys.begin(), laneKeys.end(), key) == laneKeys.end())
			{
				laneKeys.push_back(key);
			}
		}

		bool bFirst = true;

		for (const auto& strKey : laneKeys)
		{
			vector<CompositionTimeline::DISPLAY_INTERVAL> intervals;
			vector<size_t> members;
			string strLaneLabel;

			for (const size_t iBox : boxes)
			{
				const COMPOSITION_BOX& box = timeline.Boxes[iBox];

				if (box.strLaneKey != strKey)
				{
					continue;
				}

				if (strLaneLabel.empty())
				{
					strLaneLabel = box.strLaneLabel;
				}

				intervals.push_back(
					{to_string(iBox),
					 static_cast<double>(box.iStartMs),
					 static_cast<double>(box.iDurationMs),
					 static_cast<double>(box.iTailMs),
					 box.strGroupId});
				members.push_back(iBox);
			}

			const CompositionTimeline::DISPLAY_LAYOUT layout =
				CompositionTimeline::AllocateDisplayRows(std::move(intervals), static_cast<double>(iMinimumBoxMs));

			for (const size_t iBox : members)
			{
				const auto row = layout.occurrenceRows.find(to_string(iBox));

				m_BoxRows[iBox] = row == layout.occurrenceRows.end() ? iNextRow : iNextRow + row->second;
			}

			for (const CompositionTimeline::DISPLAY_GROUP& group : layout.groups)
			{
				GROUP_FRAME& frame = m_Groups.emplace_back();
				frame.strGroupId = group.groupId;
				frame.dStartMs = group.startMs;
				frame.dEndMs = group.endMs;
				frame.iFirstRow = iNextRow + group.firstRow;
				frame.iRowCount = group.rowCount;
			}

			LANE_BLOCK& lane = m_Lanes.emplace_back();
			lane.eTrack = eTrack;
			lane.strLaneKey = strKey;

			if (bFirst)
			{
				lane.strLabel = strKey.empty() || strLaneLabel.empty() ? string(pTrackLabel)
																	   : string(pTrackLabel) + ": " + strLaneLabel;
			}
			else
			{
				lane.strLabel = strLaneLabel.empty() ? strKey : strLaneLabel;
			}

			lane.bFirstOfTrack = bFirst;
			lane.iFirstRow = iNextRow;
			lane.iRowCount = (std::max)(size_t{1u}, layout.rowCount);
			iNextRow += lane.iRowCount;
			bFirst = false;
		}
	}

	m_iRowCount = (std::max)(size_t{1u}, iNextRow);
	m_iLayoutDocumentRevision = timeline.iDocumentRevision;
	m_strLayoutItemId = timeline.strItemId;
	m_iLayoutBoxCount = timeline.Boxes.size();
	m_iLayoutMinimumBoxMs = iMinimumBoxMs;
	m_LayoutCollapsed = m_Collapsed;
}

// @PRODUCTION@

void Require(bool pass)
{
	if (!pass)
	{
		throw runtime_error("Layout differs from the reference");
	}
}

void Compare(const CCompositionSequencer& actual, const CCompositionSequencer& expected)
{
	Require(actual.m_bHasStageRow == expected.m_bHasStageRow && actual.m_iRowCount == expected.m_iRowCount);
	Require(actual.m_iContentEndMs == expected.m_iContentEndMs && actual.m_BoxRows == expected.m_BoxRows);
	Require(
		actual.m_iLayoutDocumentRevision == expected.m_iLayoutDocumentRevision &&
		actual.m_strLayoutItemId == expected.m_strLayoutItemId &&
		actual.m_iLayoutBoxCount == expected.m_iLayoutBoxCount &&
		actual.m_iLayoutMinimumBoxMs == expected.m_iLayoutMinimumBoxMs &&
		actual.m_LayoutCollapsed == expected.m_LayoutCollapsed);
	Require(actual.m_Lanes.size() == expected.m_Lanes.size() && actual.m_Groups.size() == expected.m_Groups.size());

	for (size_t i = 0; i < actual.m_Lanes.size(); ++i)
	{
		const auto& a = actual.m_Lanes[i];
		const auto& b = expected.m_Lanes[i];

		Require(
			a.eTrack == b.eTrack && a.strLaneKey == b.strLaneKey && a.strLabel == b.strLabel &&
			a.bFirstOfTrack == b.bFirstOfTrack && a.iFirstRow == b.iFirstRow && a.iRowCount == b.iRowCount);
	}

	for (size_t i = 0; i < actual.m_Groups.size(); ++i)
	{
		const auto& a = actual.m_Groups[i];
		const auto& b = expected.m_Groups[i];

		Require(
			a.strGroupId == b.strGroupId && a.dStartMs == b.dStartMs && a.dEndMs == b.dEndMs &&
			a.iFirstRow == b.iFirstRow && a.iRowCount == b.iRowCount);
	}
}

void Check_Case(
	CCompositionSequencer& actual,
	CCompositionSequencer& reference,
	const COMPOSITION_TIMELINE& timeline,
	uint64_t minimumMs)
{
	reference.m_Collapsed = actual.m_Collapsed;
	reference.Rebuild_Reference(timeline, minimumMs);
	actual.Rebuild_Layout(timeline, minimumMs);
	Compare(actual, reference);
	actual.Rebuild_Layout(timeline, minimumMs);
	Compare(actual, reference);
}

COMPOSITION_TIMELINE Make_Timeline(size_t count, size_t laneCount)
{
	COMPOSITION_TIMELINE timeline;
	timeline.eCategory = COMPOSITION_CATEGORY::MOVIE;
	timeline.strItemId = "movie";
	timeline.iDurationMs = 3100u;
	timeline.Boxes.reserve(count);

	for (size_t i = 0; i < count; ++i)
	{
		auto& box = timeline.Boxes.emplace_back();
		const auto lane = i % laneCount;
		box.eTrack = COMPOSITION_TRACK::ANIMATION;
		box.strLaneKey = lane == 0u ? "" : "actor.asset." + to_string(lane);
		box.strLaneLabel = i < laneCount ? "" : "label." + to_string(i);
		box.strBoxId = "repeated.occurrence";
		box.iStartMs = static_cast<uint32_t>((i / laneCount / 3u) * 100u);
		box.iDurationMs = 20u;
		box.iTailMs = 3u;
	}

	return timeline;
}

void Verify_Layouts()
{
	CCompositionSequencer actual, reference;
	COMPOSITION_TIMELINE timeline;

	// 판단 1. 모든 타임라인 분류에서 배치를 만든 뒤 경계 입력과 무작위 입력을 비교해 특정 레인에서만 행 배치가 달라지는 경우를 찾는다.
	for (size_t category = 0; category < COMPOSITION_CATEGORY_COUNT; ++category)
	{
		timeline.eCategory = static_cast<COMPOSITION_CATEGORY>(category);
		Check_Case(actual, reference, timeline, 30u);
	}

	// 박스 ID가 모두 같아도 순번으로 각 행을 찾고 빈 레인 키와 동률 시작 순서를 보존한다.
	timeline = Make_Timeline(6u, 2u);
	Check_Case(actual, reference, timeline, 0u);
	Require(actual.m_Lanes[0].strLabel == "Animation" && actual.m_Lanes[1].strLabel == "label.3");
	Require(actual.m_BoxRows[0] + 1u == actual.m_BoxRows[2] && actual.m_BoxRows[2] + 1u == actual.m_BoxRows[4]);

	mt19937 rng(20261201);

	for (size_t i = 0; i < 128u; ++i)
	{
		timeline = Make_Timeline(1u + rng() % 350u, 1u + rng() % 140u);
		timeline.eCategory = static_cast<COMPOSITION_CATEGORY>(i % COMPOSITION_CATEGORY_COUNT);
		timeline.iDocumentRevision = i + 101;
		timeline.strItemId = to_string(i);

		if (i % 2u == 0u)
		{
			auto& stage = timeline.Stages.emplace_back();
			stage.iStartMs = UINT32_MAX;
			stage.iDurationMs = 3;
		}

		for (auto& box : timeline.Boxes)
		{
			box.eTrack = static_cast<COMPOSITION_TRACK>(rng() % (COMPOSITION_TRACK_COUNT + 1));
			box.strGroupId = rng() % 3u == 0u ? "group." + to_string(rng() % 4u) : "";
			box.iStartMs = rng() % 4u == 0u ? UINT32_MAX : rng() % 6u;
			box.iDurationMs = rng() % 15u;
			box.iTailMs = rng() % 5u;
		}

		std::shuffle(timeline.Boxes.begin(), timeline.Boxes.end(), rng);

		for (auto& collapsed : actual.m_Collapsed)
		{
			collapsed = rng() % 3u == 0u;
		}

		Check_Case(actual, reference, timeline, i % 7u);
	}
}

using REBUILD = void (CCompositionSequencer::*)(const COMPOSITION_TIMELINE&, uint64_t);

double Elapsed_Us(CCompositionSequencer& target, REBUILD rebuild, const COMPOSITION_TIMELINE& timeline)
{
	const auto start = chrono::steady_clock::now();
	(target.*rebuild)(timeline, 8u);

	return chrono::duration<double, micro>(chrono::steady_clock::now() - start).count();
}

void Measure(size_t boxCount, size_t laneCount)
{
	const auto timeline = Make_Timeline(boxCount, laneCount);
	CCompositionSequencer actual, reference;

	Check_Case(actual, reference, timeline, 8u);
	array<double, 11> current{}, prior{};

	for (size_t i = 0; i < current.size(); ++i)
	{
		// 판단 1. 번갈아 기준 구현을 먼저 측정해 앞서 실행한 구현의 캐시 상태가 한쪽에만 이득이 되지 않게 한다.
		if (i % 2u == 0u)
		{
			prior[i] = Elapsed_Us(reference, &CCompositionSequencer::Rebuild_Reference, timeline);
		}

		current[i] = Elapsed_Us(actual, &CCompositionSequencer::Rebuild_Layout, timeline);

		if (i % 2u != 0u)
		{
			prior[i] = Elapsed_Us(reference, &CCompositionSequencer::Rebuild_Reference, timeline);
		}

		Compare(actual, reference);
	}

	std::sort(current.begin(), current.end());
	std::sort(prior.begin(), prior.end());
	std::printf(
		"boxes=%zu lanes=%zu old=%.1fus new=%.1fus (median of %zu)\n",
		boxCount,
		laneCount,
		prior[prior.size() / 2],
		current[current.size() / 2],
		current.size());
}
NS_END

int main()
{
	Client::Verify_Layouts();
	Client::Measure(4096, 1);
	Client::Measure(4096, 32);
	Client::Measure(4096, 256);
	Client::Measure(4096, 4096);
}
