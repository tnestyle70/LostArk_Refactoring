#include "DeployPropObject.h"
#include "DeferredMaterialRenderUtils.h"
#include "MapAssetRenderUtils.h"
#include "GameInstance.h"
#include "Model.h"
#include "MeshLod.h"
#include "Engine_RenderTypes.h"
#include "Shader.h"
#include "Profiler.h"
#include <cfloat>
#include <cstring>

// 호출 위치 · Resolve_LogicalAnimationIndex
// pStoredName가 null인 경우 또는 logicalName가 비어 있는 경우 false를 반환한다.
static bool_t Matches_LogicalAnimationName(const char_t* pStoredName, string_view logicalName)
{
	// 판단 1. Resolve_LogicalAnimationIndex에서 이 반환값을 받으면 현재 항목을 건너뛴다.
	if (nullptr == pStoredName || logicalName.empty())
	{
		return false;
	}

	const string_view storedName(pStoredName);

	if (storedName == logicalName)
	{
		return true;
	}

	if (storedName.size() <= logicalName.size())
	{
		return false;
	}

	const size_t suffixOffset = storedName.size() - logicalName.size();

	if (0 != storedName.compare(suffixOffset, logicalName.size(), logicalName))
	{
		return false;
	}

	const char_t separator = storedName[suffixOffset - 1];

	return '_' == separator || '.' == separator || '|' == separator || ' ' == separator;
}

// 대표 호출 위치 · CDeployPropObject::Initialize (logicalName에 m_AnimationRoles.intactClip 전달)
// pModel->Get_AnimationName에 index를 인자로 전달한다.
static uint32_t Resolve_LogicalAnimationIndex(const shared_ptr<CModel>& pModel, string_view logicalName)
{
	// 판단 1. pModel의 멤버 Get_NumAnimations에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		return UINT32_MAX;
	}

	const uint32_t animationCount = pModel->Get_NumAnimations();
	uint32_t exactIndex = UINT32_MAX;

	for (uint32_t index = 0u; index < animationCount; ++index)
	{
		const char_t* storedName = pModel->Get_AnimationName(index);

		if (nullptr == storedName || logicalName != storedName)
		{
			continue;
		}

		if (UINT32_MAX != exactIndex)
		{
			return UINT32_MAX;
		}

		exactIndex = index;
	}

	/* A lever legitimately carries both `off` and `go_off`. The exact role
	   always wins; suffix matching exists only for legacy qualified names. */
	if (UINT32_MAX != exactIndex)
	{
		return exactIndex;
	}

	uint32_t resolvedIndex = animationCount;

	for (uint32_t index = 0; index < animationCount; ++index)
	{
		if (!Matches_LogicalAnimationName(pModel->Get_AnimationName(index), logicalName))
		{
			continue;
		}

		if (resolvedIndex != animationCount)
		{
			return UINT32_MAX;
		}

		resolvedIndex = index;
	}

	return resolvedIndex == animationCount ? UINT32_MAX : resolvedIndex;
}

// 호출 위치 · CDeployPropObject::Sample_AnimationAuthoringPreview (반환값을 animationIndex에 저장)
// pModel->Get_AnimationName에 index를 인자로 전달한다.
static uint32_t Resolve_ExactAnimationIndex(const shared_ptr<CModel>& pModel, const string& exactName)
{
	// 판단 1. pModel의 멤버 Get_NumAnimations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pModel || exactName.empty())
	{
		return UINT32_MAX;
	}

	uint32_t resolvedIndex = UINT32_MAX;

	// 판단 2. 조건을 만족한 시점의 반환값은 UINT32_MAX이다. 끝까지 순회한 뒤의 반환값은 resolvedIndex이다.
	for (uint32_t index = 0u; index < pModel->Get_NumAnimations(); ++index)
	{
		const char_t* storedName = pModel->Get_AnimationName(index);

		if (nullptr == storedName || exactName != storedName)
		{
			continue;
		}

		if (UINT32_MAX != resolvedIndex)
		{
			return UINT32_MAX;
		}

		resolvedIndex = index;
	}

	return resolvedIndex;
}

// 대표 호출 위치 · CDeployPropObject::Set_State (logicalName에 m_AnimationRoles.intactClip 전달)
// logicalName가 비어 있는 경우 true를 반환한다. 입력 pModel와 logicalName를 Resolve_LogicalAnimationIndex에 전달한다.
static bool_t Apply_LogicalAnimation(const shared_ptr<CModel>& pModel, string_view logicalName)
{
	if (logicalName.empty())
	{
		return true;
	}

	const uint32_t resolvedIndex = Resolve_LogicalAnimationIndex(pModel, logicalName);

	// 판단 1. Set_Animation 호출에 필요한 resolvedIndex의 조건을 먼저 확인한다. UINT32_MAX == resolvedIndex인 경우에는 false를
	// 반환한다.
	if (UINT32_MAX == resolvedIndex)
	{
		return false;
	}

	pModel->Set_Animation(resolvedIndex, false);
	pModel->Skip_Blend();

	if (!pModel->Set_AnimTrackPosition(resolvedIndex, 0.f))
	{
		return false;
	}

	pModel->Play_Animation(0.f);

	return true;
}

// 호출 위치 · CDeployPropObject::Apply_SurfacePresentation
// packet.fEmissiveIntensity, packet.vEmissiveColor.x, packet.vEmissiveColor.y, packet.vEmissiveColor.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t Is_FiniteSurfacePresentation(const Client::DEPLOY_SURFACE_PRESENTATION_PACKET& packet)
{
	const f32_t rotationLengthSquared = packet.vRootRotationOffset.x * packet.vRootRotationOffset.x +
										packet.vRootRotationOffset.y * packet.vRootRotationOffset.y +
										packet.vRootRotationOffset.z * packet.vRootRotationOffset.z +
										packet.vRootRotationOffset.w * packet.vRootRotationOffset.w;

	return std::isfinite(packet.fEmissiveIntensity) && packet.fEmissiveIntensity >= 0.f &&
		   packet.fEmissiveIntensity <= 1000.f && std::isfinite(packet.vEmissiveColor.x) &&
		   std::isfinite(packet.vEmissiveColor.y) && std::isfinite(packet.vEmissiveColor.z) &&
		   std::isfinite(packet.vEmissiveColor.w) && packet.vEmissiveColor.x >= 0.f && packet.vEmissiveColor.y >= 0.f &&
		   packet.vEmissiveColor.z >= 0.f && packet.vEmissiveColor.w >= 0.f &&
		   std::isfinite(packet.fEmissiveMaskPower) && packet.fEmissiveMaskPower >= 0.01f &&
		   packet.fEmissiveMaskPower <= 32.f && std::isfinite(packet.fTransitionMultiplier) &&
		   packet.fTransitionMultiplier >= 0.f && packet.fTransitionMultiplier <= 16.f &&
		   std::isfinite(packet.vRootOffset.x) && std::isfinite(packet.vRootOffset.y) &&
		   std::isfinite(packet.vRootOffset.z) && std::abs(packet.vRootOffset.x) <= 1000.f &&
		   std::abs(packet.vRootOffset.y) <= 1000.f && std::abs(packet.vRootOffset.z) <= 1000.f &&
		   std::isfinite(rotationLengthSquared) && rotationLengthSquared > 0.000001f &&
		   std::isfinite(packet.fOpacity) && packet.fOpacity >= 0.f && packet.fOpacity <= 1.f;
}

NS_BEGIN(Client)

void CDeployPropObject::Update(f32_t fTimeDelta)
{
	// 판단 1. 물리·애니메이션 저작 미리보기가 아닐 때 파쇄 상태의 애니메이션 소품에 파쇄 클립이 있으면 프레임 경과만큼 진행한다.
	if (!m_bPhysicsPreviewActive && !m_bAnimationAuthoringPreviewActive && m_State == DEPLOY_PROP_STATE::FRACTURED &&
		m_ModelKind == DEPLOY_PROP_MODEL_KIND::ANIM && !m_AnimationRoles.fracturedClip.empty() &&
		m_pIntactModelCom->Get_NumAnimations() > 0)
	{
		m_pIntactModelCom->Play_Animation(fTimeDelta);
	}
}

// 본체가 사라진 뒤에도 파편의 재생 시간은 남을 수 있다. 둘 다 보이지 않을 때만 등록을 건너뛴다.
void CDeployPropObject::Update_Late(f32_t fTimeDelta)
{
	UNREFERENCED_PARAMETER(fTimeDelta);

	if (!Is_SourceVisible() && !Has_VisibleDebrisPreviewInstance())
	{
		return;
	}

	auto& game = CGameInstance::Get();
	game.Add_RenderObject(RENDERGROUP::NONBLEND, static_pointer_cast<CGameObject>(shared_from_this()));

	if (Should_RenderDeferredEmissiveOverlay())
	{
		game.Add_RenderObject(RENDERGROUP::DEFERRED_OVERLAY, static_pointer_cast<CGameObject>(shared_from_this()));
	}

	if (game.Is_ShadowLightEnabled())
	{
		game.Add_RenderObject(RENDERGROUP::SHADOW, static_pointer_cast<CGameObject>(shared_from_this()));
	}
}

// 저작 도구의 숨김 해제는 소멸 상태만 무시한다. 투명도와 연출, 카메라의 숨김 여부는 그대로 검사한다.
bool_t CDeployPropObject::Is_SourceVisible() const
{
	return (m_State != DEPLOY_PROP_STATE::DESPAWNED || m_bAnimationAuthoringRevealHidden) &&
		   Get_SourcePresentationOpacity() > 0.0001f && !Is_BasePresentationSuppressed() && !m_bCameraPreviewSuppressed;
}

HRESULT CDeployPropObject::Render()
{
	if (Should_CullStaticIntact(false))
	{
		return S_OK;
	}

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Map.Deploy.Render");
	return Render_SourceAndDebris(false);
}

