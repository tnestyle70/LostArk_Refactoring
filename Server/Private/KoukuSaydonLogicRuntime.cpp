// 쿠크 패턴의 시간·공간 판정과 결과 적용을 진행하고, 빙고 보드·폭탄·카드 미로의 실행 상태를 갱신한다.

#include "KoukuSaydonLogicRuntime.h"
#include "Server_Defines.h"
#include "ServerCombatHitRuntime.h"
#include "PlayerSkillSystem.h"
#include "KoukuSaydonBrain.h"
#include "ServerCollisionSystem.h"
#include "ServerNavigation.h"
#include "Gameplay/CombatCollisionContract.h"
#include "Gameplay/WorldCollisionContract.h"
#include "KoukuLogicRegion.h"

using namespace LostArk::Server::KoukuLogicRegion;

using namespace LostArk::Shared;

using namespace LostArk::Shared::WorldCollision;

NS_BEGIN(LostArk::Server)

// 검사 호출 · Run_GuideHazardPolicyContracts(ServerGameplayContractTests_KoukuOverlap.cpp)
float CKoukuSaydonLogicRuntime::Predict_ContactRisk(
	const SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const KOUKUSAYDON_LOGIC_LEDGER& ledger,
	const SERVER_PLAYER& probe,
	const uint32_t serverTick,
	const uint32_t horizonMs)
{
	// 판단 1. 살아 있는 보스의 현재 패턴 회차와 같은 장부만 다가올 접촉을 예측할 수 있다. 이미 끝난 회차의 창은 위험 점수에 넣지 않는다.
	if (!ledger.Is_Active() || !boss.iCurrentHp || ledger.iPatternSequence != boss.iPatternSequence)
	{
		return 0.f;
	}

	float risk = 0.f;
	const auto horizon = Ticks_FromMs((std::min)(horizonMs, 5000u));

	for (const auto& state : ledger.Windows)
	{
		if (state.bClosed || state.iWindowIndex >= pattern.LogicWindows.size())
		{
			continue;
		}

		const auto& window = pattern.LogicWindows[state.iWindowIndex];

		if (window.eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA &&
			window.eKind != BOSS_PATTERN_LOGIC_KIND::AREA_OVERLAP)
		{
			continue;
		}

		if (!window.strOwnerWorldOccurrenceId.empty() &&
			ledger.RetiredWorldOccurrences.contains(window.strOwnerWorldOccurrenceId))
		{
			continue;
		}

		if (window.eKind == BOSS_PATTERN_LOGIC_KIND::ENTER_AREA && !window.bRearmOnExit &&
			!window.bRepeatAfterKnockback && !window.iRepeatIntervalMs)
		{
			const auto answer = state.Answers.find(probe.iPlayerId);

			if (answer != state.Answers.end() && answer->second == KOUKUSAYDON_LOGIC_ANSWER::SUCCESS)
			{
				continue;
			}
		}

		const auto& results = window.bInsideIsFail ? window.OnFail : window.OnSuccess;
		float severity = 0.f;

		for (const auto& result : results)
		{
			if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH ||
				result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::RAID_WIPE)
			{
				severity = 5.f;
			}
			else if (
				result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE ||
				result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE ||
				result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FEAR ||
				result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::CAPTURE_PLAYER ||
				result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::GRAB_TO_WORLD_OBJECT)
			{
				severity = (std::max)(severity, 1.f);
			}
		}

		if (!severity)
		{
			continue;
		}

		bool contact = false;

		for (uint32_t step = 0u; step <= horizon && !contact; ++step)
		{
			const auto tick = Add_Ticks(serverTick, step);

			if (!Has_ReachedTick(tick, state.iStartTick))
			{
				continue;
			}

			const bool end = Has_ReachedTick(tick, state.iEndTick);

			if (end && tick != state.iEndTick)
			{
				break;
			}

			if (window.iRepeatIntervalMs && end)
			{
				break;
			}

			if (window.eKind == BOSS_PATTERN_LOGIC_KIND::AREA_OVERLAP && !window.iRepeatIntervalMs && !end)
			{
				continue;
			}

			const auto elapsed = tick - ledger.iPatternStartTick;

			for (const auto& authored : window.CardRegions)
			{
				const auto& region = Window_Region(authored, state);

				// 판단 2. 먼저 현재 틱의 영역 안에 있는지 본다. 그 지점에서 놓쳤으면 같은 창의 시작·종료 틱을 기준으로 선형 충돌체, 이동 원, 월드 박스의 통과를 차례로 검사한다.
				//   네 경로 중 하나라도 접촉이면 나머지는 계산하지 않고 해당 영역에서 순회를 끝낸다. 모두 빗나가면 다음 영역을 계속 본다.
				if (Contains_LogicRegion(region, boss, probe, elapsed) ||
					Swept_LinearColliderContainsPlayer(
						region,
						boss,
						probe,
						elapsed,
						state.iStartTick - ledger.iPatternStartTick,
						state.iEndTick - ledger.iPatternStartTick) ||
					Swept_CenteredWorldCircleContainsPlayer(
						region,
						boss,
						probe,
						elapsed,
						state.iStartTick - ledger.iPatternStartTick,
						state.iEndTick - ledger.iPatternStartTick) ||
					Swept_WorldBoxContainsPlayer(
						region,
						boss,
						probe,
						elapsed,
						state.iStartTick - ledger.iPatternStartTick,
						state.iEndTick - ledger.iPatternStartTick))
				{
					contact = true;
					break;
				}
			}
		}

		if (contact)
		{
			risk += severity;
		}
	}

	return risk;
}

// 호출 · CGameRoom::Apply_KoukuGateEntryCard(GameRoom_KoukuPlayerCommands.cpp)
void CKoukuSaydonLogicRuntime::Assign_EncounterCard(
	SERVER_PLAYER& player,
	const LostArk::Shared::NET_ENTITY_ID encounterOwnerId,
	const uint32_t serverTick,
	const uint8_t unavailableSymbols)
{
	if (player.Is_Guide())
	{
		return;
	}

	if (0u == player.iCurrentHp || PLAYER_ACTION_STATE::DEAD == player.eAction ||
		INVALID_NET_ENTITY_ID == encounterOwnerId)
	{
		return;
	}

	// 판단 1. 문양과 색이 이미 정해졌으면 이번 배정에서 다시 뽑지 않는다. 새 배정이 필요한 경우에만 다른 참가자가 쓰는 문양을 제외한 후보를 만든다.
	if (MECHANIC_CARD_SYMBOL::NONE != player.eMechanicCardSymbol &&
		MECHANIC_CARD_COLOR::NONE != player.eMechanicCardColor)
	{
		return;
	}

	const uint64_t roll = Mix(
		(static_cast<uint64_t>(encounterOwnerId) << 32) ^ (static_cast<uint64_t>(player.iPlayerId) << 8) ^ serverTick);
	uint8_t available[4]{};
	uint32_t count = 0u;

	for (uint8_t symbol = 1u; symbol <= 4u; ++symbol)
	{
		if (0u == (unavailableSymbols & (1u << (symbol - 1u))))
		{
			available[count++] = symbol;
		}
	}

	if (!count)
	{
		return;
	}

	player.eMechanicCardSymbol = static_cast<MECHANIC_CARD_SYMBOL>(available[roll % count]);
	// 색상은 남은 문양 카드 덱과 독립적으로 결정한다.
	player.eMechanicCardColor = 0u == (Mix(roll) & 1u) ? MECHANIC_CARD_COLOR::RED : MECHANIC_CARD_COLOR::BLACK;
}

// 호출 · CKoukuSaydonLogicRuntime::Is_InsideMarioEntry, CGameRoom::Enter_MarioFromPattern(GameRoom_KoukuPlayerCommands.cpp)
bool CKoukuSaydonLogicRuntime::Can_EnterMarioEntry(const SERVER_PLAYER& player) noexcept
{
	return Is_Judgeable(player) && player.eMadnessForm == LostArk::Shared::PLAYER_MADNESS_FORM::CLOWN &&
		   !player.iMarioStage && !player.TriggerMove.isActive && !player.bPatternBound &&
		   !player.bArenaEjectionActive && player.iAttachmentOwnerNetEntityId == LostArk::Shared::INVALID_NET_ENTITY_ID;
}

// 호출 · CGameRoom::Evaluate_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp), CGameRoom::Prepare_KoukuTestTick(GameRoom_KoukuTest.cpp)
bool CKoukuSaydonLogicRuntime::Has_MarioEntry(const BOSS_PATTERN_DEFINITION& pattern) noexcept
{
	return Find_MarioEntryResult(pattern) != nullptr ||
		   (std::ranges::find(
				pattern.LogicWindows,
				BOSS_PATTERN_LOGIC_KIND::PATTERN_COMPLETION_COUNT,
				&BOSS_PATTERN_LOGIC_WINDOW::eKind) != pattern.LogicWindows.end());
}

// 호출 · CKoukuSaydonLogicRuntime::Has_MarioEntry, CGameRoom::Prepare_KoukuTestTick(GameRoom_KoukuTest.cpp)
const LostArk::Server::BOSS_PATTERN_LOGIC_RESULT* CKoukuSaydonLogicRuntime::Find_MarioEntryResult(
	const BOSS_PATTERN_DEFINITION& pattern) noexcept
{
	for (const auto& window : pattern.LogicWindows)
	{
		if (window.eKind == BOSS_PATTERN_LOGIC_KIND::ENTER_AREA && !window.CardRegions.empty() &&
			window.OnSuccess.size() == 1u &&
			window.OnSuccess.front().eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER)
		{
			return &window.OnSuccess.front();
		}
	}

	return nullptr;
}

// 호출 · CGameRoom::Update_KoukuMarioEntry(GameRoom_KoukuTest.cpp)
bool CKoukuSaydonLogicRuntime::Is_InsideMarioEntry(
	const BOSS_PATTERN_DEFINITION& root,
	const SERVER_WORLD_ENTITY& anchor,
	const SERVER_PLAYER& player,
	const uint32_t elapsedTicks,
	const bool honorWindowEnd,
	uint8_t* const matchedStage)
{
	// 판단 1. 마리오 입장 자체가 불가능한 플레이어에게는 입장 영역 안에 서 있어도 진입 판정을 주지 않는다.
	if (!Can_EnterMarioEntry(player))
	{
		return false;
	}

	// 막는 몸체에 닿기 직전 이동이 접촉 여유만큼 먼저 멈춘다. 플레이어 중심이
	// 들어올 때까지 기다리지 않고 같은 경계에 몸체가 닿으면 진입을 인정한다.
	const LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ body{
		player.fPositionX,
		player.fPositionZ,
		PLAYER_HALF_EXTENT_X + CONTACT_MARGIN};

	for (const auto& window : root.LogicWindows)
	{
		if (window.eKind != BOSS_PATTERN_LOGIC_KIND::ENTER_AREA || elapsedTicks < Ticks_FromMs(window.iStartMs) ||
			(honorWindowEnd && elapsedTicks >= Ticks_FromMs(window.iStartMs + window.iDurationMs)) ||
			window.OnSuccess.size() != 1u ||
			window.OnSuccess.front().eKind != BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER)
		{
			continue;
		}

		for (const auto& region : window.CardRegions)
		{
			// 마리오 입장 판정은 패턴의 판정 기록보다 오래 지속된다. 방이 MarioEntryAnchor에
			// 생성 당시의 기준 변환을 고정해 두고 이 검사에 기준점으로 넘긴다.
			auto sampled = region;

			if (sampled.eAnchor == BOSS_LOGIC_REGION_ANCHOR::BOSS_START)
			{
				sampled.eAnchor = BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT;
			}

			LOGIC_REGION_TRANSFORM transform;

			if (!Resolve_LogicRegionTransform(sampled, anchor, elapsedTicks, transform) ||
				((transform.hasGrip || sampled.bCylinder || sampled.bLinearMotion) &&
				 std::abs(player.fPositionY + PLAYER_CENTER_OFFSET_Y - transform.centerY) >
					 transform.halfY + PLAYER_HALF_EXTENT_Y + CONTACT_MARGIN))
			{
				continue;
			}

			if (Intersects_LogicRegion(sampled, anchor, body, elapsedTicks))
			{
				if (matchedStage)
				{
					*matchedStage = window.OnSuccess.front().iMarioEntryStage;
				}

				return true;
			}
		}
	}

	return false;
}

// 호출 · CGameRoom::Update_KoukuPlayerTargets(GameRoom_KoukuTargeting.cpp)
bool CKoukuSaydonLogicRuntime::Is_PointInsideRegion(
	const BOSS_LOGIC_REGION& region, const SERVER_WORLD_ENTITY& boss, const float worldX, const float worldZ) noexcept
{
	if (!std::isfinite(worldX) || !std::isfinite(worldZ) || !std::isfinite(boss.fPositionX) ||
		!std::isfinite(boss.fPositionZ) || !std::isfinite(boss.fYawDegrees))
	{
		return false;
	}

	LOGIC_REGION_TRANSFORM transform;

	if (!region.bSector || region.bReverseSector || region.bLinearMotion || region.WorldTrack.bEnabled ||
		!Resolve_LogicRegionTransform(region, boss, 0u, transform) || !(transform.radiusX > 0.f) ||
		!(transform.radiusZ > 0.f))
	{
		return false;
	}

	// 폭탄 위치는 크기 없는 점으로 판정한다. 공유 타원 부채꼴에서 경계를 포함하는 점
	// 내부 검사를 쓰며 플레이어 반경이나 이웃 영역의 경계 점유 규칙은 더하지 않는다.
	const double radians = double(transform.yaw) * 0.017453292519943295;
	const double dx = double(worldX) - transform.centerX, dz = double(worldZ) - transform.centerZ;
	const double nx = (std::cos(radians) * dx - std::sin(radians) * dz) / transform.radiusX;
	const double nz = (std::sin(radians) * dx + std::cos(radians) * dz) / transform.radiusZ;

	return nx * nx + nz * nz <= 1.0 &&
		   std::abs(std::atan2(nx, nz)) <= double(region.fHalfAngleDegrees) * 0.017453292519943295;
}

// 호출 · CGameRoom::Broadcast_WorldSnapshot(GameRoom_Replication.cpp)
void CKoukuSaydonLogicRuntime::Project_MechanicGauge(
	const SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	const KOUKUSAYDON_LOGIC_LEDGER& ledger,
	const uint32_t serverTick,
	LostArk::Shared::BOSS_COMBAT_SNAPSHOT& snapshot)
{
	using LostArk::Shared::BOSS_MECHANIC_GAUGE_KIND;
	snapshot.eMechanicGaugeKind = BOSS_MECHANIC_GAUGE_KIND::NONE;
	snapshot.iCurrentMechanicGauge = snapshot.iMaximumMechanicGauge = 0u;

	if (!boss.iCurrentHp || !ledger.Is_Active() || boss.strPatternId != pattern.strPatternId ||
		ledger.strPatternId != pattern.strPatternId || ledger.iPatternSequence != boss.iPatternSequence)
	{
		return;
	}

	// 판단 1. 열린 채 남아 있고 실제 정의를 참조하는 창만 기믹 게이지에 투영한다. 닫힌 창의 이전 진행량으로 현재 게이지를 표시하지 않는다.
	for (const auto& state : ledger.Windows)
	{
		if (!state.bOpened || state.bClosed || state.iWindowIndex >= pattern.LogicWindows.size() ||
			!Has_ReachedTick(serverTick, state.iStartTick) || Has_ReachedTick(serverTick, state.iEndTick))
		{
			continue;
		}

		const auto& window = pattern.LogicWindows[state.iWindowIndex];

		if (window.eKind != BOSS_PATTERN_LOGIC_KIND::STAGGER_WINDOW || !window.iThreshold)
		{
			continue;
		}

		const auto maximum = boss.iKoukuItemStaggerMaximum;
		snapshot.eMechanicGaugeKind = BOSS_MECHANIC_GAUGE_KIND::STAGGER;
		snapshot.iMaximumMechanicGauge = maximum;
		snapshot.iCurrentMechanicGauge = maximum - (std::min)(boss.iKoukuItemStaggerCredit, maximum);
		return;
	}

	// 폭발도 상위 패턴의 시간축에 예약한다. 폭발 직전 13초는 블랙홀
	// 피해 구간이며 이 예약 자체가 패턴을 판정하거나 취소하지 않는다.
	constexpr uint32_t blackHoleMs = 13000u;

	for (const auto& cue : ledger.MechanicTriggers)
	{
		if (cue.bStarted || cue.iIndex >= pattern.MechanicTriggers.size())
		{
			continue;
		}

		const auto& trigger = pattern.MechanicTriggers[cue.iIndex];

		if (trigger.eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BINGO_DETONATION || trigger.iStartMs < blackHoleMs ||
			!boss.iMaximumHp)
		{
			continue;
		}

		const auto start = Add_Ticks(ledger.iPatternStartTick, Ticks_FromMs(trigger.iStartMs - blackHoleMs));

		if (!Has_ReachedTick(serverTick, start) || Has_ReachedTick(serverTick, cue.iStartTick))
		{
			continue;
		}

		snapshot.eMechanicGaugeKind = BOSS_MECHANIC_GAUGE_KIND::BOSS_HP;
		snapshot.iCurrentMechanicGauge = (std::min)(boss.iCurrentHp, boss.iMaximumHp);
		snapshot.iMaximumMechanicGauge = boss.iMaximumHp;
		return;
	}
}

