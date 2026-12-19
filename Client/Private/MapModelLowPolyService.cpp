#include "MapModelLowPolyService.h"
#include "Client_StdDefines.h"

#ifdef _DEBUG
#include "MapAssetPreview.h"
#include "Loading_MapLowPoly.h"
#include "Model.h"
#include "RuntimeAssetRoot.h"
#include "StaticModelLowPoly.h"
#include <cwctype>
#include <cmath>
#include <future>

NS_BEGIN(Client)

static constexpr size_t MaximumPlacements = 256u, MaximumSources = 32u;
static constexpr uint64_t MaximumGeometryBytes = 256ull * 1024ull * 1024ull;

// worker의 소유 결과다. GPU와 UI/Level 포인터를 담지 않으므로 선택 변경 후에도
// 취소된 작업이 끝날 때까지 안전하게 보관한 뒤 main thread에서 폐기할 수 있다.
// MapModelLowPolyService.cpp의 Generate에서 error·generation 필드에 값을 기록한다.
// MapModelLowPolyService.cpp의 CMapModelLowPolyService::Poll에서 built·outputPath 값을 읽는다.
struct LOW_POLY_GENERATION final
{
	uint64_t generation = 0u;
	HRESULT result = E_FAIL;
	MAP_MODEL_LOW_POLY_SELECTION selection;
	Engine::MODEL_ASSET_LOAD_DESC source;
	Engine::STATIC_MODEL_LOW_POLY_RESULT built;
	std::filesystem::path outputPath;
	string recipeBaseline;
	bool recipeBaselineExists = false;
	string error;
};

// Area·에셋 식별자와 실제 모델 경로 등의 선택 정보를 대조해 같은 정적 모델 작업인지 판정한다.
// 콜백 참조 위치 · CMapModelLowPolyService::Select(MapModelLowPolyService.cpp)에서 호출할 함수의 참조를 인자로 전달한다.
static bool SameSelection(const MAP_MODEL_LOW_POLY_SELECTION& left, const MAP_MODEL_LOW_POLY_SELECTION& right)
{
	return left.areaId == right.areaId && left.assetId == right.assetId && left.placementId == right.placementId &&
		   left.runtimeGeneration == right.runtimeGeneration && left.levelIndex == right.levelIndex &&
		   left.meshIndex == right.meshIndex && left.modelRelativePath == right.modelRelativePath &&
		   left.resolvedModelPath == right.resolvedModelPath;
}

// 대표 호출 위치 · CMapModelLowPolyService::Save_AndApply
// CRuntimeAssetRoot::Resolve에 selection.modelRelativePath를 인자로 전달한다.
static bool SelectionPathValid(const MAP_MODEL_LOW_POLY_SELECTION& selection)
{
	if (selection.levelIndex >= ETOUI(LEVEL::END) || selection.areaId.empty() || selection.assetId.empty() ||
		selection.modelRelativePath.empty() || !selection.resolvedModelPath.is_absolute())
	{
		return false;
	}

	const std::filesystem::path resolved = CRuntimeAssetRoot::Resolve(selection.modelRelativePath);
	error_code error;
	const bool equivalent =
		!resolved.empty() && std::filesystem::equivalent(resolved, selection.resolvedModelPath, error);

	return equivalent && !error;
}

// 호출 위치 · Generate (source에 completed.source.meshPath 전달)
static std::filesystem::path CandidatePath(const std::filesystem::path& source, const string& outputSha256)
{
	// 기존 저작본과 같은 원본 옆 위치를 유지한다. 순차 binary는 Resources 상대 texture ID를 저장한다.
	// 전체 output hash를 이름에 넣고 Engine Save가 기존 다른 파일의 덮어쓰기를 거절한다.
	return source.parent_path() / (L"lowpoly." + wstring(outputSha256.begin(), outputSha256.end()) + L".lowpolybin");
}

