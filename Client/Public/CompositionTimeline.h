#pragma once

// 이 파일은 저작 화면의 픽셀 기하·글자 크기·draw list를 다룬다. 보스 판정과 실제 재생 시계는 포함하지 않는다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include <cmath>
#include <cstdio>

// stable occurrence/group ID에서 표시 행 또는 임시 group index를 찾는 파생 조회표다.

// 가변 개수의 시간 구간과 행 끝 시각을 연속 저장해 정렬·순회한다. 반환 뒤 원본 문서는 변경되지 않는다.

// 두 보스와 여러 저작 도구가 공유하는 화면 알고리즘 이름 공간이다. 클래스 instance나 문서 소유자를 추가하지 않는다.
NS_BEGIN(Client::CompositionTimeline)

// 헤더 정의를 여러 CPP가 포함하므로 inline을 붙인다. constexpr는 픽셀 기본값이며 동적 font/DPI 계산을 대신하지 않는다.
inline constexpr float LaneHeight = 24.f;
inline constexpr float LabelWidth = 180.f;
inline constexpr float MinimumBoxWidth = 8.f;
inline constexpr float BoxHeight = 22.f;

// 같은 두 버튼이 보내는 값은 순서 한 칸(-1/+1)이다. 활성 조건과 실제 배열 변경은 각 문서의 편집기가 정한다.
inline int Render_ReorderButtons(const char* id)
{
	ImGui::PushID(id);
	int direction = 0;
	// 판단 1. ‘< Earlier’에 선택 입력이 들어온 프레임에만 direction에 -1 값을 저장한다.
	if (ImGui::Button("< Earlier"))
	{
		direction = -1;
	}
	ImGui::SameLine();
	if (ImGui::Button("Later >"))
	{
		direction = 1;
	}
	ImGui::PopID();
	return direction;
}

// ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_TimelineBox의 매개변수 형식으로 쓰인다.
struct ROW_METRICS
{
	float boxHeight, laneHeight, rulerHeight;
};

// 현재 font 크기에는 viewport DPI가 반영되어 있다.
// 모니터를 옮길 때 고정 행 높이에 DPI를 다시 곱하지 않고 현재 글자 높이에서 계산한다.
// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence (반환값을 metrics에 저장)
inline ROW_METRICS GetCompactRowMetrics()
{
	const auto& style = ImGui::GetStyle();
	const float textHeight = ImGui::GetTextLineHeight();
	const float boxHeight = std::ceil((std::max)(BoxHeight, textHeight + 2.f * (std::max)(1.f, style.FramePadding.y)));

	return {
		boxHeight,
		std::ceil((std::max)(LaneHeight, boxHeight + (std::max)(2.f, style.ItemSpacing.y))),
		std::ceil((std::max)(LaneHeight, textHeight + 6.f))};
}

// 각 label의 현재 font 너비를 재서 가장 긴 이름과 여백 16px를 수용한다. 결과는 timeline 왼쪽 이름표 폭(px)이다.
// const char* const*: labels는 문자열 포인터 배열을 차용한다. 첫 const는 문자 변경을, 두 번째 const는 labels[i] 재지정을 막는다.
// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer
inline float GetCompactLabelWidth(const char* const* labels, const size_t count)
{
	float width = LabelWidth;

	for (size_t i = 0u; i < count; ++i)
	{
		// 판단 1. labels 변수 자체는 지역 포인터여서 이동 가능하다. count개 포인터는 유효해야 하며, 개별 null 항목은 건너뛴다. 배열 길이는 포인터에 없어서 count를 별도로 받는다.
		if (labels[i])
		{
			width = (std::max)(width, ImGui::CalcTextSize(labels[i]).x + 16.f);
		}
	}

	return std::ceil(width);
}

// 시간 단위 ms를 1000으로 초 단위에 맞춰 px/초 배율을 구한다. 유효하지 않은 길이는 minimum을 반환하고 문서 시각은 수정하지 않는다.
// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence
inline float FitPixelsPerSecond(
	const float availableWidth, const double durationMs, const float minimum = 1.f, const float maximum = 500.f)
{
	// 판단 1. availableWidth가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(availableWidth) || !std::isfinite(durationMs) || durationMs <= 0.)
	{
		return minimum;
	}

	return static_cast<float>(
		std::clamp(double(availableWidth) * 1000. / durationMs, double(minimum), double(maximum)));
}

