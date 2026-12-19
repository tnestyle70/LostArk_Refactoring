#include "ProfilerCaptureIO_Internal.h"
#include "Client_StdDefines.h"
#include "MapGeometryDiagnostics.h"
// 선택적으로 첨부된 컷신 경로·거리별 geometry 관측값을 기존 원자적 writer로 기록한다.
#include "ProfilerCutsceneCapture.h"
#include "DataJson.h"
#include <cwctype>
#include <locale>

Client::CProfilerCaptureIO::FMovementRing Client::CProfilerCaptureIO::s_MovementRing{};

NS_BEGIN(Client::ProfilerCaptureJson)
// 대표 호출 위치 · ProfilerCaptureJson::WriteMovement
// 열거값을 Client::EProfilerMovementKind::Frame → "frame", Client::EProfilerMovementKind::Snapshot → "snapshot" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char* MovementKindName(Client::EProfilerMovementKind kind)
{
	// 판단 1. kind의 각 값에 대응하는 문자열을 여기서 선택한다. Client::EProfilerMovementKind::Frame에는 "frame"이 대응한다.
	switch (kind)
	{
	case Client::EProfilerMovementKind::Frame:
		return "frame";
	case Client::EProfilerMovementKind::Snapshot:
		return "snapshot";
	case Client::EProfilerMovementKind::Command:
		return "command";
	}

	return nullptr;
}

constexpr array CounterNames = {
	"drawCalls",
	"instancedDrawCalls",
	"instances",
	"indices",
	"renderSubmissionsPriority",
	"renderSubmissionsShadow",
	"renderSubmissionsNonBlend",
	"renderSubmissionsBlend",
	"mapPlacements",
	"mapVisibleInstances",
	"mapBatchCount",
	"mapFallbackObjects",
	"textureRequests",
	"texturePathHits",
	"textureContentHits",
	"textureUniqueSrvs",
	"textureEstimatedGpuBytes",
	"navigationQueries",
	"navigationExpandedNodes",
	"navigationQueryMicroseconds",
	"navigationPathCells",
	"sceneColorCopies",
	"sceneColorCopyBytes",
	"imGuiDrawLists",
	"imGuiVertices",
	"imGuiIndices",
	"imGuiDrawCommands",
	"imGuiDrawCalls",
	"imGuiCallbacks",
	"imGuiRenderWindows",
	"imGuiActiveWindows",
	"imGuiPlatformViewports",
	"imGuiVertexUploadBytes",
	"imGuiIndexUploadBytes",
	"imGuiConstantUploadBytes",
	"imGuiTextureUploadBytes",
	"imGuiBufferGrowths",
	"imGuiTextureCreates",
	"imGuiTextureUpdates",
	"imGuiDeviceObjectBuilds",
	"imGuiBufferMapFailures",
	"pickingReadbacks",
	"pickingReadbackBytes",
	"indirectDrawCalls",
	"indirectIndexUpperBound",
	"shadowCacheHits",
	"shadowCacheMisses",
	"shadowStaticCasters",
	"shadowDynamicCasters",
	"mapCullingCandidates",
	"mapCullingVisible",
	"mapLod0Draws",
	"mapLod1Draws",
	"mapLod2Draws",
	"mapLodSourceIndices",
	"mapLodSubmittedIndices",
	"lightRecords",
	"lightDrawCalls",
	"lightUploadBytes",
	"mapLodAvailableDraws",
	"lightCullingCandidates",
	"lightCullingRejected",
	"effectBoundsCandidates",
	"effectBoundsCulled",
	"effectMarkerSamples",
	"effectMarkerHistoryRequests",
	"effectAmbientSuspended",
	"effectAmbientAdvanced",
	"imguiPresentAttempts",
	"imguiPresentBusy",
	"imguiPresentFailures",
	"imguiPresentOccluded",
	"mapBatchVisibilityCacheHits",
	"mapBatchVisibilityRebuilds",
	"mapBatchEmptyRenders",
	"mapBatchVisibleRenders",
	"mapBatchBoundsRejected",
	"mapBatchUploadBytes",
	"npcAuthoredHiddenUpdates",
	"ambientUnboundedUpdates",
	"npcCullingCandidates",
	"npcCulled",
	"npcDeferredPoseEvaluations",
	"meshDrawCalls",
	"meshInstances",
	"meshIndices",
	"uniqueMeshes",
	"droppedMeshSamples",
	"effectAmbientClampedUpdates",
	"effectAmbientDiscardedMicroseconds",
	"effectAmbientFixedSteps",
	"effectAmbientMaxFixedSteps",
	"mapChunkCount",
	"mapChunkNearDraws",
	"mapChunkFarDraws",
	"mapChunkSourceDraws",
	"mapChunkSubmittedIndices",
	"mapChunkOriginalIndices",
	"mapChunkGpuBytes",
	"mapChunkInvalidations",
	"mapChunkEnabledCount",
	"mapChunkHlodEnabledCount",
	"mapIdenticalInstanceSourceDraws",
	"mapIdenticalInstanceDraws",
	"mapLightingBankSourceDraws",
	"mapLightingBankDraws",
	"mapOcclusionCandidates",
	"mapOcclusionTested",
	"mapOcclusionRejectedBatches",
	"mapOcclusionSourceDraws",
	"mapOcclusionRejectedIndices",
	"mapOcclusionOccluders",
	"mapOcclusionRasterizedTriangles",
	"mapDistanceTestedInstances",
	"mapDistanceRejectedInstances",
	"mapDistanceRejectedIndices",
	"mapOcclusionCacheHits",
	"mapVisibilityPreparedBatches",
	"mapVisibilityCpuJobs",
	"mapVisibilityCallerJobs",
	"mapVisibilityWorkerJobs",
	"mapVisibilityAssistants",
	"animationSampleRequests",
	"animationSampleReuseHits",
	"effectParticleRootInverseRequests",
	"effectParticleRootInverseReuseHits",
	"effectParticleCallerJobs",
	"effectParticleWorkerJobs",
	"effectParticleAssistants",
	"mapLowGeometryLeaseActive",
	"mapLowGeometryUnsupportedBatches",
	"mapLowGeometrySupportedBatches",
	"mapLowGeometryPreparedBatches",
	"mapLowGeometryPreparationRejectedBatches",
	"mapLowGeometryPreparationFailedBatches",
	"mapLowGeometryPreparationReportFailures",
	"mapLowGeometryVisitedBatches",
	"mapLowGeometryBindingDisabledBatches",
	"mapLowGeometryNoCameraBatches",
	"mapLowGeometryMeshLodDisabledBatches",
	"mapLowGeometryEnvironmentReplacedBatches",
	"mapLowGeometrySourceMaterialsDisabledBatches",
	"mapLowGeometryDebugViewBatches",
	"mapLowGeometryMapPbrBatches",
	"mapLowGeometryBindingCollectionBatches",
	"mapLowGeometryFrustumOverrideBatches",
	"mapLowGeometryInvalidCameraBatches",
	"mapLowGeometryTestedInstances",
	"mapLowGeometryVisibilityRejectedInstances",
	"mapLowGeometryDistanceRejectedInstances",
	"mapLowGeometryDepthRejectedInstances",
	"mapLowGeometryPixelRejectedInstances",
	"mapLowGeometryFrustumRejectedInstances",
	"mapLowGeometryCandidateInstances",
	"mapLowGeometryPreflightFailedBatches",
	"mapLowGeometrySelectedInstances",
	"mapLowGeometryDrawCalls",
	"mapLowGeometrySubmittedIndices",
	"mapLowGeometryLateFailures",
	"mapLowGeometryFallbackDrawCalls",
	"mapLowGeometryFallbackIndices",
};
static_assert(
	CounterNames.size() == static_cast<size_t>(Engine::EProfilerCounter::Count),
	"Every profiler counter must have exactly one JSON key.");

// CounterNames에 보관한 포인터 값을 반환한다. 이 조회는 가리키는 자원의 소유권을 옮기지 않는다.
span<const char* const> Counter_Names() noexcept
{
	return CounterNames;
}

