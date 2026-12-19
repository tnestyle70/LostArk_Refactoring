#pragma once

#include "Engine_StdDefines.h"
#include "Engine_Macro.h"
#include <DirectXMath.h>

NS_BEGIN(Engine)

// D3D 행벡터의 월드 평면을 오른쪽·왼쪽·위·아래·원거리·근거리 순서로 보관한다.
// 바깥 방향이 양수다. GPU 업로드만 왼쪽·오른쪽 순서와 안쪽 부호로 변환한다.
// Build_FrustumPlanes가 만든 결과를 CFrustum::Update_InWorldSpace가 평면별로 읽는다. 광원 부피 전체가 필요한 CMapAssetRenderUtils::Build_ShadowCullSnapshot은 Failure가 있으면 이전 출력을 유지한다.
struct CAMERA_FRUSTUM_PLANES final
{
	array<DirectX::XMFLOAT4, 6> Outward{};
	array<double, 6> NormalLengths{};
	array<bool, 6> FloatNormalizable{};
	const char* Failure = nullptr;
};

// 명시한 행렬만 읽는다. 광원의 깊이 부피는 실제 카메라 캐시를 변경하지 않는다.
ENGINE_DLL CAMERA_FRUSTUM_PLANES
Build_FrustumPlanes(const DirectX::XMFLOAT4X4& view, const DirectX::XMFLOAT4X4& projection);
// 같은 스레드에서 다음 다른 카메라를 읽을 때까지 유효하다. 보관할 소비자는 값을 복사한다.
ENGINE_DLL const CAMERA_FRUSTUM_PLANES& Read_CameraFrustumPlanes(
	const DirectX::XMFLOAT4X4& view, const DirectX::XMFLOAT4X4& projection);
NS_END
