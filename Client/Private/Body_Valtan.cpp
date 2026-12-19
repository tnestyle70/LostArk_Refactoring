// 발탄 몸체 모델을 부모 변환에 맞추고 재질·그림자·유령 표현과 돌진 잔상을 렌더링한다.

#include "Body_Valtan.h"
#include "DeferredMaterialRenderUtils.h"
#include "GameInstance.h"
#include "MapAssetRenderUtils.h"
#include "Valtan.h"

// 원본 재질 84는 별도 조명 패스에서 그린다. 준비 단계와 두 그리기 경로가 같은 기준으로 분류한다.
static bool_t Is_SourceGhostSurface(const Engine::MODEL_SURFACE_PARAMETERS* surface)
{
	return nullptr != surface && surface->family == Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER &&
		   surface->sourceCharacter.program == 84u;
}

NS_BEGIN(Client)

CBody_Valtan::CBody_Valtan(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CPartObject{pDevice, pContext}
{
}

CBody_Valtan::~CBody_Valtan()
{
}

void CBody_Valtan::Update_Priority(f32_t fTimeDelta)
{
}

// 프레임 경과 시간으로 발탄 몸체 애니메이션을 갱신하고 파트 Transform으로 결합 월드 행렬을 다시 계산한다.
void CBody_Valtan::Update(f32_t fTimeDelta)
{
	// 판단 1. 사망 동작도 마지막 자세까지 진행한 뒤 파츠의 로컬 변환과 부모 위치를 합친다.
	if (m_pModelCom)
	{
		m_pModelCom->Update_Animation(fTimeDelta);
	}

	__super::Update_CombinedWorldMatrix(XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr()));
}

// 컨테이너가 확정한 자세를 표본으로 남기고, 실제로 사용할 그룹에 이 몸체를 제출한다.
void CBody_Valtan::Update_Late(f32_t fTimeDelta)
{
	m_ChargeAfterimage.Update(
		fTimeDelta,
		m_pChargeAfterimageEnabled && *m_pChargeAfterimageEnabled,
		m_pModelCom,
		m_CombinedWorldMatrix);

	auto& game = CGameInstance::Get();

	const auto part = static_pointer_cast<CGameObject>(shared_from_this());
	game.Add_RenderObject(RENDERGROUP::NONBLEND, part);

	// 판단 1. 유령 표면은 투명 물체보다 먼저 처리한다. 잔상은 생성이 멈춰도 마지막 표본까지 그린다.
	if (m_hasOpaqueGhostMeshes)
	{
		game.Add_RenderObject(RENDERGROUP::NONLIGHT, part);
	}

	if (m_ChargeAfterimage.Has_Samples())
	{
		game.Add_RenderObject(RENDERGROUP::BLEND, part);
	}

	if (game.Is_ShadowLightEnabled())
	{
		game.Add_RenderObject(RENDERGROUP::SHADOW, part);
	}
}

HRESULT CBody_Valtan::Render()
{
	if (FAILED(Bind_ShaderResources()))
	{
		return E_FAIL;
	}

	for (uint32_t mesh = 0; mesh < m_pModelCom->Get_NumMeshes(); ++mesh)
	{
		// 판단 1. NONLIGHT에서 그릴 유령 표면을 여기서 다시 그리지 않는다.
		if (Is_SourceGhostSurface(m_pModelCom->Get_MaterialSurface(mesh)))
		{
			continue;
		}

		if (FAILED(Bind_MeshResources(mesh)))
		{
			return E_FAIL;
		}

		if (FAILED(m_pShaderCom->Begin(0)))
		{
			return E_FAIL;
		}

		if (FAILED(m_pModelCom->Render(mesh)))
		{
			return E_FAIL;
		}

		// 보조 외곽선은 기존처럼 본체 그리기의 성공 여부에 영향을 주지 않는다.
		(void)Render_CombatHoverMesh(*m_pModelCom, m_pShaderCom, mesh, m_pEmissiveOverride, true);
	}

	return S_OK;
}

HRESULT CBody_Valtan::Render_Group(RENDERGROUP group)
{
	switch (group)
	{
	case RENDERGROUP::NONLIGHT:
		return Render_OpaqueGhost();
	case RENDERGROUP::BLEND:
		m_ChargeAfterimage.Render(m_pModelCom, m_pShaderCom, m_CombinedWorldMatrix);
		return S_OK;
	default:
		return Render();
	}
}

