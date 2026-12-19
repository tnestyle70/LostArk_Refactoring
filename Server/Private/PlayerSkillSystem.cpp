#include "PlayerSkillSystem.h"
#include "Server_Defines.h"
#include "KoukuSaydonLogicRuntime.h"
#include "Gameplay/CombatCollisionContract.h"
#include "Gameplay/WorldCollisionContract.h"
#include "ServerCombatHitRuntime.h"
#include "ColosseumCombatPolicy.h"

using namespace LostArk::Shared::CombatCollision;

using namespace LostArk::Shared;

using namespace LostArk::Server;

static constexpr float MILLISECONDS_TO_SECONDS = 0.001f;
static constexpr float RADIANS_TO_DEGREES = 57.2957795f;
static constexpr uint32_t SERVER_TICK_HZ = 30;

// 주요 호출 · ApplyColosseumPlayerHitDamage, CPlayerSkillSystem::Update
static bool OwnsHealthDamage(const LostArk::Server::PLAYER_SKILL_HIT& hit)
{
	return hit.iResultKind == 0u || hit.iResultKind == 1u;
}

/* Rolls one landed hit's critical outcome. The chance is a whole percent
from the published player profile, so a bootstrap published without a
balance profile carries 0 and never rolls. */
// 호출 · ApplyColosseumPlayerHitDamage, ApplyPlayerHitDamage
static bool RollCriticalHit(const uint32_t chancePercent)
{
	// 판단 1. 확률이 0이면 난수를 소비할 필요가 없다. 치명타 불가를 먼저 확정해 뒤의 확률 표본은 실제 추첨이 필요한 경우에만 사용한다.
	if (0u == chancePercent)
	{
		return false;
	}

	if (chancePercent >= 100u)
	{
		return true;
	}

	static thread_local std::mt19937 generator{std::random_device{}()};
	std::uniform_int_distribution<uint32_t> roll(1u, 100u);

	return roll(generator) <= chancePercent;
}

/* One landed hit's spread inside the authored range. ValueA and ValueB are the
low and high end of a hit in the original tables and the published damage is
their mean, so the roll walks the same distance either side of it. A profile
published without a spread carries 0 and stays deterministic. */
// 주요 호출 · ApplyColosseumPlayerHitDamage, CPlayerSkillSystem::Update_Projectiles
static uint32_t DamageSpreadOf(const LostArk::Server::CGameplayCatalog& catalog, const string& damageProfileId)
{
	const LostArk::Server::CGameplayCatalog::DAMAGE_PROFILE* profile = catalog.Find_DamageProfile(damageProfileId);

	// 판단 1. 피해 변동 설정이 없는 프로필은 변동 폭 0으로 해석한다. 별도의 난수 조정 없이 정해진 피해량을 쓸 수 있다.
	return nullptr == profile ? 0u : profile->iDamageSpreadPercent;
}

// 호출 · ApplyColosseumPlayerHitDamage, ApplyPlayerHitDamage
static uint32_t RollDamageSpread(const uint32_t damage, const uint32_t spreadPercent)
{
	// 판단 1. 피해가 없거나 변동 폭을 적용할 수 없는 경우에는 기존 피해를 유지한다. 유효한 폭에 대해서만 무작위 보정을 계산한다.
	if (0u == damage || 0u == spreadPercent || spreadPercent >= 100u)
	{
		return damage;
	}

	static thread_local std::mt19937 generator{std::random_device{}()};
	std::uniform_int_distribution<uint32_t> roll(100u - spreadPercent, 100u + spreadPercent);
	const uint64_t scaled = static_cast<uint64_t>(damage) * static_cast<uint64_t>(roll(generator)) / 100ull;

	return scaled < 1ull ? 1u : static_cast<uint32_t>((std::min<uint64_t>)(scaled, (numeric_limits<uint32_t>::max)()));
}

// 호출 · ApplyColosseumPlayerHitDamage, ApplyPlayerHitDamage
static uint32_t Scale_CriticalDamage(const uint32_t rawDamage, const uint32_t criticalDamagePercent)
{
	const uint64_t scaled = static_cast<uint64_t>(rawDamage) * static_cast<uint64_t>(criticalDamagePercent) / 100ull;

	return static_cast<uint32_t>((std::min<uint64_t>)(scaled, (numeric_limits<uint32_t>::max)()));
}

// 호출 · CPlayerSkillSystem::Update
static void Sample_RootMotion(
	const vector<LostArk::Server::ROOT_MOTION_SAMPLE>& samples,
	const float elapsedSeconds,
	float& outForward,
	float& outLateral)
{
	outForward = 0.f;
	outLateral = 0.f;

	if (samples.empty())
	{
		return;
	}

	const float elapsedMs = elapsedSeconds * 1000.f;

	// 판단 1. 첫 키 이전 시간에는 앞쪽 보간 구간이 없다. 첫 이동량을 그대로 사용하고 두 키 사이에서만 이동량을 보간한다.
	if (elapsedMs <= static_cast<float>(samples.front().iTimeMs))
	{
		outForward = samples.front().fForward;
		outLateral = samples.front().fLateral;
		return;
	}

	for (size_t index = 1; index < samples.size(); ++index)
	{
		const auto& previous = samples[index - 1];
		const auto& current = samples[index];

		if (elapsedMs > static_cast<float>(current.iTimeMs))
		{
			continue;
		}

		const float span = static_cast<float>(current.iTimeMs) - static_cast<float>(previous.iTimeMs);
		const float alpha = span <= 0.f ? 0.f : (elapsedMs - static_cast<float>(previous.iTimeMs)) / span;
		outForward = previous.fForward + (current.fForward - previous.fForward) * alpha;
		outLateral = previous.fLateral + (current.fLateral - previous.fLateral) * alpha;
		return;
	}

	outForward = samples.back().fForward;
	outLateral = samples.back().fLateral;
}

/* The share of a skill's total damage one sub-hit carries: cumulative
splits preserve the whole; ordinary attacks keep their one-HP minimum. */
// 주요 호출 · ApplyColosseumPlayerHitDamage, CPlayerSkillSystem::Update_Projectiles
static uint32_t DamageOfSubHit(
	const uint64_t totalDamage, const uint32_t subHitTotal, const uint32_t index, const bool preserveZero = false)
{
	const uint64_t total = (std::max)(1u, subHitTotal);

	// 판단 1. 전체 타수를 벗어난 인덱스에는 이 타격의 피해 몫이 없다. 유효한 타수에서만 누적 몫의 차로 정수 피해를 나눈다.
	if (index >= total)
	{
		return 0u;
	}

	const uint64_t share = totalDamage * (index + 1u) / total - totalDamage * index / total;

	return static_cast<uint32_t>(share < 1u && !preserveZero ? 1u : share);
}

/* Lands every caster/projectile hit through the same typed adapter used by
combat objects.  HP, damage events, counter/stagger/part power, legacy armour
compatibility, death, and knockback are therefore committed once. */
// 호출 · CPlayerSkillSystem::Update_Projectiles, CPlayerSkillSystem::Update
static void ApplyPlayerHitDamage(
	LostArk::Server::SERVER_WORLD_ENTITY& target,
	const LostArk::Shared::PLAYER_ID sourcePlayerId,
	const bool guideSource,
	const LostArk::Shared::SKILL_ID skillId,
	const uint32_t staggerDamage,
	const uint32_t partDamage,
	const uint32_t counterPower,
	const uint32_t rawDamage,
	const LostArk::Server::CGameplayCatalog& catalog,
	const vector<LostArk::Shared::ACTIVE_BUFF>& casterBuffs,
	const LostArk::Server::PLAYER_RUNTIME_PROFILE* pCasterProfile,
	const LostArk::Server::PLAYER_SKILL_HIT* pHit,
	const uint32_t damageSpreadPercent,
	const uint32_t subHitTotal,
	const uint32_t subHitIndex,
	const float sourceX,
	const float sourceZ,
	const float fallbackDirectionX,
	const float fallbackDirectionZ,
	const uint32_t serverTick,
	vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents)
{
	const uint32_t kind = nullptr == pHit ? 0u : pHit->iResultKind;
	SERVER_PLAYER_TO_WORLD_HIT incoming{};
	incoming.iSourcePlayerId = sourcePlayerId;
	incoming.bGuideSource = guideSource;
	incoming.iSkillId = skillId;
	// 판단 1. 타격 종류에 따라 실제 HP를 깎을 수 있는지가 달라진다. 맞는 종류에만 산출 피해를 넘기고 타격 반응용 이벤트와 구분한다.
	incoming.iRawDamage = kind <= 2u ? rawDamage : 0u;
	incoming.bHealthDamageDisabled = kind > 1u;
	incoming.bStaggerDisabled = kind == 1u || kind == 3u;

	const auto* skill = catalog.Find_Skill(skillId);
	const auto* damageProfile = nullptr == skill ? nullptr : catalog.Find_DamageProfile(skill->strDamageProfileId);
	const bool bossHealthBars = kind <= 2u && WORLD_BOOTSTRAP_KIND::BOSS == target.eKind && nullptr != damageProfile &&
								0u != damageProfile->iBossHealthBarDamage && 0u != target.iMaximumHp &&
								0u != target.iMaximumHealthBars;

	// 판단 2. 체력 줄 피해는 시전 전체를 한 번 올림한 뒤 누적 차이로 각 타격에 나눈다. 다단 기술의 매 타격을 따로 올림해 총 피해가 커지지 않게 한다.
	if (bossHealthBars)
	{
		// Round the whole cast up once so a full bar boundary is crossed,
		// then share it by cumulative differences, including any zero shares.
		const uint64_t referenceHp = target.iDamageReferenceHp ? target.iDamageReferenceHp : target.iMaximumHp;
		const uint64_t scaled = static_cast<uint64_t>(referenceHp) * damageProfile->iBossHealthBarDamage;
		const uint64_t totalDamage = (std::min)((scaled + target.iMaximumHealthBars - 1u) / target.iMaximumHealthBars,
												LostArk::Shared::MAX_BOSS_HP);
		const uint64_t hitCount = (std::max)(1u, subHitTotal);
		incoming.iRawDamage =
			subHitIndex >= hitCount
				? 0u
				: LostArk::Shared::Scale_HealthValue(totalDamage, uint64_t(subHitIndex) + 1u, hitCount) -
					  LostArk::Shared::Scale_HealthValue(totalDamage, subHitIndex, hitCount);
		incoming.bHealthDamagePreResolved = true;
	}

	/* What the caster's buffs add, and what the target's debuffs amplify. */
	if (0u != incoming.iRawDamage && !bossHealthBars)
	{
		// 일반 스킬 분기만U32입력·U32포화결과를사용한다. 보스 줄 피해는이분기를거치지않는다.
		incoming.iRawDamage = CServerBuffRuntime::Scale_Damage(
			static_cast<uint32_t>(incoming.iRawDamage),
			CServerBuffRuntime::Damage_DealtPercent(catalog, casterBuffs) +
				CServerBuffRuntime::Damage_TakenPercent(catalog, target.ActiveBuffs));
	}

	/* Rolled per landed hit, so a multi-hit skill reads 483 / 502 / 513 the way
	the original does instead of the same number three times. */
	if (!bossHealthBars)
	{
		incoming.iRawDamage = RollDamageSpread(static_cast<uint32_t>(incoming.iRawDamage), damageSpreadPercent);
	}

	/* Rolled per landed hit, as the original does: one skill can crit on
	one target and stay ordinary on the next. */
	if (!bossHealthBars && 0u != incoming.iRawDamage && nullptr != pCasterProfile &&
		RollCriticalHit(pCasterProfile->iCriticalChancePercent))
	{
		incoming.bCritical = true;
		incoming.iRawDamage =
			Scale_CriticalDamage(static_cast<uint32_t>(incoming.iRawDamage), pCasterProfile->iCriticalDamagePercent);
	}

	incoming.iStaggerDamage = kind == 0u || kind == 2u ? staggerDamage : 0u;
	incoming.iPartDamage = kind <= 1u ? partDamage : 0u;
	incoming.iCounterPower = kind == 0u || kind == 3u ? counterPower : 0u;
	incoming.bCounterFromPrimarySlot = nullptr != skill && Is_PrimaryCounterSkill(*skill);

	if (incoming.iRawDamage == 0u && incoming.iStaggerDamage == 0u && incoming.iPartDamage == 0u &&
		incoming.iCounterPower == 0u)
	{
		return;
	}

	incoming.fSourceX = sourceX;
	incoming.fSourceZ = sourceZ;
	incoming.fFallbackDirectionX = fallbackDirectionX;
	incoming.fFallbackDirectionZ = fallbackDirectionZ;
	incoming.fPushRangeM = nullptr == pHit || kind > 1u ? 0.f : pHit->fPushRange;
	incoming.iPushMs = nullptr == pHit || kind > 1u ? 0u : pHit->iPushMs;
	incoming.iServerTick = serverTick;
	(void)CServerCombatHitRuntime::Apply_PlayerToWorld(target, incoming, outDamageEvents);
}