// 호출 위치 · CMapModelLowPolyService::STATE::LaunchNext 내부 람다
static LOW_POLY_GENERATION Generate(
	const uint64_t generation,
	MAP_MODEL_LOW_POLY_SELECTION selection,
	Engine::MODEL_ASSET_LOAD_DESC source,
	const Engine::STATIC_MODEL_LOW_POLY_OPTIONS options,
	string recipeBaseline,
	const bool recipeBaselineExists,
	const shared_ptr<atomic_bool>& cancelled)
{
	LOW_POLY_GENERATION completed;
	completed.generation = generation;
	completed.selection = std::move(selection);
	completed.source = std::move(source);
	completed.recipeBaseline = std::move(recipeBaseline);
	completed.recipeBaselineExists = recipeBaselineExists;

	try
	{
		completed.result = Engine::CStaticModelLowPoly::Build(
			completed.source,
			options,
			cancelled.get(),
			completed.built,
			completed.error);

		if (FAILED(completed.result) || !completed.built.artifact)
		{
			return completed;
		}

		if (cancelled->load(std::memory_order_relaxed))
		{
			completed.result = HRESULT_FROM_WIN32(ERROR_CANCELLED);
			return completed;
		}

		const string& hash = completed.built.report.outputSha256;

		if (hash.size() != 64u || hash.find_first_not_of("0123456789abcdef") != string::npos)
		{
			completed.result = E_FAIL;
			completed.error = "Generated low-poly binary identity is invalid.";
			return completed;
		}

		completed.outputPath = CandidatePath(completed.source.meshPath, hash);
		completed.result = Engine::CStaticModelLowPoly::Save(completed.built, completed.outputPath, completed.error);

		// 판단 1. 취소가 저장 도중 도착하면 immutable 후보 파일만 남을 수 있다. 원본이나
		// manifest는 바뀌지 않으며 main Poll은 이 결과를 적용하지 않고 버린다.
		if (cancelled->load(std::memory_order_relaxed))
		{
			completed.result = HRESULT_FROM_WIN32(ERROR_CANCELLED);
		}
	}
	catch (const std::bad_alloc&)
	{
		completed.result = E_OUTOFMEMORY;
		completed.error = "Low-poly generation ran out of CPU memory.";
	}
	catch (const exception& error)
	{
		completed.result = E_FAIL;
		completed.error = error.what();
	}
	catch (...)
	{
		completed.result = E_FAIL;
		completed.error = "Low-poly generation failed with an unknown exception.";
	}

	return completed;
}

// CMapModelLowPolyService::Select가 job로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct CMapModelLowPolyService::STATE final
{
	// MapModelLowPolyService.cpp의 CMapModelLowPolyService::Poll에서 candidateModel·candidatePreview 필드에 값을 기록한다.
	// MapModelLowPolyService.cpp의 CMapModelLowPolyService::Get_WorldCandidates에서 candidateModel·ready 값을 읽는다.
	struct JOB final
	{
		MAP_MODEL_LOW_POLY_SELECTION selection;
		vector<MAP_MODEL_LOW_POLY_SELECTION> targets;
		MAP_MODEL_LOW_POLY_STATE view;
		bool queued = false, failed = false;
		Engine::MODEL_ASSET_LOAD_DESC source;
		string baseline;
		bool baselineExists = false;
		optional<LOW_POLY_GENERATION> ready;
		// 이 GPU 소유권은 main Poll에서만 만들어지고 Select/소멸도 main thread에서 수행한다.
		// runtime lease는 shared_ptr 복사로 수명을 연장하며 worker에는 전달하지 않는다.
		shared_ptr<Engine::CModel> candidateModel;
		array<uint8_t, 32> sourceGeometryPayloadSha256{}, sourceGeometryMetadataIdentitySha256{};
		uint64_t geometryBytes = 0u;
		unique_ptr<CMapAssetPreview> sourcePreview;
		unique_ptr<CMapAssetPreview> candidatePreview;
	};

	// 대표 호출 위치 · CMapModelLowPolyService::Select (path에 selection.resolvedModelPath 전달)
	// 파일 경로를 어휘적으로 정규화하고 대소문자를 통일해 같은 파일을 조회할 키를 만든다.
	static wstring Key(const std::filesystem::path& path)
	{
		wstring value = path.lexically_normal().native();
		std::transform(
			value.begin(),
			value.end(),
			value.begin(),
			[](wchar_t c)
			{
				return std::towlower(c);
			});

		return value;
	}
	// 대표 호출 위치 · CMapModelLowPolyService::Is_Busy
	// jobs의 원소 중 하나 이상이 조건을 충족하는지 검사한다.
	bool Busy() const
	{
		return future.valid() || std::any_of(
									 jobs.begin(),
									 jobs.end(),
									 [](const JOB& job)
									 {
										 return job.queued;
									 });
	}
	// 대표 호출 위치 · CMapModelLowPolyService::Poll
	// 대기 작업의 기하 자료가 차지하는 바이트 수를 합산한다.
	uint64_t GeometryBytes() const
	{
		uint64_t bytes = 0u;

		for (const auto& job : jobs)
		{
			bytes += job.geometryBytes;
		}

		return bytes;
	}
	// 대표 호출 위치 · CMapModelLowPolyService::Select
	// 기존 모델 뷰 목록을 비우고 현재 작업 목록의 모델 정보를 다시 투영한다.
	void Refresh()
	{
		models.clear();
		models.reserve(jobs.size());

		// 판단 1. models에 넣을 값은 jobs의 각 항목에서 가져온다.
		for (const auto& job : jobs)
		{
			MAP_MODEL_LOW_POLY_MODEL_STATE row;
			row.sourceModel = job.selection.resolvedModelPath;
			row.targetCount = static_cast<uint32_t>(job.targets.size());
			row.queued = job.queued;
			row.failed = job.failed;
			row.state = job.view;
			models.push_back(std::move(row));
		}

		empty.busy = Busy();
	}
	// Select/Generate/Poll 호출자가 main thread에서만 실행한다. async는 값 복사와 취소 토큰만 받는다.
	// 대표 호출 위치 · CMapModelLowPolyService::Poll
	void LaunchNext()
	{
		if (future.valid())
		{
			return;
		}

		// 판단 1. jobs에는 개별 적용 대상이 들어 있다. job.queued 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
		for (auto& job : jobs)
		{
			if (!job.queued)
			{
				continue;
			}

			job.queued = false;

			auto token = std::make_shared<atomic_bool>(false);
			Engine::STATIC_MODEL_LOW_POLY_OPTIONS options;
			options.targetRatio = job.view.targetRatio;

			try
			{
				auto pending = std::async(
					std::launch::async,
					[stamp = generation,
					 selection = job.selection,
					 source = job.source,
					 options,
					 baseline = job.baseline,
					 baselineExists = job.baselineExists,
					 token]() mutable
					{
						return Generate(
							stamp,
							std::move(selection),
							std::move(source),
							options,
							std::move(baseline),
							baselineExists,
							token);
					});

				future = std::move(pending);
				cancelled = std::move(token);
				job.view.busy = true;
				job.view.status = "Generating this source model; other sources remain queued.";
				break;
			}
			catch (const exception& error)
			{
				job.failed = true;
				job.view.status = string("Could not start generation: ") + error.what();
			}
		}

		Refresh();
	}
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> context;
	vector<MAP_MODEL_LOW_POLY_SELECTION> selections;
	vector<JOB> jobs;
	vector<MAP_MODEL_LOW_POLY_MODEL_STATE> models;
	MAP_MODEL_LOW_POLY_STATE empty;
	string selectionStatus;
	size_t active = 0u;
	uint64_t generation = 0u;
	bool previewCandidate = false;
	// source path별 job을 한 개씩 실행한다. 많은 모델을 선택해도 CPU worker가 중첩되지 않는다.
	std::future<LOW_POLY_GENERATION> future;
	shared_ptr<atomic_bool> cancelled;
};

