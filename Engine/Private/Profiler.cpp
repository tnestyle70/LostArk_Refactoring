#include "Profiler.h"
#include "Engine_StdDefines.h"
#include "ProfilerFrameScopes.h"
#include <psapi.h>

using namespace Engine;

#include "Profiler_Geometry.inl"

NS_BEGIN(Engine::ProfilerFrameScopes)
// 호출 위치 · Profiler.cpp의 CProfiler::End_GpuScope
// 드로우 시점 앞뒤의 카운터 차이를 구해 그 작업이 추가한 드로우·정점·인덱스 등을 분리한다.
FProfilerDrawStats Draw_Difference(const FProfilerDrawStats& end, const FProfilerDrawStats& begin)
{
	return {
		end.DrawCalls - begin.DrawCalls,
		end.InstancedDrawCalls - begin.InstancedDrawCalls,
		end.Instances - begin.Instances,
		end.Indices - begin.Indices,
		end.MeshDrawCalls - begin.MeshDrawCalls,
		end.MeshInstances - begin.MeshInstances,
		end.MeshIndices - begin.MeshIndices};
}

// 호출 위치 · Profiler.cpp의 CProfiler::Get_GpuScopeAggregates
// 하위 작업에서 얻은 드로우 통계를 상위 집계의 대응 카운터에 더한다.
void Add_DrawStats(FProfilerDrawStats& total, const FProfilerDrawStats& value)
{
	total.DrawCalls += value.DrawCalls;
	total.InstancedDrawCalls += value.InstancedDrawCalls;
	total.Instances += value.Instances;
	total.Indices += value.Indices;
	total.MeshDrawCalls += value.MeshDrawCalls;
	total.MeshInstances += value.MeshInstances;
	total.MeshIndices += value.MeshIndices;
}

// 호출 위치 · Profiler.cpp의 CProfiler::CProfiler
// 프로파일러 객체를 구분할 식별자를 발급해 이전 인스턴스의 캐시와 토큰을 구별한다.
uint64_t Allocate_InstanceId()
{
	static std::atomic_uint64_t nextId{1};
	const uint64_t id = nextId.fetch_add(1, std::memory_order_relaxed);

	if (id == 0)
	{
		std::terminate(); // ID가 한 바퀴 돌아 0이 되면 종료해 이전 캐시 ID가 다시 쓰이는 일을 막는다.
	}

	return id;
}

// 대표 호출 위치 · Profiler.cpp의 CProfiler::Begin_Scope
// 각 스레드가 자신이 연 CPU 구간을 따로 쌓도록 thread_local 스택을 돌려준다.
FOpenScopeStack& Current_ThreadStack() noexcept
{
	static thread_local FOpenScopeStack openScopes{};

	return openScopes;
}
NS_END

NS_BEGIN(Engine)
// 생성 시 인스턴스 식별자를 한 번 할당해 이전 프로파일러의 스레드별 수집 상태와 새 수집 세대를 구별한다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Initialize_Engine에서 CProfiler 인스턴스를 생성한다.
CProfiler::CProfiler() : m_InstanceId(ProfilerFrameScopes::Allocate_InstanceId())
{
}

// 호출 위치 · Client.cpp의 wWinMain
// 새 프레임 번호·시작 tick과 카운터를 준비하고, 현재 캡처 정책이 허용하면 GPU 프레임 질의를 시작한다.
void CProfiler::Begin_Frame()
{
	// 판단 1. capture 정지 중에도 실제 main-loop 프레임을 센다. GPU query 지연을 capture 번호로 대신 계산하지 않는다.
	++m_PollFrameNumber;
	Begin_GeometryFrame();

	if (m_ResetRequested.exchange(false, std::memory_order_relaxed))
	{
		Reset_History();
	}

	const bool enabled = m_Enabled.load(std::memory_order_relaxed);
	const bool previous = m_Collecting.exchange(enabled, std::memory_order_relaxed);

	if (previous != enabled)
	{
		m_CaptureEpoch.fetch_add(1, std::memory_order_relaxed);
		m_PreviousFrameBeginTick = 0;
		m_PreviousFrameEndTick = 0;

		for (auto& counter : m_AtomicCounters)
		{
			counter.store(0, std::memory_order_relaxed);
		}

		lock_guard lock(m_Mutex);

		m_PendingScopes.clear();
		m_PendingDroppedCpuScopes = 0;
	}

	if (!enabled)
	{
		return;
	}

	m_FrameActive = true;
	++m_FrameNumber;
	{
		lock_guard lock(m_Mutex);

		m_SharedFrameNumber = m_FrameNumber;
	}
	m_CurrentFrame = {};
	m_CurrentFrame.FrameNumber = m_FrameNumber;

	const bool detail = m_RequestedDetailedScopes.load(std::memory_order_relaxed);

	m_DetailedScopes.store(detail, std::memory_order_relaxed);
	m_CurrentFrame.DetailedCpuScopes = detail;
	m_CurrentFrame.GpuScopesSupported = m_GpuScopeQueriesAvailable;
	m_ModelAnimationWork.clear();
	m_SubmittedModels.clear();
	m_SubmittedMeshKeys.fill(nullptr);
	m_SubmittedMeshCount = 0;
	m_FrameBeginTick = Query_Tick();
	m_CurrentFrame.FrameBeginTick = m_FrameBeginTick;

	if (m_PreviousFrameBeginTick != 0 && m_FrameBeginTick >= m_PreviousFrameBeginTick)
	{
		m_CurrentFrame.FrameIntervalMs = Ticks_ToMs(m_FrameBeginTick - m_PreviousFrameBeginTick);

		if (m_PreviousFrameEndTick >= m_PreviousFrameBeginTick && m_FrameBeginTick >= m_PreviousFrameEndTick)
		{
			m_CurrentFrame.PreviousCpuFrameMs = Ticks_ToMs(m_PreviousFrameEndTick - m_PreviousFrameBeginTick);
			m_CurrentFrame.FrameGapMs = Ticks_ToMs(m_FrameBeginTick - m_PreviousFrameEndTick);
		}
	}

	m_PreviousFrameBeginTick = m_FrameBeginTick;
	Sample_Memory(m_FrameBeginTick);
	Begin_GpuFrame(m_FrameNumber);
}

// 호출 위치 · Client.cpp의 wWinMain
// 시작한 프레임의 끝 시간과 GPU 종료 질의를 기록해 이번 프레임을 히스토리로 넘길 준비를 한다.
void CProfiler::End_Frame()
{
	End_GeometryFrame();

	// 판단 1. 측정 중인 CPU 프레임이 없어도 이전 GPU 질의의 완료는 따로 확인한다. 활성 프레임인 경우에만 종료 시각과 메모리 표본을 이번 기록에 넣는다.
	if (!m_FrameActive)
	{
		Resolve_GpuFrames(m_PollFrameNumber);
		return;
	}

	m_FrameActive = false;

	const uint64_t endTick = Query_Tick();

	m_CurrentFrame.FrameEndTick = endTick;
	m_CurrentFrame.Memory = m_MemorySample;

	if (m_CurrentFrame.Memory.Sampled && endTick >= m_CurrentFrame.Memory.SampleTick)
	{
		m_CurrentFrame.Memory.AgeMs = Ticks_ToMs(endTick - m_CurrentFrame.Memory.SampleTick);
	}

	m_PreviousFrameEndTick = endTick;
	m_CurrentFrame.CpuFrameMs =
		static_cast<double>(endTick - m_FrameBeginTick) * 1000.0 / static_cast<double>(m_Frequency.QuadPart);

	for (const auto& [model, work] : m_ModelAnimationWork)
	{
		FProfilerAnimationStats& stats = m_CurrentFrame.Animation;
		++stats.UpdatedModels;
		stats.UpdateCalls += work.Calls;
		stats.CpuMs += work.CpuMs;

		if (m_SubmittedModels.find(model) != m_SubmittedModels.end())
		{
			++stats.SubmittedUpdatedModels;
		}
		else
		{
			++stats.NotSubmittedUpdatedModels;
			stats.NotSubmittedCpuMs += work.CpuMs;
		}
	}

	for (size_t index = 0; index < m_AtomicCounters.size(); ++index)
	{
		m_CurrentFrame.Counters[index] = m_AtomicCounters[index].exchange(0, std::memory_order_relaxed);
	}

	{
		/* 이전 프레임 뒤 종료된 모든 thread의 scope를 현재 프레임에 기록한다. */
		lock_guard lock(m_Mutex);

		m_CurrentFrame.DroppedCpuScopes = m_PendingDroppedCpuScopes;
		m_PendingDroppedCpuScopes = 0;
		m_CurrentFrame.CpuScopes = std::move(m_PendingScopes);
		m_PendingScopes.clear();

		if (m_History.size() < MAX_HISTORY_FRAMES)
		{
			m_PendingScopes.reserve(128);
		}
	}

	End_GpuFrame(m_FrameNumber);
	Commit_CurrentFrame();
	Resolve_GpuFrames(m_PollFrameNumber);
}

// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Begin_Capture
// 수집 활성 상태를 바꾸고 캡처 세대·열린 측정 상태를 정리해 이전 실행의 결과가 새 캡처에 들어가지 않게 한다.
void CProfiler::Set_Enabled(bool enabled) noexcept
{
	m_Enabled.store(enabled, std::memory_order_relaxed);
}

// 대표 호출 위치 · Character.cpp의 CCharacter::Apply_LocalMoveSnapshot
// 현재 프로파일러의 수집 플래그를 읽는다. 세부 구간이나 GPU 질의가 가능한지는 별도의 조건이다.
bool CProfiler::Is_Enabled() const noexcept
{
	return m_Enabled.load(std::memory_order_relaxed);
}

