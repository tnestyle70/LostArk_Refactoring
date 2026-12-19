#include "Loading_MapPlacement.h"
#include "Client_StdDefines.h"
#include "imgui.h"
#include "MapTool_Internal.h"
#include "MapAssetObject.h"
#include "WorldSequenceToolPanel.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "DestructionSimulationController.h"
#include <cctype>
#include <cstring>
#include "Model.h"
#ifdef _DEBUG
#include "PlayerController.h"
#endif

// 대표 호출 위치 · CMapTool::Load_DeployProps
// entry.object->Apply_SurfacePresentation에 previous->Get_SurfacePresentation()를 인자로 전달한다.
static bool_t PreserveLiveDeployPresentation(const Client::CDeployPropRuntime& live, Client::CDeployPropRuntime& staged)
{
	for (const auto& entry : staged.Get_Entries())
	{
		const auto previous = live.Find(entry.placement.runtimePlacementId);

		// 판단 1. previous의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == previous)
		{
			continue;
		}

		if (nullptr == entry.object || !entry.object->Set_State(previous->Get_State()) ||
			!entry.object->Apply_SurfacePresentation(previous->Get_SurfacePresentation()))
		{
			return false;
		}
	}

	return true;
}

#ifdef _DEBUG
// MapTool의 Inspector가 예약한 클릭을 처리한다. 원본 LOD0 triangle hit와 카메라 depth를 검증한
// 뒤에만 stable placement/mesh 선택을 교체하므로 miss는 기존 편집 대상과 문서를 보존한다.

NS_BEGIN(Client)

bool_t CMapTool::Try_PickExistingModel()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Map.Tool.PickModel");
	vector_t origin, direction;

	// 판단 1. XMStoreFloat3도 direction를 사용하므로 먼저 Try_PickWorldRay의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CPlayerController::Try_PickWorldRay(origin, direction))
	{
		m_Status = "Object pick failed: current camera ray is unavailable.";
		return false;
	}

	float3_t rayOrigin{}, rayDirection{};

	XMStoreFloat3(&rayOrigin, origin);
	XMStoreFloat3(&rayDirection, direction);
	MAP_WORLD_MESH_PICK selected;

	if (!CMapAssetManager::Try_PickInspectionSurface(
			m_Catalog,
			Authoring_Placements(),
			Authoring_Batches(),
			rayOrigin,
			rayDirection,
			selected))
	{
		m_Status = "No map triangle was hit. Previous object selection was preserved.";
		return false;
	}

	const auto* view = CGameInstance::Get().Get_Transform(D3DTS::VIEW);

	const auto* projection = CGameInstance::Get().Get_Transform(D3DTS::PROJ);

	if (!view || !projection)
	{
		return false;
	}

	float4_t clip{};

	XMStoreFloat4(
		&clip,
		XMVector4Transform(
			XMVectorSet(selected.hitPosition.x, selected.hitPosition.y, selected.hitPosition.z, 1.f),
			XMLoadFloat4x4(view) * XMLoadFloat4x4(projection)));

	// 판단 2. clip.w가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(clip.w) || !std::isfinite(clip.z) || clip.w <= .0001f || clip.z < 0.f || clip.z > clip.w ||
		selected.areaId != m_Catalog.Get_AreaId() || !Find_Placement(selected.placementId))
	{
		m_Status = "Object pick is outside the current camera or Area. Previous selection was preserved.";
		return false;
	}

	m_iSelectedPlacementId = selected.placementId;
	m_iModelPickedPlacementId = selected.placementId;
	m_iModelPickedMeshIndex = selected.meshIndex;
	m_Status = "Selected the existing map object and its original mesh. Placement data is unchanged.";

	return true;
}

NS_END
#endif

NS_BEGIN(Client)
// 현재 Area와 카탈로그·게시 상태를 확인해 맵 배치를 저장한 뒤 최신 연결 원본을 대조하고 다음 레벨 진입용 게시 작업을 시작한다.
bool_t CMapTool::Save_AndPublishPlacements()
{
	if (m_PlacementPublishRunner.Is_Running())
	{
		m_Status = "Placement publish is already in progress.";
		return false;
	}

	const EDITOR_AREA_DESCRIPTOR* active = Get_ActiveEditorArea();

	// 판단 1. active의 멤버 areaId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!active || !m_Catalog.Is_Ready() || !Is_MapAuthoringLevel() || !m_pWorldSequenceToolPanel ||
		!m_pWorldSequenceToolPanel->Is_Ready())
	{
		m_Status = "No validated map Area is ready to save and publish.";
		return false;
	}

	if (m_bDeployDirty || m_pWorldSequenceToolPanel->Is_Dirty())
	{
		m_Status =
			"Save pending Deploy/World Sequence drafts with Save Data only first. This button publishes map placements only; those domains use their own publisher.";
		return false;
	}

	// Keep the linked save's source freshness, full-source identity and rollback
	// checks. Publishing has a separate outcome; a failed publish never discards
	// the user's successfully saved authoring file.
	const string areaId = active->areaId;
	const std::filesystem::path source = active->sourcePlacements;

	if (!Save_Placements())
	{
		return false;
	}

	m_PlacementPublishSource = source;
	string publishStatus;

	if (!ReadTextFile(source, m_PlacementPublishSavedBytes) ||
		!m_pWorldSequenceToolPanel->Matches_LinkedSourceBaseline(publishStatus))
	{
		m_PlacementPublishStatus =
			"Saved " + areaId +
			", unpublished: saved source changed or could not be verified. Authoring was preserved. " + publishStatus;
		m_Status = m_PlacementPublishStatus;
		return true;
	}

	if (!m_PlacementPublishRunner.Start(areaId, "Placements", L"MapTool-Placements", publishStatus))
	{
		m_PlacementPublishStatus = "Saved " + areaId + ", unpublished: " + publishStatus +
								   " Authoring was preserved. Retry Save Data + publish placements.";
		m_Status = m_PlacementPublishStatus;
		return true;
	}

	m_PlacementPublishStatus = "Saved " + areaId + "; " + publishStatus;
	m_Status = "Map placements saved. Publishing for the next level entry; the current preview is unchanged.";

	return true;
}

// m_PlacementPublishSavedBytes에 보관한 항목을 비운다. ReadTextFile에 m_PlacementPublishSource, latestBytes를 인자로 전달한다.
void CMapTool::Poll_PlacementPublish()
{
	bool_t succeeded = false;
	uint32_t exitCode = 0u;

	if (!m_PlacementPublishRunner.Poll(succeeded, exitCode))
	{
		return;
	}

	const string areaId = m_PlacementPublishRunner.Get_AreaId();
	const string log = m_PlacementPublishRunner.Get_LogPath().string();
	string latestBytes;

	// 판단 1. 게시 프로세스가 성공해도 그동안 원본 파일이나 편집 중인 초안은 바뀔 수 있다. 저장 당시 바이트와 현재
	// 파일, 같은 Area의 미저장 표시를 따로 대조해 어느 버전을 다시 불러야 할지 알려 준다.
	const bool_t savedSourceUnchanged =
		ReadTextFile(m_PlacementPublishSource, latestBytes) && latestBytes == m_PlacementPublishSavedBytes;

	if (succeeded)
	{
		m_PlacementPublishStatus =
			savedSourceUnchanged
				? "Saved and published " + areaId +
					  ". Re-enter the level to load it. "
					  "For the current Movie background, use Apply saved background placements when offered."
				: "Publisher completed for " + areaId +
					  ", but the saved source changed during publishing. Reload the latest saved data before publishing again.";
	}
	else
	{
		m_PlacementPublishStatus = "Saved " + areaId + ", unpublished (exit " + std::to_string(exitCode) +
								   "). Authoring was preserved; inspect the publisher log, then retry.";

		if (!savedSourceUnchanged)
		{
			m_PlacementPublishStatus +=
				" The source also changed during publishing; reload its latest saved data first.";
		}
	}

	if (const auto* active = Get_ActiveEditorArea(); active && active->areaId == areaId && m_bDirty)
	{
		m_PlacementPublishStatus += " Newer placement edits remain unsaved in this tool.";
	}

	m_PlacementPublishStatus += " Log: " + log;
	m_PlacementPublishSavedBytes.clear();
}

