#pragma once

#include "Client_Defines.h"
#include "Profiler.h"

NS_BEGIN(Client)

// 고정 컷신 측정 결과의 정의는 전용 헤더가 소유하고 저장 문맥은 불변 결과의 수명만 공유한다.
struct FProfilerCutsceneCapture;
struct MAP_COLOR_PROXY_PREPARATION_DIAGNOSTICS;

// ProfilerTool.cpp의 CProfilerTool::Render_CaptureFiles에서 DisplayName·StableId 값을 읽는다.
struct FProfilerCaptureFile final
{
	filesystem::path FileName;
	string DisplayName;
	string StableId;
	uint64_t SizeBytes = 0u;
	uint64_t LastWriteTicks = 0u;
	uint64_t FileIndex = 0u;
	uint32_t VolumeSerial = 0u;
};

// Observational main-thread values only. Gameplay and prediction retain ownership.
enum class EProfilerMovementKind : uint8_t
{
	Frame,
	Snapshot,
	Command
};
enum class EProfilerMovementFlags : uint32_t
{
	None = 0,
	PendingLocalPath = 1,
	PredictionActive = 2,
	Accepted = 4,
	Moving = 8,
	LocalPathCompleted = 16
};

// Character.cpp의 CCharacter::Apply_LocalMoveSnapshot에서 After·Authority 필드에 값을 기록한다.
// ProfilerCaptureIO.cpp의 CProfilerCaptureIO::Copy_MovementSamples에서 QpcTick 값을 읽는다.
struct FProfilerMovementSample final
{
	EProfilerMovementKind Kind = EProfilerMovementKind::Frame;
	uint64_t QpcTick = 0;     // Set by Record_MovementSample, in the existing profiler clock.
	uint64_t FrameNumber = 0; // Assigned from completed-frame scope bounds at export.
	uint32_t CharacterClass = 0, ServerTick = 0, Sequence = 0;
	uint32_t Flags = 0, Disposition = 0;
	float DeltaSeconds = 0.f, MotionSeconds = 0.f;
	array<float, 3> Before{}, After{}, Authority{}, Waypoint{};
};

// ProfilerCaptureIO.cpp의 CProfilerCaptureIO::Copy_MovementSamples에서 AcceptedSinceReset·Captured 필드에 값을 기록한다.
// ProfilerCaptureIO.cpp의 CProfilerCaptureIO::Copy_MovementSamples에서 FramesWithoutBounds·WindowBeginTick 값을 읽는다.
struct FProfilerMovementCoverage final
{
	bool Captured = false;
	bool WindowMayBeTruncated = false;
	uint64_t WindowBeginTick = 0, WindowEndTick = 0;
	uint64_t FirstRetainedTick = 0, LastRetainedTick = 0;
	uint64_t AcceptedSinceReset = 0, OverwrittenSinceReset = 0, RejectedSinceReset = 0;
	size_t FramesWithBounds = 0, FramesWithoutBounds = 0, OutsideSavedFrames = 0;
};

// Context is sampled at export on the main thread; it does not assert that every
// historical frame used the same camera, level, render settings, focus or window size.
// RenderingBenchmark.cpp의 CRenderingBenchmark::Sample_OptimizationContext에서 Adapter·BackgroundFpsLimit 필드에 값을 기록한다.
// RenderingBenchmark.cpp의 CRenderingBenchmark::Sample_OptimizationContext에서 BackgroundFpsLimit·ProcessForeground 값을 읽는다.
struct FProfilerCaptureContext final
{
	bool Valid = false;
	uint32_t LevelId = 0;
	array<float, 2> Viewport{};
	array<float, 4> CameraPosition{};
	array<float, 16> ViewMatrix{}, ProjectionMatrix{};
	bool ShadowEnabled = false, SSAOEnabled = false, BloomEnabled = false, FXAAEnabled = false;
	float ShadowWidth = 0.f, ShadowHeight = 0.f, ShadowStrength = 0.f;
	string Adapter;
	uint32_t DeviceCreationFlags = 0;
	bool ClientWindowForeground = false, ProcessForeground = false, WindowMinimized = false;
	// Same checkbox-resolved limits as CClientFrameLimiter::Wait_ForNextFrame; 0 means disabled.
	// Effective selects foreground/background by process ownership. It is not measured FPS
	// and excludes the separate minimized-frame message wait.
	int32_t ForegroundFpsLimit = 0, BackgroundFpsLimit = 0, EffectiveFpsLimit = 0;
	// Effective renderer values sampled at the same instant as camera/context.
	// String entries identify assets; neither map claims per-frame provenance.
	map<string, double> RenderingOptions;
	map<string, string> RenderingAssets;
	// Optional owned values copied before launching the existing save worker.
	FProfilerMovementCoverage MovementCoverage;
	vector<FProfilerMovementSample> MovementSamples;
	// 메인 스레드가 측정을 마친 뒤 완성한 불변 값이다. 기존 writer worker가 저장 완료까지 보유한다.
	shared_ptr<const FProfilerCutsceneCapture> CutsceneGeometry;
	// 현재 Level 로드 때 확정한 준비 결과다. 저장된 모든 과거 frame의 상태로 소급하지 않는다.
	shared_ptr<const MAP_COLOR_PROXY_PREPARATION_DIAGNOSTICS> LowGeometryPreparation;
};

