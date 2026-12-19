#pragma once

#include "Engine_Defines.h"
#include <dxgi1_4.h>

NS_BEGIN(Engine)

enum class EProfilerCounter : uint16_t
{
	DrawCalls,
	InstancedDrawCalls,
	Instances,
	Indices,
	RenderSubmissionsPriority,
	RenderSubmissionsShadow,
	RenderSubmissionsNonBlend,
	RenderSubmissionsBlend,
	MapPlacements,
	MapVisibleInstances,
	MapBatchCount,
	MapFallbackObjects,
	TextureRequests,
	TexturePathHits,
	TextureContentHits,
	TextureUniqueSrvs,
	TextureEstimatedGpuBytes,
	NavigationQueries,
	NavigationExpandedNodes,
	NavigationQueryMicroseconds,
	NavigationPathCells,
	SceneColorCopies,
	SceneColorCopyBytes,
	ImGuiDrawLists,
	ImGuiVertices,
	ImGuiIndices,
	ImGuiDrawCommands,
	ImGuiDrawCalls,
	ImGuiCallbacks,
	ImGuiRenderWindows,
	ImGuiActiveWindows,
	ImGuiPlatformViewports,
	ImGuiVertexUploadBytes,
	ImGuiIndexUploadBytes,
	ImGuiConstantUploadBytes,
	ImGuiTextureUploadBytes,
	ImGuiBufferGrowths,
	ImGuiTextureCreates,
	ImGuiTextureUpdates,
	ImGuiDeviceObjectBuilds,
	ImGuiBufferMapFailures,
	PickingReadbacks,
	PickingReadbackBytes,
	IndirectDrawCalls,
	IndirectIndexUpperBound,
	ShadowCacheHits,
	ShadowCacheMisses,
	ShadowStaticCasters,
	ShadowDynamicCasters,
	MapCullingCandidates,
	MapCullingVisible,
	MapLod0Draws,
	MapLod1Draws,
	MapLod2Draws,
	MapLodSourceIndices,
	MapLodSubmittedIndices,
	LightRecords,
	LightDrawCalls,
	LightUploadBytes,
	MapLodAvailableDraws,
	LightCullingCandidates,
	LightCullingRejected,
	EffectBoundsCandidates,
	EffectBoundsCulled,
	EffectMarkerSamples,
	EffectMarkerHistoryRequests,
	EffectAmbientSuspended,
	EffectAmbientAdvanced,
	ImGuiPresentAttempts,
	ImGuiPresentBusy,
	ImGuiPresentFailures,
	ImGuiPresentOccluded,
	MapBatchVisibilityCacheHits,
	MapBatchVisibilityRebuilds,
	MapBatchEmptyRenders,
	MapBatchVisibleRenders,
	MapBatchBoundsRejected,
	MapBatchUploadBytes,
	NpcAuthoredHiddenUpdates,
	AmbientUnboundedUpdates,
	NpcCullingCandidates,
	NpcCulled,
	NpcDeferredPoseEvaluations,
	MeshDrawCalls,
	MeshInstances,
	MeshIndices,
	UniqueMeshes,
	DroppedMeshSamples,
	EffectAmbientClampedUpdates,
	// 이펙트별 생략된 표시 시간의 합이다. 실제 경과 시간이나 CPU 절약 시간이 아니다.
	EffectAmbientDiscardedMicroseconds,
	EffectAmbientFixedSteps,
	EffectAmbientMaxFixedSteps,
	// chunk 개수·byte는 현재 보유량, draw·index 수는 프레임 제출량이다.
	MapChunkCount,
	MapChunkNearDraws,
	MapChunkFarDraws,
	MapChunkSourceDraws,
	MapChunkSubmittedIndices,
	MapChunkOriginalIndices,
	MapChunkGpuBytes,
	MapChunkInvalidations,
	MapChunkEnabledCount,
	MapChunkHlodEnabledCount,
	MapIdenticalInstanceSourceDraws,
	MapIdenticalInstanceDraws,
	MapLightingBankSourceDraws,
	MapLightingBankDraws,
	MapOcclusionCandidates,
	MapOcclusionTested,
	MapOcclusionRejectedBatches,
	MapOcclusionSourceDraws,
	MapOcclusionRejectedIndices,
	MapOcclusionOccluders,
	MapOcclusionRasterizedTriangles,
	MapDistanceTestedInstances,
	MapDistanceRejectedInstances,
	MapDistanceRejectedIndices,
	MapOcclusionCacheHits,
	MapVisibilityPreparedBatches,
	MapVisibilityCpuJobs,
	MapVisibilityCallerJobs,
	MapVisibilityWorkerJobs,
	MapVisibilityAssistants,
	AnimationSampleRequests,
	AnimationSampleReuseHits,
	EffectParticleRootInverseRequests,
	EffectParticleRootInverseReuseHits,
	EffectParticleCallerJobs,
	EffectParticleWorkerJobs,
	EffectParticleAssistants,
	// 준비 보유량은 Level snapshot, 선택은 batch별 현재 프레임의 마지막 판정, draw는 실제 제출량이다.
	MapLowGeometryLeaseActive,
	MapLowGeometryUnsupportedBatches,
	MapLowGeometrySupportedBatches,
	MapLowGeometryPreparedBatches,
	MapLowGeometryPreparationRejectedBatches,
	MapLowGeometryPreparationFailedBatches,
	MapLowGeometryPreparationReportFailures,
	MapLowGeometryVisitedBatches,
	MapLowGeometryBindingDisabledBatches,
	MapLowGeometryNoCameraBatches,
	MapLowGeometryMeshLodDisabledBatches,
	MapLowGeometryEnvironmentReplacedBatches,
	MapLowGeometrySourceMaterialsDisabledBatches,
	MapLowGeometryDebugViewBatches,
	MapLowGeometryMapPbrBatches,
	MapLowGeometryBindingCollectionBatches,
	MapLowGeometryFrustumOverrideBatches,
	MapLowGeometryInvalidCameraBatches,
	MapLowGeometryTestedInstances,
	MapLowGeometryVisibilityRejectedInstances,
	MapLowGeometryDistanceRejectedInstances,
	MapLowGeometryDepthRejectedInstances,
	MapLowGeometryPixelRejectedInstances,
	MapLowGeometryFrustumRejectedInstances,
	MapLowGeometryCandidateInstances,
	MapLowGeometryPreflightFailedBatches,
	MapLowGeometrySelectedInstances,
	MapLowGeometryDrawCalls,
	MapLowGeometrySubmittedIndices,
	MapLowGeometryLateFailures,
	MapLowGeometryFallbackDrawCalls,
	MapLowGeometryFallbackIndices,
	Count
};

