// 공통 버퍼의 IA 바인딩과 indexed draw 제출 경계를 구현한다.
#include "VIBuffer.h"
// 현재 엔진이 소유하는 profiler를 조회한다. nullptr이면 계측 없이 draw를 제출한다.
#include "GameInstance.h"
// DrawCalls·Indices·Instances 등 제출량 카운터 종류와 누적 API를 사용한다.
#include "Profiler.h"

NS_BEGIN(Engine)

// 대표 호출 위치 · VIBuffer_DynamicTrail.cpp의 CVIBuffer_DynamicTrail::CVIBuffer_DynamicTrail
// 파생 정점·인덱스 버퍼가 사용할 장치·컨텍스트를 기반 컴포넌트에 전달한다. 실제 버퍼의 폭과 내용은 파생 초기화가 정한다.
CVIBuffer::CVIBuffer(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext) : CComponent{pDevice, pContext}
{
}

// 버퍼 컴포넌트가 소멸하면 정점·인덱스 버퍼의 COM 참조가 해제된다. 공유 중인 버퍼는 마지막 참조까지 유지된다.
// 호출 위치 · Mesh.cpp의 CMesh::CMesh가 생성하는 파생 객체의 수명이 끝날 때 기반 CVIBuffer 소멸자가 이어서 실행된다.
CVIBuffer::~CVIBuffer()
{
}

// CUI_Sprite는 Bind_Resources로 버퍼를 연결하고 CShader::Begin으로 패스를 적용한 뒤 호출한다.
HRESULT CVIBuffer::Render()
{
	// 판단 1. 프로파일러가 있을 때만 이번 draw와 인덱스 수를 센다. 계측이 꺼져 있어도 동일한 인덱스 개수로 GPU에 그리기를 제출한다.
	if (CProfiler* pProfiler = CGameInstance::Get().Get_Profiler())
	{
		pProfiler->Add_Counter(EProfilerCounter::DrawCalls);
		pProfiler->Add_Counter(EProfilerCounter::Indices, m_iNumIndices);
	}

	// 사각형은 정점 4개를 인덱스 6개로 참조한다. 두 0은 인덱스 시작 위치와 정점 기준값이다.
	// DrawIndexed는 그리기를 제출한다. 픽셀 색은 셰이더가 계산하고 출력 병합 단계에서 대상에 기록한다.
	m_pContext->DrawIndexed(m_iNumIndices, 0, 0);

	return S_OK;
}

// Light_Manager는 shader 배열에 light instance 값을 올린 뒤 이 함수를 사용한다. 별도 instance VB를 만드는 함수는 아니다.
// 호출 위치 · Light_Manager.cpp의 CLight_Manager::Render_Lights
HRESULT CVIBuffer::Render_Instanced(uint32_t instanceCount)
{
	// 판단 1. 인스턴스 수가 0이면 실제 그리기와 드로우 통계를 만들 필요가 없다. 그릴 인스턴스가 있을 때만 명령을 제출한다.
	if (instanceCount == 0u)
	{
		return S_OK;
	}

	if (CProfiler* pProfiler = CGameInstance::Get().Get_Profiler())
	{
		pProfiler->Add_Counter(EProfilerCounter::DrawCalls);
		pProfiler->Add_Counter(EProfilerCounter::InstancedDrawCalls);
		pProfiler->Add_Counter(EProfilerCounter::Instances, instanceCount);
		pProfiler->Add_Counter(EProfilerCounter::Indices, static_cast<uint64_t>(m_iNumIndices) * instanceCount);
	}

	m_pContext->DrawIndexedInstanced(m_iNumIndices, instanceCount, 0u, 0, 0u);

	return S_OK;
}

// 이 경로는 정점 버퍼 하나를 쓴다. 여러 스트림을 쓰는 인스턴스 버퍼는 이 함수를 재정의한다.
HRESULT CVIBuffer::Bind_Resources()
{
	// VTXTEX라면 20바이트씩 다음 정점으로 이동한다. 그 안의 위치와 UV는 CShader가 적용할 레이아웃으로 구별한다.
	ID3D11Buffer* pVertexBuffers[] = {m_pVB.Get()};
	const uint32_t iVertexStrides[] = {m_iVertexStride};
	const uint32_t iOffsets[] = {0};

	m_pContext->IASetVertexBuffers(0, m_iNumVertexBuffers, pVertexBuffers, iVertexStrides, iOffsets);
	m_pContext->IASetIndexBuffer(m_pIB.Get(), m_eIndexFormat, 0);
	m_pContext->IASetPrimitiveTopology(m_ePrimitiveTopology);

	return S_OK;
}

// CComponent의 장치 참조 외에 이 기본 함수가 추가하는 상태는 없다. GPU 생성은 파생 구현이 담당한다.
// 호출 위치 · VIBuffer.cpp의 CVIBuffer 기반 초기화 훅이다. 이 본문을 직접 지정하거나 재정의 없이 채택하는 구체 원형 생성 경로는 확인되지 않았다.
HRESULT CVIBuffer::Initialize_Prototype()
{
	return S_OK;
}

// 기본 clone 초기화는 pArg를 사용하지 않고 공유 자원을 그대로 둔다.
// 대표 호출 위치 · VIBuffer_DynamicTrail.cpp의 CVIBuffer_DynamicTrail::Initialize
HRESULT CVIBuffer::Initialize(void* pArg)
{
	return S_OK;
}

NS_END
