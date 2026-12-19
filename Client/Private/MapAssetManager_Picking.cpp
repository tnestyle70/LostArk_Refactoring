#include "MapAssetManager.h"
#include "MapAssetObject.h"
#include "GameInstance.h"
#include "Model.h"
#include "Profiler.h"

// 배치의 월드 경계를 계산하고 이동·검사 광선에 가장 가까운 표면과 원본 배치를 찾는다.
NS_BEGIN(Client)

bool_t CMapAssetManager::Try_PickMovementSurface(
	const float3_t& rayOrigin, const float3_t& rayDirection, float3_t& outPosition) const
{
	if (!Is_FiniteVector(rayOrigin) || !Is_FiniteVector(rayDirection) ||
		CGameInstance::Get().Is_SceneEnvironmentReplaced())
	{
		return false;
	}

	const vector_t ray = XMLoadFloat3(&rayDirection);
	const f32_t length = XMVectorGetX(XMVector3Length(ray));

	// 판단 1. length가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(length) || length <= 1.e-8f)
	{
		return false;
	}

	float3_t direction{};

	XMStoreFloat3(&direction, ray / length);

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Picking.CpuMap");
	f32_t nearest = (numeric_limits<f32_t>::max)();
	bool_t hit = false;

	// 판단 2. 각 배치가 현재 인스턴스 행렬과 숨김 상태를 소유한다. 배치 안의 연속된
	// 인스턴스를 검사해 각 배치 레코드를 맵에서 다시 찾는 비용을 피한다.
	for (const auto& entry : m_StaticBatches)
	{
		f32_t distance = nearest;

		if (entry.object && entry.object->Try_PickMovementSurface(rayOrigin, direction, nearest, distance) &&
			distance < nearest)
		{
			nearest = distance;
			hit = true;
		}
	}

	for (const auto& entry : m_Placements)
	{
		f32_t distance = nearest;

		if (entry.object && entry.object->Try_PickMovementSurface(rayOrigin, direction, nearest, distance) &&
			distance < nearest)
		{
			nearest = distance;
			hit = true;
		}
	}

	if (!hit || !std::isfinite(nearest) || nearest < 0.f)
	{
		return false;
	}

	float3_t position{};

	XMStoreFloat3(&position, XMLoadFloat3(&rayOrigin) + XMLoadFloat3(&direction) * nearest);

	if (!Is_FiniteVector(position))
	{
		return false;
	}

	outPosition = position;

	return true;
}
#ifdef _DEBUG
// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
// 정적 청크 목록에서 청크별 표시 상태와 진단 정보를 읽어 디버그 행 목록으로 만든다.
vector<MAP_CHUNK_DEBUG_ROW> CMapAssetManager::Get_ChunkDebugRows() const
{
	vector<MAP_CHUNK_DEBUG_ROW> rows;
	rows.reserve(m_StaticChunks.size());

	for (size_t i = 0u; i < m_StaticChunks.size(); ++i)
	{
		rows.push_back(m_StaticChunks[i]->Get_DebugRow(static_cast<uint32_t>(i + 1u)));
	}

	return rows;
}

// m_Catalog, m_Placements, m_StaticBatches를 Try_PickInspectionSurface에 전달해 얻은 결과를 반환한다.
bool_t CMapAssetManager::Try_PickInspectionSurface(
	const float3_t& rayOrigin, const float3_t& rayDirection, MAP_WORLD_MESH_PICK& outSelection) const
{
	return Try_PickInspectionSurface(m_Catalog, m_Placements, m_StaticBatches, rayOrigin, rayDirection, outSelection);
}