bool_t CMapTool::Saved_BackgroundDiffersFromRuntime() const
{
	// 판단 1. m_bRuntimeAuthoring 조건이 꺼진 경우 또는 m_ClassMovieBackgroundAreaId가 비어 있는 경우 false를 반환한다.
	if (!m_bRuntimeAuthoring || m_ClassMovieBackgroundAreaId.empty())
	{
		return false;
	}

	// Ignore source text -> float rounding, not a visible authored displacement.
	const auto close = [](const f32_t a, const f32_t b, const f32_t tolerance)
	{
		return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= tolerance;
	};

	for (const auto& entry : Authoring_Placements())
	{
		const auto& saved = Authored_Placement(entry);
		const auto& live = entry.record;

		// 변경 판정 1. 저장한 배경의 가시성·원본 및 변환을 현재 런타임 값과 대조한다.
		// 변경 판정 2. 배율은 축별 부호까지 비교한다. 한 항목이라도 다르면 배경을 같은 상태로 재사용할 수 없다.
		if (saved.visible != live.visible || !close(saved.position.x, live.position.x, 0.001f) ||
			!close(saved.position.y, live.position.y, 0.001f) || !close(saved.position.z, live.position.z, 0.001f) ||
			!close(saved.rotationQuaternion.x, live.rotationQuaternion.x, 0.000001f) ||
			!close(saved.rotationQuaternion.y, live.rotationQuaternion.y, 0.000001f) ||
			!close(saved.rotationQuaternion.z, live.rotationQuaternion.z, 0.000001f) ||
			!close(saved.rotationQuaternion.w, live.rotationQuaternion.w, 0.000001f) ||
			!close(saved.signedScale.x, live.signedScale.x, 0.001f) ||
			!close(saved.signedScale.y, live.signedScale.y, 0.001f) ||
			!close(saved.signedScale.z, live.signedScale.z, 0.001f))
		{
			return true;
		}
	}

	return false;
}

// m_pWorldSequenceToolPanel가 null인 경우 또는 m_pWorldSequenceToolPanel가 준비되지 않은 경우 false를 반환한다. PrepareAuthoringBackup에 placementPath, placementBackup, transactionStatus를 인자로 전달한다.
bool_t CMapTool::Save_PlacementsAndWorldSequences()
{
	if (m_PlacementPublishRunner.Is_Running())
	{
		m_Status = "Placement publish is in progress; wait before saving.";
		return false;
	}

	// 판단 1. m_pWorldSequenceToolPanel의 멤버 Matches_LinkedSourceBaseline에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pWorldSequenceToolPanel || !m_pWorldSequenceToolPanel->Is_Ready())
	{
		m_Status = "Linked map and sequence save is unavailable";
		return false;
	}

	const EDITOR_AREA_DESCRIPTOR* active = Get_ActiveEditorArea();
	const std::filesystem::path placementPath = nullptr != active ? active->sourcePlacements : std::filesystem::path{};
	const std::filesystem::path sequencePath = Get_WorldSequencePath();
	AUTHORING_FILE_BACKUP placementBackup;
	AUTHORING_FILE_BACKUP sequenceBackup;
	string transactionStatus;
	SCOPED_AUTHORING_SAVE_LOCK authoringLock;

	// 판단 2. PrepareAuthoringBackup도 sequencePath를 사용하므로 먼저 Acquire의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!authoringLock.Acquire(sequencePath, transactionStatus) ||
		!RecoverAuthoringTransactionUnderLock(placementPath, sequencePath, transactionStatus))
	{
		m_Status = transactionStatus;
		return false;
	}

	if (!m_pWorldSequenceToolPanel->Matches_LinkedSourceBaseline(transactionStatus))
	{
		m_Status = transactionStatus + ". Reload before saving.";
		return false;
	}

	if (!PrepareAuthoringBackup(placementPath, placementBackup, transactionStatus))
	{
		m_Status = transactionStatus;
		return false;
	}

	if (!PrepareAuthoringBackup(sequencePath, sequenceBackup, transactionStatus))
	{
		DiscardAuthoringBackup(placementBackup);
		DiscardAuthoringBackup(sequenceBackup);
		m_Status = transactionStatus;
		return false;
	}

	if (!WriteAuthoringTransactionMarker(placementBackup, sequenceBackup, transactionStatus))
	{
		DiscardAuthoringBackup(placementBackup);
		DiscardAuthoringBackup(sequenceBackup);
		m_Status = transactionStatus;
		return false;
	}

	const bool_t mapWasDirty = m_bDirty;
	const bool_t sequenceWasDirty = m_pWorldSequenceToolPanel->Is_Dirty();
	vector<MAP_PLACEMENT_RECORD> intendedPlacements;
	CWorldSequenceToolPanel verification;
	bool_t verificationReady = false;
	bool_t saved = Save_Placements(true, &intendedPlacements);

	// A placement-only background does not acquire an empty sequence document
	// merely because its linked save tracks that optional path for freshness.
	if (saved && (sequenceBackup.hadOriginal || sequenceWasDirty))
	{
		saved =
			m_pWorldSequenceToolPanel->Save(m_Catalog, Authoring_Placements(), Authoring_Deploy(), transactionStatus);

		if (!saved)
		{
			m_Status = transactionStatus;
		}
	}

	if (saved)
	{
		vector<MAP_PLACEMENT_RECORD> verifiedPlacements;

		if (!CMapPlacementDocument::Read(placementPath, m_Catalog, verifiedPlacements, transactionStatus))
		{
			saved = false;
			m_Status = "Linked save verification failed for Map Placements: " + transactionStatus;
		}
		else if (!AreExactlySamePlacementRecords(intendedPlacements, verifiedPlacements))
		{
			saved = false;
			m_Status = "Linked save verification found different Map Placement content";
		}
		else
		{
			if (!verification.Load_Area(
					sequencePath,
					placementPath,
					m_Catalog.Get_AreaId(),
					m_Catalog,
					verifiedPlacements,
					Authoring_Deploy(),
					transactionStatus))
			{
				saved = false;
				m_Status = "Linked save verification failed for World Sequences: " + transactionStatus;
			}
			else
			{
				vector<MAP_PLACEMENT_RECORD> stableVerifiedPlacements;

				if (!CMapPlacementDocument::Read(
						placementPath,
						m_Catalog,
						stableVerifiedPlacements,
						transactionStatus) ||
					!AreExactlySamePlacementRecords(verifiedPlacements, stableVerifiedPlacements) ||
					!verification.Matches_LinkedSourceBaseline(transactionStatus))
				{
					saved = false;
					m_Status = "Linked save verification source changed during final read: " + transactionStatus;
				}
				else if (!m_pWorldSequenceToolPanel->Has_SameDocument(verification))
				{
					saved = false;
					m_Status = "Linked save verification found different World Sequence content";
				}
				else
				{
					verificationReady = true;
				}
			}
		}
	}

	if (saved && (!verificationReady || !verification.Matches_LinkedSourceBaseline(transactionStatus)))
	{
		saved = false;
		m_Status = "Linked save source changed before commit: " + transactionStatus;
	}

	if (!saved)
	{
		const string saveFailure = m_Status;
		const bool_t mapRestored = RestoreAuthoringBackup(placementBackup);
		const bool_t sequenceRestored = RestoreAuthoringBackup(sequenceBackup);

		m_bDirty = mapWasDirty;

		if (sequenceWasDirty)
		{
			m_pWorldSequenceToolPanel->Restore_DirtyAfterFailedTransaction();
		}

		if (mapRestored && sequenceRestored && ClearAuthoringTransactionMarker(sequencePath))
		{
			DiscardAuthoringBackup(placementBackup);
			DiscardAuthoringBackup(sequenceBackup);
			m_Status = "Linked map/sequence save rolled back: " + saveFailure;
		}
		else
		{
			m_Status = "CRITICAL: linked save recovery is locked; preserve " +
					   placementBackup.backup.filename().string() + " and " + sequenceBackup.backup.filename().string();
		}

		return false;
	}

	if (!ClearAuthoringTransactionMarker(sequencePath))
	{
		const bool_t mapRestored = RestoreAuthoringBackup(placementBackup);
		const bool_t sequenceRestored = RestoreAuthoringBackup(sequenceBackup);

		m_bDirty = mapWasDirty;

		if (sequenceWasDirty)
		{
			m_pWorldSequenceToolPanel->Restore_DirtyAfterFailedTransaction();
		}

		m_Status = mapRestored && sequenceRestored
					   ? "Linked save marker cleanup failed; original files were restored, the "
						 "editor baseline stayed unchanged, and the pending marker was preserved"
					   : "CRITICAL: marker cleanup rollback failed; pending "
						 "marker and backups were preserved";
		return false;
	}

	m_pWorldSequenceToolPanel->Adopt_VerifiedLinkedSourceBaseline(verification);
	DiscardAuthoringBackup(placementBackup);
	DiscardAuthoringBackup(sequenceBackup);
	m_Status = "Saved linked Map Placements and World Sequences";

	return true;
}

