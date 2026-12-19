// 프로세스·시스템·GPU 샘플의 유효성을 유지하면서 차트와 행을 그린다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "ProfilerTool.h"
#include <cstdio>

NS_BEGIN(Client)
// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
void CProfilerTool::Render_Memory(Engine::CProfiler& profiler)
{
	// 같은 OS 조회를 여러 프레임이 재사용해도 표본은 한 번만 표시한다. 조회 실패는 0으로 연결하지 않고 RAM·commit·GPU segment를 합산하지 않는다.
	const double now = ImGui::GetTime();
	const bool refresh = ImGui::Button("메모리 표본 다시 읽기###MemoryRefresh");

	if (refresh || m_fLastMemoryRefresh < 0.0 || now - m_fLastMemoryRefresh >= 0.5)
	{
		profiler.Get_MemorySamples(Engine::CProfiler::MAX_HISTORY_FRAMES, m_MemorySamples);
		m_fLastMemoryRefresh = now;
	}

	ImGui::SameLine();
	ImGui::TextDisabled(
		"실제 OS 조회 %zu개 / 보관 최대 %zu 프레임",
		m_MemorySamples.size(),
		Engine::CProfiler::MAX_HISTORY_FRAMES);

	// 판단 1. m_MemorySamples에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (m_MemorySamples.empty())
	{
		ImGui::TextDisabled("OS 조회 표본 없음");
		return;
	}

	const auto& latest = m_MemorySamples.back();
	ImGui::Text(
		"최신 조회 frame #%llu | PID %u | 현재 기준 %.1f ms 전",
		static_cast<unsigned long long>(latest.SampleFrameNumber),
		latest.ProcessId,
		latest.AgeMs);

	if (latest.AdapterIdentityValid)
	{
		ImGui::Text(
			"Adapter LUID %08x:%08x / node %u",
			static_cast<unsigned>(latest.AdapterLuidHigh),
			latest.AdapterLuidLow,
			latest.AdapterNodeIndex);
	}
	else
	{
		ImGui::TextDisabled("Adapter identity 미계측");
	}

	// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##MemoryLatest", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
	{
		const auto row = [&](const char* label, EProfilerMemoryMetric metric)
		{
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(label);
			ImGui::TableNextColumn();
			MemoryValueCell(latest, metric);
		};

		ImGui::TableSetupColumn("최신 OS 조회 항목");
		ImGui::TableSetupColumn("MiB (실패는 미계측)");
		ImGui::TableHeadersRow();
		row("프로세스 전용 commit", EProfilerMemoryMetric::PrivateCommit);
		row("프로세스 현재 Working Set", EProfilerMemoryMetric::WorkingSet);
		row("프로세스 lifetime 최대 전용 commit", EProfilerMemoryMetric::PeakPrivateCommit);
		row("프로세스 lifetime 최대 Working Set", EProfilerMemoryMetric::PeakWorkingSet);
		row("시스템 전체 commit", EProfilerMemoryMetric::SystemCommit);
		row("시스템 commit 한도", EProfilerMemoryMetric::SystemLimit);
		row("시스템 가용 RAM", EProfilerMemoryMetric::SystemAvailable);
		row("DXGI Local 프로세스 사용량", EProfilerMemoryMetric::LocalUsage);
		row("DXGI Local 동적 예산", EProfilerMemoryMetric::LocalBudget);
		row("DXGI Non-local 프로세스 사용량", EProfilerMemoryMetric::NonLocalUsage);
		row("DXGI Non-local 동적 예산", EProfilerMemoryMetric::NonLocalBudget);
		ImGui::EndTable();
	}

	if (ImGui::CollapsingHeader("실제 조회 표본의 시간 변화", ImGuiTreeNodeFlags_DefaultOpen))
	{
		MemorySamplePlot(
			"Process",
			"프로세스 RAM·commit",
			"전용 commit",
			"Working Set",
			m_MemorySamples,
			profiler,
			EProfilerMemoryMetric::PrivateCommit,
			EProfilerMemoryMetric::WorkingSet);
		MemorySamplePlot(
			"Local",
			"DXGI Local segment",
			"프로세스 사용량",
			"동적 예산",
			m_MemorySamples,
			profiler,
			EProfilerMemoryMetric::LocalUsage,
			EProfilerMemoryMetric::LocalBudget);
		MemorySamplePlot(
			"NonLocal",
			"DXGI Non-local segment",
			"프로세스 사용량",
			"동적 예산",
			m_MemorySamples,
			profiler,
			EProfilerMemoryMetric::NonLocalUsage,
			EProfilerMemoryMetric::NonLocalBudget);
		MemorySamplePlot(
			"System",
			"시스템 commit",
			"전체 commit",
			"commit 한도",
			m_MemorySamples,
			profiler,
			EProfilerMemoryMetric::SystemCommit,
			EProfilerMemoryMetric::SystemLimit);
	}

	// 판단 3. ‘표본별 값·실패 확인’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::CollapsingHeader("표본별 값·실패 확인"))
	{
		// 판단 3-1. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
		if (ImGui::BeginTable(
				"##MemorySampleRows",
				8,
				TABLE_FLAGS | ImGuiTableFlags_ScrollX,
				ImVec2(0.f, 220.f),
				1250.f))
		{
			for (const char* label :
				 {"OS 조회 frame",
				  "현재 나이 ms",
				  "private MiB",
				  "WS MiB",
				  "Local 사용 MiB",
				  "Local 예산 MiB",
				  "시스템 commit MiB",
				  "시스템 가용 MiB"})
			{
				ImGui::TableSetupColumn(label);
			}

			ImGui::TableSetupScrollFreeze(1, 1);
			ImGui::TableHeadersRow();
			ImGuiListClipper clipper;
			clipper.Begin(static_cast<int>(m_MemorySamples.size()));

			while (clipper.Step())
			{
				for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
				{
					const auto& sample = m_MemorySamples[static_cast<size_t>(i)];
					ImGui::TableNextRow();
					ImGui::TableNextColumn();
					ImGui::Text("%llu", static_cast<unsigned long long>(sample.SampleFrameNumber));
					ImGui::TableNextColumn();
					ImGui::Text("%.1f", sample.AgeMs);

					for (const auto metric :
						 {EProfilerMemoryMetric::PrivateCommit,
						  EProfilerMemoryMetric::WorkingSet,
						  EProfilerMemoryMetric::LocalUsage,
						  EProfilerMemoryMetric::LocalBudget,
						  EProfilerMemoryMetric::SystemCommit,
						  EProfilerMemoryMetric::SystemAvailable})
					{
						ImGui::TableNextColumn();
						MemoryValueCell(sample, metric);
					}
				}
			}

			ImGui::EndTable();
		}
	}
}

