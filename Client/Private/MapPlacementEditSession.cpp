#include "Loading_MapPlacement.h"
#include "Client_StdDefines.h"
#include "MapPlacementEditSession.h"

#ifdef _DEBUG
#include "GameInstance.h"
#include "MapAssetObject.h"
#include "MapAuthoringHost.h"
#include "MapStaticBatchObject.h"
#include "Trigger_Box.h"
#include <cmath>
#include <new>

/* Byte exact reads and writes of the placement document, so the save
   baseline, the rollback copy and the freshness check agree to the byte
   with what CMapPlacementDocument wrote. Same contract as the Map Tool's
   own helpers; a second tool may not use a looser one. */
// 대표 호출 위치 · CMapPlacementEditSession::Bind (path에 desc.sourcePlacements 전달)
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
static bool_t Read_DocumentBytes(const std::filesystem::path& path, string& outBytes)
{
	error_code error;
	const uintmax_t size = std::filesystem::file_size(path, error);

	// 판단 1. 롤백용 사본은 최대 64 MiB까지만 메모리에 읽는다. 읽기 도중 문서 길이가 바뀌거나 스트림이 실패하면 일부
	// 바이트를 복구 기준으로 채택하지 않는다.
	if (error || size > 64u * 1024u * 1024u)
	{
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		return false;
	}

	outBytes.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());

	return !input.bad() && outBytes.size() == size;
}

// 대표 호출 위치 · CMapPlacementEditSession::Save
// path, reopened를 ReadDocumentBytes에 전달하고 이 단계의 결과를 호출자에게 반환한다.
static bool_t Write_DocumentBytes(const std::filesystem::path& path, const string& bytes)
{
	ofstream output(path, std::ios::binary | std::ios::trunc);

	// 판단 1. Client::CMapPlacementEditSession::Save에서 이 반환값을 받으면 m_Status 값을 갱신한다.
	if (!output || !output.write(bytes.data(), static_cast<std::streamsize>(bytes.size())) || !output.flush())
	{
		return false;
	}

	output.close();
	string reopened;

	return Read_DocumentBytes(path, reopened) && reopened == bytes;
}

/* Same temporary then rename commit the document writer uses. */
// 호출 위치 · CMapPlacementEditSession::Poll_Publish
// 변경 내용을 temporary 임시 파일에 쓴 뒤 path 대상 경로로 교체한다. 작성 중인 데이터를 대상 파일에 나누어 쓰지 않는다.
static bool_t Write_DocumentBytesAtomic(const std::filesystem::path& path, const string& bytes)
{
	std::filesystem::path temporary = path;
	temporary += L".worldlevel.restore.tmp";

	if (!Write_DocumentBytes(temporary, bytes))
	{
		return false;
	}

	// 판단 1. 복구 바이트를 먼저 임시 파일로 완성한 뒤 원래 경로를 교체한다. 교체가 실패하면 임시 파일을 지워 원본에
	// 반쪽짜리 복구 내용을 남기지 않는다.
	if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		return false;
	}

	return true;
}

// 대표 호출 위치 · CMapPlacementEditSession::Refresh_Outline (left에 entry->record 전달)
// x, y, z 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
static bool_t SamePose(const Client::MAP_PLACEMENT_RECORD& left, const Client::MAP_PLACEMENT_RECORD& right)
{
	return left.position.x == right.position.x && left.position.y == right.position.y &&
		   left.position.z == right.position.z && left.rotationQuaternion.x == right.rotationQuaternion.x &&
		   left.rotationQuaternion.y == right.rotationQuaternion.y &&
		   left.rotationQuaternion.z == right.rotationQuaternion.z &&
		   left.rotationQuaternion.w == right.rotationQuaternion.w && left.signedScale.x == right.signedScale.x &&
		   left.signedScale.y == right.signedScale.y && left.signedScale.z == right.signedScale.z;
}

// 호출 위치 · CMapPlacementEditSession::Apply_Transform (scale에 entry->record.signedScale 전달)
// 세 축 배율의 곱이 음수이면 배치 변환이 한 축 이상 반사된 좌표계인지 판정한다.
static bool_t Is_Mirrored(const float3_t& scale)
{
	return scale.x * scale.y * scale.z < 0.f;
}

NS_BEGIN(Client)

