#include "ServerGameplayContractTests_Runner.h"
#include "Server_Defines.h"
#include "ServerGameplayContractTests.h"
#include "BossCombatRuntime.h"
#include "GameplayCatalog.h"
#include "GameRoom.h"
#include "PlayerSkillSystem.h"
#include "Network/PacketWriter.h"
#include "ServerNavigation.h"
#include "ValtanBrain.h"
#include "WorldBootstrap.h"
#include "WorldDestructionBootstrapContractTests.h"
#include <Windows.h>
#include <process.h>
#include <cstdlib>

using namespace LostArk::Server;
using namespace LostArk::Shared;

NS_BEGIN(ServerGameplayContractDetail)

NS_END

NS_BEGIN(LostArk::Server)

struct CServerGameplayContractRunner::CPlayerActionsChecks final
{
	// 공격 사례의 몬스터와 방어구·체력 조건을 입력으로 묶는다. 공통 시나리오에서 경계 조건 하나만 바꿔 다시 실행하는 데 쓴다.
	struct OPTIONS
	{
		bool monster = false, miss = false, invulnerable = false, patternInvulnerable = false;
		bool armor = false, legacyArmor = false, projectile = false, contact = false, fallback = false,
			 ordinary = false;
		uint64_t hp = 1280621510u, referenceHp = 0u;
		uint32_t bars = 180u, shield = 0u, policy = 35u;
	};

	// 공격 시작 여부와 선택한 대상·발생 이벤트를 같은 실행의 결과로 모은다. 명령 승인과 실제 효과 발생을 각각 검사할 수 있다.
	struct OUTCOME
	{
		bool started = false;
		vector<SERVER_WORLD_ENTITY> targets;
		vector<DAMAGE_EVENT> events;
	};

	// 피해·무력화·카운터와 이벤트 수는 서로 다른 전투 결과다. 한 번의 공격 결과를 값별로 검증해 한 수치의 성공이 다른 판정을 가리지 않게 한다.
	struct Outcome
	{
		uint64_t damage;
		uint32_t stagger;
		bool counter;
		size_t events;
	};

	static std::ptrdiff_t Count_Hits(auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& hit = *it;

			if (hit.iResultKind <= 1u)
			{
				++count;
			}
		}

		return count;
	}

	static std::ptrdiff_t Count_Events(auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& event = *it;

			if (event.isOutgoing && event.iAmount > 0u)
			{
				++count;
			}
		}

		return count;
	}

	static auto Health_EventCount(const vector<DAMAGE_EVENT>& events)
	{

		return static_cast<size_t>(CPlayerActionsChecks::Count_Events(events.begin(), events.end()));
	}

	static auto Run(auto& source, const OPTIONS& options)
	{
		CGameplayCatalog catalog = source;
		auto* skill = const_cast<PLAYER_SKILL_DEFINITION*>(catalog.Find_Skill(34630u));
		auto* damage =
			const_cast<CGameplayCatalog::DAMAGE_PROFILE*>(catalog.Find_DamageProfile(skill->strDamageProfileId));
		auto* profile = const_cast<PLAYER_RUNTIME_PROFILE*>(catalog.Find_Player(CHARACTER_CLASS_ID::LANCE_MASTER));
		OUTCOME result;

		if (!damage || !profile)
		{
			return result;
		}

		damage->iBossHealthBarDamage = options.ordinary ? 0u : options.policy;
		damage->iDamageSpreadPercent = options.monster || options.ordinary ? 0u : 99u;
		profile->iCriticalChancePercent = options.monster || options.ordinary ? 0u : 100u;
		profile->iCriticalDamagePercent = 300u;
		skill->RootMotion.clear();
		skill->Projectiles.clear();
		skill->iResourceCost = 0u;
		skill->fMovementDistance = 0.f;
		skill->iStaggerDamage = 0u;
		skill->iPartDamage = 0u;
		skill->iCounterPower = 0u;

		if (options.miss)
		{
			for (auto& hit : skill->Hits)
			{
				hit.fOffset = 100.f;
			}
		}

		if (options.projectile)
		{
			PLAYER_SKILL_PROJECTILE object{};
			object.eKind = PLAYER_PROJECTILE_KIND::FIXAREA;
			object.eOrigin = PLAYER_PROJECTILE_ORIGIN::CASTER;
			object.iLifeMs = 7000u;
			object.fRadius = 6.f;

			for (const auto& hit : skill->Hits)
			{
				if (hit.iResultKind > 1u)
				{
					continue;
				}

				PLAYER_PROJECTILE_HIT placed{};
				placed.Hit = hit;
				placed.isContact = options.contact;

				if (options.contact)
				{
					placed.Hit.iTimeMs = 0u;
				}

				object.Hits.push_back(placed);
			}

			skill->Projectiles.push_back(object);
			skill->Hits.clear();
		}

		if (options.fallback)
		{
			skill->Hits.clear();
		}

		SERVER_WORLD_ENTITY target{};
		target.eKind = options.monster ? WORLD_BOOTSTRAP_KIND::MONSTER : WORLD_BOOTSTRAP_KIND::BOSS;
		target.strArchetypeId = "BOSS_VALTAN";
		target.iNetEntityId = 99601u;
		target.iCurrentHp = target.iMaximumHp = options.hp;
		target.iDamageReferenceHp = options.referenceHp;
		target.iMaximumHealthBars = options.bars;
		target.fPositionZ = 1.f;
		target.fCollisionRadius = 0.5f;
		target.bPatternInvulnerable = options.patternInvulnerable;
		string status;
		vector<BOSS_PART_DEFINITION> parts;

		if (options.armor)
		{
			BOSS_PART_DEFINITION part{};
			part.strPartId = "contract.armor";
			part.iStateMask = 1u;
			part.iMaximumDurability = 100u;
			part.iDamageReductionPercent = 90u;
			parts.push_back(part);
		}

		CBossCombatRuntime::Initialize(target.BossCombat, parts, status);

		if (options.legacyArmor)
		{
			target.ArmorPlates.push_back({0u, 100u, 900u});
		}

		target.BossCombat.iShieldCurrent = target.BossCombat.iShieldMaximum = options.shield;
		CBossCombatRuntime::Set_Flag(target.BossCombat, SERVER_BOSS_COMBAT_FLAG::INVULNERABLE, options.invulnerable);
		result.targets.push_back(target);

		if (!options.monster && options.hp == 1280621510u && options.bars == 180u)
		{
			target.iNetEntityId = 99602u;
			target.iCurrentHp = target.iMaximumHp = 741285439u;
			target.iMaximumHealthBars = 160u;
			result.targets.push_back(target);
		}

		SERVER_PLAYER player{};
		player.iPlayerId = 99600u;
		player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		player.eStance = PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
		player.iCurrentHp = player.iMaximumHp = 1000u;
		player.iCurrentResource = player.iMaximumResource = 1000u;
		C2S_USE_SKILL command{};
		command.iSkillId = 34630u;
		command.iClientSequence = 1u;
		command.fAimZ = 2.f;
		CPlayerSkillSystem runtime;
		result.started = runtime.Try_Start(player, command, catalog, 1u);

		if (result.started)
		{
			for (uint32_t tick = 2u; tick < 250u; ++tick)
			{
				runtime.Update(player, result.targets, catalog, nullptr, nullptr, 1.f / 30.f, tick, result.events);
			}
		}

		return result;
	}

	static auto Lost(const SERVER_WORLD_ENTITY& target)
	{
		return target.iMaximumHp - target.iCurrentHp;
	}

	static auto Expected(const uint64_t hp, const uint32_t bars)
	{
		return (hp * 35u + bars - 1u) / bars;
	}

	static auto Run2(
		auto& source,
		bool split,
		bool missCounter,
		bool missStagger,
		bool zeroPowers,
		bool useProjectile = false,
		bool contact = false,
		uint32_t repeats = 1u)
	{
		CGameplayCatalog catalog = source;
		auto* skill = const_cast<PLAYER_SKILL_DEFINITION*>(catalog.Find_Skill(34040u));

		if (!skill)
		{
			return Outcome{};
		}

		auto* damage =
			const_cast<CGameplayCatalog::DAMAGE_PROFILE*>(catalog.Find_DamageProfile(skill->strDamageProfileId));
		auto* caster = const_cast<PLAYER_RUNTIME_PROFILE*>(catalog.Find_Player(CHARACTER_CLASS_ID::LANCE_MASTER));

		if (!damage || !caster)
		{
			return Outcome{};
		}

		// 두 실행의 HP 차이로 충돌 결과의 독립성을 검사한다. 이 사본에서만 피해 편차와 치명타를 고정한다.
		damage->iDamageSpreadPercent = 0u;
		caster->iCriticalChancePercent = 0u;
		skill->RootMotion.clear();
		skill->Projectiles.clear();
		skill->Hits.clear();
		skill->fMovementDistance = 0.f;
		skill->iActionDurationMs = 600u;
		skill->iHitTimeMs = 100u;
		skill->iCooldownMs = 0u;
		skill->iStaggerDamage = zeroPowers ? 0u : 10u;
		skill->iCounterPower = zeroPowers ? 0u : 1u;

		for (uint32_t time : {100u, 200u})
		{
			PLAYER_SKILL_HIT hit{};
			hit.iTimeMs = time;
			hit.iAreaType = 1u;
			hit.fRange = 3.f;
			hit.fHeight = 1.5f;
			hit.iRepeatCount = repeats;
			hit.iRepeatMs = repeats > 1u ? 10u : 0u;
			hit.iResultKind = split ? 1u : 0u;
			skill->Hits.push_back(hit);

			if (split)
			{
				hit.iResultKind = 3u;
				hit.fOffset = missCounter ? 30.f : 0.f;
				skill->Hits.push_back(hit);
				hit.iResultKind = 2u;
				hit.fOffset = missStagger ? 30.f : 0.f;
				skill->Hits.push_back(hit);
			}
		}

		if (useProjectile)
		{
			PLAYER_SKILL_PROJECTILE projectile{};
			projectile.eKind = PLAYER_PROJECTILE_KIND::FIXAREA;
			projectile.eOrigin = PLAYER_PROJECTILE_ORIGIN::CASTER;
			projectile.iLifeMs = 1000u;
			projectile.fRadius = 3.f;

			for (const auto& hit : skill->Hits)
			{
				PLAYER_PROJECTILE_HIT placed{};
				placed.isContact = contact;
				placed.Hit = hit;

				if (contact)
				{
					placed.Hit.iTimeMs = 0u;
				}

				projectile.Hits.push_back(placed);
			}

			skill->Projectiles.push_back(projectile);
			skill->Hits.clear();
		}

		SERVER_WORLD_ENTITY boss{};
		boss.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		boss.strArchetypeId = "BOSS_VALTAN";
		boss.iNetEntityId = 99501u;
		boss.iCurrentHp = 1000000u;
		boss.iMaximumHp = 1000000u;
		boss.fPositionX = 1.f;
		boss.strActionId = "character.collider.contract";
		boss.strPatternId = "CONTRACT";
		boss.strPatternStageId = "HIT";
		boss.iPatternSequence = 1u;
		string status;
		vector<BOSS_PART_DEFINITION> noParts;
		CBossCombatRuntime::Initialize(boss.BossCombat, noParts, status);
		boss.BossCombat.iStaggerMaximum = 1000u;
		CBossCombatRuntime::Set_Flag(boss.BossCombat, SERVER_BOSS_COMBAT_FLAG::COUNTERABLE, true);
		vector<SERVER_WORLD_ENTITY> entities{boss};
		SERVER_PLAYER player{};
		player.iPlayerId = 99502u;
		player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		player.eStance = PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
		player.iCurrentHp = 1000u;
		player.iMaximumHp = 1000u;
		player.iCurrentResource = 1000u;
		player.iMaximumResource = 1000u;
		C2S_USE_SKILL command{};
		command.iSkillId = 34040u;
		command.iClientSequence = 1u;
		command.fAimX = 1.f;
		CPlayerSkillSystem runtime;
		vector<DAMAGE_EVENT> events;

		if (!runtime.Try_Start(player, command, catalog, 1u))
		{
			return Outcome{};
		}

		for (uint32_t tick = 2u; tick < 25u; ++tick)
		{
			runtime.Update(player, entities, catalog, nullptr, nullptr, 1.f / 30.f, tick, events);
		}

		return Outcome{
			boss.iCurrentHp - entities[0].iCurrentHp,
			entities[0].BossCombat.iStaggerCurrent,
			!CBossCombatRuntime::Has_Flag(entities[0].BossCombat, SERVER_BOSS_COMBAT_FLAG::COUNTERABLE),
			events.size()};
	}

	static auto Make_Player()
	{
		SERVER_PLAYER player{};
		player.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		player.eStance = PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
		player.iCurrentHp = 1000u;
		player.iMaximumHp = 1000u;
		player.iCurrentResource = 1000u;
		player.iMaximumResource = 1000u;

		return player;
	}

	static auto Press(const uint32_t sequence, const LostArk::Shared::SKILL_ID skillId)
	{
		C2S_USE_SKILL command{};
		command.iClientSequence = sequence;
		command.iSkillId = skillId;
		command.fAimX = 4.f;
		command.fAimZ = 0.f;

		return command;
	}

	static auto Run_Out(auto& knight, auto& skills, auto& noTargets, auto& catalog, auto& events, uint32_t tick)
	{
		for (int step = 0; step < 600 && PLAYER_ACTION_STATE::SKILL == knight.eAction; ++step)
		{
			skills.Update(knight, noTargets, catalog, nullptr, nullptr, 1.f / 30.f, tick++, events);
		}

		return tick;
	}

	static uint64_t Strike_ArmoredBoss(
		auto& boss,
		auto& armorProfile,
		auto& useSkill,
		auto& armorSequence,
		auto& catalog,
		auto& navigation,
		const bool groggy,
		const uint32_t firstDurability,
		const uint32_t secondDurability,
		SERVER_WORLD_ENTITY& outBoss)
	{
		SERVER_PLAYER armorPlayer{};
		armorPlayer.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		armorPlayer.eStance = PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
		armorPlayer.iCurrentResource = 1000;
		armorPlayer.iMaximumResource = 1000;
		armorPlayer.fPositionX = 151.f;
		armorPlayer.fPositionY = 22.97f;
		armorPlayer.fPositionZ = -129.f;
		SERVER_WORLD_ENTITY armored = boss;
		armored.bPatternGroggy = groggy;
		armored.ArmorPlates.clear();

		for (const BOSS_ARMOR_PLATE& plate : armorProfile->ArmorPlates)
		{
			SERVER_BOSS_ARMOR_PLATE_STATE state{};
			state.iPlateIndex = plate.iPlateIndex;
			state.iDefense = plate.iDefense;
			state.iRemainingDurability = 0u == plate.iPlateIndex ? firstDurability : secondDurability;
			armored.ArmorPlates.push_back(state);
		}

		vector<SERVER_WORLD_ENTITY> armorEntities{armored};
		C2S_USE_SKILL armorSkill = useSkill;
		armorSkill.iClientSequence = ++armorSequence;
		CPlayerSkillSystem armorSkills;
		armorSkills.Try_Start(armorPlayer, armorSkill, catalog, 10);
		vector<DAMAGE_EVENT> armorEvents;

		for (uint32_t tick = 11; tick < 70; ++tick)
		{
			armorSkills
				.Update(armorPlayer, armorEntities, catalog, &navigation, nullptr, 1.f / 30.f, tick, armorEvents);
		}

		outBoss = armorEntities[0];

		return armored.iCurrentHp - armorEntities[0].iCurrentHp;
	}

	static std::ptrdiff_t Count_RepeatPatterns(auto& candidate, auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& other = *it;

			if (BOSS_PATTERN_SELECTION::NORMAL == other.eSelection &&
				other.iSourcePrimaryActionId == candidate.iSourcePrimaryActionId)
			{
				++count;
			}
		}

		return count;
	}

	static auto Find_Candidates(const auto& repeatPattern, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& candidate = *it;

			if (candidate.strPatternId == repeatPattern->strPatternId)
			{
				return it;
			}
		}

		return last;
	}

	static auto Find_Candidate(const auto& repeatTrace, const auto& repeatPattern)
	{

		const auto found = CPlayerActionsChecks::Find_Candidates(
			repeatPattern,
			repeatTrace->Candidates.begin(),
			repeatTrace->Candidates.end());

		return repeatTrace->Candidates.end() == found ? VALTAN_DECISION_CANDIDATE_TRACE{} : *found;
	}

	static const BOSS_PATTERN_STAGE_DEFINITION* Find_ChargeStage(auto& chargePatterns, const char* patternId)
	{
		if (nullptr == chargePatterns)
		{
			return nullptr;
		}

		for (const BOSS_PATTERN_DEFINITION& pattern : *chargePatterns)
		{
			if (pattern.strPatternId != patternId)
			{
				continue;
			}

			for (size_t index = 0; index < pattern.Stages.size(); ++index)
			{
				if (!pattern.Stages[index].bChargeImpact)
				{
					continue;
				}

				return &pattern.Stages[index];
			}
		}

		return nullptr;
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

	static auto Has_DashBranch(
		const BOSS_PATTERN_STAGE_DEFINITION& stage,
		const BOSS_PATTERN_STAGE_OUTCOME outcome,
		const string_view nextActionId)
	{

		return CPlayerActionsChecks::Has_Branches(outcome, nextActionId, stage.Branches.begin(), stage.Branches.end());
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
		const BOSS_PATTERN_STAGE_DEFINITION& stage,
		const BOSS_PATTERN_STAGE_OUTCOME outcome,
		const string_view nextPatternId)
	{

		return CPlayerActionsChecks::Has_Branches2(
			outcome,
			nextPatternId,
			stage.Branches.begin(),
			stage.Branches.end());
	}

	static bool Has_Actions(const auto& trigger, const auto& value, auto first, auto last)
	{

		for (auto it = first; it != last; ++it)
		{
			const auto& action = *it;

			if (action.eTrigger == trigger && action.eKind == BOSS_PATTERN_STAGE_ACTION_KIND::SET_BOSS_FLAG &&
				action.strTargetId == "boss.flag.groggy" && action.iValue == value)
			{
				return true;
			}
		}

		return false;
	}

	static auto Has_DashGroggyFlag(
		const BOSS_PATTERN_STAGE_DEFINITION& stage,
		const BOSS_PATTERN_STAGE_ACTION_TRIGGER trigger,
		const uint32_t value)
	{

		return CPlayerActionsChecks::Has_Actions(trigger, value, stage.Actions.begin(), stage.Actions.end());
	}

	static auto Make_Monster(auto& boss, const float knockbackScale)
	{
		SERVER_WORLD_ENTITY monster{};
		monster.iNetEntityId = 910u;
		monster.eKind = WORLD_BOOTSTRAP_KIND::MONSTER;
		monster.eAction = SERVER_ENTITY_ACTION::IDLE;
		monster.strArchetypeId = "MONSTER_VALTAN_PADD_01";
		monster.iCurrentHp = 100000;
		monster.iMaximumHp = 100000;
		/* 1.5 m in front of the attacker: inside 34120's 2.2 m and 34540's
			3.2 m shapes even with a small monster body. */
		monster.fPositionX = 151.f;
		monster.fPositionY = boss.fPositionY;
		monster.fPositionZ = -127.5f;
		monster.fCollisionRadius = 0.6f;
		monster.fHitKnockbackScale = knockbackScale;

		return monster;
	}

	static bool Hit_With(
		auto& useSkill,
		auto& catalog,
		auto& navigation,
		const SKILL_ID skillId,
		const PLAYER_STANCE_ID stance,
		vector<SERVER_WORLD_ENTITY>& targets,
		vector<DAMAGE_EVENT>& events)
	{
		SERVER_PLAYER attacker{};
		attacker.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		attacker.eStance = stance;
		attacker.iCurrentResource = 1000;
		attacker.iMaximumResource = 1000;
		attacker.fPositionX = 151.f;
		attacker.fPositionY = 22.97f;
		attacker.fPositionZ = -129.f;
		C2S_USE_SKILL knockSkill = useSkill;
		knockSkill.iSkillId = skillId;
		knockSkill.iClientSequence = 5;
		CPlayerSkillSystem knockSkills;

		if (!knockSkills.Try_Start(attacker, knockSkill, catalog, 200))
		{
			return false;
		}

		for (uint32_t tick = 201; tick < 260; ++tick)
		{
			knockSkills.Update(attacker, targets, catalog, &navigation, nullptr, 1.f / 30.f, tick, events);
		}

		return true;
	}

	static const BOSS_PATTERN_STAGE_DEFINITION* Find_ActivePush(const BOSS_PATTERN_DEFINITION* pattern)
	{
		if (nullptr == pattern)
		{
			return nullptr;
		}

		for (const BOSS_PATTERN_STAGE_DEFINITION& stage : pattern->Stages)
		{
			if (!stage.strDamageProfileId.empty())
			{
				return &stage;
			}
		}

		return nullptr;
	}

	static std::ptrdiff_t Count_Hits2(auto first, auto last)
	{
		std::ptrdiff_t count = 0;

		for (auto it = first; it != last; ++it)
		{
			const auto& hit = *it;

			if (hit.Hit.iResultKind == 1u)
			{
				++count;
			}
		}

		return count;
	}

	static auto Make_Artist()
	{
		SERVER_PLAYER artist{};
		artist.eCharacterClass = CHARACTER_CLASS_ID::ARTIST;
		artist.iCurrentHp = 1000;
		artist.iMaximumHp = 1000;
		artist.iCurrentResource = 1000;
		artist.iMaximumResource = 1000;
		artist.iCurrentIdentity = 1000;
		artist.iMaximumIdentity = 1000;
		artist.fPositionX = 151.f;
		artist.fPositionY = 22.97f;
		artist.fPositionZ = -129.f;

		return artist;
	}

	static auto Make_TargetAt(auto& boss, const float distanceAhead)
	{
		SERVER_WORLD_ENTITY target = boss;
		target.iNetEntityId = 930u;
		target.iCurrentHp = 100000;
		target.iMaximumHp = 100000;
		target.fPositionZ = -129.f + distanceAhead;

		return target;
	}
};

