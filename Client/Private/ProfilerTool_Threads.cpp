// 완료된 샘플만 모아 스레드별 관측·대기 시간과 job 통계를 표시한다.

#include "imgui.h"
#include "Client_StdDefines.h"
#include "ProfilerTool.h"
#include "GameInstance.h"
#include "Engine_RenderTypes.h"

NS_BEGIN(Client)
// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
void CProfilerTool::Render_Threads(Engine::CProfiler& profiler, bool_t bMeasurementActive)
{
	// 기존 세션 설정만 명시적인 클릭에서 바꾼다. 창 열기와 통계 새로고침은 설정을 바꾸지 않는다.
	auto& game = Engine::CGameInstance::Get();
	ImGui::BeginDisabled(bMeasurementActive);

	auto visibility = game.Get_MapVisibilitySettings();

	// 판단 1. ‘맵 가시성 준비 병렬화 (세션)’의 값이 실제로 바뀐 경우에만 game.Apply_MapVisibilitySettings을 호출한다.
	if (ImGui::Checkbox("맵 가시성 준비 병렬화 (세션)", &visibility.ParallelPreparationEnabled))
	{
		(void)game.Apply_MapVisibilitySettings(visibility);
	}

	auto optimization = game.Get_RenderOptimizationSettings();

	if (ImGui::Checkbox("파티클 갱신 worker (세션)", &optimization.ParticleWorkersEnabled))
	{
		(void)game.Apply_RenderOptimizationSettings(optimization);
	}

	ImGui::EndDisabled();
	ImGui::Separator();
	// Refresh가 허용한 주기에서 raw snapshot을 공유하고, 같은 CPU 경계면 집계도 재사용한다.
	// Capture OFF의 GPU 결과 회수는 기존 Timeline owner가 계속 수행한다.
	Refresh_RecentFrames(profiler);

	const auto& snapshot = m_RecentFrameSnapshot;
	const size_t requested = static_cast<size_t>(
		(std::clamp)(m_iWindowFrameInput, 1, static_cast<int32_t>(Engine::CProfiler::MAX_HISTORY_FRAMES)));
	const size_t frames = (std::min)(requested, snapshot.Frames.size());
	const uint64_t firstTick = frames ? snapshot.Frames[snapshot.Frames.size() - frames].FrameBeginTick : 0;
	const uint64_t lastTick = frames ? snapshot.Frames.back().FrameEndTick : 0;

	if (m_iThreadFirstTick != firstTick || m_iThreadLastTick != lastTick || m_iThreadSnapshotFrames != frames ||
		m_iThreadWindowInput != m_iWindowFrameInput)
	{
		// Engine::CProfilerScope scope(&profiler, "Profiler.Threads.Build");
		m_ThreadSummary = BuildProfilerThreadSummary(snapshot, requested);
		m_iThreadFirstTick = firstTick;
		m_iThreadLastTick = lastTick;
		m_iThreadSnapshotFrames = frames;
		m_iThreadWindowInput = m_iWindowFrameInput;
	}

	const auto& summary = m_ThreadSummary;

	if (!summary.Frames || !summary.ValidFrames || summary.FrameWindowMs <= 0.0)
	{
		ImGui::TextDisabled("Capture를 켜면 완료된 메인·작업 스레드 구간을 표시합니다.");
		return;
	}

	const double divisor = static_cast<double>(summary.Frames);
	ImGui::Text(
		"분석 %zu프레임 | #%llu ~ #%llu | CPU frame 경계 평균 %.3f ms",
		summary.Frames,
		static_cast<unsigned long long>(summary.FirstFrame),
		static_cast<unsigned long long>(summary.LastFrame),
		summary.FrameWindowMs / divisor);
	ImGui::TextDisabled("관측 비율: 선택 CPU frame 시간 중 계측 구간의 합집합. OS CPU 사용률이 아닙니다.");

	if (summary.DetailedFrames != summary.Frames)
	{
		ImGui::TextDisabled(
			"상세 CPU 계측 ON %zu/%zu프레임: OFF 프레임은 draw별 일부 내부 구간을 수집하지 않습니다.",
			summary.DetailedFrames,
			summary.Frames);
	}

	if (summary.DroppedScopes || summary.InvalidScopes || summary.ValidFrames != summary.Frames)
	{
		ImGui::TextWrapped(
			"관측 불완전: 누락 %llu / 무효 scope %zu / 유효 경계 %zu/%zu. 관측량은 하한이며 대기 분리는 미확정입니다.",
			static_cast<unsigned long long>(summary.DroppedScopes),
			summary.InvalidScopes,
			summary.ValidFrames,
			summary.Frames);
	}

	if (summary.CrossFrameScopes)
	{
		ImGui::Text(
			"여러 frame에 걸친 완료 scope %zu개: 분석 창의 CPU frame 경계로 잘라 집계합니다.",
			summary.CrossFrameScopes);
	}

	const bool waitKnown = !summary.DroppedScopes && !summary.InvalidScopes && summary.ValidFrames == summary.Frames;

	// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("##ThreadWorkload", 6, TABLE_FLAGS, ImVec2(0.f, 220.f)))
	{
		ImGui::TableSetupScrollFreeze(0, 1);

		for (const char* label :
			 {"스레드", "관측 ms/프레임", "명시 대기 ms/프레임", "대기 외 관측 ms/프레임", "관측 비율", "호출/프레임"})
		{
			ImGui::TableSetupColumn(label);
		}

		ImGui::TableHeadersRow();

		for (const auto& row : summary.Rows)
		{
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(Thread_Label(row.ThreadId).c_str());
			ImGui::TableNextColumn();

			if (row.Calls)
			{
				ImGui::Text("%.3f", row.ObservedMs / divisor);
			}
			else
			{
				ImGui::TextDisabled("미관측");
			}

			ImGui::TableNextColumn();

			if (waitKnown && row.Calls)
			{
				ImGui::Text("%.3f", row.WaitMs / divisor);
			}
			else
			{
				ImGui::TextDisabled("--");
			}

			ImGui::TableNextColumn();

			if (waitKnown && row.Calls)
			{
				ImGui::Text("%.3f", (std::max)(0.0, row.ObservedMs - row.WaitMs) / divisor);
			}
			else
			{
				ImGui::TextDisabled("--");
			}

			ImGui::TableNextColumn();

			if (row.Calls)
			{
				ImGui::Text("%.1f%%", 100.0 * row.ObservedMs / summary.FrameWindowMs);
			}
			else
			{
				ImGui::TextDisabled("--");
			}

			ImGui::TableNextColumn();
			ImGui::Text("%.2f", static_cast<double>(row.Calls) / divisor);
		}

		ImGui::EndTable();
	}

	ImGui::TextDisabled(
		"중첩 구간은 한 번만 셉니다. 스레드끼리는 시간이 겹칩니다. 대기 외 관측에도 미계측 대기·I/O가 "
		"포함될 수 있습니다.");
	ImGui::TextDisabled(
		"아직 끝나지 않은 작업·미계측 스레드는 제외됩니다. 네트워크 수신 worker의 OS 부하는 현재 미계측입니다.");
	ImGui::Separator();
	ImGui::TextUnformatted("병렬 작업 분배 · 같은 분석 범위의 프레임 평균");

	if (ImGui::BeginTable("##ThreadParallelJobs", 5, TABLE_FLAGS, ImVec2(0.f, 105.f)))
	{
		ImGui::TableSetupScrollFreeze(0, 1);

		for (const char* label : {"작업", "호출 스레드 작업", "worker 작업", "worker 분담", "요청 helper"})
		{
			ImGui::TableSetupColumn(label);
		}

		ImGui::TableHeadersRow();

		for (size_t group = 0; group < summary.Jobs.size(); ++group)
		{
			const auto& jobs = summary.Jobs[group];
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(group == 0 ? "맵 가시성 준비" : "병렬 분배 경로의 파티클");
			ImGui::TableNextColumn();
			ImGui::Text("%.2f", static_cast<double>(jobs[0]) / divisor);
			ImGui::TableNextColumn();
			ImGui::Text("%.2f", static_cast<double>(jobs[1]) / divisor);
			ImGui::TableNextColumn();

			if (jobs[0] + jobs[1])
			{
				ImGui::Text("%.1f%%", 100.0 * static_cast<double>(jobs[1]) / static_cast<double>(jobs[0] + jobs[1]));
			}
			else
			{
				ImGui::TextDisabled("작업 없음");
			}

			ImGui::TableNextColumn();
			ImGui::Text("%.2f", static_cast<double>(jobs[2]) / divisor);
		}

		ImGui::EndTable();
	}

	ImGui::TextDisabled(
		"작업 수의 분담이며 시간 절감률은 아닙니다. 요청 helper는 callback 요청 누계로 동시 실행 수와 다릅니다.");
}