// host가 null인 경우 false를 반환한다. catalog의 내용을 m_Catalog로 이동해 보관한다. desc.allowPartialLive 값을 m_bPreserveUnloadedRows에 대응시켜 기록한다.
bool_t CMapPlacementEditSession::Bind(const BIND_DESC& desc, string& outStatus)
{
	try
	{
		if (m_bDirty || Is_Publishing())
		{
			outStatus =
				"The previous placement draft is preserved. Save it while its Area is active, or explicitly discard the detached draft before binding again.";
			return false;
		}

		IMapAuthoringHost* host = Find_ActiveMapAuthoringHost();

		// 판단 1. host의 멤버 Get_MapAuthoringCatalog에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == host)
		{
			outStatus = "The current Level owns no live map. Enter the Level that owns this Area.";
			return false;
		}

		if (host->Get_MapAuthoringCatalog().Get_AreaId() != desc.areaId)
		{
			outStatus = "The current Level owns " + host->Get_MapAuthoringCatalog().Get_AreaId() +
						"; enter the Level that owns " + desc.areaId + " to edit its placements.";
			return false;
		}

		if (desc.sourceCatalog.empty() || desc.sourcePlacements.empty())
		{
			outStatus = "MapCatalog declares no authoring catalog/placement pair for " + desc.areaId + ".";
			return false;
		}

		CMapAssetCatalog catalog;

		if (!catalog.Load_SourceMetadata(desc.sourceCatalog, desc.sourcePlacements, desc.areaId, desc.sourceMaterials))
		{
			outStatus = catalog.Get_Status();
			return false;
		}

		string readOnlyReason;

		/* Read placement sidecars from the loaded runtime owner before parsing
		   the full source rows. No second material DOM or material vector copy. */
		if (!catalog.Bind_RuntimeView(host->Get_MapAuthoringCatalog()))
		{
			readOnlyReason = catalog.Get_Status() + "; the rows are listed for inspection only.";
		}

		string bytes;

		if (!Read_DocumentBytes(desc.sourcePlacements, bytes))
		{
			outStatus = "Could not read " + desc.sourcePlacements.filename().string() + " for the save baseline.";
			return false;
		}

		vector<MAP_PLACEMENT_RECORD> records;

		// 판단 2. index.reserve도 records를 사용하므로 먼저 Read의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!CMapPlacementDocument::Read(desc.sourcePlacements, catalog, records, outStatus))
		{
			return false;
		}

		string parsedBytes;

		if (!Read_DocumentBytes(desc.sourcePlacements, parsedBytes) || parsedBytes != bytes)
		{
			outStatus = "Source changed during binding. The previous draft is preserved.";
			return false;
		}

		unordered_map<uint64_t, size_t> index;
		index.reserve(records.size());

		for (size_t row = 0; row < records.size(); ++row)
		{
			index.emplace(records[row].placementId, row);
		}

		if (readOnlyReason.empty())
		{
			const auto& live = host->Get_MapAuthoringPlacements();
			unordered_set<uint64_t> liveIds;
			liveIds.reserve(live.size());
			bool parity = index.size() == records.size() && (desc.allowPartialLive || live.size() == records.size());

			for (const auto& entry : live)
			{
				const auto row = index.find(entry.record.placementId);

				// 판단 3. liveIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 parity에 false 값을 저장한다.
				if (row == index.end() || !liveIds.insert(entry.record.placementId).second ||
					records[row->second].assetId != entry.record.assetId)
				{
					parity = false;
					break;
				}
			}

			if (!parity)
			{
				readOnlyReason =
					"Source/live placement identities differ; inspection remains available. No rows will be replaced.";
			}
		}

		// Allocate indexes, names and diagnostics before detaching a clean draft.
		string areaId = desc.areaId;
		std::filesystem::path sourcePlacements = desc.sourcePlacements;
		string status = readOnlyReason.empty() ? "Editing " + areaId + " on " + string(host->Get_MapAuthoringLabel()) +
													 ": " + std::to_string(records.size()) +
													 " placements. Select an object, then edit its transform."
											   : readOnlyReason;

		outStatus = status;
		static_assert(std::is_nothrow_move_assignable_v<CMapAssetCatalog>);
		End();
		m_SessionCreated.clear();
		Reset_History();
		m_iNextPlacementId = 1u;
		m_bDirty = false;
		m_bPreserveUnloadedRows = desc.allowPartialLive;
		m_AreaId.swap(areaId);
		m_SourcePlacements.swap(sourcePlacements);
		m_bDeclaresLights = desc.declaresLights;
		m_iLevelIndex = host->Get_MapAuthoringLevelIndex();
		m_Catalog = std::move(catalog);
		m_Draft.swap(records);
		m_DraftIndex.swap(index);
		m_BaselineBytes.swap(bytes);
		m_bReadOnly = !readOnlyReason.empty();
		m_ReadOnlyReason.swap(readOnlyReason);
		m_bRowsDirty = true;
		m_Status.swap(status);
		m_bBound = true;
		return true;
	}
	catch (const std::bad_alloc&)
	{
		// A diagnostic itself must not turn memory pressure into a second throw.
		try
		{
			outStatus =
				"Placement editing ran out of memory. The previous draft is preserved; inspection remains available.";
		}
		catch (...)
		{
		}

		return false;
	}
	catch (const exception&)
	{
		try
		{
			outStatus =
				"Placement editing could not load its source. The previous draft is preserved; inspection remains available.";
		}
		catch (...)
		{
		}

		return false;
	}
}

// false 값을 m_bPickArmed에 기록한다. m_ModelCache를 비워 등록된 항목을 정리한다.
void CMapPlacementEditSession::End()
{
	m_bPickArmed = false;
	Remove_Outline();
	m_bBound = false;
	m_iSelectedPlacementId = 0u;
	m_ModelCache.clear();
}

bool_t CMapPlacementEditSession::Discard_DetachedDraft()
{
	// 판단 1. m_bBound 조건이 켜진 경우 또는 Is_Publishing 검사를 통과한 경우 false를 반환한다. false 값을 m_bDirty에 기록한다.
	if (m_bBound || Is_Publishing())
	{
		return false;
	}

	m_Draft.clear();
	m_DraftIndex.clear();
	m_SessionCreated.clear();
	Reset_History();
	m_bDirty = false;
	m_bRowsDirty = true;
	m_Status = "Detached placement draft explicitly discarded.";

	return true;
}

// 직접 호출 · CWorldSceneTool::Update(WorldSceneTool.cpp)
// m_bBound 조건이 꺼진 경우 이 단계에서 반환한다.
void CMapPlacementEditSession::Update(const bool_t outlineVisible)
{
	Poll_Publish();

	if (!m_bBound)
	{
		return;
	}

	IMapAuthoringHost* host = Find_ActiveMapAuthoringHost();

	// 판단 1. 레벨 번호·Area ID와 편집 중인 카탈로그가 여전히 같은 소유자를 가리켜야 한다. 다른 레벨로 넘어갔으면
	// 연결을 끊고 미저장 초안을 남겨 새 맵에 잘못 쓰는 일을 막는다.
	if (nullptr == host || host->Get_MapAuthoringLevelIndex() != m_iLevelIndex ||
		host->Get_MapAuthoringCatalog().Get_AreaId() != m_AreaId ||
		(!m_bReadOnly && !m_Catalog.Is_RuntimeViewOf(host->Get_MapAuthoringCatalog())))
	{
		End();
		m_Status = "Editing ended: the current Level no longer owns " + m_AreaId +
				   ". The unsaved draft is preserved. It must be explicitly discarded before a new binding.";
		return;
	}

	if (!outlineVisible)
	{
		/* The window that owns the selection is closed, so the green box goes
		   with it; reopening rebuilds it from the same selection. */
		Remove_Outline();
		return;
	}

	Refresh_Outline();
}

// false 값을 m_bRowsDirty에 기록한다.
bool_t CMapPlacementEditSession::Consume_RowsDirty()
{
	const bool_t dirty = m_bRowsDirty;

	m_bRowsDirty = false;

	return dirty;
}

// 호출 위치 · CMapPlacementEditSession::Find_Entry
IMapAuthoringHost* CMapPlacementEditSession::Resolve_Host() const
{
	// 판단 1. 현재 맵 저작 호스트를 찾고 세션 바인딩 조건을 만족하는 대상만 돌려준다.
	IMapAuthoringHost* host = Find_ActiveMapAuthoringHost();

	if (nullptr == host || !m_bBound || host->Get_MapAuthoringLevelIndex() != m_iLevelIndex ||
		host->Get_MapAuthoringCatalog().Get_AreaId() != m_AreaId ||
		(!m_bReadOnly && !m_Catalog.Is_RuntimeViewOf(host->Get_MapAuthoringCatalog())))
	{
		return nullptr;
	}

	return host;
}

