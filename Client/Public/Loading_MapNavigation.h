#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

// MapTool_Navigation.cpp의 CMapTool::Load_NavigationDocument에서 blockerPath·paintPath 값을 읽는다.
struct MAP_NAVIGATION_CONTRACT final
{
	string areaId;
	std::filesystem::path sourcePath;
	std::filesystem::path paintPath;
	std::filesystem::path runtimePath;
	std::filesystem::path blockerPath;
	wstring prototypeTag;
	bool_t runtimeGridAvailable = false;
};

/* One row of Data/Navigation/<AreaId>.navregions. regionId is the stable
   authoring id; the grid it names is "<AreaId>.<regionId>" and owns its own
   navsource/navpaint/navgrid. stepHeight is that grid's runtime adjacent-step
   limit, republished into its .navpolicy. */
// MapTool_Navigation.cpp의 CMapTool::Commit_NavigationRegionManifest에서 regionId·stepHeight 필드에 값을 기록한다.
// MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationRegionControls에서 regionId·stepHeight 값을 읽는다.
struct MAP_NAVIGATION_REGION final
{
	string regionId;
	f32_t stepHeight = 1.f;
};

class CMapNavigationContract final
{
public:
	static bool_t Resolve_Active(MAP_NAVIGATION_CONTRACT& outContract, string& outStatus);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Initialize (areaId에 desc.strMapAreaId 전달)
	static bool_t Resolve_Area(const string& areaId, MAP_NAVIGATION_CONTRACT& outContract, string& outStatus);
	/* Product runtime policy is published beside the grid for both peers.
	   Parse into a temporary value; failure preserves the caller's policy. */
	// 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
	static bool_t Read_RuntimeStepHeight(
		const MAP_NAVIGATION_CONTRACT& contract, f32_t& outMaximumStepHeight, string& outStatus);
	static bool_t Is_ValidAreaId(const string& areaId);
	/* Resolves the paths of the detail grid "<AreaId>.<regionId>". The grid is
	   an ordinary navigation grid, so this only builds the composed id and
	   defers to Resolve_Area. */
	// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
	static bool_t Resolve_Region(
		const string& areaId, const string& regionId, MAP_NAVIGATION_CONTRACT& outContract, string& outStatus);
	/* A missing manifest is not an error: it means the Area has no detail
	   regions. A malformed one is, so the caller keeps its previous list. */
	// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Load_NavigationDocument
	static bool_t Read_RegionManifest(
		const string& areaId, vector<MAP_NAVIGATION_REGION>& outRegions, string& outStatus);
	/* The copy published beside the runtime grids. The product loader reads it
	   so the Client attaches exactly the regions the Server loads; the
	   authoring manifest above belongs to the MapTool. */
	// 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
	static bool_t Read_RuntimeRegionManifest(
		const string& areaId, vector<MAP_NAVIGATION_REGION>& outRegions, string& outStatus);
	// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Commit_NavigationRegionManifest
	static bool_t Write_RegionManifest(
		const string& areaId, const vector<MAP_NAVIGATION_REGION>& regions, string& outStatus);
	static std::filesystem::path Resolve_RegionManifestPath(const string& areaId);
	// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Select_NavigationRegion
	static bool_t Is_ValidRegionId(const string& regionId);

private:
	static bool_t Read_RegionManifestFile(
		const string& areaId,
		const std::filesystem::path& path,
		vector<MAP_NAVIGATION_REGION>& outRegions,
		string& outStatus);
};

NS_END
