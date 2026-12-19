#include "NavGridPaintDocument.h"
#include "Client_StdDefines.h"

static constexpr const char* SOURCE_MAGIC = "LOSTARK_NAVGRID_SOURCE";
static constexpr const char* PAINT_MAGIC = "LOSTARK_NAVGRID_PAINT";
static constexpr uint32_t LEGACY_SOURCE_VERSION = 1;
static constexpr uint32_t SOURCE_VERSION = 2;
static constexpr uint32_t LEGACY_PAINT_VERSION = 1;
static constexpr uint32_t WALKABILITY_PAINT_VERSION = 2;
static constexpr uint32_t PAINT_VERSION = 3;

// 호출 위치 · CNavGridPaintDocument::Load
// 셀 높이 편집값의 절대 차이가 0.000001 이하이면 수치 변경으로 보지 않는다.
static bool_t IsSameFloat(f32_t left, f32_t right)
{
	return std::fabs(left - right) <= 0.000001f;
}

/* A bake ray that slips through a floor crack leaves the cell it crossed
with no surface at all. WALKABLE paint declares such a cell ordinary floor,
so it also has to carry the level of the ground around it. This mirrors the
same rule in Publish-ServerNavigation.ps1 exactly: the Map Tool has to admit
every paint document the publisher admits, or an Area becomes uneditable the
moment a seam is healed. The level is the median of the baked ground in the
ring rather than a unanimous vote, because a seam runs as a line and its own
cells sit next to each other. At least five of the eight neighbours must
carry a baked surface and three quarters of those must land on the median,
so a cell standing in genuinely varied ground - a ramp, a ledge, a stair -
never qualifies. The caller passes the baked snapshot so the result cannot
depend on the order the paint rows happen to appear in. */
static constexpr f32_t SEAM_HEIGHT_TOLERANCE = 0.5f;

// 호출 위치 · CNavGridPaintDocument::Load
// ring.size() 값이 5u 미만인 경우 false를 반환한다. median 값을 인자 outHeight에 기록한다. ring 항목을 정렬해 후속 작업에 넘긴다.
static bool_t Try_ResolveSeamHeight(
	const vector<Client::NAV_SOURCE_CELL>& bakedCells,
	const uint32_t width,
	const uint32_t height,
	const int32_t cellX,
	const int32_t cellZ,
	f32_t& outHeight)
{
	// 판단 1. 이음새 높이는 주변 셀로 복원한다. 가장자리에서는 이웃 인덱스가 격자 밖으로 나가므로 먼저 중심 셀의 위치를 제한한다.
	if (cellX <= 0 || cellZ <= 0 || cellX >= static_cast<int32_t>(width) - 1 ||
		cellZ >= static_cast<int32_t>(height) - 1)
	{
		return false;
	}

	vector<f32_t> ring;
	ring.reserve(8);

	for (int32_t offsetZ = -1; offsetZ <= 1; ++offsetZ)
	{
		for (int32_t offsetX = -1; offsetX <= 1; ++offsetX)
		{
			if (0 == offsetX && 0 == offsetZ)
			{
				continue;
			}

			const uint32_t ringIndex =
				static_cast<uint32_t>((cellZ + offsetZ) * static_cast<int32_t>(width) + (cellX + offsetX));

			if (bakedCells[ringIndex].surfaceResolved)
			{
				ring.push_back(bakedCells[ringIndex].height);
			}
		}
	}

	if (ring.size() < 5u)
	{
		return false;
	}

	std::sort(ring.begin(), ring.end());

	const size_t ringCount = ring.size();
	const f32_t median =
		1u == ringCount % 2u ? ring[ringCount / 2u] : (ring[ringCount / 2u - 1u] + ring[ringCount / 2u]) * 0.5f;
	size_t onMedian = 0;

	for (const f32_t sample : ring)
	{
		if (std::fabs(sample - median) <= SEAM_HEIGHT_TOLERANCE)
		{
			++onMedian;
		}
	}

	if (onMedian < (3u * ringCount + 3u) / 4u)
	{
		return false;
	}

	outHeight = median;

	return true;
}

// 호출 위치 · CNavGridPaintDocument::Load
// desc.position.x, desc.position.y, desc.position.z, desc.size.x 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t IsValidBakeDesc(const Client::NAVGRID_BAKE_DESC& desc)
{
	return desc.isReady && std::isfinite(desc.position.x) && std::isfinite(desc.position.y) &&
		   std::isfinite(desc.position.z) && std::isfinite(desc.size.x) && std::isfinite(desc.size.y) &&
		   std::isfinite(desc.size.z) && desc.size.x >= 0.1f && desc.size.y >= 0.1f && desc.size.z >= 0.1f &&
		   std::isfinite(desc.yawDegrees) && std::isfinite(desc.cellSize) && desc.cellSize >= 0.05f &&
		   desc.cellSize <= 10.f && std::isfinite(desc.maxSlopeDegrees) && desc.maxSlopeDegrees >= 0.f &&
		   desc.maxSlopeDegrees < 90.f;
}

