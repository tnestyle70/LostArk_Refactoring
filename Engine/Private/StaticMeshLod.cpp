// 외부 simplifier API를 호출하되 원본 정점은 유지하고 파생 인덱스만 생성한다.
#include "../ThirdPartyLib/meshoptimizer/meshoptimizer.h"
#include "Engine_StdDefines.h"

// 입력 정점 레이아웃과 LOD 소유/선택 인터페이스를 가져온다.
#include "Engine_VertexTypes.h"
#include "StaticMeshLod.h"
#include "BinaryAsset/ModelAssetData.h"

// 입력 범위·유한값 검사와 수치 한계·메모리 크기 예외를 처리한다.

// 입력/결과 SHA-256으로 선택적 디스크 캐시의 정합성을 확인한다.
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(Engine)

// 설치 경로는 startup만 쓰고 loader는 잠금 아래 사본을 차용한다. 통계는 worker 간 원자 누적이다.
static mutex packageMutex;
static std::filesystem::path installedPackageRoot;
static bool packageRootFrozen = false;
static atomic<uint64_t> installedHits{0u}, installedMisses{0u}, installedRejected{0u}, localHits{0u}, generated{0u};
// 호출 위치 · StaticMeshLod.cpp의 CStaticMeshLod::Create_Internal
// LOD 입력의 식별값으로 패키지 루트 아래 상대 경로를 만들어 설치본·생성본이 같은 파일 규칙을 사용하게 한다.
static std::filesystem::path PackageRelativePath(const array<uint8_t, 32>& digest, bool_t attributes)
{
	constexpr char hex[] = "0123456789abcdef";
	string name;

	// 판단 1. 형상 digest를 파일명에 넣고 속성 보존 여부도 경로에 반영한다. 같은 메시의 불투명용 결과를 다른 속성 품질 계약에 재사용하지 않는다.
	for (uint8_t byte : digest)
	{
		name += hex[byte >> 4u];
		name += hex[byte & 15u];
	}

	return std::filesystem::path(attributes ? L"v6-attribute" : L"v6-opaque") / (name + ".bin");
}

// 다시 만들 수 있는 파생 캐시이며 모델 로드의 정본은 아니다.
// 단순화 규칙이 달라지면 version과 알고리즘 표식을 함께 변경해야 한다.
// 주요 사용 위치 · StaticMeshLod.cpp의 Validate_PreviewMetadata
struct LOD_CACHE_RANGE final
{
	uint32_t count = 0u, first = 0u;
	float error = 0.f;
};
// 주요 사용 위치 · StaticMeshLod.cpp의 Validate_PreviewMetadata
// 설치·로컬 LOD 캐시에서 버전·정점/인덱스 수·범위와 품질 측정치를 먼저 읽어 현재 원본에 맞는 데이터인지 판정한다.
struct LOD_CACHE_HEADER final
{
	uint32_t magic = 0x36444f4cu, version = 6u;
	// rangeCount는 일반 범위만 센다. 실험 범위는 항상 ranges[COARSE_LEVEL]이다.
	uint32_t vertices = 0u, sourceIndices = 0u, rangeCount = 1u, combinedCount = 0u;
	array<LOD_CACHE_RANGE, CStaticMeshLod::MAXIMUM_RANGES> ranges{};
	MESH_LOD_PREVIEW_METRICS sourceMetrics{};
	array<MESH_LOD_PREVIEW_METRICS, MESH_LOD_PROTECTED_COUNT> previewMetrics{};
	uint32_t recommendedLevel = 0u;
	array<uint8_t, 32> input{}, output{};
};
static_assert(sizeof(MESH_LOD_PREVIEW_METRICS) == 80u);
static_assert(sizeof(LOD_CACHE_HEADER) == 704u);

static constexpr array<uint32_t, MESH_LOD_PROTECTED_COUNT> PreviewDivisors{2u, 3u, 4u, 6u, 8u};
static constexpr f32_t PreviewErrorLimit = .004f;
static constexpr f32_t PreviewDensityLimit = 2.f;
static constexpr f64_t UvAreaEpsilon = 1e-12;

// 주요 사용 위치 · StaticMeshLod.cpp의 Build_PreviewDensityReference
// 원본 측정에서 UV 방향별 밀도 범위와 방향 마스크를 보관해 단순화 후보의 표면 밀도 변화를 검사한다.
struct PREVIEW_DENSITY_REFERENCE final
{
	array<f64_t, 3> minimum{};
	array<f64_t, 3> maximum{};
	array<uint32_t, 3> orientationMask{};
};
// 주요 사용 위치 · StaticMeshLod.cpp의 Measure_PreviewTriangle
// 정점 세 개의 기하 면적·법선 관계와 UV 면적·방향을 한 번 계산해 미리보기 품질 집계에 넘긴다.
struct PREVIEW_TRIANGLE final
{
	f64_t twiceArea = 0.;
	f64_t normalDot = 0.;
	array<f64_t, 3> uvTwiceArea{};
	array<f64_t, 3> uvSignedTwiceArea{};
};

// 원본 VB의 면적과 winding만 조사한다. 정점·UV·법선을 재작성하지 않는다.
// 대표 호출 위치 · StaticMeshLod.cpp의 Build_PreviewDensityReference
static PREVIEW_TRIANGLE Measure_PreviewTriangle(const VTXMESH& a, const VTXMESH& b, const VTXMESH& c)
{
	const f64_t abx = f64_t(b.vPosition.x) - a.vPosition.x;
	const f64_t aby = f64_t(b.vPosition.y) - a.vPosition.y;
	const f64_t abz = f64_t(b.vPosition.z) - a.vPosition.z;
	const f64_t acx = f64_t(c.vPosition.x) - a.vPosition.x;
	const f64_t acy = f64_t(c.vPosition.y) - a.vPosition.y;
	const f64_t acz = f64_t(c.vPosition.z) - a.vPosition.z;
	const f64_t x = aby * acz - abz * acy;
	const f64_t y = abz * acx - abx * acz;
	const f64_t z = abx * acy - aby * acx;
	PREVIEW_TRIANGLE result;
	result.twiceArea = std::sqrt(x * x + y * y + z * z);
	result.normalDot = x * (f64_t(a.vNormal.x) + b.vNormal.x + c.vNormal.x) +
					   y * (f64_t(a.vNormal.y) + b.vNormal.y + c.vNormal.y) +
					   z * (f64_t(a.vNormal.z) + b.vNormal.z + c.vNormal.z);

	const array<float2_t, 3> au{a.vTexcoord, a.vTexcoord1, a.vTexcoord2};
	const array<float2_t, 3> bu{b.vTexcoord, b.vTexcoord1, b.vTexcoord2};
	const array<float2_t, 3> cu{c.vTexcoord, c.vTexcoord1, c.vTexcoord2};

	// 판단 1. 각 UV 채널을 따로 평가해 한 채널의 양호한 결과가 다른 채널의 왜곡을 가리지 않게 한다. 이 비교가 단순화 미리보기의 품질 판정에 쓰인다.
	for (size_t channel = 0u; channel < 3u; ++channel)
	{
		result.uvSignedTwiceArea[channel] =
			(f64_t(bu[channel].x) - au[channel].x) * (f64_t(cu[channel].y) - au[channel].y) -
			(f64_t(bu[channel].y) - au[channel].y) * (f64_t(cu[channel].x) - au[channel].x);
		result.uvTwiceArea[channel] = std::abs(result.uvSignedTwiceArea[channel]);
	}

	return result;
}

// 정점마다 원본에서 맞닿은 유효 면들의 UV 길이/모델 길이 범위를 보관한다.
// 새로운 면의 밀도가 이 범위를 얼마나 벗어났는지만 측정하며 재질의 텍셀 해상도는 추정하지 않는다.
// 호출 위치 · StaticMeshLod.cpp의 CStaticMeshLod::Create_Internal
static uint32_t Build_PreviewDensityReference(
	span<const VTXMESH> vertices,
	span<const uint32_t> indices,
	f64_t areaEpsilon,
	vector<PREVIEW_DENSITY_REFERENCE>& references)
{
	references.resize(vertices.size());
	uint32_t activeMask = 0u;

	// 판단 1. 정점마다 원본에서 맞닿은 유효 면들의 UV 길이/모델 길이 범위를 보관한다. 새로운 면의 밀도가 이 범위를 얼마나 벗어났는지만 측정하며 재질의 텍셀 해상도는 추정하지 않는다.
	for (size_t first = 0u; first < indices.size(); first += 3u)
	{
		const PREVIEW_TRIANGLE triangle = Measure_PreviewTriangle(
			vertices[indices[first]],
			vertices[indices[first + 1u]],
			vertices[indices[first + 2u]]);

		if (triangle.twiceArea <= areaEpsilon)
		{
			continue;
		}

		for (size_t channel = 0u; channel < 3u; ++channel)
		{
			if (triangle.uvTwiceArea[channel] <= UvAreaEpsilon)
			{
				continue;
			}

			const f64_t density = std::sqrt(triangle.uvTwiceArea[channel] / triangle.twiceArea);

			if (!std::isfinite(density) || density <= 0.)
			{
				continue;
			}

			activeMask |= 1u << channel;

			for (size_t corner = 0u; corner < 3u; ++corner)
			{
				PREVIEW_DENSITY_REFERENCE& reference = references[indices[first + corner]];
				reference.minimum[channel] =
					reference.minimum[channel] == 0. ? density : (std::min)(reference.minimum[channel], density);
				reference.maximum[channel] = (std::max)(reference.maximum[channel], density);
				reference.orientationMask[channel] |= triangle.uvSignedTwiceArea[channel] > 0. ? 1u : 2u;
			}
		}
	}

	return activeMask;
}

