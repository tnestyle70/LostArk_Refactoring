#pragma once

#include "Client_StdDefines.h"
#include "KoukuSaydonCompositionDocument.h"

#ifdef _DEBUG
#include "MapStaticChunkObject.h"
#include "WorldLevelHierarchy.h"

NS_BEGIN(Client)

enum class WORLD_LEVEL_COMPOSITION_OWNER
{
	ACTION,
	SEQUENCE
};
/* Scene requests use the live World Scene inspector; this inventory owns no
   second placement draft or GPU world-point selection path. */
enum class WORLD_LEVEL_REQUEST_KIND
{
	OPEN_MAP,
	OPEN_WORLD_OBJECT,
	OPEN_COMPOSITION,
	OPEN_LIGHT,
	FOCUS,
	PICK_IN_SCENE,
	OPEN_GUIDE,
	SET_CHUNK_MODE,
	INSPECT_PLACEMENT,
	INSPECT_METADATA,
	INSPECT_OPTIMIZATION_SELECTION
};

// WorldLevelTool.cpp의 CWorldLevelTool::Refresh에서 areaId·deploy 필드에 값을 기록한다.
// WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool에서 chunkEnabled·chunkHlodEnabled 값을 읽는다.
struct WORLD_LEVEL_TOOL_REQUEST final
{
	WORLD_LEVEL_REQUEST_KIND kind = WORLD_LEVEL_REQUEST_KIND::OPEN_MAP;
	string areaId;
	uint64_t placementId = 0u;
	// 모델 검토는 stable ID만 전달한다. 현재 runtime/catalog 검증과 source-model 중복 제거는 수신 owner가 맡는다.
	vector<uint64_t> placementIds;
	bool deploy = false;
	string sequenceInstanceId;
	string objectId;
	string sourceItemId;
	string patternId;
	string occurrenceId;
	WORLD_LEVEL_COMPOSITION_OWNER compositionOwner = WORLD_LEVEL_COMPOSITION_OWNER::ACTION;
	float3_t position{};
	float focusRadius = 8.f;
	bool chunkEnabled = true, chunkHlodEnabled = true;
	uint64_t runtimeGeneration = 0u;
};

// Read-only projection of the existing authoring owners. Requests carry stable
// IDs; opening an owner must preserve its in-memory draft and its save contract.
class CWorldLevelTool final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CWorldLevelTool& operator=(const CWorldLevelTool&) = delete;
	CWorldLevelTool();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CWorldLevelTool(const CWorldLevelTool&) = delete;
	~CWorldLevelTool();

	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	void Open(const string& activeAreaId);
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Open
	// areaId 값을 m_ActiveAreaId에 보관한다.
	void Set_ActiveArea(const string& areaId);
	// 소유 객체의 m_SelectedAreaId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_SelectedAreaId() const
	{
		return m_SelectedAreaId;
	}
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldSceneTool
	void Sync_LiveSelection(const string& areaId, uint64_t placementId, bool deploy, bool force = false);
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Debug_OpenWorldObjectDetails
	// m_ShowMetadata를 false로 되돌린다.
	void Hide_MetadataDetails()
	{
		m_ShowMetadata = false;
	}
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldLevelTool
	void Set_CompositionView(
		WORLD_LEVEL_COMPOSITION_OWNER owner, const KOUKU_SAYDON_COMPOSITION_DOCUMENT* document, uint64_t generation);
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	void Render();
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	void Render_MetadataDetails();
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	bool Needs_ChunkView(const string& area, const void* source, uint64_t generation) const;
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	void Set_ChunkView(
		string area,
		const void* source,
		uint64_t generation,
		vector<MAP_CHUNK_DEBUG_ROW> rows,
		bool enabled,
		bool hlodEnabled);
	// 소유 객체의 m_ChunkRows에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CWorldLevelTool::Render_ChunkBounds(WorldLevelAuthoring.cpp)
	const vector<MAP_CHUNK_DEBUG_ROW>& Get_ChunkView() const
	{
		return m_ChunkRows;
	}
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	void Render_ChunkBounds() const;
	// 호출 위치 · WorldLevelAuthoring.cpp의 CWorldLevelTool::Render_ChunkBounds
	// 월드 레벨 도구가 열려 있고 경계 표시와 청크 원본이 있으며 청크의 Area가 활성·선택 Area와 모두 일치할 때만 청크 경계를 표시한다.
	bool Show_ChunkBounds() const
	{
		return m_Open && m_ShowChunkBounds && m_ChunkSource && m_ChunkArea == m_ActiveAreaId &&
			   m_ChunkArea == m_SelectedAreaId;
	}
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render_ChunkView (반환값을 allBounds에 저장)
	// 전체 표시가 켜졌거나 선택된 청크가 없으면 모든 청크의 경계를 표시하도록 한다.
	bool Show_AllChunkBounds() const
	{
		return m_ShowAllChunkBounds || m_SelectedChunk == UINT32_MAX;
	}
	// 호출 위치 · WorldLevelAuthoring.cpp의 CWorldLevelTool::Render_ChunkBounds
	// 이 객체에 저장된 m_SelectedChunk 값을 반환한다.
	uint32_t Get_SelectedChunk() const
	{
		return m_SelectedChunk;
	}
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldSceneTool
	// 현재 m_Open 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Open() const
	{
		return m_Open;
	}
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	bool Consume_InteractionRequest();
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	bool Consume_Request(WORLD_LEVEL_TOOL_REQUEST& request);
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldLevelTool
	// 월드 레벨 도구가 표시할 최신 작업 결과 문구를 넘겨받아 저장한다.
	void Set_Status(string status)
	{
		m_Status = std::move(status);
	}

