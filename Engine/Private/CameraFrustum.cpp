#include "CameraFrustum.h"
#include "Engine_StdDefines.h"
#include <cstring>

// Read_CameraFrustumPlanes와 MapAssetRenderUtils.cpp의 CMapAssetRenderUtils::Build_ShadowCullSnapshot이 호출한다. view·projection의 곱에서 월드 공간 평면을 추출해 카메라 캐시 또는 광원 스냅샷에 넘긴다.

Engine::CAMERA_FRUSTUM_PLANES Engine::Build_FrustumPlanes(
	const DirectX::XMFLOAT4X4& view, const DirectX::XMFLOAT4X4& projection)
{
	// 판단 1. 먼 평면의 작은 열 차이가 float 곱셈에서 먼저 사라지지 않도록 배정도로 전개한다.
	double clip[4][4]{};

	for (size_t row = 0; row < 4; ++row)
	{
		for (size_t column = 0; column < 4; ++column)
		{
			for (size_t k = 0; k < 4; ++k)
			{
				clip[row][column] += double(view.m[row][k]) * projection.m[k][column];
			}
		}
	}

	CAMERA_FRUSTUM_PLANES result{};

	for (size_t index = 0; index < result.Outward.size(); ++index)
	{
		double plane[4]{};
		const size_t axis = index / 2;

		for (size_t row = 0; row < 4; ++row)
		{
			// 판단 2. D3D 근평면은 z >= 0이다. 나머지 면은 각 축과 w를 조합해 바깥쪽이 양수가 되도록 한다.
			if (index == 5)
			{
				plane[row] = -clip[row][2];
			}
			else if ((index & 1u) == 0u)
			{
				plane[row] = clip[row][axis] - clip[row][3];
			}
			else
			{
				plane[row] = -clip[row][axis] - clip[row][3];
			}
		}

		const double length = std::hypot(std::hypot(plane[0], plane[1]), plane[2]);
		result.NormalLengths[index] = length;
		// 판단 3. 구 판정은 실패한 평면만 열어 두고, 전체 부피가 필요한 소비자는 Failure로 후퇴한다.
		result.Outward[index] = {0.f, 0.f, 0.f, -1.f};

		if (!std::isfinite(length) || length == 0.)
		{
			if (!result.Failure)
			{
				result.Failure = "degenerate clip plane";
			}

			continue;
		}

		// float 평면을 사용하던 구·Layer의 비유한 입력은 해당 경로에서만 보수적으로 통과시킨다.
		const double squared = length * length;
		const double maxFloat = (numeric_limits<float>::max)();
		result.FloatNormalizable[index] = squared <= maxFloat && static_cast<float>(squared) > 0.f &&
										  std::isfinite(plane[3]) && std::abs(plane[3]) <= maxFloat;

		const double w = plane[3] / length;

		if (!std::isfinite(w) || std::abs(w) > (numeric_limits<float>::max)())
		{
			if (!result.Failure)
			{
				result.Failure = "non-finite normalized clip plane";
			}

			continue;
		}

		result
			.Outward[index] = {float(plane[0] / length), float(plane[1] / length), float(plane[2] / length), float(w)};
	}

	return result;
}

// Frustum.cpp의 CFrustum::Update_InWorldSpace 등이 읽는 스레드별 카메라 평면이다. view·projection 중 하나가 달라지면 다시 계산하므로 다른 카메라로 전환되기 전에 필요한 값은 복사한다.
const Engine::CAMERA_FRUSTUM_PLANES& Engine::Read_CameraFrustumPlanes(
	const DirectX::XMFLOAT4X4& view, const DirectX::XMFLOAT4X4& projection)
{
	// 판단 1. 프레임 중 최종 카메라나 portrait pass가 행렬을 바꿀 수 있어 frame ID만으로 재사용하지 않는다.
	// 이 스레드에서 마지막으로 조회한 두 행렬과 계산 결과를 소유한다. 다른 행렬을 읽으면 Planes를 교체한다.
	// 사용 위치 · CameraFrustum.cpp의 Engine::Read_CameraFrustumPlanes.
	struct CAMERA_CACHE
	{
		DirectX::XMFLOAT4X4 View{}, Projection{};
		CAMERA_FRUSTUM_PLANES Planes{};
		bool Valid = false;
	};
	thread_local CAMERA_CACHE cache;

	if (!cache.Valid || std::memcmp(&cache.View, &view, sizeof(view)) ||
		std::memcmp(&cache.Projection, &projection, sizeof(projection)))
	{
		cache.View = view;
		cache.Projection = projection;
		cache.Planes = Build_FrustumPlanes(view, projection);
		cache.Valid = true;
	}

	return cache.Planes;
}