// 주요 호출 · CPlayerSkillSystem::Apply_ColosseumObjectHit, CPlayerSkillSystem::Update
static void ApplyColosseumPlayerHitDamage(
	LostArk::Server::SERVER_PLAYER& target,
	LostArk::Server::SERVER_PLAYER& caster,
	const LostArk::Server::PLAYER_SKILL_DEFINITION& skill,
	const LostArk::Server::CGameplayCatalog& catalog,
	const LostArk::Server::PLAYER_SKILL_HIT* hit,
	const uint64_t wholeCastDamage,
	const uint32_t subHitTotal,
	const uint32_t subHitIndex,
	const float sourceX,
	const float sourceZ,
	const uint32_t serverTick,
	const LostArk::Server::SERVER_COLOSSEUM_COMBAT_CONTEXT& context,
	vector<LostArk::Shared::DAMAGE_EVENT>& events)
{
	// 판단 1. 콜로세움 상대가 아니거나 HP 피해 소유권이 없는 타격이면 플레이어에게 피해를 넣지 않는다. 같은 팀과 반응 전용 타격을 제외한다.
	if (!Is_ColosseumOpponent(context, caster, target) || (hit && !OwnsHealthDamage(*hit)))
	{
		return;
	}

	const auto* damageProfile = catalog.Find_DamageProfile(skill.strDamageProfileId);
	const bool barDamage = damageProfile && damageProfile->iBossHealthBarDamage;

	if (barDamage && target.iColosseumDamageReferenceHp == 0u)
	{
		return;
	}

	const bool artistT = skill.eCharacterClass == CHARACTER_CLASS_ID::ARTIST && skill.strInputSlot == "T";
	uint64_t total = wholeCastDamage;

	if (barDamage)
	{
		// Use the captured full HP, never four times the rounded quarter-HP pool.
		const uint64_t scaled = uint64_t(target.iColosseumDamageReferenceHp) * damageProfile->iBossHealthBarDamage;
		total =
			(std::min)((scaled + COLOSSEUM_DAMAGE_REFERENCE_HEALTH_BARS - 1u) / COLOSSEUM_DAMAGE_REFERENCE_HEALTH_BARS,
					   uint64_t((numeric_limits<uint32_t>::max)()));
	}

	// Scale the whole cast once, then preserve its exact cumulative sub-hit sum.
	if (artistT)
	{
		total /= 5u;
	}

	uint32_t damage = DamageOfSubHit(total, subHitTotal, subHitIndex, barDamage || artistT);
	bool critical = false;

	// 판단 2. 체력 줄 전용 피해가 아닌 대인 피해는 시전자·피격자의 실제 직업 프로필을 확인해 경기용 수치로 환산한다.
	if (!barDamage && damage)
	{
		const auto* casterProfile = catalog.Find_Player(caster.eCharacterClass);
		const auto* targetProfile = catalog.Find_Player(target.eCharacterClass);
		const bool estherGuarded = serverTick < target.iEstherGuardEndTick;
		damage = CServerBuffRuntime::Scale_Damage(
			damage,
			CServerBuffRuntime::Damage_DealtPercent(catalog, caster.ActiveBuffs) +
				CServerBuffRuntime::Damage_TakenPercent(catalog, target.ActiveBuffs) +
				(estherGuarded ? target.iEstherGuardDamageTakenPercent : 0));
		damage = RollDamageSpread(damage, DamageSpreadOf(catalog, skill.strDamageProfileId));

		if (casterProfile && RollCriticalHit(casterProfile->iCriticalChancePercent))
		{
			critical = true;
			damage = Scale_CriticalDamage(damage, casterProfile->iCriticalDamagePercent);
		}

		damage = CGameplayCatalog::Apply_Defense(damage, targetProfile ? targetProfile->iDefense : 0u);
	}

	SERVER_WORLD_TO_PLAYER_HIT incoming;
	incoming.iRawDamage = damage;
	incoming.iServerTick = serverTick;
	incoming.fSourceX = sourceX;
	incoming.fSourceZ = sourceZ;
	incoming.fPushRangeM = hit ? hit->fPushRange : 0.f;
	incoming.iPushMs = hit ? hit->iPushMs : 0u;
	incoming.bIgnoreDefense = true; // already resolved with the player-to-world order above
	if (const auto* buffs = catalog.Find_SkillBuffs(skill.iSkillId))
	{
		for (const auto& buff : *buffs)
		{
			if (buff.eTarget == CGameplayCatalog::SKILL_BUFF_TARGET::ENEMY)
			{
				incoming.iDownMs = (std::max)(incoming.iDownMs, buff.iStunMs);
			}
		}
	}

	incoming.bKnockdown = incoming.iDownMs != 0u;

	if (skill.strInputSlot == "ALT_V" || skill.strInputSlot == "V")
	{
		// Arena policy mirrors published Saydon wind (logic119) / front wind (logic134).
		// The raid definitions remain untouched; the arena boundary always contains the push.
		const bool strong = skill.strInputSlot == "ALT_V";
		incoming.fPushRangeM = strong ? 16.f : 5.1f;
		incoming.iPushMs = strong ? 1500u : 2161u;
		incoming.bForcePush = incoming.bPushBallistic = true;
		incoming.bPushCanLeaveArena = false;
	}

	if (incoming.fPushRangeM != 0.f && incoming.iPushMs != 0u)
	{
		incoming.fPushRangeM /= static_cast<float>(COLOSSEUM_KNOCKBACK_DIVISOR);
		incoming.iPushMs = static_cast<uint32_t>(
			(uint64_t(incoming.iPushMs) + COLOSSEUM_KNOCKBACK_DIVISOR - 1u) / COLOSSEUM_KNOCKBACK_DIVISOR);
	}

	const SERVER_COLOSSEUM_RESOLVED_DAMAGE resolved{&context, &caster, critical};
	const auto result = CServerCombatHitRuntime::Apply_WorldToPlayer(target, incoming, catalog, events, &resolved);

	if (result == SERVER_COMBAT_HIT_RESULT::LANDED)
	{
		CServerBuffRuntime::Apply_ColosseumEnemyBuffs(catalog, skill.iSkillId, caster, target, serverTick, context);
	}
}

// 호출 · CPlayerSkillSystem::Update_Projectiles, CPlayerSkillSystem::Update
static LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ TargetBodyOf(
	const LostArk::Server::CGameplayCatalog& catalog, const LostArk::Server::SERVER_WORLD_ENTITY& entity)
{
	const BOSS_RUNTIME_PROFILE* bossProfile = catalog.Find_Boss(entity.strArchetypeId);
	const float targetRadius =
		// 판단 1. 몬스터와 월드 오브젝트는 개체에 저장된 충돌 반경을 쓴다. 보스 판정에서만 보스 프로필에 지정된 몸체 크기를 찾는다.
		((WORLD_BOOTSTRAP_KIND::MONSTER == entity.eKind || WORLD_BOOTSTRAP_KIND::WORLD_OBJECT == entity.eKind)
			 ? entity.fCollisionRadius
			 : (nullptr == bossProfile ? 0.f : bossProfile->fCollisionRadius));

	return LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ{entity.fPositionX, entity.fPositionZ, targetRadius};
}

// 호출 · CPlayerSkillSystem::Update_Projectiles, CPlayerSkillSystem::Update
static bool IsDamageable(const LostArk::Server::SERVER_WORLD_ENTITY& entity)
{
	return LostArk::Server::CServerCombatHitRuntime::Is_PlayerDamageableWorldTarget(entity);
}

// 호출 · CPlayerSkillSystem::Update
static uint32_t ProjectileSubHitCount(const LostArk::Server::PLAYER_SKILL_PROJECTILE& projectile)
{
	uint32_t count = 0;

	for (const LostArk::Server::PLAYER_PROJECTILE_HIT& hit : projectile.Hits)
	{
		// 판단 1. 투사체의 총 피해를 분할할 때는 HP 피해를 소유한 타격의 반복 수만 합한다. 반응만 일으키는 타격이 피해 몫을 차지하지 않게 한다.
		if (OwnsHealthDamage(hit.Hit))
		{
			count += hit.Hit.iRepeatCount;
		}
	}

	return count;
}

// 주요 호출 · CPlayerSkillSystem::Update, CPlayerSkillSystem::Update_Projectiles
static bool Hit_ShapeOverlaps(
	const LostArk::Server::PLAYER_SKILL_HIT& hit,
	const float casterX,
	const float casterZ,
	const float forwardX,
	const float forwardZ,
	const LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ& target)
{
	const float originX = casterX + forwardX * hit.fOffset;
	const float originZ = casterZ + forwardZ * hit.fOffset;
	const bool fullSweep = hit.fAngleDegrees <= 0.f || hit.fAngleDegrees >= 360.f;

	switch (hit.iAreaType)
	{
	case 1u:
		// 판단 1. 원형 판정에 안쪽 반경이 있으면 중앙을 맞히지 않는 고리로 계산한다. 같은 외곽 반경의 원판과 구분해 대상을 고른다.
		return hit.fInner > 0.f ? Circle_IntersectsRing(target, originX, originZ, hit.fInner, hit.fRange)
								: Circles_Overlap(CIRCLE_XZ{originX, originZ, hit.fRange}, target);
	case 2u:
		return Circle_IntersectsForwardBox(target, originX, originZ, forwardX, forwardZ, hit.fRange, hit.fWidth * 0.5f);
	case 3u:
	{
		const bool inRing = hit.fInner > 0.f ? Circle_IntersectsRing(target, originX, originZ, hit.fInner, hit.fRange)
											 : Circles_Overlap(CIRCLE_XZ{originX, originZ, hit.fRange}, target);

		return inRing &&
			   (fullSweep ||
				Circle_IntersectsCone(target, originX, originZ, forwardX, forwardZ, hit.fRange, hit.fAngleDegrees));
	}
	default:
		return false;
	}
}

static bool Compare_NetEntityId(
	const std::pair<float, LostArk::Server::SERVER_PLAYER*>& left,
	const std::pair<float, LostArk::Server::SERVER_PLAYER*>& right)
{
	return left.first < right.first ||
		   (left.first == right.first && left.second->iNetEntityId < right.second->iNetEntityId);
}

// 호출 · CPlayerSkillSystem::Update, CPlayerSkillSystem::Update_Projectiles
static vector<pair<float, LostArk::Server::SERVER_PLAYER*>> ColosseumTargets(
	const LostArk::Server::SERVER_COLOSSEUM_COMBAT_CONTEXT* context,
	const LostArk::Server::SERVER_PLAYER& caster,
	const LostArk::Server::PLAYER_SKILL_HIT& hit,
	const float x,
	const float y,
	const float z,
	const float forwardX,
	const float forwardZ)
{
	vector<pair<float, SERVER_PLAYER*>> result;

	// 판단 1. 시전자에게 콜로세움 전투 참여 자격이 있어야 다른 플레이어가 타격 후보가 된다. 일반 월드나 비참가자는 빈 결과로 돌려준다.
	if (!context || !Is_ColosseumCombatParticipant(*context, caster))
	{
		return result;
	}

	const float height = hit.fHeight > 0.f ? hit.fHeight : WorldCollision::PLAYER_HALF_EXTENT_Y * 2.f;

	for (SERVER_PLAYER* target : context->Players)
	{
		if (!target || !Is_ColosseumOpponent(*context, caster, *target))
		{
			continue;
		}

		const float targetBottom =
			target->fPositionY + WorldCollision::PLAYER_CENTER_OFFSET_Y - WorldCollision::PLAYER_HALF_EXTENT_Y;
		const float targetTop = targetBottom + WorldCollision::PLAYER_HALF_EXTENT_Y * 2.f;

		if (targetTop < y || targetBottom > y + height ||
			!Hit_ShapeOverlaps(
				hit,
				x,
				z,
				forwardX,
				forwardZ,
				{target->fPositionX, target->fPositionZ, WorldCollision::PLAYER_HALF_EXTENT_X}))
		{
			continue;
		}

		const float dx = target->fPositionX - x, dz = target->fPositionZ - z;
		result.emplace_back(dx * dx + dz * dz, target);
	}

	std::sort(result.begin(), result.end(), Compare_NetEntityId);

	return result;
}

// 주요 호출 · CPlayerSkillSystem::Release, CPlayerSkillSystem::Try_StagePendingSkill
static bool Is_NewerSequence(const uint32_t candidate, const uint32_t previous)
{
	return 0u != candidate && static_cast<int32_t>(candidate - previous) > 0;
}

// 호출 · CPlayerSkillSystem::Resolve_CooldownTicks
static uint32_t MillisecondsToTicks(const uint32_t milliseconds)
{
	return (milliseconds * SERVER_TICK_HZ + 999u) / 1000u;
}

// 호출 · CPlayerSkillSystem::Update
static bool Is_AutomaticComboStage(const LostArk::Server::PLAYER_COMBO_STAGE& stage)
{
	/* A non-final COMBO stage with no input window is authored to advance on
	its own full-motion boundary. The catalog validators require advance ==
	duration for this shape, so automatic presentation is never truncated. */
	return 0u == stage.iInputOpenMs && 0u == stage.iInputCloseMs && stage.iComboAdvanceMs == stage.iActionDurationMs;
}

// 호출 · CPlayerSkillSystem::Try_StartInternal
static bool Is_InsideComboWindow(
	const LostArk::Server::PLAYER_SKILL_DEFINITION& skill, const LostArk::Server::SERVER_PLAYER& player)
{
	if (0u == player.iComboStage || player.iComboStage > skill.ComboStages.size())
	{
		return false;
	}

	const auto& stage = skill.ComboStages[player.iComboStage - 1u];

	// 판단 1. 콤보 단계에 입력 닫힘 시간이 없으면 다음 타를 받을 창이 정의되지 않았다. 이후 시간 비교로 넘어가지 않는다.
	if (0u == stage.iInputCloseMs)
	{
		return false;
	}

	const float elapsedMs = player.fActionElapsedSeconds * 1000.f;

	return elapsedMs >= static_cast<float>(stage.iInputOpenMs) && elapsedMs <= static_cast<float>(stage.iInputCloseMs);
}

// 호출 · CPlayerSkillSystem::Try_StartInternal, CPlayerSkillSystem::Update_Aim
static float AimDistance(const LostArk::Server::SERVER_PLAYER& player, const float aimX, const float aimZ)
{
	const float deltaX = aimX - player.fPositionX;
	const float deltaZ = aimZ - player.fPositionZ;

	return std::sqrt(deltaX * deltaX + deltaZ * deltaZ);
}

/* The aim arrives as a world point, so it is only a direction once the
player's own position is taken out of it. A press on top of the player
carries no direction and keeps the facing it already had. */
// 호출 · CPlayerSkillSystem::Try_StartInternal, CPlayerSkillSystem::Update_Aim
static void Resolve_AimDirection(
	const LostArk::Server::SERVER_PLAYER& player,
	const float aimX,
	const float aimZ,
	float& outDirectionX,
	float& outDirectionZ)
{
	outDirectionX = aimX - player.fPositionX;
	outDirectionZ = aimZ - player.fPositionZ;

	const float length = std::sqrt(outDirectionX * outDirectionX + outDirectionZ * outDirectionZ);

	// 판단 1. 조준점이 시전자와 사실상 같은 위치이면 방향을 안정적으로 정규화할 수 없다. 길이가 충분한 경우에만 단위 방향으로 확정한다.
	if (length > 0.0001f)
	{
		outDirectionX /= length;
		outDirectionZ /= length;
		return;
	}

	const float yawRadians = player.fYawDegrees / RADIANS_TO_DEGREES;
	outDirectionX = std::sin(yawRadians);
	outDirectionZ = std::cos(yawRadians);
}

// 호출 · CPlayerSkillSystem::Try_StagePendingSkill, CPlayerSkillSystem::Try_StartInternal
static bool Try_ResolveSkillTarget(
	const LostArk::Server::SERVER_PLAYER& player,
	const LostArk::Server::PLAYER_SKILL_DEFINITION& skill,
	const LostArk::Shared::C2S_USE_SKILL& command,
	const LostArk::Server::CServerNavigation* navigation,
	LostArk::Server::SERVER_NAV_POINT& outTarget)
{
	// 판단 1. 명령이 보낸 대상 지정 방식과 스킬 정의가 일치해야 좌표 또는 개체를 해석할 수 있다. 다른 방식의 필드를 목표로 받아들이지 않는다.
	if (command.eTargetIntent != skill.eTargetIntent)
	{
		return false;
	}

	if (SKILL_TARGET_INTENT_KIND::AIM_POINT == skill.eTargetIntent)
	{
		outTarget = {};
		return true;
	}

	if (SKILL_TARGET_INTENT_KIND::GROUND_POINT != skill.eTargetIntent || nullptr == navigation ||
		!navigation->Is_Loaded() || !std::isfinite(command.fAimX) || !std::isfinite(command.fAimZ) ||
		!std::isfinite(skill.fTargetMaximumRange) || skill.fTargetMaximumRange <= 0.f)
	{
		return false;
	}

	const float deltaX = command.fAimX - player.fPositionX;
	const float deltaZ = command.fAimZ - player.fPositionZ;
	const float rangeSquared = skill.fTargetMaximumRange * skill.fTargetMaximumRange;

	/* Small float tolerance accepts a Client point clamped to exactly 11 m
	 without widening the authored gameplay range by a visible amount. */
	if (deltaX * deltaX + deltaZ * deltaZ > rangeSquared + 0.001f)
	{
		return false;
	}

	if (skill.requiresWalkableTarget)
	{
		return navigation->Sample_Position(command.fAimX, command.fAimZ, outTarget, player.fPositionY);
	}

	outTarget = {command.fAimX, player.fPositionY, command.fAimZ};

	return true;
}

