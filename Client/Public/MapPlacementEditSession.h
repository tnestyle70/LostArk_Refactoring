#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

#ifdef _DEBUG
#include "Loading_MapCatalog.h"
#include "MapDataFormat.h"
#include "MapAssetManager.h"
#include "MapPublishRunner.h"

NS_BEGIN(Client)

class CTrigger_Box;
class IMapAuthoringHost;

/* Live map placement editing for the Debug World Scene Tool.

   The session borrows the placements of the Level that currently owns the
   Area (IMapAuthoringHost) exactly the way the Map Tool does when it is
   attached to a live map: the Level keeps owning every runtime container and
   the session only writes poses through CMapAssetManager.

   The authoring record of a placement is kept here, apart from the live
   entry, because a self motion or a sequence samples the live entry every
   frame; Save must store the authored pose, never a sampled one. */
class CMapPlacementEditSession final
{
public:

	// WorldSceneTool.cpp의 CWorldSceneTool::Begin_Editing에서 allowPartialLive·areaId 필드에 값을 기록한다.
	// MapPlacementEditSession.cpp의 CMapPlacementEditSession::Bind에서 allowPartialLive·areaId 값을 읽는다.
	struct BIND_DESC final
	{
		string areaId;
		std::filesystem::path sourceCatalog;
		std::filesystem::path sourcePlacements;
		std::filesystem::path sourceMaterials;
		/* MapCatalog metadata retained for callers. Placement saves publish only
		   placements and never rewrite lights or materials. */
		bool_t declaresLights = false;
		/* Keep every unloaded source row when editing a product map scope. */
		bool_t allowPartialLive = false;
	};