NS_END

NS_BEGIN(ServerGameplayContractDetail)
using CPlayerActionsChecks = CServerGameplayContractRunner::CPlayerActionsChecks;

// 검사 호출 · CServerGameplayContractRunner::Run_PlayerActions, CServerGameplayContractRunner::Run_ValtanLifecycleOnly(ServerGameplayContractTests_Runner.cpp)
void Run_PlayerBossHealthBarDamageContracts(TESTS& tests, const CGameplayCatalog& source)
{
	const auto* authored = source.Find_Skill(34630u);

	tests.Require(
		authored && 6u == CPlayerActionsChecks::Count_Hits(authored->Hits.begin(), authored->Hits.end()),
		"Lance ALT_V owns six health hits independently of counter and stagger Results");

	if (!authored)
	{
		return;
	}

	size_t authoredHealthHitCount = 0u;

	for (const auto& hit : authored->Hits)
	{
		if (hit.iResultKind <= 1u)
		{
			authoredHealthHitCount += hit.iRepeatCount;
		}
	}

	// ServerGameplayContractDetail::Run_PlayerBossHealthBarDamageContracts에서 같은 검사 절차에 서로 다른 입력 조건을 전달하기 위한 지역 옵션 묶음이다.
	using OPTIONS = CPlayerActionsChecks::OPTIONS;

	// 한 검사 사례를 실행해 얻은 값을 보관한다. 다음 판정이 기대 결과와 실제 결과를 비교한다.
	using OUTCOME = CPlayerActionsChecks::OUTCOME;

	const auto exact = CPlayerActionsChecks::Run(source, OPTIONS{});

	tests.Require(
		exact.started && exact.targets.size() == 2u &&
			CPlayerActionsChecks::Health_EventCount(exact.events) == authoredHealthHitCount * 2u &&
			CPlayerActionsChecks::Lost(exact.targets[0]) == 249009739u &&
			CPlayerActionsChecks::Lost(exact.targets[1]) == 162156190u,
		"One cast including authored repeats deals exactly 35 health bars to each boss using its own maximum HP and bar count");
	tests.Require(
		exact.targets.size() == 2u && CValtanBrain::Calculate_HealthBar(exact.targets[0]) == 145u &&
			CValtanBrain::Calculate_HealthBar(exact.targets[1]) == 125u,
		"Integer rounding crosses the next 35-bar threshold without losing per-hit remainders");

	for (const bool contact : {false, true})
	{
		OPTIONS options;
		options.projectile = true;
		options.contact = contact;

		const auto result = CPlayerActionsChecks::Run(source, options);
		tests.Require(
			result.started && result.targets.size() == 2u &&
				CPlayerActionsChecks::Health_EventCount(result.events) == authoredHealthHitCount * 2u &&
				CPlayerActionsChecks::Lost(result.targets[0]) == 249009739u &&
				CPlayerActionsChecks::Lost(result.targets[1]) == 162156190u,
			contact ? "Contact projectile hits share the same per-target boss health-bar budget"
					: "Timed projectile hits share the same per-target boss health-bar budget");
	}

	for (int path = 0; path < 4; ++path)
	{
		OPTIONS stronger;
		stronger.hp = 2100000000u;
		stronger.referenceHp = 741285439u;
		stronger.bars = 160u;
		stronger.projectile = path == 1 || path == 2;
		stronger.contact = path == 2;
		stronger.fallback = path == 3;

		const auto result = CPlayerActionsChecks::Run(source, stronger);
		tests.Require(
			result.started && result.targets.size() == 1u &&
				CPlayerActionsChecks::Lost(result.targets[0]) == 162156190u &&
				CValtanBrain::Calculate_HealthBar(result.targets[0]) == 148u,
			"2.1 billion actual Valtan HP preserves the old absolute bar damage across caster, timed, contact and fallback hits");
		OPTIONS oldOrdinary = stronger;
		oldOrdinary.ordinary = true;
		oldOrdinary.hp = stronger.referenceHp;
		OPTIONS newOrdinary = stronger;
		newOrdinary.ordinary = true;

		const auto oldHit = CPlayerActionsChecks::Run(source, oldOrdinary),
				   newHit = CPlayerActionsChecks::Run(source, newOrdinary);

		tests.Require(
			oldHit.started && newHit.started &&
				CPlayerActionsChecks::Lost(oldHit.targets[0]) == CPlayerActionsChecks::Lost(newHit.targets[0]) &&
				CPlayerActionsChecks::Lost(newHit.targets[0]) > 0u,
			"Ordinary player damage is independent of increased boss health and its damage reference");
	}

	for (int blocked = 0; blocked < 3; ++blocked)
	{
		OPTIONS options;
		options.miss = blocked == 0;
		options.invulnerable = blocked == 1;
		options.patternInvulnerable = blocked == 2;

		const auto result = CPlayerActionsChecks::Run(source, options);
		tests.Require(
			result.started && CPlayerActionsChecks::Lost(result.targets[0]) == 0u,
			blocked == 0   ? "Boss health-bar damage still requires actual hit-shape overlap"
			: blocked == 1 ? "Typed boss invulnerability still absorbs health-bar damage"
						   : "Pattern invulnerability still absorbs health-bar damage");
	}

	OPTIONS shield;
	shield.shield = 12345u;

	const auto shielded = CPlayerActionsChecks::Run(source, shield);
	tests.Require(
		shielded.started && CPlayerActionsChecks::Lost(shielded.targets[0]) == 249009739u - shield.shield &&
			shielded.targets[0].BossCombat.iShieldCurrent == 0u,
		"Boss shields consume the confirmed amount before any health damage");
	OPTIONS armor;
	armor.armor = true;

	const auto armored = CPlayerActionsChecks::Run(source, armor);
	tests.Require(
		armored.started && CPlayerActionsChecks::Lost(armored.targets[0]) == 249009739u,
		"A confirmed boss health-bar amount is not reduced a second time by typed armor");
	OPTIONS legacyArmor;
	legacyArmor.legacyArmor = true;

	const auto legacyArmored = CPlayerActionsChecks::Run(source, legacyArmor);
	tests.Require(
		legacyArmored.started && CPlayerActionsChecks::Lost(legacyArmored.targets[0]) == 249009739u,
		"Legacy armor leaves the confirmed health-bar amount unchanged");
	OPTIONS monster;
	monster.monster = true;
	monster.hp = (numeric_limits<uint32_t>::max)();

	const auto fixedMonster = CPlayerActionsChecks::Run(source, monster);
	monster.ordinary = true;

	const auto ordinaryMonster = CPlayerActionsChecks::Run(source, monster);
	// 일반 몬스터에도 같은 피해를 적용해 대조한다.
	// 보스 체력 줄 정책을 켰더라도 일반 몬스터의 피해값까지 바뀌면 적용 범위가 넓어진 것이다.
	tests.Require(
		fixedMonster.started && ordinaryMonster.started &&
			CPlayerActionsChecks::Lost(fixedMonster.targets[0]) ==
				CPlayerActionsChecks::Lost(ordinaryMonster.targets[0]) &&
			CPlayerActionsChecks::Lost(fixedMonster.targets[0]) > 0u,
		"The optional boss policy leaves ordinary monster damage unchanged");
	OPTIONS fallback;
	fallback.fallback = true;

	const auto single = CPlayerActionsChecks::Run(source, fallback);
	tests.Require(
		single.started && single.events.size() == 1u &&
			CPlayerActionsChecks::Lost(single.targets[0]) == CPlayerActionsChecks::Expected(fallback.hp, fallback.bars),
		"Skills without authored sub-hits apply the full boss budget once through the normal fallback hit");
	OPTIONS wide;
	wide.hp = 6371608326ULL;
	wide.bars = 160u;

	const auto wideOutcome = CPlayerActionsChecks::Run(source, wide);
	tests.Require(
		wideOutcome.started &&
			CPlayerActionsChecks::Lost(wideOutcome.targets[0]) == CPlayerActionsChecks::Expected(wide.hp, wide.bars),
		"A 6.3-billion-unit boss uses the full U64 health-bar damage basis across authored sub-hits");
	OPTIONS tiny;
	tiny.hp = 1u;
	tiny.bars = 1000u;

	const auto tinyOutcome = CPlayerActionsChecks::Run(source, tiny);
	tests.Require(
		tinyOutcome.started && CPlayerActionsChecks::Lost(tinyOutcome.targets[0]) == 1u &&
			tinyOutcome.events.size() == 1u,
		"Zero sub-hit shares stay zero until the one-HP total is reached");
	OPTIONS huge;
	huge.hp = MAX_BOSS_HP;
	huge.bars = 1u;
	huge.policy = 1000u;

	const auto large = CPlayerActionsChecks::Run(source, huge);
	tests.Require(
		large.started && large.targets[0].iCurrentHp == 0u &&
			CPlayerActionsChecks::Health_EventCount(large.events) == authoredHealthHitCount,
		"Maximum HP and bar overrides saturate safely without overflow or lost split damage");
}

