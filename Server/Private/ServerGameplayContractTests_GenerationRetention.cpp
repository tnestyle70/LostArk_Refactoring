#include "ServerGameplayContractTests_Runner.h"
#include "Server_Defines.h"
#include "ServerGameplayContractTests.h"
#include "GameplayCatalog.h"
#include "WorldDestructionBootstrapContractTests.h"
#include <Windows.h>
#include <process.h>
#include <cstdlib>

using namespace LostArk::Shared;

namespace ranges = std::ranges;

NS_BEGIN(LostArk::Server)

struct CServerGameplayContractRunner::CGenerationRetentionChecks final
{
	static const BOSS_PATTERN_STAGE_DEFINITION* Find_Stage(
		const auto& patterns, const string& patternId, const string& stageId)
	{
		if (nullptr == patterns)
		{
			return nullptr;
		}

		for (const BOSS_PATTERN_DEFINITION& pattern : *patterns)
		{
			if (pattern.strPatternId != patternId)
			{
				continue;
			}

			const auto stage = ranges::find(
				pattern.Stages.begin(),
				pattern.Stages.end(),
				stageId,
				&BOSS_PATTERN_STAGE_DEFINITION::strStageId);

			return stage == pattern.Stages.end() ? nullptr : &*stage;
		}

		return nullptr;
	}

	static const BOSS_PATTERN_DEFINITION* Find_Pattern(const auto& patterns, const string& patternId)
	{
		if (nullptr == patterns)
		{
			return nullptr;
		}

		const auto found =
			ranges::find(patterns->begin(), patterns->end(), patternId, &BOSS_PATTERN_DEFINITION::strPatternId);

		return patterns->end() == found ? nullptr : &*found;
	}

	static bool Has_Actions(
		const auto& trigger, const auto& kind, const auto& targetId, const auto& value, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& action = *it;

			if (action.eTrigger == trigger && action.eKind == kind && action.strTargetId == targetId &&
				action.iValue == value && 0u == action.iDurationMs)
			{
				return true;
			}
		}

		return false;
	}

	static auto Has_Action(
		const BOSS_PATTERN_STAGE_DEFINITION* stage,
		const BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
		const BOSS_PATTERN_STAGE_ACTION_KIND kind,
		const string_view targetId,
		const uint32_t value)
	{

		return nullptr != stage && CGenerationRetentionChecks::Has_Actions(
									   trigger,
									   kind,
									   targetId,
									   value,
									   stage->Actions.begin(),
									   stage->Actions.end());
	}

	static bool Has_Branches(const auto& outcome, const auto& nextActionId, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& branch = *it;

			if (branch.eOutcome == outcome && branch.strNextActionId == nextActionId)
			{
				return true;
			}
		}

		return false;
	}

	static auto Has_Branch(
		const BOSS_PATTERN_STAGE_DEFINITION* stage,
		const BOSS_PATTERN_STAGE_OUTCOME outcome,
		const string_view nextActionId)
	{

		return nullptr != stage && CGenerationRetentionChecks::Has_Branches(
									   outcome,
									   nextActionId,
									   stage->Branches.begin(),
									   stage->Branches.end());
	}

	static bool Has_Branches2(const auto& outcome, const auto& nextPatternId, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& branch = *it;

			if (branch.eOutcome == outcome && branch.strNextActionId.empty() &&
				branch.strNextPatternId == nextPatternId)
			{
				return true;
			}
		}

		return false;
	}

	static auto Has_PatternFollowup(
		const BOSS_PATTERN_STAGE_DEFINITION* stage,
		const BOSS_PATTERN_STAGE_OUTCOME outcome,
		const string_view nextPatternId)
	{

		return nullptr != stage && CGenerationRetentionChecks::Has_Branches2(
									   outcome,
									   nextPatternId,
									   stage->Branches.begin(),
									   stage->Branches.end());
	}

	static auto Has_ClosedFlag(const BOSS_PATTERN_STAGE_DEFINITION* stage, const string_view targetId)
	{
		return nullptr != stage && 2u == stage->Actions.size() &&
			   CGenerationRetentionChecks::Has_Action(
				   stage,
				   BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
				   BOSS_PATTERN_STAGE_ACTION_KIND::SET_BOSS_FLAG,
				   targetId,
				   1u) &&
			   CGenerationRetentionChecks::Has_Action(
				   stage,
				   BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT,
				   BOSS_PATTERN_STAGE_ACTION_KIND::SET_BOSS_FLAG,
				   targetId,
				   0u);
	}

	static auto Has_ForwardCounter(const BOSS_PATTERN_STAGE_DEFINITION* stage)
	{
		return CGenerationRetentionChecks::Has_ClosedFlag(stage, "boss.flag.counterable") && stage->bHasCounterProxy &&
			   BOSS_PATTERN_COUNTER_PROXY_KIND::BOSS_FORWARD_ARC == stage->eCounterProxyKind &&
			   0.f == stage->fCounterProxyForwardOffsetM && 0.f == stage->fCounterProxyRightOffsetM &&
			   0.f == stage->fCounterProxyRadiusM && 180.f == stage->fCounterProxyArcDegrees;
	}

	static auto Has_TripleSlam(
		const BOSS_PATTERN_STAGE_DEFINITION* stage, const uint32_t durationMs, const string_view nextActionId)
	{
		return nullptr != stage && BOSS_PATTERN_STAGE_KIND::ACTIVE == stage->eStageKind &&
			   durationMs == stage->iDurationMs && !stage->bHasCounterProxy && stage->Actions.empty() &&
			   BOSS_PATTERN_HIT_SHAPE::CIRCLE == stage->eHitShape &&
			   std::abs(stage->fHitOuterRadius - 12.f) < 1.0e-6f && vector<uint32_t>{900u} == stage->HitOffsetsMs &&
			   "damage.valtan.triple-counter" == stage->strDamageProfileId && 1u == stage->Branches.size() &&
			   CGenerationRetentionChecks::Has_Branch(stage, BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT, nextActionId);
	}

	static bool Has_TimedContact(
		const BOSS_PATTERN_STAGE_DEFINITION* stage,
		const size_t index,
		const string_view hitId,
		const uint32_t atMs,
		const string_view shape)
	{
		if (!stage || index >= stage->AttackContacts.size())
		{
			return false;
		}

		const auto& contact = stage->AttackContacts[index];

		return contact.strHitId == hitId && contact.strTrigger == "TIMED" && contact.iAtMs == atMs &&
			   contact.iEndMs == 0u && contact.iRepeatCount == 1u && contact.iRepeatIntervalMs == 0u &&
			   contact.strShape == shape;
	}

	static bool Check_Patterns(auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& pattern = *it;

			if (!(0u != pattern.iSourcePrimaryActionId && pattern.iSourceShapeCount <= 256u &&
				  pattern.iSourceCooldownTicks ==
					  static_cast<uint32_t>((static_cast<uint64_t>(pattern.iSourceCooldownMs) * 30u + 999u) / 1000u)))
			{
				return false;
			}
		}

		return true;
	}
};

