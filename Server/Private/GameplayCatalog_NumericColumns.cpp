// 수치 변경 후보를 만들 때 원본 행에서 정확한 열을 찾고 같은 숫자 표기를 사용한다.
#include "GameplayBootstrapFields.h"
#include "Server_Defines.h"
#include "GameplayNumericColumns.h"
#include <locale>

NS_BEGIN(LostArk::Server::GameplayBootstrap)

static void Add_Columns(
	const std::vector<std::string_view>& fields,
	std::vector<GameplayBootstrap::NUMERIC_COLUMN>& columns,
	NUMERIC_DOMAIN domain,
	const char* field,
	std::size_t column,
	bool integral = true)
{
	if (column < fields.size())
	{
		columns.push_back({domain, string(fields[1]), field, column, integral});
	}
}

// 주요 호출 · CGameplayCatalog::Build_NumericBalanceReceiptHashes(GameplayCatalog.cpp), CGameplayCatalog::Build_NumericBalanceSnapshot(GameplayCatalog.cpp)
vector<NUMERIC_COLUMN> Numeric_Columns(const vector<string_view>& fields)
{
	vector<NUMERIC_COLUMN> columns;

	if (fields.size() < 2u)
	{
		return columns;
	}

	// 판단 1. 숫자로 보이는 열이라도 행 종류에 따라 HP, 비용 또는 식별자일 수 있다. 행별로 편집 가능한 열만 밸런스 수치에 포함한다.
	if (fields[0] == "PLAYER")
	{
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "maximumHp", 2);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "maximumResource", 3);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "resourceRegenPerSecond", 4);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "attackPower", 5);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "defense", 6);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "moveSpeed", 7, false);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "defenseStanceMoveSpeedScale", 8, false);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "maximumIdentity", 9);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "identityRegenPerSecond", 10);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "identityDrainPerSecond", 11);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "identityStanceSwitchCost", 12);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "criticalChancePercent", 15);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PLAYER, "criticalDamagePercent", 16);
	}
	else if (fields[0] == "SKILL")
	{
		Add_Columns(fields, columns, NUMERIC_DOMAIN::SKILL, "cooldownMs", 5);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::SKILL, "actionDurationMs", 6);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::SKILL, "hitTimeMs", 7);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::SKILL, "resourceCost", 8);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::SKILL, "identityCost", 9);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::SKILL, "movementDistance", 10, false);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::SKILL, "maximumRange", 11, false);
	}
	else if (fields[0] == "SKILLCOMBATTRAITS")
	{
		Add_Columns(fields, columns, NUMERIC_DOMAIN::SKILL, "staggerDamage", 2);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::SKILL, "partDamage", 3);
	}
	// 판단 1-1. 피해 행에 추가 계수·가산값이 쓰이는지 확인해 실제로 편집 가능한 피해 비율 열을 고른다. 같은 종류의 행도 수식이 다르면 같은 열을 무조건 노출하지 않는다.
	else if (fields[0] == "DAMAGE")
	{
		double coefficient = 0., addend = 0.;

		if (fields.size() < 5u || (ParseNumber(fields[3], coefficient) && ParseNumber(fields[4], addend) &&
								   coefficient == 0. && addend == 0.))
		{
			Add_Columns(fields, columns, NUMERIC_DOMAIN::DAMAGE, "damageRatePercent", 2);
		}

		Add_Columns(fields, columns, NUMERIC_DOMAIN::DAMAGE, "attackCoefficientBp", 3);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::DAMAGE, "damageAddend", 4);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::DAMAGE, "damageSpreadPercent", 5);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::DAMAGE, "bossHealthBarDamage", 6);
	}
	else if (fields[0] == "BOSS")
	{
		Add_Columns(fields, columns, NUMERIC_DOMAIN::BOSS, "maximumHp", 3);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::BOSS, "maximumHealthBars", 4);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::BOSS, "attackPower", 5);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::BOSS, "collisionRadius", 6, false);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::BOSS, "engageDistance", 7, false);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::BOSS, "moveSpeed", 8, false);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::BOSS, "damageReferenceHp", 11);
	}
	// 판단 1-1-1. 쿠크 광기 행은 피해 획득률과 개별 기믹 계수를 별도 열로 제공한다. 편집기가 하나의 게이지 증가량으로 합치지 않도록 각 열을 도메인 이름으로 연결한다.
	else if (fields[0] == "KOUKUMADNESS")
	{
		Add_Columns(fields, columns, NUMERIC_DOMAIN::MADNESS, "damageGainPercent", 4);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::MADNESS, "ballGainPercent", 5);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::MADNESS, "ballMultiplierPercent", 6);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::MADNESS, "ballRadiusM", 7, false);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::MADNESS, "dollGainPercent", 8);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::MADNESS, "dollMultiplierPercent", 9);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::MADNESS, "dollRadiusM", 10, false);
		Add_Columns(fields, columns, NUMERIC_DOMAIN::MADNESS, "specialIntervalMs", 11);

		for (auto& column : columns)
		{
			column.id = "KOUKUSAYDON";
		}
	}
	// 판단 1-1-1-1. 고정 피해와 최대 HP 비율 피해는 같은 결과 행에서 서로 다른 열을 쓴다. 종류에 맞는 열과 단위를 연결해 수치 변경이 다른 결과 값을 바꾸지 않게 한다.
	else if (
		fields[0] == "PATTERNLOGICOUTCOME" && fields.size() >= 10u &&
		(fields[6] == "MAX_HP_PERCENT_DAMAGE" || fields[6] == "FIXED_DAMAGE"))
	{
		Add_Columns(
			fields,
			columns,
			NUMERIC_DOMAIN::PATTERN_DAMAGE,
			fields[6] == "FIXED_DAMAGE" ? "fixedDamage" : "maxHpDamagePercent",
			fields[6] == "FIXED_DAMAGE" ? 10u : 7u);

		if (!columns.empty())
		{
			columns.back().id = "O|" + string(fields[1]) + "|" + string(fields[2]) + "|" + string(fields[3]) + "|" +
								string(fields[4]) + "|" + string(fields[5]);
		}
	}
	else if (fields[0] == "PATTERNATTACKHIT" && fields.size() >= 25u && fields[22] == "MAX_HP_PERCENT")
	{
		Add_Columns(fields, columns, NUMERIC_DOMAIN::PATTERN_DAMAGE, "maxHpDamagePercent", 23u);
		columns.back().id = "H|" + string(fields[1]) + "|" + string(fields[2]) + "|" + string(fields[3]) + "|" +
							string(fields[4]) + "|" + string(fields[5]) + "|" + string(fields[6]);
	}
	else if (fields[0] == "RAIDSTAGGER" && fields.size() == 2u)
	{
		Add_Columns(fields, columns, NUMERIC_DOMAIN::STAGGER, "staggerGaugeMaximum", 1);
		columns.back().id = "RAID_COMMON";
	}

	return columns;
}

// 주요 호출 · CGameplayCatalog::Build_NumericBalanceSnapshot(GameplayCatalog.cpp), CGameplayCatalog::Load_NumericBalancePatch(GameplayCatalog.cpp)
NUMERIC_KEY Numeric_Key(const NUMERIC_DOMAIN domain, const string& id, const string& field)
{
	return std::make_tuple(domain, id, field);
}

// 호출 · CGameplayCatalog::Build_NumericBalanceSnapshot(GameplayCatalog.cpp), CGameplayCatalog::Load_NumericBalancePatch(GameplayCatalog.cpp)
string Numeric_Text(const double value)
{
	ostringstream text;
	text.imbue(std::locale::classic());
	text << std::setprecision(numeric_limits<double>::max_digits10) << value;

	return text.str();
}

NS_END