// outPosition를 IsFinite에 넘긴다.
bool_t CMapTool::Try_PickPlacementPosition(float3_t& outPosition) const
{
	float4_t picked{};

	if (!CGameInstance::Get().Picking(picked))
	{
		return false;
	}

	/* Target_PickPos is written by the first depth-tested rendered triangle at
	   the cursor. Do not invent a Y=0 fallback when the view ray misses. */
	outPosition = float3_t(picked.x, picked.y, picked.z);

	return IsFinite(outPosition);
}

// Can_ChangeRuntimeStructure 검사를 통과하지 못한 경우 false를 반환한다. true 값을 m_bDirty에 기록한다. Create_Placement에 record, placed를 인자로 전달한다.
bool_t CMapTool::Try_PlaceSelected()
{
	if (!Can_ChangeRuntimeStructure())
	{
		return false;
	}

	const MAP_ASSET_ENTRY* pAsset = Get_SelectedAsset();

	// 판단 1. pAsset의 멤버 id에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pAsset)
	{
		m_Status = "Select an asset before placing";
		return false;
	}

	float3_t position{};

	if (!Try_PickPlacementPosition(position))
	{
		m_Status = "No valid surface under the cursor";
		return false;
	}

	const uint64_t placementId = Allocate_EditorPlacementId();

	if (0 == placementId)
	{
		m_Status = "No editor placement ID is available";
		return false;
	}

	MAP_PLACEMENT_RECORD record{};
	record.placementId = placementId;
	record.sourcePlacementId = "editor:" + m_Catalog.Get_AreaId() + ":" + std::to_string(placementId);
	record.sourceLevel = "EDITOR";
	record.transformSource = "editor";
	record.assetId = pAsset->id;
	record.position = position;
	record.rotationQuaternion = float4_t(0.f, 0.f, 0.f, 1.f);
	record.signedScale = pAsset->defaultScale;
	record.visible = true;

	PLACED_ENTRY placed{};

	if (!Create_Placement(record, placed))
	{
		m_Status = "Failed to clone map object for " + pAsset->id;
		return false;
	}

	m_iSelectedPlacementId = placementId;
	Authoring_Placements().push_back(std::move(placed));
	Remember_RuntimePlacement(record);
	m_bDirty = true;
	m_Status = "Placed " + pAsset->label + "; placement remains armed (Esc cancels).";

	return true;
}

bool_t CMapTool::Create_Placement(const MAP_PLACEMENT_RECORD& record, PLACED_ENTRY& outEntry)
{
	return CMapAssetManager::Create_Placement(m_iAuthoringLevelIndex, m_Catalog, record, outEntry);
}

bool_t CMapTool::Stage_PlacementRuntime(
	const vector<MAP_PLACEMENT_RECORD>& records,
	vector<PLACED_ENTRY>& outPlacements,
	vector<STATIC_BATCH_ENTRY>& outBatches)
{
	return CMapAssetManager::Stage_PlacementRuntime(
		m_iAuthoringLevelIndex,
		m_Catalog,
		records,
		outPlacements,
		outBatches);
}

// 입력 placements와 m_iAuthoringLevelIndex, batches를 CMapAssetManager::Remove_PlacementRuntime에 전달한다.
void CMapTool::Remove_PlacementRuntime(vector<PLACED_ENTRY>& placements, vector<STATIC_BATCH_ENTRY>& batches)
{
	CMapAssetManager::Remove_PlacementRuntime(m_iAuthoringLevelIndex, placements, batches);
}

bool_t CMapTool::Set_RuntimeVisible(PLACED_ENTRY& entry, bool_t visible)
{
	return CMapAssetManager::Set_RuntimeVisible(entry, visible);
}

// Can_ChangeRuntimeStructure 검사를 통과하지 못한 경우 false를 반환한다. true 값을 m_bDirty에 기록한다. 입력 placementId와 false를 iter->batch->Set_InstanceVisible에 전달한다.
bool_t CMapTool::Remove_Placement(uint64_t placementId)
{
	if (!Can_ChangeRuntimeStructure())
	{
		return false;
	}

	const auto iter = std::find_if(
		Authoring_Placements().begin(),
		Authoring_Placements().end(),
		[placementId](const PLACED_ENTRY& entry)
		{
			return entry.record.placementId == placementId;
		});

	if (iter == Authoring_Placements().end())
	{
		return false;
	}

	if (nullptr != iter->object)
	{
		if (FAILED(
				CGameInstance::Get().Remove_GameObject_from_Layer(
					m_iAuthoringLevelIndex,
					iter->layerTag,
					static_pointer_cast<CGameObject>(iter->object))))
		{
			return false;
		}
	}
	// 판단 1. iter->batch의 참조를 얻은 경우에만 멤버 Set_InstanceVisible에 접근한다.
	else if (nullptr != iter->batch)
	{
		if (FAILED(iter->batch->Set_InstanceVisible(placementId, false)))
		{
			return false;
		}
	}
	else
	{
		return false;
	}

	Authoring_Placements().erase(iter);
	Forget_RuntimePlacement(placementId);

	if (m_iSelectedPlacementId == placementId)
	{
		m_iSelectedPlacementId = 0;
	}

	m_bDirty = true;

	return true;
}