// 직접 호출 · CDeployPropRuntime::Try_PickMovementSurface(DeployPropRuntime.cpp)
// 현재 보이는 배치 소품의 이동 표면과 광선의 교차를 검사한다. 허용 거리 안에서 가장 가까운 교점까지의 거리를 outDistance에 기록한다.
bool_t CDeployPropObject::Try_PickMovementSurface(
	const float3_t& rayOrigin, const float3_t& rayDirection, const f32_t maxDistance, f32_t& outDistance) const
{
	// Keep the source visibility contract in Render; debris has no walkable authority.
	// 판단 1. maxDistance가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if ((m_State == DEPLOY_PROP_STATE::DESPAWNED && !m_bAnimationAuthoringRevealHidden) ||
		Get_SourcePresentationOpacity() <= 0.0001f || Is_BasePresentationSuppressed() || m_bCameraPreviewSuppressed ||
		!m_pTransformCom || !std::isfinite(maxDistance) || maxDistance < 0.f)
	{
		return false;
	}

	const float4x4_t& world = *m_pTransformCom->Get_WorldMatrixPtr();

	if (m_ModelKind == DEPLOY_PROP_MODEL_KIND::ANIM)
	{
		// Paper bridges unfold in bone space: bind-pose geometry/bounds can miss them.
		f32_t distance = maxDistance;

		if (!m_pIntactModelCom || !m_pIntactModelCom->Try_PickCurrentPose(world, rayOrigin, rayDirection, distance) ||
			!std::isfinite(distance) || distance < 0.f || distance >= maxDistance)
		{
			return false;
		}

		outDistance = distance;
		return true;
	}

	const auto& model = m_State == DEPLOY_PROP_STATE::FRACTURED ? m_pFracturedModelCom : m_pIntactModelCom;

	// 판단 2. model의 멤버 Get_NumMeshes에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!model)
	{
		return false;
	}

	f32_t nearest = maxDistance;
	bool_t hit = false;

	for (uint32_t mesh = 0u; mesh < model->Get_NumMeshes(); ++mesh)
	{
		f32_t distance = nearest;

		// Static Deploy Render_Static uses pass 0 (back-face culling).
		if (model->Try_PickStaticSurface(
				mesh,
				world,
				rayOrigin,
				rayDirection,
				nearest,
				CModel::PICK_CULL_MODE::BACK,
				distance) &&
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

NS_END

// 직접 호출 · CDeployPropRuntime::Try_PickInspectionSurface(DeployPropRuntime.cpp)
// nearest 값을 인자 outDistance에 기록한다. model의 Get_MaterialName(nearestMesh) 결과를 outMaterialName에 기록한다.
#ifdef _DEBUG
bool_t CDeployPropObject::Try_PickInspectionSurface(
	const float3_t& rayOrigin,
	const float3_t& rayDirection,
	const f32_t maxDistance,
	f32_t& outDistance,
	uint32_t& outMeshIndex,
	string& outMaterialName) const
{
	// 판단 1. maxDistance가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if ((m_State == DEPLOY_PROP_STATE::DESPAWNED && !m_bAnimationAuthoringRevealHidden) ||
		Get_SourcePresentationOpacity() <= 0.0001f || Is_BasePresentationSuppressed() || m_bCameraPreviewSuppressed ||
		!m_pTransformCom || !std::isfinite(maxDistance) || maxDistance < 0.f)
	{
		return false;
	}

	const auto& world = *m_pTransformCom->Get_WorldMatrixPtr();
	const auto& model = m_ModelKind == DEPLOY_PROP_MODEL_KIND::ANIM
							? m_pIntactModelCom
							: (m_State == DEPLOY_PROP_STATE::FRACTURED ? m_pFracturedModelCom : m_pIntactModelCom);

	// 판단 2. model의 멤버 Try_PickCurrentPose에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!model)
	{
		return false;
	}

	f32_t nearest = maxDistance;
	uint32_t nearestMesh = 0u;
	bool_t hit = false;

	if (m_ModelKind == DEPLOY_PROP_MODEL_KIND::ANIM)
	{
		// Bind-pose bounds/triangles can miss unfolded bridges and moving stage props.
		hit = model->Try_PickCurrentPose(world, rayOrigin, rayDirection, nearest, nearestMesh) &&
			  std::isfinite(nearest) && nearest >= 0.f && nearest < maxDistance;
	}
	else
	{
		for (uint32_t mesh = 0u; mesh < model->Get_NumMeshes(); ++mesh)
		{
			f32_t distance = nearest;

			if (model->Try_PickStaticSurface(
					mesh,
					world,
					rayOrigin,
					rayDirection,
					nearest,
					CModel::PICK_CULL_MODE::BACK,
					distance) &&
				distance < nearest)
			{
				nearest = distance;
				nearestMesh = mesh;
				hit = true;
			}
		}
	}

	if (!hit)
	{
		return false;
	}

	outDistance = nearest;
	outMeshIndex = nearestMesh;
	outMaterialName = model->Get_MaterialName(nearestMesh);

	return true;
}
#endif

NS_BEGIN(Client)

// 일반 재질에서 따로 분리한 균열의 발광만 그린다.
HRESULT CDeployPropObject::Render_DeferredOverlay()
{
	if (Should_CullStaticIntact(false) || m_bCameraPreviewSuppressed || !Should_RenderDeferredEmissiveOverlay())
	{
		return S_OK;
	}

	if (FAILED(Bind_CommonShaderResources()))
	{
		return E_FAIL;
	}

	return Render_DeferredEmissiveOverlay();
}

// pDevice, pContext를 기반 클래스 CGameObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CDeployPropObject::CDeployPropObject(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CGameObject{pDevice, pContext}
{
}
CDeployPropObject::~CDeployPropObject() = default;
// 이 구현은 추가 준비 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
HRESULT CDeployPropObject::Initialize_Prototype()
{
	return S_OK;
}

// Clone에 들어온 배치, 재질과 애니메이션을 원형을 바꾸지 않고 이 객체에 적용한다.
HRESULT CDeployPropObject::Initialize(void* pArg)
{
	if (nullptr == pArg)
	{
		return E_FAIL;
	}

	const DEPLOY_PROP_DESC desc = *static_cast<DEPLOY_PROP_DESC*>(pArg);

	// 판단 1. 파쇄 모델은 선택 사항이다. 필수 키와 배율, 재질 입력이 잘못된 경우 복제 전에 중단한다.
	if (desc.prototypeLevelIndex >= ETOUI(LEVEL::END) || 0 == desc.placement.runtimePlacementId ||
		desc.placement.assetId.empty() || desc.intactPrototypeTag.empty() ||
		!std::isfinite(desc.placement.uniformScale) || desc.placement.uniformScale <= 0.000001f ||
		!std::isfinite(desc.emissiveIntensity) || desc.emissiveIntensity < 0.f ||
		(desc.deferredEmissiveOverlay && desc.modelKind != DEPLOY_PROP_MODEL_KIND::STATIC))
	{
		return E_FAIL;
	}

	if (FAILED(__super::Initialize(pArg)) || FAILED(Ready_Components(desc)))
	{
		return E_FAIL;
	}

	// 판단 2. 고유 재질을 쓰는 표면은 자체 경로로 발광을 처리한다.
	// 별도 오버레이를 쓰는 기존 재질에만 두 번째 메시와 발광 텍스처를 요구한다.
	const auto* crackSurface = m_pIntactModelCom->Get_MaterialSurface(1u);

	if (desc.deferredEmissiveOverlay && (!crackSurface || crackSurface->family == MODEL_SURFACE_FAMILY::LEGACY) &&
		(m_pIntactModelCom->Get_NumMeshes() <= 1u ||
		 !m_pIntactModelCom->Has_MaterialTexture(1u, aiTextureType_EMISSIVE)))
	{
		return E_FAIL;
	}

	m_Placement = desc.placement;
	m_ModelKind = desc.modelKind;
	m_AnimationRoles = desc.animationRoles;
	m_bStrictAnimationRoles = desc.strictAnimationRoles;
	m_SurfacePresentation.fEmissiveIntensity = desc.emissiveIntensity;
	m_bDeferredEmissiveOverlay = desc.deferredEmissiveOverlay;
	m_iPrototypeLevelIndex = desc.prototypeLevelIndex;
	Apply_Transform();

	return Ready_Animation();
}

HRESULT CDeployPropObject::Ready_Animation()
{
	const bool hasIntact = !m_AnimationRoles.intactClip.empty();
	const bool hasFractured = !m_AnimationRoles.fracturedClip.empty();

	// 판단 1. 정적 모델은 파쇄 상태에서 모델을 교체하므로 애니메이션 역할을 받지 않는다.
	if (m_ModelKind == DEPLOY_PROP_MODEL_KIND::STATIC && (hasIntact || hasFractured))
	{
		return E_FAIL;
	}

	if (m_ModelKind != DEPLOY_PROP_MODEL_KIND::ANIM)
	{
		return S_OK;
	}

	// 판단 2. 엄격한 검사가 필요한 에셋은 온전한 상태와 파쇄 상태의 클립을 모두 확인하고 재생을 시작한다.
	if (m_bStrictAnimationRoles)
	{
		const uint32_t animationCount = m_pIntactModelCom->Get_NumAnimations();

		if ((hasIntact &&
			 UINT32_MAX == Resolve_LogicalAnimationIndex(m_pIntactModelCom, m_AnimationRoles.intactClip)) ||
			(hasFractured &&
			 UINT32_MAX == Resolve_LogicalAnimationIndex(m_pIntactModelCom, m_AnimationRoles.fracturedClip)) ||
			(0u == animationCount && (hasIntact || hasFractured)))
		{
			return E_FAIL;
		}
	}

	if (m_pIntactModelCom->Get_NumAnimations() > 0 &&
		!Apply_LogicalAnimation(m_pIntactModelCom, m_AnimationRoles.intactClip))
	{
		return E_FAIL;
	}

	return S_OK;
}

HRESULT CDeployPropObject::Render_Shadow()
{
	if (Should_CullStaticIntact(true))
	{
		return S_OK;
	}

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Map.Deploy.Shadow");
	return Render_SourceAndDebris(true);
}

// 색상과 그림자는 각각 카메라와 광원 기준으로 컬링한 다음 같은 본체와 파편을 그린다.
HRESULT CDeployPropObject::Render_SourceAndDebris(bool_t shadowPass)
{
	constexpr uint32_t ANIMATED_SHADOW_PASS = 1u;
	constexpr uint32_t STATIC_SHADOW_PASS = 12u;

	// 판단 1. 등록 후에 연출 상태가 달라질 수 있으므로 본체를 그리기 직전에 다시 확인한다.
	if (Is_SourceVisible())
	{
		const HRESULT bound = shadowPass
								  ? Bind_ShadowShaderResources(m_pShaderCom, *m_pTransformCom->Get_WorldMatrixPtr())
								  : Bind_CommonShaderResources();

		if (FAILED(bound))
		{
			return E_FAIL;
		}

		// 판단 1-1. 애니메이션 소품은 같은 모델의 자세가 바뀐다. 정적 소품은 파쇄 상태에서 모델을 바꾼다.
		if (m_ModelKind == DEPLOY_PROP_MODEL_KIND::ANIM)
		{
			if (FAILED(Render_Animated(shadowPass ? ANIMATED_SHADOW_PASS : 0u)))
			{
				return E_FAIL;
			}
		}
		else
		{
			const auto& model = m_State == DEPLOY_PROP_STATE::FRACTURED ? m_pFracturedModelCom : m_pIntactModelCom;
			const bool_t separateEmissive =
				!shadowPass && m_bDeferredEmissiveOverlay && m_State == DEPLOY_PROP_STATE::INTACT;

			if (FAILED(Render_Static(model, m_pShaderCom, shadowPass ? STATIC_SHADOW_PASS : 0u, separateEmissive)))
			{
				return E_FAIL;
			}
		}
	}

	// 판단 2. 본체의 가시성과 독립적으로 파편이 보이는 동안 각 파편의 월드 행렬을 적용한다.
	return Has_VisibleDebrisPreviewInstance() ? Render_DebrisPreview(shadowPass) : S_OK;
}

// 0u 값을 인자 outRevision에 기록한다. m_pIntactModelCom의 get 결과를 m_pStaticShadowModel에 기록한다.
bool_t CDeployPropObject::Try_GetStaticShadowRevision(uint64_t& outRevision) const
{
	outRevision = 0u;

	const auto reject = [this]()
	{
		m_bStaticShadowSnapshotValid = false;
		return false;
	};

	// 판단 1. m_pIntactModelCom의 멤버 Get_NumMeshes에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (m_ModelKind != DEPLOY_PROP_MODEL_KIND::STATIC || m_State != DEPLOY_PROP_STATE::INTACT || !m_pIntactModelCom ||
		!m_pTransformCom || m_pIntactModelCom->Is_Skinned() || m_pIntactModelCom->Get_NumMeshes() == 0u ||
		Get_SourcePresentationOpacity() != 1.f || m_bPhysicsPreviewActive || m_bAnimationAuthoringPreviewActive ||
		m_bAnimationAuthoringPoseActive || m_bDebrisPreviewActive || Is_BasePresentationSuppressed() ||
		m_bCameraPreviewSuppressed || !CGameInstance::Get().Get_MaterialRenderSettings().bUseSourceMaterials)
	{
		return reject();
	}

	const float4x4_t& world = *m_pTransformCom->Get_WorldMatrixPtr();

	for (const auto& row : world.m)
	{
		for (const auto component : row)
		{
			// 판단 2. component가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(component))
			{
				return reject();
			}
		}
	}

	// Render_Static draws every mesh, including surface castsShadow=false rows.
	// Match that existing consumer exactly; do not infer a different caster set.
	// Its legacy UV/tint are identity and native elapsed time is always zero.
	MAP_ASSET_RENDER_PROFILE profile{};
	profile.opacity = Get_SourcePresentationOpacity();

	for (uint32_t mesh = 0u; mesh < m_pIntactModelCom->Get_NumMeshes(); ++mesh)
	{
		const auto* surface = m_pIntactModelCom->Get_MaterialSurface(mesh);

		if (m_pIntactModelCom->Has_MorphBaseVertices(mesh) || m_pIntactModelCom->Has_MaterialTextureOverrides(mesh) ||
			!CMapAssetRenderUtils::Uses_StaticShadowInputs(surface, profile, true))
		{
			return reject();
		}
	}

	if (!m_bStaticShadowSnapshotValid || m_pStaticShadowModel != m_pIntactModelCom.get() ||
		0 != std::memcmp(&m_StaticShadowWorld, &world, sizeof(world)))
	{
		if (m_iStaticShadowRevision == (numeric_limits<uint64_t>::max)())
		{
			return reject();
		}

		m_bStaticCullBoundsValid = false;

		if (m_pIntactModelCom->Has_LocalBounds() && world._14 == 0.f && world._24 == 0.f && world._34 == 0.f &&
			world._44 == 1.f)
		{
			const auto& minimum = m_pIntactModelCom->Get_LocalBoundsMin();
			const auto& maximum = m_pIntactModelCom->Get_LocalBoundsMax();
			const float3_t localCenter(
				(minimum.x + maximum.x) * .5f,
				(minimum.y + maximum.y) * .5f,
				(minimum.z + maximum.z) * .5f);
			const double halfX = (double(maximum.x) - minimum.x) * .5;
			const double halfY = (double(maximum.y) - minimum.y) * .5;
			const double halfZ = (double(maximum.z) - minimum.z) * .5;
			double scaleSquared = 0.0;

			for (uint32_t row = 0u; row < 3u; ++row)
			{
				for (uint32_t column = 0u; column < 3u; ++column)
				{
					scaleSquared += double(world.m[row][column]) * world.m[row][column];
				}
			}

			// Frobenius norm also bounds shear/nonuniform editor transforms.
			// Inflate the result to retain float rounding at clip boundaries.
			const double radius =
				std::sqrt((halfX * halfX + halfY * halfY + halfZ * halfZ) * scaleSquared) * 1.02 + .05;

			XMStoreFloat3(
				&m_vStaticCullCenter,
				XMVector3TransformCoord(XMLoadFloat3(&localCenter), XMLoadFloat4x4(&world)));
			m_bStaticCullBoundsValid = halfX >= 0.0 && halfY >= 0.0 && halfZ >= 0.0 &&
									   std::isfinite(m_vStaticCullCenter.x) && std::isfinite(m_vStaticCullCenter.y) &&
									   std::isfinite(m_vStaticCullCenter.z) && std::isfinite(radius) && radius > 0.0 &&
									   radius <= (numeric_limits<f32_t>::max)();

			if (m_bStaticCullBoundsValid)
			{
				m_fStaticCullRadius = static_cast<f32_t>(radius);
			}
		}

		m_pStaticShadowModel = m_pIntactModelCom.get();
		m_StaticShadowWorld = world;
		++m_iStaticShadowRevision;
		m_bStaticShadowSnapshotValid = true;
	}

	outRevision = m_iStaticShadowRevision;

	return true;
}

