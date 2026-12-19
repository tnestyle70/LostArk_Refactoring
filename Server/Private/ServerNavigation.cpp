#include "ServerNavigation.h"
#include "Server_Defines.h"
#include <Windows.h>
#include <cctype>

NS_BEGIN(LostArk::Server)

class CNavigationQueryTimer final
{
private:
	LostArk::Server::SERVER_NAVIGATION_QUERY_METRICS& m_Metrics;
	const vector<LostArk::Server::SERVER_NAV_POINT>* m_pPath;
	std::chrono::steady_clock::time_point m_Begin;

public:
	// 내비게이션 조회의 지역 계측 객체다. 생성 때 시작 시각과 결과를 누적할 metrics를 보관하여 같은 호출의 소멸 시점과 비교한다.
	CNavigationQueryTimer(
		LostArk::Server::SERVER_NAVIGATION_QUERY_METRICS& metrics,
		const vector<LostArk::Server::SERVER_NAV_POINT>* path = nullptr)
		: m_Metrics(metrics), m_pPath(path), m_Begin(std::chrono::steady_clock::now())
	{
	}
	// 조회 블록을 빠져나갈 때 호출된다. 생성 이후 경과 시간을 재어 생성자가 차용한 통계에 이번 조회 비용을 더한다.
	~CNavigationQueryTimer()
	{
		const auto elapsed =
			std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - m_Begin).count();
		const auto nanoseconds = static_cast<uint64_t>((std::max)(elapsed, 0LL));
		++m_Metrics.iCalls;
		m_Metrics.iTotalNanoseconds += nanoseconds;
		m_Metrics.iMaximumNanoseconds = (std::max)(m_Metrics.iMaximumNanoseconds, nanoseconds);

		// 판단 1. 경로를 돌려주는 질의만 완성된 경로 점 수를 기록한다. 단순 위치 검사 시간을 경로 길이 통계에 더하지 않는다.
		if (nullptr != m_pPath)
		{
			m_Metrics.iReturnedPathPoints += m_pPath->size();
		}
	}
};

// 호출 · CServerNavigation::Get_PerformanceMetrics
static void Accumulate_NavigationMetrics(
	LostArk::Server::SERVER_NAVIGATION_QUERY_METRICS& destination,
	const LostArk::Server::SERVER_NAVIGATION_QUERY_METRICS& source)
{
	destination.iCalls += source.iCalls;
	destination.iTotalNanoseconds += source.iTotalNanoseconds;
	destination.iMaximumNanoseconds = (std::max)(destination.iMaximumNanoseconds, source.iMaximumNanoseconds);
	destination.iExpandedNodes += source.iExpandedNodes;
	destination.iReturnedPathPoints += source.iReturnedPathPoints;
}

// 주요 호출 · CServerNavigation::Load, CServerNavigation::Load_Regions
static std::filesystem::path Resolve_DataRoot()
{
	wchar_t configured[32768]{};
	const DWORD configuredLength =
		GetEnvironmentVariableW(L"LOSTARK_SERVER_DATA_ROOT", configured, static_cast<DWORD>(size(configured)));

	// 판단 1. 환경 변수에 완전한 데이터 경로가 들어오면 그 위치를 먼저 쓴다. 값이 잘리거나 없으면 실행 파일 위치에서 게시 데이터를 찾는다.
	if (0u != configuredLength && configuredLength < size(configured))
	{
		return std::filesystem::path(configured).lexically_normal();
	}

	wchar_t modulePath[32768]{};
	const DWORD moduleLength = GetModuleFileNameW(nullptr, modulePath, static_cast<DWORD>(size(modulePath)));

	if (0u == moduleLength || moduleLength >= size(modulePath))
	{
		return {};
	}

	return std::filesystem::path(modulePath).parent_path().parent_path() / L"DataFiles";
}

// 호출 · CServerNavigation::Load, CServerNavigation::Load_SurfaceMask
template <typename T> static bool ReadValue(ifstream& input, T& value)
{
	return static_cast<bool>(input.read(reinterpret_cast<char*>(&value), sizeof(T)));
}

bool CServerNavigation::Is_Heights(const float value)
{
	return std::isfinite(value);
}

bool CServerNavigation::Is_Walkable(const uint8_t value)
{
	return value <= 1u;
}

// 호출 · CServerNavigation::Load_Regions, CGameRoom::CGameRoom(GameRoom.cpp)
bool CServerNavigation::Load(const string& areaId)
{
	m_PerformanceMetrics = {};
	m_iWidth = 0;
	m_iHeight = 0;
	m_fCellSize = 0.f;
	m_fOriginX = 0.f;
	m_fOriginZ = 0.f;
	m_fMaximumTraversalStepHeight = 0.f;
	m_fWalkableMinY = (numeric_limits<float>::max)();
	m_fWalkableMaxY = numeric_limits<float>::lowest();
	m_Walkable.clear();
	m_Surface.clear();
	m_Heights.clear();
	m_RuntimeSupportSurfaces.clear();
	m_RuntimeBlockerRegions.clear();
	m_ConditionValues.clear();
	m_BlockCounts.clear();
	m_VoidConditionIds.clear();
	m_VoidCounts.clear();
	m_iRevision = 0u;
	m_Regions.clear();

	const std::filesystem::path path = Resolve_DataRoot() / L"Navigation" / std::filesystem::path(areaId + ".navgrid");
	ifstream input(path, std::ios::binary);

	if (!input || !ReadValue(input, m_iWidth) || !ReadValue(input, m_iHeight) || !ReadValue(input, m_fCellSize) ||
		!ReadValue(input, m_fOriginX) || !ReadValue(input, m_fOriginZ))
	{
		m_strStatus = "Missing or truncated server navigation: " + path.string();
		return false;
	}

	const uint64_t cellCount64 = static_cast<uint64_t>(m_iWidth) * m_iHeight;

	// 판단 1. 셀 크기가 양의 유한값이고 격자 칸 수가 상한 안에 있어야 파일의 배열 길이와 좌표계를 정할 수 있다. 잘못된 헤더는 할당 전에 거절한다.
	if (0u == m_iWidth || 0u == m_iHeight || cellCount64 > 1000000u || !std::isfinite(m_fCellSize) ||
		m_fCellSize <= 0.f || !std::isfinite(m_fOriginX) || !std::isfinite(m_fOriginZ))
	{
		m_strStatus = "Server navigation header is invalid";
		return false;
	}

	const size_t cellCount = static_cast<size_t>(cellCount64);
	vector<uint8_t> walkable(cellCount);
	vector<float> heights(cellCount);

	if (!input.read(reinterpret_cast<char*>(walkable.data()), walkable.size()) ||
		!input.read(
			reinterpret_cast<char*>(heights.data()),
			static_cast<std::streamsize>(heights.size() * sizeof(float))))
	{
		m_strStatus = "Server navigation payload is truncated";
		return false;
	}

	char trailing = 0;

	if (input.read(&trailing, 1))
	{
		m_strStatus = "Server navigation has trailing bytes";
		return false;
	}

	if (!std::all_of(walkable.begin(), walkable.end(), Is_Walkable) ||
		!std::all_of(heights.begin(), heights.end(), Is_Heights))
	{
		m_strStatus = "Server navigation contains invalid cells";
		return false;
	}

	m_Walkable = std::move(walkable);
	m_Heights = std::move(heights);
	Compute_WalkableBand();

	// 판단 2. 지면·정책·차단·구역 자료 중 하나라도 실패하면 그리드와 보조 목록을 함께 비운다. 겉으로 로드된 격자가 불완전한 충돌 자료로 보행을 허용하지 않게 한다.
	if (!Load_SurfaceMask(areaId) || !Load_RuntimePolicy(areaId) || !Load_RuntimeBlockers(areaId) ||
		!Load_Regions(areaId))
	{
		// Loading is transactional: a malformed sidecar must never leave a
		// partially usable grid behind for callers that inspect Is_Loaded().
		m_Walkable.clear();
		m_Surface.clear();
		m_Heights.clear();
		m_RuntimeBlockerRegions.clear();
		m_ConditionValues.clear();
		m_BlockCounts.clear();
		m_VoidCounts.clear();
		m_Regions.clear();
		m_fMaximumTraversalStepHeight = 0.f;
		return false;
	}

	m_strStatus = "Loaded server navigation: " + std::to_string(m_iWidth) + "x" + std::to_string(m_iHeight) +
				  ", runtime blockers=" + std::to_string(m_RuntimeBlockerRegions.size()) +
				  ", regions=" + std::to_string(m_Regions.size());

	return true;
}

// 호출 · CGameRoom::Record_TickDuration(GameRoom.cpp)
LostArk::Server::SERVER_NAVIGATION_PERFORMANCE_METRICS CServerNavigation::Get_PerformanceMetrics() const
{
	SERVER_NAVIGATION_PERFORMANCE_METRICS result = m_PerformanceMetrics;

	// 판단 1. 영역별 탐색은 각 하위 격자에서 계측된다. 전체 질의 비용을 보고할 때에만 각 영역의 통계를 모은다.
	for (const CServerNavigation& region : m_Regions)
	{
		const auto child = region.Get_PerformanceMetrics();

		Accumulate_NavigationMetrics(result.FindPath, child.FindPath);
		Accumulate_NavigationMetrics(result.ReachablePath, child.ReachablePath);
		Accumulate_NavigationMetrics(result.ProjectPoint, child.ProjectPoint);
		Accumulate_NavigationMetrics(result.SmoothPath, child.SmoothPath);
		Accumulate_NavigationMetrics(result.TraversalStep, child.TraversalStep);
		Accumulate_NavigationMetrics(result.LineOfSight, child.LineOfSight);
	}

	return result;
}

