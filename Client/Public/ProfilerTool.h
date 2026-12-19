#pragma once

#include "Client_Defines.h"
#include "Profiler.h"
#include "ProfilerCaptureIO.h"

NS_BEGIN(Client)

class CRenderingBenchmark;
class CRenderingProfileService;

// 비교 행은 평균 map의 포인터를 빌리지 않는다. A/B 재로드 직후에도 이전 행의 수명을
// 안전하게 유지하고, 입력이 교체된 UI owner가 Dirty를 올려 다음 표에서 재구성한다.
// ProfilerTool.cpp의 CProfilerTool::RefreshComparisonRows에서 A·B 필드에 값을 기록한다.
// ProfilerTool.cpp의 CProfilerTool::RenderComparisonRows에서 A·B 값을 읽는다.
struct FProfilerComparisonRow final
{
	string Key, Label;
	optional<FProfilerComparisonMean> A, B;
};

// ProfilerTool.cpp의 CProfilerTool::RefreshComparisonRows에서 Dirty·Filter 필드에 값을 기록한다.
// ProfilerTool.cpp의 CProfilerTool::RenderComparisonRows에서 Rows 값을 읽는다.
struct FProfilerComparisonRows final
{
	vector<FProfilerComparisonRow> Rows;
	string Filter;
	bool Time = true, Dirty = true;
};

// Pure presentation helpers. CPU QPC and GPU timestamp origins stay separate.
// ProfilerTool.h의 ProfilerClipTimeline에서 BeginMs·SpanMs 값을 읽는다.
struct FProfilerTimelineView final
{
	// 호출 위치 · ProfilerTool_Timeline.cpp의 CProfilerTool::Render_TimelineAxis
	// 유효한 시간 범위에서 anchor가 가리키는 시각을 고정하고 폭에 factor를 곱해 확대·축소한다.
	void Zoom(double factor, double anchor = 0.5)
	{
		// 판단 1. 범위 폭은 0.001~3600000ms로 제한한다.
		if (!std::isfinite(factor) || factor <= 0.0 || !std::isfinite(anchor) || !std::isfinite(BeginMs) ||
			!std::isfinite(SpanMs) || SpanMs <= 0.0)
		{
			return;
		}
		anchor = (std::clamp)(anchor, 0.0, 1.0);
		const double fixed = BeginMs + SpanMs * anchor;
		SpanMs = (std::clamp)(SpanMs * factor, 0.001, 3600000.0);
		BeginMs = fixed - SpanMs * anchor;
	}
	// 호출 위치 · ProfilerTool_Timeline.cpp의 CProfilerTool::Render_TimelineAxis
	// 표시 폭의 fraction만큼 시작 시각을 이동하고 ±3600000ms 안에 둔다. 입력이 유한하고 표시 폭이 양수일 때만 적용한다.
	void Pan(double fraction)
	{
		if (std::isfinite(fraction) && std::isfinite(BeginMs) && std::isfinite(SpanMs) && SpanMs > 0.0)
		{
			BeginMs = (std::clamp)(BeginMs + fraction * SpanMs, -3600000.0, 3600000.0);
		}
	}
	double BeginMs = 0.0, SpanMs = 16.6667;
};

// ProfilerTool.h의 ProfilerClipTimeline에서 BeginFraction·EndFraction 필드에 값을 기록한다.
struct FProfilerTimelineClip final
{
	bool Visible = false, LeftClipped = false, RightClipped = false;
	double BeginFraction = 0.0, EndFraction = 0.0;
};

// 호출 위치 · ProfilerBuildTimelineEvents (tick에 scope.BeginTick 전달)
// tick 값이 origin 이상인 경우 double(tick - origin) * 1000.0 / double(frequency)를 반환한다. 그 밖에는 -double(origin - tick) * 1000.0 / double(frequency)를 반환한다.
inline double ProfilerRelativeMs(uint64_t tick, uint64_t origin, uint64_t frequency)
{
	if (!frequency)
	{
		return 0.0;
	}
	return tick >= origin ? double(tick - origin) * 1000.0 / double(frequency)
						  : -double(origin - tick) * 1000.0 / double(frequency);
}