// m_State 값이 state와 같은 경우 true를 반환한다. state 값을 m_State에 기록한다. Apply_LogicalAnimation에 m_pIntactModelCom, m_AnimationRoles.intactClip를 인자로 전달한다.
bool_t CDeployPropObject::Set_State(DEPLOY_PROP_STATE state)
{
	if (state != DEPLOY_PROP_STATE::INTACT && state != DEPLOY_PROP_STATE::FRACTURED &&
		state != DEPLOY_PROP_STATE::DESPAWNED)
	{
		return false;
	}

	// 판단 1. m_State 갱신에 필요한 m_State의 조건을 먼저 확인한다. m_State == state인 경우에는 true를 반환한다.
	if (m_State == state)
	{
		return true;
	}

	/* Authoritative state changes preempt a borrowed visual preview. Validate
	   the target role before dropping ownership; duplicate/invalid packets
	   leave an active preview intact. Physics/debris keep their existing seams. */
	if (m_bAnimationAuthoringPreviewActive)
	{
		if (m_ModelKind == DEPLOY_PROP_MODEL_KIND::ANIM && m_pIntactModelCom &&
			m_pIntactModelCom->Get_NumAnimations() > 0u)
		{
			const string_view targetClip =
				state == DEPLOY_PROP_STATE::INTACT
					? m_AnimationRoles.intactClip
					: (state == DEPLOY_PROP_STATE::FRACTURED ? m_AnimationRoles.fracturedClip : string_view{});

			if (!targetClip.empty() && UINT32_MAX == Resolve_LogicalAnimationIndex(m_pIntactModelCom, targetClip))
			{
				return false;
			}
		}

		End_AnimationAuthoringPreview();
	}

	if (m_ModelKind == DEPLOY_PROP_MODEL_KIND::ANIM && m_pIntactModelCom->Get_NumAnimations() > 0)
	{
		if (state == DEPLOY_PROP_STATE::INTACT &&
			!Apply_LogicalAnimation(m_pIntactModelCom, m_AnimationRoles.intactClip))
		{
			return false;
		}

		if (state == DEPLOY_PROP_STATE::FRACTURED &&
			!Apply_LogicalAnimation(m_pIntactModelCom, m_AnimationRoles.fracturedClip))
		{
			return false;
		}
	}

	m_State = state;

	return true;
}

// 직접 호출 · CDeployPropRuntime::Set_CameraPreviewSuppressed(DeployPropRuntime.cpp)
// m_bCameraPreviewSuppressed 값이 suppressed와 같은 경우 이 단계에서 반환한다. suppressed 값을 m_bCameraPreviewSuppressed에 기록한다.
void CDeployPropObject::Set_CameraPreviewSuppressed(const bool_t suppressed)
{
	if (m_bCameraPreviewSuppressed == suppressed)
	{
		return;
	}

	m_bCameraPreviewSuppressed = suppressed;
	/* Static shadows cache the intact source mesh. Invalidate that cache so a
	   hidden inspection wall cannot remain baked into the next shadow frame. */
	m_bStaticShadowSnapshotValid = false;
	m_bStaticCullBoundsValid = false;

	if (m_iStaticShadowRevision != (numeric_limits<uint64_t>::max)())
	{
		++m_iStaticShadowRevision;
	}
}

// Is_FiniteSurfacePresentation(packet) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t CDeployPropObject::Apply_SurfacePresentation(const DEPLOY_SURFACE_PRESENTATION_PACKET& packet)
{
	// 판단 1. m_SurfacePresentation 갱신에 필요한 packet의 조건을 먼저 확인한다. !Is_FiniteSurfacePresentation(packet)인
	// 경우에는 false를 반환한다.
	if (!Is_FiniteSurfacePresentation(packet))
	{
		return false;
	}

	DEPLOY_SURFACE_PRESENTATION_PACKET staged = packet;

	XMStoreFloat4(&staged.vRootRotationOffset, XMQuaternionNormalize(XMLoadFloat4(&packet.vRootRotationOffset)));
	m_SurfacePresentation = staged;
	Apply_Transform();

	return true;
}

// m_ModelKind 값이 DEPLOY_PROP_MODEL_KIND::ANIM와 같은 경우 그리고 m_pIntactModelCom->Get_NumAnimations() 값이 0와 같은 경우 true를 반환한다.
bool_t CDeployPropObject::Is_AnimBindPoseOnly() const
{
	return m_ModelKind == DEPLOY_PROP_MODEL_KIND::ANIM && m_pIntactModelCom->Get_NumAnimations() == 0;
}

// m_pIntactModelCom->Get_AnimationName에 index를 인자로 전달한다.
vector<DEPLOY_PROP_ANIMATION_CLIP> CDeployPropObject::Get_AnimationClips() const
{
	vector<DEPLOY_PROP_ANIMATION_CLIP> clips;

	// 판단 1. m_pIntactModelCom의 멤버 Get_NumAnimations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (DEPLOY_PROP_MODEL_KIND::ANIM != m_ModelKind || nullptr == m_pIntactModelCom)
	{
		return clips;
	}

	clips.reserve(m_pIntactModelCom->Get_NumAnimations());

	for (uint32_t index = 0u; index < m_pIntactModelCom->Get_NumAnimations(); ++index)
	{
		const char_t* name = m_pIntactModelCom->Get_AnimationName(index);
		f32_t positionTicks = 0.f;
		f32_t durationTicks = 0.f;
		const f32_t ticksPerSecond = m_pIntactModelCom->Get_AnimationTickPerSecond(index);

		// 판단 2. durationTicks가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (nullptr == name || '\0' == name[0] ||
			!m_pIntactModelCom->Get_AnimationProgress(index, positionTicks, durationTicks) ||
			!std::isfinite(durationTicks) || durationTicks < 0.f || !std::isfinite(ticksPerSecond) ||
			ticksPerSecond <= 0.f)
		{
			continue;
		}

		clips.push_back({name, durationTicks / ticksPerSecond});
	}

	return clips;
}

// false 값을 m_bAnimationAuthoringVisibilityActive에 기록한다. m_pIntactModelCom의 Is_AnimLoop 결과를 m_bPreAuthoringAnimationLoop에 기록한다.
bool_t CDeployPropObject::Begin_AnimationAuthoringPreview()
{
	// 판단 1. m_pIntactModelCom의 멤버 Get_NumAnimations에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (m_bAnimationAuthoringPreviewActive || m_bPhysicsPreviewActive || m_bDebrisPreviewActive ||
		m_bTransientDestructionSuppressed || nullptr == m_pIntactModelCom)
	{
		return false;
	}

	uint32_t animationIndex = UINT32_MAX;
	f32_t trackPosition = 0.f;

	if (m_ModelKind == DEPLOY_PROP_MODEL_KIND::ANIM && m_pIntactModelCom->Get_NumAnimations() > 0u)
	{
		animationIndex = m_pIntactModelCom->Get_CurrentAnimIndex();
		f32_t duration = 0.f;

		if (animationIndex >= m_pIntactModelCom->Get_NumAnimations() ||
			!m_pIntactModelCom->Get_AnimationProgress(animationIndex, trackPosition, duration))
		{
			return false;
		}
	}

	m_iPreAuthoringAnimationIndex = animationIndex;
	m_fPreAuthoringAnimationTrackPosition = trackPosition;
	m_bPreAuthoringAnimationLoop = m_pIntactModelCom->Is_AnimLoop();
	m_bPreAuthoringAnimationPaused = m_pIntactModelCom->Is_AnimPaused();
	m_fAnimationAuthoringUniformScale = m_Placement.uniformScale;
	m_fAnimationAuthoringOpacity = 1.f;
	m_bAnimationAuthoringVisibilityActive = false;
	m_bAnimationAuthoringPreviewActive = true;

	return true;
}

// 직접 호출 · CWorldSceneTool::Begin_DeployPreview(WorldSceneTool_Animation.cpp)
// revealHidden 값을 m_bAnimationAuthoringRevealHidden에 기록한다. 입력 clipName와 m_pIntactModelCom를 Resolve_ExactAnimationIndex에 전달한다.
bool_t CDeployPropObject::Sample_AnimationAuthoringPreview(
	const string& clipName, const f32_t normalizedTime, const bool_t loop, const bool_t revealHidden)
{
	// 판단 1. normalizedTime가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_bAnimationAuthoringPreviewActive || m_ModelKind != DEPLOY_PROP_MODEL_KIND::ANIM ||
		!std::isfinite(normalizedTime) || normalizedTime < 0.f || normalizedTime > 1.f)
	{
		return false;
	}

	const uint32_t animationIndex = Resolve_ExactAnimationIndex(m_pIntactModelCom, clipName);
	f32_t unusedPosition = 0.f;
	f32_t durationTicks = 0.f;

	if (UINT32_MAX == animationIndex ||
		!m_pIntactModelCom->Get_AnimationProgress(animationIndex, unusedPosition, durationTicks) ||
		!std::isfinite(durationTicks) || durationTicks < 0.f)
	{
		return false;
	}

	f32_t sample = normalizedTime;

	if (loop && sample >= 1.f)
	{
		sample = 0.f;
	}

	m_pIntactModelCom->Set_Animation(animationIndex, loop);
	m_pIntactModelCom->Skip_Blend();
	m_pIntactModelCom->Set_AnimPaused(true);

	if (!m_pIntactModelCom->Set_AnimTrackPosition(animationIndex, durationTicks * sample))
	{
		return false;
	}

	m_pIntactModelCom->Play_Animation(0.f);
	m_bAnimationAuthoringRevealHidden = revealHidden;

	return true;
}