void CKoukuSaydonLogicRuntime::Order_ContactWindows(vector<uint32_t>& entries, const BOSS_PATTERN_DEFINITION& pattern)
{
	using ENTRY = pair<pair<int64_t, string_view>, uint32_t>;
	vector<ENTRY> ordered;
	ordered.reserve(entries.size());

	for (const auto& item : entries)
	{
		ordered.emplace_back(
			pair{
				-static_cast<int64_t>(pattern.LogicWindows[item].iContactPriority),
				string_view(pattern.LogicWindows[item].strWindowId)},
			item);
	}

	std::ranges::sort(ordered, std::less{}, &ENTRY::first);

	for (size_t index = 0; index < entries.size(); ++index)
	{
		entries[index] = ordered[index].second;
	}
}

void CKoukuSaydonLogicRuntime::Order_MechanicTriggers(
	vector<KOUKUSAYDON_LOGIC_CUE_STATE>& entries, const BOSS_PATTERN_DEFINITION& pattern)
{
	using ENTRY = pair<uint32_t, KOUKUSAYDON_LOGIC_CUE_STATE>;
	vector<ENTRY> ordered;
	ordered.reserve(entries.size());

	for (const auto& item : entries)
	{
		ordered.emplace_back(pattern.MechanicTriggers[item.iIndex].iStartMs, item);
	}

	std::ranges::stable_sort(ordered, std::less{}, &ENTRY::first);

	for (size_t index = 0; index < entries.size(); ++index)
	{
		entries[index] = ordered[index].second;
	}
}

// 호출 · CGameRoom::Prepare_KoukuTestTick(GameRoom_KoukuTest.cpp), CGameRoom::Update_KoukuActorContacts(GameRoom_KoukuMechanics.cpp)
void CKoukuSaydonLogicRuntime::Build(
	const BOSS_PATTERN_DEFINITION& pattern,
	const SERVER_WORLD_ENTITY& boss,
	const uint32_t startTick,
	KOUKUSAYDON_LOGIC_LEDGER& outLedger)
{
	KOUKUSAYDON_LOGIC_LEDGER ledger{};
	ledger.strPatternId = pattern.strPatternId;
	ledger.iPatternSequence = boss.iPatternSequence;
	ledger.iPatternStartTick = startTick;
	map<string, pair<uint32_t, uint32_t>> scheduledDance;

	for (size_t index = 0u; index < pattern.LogicWindows.size(); ++index)
	{
		const BOSS_PATTERN_LOGIC_WINDOW& window = pattern.LogicWindows[index];
		KOUKUSAYDON_LOGIC_WINDOW_STATE state{};
		state.iWindowIndex = static_cast<uint32_t>(index);

		// 판단 1. 주기와 WORLD 소유 발생 ID를 함께 가진 창에서만 해당 월드 시퀀스를 찾아 광기 원천을 연결한다. 다른 시퀀스의 반복 피해를 광기 획득으로 세지 않는다.
		if (window.iRepeatIntervalMs && !window.strOwnerWorldOccurrenceId.empty())
		{
			for (const auto& world : pattern.WorldSequences)
			{
				// 판단 1-1. 실제 occurrence와 저작된 광기 표시가 모두 일치해야 공·다른 월드 원천의 종류를 구별한다. 같은 시각에 재생된 일반 이펙트에서 광기를 얻지 않는다.
				if (world.strOccurrenceId == window.strOwnerWorldOccurrenceId && world.bAuthoredMadness)
				{
					if (world.strInstanceId == "world.object.instance.kouku.mario_circus_ball.aura")
					{
						state.iMadnessSource = 1u;
					}
					else if (
						world.strInstanceId == "world.object.instance.kouku.odd_doll.large.att_battle_2_01" ||
						world.strInstanceId == "world.object.instance.kouku.odd_doll.att_battle_2_01")
					{
						state.iMadnessSource = 2u;
					}

					state.iMadnessContactIntervalMs = window.iRepeatIntervalMs;
					break;
				}
			}
		}

		state.iStartTick = Add_Ticks(startTick, Ticks_FromMs(window.iStartMs));
		state.iEndTick = Add_Ticks(startTick, Ticks_FromMs(window.iStartMs + window.iDurationMs));

		// 판단 2. 다른 창이 이번 부착을 유지한다면 그 occurrence를 같은 패턴에서 찾아 유지 시간대를 정한다. 단순히 현재 창 길이를 부착 기한으로 쓰지 않는다.
		if (!window.strHoldLogicOccurrenceId.empty())
		{
			auto hold = pattern.LogicWindows.begin();

			for (; hold != pattern.LogicWindows.end(); ++hold)
			{
				const auto& row = *hold;

				if (row.strWindowId == window.strHoldLogicOccurrenceId &&
					row.eKind == BOSS_PATTERN_LOGIC_KIND::ATTACHMENT_HOLD)
				{
					break;
				}
			}

			if (hold != pattern.LogicWindows.end())
			{
				state.iHoldStartTick = Add_Ticks(startTick, Ticks_FromMs(hold->iStartMs));
				state.iHoldEndTick = Add_Ticks(startTick, Ticks_FromMs(hold->iStartMs + hold->iDurationMs));
			}
		}

		// 판단 3. 자세 입력 창은 춤 동작이 진행 중이라는 상태와 입력 가능한 구간을 함께 준비한다. 한 프레임의 버튼 입력을 아무 시각에나 받아들이지 않는다.
		if (BOSS_PATTERN_LOGIC_KIND::POSE_INPUT == window.eKind)
		{
			ledger.bDanceActive = true;

			const auto parentScope = window.strWindowId.find(".pattern.");
			const auto lane = window.strWindowId.rfind(".logic.");

			// 판단 3-1. 패턴과 레인의 범위를 ID에서 모두 찾은 경우만 같은 춤 구간의 시작·종료를 묶는다. 공통 접두사가 없는 두 자세 창을 하나로 합치지 않는다.
			if (parentScope != string::npos && lane != string::npos && lane > parentScope)
			{
				const auto scope = window.strWindowId.substr(0u, lane);
				const auto end = window.iStartMs + window.iDurationMs;
				const auto found = scheduledDance.find(scope);

				if (found == scheduledDance.end())
				{
					scheduledDance.emplace(scope, std::make_pair(window.iStartMs, end));
				}
				else
				{
					found->second.first = (std::min)(found->second.first, window.iStartMs);
					found->second.second = (std::max)(found->second.second, end);
				}
			}
			else
			{
				ledger.eHudMode = LostArk::Shared::KOUKU_HUD_MODE::DANCE;
			}
		}

		ledger.Windows.push_back(std::move(state));

		if (window.eKind == BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT)
		{
			ledger.ContactWindowOrder.push_back(static_cast<uint32_t>(index));
		}
	}

	for (const auto& [scope, interval] : scheduledDance)
	{
		(void)scope;
		ledger.ScheduledDanceIntervals.emplace_back(
			Add_Ticks(startTick, Ticks_FromMs(interval.first)),
			Add_Ticks(startTick, Ticks_FromMs(interval.second)));
	}

	Order_ContactWindows(ledger.ContactWindowOrder, pattern);

	for (size_t index = 0u; index < pattern.MechanicTriggers.size(); ++index)
	{
		const auto& trigger = pattern.MechanicTriggers[index];

		if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SHOWTIME_PLAYER_TARGETS ||
			trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_TRACK_TARGET ||
			trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::PURSUIT_PROJECTILES ||
			trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_RANDOM_TARGET_PRESENTATION)
		{
			KOUKUSAYDON_PLAYER_TARGET_WINDOW_STATE state;
			state.iTriggerIndex = static_cast<uint32_t>(index);
			state.iStartTick = Add_Ticks(startTick, Ticks_FromMs(trigger.iStartMs));
			state.iEndTick = Add_Ticks(startTick, Ticks_FromMs(trigger.iStartMs + trigger.iDurationMs));

			// 판단 4. 일회성 추적 Trigger는 시각 박스의 지속 시간이 한 틱보다 짧아도 생성 틱을 하나 가진다.
			if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::PURSUIT_PROJECTILES &&
				trigger.iSpawnIntervalMs == 0u && !Has_ReachedTick(state.iEndTick, Add_Ticks(state.iStartTick, 1u)))
			{
				state.iEndTick = Add_Ticks(state.iStartTick, 1u);
			}

			if (trigger.ShowtimeBomb)
			{
				state.ShowtimeBomb.iBodyStartTick =
					Add_Ticks(startTick, Ticks_FromMs(trigger.ShowtimeBomb->iBodyStartMs));
			}

			state.iNextFixedTick = state.iStartTick;
			state.iNextRandomTick = state.iStartTick;
			ledger.PlayerTargetWindows.push_back(std::move(state));

			// 표현에서 사용할 대상은 시작 큐를 처리할 때 한 번만 선택한다.
			if (trigger.eKind != BOSS_PATTERN_MECHANIC_TRIGGER_KIND::BOSS_RANDOM_TARGET_PRESENTATION)
			{
				continue;
			}
		}

		KOUKUSAYDON_LOGIC_CUE_STATE cue{};
		cue.iIndex = static_cast<uint32_t>(index);
		cue.iStartTick = Add_Ticks(startTick, Ticks_FromMs(pattern.MechanicTriggers[index].iStartMs));
		ledger.MechanicTriggers.push_back(cue);
	}

	Order_MechanicTriggers(ledger.MechanicTriggers, pattern);

	for (size_t index = 0u; index < pattern.WorldSequences.size(); ++index)
	{
		KOUKUSAYDON_LOGIC_CUE_STATE cue{};
		cue.iIndex = static_cast<uint32_t>(index);
		cue.iStartTick = Add_Ticks(startTick, Ticks_FromMs(pattern.WorldSequences[index].iStartMs));
		ledger.WorldSequences.push_back(cue);
	}

	outLedger = std::move(ledger);
}

// 주요 호출 · CGameRoom::Clear_KoukuSaydonPatternTest(GameRoom_KoukuTest.cpp), CGameRoom::Prepare_KoukuTestTick(GameRoom_KoukuTest.cpp)
void CKoukuSaydonLogicRuntime::Discard(
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	SERVER_WORLD_ENTITY* const pBoss)
{
	if (!ledger.Is_Active())
	{
		return;
	}

	Reveal_CardMazeEntryPlayers(ledger, players);

	// 판단 1. 장부만 남았을 수 있으므로 실제 보스 포인터가 있을 때만 보스의 기믹 표시 수치를 초기화한다.
	if (nullptr != pBoss)
	{
		pBoss->iKoukuItemStaggerMaximum = 0u;
		pBoss->iKoukuItemStaggerCredit = 0u;
		pBoss->iKoukuDamageReductionWindows = 0u;
		pBoss->bKoukuShieldActive = false;
		pBoss->fKoukuShieldArcDegrees = 0.f;
		pBoss->KoukuShieldRegions.clear();
		(void)CBossCombatRuntime::Set_Flag(pBoss->BossCombat, SERVER_BOSS_COMBAT_FLAG::COUNTERABLE, false);
		CBossCombatRuntime::Clear_PatternOutcomes(*pBoss);
	}

	for (const auto& state : ledger.Windows)
	{
		for (const auto& [id, entityId] : state.BoundPlayers)
		{
			const auto found = players.find(id);

			if (found != players.end() && found->second.iNetEntityId == entityId && pBoss &&
				found->second.iPatternBindOwnerNetEntityId == pBoss->iNetEntityId &&
				found->second.iPatternBindSequence == ledger.iPatternSequence)
			{
				found->second.Clear_PatternBindStatus();
			}
		}
	}

	// 판단 2. 폐기할 장부가 실제 보스와 연결됐으면 그 보스가 소유한 플레이어 결박만 풀어 준다. 다른 보스가 잡은 상태를 함께 없애지 않는다.
	if (pBoss)
	{
		for (auto& [id, player] : players)
		{
			if (player.bPatternBound && player.iPatternBindOwnerNetEntityId == pBoss->iNetEntityId &&
				player.iPatternBindSequence == ledger.iPatternSequence)
			{
				player.Clear_PatternBindStatus();
			}
		}
	}

	ledger = {};
}

bool CKoukuSaydonLogicRuntime::Has_IntersectsProbe(
	const vector<BOSS_LOGIC_REGION>& entries,
	SERVER_WORLD_ENTITY& boss,
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	const uint32_t serverTick,
	KOUKUSAYDON_LOGIC_WINDOW_STATE& state,
	const LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ& circle)
{
	for (const auto& region : entries)
	{
		if (Intersects_LogicRegion(Window_Region(region, state), boss, circle, serverTick - ledger.iPatternStartTick))
		{
			return true;
		}
	}

	return false;
}

bool CKoukuSaydonLogicRuntime::Is_Kind(const BOSS_PATTERN_LOGIC_RESULT& result)
{
	return result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::PLAYER_INVULNERABILITY;
}

bool CKoukuSaydonLogicRuntime::Has_IntersectsTarget(
	const vector<BOSS_LOGIC_REGION>& entries,
	SERVER_WORLD_ENTITY& boss,
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	const uint32_t serverTick,
	KOUKUSAYDON_LOGIC_WINDOW_STATE& state,
	const LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ& target)
{
	for (const auto& region : entries)
	{
		if (Intersects_LogicRegion(Window_Region(region, state), boss, target, serverTick - ledger.iPatternStartTick))
		{
			return true;
		}
	}

	return false;
}

bool CKoukuSaydonLogicRuntime::Harmful_Update(const vector<BOSS_PATTERN_LOGIC_RESULT>& results)
{
	for (const auto& result : results)
	{
		if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::RAID_WIPE ||
			result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH ||
			result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE ||
			result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE)
		{
			return true;
		}
	}

	return false;
}

bool CKoukuSaydonLogicRuntime::Is_UpdateKind(const BOSS_PATTERN_LOGIC_RESULT& result)
{
	return result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::RAID_WIPE ||
		   result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH ||
		   (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE && result.iPercent >= 100u);
}

bool CKoukuSaydonLogicRuntime::Matches_IntersectsPlayer(
	SERVER_WORLD_ENTITY& boss,
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	const uint32_t serverTick,
	KOUKUSAYDON_LOGIC_WINDOW_STATE& state,
	SERVER_PLAYER& player,
	const bool enter,
	const BOSS_LOGIC_REGION& region)
{
	const auto elapsed = serverTick - ledger.iPatternStartTick;
	const auto& sampledRegion = Window_Region(region, state);

	return Contains_LogicRegion(sampledRegion, boss, player, elapsed) ||
		   (enter && (Swept_LinearColliderContainsPlayer(
						  sampledRegion,
						  boss,
						  player,
						  elapsed,
						  state.iStartTick - ledger.iPatternStartTick,
						  state.iEndTick - ledger.iPatternStartTick) ||
					  Swept_CenteredWorldCircleContainsPlayer(
						  sampledRegion,
						  boss,
						  player,
						  elapsed,
						  state.iStartTick - ledger.iPatternStartTick,
						  state.iEndTick - ledger.iPatternStartTick) ||
					  Swept_WorldBoxContainsPlayer(
						  sampledRegion,
						  boss,
						  player,
						  elapsed,
						  state.iStartTick - ledger.iPatternStartTick,
						  state.iEndTick - ledger.iPatternStartTick)));
}

auto CKoukuSaydonLogicRuntime::Find_IntersectsPlayer(
	const vector<BOSS_LOGIC_REGION>& entries,
	SERVER_WORLD_ENTITY& boss,
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	const uint32_t serverTick,
	KOUKUSAYDON_LOGIC_WINDOW_STATE& state,
	SERVER_PLAYER& player,
	const bool enter)
{
	for (auto it = std::begin(entries); it != std::end(entries); ++it)
	{
		const auto& region = *it;

		if (Matches_IntersectsPlayer(boss, ledger, serverTick, state, player, enter, region))
		{
			return it;
		}
	}

	return std::end(entries);
}

bool CKoukuSaydonLogicRuntime::Is_GrabResult(const BOSS_PATTERN_LOGIC_RESULT& result)
{
	return BOSS_PATTERN_LOGIC_RESULT_KIND::GRAB_TO_WORLD_OBJECT == result.eKind;
}