// 상세 raw 기록을 꺼도 주 스레드의 고정 작업 분류는 누적한다. 부모·자식이 겹치는 inclusive 시간이다.
enum class EProfilerWork : uint8_t
{
	MapBatchRender,
	MapBatchVisibility,
	MapBatchMaterial,
	MapBatchPass,
	MapBatchDraw,
	MapObjectRender,
	MapWaterRender,
	NpcUpdate,
	NpcLateUpdate,
	NpcRender,
	AmbientVisibility,
	AmbientAdvance,
	AmbientSubmit,
	// 발탄 맵 제출의 재질/패스/Draw와 instance 입력 검사를 raw scope 예산 없이 구분한다.
	// 부모 MapObjectRender/MapBatchDraw에 포함되는 시간이며 서로 더해 총 frame으로 쓰지 않는다.
	MapObjectShaderResources,
	MapObjectMaterial,
	MapObjectPass,
	MapObjectDraw,
	MeshInstanceValidate,
	MeshInstanceBind,
	MeshInstanceDraw,
	Count
};

// 작업 종류별 호출 수와 CPU 경과 밀리초를 합산해 프레임 집계에 담는다.
// 사용 위치 · Profiler.cpp의 CProfiler::End_Work가 CpuWork의 작업별 통계를 갱신하고 Get_LiveStats가 현재 통계를 수집한다.
struct FProfilerWorkStats final
{
	uint64_t Calls = 0;
	double CpuMs = 0.0;
};

// 주요 사용 위치 · Profiler.h의 CProfilerWorkScope::CProfilerWorkScope
// Begin_Work가 시작 tick·프레임·캡처 세대·객체 ID를 기록한다. End_Work가 현재 캡처와 대조해 다른 실행의 측정을 섞지 않는다.
struct FProfilerWorkToken final
{
	uint64_t BeginTick = 0;
	uint64_t FrameNumber = 0;
	uint64_t CaptureEpoch = 0;
	uint64_t InstanceId = 0;
};

// 주요 사용 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::SaveJsonImpl
// 종료된 CPU 구간의 이름 ID·스택 깊이·실행 스레드와 시간을 한 프레임 기록으로 보관해 중첩 구간을 재구성한다.
struct FProfilerScopeSample final
{
	uint32_t NameId = 0;
	uint32_t Depth = 0;
	/* scope를 실행한 Win32 thread ID다. worker scope는 종료된 프레임에 속한다. */
	uint32_t ThreadId = 0;
	uint64_t BeginTick = 0;
	uint64_t EndTick = 0;
};

/* GPU sample은 원래 제출 프레임에 속한다. Pending은 0ms가 아니며 GPU 수집 실패·미지원이어도 CPU 데이터는 유지한다. */
enum class EProfilerGpuFrameStatus : uint8_t
{
	Unsupported,
	Pending,
	Valid,
	Disjoint,
	Dropped,
	Error
};

/* 계측한 VIBuffer·CMesh의 CPU 제출량이다. index에는 instance를 반영하고 MeshInstances는 일반 mesh draw도 1로 센다. 최종 가시 geometry·외부 UI draw·간접 draw 상계와 구분한다. */
// 주요 사용 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::WriteDrawStats
struct FProfilerDrawStats final
{
	uint64_t DrawCalls = 0, InstancedDrawCalls = 0, Instances = 0, Indices = 0;
	uint64_t MeshDrawCalls = 0, MeshInstances = 0, MeshIndices = 0;
};

/* GPU 프레임 시작 기준 inclusive 구간이다. 중첩 scope는 겹치며 같은 NameId의 호출도 별도 sample로 보관한다. */
// 주요 사용 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::SaveJsonImpl
struct FProfilerGpuScopeSample final
{
	uint32_t NameId = 0;
	uint32_t Depth = 0;
	double BeginMs = 0.0;
	double EndMs = 0.0;
	double DurationMs = 0.0;
	double SelfMs = 0.0;
	FProfilerDrawStats Draw{};
	bool PipelineValid = false;
	uint64_t PSInvocations = 0, VSInvocations = 0;
	uint64_t IAVertices = 0, IAPrimitives = 0;
};

/* 주 스레드의 animation 계산과 같은 프레임의 성공한 모델 제출을 연결한다. NotSubmitted만으로 frustum 밖이라고 판단하지 않는다. */
// 주요 사용 위치 · Profiler.cpp의 CProfiler::End_Frame
struct FProfilerAnimationStats final
{
	uint64_t UpdateCalls = 0;
	uint64_t UpdatedModels = 0;
	uint64_t SubmittedUpdatedModels = 0;
	uint64_t NotSubmittedUpdatedModels = 0;
	uint64_t DroppedSamples = 0;
	double CpuMs = 0.0;
	double NotSubmittedCpuMs = 0.0;
};

