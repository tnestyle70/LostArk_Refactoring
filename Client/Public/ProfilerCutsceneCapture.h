#pragma once

#include "Client_StdDefines.h"
#include "Profiler.h"
#include "MapGeometryDiagnostics.h"

NS_BEGIN(Client)

// world render 직전의 정책을 값으로 보관한다. GPU 회수가 늦어져도 다음 F1 요청이나
// Level 상태로 이 값을 덮지 않는다. Effective는 적격 mesh에 적용할 정책이며 실제
// 모든 mesh의 축약 성공을 뜻하지 않는다. 개별 제출 결과는 같은 sample의 Map이 소유한다.
struct FProfilerCutsceneComparisonState final
{
	// 연속 render 경계의 정책이 같을 때만 이전 구간의 frameIntervalMs를 귀속한다.
	bool operator==(const FProfilerCutsceneComparisonState&) const = default;
	uint64_t Generation = 0;
	bool LowPolyRequested = false, LowPolyApplied = false, MeshLodEnabled = false;
	bool LowPolyEffective = false, Paused = false;
	uint32_t LodPreviewRequested = 0u, LodPreviewApplied = 0u;
	bool SnapshotExcluded = false;
	uint32_t CastleGeometryRequested = 0u, CastleGeometryApplied = 0u;
	bool CastleGeometryActive = false;
	uint32_t CastleTargets = 0u, CastlePreparedProxy = 0u, CastleUnavailableProxy = 0u;
	uint32_t CastleSelectedProxy = 0u, CastleHidden = 0u;
	uint64_t CastleGeometryRevision = 0u;
	// 병행 허용 요청/적용과 기존 정책을 구분한다. 실제 HLOD 제출 성공을 나타내는 flag가 아니다.
	bool HlodWithLowPolyRequested = false, HlodWithLowPolyApplied = false;
	bool ChunkPolicyEnabled = false, ChunkHlodEnabled = false;
	// 거리 숨김도 draw 직전 요청/적용 조건을 고정한다. 지연 GPU 결과에 다음 프레임 설정을 섞지 않는다.
	bool DistanceCullRequested = false, DistanceCullActive = false, DistanceCullPerPlacement = false;
	uint32_t DistanceCullScopeRequested = 0u;
	uint32_t DistanceCullTargets = 0u, DistanceCullHidden = 0u, DistanceCullSkipped = 0u;
	uint64_t DistanceCullVisibilityRevision = 0u;
	float DistanceCullHideRequested = 0.f, DistanceCullRevealRequested = 0.f;
	float DistanceCullHideApplied = 0.f, DistanceCullRevealApplied = 0.f;
};

// ProfilerTool이 메인 스레드에서 완성하고 기존 exporter에 불변 소유권으로 넘긴다.
// 예약 tick은 관측 주기다. 늦은 프레임에서 가짜 중간 pose를 재생하거나 보간하지 않는다.
// ProfilerCaptureIO_Cutscene.inl의 WriteCutsceneDraws에서 IndirectArguments·Map 값을 읽는다.
struct FProfilerCutsceneSample final
{
	uint64_t GeometryFrame = 0, Tick = 0, SkippedTicks = 0;
	double ScheduledWallMs = 0, ObservedWallMs = 0, CueSeconds = 0;
	double FrameIntervalMs = 0, CollectionCpuMs = 0;
	bool GeometryResolved = false;
	FProfilerCutsceneComparisonState Comparison{};
	// 첫 경계와 모드/카메라 전환을 가로지른 시간은 새 모드의 FPS 표본으로 쓰지 않는다.
	bool FrameIntervalModeStable = false;
	Engine::FProfilerGeometryStats Geometry{};
	vector<Engine::FProfilerIndirectArgument> IndirectArguments;
	MAP_GEOMETRY_DIAGNOSTIC_SNAPSHOT Map;
};

// ProfilerCaptureIO_Cutscene.inl의 WriteCutsceneGeometry에서 Samples 값을 읽는다.
struct FProfilerCutsceneCapture final
{
	int IntervalMs = 100;
	float MinimumDistance = 0.f, MaximumDistance = 250.f;
	double CueDurationSeconds = 0, ElapsedWallMs = 0;
	bool StartedMidCue = false;
	uint64_t SourceRows = 0, SkippedTicks = 0;
	string StopReason;
	vector<FProfilerCutsceneSample> Samples;
};
NS_END