// 호출 위치 · ProfilerCaptureJson::SaveJsonImpl
// 열거값을 Engine::EProfilerGpuFrameStatus::Unsupported → "unsupported", Engine::EProfilerGpuFrameStatus::Pending → "pending" 등으로 대응시켜 호출자가 사용할 문자열 표기를 반환한다.
const char* GpuStatusName(const Engine::EProfilerGpuFrameStatus Status)
{
	// 판단 1. Status의 각 값에 대응하는 문자열을 여기서 선택한다. Engine::EProfilerGpuFrameStatus::Valid에는 "valid"이 대응한다.
	switch (Status)
	{
	case Engine::EProfilerGpuFrameStatus::Unsupported:
		return "unsupported";
	case Engine::EProfilerGpuFrameStatus::Pending:
		return "pending";
	case Engine::EProfilerGpuFrameStatus::Valid:
		return "valid";
	case Engine::EProfilerGpuFrameStatus::Disjoint:
		return "disjoint";
	case Engine::EProfilerGpuFrameStatus::Dropped:
		return "dropped";
	case Engine::EProfilerGpuFrameStatus::Error:
		return "error";
	}

	return nullptr;
}

// 대표 호출 위치 · ProfilerCaptureIO_Cutscene.inl의 WriteCutsceneMap (Value에 map.areaId 전달)
// JSON 문자열을 깨뜨릴 수 있는 따옴표·역슬래시 등의 문자를 이스케이프한 표기로 바꾼다.
string EscapeJson(const string& Value)
{
	ostringstream Stream;

	for (const unsigned char Character : Value)
	{
		switch (Character)
		{
		case '"':
			Stream << "\\\"";
			break;
		case '\\':
			Stream << "\\\\";
			break;
		case '\b':
			Stream << "\\b";
			break;
		case '\f':
			Stream << "\\f";
			break;
		case '\n':
			Stream << "\\n";
			break;
		case '\r':
			Stream << "\\r";
			break;
		case '\t':
			Stream << "\\t";
			break;
		default:
			// 판단 1. 제어 문자는 JSON 문자열에 바이트 그대로 쓸 수 없다. 화면에 표시되지 않는 값도 다시 읽을 수 있는 이스케이프로 기록한다.
			if (Character < 0x20)
			{
				Stream << "\\u" << hex << setw(4) << setfill('0') << static_cast<uint32_t>(Character) << dec
					   << setfill(' ');
			}
			else
			{
				Stream << Character;
			}
			break;
		}
	}

	return Stream.str();
}

void SetError(string* pOutError, const string& Error)
{
	// 판단 1. 캡처 읽기·쓰기 오류를 받을 출력 포인터가 있는 경우에만 오류 값을 저장한다.
	if (nullptr != pOutError)
	{
		*pOutError = Error;
	}
}

// ProfilerCaptureJson::SaveJsonImpl에서 지역 선언에 쓰는 형식이다.
struct FTemporaryCapture final
{
	filesystem::path Path;
	// 프로파일 캡처 임시 파일의 범위가 끝나면 해당 경로를 지운다. 정리 실패는 예외로 전파하지 않는다.
	~FTemporaryCapture()
	{
		error_code Ignored;
		filesystem::remove(Path, Ignored);
	}
};

// 대표 호출 위치 · ProfilerCaptureIO_Cutscene.inl의 WriteCutsceneMap
// 입력 pOutError를 SetError에 전달한다.
bool Cancelled(const atomic_bool* pCancel, string* pOutError)
{
	if (nullptr == pCancel || !pCancel->load(std::memory_order_relaxed))
	{
		return false;
	}

	SetError(pOutError, "Profiler capture save cancelled during shutdown.");

	return true;
}

// 호출 위치 · ProfilerCaptureJson::WriteSummary
void WriteDistribution(std::ostream& stream, vector<double> values)
{
	std::sort(values.begin(), values.end());

	// 판단 1. values에 원소가 있어야 back()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (values.empty())
	{
		stream
			<< "{\"samples\": 0, \"meanMs\": null, \"p50Ms\": null, \"p95Ms\": null, \"p99Ms\": null, \"maxMs\": null}";
		return;
	}

	double total = 0.0;

	for (double value : values)
	{
		total += value;
	}

	// 정렬된 이 분포 표본을 공유해 여러 백분위를 계산한다.
	const auto percentile = [&](double fraction)
	{
		const size_t rank = static_cast<size_t>(std::ceil(fraction * values.size()));

		return values[(std::max)(size_t{1}, rank) - 1];
	};

	stream << "{\"samples\": " << values.size() << ", \"meanMs\": " << total / values.size()
		   << ", \"p50Ms\": " << percentile(.50) << ", \"p95Ms\": " << percentile(.95)
		   << ", \"p99Ms\": " << percentile(.99) << ", \"maxMs\": " << values.back() << "}";
}

// 호출 위치 · ProfilerCaptureJson::SaveJsonImpl
// 출력 문서에 captureWindow, requestedFrames, retainedFrames 등을 정본 키 이름으로 기록한다.
void WriteCaptureWindow(std::ostream& stream, const Engine::FProfilerCaptureSnapshot& snapshot)
{
	const auto& window = snapshot.CaptureWindow;
	stream
		<< "  \"captureWindow\": {\n    \"requestedFrames\": " << window.RequestedFrames
		<< ",\n    \"retainedFrames\": " << window.RetainedFrames
		<< ",\n    \"savedFrames\": " << snapshot.Frames.size()
		<< ",\n    \"recordedFramesSinceReset\": " << window.RetainedFrames + window.EvictedFramesSinceReset
		<< ",\n    \"excludedRetainedFrames\": " << window.ExcludedRetainedFrames
		<< ",\n    \"evictedFramesSinceReset\": " << window.EvictedFramesSinceReset
		<< ",\n    \"firstRetainedFrameNumber\": " << window.FirstRetainedFrameNumber
		<< ",\n    \"lastRetainedFrameNumber\": " << window.LastRetainedFrameNumber
		<< ",\n    \"firstSavedFrameNumber\": " << window.FirstSavedFrameNumber
		<< ",\n    \"lastSavedFrameNumber\": " << window.LastSavedFrameNumber
		<< ",\n    \"excludedMaxFrameIntervalMs\": " << window.ExcludedMaxFrameIntervalMs
		<< ",\n    \"note\": \"Newest completed frames only. Excluded retained frames can still be saved with a larger window; evicted frames cannot. Frame N interval runs from Begin(N-1) to Begin(N), while frame N CPU scopes measure work after Begin(N).\"\n  },\n";
}

// 호출 위치 · ProfilerCaptureJson::SaveJsonImpl
// 출력 문서에 summary, percentileMethod, nearest-rank 등을 정본 키 이름으로 기록한다.
void WriteSummary(std::ostream& stream, const Engine::FProfilerCaptureSnapshot& snapshot)
{
	vector<double> intervals, cpu, gpu;
	size_t cpuPartial = 0, gpuPartial = 0, gpuPending = 0, over60 = 0, over30 = 0, over100 = 0;
	uint64_t omittedCpuScopes = 0;

	// 판단 1. intervals에 넣을 값은 snapshot.Frames의 각 항목에서 가져온다.
	for (const auto& frame : snapshot.Frames)
	{
		if (std::isfinite(frame.FrameIntervalMs) && frame.FrameIntervalMs > 0.0)
		{
			intervals.push_back(frame.FrameIntervalMs);
			over60 += frame.FrameIntervalMs > 1000.0 / 60.0;
			over30 += frame.FrameIntervalMs > 1000.0 / 30.0;
			over100 += frame.FrameIntervalMs > 100.0;
		}

		if (std::isfinite(frame.CpuFrameMs) && frame.CpuFrameMs >= 0.0)
		{
			cpu.push_back(frame.CpuFrameMs);
		}

		omittedCpuScopes += frame.DroppedCpuScopes;
		cpuPartial += frame.DroppedCpuScopes != 0;
		gpuPending += frame.GpuStatus == Engine::EProfilerGpuFrameStatus::Pending;
		gpuPartial += frame.DroppedGpuScopes != 0;

		if (frame.GpuValid && frame.GpuStatus == Engine::EProfilerGpuFrameStatus::Valid &&
			std::isfinite(frame.GpuFrameMs) && frame.GpuFrameMs >= 0.0)
		{
			gpu.push_back(frame.GpuFrameMs);
		}
	}

	stream << "  \"summary\": {\n    \"percentileMethod\": \"nearest-rank\",\n"
		   << "    \"frameCount\": " << snapshot.Frames.size() << ",\n"
		   << "    \"frameInterval\": ";
	WriteDistribution(stream, std::move(intervals));
	stream << ",\n    \"cpuFrame\": ";
	WriteDistribution(stream, std::move(cpu));
	stream << ",\n    \"gpuFrameValidOnly\": ";
	WriteDistribution(stream, std::move(gpu));
	stream
		<< ",\n    \"framesOver16_667Ms\": " << over60 << ",\n    \"framesOver33_333Ms\": " << over30
		<< ",\n    \"framesOver100Ms\": " << over100 << ",\n    \"cpuPartialFrames\": " << cpuPartial
		<< ",\n    \"windowDroppedCpuScopes\": " << omittedCpuScopes << ",\n    \"gpuPendingFrames\": " << gpuPending
		<< ",\n    \"gpuPartialScopeFrames\": " << gpuPartial
		<< ",\n    \"cpuScopesWithinBudget\": " << (cpuPartial == 0 ? "true" : "false")
		<< ",\n    \"note\": \"Frame durations include all frames; scope attribution is incomplete in frames with drops. GPU timestamps measure elapsed intervals, not utilization. Reset-scoped drop totals can include history outside this exported window.\"\n  },\n";
}

