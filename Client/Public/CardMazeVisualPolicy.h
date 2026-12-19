#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

// The single translucent card-maze floor that must draw before world
// sprites in BLEND. Both stable IDs must match; nothing else is promoted.
// 대표 호출 위치 · MapAssetObject.cpp의 CMapAssetObject::Render_Group
// 카드 미로 바닥 표시를 받는 정확한 맵 배치인지 placementId와 에셋 ID를 함께 대조한다.
inline bool IsCardMazeFloorReceiver(uint64_t placementId, string_view assetId)
{
	return placementId == 10296705976280178153ull &&
		   assetId == "MAP_3C514C107BAB_LV_OCN_FORGOTTENIS_PLANE01_SM_OVR_017DC7A6977C";
}

// The eight card-maze floor symbol groups that use bounded retry.
// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sync_MazeMark
// 지정한 연출 그룹 ID가 카드 미로 바닥 표식으로 지정된 그룹 집합에 속하는지 확인한다.
inline bool IsCardMazeMarkGroup(string_view asset)
{
	constexpr array<string_view, 8> ids = {
		"cardmaze.mark.heart",
		"cardmaze.mark.spade",
		"cardmaze.mark.club",
		"cardmaze.mark.diamond",
		"cardmaze.exit.heart",
		"cardmaze.exit.spade",
		"cardmaze.exit.club",
		"cardmaze.exit.diamond"};
	for (const auto id : ids)
	{
		if (asset == id)
		{
			return true;
		}
	}
	return false;
}

// Per mark occurrence: first attempt plus at most two retries, at least
// one second apart. A new Effect cache generation restarts the budget.
// CKoukuSaydonPresentationPlayer::CARD가 mazeRetry 멤버로 함께 보관하는 상태다. generation, nextAttemptMs 값은 이 멤버에 속한다.
struct CARD_MAZE_MARK_RETRY final
{
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sync_MazeMark
	// generation 값이 value와 같은 경우 이 단계에서 반환한다.
	void ObserveGeneration(uint64_t value)
	{
		if (generation == value)
		{
			return;
		}
		generation = value;
		attempts = 0;
		nextAttemptMs = 0;
	}
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sync_MazeMark
	// attempts 값이 3u 이상인 경우 또는 nowMs 값이 nextAttemptMs 미만인 경우 false를 반환한다.
	bool TryBegin(uint64_t nowMs)
	{
		// 판단 1. Client::CKoukuSaydonPresentationPlayer::Update_BingoBombs에서 이 반환값을 받으면 현재 항목을 건너뛴다.
		if (attempts >= 3u || nowMs < nextAttemptMs)
		{
			return false;
		}
		++attempts;
		Defer(nowMs);
		return true;
	}
	// 대표 호출 위치 · CARD_MAZE_MARK_RETRY::TryBegin
	// nowMs 입력으로 계산한 값을 nextAttemptMs에 저장해 다음 처리에서 사용한다.
	void Defer(uint64_t nowMs)
	{
		constexpr auto maximum = (numeric_limits<uint64_t>::max)();
		nextAttemptMs = nowMs > maximum - 1000u ? maximum : nowMs + 1000u;
	}
	uint64_t generation = (numeric_limits<uint64_t>::max)();
	uint64_t nextAttemptMs = 0;
	uint32_t attempts = 0;
};
NS_END
