#include "MapGpuScene.h"
#include "Client_StdDefines.h"
#include "MapGpuSceneActiveMask.h"
#include "Engine_RenderTypes.h"
#include "MapStaticBatchObject.h"
#include "MapStaticChunkObject.h"
#include "MapAssetRenderUtils.h"
#include "Model.h"
#include "Shader.h"
#include "Profiler.h"
#include <cstring>

// MapGpuScene.cpp의 SelectGpuMeshLodRanges에서 Level 필드에 값을 기록한다.
// MapGpuScene.cpp의 CMapGpuScene::Build_Resident에서 Error 값을 읽는다.
struct GPU_MESH_LOD_RANGE final
{
	uint32_t Level = 0u;
	uint32_t Count = 0u;
	uint32_t First = 0u;
	f32_t Error = 0.f;
};

// resident 재생성 때만 호출한다. 결과는 원본 fallback과 실제 사용할 후보이며,
// Engine 선택이 실패하면 기존 resident를 commit하지 않고 CPU 경로로 복귀한다.
// 호출 위치 · CMapGpuScene::Build_Resident
static bool SelectGpuMeshLodRanges(
	const Engine::CModel& model,
	uint32_t mesh,
	Engine::MESH_LOD_PREVIEW_MODE mode,
	size_t ordinaryBinLimit,
	vector<GPU_MESH_LOD_RANGE>& output)
{
	GPU_MESH_LOD_RANGE original;

	if (!model.Get_StaticMeshLodRange(mesh, 0u, original.Count, original.First, original.Error))
	{
		return false;
	}

	vector<GPU_MESH_LOD_RANGE> selected{original};

	// 판단 1. 원본 모델이 저작한 LOD를 제공하는 경우에는 그 모델의 메시 범위를 기준으로 삼는다. 임의 미리보기 범위와 구별한다.
	if (model.Has_AuthoredStaticLod())
	{
		GPU_MESH_LOD_RANGE authored;
		authored.Level = Engine::CModel::AuthoredStaticLodLevel;

		if (!model.Get_StaticMeshLodRange(mesh, authored.Level, authored.Count, authored.First, authored.Error))
		{
			return false;
		}

		selected.push_back(authored);
	}
	else if (mode != Engine::MESH_LOD_PREVIEW_MODE::AUTO)
	{
		GPU_MESH_LOD_RANGE preview;

		if (!model.Get_StaticMeshPreviewRange(mesh, mode, preview.Level, preview.Count, preview.First, preview.Error))
		{
			return false;
		}

		if (preview.Level != 0u)
		{
			selected.push_back(preview);
		}
	}
	else
	{
		// AUTO는 기존 0..4의 sparse 범위와 cohort별 bin 예산을 그대로 쓴다.
		vector<GPU_MESH_LOD_RANGE> available{original};

		for (uint32_t level = 1u; level < Engine::CGpuSceneVisibility::OrdinaryLodCount; ++level)
		{
			GPU_MESH_LOD_RANGE range;
			range.Level = level;

			if (model.Get_StaticMeshLodRange(mesh, level, range.Count, range.First, range.Error))
			{
				available.push_back(range);
			}
		}

		if (available.size() > 1u)
		{
			selected.push_back(available.back());
		}

		for (size_t i = 1u; i + 1u < available.size() && selected.size() < ordinaryBinLimit; ++i)
		{
			selected.push_back(available[i]);
		}

		std::sort(
			selected.begin(),
			selected.end(),
			[](const auto& a, const auto& b)
			{
				return a.Level < b.Level;
			});
	}

	output.swap(selected);

	return true;
}

// 호출 위치 · CMapGpuScene::Build_Resident (actualLevel에 range.Level 전달)
static uint32_t GpuMeshLodSlot(uint32_t actualLevel, bool previewRequested)
{
	// SOURCE의 6-slot/88-byte ABI는 유지한다. 보호 후보 6..10 중 고른 하나만
	// shader slot 5로 보이게 하고 실제 draw의 range ID는 별도로 보존한다.
	return actualLevel == Engine::CModel::AuthoredStaticLodLevel || (previewRequested && actualLevel != 0u)
			   ? Engine::CGpuSceneVisibility::CoarseLodLevel
			   : actualLevel;
}