// 호출 위치 · StaticMeshLod.cpp의 CStaticMeshLod::Create_Internal
// 후보 인덱스 범위의 기하·방향·UV 품질을 측정해 실험 LOD를 원본 표면과 대조할 값을 만든다.
static bool_t MeasurePreviewQuality(
	span<const VTXMESH> vertices,
	span<const uint32_t> indices,
	span<const PREVIEW_DENSITY_REFERENCE> references,
	uint32_t activeMask,
	f64_t areaEpsilon,
	MESH_LOD_PREVIEW_METRICS& result)
{
	result.actualIndexCount = static_cast<uint32_t>(indices.size());
	result.triangleCount = static_cast<uint32_t>(indices.size() / 3u);
	result.activeUvMask = activeMask;
	vector<uint8_t> referenced(vertices.size(), 0u);
	f64_t totalArea = 0.;
	f64_t normalFlipArea = 0.;
	array<f64_t, 3> uvDegenerateArea{};

	for (size_t first = 0u; first < indices.size(); first += 3u)
	{
		for (size_t corner = 0u; corner < 3u; ++corner)
		{
			const uint32_t index = indices[first + corner];

			if (index >= vertices.size())
			{
				return false;
			}

			if (referenced[index] == 0u)
			{
				referenced[index] = 1u;
				++result.referencedVertexCount;
			}
		}

		const PREVIEW_TRIANGLE triangle = Measure_PreviewTriangle(
			vertices[indices[first]],
			vertices[indices[first + 1u]],
			vertices[indices[first + 2u]]);

		if (!std::isfinite(triangle.twiceArea) || !std::isfinite(triangle.normalDot))
		{
			return false;
		}

		const bool_t geometricDegenerate = triangle.twiceArea <= areaEpsilon;
		result.geometricDegenerateTriangles += geometricDegenerate ? 1u : 0u;

		const f64_t area = triangle.twiceArea * .5;
		totalArea += area;

		// 판단 1. 저장된 정점 법선 평균과 면의 cross 방향이 반대인 면이다. 원본 자체의 역향도 함께 보고한다.
		if (!geometricDegenerate && triangle.normalDot < -triangle.twiceArea * 1e-6)
		{
			++result.normalFlipTriangles;
			normalFlipArea += area;
		}

		for (size_t channel = 0u; channel < 3u; ++channel)
		{
			if (!std::isfinite(triangle.uvTwiceArea[channel]))
			{
				return false;
			}

			if (triangle.uvTwiceArea[channel] <= UvAreaEpsilon)
			{
				++result.uvDegenerateTriangles[channel];
				uvDegenerateArea[channel] += area;

				if ((activeMask & (1u << channel)) != 0u)
				{
					result.flags |= 1u << (MESH_LOD_PREVIEW_UV_UNKNOWN_SHIFT + channel);
				}

				continue;
			}

			if (geometricDegenerate || (activeMask & (1u << channel)) == 0u)
			{
				continue;
			}

			// 판단 2. 세 꼭짓점의 원본 incident 부호가 한 방향으로 일치할 때만 반전을 확정한다.
			// 음수 island는 정상 입력이며, 혼합·비교 근거 누락은 unknown으로 남긴다.
			const uint32_t expectedOrientation = references[indices[first]].orientationMask[channel];
			const bool_t orientationKnown =
				(expectedOrientation == 1u || expectedOrientation == 2u) &&
				references[indices[first + 1u]].orientationMask[channel] == expectedOrientation &&
				references[indices[first + 2u]].orientationMask[channel] == expectedOrientation;

			if (!orientationKnown)
			{
				result.flags |= 1u << (MESH_LOD_PREVIEW_UV_UNKNOWN_SHIFT + channel);
			}
			else if ((triangle.uvSignedTwiceArea[channel] > 0. ? 1u : 2u) != expectedOrientation)
			{
				result.flags |= 1u << (MESH_LOD_PREVIEW_UV_INVERTED_SHIFT + channel);
			}

			f64_t minimum = (numeric_limits<f64_t>::max)();
			f64_t maximum = 0.;

			for (size_t corner = 0u; corner < 3u; ++corner)
			{
				const PREVIEW_DENSITY_REFERENCE& reference = references[indices[first + corner]];

				if (reference.minimum[channel] > 0.)
				{
					minimum = (std::min)(minimum, reference.minimum[channel]);
					maximum = (std::max)(maximum, reference.maximum[channel]);
				}
			}

			const f64_t density = std::sqrt(triangle.uvTwiceArea[channel] / triangle.twiceArea);

			// 판단 3. 원본에 비교할 유효 면이 없거나 0/비유한 밀도라면 큰 유한 진단값으로 추천에서 제외한다.
			f64_t ratio = (numeric_limits<f32_t>::max)();

			if (maximum > 0. && minimum > 0. && density > 0. && std::isfinite(density))
			{
				ratio = (std::max)({1., minimum / density, density / maximum});
			}

			result.maximumUvDensityRatio[channel] =
				(std::max)(result.maximumUvDensityRatio[channel],
						   static_cast<f32_t>((std::min)(ratio, f64_t((numeric_limits<f32_t>::max)()))));
		}
	}

	if (!std::isfinite(totalArea) || totalArea <= 0. || totalArea > (numeric_limits<f32_t>::max)())
	{
		return false;
	}

	result.totalSurfaceArea = static_cast<f32_t>(totalArea);
	result.normalFlippedAreaFraction = static_cast<f32_t>(normalFlipArea / totalArea);

	for (size_t channel = 0u; channel < 3u; ++channel)
	{
		result.uvDegenerateAreaFractions[channel] = static_cast<f32_t>(uvDegenerateArea[channel] / totalArea);
	}

	return true;
}

// 대표 호출 위치 · StaticMeshLod.cpp의 Validate_PreviewMetadata
// 원본과 후보의 측정값을 품질 조건에 대조해 해당 단순화 결과를 미리보기에 제공할지 결정한다.
static bool_t Is_PreviewQualityAccepted(
	const MESH_LOD_PREVIEW_METRICS& source, const MESH_LOD_PREVIEW_METRICS& candidate)
{
	// 판단 1. 원본과 후보의 측정값을 품질 조건에 대조해 해당 단순화 결과를 미리보기에 제공할지 결정한다.
	if (source.triangleCount == 0u || candidate.triangleCount == 0u || candidate.totalSurfaceArea <= 0.f ||
		(candidate.flags & (0x7u << MESH_LOD_PREVIEW_UV_INVERTED_SHIFT)) != 0u ||
		(candidate.flags & (0x7u << MESH_LOD_PREVIEW_UV_UNKNOWN_SHIFT)) != 0u)
	{
		return false;
	}

	const auto rateDoesNotIncrease = [&](uint32_t original, uint32_t reduced)
	{
		return uint64_t(reduced) * source.triangleCount <= uint64_t(original) * candidate.triangleCount;
	};

	if (!rateDoesNotIncrease(source.geometricDegenerateTriangles, candidate.geometricDegenerateTriangles) ||
		!rateDoesNotIncrease(source.normalFlipTriangles, candidate.normalFlipTriangles) ||
		candidate.normalFlippedAreaFraction > source.normalFlippedAreaFraction + 1e-6f)
	{
		return false;
	}

	for (size_t channel = 0u; channel < 3u; ++channel)
	{
		if ((source.activeUvMask & (1u << channel)) == 0u)
		{
			continue;
		}

		if (!rateDoesNotIncrease(source.uvDegenerateTriangles[channel], candidate.uvDegenerateTriangles[channel]) ||
			candidate.uvDegenerateAreaFractions[channel] > source.uvDegenerateAreaFractions[channel] + 1e-6f ||
			!std::isfinite(candidate.maximumUvDensityRatio[channel]) ||
			candidate.maximumUvDensityRatio[channel] <= 0.f ||
			candidate.maximumUvDensityRatio[channel] > PreviewDensityLimit)
		{
			return false;
		}
	}

	return true;
}