// 대표 호출 위치 · CNavGridPaintDocument::Load
// pendingCells가 비어 있는 경우 false를 반환한다.
static bool_t Build_OverlayHeights(
	const Client::NAVGRID_AUTHORING_DESC& desc,
	const vector<Client::NAV_SOURCE_CELL>& sourceCells,
	const vector<Client::NAVGRID_PAINT_OVERRIDE>& cellOverrides,
	vector<f32_t>& outOverlayHeights)
{
	const uint64_t expectedCellCount = static_cast<uint64_t>(desc.width) * desc.height;

	if (0 == expectedCellCount || expectedCellCount != sourceCells.size() || expectedCellCount != cellOverrides.size())
	{
		return false;
	}

	outOverlayHeights.assign(sourceCells.size(), 0.f);
	vector<uint8_t> heightResolved(sourceCells.size(), 0);
	vector<uint32_t> pendingCells;
	pendingCells.reserve(sourceCells.size());

	auto seedResolvedCells = [&](bool_t walkableOnly)
	{
		for (uint32_t index = 0; index < sourceCells.size(); ++index)
		{
			if (!sourceCells[index].surfaceResolved)
			{
				continue;
			}

			const bool_t isWalkable = Client::NAVGRID_PAINT_OVERRIDE::FORCE_WALKABLE == cellOverrides[index] ||
									  (Client::NAVGRID_PAINT_OVERRIDE::FORCE_BLOCKED != cellOverrides[index] &&
									   sourceCells[index].baseWalkable);

			if (walkableOnly && !isWalkable)
			{
				continue;
			}

			outOverlayHeights[index] = sourceCells[index].height;
			heightResolved[index] = 1;
			pendingCells.push_back(index);
		}
	};

	seedResolvedCells(true);

	if (pendingCells.empty())
	{
		seedResolvedCells(false);
	}

	// 판단 1. pendingCells에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (pendingCells.empty())
	{
		return false;
	}

	constexpr int32_t NEIGHBOR_OFFSETS[8][2] = {
		{-1, -1},
		{0, -1},
		{1, -1},
		{-1, 0},
		{1, 0},
		{-1, 1},
		{0, 1},
		{1, 1},
	};

	for (size_t readIndex = 0; readIndex < pendingCells.size(); ++readIndex)
	{
		const uint32_t sourceIndex = pendingCells[readIndex];
		const int32_t sourceX = static_cast<int32_t>(sourceIndex % desc.width);
		const int32_t sourceZ = static_cast<int32_t>(sourceIndex / desc.width);

		// 판단 2. pendingCells에 넣을 값은 NEIGHBOR_OFFSETS의 각 항목에서 가져온다.
		for (const auto& offset : NEIGHBOR_OFFSETS)
		{
			const int32_t neighborX = sourceX + offset[0];
			const int32_t neighborZ = sourceZ + offset[1];

			if (neighborX < 0 || neighborZ < 0 || neighborX >= static_cast<int32_t>(desc.width) ||
				neighborZ >= static_cast<int32_t>(desc.height))
			{
				continue;
			}

			const uint32_t neighborIndex =
				static_cast<uint32_t>(neighborZ) * desc.width + static_cast<uint32_t>(neighborX);

			if (0 != heightResolved[neighborIndex])
			{
				continue;
			}

			heightResolved[neighborIndex] = 1;
			outOverlayHeights[neighborIndex] = outOverlayHeights[sourceIndex];
			pendingCells.push_back(neighborIndex);
		}
	}

	return pendingCells.size() == sourceCells.size();
}

// 대표 호출 위치 · CNavGridPaintDocument::Save_Paint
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

// 대표 호출 위치 · CNavGridPaintDocument::Save_Paint
// temporary 경로의 파일을 지운다. 삭제 오류는 error_code로 받아 예외가 정리 경로 밖으로 전파되지 않게 한다.
static void Remove_TemporaryFile(const std::filesystem::path& temporary)
{
	error_code error;
	std::filesystem::remove(temporary, error);
}