// 호출 위치 · CompositionTimeline::DrawCategoryLane
// origin의 x·y 값을 입력으로 사용한다.
inline void DrawTrackLabel(
	ImDrawList* draw, const ImVec2 origin, const float width, const float height, const char* label, const ImU32 color)
{
	if (!draw || !label || width <= 8.f || height <= 0.f)
	{
		return;
	}
	draw->PushClipRect(origin, ImVec2(origin.x + width - 4.f, origin.y + height), true);
	draw->AddText(ImVec2(origin.x + 4.f, origin.y + 4.f), color, label);
	draw->PopClipRect();
}

// Effect 문서는 라벨을 세로 중앙에 놓고 쿠크ㆍ발탄은 왼쪽 위에 놓는다.
// 같은 트랙 행을 그리되 기존 스크롤·클리핑 좌표와 구분선 표시를 유지한다.
enum class TRACK_LABEL_STYLE
{
	TOP_LEFT_WITH_DIVIDER,
	CENTERED
};

// 대표 호출 위치 · CompositionTimeline::DrawCategoryLane
// min의 x·y 값을 입력으로 사용한다.
inline void DrawCenteredLabel(ImDrawList* draw, const ImVec2 min, const ImVec2 max, const ImU32 color, const char* text)
{
	if (!draw || !text || max.x <= min.x || max.y <= min.y)
	{
		return;
	}
	draw->PushClipRect(min, max, true);
	draw->AddText({min.x + 8.f, min.y + (max.y - min.y - ImGui::GetTextLineHeight()) * .5f}, color, text);
	draw->PopClipRect();
}

// category는 이름표 하나와 여러 표시 행의 기하 정보만 묶는다.
// stable ID, 시간 구간의 행 배치, 실제 편집 transaction은 호출한 저작 소유자가 담당한다.
// CompositionTimeline::DrawCategoryLane에서 지역 선언에 쓰는 형식이다.
struct CATEGORY_LANE_GEOMETRY
{
	// 호출 위치 · ClassSelectionWorkbenchSession.cpp의 CClassSelectionWorkbenchSession::Render_Timeline
	// 콘텐츠 영역의 왼쪽 위와 행 높이로 타임라인 하위 행이 시작할 화면 좌표를 계산한다.
	ImVec2 SubrowOrigin(const size_t row) const
	{
		return {contentMin.x, contentMin.y + rowHeight * static_cast<float>(row)};
	}
	ImVec2 origin, contentMin, contentMax;
	float rowHeight = 0.f;
	size_t rowCount = 0u;
};

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence
// origin의 x·y 값을 입력으로 사용한다.
inline CATEGORY_LANE_GEOMETRY DrawCategoryLane(
	ImDrawList* draw,
	const ImVec2 origin,
	const float totalWidth,
	const float labelWidth,
	const size_t rowCount,
	const float rowHeight,
	const char* label,
	const ImU32 labelColor,
	const bool alternate = false,
	const float labelRightPadding = 0.f,
	const TRACK_LABEL_STYLE labelStyle = TRACK_LABEL_STYLE::TOP_LEFT_WITH_DIVIDER)
{
	const CATEGORY_LANE_GEOMETRY geometry{
		origin,
		{origin.x + labelWidth, origin.y},
		{origin.x + totalWidth, origin.y + rowHeight * static_cast<float>(rowCount)},
		rowHeight,
		rowCount};

	// 판단 1. draw의 멤버 AddRectFilled에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!draw || !rowCount || rowHeight <= 0.f || totalWidth <= labelWidth)
	{
		return geometry;
	}

	draw->AddRectFilled(origin, geometry.contentMax, alternate ? IM_COL32(31, 34, 41, 255) : IM_COL32(38, 41, 49, 255));

	draw->AddLine(origin, {geometry.contentMax.x, origin.y}, IM_COL32(64, 68, 76, 255));

	// 판단 2. TRACK_LABEL_STYLE::CENTERED 상태에 들어온 경우의 동작은 DrawCenteredLabel 호출로 처리한다.
	if (labelStyle == TRACK_LABEL_STYLE::CENTERED)
	{
		DrawCenteredLabel(
			draw,
			origin,
			{geometry.contentMin.x - labelRightPadding, origin.y + rowHeight},
			labelColor,
			label);
	}
	else
	{
		draw->AddLine(geometry.contentMin, {geometry.contentMin.x, geometry.contentMax.y}, IM_COL32(64, 68, 76, 255));
		DrawTrackLabel(draw, origin, labelWidth - labelRightPadding, rowHeight, label, labelColor);
	}

	return geometry;
}