// actual indices가 가장 작은 통과 후보를 고른다. 동률이면 오차, 다시 동률이면 완만한 목표 순이다.
// 대표 호출 위치 · StaticMeshLod.cpp의 Validate_PreviewMetadata
static uint32_t RecommendPreviewLevel(const array<MESH_LOD_PREVIEW_METRICS, MESH_LOD_PROTECTED_COUNT>& metrics)
{
	uint32_t selected = 0u;

	// 판단 1. actual indices가 가장 작은 통과 후보를 고른다. 동률이면 오차, 다시 동률이면 완만한 목표 순이다.
	for (uint32_t candidate = 0u; candidate < MESH_LOD_PROTECTED_COUNT; ++candidate)
	{
		const MESH_LOD_PREVIEW_METRICS& value = metrics[candidate];

		if ((value.flags & MESH_LOD_PREVIEW_QUALITY_ACCEPTED) == 0u)
		{
			continue;
		}

		if (selected == 0u || value.actualIndexCount < metrics[selected - MESH_LOD_PROTECTED_FIRST].actualIndexCount ||
			(value.actualIndexCount == metrics[selected - MESH_LOD_PROTECTED_FIRST].actualIndexCount &&
			 value.localError < metrics[selected - MESH_LOD_PROTECTED_FIRST].localError))
		{
			selected = candidate + MESH_LOD_PROTECTED_FIRST;
		}
	}

	return selected;
}