void CProfiler::Set_DetailedScopesEnabled(bool enabled) noexcept
{
	m_RequestedDetailedScopes.store(enabled, std::memory_order_relaxed);
}

// 대표 호출 위치 · Profiler.cpp의 CProfiler::Begin_Frame
// 캡처 히스토리와 연관된 집계를 비우고 이전 세대의 열린 표본을 새 결과와 구분한다.
void CProfiler::Reset_History()
{
	// 판단 1. 캡처 히스토리와 연관된 집계를 비우고 이전 세대의 열린 표본을 새 결과와 구분한다.
	if (m_FrameActive.load(std::memory_order_relaxed))
	{
		m_ResetRequested.store(true, std::memory_order_relaxed);
		return;
	}

	m_CaptureEpoch.fetch_add(1, std::memory_order_relaxed);
	lock_guard lock(m_Mutex);

	m_History.clear();
	m_EvictedHistoryFrames = 0;
	m_MemorySample = {}; // Reset 직전의 메모리 표본이 새 이력에 섞이지 않도록 함께 비운다.
	m_PendingScopes.clear();
	m_LongOperations.clear();
	m_DroppedCpuScopes = 0;
	m_PendingDroppedCpuScopes = 0;
	m_PreviousFrameBeginTick = 0;
	m_PreviousFrameEndTick = 0;
	m_DroppedGpuFrames = 0;
	m_DroppedGpuScopes = 0;
	m_DroppedModelAnimationSamples = 0;
}

uint32_t CProfiler::Register_ScopeName(string_view name)
{
	return Intern_Name(name);
}

// 호출 위치 · Profiler.h의 CProfilerScope::CProfilerScope
// CPU 구간 이름을 ID로 해석해 현재 스레드 스택에 시작 tick과 깊이·세대를 기록한다.
uint32_t CProfiler::Begin_Scope(string_view name)
{
	// 판단 1. CPU 구간 이름을 ID로 해석해 현재 스레드 스택에 시작 tick과 깊이·세대를 기록한다.
	if (!m_Collecting.load(std::memory_order_relaxed))
	{
		return UINT32_MAX;
	}

	ProfilerFrameScopes::FOpenScopeStack& openScopes = ProfilerFrameScopes::Current_ThreadStack();

	if (openScopes.Count >= ProfilerFrameScopes::MAX_OPEN_SCOPES_PER_THREAD)
	{
		lock_guard lock(m_Mutex);
		++m_DroppedCpuScopes;
		++m_PendingDroppedCpuScopes;
		return UINT32_MAX;
	}

	ProfilerFrameScopes::FOpenScope open{};
	open.NameId = Intern_Name(name);
	open.Depth = openScopes.Count;
	open.BeginTick = Query_Tick();
	open.CaptureEpoch = m_CaptureEpoch.load(std::memory_order_relaxed);
	openScopes.Scopes[openScopes.Count] = open;

	return openScopes.Count++;
}

// 호출 위치 · Profiler.h의 CProfilerScope::~CProfilerScope
// 스레드 스택의 해당 구간을 닫고 포함 시간과 실행 스레드 정보를 수집 중인 프레임에 반영한다.
void CProfiler::End_Scope(uint32_t token) noexcept
{
	ProfilerFrameScopes::FOpenScopeStack& openScopes = ProfilerFrameScopes::Current_ThreadStack();

	if (token >= openScopes.Count)
	{
		return;
	}

	const uint64_t endTick = Query_Tick();
	const ProfilerFrameScopes::FOpenScope open = openScopes.Scopes[token];
	/* token까지 풀면서 End_Scope가 빠진 내부 scope도 닫아 이후 중첩 깊이를 복구한다. */
	openScopes.Count = token;

	if (!m_Collecting.load(std::memory_order_relaxed) ||
		open.CaptureEpoch != m_CaptureEpoch.load(std::memory_order_relaxed))
	{
		return;
	}

	FProfilerScopeSample sample{};
	sample.NameId = open.NameId;
	sample.Depth = open.Depth;
	sample.ThreadId = GetCurrentThreadId();
	sample.BeginTick = open.BeginTick;
	sample.EndTick = endTick;

	const double durationMs = Ticks_ToMs(endTick - open.BeginTick);

	lock_guard lock(m_Mutex);

	// 판단 1. 잠금을 기다리는 동안 프레임 소유자가 캡처를 초기화했을 수 있으므로, 기록하기 전에 수집 여부와 캡처 세대를 다시 확인한다.
	if (!m_Collecting.load(std::memory_order_relaxed) ||
		open.CaptureEpoch != m_CaptureEpoch.load(std::memory_order_relaxed))
	{
		return;
	}

	size_t sampleLimit = ProfilerFrameScopes::MAX_SCOPES_PER_FRAME - ProfilerFrameScopes::MAIN_PASS_SCOPE_RESERVE;

	if (sample.ThreadId == m_MainThreadId)
	{
		if (sample.Depth <= 2)
		{
			sampleLimit = ProfilerFrameScopes::MAX_SCOPES_PER_FRAME;
		}
		else if (sample.Depth == 3)
		{
			sampleLimit = ProfilerFrameScopes::MAX_SCOPES_PER_FRAME - ProfilerFrameScopes::MAIN_ROOT_SCOPE_RESERVE;
		}
	}

	if (m_PendingScopes.size() < sampleLimit)
	{
		// sample 수와 vector 용량 증가를 함께 제한하며 history ring의 buffer를 재사용한다.
		if (m_PendingScopes.size() == m_PendingScopes.capacity())
		{
			m_PendingScopes.reserve((std::min)(ProfilerFrameScopes::MAX_SCOPES_PER_FRAME,
											   (std::max)(size_t{128}, m_PendingScopes.capacity() * 2)));
		}

		m_PendingScopes.push_back(sample);
	}
	else
	{
		++m_DroppedCpuScopes;
		++m_PendingDroppedCpuScopes;
	}

	if (durationMs >= LONG_OPERATION_THRESHOLD_MS)
	{
		FProfilerLongOperation operation{};
		operation.Sequence = ++m_LongOperationSequence;
		operation.FrameNumber = m_SharedFrameNumber;
		operation.NameId = sample.NameId;
		operation.ThreadId = sample.ThreadId;
		operation.DurationMs = durationMs;
		m_LongOperations.push_back(operation);

		while (m_LongOperations.size() > MAX_LONG_OPERATIONS)
		{
			m_LongOperations.pop_front();
		}
	}
}

// 호출 위치 · Profiler.h의 CProfilerGpuScope::CProfilerGpuScope
// 현재 GPU 질의 슬롯에서 구간의 시작 timestamp를 발행하고 나중에 종료할 토큰을 돌려준다.
uint32_t CProfiler::Begin_GpuScope(string_view name, bool collectPipeline)
{
	// 판단 1. 현재 GPU 질의 슬롯에서 구간의 시작 timestamp를 발행하고 나중에 종료할 토큰을 돌려준다.
	if (GetCurrentThreadId() != m_MainThreadId || !m_Collecting.load(std::memory_order_relaxed) || !m_FrameActive ||
		!m_GpuScopeQueriesAvailable || m_ActiveGpuSlot == UINT32_MAX)
	{
		return UINT32_MAX;
	}

	FGpuQuerySlot& slot = m_GpuSlots[m_ActiveGpuSlot];

	if (slot.ScopeCount >= MAX_GPU_SCOPES_PER_FRAME)
	{
		++m_CurrentFrame.DroppedGpuScopes;
		lock_guard lock(m_Mutex);
		++m_DroppedGpuScopes;
		return UINT32_MAX;
	}

	const uint32_t index = slot.ScopeCount++;
	FGpuScopeQuery& scope = slot.Scopes[index];
	scope.NameId = Intern_Name(name);
	scope.Depth = slot.OpenScopeCount;
	scope.Ended = false;
	scope.DrawBegin = Read_DrawCounters();
	scope.Draw = {};
	scope.PipelineIndex = UINT32_MAX;

	if (collectPipeline && m_GpuPipelineQueriesAvailable && slot.PipelineScopeCount < MAX_GPU_PIPELINE_SCOPES_PER_FRAME)
	{
		scope.PipelineIndex = slot.PipelineScopeCount++;
		m_pContext->Begin(slot.PassPipelines[scope.PipelineIndex].Get());
	}

	if (m_NextGpuScopeToken == UINT32_MAX)
	{
		m_NextGpuScopeToken = 0;
	}

	scope.Token = m_NextGpuScopeToken++;
	slot.OpenScopes[slot.OpenScopeCount++] = index;
	m_pContext->End(scope.Begin.Get());

	return scope.Token;
}

// 호출 위치 · Profiler.h의 CProfilerGpuScope::~CProfilerGpuScope
// Begin_GpuScope에서 받은 토큰의 종료 timestamp를 발행한다. 경과 시간은 GPU 결과가 준비된 후에 얻는다.
void CProfiler::End_GpuScope(uint32_t token) noexcept
{
	// 판단 1. 시작한 스레드와 활성 GPU 슬롯에 속한 유효 토큰만 닫는다. 같은 이름을 가진 다른 프레임의 미완료 질의를 종료하지 않는다.
	if (GetCurrentThreadId() != m_MainThreadId || token == UINT32_MAX || m_ActiveGpuSlot == UINT32_MAX)
	{
		return;
	}

	FGpuQuerySlot& slot = m_GpuSlots[m_ActiveGpuSlot];

	for (uint32_t position = slot.OpenScopeCount; position > 0; --position)
	{
		const uint32_t index = slot.OpenScopes[position - 1];

		if (slot.Scopes[index].Token != token)
		{
			continue;
		}

		while (slot.OpenScopeCount >= position)
		{
			FGpuScopeQuery& scope = slot.Scopes[slot.OpenScopes[--slot.OpenScopeCount]];
			scope.Draw = ProfilerFrameScopes::Draw_Difference(Read_DrawCounters(), scope.DrawBegin);
			m_pContext->End(scope.End.Get());

			if (scope.PipelineIndex != UINT32_MAX)
			{
				m_pContext->End(slot.PassPipelines[scope.PipelineIndex].Get());
			}

			scope.Ended = true;
		}

		return;
	}
}

