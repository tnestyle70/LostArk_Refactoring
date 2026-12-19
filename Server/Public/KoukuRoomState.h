#pragma once

#include "Server_Defines.h"
#include "KoukuSaydonLogicRuntime.h"

NS_BEGIN(LostArk::Server)

// 한 방의 빙고 보드, 현재 duration, 수명 식별자를 함께 보관한다. 저작 설정은 실행을 시작할 때 복사한다.
// 빙고판·폭탄·망치와 진행 시계를 한 방에서 소유한다. 보드 세대로 같은 방의 이전 판과 현재 판을 구분한다.
struct KOUKU_BINGO_ROOM_STATE final
{
	CKoukuBingoRuntime Board;

	// 빙고 동작의 활성화·종료 틱과 다음 폭탄·망치·광기 판정 시각을 보관한다. 소유자와 패턴 순번으로 어느 실행의 예약인지 구분한다.
	struct DURATION final
	{
		LostArk::Shared::NET_ENTITY_ID iOwnerId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		uint32_t iPatternSequence = 0u, iEndTick = 0u, iActivationTick = 0u;
		BOSS_BINGO_BOARD_SETTINGS Settings;
		bool bActivated = false, bInitializeCells = false;
		uint32_t iNextBombTick = 0u, iNextHammerTick = 0u, iNextMadnessTick = 0u;
		uint32_t iMarkedBombCount = 0u;
		float fHammerHalfForwardM = 0.f, fHammerHalfWidthM = 0.f;
		bool bEncounterOwned = false, bSpecialPatternPending = false;
		bool bLastLineCompletionSucceeded = false;
		bool bLineRewardSinceLastJudgement = false;
		uint32_t iLastLineJudgementTick = 0u;

		// 빙고 망치의 기준 칸과 시작 틱을 두 망치 슬롯별로 보관한다. 다음 틱에도 같은 칸에서 진행 시간을 계산한다.
		struct HAMMER
		{
			int32_t anchor = -1;
			uint32_t startTick = 0u;
		};

		array<HAMMER, 2u> Hammers{};
	};

	DURATION Duration;
	uint32_t iBoardEpoch = 0u;
	// Debug 단독 시연의 요청자를 추적하여 사망·퇴장·단계 이동 뒤 보드가 남지 않게 한다.
	// 정식 encounter 보드는 기존 duration/epoch가 소유하며 이 값은 0이다.
	LostArk::Shared::PLAYER_ID iDebugOwnerPlayerId = 0u;
};

// 보드의 플레이어·표적과, 이번 이동에서 접촉을 확인할 직전 위치·tick을 같은 방에서만 보관한다.
// 방의 카드 미로 보드·행진 시작 tick·주기(ms)를 보관한다. 플레이어별 직전 위치와 접촉 tick을 다음 판정에서 비교한다.
struct KOUKU_CARD_MAZE_ROOM_STATE final
{
	CKoukuCardMazeRuntime Board;
	uint32_t iMarchStartTick = 0u;
	uint32_t iCycleMs = 0u;
	map<LostArk::Shared::PLAYER_ID, pair<float, float>> PreviousPositions;
	map<LostArk::Shared::PLAYER_ID, uint32_t> ContactTicks;
	LostArk::Shared::NET_ENTITY_ID iClownBoxId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	uint32_t iClownBoxDueTick = 0u;
	bool bClownBoxDestroyed = false;
};

NS_END