// 호출 위치 · StaticMeshLod.cpp의 Validate_PreviewMetadata
// 기록된 미리보기 측정값의 수량·수치 범위를 확인해 잘못된 품질 데이터가 승인에 쓰이지 않게 한다.
static bool_t Validate_PreviewMetrics(const MESH_LOD_PREVIEW_METRICS& metrics, size_t sourceCount, size_t vertexCount)
{
	// 판단 1. 기록된 미리보기 측정값의 수량·수치 범위를 확인해 잘못된 품질 데이터가 승인에 쓰이지 않게 한다.
	if (metrics.targetIndexCount > sourceCount || metrics.actualIndexCount > sourceCount ||
		metrics.actualIndexCount % 3u != 0u || metrics.triangleCount != metrics.actualIndexCount / 3u ||
		metrics.referencedVertexCount > vertexCount || metrics.geometricDegenerateTriangles > metrics.triangleCount ||
		metrics.normalFlipTriangles > metrics.triangleCount || (metrics.flags & ~MESH_LOD_PREVIEW_KNOWN_FLAGS) != 0u ||
		(metrics.activeUvMask & ~7u) != 0u ||
		((((metrics.flags >> MESH_LOD_PREVIEW_UV_INVERTED_SHIFT) |
		   (metrics.flags >> MESH_LOD_PREVIEW_UV_UNKNOWN_SHIFT)) &
		  7u) &
		 ~metrics.activeUvMask) != 0u ||
		!std::isfinite(metrics.localError) || metrics.localError < 0.f || !std::isfinite(metrics.totalSurfaceArea) ||
		metrics.totalSurfaceArea < 0.f || !std::isfinite(metrics.normalFlippedAreaFraction) ||
		metrics.normalFlippedAreaFraction < 0.f || metrics.normalFlippedAreaFraction > 1.f)
	{
		return false;
	}

	for (size_t channel = 0u; channel < 3u; ++channel)
	{
		if (metrics.uvDegenerateTriangles[channel] > metrics.triangleCount ||
			!std::isfinite(metrics.maximumUvDensityRatio[channel]) || metrics.maximumUvDensityRatio[channel] < 0.f ||
			!std::isfinite(metrics.uvDegenerateAreaFractions[channel]) ||
			metrics.uvDegenerateAreaFractions[channel] < 0.f || metrics.uvDegenerateAreaFractions[channel] > 1.f)
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · StaticMeshLod.cpp의 Load_LodCache
// 패키지의 원본과 단계별 품질 메타데이터를 인덱스 범위에 맞춰 검증한 뒤 실험 구간을 사용할 수 있게 한다.
static bool_t Validate_PreviewMetadata(
	const LOD_CACHE_HEADER& header, size_t sourceCount, size_t vertexCount, size_t& end)
{
	// 판단 1. 패키지의 원본과 단계별 품질 메타데이터를 인덱스 범위에 맞춰 검증한 뒤 실험 구간을 사용할 수 있게 한다.
	if (!Validate_PreviewMetrics(header.sourceMetrics, sourceCount, vertexCount) ||
		header.sourceMetrics.actualIndexCount != sourceCount || header.sourceMetrics.targetIndexCount != sourceCount ||
		(header.sourceMetrics.flags & 7u) != 0u)
	{
		return false;
	}

	for (uint32_t variant = 0u; variant < MESH_LOD_PROTECTED_COUNT; ++variant)
	{
		const LOD_CACHE_RANGE& range = header.ranges[MESH_LOD_PROTECTED_FIRST + variant];
		const MESH_LOD_PREVIEW_METRICS& metrics = header.previewMetrics[variant];
		const uint32_t target =
			static_cast<uint32_t>((std::max)(size_t(3u), (sourceCount / PreviewDivisors[variant] / 3u) * 3u));

		if (!Validate_PreviewMetrics(metrics, sourceCount, vertexCount) || metrics.targetIndexCount != target ||
			metrics.activeUvMask != header.sourceMetrics.activeUvMask)
		{
			return false;
		}

		if (range.count == 0u)
		{
			if (range.first != 0u || range.error != 0.f || (metrics.flags & 7u) != 0u)
			{
				return false;
			}

			continue;
		}

		if (range.count % 3u != 0u || range.count >= sourceCount || range.first != end || !std::isfinite(range.error) ||
			range.error < 0.f || metrics.actualIndexCount != range.count || metrics.localError != range.error ||
			(metrics.flags & MESH_LOD_PREVIEW_GENERATED) == 0u ||
			((metrics.flags & MESH_LOD_PREVIEW_TARGET_REACHED) != 0u) != (range.count <= target) ||
			((metrics.flags & MESH_LOD_PREVIEW_QUALITY_ACCEPTED) != 0u) !=
				Is_PreviewQualityAccepted(header.sourceMetrics, metrics))
		{
			return false;
		}

		end += range.count;
	}

	return header.recommendedLevel == RecommendPreviewLevel(header.previewMetrics);
}

// CNG algorithm/hash 핸들을 한 계산 동안 소유한다. 초기화나 Add가 실패하면 Finish도 실패하고 소멸 시 핸들을 정리한다.
class LodHash final
{
public:
	// 데이터는 호출 중에만 읽는다. CNG의 ULONG 길이를 넘는 입력은 분할하지 않고 계산을 무효화한다.
	// 대표 호출 위치 · StaticMeshLod.cpp의 LodInputHash
	void Add(const void* data, size_t bytes)
	{
		// 판단 1. 데이터는 호출 중에만 읽는다. CNG의 ULONG 길이를 넘는 입력은 분할하지 않고 계산을 무효화한다.
		if (!m_Valid || bytes == 0u)
		{
			return;
		}

		if (!data || bytes > ULONG_MAX)
		{
			m_Valid = false;
			return;
		}

		m_Valid =
			BCryptHashData(m_Hash, static_cast<PUCHAR>(const_cast<void*>(data)), static_cast<ULONG>(bytes), 0) >= 0;
	}
	// 누적 데이터의 digest를 기록한다. 호출자는 true인 경우에만 출력 digest를 사용한다.
	// 대표 호출 위치 · StaticMeshLod.cpp의 LodInputHash
	bool Finish(array<uint8_t, 32>& digest)
	{
		return m_Valid && BCryptFinishHash(m_Hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
	}

private:
	BCRYPT_ALG_HANDLE m_Algorithm = nullptr;
	BCRYPT_HASH_HANDLE m_Hash = nullptr;
	bool m_Valid = false;

public:
	// LOD 입력 digest를 계산할 BCrypt 알고리즘과 해시 상태를 준비한다.
	// 호출 위치 · StaticMeshLod.cpp의 LodInputHash에서 LodHash 인스턴스를 생성한다.
	LodHash()
	{
		m_Valid = BCryptOpenAlgorithmProvider(&m_Algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
				  BCryptCreateHash(m_Algorithm, &m_Hash, nullptr, 0, nullptr, 0, 0) >= 0;
	}
	// LOD 캐시 키를 계산한 후 보유한 BCrypt 핸들을 해제한다.
	// 호출 위치 · StaticMeshLod.cpp의 LodInputHash에서 생성한 지역 LodHash의 범위를 벗어나면 소멸자가 호출된다.
	~LodHash()
	{
		// 판단 1. LOD 캐시 키를 계산한 후 보유한 BCrypt 핸들을 해제한다.
		if (m_Hash)
		{
			BCryptDestroyHash(m_Hash);
		}

		if (m_Algorithm)
		{
			BCryptCloseAlgorithmProvider(m_Algorithm, 0);
		}
	}
};

// 입력 정점·인덱스·알고리즘 표식을 함께 해시한다. 생성 규칙이 다른 캐시를 재사용하지 않게 하는 식별자다.
// 호출 위치 · StaticMeshLod.cpp의 CStaticMeshLod::Create_Internal
static bool LodInputHash(
	span<const VTXMESH> vertices, span<const uint32_t> indices, array<uint8_t, 32>& digest, bool_t preserveAttributes)
{
	// VTXMESH는 float 채널 18개와 color uint 하나로 구성된다.
	// 크기/오프셋 단언으로 해시 입력에 예상 밖의 padding이 들어가는 레이아웃 변경을 막는다.
	static_assert(sizeof(VTXMESH) == 18u * sizeof(float) + sizeof(uint32_t));
	static_assert(offsetof(VTXMESH, color0Rgba8) == 64u && offsetof(VTXMESH, vTexcoord2) == 68u);
	constexpr char algorithm[] =
		"StaticLod-v3-meshopt73583c335e541c139821d0de2bf5f12960a04941-attrs19-uv100fine-uv10far-border-.001-.002-.01-.02-.55-.30-.85";
	const uint64_t counts[] = {vertices.size(), indices.size()};
	LodHash hash;
	hash.Add(algorithm, sizeof(algorithm));

	// 판단 1. 기존 opaque v3 hash는 유지한다. 더 엄격한 재질용 생성 규칙은 별도 v4 정본이다.
	constexpr char attributeAlgorithm[] =
		"attribute-v4-uv100-color16-border-.0005-.001-.002-.004-.70-.50-.35-.20-min128";

	if (preserveAttributes)
	{
		hash.Add(attributeAlgorithm, sizeof(attributeAlgorithm));
	}

	// 기존 네 단계의 입력·규칙은 유지하고 명시적 저품질 범위만 새 캐시로 격리한다.
	constexpr char coarseAlgorithm[] =
		"explicit-coarse-v5-fixed-slot5-permissive-attrs005-uv01-color025-error02-ratio0125-sloppy025-no-reorder";

	hash.Add(coarseAlgorithm, sizeof(coarseAlgorithm));

	// v5의 일반/legacy 결과는 그대로 두고 보호 후보와 추천 판정 정책을 새 identity로 구분한다.
	constexpr char previewAlgorithm[] =
		"protected-v6-slots6-10-div2-3-4-6-8-uv100-normal1-tbn05-color16-border-error0004-density2-degen-normal-rate-area-noincrease-uvorientation-r2";

	hash.Add(previewAlgorithm, sizeof(previewAlgorithm));
	hash.Add(counts, sizeof(counts));
	hash.Add(vertices.data(), vertices.size_bytes());
	hash.Add(indices.data(), indices.size_bytes());

	return hash.Finish(digest);
}

// LOCALAPPDATA 아래 입력 해시별 파생 캐시 경로를 만든다. 환경 경로를 얻지 못하면 빈 경로로 캐시 사용을 생략한다.
// 호출 위치 · StaticMeshLod.cpp의 CStaticMeshLod::Create_Internal
static std::filesystem::path LodCachePath(const array<uint8_t, 32>& digest, bool_t preserveAttributes)
{
	wchar_t local[MAX_PATH]{};
	const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);

	// 판단 1. 사용자 캐시 루트를 정상적으로 얻었을 때만 digest 경로를 구성한다. 잘리거나 비어 있는 환경 경로를 기준으로 캐시를 잘못 읽고 쓰지 않는다.
	if (!length || length >= MAX_PATH)
	{
		return {};
	}

	constexpr char hex[] = "0123456789abcdef";
	string name;
	name.reserve(68u);

	for (uint8_t byte : digest)
	{
		name += hex[byte >> 4u];
		name += hex[byte & 15u];
	}

	return std::filesystem::path(local) / L"LostArk" / L"StaticMeshLod" /
		   (preserveAttributes ? L"v6-attribute" : L"v6-opaque") / (name + ".bin");
}

// header 사본의 output 필드를 0으로 만든 뒤 header와 결합 인덱스를 함께 검증한다. 입력 header를 바꾸지 않는다.
// 대표 호출 위치 · StaticMeshLod.cpp의 Load_LodCache
static bool LodOutputHash(LOD_CACHE_HEADER header, span<const uint32_t> indices, array<uint8_t, 32>& digest)
{
	header.output = {};
	LodHash hash;
	hash.Add(&header, sizeof(header));
	hash.Add(indices.data(), indices.size_bytes());

	return hash.Finish(digest);
}

// 선택적 캐시를 임시 저장소로 읽는다. 파일 크기·범위 연속성·원본 prefix·인덱스 한계·해시를 모두 통과해야 출력에 반영한다.
// 호출 위치 · StaticMeshLod.cpp의 CStaticMeshLod::Create_Internal
static bool Load_LodCache(
	const std::filesystem::path& path,
	const array<uint8_t, 32>& input,
	size_t vertexCount,
	span<const uint32_t> source,
	LOD_CACHE_HEADER& header,
	vector<uint32_t>& combined)
{
	if (path.empty())
	{
		return false;
	}

	try
	{
		ifstream file(path, std::ios::binary | std::ios::ate);

		if (!file)
		{
			return false;
		}

		const auto bytes = file.tellg();
		file.seekg(0);
		LOD_CACHE_HEADER staged{};

		if (!file.read(reinterpret_cast<char*>(&staged), sizeof(staged)) || staged.magic != 0x36444f4cu ||
			staged.version != 6u || staged.input != input || staged.vertices != vertexCount ||
			staged.sourceIndices != source.size() || staged.rangeCount < 1u ||
			staged.rangeCount > CStaticMeshLod::ORDINARY_RANGES ||
			staged.combinedCount > source.size() * CStaticMeshLod::MAXIMUM_RANGES ||
			uint64_t(bytes) != sizeof(staged) + uint64_t(staged.combinedCount) * sizeof(uint32_t))
		{
			return false;
		}

		if (staged.ranges[0].count != source.size() || staged.ranges[0].first != 0u || staged.ranges[0].error != 0.f)
		{
			return false;
		}

		const auto& coarse = staged.ranges[CStaticMeshLod::COARSE_LEVEL];
		const bool hasReducedRange = staged.rangeCount > 1u || coarse.count != 0u ||
									 std::any_of(
										 staged.ranges.begin() + MESH_LOD_PROTECTED_FIRST,
										 staged.ranges.end(),
										 [](const LOD_CACHE_RANGE& range)
										 {
											 return range.count != 0u;
										 });

		// 각 축소 범위가 바로 앞 범위 뒤에서 시작하며 충분히 줄어들었는지 확인한다.
		size_t end = hasReducedRange ? source.size() : 0u;

		for (uint32_t range = 1u; range < staged.rangeCount; ++range)
		{
			const auto& current = staged.ranges[range];

			if (!current.count || current.count % 3u || current.first != end ||
				current.count >= staged.ranges[range - 1u].count * .85 || !std::isfinite(current.error) ||
				current.error < 0.f)
			{
				return false;
			}

			end += current.count;
		}

		// 생성하지 않은 일반 slot과 빈 실험 slot은 정규화된 0이어야 한다.
		// gap을 통해 coarse가 ordinary 순회로 들어가거나 겹친 범위를 읽지 못하게 한다.
		for (uint32_t range = staged.rangeCount; range < CStaticMeshLod::ORDINARY_RANGES; ++range)
		{
			const auto& empty = staged.ranges[range];

			if (empty.count != 0u || empty.first != 0u || empty.error != 0.f)
			{
				return false;
			}
		}

		if (coarse.count != 0u)
		{
			if (coarse.count % 3u != 0u || coarse.first != end ||
				coarse.count >= staged.ranges[staged.rangeCount - 1u].count * .85 || !std::isfinite(coarse.error) ||
				coarse.error < 0.f)
			{
				return false;
			}

			end += coarse.count;
		}
		else if (coarse.first != 0u || coarse.error != 0.f)
		{
			return false;
		}

		// 보호 후보는 일반/legacy보다 클 수 있다. 고정 ID별 유효성과 연속 payload만 검사한다.
		if (!Validate_PreviewMetadata(staged, source.size(), vertexCount, end))
		{
			return false;
		}

		// 판단 1. 캐시의 개별 LOD 범위 끝과 전체 인덱스 수가 일치해야 한다. 검사가 끝나기 전에는 파일에서 읽은 범위를 메시의 그리기 데이터로 채택하지 않는다.
		if (end != staged.combinedCount)
		{
			return false;
		}

		// 판단 2. 결합 버퍼가 원본 인덱스로 시작하고 모든 참조가 현재 정점 범위 안에 있는지 검증한다.
		vector<uint32_t> payload(staged.combinedCount);

		if (!file.read(reinterpret_cast<char*>(payload.data()), payload.size() * sizeof(uint32_t)))
		{
			return false;
		}

		if (std::any_of(
				payload.begin(),
				payload.end(),
				[&](uint32_t index)
				{
					return index >= vertexCount;
				}) ||
			(!payload.empty() && !std::equal(source.begin(), source.end(), payload.begin())))
		{
			return false;
		}

		array<uint8_t, 32> output{};

		if (!LodOutputHash(staged, payload, output) || output != staged.output)
		{
			return false;
		}

		header = staged;
		combined = std::move(payload);
		return true;
	}
	catch (const exception&)
	{
		return false;
	}
}

// 완성한 파생 데이터를 프로세스/일련번호 임시 파일에 쓴 뒤 같은 경로를 교체한다.
// 캐시 저장 실패는 호출자의 GPU LOD 생성 성공 여부를 바꾸지 않는다.
// 호출 위치 · StaticMeshLod.cpp의 CStaticMeshLod::Create_Internal
static bool Save_LodCache(const std::filesystem::path& path, LOD_CACHE_HEADER header, span<const uint32_t> combined)
{
	// 판단 1. 완성한 파생 데이터를 프로세스/일련번호 임시 파일에 쓴 뒤 같은 경로를 교체한다. 캐시 저장 실패는 호출자의 GPU LOD 생성 성공 여부를 바꾸지 않는다.
	if (path.empty())
	{
		return false;
	}

	try
	{
		if (!LodOutputHash(header, combined, header.output))
		{
			return false;
		}

		error_code error;
		std::filesystem::create_directories(path.parent_path(), error);

		if (error)
		{
			return false;
		}

		static volatile LONG serial = 0;
		auto temporary = path;
		temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
					 std::to_wstring(InterlockedIncrement(&serial)) + L".tmp";
		{
			ofstream file(temporary, std::ios::binary | std::ios::trunc);

			if (!file)
			{
				return false;
			}

			file.write(reinterpret_cast<const char*>(&header), sizeof(header));
			file.write(reinterpret_cast<const char*>(combined.data()), combined.size_bytes());
			file.flush();

			if (!file)
			{
				file.close();
				std::filesystem::remove(temporary, error);
				return false;
			}
		}

		if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			std::filesystem::remove(temporary, error);
			return false;
		}

		return true;
	}
	catch (const exception&)
	{
		return false;
	}
}

// 호출 위치 · Model.cpp의 CModel::Set_StaticMeshLodPackageRoot
// 설치된 LOD의 기준 경로를 갱신한다. 비어 있지 않은 상대 경로는 거부해 작업 폴더에 따라 달라지는 조회를 피한다.
HRESULT CStaticMeshLod::Set_InstalledPackageRoot(const std::filesystem::path& root)
{
	try
	{
		// 판단 1. 설치된 LOD의 기준 경로를 갱신한다. 비어 있지 않은 상대 경로는 거부해 작업 폴더에 따라 달라지는 조회를 피한다.
		if (!root.empty() && !root.is_absolute())
		{
			return E_INVALIDARG;
		}

		const auto normalized = root.lexically_normal();
		lock_guard<mutex> lock(packageMutex);

		if (packageRootFrozen && normalized != installedPackageRoot)
		{
			return HRESULT_FROM_WIN32(ERROR_BUSY);
		}

		installedPackageRoot = normalized;
		return S_OK;
	}
	catch (const exception&)
	{
		return E_FAIL;
	}
}

// 호출 위치 · Model.cpp의 CModel::Get_StaticMeshLodPackageStatistics
// 설치 경로 적중·거절·누락과 로컬 재사용·생성 카운터를 원자적으로 읽어 값으로 반환한다.
CStaticMeshLod::PACKAGE_STATS CStaticMeshLod::Get_PackageStatistics()
{
	return {installedHits.load(), installedMisses.load(), installedRejected.load(), localHits.load(), generated.load()};
}

// 대표 호출 위치 · Mesh.cpp의 CMesh::Prepare_StaticLod
// 사용 가능한 정적 메시의 정점을 preTransform 기준으로 준비해 단순화가 렌더 기하와 같은 좌표를 보게 한다.
HRESULT CStaticMeshLod::Prepare_Vertices(const MODEL_MESH_DATA& mesh, fmatrix_t preTransform, vector<VTXMESH>& result)
{
	// 판단 1. LOD 입력으로 지원하는 정적 정점 형식과 색 배열 크기를 확인한 뒤 후보 배열을 만든다. 형식이 맞지 않으면 줄인 메시의 속성이 원본과 다르게 해석될 수 있다.
	if (mesh.vertexKind != MODEL_VERTEX_KIND::STATIC ||
		(mesh.hasColor0 && mesh.color0Rgba8.size() != mesh.vertices.size()))
	{
		return E_INVALIDARG;
	}

	try
	{
		auto vertices = mesh.vertices;

		for (size_t i = 0u; i < vertices.size(); ++i)
		{
			auto& v = vertices[i];
			v.color0Rgba8 = mesh.hasColor0 ? mesh.color0Rgba8[i] : 0xffffffffu;
			XMStoreFloat3(&v.vPosition, XMVector3TransformCoord(XMLoadFloat3(&v.vPosition), preTransform));
			XMStoreFloat3(
				&v.vNormal,
				XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&v.vNormal), preTransform)));
			XMStoreFloat3(
				&v.vTangent,
				XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&v.vTangent), preTransform)));
			XMStoreFloat3(
				&v.vBinormal,
				XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&v.vBinormal), preTransform)));
		}

		result = std::move(vertices);
		return S_OK;
	}
	catch (const std::bad_alloc&)
	{
		return E_OUTOFMEMORY;
	}
	catch (const length_error&)
	{
		return E_OUTOFMEMORY;
	}
}