// live에서 placementId 값이 placementId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
MAP_RUNTIME_PLACED_ENTRY* CMapPlacementEditSession::Find_Entry(const uint64_t placementId)
{
	IMapAuthoringHost* host = Resolve_Host();

	// 판단 1. host의 멤버 Get_MapAuthoringPlacements에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == host || 0u == placementId)
	{
		return nullptr;
	}

	vector<MAP_RUNTIME_PLACED_ENTRY>& live = host->Get_MapAuthoringPlacements();
	const auto found = std::find_if(
		live.begin(),
		live.end(),
		[placementId](const MAP_RUNTIME_PLACED_ENTRY& entry)
		{
			return entry.record.placementId == placementId;
		});

	return found == live.end() ? nullptr : &*found;
}

// 읽기 전용 조회도 같은 placement ID 검색을 사용해 편집 세션의 항목을 찾는다.
const MAP_RUNTIME_PLACED_ENTRY* CMapPlacementEditSession::Find_Entry(const uint64_t placementId) const
{
	return const_cast<CMapPlacementEditSession*>(this)->Find_Entry(placementId);
}

// 호출 위치 · CMapPlacementEditSession::Describe_EditBlock
// placementId를 키로 m_DraftIndex에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
const MAP_PLACEMENT_RECORD* CMapPlacementEditSession::Find_Draft(const uint64_t placementId) const
{
	const auto found = m_DraftIndex.find(placementId);

	return found == m_DraftIndex.end() ? nullptr : &m_Draft[found->second];
}

// placementId에 이미 대응하는 초안 레코드가 있으면 교체하고 없으면 목록과 인덱스에 새 항목으로 기록한다.
void CMapPlacementEditSession::Remember_Draft(const MAP_PLACEMENT_RECORD& record)
{
	const auto found = m_DraftIndex.find(record.placementId);

	// 판단 1. m_DraftIndex의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 m_DraftIndex.emplace을 호출한다.
	if (found == m_DraftIndex.end())
	{
		m_DraftIndex.emplace(record.placementId, m_Draft.size());
		m_Draft.push_back(record);
	}
	else
	{
		m_Draft[found->second] = record;
	}
}

// 지정한 배치 ID를 초안 목록에서 제거하고 남은 항목 순서에 맞게 조회 인덱스를 재구성한다.
void CMapPlacementEditSession::Forget_Draft(const uint64_t placementId)
{
	std::erase_if(
		m_Draft,
		[placementId](const MAP_PLACEMENT_RECORD& record)
		{
			return record.placementId == placementId;
		});
	Reindex_Draft();
}

// m_DraftIndex에 보관한 항목을 비운다. m_DraftIndex에 clear를 전달한다.
void CMapPlacementEditSession::Reindex_Draft()
{
	m_DraftIndex.clear();
	m_DraftIndex.reserve(m_Draft.size());

	for (size_t index = 0; index < m_Draft.size(); ++index)
	{
		m_DraftIndex.emplace(m_Draft[index].placementId, index);
	}
}

void CMapPlacementEditSession::Rebase_SelfMotions()
{
	// 판단 1. 현재 저작 호스트가 있으면 스스로 이동하는 맵 객체들의 기준을 새 배치에 맞추도록 요청한다.
	if (IMapAuthoringHost* host = Resolve_Host())
	{
		host->Rebase_MapAuthoringSelfMotions(m_Draft);
	}
}

// host가 null인 경우 0을 반환한다. Find_Entry에 candidate를 인자로 전달한다.
uint64_t CMapPlacementEditSession::Allocate_EditorPlacementId()
{
	IMapAuthoringHost* host = Resolve_Host();

	// 판단 1. host의 멤버 Get_MapAuthoringPlacements에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == host)
	{
		return 0u;
	}

	/* Live entries and the authoring draft agree after a bind, but a draft row
	   can outlive its entry mid edit, so both id sets are checked. */
	const size_t attempts = host->Get_MapAuthoringPlacements().size() + m_Draft.size();

	for (size_t attempt = 0; attempt <= attempts; ++attempt)
	{
		if (0u == m_iNextPlacementId || m_iNextPlacementId > CMapPlacementDocument::MAX_EDITOR_PLACEMENT_ID)
		{
			m_iNextPlacementId = 1u;
		}

		const uint64_t candidate = m_iNextPlacementId++;

		if (nullptr == Find_Entry(candidate) && !m_DraftIndex.contains(candidate))
		{
			return candidate;
		}
	}

	return 0u;
}

// host가 null인 경우 false를 반환한다.
bool_t CMapPlacementEditSession::Can_ChangeStructure()
{
	IMapAuthoringHost* host = Resolve_Host();

	// 판단 1. host의 멤버 Can_ChangeMapAuthoringStructure에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == host)
	{
		m_Status = "The current Level no longer owns " + m_AreaId + ".";
		return false;
	}

	string reason;

	if (!host->Can_ChangeMapAuthoringStructure(reason))
	{
		m_Status = reason.empty()
					   ? "Stop active arena/Object/Composition playback before adding or deleting map objects."
					   : reason;
		return false;
	}

	return true;
}

// 호출 위치 · CMapPlacementEditSession::Complete_Pick
// placementId 값을 m_iSelectedPlacementId에 기록한다.
void CMapPlacementEditSession::Select_Placement(const uint64_t placementId)
{
	if (m_iSelectedPlacementId != placementId)
	{
		End_EditGesture();
	}

	m_iSelectedPlacementId = placementId;
}

// m_iSelectedPlacementId를 0u로 되돌린다.
void CMapPlacementEditSession::Clear_Selection()
{
	End_EditGesture();
	m_iSelectedPlacementId = 0u;
	Remove_Outline();
}

// 호출 위치 · CMapPlacementEditSession::Delete_Selected
// 지정한 배치 ID가 이 편집 세션에서 생성한 목록에 포함되어 있는지 검사한다.
bool_t CMapPlacementEditSession::Is_SessionCreated(const uint64_t placementId) const
{
	return std::find(m_SessionCreated.begin(), m_SessionCreated.end(), placementId) != m_SessionCreated.end();
}

// 호출 위치 · CMapPlacementEditSession::Apply_Transform
// 입력 placementId를 Find_Draft에 전달한다.
string CMapPlacementEditSession::Describe_EditBlock(const uint64_t placementId) const
{
	if (m_bReadOnly)
	{
		return m_ReadOnlyReason;
	}

	const MAP_PLACEMENT_RECORD* draft = Find_Draft(placementId);
	const MAP_RUNTIME_PLACED_ENTRY* entry = Find_Entry(placementId);

	if (nullptr == draft || nullptr == entry)
	{
		return "This placement is not part of the live Level; it stays listed for inspection.";
	}

	if (draft->sourceLevel.starts_with("VALTAN_PHASE_"))
	{
		return "Phase-driven placement (VALTAN_PHASE_): the encounter owns its visibility, so it is not edited here.";
	}

	const MAP_ASSET_ENTRY* asset = m_Catalog.Find(draft->assetId);

	// 판단 1. asset의 멤버 renderProfile에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == asset)
	{
		return "Asset is not in the Area catalog: " + draft->assetId;
	}

	if (MAP_ASSET_RENDER_MODE::BACKGROUND == asset->renderProfile.renderMode)
	{
		return "Backdrop asset (BACKGROUND): it encloses the stage, is not pickable in the viewport and is not edited here.";
	}

	bool_t runtimeVisible = draft->visible;

	if (draft->visible && CMapAssetManager::Try_GetRuntimeVisible(*entry, runtimeVisible) && !runtimeVisible)
	{
		return "Hidden by a runtime override (sequence / customizing / floor swap); edits wait until it shows again.";
	}

	return string{};
}

