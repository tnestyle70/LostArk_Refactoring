#pragma once

#include "MapDataFormat.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client)

class CMapAssetCatalog;

class CMapPlacementDocument final
{
public:
	// 대표 호출 위치 · WorldLevelTool.cpp의 CWorldLevelTool::Refresh (path에 area.placements 전달)
	static bool_t Read(
		const std::filesystem::path& path,
		const CMapAssetCatalog& catalog,
		vector<MAP_PLACEMENT_RECORD>& outRecords,
		string& outStatus);
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_Placements
	static bool_t Write(
		const std::filesystem::path& path,
		const string& areaId,
		const vector<MAP_PLACEMENT_RECORD>& records,
		const CMapAssetCatalog& catalog,
		string& outStatus,
		vector<MAP_PLACEMENT_RECORD>* outStoredRecords = nullptr,
		const string* expectedPreviousBytes = nullptr);
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_Placements
	static bool_t Is_Valid(const MAP_PLACEMENT_RECORD& record, const CMapAssetCatalog& catalog);
	static constexpr uint32_t MAX_PLACEMENT_COUNT = 65536;
	static constexpr uint64_t MAX_EDITOR_PLACEMENT_ID = 0x7fffffffffffffffull;
};

NS_END
