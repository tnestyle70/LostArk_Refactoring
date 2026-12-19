#include "MapAssetObject.h"
#include "GameInstance.h"
#include "MapAssetRenderUtils.h"
#include "Model.h"
#include "Shader.h"
#include "Profiler.h"

// 원형은 셰이더와 모델의 생성 경로를 공유한다. 각 복제본은 배치별 변환과 재질을 초기화한다.
NS_BEGIN(Client)

// pDevice, pContext를 기반 클래스 CGameObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CMapAssetObject::CMapAssetObject(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CGameObject{pDevice, pContext}
{
}

CMapAssetObject::~CMapAssetObject()
{
}

// 재질의 시간 입력은 초 단위로 쌓는다. 배경은 카메라가 이동해도 같은 방향에 보이도록 위치를 따라간다.
void CMapAssetObject::Update(f32_t fTimeDelta)
{
	m_fElapsedTime += fTimeDelta;

	if (m_RenderProfile.renderMode == MAP_ASSET_RENDER_MODE::BACKGROUND)
	{
		const float4_t* cameraPosition = CGameInstance::Get().Get_CamPosition();

		if (nullptr != cameraPosition)
		{
			m_pTransformCom->Set_State(STATE::POSITION, XMLoadFloat4(cameraPosition));
		}
	}
}

// 아직 카메라가 바뀔 수 있으므로 지난 컬링 결과만 비운다.
// CLayer::Submit_FinalCamera가 최종 카메라로 색상과 그림자 제출 여부를 따로 정한다.
void CMapAssetObject::Update_Late(f32_t fTimeDelta)
{
	UNREFERENCED_PARAMETER(fTimeDelta);
	m_bFinalCameraCullPrepared = false;

	// 판단 1. 통계는 카메라와 무관한 전체 배치 수다. 실제로 그린 수는 Render_Group에서 따로 센다.
	if (auto* pProfiler = CGameInstance::Get().Get_Profiler())
	{
		pProfiler->Add_Counter(Engine::EProfilerCounter::MapPlacements);
		pProfiler->Add_Counter(Engine::EProfilerCounter::MapFallbackObjects);
	}
}

void CMapAssetObject::Set_PlacementTransform(
	const float3_t& position, const float4_t& rotationQuaternion, const float3_t& signedScale)
{
	vector_t quaternion = XMQuaternionNormalize(XMLoadFloat4(&rotationQuaternion));

	if (XMVectorGetW(quaternion) < 0.f)
	{
		quaternion = XMVectorNegate(quaternion);
	}

	XMStoreFloat4(&m_vRotationQuaternion, quaternion);

	m_vPlacementPosition = position;
	m_vSignedScale = signedScale;
	m_bMirrored = signedScale.x * signedScale.y * signedScale.z < 0.f;

	const float3_t worldOrigin = Compute_WorldOrigin(position, m_vRotationQuaternion, signedScale);

	const matrix_t world =
		XMMatrixScaling(signedScale.x, signedScale.y, signedScale.z) * XMMatrixRotationQuaternion(quaternion);

	m_pTransformCom->Set_State(STATE::RIGHT, world.r[0]);
	m_pTransformCom->Set_State(STATE::UP, world.r[1]);
	m_pTransformCom->Set_State(STATE::LOOK, world.r[2]);
	m_pTransformCom->Set_State(STATE::POSITION, XMVectorSet(worldOrigin.x, worldOrigin.y, worldOrigin.z, 1.f));

	// 판단 1. bottom-center 보정을 포함한 최종 world 행렬을 사용해야 실제 렌더 위치와 bounds가 일치한다.
	Update_WorldCullBounds();
	m_FrustumState = {};
	m_bCameraCullCached = false;
	m_bFinalCameraCullPrepared = false;
}

void CMapAssetObject::Set_Visible(bool_t visible)
{
	m_bVisible = visible;
}