// 주요 호출 · CGameRoom::Update_KoukuPatternTails(GameRoom_KoukuTest.cpp), CGameRoom::Update_KoukuSaydonBoss(GameRoom_KoukuSimulation.cpp)
void CKoukuSaydonLogicRuntime::Update(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_DEFINITION& pattern,
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const CGameplayCatalog& catalog,
	const BOSS_ENCOUNTER_MADNESS_POLICY* const pMadnessPolicy,
	const uint32_t serverTick,
	vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents,
	KOUKUSAYDON_LOGIC_OUTPUT& outOutput,
	const CServerNavigation* navigation,
	const CServerCollisionSystem* collision)
{
	if (!ledger.Is_Active() || ledger.strPatternId != pattern.strPatternId)
	{
		return;
	}

	// 판단 1. Parent의 마감이 되었으면 접촉·충전·종료 틱 판정에 앞서 자식 구간을 취소한다.
	for (auto& state : ledger.Windows)
	{
		if (state.bClosed || state.iWindowIndex >= pattern.LogicWindows.size())
		{
			continue;
		}

		const auto& window = pattern.LogicWindows[state.iWindowIndex];

		if ((!window.strOwnerWorldOccurrenceId.empty() &&
			 ledger.RetiredWorldOccurrences.contains(window.strOwnerWorldOccurrenceId)) ||
			(window.bCancelAtEnd && Has_ReachedTick(serverTick, state.iEndTick)))
		{
			state.bChargeStopped = true;
			Close_Window(boss, window, state, players);
		}
	}

	/* 이미 매달린 플레이어는 자신을 잡은 같은 저작 영역을 계속
	따른다. 영역 정의는 카탈로그에 있으므로 접촉 판정 창이
	닫혀도 이동할 수 있다. 월드 객체 트랙이 갈고리를 숨기는 순간
	마감을 현재 틱으로 당겨 방이 부착을 해제한다. */
	for (auto& [hangingPlayerId, hanging] : players)
	{
		(void)hangingPlayerId;

		if (LostArk::Shared::PLAYER_ACTION_STATE::GRABBED != hanging.eAction ||
			LostArk::Shared::PLAYER_ATTACHMENT_SLOT::WORLD_HOOK_TIP != hanging.eAttachmentSlot ||
			hanging.iAttachmentOwnerNetEntityId != boss.iNetEntityId ||
			hanging.iAttachmentPatternSequence != boss.iPatternSequence ||
			hanging.iAttachmentWindowIndex >= pattern.LogicWindows.size())
		{
			continue;
		}

		const BOSS_PATTERN_LOGIC_WINDOW& carrier = pattern.LogicWindows[hanging.iAttachmentWindowIndex];

		if (hanging.iAttachmentRegionIndex >= carrier.CardRegions.size())
		{
			continue;
		}

		if (!Drag_HookedPlayer(
				hanging,
				carrier.CardRegions[hanging.iAttachmentRegionIndex],
				boss,
				serverTick - ledger.iPatternStartTick,
				serverTick,
				navigation))
		{
			hanging.iAttachmentReleaseTick = serverTick;
		}
	}

	for (KOUKUSAYDON_LOGIC_CUE_STATE& cue : ledger.MechanicTriggers)
	{
		if (cue.bStarted || cue.iIndex >= pattern.MechanicTriggers.size() ||
			!Has_ReachedTick(serverTick, cue.iStartTick))
		{
			continue;
		}

		cue.bStarted = true;

		const auto& trigger = pattern.MechanicTriggers[cue.iIndex];

		if (BOSS_PATTERN_MECHANIC_TRIGGER_KIND::HUD_ENTER == trigger.eKind)
		{
			ledger.eHudMode = trigger.eHudMode;
		}
		else if (BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_STAGE_PLAYERS == trigger.eKind)
		{
			(void)Stage_CardMazeEntryPlayers(trigger, ledger, players, navigation, collision, outOutput.strStatus);
		}
		// 판단 2. 미로에서 다음 사람을 숨길 때는 처음 캡처한 참가자 명단과 현재 순번을 사용한다. 방 맵 순회 결과가 매번 달라져 다른 플레이어를 건너뛰지 않게 한다.
		else if (BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_HIDE_NEXT == trigger.eKind)
		{
			Capture_CardMazeEntryRoster(ledger, players);

			if (ledger.iCardMazeNextHiddenPlayer < ledger.CardMazeEntryPlayers.size())
			{
				const auto found = players.find(ledger.CardMazeEntryPlayers[ledger.iCardMazeNextHiddenPlayer++]);

				if (found != players.end() && Is_Judgeable(found->second))
				{
					found->second.CardMaze.flags |= LostArk::Shared::CARD_MAZE_ENTRY_HIDDEN;
				}
			}
		}
		else if (BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CARD_MAZE_ENTER == trigger.eKind)
		{
			(void)Enter_CardMaze(trigger, ledger, players, navigation, collision, outOutput.strStatus);
		}
		else
		{
			auto scheduled = trigger;

			if (trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::CROSS_DIRECTION_CLONES &&
				Has_ReachedTick(
					serverTick,
					Add_Ticks(ledger.iPatternStartTick, Ticks_FromMs(trigger.iStartMs + trigger.iDurationMs))))
			{
				continue;
			}

			if (pattern.bFixedTimelineClock &&
				(trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::REAL_GAZE_TELEPORT ||
				 trigger.eKind == BOSS_PATTERN_MECHANIC_TRIGGER_KIND::SUMMON_PATTERNS))
			{
				const auto deadline =
					Add_Ticks(ledger.iPatternStartTick, Ticks_FromMs(trigger.iStartMs + trigger.iDurationMs));

				if (Has_ReachedTick(serverTick, deadline))
				{
					continue;
				}

				const auto remainingTicks = deadline >= serverTick
												? deadline - serverTick
												: (numeric_limits<uint32_t>::max)() - serverTick + deadline;

				// 분신의 지속 시간은 실제 생성 시각부터 세되 종료는 Parent의 절대 마감을 넘기지 않는다.
				scheduled.iDurationMs =
					static_cast<uint32_t>(static_cast<uint64_t>(remainingTicks) * 1000u / SERVER_TICK_HZ);
			}

			outOutput.MechanicTriggers.push_back(std::move(scheduled));
		}
	}

	for (KOUKUSAYDON_LOGIC_CUE_STATE& cue : ledger.WorldSequences)
	{
		if (cue.bStarted || cue.iIndex >= pattern.WorldSequences.size() || !Has_ReachedTick(serverTick, cue.iStartTick))
		{
			continue;
		}

		cue.bStarted = true;

		const BOSS_PATTERN_WORLD_SEQUENCE& sequence = pattern.WorldSequences[cue.iIndex];
		KOUKUSAYDON_LOGIC_WORLD_PLAY play;
		play.strInstanceId = sequence.strInstanceId;
		play.fPlaybackSpeed = sequence.fPlaybackSpeed;
		play.iDurationMs = sequence.iDurationMs;
		play.strOccurrenceId = sequence.strOccurrenceId;
		play.iStartTick = cue.iStartTick;
		play.Placement = sequence.Placement;
		play.CombatBody = sequence.CombatBody;
		play.bAuthoredMadness = sequence.bAuthoredMadness;

		// 판단 3. 명시적인 월드 배치가 없는 재생만 시퀀스의 기존 오프셋과 기준점으로 위치를 구성한다. 이미 완성된 배치에 보스 스폰 보정을 중복 적용하지 않는다.
		if (!play.Placement)
		{
			play.fPositionOffsetX =
				sequence.fPositionOffsetX +
				(sequence.bAnchorBossSpawn ? boss.fSpawnPositionX - sequence.fAnchorPositionX : 0.f);
			play.fPositionOffsetY =
				sequence.fPositionOffsetY +
				(sequence.bAnchorBossSpawn ? boss.fSpawnPositionY - sequence.fAnchorPositionY : 0.f);
			play.fPositionOffsetZ =
				sequence.fPositionOffsetZ +
				(sequence.bAnchorBossSpawn ? boss.fSpawnPositionZ - sequence.fAnchorPositionZ : 0.f);
		}

		outOutput.WorldSequencePlays.push_back(std::move(play));
	}

	// Trigger 진입 때 돌진을 한 번 저장한다. 몸체를 따라가는 충돌 영역이
	// 이번 틱의 위치를 검사하기 전에 기존 보스 모션 경로에서 이동을 샘플링한다.
	for (auto& state : ledger.Windows)
	{
		if (state.bClosed || state.iWindowIndex >= pattern.LogicWindows.size() ||
			!Has_ReachedTick(serverTick, state.iStartTick))
		{
			continue;
		}

		const auto& window = pattern.LogicWindows[state.iWindowIndex];

		if (window.fBossChargeDistanceM <= 0.f || state.bChargeStopped)
		{
			continue;
		}

		if (!state.bChargeCaptured)
		{
			state.bChargeCaptured = true;
			vector<const SERVER_PLAYER*> candidates;

			for (const auto& [id, player] : players)
			{
				if (Is_Judgeable(player))
				{
					candidates.push_back(&player);
				}
			}

			if (candidates.empty())
			{
				state.bChargeStopped = true;
				outOutput.strStatus = "boss charge has no living target";
				continue;
			}

			const auto* target = candidates
				[Mix(static_cast<uint64_t>(boss.iPatternSequence) << 32u ^ boss.iNetEntityId ^ state.iStartTick) %
				 candidates.size()];
			const float dx = target->fPositionX - boss.fPositionX, dz = target->fPositionZ - boss.fPositionZ;
			const float length = std::sqrt(dx * dx + dz * dz);

			if (!std::isfinite(length) || length <= .0001f)
			{
				state.bChargeStopped = true;
				outOutput.strStatus = "boss charge target has no direction";
				continue;
			}

			BOSS_PATTERN_BOSS_MOTION motion;
			motion.iStartMs = window.iStartMs;
			motion.iEndMs = window.iStartMs + window.iDurationMs;
			motion.StartPosition = {boss.fPositionX, boss.fPositionY, boss.fPositionZ};
			motion.EndPosition = {
				boss.fPositionX + dx / length * window.fBossChargeDistanceM,
				boss.fPositionY,
				boss.fPositionZ + dz / length * window.fBossChargeDistanceM};
			// 원본 클립의 전방 축이 다를 수 있으므로 클립 몸체의 yaw로
			// 이미 저장한 월드 이동 벡터를 다시 회전시키지 않는다.
			motion.fYawDegrees =
				static_cast<float>(std::atan2(dx, dz) * DEGREES_PER_RADIAN) + window.fChargeYawOffsetDegrees;
			state.ChargeMotion = motion;
			boss.iTargetEntityId = target->iNetEntityId;
			boss.iPatternTargetEntityId = target->iNetEntityId;
			boss.bHasPatternTargetLastPosition = true;
			boss.fPatternTargetLastPositionX = target->fPositionX;
			boss.fPatternTargetLastPositionY = target->fPositionY;
			boss.fPatternTargetLastPositionZ = target->fPositionZ;
		}

		if (!state.ChargeMotion)
		{
			continue;
		}

		const auto& motion = *state.ChargeMotion;
		const auto position = CKoukuSaydonBrain::Sample_BossMotion(motion, serverTick - ledger.iPatternStartTick);
		SERVER_NAV_POINT destination{position[0], position[1], position[2]};
		bool navigationBlocked = false;

		if (navigation &&
			(!navigation->Has_LineOfSight(boss.fPositionX, boss.fPositionZ, destination.x, destination.z) ||
			 !navigation
				  ->Resolve_TraversalStep(boss.fPositionX, boss.fPositionZ, destination.x, destination.z, destination)))
		{
			// 시작점과 끝점의 높이만 검사하면 막힌 셀을 건너뛰거나 모서리를 통과할 수
			// 있다. 원본 루트 모션 반동 처리와 같은 마지막 통행 가능 지점에서 멈춘다.
			const double dx = double(destination.x) - boss.fPositionX, dz = double(destination.z) - boss.fPositionZ;
			const double length = std::hypot(dx, dz);
			double low = 0., high = 1.;
			bool found = false;
			SERVER_NAV_POINT clamped{};

			for (unsigned iteration = 0u; iteration < 40u && (high - low) * length > .001; ++iteration)
			{
				const double middle = (low + high) * .5;
				const float x = static_cast<float>(boss.fPositionX + dx * middle);
				const float z = static_cast<float>(boss.fPositionZ + dz * middle);
				SERVER_NAV_POINT candidate{};

				if (navigation->Has_LineOfSight(boss.fPositionX, boss.fPositionZ, x, z) &&
					navigation->Resolve_TraversalStep(boss.fPositionX, boss.fPositionZ, x, z, candidate))
				{
					low = middle;
					clamped = candidate;
					found = true;
				}
				else
				{
					high = middle;
				}
			}

			if (!found || low * length < .001)
			{
				state.bChargeStopped = true;
				outOutput.strStatus = "boss charge stopped at navigation boundary";
				continue;
			}

			destination = clamped;
			navigationBlocked = true;
		}

		bool blocked = false;

		if (collision && !collision->Resolve_CircleMove(
							 boss.fPositionX,
							 boss.fPositionY,
							 boss.fPositionZ,
							 destination.x,
							 destination.y,
							 destination.z,
							 boss.fCollisionRadius,
							 boss.fCollisionRadius,
							 boss.fCollisionRadius,
							 destination.x,
							 destination.y,
							 destination.z,
							 blocked,
							 boss.iNetEntityId,
							 false))
		{
			state.bChargeStopped = true;
			outOutput.strStatus = "boss charge collision resolution failed";
			continue;
		}

		if (navigation &&
			(!navigation->Has_LineOfSight(boss.fPositionX, boss.fPositionZ, destination.x, destination.z) ||
			 !navigation
				  ->Resolve_TraversalStep(boss.fPositionX, boss.fPositionZ, destination.x, destination.z, destination)))
		{
			state.bChargeStopped = true;
			outOutput.strStatus = "boss charge collision destination is not navigable";
			continue;
		}

		boss.fPositionX = destination.x;
		boss.fPositionY = destination.y;
		boss.fPositionZ = destination.z;
		boss.fYawDegrees = motion.fYawDegrees;
		state.bChargeStopped = navigationBlocked || blocked || Has_ReachedTick(serverTick, state.iEndTick);

		if (navigationBlocked)
		{
			outOutput.strStatus = "boss charge stopped at navigation boundary";
		}
		else if (blocked)
		{
			outOutput.strStatus = "boss charge stopped at collision boundary";
		}
	}

	// 고정 Effect 앵커는 콜라이더보다 먼저 생길 수 있다. 뒤의 판정
	// 구간이 열리기 전 같은 서버 시계에서 기준 좌표를 한 번 캡처해 유지한다.
	for (auto& state : ledger.Windows)
	{
		if (!state.bClosed && state.iWindowIndex < pattern.LogicWindows.size())
		{
			Capture_StartRegions(
				boss,
				pattern.LogicWindows[state.iWindowIndex],
				state,
				serverTick - ledger.iPatternStartTick);
		}
	}

	// 저작 구간의 나열 순서에 관계없이 결과 적용 전에 보호 상태를 모두
	// 모은다. 보호는 이번 패턴 실행이 소유하고, 화면 표시 펄스만 방 전체에서 합친다.
	set<LostArk::Shared::PLAYER_ID> invulnerablePlayers;

	for (const auto& state : ledger.Windows)
	{
		if (state.bClosed || state.iWindowIndex >= pattern.LogicWindows.size() ||
			!Has_ReachedTick(serverTick, state.iStartTick) ||
			(Has_ReachedTick(serverTick, state.iEndTick) && serverTick != state.iEndTick))
		{
			continue;
		}

		const auto& window = pattern.LogicWindows[state.iWindowIndex];

		if (window.eKind != BOSS_PATTERN_LOGIC_KIND::INVULNERABILITY_ZONE || window.iThreshold > 4u)
		{
			continue;
		}

		for (const auto& region : window.CardRegions)
		{
			vector<LostArk::Shared::PLAYER_ID> occupants;

			for (const auto& [playerId, player] : players)
			{
				if (Is_Judgeable(player) && Contains_LogicRegion(
												Window_Region(region, state),
												boss,
												player,
												serverTick - ledger.iPatternStartTick))
				{
					occupants.push_back(playerId);
				}
			}

			// 각 Collider가 자신의 정확한 인원수를 판정한다. 유효한 영역끼리 겹치는 곳은 합집합으로 처리한다.
			if (window.iThreshold == 0u || occupants.size() == window.iThreshold)
			{
				invulnerablePlayers.insert(occupants.begin(), occupants.end());
			}
		}
	}

	for (const auto playerId : invulnerablePlayers)
	{
		auto& player = players.at(playerId);
		const bool continuous = player.iInvulnerabilityZoneContactTick != 0u &&
								(player.iInvulnerabilityZoneContactTick == serverTick ||
								 Add_Ticks(player.iInvulnerabilityZoneContactTick, 1u) == serverTick);

		if (!continuous || player.iInvulnerabilityZonePulseTick == 0u ||
			Has_ReachedTick(serverTick, Add_Ticks(player.iInvulnerabilityZonePulseTick, SERVER_TICK_HZ * 2u)))
		{
			player.iInvulnerabilityZonePulseTick = serverTick;
		}

		player.iInvulnerabilityZoneContactTick = serverTick;
	}

	// 지속 시간 만료를 처리하기 전에 마지막 틱을 포함한 모든 접촉을 판정한다. 그룹
	// 내 우선순위는 Build 때 고정되며 카드 한 장은 한 번의 타격에서 결과 하나만 소비한다.
	set<string> completedWindows;

	for (const auto index : ledger.ContactWindowOrder)
	{
		auto& state = ledger.Windows[index];
		const auto& window = pattern.LogicWindows[index];

		if (state.bClosed || !Has_ReachedTick(serverTick, state.iStartTick))
		{
			continue;
		}

		if (!state.bOpened)
		{
			Open_Window(boss, window, state, ledger, players);
		}

		const bool reachedEnd = Has_ReachedTick(serverTick, state.iEndTick);

		// 판단 4. 접촉 판정 창은 마지막 틱에 발생하는 접촉까지 받아들인다. 끝 틱을 지난 뒤에는 같은 월드 발생에 새 접촉 결과를 만들지 않는다.
		if (!reachedEnd || serverTick == state.iEndTick)
		{
			for (const auto& target : window.ContactTargets)
			{
				if (state.ContactedWorldOccurrences.contains(target.strWorldOccurrenceId))
				{
					continue;
				}

				const auto motionPriority =
					ledger.AppliedContactMotionPriorities.find({window.strContactGroupId, target.strWorldOccurrenceId});

				if (!window.strContactGroupId.empty() &&
					motionPriority != ledger.AppliedContactMotionPriorities.end() &&
					motionPriority->second > window.iContactPriority)
				{
					continue;
				}

				const LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ circle{
					target.fWorldX,
					target.fWorldZ,
					target.fRadiusM};

				if (!Has_IntersectsProbe(window.CardRegions, boss, ledger, serverTick, state, circle))
				{
					continue;
				}

				state.ContactedWorldOccurrences.insert(target.strWorldOccurrenceId);

				if (!window.strContactGroupId.empty() &&
					!ledger.ConsumedContactGroups
						 .emplace(window.strContactGroupId, state.iStartTick, target.strWorldOccurrenceId)
						 .second)
				{
					continue;
				}

				for (const auto& result : window.OnSuccess)
				{
					// 판단 4-1. 접촉당 움직임은 현재 닿은 occurrence와 맞는 매핑을 먼저 찾는다. 같은 창의 다른 대상에 지정된 애니메이션을 재생하지 않는다.
					if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::PLAY_CONTACT_WORLD_OBJECT_MOTION)
					{
						auto motion = result.ContactMotions.begin();

						for (; motion != result.ContactMotions.end(); ++motion)
						{
							const auto& row = *motion;

							if (row.strTargetWorldOccurrenceId == target.strWorldOccurrenceId)
							{
								break;
							}
						}

						// 판단 4-1-1. 대상 발생과 동작 인스턴스 쌍을 처음 기록한 경우에만 월드 재생 명령을 만든다. 같은 접촉이 여러 틱 지속돼도 매 프레임 처음부터 시작하지 않는다.
						if (motion != result.ContactMotions.end() &&
							state.AppliedWorldMotions.emplace(target.strWorldOccurrenceId, motion->strMotionInstanceId)
								.second)
						{
							KOUKUSAYDON_LOGIC_WORLD_PLAY play;
							play.strInstanceId = motion->strMotionInstanceId;
							play.strTargetSequenceInstanceId = target.strWorldInstanceId;
							play.strTargetWorldOccurrenceId = target.strWorldOccurrenceId;
							play.iStartTick = serverTick;
							outOutput.WorldSequencePlays.push_back(std::move(play));

							if (!window.strContactGroupId.empty())
							{
								ledger.AppliedContactMotionPriorities[{
									window.strContactGroupId,
									target.strWorldOccurrenceId}] = window.iContactPriority;
							}
						}
					}
					else if (
						result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::COMPLETE_LOGIC_WINDOW &&
						(result.strContactTargetWorldOccurrenceId.empty() ||
						 result.strContactTargetWorldOccurrenceId == target.strWorldOccurrenceId))
					{
						completedWindows.insert(result.strTargetLogicOccurrenceId);
					}
				}
			}
		}

		if (reachedEnd)
		{
			Close_Window(boss, window, state, players);
		}
	}

	for (auto& state : ledger.Windows)
	{
		const auto& window = pattern.LogicWindows[state.iWindowIndex];

		if (state.bClosed || window.eKind != BOSS_PATTERN_LOGIC_KIND::EXTERNAL_SIGNAL ||
			!completedWindows.contains(window.strWindowId) || !Has_ReachedTick(serverTick, state.iStartTick) ||
			(Has_ReachedTick(serverTick, state.iEndTick) && serverTick != state.iEndTick))
		{
			continue;
		}

		if (!state.bOpened)
		{
			Open_Window(boss, window, state, ledger, players);
		}

		Close_Window(boss, window, state, players);
		Apply_Results(
			window.OnSuccess,
			state,
			nullptr,
			players,
			boss,
			catalog,
			pMadnessPolicy,
			serverTick,
			outDamageEvents,
			outOutput,
			invulnerablePlayers);
		outOutput.bEndPatternEarly |= window.bEndsPatternOnSuccess;
		outOutput.strStatus = "external signal window succeeded";
	}

	for (KOUKUSAYDON_LOGIC_WINDOW_STATE& state : ledger.Windows)
	{
		if (state.bClosed || state.iWindowIndex >= pattern.LogicWindows.size())
		{
			continue;
		}

		const BOSS_PATTERN_LOGIC_WINDOW& window = pattern.LogicWindows[state.iWindowIndex];

		if (!state.bOpened)
		{
			if (!Has_ReachedTick(serverTick, state.iStartTick))
			{
				continue;
			}

			Open_Window(boss, window, state, ledger, players);
		}

		const bool reachedEnd = Has_ReachedTick(serverTick, state.iEndTick);

		switch (window.eKind)
		{
		case BOSS_PATTERN_LOGIC_KIND::BINGO_COMPLETED_LINES:
			// 판단 5. 빙고 줄 판정이 실제 창의 시간 범위 안에 있는지 먼저 확인한다. 그 시점의 완성 줄 수와 창의 임계치를 비교해 성공 또는 실패 결과를 선택한다.
			if (ledger.iBingoLineJudgementTick && Has_ReachedTick(ledger.iBingoLineJudgementTick, state.iStartTick) &&
				!Has_ReachedTick(ledger.iBingoLineJudgementTick, state.iEndTick) &&
				Has_ReachedTick(serverTick, ledger.iBingoLineJudgementTick))
			{
				const bool passed = ledger.iBingoCompletedLines >= window.iThreshold;
				auto results = passed ? window.OnSuccess : window.OnFail;

				if (passed && ledger.bBingoLineRewardApplied)
				{
					std::erase_if(results, Is_Kind);
				}

				for (auto& [id, player] : players)
				{
					// 판단 5-1. 빙고 줄 결과는 아직 살아 있는 참가자에게만 적용한다. 사망한 참가자의 상태를 무적이나 후속 피해로 다시 갱신하지 않는다.
					if (player.iCurrentHp && player.eAction != LostArk::Shared::PLAYER_ACTION_STATE::DEAD)
					{
						Apply_Results(
							results,
							state,
							&player,
							players,
							boss,
							catalog,
							pMadnessPolicy,
							serverTick,
							outDamageEvents,
							outOutput,
							invulnerablePlayers);

						// 판단 5-1-1. 줄 완성에 성공한 경우에는 결과 중 무적 부여를 별도로 찾아 보호가 끝나는 시점을 추적한다. 실패한 줄의 효과를 클리어 보상으로 세지 않는다.
						if (passed)
						{
							for (const auto& result : results)
							{
								if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::PLAYER_INVULNERABILITY &&
									result.iDurationMs)
								{
									const auto until = Add_Ticks(serverTick, Ticks_FromMs(result.iDurationMs));

									if (!player.iKoukuBingoLineProtectionEndTick ||
										Has_ReachedTick(until, player.iKoukuBingoLineProtectionEndTick))
									{
										player.iKoukuBingoLineProtectionEndTick = until;
									}
								}
							}
						}
					}
				}

				outOutput.BingoLineCompletion = passed;
				Close_Window(boss, window, state, players);
			}
			else if (reachedEnd)
			{
				Close_Window(boss, window, state, players);
			}
			break;
		case BOSS_PATTERN_LOGIC_KIND::BOSS_DAMAGE_REDUCTION:
		case BOSS_PATTERN_LOGIC_KIND::INVULNERABILITY_ZONE:
			if (reachedEnd)
			{
				Close_Window(boss, window, state, players);
			}
			break;
		case BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT:
			break; // 짧은 판정 구간은 앞선 접촉 처리 단계가 끝까지 소유한다.
		case BOSS_PATTERN_LOGIC_KIND::ATTACHMENT_HOLD:
			if (reachedEnd)
			{
				Close_Window(boss, window, state, players);
			}
			break;
		case BOSS_PATTERN_LOGIC_KIND::EXTERNAL_SIGNAL:
			if (reachedEnd)
			{
				Close_Window(boss, window, state, players);
				Apply_Results(
					window.OnTimeout,
					state,
					nullptr,
					players,
					boss,
					catalog,
					pMadnessPolicy,
					serverTick,
					outDamageEvents,
					outOutput,
					invulnerablePlayers);
				outOutput.strStatus = "external signal window timed out";
			}
			break;
		case BOSS_PATTERN_LOGIC_KIND::CARD_DICE_BIND:
			if (reachedEnd)
			{
				Close_Window(boss, window, state, players);
			}
			else
			{
				boss.iTargetEntityId = boss.iPatternTargetEntityId = state.iFreePlayerNetEntityId;
			}
			break;
		case BOSS_PATTERN_LOGIC_KIND::COUNTER_WINDOW:
		{
			auto& signals = boss.BossCombat.PendingOutcomes;
			auto counter = signals.begin();

			for (; counter != signals.end(); ++counter)
			{
				const auto& signal = *counter;

				if (signal.iPatternSequence == ledger.iPatternSequence && signal.strPatternId == boss.strPatternId &&
					signal.eOutcome == BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT &&
					Has_ReachedTick(signal.iServerTick, state.iStartTick) &&
					!Has_ReachedTick(signal.iServerTick, Add_Ticks(state.iEndTick, 1u)))
				{
					break;
				}
			}

			if (counter != signals.end())
			{
				float landingY = boss.fPositionY;

				if (window.bEndsPatternOnSuccess && !Try_CounterLanding(boss, navigation, collision, landingY))
				{
					// 피해는 전투 경로에서 이미 한 번 적용했다. 여기서는 적중 신호만 대기
					// 상태로 남겨 착지 재시도가 피해나 무력화를 다시 적용하지 않게 한다.
					if (reachedEnd)
					{
						signals.erase(counter);
						Close_Window(boss, window, state, players);
						Apply_Results(
							window.OnTimeout,
							state,
							nullptr,
							players,
							boss,
							catalog,
							pMadnessPolicy,
							serverTick,
							outDamageEvents,
							outOutput,
							invulnerablePlayers);
					}

					outOutput.strStatus = reachedEnd
											  ? "counter window timed out: landing rejected by navigation or collision"
											  : "counter landing rejected by navigation or collision";
					break;
				}

				if (window.bEndsPatternOnSuccess)
				{
					boss.fPositionY = landingY;
					outOutput.bCounterSuccessLanded = true;
				}

				signals.erase(counter);
				Close_Window(boss, window, state, players);
				Apply_Results(
					window.OnSuccess,
					state,
					nullptr,
					players,
					boss,
					catalog,
					pMadnessPolicy,
					serverTick,
					outDamageEvents,
					outOutput,
					invulnerablePlayers);

				if (window.bEndsPatternOnSuccess)
				{
					outOutput.bEndPatternEarly = true;
				}

				outOutput.strStatus = "counter window succeeded";
			}
			else if (reachedEnd)
			{
				Close_Window(boss, window, state, players);
				Apply_Results(
					window.OnTimeout,
					state,
					nullptr,
					players,
					boss,
					catalog,
					pMadnessPolicy,
					serverTick,
					outDamageEvents,
					outOutput,
					invulnerablePlayers);
				outOutput.strStatus = "counter window timed out";
			}

			break;
		}
		case BOSS_PATTERN_LOGIC_KIND::STAGGER_WINDOW:
		{
			const auto maximum =
				catalog.Get_RaidStaggerMaximum() ? catalog.Get_RaidStaggerMaximum() : window.iThreshold;

			boss.iKoukuItemStaggerMaximum = maximum;

			const uint64_t progress = boss.iKoukuItemStaggerCredit;

			if (maximum > 0u && progress >= maximum)
			{
				Close_Window(boss, window, state, players);
				Apply_Results(
					window.OnSuccess,
					state,
					nullptr,
					players,
					boss,
					catalog,
					pMadnessPolicy,
					serverTick,
					outDamageEvents,
					outOutput,
					invulnerablePlayers);

				if (window.bEndsPatternOnSuccess)
				{
					outOutput.bEndPatternEarly = true;
					outOutput.bStaggerSuccess = true;
				}

				// 기존 스킬의 HP 기여와 아이템이 준 무력화 기여를 같은 구간에서 본다.
				// 새 피해나 기여자를 만들어내지 않고 성공 이벤트를 한 번만 전파한다.
				if (outDamageEvents.size() < LostArk::Shared::MAX_DAMAGE_EVENTS)
				{
					LostArk::Shared::DAMAGE_EVENT success{};
					success.iTargetNetEntityId = boss.iNetEntityId;
					success.fPositionX = boss.fPositionX;
					success.fPositionY = boss.fPositionY;
					success.fPositionZ = boss.fPositionZ;
					success.isOutgoing = true;
					success.isStaggerSuccess = true;
					outDamageEvents.push_back(success);
				}

				outOutput.strStatus = "stagger window succeeded";
			}
			else if (reachedEnd)
			{
				Close_Window(boss, window, state, players);
				Apply_Results(
					window.OnTimeout,
					state,
					nullptr,
					players,
					boss,
					catalog,
					pMadnessPolicy,
					serverTick,
					outDamageEvents,
					outOutput,
					invulnerablePlayers);
				outOutput.strStatus = "stagger window timed out";
			}

			break;
		}
		case BOSS_PATTERN_LOGIC_KIND::ROULETTE_CARD_MATCH:
		case BOSS_PATTERN_LOGIC_KIND::GAZE_REAL_BOSS:
		{
			if (window.bGazeDuringWindow)
			{
				// 시작 틱을 포함하고 종료 틱을 제외하는 [start, end) 안에서는 종료 틱의 시선 검사와 같은 플레이어 방향 판정을 쓴다.
				if (reachedEnd)
				{
					Close_Window(boss, window, state, players);
					break;
				}

				for (auto& [playerId, player] : players)
				{
					if ((!Is_Judgeable(player) &&
						 !(player.Is_Human() && player.iCurrentHp && Has_LethalResult(window.OnFail))) ||
						state.Answers[playerId] == KOUKUSAYDON_LOGIC_ANSWER::FAIL ||
						Judge_Gaze(window, boss, player) != KOUKUSAYDON_LOGIC_ANSWER::FAIL)
					{
						continue;
					}

					state.Answers[playerId] = KOUKUSAYDON_LOGIC_ANSWER::FAIL;
					Apply_Results(
						window.OnFail,
						state,
						&player,
						players,
						boss,
						catalog,
						pMadnessPolicy,
						serverTick,
						outDamageEvents,
						outOutput,
						invulnerablePlayers);
				}

				break;
			}

			if (!reachedEnd)
			{
				break;
			}

			/* 카드를 돌려놓기 전에 검사해 처음 배분한 문양과 같은
			카드를 비교한다. */
			vector<pair<LostArk::Shared::PLAYER_ID, KOUKUSAYDON_LOGIC_ANSWER>> verdicts;

			for (auto& [playerId, player] : players)
			{
				if (!player.Is_Human() || !player.iCurrentHp)
				{
					continue;
				}

				const KOUKUSAYDON_LOGIC_ANSWER answer = BOSS_PATTERN_LOGIC_KIND::ROULETTE_CARD_MATCH == window.eKind
															? Judge_Roulette(window, boss, player)
															: Judge_Gaze(window, boss, player);
				const auto& results = answer == KOUKUSAYDON_LOGIC_ANSWER::SUCCESS ? window.OnSuccess
									  : answer == KOUKUSAYDON_LOGIC_ANSWER::FAIL  ? window.OnFail
																				  : window.OnTimeout;

				if (!Is_Judgeable(player) && !Has_LethalResult(results))
				{
					continue;
				}

				state.Answers[playerId] = answer;
				verdicts.emplace_back(playerId, answer);
			}

			Close_Window(boss, window, state, players);

			for (const auto& [playerId, answer] : verdicts)
			{
				const auto found = players.find(playerId);

				if (players.end() == found)
				{
					continue;
				}

				Apply_Results(
					KOUKUSAYDON_LOGIC_ANSWER::SUCCESS == answer
						? window.OnSuccess
						: (KOUKUSAYDON_LOGIC_ANSWER::FAIL == answer ? window.OnFail : window.OnTimeout),
					state,
					&found->second,
					players,
					boss,
					catalog,
					pMadnessPolicy,
					serverTick,
					outDamageEvents,
					outOutput,
					invulnerablePlayers);
			}

			outOutput.strStatus = "end-tick window judged";
			break;
		}
		case BOSS_PATTERN_LOGIC_KIND::OBJECT_OVERLAP:
		{
			const LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ target{
				window.fTargetWorldX,
				window.fTargetWorldZ,
				window.fTargetRadiusM};

			const bool inside = !window.strTargetWorldInstanceId.empty() &&
								Has_IntersectsTarget(window.CardRegions, boss, ledger, serverTick, state, target);

			if (inside)
			{
				Close_Window(boss, window, state, players);
				Apply_Results(
					window.bInsideIsFail ? window.OnFail : window.OnSuccess,
					state,
					nullptr,
					players,
					boss,
					catalog,
					pMadnessPolicy,
					serverTick,
					outDamageEvents,
					outOutput,
					invulnerablePlayers);
				outOutput.strStatus = "object overlap window judged";
			}
			else if (reachedEnd)
			{
				Close_Window(boss, window, state, players);
				Apply_Results(
					window.OnTimeout,
					state,
					nullptr,
					players,
					boss,
					catalog,
					pMadnessPolicy,
					serverTick,
					outDamageEvents,
					outOutput,
					invulnerablePlayers);
				outOutput.strStatus = "object overlap window timed out";
			}

			break;
		}
		case BOSS_PATTERN_LOGIC_KIND::AREA_OVERLAP:
		case BOSS_PATTERN_LOGIC_KIND::ENTER_AREA:
		{
			const bool enter = BOSS_PATTERN_LOGIC_KIND::ENTER_AREA == window.eKind;

			// 반복 접촉은 콜라이더가 보이는 수명과 같은 [생성, 만료) 구간에서만 발생시킨다. 만료 틱의 접촉은 제외한다.
			if (window.iRepeatIntervalMs && reachedEnd)
			{
				Close_Window(boss, window, state, players);
				break;
			}

			// 마리오 진입과 파티 전체 실패 여부는 방이 확정한다. 한 명이
			// 먼저 들어갔다는 이유로 남은 참가자의 시간을 만료 처리하지 않는다.
			if (enter && window.OnSuccess.size() == 1u &&
				window.OnSuccess.front().eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MARIO_ENTER)
			{
				if (reachedEnd)
				{
					Close_Window(boss, window, state, players);
				}

				break;
			}

			if (!enter && !window.iRepeatIntervalMs && !reachedEnd)
			{
				break;
			}

			const auto& contactResults = window.bInsideIsFail ? window.OnFail : window.OnSuccess;

			const bool lethalContact = std::any_of(contactResults.begin(), contactResults.end(), Is_UpdateKind);
			const bool captureContact = enter && Harmful_Update(contactResults);

			for (auto& [playerId, player] : players)
			{
				const bool ownedCapture =
					captureContact &&
					Is_CurrentBossHandCapture(player, boss.iNetEntityId, boss.iPatternSequence, serverTick);
				const bool receivesContact =
					!player.Has_TimeStop(serverTick) && (Can_ReceiveSpatialContact(player) || ownedCapture);
				const bool lethalTimeout = reachedEnd && player.Is_Human() && Has_LethalResult(window.OnTimeout);

				if (!player.iCurrentHp || (!lethalContact && !receivesContact && !lethalTimeout) ||
					(enter && !window.bRearmOnExit && !window.bRepeatAfterKnockback && !window.iRepeatIntervalMs &&
					 KOUKUSAYDON_LOGIC_ANSWER::SUCCESS == state.Answers[playerId]))
				{
					continue;
				}

				const auto caught =
					Find_IntersectsPlayer(window.CardRegions, boss, ledger, serverTick, state, player, enter);
				const bool inside = window.CardRegions.end() != caught;

				// 시간 만료의 예외는 영역 밖 결과를 판정할 때만 이 지점까지 들어온다.
				if (inside && !lethalContact && !receivesContact)
				{
					continue;
				}

				if (player.Is_Guide() && !inside)
				{
					state.InsidePlayers.erase(playerId);
					continue;
				}

				const bool captureCandidate =
					inside && enter && !window.OnSuccess.empty() &&
					(window.OnSuccess.front().eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::CAPTURE_PLAYER ||
					 window.OnSuccess.front().eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::GRAB_TO_WORLD_OBJECT);

				// 판단 6. 반복 접촉 창은 참가자별 다음 허용 틱을 비교한다. 안에 서 있는 시간 동안 매 프레임 피해를 주는 대신 정의된 간격만큼 기다린다.
				if (window.iRepeatIntervalMs)
				{
					if (inside)
					{
						const auto next = state.NextContactHitTicks.find(playerId);

						if (next != state.NextContactHitTicks.end() && !Has_ReachedTick(serverTick, next->second))
						{
							continue;
						}
					}
					else if (
						const auto previous = state.Answers.find(playerId);
						previous != state.Answers.end() && previous->second != KOUKUSAYDON_LOGIC_ANSWER::NONE)
					{
						continue;
					}
				}

				// 판단 7. 넉백 후 재발동은 다시 맞을 수 있는 상태인지와 개인별 다음 틱을 함께 본다. 이전 넉백이 끝나기도 전에 다시 밀어내지 않는다.
				if (enter && window.bRepeatAfterKnockback)
				{
					if (inside)
					{
						const auto next = state.NextContactHitTicks.find(playerId);

						if (!CPlayerSkillSystem::Can_ArmPlayerHitReaction(
								player,
								serverTick,
								window.OnSuccess.front().bForcePush) ||
							(next != state.NextContactHitTicks.end() && !Has_ReachedTick(serverTick, next->second)))
						{
							continue;
						}
					}
					else
					{
						const auto answer = state.Answers.find(playerId);

						if (answer != state.Answers.end() && answer->second != KOUKUSAYDON_LOGIC_ANSWER::NONE)
						{
							continue;
						}
					}
				}

				if (enter && window.bRearmOnExit)
				{
					// 판단 8. 영역 안의 플레이어는 이미 안에 있던 사람인지 기록을 본다. 잠깐 머문 접촉을 매번 새 포획 후보나 신규 진입으로 처리하지 않는다.
					if (inside)
					{
						if (captureCandidate)
						{
							if (state.InsidePlayers.contains(playerId))
							{
								continue;
							}
						}
						else if (!state.InsidePlayers.insert(playerId).second)
						{
							continue;
						}
					}
					else
					{
						state.InsidePlayers.erase(playerId);

						// 이번 구간에 한 번도 진입하지 않은 플레이어에게만 시간 만료를 적용한다.
						const auto answer = state.Answers.find(playerId);

						if (answer != state.Answers.end() && answer->second != KOUKUSAYDON_LOGIC_ANSWER::NONE)
						{
							continue;
						}
					}
				}

				if (!inside && !reachedEnd)
				{
					continue;
				}

				// 대상을 실제로 붙잡는 시점은 방이 확정한다. 이번 후보가 자격을 충족하지 못해도 다시 시도할 수 있다.
				if (!captureCandidate)
				{
					state.Answers[playerId] = inside ? (window.bInsideIsFail ? KOUKUSAYDON_LOGIC_ANSWER::FAIL
																			 : KOUKUSAYDON_LOGIC_ANSWER::SUCCESS)
													 : KOUKUSAYDON_LOGIC_ANSWER::TIMEOUT;
				}

				const vector<BOSS_PATTERN_LOGIC_RESULT>& answered =
					inside ? (window.bInsideIsFail ? window.OnFail : window.OnSuccess) : window.OnTimeout;
				LOGIC_REGION_TRANSFORM contactTransform{};
				array<float, 2u> contactCenter{};
				const bool hasContactCenter = inside && Resolve_LogicRegionTransform(
															Window_Region(*caught, state),
															boss,
															serverTick - ledger.iPatternStartTick,
															contactTransform,
															false);

				if (hasContactCenter)
				{
					contactCenter = {contactTransform.centerX, contactTransform.centerZ};
				}

				Apply_Results(
					answered,
					state,
					&player,
					players,
					boss,
					catalog,
					pMadnessPolicy,
					serverTick,
					outDamageEvents,
					outOutput,
					invulnerablePlayers,
					hasContactCenter ? &contactCenter : nullptr,
					true);

				if (inside && window.iRepeatIntervalMs)
				{
					state.NextContactHitTicks[playerId] = Add_Ticks(serverTick, Ticks_FromMs(window.iRepeatIntervalMs));
				}

				if (inside && enter && window.bRepeatAfterKnockback && !answered.empty())
				{
					state.NextContactHitTicks[playerId] = Add_Ticks(serverTick, Ticks_FromMs(answered.front().iPushMs));
				}

				/* 플레이어를 붙잡은 영역은 여기서만 특정할 수 있고 바로 그 영역이
				플레이어를 운반한다. 따라서 결과 종류를 처리하는 switch에
				넘기기 전에 이 지점에서 잡기를 적용한다. */

				if (inside && std::any_of(answered.begin(), answered.end(), Is_GrabResult))
				{
					if (Hang_PlayerOnRegion(
							player,
							*caught,
							boss,
							serverTick - ledger.iPatternStartTick,
							state.iWindowIndex,
							static_cast<uint32_t>(caught - window.CardRegions.begin()),
							(!caught->WorldTrack.Keys.empty() && caught->WorldTrack.Keys.front().bHasGripPosition)
								? Add_Ticks(
									  ledger.iPatternStartTick,
									  Ticks_FromMs(caught->WorldTrack.iStartMs + caught->WorldTrack.iDurationMs))
								: state.iEndTick,
							serverTick,
							navigation))
					{
						state.Answers[playerId] = KOUKUSAYDON_LOGIC_ANSWER::SUCCESS;
						state.InsidePlayers.insert(playerId);
					}
				}
			}

			if (reachedEnd)
			{
				Close_Window(boss, window, state, players);
			}

			break;
		}
		case BOSS_PATTERN_LOGIC_KIND::POSE_INPUT:
		{
			if (!reachedEnd)
			{
				break;
			}

			vector<pair<LostArk::Shared::PLAYER_ID, KOUKUSAYDON_LOGIC_ANSWER>> verdicts;

			for (auto& [playerId, player] : players)
			{
				if (!player.Is_Human() || !player.iCurrentHp)
				{
					continue;
				}

				const auto answer = state.Answers.find(playerId);
				const auto value = state.Answers.end() == answer ? KOUKUSAYDON_LOGIC_ANSWER::NONE : answer->second;
				const auto& results = value == KOUKUSAYDON_LOGIC_ANSWER::SUCCESS ? window.OnSuccess
									  : value == KOUKUSAYDON_LOGIC_ANSWER::FAIL  ? window.OnFail
																				 : window.OnTimeout;

				if (!Is_Judgeable(player) && !Has_LethalResult(results))
				{
					continue;
				}

				verdicts.emplace_back(playerId, value);
			}

			Close_Window(boss, window, state, players);

			for (const auto& [playerId, answer] : verdicts)
			{
				const auto found = players.find(playerId);

				if (players.end() == found)
				{
					continue;
				}

				const vector<BOSS_PATTERN_LOGIC_RESULT>& results =
					KOUKUSAYDON_LOGIC_ANSWER::SUCCESS == answer
						? window.OnSuccess
						: (KOUKUSAYDON_LOGIC_ANSWER::FAIL == answer ? window.OnFail : window.OnTimeout);

				Apply_Results(
					results,
					state,
					&found->second,
					players,
					boss,
					catalog,
					pMadnessPolicy,
					serverTick,
					outDamageEvents,
					outOutput,
					invulnerablePlayers);
			}

			outOutput.strStatus = "pose window judged";
			break;
		}
		default:
			if (reachedEnd)
			{
				Close_Window(boss, window, state, players);
			}
			break;
		}
	}
}