private:
	// WorldLevelTool.cpp의 CWorldLevelTool::Load_Areas에서 id·label 필드에 값을 기록한다.
	// WorldLevelTool.cpp의 CWorldLevelTool::Open에서 id 값을 읽는다.
	struct AREA final
	{
		string id;
		string label;
		std::filesystem::path catalog, placements, materials, deployCatalog, deployPlacements;
		std::filesystem::path sequences, gameplay, lights, effects;
	};
	// WorldLevelTool.cpp의 CWorldLevelTool::Refresh에서 anchor·assetId 필드에 값을 기록한다.
	// WorldLevelTool.cpp의 CWorldLevelTool::Rebuild_Tree에서 anchor·kind 값을 읽는다.
	struct ROW final
	{
		string key, name, kind, assetId, anchor, status, sourceLevel;
		WORLD_LEVEL_TOOL_REQUEST target;
		bool hasPosition = false;
		bool canEdit = true;
		bool visible = true;
		uint32_t startMs = 0u, durationMs = 0u;
		bool timed = false;
	};
	// WorldLevelTool.cpp의 CWorldLevelTool::Set_CompositionView에서 document·generation 필드에 값을 기록한다.
	// WorldLevelTool.cpp의 CWorldLevelTool::Rebuild_Rows에서 document 값을 읽는다.
	struct COMPOSITION_VIEW final
	{
		optional<KOUKU_SAYDON_COMPOSITION_DOCUMENT> document;
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT* source = nullptr;
		uint64_t generation = 0u;
	};
	// These nodes only organize the inventory. They never own runtime transforms.
	// WorldLevelTool.cpp의 CWorldLevelTool::Rebuild_Tree에서 folderId·id 필드에 값을 기록한다.
	// WorldLevelTool.cpp의 CWorldLevelTool::Render_Tree에서 children·folderId 값을 읽는다.
	struct TREE_NODE final
	{
		string id, label, folderId;
		size_t parent = SIZE_MAX, row = SIZE_MAX;
		vector<size_t> children;
		bool matches = true, branchMatches = true;
	};
	// 월드 계층 패널의 표시 행을 원본 노드 인덱스와 트리 깊이에 연결해 들여쓰기와 행 선택에 사용한다.
	struct VISIBLE_NODE final
	{
		size_t node = 0u;
		uint32_t depth = 0u;
	};
	enum class PARENT_ACTION
	{
		NONE,
		CREATE,
		RENAME,
		MOVE,
		REMOVE
	};
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Sync_LiveSelection (반환값을 selection에 저장)
	WORLD_LEVEL_TOOL_REQUEST Build_MapOptimizationRequest() const;
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render
	void Render_MapOptimizationSelection();
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render
	void Render_ChunkView();
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render
	void Render_Tree();
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render
	void Render_HierarchyControls();
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Move_Selection
	void Remember_HierarchySelection();
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render_HierarchyControls
	bool Apply_HierarchyHistory(bool redo);
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render
	void Render_ParentDialog();
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render
	void Rebuild_Tree();
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render_Tree
	void Rebuild_VisibleTree();
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render_Tree
	void Select_Node(size_t node, bool control, bool shift);
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Sync_LiveSelection (node에 found->second 전달)
	void Reveal_Node(size_t node);
	bool Move_Selection(const string& parent, const string& newName = {});
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render_Tree (action에 PARENT_ACTION::CREATE 전달)
	void Begin_ParentAction(PARENT_ACTION action);
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Sync_LiveSelection
	bool Row_Matches(const ROW& row, const string& search) const;
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render
	const ROW* Selected_Row() const;
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Open
	bool Load_Areas();
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Open
	bool Refresh();
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render
	void Rebuild_Rows();
	// 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Rebuild_Rows
	void Append_CompositionRows(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, WORLD_LEVEL_COMPOSITION_OWNER owner, bool draft);
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render
	void Request_Edit(const ROW& row);
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Render
	void Request_Focus(const ROW& row);

	vector<MAP_CHUNK_DEBUG_ROW> m_ChunkRows;
	string m_ChunkArea;
	const void* m_ChunkSource = nullptr;
	uint64_t m_ChunkGeneration = 0u;
	std::chrono::steady_clock::time_point m_ChunkNextRefresh{};
	uint32_t m_SelectedChunk = UINT32_MAX;
	bool m_ShowChunkBounds = false, m_ShowAllChunkBounds = false;
	bool m_ChunkEnabled = true, m_ChunkHlodEnabled = true;
	bool m_Open = false;
	bool m_InteractionRequested = false;
	bool m_RowsDirty = true;
	bool m_FilterDirty = true, m_TreeDirty = true, m_VisibleDirty = true;
	string m_ActiveAreaId, m_SelectedAreaId, m_SelectedKey, m_Status;
	vector<AREA> m_Areas;
	vector<ROW> m_SavedRows, m_Rows;
	CWorldLevelHierarchy m_Hierarchy;
	vector<TREE_NODE> m_Nodes;
	vector<VISIBLE_NODE> m_VisibleNodes;
	unordered_map<string, size_t> m_NodeIndex, m_RowIndex;
	unordered_set<string> m_ExpandedNodes, m_SelectedNodes;
	string m_SelectedNode, m_SelectionAnchor, m_ScrollToNode;
	string m_LastLiveArea, m_LastLiveKey;
	bool m_ShowMetadata = false, m_MetadataOpen = false;
	PARENT_ACTION m_ParentAction = PARENT_ACTION::NONE;
	array<char, 256u> m_ParentName{};
	string m_ParentDestination, m_ParentDialogFolder;
	unordered_set<string> m_ParentSelection;
	uint64_t m_DragToken = 0u;
	unordered_set<string> m_DragSelection;
	bool m_ParentDialogRequested = false;
	string m_FilterSearch;
	int m_FilterKind = -1;
	array<COMPOSITION_VIEW, 2u> m_Compositions;
	array<optional<KOUKU_SAYDON_COMPOSITION_DOCUMENT>, 2u> m_SavedCompositions;
	array<char, 256u> m_Search{};
	int m_KindFilter = 0;
	optional<WORLD_LEVEL_TOOL_REQUEST> m_Request;

};
NS_END
#endif