// 호출 위치 · CProfilerTool::Render_Memory
void CProfilerTool::MemoryValueCell(const Engine::FProfilerMemoryStats& sample, Client::EProfilerMemoryMetric metric)
{
	const auto value = Client::ProfilerMemoryValue(sample, metric);

	if (value.Available)
	{
		ImGui::Text("%.1f", value.MiB);
	}
	else
	{
		ImGui::TextDisabled("미계측");
	}
}

// 호출 위치 · CProfilerTool::Render_Memory
// draw->AddRectFilled에 origin를 인자로 전달한다.
void CProfilerTool::MemorySamplePlot(
	const char* id,
	const char* title,
	const char* firstName,
	const char* secondName,
	const vector<Engine::FProfilerMemoryStats>& samples,
	Engine::CProfiler& profiler,
	Client::EProfilerMemoryMetric firstMetric,
	Client::EProfilerMemoryMetric secondMetric)
{
	ImGui::PushID(id);
	ImGui::TextUnformatted(title);

	// 판단 1. samples에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (samples.empty())
	{
		ImGui::TextDisabled("수집된 OS 조회 표본 없음");
		ImGui::PopID();
		return;
	}

	const ImU32 firstColor = IM_COL32(91, 177, 244, 255), secondColor = IM_COL32(136, 212, 139, 255);
	ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(firstColor), "%s", firstName);
	ImGui::SameLine();
	ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(secondColor), "%s", secondName);
	ImGui::SameLine();
	ImGui::TextDisabled("단위 MiB / x 실제 표본 시각 (s)");

	const auto origin = ImGui::GetCursorScreenPos();
	const float width = (std::max)(200.f, ImGui::GetContentRegionAvail().x), height = 100.f;
	const float left = origin.x + 64.f, right = origin.x + width - 8.f, top = origin.y + 7.f,
				bottom = origin.y + height - 22.f;

	ImGui::InvisibleButton("##MemoryChart", ImVec2(width, height));

	const bool hovered = ImGui::IsItemHovered();
	auto* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height), IM_COL32(25, 29, 36, 255));

	const auto firstTick = samples.front().SampleTick, lastTick = samples.back().SampleTick;
	const double seconds = (std::max)(0.001, profiler.Ticks_ToMs(lastTick - firstTick) / 1000.0);
	double maximum = 1.0;
	bool anyValid = false;

	for (const auto& sample : samples)
	{
		for (const auto metric : {firstMetric, secondMetric})
		{
			const auto value = Client::ProfilerMemoryValue(sample, metric);

			if (value.Available)
			{
				maximum = (std::max)(maximum, value.MiB);
				anyValid = true;
			}
		}
	}

	maximum *= 1.05;
	char number[64];
	std::snprintf(number, sizeof(number), "%.0f MiB", maximum);
	draw->AddText(ImVec2(origin.x + 2.f, top), IM_COL32(175, 182, 193, 255), number);
	draw->AddText(ImVec2(origin.x + 2.f, bottom - 12.f), IM_COL32(175, 182, 193, 255), "0");

	for (int tick = 0; tick <= 4; ++tick)
	{
		const float x = left + (right - left) * float(tick) / 4.f;
		draw->AddLine(ImVec2(x, top), ImVec2(x, bottom), IM_COL32(55, 60, 72, 255));
		std::snprintf(number, sizeof(number), "%.2f", seconds * double(tick) / 4.0);
		draw->AddText(ImVec2(x, bottom + 3.f), IM_COL32(175, 182, 193, 255), number);
	}

	int nearest = -1;
	float nearestDistance = 9.f;

	for (int series = 0; series < 2; ++series)
	{
		bool previousValid = false;
		ImVec2 previous;

		for (size_t i = 0; i < samples.size(); ++i)
		{
			const auto& sample = samples[i];
			const auto value = Client::ProfilerMemoryValue(sample, series ? secondMetric : firstMetric);
			const float x =
				left + float(profiler.Ticks_ToMs(sample.SampleTick - firstTick) / 1000.0 / seconds) * (right - left);

			if (!series && hovered && std::abs(ImGui::GetIO().MousePos.x - x) < nearestDistance)
			{
				nearest = static_cast<int>(i);
				nearestDistance = std::abs(ImGui::GetIO().MousePos.x - x);
			}

			if (!value.Available)
			{
				previousValid = false;
				continue;
			}

			const ImVec2 point(x, bottom - float(value.MiB / maximum) * (bottom - top));

			if (previousValid)
			{
				draw->AddLine(previous, point, series ? secondColor : firstColor, 1.5f);
			}

			draw->AddCircleFilled(point, 2.5f, series ? secondColor : firstColor);
			previous = point;
			previousValid = true;
		}
	}

	if (!anyValid)
	{
		draw->AddText(ImVec2(left + 8.f, top + 15.f), IM_COL32(200, 180, 150, 255), "N/A: no valid samples");
	}

	if (nearest >= 0)
	{
		const auto& sample = samples[static_cast<size_t>(nearest)];
		ImGui::BeginTooltip();
		ImGui::Text(
			"조회 frame #%llu | PID %u | 현재 기준 %.1f ms 전",
			static_cast<unsigned long long>(sample.SampleFrameNumber),
			sample.ProcessId,
			sample.AgeMs);

		for (int series = 0; series < 2; ++series)
		{
			const auto value = Client::ProfilerMemoryValue(sample, series ? secondMetric : firstMetric);

			if (value.Available)
			{
				ImGui::Text("%s %.1f MiB", series ? secondName : firstName, value.MiB);
			}
			else
			{
				ImGui::Text("%s 미계측", series ? secondName : firstName);
			}
		}

		ImGui::EndTooltip();
	}

	ImGui::PopID();
}
NS_END