void CMapPlacementEditSession::Arm_Pick()
{
	// 판단 1. 편집 세션이 바인딩되어 있을 때만 월드 위치 선택을 시작하고 취소 조작을 상태로 안내한다.
	if (!m_bBound)
	{
		return;
	}

	m_bPickArmed = true;
	m_Status = "Pick armed: click a map object in the viewport to select it (Esc / right-click cancels).";
}

// 현재 직접 호출 지점은 확인되지 않았다.
void CMapPlacementEditSession::Cancel_Pick(string reason)
{
	// 판단 1. 월드 위치 선택 대기를 해제하고, reason에 취소 사유가 있을 때만 상태 문구를 바꾼다.
	m_bPickArmed = false;

	if (!reason.empty())
	{
		m_Status = std::move(reason);
	}
}

// 위치 선택 대기를 먼저 해제한 뒤 현재 저작 호스트에 월드 좌표 선택 결과를 반영하고 성공·실패 상태를 남긴다.
void CMapPlacementEditSession::Complete_Pick(const float3_t& worldPoint)
{
	m_bPickArmed = false;
	IMapAuthoringHost* host = Resolve_Host();

	// 판단 1. host의 멤버 Get_MapAuthoringPlacements에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == host)
	{
		m_Status = "The current Level no longer owns " + m_AreaId + "; the pick was dropped.";
		return;
	}

	uint64_t placementId = 0u;
	size_t containingCount = 0u;

	if (!CMapAssetManager::Try_Resolve_PickedPlacement(
			m_iLevelIndex,
			m_Catalog,
			host->Get_MapAuthoringPlacements(),
			m_ModelCache,
			worldPoint,
			placementId,
			containingCount))
	{
		m_Status = "Picked geometry is not a map placement of " + m_AreaId +
				   "; selection unchanged (Pick World Object again).";
		return;
	}

	Select_Placement(placementId);

	const MAP_PLACEMENT_RECORD* draft = Find_Draft(placementId);
	const MAP_ASSET_ENTRY* asset = nullptr == draft ? nullptr : m_Catalog.Find(draft->assetId);
	string status = "Picked placement #" + std::to_string(placementId) + " (" +
					(nullptr != asset ? asset->label : (nullptr != draft ? draft->assetId : string("?"))) + ")";

	if (containingCount > 1u)
	{
		status += "; " + std::to_string(containingCount) +
				  " nested bounds contain the point, the smallest was chosen - use the list to pick another";
	}
	else if (0u == containingCount)
	{
		status += " by its nearest bounding sphere";
	}

	m_Status = status + ".";
}

// 호출 위치 · CMapPlacementEditSession::Apply_History
// blocked가 비어 있지 않은 경우 false를 반환한다. true 값을 m_bDirty에 기록한다. 입력 staged와 m_iLevelIndex, m_Catalog를 CMapAssetManager::Apply_PlacementTransform에 전달한다.
bool_t CMapPlacementEditSession::Apply_Transform(const uint64_t placementId, const MAP_PLACEMENT_RECORD& staged)
{
	const string blocked = Describe_EditBlock(placementId);

	if (!blocked.empty())
	{
		m_Status = blocked;
		return false;
	}

	IMapAuthoringHost* host = Resolve_Host();
	MAP_RUNTIME_PLACED_ENTRY* entry = Find_Entry(placementId);

	if (nullptr == host || nullptr == entry)
	{
		m_Status = "The current Level no longer owns " + m_AreaId + ".";
		return false;
	}

	const auto* draft = Find_Draft(placementId);

	// 판단 1. draft의 멤버 visible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!draft)
	{
		return false;
	}

	if (SamePose(*draft, staged) && draft->visible == staged.visible)
	{
		return true;
	}

	MAP_PLACEMENT_RECORD before, after, draftAfter;

	try
	{
		before = *draft;
		after = draftAfter = staged;

		if (!m_HistoryReplay)
		{
			m_UndoHistory.reserve(m_UndoHistory.size() + 1u);
		}
	}
	catch (const std::bad_alloc&)
	{
		m_Status = "Transform history allocation failed; the draft and runtime were preserved.";
		return false;
	}

	const bool_t wasBatched = nullptr != entry->batch;
	const bool_t parityFlip = wasBatched && Is_Mirrored(entry->record.signedScale) != Is_Mirrored(staged.signedScale);
	string applyStatus;

	if (CMapAssetManager::PLACEMENT_TRANSFORM_RESULT::APPLIED !=
		CMapAssetManager::Apply_PlacementTransform(m_iLevelIndex, m_Catalog, *entry, staged, applyStatus))
	{
		m_Status = applyStatus +
				   (parityFlip ? " (mirror parity migration failed; the batch and its visibility were preserved)."
							   : (wasBatched ? " (the batch and its visibility were preserved)." : "."));
		return false;
	}

	m_Draft[m_DraftIndex.at(placementId)] = std::move(draftAfter);
	Record_Edit(std::move(before), std::move(after), m_iSelectedPlacementId, m_iSelectedPlacementId);
	m_bDirty = true;
	Rebase_SelfMotions();

	return true;
}