// 주요 사용 위치 · Profiler.h의 CProfilerModelAnimationScope::CProfilerModelAnimationScope
// Begin_ModelAnimation이 현재 프레임과 시작 tick을 넘기고 End_ModelAnimation이 이 표본으로 애니메이션 CPU 비용을 합산한다.
struct FProfilerModelAnimationToken final
{
	uint64_t BeginTick = 0;
	uint64_t FrameNumber = 0;
};

// 보조 창 표시만 주 스레드에서 프레임별 상한 안에 수집한다.
// 주요 사용 위치 · RenderingBenchmark.cpp의 RawEvidenceBytes
struct FProfilerViewportPresent final
{
	uint32_t ViewportId = 0;
	float X = 0, Y = 0, Width = 0, Height = 0;
	double CpuMs = 0;
	uint32_t SyncInterval = 0, Flags = 0;
	int32_t Result = 0;
};

// 선택적 상세 제출 기록이다. 이름은 표시용이며 stable asset ID가 아니다. IndexCount는 instance당 값이고 draw별 GPU 시간은 없다.
// 주요 사용 위치 · RenderingBenchmark.cpp의 RawEvidenceBytes
struct FProfilerMeshDrawSample final
{
	uint32_t PassNameId = UINT32_MAX, MeshNameId = 0;
	uint32_t VertexCount = 0, IndexCount = 0, Instances = 0, MaterialSlot = 0;
};

// 낮은 빈도의 OS 관측값이며 할당자·자원별 사용량이 아니다. 각 유효 flag는 독립이고 unavailable을 측정된 0으로 표시하지 않는다.
// 주요 사용 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::WriteMemory
struct FProfilerMemorySegment final
{
	bool Valid = false;
	uint64_t CurrentUsageBytes = 0, BudgetBytes = 0;
};
// 주요 사용 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::ValidMemory
// 프로세스와 시스템 메모리 측정값의 유효성을 따로 보관한다. 화면에서 어느 프레임의 표본인지 SampleFrameNumber와 SampleTick으로 구별한다.
struct FProfilerMemoryStats final
{
	bool Sampled = false, ProcessValid = false, SystemValid = false;
	uint64_t SampleFrameNumber = 0, SampleTick = 0;
	// capture frame은 End 시각, LiveStats는 현재 QPC 시각을 기준으로 한다.
	double AgeMs = 0.0;
	uint32_t ProcessId = 0;
	uint64_t PrivateCommitBytes = 0, WorkingSetBytes = 0;
	// 운영체제가 프로세스 시작 이후 기록한 최고값이다. 캡처 구간을 바꿔도 이 값의 집계 기간은 그대로다.
	uint64_t PeakWorkingSetBytes = 0, PeakPrivateCommitBytes = 0;
	uint64_t SystemCommitBytes = 0, SystemCommitLimitBytes = 0, SystemAvailableBytes = 0;
	bool AdapterIdentityValid = false;
	uint32_t AdapterLuidLow = 0, AdapterNodeIndex = 0;
	int32_t AdapterLuidHigh = 0;
	// Local 메모리가 항상 전용 VRAM을 뜻하지는 않는다. UMA도 고려해야 한다.
	FProfilerMemorySegment Local{}, NonLocal{};
};

// 주요 사용 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::SaveJsonImpl
// 완료된 프레임 하나의 CPU·GPU 구간과 카운터·메모리 표본을 묶는다. 히스토리에 보관된 뒤 캡처 및 구간 통계의 공통 입력이 된다.
struct FProfilerFrame final
{
	uint64_t FrameNumber = 0;
	uint64_t FrameBeginTick = 0, FrameEndTick = 0;
	FProfilerMemoryStats Memory{};
	vector<FProfilerMeshDrawSample> MeshDraws;
	uint64_t DroppedMeshDraws = 0;
	// Interval은 이전 Begin~현재 Begin, Gap은 이전 End~현재 Begin이다. 첫 프레임을 제외하면 Interval=이전 CPU 시간+Gap이다.
	double PreviousCpuFrameMs = 0.0, FrameGapMs = 0.0;
	// 이 프레임에 귀속된 누락 완료 수다. 명시적으로 끈 상세 scope는 제외한다.
	uint64_t DroppedCpuScopes = 0;
	bool DetailedCpuScopes = false;
	double CpuFrameMs = 0.0;
	double FrameIntervalMs = 0.0;
	FProfilerAnimationStats Animation{};
	array<FProfilerWorkStats, static_cast<size_t>(EProfilerWork::Count)> CpuWork{};
	vector<FProfilerViewportPresent> ViewportPresents;
	uint32_t DroppedViewportPresents = 0;
	double GpuFrameMs = 0.0;
	bool GpuValid = false;
	uint32_t GpuLatencyFrames = 0;
	EProfilerGpuFrameStatus GpuStatus = EProfilerGpuFrameStatus::Unsupported;
	bool GpuScopesSupported = false;
	uint32_t DroppedGpuScopes = 0;
	vector<FProfilerGpuScopeSample> GpuScopes;
	array<uint64_t, static_cast<size_t>(EProfilerCounter::Count)> Counters{};
	vector<FProfilerScopeSample> CpuScopes;
	D3D11_QUERY_DATA_PIPELINE_STATISTICS Pipeline{};
};

