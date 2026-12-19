#include "PlayerSkillCatalog.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "DataJson.h"
#include "ProjectDataRoot.h"
#include <cctype>

static vector<Client::PLAYER_SKILL_DEFINITION> g_Skills, g_BaseSkills;
static vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY> g_ServerNumbers;

// 호출 위치 · CPlayerSkillCatalog::Load
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
static bool ReadDocument(const std::filesystem::path& relativePath, DATA_JSON_VALUE& output)
{
	const std::filesystem::path path = CProjectDataRoot::Resolve(relativePath);
	ifstream input(path, std::ios::binary);

	if (path.empty() || !input)
	{
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	string error;

	return CDataJson::Parse(text, output, error) && output.Is_Object();
}

// 호출 위치 · CPlayerSkillCatalog::Load (type에 DATA_JSON_TYPE::ARRAY 전달)
// value가 유효한 경우 그리고 value->Get_Type() 값이 type와 같은 경우 value를 반환한다. 그 밖에는 nullptr를 반환한다.
static const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& object, const char* name, const DATA_JSON_TYPE type)
{
	const DATA_JSON_VALUE* value = object.Find(name);

	return nullptr != value && value->Get_Type() == type ? value : nullptr;
}

// 호출 위치 · CPlayerSkillCatalog::Load
// value가 비어 있는 경우 또는 value.size() 값이 128u 초과인 경우 false를 반환한다.
static bool Is_StableEffectId(const string& value)
{
	// 판단 1. value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
	if (value.empty() || value.size() > 128u)
	{
		return false;
	}

	return std::all_of(
		value.begin(),
		value.end(),
		[](const char character)
		{
			return std::isalnum(static_cast<unsigned char>(character)) || character == '_' || character == '-' ||
				   character == '.';
		});
}

// 대표 호출 위치 · CPlayerSkillCatalog::Load
// name로 지정한 JSON 값을 객체 형식으로 읽는다.
static bool Has_ExactProperties(const DATA_JSON_VALUE& value, const initializer_list<const char*> names)
{
	// 판단 1. ReadComboStage에서 이 반환값을 받으면 ReadU32 단계에 들어가기 전에 반환한다.
	if (!value.Is_Object() || value.Get_Object().size() != names.size())
	{
		return false;
	}

	for (const char* name : names)
	{
		if (nullptr == value.Find(name))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CPlayerSkillCatalog::Load 내부 람다
// value에 “.dds”, “..” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
static bool Is_EffectTextureAssetId(const string& value)
{
	if (value.empty() || value.size() > 260u || 0u != value.rfind("Effect/", 0u) || value.size() < 4u ||
		value.substr(value.size() - 4u) != ".dds" || string::npos != value.find('\\') ||
		string::npos != value.find(':'))
	{
		return false;
	}

	size_t begin = 0u;

	while (begin <= value.size())
	{
		const size_t end = value.find('/', begin);

		// 판단 1. 허용된 루트로 시작한 ID에도 상위 경로 성분이 들어갈 수 있다. 텍스처를 찾기 전에 각 경로 성분을 검사한다.
		if (value.substr(begin, end - begin) == "..")
		{
			return false;
		}

		if (string::npos == end)
		{
			break;
		}

		begin = end + 1u;
	}

	return true;
}

// 대표 호출 위치 · CPlayerSkillCatalog::Load (output에 definition.fMaximumRange 전달)
// JSON 항목에서 숫자 값을 읽어 output에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool Read_FiniteFloat(const DATA_JSON_VALUE* value, float& output)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number() || !std::isfinite(value->Get_Number()) ||
		std::abs(value->Get_Number()) > static_cast<double>((numeric_limits<float>::max)()))
	{
		return false;
	}

	output = static_cast<float>(value->Get_Number());

	return std::isfinite(output);
}

// 호출 위치 · CPlayerSkillCatalog::Load 내부 람다 (output에 output.vValidTint 전달)
// 입력 JSON 값을 배열 형식으로 읽는다.
static bool ReadTint(const DATA_JSON_VALUE* value, float4_t& output)
{
	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || 4u != value->Get_Array().size())
	{
		return false;
	}

	float components[4]{};

	for (size_t index = 0u; index < 4u; ++index)
	{
		if (!Read_FiniteFloat(&value->Get_Array()[index], components[index]) || components[index] < 0.f ||
			components[index] > 1.f)
		{
			return false;
		}
	}

	output = {components[0], components[1], components[2], components[3]};

	return true;
}