// 직접 행 기하를 정하는 기존 편집기를 위해 기본 상수는 유지한다.
// font 크기를 반영하는 호출자는 그리기와 hit test에 같은 계산 결과를 사용한다.
// 호출 위치 · CompositionTimeline::GetLaneHeight
inline float GetBoxHeight()
{
	const float padding = (std::max)(4.f, ImGui::GetStyle().FramePadding.y);
	return std::ceil((std::max)(32.f, ImGui::GetTextLineHeight() + padding * 2.f));
}

// 현재 ImGui 간격과 박스 높이에서 타임라인 레인 높이를 계산해 최소 간격을 보장한다.
inline float GetLaneHeight()
{
	const float spacing = (std::max)(6.f, ImGui::GetStyle().ItemSpacing.y);
	return std::ceil((std::max)(38.f, GetBoxHeight() + spacing));
}

inline constexpr ImU32 StageColor = IM_COL32(96, 96, 112, 255);
inline constexpr ImU32 AnimationColor = IM_COL32(72, 128, 200, 255);
inline constexpr ImU32 LogicColor = IM_COL32(196, 118, 64, 255);
inline constexpr ImU32 SummonColor = IM_COL32(88, 156, 116, 255);
inline constexpr ImU32 WorldColor = IM_COL32(84, 132, 196, 255);
inline constexpr ImU32 SceneProfileColor = IM_COL32(156, 108, 196, 255);
inline constexpr ImU32 PresentationColor = IM_COL32(94, 165, 151, 255);
inline constexpr ImU32 StageLabelColor = IM_COL32_WHITE;
inline constexpr ImU32 AnimationLabelColor = IM_COL32(240, 188, 98, 255);
inline constexpr ImU32 LogicLabelColor = IM_COL32(236, 170, 110, 255);
inline constexpr ImU32 SummonLabelColor = IM_COL32(150, 220, 180, 255);
inline constexpr ImU32 WorldLabelColor = IM_COL32(150, 190, 240, 255);
inline constexpr ImU32 SceneProfileLabelColor = IM_COL32(200, 170, 240, 255);
inline constexpr ImU32 PresentationLabelColor = IM_COL32(180, 210, 200, 255);

// 표시 행 번호는 저장 ID가 아니다. 호출자가 actor/slot별 입력 목록을 나눠 전달한다.
// WorldObjectTool.cpp의 CWorldObjectTool::Render_TimelineRows에서 참조하는 자료형이다.
struct DISPLAY_INTERVAL
{
	string occurrenceId;
	double startMs = 0., durationMs = 0.;
	double tailMs = 0.;
	string groupId;
};
// CompositionTimeline::AllocateDisplayRows에서 지역 선언에 쓰는 형식이다.
struct DISPLAY_GROUP
{
	string groupId;
	double startMs = 0., endMs = 0.;
	size_t firstRow = 0u, rowCount = 0u;
};
// occurrenceRows는 표시할 행을 찾는 인덱스이고 groups는 group 기하를 순회할 값 목록이다. 둘 다 다시 만들 수 있는 화면 파생 값이다.
// CompositionTimeline::AllocateDisplayRows에서 지역 선언에 쓰는 형식이다.
struct DISPLAY_LAYOUT
{
	unordered_map<string, size_t> occurrenceRows;
	vector<DISPLAY_GROUP> groups;
	size_t rowCount = 1u;
};