// 독립 MapTool도 실제 object/batch의 불변 triangle BVH를 조회한다.
// 출력은 nearest hit와 catalog identity를 모두 확인한 마지막 단계에서만 교체한다.
bool_t CMapAssetManager::Try_PickInspectionSurface(
	const CMapAssetCatalog& catalog,
	span<const MAP_RUNTIME_PLACED_ENTRY> placements,
	span<const MAP_RUNTIME_STATIC_BATCH_ENTRY> batches,
	const float3_t& rayOrigin,
	const float3_t& rayDirection,
	MAP_WORLD_MESH_PICK& outSelection)
{
	if (!Is_FiniteVector(rayOrigin) || !Is_FiniteVector(rayDirection) ||
		CGameInstance::Get().Is_SceneEnvironmentReplaced())
	{
		return false;
	}

	const vector_t raw = XMLoadFloat3(&rayDirection);
	const f32_t lengthSquared = XMVectorGetX(XMVector3LengthSq(raw));

	// 판단 1. lengthSquared가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(lengthSquared) || lengthSquared <= 0.0000000001f)
	{
		return false;
	}

	float3_t direction;

	XMStoreFloat3(&direction, XMVector3Normalize(raw));

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Picking.InspectMapMesh");
	f32_t nearest = (numeric_limits<f32_t>::max)();
	MAP_WORLD_MESH_PICK selected;
	bool_t hit = false;

	for (const auto& batch : batches)
	{
		f32_t distance = nearest;
		uint64_t placement = 0u;
		uint32_t mesh = 0u;
		string material;

		if (batch.object &&
			batch.object
				->Try_PickInspectionSurface(rayOrigin, direction, nearest, distance, placement, mesh, material) &&
			distance < nearest)
		{
			nearest = distance;
			selected.placementId = placement;
			selected.meshIndex = mesh;
			selected.materialName = std::move(material);
			hit = true;
		}
	}

	for (const auto& entry : placements)
	{
		f32_t distance = nearest;
		uint32_t mesh = 0u;
		string material;

		if (entry.object &&
			entry.object->Try_PickInspectionSurface(rayOrigin, direction, nearest, distance, mesh, material) &&
			distance < nearest)
		{
			nearest = distance;
			selected.placementId = entry.record.placementId;
			selected.meshIndex = mesh;
			selected.materialName = std::move(material);
			hit = true;
		}
	}

	if (!hit)
	{
		return false;
	}

	auto found = placements.begin();

	for (; found != placements.end(); ++found)
	{
		if (found->record.placementId == selected.placementId)
		{
			break;
		}
	}

	// 판단 2. placements의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == placements.end())
	{
		return false;
	}

	const auto* asset = catalog.Find(found->record.assetId);

	// 판단 3. asset의 멤버 modelRelativePath에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!asset)
	{
		return false;
	}

	XMStoreFloat3(&selected.hitPosition, XMLoadFloat3(&rayOrigin) + XMLoadFloat3(&direction) * nearest);

	if (!Is_FiniteVector(selected.hitPosition))
	{
		return false;
	}

	selected.areaId = catalog.Get_AreaId();
	selected.sourcePlacementId = found->record.sourcePlacementId;
	selected.sourceLevel = found->record.sourceLevel;
	selected.assetId = found->record.assetId;
	selected.modelAssetId = asset->modelRelativePath.generic_string();
	outSelection = std::move(selected);

	return true;
}
#endif
// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Ready_Layer_Camera
// minimum 값을 인자 outMinimum에 기록한다.
bool_t CMapAssetManager::Try_Get_PlacementBounds(float3_t& outMinimum, float3_t& outMaximum) const
{
	bool_t hasBounds = false;
	float3_t minimum{};
	float3_t maximum{};

	// 판단 1. m_Placements에는 개별 적용 대상이 들어 있다. minimum.x 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const MAP_RUNTIME_PLACED_ENTRY& entry : m_Placements)
	{
		const MAP_ASSET_ENTRY* asset = m_Catalog.Find(entry.record.assetId);

		if (!entry.record.visible || nullptr == asset ||
			MAP_ASSET_RENDER_MODE::BACKGROUND == asset->renderProfile.renderMode ||
			!Is_FiniteVector(entry.record.position))
		{
			continue;
		}

		if (!hasBounds)
		{
			minimum = entry.record.position;
			maximum = entry.record.position;
			hasBounds = true;
			continue;
		}

		minimum.x = (std::min)(minimum.x, entry.record.position.x);
		minimum.y = (std::min)(minimum.y, entry.record.position.y);
		minimum.z = (std::min)(minimum.z, entry.record.position.z);
		maximum.x = (std::max)(maximum.x, entry.record.position.x);
		maximum.y = (std::max)(maximum.y, entry.record.position.y);
		maximum.z = (std::max)(maximum.z, entry.record.position.z);
	}

	if (!hasBounds)
	{
		return false;
	}

	outMinimum = minimum;
	outMaximum = maximum;

	return true;
}
// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Request_SelectedFocus
bool_t CMapAssetManager::Try_Get_PlacementWorldBounds(
	const MAP_ASSET_ENTRY& asset,
	const shared_ptr<Engine::CModel>& model,
	const MAP_PLACEMENT_RECORD& record,
	float3_t& outMinimum,
	float3_t& outMaximum)
{
	float4x4_t placementWorld{};

	// 판단 1. Get_LocalBoundsMin 호출에 필요한 model의 조건을 먼저 확인한다. !Compute_PlacementWorld(asset, model, record,
	// placementWorld)인 경우에는 false를 반환한다.
	if (!Compute_PlacementWorld(asset, model, record, placementWorld))
	{
		return false;
	}

	const matrix_t world = XMLoadFloat4x4(&placementWorld);
	const float3_t& minimum = model->Get_LocalBoundsMin();
	const float3_t& maximum = model->Get_LocalBoundsMax();
	float3_t worldMinimum{};
	float3_t worldMaximum{};

	for (uint32_t corner = 0u; corner < 8u; ++corner)
	{
		const vector_t local = XMVectorSet(
			0u == (corner & 1u) ? minimum.x : maximum.x,
			0u == (corner & 2u) ? minimum.y : maximum.y,
			0u == (corner & 4u) ? minimum.z : maximum.z,
			1.f);
		float3_t transformed{};

		XMStoreFloat3(&transformed, XMVector3TransformCoord(local, world));

		if (!Is_FiniteVector(transformed))
		{
			return false;
		}

		if (0u == corner)
		{
			worldMinimum = transformed;
			worldMaximum = transformed;
			continue;
		}

		worldMinimum.x = (std::min)(worldMinimum.x, transformed.x);
		worldMinimum.y = (std::min)(worldMinimum.y, transformed.y);
		worldMinimum.z = (std::min)(worldMinimum.z, transformed.z);
		worldMaximum.x = (std::max)(worldMaximum.x, transformed.x);
		worldMaximum.y = (std::max)(worldMaximum.y, transformed.y);
		worldMaximum.z = (std::max)(worldMaximum.z, transformed.z);
	}

	outMinimum = worldMinimum;
	outMaximum = worldMaximum;

	return true;
}

// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Refresh_Outline
// assetId를 키로 modelCache에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
shared_ptr<Engine::CModel> CMapAssetManager::Find_PlacementModel(
	const uint32_t levelIndex,
	const CMapAssetCatalog& catalog,
	const string& assetId,
	unordered_map<string, shared_ptr<Engine::CModel>>& modelCache)
{
	const auto cached = modelCache.find(assetId);

	// 판단 1. cached가 modelCache의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
	if (cached != modelCache.end())
	{
		return cached->second;
	}

	const MAP_ASSET_ENTRY* asset = catalog.Find(assetId);

	// 판단 2. asset의 멤버 prototypeTag에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == asset)
	{
		return nullptr;
	}

	shared_ptr<Engine::CModel> model =
		dynamic_pointer_cast<Engine::CModel>(CGameInstance::Get().Clone_Prototype(levelIndex, asset->prototypeTag));

	modelCache.emplace(assetId, model);

	return model;
}

// 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Complete_Pick
bool_t CMapAssetManager::Try_Resolve_PickedPlacement(
	const uint32_t levelIndex,
	const CMapAssetCatalog& catalog,
	const vector<MAP_RUNTIME_PLACED_ENTRY>& placements,
	unordered_map<string, shared_ptr<Engine::CModel>>& modelCache,
	const float3_t& worldPoint,
	uint64_t& outPlacementId,
	size_t& outContainingCount)
{
	if (!Is_FiniteVector(worldPoint))
	{
		return false;
	}

	/* 피킹한 픽셀은 그려진 표면 위에 있으므로 소유 배치의 경계 안에 있어야
	   한다. 래스터화 오차만 허용하도록 미터 단위 여유를 둔다. */
	constexpr f32_t PICK_EPSILON = 0.05f;
	const vector_t point = XMLoadFloat3(&worldPoint);
	uint64_t containedId = 0u;
	f32_t containedVolume = numeric_limits<f32_t>::infinity();
	size_t containedCount = 0u;
	uint64_t sphereId = 0u;
	f32_t sphereDistance = numeric_limits<f32_t>::infinity();

	for (const MAP_RUNTIME_PLACED_ENTRY& entry : placements)
	{
		const MAP_ASSET_ENTRY* asset = catalog.Find(entry.record.assetId);
		bool_t visible = false;

		/* 배경은 무대 전체를 감싸고 숨긴 객체는 픽셀에 보이지
		   않으므로 둘 다 피킹 후보에서 제외한다. */
		// 판단 1. Find_PlacementModel도 entry를 사용하므로 먼저 Try_GetRuntimeVisible의 결과를 확인한다. 이 항목은 건너뛴다.
		if (nullptr == asset || MAP_ASSET_RENDER_MODE::BACKGROUND == asset->renderProfile.renderMode ||
			!Try_GetRuntimeVisible(entry, visible) || !visible)
		{
			continue;
		}

		const shared_ptr<Engine::CModel> model =
			Find_PlacementModel(levelIndex, catalog, entry.record.assetId, modelCache);
		float4x4_t placementWorld{};

		// 판단 2. model의 멤버 Get_LocalBoundsMin에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == model || !Compute_PlacementWorld(*asset, model, entry.record, placementWorld))
		{
			continue;
		}

		const matrix_t world = XMLoadFloat4x4(&placementWorld);
		vector_t determinant{};
		const matrix_t inverse = XMMatrixInverse(&determinant, world);
		const f32_t determinantValue = XMVectorGetX(determinant);

		// 판단 3. determinantValue가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(determinantValue) || std::abs(determinantValue) < 0.000001f)
		{
			continue;
		}

		float3_t local{};

		XMStoreFloat3(&local, XMVector3TransformCoord(point, inverse));

		if (!Is_FiniteVector(local))
		{
			continue;
		}

		const float3_t& minimum = model->Get_LocalBoundsMin();
		const float3_t& maximum = model->Get_LocalBoundsMax();
		const float3_t& scale = entry.record.signedScale;
		const float3_t epsilon(
			PICK_EPSILON / (std::max)(std::abs(scale.x), 0.000001f),
			PICK_EPSILON / (std::max)(std::abs(scale.y), 0.000001f),
			PICK_EPSILON / (std::max)(std::abs(scale.z), 0.000001f));

		if (local.x >= minimum.x - epsilon.x && local.x <= maximum.x + epsilon.x && local.y >= minimum.y - epsilon.y &&
			local.y <= maximum.y + epsilon.y && local.z >= minimum.z - epsilon.z && local.z <= maximum.z + epsilon.z)
		{
			++containedCount;

			const f32_t volume = (maximum.x - minimum.x) * (maximum.y - minimum.y) * (maximum.z - minimum.z) *
								 std::abs(scale.x * scale.y * scale.z);

			if (volume < containedVolume)
			{
				containedVolume = volume;
				containedId = entry.record.placementId;
			}

			continue;
		}

		if (0u != containedCount)
		{
			continue;
		}

		/* 지금까지 점을 포함한 상자가 없으므로 대체 후보로 가장 가까운 경계 구를 기록한다. */
		FMapStaticInstance instance{};

		if (FAILED(Build_StaticInstance(*asset, model, entry.record, instance)))
		{
			continue;
		}

		const f32_t distance =
			XMVectorGetX(XMVector3Length(XMVectorSubtract(point, XMLoadFloat3(&instance.WorldBoundsCenter))));

		if (std::isfinite(distance) && distance <= instance.WorldBoundsRadius && distance < sphereDistance)
		{
			sphereDistance = distance;
			sphereId = entry.record.placementId;
		}
	}

	if (0u != containedCount)
	{
		outPlacementId = containedId;
		outContainingCount = containedCount;
		return true;
	}

	if (0u != sphereId)
	{
		outPlacementId = sphereId;
		outContainingCount = 0u;
		return true;
	}

	return false;
}

NS_END
