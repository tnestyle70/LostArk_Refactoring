#include "CombatHUDViewModel.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"
#include "DataJson.h"
#include "PlayerSkillCatalog.h"
#include "ProjectDataRoot.h"

static constexpr uint32_t SERVER_TICK_HZ = 30;

// 호출 위치 · CCombatHUDViewModel::Initialize_Definitions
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

// 호출 위치 · CCombatHUDViewModel::Initialize_Definitions (type에 DATA_JSON_TYPE::ARRAY 전달)
// value가 유효한 경우 그리고 value->Get_Type() 값이 type와 같은 경우 value를 반환한다. 그 밖에는 nullptr를 반환한다.
static const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& object, const char* name, const DATA_JSON_TYPE type)
{
	const DATA_JSON_VALUE* value = object.Find(name);

	return nullptr != value && value->Get_Type() == type ? value : nullptr;
}

// 대표 호출 위치 · CCombatHUDViewModel::Build_PlayerSkills (value에 entry.strId 전달)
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

// 호출 위치 · CCombatHUDViewModel::Initialize_Definitions
// value의 "NONE" 토큰을 PLAYER_STANCE_ID::NONE로 해석해 output에 기록한다.
static bool ParseStance(const string& value, LostArk::Shared::PLAYER_STANCE_ID& output)
{
	// 판단 1. 저장 문서는 자세를 문자열로 기록한다. 무기 자세와 NONE을 정해진 값으로 해석해야 뒤의 전투 표현이 같은 자세를 사용한다.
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

NS_BEGIN(Client)

// 처음 호출될 때 생성한 함수 지역 CCombatHUDViewModel 인스턴스를 이후 호출에서도 같은 참조로 돌려준다.
// 호출 위치 · Owns_Item(AvatarBookWindowView.cpp)
CCombatHUDViewModel& CCombatHUDViewModel::Get()
{
	static CCombatHUDViewModel instance;

	return instance;
}

// playerRoot에서 "players" 필드를 배열로 요구한다. 같은 문서에 필요한 "characterClass", "maximumHp", "maximumResource"도 각 필드 형식에 맞춰 읽는다.
bool CCombatHUDViewModel::Initialize_Definitions()
{
	string skillStatus;

	if (!CPlayerSkillCatalog::Load(skillStatus))
	{
		m_strStatus = skillStatus;
		return false;
	}

	DATA_JSON_VALUE bossRoot;
	DATA_JSON_VALUE playerRoot;

	if (!ReadDocument(L"Balance/BossProfiles.json", bossRoot) ||
		!ReadDocument(L"Balance/PlayerProfiles.json", playerRoot))
	{
		m_strStatus = "Missing combat HUD balance document";
		return false;
	}

	unordered_map<CHARACTER_CLASS_ID, PLAYER_PROFILE_DEFINITION> playerProfiles;
	const DATA_JSON_VALUE* playerValues = Required(playerRoot, "players", DATA_JSON_TYPE::ARRAY);

	// 판단 1. playerValues의 멤버 Get_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == playerValues)
	{
		return false;
	}

	for (const DATA_JSON_VALUE& value : playerValues->Get_Array())
	{
		const DATA_JSON_VALUE* characterClass = Required(value, "characterClass", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* maximumHp = Required(value, "maximumHp", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* maximumResource = Required(value, "maximumResource", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* attackPower = Required(value, "attackPower", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* defaultStance = Required(value, "defaultStance", DATA_JSON_TYPE::STRING);
		LostArk::Shared::PLAYER_STANCE_ID parsedStance = LostArk::Shared::PLAYER_STANCE_ID::NONE;

		// 판단 2. characterClass의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == characterClass || nullptr == maximumHp || nullptr == maximumResource ||
			maximumHp->Get_Number() <= 0.0 || maximumResource->Get_Number() <= 0.0 || nullptr == attackPower ||
			attackPower->Get_Number() <= 0.0 || nullptr == defaultStance ||
			!ParseStance(defaultStance->Get_String(), parsedStance))
		{
			return false;
		}

		const CHARACTER_CLASS_ID parsedClass = ParseCharacterClass(characterClass->Get_String());
		PLAYER_PROFILE_DEFINITION profile{};
		profile.iMaximumHp = static_cast<uint32_t>(maximumHp->Get_Number());
		profile.iMaximumResource = static_cast<uint32_t>(maximumResource->Get_Number());
		profile.iAttackPower = static_cast<uint32_t>(attackPower->Get_Number());
		profile.eDefaultStance = parsedStance;

		// 판단 3. playerProfiles의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!LostArk::Shared::Is_Supported_Playable_Character_Class(parsedClass) ||
			!playerProfiles.emplace(parsedClass, profile).second)
		{
			return false;
		}
	}

	unordered_map<string, BOSS_PROFILE_DEFINITION> bossProfiles;
	const DATA_JSON_VALUE* bossValues = Required(bossRoot, "bosses", DATA_JSON_TYPE::ARRAY);

	if (nullptr == bossValues)
	{
		return false;
	}

	// 판단 4. bossValues->Get_Array()에서 id에 대응하는 항목을 찾기 위해 value를 하나씩 대조한다.
	for (const DATA_JSON_VALUE& value : bossValues->Get_Array())
	{
		const DATA_JSON_VALUE* id = Required(value, "archetypeId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* name = Required(value, "displayName", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* maximumHealthBars = Required(value, "maximumHealthBars", DATA_JSON_TYPE::NUMBER);

		// 판단 4-1. id의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == id || nullptr == name || nullptr == maximumHealthBars || maximumHealthBars->Get_Number() < 1.0)
		{
			return false;
		}

		BOSS_PROFILE_DEFINITION profile{};
		profile.strDisplayName = name->Get_String();
		profile.iMaximumHealthBars = static_cast<uint32_t>(maximumHealthBars->Get_Number());

		// 판단 4-2. bossProfiles의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!bossProfiles.emplace(id->Get_String(), std::move(profile)).second)
		{
			return false;
		}
	}

	m_PlayerProfiles = std::move(playerProfiles);
	m_BossProfiles = std::move(bossProfiles);
	m_strStatus = "Loaded combat HUD definitions. " + skillStatus;

	return true;
}

// 직접 호출 · CLevel_Development::Initialize(Level_Development.cpp)
// m_PlayerProfiles.end() 값이 profile와 같은 경우 false를 반환한다. characterClass 값을 m_Player.eCharacterClass에 기록한다.
bool CCombatHUDViewModel::Apply_CharacterPreview(const CHARACTER_CLASS_ID characterClass)
{
	const auto profile = m_PlayerProfiles.find(characterClass);

	// 판단 1. m_PlayerProfiles의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (m_PlayerProfiles.end() == profile)
	{
		return false;
	}

	m_Player = {};
	m_KoukuGimmick = {};
	m_Player.isValid = true;
	m_Player.isPreview = true;
	m_Player.eCharacterClass = characterClass;
	m_Player.iCurrentHp = profile->second.iMaximumHp;
	m_Player.iMaximumHp = profile->second.iMaximumHp;
	m_Player.iCurrentResource = profile->second.iMaximumResource;
	m_Player.iMaximumResource = profile->second.iMaximumResource;
	m_Player.eStance = profile->second.eDefaultStance;
	Build_PlayerSkills(m_Player, characterClass, 0u, nullptr);
	m_Boss = {};

	return true;
}

// 직접 호출 · CClientReplication::Apply_PlayerSnapshot(ClientReplication.cpp)
// 입력 serverTick와 characterClass, snapshot를 Build_PlayerPresentation에 전달한다.
void CCombatHUDViewModel::Apply_LocalPlayer(
	const uint32_t serverTick,
	const CHARACTER_CLASS_ID characterClass,
	const LostArk::Shared::PLAYER_SNAPSHOT& snapshot)
{
	Build_PlayerPresentation(serverTick, characterClass, snapshot, m_Player, m_KoukuGimmick);
}

// 동일한 스냅샷을 화면용 값으로만 투영한다. 관전 대상을 바꾸어도 singleton의 로컬 상태는 유지된다.
// 호출 위치 · CCombatHUDViewModel::Apply_LocalPlayer
void CCombatHUDViewModel::Build_PlayerPresentation(
	const uint32_t serverTick,
	const CHARACTER_CLASS_ID characterClass,
	const LostArk::Shared::PLAYER_SNAPSHOT& snapshot,
	HUD_PLAYER_STATE& outPlayer,
	HUD_KOUKU_GIMMICK_STATE& outKouku) const
{
	outPlayer.isValid = true;
	outPlayer.isPreview = false;
	outPlayer.eCharacterClass = characterClass;
	outPlayer.iServerTick = serverTick;
	outPlayer.iCurrentHp = snapshot.iCurrentHp;
	outPlayer.iMaximumHp = snapshot.iMaximumHp;
	outPlayer.iShield = snapshot.iShield;
	outPlayer.iActiveBuffCount = snapshot.iActiveBuffCount;

	for (size_t buffIndex = 0; buffIndex < LostArk::Shared::MAX_ACTIVE_BUFFS; ++buffIndex)
	{
		outPlayer.ActiveBuffs[buffIndex] = snapshot.ActiveBuffs[buffIndex];
	}

	outPlayer.iCurrentResource = snapshot.iCurrentResource;
	outPlayer.iMaximumResource = snapshot.iMaximumResource;
	outPlayer.iCurrentIdentity = snapshot.iCurrentIdentity;
	outPlayer.iMaximumIdentity = snapshot.iMaximumIdentity;
	outPlayer.iEmberOrbs = snapshot.iEmberOrbs;
	outPlayer.iEmberLockedSockets = snapshot.iEmberLockedSockets;
	outPlayer.iEmberMaximumSockets = snapshot.iEmberMaximumSockets;
	outPlayer.iCurrentMadness = snapshot.iCurrentMadness;
	outPlayer.iMaximumMadness = snapshot.iMaximumMadness;
	outPlayer.eMadnessForm = snapshot.eMadnessForm;
	outPlayer.iVehicleId = snapshot.iVehicleId;
	outPlayer.isWaterpangArmed = snapshot.isWaterpangArmed;
	outPlayer.fMoveSpeed = snapshot.fMoveSpeed;
	outPlayer.hasMoveGoal = snapshot.hasMoveGoal;
	outPlayer.eVehicleFlightPhase = snapshot.eVehicleFlightPhase;
	outPlayer.iHonorTitleId = snapshot.iHonorTitleId;
	outPlayer.eKoukuHudMode = snapshot.eKoukuHudMode;
	outKouku = {};
	outKouku.isValid = 0u != snapshot.iMaximumMadness;
	outKouku.iMadnessGauge = snapshot.iCurrentMadness;
	outKouku.iMadnessMaximum = snapshot.iMaximumMadness;
	outKouku.eHudMode = static_cast<HUD_KOUKU_HUD_MODE>(snapshot.eKoukuHudMode);
	outKouku.eCardMazeRole = snapshot.eCardMazeRole;
	outKouku.eCardMazeSuit = snapshot.eCardMazeSuit;
	outKouku.iCardMazeKills = snapshot.iCardMazeKills;
	outKouku.iCardMazeKillTarget = snapshot.iCardMazeKillTarget;
	outKouku.CardMaze = snapshot.CardMaze;

	for (size_t i = 0; i < HUD_KOUKU_SLOT_COUNT; ++i)
	{
		const auto index = snapshot.ModeSkillIndexBySlot[i];
		outKouku.ModeSkillIndexBySlot[i] = index;

		if (index < 0)
		{
			continue;
		}

		const auto id = LostArk::Shared::Kouku_InteractionCooldownSkillId(snapshot.eKoukuHudMode, index);

		// 판단 1. snapshot.Cooldowns에서 id에 대응하는 항목을 찾기 위해 cooldown를 하나씩 대조한다.
		for (const auto& cooldown : snapshot.Cooldowns)
		{
			if (cooldown.iSkillId == id)
			{
				outKouku.CooldownEndTicks[i] = cooldown.iCooldownEndTick;
				/* The ring has to measure the same window the Server enforces, and
				the maze hammer runs on its own shorter one. */
				outKouku.CooldownDurationTicks[i] = (LostArk::Shared::KOUKU_HUD_MODE::MAZE == snapshot.eKoukuHudMode
														 ? LostArk::Shared::KOUKU_MAZE_HAMMER_COOLDOWN_MS
														 : LostArk::Shared::KOUKU_INTERACTION_COOLDOWN_MS) *
													30u / 1000u;
				break;
			}
		}
	}

	outPlayer.iMarioStage = snapshot.iMarioStage;
	outPlayer.iKoukuMinigameEndTick = snapshot.iKoukuMinigameEndTick;
	outPlayer.iMarioLayoutVariant = snapshot.iMarioLayoutVariant;
	outPlayer.iMarioPoppedBallMask = snapshot.iMarioPoppedBallMask;
	outPlayer.iMarioCurseReleasedMask = snapshot.iMarioCurseReleasedMask;
	outPlayer.iMarioRequiredColor = snapshot.iMarioRequiredColor;
	outPlayer.iMarioMatchingBallCount = snapshot.iMarioMatchingBallCount;
	outPlayer.isCombatReady = snapshot.isCombatReady;
	outPlayer.isPatternBound = snapshot.isPatternBound;
	outPlayer.iPatternBindEndTick = snapshot.iPatternBindEndTick;
	outPlayer.iSilenceEndTick = snapshot.iSilenceEndTick;
	outPlayer.iSilenceDurationTicks = snapshot.iSilenceDurationTicks;
	outPlayer.iFearEndTick = snapshot.iFearEndTick;
	outPlayer.eAction = snapshot.eAction;
	outPlayer.iCurrentSkillId = snapshot.iSkillId;
	outPlayer.eStance = snapshot.eStance;
	outPlayer.iComboStage = snapshot.iComboStage;
	outPlayer.iActionStartTick = snapshot.iActionStartTick;
	outPlayer.Cooldowns = snapshot.Cooldowns;
	outPlayer.eCooldownMode = snapshot.eCooldownMode;
	Build_PlayerSkills(outPlayer, characterClass, serverTick, &snapshot.Cooldowns);
}

NS_END

// m_KoukuGimmick 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
Client::HUD_KOUKU_GIMMICK_STATE Client::CCombatHUDViewModel::Get_KoukuGimmick() const
{
#ifdef _DEBUG
	if (m_KoukuGimmickPreview.isValid)
	{
		return m_KoukuGimmickPreview;
	}
#endif
	return m_KoukuGimmick;
}

NS_BEGIN(Client)

// 호출 위치 · CCombatHUDViewModel::Apply_CharacterPreview
// pCooldowns->begin()에서 iSkillId 값이 skillId와 일치하는 항목을 찾는다.
void CCombatHUDViewModel::Build_PlayerSkills(
	HUD_PLAYER_STATE& player,
	const CHARACTER_CLASS_ID characterClass,
	const uint32_t serverTick,
	const vector<LostArk::Shared::SKILL_COOLDOWN_SNAPSHOT>* pCooldowns) const
{
	player.Skills.clear();

	/* Same formula as the server's Resolve_Damage, for display only: the number a
	tooltip shows has to match the number the snapshot will subtract. */
	const auto ownProfile = m_PlayerProfiles.find(characterClass);
	uint64_t attackPower = m_PlayerProfiles.end() == ownProfile ? 0ull : ownProfile->second.iAttackPower;

	for (const auto& entry : m_ServerNumbers)
	{
		if (entry.eDomain == LostArk::Shared::BALANCE_DOMAIN::PLAYER && entry.strField == "attackPower" &&
			ParseCharacterClass(entry.strId) == characterClass)
		{
			attackPower = static_cast<uint64_t>(entry.fValue);
		}
	}

	for (const PLAYER_SKILL_DEFINITION& definition : CPlayerSkillCatalog::Get_Skills())
	{
		if (definition.eCharacterClass != characterClass)
		{
			continue;
		}

		/* The basic attack is always available and has no cooldown to count
		down, so it takes no quick-slot tile. The test is the slot, not the
		kind: Artist R is a COMBO that does hold a tile. */
		if ("LMB" == definition.strInputSlot)
		{
			continue;
		}

		if (LostArk::Shared::PLAYER_STANCE_ID::NONE != definition.eRequiredStance &&
			definition.eRequiredStance != player.eStance)
		{
			continue;
		}

		const LostArk::Shared::SKILL_ID skillId = definition.iSkillId;
		HUD_SKILL_STATE state{};
		state.iSkillId = skillId;
		state.strInputSlot = definition.strInputSlot;
		state.strDisplayName = definition.strDisplayName;
		state.strActionId = definition.strActionId;
		uint64_t displayDamage =
			definition.iAttackCoefficientBp || definition.iDamageAddend
				? attackPower * definition.iAttackCoefficientBp / 10000ull + definition.iDamageAddend
				: attackPower * definition.iDamageRatePercent / 100ull;

		if (!displayDamage && (definition.iAttackCoefficientBp || definition.iDamageAddend ||
							   (attackPower && definition.iDamageRatePercent)))
		{
			displayDamage = 1u;
		}

		state.iDamage =
			static_cast<uint32_t>((std::min)(displayDamage, static_cast<uint64_t>((numeric_limits<uint32_t>::max)())));
		state.iCooldownDurationTicks = (definition.iCooldownMs * SERVER_TICK_HZ + 999u) / 1000u;
		state.iCooldownEndTick = serverTick;

		// 판단 1. pCooldowns의 참조를 얻은 경우에만 멤버 begin에 접근한다.
		if (nullptr != pCooldowns)
		{
			const auto cooldown = std::find_if(
				pCooldowns->begin(),
				pCooldowns->end(),
				[skillId](const LostArk::Shared::SKILL_COOLDOWN_SNAPSHOT& value)
				{
					return value.iSkillId == skillId;
				});

			if (pCooldowns->end() != cooldown)
			{
				state.iCooldownEndTick = cooldown->iCooldownEndTick;
				state.iCooldownDurationTicks = cooldown->iCooldownDurationTicks;
			}
		}

		player.Skills.push_back(std::move(state));
	}

	std::sort(
		player.Skills.begin(),
		player.Skills.end(),
		[](const HUD_SKILL_STATE& left, const HUD_SKILL_STATE& right)
		{
			return left.strInputSlot < right.strInputSlot;
		});
}

// m_strBossFocusArchetype 값이 archetypeId와 같은 경우 이 단계에서 반환한다. archetypeId 값을 m_strBossFocusArchetype에 기록한다.
void CCombatHUDViewModel::Set_BossFocusArchetype(const string& archetypeId)
{
	if (m_strBossFocusArchetype == archetypeId)
	{
		return;
	}

	m_strBossFocusArchetype = archetypeId;

	if (m_Boss.isValid && !archetypeId.empty() && m_Boss.strArchetypeId != archetypeId)
	{
		m_Boss = {};
	}
}

// m_Boss를 {}로 되돌린다.
void CCombatHUDViewModel::Clear_BossIfArchetype(const string& archetypeId)
{
	if (m_Boss.isValid && m_Boss.strArchetypeId == archetypeId)
	{
		m_Boss = {};
	}
}

// 직접 호출 · CClientReplication::Apply_WorldSnapshot(ClientReplication.cpp)
// archetypeId 값을 m_Boss.strArchetypeId에 기록한다. snapshot.iNetEntityId 값을 m_Boss.iNetEntityId에 대응시켜 기록한다.
void CCombatHUDViewModel::Apply_Boss(
	const uint32_t serverTick, const string& archetypeId, const LostArk::Shared::WORLD_ENTITY_SNAPSHOT& snapshot)
{
	// 판단 1. 숨김 상태나 다른 보스에 맞춘 필터가 켜져 있으면 이 보스의 수치를 표시 대상으로 섞지 않는다.
	if (m_bBossHidden || (!m_strBossFocusArchetype.empty() && archetypeId != m_strBossFocusArchetype))
	{
		return;
	}

	m_Boss.isValid = true;
	m_Boss.iNetEntityId = snapshot.iNetEntityId;
	m_Boss.strArchetypeId = archetypeId;

	// The primary entity keeps its archetype during ghost revival. Its HUD
	// bar count follows the replicated phase while HP remains Server-owned.
	const auto profile = m_BossProfiles.find(
		archetypeId == "BOSS_VALTAN" && snapshot.BossCombat.iGameplayPhase == 3u &&
				snapshot.strPatternId != "VALTAN_GHOST_RESPAWN_AUDITION"
			? "BOSS_VALTAN_GHOST"
			: archetypeId);

	m_Boss.strDisplayName = m_BossProfiles.end() == profile ? archetypeId : profile->second.strDisplayName;
	m_Boss.iMaximumHealthBars = m_BossProfiles.end() == profile ? 0u : profile->second.iMaximumHealthBars;

	const string numericBossId = m_BossProfiles.end() == profile ? archetypeId : profile->first;

	for (const auto& entry : m_ServerNumbers)
	{
		if (entry.eDomain == LostArk::Shared::BALANCE_DOMAIN::BOSS && entry.strId == numericBossId &&
			entry.strField == "maximumHealthBars")
		{
			m_Boss.iMaximumHealthBars = static_cast<uint32_t>(entry.fValue);
		}
	}

	m_Boss.iActiveBuffCount = snapshot.iActiveBuffCount;

	for (size_t buffIndex = 0; buffIndex < LostArk::Shared::MAX_ACTIVE_BUFFS; ++buffIndex)
	{
		m_Boss.ActiveBuffs[buffIndex] = snapshot.ActiveBuffs[buffIndex];
	}

	m_Boss.iCurrentHp = snapshot.iCurrentHp;
	m_Boss.iMaximumHp = snapshot.iMaximumHp;
	m_Boss.iPhase = snapshot.BossCombat.iGameplayPhase;
	m_Boss.iBossCombatStateRevision = snapshot.BossCombat.iStateRevision;
	m_Boss.iAlivePartMask = snapshot.BossCombat.iAlivePartMask;
	m_Boss.iBossCombatFlags = snapshot.BossCombat.iFlags;
	m_Boss.iCurrentStagger = snapshot.BossCombat.iCurrentStagger;
	m_Boss.iMaximumStagger = snapshot.BossCombat.iMaximumStagger;
	m_Boss.iCurrentShield = snapshot.BossCombat.iCurrentShield;
	m_Boss.iMaximumShield = snapshot.BossCombat.iMaximumShield;
	m_Boss.iResponseProgress = snapshot.BossCombat.iResponseProgress;
	m_Boss.iResponseThreshold = snapshot.BossCombat.iResponseThreshold;
	m_Boss.eMechanicGaugeKind = snapshot.BossCombat.eMechanicGaugeKind;
	m_Boss.iCurrentMechanicGauge = snapshot.BossCombat.iCurrentMechanicGauge;
	m_Boss.iMaximumMechanicGauge = snapshot.BossCombat.iMaximumMechanicGauge;

	/* Authored magic-orb channels use the Server's independent stagger counter.
	Only the legacy HP-response window still consumes response progress.
	Exact action IDs hide the bar immediately on success, timeout or cancel. */
	const bool legacyMagicOrbWindow = snapshot.strPatternId == "VALTAN_MAGIC_ORB_STAGGER_76" &&
									  snapshot.strActionId == "valtan.mechanic.magic-orb-stagger-76.window";
	const bool authoredMagicOrbChannel = snapshot.strPatternId == "VALTAN_STAGGER_SLOT" &&
										 snapshot.strActionId == "valtan.authoring.stagger-slot.channel";

	if ((archetypeId == "BOSS_VALTAN" || archetypeId == "BOSS_VALTAN_GHOST") &&
		(legacyMagicOrbWindow || authoredMagicOrbChannel))
	{
		const bool legacyResponse = legacyMagicOrbWindow && snapshot.BossCombat.iResponseThreshold > 0u;
		const auto maximum =
			legacyResponse ? snapshot.BossCombat.iResponseThreshold : snapshot.BossCombat.iMaximumStagger;
		const auto progress =
			legacyResponse ? snapshot.BossCombat.iResponseProgress : snapshot.BossCombat.iCurrentStagger;

		m_Boss.eMechanicGaugeKind = maximum > 0u ? LostArk::Shared::BOSS_MECHANIC_GAUGE_KIND::STAGGER
												 : LostArk::Shared::BOSS_MECHANIC_GAUGE_KIND::NONE;
		m_Boss.iMaximumMechanicGauge = maximum;
		m_Boss.iCurrentMechanicGauge = maximum - (std::min)(progress, maximum);
	}

	m_Boss.hasPosition = true;
	m_Boss.fPositionX = snapshot.fPositionX;
	m_Boss.fPositionY = snapshot.fPositionY;
	m_Boss.fPositionZ = snapshot.fPositionZ;
	m_Boss.iServerTick = serverTick;
	m_Boss.eAction = snapshot.eAction;
	m_Boss.strActionId = snapshot.strActionId;
	m_Boss.strPatternId = snapshot.strPatternId;
	m_Boss.iPatternSequence = snapshot.iPatternSequence;
	m_Boss.iPatternStageIndex = snapshot.iPatternStageIndex;
	m_Boss.iActionStartTick = snapshot.iActionStartTick;
	m_Boss.PinnedDefinitionRevision = snapshot.PinnedDefinitionRevision;
}

// 직접 호출 · CHUDLayoutTool::Render(HUDLayoutTool.cpp)
// true 값을 m_Boss.isValid에 기록한다. 0.f 값을 m_Boss.fPositionX에 대응시켜 기록한다.
void CCombatHUDViewModel::Debug_Set_Boss_Preview(const bool enable)
{
	if (!enable)
	{
		m_Boss.isValid = false;
		return;
	}

	m_Boss.isValid = true;
	m_Boss.iNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	m_Boss.strArchetypeId = "DEBUG_PREVIEW_VALTAN";
	/* UTF-8 bytes for "\xBC1C\xD0C4" (Valtan's display name) -- strDisplayName is std::string, not
	wstring, so this needs the UTF-8 encoding of the two Hangul codepoints, not their raw values. */
	m_Boss.strDisplayName = "\xEB\xB0\x9C\xED\x83\x84";
	m_Boss.iMaximumHealthBars = 160u;
	m_Boss.iCurrentHp = 848096077u;
	m_Boss.iMaximumHp = 1991561183u;
	m_Boss.iPhase = 1u;
	m_Boss.iBossCombatStateRevision = 1u;
	m_Boss.iAlivePartMask = 0x3u;
	m_Boss.iBossCombatFlags = 0u;
	m_Boss.iCurrentStagger = 420u;
	m_Boss.iMaximumStagger = 1000u;
	m_Boss.iCurrentShield = 0u;
	m_Boss.iMaximumShield = 0u;
	/* Sample pattern check so the HUD Layout Tool can place the immune gauge. */
	m_Boss.iResponseProgress = 420u;
	m_Boss.iResponseThreshold = 1000u;
	m_Boss.hasPosition = false;
	m_Boss.fPositionX = 0.f;
	m_Boss.fPositionY = 0.f;
	m_Boss.fPositionZ = 0.f;
	m_Boss.iServerTick = 0u;
	m_Boss.eAction = LostArk::Shared::WORLD_ENTITY_ACTION::IDLE;
	m_Boss.strActionId.clear();
	m_Boss.strPatternId.clear();
	m_Boss.iPatternSequence = 0u;
	m_Boss.iPatternStageIndex = 0u;
	m_Boss.iActionStartTick = 0u;
	m_Boss.PinnedDefinitionRevision = {};
}

// 직접 호출 · CHUDLayoutTool::Render(HUDLayoutTool.cpp)
// true 값을 m_Player.isValid에 기록한다.
void CCombatHUDViewModel::Debug_Set_Esther_Preview(const bool enable)
{
	if (!enable)
	{
		m_iEstherGaugeMaximum = 0u;
		return;
	}

	m_Player.isValid = true;
	m_iEstherGauge = 1000u;
	m_iEstherGaugeMaximum = 1000u;
}

// 직접 호출 · CClientReplication::Apply_WorldSnapshot(ClientReplication.cpp)
// retained 항목을 m_DamageEvents 끝에 추가해 수집한 순서를 보존한다.
void CCombatHUDViewModel::Apply_DamageEvents(
	const uint32_t serverTick,
	const vector<LostArk::Shared::DAMAGE_EVENT>& events,
	const LostArk::Shared::PLAYER_ID localPlayerId,
	const bool playerCombat)
{
	constexpr size_t MAX_RETAINED_DAMAGE_EVENTS = 128u;

	// 판단 1. m_DamageEvents에 넣을 값은 events의 각 항목에서 가져온다.
	for (const LostArk::Shared::DAMAGE_EVENT& event : events)
	{
		if (LostArk::Shared::INVALID_PLAYER_ID != localPlayerId && event.iSourcePlayerId == localPlayerId &&
			(event.isOutgoing || playerCombat) && event.eHitFlag != LostArk::Shared::DAMAGE_HIT_FLAG::ABSORB &&
			event.eHitFlag != LostArk::Shared::DAMAGE_HIT_FLAG::INVINCIBLE)
		{
			/* Own hit: the raid's clock starts on the first one; nothing resets until the
			level is left. */
			if (!m_CombatAnalysis.isActive)
			{
				m_CombatAnalysis.isActive = true;
				m_CombatAnalysis.iStartTick = serverTick;
			}

			m_CombatAnalysis.iLastHitTick = serverTick;
			m_CombatAnalysis.iTotalDamage += event.iAmount;
			m_CombatAnalysis.iTotalStagger += event.iStaggerAmount;

			if (event.isCounterSuccess)
			{
				++m_CombatAnalysis.iCounterSuccesses;
			}
		}

		/* Keep Server verdict text even when no HP damage or mechanic credit exists. */
		if (0u == event.iAmount && !event.isCounterSuccess && !event.isStaggerSuccess &&
			event.eHitFlag != LostArk::Shared::DAMAGE_HIT_FLAG::INVINCIBLE)
		{
			continue;
		}

		HUD_DAMAGE_EVENT retained{};
		retained.iServerTick = serverTick;
		retained.Event = event;

		if (playerCombat)
		{
			retained.Event.isOutgoing = event.iSourcePlayerId == localPlayerId;
		}

		m_DamageEvents.push_back(std::move(retained));
	}

	if (m_DamageEvents.size() > MAX_RETAINED_DAMAGE_EVENTS)
	{
		m_DamageEvents.erase(
			m_DamageEvents.begin(),
			m_DamageEvents.begin() + (m_DamageEvents.size() - MAX_RETAINED_DAMAGE_EVENTS));
	}
}

NS_END

// m_WorldHealthBars, m_DamageEvents를 비우고 m_bHasInventory 값을 false로 되돌린다.
void Client::CCombatHUDViewModel::Reset_RuntimeState()
{
	m_WorldHealthBars.clear();
	m_Player = {};
	m_KoukuGimmick = {};
	m_Boss = {};
	m_bBossDeadRaw = false;
	m_DamageEvents.clear();
	m_CombatAnalysis = {};
	m_iEstherGauge = 0;
	m_iEstherGaugeMaximum = 0;
	m_EstherCutinRequest = {};
	m_DeadSceneTextRects = {};
	m_RaidClearTextRects = {};
	m_ItemAnnounceTextRects = {};
#ifdef _DEBUG
	m_KoukuGimmickPreview = {};
#endif
	m_Inventory = {};
	m_bHasInventory = false;
	m_UpgradeEquipmentResult = {};
}

NS_BEGIN(Client)

// states의 내용을 m_WorldHealthBars로 이동해 보관한다.
void CCombatHUDViewModel::Apply_WorldHealthBars(vector<HUD_WORLD_HEALTH_BAR_STATE>&& states)
{
	m_WorldHealthBars = std::move(states);
}

// 직접 호출 · CClientReplication::Apply_Despawn(ClientReplication.cpp)
// m_WorldHealthBars에서 iNetEntityId 값이 entityId에 맞는 항목들을 찾아 제거한다.
void CCombatHUDViewModel::Remove_WorldHealthBar(const LostArk::Shared::NET_ENTITY_ID entityId)
{
	m_WorldHealthBars.erase(
		std::remove_if(
			m_WorldHealthBars.begin(),
			m_WorldHealthBars.end(),
			[entityId](const HUD_WORLD_HEALTH_BAR_STATE& state)
			{
				return state.iNetEntityId == entityId;
			}),
		m_WorldHealthBars.end());
}

// entries 값을 m_ServerNumbers에 기록한다. Build_PlayerSkills에 m_Player, m_Player.eCharacterClass, m_Player.iServerTick를 인자로 전달한다.
void CCombatHUDViewModel::Apply_ServerNumericSnapshot(
	const vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY>& entries)
{
	m_ServerNumbers = entries;

	if (m_Player.isValid)
	{
		Build_PlayerSkills(m_Player, m_Player.eCharacterClass, m_Player.iServerTick, &m_Player.Cooldowns);
	}
}

NS_END
