#include "MapAssetObject.h"
#include "CardMazeVisualPolicy.h"
#include "GameInstance.h"
#include "Engine_RenderTypes.h"
#include "Profiler.h"
#include "MapAssetRenderUtils.h"
#include "Model.h"

// 모델의 로컬 경계를 월드로 옮겨 카메라 컬링과 광선 검사에 사용한다.
NS_BEGIN(Client)

// 가상 호출 경로 · CMapAssetObject::Try_GetFinalCameraSpatialBounds(MapAssetObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
bool_t CMapAssetObject::Try_GetFinalCameraSpatialBounds(FINAL_CAMERA_SPATIAL_BOUNDS& bounds) const
{
	bounds = {};

	if (!m_bStaticSceneOptimizations || !m_bHasWorldCullBounds || m_FrustumCulling.bypass ||
		m_FrustumCulling.diagnostics || m_SceneVisibilityKind == MAP_SCENE_VISIBILITY_KIND::DEFORMING ||
		m_SceneVisibilityKind == MAP_SCENE_VISIBILITY_KIND::ORDERED_SURFACE ||
		m_RenderProfile.renderMode == MAP_ASSET_RENDER_MODE::BACKGROUND)
	{
		return false;
	}

	float margin = (std::max)(0.f, m_FrustumCulling.baseMargin);

	if (m_fWorldCullRadius >= m_FrustumCulling.largeObjectRadiusThreshold)
	{
		margin += (std::max)(m_FrustumCulling.largeObjectAbsoluteMargin,
							 m_fWorldCullRadius * m_FrustumCulling.largeObjectRelativeMargin);
	}

	bounds.Center = m_vWorldCullCenter;
	bounds.Radius = std::nextafter(m_fWorldCullRadius + margin, INFINITY);
	bounds.RejectGraceFrames = (std::max)(m_FrustumCulling.rejectHysteresisFrames, m_FrustumState.rejectGraceFrames);
	// 판단 1. Layer가 색상 후보를 제외해도 별도 light volume의 shadow 제출은 유지한다.
	bounds.ShadowCaster = m_RenderProfile.castsShadow;

	if (!bounds.ShadowCaster)
	{
		for (uint8_t castsShadow : m_StaticShadowCasterMeshes)
		{
			if (castsShadow != 0u)
			{
				bounds.ShadowCaster = true;
				break;
			}
		}
	}

	return std::isfinite(bounds.Radius) && bounds.Radius > 0.f;
}
// 직접 호출 · CMapAssetManager::Try_PickMovementSurface(MapAssetManager_Picking.cpp)
// CMapAssetRenderUtils::Select_Pass에 profile, m_bMirrored를 인자로 전달한다.
bool_t CMapAssetObject::Try_PickMovementSurface(
	const float3_t& rayOrigin, const float3_t& rayDirection, const f32_t maxDistance, f32_t& outDistance) const
{
	// 판단 1. m_pModelCom의 멤버 Get_NumMeshes에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Is_Rendered() || m_fPresentationOpacityMultiplier <= 0.f || !m_pModelCom || !m_pTransformCom ||
		!m_bHasWorldCullBounds)
	{
		return false;
	}

	// The existing conservative sphere encloses the transformed local bounds;
	// its enclosing AABB is a cheap, allocation-free world broadphase.
	const BoundingBox bounds(m_vWorldCullCenter, float3_t(m_fWorldCullRadius, m_fWorldCullRadius, m_fWorldCullRadius));
	f32_t boundDistance = 0.f;

	if (!bounds.Intersects(XMLoadFloat3(&rayOrigin), XMLoadFloat3(&rayDirection), boundDistance) ||
		boundDistance > maxDistance)
	{
		return false;
	}

	const bool_t floorReceiver = IsCardMazeFloorReceiver(m_iPlacementId, m_AssetId);
	const float4x4_t& world = *m_pTransformCom->Get_WorldMatrixPtr();
	f32_t nearest = maxDistance;
	bool_t hit = false;

	for (uint32_t mesh = 0u; mesh < m_pModelCom->Get_NumMeshes(); ++mesh)
	{
		const auto profile = Get_MaterialRenderProfile(mesh);
		const auto* surface = m_pModelCom->Get_MaterialSurface(mesh);

		// CPU movement uses static topology, including masked floor materials.
		// Alpha-tested pixel holes and rendered LOD are intentionally not sampled.
		// Foliage/wind artwork is not ground; the card-maze floor is an explicit receiver.
		if ((!floorReceiver && profile.renderMode != MAP_ASSET_RENDER_MODE::DEFERRED) || profile.opacity <= 0.f ||
			m_pModelCom->Has_MorphBaseVertices(mesh) ||
			(surface && (surface->family == Engine::MODEL_SURFACE_FAMILY::SOURCE_FOLIAGE_MASKED ||
						 surface->family == Engine::MODEL_SURFACE_FAMILY::SOURCE_GRASS_MASKED ||
						 (surface->family == Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER &&
						  surface->sourceCharacter.program == 43u))))
		{
			continue;
		}

		const uint32_t cull = CMapAssetRenderUtils::Select_Pass(profile, m_bMirrored) % 3u;
		const auto cullMode = cull == 0u   ? CModel::PICK_CULL_MODE::BACK
							  : cull == 1u ? CModel::PICK_CULL_MODE::FRONT
										   : CModel::PICK_CULL_MODE::NONE;
		f32_t distance = nearest;

		if (m_pModelCom->Try_PickStaticSurface(mesh, world, rayOrigin, rayDirection, nearest, cullMode, distance) &&
			distance < nearest)
		{
			nearest = distance;
			hit = true;
		}
	}

	if (hit)
	{
		outDistance = nearest;
	}

	return hit;
}
// 화면에 보이는 맵 객체의 표면에 광선을 검사해 가장 가까운 메시와 재질 정보를 반환한다. 투명도가 0이면 제외한다.
#ifdef _DEBUG
bool_t CMapAssetObject::Try_PickInspectionSurface(
	const float3_t& rayOrigin,
	const float3_t& rayDirection,
	const f32_t maxDistance,
	f32_t& outDistance,
	uint32_t& outMeshIndex,
	string& outMaterialName) const
{
	// 판단 1. m_pModelCom의 멤버 Get_NumMeshes에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Is_Rendered() || m_fPresentationOpacityMultiplier <= 0.f || !m_pModelCom || !m_pTransformCom ||
		!m_bHasWorldCullBounds)
	{
		return false;
	}

	const BoundingBox bounds(m_vWorldCullCenter, float3_t(m_fWorldCullRadius, m_fWorldCullRadius, m_fWorldCullRadius));
	f32_t boundDistance = 0.f;

	if (!bounds.Intersects(XMLoadFloat3(&rayOrigin), XMLoadFloat3(&rayDirection), boundDistance) ||
		boundDistance > maxDistance)
	{
		return false;
	}

	const auto& world = *m_pTransformCom->Get_WorldMatrixPtr();
	f32_t nearest = maxDistance;
	uint32_t nearestMesh = 0u;
	bool_t hit = false;

	for (uint32_t mesh = 0u; mesh < m_pModelCom->Get_NumMeshes(); ++mesh)
	{
		const auto profile = Get_MaterialRenderProfile(mesh);

		if (profile.opacity <= 0.f)
		{
			continue;
		}

		const uint32_t cull = CMapAssetRenderUtils::Select_Pass(profile, m_bMirrored) % 3u;
		const auto mode = cull == 0u   ? CModel::PICK_CULL_MODE::BACK
						  : cull == 1u ? CModel::PICK_CULL_MODE::FRONT
									   : CModel::PICK_CULL_MODE::NONE;
		f32_t distance = nearest;

		if (m_pModelCom->Try_PickStaticSurface(mesh, world, rayOrigin, rayDirection, nearest, mode, distance) &&
			distance < nearest)
		{
			nearest = distance;
			nearestMesh = mesh;
			hit = true;
		}
	}

	if (!hit)
	{
		return false;
	}

	outDistance = nearest;
	outMeshIndex = nearestMesh;
	outMaterialName = m_pModelCom->Get_MaterialName(nearestMesh);

	return true;
}
#endif
// 호출 위치 · CMapAssetObject::Submit_FinalCamera
bool_t CMapAssetObject::Should_CullCamera(const MAP_CAMERA_CULL_SNAPSHOT& snapshot)
{
	if (!m_bHasWorldCullBounds)
	{
		return false;
	}

	auto& game = CGameInstance::Get();

	const auto settings = game.Get_MapVisibilitySettings();
	const auto viewport = game.Get_ViewportSize();
	const bool distanceEnabled = m_bBernVisibility && settings.DistanceEnabled && !m_FrustumCulling.bypass &&
								 !m_FrustumCulling.diagnostics &&
								 !CMapAssetRenderUtils::Is_SurfaceBindingCollectionActive();

	// 판단 1. m_bHasWorldCullBounds 조건이 꺼진 경우 false를 반환한다. true 값을 m_bFinalCameraCullPrepared에 기록한다. settings.Revision 값을 m_iDistanceSettingsRevision에 대응시켜 기록한다.
	if ((m_bCameraCullCached || m_bFinalCameraCullPrepared) && m_iCameraCullRevision == snapshot.revision &&
		m_iDistanceSettingsRevision == settings.Revision && m_bDistanceWasEnabled == distanceEnabled &&
		m_CullViewport.x == viewport.x && m_CullViewport.y == viewport.y)
	{
		return !m_bCameraCullShouldRender;
	}

	MAP_FRUSTUM_CULL_DECISION decision{};

	if (!CMapAssetRenderUtils::Evaluate_FrustumVisibility(
			m_FrustumCulling,
			snapshot,
			m_AssetId,
			m_AssetGroupId,
			m_iPlacementId,
			m_vWorldCullCenter,
			m_fWorldCullRadius,
			m_FrustumState,
			decision))
	{
		m_bCameraCullCached = m_bFinalCameraCullPrepared = false;
		return false;
	}

	bool hidden = false;
	float limit = 0.f, pixels = 0.f;
	const auto* position = game.Get_CamPosition();

	if (decision.shouldRender && distanceEnabled && position &&
		CMapAssetRenderUtils::Get_SceneDistancePolicy(
			m_SceneVisibilityKind,
			m_fWorldCullRadius,
			settings,
			limit,
			pixels))
	{
		hidden = CMapAssetRenderUtils::Is_SceneDistanceHidden(
			m_vWorldCullCenter,
			m_fWorldCullRadius,
			*position,
			snapshot,
			viewport,
			limit,
			pixels,
			decision.margin,
			m_bDistanceHidden && m_iDistanceSettingsRevision == settings.Revision);

		if (auto* profiler = game.Get_Profiler())
		{
			profiler->Add_Counter(Engine::EProfilerCounter::MapDistanceTestedInstances);

			if (hidden)
			{
				profiler->Add_Counter(Engine::EProfilerCounter::MapDistanceRejectedInstances);
			}
		}
	}

	m_bDistanceHidden = hidden;
	m_iDistanceSettingsRevision = settings.Revision;
	m_bDistanceWasEnabled = distanceEnabled;
	m_CullViewport = viewport;
	m_iCameraCullRevision = snapshot.revision;
	m_bCameraCullShouldRender = decision.shouldRender && !hidden;
	m_bFinalCameraCullPrepared = true;
	m_bCameraCullCached = decision.wouldBeVisible || !decision.shouldRender || m_FrustumCulling.bypass;

	return !m_bCameraCullShouldRender;
}

