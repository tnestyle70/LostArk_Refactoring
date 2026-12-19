#include "MapStaticChunkObject.h"
#include "Client_StdDefines.h"
#include "Engine_RenderTypes.h"
#include "MapStaticBatchObject.h"
#include "MapGpuScene.h"
#include "MapAssetRenderUtils.h"
#include "MapStaticProxyBaker.h"
#include "GameInstance.h"
#include "Model.h"
#include "MeshLod.h"
#include "Shader.h"
#include "Profiler.h"

// Admission cannot save two draws unless at least three original mesh
// groups exist. Share this limit with preparation to avoid dead chunks.
static constexpr uint32_t MINIMUM_CHUNK_SOURCE_DRAWS = 3u;
static constexpr uint32_t MINIMUM_PROXY_BUILD_DRAWS = 16u;
static constexpr uint32_t MINIMUM_PROXY_VISIBLE_DRAWS = 8u;
static constexpr float PROXY_CELL_METRES = 64.f;

// A world-space texel must cover at most one output pixel. Bound the
// perspective derivative over the entire source sphere, including off-axis
// depth variation; unsupported/near-plane projections retain the source.
// 호출 위치 · CMapStaticChunkObject::Resolve_ProxySelection (center에 instance.WorldBoundsCenter 전달)
// 위치 벡터를 입력 행렬 기준으로 변환한다. 계산 입력은 XMLoadFloat3(&center), XMLoadFloat4x4(&camera.lodView)이다.
static bool ProxyDensityFits(
	const MAP_CAMERA_CULL_SNAPSHOT& camera,
	const float2_t& viewport,
	const float3_t& center,
	float radius,
	float texelsPerUnit)
{
	const auto& p = camera.projection;

	if (!(camera.lodViewScale > 0.f) || !(texelsPerUnit > 0.f) || !(radius >= 0.f) || p._14 != 0.f || p._24 != 0.f ||
		p._34 != 1.f || p._44 != 0.f || p._12 != 0.f || p._21 != 0.f || p._13 != 0.f || p._23 != 0.f || p._41 != 0.f ||
		p._42 != 0.f || !(p._11 > 0.f) || !(p._22 > 0.f) || !(p._33 > 1.f) || !(p._43 < 0.f))
	{
		return false;
	}

	float3_t view{};

	XMStoreFloat3(&view, XMVector3TransformCoord(XMLoadFloat3(&center), XMLoadFloat4x4(&camera.lodView)));

	const double r = double(radius) * camera.lodViewScale;
	const double depth = double(view.z) - r;

	if (!(depth > -double(p._43) / p._33))
	{
		return false;
	}

	const double lateral = (std::max)(std::abs(double(view.x)), std::abs(double(view.y))) + r;
	const double pixels = (std::max)(double(p._11) * viewport.x, double(p._22) * viewport.y) * .5;
	const double density = 1.4142135623730951 * pixels * camera.lodViewScale * (depth + lateral) / (depth * depth);

	return std::isfinite(density) && density > 0. && density <= texelsPerUnit;
}

// source의 실제 world bounds와 독립 측정 오차를 화면 픽셀로 보수적으로
// 변환한다. 근평면/비표준 투영/1px 초과는 원본을 남겨 팝핑을 방지한다.
// 호출 위치 · CMapStaticChunkObject::Resolve_RenderSelection
static bool ClusterSourceFits(
	const MAP_CAMERA_CULL_SNAPSHOT& camera,
	const float2_t& viewport,
	const Engine::CModel::STATIC_CLUSTER_SOURCE_RANGE& source)
{
	const auto& p = camera.projection;

	if (!(camera.lodViewScale > 0.f) || p._14 != 0.f || p._24 != 0.f || p._34 != 1.f || p._44 != 0.f || p._12 != 0.f ||
		p._21 != 0.f || p._13 != 0.f || p._23 != 0.f || p._41 != 0.f || p._42 != 0.f || !(p._11 > 0.f) ||
		!(p._22 > 0.f) || !(p._33 > 1.f) || !(p._43 < 0.f))
	{
		return false;
	}

	float3_t center{}, view{};

	XMStoreFloat3(&center, (XMLoadFloat3(&source.boundsMin) + XMLoadFloat3(&source.boundsMax)) * .5f);

	const float radius = std::nextafter(
		XMVectorGetX(XMVector3Length(XMLoadFloat3(&source.boundsMax) - XMLoadFloat3(&center))),
		INFINITY);

	XMStoreFloat3(&view, XMVector3TransformCoord(XMLoadFloat3(&center), XMLoadFloat4x4(&camera.lodView)));

	const double r = double(radius) * camera.lodViewScale,
				 error = double(source.maximumWorldError) * camera.lodViewScale;
	const double depth = double(view.z) - r;
	const double lateral = (std::max)(std::abs(double(view.x)), std::abs(double(view.y))) + r;
	const double pixels = (std::max)(double(p._11) * viewport.x, double(p._22) * viewport.y) * .5;

	if (!(depth > -double(p._43) / p._33 + error) || !(pixels > 0.) || !(error >= 0.))
	{
		return false;
	}

	const double projected = pixels * error * (depth + lateral) / (depth * (depth - error));

	return std::isfinite(projected) && projected <= 1.;
}

// 대표 호출 위치 · CMapStaticChunkObject::Stage 내부 람다 (a에 first.batch->m_RenderProfile 전달)
// renderMode, cullMode, x, y 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
static bool SameProfile(const MAP_ASSET_RENDER_PROFILE& a, const MAP_ASSET_RENDER_PROFILE& b)
{
	return a.renderMode == b.renderMode && a.cullMode == b.cullMode && a.uvScale.x == b.uvScale.x &&
		   a.uvScale.y == b.uvScale.y && a.uvSpeed.x == b.uvSpeed.x && a.uvSpeed.y == b.uvSpeed.y &&
		   a.opacity == b.opacity && a.opacityPower == b.opacityPower && a.emissiveIntensity == b.emissiveIntensity &&
		   a.specularIntensity == b.specularIntensity && a.specularPower == b.specularPower &&
		   a.colorTint.x == b.colorTint.x && a.colorTint.y == b.colorTint.y && a.colorTint.z == b.colorTint.z &&
		   a.colorTint.w == b.colorTint.w && a.triplanarHeightScale == b.triplanarHeightScale;
}
// 대표 호출 위치 · CMapStaticChunkObject::Stage
// 클러스터 정점·인덱스와 인스턴스 수에 각 자료형 크기를 곱해 정적 청크의 기하 바이트 수를 추정한다.
static uint64_t GeometryBytes(const Engine::CModel::STATIC_CLUSTER_STATS& s)
{
	return uint64_t(s.clusterVertices) * (sizeof(VTXMESH) + sizeof(uint32_t)) +
		   uint64_t(s.nearIndices + uint64_t(s.hasFarGeometry ? s.farIndices : 0) * 2u) * sizeof(uint32_t) +
		   uint64_t(s.sourceCount) * sizeof(VTXMESHINSTANCE);
}

// valid 조건이 꺼진 경우 false를 반환한다. owner가 관리하는 상태의 조회를 Resolve_RenderSelection에 맡긴다.

bool MAP_CHUNK_CLAIM::Is_Active(uint32_t member) const
{
	if (!valid)
	{
		return false;
	}

	if (owner)
	{
		owner->Resolve_RenderSelection();
	}

	return valid && frameActive &&
		   (member == UINT32_MAX || (member < activeMembers.size() && activeMembers[member] != 0u));
}

void MAP_CHUNK_CLAIM::Invalidate_FrameSelection() noexcept
{
	// 배치의 임시 숨김은 source range와 GPU geometry를 바꾸지 않는다.
	// 다음 Is_Active가 바뀐 visible source로 다시 선택하도록 프레임 캐시만 버린다.
	frameActive = false;
	std::fill(activeMembers.begin(), activeMembers.end(), uint8_t(0));

	if (owner)
	{
		owner->m_Far = false;
		owner->m_SelectionResolved = false;
	}
}

NS_BEGIN(Client)