// Can_ChangeRuntimeStructure 검사를 통과하지 못한 경우 이 단계에서 반환한다. true 값을 m_bDirty에 기록한다.
void CMapTool::Remove_AllPlacements()
{
	// 판단 1. 현재 레벨이 구조 변경을 허용할 때만 배치를 모두 제거한다. 런타임에서 편집 중이면 배치 초안도 비우고,
	// 선택을 해제한 뒤 새 배치 번호를 1부터 시작한다.
	if (!Can_ChangeRuntimeStructure())
	{
		return;
	}

	Remove_PlacementRuntime(Authoring_Placements(), Authoring_Batches());

	if (m_bRuntimeAuthoring)
	{
		Reset_RuntimePlacementDraft({});
	}

	m_iSelectedPlacementId = 0;
	m_iNextPlacementId = 1;
	m_bDirty = true;
}

// 호출 위치 · CMapTool::Save_PlacementsAndWorldSequences
// false 값을 m_bDirty에 기록한다. m_Catalog에서 entry.record.assetId에 대응하는 항목을 찾는다.
bool_t CMapTool::Save_Placements(
	const bool_t linkedTransactionAlreadyLocked, vector<MAP_PLACEMENT_RECORD>* outSavedRecords)
{
	if (m_PlacementPublishRunner.Is_Running())
	{
		m_Status = "Placement publish is in progress; wait before saving.";
		return false;
	}

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!linkedTransactionAlreadyLocked && nullptr != m_pWorldSequenceToolPanel &&
		m_pWorldSequenceToolPanel->Is_Ready())
	{
		return Save_PlacementsAndWorldSequences();
	}

	SCOPED_AUTHORING_SAVE_LOCK authoringLock;
	string linkedStatus;

	if (!linkedTransactionAlreadyLocked)
	{
		const EDITOR_AREA_DESCRIPTOR* active = Get_ActiveEditorArea();
		const std::filesystem::path placementPath =
			nullptr != active ? active->sourcePlacements : std::filesystem::path{};
		const std::filesystem::path sequencePath = Get_WorldSequencePath();

		if (!authoringLock.Acquire(sequencePath, linkedStatus) ||
			!RecoverAuthoringTransactionUnderLock(placementPath, sequencePath, linkedStatus))
		{
			m_Status = linkedStatus;
			return false;
		}
	}

	vector<MAP_PLACEMENT_RECORD> document;
	document.reserve(Authoring_Placements().size());

	// 판단 2. document에 넣을 값은 Authoring_Placements()의 각 항목에서 가져온다.
	for (const PLACED_ENTRY& entry : Authoring_Placements())
	{
		const bool_t hasObject = nullptr != entry.object;
		const bool_t hasBatch = nullptr != entry.batch;

		if (hasObject == hasBatch || nullptr == m_Catalog.Find(entry.record.assetId))
		{
			m_Status = "Save aborted: runtime representation is invalid";
			return false;
		}

		MAP_PLACEMENT_RECORD stored = Authored_Placement(entry);

		if (entry.record.sourceLevel.starts_with("VALTAN_PHASE_"))
		{
			stored.visible = false;
		}

		if (!CMapPlacementDocument::Is_Valid(stored, m_Catalog))
		{
			m_Status = "Save aborted: a transform is invalid";
			return false;
		}

		document.push_back(std::move(stored));
	}

	const EDITOR_AREA_DESCRIPTOR* active = Get_ActiveEditorArea();
	const std::filesystem::path authoringPath = nullptr != active ? active->sourcePlacements : std::filesystem::path{};
	vector<MAP_PLACEMENT_RECORD> storedDocument;

	if (authoringPath.empty() || !CMapPlacementDocument::Write(
									 authoringPath,
									 m_Catalog.Get_AreaId(),
									 document,
									 m_Catalog,
									 m_Status,
									 &storedDocument))
	{
		return false;
	}

	document = std::move(storedDocument);

	m_bDirty = false;
	m_Status += " (authoring only; publish step required)";

	if (nullptr != outSavedRecords)
	{
		*outSavedRecords = document;
	}

	return true;
}

