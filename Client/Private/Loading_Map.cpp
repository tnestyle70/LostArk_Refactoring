#include "Loading_Map.h"
#include "Client_StdDefines.h"
#include "Loading.h"
#include "GameInstance.h"
#include "MapAssetManager.h"
#include "Loading_MapLowPoly.h"
#include "Loading_MapNavigation.h"
#include "Model.h"
#include "Navigation.h"
#include "Profiler.h"
#include "RuntimeAssetRoot.h"

NS_BEGIN(Client)

CLoading_Map::CLoading_Map(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const string& areaId,
	const MAP_LOAD_SCOPE& loadScope)
	: CLoading(move(pDevice), move(pContext)), m_AreaId(areaId), m_LoadScope(loadScope)
{
}

HRESULT CLoading_Map::Read_AreaCatalog()
{
	return m_Catalog.Load_Area(m_AreaId) ? S_OK : E_FAIL;
}

HRESULT CLoading_Map::Read_ScopedPlacements()
{
	string status;

	// 판단 1. CMapAssetManager::Apply_LoadScope도 m_ScopedPlacements를 사용하므로 먼저 Read_Placements의 결과를 확인한다.
	// 이 경우에는 E_FAIL를 반환한다.
	if (!CMapAssetManager::Read_Placements(m_Catalog, m_ScopedPlacements, status))
	{
		return E_FAIL;
	}

	CMapAssetManager::Apply_LoadScope(m_Catalog, m_LoadScope, m_ScopedPlacements);

	for (const MAP_PLACEMENT_RECORD& placement : m_ScopedPlacements)
	{
		m_RequiredAssetIds.insert(placement.assetId);
	}

	return m_RequiredAssetIds.empty() ? E_FAIL : S_OK;
}

// 한 번의 Run 동안 그룹과 원본 경로는 읽기 전용이다. 각 그룹은 m_Staged에서 자기 인덱스만 쓴다.
// 최초 오류를 본 작업은 실패를 반환한다. 다른 그룹은 남은 준비를 중단하고 Run에서 합류한다.
struct CLoading_Map::MODEL_BATCH final : public CLoading::IPreparation
{
	MODEL_BATCH(
		CLoading_Map& map,
		const vector<vector<size_t>>& geometryGroups,
		const vector<const MAP_ASSET_ENTRY*>& assets,
		const filesystem::path& root,
		const atomic_bool& cancelled,
		IModelProgress& reporter)
		: owner(map), groups(geometryGroups), entries(assets), assetRoot(root), cancellation(cancelled),
		  progress(reporter)
	{
	}

	HRESULT Prepare(size_t groupIndex) override;

	CLoading_Map& owner;
	const vector<vector<size_t>>& groups;
	const vector<const MAP_ASSET_ENTRY*>& entries;
	const filesystem::path& assetRoot;
	const atomic_bool& cancellation;
	IModelProgress& progress;
	atomic_bool failed = false;
	mutex progressMutex;
	size_t completed = 0u;
};

HRESULT CLoading_Map::Prepare_ModelPrototypes(
	CLoading::CBatch& workers, const atomic_bool& cancellation, IModelProgress& progress)
{
	const size_t requiredCount = m_LoadScope.isEnabled ? m_RequiredAssetIds.size() : m_Catalog.Get_Entries().size();
	vector<const MAP_ASSET_ENTRY*> entries;
	vector<vector<size_t>> groups;
	unordered_map<wstring, size_t> geometryGroups;
	entries.reserve(requiredCount);

	// 배치 파일의 ID를 카탈로그의 실제 메시 경로와 연결한다.
	// 같은 경로라도 재질이 다르면 원형 태그별로 별도의 출력 슬롯이 필요하다.
	// 판단 1. entries에 넣을 값은 m_Catalog.Get_Entries()의 각 항목에서 가져온다.
	for (const MAP_ASSET_ENTRY& entry : m_Catalog.Get_Entries())
	{
		if (m_LoadScope.isEnabled && !m_RequiredAssetIds.contains(entry.id))
		{
			continue;
		}

		const size_t index = entries.size();
		entries.push_back(&entry);

		const wstring key = entry.resolvedModelPath.lexically_normal().wstring();
		const auto [found, inserted] = geometryGroups.emplace(key, groups.size());

		if (inserted)
		{
			groups.emplace_back();
		}

		groups[found->second].push_back(index);
	}

	if (entries.size() != requiredCount)
	{
		return E_FAIL;
	}

	m_Staged.resize(requiredCount);

	for (size_t index = 0; index < entries.size(); ++index)
	{
		m_Staged[index].first = entries[index]->prototypeTag;
	}

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Loader.Map.Models");
	const auto assetRoot = CRuntimeAssetRoot::Get();

	MODEL_BATCH batch{*this, groups, entries, assetRoot, cancellation, progress};
	progress.Update_Progress(0u, requiredCount, {});

	const auto preparation = workers.Run(m_pDevice.Get(), groups.size(), &cancellation, batch);

	if (FAILED(preparation.result))
	{
		return preparation.result;
	}

	if (cancellation.load(memory_order_acquire))
	{
		return HRESULT_FROM_WIN32(ERROR_CANCELLED);
	}

	return batch.completed == requiredCount ? S_OK : E_FAIL;
}