// 호출 위치 · CMapAssetManager::Load_Area(MapAssetManager.cpp)
void CMapStaticChunkObject::Stage(
	uint32_t levelIndex,
	span<const shared_ptr<CMapStaticBatchObject>> batches,
	const MAP_FRUSTUM_CULLING_POLICY& culling,
	const shared_ptr<MAP_CHUNK_POLICY>& policy,
	vector<shared_ptr<CMapStaticChunkObject>>& output,
	MAP_CHUNK_BUILD_STATS& stats,
	const uint64_t gpuByteBudget)
{
	// 여러 Movie Area는 Level의 남은 예산을 나눠 쓴다. 기존 베른 상한을 넘기지 않고
	// 예산이 없으면 원본 batch를 그대로 유지하며 파생 후보/geometry도 준비하지 않는다.
	const uint64_t budget = (std::min)(gpuByteBudget, DefaultGpuByteBudget);

	if (stats.gpuBytes >= budget)
	{
		return;
	}

	const auto start = std::chrono::steady_clock::now();
	// Engine::CProfilerScope preparation(CGameInstance::Get().Get_Profiler(), "Map.Chunk.Prepare");
	// CMapStaticChunkObject::Stage에서 한 번의 처리 동안 batch, mesh를 같은 항목으로 취급한다.
	struct MEMBER
	{
		shared_ptr<CMapStaticBatchObject> batch;
		uint32_t mesh;
	};
	// CMapStaticChunkObject::Stage의 cells에서 members, estimate를 함께 보관한다.
	struct GROUP
	{
		vector<MEMBER> members;
		uint64_t estimate = 0;
		uint32_t conservativeDraws = 0u;
	};
	map<tuple<int64_t, int64_t, bool>, vector<GROUP>> cells;

	// 판단 1. groups에 넣을 값은 batches의 각 항목에서 가져온다.
	for (const auto& b : batches)
	{
		// 판단 1-1. b의 멤버 m_Instances에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!b || !b->m_pModelCom || b->m_pModelCom->Has_AuthoredStaticLod() || b->m_Instances.empty() ||
			b->m_RenderProfile.opacity < 1.f || b->m_RenderProfile.uvSpeed.x != 0.f ||
			b->m_RenderProfile.uvSpeed.y != 0.f)
		{
			continue;
		}

		const auto& center = b->m_Instances.front().WorldBoundsCenter;

		// 판단 1-2. center.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(center.x) || !std::isfinite(center.z) || std::abs(center.x) > 1.e8f ||
			std::abs(center.z) > 1.e8f)
		{
			continue;
		}

		auto& groups = cells[{
			static_cast<int64_t>(std::floor(center.x / CellMetres)),
			static_cast<int64_t>(std::floor(center.z / CellMetres)),
			b->m_bMirrored}];

		b->m_ChunkClaims.resize(b->m_pModelCom->Get_NumMeshes());
		b->m_ChunkClaimMemberIndices.resize(b->m_pModelCom->Get_NumMeshes(), UINT32_MAX);

		for (uint32_t mesh = 0; mesh < b->m_pModelCom->Get_NumMeshes(); ++mesh)
		{
			if (!b->m_pModelCom->Can_ShareStaticClusterMaterialWith(mesh, *b->m_pModelCom, mesh))
			{
				continue;
			}

			const uint64_t estimate = uint64_t(b->m_pModelCom->Get_MeshIndexCount(mesh)) * b->m_Instances.size() * 88u;

			if (!estimate || estimate > 24u * 1024u * 1024u)
			{
				continue;
			}

			auto found = std::find_if(
				groups.begin(),
				groups.end(),
				[&](const GROUP& g)
				{
					const auto& first = g.members.front();

					return g.members.size() < 8u && g.estimate + estimate <= 24u * 1024u * 1024u &&
						   SameProfile(first.batch->m_RenderProfile, b->m_RenderProfile) &&
						   first.batch->m_pModelCom->Can_ShareStaticClusterMaterialWith(
							   first.mesh,
							   *b->m_pModelCom,
							   mesh);
				});

			// 판단 1-3. groups의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 groups에 결과를 추가한다.
			if (found == groups.end())
			{
				groups.push_back({});
				found = std::prev(groups.end());
			}

			found->members.push_back({b, mesh});
			found->estimate += estimate;
		}
	}

	vector<GROUP*> ranked;

	for (auto& [cell, groups] : cells)
	{
		for (auto& g : groups)
		{
			// 같은 geometry/RNM bank는 원본 instancing 하나로 세어 생성 전에
			// draw 이득이 명확한 그룹만 남긴다. 런타임은 실제 LOD/가시성으로 재검사한다.
			vector<size_t> representatives;

			for (size_t i = 0u; i < g.members.size(); ++i)
			{
				const auto& member = g.members[i];
				const bool combined = std::any_of(
					representatives.begin(),
					representatives.end(),
					[&](size_t index)
					{
						const auto& first = g.members[index];

						return first.mesh == member.mesh &&
							   (first.batch->m_pModelCom->Can_ShareStaticInstanceStateWith(
									*member.batch->m_pModelCom) ||
								first.batch->m_pModelCom->Can_BatchStaticLightingWith(*member.batch->m_pModelCom));
					});

				if (!combined)
				{
					representatives.push_back(i);
				}
			}

			g.conservativeDraws = static_cast<uint32_t>(representatives.size());

			if (g.conservativeDraws >= MINIMUM_CHUNK_SOURCE_DRAWS)
			{
				ranked.push_back(&g);
			}
		}
	}

	std::stable_sort(
		ranked.begin(),
		ranked.end(),
		[](const GROUP* a, const GROUP* b)
		{
			return double(a->conservativeDraws - 1u) / double(a->estimate) >
				   double(b->conservativeDraws - 1u) / double(b->estimate);
		});
	output.reserve(output.size() + ranked.size());

	auto cache = Engine::CModel::Create_StaticClusterBuildCache();

	for (const auto* group : ranked)
	{
		if (!cache || group->estimate > budget - stats.gpuBytes)
		{
			++stats.rejectedGroups;
			continue;
		}

		vector<Engine::CModel::STATIC_CLUSTER_SOURCE> sources;
#ifdef _DEBUG
		vector<string> sourceAssetIds;
#endif
		vector<SOURCE_MEMBER> mappedMembers;
		mappedMembers.reserve(group->members.size());

		for (const auto& member : group->members)
		{
			SOURCE_MEMBER mapped;
			mapped.batch = member.batch;
			mapped.mesh = member.mesh;
			mapped.sourceSlots.resize(member.batch->m_Instances.size(), UINT32_MAX);

			for (uint32_t i = 0u; i < member.batch->m_Instances.size(); ++i)
			{
				const auto& instance = member.batch->m_Instances[i];

				if (!instance.Visible || instance.Suppressed || instance.CameraPreviewSuppressed)
				{
					continue;
				}

				VTXMESHINSTANCE gpu{};
				gpu.World = instance.World;
				gpu.WorldInvTranspose = instance.WorldInvTranspose;
				gpu.vLightmapScaleBias = instance.BakedLighting.scaleBias;
				gpu.vLightmapAverageScale = instance.BakedLighting.averageScale;
				gpu.vLightmapDirectionalScale = instance.BakedLighting.directionalScale;
				gpu.vStaticShadowScaleBias = instance.BakedLighting.shadowScaleBias;
				gpu.vSourceWindOwnerPosition = instance.SourceWind.actorPositionSourceCm;
				gpu.vSourceWindDimensionsAndRadius = instance.SourceWind.objectDimensionsAndRadiusSourceCm;
				mapped.sourceSlots[i] = static_cast<uint32_t>(sources.size());
				sources.push_back({member.batch->m_pModelCom.get(), member.mesh, instance.PlacementId, gpu});
#ifdef _DEBUG
				sourceAssetIds.push_back(member.batch->m_AssetId);
#endif
			}

			mappedMembers.push_back(std::move(mapped));
		}

		shared_ptr<Engine::CModel> model;
		Engine::CModel::STATIC_CLUSTER_STATS built{};

		if (sources.size() < 2u || Engine::CModel::Create_StaticCluster(sources, {}, *cache, model, built) != S_OK ||
			!model || !built.hasFarGeometry || GeometryBytes(built) > budget - stats.gpuBytes)
		{
			++stats.rejectedGroups;
			continue;
		}

		const auto& first = group->members.front().batch;
		DESC d;
		d.prototypeLevelIndex = levelIndex;
		d.model = model;
		d.timeSource = first;
		d.profile = first->m_RenderProfile;
		d.culling = culling;
		d.mirrored = first->m_bMirrored;
		d.claim = std::make_shared<MAP_CHUNK_CLAIM>();
		d.claim->policy = policy;
		d.sourceDraws = static_cast<uint32_t>(group->members.size());
		d.members = std::move(mappedMembers);
#ifdef _DEBUG
		d.sourceAssetIds = std::move(sourceAssetIds);
#endif
		shared_ptr<CGameObject> object;

		if (FAILED(
				CGameInstance::Get()
					.Add_GameObject_to_Layer(levelIndex, PrototypeTag, levelIndex, LayerTag, &d, &object)))
		{
			++stats.rejectedGroups;
			continue;
		}

		auto chunk = std::dynamic_pointer_cast<CMapStaticChunkObject>(object);

		if (!chunk)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(levelIndex, LayerTag, object);
			++stats.rejectedGroups;
			continue;
		}

		output.push_back(chunk);

		// Claims publish only after both model buffers and the live object exist.
		for (uint32_t i = 0u; i < group->members.size(); ++i)
		{
			const auto& member = group->members[i];
			member.batch->m_bTrackProxySources = true;
			member.batch->m_ChunkClaims[member.mesh] = d.claim;
			member.batch->m_ChunkClaimMemberIndices[member.mesh] = i;
		}

		++stats.chunks;
		stats.sourceDraws += d.sourceDraws;
		stats.sources += built.sourceCount;
		stats.farChunks += built.hasFarGeometry ? 1u : 0u;
		stats.gpuBytes += GeometryBytes(built);
		stats.nearIndices += built.nearIndices;
		stats.farIndices += built.hasFarGeometry ? built.farIndices : built.nearIndices;
	}

	stats.buildMilliseconds =
		std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

	const string report = "[MapChunk] Prepared " + std::to_string(stats.chunks) + " chunks / " +
						  std::to_string(stats.sourceDraws) + " source draws / " + std::to_string(stats.farChunks) +
						  " HLOD / " + std::to_string(stats.gpuBytes) + " GPU bytes / " +
						  std::to_string(stats.rejectedGroups) + " rejected / " +
						  std::to_string(stats.buildMilliseconds) + " ms\n";

	OutputDebugStringA(report.c_str());
}