// sample 복사 없이 최신 완료 frame의 export 범위를 설명한다. eviction은 Reset 이후 수이며 제외된 보유 frame은 별도로 저장할 수 있다.
// 주요 사용 위치 · Profiler.cpp의 CProfiler::Get_CaptureWindowLocked
struct FProfilerCaptureWindow final
{
	uint64_t RequestedFrames = 0;
	uint64_t RetainedFrames = 0;
	uint64_t SavedFrames = 0;
	uint64_t ExcludedRetainedFrames = 0;
	uint64_t EvictedFramesSinceReset = 0;
	uint64_t FirstRetainedFrameNumber = 0;
	uint64_t LastRetainedFrameNumber = 0;
	uint64_t FirstSavedFrameNumber = 0;
	uint64_t LastSavedFrameNumber = 0;
	double ExcludedMaxFrameIntervalMs = 0.0;
};

// 주요 사용 위치 · ProfilerCaptureIO.cpp의 ProfilerCaptureJson::WriteCaptureWindow
// Snapshot이 선택한 프레임들과 이름 테이블·캡처 범위를 복사한다. 이후 실시간 수집이 진행돼도 저장·조회는 이 사본을 사용한다.
struct FProfilerCaptureSnapshot final
{
	vector<string> ScopeNames;
	vector<FProfilerFrame> Frames;
	FProfilerCaptureWindow CaptureWindow{};
	uint64_t DroppedCpuScopes = 0;
	uint64_t DroppedGpuFrames = 0;
	uint64_t DroppedGpuScopes = 0;
	uint64_t DroppedModelAnimationSamples = 0;
	bool GpuQueriesSupported = false;
	bool GpuScopesSupported = false;
	uint32_t MainThreadId = 0;
	uint64_t TicksPerSecond = 0;
};

// 주요 사용 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Begin
// CPU 구간 누락·지연 GPU 프레임 등 누적 손실을 보관한다. Get_LiveStats가 현재 수집 품질을 확인할 수 있게 복사해 돌려준다.
struct FProfilerLiveStats final
{
	uint64_t TotalDroppedCpuScopes = 0;
	uint64_t TotalDroppedGpuFrames = 0;
	uint64_t TotalDroppedGpuScopes = 0;
	uint64_t TotalDroppedModelAnimationSamples = 0;
	uint64_t DroppedCpuScopes = 0;
	bool DetailedCpuScopes = false;
	uint64_t FrameNumber = 0;
	double CpuFrameMs = 0.0;
	double FrameIntervalMs = 0.0;
	uint64_t FrameBeginTick = 0, FrameEndTick = 0;
	FProfilerMemoryStats Memory{};
	double PreviousCpuFrameMs = 0.0, FrameGapMs = 0.0;
	FProfilerAnimationStats Animation{};
	array<FProfilerWorkStats, static_cast<size_t>(EProfilerWork::Count)> CpuWork{};
	array<uint64_t, static_cast<size_t>(EProfilerCounter::Count)> Counters{};

	EProfilerGpuFrameStatus LatestFrameGpuStatus = EProfilerGpuFrameStatus::Unsupported;
	uint64_t GpuFrameNumber = 0;
	double GpuFrameMs = 0.0;
	bool GpuValid = false;
	uint32_t GpuLatencyFrames = 0;
	bool GpuScopesSupported = false;
	uint32_t DroppedGpuScopes = 0;
	vector<FProfilerGpuScopeSample> GpuScopes;
	D3D11_QUERY_DATA_PIPELINE_STATISTICS Pipeline{};
};

// Capture ON/OFF와 독립인 완료 프레임 계측이다. Vertex는 전체 GPU VS 실행 수로
// TK/UI도 포함한다. Index는 계측된 Engine direct/indirect 제출의 index 참조 수다.
// 두 값은 unique vertex나 최종 보이는 픽셀 수가 아니며, 유효성은 각각 판단한다.
// 주요 사용 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Culling
struct FProfilerGeometryStats final
{
	uint64_t FrameNumber = 0, CurrentFrameNumber = 0, CaptureFrameNumber = 0;
	uint64_t VSInvocations = 0, DirectIndices = 0, IndirectIndices = 0, TotalIndices = 0;
	uint64_t IndirectDrawCalls = 0, DroppedFrames = 0;
	uint32_t LatencyFrames = 0;
	bool VertexValid = false, IndexValid = false, Pending = false;
};

// BufferOrdinal은 이 geometry frame 안에서만 유효하다. 주소는 저장/출력하지 않는다.
// 같은 args offset을 여러 번 제출했으면 DrawCount가 그 횟수다.
// 주요 사용 위치 · ProfilerCaptureIO_Cutscene.inl의 WriteCutsceneDraws
struct FProfilerIndirectArgument final
{
	uint32_t BufferOrdinal = 0, ArgsByteOffset = 0;
	uint32_t IndexCount = 0, InstanceCount = 0, DrawCount = 0;
};

/* 임계 시간 이상인 완료 scope를 작은 별도 ring에 보관해 원래 frame이 history에서 사라져도 긴 작업을 조회한다. */
// 주요 사용 위치 · Profiler.cpp의 CProfiler::End_Scope
struct FProfilerLongOperation final
{
	uint64_t Sequence = 0;
	uint64_t FrameNumber = 0;
	uint32_t NameId = 0;
	uint32_t ThreadId = 0;
	double DurationMs = 0.0;
};

/* 선택한 history 구간의 이름·thread 쌍별 합이다. self 시간은 같은 thread의 내부 scope를 뺀다. */
// 주요 사용 위치 · Profiler.cpp의 CProfiler::Get_ScopeAggregates
struct FProfilerScopeAggregate final
{
	uint32_t NameId = 0;
	uint32_t ThreadId = 0;
	uint64_t Calls = 0;
	double InclusiveMs = 0.0;
	double SelfMs = 0.0;
	// 선택 구간에 누락 scope가 하나라도 있으면 self 시간 귀속이 완전하지 않다.
	bool SelfComplete = true;
	double MaxMs = 0.0;
};

