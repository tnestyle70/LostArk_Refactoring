#include "MapAssetObject.h"
#include "CardMazeVisualPolicy.h"
#include "Engine_RenderTypes.h"
#include "GameInstance.h"
#include "MapAssetRenderUtils.h"
#include "MeshLod.h"
#include "Model.h"
#include "Profiler.h"
#include "Shader.h"
#include "SourceMovieMaterialPrograms.h"
#include <cstring>

// 확정된 카메라와 재질로 렌더 그룹을 선택한다. 그림자·물·연출 패스는 같은 모델의 입력을 사용한다.
NS_BEGIN(Client)

// 제출할 때와 그릴 때 같은 기준을 쓴다. 한 모델 안에서도 재질에 따라 메시가 다른 큐로 갈 수 있다.
static RENDERGROUP Get_MaterialRenderGroup(const MAP_ASSET_RENDER_PROFILE& profile)
{
	switch (profile.renderMode)
	{
	case MAP_ASSET_RENDER_MODE::DEFERRED:
		return RENDERGROUP::NONBLEND;
	case MAP_ASSET_RENDER_MODE::BACKGROUND:
		return RENDERGROUP::PRIORITY;
	case MAP_ASSET_RENDER_MODE::TRANSLUCENT:
	case MAP_ASSET_RENDER_MODE::ADDITIVE:
	case MAP_ASSET_RENDER_MODE::WATER:
		return RENDERGROUP::BLEND;
	}

	return RENDERGROUP::END;
}

// CLayer가 최종 카메라를 확정한 뒤 부른다. 그룹별로 한 번씩만 등록하고 Render_Group에서 메시를 고른다.
void CMapAssetObject::Submit_FinalCamera()
{
	auto& game = CGameInstance::Get();

	if (!Is_Rendered() || m_fPresentationOpacityMultiplier <= 0.f || game.Is_SceneEnvironmentReplaced())
	{
		return;
	}

	const auto* camera = CMapAssetRenderUtils::Capture_CameraCullSnapshotView();
	const bool cameraVisible = !camera || !Should_CullCamera(*camera);
	bool queued[static_cast<size_t>(RENDERGROUP::END)]{};
	bool hasVertexDisplacement = false;

	// 판단 1. 한 모델 안에서도 메시별 재질과 렌더 그룹이 다를 수 있다. 모델 전체를 하나의 색 패스로 가정하지 않고 메시별 제출 조건을 검사한다.
	for (uint32_t mesh = 0; mesh < m_pModelCom->Get_NumMeshes(); ++mesh)
	{
		const auto profile = Get_MaterialRenderProfile(mesh);
		const auto* surface = m_pModelCom->Get_MaterialSurface(mesh);
		const auto group = Get_MaterialRenderGroup(profile);
		hasVertexDisplacement |= m_pModelCom->Has_MorphBaseVertices(mesh) ||
								 (surface && surface->family == Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER &&
								  surface->sourceCharacter.program == 43u);

		if (group != RENDERGROUP::END && (group == RENDERGROUP::PRIORITY || cameraVisible))
		{
			queued[static_cast<size_t>(group)] = true;

			if (surface && surface->family == Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER &&
				((surface->sourceCharacter.program >= 38u && surface->sourceCharacter.program <= 43u) ||
				 SourceMovieMaterial::Needs_SceneColor(surface->sourceCharacter.program)))
			{
				game.Request_SceneColorSnapshot();
			}
		}

		if (profile.renderMode == MAP_ASSET_RENDER_MODE::DEFERRED && profile.castsShadow &&
			game.Is_ShadowLightEnabled())
		{
			queued[static_cast<size_t>(RENDERGROUP::SHADOW)] = true;
		}
	}

	// 판단 2. 카메라 밖의 모델도 화면에 그림자를 드리울 수 있다.
	// 정점이 변형되는 모델은 정적인 경계만으로 그림자를 제외하지 않는다.
	MAP_SHADOW_CULL_SNAPSHOT light;

	if (queued[static_cast<size_t>(RENDERGROUP::SHADOW)] && m_bHasWorldCullBounds && !hasVertexDisplacement &&
		CMapAssetRenderUtils::Capture_ShadowCullSnapshot(light) &&
		!CMapAssetRenderUtils::Intersects_ShadowCullSnapshot(light, m_vWorldCullCenter, m_fWorldCullRadius))
	{
		queued[static_cast<size_t>(RENDERGROUP::SHADOW)] = false;
	}

	if (cameraVisible && IsCardMazeFloorReceiver(m_iPlacementId, m_AssetId))
	{
		queued[static_cast<size_t>(RENDERGROUP::PICKING)] = true;
	}

	for (size_t group = 0; group < std::size(queued); ++group)
	{
		if (queued[group])
		{
			game.Add_RenderObject(
				static_cast<RENDERGROUP>(group),
				static_pointer_cast<CGameObject>(shared_from_this()));
		}
	}
}