// intervals를 값으로 받아 함수가 소유한 vector를 정렬한다. lvalue는 복사하고, 현재 호출자처럼 std::move로 넘기면 버퍼 소유권을 옮긴다.
// 시작순 stable_sort 뒤 group 안의 첫 빈 행을 찾고, group 전체를 연속된 행 묶음에 배치한다. rowEnds는 각 행이 다시 비는 ms다.
// hash map은 ID를 찾는 용도이며 반복 순서에 의존하지 않는다. 행 탐색은 선형이므로 모든 입력에서 최적 시간·최소 행 수를 보장하는 알고리즘은 아니다.
// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_TimelineRows (반환값을 layout에 저장)
inline DISPLAY_LAYOUT AllocateDisplayRows(vector<DISPLAY_INTERVAL> intervals, const double minimumBoxMs)
{
	// 저장된 group의 전체 시간 범위가 연속된 행 묶음을 예약한다.
	// group 내부에서 시간이 겹치는 항목은 서로 다른 hit-test 행에 배치하며 저작 시각은 바꾸지 않는다.
	std::stable_sort(
		intervals.begin(),
		intervals.end(),
		[](const auto& a, const auto& b)
		{
			return a.startMs < b.startMs;
		});

	// CompositionTimeline::AllocateDisplayRows의 units에서 span, memberRows를 함께 보관한다.
	struct UNIT
	{
		DISPLAY_GROUP span;
		vector<pair<string, size_t>> memberRows;
		vector<double> rowEnds;
	};

	vector<UNIT> units;

	unordered_map<string, size_t> groupUnits;

	// 판단 1. units에 넣을 값은 intervals의 각 항목에서 가져온다.
	for (const auto& interval : intervals)
	{
		size_t unitIndex = units.size();

		if (!interval.groupId.empty())
		{
			const auto [found, inserted] = groupUnits.emplace(interval.groupId, unitIndex);
			unitIndex = found->second;
		}
		if (unitIndex == units.size())
		{
			UNIT unit;
			unit.span.groupId = interval.groupId;
			unit.span.startMs = interval.startMs;
			units.push_back(std::move(unit));
		}
		auto& unit = units[unitIndex];
		const auto end = interval.startMs + (std::max)(interval.durationMs, minimumBoxMs) + interval.tailMs;
		size_t row = 0u;
		while (row < unit.rowEnds.size() && unit.rowEnds[row] > interval.startMs)
		{
			++row;
		}

		if (row == unit.rowEnds.size())
		{
			unit.rowEnds.push_back(end);
		}
		else
		{
			unit.rowEnds[row] = end;
		}

		unit.span.endMs = (std::max)(unit.span.endMs, end);
		unit.memberRows.emplace_back(interval.occurrenceId, row);
	}

	DISPLAY_LAYOUT layout;

	vector<double> rowEnds;

	for (auto& unit : units)
	{
		unit.span.rowCount = unit.rowEnds.size();
		size_t first = 0u;
		for (;; ++first)
		{
			bool available = true;
			for (size_t offset = 0u; offset < unit.span.rowCount && first + offset < rowEnds.size(); ++offset)
			{
				if (rowEnds[first + offset] > unit.span.startMs)
				{
					available = false;
					break;
				}
			}
			if (available)
			{
				break;
			}
		}
		rowEnds.resize((std::max)(rowEnds.size(), first + unit.span.rowCount), 0u);

		for (size_t offset = 0u; offset < unit.span.rowCount; ++offset)
		{
			rowEnds[first + offset] = unit.span.endMs;
		}

		for (const auto& [id, row] : unit.memberRows)
		{
			layout.occurrenceRows.emplace(id, first + row);
		}

		unit.span.firstRow = first;

		if (!unit.span.groupId.empty())
		{
			layout.groups.push_back(std::move(unit.span));
		}
	}

	layout.rowCount = (std::max)(size_t{1u}, rowEnds.size());

	return layout;
}

// 드래그 사각 선택은 label ID가 아니라 실제 그린 box 사각형으로 검사한다. 짧은 point box도 포함한다.
// 호출 위치 · CompositionTimeline::BOX_RECT::Hits_Box (boxMin에 box.min 전달)
// anchor의 x·y 값을 입력으로 사용한다.
inline bool MarqueeIntersectsBox(const ImVec2 anchor, const ImVec2 pointer, const ImVec2 boxMin, const ImVec2 boxMax)
{
	// 판단 1. anchor.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(anchor.x) || !std::isfinite(anchor.y) || !std::isfinite(pointer.x) ||
		!std::isfinite(pointer.y) || !std::isfinite(boxMin.x) || !std::isfinite(boxMin.y) || !std::isfinite(boxMax.x) ||
		!std::isfinite(boxMax.y) || boxMax.x <= boxMin.x || boxMax.y <= boxMin.y)
	{
		return false;
	}

	return boxMax.x >= (std::min)(anchor.x, pointer.x) && boxMin.x <= (std::max)(anchor.x, pointer.x) &&
		   boxMax.y >= (std::min)(anchor.y, pointer.y) && boxMin.y <= (std::max)(anchor.y, pointer.y);
}

