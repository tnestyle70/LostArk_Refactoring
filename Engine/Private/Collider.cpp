// 원형이 공유하는 debug 자원과 clone별 형상의 생성·갱신·교차·표시를 구현한다.
#include "Collider.h"
#include "Engine_StdDefines.h"
// clone들이 공유하는 debug 도형 Batch를 생성하고 Begin/End로 제출 범위를 감싼다.
#include "DirectXTK/PrimitiveBatch.h"
// 색상 정점의 입력 요소와 그 개수로 D3D11 InputLayout을 만든다.
#include "DirectXTK/VertexTypes.h"
// BasicEffect를 생성하고 world/view/projection 및 정점 색상 사용을 설정한다.
#include "DirectXTK/Effects.h"

// 현재 카메라 View/Projection을 조회해 월드 형상의 debug 표시와 맞춘다.
#include "GameInstance.h"

NS_BEGIN(Engine)
// 호출 위치 · Collider.cpp의 CCollider::Create
// Create가 넘긴 D3D 장치 문맥을 CComponent에 전달한다. 도형 종류와 실제 CBounding은 프로토타입·인스턴스 초기화가 결정한다.
CCollider::CCollider(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext) : CComponent{pDevice, pContext}
{
}

// 객체가 충돌 컴포넌트를 해제하면 이 인스턴스가 보유하던 CBounding 참조도 함께 놓는다.
// 호출 위치 · Collider.cpp의 CCollider::Create에서 만든 CCollider의 소유 수명이 끝날 때 C++ 해제 경로가 소멸자를 호출한다.
CCollider::~CCollider()
{
}

// 매번 로컬 원본에서 월드 형상을 계산한다. 이전 프레임 결과에 행렬을 누적 적용하지 않는다.
// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Update_CombatCollider
void CCollider::Update(fmatrix_t WorldMatrix)
{
	m_pBounding->Update(WorldMatrix);
}

// 자기 bounding의 마지막 결과를 갱신한다. 여러 대상을 검사하면 마지막 호출 결과가 debug 색으로 남는다.
// 호출 위치 · 자체 C++에 Intersect 동명 호출이 있으나 CCollider::Intersect 구현으로 이어지는 수신 객체·오버로드는 확인되지 않았다.
bool_t CCollider::Intersect(shared_ptr<CCollider> pTargetCollider)
{

	return m_isColl = m_pBounding->Intersect(pTargetCollider->m_eType, pTargetCollider->m_pBounding);
}

// bounding이 이미 월드 좌표이므로 World는 항등 행렬이다. 공유 Effect/Batch와 렌더 context를 순서대로 사용한다.
// 호출 위치 · 자체 C++에 Render 동명 호출이 있으나 CCollider::Render 구현으로 이어지는 수신 객체·오버로드는 확인되지 않았다.
HRESULT CCollider::Render()
{
	m_pEffect->SetWorld(XMMatrixIdentity());
	m_pEffect->SetView(XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::VIEW)));
	m_pEffect->SetProjection(XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::PROJ)));
	m_pContext->IASetInputLayout(m_pInputLayout.Get());

	m_pEffect->Apply(m_pContext.Get());

	m_pBatch->Begin();

	// 하위 Render의 HRESULT를 별도로 전달하지 않고 Batch를 끝낸 뒤 S_OK를 반환한다.
	m_pBounding->Render(m_pBatch);

	m_pBatch->End();

	return S_OK;
}

// Loader가 OBB/구 prototype을 등록할 때 호출한다. InputLayout 실패는 Create의 후보 해제로 정리된다.
// 호출 위치 · Collider.cpp의 CCollider::Create
HRESULT CCollider::Initialize_Prototype(COLLIDER eType)
{
	m_eType = eType;

	m_pBatch = make_shared<PrimitiveBatch<VertexPositionColor>>(m_pContext.Get());
	m_pEffect = make_shared<BasicEffect>(m_pDevice.Get());
	m_pEffect->SetVertexColorEnabled(true);

	const void* pVertexShaderByteCode = {nullptr};
	size_t iLength = {};

	m_pEffect->GetVertexShaderBytecode(&pVertexShaderByteCode, &iLength);

	// 판단 1. Loader가 OBB/구 prototype을 등록할 때 호출한다. InputLayout 실패는 Create의 후보 해제로 정리된다.
	if (FAILED(m_pDevice->CreateInputLayout(
			VertexPositionColor::InputElements,
			VertexPositionColor::InputElementCount,
			pVertexShaderByteCode,
			iLength,
			&m_pInputLayout)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// Clone의 pArg는 선택한 형상에 맞는 descriptor여야 한다. switch의 END/잘못된 enum도 현재 S_OK를 반환한다.
// 하위 형상의 null/수치 검사를 여기서 추가하지 않으므로 S_OK를 모든 입력의 유효성 보장으로 해석하지 않는다.
// 호출 위치 · Collider.cpp의 CCollider::Clone
HRESULT CCollider::Initialize(void* pArg)
{
	auto pDesc = static_cast<CBounding::BOUNDING_DESC*>(pArg);

	// 판단 1. Clone의 pArg는 선택한 형상에 맞는 descriptor여야 한다. switch의 END/잘못된 enum도 현재 S_OK를 반환한다. 하위 형상의 null/수치 검사를 여기서 추가하지 않으므로 S_OK를 모든 입력의 유효성 보장으로 해석하지 않는다.
	switch (m_eType)
	{
	case COLLIDER::AABB:
		m_pBounding = CBounding_AABB::Create(m_pDevice, m_pContext, pDesc);
		break;
	case COLLIDER::OBB:
		m_pBounding = CBounding_OBB::Create(m_pDevice, m_pContext, pDesc);
		break;
	case COLLIDER::SPHERE:
		m_pBounding = CBounding_Sphere::Create(m_pDevice, m_pContext, pDesc);
		break;
	}

	return S_OK;
}

// Loader가 형상 종류별 원형을 만든다. 부분 생성한 debug 자원은 실패 후보 소멸 시 공유/COM 참조로 정리된다.
// 호출 위치 · Loader.cpp의 CLoader::Ready_Character_Shared_Prototypes
unique_ptr<CCollider> CCollider::Create(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, COLLIDER eType)
{
	auto pInstance = unique_ptr<CCollider>(new CCollider(pDevice, pContext));

	// 판단 1. Loader가 형상 종류별 원형을 만든다. 부분 생성한 debug 자원은 실패 후보 소멸 시 공유/COM 참조로 정리된다.
	if (FAILED(pInstance->Initialize_Prototype(eType)))
	{
		MSG_BOX("Failed to Created : CCollider");
		return nullptr;
	}

	return pInstance;
}

// CComponent 복사로 GPU 참조를 공유하고 Initialize가 clone 전용 형상을 만든다. 원본 prototype의 형상 정의는 바꾸지 않는다.
// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype에서 해당 태그의 원형이 이 타입이면 pArg를 이 복제 구현으로 전달한다.
shared_ptr<CPrototype> CCollider::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CCollider>(new CCollider(*this));

	// 판단 1. 원형 복사 뒤에는 이번 인스턴스의 충돌 명세를 적용해야 한다. 입력이 유효하지 않으면 복제본을 호출자에게 노출하지 않아 원형 상태가 실행 객체로 등록되지 않는다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		MSG_BOX("Failed to Cloned: CCollider");
		return nullptr;
	}

	return pInstance;
}
NS_END
