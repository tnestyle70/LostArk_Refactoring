#pragma once

#include "Client_Defines.h"
#include "Profiler.h"
#include "Engine_RenderTypes.h"
#include "RenderingProfileService.h"
#include "ProfilerCaptureIO.h"
#include <future>

NS_BEGIN(Client)

class CRenderingProfileService;

// RenderingBenchmark.cpp의 CRenderingBenchmark::Finalize에서 name·validFrames 필드에 값을 기록한다.
// RenderingBenchmark.cpp의 CRenderingBenchmark::Finalize에서 drawCalls·inclusiveMs 값을 읽는다.
struct RENDERING_BENCHMARK_PASS final
{
	string name;
	uint32_t validFrames = 0;
	double inclusiveMs = 0, selfMs = 0, drawCalls = 0, indices = 0;
};

// RenderingBenchmark.cpp의 CRenderingBenchmark::Finalize에서 actualConditionFields·appliedValues 필드에 값을 기록한다.
// RenderingBenchmark.cpp의 CRenderingBenchmark::Finalize에서 counterTotals·cpuPasses 값을 읽는다.
struct RENDERING_BENCHMARK_RUN final
{
	string strLabel;
	string strTimestamp;
	string strQualitySummary;
	string strComparisonConditions;
	string strFullConditions, strExperimentId, strVariant, strFailureReason;
	string strRecipeId, strExperimentGoal, strMetricGuide, strConfidence;
	string strComparisonRowId, strMeasurementId, strComparisonSessionId;
	RENDERING_EXPERIMENT_VALUES expectedA, expectedB;
	array<double, static_cast<size_t>(Engine::EProfilerCounter::Count)> counterTotals{};
	array<Engine::FProfilerWorkStats, static_cast<size_t>(Engine::EProfilerWork::Count)> workTotals{};
	double iaVerticesTotal = 0, iaPrimitivesTotal = 0, vsInvocationsTotal = 0;
	string rawEvidencePath, rawEvidenceStatus; // Same sampled frame window; never the later live history.
	bool rawEvidenceReady = false;
	string applicability;
	map<string, string> commonConditionFields, actualConditionFields, changedConditionFields;
	RENDERING_EXPERIMENT_MASK fieldMask{};
	uint64_t firstFrame = 0, lastFrame = 0;
	uint32_t warmupFrames = 0, repetition = 1, pendingGpuFrames = 0, invalidGpuFrames = 0;
	uint64_t droppedCpuScopes = 0, droppedGpuScopes = 0;
	RENDERING_EXPERIMENT_VALUES appliedValues;
	double fCpuP50Ms = 0, fCpuP99Ms = 0, fGpuP50Ms = 0, fGpuP99Ms = 0;
	double fIntervalAvgMs = 0, fIntervalP50Ms = 0, fIntervalP95Ms = 0, fIntervalP99Ms = 0, fIntervalMaxMs = 0;
	uint32_t iIntervalFrames = 0, iGpuScopeFrames = 0, iCpuScopeFrames = 0;
	double fMeshDrawsAvg = 0, fUniqueMeshesAvg = 0;
	vector<RENDERING_BENCHMARK_PASS> passes, cpuPasses;
	bool_t bSourceMaterials = true;
	bool_t bConditionsStable = true;
	uint32_t iFrames = 0u;
	uint32_t iGpuFrames = 0u;
	double fCpuAvgMs = 0.0;
	double fCpuP95Ms = 0.0;
	double fCpuMaxMs = 0.0;
	double fGpuAvgMs = 0.0;
	double fGpuP95Ms = 0.0;
	double fGpuMaxMs = 0.0;
	double fDrawCallsAvg = 0.0;
	double fInstancesAvg = 0.0;
	double fIndicesAvg = 0.0;
	double fPsInvocationsAvg = 0.0;
};

/* Rendering Workbench benchmark: captures N frames through the Engine
   profiler and records CPU/GPU/draw statistics next to the quality settings
   that were active. Session A/B and bounded one-field sweeps preserve authored
   settings; legacy material-mode captures share the same sample/result path. */