enum class BoxGesture : uint8_t
{
	MOVE,
	TRIM_START,
	TRIM_END
};

// 행 hover·편집 권한·drag 시작 상태는 호출자가 소유한다.
// 짧은 box의 시간상 끝점도 잡을 수 있도록 box 바깥의 거리까지 검사한다.
// 양 끝 손잡이가 겹치면 가까운 쪽을, 거리가 같으면 끝 손잡이를 고른다.
// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_TimelineRows (allowStart에 box.left 전달)
inline BoxGesture HitBoxGesture(
	const float mouseX,
	const float startX,
	const float endX,
	const float edgeWidth,
	const bool allowStart,
	const bool allowEnd)
{
	// 판단 1. mouseX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(mouseX) || !std::isfinite(startX) || !std::isfinite(endX) || !std::isfinite(edgeWidth) ||
		endX < startX || edgeWidth < 0.f)
	{
		return BoxGesture::MOVE;
	}
	const float startDistance = std::abs(mouseX - startX);
	const float endDistance = std::abs(mouseX - endX);
	const bool start = allowStart && startDistance <= edgeWidth;
	const bool end = allowEnd && endDistance <= edgeWidth;
	if (end && (!start || endDistance <= startDistance))
	{
		return BoxGesture::TRIM_END;
	}
	return start ? BoxGesture::TRIM_START : BoxGesture::MOVE;
}

// 순차 playlist는 항목마다 독립적인 재생 시작 offset을 저장하지 않는다.
// 시작 trim은 delta에 따라 원본 시작점을 앞뒤로 옮기며 원본 끝점을 유지한다. 뒤 slot의 배치는 호출자가 적용한다.
// 끝 trim은 원본 끝점만 바꾼다. Stage 시간의 최종 적용은 호출자가 담당한다.
// wallDeltaMs는 화면에서 이동한 재생 시간(ms), playRate를 곱한 delta는 원본 clip 시간(ms)이다.
// 출력 참조는 모든 입력 검증 뒤에만 쓴다. false면 호출자가 가진 이전 시작/길이를 유지할 수 있다.
// 호출 위치 · ValtanActionWorkbench_Timeline.cpp의 CValtanActionWorkbench::Trim_AnimationOccurrence
inline bool TrimSequentialSourceWindow(
	const uint32_t sourceStartMs,
	const uint32_t sourcePlayMs,
	const uint32_t nativeDurationMs,
	const double playRate,
	const bool startEdge,
	const int64_t wallDeltaMs,
	uint32_t& nextStartMs,
	uint32_t& nextPlayMs)
{
	// 판단 1. playRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(playRate) || playRate < .01 || playRate > 16.0 || !nativeDurationMs ||
		nativeDurationMs > 600000u || sourceStartMs >= nativeDurationMs ||
		sourcePlayMs > nativeDurationMs - sourceStartMs)
	{
		return false;
	}
	const uint32_t sourceEnd = sourcePlayMs ? sourceStartMs + sourcePlayMs : nativeDurationMs;
	const auto delta =
		std::llround(static_cast<double>((std::clamp)(wallDeltaMs, int64_t{-600000}, int64_t{600000})) * playRate);
	const auto begin = startEdge ? (std::clamp)(int64_t(sourceStartMs) + delta, int64_t{0}, int64_t(sourceEnd) - 1)
								 : int64_t(sourceStartMs);
	const auto end =
		startEdge ? int64_t(sourceEnd) : (std::clamp)(int64_t(sourceEnd) + delta, begin + 1, int64_t(nativeDurationMs));
	nextStartMs = static_cast<uint32_t>(begin);
	nextPlayMs = static_cast<uint32_t>(end - begin);
	return true;
}

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence
// min의 x·y 값을 입력으로 사용한다.
inline void DrawRuler(
	ImDrawList* draw, const ImVec2 min, const ImVec2 max, const uint32_t durationMs, const float pxPerSecond)
{
	if (nullptr == draw || !std::isfinite(pxPerSecond) || pxPerSecond <= 0.f || max.x <= min.x || max.y <= min.y)
	{
		return;
	}

	draw->PushClipRect(min, max, true);
	draw->AddRectFilled(min, max, IM_COL32(31, 34, 40, 255));
	const float visibleMinX = draw->GetClipRectMin().x;
	const float visibleMaxX = draw->GetClipRectMax().x;
	if (visibleMaxX > visibleMinX)
	{
		// 판단 1. 일반 zoom에서는 기존 발탄 눈금 간격을 유지한다.
		// 낮은 zoom에서는 눈금 간격을 넓혀 긴 시간 범위도 두 보스 편집기에서 읽을 수 있게 한다.
		uint64_t tickMs = pxPerSecond >= 180.f ? 500u : 1000u;
		while (tickMs < (std::numeric_limits<uint32_t>::max)() &&
			   static_cast<double>(tickMs) * pxPerSecond * 0.001 < 64.0)
		{
			tickMs *= 2u;
		}
		const double scale = static_cast<double>(pxPerSecond) * 0.001;
		const double startMs =
			(std::clamp)((static_cast<double>(visibleMinX) - min.x) / scale, 0.0, static_cast<double>(durationMs));
		const double endMs =
			(std::clamp)((static_cast<double>(visibleMaxX) - min.x) / scale, 0.0, static_cast<double>(durationMs));
		const auto firstTick = static_cast<uint64_t>(startMs / tickMs);
		const auto lastTick = static_cast<uint64_t>(endMs / tickMs);
		for (uint64_t tick = firstTick; tick <= lastTick; ++tick)
		{
			const uint64_t clockMs = tick * tickMs;
			const float x = min.x + static_cast<float>(clockMs * scale);
			draw->AddLine(ImVec2(x, min.y), ImVec2(x, max.y), IM_COL32(91, 96, 108, 255));
			char label[32]{};
			std::snprintf(label, sizeof(label), "%u ms", static_cast<unsigned>(clockMs));
			draw->AddText(ImVec2(x + 3.f, min.y + 3.f), IM_COL32(200, 204, 212, 255), label);
		}
	}
	draw->PopClipRect();
}