// 실제 blocking 호출을 감싼 이름만 분류한다. Present·Dispatch는 작업도 포함하므로
// 대기라고 추정하지 않는다. 계측된 대기 역시 OS 실행시간이 아닌 wall-clock 구간이다.
// 호출 위치 · CProfilerTool::BuildProfilerThreadSummary
bool CProfilerTool::IsProfilerExplicitWait(string_view name)
{
	return name == "Map.Visibility.Join" || name == "Effect.Particle.Update.Join" ||
		   name == "Model.Load.MaterialJoin" || name == "Texture.Cache.SameKeyWait" || name == "Picking.MapWait" ||
		   name == "CPU.Jobs.Join";
}

// 유효 frame bounds의 합집합이다. 비정상 겹침도 분모를 중복 계산하지 않는다.
// 호출 위치 · CProfilerTool::BuildProfilerThreadSummary
vector<Client::CProfilerTool::FThreadTickRange> CProfilerTool::MergeProfilerThreadRanges(
	vector<FThreadTickRange> ranges)
{
	std::sort(ranges.begin(), ranges.end());
	vector<FThreadTickRange> merged;
	merged.reserve(ranges.size());

	// 판단 1. merged에 넣을 값은 ranges의 각 항목에서 가져온다.
	for (const auto& range : ranges)
	{
		if (range.second <= range.first)
		{
			continue;
		}

		if (merged.empty() || range.first > merged.back().second)
		{
			merged.push_back(range);
		}
		else
		{
			merged.back().second = (std::max)(merged.back().second, range.second);
		}
	}

	return merged;
}