// 주요 사용 위치 · Profiler.cpp의 CProfiler::Get_GpuScopeAggregates
// GPU 구간 이름별 호출 수와 포함·자체 시간, 프레임 최댓값을 모아 선택한 히스토리 구간의 결과로 반환한다.
struct FProfilerGpuScopeAggregate final
{
	uint32_t NameId = 0;
	uint64_t Calls = 0;
	double InclusiveMs = 0.0;
	double SelfMs = 0.0;
	double MaxFrameMs = 0.0;
	double P95FrameMs = 0.0;
	double SelfMaxFrameMs = 0.0, SelfP95FrameMs = 0.0;
	FProfilerDrawStats Draw{};
	uint64_t PipelineSamples = 0, PSInvocations = 0, VSInvocations = 0;
	uint64_t IAVertices = 0, IAPrimitives = 0;
};

// CPU 구간·GPU query·그리기 통계를 프레임 기록으로 모아 조회와 저장용 snapshot을 제공한다.
// CPU worker의 완료 구간은 잠금으로 모으고, immediate-context GPU 계측은 초기화한 주 스레드가 수행한다.
class ENGINE_DLL CProfiler final
{
public:
	static constexpr uint32_t GPU_QUERY_RING_SIZE = 8;
	static constexpr uint32_t GPU_READ_LATENCY = 4;
	static constexpr uint32_t MAX_GPU_SCOPES_PER_FRAME = 128;
	static constexpr uint32_t MAX_GPU_PIPELINE_SCOPES_PER_FRAME = 8;
	static constexpr size_t MAX_ANIMATION_MODELS_PER_FRAME = 16384;
	static constexpr size_t MAX_UNIQUE_MESHES_PER_FRAME = 16384;
	static constexpr size_t MAX_MESH_DRAWS_PER_FRAME = 512;
	static constexpr size_t MAX_HISTORY_FRAMES = 1200;
	static constexpr size_t MAX_LONG_OPERATIONS = 256;
	static constexpr double LONG_OPERATION_THRESHOLD_MS = 8.0;

public:
	CProfiler();
	~CProfiler();
	// 측정 구간을 연 객체와 프레임 결과를 회수하는 객체가 같은 프로파일러 상태를 사용한다.
	CProfiler(const CProfiler&) = delete;
	CProfiler& operator=(const CProfiler&) = delete;

public:
	void Begin_Frame();
	void End_Frame();

	void Set_Enabled(bool enabled) noexcept;
	bool Is_Enabled() const noexcept;

	// UI가 요청한 상세 측정 설정은 다음 프레임 경계에서 적용한다.
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_CaptureControls
	void Set_DetailedScopesEnabled(bool enabled) noexcept;
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_CaptureControls
	// 설정 UI 등이 사용자가 요청한 상세 CPU 계측 상태를 읽는다. 요청은 프레임에 실제 적용된 상태와 따로 보관한다.
	bool Is_DetailedScopesEnabled() const noexcept
	{
		return m_RequestedDetailedScopes.load(std::memory_order_relaxed);
	}
	// 대표 호출 위치 · Profiler.h의 CProfilerDetailScope::CProfilerDetailScope
	// 현재 프레임 수집기에 실제로 적용된 상세 계측 플래그를 읽어 CProfilerDetailScope 생성 여부를 정한다.
	bool Is_CollectingDetailedScopes() const noexcept
	{
		return m_DetailedScopes.load(std::memory_order_relaxed);
	}

	void Reset_History();

	/* 중첩을 thread별로 추적하며 main frame 밖에서도 호출할 수 있다. token의 시작·종료는 같은 thread에서 수행해야 한다. */
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh
	uint32_t Register_ScopeName(string_view name);
	uint32_t Begin_Scope(string_view name);
	void End_Scope(uint32_t token) noexcept;

	/* immediate-context 주 스레드 전용이다. 비활성·미지원·초과 시 UINT32_MAX이며 이 경로는 query 생성·GPU 대기를 하지 않는다. */
	uint32_t Begin_GpuScope(string_view name, bool collectPipeline = false);
	void End_GpuScope(uint32_t token) noexcept;

	// 주 스레드 전용이며 raw sample·이름·잠금·할당을 사용하지 않는다.
	FProfilerWorkToken Begin_Work(EProfilerWork work) const noexcept;
	void End_Work(EProfilerWork work, FProfilerWorkToken token) noexcept;
	static const char* Get_WorkName(EProfilerWork work) noexcept;

	FProfilerModelAnimationToken Begin_ModelAnimation() const noexcept;
	void End_ModelAnimation(const void* model, FProfilerModelAnimationToken token);
	void Record_ModelSubmitted(const void* model);
	// 주 스레드 CMesh draw에서만 기록한다. pointer는 export하지 않는 임시 중복 key이며 여러 복제본이 공유한 geometry는 한 번 센다.
	// 대표 호출 위치 · Mesh.cpp의 CMesh::Render
	void Record_MeshSubmitted(
		const void* mesh,
		uint32_t indexCount,
		uint32_t instances = 1,
		string_view meshName = {},
		uint32_t vertexCount = 0,
		uint32_t materialSlot = 0);
	void Record_ViewportPresent(const FProfilerViewportPresent& sample);

	void Add_Counter(EProfilerCounter counter, uint64_t value = 1) noexcept;
	void Set_Counter(EProfilerCounter counter, uint64_t value) noexcept;

