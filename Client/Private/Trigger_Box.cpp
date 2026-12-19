//MapTool과 Level 진단의 배치 descriptor를 방향성 wire box로 표시한다.
#include "Trigger_Box.h"

//선 그리기 자원과 정점 제출은 Engine의 공용 구현에 맡긴다.
#include "WireBoxRenderer.h"

//렌더 그룹 등록과 현재 view/projection 행렬을 조회한다.
#include "GameInstance.h"

//descriptor 수치가 유한한지 검사한다.
#include <cmath>

NS_BEGIN(Client)

CTrigger_Box::CTrigger_Box(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CGameObject{pDevice, pContext}
{
}

CTrigger_Box::~CTrigger_Box() = default;

//Layer의 늦은 갱신에서 저작 표시 여부를 확인한 뒤 자신을 렌더 목록에 넣는다.
// Layer.cpp의 CLayer::Update_Late가 후처리 갱신에 등록된 객체에 가상 호출한다. fTimeDelta는 이번 프레임의 경과 시간(초)이다.
void CTrigger_Box::Update_Late(f32_t fTimeDelta)
{
	UNREFERENCED_PARAMETER(fTimeDelta);

	if (!m_bAuthoringVisible)
	{
		return;
	}

	CGameInstance::Get().Add_RenderObject(RENDERGROUP::NONLIGHT, static_pointer_cast<CGameObject>(shared_from_this()));
}

//Client는 표시 색을 정하고, Engine은 이미 월드 좌표인 상자를 현재 카메라로 그린다.
// GameObject.cpp의 CGameObject::Render_Group이 이 객체의 Render를 가상 호출해 현재 그룹의 그리기를 수행한다.
HRESULT CTrigger_Box::Render()
{
	// 판단 1. 숨겨진 상자는 정상적으로 건너뛰고, 보여야 하는 상자의 자원 누락만 실패로 처리한다.
	if (!m_bAuthoringVisible)
	{
		return S_OK;
	}

	// 판단 2. 복제본은 원형의 선 렌더러를 공유한다. 표시가 켜졌는데 자원이 없다면 그릴 수 없다.
	if (nullptr == m_pWireBoxRenderer)
	{
		return E_FAIL;
	}

	// 판단 3. 선택한 상자는 종류와 활성 상태보다 강조 표시를 우선한다.
	float4_t vColor{};

	if (m_bSelected)
	{
		vColor = float4_t(1.f, 0.85f, 0.1f, 1.f);
	}
	else if (m_Desc.isCollisionBox)
	{
		vColor = m_Desc.isEnabled ? float4_t(0.15f, 0.55f, 1.f, 1.f) : float4_t(0.25f, 0.35f, 0.55f, 1.f);
	}
	else
	{
		vColor = m_Desc.isEnabled ? float4_t(0.1f, 1.f, 0.35f, 1.f) : float4_t(1.f, 0.45f, 0.1f, 1.f);
	}

	//NONLIGHT에서 호출된 현재 시점의 카메라 행렬을 Engine에 전달한다.
	const float4x4_t& ViewMatrix = *CGameInstance::Get().Get_Transform(D3DTS::VIEW);

	const float4x4_t& ProjectionMatrix = *CGameInstance::Get().Get_Transform(D3DTS::PROJ);

	return m_pWireBoxRenderer->Render(m_Bounds, vColor, ViewMatrix, ProjectionMatrix);
}

// 대표 호출 위치 · CTrigger_Box::Initialize
bool_t CTrigger_Box::Apply_Descriptor(const TRIGGER_BOX_DESC& desc)
{
	// 판단 1. 검증을 통과한 값만 보관하고 방향성 경계를 다시 만든다.
	if (!Is_ValidDescriptor(desc))
	{
		return false;
	}

	m_Desc = desc;
	Rebuild_Bounds();

	return true;
}

// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Stage_SpawnAnchorBoxes
// isVisible를 m_bAuthoringVisible에 저장해 이 객체의 다음 처리에서도 사용한다.
void CTrigger_Box::Set_AuthoringVisible(const bool_t isVisible)
{
	m_bAuthoringVisible = isVisible;
}

// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Stage_SpawnAnchorBoxes
// isSelected를 m_bSelected에 저장해 이 객체의 다음 처리에서도 사용한다.
void CTrigger_Box::Set_Selected(const bool_t isSelected)
{
	m_bSelected = isSelected;
}

// 소유 객체의 m_Desc.placementId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
const string& CTrigger_Box::Get_PlacementId() const
{
	return m_Desc.placementId;
}

// 호출 위치 · CTrigger_Box::Apply_Descriptor
bool_t CTrigger_Box::Is_ValidDescriptor(const TRIGGER_BOX_DESC& desc)
{
	return !desc.placementId.empty() && std::isfinite(desc.position.x) && std::isfinite(desc.position.y) &&
		   std::isfinite(desc.position.z) && std::isfinite(desc.halfExtents.x) && std::isfinite(desc.halfExtents.y) &&
		   std::isfinite(desc.halfExtents.z) && std::isfinite(desc.yawDegrees) && desc.halfExtents.x > 0.f &&
		   desc.halfExtents.y > 0.f && desc.halfExtents.z > 0.f;
}

//월드 중심·축별 반크기를 복사하고 Y축 degree를 radian으로 변환한다.
// 호출 위치 · CTrigger_Box::Apply_Descriptor
void CTrigger_Box::Rebuild_Bounds()
{
	m_Bounds.Center = m_Desc.position;
	m_Bounds.Extents = m_Desc.halfExtents;

	const f32_t fYawRadians = XMConvertToRadians(m_Desc.yawDegrees);
	const vector_t vOrientation = XMQuaternionRotationRollPitchYaw(0.f, fYawRadians, 0.f);

	XMStoreFloat4(&m_Bounds.Orientation, vOrientation);
}

//원형이 공용 선 렌더 자원을 만든다. 준비 실패는 원형 등록으로 넘기지 않는다.
// 호출 위치 · CTrigger_Box::Create
HRESULT CTrigger_Box::Initialize_Prototype()
{
	m_pWireBoxRenderer = Engine::CWireBoxRenderer::Create(m_pDevice, m_pContext);

	// 판단 1. 모든 복제본이 공유할 렌더러가 없으면 원형 등록을 중단한다.
	if (nullptr == m_pWireBoxRenderer)
	{
		return E_FAIL;
	}

	return S_OK;
}

// 호출 위치 · CTrigger_Box::Clone
HRESULT CTrigger_Box::Initialize(void* pArg)
{
	// 판단 1. Clone 입력이 없거나 기반 초기화·descriptor 검증이 실패하면 E_FAIL이다.
	if (nullptr == pArg)
	{
		return E_FAIL;
	}

	if (FAILED(__super::Initialize(pArg)))
	{
		return E_FAIL;
	}

	if (!Apply_Descriptor(*static_cast<TRIGGER_BOX_DESC*>(pArg)))
	{
		return E_FAIL;
	}

	return S_OK;
}

//Loader의 원형 등록용 단독 소유 객체다. 준비 실패 시 임시 객체가 자동 정리된다.
// 호출 위치 · Loader.cpp의 CLoader::Ready_MapAuthoringCore
unique_ptr<CTrigger_Box> CTrigger_Box::Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto pInstance = unique_ptr<CTrigger_Box>(new CTrigger_Box(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize_Prototype()))
	{
		return nullptr;
	}

	return pInstance;
}

//원형의 Engine 렌더 자원을 공유하고 배치 입력을 적용한다. 실패는 nullptr로 Layer 추가를 막는다.
// 가상 호출 경로 · CTrigger_Box::Clone(Trigger_Box.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
shared_ptr<CPrototype> CTrigger_Box::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CTrigger_Box>(new CTrigger_Box(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		return nullptr;
	}

	return pInstance;
}

NS_END