// 호출 위치 · Model.cpp의 CModel::Bake_StaticMeshLodPackage
// 검증된 정점·인덱스로 LOD 범위와 품질을 만들고 패키지 파일에 기록해 실제 결과를 report에 남긴다.
HRESULT CStaticMeshLod::Bake(
	span<const VTXMESH> vertices,
	span<const uint32_t> indices,
	bool_t preserveAttributes,
	const std::filesystem::path& outputRoot,
	BAKE_RESULT& report)
{
	report = {};

	// 판단 1. 검증된 정점·인덱스로 LOD 범위와 품질을 만들고 패키지 파일에 기록해 실제 결과를 report에 남긴다.
	if (outputRoot.empty() || !outputRoot.is_absolute())
	{
		return E_INVALIDARG;
	}

	shared_ptr<CStaticMeshLod> unused;

	return Create_Internal(nullptr, vertices, indices, unused, preserveAttributes, &outputRoot, &report);
}

// 렌더링 입력으로 보수적인 픽셀 오차를 계산한다. 실패는 result를 보존하고, 정상 입력은 기본 또는 축소 범위 하나를 반환한다.
// 호출 위치 · Mesh.cpp의 CMesh::Select_StaticLod
HRESULT CStaticMeshLod::Select_Range(const MESH_SCREEN_LOD_DESC& view, SELECTION& result) const
{
	// 판단 1. 명시 후보는 화면 오차 선택과 별도다. ORIGINAL/없는 후보도 동일하게 원본을 돌려준다.
	if (view.previewMode != MESH_LOD_PREVIEW_MODE::AUTO)
	{
		f32_t localError = 0.f;

		return Get_PreviewRange(view.previewMode, result, localError) ? S_OK : E_INVALIDARG;
	}

	const float values[] = {
		view.viewBounds.x,
		view.viewBounds.y,
		view.viewBounds.z,
		view.viewBounds.w,
		view.projectionPixels.x,
		view.projectionPixels.y,
		view.maximumScale,
		view.nearPlane,
		view.maximumPixelError,
		view.additionalWorldError};

	if (!m_IndexBuffer || m_RangeCount < 1u ||
		std::any_of(
			std::begin(values),
			std::end(values),
			[](float f)
			{
				return !std::isfinite(f);
			}) ||
		view.viewBounds.w <= 0.f || view.projectionPixels.x <= 0.f || view.projectionPixels.y <= 0.f ||
		view.maximumScale <= 0.f || view.nearPlane <= 0.f || view.maximumPixelError <= 0.f ||
		view.maximumPixelError > 1.f || view.additionalWorldError < 0.f)
	{
		return E_INVALIDARG;
	}

	if (view.hasTightViewBounds &&
		(!std::isfinite(view.maximumAbsViewXY.x) || !std::isfinite(view.maximumAbsViewXY.y) ||
		 !std::isfinite(view.minimumViewDepth) || view.maximumAbsViewXY.x < 0.f || view.maximumAbsViewXY.y < 0.f))
	{
		return E_INVALIDARG;
	}

	// 판단 2. 입장 연출 등 호출자가 명시적으로 허용한 저품질 선택이다. 일반 범위가
	// 하나뿐이어도 별도 slot5를 읽으며, 없으면 준비된 마지막 일반 범위를 사용한다.
	// 카메라 근평면과 무관하게 geometry를 고르되 실제 표시·클리핑은 기존 renderer 소유다.
	if (view.forceCoarsest)
	{
		const uint32_t level = m_Ranges[COARSE_LEVEL].count != 0u ? COARSE_LEVEL : m_RangeCount - 1u;
		result = {m_Ranges[level].count, m_Ranges[level].first, level};
		return S_OK;
	}

	uint32_t selected = 0u;

	// 판단 3. 타이트한 입력이 있으면 개별 구의 최소 깊이를 쓰고, 없으면 전체 구의 가장 가까운 깊이를 쓴다.
	const double nearestZ =
		view.hasTightViewBounds ? view.minimumViewDepth : double(view.viewBounds.z) - view.viewBounds.w;

	if (nearestZ > view.nearPlane)
	{
		const double largestX =
			view.hasTightViewBounds ? view.maximumAbsViewXY.x : std::abs(double(view.viewBounds.x)) + view.viewBounds.w;
		const double largestY =
			view.hasTightViewBounds ? view.maximumAbsViewXY.y : std::abs(double(view.viewBounds.y)) + view.viewBounds.w;

		for (uint32_t level = 1u; level < m_RangeCount; ++level)
		{
			// 로컬 geometry 오차×최대 배율에 호출자가 입증한 추가 월드 오차를 합친다.
			// 오차만큼 가까워져도 근평면을 넘지 않아야 투영 오차를 비교할 수 있다.
			const double error = double(m_Ranges[level].error) * view.maximumScale + view.additionalWorldError;
			const double safeZ = nearestZ - error;

			if (safeZ <= view.nearPlane)
			{
				continue;
			}

			// 판단 3-1. 화면 중심에서 벗어난 위치까지 포함한 보수적 상한과 10% 여유를 사용한다.
			// 선택에 필요한 입력은 이미 렌더 스레드에 있으며 결과를 GPU에서 읽어오지 않는다.
			const double pixelX = view.projectionPixels.x * error * (1. + largestX / nearestZ) / safeZ;
			const double pixelY = view.projectionPixels.y * error * (1. + largestY / nearestZ) / safeZ;

			if (std::isfinite(pixelX) && std::isfinite(pixelY) &&
				(std::max)(pixelX, pixelY) <= double(view.maximumPixelError) * .9)
			{
				selected = level;
			}
		}
	}

	result = {m_Ranges[selected].count, m_Ranges[selected].first, selected};

	return S_OK;
}