// device, context를 기반 클래스 CGameObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CMapStaticChunkObject::CMapStaticChunkObject(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
	: CGameObject(device, context)
{
}

// prototype를 기반 클래스 CGameObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CMapStaticChunkObject::CMapStaticChunkObject(const CMapStaticChunkObject& prototype) : CGameObject(prototype)
{
}

CMapStaticChunkObject::~CMapStaticChunkObject()
{
	if (m_Claim && m_Claim->owner == this)
	{
		m_Claim->owner = nullptr;
		m_Claim->frameActive = false;
	}
}

// 프록시 아틀라스 정책이 활성인 경우에만 정적 청크의 대체 표시 자원을 준비하고 결과를 진단 로그에 남긴다.
void CMapStaticChunkObject::Stage_Proxy(
	uint32_t levelIndex,
	span<const shared_ptr<CMapStaticBatchObject>> batches,
	const MAP_FRUSTUM_CULLING_POLICY& culling,
	const shared_ptr<MAP_CHUNK_POLICY>& policy,
	vector<shared_ptr<CMapStaticChunkObject>>& output,
	MAP_CHUNK_BUILD_STATS& stats)
{
	if (!policy || !policy->atlasEnabled)
	{
		return;
	}

	const auto start = std::chrono::steady_clock::now();

	// Engine::CProfilerScope preparation(CGameInstance::Get().Get_Profiler(), "Map.Proxy.Prepare");
	constexpr uint64_t geometryLimit = 64ull * 1024ull * 1024ull;
	constexpr uint64_t budget = 512ull * 1024ull * 1024ull;
	constexpr uint32_t sourceLimit = 256u;
	// CMapStaticChunkObject::Stage_Proxy에서 한 번의 처리 동안 batch, mesh를 같은 항목으로 취급한다.
	struct MEMBER
	{
		shared_ptr<CMapStaticBatchObject> batch;
		uint32_t mesh = 0u;
	};
	// CMapStaticChunkObject::Stage_Proxy의 cells에서 members, estimate를 함께 보관한다.
	struct GROUP
	{
		vector<MEMBER> members;
		uint64_t estimate = 0u;
		uint32_t sourceCount = 0u, drawCount = 0u;
	};
	map<tuple<int64_t, int64_t, bool>, vector<GROUP>> cells;

	for (const auto& batch : batches)
	{
		// 판단 1. batch의 멤버 m_Instances에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!batch || !batch->m_pModelCom || batch->m_pModelCom->Has_AuthoredStaticLod() ||
			batch->m_Instances.empty() || batch->m_RenderProfile.renderMode != MAP_ASSET_RENDER_MODE::DEFERRED ||
			batch->m_RenderProfile.opacity != 1.f || batch->m_RenderProfile.uvSpeed.x != 0.f ||
			batch->m_RenderProfile.uvSpeed.y != 0.f)
		{
			continue;
		}

		const auto& center = batch->m_Instances.front().WorldBoundsCenter;

		// 판단 2. center.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(center.x) || !std::isfinite(center.z) || std::abs(center.x) > 1.e8f ||
			std::abs(center.z) > 1.e8f)
		{
			continue;
		}

		const auto sourceCount = static_cast<uint32_t>(std::count_if(
			batch->m_Instances.begin(),
			batch->m_Instances.end(),
			[](const auto& instance)
			{
				return instance.Visible && !instance.Suppressed && !instance.CameraPreviewSuppressed;
			}));

		if (sourceCount == 0u || sourceCount > sourceLimit)
		{
			continue;
		}

		auto& groups = cells[{
			static_cast<int64_t>(std::floor(center.x / PROXY_CELL_METRES)),
			static_cast<int64_t>(std::floor(center.z / PROXY_CELL_METRES)),
			batch->m_bMirrored}];

		batch->m_ChunkClaims.resize(batch->m_pModelCom->Get_NumMeshes());
		batch->m_ChunkClaimMemberIndices.resize(batch->m_pModelCom->Get_NumMeshes(), UINT32_MAX);

		for (uint32_t mesh = 0u; mesh < batch->m_pModelCom->Get_NumMeshes(); ++mesh)
		{
			if (!batch->m_pModelCom->Can_BakeStaticProxy(mesh))
			{
				continue;
			}

			// A conservative preflight; xatlas and CModel enforce actual bytes.
			const uint64_t estimate = uint64_t(batch->m_pModelCom->Get_MeshIndexCount(mesh)) * sourceCount * 88u;

			if (estimate == 0u || estimate > geometryLimit)
			{
				continue;
			}

			auto found = std::find_if(
				groups.begin(),
				groups.end(),
				[&](const GROUP& group)
				{
					return group.sourceCount + sourceCount <= sourceLimit &&
						   group.estimate + estimate <= geometryLimit &&
						   SameProfile(group.members.front().batch->m_RenderProfile, batch->m_RenderProfile);
				});

			// 판단 3. groups의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 groups에 결과를 추가한다.
			if (found == groups.end())
			{
				groups.push_back({});
				found = std::prev(groups.end());
			}

			found->members.push_back({batch, mesh});
			found->sourceCount += sourceCount;
			found->estimate += estimate;
		}
	}

	vector<GROUP*> ranked;

	for (auto& [cell, groups] : cells)
	{
		// 판단 4. representatives에 넣을 값은 groups의 각 항목에서 가져온다.
		for (auto& group : groups)
		{
			vector<size_t> representatives;

			for (size_t i = 0u; i < group.members.size(); ++i)
			{
				const auto& member = group.members[i];
				const bool combined = std::any_of(
					representatives.begin(),
					representatives.end(),
					[&](size_t index)
					{
						const auto& first = group.members[index];

						return first.mesh == member.mesh &&
							   (first.batch->m_pModelCom->Can_ShareStaticInstanceStateWith(
									*member.batch->m_pModelCom) ||
								first.batch->m_pModelCom->Can_BatchStaticLightingWith(*member.batch->m_pModelCom));
					});

				if (!combined)
				{
					representatives.push_back(i);
				}
			}

			group.drawCount = static_cast<uint32_t>(representatives.size());

			if (group.drawCount >= MINIMUM_PROXY_BUILD_DRAWS)
			{
				ranked.push_back(&group);
			}
		}
	}

	std::stable_sort(
		ranked.begin(),
		ranked.end(),
		[](const GROUP* a, const GROUP* b)
		{
			return double(a->drawCount - 1u) / double(a->estimate) > double(b->drawCount - 1u) / double(b->estimate);
		});
	output.reserve(output.size() + ranked.size());

	auto cache = Engine::CModel::Create_StaticClusterBuildCache();
	unique_ptr<CMapStaticProxyBaker> baker;

	for (const auto* group : ranked)
	{
		if (!cache || stats.gpuBytes >= budget)
		{
			++stats.rejectedGroups;
			continue;
		}

		const auto& first = group->members.front().batch;

		if (!baker)
		{
			baker = std::make_unique<CMapStaticProxyBaker>(first->m_pDevice, first->m_pContext);
		}

		vector<Engine::CModel::STATIC_CLUSTER_SOURCE> sources;
		sources.reserve(group->sourceCount);
		DESC d;
		d.prototypeLevelIndex = levelIndex;
		d.timeSource = first;
		d.profile = first->m_RenderProfile;
		d.culling = culling;
		d.mirrored = first->m_bMirrored;
		d.proxy = true;
		d.sourceDraws = group->drawCount;
		d.members.reserve(group->members.size());

		for (const auto& member : group->members)
		{
			SOURCE_MEMBER mapped;
			mapped.batch = member.batch;
			mapped.mesh = member.mesh;
			mapped.sourceSlots.resize(member.batch->m_Instances.size(), UINT32_MAX);

			for (uint32_t i = 0u; i < member.batch->m_Instances.size(); ++i)
			{
				const auto& instance = member.batch->m_Instances[i];

				if (!instance.Visible || instance.Suppressed || instance.CameraPreviewSuppressed)
				{
					continue;
				}

				VTXMESHINSTANCE gpu{};
				gpu.World = instance.World;
				gpu.WorldInvTranspose = instance.WorldInvTranspose;
				gpu.vLightmapScaleBias = instance.BakedLighting.scaleBias;
				gpu.vLightmapAverageScale = instance.BakedLighting.averageScale;
				gpu.vLightmapDirectionalScale = instance.BakedLighting.directionalScale;
				gpu.vStaticShadowScaleBias = instance.BakedLighting.shadowScaleBias;
				gpu.vSourceWindOwnerPosition = instance.SourceWind.actorPositionSourceCm;
				gpu.vSourceWindDimensionsAndRadius = instance.SourceWind.objectDimensionsAndRadiusSourceCm;
				mapped.sourceSlots[i] = static_cast<uint32_t>(sources.size());
				sources.push_back({member.batch->m_pModelCom.get(), member.mesh, instance.PlacementId, gpu});
#ifdef _DEBUG
				d.sourceAssetIds.push_back(member.batch->m_AssetId);
#endif
			}

			d.members.push_back(std::move(mapped));
		}

		Engine::CModel::STATIC_PROXY_OPTIONS options;
		options.atlasResolution = 1024u;
		options.texelsPerUnit = 16.f;
		options.padding = 8u;
		options.maximumSources = sourceLimit;
		options.maximumGeometryBytes = geometryLimit;
		Engine::CModel::STATIC_PROXY_STATS built{};

		if (Engine::CModel::Create_StaticProxy(sources, options, *cache, d.model, built) != S_OK || !d.model)
		{
			++stats.rejectedGroups;
			continue;
		}

		const uint64_t bytes = built.geometryBytes + CMapStaticProxyBaker::Estimate_AtlasBytes(built);
		string error;

		if (bytes > budget - stats.gpuBytes ||
			baker->Prepare(sources, span<const MAP_ASSET_RENDER_PROFILE>(&d.profile, 1u), d.model, error) != S_OK)
		{
			++stats.rejectedGroups;
			continue;
		}

		d.claim = std::make_shared<MAP_CHUNK_CLAIM>();
		d.claim->policy = policy;
		shared_ptr<CGameObject> object;

		if (FAILED(
				CGameInstance::Get()
					.Add_GameObject_to_Layer(levelIndex, PrototypeTag, levelIndex, LayerTag, &d, &object)))
		{
			++stats.rejectedGroups;
			continue;
		}

		auto chunk = std::dynamic_pointer_cast<CMapStaticChunkObject>(object);

		if (!chunk)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(levelIndex, LayerTag, object);
			++stats.rejectedGroups;
			continue;
		}

		output.push_back(chunk);

		// No source suppression is published until geometry, atlases and the
		// owner are ready. A failed candidate leaves original instancing intact.
		for (uint32_t i = 0u; i < group->members.size(); ++i)
		{
			const auto& member = group->members[i];
			member.batch->m_bTrackProxySources = true;
			member.batch->m_ChunkClaims[member.mesh] = d.claim;
			member.batch->m_ChunkClaimMemberIndices[member.mesh] = i;
		}

		++stats.chunks;
		stats.sourceDraws += group->drawCount;
		stats.sources += built.sourceCount;
		stats.gpuBytes += bytes;
		stats.nearIndices += built.indexCount;
		stats.farIndices += built.indexCount;
	}

	stats.buildMilliseconds =
		std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

	const string report = "[MapProxy] Prepared " + std::to_string(stats.chunks) + " coarse owners / " +
						  std::to_string(stats.sourceDraws) + " conservative source draws / " +
						  std::to_string(stats.gpuBytes) + " GPU bytes / " + std::to_string(stats.rejectedGroups) +
						  " rejected / " + std::to_string(baker ? baker->Get_CacheHits() : 0u) +
						  " atlas cache hits / " + std::to_string(stats.buildMilliseconds) + " ms\n";

	OutputDebugStringA(report.c_str());
}