// Can_ChangeRuntimeStructure 검사를 통과하지 못한 경우 false를 반환한다. stagedWorldSequencePanel의 내용을 m_pWorldSequenceToolPanel로 이동해 보관한다.
bool_t CMapTool::Load_Placements()
{
	if (m_PlacementPublishRunner.Is_Running())
	{
		m_Status = "Wait for the placement publish before reloading.";
		return false;
	}

	if (!Can_ChangeRuntimeStructure())
	{
		return false;
	}

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!m_Catalog.Is_Ready())
	{
		return false;
	}

	vector<MAP_PLACEMENT_RECORD> document;
	string loadStatus;
	const EDITOR_AREA_DESCRIPTOR* active = Get_ActiveEditorArea();
	const std::filesystem::path authoringPath = nullptr != active ? active->sourcePlacements : std::filesystem::path{};
	const std::filesystem::path sequencePath = Get_WorldSequencePath();
	SCOPED_AUTHORING_SAVE_LOCK authoringLock;

	if (!authoringLock.Acquire(sequencePath, loadStatus) ||
		!RecoverAuthoringTransactionUnderLock(authoringPath, sequencePath, loadStatus))
	{
		m_Status = loadStatus;
		return false;
	}

	error_code authoringError;
	const bool_t hasAuthoring =
		!authoringPath.empty() && std::filesystem::is_regular_file(authoringPath, authoringError);

	if (authoringError || !hasAuthoring)
	{
		m_Status = authoringError ? "Could not inspect map placement authoring source"
								  : "Map placement authoring source is missing";
		return false;
	}

	// 판단 2. AreExactlySamePlacementRecords도 document를 사용하므로 먼저 Read의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CMapPlacementDocument::Read(authoringPath, m_Catalog, document, loadStatus))
	{
		m_Status = loadStatus;
		return false;
	}

	auto stagedWorldSequencePanel = std::make_unique<CWorldSequenceToolPanel>();

	if (!stagedWorldSequencePanel->Load_Area(
			Get_WorldSequencePath(),
			authoringPath,
			m_Catalog.Get_AreaId(),
			m_Catalog,
			document,
			Authoring_Deploy(),
			loadStatus))
	{
		m_Status = loadStatus;
		return false;
	}

	vector<MAP_PLACEMENT_RECORD> stableLinkedDocument;

	if (!CMapPlacementDocument::Read(authoringPath, m_Catalog, stableLinkedDocument, loadStatus) ||
		!AreExactlySamePlacementRecords(document, stableLinkedDocument) ||
		!stagedWorldSequencePanel->Matches_LinkedSourceBaseline(loadStatus))
	{
		m_Status = "Linked map/sequence source changed while Reload was staging: " + loadStatus;
		return false;
	}

	vector<PLACED_ENTRY> stagedPlacements;
	vector<STATIC_BATCH_ENTRY> stagedBatches;

	if (!Stage_PlacementRuntime(document, stagedPlacements, stagedBatches))
	{
		Remove_PlacementRuntime(stagedPlacements, stagedBatches);
		m_Status = "Map runtime staging rolled back";
		return false;
	}

	// 판단 3. m_pWorldSequenceToolPanel의 참조를 얻은 경우에만 멤버 Stop_AndRestore에 접근한다.
	if (nullptr != m_pWorldSequenceToolPanel)
	{
		m_pWorldSequenceToolPanel
			->Stop_AndRestore(m_iAuthoringLevelIndex, m_Catalog, Authoring_Placements(), Authoring_Deploy());

		if (m_pWorldSequenceToolPanel->Is_PreviewActive())
		{
			Remove_PlacementRuntime(stagedPlacements, stagedBatches);
			m_Status = m_pWorldSequenceToolPanel->Get_Status();
			return false;
		}
	}

	if (m_bRuntimeAuthoring)
	{
		unordered_map<uint64_t, bool_t> liveVisibility;

		for (const auto& entry : Authoring_Placements())
		{
			bool_t visible = false;

			if (!CMapAssetManager::Try_GetRuntimeVisible(entry, visible))
			{
				Remove_PlacementRuntime(stagedPlacements, stagedBatches);
				m_Status = "Could not preserve live map visibility; Reload cancelled";
				return false;
			}

			// Preserve only a runtime override, not an unsaved inspector edit.
			if (visible != Authored_Placement(entry).visible)
			{
				liveVisibility.emplace(entry.record.placementId, visible);
			}
		}

		for (auto& entry : stagedPlacements)
		{
			const auto previous = liveVisibility.find(entry.record.placementId);

			if (previous != liveVisibility.end() && !Set_RuntimeVisible(entry, previous->second))
			{
				Remove_PlacementRuntime(stagedPlacements, stagedBatches);
				m_Status = "Could not restore live map visibility; Reload cancelled";
				return false;
			}
		}
	}

	Remove_PlacementRuntime(Authoring_Placements(), Authoring_Batches());
	Authoring_Placements() = std::move(stagedPlacements);
	Authoring_Batches() = std::move(stagedBatches);

	if (m_bRuntimeAuthoring)
	{
		Reset_RuntimePlacementDraft(document);
	}

	m_pWorldSequenceToolPanel = std::move(stagedWorldSequencePanel);
	m_iSelectedPlacementId = 0;
	m_iNextPlacementId = 1;

	for (const PLACED_ENTRY& entry : Authoring_Placements())
	{
		if ((entry.record.transformSource == "editor" || entry.record.transformSource == "legacy") &&
			entry.record.placementId <= CMapPlacementDocument::MAX_EDITOR_PLACEMENT_ID)
		{
			m_iNextPlacementId = (std::max)(m_iNextPlacementId, entry.record.placementId + 1);
		}
	}

	m_bDirty = false;

	if (!m_bRuntimeAuthoring)
	{
		Set_EnvironmentPhase(ENVIRONMENT_PHASE::BASELINE);
	}

	const size_t fallbackCount = static_cast<size_t>(std::count_if(
		Authoring_Placements().begin(),
		Authoring_Placements().end(),
		[](const PLACED_ENTRY& entry)
		{
			return nullptr != entry.object;
		}));

	m_Status = "Loaded " + std::to_string(Authoring_Placements().size()) + " placements / " +
			   std::to_string(Authoring_Batches().size()) + " batches / " + std::to_string(fallbackCount) +
			   " fallbacks";

	return true;
}

// Can_ChangeRuntimeStructure 검사를 통과하지 못한 경우 false를 반환한다. DEPLOY_PROP_STATE::INTACT 값을 m_DeployPhase에 기록한다. Stage_DeployProps에 stagedRuntime를 인자로 전달한다.
bool_t CMapTool::Load_DeployProps()
{
	if (!Can_ChangeRuntimeStructure())
	{
		return false;
	}

	const EDITOR_AREA_DESCRIPTOR* descriptor = Get_ActiveEditorArea();

	if (nullptr == descriptor)
	{
		m_Status = "DeployProp reload requires an active editor Area";
		return false;
	}

	CDeployPropRuntime stagedRuntime;

	// 판단 1. m_DeployPhase 갱신에 필요한 stagedRuntime의 조건을 먼저 확인한다. !Stage_DeployProps(*descriptor,
	// stagedRuntime)인 경우에는 false를 반환한다.
	if (!Stage_DeployProps(*descriptor, stagedRuntime))
	{
		return false;
	}

	if (m_bRuntimeAuthoring && !PreserveLiveDeployPresentation(Authoring_Deploy(), stagedRuntime))
	{
		m_Status = "Could not preserve live Deploy presentation; Reload cancelled";
		return false;
	}

	Authoring_Deploy() = std::move(stagedRuntime);
	m_DeployPhase = DEPLOY_PROP_STATE::INTACT;
	m_bDeployDirty = false;
	m_bAnimatedPropPlacementArmed = false;
	m_iSelectedAnimatedPropPlacementId = 0u;
	Sync_AnimatedPropTransformDraft();
	m_Status = "Loaded " + std::to_string(Authoring_Placements().size()) + " map placements + " +
			   std::to_string(Authoring_Deploy().Get_Entries().size()) + " gameplay DeployProps";

	return true;
}

// descriptor.sourceDeployCatalog가 비어 있는 경우 그리고 descriptor.sourceDeployPlacements가 비어 있는 경우 true를 반환한다. catalog.Load에 descriptor.sourceDeployCatalog, descriptor.sourceDeployPlacements, descriptor.areaId를 인자로 전달한다.
bool_t CMapTool::Stage_DeployProps(const EDITOR_AREA_DESCRIPTOR& descriptor, CDeployPropRuntime& outRuntime)
{
	// 판단 1. DeployProp은 Area별 선택 기능이라 카탈로그와 배치 경로가 둘 다 없으면 그대로 진행한다. 한 쪽만
	// 지정했거나 둘 중 한 파일이라도 읽을 수 없으면 연결이 끊긴 저작 자료로 보고 중단한다.
	if (descriptor.sourceDeployCatalog.empty() && descriptor.sourceDeployPlacements.empty())
	{
		return true;
	}

	if (descriptor.sourceDeployCatalog.empty() || descriptor.sourceDeployPlacements.empty())
	{
		m_Status = "DeployProp authoring file pair is incomplete: " + descriptor.areaId;
		return false;
	}

	error_code catalogError;
	error_code placementError;
	const bool_t catalogExists = std::filesystem::is_regular_file(descriptor.sourceDeployCatalog, catalogError);
	const bool_t placementExists = std::filesystem::is_regular_file(descriptor.sourceDeployPlacements, placementError);

	if (catalogError || placementError || !catalogExists || !placementExists)
	{
		m_Status = "DeployProp authoring source pair is unavailable: " + descriptor.areaId;
		return false;
	}

	CDeployPropCatalog catalog;

	if (!catalog.Load(descriptor.sourceDeployCatalog, descriptor.sourceDeployPlacements, descriptor.areaId))
	{
		m_Status = catalog.Get_Status();
		return false;
	}

	if (!Ensure_DeployAuthoringPrototypes(catalog))
	{
		return false;
	}

	if (!outRuntime.Load(m_iAuthoringLevelIndex, std::move(catalog)))
	{
		m_Status = outRuntime.Get_Status();
		return false;
	}

	return true;
}