NS_BEGIN(LostArk::Server)

// 호출 · CGameRoom::Execute_PlayerSkill(GameRoom_PlayerCommands.cpp)
bool CPlayerSkillSystem::Try_Start(
	SERVER_PLAYER& player,
	const LostArk::Shared::C2S_USE_SKILL& command,
	const CGameplayCatalog& catalog,
	const uint32_t actionStartTick,
	const CServerNavigation* navigation,
	const LostArk::Shared::COOLDOWN_MODE cooldownMode) const
{
	return Try_StartInternal(player, command, catalog, actionStartTick, false, navigation, cooldownMode);
}

// 호출 · CGameRoom::Execute_PlayerSkill(GameRoom_PlayerCommands.cpp)
bool CPlayerSkillSystem::Try_StagePendingSkill(
	SERVER_PLAYER& player,
	const LostArk::Shared::C2S_USE_SKILL& command,
	const CGameplayCatalog& catalog,
	const CServerNavigation* navigation) const
{
	const PLAYER_SKILL_DEFINITION* running = catalog.Find_Skill(player.iCurrentSkillId);
	const PLAYER_SKILL_DEFINITION* requested = catalog.Find_Skill(command.iSkillId);
	SERVER_NAV_POINT stagedTarget{};

	// 판단 1. 현재 콤보의 입력 창과 새 명령의 순번·대상이 모두 성립할 때만 다음 스킬을 예약한다. 거절된 입력으로 마지막 처리 순번을 앞당기지 않는다.
	if (PLAYER_ACTION_STATE::SKILL != player.eAction || nullptr == running ||
		PLAYER_SKILL_KIND::COMBO != running->eSkillKind || command.iSkillId == player.iCurrentSkillId ||
		!Is_NewerSequence(command.iClientSequence, player.iLastSkillSequence) || nullptr == requested ||
		requested->eCharacterClass != player.eCharacterClass || 0u == player.iCurrentHp ||
		!std::isfinite(command.fAimX) || !std::isfinite(command.fAimZ) ||
		!Try_ResolveSkillTarget(player, *requested, command, navigation, stagedTarget))
	{
		return false;
	}

	player.iLastSkillSequence = command.iClientSequence;
	player.PendingCommand.Set_Skill(command);

	return true;
}

// 호출 · CGameRoom::Commit_PendingPlayerCommand(GameRoom_PlayerCommands.cpp)
bool CPlayerSkillSystem::Try_StartPending(
	SERVER_PLAYER& player,
	const LostArk::Shared::C2S_USE_SKILL& command,
	const CGameplayCatalog& catalog,
	const uint32_t actionStartTick,
	const CServerNavigation* navigation,
	const LostArk::Shared::COOLDOWN_MODE cooldownMode) const
{
	return Try_StartInternal(player, command, catalog, actionStartTick, true, navigation, cooldownMode);
}

// 주요 호출 · CPlayerSkillSystem::Try_StartInternal, CPlayerSkillSystem::Update
void CPlayerSkillSystem::Commit_StanceChange(
	SERVER_PLAYER& player, const PLAYER_SKILL_DEFINITION& skill, const CGameplayCatalog& catalog)
{
	if (PLAYER_STANCE_ID::NONE == skill.eSetsStance)
	{
		return;
	}

	/* A class that spends identity per switch (LanceMaster's spear swap) pays
	here, once, only if enough is already banked. A short fall still lets the
	swap through for free -- see Is_HoldingGaugedStance for why this never also
	drains. */
	// 판단 1. 자세가 실제로 바뀔 때만 해당 자세의 플레이어 프로필을 찾아 적용한다. 이미 같은 자세이면 전환에 따른 상태 갱신을 반복하지 않는다.
	if (skill.eSetsStance != player.eStance)
	{
		// 판단 1-1. 자세 전환에 직업 프로필이 있으면 지정된 아이덴티티 비용과 새 자세를 함께 적용한다. 같은 전환이라도 직업별 자원 계약이 다르다.
		if (const PLAYER_RUNTIME_PROFILE* stanceProfile = catalog.Find_Player(player.eCharacterClass))
		{
			if (0u != stanceProfile->iIdentityStanceSwitchCost &&
				player.iCurrentIdentity >= stanceProfile->iIdentityStanceSwitchCost)
			{
				player.iCurrentIdentity -= stanceProfile->iIdentityStanceSwitchCost;
			}

			/* The stance toggle is available at any gauge value. Fill the
			duration gauge only on the authoritative stance commit, otherwise
			an empty-gauge entry would revert on its first dragon tick. */
			// 판단 1-1-1. 수호의 불씨를 쓰는 직업은 기본 자세 복귀와 다른 자세 진입의 게이지 처리가 다르다. 그 프로필이 있는 경우에만 전용 갱신을 수행한다.
			if (const GUARDIAN_EMBER_PROFILE* ember = catalog.Find_EmberProfile(player.eCharacterClass))
			{
				if (skill.eSetsStance == stanceProfile->eDefaultStance)
				{
					player.iCurrentIdentity = 0u;
				}
				else
				{
					player.iCurrentIdentity = player.iMaximumIdentity;
					player.iEmberLockedSockets = 0u;
					player.iEmberOrbs = ember->iMaximumSockets;
				}

				player.iIdentityAccumulator = 0u;
			}
		}
	}

	player.eStance = skill.eSetsStance;
}

// 호출 · CPlayerSkillSystem::Update_Identity, CGameRoom::Resolve_StanceMoveSpeedScale(GameRoom_PlayerSimulation.cpp)
bool CPlayerSkillSystem::Is_HoldingGaugedStance(const SERVER_PLAYER& player, const PLAYER_RUNTIME_PROFILE& profile)
{
	/* A class with iIdentityStanceSwitchCost instead of a drain rate pays once
	at the moment it switches (see Update, the eSetsStance branch), not for
	however long it stays switched, so it never holds a gauged stance here. */
	return 0u != profile.iIdentityDrainPerSecond && player.eStance != profile.eDefaultStance;
}

// 호출 · CPlayerSkillSystem::Try_Start, CPlayerSkillSystem::Try_StartPending
bool CPlayerSkillSystem::Try_StartInternal(
	SERVER_PLAYER& player,
	const LostArk::Shared::C2S_USE_SKILL& command,
	const CGameplayCatalog& catalog,
	const uint32_t actionStartTick,
	const bool sequenceAlreadyConsumed,
	const CServerNavigation* navigation,
	const LostArk::Shared::COOLDOWN_MODE cooldownMode) const
{
	const PLAYER_SKILL_DEFINITION* skill = catalog.Find_Skill(command.iSkillId);
	SERVER_NAV_POINT stagedTarget{};

	// 판단 1. 시간 정지 중이거나 이미 처리한 입력이면 스킬을 새로 시작할 수 없다. 같은 명령이 다시 와도 스킬 시작 틱이 새로 생기지 않게 한다.
	if (player.Has_TimeStop(actionStartTick) ||
		(!sequenceAlreadyConsumed && !Is_NewerSequence(command.iClientSequence, player.iLastSkillSequence)) ||
		nullptr == skill || skill->eCharacterClass != player.eCharacterClass || 0u == player.iCurrentHp ||
		!std::isfinite(command.fAimX) || !std::isfinite(command.fAimZ) ||
		(PLAYER_STANCE_ID::NONE != skill->eRequiredStance && skill->eRequiredStance != player.eStance))
	{
		return false;
	}

	if (!Try_ResolveSkillTarget(player, *skill, command, navigation, stagedTarget))
	{
		return false;
	}

	/* A STANDUP skill exists only to leave KNOCKDOWN: knocked down is the one
	state it starts from and the one state it cannot be pressed outside of. */
	const bool isStandup = PLAYER_SKILL_KIND::STANDUP == skill->eSkillKind;

	if (isStandup != (PLAYER_ACTION_STATE::KNOCKDOWN == player.eAction) ||
		(isStandup && player.bKnockbackBallistic && player.fKnockbackRemainingSeconds > 0.f))
	{
		return false;
	}

	/* A combo continuation, or a running action that has reached one of its own
	authored cancel windows, is the only reason to accept input mid-action.
	Everything else keeps the original guard.

	The Space dodge is its own input in the original: its window usually opens
	before, and always covers, the skill window. So the dodge answers to either
	list while every other skill still answers to the skill list alone. A
	running dodge itself is never cut short by another skill. */
	const bool isDodge = Is_DodgeSkill(*skill);

	// 판단 2. 이미 행동 중인 플레이어의 다음 기술은 기상·콤보·취소 가능한 입력인지 먼저 구분한다. 입력 번호가 새것이어도 현재 동작을 임의로 덮지 않는다.
	if (!isStandup && PLAYER_ACTION_STATE::NONE != player.eAction)
	{
		const PLAYER_SKILL_DEFINITION* running =
			PLAYER_ACTION_STATE::SKILL == player.eAction ? catalog.Find_Skill(player.iCurrentSkillId) : nullptr;

		// 판단 2-1. 허용된 취소 창은 다음 기술을 시도할 수 있게 할 뿐이다. 실제 시작은 아래쪽 재사용 시간·자원·자세 조건까지 만족해야 한다.
		if (nullptr != running && !Is_DodgeSkill(*running) && command.iSkillId != player.iCurrentSkillId &&
			(Is_InsideCancelWindow(
				 *running,
				 player.iComboStage,
				 player.fActionElapsedSeconds,
				 PLAYER_CANCEL_INPUT::SKILL) ||
			 (isDodge && Is_InsideCancelWindow(
							 *running,
							 player.iComboStage,
							 player.fActionElapsedSeconds,
							 PLAYER_CANCEL_INPUT::DODGE))))
		{
			/* Fall through to the cooldown, resource and stance checks below:
			the cancel opens the door, it does not pay for the skill.

			A stance swap's window only opens once the swap has happened on
			screen, so commit it here rather than losing it to the cancel. The
			commit is idempotent, so the running action's own natural end still
			ends up at the same stance if these later checks refuse. Re-test the
			incoming skill against the stance it now really stands in: the guard
			above ran while the swap was still pending. */
			Commit_StanceChange(player, *running, catalog);

			if (PLAYER_STANCE_ID::NONE != skill->eRequiredStance && skill->eRequiredStance != player.eStance)
			{
				return false;
			}
		}
		else
		{
			const bool isComboContinuation =
				PLAYER_SKILL_KIND::COMBO == skill->eSkillKind && PLAYER_ACTION_STATE::SKILL == player.eAction &&
				player.iCurrentSkillId == command.iSkillId && Is_InsideComboWindow(*skill, player);

			/* Buffering reports false: GameRoom discards the result, and the client
		only advances its sequence on true, so a buffered press must not look
		like a fresh approval. A second press in the same window is dropped so
		one window can never advance two stages. */
			if (isComboContinuation && !player.hasBufferedComboInput)
			{
				player.iLastSkillSequence = command.iClientSequence;
				player.hasBufferedComboInput = true;
				Resolve_AimDirection(
					player,
					command.fAimX,
					command.fAimZ,
					player.fBufferedComboAimX,
					player.fBufferedComboAimZ);
				player.fBufferedComboAimDistance = AimDistance(player, command.fAimX, command.fAimZ);
			}

			return false;
		}
	}

	const auto cooldown = player.CooldownEndTickBySkillId.find(command.iSkillId);

	/* Signed difference so a tick counter that wrapped keeps ordering; same
	idiom as IsNewerSequence above. */
	if ((cooldown != player.CooldownEndTickBySkillId.end() &&
		 static_cast<int32_t>(cooldown->second - actionStartTick) > 0) ||
		player.iCurrentResource < skill->iResourceCost || player.iCurrentIdentity < skill->iIdentityCost)
	{
		return false;
	}

	/* A pair of opposite-direction stance-swap skills (LanceMaster's 34000/34500)
	sit on their own independent CooldownEndTickBySkillId entries, so the reverse
	skill is otherwise free to fire the instant the first one's action completes
	and flips eStance -- same key, opposite skillId, no cooldown in its way. Gate
	any stance-setting skill on the shared timer below so a swap can't be undone
	within the same window it just opened. */
	if (PLAYER_STANCE_ID::NONE != skill->eSetsStance &&
		static_cast<int32_t>(player.iStanceSwitchCooldownEndTick - actionStartTick) > 0)
	{
		return false;
	}

	float directionX = 0.f;
	float directionZ = 0.f;

	Resolve_AimDirection(player, command.fAimX, command.fAimZ, directionX, directionZ);

	if (isStandup)
	{
		player.iKnockdownEndTick = 0u;
		player.fKnockbackRemainingSeconds = 0.f;
		player.fKnockbackSpeed = 0.f;
		player.iHitReactionGraceEndTick = actionStartTick + PLAYER_HIT_REACTION_GRACE_TICKS;
	}

	if (!sequenceAlreadyConsumed)
	{
		player.iLastSkillSequence = command.iClientSequence;
	}

	player.eAction = PLAYER_ACTION_STATE::SKILL;
	player.iCurrentSkillId = command.iSkillId;
	player.iActionStartTick = 0u == actionStartTick ? 1u : actionStartTick;
	player.fActionElapsedSeconds = 0.f;
	player.fSkillAimDirectionX = directionX;
	player.fSkillAimDirectionZ = directionZ;
	player.fSkillAimDistance = AimDistance(player, command.fAimX, command.fAimZ);
	player.Clear_SkillTarget();

	if (SKILL_TARGET_INTENT_KIND::GROUND_POINT == skill->eTargetIntent)
	{
		player.hasSkillTarget = true;
		player.fSkillTargetX = stagedTarget.x;
		player.fSkillTargetY = stagedTarget.y;
		player.fSkillTargetZ = stagedTarget.z;
	}

	player.hasAppliedSkillDamage = false;
	player.iAppliedHitMask = 0;
	player.iSpawnedProjectileMask = 0;
	player.iCurrentResource -= skill->iResourceCost;
	player.iCurrentIdentity -= skill->iIdentityCost;
	Apply_EmberOnStart(player, *skill, catalog);

	const auto cooldownTicks = Resolve_CooldownTicks(*skill, cooldownMode);
	player.CooldownDurationTicksBySkillId.insert_or_assign(command.iSkillId, cooldownTicks);
	player.CooldownEndTickBySkillId.insert_or_assign(command.iSkillId, player.iActionStartTick + cooldownTicks);

	if (PLAYER_STANCE_ID::NONE != skill->eSetsStance)
	{
		player.iStanceSwitchCooldownEndTick = player.iActionStartTick + cooldownTicks;
	}

	player.hasMoveGoal = false;
	player.MovePath.clear();
	player.iMovePathIndex = 0;
	player.fYawDegrees = std::atan2(directionX, directionZ) * RADIANS_TO_DEGREES;
	player.iComboStage = PLAYER_SKILL_KIND::ACTIVE == skill->eSkillKind || isStandup ? 0u : 1u;
	player.hasBufferedComboInput = false;
	player.hasReleasedHold = false;
	player.PendingCommand.Clear();

	return true;
}

