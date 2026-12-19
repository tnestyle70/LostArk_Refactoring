// 월드/local 평면의 저장과 같은 공간의 구 접촉 검사를 구현한다.
#include "Frustum.h"
#include "Engine_StdDefines.h"
#include "CameraFrustum.h"
// 현재 카메라의 View/Projection을 조회한다. 절두체가 독립적인 카메라 상태를 만들지 않는다.
#include "GameInstance.h"

// 정규화 전에 평면 법선 길이 제곱이 유한한지 검사한다.

// 법선을 정규화하여 PlaneDotCoord를 반지름과 같은 거리 단위로 비교한다.
// 퇴화/비유한 카메라 평면은 dot=-1인 값으로 바꾸어 정상 비음수 반지름 객체를 이 평면 때문에 제거하지 않는다.
// 호출 위치 · Frustum.cpp의 CFrustum::Update_InLocalSpace
static void Store_NormalizedFrustumPlane(const vector_t plane, float4_t& output)
{
	const float lengthSquared = XMVectorGetX(XMVector3LengthSq(plane));

	// 판단 1. 법선을 정규화하여 PlaneDotCoord를 반지름과 같은 거리 단위로 비교한다. 퇴화/비유한 카메라 평면은 dot=-1인 값으로 바꾸어 정상 비음수 반지름 객체를 이 평면 때문에 제거하지 않는다.
	if (!std::isfinite(lengthSquared) || lengthSquared <= 0.f || XMVector4IsNaN(plane) || XMVector4IsInfinite(plane))
	{
		output = {0.f, 0.f, 0.f, -1.f};
		return;
	}

	XMStoreFloat4(&output, XMPlaneNormalize(plane));
}

NS_BEGIN(Engine)
// 호출 위치 · Frustum.cpp의 CFrustum::Create
// Create가 빈 절두체를 만든다. 프레임에서 사용할 모서리와 평면은 초기화·카메라 갱신 단계에서 채운다.
CFrustum::CFrustum()
{
}

// GameInstance.cpp의 CGameInstance::Release_Engine에서 m_pFrustum를 reset한다. 월드·로컬 공간 컬링에 쓰던 여섯 평면은 이 객체의 멤버와 함께 수명을 끝낸다.
CFrustum::~CFrustum()
{
}

// GameInstance가 카메라 행렬 갱신 뒤 호출한다. DirectX clip 범위는 -w<=x,y<=w, 0<=z<=w다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Refresh_CameraState
void CFrustum::Update_InWorldSpace()
{
	auto& game = CGameInstance::Get();

	const auto& planes = Read_CameraFrustumPlanes(*game.Get_Transform(D3DTS::VIEW), *game.Get_Transform(D3DTS::PROJ));

	// 판단 1. 카메라에서 얻은 각 평면이 정규화 가능한지 개별적으로 확인한다. 유효하지 않은 평면으로 화면에 보여야 할 객체를 탈락시키지 않게 한다.
	for (size_t i = 0; i < planes.Outward.size(); ++i)
	{
		m_vWorldPlanes[i] = planes.FloatNormalizable[i] ? planes.Outward[i] : float4_t{0.f, 0.f, 0.f, -1.f};
	}
}

// local 점이 WorldMatrix를 거쳐 월드로 가므로 평면 계수에는 전치 행렬을 적용한다.
// 비균일 scale/shear에서도 계수 관계를 유지한 뒤 다시 정규화해 local 반지름과 비교한다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Update_Frustum_InLocalSpace
void CFrustum::Update_InLocalSpace(fmatrix_t WorldMatrix)
{
	const matrix_t planeTransform = XMMatrixTranspose(WorldMatrix);

	// 판단 1. local 점이 WorldMatrix를 거쳐 월드로 가므로 평면 계수에는 전치 행렬을 적용한다. 비균일 scale/shear에서도 계수 관계를 유지한 뒤 다시 정규화해 local 반지름과 비교한다.
	for (uint32_t i = 0u; i < 6u; ++i)
	{
		Store_NormalizedFrustumPlane(
			XMPlaneTransform(XMLoadFloat4(&m_vWorldPlanes[i]), planeTransform),
			m_vLocalPlanes[i]);
	}
}

// Layer 등의 sphere culling 질의다. 바깥 평면까지의 부호 거리 >= 반지름이면 구 전체가 경계 밖이다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::isIn_Frustum_InWorldSpace
bool_t CFrustum::isIn_Frustum_InWorldSpace(fvector_t vWorldPoint, f32_t fRange)
{
	// 판단 1. Layer 등의 sphere culling 질의다. 바깥 평면까지의 부호 거리 >= 반지름이면 구 전체가 경계 밖이다.
	for (uint32_t i = 0; i < 6; i++)
	{
		if (XMVectorGetX(XMPlaneDotCoord(XMLoadFloat4(&m_vWorldPlanes[i]), vWorldPoint)) >= fRange)
		{
			return false;
		}
	}

	return true;
}

// 마지막 Update_InLocalSpace에 사용한 객체의 local 중심/반지름이어야 한다. 월드 길이를 그대로 섞지 않는다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::isIn_Frustum_InLocalSpace
bool_t CFrustum::isIn_Frustum_InLocalSpace(fvector_t vLocalPoint, f32_t fRange)
{
	// 판단 1. 객체를 로컬 공간의 여섯 평면과 비교한다. 구 전체가 한 평면 바깥에 있으면 나머지 평면까지 검사하지 않아도 탈락이 확정된다.
	for (uint32_t i = 0; i < 6; i++)
	{
		if (XMVectorGetX(XMPlaneDotCoord(XMLoadFloat4(&m_vLocalPlanes[i]), vLocalPoint)) >= fRange)
		{
			return false;
		}
	}

	return true;
}

// 추가 자원 할당 없이 성공한다. 초기 0 평면은 아직 유효 카메라를 반영한 값이 아니다.
// 호출 위치 · Frustum.cpp의 CFrustum::Create
HRESULT CFrustum::Initialize()
{
	return S_OK;
}

// GameInstance가 소유할 후보를 초기화하고 실패하면 nullptr를 반환한다. 현재 Initialize는 항상 성공한다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Initialize_Engine
unique_ptr<CFrustum> CFrustum::Create()
{
	auto pInstance = unique_ptr<CFrustum>(new CFrustum());

	// 판단 1. GameInstance가 소유할 후보를 초기화하고 실패하면 nullptr를 반환한다.
	if (FAILED(pInstance->Initialize()))
	{
		MSG_BOX("Failed to Created : CFrustum");
		return nullptr;
	}

	return pInstance;
}
NS_END