// Can_ChangeRuntimeStructure 검사를 통과하지 못한 경우 false를 반환한다. true 값을 m_bDeployDirty에 기록한다. 입력 catalog를 Ensure_DeployAuthoringPrototypes에 전달한다.
bool_t CMapTool::Commit_DeployCatalog(CDeployPropCatalog catalog, const string& successStatus)
{
	if (!Can_ChangeRuntimeStructure())
	{
		return false;
	}

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!catalog.Is_Ready() || m_iAuthoringLevelIndex >= ETOUI(LEVEL::END))
	{
		m_Status = "DeployProp catalog commit is unavailable";
		return false;
	}

	/* Sequence preview and destruction preview both own live seams into the
	   Deploy objects this commit replaces. Release them before the runtime
	   that owns those objects is rebuilt, and refuse the commit when a
	   preview cannot be restored. */
	if (nullptr != m_pWorldSequenceToolPanel && m_Catalog.Is_Ready())
	{
		m_pWorldSequenceToolPanel
			->Stop_AndRestore(m_iAuthoringLevelIndex, m_Catalog, Authoring_Placements(), Authoring_Deploy());

		if (m_pWorldSequenceToolPanel->Is_PreviewActive())
		{
			m_Status = m_pWorldSequenceToolPanel->Get_Status();
			return false;
		}
	}

	Restore_DestructionPreview();

	// 판단 2. m_pDestructionSimulationController의 참조를 얻은 경우에만 멤버 Clear에 접근한다.
	if (nullptr != m_pDestructionSimulationController)
	{
		m_pDestructionSimulationController->Clear();
	}

	if (!Ensure_DeployAuthoringPrototypes(catalog))
	{
		return false;
	}

	CDeployPropRuntime stagedRuntime;

	if (!stagedRuntime.Load(m_iAuthoringLevelIndex, std::move(catalog)))
	{
		m_Status = stagedRuntime.Get_Status();
		return false;
	}

	if (m_bRuntimeAuthoring && !PreserveLiveDeployPresentation(Authoring_Deploy(), stagedRuntime))
	{
		m_Status = "Could not preserve live Deploy presentation; edit cancelled";
		return false;
	}

	Authoring_Deploy() = std::move(stagedRuntime);

	if (!m_bRuntimeAuthoring && DEPLOY_PROP_STATE::INTACT != m_DeployPhase &&
		!Authoring_Deploy().Set_State_All(m_DeployPhase))
	{
		m_DeployPhase = DEPLOY_PROP_STATE::INTACT;
	}

	m_bDeployDirty = true;
	m_Status = successStatus;

	return true;
}

// false 값을 m_bDeployDirty에 기록한다.
bool_t CMapTool::Save_DeployPlacements()
{
	const EDITOR_AREA_DESCRIPTOR* active = Get_ActiveEditorArea();

	// 판단 1. active의 멤버 sourceDeployPlacements에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == active || active->sourceDeployCatalog.empty() || active->sourceDeployPlacements.empty())
	{
		m_Status = "This Area declares no Deploy placement authoring document";
		return false;
	}

	// 판단 2. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!Authoring_Deploy().Get_Catalog().Is_Ready())
	{
		m_Status = "DeployProp catalog is not loaded";
		return false;
	}

	CDeployPropCatalog saved = Authoring_Deploy().Get_Catalog();

	if (!saved.Save_Placements(active->sourceDeployPlacements))
	{
		m_Status = saved.Get_Status();
		return false;
	}

	/* The replaced file is the only input the next load reads, so read it
	   back and require the exact rows this tool intended before clearing
	   the dirty flag. */
	CDeployPropCatalog verification;

	if (!verification.Load(active->sourceDeployCatalog, active->sourceDeployPlacements, active->areaId))
	{
		m_Status = "DeployProp placement save verification failed: " + verification.Get_Status();
		return false;
	}

	const vector<DEPLOY_PROP_PLACEMENT>& intended = saved.Get_Placements();
	const vector<DEPLOY_PROP_PLACEMENT>& stored = verification.Get_Placements();
	bool_t identical = intended.size() == stored.size();

	for (size_t index = 0; identical && index < intended.size(); ++index)
	{
		const DEPLOY_PROP_PLACEMENT& left = intended[index];
		const DEPLOY_PROP_PLACEMENT& right = stored[index];
		identical = left.runtimePlacementId == right.runtimePlacementId && left.deployActorId == right.deployActorId &&
					left.propDefinitionId == right.propDefinitionId &&
					left.sourcePlacementId == right.sourcePlacementId && left.assetId == right.assetId &&
					left.position.x == right.position.x && left.position.y == right.position.y &&
					left.position.z == right.position.z && left.rotationQuaternion.x == right.rotationQuaternion.x &&
					left.rotationQuaternion.y == right.rotationQuaternion.y &&
					left.rotationQuaternion.z == right.rotationQuaternion.z &&
					left.rotationQuaternion.w == right.rotationQuaternion.w &&
					left.uniformScale == right.uniformScale && left.destructible == right.destructible &&
					left.stateOffActionId == right.stateOffActionId &&
					left.triggerBinaryOccurrenceCount == right.triggerBinaryOccurrenceCount &&
					left.provenance == right.provenance;
	}

	if (!identical)
	{
		m_Status = "DeployProp placement save verification found different content";
		return false;
	}

	m_bDeployDirty = false;
	m_Status = "Saved " + std::to_string(stored.size()) + " Deploy placements (authoring only; publish step required)";

	return true;
}

// asset가 null인 경우 false를 반환한다. staged.Add_ProjectAuthoredPlacement에 placement를 인자로 전달한다.
bool_t CMapTool::Try_PlaceSelectedDeploy()
{
	const DEPLOY_PROP_ASSET_ENTRY* asset = Get_SelectedDeployAsset();

	// 판단 1. asset의 멤버 kind에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == asset)
	{
		m_Status = "Select an animated prop asset before placing";
		return false;
	}

	if (DEPLOY_PROP_MODEL_KIND::ANIM != asset->kind)
	{
		m_Status = "Only cooked ANIM Deploy assets are placed by this tool";
		return false;
	}

	float3_t position{};

	if (!Try_PickPlacementPosition(position))
	{
		m_Status = "No valid surface under the cursor";
		return false;
	}

	const uint64_t placementId = Allocate_AnimatedPropPlacementId();

	if (0u == placementId)
	{
		m_Status = "No editor Deploy placement ID is available";
		return false;
	}

	DEPLOY_PROP_PLACEMENT placement{};
	placement.runtimePlacementId = placementId;
	placement.sourcePlacementId =
		"editor:" + Authoring_Deploy().Get_Catalog().Get_AreaId() + ":" + std::to_string(placementId);
	placement.assetId = asset->id;
	placement.position = position;
	placement.rotationQuaternion = float4_t(0.f, 0.f, 0.f, 1.f);
	placement.uniformScale = 1.f;
	placement.provenance = DEPLOY_PROP_PLACEMENT_PROVENANCE::PROJECT_AUTHORED;

	const string label = asset->label;
	CDeployPropCatalog staged = Authoring_Deploy().Get_Catalog();

	if (!staged.Add_ProjectAuthoredPlacement(placement))
	{
		m_Status = staged.Get_Status();
		return false;
	}

	if (!Commit_DeployCatalog(
			std::move(staged),
			"Placed " + label + " as animated prop #" + std::to_string(placementId) +
				"; placement remains armed (Esc cancels)."))
	{
		return false;
	}

	m_iSelectedAnimatedPropPlacementId = placementId;
	Sync_AnimatedPropTransformDraft();

	return true;
}