// m_bReadOnly 조건이 켜진 경우 false를 반환한다. m_Draft와 stagedDraft의 내용을 교환해 준비한 결과를 반영한다. Record_Edit에 std::nullopt, sourceId, placementId를 인자로 전달한다.
bool_t CMapPlacementEditSession::Duplicate_Selected()
{
	if (m_bReadOnly)
	{
		m_Status = m_ReadOnlyReason;
		return false;
	}

	if (!Can_ChangeStructure())
	{
		return false;
	}

	IMapAuthoringHost* host = Resolve_Host();
	const MAP_PLACEMENT_RECORD* source = Find_Draft(m_iSelectedPlacementId);

	// 판단 1. host의 멤버 Get_MapAuthoringPlacements에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == host || nullptr == source || nullptr == Find_Entry(m_iSelectedPlacementId))
	{
		m_Status = "Select a placed object before duplicating.";
		return false;
	}

	const MAP_ASSET_ENTRY* asset = m_Catalog.Find(source->assetId);

	if (nullptr == asset)
	{
		m_Status = "Duplicate rejected: asset is not in the catalog: " + source->assetId;
		return false;
	}

	const uint64_t placementId = Allocate_EditorPlacementId();

	if (0u == placementId)
	{
		m_Status = "No editor placement ID is available";
		return false;
	}

	/* Asset, pose, visibility and baked lighting come from the authored
	   record; only the identity is new, so the publisher accepts the row
	   exactly like a freshly placed editor object. */
	MAP_PLACEMENT_RECORD record = *source;
	const uint64_t sourceId = record.placementId;
	record.placementId = placementId;
	record.sourcePlacementId = "editor:" + m_AreaId + ":" + std::to_string(placementId);
	record.sourceLevel = "EDITOR";
	record.transformSource = "editor";

	vector<MAP_PLACEMENT_RECORD> stagedDraft;
	unordered_map<uint64_t, size_t> stagedIndex;
	vector<uint64_t> stagedCreated;
	MAP_PLACEMENT_RECORD historyAfter;

	try
	{
		stagedDraft = m_Draft;
		stagedIndex = m_DraftIndex;
		stagedCreated = m_SessionCreated;
		stagedIndex.emplace(placementId, stagedDraft.size());
		stagedDraft.push_back(record);
		stagedCreated.push_back(placementId);
		historyAfter = record;
		host->Get_MapAuthoringPlacements().reserve(host->Get_MapAuthoringPlacements().size() + 1u);
		m_UndoHistory.reserve(m_UndoHistory.size() + 1u);
	}
	catch (const std::bad_alloc&)
	{
		m_Status = "Duplicate staging failed; the draft and runtime were preserved.";
		return false;
	}

	MAP_RUNTIME_PLACED_ENTRY placed{};

	if (!CMapAssetManager::Create_Placement(m_iLevelIndex, m_Catalog, record, placed))
	{
		m_Status = "Failed to clone map object for " + asset->id;
		return false;
	}

	host->Get_MapAuthoringPlacements().push_back(std::move(placed));
	m_Draft.swap(stagedDraft);
	m_DraftIndex.swap(stagedIndex);
	m_SessionCreated.swap(stagedCreated);
	m_iSelectedPlacementId = placementId;
	End_EditGesture();
	Record_Edit(nullopt, std::move(historyAfter), sourceId, placementId);
	m_bDirty = true;
	m_bRowsDirty = true;
	Rebase_SelfMotions();
	m_Status = "Duplicated placement #" + std::to_string(sourceId) + " as #" + std::to_string(placementId) + " (" +
			   asset->label + ") at the same pose; drag Position to move it.";

	return true;
}

// m_bReadOnly 조건이 켜진 경우 false를 반환한다. m_Draft와 stagedDraft의 내용을 교환해 준비한 결과를 반영한다.
bool_t CMapPlacementEditSession::Delete_Selected()
{
	if (m_bReadOnly)
	{
		m_Status = m_ReadOnlyReason;
		return false;
	}

	const uint64_t placementId = m_iSelectedPlacementId;

	if (!Is_SessionCreated(placementId))
	{
		m_Status =
			"Delete removes only session duplicates. Use Visible to retain the identity of an original placement.";
		return false;
	}

	if (!Can_ChangeStructure())
	{
		return false;
	}

	IMapAuthoringHost* host = Resolve_Host();

	// 판단 1. host의 멤버 Get_MapAuthoringPlacements에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == host)
	{
		m_Status = "The current Level no longer owns " + m_AreaId + ".";
		return false;
	}

	vector<MAP_RUNTIME_PLACED_ENTRY>& live = host->Get_MapAuthoringPlacements();
	const auto found = std::find_if(
		live.begin(),
		live.end(),
		[placementId](const MAP_RUNTIME_PLACED_ENTRY& entry)
		{
			return entry.record.placementId == placementId;
		});

	// 판단 2. live의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == live.end())
	{
		m_Status = "The duplicate is no longer in the live Level.";
		return false;
	}

	const auto* authored = Find_Draft(placementId);

	if (!authored)
	{
		m_Status = "The duplicate has no authoring record; deletion was not applied.";
		return false;
	}

	MAP_PLACEMENT_RECORD deleted;
	vector<MAP_PLACEMENT_RECORD> stagedDraft;
	unordered_map<uint64_t, size_t> stagedIndex;
	vector<uint64_t> stagedCreated;

	try
	{
		deleted = *authored;
		stagedDraft = m_Draft;
		stagedCreated = m_SessionCreated;
		std::erase_if(
			stagedDraft,
			[placementId](const auto& row)
			{
				return row.placementId == placementId;
			});
		stagedIndex.reserve(stagedDraft.size());

		for (size_t i = 0u; i < stagedDraft.size(); ++i)
		{
			stagedIndex.emplace(stagedDraft[i].placementId, i);
		}

		std::erase(stagedCreated, placementId);

		if (!m_HistoryReplay)
		{
			m_UndoHistory.reserve(m_UndoHistory.size() + 1u);
		}
	}
	catch (const std::bad_alloc&)
	{
		m_Status = "Delete staging failed; the draft and runtime were preserved.";
		return false;
	}

	if (nullptr != found->object)
	{
		if (FAILED(
				CGameInstance::Get().Remove_GameObject_from_Layer(
					m_iLevelIndex,
					found->layerTag,
					static_pointer_cast<CGameObject>(found->object))))
		{
			m_Status = "Delete failed: the duplicate stays in the Level.";
			return false;
		}
	}
	// 판단 3. found->batch의 참조를 얻은 경우에만 멤버 Set_InstanceVisible에 접근한다.
	else if (nullptr != found->batch)
	{
		if (FAILED(found->batch->Set_InstanceVisible(placementId, false)))
		{
			m_Status = "Delete failed: the batched instance stays visible.";
			return false;
		}
	}
	else
	{
		m_Status = "Delete failed: the duplicate has no runtime representation.";
		return false;
	}

	live.erase(found);
	m_Draft.swap(stagedDraft);
	m_DraftIndex.swap(stagedIndex);
	m_SessionCreated.swap(stagedCreated);
	Clear_Selection();
	Record_Edit(std::move(deleted), nullopt, placementId, 0u);
	m_bDirty = true;
	m_bRowsDirty = true;
	Rebase_SelfMotions();
	m_Status = "Deleted the duplicate #" + std::to_string(placementId) + ".";

	return true;
}