// 호출 위치 · ProfilerCaptureJson::SaveJsonImpl
// 출력 문서에 measurementSemantics, lowGeometry, drawCoverage 등을 정본 키 이름으로 기록한다.
void WriteMeasurementSemantics(std::ostream& stream)
{
	stream
		<< "  \"measurementSemantics\": {\n"
		<< "    \"lowGeometry\": \"Preparation counters are current Level-owned holdings, not per-frame load attempts. leaseActive is the final cutscene lease value in the frame. Selection counters cover visited prepared batches and replace earlier contributions from the same batch in the same frame. Batch policy reasons can overlap; instance rejections count the first failed test only. candidateInstances pass geometry gates, selectedInstances pass binding preflight, and neither proves a draw. drawCalls/submittedIndices count successful low-geometry DrawIndexed submissions; fallback counters count actual original LOD0 submissions after a late failure. No counter claims visible pixels, VS invocations, or total-scene savings. metadata.lowGeometryPreparation is the current load report sampled at export, not historical frame state.\",\n"
		<< "    \"drawCoverage\": \"CPU-issued draw submissions through instrumented Engine VIBuffer and CMesh paths; excludes DirectXTK internal draws and separately counted ImGui draws. Submission does not prove final pixel visibility.\",\n"
		<< "    \"ambientCatchup\": \"Only admitted offscreen-pausable level-owned ambient loops use a 0.1s visual-delta limit after playback rate. effectAmbientClampedUpdates counts limited visible advances; effectAmbientDiscardedMicroseconds sums omitted visual time over effects, not frame wall time or saved CPU time. effectAmbientFixedSteps and effectAmbientMaxFixedSteps count committed 1/60 steps from integer simulation-step deltas, excluding initial Seek and hidden updates. They remain available when raw CPU scopes drop. Invalid input contributes no omitted-time sample.\",\n"
		<< "    \"instances\": \"Instances counts instanced Engine submissions only; meshInstances also counts one instance for a non-instanced CMesh draw.\",\n"
		<< "    \"indices\": \"Indices includes instance multiplication for CPU-known draw submissions. CMesh indirect draws produce indirectDrawCalls and indirectIndexUpperBound; their GPU-owned surviving instance count is not synchronously read back. Indirect upper bounds are not exact submitted indices and are not added to indices.\",\n"
		<< "    \"uniqueMeshes\": \"Distinct CMesh objects submitted in one frame, including shared geometry counted once; not asset IDs, scene objects or visible meshes. Internal addresses are not exported. droppedMeshSamples counts omitted distinct-key attempts; uniqueMeshes is then a lower bound.\",\n"
		<< "    \"uniqueMeshCapacity\": " << Engine::CProfiler::MAX_UNIQUE_MESHES_PER_FRAME << ",\n"
		<< "    \"meshDraws\": \"Optional detailed CMesh submission trace in issue order, capped at 512 samples per frame. Mesh and pass names are display labels, not stable asset IDs. IndexCount is per instance. Per-draw GPU time is not measured. UINT32_MAX passNameId means no observed enclosing GPU scope.\",\n"
		<< "    \"cpuAndGpu\": \"CPU and GPU overlap and must not be added. GPU timestamp intervals may include waits for CPU submission; they are not GPU utilization or shader ALU counts.\",\n"
		<< "    \"frameInterval\": \"Previous Begin to current Begin equals previousCpuFrameMs plus frameGapMs, except the first captured frame. frameGapMs spans previous measured CPU End to current Begin and includes loop waits, message processing and profiler bookkeeping. Current cpuFrameMs belongs to the current frame and must not be substituted for previousCpuFrameMs.\",\n"
		<< "    \"gpuScopeSelf\": \"selfMs subtracts direct child timestamp intervals from durationMs. Missing scopes make attribution incomplete; frames with droppedGpuScopes are excluded from complete GPU pass aggregates.\",\n"
		<< "    \"gpuScopeDraw\": \"Per-scope draw counters are inclusive begin/end submission deltas retained with the original submitted frame, even when GPU results arrive later. They include child scopes and do not correspond only to selfMs.\",\n"
		<< "    \"memorySampling\": \"Main-thread OS observations attempted at most once per second while Capture is ON. Frame ageMs is relative to frame End; LiveStats ageMs is relative to now. Reused frames are not independent memory samples; comparison averages deduplicate process ID, sample tick and sample frame. Stalls and between-poll peaks may be missed; this does not replace a 100-250ms loading phase sampler. Each validity flag is independent; false means unavailable, not zero.\",\n"
		<< "    \"memoryMeaning\": \"Process privateCommitBytes is private committed virtual memory; workingSetBytes is currently resident process memory and can include shared pages. Peaks are OS process-lifetime peaks, not capture peaks. System commit and available RAM are different quantities. DXGI local/nonLocal CurrentUsage and Budget are process usage and OS-assigned dynamic budgets for node 0; local is not always dedicated VRAM on UMA. Do not sum process, system, local and non-local values. Allocation callstacks, resource-level bytes/lifetimes and OS wait causes are not measured.\",\n"
		<< "    \"textureCache\": {\"producerScope\": \"CMaterial.LoadSharedTexture\", \"countersProduced\": [\"textureRequests\", \"texturePathHits\", \"textureUniqueSrvs\"], \"meaning\": \"Requests are load attempts, pathHits are successful weak-cache reuse, uniqueSrvs are successful new SRV creations during the frame, not current resident resources. Worker completions follow the capture frame counter boundary. contentHits and estimatedGpuBytes have no producer.\"},\n"
		<< "    \"pipeline\": \"IA vertices and primitives are input-assembler counts, VS and PS are shader invocations. Read per-pass values only when pipelineValid is true; PS invocations are not final pixels or lighting arithmetic operations.\"\n"
		<< "  },\n";
}

// 메모리 샘플의 경과 시간·어댑터 상태·프레임 번호가 캡처 프레임과 함께 사용할 수 있는 값인지 검사한다.
bool ValidMemory(const Engine::FProfilerMemoryStats& memory, uint64_t frameNumber, uint64_t frameEndTick)
{
	// 판단 1. memory.AgeMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(memory.AgeMs) || memory.AgeMs < 0.0 || memory.AdapterNodeIndex != 0)
	{
		return false;
	}

	if (!memory.Sampled)
	{
		return !memory.ProcessValid && !memory.SystemValid && !memory.Local.Valid && !memory.NonLocal.Valid &&
			   !memory.AdapterIdentityValid && memory.SampleFrameNumber == 0 && memory.SampleTick == 0 &&
			   memory.AgeMs == 0.0;
	}

	return memory.SampleFrameNumber != 0 && memory.SampleFrameNumber <= frameNumber && memory.SampleTick != 0 &&
		   (frameEndTick == 0 || memory.SampleTick <= frameEndTick) && memory.ProcessId != 0;
}