void CMapAssetObject::Ready_CullBounds()
{
	m_bHasLocalCullBounds = false;
	m_bHasWorldCullBounds = false;
	m_vLocalCullCenter = {};
	m_fLocalCullRadius = 0.f;
	m_vWorldCullCenter = {};
	m_fWorldCullRadius = 0.f;

	if (nullptr == m_pModelCom || !m_pModelCom->Has_LocalBounds())
	{
		return;
	}

	const float3_t& minimum = m_pModelCom->Get_LocalBoundsMin();
	const float3_t& maximum = m_pModelCom->Get_LocalBoundsMax();

	// 판단 1. 예외처리 <- 근데 무슨 경우?
	if (!std::isfinite(minimum.x) || !std::isfinite(minimum.y) || !std::isfinite(minimum.z) ||
		!std::isfinite(maximum.x) || !std::isfinite(maximum.y) || !std::isfinite(maximum.z) || maximum.x < minimum.x ||
		maximum.y < minimum.y || maximum.z < minimum.z)
	{
		return;
	}

	m_vLocalCullCenter =
		float3_t((minimum.x + maximum.x) * 0.5f, (minimum.y + maximum.y) * 0.5f, (minimum.z + maximum.z) * 0.5f);

	const f32_t extentX = (maximum.x - minimum.x) * 0.5f;
	const f32_t extentY = (maximum.y - minimum.y) * 0.5f;
	const f32_t extentZ = (maximum.z - minimum.z) * 0.5f;

	const f32_t radius = std::sqrt(extentX * extentX + extentY * extentY + extentZ * extentZ);

	if (!std::isfinite(radius))
	{
		return;
	}

	//점이나 얇은 mesh가 쉽게 잘리지 않도록 최소 반지름
	m_fLocalCullRadius = radius > 0.05f ? radius : 0.05f;

	m_bHasLocalCullBounds = true;
}