// 호출 · CServerNavigation::Load
bool CServerNavigation::Load_SurfaceMask(const string& areaId)
{
	const auto root = Resolve_DataRoot() / L"Navigation";
	const auto path = root / std::filesystem::path(areaId + ".navsurface");

	// 판단 1. 별도 지지면 마스크가 없는 구형 맵은 기존 보행 셀을 지지면으로 사용한다. 선택 레이어의 부재로 기존 맵의 발판을 지우지 않는다.
	if (!std::filesystem::exists(path))
	{
		// Legacy grids have no independent floor contract; preserve their existing support set.
		m_Surface = m_Walkable;
		return true;
	}

	ifstream input(path, std::ios::binary);
	uint32_t magic = 0u, version = 0u, count = 0u;
	uint64_t expectedHash = 0u;

	if (!ReadValue(input, magic) || !ReadValue(input, version) || !ReadValue(input, expectedHash) ||
		!ReadValue(input, count) || magic != 0x4652534eu || version != 1u || count != m_Walkable.size())
	{
		m_strStatus = "Navigation surface header is invalid";
		return false;
	}

	vector<uint8_t> surface(count);
	char trailing = 0;

	if (!input.read(reinterpret_cast<char*>(surface.data()), surface.size()) || input.read(&trailing, 1))
	{
		m_strStatus = "Navigation surface payload is truncated or has trailing bytes";
		return false;
	}

	ifstream grid(root / std::filesystem::path(areaId + ".navgrid"), std::ios::binary);

	if (!grid)
	{
		m_strStatus = "Navigation surface grid is missing";
		return false;
	}

	uint64_t actualHash = 14695981039346656037ull;
	char value = 0;

	while (grid.get(value))
	{
		actualHash ^= static_cast<uint8_t>(value);
		actualHash *= 1099511628211ull;
	}

	if (actualHash != expectedHash)
	{
		m_strStatus = "Navigation surface belongs to a different grid generation";
		return false;
	}

	for (size_t index = 0u; index < surface.size(); ++index)
	{
		if (surface[index] > 1u || m_Walkable[index] > surface[index])
		{
			m_strStatus = "Navigation surface contains invalid floor cells";
			return false;
		}
	}

	m_Surface = std::move(surface);

	return true;
}

// 호출 · CServerNavigation::Load
bool CServerNavigation::Load_RuntimePolicy(const string& areaId)
{
	const std::filesystem::path path =
		Resolve_DataRoot() / L"Navigation" / std::filesystem::path(areaId + ".navpolicy");
	ifstream input(path);
	string magic;
	string stagedAreaId;
	uint32_t version = 0u;
	float maximumTraversalStepHeight = 0.f;

	if (!(input >> magic >> version >> std::quoted(stagedAreaId) >> maximumTraversalStepHeight) ||
		magic != "LOSTARK_NAVIGATION_POLICY" || 1u != version || stagedAreaId != areaId ||
		!std::isfinite(maximumTraversalStepHeight) || maximumTraversalStepHeight < 0.f)
	{
		m_strStatus = "Server navigation policy is invalid: " + path.string();
		return false;
	}

	input >> std::ws;

	// 판단 1. 이동 정책의 필드를 읽고도 토큰이 남으면 해석하지 않은 설정이 있는 문서다. 부분적으로 이해한 정책을 방에 적용하지 않는다.
	if (!input.eof())
	{
		m_strStatus = "Server navigation policy has trailing data: " + path.string();
		return false;
	}

	m_fMaximumTraversalStepHeight = maximumTraversalStepHeight;

	return true;
}

// 호출 · CServerNavigation::Load
bool CServerNavigation::Load_RuntimeBlockers(const string& areaId)
{
	const std::filesystem::path path =
		Resolve_DataRoot() / L"Navigation" / std::filesystem::path(areaId + ".navblockers");

	// 판단 1. 동적 차단 레이어가 없는 맵은 모든 셀의 차단 수와 낙하 영역 수를 0으로 시작한다. 정적 보행 격자는 그대로 사용한다.
	if (!std::filesystem::exists(path))
	{
		m_BlockCounts.assign(m_Walkable.size(), 0u);
		m_VoidCounts.assign(m_Walkable.size(), 0u);
		m_iRevision = 1u;
		return true;
	}

	ifstream input(path);
	string magic;
	string stagedAreaId;
	uint32_t version = 0u;
	uint32_t width = 0u;
	uint32_t height = 0u;
	uint32_t regionCount = 0u;
	float cellSize = 0.f;
	float originX = 0.f;
	float originZ = 0.f;

	if (!(input >> magic >> version >> std::quoted(stagedAreaId) >> width >> height >> cellSize >> originX >> originZ >>
		  regionCount) ||
		magic != "LOSTARK_NAVGRID_BLOCKERS" || 1u != version || stagedAreaId != areaId || width != m_iWidth ||
		height != m_iHeight || std::abs(cellSize - m_fCellSize) > 0.000001f ||
		std::abs(originX - m_fOriginX) > 0.000001f || std::abs(originZ - m_fOriginZ) > 0.000001f || regionCount > 256u)
	{
		m_strStatus = "Server runtime blocker header is invalid: " + path.string();
		return false;
	}

	vector<RUNTIME_BLOCKER_REGION> regions;
	map<string, bool> conditions;
	set<string> regionIds;
	regions.reserve(regionCount);

	for (uint32_t regionIndex = 0u; regionIndex < regionCount; ++regionIndex)
	{
		string rowMagic;
		RUNTIME_BLOCKER_REGION region{};
		uint32_t activateWhenTrue = 0u;
		uint32_t cellCount = 0u;

		if (!(input >> rowMagic >> std::quoted(region.strRegionId) >> std::quoted(region.strConditionId) >>
			  activateWhenTrue >> cellCount) ||
			rowMagic != "REGION" || region.strRegionId.empty() || region.strRegionId.size() > 128u ||
			region.strConditionId.empty() || region.strConditionId.size() > 128u || activateWhenTrue > 1u ||
			0u == cellCount || cellCount > m_Walkable.size() || !regionIds.insert(region.strRegionId).second)
		{
			m_strStatus = "Server runtime blocker region is invalid";
			return false;
		}

		region.bActivateWhenConditionTrue = 0u != activateWhenTrue;
		conditions.try_emplace(region.strConditionId, false);
		set<uint32_t> seenCells;
		region.CellIndices.reserve(cellCount);

		for (uint32_t cellRow = 0u; cellRow < cellCount; ++cellRow)
		{
			int32_t cellX = -1;
			int32_t cellZ = -1;

			if (!(input >> cellX >> cellZ) || cellX < 0 || cellZ < 0 || cellX >= static_cast<int32_t>(m_iWidth) ||
				cellZ >= static_cast<int32_t>(m_iHeight))
			{
				m_strStatus = "Server runtime blocker cell is outside the grid";
				return false;
			}

			const uint32_t cellIndex = static_cast<uint32_t>(cellZ * static_cast<int32_t>(m_iWidth) + cellX);

			if (0u == m_Walkable[cellIndex] || !seenCells.insert(cellIndex).second)
			{
				m_strStatus = "Server runtime blocker cell is not unique base walkable";
				return false;
			}

			region.CellIndices.push_back(cellIndex);
		}

		regions.push_back(std::move(region));
	}

	input >> std::ws;

	if (!input.eof())
	{
		m_strStatus = "Server runtime blockers have trailing data";
		return false;
	}

	m_RuntimeBlockerRegions = std::move(regions);
	m_ConditionValues = std::move(conditions);
	Rebuild_InitialRuntimeBlockers();

	return true;
}

// 주요 호출 · CServerNavigation::Load_RuntimeBlockers, CServerNavigation::Reset_RuntimeBlockers
void CServerNavigation::Rebuild_InitialRuntimeBlockers() noexcept
{
	for (auto& [conditionId, value] : m_ConditionValues)
	{
		(void)conditionId;
		value = false;
	}

	m_BlockCounts.assign(m_Walkable.size(), 0u);
	m_VoidCounts.assign(m_Walkable.size(), 0u);

	// 판단 1. 같은 초기 조건도 활성 극성이 다른 차단 구역에 서로 다르게 적용된다. 각 구역이 요구한 조건값과 비교해 최초 차단 셀을 만든다.
	for (const RUNTIME_BLOCKER_REGION& region : m_RuntimeBlockerRegions)
	{
		const bool conditionValue = m_ConditionValues[region.strConditionId];

		if (conditionValue != region.bActivateWhenConditionTrue)
		{
			continue;
		}

		const bool isVoid = m_VoidConditionIds.contains(region.strConditionId);

		for (const uint32_t cellIndex : region.CellIndices)
		{
			++m_BlockCounts[cellIndex];

			if (isVoid)
			{
				++m_VoidCounts[cellIndex];
			}
		}
	}

	m_iRevision = 1u;
}

bool CServerNavigation::Is_RegionId(const char value)
{
	return 0 != std::isalnum(static_cast<unsigned char>(value)) || '_' == value || '-' == value;
}

// 호출 · CServerNavigation::Load
bool CServerNavigation::Load_Regions(const string& areaId)
{
	/* A detail region is itself a CServerNavigation loaded by its grid id
	"<AreaId>.<regionId>". The dot is how a region knows it must not look for
	regions of its own, so nesting stops at one level. */
	// 판단 1. 점으로 구분한 하위 영역 ID에서는 지역 목록을 다시 읽지 않는다. 부모가 지정한 격자를 읽는 동안 같은 계층을 재귀로 확장하지 않게 한다.
	if (areaId.find('.') != string::npos)
	{
		return true;
	}

	const std::filesystem::path path =
		Resolve_DataRoot() / L"Navigation" / std::filesystem::path(areaId + ".navregions");

	if (!std::filesystem::exists(path))
	{
		return true;
	}

	ifstream input(path);
	string magic;
	string stagedAreaId;
	uint32_t version = 0u;
	uint32_t regionCount = 0u;

	if (!(input >> magic >> version >> std::quoted(stagedAreaId) >> regionCount) ||
		magic != "LOSTARK_NAVGRID_REGIONS" || 1u != version || stagedAreaId != areaId || regionCount > 64u)
	{
		m_strStatus = "Server navigation region manifest is invalid: " + path.string();
		return false;
	}

	vector<CServerNavigation> regions;
	set<string> regionIds;
	regions.reserve(regionCount);
	vector<string> loadedRegionIds;
	loadedRegionIds.reserve(regionCount);

	for (uint32_t regionIndex = 0u; regionIndex < regionCount; ++regionIndex)
	{
		string rowMagic;
		string regionId;
		float manifestStepHeight = 0.f;

		if (!(input >> rowMagic >> std::quoted(regionId) >> manifestStepHeight) || rowMagic != "REGION" ||
			regionId.empty() || regionId.size() > 32u || !std::all_of(regionId.begin(), regionId.end(), Is_RegionId) ||
			!std::isfinite(manifestStepHeight) || manifestStepHeight < 0.f || !regionIds.insert(regionId).second)
		{
			m_strStatus = "Server navigation region manifest row is invalid: " + path.string();
			return false;
		}

		CServerNavigation region;

		if (!region.Load(areaId + "." + regionId))
		{
			m_strStatus = region.m_strStatus;
			return false;
		}

		if (0u != region.Get_DeclaredBlockerRegionCount())
		{
			m_strStatus = "Server navigation region declares runtime blockers, "
						  "which detail regions do not support: " +
						  regionId;
			return false;
		}

		if (std::abs(region.m_fMaximumTraversalStepHeight - manifestStepHeight) > 0.000001f)
		{
			m_strStatus = "Server navigation region step policy differs from "
						  "its manifest row: " +
						  regionId;
			return false;
		}

		for (size_t otherIndex = 0u; otherIndex < regions.size(); ++otherIndex)
		{
			const CServerNavigation& other = regions[otherIndex];

			if (!region.Overlaps_Grid(other))
			{
				continue;
			}

			/* Stacked height layers may share an XZ footprint because a query's
			height hint tells them apart. Reject a pair only when some XZ position
			has ground on both layers closer together than a hint can separate. */
			string ambiguity;

			if (region.Find_AmbiguousLayerOverlap(other, ambiguity))
			{
				m_strStatus = "Server navigation regions overlap: " + regionId + " and " + loadedRegionIds[otherIndex] +
							  " (" + ambiguity + ")";
				return false;
			}
		}

		region.m_strRegionId = regionId;
		regions.push_back(std::move(region));
		loadedRegionIds.push_back(regionId);
	}

	input >> std::ws;

	if (!input.eof())
	{
		m_strStatus = "Server navigation region manifest has trailing data: " + path.string();
		return false;
	}

	m_Regions = std::move(regions);

	return true;
}