// 호출 위치 · ProfilerCaptureJson::SaveJsonImpl
void WriteMemory(std::ostream& stream, const Engine::FProfilerMemoryStats& memory)
{
	stream << "      \"memory\": {\n"
		   << "        \"sampled\": " << (memory.Sampled ? "true" : "false")
		   << ", \"sampleFrameNumber\": " << memory.SampleFrameNumber << ", \"sampleTick\": " << memory.SampleTick
		   << ", \"ageMs\": " << memory.AgeMs << ",\n"
		   << "        \"processId\": " << memory.ProcessId
		   << ", \"processValid\": " << (memory.ProcessValid ? "true" : "false") << ",\n"
		   << "        \"privateCommitBytes\": " << memory.PrivateCommitBytes
		   << ", \"workingSetBytes\": " << memory.WorkingSetBytes << ",\n"
		   << "        \"peakWorkingSetBytes\": " << memory.PeakWorkingSetBytes
		   << ", \"peakPrivateCommitBytes\": " << memory.PeakPrivateCommitBytes << ",\n"
		   << "        \"systemValid\": " << (memory.SystemValid ? "true" : "false")
		   << ", \"systemCommitBytes\": " << memory.SystemCommitBytes
		   << ", \"systemCommitLimitBytes\": " << memory.SystemCommitLimitBytes
		   << ", \"systemAvailableBytes\": " << memory.SystemAvailableBytes << ",\n"
		   << "        \"adapterIdentityValid\": " << (memory.AdapterIdentityValid ? "true" : "false")
		   << ", \"adapterLuidLow\": " << memory.AdapterLuidLow << ", \"adapterLuidHigh\": " << memory.AdapterLuidHigh
		   << ", \"adapterNodeIndex\": " << memory.AdapterNodeIndex << ",\n";

	// 이번 프레임의 출력 스트림에 두 메모리 구간을 같은 형식으로 기록한다.
	const auto segment = [&](const char* name, const Engine::FProfilerMemorySegment& value)
	{
		stream << "        \"" << name << "\": {\"valid\": " << (value.Valid ? "true" : "false")
			   << ", \"currentUsageBytes\": " << value.CurrentUsageBytes << ", \"budgetBytes\": " << value.BudgetBytes
			   << "}";
	};

	segment("local", memory.Local);
	stream << ",\n";
	segment("nonLocal", memory.NonLocal);
	stream << "\n      },\n";
}

// 호출 위치 · ProfilerCaptureJson::SaveJsonImpl
// 출력 문서에 drawCalls, instancedDrawCalls, instances 등을 정본 키 이름으로 기록한다.
void WriteDrawStats(std::ostream& stream, const Engine::FProfilerDrawStats& draw)
{
	stream << "{\"drawCalls\": " << draw.DrawCalls << ", \"instancedDrawCalls\": " << draw.InstancedDrawCalls
		   << ", \"instances\": " << draw.Instances << ", \"indices\": " << draw.Indices
		   << ", \"meshDrawCalls\": " << draw.MeshDrawCalls << ", \"meshInstances\": " << draw.MeshInstances
		   << ", \"meshIndices\": " << draw.MeshIndices << "}";
}

// 호출 위치 · ProfilerCaptureJson::WriteMovement
// 고정 길이 실수 배열을 쉼표로 구분한 JSON 배열 형식으로 캡처 스트림에 기록한다.
template <size_t Size> void WriteFloatArray(std::ostream& stream, const array<float, Size>& values)
{
	stream << '[';

	for (size_t i = 0; i < Size; ++i)
	{
		if (i)
		{
			stream << ", ";
		}

		// 판단 1. NaN과 무한대는 JSON 숫자로 표현할 수 없다. 파일에 적기 전에 유한한 성분과 별도로 처리한다.
		if (std::isfinite(values[i]))
		{
			stream << values[i];
		}
		else
		{
			stream << "null";
		}
	}

	stream << ']';
}

// 호출 위치 · ProfilerCaptureJson::SaveJsonImpl
// 출력 문서에 movementCoverage, captured, capacity 등을 정본 키 이름으로 기록한다.
bool WriteMovement(
	std::ostream& stream, const Client::FProfilerCaptureContext& context, string* error, const atomic_bool* cancel)
{
	const auto& coverage = context.MovementCoverage;
	stream
		<< "  \"movementCoverage\": {\n    \"captured\": " << (coverage.Captured ? "true" : "false")
		<< ",\n    \"capacity\": " << Client::CProfilerCaptureIO::MAX_MOVEMENT_SAMPLES
		<< ",\n    \"windowBeginTick\": " << coverage.WindowBeginTick
		<< ",\n    \"windowEndTick\": " << coverage.WindowEndTick
		<< ",\n    \"framesWithBounds\": " << coverage.FramesWithBounds
		<< ",\n    \"framesWithoutBounds\": " << coverage.FramesWithoutBounds
		<< ",\n    \"windowMayBeTruncated\": " << (coverage.WindowMayBeTruncated ? "true" : "false")
		<< ",\n    \"acceptedSinceReset\": " << coverage.AcceptedSinceReset
		<< ",\n    \"overwrittenSinceReset\": " << coverage.OverwrittenSinceReset
		<< ",\n    \"rejectedSinceReset\": " << coverage.RejectedSinceReset
		<< ",\n    \"firstRetainedTick\": " << coverage.FirstRetainedTick
		<< ",\n    \"lastRetainedTick\": " << coverage.LastRetainedTick
		<< ",\n    \"outsideSavedFrames\": " << coverage.OutsideSavedFrames
		<< ",\n    \"savedSamples\": " << context.MovementSamples.size()
		<< ",\n    \"boundsSource\": \"completed-frame-main-thread-cpu-scopes\","
		<< "\n    \"note\": \"Samples observe local character calls, not every rendered pixel. QPC ticks use ticksPerSecond. Only samples within a saved completed frame's main-thread scope bounds are included; scope bounds do not cover uninstrumented frame edges. Ring and rejected totals are since the last capture reset and can include history outside this window.\"\n  },\n";
	stream << "  \"movementSamples\": [\n";

	for (size_t i = 0; i < context.MovementSamples.size(); ++i)
	{
		if (i % 256 == 0 && Cancelled(cancel, error))
		{
			return false;
		}

		const auto& sample = context.MovementSamples[i];

		// 판단 1. MovementKindName도 sample를 사용하므로 먼저 Validate_MovementSample의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Validate_MovementSample(sample))
		{
			SetError(error, "Invalid or non-finite movement capture sample.");
			return false;
		}

		stream << "    {\"kind\": \"" << MovementKindName(sample.Kind) << "\", \"qpcTick\": " << sample.QpcTick
			   << ", \"frameNumber\": " << sample.FrameNumber << ", \"characterClass\": " << sample.CharacterClass
			   << ", \"serverTick\": " << sample.ServerTick << ", \"sequence\": " << sample.Sequence
			   << ", \"flags\": " << sample.Flags << ", \"disposition\": " << sample.Disposition
			   << ", \"deltaSeconds\": " << sample.DeltaSeconds << ", \"motionSeconds\": " << sample.MotionSeconds
			   << ", \"before\": ";
		WriteFloatArray(stream, sample.Before);
		stream << ", \"after\": ";
		WriteFloatArray(stream, sample.After);
		stream << ", \"authority\": ";
		WriteFloatArray(stream, sample.Authority);
		stream << ", \"waypoint\": ";
		WriteFloatArray(stream, sample.Waypoint);
		stream << "}" << (i + 1 < context.MovementSamples.size() ? "," : "") << "\n";
	}

	stream << "  ],\n";

	return true;
}

// 공용 JSON escape·취소·숫자 출력 helper를 같은 번역 단위에서 재사용한다.
#include "ProfilerCaptureIO_Cutscene.inl"

// 준비 시점의 불변 보고서 하나를 metadata에 저장한다.
// 호출 위치 · ProfilerCaptureJson::WriteContext
void WriteLowGeometryPreparation(std::ostream& stream, const Client::FProfilerCaptureContext& context)
{
	// 판단 1. 프레임별 선택/제출은 counter가 정본이다.
	stream << ",\n    \"lowGeometryPreparation\": ";

	if (!context.LowGeometryPreparation)
	{
		stream << "null";
		return;
	}

	const auto& report = *context.LowGeometryPreparation;
	stream << "{\"sampledAtExport\":true,\"totalBatches\":" << report.totalBatches
		   << ",\"unsupportedBatches\":" << report.unsupportedBatches
		   << ",\"supportedBatches\":" << report.supportedBatches << ",\"preparedBatches\":" << report.preparedBatches
		   << ",\"rejectedBatches\":" << report.rejectedBatches << ",\"failedBatches\":" << report.failedBatches
		   << ",\"droppedFailures\":" << report.droppedFailures << ",\"indexError\":\"" << EscapeJson(report.indexError)
		   << "\",\"stagingError\":\"" << EscapeJson(report.stagingError) << "\",\"failures\":[";
	bool first = true;

	for (const auto& failure : report.failures)
	{
		if (!first)
		{
			stream << ',';
		}

		first = false;
		stream << "{\"assetId\":\"" << EscapeJson(failure.assetId) << "\",\"hresult\":" << failure.hresult
			   << ",\"reason\":\"" << EscapeJson(failure.reason) << "\"}";
	}

	stream << "]}";
}