NS_END

/* The gauge fills whenever the stance it pays for is not held, and empties while
it is. Reaching empty is what drops the stance, so the player never has to press
the toggle to be let out. A class that spends by iIdentityStanceSwitchCost
instead never holds here, so this only ever regenerates it. A cyclic class
(DimensionMaster) never holds either, and never caps at full: reaching the
maximum wraps it back to 0 and the fill keeps going, like a clock hand. */
NS_BEGIN(LostArk::Server)

// 호출 · CCombatObjectRuntime::Update_Objects(CombatObjectRuntime.cpp)
void CPlayerSkillSystem::Apply_ColosseumObjectHit(
	SERVER_PLAYER& target,
	SERVER_PLAYER& caster,
	const PLAYER_SKILL_DEFINITION& skill,
	const CGameplayCatalog& catalog,
	const PLAYER_SKILL_HIT& hit,
	const uint64_t wholeCastDamage,
	const uint32_t subHitTotal,
	const uint32_t subHitIndex,
	const float sourceX,
	const float sourceZ,
	const uint32_t serverTick,
	const SERVER_COLOSSEUM_COMBAT_CONTEXT& context,
	vector<LostArk::Shared::DAMAGE_EVENT>& events)
{
	ApplyColosseumPlayerHitDamage(
		target,
		caster,
		skill,
		catalog,
		&hit,
		wholeCastDamage,
		subHitTotal,
		subHitIndex,
		sourceX,
		sourceZ,
		serverTick,
		context,
		events);
}

// 호출 · CPlayerSkillSystem::Recalculate_Cooldowns, CPlayerSkillSystem::Try_StartInternal
uint32_t CPlayerSkillSystem::Resolve_CooldownTicks(
	const PLAYER_SKILL_DEFINITION& skill, const LostArk::Shared::COOLDOWN_MODE mode)
{
	// Zero-cooldown attacks remain available; the room policy changes timers, not combo structure.
	// 판단 1. 디버그 3초 정책은 원래 대기 시간이 있는 스킬에만 적용한다. 재사용 제한이 없는 기본 공격까지 3초 동안 잠그지 않는다.
	const auto milliseconds = mode == LostArk::Shared::COOLDOWN_MODE::DEBUG_THREE_SECONDS && skill.iCooldownMs != 0u
								  ? 3000u
								  : skill.iCooldownMs;

	return MillisecondsToTicks(milliseconds);
}

// 호출 · CGameRoom::Apply_SetCooldownMode(GameRoom_PlayerCommands.cpp)
void CPlayerSkillSystem::Recalculate_Cooldowns(
	SERVER_PLAYER& player,
	const CGameplayCatalog& catalog,
	const uint32_t serverTick,
	const LostArk::Shared::COOLDOWN_MODE mode)
{
	for (auto& [id, end] : player.CooldownEndTickBySkillId)
	{
		const auto duration = player.CooldownDurationTicksBySkillId.find(id);
		const auto* skill = catalog.Find_Skill(id);

		// 판단 1. 실제로 남은 대기 시간과 원래 지속 시간을 아는 스킬만 재계산한다. 이미 만료됐거나 카탈로그에서 사라진 항목은 그대로 건너뛴다.
		if (!skill || duration == player.CooldownDurationTicksBySkillId.end() ||
			static_cast<int32_t>(end - serverTick) <= 0)
		{
			continue;
		}

		const auto start = end - duration->second;
		const auto updatedDuration = Resolve_CooldownTicks(*skill, mode);
		const auto updatedEnd = start + updatedDuration;

		if (skill->eSetsStance != LostArk::Shared::PLAYER_STANCE_ID::NONE && player.iStanceSwitchCooldownEndTick == end)
		{
			player.iStanceSwitchCooldownEndTick = updatedEnd;
		}

		end = updatedEnd;
		duration->second = updatedDuration;
	}
}

// 주요 호출 · CGameRoom::Update_Colosseum(GameRoom_Colosseum.cpp), CGameRoom::Update_Guides(GameRoom_Guide.cpp)
void CPlayerSkillSystem::Release(
	SERVER_PLAYER& player, const LostArk::Shared::C2S_RELEASE_SKILL& command, const CGameplayCatalog& catalog)
{
	if (PLAYER_ACTION_STATE::SKILL != player.eAction || player.iCurrentSkillId != command.iSkillId)
	{
		return;
	}

	const PLAYER_SKILL_DEFINITION* skill = catalog.Find_Skill(player.iCurrentSkillId);

	// 판단 1. 홀드 스킬을 누르고 있는 상태에서 더 새로운 해제 입력만 받는다. 늦게 도착한 해제로 다음 시전의 홀드를 풀지 않는다.
	if (nullptr == skill || PLAYER_SKILL_KIND::HOLD != skill->eSkillKind ||
		!Is_NewerSequence(command.iClientSequence, player.iLastSkillSequence))
	{
		return;
	}

	player.iLastSkillSequence = command.iClientSequence;
	player.hasReleasedHold = true;
}

// 호출 · CGameRoom::Handle_UpdateSkillAim(GameRoom_PlayerCommands.cpp)
void CPlayerSkillSystem::Update_Aim(
	SERVER_PLAYER& player, const LostArk::Shared::C2S_UPDATE_SKILL_AIM& command, const CGameplayCatalog& catalog) const
{
	if (PLAYER_ACTION_STATE::SKILL != player.eAction || player.iCurrentSkillId != command.iSkillId ||
		!std::isfinite(command.fAimX) || !std::isfinite(command.fAimZ))
	{
		return;
	}

	const PLAYER_SKILL_DEFINITION* skill = catalog.Find_Skill(player.iCurrentSkillId);

	// 판단 1. 시전 중인 스킬이 홀드형이어야 유지 중 조준점을 바꿀 수 있다. 이미 확정된 일반 스킬의 방향을 후속 입력으로 꺾지 않는다.
	if (nullptr == skill || PLAYER_SKILL_KIND::HOLD != skill->eSkillKind)
	{
		return;
	}

	/* Stage 3 is the shot itself, and a released key means the charge is over
	even if the stage jump lands next tick -- both keep the last aim. */
	if (player.iComboStage >= 3u || player.hasReleasedHold)
	{
		return;
	}

	float directionX = 0.f;
	float directionZ = 0.f;

	Resolve_AimDirection(player, command.fAimX, command.fAimZ, directionX, directionZ);
	player.fSkillAimDirectionX = directionX;
	player.fSkillAimDirectionZ = directionZ;
	player.fSkillAimDistance = AimDistance(player, command.fAimX, command.fAimZ);
	player.fYawDegrees = std::atan2(directionX, directionZ) * RADIANS_TO_DEGREES;
}

// 주요 호출 · CServerCombatHitRuntime::Apply_WorldToPlayer(ServerCombatHitRuntime.cpp), ValtanPattern::ApplyPatternHit(ValtanPatternHits.cpp)
bool CPlayerSkillSystem::Try_Counter(SERVER_PLAYER& player, const CGameplayCatalog& catalog, const uint32_t serverTick)
{
	if (PLAYER_ACTION_STATE::SKILL != player.eAction || 1u != player.iComboStage)
	{
		return false;
	}

	const PLAYER_SKILL_DEFINITION* skill = catalog.Find_Skill(player.iCurrentSkillId);

	// 판단 1. 카운터는 정의된 두 단계 중 첫 단계에서 두 번째로 넘어간다. 해당 구조가 아닌 스킬에는 같은 후속 동작을 붙이지 않는다.
	if (nullptr == skill || PLAYER_SKILL_KIND::COUNTER != skill->eSkillKind || 2u != skill->ComboStages.size())
	{
		return false;
	}

	/* The guard window reuses the stage's input window: for a counter the thing
	that advances the stage is the hit, so the same two numbers gate it. */
	const PLAYER_COMBO_STAGE& guard = skill->ComboStages[0];
	const float elapsedMs = player.fActionElapsedSeconds * 1000.f;

	if (0u == guard.iInputCloseMs || elapsedMs < static_cast<float>(guard.iInputOpenMs) ||
		elapsedMs > static_cast<float>(guard.iInputCloseMs))
	{
		return false;
	}

	player.iComboStage = 2u;
	player.hasBufferedComboInput = false;
	player.PendingCommand.Clear();
	player.fActionElapsedSeconds = 0.f;
	player.hasAppliedSkillDamage = false;
	player.iAppliedHitMask = 0;
	player.iSpawnedProjectileMask = 0;
	// A changed start tick is how the client learns to play the counter clip.
	player.iActionStartTick = 0u == serverTick ? 1u : serverTick;

	return true;
}

// 호출 · CPlayerSkillSystem::Arm_PlayerHitReaction, CKoukuSaydonLogicRuntime::Update(KoukuSaydonLogicRuntime.cpp)
bool CPlayerSkillSystem::Can_ArmPlayerHitReaction(
	const SERVER_PLAYER& player, const uint32_t serverTick, const bool forcePush)
{
	// 판단 1. 강제 밀침은 일반 경직 방지와 다른 자격 조건을 갖는다. 살아 있고 전투에 참여할 수 있는 대상인지 이 경로에서 따로 판단한다.
	if (forcePush)
	{
		return player.iCurrentHp != 0u && player.isCombatReady && !player.bPatternBound &&
			   !player.bArenaEjectionActive && player.eAction != PLAYER_ACTION_STATE::DEAD &&
			   player.eAction != PLAYER_ACTION_STATE::FALLING && player.eAction != PLAYER_ACTION_STATE::GRABBED &&
			   player.eAction != PLAYER_ACTION_STATE::TRIGGER_MOVE && player.eAction != PLAYER_ACTION_STATE::WALL_CLIMB;
	}

	return !(
		0u == player.iCurrentHp || PLAYER_ACTION_STATE::DEAD == player.eAction ||
		PLAYER_ACTION_STATE::TRIGGER_MOVE == player.eAction || PLAYER_ACTION_STATE::WALL_CLIMB == player.eAction ||
		(PLAYER_ACTION_STATE::KNOCKDOWN == player.eAction && !player.bPushOnlyHitReaction) ||
		PLAYER_ACTION_STATE::FEAR == player.eAction || player.fKnockbackRemainingSeconds > 0.f ||
		static_cast<int32_t>(player.iHitReactionGraceEndTick - serverTick) > 0);
}

// 호출 · CGameRoom::Release_PlayerAttachment(GameRoom_PlayerSimulation.cpp), CServerCombatHitRuntime::Apply_WorldToPlayer(ServerCombatHitRuntime.cpp)
void CPlayerSkillSystem::Arm_PlayerHitReaction(
	SERVER_PLAYER& player,
	const float sourceX,
	const float sourceZ,
	const float pushRangeM,
	const uint32_t pushMs,
	const bool knockdown,
	const uint32_t downMs,
	const uint32_t serverTick,
	const bool forcePush,
	const bool pushCanLeaveArena,
	const bool pushBallistic,
	const float pushHeightM)
{
	const bool hasPush = (0.f != pushRangeM || (pushBallistic && pushHeightM > 0.f)) && 0u != pushMs &&
						 std::isfinite(pushRangeM) && std::isfinite(pushHeightM) && pushHeightM >= 0.f;

	if (!Can_ArmPlayerHitReaction(player, serverTick, forcePush && hasPush))
	{
		return;
	}

	// 판단 1. 실제 밀침 거리도 넘어짐도 없으면 시작할 피격 동작이 없다. 기존 플레이어 행동을 교체하지 않는다.
	if (!hasPush && !knockdown)
	{
		return;
	}

	player.PendingCommand.Clear();

	// 판단 2. 강제 밀기 기믹은 기존 피격 속도에 새 속도를 더하지 않고 반응 자체를 교체한다. 연속 입력으로 의도보다 멀리 밀려나는 경우를 방지한다.
	if (forcePush && hasPush)
	{
		// This explicit mechanic replaces an existing reaction instead of stacking velocities.
		player.eAction = PLAYER_ACTION_STATE::NONE;
		player.iCurrentSkillId = INVALID_SKILL_ID;
		player.Clear_SkillTarget();
		player.iComboStage = 0u;
		player.hasBufferedComboInput = player.hasReleasedHold = false;
		player.fActionElapsedSeconds = 0.f;
		player.iActionStartTick = serverTick == 0u ? 1u : serverTick;
		player.iFearEndTick = player.iKnockdownEndTick = player.iHitReactionGraceEndTick = 0u;
		player.strFearPresentationId.clear();
		player.hasMoveGoal = false;
		player.MovePath.clear();
		player.iMovePathIndex = 0u;
	}

	// 판단 3. 넉백이 있으면 피해 원점에서 대상까지의 XZ로 방향을 구한다. 두 위치가 가까울 때와 일반 방향을 구분한 뒤 속도와 시간을 적용한다.
	if (hasPush)
	{
		float directionX = player.fPositionX - sourceX;
		float directionZ = player.fPositionZ - sourceZ;
		const float length = std::sqrt(directionX * directionX + directionZ * directionZ);

		if (length > 0.0001f)
		{
			directionX /= length;
			directionZ /= length;
		}
		else
		{
			/* The hit source stands exactly on the player, so away-from-source
			has no direction; falling backwards along the facing reads right. */
			const float yawRadians = player.fYawDegrees / RADIANS_TO_DEGREES;
			directionX = -std::sin(yawRadians);
			directionZ = -std::cos(yawRadians);
		}

		if (pushRangeM < 0.f)
		{
			directionX = -directionX;
			directionZ = -directionZ;
		}

		const float windowSeconds = static_cast<float>(pushMs) * MILLISECONDS_TO_SECONDS;
		player.fKnockbackDirectionX = directionX;
		player.fKnockbackDirectionZ = directionZ;
		player.fKnockbackSpeed = std::fabs(pushRangeM) / windowSeconds;

		// Consecutive forced launches may start in the air, but share the first support floor.
		if (!player.bKnockbackBallistic || player.fKnockbackRemainingSeconds <= 0.f)
		{
			player.fKnockbackSupportY = player.fPositionY;
		}

		player.fKnockbackRemainingSeconds = windowSeconds;
		player.bKnockbackCanLeaveArena = pushCanLeaveArena;
		player.bKnockbackBallistic = pushBallistic;
		player.fKnockbackLaunchY = player.fPositionY;
		player.fKnockbackGravityMps2 = pushBallistic && pushHeightM > 0.f
										   ? 8.f * pushHeightM / (windowSeconds * windowSeconds)
										   : SERVER_PLAYER::KNOCKBACK_GRAVITY_MPS2;
		player.fKnockbackVelocityY = pushBallistic ? 0.5f * player.fKnockbackGravityMps2 * windowSeconds : 0.f;
	}

	// 판단 4. 실제 넘어짐 시간이 있거나 물리적으로 밀릴 때만 넉다운 실행 상태를 만든다. 수평 밀림과 포물선·다운 유지를 별도 플래그로 구별한다.
	if ((knockdown && 0u != downMs) || hasPush)
	{
		player.bPushOnlyHitReaction = !knockdown && !pushBallistic;
		player.eAction = PLAYER_ACTION_STATE::KNOCKDOWN;
		player.iCurrentSkillId = INVALID_SKILL_ID;
		player.Clear_SkillTarget();
		player.iComboStage = 0u;
		player.hasBufferedComboInput = false;
		player.PendingCommand.Clear();
		player.hasReleasedHold = false;
		player.fActionElapsedSeconds = 0.f;
		player.iActionStartTick = 0u == serverTick ? 1u : serverTick;

		const auto minimumReactionMs = hasPush ? uint64_t(pushMs) + PLAYER_HIT_LANDING_RECOVERY_MS : 0u;
		const auto reactionTicks = (std::max)(uint64_t(downMs), minimumReactionMs) * SERVER_TICK_HZ;
		player.iKnockdownEndTick = player.iActionStartTick + static_cast<uint32_t>((reactionTicks + 999u) / 1000u);
		player.hasMoveGoal = false;
		player.MovePath.clear();
		player.iMovePathIndex = 0;
	}
}