// 호출 · CGameRoom::Handle_InteractionSlot(GameRoom_KoukuPlayerCommands.cpp)
bool CKoukuSaydonLogicRuntime::Record_InteractionSlot(
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	const BOSS_PATTERN_DEFINITION& pattern,
	const SERVER_PLAYER& player,
	const LostArk::Shared::INTERACTION_SLOT slot,
	string& outStatus)
{
	// 판단 1. 슬롯 입력을 받을 춤 창은 해당 패턴 실행의 장부 안에 있어야 한다. 오래된 패턴 입력을 현재 기믹의 정답으로 기록하지 않는다.
	if (!ledger.Is_Active() || ledger.strPatternId != pattern.strPatternId)
	{
		outStatus = "no running pattern owns a dance window";
		return false;
	}

	if (!Is_Valid_InteractionSlot(slot))
	{
		outStatus = "slot is out of range";
		return false;
	}

	const int8_t pose = player.ModeSkillIndexBySlot[static_cast<size_t>(slot)];

	if (pose < 0)
	{
		outStatus = "empty slot";
		return false;
	}

	for (KOUKUSAYDON_LOGIC_WINDOW_STATE& state : ledger.Windows)
	{
		if (!state.bOpened || state.bClosed || state.iWindowIndex >= pattern.LogicWindows.size())
		{
			continue;
		}

		const BOSS_PATTERN_LOGIC_WINDOW& window = pattern.LogicWindows[state.iWindowIndex];

		if (BOSS_PATTERN_LOGIC_KIND::POSE_INPUT != window.eKind)
		{
			continue;
		}

		auto answer = state.Answers.find(player.iPlayerId);

		if (state.Answers.end() == answer)
		{
			answer = state.Answers.emplace(player.iPlayerId, KOUKUSAYDON_LOGIC_ANSWER::NONE).first;
		}

		if (KOUKUSAYDON_LOGIC_ANSWER::NONE != answer->second)
		{
			outStatus = "already answered";
			return false;
		}

		answer->second = static_cast<uint32_t>(pose) == window.iPoseIndex ? KOUKUSAYDON_LOGIC_ANSWER::SUCCESS
																		  : KOUKUSAYDON_LOGIC_ANSWER::FAIL;
		outStatus = KOUKUSAYDON_LOGIC_ANSWER::SUCCESS == answer->second ? "pose matched" : "pose mismatched";
		return true;
	}

	outStatus = "no open dance window";

	return false;
}