// Renderer.cpp의 CRenderer::Render_Shadow가 그림자 그룹에 제출된 객체에 가상 호출한다. 실패하면 현재 그림자 패스도 실패한다.
HRESULT CBody_Valtan::Render_Shadow()
{
	constexpr uint32_t ANIMATED_SHADOW_PASS = 1u;

	if (FAILED(Bind_ShadowShaderResources()))
	{
		return E_FAIL;
	}

	// 판단 1. 몸체의 그림자도 메시마다 현재 재질과 본 행렬을 바인딩한 자세를 사용한다. 셰이더 입력이나 메시 제출이
	// 실패하면 그 그림자 프레임을 실패로 돌려준다.
	for (uint32_t i = 0; i < m_pModelCom->Get_NumMeshes(); ++i)
	{
		const DEFERRED_MATERIAL_PROFILE Profile =
			Resolve_DeferredMaterialProfile("material.valtan.monster-base.v1", m_pModelCom->Get_MaterialName(i));

		if (FAILED(Bind_DeferredMaterialInputs(*m_pModelCom, m_pShaderCom, i, Profile)) ||
			FAILED(m_pModelCom->Bind_BoneMatrices(m_pShaderCom, "g_BoneMatrices", i)) ||
			FAILED(m_pShaderCom->Begin(
				Is_SourceGhostSurface(m_pModelCom->Get_MaterialSurface(i)) ? 17u : ANIMATED_SHADOW_PASS)) ||
			FAILED(m_pModelCom->Render(i)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

string CBody_Valtan::Get_RenderDiagnostic() const
{
	string status = m_hasOpaqueGhostMeshes ? "NONLIGHT opaque pass 16" : "NONBLEND pass 0";
	status += " | submitted opaque ghost meshes=" + std::to_string(m_iOpaqueGhostDrawCount);

	if (m_pModelCom)
	{
		// 판단 1. 화면에 보이는 몸체를 특정하려고 실제 모델의 메시별 재질 프로그램을 기록한다. 유령 패스 실패가 따로 있으면
		// 같은 진단에 붙여 어느 단계에서 빠졌는지 구분한다.
		for (uint32_t mesh = 0u; mesh < m_pModelCom->Get_NumMeshes(); ++mesh)
		{
			const auto* surface = m_pModelCom->Get_MaterialSurface(mesh);
			status += " | " + m_pModelCom->Get_MaterialName(mesh) +
					  ":program=" + std::to_string(surface ? surface->sourceCharacter.program : 0u);
		}
	}

	if (!m_strOpaqueGhostRenderFailure.empty())
	{
		status += " | " + m_strOpaqueGhostRenderFailure;
	}

	return status;
}

void CBody_Valtan::Reset_ChargeAfterimage()
{
	m_ChargeAfterimage.Reset();
}

// 부모의 돌진 구간에만 새 표본을 만든다. 생성 간격과 남는 시간은 초 단위다.
void CBody_Valtan::Ready_ChargeAfterimage()
{
	CSkeletalAfterimage::SETTINGS chargeSettings;
	// MN_RPBF_00/action420604/stage003의 TrailGhost 원본 값.
	chargeSettings.sampleIntervalSeconds = .1f;
	chargeSettings.sampleLifetimeSeconds = .4f;
	chargeSettings.maxSamples = 8u;
	chargeSettings.capturePoseChanges = true;
	chargeSettings.sourceChannels = true;
	chargeSettings.sourceInitialAlpha = .5f;
	chargeSettings.userAlphaScale = 1.52f; // 요청한 최대 알파는 0.5 × 1.52 = 0.76이다.
	chargeSettings.sourceAlphaHoldSeconds = .1f;
	chargeSettings.sourceColorIntensity = .8f;
	chargeSettings.color = {186.f / 255.f, 186.f / 255.f, 186.f / 255.f, 1.f};
	chargeSettings.endColor = {0.f, 0.f, 0.f, 1.f};
	chargeSettings.ambientStart = chargeSettings.ambientEnd = {0.f, 0.f, 0.f, 1.f};
	(void)m_ChargeAfterimage.Configure(chargeSettings);
}

HRESULT CBody_Valtan::Ready_Components()
{
	// 판단 1. 몸체에는 바이너리 스킨 메시용 셰이더와 생성 인수로 지정한 모델이 모두 필요하다. 하나라도 원형에서 가져오지
	// 못하면 렌더 가능한 몸체로 승인하지 않는다.
	if (FAILED(
			__super::Add_Component(
				m_iPrototypeLevelIndex,
				TEXT("Prototype_Component_Shader_VtxAnimMeshBinary"),
				TEXT("Com_Shader"),
				m_pShaderCom)))
	{
		return E_FAIL;
	}

	if (FAILED(__super::Add_Component(m_iPrototypeLevelIndex, m_strModelPrototypeTag, TEXT("Com_Model"), m_pModelCom)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 공통 행렬은 한 번, 재질과 본 팔레트는 메시마다 교체한다.
HRESULT CBody_Valtan::Bind_ShaderResources()
{
	if (FAILED(__super::Bind_WorldMatrix(m_pShaderCom, "g_WorldMatrix")))
	{
		return E_FAIL;
	}

	auto& game = CGameInstance::Get();

	if (FAILED(game.Bind_Transform(m_pShaderCom, "g_ViewMatrix", D3DTS::VIEW)))
	{
		return E_FAIL;
	}

	if (FAILED(game.Bind_Transform(m_pShaderCom, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	return S_OK;
}

HRESULT CBody_Valtan::Bind_MeshResources(uint32_t mesh)
{
	const DEFERRED_MATERIAL_PROFILE profile =
		Resolve_DeferredMaterialProfile("material.valtan.monster-base.v1", m_pModelCom->Get_MaterialName(mesh));

	if (FAILED(Bind_DeferredMaterialInputs(*m_pModelCom, m_pShaderCom, mesh, profile, m_pEmissiveOverride)))
	{
		return E_FAIL;
	}

	return m_pModelCom->Bind_BoneMatrices(m_pShaderCom, "g_BoneMatrices", mesh);
}

// 패스 16은 본 행렬을 올리기 전에 원본 전방 조명 재질도 연결해야 한다.
HRESULT CBody_Valtan::Render_OpaqueGhost()
{
	constexpr uint32_t SOURCE_GHOST_OPAQUE_PASS = 16u;

	m_iOpaqueGhostDrawCount = 0u;
	HRESULT result = Check_GhostPass(Bind_ShaderResources(), "world/view/projection binding");

	if (FAILED(result))
	{
		return result;
	}

	result = Check_GhostPass(
		CMapAssetRenderUtils::Bind_SourceCharacterForwardLights(m_pShaderCom),
		"scene forward light/fog binding");

	if (FAILED(result))
	{
		return result;
	}

	for (uint32_t i = 0; i < m_pModelCom->Get_NumMeshes(); ++i)
	{
		// 판단 1. 유령 전용 패스는 원본 재질이 유령인 메시만 처리한다. 나머지 몸체까지 여기서 그리면 일반 렌더와 겹치므로
		// 건너뛴다.
		if (!Is_SourceGhostSurface(m_pModelCom->Get_MaterialSurface(i)))
		{
			continue;
		}

		const string label = " mesh=" + std::to_string(i);
		const DEFERRED_MATERIAL_PROFILE profile =
			Resolve_DeferredMaterialProfile("material.valtan.monster-base.v1", m_pModelCom->Get_MaterialName(i));

		result = Check_GhostPass(
			Bind_DeferredMaterialInputs(*m_pModelCom, m_pShaderCom, i, profile, m_pEmissiveOverride),
			"source base material" + label);

		if (FAILED(result))
		{
			return result;
		}

		result = Check_GhostPass(
			m_pModelCom->Bind_SourceCharacterForwardLight(m_pShaderCom, i),
			"source light material" + label);

		if (FAILED(result))
		{
			return result;
		}

		result =
			Check_GhostPass(m_pModelCom->Bind_BoneMatrices(m_pShaderCom, "g_BoneMatrices", i), "bone palette" + label);

		if (FAILED(result))
		{
			return result;
		}

		result =
			Check_GhostPass(m_pShaderCom->Begin(SOURCE_GHOST_OPAQUE_PASS), "native84 opaque variant/pass16" + label);

		if (FAILED(result))
		{
			return result;
		}

		result = Check_GhostPass(m_pModelCom->Render(i), "mesh submission" + label);

		if (FAILED(result))
		{
			return result;
		}

		++m_iOpaqueGhostDrawCount;
		(void)Render_CombatHoverMesh(*m_pModelCom, m_pShaderCom, i, m_pEmissiveOverride, true, true);
	}

	m_strOpaqueGhostRenderFailure.clear();

	return S_OK;
}

// 첫 실패 지점과 원래 HRESULT를 진단에 남긴다. 한 패스를 모두 그린 뒤에만 이전 진단을 비운다.
HRESULT CBody_Valtan::Check_GhostPass(HRESULT result, const string& stage)
{
	if (FAILED(result))
	{
		m_strOpaqueGhostRenderFailure = stage + " failed, HRESULT=" + std::to_string(static_cast<int32_t>(result));
	}

	return result;
}

// 발탄 몸체의 월드 행렬과 그림자 광원의 뷰·투영 행렬을 그림자 패스에 연결한다. 바인딩 실패는 E_FAIL을 반환한다.
HRESULT CBody_Valtan::Bind_ShadowShaderResources()
{
	if (FAILED(__super::Bind_WorldMatrix(m_pShaderCom, "g_WorldMatrix")) ||
		FAILED(CGameInstance::Get().Bind_ShadowLight_ShaderResource(m_pShaderCom, "g_ViewMatrix", D3DTS::VIEW)) ||
		FAILED(CGameInstance::Get().Bind_ShadowLight_ShaderResource(m_pShaderCom, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	return S_OK;
}

HRESULT CBody_Valtan::Initialize_Prototype()
{
	return S_OK;
}

HRESULT CBody_Valtan::Initialize(void* pArg)
{
	if (nullptr == pArg)
	{
		return E_FAIL;
	}

	const auto pDesc = static_cast<BODY_VALTAN_DESC*>(pArg);

	m_pParentState = pDesc->pParentState;
	m_iPrototypeLevelIndex = pDesc->iPrototypeLevelIndex;
	m_strModelPrototypeTag = pDesc->strModelPrototypeTag;

	// 판단 1. 몸체 생성 인수에는 사용할 모델 원형 태그가 있어야 한다. 모델 컴포넌트를 준비한 뒤에야 실제 메시 재질에서
	// 유령 전용 패스의 필요 여부를 알 수 있다.
	if (m_strModelPrototypeTag.empty())
	{
		return E_INVALIDARG;
	}

	m_pEmissiveOverride = pDesc->pEmissiveOverride;
	m_pChargeAfterimageEnabled = pDesc->pChargeAfterimageEnabled;
	Ready_ChargeAfterimage();

	if (FAILED(__super::Initialize(pArg)))
	{
		return E_FAIL;
	}

	if (FAILED(Ready_Components()))
	{
		return E_FAIL;
	}

	// 판단 2. 84번 표면이 하나라도 있으면 Update_Late에서 NONLIGHT 제출을 추가한다.
	for (uint32_t i = 0; i < m_pModelCom->Get_NumMeshes(); ++i)
	{
		m_hasOpaqueGhostMeshes |= Is_SourceGhostSurface(m_pModelCom->Get_MaterialSurface(i));
	}

	/* 발탄 원본 모델의 전방축을 Engine의 LOOK(+Z) 기준에 맞춘다. */
	m_pTransformCom->Rotation(0.f, -90.f, 0.f);

	if (!m_pModelCom->Set_Animation("mesh_idle_battle_1", true))
	{
		m_pModelCom->Set_Animation(0u, true);
	}

	return S_OK;
}

// 발탄 몸체 원형을 초기화해 단독 소유권을 반환한다. 실패하면 진단을 남기고 임시 원형을 해제한다.
unique_ptr<CBody_Valtan> CBody_Valtan::Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto pInstance = unique_ptr<CBody_Valtan>(new CBody_Valtan(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize_Prototype()))
	{
		OutputDebugStringA("[Client][ValtanBody] Create failed.\n");
		return nullptr;
	}

	return pInstance;
}

// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 원형 태그를 찾은 뒤 가상 호출한다. pArg는 이번 인스턴스의 초기화 입력이다.
shared_ptr<CPrototype> CBody_Valtan::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CBody_Valtan>(new CBody_Valtan(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		OutputDebugStringA("[Client][ValtanBody] Clone failed.\n");
		return nullptr;
	}

	return pInstance;
}

NS_END