void CDeployPropObject::End_AnimationAuthoringPreview()
{
	// 판단 1. m_bAnimationAuthoringPreviewActive 조건이 꺼진 경우 이 단계에서 반환한다. false 값을 m_bAnimationAuthoringPreviewActive에 기록한다. m_Placement.uniformScale 값을 m_fAnimationAuthoringUniformScale에 대응시켜 기록한다.
	if (!m_bAnimationAuthoringPreviewActive)
	{
		return;
	}

	m_bAnimationAuthoringPreviewActive = false;
	m_bAnimationAuthoringRevealHidden = false;
	/* The walked pose belongs to the preview, so the prop snaps back to its
	   authored placement the moment the preview ends. */
	m_bAnimationAuthoringPoseActive = false;
	m_bAnimationAuthoringVisibilityActive = false;
	m_AnimationAuthoringPosition = {};
	m_AnimationAuthoringRotation = float4_t(0.f, 0.f, 0.f, 1.f);
	m_fAnimationAuthoringUniformScale = m_Placement.uniformScale;
	m_fAnimationAuthoringOpacity = 1.f;
	Apply_Transform();

	if (nullptr != m_pIntactModelCom && m_iPreAuthoringAnimationIndex < m_pIntactModelCom->Get_NumAnimations())
	{
		m_pIntactModelCom->Set_Animation(m_iPreAuthoringAnimationIndex, m_bPreAuthoringAnimationLoop);
		m_pIntactModelCom->Skip_Blend();
		m_pIntactModelCom->Set_AnimTrackPosition(m_iPreAuthoringAnimationIndex, m_fPreAuthoringAnimationTrackPosition);
		m_pIntactModelCom->Set_AnimPaused(m_bPreAuthoringAnimationPaused);
		m_pIntactModelCom->Play_Animation(0.f);
	}

	m_iPreAuthoringAnimationIndex = UINT32_MAX;
	m_fPreAuthoringAnimationTrackPosition = 0.f;
	m_bPreAuthoringAnimationLoop = false;
	m_bPreAuthoringAnimationPaused = false;
}

// 직접 호출 · CWorldSceneTool::Update_AnimationPreview(WorldSceneTool_Animation.cpp)
// opacity 값을 m_fAnimationAuthoringOpacity에 기록한다.
bool_t CDeployPropObject::Apply_AnimationAuthoringVisibility(const f32_t opacity, const bool_t revealHidden)
{
	// 판단 1. opacity가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_bAnimationAuthoringPreviewActive || !std::isfinite(opacity) || opacity < 0.f || opacity > 1.f)
	{
		return false;
	}

	m_fAnimationAuthoringOpacity = opacity;
	m_bAnimationAuthoringVisibilityActive = true;
	m_bAnimationAuthoringRevealHidden = revealHidden;

	return true;
}

// 축별 배율로 스케일 행렬을 만든다. 계산 입력은 m_Placement.uniformScale이다.
bool_t CDeployPropObject::Get_WorldBounds(float3_t& outCenter, float3_t& outHalfExtents) const
{
	const shared_ptr<CModel>& model = (DEPLOY_PROP_STATE::FRACTURED == m_State && nullptr != m_pFracturedModelCom)
										  ? m_pFracturedModelCom
										  : m_pIntactModelCom;

	// 판단 1. model의 멤버 Get_LocalBoundsMin에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == model || !model->Has_LocalBounds())
	{
		return false;
	}

	const float3_t& localMinimum = model->Get_LocalBoundsMin();
	const float3_t& localMaximum = model->Get_LocalBoundsMax();

	/* Same scale and rotation Apply_Transform builds, without the translation,
	   so the eight rotated corners can be re-bounded around the placement. */
	const bool_t rootOverridden = m_bPhysicsPreviewActive || m_bAnimationAuthoringPoseActive;
	const float4_t& rootRotation =
		m_bPhysicsPreviewActive
			? m_PhysicsPreviewRotation
			: (m_bAnimationAuthoringPoseActive ? m_AnimationAuthoringRotation : m_Placement.rotationQuaternion);
	float3_t rootPosition = m_bPhysicsPreviewActive ? m_PhysicsPreviewPosition
													: (m_bAnimationAuthoringPoseActive ? m_AnimationAuthoringPosition
																					   : m_Placement.position);
	vector_t quaternion = XMQuaternionNormalize(XMLoadFloat4(&rootRotation));

	if (!rootOverridden)
	{
		quaternion = XMQuaternionNormalize(XMQuaternionMultiply(
			XMQuaternionNormalize(XMLoadFloat4(&m_SurfacePresentation.vRootRotationOffset)),
			quaternion));
		rootPosition.x += m_SurfacePresentation.vRootOffset.x;
		rootPosition.y += m_SurfacePresentation.vRootOffset.y;
		rootPosition.z += m_SurfacePresentation.vRootOffset.z;
	}

	const matrix_t rotation =
		XMMatrixScaling(m_Placement.uniformScale, m_Placement.uniformScale, m_Placement.uniformScale) *
		XMMatrixRotationQuaternion(quaternion);

	float3_t minimum(FLT_MAX, FLT_MAX, FLT_MAX);
	float3_t maximum(-FLT_MAX, -FLT_MAX, -FLT_MAX);

	for (uint32_t corner = 0u; corner < 8u; ++corner)
	{
		float3_t rotated{};

		XMStoreFloat3(
			&rotated,
			XMVector3Transform(
				XMVectorSet(
					0u != (corner & 1u) ? localMaximum.x : localMinimum.x,
					0u != (corner & 2u) ? localMaximum.y : localMinimum.y,
					0u != (corner & 4u) ? localMaximum.z : localMinimum.z,
					1.f),
				rotation));

		// 판단 2. rotated.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(rotated.x) || !std::isfinite(rotated.y) || !std::isfinite(rotated.z))
		{
			return false;
		}

		minimum.x = (std::min)(minimum.x, rotated.x);
		minimum.y = (std::min)(minimum.y, rotated.y);
		minimum.z = (std::min)(minimum.z, rotated.z);
		maximum.x = (std::max)(maximum.x, rotated.x);
		maximum.y = (std::max)(maximum.y, rotated.y);
		maximum.z = (std::max)(maximum.z, rotated.z);
	}

	outHalfExtents =
		float3_t((maximum.x - minimum.x) * 0.5f, (maximum.y - minimum.y) * 0.5f, (maximum.z - minimum.z) * 0.5f);
	outCenter = float3_t(
		rootPosition.x + (minimum.x + maximum.x) * 0.5f,
		rootPosition.y + (minimum.y + maximum.y) * 0.5f,
		rootPosition.z + (minimum.z + maximum.z) * 0.5f);

	return outHalfExtents.x > 0.f && outHalfExtents.y > 0.f && outHalfExtents.z > 0.f;
}

// 파쇄·일반 모델 중 현재 사용하는 모델의 로컬 경계와 배치 배율로 물리 미리보기의 중심과 반크기를 구한다. 유효한 양의 반크기가 있어야 성공한다.
bool_t CDeployPropObject::Get_PhysicsPreviewLocalBounds(float3_t& outCenter, float3_t& outHalfExtents) const
{
	const shared_ptr<CModel>& model = (m_ModelKind == DEPLOY_PROP_MODEL_KIND::STATIC && nullptr != m_pFracturedModelCom)
										  ? m_pFracturedModelCom
										  : m_pIntactModelCom;

	// 판단 1. m_Placement.uniformScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == model || !model->Has_LocalBounds() || !std::isfinite(m_Placement.uniformScale) ||
		m_Placement.uniformScale <= 0.f)
	{
		return false;
	}

	const float3_t& minimum = model->Get_LocalBoundsMin();
	const float3_t& maximum = model->Get_LocalBoundsMax();
	outCenter = float3_t(
		(minimum.x + maximum.x) * 0.5f * m_Placement.uniformScale,
		(minimum.y + maximum.y) * 0.5f * m_Placement.uniformScale,
		(minimum.z + maximum.z) * 0.5f * m_Placement.uniformScale);
	outHalfExtents = float3_t(
		(maximum.x - minimum.x) * 0.5f * m_Placement.uniformScale,
		(maximum.y - minimum.y) * 0.5f * m_Placement.uniformScale,
		(maximum.z - minimum.z) * 0.5f * m_Placement.uniformScale);

	return std::isfinite(outCenter.x) && std::isfinite(outCenter.y) && std::isfinite(outCenter.z) &&
		   std::isfinite(outHalfExtents.x) && std::isfinite(outHalfExtents.y) && std::isfinite(outHalfExtents.z) &&
		   outHalfExtents.x > 0.f && outHalfExtents.y > 0.f && outHalfExtents.z > 0.f;
}

// position, rotationQuaternion를 Apply_AnimationAuthoringPose에 넘긴다.
bool_t CDeployPropObject::Apply_AnimationAuthoringPose(const float3_t& position, const float4_t& rotationQuaternion)
{
	return Apply_AnimationAuthoringPose(
		position,
		rotationQuaternion,
		m_bAnimationAuthoringPoseActive ? m_fAnimationAuthoringUniformScale : m_Placement.uniformScale);
}

// 애니메이션 저작 미리보기가 활성일 때 유효한 양의 균일 배율로 포즈를 준비해 Transform에 반영한다.
bool_t CDeployPropObject::Apply_AnimationAuthoringPose(
	const float3_t& position, const float4_t& rotationQuaternion, const f32_t positiveUniformScale)
{
	// 판단 1. positiveUniformScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_bAnimationAuthoringPreviewActive || !std::isfinite(positiveUniformScale) ||
		positiveUniformScale <= 0.000001f || !std::isfinite(position.x) || !std::isfinite(position.y) ||
		!std::isfinite(position.z) || !std::isfinite(rotationQuaternion.x) || !std::isfinite(rotationQuaternion.y) ||
		!std::isfinite(rotationQuaternion.z) || !std::isfinite(rotationQuaternion.w))
	{
		return false;
	}

	const vector_t rotation = XMLoadFloat4(&rotationQuaternion);
	const f32_t lengthSquared = XMVectorGetX(XMVector4LengthSq(rotation));

	if (!std::isfinite(lengthSquared) || lengthSquared <= 0.000001f)
	{
		return false;
	}

	m_AnimationAuthoringPosition = position;
	m_fAnimationAuthoringUniformScale = positiveUniformScale;
	XMStoreFloat4(&m_AnimationAuthoringRotation, XMQuaternionNormalize(rotation));
	m_bAnimationAuthoringPoseActive = true;
	Apply_Transform();

	return true;
}

// p 값을 인자 outPosition에 기록한다. s.x 값을 outPositiveUniformScale에 대응시켜 기록한다.
bool_t CDeployPropObject::Try_GetRenderedRootPose(
	float3_t& outPosition, float4_t& outRotationQuaternion, f32_t& outPositiveUniformScale) const
{
	// 판단 1. m_pTransformCom의 멤버 Get_WorldMatrixPtr에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pTransformCom)
	{
		return false;
	}

	const auto& stored = *m_pTransformCom->Get_WorldMatrixPtr();

	for (const auto& row : stored.m)
	{
		// 판단 2. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		for (const auto value : row)
		{
			if (!std::isfinite(value))
			{
				return false;
			}
		}
	}

	vector_t scale{}, rotation{}, translation{};

	if (!XMMatrixDecompose(&scale, &rotation, &translation, XMLoadFloat4x4(&stored)))
	{
		return false;
	}

	float3_t s{}, p{};
	float4_t q{};

	XMStoreFloat3(&s, scale);
	XMStoreFloat3(&p, translation);
	XMStoreFloat4(&q, XMQuaternionNormalize(rotation));

	const f32_t tolerance = (std::max)(s.x, 1.f) * .0001f;

	if (!std::isfinite(s.x) || s.x <= .000001f || !std::isfinite(s.y) || !std::isfinite(s.z) ||
		std::fabs(s.y - s.x) > tolerance || std::fabs(s.z - s.x) > tolerance || !std::isfinite(q.x) ||
		!std::isfinite(q.y) || !std::isfinite(q.z) || !std::isfinite(q.w))
	{
		return false;
	}

	outPosition = p;
	outRotationQuaternion = q;
	outPositiveUniformScale = s.x;

	return true;
}

// world 값을 인자 outWorld에 기록한다. m_pTransformCom가 관리하는 상태의 조회를 Get_WorldMatrixPtr에 맡긴다.
bool_t CDeployPropObject::Try_GetAnimationAuthoringPivot(float4x4_t& outWorld) const
{
	if (!m_bAnimationAuthoringPreviewActive || !m_pTransformCom)
	{
		return false;
	}

	const auto& world = *m_pTransformCom->Get_WorldMatrixPtr();

	for (const auto& row : world.m)
	{
		// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		for (const auto value : row)
		{
			if (!std::isfinite(value))
			{
				return false;
			}
		}
	}

	outWorld = world;

	return true;
}

// m_Placement.position 값을 인자 outPosition에 기록한다.
bool_t CDeployPropObject::Get_PlacedRootPose(float3_t& outPosition, float4_t& outRotationQuaternion) const
{
	outPosition = m_Placement.position;
	outRotationQuaternion = m_Placement.rotationQuaternion;

	return true;
}

