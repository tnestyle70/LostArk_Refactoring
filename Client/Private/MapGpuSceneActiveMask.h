#pragma once

#include "Client_StdDefines.h"
#include "Engine_Macro.h"

NS_BEGIN(Client)

NS_BEGIN(MapGpuSceneActiveMask)
// Prepare_Frame의 한 member가 더하는 값이다. GPU 제출 여부와 cohort 채택은 호출자가 결정한다.
// MapGpuSceneActiveMask.h의 MapGpuSceneActiveMask::Prepare_Member에서 Valid 필드에 값을 기록한다.
// MapGpuScene.cpp의 CMapGpuScene::Prepare_Frame에서 ActiveOwners·SeparateDraws 값을 읽는다.
struct MEMBER_RESULT final
{
	bool Valid = false;
	uint32_t ActiveOwners = 0u;
	uint64_t SeparateDraws = 0u;
};

// owner thread의 이번 프레임 배열만 차용한다. claimed lane은 호출자가 앞서 지운 값을 유지하고,
// 다른 member가 기록한 ActiveMeshes는 OR로 보존한다. callback은 이 호출 동안 입력을 바꾸지 않는다.
// 모든 크기 검사를 쓰기 전에 끝내며, 잘못된 입력은 span과 callback을 전혀 변경/호출하지 않는다.
// 호출 위치 · MapGpuScene.cpp의 CMapGpuScene::Prepare_Frame (반환값을 memberResult에 저장)
template <typename Instance, typename IsClaimed, typename IsVisible>
MEMBER_RESULT Prepare_Member(
	span<const Instance> instances,
	size_t meshCount,
	size_t activeFirst,
	size_t instanceStride,
	span<uint32_t> active,
	span<uint8_t> activeMeshes,
	IsClaimed isClaimed,
	IsVisible isVisible)
{
	if (instanceStride != instances.size() || activeMeshes.size() != meshCount ||
		instances.size() > (numeric_limits<uint32_t>::max)() || meshCount > (numeric_limits<uint32_t>::max)() ||
		activeFirst > active.size() || (meshCount != 0u && instanceStride > (active.size() - activeFirst) / meshCount))
	{
		return {};
	}

	MEMBER_RESULT result;
	result.Valid = true;
	span<uint32_t> firstLane;
	bool prepared = false;
	for (size_t mesh = 0u; mesh < meshCount; ++mesh)
	{
		// 판단 1. HLOD claim 판정은 mesh 순서를 그대로 유지한다. 0-instance도 기존 draw 상한에 포함된다.
		if (isClaimed(static_cast<uint32_t>(mesh)))
		{
			continue;
		}
		++result.SeparateDraws;
		span<uint32_t> lane = active.subspan(activeFirst + mesh * instanceStride, instanceStride);
		if (!prepared)
		{
			// visibility의 다섯 flag는 mesh와 무관하다. 첫 원본 mesh에서 한 번 평가하며
			// 같은 순회에서 고유 instance 분모를 세어 뒤의 owner 재순회를 없앤다.
			for (size_t index = 0u; index < instances.size(); ++index)
			{
				const uint32_t visible = isVisible(instances[index]) ? 1u : 0u;
				lane[index] = visible;
				result.ActiveOwners += visible;
			}
			firstLane = lane;
			prepared = true;
		}
		else if (!lane.empty())
		{
			// 각 mesh는 독립된 연속 lane이다. 별도 scratch 할당 없이 첫 결과를 복사한다.
			std::copy_n(firstLane.begin(), instanceStride, lane.begin());
		}
		if (result.ActiveOwners != 0u)
		{
			activeMeshes[mesh] |= uint8_t(1u);
		}
	}
	return result;
}
NS_END
NS_END
