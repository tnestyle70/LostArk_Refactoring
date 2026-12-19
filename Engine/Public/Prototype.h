#pragma once

// 원형/복제본의 shared_ptr 기반 선언, D3D11 장치의 ComPtr와 DLL/공통 타입을 사용한다.
#include "Engine_Defines.h"

NS_BEGIN(Engine)

// GameObject와 Component가 공통으로 따르는 원형·복제 계약이다.
// Prototype_Manager는 등록 원형을 소유하고, Clone의 결과는 호출자에게 전달한다.
class ENGINE_DLL CPrototype abstract : public enable_shared_from_this<CPrototype>
{
protected:
	// COM 참조로 장치 수명을 공유한다. 복사 생성해도 장치·컨텍스트 자체를 복제하지 않는다.
	ComPtr<ID3D11Device> m_pDevice = {nullptr};
	ComPtr<ID3D11DeviceContext> m_pContext = {nullptr};
	// 기본 생성은 원형(false), 복사 생성은 복제본(true)으로 표시한다.
	bool_t m_isCloned = {false};

protected:
	CPrototype(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	CPrototype(const CPrototype& Prototype);

public:
	virtual ~CPrototype();
	// 원형의 공용 자원 준비와 복제 객체의 개별 상태 초기화를 구분한다.
	// 구체 타입이 두 단계를 구현하며 실패 결과는 생성·복제 호출자가 처리한다.
	// 가상 호출 위치 · 구체 원형의 Create가 이 가상 초기화 계약을 구현한다. UI_Sprite.cpp의 CUI_Sprite::Create는 원형 초기화에 성공한 인스턴스만 반환한다.
	virtual HRESULT Initialize_Prototype() = 0;
	// Model.cpp의 CModel::Clone은 복제본을 CPrototype 포인터로 보관하고 Initialize(pArg)를 호출하므로 실제 CModel의 초기화 구현으로 분기한다.
	// 가상 호출 위치 · 파생 객체의 Clone이 복제 후 인스턴스 설명자 pArg를 전달한다. Shader.cpp의 CShader::Clone처럼 초기화 성공 여부가 새 객체의 반환을 결정한다.
	virtual HRESULT Initialize(void* pArg) = 0;
	// pArg의 실제 타입·사용 기간은 구체 클래스의 Initialize 계약을 따른다.
	// 반환된 객체의 수명은 shared_ptr 소유자들이 관리한다.
	// Prototype_Manager는 이 반환값을 그대로 전달한다. 파생 Clone이 새 객체 초기화에 실패하면 후보를 정리해 nullptr를 반환해야 한다.
	// Prototype_Manager.cpp의 Clone_Prototype에서 태그로 얻은 CPrototype 포인터를 통해 구체 원형의 Clone을 호출한다.
	// 가상 호출 위치 · Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 태그로 찾은 원형의 가상 Clone에 pArg를 전달한다. 구체 타입이 복제본을 준비해 반환한다.
	virtual shared_ptr<CPrototype> Clone(void* pArg) = 0;
};

NS_END