// 직접 그리기를 요청한 호출자도 각 색상 그룹에 속하는 메시만 한 번씩 그린다.
HRESULT CMapAssetObject::Render()
{
	// 판단 1. 앞 그룹이 실패했으면 다음 그룹까지 진행하지 않는다.
	for (const auto group : {RENDERGROUP::PRIORITY, RENDERGROUP::NONBLEND, RENDERGROUP::BLEND})
	{
		if (FAILED(Render_Group(group)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

HRESULT CMapAssetObject::Render_Group(RENDERGROUP group)
{
	Engine::CProfiler* const renderProfiler = CGameInstance::Get().Get_Profiler();

	// Engine::CProfilerWorkScope renderWork(renderProfiler, Engine::EProfilerWork::MapObjectRender);
	const bool picking = group == RENDERGROUP::PICKING;

	if (picking && !IsCardMazeFloorReceiver(m_iPlacementId, m_AssetId))
	{
		return S_OK;
	}

	// 판단 1. Submit_FinalCamera 이후에도 연출이 대상을 숨길 수 있다. 그리기 직전에 다시 검사한다.
	if (!Is_Rendered() || m_fPresentationOpacityMultiplier <= 0.f || CGameInstance::Get().Is_SceneEnvironmentReplaced())
	{
		return S_OK;
	}

	const auto* cameraSnapshot = CMapAssetRenderUtils::Capture_CameraCullSnapshotView();
	const bool_t background = group == RENDERGROUP::PRIORITY;

	if (!background && cameraSnapshot && Should_CullCamera(*cameraSnapshot))
	{
		return S_OK;
	}

	if (Engine::CProfiler* profiler = CGameInstance::Get().Get_Profiler())
	{
		profiler->Add_Counter(Engine::EProfilerCounter::MapVisibleInstances);
	}

	Engine::MESH_SCREEN_LOD_DESC screenLod{};
	const bool authoredLod = m_pModelCom->Has_AuthoredStaticLod() && !picking;
	const bool ordinaryLod = m_bStaticSceneOptimizations && group == RENDERGROUP::NONBLEND &&
							 m_SceneVisibilityKind != MAP_SCENE_VISIBILITY_KIND::ORDERED_SURFACE &&
							 m_SceneVisibilityKind != MAP_SCENE_VISIBILITY_KIND::DEFORMING &&
							 m_fPresentationOpacityMultiplier == 1.f;
	const bool useScreenLod = (authoredLod || ordinaryLod) && cameraSnapshot && m_bHasWorldCullBounds &&
							  CMapAssetRenderUtils::Build_ObjectScreenLod(
								  *cameraSnapshot,
								  m_vWorldCullCenter,
								  m_fWorldCullRadius,
								  *m_pTransformCom->Get_WorldMatrixPtr(),
								  CGameInstance::Get().Get_ViewportSize(),
								  1.f,
								  screenLod);

	// 판단 2. 피킹은 원본을 쓴다. 일반 불투명 모델은 축약이 허용된 장면과 재질에서만 화면 크기로 LOD를 고른다.
	screenLod.previewMode = useScreenLod ? m_eCutsceneGeometryPreviewMode : Engine::MESH_LOD_PREVIEW_MODE::AUTO;

	const float4_t worldCullSphere(
		m_vWorldCullCenter.x,
		m_vWorldCullCenter.y,
		m_vWorldCullCenter.z,
		m_fWorldCullRadius);

	// 판단 3. 행렬을 한 번 준비한 뒤 이번 그룹의 메시마다 재질, 패스, 그리기 순서로 진행한다.
	bool_t waterBindingsAttempted = false;
	HRESULT renderResult = S_OK;
	{
		// Engine::CProfilerWorkScope work(renderProfiler, Engine::EProfilerWork::MapObjectShaderResources);
		renderResult = Bind_ShaderResources(cameraSnapshot);
	}

	if (SUCCEEDED(renderResult))
	{
		renderResult = Render_Meshes(
			group,
			useScreenLod ? &screenLod : nullptr,
			m_bHasWorldCullBounds ? &worldCullSphere : nullptr,
			waterBindingsAttempted);
	}

	// 판단 4. Shader 복제본이 같은 FX11 Effect를 쓴다. 중간에 실패한 경우에도 다음 객체에 연출값이 남지 않게 한다.
	// 원래 그리기 오류를 우선하되 초기화는 두 종류 모두 시도한다.
	const HRESULT resetResult = Reset_PresentationVortexShaderResources();
	const HRESULT waterResetResult = waterBindingsAttempted ? Bind_WaterShaderResources(false) : S_OK;

	if (FAILED(renderResult))
	{
		return renderResult;
	}

	return FAILED(resetResult) ? resetResult : waterResetResult;
}

// Render_Group이 준비한 입력은 호출이 끝날 때까지만 빌린다. 메시마다 재질과 패스가 다를 수 있다.
HRESULT CMapAssetObject::Render_Meshes(
	RENDERGROUP group,
	const Engine::MESH_SCREEN_LOD_DESC* screenLod,
	const float4_t* worldCullSphere,
	bool_t& waterBindingsAttempted)
{
	// Engine::CProfiler* const renderProfiler = CGameInstance::Get().Get_Profiler();
	const bool picking = group == RENDERGROUP::PICKING;

	for (uint32_t meshIndex = 0; meshIndex < m_pModelCom->Get_NumMeshes(); ++meshIndex)
	{
		// 판단 1. 색상 패스는 현재 그룹에 속한 메시만 그린다. 피킹은 바닥 수신기의 전체 메시를 사용한다.
		auto profile = Get_MaterialRenderProfile(meshIndex);

		if (!picking && Get_MaterialRenderGroup(profile) != group)
		{
			continue;
		}

		// 판단 2. 물 설정이 없는 배치는 일반 반투명 패스로 보낸다.
		const bool_t bWater = profile.renderMode == MAP_ASSET_RENDER_MODE::WATER && m_bHasWaterProfile;

		// Engine::CProfilerWorkScope waterWork(bWater ? renderProfiler : nullptr,
		// Engine::EProfilerWork::MapWaterRender);
		if (profile.renderMode == MAP_ASSET_RENDER_MODE::WATER && !m_bHasWaterProfile)
		{
			profile.renderMode = MAP_ASSET_RENDER_MODE::TRANSLUCENT;
		}

		// 피킹 패스 25~27도 재질 패스와 같은 앞면, 뒷면, 양면 선택을 따른다.
		const uint32_t materialPass = CMapAssetRenderUtils::Select_Pass(profile, m_bMirrored);
		const uint32_t passIndex = picking ? 25u + materialPass % 3u : materialPass;
		profile.opacity *= m_fPresentationOpacityMultiplier;

		if (bWater)
		{
			// 판단 2-1. 일부만 연결된 뒤 실패해도 Render_Group에서 물 입력을 정리해야 한다.
			waterBindingsAttempted = true;

			const HRESULT waterResult = Bind_WaterShaderResources(true);

			if (FAILED(waterResult))
			{
				return waterResult;
			}
		}

		// 판단 3. 재질, 패스, 메시 중 한 단계가 실패하면 후속 제출을 멈추고 공통 정리로 돌아간다.
		{
			// Engine::CProfilerWorkScope work(renderProfiler, Engine::EProfilerWork::MapObjectMaterial);
			if (FAILED(
					CMapAssetRenderUtils::Bind_Material(
						m_pModelCom,
						m_pShaderCom,
						meshIndex,
						profile,
						m_fElapsedTime,
						nullptr,
						m_AssetId,
						&m_BakedLighting,
						worldCullSphere,
						MAP_MATERIAL_BINDING_MODE::OBJECT,
						&m_SourceWind)))
			{
				return E_FAIL;
			}
		}
		{
			// Engine::CProfilerWorkScope work(renderProfiler, Engine::EProfilerWork::MapObjectPass);
			if (FAILED(m_pShaderCom->Begin(passIndex)))
			{
				return E_FAIL;
			}
		}
		{
			// Engine::CProfilerWorkScope work(renderProfiler, Engine::EProfilerWork::MapObjectDraw);
			if (FAILED(m_pModelCom->Render(meshIndex, screenLod)))
			{
				return E_FAIL;
			}
		}
	}

	return S_OK;
}

// 카드 미로 바닥만 일반 월드 스프라이트보다 먼저 그린다.
int32_t CMapAssetObject::Get_BlendSortPriority() const
{
	// 판단 1. 다른 반투명 벽과 표식의 정렬 우선순위는 그대로 둔다.
	if (IsCardMazeFloorReceiver(m_iPlacementId, m_AssetId))
	{
		return -1;
	}

	return 0;
}

// Renderer.cpp의 CRenderer::Render_Shadow가 그림자 그룹에 제출된 객체에 가상 호출한다.
HRESULT CMapAssetObject::Render_Shadow()
{
	// 판단 1. 실패하면 현재 그림자 패스도 실패한다.
	constexpr uint32_t STATIC_SHADOW_PASS_BASE = 12u;
	constexpr uint32_t OPAQUE_SHADOW_PASS_BASE = 20u;

	if (!Is_Rendered() || m_fPresentationOpacityMultiplier <= 0.f || CGameInstance::Get().Is_SceneEnvironmentReplaced())
	{
		return S_OK;
	}

	if (!m_RenderProfile.castsShadow)
	{
		return S_OK;
	}

	// Use the final light volume after frame providers, never the camera volume.
	// The beach-wave source VS displaces vertices beyond the static model bounds.
	bool_t hasVertexDisplacement = false;

	for (uint32_t mesh = 0u; mesh < m_pModelCom->Get_NumMeshes(); ++mesh)
	{
		const auto* surface = m_pModelCom->Get_MaterialSurface(mesh);

		if (m_pModelCom->Has_MorphBaseVertices(mesh) ||
			(surface && surface->family == Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER &&
			 surface->sourceCharacter.program == 43u))
		{
			hasVertexDisplacement = true;
			break;
		}
	}

	MAP_SHADOW_CULL_SNAPSHOT lightSnapshot{};

	if (m_bHasWorldCullBounds && !hasVertexDisplacement &&
		CMapAssetRenderUtils::Capture_ShadowCullSnapshot(lightSnapshot) &&
		!CMapAssetRenderUtils::Intersects_ShadowCullSnapshot(lightSnapshot, m_vWorldCullCenter, m_fWorldCullRadius))
	{
		return S_OK;
	}

	if (FAILED(Bind_ShadowShaderResources()))
	{
		return E_FAIL;
	}

	for (uint32_t iMesh = 0; iMesh < m_pModelCom->Get_NumMeshes(); ++iMesh)
	{
		auto presentationProfile = Get_MaterialRenderProfile(iMesh);

		if (presentationProfile.renderMode != MAP_ASSET_RENDER_MODE::DEFERRED || !presentationProfile.castsShadow)
		{
			continue;
		}

		const uint32_t iCullPass = CMapAssetRenderUtils::Select_Pass(presentationProfile, m_bMirrored);

		if (iCullPass > 2u)
		{
			return E_UNEXPECTED;
		}

		presentationProfile.opacity *= m_fPresentationOpacityMultiplier;

		const bool_t opaqueShadow = CMapAssetRenderUtils::Uses_OpaqueShadowPass(
			m_pModelCom->Get_MaterialSurface(iMesh),
			presentationProfile,
			CGameInstance::Get().Get_MaterialRenderSettings().bUseSourceMaterials);

		if ((!opaqueShadow && FAILED(
								  CMapAssetRenderUtils::Bind_ShadowMaterial(
									  m_pModelCom,
									  m_pShaderCom,
									  iMesh,
									  presentationProfile,
									  m_fElapsedTime,
									  &m_SourceWind))) ||
			FAILED(
				m_pShaderCom->Begin((opaqueShadow ? OPAQUE_SHADOW_PASS_BASE : STATIC_SHADOW_PASS_BASE) + iCullPass)) ||
			FAILED(m_pModelCom->Render(iMesh)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// 정적 그림자 재사용 조건을 확인한 뒤 유효한 리비전을 반환한다. 거절 시 outRevision을 0으로 유지한다.
// 가상 호출 경로 · CMapAssetObject::Try_GetStaticShadowRevision(MapAssetObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
bool_t CMapAssetObject::Invalidate_StaticShadowSnapshot() const
{
	m_bStaticShadowSnapshotValid = false;
	return false;
}

bool_t CMapAssetObject::Try_GetStaticShadowRevision(uint64_t& outRevision) const
{
	outRevision = 0u;

	// 판단 1. m_fPresentationOpacityMultiplier가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!Is_Rendered() || !m_RenderProfile.castsShadow || !m_pModelCom || !m_pTransformCom ||
		m_pModelCom->Is_Skinned() || !std::isfinite(m_fPresentationOpacityMultiplier) ||
		m_fPresentationOpacityMultiplier != 1.f || !std::isfinite(m_fPresentationVortexStrength) ||
		m_fPresentationVortexStrength > 0.f || !CGameInstance::Get().Get_MaterialRenderSettings().bUseSourceMaterials)
	{
		return Invalidate_StaticShadowSnapshot();
	}

	STATIC_SHADOW_SNAPSHOT current{};
	current.model = m_pModelCom.get();
	current.world = *m_pTransformCom->Get_WorldMatrixPtr();

	for (const auto& row : current.world.m)
	{
		for (const auto component : row)
		{
			if (!std::isfinite(component))
			{
				return Invalidate_StaticShadowSnapshot();
			}
		}
	}

	current.worldCullCenter = m_vWorldCullCenter;
	current.worldCullRadius = m_fWorldCullRadius;
	current.presentationOpacity = m_fPresentationOpacityMultiplier;
	current.visible = Is_Rendered();
	current.mirrored = m_bMirrored;
	current.hasWorldCullBounds = m_bHasWorldCullBounds;

	if (current.hasWorldCullBounds &&
		(!std::isfinite(current.worldCullCenter.x) || !std::isfinite(current.worldCullCenter.y) ||
		 !std::isfinite(current.worldCullCenter.z) || !std::isfinite(current.worldCullRadius)))
	{
		return Invalidate_StaticShadowSnapshot();
	}

	// Reuse the immutable material admission prepared with this model. Keep
	// checking mutable geometry and texture overrides before every cache use.
	if (!m_bStaticShadowMaterialInputs || m_pStaticShadowInputModel != m_pModelCom.get() ||
		m_StaticShadowCasterMeshes.size() != m_pModelCom->Get_NumMeshes())
	{
		return Invalidate_StaticShadowSnapshot();
	}

	current.hasVertexDisplacement = m_bStaticShadowVertexDisplacement;

	for (uint32_t mesh = 0u; mesh < m_StaticShadowCasterMeshes.size(); ++mesh)
	{
		const bool_t morph = m_pModelCom->Has_MorphBaseVertices(mesh);
		current.hasVertexDisplacement |= morph;

		if (m_StaticShadowCasterMeshes[mesh] && (morph || m_pModelCom->Has_MaterialTextureOverrides(mesh)))
		{
			return Invalidate_StaticShadowSnapshot();
		}
	}

	const auto& previous = m_StaticShadowSnapshot;

	if (!m_bStaticShadowSnapshotValid || current.model != previous.model ||
		0 != std::memcmp(&current.world, &previous.world, sizeof(current.world)) ||
		0 != std::memcmp(&current.worldCullCenter, &previous.worldCullCenter, sizeof(current.worldCullCenter)) ||
		0 != std::memcmp(&current.worldCullRadius, &previous.worldCullRadius, sizeof(current.worldCullRadius)) ||
		0 != std::memcmp(
				 &current.presentationOpacity,
				 &previous.presentationOpacity,
				 sizeof(current.presentationOpacity)) ||
		current.visible != previous.visible || current.mirrored != previous.mirrored ||
		current.hasWorldCullBounds != previous.hasWorldCullBounds ||
		current.hasVertexDisplacement != previous.hasVertexDisplacement)
	{
		// Never recycle a published revision into an older cached key.
		if (m_iStaticShadowRevision == (numeric_limits<uint64_t>::max)())
		{
			return Invalidate_StaticShadowSnapshot();
		}

		m_StaticShadowSnapshot = current;
		++m_iStaticShadowRevision;
		m_bStaticShadowSnapshotValid = true;
	}

	outRevision = m_iStaticShadowRevision;

	return true;
}
// 반환할 profile의 renderMode에 MAP_ASSET_RENDER_MODE::DEFERRED를 기록한다. cullMode에는 MAP_ASSET_CULL_MODE::CULL_BACK를 대응시킨다.
MAP_ASSET_RENDER_PROFILE CMapAssetObject::Get_MaterialRenderProfile(uint32_t meshIndex) const
{
	auto profile = Get_EffectiveRenderProfile();
	const auto* surface = m_pModelCom->Get_MaterialSurface(meshIndex);

	// 판단 1. surface의 멤버 renderMode에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!surface || m_fPresentationVortexStrength > 0.f)
	{
		return profile;
	}

	switch (surface->renderMode)
	{
	case Engine::MODEL_SURFACE_RENDER_MODE::INHERIT:
		break;
	case Engine::MODEL_SURFACE_RENDER_MODE::DEFERRED:
		profile.renderMode = MAP_ASSET_RENDER_MODE::DEFERRED;
		break;
	case Engine::MODEL_SURFACE_RENDER_MODE::TRANSLUCENT:
		profile.renderMode = MAP_ASSET_RENDER_MODE::TRANSLUCENT;
		break;
	case Engine::MODEL_SURFACE_RENDER_MODE::BACKGROUND:
		profile.renderMode = MAP_ASSET_RENDER_MODE::BACKGROUND;
		break;
	case Engine::MODEL_SURFACE_RENDER_MODE::ADDITIVE:
		profile.renderMode = MAP_ASSET_RENDER_MODE::ADDITIVE;
		break;
	case Engine::MODEL_SURFACE_RENDER_MODE::WATER:
		profile.renderMode = MAP_ASSET_RENDER_MODE::WATER;
		break;
	}

	switch (surface->cullMode)
	{
	case Engine::MODEL_SURFACE_CULL_MODE::INHERIT:
		break;
	case Engine::MODEL_SURFACE_CULL_MODE::CULL_BACK:
		profile.cullMode = MAP_ASSET_CULL_MODE::CULL_BACK;
		break;
	case Engine::MODEL_SURFACE_CULL_MODE::CULL_FRONT:
		profile.cullMode = MAP_ASSET_CULL_MODE::CULL_FRONT;
		break;
	case Engine::MODEL_SURFACE_CULL_MODE::TWO_SIDED:
		profile.cullMode = MAP_ASSET_CULL_MODE::TWO_SIDED;
		break;
	}

	profile.castsShadow = profile.castsShadow && surface->castsShadow;

	return profile;
}
// 배치 변환과 카메라를 연결한 뒤 이번 연출의 셰이더 값을 적용한다.
HRESULT CMapAssetObject::Bind_ShaderResources(const MAP_CAMERA_CULL_SNAPSHOT* cameraSnapshot)
{
	// 이동 성분을 제외한 월드 행렬의 역전치로 비균일 배율에서도 표면 법선의 방향을 구한다.
	matrix_t world = XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr());
	world.r[3] = XMVectorSet(0.f, 0.f, 0.f, 1.f);

	const matrix_t inverseTranspose = XMMatrixTranspose(XMMatrixInverse(nullptr, world));
	float4x4_t storedInverseTranspose{};

	XMStoreFloat4x4(&storedInverseTranspose, inverseTranspose);

	if (FAILED(m_pTransformCom->Bind_ShaderResource(m_pShaderCom, "g_WorldMatrix")) ||
		FAILED(m_pShaderCom->Bind_Matrix("g_WorldInvTransposeMatrix", &storedInverseTranspose)))
	{
		return E_FAIL;
	}

	// 판단 1. 가시성을 판정한 카메라가 있으면 같은 행렬로 그린다.
	// 스냅샷이 없는 직접 호출에서는 현재 뷰와 투영 행렬을 차례로 읽는다.
	if (cameraSnapshot)
	{
		if (FAILED(CMapAssetRenderUtils::Bind_CameraCullSnapshot(m_pShaderCom, *cameraSnapshot)))
		{
			return E_FAIL;
		}
	}
	else if (
		FAILED(CGameInstance::Get().Bind_Transform(m_pShaderCom, "g_ViewMatrix", D3DTS::VIEW)) ||
		FAILED(CGameInstance::Get().Bind_Transform(m_pShaderCom, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	if (FAILED(Bind_PresentationVortexShaderResources(m_ePresentationVortexProfile, m_fPresentationVortexStrength)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 셰이더의 "g_WorldMatrix" 슬롯을 현재 그리기 입력으로 바인딩한다.
HRESULT CMapAssetObject::Bind_ShadowShaderResources()
{
	if (FAILED(m_pTransformCom->Bind_ShaderResource(m_pShaderCom, "g_WorldMatrix")) ||
		FAILED(CGameInstance::Get().Bind_ShadowLight_ShaderResource(m_pShaderCom, "g_ViewMatrix", D3DTS::VIEW)) ||
		FAILED(CGameInstance::Get().Bind_ShadowLight_ShaderResource(m_pShaderCom, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 호출 위치 · CMapAssetObject::Bind_ShaderResources
// m_pShaderCom가 유효해야 FAILED의 결과를 돌려준다. 조건이 맞지 않으면 E_FAIL를 반환한다.
HRESULT CMapAssetObject::Bind_PresentationVortexShaderResources(
	const PRESENTATION_VORTEX_PROFILE profile, const f32_t strength)
{
	// 판단 1. m_pShaderCom의 멤버 Bind_RawValue에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pShaderCom)
	{
		return E_FAIL;
	}

	const bool_t validProfile =
		PRESENTATION_VORTEX_PROFILE::NONE == profile || PRESENTATION_VORTEX_PROFILE::DARK_APERTURE == profile ||
		PRESENTATION_VORTEX_PROFILE::RED_RING == profile || PRESENTATION_VORTEX_PROFILE::RED_CLOUD_DISC == profile;
	const PRESENTATION_VORTEX_PROFILE boundedProfile =
		validProfile && std::isfinite(strength) && strength > 0.f ? profile : PRESENTATION_VORTEX_PROFILE::NONE;
	const f32_t boundedStrength =
		PRESENTATION_VORTEX_PROFILE::NONE == boundedProfile ? 0.f : (std::clamp)(strength, 0.f, 1.f);
	const uint32_t rawProfile = static_cast<uint32_t>(boundedProfile);

	/* Strength is written first. Even if the profile write fails, resetting
	   strength to zero disables both procedural shader branches. */
	const HRESULT strengthResult =
		m_pShaderCom->Bind_RawValue("g_PresentationVortexStrength", &boundedStrength, sizeof(boundedStrength));
	const HRESULT profileResult =
		m_pShaderCom->Bind_RawValue("g_PresentationVortexProfile", &rawProfile, sizeof(rawProfile));

	return FAILED(strengthResult) || FAILED(profileResult) ? E_FAIL : S_OK;
}

HRESULT CMapAssetObject::Reset_PresentationVortexShaderResources()
{
	return Bind_PresentationVortexShaderResources(PRESENTATION_VORTEX_PROFILE::NONE, 0.f);
}

// 호출 위치 · CMapAssetObject::Render_Group
// 셰이더의 "g_HasDetailNormalTexture", "g_HasReflectionTexture" 슬롯을 현재 그리기 입력으로 바인딩한다. hasDetailNormalTexture는 "g_HasDetailNormalTexture"에 전달한다.
static void Record_WaterBindingResult(HRESULT& firstFailure, const HRESULT result)
{
	// 판단 1. 모든 슬롯의 초기화를 시도하되 이전 실패가 뒤의 성공에 묻히지 않게 한다.
	if (FAILED(result) && SUCCEEDED(firstFailure))
	{
		firstFailure = result;
	}
}

HRESULT CMapAssetObject::Bind_WaterShaderResources(const bool_t bEnabled)
{
	// 판단 1. m_pShaderCom의 멤버 Bind_RawValue에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pShaderCom)
	{
		return E_FAIL;
	}

	/* Disabled is the identity water: no fresnel, no distortion, no reflection
	   and a flat normal, so the water passes cannot tint or bend anything if
	   they are ever reached without a row. */
	const MAP_ASSET_WATER_PROFILE identity{};
	const MAP_ASSET_WATER_PROFILE& profile = bEnabled ? m_WaterProfile : identity;

	/* The auxiliary textures are declared by the water document but the
	   runtime does not own an SRV for them yet, so both flags stay zero and
	   the shader falls back to the model's own diffuse and normal. */
	constexpr uint32_t hasDetailNormalTexture = 0u;
	constexpr uint32_t hasReflectionTexture = 0u;
	const f32_t elapsedTime = bEnabled ? m_fElapsedTime : 0.f;

	// CMapAssetObject::Bind_WaterShaderResources의 scalars에서 pName, value를 함께 보관한다.
	struct WATER_SCALAR_BINDING final
	{
		const char_t* pName;
		f32_t value;
	};
	const WATER_SCALAR_BINDING scalars[]{
		{"g_WaterOpacity", profile.opacity},
		{"g_WaterOpacityPower", profile.opacityPower},
		{"g_WaterFresnelIntensity", profile.fresnelIntensity},
		{"g_WaterFresnelPower", profile.fresnelPower},
		{"g_WaterScreenDistortionIntensity", profile.screenDistortionIntensity},
		{"g_WaterNormalIntensity", profile.normalIntensity},
		{"g_WaterDetailNormalIntensity", profile.detailNormalIntensity},
		{"g_WaterReflectionIntensity", profile.reflectionIntensity},
		{"g_WaterDiffuseTiling", profile.diffuseTiling},
		{"g_ElapsedTime", elapsedTime},
	};
	// CMapAssetObject::Bind_WaterShaderResources의 vectors에서 pName, pValue를 함께 보관한다.
	struct WATER_VECTOR_BINDING final
	{
		const char_t* pName;
		const float4_t* pValue;
	};
	const WATER_VECTOR_BINDING vectors[]{
		{"g_WaterDiffuseColor", &profile.diffuseColor},
		{"g_WaterReflectionColor", &profile.reflectionColor},
		{"g_WaterNormalTilingPanning", &profile.normalTilingPanning},
		{"g_WaterDetailNormalTilingPanning", &profile.detailNormalTilingPanning},
		{"g_WaterReflectionTilingPanning", &profile.reflectionTilingPanning},
	};

	HRESULT firstFailure = S_OK;

	for (const WATER_SCALAR_BINDING& binding : scalars)
	{
		Record_WaterBindingResult(
			firstFailure,
			m_pShaderCom->Bind_RawValue(binding.pName, &binding.value, sizeof(binding.value)));
	}

	for (const WATER_VECTOR_BINDING& binding : vectors)
	{
		Record_WaterBindingResult(
			firstFailure,
			m_pShaderCom->Bind_RawValue(binding.pName, binding.pValue, sizeof(*binding.pValue)));
	}

	Record_WaterBindingResult(
		firstFailure,
		m_pShaderCom
			->Bind_RawValue("g_HasDetailNormalTexture", &hasDetailNormalTexture, sizeof(hasDetailNormalTexture)));
	Record_WaterBindingResult(
		firstFailure,
		m_pShaderCom->Bind_RawValue("g_HasReflectionTexture", &hasReflectionTexture, sizeof(hasReflectionTexture)));

	if (bEnabled)
	{
		Record_WaterBindingResult(firstFailure, CGameInstance::Get().Bind_CamPosition(m_pShaderCom, "g_vCamPosition"));
	}

	return firstFailure;
}
// false 값을 m_bStaticShadowMaterialInputs에 기록한다. m_pModelCom의 get 결과를 m_pStaticShadowInputModel에 기록한다.
void CMapAssetObject::Ready_StaticShadowInputs()
{
	m_pStaticShadowInputModel = m_pModelCom.get();
	m_StaticShadowCasterMeshes.assign(m_pModelCom->Get_NumMeshes(), 0u);
	m_bStaticShadowMaterialInputs = false;
	m_bStaticShadowVertexDisplacement = false;
	bool_t hasCaster = false;
	bool_t valid = true;

	for (uint32_t mesh = 0u; mesh < m_pModelCom->Get_NumMeshes(); ++mesh)
	{
		const auto* surface = m_pModelCom->Get_MaterialSurface(mesh);

		m_bStaticShadowVertexDisplacement |= surface &&
											 surface->family == Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER &&
											 surface->sourceCharacter.program == 43u;

		const auto profile = Get_MaterialRenderProfile(mesh);

		// 판단 1. Select_Pass 호출에 필요한 profile의 조건을 먼저 확인한다. profile.renderMode !=
		// MAP_ASSET_RENDER_MODE::DEFERRED || !profile.castsShadow인 경우에는 다음 항목으로 넘어간다.
		if (profile.renderMode != MAP_ASSET_RENDER_MODE::DEFERRED || !profile.castsShadow)
		{
			continue;
		}

		m_StaticShadowCasterMeshes[mesh] = 1u;
		hasCaster = true;
		valid &= CMapAssetRenderUtils::Uses_StaticShadowInputs(surface, profile, true) &&
				 CMapAssetRenderUtils::Select_Pass(profile, false) <= 2u &&
				 CMapAssetRenderUtils::Select_Pass(profile, true) <= 2u;
	}

	m_bStaticShadowMaterialInputs = valid && hasCaster;
}
// 반환할 profile의 renderMode에 MAP_ASSET_RENDER_MODE::TRANSLUCENT를 기록한다.
MAP_ASSET_RENDER_PROFILE CMapAssetObject::Get_EffectiveRenderProfile() const
{
	MAP_ASSET_RENDER_PROFILE profile = m_RenderProfile;

	// 판단 1. m_fPresentationVortexStrength가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(m_fPresentationVortexStrength) || m_fPresentationVortexStrength <= 0.f)
	{
		return profile;
	}

	if (PRESENTATION_VORTEX_PROFILE::DARK_APERTURE == m_ePresentationVortexProfile)
	{
		/* Additive blending cannot remove light. The aperture uses the same
		   authored texture/opacity but must alpha-blend a dark procedural color. */
		profile.renderMode = MAP_ASSET_RENDER_MODE::TRANSLUCENT;
	}
	else if (PRESENTATION_VORTEX_PROFILE::RED_RING == m_ePresentationVortexProfile)
	{
		profile.renderMode = MAP_ASSET_RENDER_MODE::ADDITIVE;
	}
	else if (PRESENTATION_VORTEX_PROFILE::RED_CLOUD_DISC == m_ePresentationVortexProfile)
	{
		/* The cloud discs must retain their dark burgundy body. Additive blending
		   would turn the source texture into the bright blue/red square that this
		   presentation profile is specifically meant to suppress. */
		profile.renderMode = MAP_ASSET_RENDER_MODE::TRANSLUCENT;
	}

	return profile;
}

NS_END