// 검사 호출 · CServerGameplayContractRunner::Run_PlayerActions
void Run_CharacterActionColliderResultContracts(TESTS& tests, const CGameplayCatalog& source)
{
	// 한 번의 스킬 판정에서 발생한 피해·무력화·카운터와 사건 수를 모아, 타격을 분할하거나 반복했을 때의 결과와 대조한다.
	using Outcome = CPlayerActionsChecks::Outcome;

	const auto combined = CPlayerActionsChecks::Run2(source, false, false, false, false);
	const auto split = CPlayerActionsChecks::Run2(source, true, false, false, false);
	tests.Require(
		combined.damage > 0u && split.damage == combined.damage && split.events == 2u &&
			split.stagger == combined.stagger && split.stagger == 20u && split.counter,
		"Independent Result colliders preserve two-hit damage budget, stagger and counter without duplicate HP events");

	const auto counterMiss = CPlayerActionsChecks::Run2(source, true, true, false, false);
	tests.Require(
		counterMiss.damage == split.damage && counterMiss.stagger == 20u && !counterMiss.counter,
		"Counter Collider can miss independently while Damage and Stagger Colliders overlap");

	const auto staggerMiss = CPlayerActionsChecks::Run2(source, true, false, true, false);
	tests.Require(
		staggerMiss.damage == split.damage && staggerMiss.stagger == 0u && staggerMiss.counter,
		"Stagger Collider can miss independently while Damage and Counter Colliders overlap");

	const auto zero = CPlayerActionsChecks::Run2(source, true, false, false, true);
	// 공격력이 0인 카운터·무력화 결과를 따로 평가한다.
	// 맞았다는 이유로 기본 피해나 다른 상호작용을 임의로 만드는 경우를 잡는다.
	tests.Require(
		zero.damage == split.damage && zero.events == 2u && zero.stagger == 0u && !zero.counter,
		"Zero-power Counter and Stagger Results produce no fallback damage or other interaction");

	for (const bool contact : {false, true})
	{
		const auto projectile = CPlayerActionsChecks::Run2(source, true, false, false, false, true, contact);
		tests.Require(
			projectile.damage == split.damage && projectile.events == 2u && projectile.stagger == 20u &&
				projectile.counter,
			contact ? "Contact projectile Result colliders retain independent contact marks and full damage"
					: "Timed projectile Result colliders retain independent schedules and full damage");
	}

	for (const bool projectile : {false, true})
	{
		const auto many = CPlayerActionsChecks::Run2(source, true, false, false, false, projectile, false, 30u);
		tests.Require(
			many.damage == split.damage && many.events == 60u && many.stagger == 600u && many.counter,
			projectile ? "180 timed projectile collider repeats fit the bounded mask without lost damage"
					   : "180 caster collider repeats fit the bounded mask without lost damage");
	}
}

NS_END

namespace ranges = std::ranges;

NS_BEGIN(LostArk::Server)