	FProfilerCaptureSnapshot Snapshot(size_t frameWindow = MAX_HISTORY_FRAMES) const;
	FProfilerCaptureWindow Get_CaptureWindow(size_t frameWindow) const;
	bool Get_LiveStats(FProfilerLiveStats& outStats) const;
	// 모두 immediate-context main thread용이다. 조회는 GPU 작업/대기를 만들지 않는다.
	uint64_t Get_GeometryFrameNumber() const noexcept;
	bool Get_GeometryStats(FProfilerGeometryStats& output) const noexcept;
	bool Get_GeometryStatsForFrame(uint64_t frameNumber, FProfilerGeometryStats& output) const noexcept;
	void Request_GeometryDetailForCurrentFrame() noexcept;
	bool Get_GeometryIndirectArguments(uint64_t frameNumber, vector<FProfilerIndirectArgument>& output) const;
	uint32_t Get_GeometryIndirectBufferOrdinal(ID3D11Buffer* arguments) const noexcept;
	// CMesh가 성공한 indirect 제출 뒤 호출한다. args는 End_Frame까지 불변이어야 한다.
	void Record_GeometryIndirectDraw(ID3D11Buffer* arguments, uint32_t argsByteOffset) noexcept;
	// 보유한 최대 maxFrames에서 중복 없는 메모리 조회 시도만 오래된 순서로 복사한다. 현재 tick으로 AgeMs를 구하며 OS를 재조회하지 않는다.
	void Get_MemorySamples(size_t maxFrames, vector<FProfilerMemoryStats>& outSamples) const;

	// 대표 호출 위치 · ProfilerCaptureIO.cpp의 CProfilerCaptureIO::Record_MovementSample
	// 프로파일러가 기록한 메인 스레드 식별자를 돌려줘 호출 스레드와 비교할 수 있게 한다.
	uint32_t Get_MainThreadId() const noexcept
	{
		return m_MainThreadId;
	}
	double Ticks_ToMs(uint64_t ticks) const noexcept;
	size_t Get_HistoryFrameCount() const;
	void Get_ScopeNames(vector<string>& outNames) const;
	/* 최근 frameWindow history를 집계해 inclusive 시간 내림차순으로 반환한다. */
	void Get_ScopeAggregates(size_t frameWindow, vector<FProfilerScopeAggregate>& outAggregates) const;
	/* 미완료 GPU frame은 제외한다. 같은 이름 호출은 프레임별로 합치고 없는 pass는 유효 frame의 0으로 max·p95에 포함한다. */
	void Get_GpuScopeAggregates(
		size_t frameWindow,
		vector<FProfilerGpuScopeAggregate>& outAggregates,
		size_t& outValidFrames,
		size_t& outPartialFrames) const;
	void Get_WindowFrameStats(
		size_t frameWindow,
		double& outCpuAvgMs,
		double& outCpuMaxMs,
		double& outGpuAvgMs,
		double& outGpuMaxMs,
		size_t& outFrames,
		size_t* outGpuValidFrames = nullptr) const;
	void Get_LongOperations(vector<FProfilerLongOperation>& outOperations) const;
	void Clear_LongOperations();

private:
	// 주요 사용 위치 · Profiler.cpp의 CProfiler::Begin_GpuScope
	// GPU 구간의 시작·종료 timestamp 질의와 토큰을 한 슬롯에 보관한다. GPU 완료 뒤 두 타임스탬프 차이를 구간 시간으로 환산한다.
	struct FGpuScopeQuery final
	{
		ComPtr<ID3D11Query> Begin;
		ComPtr<ID3D11Query> End;
		uint32_t Token = UINT32_MAX;
		uint32_t PipelineIndex = UINT32_MAX;
		uint32_t NameId = 0;
		uint32_t Depth = 0;
		bool Ended = false;
		FProfilerDrawStats DrawBegin{}, Draw{};
	};

