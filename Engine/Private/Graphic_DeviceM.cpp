#include "Graphic_DeviceM.h"

// 학습용 장치 객체의 COM 멤버를 빈 상태로 시작한다. 실제 게임 시작은 Graphic_Device.cpp의 CGraphic_Device를 사용한다.
Engine::CGraphic_DeviceM::CGraphic_DeviceM()
{
}

// 학습용 장치 객체가 가진 뷰·텍스처·스왑체인·D3D 문맥 참조는 각 ComPtr의 소멸로 해제된다.
// 호출 위치 · Graphic_DeviceM.cpp가 제품 빌드에서 제외되어 실제 장치를 생성·해제하는 제품 소유자는 확인되지 않는다. 학습용 객체가 소멸할 때 이 본문을 사용한다.
Engine::CGraphic_DeviceM::~CGraphic_DeviceM()
{
}

// 학습본의 장치 준비 진입점이다. 설명자의 드라이버 종류로 D3D11 장치를 만들고 성공하면 같은 창에 대한 스왑체인 준비를 이어간다.
// 호출 위치 · Graphic_DeviceM.cpp는 Engine 프로젝트의 제품 빌드에서 제외된 학습본이다. 제품 초기화는 CGameInstance::Initialize_Engine에서 CGraphic_Device를 생성한다.
HRESULT Engine::CGraphic_DeviceM::Initialize(const ENGINE_DESC& desc)
{
	// 판단 1. 학습본의 장치 준비 진입점이다. 설명자의 드라이버 종류로 D3D11 장치를 만들고 성공하면 같은 창에 대한 스왑체인 준비를 이어간다.
	if (m_pDevice)
	{
		return E_UNEXPECTED;
	}

	if (!desc.hWnd || !desc.iWinSizeX || !desc.iWinSizeY ||
		(desc.eWinMode != WINMODE::WIN && desc.eWinMode != WINMODE::FULL))
	{
		return E_INVALIDARG;
	}

	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> context;
	const HRESULT hr = D3D11CreateDevice(
		nullptr,
		desc.eDriverType,
		nullptr,
		0,
		nullptr,
		0,
		D3D11_SDK_VERSION,
		device.GetAddressOf(),
		nullptr,
		context.GetAddressOf());

	if (FAILED(hr))
	{
		return hr;
	}

	m_pDevice = device;

	const HRESULT swapResult = Ready_SwapChain(desc);

	if (FAILED(swapResult))
	{
		m_pDevice.Reset();
		return swapResult;
	}

	m_pDeviceContext = context;

	return S_OK;
}

// Initialize가 준비한 장치에서 DXGI 팩터리를 찾아 desc의 출력 창·픽셀 크기와 창 모드로 스왑체인을 만든다.
// 호출 위치 · Graphic_DeviceM.cpp의 CGraphic_DeviceM::Initialize.
HRESULT Engine::CGraphic_DeviceM::Ready_SwapChain(const ENGINE_DESC& desc)
{
	ComPtr<IDXGIDevice> dxgiDevice;

	// 판단 1. Initialize가 준비한 장치에서 DXGI 팩터리를 찾아 desc의 출력 창·픽셀 크기와 창 모드로 스왑체인을 만든다.
	if (FAILED(m_pDevice.As(&dxgiDevice)))
	{
		return E_FAIL;
	}

	ComPtr<IDXGIAdapter> adapter;

	if (FAILED(dxgiDevice->GetAdapter(adapter.GetAddressOf())))
	{
		return E_FAIL;
	}

	ComPtr<IDXGIFactory> factory;

	if (FAILED(adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf()))))
	{
		return E_FAIL;
	}

	DXGI_SWAP_CHAIN_DESC swapDesc{};
	swapDesc.BufferDesc.Width = desc.iWinSizeX;
	swapDesc.BufferDesc.Height = desc.iWinSizeY;
	swapDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	swapDesc.SampleDesc.Count = 1;
	swapDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	swapDesc.BufferCount = 1;
	// 설명자에서 받은 창과 출력 모드를 DXGI에 전달한다.
	swapDesc.OutputWindow = desc.hWnd;
	swapDesc.Windowed = desc.eWinMode == WINMODE::WIN;
	swapDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

	ComPtr<IDXGISwapChain> swapChain;
	HRESULT hr = factory->CreateSwapChain(m_pDevice.Get(), &swapDesc, swapChain.GetAddressOf());

	if (FAILED(hr))
	{
		return hr;
	}

	hr = factory->MakeWindowAssociation(desc.hWnd, DXGI_MWA_NO_ALT_ENTER);

	if (FAILED(hr))
	{
		return hr;
	}

	m_pSwapChain = swapChain;

	return S_OK;
}