NS_BEGIN(Client)
// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
// sourcePath 경로를 바이너리 스트림 source으로 열어 읽는다. overrideName가 "BLOCKED"인 분기에서는 overrideState에 NAVGRID_PAINT_OVERRIDE::FORCE_BLOCKED를 기록한다.
bool_t CNavGridPaintDocument::Load(
	const std::filesystem::path& sourcePath, const std::filesystem::path& paintPath, string& outStatus)
{
	ifstream source(sourcePath, std::ios::binary);

	if (!source)
	{
		outStatus = "Could not open NavGrid source: " + sourcePath.string();
		return false;
	}

	string sourceMagic;
	uint32_t sourceVersion = {};
	NAVGRID_AUTHORING_DESC stagedDesc;
	uint64_t declaredCellCount = {};

	// 판단 1. stagedDesc.cellSize가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	// 실패 조건 1. 파일 헤더의 매직·버전과 셀 규격을 순서대로 읽을 수 있어야 한다.
	// 실패 조건 2. 격자 크기와 유한한 원점이 맞아야 뒤 셀의 좌표를 해석할 수 있다.
	if (!(source >> sourceMagic >> sourceVersion >> std::quoted(stagedDesc.areaId) >> stagedDesc.width >>
		  stagedDesc.height >> stagedDesc.cellSize >> stagedDesc.originX >> stagedDesc.originZ) ||
		sourceMagic != SOURCE_MAGIC || (sourceVersion != LEGACY_SOURCE_VERSION && sourceVersion != SOURCE_VERSION) ||
		stagedDesc.areaId.empty() || 0 == stagedDesc.width || 0 == stagedDesc.height ||
		!std::isfinite(stagedDesc.cellSize) || stagedDesc.cellSize <= 0.f || !std::isfinite(stagedDesc.originX) ||
		!std::isfinite(stagedDesc.originZ))
	{
		outStatus = "NavGrid source header is invalid";
		return false;
	}

	if (SOURCE_VERSION == sourceVersion)
	{
		uint32_t isReady = {};

		// 실패 조건 1. 베이크 설정은 정해진 순서의 수치로 읽혀야 한다.
		// 실패 조건 2. 준비 플래그는 지원하는 값만 허용하며 잘린 설정을 유효한 베이크 결과로 채택하지 않는다.
		if (!(source >> stagedDesc.bake.position.x >> stagedDesc.bake.position.y >> stagedDesc.bake.position.z >>
			  stagedDesc.bake.size.x >> stagedDesc.bake.size.y >> stagedDesc.bake.size.z >>
			  stagedDesc.bake.yawDegrees >> stagedDesc.bake.maxSlopeDegrees >> isReady >> declaredCellCount) ||
			isReady > 1)
		{
			outStatus = "NavGrid source bake settings are invalid";
			return false;
		}

		stagedDesc.bake.cellSize = stagedDesc.cellSize;
		stagedDesc.bake.isReady = 0 != isReady;

		if (!IsValidBakeDesc(stagedDesc.bake))
		{
			outStatus = "NavGrid source bake settings are invalid";
			return false;
		}
	}
	else if (!(source >> declaredCellCount))
	{
		outStatus = "NavGrid source cell count is missing";
		return false;
	}

	const uint64_t cellCount64 = static_cast<uint64_t>(stagedDesc.width) * stagedDesc.height;

	if (0 == cellCount64 || cellCount64 > MAX_CELL_COUNT || cellCount64 != declaredCellCount)
	{
		outStatus = "NavGrid source cell count is invalid";
		return false;
	}

	const uint32_t cellCount = static_cast<uint32_t>(cellCount64);
	vector<NAV_SOURCE_CELL> stagedSourceCells(cellCount);
	vector<uint8_t> stagedSeen(cellCount, 0);

	for (uint32_t row = 0; row < cellCount; ++row)
	{
		int32_t cellX = {};
		int32_t cellZ = {};
		uint32_t surfaceResolved = {};
		uint32_t baseWalkable = {};
		f32_t height = {};

		// 실패 조건 1. 셀 행에서 좌표·표면 상태·높이를 원래 순서로 추출해야 한다.
		// 실패 조건 2. 셀 좌표와 상태 범위, 유한한 높이를 검증한 행만 격자에 넣는다.
		if (!(source >> cellX >> cellZ >> surfaceResolved) ||
			(SOURCE_VERSION == sourceVersion && !(source >> baseWalkable)) || !(source >> height) || cellX < 0 ||
			cellZ < 0 || cellX >= static_cast<int32_t>(stagedDesc.width) ||
			cellZ >= static_cast<int32_t>(stagedDesc.height) || surfaceResolved > 1 || baseWalkable > 1 ||
			baseWalkable > surfaceResolved || !std::isfinite(height))
		{
			outStatus = "NavGrid source row is invalid";
			return false;
		}

		const uint32_t index = static_cast<uint32_t>(cellZ) * stagedDesc.width + static_cast<uint32_t>(cellX);

		if (0 != stagedSeen[index])
		{
			outStatus = "NavGrid source has duplicate cells";
			return false;
		}

		stagedSeen[index] = 1;
		stagedSourceCells[index].surfaceResolved = 0 != surfaceResolved;
		stagedSourceCells[index].baseWalkable =
			SOURCE_VERSION == sourceVersion ? 0 != baseWalkable : 0 != surfaceResolved;
		stagedSourceCells[index].height = 0 != surfaceResolved ? height : 0.f;
	}

	if (LEGACY_SOURCE_VERSION == sourceVersion)
	{
		f32_t minimumHeight = (numeric_limits<f32_t>::max)();
		f32_t maximumHeight = -(numeric_limits<f32_t>::max)();

		for (const NAV_SOURCE_CELL& cell : stagedSourceCells)
		{
			if (!cell.surfaceResolved)
			{
				continue;
			}

			minimumHeight = (std::min)(minimumHeight, cell.height);
			maximumHeight = (std::max)(maximumHeight, cell.height);
		}

		stagedDesc.bake.position.x =
			stagedDesc.originX + static_cast<f32_t>(stagedDesc.width) * stagedDesc.cellSize * 0.5f;
		stagedDesc.bake.position.z =
			stagedDesc.originZ + static_cast<f32_t>(stagedDesc.height) * stagedDesc.cellSize * 0.5f;
		stagedDesc.bake.size.x = static_cast<f32_t>(stagedDesc.width) * stagedDesc.cellSize;
		stagedDesc.bake.size.z = static_cast<f32_t>(stagedDesc.height) * stagedDesc.cellSize;
		stagedDesc.bake.cellSize = stagedDesc.cellSize;
		stagedDesc.bake.maxSlopeDegrees = 50.f;
		stagedDesc.bake.yawDegrees = 0.f;
		stagedDesc.bake.isReady = true;

		if (minimumHeight <= maximumHeight)
		{
			constexpr f32_t verticalMargin = 2.f;
			stagedDesc.bake.position.y = (minimumHeight + maximumHeight) * 0.5f;
			stagedDesc.bake.size.y = (maximumHeight - minimumHeight) + verticalMargin * 2.f;
		}
	}

	source >> std::ws;

	if (source.peek() != std::char_traits<char>::eof())
	{
		outStatus = "NavGrid source has trailing data";
		return false;
	}

	vector<NAVGRID_PAINT_OVERRIDE> stagedCellOverrides(cellCount, NAVGRID_PAINT_OVERRIDE::INHERIT);
	vector<f32_t> stagedCellHeightOverrides(cellCount, (numeric_limits<f32_t>::quiet_NaN)());

	/* Frozen before any override is applied so a seam heal always reads the
	bake, never a value an earlier paint row already wrote. */
	const vector<NAV_SOURCE_CELL> bakedSourceCells = stagedSourceCells;
	error_code existsError;
	const bool_t paintExists = std::filesystem::exists(paintPath, existsError);

	if (existsError)
	{
		outStatus = "Could not inspect NavGrid paint file";
		return false;
	}

	if (paintExists)
	{
		ifstream paint(paintPath, std::ios::binary);
		string paintMagic;
		uint32_t paintVersion = {};
		string paintAreaId;
		uint32_t paintWidth = {};
		uint32_t paintHeight = {};
		f32_t paintCellSize = {};
		f32_t paintOriginX = {};
		f32_t paintOriginZ = {};
		uint64_t overrideCount = {};

		// 실패 조건 1. 페인트 헤더가 같은 영역과 그리드 규격을 가리켜야 한다.
		// 실패 조건 2. 오버라이드 개수가 실제 셀 수를 넘으면 원본과 대응할 수 없는 편집 데이터다.
		if (!paint ||
			!(paint >> paintMagic >> paintVersion >> std::quoted(paintAreaId) >> paintWidth >> paintHeight >>
			  paintCellSize >> paintOriginX >> paintOriginZ >> overrideCount) ||
			paintMagic != PAINT_MAGIC ||
			(paintVersion != LEGACY_PAINT_VERSION && paintVersion != WALKABILITY_PAINT_VERSION &&
			 paintVersion != PAINT_VERSION) ||
			paintAreaId != stagedDesc.areaId || paintWidth != stagedDesc.width || paintHeight != stagedDesc.height ||
			!IsSameFloat(paintCellSize, stagedDesc.cellSize) || !IsSameFloat(paintOriginX, stagedDesc.originX) ||
			!IsSameFloat(paintOriginZ, stagedDesc.originZ) || overrideCount > cellCount)
		{
			outStatus = "NavGrid paint header does not match source";
			return false;
		}

		string ignoredHeaderRemainder;
		std::getline(paint, ignoredHeaderRemainder);
		vector<uint8_t> stagedPaintSeen(cellCount, 0u);

		for (uint64_t row = 0; row < overrideCount; ++row)
		{
			string rowText;

			if (!std::getline(paint, rowText))
			{
				outStatus = "NavGrid paint row is missing";
				return false;
			}

			istringstream rowInput(rowText);
			int32_t cellX = {};
			int32_t cellZ = {};
			string overrideName;

			if (!(rowInput >> cellX >> cellZ) || (PAINT_VERSION == paintVersion && !(rowInput >> overrideName)) ||
				(WALKABILITY_PAINT_VERSION == paintVersion && !(rowInput >> overrideName)) || cellX < 0 || cellZ < 0 ||
				cellX >= static_cast<int32_t>(stagedDesc.width) || cellZ >= static_cast<int32_t>(stagedDesc.height))
			{
				outStatus = "NavGrid paint row is invalid";
				return false;
			}

			const uint32_t index = static_cast<uint32_t>(cellZ) * stagedDesc.width + static_cast<uint32_t>(cellX);

			if (0u != stagedPaintSeen[index])
			{
				outStatus = "NavGrid paint has duplicate cells";
				return false;
			}

			stagedPaintSeen[index] = 1u;

			NAVGRID_PAINT_OVERRIDE overrideState = NAVGRID_PAINT_OVERRIDE::FORCE_BLOCKED;
			bool_t hasExplicitHeight = false;
			f32_t explicitHeight = {};

			if (WALKABILITY_PAINT_VERSION == paintVersion || PAINT_VERSION == paintVersion)
			{
				if ("BLOCKED" == overrideName)
				{
					overrideState = NAVGRID_PAINT_OVERRIDE::FORCE_BLOCKED;
				}
				else if ("WALKABLE" == overrideName)
				{
					overrideState = NAVGRID_PAINT_OVERRIDE::FORCE_WALKABLE;
				}
				else if (PAINT_VERSION == paintVersion && "HEIGHT" == overrideName)
				{
					overrideState = NAVGRID_PAINT_OVERRIDE::INHERIT;
				}
				else
				{
					outStatus = "NavGrid paint override is invalid";
					return false;
				}
			}

			if (PAINT_VERSION == paintVersion)
			{
				string heightToken;

				if (rowInput >> heightToken)
				{
					try
					{
						size_t consumed = 0u;
						explicitHeight = std::stof(heightToken, &consumed);
						hasExplicitHeight = consumed == heightToken.size() && std::isfinite(explicitHeight);
					}
					catch (const exception&)
					{
						hasExplicitHeight = false;
					}

					if (!hasExplicitHeight)
					{
						outStatus = "NavGrid paint height is invalid";
						return false;
					}
				}
				else if ("HEIGHT" == overrideName)
				{
					outStatus = "NavGrid HEIGHT row is missing its height";
					return false;
				}
			}

			rowInput.clear();
			rowInput >> std::ws;

			if (!rowInput.eof())
			{
				outStatus = "NavGrid paint row has trailing data";
				return false;
			}

			/* A WALKABLE row carrying its own height authors floor where the
			   bake found none, which is the one case allowed to name an
			   unresolved cell and the same exception the publisher makes.
			   HEIGHT stays a correction to a surface the bake did resolve. */
			if (hasExplicitHeight && !bakedSourceCells[index].surfaceResolved &&
				NAVGRID_PAINT_OVERRIDE::FORCE_WALKABLE != overrideState)
			{
				outStatus = "NavGrid height override targets an unresolved cell";
				return false;
			}

			f32_t seamHeight = {};
			const bool_t hasSeamHeight =
				NAVGRID_PAINT_OVERRIDE::FORCE_WALKABLE == overrideState && WALKABILITY_PAINT_VERSION <= paintVersion &&
				!hasExplicitHeight &&
				Try_ResolveSeamHeight(bakedSourceCells, stagedDesc.width, stagedDesc.height, cellX, cellZ, seamHeight);

			if (hasExplicitHeight)
			{
				stagedSourceCells[index].height = explicitHeight;
				stagedCellHeightOverrides[index] = explicitHeight;

				/* Reloading a FORCE_WALKABLE row that authored its own floor
				   has to rebuild the same surface Paint made, or the cell
				   comes back unresolved: invisible in the overlay and dropped
				   by the next save even though the row is still in the file. */
				if (!stagedSourceCells[index].surfaceResolved &&
					NAVGRID_PAINT_OVERRIDE::FORCE_WALKABLE == overrideState)
				{
					stagedSourceCells[index].surfaceResolved = true;
					stagedSourceCells[index].baseWalkable = true;
				}
			}
			else if (!stagedSourceCells[index].surfaceResolved)
			{
				if (!hasSeamHeight)
				{
					outStatus = "NavGrid paint targets an unresolved cell";
					return false;
				}

				stagedSourceCells[index].surfaceResolved = true;
				stagedSourceCells[index].height = seamHeight;
			}
			else if (hasSeamHeight && seamHeight - bakedSourceCells[index].height > SEAM_HEIGHT_TOLERANCE)
			{
				stagedSourceCells[index].height = seamHeight;
			}

			stagedCellOverrides[index] = overrideState;
		}

		paint >> std::ws;

		if (paint.peek() != std::char_traits<char>::eof())
		{
			outStatus = "NavGrid paint has trailing data";
			return false;
		}
	}

	const bool_t hasResolvedHeight = std::any_of(
		stagedSourceCells.begin(),
		stagedSourceCells.end(),
		[](const NAV_SOURCE_CELL& cell)
		{
			return cell.surfaceResolved;
		});

	if (!hasResolvedHeight)
	{
		outStatus = "NavGrid source has no usable height";
		return false;
	}

	vector<f32_t> stagedOverlayHeights;

	if (!Build_OverlayHeights(stagedDesc, stagedSourceCells, stagedCellOverrides, stagedOverlayHeights))
	{
		outStatus = "NavGrid overlay height preparation failed";
		return false;
	}

	m_Desc = std::move(stagedDesc);
	m_BakedSourceCells = bakedSourceCells;
	m_SourceCells = std::move(stagedSourceCells);
	m_CellOverrides = std::move(stagedCellOverrides);
	m_CellHeightOverrides = std::move(stagedCellHeightOverrides);
	m_OverlayHeights = std::move(stagedOverlayHeights);
	m_isReady = true;
	m_isDirty = false;
	outStatus = paintExists ? "Loaded navigation" : "Loaded navigation; using baked walkability";

	return true;
}

// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Try_PaintNavigation
// BuildOverlayHeights에 m_Desc, m_SourceCells, m_CellOverrides를 인자로 전달한다.
bool_t CNavGridPaintDocument::Paint(
	int32_t cellX,
	int32_t cellZ,
	uint32_t brushRadius,
	NAVGRID_PAINT_OVERRIDE overrideState,
	f32_t authoredHeight,
	bool_t replaceResolvedHeight)
{
	// 판단 1. authoredHeight가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_isReady || brushRadius > MAX_BRUSH_RADIUS || !Is_ValidCell(cellX, cellZ) ||
		(replaceResolvedHeight && !std::isfinite(authoredHeight)) ||
		(overrideState != NAVGRID_PAINT_OVERRIDE::INHERIT && overrideState != NAVGRID_PAINT_OVERRIDE::FORCE_BLOCKED &&
		 overrideState != NAVGRID_PAINT_OVERRIDE::FORCE_WALKABLE))
	{
		return false;
	}

	const int32_t radius = static_cast<int32_t>(brushRadius);
	const int32_t radiusSquared = radius * radius;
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

			if (!Is_ValidCell(targetX, targetZ))
			{
				continue;
			}

			const uint32_t index = To_Index(targetX, targetZ);

			/* Missing floor can be authored from a picked surface. Replacing
			   an existing floor height requires the caller's explicit opt-in;
			   ordinary walkability strokes must keep their previous heights. */
			const bool_t alreadyResolved = Has_ResolvedHeight(index);
			const bool_t authorsSurface = NAVGRID_PAINT_OVERRIDE::FORCE_WALKABLE == overrideState &&
										  std::isfinite(authoredHeight) && (!alreadyResolved || replaceResolvedHeight);

			if (!alreadyResolved && !authorsSurface)
			{
				continue;
			}

			const bool_t hasHeightOverride = std::isfinite(m_CellHeightOverrides[index]);
			const bool_t changesHeight = authorsSurface && (!alreadyResolved || !hasHeightOverride ||
															m_CellHeightOverrides[index] != authoredHeight);

			if (!changesHeight && m_CellOverrides[index] == overrideState &&
				!(NAVGRID_PAINT_OVERRIDE::INHERIT == overrideState && hasHeightOverride))
			{
				continue;
			}

			m_CellOverrides[index] = overrideState;

			if (NAVGRID_PAINT_OVERRIDE::INHERIT == overrideState)
			{
				m_CellHeightOverrides[index] = (numeric_limits<f32_t>::quiet_NaN)();
				m_SourceCells[index] = m_BakedSourceCells[index];
			}
			else if (authorsSurface)
			{
				/* The height override is what Save_Paint writes beside the
				   WALKABLE row, and the publisher turns that pair back into a
				   resolved cell. Mirroring it into the source cell keeps the
				   editor overlay and Has_ResolvedHeight honest right away. */
				m_CellHeightOverrides[index] = authoredHeight;
				m_SourceCells[index].surfaceResolved = true;
				m_SourceCells[index].baseWalkable = true;
				m_SourceCells[index].height = authoredHeight;
			}

			changed = true;
		}
	}

	if (changed)
	{
		vector<f32_t> stagedOverlayHeights;

		if (Build_OverlayHeights(m_Desc, m_SourceCells, m_CellOverrides, stagedOverlayHeights))
		{
			m_OverlayHeights = std::move(stagedOverlayHeights);
		}

		m_isDirty = true;
	}

	return changed;
}

// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Save_Navigation
bool_t CNavGridPaintDocument::Save_Paint(const std::filesystem::path& paintPath, string& outStatus)
{
	// 판단 1. m_isReady 조건이 꺼진 경우 false를 반환한다. false 값을 m_isDirty에 기록한다. 입력 paintPath와 temporary를 CommitTemporaryFile에 전달한다.
	if (!m_isReady)
	{
		outStatus = "NavGrid document is not loaded";
		return false;
	}

	error_code directoryError;
	std::filesystem::create_directories(paintPath.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create NavGrid paint directory";
		return false;
	}

	std::filesystem::path temporary = paintPath;
	temporary += L".tmp";
	ofstream output(temporary, std::ios::binary | std::ios::trunc);

	if (!output)
	{
		outStatus = "Could not create temporary NavGrid paint";
		return false;
	}

	const uint32_t blockedCount = Get_BlockedCount();
	const uint32_t forcedWalkableCount = Get_ForcedWalkableCount();
	const uint32_t heightOverrideCount = Get_HeightOverrideCount();
	uint32_t overrideCount = 0u;

	for (uint32_t index = 0; index < m_CellOverrides.size(); ++index)
	{
		if (NAVGRID_PAINT_OVERRIDE::INHERIT != m_CellOverrides[index] || std::isfinite(m_CellHeightOverrides[index]))
		{
			++overrideCount;
		}
	}

	output << PAINT_MAGIC << ' ' << PAINT_VERSION << ' ' << std::quoted(m_Desc.areaId) << ' ' << m_Desc.width << ' '
		   << m_Desc.height << ' ' << std::setprecision(9) << m_Desc.cellSize << ' ' << m_Desc.originX << ' '
		   << m_Desc.originZ << ' ' << overrideCount << '\n';

	for (uint32_t cellZ = 0; cellZ < m_Desc.height; ++cellZ)
	{
		for (uint32_t cellX = 0; cellX < m_Desc.width; ++cellX)
		{
			const uint32_t index = cellZ * m_Desc.width + cellX;
			const bool_t hasHeightOverride = std::isfinite(m_CellHeightOverrides[index]);

			if (NAVGRID_PAINT_OVERRIDE::FORCE_BLOCKED == m_CellOverrides[index])
			{
				output << cellX << ' ' << cellZ << " BLOCKED";
			}
			else if (NAVGRID_PAINT_OVERRIDE::FORCE_WALKABLE == m_CellOverrides[index])
			{
				output << cellX << ' ' << cellZ << " WALKABLE";
			}
			else if (hasHeightOverride)
			{
				output << cellX << ' ' << cellZ << " HEIGHT";
			}
			else
			{
				continue;
			}

			if (hasHeightOverride)
			{
				output << ' ' << std::setprecision(9) << m_CellHeightOverrides[index];
			}

			output << '\n';
		}
	}

	output.flush();

	const bool_t wroteSuccessfully = output.good();
	output.close();

	if (!wroteSuccessfully || !CommitTemporaryFile(paintPath, temporary))
	{
		Remove_TemporaryFile(temporary);
		outStatus = "Failed to commit NavGrid paint atomically";
		return false;
	}

	m_isDirty = false;
	outStatus = "Saved NavGrid paint: " + std::to_string(blockedCount) + " blocked, " +
				std::to_string(forcedWalkableCount) + " forced walkable, " + std::to_string(heightOverrideCount) +
				" height override cells";

	return true;
}

