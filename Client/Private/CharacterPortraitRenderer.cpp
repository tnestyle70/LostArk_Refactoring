#include "CharacterPortraitRenderer.h"
#include "Client_StdDefines.h"
#include "Character.h"
#include "GameInstance.h"
#include "Model.h"

static constexpr f32_t PORTRAIT_NEAR = 0.05f;
static constexpr f32_t PORTRAIT_FAR = 100.f;

NS_BEGIN(Client)
// 생성 인자 pDevice로 m_pDevice를 초기화한다. 이후 메서드는 이 멤버를 통해 대상에 접근한다.
// 생성 위치 · CAvatarBookWindowView::CAvatarBookWindowView(AvatarBookWindowView.cpp), CCharacterInfoWindowView::CCharacterInfoWindowView(CharacterInfoWindowView.cpp), CCharacterSelectWindowView::Render_Portraits(CharacterSelectWindowView.cpp)에서 이 형식의 소유 객체를 생성한다.
CCharacterPortraitRenderer::CCharacterPortraitRenderer(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: m_pDevice{pDevice}, m_pContext{pContext}
{
}

// 직접 호출 · CAvatarBookWindowView::Render_Portrait(AvatarBookWindowView.cpp)
// Camera.fYawDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
HRESULT CCharacterPortraitRenderer::Render(
	const shared_ptr<CCharacter>& pCharacter,
	const uint32_t iWidth,
	const uint32_t iHeight,
	const CAMERA& Camera,
	const uint32_t iAvatarOverrideKinds,
	const uint32_t iAvatarHiddenKinds)
{
	// 판단 1. pCharacter의 멤버 Get_Transform에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pCharacter || nullptr == pCharacter->Get_Transform())
	{
		return S_FALSE;
	}

	if (0 == iWidth || 0 == iHeight || FAILED(Ensure_Target(iWidth, iHeight)))
	{
		return E_FAIL;
	}

	/* Camera parked in front of the character (its own LOOK axis, turned by the yaw), so the
	portrait faces the viewer no matter where the character stands or looks in the world. */
	const shared_ptr<CTransform> pTransform = pCharacter->Get_Transform();
	const vector_t vPosition = pTransform->Get_State(STATE::POSITION);
	vector_t vLook = XMVector3Normalize(XMVectorSetY(pTransform->Get_State(STATE::LOOK), 0.f));

	if (XMVector3Equal(vLook, XMVectorZero()))
	{
		vLook = XMVectorSet(0.f, 0.f, 1.f, 0.f);
	}

	const vector_t vDirection =
		XMVector3TransformNormal(vLook, XMMatrixRotationY(XMConvertToRadians(Camera.fYawDegrees)));
	const vector_t vUp = XMVectorSet(0.f, 1.f, 0.f, 0.f);

	/* Screen-right of a level camera looking back at the character (left-handed: up x forward). */
	const vector_t vShift =
		XMVectorScale(XMVector3Normalize(XMVector3Cross(vUp, XMVectorNegate(vDirection))), Camera.fLateralOffset);
	const vector_t vEye =
		XMVectorSetW(vPosition + vDirection * Camera.fDistance + vUp * Camera.fEyeHeight + vShift, 1.f);
	const vector_t vAt = XMVectorSetW(vPosition + vUp * Camera.fLookHeight + vShift, 1.f);

	float4x4_t ViewMatrix{};
	float4x4_t ProjectionMatrix{};

	XMStoreFloat4x4(&ViewMatrix, XMMatrixLookAtLH(vEye, vAt, vUp));
	XMStoreFloat4x4(
		&ProjectionMatrix,
		XMMatrixPerspectiveFovLH(
			XMConvertToRadians(Camera.fFovDegrees),
			static_cast<f32_t>(iWidth) / static_cast<f32_t>(iHeight),
			PORTRAIT_NEAR,
			PORTRAIT_FAR));

	/* Drawing is the renderer's: it runs this callback against the same G-buffer and the same
	lighting the world uses, which is the only way a portrait stays on the field's look as
	material programs are added. Pass 0 is the world pass, so CPart_Body and CPart_Equipment
	select each mesh's own material exactly as they do in the field. */
	const weak_ptr<CCharacter> pSubject = pCharacter;

	return CGameInstance::Get().Request_Portrait(
		m_pRTV,
		iWidth,
		iHeight,
		ViewMatrix,
		ProjectionMatrix,
		[pSubject, iAvatarOverrideKinds, iAvatarHiddenKinds]() -> HRESULT
		{
			const shared_ptr<CCharacter> pLocked = pSubject.lock();

			// 판단 2. pLocked의 멤버 Render_PreviewParts에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (nullptr == pLocked)
			{
				return S_FALSE;
			}

			return pLocked->Render_PreviewParts(0u, 0u, iAvatarOverrideKinds, iAvatarHiddenKinds);
		},
		[pSubject,
		 iAvatarOverrideKinds,
		 iAvatarHiddenKinds](RENDERGROUP group, ID3D11BlendState* pCoverageBlend) -> HRESULT
		{
			const shared_ptr<CCharacter> pLocked = pSubject.lock();

			if (nullptr == pLocked)
			{
				return S_FALSE;
			}

			return pLocked
				->Render_PreviewParts(0u, 0u, iAvatarOverrideKinds, iAvatarHiddenKinds, group, pCoverageBlend);
		});
}

// pModel가 null인 경우 false를 반환한다. pModel->Get_BoneMatrix에 pBoneName를 인자로 전달한다.
bool_t CCharacterPortraitRenderer::Try_Measure_EyeHeight(const CCharacter& Character, f32_t& fOutMetres)
{
	const shared_ptr<Engine::CModel> pModel = Character.Get_BodyModel();

	// 판단 1. pModel의 멤버 Has_Bone에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pModel)
	{
		return false;
	}

	static constexpr const char_t* EYE_BONE_NAMES[] = {"b_fc_l_eye_ani", "b_fc_r_eye_ani"};
	f32_t fSum = 0.f;
	int32_t iFound = 0;

	for (const char_t* pBoneName : EYE_BONE_NAMES)
	{
		if (!pModel->Has_Bone(pBoneName))
		{
			continue;
		}

		const f32_t fY = XMVectorGetY(pModel->Get_BoneMatrix(pBoneName).r[3]);

		// 판단 2. fY가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(fY) || fY <= 0.f)
		{
			continue;
		}

		fSum += fY;
		++iFound;
	}

	const f32_t fScale = Character.Get_PresentationScale();

	if (0 == iFound || !std::isfinite(fScale) || fScale <= 0.f)
	{
		return false;
	}

	fOutMetres = fSum / static_cast<f32_t>(iFound) * fScale;

	return true;
}

// 호출 위치 · CCharacterPortraitRenderer::Render
// D3D 장치에서 2D 텍스처를 만들고 결과를 m_pTexture에 보관한다. 생성 설명에는 ColorDesc를 사용한다.
HRESULT CCharacterPortraitRenderer::Ensure_Target(const uint32_t iWidth, const uint32_t iHeight)
{
	if (nullptr != m_pRTV && iWidth == m_iWidth && iHeight == m_iHeight)
	{
		return S_OK;
	}

	m_pSRV.Reset();
	m_pRTV.Reset();
	m_pTexture.Reset();
	m_iWidth = 0;
	m_iHeight = 0;

	/* Colour only: the depth the portrait needs belongs to the engine G-buffer it borrows. */
	D3D11_TEXTURE2D_DESC ColorDesc{};
	ColorDesc.Width = iWidth;
	ColorDesc.Height = iHeight;
	ColorDesc.MipLevels = 1;
	ColorDesc.ArraySize = 1;
	ColorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	ColorDesc.SampleDesc.Count = 1;
	ColorDesc.Usage = D3D11_USAGE_DEFAULT;
	ColorDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

	// 판단 1. m_iWidth 갱신은 CreateTexture2D 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (FAILED(m_pDevice->CreateTexture2D(&ColorDesc, nullptr, &m_pTexture)) ||
		FAILED(m_pDevice->CreateRenderTargetView(m_pTexture.Get(), nullptr, &m_pRTV)) ||
		FAILED(m_pDevice->CreateShaderResourceView(m_pTexture.Get(), nullptr, &m_pSRV)))
	{
		return E_FAIL;
	}

	m_iWidth = iWidth;
	m_iHeight = iHeight;

	return S_OK;
}
NS_END