// 호출 위치 · ProfilerTool_Timeline.cpp의 CProfilerTool::Render_TimelineAxis
// 반환할 result의 Visible에 true를 기록한다.
inline FProfilerTimelineClip ProfilerClipTimeline(double begin, double end, const FProfilerTimelineView& view)
{
	FProfilerTimelineClip result;
	// 판단 1. begin가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(begin) || !std::isfinite(end) || end < begin || !std::isfinite(view.BeginMs) ||
		!std::isfinite(view.SpanMs) || view.SpanMs <= 0.0 || end < view.BeginMs || begin > view.BeginMs + view.SpanMs)
	{
		return result;
	}
	result.Visible = true;
	result.LeftClipped = begin < view.BeginMs;
	result.RightClipped = end > view.BeginMs + view.SpanMs;
	result.BeginFraction = (std::clamp)((begin - view.BeginMs) / view.SpanMs, 0.0, 1.0);
	result.EndFraction = (std::clamp)((end - view.BeginMs) / view.SpanMs, 0.0, 1.0);
	return result;
}

// ProfilerTool.h의 ProfilerBuildTimelineEvents에서 BeginMs·CrossFrame 필드에 값을 기록한다.
// ProfilerTool.h의 ProfilerBuildTimelineEvents에서 BeginMs·Depth 값을 읽는다.
struct FProfilerTimelineEvent final
{
	uint32_t NameId = 0, ThreadId = 0, Depth = 0;
	bool Gpu = false, SelfKnown = false, CrossFrame = false, PipelineValid = false;
	double BeginMs = 0.0, EndMs = 0.0, SelfMs = 0.0;
	Engine::FProfilerDrawStats Draw{};
	uint64_t PSInvocations = 0, VSInvocations = 0, IAVertices = 0;
};

