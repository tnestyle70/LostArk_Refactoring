#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

class CCharacter;

/* Off-screen character portrait shared by the character info window, the avatar book and the MVP
award page: the replicated character's own parts drawn a second time into an owned render target
with a camera parked in front of the character. This class owns the target and the camera only;
the draw itself is a request the engine runs through the world's own deferred path, so the
portrait carries the same materials and lighting the field does. The window shows the target
through a CUILayoutRuntime slot (Set_SlotTextureSRV). Nothing about the character itself changes;
an avatar kind mask can hide avatar pieces for this draw only. */
class CCharacterPortraitRenderer final
{
public:
	// PlayerWindowLifecycle.cpp의 CPlayerWindowSet::Render_ColosseumTransferPortrait에서 fDistance·fEyeHeight 필드에 값을 기록한다.
	// CharacterPortraitRenderer.cpp의 CCharacterPortraitRenderer::Render에서 fLookHeight 값을 읽는다.
	struct CAMERA
	{
		f32_t fDistance = 3.2f; /* metres in front of the character */
		f32_t fEyeHeight = 1.05f;
		f32_t fLookHeight = 0.95f;
		f32_t fFovDegrees = 35.f;
		f32_t fYawDegrees = 0.f; /* extra turn around the up axis (0 = facing the camera) */
		/* Metres the whole camera slides along screen-right (eye and target together). 0 keeps the
		character on the view axis; a negative value moves the character to the right of the frame. */
		f32_t fLateralOffset = 0.f;
	};

public:
	/* Queues the portrait for this frame's Draw, which fills it before the world pass. Call it
	after CGameInstance::Render_Begin and before CGameInstance::Render; the UI sprites sample the
	target later in that same world render. S_FALSE when there is nothing to draw. */
public:
	CCharacterPortraitRenderer(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	// CCharacterPortraitRenderer의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	~CCharacterPortraitRenderer() = default;

	// 대표 호출 위치 · MvpResultView.cpp의 CMvpResultView::Render_Portraits (반환값을 hResult에 저장)
	HRESULT Render(
		const shared_ptr<CCharacter>& pCharacter,
		uint32_t iWidth,
		uint32_t iHeight,
		const CAMERA& Camera,
		uint32_t iAvatarOverrideKinds,
		uint32_t iAvatarHiddenKinds);
	// 대표 호출 위치 · MvpResultView.cpp의 CMvpResultView::Render_Portraits
	// 이 객체에 저장된 m_pSRV 값을 반환한다.
	ComPtr<ID3D11ShaderResourceView> Get_SRV() const
	{
		return m_pSRV;
	}
	/* World height in metres of the character's eyes (rig eye bones times its presentation scale),
	for framings that follow the model instead of assuming one body height. False without a body
	model or eye bones. */
	// 대표 호출 위치 · ColosseumLoadingView.h의 CColosseumLoadingView::Submit_Portraits
	static bool_t Try_Measure_EyeHeight(const CCharacter& Character, f32_t& fOutMetres);

private:
	// 호출 위치 · CharacterPortraitRenderer.cpp의 CCharacterPortraitRenderer::Render
	HRESULT Ensure_Target(uint32_t iWidth, uint32_t iHeight);

private:
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	ComPtr<ID3D11Texture2D> m_pTexture;
	ComPtr<ID3D11RenderTargetView> m_pRTV;
	ComPtr<ID3D11ShaderResourceView> m_pSRV;
	uint32_t m_iWidth = 0;
	uint32_t m_iHeight = 0;

};

NS_END