// 호출 위치 · CPlayerSkillCatalog::Load
static CHARACTER_CLASS_ID ParseCharacterClass(const string& value)
{
	// 판단 1. value가 "LANCE_MASTER"이면 CHARACTER_CLASS_ID::LANCE_MASTER로 대응한다.
	if (value == "LANCE_MASTER")
	{
		return CHARACTER_CLASS_ID::LANCE_MASTER;
	}

	if (value == "GUNSLINGER")
	{
		return CHARACTER_CLASS_ID::GUNSLINGER;
	}

	if (value == "SLAYER")
	{
		return CHARACTER_CLASS_ID::SLAYER;
	}

	if (value == "ARTIST")
	{
		return CHARACTER_CLASS_ID::ARTIST;
	}

	if (value == "DIMENSIONMASTER")
	{
		return CHARACTER_CLASS_ID::DIMENSIONMASTER;
	}

	if (value == "WARLORD")
	{
		return CHARACTER_CLASS_ID::WARLORD;
	}

	if (value == "GUARDIANKNIGHT")
	{
		return CHARACTER_CLASS_ID::GUARDIANKNIGHT;
	}

	return CHARACTER_CLASS_ID::END;
}

// 호출 위치 · CPlayerSkillCatalog::Load (output에 definition.eRequiredStance 전달)
// value의 "NONE" 토큰을 PLAYER_STANCE_ID::NONE로 해석해 output에 기록한다.
static bool ParseStance(const string& value, LostArk::Shared::PLAYER_STANCE_ID& output)
{
	// 판단 1. 패킷과 게임 로직은 자세를 enum으로 사용한다. 원본 문자열이 뜻하는 무기 자세를 여기서 한 번 해석한다.
	if (value == "NONE")
	{
		output = PLAYER_STANCE_ID::NONE;
	}
	else if (value == "LANCE_MASTER_LONG_SPEAR")
	{
		output = PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
	}
	else if (value == "LANCE_MASTER_SHORT_SPEAR")
	{
		output = PLAYER_STANCE_ID::LANCE_MASTER_SHORT_SPEAR;
	}
	else if (value == "WARLORD_NORMAL")
	{
		output = PLAYER_STANCE_ID::WARLORD_NORMAL;
	}
	else if (value == "WARLORD_DEFENSE")
	{
		output = PLAYER_STANCE_ID::WARLORD_DEFENSE;
	}
	else if (value == "GUARDIANKNIGHT_HUMAN")
	{
		output = PLAYER_STANCE_ID::GUARDIANKNIGHT_HUMAN;
	}
	else if (value == "GUARDIANKNIGHT_DRAGON")
	{
		output = PLAYER_STANCE_ID::GUARDIANKNIGHT_DRAGON;
	}
	else
	{
		return false;
	}

	return true;
}

/* A stale document must fail on its version, not on whichever field the new
	schema happened to rename; a missing-field error would send the editor to the
	wrong fix. */
// 호출 위치 · CPlayerSkillCatalog::Load
// document에서 "formatVersion" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
static bool HasFormatVersion(const DATA_JSON_VALUE& document, const double expected)
{
	const DATA_JSON_VALUE* version = document.Find("formatVersion");

	return nullptr != version && version->Get_Type() == DATA_JSON_TYPE::NUMBER && version->Get_Number() == expected;
}

// 대표 호출 위치 · CPlayerSkillCatalog::Load (output에 definition.iStaggerDamage 전달)
// value가 null인 경우 또는 value->Get_Type() 값이 DATA_JSON_TYPE::NUMBER와 다른 경우 false를 반환한다. 입력 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 output에 기록한다.
static bool ReadU32(const DATA_JSON_VALUE* value, uint32_t& output)
{
	// 판단 1. value의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == value || value->Get_Type() != DATA_JSON_TYPE::NUMBER)
	{
		return false;
	}

	const double number = value->Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.0 || number > static_cast<double>((numeric_limits<uint32_t>::max)()) ||
		std::floor(number) != number)
	{
		return false;
	}

	output = static_cast<uint32_t>(number);

	return true;
}