// 내비게이션 페인트 문서가 준비됐을 때 런타임 격자를 내보내고 통행 가능한 셀 수를 상태에 기록한다.
bool_t CNavGridPaintDocument::Export_Runtime(const std::filesystem::path& runtimePath, string& outStatus) const
{
	if (!m_isReady)
	{
		outStatus = "Navigation is not loaded";
		return false;
	}

	error_code directoryError;
	std::filesystem::create_directories(runtimePath.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create navigation runtime directory";
		return false;
	}

	const uint32_t cellCount = Get_CellCount();
	uint32_t walkableCount = {};
	vector<uint8_t> walkable(cellCount, 0);
	vector<f32_t> heights(cellCount, 0.f);

	for (uint32_t index = 0; index < cellCount; ++index)
	{
		const bool_t hasSurface = m_SourceCells[index].surfaceResolved;
		bool_t isWalkable = false;

		// 판단 1. 실제 표면 높이가 있는 셀과 없는 셀은 런타임에 같은 이동 가능 값으로 게시할 수 없다. 표면과 편집 오버라이드를 함께 확인한다.
		if (hasSurface)
		{
			switch (m_CellOverrides[index])
			{
			case NAVGRID_PAINT_OVERRIDE::FORCE_BLOCKED:
				isWalkable = false;
				break;
			case NAVGRID_PAINT_OVERRIDE::FORCE_WALKABLE:
				isWalkable = true;
				break;
			case NAVGRID_PAINT_OVERRIDE::INHERIT:
			default:
				isWalkable = m_SourceCells[index].baseWalkable;
				break;
			}
		}

		walkable[index] = isWalkable ? 1 : 0;
		heights[index] = hasSurface ? m_SourceCells[index].height : 0.f;

		if (isWalkable)
		{
			++walkableCount;
		}
	}

	std::filesystem::path temporary = runtimePath;
	temporary += L".tmp";
	ofstream output(temporary, std::ios::binary | std::ios::trunc);

	if (!output)
	{
		outStatus = "Could not create temporary runtime navigation";
		return false;
	}

	output.write(reinterpret_cast<const char*>(&m_Desc.width), sizeof(uint32_t));
	output.write(reinterpret_cast<const char*>(&m_Desc.height), sizeof(uint32_t));
	output.write(reinterpret_cast<const char*>(&m_Desc.cellSize), sizeof(f32_t));
	output.write(reinterpret_cast<const char*>(&m_Desc.originX), sizeof(f32_t));
	output.write(reinterpret_cast<const char*>(&m_Desc.originZ), sizeof(f32_t));
	output.write(reinterpret_cast<const char*>(walkable.data()), static_cast<std::streamsize>(walkable.size()));
	output.write(
		reinterpret_cast<const char*>(heights.data()),
		static_cast<std::streamsize>(heights.size() * sizeof(f32_t)));
	output.flush();

	const bool_t wroteSuccessfully = output.good();
	output.close();

	if (!wroteSuccessfully || !CommitTemporaryFile(runtimePath, temporary))
	{
		Remove_TemporaryFile(temporary);
		outStatus = "Failed to commit runtime navigation";
		return false;
	}

	outStatus = "Exported navigation: " + std::to_string(walkableCount) + " walkable cells";

	return true;
}

