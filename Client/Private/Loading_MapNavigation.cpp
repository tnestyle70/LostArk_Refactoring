#include "Loading_MapNavigation.h"
#include "Client_StdDefines.h"
#include "Loading_MapCatalog.h"
#include "ProjectDataRoot.h"
#include <cctype>

static constexpr size_t MAX_AREA_ID_LENGTH = 64;
static constexpr const char* AREA_SELECTION_MAGIC = "LOSTARK_MAP_AREA_SELECTION";
static constexpr uint32_t AREA_SELECTION_VERSION = 1;
static constexpr const wchar_t* PROTOTYPE_PREFIX = L"Prototype_Component_Navigation_";
static constexpr const char* REGION_MANIFEST_MAGIC = "LOSTARK_NAVGRID_REGIONS";
static constexpr uint32_t REGION_MANIFEST_VERSION = 1;
static constexpr size_t MAX_REGION_ID_LENGTH = 32;
static constexpr size_t MAX_REGION_COUNT = 64;

// 대표 호출 위치 · CMapNavigationContract::Resolve_Area
// ASCII 경로·식별 문자열의 각 문자를 와이드 문자로 넓혀 Windows 경로 처리에 전달한다.
static wstring To_WideAscii(const string& value)
{
	return wstring(value.begin(), value.end());
}

// 대표 호출 위치 · CMapNavigationContract::Resolve_Area
// 표준 파일·디렉터리 부재 오류와 Windows의 파일 또는 경로 없음 코드를 같은 누락 상태로 분류한다.
static bool_t Is_MissingPathError(const error_code& error)
{
	return error == std::errc::no_such_file_or_directory ||
		   (error.category() == std::system_category() &&
			(ERROR_FILE_NOT_FOUND == error.value() || ERROR_PATH_NOT_FOUND == error.value()));
}

NS_BEGIN(Client)
// 선택 문서에서 활성 Area ID를 해석해 그 Area의 내비게이션 계약과 상태를 출력한다.
bool_t CMapNavigationContract::Resolve_Active(MAP_NAVIGATION_CONTRACT& outContract, string& outStatus)
{
	const std::filesystem::path selectionPath = CMapAssetCatalog::Get_AreaSelectionPath();
	ifstream input(selectionPath, std::ios::binary);
	string magic;
	string areaId;
	uint32_t version = {};

	if (!input || !(input >> magic >> version >> std::quoted(areaId)) || magic != AREA_SELECTION_MAGIC ||
		version != AREA_SELECTION_VERSION || !Is_ValidAreaId(areaId))
	{
		outStatus = "Active map area selection is invalid: " + selectionPath.string();
		return false;
	}

	string trailing;

	if (input >> trailing)
	{
		outStatus = "Active map area selection has trailing data";
		return false;
	}

	return Resolve_Area(areaId, outContract, outStatus);
}

// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
// Is_ValidAreaId에서 areaId를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CMapNavigationContract::Resolve_Area(
	const string& areaId, MAP_NAVIGATION_CONTRACT& outContract, string& outStatus)
{
	if (!Is_ValidAreaId(areaId))
	{
		outStatus = "Navigation area ID is invalid";
		return false;
	}

	const std::filesystem::path mapRoot = CMapAssetCatalog::Get_MapDataRoot();
	const std::filesystem::path authoringRoot = CProjectDataRoot::Resolve(L"Navigation");

	if (mapRoot.empty() || mapRoot.parent_path().empty() || authoringRoot.empty())
	{
		outStatus = "Navigation data root is unavailable";
		return false;
	}

	const std::filesystem::path runtimeRoot = (mapRoot.parent_path() / L"Navigation").lexically_normal();
	const wstring stem = To_WideAscii(areaId);

	MAP_NAVIGATION_CONTRACT staged;
	staged.areaId = areaId;
	staged.sourcePath = authoringRoot / (stem + L".navsource");
	staged.paintPath = CProjectDataRoot::Resolve(std::filesystem::path(L"Navigation") / (stem + L".navpaint"));
	staged.runtimePath = runtimeRoot / (stem + L".navgrid");
	staged.blockerPath = CProjectDataRoot::Resolve(std::filesystem::path(L"Navigation") / (stem + L".navblockers"));

	if (staged.paintPath.empty() || staged.blockerPath.empty())
	{
		outStatus = "Navigation authoring path is invalid";
		return false;
	}

	staged.prototypeTag = PROTOTYPE_PREFIX + stem;

	error_code runtimeError;
	const std::filesystem::file_status runtimeStatus = std::filesystem::status(staged.runtimePath, runtimeError);

	// 판단 1. 공개된 내비게이션 파일이 단순히 없는 경우와 상태 조회 오류를 구분한다. 읽기 실패나 일반 파일이 아닌 경로까지 사용 가능한 런타임 격자로 표시하지 않는다.
	if (runtimeError && !Is_MissingPathError(runtimeError))
	{
		outStatus = "Could not inspect navigation runtime: " + staged.runtimePath.string() + " (" +
					runtimeError.message() + ")";
		return false;
	}

	if (runtimeError)
	{
		staged.runtimeGridAvailable = false;
	}
	else if (!std::filesystem::exists(runtimeStatus))
	{
		staged.runtimeGridAvailable = false;
	}
	else if (!std::filesystem::is_regular_file(runtimeStatus))
	{
		outStatus = "Navigation runtime is not a regular file: " + staged.runtimePath.string();
		return false;
	}
	else
	{
		staged.runtimeGridAvailable = true;
	}

	outContract = std::move(staged);
	outStatus = outContract.runtimeGridAvailable ? "Navigation runtime ready for " + areaId
												 : "Navigation bootstrap pending for " + areaId;

	return true;
}

// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
// policyPath 경로를 입력 스트림 input으로 열어 읽는다. 읽은 데이터를 outMaximumStepHeight에 기록한다.
bool_t CMapNavigationContract::Read_RuntimeStepHeight(
	const MAP_NAVIGATION_CONTRACT& contract, f32_t& outMaximumStepHeight, string& outStatus)
{
	if (!Is_ValidAreaId(contract.areaId) || contract.runtimePath.empty())
	{
		outStatus = "Navigation runtime policy owner is invalid";
		return false;
	}

	std::filesystem::path policyPath = contract.runtimePath;
	policyPath.replace_extension(L".navpolicy");
	ifstream input(policyPath);
	string magic;
	string stagedAreaId;
	uint32_t version = 0u;
	f32_t maximumStepHeight = 0.f;

	// 판단 1. maximumStepHeight가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!(input >> magic >> version >> std::quoted(stagedAreaId) >> maximumStepHeight) ||
		magic != "LOSTARK_NAVIGATION_POLICY" || version != 1u || stagedAreaId != contract.areaId ||
		!std::isfinite(maximumStepHeight) || maximumStepHeight < 0.f)
	{
		outStatus = "Navigation runtime policy is invalid: " + policyPath.string();
		return false;
	}

	input >> std::ws;

	if (!input.eof())
	{
		outStatus = "Navigation runtime policy has trailing data: " + policyPath.string();
		return false;
	}

	outMaximumStepHeight = maximumStepHeight;
	outStatus = "Navigation runtime policy ready for " + contract.areaId;

	return true;
}

// 대표 호출 위치 · CMapNavigationContract::Resolve_Area
// areaId가 비어 있는 경우 또는 areaId.size() 값이 MAX_AREA_ID_LENGTH 초과인 경우 false를 반환한다. areaId의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t CMapNavigationContract::Is_ValidAreaId(const string& areaId)
{
	if (areaId.empty() || areaId.size() > MAX_AREA_ID_LENGTH)
	{
		return false;
	}

	return std::all_of(
		areaId.begin(),
		areaId.end(),
		[](const char value)
		{
			const unsigned char character = static_cast<unsigned char>(value);

			return 0 != std::isalnum(character) || '_' == value || '-' == value || '.' == value;
		});
}

// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
// Is_ValidAreaId에서 areaId를 먼저 확인한다. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
bool_t CMapNavigationContract::Resolve_Region(
	const string& areaId, const string& regionId, MAP_NAVIGATION_CONTRACT& outContract, string& outStatus)
{
	if (!Is_ValidAreaId(areaId) || !Is_ValidRegionId(regionId))
	{
		outStatus = "Navigation region ID is invalid";
		return false;
	}

	return Resolve_Area(areaId + "." + regionId, outContract, outStatus);
}

// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Load_NavigationDocument
// Read_RegionManifestFile에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
bool_t CMapNavigationContract::Read_RegionManifest(
	const string& areaId, vector<MAP_NAVIGATION_REGION>& outRegions, string& outStatus)
{
	return Read_RegionManifestFile(areaId, Resolve_RegionManifestPath(areaId), outRegions, outStatus);
}

// 호출 위치 · Loader.cpp의 CLoader::Ready_MapArea
// areaId, path, outRegions를 Read_RegionManifestFile에 넘긴다.
bool_t CMapNavigationContract::Read_RuntimeRegionManifest(
	const string& areaId, vector<MAP_NAVIGATION_REGION>& outRegions, string& outStatus)
{
	const std::filesystem::path mapRoot = CMapAssetCatalog::Get_MapDataRoot();
	std::filesystem::path path;

	if (Is_ValidAreaId(areaId) && !mapRoot.empty() && !mapRoot.parent_path().empty())
	{
		path = (mapRoot.parent_path() / L"Navigation" / (To_WideAscii(areaId) + L".navregions")).lexically_normal();
	}

	return Read_RegionManifestFile(areaId, path, outRegions, outStatus);
}

// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Commit_NavigationRegionManifest
// staged에 준비한 파일을 path 경로로 교체한다. 성공한 교체만 호출자에게 완료로 반환한다.
bool_t CMapNavigationContract::Write_RegionManifest(
	const string& areaId, const vector<MAP_NAVIGATION_REGION>& regions, string& outStatus)
{
	const std::filesystem::path path = Resolve_RegionManifestPath(areaId);

	if (path.empty() || regions.size() > MAX_REGION_COUNT)
	{
		outStatus = "Navigation region manifest target is invalid";
		return false;
	}

	ostringstream text;
	text << REGION_MANIFEST_MAGIC << ' ' << REGION_MANIFEST_VERSION << ' ' << std::quoted(areaId) << ' '
		 << regions.size() << '\n';

	// 판단 1. regions의 각 region를 순서대로 출력에 기록한다. 이 순서가 직렬화된 목록의 항목 순서가 된다.
	for (const MAP_NAVIGATION_REGION& region : regions)
	{
		// 판단 1-1. region.stepHeight가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!Is_ValidRegionId(region.regionId) || !std::isfinite(region.stepHeight) || region.stepHeight < 0.f)
		{
			outStatus = "Navigation region row is invalid: " + region.regionId;
			return false;
		}

		text << "REGION " << std::quoted(region.regionId) << ' ' << std::setprecision(9) << region.stepHeight << '\n';
	}

	/* Written beside the target and moved over it so a failed write never
	   leaves a half manifest that would fail the next Area load. */
	std::filesystem::path staged = path;
	staged += L".staging";
	error_code error;
	std::filesystem::remove(staged, error);
	error.clear();
	{
		ofstream output(staged, std::ios::binary | std::ios::trunc);

		if (!output)
		{
			outStatus = "Could not open navigation region manifest for writing";
			return false;
		}

		const string payload = text.str();
		output.write(payload.data(), static_cast<std::streamsize>(payload.size()));
		output.flush();

		const bool_t wroteSuccessfully = output.good();
		output.close();

		if (!wroteSuccessfully)
		{
			std::filesystem::remove(staged, error);
			outStatus = "Could not write navigation region manifest";
			return false;
		}
	}
	std::filesystem::rename(staged, path, error);

	if (error)
	{
		error_code cleanupError;
		std::filesystem::remove(staged, cleanupError);
		outStatus = "Could not promote navigation region manifest";
		return false;
	}

	outStatus = "Saved " + std::to_string(regions.size()) + " navigation regions for " + areaId;

	return true;
}