using CGenerationRetentionChecks = CServerGameplayContractRunner::CGenerationRetentionChecks;

// 검사 호출 · CServerGameplayContractRunner::Run(ServerGameplayContractTests_Runner.cpp)
void CServerGameplayContractRunner::Run_GenerationRetention(TESTS& tests, CGameplayCatalog& catalog)
{

	{
		const VALTAN_TIMELINE_DEFINITION* timeline = catalog.Find_ValtanTimeline("ENCOUNTER_VALTAN");
		bool hasExactOrder = nullptr != timeline && timeline->strTimelineId == "VALTAN_AUDITION_TIMELINE" &&
							 timeline->Rows.size() == 52u;

		if (hasExactOrder)
		{
			for (uint32_t ordinal = 1u; ordinal <= 52u; ++ordinal)
			{
				const VALTAN_TIMELINE_ROW& row = timeline->Rows[ordinal - 1u];
				hasExactOrder = row.iOrdinal == ordinal && !row.strRowId.empty() &&
								row.iCommandId == Calculate_TestTimelineCommandId(row.strRowId) &&
								&row == catalog.Find_ValtanTimelineRow("ENCOUNTER_VALTAN", row.iCommandId) &&
								!row.PatternActions.empty();

				if (!hasExactOrder)
				{
					break;
				}
			}
		}

		tests.Require(
			hasExactOrder && 160u == timeline->Rows[0].iSectionHealthBar &&
				"valtan.timeline.160-entrance-whirlwind" == timeline->Rows[0].strRowId &&
				VALTAN_TIMELINE_ARENA_STATE::ORDINARY_WALLS_GONE == timeline->Rows[19].eArenaState &&
				VALTAN_TIMELINE_ARENA_STATE::FLOOR84_AND_30_GONE == timeline->Rows[42].eArenaState &&
				2u == timeline->Rows[28].PatternActions.size() &&
				"VALTAN_MAGIC_CHOICE" == timeline->Rows[28].PatternActions[0].strPatternId &&
				"VALTAN_RED_BLADE_WAVE" == timeline->Rows[28].PatternActions[1].strPatternId &&
				2u == timeline->Rows[2].PatternActions.size() && 1u == timeline->Rows[15].PatternActions.size() &&
				2u == timeline->Rows[31].PatternActions.size(),
			"Load the 52-row Valtan timeline with pattern-before-row bootstrap ordering");
	}
	{
		const vector<BOSS_PATTERN_DEFINITION>* patterns = catalog.Find_BossPatterns("ENCOUNTER_VALTAN");

		const BOSS_PATTERN_STAGE_DEFINITION* swing =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_SWING", "SWEEP");
		const BOSS_PATTERN_STAGE_DEFINITION* downSmash =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_DOWN_SMASH", "IMPACT");
		const BOSS_PATTERN_STAGE_DEFINITION* floorWipe =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_FLOOR_WIPE_130", "FIRST_SMASH");
		const BOSS_PATTERN_STAGE_DEFINITION* roar =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_IMPRISON_ROAR", "ROAR");
		const BOSS_PATTERN_STAGE_DEFINITION* fourSlashes =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_FOUR_SLASH", "SLASHES");
		const BOSS_PATTERN_STAGE_DEFINITION* fourSlashSpin =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_FOUR_SLASH", "SPIN");
		const BOSS_PATTERN_STAGE_DEFINITION* highJumpTakeoff =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_HIGH_JUMP", "TAKEOFF");
		const BOSS_PATTERN_STAGE_DEFINITION* highJumpAirborne =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_HIGH_JUMP", "AIRBORNE");
		const BOSS_PATTERN_STAGE_DEFINITION* highJumpLand =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_HIGH_JUMP", "LAND");
		const BOSS_PATTERN_STAGE_DEFINITION* highJumpRecovery =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_HIGH_JUMP", "RECOVERY");
		const BOSS_COMBAT_OBJECT_DEFINITION* highJumpTargetAxe =
			catalog.Find_BossCombatObject("combatobject.valtan.high-jump.target-axe");
		const BOSS_PATTERN_STAGE_DEFINITION* groundRoarStep =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_GROUND_ROAR", "STEP_01");
		const BOSS_COMBAT_OBJECT_DEFINITION* groundRoarRock =
			catalog.Find_BossCombatObject("combatobject.valtan.ground-roar.rock");
		const BOSS_PATTERN_STAGE_DEFINITION* strugglingFourDirection =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_STRUGGLING", "STEP_04");
		const BOSS_PATTERN_STAGE_DEFINITION* strugglingRockStep =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_STRUGGLING", "STEP_08");
		const BOSS_PATTERN_STAGE_DEFINITION* partBreakStage =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_PART_BREAK", "PART_BREAK");
		const BOSS_PATTERN_STAGE_DEFINITION* partBreakRecovery =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_PART_BREAK", "PART_BREAK_RECOVERY");
		const BOSS_COMBAT_OBJECT_DEFINITION* partBreakRock =
			catalog.Find_BossCombatObject("combatobject.valtan.part-break.rock");

		const BOSS_PATTERN_DEFINITION* swingPattern =
			CGenerationRetentionChecks::Find_Pattern(patterns, "VALTAN_SWING");
		const BOSS_PATTERN_DEFINITION* fourSlashPattern =
			CGenerationRetentionChecks::Find_Pattern(patterns, "VALTAN_FOUR_SLASH");
		const BOSS_PATTERN_DEFINITION* highJumpPattern =
			CGenerationRetentionChecks::Find_Pattern(patterns, "VALTAN_HIGH_JUMP");
		const BOSS_PATTERN_DEFINITION* arenaBreakPattern =
			CGenerationRetentionChecks::Find_Pattern(patterns, "VALTAN_ARENA_BREAK_109");
		const BOSS_PATTERN_DEFINITION* entranceCinematic =
			CGenerationRetentionChecks::Find_Pattern(patterns, "VALTAN_ENTRANCE_CINEMATIC");
		const BOSS_PATTERN_STAGE_DEFINITION* entranceEstablish =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_ENTRANCE_CINEMATIC", "ESTABLISH");
		const BOSS_PATTERN_STAGE_DEFINITION* entranceArenaReveal =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_ENTRANCE_CINEMATIC", "ARENA_REVEAL");
		const BOSS_PATTERN_STAGE_DEFINITION* entranceHeroHandoff =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_ENTRANCE_CINEMATIC", "HERO_HANDOFF");

		size_t valtanLivePatternCount = 0u;
		size_t valtanStageCount = 0u;
		size_t valtanStageActionCount = 0u;
		size_t valtanStageVolleyActionCount = 0u;
		size_t valtanRuntimeBranchCount = 0u;
		size_t valtanMotionCount = 0u;

		if (nullptr != patterns)
		{
			for (const BOSS_PATTERN_DEFINITION& pattern : *patterns)
			{
				if (BOSS_PATTERN_SELECTION::TEST_ONLY == pattern.eSelection)
				{
					continue;
				}

				++valtanLivePatternCount;
				valtanStageCount += pattern.Stages.size();

				for (const BOSS_PATTERN_STAGE_DEFINITION& stage : pattern.Stages)
				{
					valtanStageActionCount += stage.Actions.size();

					valtanStageVolleyActionCount += static_cast<size_t>(std::ranges::count(
						stage.Actions,
						BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY,
						&BOSS_PATTERN_STAGE_ACTION::eKind));
					valtanRuntimeBranchCount += stage.Branches.size();

					if (BOSS_PATTERN_STAGE_MOTION_KIND::NONE != stage.Motion.eKind)
					{
						++valtanMotionCount;
					}
				}
			}
		}

		const BOSS_PATTERN_STAGE_DEFINITION* parryStance =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_PARRY", "STANCE");
		const BOSS_PATTERN_STAGE_DEFINITION* parrySlash =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_PARRY", "COUNTER_SLASH");
		const BOSS_PATTERN_STAGE_DEFINITION* parryNormal =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_PARRY", "NORMAL_SLASH");
		const BOSS_PATTERN_DEFINITION* triplePattern =
			CGenerationRetentionChecks::Find_Pattern(patterns, "VALTAN_TRIPLE_COUNTER");
		const BOSS_PATTERN_STAGE_DEFINITION* tripleSetup =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_TRIPLE_COUNTER", "SETUP");
		const BOSS_PATTERN_STAGE_DEFINITION* tripleFirst =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_TRIPLE_COUNTER", "COUNTER_1");
		const BOSS_PATTERN_STAGE_DEFINITION* tripleFirstFail =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_TRIPLE_COUNTER", "FAIL_1");
		const BOSS_PATTERN_STAGE_DEFINITION* tripleSecond =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_TRIPLE_COUNTER", "COUNTER_2");
		const BOSS_PATTERN_STAGE_DEFINITION* tripleSecondFail =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_TRIPLE_COUNTER", "FAIL_2");
		const BOSS_PATTERN_STAGE_DEFINITION* tripleThird =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_TRIPLE_COUNTER", "COUNTER_3");
		const BOSS_PATTERN_STAGE_DEFINITION* tripleThirdFail =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_TRIPLE_COUNTER", "FAIL_3");
		const BOSS_PATTERN_STAGE_DEFINITION* armorCharge =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_ARMOR_BREAK_OPENING", "WALL_CHARGE");
		const BOSS_PATTERN_STAGE_DEFINITION* armorGroggy =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_ARMOR_BREAK_OPENING", "GROGGY");
		const BOSS_PATTERN_STAGE_DEFINITION* orbShield =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_MAGIC_ORB_STAGGER_76", "SHIELD");
		const BOSS_PATTERN_STAGE_DEFINITION* orbWindow =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_MAGIC_ORB_STAGGER_76", "STAGGER_WINDOW");
		const BOSS_PATTERN_STAGE_DEFINITION* orbGroggy =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_MAGIC_ORB_STAGGER_76", "GROGGY");
		const BOSS_PATTERN_STAGE_DEFINITION* orbWipe =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_MAGIC_ORB_STAGGER_76", "WIPE");
		const BOSS_PATTERN_STAGE_DEFINITION* centerCounter =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_CENTER_GRAB_COUNTER_64", "COUNTER_WINDOW");
		const BOSS_PATTERN_STAGE_DEFINITION* counterSlam =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_COUNTER", "STEP_03");
		const BOSS_PATTERN_STAGE_DEFINITION* counterWindow =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_COUNTER", "STEP_02");
		const BOSS_PATTERN_DEFINITION* retiredCounterGroggyPattern =
			CGenerationRetentionChecks::Find_Pattern(patterns, "VALTAN_COUNTER_GROGGY");
		const BOSS_PATTERN_DEFINITION* sharedGroggyPattern =
			CGenerationRetentionChecks::Find_Pattern(patterns, "VALTAN_GROGGY_FOLLOWUP");
		const BOSS_PATTERN_STAGE_DEFINITION* sharedGroggy =
			CGenerationRetentionChecks::Find_Stage(patterns, "VALTAN_GROGGY_FOLLOWUP", "GROGGY");

		const bool entranceCameraGateExact =
			nullptr != entranceCinematic && BOSS_PATTERN_SELECTION::NORMAL == entranceCinematic->eSelection &&
			entranceCinematic->bInvulnerableWhileRunning &&
			BOSS_PATTERN_TARGET_POLICY::NONE == entranceCinematic->eTargetPolicy &&
			BOSS_PATTERN_AIM_POLICY::NONE == entranceCinematic->eAimPolicy && 3u == entranceCinematic->Stages.size() &&
			nullptr != entranceEstablish && 8600u == entranceEstablish->iDurationMs &&
			BOSS_PATTERN_HIT_SHAPE::NONE == entranceEstablish->eHitShape && entranceEstablish->Actions.empty() &&
			CGenerationRetentionChecks::Has_Branch(
				entranceEstablish,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.cinematic.entrance.arena-reveal") &&
			nullptr != entranceArenaReveal && 5800u == entranceArenaReveal->iDurationMs &&
			BOSS_PATTERN_HIT_SHAPE::NONE == entranceArenaReveal->eHitShape && entranceArenaReveal->Actions.empty() &&
			CGenerationRetentionChecks::Has_Branch(
				entranceArenaReveal,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.cinematic.entrance.hero-handoff") &&
			nullptr != entranceHeroHandoff && 10308u == entranceHeroHandoff->iDurationMs &&
			BOSS_PATTERN_HIT_SHAPE::NONE == entranceHeroHandoff->eHitShape && entranceHeroHandoff->Actions.empty() &&
			CGenerationRetentionChecks::Has_Branch(entranceHeroHandoff, BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT, "");

		tests.Require(entranceCameraGateExact, "Load the exact invulnerable 24.708-second Valtan entrance camera gate");

		// Retail.balanceprofile.json publishes the authored stagger windows at x400.
		const bool reactiveTopologyExact =
			nullptr != patterns && nullptr != parryStance && 2u == parryStance->Actions.size() &&
			2u == parryStance->Branches.size() &&
			CGenerationRetentionChecks::Has_Action(
				parryStance,
				BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
				BOSS_PATTERN_STAGE_ACTION_KIND::SET_STAGGER_GAUGE,
				"boss.gauge.stagger",
				12000u) &&
			CGenerationRetentionChecks::Has_Action(
				parryStance,
				BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT,
				BOSS_PATTERN_STAGE_ACTION_KIND::SET_STAGGER_GAUGE,
				"boss.gauge.stagger",
				0u) &&
			CGenerationRetentionChecks::Has_Branch(
				parryStance,
				BOSS_PATTERN_STAGE_OUTCOME::STAGGER_BROKEN,
				"valtan.reactive.parry.slash") &&
			CGenerationRetentionChecks::Has_Branch(
				parryStance,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.reactive.parry.normal-slash") &&
			nullptr != parrySlash && 1u == parrySlash->Branches.size() &&
			CGenerationRetentionChecks::Has_Branch(
				parrySlash,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.reactive.parry.recovery") &&
			nullptr != parryNormal && 1u == parryNormal->Branches.size() &&
			CGenerationRetentionChecks::Has_Branch(
				parryNormal,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.reactive.parry.recovery") &&
			nullptr != triplePattern && 7u == triplePattern->Stages.size() && nullptr != tripleSetup &&
			BOSS_PATTERN_STAGE_KIND::WINDUP == tripleSetup->eStageKind && 2000u == tripleSetup->iDurationMs &&
			BOSS_PATTERN_HIT_SHAPE::NONE == tripleSetup->eHitShape && !tripleSetup->bHasCounterProxy &&
			tripleSetup->Actions.empty() && 1u == tripleSetup->Branches.size() &&
			CGenerationRetentionChecks::Has_Branch(
				tripleSetup,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.reactive.triple-counter.first") &&
			CGenerationRetentionChecks::Has_ForwardCounter(tripleFirst) &&
			BOSS_PATTERN_STAGE_KIND::WINDUP == tripleFirst->eStageKind && 1800u == tripleFirst->iDurationMs &&
			2u == tripleFirst->Branches.size() &&
			CGenerationRetentionChecks::Has_PatternFollowup(
				tripleFirst,
				BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT,
				"VALTAN_GROGGY_FOLLOWUP") &&
			CGenerationRetentionChecks::Has_Branch(
				tripleFirst,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.reactive.triple-counter.first-fail") &&
			CGenerationRetentionChecks::Has_TripleSlam(
				tripleFirstFail,
				1667u,
				"valtan.reactive.triple-counter.second") &&
			CGenerationRetentionChecks::Has_ForwardCounter(tripleSecond) &&
			BOSS_PATTERN_STAGE_KIND::WINDUP == tripleSecond->eStageKind && 1800u == tripleSecond->iDurationMs &&
			2u == tripleSecond->Branches.size() &&
			CGenerationRetentionChecks::Has_PatternFollowup(
				tripleSecond,
				BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT,
				"VALTAN_GROGGY_FOLLOWUP") &&
			CGenerationRetentionChecks::Has_Branch(
				tripleSecond,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.reactive.triple-counter.second-fail") &&
			CGenerationRetentionChecks::Has_TripleSlam(
				tripleSecondFail,
				1667u,
				"valtan.reactive.triple-counter.third") &&
			CGenerationRetentionChecks::Has_ForwardCounter(tripleThird) &&
			BOSS_PATTERN_STAGE_KIND::WINDUP == tripleThird->eStageKind && 1800u == tripleThird->iDurationMs &&
			2u == tripleThird->Branches.size() &&
			CGenerationRetentionChecks::Has_PatternFollowup(
				tripleThird,
				BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT,
				"VALTAN_GROGGY_FOLLOWUP") &&
			CGenerationRetentionChecks::Has_Branch(
				tripleThird,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.reactive.triple-counter.third-fail") &&
			CGenerationRetentionChecks::Has_TripleSlam(tripleThirdFail, 1704u, "") && nullptr != armorCharge &&
			BOSS_PATTERN_STAGE_MOTION_KIND::FORWARD == armorCharge->Motion.eKind &&
			std::abs(armorCharge->Motion.fDistance - 20.f) < 1.0e-6f && 2u == armorCharge->Branches.size() &&
			CGenerationRetentionChecks::Has_Branch(
				armorCharge,
				BOSS_PATTERN_STAGE_OUTCOME::WALL_CONTACT,
				"valtan.mechanic.armor-break-opening.groggy") &&
			CGenerationRetentionChecks::Has_Branch(armorCharge, BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT, "") &&
			CGenerationRetentionChecks::Has_ClosedFlag(armorGroggy, "boss.flag.groggy") &&
			2u == armorGroggy->Branches.size() &&
			CGenerationRetentionChecks::Has_Branch(
				armorGroggy,
				BOSS_PATTERN_STAGE_OUTCOME::PART_DESTROYED,
				"valtan.mechanic.armor-break-opening.recovery") &&
			CGenerationRetentionChecks::Has_Branch(
				armorGroggy,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.mechanic.armor-break-opening.recovery") &&
			nullptr != orbShield && 2u == orbShield->Actions.size() &&
			CGenerationRetentionChecks::Has_Action(
				orbShield,
				BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
				BOSS_PATTERN_STAGE_ACTION_KIND::SET_BOSS_FLAG,
				"boss.flag.invulnerable",
				1u) &&
			CGenerationRetentionChecks::Has_Action(
				orbShield,
				BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
				BOSS_PATTERN_STAGE_ACTION_KIND::SET_SHIELD,
				"boss.gauge.shield",
				6000u) &&
			nullptr != orbWindow && 4u == orbWindow->Actions.size() && 2u == orbWindow->Branches.size() &&
			CGenerationRetentionChecks::Has_Action(
				orbWindow,
				BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER,
				BOSS_PATTERN_STAGE_ACTION_KIND::SET_STAGGER_GAUGE,
				"boss.gauge.stagger",
				40000u) &&
			CGenerationRetentionChecks::Has_Action(
				orbWindow,
				BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT,
				BOSS_PATTERN_STAGE_ACTION_KIND::SET_STAGGER_GAUGE,
				"boss.gauge.stagger",
				0u) &&
			CGenerationRetentionChecks::Has_Action(
				orbWindow,
				BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT,
				BOSS_PATTERN_STAGE_ACTION_KIND::SET_SHIELD,
				"boss.gauge.shield",
				0u) &&
			CGenerationRetentionChecks::Has_Action(
				orbWindow,
				BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT,
				BOSS_PATTERN_STAGE_ACTION_KIND::SET_BOSS_FLAG,
				"boss.flag.invulnerable",
				0u) &&
			CGenerationRetentionChecks::Has_Branch(
				orbWindow,
				BOSS_PATTERN_STAGE_OUTCOME::STAGGER_BROKEN,
				"valtan.mechanic.magic-orb-stagger-76.groggy") &&
			CGenerationRetentionChecks::Has_Branch(
				orbWindow,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.mechanic.magic-orb-stagger-76.wipe") &&
			CGenerationRetentionChecks::Has_ClosedFlag(orbGroggy, "boss.flag.groggy") &&
			1u == orbGroggy->Branches.size() &&
			CGenerationRetentionChecks::Has_Branch(
				orbGroggy,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.mechanic.magic-orb-stagger-76.recovery") &&
			nullptr != orbWipe && 1u == orbWipe->Branches.size() &&
			CGenerationRetentionChecks::Has_Branch(
				orbWipe,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.mechanic.magic-orb-stagger-76.recovery") &&
			CGenerationRetentionChecks::Has_ClosedFlag(centerCounter, "boss.flag.counterable") &&
			2u == centerCounter->Branches.size() &&
			CGenerationRetentionChecks::Has_Branch(
				centerCounter,
				BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT,
				"valtan.mechanic.center-grab-counter-64.recovery") &&
			CGenerationRetentionChecks::Has_Branch(
				centerCounter,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.mechanic.center-grab-counter-64.failed-charge") &&
			nullptr != counterSlam && 1667u == counterSlam->iDurationMs &&
			BOSS_PATTERN_HIT_SHAPE::CIRCLE == counterSlam->eHitShape &&
			std::abs(counterSlam->fHitOuterRadius - 12.f) < 1.0e-6f &&
			vector<uint32_t>{900u} == counterSlam->HitOffsetsMs && 1u == counterSlam->Branches.size() &&
			CGenerationRetentionChecks::Has_Branch(counterSlam, BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT, "") &&
			nullptr != counterWindow && BOSS_PATTERN_STAGE_KIND::WINDUP == counterWindow->eStageKind &&
			1800u == counterWindow->iDurationMs &&
			CGenerationRetentionChecks::Has_ClosedFlag(counterWindow, "boss.flag.counterable") &&
			2u == counterWindow->Branches.size() &&
			CGenerationRetentionChecks::Has_PatternFollowup(
				counterWindow,
				BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT,
				"VALTAN_GROGGY_FOLLOWUP") &&
			CGenerationRetentionChecks::Has_Branch(
				counterWindow,
				BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
				"valtan.sequence.counter.step-03") &&
			nullptr == retiredCounterGroggyPattern && nullptr != sharedGroggyPattern && nullptr != sharedGroggy &&
			BOSS_PATTERN_SELECTION::TEST_ONLY == sharedGroggyPattern->eSelection &&
			BOSS_PATTERN_TARGET_POLICY::NONE == sharedGroggyPattern->eTargetPolicy &&
			BOSS_PATTERN_AIM_POLICY::NONE == sharedGroggyPattern->eAimPolicy &&
			CGenerationRetentionChecks::Has_ClosedFlag(sharedGroggy, "boss.flag.groggy");

		tests.Require(
			reactiveTopologyExact,
			"Load the named reactive Valtan actions, branches, motions, and terminal counter slam without constraining unrelated Pattern totals");

		if (!reactiveTopologyExact)
		{
			std::cout << "[STATUS] Valtan topology counts: patterns=" << valtanLivePatternCount
					  << ", stages=" << valtanStageCount << ", actions=" << valtanStageActionCount
					  << ", volleys=" << valtanStageVolleyActionCount << ", branches=" << valtanRuntimeBranchCount
					  << ", motions=" << valtanMotionCount << '\n';
		}

		tests.Require(
			nullptr != fourSlashes && 3u == fourSlashes->iHitCount && 0u == fourSlashes->iHitDelayMs &&
				0u == fourSlashes->iHitIntervalMs &&
				vector<uint32_t>{1667u, 2221u, 3008u} == fourSlashes->HitOffsetsMs && nullptr != fourSlashSpin &&
				3u == fourSlashSpin->iHitCount && 0u == fourSlashSpin->iHitDelayMs &&
				0u == fourSlashSpin->iHitIntervalMs &&
				vector<uint32_t>{600u, 1640u, 3000u} == fourSlashSpin->HitOffsetsMs &&
				3u == fourSlashes->AttackContacts.size() && 3u == fourSlashSpin->AttackContacts.size() &&
				CGenerationRetentionChecks::Has_TimedContact(
					fourSlashes,
					0u,
					"hit.valtan.four-slash.slash-1",
					1667u,
					"CONE") &&
				CGenerationRetentionChecks::Has_TimedContact(
					fourSlashes,
					1u,
					"hit.valtan.four-slash.slash-2",
					2221u,
					"CONE") &&
				CGenerationRetentionChecks::Has_TimedContact(
					fourSlashes,
					2u,
					"hit.valtan.four-slash.slash-3",
					3008u,
					"CONE") &&
				CGenerationRetentionChecks::Has_TimedContact(
					fourSlashSpin,
					0u,
					"hit.valtan.four-slash.spin-contact",
					600u,
					"CONE") &&
				CGenerationRetentionChecks::Has_TimedContact(
					fourSlashSpin,
					1u,
					"hit.valtan.four-slash.slash-4",
					1640u,
					"CONE") &&
				CGenerationRetentionChecks::Has_TimedContact(
					fourSlashSpin,
					2u,
					"hit.valtan.four-slash.donut-explosion",
					3000u,
					"RING") &&
				std::abs(fourSlashSpin->AttackContacts[2].fRadiusM - 10.8) < 0.0001 &&
				std::abs(fourSlashSpin->AttackContacts[2].fInnerRadiusM - 4.8) < 0.0001 && fourSlashes->bWallContact &&
				fourSlashSpin->bWallContact,
			"Compile the rejoined four-slash explicit Server hit schedule exactly");

		const bool hasExactHighJumpVolley =
			nullptr != highJumpAirborne && 1u == highJumpAirborne->Actions.size() &&
			BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == highJumpAirborne->Actions.front().eTrigger &&
			BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY == highJumpAirborne->Actions.front().eKind &&
			"combatobject.valtan.high-jump.target-axe" == highJumpAirborne->Actions.front().strTargetId &&
			1u == highJumpAirborne->Actions.front().iValue && 0u == highJumpAirborne->Actions.front().iDurationMs &&
			BOSS_COMBAT_OBJECT_VOLLEY_POLICY::PER_ALIVE_PLAYER == highJumpAirborne->Actions.front().Volley.ePolicy &&
			1u == highJumpAirborne->Actions.front().Volley.iCountPerResolvedTarget &&
			BOSS_COMBAT_OBJECT_LAYOUT_KIND::SINGLE == highJumpAirborne->Actions.front().Volley.eLayout &&
			0.f == highJumpAirborne->Actions.front().Volley.fRadiusM &&
			0.f == highJumpAirborne->Actions.front().Volley.fStartAngleDegrees &&
			0.f == highJumpAirborne->Actions.front().Volley.fAngleStepDegrees &&
			!highJumpAirborne->Actions.front().Volley.bAllowOverlap &&
			/* Restored 2026-09-03: three waves 1333 ms apart, one tracking axe per
			   alive raider plus four arena-random axes around the boss spawn. */
			36u == highJumpAirborne->Actions.front().Volley.iMaximumTotalObjects &&
			3u == highJumpAirborne->Actions.front().Volley.iSpawnCount &&
			0u == highJumpAirborne->Actions.front().Volley.iFirstSpawnOffsetMs &&
			1333u == highJumpAirborne->Actions.front().Volley.iSpawnIntervalMs &&
			4u == highJumpAirborne->Actions.front().Volley.iArenaRandomCount &&
			14.f == highJumpAirborne->Actions.front().Volley.fArenaRandomRadiusM &&
			1.f == highJumpAirborne->Actions.front().Volley.fArenaHeightToleranceM &&
			BOSS_COMBAT_OBJECT_ARENA_ANCHOR_POLICY::BOSS_SPAWN_POSITION ==
				highJumpAirborne->Actions.front().Volley.eArenaAnchorPolicy;

		tests.Require(
			nullptr != highJumpTakeoff && 1933u == highJumpTakeoff->iDurationMs && nullptr != highJumpAirborne &&
				8000u == highJumpAirborne->iDurationMs && hasExactHighJumpVolley && nullptr != highJumpLand &&
				3200u == highJumpLand->iDurationMs && nullptr != highJumpRecovery &&
				400u == highJumpRecovery->iDurationMs && nullptr != highJumpTargetAxe &&
				highJumpAirborne->iDurationMs == highJumpTargetAxe->iLifeMs &&
				BOSS_COMBAT_OBJECT_ORIGIN_POLICY::LOCKED_TARGET_PER_ALIVE_PLAYER == highJumpTargetAxe->eOriginPolicy &&
				1u == highJumpTargetAxe->Hits.size() &&
				BOSS_COMBAT_OBJECT_HIT_TRIGGER::TIMED == highJumpTargetAxe->Hits.front().eTrigger &&
				1200u == highJumpTargetAxe->Hits.front().iAtMs && 1u == highJumpTargetAxe->Hits.front().iRepeatCount,
			"Derive each target-axe Product lifetime from the 8-second AIRBORNE clock, keep its timed contact object-local at +1.2 seconds, and leave LAND at 3.2 seconds");

		const bool hasExactGroundRoarCardinalRocks =
			nullptr != groundRoarStep && BOSS_PATTERN_HIT_SHAPE::CIRCLE == groundRoarStep->eHitShape &&
			std::abs(groundRoarStep->fHitOuterRadius - 12.f) < 0.0001f &&
			vector<uint32_t>{600u, 1300u, 2700u} == groundRoarStep->HitOffsetsMs &&
			"damage.valtan.ledge-roar" == groundRoarStep->strDamageProfileId && 1u == groundRoarStep->Actions.size() &&
			BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == groundRoarStep->Actions.front().eTrigger &&
			BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY == groundRoarStep->Actions.front().eKind &&
			"combatobject.valtan.ground-roar.rock" == groundRoarStep->Actions.front().strTargetId &&
			4u == groundRoarStep->Actions.front().iValue && 0u == groundRoarStep->Actions.front().iDurationMs &&
			BOSS_COMBAT_OBJECT_VOLLEY_POLICY::BOSS_RELATIVE == groundRoarStep->Actions.front().Volley.ePolicy &&
			4u == groundRoarStep->Actions.front().Volley.iCountPerResolvedTarget &&
			BOSS_COMBAT_OBJECT_LAYOUT_KIND::RADIAL == groundRoarStep->Actions.front().Volley.eLayout &&
			std::abs(groundRoarStep->Actions.front().Volley.fRadiusM - 6.3639610307f) < 1.0e-6f &&
			45.f == groundRoarStep->Actions.front().Volley.fStartAngleDegrees &&
			90.f == groundRoarStep->Actions.front().Volley.fAngleStepDegrees &&
			!groundRoarStep->Actions.front().Volley.bAllowOverlap &&
			4u == groundRoarStep->Actions.front().Volley.iMaximumTotalObjects &&
			1u == groundRoarStep->Actions.front().Volley.iSpawnCount &&
			0u == groundRoarStep->Actions.front().Volley.iFirstSpawnOffsetMs &&
			0u == groundRoarStep->Actions.front().Volley.iSpawnIntervalMs &&
			0u == groundRoarStep->Actions.front().Volley.iArenaRandomCount &&
			0.f == groundRoarStep->Actions.front().Volley.fArenaRandomRadiusM &&
			0.f == groundRoarStep->Actions.front().Volley.fArenaHeightToleranceM &&
			BOSS_COMBAT_OBJECT_ARENA_ANCHOR_POLICY::NONE == groundRoarStep->Actions.front().Volley.eArenaAnchorPolicy &&
			nullptr != groundRoarRock && "VALTAN_GROUND_ROAR" == groundRoarRock->strOwnerPatternId &&
			"valtan.sequence.sequence.400440.0.step-01" == groundRoarRock->strOwnerStageActionId &&
			"combatobject.visual.valtan.ground-roar.rock.v1" == groundRoarRock->strClientVisualId &&
			BOSS_COMBAT_OBJECT_KIND::FIXED_AREA == groundRoarRock->eKind &&
			BOSS_COMBAT_OBJECT_ORIGIN_POLICY::BOSS_POSITION == groundRoarRock->eOriginPolicy &&
			BOSS_COMBAT_OBJECT_DIRECTION_POLICY::NONE == groundRoarRock->eDirectionPolicy &&
			6200u == groundRoarRock->iLifeMs && std::abs(groundRoarRock->fCoverRadiusM - 1.5f) < 0.0001f &&
			1u == groundRoarRock->Hits.size() && groundRoarRock->PresentationPulses.empty() &&
			"hit.valtan.ground-roar.rock.explode" == groundRoarRock->Hits.front().strHitId &&
			BOSS_COMBAT_OBJECT_HIT_TRIGGER::TIMED == groundRoarRock->Hits.front().eTrigger &&
			5000u == groundRoarRock->Hits.front().iAtMs && 1u == groundRoarRock->Hits.front().iRepeatCount &&
			BOSS_PATTERN_HIT_SHAPE::CIRCLE == groundRoarRock->Hits.front().eHitShape &&
			std::abs(groundRoarRock->Hits.front().fHitOuterRadius - 3.f) < 0.0001f &&
			"damage.valtan.stomp" == groundRoarRock->Hits.front().strDamageProfileId;

		tests.Require(
			hasExactGroundRoarCardinalRocks && nullptr != entranceEstablish && entranceEstablish->Actions.empty(),
			"Own the exact stomp/roar hit track and one four-root diagonal damaging rock volley in GROUND_ROAR STEP_01, and never place it in the entrance cinematic");
		bool hasExactStrugglingFourDirection =
			nullptr != strugglingFourDirection && BOSS_PATTERN_HIT_SHAPE::CONE == strugglingFourDirection->eHitShape &&
			vector<uint32_t>{1200u, 2200u, 3200u, 4200u} == strugglingFourDirection->HitOffsetsMs &&
			4u == strugglingFourDirection->AttackContacts.size() && strugglingFourDirection->Actions.empty() &&
			strugglingFourDirection->bTrackPatternTarget && strugglingFourDirection->bHasAimEnd &&
			0u == strugglingFourDirection->iAimEndMs;
		const array<double, 4> fourDirectionYaws{0., 180., 270., 90.};

		for (size_t index = 0u; index < fourDirectionYaws.size() && hasExactStrugglingFourDirection; ++index)
		{
			const auto& contact = strugglingFourDirection->AttackContacts[index];
			hasExactStrugglingFourDirection = CGenerationRetentionChecks::Has_TimedContact(
												  strugglingFourDirection,
												  index,
												  "hit.valtan.struggling.four-direction-" + std::to_string(index + 1u),
												  1200u + static_cast<uint32_t>(index) * 1000u,
												  "CONE") &&
											  contact.fYawOffsetDegrees == fourDirectionYaws[index] &&
											  contact.fLengthM == 10. && contact.fAngleDegrees == 80. &&
											  contact.strDamageKind == "PROFILE" &&
											  contact.strDamageProfileId == "damage.valtan.stomp";
		}

		const bool hasExactStrugglingRockAndImpactTrack =
			nullptr != strugglingRockStep && BOSS_PATTERN_HIT_SHAPE::CIRCLE == strugglingRockStep->eHitShape &&
			std::abs(strugglingRockStep->fHitOuterRadius - 8.f) < 0.0001f &&
			vector<uint32_t>{1200u} == strugglingRockStep->HitOffsetsMs &&
			"damage.valtan.stomp" == strugglingRockStep->strDamageProfileId && 1u == strugglingRockStep->iHitCount &&
			1400u == strugglingRockStep->iDurationMs && 1u == strugglingRockStep->Actions.size() &&
			BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == strugglingRockStep->Actions.front().eTrigger &&
			BOSS_PATTERN_STAGE_ACTION_KIND::SPAWN_COMBAT_OBJECT_VOLLEY == strugglingRockStep->Actions.front().eKind &&
			"combatobject.valtan.struggling.rock-pillar" == strugglingRockStep->Actions.front().strTargetId &&
			BOSS_COMBAT_OBJECT_VOLLEY_POLICY::ARENA_CENTER == strugglingRockStep->Actions.front().Volley.ePolicy &&
			BOSS_COMBAT_OBJECT_LAYOUT_KIND::RADIAL == strugglingRockStep->Actions.front().Volley.eLayout &&
			4u == strugglingRockStep->Actions.front().Volley.iCountPerResolvedTarget &&
			4u == strugglingRockStep->Actions.front().Volley.iMaximumTotalObjects &&
			1u == strugglingRockStep->Actions.front().Volley.iSpawnCount &&
			1200u == strugglingRockStep->Actions.front().Volley.iFirstSpawnOffsetMs &&
			0u == strugglingRockStep->Actions.front().Volley.iSpawnIntervalMs &&
			std::abs(strugglingRockStep->Actions.front().Volley.fRadiusM - 5.8639610307f) < 0.0001f &&
			45.f == strugglingRockStep->Actions.front().Volley.fStartAngleDegrees &&
			90.f == strugglingRockStep->Actions.front().Volley.fAngleStepDegrees &&
			!strugglingRockStep->Actions.front().Volley.bAllowOverlap;

		tests.Require(
			hasExactStrugglingFourDirection && hasExactStrugglingRockAndImpactTrack,
			"Keep STRUGGLING STEP_04 fixed four-direction contacts separate from the STEP_08 impact and delayed arena-centred rock volley");

		const bool hasPartBreakRecoveryWithoutRocks =
			nullptr != partBreakStage && 1800u == partBreakStage->iDurationMs && partBreakStage->Actions.empty() &&
			nullptr != partBreakRecovery && BOSS_PATTERN_STAGE_KIND::RECOVERY == partBreakRecovery->eStageKind &&
			5183u == partBreakRecovery->iDurationMs && partBreakRecovery->Actions.empty() && nullptr == partBreakRock;

		tests.Require(
			hasPartBreakRecoveryWithoutRocks,
			"Keep Part Break's 1800ms reaction and 5183ms recovery without spawn actions or an orphan damaging rock definition");
		// 네 번 베기의 원본 액션들은 하나의 재사용 대기시간을 공유한다.
		// 별도 패턴까지 함께 묶이는 오류를 찾으려고 다른 출처의 대기시간도 대조한다.
		tests.Require(
			nullptr != fourSlashPattern && nullptr != swingPattern &&
				420609u == fourSlashPattern->iSourcePrimaryActionId &&
				fourSlashPattern->iSourcePrimaryActionId != swingPattern->iSourcePrimaryActionId,
			"Compile one four-slash source-action cooldown family and keep other sources independent");
		tests.Require(
			nullptr != highJumpPattern && 2u == highJumpPattern->Motion.iTravelStageIndex &&
				nullptr != arenaBreakPattern && 1u == arenaBreakPattern->Motion.iTravelStageIndex,
			"Compile the authored high-jump LAND descent and arena-break DROP descent stage indices");

		const bool everyPatternHasSourceTiming =
			nullptr != patterns && CGenerationRetentionChecks::Check_Patterns(patterns->begin(), patterns->end());

		tests.Require(
			nullptr != swing && swing->bWallContact && BOSS_PATTERN_HIT_SHAPE::CONE == swing->eHitShape &&
				nullptr != downSmash && downSmash->bWallContact &&
				BOSS_PATTERN_HIT_SHAPE::CROSS == downSmash->eHitShape && downSmash->fHitLength >= 9.9f &&
				downSmash->fHitHalfWidth >= 1.7f && nullptr != roar && !roar->bWallContact,
			"Compile the down-smash and other allowlisted physical axe stages as wall contacts");
		// 130줄 바닥 파괴의 방향 수를 서버에 들어온 패턴에서 센다.
		// 표시용 이펙트가 여섯 개여도 서버의 여섯 방향 판정이 빠졌다면 통과할 수 없다.
		tests.Require(
			nullptr != floorWipe && !floorWipe->bWallContact &&
				BOSS_PATTERN_HIT_SHAPE::SIX_DIRECTIONS == floorWipe->eHitShape && floorWipe->fHitLength >= 13.9f &&
				floorWipe->fHitHalfWidth >= 2.1f,
			"Compile the 130 floor wipe as six Server-authoritative directions");
		tests.Require(
			everyPatternHasSourceTiming && nullptr != swingPattern && 420601u == swingPattern->iSourcePrimaryActionId &&
				12u == swingPattern->iSourceShapeCount && 5000u == swingPattern->iSourceCooldownMs &&
				150u == swingPattern->iSourceCooldownTicks && 350u == swingPattern->iSourceRangeUnits &&
				300u == swingPattern->iSourceApproachUnits && 180u == swingPattern->iSourceTurnDegrees &&
				nullptr != arenaBreakPattern && 420629u == arenaBreakPattern->iSourcePrimaryActionId &&
				0u == arenaBreakPattern->iSourceCooldownTicks && 10000u == arenaBreakPattern->iSourceRangeUnits,
			"Compile all Valtan entry-action timing records from Valtan.skilltiming");
		uint32_t damagingStageCount = 0u;
		uint32_t authoredHitPulseCount = 0u;
		bool everyDamagingStageResolves = nullptr != patterns;

		if (nullptr != patterns)
		{
			for (const BOSS_PATTERN_DEFINITION& pattern : *patterns)
			{
				for (const BOSS_PATTERN_STAGE_DEFINITION& stage : pattern.Stages)
				{
					if (BOSS_PATTERN_HIT_SHAPE::NONE == stage.eHitShape)
					{
						continue;
					}

					++damagingStageCount;

					const bool pulseSchedule =
						BOSS_PATTERN_HIT_ACTIVATION_KIND::PULSE_SCHEDULE == stage.eHitActivationKind &&
						0u != stage.iHitCount;
					const bool activeWindow =
						BOSS_PATTERN_HIT_ACTIVATION_KIND::ACTIVE_WINDOW == stage.eHitActivationKind &&
						0u == stage.iHitCount && stage.iHitActivationLifetimeMs > 0u &&
						static_cast<uint64_t>(stage.iHitActivationStartMs) + stage.iHitActivationLifetimeMs <=
							stage.iDurationMs;

					authoredHitPulseCount += pulseSchedule ? stage.iHitCount : (activeWindow ? 1u : 0u);
					everyDamagingStageResolves = everyDamagingStageResolves && (pulseSchedule || activeWindow) &&
												 !stage.strDamageProfileId.empty() &&
												 0u != catalog.Find_DamageRatePercent(stage.strDamageProfileId);
				}
			}
		}

		tests.Require(
			everyDamagingStageResolves && 0u != damagingStageCount && authoredHitPulseCount >= damagingStageCount &&
				700u == catalog.Find_DamageRatePercent("damage.valtan.arena-destroy-109") &&
				450u == catalog.Find_DamageRatePercent("damage.valtan.six-direction-130") &&
				900u == catalog.Find_DamageRatePercent("damage.valtan.ghost-transition-15"),
			"Resolve every authored Valtan hit stage and pulse through project-tuned damage profiles");
	}
}

NS_END