// 기하와 종류별 색은 호출자가 전달한다. 이 함수는 hit item을 등록하거나
// 저작 데이터를 바꾸지 않으며 두 Workbench의 stable ID 소유권도 바꾸지 않는다.
// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence
// min의 x·y 값을 입력으로 사용한다.
inline void DrawBox(
	ImDrawList* draw,
	const ImVec2 min,
	const ImVec2 max,
	const ImU32 fill,
	const bool selected,
	const char* label,
	const bool leftGrip = true,
	const bool rightGrip = true)
{
	if (nullptr == draw || max.x <= min.x || max.y <= min.y)
	{
		return;
	}
	const auto clipMin = draw->GetClipRectMin(), clipMax = draw->GetClipRectMax();
	// 판단 1. 선택 테두리는 box 바깥까지 그려진다. hit item의 등록과 처리는 계속 호출자가 담당한다.
	if (max.x + 2.f < clipMin.x || min.x - 2.f > clipMax.x || max.y + 2.f < clipMin.y || min.y - 2.f > clipMax.y)
	{
		return;
	}
	draw->AddRectFilled(min, max, fill, 3.f);
	if (selected)
	{
		draw->AddRect(min, max, IM_COL32(255, 224, 92, 255), 3.f, 0, 2.f);
	}

	const float gripInsetX = (std::min)(3.f, (max.x - min.x) * 0.25f);
	const float gripInsetY = (std::min)(3.f, (max.y - min.y) * 0.25f);
	if (leftGrip)
	{
		draw->AddLine(
			ImVec2(min.x + gripInsetX, min.y + gripInsetY),
			ImVec2(min.x + gripInsetX, max.y - gripInsetY),
			IM_COL32_WHITE);
	}
	if (rightGrip)
	{
		draw->AddLine(
			ImVec2(max.x - gripInsetX, min.y + gripInsetY),
			ImVec2(max.x - gripInsetX, max.y - gripInsetY),
			IM_COL32_WHITE);
	}

	const float textMinX = min.x + (leftGrip ? 7.f : 4.f);
	const float textMaxX = max.x - (rightGrip ? 6.f : 1.f);
	if (nullptr != label && textMaxX > textMinX)
	{
		const ImVec4 clip(textMinX, min.y, textMaxX, max.y);
		const float textY = min.y + (std::max)(1.f, (max.y - min.y - ImGui::GetTextLineHeight()) * 0.5f);
		draw->AddText(nullptr, 0.f, ImVec2(textMinX, textY), IM_COL32(247, 247, 249, 255), label, nullptr, 0.f, &clip);
	}
}