// 대표 호출 위치 · CNavGridPaintDocument::Paint
// 내비게이션 페인트 문서가 준비되었고 XZ 셀 좌표가 현재 그리드 범위 안인지 검사한다.
bool_t CNavGridPaintDocument::Is_ValidCell(int32_t cellX, int32_t cellZ) const
{
	return m_isReady && cellX >= 0 && cellZ >= 0 && cellX < static_cast<int32_t>(m_Desc.width) &&
		   cellZ < static_cast<int32_t>(m_Desc.height);
}

// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Place_WorldNpcBatch
// m_isReady 조건이 꺼진 경우 또는 m_Desc.cellSize 값이 0.f 이하인 경우 false를 반환한다.
bool_t CNavGridPaintDocument::World_ToCell(fvector_t worldPosition, int32_t& outCellX, int32_t& outCellZ) const
{
	// 판단 1. m_Desc.cellSize는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
	if (!m_isReady || m_Desc.cellSize <= 0.f)
	{
		return false;
	}

	const f32_t worldX = XMVectorGetX(worldPosition);
	const f32_t worldZ = XMVectorGetZ(worldPosition);

	// 판단 2. worldX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(worldX) || !std::isfinite(worldZ))
	{
		return false;
	}

	const f32_t cellX = (worldX - m_Desc.originX) / m_Desc.cellSize;
	const f32_t cellZ = (worldZ - m_Desc.originZ) / m_Desc.cellSize;

	if (!std::isfinite(cellX) || !std::isfinite(cellZ) || cellX < 0.f || cellZ < 0.f ||
		cellX >= static_cast<f32_t>(m_Desc.width) || cellZ >= static_cast<f32_t>(m_Desc.height))
	{
		return false;
	}

	outCellX = static_cast<int32_t>(std::floor(cellX));
	outCellZ = static_cast<int32_t>(std::floor(cellZ));

	return Is_ValidCell(outCellX, outCellZ);
}