void CMapAssetObject::Set_CutsceneGeometryPreviewMode(Engine::MESH_LOD_PREVIEW_MODE mode)
{
	if (mode >= Engine::MESH_LOD_PREVIEW_MODE::END)
	{
		return;
	}

	m_eCutsceneGeometryPreviewMode = mode;
}

void CMapAssetObject::Set_CutsceneGeometryEnabled(bool enabled)
{
	Set_CutsceneGeometryPreviewMode(
		enabled ? Engine::MESH_LOD_PREVIEW_MODE::LEGACY_EIGHTH : Engine::MESH_LOD_PREVIEW_MODE::AUTO);
}

void CMapAssetObject::Set_StageSuppressed(bool_t suppressed)
{
	m_bStageSuppressed = suppressed;
}

void CMapAssetObject::Set_CameraPreviewSuppressed(bool_t suppressed)
{
	m_bCameraPreviewSuppressed = suppressed;
}

void CMapAssetObject::Set_CutsceneTargetSuppressed(bool_t suppressed)
{
	m_bCutsceneTargetSuppressed = suppressed;
}

// 유한한 표현 투명도는 0~1로 제한한다. NaN·무한대 입력은 완전히 투명한 값 0으로 처리한다.
void CMapAssetObject::Set_PresentationOpacityMultiplier(const f32_t multiplier)
{
	m_fPresentationOpacityMultiplier = std::isfinite(multiplier) ? (std::clamp)(multiplier, 0.f, 1.f) : 0.f;
}

// Initialize에서 기본 효과를 비우고 연출 재생 중에 요청한 모양과 세기만 적용한다.
void CMapAssetObject::Set_PresentationVortexProfile(const PRESENTATION_VORTEX_PROFILE profile, const f32_t strength)
{
	const bool_t validProfile =
		PRESENTATION_VORTEX_PROFILE::NONE == profile || PRESENTATION_VORTEX_PROFILE::DARK_APERTURE == profile ||
		PRESENTATION_VORTEX_PROFILE::RED_RING == profile || PRESENTATION_VORTEX_PROFILE::RED_CLOUD_DISC == profile;

	// 판단 1. strength가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!validProfile || !std::isfinite(strength))
	{
		m_ePresentationVortexProfile = PRESENTATION_VORTEX_PROFILE::NONE;
		m_fPresentationVortexStrength = 0.f;
		return;
	}

	const f32_t boundedStrength = (std::clamp)(strength, 0.f, 1.f);

	if (PRESENTATION_VORTEX_PROFILE::NONE == profile || boundedStrength <= 0.f)
	{
		m_ePresentationVortexProfile = PRESENTATION_VORTEX_PROFILE::NONE;
		m_fPresentationVortexStrength = 0.f;
		return;
	}

	m_ePresentationVortexProfile = profile;
	m_fPresentationVortexStrength = boundedStrength;
}

// 원형을 등록한 레벨에서 셰이더와 모델을 차례로 복제한다.
HRESULT CMapAssetObject::Ready_Components(const MAP_ASSET_DESC& desc)
{
	if (FAILED(
			__super::Add_Component(
				desc.prototypeLevelIndex,
				TEXT("Prototype_Component_Shader_VtxMeshBinary"),
				TEXT("Com_Shader"),
				m_pShaderCom)))
	{
		return E_FAIL;
	}

	if (FAILED(
			__super::Add_Component(desc.prototypeLevelIndex, desc.modelPrototypeTag, TEXT("Com_Model"), m_pModelCom)))
	{
		return E_FAIL;
	}

	// 판단 1. 이 배치에만 지정한 재질이 있으면 새 모델을 먼저 완성한다.
	// 성공한 뒤에만 Render가 쓰는 멤버와 외부에서 찾아가는 컴포넌트가 같은 모델을 가리키도록 바꾼다.
	if (desc.materialVariant)
	{
		auto variant = CModel::Create_MaterialVariant(*m_pModelCom, *desc.materialVariant);

		if (!variant)
		{
			return E_FAIL;
		}

		m_pModelCom = std::move(variant);
		m_Components.at(TEXT("Com_Model")) = m_pModelCom;
	}

	return S_OK;
}

