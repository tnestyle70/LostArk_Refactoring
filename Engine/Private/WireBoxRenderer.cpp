#include "WireBoxRenderer.h"
#include "DirectXTK/PrimitiveBatch.h"
#include "DirectXTK/VertexTypes.h"
#include "DirectXTK/Effects.h"

//기존 공용 도형 제출을 사용해 상자의 선분 생성 코드를 중복하지 않는다.
#include "DebugDraw.h"

NS_BEGIN(Engine)

// 호출 위치 · WireBoxRenderer.cpp의 CWireBoxRenderer::Create
// Create가 넘긴 컨텍스트를 보관한다. 선분 배치와 효과·입력 레이아웃은 Initialize가 같은 장치에서 만든다.

CWireBoxRenderer::CWireBoxRenderer(ComPtr<ID3D11DeviceContext> pContext) : m_pContext(pContext)
{
}

CWireBoxRenderer::~CWireBoxRenderer() = default;

// 월드 좌표 OBB와 선 색상을 주어진 뷰·투영 행렬로 그린다. 필요한 자원이 준비되지 않았으면 드로우 없이 E_FAIL을 반환한다.
// 호출 위치 · Trigger_Box.cpp의 CTrigger_Box::Render.
HRESULT CWireBoxRenderer::Render(
	const BoundingOrientedBox& bounds, const float4_t& color, const float4x4_t& view, const float4x4_t& projection)
{
	// 판단 1. 월드 좌표 OBB와 선 색상을 주어진 뷰·투영 행렬로 그린다. 필요한 자원이 준비되지 않았으면 드로우 없이 E_FAIL을 반환한다.
	if (!m_pContext || !m_pBatch || !m_pEffect || !m_pInputLayout)
	{
		return E_FAIL;
	}

	//상자는 이미 월드 좌표다. 호출자가 넘긴 카메라 행렬만 추가로 적용한다.
	m_pEffect->SetWorld(XMMatrixIdentity());
	m_pEffect->SetView(XMLoadFloat4x4(&view));
	m_pEffect->SetProjection(XMLoadFloat4x4(&projection));
	m_pContext->IASetInputLayout(m_pInputLayout.Get());
	m_pEffect->Apply(m_pContext.Get());

	//공유 Batch를 이번 호출 안에서만 열고 닫는다. 다음 호출은 앞 호출이 끝난 뒤 실행한다.
	const vector_t vColor = XMLoadFloat4(&color);

	m_pBatch->Begin();
	DX::Draw(m_pBatch.get(), bounds, vColor);
	m_pBatch->End();

	return S_OK;
}

// 호출 위치 · WireBoxRenderer.cpp의 CWireBoxRenderer::Create
// Create가 넘긴 장치로 위치·색 정점을 그리는 PrimitiveBatch, BasicEffect와 입력 레이아웃을 준비한다. 장치 또는 컨텍스트가 없으면 E_INVALIDARG다.
HRESULT CWireBoxRenderer::Initialize(ComPtr<ID3D11Device> pDevice)
{
	// 판단 1. 와이어 박스는 정점 색을 사용하는 배치·효과와 해당 셰이더 바이트코드의 입력 레이아웃을 함께 사용한다. 장치나 문맥이 비었으면 일부 자원만 만드는 대신 처음부터 실패시킨다.
	if (!pDevice || !m_pContext)
	{
		return E_INVALIDARG;
	}

	//위치·색 정점을 모아 그릴 Batch와 기본 행렬 셰이더를 준비한다.
	m_pBatch = std::make_unique<PrimitiveBatch<VertexPositionColor>>(m_pContext.Get());
	m_pEffect = std::make_unique<BasicEffect>(pDevice.Get());
	m_pEffect->SetVertexColorEnabled(true);

	//선택한 셰이더가 읽는 정점 형식으로 입력 레이아웃을 만든다.
	const void* pVertexShaderByteCode = nullptr;
	size_t iByteCodeLength = 0;

	m_pEffect->GetVertexShaderBytecode(&pVertexShaderByteCode, &iByteCodeLength);

	return pDevice->CreateInputLayout(
		VertexPositionColor::InputElements,
		VertexPositionColor::InputElementCount,
		pVertexShaderByteCode,
		iByteCodeLength,
		m_pInputLayout.GetAddressOf());
}

// 장치·컨텍스트의 유효성을 확인한 후 초기화까지 성공한 선 상자 렌더러를 공유한다. 중간 오류나 예외에서는 nullptr를 반환한다.
// 호출 위치 · Trigger_Box.cpp의 CTrigger_Box::Initialize_Prototype
shared_ptr<CWireBoxRenderer> CWireBoxRenderer::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	if (!pDevice || !pContext)
	{
		return nullptr;
	}

	// 판단 1. 준비가 끝난 객체만 돌려준다. 중간 실패의 자원은 지역 소유자가 정리한다.
	try
	{
		auto pInstance = shared_ptr<CWireBoxRenderer>(new CWireBoxRenderer(pContext));

		if (FAILED(pInstance->Initialize(pDevice)))
		{
			return nullptr;
		}

		return pInstance;
	}
	catch (...)
	{
		return nullptr;
	}
}

NS_END