// 대표 호출 위치 · CNavGridPaintDocument::Paint
// 셀 행에 격자 폭을 곱하고 열을 더해 2차원 격자 위치를 행 우선 배열 인덱스로 바꾼다.
uint32_t CNavGridPaintDocument::To_Index(int32_t cellX, int32_t cellZ) const
{
	return static_cast<uint32_t>(cellZ) * m_Desc.width + static_cast<uint32_t>(cellX);
}

// 대표 호출 위치 · LevelNavigationDebug.cpp의 CLevelNavigationDebug::Reload
// Has_ResolvedHeight(index) 검사를 통과하지 못한 경우 NAVGRID_AUTHORING_CELL_STATE::NO_SURFACE를 반환한다.
NAVGRID_AUTHORING_CELL_STATE
CNavGridPaintDocument::Get_CellState(uint32_t index) const
{
	// 판단 1. 걷기 가능 여부를 강제로 바꿔도 바닥 높이가 생기지는 않는다. 유효한 높이가 있는지 먼저 검사한 뒤 페인트 설정을 해석한다.
	if (!Has_ResolvedHeight(index))
	{
		return NAVGRID_AUTHORING_CELL_STATE::NO_SURFACE;
	}

	if (NAVGRID_PAINT_OVERRIDE::FORCE_WALKABLE == m_CellOverrides[index])
	{
		return NAVGRID_AUTHORING_CELL_STATE::WALKABLE;
	}

	if (NAVGRID_PAINT_OVERRIDE::FORCE_BLOCKED == m_CellOverrides[index] || !m_SourceCells[index].baseWalkable)
	{
		return NAVGRID_AUTHORING_CELL_STATE::BLOCKED;
	}

	return NAVGRID_AUTHORING_CELL_STATE::WALKABLE;
}

// 대표 호출 위치 · CNavGridPaintDocument::Paint
// 내비게이션 문서가 준비됐고 셀 인덱스가 유효하며 원본 표면 높이를 해석한 셀인 경우에만 true를 반환한다.
bool_t CNavGridPaintDocument::Has_ResolvedHeight(uint32_t index) const
{
	return m_isReady && index < m_SourceCells.size() && m_SourceCells[index].surfaceResolved;
}

// 대표 호출 위치 · LevelNavigationDebug.cpp의 CLevelNavigationDebug::Reload
// m_isReady 조건이 켜진 경우 그리고 index 값이 m_OverlayHeights.size() 미만인 경우 m_OverlayHeights[index]를 선택하고 그 밖에는 0.f를 반환한다.
f32_t CNavGridPaintDocument::Get_CellHeight(uint32_t index) const
{
	return m_isReady && index < m_OverlayHeights.size() ? m_OverlayHeights[index] : 0.f;
}

// 대표 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationOverlay
// m_SourceCells.size에서 얻은 값을 uint32_t 형으로 변환해 반환한다.
uint32_t CNavGridPaintDocument::Get_CellCount() const
{
	return static_cast<uint32_t>(m_SourceCells.size());
}

// 대표 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Bake_Navigation
uint32_t CNavGridPaintDocument::Get_BlockedCount() const
{
	// 판단 1. 원본 표면이 확인된 셀 중 페인트 도구에서 강제 차단으로 지정한 셀 수를 반환한다.
	uint32_t count = {};

	for (uint32_t index = 0; index < m_SourceCells.size(); ++index)
	{
		if (m_SourceCells[index].surfaceResolved && NAVGRID_PAINT_OVERRIDE::FORCE_BLOCKED == m_CellOverrides[index])
		{
			++count;
		}
	}

	return count;
}

// 대표 호출 위치 · CNavGridPaintDocument::Save_Paint
// 원본 표면이 확인된 셀 중 페인트 도구에서 강제 통행 가능으로 지정한 셀 수를 반환한다.
uint32_t CNavGridPaintDocument::Get_ForcedWalkableCount() const
{
	uint32_t count = {};

	for (uint32_t index = 0; index < m_SourceCells.size(); ++index)
	{
		if (m_SourceCells[index].surfaceResolved && NAVGRID_PAINT_OVERRIDE::FORCE_WALKABLE == m_CellOverrides[index])
		{
			++count;
		}
	}

	return count;
}

// 대표 호출 위치 · CNavGridPaintDocument::Save_Paint
// 유한한 수치를 가진 높이 재정의 셀만 세어 수동 편집량을 표시한다.
uint32_t CNavGridPaintDocument::Get_HeightOverrideCount() const
{
	return static_cast<uint32_t>(std::count_if(
		m_CellHeightOverrides.begin(),
		m_CellHeightOverrides.end(),
		[](const f32_t height)
		{
			return std::isfinite(height);
		}));
}

// 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationDiagnostics
// 원본 셀 중 실제 표면 높이를 해석한 셀의 수를 반환한다.
uint32_t CNavGridPaintDocument::Get_ResolvedHeightCount() const
{
	return static_cast<uint32_t>(std::count_if(
		m_SourceCells.begin(),
		m_SourceCells.end(),
		[](const NAV_SOURCE_CELL& cell)
		{
			return cell.surfaceResolved;
		}));
}
NS_END