// 대표 호출 위치 · CMapGpuScene::Create (a에 first->m_RenderProfile 전달)
// renderMode, cullMode, x, y 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
static bool SameProfile(const MAP_ASSET_RENDER_PROFILE& a, const MAP_ASSET_RENDER_PROFILE& b)
{
	return a.renderMode == b.renderMode && a.cullMode == b.cullMode && a.uvScale.x == b.uvScale.x &&
		   a.uvScale.y == b.uvScale.y && a.uvSpeed.x == b.uvSpeed.x && a.uvSpeed.y == b.uvSpeed.y &&
		   a.opacity == b.opacity && a.opacityPower == b.opacityPower && a.emissiveIntensity == b.emissiveIntensity &&
		   a.specularIntensity == b.specularIntensity && a.specularPower == b.specularPower &&
		   a.colorTint.x == b.colorTint.x && a.colorTint.y == b.colorTint.y && a.colorTint.z == b.colorTint.z &&
		   a.colorTint.w == b.colorTint.w && a.triplanarHeightScale == b.triplanarHeightScale &&
		   a.castsShadow == b.castsShadow;
}
// 호출 위치 · CMapGpuScene::Build_Resident
// 반환할 out의 World에 instance.World를 기록한다. WorldInvTranspose에는 instance.WorldInvTranspose를 대응시킨다.
static VTXMESHINSTANCE Payload(const FMapStaticInstance& instance, uint32_t bank, bool hasBank)
{
	VTXMESHINSTANCE out{};
	out.World = instance.World;
	out.WorldInvTranspose = instance.WorldInvTranspose;
	out.vLightmapScaleBias = instance.BakedLighting.scaleBias;
	out.vLightmapAverageScale = instance.BakedLighting.averageScale;
	out.vLightmapDirectionalScale = instance.BakedLighting.directionalScale;

	if (hasBank)
	{
		out.vLightmapDirectionalScale.w = static_cast<float>(bank);
	}

	out.vStaticShadowScaleBias = instance.BakedLighting.shadowScaleBias;
	out.vSourceWindOwnerPosition = instance.SourceWind.actorPositionSourceCm;
	out.vSourceWindDimensionsAndRadius = instance.SourceWind.objectDimensionsAndRadiusSourceCm;

	return out;
}

CMapGpuScene::~CMapGpuScene()
{
	if (m_Gpu)
	{
		CGameInstance::Get().Unregister_GpuSceneVisibility(m_Gpu.get());
	}

	for (const auto& cohort : m_Cohorts)
	{
		for (const auto& member : cohort.Members)
		{
			// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (auto batch = member.Batch.lock())
			{
				batch->m_bGpuMergedVisibility = false;
				batch->m_GpuScene.reset();
			}
		}
	}
}

// batch.m_pModelCom->Get_MaterialSurface에 mesh를 인자로 전달한다.
bool CMapGpuScene::Eligible(const CMapStaticBatchObject& batch)
{
	// 판단 1. CMapGpuScene::Prepare_Frame에서 이 반환값을 받으면 결과를 S_FALSE로 돌려준다.
	if (!batch.m_FrameState || batch.m_bGpuMutableTransform || !batch.m_pModelCom || !batch.m_pShaderCom ||
		batch.m_Instances.empty() || batch.m_FrustumCulling.bypass || batch.m_FrustumCulling.diagnostics ||
		batch.m_RenderProfile.renderMode != MAP_ASSET_RENDER_MODE::DEFERRED || batch.m_RenderProfile.opacity != 1.f ||
		!batch.m_pModelCom->Can_BatchStaticLightingWith(*batch.m_pModelCom))
	{
		return false;
	}

	for (uint32_t mesh = 0; mesh < batch.m_pModelCom->Get_NumMeshes(); ++mesh)
	{
		const auto* surface = batch.m_pModelCom->Get_MaterialSurface(mesh);

		if (!surface || surface->sourceFoliageWind ||
			surface->family != Engine::MODEL_SURFACE_FAMILY::SOURCE_BG_OPAQUE_MASKED ||
			(surface->renderMode != Engine::MODEL_SURFACE_RENDER_MODE::INHERIT &&
			 surface->renderMode != Engine::MODEL_SURFACE_RENDER_MODE::DEFERRED) ||
			batch.m_pModelCom->Has_MaterialTextureOverrides(mesh))
		{
			return false;
		}
	}

	return true;
}

// GPU 장면 리소스와 가시성·배칭·조명 설정, 환경 교체와 표면 바인딩 수집 상태를 함께 확인해 GPU 인스턴싱 사용 여부를 정한다.
bool CMapGpuScene::Enabled() const
{
	auto& game = CGameInstance::Get();

	const auto optimization = game.Get_RenderOptimizationSettings();

	return m_Gpu && game.Get_MapVisibilitySettings().GpuVisibilityEnabled && optimization.MapInstancingEnabled &&
		   optimization.IdenticalBatchEnabled && optimization.LightingBankEnabled &&
		   game.Get_MaterialRenderSettings().bUseSourceMaterials && !game.Is_SceneEnvironmentReplaced() &&
		   !CMapAssetRenderUtils::Is_SurfaceBindingCollectionActive();
}

// batch.m_iGpuCohort 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
bool CMapGpuScene::Can_Use(const CMapStaticBatchObject& batch) const
{
	return !batch.Has_DebugLowPolyPreview() && m_ResidentValid && Enabled() && batch.m_bGpuMergedVisibility &&
		   batch.m_iGpuCohort < m_Cohorts.size() && !m_Cohorts[batch.m_iGpuCohort].Draws.empty();
}