enum class MARQUEE_HIT
{
	INTERSECTION,
	WHOLE_TIME_RANGE
};
enum class BOX_TIME_POLICY
{
	CONTAINED,
	WORLD_TAIL,
	FREE_PREVIEW,
	TRIM_SOURCE_IN
};

// 표시 행의 픽셀 사각형은 클릭, 범위 선택과 실제 박스를 그리는 단계가 공유한다.
// 이 값에는 저작 행 포인터가 없다. 도메인 편집기는 자신의 stable ID를 별도로 보관한다.
// KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_BundleTimeline에서 지역 선언에 쓰고, CompositionTimeline.h의 CompositionTimeline::Render_Box에서 매개변수로 받는다.
struct BOX_RECT final
{
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_BundleTimeline (반환값을 rect에 저장)
	// topLeft의 x·y 값을 입력으로 사용한다.
	static BOX_RECT From_Size(const ImVec2 topLeft, const ImVec2 size)
	{
		return {topLeft, {topLeft.x + size.x, topLeft.y + size.y}};
	}

	// 호출 위치 · CompositionSequencer.cpp의 CCompositionSequencer::Render
	// a의 x·y 값을 입력으로 사용한다.
	static BOX_RECT From_Corners(const ImVec2 a, const ImVec2 b)
	{
		return {{(std::min)(a.x, b.x), (std::min)(a.y, b.y)}, {(std::max)(a.x, b.x), (std::max)(a.y, b.y)}};
	}

	// hit box가 짧아도 발탄은 접촉하면 선택한다. 쿠크는 긴 encounter 전체를 함께
	// 선택하지 않도록 시간축을 전부 포함하고 수직축의 내부가 겹칠 때만 선택한다.
	// 호출 위치 · CompositionSequencer.cpp의 CCompositionSequencer::Render
	bool Hits_Box(const BOX_RECT& box, const MARQUEE_HIT policy) const
	{
		if (policy == MARQUEE_HIT::WHOLE_TIME_RANGE)
		{
			return min.x <= box.min.x && max.x >= box.max.x && max.y > box.min.y && min.y < box.max.y;
		}
		return MarqueeIntersectsBox(min, max, box.min, box.max);
	}

	// 호출 위치 · CompositionSequencer.cpp의 CCompositionSequencer::Render
	// 입력 fill와 min, max를 draw.AddRectFilled에 전달한다. draw가 해당 처리를 맡는다.
	void Render_Marquee(ImDrawList& draw, const ImU32 fill) const
	{
		draw.AddRectFilled(min, max, fill);
		draw.AddRect(min, max, IM_COL32(110, 185, 255, 230));
	}
	ImVec2 min, max;
};

// 하나의 연속 구간으로 편집할 수 있는 시퀀서 박스의 원래 시간과 미리보기 시간이다.
// signed ms는 발탄의 캔버스 왼쪽 바깥 미리보기를 허용한다. 저장 타입은 문서별 adapter가 검증한다.
// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Preview_CompositionDrag에서 지역 선언에 쓰고, CompositionTimeline.h의 CompositionTimeline::Update_BoxWindow에서 매개변수로 받는다.
struct BOX_TIME_WINDOW final
{
	int64_t startMs, durationMs;
};