// 호출 위치 · ProfilerCaptureJson::SaveJsonImpl
// 출력 문서에 metadata, sampledAtExport, buildConfiguration 등을 정본 키 이름으로 기록한다.
void WriteContext(std::ostream& stream, const Client::FProfilerCaptureContext& context)
{
#ifdef _DEBUG
	constexpr const char* build = "Debug";
#else
	constexpr const char* build = "Release";
#endif
	stream << "  \"metadata\": {\n    \"sampledAtExport\": true,\n"
		   << "    \"buildConfiguration\": \"" << build << "\",\n"
		   << "    \"compilerMscVersion\": " << _MSC_VER << ",\n"
		   << "    \"iteratorDebugLevel\": " << _ITERATOR_DEBUG_LEVEL << ",\n"
		   << "    \"processId\": " << GetCurrentProcessId() << ",\n"
		   << "    \"debuggerAttached\": " << (IsDebuggerPresent() ? "true" : "false") << ",\n"
		   << "    \"logicalProcessors\": " << GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) << ",\n"
		   << "    \"runtimeContextValid\": " << (context.Valid ? "true" : "false") << ",\n"
		   << "    \"adapter\": \"" << EscapeJson(context.Adapter) << "\",\n"
		   << "    \"deviceCreationFlags\": " << context.DeviceCreationFlags << ",\n"
		   << "    \"d3dDebugLayer\": "
		   << ((context.DeviceCreationFlags & D3D11_CREATE_DEVICE_DEBUG) ? "true" : "false") << ",\n"
		   << "    \"clientWindowForeground\": " << (context.ClientWindowForeground ? "true" : "false") << ",\n"
		   << "    \"foregroundWindowOwnedByProcess\": " << (context.ProcessForeground ? "true" : "false") << ",\n"
		   << "    \"windowMinimized\": " << (context.WindowMinimized ? "true" : "false") << ",\n"
		   << "    \"configuredForegroundFpsLimit\": " << context.ForegroundFpsLimit << ",\n"
		   << "    \"configuredBackgroundFpsLimit\": " << context.BackgroundFpsLimit << ",\n"
		   << "    \"effectiveFpsLimit\": " << context.EffectiveFpsLimit << ",\n"
		   << "    \"levelId\": " << context.LevelId << ",\n    \"viewport\": ";
	WriteFloatArray(stream, context.Viewport);
	stream << ",\n    \"cameraPosition\": ";
	WriteFloatArray(stream, context.CameraPosition);
	stream << ",\n    \"viewMatrix\": ";
	WriteFloatArray(stream, context.ViewMatrix);
	stream << ",\n    \"projectionMatrix\": ";
	WriteFloatArray(stream, context.ProjectionMatrix);
	stream << ",\n    \"shadowEnabled\": " << (context.ShadowEnabled ? "true" : "false")
		   << ",\n    \"shadowWidthHeightStrength\": ";
	WriteFloatArray(stream, array<float, 3>{context.ShadowWidth, context.ShadowHeight, context.ShadowStrength});
	stream << ",\n    \"ssaoEnabled\": " << (context.SSAOEnabled ? "true" : "false")
		   << ",\n    \"bloomEnabled\": " << (context.BloomEnabled ? "true" : "false")
		   << ",\n    \"fxaaEnabled\": " << (context.FXAAEnabled ? "true" : "false")
		   << ",\n    \"renderingOptions\": {";
	bool first = true;

	for (const auto& [key, value] : context.RenderingOptions)
	{
		if (!first)
		{
			stream << ',';
		}

		first = false;
		stream << '"' << EscapeJson(key) << "\":";

		// 판단 1. 진단 캡처의 렌더 옵션도 JSON으로 다시 읽는다. 수집한 실수의 유한성을 확인해 잘못된 숫자 토큰이 문서를 깨지 않게 한다.
		if (std::isfinite(value))
		{
			stream << value;
		}
		else
		{
			stream << "null";
		}
	}

	stream << "},\n    \"renderingAssets\": {";
	first = true;

	for (const auto& [key, value] : context.RenderingAssets)
	{
		if (!first)
		{
			stream << ',';
		}

		first = false;
		stream << '"' << EscapeJson(key) << "\":\"" << EscapeJson(value) << '"';
	}

	stream << "}";
	WriteLowGeometryPreparation(stream, context);
	stream
		<< ",\n    \"note\": \"Current runtime context only; historical frames may have different levels, cameras, viewport sizes, focus and settings. FPS limits are checkbox-resolved user limits (0 means disabled); effectiveFpsLimit selects by foreground process ownership and excludes the separate minimized-frame message wait.\"\n  },\n";
}