// Can_Use에서 batch를 먼저 확인한다.
bool CMapGpuScene::Is_Ready(const CMapStaticBatchObject& batch) const
{
	// 판단 1. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
	if (!Can_Use(batch) || !m_Frame || !m_Cohorts[batch.m_iGpuCohort].Active)
	{
		return false;
	}

	Engine::CGpuSceneVisibility::DRAW_OUTPUT output;

	return m_Gpu->Get_Draw(m_Cohorts[batch.m_iGpuCohort].Draws.front().Bin, m_Frame, output);
}
// 현재 프레임 번호를 정적 배치에 기록해 어느 프레임에 GPU 제출을 마쳤는지 식별한다.
void CMapGpuScene::Mark_Submitted(CMapStaticBatchObject& batch)
{
	batch.m_iGpuSubmittedFrame = m_FrameState->frameNumber;
}
// m_Frame를 0로 되돌린다.
void CMapGpuScene::Invalidate() noexcept
{
	m_ResidentValid = false;
	m_Frame = 0;

	if (m_Gpu)
	{
		m_Gpu->Invalidate_Frame();
	}
}
HRESULT CMapGpuScene::Build_Resident()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(),"Map.GpuScene.ResidentBuild");
	const auto settings = CGameInstance::Get().Get_MapVisibilitySettings();

	const auto optimization = CGameInstance::Get().Get_RenderOptimizationSettings();

	const auto previewMode = m_FrameState ? m_FrameState->meshLodPreviewMode : Engine::MESH_LOD_PREVIEW_MODE::AUTO;
	const bool previewRequested = previewMode != Engine::MESH_LOD_PREVIEW_MODE::AUTO;
	vector<Engine::CGpuSceneVisibility::SOURCE_INSTANCE> sources;
	vector<VTXMESHINSTANCE> payload;
	vector<Engine::CGpuSceneVisibility::DRAW_BIN> bins;
	auto staged = m_Cohorts;
	uint32_t activeCount = 0;

	for (auto& cohort : staged)
	{
		cohort.Draws.clear();
		cohort.ActiveMeshes.clear();
		cohort.Active = false;
		cohort.DrawnFrame = 0;

		auto first = cohort.Members.front().Batch.lock();
		bool compatible = first && Eligible(*first);

		if (compatible)
		{
			for (const auto& member : cohort.Members)
			{
				auto batch = member.Batch.lock();
				compatible = compatible && batch && Eligible(*batch) &&
							 SameProfile(first->m_RenderProfile, batch->m_RenderProfile) &&
							 batch->m_bMirrored == first->m_bMirrored &&
							 first->m_pModelCom->Can_BatchStaticLightingWith(*batch->m_pModelCom) &&
							 cohort.Banks[member.Bank]->Has_SameStaticLightingTextures(*batch->m_pModelCom);
			}
		}

		// 판단 1. 런타임 TRS가 변하는 소수 cohort는 기존 CPU 경로로 돌려 매프레임 scene 전체 재업로드를 피한다.
		if (!compatible)
		{
			continue;
		}

		const bool authored = first->m_pModelCom->Has_AuthoredStaticLod();
		const uint32_t meshCount = first->m_pModelCom->Get_NumMeshes();
		cohort.ActiveMeshes.assign(meshCount, 0u);
		uint32_t capacity = 0;

		for (auto& member : cohort.Members)
		{
			auto batch = member.Batch.lock();

			// 판단 2. batch의 멤버 m_Instances에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!batch || !Eligible(*batch) || !SameProfile(first->m_RenderProfile, batch->m_RenderProfile) ||
				batch->m_bMirrored != first->m_bMirrored ||
				!first->m_pModelCom->Can_BatchStaticLightingWith(*batch->m_pModelCom) ||
				!cohort.Banks[member.Bank]->Has_SameStaticLightingTextures(*batch->m_pModelCom))
			{
				return E_FAIL;
			}

			// 판단 3. HLOD 소유권은 mesh별이다. instance 단일 bit로 전 mesh를 함께 끄면
			// HLOD가 대체하지 않은 submesh까지 사라지므로 mesh별 연속 구간을 둔다.
			if (batch->m_Instances.size() > UINT32_MAX - capacity || !meshCount ||
				batch->m_Instances.size() > (UINT32_MAX - activeCount) / meshCount)
			{
				return E_INVALIDARG;
			}

			member.ActiveFirst = activeCount;
			activeCount += static_cast<uint32_t>(batch->m_Instances.size()) * meshCount;
			capacity += static_cast<uint32_t>(batch->m_Instances.size());
		}

		for (uint32_t mesh = 0; mesh < first->m_pModelCom->Get_NumMeshes(); ++mesh)
		{
			vector<GPU_MESH_LOD_RANGE> selected;

			if (!SelectGpuMeshLodRanges(*first->m_pModelCom, mesh, previewMode, cohort.Members.size(), selected))
			{
				return E_FAIL;
			}

			array<uint32_t, Engine::CGpuSceneVisibility::LodCount> lodBins;
			lodBins.fill(Engine::CGpuSceneVisibility::InvalidBin);
			array<float, Engine::CGpuSceneVisibility::LodCount> errors{};

			// 판단 4. bins에 넣을 값은 selected의 각 항목에서 가져온다.
			for (const auto& range : selected)
			{
				const uint32_t bin = static_cast<uint32_t>(bins.size());
				bins.push_back({range.Count, range.First, 0, capacity});

				// 판단 4-1. Stage의 원본 bin은 유효한 fallback으로 보존하지만, 강제 선택 중에는
				// 실제 선택할 한 단계만 제출해 빈 원본 draw와 불필요한 CPU 복귀를 막는다.
				// lease와 MeshLodEnabled 변경은 resident 재생성 뒤 다음 dispatch에 반영한다.
				if (authored || !previewRequested || range.Level == selected.back().Level)
				{
					cohort.Draws.push_back({mesh, range.Level, bin, range.Count});
				}

				const uint32_t slot = GpuMeshLodSlot(range.Level, previewRequested);
				lodBins[slot] = bin;
				errors[slot] = range.Error;
			}

			for (const auto& member : cohort.Members)
			{
				auto batch = member.Batch.lock();
				const auto* surface = batch->m_pModelCom->Get_MaterialSurface(mesh);

				for (uint32_t index = 0; index < batch->m_Instances.size(); ++index)
				{
					const auto& instance = batch->m_Instances[index];
					Engine::CGpuSceneVisibility::SOURCE_INSTANCE source;
					float margin = batch->m_FrustumCulling.baseMargin;

					if (batch->m_AssetGroupId == "landscape" ||
						instance.WorldBoundsRadius >= batch->m_FrustumCulling.largeObjectRadiusThreshold)
					{
						margin +=
							(std::max)(batch->m_FrustumCulling.largeObjectAbsoluteMargin,
									   instance.WorldBoundsRadius * batch->m_FrustumCulling.largeObjectRelativeMargin);
					}

					source.WorldSphere = {
						instance.WorldBoundsCenter.x,
						instance.WorldBoundsCenter.y,
						instance.WorldBoundsCenter.z,
						instance.WorldBoundsRadius + (std::max)(0.f, margin)};

					for (uint32_t lod = 0; lod < Engine::CGpuSceneVisibility::LodCount; ++lod)
					{
						source.LodBins[lod] = lodBins[lod];
						source.WorldErrors[lod] = errors[lod] * batch->m_InstanceLinearScaleBounds[index];
					}

					float distance = 0, pixels = 0;

					if (batch->m_FrameState->distanceCullingAllowed && CMapAssetRenderUtils::Get_SceneDistancePolicy(
																		   batch->m_SceneVisibilityKind,
																		   instance.WorldBoundsRadius,
																		   settings,
																		   distance,
																		   pixels))
					{
						source.DistanceLimit = distance * 1.1f / settings.DistanceScale;
						source.MaximumPixels = pixels * .9f;
					}

					source.ActiveSource =
						member.ActiveFirst + mesh * static_cast<uint32_t>(batch->m_Instances.size()) + index;
					source.Flags = (!surface || surface->sourceFoliageWind || (surface->sourceBgFlags & 64u) != 0 ||
									batch->m_pModelCom->Has_MaterialTexture(mesh, aiTextureType_OPACITY))
									   ? 1u
									   : 0u;

					if (authored)
					{
						source.Flags |= 4u;
						source.AuthoredMinDistance = batch->m_pModelCom->Get_AuthoredStaticLodDistance();
						source.AuthoredSphereRadius = instance.WorldBoundsRadius;
					}
					else if (previewRequested)
					{
						source.Flags |= 2u;
					}

					sources.push_back(source);
					payload.push_back(Payload(instance, member.Bank, cohort.Banks.size() > 1));
				}
			}
		}
	}

	// 판단 5. sources에서 처리할 원소가 하나도 없을 때 반환할 값은 E_FAIL이다. 이 경우 순회를 시작할 필요가 없다.
	if (sources.empty())
	{
		return E_FAIL;
	}

	const auto bytes =
		span<const uint8_t>(reinterpret_cast<const uint8_t*>(payload.data()), payload.size() * sizeof(VTXMESHINSTANCE));
	const HRESULT hr = m_Gpu->Stage(sources, bytes, bins, activeCount, sizeof(VTXMESHINSTANCE));

	if (FAILED(hr))
	{
		return hr;
	}

	m_Cohorts.swap(staged);
	m_Active.assign(activeCount, 0);
	m_SettingsRevision = settings.Revision;

	for (const auto& cohort : m_Cohorts)
	{
		for (const auto& member : cohort.Members)
		{
			// 판단 6. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
			if (auto batch = member.Batch.lock())
			{
				batch->m_bGpuMergedVisibility = !cohort.Draws.empty();
			}
		}
	}

	m_PreviewMode = previewMode;
	m_OptimizationRevision = optimization.Revision;
	m_ResidentValid = true;

	return S_OK;
}
bool CMapGpuScene::Can_ReplaceHlodMesh(
	const CMapStaticBatchObject& batch,
	uint32_t mesh,
	const MAP_CHUNK_CLAIM& claim,
	span<const uint8_t> candidates,
	const MAP_CAMERA_CULL_SNAPSHOT& camera) const
{
	// 판단 1. 명시 저폴리와 HLOD의 병행 정책을 source/replacement 양쪽에서 동일하게 소비한다.
	if (!batch.Allows_CutsceneHlod())
	{
		return false;
	}

	if (!Can_Use(batch))
	{
		return false;
	}

	bool anyColorCandidate = false;

	for (const auto& member : m_Cohorts[batch.m_iGpuCohort].Members)
	{
		auto peer = member.Batch.lock();

		// 판단 2. peer의 멤버 Is_FinalCameraColorCandidate에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!peer)
		{
			return false;
		}

		// final-camera Layer의 처리 순서와 무관하게 같은 보수적 색상 bounds를 쓴다.
		// 현재 후보 밖 원본이 하나라도 남으면 global GPU draw는 사라지지 않는다.
		if (!peer->Is_FinalCameraColorCandidate(&camera))
		{
			continue;
		}

		anyColorCandidate = true;

		if (mesh >= peer->m_ChunkClaims.size() || peer->m_ChunkClaims[mesh].get() != &claim ||
			mesh >= peer->m_ChunkClaimMemberIndices.size())
		{
			return false;
		}

		const auto index = peer->m_ChunkClaimMemberIndices[mesh];

		if (index >= candidates.size() || !candidates[index])
		{
			return false;
		}
	}

	return anyColorCandidate;
}