// 청크 객체별 소유권·프레임 활성 상태를 무효화하고 해당 레벨 레이어에서 객체를 제거한 뒤 목록을 비운다.
void CMapStaticChunkObject::Remove(uint32_t levelIndex, vector<shared_ptr<CMapStaticChunkObject>>& objects)
{
	// 판단 1. objects에는 개별 적용 대상이 들어 있다. object->m_Claim->valid 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const auto& object : objects)
	{
		object->m_Claim->valid = false;
		object->m_Claim->frameActive = false;
		object->m_Claim->owner = nullptr;
		CGameInstance::Get().Remove_GameObject_from_Layer(levelIndex, LayerTag, object);
	}

	objects.clear();
}

// 원본 배치와 공유한 지난 프레임의 선택을 해제한다. 다음 Is_Active가 최종 카메라에서 다시 고른다.
void CMapStaticChunkObject::Update_Late(float)
{
	m_Claim->Invalidate_FrameSelection();
#ifdef _DEBUG
	m_Submitted = false;
#endif

	// 판단 1. 원본 배치의 컷신 정책과 동일한 조건에서만 청크가 원본을 대신 그릴 수 있다.
	const auto timeSource = m_TimeSource.lock();
	auto& game = CGameInstance::Get();

	m_ModeAllowed = (!timeSource || timeSource->Allows_CutsceneHlod()) && m_Claim->valid && m_Claim->policy &&
					m_Claim->policy->enabled && game.Get_MaterialRenderSettings().bUseSourceMaterials &&
					!CMapAssetRenderUtils::Is_SurfaceBindingCollectionActive();

	// 판단 1-1. 아틀라스가 디버그 재질이나 다른 밉 설정을 대신 보여주지 않도록 프록시 조건을 더 확인한다.
	if (m_Proxy)
	{
		const auto& settings = game.Get_MaterialRenderSettings();

		m_ModeAllowed =
			m_ModeAllowed &&
			(!timeSource || timeSource->Get_CutsceneGeometryPreviewMode() == Engine::MESH_LOD_PREVIEW_MODE::AUTO) &&
			m_Claim->policy->atlasEnabled && settings.eDebugView == Engine::MATERIAL_DEBUG_VIEW::FINAL &&
			!settings.MapPBR.Is_Active(game.Get_CurrentLevelID()) &&
			game.Get_RenderQualitySettings().iTextureMinMip == 0u;
	}

	if (auto* profiler = game.Get_Profiler())
	{
		profiler->Add_Counter(Engine::EProfilerCounter::MapChunkCount);
		profiler->Add_Counter(Engine::EProfilerCounter::MapChunkGpuBytes, m_GpuBytes);

		if (m_ModeAllowed)
		{
			profiler->Add_Counter(Engine::EProfilerCounter::MapChunkEnabledCount);

			if (m_Claim->policy->hlodEnabled)
			{
				profiler->Add_Counter(Engine::EProfilerCounter::MapChunkHlodEnabledCount);
			}
		}
	}
}