// 호출 위치 · ProfilerCaptureJson::SaveJsonSafely
// Temporary.Path에 준비한 파일을 OutputPath 경로로 교체한다. 성공한 교체만 호출자에게 완료로 반환한다.
bool SaveJsonImpl(
	const Engine::FProfilerCaptureSnapshot& Snapshot,
	const filesystem::path& OutputPath,
	string* pOutError,
	const atomic_bool* pCancel,
	bool ReplaceExisting,
	const Client::FProfilerCaptureContext& Context)
{
	if (Cancelled(pCancel, pOutError))
	{
		return false;
	}

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (OutputPath.empty())
	{
		SetError(pOutError, "Profiler output path is empty.");
		return false;
	}

	error_code Error;

	if (!OutputPath.parent_path().empty())
	{
		filesystem::create_directories(OutputPath.parent_path(), Error);
	}

	if (Error)
	{
		SetError(pOutError, "Cannot create profiler capture directory: " + Error.message());
		return false;
	}

	static std::atomic_uint64_t TemporarySequence = 0;
	FTemporaryCapture Temporary{OutputPath};
	Temporary.Path +=
		L".tmp." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(TemporarySequence.fetch_add(1));

	ofstream Stream(Temporary.Path, ios::binary | ios::trunc);

	if (!Stream)
	{
		SetError(pOutError, "Cannot open profiler JSON output.");
		return false;
	}

	Stream.imbue(std::locale::classic());
	Stream << fixed << setprecision(6);
	Stream << "{\n";
	Stream << "  \"schema\": \"LostArkProfilerCapture.v3\",\n";
	WriteMeasurementSemantics(Stream);
	WriteContext(Stream, Context);
	WriteCaptureWindow(Stream, Snapshot);
	WriteSummary(Stream, Snapshot);

	if (!WriteMovement(Stream, Context, pOutError, pCancel))
	{
		return false;
	}

	if (!WriteCutsceneGeometry(Stream, Context, pCancel, pOutError))
	{
		return false;
	}

	Stream << "  \"droppedCpuScopes\": " << Snapshot.DroppedCpuScopes << ",\n";
	Stream << "  \"droppedGpuFrames\": " << Snapshot.DroppedGpuFrames << ",\n";
	Stream << "  \"droppedGpuScopes\": " << Snapshot.DroppedGpuScopes << ",\n";
	Stream << "  \"droppedModelAnimationSamples\": " << Snapshot.DroppedModelAnimationSamples << ",\n";
	Stream << "  \"gpuQueriesSupported\": " << (Snapshot.GpuQueriesSupported ? "true" : "false") << ",\n";
	Stream << "  \"gpuScopesSupported\": " << (Snapshot.GpuScopesSupported ? "true" : "false") << ",\n";
	Stream << "  \"mainThreadId\": " << Snapshot.MainThreadId << ",\n";
	Stream << "  \"ticksPerSecond\": " << Snapshot.TicksPerSecond << ",\n";
	Stream << "  \"scopeNames\": [";

	for (size_t i = 0; i < Snapshot.ScopeNames.size(); ++i)
	{
		if (0 == i % 256 && Cancelled(pCancel, pOutError))
		{
			return false;
		}

		if (0 != i)
		{
			Stream << ", ";
		}

		Stream << "\"" << EscapeJson(Snapshot.ScopeNames[i]) << "\"";
	}

	Stream << "],\n";
	Stream << "  \"frames\": [\n";

	for (size_t iFrame = 0; iFrame < Snapshot.Frames.size(); ++iFrame)
	{
		if (Cancelled(pCancel, pOutError))
		{
			return false;
		}

		const Engine::FProfilerFrame& Frame = Snapshot.Frames[iFrame];
		const char* pGpuStatus = GpuStatusName(Frame.GpuStatus);

		// 판단 2. Frame.CpuFrameMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (nullptr == pGpuStatus || !std::isfinite(Frame.CpuFrameMs) || !std::isfinite(Frame.GpuFrameMs) ||
			!std::isfinite(Frame.FrameIntervalMs) || !std::isfinite(Frame.PreviousCpuFrameMs) ||
			!std::isfinite(Frame.FrameGapMs) || Frame.PreviousCpuFrameMs < 0.0 || Frame.FrameGapMs < 0.0 ||
			Frame.FrameEndTick < Frame.FrameBeginTick ||
			!ValidMemory(Frame.Memory, Frame.FrameNumber, Frame.FrameEndTick) ||
			!std::isfinite(Frame.Animation.CpuMs) || !std::isfinite(Frame.Animation.NotSubmittedCpuMs))
		{
			SetError(pOutError, "Profiler frame has invalid GPU status or non-finite timing.");
			return false;
		}

		Stream << "    {\n";
		Stream << "      \"frameNumber\": " << Frame.FrameNumber << ",\n";
		Stream << "      \"frameBeginTick\": " << Frame.FrameBeginTick << ",\n";
		Stream << "      \"frameEndTick\": " << Frame.FrameEndTick << ",\n";
		Stream << "      \"previousCpuFrameMs\": " << Frame.PreviousCpuFrameMs << ",\n";
		Stream << "      \"frameGapMs\": " << Frame.FrameGapMs << ",\n";
		Stream << "      \"cpuFrameMs\": " << Frame.CpuFrameMs << ",\n";
		Stream << "      \"droppedCpuScopes\": " << Frame.DroppedCpuScopes << ",\n";
		Stream << "      \"detailedCpuScopes\": " << (Frame.DetailedCpuScopes ? "true" : "false") << ",\n";
		Stream << "      \"frameIntervalMs\": " << Frame.FrameIntervalMs << ",\n";
		Stream << "      \"gpuFrameMs\": " << Frame.GpuFrameMs << ",\n";
		Stream << "      \"gpuValid\": " << (Frame.GpuValid ? "true" : "false") << ",\n";
		Stream << "      \"gpuStatus\": \"" << pGpuStatus << "\",\n";
		Stream << "      \"gpuLatencyFrames\": " << Frame.GpuLatencyFrames << ",\n";
		Stream << "      \"gpuScopesSupported\": " << (Frame.GpuScopesSupported ? "true" : "false") << ",\n";
		Stream << "      \"droppedGpuScopes\": " << Frame.DroppedGpuScopes << ",\n";
		WriteMemory(Stream, Frame.Memory);
		Stream << "      \"animation\": {\n";
		Stream << "        \"updateCalls\": " << Frame.Animation.UpdateCalls << ",\n";
		Stream << "        \"updatedModels\": " << Frame.Animation.UpdatedModels << ",\n";
		Stream << "        \"submittedUpdatedModels\": " << Frame.Animation.SubmittedUpdatedModels << ",\n";
		Stream << "        \"notSubmittedUpdatedModels\": " << Frame.Animation.NotSubmittedUpdatedModels << ",\n";
		Stream << "        \"droppedSamples\": " << Frame.Animation.DroppedSamples << ",\n";
		Stream << "        \"cpuMs\": " << Frame.Animation.CpuMs << ",\n";
		Stream << "        \"notSubmittedCpuMs\": " << Frame.Animation.NotSubmittedCpuMs << "\n";
		Stream << "      },\n";
		Stream << "      \"cpuWork\": [\n";

		for (size_t iWork = 0; iWork < Frame.CpuWork.size(); ++iWork)
		{
			const auto& work = Frame.CpuWork[iWork];

			if (!std::isfinite(work.CpuMs) || work.CpuMs < 0.0)
			{
				SetError(pOutError, "Profiler work category has invalid timing.");
				return false;
			}

			Stream << "        {\"name\": \""
				   << Engine::CProfiler::Get_WorkName(static_cast<Engine::EProfilerWork>(iWork))
				   << "\", \"calls\": " << work.Calls << ", \"cpuMs\": " << work.CpuMs << "}"
				   << (iWork + 1 < Frame.CpuWork.size() ? "," : "") << "\n";
		}

		Stream << "      ],\n";
		Stream << "      \"counters\": {\n";

		for (size_t iCounter = 0; iCounter < CounterNames.size(); ++iCounter)
		{
			Stream << "        \"" << CounterNames[iCounter] << "\": " << Frame.Counters[iCounter]
				   << (iCounter + 1 < CounterNames.size() ? "," : "") << "\n";
		}

		Stream << "      },\n";

		Stream << "      \"droppedMeshDraws\": " << Frame.DroppedMeshDraws << ",\n";
		Stream << "      \"meshDraws\": [";

		for (size_t i = 0; i < Frame.MeshDraws.size(); ++i)
		{
			const auto& draw = Frame.MeshDraws[i];

			if (draw.MeshNameId >= Snapshot.ScopeNames.size() ||
				(draw.PassNameId != UINT32_MAX && draw.PassNameId >= Snapshot.ScopeNames.size()))
			{
				SetError(pOutError, "Mesh draw has an invalid display name.");
				return false;
			}

			if (i)
			{
				Stream << ",";
			}

			Stream << "{\"passNameId\":" << draw.PassNameId << ",\"meshNameId\":" << draw.MeshNameId
				   << ",\"vertexCount\":" << draw.VertexCount << ",\"indexCount\":" << draw.IndexCount
				   << ",\"instances\":" << draw.Instances << ",\"materialSlot\":" << draw.MaterialSlot << "}";
		}

		Stream << "],\n";
		Stream << "      \"pipeline\": {\n";
		Stream << "        \"iaVertices\": " << Frame.Pipeline.IAVertices << ",\n";
		Stream << "        \"iaPrimitives\": " << Frame.Pipeline.IAPrimitives << ",\n";
		Stream << "        \"vsInvocations\": " << Frame.Pipeline.VSInvocations << ",\n";
		Stream << "        \"gsInvocations\": " << Frame.Pipeline.GSInvocations << ",\n";
		Stream << "        \"gsPrimitives\": " << Frame.Pipeline.GSPrimitives << ",\n";
		Stream << "        \"clipperInvocations\": " << Frame.Pipeline.CInvocations << ",\n";
		Stream << "        \"clipperPrimitives\": " << Frame.Pipeline.CPrimitives << ",\n";
		Stream << "        \"psInvocations\": " << Frame.Pipeline.PSInvocations << ",\n";
		Stream << "        \"hsInvocations\": " << Frame.Pipeline.HSInvocations << ",\n";
		Stream << "        \"dsInvocations\": " << Frame.Pipeline.DSInvocations << ",\n";
		Stream << "        \"csInvocations\": " << Frame.Pipeline.CSInvocations << "\n";
		Stream << "      },\n";
		Stream << "      \"droppedViewportPresents\": " << Frame.DroppedViewportPresents << ",\n";
		Stream << "      \"viewportPresents\": [";

		for (size_t i = 0; i < Frame.ViewportPresents.size(); ++i)
		{
			const auto& p = Frame.ViewportPresents[i];

			if (!std::isfinite(p.CpuMs) || !std::isfinite(p.X) || !std::isfinite(p.Y) || !std::isfinite(p.Width) ||
				!std::isfinite(p.Height))
			{
				SetError(pOutError, "Non-finite viewport presentation sample.");
				return false;
			}

			if (i)
			{
				Stream << ", ";
			}

			Stream << "{\"viewportId\": " << p.ViewportId << ", \"x\": " << p.X << ", \"y\": " << p.Y
				   << ", \"width\": " << p.Width << ", \"height\": " << p.Height << ", \"cpuMs\": " << p.CpuMs
				   << ", \"syncInterval\": " << p.SyncInterval << ", \"flags\": " << p.Flags
				   << ", \"hresult\": " << p.Result << "}";
		}

		Stream << "],\n";
		Stream << "      \"cpuScopes\": [\n";

		for (size_t iScope = 0; iScope < Frame.CpuScopes.size(); ++iScope)
		{
			if (0 == iScope % 256 && Cancelled(pCancel, pOutError))
			{
				return false;
			}

			const Engine::FProfilerScopeSample& Scope = Frame.CpuScopes[iScope];
			Stream << "        {\"nameId\": " << Scope.NameId << ", \"depth\": " << Scope.Depth
				   << ", \"threadId\": " << Scope.ThreadId << ", \"beginTick\": " << Scope.BeginTick
				   << ", \"endTick\": " << Scope.EndTick << "}" << (iScope + 1 < Frame.CpuScopes.size() ? "," : "")
				   << "\n";
		}

		Stream << "      ],\n";
		Stream << "      \"gpuScopes\": [\n";

		for (size_t iScope = 0; iScope < Frame.GpuScopes.size(); ++iScope)
		{
			if (0 == iScope % 256 && Cancelled(pCancel, pOutError))
			{
				return false;
			}

			const Engine::FProfilerGpuScopeSample& Scope = Frame.GpuScopes[iScope];

			if (!std::isfinite(Scope.BeginMs) || !std::isfinite(Scope.EndMs) || !std::isfinite(Scope.DurationMs) ||
				!std::isfinite(Scope.SelfMs) || Scope.SelfMs < 0.0)
			{
				SetError(pOutError, "Profiler GPU scope has non-finite timing.");
				return false;
			}

			Stream << "        {\"nameId\": " << Scope.NameId << ", \"depth\": " << Scope.Depth
				   << ", \"beginMs\": " << Scope.BeginMs << ", \"endMs\": " << Scope.EndMs
				   << ", \"durationMs\": " << Scope.DurationMs << ", \"selfMs\": " << Scope.SelfMs
				   << ", \"pipelineValid\": " << (Scope.PipelineValid ? "true" : "false")
				   << ", \"psInvocations\": " << Scope.PSInvocations << ", \"vsInvocations\": " << Scope.VSInvocations
				   << ", \"iaVertices\": " << Scope.IAVertices << ", \"iaPrimitives\": " << Scope.IAPrimitives
				   << ", \"draw\": ";
			WriteDrawStats(Stream, Scope.Draw);
			Stream << "}" << (iScope + 1 < Frame.GpuScopes.size() ? "," : "") << "\n";
		}

		Stream << "      ]\n";
		Stream << "    }" << (iFrame + 1 < Snapshot.Frames.size() ? "," : "") << "\n";
	}

	Stream << "  ]\n";
	Stream << "}\n";
	Stream.close();

	if (!Stream)
	{
		SetError(pOutError, "Failed while writing profiler JSON.");
		return false;
	}

	if (Cancelled(pCancel, pOutError))
	{
		return false;
	}

	// Both paths are in the same directory. Commit only the complete file;
	// never delete an existing capture before the replacement succeeds.
	if (!MoveFileExW(
			Temporary.Path.c_str(),
			OutputPath.c_str(),
			(ReplaceExisting ? MOVEFILE_REPLACE_EXISTING : 0u) | MOVEFILE_WRITE_THROUGH))
	{
		SetError(
			pOutError,
			"Cannot finalize profiler JSON output: " +
				error_code(static_cast<int>(GetLastError()), std::system_category()).message());
		return false;
	}

	// 판단 3. pOutError의 참조를 얻은 경우에만 멤버 clear에 접근한다.
	if (nullptr != pOutError)
	{
		pOutError->clear();
	}

	return true;
}