// 직접 호출 · CDestructionSimulationRuntime::Activate_Element(DestructionSimulationRuntime.cpp)
// true 값을 m_bPhysicsPreviewActive에 기록한다. m_Placement.position 값을 m_PhysicsPreviewPosition에 대응시켜 기록한다.
bool_t CDeployPropObject::Begin_PhysicsPreview(const DEPLOY_PROP_STATE previewState)
{
	if (m_bPhysicsPreviewActive || m_bAnimationAuthoringPreviewActive ||
		(previewState != DEPLOY_PROP_STATE::INTACT && previewState != DEPLOY_PROP_STATE::FRACTURED))
	{
		return false;
	}

	const DEPLOY_PROP_STATE previousState = m_State;
	uint32_t previousAnimationIndex = UINT32_MAX;
	f32_t previousAnimationPosition = 0.f;
	f32_t previousAnimationDuration = 0.f;

	if (m_ModelKind == DEPLOY_PROP_MODEL_KIND::ANIM && m_pIntactModelCom->Get_NumAnimations() > 0u)
	{
		previousAnimationIndex = m_pIntactModelCom->Get_CurrentAnimIndex();

		if (!m_pIntactModelCom
				 ->Get_AnimationProgress(previousAnimationIndex, previousAnimationPosition, previousAnimationDuration))
		{
			return false;
		}
	}

	// 판단 1. m_PrePhysicsPreviewState 갱신에 필요한 previewState의 조건을 먼저 확인한다. !Set_State(previewState)인 경우에는
	// false를 반환한다.
	if (!Set_State(previewState))
	{
		return false;
	}

	/* Set_State intentionally treats an equal persistent state as a no-op.
	   Preview restart is a one-shot event, so explicitly rewind the fractured
	   logical clip even when authoring already left the prop FRACTURED. */
	// 판단 2. m_PrePhysicsPreviewState 갱신은 Apply_LogicalAnimation 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두
	// 끝낸 것으로 처리할 수 없다.
	if (previewState == DEPLOY_PROP_STATE::FRACTURED && m_ModelKind == DEPLOY_PROP_MODEL_KIND::ANIM &&
		m_pIntactModelCom->Get_NumAnimations() > 0u &&
		!Apply_LogicalAnimation(m_pIntactModelCom, m_AnimationRoles.fracturedClip))
	{
		Set_State(previousState);

		if (UINT32_MAX != previousAnimationIndex)
		{
			m_pIntactModelCom->Set_Animation(previousAnimationIndex, false);
			m_pIntactModelCom->Set_AnimTrackPosition(previousAnimationIndex, previousAnimationPosition);
			m_pIntactModelCom->Play_Animation(0.f);
		}

		return false;
	}

	m_PrePhysicsPreviewState = previousState;
	m_iPrePhysicsPreviewAnimationIndex = previousAnimationIndex;
	m_fPrePhysicsPreviewAnimationTrackPosition = previousAnimationPosition;
	m_PhysicsPreviewPosition = m_Placement.position;
	m_PhysicsPreviewRotation = m_Placement.rotationQuaternion;
	m_bPhysicsPreviewActive = true;
	Apply_Transform();

	return true;
}

// 물리 미리보기 모드와 유한한 위치를 확인하고 회전 쿼터니언을 정규화한 뒤 물체의 변환을 갱신한다.
bool_t CDeployPropObject::Apply_PhysicsPreviewPose(const float3_t& position, const float4_t& rotationQuaternion)
{
	// 판단 1. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_bPhysicsPreviewActive || !std::isfinite(position.x) || !std::isfinite(position.y) ||
		!std::isfinite(position.z) || !std::isfinite(rotationQuaternion.x) || !std::isfinite(rotationQuaternion.y) ||
		!std::isfinite(rotationQuaternion.z) || !std::isfinite(rotationQuaternion.w))
	{
		return false;
	}

	const vector_t rotation = XMLoadFloat4(&rotationQuaternion);
	const f32_t lengthSquared = XMVectorGetX(XMVector4LengthSq(rotation));

	if (!std::isfinite(lengthSquared) || lengthSquared <= 0.000001f)
	{
		return false;
	}

	m_PhysicsPreviewPosition = position;
	XMStoreFloat4(&m_PhysicsPreviewRotation, XMQuaternionNormalize(rotation));
	Apply_Transform();

	return true;
}

// 직접 호출 · CDestructionSimulationRuntime::Advance_Timeline(DestructionSimulationRuntime.cpp)
// m_ModelKind 값이 DEPLOY_PROP_MODEL_KIND::ANIM와 다른 경우 또는 0u 값이 m_pIntactModelCom->Get_NumAnimations()와 같은 경우 true를 반환한다. 입력 fixedDeltaSeconds를 m_pIntactModelCom->Play_Animation에 전달한다.
bool_t CDeployPropObject::Advance_PhysicsPreviewAnimation(const f32_t fixedDeltaSeconds)
{
	// 판단 1. fixedDeltaSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_bPhysicsPreviewActive || !std::isfinite(fixedDeltaSeconds) || fixedDeltaSeconds <= 0.f)
	{
		return false;
	}

	if (m_ModelKind != DEPLOY_PROP_MODEL_KIND::ANIM || 0u == m_pIntactModelCom->Get_NumAnimations())
	{
		return true;
	}

	if (m_State != DEPLOY_PROP_STATE::FRACTURED)
	{
		return false;
	}

	if (m_AnimationRoles.fracturedClip.empty())
	{
		return true;
	}

	m_pIntactModelCom->Play_Animation(fixedDeltaSeconds);

	return true;
}

void CDeployPropObject::End_PhysicsPreview()
{
	// 판단 1. m_bPhysicsPreviewActive 조건이 꺼진 경우 이 단계에서 반환한다. false 값을 m_bPhysicsPreviewActive에 기록한다. m_Placement.position 값을 m_PhysicsPreviewPosition에 대응시켜 기록한다.
	if (!m_bPhysicsPreviewActive)
	{
		return;
	}

	m_bPhysicsPreviewActive = false;
	m_PhysicsPreviewPosition = m_Placement.position;
	m_PhysicsPreviewRotation = m_Placement.rotationQuaternion;
	Set_State(m_PrePhysicsPreviewState);

	if (UINT32_MAX != m_iPrePhysicsPreviewAnimationIndex &&
		m_iPrePhysicsPreviewAnimationIndex < m_pIntactModelCom->Get_NumAnimations())
	{
		m_pIntactModelCom->Set_Animation(m_iPrePhysicsPreviewAnimationIndex, false);
		m_pIntactModelCom->Set_AnimTrackPosition(
			m_iPrePhysicsPreviewAnimationIndex,
			m_fPrePhysicsPreviewAnimationTrackPosition);
		m_pIntactModelCom->Play_Animation(0.f);
	}

	m_iPrePhysicsPreviewAnimationIndex = UINT32_MAX;
	m_fPrePhysicsPreviewAnimationTrackPosition = 0.f;
	Apply_Transform();
}

bool_t CDeployPropObject::Begin_DebrisPreview(const DEBRIS_PREVIEW_DESC& desc, string& outError)
{
	return Begin_DebrisPresentation(
		desc.instances,
		desc.suppressSource,
		DEBRIS_PRESENTATION_OWNER::MAPTOOL_PREVIEW,
		outError);
}

uint32_t CDeployPropObject::Get_DebrisPreviewInstanceCount() const
{
	return Get_DebrisPresentationInstanceCount(DEBRIS_PRESENTATION_OWNER::MAPTOOL_PREVIEW);
}

// 직접 호출 · CDestructionSimulationRuntime::Stage_Profile(DestructionSimulationRuntime.cpp)
// DEBRIS_PRESENTATION_OWNER::MAPTOOL_PREVIEW, instanceIndex, outCenter, outHalfExtents를 Get_DebrisPresentationLocalBounds에 넘겨 그 결과를 반환한다.
bool_t CDeployPropObject::Get_DebrisPreviewLocalBounds(
	const uint32_t instanceIndex, float3_t& outCenter, float3_t& outHalfExtents) const
{
	return Get_DebrisPresentationLocalBounds(
		DEBRIS_PRESENTATION_OWNER::MAPTOOL_PREVIEW,
		instanceIndex,
		outCenter,
		outHalfExtents);
}

// 직접 호출 · CDestructionSimulationRuntime::Activate_Element(DestructionSimulationRuntime.cpp)
// DEBRIS_PRESENTATION_OWNER::MAPTOOL_PREVIEW, instanceIndex, position를 Apply_DebrisPresentationPose에 전달해 얻은 결과를 반환한다.
bool_t CDeployPropObject::Apply_DebrisPreviewPose(
	const uint32_t instanceIndex, const float3_t& position, const float4_t& rotationQuaternion, const bool_t visible)
{
	return Apply_DebrisPresentationPose(
		DEBRIS_PRESENTATION_OWNER::MAPTOOL_PREVIEW,
		instanceIndex,
		position,
		rotationQuaternion,
		visible);
}

// End_DebrisPresentation에 DEBRIS_PRESENTATION_OWNER::MAPTOOL_PREVIEW를 인자로 전달한다.
void CDeployPropObject::End_DebrisPreview()
{
	End_DebrisPresentation(DEBRIS_PRESENTATION_OWNER::MAPTOOL_PREVIEW);
}

// m_bPhysicsPreviewActive 조건이 켜진 경우 false를 반환한다. instances, desc.suppressSource, DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION를 Begin_DebrisPresentation에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CDeployPropObject::Begin_DestructionDebrisPresentation(
	const DESTRUCTION_DEBRIS_PRESENTATION_DESC& desc, string& outError)
{
	if (m_bPhysicsPreviewActive)
	{
		outError = "Product debris cannot overlap a MapTool physics preview";
		return false;
	}

	vector<DEBRIS_PREVIEW_INSTANCE_DESC> instances;
	instances.reserve(desc.instances.size());

	// 판단 1. instances에 넣을 값은 desc.instances의 각 항목에서 가져온다.
	for (const DESTRUCTION_DEBRIS_INSTANCE_DESC& source : desc.instances)
	{
		instances.push_back({source.modelPrototypeTag, source.uniformScale});
	}

	return Begin_DebrisPresentation(
		instances,
		desc.suppressSource,
		DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION,
		outError);
}

// 호출 위치 · CDeployPropObject::Begin_DebrisPreview
// instances가 비어 있는 경우 false를 반환한다. stagedShader의 내용을 m_pDebrisShaderCom로 이동해 보관한다.
bool_t CDeployPropObject::Begin_DebrisPresentation(
	const vector<DEBRIS_PREVIEW_INSTANCE_DESC>& instances,
	const bool_t suppressSource,
	const DEBRIS_PRESENTATION_OWNER owner,
	string& outError)
{
	outError.clear();

	if (DEBRIS_PRESENTATION_OWNER::NONE == owner || m_bDebrisPreviewActive ||
		(m_bAnimationAuthoringPreviewActive && DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION != owner))
	{
		outError = "A transient debris presentation is already active";
		return false;
	}

	// 판단 1. instances에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (instances.empty())
	{
		outError = "Transient debris requires at least one instance";
		return false;
	}

	if (m_iPrototypeLevelIndex >= ETOUI(LEVEL::END))
	{
		outError = "Debris preview shader level is invalid";
		return false;
	}

	shared_ptr<CShader> stagedShader = dynamic_pointer_cast<CShader>(
		CGameInstance::Get().Clone_Prototype(m_iPrototypeLevelIndex, TEXT("Prototype_Component_Shader_VtxMeshBinary")));

	if (nullptr == stagedShader)
	{
		outError = "Debris preview static shader clone failed";
		return false;
	}

	vector<DEBRIS_PREVIEW_RESOURCE> stagedResources;
	vector<DEBRIS_PREVIEW_INSTANCE> stagedInstances;
	stagedInstances.reserve(instances.size());
	unordered_map<wstring, uint32_t> resourceLookup;
	resourceLookup.reserve(instances.size());

	// 판단 2. stagedResources에 넣을 값은 instances의 각 항목에서 가져온다.
	for (const DEBRIS_PREVIEW_INSTANCE_DESC& instanceDesc : instances)
	{
		// 판단 2-1. instanceDesc.uniformScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (instanceDesc.modelPrototypeTag.empty() || !std::isfinite(instanceDesc.uniformScale) ||
			instanceDesc.uniformScale <= 0.000001f)
		{
			outError = "Debris preview instance prototype/scale is invalid";
			return false;
		}

		uint32_t resourceIndex = UINT32_MAX;
		const auto existing = resourceLookup.find(instanceDesc.modelPrototypeTag);

		// 판단 2-2. existing가 resourceLookup의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (existing != resourceLookup.end())
		{
			resourceIndex = existing->second;
		}
		else
		{
			shared_ptr<CModel> clonedModel = dynamic_pointer_cast<CModel>(
				CGameInstance::Get().Clone_Prototype(m_iPrototypeLevelIndex, instanceDesc.modelPrototypeTag));

			if (nullptr == clonedModel || clonedModel->Is_Skinned() || !clonedModel->Has_LocalBounds())
			{
				outError = "Debris preview admitted CModel/bounds clone failed";
				return false;
			}

			resourceIndex = static_cast<uint32_t>(stagedResources.size());
			DEBRIS_PREVIEW_RESOURCE resource{};
			resource.modelPrototypeTag = instanceDesc.modelPrototypeTag;
			resource.model = std::move(clonedModel);
			stagedResources.push_back(std::move(resource));
			resourceLookup.emplace(instanceDesc.modelPrototypeTag, resourceIndex);
		}

		DEBRIS_PREVIEW_INSTANCE instance{};
		instance.resourceIndex = resourceIndex;
		instance.uniformScale = instanceDesc.uniformScale;
		stagedInstances.push_back(instance);
	}

	/* Commit only after every shader/model/bounds validation succeeds. */
	// 판단 3. DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION 상태에 들어온 경우의 동작은
	// End_AnimationAuthoringPreview 호출로 처리한다.
	if (DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION == owner)
	{
		End_AnimationAuthoringPreview();
	}

	m_pDebrisShaderCom = std::move(stagedShader);
	m_DebrisPreviewResources = std::move(stagedResources);
	m_DebrisPreviewInstances = std::move(stagedInstances);
	m_bDebrisSuppressSource = suppressSource;
	m_eDebrisPresentationOwner = owner;
	m_bDebrisPreviewActive = true;

	return true;
}

