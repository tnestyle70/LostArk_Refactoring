#include "NavRuntimeBlockerDocument.h"
#include "Client_StdDefines.h"
#include <cctype>

static constexpr const char* MAGIC = "LOSTARK_NAVGRID_BLOCKERS";
static constexpr uint32_t VERSION = 1;

// 호출 위치 · CNavRuntimeBlockerDocument::Load
// 런타임 차단 영역의 실수값을 절대 오차 0.000001 이내에서 동등하게 비교한다.
static bool_t IsSameFloat(f32_t left, f32_t right)
{
	return std::fabs(left - right) <= 0.000001f;
}

// 대표 호출 위치 · CNavRuntimeBlockerDocument::Load
// value가 비어 있는 경우 또는 value.size() 값이 128 초과인 경우 false를 반환한다.
static bool_t Is_ValidId(const string& value)
{
	// 판단 1. value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
	if (value.empty() || value.size() > 128)
	{
		return false;
	}

	return std::all_of(
		value.begin(),
		value.end(),
		[](unsigned char character)
		{
			return std::isalnum(character) || '_' == character || '-' == character || '.' == character;
		});
}

// 호출 위치 · CNavRuntimeBlockerDocument::Save
// temporary에 준비한 파일을 destination 경로로 교체한다.
static bool_t CommitTemporaryFile(const std::filesystem::path& destination, const std::filesystem::path& temporary)
{
	error_code error;
	const bool_t destinationExists = std::filesystem::exists(destination, error);

	if (error)
	{
		return false;
	}

	if (destinationExists &&
		ReplaceFileW(destination.c_str(), temporary.c_str(), nullptr, REPLACEFILE_WRITE_THROUGH, nullptr, nullptr))
	{
		return true;
	}

	return MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

NS_BEGIN(Client)
// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
bool_t CNavRuntimeBlockerDocument::Load(
	const std::filesystem::path& path, const NAVGRID_AUTHORING_DESC& expectedDesc, string& outStatus)
{
	if (expectedDesc.areaId.empty() || 0 == expectedDesc.width || 0 == expectedDesc.height ||
		expectedDesc.cellSize <= 0.f)
	{
		outStatus = "Runtime blocker grid identity is invalid";
		return false;
	}

	error_code existsError;
	const bool_t exists = std::filesystem::exists(path, existsError);

	if (existsError)
	{
		outStatus = "Could not inspect runtime blocker document";
		return false;
	}

	if (!exists)
	{
		m_Desc = expectedDesc;
		m_Regions.clear();
		m_isReady = true;
		m_isDirty = false;
		outStatus = "No runtime blocker document; start with zero regions";
		return true;
	}

	ifstream input(path, std::ios::binary);
	string magic;
	uint32_t version = {};
	NAVGRID_AUTHORING_DESC stagedDesc;
	uint64_t regionCount = {};

	// 실패 조건 1. 차단 영역 헤더의 버전과 원본 그리드의 식별·크기가 일치해야 한다.
	// 실패 조건 2. 복원할 영역 수의 상한도 확인해 다른 그리드의 차단 자료를 합치지 않는다.
	if (!input ||
		!(input >> magic >> version >> std::quoted(stagedDesc.areaId) >> stagedDesc.width >> stagedDesc.height >>
		  stagedDesc.cellSize >> stagedDesc.originX >> stagedDesc.originZ >> regionCount) ||
		magic != MAGIC || version != VERSION || stagedDesc.areaId != expectedDesc.areaId ||
		stagedDesc.width != expectedDesc.width || stagedDesc.height != expectedDesc.height ||
		!IsSameFloat(stagedDesc.cellSize, expectedDesc.cellSize) ||
		!IsSameFloat(stagedDesc.originX, expectedDesc.originX) ||
		!IsSameFloat(stagedDesc.originZ, expectedDesc.originZ) || regionCount > MAX_REGION_COUNT)
	{
		outStatus = "Runtime blocker header does not match NavGrid source";
		return false;
	}

	const uint32_t cellCount = stagedDesc.width * stagedDesc.height;
	vector<NAV_RUNTIME_BLOCKER_REGION> stagedRegions;
	stagedRegions.reserve(static_cast<size_t>(regionCount));
	unordered_set<string> seenIds;

	for (uint64_t regionRow = 0; regionRow < regionCount; ++regionRow)
	{
		string rowMagic;
		NAV_RUNTIME_BLOCKER_REGION region;
		uint32_t activateWhenTrue = {};
		uint64_t regionCellCount = {};

		// 판단 1. seenIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 실패 조건 1. 차단 영역의 행 표식과 저장 ID, 기하 정보를 순서대로 읽는다.
		// 실패 조건 2. ID는 유효하고 중복되지 않아야 저장·편집에서 같은 영역을 다시 찾을 수 있다.
		if (!(input >> rowMagic >> std::quoted(region.id) >> std::quoted(region.conditionId) >> activateWhenTrue >>
			  regionCellCount) ||
			rowMagic != "REGION" || !Is_ValidId(region.id) || !Is_ValidId(region.conditionId) || activateWhenTrue > 1 ||
			regionCellCount > cellCount || !seenIds.emplace(region.id).second)
		{
			outStatus = "Runtime blocker region header is invalid";
			return false;
		}

		region.activateWhenConditionTrue = 0 != activateWhenTrue;
		region.cells.assign(cellCount, 0);

		for (uint64_t cellRow = 0; cellRow < regionCellCount; ++cellRow)
		{
			int32_t cellX = {};
			int32_t cellZ = {};

			if (!(input >> cellX >> cellZ) || cellX < 0 || cellZ < 0 ||
				cellX >= static_cast<int32_t>(stagedDesc.width) || cellZ >= static_cast<int32_t>(stagedDesc.height))
			{
				outStatus = "Runtime blocker cell is invalid";
				return false;
			}

			const uint32_t index = static_cast<uint32_t>(cellZ) * stagedDesc.width + static_cast<uint32_t>(cellX);

			if (0 != region.cells[index])
			{
				outStatus = "Runtime blocker region has duplicate cells";
				return false;
			}

			region.cells[index] = 1;
		}

		stagedRegions.push_back(std::move(region));
	}

	input >> std::ws;

	if (input.peek() != std::char_traits<char>::eof())
	{
		outStatus = "Runtime blocker document has trailing data";
		return false;
	}

	m_Desc = stagedDesc;
	m_Regions = std::move(stagedRegions);
	m_isReady = true;
	m_isDirty = false;
	outStatus = "Loaded " + std::to_string(m_Regions.size()) + " runtime blocker regions";

	return true;
}

// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionAreaControls
// region를 m_Regions의 끝에 추가한다.
bool_t CNavRuntimeBlockerDocument::Add_Region(
	const string& id, const string& conditionId, bool_t activateWhenConditionTrue, string& outStatus)
{
	if (!m_isReady || !Is_ValidId(id) || !Is_ValidId(conditionId) || m_Regions.size() >= MAX_REGION_COUNT)
	{
		outStatus = "Runtime blocker id/condition is invalid";
		return false;
	}

	// 판단 1. region 항목을 m_Regions 끝에 추가해 수집한 순서를 보존한다.
	if (std::any_of(
			m_Regions.begin(),
			m_Regions.end(),
			[&id](const NAV_RUNTIME_BLOCKER_REGION& region)
			{
				return region.id == id;
			}))
	{
		outStatus = "Runtime blocker id already exists";
		return false;
	}

	NAV_RUNTIME_BLOCKER_REGION region;
	region.id = id;
	region.conditionId = conditionId;
	region.activateWhenConditionTrue = activateWhenConditionTrue;
	region.cells.assign(m_Desc.width * m_Desc.height, 0);
	m_Regions.push_back(std::move(region));
	m_isDirty = true;
	outStatus = "Added runtime blocker region: " + id;

	return true;
}

// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Try_PaintNavigation
// 지정 영역의 셀에 브러시 반경과 페인트 상태를 적용하고 하나라도 달라진 경우에만 변경을 보고한다.
bool_t CNavRuntimeBlockerDocument::Paint(
	size_t regionIndex, int32_t cellX, int32_t cellZ, uint32_t brushRadius, bool_t included)
{
	// 판단 1. regionIndex를 m_Regions의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (!m_isReady || regionIndex >= m_Regions.size() || brushRadius > CNavGridPaintDocument::MAX_BRUSH_RADIUS ||
		cellX < 0 || cellZ < 0 || cellX >= static_cast<int32_t>(m_Desc.width) ||
		cellZ >= static_cast<int32_t>(m_Desc.height))
	{
		return false;
	}

	NAV_RUNTIME_BLOCKER_REGION& region = m_Regions[regionIndex];
	const int32_t radius = static_cast<int32_t>(brushRadius);
	const int32_t radiusSquared = radius * radius;
	const uint8_t newValue = included ? 1 : 0;
	bool_t changed = false;

	for (int32_t offsetZ = -radius; offsetZ <= radius; ++offsetZ)
	{
		for (int32_t offsetX = -radius; offsetX <= radius; ++offsetX)
		{
			if (offsetX * offsetX + offsetZ * offsetZ > radiusSquared)
			{
				continue;
			}

			const int32_t targetX = cellX + offsetX;
			const int32_t targetZ = cellZ + offsetZ;

			if (targetX < 0 || targetZ < 0 || targetX >= static_cast<int32_t>(m_Desc.width) ||
				targetZ >= static_cast<int32_t>(m_Desc.height))
			{
				continue;
			}

			const uint32_t index = static_cast<uint32_t>(targetZ) * m_Desc.width + static_cast<uint32_t>(targetX);

			if (region.cells[index] != newValue)
			{
				region.cells[index] = newValue;
				changed = true;
			}
		}
	}

	if (changed)
	{
		m_isDirty = true;
	}

	return changed;
}

// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Save_Navigation
bool_t CNavRuntimeBlockerDocument::Save(const std::filesystem::path& path, string& outStatus)
{
	// 판단 1. m_isReady 조건이 꺼진 경우 false를 반환한다. false 값을 m_isDirty에 기록한다. 입력 path와 temporary를 CommitTemporaryFile에 전달한다.
	if (!m_isReady)
	{
		outStatus = "Runtime blocker document is not loaded";
		return false;
	}

	error_code directoryError;
	std::filesystem::create_directories(path.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create runtime blocker directory";
		return false;
	}

	std::filesystem::path temporary = path;
	temporary += L".tmp";
	ofstream output(temporary, std::ios::binary | std::ios::trunc);

	if (!output)
	{
		outStatus = "Could not create temporary runtime blocker file";
		return false;
	}

	output << MAGIC << ' ' << VERSION << ' ' << std::quoted(m_Desc.areaId) << ' ' << m_Desc.width << ' '
		   << m_Desc.height << ' ' << std::setprecision(9) << m_Desc.cellSize << ' ' << m_Desc.originX << ' '
		   << m_Desc.originZ << ' ' << m_Regions.size() << '\n';

	for (const NAV_RUNTIME_BLOCKER_REGION& region : m_Regions)
	{
		const uint32_t cellCount =
			static_cast<uint32_t>(std::count(region.cells.begin(), region.cells.end(), static_cast<uint8_t>(1)));

		output << "REGION " << std::quoted(region.id) << ' ' << std::quoted(region.conditionId) << ' '
			   << (region.activateWhenConditionTrue ? 1 : 0) << ' ' << cellCount << '\n';

		for (uint32_t index = 0; index < region.cells.size(); ++index)
		{
			if (0 != region.cells[index])
			{
				output << index % m_Desc.width << ' ' << index / m_Desc.width << '\n';
			}
		}
	}

	output.flush();

	const bool_t wroteSuccessfully = output.good();
	output.close();

	if (!wroteSuccessfully || !CommitTemporaryFile(path, temporary))
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		outStatus = "Failed to commit runtime blocker file atomically";
		return false;
	}

	m_isDirty = false;
	outStatus = "Saved " + std::to_string(m_Regions.size()) + " runtime blocker regions";

	return true;
}

// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Set_NavigationCondition
// index 값이 m_Regions.size() 미만인 경우 &m_Regions[index]를 반환한다. 그 밖에는 nullptr를 반환한다.
const Client::NAV_RUNTIME_BLOCKER_REGION* CNavRuntimeBlockerDocument::Get_Region(size_t index) const
{
	return index < m_Regions.size() ? &m_Regions[index] : nullptr;
}

// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Set_NavigationCondition
// region가 null인 경우 0을 반환한다. 입력 index를 Get_Region에 전달한다.
uint32_t CNavRuntimeBlockerDocument::Get_RegionCellCount(size_t index) const
{
	const NAV_RUNTIME_BLOCKER_REGION* region = Get_Region(index);

	// 판단 1. region의 멤버 cells에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == region)
	{
		return 0;
	}

	return static_cast<uint32_t>(std::count(region->cells.begin(), region->cells.end(), static_cast<uint8_t>(1)));
}

// 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationOverlay
// 입력 regionIndex를 Get_Region에 전달한다.
bool_t CNavRuntimeBlockerDocument::Is_CellInRegion(size_t regionIndex, uint32_t cellIndex) const
{
	const NAV_RUNTIME_BLOCKER_REGION* region = Get_Region(regionIndex);

	return nullptr != region && cellIndex < region->cells.size() && 0 != region->cells[cellIndex];
}

// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Register_RuntimeBlockers
// index 항목을 indices 끝에 추가해 수집한 순서를 보존한다.
vector<uint32_t> CNavRuntimeBlockerDocument::Get_CellIndices(size_t regionIndex) const
{
	vector<uint32_t> indices;
	const NAV_RUNTIME_BLOCKER_REGION* region = Get_Region(regionIndex);

	// 판단 1. region의 멤버 cells에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == region)
	{
		return indices;
	}

	indices.reserve(Get_RegionCellCount(regionIndex));

	for (uint32_t index = 0; index < region->cells.size(); ++index)
	{
		if (0 != region->cells[index])
		{
			indices.push_back(index);
		}
	}

	return indices;
}
NS_END
