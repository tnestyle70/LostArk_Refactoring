#pragma once

#include "Client_StdDefines.h"
#include "NavGridPaintDocument.h"

NS_BEGIN(Client)

// MapTool_Navigation.cpp의 CMapTool::Set_NavigationCondition에서 지역 선언에 쓰는 형식이다.
struct NAV_RUNTIME_BLOCKER_REGION final
{
	string id;
	string conditionId;
	bool_t activateWhenConditionTrue = true;
	vector<uint8_t> cells;
};

class CNavRuntimeBlockerDocument final
{
public:
	static constexpr uint32_t MAX_REGION_COUNT = 256;

public:
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea (path에 descriptor.navigationBlockers 전달)
	bool_t Load(const std::filesystem::path& path, const NAVGRID_AUTHORING_DESC& expectedDesc, string& outStatus);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionAreaControls
	bool_t Add_Region(const string& id, const string& conditionId, bool_t activateWhenConditionTrue, string& outStatus);
	// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Try_PaintNavigation
	bool_t Paint(size_t regionIndex, int32_t cellX, int32_t cellZ, uint32_t brushRadius, bool_t included);
	// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Save_Navigation
	bool_t Save(const std::filesystem::path& path, string& outStatus);

public:
	// 대표 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationPanel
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
	// 소유 객체의 m_Desc에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Validate_WorldNpcBehaviorNavigation(MapTool_Navigation.cpp)
	const NAVGRID_AUTHORING_DESC& Get_Desc() const
	{
		return m_Desc;
	}
	// 대표 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Bake_Navigation
	// m_Regions의 원소 수를 반환한다.
	size_t Get_RegionCount() const
	{
		return m_Regions.size();
	}
	// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Set_NavigationCondition (반환값을 region에 저장)
	const NAV_RUNTIME_BLOCKER_REGION* Get_Region(size_t index) const;
	// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Set_NavigationCondition
	uint32_t Get_RegionCellCount(size_t index) const;
	// 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationOverlay
	bool_t Is_CellInRegion(size_t regionIndex, uint32_t cellIndex) const;
	// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Register_RuntimeBlockers (반환값을 cells에 저장)
	vector<uint32_t> Get_CellIndices(size_t regionIndex) const;

private:
	NAVGRID_AUTHORING_DESC m_Desc;
	vector<NAV_RUNTIME_BLOCKER_REGION> m_Regions;
	bool_t m_isReady = false;
	bool_t m_isDirty = false;
};

NS_END
