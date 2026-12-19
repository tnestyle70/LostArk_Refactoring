// 선택한 프레임의 CPU·GPU 시계를 각각 보존하면서 범위와 선택 구간을 표시한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "ProfilerTool.h"
#include <cstdio>

NS_BEGIN(Client)
// 대표 호출 위치 · ProfilerTool_Threads.cpp의 CProfilerTool::Render_Threads
// false 값을 m_bTimelineRefresh에 기록한다.
bool CProfilerTool::Refresh_RecentFrames(Engine::CProfiler& profiler, bool force)
{
	if (!force && !m_bTimelineRefresh)
	{
		return false;
	}

	// Engine::CProfilerScope scope(&profiler, "Profiler.Timeline.Snapshot");
	const size_t window = static_cast<size_t>(
		(std::clamp)(m_iWindowFrameInput, 1, static_cast<int32_t>(Engine::CProfiler::MAX_HISTORY_FRAMES)));

	m_RecentFrameSnapshot = profiler.Snapshot((std::max)(size_t{120}, window));
	m_bTimelineRefresh = false;

	if (m_bTimelineFollow)
	{
		m_iTimelineBuiltFrame = -1;
	}

	return true;
}

// 호출 위치 · CProfilerTool::Render_Timeline
// m_bTimelineFollow이면 m_RecentFrameSnapshot 값을 선택하고 그 밖에는 m_TimelineSnapshot 값을 돌려준다.
const Engine::FProfilerCaptureSnapshot& CProfilerTool::Timeline_Snapshot() const
{
	return m_bTimelineFollow ? m_RecentFrameSnapshot : m_TimelineSnapshot;
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
void CProfilerTool::Render_Timeline(Engine::CProfiler& profiler)
{
	// CPU는 QPC 기준, GPU는 query 기준의 독립 상대축이다. 고정한 pending GPU를 다른 프레임 결과로 대체하거나 두 축을 동기화된 시각으로 해석하지 않는다.
	bool follow = m_bTimelineFollow;
	const bool followChanged = ImGui::Checkbox("자동 갱신###TimelineFollow", &follow);

	if (followChanged)
	{
		if (!follow)
		{
			Freeze_Timeline();
		}
		else
		{
			m_bTimelineFollow = true;
			m_bTimelineRefresh = true;
		}
	}

	Continue_ControlRow("새로고침");

	const bool refresh = ImGui::Button("새로고침###TimelineRefresh");

	Continue_ControlRow("GPU 완료 우선", ImGui::GetFrameHeight());

	const bool modeChanged = ImGui::Checkbox("GPU 완료 우선###TimelinePreferGpu", &m_bTimelinePreferGpu);

	if (m_bTimelineFollow || refresh || Timeline_Snapshot().Frames.empty())
	{
		const bool updated = Refresh_RecentFrames(profiler, refresh);

		if (!m_bTimelineFollow)
		{
			m_TimelineSnapshot = m_RecentFrameSnapshot;
		}

		if (updated || refresh || followChanged || modeChanged || m_iTimelineFrame < 0 || m_iTimelineBuiltFrame < 0)
		{
			m_iTimelineFrame = ProfilerLatestObservableFrame(Timeline_Snapshot(), m_bTimelinePreferGpu);
			m_iTimelineBuiltFrame = -1;
			m_iTimelineSelectedEvent = -1;
		}
	}

	if (Timeline_Snapshot().Frames.empty())
	{
		ImGui::TextUnformatted("완료 프레임 대기 중");
		return;
	}

	ImGui::TextUnformatted("프레임 선택");
	ImGui::SetNextItemWidth(-1.f);
	m_iTimelineFrame = (std::clamp)(m_iTimelineFrame, 0, static_cast<int>(Timeline_Snapshot().Frames.size()) - 1);

	if (ImGui::SliderInt(
			"##TimelineFrame",
			&m_iTimelineFrame,
			0,
			static_cast<int>(Timeline_Snapshot().Frames.size()) - 1))
	{
		Freeze_Timeline();
	}

	const auto& snapshot = Timeline_Snapshot();
	const auto& frame = snapshot.Frames[static_cast<size_t>(m_iTimelineFrame)];

	if (m_iTimelineBuiltFrame != m_iTimelineFrame)
	{
		m_TimelineEvents = ProfilerBuildTimelineEvents(frame, snapshot.TicksPerSecond);
		m_CpuTimelineView = {0.0, (std::max)(0.01, frame.CpuFrameMs)};
		m_GpuTimelineView = {0.0, (std::max)(0.01, frame.GpuFrameMs)};
		m_iTimelineBuiltFrame = m_iTimelineFrame;
		m_iTimelineSelectedEvent = -1;
	}

	const double covered = ProfilerMainCoveredMs(frame, snapshot.MainThreadId, snapshot.TicksPerSecond);
	ImGui::Text(
		"선택 #%llu / 최근 CPU 완료 #%llu | %llu 프레임 지연 | %s",
		static_cast<unsigned long long>(frame.FrameNumber),
		static_cast<unsigned long long>(snapshot.Frames.back().FrameNumber),
		static_cast<unsigned long long>(snapshot.Frames.back().FrameNumber - frame.FrameNumber),
		m_bTimelineFollow ? (m_bTimelinePreferGpu ? "GPU 유효 완료 우선" : "최신 CPU 완료") : "수동 고정");
	ImGui::Text(
		"프레임 #%llu | CPU %.3f ms | GPU %s | 메인 scope 합집합 %.3f ms / 구간 밖 %.3f ms",
		static_cast<unsigned long long>(frame.FrameNumber),
		frame.CpuFrameMs,
		ComparisonGpuStatus(frame.GpuStatus),
		covered,
		(std::max)(0.0, frame.CpuFrameMs - covered));
	ImGui::Text(
		"상세 %s | CPU 표본 누락 %llu / GPU 패스 누락 %u / 메시 draw 누락 %llu",
		frame.DetailedCpuScopes ? "ON" : "OFF",
		static_cast<unsigned long long>(frame.DroppedCpuScopes),
		frame.DroppedGpuScopes,
		static_cast<unsigned long long>(frame.DroppedMeshDraws));

	// 판단 1. 상세는 사용자가 펼쳤을 때만 높이를 차지해 구간 선택이 그래프를 화면 밖으로 밀지 않게 한다.
	if (m_iTimelineSelectedEvent >= 0 && static_cast<size_t>(m_iTimelineSelectedEvent) < m_TimelineEvents.size() &&
		ImGui::CollapsingHeader("선택 구간 상세###TimelineSelectionDetails"))
	{
		const auto& event = m_TimelineEvents[static_cast<size_t>(m_iTimelineSelectedEvent)];
		const char* name =
			event.NameId < snapshot.ScopeNames.size() ? snapshot.ScopeNames[event.NameId].c_str() : "<unknown>";

		ImGui::Separator();
		Scope_Label(name);
		ImGui::Text(
			"%s | thread %u / depth %u | [%.3f, %.3f] ms | 전체 %.3f ms%s",
			event.Gpu ? "GPU 상대축" : "CPU QPC 상대축",
			event.ThreadId,
			event.Depth,
			event.BeginMs,
			event.EndMs,
			event.EndMs - event.BeginMs,
			event.CrossFrame ? " | CPU 프레임 경계 밖 포함" : "");

		if (event.SelfKnown)
		{
			ImGui::Text("관측 self %.3f ms (순수 연산 시간 아님)", event.SelfMs);
		}
		else
		{
			ImGui::TextDisabled("Self 미계측: 표본 · 계층 · 경계 불완전");
		}

		if (event.Gpu)
		{
			ImGui::Text(
				"패스 포함 draw %llu | index %llu | mesh draw %llu | instanced 제출 %llu",
				static_cast<unsigned long long>(event.Draw.DrawCalls),
				static_cast<unsigned long long>(event.Draw.Indices),
				static_cast<unsigned long long>(event.Draw.MeshDrawCalls),
				static_cast<unsigned long long>(event.Draw.Instances));

			if (event.PipelineValid)
			{
				ImGui::Text(
					"PS %llu / VS %llu / IA 입력 정점 %llu",
					static_cast<unsigned long long>(event.PSInvocations),
					static_cast<unsigned long long>(event.VSInvocations),
					static_cast<unsigned long long>(event.IAVertices));
			}
			else
			{
				ImGui::TextDisabled("해당 패스 pipeline 통계 미계측");
			}
		}
		else
		{
			ImGui::TextDisabled("CPU 구간별 draw: 미계측");
		}

		if (ImGui::SmallButton("선택 구간 확대###FitTimelineEvent"))
		{
			auto& view = event.Gpu ? m_GpuTimelineView : m_CpuTimelineView;
			view = {event.BeginMs, (std::max)(0.001, event.EndMs - event.BeginMs)};
		}
	}

	ImGui::RadioButton("CPU + GPU###TimelineBoth", &m_iTimelineAxisMode, 0);
	Continue_ControlRow("CPU", ImGui::GetFrameHeight());
	ImGui::RadioButton("CPU###TimelineCpuOnly", &m_iTimelineAxisMode, 1);
	Continue_ControlRow("GPU", ImGui::GetFrameHeight());
	ImGui::RadioButton("GPU###TimelineGpuOnly", &m_iTimelineAxisMode, 2);
	Continue_ControlRow("조작 안내");
	ImGui::TextDisabled("조작 안내");

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Ctrl + 휠: 커서 기준 확대/축소\n눈금·빈 영역의 왼쪽 드래그 또는 중간 버튼 드래그: 시간 이동\n조작하면 현재 프레임 고정 · 자동 갱신으로 실시간 복귀\nCPU/GPU는 각각 독립된 상대 시간축");
	}

	// 한 축만 보면 남은 높이를 모두 사용한다. 작은 창은 최소 트랙 높이를 확보하고 기존 내용 스크롤에 맡긴다.
	const f32_t fAxisCount = m_iTimelineAxisMode == 0 ? 2.f : 1.f;
	const f32_t fPanelHeight =
		(std::max)(ImGui::GetTextLineHeightWithSpacing() * 8.f,
				   (ImGui::GetContentRegionAvail().y - ImGui::GetStyle().ItemSpacing.y * (fAxisCount - 1.f)) /
					   fAxisCount);

	if (m_iTimelineAxisMode != 2)
	{
		Render_TimelineAxis(false, frame, fPanelHeight);
	}

	if (m_iTimelineAxisMode != 1)
	{
		Render_TimelineAxis(true, frame, fPanelHeight);
	}
}