// 검사 호출 · CServerGameplayContractRunner::Run(ServerGameplayContractTests_Runner.cpp)
void CServerGameplayContractRunner::Run_PlayerActions(
	TESTS& tests,
	CGameplayCatalog& catalog,
	CServerNavigation& navigation,
	const float& navCellSize,
	const float& boundaryProbeZ,
	float& lastWalkableX,
	float& firstBlockedX,
	SERVER_WORLD_ENTITY& boss,
	const PLAYER_SKILL_DEFINITION*& talonStrike,
	LostArk::Shared::C2S_USE_SKILL& useSkill)
{
	Run_CharacterActionColliderResultContracts(tests, catalog);
	Run_PlayerBossHealthBarDamageContracts(tests, catalog);

	{
		/* A cancel window releases the mid-action hold. The action that replaces
		the cancelled one has to finish on its own clock like any other, so the
		player is idle again afterwards rather than stuck in the running state. */
		const PLAYER_SKILL_DEFINITION* sharpSwing = catalog.Find_Skill(34040u);
		const PLAYER_SKILL_DEFINITION* dragonKick = catalog.Find_Skill(34090u);
		tests.Require(
			nullptr != sharpSwing && nullptr != dragonKick && 2u == sharpSwing->SkillCancelWindows.size() &&
				401u == sharpSwing->SkillCancelWindows[0].iStartMs && 600u == sharpSwing->SkillCancelWindows[0].iEndMs,
			"Load the authored skill cancel windows from the gameplay bootstrap");

		CPlayerSkillSystem skills;
		vector<SERVER_WORLD_ENTITY> noTargets;
		vector<DAMAGE_EVENT> events;

		SERVER_PLAYER early = CPlayerActionsChecks::Make_Player();
		const bool startedFirst = skills.Try_Start(early, CPlayerActionsChecks::Press(1u, 34040u), catalog, 100u);
		// 200ms in: before the first authored window, so the hold still stands.
		skills.Update(early, noTargets, catalog, nullptr, nullptr, 0.2f, 106u, events);

		const bool refusedBeforeWindow =
			!skills.Try_Start(early, CPlayerActionsChecks::Press(2u, 34090u), catalog, 107u);

		SERVER_PLAYER cancelled = CPlayerActionsChecks::Make_Player();
		const bool startedSecond = skills.Try_Start(cancelled, CPlayerActionsChecks::Press(1u, 34040u), catalog, 100u);
		// 450ms in: inside [401,600], so the next skill replaces the action.
		skills.Update(cancelled, noTargets, catalog, nullptr, nullptr, 0.45f, 113u, events);

		const bool cancelAdmitted = skills.Try_Start(cancelled, CPlayerActionsChecks::Press(2u, 34090u), catalog, 114u);
		const bool replacedAction = cancelAdmitted && 34090u == cancelled.iCurrentSkillId &&
									PLAYER_ACTION_STATE::SKILL == cancelled.eAction &&
									0.f == cancelled.fActionElapsedSeconds;

		// Run the replacement past its own duration and require it to end.
		for (int step = 0; step < 240 && PLAYER_ACTION_STATE::SKILL == cancelled.eAction; ++step)
		{
			skills.Update(
				cancelled,
				noTargets,
				catalog,
				nullptr,
				nullptr,
				1.f / 30.f,
				static_cast<uint32_t>(115 + step),
				events);
		}

		const bool completed = PLAYER_ACTION_STATE::NONE == cancelled.eAction &&
							   INVALID_SKILL_ID == cancelled.iCurrentSkillId && 0u == cancelled.iComboStage &&
							   !cancelled.hasBufferedComboInput;

		tests.Require(
			startedFirst && refusedBeforeWindow,
			"Hold the next skill until the running action reaches a cancel window");
		tests.Require(
			startedSecond && replacedAction,
			"Admit the next skill inside the running action's cancel window");
		tests.Require(completed, "Return to idle after the skill that cancelled the previous action ends");

		/* The Space dodge answers to its own window. 34040 closes its first skill
		window at 600ms and opens the dodge window at 698ms, so 800ms in, a normal
		skill is still held while the dodge goes through. */
		tests.Require(
			1u == sharpSwing->DodgeCancelWindows.size() && 698u == sharpSwing->DodgeCancelWindows[0].iStartMs &&
				1500u == sharpSwing->DodgeCancelWindows[0].iEndMs,
			"Load the authored dodge cancel windows from the gameplay bootstrap");

		SERVER_PLAYER dodged = CPlayerActionsChecks::Make_Player();
		const bool startedThird = skills.Try_Start(dodged, CPlayerActionsChecks::Press(1u, 34040u), catalog, 100u);
		skills.Update(dodged, noTargets, catalog, nullptr, nullptr, 0.8f, 124u, events);

		const bool refusedSkillOutsideItsWindow =
			!skills.Try_Start(dodged, CPlayerActionsChecks::Press(2u, 34090u), catalog, 125u);
		const bool dodgeAdmitted = skills.Try_Start(dodged, CPlayerActionsChecks::Press(3u, 34020u), catalog, 125u) &&
								   34020u == dodged.iCurrentSkillId && PLAYER_ACTION_STATE::SKILL == dodged.eAction;

		tests.Require(
			startedThird && refusedSkillOutsideItsWindow && dodgeAdmitted,
			"Admit the Space dodge inside the dodge window while other skills stay held");

		/* The dodge's own clips carry a 400-900ms skill window, but a running
		dodge is never cut short: 600ms in, the next skill still waits. */
		SERVER_PLAYER dodging = CPlayerActionsChecks::Make_Player();
		const bool startedDodge = skills.Try_Start(dodging, CPlayerActionsChecks::Press(1u, 34020u), catalog, 100u);
		skills.Update(dodging, noTargets, catalog, nullptr, nullptr, 0.6f, 118u, events);

		const bool heldDodge = !skills.Try_Start(dodging, CPlayerActionsChecks::Press(2u, 34090u), catalog, 119u) &&
							   34020u == dodging.iCurrentSkillId && PLAYER_ACTION_STATE::SKILL == dodging.eAction;

		tests.Require(startedDodge && heldDodge, "Refuse another skill inside a running dodge's own cancel window");

		/* Guardian Knight ember: the orb gauge starts empty, a human-form
		expression skill spends orbs and locks a socket, a refill skill tops the
		pool up to the open sockets, the dragon form opens from an empty gauge,
		reopens every socket, and runs the gauge out over the profile duration. */
		const PLAYER_SKILL_DEFINITION* emberCleave = catalog.Find_Skill(49100u);
		const PLAYER_SKILL_DEFINITION* emberFlash = catalog.Find_Skill(49220u);
		const GUARDIAN_EMBER_PROFILE* emberProfile = catalog.Find_EmberProfile(CHARACTER_CLASS_ID::GUARDIANKNIGHT);
		tests.Require(
			nullptr != emberProfile && 10u == emberProfile->iMaximumSockets &&
				15000u == emberProfile->iDragonDurationMs && nullptr != emberCleave && 2u == emberCleave->iEmberGain &&
				nullptr != emberFlash && 4u == emberFlash->iEmberCost && emberFlash->locksEmberSocket,
			"Load the Guardian Knight ember profile and skill rows from the gameplay bootstrap");

		SERVER_PLAYER knight{};
		knight.eCharacterClass = CHARACTER_CLASS_ID::GUARDIANKNIGHT;
		knight.eStance = PLAYER_STANCE_ID::GUARDIANKNIGHT_HUMAN;
		knight.iCurrentHp = knight.iMaximumHp = 1000u;
		knight.iCurrentResource = knight.iMaximumResource = 1000u;
		knight.iMaximumIdentity = 100u;
		CPlayerSkillSystem::Reset_Gauges(knight, catalog);

		const bool startsEmpty =
			0u == knight.iCurrentIdentity && 10u == knight.iEmberOrbs && 0u == knight.iEmberLockedSockets;

		SERVER_NAV_POINT flashTarget{};
		const bool flashTargetSampled = navigation.Sample_Position(151.f, -129.f, flashTarget);
		knight.fPositionX = flashTarget.x;
		knight.fPositionY = flashTarget.y;
		knight.fPositionZ = flashTarget.z;
		C2S_USE_SKILL flashCommand = CPlayerActionsChecks::Press(1u, 49220u);
		flashCommand.eTargetIntent = SKILL_TARGET_INTENT_KIND::GROUND_POINT;
		flashCommand.fAimX = flashTarget.x;
		flashCommand.fAimZ = flashTarget.z;

		const bool flashStarted =
			flashTargetSampled && skills.Try_Start(knight, flashCommand, catalog, 100u, &navigation);
		const bool spentAndLocked =
			6u == knight.iEmberOrbs && 1u == knight.iEmberLockedSockets && 4u == knight.iEmberSpentOnAction;
		uint32_t emberTick = CPlayerActionsChecks::Run_Out(knight, skills, noTargets, catalog, events, 101u);
		knight.iEmberOrbs = 8u;

		const bool cleaveStarted =
			skills.Try_Start(knight, CPlayerActionsChecks::Press(2u, 49100u), catalog, emberTick);
		const bool refilledToOpenSockets = 9u == knight.iEmberOrbs;
		emberTick = CPlayerActionsChecks::Run_Out(knight, skills, noTargets, catalog, events, emberTick + 1u);
		knight.iCurrentIdentity = 0u;

		const bool transformAdmitted =
			skills.Try_Start(knight, CPlayerActionsChecks::Press(3u, 49040u), catalog, emberTick);
		const bool gaugeUntouchedBeforeCommit = 0u == knight.iCurrentIdentity;
		emberTick = CPlayerActionsChecks::Run_Out(knight, skills, noTargets, catalog, events, emberTick + 1u);

		const bool dragonEntered = PLAYER_STANCE_ID::GUARDIANKNIGHT_DRAGON == knight.eStance &&
								   10u == knight.iEmberOrbs && 0u == knight.iEmberLockedSockets &&
								   100u == knight.iCurrentIdentity;
		int drainTicks = 0;

		for (; drainTicks < 600 && PLAYER_STANCE_ID::GUARDIANKNIGHT_DRAGON == knight.eStance; ++drainTicks)
		{
			skills.Update(knight, noTargets, catalog, nullptr, nullptr, 1.f / 30.f, emberTick++, events);
		}

		const bool drainedOut = 0u == knight.iCurrentIdentity &&
								PLAYER_STANCE_ID::GUARDIANKNIGHT_HUMAN == knight.eStance && 450 == drainTicks;

		tests.Require(
			startsEmpty && flashStarted && spentAndLocked,
			"Spend ember orbs and lock a socket on a human-form expression skill");
		tests.Require(
			cleaveStarted && refilledToOpenSockets,
			"Refill ember orbs up to the open sockets on a refill skill");
		tests.Require(
			transformAdmitted && gaugeUntouchedBeforeCommit && dragonEntered,
			"Admit dragon form at empty gauge and refill its duration gauge and sockets on Server commit");
		tests.Require(
			drainedOut,
			"Run the orb gauge from full to empty over the dragon duration and drop the form at zero");
	}

	{
		/* Armour is server state. It mitigates every incoming hit while a plate is
		intact and only loses durability inside a GROGGY stage, so the numbers here
		come from the published bootstrap and the same skill path the arena runs. */
		const BOSS_RUNTIME_PROFILE* armorProfile = catalog.Find_Boss("BOSS_VALTAN");
		tests.Require(
			nullptr != armorProfile && 2u == armorProfile->ArmorPlates.size() &&
				0u == armorProfile->ArmorPlates[0].iPlateIndex && 1u == armorProfile->ArmorPlates[1].iPlateIndex &&
				20u == armorProfile->ArmorPlates[0].iDurability && 20u == armorProfile->ArmorPlates[1].iDurability &&
				50u == armorProfile->ArmorPlates[0].iDefense && 50u == armorProfile->ArmorPlates[1].iDefense,
			"Load Valtan's two authored armour plates from the gameplay bootstrap");

		uint32_t armorSequence = 10u;

		SERVER_WORLD_ENTITY strippedBoss{};
		const uint64_t strippedDamage = CPlayerActionsChecks::Strike_ArmoredBoss(
			boss,
			armorProfile,
			useSkill,
			armorSequence,
			catalog,
			navigation,
			false,
			0u,
			0u,
			strippedBoss);
		SERVER_WORLD_ENTITY halfArmoredBoss{};
		const uint64_t halfArmoredDamage = CPlayerActionsChecks::Strike_ArmoredBoss(
			boss,
			armorProfile,
			useSkill,
			armorSequence,
			catalog,
			navigation,
			false,
			0u,
			4000u,
			halfArmoredBoss);
		SERVER_WORLD_ENTITY fullyArmoredBoss{};
		const uint64_t fullyArmoredDamage = CPlayerActionsChecks::Strike_ArmoredBoss(
			boss,
			armorProfile,
			useSkill,
			armorSequence,
			catalog,
			navigation,
			false,
			4000u,
			4000u,
			fullyArmoredBoss);

		tests.Require(
			3610u == strippedDamage && fullyArmoredDamage < halfArmoredDamage && halfArmoredDamage < strippedDamage,
			"Mitigate a boss hit by each intact plate and by nothing once all break");
		{
			/* An invulnerable pattern absorbs the hit whole: no HP moves and no
			damage event reaches the snapshot, so the raid can see the mechanic
			has to be answered rather than outraced. */
			SERVER_PLAYER immunePlayer{};
			immunePlayer.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
			immunePlayer.eStance = PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
			immunePlayer.iCurrentResource = 1000;
			immunePlayer.iMaximumResource = 1000;
			immunePlayer.fPositionX = 151.f;
			immunePlayer.fPositionY = 22.97f;
			immunePlayer.fPositionZ = -129.f;
			SERVER_WORLD_ENTITY immuneBoss = boss;
			immuneBoss.bPatternInvulnerable = true;
			vector<SERVER_WORLD_ENTITY> immuneEntities{immuneBoss};
			C2S_USE_SKILL immuneSkill = useSkill;
			immuneSkill.iClientSequence = 41;
			CPlayerSkillSystem immuneSkills;
			immuneSkills.Try_Start(immunePlayer, immuneSkill, catalog, 10);
			vector<DAMAGE_EVENT> immuneEvents;

			for (uint32_t tick = 11; tick < 70; ++tick)
			{
				immuneSkills.Update(
					immunePlayer,
					immuneEntities,
					catalog,
					&navigation,
					nullptr,
					1.f / 30.f,
					tick,
					immuneEvents);
			}

			tests.Require(
				immuneBoss.iCurrentHp == immuneEntities[0].iCurrentHp && immuneEvents.empty(),
				"Absorb every player hit while an invulnerable pattern runs");
		}
		tests.Require(
			4000u == fullyArmoredBoss.ArmorPlates[0].iRemainingDurability &&
				4000u == fullyArmoredBoss.ArmorPlates[1].iRemainingDurability,
			"Leave armour durability untouched by damage outside a groggy stage");

		SERVER_WORLD_ENTITY groggyBoss{};
		const uint64_t groggyDamage = CPlayerActionsChecks::Strike_ArmoredBoss(
			boss,
			armorProfile,
			useSkill,
			armorSequence,
			catalog,
			navigation,
			true,
			4000u,
			4000u,
			groggyBoss);

		tests.Require(
			groggyDamage == fullyArmoredDamage && 4000u == groggyBoss.ArmorPlates[0].iRemainingDurability &&
				4000u == groggyBoss.ArmorPlates[1].iRemainingDurability && !groggyBoss.bPendingArmorBreakReaction,
			"Ordinary skill damage still hurts Valtan while groggy without consuming bomb-only armor durability");

		SERVER_WORLD_ENTITY brokenBoss{};
		(void)CPlayerActionsChecks::Strike_ArmoredBoss(
			boss,
			armorProfile,
			useSkill,
			armorSequence,
			catalog,
			navigation,
			true,
			1u,
			4000u,
			brokenBoss);
		tests.Require(
			1u == brokenBoss.ArmorPlates[0].iRemainingDurability &&
				4000u == brokenBoss.ArmorPlates[1].iRemainingDurability && !brokenBoss.bPendingArmorBreakReaction &&
				brokenBoss.bPatternGroggy,
			"A normal skill cannot finish even a one-durability Valtan plate or close the bomb window");
	}
	{
		/* Q/W/E/R counter power is attached to a real damaging hit, unlike the
		damage-less COUNTER guard bridge. A live boss counter window publishes one
		typed edge and closes only after this Q hit overlaps its front proxy. */
		SERVER_WORLD_ENTITY counterBoss = boss;
		counterBoss.iNetEntityId = 88101u;
		counterBoss.fPositionX = 1.f;
		counterBoss.fPositionY = 0.f;
		counterBoss.fPositionZ = 0.f;
		counterBoss.fYawDegrees = -90.f;
		counterBoss.strPatternId = "VALTAN_TRIPLE_COUNTER";
		counterBoss.strPatternStageId = "COUNTER_1";
		counterBoss.strActionId = "valtan.reactive.triple-counter.first";
		counterBoss.iPatternSequence = 902u;
		counterBoss.bPatternHasCounterProxy = true;
		counterBoss.ePatternCounterProxyKind = BOSS_PATTERN_COUNTER_PROXY_KIND::BOSS_FORWARD_ARC;
		counterBoss.fPatternCounterProxyArcDegrees = 180.f;
		counterBoss.ArmorPlates.clear();
		string counterBossStatus;
		const vector<BOSS_PART_DEFINITION> noCounterParts;
		const bool initializedCounterBoss =
			CBossCombatRuntime::Initialize(counterBoss.BossCombat, noCounterParts, counterBossStatus);

		(void)CBossCombatRuntime::Set_Flag(counterBoss.BossCombat, SERVER_BOSS_COMBAT_FLAG::COUNTERABLE, true);

		const uint64_t hpBeforeBossCounter = counterBoss.iCurrentHp;
		vector<SERVER_WORLD_ENTITY> counterBossEntities{counterBoss};

		SERVER_PLAYER bossCounterPlayer{};
		bossCounterPlayer.iPlayerId = 88102u;
		bossCounterPlayer.iNetEntityId = 88103u;
		bossCounterPlayer.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		bossCounterPlayer.eStance = PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
		bossCounterPlayer.iCurrentHp = 1000u;
		bossCounterPlayer.iMaximumHp = 1000u;
		bossCounterPlayer.iCurrentResource = 1000u;
		bossCounterPlayer.iMaximumResource = 1000u;
		bossCounterPlayer.fPositionX = 0.f;
		bossCounterPlayer.fPositionY = 0.f;
		bossCounterPlayer.fPositionZ = 0.f;
		C2S_USE_SKILL bossCounterSkill{};
		bossCounterSkill.iClientSequence = 76u;
		bossCounterSkill.iSkillId = 34040u;
		bossCounterSkill.fAimX = counterBoss.fPositionX;
		bossCounterSkill.fAimZ = counterBoss.fPositionZ;
		CPlayerSkillSystem bossCounterSkills;
		const bool startedBossCounter = bossCounterSkills.Try_Start(bossCounterPlayer, bossCounterSkill, catalog, 10u);
		vector<DAMAGE_EVENT> bossCounterEvents;

		for (uint32_t tick = 11u; tick < 35u; ++tick)
		{
			bossCounterSkills.Update(
				bossCounterPlayer,
				counterBossEntities,
				catalog,
				nullptr,
				nullptr,
				1.f / 30.f,
				tick,
				bossCounterEvents);
		}

		SERVER_WORLD_ENTITY& resolvedCounterBoss = counterBossEntities.front();
		uint64_t bossCounterEventDamage = 0u;

		for (const DAMAGE_EVENT& event : bossCounterEvents)
		{
			bossCounterEventDamage += event.iAmount;
		}

		const bool publishedCounterHit = CBossCombatRuntime::Consume_PatternOutcome(
			resolvedCounterBoss,
			"valtan.reactive.triple-counter.first",
			BOSS_PATTERN_STAGE_OUTCOME::COUNTER_HIT);

		tests.Require(
			initializedCounterBoss && startedBossCounter && publishedCounterHit &&
				!CBossCombatRuntime::Has_Flag(resolvedCounterBoss.BossCombat, SERVER_BOSS_COMBAT_FLAG::COUNTERABLE) &&
				!bossCounterEvents.empty() &&
				hpBeforeBossCounter - resolvedCounterBoss.iCurrentHp == bossCounterEventDamage,
			"Publish and close a front-proxy boss counter window from a real Q skill hit");
	}
	{
		/* Make one otherwise-eligible row the only row not on cooldown, then
		mark it at its repeat limit. The same weighted evaluator must relax only
		the soft repeat reason and expose the original block plus the relaxation. */
		const auto* repeatPatterns = catalog.Find_BossPatterns("ENCOUNTER_VALTAN");
		const BOSS_PATTERN_DEFINITION* repeatPattern = nullptr;

		if (nullptr != repeatPatterns)
		{
			for (const BOSS_PATTERN_DEFINITION& candidate : *repeatPatterns)
			{
				if (BOSS_PATTERN_SELECTION::NORMAL != candidate.eSelection ||
					"VALTAN_ENTRANCE_WHIRLWIND" == candidate.strPatternId || candidate.iMinimumPhase > 1u ||
					candidate.iMaximumPhase < 1u || candidate.iMinimumHealthBar > 160u ||
					candidate.iMaximumHealthBar < 160u ||
					BOSS_PATTERN_ARMOR_REQUIREMENT::ARMORED == candidate.eArmorRequirement ||
					BOSS_PATTERN_PHASE_REQUIREMENT::PHASE_TWO == candidate.ePhaseRequirement ||
					0u == candidate.iMaximumConsecutiveUses)
				{
					continue;
				}

				const size_t sourceFamilyCount = static_cast<size_t>(CPlayerActionsChecks::Count_RepeatPatterns(
					candidate,
					repeatPatterns->begin(),
					repeatPatterns->end()));

				if (1u == sourceFamilyCount)
				{
					repeatPattern = &candidate;
					break;
				}
			}
		}

		map<PLAYER_ID, SERVER_PLAYER> repeatPlayers;
		SERVER_PLAYER repeatTarget{};
		repeatTarget.iPlayerId = 7001u;
		repeatTarget.iNetEntityId = 7002u;
		repeatTarget.iCurrentHp = 1000000u;
		repeatTarget.iMaximumHp = 1000000u;
		repeatTarget.isCombatReady = true;

		if (nullptr != repeatPattern)
		{
			repeatTarget.fPositionX = (repeatPattern->fMinimumRange + repeatPattern->fMaximumRange) * 0.5f;
		}

		repeatPlayers.emplace(repeatTarget.iPlayerId, repeatTarget);
		SERVER_WORLD_ENTITY repeatBoss{};
		repeatBoss.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		repeatBoss.eAction = SERVER_ENTITY_ACTION::IDLE;
		repeatBoss.strArchetypeId = "BOSS_VALTAN";
		repeatBoss.strEncounterId = "ENCOUNTER_VALTAN";
		repeatBoss.iCurrentHp = 60000u;
		repeatBoss.iMaximumHp = 60000u;
		repeatBoss.iMaximumHealthBars = 160u;
		repeatBoss.iLastEvaluatedHealthBar = 160u;
		repeatBoss.iPhase = 1u;
		repeatBoss.fEngageDistance = 1000.f;
		repeatBoss.bIntroPatternConsumed = true;
		repeatBoss.bScriptedPatternPlayback = true;

		if (nullptr != repeatPattern && nullptr != repeatPatterns)
		{
			repeatBoss.strLastPatternId = repeatPattern->strPatternId;
			repeatBoss.iConsecutivePatternUses = repeatPattern->iMaximumConsecutiveUses;

			for (const BOSS_PATTERN_DEFINITION& candidate : *repeatPatterns)
			{
				if (BOSS_PATTERN_SELECTION::NORMAL != candidate.eSelection ||
					candidate.strPatternId == repeatPattern->strPatternId)
				{
					continue;
				}

				SERVER_BOSS_PATTERN_COOLDOWN cooldown{};
				cooldown.iSourcePrimaryActionId = candidate.iSourcePrimaryActionId;
				cooldown.iReadyTick = 22000u;
				repeatBoss.PatternCooldowns.push_back(std::move(cooldown));
			}
		}

		vector<DAMAGE_EVENT> repeatDamageEvents;
		auto repeatBrainStorage = make_unique<CValtanBrain>();
		CValtanBrain& repeatBrain = *repeatBrainStorage;
		repeatBrain.Update(repeatBoss, repeatPlayers, catalog, navigation, 1.f / 30.f, 21000u, {}, repeatDamageEvents);

		const VALTAN_DECISION_TRACE* repeatTrace = repeatBrain.Get_LatestDecisionTrace();

		const auto repeatCandidate = nullptr == repeatTrace || nullptr == repeatPattern
										 ? VALTAN_DECISION_CANDIDATE_TRACE{}
										 : CPlayerActionsChecks::Find_Candidate(repeatTrace, repeatPattern);
		bool weightIntervalsPartition = nullptr != repeatTrace;
		uint64_t nextWeightBegin = 0u;
		size_t effectiveCandidateCount = 0u;

		if (nullptr != repeatTrace)
		{
			for (const VALTAN_DECISION_CANDIDATE_TRACE& candidate : repeatTrace->Candidates)
			{
				if (0u == candidate.iEffectiveWeight)
				{
					continue;
				}

				++effectiveCandidateCount;
				weightIntervalsPartition =
					weightIntervalsPartition && candidate.iWeightBeginInclusive == nextWeightBegin &&
					candidate.iWeightEndExclusive > candidate.iWeightBeginInclusive &&
					candidate.iWeightEndExclusive - candidate.iWeightBeginInclusive == candidate.iEffectiveWeight &&
					candidate.iWeightEndExclusive <= repeatTrace->iTotalWeight &&
					(!candidate.bSelected || (repeatTrace->iRandomTicket >= candidate.iWeightBeginInclusive &&
											  repeatTrace->iRandomTicket < candidate.iWeightEndExclusive));
				nextWeightBegin = candidate.iWeightEndExclusive;
			}

			weightIntervalsPartition = weightIntervalsPartition && 0u != effectiveCandidateCount &&
									   nextWeightBegin == repeatTrace->iTotalWeight;
		}

		tests.Require(
			nullptr != repeatPattern && nullptr != repeatTrace && weightIntervalsPartition &&
				repeatTrace->bMaximumConsecutiveRelaxed && VALTAN_DECISION_RESULT::SELECTED == repeatTrace->eResult &&
				repeatPattern->strPatternId == repeatTrace->strSelectedPatternId &&
				repeatCandidate.bSoftRepeatBlocked && repeatCandidate.bSoftRepeatRelaxed && repeatCandidate.bSelected &&
				0u != (repeatCandidate.iExclusionMask & VALTAN_EXCLUDE_SOFT_REPEAT_BLOCKED) &&
				0u != (repeatCandidate.iExclusionMask & VALTAN_EXCLUDE_SOFT_REPEAT_RELAXED),
			"Relax soft repeat avoidance and partition every effective decision weight interval before selection");

		auto traceRoomStorage = make_unique<CGameRoom>(WORLD_ID::VALTAN_ARENA);
		CGameRoom& traceRoom = *traceRoomStorage;
		SERVER_WORLD_ENTITY traceBoss = repeatBoss;
		traceBoss.iNetEntityId = 79991u;
		traceBoss.strPlacementId = "boss.valtan.decision-trace-contract";
		traceBoss.PinnedDefinitionRevision = traceRoom.m_GameplayCatalog.Get_ActiveRevision();
		traceRoom.m_WorldEntities.push_back(traceBoss);
		traceRoom.m_ValtanBrain = repeatBrain;

		if (nullptr != repeatTrace)
		{
			traceRoom.m_ValtanDecisionTraceRevision.iBossEntityId = traceBoss.iNetEntityId;
			traceRoom.m_ValtanDecisionTraceRevision.strBossPlacementId = traceBoss.strPlacementId;
			traceRoom.m_ValtanDecisionTraceRevision.iTraceSequence = repeatTrace->iTraceSequence;
			traceRoom.m_ValtanDecisionTraceRevision.DefinitionRevision = traceBoss.PinnedDefinitionRevision;
		}

		C2S_VALTAN_DECISION_TRACE_QUERY traceQuery{};
		traceQuery.iRequestSequence = 91u;
		traceQuery.strBossPlacementId = traceBoss.strPlacementId;
		S2C_VALTAN_DECISION_TRACE_RESPONSE traceResponse{};
		string traceStatus;
		CPacketWriter traceWriter;
		const bool mappedTrace = nullptr != repeatTrace &&
								 traceRoom.Build_ValtanDecisionTraceResponse(traceQuery, traceResponse, traceStatus) &&
								 VALTAN_DECISION_TRACE_QUERY_RESULT::TRACE == traceResponse.eResult &&
								 traceBoss.PinnedDefinitionRevision == traceResponse.DefinitionRevision &&
								 repeatTrace->iTraceSequence == traceResponse.Trace.iTraceSequence &&
								 repeatTrace->Candidates.size() == traceResponse.Trace.Candidates.size() &&
								 Write_Message(traceWriter, traceResponse);
		C2S_VALTAN_DECISION_TRACE_QUERY unchangedQuery = traceQuery;
		unchangedQuery.iRequestSequence = 92u;
		unchangedQuery.iAfterTraceSequence = nullptr == repeatTrace ? 0u : repeatTrace->iTraceSequence;
		S2C_VALTAN_DECISION_TRACE_RESPONSE unchangedResponse{};
		const bool mappedUnchanged =
			traceRoom.Build_ValtanDecisionTraceResponse(unchangedQuery, unchangedResponse, traceStatus) &&
			VALTAN_DECISION_TRACE_QUERY_RESULT::UNCHANGED == unchangedResponse.eResult &&
			!unchangedResponse.DefinitionRevision.Is_Valid() && 0u == unchangedResponse.Trace.iTraceSequence;
		GameplayDataRevision collectedSelectorRevision = traceBoss.PinnedDefinitionRevision;
		collectedSelectorRevision.Bytes[7] ^= 0x80u;

		if (!collectedSelectorRevision.Is_Valid() || collectedSelectorRevision == traceBoss.PinnedDefinitionRevision)
		{
			collectedSelectorRevision.Bytes[8] ^= 1u;
		}

		traceRoom.m_ValtanDecisionTraceRevision.DefinitionRevision = collectedSelectorRevision;
		S2C_VALTAN_DECISION_TRACE_RESPONSE collectedTraceResponse{};
		const bool mappedCollectedTrace =
			nullptr == traceRoom.Resolve_GameplayGeneration(collectedSelectorRevision) &&
			traceRoom.Build_ValtanDecisionTraceResponse(traceQuery, collectedTraceResponse, traceStatus) &&
			VALTAN_DECISION_TRACE_QUERY_RESULT::TRACE == collectedTraceResponse.eResult &&
			collectedSelectorRevision == collectedTraceResponse.DefinitionRevision;

		traceRoom.m_ValtanDecisionTraceRevision.DefinitionRevision = traceBoss.PinnedDefinitionRevision;
		bool rejectedUnknownExclusion = true;
		VALTAN_DECISION_TRACE* mutableTrace =
			const_cast<VALTAN_DECISION_TRACE*>(traceRoom.m_ValtanBrain.Get_LatestDecisionTrace());

		if (nullptr != mutableTrace && !mutableTrace->Candidates.empty())
		{
			const uint32_t originalMask = mutableTrace->Candidates.front().iExclusionMask;
			mutableTrace->Candidates.front().iExclusionMask |= 0x80000000u;
			S2C_VALTAN_DECISION_TRACE_RESPONSE invalidResponse{};
			rejectedUnknownExclusion =
				!traceRoom.Build_ValtanDecisionTraceResponse(traceQuery, invalidResponse, traceStatus);
			mutableTrace->Candidates.front().iExclusionMask = originalMask;
		}

		tests.Require(
			mappedTrace && mappedUnchanged && mappedCollectedTrace && rejectedUnknownExclusion,
			"Map the authoritative Valtan decision trace after selector-generation GC and fail-close unknown exclusion bits");
	}

	{
		/* Both charges use the same typed impact marker. Dash keeps the exact
		user-saved RECOVERY occurrence identity, but that animation span is now a
		Server-owned GROGGY part-damage window. */
		const auto* chargePatterns = catalog.Find_BossPatterns("ENCOUNTER_VALTAN");

		const BOSS_PATTERN_STAGE_DEFINITION* openingCharge =
			CPlayerActionsChecks::Find_ChargeStage(chargePatterns, "VALTAN_ARMOR_BREAK_OPENING");
		const BOSS_PATTERN_STAGE_DEFINITION* dashCharge =
			CPlayerActionsChecks::Find_ChargeStage(chargePatterns, "VALTAN_DASH_CHARGE");

		tests.Require(
			nullptr != openingCharge && nullptr != dashCharge && openingCharge->strStageId == "WALL_CHARGE" &&
				dashCharge->strStageId == "CHARGE",
			"Load each wall-contact charge graph into its immediate typed target");

		uint32_t chargeStageCount = 0u;
		uint32_t groggyStageCount = 0u;

		if (nullptr != chargePatterns)
		{
			for (const BOSS_PATTERN_DEFINITION& pattern : *chargePatterns)
			{
				if (pattern.strPatternId != "VALTAN_ARMOR_BREAK_OPENING" &&
					pattern.strPatternId != "VALTAN_DASH_CHARGE")
				{
					continue;
				}

				for (const BOSS_PATTERN_STAGE_DEFINITION& stage : pattern.Stages)
				{
					if (stage.bChargeImpact)
					{
						++chargeStageCount;
					}

					if (BOSS_PATTERN_STAGE_KIND::GROGGY == stage.eStageKind)
					{
						++groggyStageCount;
					}
				}
			}
		}

		tests.Require(
			2u == chargeStageCount && 2u == groggyStageCount,
			"Open a typed GROGGY window after each Valtan charge graph");

		/* Dash remains a repeatable weighted attack. Its saved start/loop/end
		composition owns the damage window and the event-entered GROGGY stage. */
		const BOSS_PATTERN_DEFINITION* dashPattern = nullptr;
		const BOSS_PATTERN_STAGE_DEFINITION* dashGroggy = nullptr;
		const BOSS_PATTERN_DEFINITION* partBreakPattern = nullptr;

		if (nullptr != chargePatterns)
		{
			for (const BOSS_PATTERN_DEFINITION& pattern : *chargePatterns)
			{
				if (pattern.strPatternId == "VALTAN_DASH_CHARGE")
				{
					dashPattern = &pattern;

					if (pattern.Stages.size() > 2u)
					{
						dashGroggy = &pattern.Stages[2];
					}
				}
				else if (pattern.strPatternId == "VALTAN_PART_BREAK")
				{
					partBreakPattern = &pattern;
				}
			}
		}

		tests.Require(
			nullptr != dashPattern && BOSS_PATTERN_SELECTION::NORMAL == dashPattern->eSelection &&
				0u != dashPattern->iSelectionWeight && dashPattern->fMaximumRange > 0.f,
			"Keep Dash Charge a repeatable weighted pattern with travel distance");
		tests.Require(
			nullptr != dashPattern && 3u == dashPattern->Stages.size() && nullptr != dashCharge &&
				&dashPattern->Stages[1] == dashCharge && nullptr != dashGroggy &&
				&dashPattern->Stages[2] == dashGroggy && nullptr != partBreakPattern &&
				2u == partBreakPattern->Stages.size() &&
				BOSS_PATTERN_SELECTION::TEST_ONLY == partBreakPattern->eSelection &&
				BOSS_PATTERN_TARGET_POLICY::NONE == partBreakPattern->eTargetPolicy &&
				BOSS_PATTERN_AIM_POLICY::NONE == partBreakPattern->eAimPolicy &&
				420604u == dashPattern->iSourcePrimaryActionId &&
				BOSS_PATTERN_TARGET_POLICY::LOCK_NEAREST_ON_START == dashPattern->eTargetPolicy &&
				BOSS_PATTERN_AIM_POLICY::LOCK_FACING_ON_START == dashPattern->eAimPolicy &&
				BOSS_PATTERN_STAGE_KIND::WINDUP == dashPattern->Stages[0].eStageKind &&
				3650u == dashPattern->Stages[0].iDurationMs &&
				BOSS_PATTERN_HIT_SHAPE::NONE == dashPattern->Stages[0].eHitShape &&
				0u == dashPattern->Stages[0].iHitCount &&
				BOSS_PATTERN_STAGE_MOTION_KIND::NONE == dashPattern->Stages[0].Motion.eKind &&
				1500u == dashCharge->iDurationMs && BOSS_PATTERN_HIT_SHAPE::BOX == dashCharge->eHitShape &&
				std::abs(dashCharge->fHitLength - 10.f) < 1.0e-6f &&
				std::abs(dashCharge->fHitHalfWidth - 2.5f) < 1.0e-6f && 1u == dashCharge->iHitCount &&
				0u == dashCharge->iHitDelayMs && dashCharge->HitOffsetsMs.empty() &&
				"damage.valtan.dash-charge" == dashCharge->strDamageProfileId &&
				std::abs(dashCharge->fPushRangeM - 2.f) < 1.0e-6f && 150u == dashCharge->iPushMs &&
				dashCharge->bKnockdown && 1000u == dashCharge->iDownMs && dashCharge->bChargeImpact &&
				BOSS_PATTERN_STAGE_MOTION_KIND::FORWARD == dashCharge->Motion.eKind &&
				std::abs(dashCharge->Motion.fDistance - 20.f) < 1.0e-6f &&
				BOSS_PATTERN_STAGE_KIND::GROGGY == dashGroggy->eStageKind && 6833u == dashGroggy->iDurationMs &&
				BOSS_PATTERN_HIT_SHAPE::NONE == dashGroggy->eHitShape && 0u == dashGroggy->iHitCount &&
				BOSS_PATTERN_STAGE_MOTION_KIND::NONE == dashGroggy->Motion.eKind &&
				BOSS_PATTERN_PART_DAMAGE_POLICY::DESTROY_FIRST_ELIGIBLE == dashGroggy->ePartDamagePolicy &&
				2u == dashGroggy->Actions.size() &&
				CPlayerActionsChecks::Has_DashGroggyFlag(*dashGroggy, BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER, 1u) &&
				CPlayerActionsChecks::Has_DashGroggyFlag(*dashGroggy, BOSS_PATTERN_STAGE_ACTION_TRIGGER::EXIT, 0u) &&
				BOSS_PATTERN_STAGE_KIND::PART_BREAK == partBreakPattern->Stages[0].eStageKind &&
				1800u == partBreakPattern->Stages[0].iDurationMs &&
				BOSS_PATTERN_STAGE_KIND::RECOVERY == partBreakPattern->Stages[1].eStageKind &&
				5183u == partBreakPattern->Stages[1].iDurationMs,
			"Keep Dash Charge and saved GROGGY in one graph, then play the complete 6983ms Part Break reaction and recovery chain");
		tests.Require(
			nullptr != dashPattern && 2u == dashPattern->Stages[1].Branches.size() &&
				CPlayerActionsChecks::Has_DashBranch(
					dashPattern->Stages[1],
					BOSS_PATTERN_STAGE_OUTCOME::WALL_CONTACT,
					"valtan.attack.dash-charge.recovery") &&
				CPlayerActionsChecks::Has_DashBranch(dashPattern->Stages[1], BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT, "") &&
				nullptr != dashGroggy && 2u == dashGroggy->Branches.size() &&
				CPlayerActionsChecks::Has_PatternFollowup(
					*dashGroggy,
					BOSS_PATTERN_STAGE_OUTCOME::PART_DESTROYED,
					"VALTAN_PART_BREAK") &&
				CPlayerActionsChecks::Has_DashBranch(*dashGroggy, BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT, "") &&
				/* The publisher writes the ordered fallthrough of a stage without
			   authored branches as one explicit TIMEOUT row: PART_BREAK -> its
			   recovery, and the recovery -> terminal. */
				1u == partBreakPattern->Stages[0].Branches.size() &&
				CPlayerActionsChecks::Has_DashBranch(
					partBreakPattern->Stages[0],
					BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
					"valtan.reaction.part-break.recovery") &&
				1u == partBreakPattern->Stages[1].Branches.size() &&
				CPlayerActionsChecks::Has_DashBranch(
					partBreakPattern->Stages[1],
					BOSS_PATTERN_STAGE_OUTCOME::TIMEOUT,
					""),
			"Enter same-pattern Dash GROGGY and interrupt it only on a typed part-destroyed edge");
	}

	{
		/* A plate coming off is its own beat: the boss plays the source's
		part-destruction reaction instead of the ordinary recovery. The clock must
		never reach that stage, or a charge that hit nothing would play it too. */
		const auto* reactionPatterns = catalog.Find_BossPatterns("ENCOUNTER_VALTAN");
		uint32_t partBreakStageCount = 0u;
		bool everyPartBreakHasExpectedTail = true;
		bool everyChargePatternHasExpectedReaction = true;

		if (nullptr != reactionPatterns)
		{
			for (const BOSS_PATTERN_DEFINITION& pattern : *reactionPatterns)
			{
				uint32_t patternPartBreaks = 0u;
				bool hasCharge = false;

				for (size_t index = 0; index < pattern.Stages.size(); ++index)
				{
					if (pattern.Stages[index].bChargeImpact)
					{
						hasCharge = true;
					}

					if (BOSS_PATTERN_STAGE_KIND::PART_BREAK != pattern.Stages[index].eStageKind)
					{
						continue;
					}

					++patternPartBreaks;
					++partBreakStageCount;

					const bool exactSplitReaction =
						"VALTAN_PART_BREAK" == pattern.strPatternId && index + 2u == pattern.Stages.size() &&
						BOSS_PATTERN_STAGE_KIND::RECOVERY == pattern.Stages[index + 1u].eStageKind &&
						"PART_BREAK_RECOVERY" == pattern.Stages[index + 1u].strStageId &&
						5183u == pattern.Stages[index + 1u].iDurationMs;

					if (!exactSplitReaction && index + 1u != pattern.Stages.size())
					{
						everyPartBreakHasExpectedTail = false;
					}
				}

				if (hasCharge)
				{
					const uint32_t expected = "VALTAN_ARMOR_BREAK_OPENING" == pattern.strPatternId ? 1u : 0u;

					if (expected != patternPartBreaks)
					{
						everyChargePatternHasExpectedReaction = false;
					}
				}
			}
		}

		tests.Require(
			2u == partBreakStageCount && everyPartBreakHasExpectedTail && everyChargePatternHasExpectedReaction,
			"Keep the opening reaction local and give the Dash reaction one exact recovery tail");
		tests.Require(
			Is_EventEnteredStage(BOSS_PATTERN_STAGE_KIND::GROGGY) &&
				Is_EventEnteredStage(BOSS_PATTERN_STAGE_KIND::PART_BREAK) &&
				!Is_EventEnteredStage(BOSS_PATTERN_STAGE_KIND::WINDUP) &&
				!Is_EventEnteredStage(BOSS_PATTERN_STAGE_KIND::ACTIVE) &&
				!Is_EventEnteredStage(BOSS_PATTERN_STAGE_KIND::RECOVERY),
			"Keep only stun and part-break reaction stages event-entered; recovery advances on the pattern clock");
	}

	{
		/* A weighted pattern can require an armour state, and only a weighted one:
		a scripted health-bar mechanic gated on armour would silently vanish from a
		fight that depends on it. */
		const auto* gatePatterns = catalog.Find_BossPatterns("ENCOUNTER_VALTAN");
		const BOSS_PATTERN_DEFINITION* dashPattern = nullptr;
		bool everyScriptedPatternIsUngated = true;
		uint32_t gatedCount = 0u;

		if (nullptr != gatePatterns)
		{
			for (const BOSS_PATTERN_DEFINITION& pattern : *gatePatterns)
			{
				if (BOSS_PATTERN_ARMOR_REQUIREMENT::ANY != pattern.eArmorRequirement)
				{
					++gatedCount;

					if (BOSS_PATTERN_SELECTION::NORMAL != pattern.eSelection)
					{
						everyScriptedPatternIsUngated = false;
					}
				}

				if (pattern.strPatternId == "VALTAN_DASH_CHARGE")
				{
					dashPattern = &pattern;
				}
			}
		}

		tests.Require(
			nullptr != dashPattern && BOSS_PATTERN_ARMOR_REQUIREMENT::ARMORED == dashPattern->eArmorRequirement &&
				1u == gatedCount && everyScriptedPatternIsUngated,
			"Offer the armour-opening dash only while a plate is still on");

		/* The gate reads live plate state, so the same boss stops meeting an
		ARMORED requirement the moment its last plate breaks, and a boss that
		wears no plates at all reads as stripped rather than as armoured. */
		SERVER_WORLD_ENTITY gateBoss{};
		gateBoss.eKind = WORLD_BOOTSTRAP_KIND::BOSS;
		gateBoss.strArchetypeId = "BOSS_VALTAN";
		gateBoss.strEncounterId = "ENCOUNTER_VALTAN";

		const BOSS_RUNTIME_PROFILE* gateProfile = catalog.Find_Boss("BOSS_VALTAN");

		if (nullptr != gateProfile)
		{
			for (const BOSS_ARMOR_PLATE& plate : gateProfile->ArmorPlates)
			{
				SERVER_BOSS_ARMOR_PLATE_STATE state{};
				state.iPlateIndex = plate.iPlateIndex;
				state.iDefense = plate.iDefense;
				state.iRemainingDurability = plate.iDurability;
				gateBoss.ArmorPlates.push_back(state);
			}
		}

		SERVER_WORLD_ENTITY halfGateBoss = gateBoss;
		halfGateBoss.ArmorPlates[0].iRemainingDurability = 0u;
		SERVER_WORLD_ENTITY strippedGateBoss = gateBoss;

		for (SERVER_BOSS_ARMOR_PLATE_STATE& plate : strippedGateBoss.ArmorPlates)
		{
			plate.iRemainingDurability = 0u;
		}

		SERVER_WORLD_ENTITY plainGateBoss = gateBoss;
		plainGateBoss.ArmorPlates.clear();
		using ARMOR_REQUIREMENT = BOSS_PATTERN_ARMOR_REQUIREMENT;
		tests.Require(
			2u == gateBoss.ArmorPlates.size() &&
				CValtanBrain::Is_ArmorRequirementMet(gateBoss, ARMOR_REQUIREMENT::ARMORED) &&
				CValtanBrain::Is_ArmorRequirementMet(halfGateBoss, ARMOR_REQUIREMENT::ARMORED) &&
				!CValtanBrain::Is_ArmorRequirementMet(strippedGateBoss, ARMOR_REQUIREMENT::ARMORED) &&
				!CValtanBrain::Is_ArmorRequirementMet(plainGateBoss, ARMOR_REQUIREMENT::ARMORED),
			"Meet an ARMORED requirement only while some plate is still on");
		tests.Require(
			!CValtanBrain::Is_ArmorRequirementMet(gateBoss, ARMOR_REQUIREMENT::STRIPPED) &&
				CValtanBrain::Is_ArmorRequirementMet(strippedGateBoss, ARMOR_REQUIREMENT::STRIPPED) &&
				CValtanBrain::Is_ArmorRequirementMet(plainGateBoss, ARMOR_REQUIREMENT::STRIPPED) &&
				CValtanBrain::Is_ArmorRequirementMet(gateBoss, ARMOR_REQUIREMENT::ANY) &&
				CValtanBrain::Is_ArmorRequirementMet(strippedGateBoss, ARMOR_REQUIREMENT::ANY),
			"Read a boss with no plate left, and one with none authored, as stripped");
		SERVER_WORLD_ENTITY phaseOneBoss{};
		phaseOneBoss.iPhase = 1u;
		SERVER_WORLD_ENTITY phaseTwoBoss{};
		phaseTwoBoss.iPhase = 2u;
		using PHASE_REQUIREMENT = BOSS_PATTERN_PHASE_REQUIREMENT;
		tests.Require(
			CValtanBrain::Is_PhaseRequirementMet(phaseOneBoss, PHASE_REQUIREMENT::PHASE_ONE) &&
				!CValtanBrain::Is_PhaseRequirementMet(phaseOneBoss, PHASE_REQUIREMENT::PHASE_TWO) &&
				!CValtanBrain::Is_PhaseRequirementMet(phaseTwoBoss, PHASE_REQUIREMENT::PHASE_ONE) &&
				CValtanBrain::Is_PhaseRequirementMet(phaseTwoBoss, PHASE_REQUIREMENT::PHASE_TWO) &&
				CValtanBrain::Is_PhaseRequirementMet(phaseOneBoss, PHASE_REQUIREMENT::ANY) &&
				CValtanBrain::Is_PhaseRequirementMet(phaseTwoBoss, PHASE_REQUIREMENT::ANY),
			"Offer a phase-gated pattern only in the phase it names");

		/* Valtan carries no duplicate percent threshold. Exactly one typed edge
		on the 109 central IMPACT owns the phase-two transition. */
		const BOSS_RUNTIME_PROFILE* thresholdProfile = catalog.Find_Boss("BOSS_VALTAN");
		const auto* thresholdPatterns = catalog.Find_BossPatterns("ENCOUNTER_VALTAN");
		uint32_t transitionBar = 0u;
		size_t phaseActionCount = 0u;
		bool exactPhaseAction = false;

		if (nullptr != thresholdPatterns)
		{
			for (const BOSS_PATTERN_DEFINITION& pattern : *thresholdPatterns)
			{
				if (pattern.strPatternId == "VALTAN_ARENA_BREAK_109")
				{
					transitionBar = pattern.iTriggerHealthBar;

					for (const BOSS_PATTERN_STAGE_DEFINITION& stage : pattern.Stages)
					{
						for (const BOSS_PATTERN_STAGE_ACTION& action : stage.Actions)
						{
							if (BOSS_PATTERN_STAGE_ACTION_KIND::SET_GAMEPLAY_PHASE != action.eKind)
							{
								continue;
							}

							++phaseActionCount;
							exactPhaseAction = "IMPACT" == stage.strStageId &&
											   "valtan.mechanic.arena-break-109.impact" == stage.strActionId &&
											   BOSS_PATTERN_STAGE_ACTION_TRIGGER::ENTER == action.eTrigger &&
											   "boss.phase.gameplay" == action.strTargetId && 2u == action.iValue &&
											   0u == action.iDurationMs;
						}
					}
				}
			}
		}

		tests.Require(
			nullptr != thresholdProfile &&
				BOSS_PHASE_POLICY_KIND::AUTHORED_PATTERN_EVENT == thresholdProfile->PhasePolicy.eKind &&
				0u == thresholdProfile->PhasePolicy.iThresholdPercent && 109u == transitionBar &&
				1u == phaseActionCount && exactPhaseAction,
			"Advance Valtan to phase two only on 109 IMPACT ENTER");

		/* The wipe and both authored terrain-destruction tests are protected
		while they run. The wipe still fires on the bar its own name carries. */
		const BOSS_PATTERN_DEFINITION* wipePattern = nullptr;
		const BOSS_PATTERN_DEFINITION* terrainThreePattern = nullptr;
		const BOSS_PATTERN_DEFINITION* terrainNinePattern = nullptr;
		uint32_t invulnerableCount = 0u;

		if (nullptr != thresholdPatterns)
		{
			for (const BOSS_PATTERN_DEFINITION& pattern : *thresholdPatterns)
			{
				if (pattern.bInvulnerableWhileRunning)
				{
					++invulnerableCount;
				}

				if (pattern.strPatternId == "VALTAN_FLOOR_WIPE_130")
				{
					wipePattern = &pattern;
				}
				else if (pattern.strPatternId == "VALTAN_TERRAIN_DESTRUCTION_3_OCLOCK")
				{
					terrainThreePattern = &pattern;
				}
				else if (pattern.strPatternId == "VALTAN_TERRAIN_DESTRUCTION_9_OCLOCK")
				{
					terrainNinePattern = &pattern;
				}
			}
		}

		tests.Require(
			nullptr != wipePattern && wipePattern->bInvulnerableWhileRunning && nullptr != terrainThreePattern &&
				terrainThreePattern->bInvulnerableWhileRunning && nullptr != terrainNinePattern &&
				terrainNinePattern->bInvulnerableWhileRunning && 130u == wipePattern->iTriggerHealthBar &&
				4u == invulnerableCount,
			"Protect the entrance camera gate, 130-bar wipe, and both terrain-destruction tests");

		/* Its second smash is arena wide and lethal to any authored player pool,
		which is what makes it a wipe rather than a large hit. */
		const uint32_t wipeRate = catalog.Find_DamageRatePercent("damage.valtan.omnidirectional-wipe-130");
		const BOSS_RUNTIME_PROFILE* wipeBoss = catalog.Find_Boss("BOSS_VALTAN");
		uint32_t toughestPlayerHp = 0u;

		for (const CHARACTER_CLASS_ID characterClass :
			 {CHARACTER_CLASS_ID::LANCE_MASTER,
			  CHARACTER_CLASS_ID::GUNSLINGER,
			  CHARACTER_CLASS_ID::SLAYER,
			  CHARACTER_CLASS_ID::ARTIST,
			  CHARACTER_CLASS_ID::DIMENSIONMASTER})
		{
			const PLAYER_RUNTIME_PROFILE* playerProfile = catalog.Find_Player(characterClass);

			if (nullptr != playerProfile)
			{
				toughestPlayerHp = (std::max)(toughestPlayerHp, playerProfile->iMaximumHp);
			}
		}

		const BOSS_PATTERN_STAGE_DEFINITION* wipeSmash = nullptr;

		if (nullptr != wipePattern)
		{
			for (const BOSS_PATTERN_STAGE_DEFINITION& stage : wipePattern->Stages)
			{
				if (stage.strDamageProfileId == "damage.valtan.omnidirectional-wipe-130")
				{
					wipeSmash = &stage;
				}
			}
		}

		tests.Require(
			nullptr != wipeBoss && nullptr != wipeSmash && 0u != wipeRate && 0u != toughestPlayerHp &&
				BOSS_PATTERN_HIT_SHAPE::CIRCLE == wipeSmash->eHitShape && wipeSmash->fHitOuterRadius >= 100.f &&
				CGameplayCatalog::Resolve_Damage(wipeBoss->iAttackPower, wipeRate) > toughestPlayerHp,
			"Reach the whole arena with a wipe hit that outdamages the toughest player pool");
	}
	{
		SERVER_PLAYER missPlayer{};
		missPlayer.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		missPlayer.eStance = PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
		missPlayer.iCurrentResource = 1000;
		missPlayer.iMaximumResource = 1000;
		missPlayer.fPositionX = 151.f;
		missPlayer.fPositionY = 22.97f;
		missPlayer.fPositionZ = -129.f;
		vector<SERVER_WORLD_ENTITY> behindEntities{boss};
		behindEntities[0].fPositionZ = missPlayer.fPositionZ - 3.5f;
		C2S_USE_SKILL forwardSkill = useSkill;
		forwardSkill.iClientSequence = 3;
		CPlayerSkillSystem missSkills;
		vector<DAMAGE_EVENT> missEvents;
		tests.Require(
			missSkills.Try_Start(missPlayer, forwardSkill, catalog, 100),
			"Approve skill aimed away from the target behind the caster");

		for (uint32_t tick = 101; tick < 160; ++tick)
		{
			missSkills.Update(missPlayer, behindEntities, catalog, &navigation, nullptr, 1.f / 30.f, tick, missEvents);
		}

		tests.Require(
			10000u == behindEntities[0].iCurrentHp && missEvents.empty(),
			"Leave a target outside the authored hit shape untouched");
	}
	{
		/* Knockback: only hits the source authored with a push move a monster,
		scaled by its profile; the slide runs over the hit's own push window,
		a zero-scale monster never moves, and a wall ends the slide early. */

		/* 34540 (short spear Q) is authored push=130 ms, pushr=1.0 m on its one
		hit; 34120's three hits are authored push=0. */
		const PLAYER_SKILL_DEFINITION* pushSkill = catalog.Find_Skill(34540);
		tests.Require(
			nullptr != pushSkill &&
				1 ==
					ranges::count(pushSkill->Hits.begin(), pushSkill->Hits.end(), 1u, &PLAYER_SKILL_HIT::iResultKind) &&
				130u == pushSkill->Hits[0].iPushMs && std::fabs(pushSkill->Hits[0].fPushRange - 1.f) < 0.0001f &&
				nullptr != talonStrike && 0u == talonStrike->Hits[0].iPushMs && 0.f == talonStrike->Hits[0].fPushRange,
			"Load the authored push window and range per hit shape from the gameplay bootstrap");

		vector<SERVER_WORLD_ENTITY> unpushed{CPlayerActionsChecks::Make_Monster(boss, 1.f)};
		vector<DAMAGE_EVENT> unpushedEvents;
		const bool unpushedStarted = CPlayerActionsChecks::Hit_With(
			useSkill,
			catalog,
			navigation,
			34120,
			PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR,
			unpushed,
			unpushedEvents);

		tests.Require(
			unpushedStarted && !unpushedEvents.empty() && 0.f == unpushed[0].fKnockbackRemainingSeconds,
			"Leave a monster unmoved by hits the source authored without a push");

		vector<SERVER_WORLD_ENTITY> pushed{CPlayerActionsChecks::Make_Monster(boss, 1.f)};
		vector<DAMAGE_EVENT> pushedEvents;
		const bool pushedStarted = CPlayerActionsChecks::Hit_With(
			useSkill,
			catalog,
			navigation,
			34540,
			PLAYER_STANCE_ID::LANCE_MASTER_SHORT_SPEAR,
			pushed,
			pushedEvents);

		tests.Require(
			pushedStarted && !pushedEvents.empty() &&
				std::fabs(pushed[0].fKnockbackRemainingSeconds - 0.13f) < 0.0001f &&
				std::fabs(pushed[0].fKnockbackDirectionX) < 0.001f && pushed[0].fKnockbackDirectionZ > 0.999f,
			"Arm a knockback away from the attacker on an authored push hit");

		const float startX = pushed[0].fPositionX;
		const float startZ = pushed[0].fPositionZ;
		uint32_t knockbackTicks = 0;

		while (CMonsterBrain::Advance_Knockback(pushed[0], navigation, 1.f / 30.f))
		{
			++knockbackTicks;

			if (knockbackTicks > 30u)
			{
				break;
			}
		}

		tests.Require(
			4u == knockbackTicks && 0.f == pushed[0].fKnockbackRemainingSeconds &&
				std::fabs(pushed[0].fPositionX - startX) < 0.01f &&
				std::fabs((pushed[0].fPositionZ - startZ) - 1.f) < 0.01f &&
				SERVER_ENTITY_ACTION::IDLE == pushed[0].eAction,
			"Slide the monster the authored push range over the push window and stop");

		vector<SERVER_WORLD_ENTITY> immune{CPlayerActionsChecks::Make_Monster(boss, 0.f)};
		vector<DAMAGE_EVENT> immuneEvents;
		const bool immuneStarted = CPlayerActionsChecks::Hit_With(
			useSkill,
			catalog,
			navigation,
			34540,
			PLAYER_STANCE_ID::LANCE_MASTER_SHORT_SPEAR,
			immune,
			immuneEvents);

		tests.Require(
			immuneStarted && !immuneEvents.empty() && 0.f == immune[0].fKnockbackRemainingSeconds &&
				!CMonsterBrain::Advance_Knockback(immune[0], navigation, 1.f / 30.f) && 151.f == immune[0].fPositionX &&
				-127.5f == immune[0].fPositionZ,
			"Leave a zero-scale monster in place when an authored push hit lands");

		SERVER_WORLD_ENTITY walled = CPlayerActionsChecks::Make_Monster(boss, 1.f);
		walled.fPositionX = lastWalkableX - navCellSize * 0.5f;
		walled.fPositionZ = boundaryProbeZ;
		walled.fKnockbackDirectionX = 1.f;
		walled.fKnockbackDirectionZ = 0.f;
		walled.fKnockbackSpeed = 4.f / 0.13f;
		walled.fKnockbackRemainingSeconds = 0.13f;
		uint32_t walledTicks = 0;

		while (CMonsterBrain::Advance_Knockback(walled, navigation, 1.f / 30.f))
		{
			++walledTicks;

			if (walledTicks > 30u)
			{
				break;
			}
		}

		SERVER_NAV_POINT walledPoint{};
		tests.Require(
			walledTicks >= 1u && walledTicks < 5u && 0.f == walled.fKnockbackRemainingSeconds &&
				walled.fPositionX < firstBlockedX &&
				navigation.Sample_Position(walled.fPositionX, walled.fPositionZ, walledPoint),
			"Stop a knockback at the non-walkable boundary and end the window");
	}
	{
		/* Player hit reaction: an authored boss/monster push arms away from the
		hit source over its own window, a negative range pulls toward it, a
		FallDown hit holds KNOCKDOWN until downMs, a running window never
		re-arms, and no command passes while the player is down. */
		SERVER_PLAYER victim{};
		victim.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		victim.eStance = PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
		victim.iCurrentHp = 5000;
		victim.iMaximumHp = 5000;
		victim.iCurrentResource = 1000;
		victim.iMaximumResource = 1000;
		victim.fPositionX = 10.f;
		victim.fPositionZ = 5.f;
		CPlayerSkillSystem::Arm_PlayerHitReaction(victim, 10.f, 3.f, 2.f, 242u, false, 0u, 300u);
		tests.Require(
			victim.fKnockbackDirectionZ > 0.999f && std::fabs(victim.fKnockbackDirectionX) < 0.001f &&
				std::fabs(victim.fKnockbackRemainingSeconds - 0.242f) < 0.0001f &&
				std::fabs(victim.fKnockbackSpeed - 2.f / 0.242f) < 0.001f &&
				PLAYER_ACTION_STATE::KNOCKDOWN == victim.eAction && victim.iKnockdownEndTick > 300u,
			"Arm a player push with a replicated down pose through movement and recovery");
		CPlayerSkillSystem::Arm_PlayerHitReaction(victim, 10.f, 7.f, 2.f, 242u, true, 2000u, 301u);
		tests.Require(
			victim.fKnockbackDirectionZ > 0.999f && PLAYER_ACTION_STATE::KNOCKDOWN == victim.eAction,
			"Keep a running push window from being re-armed by a second hit");
		victim.fKnockbackRemainingSeconds = 0.f;
		victim.fKnockbackSpeed = 0.f;
		victim.eAction = PLAYER_ACTION_STATE::NONE;
		victim.iKnockdownEndTick = 0u;
		CPlayerSkillSystem::Arm_PlayerHitReaction(victim, 10.f, 3.f, -2.4f, 97u, true, 2000u, 310u);
		tests.Require(
			victim.fKnockbackDirectionZ < -0.999f && std::fabs(victim.fKnockbackSpeed - 2.4f / 0.097f) < 0.001f &&
				PLAYER_ACTION_STATE::KNOCKDOWN == victim.eAction && 310u == victim.iActionStartTick &&
				370u == victim.iKnockdownEndTick && LostArk::Shared::INVALID_SKILL_ID == victim.iCurrentSkillId,
			"Pull the player toward the hit source and hold the authored knockdown");
		C2S_USE_SKILL downSkill{};
		downSkill.iClientSequence = 9;
		downSkill.iSkillId = 34120;
		downSkill.fAimX = 10.f;
		downSkill.fAimZ = 50.f;
		CPlayerSkillSystem downSkills;
		tests.Require(
			!downSkills.Try_Start(victim, downSkill, catalog, 315u),
			"Reject a skill command while the player is knocked down");

		const PLAYER_SKILL_DEFINITION* standup = catalog.Find_Skill(34030);
		tests.Require(
			nullptr != standup && PLAYER_SKILL_KIND::STANDUP == standup->eSkillKind && 3000u == standup->iCooldownMs &&
				!standup->RootMotion.empty() && standup->RootMotion.back().fForward > 3.5f,
			"Load the official stand-up skill with its rolling root motion");
		C2S_USE_SKILL standupCommand{};
		standupCommand.iClientSequence = 10;
		standupCommand.iSkillId = 34030;
		standupCommand.fAimX = victim.fPositionX;
		standupCommand.fAimZ = victim.fPositionZ - 5.f;
		tests.Require(
			downSkills.Try_Start(victim, standupCommand, catalog, 320u) &&
				PLAYER_ACTION_STATE::SKILL == victim.eAction && 34030u == victim.iCurrentSkillId &&
				0u == victim.iComboStage && 0u == victim.iKnockdownEndTick && 0.f == victim.fKnockbackRemainingSeconds,
			"Stand the knocked-down player up through the STANDUP skill");

		SERVER_PLAYER standing{};
		standing.eCharacterClass = CHARACTER_CLASS_ID::LANCE_MASTER;
		standing.eStance = PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
		standing.iCurrentHp = 5000;
		standing.iMaximumHp = 5000;
		standing.iCurrentResource = 1000;
		standing.iMaximumResource = 1000;
		C2S_USE_SKILL standingStandup = standupCommand;
		standingStandup.iClientSequence = 1;
		CPlayerSkillSystem standingSkills;
		tests.Require(
			!standingSkills.Try_Start(standing, standingStandup, catalog, 330u),
			"Reject the STANDUP skill while the player is on its feet");

		victim.eAction = PLAYER_ACTION_STATE::NONE;
		victim.iCurrentSkillId = LostArk::Shared::INVALID_SKILL_ID;
		CPlayerSkillSystem::Arm_PlayerHitReaction(victim, 10.f, 3.f, 2.f, 242u, true, 2000u, 330u);
		tests.Require(
			PLAYER_ACTION_STATE::NONE == victim.eAction && 0.f == victim.fKnockbackRemainingSeconds &&
				380u == victim.iHitReactionGraceEndTick,
			"Hold the get-up grace so a hit cannot chain a second knockdown");
		CPlayerSkillSystem::Arm_PlayerHitReaction(victim, 10.f, 3.f, 2.f, 242u, true, 2000u, 385u);
		// 기상 보호 시간이 지난 뒤 같은 피격을 다시 준다.
		// 보호 중 반응을 막는 동작이 맞더라도 보호가 끝난 뒤 넉다운을 영구히 막는 구현은 실패한다.
		tests.Require(
			PLAYER_ACTION_STATE::KNOCKDOWN == victim.eAction && victim.fKnockbackRemainingSeconds > 0.f,
			"Arm the hit reaction again once the get-up grace has passed");

		const auto* valtanPatterns = catalog.Find_BossPatterns("ENCOUNTER_VALTAN");
		const BOSS_PATTERN_DEFINITION* swing = nullptr;
		const BOSS_PATTERN_DEFINITION* roar = nullptr;

		if (nullptr != valtanPatterns)
		{
			for (const BOSS_PATTERN_DEFINITION& pattern : *valtanPatterns)
			{
				if ("VALTAN_SWING" == pattern.strPatternId)
				{
					swing = &pattern;
				}

				if ("VALTAN_IMPRISON_ROAR" == pattern.strPatternId)
				{
					roar = &pattern;
				}
			}
		}

		const BOSS_PATTERN_STAGE_DEFINITION* swingHit = CPlayerActionsChecks::Find_ActivePush(swing);
		const BOSS_PATTERN_STAGE_DEFINITION* roarHit = CPlayerActionsChecks::Find_ActivePush(roar);
		tests.Require(
			nullptr != swingHit && nullptr != roarHit && std::fabs(swingHit->fPushRangeM - 2.f) < 0.0001f &&
				242u == swingHit->iPushMs && swingHit->bKnockdown && 2000u == swingHit->iDownMs &&
				roarHit->fPushRangeM < 0.f && roarHit->bKnockdown,
			"Load the official swing push and the imprison-roar pull from the encounter");
	}
	{
		/* Projectiles: the Artist tiger (31490, official 314900) is a missile
		that leaves the caster 1147 ms in, runs 11 m at 6.5 m/s and carries a
		1.5 x 2.5 m box; the DimensionMaster nail (2050100, 20501001) is a
		fixed area that stands 0.8 m in front of the caster (AreaOrigin 0,
		AreaOffsetX 80) and fires its 1 m circle the moment it appears. */
		const PLAYER_SKILL_DEFINITION* tigerSkill = catalog.Find_Skill(31490);

		tests.Require(
			nullptr != tigerSkill && 1u == tigerSkill->Projectiles.size() &&
				PLAYER_PROJECTILE_KIND::MISSILE == tigerSkill->Projectiles[0].eKind &&
				1147u == tigerSkill->Projectiles[0].iTimeMs &&
				std::fabs(tigerSkill->Projectiles[0].fSpeed - 6.5f) < 0.001f &&
				std::fabs(tigerSkill->Projectiles[0].fMaxDistance - 11.f) < 0.001f &&
				3000u == tigerSkill->Projectiles[0].iLifeMs &&
				1 == CPlayerActionsChecks::Count_Hits2(
						 tigerSkill->Projectiles[0].Hits.begin(),
						 tigerSkill->Projectiles[0].Hits.end()) &&
				tigerSkill->Projectiles[0].Hits[0].isContact && 2u == tigerSkill->Projectiles[0].Hits[0].Hit.iAreaType,
			"Load the authored missile definition of a skill from the gameplay bootstrap");

		/* The missile reaches a target eight metres away when its authored
		forward box first overlaps the current profile body, not a retired radius. */
		SERVER_PLAYER tigerCaster = CPlayerActionsChecks::Make_Artist();
		vector<SERVER_WORLD_ENTITY> tigerTargets{CPlayerActionsChecks::Make_TargetAt(boss, 8.f)};
		C2S_USE_SKILL tigerCommand{};
		tigerCommand.iClientSequence = 1;
		tigerCommand.iSkillId = 31490;
		tigerCommand.fAimX = tigerCaster.fPositionX;
		tigerCommand.fAimZ = tigerCaster.fPositionZ + 8.f;
		CPlayerSkillSystem tigerSkills;
		vector<DAMAGE_EVENT> tigerEvents;
		tests.Require(
			tigerSkills.Try_Start(tigerCaster, tigerCommand, catalog, 10),
			"Approve the tiger skill aimed past a distant target");
		uint32_t firstHitTick = 0;

		for (uint32_t tick = 11; tick < 200; ++tick)
		{
			tigerSkills.Update(tigerCaster, tigerTargets, catalog, &navigation, nullptr, 1.f / 30.f, tick, tigerEvents);

			if (0u == firstHitTick && !tigerEvents.empty())
			{
				firstHitTick = tick;
			}

			if (tick == 50u)
			{
				tests.Require(
					tigerEvents.empty() && 1u == tigerCaster.Projectiles.size(),
					"Spawn the missile at its authored time and land nothing before it arrives");
			}
		}

		const PLAYER_SKILL_PROJECTILE& tigerProjectile = tigerSkill->Projectiles[0];
		constexpr uint32_t tigerTickRate = 30u;
		const float tigerContactDistance = 8.f - boss.fCollisionRadius - tigerProjectile.fOffsetForward -
										   tigerProjectile.Hits[0].Hit.fOffset - tigerProjectile.Hits[0].Hit.fRange;
		const uint32_t expectedTigerContactTick =
			10u + (tigerProjectile.iTimeMs * tigerTickRate + 999u) / 1000u +
			static_cast<uint32_t>(
				std::ceil(tigerContactDistance * static_cast<float>(tigerTickRate) / tigerProjectile.fSpeed));

		// Allow one tick for float accumulation at the contact boundary.
		tests.Require(
			1u == tigerEvents.size() && firstHitTick + 1u >= expectedTigerContactTick &&
				firstHitTick <= expectedTigerContactTick + 1u &&
				tigerTargets[0].iNetEntityId == tigerEvents[0].iTargetNetEntityId,
			"Land the missile's contact hit once when its box reaches the target");

		const uint32_t tigerRate = catalog.Find_DamageRatePercent(tigerSkill->strDamageProfileId);
		const PLAYER_RUNTIME_PROFILE* artistProfile = catalog.Find_Player(CHARACTER_CLASS_ID::ARTIST);
		const uint32_t tigerTotal =
			CGameplayCatalog::Resolve_Damage(nullptr == artistProfile ? 0u : artistProfile->iAttackPower, tigerRate);

		/* One caster hit and one missile hit share the rate: the missile lands
		the second half. */
		tests.Require(
			1u == tigerEvents.size() && tigerEvents[0].iAmount == tigerTotal - tigerTotal / 2u &&
				100000u - tigerEvents[0].iAmount == tigerTargets[0].iCurrentHp,
			"Split the skill rate between the caster hit and the missile hit");
		tests.Require(
			tigerCaster.Projectiles.empty() && PLAYER_ACTION_STATE::NONE == tigerCaster.eAction,
			"Retire the missile after its authored distance while the caster is already free");

		/* Behind the caster the tiger never turns: no hit, and the target keeps
		its HP after the whole flight. */
		SERVER_PLAYER missCaster = CPlayerActionsChecks::Make_Artist();
		vector<SERVER_WORLD_ENTITY> missTargets{CPlayerActionsChecks::Make_TargetAt(boss, -8.f)};
		CPlayerSkillSystem missSkills;
		vector<DAMAGE_EVENT> missEvents;
		tests.Require(
			missSkills.Try_Start(missCaster, tigerCommand, catalog, 10),
			"Approve the tiger skill aimed away from a target behind the caster");

		for (uint32_t tick = 11; tick < 200; ++tick)
		{
			missSkills.Update(missCaster, missTargets, catalog, &navigation, nullptr, 1.f / 30.f, tick, missEvents);
		}

		tests.Require(
			missEvents.empty() && 100000u == missTargets[0].iCurrentHp,
			"Leave a target outside the missile's path untouched");

		const PLAYER_SKILL_DEFINITION* nailSkill = catalog.Find_Skill(2050100);
		tests.Require(
			nullptr != nailSkill && 1u == nailSkill->Projectiles.size() &&
				PLAYER_PROJECTILE_KIND::FIXAREA == nailSkill->Projectiles[0].eKind &&
				PLAYER_PROJECTILE_ORIGIN::CASTER == nailSkill->Projectiles[0].eOrigin &&
				std::fabs(nailSkill->Projectiles[0].fOffsetForward - 0.8f) < 0.001f &&
				280u == nailSkill->Projectiles[0].iTimeMs && !nailSkill->Projectiles[0].Hits[0].isContact &&
				0u == nailSkill->Projectiles[0].Hits[0].Hit.iTimeMs,
			"Load the authored fixed-area definition of a skill from the gameplay bootstrap");
		SERVER_PLAYER nailCaster = CPlayerActionsChecks::Make_Artist();
		nailCaster.eCharacterClass = CHARACTER_CLASS_ID::DIMENSIONMASTER;

		/* Aim twelve metres out: the area stays at its authored caster offset.
		One current-profile body overlaps its circle; the distant body cannot. */
		const float nailContactDistance = nailSkill->Projectiles[0].fOffsetForward + boss.fCollisionRadius +
										  nailSkill->Projectiles[0].Hits[0].Hit.fRange - 0.25f;
		vector<SERVER_WORLD_ENTITY> nailTargets{
			CPlayerActionsChecks::Make_TargetAt(boss, nailContactDistance),
			CPlayerActionsChecks::Make_TargetAt(boss, 9.5f)};

		nailTargets[1].iNetEntityId = 931u;
		C2S_USE_SKILL nailCommand{};
		nailCommand.iClientSequence = 1;
		nailCommand.iSkillId = 2050100;
		nailCommand.fAimX = nailCaster.fPositionX;
		nailCommand.fAimZ = nailCaster.fPositionZ + 12.f;
		CPlayerSkillSystem nailSkills;
		vector<DAMAGE_EVENT> nailEvents;
		tests.Require(
			nailSkills.Try_Start(nailCaster, nailCommand, catalog, 10),
			"Approve the nail skill aimed beyond the area's reach");

		for (uint32_t tick = 11; tick < 40; ++tick)
		{
			nailSkills.Update(nailCaster, nailTargets, catalog, &navigation, nullptr, 1.f / 30.f, tick, nailEvents);
		}

		tests.Require(
			1u == nailEvents.size() && nailTargets[0].iNetEntityId == nailEvents[0].iTargetNetEntityId &&
				100000u == nailTargets[1].iCurrentHp,
			"Drop the fixed area at the caster's authored offset and fire its timed hit there");
	}
}

NS_END
