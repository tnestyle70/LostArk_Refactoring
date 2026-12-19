#pragma once

#include "Loading.h"

NS_BEGIN(Engine)
class DATA_JSON_VALUE;
NS_END

NS_BEGIN(Client)

// 첫 로딩 화면을 열기 전에 STATIC에 등록한다. 각 레벨은 같은 상대 경로로 텍스처를 복제한다.
class CLoading_UI final : public CLoading
{
public:
	static HRESULT Ready_Prototypes(const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext);

private:
	static HRESULT Ready_LayoutTextures(
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext,
		const Engine::DATA_JSON_VALUE& slots);
	static HRESULT Ready_Backgrounds(const ComPtr<ID3D11Device>& pDevice, const ComPtr<ID3D11DeviceContext>& pContext);
	static HRESULT Ready_Texture(
		const ComPtr<ID3D11Device>& pDevice,
		const ComPtr<ID3D11DeviceContext>& pContext,
		const wstring_t& relativePath);
};

NS_END
