#pragma once

#include "Network/PacketMessages.h"
#include "Client_StdDefines.h"

NS_BEGIN(Client)
enum class MONSTER_PRESENTATION_ACTION_KIND : uint8_t
{
	IDLE,
	CHASE,
	ATTACK,
	DEAD
};

// CMonsterPresentationContract::Project의 매개변수 형식으로 쓰인다.
struct MONSTER_PRESENTATION_ACTION_STATE final
{
	MONSTER_PRESENTATION_ACTION_KIND eLastKind = MONSTER_PRESENTATION_ACTION_KIND::IDLE;
	uint32_t iLastOccurrenceStartTick = 0u;
	uint32_t iAttackOccurrenceStartTick = 0u;
	bool hasProjectedAction = false;
};

// CMonsterPresentationContract::Project에서 지역 선언에 쓰는 형식이다.
struct MONSTER_PRESENTATION_ACTION_FRAME final
{
	MONSTER_PRESENTATION_ACTION_KIND eKind = MONSTER_PRESENTATION_ACTION_KIND::IDLE;
	uint32_t iOccurrenceStartTick = 0u;
	bool shouldRestartClip = false;
	bool isLoop = true;
};

/* Server exposes WINDUP/ACTIVE/RECOVERY as separate simulation states, but
	all three present one authored attack clip. WINDUP owns the occurrence edge;
	ACTIVE and RECOVERY keep that token so snapshots cannot restart the clip.
	A late join that first observes ACTIVE still starts the clip exactly once. */
class CMonsterPresentationContract final
{
public:
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (entityId에 entity.iNetEntityId 전달)
	// 0u 값이 presentationCount와 같은 경우 0을 반환한다.
	static size_t Select_AttackPresentation(
		LostArk::Shared::NET_ENTITY_ID entityId, uint32_t occurrenceStartTick, size_t presentationCount) noexcept
	{
		if (0u == presentationCount)
		{
			return 0u;
		}
		const uint64_t seed =
			static_cast<uint64_t>(entityId) * 0x9E3779B185EBCA87ull + static_cast<uint64_t>(occurrenceStartTick);
		return static_cast<size_t>(seed % presentationCount);
	}

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (action에 entity.eAction 전달)
	// state.eLastKind에 frame.eKind 값을 기록한다. 반환할 frame의 eKind에 MONSTER_PRESENTATION_ACTION_KIND::CHASE를 기록한다. isLoop에는 false를 대응시킨다.
	static MONSTER_PRESENTATION_ACTION_FRAME Project(
		LostArk::Shared::WORLD_ENTITY_ACTION action,
		uint32_t actionStartTick,
		MONSTER_PRESENTATION_ACTION_STATE& state) noexcept
	{
		MONSTER_PRESENTATION_ACTION_FRAME frame{};
		switch (action)
		{
		case LostArk::Shared::WORLD_ENTITY_ACTION::CHASE:
			frame.eKind = MONSTER_PRESENTATION_ACTION_KIND::CHASE;
			break;
		case LostArk::Shared::WORLD_ENTITY_ACTION::PATTERN_WINDUP:
		case LostArk::Shared::WORLD_ENTITY_ACTION::PATTERN_ACTIVE:
		case LostArk::Shared::WORLD_ENTITY_ACTION::PATTERN_RECOVERY:
			frame.eKind = MONSTER_PRESENTATION_ACTION_KIND::ATTACK;
			frame.isLoop = false;
			break;
		case LostArk::Shared::WORLD_ENTITY_ACTION::DEAD:
			frame.eKind = MONSTER_PRESENTATION_ACTION_KIND::DEAD;
			frame.isLoop = false;
			break;
		default:
			frame.eKind = MONSTER_PRESENTATION_ACTION_KIND::IDLE;
			break;
		}

		// 판단 1. MONSTER_PRESENTATION_ACTION_KIND::ATTACK == frame.eKind에 따라 실행 대상이 갈린다. 이 조건이면
		// frame.iOccurrenceStartTick 갱신을 수행하고 반대쪽은 state.iAttackOccurrenceStartTick 갱신을 수행한다.
		if (MONSTER_PRESENTATION_ACTION_KIND::ATTACK == frame.eKind)
		{
			const bool beginsOccurrence =
				LostArk::Shared::WORLD_ENTITY_ACTION::PATTERN_WINDUP == action || !state.hasProjectedAction ||
				MONSTER_PRESENTATION_ACTION_KIND::ATTACK != state.eLastKind || 0u == state.iAttackOccurrenceStartTick;
			if (beginsOccurrence)
			{
				state.iAttackOccurrenceStartTick = actionStartTick;
			}
			frame.iOccurrenceStartTick = state.iAttackOccurrenceStartTick;
		}
		else
		{
			state.iAttackOccurrenceStartTick = 0u;
			frame.iOccurrenceStartTick = actionStartTick;
		}

		frame.shouldRestartClip = !state.hasProjectedAction || state.eLastKind != frame.eKind ||
								  state.iLastOccurrenceStartTick != frame.iOccurrenceStartTick;
		state.eLastKind = frame.eKind;
		state.iLastOccurrenceStartTick = frame.iOccurrenceStartTick;
		state.hasProjectedAction = true;
		return frame;
	}
};
NS_END
