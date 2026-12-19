#pragma once

// 저작 Build의 source mesh 한 개를 차용한다. GPU/파일/영구 상태가 없고 원본 geometry를 재작성하지 않는다.
#include "BinaryAsset/ModelAssetData.h"
#include "Engine_StdDefines.h"
#include <numeric>

NS_BEGIN(Engine::StaticLowPolyQuality)
// 주요 사용 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::Dot
// 저폴리 표면 비교에서 위치·방향의 세 성분을 배정도로 계산한다. 삼각형 경계와 최근접점 계산이 같은 좌표를 공유한다.
struct VECTOR final
{
	// 두 위치·방향의 성분별 합을 반환해 삼각형의 보간점과 경계를 같은 배정도 좌표에서 계산한다.
	// 호출 위치 · StaticModelLowPolyQuality.h의 Closest가 삼각형 위치를 가중 합으로 재구성하는 벡터 덧셈 식에서 선택한다.
	VECTOR operator+(VECTOR b) const
	{
		return {x + b.x, y + b.y, z + b.z};
	}
	// 두 위치의 차로 변 벡터 또는 최근접점까지의 오프셋을 만든다.
	// 호출 위치 · StaticModelLowPolyQuality.h의 Closest가 정점 사이의 변과 점의 상대 위치를 구하는 벡터 뺄셈 식에서 선택한다.
	VECTOR operator-(VECTOR b) const
	{
		return {x - b.x, y - b.y, z - b.z};
	}
	// 벡터 각 성분에 가중치를 곱해 최근접점의 무게중심 좌표 보간 등에 사용한다.
	// 호출 위치 · StaticModelLowPolyQuality.h의 Closest가 각 정점에 무게중심 좌표를 곱하는 벡터·스칼라 식에서 선택한다.
	VECTOR operator*(double b) const
	{
		return {x * b, y * b, z * b};
	}
	double x = 0., y = 0., z = 0.;
};
// 대표 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::Triangle
// 메시의 float3 위치 또는 방향을 배정도 벡터로 옮겨 표면 품질 비교의 누적 오차를 줄인다.
inline VECTOR From(const float3_t& p)
{
	return {p.x, p.y, p.z};
}
// 대표 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::Length
// 두 벡터의 내적으로 거리 제곱과 투영을 구하는 공통 계산을 제공한다.
inline double Dot(VECTOR a, VECTOR b)
{
	return a.x * b.x + a.y * b.y + a.z * b.z;
}
// 대표 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::Triangle
// 삼각형의 두 변에서 법선 방향과 넓이에 비례하는 외적을 구한다.
inline VECTOR Cross(VECTOR a, VECTOR b)
{
	return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
// 대표 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::Triangle
// 배정도 벡터의 길이를 계산해 표면 거리·법선과 허용 오차를 같은 단위로 비교한다.
inline double Length(VECTOR v)
{
	return std::sqrt(Dot(v, v));
}
// 대표 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::Triangle
// 두 위치의 성분별 작은 값을 골라 삼각형이나 검색 노드의 AABB 하한을 갱신한다.
inline VECTOR Minimum(VECTOR a, VECTOR b)
{
	return {(std::min)(a.x, b.x), (std::min)(a.y, b.y), (std::min)(a.z, b.z)};
}
// 대표 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::Triangle
// 두 위치의 성분별 큰 값을 골라 삼각형이나 검색 노드의 AABB 상한을 갱신한다.
inline VECTOR Maximum(VECTOR a, VECTOR b)
{
	return {(std::max)(a.x, b.x), (std::max)(a.y, b.y), (std::max)(a.z, b.z)};
}
// 대표 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::Triangle
// 정적 정점의 UV 세 채널을 한 배열로 꺼내 표면 속성 비교가 채널별로 같은 절차를 사용하게 한다.
inline std::array<float2_t, 3> Uvs(const VTXMESH& v)
{
	return {v.vTexcoord, v.vTexcoord1, v.vTexcoord2};
}
// 대표 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::REFERENCE::CompareDirection
// 품질 비교 중 선택적인 취소 상태를 조회해 비용이 큰 표면 탐색을 중단할 수 있게 한다.
inline bool Cancelled(const std::atomic_bool* cancel)
{
	return cancel && cancel->load(std::memory_order_relaxed);
}
// 주요 사용 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::Triangle
// 표면 검색에 사용할 삼각형의 위치·속성 참조와 기하 정보를 모은다. 계층의 경계 검사 뒤 가까운 원본 삼각형을 찾는 단위다.
struct TRIANGLE final
{
	std::array<uint32_t, 3> vertices{};
	VECTOR lo, hi, center, cross;
	double twiceArea = 0.;
	std::array<double, 3> uvSignedArea{};
};
// 대표 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::SURFACE::SURFACE
// 같은 삼각형을 비교할 정점 인덱스 키를 정규화해 인덱스의 표현 순서 차이를 처리한다.
inline std::array<uint32_t, 3> Canonical(std::array<uint32_t, 3> v)
{
	const std::array<uint32_t, 3> a{v[1], v[2], v[0]}, b{v[2], v[0], v[1]};
	return (std::min)(v, (std::min)(a, b));
}
// 대표 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::SURFACE::SURFACE
// 세 정점 인덱스에서 검색에 쓸 AABB·중심과 기하 방향·면적을 준비한다.
inline TRIANGLE Triangle(const MODEL_MESH_DATA& mesh, uint32_t a, uint32_t b, uint32_t c)
{
	TRIANGLE out;
	out.vertices = {a, b, c};
	const auto& va = mesh.vertices[a];
	const auto& vb = mesh.vertices[b];
	const auto& vc = mesh.vertices[c];
	const VECTOR p = From(va.vPosition), q = From(vb.vPosition), r = From(vc.vPosition);
	out.cross = Cross(q - p, r - p);
	out.twiceArea = Length(out.cross);
	out.lo = Minimum(p, Minimum(q, r));
	out.hi = Maximum(p, Maximum(q, r));
	out.center = (p + q + r) * (1. / 3.);
	const auto au = Uvs(va), bu = Uvs(vb), cu = Uvs(vc);
	// 판단 1. 세 정점 인덱스에서 검색에 쓸 AABB·중심과 기하 방향·면적을 준비한다.
	for (size_t channel = 0; channel < 3; ++channel)
	{
		out.uvSignedArea[channel] = (double(bu[channel].x) - au[channel].x) * (double(cu[channel].y) - au[channel].y) -
									(double(bu[channel].y) - au[channel].y) * (double(cu[channel].x) - au[channel].x);
	}
	return out;
}
// 최근접 표면 질의에서 선택한 삼각형과 보간 좌표·거리 정보를 보관한다. 후속 속성 비교가 같은 원본 위치를 샘플링한다.
// 사용 위치 · StaticModelLowPolyQuality.h의 Closest, StaticModelLowPolyQuality.h의 Query.
struct HIT final
{
	uint32_t triangle = 0;
	std::array<double, 3> bary{};
	double squaredDistance = 0.;
};
// 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::SURFACE::Query
// 점 p에서 삼각형까지의 최근접점을 찾아 삼각형 번호·무게중심 좌표·거리 제곱을 반환한다.
inline HIT Closest(const MODEL_MESH_DATA& mesh, const TRIANGLE& t, VECTOR p, uint32_t ordinal)
{
	const VECTOR a = From(mesh.vertices[t.vertices[0]].vPosition), b = From(mesh.vertices[t.vertices[1]].vPosition),
				 c = From(mesh.vertices[t.vertices[2]].vPosition);
	const VECTOR ab = b - a, ac = c - a, ap = p - a;
	const double d1 = Dot(ab, ap), d2 = Dot(ac, ap);
	std::array<double, 3> w{};
	// 판단 1. 삼각형의 꼭짓점·모서리·면 영역을 구별해 가장 가까운 점의 barycentric 가중치를 구한다. 영역 밖까지 면 보간을 연장해 오차가 작게 계산되지 않게 한다.
	if (d1 <= 0. && d2 <= 0.)
	{
		w = {1, 0, 0};
	}
	else
	{
		const VECTOR bp = p - b;
		const double d3 = Dot(ab, bp), d4 = Dot(ac, bp);
		if (d3 >= 0. && d4 <= d3)
		{
			w = {0, 1, 0};
		}
		else
		{
			const double vc = d1 * d4 - d3 * d2;
			if (vc <= 0. && d1 >= 0. && d3 <= 0.)
			{
				const double v = d1 / (d1 - d3);
				w = {1 - v, v, 0};
			}
			else
			{
				const VECTOR cp = p - c;
				const double d5 = Dot(ab, cp), d6 = Dot(ac, cp);
				if (d6 >= 0. && d5 <= d6)
				{
					w = {0, 0, 1};
				}
				else
				{
					const double vb = d5 * d2 - d1 * d6;
					if (vb <= 0. && d2 >= 0. && d6 <= 0.)
					{
						const double v = d2 / (d2 - d6);
						w = {1 - v, 0, v};
					}
					else
					{
						const double va = d3 * d6 - d5 * d4;
						if (va <= 0. && d4 - d3 >= 0. && d5 - d6 >= 0.)
						{
							const double v = (d4 - d3) / ((d4 - d3) + (d5 - d6));
							w = {0, 1 - v, v};
						}
						else
						{
							const double inv = 1. / (va + vb + vc), v = vb * inv, z = vc * inv;
							w = {1 - v - z, v, z};
						}
					}
				}
			}
		}
	}
	const VECTOR q = a * w[0] + b * w[1] + c * w[2];
	return {ordinal, w, Dot(p - q, p - q)};
}
class SURFACE final
{
	// 삼각형 검색 계층의 공간 경계와 자식 또는 삼각형 범위를 보관한다. 거리 하한보다 먼 노드는 최근접점 탐색에서 건너뛴다.
	// 사용 위치 · StaticModelLowPolyQuality.h의 Build, StaticModelLowPolyQuality.h의 BoxDistance.
	struct NODE final
	{
		VECTOR lo, hi;
		uint32_t first = 0, count = 0, left = 0, right = 0;
	};
	// 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::SURFACE::SURFACE
	// 삼각형 구간을 공간적으로 나눠 검색 노드를 구성한다. Query는 AABB 거리를 이용해 먼 구간을 건너뛴다.
	uint32_t Build(uint32_t first, uint32_t count)
	{
		const uint32_t id = static_cast<uint32_t>(m_Nodes.size());
		m_Nodes.push_back({});
		NODE node;
		node.first = first;
		node.count = count;
		node.lo = {1.e300, 1.e300, 1.e300};
		node.hi = {-1.e300, -1.e300, -1.e300};
		// 판단 1. 삼각형 구간을 공간적으로 나눠 검색 노드를 구성한다. Query는 AABB 거리를 이용해 먼 구간을 건너뛴다.
		for (uint32_t i = first; i < first + count; ++i)
		{
			const auto& t = triangles[m_Order[i]];
			node.lo = Minimum(node.lo, t.lo);
			node.hi = Maximum(node.hi, t.hi);
		}
		if (count > 8)
		{
			const VECTOR s = node.hi - node.lo;
			const size_t axis = s.y > s.x ? (s.z > s.y ? 2u : 1u) : (s.z > s.x ? 2u : 0u);
			const auto value = [&](uint32_t index)
			{
				const auto p = triangles[index].center;
				return axis == 0 ? p.x : axis == 1 ? p.y : p.z;
			};
			std::nth_element(
				m_Order.begin() + first,
				m_Order.begin() + first + count / 2,
				m_Order.begin() + first + count,
				[&](uint32_t a, uint32_t b)
				{
					const double x = value(a), y = value(b);
					return x == y ? a < b : x < y;
				});
			node.left = Build(first, count / 2);
			node.right = Build(first + count / 2, count - count / 2);
			node.count = 0;
		}
		m_Nodes[id] = node;
		return id;
	}
	// 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::SURFACE::Query
	// 점에서 노드 AABB까지의 거리 하한을 구해 현재 최근접 후보보다 먼 노드를 제외한다.
	static double BoxDistance(const NODE& node, VECTOR p)
	{
		const VECTOR q{
			(std::clamp)(p.x, node.lo.x, node.hi.x),
			(std::clamp)(p.y, node.lo.y, node.hi.y),
			(std::clamp)(p.z, node.lo.z, node.hi.z)};
		return Dot(p - q, p - q);
	}
	const MODEL_MESH_DATA& m_Mesh;
	std::vector<NODE> m_Nodes;
	std::vector<uint32_t> m_Order;

public:
	// 같은 거리의64개 후보와 node20만개가 상한이다. 모호함이나 상한 초과를 품질 통과로 바꾸지 않는다.
	// 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::REFERENCE::CompareDirection
	bool Query(VECTOR point, double tieSquared, std::vector<HIT>& hits, uint64_t& remainingVisits) const
	{
		hits.clear();
		if (m_Nodes.empty())
		{
			return false;
		}
		std::array<uint32_t, 128> stack{};
		size_t stackCount = 1;
		double best = 1.e300;
		uint32_t visits = 0;
		// 판단 1. 같은 거리의64개 후보와 node20만개가 상한이다. 모호함이나 상한 초과를 품질 통과로 바꾸지 않는다.
		while (stackCount)
		{
			if (++visits > 200000u || !remainingVisits)
			{
				return false;
			}
			--remainingVisits;
			const auto id = stack[--stackCount];
			const auto& node = m_Nodes[id];
			if (BoxDistance(node, point) > best + tieSquared)
			{
				continue;
			}
			if (node.count)
			{
				for (uint32_t i = node.first; i < node.first + node.count; ++i)
				{
					const uint32_t index = m_Order[i];
					const auto hit = Closest(m_Mesh, triangles[index], point, index);
					if (hit.squaredDistance < best)
					{
						best = hit.squaredDistance;
						std::erase_if(
							hits,
							[&](const HIT& h)
							{
								return h.squaredDistance > best + tieSquared;
							});
					}
					if (hit.squaredDistance <= best + tieSquared)
					{
						hits.push_back(hit);
					}
					if (hits.size() > 64u)
					{
						return false;
					}
				}
			}
			else
			{
				const double a = BoxDistance(m_Nodes[node.left], point), b = BoxDistance(m_Nodes[node.right], point);
				if (stackCount + 2 > stack.size())
				{
					return false;
				}
				if (a < b)
				{
					stack[stackCount++] = node.right;
					stack[stackCount++] = node.left;
				}
				else
				{
					stack[stackCount++] = node.left;
					stack[stackCount++] = node.right;
				}
			}
		}
		return !hits.empty();
	}
	std::vector<TRIANGLE> triangles;
	std::set<std::array<uint32_t, 3>> originals;

public:
	// 입력 메시와 인덱스 범위로 삼각형 자료와 검색 계층을 준비해 반복되는 표면 간 거리 질의에 재사용한다.
	// 호출 위치 · StaticModelLowPolyQuality.h의 Engine::StaticLowPolyQuality::REFERENCE::REFERENCE에서 SURFACE 인스턴스를 생성한다.
	SURFACE(const MODEL_MESH_DATA& mesh, std::span<const uint32_t> indices, double epsilon) : m_Mesh(mesh)
	{
		triangles.reserve(indices.size() / 3);
		// 판단 1. 입력 메시와 인덱스 범위로 삼각형 자료와 검색 계층을 준비해 반복되는 표면 간 거리 질의에 재사용한다.
		for (size_t i = 0; i < indices.size(); i += 3)
		{
			const auto triangle = Triangle(mesh, indices[i], indices[i + 1], indices[i + 2]);
			originals.insert(Canonical(triangle.vertices));
			if (triangle.twiceArea > epsilon)
			{
				m_Order.push_back(static_cast<uint32_t>(triangles.size()));
				triangles.push_back(triangle);
			}
		}
		m_Nodes.reserve(m_Order.size() * 2);
		if (!m_Order.empty())
		{
			Build(0, static_cast<uint32_t>(m_Order.size()));
		}
	}
};
// 주요 사용 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::Interpolate
// 최근접점에서 보간한 재질 채널을 보관한다. 양방향 표면 비교에서 UV와 접선·법선 등 원본 속성의 오차를 판정한다.
struct ATTRIBUTES final
{
	VECTOR position, normal, tangent, binormal;
	std::array<std::array<double, 2>, 3> uv{};
	std::array<double, 4> color{};
};
// 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::REFERENCE::CompareDirection
// 삼각형 세 정점의 위치·법선·접선·UV 등 속성을 무게중심 좌표로 보간해 한 비교 표본을 만든다.
inline ATTRIBUTES Interpolate(const MODEL_MESH_DATA& mesh, const TRIANGLE& triangle, const std::array<double, 3>& w)
{
	ATTRIBUTES out;
	// 판단 1. 가장 가까운 원본 삼각형의 세 가중치를 위치에 대응하는 속성에도 사용한다. UV와 정점색 품질을 같은 표면 위치에서 비교할 수 있다.
	for (size_t i = 0; i < 3; ++i)
	{
		const uint32_t index = triangle.vertices[i];
		const auto& v = mesh.vertices[index];
		const auto uv = Uvs(v);
		out.position = out.position + From(v.vPosition) * w[i];
		out.normal = out.normal + From(v.vNormal) * w[i];
		out.tangent = out.tangent + From(v.vTangent) * w[i];
		out.binormal = out.binormal + From(v.vBinormal) * w[i];
		for (size_t c = 0; c < 3; ++c)
		{
			out.uv[c][0] += uv[c].x * w[i];
			out.uv[c][1] += uv[c].y * w[i];
		}
		const uint32_t color = mesh.hasColor0 ? mesh.color0Rgba8[index] : 0xffffffffu;
		for (size_t c = 0; c < 4; ++c)
		{
			out.color[c] += double((color >> (8 * c)) & 255u) / 255. * w[i];
		}
	}
	return out;
}
// 모델 공간의 dU/dXYZ, dV/dXYZ다. 면적비만 검사하면 사라지는 shear/anisotropy도 이 미분에는 남는다.
// 가는 면에서 Gram determinant의 두 큰 항이 상쇄되지 않도록 cross로 미분을 구한다.
// 계산 불능은 정상적인 zero gradient가 아니다. 실패 시 output을 보존하고 호출자가 원본 fallback을 고른다.
// 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::REFERENCE::CompareDirection
inline bool Gradients(
	const MODEL_MESH_DATA& mesh, const TRIANGLE& triangle, size_t channel, std::array<VECTOR, 2>& output)
{
	const auto& a = mesh.vertices[triangle.vertices[0]];
	const auto& b = mesh.vertices[triangle.vertices[1]];
	const auto& c = mesh.vertices[triangle.vertices[2]];
	const VECTOR ab = From(b.vPosition) - From(a.vPosition), ac = From(c.vPosition) - From(a.vPosition);
	const VECTOR cross = Cross(ab, ac);
	const double denominator = Dot(cross, cross);
	const auto au = Uvs(a), bu = Uvs(b), cu = Uvs(c);
	std::array<VECTOR, 2> result{};
	// 판단 1. 모델 공간의 dU/dXYZ, dV/dXYZ다. 면적비만 검사하면 사라지는 shear/anisotropy도 이 미분에는 남는다. 가는 면에서 Gram determinant의 두 큰 항이 상쇄되지 않도록 cross로 미분을 구한다. 계산 불능은 정상적인 zero gradient가 아니다. 실패 시 output을 보존하고 호출자가 원본 fallback을 고른다.
	if (!std::isfinite(denominator) || denominator <= 0.)
	{
		return false;
	}
	for (size_t axis = 0; axis < 2; ++axis)
	{
		const double u = axis == 0 ? double(bu[channel].x) - au[channel].x : double(bu[channel].y) - au[channel].y;
		const double v = axis == 0 ? double(cu[channel].x) - au[channel].x : double(cu[channel].y) - au[channel].y;
		result[axis] = (Cross(ac, cross) * u + Cross(cross, ab) * v) * (1. / denominator);
		if (!std::isfinite(result[axis].x) || !std::isfinite(result[axis].y) || !std::isfinite(result[axis].z))
		{
			return false;
		}
	}
	output = result;
	return true;
}
// 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::REFERENCE::CompareDirection
// 두 UV 값의 크기를 고려한 비교 허용량을 구해 같은 표면의 수치 오차와 실제 UV 변화를 구분한다.
inline double UvTolerance(double a, double b)
{
	// raw UV의8 float ULP를 허용하되 큰 tiling 값이 다른 island 오차를 숨기지 않도록1e-4에서 멈춘다.
	return (
		std::min)(1.e-4,
				  (std::max)(2.e-6,
							 8. * std::numeric_limits<float>::epsilon() * (std::max)({1., std::abs(a), std::abs(b)})));
}
// 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::REFERENCE::CompareDirection
// 두 표면 방향이 허용 범위 안에서 같은지 확인해 단순화 뒤의 법선·접선 변화 여부를 판정한다.
inline bool SameBasis(VECTOR a, VECTOR b)
{
	return Length(a - b) <= (std::max)(1.e-6, 1.e-3 * (std::max)(Length(a), Length(b)));
}

class REFERENCE final
{
	// 호출 위치 · StaticModelLowPolyQuality.h의 StaticLowPolyQuality::REFERENCE::Accept
	// from 표본을 to 표면에 투영해 거리와 속성 차이를 검사한다. 예산 소진·품질 실패 이유를 호출자에게 전달한다.
	bool CompareDirection(const SURFACE& from, const SURFACE& to, std::string& reason, uint64_t& remainingVisits) const
	{
		constexpr std::array<std::array<double, 3>, 7> samples{
			{{1. / 3., 1. / 3., 1. / 3.},
			 {.6, .2, .2},
			 {.2, .6, .2},
			 {.2, .2, .6},
			 {.45, .45, .1},
			 {.1, .45, .45},
			 {.45, .1, .45}}};
		std::vector<HIT> hits;
		hits.reserve(64);
		size_t changedTriangles = 0;
		for (const auto& triangle : from.triangles)
		{
			if (Cancelled(m_Cancel))
			{
				reason = "cancelled";
				return false;
			}
			// 판단 1. 원본과 같은 삼각형은 대응 표면이 이미 확정돼 있다. 변한 면에만 표면 대응 탐색 예산을 사용한다.
			if (to.originals.contains(Canonical(triangle.vertices)))
			{
				continue;
			}
			if (++changedTriangles > 16384u)
			{
				reason = "surface-work-budget";
				return false;
			}
			for (const auto& w : samples)
			{
				const auto value = Interpolate(m_Mesh, triangle, w);
				if (!to.Query(value.position, (std::max)(1.e-24, m_Extent * m_Extent * 1.e-14), hits, remainingVisits))
				{
					reason = remainingVisits ? "surface-correspondence-unknown" : "surface-query-budget";
					return false;
				}
				const auto& best = *std::min_element(
					hits.begin(),
					hits.end(),
					[](const HIT& a, const HIT& b)
					{
						return a.squaredDistance < b.squaredDistance;
					});
				if (std::sqrt(best.squaredDistance) > m_DistanceLimit)
				{
					reason = "surface-distance";
					return false;
				}
				if (Dot(triangle.cross, to.triangles[best.triangle].cross) < 0.)
				{
					reason = "surface-face-orientation";
					return false;
				}
				const auto reference = Interpolate(m_Mesh, to.triangles[best.triangle], best.bary);
				// 판단 2. 어떤 등거리 chart를 고르느냐에 따라 UV/TBN/color가 달라지면 보수적으로 원본을 유지한다.
				for (const auto& hit : hits)
				{
					const auto other = Interpolate(m_Mesh, to.triangles[hit.triangle], hit.bary);
					for (size_t channel = 0; channel < 3; ++channel)
					{
						if (m_Active[channel])
						{
							for (size_t axis = 0; axis < 2; ++axis)
							{
								if (std::abs(other.uv[channel][axis] - reference.uv[channel][axis]) >
									UvTolerance(other.uv[channel][axis], reference.uv[channel][axis]))
								{
									reason = "surface-chart-ambiguous";
									return false;
								}
							}
						}
					}
					if (!SameBasis(other.normal, reference.normal) || !SameBasis(other.tangent, reference.tangent) ||
						!SameBasis(other.binormal, reference.binormal))
					{
						reason = "surface-basis-ambiguous";
						return false;
					}
					for (size_t channel = 0; channel < 4; ++channel)
					{
						if (std::abs(other.color[channel] - reference.color[channel]) > 2.e-6)
						{
							reason = "surface-color-ambiguous";
							return false;
						}
					}
				}
				for (size_t channel = 0; channel < 3; ++channel)
				{
					if (m_Active[channel])
					{
						for (size_t axis = 0; axis < 2; ++axis)
						{
							if (std::abs(value.uv[channel][axis] - reference.uv[channel][axis]) >
								UvTolerance(value.uv[channel][axis], reference.uv[channel][axis]))
							{
								reason = "uv-interpolation";
								return false;
							}
						}
						std::array<VECTOR, 2> a{}, b{};
						if (!Gradients(m_Mesh, triangle, channel, a) ||
							!Gradients(m_Mesh, to.triangles[best.triangle], channel, b))
						{
							reason = "uv-jacobian-unknown";
							return false;
						}
						for (size_t axis = 0; axis < 2; ++axis)
						{
							if (Length(a[axis] - b[axis]) >
								(std::max)(1.e-12, 2.e-3 * (std::max)(Length(a[axis]), Length(b[axis]))))
							{
								reason = "uv-jacobian";
								return false;
							}
						}
					}
				}
				if (!SameBasis(value.normal, reference.normal) || !SameBasis(value.tangent, reference.tangent) ||
					!SameBasis(value.binormal, reference.binormal))
				{
					reason = "basis-interpolation";
					return false;
				}
				for (size_t channel = 0; channel < 4; ++channel)
				{
					if (std::abs(value.color[channel] - reference.color[channel]) > 2.e-6)
					{
						reason = "color-interpolation";
						return false;
					}
				}
			}
		}
		return true;
	}
	const MODEL_MESH_DATA& m_Mesh;
	const std::atomic_bool* m_Cancel;
	double m_Extent = 0., m_AreaEpsilon = 0., m_DistanceLimit = 0.;
	std::array<bool, 3> m_Active{}, m_OrientationActive{};
	std::vector<std::array<uint32_t, 3>> m_IncidentSigns;
	std::unique_ptr<SURFACE> m_Source;

public:
	// 호출 위치 · StaticModelLowPoly.cpp의 Simplify
	// 원본 표면 비교에 필요한 검색 자료의 준비 여부를 반환한다. 실패 시 후보를 승인할 근거가 없다.
	bool Ready() const noexcept
	{
		return m_Source != nullptr;
	}
	// 호출 위치 · StaticModelLowPoly.cpp의 Simplify
	// 후보 인덱스로 표면을 구성하고 원본과 비교해 허용할 수 있는지 결정한다. 실패 이유는 reason으로 돌려준다.
	bool Accept(std::span<const uint32_t> indices, std::string& reason) const
	{
		reason.clear();
		// 판단 1. 후보 인덱스로 표면을 구성하고 원본과 비교해 허용할 수 있는지 결정한다.
		if (Cancelled(m_Cancel))
		{
			reason = "cancelled";
			return false;
		}
		if (!m_Source)
		{
			reason = "source-quality-budget-or-invalid";
			return false;
		}
		if (indices.size() % 3 || indices.empty() || indices.size() > m_Mesh.indices.size() ||
			std::any_of(
				indices.begin(),
				indices.end(),
				[&](uint32_t i)
				{
					return i >= m_Mesh.vertices.size();
				}))
		{
			reason = "invalid-candidate-indices";
			return false;
		}
		for (size_t first = 0; first < indices.size(); first += 3)
		{
			const auto t = Triangle(m_Mesh, indices[first], indices[first + 1], indices[first + 2]);
			if (m_Source->originals.contains(Canonical(t.vertices)))
			{
				continue;
			}
			if (t.twiceArea <= m_AreaEpsilon)
			{
				reason = "new-geometry-degenerate";
				return false;
			}
			const auto normal = From(m_Mesh.vertices[t.vertices[0]].vNormal) +
								From(m_Mesh.vertices[t.vertices[1]].vNormal) +
								From(m_Mesh.vertices[t.vertices[2]].vNormal);
			// 판단 2. 후보 삼각형의 방향이 원본 표면과 반대로 뒤집히면 정점 수를 줄였어도 채택하지 않는다. 조명과 뒷면 제거 결과가 달라질 수 있다.
			if (Dot(t.cross, normal) < -t.twiceArea * 1.e-6)
			{
				reason = "new-face-normal-reversal";
				return false;
			}
			for (size_t channel = 0; channel < 3; ++channel)
			{
				if (m_OrientationActive[channel])
				{
					if (std::abs(t.uvSignedArea[channel]) <= 1.e-12)
					{
						reason = "new-uv-degenerate";
						return false;
					}
					uint32_t expected = 0;
					for (uint32_t vertex : t.vertices)
					{
						const uint32_t mask = m_IncidentSigns[vertex][channel];
						if ((mask != 1u && mask != 2u) || (expected && expected != mask))
						{
							reason = "uv-orientation-unknown";
							return false;
						}
						expected = mask;
					}
					if ((t.uvSignedArea[channel] > 0. ? 1u : 2u) != expected)
					{
						reason = "new-uv-orientation-reversal";
						return false;
					}
				}
			}
		}
		SURFACE candidate(m_Mesh, indices, m_AreaEpsilon);
		// 양방향 합계400만 node 방문으로 하나의 품질 시도 비용도 제한한다. retry는 최대4회다.
		uint64_t remainingVisits = 4000000u;
		return CompareDirection(candidate, *m_Source, reason, remainingVisits) &&
			   CompareDirection(*m_Source, candidate, reason, remainingVisits);
	}

public:
	// source BVH/incident 참조는 retry 전체에서 한 번만 만든다. 면13만개 상한은 추가 CPU 자료를 제한한다.
	// 호출 위치 · StaticModelLowPoly.cpp의 Simplify가 입력 메시와 허용 오차로 기준 표면을 만들고 단순화 후보 검증 동안 보관한다.
	REFERENCE(const MODEL_MESH_DATA& mesh, double maximumRelativeError, const std::atomic_bool* cancel)
		: m_Mesh(mesh), m_Cancel(cancel)
	{
		// 판단 1. source BVH/incident 참조는 retry 전체에서 한 번만 만든다. 면13만개 상한은 추가 CPU 자료를 제한한다.
		if (mesh.indices.empty() || mesh.indices.size() % 3 || mesh.indices.size() / 3 > 131072u ||
			mesh.vertices.empty() || mesh.vertices.size() > 1048576u || Cancelled(cancel))
		{
			return;
		}
		if (std::any_of(
				mesh.indices.begin(),
				mesh.indices.end(),
				[&](uint32_t i)
				{
					return i >= mesh.vertices.size();
				}))
		{
			return;
		}
		VECTOR lo{1.e300, 1.e300, 1.e300}, hi{-1.e300, -1.e300, -1.e300};
		for (const auto& vertex : mesh.vertices)
		{
			lo = Minimum(lo, From(vertex.vPosition));
			hi = Maximum(hi, From(vertex.vPosition));
		}
		m_Extent = Length(hi - lo);
		m_AreaEpsilon = (std::max)(1.e-24, m_Extent * m_Extent * 1.e-12);
		m_DistanceLimit = (std::max)(m_Extent * 1.e-7, m_Extent * maximumRelativeError);
		m_IncidentSigns.resize(mesh.vertices.size());
		m_Source = std::make_unique<SURFACE>(mesh, mesh.indices, m_AreaEpsilon);
		const std::array<bool, 3> present{true, mesh.hasTexcoord1, mesh.hasTexcoord2};
		// UV 면적0도 (U,0)처럼 변하는1차원 mapping일 수 있다. 보간/미분 활성과 방향 판정을 분리한다.
		std::array<std::array<double, 2>, 3> uvMinimum{}, uvMaximum{};
		for (size_t channel = 0; channel < 3; ++channel)
		{
			uvMinimum[channel] = {1.e300, 1.e300};
			uvMaximum[channel] = {-1.e300, -1.e300};
		}
		for (uint32_t vertex : mesh.indices)
		{
			const auto uv = Uvs(mesh.vertices[vertex]);
			for (size_t channel = 0; channel < 3; ++channel)
			{
				if (present[channel])
				{
					uvMinimum[channel][0] = (std::min)(uvMinimum[channel][0], double(uv[channel].x));
					uvMinimum[channel][1] = (std::min)(uvMinimum[channel][1], double(uv[channel].y));
					uvMaximum[channel][0] = (std::max)(uvMaximum[channel][0], double(uv[channel].x));
					uvMaximum[channel][1] = (std::max)(uvMaximum[channel][1], double(uv[channel].y));
				}
			}
		}
		for (size_t channel = 0; channel < 3; ++channel)
		{
			m_Active[channel] = present[channel] && (uvMinimum[channel][0] < uvMaximum[channel][0] ||
													 uvMinimum[channel][1] < uvMaximum[channel][1]);
		}
		for (const auto& t : m_Source->triangles)
		{
			for (size_t channel = 0; channel < 3; ++channel)
			{
				if (present[channel] && std::abs(t.uvSignedArea[channel]) > 1.e-12)
				{
					m_OrientationActive[channel] = true;
					for (uint32_t i : t.vertices)
					{
						m_IncidentSigns[i][channel] |= t.uvSignedArea[channel] > 0. ? 1u : 2u;
					}
				}
			}
		}
	}
};
NS_END
