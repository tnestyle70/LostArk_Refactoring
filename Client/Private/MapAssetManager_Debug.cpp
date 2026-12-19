#include "MapAssetManager.h"
#include "Client_StdDefines.h"

#ifdef _DEBUG

#include "Loading_MapPlacement.h"
#include "MapAssetObject.h"
#include "GameInstance.h"
#include "Model.h"

// 편집기 미리보기 후보를 먼저 검증하고, 적용에 실패하면 이전 배치와 표시 상태를 보존한다.
NS_BEGIN(Client)

static bool Has_GeometryDigest(const array<uint8_t, 32>& digest)
{
	// 판단 1. digest의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (uint8_t value : digest)
	{
		if (value != 0u)
		{
			return true;
		}
	}

	return false;
}

bool_t CMapAssetManager::Is_DebugPreviewPlacement(uint64_t placementId) const
{
	return ranges::find(m_DebugPreviewIds, placementId) != m_DebugPreviewIds.end();
}

void CMapAssetManager::Rollback_DebugPlacementPreview(
	const vector<size_t>& hiddenIndices,
	const vector<bool_t>& priorVisibility,
	vector<MAP_RUNTIME_PLACED_ENTRY>& staged,
	vector<MAP_RUNTIME_STATIC_BATCH_ENTRY>& batches)
{
	// 판단 1. 어느 단계에서 실패하더라도 원래의 가시성을 먼저 복구한 뒤 후보 객체만 레이어에서 내린다.
	for (size_t i = 0; i < hiddenIndices.size(); ++i)
	{
		(void)Set_RuntimeVisible(m_Placements[hiddenIndices[i]], priorVisibility[i]);
	}

	Remove_PlacementRuntime(m_iLevelIndex, staged, batches);
}

// 대표 호출 위치 · CMapAssetManager::Clear
// m_DebugLowPolyBatches를 비우고 m_iDebugLowPolyLease 값을 0u로 되돌린다.
void CMapAssetManager::Reset_DebugLowPolyPreview() noexcept
{
	for (const auto& owner : m_DebugLowPolyBatches)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto batch = owner.lock())
		{
			batch->Apply_DebugLowPolyPreview({}, true);
		}
	}

	m_DebugLowPolyBatches.clear();
	m_iDebugLowPolyLease = 0u;
}

// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
bool_t CMapAssetManager::Replace_DebugLowPolyPreview(
	uint64_t runtimeGeneration,
	const vector<MAP_DEBUG_LOW_POLY_PREVIEW_ENTRY>& entries,
	bool useCandidate,
	uint64_t& outLease,
	string& outStatus)
{
	if (runtimeGeneration != m_iDebugRuntimeGeneration || m_iLevelIndex >= ETOUI(LEVEL::END))
	{
		outStatus = "World preview rejected: map generation changed.";
		return false;
	}

	if (entries.empty() || entries.size() > 256u)
	{
		outStatus = "World preview needs 1 to 256 static placements.";
		return false;
	}

	// CMapAssetManager::Replace_DebugLowPolyPreview의 staged에서 owner, models를 함께 보관한다.
	struct STAGED_BATCH
	{
		shared_ptr<CMapStaticBatchObject> owner;
		vector<shared_ptr<Engine::CModel>> models;
	};

	try
	{
		vector<STAGED_BATCH> staged;
		unordered_set<uint64_t> ids;
		vector<weak_ptr<CMapStaticBatchObject>> owners;

		for (const auto& requested : entries)
		{
			// 판단 1. ids의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!requested.placementId || !requested.candidateModel || !ids.insert(requested.placementId).second)
			{
				outStatus = "World preview rejected: missing candidate or duplicate placement ID.";
				return false;
			}

			auto placed = m_Placements.begin();

			for (; placed != m_Placements.end(); ++placed)
			{
				if (placed->record.placementId == requested.placementId)
				{
					break;
				}
			}

			// 판단 2. m_Placements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (placed == m_Placements.end() || placed->record.assetId != requested.assetId || !placed->batch)
			{
				outStatus = "World preview rejected: placement identity changed or is not a static batch.";
				return false;
			}

			const auto& batch = placed->batch;
			const auto slot = ranges::find(batch->m_Instances, requested.placementId, &FMapStaticInstance::PlacementId);

			// 판단 3. batch->m_pModelCom의 멤버 Get_GeometryPayloadSha256에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (slot == batch->m_Instances.end() || !batch->m_pModelCom)
			{
				outStatus = "World preview rejected: static instance is unavailable.";
				return false;
			}

			if (!Has_GeometryDigest(requested.sourceGeometryPayloadSha256) ||
				!Has_GeometryDigest(requested.sourceGeometryMetadataIdentitySha256))
			{
				outStatus =
					"World preview rejected: source has no geometry identity metadata; generate/save remain available.";
				return false;
			}

			if (batch->m_pModelCom->Get_GeometryPayloadSha256() != requested.sourceGeometryPayloadSha256 ||
				batch->m_pModelCom->Get_GeometryMetadataIdentitySha256() !=
					requested.sourceGeometryMetadataIdentitySha256)
			{
				outStatus =
					"World preview rejected: loaded source geometry differs from the generated candidate source.";
				return false;
			}

			if (!batch->m_pModelCom->Validate_StaticGeometryReplacement(*requested.candidateModel, outStatus))
			{
				return false;
			}

			auto found = ranges::find(staged, batch, &STAGED_BATCH::owner);

			// 판단 4. staged의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 staged에 결과를 추가한다.
			if (found == staged.end())
			{
				staged.push_back({batch, vector<shared_ptr<Engine::CModel>>(batch->m_Instances.size())});
				found = staged.end() - 1;
				owners.push_back(batch);
			}

			found->models[static_cast<size_t>(slot - batch->m_Instances.begin())] = requested.candidateModel;
		}

		// 실패 가능한 할당·검증은 여기까지다. 이전 overlay를 제거한 뒤 준비된 배열만 move한다.
		string successStatus =
			"World geometry preview active; affected batches use CPU color draws. Shadow and picking use source geometry.";

		Reset_DebugLowPolyPreview();

		for (auto& row : staged)
		{
			row.owner->Apply_DebugLowPolyPreview(std::move(row.models), useCandidate);
		}

		m_DebugLowPolyBatches = std::move(owners);

		if (++m_iDebugLowPolyNextLease == 0u)
		{
			++m_iDebugLowPolyNextLease;
		}

		m_iDebugLowPolyLease = m_iDebugLowPolyNextLease;
		outLease = m_iDebugLowPolyLease;
		outStatus = std::move(successStatus);
		return true;
	}
	catch (const exception& error)
	{
		outStatus = string("World preview preparation failed: ") + error.what();
		return false;
	}
}

// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
// 해당 검증에서 처리를 중단할 때 outStatus에 “World preview mode rejected: selection lease changed.”를 기록하고 해당 요청을 종료한다.
bool_t CMapAssetManager::Set_DebugLowPolyPreviewMode(
	uint64_t runtimeGeneration, uint64_t lease, bool useCandidate, string& outStatus)
{
	if (runtimeGeneration != m_iDebugRuntimeGeneration || !lease || lease != m_iDebugLowPolyLease)
	{
		outStatus = "World preview mode rejected: selection lease changed.";
		return false;
	}

	outStatus = useCandidate ? "World comparison: candidate geometry." : "World comparison: source LOD0 geometry.";

	for (const auto& owner : m_DebugLowPolyBatches)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto batch = owner.lock())
		{
			batch->m_bDebugLowPolyCandidate = useCandidate;
		}
	}

	return true;
}

// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Stop_ModelLowPolyPreview
// 해당 검증에서 처리를 중단할 때 outStatus에 “World preview restore ignored: selection lease changed.”를 기록하고 해당 요청을 종료한다.
bool_t CMapAssetManager::Clear_DebugLowPolyPreview(uint64_t runtimeGeneration, uint64_t lease, string& outStatus)
{
	if (runtimeGeneration != m_iDebugRuntimeGeneration || !lease || lease != m_iDebugLowPolyLease)
	{
		outStatus = "World preview restore ignored: selection lease changed.";
		return false;
	}

	outStatus = "World geometry preview restored.";
	Reset_DebugLowPolyPreview();

	return true;
}

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ApplyFloorSwap
bool_t CMapAssetManager::Replace_DebugPlacementPreview(
	const vector<MAP_DEBUG_PLACEMENT_PREVIEW>& previews,
	const vector<string>& hiddenSourcePlacementIds,
	string& outStatus)
{
	if (m_iLevelIndex >= ETOUI(LEVEL::END) || previews.empty() || previews.size() > 64u ||
		hiddenSourcePlacementIds.empty())
	{
		outStatus = "Preview requires a loaded map, placements, and explicit hidden source IDs.";
		return false;
	}

	if (!m_DebugHiddenPlacements.empty())
	{
		if (hiddenSourcePlacementIds.size() != m_DebugHiddenPlacements.size() ||
			!ranges::equal(
				hiddenSourcePlacementIds,
				m_DebugHiddenPlacements,
				{},
				std::identity{},
				&DEBUG_HIDDEN_PLACEMENT::sourcePlacementId))
		{
			outStatus = "Restore the current preview before changing its hidden source IDs.";
			return false;
		}
	}

	vector<DEBUG_HIDDEN_PLACEMENT> hidden = m_DebugHiddenPlacements;
	vector<size_t> hiddenIndices;
	vector<bool_t> priorVisibility;
	unordered_set<string> hiddenIds;

	// 판단 1. hiddenIndices에 넣을 값은 hiddenSourcePlacementIds의 각 항목에서 가져온다.
	for (const string& sourceId : hiddenSourcePlacementIds)
	{
		// 판단 1-1. hiddenIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (sourceId.empty() || !hiddenIds.insert(sourceId).second)
		{
			outStatus = "Preview hidden source IDs must be nonempty and unique.";
			return false;
		}

		size_t index = m_Placements.size();

		for (size_t i = 0; i < m_Placements.size(); ++i)
		{
			if (!Is_DebugPreviewPlacement(m_Placements[i].record.placementId) &&
				m_Placements[i].record.sourcePlacementId == sourceId)
			{
				// 판단 1-2. index가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
				if (index != m_Placements.size())
				{
					outStatus = "Preview target source ID is ambiguous: " + sourceId;
					return false;
				}

				index = i;
			}
		}

		bool_t visible = false;

		// 판단 1-3. priorVisibility.push_back도 visible를 사용하므로 먼저 Try_GetRuntimeVisible의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (index == m_Placements.size() || !Try_GetRuntimeVisible(m_Placements[index], visible))
		{
			outStatus = "Preview target is missing or has no visibility consumer: " + sourceId;
			return false;
		}

		hiddenIndices.push_back(index);
		priorVisibility.push_back(visible);

		if (m_DebugHiddenPlacements.empty())
		{
			hidden.push_back(
				{m_Placements[index].record.placementId, sourceId, m_Placements[index].record.visible, visible});
		}
	}

	unordered_set<uint64_t> usedIds;
	unordered_set<string> usedSourceIds;

	for (const auto& entry : m_Placements)
	{
		if (!Is_DebugPreviewPlacement(entry.record.placementId))
		{
			usedIds.insert(entry.record.placementId);
			usedSourceIds.insert(entry.record.sourcePlacementId);
		}
	}

	for (const auto& preview : previews)
	{
		// 판단 2. usedIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!CMapPlacementDocument::Is_Valid(preview.record, m_Catalog) ||
			!usedIds.insert(preview.record.placementId).second ||
			!usedSourceIds.insert(preview.record.sourcePlacementId).second)
		{
			outStatus = "Preview placement is invalid or collides with an existing stable ID.";
			return false;
		}
	}

	string committedStatus = "Preview committed; source placements and their baked lighting remain unchanged.";
	vector<MAP_RUNTIME_PLACED_ENTRY> staged;
	vector<MAP_RUNTIME_STATIC_BATCH_ENTRY> noBatches;
	vector<MAP_RUNTIME_PLACED_ENTRY> committed;
	vector<MAP_RUNTIME_PLACED_ENTRY> previous;
	vector<uint64_t> ids;

	try
	{
		staged.reserve(previews.size());
		ids.reserve(previews.size());
		committed.reserve(m_Placements.size() + previews.size());
		previous.reserve(m_DebugPreviewIds.size());

		for (const auto& entry : m_Placements)
		{
			if (Is_DebugPreviewPlacement(entry.record.placementId))
			{
				previous.push_back(entry);
			}
			else
			{
				committed.push_back(entry);
			}
		}

		for (const auto& preview : previews)
		{
			MAP_PLACEMENT_RECORD record = preview.record;
			record.visible = false;
			staged.emplace_back();

			if (!Create_Placement(
					m_iLevelIndex,
					m_Catalog,
					record,
					staged.back(),
					m_FrustumCulling,
					preview.materialOverrides.empty() ? nullptr : &preview.materialOverrides))
			{
				Remove_PlacementRuntime(m_iLevelIndex, staged, noBatches);
				outStatus = "Preview material/object creation failed; previous selection retained: " + record.assetId;
				return false;
			}

			staged.back().record.visible = preview.record.visible;
			ids.push_back(record.placementId);
			committed.push_back(staged.back());
		}

		for (auto& entry : committed)
		{
			if (hiddenIds.count(entry.record.sourcePlacementId))
			{
				entry.record.visible = false;
			}
		}
	}
	catch (const exception& error)
	{
		Remove_PlacementRuntime(m_iLevelIndex, staged, noBatches);
		outStatus = string("Preview staging failed; previous selection retained: ") + error.what();
		return false;
	}

	for (const size_t index : hiddenIndices)
	{
		if (!Set_RuntimeVisible(m_Placements[index], false))
		{
			Rollback_DebugPlacementPreview(hiddenIndices, priorVisibility, staged, noBatches);
			outStatus = "Preview visibility commit failed; previous selection retained.";
			return false;
		}
	}

	for (auto& entry : staged)
	{
		if (!Set_RuntimeVisible(entry, entry.record.visible))
		{
			Rollback_DebugPlacementPreview(hiddenIndices, priorVisibility, staged, noBatches);
			outStatus = "Preview activation failed; previous selection retained.";
			return false;
		}
	}

	/* 레이어에서 제거해도 이번 프레임의 렌더 큐에 객체가 남아 있을 수 있다. */
	for (auto& entry : previous)
	{
		(void)Set_RuntimeVisible(entry, false);
	}

	Remove_PlacementRuntime(m_iLevelIndex, previous, noBatches);
	m_Placements.swap(committed);
	m_DebugPreviewIds.swap(ids);
	m_DebugHiddenPlacements.swap(hidden);
	outStatus.swap(committedStatus);

	return true;
}

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ResetFloorSwap
// m_DebugPreviewIds, m_DebugHiddenPlacements에 보관한 항목을 비운다.
bool_t CMapAssetManager::Clear_DebugPlacementPreview(string& outStatus)
{
	if (m_DebugPreviewIds.empty())
	{
		outStatus = "Original central floor is active.";
		return true;
	}

	vector<size_t> indices;
	vector<bool_t> previousVisibility;

	// 판단 1. indices에 넣을 값은 m_DebugHiddenPlacements의 각 항목에서 가져온다.
	for (const auto& hidden : m_DebugHiddenPlacements)
	{
		auto found = m_Placements.begin();

		for (; found != m_Placements.end(); ++found)
		{
			if (found->record.placementId == hidden.placementId)
			{
				break;
			}
		}

		bool_t visible = false;

		// 판단 1-1. previousVisibility.push_back도 visible를 사용하므로 먼저 Try_GetRuntimeVisible의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (found == m_Placements.end() || !Try_GetRuntimeVisible(*found, visible))
		{
			outStatus = "Cannot restore the missing original central placement; preview retained.";
			return false;
		}

		indices.push_back(static_cast<size_t>(found - m_Placements.begin()));
		previousVisibility.push_back(visible);
	}

	string restoredStatus = "Original central floor and star restored.";

	for (size_t i = 0; i < indices.size(); ++i)
	{
		if (!Set_RuntimeVisible(m_Placements[indices[i]], m_DebugHiddenPlacements[i].runtimeVisible))
		{
			for (size_t j = 0; j < indices.size(); ++j)
			{
				(void)Set_RuntimeVisible(m_Placements[indices[j]], previousVisibility[j]);
			}

			outStatus = "Original visibility restore failed; preview retained.";
			return false;
		}
	}

	for (size_t i = 0; i < indices.size(); ++i)
	{
		m_Placements[indices[i]].record.visible = m_DebugHiddenPlacements[i].recordVisible;
	}

	// 판단 2. m_Placements에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 iter에 이어 받는다.
	for (auto iter = m_Placements.begin(); iter != m_Placements.end();)
	{
		if (m_DebugPreviewIds.end() ==
			std::find(m_DebugPreviewIds.begin(), m_DebugPreviewIds.end(), iter->record.placementId))
		{
			++iter;
			continue;
		}

		if (iter->object)
		{
			iter->object->Set_Visible(false);
			CGameInstance::Get().Remove_GameObject_from_Layer(m_iLevelIndex, iter->layerTag, iter->object);
		}

		iter = m_Placements.erase(iter);
	}

	m_DebugPreviewIds.clear();
	m_DebugHiddenPlacements.clear();
	outStatus.swap(restoredStatus);

	return true;
}

// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Set_ReferencePhaseProxyVisible
bool_t CMapAssetManager::Set_DebugSourceLevelVisible(
	const string& sourceLevel, const bool_t visible, const size_t expectedPlacementCount)
{
	if (sourceLevel.empty() || 0u == expectedPlacementCount)
	{
		return false;
	}

	vector<MAP_RUNTIME_PLACED_ENTRY*> matches;

	// 판단 1. matches에 넣을 값은 m_Placements의 각 항목에서 가져온다.
	for (MAP_RUNTIME_PLACED_ENTRY& entry : m_Placements)
	{
		if (entry.record.sourceLevel == sourceLevel)
		{
			matches.push_back(&entry);
		}
	}

	if (matches.size() != expectedPlacementCount)
	{
		return false;
	}

	for (MAP_RUNTIME_PLACED_ENTRY* entry : matches)
	{
		if (nullptr == entry || !Set_RuntimeVisible(*entry, visible))
		{
			/* 디버그 대체 표시는 그룹 전체가 준비될 때만 적용한다.
			일부만 준비되면 원래 표시 플래그를 모두 복원한다. */
			for (MAP_RUNTIME_PLACED_ENTRY* rollback : matches)
			{
				// 판단 2. rollback의 참조를 얻은 경우에만 멤버 record에 접근한다.
				if (nullptr != rollback)
				{
					(void)Set_RuntimeVisible(*rollback, rollback->record.visible);
				}
			}

			return false;
		}
	}

	return true;
}

// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Set_ReferencePhaseProxyVisible
// sourceLevel가 비어 있는 경우 또는 0u 값이 expectedPlacementCount와 같은 경우 false를 반환한다.
bool_t CMapAssetManager::Restore_DebugSourceLevelVisibility(
	const string& sourceLevel, const size_t expectedPlacementCount)
{
	if (sourceLevel.empty() || 0u == expectedPlacementCount)
	{
		return false;
	}

	vector<MAP_RUNTIME_PLACED_ENTRY*> matches;

	// 판단 1. matches에 넣을 값은 m_Placements의 각 항목에서 가져온다.
	for (MAP_RUNTIME_PLACED_ENTRY& entry : m_Placements)
	{
		if (entry.record.sourceLevel == sourceLevel)
		{
			matches.push_back(&entry);
		}
	}

	if (matches.size() != expectedPlacementCount)
	{
		return false;
	}

	bool_t restored = true;

	for (MAP_RUNTIME_PLACED_ENTRY* entry : matches)
	{
		if (nullptr == entry || !Set_RuntimeVisible(*entry, entry->record.visible))
		{
			restored = false;
		}
	}

	return restored;
}

NS_END

#endif