// 호출 · CPlayerSkillSystem::Update
void CPlayerSkillSystem::Update_Identity(SERVER_PLAYER& player, const PLAYER_RUNTIME_PROFILE& profile)
{
	// 판단 1. 최대 아이덴티티 게이지가 0인 직업 프로필에는 채우거나 비울 게이지가 없다. 틱 누적을 시작하지 않는다.
	if (0u == profile.iMaximumIdentity)
	{
		return;
	}

	const bool isHolding = Is_HoldingGaugedStance(player, profile);
	const bool isCyclic = 0u != profile.iIdentityCyclic;
	const uint32_t rate = isHolding ? profile.iIdentityDrainPerSecond : profile.iIdentityRegenPerSecond;

	if (0u == rate || (!isHolding && !isCyclic && player.iCurrentIdentity >= player.iMaximumIdentity))
	{
		player.iIdentityAccumulator = 0u;
	}
	else
	{
		player.iIdentityAccumulator += rate;

		while (player.iIdentityAccumulator >= SERVER_TICK_HZ)
		{
			player.iIdentityAccumulator -= SERVER_TICK_HZ;

			if (isHolding)
			{
				if (0u == player.iCurrentIdentity)
				{
					break;
				}

				--player.iCurrentIdentity;
			}
			else if (isCyclic)
			{
				++player.iCurrentIdentity;

				if (player.iCurrentIdentity >= player.iMaximumIdentity)
				{
					player.iCurrentIdentity = 0u;
				}
			}
			else
			{
				if (player.iCurrentIdentity >= player.iMaximumIdentity)
				{
					break;
				}

				++player.iCurrentIdentity;
			}
		}
	}

	if (isHolding && 0u == player.iCurrentIdentity)
	{
		player.eStance = profile.eDefaultStance;
		player.iIdentityAccumulator = 0u;
	}
}

// 호출 · CPlayerSkillSystem::Update
void CPlayerSkillSystem::Update_EmberGauge(
	SERVER_PLAYER& player, const PLAYER_RUNTIME_PROFILE& profile, const GUARDIAN_EMBER_PROFILE& ember)
{
	if (0u == profile.iMaximumIdentity)
	{
		return;
	}

	// 판단 1. 기본 자세에서는 변신 게이지 소모가 진행되지 않는다. 누적분을 비워 다음 자세에서 과거 틱이 한꺼번에 소모되지 않게 한다.
	if (player.eStance == profile.eDefaultStance)
	{
		player.iIdentityAccumulator = 0u;
		return;
	}

	/* The full gauge drains over exactly iDragonDurationMs: one gauge unit
	per (durationTicks / maximum) ticks, carried as maximum per tick against
	a durationTicks threshold so integers never drift. */
	const uint32_t durationTicks =
		(std::max)(1u,
				   static_cast<uint32_t>(static_cast<uint64_t>(ember.iDragonDurationMs) * SERVER_TICK_HZ / 1000ull));

	player.iIdentityAccumulator += player.iMaximumIdentity;

	while (player.iIdentityAccumulator >= durationTicks && 0u != player.iCurrentIdentity)
	{
		player.iIdentityAccumulator -= durationTicks;
		--player.iCurrentIdentity;
	}

	if (0u == player.iCurrentIdentity)
	{
		player.eStance = profile.eDefaultStance;
		player.iIdentityAccumulator = 0u;
	}
}

// 주요 호출 · CGameRoom::Stage_PlayerEntry(GameRoom_Admission.cpp), CGameRoom::Transfer_ColosseumMatchTo(GameRoom_Colosseum.cpp)
void CPlayerSkillSystem::Reset_Gauges(SERVER_PLAYER& player, const CGameplayCatalog& catalog)
{
	player.iIdentityAccumulator = 0u;
	player.iEmberSpentOnAction = 0u;

	// 판단 1. 불씨 직업은 일반 게이지 외에 소켓 수도 초기화해야 한다. 직업별 불씨 프로필이 있을 때는 그 최대 소켓 수를 사용한다.
	if (const GUARDIAN_EMBER_PROFILE* ember = catalog.Find_EmberProfile(player.eCharacterClass))
	{
		player.iCurrentIdentity = 0u;
		player.iEmberOrbs = ember->iMaximumSockets;
		player.iEmberLockedSockets = 0u;
		return;
	}

	player.iCurrentIdentity = player.iMaximumIdentity;
	player.iEmberOrbs = 0u;
	player.iEmberLockedSockets = 0u;
}

// 호출 · CPlayerSkillSystem::Update
void CPlayerSkillSystem::Gain_EmberGauge(SERVER_PLAYER& player, const CGameplayCatalog& catalog)
{
	const GUARDIAN_EMBER_PROFILE* ember = catalog.Find_EmberProfile(player.eCharacterClass);
	const PLAYER_RUNTIME_PROFILE* profile = catalog.Find_Player(player.eCharacterClass);

	// 판단 1. 불씨 획득은 해당 직업 프로필과 기본 자세가 모두 확인될 때만 가능하다. 다른 자세에 머문 동안 기본 자세 보상을 중복 지급하지 않는다.
	if (nullptr == ember || nullptr == profile || player.eStance != profile->eDefaultStance)
	{
		return;
	}

	player.iCurrentIdentity = (std::min)(player.iMaximumIdentity, player.iCurrentIdentity + ember->iGaugeGainPerHit);
}

LostArk::Shared::CombatCollision::BODY_CIRCLE_XZ CPlayerSkillSystem::Target_BodyOf(
	const CGameplayCatalog& catalog, const SERVER_WORLD_ENTITY& entity)
{
	return TargetBodyOf(catalog, entity);
}

bool CPlayerSkillSystem::Is_Damageable(const SERVER_WORLD_ENTITY& entity)
{
	return IsDamageable(entity);
}

void CPlayerSkillSystem::Apply_Damage(
	SERVER_PLAYER& player,
	const CGameplayCatalog& catalog,
	const uint32_t serverTick,
	vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents,
	const PLAYER_SKILL_DEFINITION*& skill,
	SERVER_WORLD_ENTITY& target,
	const uint32_t rawDamage,
	const PLAYER_SKILL_HIT* pHit,
	const uint32_t subHitTotal,
	const uint32_t subHitIndex)
{
	/* A raised KoukuSaydon shield turns a frontal hit back on its caster:
		the boss takes nothing and the stagger window sees no lost health. */
	if (CKoukuSaydonLogicRuntime::Is_ShieldReflected(target, player.fPositionX, player.fPositionZ))
	{
		// Each independent channel remains blocked by the same frontal shield.
		// Only the damage Result reflects health damage back to the caster.
		// 판단 1. 방패 반사 범위에서도 원래 HP 피해가 없는 타격은 돌려줄 피해가 없다. 반사 이벤트를 생성하기 전에 걸러낸다.
		if (nullptr != pHit && !OwnsHealthDamage(*pHit))
		{
			return;
		}

		SERVER_WORLD_TO_PLAYER_HIT reflected{};
		reflected.iRawDamage = rawDamage;
		reflected.fSourceX = target.fPositionX;
		reflected.fSourceZ = target.fPositionZ;
		reflected.iServerTick = serverTick;
		(void)CServerCombatHitRuntime::Apply_WorldToPlayer(player, reflected, catalog, outDamageEvents);
		return;
	}

	ApplyPlayerHitDamage(
		target,
		player.iPlayerId,
		player.Is_Guide(),
		skill->iSkillId,
		skill->iStaggerDamage,
		skill->iPartDamage,
		skill->iCounterPower,
		rawDamage,
		catalog,
		player.ActiveBuffs,
		catalog.Find_Player(player.eCharacterClass),
		pHit,
		DamageSpreadOf(catalog, skill->strDamageProfileId),
		subHitTotal,
		subHitIndex,
		player.fPositionX,
		player.fPositionZ,
		player.fSkillAimDirectionX,
		player.fSkillAimDirectionZ,
		serverTick,
		outDamageEvents);
}

uint32_t CPlayerSkillSystem::Resolve_RawDamage(
	SERVER_PLAYER& player, const CGameplayCatalog& catalog, const PLAYER_SKILL_DEFINITION*& skill)
{
	const PLAYER_RUNTIME_PROFILE* playerProfile = catalog.Find_Player(player.eCharacterClass);
	const uint32_t attackPower = nullptr == playerProfile ? 0u : playerProfile->iAttackPower;
	const CGameplayCatalog::DAMAGE_PROFILE* damageProfile = catalog.Find_DamageProfile(skill->strDamageProfileId);
	const uint32_t base =
		// 판단 1. 타격 전용 피해 정의가 없으면 공격력과 스킬의 피해율로 계산한 값을 쓴다. 현재 카탈로그에 있는 정의에 맞춰 산출 경로를 선택한다.
		nullptr == damageProfile
			? CGameplayCatalog::Resolve_Damage(attackPower, catalog.Find_DamageRatePercent(skill->strDamageProfileId))
			: CGameplayCatalog::Resolve_Damage(attackPower, *damageProfile);

	/* Each ember orb the action spent adds the profile percent. */
	const GUARDIAN_EMBER_PROFILE* ember = catalog.Find_EmberProfile(player.eCharacterClass);

	if (nullptr == ember || 0u == player.iEmberSpentOnAction)
	{
		return base;
	}

	const uint64_t boosted =
		static_cast<uint64_t>(base) *
		(100ull + static_cast<uint64_t>(ember->iDamageBonusPercentPerOrb) * player.iEmberSpentOnAction) / 100ull;

	return static_cast<uint32_t>((std::min)(boosted, static_cast<uint64_t>((numeric_limits<uint32_t>::max)())));
}

uint32_t CPlayerSkillSystem::Damage_OfSubHit(
	const uint32_t subHitTotal, const uint64_t totalDamage, const uint32_t index)
{
	return DamageOfSubHit(totalDamage, subHitTotal, index);
}

bool CPlayerSkillSystem::Has_NetEntityId(
	vector<pair<uint8_t, LostArk::Shared::NET_ENTITY_ID>>& entries,
	SERVER_WORLD_ENTITY& entity,
	const uint8_t windowIndex)
{
	for (const auto& entry : entries)
	{
		// 판단 1. 한 대상이 앞 단계에 이미 맞았더라도 다른 타격 창에서 다시 맞을 수 있다. 창 번호와 네트워크 개체 ID가 모두 같아야 중복이다.
		if (entry.first == windowIndex && entry.second == entity.iNetEntityId)
		{
			return true;
		}
	}

	return false;
}

bool CPlayerSkillSystem::Matches_HitWindowTargets(
	SERVER_PLAYER& player, const uint8_t windowIndex, const pair<float, SERVER_PLAYER*>& candidate)
{
	for (const auto& entry : player.HitWindowTargets)
	{
		// 판단 1. 같은 대상인지 확인할 때는 현재 타격 창까지 함께 비교한다. 이전 창의 명중 이력이 다음 창의 유효한 후보를 지우지 않게 한다.
		if (entry.first == windowIndex && entry.second == candidate.second->iNetEntityId)
		{
			return true;
		}
	}

	return false;
}

size_t CPlayerSkillSystem::Remove_HitWindowTargets(
	vector<pair<float, SERVER_PLAYER*>>& entries, SERVER_PLAYER& player, const uint8_t windowIndex)
{
	auto next = entries.begin();

	for (auto it = next; it != entries.end(); ++it)
	{
		const auto& candidate = *it;

		// 판단 1. 이번 타격 창에서 이미 명중한 대상은 후보에서 빼고, 남은 대상만 앞으로 모아 후속 피해 계산에 넘긴다.
		if (Matches_HitWindowTargets(player, windowIndex, candidate))
		{
			continue;
		}

		if (next != it)
		{
			*next = std::move(*it);
		}

		++next;
	}

	const size_t removed = static_cast<size_t>(entries.end() - next);
	entries.erase(next, entries.end());

	return removed;
}