// 저폴리 맵 모델 작업을 선택하기 전 빈 상태에 배치 선택 안내를 설치한다.
// 생성 위치 · CMapModelLowPolyPanel::Initialize(MapModelLowPolyPanel.cpp)에서 이 형식의 소유 객체를 생성한다.
CMapModelLowPolyService::CMapModelLowPolyService() : m_State(std::make_unique<STATE>())
{
	m_State->empty.status = "Select static map placements.";
}

CMapModelLowPolyService::~CMapModelLowPolyService()
{
	Cancel();

	if (!m_State->future.valid())
	{
		return;
	}

	// 판단 1. meshopt 한 호출의 취소는 완료 시점까지 기다린다. 제한 후 worker만 버리고 계속 실행하지 않는다.
	if (m_State->future.wait_for(std::chrono::seconds(10)) != std::future_status::ready)
	{
		OutputDebugStringA("[MapLowPoly] Worker exceeded shutdown deadline.\n");

		if (!TerminateProcess(GetCurrentProcess(), ERROR_TIMEOUT))
		{
			std::terminate();
		}

		__assume(0);
	}

	try
	{
		(void)m_State->future.get();
	}
	catch (...)
	{
	}
}

// 단일 배치 선택을 길이 하나의 span으로 포장해 다중 선택과 동일한 처리 경로에 전달한다.
void CMapModelLowPolyService::Select(const MAP_MODEL_LOW_POLY_SELECTION& selection)
{
	Select(span<const MAP_MODEL_LOW_POLY_SELECTION>(&selection, 1u));
}