// 호출 위치 · Mesh.cpp의 CMesh::Get_StaticLodRange
// 지정 LOD의 준비된 인덱스 범위와 로컬 오차를 출력한다. 잘못된 레벨이나 없는 버퍼면 false를 돌려준다.
bool_t CStaticMeshLod::Get_Range(uint32_t level, SELECTION& result, f32_t& localError) const
{
	// 판단 1. 지정 LOD의 준비된 인덱스 범위와 로컬 오차를 출력한다. 잘못된 레벨이나 없는 버퍼면 false를 돌려준다.
	if (!m_IndexBuffer || level >= MAXIMUM_RANGES || (level < COARSE_LEVEL && level >= m_RangeCount) ||
		m_Ranges[level].count == 0u)
	{
		return false;
	}

	const auto& range = m_Ranges[level];
	result = {range.count, range.first, level};
	localError = range.error;

	return true;
}

// GPU bin 등에서 쓸 불변 범위와 로컬 오차를 조회한다. 잘못된 level/버퍼 부재는 두 출력을 그대로 둔다.
// 대표 호출 위치 · StaticMeshLod.cpp의 CStaticMeshLod::Select_Range
bool_t CStaticMeshLod::Get_PreviewRange(MESH_LOD_PREVIEW_MODE mode, SELECTION& result, f32_t& localError) const
{
	if (mode <= MESH_LOD_PREVIEW_MODE::AUTO || mode >= MESH_LOD_PREVIEW_MODE::END || m_RangeCount == 0u)
	{
		return false;
	}

	uint32_t level = 0u;

	if (mode >= MESH_LOD_PREVIEW_MODE::HALF && mode <= MESH_LOD_PREVIEW_MODE::EIGHTH)
	{
		level =
			MESH_LOD_PROTECTED_FIRST + static_cast<uint32_t>(mode) - static_cast<uint32_t>(MESH_LOD_PREVIEW_MODE::HALF);
	}
	else if (mode == MESH_LOD_PREVIEW_MODE::LEGACY_EIGHTH)
	{
		level = COARSE_LEVEL;
	}
	else if (mode == MESH_LOD_PREVIEW_MODE::RECOMMENDED)
	{
		level = m_iRecommendedLevel;
	}

	// 판단 1. 요청 후보가 없으면 더 거친 다른 단계로 바꾸지 않는다. GPU와 CPU 모두 원본을 표시한다.
	if (level >= MAXIMUM_RANGES || m_Ranges[level].count == 0u)
	{
		level = 0u;
	}

	result = {m_Ranges[level].count, m_Ranges[level].first, level};
	localError = m_Ranges[level].error;

	return true;
}