// Render_Timeline이 배분한 패널 높이 안에서 해당 축을 표시한다. 입력은 표시 범위와 고정 snapshot만
// 변경하며 GPU query/CPU 원본과 다른 축의 시계는 건드리지 않는다. 마우스 hit test도 같은 변환을 사용한다.
// 호출 위치 · CProfilerTool::Render_Timeline
void CProfilerTool::Render_TimelineAxis(bool gpu, const Engine::FProfilerFrame& frame, f32_t fPanelHeight)
{
	const auto& snapshot = Timeline_Snapshot();
	ImGui::PushID(gpu ? "GpuTimeline" : "CpuTimeline");

	const f32_t fPanelStartY = ImGui::GetCursorPosY();
	ImGui::SeparatorText(gpu ? "GPU · 상대 시간 ms" : "CPU · 상대 시간 ms");

	if (gpu && !frame.GpuValid)
	{
		ImGui::TextDisabled("%s: 해당 완료 프레임의 유효 GPU 시간 없음", ComparisonGpuStatus(frame.GpuStatus));
		ImGui::PopID();
		return;
	}

	if (!gpu && !snapshot.TicksPerSecond)
	{
		ImGui::TextDisabled("QPC 주파수 미계측");
		ImGui::PopID();
		return;
	}

	FProfilerTimelineView& view = gpu ? m_GpuTimelineView : m_CpuTimelineView;
	const size_t iAxis = gpu ? 1u : 0u;
	const f32_t laneHeight = ImGui::GetTextLineHeightWithSpacing() + 5.f;
	const f32_t labelWidth = (std::max)(100.f, ImGui::CalcTextSize("Worker 4294967295 / d99").x + 8.f);
	const f32_t headerHeight = ImGui::GetTextLineHeightWithSpacing() + 8.f;
	const f32_t fPreviousAxisWidth =
		m_fTimelineAxisWidths[iAxis] > 0.f
			? m_fTimelineAxisWidths[iAxis]
			: (std::max)(1.f, ImGui::GetContentRegionAvail().x - labelWidth - ImGui::GetStyle().ScrollbarSize - 5.f);
	f32_t fPixelsPerMs = static_cast<f32_t>(fPreviousAxisWidth / (std::max)(0.001, view.SpanMs));
	optional<f64_t> RequestedPixelsPerMs;
	ImGui::SetNextItemWidth(110.f);

	if (ImGui::DragFloat(
			"Zoom",
			&fPixelsPerMs,
			(std::max)(0.01f, fPixelsPerMs * 0.01f),
			0.001f,
			1000000.f,
			"%.2f px/ms",
			ImGuiSliderFlags_AlwaysClamp))
	{
		if (std::isfinite(fPixelsPerMs) && fPixelsPerMs > 0.f)
		{
			RequestedPixelsPerMs = fPixelsPerMs;
			Freeze_Timeline();
		}
	}

	const auto ChangeView = [&](const char_t* pLabel, f64_t fValue, bool_t bZoom)
	{
		Continue_ControlRow(pLabel);

		if (ImGui::SmallButton(pLabel))
		{
			Freeze_Timeline();

			if (bZoom)
			{
				view.Zoom(fValue);
			}
			else
			{
				view.Pan(fValue);
			}
		}
	};

	ChangeView("확대", 0.5, true);
	ChangeView("축소", 2.0, true);
	ChangeView("왼쪽", -0.25, false);
	ChangeView("오른쪽", 0.25, false);
	Continue_ControlRow("맞춤");

	// 판단 1. ‘맞춤’에 선택 입력이 들어온 프레임에만 Freeze_Timeline을 호출한다.
	if (ImGui::SmallButton("맞춤"))
	{
		Freeze_Timeline();
		view = {0.0, (std::max)(0.01, gpu ? frame.GpuFrameMs : frame.CpuFrameMs)};
	}

	Continue_ControlRow("범위");

	if (ImGui::SmallButton("범위"))
	{
		ImGui::OpenPopup("TimelineRange");
	}

	if (ImGui::BeginPopup("TimelineRange"))
	{
		ImGui::SetNextItemWidth(140.f);
		bool_t bRangeChanged = ImGui::InputDouble("시작 ms", &view.BeginMs, 0.0, 0.0, "%.3f");
		ImGui::SetNextItemWidth(140.f);
		bRangeChanged |= ImGui::InputDouble("폭 ms", &view.SpanMs, 0.0, 0.0, "%.3f");

		if (bRangeChanged)
		{
			Freeze_Timeline();
		}

		ImGui::EndPopup();
	}

	// 판단 2. view.BeginMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(view.BeginMs))
	{
		view.BeginMs = 0.0;
	}

	if (!std::isfinite(view.SpanMs))
	{
		view.SpanMs = 16.6667;
	}

	view.BeginMs = (std::clamp)(view.BeginMs, -3600000.0, 3600000.0);
	view.SpanMs = (std::clamp)(view.SpanMs, 0.001, 3600000.0);

	using FLane = pair<uint32_t, uint32_t>;
	vector<FLane> lanes;

	// 판단 3. lanes에 넣을 값은 m_TimelineEvents의 각 항목에서 가져온다.
	for (const FProfilerTimelineEvent& event : m_TimelineEvents)
	{
		if (event.Gpu == gpu &&
			std::find(lanes.begin(), lanes.end(), FLane{event.ThreadId, event.Depth}) == lanes.end())
		{
			lanes.emplace_back(event.ThreadId, event.Depth);
		}
	}

	std::sort(
		lanes.begin(),
		lanes.end(),
		[&](const FLane& a, const FLane& b)
		{
			if ((a.first == snapshot.MainThreadId) != (b.first == snapshot.MainThreadId))
			{
				return a.first == snapshot.MainThreadId;
			}

			return a < b;
		});

	if (lanes.empty())
	{
		ImGui::TextDisabled("관측된 구간 없음");
		ImGui::PopID();
		return;
	}

	const f32_t fFooterHeight = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
	const f32_t fCanvasHeight = (std::max)(headerHeight + laneHeight * 3.f + ImGui::GetStyle().WindowPadding.y * 2.f,
										   fPanelHeight - (ImGui::GetCursorPosY() - fPanelStartY) - fFooterHeight);

	ImGui::BeginChild("Canvas", ImVec2(0.f, fCanvasHeight), true);

	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const f32_t width = (std::max)(1.f, ImGui::GetContentRegionAvail().x);
	const f32_t fLabelWidth = (std::min)(labelWidth, width * 0.4f);
	const f32_t axisWidth = (std::max)(1.f, width - fLabelWidth - 5.f);
	const f32_t height = headerHeight + laneHeight * static_cast<f32_t>(lanes.size());

	m_fTimelineAxisWidths[iAxis] = axisWidth;

	if (RequestedPixelsPerMs)
	{
		const f64_t fRequestedSpan = static_cast<f64_t>(axisWidth) / *RequestedPixelsPerMs;
		view.Zoom(fRequestedSpan / view.SpanMs);
	}

	// 트랙이 적어도 남는 캔버스 빈 공간 전체에서 시간 이동을 시작할 수 있다.
	const f32_t fInteractionHeight =
		(std::max)(height, ImGui::GetWindowSize().y - ImGui::GetStyle().WindowPadding.y * 2.f);

	ImGui::InvisibleButton(
		"##TimelineCanvas",
		ImVec2(width, fInteractionHeight),
		ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);

	const bool_t canvasHovered = ImGui::IsItemHovered();
	const bool_t bCanvasActive = ImGui::IsItemActive();
	const ImGuiIO& io = ImGui::GetIO();
	const ImVec2 mouse = io.MousePos;
	const ImVec2 visibleOrigin = ImGui::GetWindowPos();
	const ImVec2 visibleSize = ImGui::GetWindowSize();
	const f32_t fRulerTop = visibleOrigin.y + ImGui::GetStyle().WindowPadding.y;
	const f32_t fRowsTop = fRulerTop + headerHeight;
	const bool_t bOverTimeAxis = canvasHovered && mouse.x >= origin.x + fLabelWidth;

	// 판단 4. Ctrl+휠은 세로 스크롤에 전달하지 않고 커서의 상대 시각을 고정한 채 폭을 변경한다.
	if (bOverTimeAxis && io.KeyCtrl)
	{
		ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);

		if (io.MouseWheel != 0.f)
		{
			Freeze_Timeline();

			const f64_t fAnchor =
				(std::clamp)(static_cast<f64_t>((mouse.x - origin.x - fLabelWidth) / axisWidth), 0.0, 1.0);

			view.Zoom(std::pow(1.2, -static_cast<f64_t>(io.MouseWheel)), fAnchor);
		}
	}

	if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Left))
	{
		m_bTimelineBlankPan[iAxis] = false;
	}

	const bool_t bDragging =
		bCanvasActive && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) ||
						  (m_bTimelineBlankPan[iAxis] && ImGui::IsMouseDragging(ImGuiMouseButton_Left)));

	if (bDragging)
	{
		Freeze_Timeline();
		view.Pan(-static_cast<f64_t>(io.MouseDelta.x) / axisWidth);
		ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
	}

	view.BeginMs = (std::clamp)(view.BeginMs, -3600000.0, 3600000.0);

	ImDrawList* const draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(
		ImVec2(origin.x, fRulerTop),
		ImVec2(origin.x + width, visibleOrigin.y + visibleSize.y),
		IM_COL32(25, 29, 36, 255));
	draw->PushClipRect(ImVec2(origin.x, fRowsTop), ImVec2(origin.x + width, visibleOrigin.y + visibleSize.y), true);

	for (int32_t tick = 0; tick <= 5; ++tick)
	{
		const f32_t x = origin.x + fLabelWidth + axisWidth * (static_cast<f32_t>(tick) / 5.f);
		draw->AddLine(ImVec2(x, fRowsTop), ImVec2(x, visibleOrigin.y + visibleSize.y), IM_COL32(55, 60, 72, 255));
	}

	for (size_t lane = 0; lane < lanes.size(); ++lane)
	{
		const f32_t y = origin.y + headerHeight + laneHeight * static_cast<f32_t>(lane);

		if (y + laneHeight < fRowsTop || y > visibleOrigin.y + visibleSize.y)
		{
			continue;
		}

		char_t label[96];

		if (gpu)
		{
			std::snprintf(label, sizeof(label), "GPU / depth %u", lanes[lane].second);
		}
		else
		{
			std::snprintf(
				label,
				sizeof(label),
				"%s %u / d%u",
				lanes[lane].first == snapshot.MainThreadId ? "Main" : "Worker",
				lanes[lane].first,
				lanes[lane].second);
		}

		draw->PushClipRect(
			ImVec2(origin.x, fRowsTop),
			ImVec2(origin.x + (std::max)(0.f, fLabelWidth - 3.f), visibleOrigin.y + visibleSize.y),
			true);
		draw->AddText(ImVec2(origin.x + 3.f, y + 2.f), IM_COL32(205, 211, 220, 255), label);
		draw->PopClipRect();
		draw->AddLine(
			ImVec2(origin.x, y + laneHeight),
			ImVec2(origin.x + width, y + laneHeight),
			IM_COL32(49, 54, 65, 255));
	}

	draw->PopClipRect();

	int32_t hovered = -1;
	size_t clipped = 0, crossFrame = 0, filtered = 0;
	draw->PushClipRect(
		ImVec2(origin.x + fLabelWidth, fRowsTop),
		ImVec2(origin.x + width, visibleOrigin.y + visibleSize.y),
		true);

	for (size_t index = 0; index < m_TimelineEvents.size(); ++index)
	{
		const FProfilerTimelineEvent& event = m_TimelineEvents[index];

		if (event.Gpu != gpu)
		{
			continue;
		}

		const char_t* const name =
			event.NameId < snapshot.ScopeNames.size() ? snapshot.ScopeNames[event.NameId].c_str() : "<unknown>";

		if (!Contains_CaseInsensitive(name, m_Filter.data()) &&
			!Contains_CaseInsensitive(Scope_Description(name), m_Filter.data()))
		{
			++filtered;
			continue;
		}

		crossFrame += event.CrossFrame;

		const FProfilerTimelineClip clip = ProfilerClipTimeline(event.BeginMs, event.EndMs, view);

		if (!clip.Visible)
		{
			continue;
		}

		clipped += clip.LeftClipped || clip.RightClipped;

		const auto lane = std::find(lanes.begin(), lanes.end(), FLane{event.ThreadId, event.Depth});
		const f32_t y = origin.y + headerHeight + static_cast<f32_t>(lane - lanes.begin()) * laneHeight;

		if (y + laneHeight < fRowsTop || y > visibleOrigin.y + visibleSize.y)
		{
			continue;
		}

		const f32_t x1 = origin.x + fLabelWidth + static_cast<f32_t>(clip.BeginFraction) * axisWidth;
		const f32_t x2 =
			(std::max)(x1 + 1.f, origin.x + fLabelWidth + static_cast<f32_t>(clip.EndFraction) * axisWidth);
		const ImVec2 lo(x1, y + 2.f), hi(x2, y + laneHeight - 2.f);
		const ImU32 color = ImGui::ColorConvertFloat4ToU32(
			ImColor::HSV(static_cast<f32_t>((event.NameId * 47u) % 360u) / 360.f, .55f, .68f).Value);

		draw->AddRectFilled(lo, hi, color, 2.f);

		if (clip.LeftClipped || clip.RightClipped)
		{
			draw->AddRect(lo, hi, IM_COL32(255, 177, 60, 255), 2.f, 0, 2.f);
		}

		if (static_cast<int32_t>(index) == m_iTimelineSelectedEvent)
		{
			draw->AddRect(lo, hi, IM_COL32(255, 255, 255, 255), 2.f, 0, 2.f);
		}

		if (x2 - x1 > 35.f)
		{
			draw->PushClipRect(lo, hi, true);
			draw->AddText(ImVec2(x1 + 3.f, y + 3.f), IM_COL32(255, 255, 255, 255), name);
			draw->PopClipRect();
		}

		if (canvasHovered && mouse.y >= fRowsTop && mouse.x >= lo.x && mouse.x <= hi.x && mouse.y >= lo.y &&
			mouse.y <= hi.y)
		{
			hovered = static_cast<int32_t>(index);
		}
	}

	draw->PopClipRect();

	// 눈금은 세로 스크롤과 무관한 위치에 마지막으로 그려 깊은 호출 행에서도 읽을 수 있게 한다.
	draw->AddRectFilled(ImVec2(origin.x, fRulerTop), ImVec2(origin.x + width, fRowsTop), IM_COL32(32, 37, 45, 255));
	draw->PushClipRect(ImVec2(origin.x + fLabelWidth, fRulerTop), ImVec2(origin.x + width, fRowsTop), true);

	for (int32_t tick = 0; tick <= 5; ++tick)
	{
		const f32_t x = origin.x + fLabelWidth + axisWidth * (static_cast<f32_t>(tick) / 5.f);
		char_t text[48];
		std::snprintf(text, sizeof(text), "%.3f", view.BeginMs + view.SpanMs * static_cast<f64_t>(tick) / 5.0);

		const f32_t fTextX = tick == 5 ? x - ImGui::CalcTextSize(text).x : x;
		draw->AddText(ImVec2(fTextX, fRulerTop + 3.f), IM_COL32(190, 195, 205, 255), text);
	}

	draw->PopClipRect();

	if (bOverTimeAxis && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hovered < 0)
	{
		m_bTimelineBlankPan[iAxis] = true;
		Freeze_Timeline();
	}

	if (bOverTimeAxis && ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
	{
		Freeze_Timeline();
	}

	if (hovered >= 0 && !bDragging)
	{
		const FProfilerTimelineEvent& event = m_TimelineEvents[static_cast<size_t>(hovered)];
		const char_t* const name =
			event.NameId < snapshot.ScopeNames.size() ? snapshot.ScopeNames[event.NameId].c_str() : "<unknown>";

		ImGui::SetTooltip(
			"%s\n%s\n전체 %.3f ms | 시작 %.3f / 종료 %.3f\n클릭하여 선택·스냅샷 고정",
			Scope_Description(name),
			name,
			event.EndMs - event.BeginMs,
			event.BeginMs,
			event.EndMs);

		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			m_iTimelineSelectedEvent = hovered;
			Freeze_Timeline();
		}
	}

	ImGui::EndChild();
	ImGui::TextDisabled(
		"현재 축에서 잘림 %zu | CPU 프레임 경계 밖 포함 %zu | 검색으로 숨김 %zu",
		clipped,
		crossFrame,
		filtered);
	ImGui::PopID();
}

// 대표 호출 위치 · CProfilerTool::Render_Timeline
// false 값을 m_bTimelineFollow에 기록한다.
void CProfilerTool::Freeze_Timeline()
{
	if (m_bTimelineFollow)
	{
		m_TimelineSnapshot = m_RecentFrameSnapshot;
	}

	m_bTimelineFollow = false;
}
NS_END