void CMapModelLowPolyService::Select(span<const MAP_MODEL_LOW_POLY_SELECTION> selections)
{
	STATE& state = *m_State;

	// Parent 전체를 잘못 선택해도 기존 세션을 버리거나 수천 개 GPU 모델을 준비하지 않는다.
	if (selections.size() > MaximumPlacements)
	{
		state.selectionStatus = "Selection exceeds 256 placements; previous selection is retained.";
		return;
	}

	vector<wstring> sourceKeys;

	// 판단 1. sourceKeys에 넣을 값은 selections의 각 항목에서 가져온다.
	for (const auto& selection : selections)
	{
		if (selection.areaId != selections.front().areaId || selection.levelIndex != selections.front().levelIndex ||
			selection.runtimeGeneration != selections.front().runtimeGeneration)
		{
			state.selectionStatus = "Selection spans different world owners; previous selection is retained.";
			return;
		}

		const auto key = STATE::Key(selection.resolvedModelPath);

		if (std::find(sourceKeys.begin(), sourceKeys.end(), key) == sourceKeys.end())
		{
			sourceKeys.push_back(key);
		}

		if (sourceKeys.size() > MaximumSources)
		{
			state.selectionStatus = "Selection exceeds 32 source models; previous selection is retained.";
			return;
		}
	}

	state.selectionStatus.clear();
	vector<MAP_MODEL_LOW_POLY_SELECTION> ordered(selections.begin(), selections.end());
	// UI의 Ctrl/Shift 선택 순서가 바뀌어도 같은 stable 대상 집합은 작업을 취소하지 않는다.
	std::sort(
		ordered.begin(),
		ordered.end(),
		[](const auto& a, const auto& b)
		{
			if (a.areaId != b.areaId)
			{
				return a.areaId < b.areaId;
			}

			if (a.levelIndex != b.levelIndex)
			{
				return a.levelIndex < b.levelIndex;
			}

			if (a.runtimeGeneration != b.runtimeGeneration)
			{
				return a.runtimeGeneration < b.runtimeGeneration;
			}

			if (a.placementId != b.placementId)
			{
				return a.placementId < b.placementId;
			}

			if (a.assetId != b.assetId)
			{
				return a.assetId < b.assetId;
			}

			if (a.resolvedModelPath != b.resolvedModelPath)
			{
				return a.resolvedModelPath < b.resolvedModelPath;
			}

			if (a.modelRelativePath != b.modelRelativePath)
			{
				return a.modelRelativePath < b.modelRelativePath;
			}

			return a.meshIndex < b.meshIndex;
		});
	ordered.erase(std::unique(ordered.begin(), ordered.end(), SameSelection), ordered.end());

	const bool same = ordered.size() == state.selections.size() &&
					  std::equal(ordered.begin(), ordered.end(), state.selections.begin(), SameSelection);

	if (same)
	{
		state.selections = std::move(ordered);

		// 판단 2. count/override는 최신 읽기 값으로 갱신하되 worker와 ready는 생성 당시 값 복사를 유지한다.
		for (auto& job : state.jobs)
		{
			job.targets.clear();

			// 판단 2-1. job.targets에 넣을 값은 state.selections의 각 항목에서 가져온다.
			for (const auto& selection : state.selections)
			{
				if (STATE::Key(selection.resolvedModelPath) == STATE::Key(job.selection.resolvedModelPath))
				{
					job.targets.push_back(selection);
				}
			}

			// 판단 2-2. job.targets에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			if (!job.targets.empty())
			{
				job.selection = job.targets.front();
			}
		}

		return;
	}

	Cancel();
	state.selections = std::move(ordered);
	state.jobs.clear();
	state.active = 0u;
	state.previewCandidate = false;

	// 판단 3. 생성/저장은 source path별 하나다. asset/RNM variant나 placement를 합쳐서 저장하지 않는다.
	for (const auto& selection : state.selections)
	{
		const auto key = STATE::Key(selection.resolvedModelPath);
		auto found = std::find_if(
			state.jobs.begin(),
			state.jobs.end(),
			[&](const STATE::JOB& job)
			{
				return STATE::Key(job.selection.resolvedModelPath) == key;
			});

		// 판단 3-1. state.jobs의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 job.selection에 selection 값을 저장한다.
		if (found == state.jobs.end())
		{
			STATE::JOB job;
			job.selection = selection;
			job.targets.push_back(selection);
			job.view.status = "Ready to generate; original placement and model remain unchanged.";
			state.jobs.push_back(std::move(job));
		}
		else
		{
			found->targets.push_back(selection);
		}
	}

	state.empty.status =
		state.jobs.empty() ? "Select static map placements." : "Selection changed; previous work was cancelled.";
	state.Refresh();
}

// 현재 맵 모델 선택 세대를 돌려주어 작업이 시작된 선택과 아직 같은지 대조하게 한다.
// 직접 호출 위치 · CMapModelLowPolyPanel::Render(MapModelLowPolyPanel.cpp).
uint64_t CMapModelLowPolyService::Get_SelectionGeneration() const
{
	return m_State->generation;
}

bool CMapModelLowPolyService::Begin_Generate(float targetRatio)
{
	Poll();
	STATE& state = *m_State;

	// 판단 1. targetRatio가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!state.device || !state.context || state.jobs.empty() || state.Busy() ||
		state.selections.size() > MaximumPlacements || state.jobs.size() > MaximumSources ||
		!std::isfinite(targetRatio) || targetRatio <= 0.f || targetRatio >= 1.f)
	{
		state.empty.status = "Generation needs a valid selection, ratio, and idle worker.";
		return false;
	}

	// 시작 전 전체 baseline을 먼저 읽는다. 잘못된 선택 하나가 앞쪽 모델의 저장을 시작시키지 않는다.
	vector<pair<string, bool>> baselines(state.jobs.size());

	for (size_t i = 0u; i < state.jobs.size(); ++i)
	{
		auto& job = state.jobs[i];
		string error;

		if (!SelectionPathValid(job.selection) || FAILED(
													  CMapModelLowPolyStore::Read_Baseline(
														  job.selection.resolvedModelPath,
														  baselines[i].first,
														  baselines[i].second,
														  error)))
		{
			job.view.status = error.empty() ? "The selected source is not a valid Resources model." : error;
			state.Refresh();
			return false;
		}
	}

	++state.generation;

	for (size_t i = 0u; i < state.jobs.size(); ++i)
	{
		auto& job = state.jobs[i];
		const float distance = job.view.lodDistanceMeters;
		job.view = {};
		job.view.targetRatio = targetRatio;
		job.view.lodDistanceMeters = distance;
		job.view.status = "Queued for generation.";
		job.queued = true;
		job.failed = false;
		job.ready.reset();
		job.sourcePreview.reset();
		job.candidatePreview.reset();
		job.candidateModel.reset();
		job.geometryBytes = 0u;
		job.sourceGeometryPayloadSha256 = {};
		job.sourceGeometryMetadataIdentitySha256 = {};
		job.source = {};
		job.source.assetRoot = CRuntimeAssetRoot::Get();
		job.source.meshPath = job.selection.resolvedModelPath;
		job.source.materialOverrides = job.selection.materialOverrides;
		job.source.prepareStaticMeshLod = false;
		job.baseline = std::move(baselines[i].first);
		job.baselineExists = baselines[i].second;
	}

	state.LaunchNext();

	return state.Busy();
}

