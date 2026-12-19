#pragma once

#include "Engine_StdDefines.h"
//Engine 초기화를 하는데 필요한 struct 구조체
#include "Engine_InitTypes.h"
#include <d3d11_1.h>
#include <wrl/client.h>

//Client에서 실질적으로 객체를 그리는데 사용할 장치에 대한 초기화를 수행한다.
//DX11에 대한 장치 초기화를 진행하고 이후 DX12, Vulkan에 대해서도 동일하게 수행한다.

//namespace를 쓰는 것에 대한 이해가 좀 간다. 들여쓰기를 하는 것보다 그냥 namespace
//쪽을 선언하는 것이 들여쓰기를 하지 않아도 되기 때문이다.
NS_BEGIN(Engine)

class _declspec(dllexport) CGraphic_DeviceM
{
public:
	CGraphic_DeviceM();

private:
	~CGraphic_DeviceM();

public:
	//Graphic Device의 초기화 작업, hwnd는 생성되는 윈도우의 창,
	//매개변수로 Client 상에서 hwnd 윈도우 창에 실질적으로 texture2d를 render target view에 넘겨서,
	//그 값 텍스쳐를 실질적으로 화면에 보여지게 하기 위한 작업을 하기 위한 세팅이 필요하다.
	//외부 client에서 사용할 Device를 넘겨주기 위해서 &로 받아서 장치에 대한 초기화를 시킨다.
	//그렇다면 이거를 왜 Engine에서 해야 하는 걸까? RHI를 사용한다고 가정을 하면, Client는 결국에
	//하나의 RHI를 통해서 Render Call을 제출해야 하는 건데, 그러면 Client가 해당 객체들을 들고 있을 이유가 없잖아

	//hwnd는 왜 &로 안 받지? 어차피 값으로 넘겨줘도 동일한 핸들을 가리키기 때문인가? hwnd로 윈도우 창을 넘기고,
	//그 hwnd 즉, 생성하려고 하는 윈도우 창을 기준으로 window 창의 size x y를 설정하고,
	//그 사이즈에 정해진 창을 기준으로, 텍스쳐를 그리는 게 목적이고, 텍스쳐는 device의 d3d11texture2d라는 객체를
	//생성해서, 그 객체에 색을 칠하고 render target view라는 자원을 생성해서 해당 객체에 바인딩을 시켜고,
	//해당 render target view를 swap chain이라고 하는 dx11에서 제공하는 객체의 present 함수에 매개변수로 넘겨줘서,
	//실질적으로 화면에 그리는 원리이다. 그리고 Render의 첫 프레임 기준으로는 clear render target view 함수를
	//호출해서, 해당 render target을 clear 초기화하는 역할도 수행을 한다.
	HRESULT Initialize(const ENGINE_DESC& desc);

	//백버퍼 초기화
	//설정한 RGBA 색상을 받아서, 백버퍼의 색상으로 설정한다.
	HRESULT Clear_BackBuffer_View(f32_t fColor);
	//준비된 깊이, 스텐실 버퍼를 1/0으로 지운다. 1/0이 의미하는 바가 정확하게 뭘까?
	HRESULT Clear_DepthStencil_View();

private:
	//스왑체인은 백버퍼가 필요하기 때문에, 백버퍼를 생성하기 위한 정보를 제공한다.
	HRESULT Ready_SwapChain(const ENGINE_DESC& desc);
	HRESULT Ready_BackBufferRTV();
	HRESULT Ready_DepthStencilView();

private:
	//DX11 Com 객체
	//후면 버퍼와 전면 버퍼를 교환하는 방식으로 보여준다.
	Microsoft::WRL::ComPtr<IDXGISwapChain> m_pSwapChain{};

	//메모리 할당(정점 버퍼, 인덱스 버퍼, 텍스쳐 로드, 셰이더 객체를 생성)
	//Com객체의 생성과 관련된 역할을 수행하고, 멀티 스레드에서 사용 가능하다.
	Microsoft::WRL::ComPtr<ID3D11Device> m_pDevice{};
	Microsoft::WRL::ComPtr<ID3D11DeviceContext> m_pDeviceContext{};

	Microsoft::WRL::ComPtr<ID3D11Texture2D> m_pTexture2D{};
	Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_pRTV = {};
	Microsoft::WRL::ComPtr<ID3D11DepthStencilView> m_pDepthStencilView{};
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_pShaderResourceView{};

public:
	unique_ptr<CGraphic_DeviceM> Create();
};

NS_END