HRESULT CLoading_Map::Prepare_Navigation()
{
	MAP_NAVIGATION_CONTRACT area;
	string status;

	if (!CMapNavigationContract::Resolve_Area(m_AreaId, area, status))
	{
		return E_FAIL;
	}

	if (!area.runtimeGridAvailable)
	{
		return S_OK;
	}

	f32_t maximumStepHeight = 0.f;

	// 판단 1. CNavigation::Create_NavGrid도 area를 사용하므로 먼저 Read_RuntimeStepHeight의 결과를 확인한다. 이 경우에는
	// E_FAIL를 반환한다.
	if (!CMapNavigationContract::Read_RuntimeStepHeight(area, maximumStepHeight, status))
	{
		return E_FAIL;
	}

	auto navigation = CNavigation::Create_NavGrid(m_pDevice, m_pContext, area.runtimePath.c_str(), maximumStepHeight);

	// 판단 2. navigation의 멤버 Attach_Region에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!navigation)
	{
		return E_FAIL;
	}

	// 지역별 보행 높이는 서버와 같은 게시 데이터를 읽는다. 계약과 실제 격자가 다르면 등록 전에 중단한다.
	vector<MAP_NAVIGATION_REGION> regions;

	if (!CMapNavigationContract::Read_RuntimeRegionManifest(m_AreaId, regions, status))
	{
		return E_FAIL;
	}

	for (const MAP_NAVIGATION_REGION& region : regions)
	{
		MAP_NAVIGATION_CONTRACT regionContract;
		f32_t stepHeight = 0.f;

		if (!CMapNavigationContract::Resolve_Region(m_AreaId, region.regionId, regionContract, status) ||
			!regionContract.runtimeGridAvailable ||
			!CMapNavigationContract::Read_RuntimeStepHeight(regionContract, stepHeight, status) ||
			std::abs(stepHeight - region.stepHeight) > 0.000001f)
		{
			return E_FAIL;
		}

		auto regionNavigation =
			CNavigation::Create_NavGrid(m_pDevice, m_pContext, regionContract.runtimePath.c_str(), stepHeight);

		if (!regionNavigation || FAILED(navigation->Attach_Region(move(regionNavigation))))
		{
			return E_FAIL;
		}
	}

	m_Staged.emplace_back(area.prototypeTag, move(navigation));

	return S_OK;
}

HRESULT CLoading_Map::Register_Prototypes(uint32_t levelIndex)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Loader.Map.Commit");
	if (!m_Staged.empty() && FAILED(CGameInstance::Get().Add_Prototypes(levelIndex, move(m_Staged))))
	{
		return Fail_Loading(m_AreaId, "Map prototype registration failed.");
	}

	if (m_LoadScope.isEnabled)
	{
		CMapAssetManager::Cache_LoadStage(m_AreaId, m_LoadScope, m_Catalog, m_ScopedPlacements);
	}

	return S_OK;
}

HRESULT CLoading_Map::MODEL_BATCH::Prepare(size_t groupIndex)
{
	try
	{
		// Engine::CProfilerScope workerScope(CGameInstance::Get().Get_Profiler(), "Loader.Map.ModelWorker");
		const matrix_t transform = XMMatrixScaling(0.01f, 0.01f, 0.01f);
		const CModel* geometry = nullptr;

		for (const size_t index : groups[groupIndex])
		{
			if (failed.load(memory_order_acquire))
			{
				return S_OK;
			}

			if (cancellation.load(memory_order_acquire))
			{
				return HRESULT_FROM_WIN32(ERROR_CANCELLED);
			}

			const MAP_ASSET_ENTRY& entry = *entries[index];
			Engine::MODEL_ASSET_LOAD_DESC loadDesc;
			loadDesc.assetRoot = assetRoot;
			loadDesc.meshPath = entry.resolvedModelPath;
			loadDesc.materialOverrides = entry.materialOverrides;

			// 첫 항목이 기하를 만들고 같은 경로의 다음 항목은 재질만 바꾼다. 원형은 등록 시점까지 m_Staged에 남는다.
			auto model =
				geometry ? CModel::Create_MaterialVariant(*geometry, loadDesc)
						 : CMapModelLowPolyStore::Create_Model(owner.m_pDevice, owner.m_pContext, loadDesc, transform);

			// 판단 1. 같은 기하 그룹에서는 만들어 둔 모델을 바탕으로 재질 변형을 생성한다. 한 모델이라도 실패하거나 취소가 들어오면 다음 항목 준비를 계속하지 않는다.
			if (!model)
			{
				failed.store(true, memory_order_release);
				return E_FAIL;
			}

			if (!geometry)
			{
				geometry = model.get();
			}

			owner.m_Staged[index].second = move(model);
			{
				scoped_lock progressLock(progressMutex);
				++completed;
				progress.Update_Progress(completed, entries.size(), entry.id);
			}
		}

		return S_OK;
	}
	catch (...)
	{
		failed.store(true, memory_order_release);
		throw;
	}
}

NS_END