// 호출 위치 · CPlayerSkillCatalog::Load
// value의 "actionDurationMs", "hitTimeMs", "comboAdvanceMs", "inputOpenMs" 필드를 읽는다. 해석된 값은 output에 기록한다.
static bool ReadComboStage(const DATA_JSON_VALUE& value, Client::PLAYER_COMBO_STAGE_TIMING& output)
{
	// 판단 1. CPlayerSkillCatalog::Load에서 이 반환값을 받으면 outStatus 값을 갱신한다.
	if (!Has_ExactProperties(value, {"actionDurationMs", "hitTimeMs", "comboAdvanceMs", "inputOpenMs", "inputCloseMs"}))
	{
		return false;
	}

	return ReadU32(value.Find("actionDurationMs"), output.iActionDurationMs) &&
		   ReadU32(value.Find("hitTimeMs"), output.iHitTimeMs) &&
		   ReadU32(value.Find("comboAdvanceMs"), output.iComboAdvanceMs) &&
		   ReadU32(value.Find("inputOpenMs"), output.iInputOpenMs) &&
		   ReadU32(value.Find("inputCloseMs"), output.iInputCloseMs);
}

// 단계 지속 시간이 0보다 크고 피격·후속 전환 시각이 지속 시간 범위 안인지 확인한다.
// 콜백 참조 위치 · CPlayerSkillCatalog::Load(PlayerSkillCatalog.cpp)에서 호출할 함수의 참조를 인자로 전달한다.
static bool Has_ValidStageBounds(const Client::PLAYER_COMBO_STAGE_TIMING& stage)
{
	return 0u != stage.iActionDurationMs && stage.iHitTimeMs <= stage.iComboAdvanceMs &&
		   stage.iComboAdvanceMs <= stage.iActionDurationMs;
}

using namespace LostArk::Shared;