// 호출 위치 · Profiler.h의 CProfilerWorkScope::CProfilerWorkScope
// 작업 시작 tick·프레임과 캡처 세대를 토큰에 담는다. 호출자는 같은 토큰을 End_Work에 넘긴다.
FProfilerWorkToken CProfiler::Begin_Work(EProfilerWork work) const noexcept
{
	// 판단 1. 작업 시작 tick·프레임과 캡처 세대를 토큰에 담는다.
	if (!m_Collecting.load(std::memory_order_relaxed) || !m_FrameActive.load(std::memory_order_relaxed) ||
		GetCurrentThreadId() != m_MainThreadId ||
		static_cast<size_t>(work) >= static_cast<size_t>(EProfilerWork::Count))
	{
		return {};
	}

	return {Query_Tick(), m_FrameNumber, m_CaptureEpoch.load(std::memory_order_relaxed), m_InstanceId};
}

// 호출 위치 · Profiler.h의 CProfilerWorkScope::~CProfilerWorkScope
// 시작 토큰이 현재 프로파일러와 캡처에 속하는지 확인해 해당 작업 종류의 시간과 호출 수를 누적한다.
void CProfiler::End_Work(EProfilerWork work, FProfilerWorkToken token) noexcept
{
	if (token.BeginTick == 0 || !m_Collecting.load(std::memory_order_relaxed) ||
		!m_FrameActive.load(std::memory_order_relaxed) || GetCurrentThreadId() != m_MainThreadId ||
		token.InstanceId != m_InstanceId || token.FrameNumber != m_FrameNumber ||
		token.CaptureEpoch != m_CaptureEpoch.load(std::memory_order_relaxed))
	{
		return;
	}

	const size_t index = static_cast<size_t>(work);

	if (index >= m_CurrentFrame.CpuWork.size())
	{
		return;
	}

	const uint64_t endTick = Query_Tick();

	// 판단 1. 종료 tick이 시작보다 작으면 경과 시간을 양수로 계산할 수 없다. 잘못된 표본을 작업 시간에 합산하지 않는다.
	if (endTick < token.BeginTick)
	{
		return;
	}

	auto& stats = m_CurrentFrame.CpuWork[index];
	++stats.Calls;
	stats.CpuMs += Ticks_ToMs(endTick - token.BeginTick);
}

// 호출 위치 · GameInstance.cpp의 CGameInstance::Initialize_Engine
// 고해상도 카운터와 측정 장치 상태를 준비한다. CPU 측정과 비동기 GPU 질의의 가용 상태를 이후 프레임이 확인한다.
HRESULT CProfiler::Initialize(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	// 판단 1. 고해상도 카운터와 측정 장치 상태를 준비한다. CPU 측정과 비동기 GPU 질의의 가용 상태를 이후 프레임이 확인한다.
	if (nullptr == device || nullptr == context || !QueryPerformanceFrequency(&m_Frequency) ||
		0 == m_Frequency.QuadPart)
	{
		return E_INVALIDARG;
	}

	m_pDevice = std::move(device);
	m_pContext = std::move(context);
	m_MainThreadId = GetCurrentThreadId();
	m_pMemoryAdapter.Reset();
	m_MemoryAdapterIdentityValid = false;
	m_MemoryAdapterLuid = {};
	m_MemorySample = {};
	m_LastMemoryPollTick = 0;
	ComPtr<IDXGIDevice> dxgiDevice;
	ComPtr<IDXGIAdapter> adapter;

	if (SUCCEEDED(m_pDevice.As(&dxgiDevice)) && SUCCEEDED(dxgiDevice->GetAdapter(adapter.GetAddressOf())))
	{
		DXGI_ADAPTER_DESC desc{};

		if (SUCCEEDED(adapter->GetDesc(&desc)))
		{
			m_MemoryAdapterIdentityValid = true;
			m_MemoryAdapterLuid = desc.AdapterLuid;
		}

		(void)adapter.As(&m_pMemoryAdapter);
	}

	m_GpuQueriesAvailable = Create_GpuQueries();
	Initialize_Geometry();

	return S_OK;
}

// 대표 호출 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::SaveJsonImpl
// 작업 종류 열거값을 진단 화면과 저장 기록에서 읽을 수 있는 고정 이름으로 연결한다.
const char* CProfiler::Get_WorkName(EProfilerWork work) noexcept
{
	// 판단 1. 작업 종류 열거값을 진단 화면과 저장 기록에서 읽을 수 있는 고정 이름으로 연결한다.
	static constexpr const char* names[] = {"Map.Batch.Render",      "Map.Batch.Visibility",
											"Map.Batch.Material",    "Map.Batch.Pass",
											"Map.Batch.Draw",        "Map.Object.Render",
											"Map.Water.Render",      "Npc.Update",
											"Npc.LateUpdate",        "Npc.Render",
											"Ambient.Visibility",    "Ambient.Advance",
											"Ambient.Submit",        "Map.Object.ShaderResources",
											"Map.Object.Material",   "Map.Object.Pass",
											"Map.Object.Draw",       "Mesh.Instanced.Validate",
											"Mesh.Instanced.BindIA", "Mesh.Instanced.Draw"};
	static_assert(std::size(names) == static_cast<size_t>(EProfilerWork::Count));
	const size_t index = static_cast<size_t>(work);

	return index < std::size(names) ? names[index] : "<invalid>";
}

// 호출 위치 · Profiler.h의 CProfilerModelAnimationScope::CProfilerModelAnimationScope
// 특정 모델의 애니메이션 갱신이 시작한 프레임 번호와 tick을 잡아 호출자가 종료 때 사용하도록 한다.
FProfilerModelAnimationToken CProfiler::Begin_ModelAnimation() const noexcept
{
	// 판단 1. 특정 모델의 애니메이션 갱신이 시작한 프레임 번호와 tick을 잡아 호출자가 종료 때 사용하도록 한다.
	if (GetCurrentThreadId() != m_MainThreadId || !m_FrameActive || !m_Collecting.load(std::memory_order_relaxed))
	{
		return {};
	}

	return {Query_Tick(), m_FrameNumber};
}

// 호출 위치 · Profiler.h의 CProfilerModelAnimationScope::~CProfilerModelAnimationScope
// 모델 애니메이션의 시작 토큰으로 경과 시간을 구해 현재 프레임의 모델별 작업량에 합산한다.
void CProfiler::End_ModelAnimation(const void* model, FProfilerModelAnimationToken token)
{
	// 판단 1. 시작한 프레임과 종료 프레임이 다르면 시간을 이번 프레임에 합치지 않는다. 버린 표본을 별도 집계해 측정 누락을 추적한다.
	if (!model || token.BeginTick == 0 || GetCurrentThreadId() != m_MainThreadId)
	{
		return;
	}

	if (!m_FrameActive || token.FrameNumber != m_FrameNumber)
	{
		lock_guard lock(m_Mutex);
		++m_DroppedModelAnimationSamples;
		return;
	}

	const uint64_t end = Query_Tick();

	if (end < token.BeginTick)
	{
		return;
	}

	auto found = m_ModelAnimationWork.find(model);

	if (found == m_ModelAnimationWork.end())
	{
		if (m_ModelAnimationWork.size() >= MAX_ANIMATION_MODELS_PER_FRAME)
		{
			++m_CurrentFrame.Animation.DroppedSamples;
			lock_guard lock(m_Mutex);
			++m_DroppedModelAnimationSamples;
			return;
		}

		found = m_ModelAnimationWork.emplace(model, FModelAnimationWork{}).first;
	}

	FModelAnimationWork& work = found->second;
	++work.Calls;
	work.CpuMs += Ticks_ToMs(end - token.BeginTick);
}

// 대표 호출 위치 · Model.cpp의 CModel::Render
// 그리기 단계가 실제로 제출한 모델 정보를 이번 프레임의 모델 통계에 기록한다.
void CProfiler::Record_ModelSubmitted(const void* model)
{
	if (!model || GetCurrentThreadId() != m_MainThreadId || !m_FrameActive ||
		!m_Collecting.load(std::memory_order_relaxed) || m_SubmittedModels.find(model) != m_SubmittedModels.end())
	{
		return;
	}

	// 판단 1. 한 프레임에 저장하는 모델 수를 제한한다. 장면이 커져도 프로파일러가 제출 목록을 무제한으로 늘리며 제품 메모리를 소모하지 않게 한다.
	if (m_SubmittedModels.size() >= MAX_ANIMATION_MODELS_PER_FRAME)
	{
		++m_CurrentFrame.Animation.DroppedSamples;
		lock_guard lock(m_Mutex);
		++m_DroppedModelAnimationSamples;
		return;
	}

	m_SubmittedModels.insert(model);
}

