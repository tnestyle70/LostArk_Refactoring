#pragma once

// Component가 상속하는 원형 초기화·개별 초기화·Clone과 장치 참조의 공통 기반이다.
#include "Prototype.h"

NS_BEGIN(Engine)

// GameObject가 조합해 사용하는 기능의 공통 기반이다. 생성·복제 계약은 CPrototype을 따른다.
class ENGINE_DLL CComponent abstract : public CPrototype
{
protected:
	CComponent(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CComponent();

public:
	// 그리기 동작이 없는 Component도 존재하므로 기본 구현은 작업 없이 성공한다.
	// 가상 함수 호출 위치 · Renderer.cpp의 CRenderer::Render_Debug
	virtual HRESULT Render()
	{
		return S_OK;
	}

public:
	// 기반 구현은 자원을 만들지 않고 S_OK다. 파생 타입이 원형에 공유할 자원을 준비한다.
	// 호출 위치 · RigidBody.cpp의 CRigidBody::Initialize_Prototype
	virtual HRESULT Initialize_Prototype() override;
	// 기반 구현은 pArg를 읽거나 보관하지 않고 S_OK다. 실제 입력 타입과 복제 상태는 파생 구현이 정한다.
	// 호출 위치 · RigidBody.cpp의 CRigidBody::Initialize
	virtual HRESULT Initialize(void* pArg) override;
	// 가상 호출 위치 · Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 태그로 찾은 원형의 가상 Clone에 pArg를 전달한다. 구체 타입이 복제본을 준비해 반환한다.
	virtual shared_ptr<CPrototype> Clone(void* pArg) = 0;
};

NS_END