bool CKoukuSaydonLogicRuntime::Has_PActiveLedger(
	const vector<pair<uint32_t, uint32_t>>& entries, const uint32_t serverTick)
{
	for (const auto& interval : entries)
	{
		if (Has_ReachedTick(serverTick, interval.first) && !Has_ReachedTick(serverTick, interval.second))
		{
			return true;
		}
	}

	return false;
}

// 호출 · CGameRoom::Update_KoukuPlayerModes(GameRoom_KoukuPlayerCommands.cpp)
void CKoukuSaydonLogicRuntime::Update_PlayerModes(
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const KOUKUSAYDON_LOGIC_LEDGER* const pActiveLedger,
	const BOSS_ENCOUNTER_MADNESS_POLICY* const pMadnessPolicy,
	const uint32_t serverTick)
{
	KOUKU_HUD_MODE ledgerMode =
		nullptr != pActiveLedger && pActiveLedger->Is_Active() ? pActiveLedger->eHudMode : KOUKU_HUD_MODE::NONE;

	if (ledgerMode == KOUKU_HUD_MODE::NONE && pActiveLedger && pActiveLedger->Is_Active() &&
		Has_PActiveLedger(pActiveLedger->ScheduledDanceIntervals, serverTick))
	{
		ledgerMode = KOUKU_HUD_MODE::DANCE;
	}

	for (auto& [playerId, player] : players)
	{
		(void)playerId;

		if (player.Is_Guide())
		{
			player.Clear_KoukuInteractionState();
			player.Clear_KoukuAssignedCard();
			player.eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
			player.iCurrentMadness = player.iMadnessDamageGainPercent = 0u;
			player.dMadnessRemainder = 0.;
			continue;
		}

		const KOUKU_HUD_MODE patternMode =
			nullptr != pActiveLedger && 0u != player.iKoukuSuppressedPatternSequence &&
					player.iKoukuSuppressedPatternSequence == pActiveLedger->iPatternSequence
				? KOUKU_HUD_MODE::NONE
				: ledgerMode;

		player.iMadnessDamageGainPercent = pMadnessPolicy ? pMadnessPolicy->iDamageGainPercent : 0u;

		if (!pMadnessPolicy)
		{
			player.dMadnessRemainder = 0.;
		}

		if (nullptr != pMadnessPolicy && 0u != pMadnessPolicy->iMaximum)
		{
			player.iMaximumMadness = pMadnessPolicy->iMaximum;
			player.iCurrentMadness = (std::min)(player.iCurrentMadness, player.iMaximumMadness);

			if (player.iCurrentMadness >= player.iMaximumMadness)
			{
				Transform_ToClown(player, pMadnessPolicy, serverTick, 0u);
			}
		}

		if (PLAYER_MADNESS_FORM::CLOWN == player.eMadnessForm && 0u != player.iMadnessFormEndTick &&
			Has_ReachedTick(serverTick, player.iMadnessFormEndTick))
		{
			if (KOUKU_HUD_MODE::NONE == patternMode && KOUKU_HUD_MODE::NONE == player.eKoukuAreaHudMode &&
				KOUKU_HUD_MODE::NONE == player.eDebugKoukuHudModeOverride)
			{
				player.eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
				player.iMadnessFormEndTick = 0u;
			}
			// 마리오 중에 광대 유지 시간이 끝나도 그 마감 기록을 보관한다. 마리오에서 나간
			// 다음 틱에 Normal로 돌아갈 수 있어야 광대 형태가 영구히 남지 않는다.
		}

		for (int8_t& index : player.ModeSkillIndexBySlot)
		{
			index = KOUKU_HUD_SLOT_EMPTY;
		}

		const bool alive = 0u != player.iCurrentHp && PLAYER_ACTION_STATE::DEAD != player.eAction;

		if (!alive)
		{
			// 이 구역의 HUD는 사망한 관전자에게도 표시된다. 표시
			// 모드는 유지하고 조작 가능한 슬롯과 변신 상태만 모두 비운다.
			const auto areaMode =
				player.eKoukuAreaHudMode == KOUKU_HUD_MODE::MAZE ? KOUKU_HUD_MODE::MAZE : KOUKU_HUD_MODE::NONE;

			player.Clear_KoukuInteractionState();
			player.eKoukuAreaHudMode = areaMode;
			player.eKoukuHudMode = patternMode == KOUKU_HUD_MODE::DANCE ? patternMode : areaMode;
			player.eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
			continue;
		}

		KOUKU_HUD_MODE mode = KOUKU_HUD_MODE::NONE != patternMode ? patternMode
																  : (KOUKU_HUD_MODE::NONE != player.eKoukuAreaHudMode
																		 ? player.eKoukuAreaHudMode
																		 : player.eDebugKoukuHudModeOverride);

		if (KOUKU_HUD_MODE::NONE != patternMode && PLAYER_MADNESS_FORM::NORMAL == player.eMadnessForm)
		{
			player.bKoukuPatternOwnsClown = true;
			player.eMadnessForm = PLAYER_MADNESS_FORM::CLOWN;
		}
		else if (KOUKU_HUD_MODE::NONE == patternMode && player.bKoukuPatternOwnsClown)
		{
			player.bKoukuPatternOwnsClown = false;

			if (KOUKU_HUD_MODE::NONE == mode && 0u == player.iMadnessFormEndTick)
			{
				player.eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
			}
		}

		if (KOUKU_HUD_MODE::NONE == mode && PLAYER_MADNESS_FORM::CLOWN == player.eMadnessForm)
		{
			mode = KOUKU_HUD_MODE::POLYMORPH;
		}

		// 판단 1. 모드가 바뀌어도 이미 진행 중인 상호작용 애니메이션을 새 모드의 동작으로 재해석하지 않는다.
		if (player.eKoukuHudMode != mode &&
			(PLAYER_ACTION_STATE::INTERACTION == player.eAction || PLAYER_ACTION_STATE::SKILL == player.eAction))
		{
			player.eAction = PLAYER_ACTION_STATE::NONE;
			player.iCurrentSkillId = INVALID_SKILL_ID;
			player.Clear_SkillTarget();
			player.iComboStage = 0u;
			player.hasBufferedComboInput = false;
			player.iActionStartTick = 0u;
			player.fActionElapsedSeconds = 0.f;
		}

		player.eKoukuHudMode = mode;
		uint32_t count = 0u;

		switch (mode)
		{
		case KOUKU_HUD_MODE::DANCE:
			count = 4u;
			break;
		case KOUKU_HUD_MODE::POLYMORPH:
			count = 3u;
			break;
		case KOUKU_HUD_MODE::MARIO:
			count = 2u;
			break;
		case KOUKU_HUD_MODE::MAZE:
			count = 2u;
			break;
		case KOUKU_HUD_MODE::NONE:
			break;
		default:
			break;
		}

		for (uint32_t index = 0u; index < count; ++index)
		{
			player.ModeSkillIndexBySlot[index] = static_cast<int8_t>(index);
		}
	}
}

