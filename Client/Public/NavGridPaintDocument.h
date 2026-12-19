#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

enum class NAVGRID_AUTHORING_CELL_STATE : uint8_t
{
	WALKABLE,
	BLOCKED,
	NO_SURFACE,
};

enum class NAVGRID_PAINT_OVERRIDE : uint8_t
{
	INHERIT,
	FORCE_BLOCKED,
	FORCE_WALKABLE,
};

// MapTool_Navigation.cpp의 CMapTool::Try_PlaceNavigationBounds에서 isReady·position 필드에 값을 기록한다.
// MapTool_NavigationBake.cpp의 CMapTool::Render_NavigationBakeControls에서 cellSize·size 값을 읽는다.
struct NAVGRID_BAKE_DESC final
{
	float3_t position = {};
	float3_t size = float3_t(30.f, 10.f, 30.f);
	f32_t yawDegrees = 0.f;
	f32_t cellSize = 0.5f;
	f32_t maxSlopeDegrees = 50.f;
	bool_t isReady = false;
};

// MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationOverlay에서 bake·cellSize 값을 읽는다.
struct NAVGRID_AUTHORING_DESC final
{
	string areaId;
	uint32_t width = {};
	uint32_t height = {};
	f32_t cellSize = {};
	f32_t originX = {};
	f32_t originZ = {};
	NAVGRID_BAKE_DESC bake;
};

// MapTool_NavigationBake.cpp의 CMapTool::Preview_NavigationBake에서 참조하는 자료형이다.
struct NAV_SOURCE_CELL final
{
	bool_t surfaceResolved = false;
	bool_t baseWalkable = false;
	f32_t height = {};
};

class CNavGridPaintDocument final
{
public:
	static constexpr uint32_t MAX_CELL_COUNT = 1000000;
	static constexpr uint32_t MAX_BRUSH_RADIUS = 8;

public:
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea (sourcePath에 descriptor.navigationSource 전달)
	bool_t Load(const std::filesystem::path& sourcePath, const std::filesystem::path& paintPath, string& outStatus);
	/* FORCE_WALKABLE can author a missing floor at the picked world Y.
	   Existing floor heights stay unchanged unless replaceResolvedHeight is
	   explicitly enabled. That option requires a finite height; otherwise a
	   non-finite height keeps the historical resolved-cell-only behaviour. */
	// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Try_PaintNavigation
	bool_t Paint(
		int32_t cellX,
		int32_t cellZ,
		uint32_t brushRadius,
		NAVGRID_PAINT_OVERRIDE overrideState,
		f32_t authoredHeight = (numeric_limits<f32_t>::quiet_NaN)(),
		bool_t replaceResolvedHeight = false);
	// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Save_Navigation
	bool_t Save_Paint(const std::filesystem::path& paintPath, string& outStatus);
	bool_t Export_Runtime(const std::filesystem::path& runtimePath, string& outStatus) const;

public:
	// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Save_Navigation
	// 현재 m_isReady 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Ready() const
	{
		return m_isReady;
	}
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Save_AllAuthoring
	// 현재 m_isDirty 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Dirty() const
	{
		return m_isDirty;
	}
	// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Validate_WorldNpcBehaviorNavigation
	bool_t Is_ValidCell(int32_t cellX, int32_t cellZ) const;
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Place_WorldNpcBatch
	bool_t World_ToCell(fvector_t worldPosition, int32_t& outCellX, int32_t& outCellZ) const;
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Place_WorldNpcBatch (반환값을 cellIndex에 저장)
	uint32_t To_Index(int32_t cellX, int32_t cellZ) const;
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Place_WorldNpcBatch
	NAVGRID_AUTHORING_CELL_STATE Get_CellState(uint32_t index) const;
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Place_WorldNpcBatch
	bool_t Has_ResolvedHeight(uint32_t index) const;
	// Published-cell comparison must not use the display-only propagated height.
	// 호출 위치 · LevelNavigationDebug.cpp의 CLevelNavigationDebug::Reload
	// Has_ResolvedHeight(index) 검사를 통과한 경우 m_SourceCells[index].height를 반환한다. 그 밖에는 0.f를 반환한다.
	f32_t Get_RuntimeCellHeight(uint32_t index) const
	{
		return Has_ResolvedHeight(index) ? m_SourceCells[index].height : 0.f;
	}
	// MapTool overlay-only height; runtime export uses m_SourceCells directly.
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Place_WorldNpcBatch
	f32_t Get_CellHeight(uint32_t index) const;
	// 대표 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationOverlay
	uint32_t Get_CellCount() const;
	// 대표 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Bake_Navigation
	uint32_t Get_BlockedCount() const;
	// 대표 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationDiagnostics
	uint32_t Get_ForcedWalkableCount() const;
	// 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Render_NavigationBakeControls (반환값을 heights에 저장)
	uint32_t Get_HeightOverrideCount() const;
	// 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationDiagnostics (반환값을 surfaceCells에 저장)
	uint32_t Get_ResolvedHeightCount() const;
	// 소유 객체의 m_Desc에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevelNavigationDebug::Reload(LevelNavigationDebug.cpp)
	const NAVGRID_AUTHORING_DESC& Get_Desc() const
	{
		return m_Desc;
	}
	// 소유 객체의 m_Desc.bake에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Switch_EditorArea(MapTool_Area.cpp)
	const NAVGRID_BAKE_DESC& Get_BakeDesc() const
	{
		return m_Desc.bake;
	}

private:
	NAVGRID_AUTHORING_DESC m_Desc;
	vector<NAV_SOURCE_CELL> m_BakedSourceCells;
	vector<NAV_SOURCE_CELL> m_SourceCells;
	vector<NAVGRID_PAINT_OVERRIDE> m_CellOverrides;
	/* NaN means that the bake owns the height. A finite value is an authored
	height correction for a resolved surface whose upper overlapping mesh was
	selected by the single-layer bake. */
	vector<f32_t> m_CellHeightOverrides;
	vector<f32_t> m_OverlayHeights;
	bool_t m_isReady = false;
	bool_t m_isDirty = false;
};

NS_END