// 대표 호출 위치 · CMapNavigationContract::Read_RegionManifest
// 기본 격자와 같은 맵의 구역 목록을 읽는다.
std::filesystem::path CMapNavigationContract::Resolve_RegionManifestPath(const string& areaId)
{
	const std::filesystem::path authoringRoot = CProjectDataRoot::Resolve(L"Navigation");

	if (authoringRoot.empty() || !Is_ValidAreaId(areaId))
	{
		return {};
	}

	return CProjectDataRoot::Resolve(std::filesystem::path(L"Navigation") / (To_WideAscii(areaId) + L".navregions"));
}

// 대표 호출 위치 · LevelNavigationDebug.cpp의 ReadPublishedRegions
// regionId가 비어 있는 경우 또는 regionId.size() 값이 MAX_REGION_ID_LENGTH 초과인 경우 false를 반환한다. regionId의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t CMapNavigationContract::Is_ValidRegionId(const string& regionId)
{
	/* The dot is what separates the Area from its region in a grid id, so a
	   region id must not contain one. */
	if (regionId.empty() || regionId.size() > MAX_REGION_ID_LENGTH)
	{
		return false;
	}

	return std::all_of(
		regionId.begin(),
		regionId.end(),
		[](const char value)
		{
			const unsigned char character = static_cast<unsigned char>(value);

			return 0 != std::isalnum(character) || '_' == value || '-' == value;
		});
}

// 대표 호출 위치 · CMapNavigationContract::Read_RegionManifest
// 입력 areaId로 임시 결과 staged를 구성한다. 검증에 성공했을 때 완성한 값을 outRegions로 옮긴다.
bool_t CMapNavigationContract::Read_RegionManifestFile(
	const string& areaId,
	const std::filesystem::path& path,
	vector<MAP_NAVIGATION_REGION>& outRegions,
	string& outStatus)
{
	outRegions.clear();

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (path.empty())
	{
		outStatus = "Navigation data root is unavailable";
		return false;
	}

	error_code existsError;
	const bool_t exists = std::filesystem::exists(path, existsError);

	if (existsError && !Is_MissingPathError(existsError))
	{
		outStatus = "Could not inspect navigation region manifest: " + path.string();
		return false;
	}

	if (!exists)
	{
		// No manifest means no detail regions, which is the normal state.
		outStatus = "No navigation regions for " + areaId;
		return true;
	}

	ifstream input(path, std::ios::binary);
	string magic;
	string stagedAreaId;
	uint32_t version = {};
	uint32_t regionCount = {};

	if (!input || !(input >> magic >> version >> std::quoted(stagedAreaId) >> regionCount) ||
		magic != REGION_MANIFEST_MAGIC || version != REGION_MANIFEST_VERSION || stagedAreaId != areaId ||
		regionCount > MAX_REGION_COUNT)
	{
		outStatus = "Navigation region manifest header is invalid: " + path.string();
		return false;
	}

	vector<MAP_NAVIGATION_REGION> staged;
	staged.reserve(regionCount);

	for (uint32_t index = 0; index < regionCount; ++index)
	{
		string rowMagic;
		MAP_NAVIGATION_REGION region;

		// 판단 2. region.stepHeight가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		// 판단 2-1. 내비게이션 영역 행은 올바른 표식·영역 ID와 유효한 이동/높이 수치를 가져야 한다.
		// 임시 목록에 같은 영역이 이미 있으면 두 번째 행으로 덮지 않는다.
		if (!(input >> rowMagic >> std::quoted(region.regionId) >> region.stepHeight) || rowMagic != "REGION" ||
			!Is_ValidRegionId(region.regionId) || !std::isfinite(region.stepHeight) || region.stepHeight < 0.f ||
			staged.end() != std::find_if(
								staged.begin(),
								staged.end(),
								[&region](const MAP_NAVIGATION_REGION& existing)
								{
									return existing.regionId == region.regionId;
								}))
		{
			outStatus = "Navigation region manifest row is invalid: " + path.string();
			return false;
		}

		staged.push_back(std::move(region));
	}

	input >> std::ws;

	if (!input.eof())
	{
		outStatus = "Navigation region manifest has trailing data: " + path.string();
		return false;
	}

	outRegions = std::move(staged);
	outStatus = "Loaded " + std::to_string(outRegions.size()) + " navigation regions for " + areaId;

	return true;
}
NS_END
