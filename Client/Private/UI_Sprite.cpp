// CUIObject의 화면 좌표·Transform에 이미지와 caption 렌더를 더한다.
#include "UI_Sprite.h"

// 렌더 그룹 등록·viewport·caption 그리기와 컷신 UI 차단 상태를 사용한다.
#include "GameInstance.h"
#include "UIInputRouter.h"

NS_BEGIN(Client)

// Create가 장치 참조를 CUIObject로 전달한다.
CUI_Sprite::CUI_Sprite(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CUIObject{pDevice, pContext}
{
}

// 멤버 smart pointer와 기반 클래스가 각 참조를 자동 해제한다.
CUI_Sprite::~CUI_Sprite()
{
}

// Layer에서 갱신한 표시 상태에 따라 정렬할 목록을 정한다. 실제 그리기는 Renderer가 정렬한 뒤 진행한다.
void CUI_Sprite::Update_Late(f32_t fTimeDelta)
{
	if (!m_bVisible)
	{
		return;
	}

	const auto eGroup = m_bScenePresentation ? RENDERGROUP::SCENE_UI : RENDERGROUP::UI;
	CGameInstance::Get().Add_RenderObject(eGroup, static_pointer_cast<CGameObject>(shared_from_this()));
}

// 큐에 들어온 이후에도 컷신이 시작되거나 화면 구성이 바뀔 수 있다.
HRESULT CUI_Sprite::Render()
{
	// 판단 1. 숨긴 객체는 정상적으로 건너뛴다. 컷신 자체가 그리는 오버레이는 유지한다.
	if (!m_bVisible || (!m_bCinematicOverlay && CUIInputRouter::Get().Is_CinematicSuppressed()))
	{
		return S_OK;
	}

	const auto vViewport = CGameInstance::Get().Get_ViewportSize();

	// 판단 2. 캡션은 Initialize에서 이미지 컴포넌트를 만들지 않았다.
	if (!m_strCaption.empty())
	{
		return Render_Caption(vViewport);
	}

	// 판단 3. 기준 해상도에서 계산한 사각형을 새 뷰포트의 위치와 크기로 맞춘다.
	if (vViewport.x != m_vAppliedViewport.x || vViewport.y != m_vAppliedViewport.y)
	{
		Apply_Transform();
	}

	// 판단 4. 공유 셰이더에 이 객체의 값을 먼저 지정한다. 한 단계라도 실패하면 이전 값으로 그리지 않는다.
	if (FAILED(Bind_ShaderResources()))
	{
		return E_FAIL;
	}

	if (FAILED(m_pVIBufferCom->Bind_Resources()))
	{
		return E_FAIL;
	}

	// Shader_VtxTex의 두 패스는 같은 픽셀 함수를 쓰고 목적지 색과 합치는 방법이 다르다.
	const uint32_t iPassIndex = m_bAdditive ? 3u : 2u;

	if (FAILED(m_pShaderCom->Begin(iPassIndex)))
	{
		return E_FAIL;
	}

	if (FAILED(m_pVIBufferCom->Render()))
	{
		return E_FAIL;
	}

	return S_OK;
}

HRESULT CUI_Sprite::Render_Group(const RENDERGROUP eGroup)
{
	const HRESULT hrResult = Render();

	// 판단 1. 장면 연출용 이미지 하나가 실패해도 나머지 연출을 계속한다.
	// Set_Visible에서 다시 켜지 못하도록 기록하고 뷰를 새로 만들 때까지 제외한다.
	if (FAILED(hrResult) && eGroup == RENDERGROUP::SCENE_UI)
	{
		m_bScenePresentationFailed = true;
		m_bVisible = false;
		OutputDebugStringA("Scene presentation UI sprite failed; isolated until the view is recreated.\n");
		return S_OK;
	}

	return hrResult;
}

// view가 문서 기준 중심·크기를 바꾸면 즉시 Transform에 반영한다.
void CUI_Sprite::Set_Rect(f32_t fCenterX, f32_t fCenterY, f32_t fSizeX, f32_t fSizeY)
{
	m_fX = fCenterX;
	m_fY = fCenterY;
	m_fSizeX = fSizeX;
	m_fSizeY = fSizeY;

	Apply_Transform();
}

// 아래 표현 setter는 view가 정한 값을 보관하고 Render의 shader 바인딩에서 사용한다.
void CUI_Sprite::Set_Tint(const float4_t& vTint)
{
	m_vTint = vTint;
}

void CUI_Sprite::Set_TintMultiplier(const float4_t& vTintMultiplier)
{
	m_vTintMultiplier = vTintMultiplier;
}

void CUI_Sprite::Set_FlipX(bool_t bFlipX)
{
	m_bFlipX = bFlipX;
}

void CUI_Sprite::Set_Additive(bool_t bAdditive)
{
	m_bAdditive = bAdditive;
}

void CUI_Sprite::Set_FillRatio(f32_t fFillRatio)
{
	m_fFillRatio = fFillRatio;
}

void CUI_Sprite::Set_ArcRatio(f32_t fArcRatio)
{
	m_fArcRatio = fArcRatio;
}

void CUI_Sprite::Set_UVWindow(const float2_t& vOffset, const float2_t& vScale)
{
	m_vUVOffset = vOffset;
	m_vUVScale = vScale;
}

void CUI_Sprite::Set_UVRotation(f32_t fRadians, f32_t fAspect)
{
	m_fUVRotation = fRadians;
	m_fUVAspect = fAspect > 0.f ? fAspect : 1.f;
}

void CUI_Sprite::Set_Rotation(f32_t fDegrees)
{
	if (m_fRotationDeg == fDegrees)
	{
		return;
	}

	m_fRotationDeg = fDegrees;
	Apply_Transform();
}

// SCENE_UI에서 실패한 sprite는 true 요청으로도 다시 보이지 않는다.
void CUI_Sprite::Set_Visible(bool_t bVisible)
{
	m_bVisible = bVisible && !m_bScenePresentationFailed;
}

void CUI_Sprite::Set_CinematicOverlay(bool_t bOverlay)
{
	m_bCinematicOverlay = bOverlay;
}

void CUI_Sprite::Set_ScenePresentation(bool_t bEnabled)
{
	m_bScenePresentation = bEnabled;
}

// SRV의 COM 참조를 보유한다. nullptr면 다음 Render에서 원래 Texture Component를 사용한다.
void CUI_Sprite::Set_Texture(ComPtr<ID3D11ShaderResourceView> pOverrideSRV)
{
	m_pOverrideTextureSRV = pOverrideSRV;
}

// Render가 전달한 현재 뷰포트에 맞춰 글자를 배치한다. 화면의 가로세로 비율이 달라도 글자 비율은 유지한다.
HRESULT CUI_Sprite::Render_Caption(const float2_t& vViewport)
{
	auto& Game = CGameInstance::Get();

	const auto vMeasured = Game.Measure_Text(m_strCaptionFont, m_strCaption.c_str());

	// 판단 1. 글자 높이로 나눠 배율을 구하므로 측정할 수 없는 문자열은 그리지 않는다.
	if (vMeasured.y <= 0.f)
	{
		return E_FAIL;
	}

	const f32_t fScaleX = vViewport.x / m_vReferenceResolution.x;
	const f32_t fScaleY = vViewport.y / m_vReferenceResolution.y;
	const f32_t fScale = m_fSizeY * 0.6f / vMeasured.y * (std::min)(fScaleX, fScaleY);
	Game.Draw_Text(
		m_strCaptionFont,
		m_strCaption.c_str(),
		{m_fX * fScaleX, m_fY * fScaleY},
		Colors::White,
		0.f,
		{0.5f, 0.5f},
		fScale);

	return S_OK;
}

// Render가 행렬·이미지·색·UV를 Shader_VtxTex에 전달한다. 실패하면 Draw로 진행하지 않는다.
HRESULT CUI_Sprite::Bind_ShaderResources()
{
	// 판단 1. 월드 행렬은 사각형의 위치와 크기를 담고 직교 투영은 현재 화면의 픽셀 단위를 클립 좌표로 옮긴다.
	if (FAILED(m_pTransformCom->Bind_ShaderResource(m_pShaderCom, "g_WorldMatrix")) ||
		FAILED(__super::Bind_ShaderResource(m_pShaderCom, "g_ViewMatrix", D3DTS::VIEW)))
	{
		return E_FAIL;
	}

	const auto vViewport = CGameInstance::Get().Get_ViewportSize();

	float4x4_t matProjection{};

	XMStoreFloat4x4(&matProjection, XMMatrixOrthographicLH(vViewport.x, vViewport.y, 0.f, 1.f));

	if (FAILED(m_pShaderCom->Bind_Matrix("g_ProjMatrix", &matProjection)))
	{
		return E_FAIL;
	}

	// 판단 2. Set_Texture가 지정한 뷰를 우선한다. 지정이 풀리면 원형에서 복제한 첫 이미지로 돌아온다.
	if (nullptr != m_pOverrideTextureSRV)
	{
		if (FAILED(m_pShaderCom->Bind_Texture("g_Texture", m_pOverrideTextureSRV)))
		{
			return E_FAIL;
		}
	}
	else if (FAILED(m_pTextureCom->Bind_ShaderResource(m_pShaderCom, "g_Texture", 0)))
	{
		return E_FAIL;
	}

	return Bind_SpriteParameters();
}

// 복제된 셰이더가 Effect를 공유하므로 기본값도 매번 지정한다. 이전 스프라이트의 UV와 색이 남으면 안 된다.
HRESULT CUI_Sprite::Bind_SpriteParameters()
{
	// 원래 RGBA와 화면 소유자의 배율을 성분별로 곱해 최종 색을 만든다.
	const float4_t vEffectiveTint = float4_t(
		m_vTint.x * m_vTintMultiplier.x,
		m_vTint.y * m_vTintMultiplier.y,
		m_vTint.z * m_vTintMultiplier.z,
		m_vTint.w * m_vTintMultiplier.w);

	// 판단 1. PS_MAIN_UI가 색과 마스크에 사용할 값부터 묶는다. HLSL bool에는 32비트 값을 보낸다.
	const int32_t iFlipX = m_bFlipX ? 1 : 0;

	if (FAILED(m_pShaderCom->Bind_RawValue("g_TintColor", &vEffectiveTint, sizeof(vEffectiveTint))) ||
		FAILED(m_pShaderCom->Bind_RawValue("g_FlipX", &iFlipX, sizeof(iFlipX))) ||
		FAILED(m_pShaderCom->Bind_RawValue("g_FillRatio", &m_fFillRatio, sizeof(m_fFillRatio))) ||
		FAILED(m_pShaderCom->Bind_RawValue("g_ArcRatio", &m_fArcRatio, sizeof(m_fArcRatio))))
	{
		return E_FAIL;
	}

	// 판단 2. 텍스처 안에서 읽을 영역과 회전을 한 세트로 설정한다.
	if (FAILED(m_pShaderCom->Bind_RawValue("g_UVOffset", &m_vUVOffset, sizeof(m_vUVOffset))) ||
		FAILED(m_pShaderCom->Bind_RawValue("g_UVScale", &m_vUVScale, sizeof(m_vUVScale))) ||
		FAILED(m_pShaderCom->Bind_RawValue("g_UVRotation", &m_fUVRotation, sizeof(m_fUVRotation))) ||
		FAILED(m_pShaderCom->Bind_RawValue("g_UVAspect", &m_fUVAspect, sizeof(m_fUVAspect))))
	{
		return E_FAIL;
	}

	return S_OK;
}

// Set_Rect·Set_Rotation·viewport 변경이 문서 좌표를 화면 중심 기준 Transform으로 바꾼다.
void CUI_Sprite::Apply_Transform()
{
	const auto vViewport = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = m_vReferenceResolution.x > 0.f ? vViewport.x / m_vReferenceResolution.x : 1.f;
	const f32_t fScaleY = m_vReferenceResolution.y > 0.f ? vViewport.y / m_vReferenceResolution.y : 1.f;

	m_vAppliedViewport = vViewport;
	// 폭이 0이었던 축도 다시 커질 수 있도록 이전 축을 정규화하지 않고 크기부터 재구성한다.
	m_pTransformCom->Set_State(STATE::RIGHT, XMVectorSet(m_fSizeX * fScaleX, 0.f, 0.f, 0.f));
	m_pTransformCom->Set_State(STATE::UP, XMVectorSet(0.f, m_fSizeY * fScaleY, 0.f, 0.f));
	m_pTransformCom->Set_State(STATE::LOOK, XMVectorSet(0.f, 0.f, 1.f, 0.f));
	// 화면 Y는 아래로 증가하므로 시계 방향 degree를 +Z축의 음수 회전으로 바꾼다.
	m_pTransformCom->Rotation(XMVectorSet(0.f, 0.f, 1.f, 0.f), -m_fRotationDeg);
	m_pTransformCom->Set_State(
		STATE::POSITION,
		XMVectorSet(m_fX * fScaleX - vViewport.x * 0.5f, -m_fY * fScaleY + vViewport.y * 0.5f, 0.f, 1.f));
}

// MainApp이 등록할 원형은 여기서 별도 Component를 만들지 않는다.
HRESULT CUI_Sprite::Initialize_Prototype()
{
	return S_OK;
}

// Clone이 넘긴 UI_SPRITE_DESC의 위치·크기와 이미지 또는 캡션을 준비한다. 설명자가 없으면 E_INVALIDARG를 반환하고 기반 Transform 또는 이미지 컴포넌트 준비에 실패하면 E_FAIL을 돌려준다.
HRESULT CUI_Sprite::Initialize(void* pArg)
{
	if (nullptr == pArg)
	{
		return E_INVALIDARG;
	}

	auto pDesc = static_cast<UI_SPRITE_DESC*>(pArg);

	m_strTextureTag = pDesc->strTextureTag;
	m_vReferenceResolution = pDesc->referenceResolution;
	m_strCaption = pDesc->caption;
	m_strCaptionFont = pDesc->captionFont;

	if (FAILED(__super::Initialize(pDesc)))
	{
		return E_FAIL;
	}

	// 판단 1. 캡션은 Render_Caption에서 폰트로 그린다. 이미지를 그릴 때만 세 컴포넌트가 필요하다.
	if (m_strCaption.empty() && FAILED(Ready_Components()))
	{
		return E_FAIL;
	}

	return S_OK;
}

// Initialize가 이미지 원형과 공용 셰이더, 사각형 버퍼를 각각 복제한다.
HRESULT CUI_Sprite::Ready_Components()
{
	// 판단 1. 화면마다 다른 이미지 태그는 설명자에서 받는다. 뒤의 두 컴포넌트는 UI 전체가 같은 원형을 쓴다.
	if (FAILED(__super::Add_Component(ETOUI(LEVEL::STATIC), m_strTextureTag, TEXT("Com_Texture"), m_pTextureCom)))
	{
		return E_FAIL;
	}

	// UI용 pass가 있는 공용 Shader Component를 복제한다.
	if (FAILED(
			__super::Add_Component(
				ETOUI(LEVEL::STATIC),
				TEXT("Prototype_Component_Shader_VtxTex"),
				TEXT("Com_Shader"),
				m_pShaderCom)))
	{
		return E_FAIL;
	}

	// 이미지를 그릴 사각형 정점·인덱스 버퍼를 복제한다.
	if (FAILED(
			__super::Add_Component(
				ETOUI(LEVEL::STATIC),
				TEXT("Prototype_Component_VIBuffer_Rect"),
				TEXT("Com_VIBuffer"),
				m_pVIBufferCom)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// CMainApp::Ready_Prototype_For_Static(MainApp.cpp)이 UI 스프라이트 원형을 등록한다. 초기화 실패를 알리고 nullptr를 반환해 등록을 막는다.
unique_ptr<Client::CUI_Sprite> CUI_Sprite::Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto pInstance = unique_ptr<CUI_Sprite>(new CUI_Sprite(pDevice, pContext));

	// 판단 1. 초기화를 마친 원형만 등록할 수 있다.
	if (FAILED(pInstance->Initialize_Prototype()))
	{
		MSG_BOX("Failed to Created : CUI_Sprite");
		return nullptr;
	}

	return move(pInstance);
}

// 원형을 복사한 뒤 UI_SPRITE_DESC를 적용한다. 초기화 실패는 진단 후 nullptr로 전달해 레이어가 불완전한 스프라이트를 보관하지 않게 한다.
// 가상 호출 위치 · CPrototype_Manager::Clone_Prototype(Prototype_Manager.cpp)이 UI 스프라이트 태그의 원형을 찾으면 이 구현을 호출한다.
shared_ptr<CPrototype> CUI_Sprite::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CUI_Sprite>(new CUI_Sprite(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		MSG_BOX("Failed to Cloned : CUI_Sprite");
		return nullptr;
	}

	return pInstance;
}

NS_END