// 호출 위치 · ProfilerTool_Timeline.cpp의 CProfilerTool::Render_Timeline
// event 항목을 result 끝에 추가해 수집한 순서를 보존한다.
inline vector<FProfilerTimelineEvent> ProfilerBuildTimelineEvents(
	const Engine::FProfilerFrame& frame, uint64_t frequency)
{
	vector<FProfilerTimelineEvent> result;
	result.reserve(frame.CpuScopes.size() + frame.GpuScopes.size());
	map<uint32_t, vector<size_t>> threads;
	map<uint32_t, bool> crossFrameThreads;
	bool cpuComplete = frequency != 0 && frame.DroppedCpuScopes == 0;
	// 판단 1. result에 넣을 값은 frame.CpuScopes의 각 항목에서 가져온다.
	if (frequency)
	{
		for (const auto& scope : frame.CpuScopes)
		{
			if (scope.EndTick < scope.BeginTick)
			{
				cpuComplete = false;
				continue;
			}
			FProfilerTimelineEvent event;
			event.NameId = scope.NameId;
			event.ThreadId = scope.ThreadId;
			event.Depth = scope.Depth;
			event.BeginMs = ProfilerRelativeMs(scope.BeginTick, frame.FrameBeginTick, frequency);
			event.EndMs = ProfilerRelativeMs(scope.EndTick, frame.FrameBeginTick, frequency);
			event.SelfMs = event.EndMs - event.BeginMs;
			event.CrossFrame = scope.BeginTick < frame.FrameBeginTick || scope.EndTick > frame.FrameEndTick;
			// Earlier completed children may be stored in another frame. Inclusive
			// duration remains observed, but this snapshot cannot establish self.
			if (event.CrossFrame)
			{
				crossFrameThreads[scope.ThreadId] = true;
			}
			threads[scope.ThreadId].push_back(result.size());
			result.push_back(event);
		}
	}
	for (auto& [thread, indices] : threads)
	{
		std::stable_sort(
			indices.begin(),
			indices.end(),
			[&](size_t a, size_t b)
			{
				if (result[a].BeginMs != result[b].BeginMs)
				{
					return result[a].BeginMs < result[b].BeginMs;
				}
				if (result[a].EndMs != result[b].EndMs)
				{
					return result[a].EndMs > result[b].EndMs;
				}
				return result[a].Depth < result[b].Depth;
			});
		vector<size_t> stack;
		for (const auto index : indices)
		{
			auto& event = result[index];
			// 판단 2. stack에 남은 항목을 하나씩 꺼낸다. 빈 상태가 되면 더 읽을 항목이 없다.
			while (!stack.empty() && result[stack.back()].Depth >= event.Depth)
			{
				if (event.BeginMs < result[stack.back()].EndMs)
				{
					cpuComplete = false;
				}
				stack.pop_back();
			}
			if (stack.empty())
			{
				if (event.Depth)
				{
					cpuComplete = false;
				}
			}
			else
			{
				auto& parent = result[stack.back()];
				if (event.Depth != parent.Depth + 1 || event.BeginMs < parent.BeginMs || event.EndMs > parent.EndMs)
				{
					cpuComplete = false;
				}
				else
				{
					parent.SelfMs -= event.EndMs - event.BeginMs;
				}
			}
			stack.push_back(index);
		}
	}
	for (auto& event : result)
	{
		event.SelfKnown = cpuComplete && !crossFrameThreads[event.ThreadId];
		event.SelfMs = (std::max)(0.0, event.SelfMs);
	}
	if (frame.GpuValid)
	{
		for (const auto& scope : frame.GpuScopes)
		{
			FProfilerTimelineEvent event;
			event.NameId = scope.NameId;
			event.Depth = scope.Depth;
			event.Gpu = true;
			event.BeginMs = scope.BeginMs;
			event.EndMs = scope.EndMs;
			event.SelfMs = scope.SelfMs;
			event.SelfKnown = frame.GpuScopesSupported && frame.DroppedGpuScopes == 0;
			event.Draw = scope.Draw;
			event.PipelineValid = scope.PipelineValid;
			event.PSInvocations = scope.PSInvocations;
			event.VSInvocations = scope.VSInvocations;
			event.IAVertices = scope.IAVertices;
			result.push_back(event);
		}
	}
	return result;
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Candidates (반환값을 selected에 저장)
// GPU 우선 조회는 끝에서부터 측정값이 유효한 프레임을 찾는다.
inline int ProfilerLatestObservableFrame(const Engine::FProfilerCaptureSnapshot& snapshot, bool preferGpu = true)
{
	// 판단 1. 없으면 마지막 프레임 인덱스, 목록이 비었으면 -1을 반환한다.
	if (preferGpu)
	{
		for (size_t i = snapshot.Frames.size(); i > 0; --i)
		{
			if (snapshot.Frames[i - 1].GpuValid)
			{
				return static_cast<int>(i - 1);
			}
		}
	}
	return static_cast<int>(snapshot.Frames.size()) - 1;
}

// 호출 위치 · ProfilerTool_Timeline.cpp의 CProfilerTool::Render_Timeline
// ranges 항목을 정렬해 후속 작업에 넘긴다.
inline double ProfilerMainCoveredMs(const Engine::FProfilerFrame& frame, uint32_t mainThread, uint64_t frequency)
{
	if (!frequency || frame.FrameEndTick < frame.FrameBeginTick)
	{
		return 0.0;
	}
	vector<pair<uint64_t, uint64_t>> ranges;
	// 판단 1. ranges에 넣을 값은 frame.CpuScopes의 각 항목에서 가져온다.
	for (const auto& scope : frame.CpuScopes)
	{
		if (scope.ThreadId == mainThread)
		{
			const auto begin = (std::max)(scope.BeginTick, frame.FrameBeginTick);
			const auto end = (std::min)(scope.EndTick, frame.FrameEndTick);
			if (end > begin)
			{
				ranges.emplace_back(begin, end);
			}
		}
	}
	std::sort(ranges.begin(), ranges.end());
	uint64_t covered = 0, end = frame.FrameBeginTick;
	for (const auto& range : ranges)
	{
		if (range.second > end)
		{
			covered += range.second - (std::max)(end, range.first);
		}
		end = (std::max)(end, range.second);
	}
	return double(covered) * 1000.0 / double(frequency);
}

// ProfilerTool.h의 ProfilerAssessCandidates에서 AnimationNotSubmitted·CpuOverBudget 필드에 값을 기록한다.
// ProfilerTool.h의 ProfilerAssessCandidates에서 DrawCalls·TargetMs 값을 읽는다.
struct FProfilerCandidateEvidence final
{
	bool CpuOverBudget = false, GpuOverBudget = false, GapLarge = false;
	bool AnimationNotSubmitted = false, ManySubmissions = false, MissingCoverage = false;
	uint64_t DrawCalls = 0;
	double TargetMs = 0.0;
};

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Candidates (반환값을 evidence에 저장)
// result에 TargetMs, CpuOverBudget, GpuOverBudget 값을 모아 결과로 반환한다.
inline FProfilerCandidateEvidence ProfilerAssessCandidates(
	const Engine::FProfilerFrame& frame, double targetMs, uint64_t drawThreshold)
{
	FProfilerCandidateEvidence result;
	result.TargetMs = std::isfinite(targetMs) && targetMs > 0.0 ? targetMs : 16.6667;
	result.CpuOverBudget = frame.CpuFrameMs > result.TargetMs;
	result.GpuOverBudget = frame.GpuValid && frame.GpuFrameMs > result.TargetMs;
	result.GapLarge = frame.FrameIntervalMs > 0.0 && frame.FrameGapMs > result.TargetMs * 0.25;
	result.AnimationNotSubmitted = frame.Animation.DroppedSamples == 0 &&
								   frame.Animation.NotSubmittedUpdatedModels > 0 &&
								   frame.Animation.NotSubmittedCpuMs > 0.0;
	result.DrawCalls = frame.Counters[static_cast<size_t>(Engine::EProfilerCounter::DrawCalls)] +
					   frame.Counters[static_cast<size_t>(Engine::EProfilerCounter::ImGuiDrawCalls)];
	result.ManySubmissions = result.DrawCalls >= (std::max)(uint64_t(1), drawThreshold);
	result.MissingCoverage = !frame.DetailedCpuScopes || frame.DroppedCpuScopes != 0 || frame.DroppedGpuScopes != 0 ||
							 !frame.GpuValid || !frame.GpuScopesSupported || frame.DroppedMeshDraws != 0 ||
							 frame.Animation.DroppedSamples != 0;
	return result;
}

enum class EProfilerMemoryMetric
{
	PrivateCommit,
	WorkingSet,
	PeakPrivateCommit,
	PeakWorkingSet,
	SystemCommit,
	SystemLimit,
	SystemAvailable,
	LocalUsage,
	LocalBudget,
	NonLocalUsage,
	NonLocalBudget
};
// ProfilerMemoryValue가 메모리 표본의 유효 여부와 MiB 환산값을 반환한다. 미측정 상태와 실제 0 MiB를 구분한다.
struct FProfilerMemoryChartValue final
{
	bool Available = false;
	double MiB = 0.0;
};
// 대표 호출 위치 · ProfilerTool_Memory.cpp의 CProfilerTool::MemoryValueCell
// 선택한 메모리 지표에 맞는 유효 플래그와 바이트 수를 꺼내 MiB로 환산한다.
inline FProfilerMemoryChartValue ProfilerMemoryValue(
	const Engine::FProfilerMemoryStats& sample, EProfilerMemoryMetric metric)
{
	// 판단 1. 미측정이거나 무효인 값은 유효한 표본으로 표시하지 않는다.
	if (!sample.Sampled)
	{
		return {};
	}
	bool valid = false;
	uint64_t bytes = 0;
	switch (metric)
	{
	case EProfilerMemoryMetric::PrivateCommit:
		valid = sample.ProcessValid;
		bytes = sample.PrivateCommitBytes;
		break;
	case EProfilerMemoryMetric::WorkingSet:
		valid = sample.ProcessValid;
		bytes = sample.WorkingSetBytes;
		break;
	case EProfilerMemoryMetric::PeakPrivateCommit:
		valid = sample.ProcessValid;
		bytes = sample.PeakPrivateCommitBytes;
		break;
	case EProfilerMemoryMetric::PeakWorkingSet:
		valid = sample.ProcessValid;
		bytes = sample.PeakWorkingSetBytes;
		break;
	case EProfilerMemoryMetric::SystemCommit:
		valid = sample.SystemValid;
		bytes = sample.SystemCommitBytes;
		break;
	case EProfilerMemoryMetric::SystemLimit:
		valid = sample.SystemValid;
		bytes = sample.SystemCommitLimitBytes;
		break;
	case EProfilerMemoryMetric::SystemAvailable:
		valid = sample.SystemValid;
		bytes = sample.SystemAvailableBytes;
		break;
	case EProfilerMemoryMetric::LocalUsage:
		valid = sample.Local.Valid;
		bytes = sample.Local.CurrentUsageBytes;
		break;
	case EProfilerMemoryMetric::LocalBudget:
		valid = sample.Local.Valid;
		bytes = sample.Local.BudgetBytes;
		break;
	case EProfilerMemoryMetric::NonLocalUsage:
		valid = sample.NonLocal.Valid;
		bytes = sample.NonLocal.CurrentUsageBytes;
		break;
	case EProfilerMemoryMetric::NonLocalBudget:
		valid = sample.NonLocal.Valid;
		bytes = sample.NonLocal.BudgetBytes;
		break;
	}
	return {valid, valid ? double(bytes) / (1024.0 * 1024.0) : 0.0};
}

// UI owner가 완료 snapshot에서 만든 값만 소유한다. OS 스레드 수명·CPU 사용률은 보관하지 않는다.
struct FProfilerThreadRow final
{
	uint32_t ThreadId = 0;
	uint64_t Calls = 0, WaitCalls = 0;
	double ObservedMs = 0.0, WaitMs = 0.0;
};

// BuildProfilerThreadSummary가 캡처 구간의 첫·마지막 프레임, 스레드별 행과 누락 scope·작업 집계를 모아 표시용으로 보관한다.
struct FProfilerThreadSummary final
{
	vector<FProfilerThreadRow> Rows;
	// caller jobs, worker jobs, 요청된 helper callback 수. 실제 동시 활성 스레드 수가 아니다.
	array<array<uint64_t, 3>, 2> Jobs{};
	uint64_t FirstFrame = 0, LastFrame = 0, DroppedScopes = 0;
	size_t Frames = 0, ValidFrames = 0, DetailedFrames = 0, CrossFrameScopes = 0, InvalidScopes = 0;
	double FrameWindowMs = 0.0;
};

/* Profiler panel presented by Debug F1 and the common F7 route. It only reads Engine::CProfiler aggregates and never
   owns timing data: the Engine profiler stays the single owner of scopes,
   counters and GPU queries. */
class CProfilerTool final
{
public:
	explicit CProfilerTool(ID3D11Device* pDevice = nullptr);

public:
	// 호스트가 매 프레임 한 번 호출한다. 텍스트 입력 중 눌린 F7은 창을 전환하지 않도록 키 상태만 소비한다.
	static bool Consume_ToggleShortcut(bool focused, bool& wasDown);
	void Begin_Capture(Engine::CProfiler& Profiler);
	// 호출 위치 · DevToolWindows.cpp의 CDevTool_Manager::Open_Profiler
	// true 값을 m_bOpen에 기록한다.
	void Open();
	// 대표 호출 위치 · DevToolWindows.cpp의 CDevTool_Manager::Render_ProfilerWindow
	// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const noexcept
	{
		return m_bOpen;
	}
	// 호출 위치 · DevToolWindows.cpp의 CDevTool_Manager::Render_ProfilerWindow
	void Render(Engine::CProfiler* pProfiler, CRenderingBenchmark& Benchmark, CRenderingProfileService& Profiles);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_CaptureControls
	void Request_Save(Engine::CProfiler& Profiler);
	// 호출 위치 · DevToolWindows.cpp의 CDevTool_Manager::Poll_ProfilerSave
	void Update_SaveState();
	// 호출 위치 · DevToolWindows.cpp의 CDevTool_Manager::Render_ProfilerSettings
	// m_Exporter.IsSaving에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_Saving() const noexcept
	{
		return m_Exporter.IsSaving();
	}
	const string& Get_CaptureStatus() const noexcept
	{
		return m_strCaptureStatus;
	}

private:
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render (반환값을 enabled에 저장)
	bool Render_CaptureSwitch(Engine::CProfiler& profiler, CRenderingBenchmark& benchmark);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render
	void Update_Capture_Collect(Engine::CProfiler& profiler, bool enabled);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render
	void Render_Capture_Summary();
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render
	void Render_Section(
		Engine::CProfiler& profiler, CRenderingBenchmark& benchmark, CRenderingProfileService& profiles);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Update_Capture_Collect
	void Refresh(Engine::CProfiler& Profiler);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh
	size_t Save_FrameWindow() const noexcept;
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh (iNameId에 sample.NameId 전달)
	const char_t* Scope_Name(uint32_t iNameId) const;
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_LongOperations (iThreadId에 row->ThreadId 전달)
	string Thread_Label(uint32_t iThreadId) const;
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_ImGui
	void Render_Bottlenecks(bool_t bImGuiOnly = false);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
	void Render_ImGui();
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Bottlenecks
	void Rebuild_CpuRows(bool_t bImGuiOnly);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
	void Render_Gpu(bool_t bDraws = false);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
	void Render_FrameOverview();
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
	void Render_CaptureControls(Engine::CProfiler& Profiler);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
	void Render_Culling(
		Engine::CProfiler& Profiler, CRenderingBenchmark& Benchmark, CRenderingProfileService& Profiles);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
	void Render_Threads(Engine::CProfiler& Profiler, bool_t bMeasurementActive);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
	void Render_LongOperations();
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
	void Render_Counters() const;
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Update_SaveState
	bool_t Refresh_CaptureFiles();
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_CaptureControls
	void Render_CaptureFiles();
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Request_Save (반환값을 context에 저장)
	FProfilerCaptureContext Sample_Context() const;
	void Render_FrameChanges(Engine::CProfiler& Profiler);
	void Render_Comparison(Engine::CProfiler& Profiler);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
	void Render_Timeline(Engine::CProfiler& Profiler);
	void Render_TimelineAxis(bool Gpu, const Engine::FProfilerFrame& Frame, f32_t fPanelHeight);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
	void Render_Candidates(Engine::CProfiler& Profiler);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Candidates
	bool Refresh_RecentFrames(Engine::CProfiler& Profiler, bool Force = false);
	void Freeze_Timeline();
	const Engine::FProfilerCaptureSnapshot& Timeline_Snapshot() const;
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Section
	void Render_Memory(Engine::CProfiler& Profiler);

private:
	using FThreadTickRange = pair<uint64_t, uint64_t>;
	using FComparisonMeans = map<string, FProfilerComparisonMean>;
	// CPU·GPU 이름과 표 행 표시
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::RenderMeshDraws (name에 draw.Pass 전달)
	static const char* Scope_Description(string_view name);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Gpu
	static void Scope_Label(const char* name);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Bottlenecks (controlWidth에 ImGui::GetFrameHeight() 전달)
	static void Continue_ControlRow(const char* label, float controlWidth = 0.f);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::RenderMeshDraws (text에 draw.Mesh 전달)
	static bool Contains_CaseInsensitive(string_view text, const char* query);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Update_SaveState (path에 saveResult.OutputPath 전달)
	static string Capture_PathLabel(const std::filesystem::path& path);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Gpu (status에 m_Live.LatestFrameGpuStatus 전달)
	static const char* Gpu_Status(Engine::EProfilerGpuFrameStatus status);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Gpu
	static void Unobserved_Row(const char* name, int columns);
	// 스레드별 tick 구간의 겹침과 대기 시간 집계
	static bool IsProfilerExplicitWait(string_view name);
	static vector<FThreadTickRange> MergeProfilerThreadRanges(vector<FThreadTickRange> ranges);
	static uint64_t ClipProfilerThreadTicks(uint64_t begin, uint64_t end, const vector<FThreadTickRange>& windows);
	static FProfilerThreadSummary BuildProfilerThreadSummary(
		const Engine::FProfilerCaptureSnapshot& snapshot, size_t requestedFrames);
	// A/B 캡처의 지표 이름·평균·증감과 비교 행 표시
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::RefreshComparisonRows 내부 람다
	static string ComparisonMetricLabel(const string& key);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::RefreshComparisonRows 내부 람다
	static bool ComparisonTimeKey(const string& key);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::ComparisonDelta (반환값을 left에 저장)
	static const FProfilerComparisonMean* ComparisonFind(const FComparisonMeans& means, const string& key);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::RenderMeshDraws
	// value의 Available·Expected·Samples 값을 입력으로 사용한다.
	static void ComparisonValue(const FProfilerComparisonMean* value, bool time, double divisor = 1.0);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::RenderComparisonRows
	static void ComparisonDelta(
		const FComparisonMeans& a, const FComparisonMeans& b, const string& key, bool time, double divisor = 1.0);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::RenderComparisonRows
	static void RefreshComparisonRows(
		const FComparisonMeans& a,
		const FComparisonMeans& b,
		bool time,
		const char* filter,
		FProfilerComparisonRows& cache,
		Engine::CProfiler* profiler);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::RenderComparisonTables
	static void RenderComparisonRows(
		const FComparisonMeans& a,
		const FComparisonMeans& b,
		bool time,
		const char* filter,
		FProfilerComparisonRows& cache,
		Engine::CProfiler& profiler);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::RenderComparisonTables
	static void RenderMeshDraws(
		const FProfilerComparisonFrame& frame, const FComparisonMeans& values, const char* filter);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Comparison
	static void RenderComparisonTables(
		const FComparisonMeans& a,
		const FComparisonMeans& b,
		const char* filter,
		int32_t& metric,
		FProfilerComparisonRows& cache,
		Engine::CProfiler& profiler,
		const FProfilerComparisonFrame* frame = nullptr);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_FrameChanges (반환값을 staged에 저장)
	static FProfilerComparisonCapture BuildComparisonFramePair(
		const Engine::FProfilerCaptureSnapshot& source, size_t index);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_FrameChanges
	static FComparisonMeans BuildSingleFrameMeans(FProfilerComparisonFrame& frame);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Candidates (status에 frame.GpuStatus 전달)
	static const char* ComparisonGpuStatus(Engine::EProfilerGpuFrameStatus status);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::RenderComparisonConditions
	static string ComparisonConditionLabel(const string& key);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Comparison
	static void RenderComparisonConditions(const FProfilerComparisonCapture& a, const FProfilerComparisonCapture& b);
	// 샘플의 메모리 값과 시계열 표시
	static void MemoryValueCell(const Engine::FProfilerMemoryStats& sample, EProfilerMemoryMetric metric);
	static void MemorySamplePlot(
		const char* id,
		const char* title,
		const char* firstName,
		const char* secondName,
		const vector<Engine::FProfilerMemoryStats>& samples,
		Engine::CProfiler& profiler,
		EProfilerMemoryMetric firstMetric,
		EProfilerMemoryMetric secondMetric);
	static const int TABLE_FLAGS;

private:
	bool_t m_bOpen = true;
	FProfilerCaptureContext m_CaptureContext;
	bool_t m_bSaveWindowOnly = false;
	int32_t m_iSaveFrameInput = 120;
	string m_strSavingCoverage;
	bool_t m_bShowUnobserved = false;
	// 창 안의 선택만 보관하며 계측 원본과 캡처 저장 범위는 기존 owner가 유지한다.
	int32_t m_iSection = 0;
	int32_t m_iFrameMetric = 0, m_iBaselineMetric = 0;
	bool_t m_bCatalogRegistered = false;
	int32_t m_iWindowFrameInput = 120;
	float m_fRefreshIntervalSeconds = 0.5f;
	double m_fLastRefreshTime = -1.0;
	uint32_t m_iMainThreadId = 0u;
	size_t m_iHistoryFrames = 0u;
	Engine::FProfilerCaptureWindow m_SaveWindowCoverage{};
	double m_fWindowCpuAvgMs = 0.0;
	double m_fWindowCpuMaxMs = 0.0;
	double m_fWindowGpuAvgMs = 0.0;
	double m_fWindowGpuMaxMs = 0.0;
	size_t m_iWindowFrames = 0u;
	Engine::FProfilerLiveStats m_Live{};
	Engine::FProfilerFrame m_LatestFrame{};
	// 마지막 CPU 프레임의 관측 비용. Refresh에서 한 번만 만들고 컬링 화면에서 조회한다.
	map<string, f64_t> m_LatestCpuScopeMs;
	bool_t m_bLatestCpuTimingsComplete = false;
	// 완료 CPU snapshot의 QPC 경계가 바뀔 때만 다시 집계한다. GPU query 완료는 이 캐시와 무관하다.
	FProfilerThreadSummary m_ThreadSummary;
	uint64_t m_iThreadFirstTick = 0, m_iThreadLastTick = 0;
	size_t m_iThreadSnapshotFrames = 0;
	int32_t m_iThreadWindowInput = 0;
	double m_fUnattributedCpuMs = 0.0;
	bool_t m_bCpuSortSelf = true;
	bool_t m_bMainThreadOnly = true;
	bool_t m_bGpuSortSelf = true;
	bool_t m_bLiveValid = false;
	vector<string> m_ScopeNames;
	vector<Engine::FProfilerScopeAggregate> m_Aggregates;
	// ProfilerTool.cpp의 CProfilerTool::Render_Bottlenecks에서 Aggregate 값을 읽는다.
	struct FVisibleCpuRow final
	{
		const char* Name = nullptr;
		const Engine::FProfilerScopeAggregate* Aggregate = nullptr;
	};
	vector<FVisibleCpuRow> m_VisibleCpuRows;
	string m_strCpuRowFilter;
	bool_t m_bCpuRowsDirty = true;
	bool_t m_bCpuRowsImGuiOnly = false;
	bool_t m_bCpuRowsShowUnobserved = true;
	vector<Engine::FProfilerGpuScopeAggregate> m_GpuAggregates;
	size_t m_iGpuValidFrames = 0u;
	size_t m_iGpuFrameValidFrames = 0u;
	size_t m_iGpuPartialFrames = 0u;
	vector<Engine::FProfilerLongOperation> m_LongOperations;
	array<char_t, 96> m_Filter = {};
	array<char_t, 241> m_CaptureName = {};
	vector<FProfilerCaptureFile> m_CaptureFiles;
	string m_strSelectedCaptureId;
	string m_strCaptureFilesStatus;
	bool_t m_bCaptureFilesLoaded = false;
	string m_strCaptureStatus;
	CProfilerCaptureExporter m_Exporter;
	// raw 보관 창은 slider 선택에 그대로 쓰고, 비교용 전개는 선택한 이전/현재 두 프레임만 소유한다.
	Engine::FProfilerCaptureSnapshot m_FrameComparisonSnapshot;
	FProfilerComparisonCapture m_ComparisonFrames;
	FProfilerComparisonRows m_FrameComparisonRows, m_BaselineRows;
	array<map<string, FProfilerComparisonMean>, 2> m_FrameComparisonMeans;
	array<FProfilerComparisonCapture, 2> m_Baselines;
	array<map<string, FProfilerComparisonMean>, 2> m_BaselineMeans;
	array<array<char, 241>, 2> m_BaselineLabels{};
	string m_ComparisonStatus;
	bool m_bComparisonRefresh = true, m_bFollowComparisonFrames = true;
	int m_iComparisonFrame = 0;
	int m_iComparedFrame = -1;
	Engine::FProfilerCaptureSnapshot m_RecentFrameSnapshot, m_TimelineSnapshot;
	vector<FProfilerTimelineEvent> m_TimelineEvents;
	FProfilerTimelineView m_CpuTimelineView, m_GpuTimelineView;
	bool m_bTimelineFollow = true, m_bTimelineRefresh = true;
	bool m_bTimelinePreferGpu = true;
	// UI 스레드에서만 사용하는 축 표시/드래그 상태. CPU·GPU 계측 시계와 저장 데이터는 변경하지 않는다.
	int32_t m_iTimelineAxisMode = 0;
	array<f32_t, 2> m_fTimelineAxisWidths{};
	array<bool_t, 2> m_bTimelineBlankPan{};
	int m_iTimelineFrame = -1, m_iTimelineBuiltFrame = -1, m_iTimelineSelectedEvent = -1;
	float m_fCandidateTargetFps = 60.f;
	int m_iCandidateDrawThreshold = 1000;
	vector<Engine::FProfilerMemoryStats> m_MemorySamples;
	double m_fLastMemoryRefresh = -1.0;

};

NS_END