// 컬링 우회·진단 상태에서는 정적 청크의 경계를 후보 목록에 제공하지 않는다. 일반 경계는 그림자 캐스터로 등록하지 않는다.
bool_t CMapStaticChunkObject::Try_GetFinalCameraSpatialBounds(FINAL_CAMERA_SPATIAL_BOUNDS& bounds) const
{
	// 판단 1. 가상 호출 경로 · CMapStaticChunkObject::Try_GetFinalCameraSpatialBounds(MapStaticChunkObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	if (m_Culling.bypass || m_Culling.diagnostics)
	{
		return false;
	}

	bounds.Center = m_Center;
	float margin = (std::max)(0.f, m_Culling.baseMargin);

	if (m_Radius >= m_Culling.largeObjectRadiusThreshold)
	{
		margin += (std::max)(m_Culling.largeObjectAbsoluteMargin, m_Radius * m_Culling.largeObjectRelativeMargin);
	}

	bounds.Radius = m_Radius + (std::max)(0.f, margin);
	bounds.RejectGraceFrames = m_Culling.rejectHysteresisFrames;
	bounds.ShadowCaster = false; // 그림자는 원본 배치가 광원 기준으로 따로 제출한다.
	return true;
}

// 이번 카메라에서 원본 배치를 대신할 청크만 등록한다. 나머지는 원본의 색상 큐에 남는다.
void CMapStaticChunkObject::Submit_FinalCamera()
{
	if (!m_Claim->Is_Active())
	{
		return;
	}

	CGameInstance::Get().Add_RenderObject(RENDERGROUP::NONBLEND, static_pointer_cast<CGameObject>(shared_from_this()));
}

HRESULT CMapStaticChunkObject::Render()
{
	// 판단 1. 제출 뒤에 장면 전체가 대체되거나 배치 선택이 해제됐다면 원본과 겹쳐 그리지 않는다.
	if (!m_Claim->Is_Active() || CGameInstance::Get().Is_SceneEnvironmentReplaced())
	{
		return S_OK;
	}

	auto* profiler = CGameInstance::Get().Get_Profiler();

	// Engine::CProfilerScope scope(profiler, "Map.Chunk.Render");
	if (FAILED(Bind_ShaderResources()))
	{
		return E_FAIL;
	}

	// 판단 2. 프록시는 미리 만든 아틀라스를 읽는다. 원본 재질은 그리기와 진단이 끝날 때까지
	// 배치 참조를 유지해 원래 경과 시간과 표시한 배치 ID를 같은 프레임에서 읽는다.
	HRESULT result = S_OK;
	shared_ptr<CMapStaticBatchObject> timeSource;

	if (m_Proxy)
	{
		if (FAILED(Bind_ProxyResources()))
		{
			return E_FAIL;
		}

		result = m_Model->Render_StaticProxy();
	}
	else
	{
		timeSource = m_TimeSource.lock();

		if (!timeSource || FAILED(Bind_ClusterResources(*timeSource)))
		{
			return E_FAIL;
		}

		result = m_Model->Render_StaticClusterVisible();

		if (result == S_OK)
		{
			Record_ClusterDraw(*timeSource);
		}
	}

#ifdef _DEBUG
	m_Submitted = SUCCEEDED(result);
#endif
	if (SUCCEEDED(result) && profiler)
	{
		profiler->Add_Counter(
			m_Proxy ? Engine::EProfilerCounter::MapChunkNearDraws : Engine::EProfilerCounter::MapChunkFarDraws);
		profiler->Add_Counter(Engine::EProfilerCounter::MapChunkSourceDraws, m_SelectedSourceDraws);
		profiler->Add_Counter(Engine::EProfilerCounter::MapChunkSubmittedIndices, m_SelectedIndices);
		profiler->Add_Counter(Engine::EProfilerCounter::MapChunkOriginalIndices, m_OriginalVisibleIndices);
	}

	return result;
}