void CMapModelLowPolyService::Poll()
{
	STATE& state = *m_State;

	if (!state.future.valid())
	{
		state.LaunchNext();
		return;
	}

	if (state.future.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
	{
		return;
	}

	LOW_POLY_GENERATION completed;

	try
	{
		completed = state.future.get();
	}
	catch (const exception& error)
	{
		for (auto& job : state.jobs)
		{
			if (job.view.busy)
			{
				job.view.busy = false;
				job.failed = true;
				job.view.status = string("Worker failed: ") + error.what();
			}
		}

		state.cancelled.reset();
		state.LaunchNext();
		return;
	}

	state.cancelled.reset();

	if (completed.generation != state.generation)
	{
		state.LaunchNext();
		return;
	}

	auto found = std::find_if(
		state.jobs.begin(),
		state.jobs.end(),
		[&](const STATE::JOB& job)
		{
			return STATE::Key(job.selection.resolvedModelPath) == STATE::Key(completed.selection.resolvedModelPath);
		});

	// 판단 1. state.jobs의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 state.LaunchNext을 호출한다.
	if (found == state.jobs.end())
	{
		state.LaunchNext();
		return;
	}

	auto& job = *found;
	job.view.busy = false;

	const auto fail = [&](const string& error)
	{
		job.failed = true;
		job.view.status = error;
	};

	if (FAILED(completed.result) || !completed.built.artifact)
	{
		fail(completed.error.empty() ? "Generation cancelled or unavailable." : completed.error);
		state.LaunchNext();
		return;
	}

	try
	{
		const auto& report = completed.built.report;

		// source+candidate의 실제 준비할 VB/IB만 센다. texture/RT/driver 비용을 포함한 VRAM
		// 측정값은 아니며, 생성 결과가 상한을 넘으면 GPU 생성 전에 그 행만 실패시킨다.
		const uint64_t geometryBytes = (report.sourceVertexCount + report.vertexCount) * sizeof(Engine::VTXMESH) +
									   (report.sourceIndexCount + report.indexCount) * sizeof(uint32_t);

		if (geometryBytes > MaximumGeometryBytes || state.GeometryBytes() > MaximumGeometryBytes - geometryBytes)
		{
			throw runtime_error(
				"Group source/candidate geometry exceeds the 256 MiB VB/IB limit; select fewer models.");
		}

		string identityError;
		const auto identityValid = [&]()
		{
			return SUCCEEDED(
				CMapModelLowPolyStore::Check_CandidateIdentity(
					completed.source.meshPath,
					completed.outputPath,
					report.sourceSha256,
					report.outputSha256,
					identityError));
		};

		if (!identityValid())
		{
			throw runtime_error(identityError);
		}

		Engine::MODEL_ASSET_LOAD_DESC source = completed.source;
		source.prepareStaticMeshLod = false;
		Engine::MODEL_ASSET_LOAD_DESC candidate = source;
		candidate.meshPath = completed.outputPath;

		// Map prototype와 같은 cm->m 변환이다. 원본 live CModel은 빌려 오거나 바꾸지 않는다.
		shared_ptr<Engine::CModel> sourceModel = Engine::CModel::Create(
			state.device,
			state.context,
			MODEL::NONANIM,
			source,
			XMMatrixScaling(.01f, .01f, .01f));
		shared_ptr<Engine::CModel> candidateModel = Engine::CModel::Create(
			state.device,
			state.context,
			MODEL::NONANIM,
			candidate,
			XMMatrixScaling(.01f, .01f, .01f));

		// 판단 2. sourceModel의 멤버 Attach_AuthoredStaticLod에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!sourceModel || !candidateModel)
		{
			throw runtime_error("Native model preparation failed; world comparison unavailable.");
		}

		// 판단 3. 모델을 읽는 사이 파일이 바뀌었으면 새 source digest에 이전 후보를 연결하지 않는다.
		if (!identityValid())
		{
			throw runtime_error(identityError);
		}

		string attachError;

		if (!sourceModel->Attach_AuthoredStaticLod(candidateModel, job.view.lodDistanceMeters, attachError))
		{
			throw runtime_error("Candidate is not compatible with the map model: " + attachError);
		}

		auto sourcePreview = std::make_unique<CMapAssetPreview>();
		auto candidatePreview = std::make_unique<CMapAssetPreview>();

		if (FAILED(sourcePreview->Initialize(state.device, state.context)) ||
			FAILED(candidatePreview->Initialize(state.device, state.context)) ||
			FAILED(sourcePreview->Select_Model(
				completed.selection.levelIndex,
				sourceModel,
				"Original",
				source.meshPath.generic_string())) ||
			FAILED(candidatePreview->Select_Model(
				completed.selection.levelIndex,
				candidateModel,
				"Low-poly candidate",
				candidate.meshPath.generic_string())))
		{
			throw runtime_error("Preview model/shader preparation failed; current world is unchanged.");
		}

		candidatePreview->Copy_CameraFrom(*sourcePreview);
		MAP_MODEL_LOW_POLY_STATE view;
		view.hasCandidate = true;
		view.targetReached = report.targetReached;
		view.reduced = report.reduced;
		view.sourceVertexCount = report.sourceVertexCount;
		view.sourceIndexCount = report.sourceIndexCount;
		view.vertexCount = report.vertexCount;
		view.indexCount = report.indexCount;
		view.targetRatio = report.options.targetRatio;
		view.lodDistanceMeters = job.view.lodDistanceMeters;

		// 판단 4. view.meshes에 넣을 값은 report.meshes의 각 항목에서 가져온다.
		for (const auto& mesh : report.meshes)
		{
			MAP_MODEL_LOW_POLY_ROW row;
			row.meshIndex = mesh.meshIndex;
			row.materialIndex = mesh.materialIndex;
			row.sourceVertexCount = mesh.sourceVertexCount;
			row.sourceIndexCount = mesh.sourceIndexCount;
			row.vertexCount = mesh.vertexCount;
			row.indexCount = mesh.indexCount;
			row.targetReached = mesh.targetReached;
			row.status = mesh.status;
			view.meshes.push_back(std::move(row));
		}

		view.status =
			report.reduced
				? "Candidate ready; use world comparison to inspect the live materials and lighting."
				: "Original geometry retained. Included in comparison with zero reduction; no recipe will be saved.";
		// candidate 파일은 이미 Save readback을 통과했다. Store Save에는 report만 필요하므로
		// 큰 CPU artifact를 보관하지 않고 main thread의 GPU 후보와 report만 남긴다.
		completed.built.artifact.reset();
		job.sourceGeometryPayloadSha256 = sourceModel->Get_GeometryPayloadSha256();
		job.sourceGeometryMetadataIdentitySha256 = sourceModel->Get_GeometryMetadataIdentitySha256();
		job.ready = std::move(completed);
		job.candidateModel = std::move(candidateModel);
		job.sourcePreview = std::move(sourcePreview);
		job.candidatePreview = std::move(candidatePreview);
		job.view = std::move(view);
		job.failed = false;
		job.geometryBytes = geometryBytes;
	}
	catch (const exception& error)
	{
		fail(error.what());
	}

	state.LaunchNext();
}

// 현재 작업 세대를 넘기고 취소 플래그를 설정한다. 대기·진행 중 작업의 후보 상태를 해제하고 기존 결과 파일은 보존한다.
void CMapModelLowPolyService::Cancel()
{
	STATE& state = *m_State;
	++state.generation;

	if (state.cancelled)
	{
		state.cancelled->store(true, std::memory_order_relaxed);
	}

	// 판단 1. state.jobs에는 개별 적용 대상이 들어 있다. job.queued 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (auto& job : state.jobs)
	{
		if (job.queued || job.view.busy)
		{
			job.view.status = "Generation cancelled; existing files were preserved.";
		}

		job.queued = false;
		job.view.busy = false;
		job.view.hasCandidate = false;
	}

	state.Refresh();
}

// 직접 호출 · CMapModelLowPolyPanel::Render_Body(MapModelLowPolyPanel.cpp)
// m_State->active 값이 m_State->jobs.size() 미만인 경우 m_State->jobs[m_State->active].view를 반환한다. 그 밖에는 m_State->empty를 반환한다.
const MAP_MODEL_LOW_POLY_STATE& CMapModelLowPolyService::Get_State() const
{
	return m_State->active < m_State->jobs.size() ? m_State->jobs[m_State->active].view : m_State->empty;
}

// 직접 호출 · CMapModelLowPolyPanel::Render_Body(MapModelLowPolyPanel.cpp)
// m_State->models에 보관한 값을 반환해 호출자가 현재 상태를 확인하게 한다.
const vector<MAP_MODEL_LOW_POLY_MODEL_STATE>& CMapModelLowPolyService::Get_ModelStates() const
{
	return m_State->models;
}

// m_State->active에 보관한 값을 반환해 호출자가 현재 상태를 확인하게 한다.
size_t CMapModelLowPolyService::Get_ActiveModel() const
{
	return m_State->active;
}

// 활성 작업 인덱스가 유효할 때 그 작업의 배치 선택을 빌려준다. 범위를 벗어나면 nullptr다.
// 직접 호출 위치 · CMapModelLowPolyPanel::Render(MapModelLowPolyPanel.cpp).
const MAP_MODEL_LOW_POLY_SELECTION* CMapModelLowPolyService::Get_ActiveSelection() const
{
	return m_State->active < m_State->jobs.size() ? &m_State->jobs[m_State->active].selection : nullptr;
}
// 모델 저폴리 서비스가 보관한 현재 선택 상태를 호출 측에 반환한다.
// 직접 호출 위치 · CMapModelLowPolyPanel::Render(MapModelLowPolyPanel.cpp).
const string& CMapModelLowPolyService::Get_SelectionStatus() const
{
	return m_State->selectionStatus;
}
uint64_t CMapModelLowPolyService::Get_GeometryBytes() const
{
	return m_State->GeometryBytes();
}
// index 입력으로 계산한 값을 m_State->active에 저장해 다음 처리에서 사용한다.
void CMapModelLowPolyService::Set_ActiveModel(size_t index)
{
	if (index < m_State->jobs.size())
	{
		m_State->active = index;
	}
}
bool CMapModelLowPolyService::Is_Busy() const
{
	return m_State->Busy();
}
bool CMapModelLowPolyService::Get_WorldCandidates(
	vector<MAP_MODEL_LOW_POLY_WORLD_CANDIDATE>& output, string& error) const
{
	const STATE& state = *m_State;
	error.clear();

	if (state.Busy() || state.jobs.empty())
	{
		error = "Finish generation for the selected models first.";
		return false;
	}

	vector<MAP_MODEL_LOW_POLY_WORLD_CANDIDATE> staged;
	staged.reserve(state.jobs.size());

	// 판단 1. staged에 넣을 값은 state.jobs의 각 항목에서 가져온다.
	for (const auto& job : state.jobs)
	{
		// 판단 1-1. job.ready의 멤버 built에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (job.failed || !job.ready || !job.candidateModel || job.ready->generation != state.generation ||
			!SelectionPathValid(job.selection))
		{
			error = "One or more selected models has no current candidate; original world is retained.";
			return false;
		}

		const auto& report = job.ready->built.report;

		if (FAILED(
				CMapModelLowPolyStore::Check_CandidateIdentity(
					job.ready->source.meshPath,
					job.ready->outputPath,
					report.sourceSha256,
					report.outputSha256,
					error)))
		{
			return false;
		}

		const auto nonzero = [](const auto& digest)
		{
			return std::any_of(
				digest.begin(),
				digest.end(),
				[](uint8_t value)
				{
					return value != 0u;
				});
		};

		if (!nonzero(job.sourceGeometryPayloadSha256) || !nonzero(job.sourceGeometryMetadataIdentitySha256))
		{
			error =
				"Source geometry identity metadata is unavailable; world comparison is disabled. Generation and saving remain available.";
			return false;
		}

		MAP_MODEL_LOW_POLY_WORLD_CANDIDATE row;
		row.generation = state.generation;
		row.sourceModel = job.ready->source.meshPath;
		row.candidateModel = job.ready->outputPath;
		row.targets = job.targets;
		row.model = job.candidateModel;
		row.distanceMeters = job.view.lodDistanceMeters;
		row.sourceGeometryPayloadSha256 = job.sourceGeometryPayloadSha256;
		row.sourceGeometryMetadataIdentitySha256 = job.sourceGeometryMetadataIdentitySha256;
		staged.push_back(std::move(row));
	}

	output.swap(staged);

	return true;
}