// scope가 완료된 frame의 bounds만 쓰면 여러 frame에 걸친 worker의 앞쪽 시간이
// 사라진다. 선택 창의 모든 frame bounds와 교차하되 frame 사이 빈 시간은 세지 않는다.
// 호출 위치 · CProfilerTool::BuildProfilerThreadSummary
uint64_t CProfilerTool::ClipProfilerThreadTicks(uint64_t begin, uint64_t end, const vector<FThreadTickRange>& windows)
{
	uint64_t ticks = 0;
	auto range = std::lower_bound(
		windows.begin(),
		windows.end(),
		begin,
		[](const FThreadTickRange& window, uint64_t value)
		{
			return window.second <= value;
		});

	for (; range != windows.end() && range->first < end; ++range)
	{
		const uint64_t clippedBegin = (std::max)(begin, range->first);
		const uint64_t clippedEnd = (std::min)(end, range->second);

		if (clippedEnd > clippedBegin)
		{
			ticks += clippedEnd - clippedBegin;
		}
	}

	return ticks;
}

// Render_Threads가 snapshot 교체 때만 호출한다. 이름과 raw scope는 이 함수 동안만
// 차용하며 결과는 독립 값이다. 완료된 구간의 관측량이고 아직 열린 worker는 포함하지 않는다.
// 호출 위치 · CProfilerTool::Render_Threads
Client::FProfilerThreadSummary CProfilerTool::BuildProfilerThreadSummary(
	const Engine::FProfilerCaptureSnapshot& snapshot, size_t requestedFrames)
{
	Client::FProfilerThreadSummary result;

	// 판단 1. snapshot.Frames에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (snapshot.Frames.empty() || !snapshot.TicksPerSecond || !requestedFrames)
	{
		return result;
	}

	result.Frames = (std::min)(requestedFrames, snapshot.Frames.size());

	const size_t first = snapshot.Frames.size() - result.Frames;
	result.FirstFrame = snapshot.Frames[first].FrameNumber;
	result.LastFrame = snapshot.Frames.back().FrameNumber;
	vector<FThreadTickRange> frameRanges;
	map<uint32_t, vector<const Engine::FProfilerScopeSample*>> threads;
	// main에 scope가 없을 때도 미관측 행을 유지한다.
	threads[snapshot.MainThreadId];

	const array<array<Engine::EProfilerCounter, 3>, 2> jobCounters = {
		{{Engine::EProfilerCounter::MapVisibilityCallerJobs,
		  Engine::EProfilerCounter::MapVisibilityWorkerJobs,
		  Engine::EProfilerCounter::MapVisibilityAssistants},
		 {Engine::EProfilerCounter::EffectParticleCallerJobs,
		  Engine::EProfilerCounter::EffectParticleWorkerJobs,
		  Engine::EProfilerCounter::EffectParticleAssistants}}};

	for (size_t index = first; index < snapshot.Frames.size(); ++index)
	{
		const auto& frame = snapshot.Frames[index];
		result.DroppedScopes += frame.DroppedCpuScopes;
		result.DetailedFrames += frame.DetailedCpuScopes;

		if (frame.FrameBeginTick && frame.FrameEndTick > frame.FrameBeginTick)
		{
			frameRanges.emplace_back(frame.FrameBeginTick, frame.FrameEndTick);
			++result.ValidFrames;
		}

		for (size_t group = 0; group < jobCounters.size(); ++group)
		{
			for (size_t metric = 0; metric < jobCounters[group].size(); ++metric)
			{
				result.Jobs[group][metric] += frame.Counters[static_cast<size_t>(jobCounters[group][metric])];
			}
		}

		for (const auto& sample : frame.CpuScopes)
		{
			if (sample.EndTick < sample.BeginTick || sample.NameId >= snapshot.ScopeNames.size())
			{
				++result.InvalidScopes;
				continue;
			}

			if (sample.BeginTick < frame.FrameBeginTick || sample.EndTick > frame.FrameEndTick)
			{
				++result.CrossFrameScopes;
			}

			threads[sample.ThreadId].push_back(&sample);
		}
	}

	const vector<FThreadTickRange> windows = MergeProfilerThreadRanges(std::move(frameRanges));
	uint64_t frameTicks = 0;

	for (const auto& window : windows)
	{
		frameTicks += window.second - window.first;
	}

	const double tickMs = 1000.0 / static_cast<double>(snapshot.TicksPerSecond);
	result.FrameWindowMs = static_cast<double>(frameTicks) * tickMs;

	for (const auto& [threadId, scopes] : threads)
	{
		Client::FProfilerThreadRow row;
		row.ThreadId = threadId;
		// CProfilerTool::BuildProfilerThreadSummary의 boundaries에서 Tick, Scope를 함께 보관한다.
		struct FBoundary final
		{
			uint64_t Tick;
			size_t Scope;
			bool Enter;
		};
		vector<FBoundary> boundaries;
		boundaries.reserve(scopes.size() * 2);

		for (size_t i = 0; i < scopes.size(); ++i)
		{
			const auto& sample = *scopes[i];

			if (!ClipProfilerThreadTicks(sample.BeginTick, sample.EndTick, windows))
			{
				continue;
			}

			++row.Calls;
			row.WaitCalls += IsProfilerExplicitWait(snapshot.ScopeNames[sample.NameId]);
			boundaries.push_back({sample.BeginTick, i, true});
			boundaries.push_back({sample.EndTick, i, false});
		}

		std::sort(
			boundaries.begin(),
			boundaries.end(),
			[&](const FBoundary& left, const FBoundary& right)
			{
				if (left.Tick != right.Tick)
				{
					return left.Tick < right.Tick;
				}

				if (left.Enter != right.Enter)
				{
					return !left.Enter;
				}

				if (scopes[left.Scope]->Depth != scopes[right.Scope]->Depth)
				{
					return scopes[left.Scope]->Depth < scopes[right.Scope]->Depth;
				}

				return scopes[left.Scope]->EndTick > scopes[right.Scope]->EndTick;
			});

		// deepest scope의 분류가 해당 순간을 소유한다. Join 안에서 caller가 수행한
		// child 작업은 wait에서 빠지고, 그 child 안의 새 명시 wait는 다시 wait로 센다.
		const auto deepestFirst = [&](size_t left, size_t right)
		{
			if (scopes[left]->Depth != scopes[right]->Depth)
			{
				return scopes[left]->Depth < scopes[right]->Depth;
			}

			if (scopes[left]->BeginTick != scopes[right]->BeginTick)
			{
				return scopes[left]->BeginTick < scopes[right]->BeginTick;
			}

			return left < right;
		};
		set<size_t, decltype(deepestFirst)> active(deepestFirst);
		uint64_t observedTicks = 0, waitTicks = 0;

		for (size_t i = 0; i < boundaries.size();)
		{
			const uint64_t tick = boundaries[i].Tick;

			// 판단 2. 같은 tick의 end/start는 한 번에 반영하므로 0-duration·인접 scope가
			// 가짜 중첩을 만들지 않는다. 다음 열린 구간에서만 시간을 계산한다.
			while (i < boundaries.size() && boundaries[i].Tick == tick)
			{
				if (boundaries[i].Enter)
				{
					if (!active.empty())
					{
						const auto& parent = *scopes[*active.rbegin()];
						const auto& child = *scopes[boundaries[i].Scope];

						if (child.Depth <= parent.Depth || child.EndTick > parent.EndTick)
						{
							++result.InvalidScopes;
						}
					}

					active.insert(boundaries[i].Scope);
				}
				else
				{
					active.erase(boundaries[i].Scope);
				}

				++i;
			}

			if (i == boundaries.size() || active.empty())
			{
				continue;
			}

			const uint64_t clipped = ClipProfilerThreadTicks(tick, boundaries[i].Tick, windows);
			observedTicks += clipped;

			if (IsProfilerExplicitWait(snapshot.ScopeNames[scopes[*active.rbegin()]->NameId]))
			{
				waitTicks += clipped;
			}
		}

		row.ObservedMs = static_cast<double>(observedTicks) * tickMs;
		row.WaitMs = static_cast<double>(waitTicks) * tickMs;
		result.Rows.push_back(row);
	}

	std::stable_sort(
		result.Rows.begin(),
		result.Rows.end(),
		[&](const auto& left, const auto& right)
		{
			if ((left.ThreadId == snapshot.MainThreadId) != (right.ThreadId == snapshot.MainThreadId))
			{
				return left.ThreadId == snapshot.MainThreadId;
			}

			return left.ObservedMs > right.ObservedMs;
		});

	return result;
}
NS_END