// 호출 · CGameRoom::Handle_UseItem(GameRoom_Inventory.cpp), CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
bool CKoukuSaydonLogicRuntime::Update_PlayerFear(SERVER_PLAYER& player, const uint32_t serverTick)
{
	if (PLAYER_ACTION_STATE::FEAR == player.eAction &&
		(Has_ReachedTick(serverTick, player.iFearEndTick) || player.iCurrentHp == 0u))
	{
		player.eAction = player.iCurrentHp == 0u ? PLAYER_ACTION_STATE::DEAD : PLAYER_ACTION_STATE::NONE;
		player.iActionStartTick = 0u;
		player.fActionElapsedSeconds = 0.f;
		player.PendingCommand.Clear();
	}

	if (PLAYER_ACTION_STATE::FEAR != player.eAction)
	{
		player.iFearEndTick = 0u;
		player.strFearPresentationId.clear();
		return false;
	}

	return true;
}

// 주요 호출 · CKoukuSaydonLogicRuntime::Apply_Results, CGameRoom::Queue_KoukuCompletionChainSuccess(GameRoom_KoukuTest.cpp)
void CKoukuSaydonLogicRuntime::Apply_Result(
	SERVER_PLAYER& player,
	const BOSS_PATTERN_LOGIC_RESULT& result,
	const SERVER_WORLD_ENTITY& boss,
	const CGameplayCatalog& catalog,
	const BOSS_ENCOUNTER_MADNESS_POLICY* const pMadnessPolicy,
	const uint32_t serverTick,
	vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents,
	const array<float, 2u>* const pContactCenter,
	const bool encounterWipe)
{
	switch (result.eKind)
	{
	case BOSS_PATTERN_LOGIC_RESULT_KIND::PLAYER_INVULNERABILITY:
	{
		// 판단 1. 살아 있는 플레이어와 유효한 지속시간이 있어야 시간제 효과를 시작한다. 이미 사망한 대상에게 종료 시각만 예약하지 않는다.
		if (!player.iCurrentHp || !result.iDurationMs)
		{
			break;
		}

		const auto until = Add_Ticks(serverTick, Ticks_FromMs(result.iDurationMs));

		if (!player.iInvulnerableEndTick || Has_ReachedTick(until, player.iInvulnerableEndTick))
		{
			player.iInvulnerableEndTick = until;
		}

		break;
	}
	case BOSS_PATTERN_LOGIC_RESULT_KIND::RAID_WIPE:
	case BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH:
	case BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE:
	case BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE:
	{
		if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE && !result.iDamageAmount)
		{
			break;
		}

		SERVER_WORLD_TO_PLAYER_HIT hit{};
		hit.iRawDamage = (BOSS_PATTERN_LOGIC_RESULT_KIND::RAID_WIPE == result.eKind ||
						  BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH == result.eKind)
							 ? (std::max)(1u, player.iCurrentHp)
						 : BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE == result.eKind
							 ? result.iDamageAmount
							 : (std::max)(1u, Percent_Of(player.iMaximumHp, result.iPercent));
		hit.fSourceX = boss.fPositionX;
		hit.fSourceZ = boss.fPositionZ;
		hit.fPushRangeM = result.fPushRangeM;
		hit.iPushMs = result.iPushMs;
		hit.bForcePush = result.bForcePush;
		hit.bPushCanLeaveArena = result.bPushCanLeaveArena;
		hit.bPushBallistic = result.bPushBallistic;
		hit.fPushHeightM = result.fPushHeightM;

		if (result.ePushDirection == BOSS_LOGIC_PUSH_DIRECTION::AWAY_FROM_CONTACT)
		{
			if (!pContactCenter)
			{
				break;
			}

			hit.fSourceX = (*pContactCenter)[0];
			hit.fSourceZ = (*pContactCenter)[1];
		}

		if (result.ePushDirection == BOSS_LOGIC_PUSH_DIRECTION::BOSS_FORWARD)
		{
			hit.bUsePushDirection = true;

			const float radians = (boss.fYawDegrees + result.fPushYawOffsetDegrees) * 0.017453292519943295f;
			hit.fPushDirectionX = std::sin(radians);
			hit.fPushDirectionZ = std::cos(radians);
		}

		hit.iServerTick = serverTick;
		hit.bIgnoreDefense = true;
		hit.bIgnoreCounter = true;
		hit.bInstantDeath =
			result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::RAID_WIPE ||
			result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH ||
			(result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE && result.iPercent >= 100u);
		hit.bEncounterWipe = encounterWipe && hit.bInstantDeath;

		if (pContactCenter && Is_CurrentBossHandCapture(player, boss.iNetEntityId, boss.iPatternSequence, serverTick))
		{
			hit.iCaptureOwnerId = boss.iNetEntityId;
			hit.iCapturePatternSequence = boss.iPatternSequence;
		}

		(void)CServerCombatHitRuntime::Apply_WorldToPlayer(player, hit, catalog, outDamageEvents);
		break;
	}
	case BOSS_PATTERN_LOGIC_RESULT_KIND::MADNESS_GAUGE_ADD_PERCENT:
	{
		if (player.Is_Guide() || 0u == player.iMaximumMadness)
		{
			break;
		}

		const uint32_t gain = Percent_Of(player.iMaximumMadness, result.iPercent);
		const uint64_t total = static_cast<uint64_t>(player.iCurrentMadness) + gain;
		player.iCurrentMadness = static_cast<uint32_t>((std::min<uint64_t>)(total, player.iMaximumMadness));

		if (player.iCurrentMadness >= player.iMaximumMadness)
		{
			Transform_ToClown(player, pMadnessPolicy, serverTick, 0u);
		}

		break;
	}
	case BOSS_PATTERN_LOGIC_RESULT_KIND::FEAR:
		// 판단 2. 시간 정지·성스러운 부적·공간 접촉 가능 여부를 통과한 플레이어에게만 공포 상태와 시작 틱을 건다. 이미 보호된 대상을 공포로 덮지 않는다.
		if (!player.Has_TimeStop(serverTick) && !player.Has_HolyCharmProtection(serverTick) &&
			Can_ReceiveSpatialContact(player) && !player.bPatternBound &&
			PLAYER_ACTION_STATE::GRABBED != player.eAction && PLAYER_ACTION_STATE::TRIGGER_MOVE != player.eAction &&
			PLAYER_ACTION_STATE::WALL_CLIMB != player.eAction && PLAYER_ACTION_STATE::FEAR != player.eAction)
		{
			player.eAction = PLAYER_ACTION_STATE::FEAR;
			player.iActionStartTick = serverTick == 0u ? 1u : serverTick;
			player.iFearEndTick = Add_Ticks(player.iActionStartTick, Ticks_FromMs(result.iDurationMs));
			player.strFearPresentationId = result.strFearPresentationId;
			player.iCurrentSkillId = INVALID_SKILL_ID;
			player.Clear_SkillTarget();
			player.iComboStage = 0u;
			player.hasBufferedComboInput = false;
			player.hasReleasedHold = false;
			player.PendingCommand.Clear();
			player.hasMoveGoal = false;
			player.MovePath.clear();
			player.iMovePathIndex = 0u;
			player.fActionElapsedSeconds = 0.f;
			player.iKnockdownEndTick = 0u;
			player.fKnockbackRemainingSeconds = 0.f;
		}
		break;
	case BOSS_PATTERN_LOGIC_RESULT_KIND::CLOWN_TRANSFORM:
		Transform_ToClown(player, pMadnessPolicy, serverTick, result.iDurationMs);
		break;
	case BOSS_PATTERN_LOGIC_RESULT_KIND::FOLLOWUP_PATTERN:
	case BOSS_PATTERN_LOGIC_RESULT_KIND::PLAY_WORLD_OBJECT_MOTION:
	case BOSS_PATTERN_LOGIC_RESULT_KIND::PLAY_CONTACT_WORLD_OBJECT_MOTION:
	case BOSS_PATTERN_LOGIC_RESULT_KIND::COMPLETE_LOGIC_WINDOW:
	/* 잡기에는 해당 플레이어를 붙잡은 정확한 영역이 필요하다. Update의
	ENTER_AREA 처리에서만 그 영역을 알 수 있어 거기서 부착한다. */
	case BOSS_PATTERN_LOGIC_RESULT_KIND::GRAB_TO_WORLD_OBJECT:
	case BOSS_PATTERN_LOGIC_RESULT_KIND::NONE:
	default:
		break;
	}
}

// 주요 호출 · CKoukuSaydonLogicRuntime::Apply_Result, CKoukuSaydonLogicRuntime::Update_PlayerModes
void CKoukuSaydonLogicRuntime::Transform_ToClown(
	SERVER_PLAYER& player,
	const BOSS_ENCOUNTER_MADNESS_POLICY* const pMadnessPolicy,
	const uint32_t serverTick,
	const uint32_t durationMs)
{
	if (player.Is_Guide() || 0u == player.iCurrentHp || PLAYER_ACTION_STATE::DEAD == player.eAction)
	{
		return;
	}

	const uint32_t holdMs = 0u != durationMs ? durationMs
											 : (nullptr != pMadnessPolicy && 0u != pMadnessPolicy->iClownHoldMs
													? pMadnessPolicy->iClownHoldMs
													: static_cast<uint32_t>(DEFAULT_CLOWN_HOLD_MS));

	player.bKoukuPatternOwnsClown = false;
	player.eMadnessForm = PLAYER_MADNESS_FORM::CLOWN;
	player.iMadnessFormEndTick = Add_Ticks(serverTick, Ticks_FromMs(holdMs));
	player.iCurrentMadness = 0u;
	player.dMadnessRemainder = 0.;
}

bool CKoukuSaydonLogicRuntime::Reflects_ShieldReflected(
	const float sourceX,
	const float sourceZ,
	const float centerX,
	const float centerZ,
	const float yaw,
	const float halfAngle,
	const float radiusX,
	const float radiusZ)
{
	const float dx = sourceX - centerX, dz = sourceZ - centerZ;

	if (!std::isfinite(dx) || !std::isfinite(dz) || dx * dx + dz * dz < 0.0001f)
	{
		return false;
	}

	const float radians = yaw * .017453292519943295f;
	const float x = (std::cos(radians) * dx - std::sin(radians) * dz) / radiusX;
	const float z = (std::sin(radians) * dx + std::cos(radians) * dz) / radiusZ;

	return std::fabs(static_cast<float>(std::atan2(x, z) * DEGREES_PER_RADIAN)) <= halfAngle;
}

// 호출 · CPlayerSkillSystem::Update(PlayerSkillSystem.cpp)
bool CKoukuSaydonLogicRuntime::Is_ShieldReflected(
	const SERVER_WORLD_ENTITY& boss, const float sourceX, const float sourceZ) noexcept
{
	for (const auto& retained : boss.KoukuRetainedLogicOwners)
	{
		if (const auto owner = retained.lock(); owner && Is_ShieldReflected(*owner, sourceX, sourceZ))
		{
			return true;
		}
	}

	if (!boss.bKoukuShieldActive || boss.fKoukuShieldArcDegrees <= 0.f)
	{
		return false;
	}

	if (!boss.KoukuShieldRegions.empty())
	{
		const float radians = boss.fYawDegrees * 0.017453292519943295f;

		for (const auto& region : boss.KoukuShieldRegions)
		{
			// 판단 1. 원거리 공격도 방향을 기준으로 반사한다. 부채꼴 반경은
			// 디버그 표시 범위이므로 공격 거리 제한에 쓰지 않는다.
			if (!region.bSector || region.bReverseSector || region.eAnchor != BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT)
			{
				continue;
			}

			const float centerX =
				boss.fPositionX + std::cos(radians) * region.fCenterX + std::sin(radians) * region.fCenterZ;
			const float centerZ =
				boss.fPositionZ - std::sin(radians) * region.fCenterX + std::cos(radians) * region.fCenterZ;

			if (Reflects_ShieldReflected(
					sourceX,
					sourceZ,
					centerX,
					centerZ,
					boss.fYawDegrees + region.fYawDegrees,
					region.fHalfAngleDegrees,
					region.fRadiusXM > 0.f ? region.fRadiusXM : region.fRadiusM,
					region.fRadiusZM > 0.f ? region.fRadiusZM : region.fRadiusM))
			{
				return true;
			}
		}

		return false;
	}

	return Reflects_ShieldReflected(
		sourceX,
		sourceZ,
		boss.fPositionX,
		boss.fPositionZ,
		boss.fYawDegrees + boss.fKoukuShieldNormalYawOffsetDegrees,
		boss.fKoukuShieldArcDegrees * 0.5f);
}

// 주요 호출 · CKoukuSaydonLogicRuntime::Apply_Result, CKoukuSaydonLogicRuntime::Apply_Results
bool CKoukuSaydonLogicRuntime::Has_ReachedTick(const uint32_t serverTick, const uint32_t targetTick) noexcept
{
	if (0u == targetTick || 0u == serverTick)
	{
		return false;
	}

	return static_cast<int32_t>(serverTick - targetTick) >= 0;
}

// 주요 호출 · CKoukuSaydonLogicRuntime::Apply_Result, CKoukuSaydonLogicRuntime::Build
uint32_t CKoukuSaydonLogicRuntime::Add_Ticks(const uint32_t tick, const uint32_t ticks) noexcept
{
	// 틱 0은 ‘발생한 적 없음’을 뜻하는 예약값이다. 틱 번호가 한 바퀴 돌아도 0을 건너뛴다.
	const uint32_t result = tick + ticks;

	return 0u == result ? 1u : result;
}

// 주요 호출 · CKoukuSaydonLogicRuntime::Apply_Result, CKoukuSaydonLogicRuntime::Build
uint32_t CKoukuSaydonLogicRuntime::Ticks_FromMs(const uint32_t ms) noexcept
{
	const uint64_t ticks = (static_cast<uint64_t>(ms) * SERVER_TICK_HZ + 999u) / 1000u;

	return static_cast<uint32_t>((std::min<uint64_t>)(ticks, (numeric_limits<uint32_t>::max)() - 1u));
}

void CKoukuSaydonLogicRuntime::Order_CardMazePlayers(
	vector<uint32_t>& entries, const map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players)
{
	using ENTRY = pair<pair<float, LostArk::Shared::PLAYER_ID>, uint32_t>;
	vector<ENTRY> ordered;
	ordered.reserve(entries.size());

	for (const auto& item : entries)
	{
		ordered.emplace_back(pair{-players.at(item).fPositionX, item}, item);
	}

	std::ranges::sort(ordered, std::less{}, &ENTRY::first);

	for (size_t index = 0; index < entries.size(); ++index)
	{
		entries[index] = ordered[index].second;
	}
}

// 주요 호출 · CKoukuSaydonLogicRuntime::Enter_CardMaze, CKoukuSaydonLogicRuntime::Stage_CardMazeEntryPlayers
void CKoukuSaydonLogicRuntime::Capture_CardMazeEntryRoster(
	KOUKUSAYDON_LOGIC_LEDGER& ledger, const map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players)
{
	// 판단 1. 미로 입장 대상은 처음 얻은 명단으로 고정한다. 이후 틱의 플레이어 상태로 다시 채우면 같은 실행 중에 참가자가 바뀔 수 있다.
	if (ledger.bCardMazeEntryRosterCaptured)
	{
		return;
	}

	ledger.bCardMazeEntryRosterCaptured = true;

	for (const auto& [id, player] : players)
	{
		if (player.Is_Human() && (Is_Judgeable(player) || !player.iCurrentHp) &&
			player.eCardMazeRole == LostArk::Shared::CARD_MAZE_ROLE::NONE)
		{
			ledger.CardMazeEntryPlayers.push_back(id);
		}
	}

	Order_CardMazePlayers(ledger.CardMazeEntryPlayers, players);
}

// 주요 호출 · CKoukuSaydonLogicRuntime::Discard, CKoukuSaydonLogicRuntime::Enter_CardMaze
void CKoukuSaydonLogicRuntime::Reveal_CardMazeEntryPlayers(
	const KOUKUSAYDON_LOGIC_LEDGER& ledger, map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players)
{
	for (const auto id : ledger.CardMazeEntryPlayers)
	{
		if (auto found = players.find(id); found != players.end())
		{
			found->second.CardMaze.flags &= static_cast<uint8_t>(~LostArk::Shared::CARD_MAZE_ENTRY_HIDDEN);
		}
	}
}

bool CKoukuSaydonLogicRuntime::Reject_CardMazeEntryPlayers(
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	string& outStatus,
	const char* reason)
{
	Reveal_CardMazeEntryPlayers(ledger, players);
	// 이번 실행을 이미 캡처했다는 플래그를 보존한다. 뒤에 오는 숨김·진입 큐가 거부된 실행을 다시 캡처하지 않게 한다.
	ledger.CardMazeEntryPlayers.clear();
	ledger.iCardMazeNextHiddenPlayer = 0u;
	outStatus = string("Card maze staging preserved all player positions: ") + reason;

	return false;
}

bool CKoukuSaydonLogicRuntime::Is_InvalidCoordinate(float value)
{
	return !std::isfinite(value) || std::abs(value) > 100000.f;
}