// selected가 null인 경우 false를 반환한다.
bool_t CMapTool::Apply_AnimatedPropTransform()
{
	const DEPLOY_RUNTIME_ENTRY* selected = Get_SelectedAnimatedProp();

	// 판단 1. selected의 멤버 placement에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == selected)
	{
		m_Status = "Select a placed animated prop first";
		return false;
	}

	if (DEPLOY_PROP_PLACEMENT_PROVENANCE::PROJECT_AUTHORED != selected->placement.provenance)
	{
		m_Status = "Source-extracted Deploy placements are read-only";
		return false;
	}

	if (m_iAnimatedPropDraftPlacementId != selected->placement.runtimePlacementId)
	{
		m_Status = "The transform draft does not belong to the selection";
		return false;
	}

	// 판단 2. m_fAnimatedPropDraftScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!IsFinite(m_AnimatedPropDraftPosition) || !IsFiniteQuaternion(m_AnimatedPropDraftRotation) ||
		!std::isfinite(m_fAnimatedPropDraftScale) || m_fAnimatedPropDraftScale <= 0.000001f)
	{
		m_Status = "The transform draft is not a valid placement transform";
		return false;
	}

	DEPLOY_PROP_PLACEMENT updated = selected->placement;
	updated.position = m_AnimatedPropDraftPosition;
	updated.rotationQuaternion = m_AnimatedPropDraftRotation;
	updated.uniformScale = m_fAnimatedPropDraftScale;

	CDeployPropCatalog staged = Authoring_Deploy().Get_Catalog();

	if (!staged.Update_ProjectAuthoredPlacement(updated))
	{
		m_Status = staged.Get_Status();
		return false;
	}

	if (!Commit_DeployCatalog(
			std::move(staged),
			"Applied the transform of animated prop #" + std::to_string(updated.runtimePlacementId)))
	{
		return false;
	}

	Sync_AnimatedPropTransformDraft();

	return true;
}

// selected가 null인 경우 false를 반환한다.
bool_t CMapTool::Remove_SelectedAnimatedProp()
{
	const DEPLOY_RUNTIME_ENTRY* selected = Get_SelectedAnimatedProp();

	// 판단 1. selected의 멤버 placement에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == selected)
	{
		m_Status = "Select a placed animated prop first";
		return false;
	}

	if (DEPLOY_PROP_PLACEMENT_PROVENANCE::PROJECT_AUTHORED != selected->placement.provenance)
	{
		m_Status = "Source-extracted Deploy placements cannot be removed";
		return false;
	}

	const uint64_t placementId = selected->placement.runtimePlacementId;
	const bool_t wasDirty = m_bDeployDirty;
	CDeployPropCatalog restore = Authoring_Deploy().Get_Catalog();
	CDeployPropCatalog staged = restore;

	if (!staged.Remove_ProjectAuthoredPlacement(placementId))
	{
		m_Status = staged.Get_Status();
		return false;
	}

	if (!Commit_DeployCatalog(std::move(staged), "Removed animated prop #" + std::to_string(placementId)))
	{
		return false;
	}

	/* A world sequence animation track may still bind the removed placement.
	   The sequence document owns that reference rule, so ask its validator
	   and put the Deploy runtime back when the removal orphans a slot. */
	string sequenceStatus;

	if (nullptr != m_pWorldSequenceToolPanel && m_pWorldSequenceToolPanel->Is_Ready() &&
		!m_pWorldSequenceToolPanel->Validate(m_Catalog, Authoring_Placements(), Authoring_Deploy(), sequenceStatus))
	{
		const string failure =
			"Animated prop #" + std::to_string(placementId) + " is still used by a world sequence: " + sequenceStatus;

		if (!Commit_DeployCatalog(std::move(restore), "Restored animated prop #" + std::to_string(placementId)))
		{
			return false;
		}

		m_bDeployDirty = wasDirty;
		m_Status = failure;
		return false;
	}

	m_iSelectedAnimatedPropPlacementId = 0u;
	Sync_AnimatedPropTransformDraft();

	return true;
}

// candidate 값이 CMapPlacementDocument::MAX_EDITOR_PLACEMENT_ID 초과인 경우 0u를 반환한다. 그 밖에는 candidate를 반환한다.
uint64_t CMapTool::Allocate_AnimatedPropPlacementId() const
{
	// 판단 1. 추출한 SOURCE_EXACT 배치는 최상위 비트를 사용한다. 도구에서 만든 배치는
	// MAX_EDITOR_PLACEMENT_ID 이하에서만 다음 번호를 찾고, 범위를 다 쓰면 0으로 실패를 알린다.
	uint64_t candidate = 1u;

	for (const DEPLOY_PROP_PLACEMENT& row : Authoring_Deploy().Get_Catalog().Get_Placements())
	{
		if (row.runtimePlacementId > CMapPlacementDocument::MAX_EDITOR_PLACEMENT_ID)
		{
			continue;
		}

		if (row.runtimePlacementId >= candidate)
		{
			candidate = row.runtimePlacementId + 1u;
		}
	}

	return candidate > CMapPlacementDocument::MAX_EDITOR_PLACEMENT_ID ? 0u : candidate;
}

// 호출 위치 · CMapTool::Try_PlaceSelectedDeploy
// m_SelectedDeployAssetId가 비어 있는 경우 nullptr를 반환한다. m_SelectedDeployAssetId에 empty를 전달한다.
const Client::DEPLOY_PROP_ASSET_ENTRY* CMapTool::Get_SelectedDeployAsset() const
{
	// 판단 1. 빈 자산 ID로는 대상을 지정할 수 없다. 찾지 못한 경우에는 nullptr를 돌려준다.
	if (m_SelectedDeployAssetId.empty())
	{
		return nullptr;
	}

	return Authoring_Deploy().Get_Catalog().Find(m_SelectedDeployAssetId);
}

// 호출 위치 · CMapTool::Apply_AnimatedPropTransform
// entries에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const Client::DEPLOY_RUNTIME_ENTRY* CMapTool::Get_SelectedAnimatedProp() const
{
	// 판단 1. Get_Entries 호출에 필요한 m_iSelectedAnimatedPropPlacementId의 조건을 먼저 확인한다. 0u ==
	// m_iSelectedAnimatedPropPlacementId인 경우에는 빈 결과를 반환한다.
	if (0u == m_iSelectedAnimatedPropPlacementId)
	{
		return nullptr;
	}

	const vector<DEPLOY_RUNTIME_ENTRY>& entries = Authoring_Deploy().Get_Entries();
	const auto iter = std::find_if(
		entries.begin(),
		entries.end(),
		[this](const DEPLOY_RUNTIME_ENTRY& entry)
		{
			return entry.placement.runtimePlacementId == m_iSelectedAnimatedPropPlacementId;
		});

	return iter == entries.end() ? nullptr : &*iter;
}