// 원형에는 아직 특정 배치가 없다. Clone으로 설명자를 받은 뒤 모델을 선택한다.
HRESULT CMapAssetObject::Initialize_Prototype()
{
	return S_OK;
}

HRESULT CMapAssetObject::Initialize(void* pArg)
{
	if (nullptr == pArg)
	{
		return E_FAIL;
	}

	// 원본을 받는 기반 초기화와 별개로 이 복제본에 적용할 배치 값을 고정한다.
	const MAP_ASSET_DESC desc = *static_cast<MAP_ASSET_DESC*>(pArg);

	const vector_t quaternion = XMLoadFloat4(&desc.rotationQuaternion);
	const float quaternionLength = XMVectorGetX(XMVector4Length(quaternion));

	// 판단 1. 배치 ID와 모델을 찾을 키가 있어야 한다. 정규화할 수 없는 회전과 0에 가까운 축은 거부한다.
	if (0 == desc.placementId || desc.assetId.empty() || desc.modelPrototypeTag.empty() ||
		!std::isfinite(quaternionLength) || quaternionLength < 0.000001f || std::abs(desc.signedScale.x) < 0.000001f ||
		std::abs(desc.signedScale.y) < 0.000001f || std::abs(desc.signedScale.z) < 0.000001f)
	{
		return E_FAIL;
	}

	// 판단 2. 먼저 Transform을 준비하고 그 다음 셰이더와 모델을 복제한다. 실패한 후보는 Clone이 버린다.
	if (FAILED(__super::Initialize(pArg)))
	{
		return E_FAIL;
	}

	if (FAILED(Ready_Components(desc)))
	{
		return E_FAIL;
	}

	Ready_Placement(desc);

	return S_OK;
}

// 재질이 확정된 모델을 기준으로 배치별 표시 조건과 조명 입력을 저장한다.
void CMapAssetObject::Ready_Placement(const MAP_ASSET_DESC& desc)
{
	m_iPlacementId = desc.placementId;
	m_AssetId = desc.assetId;
	m_AssetGroupId = desc.assetGroupId;
	m_bApplyBottomCenter = desc.applyBottomCenter;
	m_bVisible = desc.visible;
	m_RenderProfile = desc.renderProfile;
	m_bBernVisibility = desc.prototypeLevelIndex == ETOUI(LEVEL::BERN);
	m_bStaticSceneOptimizations = m_bBernVisibility || desc.prototypeLevelIndex == ETOUI(LEVEL::CHARACTER_SELECT);
	m_SceneVisibilityKind =
		CMapAssetRenderUtils::Classify_SceneVisibility(*m_pModelCom, m_RenderProfile, desc.assetGroupId);
	m_BakedLighting = desc.bakedLighting;
	m_SourceWind = desc.sourceWind;
	m_FrustumCulling = desc.frustumCulling;
	m_bHasWaterProfile = desc.hasWaterProfile;
	m_WaterProfile = desc.waterProfile;
	m_fPresentationOpacityMultiplier = 1.f;
	Set_PresentationVortexProfile(PRESENTATION_VORTEX_PROFILE::NONE, 0.f);

	// 로컬 경계가 있어야 중심 보정을 반영한 월드 경계를 구할 수 있다.
	// 그림자 캐시는 이 순서로 확정한 위치와 재질을 사용한다.
	Ready_CullBounds();
	Set_PlacementTransform(desc.position, desc.rotationQuaternion, desc.signedScale);
	Ready_StaticShadowInputs();
}

unique_ptr<CMapAssetObject> CMapAssetObject::Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto pInstance = unique_ptr<CMapAssetObject>(new CMapAssetObject(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize_Prototype()))
	{
		return nullptr;
	}

	return pInstance;
}

// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 원형 태그를 찾은 뒤 가상 호출한다. pArg는 이번 인스턴스의 초기화 입력이다.
shared_ptr<CPrototype> CMapAssetObject::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CMapAssetObject>(new CMapAssetObject(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		return nullptr;
	}

	return pInstance;
}

NS_END