// 주요 호출 · CServerNavigation::Find_Path, CServerNavigation::Find_PathToReachablePointWithinRadius
const LostArk::Server::CServerNavigation* CServerNavigation::Select_Region(
	const float x, const float z, const float hintY) const
{
	const CServerNavigation* first = nullptr;
	size_t candidateCount = 0u;

	for (const CServerNavigation& region : m_Regions)
	{
		// 판단 1. 질의 XZ를 포함하지 않는 하위 영역은 높이 비교의 후보가 아니다. 같은 평면 위치를 덮는 영역 안에서만 현재 층을 고른다.
		if (!region.Contains_Point(x, z))
		{
			continue;
		}

		if (nullptr == first)
		{
			first = &region;
		}

		++candidateCount;
	}

	// Zero or one footprint: the rule from before stacked layers existed.
	if (candidateCount <= 1u)
	{
		return first;
	}

	const CServerNavigation* best = nullptr;
	bool bestHasGround = false;
	float bestDistance = 0.f;

	for (const CServerNavigation& region : m_Regions)
	{
		if (!region.Contains_Point(x, z))
		{
			continue;
		}

		float groundY = 0.f;
		const bool hasGround = region.Get_WalkableHeightAt(x, z, groundY);
		float distance = 0.f;

		if (std::isfinite(hintY))
		{
			distance = hasGround ? std::abs(groundY - hintY) : region.Get_DistanceToWalkableBand(hintY);
		}

		// Strict comparisons: a tie keeps the region declared first.
		const bool better =
			nullptr == best || (hasGround && !bestHasGround) || (hasGround == bestHasGround && distance < bestDistance);

		if (better)
		{
			best = &region;
			bestHasGround = hasGround;
			bestDistance = distance;
		}
	}

	return best;
}

// 호출 · CServerNavigation::Load
void CServerNavigation::Compute_WalkableBand()
{
	m_fWalkableMinY = (numeric_limits<float>::max)();
	m_fWalkableMaxY = numeric_limits<float>::lowest();

	for (size_t index = 0u; index < m_Walkable.size(); ++index)
	{
		// 판단 1. 막힌 셀의 높이는 실제로 설 수 있는 층의 범위가 아니다. 보행 셀만 최소·최대 높이 계산에 넣는다.
		if (0u == m_Walkable[index])
		{
			continue;
		}

		m_fWalkableMinY = (std::min)(m_fWalkableMinY, m_Heights[index]);
		m_fWalkableMaxY = (std::max)(m_fWalkableMaxY, m_Heights[index]);
	}
}

// 호출 · CServerNavigation::Select_Region, CServerNavigation::Find_AmbiguousLayerOverlap
bool CServerNavigation::Get_WalkableHeightAt(const float x, const float z, float& outY) const
{
	// 판단 1. 격자 밖 좌표에는 이 맵의 보행 높이가 없다. 셀 인덱스로 바꾸어 배열을 읽기 전에 제외한다.
	if (!Contains_Point(x, z))
	{
		return false;
	}

	const uint32_t cellX = static_cast<uint32_t>(std::floor((x - m_fOriginX) / m_fCellSize));
	const uint32_t cellZ = static_cast<uint32_t>(std::floor((z - m_fOriginZ) / m_fCellSize));

	if (cellX >= m_iWidth || cellZ >= m_iHeight)
	{
		return false;
	}

	const uint32_t index = cellZ * m_iWidth + cellX;

	if (index >= m_Walkable.size() || 0u == m_Walkable[index])
	{
		return false;
	}

	outY = m_Heights[index];

	return true;
}

// 호출 · CServerNavigation::Select_Region
float CServerNavigation::Get_DistanceToWalkableBand(const float y) const
{
	// 판단 1. 걸을 수 있는 높이가 한 번도 누적되지 않았으면 비교할 높이 대역이 없다. 무한 거리를 반환해 다른 층 선택의 우선 후보가 되지 않게 한다.
	if (m_fWalkableMinY > m_fWalkableMaxY)
	{
		return (numeric_limits<float>::infinity)();
	}

	return (std::max)({m_fWalkableMinY - y, 0.f, y - m_fWalkableMaxY});
}

NS_END

/* Two regions may share an XZ footprint only as separate height layers. A query
tells them apart by its height hint, which is off by up to one step on a real
deck, so the ground of the two layers at one XZ must be more than twice the larger
step policy apart (never less than 2 m). Every walkable cell of either grid is
checked against the other grid's cell under its centre. */
NS_BEGIN(LostArk::Server)

float CServerNavigation::Estimate_PathCost(uint32_t goal, const uint32_t index) const
{
	const int x = static_cast<int>(index % m_iWidth);
	const int z = static_cast<int>(index / m_iWidth);
	const int goalX = static_cast<int>(goal % m_iWidth);
	const int goalZ = static_cast<int>(goal / m_iWidth);

	return std::hypot(static_cast<float>(goalX - x), static_cast<float>(goalZ - z));
}

