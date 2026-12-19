#pragma once

#include "Client_Defines.h"
#include "NavGridPaintDocument.h"

NS_BEGIN(Client)

// MapTool_NavigationBake.cpp의 CMapTool::Collect_NavigationBakePlacements에서 assetId·modelPath 필드에 값을 기록한다.
struct NAVGRID_BAKE_PLACEMENT final
{
	string assetId;
	std::filesystem::path modelPath;
	float4x4_t world = {};
};

// MapTool_NavigationBake.cpp의 CMapTool::Bake_Navigation에서 지역 선언에 쓰는 형식이다.
struct NAVGRID_BAKE_RESULT final
{
	NAVGRID_AUTHORING_DESC desc;
	vector<NAV_SOURCE_CELL> cells;
	uint32_t placementCount = {};
	uint64_t triangleCount = {};
	uint32_t resolvedCellCount = {};
};

class CNavGridBaker final
{
public:
	// 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Preview_NavigationBake
	static bool_t Build_Desc(
		const string& areaId, const NAVGRID_BAKE_DESC& bakeDesc, NAVGRID_AUTHORING_DESC& outDesc, string& outStatus);

	// 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Preview_NavigationBake
	static bool_t Build(
		const string& areaId,
		const NAVGRID_BAKE_DESC& bakeDesc,
		const vector<NAVGRID_BAKE_PLACEMENT>& placements,
		NAVGRID_BAKE_RESULT& outResult,
		string& outStatus);

	// 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Bake_Navigation
	static bool_t Save_Source(const NAVGRID_BAKE_RESULT& result, const std::filesystem::path& path, string& outStatus);
};

NS_END