class CRenderingBenchmark final
{
public:
	// 현재 m_bCapturing 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Capturing() const noexcept
	{
		return m_bCapturing;
	}
	// 대표 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::Render
	// 현재 m_bExperimentActive 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_ExperimentActive() const noexcept
	{
		return m_bExperimentActive;
	}
	// 대표 호출 위치 · RenderingBenchmark_MathLab.inl의 CRenderingBenchmark::Render_MathLab
	bool_t Start_SessionExperiment(CRenderingProfileService& profiles);
	void Render_SessionBar(CRenderingProfileService& profiles);
	//열기는 조회만 하고 명시 입력을 기존 session overlay에 반영한다. Debug/Release 공용 작업창.
	// 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::Render
	void Render_DirectControls(CRenderingProfileService& profiles);
	//호출자는 설정 창 Begin/End 바깥에서 호출한다. 접힌 설정 창과 RT 조회 창의 표시를 분리한다.
	// 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::Render
	void Render_RenderTargetWindow();
	void Render_PresentationSection(CRenderingProfileService& profiles);
	void Render_QuickComparison(CRenderingProfileService& profiles);
	void Render_ProfileBrowser(CRenderingProfileService& profiles);
	void Render_MathLab(CRenderingProfileService& profiles);
	void Render_OptimizationSection(CRenderingProfileService& profiles);
	// F7의 1회 컬링 측정은 기존 Benchmark와 ProfileService의 단일 실험 소유권을 사용한다.
	// MainApp가 두 객체를 소유하며 Profiler 창의 표시 상태를 매 Update에서 전달한다.
	// 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Render_Culling
	void Render_ProfilerCullingMeasurement(Engine::CProfiler* profiler, CRenderingProfileService& profiles);
	// 대표 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::UpdatePreview
	// 현재 m_bProfilerMeasurementOwned 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_ProfilerMeasurementOwned() const noexcept
	{
		return m_bProfilerMeasurementOwned;
	}
	// 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::UpdatePreview
	void Update_ProfilerMeasurementVisibility(bool_t visible);
	void Set_DeviceInfo(ID3D11Device* device);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update
	bool_t Begin(
		Engine::CProfiler* pProfiler,
		const string& strLabel,
		uint32_t iFrames,
		const string& strQualitySummary,
		string& strOutStatus);
	/* Called once per frame. Finalizes the run when enough frames exist. */
	// 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::UpdateMeasurement
	void Update(Engine::CProfiler* pProfiler);
	/* Session profile comparison owns only its last successful activation. */
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Shutdown
	void Update_RestorationPreview(CRenderingProfileService& Profiles, bool_t bToolVisible);
	void Notify_ProfileReload();
	void Render_Section(
		Engine::CProfiler* pProfiler, const string& strQualitySummary, CRenderingProfileService& Profiles);

private:
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_DirectControls
	bool_t Apply_DirectSettings(
		CRenderingProfileService& profiles,
		const RENDERING_EXPERIMENT_VALUES& candidate,
		RENDERING_EXPERIMENT_MASK editedFields);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Prepare_RecipeById
	bool_t Prepare_OptimizationPair(size_t recipeIndex, CRenderingProfileService& profiles);
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Finalize
	bool Queue_RawEvidence(Engine::FProfilerCaptureSnapshot&& snapshot, RENDERING_BENCHMARK_RUN& run);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update
	void Poll_RawEvidence();
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update
	FProfilerCaptureContext Sample_OptimizationContext() const;
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Apply_PresentationStage
	bool_t Prepare_PresentationPair(int stage, CRenderingProfileService& profiles);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_QuickComparison
	bool_t Start_ComparisonMeasurement(Engine::CProfiler* profiler);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_OptimizationSection (rowId에 recipe.Id 전달)
	void Render_ComparisonCost(const char* rowId);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Cancel_Capture
	void Reset_ComparisonRows();
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Prepare_Recipe (rowId에 recipe.Id 전달)
	void Mark_PreparedComparison(const string& rowId);
	// RenderingBenchmark.cpp의 CRenderingBenchmark::Start_ComparisonMeasurement에서 a·b 필드에 값을 기록한다.
	// RenderingBenchmark.cpp의 CRenderingBenchmark::Finalize에서 a·b 값을 읽는다.
	struct COMPARISON_ROW
	{
		string sessionId, measurementId, experimentId, sceneConditions, commonConditions, failure;
		RENDERING_EXPERIMENT_VALUES a, b;
		RENDERING_EXPERIMENT_MASK fields{};
		uint32_t frames = 0, warmup = 0;
	};
	// RenderingBenchmark.cpp의 CRenderingBenchmark::Build_ComparisonCost에서 cpuA·cpuB 필드에 값을 기록한다.
	// RenderingBenchmark.cpp의 CRenderingBenchmark::Build_ComparisonCost에서 applicability·countersA 값을 읽는다.
	struct COMPARISON_COST
	{
		bool cpuValid = false, gpuValid = false, partialScopes = false;
		// interval은 전환 경계 하나를 제외한 표본이며 VS는 모든 GPU frame이 유효할 때만 평균 낸다.
		bool intervalValid = false, vertexValid = false;
		uint32_t intervalFrames = 0;
		double intervalA = 0.0, intervalB = 0.0, vsA = 0.0, vsB = 0.0;
		double intervalSpreadA = 0.0, intervalSpreadB = 0.0, gpuSpreadA = 0.0, gpuSpreadB = 0.0;
		uint32_t frames = 0, pendingGpu = 0, invalidGpu = 0;
		double cpuA = 0, cpuB = 0, gpuA = 0, gpuB = 0, cpuSpreadA = 0, cpuSpreadB = 0;
		string status;
		array<double, static_cast<size_t>(Engine::EProfilerCounter::Count)> countersA{}, countersB{};
		array<double, static_cast<size_t>(Engine::EProfilerWork::Count)> workA{}, workB{};
		string applicability;
		uint32_t evidenceReady = 0;
	};
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_ComparisonCost (반환값을 cost에 저장)
	COMPARISON_COST Build_ComparisonCost(const string& rowId, const string& sceneConditions) const;
	// 완료값은 세션 원복 뒤에도 표시한다. live experiment와 자원·설정 소유권을 공유하지 않는다.
	// RenderingBenchmark.cpp의 CRenderingBenchmark::Poll_ProfilerMeasurement에서 Cost·MeasurementId 필드에 값을 기록한다.
	// RenderingBenchmark.cpp의 CRenderingBenchmark::Render_ProfilerCullingMeasurement에서 Cost·Valid 값을 읽는다.
	struct FProfilerMeasurementReceipt final
	{
		COMPARISON_COST Cost;
		string MeasurementId, SceneConditions, RestoredConditions, Timestamp;
		bool Valid = false;
	};
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update
	void Poll_ProfilerMeasurement();
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_Section
	void Render_ExperimentSection(Engine::CProfiler* profiler, CRenderingProfileService& profiles);
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_ExperimentSection
	void Render_RecipeSection();
	// Prepare_PresentationPair에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Apply_PresentationStage(int stage, CRenderingProfileService& profiles);
	// 대표 호출 위치 · RenderingBenchmark_MathLab.inl의 CRenderingBenchmark::Render_QuickTechniqueInputs
	bool_t Prepare_QuickComparison(CRenderingProfileService& profiles, bool_t qualitySuiteBase = false);
	// 행을 펼치는 것은 관찰만 하며, 명시적인 B 입력 변경을 기존 비교 세션으로 제출한다.
	void Render_QuickTechniqueInputs(int techniqueIndex, bool_t qualitySuiteBase, CRenderingProfileService& profiles);
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_QuickComparison
	bool_t Prepare_QualitySuiteComparison(CRenderingProfileService& profiles);
	// 대표 호출 위치 · RenderingBenchmark_MathLab.inl의 CRenderingBenchmark::Render_MathLab
	bool_t Apply_ComparisonPair(const RENDERING_EXPERIMENT_VALUES& base, const RENDERING_EXPERIMENT_VALUES& candidate);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Prepare_RecipeById
	bool_t Prepare_Recipe(bool_t replaceB);
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_ProfilerCullingMeasurement (recipeId에 recipe.Id 전달)
	bool_t Prepare_RecipeById(const char* recipeId, CRenderingProfileService& profiles);
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Start_SessionExperiment
	bool_t Start_Experiment(CRenderingProfileService& profiles);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Begin
	bool_t Apply_ExperimentVariant(bool_t variantB);
	// 대표 호출 위치 · RenderingBenchmark_MathLab.inl의 CRenderingBenchmark::Render_MathLab
	void End_Experiment();
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update
	void Finish_Sequence();
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_ExperimentSection
	bool_t Start_Sweep(Engine::CProfiler* profiler);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update
	void Cancel_Capture(const string& reason, bool restoreOptimization = true);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Shutdown
	void Queue_Save(bool shutdown = false);
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update
	void Poll_Save();
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Begin
	RENDERING_EXPERIMENT_MASK Experiment_FieldMask() const;
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Prepare_Recipe
	RENDERING_EXPERIMENT_MASK Experiment_BaselineMask() const;
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_ExperimentSection
	bool_t Adopt_BaselineFromB();
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update
	string Current_Conditions(
		RENDERING_EXPERIMENT_MASK excludedFields, map<string, string>* named = nullptr, bool rowContext = false) const;
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_Section
	void Render_Results();
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_Section (반환값을 changedProfile에 저장)
	bool_t Render_RestorationSection(CRenderingProfileService& Profiles, bool_t compact = false);
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_Section (반환값을 changedPixels에 저장)
	bool_t Render_PixelInputs();
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_RestorationSection (strProfileId에 item.id 전달)
	bool_t Activate_RestorationProfile(CRenderingProfileService& Profiles, const string& strProfileId);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Render_SessionBar
	bool_t Return_ToEntryProfile(CRenderingProfileService& Profiles);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Notify_ProfileReload
	void Release_RestorationOwnership();
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Update
	bool_t Finalize(Engine::CProfiler& Profiler);
	// 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Queue_Save 내부 람다
	static bool_t Save_Json(
		const vector<RENDERING_BENCHMARK_RUN>& Runs, const filesystem::path& OutputPath, string& strOutError);
	// 대표 호출 위치 · RenderingBenchmark.cpp의 CRenderingBenchmark::Queue_Save (반환값을 path에 저장)
	static filesystem::path Make_DefaultPath();

private:
	// main/UI 스레드만 갱신한다. 마지막 raw 저장 완료까지 기존 실험을 소유하고 완료 시 원복한다.
	bool_t m_bProfilerMeasurementOwned = false, m_bProfilerMeasurementCancelRequested = false;
	int32_t m_iProfilerCullingRecipe = 0;
	double m_fProfilerConditionsRefreshTime = -1.0;
	string m_strProfilerMeasurementRowId, m_strProfilerMeasurementId;
	string m_strProfilerMeasurementExperimentId, m_strProfilerMeasurementSessionId;
	string m_strProfilerMeasurementStatus, m_strProfilerMeasurementCancelReason, m_strProfilerDisplayConditions;
	array<FProfilerMeasurementReceipt, 3> m_ProfilerMeasurementReceipts;
	bool_t m_bDirectPreview = false;
	bool_t m_bKeepDirectHidden = false;
	bool_t m_bDirectTargetsVisible = false;
	int32_t m_iDirectTargetColumns = 3;
	f32_t m_fDirectTargetHeight = 160.f;
	RENDERING_EXPERIMENT_MASK m_iDirectFields{};
	// 세션 내 체크박스 재활성화 값이다. 저장 데이터가 아니며 새로운 장면/복원 뒤에는 초기화한다.
	array<double, RENDERING_EXPERIMENT_FIELD_COUNT> m_DirectContributionLastOn{};
	string m_strDirectStatus;
	wstring m_strDirectTargetTag;
	//ImGui가 지연 제출한 SRV와 blend의 수명을 다음 UI 프레임까지 보존한다.
	vector<Engine::RENDER_TARGET_VIEW> m_DirectTargetViews;
	Microsoft::WRL::ComPtr<ID3D11BlendState> m_pDirectTargetBlend;
	bool_t m_bKeepMathLabHidden = false;
	int m_iMathLabParameter = 0;
	string m_strMathLabExperimentId, m_strMathLabEntryFingerprint, m_strMathLabSaveStatus;
	map<string, string> m_MathLabEntryConditions;
	array<char_t, 256> m_MathLabObservation{};
	// 마지막 입력 기록의 결과만 보관한다. 렌더 값과 복원 소유자는 기존 experiment다.
	string m_strQuickInputSaveStatus;
	// 목록 선택은 저작 draft 및 활성 장면과 분리해 reload 뒤에도 ID로 다시 조회한다.
	string m_strBrowserProfileId, m_strBrowserRegionId;
	int m_iBrowserCategory = 0;
	bool m_bOptimizationSession = false, m_bKeepOptimizationHidden = false;
	bool m_bEvidenceDrain = false, m_bEvidenceNextVariantB = false;
	bool m_bDeviceInfoValid = false, m_bToolVisible = true;
	uint32_t m_DeviceCreationFlags = 0;
	string m_AdapterName, m_RawSavePath;
	CProfilerCaptureExporter m_RawExporter;
	FProfilerCaptureContext m_OptimizationCaptureContext;
	bool_t m_bCapturing = false;
	bool_t m_bExperimentActive = false, m_bVariantB = false, m_bSequence = false;
	bool_t m_bSequenceProfilerWasEnabled = false;
	bool_t m_bComparisonMeasurement = false, m_bComparisonRestoreVariantB = false;
	string m_strComparisonSessionId, m_strPreparedComparisonRowId, m_strMeasurementId, m_strMeasurementRowId;
	RENDERING_EXPERIMENT_VALUES m_PreparedComparisonA, m_PreparedComparisonB;
	map<string, COMPARISON_ROW> m_ComparisonRows;
	int m_iComparisonContextUiFrame = -1;
	string m_strComparisonContext;
	bool_t m_bSweep = false, m_bSweepRestoreVariantB = false;
	int m_iSweepField = 1, m_iSweepSteps = 5;
	float m_fSweepMinimum = .1f, m_fSweepMaximum = 2.f;
	vector<double> m_SweepPoints;
	RENDERING_EXPERIMENT_VALUES m_PreSweepB;
	bool_t m_bWarmup = false, m_bCaptureExperiment = false;
	uint32_t m_iSequenceStep = 0u, m_iSequenceTotal = 0u, m_iRepeatInput = 1u;
	uint32_t m_iWarmupInput = 60u, m_iCaptureWarmup = 0u;
	RENDERING_EXPERIMENT_MASK m_iCaptureFields{};
	uint64_t m_iLastObservedFrame = 0u;
	uint64_t m_iExperimentProfileGeneration = 0u;
	uint32_t m_iExperimentLevel = 0u;
	string m_strExperimentId, m_strExperimentOwner, m_strCaptureVariant, m_strFullConditions;
	string m_strCaptureExperimentId, m_strFailureReason;
	map<string, string> m_CaptureCommonFields, m_CaptureActualFields, m_ChangedConditionFields;
	int m_iSelectedRecipe = 0, m_iPreparedRecipe = -1;
	int m_iPresentationStage = -1, m_iQuickTechnique = 0;
	bool_t m_bQuickQualitySuiteBase = false; // Candidate basis only; never replaces the original restore point.
	RENDERING_EXPERIMENT_VALUES m_ExperimentA, m_ExperimentB, m_ExperimentOriginal, m_CaptureValues;
	CRenderingProfileService* m_pExperimentProfiles = nullptr; // MainApp owns both services.
	Engine::CProfiler* m_pCaptureProfiler = nullptr;
	int m_iCompareFirst = -1, m_iCompareSecond = -1;
	float m_fTargetFps = 60.f;
	// RenderingBenchmark.cpp의 CRenderingBenchmark::Queue_Save에서 message·ok 필드에 값을 기록한다.
	// RenderingBenchmark.cpp의 CRenderingBenchmark::Shutdown에서 message 값을 읽는다.
	struct SAVE_RESULT
	{
		bool ok = false;
		string message;
	};
	std::future<SAVE_RESULT> m_SaveFuture;
	bool m_bSaveQueued = false;
	string m_strSaveStatus;
	bool_t m_bPixelDiagnosticsActive = false;
	uint32_t m_iPixelDiagnosticsLevel = 0u;
	string m_strPixelMaterialKey;
	Engine::MATERIAL_RENDER_SETTINGS m_PixelEntrySettings;
	bool_t m_bProfilerWasEnabled = false;
	uint64_t m_iStartFrame = 0u;
	uint32_t m_iTargetFrames = 0u;
	string m_strLabel;
	string m_strQualitySummary;
	string m_strComparisonConditions;
	bool_t m_bSourceMaterials = true;
	bool_t m_bConditionsStable = true;
	string m_strStatus = "Select a stage or technique to begin a temporary comparison.";
	array<char_t, 64> m_LabelBuffer = {"baseline"};
	int32_t m_iFrameInput = 300;
	vector<RENDERING_BENCHMARK_RUN> m_Runs;
	uint32_t m_iRestorationLevel = 0u;
	string m_strRestorationEntryProfileId;
	string m_strRestorationLastProfileId;
	string m_strRestorationLevelQualityId;
	string m_strRestorationStatus = "Choose a session comparison profile. No automatic Save or Publish.";

public:
	// 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::Shutdown
	void Shutdown(CRenderingProfileService& profiles);
};

NS_END