uint32_t CMapGpuScene::Get_HlodMeshIndexLimit(const CMapStaticBatchObject& batch, uint32_t mesh) const
{
	if (!Can_Use(batch) || batch.m_pModelCom->Has_AuthoredStaticLod())
	{
		return 0u;
	}

	uint32_t limit = UINT32_MAX;
	const bool lodEnabled = CGameInstance::Get().Get_RenderOptimizationSettings().MeshLodEnabled;

	// GPU는 instance별로 batch CPU LOD보다 작은 단계를 고를 수 있다. 상주한
	// 모든 단계 중 최소 index 수를 하한으로 써 shader float 판정을 복제하지 않는다.
	// 실제 화면에서는 다소 보수적으로 탈락해도 HLOD가 원본 triangle을 늘리지는 않는다.
	// 판단 1. GPU 코호트의 여러 드로우 중 요청한 메시와 LOD 정책에 맞는 항목만 계산해야 다른 메시의 인덱스가 한도로 섞이지 않는다.
	for (const auto& draw : m_Cohorts[batch.m_iGpuCohort].Draws)
	{
		if (draw.Mesh == mesh && (lodEnabled || !draw.Lod))
		{
			limit = (std::min)(limit, draw.IndexCount);
		}
	}

	return limit == UINT32_MAX ? 0u : limit;
}