// m_UndoHistory, m_RedoHistory를 비우고 m_HistoryReplay 값을 false로 되돌린다.
void CMapPlacementEditSession::Reset_History()
{
	m_UndoHistory.clear();
	m_RedoHistory.clear();
	m_HistoryRevision = m_SavedRevision = m_NextRevision = m_RollbackRevision = 0u;
	m_HistoryReplay = false;
	End_EditGesture();
}

// m_RedoHistory에 보관한 항목을 비운다.
void CMapPlacementEditSession::Record_Edit(
	optional<MAP_PLACEMENT_RECORD> before,
	optional<MAP_PLACEMENT_RECORD> after,
	uint64_t selectedBefore,
	uint64_t selectedAfter)
{
	if (m_HistoryReplay)
	{
		return;
	}

	const uint64_t revision = ++m_NextRevision;

	// 판단 1. 한 번의 드래그에서 같은 배치의 위치가 여러 번 바뀌어도 되돌리기는 한 번이다. 처음 위치는 보존하고 끝
	// 위치·선택·리비전만 갱신하며 새 편집으로 이전 다시 실행 이력은 비운다.
	if (m_HistoryGesture && m_GestureRecorded && before && after && !m_UndoHistory.empty() &&
		m_UndoHistory.back().before && m_UndoHistory.back().after &&
		m_UndoHistory.back().after->placementId == before->placementId)
	{
		auto& edit = m_UndoHistory.back();
		edit.after = std::move(after);
		edit.selectedAfter = selectedAfter;
		edit.revisionAfter = revision;
	}
	else
	{
		m_UndoHistory.push_back(
			{std::move(before), std::move(after), selectedBefore, selectedAfter, m_HistoryRevision, revision});

		if (m_UndoHistory.size() > 64u)
		{
			m_UndoHistory.erase(m_UndoHistory.begin());
		}
	}

	m_HistoryRevision = revision;
	m_GestureRecorded = m_HistoryGesture;
	m_RedoHistory.clear();
}

bool CMapPlacementEditSession::Undo()
{
	return Apply_History(false);
}

bool CMapPlacementEditSession::Redo()
{
	return Apply_History(true);
}

NS_END
NS_BEGIN(Client)

// Can_ChangeStructure 검사를 통과하지 못한 경우 false를 반환한다. true 값을 m_HistoryReplay에 기록한다. Apply_Transform에 id를 인자로 전달한다.
bool CMapPlacementEditSession::Apply_History(bool redo)
{
	if (redo ? !Can_Redo() : !Can_Undo())
	{
		m_Status = "No placement history is available, or publishing is in progress.";
		return false;
	}

	if (!Can_ChangeStructure())
	{
		return false;
	}

	auto& source = redo ? m_RedoHistory : m_UndoHistory;
	auto& destination = redo ? m_UndoHistory : m_RedoHistory;
	EDIT edit;

	try
	{
		edit = source.back();
		destination.reserve(destination.size() + 1u);
	}
	catch (const std::bad_alloc&)
	{
		m_Status = "Placement history allocation failed; the draft and history were preserved.";
		return false;
	}

	const auto& expected = redo ? edit.before : edit.after;
	const auto& target = redo ? edit.after : edit.before;
	const uint64_t id = expected ? expected->placementId : target->placementId;
	auto* host = Resolve_Host();
	const auto* current = Find_Draft(id);

	// 판단 1. host의 멤버 Get_MapAuthoringPlacements에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!host || (expected ? (!current || current->assetId != expected->assetId ||
							  current->sourcePlacementId != expected->sourcePlacementId ||
							  !SamePose(*current, *expected) || current->visible != expected->visible)
						   : current != nullptr))
	{
		m_Status = "Placement history conflicts with the current draft; selection and history were preserved.";
		return false;
	}

	const uint64_t previousSelection = m_iSelectedPlacementId;
	bool applied = false;

	End_EditGesture();
	m_HistoryReplay = true;

	if (expected && target)
	{
		applied = Apply_Transform(id, *target);
	}
	else if (expected)
	{
		m_iSelectedPlacementId = id;
		applied = Delete_Selected();
	}
	else if (target && !Find_Entry(id) && CMapPlacementDocument::Is_Valid(*target, m_Catalog))
	{
		vector<MAP_PLACEMENT_RECORD> stagedDraft;
		unordered_map<uint64_t, size_t> stagedIndex;
		vector<uint64_t> stagedCreated;

		try
		{
			stagedDraft = m_Draft;
			stagedIndex = m_DraftIndex;
			stagedCreated = m_SessionCreated;
			stagedIndex.emplace(id, stagedDraft.size());
			stagedDraft.push_back(*target);
			stagedCreated.push_back(id);
			host->Get_MapAuthoringPlacements().reserve(host->Get_MapAuthoringPlacements().size() + 1u);
		}
		catch (const std::bad_alloc&)
		{
			m_HistoryReplay = false;
			m_Status = "Placement recreation staging failed; the draft and history were preserved.";
			return false;
		}

		MAP_RUNTIME_PLACED_ENTRY placed{};

		if (CMapAssetManager::Create_Placement(m_iLevelIndex, m_Catalog, *target, placed))
		{
			host->Get_MapAuthoringPlacements().push_back(std::move(placed));
			m_Draft.swap(stagedDraft);
			m_DraftIndex.swap(stagedIndex);
			m_SessionCreated.swap(stagedCreated);
			Rebase_SelfMotions();
			applied = true;
		}
		else
		{
			m_Status = "Could not recreate the deleted placement; the draft and history were preserved.";
		}
	}
	else
	{
		m_Status = "Placement history target is invalid or its stable ID is already live.";
	}

	m_HistoryReplay = false;

	if (!applied)
	{
		m_iSelectedPlacementId = previousSelection;
		return false;
	}

	m_HistoryRevision = redo ? edit.revisionAfter : edit.revisionBefore;
	m_iSelectedPlacementId = redo ? edit.selectedAfter : edit.selectedBefore;
	destination.push_back(std::move(edit));
	source.pop_back();
	m_bDirty = m_HistoryRevision != m_SavedRevision;
	m_bRowsDirty = true;
	m_Status = redo ? "Placement edit redone; selection restored." : "Placement edit undone; selection restored.";

	return true;
}

// 배치 원본 경로에 프로세스 식별값을 붙여 편집 세션의 롤백 사본 경로를 만든다.
std::filesystem::path CMapPlacementEditSession::Rollback_CopyPath() const
{
	std::filesystem::path rollback = m_SourcePlacements;
	rollback += L"." + std::to_wstring(GetCurrentProcessId()) + L".worldlevel.rollback";

	return rollback;
}