// 호출 위치 · CDeployPropObject::Get_DebrisPreviewInstanceCount
// m_bDebrisPreviewActive 조건이 켜진 경우 그리고 owner 값이 m_eDebrisPresentationOwner와 같은 경우 static_cast<uint32_t>(m_DebrisPreviewInstances.size())를 반환한다. 그 밖에는 0u를 반환한다.
uint32_t CDeployPropObject::Get_DebrisPresentationInstanceCount(const DEBRIS_PRESENTATION_OWNER owner) const
{
	return m_bDebrisPreviewActive && owner == m_eDebrisPresentationOwner
			   ? static_cast<uint32_t>(m_DebrisPreviewInstances.size())
			   : 0u;
}

// 호출 위치 · CDeployPropObject::Get_DebrisPreviewLocalBounds
// instance.resourceIndex 값이 m_DebrisPreviewResources.size() 이상인 경우 false를 반환한다. model가 관리하는 상태의 조회를 Get_LocalBoundsMin에 맡긴다.
bool_t CDeployPropObject::Get_DebrisPresentationLocalBounds(
	const DEBRIS_PRESENTATION_OWNER owner,
	const uint32_t instanceIndex,
	float3_t& outCenter,
	float3_t& outHalfExtents) const
{
	// 판단 1. instanceIndex를 m_DebrisPreviewInstances의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (!m_bDebrisPreviewActive || owner != m_eDebrisPresentationOwner ||
		instanceIndex >= m_DebrisPreviewInstances.size())
	{
		return false;
	}

	const DEBRIS_PREVIEW_INSTANCE& instance = m_DebrisPreviewInstances[instanceIndex];

	if (instance.resourceIndex >= m_DebrisPreviewResources.size())
	{
		return false;
	}

	const shared_ptr<CModel>& model = m_DebrisPreviewResources[instance.resourceIndex].model;

	// 판단 2. model의 멤버 Get_LocalBoundsMin에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == model || !model->Has_LocalBounds())
	{
		return false;
	}

	const float3_t& minimum = model->Get_LocalBoundsMin();
	const float3_t& maximum = model->Get_LocalBoundsMax();
	outCenter = float3_t(
		(minimum.x + maximum.x) * 0.5f * instance.uniformScale,
		(minimum.y + maximum.y) * 0.5f * instance.uniformScale,
		(minimum.z + maximum.z) * 0.5f * instance.uniformScale);
	outHalfExtents = float3_t(
		(maximum.x - minimum.x) * 0.5f * instance.uniformScale,
		(maximum.y - minimum.y) * 0.5f * instance.uniformScale,
		(maximum.z - minimum.z) * 0.5f * instance.uniformScale);

	return std::isfinite(outCenter.x) && std::isfinite(outCenter.y) && std::isfinite(outCenter.z) &&
		   std::isfinite(outHalfExtents.x) && std::isfinite(outHalfExtents.y) && std::isfinite(outHalfExtents.z) &&
		   outHalfExtents.x > 0.f && outHalfExtents.y > 0.f && outHalfExtents.z > 0.f;
}

// 호출 위치 · CDeployPropObject::Apply_DebrisPreviewPose
// lengthSquared가 유한하지 않은 경우 또는 lengthSquared 값이 0.000001f 이하인 경우 false를 반환한다.
bool_t CDeployPropObject::Apply_DebrisPresentationPose(
	const DEBRIS_PRESENTATION_OWNER owner,
	const uint32_t instanceIndex,
	const float3_t& position,
	const float4_t& rotationQuaternion,
	const bool_t visible)
{
	// 판단 1. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_bDebrisPreviewActive || owner != m_eDebrisPresentationOwner ||
		instanceIndex >= m_DebrisPreviewInstances.size() || !std::isfinite(position.x) || !std::isfinite(position.y) ||
		!std::isfinite(position.z) || !std::isfinite(rotationQuaternion.x) || !std::isfinite(rotationQuaternion.y) ||
		!std::isfinite(rotationQuaternion.z) || !std::isfinite(rotationQuaternion.w))
	{
		return false;
	}

	const vector_t rotation = XMLoadFloat4(&rotationQuaternion);
	const f32_t lengthSquared = XMVectorGetX(XMVector4LengthSq(rotation));

	if (!std::isfinite(lengthSquared) || lengthSquared <= 0.000001f)
	{
		return false;
	}

	DEBRIS_PREVIEW_INSTANCE& instance = m_DebrisPreviewInstances[instanceIndex];
	instance.position = position;
	XMStoreFloat4(&instance.rotation, XMQuaternionNormalize(rotation));
	instance.visible = visible;

	return true;
}

// 호출 위치 · CDeployPropObject::End_DebrisPreview
void CDeployPropObject::End_DebrisPresentation(const DEBRIS_PRESENTATION_OWNER owner)
{
	// 판단 1. m_bDebrisPreviewActive 조건이 꺼진 경우 또는 owner 값이 m_eDebrisPresentationOwner와 다른 경우 이 단계에서 반환한다. false 값을 m_bDebrisPreviewActive에 기록한다. m_DebrisPreviewInstances를 비워 등록된 항목을 정리한다.
	if (!m_bDebrisPreviewActive || owner != m_eDebrisPresentationOwner)
	{
		return;
	}

	m_bDebrisPreviewActive = false;
	m_bDebrisSuppressSource = false;
	m_eDebrisPresentationOwner = DEBRIS_PRESENTATION_OWNER::NONE;
	m_DebrisPreviewInstances.clear();
	m_DebrisPreviewResources.clear();
	m_pDebrisShaderCom.reset();
}

// m_bAnimationAuthoringPreviewActive 조건이 켜진 경우 그리고 m_bAnimationAuthoringVisibilityActive 조건이 켜진 경우 m_fAnimationAuthoringOpacity를 선택하고 그 밖에는 m_SurfacePresentation.fOpacity를 반환한다.
f32_t CDeployPropObject::Get_SourcePresentationOpacity() const
{
	return m_bAnimationAuthoringPreviewActive && m_bAnimationAuthoringVisibilityActive ? m_fAnimationAuthoringOpacity
																					   : m_SurfacePresentation.fOpacity;
}

// 호출 위치 · CDeployPropObject::Render
// Try_GetStaticShadowRevision(revision) 검사를 통과하지 못한 경우 또는 m_bStaticCullBoundsValid 조건이 꺼진 경우 false를 반환한다.
bool_t CDeployPropObject::Should_CullStaticIntact(const bool_t shadowPass) const
{
	uint64_t revision = 0u;

	// 판단 1. policy.baseMargin 갱신은 Try_GetStaticShadowRevision 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸
	// 것으로 처리할 수 없다.
	if (!Try_GetStaticShadowRevision(revision) || !m_bStaticCullBoundsValid)
	{
		return false;
	}

	if (shadowPass)
	{
		MAP_SHADOW_CULL_SNAPSHOT snapshot{};

		return CMapAssetRenderUtils::Capture_ShadowCullSnapshot(snapshot) &&
			   !CMapAssetRenderUtils::Intersects_ShadowCullSnapshot(snapshot, m_vStaticCullCenter, m_fStaticCullRadius);
	}

	MAP_CAMERA_CULL_SNAPSHOT snapshot{};
	MAP_FRUSTUM_RUNTIME_STATE state{};
	MAP_FRUSTUM_CULL_DECISION decision{};
	MAP_FRUSTUM_CULLING_POLICY policy{};
	policy.baseMargin = .05f;

	if (!CMapAssetRenderUtils::Capture_CameraCullSnapshot(snapshot) ||
		!CMapAssetRenderUtils::Evaluate_FrustumVisibility(
			policy,
			snapshot,
			m_Placement.assetId,
			{},
			m_Placement.runtimePlacementId,
			m_vStaticCullCenter,
			m_fStaticCullRadius,
			state,
			decision))
	{
		return false;
	}

	if (!decision.shouldRender)
	{
		return true;
	}

	auto& game = CGameInstance::Get();

	if (m_iPrototypeLevelIndex != ETOUI(LEVEL::BERN) || !game.Get_CamPosition() ||
		CMapAssetRenderUtils::Is_SurfaceBindingCollectionActive())
	{
		return false;
	}

	const auto kind = CMapAssetRenderUtils::Classify_SceneVisibility(*m_pIntactModelCom, MAP_ASSET_RENDER_PROFILE{});
	float limit = 0.f, pixels = 0.f;

	return CMapAssetRenderUtils::Get_SceneDistancePolicy(
			   kind,
			   m_fStaticCullRadius,
			   game.Get_MapVisibilitySettings(),
			   limit,
			   pixels) &&
		   CMapAssetRenderUtils::Is_SceneDistanceHidden(
			   m_vStaticCullCenter,
			   m_fStaticCullRadius,
			   *game.Get_CamPosition(),
			   snapshot,
			   game.Get_ViewportSize(),
			   limit,
			   pixels,
			   .05f,
			   false);
}
NS_END

uint32_t CDeployPropObject::Get_DestructionDebrisPresentationInstanceCount() const
{
	return Get_DebrisPresentationInstanceCount(DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION);
}

NS_BEGIN(Client)
// 직접 호출 · CWorldDestructionDebrisPresentationRuntime::Stage_Emitter(WorldDestructionDebrisPresentationRuntime.cpp)
// DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION, instanceIndex, outCenter를 Get_DebrisPresentationLocalBounds에 전달해 얻은 결과를 반환한다.
bool_t CDeployPropObject::Get_DestructionDebrisPresentationLocalBounds(
	const uint32_t instanceIndex, float3_t& outCenter, float3_t& outHalfExtents) const
{
	return Get_DebrisPresentationLocalBounds(
		DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION,
		instanceIndex,
		outCenter,
		outHalfExtents);
}

// 직접 호출 · CWorldDestructionDebrisPresentationRuntime::Post_Physics_Update(WorldDestructionDebrisPresentationRuntime.cpp)
// DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION, instanceIndex, position를 Apply_DebrisPresentationPose에 전달해 얻은 결과를 반환한다.
bool_t CDeployPropObject::Apply_DestructionDebrisPresentationPose(
	const uint32_t instanceIndex, const float3_t& position, const float4_t& rotationQuaternion, const bool_t visible)
{
	return Apply_DebrisPresentationPose(
		DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION,
		instanceIndex,
		position,
		rotationQuaternion,
		visible);
}

// End_DebrisPresentation에 DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION를 인자로 전달한다.
void CDeployPropObject::End_DestructionDebrisPresentation()
{
	End_DebrisPresentation(DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION);
}
NS_END

// m_bDebrisPreviewActive 조건이 켜진 경우 그리고 DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION 값이 m_eDebrisPresentationOwner와 같은 경우 true를 반환한다.
bool_t CDeployPropObject::Is_DestructionDebrisPresentationActive() const
{
	return m_bDebrisPreviewActive && DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION == m_eDebrisPresentationOwner;
}