// Comparison values are observations. Missing fields never become measured zero.
// FProfilerComparisonFrame가 Values의 키와 값 사이 대응을 보관할 때 사용하는 자료형이다.
struct FProfilerComparisonValue final
{
	double Value = 0.0;
	bool Available = false;
};
// FProfilerComparisonFrame가 MeshDraws의 원소로 보관한다. 한 원소에는 Pass, VertexCount 값이 함께 들어간다.
struct FProfilerComparisonMeshDraw final
{
	string Pass, Mesh;
	uint32_t VertexCount = 0, IndexCount = 0, Instances = 0, MaterialSlot = 0;
};
// ProfilerTool.cpp의 CProfilerTool::RenderMeshDraws에서 MeshDraws 값을 읽는다.
struct FProfilerComparisonFrame final
{
	uint64_t Number = 0;
	bool MemoryKnown = false;
	Engine::FProfilerMemoryStats Memory{};
	bool CpuScopesKnown = false, CpuSelfKnown = false, DetailKnown = false, Detailed = false;
	bool GpuComplete = false;
	bool GpuValid = false;
	Engine::EProfilerGpuFrameStatus GpuStatus = Engine::EProfilerGpuFrameStatus::Unsupported;
	map<string, FProfilerComparisonValue> Values;
	bool MeshDrawsKnown = false;
	uint64_t DroppedMeshDraws = 0;
	vector<FProfilerComparisonMeshDraw> MeshDraws;
};
// ProfilerTool.cpp의 CProfilerTool::Render_Comparison에서 Label 필드에 값을 기록한다.
// ProfilerTool.cpp의 CProfilerTool::Render_FrameChanges에서 Frames 값을 읽는다.
struct FProfilerComparisonCapture final
{
	string Label, Source;
	map<string, string> Conditions;
	vector<FProfilerComparisonFrame> Frames;
};
// ProfilerTool.cpp의 CProfilerTool::RefreshComparisonRows에서 Available·Value 값을 읽는다.
struct FProfilerComparisonMean final
{
	double Value = 0.0;
	size_t Samples = 0, Expected = 0;
	bool Available = false;
};

class CProfilerCaptureIO final
{
public:
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Save_Json
	static const char* Counter_Name(size_t Index);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Comparison (반환값을 staged에 저장)
	static FProfilerComparisonCapture Build_Comparison(
		const Engine::FProfilerCaptureSnapshot& Snapshot, const FProfilerCaptureContext& Context, string Label);
	// Bounded parser and file reader stage a complete replacement; failure preserves Out.
	static bool_t Parse_Comparison(string_view Bytes, FProfilerComparisonCapture& Out, string* Error = nullptr);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Comparison
	static bool_t Load_Comparison(
		const filesystem::path& Directory,
		const FProfilerCaptureFile& Selected,
		FProfilerComparisonCapture& Out,
		string* Error = nullptr);
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Comparison (반환값을 means에 저장)
	static map<string, FProfilerComparisonMean> Compare_Means(const FProfilerComparisonCapture& Capture);
	// Main-thread only. Disabled capture returns without QPC, allocation or I/O.
	// 대표 호출 위치 · Character.cpp의 CCharacter::Update_ProfiledPresentationFrame
	static void Record_MovementSample(const Engine::CProfiler* Profiler, FProfilerMovementSample Sample) noexcept;
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Begin_Capture
	static void Reset_MovementSamples() noexcept;
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Request_Save
	static void Copy_MovementSamples(
		const Engine::FProfilerCaptureSnapshot& Snapshot, FProfilerCaptureContext& Context);
	static constexpr size_t MAX_MOVEMENT_SAMPLES = 8192;
	static constexpr size_t MAX_COMPARISON_BYTES = 32u * 1024u * 1024u;