// 대표 호출 위치 · CProfilerCaptureIO::Save_Json
// Snapshot, OutputPath, pOutError를 SaveJsonImpl에 넘긴다.
bool SaveJsonSafely(
	const Engine::FProfilerCaptureSnapshot& Snapshot,
	const filesystem::path& OutputPath,
	string* pOutError,
	const atomic_bool* pCancel = nullptr,
	bool ReplaceExisting = true,
	const Client::FProfilerCaptureContext& Context = {})
{
	try
	{
		return SaveJsonImpl(Snapshot, OutputPath, pOutError, pCancel, ReplaceExisting, Context);
	}
	catch (const exception& Exception)
	{
		SetError(pOutError, "Profiler capture save failed: " + string(Exception.what()));
		return false;
	}
}
NS_END

// sample.DeltaSeconds, sample.MotionSeconds 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool Client::ProfilerCaptureJson::Validate_MovementSample(const FProfilerMovementSample& sample) noexcept
{
	return ProfilerCaptureJson::MovementKindName(sample.Kind) != nullptr && std::isfinite(sample.DeltaSeconds) &&
		   sample.DeltaSeconds >= 0.f && std::isfinite(sample.MotionSeconds) && sample.MotionSeconds >= 0.f &&
		   Is_FinitePosition(sample.Before) && Is_FinitePosition(sample.After) && Is_FinitePosition(sample.Authority) &&
		   Is_FinitePosition(sample.Waypoint);
}

// position[0], position[1], position[2]에 NaN·무한대가 없는지 검사한다.
bool Client::ProfilerCaptureJson::Is_FinitePosition(const array<float, 3>& position) noexcept
{
	return std::isfinite(position[0]) && std::isfinite(position[1]) && std::isfinite(position[2]);
}

NS_BEGIN(Client)
// GetCurrentThreadId() 값이 profiler->Get_MainThreadId()와 다른 경우 이 단계에서 반환한다. sample.FrameNumber에 0 값을 기록한다. 입력 sample를 ProfilerCaptureJson::Validate_MovementSample에 전달한다.
void CProfilerCaptureIO::Record_MovementSample(
	const Engine::CProfiler* profiler, FProfilerMovementSample sample) noexcept
{
	// 판단 1. sample.QpcTick 갱신에 필요한 profiler의 조건을 먼저 확인한다. !profiler || !profiler->Is_Enabled()인 경우에는 이
	// 호출을 끝낸다.
	if (!profiler || !profiler->Is_Enabled())
	{
		return;
	}

	if (GetCurrentThreadId() != profiler->Get_MainThreadId())
	{
		return;
	}

	// 판단 2. sample.QpcTick 갱신은 Validate_MovementSample 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할
	// 수 없다.
	if (!ProfilerCaptureJson::Validate_MovementSample(sample))
	{
		++s_MovementRing.Rejected;
		return;
	}

	LARGE_INTEGER tick{};

	if (!QueryPerformanceCounter(&tick) || tick.QuadPart <= 0)
	{
		++s_MovementRing.Rejected;
		return;
	}

	sample.QpcTick = static_cast<uint64_t>(tick.QuadPart);
	sample.FrameNumber = 0;

	if (s_MovementRing.Count == MAX_MOVEMENT_SAMPLES)
	{
		++s_MovementRing.Overwritten;
		s_MovementRing.LastOverwrittenTick = s_MovementRing.Samples[s_MovementRing.Next].QpcTick;
	}
	else
	{
		++s_MovementRing.Count;
	}

	s_MovementRing.Samples[s_MovementRing.Next] = sample;
	s_MovementRing.Next = (s_MovementRing.Next + 1) % MAX_MOVEMENT_SAMPLES;
	++s_MovementRing.Accepted;
}

// s_MovementRing.LastOverwrittenTick를 0로 되돌린다.
void CProfilerCaptureIO::Reset_MovementSamples() noexcept
{
	s_MovementRing.Next = s_MovementRing.Count = 0;
	s_MovementRing.Accepted = s_MovementRing.Overwritten = s_MovementRing.Rejected =
		s_MovementRing.LastOverwrittenTick = 0;
}

