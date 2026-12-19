// 형상 공통 계층의 장치 참조와 기본 초기화 경계를 구현한다.
#include "Bounding.h"
#include "Engine_StdDefines.h"

NS_BEGIN(Engine)
// 장치는 ComPtr로 소유한다. 현재 생성자는 pContext를 멤버에 보관하지 않으며 파생 Render는 전달받은 Batch를 사용한다.
// 호출 위치 · Bounding_AABB.cpp의 CBounding_AABB::CBounding_AABB의 파생 생성자가 기반 CBounding를 초기화한다.
CBounding::CBounding(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext) : m_pDevice{pDevice}
{
}

// 충돌체가 도형 객체를 놓으면 파생 도형에 이어 기반 객체의 D3D 장치·컨텍스트 참조가 해제된다.
// 호출 위치 · Bounding_AABB.cpp의 CBounding_AABB::CBounding_AABB에서 생성한 파생 객체의 수명이 끝날 때 기반 CBounding 소멸자가 이어서 실행된다.
CBounding::~CBounding()
{
}

// 기본 계층에는 공통 초기화/검증 동작이 없다. 파생 Initialize가 형상별 입력을 해석한다.
// 호출 위치 · Bounding.cpp의 CBounding 기반 초기화 훅이다. 이 본문을 직접 지정하거나 재정의 없이 채택하는 구체 원형 생성 경로는 확인되지 않았다.
HRESULT CBounding::Initialize(const CBounding::BOUNDING_DESC* pArg)
{
	return S_OK;
}

NS_END