// 드래그 중에는 값 후보만 계산한다. Effect와 쿠크는 문서 끝까지만 이동하고,
// 발탄은 화면에 자유롭게 후보를 표시한 뒤 release 시 해당 stage·source 단위로 검증한다.
// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Preview_CompositionDrag
inline BOX_TIME_WINDOW Update_BoxWindow(
	const BoxGesture gesture,
	BOX_TIME_WINDOW origin,
	const int64_t deltaMs,
	const BOX_TIME_POLICY policy,
	const int64_t timelineEndMs = 0)
{
	const bool bounded = policy == BOX_TIME_POLICY::CONTAINED || policy == BOX_TIME_POLICY::WORLD_TAIL;
	const bool trimSourceStart = policy == BOX_TIME_POLICY::TRIM_SOURCE_IN && gesture == BoxGesture::TRIM_START;
	const auto delta = (std::clamp)(deltaMs, -int64_t{UINT32_MAX}, int64_t{UINT32_MAX});
	// 판단 1. BoxGesture::MOVE 상태에서는 호출자에게 origin를 반환한다.
	if (gesture == BoxGesture::MOVE)
	{
		origin.startMs += delta;
		if (bounded)
		{
			origin.startMs =
				(std::clamp)(origin.startMs,
							 int64_t{0},
							 (std::max)(int64_t{0},
										policy == BOX_TIME_POLICY::WORLD_TAIL ? timelineEndMs
																			  : timelineEndMs - origin.durationMs));
		}
		return origin;
	}

	if (gesture == BoxGesture::TRIM_START && !trimSourceStart)
	{
		// 시작을 자를 때 재생 끝점은 고정한다. 길이가 0인 읽기 전용 point도 하한 1ms로 그릴 수 있다.
		auto trim = (std::min)(delta, origin.durationMs - 1);
		if (bounded)
		{
			trim = (std::max)(trim, -origin.startMs);
		}
		return {origin.startMs + trim, origin.durationMs - trim};
	}

	origin.durationMs = (std::max)(int64_t{1}, origin.durationMs + (trimSourceStart ? -delta : delta));
	if (policy == BOX_TIME_POLICY::CONTAINED)
	{
		origin.durationMs = (std::min)(origin.durationMs, (std::max)(int64_t{1}, timelineEndMs - origin.startMs));
	}
	return origin;
}

// 이미 선택한 여러 박스를 누르면 이동 중 전체 선택을 유지한다.
// modifier 입력과 문서별로 우선권이 있는 trim은 호출자가 전달하여 독립적으로 처리한다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Update_TimelineBoxSelection (반환값을 keep에 저장)
inline bool Keep_BoxSelection(
	const bool additive, const bool canDragSelection, const size_t selectedCount, const bool hitSelected)
{
	return !additive && canDragSelection && selectedCount > 1u && hitSelected;
}

enum class BOX_DISPLAY
{
	TIME_INTERVAL,
	FLOW_ENTRY,
	OFFSET_BAR
};

// 실제 시퀀서와 빙고 Parent가 사용하는 표시 경로다. hit item은 문서가 정한 ID stack
// 안에서 등록한다. 발탄은 lane에서 입력을 하나만 받아 겹침과 짧은 collider 손잡이를 처리한다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_BundleTimeline (topLeft에 rect.min 전달)
inline bool Register_Box(const char* widgetId, const ImVec2 topLeft, const ImVec2 size)
{
	ImGui::SetCursorScreenPos(topLeft);
	return ImGui::InvisibleButton(widgetId, size);
}

// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer
// display 값이 BOX_DISPLAY::TIME_INTERVAL와 같은 경우 이 단계에서 반환한다. 입력 color와 rect.min, rect.max를 draw->AddRectFilled에 전달한다. draw가 해당 처리를 맡는다.
inline void Render_Box(
	ImDrawList* draw,
	const BOX_RECT& rect,
	const ImU32 color,
	const bool selected,
	const char* label,
	const bool leftGrip = true,
	const bool rightGrip = true,
	const BOX_DISPLAY display = BOX_DISPLAY::TIME_INTERVAL)
{
	// 판단 1. draw의 멤버 AddRectFilled에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!draw)
	{
		return;
	}
	// 판단 2. BOX_DISPLAY::TIME_INTERVAL 상태에 들어온 경우의 동작은 DrawBox 호출로 처리한다.
	if (display == BOX_DISPLAY::TIME_INTERVAL)
	{
		DrawBox(draw, rect.min, rect.max, color, selected, label, leftGrip, rightGrip);
		return;
	}
	if (display == BOX_DISPLAY::OFFSET_BAR)
	{
		draw->AddRectFilled(rect.min, rect.max, color, 2.f);
		return;
	}

	draw->AddRectFilled(rect.min, rect.max, color, 4.f);
	draw->AddRect(
		rect.min,
		rect.max,
		selected ? IM_COL32(255, 215, 80, 255) : IM_COL32(100, 130, 150, 255),
		4.f,
		0,
		selected ? 2.f : 1.f);
	draw->PushClipRect(rect.min, rect.max, true);
	draw->AddText(
		nullptr,
		ImGui::GetFontSize(),
		{rect.min.x + 8.f, rect.min.y + 6.f},
		IM_COL32_WHITE,
		label,
		nullptr,
		rect.max.x - rect.min.x - 16.f);
	draw->PopClipRect();
}

NS_END