NS_BEGIN(Client)
// true 값을 m_bTransientDestructionSuppressed에 기록한다.
bool_t CDeployPropObject::Begin_TransientDestructionSuppression(string& outError)
{
	outError.clear();

	if (m_bTransientDestructionSuppressed || m_bDebrisPreviewActive || m_bPhysicsPreviewActive)
	{
		outError = "Transient destruction suppression conflicts with an active presentation";
		return false;
	}

	End_AnimationAuthoringPreview();
	m_bTransientDestructionSuppressed = true;

	return true;
}

// false 값을 m_bTransientDestructionSuppressed에 기록한다.
void CDeployPropObject::End_TransientDestructionSuppression()
{
	m_bTransientDestructionSuppressed = false;
}

// 모델 종류에 맞는 셰이더와 필수 본체를 먼저 준비한다. 파쇄 모델은 카탈로그에서 지정한 경우에만 복제한다.
HRESULT CDeployPropObject::Ready_Components(const DEPLOY_PROP_DESC& desc)
{
	const wchar_t* shaderTag = desc.modelKind == DEPLOY_PROP_MODEL_KIND::ANIM
								   ? TEXT("Prototype_Component_Shader_VtxAnimMeshBinary")
								   : TEXT("Prototype_Component_Shader_VtxMeshBinary");

	if (FAILED(__super::Add_Component(desc.prototypeLevelIndex, shaderTag, TEXT("Com_Shader"), m_pShaderCom)) ||
		FAILED(
			__super::Add_Component(
				desc.prototypeLevelIndex,
				desc.intactPrototypeTag,
				TEXT("Com_Model_Intact"),
				m_pIntactModelCom)))
	{
		return E_FAIL;
	}

	if (desc.modelKind == DEPLOY_PROP_MODEL_KIND::STATIC && !desc.fracturedPrototypeTag.empty() &&
		FAILED(
			__super::Add_Component(
				desc.prototypeLevelIndex,
				desc.fracturedPrototypeTag,
				TEXT("Com_Model_Fractured"),
				m_pFracturedModelCom)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 셰이더의 "g_WorldMatrix", "g_WorldInvTransposeMatrix" 슬롯을 현재 그리기 입력으로 바인딩한다. stored는 "g_WorldInvTransposeMatrix"에 전달한다.
HRESULT CDeployPropObject::Bind_CommonShaderResources()
{
	if (FAILED(m_pTransformCom->Bind_ShaderResource(m_pShaderCom, "g_WorldMatrix")) ||
		FAILED(CGameInstance::Get().Bind_Transform(m_pShaderCom, "g_ViewMatrix", D3DTS::VIEW)) ||
		FAILED(CGameInstance::Get().Bind_Transform(m_pShaderCom, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	// 판단 1. DEPLOY_PROP_MODEL_KIND::STATIC 상태에 들어온 경우의 동작은 XMLoadFloat4x4 호출로 처리한다.
	if (m_ModelKind == DEPLOY_PROP_MODEL_KIND::STATIC)
	{
		matrix_t world = XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr());
		world.r[3] = XMVectorSet(0.f, 0.f, 0.f, 1.f);

		const matrix_t inverseTranspose = XMMatrixTranspose(XMMatrixInverse(nullptr, world));
		float4x4_t stored{};

		XMStoreFloat4x4(&stored, inverseTranspose);

		if (FAILED(m_pShaderCom->Bind_Matrix("g_WorldInvTransposeMatrix", &stored)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// 셰이더의 "g_WorldMatrix", "g_WorldInvTransposeMatrix" 슬롯을 현재 그리기 입력으로 바인딩한다. worldMatrix는 "g_WorldMatrix"에 전달한다.
HRESULT CDeployPropObject::Bind_DebrisShaderResources(const float4x4_t& worldMatrix)
{
	// 판단 1. m_pDebrisShaderCom의 멤버 Bind_Matrix에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pDebrisShaderCom)
	{
		return E_FAIL;
	}

	matrix_t worldWithoutTranslation = XMLoadFloat4x4(&worldMatrix);
	worldWithoutTranslation.r[3] = XMVectorSet(0.f, 0.f, 0.f, 1.f);

	const matrix_t inverseTranspose = XMMatrixTranspose(XMMatrixInverse(nullptr, worldWithoutTranslation));
	float4x4_t storedInverseTranspose{};

	XMStoreFloat4x4(&storedInverseTranspose, inverseTranspose);

	if (FAILED(m_pDebrisShaderCom->Bind_Matrix("g_WorldMatrix", &worldMatrix)) ||
		FAILED(m_pDebrisShaderCom->Bind_Matrix("g_WorldInvTransposeMatrix", &storedInverseTranspose)) ||
		FAILED(CGameInstance::Get().Bind_Transform(m_pDebrisShaderCom, "g_ViewMatrix", D3DTS::VIEW)) ||
		FAILED(CGameInstance::Get().Bind_Transform(m_pDebrisShaderCom, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 셰이더의 "g_WorldMatrix" 슬롯을 현재 그리기 입력으로 바인딩한다.
HRESULT CDeployPropObject::Bind_ShadowShaderResources(const shared_ptr<CShader>& shader, const float4x4_t& worldMatrix)
{
	if (nullptr == shader || FAILED(shader->Bind_Matrix("g_WorldMatrix", &worldMatrix)) ||
		FAILED(CGameInstance::Get().Bind_ShadowLight_ShaderResource(shader, "g_ViewMatrix", D3DTS::VIEW)) ||
		FAILED(CGameInstance::Get().Bind_ShadowLight_ShaderResource(shader, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 호출 위치 · CDeployPropObject::Render
HRESULT CDeployPropObject::Render_Static(
	const shared_ptr<CModel>& model,
	const shared_ptr<CShader>& shader,
	const uint32_t passIndex,
	const bool_t suppressDeferredEmissive)
{
	// 판단 1. model의 멤버 Get_NumMeshes에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == model || nullptr == shader)
	{
		return E_FAIL;
	}

	Engine::MESH_SCREEN_LOD_DESC screenLod{};
	const auto* camera = CMapAssetRenderUtils::Capture_CameraCullSnapshotView();

	// Shadow/debris/animated 상태는 기존 경로를 유지한다. 살아 있는 정적 Bern 본체만 화면 LOD를 소비한다.
	const bool useScreenLod = m_iPrototypeLevelIndex == ETOUI(LEVEL::BERN) && passIndex == 0u &&
							  m_State == DEPLOY_PROP_STATE::INTACT && Get_SourcePresentationOpacity() == 1.f &&
							  m_bStaticCullBoundsValid && camera &&
							  CMapAssetRenderUtils::Build_ObjectScreenLod(
								  *camera,
								  m_vStaticCullCenter,
								  m_fStaticCullRadius,
								  *m_pTransformCom->Get_WorldMatrixPtr(),
								  CGameInstance::Get().Get_ViewportSize(),
								  1.f,
								  screenLod);

	const float2_t uvScale = float2_t(1.f, 1.f);
	const float2_t uvOffset = float2_t(0.f, 0.f);
	const float opacity = Get_SourcePresentationOpacity();
	const float emissiveIntensity =
		m_SurfacePresentation.fEmissiveIntensity * m_SurfacePresentation.fTransitionMultiplier;
	const float specularIntensity = 1.f;
	const float specularPower = 50.f;
	const float4_t colorTint = float4_t(1.f, 1.f, 1.f, 1.f);
	const float4_t emissiveColor = m_SurfacePresentation.vEmissiveColor;
	const float4_t fullSurfaceEmissiveColor = float4_t(1.f, 1.f, 1.f, 1.f);
	const float fullSurfaceEmissiveIntensity = 0.f;
	const uint32_t hasOpacity = 0u;
	const uint32_t hasFullSurfaceEmissiveOverride = 0u;
	const uint32_t fullSurfaceEmissiveMaskMode = 0u;

	for (uint32_t index = 0; index < model->Get_NumMeshes(); ++index)
	{
		const auto* surface = model->Get_MaterialSurface(index);

		if (surface && surface->family != MODEL_SURFACE_FAMILY::LEGACY)
		{
			MAP_ASSET_RENDER_PROFILE profile{};
			profile.opacity = opacity;
			profile.emissiveIntensity = emissiveIntensity;

			if (FAILED(CMapAssetRenderUtils::Bind_Material(model, shader, index, profile, 0.f)) ||
				FAILED(shader->Begin(passIndex)) || FAILED(model->Render(index, useScreenLod ? &screenLod : nullptr)))
			{
				return E_FAIL;
			}

			continue;
		}

		const uint32_t hasNormal = model->Has_MaterialTexture(index, aiTextureType_NORMALS) ? 1u : 0u;
		const bool_t ownsEmissive = model->Has_MaterialTexture(index, aiTextureType_EMISSIVE);
		const uint32_t hasEmissive = ownsEmissive && !(suppressDeferredEmissive && 1u == index) ? 1u : 0u;
		const uint32_t hasSpecular = model->Has_MaterialTexture(index, aiTextureType_SPECULAR) ? 1u : 0u;

		// 판단 2. 기존 재질은 공통 색과 UV를 설정하고 실제 텍스처가 있는 채널만 연결한다.
		if (FAILED(model->Bind_Material(shader, "g_DiffuseTexture", index, aiTextureType_DIFFUSE)) ||
			FAILED(shader->Bind_RawValue("g_UVScale", &uvScale, sizeof(uvScale))) ||
			FAILED(shader->Bind_RawValue("g_UVOffset", &uvOffset, sizeof(uvOffset))) ||
			FAILED(shader->Bind_RawValue("g_Opacity", &opacity, sizeof(opacity))) ||
			FAILED(shader->Bind_RawValue("g_ColorTint", &colorTint, sizeof(colorTint))) ||
			FAILED(shader->Bind_RawValue("g_HasNormalTexture", &hasNormal, sizeof(hasNormal))) ||
			(0 != hasNormal && FAILED(model->Bind_Material(shader, "g_NormalTexture", index, aiTextureType_NORMALS))))
		{
			return E_FAIL;
		}

		// 따로 그릴 균열의 발광을 제외한 뒤 전체 표면 발광의 이전 설정도 지운다.
		if (FAILED(shader->Bind_RawValue("g_HasEmissiveTexture", &hasEmissive, sizeof(hasEmissive))) ||
			FAILED(shader->Bind_RawValue("g_EmissiveColor", &emissiveColor, sizeof(emissiveColor))) ||
			FAILED(shader->Bind_RawValue("g_EmissiveIntensity", &emissiveIntensity, sizeof(emissiveIntensity))) ||
			(0 != hasEmissive &&
			 FAILED(model->Bind_Material(shader, "g_EmissiveTexture", index, aiTextureType_EMISSIVE))) ||
			FAILED(shader->Bind_RawValue(
				"g_HasFullSurfaceEmissiveOverride",
				&hasFullSurfaceEmissiveOverride,
				sizeof(hasFullSurfaceEmissiveOverride))) ||
			FAILED(shader->Bind_RawValue(
				"g_FullSurfaceEmissiveColor",
				&fullSurfaceEmissiveColor,
				sizeof(fullSurfaceEmissiveColor))) ||
			FAILED(shader->Bind_RawValue(
				"g_FullSurfaceEmissiveIntensity",
				&fullSurfaceEmissiveIntensity,
				sizeof(fullSurfaceEmissiveIntensity))) ||
			FAILED(shader->Bind_RawValue(
				"g_FullSurfaceEmissiveMaskMode",
				&fullSurfaceEmissiveMaskMode,
				sizeof(fullSurfaceEmissiveMaskMode))))
		{
			return E_FAIL;
		}

		if (FAILED(shader->Bind_RawValue("g_HasSpecularTexture", &hasSpecular, sizeof(hasSpecular))) ||
			FAILED(shader->Bind_RawValue("g_SpecularIntensity", &specularIntensity, sizeof(specularIntensity))) ||
			FAILED(shader->Bind_RawValue("g_SpecularPower", &specularPower, sizeof(specularPower))) ||
			(0 != hasSpecular &&
			 FAILED(model->Bind_Material(shader, "g_SpecularTexture", index, aiTextureType_SPECULAR))) ||
			FAILED(shader->Bind_RawValue("g_HasOpacityTexture", &hasOpacity, sizeof(hasOpacity))))
		{
			return E_FAIL;
		}

		if (FAILED(shader->Begin(passIndex)) || FAILED(model->Render(index, useScreenLod ? &screenLod : nullptr)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// 셰이더의 "g_UVScale", "g_UVOffset", "g_HasEmissiveTexture" 슬롯을 현재 그리기 입력으로 바인딩한다. uvScale는 "g_UVScale"에 전달한다.
HRESULT CDeployPropObject::Render_DeferredEmissiveOverlay()
{
	/* The arena stone owns the joints between its slabs and the rubble layer
	   owns the loose crack pieces lying on it. Both are drawn here against the
	   one authored emissive mask the model carries, because pass 18 selects by
	   surface direction rather than by texture: the slab tops stay dark and the
	   joint walls light. Only the rubble material owns the mask itself. */
	constexpr uint32_t EMISSIVE_MESH_INDICES[] = {0u, 1u};
	constexpr uint32_t EMISSIVE_MESH_INDEX = 1u;
	constexpr uint32_t DEFERRED_EMISSIVE_OVERLAY_PASS = 18u;

	// 판단 1. m_pIntactModelCom의 멤버 Bind_Material에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pIntactModelCom || nullptr == m_pShaderCom ||
		m_pIntactModelCom->Get_NumMeshes() <= EMISSIVE_MESH_INDEX ||
		!m_pIntactModelCom->Has_MaterialTexture(EMISSIVE_MESH_INDEX, aiTextureType_EMISSIVE))
	{
		return E_FAIL;
	}

	const float2_t uvScale = float2_t(1.f, 1.f);
	const float2_t uvOffset = float2_t(0.f, 0.f);
	const float4_t emissiveColor = m_SurfacePresentation.vEmissiveColor;
	const f32_t emissiveIntensity =
		m_SurfacePresentation.fEmissiveIntensity * m_SurfacePresentation.fTransitionMultiplier;
	const f32_t emissiveMaskPower = m_SurfacePresentation.fEmissiveMaskPower;
	const uint32_t hasEmissive = 1u;

	// 실패 조건 1. 오버레이는 해당 프레임의 변환과 발광 표현을 함께 사용한다.
	// 실패 조건 2. 필수 입력·재질 바인딩이 끝나지 않으면 이전 드로우 상태로 오버레이를 제출하지 않는다.
	if (FAILED(m_pShaderCom->Bind_RawValue("g_UVScale", &uvScale, sizeof(uvScale))) ||
		FAILED(m_pShaderCom->Bind_RawValue("g_UVOffset", &uvOffset, sizeof(uvOffset))) ||
		FAILED(m_pShaderCom->Bind_RawValue("g_HasEmissiveTexture", &hasEmissive, sizeof(hasEmissive))) ||
		FAILED(m_pShaderCom->Bind_RawValue("g_EmissiveColor", &emissiveColor, sizeof(emissiveColor))) ||
		FAILED(m_pShaderCom->Bind_RawValue("g_EmissiveIntensity", &emissiveIntensity, sizeof(emissiveIntensity))) ||
		FAILED(m_pShaderCom->Bind_RawValue("g_EmissiveMaskPower", &emissiveMaskPower, sizeof(emissiveMaskPower))) ||
		FAILED(m_pIntactModelCom
				   ->Bind_Material(m_pShaderCom, "g_EmissiveTexture", EMISSIVE_MESH_INDEX, aiTextureType_EMISSIVE)))
	{
		return E_FAIL;
	}

	// 판단 2. EMISSIVE_MESH_INDICES에 모인 객체의 그리기 호출을 각 객체에 전달한다.
	for (const uint32_t meshIndex : EMISSIVE_MESH_INDICES)
	{
		if (FAILED(m_pShaderCom->Begin(DEFERRED_EMISSIVE_OVERLAY_PASS)) || FAILED(m_pIntactModelCom->Render(meshIndex)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// 호출 위치 · CDeployPropObject::Render
// 셰이더의 "g_DeployPresentationOpacity" 슬롯을 현재 그리기 입력으로 바인딩한다.
HRESULT CDeployPropObject::Render_Animated(const uint32_t passIndex)
{
	const f32_t opacity = Get_SourcePresentationOpacity();

	if (FAILED(m_pShaderCom->Bind_RawValue("g_DeployPresentationOpacity", &opacity, sizeof(opacity))))
	{
		return E_FAIL;
	}

	HRESULT result = S_OK;

	for (uint32_t index = 0; index < m_pIntactModelCom->Get_NumMeshes(); ++index)
	{
		// 판단 1. 메시마다 실제로 연결된 재질이 다를 수 있다. 이전 메시의 입력이 남은 채 그려지지 않도록 이번 메시의 바인딩 성공을 확인한다.
		if (FAILED(Bind_DeferredMaterialInputs(*m_pIntactModelCom, m_pShaderCom, index)) ||
			FAILED(m_pIntactModelCom->Bind_BoneMatrices(m_pShaderCom, "g_BoneMatrices", index)) ||
			FAILED(m_pShaderCom->Begin(passIndex)) || FAILED(m_pIntactModelCom->Render(index)))
		{
			result = E_FAIL;
			break;
		}
	}

	// 복제한 셰이더끼리 Effect를 공유한다. 실패한 메시가 있어도 다음 객체에 소품의 투명도를 남기지 않는다.
	const f32_t defaultOpacity = 1.f;

	if (FAILED(m_pShaderCom->Bind_RawValue("g_DeployPresentationOpacity", &defaultOpacity, sizeof(defaultOpacity))))
	{
		return E_FAIL;
	}

	return result;
}

// 호출 위치 · CDeployPropObject::Render
// m_bDebrisPreviewActive 조건이 꺼진 경우 또는 m_pDebrisShaderCom가 null인 경우 E_FAIL로 실패한다. Bind_ShadowShaderResources에 m_pDebrisShaderCom, storedWorld를 인자로 전달한다.
HRESULT CDeployPropObject::Render_DebrisPreview(const bool_t shadowPass)
{
	constexpr uint32_t STATIC_SHADOW_PASS = 12u;

	if (!m_bDebrisPreviewActive || nullptr == m_pDebrisShaderCom)
	{
		return E_FAIL;
	}

	for (const DEBRIS_PREVIEW_INSTANCE& instance : m_DebrisPreviewInstances)
	{
		if (!instance.visible)
		{
			continue;
		}

		// 판단 1. instance.resourceIndex를 m_DebrisPreviewResources의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음
		// 위치다.
		if (instance.resourceIndex >= m_DebrisPreviewResources.size())
		{
			return E_FAIL;
		}

		const shared_ptr<CModel>& model = m_DebrisPreviewResources[instance.resourceIndex].model;

		if (nullptr == model)
		{
			return E_FAIL;
		}

		const vector_t rotation = XMQuaternionNormalize(XMLoadFloat4(&instance.rotation));
		const matrix_t world = XMMatrixScaling(instance.uniformScale, instance.uniformScale, instance.uniformScale) *
							   XMMatrixRotationQuaternion(rotation) *
							   XMMatrixTranslation(instance.position.x, instance.position.y, instance.position.z);
		float4x4_t storedWorld{};

		XMStoreFloat4x4(&storedWorld, world);

		const HRESULT bindResult = shadowPass ? Bind_ShadowShaderResources(m_pDebrisShaderCom, storedWorld)
											  : Bind_DebrisShaderResources(storedWorld);

		if (FAILED(bindResult) ||
			FAILED(Render_Static(model, m_pDebrisShaderCom, shadowPass ? STATIC_SHADOW_PASS : 0u, false)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// m_bDebrisPreviewActive가 유효해야 m_DebrisPreviewInstances.end의 결과를 돌려준다.
bool_t CDeployPropObject::Has_VisibleDebrisPreviewInstance() const
{
	// 판단 1. 조건이 맞지 않으면 false를 반환한다.
	if (!m_bDebrisPreviewActive)
	{
		return false;
	}

	return m_DebrisPreviewInstances.end() != std::find_if(
												 m_DebrisPreviewInstances.begin(),
												 m_DebrisPreviewInstances.end(),
												 [](const DEBRIS_PREVIEW_INSTANCE& instance)
												 {
													 return instance.visible;
												 });
}

bool_t CDeployPropObject::Is_BasePresentationSuppressed() const
{
	// 판단 1. m_bTransientDestructionSuppressed 조건이 켜진 경우 true를 반환한다.
	if (m_bTransientDestructionSuppressed)
	{
		return true;
	}

	if (!m_bDebrisPreviewActive || !m_bDebrisSuppressSource)
	{
		return false;
	}

	if (DEBRIS_PRESENTATION_OWNER::PRODUCT_DESTRUCTION == m_eDebrisPresentationOwner)
	{
		return true;
	}

	return DEBRIS_PRESENTATION_OWNER::MAPTOOL_PREVIEW == m_eDebrisPresentationOwner && m_bPhysicsPreviewActive;
}

// m_pIntactModelCom->Get_MaterialSurface에 1u를 인자로 전달한다.
bool_t CDeployPropObject::Should_RenderDeferredEmissiveOverlay() const
{
	// Native crack surfaces own their source emission; the older authored mask
	// must not add another glow over those same slabs.
	const auto* crack = m_pIntactModelCom ? m_pIntactModelCom->Get_MaterialSurface(1u) : nullptr;

	if (crack && crack->family != MODEL_SURFACE_FAMILY::LEGACY)
	{
		return false;
	}

	return m_bDeferredEmissiveOverlay && DEPLOY_PROP_MODEL_KIND::STATIC == m_ModelKind &&
		   DEPLOY_PROP_STATE::INTACT == m_State && Get_SourcePresentationOpacity() > 0.0001f &&
		   m_SurfacePresentation.fTransitionMultiplier > 0.0001f && !Is_BasePresentationSuppressed();
}

// 축별 배율로 스케일 행렬을 만든다. 계산 입력은 rootScale이다.
void CDeployPropObject::Apply_Transform()
{
	const bool_t rootOverridden = m_bPhysicsPreviewActive || m_bAnimationAuthoringPoseActive;
	const float4_t& rootRotation =
		m_bPhysicsPreviewActive
			? m_PhysicsPreviewRotation
			: (m_bAnimationAuthoringPoseActive ? m_AnimationAuthoringRotation : m_Placement.rotationQuaternion);
	float3_t rootPosition = m_bPhysicsPreviewActive ? m_PhysicsPreviewPosition
													: (m_bAnimationAuthoringPoseActive ? m_AnimationAuthoringPosition
																					   : m_Placement.position);
	vector_t quaternion = XMQuaternionNormalize(XMLoadFloat4(&rootRotation));

	if (!rootOverridden)
	{
		quaternion = XMQuaternionNormalize(XMQuaternionMultiply(
			XMQuaternionNormalize(XMLoadFloat4(&m_SurfacePresentation.vRootRotationOffset)),
			quaternion));
		rootPosition.x += m_SurfacePresentation.vRootOffset.x;
		rootPosition.y += m_SurfacePresentation.vRootOffset.y;
		rootPosition.z += m_SurfacePresentation.vRootOffset.z;
	}

	const f32_t rootScale = m_bAnimationAuthoringPoseActive && !m_bPhysicsPreviewActive
								? m_fAnimationAuthoringUniformScale
								: m_Placement.uniformScale;
	const matrix_t world = XMMatrixScaling(rootScale, rootScale, rootScale) * XMMatrixRotationQuaternion(quaternion);

	m_pTransformCom->Set_State(STATE::RIGHT, world.r[0]);
	m_pTransformCom->Set_State(STATE::UP, world.r[1]);
	m_pTransformCom->Set_State(STATE::LOOK, world.r[2]);
	m_pTransformCom->Set_State(STATE::POSITION, XMVectorSet(rootPosition.x, rootPosition.y, rootPosition.z, 1.f));
}

// 배치 소품의 원형을 만들고 초기화를 마친 단독 소유 객체를 반환한다. 실패하면 nullptr다.
unique_ptr<CDeployPropObject> CDeployPropObject::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto instance = unique_ptr<CDeployPropObject>(new CDeployPropObject(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize_Prototype()))
	{
		return nullptr;
	}

	return instance;
}

// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 원형 태그를 찾은 뒤 가상 호출한다. pArg는 이번 인스턴스의 초기화 입력이다.
shared_ptr<CPrototype> CDeployPropObject::Clone(void* pArg)
{
	auto instance = shared_ptr<CDeployPropObject>(new CDeployPropObject(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize(pArg)))
	{
		return nullptr;
	}

	return instance;
}

NS_END
