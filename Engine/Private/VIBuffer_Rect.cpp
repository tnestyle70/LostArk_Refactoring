// 정점 네 개의 사각형 원형과 같은 GPU 자원을 공유하는 clone 생성을 구현한다.
#include "VIBuffer_Rect.h"
// VB stride와 초기 정점 배열에 위치/UV를 갖는 VTXTEX 형식을 사용한다.
#include "Engine_VertexTypes.h"

NS_BEGIN(Engine)

// Create의 장치 문맥을 기반 버퍼에 전달하고 Initialize_Prototype이 UI 등에 쓸 사각형 정점과 인덱스를 채우도록 한다.
CVIBuffer_Rect::CVIBuffer_Rect(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CVIBuffer{pDevice, pContext}
{
}

// 사각형 버퍼 객체의 수명이 끝나면 기반 CVIBuffer가 소유하던 정점·인덱스 COM 참조가 해제된다.
// 호출 위치 · VIBuffer_Rect.cpp의 CVIBuffer_Rect::Create에서 만든 CVIBuffer_Rect의 소유 수명이 끝날 때 C++ 해제 경로가 소멸자를 호출한다.
CVIBuffer_Rect::~CVIBuffer_Rect()
{
}

// POSITION/TEXCOORD 정점 4개와 R16_UINT 인덱스 6개를 준비한다. CPU 임시 배열은 CreateBuffer 반환 뒤 필요 없다.
// 호출 위치 · VIBuffer_Rect.cpp의 CVIBuffer_Rect::Create
HRESULT CVIBuffer_Rect::Initialize_Prototype()
{
	// 위치 12바이트와 UV 8바이트를 네 번 저장한다. 두 삼각형이 공유하는 정점은 인덱스로 다시 가리킨다.
#pragma region PUBLIC_DATA
	m_iVertexStride = sizeof(VTXTEX);
	m_iNumVertices = 4;
	m_iIndexStride = 2;
	m_iNumIndices = 6;
	m_iNumVertexBuffers = 1;
	m_eIndexFormat = DXGI_FORMAT_R16_UINT;
	m_ePrimitiveTopology = D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
#pragma endregion

#pragma region VERTEX_BUFFER
	D3D11_BUFFER_DESC VertexBufferDesc{};
	VertexBufferDesc.ByteWidth = m_iVertexStride * m_iNumVertices;
	VertexBufferDesc.Usage = D3D11_USAGE_DEFAULT;
	VertexBufferDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	VertexBufferDesc.CPUAccessFlags = 0;
	VertexBufferDesc.MiscFlags = 0;
	VertexBufferDesc.StructureByteStride = m_iVertexStride;

	// 왼쪽 위부터 시계 방향으로 배치한다. 화면 위쪽이 텍스처의 v = 0에 대응한다.
	unique_ptr<VTXTEX[]> pVertices = make_unique<VTXTEX[]>(m_iNumVertices);

	pVertices[0].vPosition = float3_t(-0.5f, 0.5f, 0.f);
	pVertices[0].vTexcoord = float2_t(0.f, 0.f);

	pVertices[1].vPosition = float3_t(0.5f, 0.5f, 0.f);
	pVertices[1].vTexcoord = float2_t(1.f, 0.f);

	pVertices[2].vPosition = float3_t(0.5f, -0.5f, 0.f);
	pVertices[2].vTexcoord = float2_t(1.f, 1.f);

	pVertices[3].vPosition = float3_t(-0.5f, -0.5f, 0.f);
	pVertices[3].vTexcoord = float2_t(0.f, 1.f);

	D3D11_SUBRESOURCE_DATA VertexInitialData{};
	VertexInitialData.pSysMem = pVertices.get();

	// 판단 1. 원형 생성에 실패하면 Create가 임시 객체를 정리하므로 불완전한 버퍼가 등록되지 않는다.
	if (FAILED(m_pDevice->CreateBuffer(&VertexBufferDesc, &VertexInitialData, &m_pVB)))
	{
		return E_FAIL;
	}

#pragma endregion

	// 판단 2. VB 준비 뒤에만 인덱스를 만든다. IB가 실패해도 앞서 만든 VB는 후보 객체가 소유한다.
#pragma region INDEX_BUFFER
	D3D11_BUFFER_DESC IndexBufferDesc{};
	IndexBufferDesc.ByteWidth = m_iIndexStride * m_iNumIndices;
	IndexBufferDesc.Usage = D3D11_USAGE_DEFAULT;
	IndexBufferDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
	IndexBufferDesc.CPUAccessFlags = 0;
	IndexBufferDesc.MiscFlags = 0;
	IndexBufferDesc.StructureByteStride = m_iIndexStride;

	unique_ptr<uint16_t[]> pIndices = make_unique<uint16_t[]>(m_iNumIndices);
	// 두 삼각형은 대각선 0-2를 공유한다. 이 순서와 실제 rasterizer culling 상태가 앞면 표시를 결정한다.
	pIndices[0] = 0;
	pIndices[1] = 1;
	pIndices[2] = 2;

	pIndices[3] = 0;
	pIndices[4] = 2;
	pIndices[5] = 3;

	D3D11_SUBRESOURCE_DATA IndexInitialData{};
	IndexInitialData.pSysMem = pIndices.get();

	if (FAILED(m_pDevice->CreateBuffer(&IndexBufferDesc, &IndexInitialData, &m_pIB)))
	{
		return E_FAIL;
	}

#pragma endregion

	return S_OK;
}

// Clone에서 호출하지만 추가 할당이나 인스턴스별 버퍼 수정은 하지 않는다.
// 호출 위치 · VIBuffer_Rect.cpp의 CVIBuffer_Rect::Clone
HRESULT CVIBuffer_Rect::Initialize(void* pArg)
{
	return S_OK;
}

// 지역 unique_ptr로 부분 생성 자원도 소유한다. HRESULT 실패는 메시지 표시 후 nullptr로 반환한다.
unique_ptr<CVIBuffer_Rect> CVIBuffer_Rect::Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto pInstance = unique_ptr<CVIBuffer_Rect>(new CVIBuffer_Rect(pDevice, pContext));

	// 판단 1. 지역 unique_ptr로 부분 생성 자원도 소유한다. HRESULT 실패는 메시지 표시 후 nullptr로 반환한다.
	if (FAILED(pInstance->Initialize_Prototype()))
	{
		MSG_BOX("Failed to Created : CVIBuffer_Rect");
		return nullptr;
	}

	return pInstance;
}

// 복사 생성으로 장치와 VB/IB 참조를 공유한다. clone 객체만 별도로 만들며 원본 prototype을 변경하지 않는다.
// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype에서 해당 태그의 원형이 이 타입이면 pArg를 이 복제 구현으로 전달한다.
shared_ptr<CPrototype> CVIBuffer_Rect::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CVIBuffer_Rect>(new CVIBuffer_Rect(*this));

	// 판단 1. 복사 생성으로 장치와 VB/IB 참조를 공유한다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		MSG_BOX("Failed to Cloned: CVIBuffer_Rect");
		return nullptr;
	}

	return pInstance;
}

NS_END