	// ProfilerCaptureJson::SaveJsonSafely에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Save_Json(
		const Engine::FProfilerCaptureSnapshot& Snapshot,
		const filesystem::path& OutputPath,
		string* pOutError = nullptr,
		const FProfilerCaptureContext& Context = {});

	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Comparison
	static filesystem::path Get_CaptureDirectory();
	static filesystem::path Make_DefaultPath(uint64_t iFrameNumber);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Request_Save
	static bool_t Validate_Name(string_view Name, string* pOutError = nullptr);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Request_Save
	static bool_t Make_NamedPath(
		string_view Name, uint64_t iFrameNumber, filesystem::path& OutPath, string* pOutError = nullptr);
	// Only immediate regular JSON children are listed/deleted. The selected
	// file identity and last observed content metadata must still match.
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Refresh_CaptureFiles
	static bool_t List_JsonFiles(
		const filesystem::path& Directory, vector<FProfilerCaptureFile>& OutFiles, string* pOutError = nullptr);
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_CaptureFiles
	static bool_t Delete_JsonFile(
		const filesystem::path& Directory, const FProfilerCaptureFile& Selected, string* pOutError = nullptr);

private:
	// Client 주 스레드만 이 원형 버퍼를 변경한다. 저장 스레드는 프레임에 복사된 표본만 받는다.
	// ProfilerCaptureIO.cpp의 CProfilerCaptureIO::Reset_MovementSamples에서 Accepted·Count 필드에 값을 기록한다.
	// ProfilerCaptureIO.cpp의 CProfilerCaptureIO::Copy_MovementSamples에서 Accepted·Count 값을 읽는다.
	struct FMovementRing final
	{
		array<FProfilerMovementSample, MAX_MOVEMENT_SAMPLES> Samples{};
		size_t Next = 0, Count = 0;
		uint64_t Accepted = 0, Overwritten = 0, Rejected = 0, LastOverwrittenTick = 0;
	};
	static FMovementRing s_MovementRing;
};

// ProfilerCaptureIO.cpp의 CProfilerCaptureExporter::BeginSave에서 OutputPath·Succeeded 필드에 값을 기록한다.
// RenderingBenchmark.cpp의 CRenderingBenchmark::Poll_RawEvidence에서 Error·Succeeded 값을 읽는다.
struct FProfilerCaptureSaveResult final
{
	bool_t Succeeded = false;
	filesystem::path OutputPath;
	string Error;
};

/* One immutable snapshot per save. The Tool owns this exporter across window
   close/open; Poll reports each completion once and never waits for file I/O. */
class CProfilerCaptureExporter final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CProfilerCaptureExporter& operator=(const CProfilerCaptureExporter&) = delete;
	// CProfilerCaptureExporter의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CProfilerCaptureExporter() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CProfilerCaptureExporter(const CProfilerCaptureExporter&) = delete;
	~CProfilerCaptureExporter();

	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Request_Save
	bool_t BeginSave(
		Engine::FProfilerCaptureSnapshot&& Snapshot,
		filesystem::path OutputPath,
		string* pOutError = nullptr,
		FProfilerCaptureContext Context = {});
	// 대표 호출 위치 · ProfilerTool.h의 CProfilerTool::Is_Saving
	// m_Worker.joinable에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t IsSaving() const noexcept;
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Update_SaveState
	bool_t Poll(FProfilerCaptureSaveResult& OutResult);

private:
	struct FSaveJob;
	shared_ptr<FSaveJob> m_Job;
	thread m_Worker;

};

NS_END