void CMapModelLowPolyService::Set_LodDistance(float metres)
{
	// 판단 1. 유한한 1~1,000m 범위의 LOD 거리만 적용한다. 값이 달라진 작업은 미저장 상태로 표시하고 목록을 갱신한다.
	if (!std::isfinite(metres) || metres < 1.f || metres > 1000.f)
	{
		return;
	}

	for (auto& job : m_State->jobs)
	{
		if (job.view.lodDistanceMeters != metres)
		{
			job.view.lodDistanceMeters = metres;
			job.view.saved = false;
		}
	}

	m_State->Refresh();
}

void CMapModelLowPolyService::Set_Preview(bool candidate)
{
	m_State->previewCandidate = candidate;
}

// 직접 호출 · CMapModelLowPolyPanel::Render_Preview(MapModelLowPolyPanel.cpp)
// state.active 값이 state.jobs.size() 이상인 경우 nullptr를 반환한다. 입력 width와 height를 preview->Render에 전달한다.
ID3D11ShaderResourceView* CMapModelLowPolyService::Render_Preview(uint32_t width, uint32_t height)
{
	STATE& state = *m_State;

	// 판단 1. state.active를 state.jobs의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (state.active >= state.jobs.size())
	{
		return nullptr;
	}

	auto& job = state.jobs[state.active];

	if (job.sourcePreview && job.candidatePreview)
	{
		job.candidatePreview->Copy_CameraFrom(*job.sourcePreview);
	}

	CMapAssetPreview* preview = state.previewCandidate ? job.candidatePreview.get() : job.sourcePreview.get();

	// 판단 2. preview의 멤버 Render에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!preview || !preview->Has_Asset())
	{
		return nullptr;
	}

	// 판단 3. preview->Render의 성공을 전제로 preview->Get_TextureView이 이어진다. 실패 경로에서는 nullptr를 반환해 후속 단계를 중단한다.
	if (FAILED(preview->Render(width, height)))
	{
		job.view.status = preview->Get_Status();
		state.Refresh();
		return nullptr;
	}

	return preview->Get_TextureView();
}