void CMapAssetObject::Update_WorldCullBounds()
{
	Invalidate_FinalCameraSpatialBounds();
	m_bDistanceHidden = false;
	m_bHasWorldCullBounds = false;

	if (!m_bHasLocalCullBounds || nullptr == m_pTransformCom)
	{
		return;
	}

	const matrix_t world = XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr());

	const vector_t worldCenter = XMVector3TransformCoord(XMLoadFloat3(&m_vLocalCullCenter), world);

	float3_t storedWorldCenter{};

	XMStoreFloat3(&storedWorldCenter, worldCenter);

	//vector의 길이 가지고 오기. row 0 1 2의 x y z의 길이 구하기
	const f32_t scaleX = XMVectorGetX(XMVector3Length(world.r[0]));
	const f32_t scaleY = XMVectorGetX(XMVector3Length(world.r[1]));
	const f32_t scaleZ = XMVectorGetX(XMVector3Length(world.r[2]));

	//가장 큰 스케일 기준으로 컬링
	f32_t maximumScale = scaleX;

	// 판단 1. 비균일 확대가 적용되면 한 축의 배율만으로 월드 경계구를 만들 수 없다. 축별 배율 중 큰 값을 사용해 모델 일부가 잘못 잘리지 않게 한다.
	if (scaleY > maximumScale)
	{
		maximumScale = scaleY;
	}

	if (scaleZ > maximumScale)
	{
		maximumScale = scaleZ;
	}

	//worldRadius scale 보정
	const f32_t worldRadius = m_fLocalCullRadius * maximumScale * 1.02f + 0.05f;

	if (!std::isfinite(storedWorldCenter.x) || !std::isfinite(storedWorldCenter.y) ||
		!std::isfinite(storedWorldCenter.z) || !std::isfinite(worldRadius) || maximumScale < 0.000001f)
	{
		return;
	}

	m_vWorldCullCenter = storedWorldCenter;
	m_fWorldCullRadius = worldRadius;
	m_bHasWorldCullBounds = true;
}