// 호출 · CKoukuSaydonLogicRuntime::Update
bool CKoukuSaydonLogicRuntime::Stage_CardMazeEntryPlayers(
	const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const CServerNavigation* navigation,
	const CServerCollisionSystem* collision,
	string& outStatus)
{
	Capture_CardMazeEntryRoster(ledger, players);

	// 판단 1. 참가자 수에 맞는 입장 위치와 실제 보행 격자를 확보해야 카드 미로 진입을 준비할 수 있다. 일부만 순간이동시키기 전에 전체 입력을 확인한다.
	if (!navigation || !navigation->Is_Loaded() || trigger.PlayerEntryPositions.empty() ||
		trigger.PlayerEntryPositions.size() > 4u || ledger.CardMazeEntryPlayers.empty() ||
		ledger.CardMazeEntryPlayers.size() > trigger.PlayerEntryPositions.size())
	{
		return Reject_CardMazeEntryPlayers(
			ledger,
			players,
			outStatus,
			"navigation, roster or destination count is unavailable");
	}

	vector<SERVER_NAV_POINT> grounds;

	for (const auto& position : trigger.PlayerEntryPositions)
	{
		SERVER_NAV_POINT ground{};

		if (std::any_of(position.begin(), position.end(), Is_InvalidCoordinate) ||
			!navigation->Is_PointWalkableExact(position[0], position[2]) ||
			!navigation->Sample_Position(position[0], position[2], ground) || std::abs(ground.y - position[1]) > 1.f)
		{
			return Reject_CardMazeEntryPlayers(
				ledger,
				players,
				outStatus,
				"a destination is not on its authored navigation floor");
		}

		grounds.push_back(ground);
	}

	vector<pair<PLAYER_ID, SERVER_PLAYER>> staged;

	for (size_t slot = 0u; slot < ledger.CardMazeEntryPlayers.size(); ++slot)
	{
		const auto id = ledger.CardMazeEntryPlayers[slot];
		const auto found = players.find(id);

		if (found == players.end())
		{
			return Reject_CardMazeEntryPlayers(ledger, players, outStatus, "an entry participant is no longer present");
		}

		const auto& source = found->second;
		const auto& position = trigger.PlayerEntryPositions[slot];

		if ((source.iCurrentHp && !Is_Judgeable(source)) || source.bPatternBound || source.TriggerMove.isActive ||
			source.iMarioStage || source.bArenaEjectionActive || source.CardMaze.transferStartTick ||
			source.eCardMazeRole != CARD_MAZE_ROLE::NONE ||
			(collision &&
			 !collision->Is_PlayerPositionClear(position[0], grounds[slot].y, position[2], source.iNetEntityId)))
		{
			return Reject_CardMazeEntryPlayers(
				ledger,
				players,
				outStatus,
				"a participant or destination is unavailable");
		}

		SERVER_PLAYER player = source;
		player.Clear_CardMazeState();
		player.Clear_KoukuInteractionState();
		player.fPositionX = position[0];
		player.fPositionY = grounds[slot].y;
		player.fPositionZ = position[2];
		player.hasMoveGoal = false;
		player.MovePath.clear();
		player.iMovePathIndex = 0u;
		player.PendingCommand.Clear();
		player.Clear_SkillTarget();
		player.Projectiles.clear();
		player.eAction = player.iCurrentHp ? PLAYER_ACTION_STATE::NONE : PLAYER_ACTION_STATE::DEAD;
		player.iCurrentSkillId = INVALID_SKILL_ID;
		player.iActionStartTick = 0u;
		player.fActionElapsedSeconds = 0.f;
		player.iComboStage = 0u;
		player.hasBufferedComboInput = false;
		player.fKnockbackRemainingSeconds = 0.f;
		staged.emplace_back(id, std::move(player));
	}

	for (auto& [id, player] : staged)
	{
		players.at(id) = std::move(player);
	}

	ledger.iCardMazeNextHiddenPlayer = 0u;
	outStatus = "Card maze cinematic staging committed";

	return true;
}

bool CKoukuSaydonLogicRuntime::Reject_CardMaze(
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	string& outStatus,
	const char* reason)
{
	Reveal_CardMazeEntryPlayers(ledger, players);
	outStatus = string("Card maze entry preserved all player positions: ") + reason;

	return false;
}

// 호출 · CKoukuSaydonLogicRuntime::Update
bool CKoukuSaydonLogicRuntime::Enter_CardMaze(
	const BOSS_PATTERN_MECHANIC_TRIGGER& trigger,
	KOUKUSAYDON_LOGIC_LEDGER& ledger,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const CServerNavigation* navigation,
	const CServerCollisionSystem* collision,
	string& outStatus)
{
	Capture_CardMazeEntryRoster(ledger, players);

	SERVER_NAV_POINT ground{};

	if (!navigation || !navigation->Is_Loaded() ||
		!navigation->Is_PointWalkableExact(trigger.fTeleportX, trigger.fTeleportZ) ||
		!navigation->Sample_Position(trigger.fTeleportX, trigger.fTeleportZ, ground) ||
		std::abs(ground.y - trigger.fTeleportY) > 1.f ||
		!CKoukuCardMazeRuntime::In_SafeZone(trigger.fTeleportX, trigger.fTeleportZ))
	{
		return Reject_CardMaze(ledger, players, outStatus, "destination is not on the maze central navigation");
	}

	vector<pair<PLAYER_ID, SERVER_PLAYER>> staged;

	for (const auto id : ledger.CardMazeEntryPlayers)
	{
		const auto found = players.find(id);

		if (found == players.end())
		{
			continue;
		}

		const auto& source = found->second;

		// 판단 1. 명단의 한 사람이라도 결박이나 다른 강제 이동 중이면 일괄 이동을 거절한다. 각 플레이어의 후보를 모두 준비한 뒤에만 실제 방 상태를 교체한다.
		if ((source.iCurrentHp && !Is_Judgeable(source)) || source.bPatternBound || source.TriggerMove.isActive ||
			source.bArenaEjectionActive || source.CardMaze.transferStartTick ||
			source.eCardMazeRole != CARD_MAZE_ROLE::NONE ||
			(collision &&
			 !collision->Is_PlayerPositionClear(trigger.fTeleportX, ground.y, trigger.fTeleportZ, source.iNetEntityId)))
		{
			return Reject_CardMaze(ledger, players, outStatus, "a participant or destination is unavailable");
		}

		SERVER_PLAYER player = source;
		player.Clear_CardMazeState();
		player.Clear_KoukuInteractionState();
		player.eKoukuAreaHudMode = KOUKU_HUD_MODE::MAZE;
		player.eMadnessForm = PLAYER_MADNESS_FORM::NORMAL;
		player.fPositionX = trigger.fTeleportX;
		player.fPositionY = ground.y;
		player.fPositionZ = trigger.fTeleportZ;
		player.hasMoveGoal = false;
		player.MovePath.clear();
		player.iMovePathIndex = 0u;
		player.PendingCommand.Clear();
		player.Clear_SkillTarget();
		player.Projectiles.clear();
		player.eAction = player.iCurrentHp ? PLAYER_ACTION_STATE::NONE : PLAYER_ACTION_STATE::DEAD;
		player.iCurrentSkillId = INVALID_SKILL_ID;
		player.iActionStartTick = 0u;
		player.fActionElapsedSeconds = 0.f;
		player.iComboStage = 0u;
		player.hasBufferedComboInput = false;
		player.fKnockbackRemainingSeconds = 0.f;
		staged.emplace_back(id, std::move(player));
	}

	if (staged.empty())
	{
		return Reject_CardMaze(ledger, players, outStatus, "no entry participant remains");
	}

	for (auto& [id, player] : staged)
	{
		players.at(id) = std::move(player);
	}

	Reveal_CardMazeEntryPlayers(ledger, players);
	outStatus = "Card maze entry committed; strike the central telescope with Q to begin";

	return true;
}

// 호출 · CKoukuSaydonLogicRuntime::Open_Window, CKoukuSaydonLogicRuntime::Update
void CKoukuSaydonLogicRuntime::Capture_StartRegions(
	const SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_LOGIC_WINDOW& window,
	KOUKUSAYDON_LOGIC_WINDOW_STATE& state,
	const uint32_t patternElapsedTicks)
{
	for (const auto& region : window.CardRegions)
	{
		if (region.eAnchor != BOSS_LOGIC_REGION_ANCHOR::BOSS_START || state.FrozenRegions.contains(region.strRegionId))
		{
			continue;
		}

		const auto captureStartMs =
			region.iAnchorCaptureStartMs == 0xffffffffu ? window.iStartMs : region.iAnchorCaptureStartMs;

		// 판단 1. 시작 위치를 고정하는 구역도 지정 캡처 시각에 이르러야 좌표를 보관한다. 이전 틱에서 일찍 샘플해 움직이는 보스의 위치를 잘못 고정하지 않는다.
		if (patternElapsedTicks < Ticks_FromMs(captureStartMs))
		{
			continue;
		}

		auto source = region;
		source.eAnchor = BOSS_LOGIC_REGION_ANCHOR::BOSS_CURRENT;
		source.bLinearMotion = false;
		LOGIC_REGION_TRANSFORM transform;

		if (!Resolve_LogicRegionTransform(source, boss, double(captureStartMs) * .03, transform))
		{
			continue;
		}

		auto frozen = region;
		frozen.eAnchor = BOSS_LOGIC_REGION_ANCHOR::WORLD;
		frozen.WorldTrack = {};
		frozen.fCenterX = transform.centerX;
		frozen.fCenterZ = transform.centerZ;
		frozen.fCenterY = transform.centerY + ((source.bCylinder || source.bLinearMotion) ? 0.f : boss.fPositionY);
		frozen.fYawDegrees = transform.yaw;
		frozen.fHalfX = transform.halfX;
		frozen.fHalfY = transform.halfY;
		frozen.fHalfZ = transform.halfZ;
		frozen.fRadiusM = transform.radius;
		frozen.fRadiusXM = transform.radiusX;
		frozen.fRadiusZM = transform.radiusZ;

		const float yaw = (transform.yaw - region.fYawDegrees) * .017453292519943295f;
		const float x = region.EndPositionOffset[0], z = region.EndPositionOffset[2];
		frozen.EndPositionOffset[0] = std::cos(yaw) * x + std::sin(yaw) * z;
		frozen.EndPositionOffset[2] = -std::sin(yaw) * x + std::cos(yaw) * z;
		state.FrozenRegions.emplace(region.strRegionId, std::move(frozen));
	}
}

// 호출 · CKoukuSaydonLogicRuntime::Update
void CKoukuSaydonLogicRuntime::Open_Window(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_LOGIC_WINDOW& window,
	KOUKUSAYDON_LOGIC_WINDOW_STATE& state,
	const KOUKUSAYDON_LOGIC_LEDGER& ledger,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players)
{
	(void)ledger;
	state.bOpened = true;
	state.Answers.clear();
	state.InsidePlayers.clear();
	state.NextContactHitTicks.clear();

	Capture_StartRegions(boss, window, state, Ticks_FromMs(window.iStartMs));

	switch (window.eKind)
	{
	case BOSS_PATTERN_LOGIC_KIND::CARD_DICE_BIND:
	{
		vector<SERVER_PLAYER*> eligible;

		for (auto& [id, player] : players)
		{
			// 판단 1. 주사위 속박은 판정 가능한 참가자 중 다른 패턴이나 마리오에 묶이지 않은 사람에게만 배정한다. 동시에 두 기믹이 사람을 소유하지 않게 한다.
			if (Is_Judgeable(player) && !player.bPatternBound && !player.iMarioStage && !player.TriggerMove.isActive &&
				player.eCardMazeRole == CARD_MAZE_ROLE::NONE)
			{
				eligible.push_back(&player);
			}
		}

		if (eligible.empty())
		{
			break;
		}

		auto* freePlayer = eligible
			[Mix((static_cast<uint64_t>(boss.iPatternSequence) << 32u) ^ boss.iNetEntityId ^ state.iStartTick) %
			 eligible.size()];

		state.iFreePlayerNetEntityId = freePlayer->iNetEntityId;
		boss.iTargetEntityId = boss.iPatternTargetEntityId = freePlayer->iNetEntityId;

		for (auto* player : eligible)
		{
			if (player == freePlayer)
			{
				continue;
			}

			player->fPatternBindRestoreX = player->fPositionX;
			player->fPatternBindRestoreY = player->fPositionY;
			player->fPatternBindRestoreZ = player->fPositionZ;
			player->fPatternBindRestoreYawDegrees = player->fYawDegrees;
			player->bPatternBindRestoreCombatReady = player->isCombatReady;
			player->bPatternBound = true;
			player->iPatternBindOwnerNetEntityId = boss.iNetEntityId;
			player->iPatternBindSequence = boss.iPatternSequence;
			player->iPatternBindEndTick = state.iEndTick;
			player->eAction = PLAYER_ACTION_STATE::NONE;
			player->iCurrentSkillId = INVALID_SKILL_ID;
			player->iActionStartTick = 0u;
			player->fActionElapsedSeconds = 0.f;
			player->Clear_SkillTarget();
			player->iComboStage = 0u;
			player->hasBufferedComboInput = false;
			player->hasReleasedHold = false;
			player->PendingCommand.Clear();
			player->hasMoveGoal = false;
			player->MovePath.clear();
			player->iMovePathIndex = 0u;
			player->iFearEndTick = 0u;
			player->strFearPresentationId.clear();
			player->iKnockdownEndTick = 0u;
			player->fKnockbackRemainingSeconds = 0.f;
			state.BoundPlayers.emplace(player->iPlayerId, player->iNetEntityId);
		}

		break;
	}
	case BOSS_PATTERN_LOGIC_KIND::ROULETTE_CARD_MATCH:
		for (auto& [playerId, player] : players)
		{
			if (Is_Judgeable(player))
			{
				state.Answers[playerId] = KOUKUSAYDON_LOGIC_ANSWER::NONE;
			}
		}
		break;
	case BOSS_PATTERN_LOGIC_KIND::COUNTER_WINDOW:
		(void)CBossCombatRuntime::Set_Flag(boss.BossCombat, SERVER_BOSS_COMBAT_FLAG::COUNTERABLE, true);
		break;
	case BOSS_PATTERN_LOGIC_KIND::BOSS_DAMAGE_REDUCTION:
		++boss.iKoukuDamageReductionWindows;
		break;
	case BOSS_PATTERN_LOGIC_KIND::STAGGER_WINDOW:
		boss.iKoukuItemStaggerMaximum = window.iThreshold;
		boss.iKoukuItemStaggerCredit = 0u;
		boss.bKoukuShieldActive = window.fShieldArcDegrees > 0.f;
		boss.fKoukuShieldArcDegrees = window.fShieldArcDegrees;
		boss.fKoukuShieldNormalYawOffsetDegrees = window.fNormalYawOffsetDegrees;
		boss.KoukuShieldRegions = window.CardRegions;
		break;
	case BOSS_PATTERN_LOGIC_KIND::OBJECT_OVERLAP:
	case BOSS_PATTERN_LOGIC_KIND::OBJECT_CONTACT:
	case BOSS_PATTERN_LOGIC_KIND::EXTERNAL_SIGNAL:
	case BOSS_PATTERN_LOGIC_KIND::ATTACHMENT_HOLD:
		// 월드 객체 하나의 결과는 파티 명단과 독립적으로 판정한다.
		break;
	case BOSS_PATTERN_LOGIC_KIND::GAZE_REAL_BOSS:
	case BOSS_PATTERN_LOGIC_KIND::POSE_INPUT:
	default:
		for (auto& [playerId, player] : players)
		{
			if (Is_Judgeable(player))
			{
				state.Answers[playerId] = KOUKUSAYDON_LOGIC_ANSWER::NONE;
			}
		}
		break;
	}
}

// 호출 · CKoukuSaydonLogicRuntime::Update
void CKoukuSaydonLogicRuntime::Close_Window(
	SERVER_WORLD_ENTITY& boss,
	const BOSS_PATTERN_LOGIC_WINDOW& window,
	KOUKUSAYDON_LOGIC_WINDOW_STATE& state,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players)
{
	if (state.bClosed)
	{
		return;
	}

	state.bClosed = true;

	if (state.bOpened && window.eKind == BOSS_PATTERN_LOGIC_KIND::BOSS_DAMAGE_REDUCTION &&
		boss.iKoukuDamageReductionWindows)
	{
		--boss.iKoukuDamageReductionWindows;
	}

	if (window.eKind == BOSS_PATTERN_LOGIC_KIND::COUNTER_WINDOW)
	{
		(void)CBossCombatRuntime::Set_Flag(boss.BossCombat, SERVER_BOSS_COMBAT_FLAG::COUNTERABLE, false);
	}

	for (const auto& [id, entityId] : state.BoundPlayers)
	{
		const auto found = players.find(id);

		// 판단 1. 창이 기록한 플레이어·개체와 결박 소유자가 아직 맞을 때만 결박을 해제한다. 뒤에 다른 패턴이 건 결박까지 창 종료로 풀지 않는다.
		if (found != players.end() && found->second.iNetEntityId == entityId &&
			found->second.iPatternBindOwnerNetEntityId == boss.iNetEntityId &&
			found->second.iPatternBindSequence == boss.iPatternSequence)
		{
			found->second.Clear_PatternBindStatus();
		}
	}

	state.BoundPlayers.clear();
	(void)players;

	if (BOSS_PATTERN_LOGIC_KIND::STAGGER_WINDOW == window.eKind)
	{
		boss.iKoukuItemStaggerMaximum = 0u;
		boss.iKoukuItemStaggerCredit = 0u;
		boss.bKoukuShieldActive = false;
		boss.fKoukuShieldArcDegrees = 0.f;
		boss.KoukuShieldRegions.clear();
	}
}