// m_bReadOnly 조건이 켜진 경우 false를 반환한다. currentBytes의 내용을 m_RollbackBytes로 이동해 보관한다. m_Catalog에서 entry.record.assetId에 대응하는 항목을 찾는다.
bool_t CMapPlacementEditSession::Save()
{
	if (m_bReadOnly)
	{
		m_Status = m_ReadOnlyReason;
		return false;
	}

	if (m_PublishRunner.Is_Running())
	{
		m_Status = "Publish in progress; Save again when it finishes.";
		return false;
	}

	IMapAuthoringHost* host = Resolve_Host();

	// 판단 1. host의 멤버 Get_MapAuthoringPlacements에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == host)
	{
		m_Status = "The current Level no longer owns " + m_AreaId + "; nothing was written.";
		return false;
	}

	vector<MAP_PLACEMENT_RECORD> document;
	const vector<MAP_RUNTIME_PLACED_ENTRY>& live = host->Get_MapAuthoringPlacements();

	if (m_bPreserveUnloadedRows)
	{
		document = m_Draft;
	}
	else
	{
		document.reserve(live.size());
	}

	unordered_set<uint64_t> liveIds;

	// 판단 2. document에 넣을 값은 live의 각 항목에서 가져온다.
	for (const MAP_RUNTIME_PLACED_ENTRY& entry : live)
	{
		const bool_t hasObject = nullptr != entry.object;
		const bool_t hasBatch = nullptr != entry.batch;

		// 판단 2-1. liveIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (hasObject == hasBatch || !liveIds.insert(entry.record.placementId).second ||
			nullptr == m_Catalog.Find(entry.record.assetId))
		{
			m_Status = "Save aborted: runtime representation is invalid for placement #" +
					   std::to_string(entry.record.placementId) + ".";
			return false;
		}

		/* The authored record, never the live one: a self motion or a sequence
		   samples the live entry every frame. */
		const MAP_PLACEMENT_RECORD* draft = Find_Draft(entry.record.placementId);

		if (m_bPreserveUnloadedRows && (nullptr == draft || draft->assetId != entry.record.assetId))
		{
			m_Status = "Save aborted: live/source identity changed. Draft preserved.";
			return false;
		}

		MAP_PLACEMENT_RECORD stored = nullptr != draft ? *draft : entry.record;

		if (stored.sourceLevel.starts_with("VALTAN_PHASE_"))
		{
			stored.visible = false;
		}

		if (!CMapPlacementDocument::Is_Valid(stored, m_Catalog))
		{
			m_Status = "Save aborted: placement #" + std::to_string(stored.placementId) + " has an invalid transform.";
			return false;
		}

		if (!m_bPreserveUnloadedRows)
		{
			document.push_back(std::move(stored));
		}
	}

	for (auto& stored : document)
	{
		if (stored.sourceLevel.starts_with("VALTAN_PHASE_"))
		{
			stored.visible = false;
		}

		if (!CMapPlacementDocument::Is_Valid(stored, m_Catalog))
		{
			m_Status = "Save aborted: an unloaded source row failed validation. Draft preserved.";
			return false;
		}
	}

	string currentBytes;

	// 판단 3. ReadDocumentBytes도 m_SourcePlacements를 사용하므로 먼저 ReadDocumentBytes의 결과를 확인한다. 이 경우에는 false를
	// 반환한다.
	if (!Read_DocumentBytes(m_SourcePlacements, currentBytes))
	{
		m_Status = "Save conflict: could not read the placement document on disk. Draft preserved.";
		return false;
	}

	if (currentBytes != m_BaselineBytes)
	{
		m_Status = "Save conflict: map source changed on disk. Draft preserved; Reload before saving.";
		return false;
	}

	const std::filesystem::path rollback = Rollback_CopyPath();

	if (!Write_DocumentBytes(rollback, currentBytes))
	{
		m_Status = "Save aborted: could not write the rollback copy " + rollback.string();
		return false;
	}

	string latestBytes;

	if (!Read_DocumentBytes(m_SourcePlacements, latestBytes) || latestBytes != currentBytes)
	{
		m_Status = "Save conflict: concurrent source change after backup. Draft preserved.";
		return false;
	}

	string writeStatus;

	if (!CMapPlacementDocument::Write(
			m_SourcePlacements,
			m_AreaId,
			document,
			m_Catalog,
			writeStatus,
			nullptr,
			&currentBytes))
	{
		error_code removeError;
		std::filesystem::remove(rollback, removeError);
		m_Status = writeStatus;
		return false;
	}

	string savedBytes;

	if (!Read_DocumentBytes(m_SourcePlacements, savedBytes))
	{
		error_code removeError;
		std::filesystem::remove(rollback, removeError);
		m_Status =
			"Saved " + m_SourcePlacements.string() + ", but its bytes could not be read back; publish was not started.";
		return false;
	}

	m_BaselineBytes = savedBytes;
	End_EditGesture();
	m_RollbackRevision = m_SavedRevision;
	m_SavedRevision = m_HistoryRevision;
	m_bDirty = false;
	m_RollbackBytes = std::move(currentBytes);
	m_bRollbackValid = true;

	string publishStatus;

	if (!m_PublishRunner.Start(m_AreaId, "Placements", L"WorldSceneTool-Placements", publishStatus))
	{
		/* The authoring file is saved; only the runtime rebuild did not start,
		   so the pre-save copy is not needed any more. */
		error_code removeError;
		std::filesystem::remove(rollback, removeError);
		m_bRollbackValid = false;
		m_RollbackBytes.clear();
		m_Status = "Saved " + m_SourcePlacements.string() + ". Publish did not start: " + publishStatus +
				   " Run Tools/MapPipeline/Publish-MapAuthoring.ps1 -AreaId " + m_AreaId +
				   " -Scope Placements -Mode Publish, then reload the Client.";
		return true;
	}

	m_Status = "Saved " + m_SourcePlacements.string() + " (" + std::to_string(document.size()) +
			   " placements); publishing " + m_AreaId + "...";

	return true;
}