// 호출 · CGameRoom::Update_Players(GameRoom_PlayerSimulation.cpp)
void CPlayerSkillSystem::Update(
	SERVER_PLAYER& player,
	vector<SERVER_WORLD_ENTITY>& worldEntities,
	const CGameplayCatalog& catalog,
	const CServerNavigation* navigation,
	const CServerCollisionSystem* collision,
	const float fixedDeltaSeconds,
	const uint32_t serverTick,
	vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents,
	const SERVER_COLOSSEUM_COMBAT_CONTEXT* pPvPContext) const
{
	// 판단 1. HP가 0이거나 사망 동작인 플레이어의 진행 중 스킬을 끝낸다. 이전 시전의 타격이나 투사체 예약이 살아 있는 행동처럼 진행되지 않게 한다.
	if (PLAYER_ACTION_STATE::DEAD == player.eAction || 0u == player.iCurrentHp)
	{
		player.eAction = PLAYER_ACTION_STATE::DEAD;
		player.iCurrentSkillId = INVALID_SKILL_ID;
		player.hasMoveGoal = false;
		player.iComboStage = 0;
		player.hasBufferedComboInput = false;
		player.PendingCommand.Clear();
		player.Clear_SkillTarget();
		player.Projectiles.clear();
		return;
	}

	/* A falling player is still alive, so the guard above does not catch them.
	The room owns the descent this tick; nothing here may advance. */
	if (PLAYER_ACTION_STATE::FALLING == player.eAction)
	{
		return;
	}

	// 판단 2. 해당 직업의 자원 프로필을 찾은 뒤에만 불씨 전용 게이지인지 확인한다. 모든 캐릭터에 같은 자동 회복과 자원 소모를 적용하지 않는다.
	if (const PLAYER_RUNTIME_PROFILE* identityProfile = catalog.Find_Player(player.eCharacterClass))
	{
		if (const GUARDIAN_EMBER_PROFILE* ember = catalog.Find_EmberProfile(player.eCharacterClass))
		{
			Update_EmberGauge(player, *identityProfile, *ember);
		}
		else
		{
			Update_Identity(player, *identityProfile);
		}
	}

	Update_Projectiles(player, worldEntities, catalog, fixedDeltaSeconds, serverTick, outDamageEvents, pPvPContext);

	// 판단 3. 기술을 사용 중이지 않은 틱은 직업 데이터의 재생률로 자원을 돌려준다. 공격 타이밍 평가를 실행하지 않고 대기 중의 자원 처리로 구분한다.
	if (PLAYER_ACTION_STATE::SKILL != player.eAction)
	{
		(void)serverTick;

		/* Regen is data now: the pool is sized to official CostMp, so the refill
		rate has to come from the same profile document. The accumulator pays out
		exactly resourceRegenPerSecond per second without float drift. */
		if (player.iCurrentResource >= player.iMaximumResource)
		{
			player.iResourceAccumulator = 0;
			return;
		}

		const PLAYER_RUNTIME_PROFILE* profile = catalog.Find_Player(player.eCharacterClass);

		if (nullptr == profile)
		{
			return;
		}

		player.iResourceAccumulator += profile->iResourceRegenPerSecond;

		while (player.iResourceAccumulator >= SERVER_TICK_HZ && player.iCurrentResource < player.iMaximumResource)
		{
			player.iResourceAccumulator -= SERVER_TICK_HZ;
			++player.iCurrentResource;
		}

		return;
	}

	const PLAYER_SKILL_DEFINITION* skill = catalog.Find_Skill(player.iCurrentSkillId);

	// 판단 4. 현재 실행 ID로 기술 정의를 찾지 못하면 기술 행동과 시작 시각을 정리한다. 존재하지 않는 스킬을 기다리는 상태에 플레이어가 묶이지 않는다.
	if (nullptr == skill)
	{
		player.eAction = PLAYER_ACTION_STATE::NONE;
		player.iCurrentSkillId = INVALID_SKILL_ID;
		player.iActionStartTick = 0;
		player.iComboStage = 0;
		player.hasBufferedComboInput = false;
		player.PendingCommand.Clear();
		player.Clear_SkillTarget();
		return;
	}

	player.fActionElapsedSeconds += fixedDeltaSeconds;

	/* A combo's timing lives on the running stage, not on the skill row; the row
	carries stage one so a non-combo path reads the same as before. */
	const size_t stageIndex = 0u == player.iComboStage ? 0u : player.iComboStage - 1u;
	const bool isHold = PLAYER_SKILL_KIND::HOLD == skill->eSkillKind;
	const bool isCounter = PLAYER_SKILL_KIND::COUNTER == skill->eSkillKind;
	const bool hasStage = (PLAYER_SKILL_KIND::COMBO == skill->eSkillKind || isHold || isCounter) &&
						  stageIndex < skill->ComboStages.size();
	const uint32_t durationMs = hasStage ? skill->ComboStages[stageIndex].iActionDurationMs : skill->iActionDurationMs;
	const uint32_t hitMs = hasStage ? skill->ComboStages[stageIndex].iHitTimeMs : skill->iHitTimeMs;
	const uint32_t comboAdvanceMs = hasStage ? skill->ComboStages[stageIndex].iComboAdvanceMs : durationMs;
	const float durationSeconds = static_cast<float>(durationMs) * MILLISECONDS_TO_SECONDS;
	float stepForward = 0.f;
	float stepLateral = 0.f;

	/* A stage advance resets the action clock, so a staged skill reads the
	running stage's own curve on that same clock. */
	const vector<ROOT_MOTION_SAMPLE>& rootMotion =
		hasStage ? skill->ComboStages[stageIndex].RootMotion : skill->RootMotion;

	// 판단 5. 루트 이동 키가 있을 때만 이전·현재 시각의 표본을 나눠 이번 틱의 변위 차를 구한다. 누적 변위를 매 틱 새 이동으로 더하지 않는다.
	if (!rootMotion.empty())
	{
		const float previousSeconds = (std::max)(0.f, player.fActionElapsedSeconds - fixedDeltaSeconds);
		float previousForward = 0.f;
		float previousLateral = 0.f;
		float currentForward = 0.f;
		float currentLateral = 0.f;

		Sample_RootMotion(rootMotion, previousSeconds, previousForward, previousLateral);
		Sample_RootMotion(rootMotion, player.fActionElapsedSeconds, currentForward, currentLateral);
		stepForward = currentForward - previousForward;
		stepLateral = currentLateral - previousLateral;
	}
	else if (skill->fMovementDistance > 0.f && durationSeconds > 0.f)
	{
		stepForward = skill->fMovementDistance / durationSeconds * fixedDeltaSeconds;
	}

	/* Scaling the per-tick delta rather than the curve keeps the authored
	shape - acceleration, pauses, a step back at the end - and only stretches
	how far it carries. The walkable clamp below still applies per tick. */
	stepForward *= skill->fRootMotionScale;
	stepLateral *= skill->fRootMotionScale;

	// 판단 6. 전방·측면 변위가 실제로 생긴 틱에만 조준 기준을 월드 좌표로 바꾼다. 지형과 충돌에 허용된 최종 위치만 플레이어에 반영한다.
	if (0.f != stepForward || 0.f != stepLateral)
	{
		const float rightX = player.fSkillAimDirectionZ;
		const float rightZ = -player.fSkillAimDirectionX;
		const float nextX = player.fPositionX + player.fSkillAimDirectionX * stepForward + rightX * stepLateral;
		const float nextZ = player.fPositionZ + player.fSkillAimDirectionZ * stepForward + rightZ * stepLateral;

		/* The clip keeps producing displacement after the player runs out of
		floor, so each tick is clamped on its own instead of cancelling the
		action: a later tick whose curve bends back inside moves again. */
		SERVER_NAV_POINT reachable{nextX, player.fPositionY, nextZ};

		if (nullptr != navigation && navigation->Is_Loaded())
		{
			bool wasClamped = false;

			Clamp_StepToWalkable(
				*navigation,
				player.fPositionX,
				player.fPositionZ,
				nextX,
				nextZ,
				reachable,
				wasClamped,
				player.fPositionY);
		}

		float resolvedX = reachable.x;
		float resolvedY = reachable.y;
		float resolvedZ = reachable.z;
		bool wasBlocked = false;

		// 판단 6-1. 몸체 충돌을 타고 이동하면 원래 경로는 안전해도 새 접선이 지면 밖으로 나갈 수 있다. 충돌이 해결된 마지막 선분을 네비게이션에서 다시 검사한다.
		if (nullptr == collision || collision->Resolve_PlayerMove(
										player,
										reachable.x,
										reachable.y,
										reachable.z,
										resolvedX,
										resolvedY,
										resolvedZ,
										wasBlocked))
		{
			// A body sweep can redirect a valid dash onto a tangent outside the
			// floor. Revalidate that final segment before committing any position;
			// rejecting it preserves the last safe pose without cancelling the skill.
			bool finalStepAllowed = true;

			// 판단 6-1-1. 이동 자료가 준비됐으면 충돌 해소 후의 좌표를 같은 층의 마지막 보행 가능 위치로 제한한다. 최초 목표 하나의 투영만으로 이동 완료를 인정하지 않는다.
			if (nullptr != navigation && navigation->Is_Loaded())
			{
				SERVER_NAV_POINT finalGround{resolvedX, resolvedY, resolvedZ};
				bool finalStepClamped = false;

				Clamp_StepToWalkable(
					*navigation,
					player.fPositionX,
					player.fPositionZ,
					resolvedX,
					resolvedZ,
					finalGround,
					finalStepClamped,
					player.fPositionY);
				finalStepAllowed = !finalStepClamped;

				// 판단 6-1-1-1. 접선 이동과 지면 사이 Y 차를 메우는 것은 별개의 수직 이동이다. 최종 높이로 옮기며 뒤늦게 벽을 통과하지 않는지도 충돌에 확인한다.
				if (finalStepAllowed && nullptr != collision && resolvedY != finalGround.y)
				{
					// The tangent sweep held Y fixed. Grounding that result is a new
					// vertical move, so it must neither cross nor end inside a body.
					float groundedX = resolvedX, groundedY = resolvedY, groundedZ = resolvedZ;
					bool groundingBlocked = false;
					finalStepAllowed =
						collision->Resolve_CircleMove(
							resolvedX,
							resolvedY,
							resolvedZ,
							resolvedX,
							finalGround.y,
							resolvedZ,
							WorldCollision::PLAYER_HALF_EXTENT_X,
							WorldCollision::PLAYER_HALF_EXTENT_Y,
							WorldCollision::PLAYER_CENTER_OFFSET_Y,
							groundedX,
							groundedY,
							groundedZ,
							groundingBlocked,
							player.iNetEntityId,
							false) &&
						!groundingBlocked &&
						collision->Is_PlayerPositionClear(resolvedX, finalGround.y, resolvedZ, player.iNetEntityId);
				}

				if (finalStepAllowed)
				{
					resolvedY = finalGround.y;
				}
			}

			if (finalStepAllowed)
			{
				player.fPositionX = resolvedX;
				player.fPositionY = resolvedY;
				player.fPositionZ = resolvedZ;
			}
		}
	}

	const float hitSeconds = static_cast<float>(hitMs) * MILLISECONDS_TO_SECONDS;
	const bool holdWithoutDamage = isHold && 3u != player.iComboStage;

	/* The guard stage lands nothing: the damage belongs to the counter it buys. */
	const bool counterWithoutDamage = isCounter && 2u != player.iComboStage;
	const bool dealsDamage = !skill->strDamageProfileId.empty() && !holdWithoutDamage && !counterWithoutDamage;
	const vector<PLAYER_SKILL_HIT>& shapeHits = hasStage ? skill->ComboStages[stageIndex].Hits : skill->Hits;
	const vector<PLAYER_SKILL_PROJECTILE>& projectiles =
		hasStage ? skill->ComboStages[stageIndex].Projectiles : skill->Projectiles;

	// 판단 7. 시전자 도형과 발사체가 나눠 주는 피해는 같은 시전의 총량이다. 시전자 타격부터 개체 타격까지 순번을 맞춰 여러 타격에 똑같은 총 피해를 중복 부여하지 않는다.
	if (dealsDamage && (!shapeHits.empty() || !projectiles.empty()))
	{
		/* The caster's hits and every object's hits split one damage rate:
		caster sub-hits are numbered first, then each projectile's in order. */
		uint32_t subHitCount = 0;

		for (const PLAYER_SKILL_HIT& hit : shapeHits)
		{
			if (OwnsHealthDamage(hit))
			{
				subHitCount += hit.iRepeatCount;
			}
		}

		const uint32_t casterSubHits = subHitCount;

		for (const PLAYER_SKILL_PROJECTILE& projectile : projectiles)
		{
			subHitCount += ProjectileSubHitCount(projectile);
		}

		const uint64_t totalDamage = Resolve_RawDamage(player, catalog, skill);
		const uint32_t subHitTotal = (std::max)(1u, subHitCount);

		const float elapsedMs = player.fActionElapsedSeconds * 1000.f;
		uint32_t projectileSubHitBase = casterSubHits;

		for (size_t index = 0; index < projectiles.size(); ++index)
		{
			const PLAYER_SKILL_PROJECTILE& definition = projectiles[index];
			const uint16_t bit = static_cast<uint16_t>(1u << index);
			const uint32_t subHitBase = projectileSubHitBase;
			projectileSubHitBase += ProjectileSubHitCount(definition);

			if (0u != (player.iSpawnedProjectileMask & bit) || elapsedMs < static_cast<float>(definition.iTimeMs))
			{
				continue;
			}

			player.iSpawnedProjectileMask |= bit;
			SERVER_SKILL_PROJECTILE spawned{};
			spawned.iSkillId = skill->iSkillId;
			spawned.iStageIndex = static_cast<uint8_t>(hasStage ? stageIndex : 0u);
			spawned.iProjectileIndex = static_cast<uint8_t>(index);
			spawned.fDirectionX = player.fSkillAimDirectionX;
			spawned.fDirectionZ = player.fSkillAimDirectionZ;
			spawned.fSpeed = definition.fSpeed;
			spawned.fRemainingSeconds = static_cast<float>(definition.iLifeMs) * MILLISECONDS_TO_SECONDS;
			spawned.iTotalDamage = totalDamage;
			spawned.iSubHitTotal = subHitTotal;
			spawned.iSubHitBase = subHitBase;
			spawned.fPositionX = player.fPositionX;
			spawned.fPositionY = player.fPositionY;
			spawned.fPositionZ = player.fPositionZ;

			/* An AIM origin lands where the aim points, no farther than the
			definition allows; a CASTER origin sits on the caster pushed by the
			authored forward/right offsets. A moving object still starts on the
			caster: its aim only sets the direction. */
			if (PLAYER_PROJECTILE_ORIGIN::AIM == definition.eOrigin &&
				PLAYER_PROJECTILE_KIND::FIXAREA == definition.eKind)
			{
				const float distance = definition.fMaxDistance > 0.f
										   ? (std::min)(player.fSkillAimDistance, definition.fMaxDistance)
										   : player.fSkillAimDistance;

				spawned.fPositionX += spawned.fDirectionX * distance;
				spawned.fPositionZ += spawned.fDirectionZ * distance;
			}
			else
			{
				const float rightX = spawned.fDirectionZ;
				const float rightZ = -spawned.fDirectionX;
				spawned.fPositionX +=
					spawned.fDirectionX * definition.fOffsetForward + rightX * definition.fOffsetRight;
				spawned.fPositionZ +=
					spawned.fDirectionZ * definition.fOffsetForward + rightZ * definition.fOffsetRight;
			}

			if (PLAYER_PROJECTILE_KIND::FIXAREA == definition.eKind)
			{
				spawned.fRemainingDistance = 0.f;
			}
			else
			{
				/* Flies the aim distance clamped to the definition's band; no
				cap means it only stops when its life runs out. */
				spawned.fRemainingDistance =
					definition.fMaxDistance > 0.f
						? (std::min)((std::max)(player.fSkillAimDistance, definition.fMinDistance),
									 definition.fMaxDistance)
						: -1.f;
			}

			player.Projectiles.push_back(std::move(spawned));
		}

		uint32_t subHitIndex = 0;
		uint32_t staggerSubHitIndex = 0;
		size_t colliderRepeatIndex = 0u;
		bool allFired = true;

		/* Every action start clears the fire mask; a window ledger that outlives it is stale. */
		if (player.iAppliedHitMask.none())
		{
			player.HitWindowTargets.clear();
		}

		for (const PLAYER_SKILL_HIT& hit : shapeHits)
		{
			const bool ownsDamage = OwnsHealthDamage(hit);

			for (uint32_t repeat = 0; repeat < hit.iRepeatCount; ++repeat,
						  subHitIndex += ownsDamage ? 1u : 0u,
						  staggerSubHitIndex += hit.iResultKind == 2u ? 1u : 0u,
						  ++colliderRepeatIndex)
			{
				const float fireMs = static_cast<float>(hit.iTimeMs + hit.iRepeatMs * repeat);

				if (elapsedMs < fireMs)
				{
					allFired = false;
					continue;
				}

				/* The shape stays live for the authored notify window and moves
				with the caster, so a lunge judges the targets it passes; each
				target takes one window once. */
				const float closeMs = fireMs + static_cast<float>(hit.iDurationMs);

				if (player.iAppliedHitMask.test(colliderRepeatIndex) && elapsedMs > closeMs)
				{
					continue;
				}

				player.iAppliedHitMask.set(colliderRepeatIndex);

				if (elapsedMs < closeMs)
				{
					allFired = false;
				}

				const uint8_t windowIndex = static_cast<uint8_t>(colliderRepeatIndex);
				size_t windowHits = 0u;

				for (const auto& entry : player.HitWindowTargets)
				{
					if (entry.first == windowIndex)
					{
						++windowHits;
					}
				}

				if (0u != hit.iMaxTargets && windowHits >= hit.iMaxTargets)
				{
					continue;
				}

				const float hitOriginX = player.hasSkillTarget ? player.fSkillTargetX : player.fPositionX;
				const float hitOriginZ = player.hasSkillTarget ? player.fSkillTargetZ : player.fPositionZ;
				vector<pair<float, SERVER_WORLD_ENTITY*>> targets;

				for (SERVER_WORLD_ENTITY& entity : worldEntities)
				{
					if (!Is_Damageable(entity) || Has_NetEntityId(player.HitWindowTargets, entity, windowIndex) ||
						!Hit_ShapeOverlaps(
							hit,
							hitOriginX,
							hitOriginZ,
							player.fSkillAimDirectionX,
							player.fSkillAimDirectionZ,
							Target_BodyOf(catalog, entity)))
					{
						continue;
					}

					const float deltaX = entity.fPositionX - hitOriginX;
					const float deltaZ = entity.fPositionZ - hitOriginZ;
					targets.emplace_back(deltaX * deltaX + deltaZ * deltaZ, &entity);
				}

				std::ranges::sort(targets, {}, &pair<float, SERVER_WORLD_ENTITY*>::first);

				if (0u != hit.iMaxTargets && targets.size() > hit.iMaxTargets - windowHits)
				{
					targets.resize(hit.iMaxTargets - windowHits);
				}

				for (auto& [distanceSquared, target] : targets)
				{
					Apply_Damage(
						player,
						catalog,
						serverTick,
						outDamageEvents,
						skill,
						*target,
						(ownsDamage || hit.iResultKind == 2u)
							? Damage_OfSubHit(
								  subHitTotal,
								  totalDamage,
								  hit.iResultKind == 2u ? staggerSubHitIndex : subHitIndex)
							: 0u,
						&hit,
						subHitTotal,
						hit.iResultKind == 2u ? staggerSubHitIndex : subHitIndex);
					player.HitWindowTargets.emplace_back(windowIndex, target->iNetEntityId);
				}

				auto playerTargets = ColosseumTargets(
					pPvPContext,
					player,
					hit,
					hitOriginX,
					player.hasSkillTarget ? player.fSkillTargetY : player.fPositionY,
					hitOriginZ,
					player.fSkillAimDirectionX,
					player.fSkillAimDirectionZ);

				Remove_HitWindowTargets(playerTargets, player, windowIndex);
				windowHits += targets.size();

				const size_t remainingTargets = hit.iMaxTargets ? hit.iMaxTargets - windowHits : playerTargets.size();

				if (playerTargets.size() > remainingTargets)
				{
					playerTargets.resize(remainingTargets);
				}

				for (auto& [distanceSquared, target] : playerTargets)
				{
					ApplyColosseumPlayerHitDamage(
						*target,
						player,
						*skill,
						catalog,
						&hit,
						totalDamage,
						subHitTotal,
						subHitIndex,
						hitOriginX,
						hitOriginZ,
						serverTick,
						*pPvPContext,
						outDamageEvents);
					player.HitWindowTargets.emplace_back(windowIndex, target->iNetEntityId);
				}

				if (!targets.empty() || !playerTargets.empty())
				{
					Gain_EmberGauge(player, catalog);
				}
			}
		}

		const uint16_t expectedProjectileMask =
			projectiles.empty() ? 0u : static_cast<uint16_t>((1u << projectiles.size()) - 1u);

		if (allFired && (player.iSpawnedProjectileMask & expectedProjectileMask) == expectedProjectileMask)
		{
			player.hasAppliedSkillDamage = true;
		}
	}
	// 판단 7-1. 별도 타격 도형이 없는 단발 피해는 명중 시각에 도달했고 이 시전의 피해가 아직 적용되지 않았을 때만 근처 대상을 찾는다.
	else if (dealsDamage && !player.hasAppliedSkillDamage && player.fActionElapsedSeconds >= hitSeconds)
	{
		SERVER_WORLD_ENTITY* closestBoss = nullptr;
		float closestDistanceSquared = 0.f;
		const float hitOriginX = player.hasSkillTarget ? player.fSkillTargetX : player.fPositionX;
		const float hitOriginZ = player.hasSkillTarget ? player.fSkillTargetZ : player.fPositionZ;
		const LostArk::Shared::CombatCollision::CIRCLE_XZ skillCircle{hitOriginX, hitOriginZ, skill->fMaximumRange};

		for (SERVER_WORLD_ENTITY& entity : worldEntities)
		{
			if (!Is_Damageable(entity))
			{
				continue;
			}

			const float deltaX = entity.fPositionX - hitOriginX;
			const float deltaZ = entity.fPositionZ - hitOriginZ;
			const float distanceSquared = deltaX * deltaX + deltaZ * deltaZ;

			if (LostArk::Shared::CombatCollision::Circles_Overlap(skillCircle, Target_BodyOf(catalog, entity)) &&
				(nullptr == closestBoss || distanceSquared < closestDistanceSquared))
			{
				closestDistanceSquared = distanceSquared;
				closestBoss = &entity;
			}
		}

		PLAYER_SKILL_HIT fallbackShape{};
		fallbackShape.iAreaType = 1u;
		fallbackShape.fRange = skill->fMaximumRange;

		auto playerTargets = ColosseumTargets(
			pPvPContext,
			player,
			fallbackShape,
			hitOriginX,
			player.hasSkillTarget ? player.fSkillTargetY : player.fPositionY,
			hitOriginZ,
			player.fSkillAimDirectionX,
			player.fSkillAimDirectionZ);

		if (!playerTargets.empty() && (!closestBoss || playerTargets.front().first < closestDistanceSquared))
		{
			ApplyColosseumPlayerHitDamage(
				*playerTargets.front().second,
				player,
				*skill,
				catalog,
				nullptr,
				Resolve_RawDamage(player, catalog, skill),
				1u,
				0u,
				hitOriginX,
				hitOriginZ,
				serverTick,
				*pPvPContext,
				outDamageEvents);
			Gain_EmberGauge(player, catalog);
		}
		else if (nullptr != closestBoss)
		{
			Apply_Damage(
				player,
				catalog,
				serverTick,
				outDamageEvents,
				skill,
				*closestBoss,
				Resolve_RawDamage(player, catalog, skill),
				nullptr,
				1u,
				0u);
			Gain_EmberGauge(player, catalog);
		}

		player.hasAppliedSkillDamage = true;
	}

	const bool holdLeavesLoop = isHold && 2u == player.iComboStage && player.hasReleasedHold;

	/* A start stage whose comboAdvanceMs ends before its own motion is a
	branching take-off (Guardian Knight glide): held past that point it hands
	off to the loop right there, released before it the motion plays out to its
	own landing and the action ends without the loop or the end stage. A start
	stage advancing at its full length keeps the charge contract, where an
	early release still fires the end stage. */
	const bool holdBranchStart = isHold && 1u == player.iComboStage && comboAdvanceMs < durationMs;
	const bool holdBranchesToLoop =
		holdBranchStart && !player.hasReleasedHold &&
		player.fActionElapsedSeconds >= static_cast<float>(comboAdvanceMs) * MILLISECONDS_TO_SECONDS;
	const bool holdEndsAfterStart =
		holdBranchStart && player.hasReleasedHold && player.fActionElapsedSeconds >= durationSeconds;
	const bool holdSkipsLoop = isHold && 1u == player.iComboStage && !holdBranchStart && player.hasReleasedHold &&
							   player.fActionElapsedSeconds >= durationSeconds;

	/* A counter never advances on its own clock: only a hit taken inside the
	guard window promotes it, which Try_Counter does. */
	const bool isCombo = PLAYER_SKILL_KIND::COMBO == skill->eSkillKind;
	const bool hasFollowingStage = hasStage && static_cast<size_t>(player.iComboStage) < skill->ComboStages.size();
	const bool automaticComboStage =
		isCombo && hasFollowingStage && Is_AutomaticComboStage(skill->ComboStages[stageIndex]);
	const bool hasNextStage = hasStage && !isCounter &&
							  (isHold ? static_cast<size_t>(player.iComboStage) < skill->ComboStages.size()
									  : hasFollowingStage && (automaticComboStage || player.hasBufferedComboInput));
	const bool reachedComboBoundary =
		isCombo && player.fActionElapsedSeconds >= static_cast<float>(comboAdvanceMs) * MILLISECONDS_TO_SECONDS;
	const bool stageDamageComplete = !dealsDamage || player.hasAppliedSkillDamage;
	const bool hasPendingExplicit = PLAYER_PENDING_COMMAND_KIND::NONE != player.PendingCommand.eKind;

	/* comboAdvanceMs is the COMBO continuation boundary. A manual stage needs a
	buffered press; an automatic stage owns a full-duration boundary. MOVE/SKILL
	still keeps the current animation locked through its authored duration. */
	/* A pending explicit command may replace a manual COMBO at its current full
	stage boundary.  An automatic COMBO is one authored action, however, so keep
	the pending intent across every automatic stage and commit it only after the
	last motion completes. */
	const bool defersPendingThroughAutomaticChain = hasPendingExplicit && automaticComboStage && hasNextStage;
	const bool commitsPendingExplicit = hasPendingExplicit && !defersPendingThroughAutomaticChain &&
										stageDamageComplete && player.fActionElapsedSeconds >= durationSeconds;

	/* hitTimeMs only owns damage. Continuation waits for the authored combo
	boundary, keeping the current stage's presentation/root motion intact. */
	const bool advancesComboStage = reachedComboBoundary && stageDamageComplete && hasNextStage &&
									(!hasPendingExplicit || defersPendingThroughAutomaticChain);

	// 판단 8. 콤보 연계·홀드 루프·시간 만료는 서로 다른 종료 이유다. 현재 단계가 왜 끝났는지에 따라 다음 단계 또는 보류한 명령을 이어 간다.
	if (advancesComboStage || commitsPendingExplicit || holdLeavesLoop || holdBranchesToLoop ||
		player.fActionElapsedSeconds >= durationSeconds)
	{
		// 판단 8-1. 새 명령으로 교체되지 않은 후속 단계는 그 입력이 지정한 조준과 이동을 이어받는다. 최신 마우스 위치만 보고 이미 예약한 콤보의 방향을 바꾸지 않는다.
		if (!commitsPendingExplicit && hasNextStage && !holdEndsAfterStart)
		{
			/* The press that bought this stage aimed somewhere, and that is where
			the stage plays: facing and root motion both turn to it. A hold
			advances on its own clock, so it keeps the facing it started with. */
			if (player.hasBufferedComboInput)
			{
				player.fSkillAimDirectionX = player.fBufferedComboAimX;
				player.fSkillAimDirectionZ = player.fBufferedComboAimZ;
				player.fSkillAimDistance = player.fBufferedComboAimDistance;
				player.fYawDegrees =
					std::atan2(player.fBufferedComboAimX, player.fBufferedComboAimZ) * RADIANS_TO_DEGREES;
			}

			player.iComboStage = holdSkipsLoop || holdLeavesLoop ? 3u : player.iComboStage + 1u;
			player.hasBufferedComboInput = false;
			player.fActionElapsedSeconds = 0.f;
			player.hasAppliedSkillDamage = false;
			player.iAppliedHitMask = 0;
			player.iSpawnedProjectileMask = 0;
			// The client treats a changed start tick as a new action edge, which
			// is how it learns to play the next stage's clip.
			player.iActionStartTick = 0u == serverTick ? 1u : serverTick;
		}
		else
		{
			Commit_StanceChange(player, *skill, catalog);
			player.eAction = PLAYER_ACTION_STATE::NONE;
			player.iCurrentSkillId = INVALID_SKILL_ID;
			player.iActionStartTick = 0;
			player.fActionElapsedSeconds = 0.f;
			player.hasAppliedSkillDamage = false;
			player.iAppliedHitMask = 0;
			player.iSpawnedProjectileMask = 0;
			player.iComboStage = 0;
			player.hasBufferedComboInput = false;
			player.hasReleasedHold = false;
			player.Clear_SkillTarget();
			/* A pending explicit command deliberately survives this action reset;
			GameRoom consumes it immediately after Update from the final position. */
		}
	}
}