HRESULT CMapGpuScene::Prepare_Frame(const Engine::CGpuSceneVisibility::FRAME& frame)
{
	m_Frame = 0;

	if (!Enabled())
	{
		return S_FALSE;
	}

	auto& game = CGameInstance::Get();

	if (!m_ResidentValid || m_SettingsRevision != game.Get_MapVisibilitySettings().Revision ||
		m_OptimizationRevision != game.Get_RenderOptimizationSettings().Revision ||
		(m_FrameState && m_PreviewMode != m_FrameState->meshLodPreviewMode))
	{
		const HRESULT hr = Build_Resident();

		if (FAILED(hr))
		{
			m_ResidentValid = false;
			return S_FALSE;
		}
	}

	// Engine::CProfilerScope scope(game.Get_Profiler(),"Map.GpuScene.ActiveUpload");
	std::fill(m_Active.begin(), m_Active.end(), 0u);
	bool hasGpuWork = false;
	uint32_t activeOwners = 0u;

	for (auto& cohort : m_Cohorts)
	{
		cohort.Active = false;
		std::fill(cohort.ActiveMeshes.begin(), cohort.ActiveMeshes.end(), uint8_t(0));

		if (cohort.Draws.empty())
		{
			continue;
		}

		uint64_t separateDraws = 0u;
		uint32_t cohortOwners = 0u;

		for (const auto& member : cohort.Members)
		{
			auto batch = member.Batch.lock();

			// 판단 1. 이번 순회의 프레임 기준은 m_FrameState이다. batch->m_iGpuSubmittedFrame 값이 다르면 이 항목을 건너뛴다.
			if (!batch || batch->Has_DebugLowPolyPreview() || batch->m_iGpuSubmittedFrame != m_FrameState->frameNumber)
			{
				continue;
			}

			if (!Eligible(*batch))
			{
				Invalidate();
				return S_FALSE;
			}

			const auto meshCount = batch->m_pModelCom->Get_NumMeshes();

			// member의 mesh들은 같은 instance flag를 소비한다. 첫 unclaimed mesh에서만
			// 평가하고 나머지 lane은 복사하며, 고유 owner 수도 그 순회에서 함께 센다.
			const MapGpuSceneActiveMask::MEMBER_RESULT memberResult = MapGpuSceneActiveMask::Prepare_Member(
				span<const FMapStaticInstance>(batch->m_Instances),
				meshCount,
				member.ActiveFirst,
				batch->m_Instances.size(),
				span<uint32_t>(m_Active),
				span<uint8_t>(cohort.ActiveMeshes),
				[&](uint32_t mesh)
				{
					return batch->Is_ChunkMeshClaimed(mesh);
				},
				[](const FMapStaticInstance& instance)
				{
					return instance.Visible && !instance.Suppressed && !instance.CameraPreviewSuppressed &&
						   !instance.CutsceneTargetSuppressed && !instance.ColorProxySuppressed;
				});

			if (!memberResult.Valid)
			{
				Invalidate();
				return S_FALSE;
			}

			separateDraws += memberResult.SeparateDraws;
			cohortOwners += memberResult.ActiveOwners;
		}

		if (!separateDraws)
		{
			continue;
		}

		const uint64_t indirectDraws = static_cast<uint64_t>(std::count_if(
			cohort.Draws.begin(),
			cohort.Draws.end(),
			[&](const DRAW& draw)
			{
				return cohort.ActiveMeshes[draw.Mesh] != 0u;
			}));

		if (!indirectDraws)
		{
			continue;
		}

		if (indirectDraws >= separateDraws)
		{
			// 남은 mesh만 비교한다. CPU 복귀 cohort의 mask는 반드시 지워
			// 다른 cohort의 성공 때문에 불필요한 GPU source가 함께 실행되지 않게 한다.
			// Engine::CProfilerScope fallbackScope(game.Get_Profiler(),"Map.GpuScene.CpuFallback");
			const auto* camera = CMapAssetRenderUtils::Capture_CameraCullSnapshotView();

			for (const auto& member : cohort.Members)
			{
				// 판단 2. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
				if (auto batch = member.Batch.lock())
				{
					const size_t count = batch->m_Instances.size() * cohort.ActiveMeshes.size();
					std::fill_n(m_Active.begin() + member.ActiveFirst, count, 0u);

					if (!batch->Has_DebugLowPolyPreview() && batch->m_iGpuSubmittedFrame == m_FrameState->frameNumber &&
						!batch->Are_AllChunkMeshesClaimed() && FAILED(batch->Prepare_FinalCameraVisibility(camera)))
					{
						return S_FALSE;
					}
				}
			}

			continue;
		}

		auto first = cohort.Members.front().Batch.lock();

		// 판단 3. first의 멤버 m_pModelCom에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!first || !Eligible(*first))
		{
			Invalidate();
			return S_FALSE;
		}

		for (const auto& member : cohort.Members)
		{
			auto batch = member.Batch.lock();

			if (!batch || batch->Has_DebugLowPolyPreview() || batch->m_iGpuSubmittedFrame != m_FrameState->frameNumber)
			{
				continue;
			}

			if (!Eligible(*batch) || !first->m_pModelCom->Can_BatchStaticLightingWith(*batch->m_pModelCom) ||
				!cohort.Banks[member.Bank]->Has_SameStaticLightingTextures(*batch->m_pModelCom))
			{
				Invalidate();
				return S_FALSE;
			}
		}

		cohort.Active = true;
		hasGpuWork = true;
		activeOwners += cohortOwners;
	}

	if (!hasGpuWork)
	{
		return S_FALSE;
	}

	const HRESULT hr = m_Gpu->Set_ActiveSources(m_Active, activeOwners);

	// 판단 4. hr의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 m_Frame에 frame.FrameId 값을 저장한다.
	if (SUCCEEDED(hr))
	{
		m_Frame = frame.FrameId;
	}

	return hr;
}