// 주요 호출 · CGameRoom::Update_Guides(GameRoom_Guide.cpp), CGameRoom::Commit_MoveGoal(GameRoom_PlayerCommands.cpp)
bool CServerNavigation::Find_Path(
	const float startX,
	const float startZ,
	const float goalX,
	const float goalZ,
	vector<SERVER_NAV_POINT>& outPath,
	const float startY) const
{
	if (const CServerNavigation* region = Select_Region(startX, startZ, startY))
	{
		return region->Find_Path(startX, startZ, goalX, goalZ, outPath, startY);
	}

	CNavigationQueryTimer queryTimer(m_PerformanceMetrics.FindPath, &outPath);
	outPath.clear();
	uint32_t start = 0;
	uint32_t goal = 0;

	// 판단 1. 출발·목적 좌표를 모두 보행 셀에 대응시켜야 탐색의 양 끝점이 생긴다. 한쪽이라도 찾지 못하면 경로 계산을 시작하지 않는다.
	if (!Resolve_Cell(startX, startZ, start) || !Resolve_Cell(goalX, goalZ, goal))
	{
		return false;
	}

	// 판단 2. 시작과 목표가 같은 셀이어도 동적 발판이 있으면 두 좌표 사이 직접 통과와 실제 높이를 확인한다. 셀 번호만 같은 다른 층의 위치를 곧바로 도착점으로 인정하지 않는다.
	if (start == goal)
	{
		if (!m_RuntimeSupportSurfaces.empty())
		{
			SERVER_NAV_POINT exact;

			if (!Has_LineOfSight(startX, startZ, goalX, goalZ) || !Sample_Position(goalX, goalZ, exact))
			{
				return false;
			}

			outPath.push_back(exact);
		}
		else
		{
			outPath.push_back(Cell_ToPoint(goal));
		}

		return true;
	}

	// CServerNavigation::Find_Path에서 a*의 방문 후보 점수와 셀 인덱스를 묶는다. 비교 순서를 뒤집어 가장 작은 점수의 후보를 우선순위 큐에서 먼저 꺼낸다.
	struct OPEN_NODE
	{
		// 우선순위 큐가 가장 작은 score의 셀을 먼저 선택하도록 비교 방향을 뒤집는다.
		bool operator<(const OPEN_NODE& other) const
		{
			return score > other.score;
		}
		float score = 0.f;
		uint32_t index = 0;
	};

	const size_t count = m_Walkable.size();

	// CServerNavigation::Find_Path에서 경로 탐색의 비용·부모 셀·방문 세대를 보관한다. 후속 쿼리에서 버퍼를 재사용하며 세대로 이번 탐색의 기록을 구분한다.
	struct PATH_SEARCH_SCRATCH final
	{
		// 경로 탐색 시작에 필요한 비용·부모·방문 세대 저장소를 이번 지도 크기에 맞춰 준비한다.
		void Begin(const size_t cellCount)
		{
			// 판단 3. 격자가 기존 탐색 공간보다 클 때에만 셀 수에 맞춰 후보 버퍼를 늘린다. 같은 크기의 다음 탐색은 확보한 상태·부모 배열을 재사용한다.
			if (States.size() < cellCount)
			{
				// Grow transactionally to exactly this grid size. Load bounds a grid
				// at 1,000,000 cells, so retained scratch is at most 12 MB per thread.
				vector<float> costs(cellCount);
				vector<uint32_t> parents(cellCount);
				vector<uint32_t> states(cellCount, 0u);
				Costs.swap(costs);
				Parents.swap(parents);
				States.swap(states);
				Generation = 0u;
			}

			Generation += 2u;

			if (Generation == 0u)
			{
				std::fill(States.begin(), States.end(), 0u);
				Generation = 2u;
			}
		}
		vector<float> Costs;
		vector<uint32_t> Parents;
		vector<uint32_t> States;
		uint32_t Generation = 0u;
		bool InUse = false;
	};

	// Detail-region dispatch already returned above. Rooms/grids on one
	// thread reuse capacity, never query results; each query gets a fresh stamp.
	// Different room threads cannot share this storage. Preserve nested calls
	// with a local fallback instead of invalidating an active search.
	static thread_local PATH_SEARCH_SCRATCH threadScratch;
	PATH_SEARCH_SCRATCH nestedScratch;
	PATH_SEARCH_SCRATCH& scratch = threadScratch.InUse ? nestedScratch : threadScratch;

	// CServerNavigation::Find_Path에서 경로 탐색이 임시 버퍼를 쓰는 범위 동안 InUse를 세운다. 반환 경로와 관계없이 소멸 시 사용 표시를 해제한다.
	struct SCRATCH_LEASE final
	{
		PATH_SEARCH_SCRATCH& Scratch;

		// 탐색 함수가 이 scratch를 쓰는 동안 InUse를 세워 중첩 호출이 같은 임시 버퍼를 함께 쓰지 않게 한다.
		explicit SCRATCH_LEASE(PATH_SEARCH_SCRATCH& value) : Scratch(value)
		{
			Scratch.InUse = true;
		}

		// 탐색 성공·실패 뒤 범위를 나갈 때 InUse를 내려 같은 scratch를 다음 탐색에서 다시 쓸 수 있게 한다.
		~SCRATCH_LEASE()
		{
			Scratch.InUse = false;
		}
	} lease(scratch);

	scratch.Begin(count);
	auto& costs = scratch.Costs;
	auto& parents = scratch.Parents;
	auto& states = scratch.States;
	const uint32_t generation = scratch.Generation;
	const uint32_t closedGeneration = generation | 1u;
	priority_queue<OPEN_NODE> open;

	states[start] = generation;
	parents[start] = (numeric_limits<uint32_t>::max)();
	costs[start] = 0.f;
	open.push({Estimate_PathCost(goal, start), start});
	constexpr int DIRECTIONS[8][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
	bool found = false;

	while (!open.empty())
	{
		const uint32_t current = open.top().index;
		open.pop();

		if (states[current] == closedGeneration)
		{
			continue;
		}

		states[current] = closedGeneration;
		++m_PerformanceMetrics.FindPath.iExpandedNodes;

		if (current == goal)
		{
			found = true;
			break;
		}

		const int currentX = static_cast<int>(current % m_iWidth);
		const int currentZ = static_cast<int>(current / m_iWidth);

		for (const auto& direction : DIRECTIONS)
		{
			const int nextX = currentX + direction[0];
			const int nextZ = currentZ + direction[1];

			if (nextX < 0 || nextZ < 0 || nextX >= static_cast<int>(m_iWidth) || nextZ >= static_cast<int>(m_iHeight))
			{
				continue;
			}

			const uint32_t next = static_cast<uint32_t>(nextZ * static_cast<int>(m_iWidth) + nextX);

			if (!Is_CellTraversalAllowed(current, next) || states[next] == closedGeneration)
			{
				continue;
			}

			const bool diagonal = 0 != direction[0] && 0 != direction[1];

			if (diagonal)
			{
				const uint32_t sideA = static_cast<uint32_t>(currentZ * static_cast<int>(m_iWidth) + nextX);
				const uint32_t sideB = static_cast<uint32_t>(nextZ * static_cast<int>(m_iWidth) + currentX);

				if (!Is_CellTraversalAllowed(current, sideA) || !Is_CellTraversalAllowed(current, sideB) ||
					!Is_CellTraversalAllowed(sideA, next) || !Is_CellTraversalAllowed(sideB, next))
				{
					continue;
				}
			}

			const float candidate = costs[current] + (diagonal ? 1.41421356f : 1.f);

			if (states[next] == generation && candidate >= costs[next])
			{
				continue;
			}

			states[next] = generation;
			costs[next] = candidate;
			parents[next] = current;
			open.push({candidate + Estimate_PathCost(goal, next), next});
		}
	}

	if (!found)
	{
		return false;
	}

	vector<uint32_t> reversePath;

	for (uint32_t current = goal; current != start; current = parents[current])
	{
		if (current >= count || (states[current] != generation && states[current] != closedGeneration) ||
			parents[current] == (numeric_limits<uint32_t>::max)())
		{
			return false;
		}

		reversePath.push_back(current);
	}

	std::reverse(reversePath.begin(), reversePath.end());
	outPath.reserve(reversePath.size());

	for (const uint32_t index : reversePath)
	{
		outPath.push_back(Cell_ToPoint(index));
	}

	return !outPath.empty();
}

// 주요 호출 · CGameRoom::Update_Guides(GameRoom_Guide.cpp), CGameRoom::Commit_MoveGoal(GameRoom_PlayerCommands.cpp)
void CServerNavigation::Smooth_Path(
	const float startX,
	const float startZ,
	const float goalX,
	const float goalZ,
	vector<SERVER_NAV_POINT>& path,
	const float startY) const
{
	// 판단 1. 하위 격자에서 만든 경로는 같은 층의 가시성으로 줄여야 한다. 출발점 영역을 찾으면 그 영역에 경로 다듬기를 맡긴다.
	if (const CServerNavigation* region = Select_Region(startX, startZ, startY))
	{
		region->Smooth_Path(startX, startZ, goalX, goalZ, path, startY);
		return;
	}

	CNavigationQueryTimer queryTimer(m_PerformanceMetrics.SmoothPath, &path);

	if (path.empty())
	{
		return;
	}

	SERVER_NAV_POINT exactGoal{};

	if (Sample_Position(goalX, goalZ, exactGoal) && Has_LineOfSight(path.back().x, path.back().z, goalX, goalZ))
	{
		path.back() = exactGoal;
	}

	vector<SERVER_NAV_POINT> smoothed;
	smoothed.reserve(path.size());
	float fromX = startX;
	float fromZ = startZ;
	size_t index = 0u;

	while (index < path.size())
	{
		size_t visible = index;

		for (size_t candidate = path.size(); candidate > index + 1u; --candidate)
		{
			const SERVER_NAV_POINT& point = path[candidate - 1u];

			if (Has_LineOfSight(fromX, fromZ, point.x, point.z))
			{
				visible = candidate - 1u;
				break;
			}
		}

		smoothed.push_back(path[visible]);
		fromX = path[visible].x;
		fromZ = path[visible].z;
		index = visible + 1u;
	}

	path = std::move(smoothed);
}

bool CServerNavigation::Is_InsideSearchRadius(
	const float centerX, const float centerZ, const float radiusSquared, const uint32_t index) const
{
	const SERVER_NAV_POINT point = Cell_ToPoint(index);
	const float deltaX = point.x - centerX;
	const float deltaZ = point.z - centerZ;

	return deltaX * deltaX + deltaZ * deltaZ <= radiusSquared + 0.001f;
}

// 호출 · Begin_Wander_Path(NpcBehaviorRuntime.cpp), CNpcBehaviorRuntime::Validate_Descriptor(NpcBehaviorRuntime.cpp)
bool CServerNavigation::Find_PathToReachablePointWithinRadius(
	const float startX,
	const float startZ,
	const float centerX,
	const float centerZ,
	const float radius,
	const float minimumDestinationDistance,
	vector<SERVER_NAV_POINT>& outPath,
	const float startY) const
{
	// 판단 1. 목표 반경 내에 닿을 점을 찾을 때도 출발 층을 보존한다. 겹쳐 있는 다른 층의 가까운 셀을 목적지로 제안하지 않는다.
	if (const CServerNavigation* region = Select_Region(startX, startZ, startY))
	{
		return region->Find_PathToReachablePointWithinRadius(
			startX,
			startZ,
			centerX,
			centerZ,
			radius,
			minimumDestinationDistance,
			outPath,
			startY);
	}

	CNavigationQueryTimer queryTimer(m_PerformanceMetrics.ReachablePath, &outPath);
	outPath.clear();

	if (!Is_Loaded() || !std::isfinite(startX) || !std::isfinite(startZ) || !std::isfinite(centerX) ||
		!std::isfinite(centerZ) || !std::isfinite(radius) || !std::isfinite(minimumDestinationDistance) ||
		radius <= 0.f || minimumDestinationDistance <= 0.f)
	{
		return false;
	}

	uint32_t start = 0u;

	if (!Resolve_Cell(startX, startZ, start))
	{
		return false;
	}

	const float radiusSquared = radius * radius;
	const float minimumDistanceSquared = minimumDestinationDistance * minimumDestinationDistance;

	if (!Is_InsideSearchRadius(centerX, centerZ, radiusSquared, start))
	{
		return false;
	}

	const size_t count = m_Walkable.size();
	const uint32_t noParent = (numeric_limits<uint32_t>::max)();
	vector<uint8_t> visited(count, 0u);
	vector<uint32_t> parents(count, noParent);
	vector<uint32_t> frontier;
	frontier.reserve(count);
	visited[start] = 1u;
	frontier.push_back(start);
	uint32_t goal = noParent;
	constexpr int DIRECTIONS[8][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};

	for (size_t cursor = 0u; cursor < frontier.size() && noParent == goal; ++cursor)
	{
		const uint32_t current = frontier[cursor];
		++m_PerformanceMetrics.ReachablePath.iExpandedNodes;

		const int currentX = static_cast<int>(current % m_iWidth);
		const int currentZ = static_cast<int>(current / m_iWidth);

		for (const auto& direction : DIRECTIONS)
		{
			const int nextX = currentX + direction[0];
			const int nextZ = currentZ + direction[1];

			if (nextX < 0 || nextZ < 0 || nextX >= static_cast<int>(m_iWidth) || nextZ >= static_cast<int>(m_iHeight))
			{
				continue;
			}

			const uint32_t next = static_cast<uint32_t>(nextZ * static_cast<int>(m_iWidth) + nextX);

			if (visited[next] || !Is_InsideSearchRadius(centerX, centerZ, radiusSquared, next) ||
				!Is_CellTraversalAllowed(current, next))
			{
				continue;
			}

			const bool diagonal = 0 != direction[0] && 0 != direction[1];

			if (diagonal)
			{
				const uint32_t sideA = static_cast<uint32_t>(currentZ * static_cast<int>(m_iWidth) + nextX);
				const uint32_t sideB = static_cast<uint32_t>(nextZ * static_cast<int>(m_iWidth) + currentX);

				if (!Is_CellTraversalAllowed(current, sideA) || !Is_CellTraversalAllowed(current, sideB) ||
					!Is_CellTraversalAllowed(sideA, next) || !Is_CellTraversalAllowed(sideB, next))
				{
					continue;
				}
			}

			visited[next] = 1u;
			parents[next] = current;
			frontier.push_back(next);

			const SERVER_NAV_POINT point = Cell_ToPoint(next);
			const float deltaX = point.x - startX;
			const float deltaZ = point.z - startZ;

			if (deltaX * deltaX + deltaZ * deltaZ >= minimumDistanceSquared)
			{
				goal = next;
				break;
			}
		}
	}

	if (noParent == goal)
	{
		return false;
	}

	vector<uint32_t> reversePath;

	for (uint32_t current = goal; current != start; current = parents[current])
	{
		if (current >= parents.size() || noParent == parents[current])
		{
			outPath.clear();
			return false;
		}

		reversePath.push_back(current);
	}

	std::reverse(reversePath.begin(), reversePath.end());
	outPath.reserve(reversePath.size());

	for (const uint32_t index : reversePath)
	{
		outPath.push_back(Cell_ToPoint(index));
	}

	return !outPath.empty();
}

// 주요 호출 · CGameRoom::Stage_PlayerEntry(GameRoom_Admission.cpp), CGameRoom::Apply_CharacterClassChange(GameRoom_PlayerCommands.cpp)
bool CServerNavigation::Project_Point(const float x, const float z, SERVER_NAV_POINT& outPoint, const float hintY) const
{
	if (const CServerNavigation* region = Select_Region(x, z, hintY))
	{
		return region->Project_Point(x, z, outPoint, hintY);
	}

	CNavigationQueryTimer queryTimer(m_PerformanceMetrics.ProjectPoint);

	// 판단 1. 로드되지 않은 격자나 사각 범위를 벗어난 XZ에는 투영할 셀이 없다. 배열 경계로 좌표를 억지로 밀어 넣지 않는다.
	if (!Is_Loaded() || x < m_fOriginX || z < m_fOriginZ ||
		x >= m_fOriginX + static_cast<float>(m_iWidth) * m_fCellSize ||
		z >= m_fOriginZ + static_cast<float>(m_iHeight) * m_fCellSize)
	{
		return false;
	}

	uint32_t index = 0;

	if (!Resolve_Cell(x, z, index))
	{
		return false;
	}

	outPoint = Cell_ToPoint(index);

	return true;
}

// 주요 호출 · CGameRoom::Resolve_ValtanGrabSlamGround(GameRoom_BossStageActions.cpp), CGameRoom::Stage_BossPatternStageActions(GameRoom_BossStageActions.cpp)
bool CServerNavigation::Project_PointOnSameLevel(
	const float x, const float z, SERVER_NAV_POINT& outPoint, const float hintY) const
{
	// 판단 1. 같은 층에 투영해야 할 때는 기준 높이로 하위 격자를 먼저 고른다. XZ만 가까운 다른 층의 결과로 돌아가지 않게 한다.
	if (const CServerNavigation* region = Select_Region(x, z, hintY))
	{
		return region->Project_PointOnSameLevel(x, z, outPoint, hintY);
	}

	CNavigationQueryTimer queryTimer(m_PerformanceMetrics.ProjectPoint);

	/* A collapsed cell keeps the baked height of the floor that used to be
	there, so the hole itself carries the deck to come back to. Measured against
	the authored Valtan floor regions, one metre of tolerance inside twenty
	cells reaches surviving ground for every cell of both collapse stages, and
	fifteen cells is the widest any of them actually needs. */
	constexpr float SAME_LEVEL_HEIGHT_TOLERANCE = 1.f;
	constexpr int SAME_LEVEL_PROJECTION_RADIUS = 20;

	if (!Is_Loaded() || !std::isfinite(x) || !std::isfinite(z))
	{
		return false;
	}

	const int centerX = static_cast<int>(std::floor((x - m_fOriginX) / m_fCellSize));
	const int centerZ = static_cast<int>(std::floor((z - m_fOriginZ) / m_fCellSize));

	if (centerX < 0 || centerZ < 0 || centerX >= static_cast<int>(m_iWidth) || centerZ >= static_cast<int>(m_iHeight))
	{
		return false;
	}

	const float referenceY = Effective_Height(static_cast<uint32_t>(centerZ) * m_iWidth + centerX, x, z);
	float nearestDistanceSquared = (numeric_limits<float>::max)();
	bool found = false;

	for (int radius = 0; radius <= SAME_LEVEL_PROJECTION_RADIUS; ++radius)
	{
		for (int dz = -radius; dz <= radius; ++dz)
		{
			for (int dx = -radius; dx <= radius; ++dx)
			{
				if (radius != 0 && std::abs(dx) != radius && std::abs(dz) != radius)
				{
					continue;
				}

				const int cellX = centerX + dx;
				const int cellZ = centerZ + dz;

				if (cellX < 0 || cellZ < 0 || cellX >= static_cast<int>(m_iWidth) ||
					cellZ >= static_cast<int>(m_iHeight))
				{
					continue;
				}

				const uint32_t index = static_cast<uint32_t>(cellZ * static_cast<int>(m_iWidth) + cellX);

				if (!Is_CellWalkable(index))
				{
					continue;
				}

				if (std::abs(Cell_ToPoint(index).y - referenceY) > SAME_LEVEL_HEIGHT_TOLERANCE)
				{
					continue;
				}

				const SERVER_NAV_POINT point = Cell_ToPoint(index);
				const float deltaX = point.x - x;
				const float deltaZ = point.z - z;
				const float distanceSquared = deltaX * deltaX + deltaZ * deltaZ;

				if (distanceSquared < nearestDistanceSquared)
				{
					nearestDistanceSquared = distanceSquared;
					outPoint = point;
					found = true;
				}
			}
		}

		if (found)
		{
			return true;
		}
	}

	return false;
}

// 호출 · CGameRoom::Commit_WorldDestructionTransaction(GameRoom_WorldDestruction.cpp), CGameRoom::Apply_BossPatternStageTransition(GameRoom_WorldEntities.cpp)
bool CServerNavigation::Prepare_ConditionChanges(
	const vector<SERVER_NAVIGATION_CONDITION_CHANGE>& changes,
	SERVER_NAVIGATION_CONDITION_STAGE& outStage,
	string& outStatus) const
{
	outStage = {};
	outStage.iBaseRevision = m_iRevision;
	outStage.iNextRevision = m_iRevision;
	outStage.ConditionValues = m_ConditionValues;
	outStage.BlockCounts = m_BlockCounts;
	outStage.VoidCounts = m_VoidCounts;
	set<string> changedIds;

	for (const SERVER_NAVIGATION_CONDITION_CHANGE& change : changes)
	{
		const auto current = outStage.ConditionValues.find(change.strConditionId);

		// 판단 1. 알 수 없는 조건이나 같은 거래에 두 번 들어온 조건은 차단 상태의 최종값을 확정할 수 없다. 준비 사본에서 실패를 돌려준다.
		if (current == outStage.ConditionValues.end() || !changedIds.insert(change.strConditionId).second)
		{
			outStatus = "Unknown or duplicate navigation condition: " + change.strConditionId;
			return false;
		}

		const bool previousValue = current->second;

		if (previousValue == change.bValue)
		{
			continue;
		}

		for (const RUNTIME_BLOCKER_REGION& region : m_RuntimeBlockerRegions)
		{
			if (region.strConditionId != change.strConditionId)
			{
				continue;
			}

			const bool wasActive = previousValue == region.bActivateWhenConditionTrue;
			const bool willBeActive = change.bValue == region.bActivateWhenConditionTrue;

			if (wasActive == willBeActive)
			{
				continue;
			}

			const bool isVoid = m_VoidConditionIds.contains(region.strConditionId);

			for (const uint32_t cellIndex : region.CellIndices)
			{
				uint16_t& count = outStage.BlockCounts[cellIndex];
				uint16_t& voidCount = outStage.VoidCounts[cellIndex];

				// 판단 2. 영역을 활성화할 때는 셀별 차단 횟수에 더한다. 이미 U16의 최댓값이면 겹친 영역 수를 0으로 되감지 않고 준비를 실패시킨다.
				if (willBeActive)
				{
					if (count == (numeric_limits<uint16_t>::max)())
					{
						outStatus = "Navigation blocker count overflow";
						return false;
					}

					++count;

					if (isVoid)
					{
						++voidCount;
					}
				}
				else
				{
					if (0u == count || (isVoid && 0u == voidCount))
					{
						outStatus = "Navigation blocker count underflow";
						return false;
					}

					--count;

					if (isVoid)
					{
						--voidCount;
					}
				}
			}
		}

		current->second = change.bValue;
		outStage.bChanged = true;
	}

	if (outStage.bChanged)
	{
		if (m_iRevision == (numeric_limits<uint64_t>::max)())
		{
			outStatus = "Navigation revision is exhausted";
			return false;
		}

		outStage.iNextRevision = m_iRevision + 1u;
	}

	outStatus = outStage.bChanged ? "Navigation condition changes staged" : "Navigation condition changes are a no-op";

	return true;
}

// 호출 · CGameRoom::Commit_WorldDestructionTransaction(GameRoom_WorldDestruction.cpp)
void CServerNavigation::Commit_ConditionChanges(SERVER_NAVIGATION_CONDITION_STAGE&& stage) noexcept
{
	// 판단 1. 실제로 달라진 조건이 없으면 적용할 사본이 없다. 변경이 없는 요청으로 탐색 상태의 리비전을 올리지 않는다.
	if (!stage.bChanged)
	{
		return;
	}

	m_ConditionValues = std::move(stage.ConditionValues);
	m_BlockCounts = std::move(stage.BlockCounts);
	m_VoidCounts = std::move(stage.VoidCounts);
	m_iRevision = stage.iNextRevision;
}

// 호출 · CGameRoom::Reset_ValtanTestState(GameRoom_ValtanTest.cpp), CGameRoom::Reset_ValtanArenaWhenEmpty(GameRoom_WorldEntities.cpp)
void CServerNavigation::Reset_RuntimeBlockers() noexcept
{
	Rebuild_InitialRuntimeBlockers();
}

// 호출 · CGameRoom::Refresh_KoukuSupportSurfaces(GameRoom_KoukuTest.cpp)
bool CServerNavigation::Set_RuntimeSupportSurfaces(
	const vector<SERVER_NAVIGATION_SUPPORT_SURFACE>& surfaces, string& outStatus)
{
	// 판단 1. 동적 발판은 허용 개수 안에서만 준비한다. 한도를 넘어가면 일부 표면만 적용하지 않고 변경 요청 전체를 거절한다.
	if (surfaces.size() > 64u)
	{
		outStatus = "Too many runtime support surfaces";
		return false;
	}

	set<string> ids;

	for (const auto& surface : surfaces)
	{
		if (surface.strOwnerKey.empty() || surface.strOwnerKey.size() > 512u ||
			!ids.insert(surface.strOwnerKey).second || !std::isfinite(surface.fCenterX) ||
			!std::isfinite(surface.fCenterZ) || !std::isfinite(surface.fHeightY) ||
			std::abs(surface.fCenterX) > 100000.f || std::abs(surface.fCenterZ) > 100000.f ||
			std::abs(surface.fHeightY) > 100000.f || !std::isfinite(surface.fRadiusM) || surface.fRadiusM <= 0.f ||
			surface.fRadiusM > 1000.f)
		{
			outStatus = "Invalid or duplicate runtime support surface";
			return false;
		}
	}

	if (surfaces == m_RuntimeSupportSurfaces)
	{
		return true;
	}

	if (m_iRevision == (numeric_limits<uint64_t>::max)())
	{
		outStatus = "Navigation revision is exhausted";
		return false;
	}

	// Allocate every region copy before replacing any live list.
	auto staged = surfaces;
	vector<vector<SERVER_NAVIGATION_SUPPORT_SURFACE>> regions;

	for (const auto& region : m_Regions)
	{
		if (region.m_iRevision == (numeric_limits<uint64_t>::max)())
		{
			outStatus = "Navigation region revision is exhausted";
			return false;
		}

		regions.push_back(surfaces);
	}

	m_RuntimeSupportSurfaces.swap(staged);

	for (size_t i = 0u; i < m_Regions.size(); ++i)
	{
		m_Regions[i].m_RuntimeSupportSurfaces.swap(regions[i]);
		++m_Regions[i].m_iRevision;
	}

	++m_iRevision;
	outStatus = "Runtime support surfaces committed";

	return true;
}

// 호출 · CGameRoom::CGameRoom(GameRoom.cpp)
bool CServerNavigation::Has_Condition(const string& conditionId) const
{
	return m_ConditionValues.contains(conditionId);
}

// 호출 · CGameRoom::Build_WorldDestructionDiagnostics(GameRoom_Replication.cpp)
size_t CServerNavigation::Get_ActiveBlockerRegionCount() const
{
	size_t active = 0u;

	for (const RUNTIME_BLOCKER_REGION& region : m_RuntimeBlockerRegions)
	{
		const auto condition = m_ConditionValues.find(region.strConditionId);
		const bool conditionValue = condition != m_ConditionValues.end() && condition->second;

		// 판단 1. 각 차단 구역은 조건의 참일 때 또는 거짓일 때 켜질 수 있다. 현재 값이 지정한 활성값과 같은 영역만 진단 수에 더한다.
		if (conditionValue == region.bActivateWhenConditionTrue)
		{
			++active;
		}
	}

	return active;
}

// 주요 호출 · CServerNavigation::Has_LineOfSight, CServerNavigation::Is_PointWalkableInRegion
bool CServerNavigation::Is_PointWalkableExact(const float x, const float z, const float hintY) const
{
	if (const CServerNavigation* region = Select_Region(x, z, hintY))
	{
		return region->Is_PointWalkableExact(x, z, hintY);
	}

	// 판단 1. 정확한 보행 여부는 표본을 인접한 셀로 옮기지 않는다. 유한한 좌표가 실제 격자 범위에 있는지 먼저 확인한다.
	if (!Is_Loaded() || !std::isfinite(x) || !std::isfinite(z) || x < m_fOriginX || z < m_fOriginZ ||
		x >= m_fOriginX + static_cast<float>(m_iWidth) * m_fCellSize ||
		z >= m_fOriginZ + static_cast<float>(m_iHeight) * m_fCellSize)
	{
		return false;
	}

	const uint32_t cellX = static_cast<uint32_t>(std::floor((x - m_fOriginX) / m_fCellSize));
	const uint32_t cellZ = static_cast<uint32_t>(std::floor((z - m_fOriginZ) / m_fCellSize));

	return Is_CellWalkable(cellZ * m_iWidth + cellX);
}

// 주요 호출 · CGameRoom::Stage_BossPatternStageActions(GameRoom_BossStageActions.cpp), CGameRoom::Handle_UseItem(GameRoom_Inventory.cpp)
bool CServerNavigation::Sample_SurfacePosition(const float x, const float z, SERVER_NAV_POINT& outPoint) const
{
	if (const auto* region = Select_Region(x, z))
	{
		return region->Sample_SurfacePosition(x, z, outPoint);
	}

	// 판단 1. 조회하려는 점이 격자의 실제 범위 안에 있어야 그 위치의 표면을 반환한다. 표면 밖의 입력에 기본 높이를 만들지 않는다.
	if (!Is_Loaded() || !std::isfinite(x) || !std::isfinite(z) || !Contains_Point(x, z))
	{
		return false;
	}

	const auto cellX = static_cast<uint32_t>(std::floor((x - m_fOriginX) / m_fCellSize));
	const auto cellZ = static_cast<uint32_t>(std::floor((z - m_fOriginZ) / m_fCellSize));
	const auto index = cellZ * m_iWidth + cellX;

	if (index >= m_Surface.size() || m_Surface[index] == 0u || Is_CellVoid(index))
	{
		return false;
	}

	outPoint = {x, Effective_Height(index, x, z), z};

	return true;
}

// 주요 호출 · CServerNavigation::Are_SupportTransitionsAllowed, CServerNavigation::Find_Path
bool CServerNavigation::Sample_Position(
	const float x, const float z, SERVER_NAV_POINT& outPoint, const float hintY) const
{
	// 판단 1. 같은 XZ에 여러 층이 있을 수 있으므로 기준 높이로 정해진 영역의 위치를 읽는다. 부모 격자는 해당 하위 영역이 없을 때만 사용한다.
	if (const CServerNavigation* region = Select_Region(x, z, hintY))
	{
		return region->Sample_Position(x, z, outPoint, hintY);
	}

	if (!Is_Loaded() || !std::isfinite(x) || !std::isfinite(z))
	{
		return false;
	}

	const int cellX = static_cast<int>(std::floor((x - m_fOriginX) / m_fCellSize));
	const int cellZ = static_cast<int>(std::floor((z - m_fOriginZ) / m_fCellSize));

	if (cellX < 0 || cellZ < 0 || cellX >= static_cast<int>(m_iWidth) || cellZ >= static_cast<int>(m_iHeight))
	{
		return false;
	}

	const uint32_t index = static_cast<uint32_t>(cellZ * static_cast<int>(m_iWidth) + cellX);

	if (0u == m_Walkable[index])
	{
		return false;
	}

	outPoint = {x, Effective_Height(index, x, z), z};

	return true;
}

// 주요 호출 · CGameRoom::Update_KoukuPlayerTargets(GameRoom_KoukuTargeting.cpp), CGameRoom::Advance_PlayerKnockback(GameRoom_PlayerSimulation.cpp)
bool CServerNavigation::Resolve_TraversalStep(
	const float fromX,
	const float fromZ,
	const float toX,
	const float toZ,
	SERVER_NAV_POINT& outPoint,
	const float fromY) const
{
	if (const CServerNavigation* region = Select_Region(fromX, fromZ, fromY))
	{
		return region->Resolve_TraversalStep(fromX, fromZ, toX, toZ, outPoint, fromY);
	}

	CNavigationQueryTimer queryTimer(m_PerformanceMetrics.TraversalStep);
	SERVER_NAV_POINT fromGround{};
	SERVER_NAV_POINT toGround{};

	// 판단 1. 양 끝 표면을 얻어도 높이 차나 중간 발판 경계를 통과할 수 없으면 이동 한 걸음을 거절한다. 통과한 경우에만 도착 표면을 반환한다.
	if (!Sample_Position(fromX, fromZ, fromGround) || !Sample_Position(toX, toZ, toGround) ||
		!Is_HeightTransitionAllowed(fromGround.y, toGround.y) || !Are_SupportTransitionsAllowed(fromX, fromZ, toX, toZ))
	{
		return false;
	}

	outPoint = toGround;

	return true;
}

bool CServerNavigation::Resolve_ExactCell(const int x, const int z, uint32_t& index) const
{
	// 판단 1. 정수 셀 좌표가 너비·높이 안에 있을 때만 평탄 배열 위치로 바꾼다. 음수 좌표가 큰 부호 없는 인덱스로 해석되지 않게 한다.
	if (x < 0 || z < 0 || x >= static_cast<int>(m_iWidth) || z >= static_cast<int>(m_iHeight))
	{
		return false;
	}

	index = static_cast<uint32_t>(z) * m_iWidth + static_cast<uint32_t>(x);

	return Is_CellWalkable(index);
}

bool CServerNavigation::Is_HeightMatched(
	const float startX,
	const float startZ,
	const float endX,
	const float endZ,
	const double LOS_HEIGHT_TOLERANCE,
	const double startHeight,
	const double endHeight,
	const uint32_t index,
	const double ratio) const
{
	const double expectedHeight = startHeight + (endHeight - startHeight) * ratio;
	const float sampleX = static_cast<float>(startX + (endX - startX) * ratio);
	const float sampleZ = static_cast<float>(startZ + (endZ - startZ) * ratio);

	return std::abs(Effective_Height(index, sampleX, sampleZ) - expectedHeight) <= LOS_HEIGHT_TOLERANCE;
}

// 주요 호출 · CServerNavigation::Find_Path, CServerNavigation::Smooth_Path
bool CServerNavigation::Has_LineOfSight(
	const float startX, const float startZ, const float endX, const float endZ, const float startY) const
{
	if (const CServerNavigation* region = Select_Region(startX, startZ, startY))
	{
		return region->Has_LineOfSight(startX, startZ, endX, endZ, startY);
	}

	CNavigationQueryTimer queryTimer(m_PerformanceMetrics.LineOfSight);
	constexpr double LOS_HEIGHT_TOLERANCE = 1.000001;
	constexpr double CORNER_TOLERANCE = 0.000000000001;

	// 판단 1. 양 끝이 걸을 수 있는 점이고 동적 발판 전환도 허용돼야 직선 경로 후보가 된다. 벽이 없는 것만으로 보행 가능하다고 판단하지 않는다.
	if (!Is_PointWalkableExact(startX, startZ) || !Is_PointWalkableExact(endX, endZ) ||
		!Are_SupportTransitionsAllowed(startX, startZ, endX, endZ))
	{
		return false;
	}

	if (startX == endX && startZ == endZ)
	{
		return true;
	}

	// Traverse every crossed grid cell. Fixed-distance samples can skip the
	// arbitrarily short part of a segment that clips a blocked cell's corner.
	// Keep the same grid-coordinate rounding as Is_PointWalkableExact.
	const double gridStartX = (startX - m_fOriginX) / m_fCellSize;
	const double gridStartZ = (startZ - m_fOriginZ) / m_fCellSize;
	const double gridEndX = (endX - m_fOriginX) / m_fCellSize;
	const double gridEndZ = (endZ - m_fOriginZ) / m_fCellSize;
	int cellX = static_cast<int>(std::floor(gridStartX));
	int cellZ = static_cast<int>(std::floor(gridStartZ));
	const int endCellX = static_cast<int>(std::floor(gridEndX));
	const int endCellZ = static_cast<int>(std::floor(gridEndZ));
	const double deltaX = gridEndX - gridStartX;
	const double deltaZ = gridEndZ - gridStartZ;
	const int stepX = (deltaX > 0.0) - (deltaX < 0.0);
	const int stepZ = (deltaZ > 0.0) - (deltaZ < 0.0);
	const double infinity = (numeric_limits<double>::infinity)();
	const double deltaRatioX = 0 == stepX ? infinity : std::abs(1.0 / deltaX);
	const double deltaRatioZ = 0 == stepZ ? infinity : std::abs(1.0 / deltaZ);
	double nextRatioX =
		0 == stepX ? infinity : (static_cast<double>(cellX + (stepX > 0 ? 1 : 0)) - gridStartX) / deltaX;
	double nextRatioZ =
		0 == stepZ ? infinity : (static_cast<double>(cellZ + (stepZ > 0 ? 1 : 0)) - gridStartZ) / deltaZ;
	const double startHeight = Effective_Height(cellZ * m_iWidth + cellX, startX, startZ);
	const double endHeight = Effective_Height(endCellZ * m_iWidth + endCellX, endX, endZ);
	const bool followsXBoundary = 0 == stepX && gridStartX == std::floor(gridStartX);
	const bool followsZBoundary = 0 == stepZ && gridStartZ == std::floor(gridStartZ);

	double enteredRatio = 0.0;
	const uint64_t maximumVisits = static_cast<uint64_t>(m_iWidth) + m_iHeight + 1u;

	for (uint64_t visit = 0u; visit < maximumVisits; ++visit)
	{
		uint32_t current = 0u;
		const double exitedRatio = (std::min)(1.0, (std::min)(nextRatioX, nextRatioZ));

		if (!Resolve_ExactCell(cellX, cellZ, current) ||
			!Is_HeightMatched(
				startX,
				startZ,
				endX,
				endZ,
				LOS_HEIGHT_TOLERANCE,
				startHeight,
				endHeight,
				current,
				enteredRatio) ||
			!Is_HeightMatched(
				startX,
				startZ,
				endX,
				endZ,
				LOS_HEIGHT_TOLERANCE,
				startHeight,
				endHeight,
				current,
				exitedRatio))
		{
			return false;
		}

		// A segment along an internal grid edge also touches the cell on its
		// other side. Do not turn that edge into a shortcut beside a live wall.
		for (const auto& neighbor :
			 {pair{followsXBoundary && cellX > 0, current - 1u},
			  pair{followsZBoundary && cellZ > 0, current - m_iWidth}})
		{
			if (neighbor.first && (!Is_CellTraversalAllowed(current, neighbor.second) ||
								   !Is_HeightMatched(
									   startX,
									   startZ,
									   endX,
									   endZ,
									   LOS_HEIGHT_TOLERANCE,
									   startHeight,
									   endHeight,
									   neighbor.second,
									   enteredRatio) ||
								   !Is_HeightMatched(
									   startX,
									   startZ,
									   endX,
									   endZ,
									   LOS_HEIGHT_TOLERANCE,
									   startHeight,
									   endHeight,
									   neighbor.second,
									   exitedRatio)))
			{
				return false;
			}
		}

		if (cellX == endCellX && cellZ == endCellZ)
		{
			return true;
		}

		const bool crossesX = nextRatioX <= nextRatioZ + CORNER_TOLERANCE;
		const bool crossesZ = nextRatioZ <= nextRatioX + CORNER_TOLERANCE;
		uint32_t next = 0u;

		if (!Resolve_ExactCell(cellX + (crossesX ? stepX : 0), cellZ + (crossesZ ? stepZ : 0), next) ||
			!Is_CellTraversalAllowed(current, next))
		{
			return false;
		}

		// 판단 2. 시야선이 X와 Z 격자선을 동시에 건너면 두 옆 셀도 확인한다. 대각선 끝 셀만 보고 막힌 두 모서리 사이를 통과시키지 않는다.
		if (crossesX && crossesZ)
		{
			uint32_t sideX = 0u;
			uint32_t sideZ = 0u;

			if (!Resolve_ExactCell(cellX + stepX, cellZ, sideX) || !Resolve_ExactCell(cellX, cellZ + stepZ, sideZ) ||
				!Is_CellTraversalAllowed(current, sideX) || !Is_CellTraversalAllowed(current, sideZ) ||
				!Is_CellTraversalAllowed(sideX, next) || !Is_CellTraversalAllowed(sideZ, next) ||
				!Is_HeightMatched(
					startX,
					startZ,
					endX,
					endZ,
					LOS_HEIGHT_TOLERANCE,
					startHeight,
					endHeight,
					sideX,
					exitedRatio) ||
				!Is_HeightMatched(
					startX,
					startZ,
					endX,
					endZ,
					LOS_HEIGHT_TOLERANCE,
					startHeight,
					endHeight,
					sideZ,
					exitedRatio))
			{
				return false;
			}
		}

		if (crossesX)
		{
			cellX += stepX;
			nextRatioX += deltaRatioX;
		}

		if (crossesZ)
		{
			cellZ += stepZ;
			nextRatioZ += deltaRatioZ;
		}

		enteredRatio = exitedRatio;
	}

	return false;
}

// 주요 호출 · CServerNavigation::Are_SupportTransitionsAllowed, CServerNavigation::Is_CellTraversalAllowed
bool CServerNavigation::Is_HeightTransitionAllowed(const float fromY, const float toY) const
{
	// 판단 1. 어느 쪽의 높이라도 유한하지 않으면 실제 단차를 계산할 수 없다. 그런 지점 사이의 이동은 허용하지 않는다.
	if (!std::isfinite(fromY) || !std::isfinite(toY))
	{
		return false;
	}

	return m_fMaximumTraversalStepHeight <= 0.f || std::abs(toY - fromY) <= m_fMaximumTraversalStepHeight + 0.000001f;
}

// 주요 호출 · CGameRoom::Resolve_ValtanGrabSlamGround(GameRoom_BossStageActions.cpp), CGameRoom::Prepare_ArenaEjection(GameRoom_PlayerSimulation.cpp)
float CServerNavigation::Get_CellSize() const
{
	float cellSize = m_fCellSize;

	// 판단 1. 한 지역 안의 더 작은 셀도 이동 표본 간격을 제한한다. 부모와 모든 하위 영역 중 가장 작은 셀 크기를 반환한다.
	for (const CServerNavigation& region : m_Regions)
	{
		cellSize = (std::min)(cellSize, region.m_fCellSize);
	}

	return cellSize;
}

// 호출 · CGameRoom::Apply_DebugMarioJump(GameRoom_KoukuPlayerCommands.cpp), CGameRoom::Broadcast_WorldSnapshot(GameRoom_Replication.cpp)
bool CServerNavigation::Is_InSameDetailRegion(
	const float x, const float z, const float otherX, const float otherZ) const
{
	const CServerNavigation* region = Select_Region(x, z);

	return nullptr != region && region == Select_Region(otherX, otherZ);
}

// 주요 호출 · CGameRoom::Resolve_ValtanGrabSlamGround(GameRoom_BossStageActions.cpp), CGameRoom::Apply_DebugMarioJump(GameRoom_KoukuPlayerCommands.cpp)
bool CServerNavigation::Is_InSameNavigationGrid(
	const float x, const float z, const float otherX, const float otherZ) const
{
	const CServerNavigation* region = Select_Region(x, z);

	// 판단 1. 두 점이 다른 하위 격자를 선택하면 XZ가 가까워도 같은 탐색 공간이 아니다. 둘 다 부모에 속할 때는 부모 경계 안에 있는지도 본다.
	if (region != Select_Region(otherX, otherZ))
	{
		return false;
	}

	return nullptr != region || (Contains_Point(x, z) && Contains_Point(otherX, otherZ));
}

// 주요 호출 · CGameRoom::Is_MaharakaWaterpangArmed(GameRoom_PartyWorld.cpp), CGameRoom::Update_MaharakaWaterpangHazards(GameRoom_PartyWorld.cpp)
bool CServerNavigation::Is_PointWalkableInRegion(
	const string& regionId, const float x, const float z, const float hintY) const
{
	const CServerNavigation* region = Select_Region(x, z, hintY);

	return nullptr != region && region->m_strRegionId == regionId && region->Is_PointWalkableExact(x, z, hintY);
}

// 주요 호출 · CServerNavigation::Find_Path, CServerNavigation::Find_PathToReachablePointWithinRadius
bool CServerNavigation::Resolve_Cell(const float x, const float z, uint32_t& outIndex) const
{
	if (!Is_Loaded() || !std::isfinite(x) || !std::isfinite(z))
	{
		return false;
	}

	const int centerX = static_cast<int>(std::floor((x - m_fOriginX) / m_fCellSize));
	const int centerZ = static_cast<int>(std::floor((z - m_fOriginZ) / m_fCellSize));
	constexpr int MAX_PROJECTION_RADIUS = 12;
	float nearestDistanceSquared = (numeric_limits<float>::max)();
	bool found = false;

	// 판단 1. 원래 좌표에서 해석할 수 없는 보행 셀은 주변 반경을 점차 늘려 찾는다. 제한 거리 밖의 먼 셀을 같은 이동의 끝점으로 삼지 않는다.
	for (int radius = 0; radius <= MAX_PROJECTION_RADIUS; ++radius)
	{
		for (int dz = -radius; dz <= radius; ++dz)
		{
			for (int dx = -radius; dx <= radius; ++dx)
			{
				if (radius != 0 && std::abs(dx) != radius && std::abs(dz) != radius)
				{
					continue;
				}

				const int cellX = centerX + dx;
				const int cellZ = centerZ + dz;

				if (cellX < 0 || cellZ < 0 || cellX >= static_cast<int>(m_iWidth) ||
					cellZ >= static_cast<int>(m_iHeight))
				{
					continue;
				}

				const uint32_t index = static_cast<uint32_t>(cellZ * static_cast<int>(m_iWidth) + cellX);

				if (!Is_CellWalkable(index))
				{
					continue;
				}

				const SERVER_NAV_POINT point = Cell_ToPoint(index);
				const float deltaX = point.x - x;
				const float deltaZ = point.z - z;
				const float distanceSquared = deltaX * deltaX + deltaZ * deltaZ;

				if (distanceSquared < nearestDistanceSquared)
				{
					nearestDistanceSquared = distanceSquared;
					outIndex = index;
					found = true;
				}
			}
		}

		if (found)
		{
			return true;
		}
	}

	return false;
}

// 주요 호출 · CServerNavigation::Find_Path, CServerNavigation::Find_PathToReachablePointWithinRadius
LostArk::Server::SERVER_NAV_POINT CServerNavigation::Cell_ToPoint(const uint32_t index) const
{
	const uint32_t x = index % m_iWidth;
	const uint32_t z = index / m_iWidth;
	const float worldX = m_fOriginX + (static_cast<float>(x) + 0.5f) * m_fCellSize;
	const float worldZ = m_fOriginZ + (static_cast<float>(z) + 0.5f) * m_fCellSize;

	return {worldX, Effective_Height(index, worldX, worldZ), worldZ};
}

// 주요 호출 · CServerNavigation::Cell_ToPoint, CServerNavigation::Has_LineOfSight
float CServerNavigation::Effective_Height(const uint32_t index, const float x, const float z) const
{
	float height = m_Heights[index];

	if (!Is_CellWalkable(index))
	{
		return height;
	}

	// 판단 1. 보행 셀 위에 동적 발판이 겹치면 기본 지면과 표면 높이 중 높은 쪽을 쓴다. 위에 서 있는 플레이어를 지면 아래로 보내지 않게 한다.
	for (const auto& surface : m_RuntimeSupportSurfaces)
	{
		if (surface.Contains_PointXZ(x, z))
		{
			height = (std::max)(height, surface.fHeightY);
		}
	}

	return height;
}

// 주요 호출 · CServerNavigation::Has_LineOfSight, CServerNavigation::Is_CellTraversalAllowed
bool CServerNavigation::Are_SupportTransitionsAllowed(
	const float startX, const float startZ, const float endX, const float endZ) const
{
	// 판단 1. 동적 지지면이 없거나 단차 제한이 꺼져 있으면 그 경계에서 거절할 이유가 없다. 지지면 경계 샘플링 없이 이동을 계속한다.
	if (m_RuntimeSupportSurfaces.empty() || m_fMaximumTraversalStepHeight <= 0.f)
	{
		return true;
	}

	const double dx = static_cast<double>(endX) - startX, dz = static_cast<double>(endZ) - startZ;
	const double lengthSquared = dx * dx + dz * dz;

	if (lengthSquared <= 1.e-16)
	{
		return true;
	}

	// Exact circle crossings also catch a tall, narrow floor entirely inside one base cell.
	for (const auto& surface : m_RuntimeSupportSurfaces)
	{
		const double x = static_cast<double>(startX) - surface.fCenterX;
		const double z = static_cast<double>(startZ) - surface.fCenterZ;
		const double b = 2.0 * (x * dx + z * dz);
		const double c = x * x + z * z - static_cast<double>(surface.fRadiusM) * surface.fRadiusM;
		const double discriminant = b * b - 4.0 * lengthSquared * c;

		if (discriminant <= 0.0)
		{
			continue;
		}

		const double root = std::sqrt(discriminant);

		for (const double t : {(-b - root) / (2.0 * lengthSquared), (-b + root) / (2.0 * lengthSquared)})
		{
			if (t < 0.0 || t > 1.0)
			{
				continue;
			}

			const double epsilon = (std::min)(0.0001, 0.001 / std::sqrt(lengthSquared));
			const double before = (std::max)(0.0, t - epsilon), after = (std::min)(1.0, t + epsilon);
			SERVER_NAV_POINT first{}, second{};

			if (!Sample_Position(
					static_cast<float>(startX + dx * before),
					static_cast<float>(startZ + dz * before),
					first) ||
				!Sample_Position(
					static_cast<float>(startX + dx * after),
					static_cast<float>(startZ + dz * after),
					second) ||
				!Is_HeightTransitionAllowed(first.y, second.y))
			{
				return false;
			}
		}
	}

	return true;
}

// 주요 호출 · CServerNavigation::Effective_Height, CServerNavigation::Is_CellTraversalAllowed
bool CServerNavigation::Is_CellWalkable(const uint32_t index) const
{
	return index < m_Walkable.size() && 0u != m_Walkable[index] && index < m_BlockCounts.size() &&
		   0u == m_BlockCounts[index];
}

// 주요 호출 · CServerNavigation::Find_Path, CServerNavigation::Find_PathToReachablePointWithinRadius
bool CServerNavigation::Is_CellTraversalAllowed(const uint32_t fromIndex, const uint32_t toIndex) const
{
	// 판단 1. 출발·도착 셀이 모두 열려 있어야 이웃 간 이동이 가능하다. 막힌 셀로 들어가거나 그 셀을 통해 빠져나가는 간선을 만들지 않는다.
	if (!Is_CellWalkable(fromIndex) || !Is_CellWalkable(toIndex))
	{
		return false;
	}

	const auto from = Cell_ToPoint(fromIndex), to = Cell_ToPoint(toIndex);

	return Is_HeightTransitionAllowed(from.y, to.y) && Are_SupportTransitionsAllowed(from.x, from.z, to.x, to.z);
}

// 주요 호출 · CServerNavigation::Get_WalkableHeightAt, CServerNavigation::Is_InSameNavigationGrid
bool CServerNavigation::Contains_Point(const float x, const float z) const
{
	return Is_Loaded() && std::isfinite(x) && std::isfinite(z) && x >= m_fOriginX && z >= m_fOriginZ &&
		   x < m_fOriginX + static_cast<float>(m_iWidth) * m_fCellSize &&
		   z < m_fOriginZ + static_cast<float>(m_iHeight) * m_fCellSize;
}

// 호출 · CServerNavigation::Load_Regions
bool CServerNavigation::Overlaps_Grid(const CServerNavigation& other) const
{
	const float maxX = m_fOriginX + static_cast<float>(m_iWidth) * m_fCellSize;
	const float maxZ = m_fOriginZ + static_cast<float>(m_iHeight) * m_fCellSize;
	const float otherMaxX = other.m_fOriginX + static_cast<float>(other.m_iWidth) * other.m_fCellSize;
	const float otherMaxZ = other.m_fOriginZ + static_cast<float>(other.m_iHeight) * other.m_fCellSize;

	return m_fOriginX < otherMaxX && other.m_fOriginX < maxX && m_fOriginZ < otherMaxZ && other.m_fOriginZ < maxZ;
}

bool CServerNavigation::Scan_AmbiguousLayerOverlap(
	const float minimumSeparation, const CServerNavigation& from, const CServerNavigation& to, string& detail)
{
	for (uint32_t cellZ = 0u; cellZ < from.m_iHeight; ++cellZ)
	{
		const float centerZ = from.m_fOriginZ + (static_cast<float>(cellZ) + 0.5f) * from.m_fCellSize;

		// 판단 1. 셀 중심의 XZ를 다른 층의 격자에 대조해 겹침을 찾는다. 걸을 수 없는 셀은 플레이어가 두 층 중 어느 곳에 있는지 혼동할 위치에서 제외한다.
		for (uint32_t cellX = 0u; cellX < from.m_iWidth; ++cellX)
		{
			const uint32_t index = cellZ * from.m_iWidth + cellX;

			if (0u == from.m_Walkable[index])
			{
				continue;
			}

			const float centerX = from.m_fOriginX + (static_cast<float>(cellX) + 0.5f) * from.m_fCellSize;
			float otherY = 0.f;

			if (!to.Get_WalkableHeightAt(centerX, centerZ, otherY))
			{
				continue;
			}

			const float separation = std::abs(from.m_Heights[index] - otherY);

			if (separation < minimumSeparation)
			{
				detail = "ground at x=" + std::to_string(centerX) + " z=" + std::to_string(centerZ) + " is " +
						 std::to_string(from.m_Heights[index]) + " and " + std::to_string(otherY) + ", only " +
						 std::to_string(separation) + " m apart, need at least " + std::to_string(minimumSeparation) +
						 " m";
				return true;
			}
		}
	}

	return false;
}

// 호출 · CServerNavigation::Load_Regions
bool CServerNavigation::Find_AmbiguousLayerOverlap(const CServerNavigation& other, string& outDetail) const
{
	constexpr float LAYER_MINIMUM_SEPARATION = 2.f;
	const float minimumSeparation =
		(std::max)(LAYER_MINIMUM_SEPARATION,
				   2.f * (std::max)(m_fMaximumTraversalStepHeight, other.m_fMaximumTraversalStepHeight));

	return Scan_AmbiguousLayerOverlap(minimumSeparation, *this, other, outDetail) ||
		   Scan_AmbiguousLayerOverlap(minimumSeparation, other, *this, outDetail);
}

NS_END

/* Ties the destruction descriptor's ground-removal claim to the navigation
data that owns the cells. It is the only place the two documents are
cross-checked, and it fails the room instead of leaving a hole nobody can
fall into. */
NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::CGameRoom(GameRoom.cpp)
bool CServerNavigation::Set_VoidConditions(const set<string>& conditionIds, string& outStatus)
{
	if (!Is_Loaded())
	{
		outStatus = "Server navigation is not loaded";
		return false;
	}

	// 판단 1. 존재하지 않는 낙하 조건 ID는 현재 격자와 대응시킬 수 없다. 모든 조건을 확인한 뒤에만 실제 상태를 바꾼다.
	for (const string& conditionId : conditionIds)
	{
		if (!m_ConditionValues.contains(conditionId))
		{
			outStatus = "Unknown navigation void condition: " + conditionId;
			return false;
		}

		bool hasRegion = false;

		for (const RUNTIME_BLOCKER_REGION& region : m_RuntimeBlockerRegions)
		{
			if (region.strConditionId != conditionId)
			{
				continue;
			}

			hasRegion = true;

			/* A hole appears when the condition becomes true. A region with the
			opposite polarity is an obstacle that the same condition clears, and
			calling it a hole would drop players into standing geometry. */
			if (!region.bActivateWhenConditionTrue)
			{
				outStatus = "Navigation void condition has obstacle polarity: " + conditionId;
				return false;
			}
		}

		if (!hasRegion)
		{
			outStatus = "Navigation void condition owns no region: " + conditionId;
			return false;
		}
	}

	m_VoidConditionIds = conditionIds;
	Rebuild_InitialRuntimeBlockers();
	outStatus = "Navigation void conditions accepted: " + std::to_string(m_VoidConditionIds.size());

	return true;
}

// 호출 · CServerNavigation::Is_PointInVoidRegion, CServerNavigation::Sample_SurfacePosition
bool CServerNavigation::Is_CellVoid(const uint32_t index) const
{
	return index < m_VoidCounts.size() && 0u != m_VoidCounts[index];
}

NS_END

/* A collapsed sector marks its cells blocked and void on the same edge, so
the projecting Resolve_Cell would answer with the nearest surviving floor and
no body could ever be reported over a hole. The fall query reads the cell the
body actually occupies, the same exact rule Is_PointWalkableExact uses. */
NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Update_PlayerFall(GameRoom_PlayerSimulation.cpp), CValtanBrain::Update(ValtanBrain.cpp)
bool CServerNavigation::Is_PointInVoidRegion(const float x, const float z) const
{
	if (const CServerNavigation* region = Select_Region(x, z))
	{
		return region->Is_PointInVoidRegion(x, z);
	}

	// 판단 1. 낙하 영역 판단은 매핑 가능한 셀에서만 유효하다. 격자 밖이나 비유한 좌표를 낙하 지형으로 오인하지 않는다.
	if (!Is_Loaded() || !std::isfinite(x) || !std::isfinite(z) || x < m_fOriginX || z < m_fOriginZ ||
		x >= m_fOriginX + static_cast<float>(m_iWidth) * m_fCellSize ||
		z >= m_fOriginZ + static_cast<float>(m_iHeight) * m_fCellSize)
	{
		return false;
	}

	const uint32_t cellX = static_cast<uint32_t>(std::floor((x - m_fOriginX) / m_fCellSize));
	const uint32_t cellZ = static_cast<uint32_t>(std::floor((z - m_fOriginZ) / m_fCellSize));

	return Is_CellVoid(cellZ * m_iWidth + cellX);
}

NS_END