// 대표 호출 위치 · Mesh.cpp의 CMesh::Render
// 실제로 제출한 메시의 식별값·그리기 통계를 누적해 모델 전체와 메시 단위 작업을 구분한다.
void CProfiler::Record_MeshSubmitted(
	const void* mesh,
	uint32_t indexCount,
	uint32_t instances,
	string_view meshName,
	uint32_t vertexCount,
	uint32_t materialSlot)
{
	if (!mesh || instances == 0u || !m_Collecting.load(std::memory_order_relaxed) ||
		!m_FrameActive.load(std::memory_order_relaxed) || GetCurrentThreadId() != m_MainThreadId)
	{
		return;
	}

	Add_Counter(EProfilerCounter::MeshDrawCalls);
	Add_Counter(EProfilerCounter::MeshInstances, instances);
	Add_Counter(EProfilerCounter::MeshIndices, uint64_t(indexCount) * instances);

	if (m_DetailedScopes.load(std::memory_order_relaxed))
	{
		if (m_CurrentFrame.MeshDraws.size() < MAX_MESH_DRAWS_PER_FRAME)
		{
			// 판단 1. 상세 계측을 명시적으로 켰을 때만 제한된 크기의 block을 할당한다.
			if (m_CurrentFrame.MeshDraws.empty())
			{
				m_CurrentFrame.MeshDraws.reserve(MAX_MESH_DRAWS_PER_FRAME);
			}

			FProfilerMeshDrawSample sample{};
			sample.MeshNameId = Intern_Name(meshName.empty() ? string_view("(unnamed mesh)") : meshName);
			sample.VertexCount = vertexCount;
			sample.IndexCount = indexCount;
			sample.Instances = instances;
			sample.MaterialSlot = materialSlot;

			if (m_ActiveGpuSlot != UINT32_MAX && m_CurrentFrame.DroppedGpuScopes == 0)
			{
				const auto& gpu = m_GpuSlots[m_ActiveGpuSlot];

				if (gpu.OpenScopeCount)
				{
					sample.PassNameId = gpu.Scopes[gpu.OpenScopes[gpu.OpenScopeCount - 1]].NameId;
				}
			}

			m_CurrentFrame.MeshDraws.push_back(sample);
		}
		else
		{
			++m_CurrentFrame.DroppedMeshDraws;
		}
	}

	constexpr size_t mask = MAX_UNIQUE_MESHES_PER_FRAME * 2 - 1;
	static_assert((mask & (mask + 1)) == 0);
	const uintptr_t address = reinterpret_cast<uintptr_t>(mesh);
	size_t slot = static_cast<size_t>((address >> 4) ^ (address >> 19)) & mask;

	while (m_SubmittedMeshKeys[slot] != nullptr)
	{
		if (m_SubmittedMeshKeys[slot] == mesh)
		{
			return;
		}

		slot = (slot + 1) & mask;
	}

	if (m_SubmittedMeshCount == MAX_UNIQUE_MESHES_PER_FRAME)
	{
		// 서로 다른 메시의 기록 한도에 도달해도 전체 제출 횟수는 정확하다. 고유 메시 수에는 그때까지 확인한 개수만 남는다.
		Add_Counter(EProfilerCounter::DroppedMeshSamples);
		return;
	}

	m_SubmittedMeshKeys[slot] = mesh;
	++m_SubmittedMeshCount;
	Add_Counter(EProfilerCounter::UniqueMeshes);
}

// 뷰포트가 표시된 시점에 해당 출력의 present 기록을 프레임 통계에 반영한다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CProfiler::Record_ViewportPresent에 대한 명시적 호출식을 확인하지 못했다.
void CProfiler::Record_ViewportPresent(const FProfilerViewportPresent& sample)
{
	// 판단 1. 뷰포트가 표시된 시점에 해당 출력의 present 기록을 프레임 통계에 반영한다.
	if (GetCurrentThreadId() != m_MainThreadId || !m_FrameActive || !m_Collecting.load(std::memory_order_relaxed))
	{
		return;
	}

	Add_Counter(EProfilerCounter::ImGuiPresentAttempts);

	if (sample.Result == DXGI_ERROR_WAS_STILL_DRAWING)
	{
		Add_Counter(EProfilerCounter::ImGuiPresentBusy);
	}
	else if (FAILED(sample.Result))
	{
		Add_Counter(EProfilerCounter::ImGuiPresentFailures);
	}
	else if (sample.Result == DXGI_STATUS_OCCLUDED)
	{
		Add_Counter(EProfilerCounter::ImGuiPresentOccluded);
	}

	if (m_CurrentFrame.ViewportPresents.size() >= 32)
	{
		++m_CurrentFrame.DroppedViewportPresents;
		return;
	}

	m_CurrentFrame.ViewportPresents.push_back(sample);
}

// 대표 호출 위치 · Profiler.cpp의 CProfiler::Record_ViewportPresent
// 수집 중인 프레임에서 선택한 카운터에 증가량을 더한다. 한 프레임의 누적량을 기록할 때 사용한다.
void CProfiler::Add_Counter(EProfilerCounter counter, uint64_t value) noexcept
{
	// 판단 1. 수집 중인 프레임에서 선택한 카운터에 증가량을 더한다. 한 프레임의 누적량을 기록할 때 사용한다.
	if (counter == EProfilerCounter::Indices)
	{
		Add_GeometryDirectIndices(value);
	}

	if (!m_Collecting.load(std::memory_order_relaxed) || !m_FrameActive)
	{
		return;
	}

	const size_t index = static_cast<size_t>(counter);

	if (index < m_AtomicCounters.size())
	{
		m_AtomicCounters[index].fetch_add(value, std::memory_order_relaxed);
	}
}

// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Submit_VisibleLevelPresentations
// 수집 중인 프레임의 지정 카운터를 관측값으로 대체한다. 누적 합계가 아닌 현재 상태를 기록할 때 사용한다.
void CProfiler::Set_Counter(EProfilerCounter counter, uint64_t value) noexcept
{
	// 판단 1. 수집 중인 프레임의 지정 카운터를 관측값으로 대체한다. 누적 합계가 아닌 현재 상태를 기록할 때 사용한다.
	if (!m_Collecting.load(std::memory_order_relaxed) || !m_FrameActive)
	{
		return;
	}

	const size_t index = static_cast<size_t>(counter);

	if (index < m_AtomicCounters.size())
	{
		m_AtomicCounters[index].store(value, std::memory_order_relaxed);
	}
}

// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh
// 히스토리 잠금 아래에서 요청한 최근 frameWindow와 이름 테이블을 복사해 호출자가 독립적인 캡처 사본을 보관할 수 있게 한다.
FProfilerCaptureSnapshot CProfiler::Snapshot(size_t frameWindow) const
{
	lock_guard lock(m_Mutex);
	FProfilerCaptureSnapshot snapshot{};
	snapshot.ScopeNames = m_ScopeNames;
	snapshot.CaptureWindow = Get_CaptureWindowLocked(frameWindow);

	const size_t count = (std::min)(frameWindow, m_History.size());
	snapshot.Frames.assign(m_History.end() - count, m_History.end());
	snapshot.DroppedCpuScopes = m_DroppedCpuScopes;
	snapshot.DroppedGpuFrames = m_DroppedGpuFrames;
	snapshot.DroppedGpuScopes = m_DroppedGpuScopes;
	snapshot.DroppedModelAnimationSamples = m_DroppedModelAnimationSamples;
	snapshot.GpuQueriesSupported = m_GpuQueriesAvailable;
	snapshot.GpuScopesSupported = m_GpuScopeQueriesAvailable;
	snapshot.MainThreadId = m_MainThreadId;
	snapshot.TicksPerSecond = static_cast<uint64_t>(m_Frequency.QuadPart);

	return snapshot;
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh
// 잠금 아래에서 요청한 최근 프레임 수를 실제 보유한 범위로 한정해 캡처 시작·끝 정보를 반환한다.
FProfilerCaptureWindow CProfiler::Get_CaptureWindow(size_t frameWindow) const
{
	lock_guard lock(m_Mutex);

	return Get_CaptureWindowLocked(frameWindow);
}

// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh
// 잠금 아래에서 현재의 수집 손실·상태 카운터를 outStats에 복사해 진단 UI가 내부 컨테이너를 직접 참조하지 않게 한다.
bool CProfiler::Get_LiveStats(FProfilerLiveStats& outStats) const
{
	lock_guard lock(m_Mutex);
	outStats = {};
	outStats.TotalDroppedCpuScopes = m_DroppedCpuScopes;
	outStats.TotalDroppedGpuFrames = m_DroppedGpuFrames;
	outStats.TotalDroppedGpuScopes = m_DroppedGpuScopes;
	outStats.TotalDroppedModelAnimationSamples = m_DroppedModelAnimationSamples;

	// 판단 1. 잠금 아래에서 현재의 수집 손실·상태 카운터를 outStats에 복사해 진단 UI가 내부 컨테이너를 직접 참조하지 않게 한다.
	if (m_History.empty())
	{
		return false;
	}

	const FProfilerFrame& latest = m_History.back();
	outStats.FrameNumber = latest.FrameNumber;
	outStats.DroppedCpuScopes = latest.DroppedCpuScopes;
	outStats.DetailedCpuScopes = latest.DetailedCpuScopes;
	outStats.CpuFrameMs = latest.CpuFrameMs;
	outStats.FrameIntervalMs = latest.FrameIntervalMs;
	outStats.FrameBeginTick = latest.FrameBeginTick;
	outStats.FrameEndTick = latest.FrameEndTick;
	outStats.Memory = latest.Memory;

	const uint64_t now = Query_Tick();

	if (outStats.Memory.Sampled && now >= outStats.Memory.SampleTick)
	{
		outStats.Memory.AgeMs = Ticks_ToMs(now - outStats.Memory.SampleTick);
	}

	outStats.PreviousCpuFrameMs = latest.PreviousCpuFrameMs;
	outStats.FrameGapMs = latest.FrameGapMs;
	outStats.Animation = latest.Animation;
	outStats.CpuWork = latest.CpuWork;
	outStats.Counters = latest.Counters;
	outStats.LatestFrameGpuStatus = latest.GpuStatus;
	outStats.GpuScopesSupported = m_GpuScopeQueriesAvailable;

	const auto gpuFrame = std::find_if(
		m_History.rbegin(),
		m_History.rend(),
		[](const FProfilerFrame& frame)
		{
			return frame.GpuValid;
		});

	if (gpuFrame != m_History.rend())
	{
		outStats.GpuFrameNumber = gpuFrame->FrameNumber;
		outStats.GpuFrameMs = gpuFrame->GpuFrameMs;
		outStats.GpuValid = true;
		outStats.GpuLatencyFrames = gpuFrame->GpuLatencyFrames;
		outStats.Pipeline = gpuFrame->Pipeline;
		outStats.GpuScopes = gpuFrame->GpuScopes;
		outStats.DroppedGpuScopes = gpuFrame->DroppedGpuScopes;
	}

	return true;
}

// 최근 maxFrames 범위에서 보관된 메모리 표본을 호출자의 배열로 복사한다.
// 호출 위치 · ProfilerTool_Memory.cpp의 CProfilerTool::Render_Memory
void CProfiler::Get_MemorySamples(size_t maxFrames, vector<FProfilerMemoryStats>& outSamples) const
{
	lock_guard lock(m_Mutex);
	outSamples.clear();

	const size_t count = (std::min)(maxFrames, m_History.size());
	const uint64_t now = Query_Tick();

	// 판단 1. 최근 maxFrames 범위에서 보관된 메모리 표본을 호출자의 배열로 복사한다.
	for (size_t i = 0; i < count; ++i)
	{
		const auto& memory = m_History[m_History.size() - 1u - i].Memory;

		if (!memory.Sampled)
		{
			continue;
		}

		if (!outSamples.empty())
		{
			const auto& previous = outSamples.back();

			if (previous.SampleTick == memory.SampleTick && previous.ProcessId == memory.ProcessId &&
				previous.SampleFrameNumber == memory.SampleFrameNumber)
			{
				continue;
			}
		}

		outSamples.push_back(memory);

		if (now >= memory.SampleTick)
		{
			outSamples.back().AgeMs = Ticks_ToMs(now - memory.SampleTick);
		}
	}

	std::reverse(outSamples.begin(), outSamples.end());
}

// 대표 호출 위치 · Profiler.cpp의 CProfiler::Begin_Frame
// QPC tick 차이를 초기화 때 저장한 주파수로 나눠 밀리초로 환산한다. 주파수가 없으면 0을 반환한다.
double CProfiler::Ticks_ToMs(uint64_t ticks) const noexcept
{
	// 판단 1. QPC tick 차이를 초기화 때 저장한 주파수로 나눠 밀리초로 환산한다. 주파수가 없으면 0을 반환한다.
	if (0 == m_Frequency.QuadPart)
	{
		return 0.0;
	}

	return static_cast<double>(ticks) * 1000.0 / static_cast<double>(m_Frequency.QuadPart);
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh
// 히스토리 잠금을 보유한 동안 완료된 프레임 수를 읽어 호출자가 조회 창의 크기를 정할 수 있게 한다.
size_t CProfiler::Get_HistoryFrameCount() const
{
	lock_guard lock(m_Mutex);

	return m_History.size();
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh
// 구간 이름 ID를 문자열로 풀 수 있도록 현재 이름 테이블을 잠금 아래 호출자의 벡터로 복사한다.
void CProfiler::Get_ScopeNames(vector<string>& outNames) const
{
	lock_guard lock(m_Mutex);
	outNames = m_ScopeNames;
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh
// 선택된 히스토리 구간의 CPU 샘플을 이름별로 모아 중첩 구간의 포함 시간과 자체 시간을 집계한다.
void CProfiler::Get_ScopeAggregates(size_t frameWindow, vector<FProfilerScopeAggregate>& outAggregates) const
{
	outAggregates.clear();
	lock_guard lock(m_Mutex);

	if (m_History.empty() || 0 == frameWindow)
	{
		return;
	}

	// 판단 1. End_Scope는 각 스레드에서 끝난 순서대로 구간을 기록한다. 부모가 도착할
	// 때 완료된 자식의 시간을 반영하면 패널을 갱신할 때마다 원본 프레임을 다시
	// 정렬할 필요가 없다. 구간 이름별 ID는 빈칸 없이 부여한 공용 인덱스다.
	// 사용 위치 · Profiler.cpp의 CProfiler::Get_ScopeAggregates
	struct FThreadReduction final
	{
		uint32_t ThreadId = 0;
		vector<FProfilerScopeAggregate> ByName;
		vector<size_t> Completed;
		size_t CompletedCount = 0;
	};
	vector<FThreadReduction> threads;
	threads.reserve(4);
	size_t lastThread = 0;
	const auto threadFor = [&](uint32_t id) -> FThreadReduction&
	{
		if (lastThread < threads.size() && threads[lastThread].ThreadId == id)
		{
			return threads[lastThread];
		}

		for (size_t i = 0; i < threads.size(); ++i)
		{
			if (threads[i].ThreadId == id)
			{
				lastThread = i;
				return threads[i];
			}
		}

		lastThread = threads.size();
		threads.emplace_back();
		FThreadReduction& added = threads.back();
		added.ThreadId = id;
		added.ByName.resize(m_ScopeNames.size());
		return added;
	};

	const size_t frameCount = (std::min)(frameWindow, m_History.size());
	bool selfComplete = true;

	for (size_t frameIndex = m_History.size() - frameCount; frameIndex < m_History.size(); ++frameIndex)
	{
		const FProfilerFrame& frame = m_History[frameIndex];
		const bool boundsKnown = frame.FrameBeginTick != 0 && frame.FrameEndTick >= frame.FrameBeginTick;
		selfComplete = selfComplete && frame.DroppedCpuScopes == 0 && boundsKnown;

		for (FThreadReduction& thread : threads)
		{
			thread.CompletedCount = 0;
		}

		const auto& frameScopes = frame.CpuScopes;
		const size_t scopeCount = frameScopes.size();
		const FProfilerScopeSample* scopes = frameScopes.data();

		for (size_t index = 0; index < scopeCount; ++index)
		{
			const FProfilerScopeSample& sample = scopes[index];

			// 판단 1-1. 완료된 event는 종료 프레임에 속한다. 부모·자식이 다른 프레임에 걸칠 수 있어 이 집계는 inclusive 시간만 유지한다.
			if (sample.BeginTick < frame.FrameBeginTick || sample.EndTick > frame.FrameEndTick ||
				sample.EndTick < sample.BeginTick)
			{
				selfComplete = false;
			}

			if (sample.NameId >= m_ScopeNames.size())
			{
				continue;
			}

			FThreadReduction& thread = threadFor(sample.ThreadId);

			// 판단 1-2. 입력 sample마다 최대 한 번 push하므로 상한 크기의 stack을 한 번 할당해 재사용한다.
			if (thread.Completed.size() < scopeCount)
			{
				thread.Completed.resize(scopeCount);
			}

			size_t* completed = thread.Completed.data();
			const double inclusiveMs =
				Ticks_ToMs(sample.EndTick >= sample.BeginTick ? sample.EndTick - sample.BeginTick : 0);
			double selfMs = inclusiveMs;

			while (thread.CompletedCount != 0)
			{
				const FProfilerScopeSample& child = scopes[completed[thread.CompletedCount - 1]];

				if (child.Depth <= sample.Depth)
				{
					break;
				}

				// 판단 1-2-1. 이전 구간에서 부모를 찾지 못한 표본이 남을 수 있다. 시작과 끝이 현재 부모의 측정 시간 안에 들어오는 자식만 뺀다.
				if (child.BeginTick >= sample.BeginTick && child.EndTick <= sample.EndTick)
				{
					selfMs -= Ticks_ToMs(child.EndTick >= child.BeginTick ? child.EndTick - child.BeginTick : 0);
				}

				--thread.CompletedCount;
			}

			completed[thread.CompletedCount++] = index;

			FProfilerScopeAggregate& aggregate = thread.ByName.data()[sample.NameId];
			aggregate.NameId = sample.NameId;
			aggregate.ThreadId = sample.ThreadId;
			++aggregate.Calls;
			aggregate.InclusiveMs += inclusiveMs;
			aggregate.SelfMs += (std::max)(0.0, selfMs);
			aggregate.MaxMs = (std::max)(aggregate.MaxMs, inclusiveMs);
		}
	}

	for (const FThreadReduction& thread : threads)
	{
		for (FProfilerScopeAggregate aggregate : thread.ByName)
		{
			if (aggregate.Calls != 0)
			{
				// 불완전한 프레임에 이 구간 이름이 보이지 않아도 호출이 누락됐을 수 있으므로, 자체 시간 집계에 그 상태를 반영한다.
				aggregate.SelfComplete = selfComplete;
				outAggregates.push_back(aggregate);
			}
		}
	}

	std::sort(
		outAggregates.begin(),
		outAggregates.end(),
		[](const FProfilerScopeAggregate& left, const FProfilerScopeAggregate& right)
		{
			return left.InclusiveMs > right.InclusiveMs;
		});
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh
// GPU 결과의 유효 상태를 확인해 지정 프레임 범위의 구간별 전체·자체 시간과 통계 표본 수를 반환한다.
void CProfiler::Get_GpuScopeAggregates(
	size_t frameWindow,
	vector<FProfilerGpuScopeAggregate>& outAggregates,
	size_t& outValidFrames,
	size_t& outPartialFrames) const
{
	lock_guard lock(m_Mutex);
	outAggregates.clear();
	outValidFrames = 0;
	outPartialFrames = 0;

	const size_t count = std::min(frameWindow, m_History.size());
	// GPU 구간 하나의 합계와 프레임별 전체·자체 시간을 임시 보관하고, 선택한 캡처 범위의 최종 집계를 만든다.
	// 사용 위치 · Profiler.cpp의 CProfiler::Get_GpuScopeAggregates
	struct FAccumulated final
	{
		FProfilerGpuScopeAggregate Aggregate;
		vector<double> FrameTimes;
		vector<double> SelfFrameTimes;
	};
	map<uint32_t, FAccumulated> accumulated;

	// 판단 1. GPU 결과의 유효 상태를 확인해 지정 프레임 범위의 구간별 전체·자체 시간과 통계 표본 수를 반환한다.
	for (size_t offset = m_History.size() - count; offset < m_History.size(); ++offset)
	{
		const FProfilerFrame& frame = m_History[offset];

		if (!frame.GpuValid || !frame.GpuScopesSupported)
		{
			continue;
		}

		if (frame.DroppedGpuScopes != 0)
		{
			++outPartialFrames;
			continue;
		}

		const size_t frameIndex = outValidFrames++;

		for (const FProfilerGpuScopeSample& sample : frame.GpuScopes)
		{
			FAccumulated& value = accumulated[sample.NameId];
			value.Aggregate.NameId = sample.NameId;
			++value.Aggregate.Calls;
			value.Aggregate.InclusiveMs += sample.DurationMs;
			value.Aggregate.SelfMs += sample.SelfMs;
			ProfilerFrameScopes::Add_DrawStats(value.Aggregate.Draw, sample.Draw);

			if (sample.PipelineValid)
			{
				++value.Aggregate.PipelineSamples;
				value.Aggregate.PSInvocations += sample.PSInvocations;
				value.Aggregate.VSInvocations += sample.VSInvocations;
				value.Aggregate.IAVertices += sample.IAVertices;
				value.Aggregate.IAPrimitives += sample.IAPrimitives;
			}

			value.FrameTimes.resize(frameIndex + 1, 0.0);
			value.FrameTimes[frameIndex] += sample.DurationMs;
			value.SelfFrameTimes.resize(frameIndex + 1, 0.0);
			value.SelfFrameTimes[frameIndex] += sample.SelfMs;
		}
	}

	for (auto& [name, value] : accumulated)
	{
		value.FrameTimes.resize(outValidFrames, 0.0);
		value.SelfFrameTimes.resize(outValidFrames, 0.0);
		std::sort(value.FrameTimes.begin(), value.FrameTimes.end());
		std::sort(value.SelfFrameTimes.begin(), value.SelfFrameTimes.end());
		value.Aggregate.MaxFrameMs = value.FrameTimes.back();
		value.Aggregate.SelfMaxFrameMs = value.SelfFrameTimes.back();

		const size_t percentile = static_cast<size_t>(std::ceil(static_cast<double>(outValidFrames) * 0.95)) - 1;
		value.Aggregate.P95FrameMs = value.FrameTimes[percentile];
		value.Aggregate.SelfP95FrameMs = value.SelfFrameTimes[percentile];
		outAggregates.push_back(value.Aggregate);
	}

	std::sort(
		outAggregates.begin(),
		outAggregates.end(),
		[](const FProfilerGpuScopeAggregate& left, const FProfilerGpuScopeAggregate& right)
		{
			return left.InclusiveMs > right.InclusiveMs;
		});
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh
// 선택한 히스토리 창의 CPU·GPU 프레임 시간을 집계해 평균과 최대, 사용할 수 있었던 프레임 수를 출력한다.
void CProfiler::Get_WindowFrameStats(
	size_t frameWindow,
	double& outCpuAvgMs,
	double& outCpuMaxMs,
	double& outGpuAvgMs,
	double& outGpuMaxMs,
	size_t& outFrames,
	size_t* outGpuValidFrames) const
{
	outCpuAvgMs = 0.0;
	outCpuMaxMs = 0.0;
	outGpuAvgMs = 0.0;
	outGpuMaxMs = 0.0;
	outFrames = 0;

	// 판단 1. 선택한 히스토리 창의 CPU·GPU 프레임 시간을 집계해 평균과 최대, 사용할 수 있었던 프레임 수를 출력한다.
	if (outGpuValidFrames)
	{
		*outGpuValidFrames = 0;
	}

	lock_guard lock(m_Mutex);

	if (m_History.empty() || 0 == frameWindow)
	{
		return;
	}

	const size_t frameCount = (std::min)(frameWindow, m_History.size());
	size_t gpuFrames = 0;

	for (size_t frameIndex = m_History.size() - frameCount; frameIndex < m_History.size(); ++frameIndex)
	{
		const FProfilerFrame& frame = m_History[frameIndex];
		outCpuAvgMs += frame.CpuFrameMs;
		outCpuMaxMs = (std::max)(outCpuMaxMs, frame.CpuFrameMs);

		if (frame.GpuValid)
		{
			outGpuAvgMs += frame.GpuFrameMs;
			outGpuMaxMs = (std::max)(outGpuMaxMs, frame.GpuFrameMs);
			++gpuFrames;
		}
	}

	outFrames = frameCount;

	if (outGpuValidFrames)
	{
		*outGpuValidFrames = gpuFrames;
	}

	outCpuAvgMs /= static_cast<double>(frameCount);

	if (0 != gpuFrames)
	{
		outGpuAvgMs /= static_cast<double>(gpuFrames);
	}
}

// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh
// 오래 걸린 작업의 보관 목록을 잠금 아래 호출자의 출력 벡터에 복사한다.
void CProfiler::Get_LongOperations(vector<FProfilerLongOperation>& outOperations) const
{
	lock_guard lock(m_Mutex);
	outOperations.assign(m_LongOperations.begin(), m_LongOperations.end());
}

// 오래 걸린 작업 기록만 잠금 아래 비워 다음 조회부터 새 작업을 구분한다.
// 호출 위치 · 자체 Engine·Client·Server·Shared·Tools의 C++ 함수 본문에서 CProfiler::Clear_LongOperations에 대한 명시적 호출식을 확인하지 못했다.
void CProfiler::Clear_LongOperations()
{
	lock_guard lock(m_Mutex);

	m_LongOperations.clear();
}

// 대표 호출 위치 · Profiler.cpp의 CProfiler::Begin_Frame
// QueryPerformanceCounter의 현재 tick을 반환한다. 이 차이를 시간으로 표시할 때는 Ticks_ToMs가 같은 주파수를 사용한다.
uint64_t CProfiler::Query_Tick() const noexcept
{
	LARGE_INTEGER value{};

	QueryPerformanceCounter(&value);

	return static_cast<uint64_t>(value.QuadPart);
}

// 대표 호출 위치 · Profiler.cpp의 CProfiler::Begin_Scope
// 문자열 구간 이름에 재사용할 ID를 부여한다. 스레드별 이름 캐시를 프로파일러 instance ID와 맞춰 다른 객체의 ID를 공유하지 않는다.
uint32_t CProfiler::Intern_Name(string_view name)
{
	// Intern_Name의 문자열 테이블에서 string_view로 이름을 찾아 이미 등록된 구간의 ID를 다시 사용하게 한다.
	// 사용 위치 · Profiler.cpp의 CProfiler::Intern_Name
	struct FNameHash final
	{
		using is_transparent = void;
		// string_view로 구간 이름의 해시를 계산해 Intern_Name이 이름 문자열을 복사하지 않고 캐시를 탐색하도록 한다.
		// 호출 위치 · Profiler.cpp의 CProfiler::Intern_Name이 이름 맵에서 문자열을 찾아 등록할 때 unordered_map이 FNameHash를 호출한다.
		size_t operator()(string_view value) const noexcept
		{
			return std::hash<string_view>{}(value);
		}
	};
	// 스레드별 구간 이름과 ID를 프로파일러 instance ID와 함께 저장한다. 프로파일러가 교체되면 이전 객체의 ID를 그대로 쓰지 않는다.
	// 사용 위치 · Profiler.cpp의 CProfiler::Intern_Name
	struct FThreadNameCache final
	{
		uint64_t InstanceId = 0;
		unordered_map<string, uint32_t, FNameHash, std::equal_to<>> Names;
	};
	// 함수 지역 TLS는 실제 scope를 등록한 thread에서만 할당된다.
	static thread_local FThreadNameCache threadCache;

	if (threadCache.InstanceId != m_InstanceId)
	{
		threadCache.Names.clear();
		threadCache.InstanceId = m_InstanceId;
	}

	const auto cached = threadCache.Names.find(name);

	if (cached != threadCache.Names.end())
	{
		return cached->second;
	}

	uint32_t id;
	{
		const string key(name);
		lock_guard lock(m_Mutex);
		const auto found = m_ScopeNameLookup.find(key);

		if (found != m_ScopeNameLookup.end())
		{
			id = found->second;
		}
		else
		{
			id = static_cast<uint32_t>(m_ScopeNames.size());
			m_ScopeNames.push_back(key);
			m_ScopeNameLookup.emplace(m_ScopeNames.back(), id);
		}
	}

	// 판단 1. 동적 이름의 thread별 cache 크기를 제한한다. 전역 ID는 cache 제거·Reset_History 뒤에도 유지된다.
	if (threadCache.Names.size() >= 512u)
	{
		threadCache.Names.clear();
	}

	threadCache.Names.emplace(string(name), id);

	return id;
}

// 호출 위치 · Profiler.cpp의 CProfiler::Initialize
// GPU 프레임 슬롯마다 disjoint·시간 및 필요한 측정 질의를 만들어 이전 프레임을 읽는 동안 다음 프레임을 수집할 수 있게 한다.
bool CProfiler::Create_GpuQueries()
{
	D3D11_QUERY_DESC desc{};

	for (FGpuQuerySlot& slot : m_GpuSlots)
	{
		desc.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;

		if (FAILED(m_pDevice->CreateQuery(&desc, &slot.Disjoint)))
		{
			return false;
		}

		desc.Query = D3D11_QUERY_TIMESTAMP;

		if (FAILED(m_pDevice->CreateQuery(&desc, &slot.TimestampBegin)) ||
			FAILED(m_pDevice->CreateQuery(&desc, &slot.TimestampEnd)))
		{
			return false;
		}

		desc.Query = D3D11_QUERY_PIPELINE_STATISTICS;

		if (FAILED(m_pDevice->CreateQuery(&desc, &slot.Pipeline)))
		{
			return false;
		}
	}

	// 판단 1. pass query 할당이 실패해도 전체 프레임 GPU 계측은 유지한다.
	desc.Query = D3D11_QUERY_TIMESTAMP;
	m_GpuScopeQueriesAvailable = true;

	for (FGpuQuerySlot& slot : m_GpuSlots)
	{
		for (FGpuScopeQuery& scope : slot.Scopes)
		{
			if (FAILED(m_pDevice->CreateQuery(&desc, &scope.Begin)) ||
				FAILED(m_pDevice->CreateQuery(&desc, &scope.End)))
			{
				m_GpuScopeQueriesAvailable = false;
				break;
			}
		}

		// 판단 2. 세부 범위 질의를 모두 만들지 못해도 프레임 측정과 세부 구간의 사용 가능 여부는 따로 관리한다. 미완성 질의를 GPU 기록에 사용하지 않는다.
		if (!m_GpuScopeQueriesAvailable)
		{
			break;
		}
	}

	if (!m_GpuScopeQueriesAvailable)
	{
		for (FGpuQuerySlot& slot : m_GpuSlots)
		{
			for (FGpuScopeQuery& scope : slot.Scopes)
			{
				scope.Begin.Reset();
				scope.End.Reset();
			}
		}
	}

	// pipeline 통계는 선택한 leaf pass에서만 수집한다.
	desc.Query = D3D11_QUERY_PIPELINE_STATISTICS;
	m_GpuPipelineQueriesAvailable = m_GpuScopeQueriesAvailable;

	for (FGpuQuerySlot& slot : m_GpuSlots)
	{
		if (!m_GpuPipelineQueriesAvailable)
		{
			break;
		}

		for (auto& query : slot.PassPipelines)
		{
			if (FAILED(m_pDevice->CreateQuery(&desc, &query)))
			{
				m_GpuPipelineQueriesAvailable = false;
				break;
			}
		}
	}

	if (!m_GpuPipelineQueriesAvailable)
	{
		for (FGpuQuerySlot& slot : m_GpuSlots)
		{
			for (auto& query : slot.PassPipelines)
			{
				query.Reset();
			}
		}
	}

	return true;
}

// 호출 위치 · Profiler.cpp의 CProfiler::Begin_Frame
// 현재 프레임에 쓸 수 있는 슬롯을 골라 GPU 시간 기준 질의를 시작한다. 처리 중인 슬롯을 덮어쓰지 않는다.
void CProfiler::Begin_GpuFrame(uint64_t frameNumber)
{
	m_ActiveGpuSlot = UINT32_MAX;

	// 판단 1. 현재 프레임에 쓸 수 있는 슬롯을 골라 GPU 시간 기준 질의를 시작한다.
	if (!m_GpuQueriesAvailable)
	{
		return;
	}

	const uint32_t index = static_cast<uint32_t>(frameNumber % GPU_QUERY_RING_SIZE);
	FGpuQuerySlot& slot = m_GpuSlots[index];

	if (slot.Pending)
	{
		m_CurrentFrame.GpuStatus = EProfilerGpuFrameStatus::Dropped;
		lock_guard lock(m_Mutex);
		++m_DroppedGpuFrames;
		return;
	}

	slot.FrameNumber = frameNumber;
	slot.SubmittedPollFrame = m_PollFrameNumber;
	slot.Pending = true;
	slot.FrameEnded = false;
	slot.ScopeCount = 0;
	slot.PipelineScopeCount = 0;
	slot.OpenScopeCount = 0;
	m_ActiveGpuSlot = index;
	m_CurrentFrame.GpuStatus = EProfilerGpuFrameStatus::Pending;
	m_pContext->Begin(slot.Disjoint.Get());
	m_pContext->Begin(slot.Pipeline.Get());
	m_pContext->End(slot.TimestampBegin.Get());
}

// 호출 위치 · Profiler.cpp의 CProfiler::End_Frame
// 현재 활성 슬롯에 종료 질의를 발행해 GPU에서 끝난 프레임을 지연 조회할 수 있게 한다.
void CProfiler::End_GpuFrame(uint64_t frameNumber)
{
	// 판단 1. 현재 활성 슬롯에 종료 질의를 발행해 GPU에서 끝난 프레임을 지연 조회할 수 있게 한다.
	if (m_ActiveGpuSlot == UINT32_MAX)
	{
		return;
	}

	FGpuQuerySlot& slot = m_GpuSlots[m_ActiveGpuSlot];

	if (!slot.Pending || slot.FrameNumber != frameNumber)
	{
		return;
	}

	if (slot.OpenScopeCount != 0)
	{
		const uint32_t dropped = slot.OpenScopeCount;

		// 열린 GPU 쿼리에는 종료 명령을 보내되, 끝까지 측정하지 못한 구간은 결과에서 제외한다.
		while (slot.OpenScopeCount != 0)
		{
			const auto& scope = slot.Scopes[slot.OpenScopes[--slot.OpenScopeCount]];

			m_pContext->End(scope.End.Get());

			if (scope.PipelineIndex != UINT32_MAX)
			{
				m_pContext->End(slot.PassPipelines[scope.PipelineIndex].Get());
			}
		}

		m_CurrentFrame.DroppedGpuScopes += dropped;
		lock_guard lock(m_Mutex);

		m_DroppedGpuScopes += dropped;
	}

	m_pContext->End(slot.TimestampEnd.Get());
	m_pContext->End(slot.Pipeline.Get());
	m_pContext->End(slot.Disjoint.Get());
	slot.FrameEnded = true;
	m_ActiveGpuSlot = UINT32_MAX;
}

// 호출 위치 · Profiler.cpp의 CProfiler::End_Frame
// 지연을 둔 슬롯의 질의가 준비됐는지 확인하고 완료된 GPU 시간만 원래 프레임 기록에 연결한다.
void CProfiler::Resolve_GpuFrames(uint64_t currentPollFrame)
{
	if (!m_GpuQueriesAvailable || currentPollFrame <= GPU_READ_LATENCY)
	{
		return;
	}

	constexpr uint32_t flags = D3D11_ASYNC_GETDATA_DONOTFLUSH;

	for (FGpuQuerySlot& slot : m_GpuSlots)
	{
		if (!slot.Pending || !slot.FrameEnded || currentPollFrame < slot.SubmittedPollFrame + GPU_READ_LATENCY)
		{
			continue;
		}

		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
		uint64_t begin = 0;
		uint64_t end = 0;
		D3D11_QUERY_DATA_PIPELINE_STATISTICS pipeline{};
		EProfilerGpuFrameStatus status = EProfilerGpuFrameStatus::Valid;
		bool ready = true;
		const auto read = [&](ID3D11Query* query, void* data, UINT size)
		{
			const HRESULT result = m_pContext->GetData(query, data, size, flags);

			if (FAILED(result))
			{
				status = EProfilerGpuFrameStatus::Error;
			}
			else if (result != S_OK)
			{
				ready = false;
			}
		};

		read(slot.Disjoint.Get(), &disjoint, sizeof(disjoint));
		read(slot.TimestampBegin.Get(), &begin, sizeof(begin));
		read(slot.TimestampEnd.Get(), &end, sizeof(end));
		read(slot.Pipeline.Get(), &pipeline, sizeof(pipeline));

		if (status != EProfilerGpuFrameStatus::Error && !ready)
		{
			continue;
		}

		if (status != EProfilerGpuFrameStatus::Error && (disjoint.Disjoint || disjoint.Frequency == 0 || end < begin))
		{
			status = EProfilerGpuFrameStatus::Disjoint;
		}

		array<FProfilerGpuScopeSample, MAX_GPU_SCOPES_PER_FRAME> samples{};
		uint32_t sampleCount = 0;

		if (status == EProfilerGpuFrameStatus::Valid)
		{
			for (uint32_t index = 0; index < slot.ScopeCount; ++index)
			{
				const FGpuScopeQuery& scope = slot.Scopes[index];

				if (!scope.Ended)
				{
					continue;
				}

				uint64_t scopeBegin = 0;
				uint64_t scopeEnd = 0;

				read(scope.Begin.Get(), &scopeBegin, sizeof(scopeBegin));
				read(scope.End.Get(), &scopeEnd, sizeof(scopeEnd));

				// 판단 1. GPU 결과가 아직 준비되지 않았으면 CPU 프레임에서 강제로 기다려 측정 대상을 바꾸지 않는다. 준비 상태와 오류 상태를 구별해 다음 조회에 넘긴다.
				if (!ready || status == EProfilerGpuFrameStatus::Error)
				{
					break;
				}

				if (scopeBegin < begin || scopeEnd < scopeBegin || scopeEnd > end)
				{
					status = EProfilerGpuFrameStatus::Error;
					break;
				}

				FProfilerGpuScopeSample& sample = samples[sampleCount++];
				sample.NameId = scope.NameId;
				sample.Depth = scope.Depth;

				const double scale = 1000.0 / static_cast<double>(disjoint.Frequency);
				sample.BeginMs = static_cast<double>(scopeBegin - begin) * scale;
				sample.EndMs = static_cast<double>(scopeEnd - begin) * scale;
				sample.DurationMs = static_cast<double>(scopeEnd - scopeBegin) * scale;
				sample.SelfMs = sample.DurationMs;
				sample.Draw = scope.Draw;

				if (scope.PipelineIndex != UINT32_MAX)
				{
					D3D11_QUERY_DATA_PIPELINE_STATISTICS passPipeline{};
					const HRESULT result = m_pContext->GetData(
						slot.PassPipelines[scope.PipelineIndex].Get(),
						&passPipeline,
						sizeof(passPipeline),
						flags);

					if (result == S_FALSE)
					{
						ready = false;
						break;
					}

					sample.PipelineValid = result == S_OK;

					if (sample.PipelineValid)
					{
						sample.PSInvocations = passPipeline.PSInvocations;
						sample.VSInvocations = passPipeline.VSInvocations;
						sample.IAVertices = passPipeline.IAVertices;
						sample.IAPrimitives = passPipeline.IAPrimitives;
					}
				}
			}

			if (status != EProfilerGpuFrameStatus::Error && !ready)
			{
				continue;
			}

			// 판단 2. Begin 순서의 immediate-context 구간은 순차 또는 중첩되므로 직계 자식 시간만 한 번 뺀다.
			for (uint32_t parent = 0; parent < sampleCount; ++parent)
			{
				auto& sample = samples[parent];

				for (uint32_t child = parent + 1; child < sampleCount; ++child)
				{
					if (samples[child].Depth <= sample.Depth)
					{
						break;
					}

					if (samples[child].Depth == sample.Depth + 1)
					{
						sample.SelfMs -= samples[child].DurationMs;
					}
				}

				sample.SelfMs = (std::max)(0.0, sample.SelfMs);
			}
		}

		lock_guard lock(m_Mutex);
		const auto frame = std::find_if(
			m_History.rbegin(),
			m_History.rend(),
			[&slot](const FProfilerFrame& value)
			{
				return value.FrameNumber == slot.FrameNumber;
			});

		if (frame != m_History.rend())
		{
			frame->GpuStatus = status;
			frame->GpuLatencyFrames = static_cast<uint32_t>(currentPollFrame - slot.SubmittedPollFrame);
			frame->GpuValid = status == EProfilerGpuFrameStatus::Valid;

			if (frame->GpuValid)
			{
				frame->Pipeline = pipeline;
				frame->GpuFrameMs = static_cast<double>(end - begin) * 1000.0 / static_cast<double>(disjoint.Frequency);
				frame->GpuScopes.assign(samples.begin(), samples.begin() + sampleCount);
			}
		}

		slot.Pending = false;
		slot.FrameEnded = false;
	}
}

// 호출 위치 · Profiler.cpp의 CProfiler::End_Frame
// 잠금 아래에서 이번 프레임의 수집 결과를 히스토리에 넘기고 보관 한도에 맞게 오래된 데이터를 처리한다.
void CProfiler::Commit_CurrentFrame()
{
	lock_guard lock(m_Mutex);

	// 판단 1. End_Frame 뒤 잠금 획득 전 완료된 worker scope를 보존한다. 그 외에는 밀려난 CPU buffer를 재사용한다.
	if (m_History.size() >= MAX_HISTORY_FRAMES && m_PendingScopes.empty())
	{
		m_PendingScopes.swap(m_History.front().CpuScopes);
		m_PendingScopes.clear();
	}

	m_History.push_back(std::move(m_CurrentFrame));

	while (m_History.size() > MAX_HISTORY_FRAMES)
	{
		m_History.pop_front();
		++m_EvictedHistoryFrames;
	}
}

// 대표 호출 위치 · Profiler.cpp의 CProfiler::Snapshot
// 호출자가 히스토리 잠금을 보유한 상태에서 요청 구간과 실제 남은 프레임 수를 계산해 중복 잠금을 피한다.
FProfilerCaptureWindow CProfiler::Get_CaptureWindowLocked(size_t frameWindow) const
{
	FProfilerCaptureWindow window{};
	window.RequestedFrames = static_cast<uint64_t>(frameWindow);
	window.RetainedFrames = static_cast<uint64_t>(m_History.size());

	const size_t count = (std::min)(frameWindow, m_History.size());
	const size_t excluded = m_History.size() - count;
	window.SavedFrames = static_cast<uint64_t>(count);
	window.ExcludedRetainedFrames = static_cast<uint64_t>(excluded);
	window.EvictedFramesSinceReset = m_EvictedHistoryFrames;

	// 판단 1. 호출자가 히스토리 잠금을 보유한 상태에서 요청 구간과 실제 남은 프레임 수를 계산해 중복 잠금을 피한다.
	if (!m_History.empty())
	{
		window.FirstRetainedFrameNumber = m_History.front().FrameNumber;
		window.LastRetainedFrameNumber = m_History.back().FrameNumber;
	}

	if (count != 0)
	{
		window.FirstSavedFrameNumber = m_History[excluded].FrameNumber;
		window.LastSavedFrameNumber = m_History.back().FrameNumber;
	}

	for (size_t index = 0; index < excluded; ++index)
	{
		const double interval = m_History[index].FrameIntervalMs;

		if (std::isfinite(interval))
		{
			window.ExcludedMaxFrameIntervalMs = (std::max)(window.ExcludedMaxFrameIntervalMs, interval);
		}
	}

	return window;
}

// 대표 호출 위치 · Profiler.cpp의 CProfiler::Begin_GpuScope
// 현재 드로우 관련 카운터를 값으로 읽어 특정 작업 전후의 차이를 계산할 기준으로 사용한다.
FProfilerDrawStats CProfiler::Read_DrawCounters() const noexcept
{
	const auto read = [this](EProfilerCounter counter)
	{
		return m_AtomicCounters[static_cast<size_t>(counter)].load(std::memory_order_relaxed);
	};

	return {
		read(EProfilerCounter::DrawCalls),
		read(EProfilerCounter::InstancedDrawCalls),
		read(EProfilerCounter::Instances),
		read(EProfilerCounter::Indices),
		read(EProfilerCounter::MeshDrawCalls),
		read(EProfilerCounter::MeshInstances),
		read(EProfilerCounter::MeshIndices)};
}

// 호출 위치 · Profiler.cpp의 CProfiler::Begin_Frame
// 프로세스·시스템 메모리를 샘플링하고 각각의 유효 여부와 표본 프레임 번호를 함께 기록한다.
void CProfiler::Sample_Memory(uint64_t tick)
{
	// 판단 1. Begin_Frame은 캡처가 켜진 동안만 메모리를 조사한다. 일시 정지나 이력 초기화 후에도 실제 시간
	// 기준의 조사 간격을 유지한다. GPU 쿼리, 명령 플러시, GPU 결과 읽기는 수행하지 않는다.
	if (m_LastMemoryPollTick != 0 && tick >= m_LastMemoryPollTick &&
		tick - m_LastMemoryPollTick < static_cast<uint64_t>(m_Frequency.QuadPart))
	{
		return;
	}

	m_LastMemoryPollTick = tick;

	// CProfilerScope memoryCost(this, "Profiler.Memory.Sample");
	FProfilerMemoryStats sampled{};
	sampled.Sampled = true;
	sampled.SampleFrameNumber = m_FrameNumber;
	sampled.SampleTick = tick;
	sampled.ProcessId = GetCurrentProcessId();
	sampled.AdapterIdentityValid = m_MemoryAdapterIdentityValid;
	sampled.AdapterLuidLow = m_MemoryAdapterLuid.LowPart;
	sampled.AdapterLuidHigh = m_MemoryAdapterLuid.HighPart;
	PROCESS_MEMORY_COUNTERS_EX process{};
	process.cb = sizeof(process);

	if (K32GetProcessMemoryInfo(
			GetCurrentProcess(),
			reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&process),
			sizeof(process)))
	{
		sampled.ProcessValid = true;
		sampled.PrivateCommitBytes = process.PrivateUsage;
		sampled.WorkingSetBytes = process.WorkingSetSize;
		sampled.PeakWorkingSetBytes = process.PeakWorkingSetSize;
		sampled.PeakPrivateCommitBytes = process.PeakPagefileUsage;
	}

	PERFORMANCE_INFORMATION system{};
	system.cb = sizeof(system);

	if (K32GetPerformanceInfo(&system, sizeof(system)) && system.PageSize != 0)
	{
		sampled.SystemValid = true;
		sampled.SystemCommitBytes = static_cast<uint64_t>(system.CommitTotal) * system.PageSize;
		sampled.SystemCommitLimitBytes = static_cast<uint64_t>(system.CommitLimit) * system.PageSize;
		sampled.SystemAvailableBytes = static_cast<uint64_t>(system.PhysicalAvailable) * system.PageSize;
	}

	if (m_pMemoryAdapter)
	{
		const auto read = [&](DXGI_MEMORY_SEGMENT_GROUP group, FProfilerMemorySegment& segment)
		{
			DXGI_QUERY_VIDEO_MEMORY_INFO info{};

			if (SUCCEEDED(m_pMemoryAdapter->QueryVideoMemoryInfo(0, group, &info)))
			{
				segment.Valid = true;
				segment.CurrentUsageBytes = info.CurrentUsage;
				segment.BudgetBytes = info.Budget;
			}
		};

		read(DXGI_MEMORY_SEGMENT_GROUP_LOCAL, sampled.Local);
		read(DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, sampled.NonLocal);
	}

	// 판단 2. 조회 실패는 이전 성공값 대신 unavailable을 기록해 오래된 값을 새 측정처럼 표시하지 않는다.
	m_MemorySample = sampled;
}
NS_END