HRESULT CMapGpuScene::Try_Render(CMapStaticBatchObject& batch)
{
	if (!Can_Use(batch) || !m_Frame)
	{
		return S_FALSE;
	}

	auto& cohort = m_Cohorts[batch.m_iGpuCohort];
	Engine::CGpuSceneVisibility::DRAW_OUTPUT output;

	// 판단 1. Active는 이번 프레임에 GPU를 선택한 cohort만 의미한다. 소수 cell은 CPU로
	// 돌아가며 이전 GPU FrameResult를 재사용하거나 성공 처리해 원본을 누락하지 않는다.
	if (!cohort.Active || cohort.Draws.empty() || !m_Gpu->Get_Draw(cohort.Draws.front().Bin, m_Frame, output))
	{
		return S_FALSE;
	}

	if (cohort.DrawnFrame == m_Frame)
	{
		return cohort.FrameResult;
	}

	// 현재 GPU 결과를 소비하기로 확정한 뒤에는 member 하나만 CPU로 재시도하지 않는다.
	// 앞선 원본 draw와 뒤 cohort draw가 중복되는 것을 막기 위해 실패도 cohort 전체에 남긴다.
	cohort.DrawnFrame = m_Frame;
	cohort.FrameResult = E_FAIL;

	const auto& model = cohort.Banks.front();
	const auto* camera = CMapAssetRenderUtils::Capture_CameraCullSnapshotView();

	if (!camera)
	{
		return E_FAIL;
	}

	auto* profiler = CGameInstance::Get().Get_Profiler();

	// Engine::CProfilerScope scope(profiler,"Map.GpuScene.IndirectRender");
	// Engine::CProfilerWorkScope renderWork(profiler,Engine::EProfilerWork::MapBatchRender);
	array<const Engine::CModel*, 8> models{};

	for (size_t i = 0; i < cohort.Banks.size(); ++i)
	{
		models[i] = cohort.Banks[i].get();
	}

	const uint32_t pass = CMapAssetRenderUtils::Select_Pass(batch.m_RenderProfile, batch.m_bMirrored);

	if (pass > 2 || FAILED(CMapAssetRenderUtils::Bind_CameraCullSnapshot(batch.m_pShaderCom, *camera)))
	{
		return E_FAIL;
	}

	uint32_t submitted = 0, lastMesh = UINT32_MAX;
	const uint32_t noBank = 0;

	if (FAILED(batch.m_pShaderCom->Bind_RawValue("g_MapLightingBankSize", &noBank, sizeof(noBank))))
	{
		return E_FAIL;
	}

	for (const auto& draw : cohort.Draws)
	{
		if (!cohort.ActiveMeshes[draw.Mesh])
		{
			continue;
		}

		if (!m_Gpu->Get_Draw(draw.Bin, m_Frame, output))
		{
			return E_FAIL;
		}

		if (draw.Mesh != lastMesh)
		{
			HRESULT hr = S_OK;
			{
				// Engine::CProfilerDetailScope materialScope(profiler,"Map.Batch.Material.Bind");
				// Engine::CProfilerWorkScope materialWork(profiler,Engine::EProfilerWork::MapBatchMaterial);
				hr = CMapAssetRenderUtils::Bind_Material(
					model,
					batch.m_pShaderCom,
					draw.Mesh,
					batch.m_RenderProfile,
					batch.Get_RenderElapsedTime(),
					nullptr,
					batch.m_AssetId,
					nullptr,
					nullptr,
					MAP_MATERIAL_BINDING_MODE::INSTANCED);

				if (SUCCEEDED(hr) && cohort.Banks.size() > 1)
				{
					hr = model->Bind_StaticLightingBankMesh(
						batch.m_pShaderCom,
						span<const Engine::CModel* const>(models.data(), cohort.Banks.size()),
						draw.Mesh);
				}
			}

			if (SUCCEEDED(hr))
			{
				// Engine::CProfilerDetailScope passScope(profiler,"Map.Batch.Pass.Apply");
				// Engine::CProfilerWorkScope passWork(profiler,Engine::EProfilerWork::MapBatchPass);
				hr = batch.m_pShaderCom->Begin(
					(cohort.Banks.size() == 1  ? 24u
					 : cohort.Banks.size() < 4 ? 30u
											   : 27u) +
					pass);
			}

			if (FAILED(hr))
			{
				(void)batch.m_pShaderCom->Bind_RawValue("g_MapLightingBankSize", &noBank, sizeof(noBank));
				return hr;
			}

			lastMesh = draw.Mesh;
		}

		{
			// Engine::CProfilerDetailScope drawScope(profiler,"Map.Batch.Mesh.Submit");
			// Engine::CProfilerWorkScope drawWork(profiler,Engine::EProfilerWork::MapBatchDraw);
			const HRESULT hr = model->Render_InstancedIndirect(
				draw.Mesh,
				output.InstanceBuffer,
				output.Stride,
				output.InstanceByteOffset,
				output.Arguments,
				output.ArgumentByteOffset,
				draw.Lod);

			if (FAILED(hr))
			{
				return hr;
			}
		}

		// 판단 2. args의 생존 수는 GPU 소유다. 성공한 명령/LOD만 기록하고 count는
		// profiler의 비동기 args 결과와 frame+buffer ordinal+offset으로 결합한다.
		if (m_FrameState && m_FrameState->geometryDiagnostics)
		{
			auto& diagnostics = *m_FrameState->geometryDiagnostics;

			try
			{
				MAP_GEOMETRY_DIAGNOSTIC_DRAW row;
				row.path = "gpu_indirect";
				row.assetId = batch.m_AssetId;
				row.meshIndex = draw.Mesh;
				row.lod = draw.Lod;
				row.indexCount = draw.IndexCount;
				row.vertexBufferCount = model->Get_StaticMeshLodVertexCount(draw.Mesh, draw.Lod);
				row.instanceCountKnown = false;
				row.argsByteOffset = output.ArgumentByteOffset;
				row.cohortId = batch.m_iGpuCohort;
				row.bin = draw.Bin;
				row.gpuFrameId = m_Frame;

				if (profiler)
				{
					row.geometryFrameNumber = profiler->Get_GeometryFrameNumber();
					row.indirectBufferOrdinal = profiler->Get_GeometryIndirectBufferOrdinal(output.Arguments);
				}

				diagnostics.Record(std::move(row));
			}
			catch (...)
			{
				++diagnostics.droppedDraws;
			}
		}

		++submitted;
	}

	cohort.FrameResult = batch.m_pShaderCom->Bind_RawValue("g_MapLightingBankSize", &noBank, sizeof(noBank));

	return cohort.FrameResult;
}