	// 주요 사용 위치 · Profiler.cpp의 CProfiler::Begin_GpuScope
	// 아직 읽지 않은 GPU 프레임의 disjoint·시작/종료 질의와 구간 질의를 묶는다. 결과가 준비될 때까지 Resolve_GpuFrames에서 슬롯을 추적한다.
	struct FGpuQuerySlot final
	{
		ComPtr<ID3D11Query> Disjoint;
		ComPtr<ID3D11Query> TimestampBegin;
		ComPtr<ID3D11Query> TimestampEnd;
		ComPtr<ID3D11Query> Pipeline;
		uint64_t FrameNumber = 0;
		uint64_t SubmittedPollFrame = 0;
		bool Pending = false;
		bool FrameEnded = false;
		uint32_t ScopeCount = 0;
		uint32_t PipelineScopeCount = 0;
		array<ComPtr<ID3D11Query>, MAX_GPU_PIPELINE_SCOPES_PER_FRAME> PassPipelines{};
		uint32_t OpenScopeCount = 0;
		array<uint32_t, MAX_GPU_SCOPES_PER_FRAME> OpenScopes{};
		array<FGpuScopeQuery, MAX_GPU_SCOPES_PER_FRAME> Scopes{};
	};

private:
	uint64_t Query_Tick() const noexcept;
	uint32_t Intern_Name(string_view name);
	bool Create_GpuQueries();
	void Begin_GpuFrame(uint64_t frameNumber);
	void End_GpuFrame(uint64_t frameNumber);
	void Resolve_GpuFrames(uint64_t currentPollFrame);
	void Commit_CurrentFrame();
	// 호출자가 m_Mutex를 잡은 상태에서 측정 범위와 복사할 프레임을 함께 읽어 두 값이 일치하게 한다.
	FProfilerCaptureWindow Get_CaptureWindowLocked(size_t frameWindow) const;
	FProfilerDrawStats Read_DrawCounters() const noexcept;
	void Sample_Memory(uint64_t tick);
	void Initialize_Geometry();
	void Begin_GeometryFrame() noexcept;
	void End_GeometryFrame() noexcept;
	void Resolve_GeometryFrames() noexcept;
	void Add_GeometryDirectIndices(uint64_t count) noexcept;

private:
	// 같은 메모리 주소에 다른 프로파일러가 생성되어도 인스턴스 ID로 기존 객체와 구별한다.
	const uint64_t m_InstanceId;
	struct FGeometryState;
	unique_ptr<FGeometryState> m_Geometry;
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	ComPtr<IDXGIAdapter3> m_pMemoryAdapter;
	bool m_MemoryAdapterIdentityValid = false;
	LUID m_MemoryAdapterLuid{};
	uint64_t m_LastMemoryPollTick = 0;
	FProfilerMemoryStats m_MemorySample{};
	LARGE_INTEGER m_Frequency{};
	// UI 요청은 Begin_Frame에서 받아 capture가 프레임 중간에 시작되지 않게 한다.
	atomic_bool m_Enabled = false;
	atomic_bool m_Collecting = false;
	atomic_bool m_ResetRequested = false;
	std::atomic_uint64_t m_CaptureEpoch = 0;
	atomic_bool m_RequestedDetailedScopes = false;
	atomic_bool m_DetailedScopes = false;
	uint64_t m_FrameNumber = 0;
	uint64_t m_PollFrameNumber = 0;
	uint64_t m_FrameBeginTick = 0;
	uint64_t m_PreviousFrameBeginTick = 0;
	uint64_t m_PreviousFrameEndTick = 0;
	FProfilerFrame m_CurrentFrame{};
	array<std::atomic_uint64_t, static_cast<size_t>(EProfilerCounter::Count)> m_AtomicCounters{};
	array<FGpuQuerySlot, GPU_QUERY_RING_SIZE> m_GpuSlots{};
	bool m_GpuQueriesAvailable = false;
	bool m_GpuScopeQueriesAvailable = false;
	bool m_GpuPipelineQueriesAvailable = false;
	uint32_t m_ActiveGpuSlot = UINT32_MAX;
	uint32_t m_NextGpuScopeToken = 0;
	atomic_bool m_FrameActive = false;
	uint32_t m_MainThreadId = 0;
	mutable mutex m_Mutex;
	/* 직전 End_Frame 이후 모든 스레드에서 측정을 마친 구간을 모은다. */
	vector<FProfilerScopeSample> m_PendingScopes;
	deque<FProfilerLongOperation> m_LongOperations;
	uint64_t m_LongOperationSequence = 0;
	uint64_t m_SharedFrameNumber = 0;
	deque<FProfilerFrame> m_History;
	uint64_t m_EvictedHistoryFrames = 0;
	vector<string> m_ScopeNames;
	unordered_map<string, uint32_t> m_ScopeNameLookup;
	uint64_t m_DroppedCpuScopes = 0;
	uint64_t m_PendingDroppedCpuScopes = 0;
	uint64_t m_DroppedGpuFrames = 0;
	uint64_t m_DroppedGpuScopes = 0;
	uint64_t m_DroppedModelAnimationSamples = 0;
	// 주요 사용 위치 · Profiler.cpp의 CProfiler::End_ModelAnimation
	// 식별한 모델 애니메이션 작업의 CPU 경과 시간과 호출 수를 합산해 프레임별 모델 통계에 반영한다.
	struct FModelAnimationWork final
	{
		uint64_t Calls = 0;
		double CpuMs = 0.0;
	};
	unordered_map<const void*, FModelAnimationWork> m_ModelAnimationWork;
	unordered_set<const void*> m_SubmittedModels;
	// 고정 table로 프레임마다 mesh별 node를 할당하지 않는다.
	array<const void*, MAX_UNIQUE_MESHES_PER_FRAME * 2> m_SubmittedMeshKeys{};
	size_t m_SubmittedMeshCount = 0;

public:
	HRESULT Initialize(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	static unique_ptr<CProfiler> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
};

class ENGINE_DLL CProfilerScope final
{
public:
	CProfilerScope& operator=(const CProfilerScope&) = delete;

private:
	CProfiler* m_pProfiler = nullptr;
	uint32_t m_Token = UINT32_MAX;

public:
	// CPU 계측 블록 진입 시 이름을 Begin_Scope에 넘겨 종료 토큰을 보관한다. 프로파일러가 없으면 무효 토큰을 보관한다.
	// 호출 위치 · 프로파일러 복구표의 계측 블록에서 CProfilerScope 지역 객체를 선언하면 블록 진입이 이 생성자를 실행한다. 자동 계측 선언은 기본 상태에서 주석으로 보관한다.
	CProfilerScope(CProfiler* profiler, string_view name)
		: m_pProfiler(profiler), m_Token(profiler != nullptr ? profiler->Begin_Scope(name) : UINT32_MAX)
	{
	}
	CProfilerScope(const CProfilerScope&) = delete;
	// CPU 계측 블록 종료 시 시작에 성공한 토큰만 End_Scope로 돌려주어 같은 구간의 시간을 닫는다.
	// 호출 위치 · 프로파일러 복구표의 계측 블록에서 CProfilerScope 지역 객체를 선언하면 블록을 벗어나는 C++ 소멸 경로가 이 구간을 닫는다.
	~CProfilerScope()
	{
		if (m_pProfiler != nullptr && m_Token != UINT32_MAX)
		{
			m_pProfiler->End_Scope(m_Token);
		}
	}
};

// 빈번한 draw별 CPU 계측만 선택적으로 켠다. pass 시간·counter는 계속 제공한다.
class CProfilerDetailScope final
{
public:
	CProfilerDetailScope& operator=(const CProfilerDetailScope&) = delete;

private:
	CProfilerScope m_Scope;

public:
	// 현재 프레임에서 상세 계측을 수집할 때만 내부 CPU 측정 구간에 프로파일러를 연결한다.
	// 호출 위치 · 프로파일러 복구표의 계측 블록에서 CProfilerDetailScope 지역 객체를 선언하면 블록 진입이 이 생성자를 실행한다. 자동 계측 선언은 기본 상태에서 주석으로 보관한다.
	CProfilerDetailScope(CProfiler* profiler, string_view name)
		: m_Scope(profiler && profiler->Is_CollectingDetailedScopes() ? profiler : nullptr, name)
	{
	}
	CProfilerDetailScope(const CProfilerDetailScope&) = delete;
};

class CProfilerWorkScope final
{
public:
	CProfilerWorkScope& operator=(const CProfilerWorkScope&) = delete;

private:
	CProfiler* m_pProfiler = nullptr;
	EProfilerWork m_Work = EProfilerWork::Count;
	FProfilerWorkToken m_Token{};

public:
	// 작업 계측 블록에서 EProfilerWork 분류와 시작 토큰을 함께 보관해 종료 시간을 같은 작업에 합산할 수 있게 한다.
	// 호출 위치 · 프로파일러 복구표의 계측 블록에서 CProfilerWorkScope 지역 객체를 선언하면 블록 진입이 이 생성자를 실행한다. 자동 계측 선언은 기본 상태에서 주석으로 보관한다.
	CProfilerWorkScope(CProfiler* profiler, EProfilerWork work) noexcept
		: m_pProfiler(profiler), m_Work(work), m_Token(profiler ? profiler->Begin_Work(work) : FProfilerWorkToken{})
	{
	}
	CProfilerWorkScope(const CProfilerWorkScope&) = delete;
	// 시작 틱이 유효할 때만 저장된 작업 분류와 토큰을 End_Work에 전달한다.
	// 호출 위치 · 프로파일러 복구표의 계측 블록에서 CProfilerWorkScope 지역 객체를 선언하면 블록을 벗어나는 C++ 소멸 경로가 이 구간을 닫는다.
	~CProfilerWorkScope()
	{
		if (m_pProfiler && m_Token.BeginTick != 0)
		{
			m_pProfiler->End_Work(m_Work, m_Token);
		}
	}
};

class ENGINE_DLL CProfilerGpuScope final
{
public:
	CProfilerGpuScope& operator=(const CProfilerGpuScope&) = delete;

private:
	CProfiler* m_pProfiler = nullptr;
	uint32_t m_Token = UINT32_MAX;

public:
	// GPU 계측 구간을 이름으로 열고 종료 토큰을 보관한다. collectPipeline은 파이프라인 통계 수집 요청도 함께 전달한다.
	// 호출 위치 · 프로파일러 복구표의 계측 블록에서 CProfilerGpuScope 지역 객체를 선언하면 블록 진입이 이 생성자를 실행한다. 자동 계측 선언은 기본 상태에서 주석으로 보관한다.
	CProfilerGpuScope(CProfiler* profiler, string_view name, bool collectPipeline = false)
		: m_pProfiler(profiler),
		  m_Token(profiler != nullptr ? profiler->Begin_GpuScope(name, collectPipeline) : UINT32_MAX)
	{
	}
	CProfilerGpuScope(const CProfilerGpuScope&) = delete;
	// GPU 구간 블록을 빠져나가면 유효한 시작 토큰에만 대응하는 End_GpuScope를 제출한다.
	// 호출 위치 · 프로파일러 복구표의 계측 블록에서 CProfilerGpuScope 지역 객체를 선언하면 블록을 벗어나는 C++ 소멸 경로가 이 구간을 닫는다.
	~CProfilerGpuScope()
	{
		if (m_pProfiler != nullptr && m_Token != UINT32_MAX)
		{
			m_pProfiler->End_GpuScope(m_Token);
		}
	}
};

class ENGINE_DLL CProfilerModelAnimationScope final
{
public:
	CProfilerModelAnimationScope& operator=(const CProfilerModelAnimationScope&) = delete;

private:
	CProfiler* m_pProfiler = nullptr;
	const void* m_Model = nullptr;
	FProfilerModelAnimationToken m_Token{};

public:
	// 모델 애니메이션 계측 블록이 시작되면 모델 식별용 주소와 시작 토큰을 보관한다.
	// 호출 위치 · 프로파일러 복구표의 계측 블록에서 CProfilerModelAnimationScope 지역 객체를 선언하면 블록 진입이 이 생성자를 실행한다. 자동 계측 선언은 기본 상태에서 주석으로 보관한다.
	CProfilerModelAnimationScope(CProfiler* profiler, const void* model)
		: m_pProfiler(profiler), m_Model(model),
		  m_Token(profiler != nullptr ? profiler->Begin_ModelAnimation() : FProfilerModelAnimationToken{})
	{
	}
	CProfilerModelAnimationScope(const CProfilerModelAnimationScope&) = delete;
	// 시작 틱이 있으면 저장한 모델 식별자에 대해 End_ModelAnimation을 호출해 해당 모델의 시간을 합산한다.
	// 호출 위치 · 프로파일러 복구표의 계측 블록에서 CProfilerModelAnimationScope 지역 객체를 선언하면 블록을 벗어나는 C++ 소멸 경로가 이 구간을 닫는다.
	~CProfilerModelAnimationScope()
	{
		if (m_pProfiler != nullptr && m_Token.BeginTick != 0)
		{
			m_pProfiler->End_ModelAnimation(m_Model, m_Token);
		}
	}
};

NS_END