// 호출 · CPlayerSkillSystem::Update
void CPlayerSkillSystem::Update_Projectiles(
	SERVER_PLAYER& player,
	vector<SERVER_WORLD_ENTITY>& worldEntities,
	const CGameplayCatalog& catalog,
	const float fixedDeltaSeconds,
	const uint32_t serverTick,
	vector<LostArk::Shared::DAMAGE_EVENT>& outDamageEvents,
	const SERVER_COLOSSEUM_COMBAT_CONTEXT* pPvPContext)
{
	// 판단 1. 살아 있는 투사체를 갱신하고 만료된 항목은 제자리에서 지운다. 지운 자리에는 다음 투사체가 당겨지므로 그때는 인덱스를 올리지 않는다.
	for (size_t index = 0; index < player.Projectiles.size();)
	{
		SERVER_SKILL_PROJECTILE& projectile = player.Projectiles[index];
		const PLAYER_SKILL_DEFINITION* skill = catalog.Find_Skill(projectile.iSkillId);
		const vector<PLAYER_SKILL_PROJECTILE>* definitions = nullptr;

		if (nullptr != skill)
		{
			definitions = projectile.iStageIndex < skill->ComboStages.size() &&
								  !skill->ComboStages[projectile.iStageIndex].Projectiles.empty()
							  ? &skill->ComboStages[projectile.iStageIndex].Projectiles
							  : &skill->Projectiles;
		}

		if (nullptr == definitions || projectile.iProjectileIndex >= definitions->size())
		{
			player.Projectiles.erase(player.Projectiles.begin() + index);
			continue;
		}

		const PLAYER_SKILL_PROJECTILE& definition = (*definitions)[projectile.iProjectileIndex];

		/* Move first, then judge at the new pose: a missile that reaches its
		distance this tick still lands the hits at the point it stopped. */
		projectile.fElapsedSeconds += fixedDeltaSeconds;
		projectile.fRemainingSeconds -= fixedDeltaSeconds;

		// 판단 1-1. 이동 속도가 있는 발사체만 고정 시간만큼 전진한다. 남은 사거리가 정해진 발사체는 이번 한 걸음이 그 거리를 넘지 못하게 한다.
		if (projectile.fSpeed > 0.f)
		{
			float step = projectile.fSpeed * fixedDeltaSeconds;

			if (projectile.fRemainingDistance >= 0.f)
			{
				step = (std::min)(step, projectile.fRemainingDistance);
				projectile.fRemainingDistance -= step;
			}

			projectile.fPositionX += projectile.fDirectionX * step;
			projectile.fPositionZ += projectile.fDirectionZ * step;
		}

		const bool expired =
			projectile.fRemainingSeconds <= 0.f || (projectile.fSpeed > 0.f && 0.f == projectile.fRemainingDistance);

		uint32_t subHitIndex = projectile.iSubHitBase;
		uint32_t staggerSubHitIndex = projectile.iSubHitBase;
		size_t timedIndex = 0u;

		for (size_t hitIndex = 0; hitIndex < definition.Hits.size(); ++hitIndex)
		{
			const PLAYER_PROJECTILE_HIT& hit = definition.Hits[hitIndex];
			const bool ownsDamage = OwnsHealthDamage(hit.Hit);

			// 판단 1-2. 접촉형 발사체는 현재 도형 안의 대상마다 이전 적용 회차를 확인한다. 먼저 맞은 한 명이 남은 사람의 타격을 소모하지 않게 한다.
			if (hit.isContact)
			{
				/* Every damageable body inside the shape right now takes the
				next repeat it is owed; a target already at the count is done. */
				for (SERVER_WORLD_ENTITY& entity : worldEntities)
				{
					if (!IsDamageable(entity) || !Hit_ShapeOverlaps(
													 hit.Hit,
													 projectile.fPositionX,
													 projectile.fPositionZ,
													 projectile.fDirectionX,
													 projectile.fDirectionZ,
													 TargetBodyOf(catalog, entity)))
					{
						continue;
					}

					SERVER_PROJECTILE_CONTACT_MARK* mark = nullptr;

					for (SERVER_PROJECTILE_CONTACT_MARK& existing : projectile.ContactMarks)
					{
						if (existing.iNetEntityId == entity.iNetEntityId && existing.iHitIndex == hitIndex)
						{
							mark = &existing;
							break;
						}
					}

					if (nullptr == mark)
					{
						SERVER_PROJECTILE_CONTACT_MARK fresh{};
						fresh.iNetEntityId = entity.iNetEntityId;
						fresh.iHitIndex = static_cast<uint8_t>(hitIndex);
						projectile.ContactMarks.push_back(fresh);
						mark = &projectile.ContactMarks.back();
					}

					if (mark->iAppliedCount >= hit.Hit.iRepeatCount || projectile.fElapsedSeconds < mark->fNextSeconds)
					{
						continue;
					}

					ApplyPlayerHitDamage(
						entity,
						player.iPlayerId,
						player.Is_Guide(),
						projectile.iSkillId,
						skill->iStaggerDamage,
						skill->iPartDamage,
						skill->iCounterPower,
						(ownsDamage || hit.Hit.iResultKind == 2u)
							? DamageOfSubHit(
								  projectile.iTotalDamage,
								  projectile.iSubHitTotal,
								  (hit.Hit.iResultKind == 2u ? staggerSubHitIndex : subHitIndex) + mark->iAppliedCount)
							: 0u,
						catalog,
						player.ActiveBuffs,
						catalog.Find_Player(player.eCharacterClass),
						&hit.Hit,
						DamageSpreadOf(catalog, skill->strDamageProfileId),
						projectile.iSubHitTotal,
						(hit.Hit.iResultKind == 2u ? staggerSubHitIndex : subHitIndex) + mark->iAppliedCount,
						projectile.fPositionX,
						projectile.fPositionZ,
						projectile.fDirectionX,
						projectile.fDirectionZ,
						serverTick,
						outDamageEvents);
					++mark->iAppliedCount;
					mark->fNextSeconds =
						projectile.fElapsedSeconds + static_cast<float>(hit.Hit.iRepeatMs) * MILLISECONDS_TO_SECONDS;
				}

				// Player bodies share the projectile's contact ledger and repeat clock.
				for (auto& [distanceSquared, target] : ColosseumTargets(
						 pPvPContext,
						 player,
						 hit.Hit,
						 projectile.fPositionX,
						 projectile.fPositionY,
						 projectile.fPositionZ,
						 projectile.fDirectionX,
						 projectile.fDirectionZ))
				{
					auto mark = projectile.ContactMarks.begin();

					for (; mark != projectile.ContactMarks.end(); ++mark)
					{
						const auto& entry = *mark;

						if (entry.iNetEntityId == target->iNetEntityId && entry.iHitIndex == hitIndex)
						{
							break;
						}
					}

					// 판단 1-2-1. 처음 만난 대상은 이 타격 번호가 등록한 대상 수를 확인한 뒤 접촉 기록을 만든다. 최대 인원을 넘어선 영구 기록이 생기지 않게 한다.
					if (mark == projectile.ContactMarks.end())
					{
						const auto count = std::ranges::count(
							projectile.ContactMarks,
							hitIndex,
							&SERVER_PROJECTILE_CONTACT_MARK::iHitIndex);

						if (hit.Hit.iMaxTargets && count >= hit.Hit.iMaxTargets)
						{
							continue;
						}

						SERVER_PROJECTILE_CONTACT_MARK fresh{};
						fresh.iNetEntityId = target->iNetEntityId;
						fresh.iHitIndex = static_cast<uint8_t>(hitIndex);
						projectile.ContactMarks.push_back(fresh);
						mark = projectile.ContactMarks.end() - 1;
					}

					if (mark->iAppliedCount >= hit.Hit.iRepeatCount || projectile.fElapsedSeconds < mark->fNextSeconds)
					{
						continue;
					}

					ApplyColosseumPlayerHitDamage(
						*target,
						player,
						*skill,
						catalog,
						&hit.Hit,
						projectile.iTotalDamage,
						projectile.iSubHitTotal,
						subHitIndex + mark->iAppliedCount,
						projectile.fPositionX,
						projectile.fPositionZ,
						serverTick,
						*pPvPContext,
						outDamageEvents);
					++mark->iAppliedCount;
					mark->fNextSeconds =
						projectile.fElapsedSeconds + static_cast<float>(hit.Hit.iRepeatMs) * MILLISECONDS_TO_SECONDS;
				}

				if (ownsDamage)
				{
					subHitIndex += hit.Hit.iRepeatCount;
				}

				if (hit.Hit.iResultKind == 2u)
				{
					staggerSubHitIndex += hit.Hit.iRepeatCount;
				}

				continue;
			}

			/* A timed hit fires once per repeat on its own schedule from spawn,
			on everything the shape covers at that moment; a missile that has
			already stopped keeps firing where it stands until its life ends. */
			for (uint32_t repeat = 0; repeat < hit.Hit.iRepeatCount; ++repeat,
						  subHitIndex += ownsDamage ? 1u : 0u,
						  staggerSubHitIndex += hit.Hit.iResultKind == 2u ? 1u : 0u,
						  ++timedIndex)
			{
				if (projectile.iAppliedTimedMask.test(timedIndex))
				{
					continue;
				}

				const float fireSeconds =
					static_cast<float>(hit.Hit.iTimeMs + hit.Hit.iRepeatMs * repeat) * MILLISECONDS_TO_SECONDS;

				if (projectile.fElapsedSeconds < fireSeconds)
				{
					continue;
				}

				projectile.iAppliedTimedMask.set(timedIndex);
				vector<pair<float, SERVER_WORLD_ENTITY*>> targets;

				for (SERVER_WORLD_ENTITY& entity : worldEntities)
				{
					if (!IsDamageable(entity) || !Hit_ShapeOverlaps(
													 hit.Hit,
													 projectile.fPositionX,
													 projectile.fPositionZ,
													 projectile.fDirectionX,
													 projectile.fDirectionZ,
													 TargetBodyOf(catalog, entity)))
					{
						continue;
					}

					const float deltaX = entity.fPositionX - projectile.fPositionX;
					const float deltaZ = entity.fPositionZ - projectile.fPositionZ;
					targets.emplace_back(deltaX * deltaX + deltaZ * deltaZ, &entity);
				}

				std::ranges::sort(targets, {}, &pair<float, SERVER_WORLD_ENTITY*>::first);

				if (0u != hit.Hit.iMaxTargets && targets.size() > hit.Hit.iMaxTargets)
				{
					targets.resize(hit.Hit.iMaxTargets);
				}

				for (auto& [distanceSquared, target] : targets)
				{
					ApplyPlayerHitDamage(
						*target,
						player.iPlayerId,
						player.Is_Guide(),
						projectile.iSkillId,
						skill->iStaggerDamage,
						skill->iPartDamage,
						skill->iCounterPower,
						(ownsDamage || hit.Hit.iResultKind == 2u)
							? DamageOfSubHit(
								  projectile.iTotalDamage,
								  projectile.iSubHitTotal,
								  hit.Hit.iResultKind == 2u ? staggerSubHitIndex : subHitIndex)
							: 0u,
						catalog,
						player.ActiveBuffs,
						catalog.Find_Player(player.eCharacterClass),
						&hit.Hit,
						DamageSpreadOf(catalog, skill->strDamageProfileId),
						projectile.iSubHitTotal,
						hit.Hit.iResultKind == 2u ? staggerSubHitIndex : subHitIndex,
						projectile.fPositionX,
						projectile.fPositionZ,
						projectile.fDirectionX,
						projectile.fDirectionZ,
						serverTick,
						outDamageEvents);
				}

				auto playerTargets = ColosseumTargets(
					pPvPContext,
					player,
					hit.Hit,
					projectile.fPositionX,
					projectile.fPositionY,
					projectile.fPositionZ,
					projectile.fDirectionX,
					projectile.fDirectionZ);
				const size_t remainingTargets =
					hit.Hit.iMaxTargets ? hit.Hit.iMaxTargets - targets.size() : playerTargets.size();

				if (playerTargets.size() > remainingTargets)
				{
					playerTargets.resize(remainingTargets);
				}

				for (auto& [distanceSquared, target] : playerTargets)
				{
					ApplyColosseumPlayerHitDamage(
						*target,
						player,
						*skill,
						catalog,
						&hit.Hit,
						projectile.iTotalDamage,
						projectile.iSubHitTotal,
						subHitIndex,
						projectile.fPositionX,
						projectile.fPositionZ,
						serverTick,
						*pPvPContext,
						outDamageEvents);
				}
			}
		}

		if (expired)
		{
			player.Projectiles.erase(player.Projectiles.begin() + index);
		}
		else
		{
			++index;
		}
	}
}