auto CKoukuSaydonLogicRuntime::Remove_IsOutgoing(
	vector<LostArk::Shared::DAMAGE_EVENT>& entries, SERVER_PLAYER& player, size_t firstDamageEvent)
{
	auto next = entries.begin() + firstDamageEvent;

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& event = *it;

		// 판단 1. 이 플레이어가 받은 흡수 사건만 거른다. 가한 피해와 다른 대상의 흡수는 원래 순서로 앞에 모아 호출자가 지울 범위를 나눈다.
		if (!event.isOutgoing && event.iTargetNetEntityId == player.iNetEntityId &&
			event.eHitFlag == LostArk::Shared::DAMAGE_HIT_FLAG::ABSORB)
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	return next;
}

bool CKoukuSaydonLogicRuntime::Is_DamageResult(const BOSS_PATTERN_LOGIC_RESULT& result)
{
	return result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::RAID_WIPE ||
		   result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH ||
		   result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE ||
		   result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE;
}

void CKoukuSaydonLogicRuntime::Apply_PlayerResult(
	KOUKUSAYDON_LOGIC_WINDOW_STATE& state,
	const SERVER_WORLD_ENTITY& boss,
	const CGameplayCatalog& catalog,
	const BOSS_ENCOUNTER_MADNESS_POLICY* const pMadnessPolicy,
	const uint32_t serverTick,
	vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents,
	const set<LostArk::Shared::PLAYER_ID>& invulnerablePlayers,
	const array<float, 2>* const pContactCenter,
	const bool spatialContact,
	const BOSS_PATTERN_LOGIC_RESULT& result,
	const bool hasDamage,
	const bool hasAuthoredMadness,
	const bool independentMadness,
	set<LostArk::Shared::PLAYER_ID>& damagedPlayers,
	const bool lethal,
	SERVER_PLAYER& player)
{
	// 판단 1. 같은 패턴에서 안전 구역을 해결했다면 일반 치명타격의 우회 처리를 검사하기 전에 그 판정을 취소한다.
	if (invulnerablePlayers.contains(player.iPlayerId) &&
		(result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH ||
		 result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE ||
		 result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FIXED_DAMAGE ||
		 result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::FEAR))
	{
		return;
	}

	if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MADNESS_GAUGE_ADD_PERCENT &&
		((independentMadness && !Can_ReceiveSpatialContact(player)) ||
		 (hasDamage && ((!independentMadness && !damagedPlayers.contains(player.iPlayerId)) || !player.iCurrentHp ||
						player.eMadnessForm != LostArk::Shared::PLAYER_MADNESS_FORM::NORMAL))))
	{
		return;
	}

	const auto automaticGain = player.iMadnessDamageGainPercent;
	const auto hpBefore = player.iCurrentHp;
	const auto firstDamageEvent = outDamageEvents.size();

	if (hasAuthoredMadness && Is_DamageResult(result))
	{
		player.iMadnessDamageGainPercent = 0u;
	}

	// 판단 2. 특수 광기 원천과 정책·주기가 모두 있을 때만 플레이어 최대 광기를 기준으로 실제 증가량을 구한다. 일반 결과와 특정 원천의 획득 주기를 섞지 않는다.
	if (state.iMadnessSource && pMadnessPolicy && pMadnessPolicy->iSpecialIntervalMs &&
		result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MADNESS_GAUGE_ADD_PERCENT)
	{
		const bool ball = state.iMadnessSource == 1u;
		const double gain = static_cast<double>(player.iMaximumMadness) *
							(ball ? pMadnessPolicy->iBallGainPercent : pMadnessPolicy->iDollGainPercent) / 100. *
							(ball ? pMadnessPolicy->iBallMultiplierPercent : pMadnessPolicy->iDollMultiplierPercent) /
							100. * state.iMadnessContactIntervalMs / pMadnessPolicy->iSpecialIntervalMs;

		CServerCombatHitRuntime::Add_MadnessGauge(player, gain);

		if (player.iMaximumMadness && player.iCurrentMadness >= player.iMaximumMadness)
		{
			Transform_ToClown(player, pMadnessPolicy, serverTick, 0u);
		}
	}
	else
	{
		Apply_Result(
			player,
			result,
			boss,
			catalog,
			pMadnessPolicy,
			serverTick,
			outDamageEvents,
			pContactCenter,
			!spatialContact && lethal);
	}

	player.iMadnessDamageGainPercent = automaticGain;

	// 특수 게이지만 바꾸는 접촉은 보호막이 있을 때 전투 문구를 발행하지
	// 않는다. 실제 HP 피해와 앞선 결과·대상에서 발생한 이벤트는 보존한다.

	if (independentMadness && Is_DamageResult(result))
	{
		outDamageEvents.erase(Remove_IsOutgoing(outDamageEvents, player, firstDamageEvent), outDamageEvents.end());
	}

	if (Is_DamageResult(result) && player.iCurrentHp < hpBefore)
	{
		damagedPlayers.insert(player.iPlayerId);
	}
}

// 호출 · CKoukuSaydonLogicRuntime::Update
void CKoukuSaydonLogicRuntime::Apply_Results(
	const vector<BOSS_PATTERN_LOGIC_RESULT>& results,
	KOUKUSAYDON_LOGIC_WINDOW_STATE& state,
	SERVER_PLAYER* const pPlayer,
	map<LostArk::Shared::PLAYER_ID, SERVER_PLAYER>& players,
	const SERVER_WORLD_ENTITY& boss,
	const CGameplayCatalog& catalog,
	const BOSS_ENCOUNTER_MADNESS_POLICY* const pMadnessPolicy,
	const uint32_t serverTick,
	vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents,
	KOUKUSAYDON_LOGIC_OUTPUT& outOutput,
	const set<LostArk::Shared::PLAYER_ID>& invulnerablePlayers,
	const array<float, 2u>* const pContactCenter,
	const bool spatialContact)
{
	const bool hasDamage = std::any_of(results.begin(), results.end(), Is_DamageResult);
	const bool hasAuthoredMadness =
		(std::ranges::find(
			 results,
			 BOSS_PATTERN_LOGIC_RESULT_KIND::MADNESS_GAUGE_ADD_PERCENT,
			 &BOSS_PATTERN_LOGIC_RESULT::eKind) != results.end());
	const bool independentMadness = spatialContact && pContactCenter && state.iMadnessSource != 0u;
	set<LostArk::Shared::PLAYER_ID> damagedPlayers;

	// 일반 명시 게이지는 실제 HP 피해가 있어야 적용한다. 공·인형
	// 접촉 게이지는 피해 경감·보호막·피해 차단과 독립적으로 판정한다.
	// 이 판정에 명시량이 있으면 HP 비례 자동 증가를 대체한다.
	vector<const BOSS_PATTERN_LOGIC_RESULT*> ordered;
	ordered.reserve(results.size());

	for (const auto& result : results)
	{
		if (!hasDamage || result.eKind != BOSS_PATTERN_LOGIC_RESULT_KIND::MADNESS_GAUGE_ADD_PERCENT)
		{
			ordered.push_back(&result);
		}
	}

	if (hasDamage)
	{
		for (const auto& result : results)
		{
			if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MADNESS_GAUGE_ADD_PERCENT)
			{
				ordered.push_back(&result);
			}
		}
	}

	for (const auto* resultPointer : ordered)
	{
		const auto& result = *resultPointer;

		// 판단 1. 동료는 위험 구역에 닿을 수 있지만 레이드 기믹의 응답자나 완료자로 처리하지 않는다.
		if (pPlayer && pPlayer->Is_Guide() &&
			(!spatialContact || (!Is_DamageResult(result) && result.eKind != BOSS_PATTERN_LOGIC_RESULT_KIND::FEAR &&
								 result.eKind != BOSS_PATTERN_LOGIC_RESULT_KIND::CAPTURE_PLAYER &&
								 result.eKind != BOSS_PATTERN_LOGIC_RESULT_KIND::GRAB_TO_WORLD_OBJECT)))
		{
			continue;
		}

		if (result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::RAID_WIPE)
		{
			if (pPlayer && !pPlayer->Is_Human())
			{
				continue;
			}

			// GAZE의 실패 대상 한 명이 호출해도 이 Result만 같은 방의 살아 있는 인간 전원을 대상으로 한다.
			// 공용 전투 사망 처리를 재사용해 무적·보호막을 우회하고 사망 정리와 DamageEvent 복제를 함께 남긴다.
			// 여러 플레이어가 같은 tick에 실패해도 사망한 대상은 재적용하지 않으며 Guide는 포함하지 않는다.
			for (auto& [playerId, player] : players)
			{
				(void)playerId;

				if (player.Is_Human() && player.iCurrentHp)
				{
					Apply_Result(
						player,
						result,
						boss,
						catalog,
						pMadnessPolicy,
						serverTick,
						outDamageEvents,
						nullptr,
						true);
				}
			}

			continue;
		}

		// 판단 2. 포획 결과에 실제 플레이어가 있고 지금 공간 접촉을 받을 수 있을 때만 부착을 시도한다. 이미 다른 행동 상태로 보호받는 대상까지 손에 놓지 않는다.
		if (BOSS_PATTERN_LOGIC_RESULT_KIND::CAPTURE_PLAYER == result.eKind)
		{
			if (pPlayer && Can_ReceiveSpatialContact(*pPlayer) &&
				pPlayer->eAction != LostArk::Shared::PLAYER_ACTION_STATE::FEAR && state.iHoldEndTick &&
				Has_ReachedTick(serverTick, state.iHoldStartTick) && !Has_ReachedTick(serverTick, state.iHoldEndTick) &&
				(std::ranges::find(
					 outOutput.CaptureRequests,
					 pPlayer->iNetEntityId,
					 &KOUKUSAYDON_LOGIC_CAPTURE_REQUEST::iPlayerNetEntityId) == outOutput.CaptureRequests.end()))
			{
				outOutput.CaptureRequests.push_back(
					{pPlayer->iNetEntityId, result.eAttachmentSlot, state.iHoldEndTick, state.iWindowIndex});
			}

			continue;
		}

		// 판단 3. 대상 월드 인스턴스와 동작의 조합을 처음 기록했을 때만 재생을 요청한다. 같은 결과가 반복 평가돼도 기존 동작을 계속 되감지 않는다.
		if (BOSS_PATTERN_LOGIC_RESULT_KIND::PLAY_WORLD_OBJECT_MOTION == result.eKind)
		{
			if (state.AppliedWorldMotions.emplace(result.strTargetWorldInstanceId, result.strMotionInstanceId).second)
			{
				KOUKUSAYDON_LOGIC_WORLD_PLAY play;
				play.strInstanceId = result.strMotionInstanceId;
				play.strTargetSequenceInstanceId = result.strTargetWorldInstanceId;
				play.iStartTick = serverTick;
				outOutput.WorldSequencePlays.push_back(std::move(play));
			}

			continue;
		}

		if (BOSS_PATTERN_LOGIC_RESULT_KIND::FOLLOWUP_PATTERN == result.eKind)
		{
			if (!result.strPatternId.empty())
			{
				outOutput.FollowupPatternIds.push_back(result.strPatternId);
			}

			continue;
		}

		const bool lethal =
			result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::INSTANT_DEATH ||
			(result.eKind == BOSS_PATTERN_LOGIC_RESULT_KIND::MAX_HP_PERCENT_DAMAGE && result.iPercent >= 100u);

		if (nullptr != pPlayer)
		{
			Apply_PlayerResult(
				state,
				boss,
				catalog,
				pMadnessPolicy,
				serverTick,
				outDamageEvents,
				invulnerablePlayers,
				pContactCenter,
				spatialContact,
				result,
				hasDamage,
				hasAuthoredMadness,
				independentMadness,
				damagedPlayers,
				lethal,
				*pPlayer);
			continue;
		}

		/* 보스 단위의 판정 구간은 살아 있는 레이드 참가자 전체에 보상이나 벌칙을 적용한다. */
		for (auto& [playerId, player] : players)
		{
			(void)playerId;

			if (Is_Judgeable(player) || (!spatialContact && player.Is_Human() && player.iCurrentHp && lethal))
			{
				Apply_PlayerResult(
					state,
					boss,
					catalog,
					pMadnessPolicy,
					serverTick,
					outDamageEvents,
					invulnerablePlayers,
					pContactCenter,
					spatialContact,
					result,
					hasDamage,
					hasAuthoredMadness,
					independentMadness,
					damagedPlayers,
					lethal,
					player);
			}
		}
	}
}

// 호출 · CKoukuSaydonLogicRuntime::Update
LostArk::Server::KOUKUSAYDON_LOGIC_ANSWER CKoukuSaydonLogicRuntime::Judge_Roulette(
	const BOSS_PATTERN_LOGIC_WINDOW& window, const SERVER_WORLD_ENTITY& boss, const SERVER_PLAYER& player) noexcept
{
	// 판단 1. 카드 영역을 저작한 룰렛은 실제로 겹친 영역의 무늬를 쓴다. 위치 대신 임의의 기본 무늬로 플레이어 판정을 내리지 않는다.
	if (!window.CardRegions.empty())
	{
		const BOSS_LOGIC_REGION* matched = nullptr;

		for (const auto& region : window.CardRegions)
		{
			if (Contains_LogicRegion(region, boss, player))
			{
				if (nullptr != matched)
				{
					return KOUKUSAYDON_LOGIC_ANSWER::FAIL;
				}

				matched = &region;
			}
		}

		if (nullptr == matched)
		{
			return KOUKUSAYDON_LOGIC_ANSWER::TIMEOUT;
		}

		return matched->eCardSymbol == player.eMechanicCardSymbol && matched->eCardColor == player.eMechanicCardColor
				   ? KOUKUSAYDON_LOGIC_ANSWER::SUCCESS
				   : KOUKUSAYDON_LOGIC_ANSWER::FAIL;
	}

	if (window.iSectorCount == 0u || window.SectorSymbols.size() != window.iSectorCount ||
		MECHANIC_CARD_SYMBOL::NONE == player.eMechanicCardSymbol)
	{
		return KOUKUSAYDON_LOGIC_ANSWER::FAIL;
	}

	const float dx = player.fPositionX - window.fCenterX;
	const float dz = player.fPositionZ - window.fCenterZ;

	if (!std::isfinite(dx) || !std::isfinite(dz))
	{
		return KOUKUSAYDON_LOGIC_ANSWER::FAIL;
	}

	if (window.fOuterRadiusM > 0.f && dx * dx + dz * dz > window.fOuterRadiusM * window.fOuterRadiusM)
	{
		return KOUKUSAYDON_LOGIC_ANSWER::FAIL;
	}

	const float degrees = static_cast<float>(std::atan2(dx, dz) * DEGREES_PER_RADIAN);
	const float relative = Wrap360(degrees - window.fStopYawDegrees);
	const float sectorSpan = 360.f / static_cast<float>(window.iSectorCount);
	size_t sector = static_cast<size_t>(relative / sectorSpan);

	if (sector >= window.iSectorCount)
	{
		sector = window.iSectorCount - 1u;
	}

	return window.SectorSymbols[sector] == player.eMechanicCardSymbol ? KOUKUSAYDON_LOGIC_ANSWER::SUCCESS
																	  : KOUKUSAYDON_LOGIC_ANSWER::FAIL;
}

// 호출 · CKoukuSaydonLogicRuntime::Update
LostArk::Server::KOUKUSAYDON_LOGIC_ANSWER CKoukuSaydonLogicRuntime::Judge_Gaze(
	const BOSS_PATTERN_LOGIC_WINDOW& window, const SERVER_WORLD_ENTITY& boss, const SERVER_PLAYER& player) noexcept
{
	const float dx = boss.fPositionX - player.fPositionX;
	const float dz = boss.fPositionZ - player.fPositionZ;

	if (!std::isfinite(dx) || !std::isfinite(dz) || !std::isfinite(player.fYawDegrees))
	{
		return KOUKUSAYDON_LOGIC_ANSWER::FAIL;
	}

	const auto insideAnswer = window.bInsideIsFail ? KOUKUSAYDON_LOGIC_ANSWER::FAIL : KOUKUSAYDON_LOGIC_ANSWER::SUCCESS;
	const auto outsideAnswer =
		window.bInsideIsFail ? KOUKUSAYDON_LOGIC_ANSWER::SUCCESS : KOUKUSAYDON_LOGIC_ANSWER::FAIL;
	const float distanceSq = dx * dx + dz * dz;

	// 판단 1. 플레이어가 보스와 같은 위치에 서 있으면 비교할 방향 벡터가 없으므로 보스를 보는 것으로 처리한다.
	if (distanceSq < 0.01f)
	{
		return insideAnswer;
	}

	if (window.fMaxDistanceM > 0.f && distanceSq > window.fMaxDistanceM * window.fMaxDistanceM)
	{
		return outsideAnswer;
	}

	const float toBoss = static_cast<float>(std::atan2(dx, dz) * DEGREES_PER_RADIAN);
	const float difference = Wrap180(toBoss - player.fYawDegrees);

	return std::fabs(difference) <= window.fHalfAngleDegrees ? insideAnswer : outsideAnswer;
}

// 주요 호출 · CKoukuSaydonLogicRuntime::Apply_Results, CKoukuSaydonLogicRuntime::Can_EnterMarioEntry
bool CKoukuSaydonLogicRuntime::Is_Judgeable(const SERVER_PLAYER& player) noexcept
{
	return player.Is_Human() && Can_ReceiveSpatialContact(player);
}

// 주요 호출 · CKoukuSaydonLogicRuntime::Apply_Result, CKoukuSaydonLogicRuntime::Apply_Results
bool CKoukuSaydonLogicRuntime::Can_ReceiveSpatialContact(const SERVER_PLAYER& player) noexcept
{
	return 0u != player.iCurrentHp && player.isCombatReady && PLAYER_ACTION_STATE::DEAD != player.eAction &&
		   PLAYER_ACTION_STATE::FALLING != player.eAction && PLAYER_ACTION_STATE::GRABBED != player.eAction;
}

NS_END