NS_BEGIN(Client)
// damageRoot에서 "profiles" 필드를 배열로 요구한다. 같은 문서에 필요한 "damageProfileId", "damageRatePercent", "skills"도 각 필드 형식에 맞춰 읽는다.
bool CPlayerSkillCatalog::Load(string& outStatus)
{
	DATA_JSON_VALUE damageRoot;
	DATA_JSON_VALUE skillRoot;
	DATA_JSON_VALUE targetingRoot;

	// 판단 1. HasFormatVersion도 damageRoot를 사용하므로 먼저 ReadDocument의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!ReadDocument(L"Balance/DamageProfiles.json", damageRoot) ||
		!ReadDocument(L"Balance/PlayerSkills.json", skillRoot) ||
		!ReadDocument(L"Balance/PlayerSkillTargeting.json", targetingRoot))
	{
		outStatus = "Missing player skill balance document";
		return false;
	}

	if (!HasFormatVersion(damageRoot, 2.0) || !HasFormatVersion(skillRoot, 3.0) ||
		!HasFormatVersion(targetingRoot, 1.0))
	{
		outStatus = "Player skill balance document version mismatch";
		return false;
	}

	unordered_map<string, uint32_t> damages;
	const DATA_JSON_VALUE* profiles = Required(damageRoot, "profiles", DATA_JSON_TYPE::ARRAY);

	// 판단 2. profiles의 멤버 Get_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == profiles)
	{
		outStatus = "DamageProfiles.json has no profiles array";
		return false;
	}

	// 판단 3. profiles->Get_Array()에서 id에 대응하는 항목을 찾기 위해 value를 하나씩 대조한다.
	for (const DATA_JSON_VALUE& value : profiles->Get_Array())
	{
		const DATA_JSON_VALUE* id = Required(value, "damageProfileId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* ratePercent = Required(value, "damageRatePercent", DATA_JSON_TYPE::NUMBER);

		// 판단 3-1. id의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == id || nullptr == ratePercent || ratePercent->Get_Number() <= 0.0 ||
			!damages.emplace(id->Get_String(), static_cast<uint32_t>(ratePercent->Get_Number())).second)
		{
			outStatus = "DamageProfiles.json has an invalid or duplicate profile";
			return false;
		}
	}

	/* Staged into a local first: a document that fails halfway must leave the
	catalog on its previous contents rather than half of the new ones. */
	vector<PLAYER_SKILL_DEFINITION> skills;
	unordered_map<string, vector<LostArk::Shared::PLAYER_STANCE_ID>> claimedSlots;
	const DATA_JSON_VALUE* skillValues = Required(skillRoot, "skills", DATA_JSON_TYPE::ARRAY);

	if (nullptr == skillValues)
	{
		outStatus = "PlayerSkills.json has no skills array";
		return false;
	}

	// 판단 4. skillValues->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : skillValues->Get_Array())
	{
		const DATA_JSON_VALUE* id = Required(value, "skillId", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* staggerDamage = Required(value, "staggerDamage", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* partDamage = Required(value, "partDamage", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* counterPower = Required(value, "counterPower", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* characterClass = Required(value, "characterClass", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* slot = Required(value, "inputSlot", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* name = Required(value, "displayName", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* action = Required(value, "actionId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* effect = value.Find("effectId");
		const DATA_JSON_VALUE* cooldown = Required(value, "cooldownMs", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* resourceCost = Required(value, "resourceCost", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* identityCost = Required(value, "identityCost", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* maximumRange = Required(value, "maximumRange", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* damageId = Required(value, "serverDamageProfileId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* kind = Required(value, "skillKind", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* requiredStance = Required(value, "requiredStance", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* setsStance = Required(value, "setsStance", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* comboStages = Required(value, "comboStages", DATA_JSON_TYPE::ARRAY);

		// 판단 4-1. id의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == id || nullptr == characterClass || nullptr == slot || nullptr == name || nullptr == action ||
			nullptr == cooldown || nullptr == resourceCost || nullptr == identityCost || nullptr == maximumRange ||
			resourceCost->Get_Number() < 0.0 || nullptr == damageId || nullptr == kind || nullptr == requiredStance ||
			nullptr == setsStance || nullptr == comboStages)
		{
			outStatus = "PlayerSkills.json is missing a required skill field";
			return false;
		}

		PLAYER_SKILL_DEFINITION definition{};

		if (!ReadU32(staggerDamage, definition.iStaggerDamage) || !ReadU32(partDamage, definition.iPartDamage) ||
			!ReadU32(counterPower, definition.iCounterPower))
		{
			outStatus = "PlayerSkills.json has an invalid combat trait";
			return false;
		}

		definition.iSkillId = static_cast<LostArk::Shared::SKILL_ID>(id->Get_Number());
		definition.eCharacterClass = ParseCharacterClass(characterClass->Get_String());
		definition.strInputSlot = slot->Get_String();
		definition.strDisplayName = name->Get_String();
		definition.strActionId = action->Get_String();
		definition.strDamageProfileId = damageId->Get_String();

		// 판단 4-2. effect의 참조를 얻은 경우에만 멤버 Is_String에 접근한다.
		if (nullptr != effect)
		{
			// 판단 4-2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 effect의 JSON 형식을 먼저 확인한다.
			if (!effect->Is_String() || (!effect->Get_String().empty() && !Is_StableEffectId(effect->Get_String())))
			{
				outStatus = "PlayerSkills.json has an invalid effectId";
				return false;
			}

			definition.strEffectId = effect->Get_String();
		}

		definition.iCooldownMs = static_cast<uint32_t>(cooldown->Get_Number());
		definition.iResourceCost = static_cast<uint32_t>(resourceCost->Get_Number());

		if (!ReadU32(identityCost, definition.iIdentityCost))
		{
			outStatus = "PlayerSkills.json has an invalid identityCost";
			return false;
		}

		if (!Read_FiniteFloat(maximumRange, definition.fMaximumRange) || definition.fMaximumRange < 0.f)
		{
			outStatus = "PlayerSkills.json has an invalid maximumRange";
			return false;
		}

		if (!damageId->Get_String().empty())
		{
			const auto damage = damages.find(damageId->Get_String());

			// 판단 4-3. damages의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (damages.end() == damage)
			{
				outStatus = "PlayerSkills.json references an unknown damage profile";
				return false;
			}

			definition.iDamageRatePercent = damage->second;
		}

		const string& kindText = kind->Get_String();

		if ("ACTIVE" == kindText)
		{
			definition.eSkillKind = LostArk::Shared::PLAYER_SKILL_KIND::ACTIVE;
		}
		else if ("COMBO" == kindText)
		{
			definition.eSkillKind = LostArk::Shared::PLAYER_SKILL_KIND::COMBO;
		}
		else if ("HOLD" == kindText)
		{
			definition.eSkillKind = LostArk::Shared::PLAYER_SKILL_KIND::HOLD;
		}
		else if ("COUNTER" == kindText)
		{
			definition.eSkillKind = LostArk::Shared::PLAYER_SKILL_KIND::COUNTER;
		}
		else if ("STANDUP" == kindText)
		{
			definition.eSkillKind = LostArk::Shared::PLAYER_SKILL_KIND::STANDUP;
		}
		else
		{
			outStatus = "PlayerSkills.json has an unknown skillKind";
			return false;
		}

		if (!ParseStance(requiredStance->Get_String(), definition.eRequiredStance) ||
			!ParseStance(setsStance->Get_String(), definition.eSetsStance))
		{
			outStatus = "PlayerSkills.json has an unknown stance";
			return false;
		}

		definition.ComboStages.reserve(comboStages->Get_Array().size());

		// 판단 4-4. definition.ComboStages에 넣을 값은 comboStages->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& stageValue : comboStages->Get_Array())
		{
			PLAYER_COMBO_STAGE_TIMING stage{};

			// 판단 4-4-1. definition.ComboStages.push_back도 stage를 사용하므로 먼저 ReadComboStage의 결과를 확인한다. 이 경우에는
			// false를 반환한다.
			if (!ReadComboStage(stageValue, stage))
			{
				outStatus = "PlayerSkills.json has an invalid combo stage field";
				return false;
			}

			definition.ComboStages.push_back(stage);
		}

		definition.iComboStageCount = definition.ComboStages.size();

		/* A combo runs off its stages and carries no cooldown, so only an ACTIVE
		skill has to declare one. */
		// 실패 조건 1. 스킬과 직업 ID, 슬롯이 프로토콜에서 허용하는 값이어야 한다.
		// 실패 조건 2. 재사용 시간과 스킬 종류 같은 런타임 정책에 어긋나면 스킬 등록을 거절한다.
		if (LostArk::Shared::INVALID_SKILL_ID == definition.iSkillId ||
			LostArk::Shared::CHARACTER_CLASS_ID::END == definition.eCharacterClass || definition.strInputSlot.empty() ||
			(LostArk::Shared::PLAYER_SKILL_KIND::ACTIVE == definition.eSkillKind &&
			 (0u == definition.iCooldownMs || 0u != definition.iComboStageCount)) ||
			(LostArk::Shared::PLAYER_SKILL_KIND::COMBO == definition.eSkillKind &&
			 (definition.iComboStageCount < 2u || definition.iComboStageCount > 8u)) ||
			(LostArk::Shared::PLAYER_SKILL_KIND::HOLD == definition.eSkillKind &&
			 (0u == definition.iCooldownMs || 3u != definition.iComboStageCount)) ||
			(LostArk::Shared::PLAYER_SKILL_KIND::STANDUP == definition.eSkillKind &&
			 (0u == definition.iCooldownMs || 0u != definition.iComboStageCount)))
		{
			outStatus = "PlayerSkills.json has an invalid skill id, class, cooldown or slot";
			return false;
		}

		if (!std::all_of(definition.ComboStages.begin(), definition.ComboStages.end(), Has_ValidStageBounds))
		{
			outStatus = "PlayerSkills.json has invalid combo stage timing bounds";
			return false;
		}

		if (LostArk::Shared::PLAYER_SKILL_KIND::COMBO == definition.eSkillKind)
		{
			for (size_t stageIndex = 0u; stageIndex < definition.ComboStages.size(); ++stageIndex)
			{
				const PLAYER_COMBO_STAGE_TIMING& stage = definition.ComboStages[stageIndex];
				const bool isFinalStage = stageIndex + 1u == definition.ComboStages.size();
				const bool isAutomaticStage = !isFinalStage && 0u == stage.iInputOpenMs && 0u == stage.iInputCloseMs;

				if ((isFinalStage && (stage.iComboAdvanceMs != stage.iActionDurationMs || 0u != stage.iInputOpenMs ||
									  0u != stage.iInputCloseMs)) ||
					(isAutomaticStage && stage.iComboAdvanceMs != stage.iActionDurationMs) ||
					(!isFinalStage && !isAutomaticStage &&
					 (stage.iInputOpenMs >= stage.iInputCloseMs || stage.iInputCloseMs > stage.iActionDurationMs)))
				{
					outStatus = "PlayerSkills.json has an invalid combo input window";
					return false;
				}
			}
		}
		else if (LostArk::Shared::PLAYER_SKILL_KIND::COUNTER == definition.eSkillKind)
		{
			if (2u != definition.ComboStages.size() || 0u == definition.iCooldownMs)
			{
				outStatus = "PlayerSkills.json has an invalid counter stage count";
				return false;
			}

			const PLAYER_COMBO_STAGE_TIMING& guard = definition.ComboStages[0u];
			const PLAYER_COMBO_STAGE_TIMING& counter = definition.ComboStages[1u];

			if (0u != guard.iHitTimeMs || guard.iInputOpenMs >= guard.iInputCloseMs ||
				guard.iInputCloseMs > guard.iActionDurationMs || 0u == counter.iHitTimeMs ||
				0u != counter.iInputOpenMs || 0u != counter.iInputCloseMs)
			{
				outStatus = "PlayerSkills.json has an invalid counter stage timing";
				return false;
			}
		}
		else if (LostArk::Shared::PLAYER_SKILL_KIND::HOLD == definition.eSkillKind)
		{
			for (size_t stageIndex = 0u; stageIndex < definition.ComboStages.size(); ++stageIndex)
			{
				const PLAYER_COMBO_STAGE_TIMING& stage = definition.ComboStages[stageIndex];
				const bool isFinalStage = stageIndex + 1u == definition.ComboStages.size();

				if (0u != stage.iInputOpenMs || 0u != stage.iInputCloseMs || (isFinalStage != (0u != stage.iHitTimeMs)))
				{
					outStatus = "PlayerSkills.json has an invalid hold stage timing";
					return false;
				}
			}
		}

		/* One class cannot bind two skills to the same slot in the same stance:
		the input controller resolves a key press through exactly one skill, so a
		duplicate would make the winner depend on document order. A stance-free
		(NONE) binding claims the whole slot since nothing then distinguishes it
		from a stance-specific one at resolve time. A STANDUP skill is resolved by
		the KNOCKDOWN action instead of a stance, so it claims its own per-slot
		domain next to the normal claims. */
		const string slotKey = std::to_string(static_cast<uint32_t>(definition.eCharacterClass)) + ":" +
							   definition.strInputSlot +
							   (LostArk::Shared::PLAYER_SKILL_KIND::STANDUP == definition.eSkillKind ? "#STANDUP" : "");
		vector<LostArk::Shared::PLAYER_STANCE_ID>& claimedStances = claimedSlots[slotKey];
		const bool slotConflicts = std::any_of(
			claimedStances.begin(),
			claimedStances.end(),
			[&definition](const LostArk::Shared::PLAYER_STANCE_ID claimed)
			{
				return claimed == definition.eRequiredStance || LostArk::Shared::PLAYER_STANCE_ID::NONE == claimed ||
					   LostArk::Shared::PLAYER_STANCE_ID::NONE == definition.eRequiredStance;
			});

		if (slotConflicts)
		{
			outStatus = "PlayerSkills.json binds one class slot twice: " + slotKey;
			return false;
		}

		claimedStances.push_back(definition.eRequiredStance);

		for (const PLAYER_SKILL_DEFINITION& existing : skills)
		{
			if (existing.iSkillId == definition.iSkillId)
			{
				outStatus = "PlayerSkills.json repeats a skill id";
				return false;
			}
		}

		skills.push_back(std::move(definition));
	}

	if (!Has_ExactProperties(targetingRoot, {"schema", "formatVersion", "skills"}))
	{
		outStatus = "PlayerSkillTargeting.json header fields are invalid";
		return false;
	}

	const DATA_JSON_VALUE* targetingSchema = Required(targetingRoot, "schema", DATA_JSON_TYPE::STRING);
	const DATA_JSON_VALUE* targetingRows = Required(targetingRoot, "skills", DATA_JSON_TYPE::ARRAY);

	if (nullptr == targetingSchema || targetingSchema->Get_String() != "lostark.player-skill-targeting" ||
		nullptr == targetingRows)
	{
		outStatus = "PlayerSkillTargeting.json header is invalid";
		return false;
	}

	vector<LostArk::Shared::SKILL_ID> claimedTargetSkills;

	for (const DATA_JSON_VALUE& value : targetingRows->Get_Array())
	{
		if (!Has_ExactProperties(
				value,
				{"skillId", "targetingKind", "maximumRange", "requiresWalkable", "rangePreview", "targetPreview"}))
		{
			outStatus = "PlayerSkillTargeting.json row fields are invalid";
			return false;
		}

		uint32_t skillId = 0u;
		float maximumRange = 0.f;
		const DATA_JSON_VALUE* kind = Required(value, "targetingKind", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* walkable = Required(value, "requiresWalkable", DATA_JSON_TYPE::BOOLEAN);

		// 판단 5. claimedTargetSkills의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (!ReadU32(value.Find("skillId"), skillId) || 0u == skillId ||
			!Read_FiniteFloat(value.Find("maximumRange"), maximumRange) || maximumRange <= 0.f || nullptr == kind ||
			kind->Get_String() != "GROUND_POINT" || nullptr == walkable || !walkable->Get_Boolean() ||
			std::find(claimedTargetSkills.begin(), claimedTargetSkills.end(), skillId) != claimedTargetSkills.end())
		{
			outStatus = "PlayerSkillTargeting.json row is invalid or duplicated";
			return false;
		}

		auto owner = std::find_if(
			skills.begin(),
			skills.end(),
			[skillId](const PLAYER_SKILL_DEFINITION& skill)
			{
				return skill.iSkillId == skillId;
			});

		if (skills.end() == owner || owner->eSkillKind != LostArk::Shared::PLAYER_SKILL_KIND::ACTIVE)
		{
			outStatus = "PlayerSkillTargeting.json requires an active skill: " + std::to_string(skillId);
			return false;
		}

		// 판단 6. 두 문서가 같은 스킬의 사거리를 지정한다. 서버가 거절할 조준 범위는 카탈로그에 올리지 않는다.
		if (maximumRange != owner->fMaximumRange)
		{
			outStatus = "PlayerSkillTargeting.json maximumRange differs from PlayerSkills.json for skill " +
						std::to_string(skillId);
			return false;
		}

		auto parsePreview = [&outStatus,
							 skillId](const DATA_JSON_VALUE* preview, PLAYER_SKILL_TARGET_PREVIEW& output) -> bool
		{
			// 판단 7. preview의 멤버 Find에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == preview || !Has_ExactProperties(
										  *preview,
										  {"assetId",
										   "diameter",
										   "coverageChannel",
										   "validTint",
										   "invalidTint",
										   "assetIdentityBasis",
										   "usageBasis",
										   "sourceEvidence"}))
			{
				outStatus = "PlayerSkillTargeting.json preview fields are invalid";
				return false;
			}

			const DATA_JSON_VALUE* assetId = Required(*preview, "assetId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* coverage = Required(*preview, "coverageChannel", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* identityBasis = Required(*preview, "assetIdentityBasis", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* usageBasis = Required(*preview, "usageBasis", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* evidence = Required(*preview, "sourceEvidence", DATA_JSON_TYPE::STRING);

			// 실패 조건 1. 타깃 미리보기의 자산과 의미 필드가 존재하며 기대한 JSON 형식이어야 한다.
			// 실패 조건 2. 식별 기준이 해당 미리보기와 일치해야 화면 표시 대상을 같은 스킬로 해석한다.
			if (nullptr == assetId || !Is_EffectTextureAssetId(assetId->Get_String()) ||
				!Read_FiniteFloat(preview->Find("diameter"), output.fDiameter) || output.fDiameter <= 0.f ||
				nullptr == coverage || coverage->Get_String() != "R" ||
				!ReadTint(preview->Find("validTint"), output.vValidTint) ||
				!ReadTint(preview->Find("invalidTint"), output.vInvalidTint) || nullptr == identityBasis ||
				nullptr == usageBasis || nullptr == evidence ||
				(identityBasis->Get_String() != "SOURCE_EXTRACTED" &&
				 identityBasis->Get_String() != "RUNTIME_RESOURCE") ||
				usageBasis->Get_String() != "PROJECT_TUNED" ||
				(identityBasis->Get_String() == "SOURCE_EXTRACTED") != !evidence->Get_String().empty())
			{
				outStatus = "PlayerSkillTargeting.json preview semantics are invalid for " + std::to_string(skillId);
				return false;
			}

			output.strAssetId = assetId->Get_String();
			output.strAssetIdentityBasis = identityBasis->Get_String();
			output.strUsageBasis = usageBasis->Get_String();
			output.strSourceEvidence = evidence->Get_String();
			return true;
		};

		if (!parsePreview(value.Find("rangePreview"), owner->RangePreview) ||
			!parsePreview(value.Find("targetPreview"), owner->TargetPreview) ||
			std::abs(owner->RangePreview.fDiameter - maximumRange * 2.f) > 0.0001f)
		{
			return false;
		}

		owner->eTargetIntent = LostArk::Shared::SKILL_TARGET_INTENT_KIND::GROUND_POINT;
		owner->fTargetMaximumRange = maximumRange;
		owner->requiresWalkableTarget = true;
		claimedTargetSkills.push_back(skillId);
	}

	g_BaseSkills = std::move(skills);
	Apply_ServerNumericSnapshot(g_ServerNumbers);
	outStatus = "Loaded " + std::to_string(g_Skills.size()) + " player skills";

	return true;
}

// 호출 위치 · CAnimation_Tool::Load_SkillBindings(Animation_Tool_SkillBindings.cpp)
// g_Skills에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
const vector<PLAYER_SKILL_DEFINITION>& CPlayerSkillCatalog::Get_Skills()
{
	return g_Skills;
}

// staged의 내용을 g_Skills로 이동해 보관한다. entry.strField가 "cooldownMs"인 분기에서는 skill.iCooldownMs에 number를 기록한다.
void CPlayerSkillCatalog::Apply_ServerNumericSnapshot(const vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY>& entries)
{
	g_ServerNumbers = entries;

	auto staged = g_BaseSkills;

	for (auto& skill : staged)
	{
		const auto id = std::to_string(skill.iSkillId);

		for (const auto& entry : entries)
		{
			// 판단 1. entry.fValue가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(entry.fValue) || entry.fValue < 0. ||
				entry.fValue > static_cast<double>((numeric_limits<uint32_t>::max)()))
			{
				continue;
			}

			if (entry.eDomain == BALANCE_DOMAIN::SKILL && entry.strId == id)
			{
				const auto number = static_cast<uint32_t>(entry.fValue);

				if (entry.strField == "cooldownMs")
				{
					skill.iCooldownMs = number;
				}
				else if (entry.strField == "resourceCost")
				{
					skill.iResourceCost = number;
				}
				else if (entry.strField == "identityCost")
				{
					skill.iIdentityCost = number;
				}
				else if (entry.strField == "staggerDamage")
				{
					skill.iStaggerDamage = number;
				}
				else if (entry.strField == "partDamage")
				{
					skill.iPartDamage = number;
				}
				else if (entry.strField == "maximumRange")
				{
					skill.fMaximumRange = static_cast<float>(entry.fValue);

					if (skill.eTargetIntent == SKILL_TARGET_INTENT_KIND::GROUND_POINT)
					{
						skill.fTargetMaximumRange = skill.fMaximumRange;
						skill.RangePreview.fDiameter = skill.fMaximumRange * 2.f;
					}
				}
			}
			else if (entry.eDomain == BALANCE_DOMAIN::DAMAGE && entry.strId == skill.strDamageProfileId)
			{
				const auto number = static_cast<uint32_t>(entry.fValue);

				if (entry.strField == "damageRatePercent")
				{
					skill.iDamageRatePercent = number;
				}
				else if (entry.strField == "attackCoefficientBp")
				{
					skill.iAttackCoefficientBp = number;
				}
				else if (entry.strField == "damageAddend")
				{
					skill.iDamageAddend = number;
				}
			}
		}
	}

	g_Skills = std::move(staged);
}

// 호출 위치 · CCombatHUDPresenter::Update_SpecialSlot(CombatHUDPresenter.cpp)
// g_Skills를 순회해 조건에 맞는 항목의 &definition를 반환한다. 찾지 못하면 nullptr다.
const Client::PLAYER_SKILL_DEFINITION* CPlayerSkillCatalog::Find_BySlot(
	const CHARACTER_CLASS_ID characterClass,
	const string& inputSlot,
	const LostArk::Shared::PLAYER_STANCE_ID stance,
	const bool isKnockedDown)
{
	// 판단 1. g_Skills의 항목이 조건을 만족하면 &definition을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const PLAYER_SKILL_DEFINITION& definition : g_Skills)
	{
		/* A knocked-down player's press means the slot's STANDUP skill and
		nothing else; on its feet the same key means everything but. */
		if ((LostArk::Shared::PLAYER_SKILL_KIND::STANDUP == definition.eSkillKind) != isKnockedDown)
		{
			continue;
		}

		if (definition.eCharacterClass == characterClass && definition.strInputSlot == inputSlot &&
			(LostArk::Shared::PLAYER_STANCE_ID::NONE == definition.eRequiredStance ||
			 definition.eRequiredStance == stance))
		{
			return &definition;
		}
	}

	return nullptr;
}

// 호출 위치 · Read_CompositionAnimationDisplayNames(Animation_Tool_DocumentIo.cpp)
// g_Skills를 순회해 조건에 맞는 항목의 &definition를 반환한다. 찾지 못하면 nullptr다.
const Client::PLAYER_SKILL_DEFINITION* CPlayerSkillCatalog::Find_ById(const LostArk::Shared::SKILL_ID skillId)
{
	// 판단 1. g_Skills의 항목이 조건을 만족하면 &definition을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const PLAYER_SKILL_DEFINITION& definition : g_Skills)
	{
		if (definition.iSkillId == skillId)
		{
			return &definition;
		}
	}

	return nullptr;
}
NS_END