// 주요 호출 · CPlayerSkillSystem::Update, CGameRoom::Update_Colosseum(GameRoom_Colosseum.cpp)
void CPlayerSkillSystem::Clamp_StepToWalkable(
	const CServerNavigation& navigation,
	const float startX,
	const float startZ,
	const float desiredX,
	const float desiredZ,
	SERVER_NAV_POINT& outPoint,
	bool& outWasClamped,
	const float startY)
{
	outWasClamped = false;
	SERVER_NAV_POINT start{};

	// 판단 1. 출발점부터 보행 표면에 올릴 수 없으면 이동 경로를 검증할 기준점이 없다. XZ를 출발점에 남기고 이동이 제한됐음을 알린다.
	if (!navigation.Sample_Position(startX, startZ, start, startY))
	{
		/* Standing off the grid already; refuse the step rather than snap to a
		cell the player never walked to. */
		outWasClamped = true;
		outPoint = {startX, outPoint.y, startZ};
		return;
	}

	const float deltaX = desiredX - startX;
	const float deltaZ = desiredZ - startZ;
	const float distance = std::sqrt(deltaX * deltaX + deltaZ * deltaZ);

	/* Walk the whole segment in sub-cell increments. Testing the destination
	alone is what lets a long dash cross a blocked band and call the open floor
	behind it reachable, so every sample along the way has to answer, and the
	first refusal is where the player stops. */
	float reachableRatio = 0.f;
	float blockedRatio = 1.f;
	bool wasBlocked = false;
	SERVER_NAV_POINT reachable = start;
	const float cellSize = navigation.Get_CellSize();
	constexpr int MAX_MARCH_SAMPLES = 256;
	const int marchSamples = (cellSize > 0.f && distance > 0.f)
								 ? (std::min)(MAX_MARCH_SAMPLES, static_cast<int>(distance / (cellSize * 0.5f)) + 1)
								 : 1;

	for (int sample = 1; sample <= marchSamples; ++sample)
	{
		const float ratio = static_cast<float>(sample) / static_cast<float>(marchSamples);
		const bool isLastSample = sample == marchSamples;
		const float sampleX = isLastSample ? desiredX : startX + deltaX * ratio;
		const float sampleZ = isLastSample ? desiredZ : startZ + deltaZ * ratio;
		SERVER_NAV_POINT sampled{};

		if (!navigation.Resolve_TraversalStep(reachable.x, reachable.z, sampleX, sampleZ, sampled, reachable.y))
		{
			blockedRatio = ratio;
			wasBlocked = true;
			break;
		}

		reachableRatio = ratio;
		reachable = sampled;
	}

	if (!wasBlocked)
	{
		outPoint = reachable;
		return;
	}

	outWasClamped = true;

	/* Bisect the one bracket that straddles the boundary so the stop lands
	against the wall instead of up to half a cell short of it. */
	constexpr int CLAMP_BISECTION_STEPS = 12;

	for (int step = 0; step < CLAMP_BISECTION_STEPS; ++step)
	{
		const float midRatio = (reachableRatio + blockedRatio) * 0.5f;
		SERVER_NAV_POINT sampled{};

		if (navigation.Resolve_TraversalStep(
				reachable.x,
				reachable.z,
				startX + deltaX * midRatio,
				startZ + deltaZ * midRatio,
				sampled,
				reachable.y))
		{
			reachableRatio = midRatio;
			reachable = sampled;
		}
		else
		{
			blockedRatio = midRatio;
		}
	}

	outPoint = reachable;
}

// 호출 · CPlayerSkillSystem::Try_StartInternal
void CPlayerSkillSystem::Apply_EmberOnStart(
	SERVER_PLAYER& player, const PLAYER_SKILL_DEFINITION& skill, const CGameplayCatalog& catalog)
{
	const GUARDIAN_EMBER_PROFILE* ember = catalog.Find_EmberProfile(player.eCharacterClass);

	if (nullptr == ember)
	{
		return;
	}

	/* A spending skill is never refused for lack of ember (original rule): it
	takes what is there and only that much boosts its damage. */
	const uint32_t spent = (std::min)(player.iEmberOrbs, skill.iEmberCost);
	player.iEmberOrbs -= spent;
	player.iEmberSpentOnAction = spent;

	// 판단 1. 불씨 소켓을 잠그는 스킬이면 직업의 최대 소켓 수를 넘지 않게 잠금 수를 늘린다. 없는 소켓까지 다음 스킬 자원으로 집계하지 않는다.
	if (skill.locksEmberSocket)
	{
		player.iEmberLockedSockets = (std::min)(ember->iMaximumSockets, player.iEmberLockedSockets + 1u);
	}

	const uint32_t capacity = ember->iMaximumSockets - player.iEmberLockedSockets;
	player.iEmberOrbs = (std::min)(capacity, player.iEmberOrbs + skill.iEmberGain);
}

NS_END