// 두 모델 모두 선택에 쓴 카메라를 우선한다. 직접 호출로 스냅샷이 없을 때만 현재 뷰와 투영을 읽는다.
HRESULT CMapStaticChunkObject::Bind_ShaderResources()
{
	if (const auto* camera = CMapAssetRenderUtils::Capture_CameraCullSnapshotView())
	{
		return CMapAssetRenderUtils::Bind_CameraCullSnapshot(m_Shader, *camera);
	}

	auto& game = CGameInstance::Get();

	if (FAILED(game.Bind_Transform(m_Shader, "g_ViewMatrix", D3DTS::VIEW)) ||
		FAILED(game.Bind_Transform(m_Shader, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 프록시 셰이더에서 재질 패스는 1번부터 시작한다.
HRESULT CMapStaticChunkObject::Bind_ProxyResources()
{
	if (FAILED(CGameInstance::Get().Bind_CamPosition(m_Shader, "g_vCamPosition")) ||
		FAILED(CMapStaticProxyBaker::Bind(m_Shader, m_Model)))
	{
		return E_FAIL;
	}

	return m_Shader->Begin(1u + CMapAssetRenderUtils::Select_Pass(m_Profile, m_Mirrored));
}

// 결합된 모델은 공통 재질을 한 번 연결하고 원본별 변환을 별도 버퍼에서 읽는다.
HRESULT CMapStaticChunkObject::Bind_ClusterResources(const CMapStaticBatchObject& timeSource)
{
	if (FAILED(
			CMapAssetRenderUtils::Bind_Material(
				m_Model,
				m_Shader,
				0,
				m_Profile,
				timeSource.Get_RenderElapsedTime(),
				nullptr,
				"chunk",
				nullptr,
				nullptr,
				MAP_MATERIAL_BINDING_MODE::INSTANCED)))
	{
		return E_FAIL;
	}

	if (FAILED(m_Model->Bind_StaticClusterSources(m_Shader)))
	{
		return E_FAIL;
	}

	return m_Shader->Begin(CMapAssetRenderUtils::Select_Pass(m_Profile, m_Mirrored));
}

// 실제로 제출한 원본만 진단에 남긴다. 기록 실패 때문에 같은 기하를 다시 그리지 않는다.
void CMapStaticChunkObject::Record_ClusterDraw(const CMapStaticBatchObject& timeSource) const noexcept
{
	if (!m_SelectedIndices || !timeSource.m_FrameState || !timeSource.m_FrameState->geometryDiagnostics)
	{
		return;
	}

	auto& diagnostics = *timeSource.m_FrameState->geometryDiagnostics;

	try
	{
		MAP_GEOMETRY_DIAGNOSTIC_DRAW draw;
		draw.path = "native_hlod";
		draw.assetId = timeSource.m_AssetId;
		draw.meshIndex = 0u;
		draw.lod = UINT32_MAX;
		draw.indexCount = m_SelectedIndices;
		draw.instanceCount = 1u;
		draw.vertexBufferCount = m_Model->Get_MeshVertexCount(0u);

		// 판단 1. 슬롯에서 배치 ID로 모두 변환할 수 있어야 완전한 목록으로 기록한다.
		const auto ranges = m_Model->Get_StaticClusterSourceRanges();
		draw.sourcePlacementIds.reserve(m_VisibleSourceSlots.size());

		for (const uint32_t slot : m_VisibleSourceSlots)
		{
			if (slot < ranges.size())
			{
				draw.sourcePlacementIds.push_back(ranges[slot].sourceId);
			}
		}

		draw.sourceIdsKnown = draw.sourcePlacementIds.size() == m_VisibleSourceSlots.size();

		if (!draw.sourceIdsKnown)
		{
			draw.sourcePlacementIds.clear();
		}

		diagnostics.Record(std::move(draw));
	}
	catch (...)
	{
		++diagnostics.droppedDraws;
	}
}

void CMapStaticChunkObject::Resolve_RenderSelection()
{
#ifdef _DEBUG
	// 판단 1. claim은 batch/mesh 전체를 소유한다. 일부 placement를 비교하는 동안 이 chunk만
	// 보류하여 선택/비선택을 이중 제출하지 않는다. valid는 유지해 lease 해제 후 재선택한다.
	for (const auto& member : m_Members)
	{
		const auto batch = member.batch.lock();

		if (batch && batch->Has_DebugLowPolyPreview())
		{
			m_Claim->frameActive = false;
			return;
		}
	}
#endif
	// 판단 2. mode나 결합 허용이 바뀐 직후에는 이전 frame의 cached claim도 사용하지 않는다.
	// runtime의 batch 무효화와 함께 source/replacement 양쪽에서 중복 제출을 막는다.
	if (const auto timeSource = m_TimeSource.lock();
		timeSource &&
		(!timeSource->Allows_CutsceneHlod() ||
		 (m_Proxy && timeSource->Get_CutsceneGeometryPreviewMode() != Engine::MESH_LOD_PREVIEW_MODE::AUTO)))
	{
		m_Claim->frameActive = false;
		return;
	}

	if (m_SelectionResolved)
	{
		return;
	}

	m_SelectionResolved = true;
	m_Claim->frameActive = false;

	if (!m_ModeAllowed || !m_Claim->valid || CGameInstance::Get().Is_SceneEnvironmentReplaced())
	{
		return;
	}

	const auto* camera = CMapAssetRenderUtils::Capture_CameraCullSnapshotView();

	if (!camera)
	{
		return;
	}

	MAP_FRUSTUM_CULL_DECISION decision{};

	if (camera &&
		CMapAssetRenderUtils::Evaluate_FrustumVisibility(
			m_Culling,
			*camera,
			"chunk",
			"",
			0,
			m_Center,
			m_Radius,
			m_FrustumState,
			decision,
			nullptr,
			MAP_FRUSTUM_CULL_DETAIL::VISIBILITY_ONLY) &&
		!decision.shouldRender)
	{
		return;
	}

	if (m_Proxy)
	{
		Resolve_ProxySelection(*camera);
		return;
	}

	if (!m_Claim->policy->hlodEnabled || !m_Model->Get_StaticClusterStats()->hasFarGeometry)
	{
		return;
	}

	// Engine::CProfilerScope selection(CGameInstance::Get().Get_Profiler(), "Map.Chunk.Select");
	m_VisibleSourceSlots.clear();
	m_DrawRepresentatives.clear();
	m_DrawRepresentativeLods.clear();
	std::fill(m_CandidateActiveMembers.begin(), m_CandidateActiveMembers.end(), uint8_t(0));
	m_SelectedIndices = 0u;
	m_OriginalVisibleIndices = 0u;
	m_SelectedSourceDraws = 0u;

	const auto ranges = m_Model->Get_StaticClusterSourceRanges();
	const auto viewport = CGameInstance::Get().Get_ViewportSize();

	// 판단 3. 가까운 기본 카메라에서 어차피 탈락할 source 때문에 CPU visible VB를
	// 준비하지 않는다. 불변 source 오차/bounds만 읽으며 한 source라도 가능하면
	// 후보를 남긴다. 실제 가시 source 전부의 판정은 아래에서 다시 수행한다.
	for (uint32_t i = 0u; i < m_Members.size(); ++i)
	{
		const auto& member = m_Members[i];
		const auto batch = member.batch.lock();

		// 판단 3-1. batch의 멤버 m_GpuScene에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!batch)
		{
			return;
		}

		const auto scene = batch->m_GpuScene.lock();
		const auto baseCount = scene && scene->Can_Use(*batch) ? scene->Get_HlodMeshIndexLimit(*batch, member.mesh)
															   : batch->m_pModelCom->Get_MeshIndexCount(member.mesh);

		for (const auto slot : member.sourceSlots)
		{
			if (slot < ranges.size() && ranges[slot].indexCount && ranges[slot].indexCount < baseCount &&
				ClusterSourceFits(*camera, viewport, ranges[slot]))
			{
				m_CandidateActiveMembers[i] = 1u;
				break;
			}
		}
	}

	if (Count_ReplacementDraws(*camera) < MINIMUM_CHUNK_SOURCE_DRAWS)
	{
		return;
	}

	for (uint32_t memberIndex = 0u; memberIndex < m_Members.size(); ++memberIndex)
	{
		const auto& member = m_Members[memberIndex];
		const auto batch = member.batch.lock();

		// 판단 4. batch의 멤버 m_GpuScene에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!batch)
		{
			return;
		}

		if (!m_CandidateActiveMembers[memberIndex])
		{
			continue;
		}

		m_CandidateActiveMembers[memberIndex] = 0u;

		const auto gpuScene = batch->m_GpuScene.lock();
		const bool gpuEligible = gpuScene && gpuScene->Can_Use(*batch);

		if (FAILED(batch->Prepare_FinalCameraVisibility(camera)))
		{
			return;
		}

		const auto visible = batch->Get_VisibleInstanceIndices();

		if (visible.empty())
		{
			continue;
		}

		if (visible.size() != batch->Get_VisibleInstanceCount())
		{
			return;
		}

		Engine::MESH_SCREEN_LOD_DESC lod{};
		const bool hasLod = batch->m_RenderProfile.opacity >= 1.f && batch->Build_ScreenLodView(*camera, lod);
		const auto* view = batch->Uses_MeshScreenLod(member.mesh, hasLod) ? &lod : nullptr;
		const auto& model = *batch->m_pModelCom;
		const auto originalCount = model.Get_StaticMeshSelectedIndexCount(member.mesh, view);
		const auto sourceLimit = gpuEligible
									 ? (std::min)(originalCount, gpuScene->Get_HlodMeshIndexLimit(*batch, member.mesh))
									 : originalCount;
		const size_t start = m_VisibleSourceSlots.size();
		uint64_t memberIndices = 0u, originalIndices = 0u;
		bool accepted = originalCount > 0u;

		// 판단 5. m_VisibleSourceSlots에 넣을 값은 visible의 각 항목에서 가져온다.
		for (const uint32_t instanceIndex : visible)
		{
			// 판단 5-1. instanceIndex를 member.sourceSlots의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (!accepted || instanceIndex >= member.sourceSlots.size())
			{
				accepted = false;
				break;
			}

			const uint32_t source = member.sourceSlots[instanceIndex];

			if (source >= ranges.size() || !ranges[source].indexCount || ranges[source].indexCount >= sourceLimit ||
				!ClusterSourceFits(*camera, viewport, ranges[source]))
			{
				accepted = false;
				break;
			}

			m_VisibleSourceSlots.push_back(source);
			memberIndices += ranges[source].indexCount;
			originalIndices += sourceLimit;
		}

		// 판단 6. member의 보이는 source 전부가 엄격 감소할 때만 원본 mesh를 숨긴다.
		// 한 source라도 근거리/LOD 불리/미포함이면 해당 member 전체를 원본에 둔다.
		if (!accepted)
		{
			m_VisibleSourceSlots.resize(start);
			continue;
		}

		m_CandidateActiveMembers[memberIndex] = 1u;
		m_SelectedIndices += memberIndices;
		m_OriginalVisibleIndices += originalIndices;
	}

	// 실제 가시성/LOD 탈락 후의 후보로 다시 판정한다. GPU 원본 일부가 남는
	// 그룹은 draw 절약으로 세지 않고, 최소 두 draw 감소와 index 엄격 감소를 요구한다.
	m_SelectedSourceDraws = Count_ReplacementDraws(*camera);

	if (m_SelectedSourceDraws < MINIMUM_CHUNK_SOURCE_DRAWS || m_SelectedIndices >= m_OriginalVisibleIndices ||
		m_VisibleSourceSlots.empty() || m_Model->Prepare_StaticClusterVisibleSources(m_VisibleSourceSlots) != S_OK)
	{
		return;
	}

	m_Claim->activeMembers.swap(m_CandidateActiveMembers);
	m_Far = true;
	m_Claim->frameActive = true;
}

// 호출 위치 · CMapStaticChunkObject::Resolve_RenderSelection
uint32_t CMapStaticChunkObject::Count_ReplacementDraws(const MAP_CAMERA_CULL_SNAPSHOT& camera)
{
	m_DrawRepresentatives.clear();

	for (uint32_t i = 0u; i < m_Members.size(); ++i)
	{
		if (!m_CandidateActiveMembers[i])
		{
			continue;
		}

		const auto& member = m_Members[i];
		const auto batch = member.batch.lock();

		// 판단 1. batch의 멤버 m_GpuScene에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!batch)
		{
			return 0u;
		}

		if (const auto scene = batch->m_GpuScene.lock();
			scene && scene->Can_Use(*batch) &&
			!scene->Can_ReplaceHlodMesh(*batch, member.mesh, *m_Claim, m_CandidateActiveMembers, camera))
		{
			continue;
		}

		// GPU bin 수나 CPU LOD 차이를 이득으로 부풀리지 않고 호환 원본은 하나로 센다.
		// 일부 GPU source만 대체하면 원본 draw가 남으므로 위에서 0으로 계산한다.
		const bool combined = std::any_of(
			m_DrawRepresentatives.begin(),
			m_DrawRepresentatives.end(),
			[&](uint32_t otherIndex)
			{
				const auto& otherMember = m_Members[otherIndex];
				const auto other = otherMember.batch.lock();

				return other && otherMember.mesh == member.mesh &&
					   (other->m_pModelCom->Can_ShareStaticInstanceStateWith(*batch->m_pModelCom) ||
						other->m_pModelCom->Can_BatchStaticLightingWith(*batch->m_pModelCom));
			});

		if (!combined)
		{
			m_DrawRepresentatives.push_back(i);
		}
	}

	return static_cast<uint32_t>(m_DrawRepresentatives.size());
}

// 호출 위치 · CMapStaticChunkObject::Resolve_RenderSelection
void CMapStaticChunkObject::Resolve_ProxySelection(const MAP_CAMERA_CULL_SNAPSHOT& camera)
{
	// Engine::CProfilerScope selection(CGameInstance::Get().Get_Profiler(), "Map.Proxy.Select");
	m_VisibleSourceSlots.clear();
	m_DrawRepresentatives.clear();
	m_DrawRepresentativeLods.clear();
	std::fill(m_CandidateActiveMembers.begin(), m_CandidateActiveMembers.end(), uint8_t(0));
	m_SelectedIndices = 0u;
	m_OriginalVisibleIndices = 0u;
	m_SelectedSourceDraws = 0u;

	const auto& stats = *m_Model->Get_StaticProxyStats();
	const auto ranges = m_Model->Get_StaticProxySourceRanges();
	const auto viewport = CGameInstance::Get().Get_ViewportSize();

	const bool coarseDensityFits = ProxyDensityFits(camera, viewport, m_Center, m_Radius, stats.texelsPerUnit);

	for (uint32_t memberIndex = 0u; memberIndex < m_Members.size(); ++memberIndex)
	{
		const auto& member = m_Members[memberIndex];
		const auto batch = member.batch.lock();

		// 판단 1. batch의 멤버 m_bGpuMergedVisibility에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!batch)
		{
			return;
		}

		// 판단 2. 전역 GPU cohort가 이미 여러 batch를 한 draw로 묶으면 이 member만
		// 빼도 원본 draw는 남는다. 그런 member에 HLOD draw를 더하지 않는다.
		if (batch->m_bGpuMergedVisibility && batch->Is_GpuVisibilityActive())
		{
			continue;
		}

		if (FAILED(batch->Prepare_FinalCameraVisibility(&camera)))
		{
			return;
		}

		const auto visible = batch->Get_VisibleInstanceIndices();

		if (visible.empty())
		{
			continue;
		}

		if (visible.size() != batch->Get_VisibleInstanceCount())
		{
			return;
		}

		const auto& model = *batch->m_pModelCom;

		if (!model.Can_BakeStaticProxy(member.mesh))
		{
			continue;
		}

		Engine::MESH_SCREEN_LOD_DESC lod{};
		const bool hasLod = batch->Build_ScreenLodView(camera, lod);
		const auto* view = batch->Uses_MeshScreenLod(member.mesh, hasLod) ? &lod : nullptr;
		const auto originalCount = model.Get_StaticMeshSelectedIndexCount(member.mesh, view);
		const auto level = model.Get_StaticMeshLodLevel(member.mesh, view);
		const size_t start = m_VisibleSourceSlots.size();
		uint64_t memberIndices = 0u;
		bool accepted = originalCount != 0u;

		// 판단 3. m_VisibleSourceSlots에 넣을 값은 visible의 각 항목에서 가져온다.
		for (const uint32_t instanceIndex : visible)
		{
			// 판단 3-1. instanceIndex를 member.sourceSlots의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
			if (!accepted || instanceIndex >= member.sourceSlots.size() || instanceIndex >= batch->m_Instances.size())
			{
				accepted = false;
				break;
			}

			const uint32_t slot = member.sourceSlots[instanceIndex];

			if (slot >= ranges.size() || ranges[slot].indexCount > originalCount)
			{
				accepted = false;
				break;
			}

			const auto& instance = batch->m_Instances[instanceIndex];

			if (!coarseDensityFits && !ProxyDensityFits(
										  camera,
										  viewport,
										  instance.WorldBoundsCenter,
										  instance.WorldBoundsRadius,
										  stats.texelsPerUnit))
			{
				accepted = false;
				break;
			}

			m_VisibleSourceSlots.push_back(slot);
			memberIndices += ranges[slot].indexCount;
		}

		if (!accepted)
		{
			m_VisibleSourceSlots.resize(start);
			continue;
		}

		m_CandidateActiveMembers[memberIndex] = 1u;
		m_SelectedIndices += memberIndices;
		m_OriginalVisibleIndices += uint64_t(originalCount) * visible.size();

		// Ignore adjacency and even the eight-variant bank limit. The resulting
		// count is a lower bound, so repeated models cannot inflate the saving.
		bool combined = false;

		for (size_t i = 0u; i < m_DrawRepresentatives.size(); ++i)
		{
			const auto& representative = m_Members[m_DrawRepresentatives[i]];
			const auto other = representative.batch.lock();

			if (other && representative.mesh == member.mesh && m_DrawRepresentativeLods[i] == level &&
				(other->m_pModelCom->Can_ShareStaticInstanceStateWith(model) ||
				 other->m_pModelCom->Can_BatchStaticLightingWith(model)))
			{
				combined = true;
				break;
			}
		}

		if (!combined)
		{
			m_DrawRepresentatives.push_back(memberIndex);
			m_DrawRepresentativeLods.push_back(level);
		}
	}

	m_SelectedSourceDraws = static_cast<uint32_t>(m_DrawRepresentatives.size());

	if (m_SelectedSourceDraws < MINIMUM_PROXY_VISIBLE_DRAWS || m_SelectedIndices > m_OriginalVisibleIndices ||
		m_VisibleSourceSlots.empty())
	{
		return;
	}

	// Stage assigns consecutive ranges in member/local-instance order. Original
	// visibility traverses local indices ascending, retaining that same order.
	if (m_Model->Prepare_StaticProxyVisibleSources(m_VisibleSourceSlots) != S_OK)
	{
		return;
	}

	m_Claim->activeMembers.swap(m_CandidateActiveMembers);
	m_Claim->frameActive = true;
}

NS_END
// 반환할 row의 chunkId에 chunkId를 기록한다. assetIds에는 m_SourceAssetIds를 대응시킨다.
#ifdef _DEBUG
MAP_CHUNK_DEBUG_ROW CMapStaticChunkObject::Get_DebugRow(uint32_t chunkId) const
{
	MAP_CHUNK_DEBUG_ROW row;
	row.chunkId = chunkId;
	row.assetIds = m_SourceAssetIds;
	row.sourceDraws = m_SourceDraws;

	if (m_Proxy)
	{
		const auto ranges = m_Model->Get_StaticProxySourceRanges();
		row.minimum = ranges.front().boundsMin;
		row.maximum = ranges.front().boundsMax;

		// 판단 1. row.placementIds에 넣을 값은 ranges의 각 항목에서 가져온다.
		for (const auto& range : ranges)
		{
			row.placementIds.push_back(range.sourceId);
			XMStoreFloat3(&row.minimum, XMVectorMin(XMLoadFloat3(&row.minimum), XMLoadFloat3(&range.boundsMin)));
			XMStoreFloat3(&row.maximum, XMVectorMax(XMLoadFloat3(&row.maximum), XMLoadFloat3(&range.boundsMax)));
		}

		row.materialName = "Baked static proxy";
		row.nearIndices = row.farIndices = m_Model->Get_StaticProxyStats()->indexCount;
	}
	else
	{
		const auto& s = *m_Model->Get_StaticClusterStats();
		row.minimum = s.boundsMin;
		row.maximum = s.boundsMax;
		row.materialName = m_Model->Get_MaterialName(0u);

		const auto ids = m_Model->Get_StaticClusterSourceIds();
		row.placementIds.assign(ids.begin(), ids.end());
		row.nearIndices = s.nearIndices;
		row.farIndices = s.hasFarGeometry ? s.farIndices : s.nearIndices;
	}

	row.active = m_ModeAllowed;
	row.valid = m_Claim->valid;
	row.farSelected = m_Far;
	row.submitted = m_Submitted;

	return row;
}
#endif
NS_BEGIN(Client)

// Stage 또는 Stage_Proxy가 조립한 모델과 청크별 원본 목록을 받는다.
HRESULT CMapStaticChunkObject::Initialize(void* arg)
{
	if (!arg)
	{
		return E_INVALIDARG;
	}

	// 판단 1. 요청한 표현에 맞는 결합 통계를 가진 모델만 경계와 가시 목록을 만들 수 있다.
	const auto& desc = *static_cast<const DESC*>(arg);

	if (!desc.model || !desc.claim ||
		(desc.proxy ? !desc.model->Get_StaticProxyStats() : !desc.model->Get_StaticClusterStats()))
	{
		return E_INVALIDARG;
	}

	if (FAILED(__super::Initialize(arg)))
	{
		return E_INVALIDARG;
	}

	if (FAILED(Ready_Components(desc)))
	{
		return E_FAIL;
	}

	m_Claim = desc.claim;
	m_TimeSource = desc.timeSource;
	m_Profile = desc.profile;
	m_Culling = desc.culling;
	m_Mirrored = desc.mirrored;
	m_SourceDraws = desc.sourceDraws;
	m_Proxy = desc.proxy;
	m_Members = desc.members;
	m_Claim->owner = this;
#ifdef _DEBUG
	m_SourceAssetIds = desc.sourceAssetIds;
#endif
	return Ready_CullBounds();
}

// Stage에서 완성한 결합 모델은 그대로 공유한다. 원형에서 가져오는 컴포넌트는 셰이더 하나다.
HRESULT CMapStaticChunkObject::Ready_Components(const DESC& desc)
{
	const auto* shaderTag = desc.proxy ? CMapStaticProxyBaker::ShaderTag : ShaderTag;

	if (FAILED(__super::Add_Component(desc.prototypeLevelIndex, shaderTag, L"Com_Shader", m_Shader)))
	{
		return E_FAIL;
	}

	m_Model = desc.model;

	return S_OK;
}

// 원본별 경계를 포함하는 구를 만들고, 카메라가 바뀔 때 선택할 원본 수만큼 공간을 준비한다.
HRESULT CMapStaticChunkObject::Ready_CullBounds()
{
	float3_t minimum{}, maximum{};

	// 판단 1. 프록시는 아틀라스에 포함된 원본 범위를 합치고 결합 모델은 저장된 전체 경계를 사용한다.
	if (m_Proxy)
	{
		const auto ranges = m_Model->Get_StaticProxySourceRanges();

		if (ranges.empty() || m_Members.empty())
		{
			return E_INVALIDARG;
		}

		minimum = ranges.front().boundsMin;
		maximum = ranges.front().boundsMax;

		for (const auto& range : ranges)
		{
			XMStoreFloat3(&minimum, XMVectorMin(XMLoadFloat3(&minimum), XMLoadFloat3(&range.boundsMin)));
			XMStoreFloat3(&maximum, XMVectorMax(XMLoadFloat3(&maximum), XMLoadFloat3(&range.boundsMax)));
		}

		const auto& stats = *m_Model->Get_StaticProxyStats();

		m_GpuBytes = stats.geometryBytes + CMapStaticProxyBaker::Estimate_AtlasBytes(stats);
		m_VisibleSourceSlots.reserve(ranges.size());
	}
	else
	{
		const auto& stats = *m_Model->Get_StaticClusterStats();
		minimum = stats.boundsMin;
		maximum = stats.boundsMax;
		m_GpuBytes = GeometryBytes(stats);

		if (m_Model->Get_StaticClusterSourceRanges().size() != stats.sourceCount || m_Members.empty())
		{
			return E_INVALIDARG;
		}

		m_VisibleSourceSlots.reserve(stats.sourceCount);
	}

	m_DrawRepresentatives.reserve(m_Members.size());
	m_DrawRepresentativeLods.reserve(m_Members.size());
	m_CandidateActiveMembers.resize(m_Members.size());
	m_Claim->activeMembers.resize(m_Members.size());

	// 경계의 모서리가 반올림으로 구 밖에 남지 않도록 반지름을 양의 방향으로 한 단계 올린다.
	XMStoreFloat3(&m_Center, (XMLoadFloat3(&minimum) + XMLoadFloat3(&maximum)) * .5f);
	m_Radius =
		std::nextafter(XMVectorGetX(XMVector3Length(XMLoadFloat3(&maximum) - XMLoadFloat3(&m_Center))), INFINITY);

	return std::isfinite(m_Radius) && m_Radius > 0.f ? S_OK : E_INVALIDARG;
}

// 호출 위치 · CLoader::Ready_MapAuthoringCore(Loader.cpp)
// 장치·컨텍스트를 받은 정적 청크 객체를 생성해 unique_ptr로 단독 소유권을 넘긴다.
unique_ptr<CMapStaticChunkObject> CMapStaticChunkObject::Create(
	ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	return unique_ptr<CMapStaticChunkObject>(new CMapStaticChunkObject(device, context));
}
// 정적 청크 원형을 복사한 뒤 arg로 초기화한다. 실패하면 결과 대신 nullptr를 돌려준다.
// 가상 호출 경로 · CMapStaticChunkObject::Clone(MapStaticChunkObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
shared_ptr<CPrototype> CMapStaticChunkObject::Clone(void* arg)
{
	auto result = shared_ptr<CMapStaticChunkObject>(new CMapStaticChunkObject(*this));

	return SUCCEEDED(result->Initialize(arg)) ? result : nullptr;
}

NS_END