// 대표 호출 위치 · StaticMeshLod.cpp의 CStaticMeshLod::Bake
// 입력 크기와 지원 채널을 확인해 캐시 또는 생성 경로에서 LOD 인덱스 버퍼를 준비한다. 완성 전에는 result를 비워 둔다.
HRESULT CStaticMeshLod::Create_Internal(
	ID3D11Device* device,
	span<const VTXMESH> vertices,
	span<const uint32_t> indices,
	shared_ptr<CStaticMeshLod>& result,
	bool_t preserveAttributes,
	const std::filesystem::path* outputRoot,
	BAKE_RESULT* report)
{
	result.reset();

	// 판단 1. 에셋 로드 때 생성할 입력 크기에 상한을 둔다. 렌더링은 완성된 불변 범위를
	// 재사용하므로 draw마다 geometry를 다시 단순화하거나 GPU에서 읽어오지 않는다.
	const size_t minimumIndices = preserveAttributes ? ATTRIBUTE_MINIMUM_INDICES : MINIMUM_INDICES;
	constexpr size_t maximumIndices = 3u * 1024u * 1024u;

	if ((!device && !outputRoot) || vertices.empty() || indices.size() % 3u != 0u)
	{
		return E_INVALIDARG;
	}

	if (indices.size() < minimumIndices || indices.size() > maximumIndices || vertices.size() > 1024u * 1024u ||
		(device && device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0))
	{
		return S_FALSE;
	}

	try
	{
		// 판단 1-1. 캐시 적중 여부와 관계없이 원본 채널의 유한값과 index 범위를 먼저 검사한다.
		for (const auto& v : vertices)
		{
			const float channels[] = {
				v.vPosition.x,
				v.vPosition.y,
				v.vPosition.z,
				v.vNormal.x,
				v.vNormal.y,
				v.vNormal.z,
				v.vTangent.x,
				v.vTangent.y,
				v.vTangent.z,
				v.vBinormal.x,
				v.vBinormal.y,
				v.vBinormal.z,
				v.vTexcoord.x,
				v.vTexcoord.y,
				v.vTexcoord1.x,
				v.vTexcoord1.y,
				v.vTexcoord2.x,
				v.vTexcoord2.y};

			if (std::any_of(
					std::begin(channels),
					std::end(channels),
					[](float f)
					{
						return !std::isfinite(f);
					}))
			{
				return E_INVALIDARG;
			}
		}

		if (std::any_of(
				indices.begin(),
				indices.end(),
				[&](uint32_t i)
				{
					return i >= vertices.size();
				}))
		{
			return E_INVALIDARG;
		}

		array<uint8_t, 32> input{};
		std::filesystem::path cachePath;
		const bool inputHashed = LodInputHash(vertices, indices, input, preserveAttributes);

		if (outputRoot && !inputHashed)
		{
			return E_FAIL;
		}

		if (inputHashed)
		{
			try
			{
				cachePath = LodCachePath(input, preserveAttributes);
			}
			catch (const exception&)
			{
				/* 캐시 경로를 얻지 못해도 생성은 계속한다. */
			}
		}

		LOD_CACHE_HEADER cached{};
		vector<uint32_t> combined;

		// 판단 1-2. 일반/실험 범위가 모두 없으면 실패 없는 음성 캐시로 기본 geometry를 계속 사용한다.
		bool cacheHit = false;

		if (!outputRoot)
		{
			std::filesystem::path installed;
			{
				lock_guard<mutex> lock(packageMutex);
				packageRootFrozen = true;
				installed = installedPackageRoot;
			}

			if (!installed.empty())
			{
				installed /= PackageRelativePath(input, preserveAttributes);
				cacheHit = Load_LodCache(installed, input, vertices.size(), indices, cached, combined);

				if (cacheHit)
				{
					++installedHits;
				}
				else
				{
					error_code error;

					if (std::filesystem::exists(installed, error))
					{
						++installedRejected;
					}
					else
					{
						++installedMisses;
					}
				}
			}
		}

		if (!cacheHit)
		{
			cacheHit = Load_LodCache(cachePath, input, vertices.size(), indices, cached, combined);

			if (cacheHit && !outputRoot)
			{
				++localHits;
			}
		}

		auto staged = std::make_shared<CStaticMeshLod>();

		if (cacheHit)
		{
			staged->m_RangeCount = cached.rangeCount;

			for (uint32_t i = 0u; i < cached.rangeCount; ++i)
			{
				staged->m_Ranges[i] = {cached.ranges[i].count, cached.ranges[i].first, cached.ranges[i].error};
			}

			for (uint32_t level = COARSE_LEVEL; level < MAXIMUM_RANGES; ++level)
			{
				staged->m_Ranges[level] = {
					cached.ranges[level].count,
					cached.ranges[level].first,
					cached.ranges[level].error};
			}

			staged->m_iRecommendedLevel = cached.recommendedLevel;
		}
		else
		{
			if (!outputRoot)
			{
				++generated;
			}

			// 원본 shading 채널을 가중 오차에 포함한다.
			// simplifier는 원본 정점과 mesh 경계를 유지하며 인덱스만 줄인다.
			constexpr size_t attributeCount = 19u;
			float weights[attributeCount] = {
				1.f,
				1.f,
				1.f,
				.5f,
				.5f,
				.5f,
				.5f,
				.5f,
				.5f,
				100.f,
				100.f,
				100.f,
				100.f,
				100.f,
				100.f,
				1.f,
				1.f,
				1.f,
				1.f};

			if (preserveAttributes)
			{
				for (size_t channel = 15u; channel < 19u; ++channel)
				{
					weights[channel] = 16.f;
				}
			}

			vector<array<float, attributeCount>> attributes(vertices.size());

			for (size_t i = 0; i < vertices.size(); ++i)
			{
				const auto& v = vertices[i];
				auto& a = attributes[i];
				a = {
					v.vNormal.x,
					v.vNormal.y,
					v.vNormal.z,
					v.vTangent.x,
					v.vTangent.y,
					v.vTangent.z,
					v.vBinormal.x,
					v.vBinormal.y,
					v.vBinormal.z,
					v.vTexcoord.x,
					v.vTexcoord.y,
					v.vTexcoord1.x,
					v.vTexcoord1.y,
					v.vTexcoord2.x,
					v.vTexcoord2.y,
					float(v.color0Rgba8 & 255u) / 255.f,
					float((v.color0Rgba8 >> 8u) & 255u) / 255.f,
					float((v.color0Rgba8 >> 16u) & 255u) / 255.f,
					float((v.color0Rgba8 >> 24u) & 255u) / 255.f};
			}

			const float scale = meshopt_simplifyScale(&vertices[0].vPosition.x, vertices.size(), sizeof(VTXMESH));

			if (!std::isfinite(scale) || scale <= 0.f)
			{
				return S_FALSE;
			}

			staged->m_Ranges[0] = {static_cast<uint32_t>(indices.size()), 0u, 0.f};
			staged->m_RangeCount = 1u;
			combined.assign(indices.begin(), indices.end());
			vector<uint32_t> reduced(indices.size());

			// 판단 1-3. 기존 UV100의 미세 두 단계 생성 결과를 먼저 보관한다.
			// 원경 단계만 UV 가중치10과 더 큰 생성 오차를 허용한다. 실제 사용은 아래
			// Select_Range의 화면 오차 검사로 제한하며 vertex/UV/normal 자체는 바꾸지 않는다.
			// 단계별 후보의 목표 삼각형 수와 허용 오차를 다르게 만든다. 실제 draw 사용 가능 여부는 Select_Range에서 별도로 판정한다.
			constexpr float errors[] = {.001f, .002f, .01f, .02f};

			for (uint32_t step = 0u; step < ORDINARY_RANGES - 1u; ++step)
			{
				if (step == 2u && !preserveAttributes)
				{
					for (size_t channel = 9u; channel < 15u; ++channel)
					{
						weights[channel] = 10.f;
					}
				}

				constexpr float attributeFractions[] = {.70f, .50f, .35f, .20f};
				constexpr float attributeErrors[] = {.0005f, .001f, .002f, .004f};
				const float fraction = preserveAttributes ? attributeFractions[step] : (step & 1u) == 0u ? .55f : .30f;
				const size_t target = (static_cast<size_t>(indices.size() * fraction) / 3u) * 3u;
				float error = 0.f;
				const size_t count = meshopt_simplifyWithAttributes(
					reduced.data(),
					indices.data(),
					indices.size(),
					&vertices[0].vPosition.x,
					vertices.size(),
					sizeof(VTXMESH),
					attributes[0].data(),
					sizeof(attributes[0]),
					weights,
					attributeCount,
					nullptr,
					target,
					preserveAttributes ? attributeErrors[step] : errors[step],
					meshopt_SimplifyLockBorder,
					&error);

				if (count == 0u || count % 3u != 0u || !std::isfinite(error) || error < 0.f ||
					count >= staged->m_Ranges[staged->m_RangeCount - 1u].count * .85)
				{
					continue;
				}

				if (std::any_of(
						reduced.begin(),
						reduced.begin() + count,
						[&](uint32_t i)
						{
							return i >= vertices.size();
						}))
				{
					return E_UNEXPECTED;
				}

				staged->m_Ranges[staged->m_RangeCount++] = {
					static_cast<uint32_t>(count),
					static_cast<uint32_t>(combined.size()),
					error * scale};
				combined.insert(combined.end(), reduced.begin(), reduced.begin() + count);
			}

			// 판단 1-4. 품질을 우선하던 위 네 단계는 그대로 두고, 명시적인 저품질 요청만 쓸
			// 별도 IB를 만든다. 원본 정점·UV·재질을 수정하지 않으므로 일반 카메라와
			// shadow/picking은 기존 geometry를 계속 소비한다. 경계 연결과 세부 무늬는
			// 이 실험 범위에서 거칠어질 수 있으며 화면 오차 보증으로 표시하지 않는다.
			std::fill(std::begin(weights), std::end(weights), .05f);

			for (size_t channel = 9u; channel < 15u; ++channel)
			{
				weights[channel] = .1f;
			}

			for (size_t channel = 15u; channel < attributeCount; ++channel)
			{
				weights[channel] = .25f;
			}

			const size_t coarseTarget = (std::max)(size_t(3u), (indices.size() / 8u / 3u) * 3u);
			const auto validCoarse = [&](const vector<uint32_t>& candidate, size_t count, float error)
			{
				return count != 0u && count % 3u == 0u && count <= candidate.size() &&
					   count < staged->m_Ranges[staged->m_RangeCount - 1u].count * .85 && std::isfinite(error) &&
					   error >= 0.f && std::isfinite(error * scale) &&
					   std::all_of(
						   candidate.begin(),
						   candidate.begin() + count,
						   [&](uint32_t index)
						   {
							   return index < vertices.size();
						   });
			};
			float coarseError = 0.f;
			size_t coarseCount = meshopt_simplifyWithAttributes(
				reduced.data(),
				indices.data(),
				indices.size(),
				&vertices[0].vPosition.x,
				vertices.size(),
				sizeof(VTXMESH),
				attributes[0].data(),
				sizeof(attributes[0]),
				weights,
				attributeCount,
				nullptr,
				coarseTarget,
				.2f,
				meshopt_SimplifyPermissive,
				&coarseError);
			bool coarseValid = validCoarse(reduced, coarseCount, coarseError);

			if (!coarseValid || coarseCount > coarseTarget)
			{
				// 판단 1-5. seam이 많은 건물도 목표를 시도한다. sloppy는 topology를 보장하지
				// 않으므로 이 고정 실험 slot 밖에 공개하지 않고, 더 작은 유효 결과만 채택한다.
				vector<uint32_t> sloppy(indices.size());
				float sloppyError = 0.f;
				const size_t sloppyCount = meshopt_simplifySloppy(
					sloppy.data(),
					indices.data(),
					indices.size(),
					&vertices[0].vPosition.x,
					vertices.size(),
					sizeof(VTXMESH),
					nullptr,
					coarseTarget,
					.25f,
					&sloppyError);

				if (validCoarse(sloppy, sloppyCount, sloppyError) && (!coarseValid || sloppyCount < coarseCount))
				{
					reduced.swap(sloppy);
					coarseCount = sloppyCount;
					coarseError = sloppyError;
					coarseValid = true;
				}
			}

			if (coarseValid)
			{
				staged->m_Ranges[COARSE_LEVEL] = {
					static_cast<uint32_t>(coarseCount),
					static_cast<uint32_t>(combined.size()),
					coarseError * scale};
				combined.insert(combined.end(), reduced.begin(), reduced.begin() + coarseCount);
			}

			// 보호 후보는 기존 일반/legacy 순서를 바꾸지 않고 원본에서 각각 독립적으로 생성한다.
			// UV seam을 넘는 Permissive와 위치만 보는 Sloppy는 이 경로에서 사용하지 않는다.
			const f64_t areaEpsilon = (std::max)(f64_t(scale) * scale * 1e-12, 1e-30);
			vector<PREVIEW_DENSITY_REFERENCE> densityReferences;
			const uint32_t activeUvMask =
				Build_PreviewDensityReference(vertices, indices, areaEpsilon, densityReferences);

			cached.sourceMetrics.targetIndexCount = static_cast<uint32_t>(indices.size());

			const bool_t sourceQualityValid = MeasurePreviewQuality(
				vertices,
				indices,
				densityReferences,
				activeUvMask,
				areaEpsilon,
				cached.sourceMetrics);
			const array<f32_t, attributeCount> protectedWeights{
				1.f,
				1.f,
				1.f,
				.5f,
				.5f,
				.5f,
				.5f,
				.5f,
				.5f,
				100.f,
				100.f,
				100.f,
				100.f,
				100.f,
				100.f,
				16.f,
				16.f,
				16.f,
				16.f};
			bool_t hasProtectedRange = false;

			for (uint32_t variant = 0u; variant < MESH_LOD_PROTECTED_COUNT; ++variant)
			{
				MESH_LOD_PREVIEW_METRICS& metrics = cached.previewMetrics[variant];
				metrics.targetIndexCount = static_cast<uint32_t>(
					(std::max)(size_t(3u), (indices.size() / PreviewDivisors[variant] / 3u) * 3u));
				metrics.activeUvMask = activeUvMask;

				if (!sourceQualityValid)
				{
					continue;
				}

				f32_t relativeError = 0.f;
				const size_t count = meshopt_simplifyWithAttributes(
					reduced.data(),
					indices.data(),
					indices.size(),
					&vertices[0].vPosition.x,
					vertices.size(),
					sizeof(VTXMESH),
					attributes[0].data(),
					sizeof(attributes[0]),
					protectedWeights.data(),
					attributeCount,
					nullptr,
					metrics.targetIndexCount,
					PreviewErrorLimit,
					meshopt_SimplifyLockBorder,
					&relativeError);

				if (count == 0u || count > indices.size() || count % 3u != 0u || !std::isfinite(relativeError) ||
					relativeError < 0.f || !std::isfinite(relativeError * scale))
				{
					continue;
				}

				MESH_LOD_PREVIEW_METRICS measured;
				measured.targetIndexCount = metrics.targetIndexCount;
				measured.localError = relativeError * scale;

				if (!MeasurePreviewQuality(
						vertices,
						span<const uint32_t>(reduced.data(), count),
						densityReferences,
						activeUvMask,
						areaEpsilon,
						measured))
				{
					continue;
				}

				metrics = measured;

				if (count >= indices.size())
				{
					continue;
				}

				metrics.flags |= MESH_LOD_PREVIEW_GENERATED;

				if (count <= metrics.targetIndexCount)
				{
					metrics.flags |= MESH_LOD_PREVIEW_TARGET_REACHED;
				}

				if (Is_PreviewQualityAccepted(cached.sourceMetrics, metrics))
				{
					metrics.flags |= MESH_LOD_PREVIEW_QUALITY_ACCEPTED;
				}

				const uint32_t level = MESH_LOD_PROTECTED_FIRST + variant;
				staged->m_Ranges[level] = {
					static_cast<uint32_t>(count),
					static_cast<uint32_t>(combined.size()),
					metrics.localError};
				combined.insert(combined.end(), reduced.begin(), reduced.begin() + count);
				hasProtectedRange = true;
			}

			cached.vertices = static_cast<uint32_t>(vertices.size());
			cached.sourceIndices = static_cast<uint32_t>(indices.size());
			cached.rangeCount = staged->m_RangeCount;
			cached.input = input;

			for (uint32_t i = 0u; i < staged->m_RangeCount; ++i)
			{
				cached.ranges[i] = {staged->m_Ranges[i].count, staged->m_Ranges[i].first, staged->m_Ranges[i].error};
			}

			for (uint32_t level = COARSE_LEVEL; level < MAXIMUM_RANGES; ++level)
			{
				cached.ranges[level] = {
					staged->m_Ranges[level].count,
					staged->m_Ranges[level].first,
					staged->m_Ranges[level].error};
			}

			cached.recommendedLevel = RecommendPreviewLevel(cached.previewMetrics);
			staged->m_iRecommendedLevel = cached.recommendedLevel;

			if (staged->m_RangeCount == 1u && !coarseValid && !hasProtectedRange)
			{
				combined.clear();
			}

			cached.combinedCount = static_cast<uint32_t>(combined.size());

			// offline 출력은 지정된 staging root에만 쓴다. 제품 cache는 선택적 재생성 자료다.
			if (!outputRoot)
			{
				Save_LodCache(cachePath, cached, combined);
			}
		}

		if (outputRoot)
		{
			const auto relative = PackageRelativePath(input, preserveAttributes);
			const auto destination = *outputRoot / relative;

			if (!Save_LodCache(destination, cached, combined))
			{
				return E_FAIL;
			}

			LOD_CACHE_HEADER verified{};
			vector<uint32_t> verifiedIndices;

			if (!Load_LodCache(destination, input, vertices.size(), indices, verified, verifiedIndices))
			{
				return E_FAIL;
			}

			BAKE_RESULT finished;
			finished.relativeFile = relative;
			finished.vertexCount = cached.vertices;
			finished.sourceIndices = cached.sourceIndices;
			finished.ordinaryRanges = cached.rangeCount;
			finished.sourceMetrics = cached.sourceMetrics;
			finished.previewMetrics = cached.previewMetrics;
			finished.recommendedLevel = cached.recommendedLevel;

			for (size_t i = 0u; i < MAXIMUM_RANGES; ++i)
			{
				finished.indexCounts[i] = cached.ranges[i].count;
				finished.localErrors[i] = cached.ranges[i].error;
			}

			*report = std::move(finished);
			return combined.empty() ? S_FALSE : S_OK;
		}

		if (combined.empty())
		{
			return S_FALSE;
		}

		// 판단 1-6. 원본과 축소 범위를 하나의 불변 index buffer로 만들고 성공한 객체만 출력에 연결한다.
		D3D11_BUFFER_DESC desc{};
		desc.ByteWidth = static_cast<UINT>(combined.size() * sizeof(uint32_t));
		desc.Usage = D3D11_USAGE_IMMUTABLE;
		desc.BindFlags = D3D11_BIND_INDEX_BUFFER;
		D3D11_SUBRESOURCE_DATA initial{};
		initial.pSysMem = combined.data();

		const HRESULT hr = device->CreateBuffer(&desc, &initial, &staged->m_IndexBuffer);

		if (FAILED(hr))
		{
			return hr;
		}

		result = std::move(staged);
		return S_OK;
	}
	catch (const std::bad_alloc&)
	{
		return E_OUTOFMEMORY;
	}
	catch (const length_error&)
	{
		return E_OUTOFMEMORY;
	}
}

// CMesh가 원본 geometry를 준비할 때 호출한다. result를 비우고 입력 검사→캐시/단순화→GPU 버퍼 생성 후 새 소유 객체를 반환한다.
// 호출 위치 · Mesh.cpp의 CMesh::Prepare_StaticLod
HRESULT CStaticMeshLod::Create(
	ID3D11Device* device,
	span<const VTXMESH> vertices,
	span<const uint32_t> indices,
	shared_ptr<CStaticMeshLod>& result,
	bool_t preserveAttributes)
{
	return Create_Internal(device, vertices, indices, result, preserveAttributes, nullptr, nullptr);
}

NS_END