// GetCurrentThreadId() 값이 snapshot.MainThreadId와 다른 경우 이 단계에서 반환한다.
void CProfilerCaptureIO::Copy_MovementSamples(
	const Engine::FProfilerCaptureSnapshot& snapshot, FProfilerCaptureContext& context)
{
	context.MovementSamples.clear();
	context.MovementCoverage = {};

	if (GetCurrentThreadId() != snapshot.MainThreadId)
	{
		return;
	}

	auto& coverage = context.MovementCoverage;
	coverage.Captured = true;
	coverage.AcceptedSinceReset = s_MovementRing.Accepted;
	coverage.OverwrittenSinceReset = s_MovementRing.Overwritten;
	coverage.RejectedSinceReset = s_MovementRing.Rejected;
	// CProfilerCaptureIO::Copy_MovementSamples의 bounds에서 Number를 함께 보관한다.
	struct FFrameBounds final
	{
		uint64_t Number, Begin, End;
	};
	vector<FFrameBounds> bounds;
	bounds.reserve(snapshot.Frames.size());

	// 판단 1. bounds에 넣을 값은 snapshot.Frames의 각 항목에서 가져온다.
	for (const auto& frame : snapshot.Frames)
	{
		uint64_t begin = UINT64_MAX, end = 0;

		for (const auto& scope : frame.CpuScopes)
		{
			// 판단 1-1. 이번 순회의 ID 기준은 snapshot이다. scope.ThreadId 값이 다르면 이 항목을 건너뛴다.
			if (scope.ThreadId != snapshot.MainThreadId || !scope.BeginTick || scope.EndTick < scope.BeginTick)
			{
				continue;
			}

			begin = (std::min)(begin, scope.BeginTick);
			end = (std::max)(end, scope.EndTick);
		}

		if (!end)
		{
			++coverage.FramesWithoutBounds;
			continue;
		}

		bounds.push_back({frame.FrameNumber, begin, end});
		++coverage.FramesWithBounds;
		coverage.WindowBeginTick = coverage.WindowBeginTick ? (std::min)(coverage.WindowBeginTick, begin) : begin;
		coverage.WindowEndTick = (std::max)(coverage.WindowEndTick, end);
	}

	coverage.WindowMayBeTruncated =
		coverage.FramesWithoutBounds != 0 || s_MovementRing.Rejected != 0 ||
		(coverage.WindowBeginTick && s_MovementRing.LastOverwrittenTick >= coverage.WindowBeginTick);

	const size_t first = (s_MovementRing.Next + MAX_MOVEMENT_SAMPLES - s_MovementRing.Count) % MAX_MOVEMENT_SAMPLES;
	context.MovementSamples.reserve(s_MovementRing.Count);

	for (size_t i = 0; i < s_MovementRing.Count; ++i)
	{
		auto sample = s_MovementRing.Samples[(first + i) % MAX_MOVEMENT_SAMPLES];

		if (!i)
		{
			coverage.FirstRetainedTick = sample.QpcTick;
		}

		coverage.LastRetainedTick = sample.QpcTick;

		const auto frame = std::find_if(
			bounds.begin(),
			bounds.end(),
			[&](const auto& range)
			{
				return sample.QpcTick >= range.Begin && sample.QpcTick <= range.End;
			});

		// 판단 2. bounds의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (frame == bounds.end())
		{
			++coverage.OutsideSavedFrames;
			continue;
		}

		sample.FrameNumber = frame->Number;
		context.MovementSamples.push_back(sample);
	}
}

bool_t CProfilerCaptureIO::Save_Json(
	const Engine::FProfilerCaptureSnapshot& Snapshot,
	const filesystem::path& OutputPath,
	string* pOutError,
	const FProfilerCaptureContext& Context)
{
	return ProfilerCaptureJson::SaveJsonSafely(Snapshot, OutputPath, pOutError, nullptr, true, Context);
}
NS_END

// BeginSave가 시작한 프로파일 캡처 저장 한 건의 결과와 취소 요청을 보관한다. 작업과 내보내기 객체가 shared_ptr로 수명을 공유한다.
struct Client::CProfilerCaptureExporter::FSaveJob final
{
	FProfilerCaptureSaveResult Result;
	atomic_bool Cancel = false;
};

NS_BEGIN(Client)
CProfilerCaptureExporter::~CProfilerCaptureExporter()
{
	if (!m_Worker.joinable())
	{
		return;
	}

	m_Job->Cancel.store(true, std::memory_order_relaxed);

	const HANDLE WorkerHandle = m_Worker.native_handle();

	CancelSynchronousIo(WorkerHandle);

	const DWORD WaitResult = WaitForSingleObject(WorkerHandle, 5000);

	// 판단 1. 내보내기 워커가 사용하는 상태를 소멸시키려면 워커 종료가 먼저 확인되어야 한다. 종료 대기의 정상 결과를 명시적으로 검사한다.
	if (WAIT_OBJECT_0 != WaitResult)
	{
		// Matches the Loader shutdown policy: never kill a worker and keep
		// running with partially owned state, or wait forever during exit.
		const DWORD ExitCode = WAIT_TIMEOUT == WaitResult ? ERROR_TIMEOUT : GetLastError();

		OutputDebugStringA("[Profiler] Capture writer exceeded shutdown deadline or wait failed.\n");

		if (!TerminateProcess(GetCurrentProcess(), ERROR_SUCCESS == ExitCode ? ERROR_INVALID_HANDLE : ExitCode))
		{
			std::terminate();
		}

		__assume(0);
	}

	m_Worker.join();
}

// IsSaving 검사를 통과한 경우 false를 반환한다. Job의 내용을 m_Job로 이동해 보관한다. 입력 pOutError를 ProfilerCaptureJson::SetError에 전달한다.
bool_t CProfilerCaptureExporter::BeginSave(
	Engine::FProfilerCaptureSnapshot&& Snapshot,
	filesystem::path OutputPath,
	string* pOutError,
	FProfilerCaptureContext Context)
{
	if (IsSaving())
	{
		ProfilerCaptureJson::SetError(pOutError, "A profiler capture save is already in progress.");
		return false;
	}

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (OutputPath.empty())
	{
		ProfilerCaptureJson::SetError(pOutError, "Profiler output path is empty.");
		return false;
	}

	try
	{
		auto Job = std::make_shared<FSaveJob>();
		Job->Result.OutputPath = std::move(OutputPath);
		// Capturing the snapshot in the worker also releases its large vectors
		// on that thread, rather than stalling the next main-thread Poll.
		m_Worker = thread(
			[Job, Captured = std::move(Snapshot), Context = std::move(Context)]()
			{
				Job->Result.Succeeded = ProfilerCaptureJson::SaveJsonSafely(
					Captured,
					Job->Result.OutputPath,
					&Job->Result.Error,
					&Job->Cancel,
					false,
					Context);
				OutputDebugStringA(
					Job->Result.Succeeded ? "[Profiler] JSON capture save completed.\n"
										  : "[Profiler] JSON capture save failed or was cancelled.\n");

				if (!Job->Result.Succeeded)
				{
					OutputDebugStringA(Job->Result.Error.c_str());
				}
			});
		m_Job = std::move(Job);
	}
	catch (const exception& Exception)
	{
		ProfilerCaptureJson::SetError(pOutError, "Cannot start profiler capture writer: " + string(Exception.what()));
		return false;
	}

	// 판단 2. pOutError의 참조를 얻은 경우에만 멤버 clear에 접근한다.
	if (nullptr != pOutError)
	{
		pOutError->clear();
	}

	return true;
}

bool_t CProfilerCaptureExporter::IsSaving() const noexcept
{
	// Includes a finished save until Poll consumes its result.
	return m_Worker.joinable();
}

bool_t CProfilerCaptureExporter::Poll(FProfilerCaptureSaveResult& OutResult)
{
	if (!m_Worker.joinable())
	{
		return false;
	}

	const DWORD WaitResult = WaitForSingleObject(m_Worker.native_handle(), 0);

	// 판단 1. 0시간 대기에서 시간 초과는 내보내기 실패가 아니라 워커가 아직 실행 중이라는 뜻이다. 메인 프레임을 막지 않고 다음 조회로 넘긴다.
	if (WAIT_TIMEOUT == WaitResult)
	{
		return false;
	}

	if (WAIT_OBJECT_0 != WaitResult)
	{
		const DWORD ExitCode = GetLastError();

		OutputDebugStringA("[Profiler] Capture writer completion wait failed.\n");

		if (!TerminateProcess(GetCurrentProcess(), ERROR_SUCCESS == ExitCode ? ERROR_INVALID_HANDLE : ExitCode))
		{
			std::terminate();
		}

		__assume(0);
	}

	m_Worker.join();
	OutResult = std::move(m_Job->Result);
	m_Job.reset();

	return true;
}

// (Base / L".." / L"ProfilerCaptures").lexically_normal() 경로를 조합해 호출 측이 사용할 파일 위치를 반환한다.
filesystem::path CProfilerCaptureIO::Get_CaptureDirectory()
{
	wchar_t ModulePath[32768]{};
	const DWORD Length = GetModuleFileNameW(nullptr, ModulePath, static_cast<DWORD>(size(ModulePath)));
	const filesystem::path Base =
		Length && Length < size(ModulePath) ? filesystem::path(ModulePath).parent_path() : filesystem::current_path();

	return (Base / L".." / L"ProfilerCaptures").lexically_normal();
}

// 호출 위치 · CProfilerTool::ComparisonMetricLabel(ProfilerTool.cpp)
// index 값이 ProfilerCaptureJson::CounterNames.size() 미만인 경우 ProfilerCaptureJson::CounterNames[index]를 선택하고 그 밖에는 "unknown"를 반환한다.
const char* CProfilerCaptureIO::Counter_Name(size_t index)
{
	return index < ProfilerCaptureJson::CounterNames.size() ? ProfilerCaptureJson::CounterNames[index] : "unknown";
}
NS_END