	/* Reads the authoring document of the Area and binds it to the live Level
	   that owns it. Captures the freshness baseline bytes. */
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CMapPlacementEditSession& operator=(const CMapPlacementEditSession&) = delete;
	// CMapPlacementEditSession의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CMapPlacementEditSession() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CMapPlacementEditSession(const CMapPlacementEditSession&) = delete;
	~CMapPlacementEditSession();

	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Begin_Editing
	bool_t Bind(const BIND_DESC& desc, string& outStatus);
	/* Drops the outline and the pick, keeps the draft in memory. */
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Update
	void End();
	/* Explicitly discard a detached draft; never invoked during Bind or failure. */
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	bool_t Discard_DetachedDraft();
	/* Per frame: reports a finished publish, ends the session when the Level
	   stopped owning the Area, and keeps the outline on the selected pose.
	   outlineVisible is false while the tool window is closed or hidden; the
	   outline is then removed and rebuilt when it shows again. */
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Update
	void Update(bool_t outlineVisible);

	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Select_Map
	// 현재 m_bBound 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Bound() const
	{
		return m_bBound;
	}
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	// 현재 m_bReadOnly 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_ReadOnly() const
	{
		return m_bReadOnly;
	}
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	// 현재 m_bDirty 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Dirty() const
	{
		return m_bDirty;
	}
	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Bind
	// m_PublishRunner.Is_Running에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_Publishing() const
	{
		return m_PublishRunner.Is_Running();
	}
	// 소유 객체의 m_AreaId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CWorldSceneTool::Render_DetailsBody(WorldSceneTool.cpp)
	const string& Get_AreaId() const
	{
		return m_AreaId;
	}
	// 소유 객체의 m_ReadOnlyReason에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_ReadOnlyReason() const
	{
		return m_ReadOnlyReason;
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CWorldSceneTool::Render_DetailsBody(WorldSceneTool.cpp)
	const string& Get_Status() const
	{
		return m_Status;
	}
	// 편집 작업의 상태 문구를 이동해 보관하고 이후 도구 화면에서 표시하게 한다.
	void Set_Status(string status)
	{
		m_Status = std::move(status);
	}
	/* True once after the set of draft rows changed. */
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Update
	bool_t Consume_RowsDirty();

	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_MapDetails
	// 이 객체에 저장된 m_iSelectedPlacementId 값을 반환한다.
	uint64_t Get_SelectedPlacementId() const
	{
		return m_iSelectedPlacementId;
	}
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Select_Map
	void Select_Placement(uint64_t placementId);
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Select_Deploy
	void Clear_Selection();
	// 소유 객체의 m_Draft에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<MAP_PLACEMENT_RECORD>& Get_Draft() const
	{
		return m_Draft;
	}
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Select_Map
	const MAP_PLACEMENT_RECORD* Find_Draft(uint64_t placementId) const;
	/* Read-only: the tool labels its rows from the same Area catalog. */
	// 소유 객체의 m_Catalog에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const CMapAssetCatalog& Get_Catalog() const
	{
		return m_Catalog;
	}
	/* Empty while the placement can take a transform edit, else the reason
	   the World tool shows next to the disabled widgets. */
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_MapDetails (반환값을 blocked에 저장)
	string Describe_EditBlock(uint64_t placementId) const;
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_MapDetails
	bool_t Is_SessionCreated(uint64_t placementId) const;

	/* One shot viewport pick. MainApp owns the click and calls back. */
	void Arm_Pick();
	void Cancel_Pick(string reason);
	// 현재 m_bPickArmed 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_PickArmed() const
	{
		return m_bPickArmed;
	}
	void Complete_Pick(const float3_t& worldPoint);

	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_MapDetails
	bool_t Apply_Transform(uint64_t placementId, const MAP_PLACEMENT_RECORD& staged);
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_MapDetails
	bool_t Duplicate_Selected();
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_MapDetails
	bool_t Delete_Selected();
	// Consecutive changes to one placement during a widget gesture form one history step.
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_MapDetails
	// true 값을 m_HistoryGesture에 기록한다.
	void Begin_EditGesture()
	{
		m_HistoryGesture = true;
		m_GestureRecorded = false;
	}
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Update
	// false 값을 m_HistoryGesture에 기록한다.
	void End_EditGesture()
	{
		m_HistoryGesture = false;
		m_GestureRecorded = false;
	}
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	// m_bBound가 참이고 m_bReadOnly, Is_Publishing(), m_UndoHistory.empty()가 거짓일 때만 true다.
	bool Can_Undo() const
	{
		return m_bBound && !m_bReadOnly && !Is_Publishing() && !m_UndoHistory.empty();
	}
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	// m_bBound가 참이고 m_bReadOnly, Is_Publishing(), m_RedoHistory.empty()가 거짓일 때만 true다.
	bool Can_Redo() const
	{
		return m_bBound && !m_bReadOnly && !Is_Publishing() && !m_RedoHistory.empty();
	}
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	// Apply_History에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Undo();
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	// Apply_History에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Redo();
	/* Writes the authoring document after the freshness check, keeps a
	   rollback copy and starts the Placements publish. */
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	bool_t Save();

private:
	// MapPlacementEditSession.cpp의 CMapPlacementEditSession::Refresh_Outline에서 object·placementId 필드에 값을 기록한다.
	struct OUTLINE final
	{
		uint64_t placementId = 0u;
		MAP_PLACEMENT_RECORD pose;
		shared_ptr<CTrigger_Box> object;
	};

	// MapPlacementEditSession.cpp의 CMapPlacementEditSession::Record_Edit에서 after·revisionAfter 필드에 값을 기록한다.
	// MapPlacementEditSession.cpp의 CMapPlacementEditSession::Apply_History에서 after·before 값을 읽는다.
	struct EDIT final
	{
		optional<MAP_PLACEMENT_RECORD> before, after;
		uint64_t selectedBefore = 0u, selectedAfter = 0u;
		uint64_t revisionBefore = 0u, revisionAfter = 0u;
	};
	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Delete_Selected (after에 std::nullopt 전달)
	void Record_Edit(
		optional<MAP_PLACEMENT_RECORD> before,
		optional<MAP_PLACEMENT_RECORD> after,
		uint64_t selectedBefore,
		uint64_t selectedAfter);
	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Undo
	bool Apply_History(bool redo);
	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Bind
	void Reset_History();

	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Save (반환값을 host에 저장)
	IMapAuthoringHost* Resolve_Host() const;
	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Apply_History
	MAP_RUNTIME_PLACED_ENTRY* Find_Entry(uint64_t placementId);
	// 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Describe_EditBlock (반환값을 entry에 저장)
	const MAP_RUNTIME_PLACED_ENTRY* Find_Entry(uint64_t placementId) const;
	void Remember_Draft(const MAP_PLACEMENT_RECORD& record);
	void Forget_Draft(uint64_t placementId);
	// 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Forget_Draft
	void Reindex_Draft();
	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Apply_History
	void Rebase_SelfMotions();
	// 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Duplicate_Selected (반환값을 placementId에 저장)
	uint64_t Allocate_EditorPlacementId();
	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Apply_History
	bool_t Can_ChangeStructure();
	// 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Update
	void Refresh_Outline();
	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::End
	void Remove_Outline();
	// 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Update
	void Poll_Publish();
	// 대표 호출 위치 · MapPlacementEditSession.cpp의 CMapPlacementEditSession::Save (반환값을 rollback에 저장)
	std::filesystem::path Rollback_CopyPath() const;
	vector<EDIT> m_UndoHistory, m_RedoHistory;
	uint64_t m_HistoryRevision = 0u, m_SavedRevision = 0u, m_NextRevision = 0u, m_RollbackRevision = 0u;
	bool m_HistoryReplay = false, m_HistoryGesture = false, m_GestureRecorded = false;

	bool_t m_bBound = false;
	bool_t m_bReadOnly = false;
	bool_t m_bDirty = false;
	bool_t m_bRowsDirty = false;
	bool_t m_bPickArmed = false;
	bool_t m_bRollbackValid = false;
	bool_t m_bDeclaresLights = false;
	bool_t m_bPreserveUnloadedRows = false;
	uint32_t m_iLevelIndex = ETOUI(LEVEL::END);
	uint64_t m_iSelectedPlacementId = 0u;
	uint64_t m_iNextPlacementId = 1u;
	string m_AreaId;
	string m_ReadOnlyReason;
	string m_Status;
	string m_BaselineBytes;
	string m_RollbackBytes;
	std::filesystem::path m_SourcePlacements;
	/* Source metadata plus a shared view of the Level's loaded material and
	   prototype owner. Rebinding never reparses the material DOM. */
	CMapAssetCatalog m_Catalog;
	vector<MAP_PLACEMENT_RECORD> m_Draft;
	unordered_map<uint64_t, size_t> m_DraftIndex;
	vector<uint64_t> m_SessionCreated;
	unordered_map<string, shared_ptr<Engine::CModel>> m_ModelCache;
	OUTLINE m_Outline;
	CMapPublishRunner m_PublishRunner;

};

NS_END
#endif