// 1.f 값을 m_fAnimatedPropDraftScale에 대응시켜 기록한다.
void CMapTool::Sync_AnimatedPropTransformDraft()
{
	const DEPLOY_RUNTIME_ENTRY* selected = Get_SelectedAnimatedProp();

	// 판단 1. selected의 멤버 placement에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == selected)
	{
		m_iAnimatedPropDraftPlacementId = 0u;
		m_AnimatedPropDraftPosition = {};
		m_AnimatedPropDraftRotation = float4_t(0.f, 0.f, 0.f, 1.f);
		m_fAnimatedPropDraftScale = 1.f;
		return;
	}

	m_iAnimatedPropDraftPlacementId = selected->placement.runtimePlacementId;
	m_AnimatedPropDraftPosition = selected->placement.position;
	m_AnimatedPropDraftRotation = selected->placement.rotationQuaternion;
	m_fAnimatedPropDraftScale = selected->placement.uniformScale;
}

// 현재 저작 대상의 배치 소품 런타임을 선택해 그 소품들을 정리한다.
void CMapTool::Remove_DeployProps()
{
	Authoring_Deploy().Clear();
}

// 선택한 저작 대상 전체에 소품 상태를 적용하고 대응하는 내비게이션 차단 조건 결과를 상태로 남긴다.
void CMapTool::Set_DeployPhase(DEPLOY_PROP_STATE state)
{
	// 판단 1. m_DeployPhase 갱신에 필요한 state의 조건을 먼저 확인한다. !Authoring_Deploy().Set_State_All(state)인 경우에는 이
	// 호출을 끝낸다.
	if (!Authoring_Deploy().Set_State_All(state))
	{
		m_Status = Authoring_Deploy().Get_Status();
		return;
	}

	m_DeployPhase = state;

	const bool_t arenaDestroyed = DEPLOY_PROP_STATE::INTACT != state;

	if (!Set_NavigationCondition("VALTAN_ARENA_DESTROYED", arenaDestroyed) &&
		0 != m_RuntimeBlockerDocument.Get_RegionCount())
	{
		m_NavigationStatus = "Deploy visual state changed, but Nav blocker condition failed";
	}
}

// phase 값을 m_EnvironmentPhase에 기록한다. Set_RuntimeVisible에 entry, visible를 인자로 전달한다.
void CMapTool::Set_EnvironmentPhase(ENVIRONMENT_PHASE phase)
{
	m_EnvironmentPhase = phase;

	// 판단 1. Authoring_Placements()에는 개별 적용 대상이 들어 있다. Set_RuntimeVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (PLACED_ENTRY& entry : Authoring_Placements())
	{
		bool_t visible = entry.record.visible;

		if (entry.record.sourceLevel == "VALTAN_PHASE_SPACEHOLE")
		{
			visible = phase != ENVIRONMENT_PHASE::BASELINE;
		}
		else if (entry.record.sourceLevel == "VALTAN_PHASE_CHAOSGATE")
		{
			visible = phase == ENVIRONMENT_PHASE::CHAOS_GATE;
		}

		if (!m_bShowBernLandscape && IsBernLandscapePlacement(m_Catalog, entry.record))
		{
			visible = false;
		}

		Set_RuntimeVisible(entry, visible);
	}
}

// Find_Placement에 candidate를 인자로 전달한다.
uint64_t CMapTool::Allocate_EditorPlacementId()
{
	// 판단 1. 0은 발급 실패 값이고 상한을 넘는 값은 추출 배치에 쓰인다. 편집 번호를 1로 되감더라도 현재 목록에 이미
	// 있는 번호는 건너뛰어 새 배치가 기존 배치를 가리키지 않게 한다.
	for (size_t attempt = 0; attempt <= Authoring_Placements().size(); ++attempt)
	{
		if (0 == m_iNextPlacementId || m_iNextPlacementId > CMapPlacementDocument::MAX_EDITOR_PLACEMENT_ID)
		{
			m_iNextPlacementId = 1;
		}

		const uint64_t candidate = m_iNextPlacementId++;

		if (nullptr == Find_Placement(candidate))
		{
			return candidate;
		}
	}

	return 0;
}

wstring CMapTool::Make_LayerTag(const string& sourceLevel) const
{
	return CMapAssetManager::Make_LayerTag(sourceLevel);
}

// Try_PickPlacementPosition(picked) 검사를 통과하지 못한 경우 false를 반환한다. bestId 값을 인자 outRuntimePlacementId에 기록한다. entry.object->Get_WorldBounds에 center, halfExtents를 인자로 전달한다.
bool_t CMapTool::Try_PickDeployProp(uint64_t& outRuntimePlacementId, string& outFailure) const
{
	outFailure.clear();

	// 판단 1. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!Authoring_Deploy().Is_Loaded() || Authoring_Deploy().Get_Entries().empty())
	{
		outFailure = "Wall pick unavailable: DeployProp runtime is not ready";
		return false;
	}

	float3_t picked{};

	// 판단 2. std::abs도 picked를 사용하므로 먼저 Try_PickPlacementPosition의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Try_PickPlacementPosition(picked))
	{
		outFailure = "Wall pick missed: no rendered surface under the cursor";
		return false;
	}

	/* The depth pick returns the surface point of whatever was drawn, so the
	   owning prop is the one whose world bounds contain that point. Ties go to
	   the nearest centre so overlapping props stay selectable. */
	constexpr f32_t tolerance = 0.05f;
	uint64_t bestId = 0u;
	f32_t bestDistance = 0.f;
	size_t missingBounds = 0u;

	for (const DEPLOY_RUNTIME_ENTRY& entry : Authoring_Deploy().Get_Entries())
	{
		float3_t center{};
		float3_t halfExtents{};

		if (nullptr == entry.object || !entry.object->Get_WorldBounds(center, halfExtents))
		{
			++missingBounds;
			continue;
		}

		if (std::abs(picked.x - center.x) > halfExtents.x + tolerance ||
			std::abs(picked.y - center.y) > halfExtents.y + tolerance ||
			std::abs(picked.z - center.z) > halfExtents.z + tolerance)
		{
			continue;
		}

		const f32_t offsetX = picked.x - center.x;
		const f32_t offsetY = picked.y - center.y;
		const f32_t offsetZ = picked.z - center.z;
		const f32_t distance = offsetX * offsetX + offsetY * offsetY + offsetZ * offsetZ;

		if (0u == bestId || distance < bestDistance)
		{
			bestId = entry.placement.runtimePlacementId;
			bestDistance = distance;
		}
	}

	if (0u == bestId)
	{
		outFailure = "Wall pick missed: the rendered surface is not a loaded DeployProp";

		if (0u != missingBounds)
		{
			outFailure += " (" + std::to_string(missingBounds) + " props have no model bounds)";
		}

		return false;
	}

	outRuntimePlacementId = bestId;

	return true;
}

// 호출 위치 · CMapTool::Try_PickExistingModel
// Authoring_Placements()에서 placementId 값이 placementId와 일치하는 항목을 찾는다. 찾지 못하면 nullptr를 반환한다.
Client::CMapTool::PLACED_ENTRY* CMapTool::Find_Placement(uint64_t placementId)
{
	const auto iter = std::find_if(
		Authoring_Placements().begin(),
		Authoring_Placements().end(),
		[placementId](const PLACED_ENTRY& entry)
		{
			return entry.record.placementId == placementId;
		});

	return iter == Authoring_Placements().end() ? nullptr : &*iter;
}
NS_END