// 호출 위치 · CMapAssetManager::Load_Area(MapAssetManager.cpp)
shared_ptr<CMapGpuScene> CMapGpuScene::Create(
	span<const shared_ptr<CMapStaticBatchObject>> batches, const shared_ptr<MAP_STATIC_BATCH_FRAME_STATE>& frameState)
{
	if (!frameState || batches.empty())
	{
		return {};
	}

	try
	{
		auto scene = shared_ptr<CMapGpuScene>(new CMapGpuScene);
		scene->m_FrameState = frameState;
		unordered_map<string, vector<uint32_t>> byGeometry;

		// 판단 1. key에 넣을 값은 batches의 각 항목에서 가져온다.
		for (const auto& batch : batches)
		{
			// 판단 1-1. batch의 멤버 m_pModelCom에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!batch || !Eligible(*batch))
			{
				continue;
			}

			const auto& hash = batch->m_pModelCom->Get_GeometryPayloadSha256();
			string key(reinterpret_cast<const char*>(hash.data()), hash.size());
			key.push_back(batch->m_bMirrored ? 1 : 0);
			auto& candidates = byGeometry[key];
			bool inserted = false;

			// 판단 1-2. cohort.Banks에 넣을 값은 candidates의 각 항목에서 가져온다.
			for (uint32_t index : candidates)
			{
				auto& cohort = scene->m_Cohorts[index];
				auto first = cohort.Members.front().Batch.lock();

				// 판단 1-2-1. first의 멤버 m_pDevice에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (!first || !SameProfile(first->m_RenderProfile, batch->m_RenderProfile) ||
					!first->m_pModelCom->Can_BatchStaticLightingWith(*batch->m_pModelCom))
				{
					continue;
				}

				uint32_t bank = 0;

				for (; bank < cohort.Banks.size(); ++bank)
				{
					if (cohort.Banks[bank]->Has_SameStaticLightingTextures(*batch->m_pModelCom))
					{
						break;
					}
				}

				if (bank == cohort.Banks.size())
				{
					if (bank == 8)
					{
						continue;
					}

					cohort.Banks.push_back(batch->m_pModelCom);
				}

				cohort.Members.push_back({batch, bank, 0});
				inserted = true;
				break;
			}

			if (!inserted)
			{
				candidates.push_back(static_cast<uint32_t>(scene->m_Cohorts.size()));
				COHORT cohort;
				cohort.Members.push_back({batch, 0, 0});
				cohort.Banks.push_back(batch->m_pModelCom);
				scene->m_Cohorts.push_back(std::move(cohort));
			}
		}

		// 원본 draw 하나를 여러 LOD bin으로 늘리지 않는다. singleton은 기존 경로가 더 싸다.
		std::erase_if(
			scene->m_Cohorts,
			[](const auto& cohort)
			{
				return cohort.Members.size() < 2;
			});

		// 판단 2. scene->m_Cohorts에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (scene->m_Cohorts.empty())
		{
			return {};
		}

		auto first = scene->m_Cohorts.front().Members.front().Batch.lock();
		scene->m_Gpu = std::make_shared<Engine::CGpuSceneVisibility>(first->m_pDevice.Get(), first->m_pContext.Get());

		if (FAILED(scene->m_Gpu->Initialize()) || FAILED(scene->Build_Resident()))
		{
			return {};
		}

		const weak_ptr<CMapGpuScene> weak = scene;
		scene->m_Gpu->Set_FramePrepareCallback(
			[weak](const auto& frame)
			{
				auto owner = weak.lock();

				return owner ? owner->Prepare_Frame(frame) : S_FALSE;
			});

		for (uint32_t index = 0; index < scene->m_Cohorts.size(); ++index)
		{
			for (const auto& member : scene->m_Cohorts[index].Members)
			{
				// 판단 3. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
				if (auto batch = member.Batch.lock())
				{
					batch->m_GpuScene = scene;
					batch->m_iGpuCohort = index;
					batch->m_bGpuMergedVisibility = true;
				}
			}
		}

		CGameInstance::Get().Register_GpuSceneVisibility(scene->m_Gpu);
		return scene;
	}
	catch (...)
	{
		return {};
	}
}
