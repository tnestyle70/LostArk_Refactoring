#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

/* One process-wide developer presentation contract.  Every Client replication
   instance consumes a revisioned snapshot, so changing Levels cannot silently
   restore an older mixture of boss/player geometry switches. */
// DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools에서 지역 선언에 쓰고, ClientReplication.cpp의 CClientReplication::Apply_CombatDebugVisibility에서 매개변수로 받는다.
struct COMBAT_DEBUG_VISIBILITY_SNAPSHOT final
{
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Set_GlobalCombatDebugVisibility
	// bPlayerBodyCollider, bBossBodyCollider, bBossPatternHitPulse, bBossStageGeometry 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
	bool_t Has_SameVisibility(const COMBAT_DEBUG_VISIBILITY_SNAPSHOT& Other) const
	{
		return bPlayerBodyCollider == Other.bPlayerBodyCollider && bBossBodyCollider == Other.bBossBodyCollider &&
			   bBossPatternHitPulse == Other.bBossPatternHitPulse && bBossStageGeometry == Other.bBossStageGeometry &&
			   bCombatObjectHit == Other.bCombatObjectHit && bCounterProxy == Other.bCounterProxy &&
			   bPlayerSkillHitGeometry == Other.bPlayerSkillHitGeometry;
	}

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Set_GlobalCombatDebugVisibility (iCurrent에 g_CombatDebugVisibility.iRevision 전달)
	// (std::numeric_limits<std::uint64_t>::max)() == iCurrent 조건을 만족하는 경우 1u를 반환한다. 그 밖에는 iCurrent + 1u를 반환한다.
	static uint64_t Next_Revision(const uint64_t iCurrent)
	{
		return (numeric_limits<uint64_t>::max)() == iCurrent ? 1u : iCurrent + 1u;
	}
	bool_t bBossBodyCollider = false;
	bool_t bBossPatternHitPulse = true;
	bool_t bBossStageGeometry = true;
	bool_t bCombatObjectHit = true;
	bool_t bCounterProxy = true;
	bool_t bPlayerSkillHitGeometry = true;
	uint64_t iRevision = 0u;
	bool_t bPlayerBodyCollider = false;
};

/* Pure display clock for Server-owned combat-object geometry. CONTACT shapes
   remain live with the replicated object. TIMED rows mirror the authored
   Server pulse clock and stay visible for one short inspection window after
   each pulse; neither path performs Client-side hit judgment. */
class COMBAT_OBJECT_HIT_DEBUG_CLOCK final
{
public:
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Draw_CombatObjectHitAreaDebug 내부 람다
	static bool_t Is_Visible(
		const bool_t bContact,
		const uint32_t iCurrentServerTick,
		const uint32_t iSpawnTick,
		const uint32_t iAtMs,
		const uint32_t iRepeatCount,
		const uint32_t iRepeatIntervalMs,
		const uint32_t iFixedTickHz = 30u,
		const uint32_t iPulseWindowMs = 300u)
	{
		if (0u == iCurrentServerTick || 0u == iSpawnTick || 0u == iFixedTickHz || 0u == iRepeatCount ||
			static_cast<int32_t>(iCurrentServerTick - iSpawnTick) < 0)
		{
			return false;
		}
		// 판단 1. bContact 조건이 켜진 경우 true를 반환한다.
		if (bContact)
		{
			return true;
		}

		const uint64_t iAgeTicks = iCurrentServerTick - iSpawnTick;
		const uint64_t iPulseWindowTicks = Milliseconds_ToTicks(iPulseWindowMs, iFixedTickHz);
		for (uint32_t iPulse = 0u; iPulse < iRepeatCount; ++iPulse)
		{
			const uint64_t iDueMs = static_cast<uint64_t>(iAtMs) + static_cast<uint64_t>(iPulse) * iRepeatIntervalMs;
			const uint64_t iDueTicks = Milliseconds_ToTicks(iDueMs, iFixedTickHz);
			if (iAgeTicks >= iDueTicks && iAgeTicks <= iDueTicks + iPulseWindowTicks)
			{
				return true;
			}
		}
		return false;
	}

private:
	// 호출 위치 · COMBAT_OBJECT_HIT_DEBUG_CLOCK::Is_Visible (반환값을 iPulseWindowTicks에 저장)
	// 밀리초와 고정 틱 주파수의 곱을 1000으로 나누어 올림한다. 0밀리초는 0틱으로 유지한다.
	static uint64_t Milliseconds_ToTicks(const uint64_t iMilliseconds, const uint32_t iFixedTickHz)
	{
		return (iMilliseconds * iFixedTickHz + 999u) / 1000u;
	}
};

NS_END