// 활성 모델 작업과 유한한 회전 입력을 확인하고 해당 저폴리 모델의 미리보기 카메라를 공전시킨다.
void CMapModelLowPolyService::Orbit(float dx, float dy)
{
	STATE& state = *m_State;

	// 판단 1. state.active를 state.jobs의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (state.active >= state.jobs.size() || !std::isfinite(dx) || !std::isfinite(dy))
	{
		return;
	}

	auto& job = state.jobs[state.active];

	if (job.sourcePreview)
	{
		job.sourcePreview->Orbit(dx, dy);

		if (job.candidatePreview)
		{
			job.candidatePreview->Copy_CameraFrom(*job.sourcePreview);
		}
	}
}

// state.active 값이 state.jobs.size() 이상인 경우 또는 delta가 유한하지 않은 경우 이 단계에서 반환한다.
void CMapModelLowPolyService::Zoom(float delta)
{
	STATE& state = *m_State;

	// 판단 1. state.active를 state.jobs의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (state.active >= state.jobs.size() || !std::isfinite(delta))
	{
		return;
	}

	auto& job = state.jobs[state.active];

	if (job.sourcePreview)
	{
		job.sourcePreview->Zoom(delta);

		if (job.candidatePreview)
		{
			job.candidatePreview->Copy_CameraFrom(*job.sourcePreview);
		}
	}
}