// 축별 배율로 스케일 행렬을 만든다. 계산 입력은 signedScale.x, signedScale.y, signedScale.z이다.
float3_t CMapAssetObject::Compute_WorldOrigin(
	const float3_t& placementPosition, const float4_t& rotationQuaternion, const float3_t& signedScale) const
{
	float3_t worldOrigin = placementPosition;

	if (m_bApplyBottomCenter && m_pModelCom->Has_LocalBounds())
	{
		const float3_t& minimum = m_pModelCom->Get_LocalBoundsMin();
		const float3_t& maximum = m_pModelCom->Get_LocalBoundsMax();
		const vector_t localAnchor =
			XMVectorSet((minimum.x + maximum.x) * 0.5f, minimum.y, (minimum.z + maximum.z) * 0.5f, 1.f);
		const matrix_t transform = XMMatrixScaling(signedScale.x, signedScale.y, signedScale.z) *
								   XMMatrixRotationQuaternion(XMQuaternionNormalize(XMLoadFloat4(&rotationQuaternion)));
		float3_t anchorOffset{};

		XMStoreFloat3(&anchorOffset, XMVector3TransformCoord(localAnchor, transform));
		worldOrigin.x -= anchorOffset.x;
		worldOrigin.y -= anchorOffset.y;
		worldOrigin.z -= anchorOffset.z;
	}

	return worldOrigin;
}

NS_END