// false 값을 m_bRollbackValid에 기록한다. WriteDocumentBytesAtomic에 m_SourcePlacements, m_RollbackBytes를 인자로 전달한다.
void CMapPlacementEditSession::Poll_Publish()
{
	bool_t succeeded = false;
	uint32_t exitCode = 0u;

	if (!m_PublishRunner.Poll(succeeded, exitCode))
	{
		return;
	}

	const string areaId = m_PublishRunner.Get_AreaId();
	const string logPath = m_PublishRunner.Get_LogPath().string();
	const std::filesystem::path rollback = m_bRollbackValid ? Rollback_CopyPath() : std::filesystem::path{};

	if (succeeded)
	{
		if (!rollback.empty())
		{
			error_code removeError;
			std::filesystem::remove(rollback, removeError);
		}

		m_bRollbackValid = false;
		m_RollbackBytes.clear();
		string produced = "Client/Bin/DataFiles/Map/" + areaId + ".mapplacements";

		m_Status = "Published " + areaId + ": " + produced + ". Source: " + m_SourcePlacements.generic_string() +
				   ". The next Client run loads the runtime file. Log: " + logPath;
		return;
	}

	/* Put the source back so authoring and runtime cannot disagree; the
	   publisher already rolled its own runtime files back. */
	string restore;

	if (m_bRollbackValid)
	{
		string current;

		// 판단 1. 게시 실패 뒤에는 저장 직후 바이트와 현재 원본이 같을 때만 이전 파일을 복구한다. 그사이 다른 편집자가
		// 저장했으면 최신 파일과 복구용 사본을 모두 남긴다.
		if (Read_DocumentBytes(m_SourcePlacements, current) && current == m_BaselineBytes)
		{
			if (Write_DocumentBytesAtomic(m_SourcePlacements, m_RollbackBytes))
			{
				m_BaselineBytes = m_RollbackBytes;
				m_SavedRevision = m_RollbackRevision;
				m_bDirty = m_HistoryRevision != m_SavedRevision;
				error_code removeError;
				std::filesystem::remove(rollback, removeError);
				restore = "Authoring file restored to its pre-save bytes; the draft stays dirty for another Save.";
			}
			else
			{
				restore =
					"Could not restore the authoring file; its pre-save copy remains at " + rollback.string() + ".";
			}
		}
		else
		{
			restore = "Authoring file changed since the Save, so it was left as is; the pre-save copy remains at " +
					  rollback.string() + ".";
		}
	}

	m_bRollbackValid = false;
	m_RollbackBytes.clear();
	m_Status = "Publish failed for " + areaId + " (exit " + std::to_string(exitCode) +
			   "); the publisher rolled its runtime files back. " + restore +
			   " Retry with Tools/MapPipeline/Publish-MapAuthoring.ps1 -AreaId " + areaId +
			   " -Scope Placements -Mode Publish. Log: " + logPath;
}

// box의 내용을 m_Outline.object로 이동해 보관한다. m_Outline.object->Apply_Descriptor에 desc를 인자로 전달한다.
void CMapPlacementEditSession::Refresh_Outline()
{
	MAP_RUNTIME_PLACED_ENTRY* entry = Find_Entry(m_iSelectedPlacementId);

	if (nullptr == entry || m_iLevelIndex >= ETOUI(LEVEL::END))
	{
		if (nullptr != m_Outline.object || 0u != m_Outline.placementId)
		{
			Remove_Outline();
		}

		return;
	}

	/* Self motion, sequences and the transform widgets all write entry.record,
	   so a changed pose is enough to know the box has to follow. */
	if (entry->record.placementId == m_Outline.placementId && SamePose(entry->record, m_Outline.pose))
	{
		return;
	}

	const MAP_ASSET_ENTRY* asset = m_Catalog.Find(entry->record.assetId);
	const shared_ptr<Engine::CModel> model =
		nullptr == asset
			? nullptr
			: CMapAssetManager::Find_PlacementModel(m_iLevelIndex, m_Catalog, entry->record.assetId, m_ModelCache);
	float3_t minimum{};
	float3_t maximum{};

	if (nullptr == asset || nullptr == model ||
		!CMapAssetManager::Try_Get_PlacementWorldBounds(*asset, model, entry->record, minimum, maximum))
	{
		/* Remember the attempt so it is not retried every frame. */
		Remove_Outline();
		m_Outline.placementId = entry->record.placementId;
		m_Outline.pose = entry->record;
		return;
	}

	CTrigger_Box::TRIGGER_BOX_DESC desc{};
	desc.placementId = std::to_string(entry->record.placementId);
	desc.position =
		float3_t((minimum.x + maximum.x) * 0.5f, (minimum.y + maximum.y) * 0.5f, (minimum.z + maximum.z) * 0.5f);
	desc.halfExtents = float3_t(
		(std::max)((maximum.x - minimum.x) * 0.5f, 0.01f),
		(std::max)((maximum.y - minimum.y) * 0.5f, 0.01f),
		(std::max)((maximum.z - minimum.z) * 0.5f, 0.01f));
	desc.yawDegrees = 0.f;
	/* Enabled, non-collision: the green of the wire box palette. */
	desc.isEnabled = true;
	desc.isCollisionBox = false;

	if (nullptr != m_Outline.object && m_Outline.placementId == entry->record.placementId)
	{
		(void)m_Outline.object->Apply_Descriptor(desc);
		m_Outline.pose = entry->record;
		m_Outline.object->Set_AuthoringVisible(true);
		return;
	}

	Remove_Outline();
	shared_ptr<CGameObject> gameObject;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				m_iLevelIndex,
				TEXT("Prototype_GameObject_TriggerBox"),
				m_iLevelIndex,
				TEXT("Layer_TriggerBoxes"),
				&desc,
				&gameObject)))
	{
		m_Outline.placementId = entry->record.placementId;
		m_Outline.pose = entry->record;
		m_Status = "Selected #" + desc.placementId +
				   "; outline unavailable (TriggerBox prototype is not registered for this Level).";
		return;
	}

	shared_ptr<CTrigger_Box> box = dynamic_pointer_cast<CTrigger_Box>(gameObject);

	// 판단 1. box의 멤버 Set_Selected에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == box)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(m_iLevelIndex, TEXT("Layer_TriggerBoxes"), gameObject);
		m_Outline.placementId = entry->record.placementId;
		m_Outline.pose = entry->record;
		m_Status = "Selected #" + desc.placementId + "; outline unavailable (TriggerBox clone type mismatch).";
		return;
	}

	box->Set_Selected(false);
	box->Set_AuthoringVisible(true);
	m_Outline.placementId = entry->record.placementId;
	m_Outline.pose = entry->record;
	m_Outline.object = std::move(box);
}

void CMapPlacementEditSession::Remove_Outline()
{
	// 판단 1. 편집 중인 레벨이 현재 레벨인 경우 선택 윤곽 객체를 전용 레이어에서 제거하고 윤곽 상태를 정리한다.
	if (nullptr != m_Outline.object && m_iLevelIndex < ETOUI(LEVEL::END) &&
		CGameInstance::Get().Get_CurrentLevelID() == m_iLevelIndex)
	{
		CGameInstance::Get().Remove_GameObject_from_Layer(
			m_iLevelIndex,
			TEXT("Layer_TriggerBoxes"),
			static_pointer_cast<CGameObject>(m_Outline.object));
	}

	m_Outline = OUTLINE{};
}

CMapPlacementEditSession::~CMapPlacementEditSession()
{
	Remove_Outline();
}

NS_END
#endif