bool CMapModelLowPolyService::Save_AndApply()
{
	STATE& state = *m_State;

	if (state.Busy() || state.jobs.empty())
	{
		return false;
	}

	bool success = true, savedAny = false;

	// 판단 1. 각 원본 recipe의 기존 CAS를 순차 사용한다. 복수 파일의 원자 transaction으로 설명하지 않는다.
	// 일부 성공 후 다음 파일이 충돌하면 성공한 상태와 실패한 이유를 각 모델 행에 그대로 남긴다.
	for (auto& job : state.jobs)
	{
		// 이전 저장 성공을 이번 시도의 CAS/hash 실패에 재사용하지 않는다. 파일은 Store가
		// 보존하며 UI의 saved는 이번 명시적 저장에서 성공한 현재 후보/정책만 뜻한다.
		job.view.saved = false;
		job.view.savedModelPath.clear();

		// 판단 1-1. job.ready의 멤버 built에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (job.failed || !job.ready || job.ready->generation != state.generation || !SelectionPathValid(job.selection))
		{
			job.view.status = "Generate a current candidate before saving this source.";
			success = false;
			continue;
		}

		if (!job.ready->built.report.reduced)
		{
			job.view.status = "Original geometry retained; no recipe was saved for this source.";
			continue;
		}

		auto& ready = *job.ready;
		string error;

		if (FAILED(
				CMapModelLowPolyStore::Save(
					ready.source.meshPath,
					ready.outputPath,
					ready.built.report,
					job.view.lodDistanceMeters,
					ready.recipeBaseline,
					ready.recipeBaselineExists,
					error)))
		{
			job.view.status = error;
			success = false;
			continue;
		}

		job.view.saved = true;
		job.view.savedModelPath = ready.outputPath.generic_string();
		savedAny = true;
		job.view.status = "Saved. The policy takes effect on the next level entry; world comparison remains temporary.";
		string baseline;
		bool exists = false;

		if (SUCCEEDED(CMapModelLowPolyStore::Read_Baseline(ready.source.meshPath, baseline, exists, error)))
		{
			ready.recipeBaseline = std::move(baseline);
			ready.recipeBaselineExists = exists;
		}
	}

	state.Refresh();

	return success && savedAny;
}

// 장치·컨텍스트가 유효하고 기존 비동기 작업이 진행 중이지 않을 때만 저폴리 서비스를 초기화한다.
HRESULT CMapModelLowPolyService::Initialize(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	// 판단 1. m_State->device 갱신에 필요한 device의 조건을 먼저 확인한다. !device || !context || m_State->future.valid()인
	// 경우에는 E_INVALIDARG를 반환한다.
	if (!device || !context || m_State->future.valid())
	{
		return E_INVALIDARG;
	}

	m_State->device = std::move(device);
	m_State->context = std::move(context);

	return S_OK;
}

NS_END
#endif
