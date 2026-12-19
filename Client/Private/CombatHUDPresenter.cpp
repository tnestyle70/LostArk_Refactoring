#include "CombatHUDPresenter.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "ClientPresentationClock.h"
#include "ActionPresentationTimeline.h"
#include "ActorCatalog.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "Gameplay/MaharakaWaterpangContract.h"
#include "ItemCatalog.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "NetworkManager.h"
#include "PlayerSkillCatalog.h"
#include "Profiler.h"
#include "ProjectDataRoot.h"
#include "UILabelFont.h"
#include "UILayoutRuntime.h"
#include "VehicleWindowView.h"
#include <DirectXColors.h>
#include <cstring>

using namespace LostArk::Shared;

NS_BEGIN(Client)

// HUD_Layout.json의 ownerClass는 schema·도구에서 쓰는 공백 없는 class 이름과 일치해야 한다.
// 호출 위치 · CCombatHUDPresenter::Update_ClassSlots (characterClass에 player.eCharacterClass 전달)
static const string Get_HUDOwnerClassName(const CHARACTER_CLASS_ID characterClass)
{
	// 판단 1. characterClass의 각 값에 대응하는 문자열을 여기서 선택한다. CHARACTER_CLASS_ID::LANCE_MASTER에는 "LanceMaster"이
	// 대응한다.
	switch (characterClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return "LanceMaster";
	case CHARACTER_CLASS_ID::GUNSLINGER:
		return "Gunslinger";
	case CHARACTER_CLASS_ID::SLAYER:
		return "Slayer";
	case CHARACTER_CLASS_ID::ARTIST:
		return "Artist";
	case CHARACTER_CLASS_ID::DIMENSIONMASTER:
		return "DimensionMaster";
	case CHARACTER_CLASS_ID::WARLORD:
		return "Warlord";
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return "GuardianKnight";
	default:
		return "";
	}
}

// uint32_t tick의 wrap을 고려해 차이의 부호로 같은 half-range 순서를 사용한다.
// 0 deadline은 비활성이며 wrap 이후의 미래 시각을 즉시 만료로 보지 않게 한다.
// 대표 호출 위치 · CCombatHUDPresenter::Update_BuffBar (iDeadlineTick에 player.iSilenceEndTick 전달)
static bool_t Is_ServerDeadlinePending(const uint32_t iServerTick, const uint32_t iDeadlineTick)
{
	return 0u != iDeadlineTick && static_cast<int32_t>(iServerTick - iDeadlineTick) < 0;
}

static constexpr const char* KOUKU_SLOT_KEYS[HUD_KOUKU_SLOT_COUNT] = {"Q", "W", "E", "R", "A", "S", "D", "F"};
static constexpr const char* KOUKU_EMBLEM_SLOTS[] = {"Kouku_Emblem_Npc", "Kouku_Emblem_Pickup"};
// 쿠크 상호작용 HUD에서 제외하는 T/V 이미지·가림·flash 슬롯 목록이다.
static constexpr const char* KOUKU_HIDDEN_SLOTS[] = {
	"Skill_T",
	"Skill_T_Icon",
	"Skill_T_Frame",
	"Skill_T_Cooldown",
	"Skill_T_Flash",
	"Skill_V",
	"Skill_V_Icon",
	"Skill_V_Frame",
	"Skill_V_Cooldown",
	"Skill_V_Flash",
	"Skill_V_Edge1",
	"Skill_V_Edge2",
};

// 선박 HUD가 대신 표시될 때 숨길 HP·자원·아이템·class 특수 슬롯·charge gauge 목록이다.
static constexpr const char* SHIP_HIDDEN_SLOTS[] = {
	"HealthBar_BG",
	"HealthBar",
	"HealthBar_Fill",
	"HealthBar_Shield_Fill",
	"ManaBar_BG",
	"ManaBar",
	"ManaBar_Fill",
	"Item_1",
	"Item_2",
	"Item_3",
	"Item_4",
	"Item_1_Icon",
	"Item_2_Icon",
	"Item_3_Icon",
	"Item_4_Icon",
	"SpecialSkill_1",
	"SpecialSkill_2",
	"SpecialSkill_3",
	"SpecialSkill_4",
	"SpecialSkill_5",
	"SpecialSkill_6",
	"SpecialSkill_1_Icon",
	"SpecialSkill_2_Icon",
	"SpecialSkill_3_Icon",
	"SpecialSkill_4_Icon",
	"SpecialSkill_5_Icon",
	"SpecialSkill_6_Icon",
	"ChargeGauge_Bg",
	"ChargeGauge_Track",
	"ChargeGauge_Fill",
};

// Update_VehicleHud가 선박 탑승 상태에 따라 함께 켜고 끄는 선박 전용 슬롯 목록이다.
static constexpr const char* SHIP_HUD_SLOTS[] = {
	"Ship_Hud_Plate",       "Ship_Hud_Wheel",       "Ship_Hud_Bezel",       "Ship_Hud_Dome",
	"Ship_Hud_Icon",        "Ship_Slot_Q_Frame",    "Ship_Slot_W_Frame",    "Ship_Slot_E_Frame",
	"Ship_Slot_R_Frame",    "Ship_Slot_A_Frame",    "Ship_Slot_S_Frame",    "Ship_Slot_D_Frame",
	"Ship_Slot_F_Frame",    "Ship_Slot_Q_Icon",     "Ship_Slot_W_Icon",     "Ship_Slot_E_Icon",
	"Ship_Slot_R_Icon",     "Ship_Slot_A_Icon",     "Ship_Slot_S_Icon",     "Ship_Slot_D_Icon",
	"Ship_Slot_F_Icon",     "Ship_Slot_Q_Cooldown", "Ship_Slot_W_Cooldown", "Ship_Slot_E_Cooldown",
	"Ship_Slot_R_Cooldown", "Ship_Slot_A_Cooldown", "Ship_Slot_S_Cooldown", "Ship_Slot_D_Cooldown",
	"Ship_Slot_F_Cooldown", "Ship_Btn_Horn",        "Ship_Hud_Bottle",      "Ship_Hud_EventSlot",
	"Ship_Btn_Anchor_Bg",   "Ship_Btn_Anchor_Icon", "Ship_Btn_Boost_Dark",  "Ship_Btn_Boost_Fill",
	"Ship_Btn_Boost_Gear",  "Ship_Btn_Boost_Arrow", "Ship_Btn_Cruise_Icon", "Ship_Btn_Cruise_Ring",
	"Ship_Btn_AutoCruise",
};

// HUD 문서 조회에 사용할 mode 문자열을 고른다.
// 호출 위치 · CCombatHUDPresenter::Find_KoukuMode
static const char* KoukuHudModeId(const HUD_KOUKU_HUD_MODE eMode)
{
	// 판단 1. 지원하지 않는 값은 nullptr로 반환해 조회 실패와 구분한다.
	switch (eMode)
	{
	case HUD_KOUKU_HUD_MODE::POLYMORPH:
		return "POLYMORPH";
	case HUD_KOUKU_HUD_MODE::MARIO:
		return "MARIO";
	case HUD_KOUKU_HUD_MODE::DANCE:
		return "DANCE";
	case HUD_KOUKU_HUD_MODE::MAZE:
		return "MAZE";
	default:
		return nullptr;
	}
}
// 이 파일의 보조 구현 범위 끝

// 아래 Update_SkillIcons 앞의 아이콘 표와 함께 정의하는 조회 함수를 먼저 선언한다.
static const char* Find_HudSkillIcon(LostArk::Shared::SKILL_ID iSkillId);
// 이 파일의 보조 구현 범위 끝

// CombatHUDPresenter.cpp의 Find_HudSkillIcon에서 pIconPath 값을 읽는다.
struct SKILL_ICON_ENTRY
{
	LostArk::Shared::SKILL_ID iSkillId;
	const char* pIconPath;
};
static constexpr SKILL_ICON_ENTRY SKILL_ICON_TABLE[] = {
	/* 창술사 장창 스킬 아이콘 */
	{34040, "UI/Skill/LanceMaster/34040_DoubleStrike.png"},
	{34090, "UI/Skill/LanceMaster/34090_ThornJab.png"},
	{34100, "UI/Skill/LanceMaster/34100_BlueDragonsClaw.png"},
	{34160, "UI/Skill/LanceMaster/34160_SpearDive.png"},
	{34140, "UI/Skill/LanceMaster/34140_SoulCutter.png"},
	{34120, "UI/Skill/LanceMaster/34120_ChainSlash.png"},
	{34110, "UI/Skill/LanceMaster/34110_HalfMoonSlash.png"},
	{34150, "UI/Skill/LanceMaster/34150_RagingDragonSlash.png"},
	/* 창술사 T 스킬 아이콘 */
	{34650, "UI/Skill/LanceMaster/34650_DeadlyRedDragon.png"},
	/* 창술사 단창 스킬 아이콘: 이 자세에는 D/F 슬롯이 없다. */
	{34540, "UI/Skill/LanceMaster/34540_SpiralingSpear.png"},
	{34550, "UI/Skill/LanceMaster/34550_4HeadedDragon.png"},
	{34560, "UI/Skill/LanceMaster/34560_ThrustOfDestruction.png"},
	{34570, "UI/Skill/LanceMaster/34570_StarfallPounce.png"},
	{34580, "UI/Skill/LanceMaster/34580_DragonscaleDefense.png"},
	{34590, "UI/Skill/LanceMaster/34590_RedDragonsHorn.png"},
	/* 창술사 V 각성기 아이콘 */
	{34610, "UI/Skill/LanceMaster/34610_StormingRedDragon.png"},
	/* 워로드 기본 스킬 아이콘 */
	{17030, "UI/Skill/Warlord/17030_SharpSpear.png"},
	{17060, "UI/Skill/Warlord/17060_FireBullet.png"},
	{17080, "UI/Skill/Warlord/17080_DashUpperFire.png"},
	{17110, "UI/Skill/Warlord/17110_LeapAttack.png"},
	{17090, "UI/Skill/Warlord/17090_HookChain.png"},
	{17040, "UI/Skill/Warlord/17040_Bash.png"},
	{17100, "UI/Skill/Warlord/17100_ShieldShock.png"},
	{17140, "UI/Skill/Warlord/17140_GuardiansLightning.png"},
	/* 워로드 T 스킬 아이콘 */
	{17240, "UI/Skill/Warlord/17240_FullBarrelCannon.png"},
	/* 워로드 V 각성기 아이콘 */
	{17170, "UI/Skill/Warlord/17170_GuardiansProtection.png"},
	/* 도화가 기본 스킬 아이콘 */
	{31200, "UI/Skill/Artist/31200_InkShower.png"},
	{31430, "UI/Skill/Artist/31430_Scatter.png"},
	{31480, "UI/Skill/Artist/31480_CraneWings.png"},
	{31210, "UI/Skill/Artist/31210_Kongkongi.png"},
	{31460, "UI/Skill/Artist/31460_ButterflyDream.png"},
	{31420, "UI/Skill/Artist/31420_OrchidStrike.png"},
	{31490, "UI/Skill/Artist/31490_TigerSlash.png"},
	{31470, "UI/Skill/Artist/31470_OneStroke.png"},
	/* 도화가 T 스킬 아이콘 */
	{31950, "UI/Skill/Artist/31950_DragonEngraving.png"},
	/* 도화가 V 각성기 아이콘 */
	{31910, "UI/Skill/Artist/31910_DreamPeachGarden.png"},
	/* 차원술사 기본 스킬 아이콘 */
	{2050100, "UI/Skill/DimensionMaster/2050100_OneNeedle.png"},
	{2050120, "UI/Skill/DimensionMaster/2050120_Fragment.png"},
	{2050160, "UI/Skill/DimensionMaster/2050160_CrossThrust.png"},
	{2050180, "UI/Skill/DimensionMaster/2050180_BeyondSlash.png"},
	{2050210, "UI/Skill/DimensionMaster/2050210_LightSplit.png"},
	{2050220, "UI/Skill/DimensionMaster/2050220_PointPierce.png"},
	{2050240, "UI/Skill/DimensionMaster/2050240_BoundaryBreak.png"},
	{2050230, "UI/Skill/DimensionMaster/2050230_TimeShatter.png"},
	/* 차원술사 T 스킬 아이콘 */
	{2050500, "UI/Skill/DimensionMaster/2050500_KarmaBoundary.png"},
	/* 차원술사 V 각성기 아이콘 */
	{2050520, "UI/Skill/DimensionMaster/2050520_TimeShackles.png"},
	/* 가디언나이트 인간 자세 스킬 아이콘 */
	{49100, "UI/Skill/GuardianKnight/49100_Cleave.png"},
	{49110, "UI/Skill/GuardianKnight/49110_WildStrike.png"},
	{49120, "UI/Skill/GuardianKnight/49120_Ignite.png"},
	{49130, "UI/Skill/GuardianKnight/49130_ValiantCharge.png"},
	{49150, "UI/Skill/GuardianKnight/49150_QuakeSmash.png"},
	{49200, "UI/Skill/GuardianKnight/49200_DragonsBlow.png"},
	{49220, "UI/Skill/GuardianKnight/49220_BurningFlame.png"},
	{49260, "UI/Skill/GuardianKnight/49260_InfernoStrike.png"},
	/* 가디언나이트 용 자세 스킬 아이콘 */
	{49210, "UI/Skill/GuardianKnight/49210_DragonsSpear.png"},
	{49230, "UI/Skill/GuardianKnight/49230_AbaddonFlame.png"},
	{49270, "UI/Skill/GuardianKnight/49270_InfernoFlame.png"},
	{49330, "UI/Skill/GuardianKnight/49330_FireBreath.png"},
	/* 가디언나이트 자세 공용 스킬과 양방향 Z 전환 아이콘 */
	{49400, "UI/Skill/GuardianKnight/49400_DragonRampage.png"},
	{49420, "UI/Skill/GuardianKnight/49420_BreathOfDestruction.png"},
	{49040, "UI/Skill/GuardianKnight/49040_DragonAvatar.png"},
	{49041, "UI/Skill/GuardianKnight/49041_DragonAvatarRelease.png"},
	/* 특수 슬롯에 쓰는 이동(Space) 아이콘이며 build_quickslot_hud_ui.py의 출력 경로를 사용한다. */
	{34020, "UI/Skill/LanceMaster/34020_Space.png"},
	{34520, "UI/Skill/LanceMaster/34520_Space.png"},
	{17020, "UI/Skill/Warlord/17020_Space.png"},
	{31020, "UI/Skill/Artist/31020_Space.png"},
	{2050020, "UI/Skill/DimensionMaster/2050020_Space.png"},
	{49020, "UI/Skill/GuardianKnight/49020_Lunge.png"},
	{49021, "UI/Skill/GuardianKnight/49021_Glide.png"},
};

// 대표 호출 위치 · CCombatHUDPresenter::Update_SkillIcons
// SKILL_ICON_TABLE를 순회해 조건에 맞는 항목의 Entry.pIconPath를 반환한다. 찾지 못하면 nullptr다.
static const char* Find_HudSkillIcon(const LostArk::Shared::SKILL_ID iSkillId)
{
	// 판단 1. SKILL_ICON_TABLE의 항목이 조건을 만족하면 Entry.pIconPath을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const SKILL_ICON_ENTRY& Entry : SKILL_ICON_TABLE)
	{
		if (Entry.iSkillId == iSkillId)
		{
			return Entry.pIconPath;
		}
	}

	return nullptr;
}

// CCombatHUDPresenter의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
CCombatHUDPresenter::CCombatHUDPresenter() = default;
CCombatHUDPresenter::~CCombatHUDPresenter() = default;
CCombatHUDPresenter& CCombatHUDPresenter::operator=(CCombatHUDPresenter&&) noexcept = default;

void CCombatHUDPresenter::Initialize_Layout(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	m_pHUDRuntimeView = std::make_unique<CUILayoutRuntime>(
		device,
		context,
		ETOUI(LEVEL::STATIC),
		TEXT("Layer_UI"),
		L"UI/HUD/HUD_Layout.json");
	Hide_CombatHUD();
}

// 쿠크 HUD 모드와 플레이어 퀵슬롯 표시 정의를 읽어 전투 HUD의 슬롯 정보를 준비한다.
void CCombatHUDPresenter::Load_SlotDefinitions()
{
	Load_KoukuHudModes();
	Load_HudQuickSlotData();
}

// 호출 위치 · CCombatHUDPresenter::Get_ModePreview
// m_KoukuHudModes를 순회해 조건에 맞는 항목의 &definition를 반환한다. 찾지 못하면 nullptr다.
const CCombatHUDPresenter::KOUKU_HUD_MODE_DEF* CCombatHUDPresenter::Find_KoukuMode(HUD_KOUKU_HUD_MODE mode) const
{
	const char* id = KoukuHudModeId(mode);

	if (!id)
	{
		return nullptr;
	}

	// 판단 1. m_KoukuHudModes에서 id에 대응하는 항목을 찾기 위해 definition를 하나씩 대조한다.
	for (const auto& definition : m_KoukuHudModes)
	{
		if (definition.strId == id)
		{
			return &definition;
		}
	}

	return nullptr;
}

// 입력 mode를 Find_KoukuMode에 전달한다.
#ifdef _DEBUG
optional<CCombatHUDPresenter::MODE_PREVIEW> CCombatHUDPresenter::Get_ModePreview(HUD_KOUKU_HUD_MODE mode) const
{
	const auto* definition = Find_KoukuMode(mode);

	// 판단 1. definition의 멤버 Skills에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!definition)
	{
		return nullopt;
	}

	return MODE_PREVIEW{definition->Skills.size(), definition->bRandomOrder};
}

// 직접 호출 · CDevTool_Manager::Render_DeveloperTools(DeveloperHubPanel.cpp)
// id를 키로 m_HudSkillBuffIcons에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
const string* CCombatHUDPresenter::Find_BuffIcon(uint32_t id) const
{
	const auto it = m_HudSkillBuffIcons.find(id);

	return it != m_HudSkillBuffIcons.end() ? &it->second : nullptr;
}
#endif

// LEVEL::MAHARAKA를 ETOUI에 넘긴다.
bool_t CCombatHUDPresenter::Uses_WaterGunHUD(uint32_t level, const HUD_PLAYER_STATE& player)
{
	return ETOUI(LEVEL::MAHARAKA) == level && player.isValid && player.isWaterpangArmed && 0u == player.iVehicleId;
}
// Level이 복제 모델의 수명을 관리한다. 앱 종료 시 정적 UI 관리자의 레이아웃·표시 이력은 빈 인스턴스 값으로 되돌린다.
void CCombatHUDPresenter::Shutdown()
{
	*this = CCombatHUDPresenter();
}

void CCombatHUDPresenter::Update_ClassSlots()
{
	const auto& player = Get_CombatHUDPlayer();
	{
		// 공통 슬롯을 켠 뒤 현재 class의 ownerClass를 선택한다.
		// 아래 동적 갱신이 같은 프레임에 gauge·icon·cooldown의 실제 표시 상태를 덮어쓴다.
		const string strOwnerClass = Get_HUDOwnerClassName(player.eCharacterClass);

		m_pHUDRuntimeView->Set_AllSlotsVisible(true);
		m_pHUDRuntimeView->Set_ActiveOwnerClass(strOwnerClass);

		// 판단 1. 창술사 stance 아이콘은 label로 시작하는 keyframe animation이다.
		// 같은 stance를 매 프레임 재생해 시작 시각을 계속 초기화하지 않도록 stance 변경 때만 호출한다.
		if (LostArk::Shared::CHARACTER_CLASS_ID::LANCE_MASTER == player.eCharacterClass &&
			player.eStance != m_ePreviousHudStance)
		{
			// 기존 추출 기록의 label 대응에 따라 짧은 창 stance는 wild, 반대 stance는 focus를 선택한다.
			const char_t* pLabel =
				LostArk::Shared::PLAYER_STANCE_ID::LANCE_MASTER_SHORT_SPEAR == player.eStance ? "wild" : "focus";

			m_pHUDRuntimeView->Play_KeyframeAnimation("Lance_Id_Stance", pLabel);
		}
		// 워로드의 방어 stance 변경은 방어 body·effect의 on/off label로 표시한다.
		// protectMode를 위한 별도 활성 상태는 이 분기에서 읽지 않으므로 해당 연출을 추측해 시작하지 않는다.
		else if (
			LostArk::Shared::CHARACTER_CLASS_ID::WARLORD == player.eCharacterClass &&
			player.eStance != m_ePreviousHudStance)
		{
			const char_t* pLabel = LostArk::Shared::PLAYER_STANCE_ID::WARLORD_DEFENSE == player.eStance ? "on" : "off";

			m_pHUDRuntimeView->Play_KeyframeAnimation("WarL_Id_DefenseBody", pLabel);
			m_pHUDRuntimeView->Play_KeyframeAnimation("WarL_Id_DefenseEffect", pLabel);
		}

		m_ePreviousHudStance = player.eStance;

		// 워로드 identity 비율을 0~99 frame label로 환산해 좌우 gauge에 같은 값을 적용한다.
		// 시간에 따른 재생 대신 기존 keyframe label 조회를 그대로 사용한다.
		if (LostArk::Shared::CHARACTER_CLASS_ID::WARLORD == player.eCharacterClass && player.iMaximumIdentity > 0u)
		{
			const int32_t iGaugeFrame =
				std::clamp(static_cast<int32_t>(player.iCurrentIdentity * 99u / player.iMaximumIdentity), 0, 99);
			const string strGaugeLabel = std::to_string(iGaugeFrame);

			m_pHUDRuntimeView->Play_KeyframeAnimation("WarL_Id_GaugeR", strGaugeLabel);
			m_pHUDRuntimeView->Play_KeyframeAnimation("WarL_Id_GaugeL", strGaugeLabel);
		}

		// 판단 2. 워로드 Z/X 테두리는 실제 스킬 준비 상태를 사용한다.
		// Z는 방어 stance가 아닐 때만 추가로 켜며 X는 별도 보호 활성 상태 없이 cooldown 준비 여부만 반영한다.
		if (LostArk::Shared::CHARACTER_CLASS_ID::WARLORD == player.eCharacterClass)
		{
			bool_t bZReady = false, bXReady = false;
			const HUD_SKILL_STATE* pZSkill = nullptr;
			const HUD_SKILL_STATE* pXSkill = nullptr;

			for (const HUD_SKILL_STATE& Skill : player.Skills)
			{
				if ("Z" == Skill.strInputSlot)
				{
					bZReady = Skill.Is_Ready(player.iServerTick);
					pZSkill = &Skill;
				}
				else if ("X" == Skill.strInputSlot)
				{
					bXReady = Skill.Is_Ready(player.iServerTick);
					pXSkill = &Skill;
				}
			}

			const bool_t bShowZRing = bZReady && LostArk::Shared::PLAYER_STANCE_ID::WARLORD_DEFENSE != player.eStance;

			m_pHUDRuntimeView->Play_KeyframeAnimation("WarL_Id_EnableRingZ", bShowZRing ? "on" : "off");
			m_pHUDRuntimeView->Play_KeyframeAnimation("WarL_Id_EnableRingX", bXReady ? "on" : "off");

			// ready/cooldown label로 배지의 밝은 그림과 어두운 그림을 고른다.
			// 배지 교체와 아래 시간에 따른 가림 효과는 별도 슬롯이다.
			m_pHUDRuntimeView->Play_KeyframeAnimation("Skill_Z", bZReady ? "ready" : "cooldown");
			m_pHUDRuntimeView->Play_KeyframeAnimation("Skill_X", bXReady ? "ready" : "cooldown");

			// 전체 cooldown 중 이미 지난 비율을 0~239 frame으로 바꾼다.
			// 사용 직후 덮인 그림이 시간이 지나며 줄어드는 순서이므로 남은 비율을 그대로 쓰지 않는다.
			const auto PlayCooldownWipe = [&](const char* pSlotId, const HUD_SKILL_STATE* pSkill, bool_t bReady)
			{
				if (bReady || nullptr == pSkill || 0u == pSkill->iCooldownDurationTicks)
				{
					m_pHUDRuntimeView->Play_KeyframeAnimation(pSlotId, "ready");
					return;
				}

				const uint32_t remainingTicks =
					pSkill->iCooldownEndTick > player.iServerTick ? pSkill->iCooldownEndTick - player.iServerTick : 0u;
				const f32_t fElapsedFraction = std::clamp(
					1.f - static_cast<f32_t>(remainingTicks) / static_cast<f32_t>(pSkill->iCooldownDurationTicks),
					0.f,
					1.f);
				const int32_t iWipeFrame = std::clamp(static_cast<int32_t>(fElapsedFraction * 239.f), 0, 239);

				m_pHUDRuntimeView->Play_KeyframeAnimation(pSlotId, std::to_string(iWipeFrame));
			};

			PlayCooldownWipe("WarL_Id_CooldownWipeZ", pZSkill, bZReady);
			PlayCooldownWipe("WarL_Id_CooldownWipeX", pXSkill, bXReady);
		}

		// 차원술사의 현재 identity/최대 identity 비율을 360도 회전으로 표시한다.
		// Server에서 온 gauge를 읽을 뿐 이 함수가 자원을 증가시키거나 순환시키지는 않는다.
		if (LostArk::Shared::CHARACTER_CLASS_ID::DIMENSIONMASTER == player.eCharacterClass &&
			player.iMaximumIdentity > 0u)
		{
			const f32_t fIdentityFraction =
				static_cast<f32_t>(player.iCurrentIdentity) / static_cast<f32_t>(player.iMaximumIdentity);

			m_pHUDRuntimeView->Set_SlotRotation("Dimen_MinuteHand", fIdentityFraction * 360.f);
		}

		// 차원술사의 여섯 장식은 gameplay gauge와 독립적인 반복 움직임이다.
		// 기존 추출 곡선의 주기·구간값을 GetTickCount64의 ms 위상에 대응하며 전체 회전과 짧은 흔들림을 각각 계산한다.
		if (LostArk::Shared::CHARACTER_CLASS_ID::DIMENSIONMASTER == player.eCharacterClass)
		{
			const uint64_t ullNowMs = GetTickCount64();

			// gear545는 2000ms 주기의 0→360도 회전이다.
			{
				constexpr uint64_t GEAR545_CYCLE_MS = 2000ull;
				const f32_t fFrac =
					static_cast<f32_t>(ullNowMs % GEAR545_CYCLE_MS) / static_cast<f32_t>(GEAR545_CYCLE_MS);

				m_pHUDRuntimeView->Set_SlotRotation("Dimen_Gear_545", fFrac * 360.f);
			}

			// gear523은 3000ms 동안 0→-90도로 진행한다.
			// 주기가 바뀌면 0도로 돌아가며 중간 보간은 선형이다.
			{
				constexpr uint64_t GEAR523_CYCLE_MS = 3000ull;
				const f32_t fFrac =
					static_cast<f32_t>(ullNowMs % GEAR523_CYCLE_MS) / static_cast<f32_t>(GEAR523_CYCLE_MS);

				m_pHUDRuntimeView->Set_SlotRotation("Dimen_Gear_523", fFrac * -90.f);
			}

			// gear529는 2000ms 동안 0→-60도로 진행한다.
			// 주기가 바뀌면 다시 0도로 시작한다.
			{
				constexpr uint64_t GEAR529_CYCLE_MS = 2000ull;
				const f32_t fFrac =
					static_cast<f32_t>(ullNowMs % GEAR529_CYCLE_MS) / static_cast<f32_t>(GEAR529_CYCLE_MS);

				m_pHUDRuntimeView->Set_SlotRotation("Dimen_Gear_529", fFrac * -60.f);
			}

			// gear515는 주기의 앞부분에서 0도를 유지하다가 뒤쪽 구간에서 회전한다.
			// 위상 0.625~0.8에서 0→60도로 보간하고 이후 60도를 유지한다.
			// 다음 주기 시작에 0도로 돌아가므로 전체 구간을 선형 회전으로 바꾸지 않는다.
			{
				constexpr uint64_t GEAR515_CYCLE_MS = 2000ull;
				const f32_t fFrac =
					static_cast<f32_t>(ullNowMs % GEAR515_CYCLE_MS) / static_cast<f32_t>(GEAR515_CYCLE_MS);
				f32_t fDegrees = 0.f;

				if (fFrac >= 0.8f)
				{
					fDegrees = 60.f;
				}
				else if (fFrac >= 0.625f)
				{
					fDegrees = 60.f * (fFrac - 0.625f) / 0.175f;
				}

				m_pHUDRuntimeView->Set_SlotRotation("Dimen_Gear_515", fDegrees);
			}

			// gear519는 주기 2000ms 중 위상 0.80~0.8625에서 0→7.5→0도로 흔들린다.
			// 나머지 구간은 0도를 유지한다.
			{
				constexpr uint64_t GEAR519_CYCLE_MS = 2000ull;
				const f32_t fFrac =
					static_cast<f32_t>(ullNowMs % GEAR519_CYCLE_MS) / static_cast<f32_t>(GEAR519_CYCLE_MS);
				f32_t fDegrees = 0.f;

				if (fFrac >= 0.80f && fFrac < 0.825f)
				{
					fDegrees = 7.5f * (fFrac - 0.80f) / 0.025f;
				}
				else if (fFrac >= 0.825f && fFrac < 0.8625f)
				{
					fDegrees = 7.5f * (1.f - (fFrac - 0.825f) / 0.0375f);
				}

				m_pHUDRuntimeView->Set_SlotRotation("Dimen_Gear_519", fDegrees);
			}

			// gear535는 2375ms 주기의 마지막 구간에서 0→-8.984→6.015→0도로 움직인다.
			// 각 구간의 길이가 다르므로 아래의 구간별 선형 보간을 사용한다.
			{
				constexpr uint64_t GEAR535_CYCLE_MS = 2375ull;
				const f32_t fFrac =
					static_cast<f32_t>(ullNowMs % GEAR535_CYCLE_MS) / static_cast<f32_t>(GEAR535_CYCLE_MS);
				f32_t fDegrees = 0.f;

				if (fFrac >= 0.7368f && fFrac < 0.9053f)
				{
					fDegrees = -8.984f * (fFrac - 0.7368f) / (0.9053f - 0.7368f);
				}
				else if (fFrac >= 0.9053f && fFrac < 0.9474f)
				{
					fDegrees = -8.984f + (6.015f - -8.984f) * (fFrac - 0.9053f) / (0.9474f - 0.9053f);
				}
				else if (fFrac >= 0.9474f && fFrac < 0.9895f)
				{
					fDegrees = 6.015f * (1.f - (fFrac - 0.9474f) / (0.9895f - 0.9474f));
				}

				m_pHUDRuntimeView->Set_SlotRotation("Dimen_Gear_535", fDegrees);
			}
		}

		// 판단 3. 도화가 붓의 idle label을 첫 분기 진입 때 한 번 요청한다. 이후 반복 재생은 CUILayoutRuntime의 문서 규칙에 맡긴다.
		// 대상 변경 첫 표시에서는 idle도 다시 평가해 다른 도화가의 진행 시각을 이어받지 않는다.
		if (LostArk::Shared::CHARACTER_CLASS_ID::ARTIST == player.eCharacterClass)
		{
			if (m_bHudSubjectChanged)
			{
				m_bArtistBrushLoopStarted = false;
			}

			if (!m_bArtistBrushLoopStarted)
			{
				m_pHUDRuntimeView->Play_KeyframeAnimation("Yi_id_brush", "idle");
				m_bArtistBrushLoopStarted = true;
			}
		}

		// 판단 4. 도화가 identity를 세 구간으로 나눠 완성된 구간은 pop, 아직 도달하지 않은 구간은 empty, 진행 중인 구간은 0~99 label로 표시한다.
		// 완성 edge만 pop을 요청해 매 프레임 재생 시각이 초기화되지 않게 하며 Server의 기존 현재량·최대량만 소비한다.
		if (LostArk::Shared::CHARACTER_CLASS_ID::ARTIST == player.eCharacterClass && player.iMaximumIdentity > 0u)
		{
			const f32_t fFraction =
				static_cast<f32_t>(player.iCurrentIdentity) / static_cast<f32_t>(player.iMaximumIdentity);
			const f32_t fScaled = std::clamp(fFraction, 0.f, 1.f) * 3.f;

			// 완료 구간 수는 0~3이다. 전체 gauge가 가득 차면 세 번째 구간도 완료로 처리해야 하므로 2에서 제한하지 않는다.
			const int32_t iCompletedCount = std::min(3, static_cast<int32_t>(fScaled));
			const f32_t fSegmentFraction = fScaled - static_cast<f32_t>(iCompletedCount);

			const char* pSlotIds[3] = {"Yi_Id_GaugeRing", "Yi_Id_GaugeSlot_2", "Yi_Id_GaugeSlot_3"};

			// 완료 edge는 대상별 최초 표시 때 초기화한다. 같은 도화가 두 명의 pop 진행을 공유하지 않는다.
			if (m_bHudSubjectChanged)
			{
				for (auto& popped : m_ArtistOrbPopped)
				{
					popped = false;
				}
			}

			for (int32_t i = 0; i < 3; ++i)
			{
				if (i < iCompletedCount)
				{
					if (!m_ArtistOrbPopped[i])
					{
						m_pHUDRuntimeView->Play_KeyframeAnimation(pSlotIds[i], "pop");
						m_ArtistOrbPopped[i] = true;
					}
				}
				else if (i > iCompletedCount)
				{
					m_ArtistOrbPopped[i] = false;
					m_pHUDRuntimeView->Play_KeyframeAnimation(pSlotIds[i], "empty");
				}
				else
				{
					m_ArtistOrbPopped[i] = false;

					const int32_t iGaugeFrame = std::clamp(static_cast<int32_t>(fSegmentFraction * 99.f), 0, 99);

					m_pHUDRuntimeView->Play_KeyframeAnimation(pSlotIds[i], std::to_string(iGaugeFrame));
				}
			}
		}

		// 도화가 Z/X도 스킬의 실제 준비 여부로 ready/cooldown을 고른다.
		// 가림 효과는 이미 지난 cooldown 비율을 0~237 frame으로 환산하는 별도 슬롯에 적용한다.
		// 판단 5. LostArk::Shared::CHARACTER_CLASS_ID::ARTIST 상태에 들어온 경우의 동작은 Play_KeyframeAnimation 호출로
		// 처리한다.
		if (LostArk::Shared::CHARACTER_CLASS_ID::ARTIST == player.eCharacterClass)
		{
			bool_t bZReady = false, bXReady = false;
			const HUD_SKILL_STATE* pZSkill = nullptr;
			const HUD_SKILL_STATE* pXSkill = nullptr;

			for (const HUD_SKILL_STATE& Skill : player.Skills)
			{
				if ("Z" == Skill.strInputSlot)
				{
					bZReady = Skill.Is_Ready(player.iServerTick);
					pZSkill = &Skill;
				}
				else if ("X" == Skill.strInputSlot)
				{
					bXReady = Skill.Is_Ready(player.iServerTick);
					pXSkill = &Skill;
				}
			}

			m_pHUDRuntimeView->Play_KeyframeAnimation("Yin_Skill_Z", bZReady ? "ready" : "cooldown");
			m_pHUDRuntimeView->Play_KeyframeAnimation("Yin_Skill_X", bXReady ? "ready" : "cooldown");

			const auto PlayZXWipe = [&](const char* pSlotId, const HUD_SKILL_STATE* pSkill, bool_t bReady)
			{
				if (bReady || nullptr == pSkill || 0u == pSkill->iCooldownDurationTicks)
				{
					m_pHUDRuntimeView->Play_KeyframeAnimation(pSlotId, "ready");
					return;
				}

				const uint32_t remainingTicks =
					pSkill->iCooldownEndTick > player.iServerTick ? pSkill->iCooldownEndTick - player.iServerTick : 0u;
				const f32_t fElapsedFraction = std::clamp(
					1.f - static_cast<f32_t>(remainingTicks) / static_cast<f32_t>(pSkill->iCooldownDurationTicks),
					0.f,
					1.f);
				const int32_t iWipeFrame = std::clamp(static_cast<int32_t>(fElapsedFraction * 237.f), 0, 237);

				m_pHUDRuntimeView->Play_KeyframeAnimation(pSlotId, std::to_string(iWipeFrame));
			};

			PlayZXWipe("Yin_Skill_Z_Wipe", pZSkill, bZReady);
			PlayZXWipe("Yin_Skill_X_Wipe", pXSkill, bXReady);
		}

		Update_PlayerHealthManaBar();
	}

	// 창술사의 세 구간 채움과 완료 연출은 기존 전용 갱신 함수가 처리한다. 화면 배치는 HUD layout의 저작 rect를 따른다.
	if (LostArk::Shared::CHARACTER_CLASS_ID::LANCE_MASTER == player.eCharacterClass)
	{
		Update_LanceMasterIdentityGauge();
	}

	// 판단 6. ownerClass가 class별 표시 범위를 고른 뒤 가디언 나이트의 구슬·stance·socket 동적 값을 갱신한다.
	if (LostArk::Shared::CHARACTER_CLASS_ID::GUARDIANKNIGHT == player.eCharacterClass)
	{
		Update_GuardianKnightIdentity();
	}

	Update_ChargeGauge();
	Update_SkillIcons();
	Update_SkillSlotMarks();
	Update_SkillCooldowns();
	Update_QuickSlotFlash();
	m_HudTimedTexts.clear();
}

// 같은 퀵슬롯을 사용하는 모드의 우선순위는 여기서 보존한다.
void CCombatHUDPresenter::Update_ModeSlots(const CVehicleWindowView* vehicles)
{
	Update_KoukuHudMode();
	Update_VehicleHud(vehicles);
	Update_WaterGunHud();
	Update_SpecialSlot(vehicles);
	Update_BuffBar(vehicles);
}

// false 값을 m_bHudSubjectChanged에 기록한다. m_pHUDRuntimeView에 Update를 호출해 현재 프레임의 갱신을 맡긴다. 입력에는 delta를 사용한다.
void CCombatHUDPresenter::Finish_Update(f32_t delta)
{
	m_pHUDRuntimeView->Update(delta);
	m_bHudSubjectChanged = false;
}

// 관전 snapshot은 표시 값으로만 복사한다. 부활·레벨 이탈은 로컬로 복귀하고 대상 despawn 중에는 HUD를 비운다.
// 일반 갱신은 매 프레임 값을 복사하고, Level 후반 hook은 대상/표현 모드 전환만 같은 프레임에 다시 반영한다.
// 직접 호출 · CClientUIManager::Begin_InputFrame(ClientUIFrame.cpp)
bool_t CCombatHUDPresenter::Refresh_CombatHUDSubject(const bool_t bOnlyIfChanged)
{
	const auto& model = CCombatHUDViewModel::Get();

	const auto& local = model.Get_Player();
	const uint32_t level = CGameInstance::Get().Get_CurrentLevelID();

	const auto localId = CNetworkManager::Get().Get_LocalEntityId();

	const PLAYER_SNAPSHOT* subject = nullptr;
	uint32_t serverTick = local.iServerTick;

	if (local.isValid && local.iCurrentHp == 0u)
	{
		if (auto* arena = CLevel_ValtanArena::Get_Active(); arena && level == ETOUI(LEVEL::VALTAN_ARENA))
		{
			subject = arena->Get_CameraPlayerSnapshot();
			serverTick = arena->Get_PresentationServerTick();
		}
		else if (auto* arena = CLevel_KoukuSaydonArena::Get_Active(); arena && level == ETOUI(LEVEL::KOUKUSAYDON_ARENA))
		{
			subject = arena->Get_CameraPlayerSnapshot();
			serverTick = arena->Get_PresentationServerTick();
		}
	}

	const bool_t hasObserved = subject && subject->iNetEntityId != INVALID_NET_ENTITY_ID &&
							   subject->iNetEntityId != localId && subject->eCharacterClass < CHARACTER_CLASS_ID::END;

	// despawn 때 카메라는 마지막 위치를 유지한다. 새 대상이나 부활 전까지 내 HP를 타인 화면에 대신 표시하지 않는다.
	const bool_t missingObserved = !subject && m_bHudSpectating && local.isValid && local.iCurrentHp == 0u &&
								   level == m_iHudSubjectLevel &&
								   (level == ETOUI(LEVEL::VALTAN_ARENA) || level == ETOUI(LEVEL::KOUKUSAYDON_ARENA));
	const bool_t spectating = hasObserved || missingObserved;
	const auto entityId = hasObserved ? subject->iNetEntityId : missingObserved ? m_iHudSubjectEntityId : localId;
	const auto characterClass = hasObserved       ? subject->eCharacterClass
								: missingObserved ? m_eHudSubjectClass
												  : local.eCharacterClass;
	const auto stance = hasObserved ? subject->eStance : missingObserved ? m_eHudSubjectStance : local.eStance;
	const auto mode = hasObserved       ? static_cast<HUD_KOUKU_HUD_MODE>(subject->eKoukuHudMode)
					  : missingObserved ? m_eHudSubjectMode
										: model.Get_KoukuGimmick().eHudMode;
	const bool_t changed = m_iHudSubjectEntityId != entityId || m_iHudSubjectLevel != level ||
						   m_eHudSubjectClass != characterClass || m_eHudSubjectStance != stance ||
						   m_eHudSubjectMode != mode || m_bHudSpectating != spectating ||
						   (spectating && m_HudObservedPlayer.isValid != hasObserved);

	if (bOnlyIfChanged && !changed)
	{
		return false;
	}

	if (hasObserved)
	{
		model.Build_PlayerPresentation(serverTick, characterClass, *subject, m_HudObservedPlayer, m_HudObservedGimmick);
	}
	else if (missingObserved)
	{
		m_HudObservedPlayer = {};
		m_HudObservedGimmick = {};
	}

	m_bHudSpectating = spectating;
	m_iHudSubjectEntityId = entityId;
	m_iHudSubjectLevel = level;
	m_eHudSubjectClass = characterClass;
	m_eHudSubjectStance = stance;
	m_eHudSubjectMode = mode;

	if (changed)
	{
		// 같은 class·스킬인 두 사람도 서로 다른 시전이다. 누적 charge/점화/flash를 새 대상에게 넘기지 않는다.
		m_bHudSubjectChanged = true;
		m_ePreviousHudStance = PLAYER_STANCE_ID::END;
		m_iChargeGaugeTrackedSkillId = INVALID_SKILL_ID;
		m_iChargeGaugeTrackedComboStage = 0u;
		m_iChargeGaugeStageStartTick = 0u;
		m_fChargeGaugeElapsedBeforeCurrentStageMs = 0.f;
		m_bChargeGaugeCancelled = false;

		for (auto& active : m_bHudQuickSlotFlashActive)
		{
			active = false;
		}

		for (auto& full : m_bLanceGaugeSegmentWasFull)
		{
			full = false;
		}

		for (auto& start : m_dLanceGaugeIgniteStartSeconds)
		{
			start = -1.0;
		}

		for (auto& loop : m_bLanceGaugeLoopStarted)
		{
			loop = false;
		}

		// 판단 1. m_EmberSocketStates에는 개별 적용 대상이 들어 있다. state.clear 호출은 그 목록에서 꺼낸 항목마다 수행한다.
		for (auto& state : m_EmberSocketStates)
		{
			state.clear();
		}

		m_HudTimedTexts.clear();
	}

	return changed;
}

// 호출 위치 · CCombatHUDPresenter::Update_ClassSlots
// m_bHudSpectating 조건이 켜진 경우 m_HudObservedPlayer : CCombatHUDViewModel:를 반환한다. 그 밖에는 Get().Get_Player()를 반환한다.
const HUD_PLAYER_STATE& CCombatHUDPresenter::Get_CombatHUDPlayer() const
{
	return m_bHudSpectating ? m_HudObservedPlayer : CCombatHUDViewModel::Get().Get_Player();
}

// m_bHudSpectating 조건이 켜진 경우 m_HudObservedGimmick : CCombatHUDViewModel:를 반환한다. 그 밖에는 Get().Get_KoukuGimmick()를 반환한다.
HUD_KOUKU_GIMMICK_STATE CCombatHUDPresenter::Get_CombatHUDGimmick() const
{
	return m_bHudSpectating ? m_HudObservedGimmick : CCombatHUDViewModel::Get().Get_KoukuGimmick();
}

// HUD 비지원 Level·overlay 진입이 m_pHUDRuntimeView의 모든 슬롯을 숨긴다. view나 저작 문서의 소유권은 유지한다.
void CCombatHUDPresenter::Hide_CombatHUD()
{
	// 판단 1. m_pHUDRuntimeView의 참조를 얻은 경우에만 멤버 Set_AllSlotsVisible에 접근한다.
	if (nullptr != m_pHUDRuntimeView)
	{
		m_pHUDRuntimeView->Set_AllSlotsVisible(false);
	}
}

// 제품 텍스트 pass가 유효 플레이어의 실제 HUD 모드에 맞는 키 글자를 그린다.
// 기준 rect가 없는 슬롯은 해당 문자만 건너뛰며 입력이나 스킬 준비 상태를 변경하지 않는다.
void CCombatHUDPresenter::RenderQuickSlotKeyLabels()
{
	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (currentLevel != ETOUI(LEVEL::COLOSSEUM) && currentLevel != ETOUI(LEVEL::BERN) &&
		currentLevel != ETOUI(LEVEL::VALTAN_ARENA) && currentLevel != ETOUI(LEVEL::DEVELOPMENT) &&
		currentLevel != ETOUI(LEVEL::CHARACTER_SELECT) && currentLevel != ETOUI(LEVEL::KOUKUSAYDON_ARENA) &&
		!Uses_WaterGunHUD(currentLevel, Get_CombatHUDPlayer()))
	{
		return;
	}

	const HUD_PLAYER_STATE& keyLabelPlayer = Get_CombatHUDPlayer();

	if (!keyLabelPlayer.isValid)
	{
		return;
	}

	if (nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	// CCombatHUDPresenter::RenderQuickSlotKeyLabels의 LABELS 표에서 한 행을 구성한다. pSlotId, pLabel를 같은 행에서 읽는다.
	struct KEY_LABEL
	{
		const char* pSlotId;
		const wchar_t* pLabel;
	};
	constexpr KEY_LABEL LABELS[] = {
		{"Skill_Q", L"Q"},        {"Skill_W", L"W"},        {"Skill_E", L"E"},        {"Skill_R", L"R"},
		{"Skill_A", L"A"},        {"Skill_S", L"S"},        {"Skill_D", L"D"},        {"Skill_F", L"F"},
		{"Skill_T", L"T"},        {"Skill_V", L"V"},        {"SpecialSkill_1", L"5"}, {"SpecialSkill_2", L"6"},
		{"SpecialSkill_3", L"7"}, {"SpecialSkill_4", L"8"}, {"SpecialSkill_5", L"9"}, {"SpecialSkill_6", L"0"},
		{"Item_1", L"1"},         {"Item_2", L"2"},         {"Item_3", L"3"},         {"Item_4", L"4"},
	};

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	const auto DrawKeyLabel = [&](const char* pSlotId, const wchar_t* pLabel)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (!m_pHUDRuntimeView->Get_SlotRect(pSlotId, fX, fY, fWidth, fHeight))
		{
			return;
		}

		// 슬롯 그림의 하단 tab 중심을 사용하도록 가로50%·세로87% 위치에 키 글자를 배치한다.
		const f32_t fLabelCenterX = fX + fWidth * 0.5f;
		const f32_t fLabelCenterY = fY + fHeight * 0.87f;

		// 키 글자는 기존 Font_YoonGasiIIM을 사용한다. 측정 글자 높이와 슬롯 높이의 22%로 배율을 정한다.
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), pLabel);

		const f32_t fScale = (vMeasured.y > 0.f) ? (fHeight * 0.22f / vMeasured.y) : 1.f;
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			pLabel,
			float2_t(fLabelCenterX * textScaleX, fLabelCenterY * textScaleY),
			Colors::White,
			0.f,
			float2_t(0.5f, 0.5f),
			fScale * textUiScale);
	};

	// 쿠크 상호작용 mode가 T/V 슬롯을 숨길 때 해당 글자도 건너뛴다.
	const HUD_KOUKU_GIMMICK_STATE& koukuLabelState = Get_CombatHUDGimmick();
	const bool_t bKoukuModeLabels = koukuLabelState.isValid && HUD_KOUKU_HUD_MODE::NONE != koukuLabelState.eHudMode &&
									ETOUI(LEVEL::KOUKUSAYDON_ARENA) == currentLevel;

	// 탑승 중인 탈것과 워터팡 물총 HUD도 같은 T/V 글자 제외 조건을 사용한다.
	const bool_t bMountedLabels = 0u != keyLabelPlayer.iVehicleId || Uses_WaterGunHUD(currentLevel, keyLabelPlayer);

	// 선박 HUD는 자체 문자 배치를 사용하므로 일반 class 퀵슬롯 글자를 그리기 전에 반환한다.
	if (m_bShipHudActive)
	{
		RenderShipHudTexts();
		return;
	}

	// 판단 1. LABELS에는 개별 적용 대상이 들어 있다. DrawKeyLabel 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const KEY_LABEL& Label : LABELS)
	{
		// 선박의 아이템·특수 슬롯 제외 조건이다. 현재 선박 상태는 위에서 이미 전용 글자를 그리고 반환한다.
		if ((m_bShipHudActive || m_bHudSpectating) &&
			(0 == std::strncmp(Label.pSlotId, "Item_", 5) || 0 == std::strncmp(Label.pSlotId, "SpecialSkill_", 13)))
		{
			continue;
		}

		if ((bKoukuModeLabels || bMountedLabels) &&
			(0 == std::strcmp(Label.pSlotId, "Skill_T") || 0 == std::strcmp(Label.pSlotId, "Skill_V")))
		{
			continue;
		}

		DrawKeyLabel(Label.pSlotId, Label.pLabel);
	}

	if (m_bHudSpecialSlotShown)
	{
		DrawKeyLabel("Special_Space", L"Space");
	}

	// 가디언 나이트 Z는 저작된 일반 슬롯 GK_Id_SkillKeyBg의 중심을 기준으로 표시한다.
	// identity가 가득 찼거나 용 stance이면 흰색, 그 외에는 기존 어두운 색을 사용한다.
	if (LostArk::Shared::CHARACTER_CLASS_ID::GUARDIANKNIGHT == keyLabelPlayer.eCharacterClass)
	{
		f32_t fKeyX = 0.f, fKeyY = 0.f, fKeyWidth = 0.f, fKeyHeight = 0.f;

		if (m_pHUDRuntimeView->Get_SlotRect("GK_Id_SkillKeyBg", fKeyX, fKeyY, fKeyWidth, fKeyHeight))
		{
			const bool_t bGaugeFull = 0u != keyLabelPlayer.iMaximumIdentity &&
									  keyLabelPlayer.iCurrentIdentity >= keyLabelPlayer.iMaximumIdentity;
			const bool_t bUsable =
				bGaugeFull || LostArk::Shared::PLAYER_STANCE_ID::GUARDIANKNIGHT_DRAGON == keyLabelPlayer.eStance;
			const float2_t vKeyMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), L"Z");

			const f32_t fKeyScale = (vKeyMeasured.y > 0.f) ? (fKeyHeight * 0.82f / vKeyMeasured.y) : 1.f;
			CGameInstance::Get().Draw_Text(
				TEXT("Font_YoonGasiIIM"),
				L"Z",
				float2_t((fKeyX + fKeyWidth * 0.5f) * textScaleX, (fKeyY + fKeyHeight * 0.5f) * textScaleY),
				bUsable ? Colors::White : XMVectorSet(0x68 / 255.f, 0x6C / 255.f, 0x20 / 255.f, 1.f),
				0.f,
				float2_t(0.5f, 0.5f),
				fKeyScale * textUiScale);
		}
	}

	// 도화가·워로드의 Z/X는 일반 슬롯 rect에 맞출 공통 anchor가 없어 이 경로에서 키 글자를 생략한다.
}

// 탈것·물총·SPACE 표시가 특정 스킬의 남은 cooldown 비율을 요청한다. 없거나 이미 끝났으면 0이며 일치한 첫 진행 중 행만 소비한다.
// 호출 위치 · CCombatHUDPresenter::Update_VehicleHud
f32_t CCombatHUDPresenter::Resolve_HudCooldownRatio(
	const HUD_PLAYER_STATE& player, const uint32_t iSkillId, const uint32_t iCooldownMs, const string& strTextSlotId)
{
	// 복제된 종료 tick에서 현재 Server tick을 뺀 남은 비율이다. 길이는 snapshot duration을 우선하고 없으면 catalog ms를 사용한다.
	// 텍스트 슬롯이 있으면 남은 초 표시용 종료 tick도 이번 프레임 목록에 추가한다.
	constexpr f32_t SERVER_TICK_HZ = 30.f;

	// 판단 1. m_HudTimedTexts에 넣을 값은 player.Cooldowns의 각 항목에서 가져온다.
	for (const LostArk::Shared::SKILL_COOLDOWN_SNAPSHOT& Cooldown : player.Cooldowns)
	{
		// 판단 1-1. 이번 순회가 찾는 스킬 ID는 iSkillId다. Cooldown.iSkillId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if (Cooldown.iSkillId != iSkillId || Cooldown.iCooldownEndTick <= player.iServerTick)
		{
			continue;
		}

		const f32_t fRemaining = static_cast<f32_t>(Cooldown.iCooldownEndTick - player.iServerTick) / SERVER_TICK_HZ;
		const f32_t fTotal = Cooldown.iCooldownDurationTicks > 0u
								 ? static_cast<f32_t>(Cooldown.iCooldownDurationTicks) / SERVER_TICK_HZ
								 : (iCooldownMs > 0u ? static_cast<f32_t>(iCooldownMs) / 1000.f : fRemaining);

		if (!strTextSlotId.empty())
		{
			m_HudTimedTexts.push_back({strTextSlotId, Cooldown.iCooldownEndTick, false, false});
		}

		return fTotal > 0.f ? std::clamp(fRemaining / fTotal, 0.f, 1.f) : 0.f;
	}

	return 0.f;
}

// Render의 HUD 텍스트 단계에서 현재 HOLD 스킬 이름을 track rect 중앙에 그린다.
// 지원하는 단계·취소 flag·이름 변환을 확인하며 글자 크기는 상자 높이70%와 폭90%에 맞는 배율 중 작은 값이다.
void CCombatHUDPresenter::RenderChargeGaugeText()
{
	if (nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();

	if (!player.isValid || LostArk::Shared::PLAYER_ACTION_STATE::SKILL != player.eAction || 0u == player.iComboStage)
	{
		return;
	}

	const PLAYER_SKILL_DEFINITION* pSkill = CPlayerSkillCatalog::Find_ById(player.iCurrentSkillId);

	if (nullptr == pSkill || LostArk::Shared::PLAYER_SKILL_KIND::HOLD != pSkill->eSkillKind ||
		player.iComboStage > pSkill->ComboStages.size())
	{
		return;
	}

	// HOLD 이름도 17240·분기형은 단계2, 일반형은 Update가 남긴 취소 flag를 따른다. 목표 시간·loop 길이 검사는 반복하지 않아 게이지와 판정이 완전히 같지는 않다.
	constexpr LostArk::Shared::SKILL_ID FULL_BARREL_CANNON_SKILL_ID = 17240;

	if (FULL_BARREL_CANNON_SKILL_ID == pSkill->iSkillId)
	{
		if (2u != player.iComboStage)
		{
			return;
		}
	}
	else if (
		3u == pSkill->ComboStages.size() &&
		pSkill->ComboStages[0].iComboAdvanceMs < pSkill->ComboStages[0].iActionDurationMs)
	{
		// 판단 1. 분기형 HOLD의 이름은 단계2에서만 표시한다. loop 지속 시간의 양수 여부는 이 텍스트 경로가 검사하지 않는다.
		if (2u != player.iComboStage)
		{
			return;
		}
	}
	else if (m_bChargeGaugeCancelled)
	{
		return;
	}

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	if (!m_pHUDRuntimeView->Get_SlotRect("ChargeGauge_Track", fX, fY, fWidth, fHeight))
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	// 카탈로그의 UTF-8 이름을 Windows wide 문자열로 변환한다. 필요한 길이 조회와 실제 변환 결과를 모두 확인하며 실패하면 이 글자만 생략한다.
	wstring strLabel;
	const int iRequiredLength = MultiByteToWideChar(
		CP_UTF8,
		MB_ERR_INVALID_CHARS,
		pSkill->strDisplayName.data(),
		static_cast<int>(pSkill->strDisplayName.size()),
		nullptr,
		0);

	if (iRequiredLength <= 0)
	{
		return;
	}

	strLabel.resize(static_cast<size_t>(iRequiredLength));

	if (iRequiredLength != MultiByteToWideChar(
							   CP_UTF8,
							   MB_ERR_INVALID_CHARS,
							   pSkill->strDisplayName.data(),
							   static_cast<int>(pSkill->strDisplayName.size()),
							   strLabel.data(),
							   iRequiredLength))
	{
		return;
	}

	const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strLabel.c_str());

	const f32_t fScaleByHeight = (vMeasured.y > 0.f) ? (fHeight * 0.7f / vMeasured.y) : 1.f;
	const f32_t fScaleByWidth = (vMeasured.x > 0.f) ? (fWidth * 0.9f / vMeasured.x) : 1.f;
	const f32_t fScale = (std::min)(fScaleByHeight, fScaleByWidth);
	CGameInstance::Get().Draw_Text(
		TEXT("Font_YoonGasiIIM"),
		strLabel.c_str(),
		float2_t((fX + fWidth * 0.5f) * textScaleX, (fY + fHeight * 0.5f) * textScaleY),
		Colors::White,
		0.f,
		float2_t(0.5f, 0.5f),
		fScale * textUiScale);
}

// Render의 텍스트 단계에서 아이템 수량과 남은 쿨다운 숫자를 표시한다.
// 지원 Level·유효 snapshot·HUD view를 확인하고 스킬 창이 열렸으면 생략한다. 모든 tick과 수량은 표시용으로 읽으며 명령을 전송하지 않는다.
void CCombatHUDPresenter::RenderSkillCooldownText(bool_t skillWindowOpen, const string (&itemSlots)[4])
{
	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (currentLevel != ETOUI(LEVEL::COLOSSEUM) && currentLevel != ETOUI(LEVEL::BERN) &&
		currentLevel != ETOUI(LEVEL::VALTAN_ARENA) && currentLevel != ETOUI(LEVEL::DEVELOPMENT) &&
		currentLevel != ETOUI(LEVEL::CHARACTER_SELECT) && currentLevel != ETOUI(LEVEL::KOUKUSAYDON_ARENA) &&
		!Uses_WaterGunHUD(currentLevel, Get_CombatHUDPlayer()))
	{
		return;
	}

	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();

	if (!player.isValid || 0u == player.iMaximumHp || 0u == player.iMaximumResource)
	{
		return;
	}

	if (skillWindowOpen || nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	constexpr f32_t SERVER_TICK_HZ = 30.f;
	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	const auto DrawCooldownLabel = [&](f32_t fCenterX, f32_t fCenterY, f32_t fTargetHeight, const wstring& strLabel)
	{
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strLabel.c_str());

		const f32_t fScale = (vMeasured.y > 0.f) ? (fTargetHeight / vMeasured.y) : 1.f;
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			strLabel.c_str(),
			float2_t(fCenterX * textScaleX + 1.f, fCenterY * textScaleY + 1.f),
			XMVectorSet(0.f, 0.f, 0.f, 220.f / 255.f),
			0.f,
			float2_t(0.5f, 0.5f),
			fScale * textUiScale);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			strLabel.c_str(),
			float2_t(fCenterX * textScaleX, fCenterY * textScaleY),
			Colors::White,
			0.f,
			float2_t(0.5f, 0.5f),
			fScale * textUiScale);
	};

	// 슬롯에 보관한 item ID로 현재 Server 인벤토리를 조회한다. 장착하지 않은 첫 일치 항목의 수량을 쓰고 항목이 사라졌으면 0을 표시한다.
	for (int32_t i = 0; !m_bHudSpectating && i < 4; ++i)
	{
		if (itemSlots[i].empty())
		{
			continue;
		}

		const auto* definition = CItemCatalog::Find_ById(itemSlots[i]);

		if (!definition || definition->strIconPath.empty())
		{
			continue;
		}

		const auto& inventory = CCombatHUDViewModel::Get().Get_Inventory().Items;

		const auto owned = std::find_if(
			inventory.begin(),
			inventory.end(),
			[&](const auto& item)
			{
				return item.strItemId == itemSlots[i] && item.eEquippedSlot == LostArk::Shared::EQUIPMENT_SLOT::NONE;
			});
		const wstring quantity = std::to_wstring(owned != inventory.end() ? owned->iQuantity : 0u);
		f32_t x, y, width, height;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pHUDRuntimeView->Get_SlotRect("Item_" + std::to_string(i + 1), x, y, width, height))
		{
			continue;
		}

		const float2_t measured = CGameInstance::Get().Measure_Text(TEXT("Font_YG330"), quantity.c_str());

		// 판단 2. measured.y는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
		if (measured.y <= 0.f)
		{
			continue;
		}

		const f32_t scale = (11.f / measured.y) * textUiScale;
		const float2_t position((x + width - 2.f) * textScaleX, (y + height - 2.f) * textScaleY);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YG330"),
			quantity.c_str(),
			float2_t(position.x + 1.f, position.y + 1.f),
			XMVectorSet(0.f, 0.f, 0.f, 0.85f),
			0.f,
			float2_t(1.f, 1.f),
			scale);
		CGameInstance::Get()
			.Draw_Text(TEXT("Font_YG330"), quantity.c_str(), position, Colors::White, 0.f, float2_t(1.f, 1.f), scale);
	}

	// 이번 HUD 갱신에서 모은 아이템·특수 슬롯·탈것·버프의 종료 tick을 초로 올림해 표시한다.
	// bUnderSlot은 아이콘 아래 숫자만 그리며 버프/디버프 색을 나누고, 나머지는 중앙에 s 접미사를 붙인다.
	// 이 목록을 그린 뒤에도 아래 별도 분기의 쿠크 또는 직업 스킬 글자 처리가 이어진다.
	constexpr f32_t BUFF_TEXT_PX = 10.f * (2.f / 3.f);
	const fvector_t vBuffText = XMVectorSet(155.f / 255.f, 217.f / 255.f, 121.f / 255.f, 1.f);
	const fvector_t vDebuffText = XMVectorSet(226.f / 255.f, 200.f / 255.f, 122.f / 255.f, 1.f);

	for (const HUD_TIMED_TEXT& Text : m_HudTimedTexts)
	{
		if (Text.iEndTick <= player.iServerTick)
		{
			continue;
		}

		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (!m_pHUDRuntimeView->Get_SlotRect(Text.strSlotId, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const int32_t iSeconds =
			static_cast<int32_t>(std::ceil(static_cast<f32_t>(Text.iEndTick - player.iServerTick) / SERVER_TICK_HZ));
		const wstring strSeconds = std::to_wstring(iSeconds) + (Text.bUnderSlot ? L"" : L"s");

		if (!Text.bUnderSlot)
		{
			DrawCooldownLabel(fX + fWidth * 0.5f, fY + fHeight * 0.5f, fHeight * 0.34f, strSeconds);
			continue;
		}

		f32_t fScale = 1.f;
		const wstring_t strFont = UILabelFont::Resolve(TEXT("Font_YG760"), BUFF_TEXT_PX * textUiScale, fScale);
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(strFont, strSeconds.c_str());

		const float2_t vPosition(
			std::round((fX + fWidth * 0.5f) * textScaleX - vMeasured.x * fScale * 0.5f),
			std::round((fY + fHeight) * textScaleY + 1.f));

		CGameInstance::Get().Draw_Text(
			strFont,
			strSeconds.c_str(),
			float2_t(vPosition.x + 1.f, vPosition.y + 1.f),
			XMVectorSet(0.f, 0.f, 0.f, 0.75f),
			0.f,
			float2_t(0.f, 0.f),
			fScale);
		CGameInstance::Get().Draw_Text(
			strFont,
			strSeconds.c_str(),
			vPosition,
			Text.bDebuff ? vDebuffText : vBuffText,
			0.f,
			float2_t(0.f, 0.f),
			fScale);
	}

	// 쿠크 특수 HUD가 유효하면 해당 모드에서 보이는 칸만 표시한 뒤 반환해 일반 직업 스킬 숫자를 생략한다.
	const auto kouku = Get_CombatHUDGimmick();

	if (kouku.isValid && kouku.eHudMode != HUD_KOUKU_HUD_MODE::NONE && currentLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		for (size_t i = 0; i < HUD_KOUKU_SLOT_COUNT; ++i)
		{
			if (!kouku.Has_VisibleSkillSlot(i) || kouku.CooldownEndTicks[i] <= player.iServerTick)
			{
				continue;
			}

			float x, y, width, height;

			if (m_pHUDRuntimeView->Get_SlotRect(string("Skill_") + KOUKU_SLOT_KEYS[i] + "_Icon", x, y, width, height))
			{
				const auto seconds =
					static_cast<unsigned>(std::ceil((kouku.CooldownEndTicks[i] - player.iServerTick) / SERVER_TICK_HZ));

				DrawCooldownLabel(x + width * .5f, y + height * .5f, height * .34f, std::to_wstring(seconds) + L"s");
			}
		}

		return;
	}

	for (const HUD_SKILL_STATE& Skill : player.Skills)
	{
		if (Skill.strInputSlot.empty() || Skill.Is_Ready(player.iServerTick))
		{
			continue;
		}

		const uint32_t remainingTicks =
			Skill.iCooldownEndTick > player.iServerTick ? Skill.iCooldownEndTick - player.iServerTick : 0u;

		if (0u == remainingTicks)
		{
			continue;
		}

		const f32_t fRemainingSeconds = static_cast<f32_t>(remainingTicks) / SERVER_TICK_HZ;
		const int32_t iDisplaySeconds = static_cast<int32_t>(ceilf(fRemainingSeconds));
		const wstring strLabel = std::to_wstring(iDisplaySeconds) + L"s";

		if ("Z" == Skill.strInputSlot || "X" == Skill.strInputSlot)
		{
			// 판단 3. Z/X의 숫자는 도화가만 표시한다. 워로드 등 다른 직업은 이 분기에서 숫자를 건너뛰며 일반 arc overlay도 추가하지 않는다.
			if (LostArk::Shared::CHARACTER_CLASS_ID::ARTIST != player.eCharacterClass)
			{
				continue;
			}

			f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

			if (!m_pHUDRuntimeView->Get_SlotRect("Yin_Skill_" + Skill.strInputSlot, fX, fY, fWidth, fHeight))
			{
				continue;
			}

			// 도화가의 숫자 위치는 슬롯 시작점에 22.5 기준 픽셀 상자를 적용한다. 슬롯의 width·height 대신 기존 전용 표시 크기를 사용한다.
			DrawCooldownLabel(fX + 22.5f * 0.5f, fY + 22.5f * 0.5f, 22.5f * 0.34f, strLabel);
			continue;
		}

		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		if (!m_pHUDRuntimeView->Get_SlotRect("Skill_" + Skill.strInputSlot, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		DrawCooldownLabel(fX + fWidth * 0.5f, fY + fHeight * 0.5f, fHeight * 0.34f, strLabel);
	}
}

void CCombatHUDPresenter::RenderCombatHUDText(bool_t skillWindowOpen)
{
	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (currentLevel != ETOUI(LEVEL::COLOSSEUM) && currentLevel != ETOUI(LEVEL::BERN) &&
		currentLevel != ETOUI(LEVEL::VALTAN_ARENA) && currentLevel != ETOUI(LEVEL::KOUKUSAYDON_ARENA) &&
		currentLevel != ETOUI(LEVEL::DEVELOPMENT) && currentLevel != ETOUI(LEVEL::CHARACTER_SELECT) &&
		currentLevel != ETOUI(LEVEL::KOUKUSAYDON_ARENA) && !Uses_WaterGunHUD(currentLevel, Get_CombatHUDPlayer()))
	{
		return;
	}

	if (skillWindowOpen)
	{
		return;
	}

	const float2_t viewportSize = CGameInstance::Get().Get_ViewportSize();

	const float scaleX = viewportSize.x / 1280.f;
	const float scaleY = viewportSize.y / 720.f;
	const float textScale = (std::min)(scaleX, scaleY);
	const auto position = [scaleX, scaleY](const float x, const float y)
	{
		return float2_t(x * scaleX, y * scaleY);
	};
	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();

	// 판단 1. 체력 표시에는 유효한 플레이어와 양수인 최대 HP가 필요하다. 아직 받은 값이 없으면 비율을 계산할 수 없다.
	if (player.isValid && player.iMaximumHp > 0u && player.iMaximumResource > 0u && !m_bShipHudActive)
	{
		/* 보호막이 있을 때만 HP 숫자 뒤에 (+n)을 붙여 별도 보호막 수치를 구분한다. */
		const wstring hp = std::to_wstring(player.iCurrentHp) + L" / " + std::to_wstring(player.iMaximumHp) +
						   (0u == player.iShield ? wstring() : L"(+" + std::to_wstring(player.iShield) + L")");

		/* ember 자원을 쓰는 직업은 Update_GuardianKnightIdentity의 구슬·소켓으로 표시하므로
		이 공용 자원 숫자는 그리지 않아 중복 표시를 피한다. */
		const bool_t bHasEmberPool = 0u != player.iEmberMaximumSockets;
		const wstring mana =
			std::to_wstring(player.iCurrentResource) + L" / " + std::to_wstring(player.iMaximumResource);

		/* 이 두 글자는 C++에 둔 1280×720 기준 좌표를 viewport의 scaleX/scaleY로 변환해
		그린다. 글자 크기는 두 배율 중 작은 textScale을 사용해 가로·세로 비율을 유지한다. */
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YG760"),
			hp.c_str(),
			position(504.419f, 635.273f),
			Colors::White,
			0.f,
			float2_t(0.5f, 0.5f),
			0.315f * textScale);

		if (!bHasEmberPool)
		{
			CGameInstance::Get().Draw_Text(
				TEXT("Font_YG760"),
				mana.c_str(),
				position(835.169f, 635.273f),
				Colors::White,
				0.f,
				float2_t(0.5f, 0.5f),
				0.315f * textScale);
		}
	}
	/* 보스 HP·이름·등급 문자는 RenderBossHealthBarText가 실제 막대 rect를 기준으로 그린다. */
}

// 복제된 HP·보호막·자원을 표시 비율로 바꾸어 공통 HUD 막대에 적용한다.
void CCombatHUDPresenter::Update_PlayerHealthManaBar()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.PlayerHealthManaBar.Update");
	// Update_CombatHUD가 유효한 player snapshot·view와 0이 아닌 최대 HP·자원을 확인한 뒤 호출한다.
	// 판단 1. 실제 전투 수치의 소유자는 Server다.
	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();

	const float healthRatio =
		(std::clamp)(static_cast<float>(player.iCurrentHp) / static_cast<float>(player.iMaximumHp), 0.f, 1.f);
	const float manaRatio =
		(std::clamp)(static_cast<float>(player.iCurrentResource) / static_cast<float>(player.iMaximumResource),
					 0.f,
					 1.f);

	// 현재 HP와 보호막 합이 최대 HP보다 작으면 보호막은 최대 HP에 대한 비율로 체력 끝에 붙는다.
	// 합이 최대 HP 이상이면 전체 폭을 HP와 보호막의 합으로 나누어 두 영역을 배치한다.
	// 따라서 보호막이 줄어들 때 빨간 체력 영역이 다시 넓어질 수 있으며 Server HP 자체를 바꾸는 계산은 아니다.
	const double shield = static_cast<double>(player.iShield);
	const double currentHp = static_cast<double>(player.iCurrentHp);
	const double maximumHp = static_cast<double>(player.iMaximumHp);
	float shieldRatio = 0.f;
	float healthTrackRatio = healthRatio;

	if (shield > 0.0 && maximumHp > 0.0)
	{
		if (shield + currentHp < maximumHp)
		{
			shieldRatio = static_cast<float>(shield / maximumHp);
		}
		else
		{
			shieldRatio = static_cast<float>(shield / (shield + currentHp));
			healthTrackRatio = 1.f - shieldRatio;
		}
	}

	m_pHUDRuntimeView->Set_SlotFillRatio("HealthBar_Fill", healthTrackRatio);
	m_pHUDRuntimeView->Set_SlotVisible("HealthBar_Fill", healthTrackRatio > 0.f);

	// 두 슬롯의 저작 기준은 왼쪽 시작점이므로 흰 보호막 구간을 현재 체력 표시의 끝으로 옮긴다.
	f32_t healthX = 0.f, healthY = 0.f, healthWidth = 0.f, healthHeight = 0.f;

	if (m_pHUDRuntimeView->Get_SlotRect("HealthBar_Fill", healthX, healthY, healthWidth, healthHeight))
	{
		m_pHUDRuntimeView->Set_SlotRect(
			"HealthBar_Shield_Fill",
			healthX + healthWidth * healthTrackRatio,
			healthY,
			healthWidth * shieldRatio,
			healthHeight);
	}

	m_pHUDRuntimeView->Set_SlotFillRatio("HealthBar_Shield_Fill", 1.f);
	m_pHUDRuntimeView->Set_SlotVisible("HealthBar_Shield_Fill", shieldRatio > 0.f);
	m_pHUDRuntimeView->Set_SlotFillRatio("ManaBar_Fill", manaRatio);
	// Ember 자원을 사용하는 직업은 마나 채움 영역을 숨긴다. 가디언 나이트의 socket과 구슬 표시는 별도 갱신 함수가 맡는다.
	m_pHUDRuntimeView->Set_SlotVisible("ManaBar_Fill", manaRatio > 0.f && 0u == player.iEmberMaximumSockets);
}

// RenderQuickSlotKeyLabels가 선박 HUD일 때 위임한다. 현재 보급량·속도·키 글자를 기존 저작 기준점에 배치하며 view가 없거나 선박 HUD가 아니면 생략한다.
void CCombatHUDPresenter::RenderShipHudTexts()
{
	if (!m_bShipHudActive || nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewportSize.x / 1280.f;
	const f32_t fScaleY = vViewportSize.y / 720.f;
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);

	// 입력 위치·글자 크기는 HUD 기준 pixel이다. viewport 배율로 변환하고 측정한 글자 크기의 절반을 빼서 중심 정렬한다.
	const auto DrawHudText =
		[&](const wchar_t* pText, const f32_t fHudX, const f32_t fHudY, const f32_t fHudPx, const fvector_t vColor)
	{
		f32_t fScale = 1.f;
		const wstring_t strFont = UILabelFont::Resolve(TEXT("Font_YG760"), fHudPx * fUiScale, fScale);
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(strFont, pText);

		const float2_t vPosition(
			std::round(fHudX * fScaleX - vMeasured.x * fScale * 0.5f),
			std::round(fHudY * fScaleY - vMeasured.y * fScale * 0.5f));

		CGameInstance::Get().Draw_Text(
			strFont,
			pText,
			float2_t(vPosition.x + 1.f, vPosition.y + 1.f),
			XMVectorSet(0.f, 0.f, 0.f, 0.75f),
			0.f,
			float2_t(0.f, 0.f),
			fScale);
		CGameInstance::Get().Draw_Text(strFont, pText, vPosition, vColor, 0.f, float2_t(0.f, 0.f), fScale);
	};

	// 원본 1920×1080 무대 좌표를 HUD 기준 좌표로 2/3 축소해 옮긴다.
	// 무대 기준점(960,974)을 HUD의(673.5,644.702026)에 대응한다.
	constexpr f32_t STAGE_SCALE = 2.f / 3.f;
	const auto DrawStageText = [&](const wchar_t* pText,
								   const f32_t fStageX,
								   const f32_t fStageY,
								   const f32_t fStagePx,
								   const fvector_t vColor)
	{
		DrawHudText(
			pText,
			673.5f + (fStageX - 960.f) * STAGE_SCALE,
			644.702026f + (fStageY - 974.f) * STAGE_SCALE,
			fStagePx * STAGE_SCALE,
			vColor);
	};
	const fvector_t vWhite = XMVectorSet(1.f, 1.f, 1.f, 1.f);
	const fvector_t vSpeed = XMVectorSet(225.f / 255.f, 210.f / 255.f, 157.f / 255.f, 1.f);

	// 선박 보급량은 현재/최대로, 속도는 소수 한 자리 knot 문구로 표시한다.
	if (m_iShipSupplyMax > 0u)
	{
		const wstring strSupply = std::to_wstring(m_iShipSupply) + L"/" + std::to_wstring(m_iShipSupplyMax);

		DrawStageText(strSupply.c_str(), 961.f, 975.f, 17.f, vWhite);
	}

	const int32_t iKnotsTenths = static_cast<int32_t>(std::lround(m_fShipKnots * 10.f));
	const wstring strKnots =
		std::to_wstring(iKnotsTenths / 10) + L"." + std::to_wstring(iKnotsTenths % 10) + L" \uB178\uD2B8";

	DrawStageText(strKnots.c_str(), 960.f, 1051.f, 16.f, vSpeed);

	// 8개 슬롯의 기준 rect를 읽어 아래쪽 tab 중심에 키 문자를 배치한다.
	constexpr const char* SLOT_KEYS[] = {"Q", "W", "E", "R", "A", "S", "D", "F"};
	constexpr const wchar_t* SLOT_LABELS[] = {L"Q", L"W", L"E", L"R", L"A", L"S", L"D", L"F"};

	for (size_t i = 0; i < 8u; ++i)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pHUDRuntimeView->Get_SlotRect(string("Ship_Slot_") + SLOT_KEYS[i] + "_Frame", fX, fY, fWidth, fHeight))
		{
			continue;
		}

		DrawHudText(SLOT_LABELS[i], fX + fWidth * 0.5f, fY + fHeight * 0.83f, 13.f * STAGE_SCALE, vWhite);
	}

	// 선박 버튼의 키 문자는 기존 원본 무대 기준 좌표에 놓고 같은 좌표 변환을 사용한다.
	DrawStageText(L"T", 1109.f, 995.f, 13.f, vWhite);
	DrawStageText(L"Z", 1064.f, 1053.f, 13.f, vWhite);
	DrawStageText(L"SPACE", 1141.f, 1053.f, 13.f, vWhite);
	DrawStageText(L"C", 1224.f, 1053.f, 13.f, vWhite);
	DrawStageText(L"M", 1316.f, 1043.f, 13.f, vWhite);
	DrawStageText(L"\uC790\uB3D9 \uD56D\uB85C", 1316.f, 1057.f, 13.f, vWhite);
}

// Update_CombatHUD가 준비한 view에 Server의 mode·슬롯 index·cooldown을 표시한다.
// 호출자는 유효한 m_pHUDRuntimeView를 보장하며 mode 정의가 없으면 문양을 숨긴 상태로 반환한다.
void CCombatHUDPresenter::Update_KoukuHudMode()
{
	constexpr f32_t SERVER_TICK_HZ = 30.f;
	const float4_t vCooldownTint = float4_t(0.f, 0.f, 0.f, 150.f / 255.f);

	const HUD_KOUKU_GIMMICK_STATE& kouku = Get_CombatHUDGimmick();
	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();
	const bool_t bActive = kouku.isValid && HUD_KOUKU_HUD_MODE::NONE != kouku.eHudMode &&
						   ETOUI(LEVEL::KOUKUSAYDON_ARENA) == CGameInstance::Get().Get_CurrentLevelID();

	const auto* pMode = bActive ? Find_KoukuMode(kouku.eHudMode) : nullptr;

	// 판단 1. 공통 HUD 갱신이 슬롯을 먼저 켜므로 쿠크 mode가 꺼진 프레임에도 전용 문양을 다시 숨긴다.
	for (const char* pEmblemSlot : KOUKU_EMBLEM_SLOTS)
	{
		m_pHUDRuntimeView->Set_SlotVisible(pEmblemSlot, false);
	}

	// 판단 2. pMode의 멤버 strEmblemSlot에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pMode)
	{
		return;
	}

	// 쿠크 전용 ownerClass를 골라 class identity 표시를 제외한다.
	m_pHUDRuntimeView->Set_ActiveOwnerClass("KoukuSaydonInteraction");

	for (const char* pHiddenSlot : KOUKU_HIDDEN_SLOTS)
	{
		m_pHUDRuntimeView->Set_SlotVisible(pHiddenSlot, false);
	}

	m_pHUDRuntimeView->Set_SlotVisible(pMode->strEmblemSlot, true);

	for (size_t i = 0; i < HUD_KOUKU_SLOT_COUNT; ++i)
	{
		const string strKey = KOUKU_SLOT_KEYS[i];
		const string strIconSlot = "Skill_" + strKey + "_Icon";
		const string strCooldownSlot = "Skill_" + strKey + "_Cooldown";

		const int32_t iSkillIndex = kouku.ModeSkillIndexBySlot[i];

		// 카드 미로의 mouse 망치는 입력 동작으로 남고 HUD의 표시 가능 슬롯은 Has_VisibleSkillSlot이 제한한다.
		const bool_t bHasSkill =
			kouku.Has_VisibleSkillSlot(i) && static_cast<size_t>(iSkillIndex) < pMode->Skills.size();

		if (bHasSkill)
		{
			m_pHUDRuntimeView->Set_SlotTexture(
				strIconSlot,
				pMode->Skills[static_cast<size_t>(iSkillIndex)].strIconPath);
		}

		// 해당 칸에 표시할 스킬이 없으면 아이콘을 숨겨 기본 어두운 슬롯만 남긴다.
		m_pHUDRuntimeView->Set_SlotVisible(strIconSlot, bHasSkill);

		const uint32_t iEndTick = kouku.CooldownEndTicks[i];
		const uint32_t iRemaining = (bHasSkill && iEndTick > player.iServerTick) ? iEndTick - player.iServerTick : 0u;

		if (0u == iRemaining)
		{
			m_pHUDRuntimeView->Set_SlotArcRatio(strCooldownSlot, 0.f);
			m_pHUDRuntimeView->Set_SlotVisible(strCooldownSlot, false);
			continue;
		}

		const f32_t fRemainingSeconds = static_cast<f32_t>(iRemaining) / SERVER_TICK_HZ;
		const f32_t fTotalSeconds = kouku.CooldownDurationTicks[i] > 0u
										? static_cast<f32_t>(kouku.CooldownDurationTicks[i]) / SERVER_TICK_HZ
										: fRemainingSeconds;
		const f32_t fFraction =
			fTotalSeconds > 0.f ? (std::min)(1.f, (std::max)(0.f, fRemainingSeconds / fTotalSeconds)) : 0.f;

		m_pHUDRuntimeView->Set_SlotTint(strCooldownSlot, vCooldownTint);
		m_pHUDRuntimeView->Set_SlotArcRatio(strCooldownSlot, fFraction);
		m_pHUDRuntimeView->Set_SlotVisible(strCooldownSlot, true);
	}
}

// 공통 class HUD 갱신 뒤 복제된 탑승 ID로 일반 탈것 또는 선박 표시를 덮어쓴다.
// 이번 프레임의 선박 표시 플래그를 먼저 초기화하고 catalog·아이콘은 호출 동안만 차용한다.
void CCombatHUDPresenter::Update_VehicleHud(const CVehicleWindowView* pVehicles)
{
	m_bShipHudActive = false;

	// 판단 1. m_pHUDRuntimeView의 멤버 Set_ActiveOwnerClass에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();

	// 판단 2. 도보 상태의 class별 표시는 앞선 Update_CombatHUD의 ownerClass 선택이 복구한다. 이 함수는 탑승 상태일 때만 덮어쓴다.
	if (0u == player.iVehicleId)
	{
		return;
	}

	const vector<VEHICLE_SKILL_UI>* pSkills =
		nullptr != pVehicles ? pVehicles->Find_Skills(player.iVehicleId) : nullptr;

	// 탈것 전용 ownerClass를 고르고 class identity·T/V 슬롯을 숨긴다.
	m_pHUDRuntimeView->Set_ActiveOwnerClass("VehicleRiding");

	for (const char* pHiddenSlot : KOUKU_HIDDEN_SLOTS)
	{
		m_pHUDRuntimeView->Set_SlotVisible(pHiddenSlot, false);
	}

	// 선박은 일반 탈것 문양 대신 선박 전용 프레임을 표시한다. HP·자원·아이템·class 특수 슬롯은 선박 숨김 목록을 따른다.
	const VEHICLE_ACTOR_ENTRY* pMountedVehicle = CActorCatalog::Find_Vehicle(player.iVehicleId);
	const bool_t bShip = nullptr != pMountedVehicle && pMountedVehicle->isShip;

	m_bShipHudActive = bShip;
	m_pHUDRuntimeView->Set_SlotVisible("Vehicle_Hud_Emblem", !bShip);

	for (const char* pShipSlot : SHIP_HUD_SLOTS)
	{
		m_pHUDRuntimeView->Set_SlotVisible(pShipSlot, bShip);
	}

	if (bShip)
	{
		for (const char* pShipHiddenSlot : SHIP_HIDDEN_SLOTS)
		{
			m_pHUDRuntimeView->Set_SlotVisible(pShipHiddenSlot, false);
		}

		// 선박의 Ship_Slot_*를 사용하므로 class Q~F 슬롯의 이미지·가림·표식을 함께 숨긴다.
		for (const char* pKey : KOUKU_SLOT_KEYS)
		{
			for (const char* pPart : {"", "_Icon", "_Frame", "_Cooldown", "_Flash", "_TypeMark", "_Chain"})
			{
				m_pHUDRuntimeView->Set_SlotVisible(string("Skill_") + pKey + pPart, false);
			}
		}

		for (const char* pClassSlot : {"Skill_T_TypeMark", "Skill_T_Chain", "Skill_V_TypeMark", "Skill_V_Chain"})
		{
			m_pHUDRuntimeView->Set_SlotVisible(pClassSlot, false);
		}

		// 판단 3. 선박의 8개 키 중 실제 등록된 VEHICLE_SKILL_UI만 아이콘을 표시한다.
		// 시간 표시는 해당 탈것 스킬의 Server cooldown을 사용한다.
		for (size_t i = 0; i < HUD_KOUKU_SLOT_COUNT; ++i)
		{
			const string strKey = KOUKU_SLOT_KEYS[i];
			const VEHICLE_SKILL_UI* pSkill = nullptr;

			if (nullptr != pSkills)
			{
				for (const VEHICLE_SKILL_UI& Skill : *pSkills)
				{
					if (Skill.strSlot == strKey)
					{
						pSkill = &Skill;
					}
				}
			}

			const string strIconSlot = "Ship_Slot_" + strKey + "_Icon";
			const string strCooldownSlot = "Ship_Slot_" + strKey + "_Cooldown";
			const bool_t bHasIcon = nullptr != pSkill && !pSkill->strIconAsset.empty();

			if (bHasIcon)
			{
				m_pHUDRuntimeView->Set_SlotTexture(strIconSlot, pSkill->strIconAsset);
			}

			m_pHUDRuntimeView->Set_SlotVisible(strIconSlot, bHasIcon);

			const f32_t fRatio =
				nullptr != pSkill ? Resolve_HudCooldownRatio(player, pSkill->iSkillId, pSkill->iCooldownMs, strIconSlot)
								  : 0.f;

			m_pHUDRuntimeView->Set_SlotTint(strCooldownSlot, float4_t(0.f, 0.f, 0.f, 150.f / 255.f));
			m_pHUDRuntimeView->Set_SlotArcRatio(strCooldownSlot, fRatio);
			m_pHUDRuntimeView->Set_SlotVisible(strCooldownSlot, fRatio > 0.f);
		}

		// 선박 boost의 남은 cooldown 비율을 1에서 빼 준비된 비율로 링을 채운다.
		f32_t fBoostReady = 1.f;

		if (nullptr != pSkills)
		{
			for (const VEHICLE_SKILL_UI& Skill : *pSkills)
			{
				if ("SPACE" == Skill.strSlot)
				{
					fBoostReady = 1.f - Resolve_HudCooldownRatio(player, Skill.iSkillId, Skill.iCooldownMs, string());
				}
			}
		}

		m_pHUDRuntimeView->Set_SlotArcRatio("Ship_Btn_Boost_Fill", fBoostReady);

		// 현재는 보급 소모 상태를 별도 사용하지 않고 catalog 최대량을 현재량에도 대입한다.
		// 최대량이 0이면 빈 frame, 양수이면 가득 찬 frame을 표시한다.
		m_iShipSupplyMax = pMountedVehicle->iMaxSupply;
		m_iShipSupply = m_iShipSupplyMax;
		constexpr int32_t SHIP_DOME_FRAME_COUNT = 41;
		const f32_t fSupplyRatio =
			m_iShipSupplyMax > 0u
				? std::clamp(static_cast<f32_t>(m_iShipSupply) / static_cast<f32_t>(m_iShipSupplyMax), 0.f, 1.f)
				: 0.f;

		m_pHUDRuntimeView->Set_Animation_Frame(
			"Ship_Hud_Dome",
			static_cast<int32_t>(std::lround(fSupplyRatio * static_cast<f32_t>(SHIP_DOME_FRAME_COUNT - 1))));

		// 노트 표시는 기존 표본에서 정한 추정 배율 22.3/4를 m/s 이동 속도에 곱한다.
		// 정확한 물리 단위 환산값이 아니며 이동 목표가 없으면 0으로 표시한다.
		constexpr f32_t SHIP_KNOTS_PER_METER_PER_SECOND = 22.3f / 4.f;

		m_fShipKnots = player.hasMoveGoal ? player.fMoveSpeed * SHIP_KNOTS_PER_METER_PER_SECOND : 0.f;
		return;
	}

	// 일반 탈것은 등록된 키의 아이콘과 cooldown을 사용하고 나머지는 잠금 아이콘을 표시한다.
	// SPACE는 아래 별도 특수 슬롯에서 처리한다.
	for (size_t i = 0; i < HUD_KOUKU_SLOT_COUNT; ++i)
	{
		const string strKey = KOUKU_SLOT_KEYS[i];
		const VEHICLE_SKILL_UI* pSkill = nullptr;

		if (nullptr != pSkills)
		{
			for (const VEHICLE_SKILL_UI& Skill : *pSkills)
			{
				if (Skill.strSlot == strKey)
				{
					pSkill = &Skill;
				}
			}
		}

		const string strIconSlot = "Skill_" + strKey + "_Icon";

		m_pHUDRuntimeView->Set_SlotTexture(
			strIconSlot,
			nullptr != pSkill ? pSkill->strIconAsset : string("UI/Vehicle/Vehicle_LockIcon.png"));
		m_pHUDRuntimeView->Set_SlotVisible(strIconSlot, true);

		const string strCooldownSlot = "Skill_" + strKey + "_Cooldown";
		const f32_t fRatio =
			nullptr != pSkill
				? Resolve_HudCooldownRatio(player, pSkill->iSkillId, pSkill->iCooldownMs, "Skill_" + strKey)
				: 0.f;

		m_pHUDRuntimeView->Set_SlotTint(strCooldownSlot, float4_t(0.f, 0.f, 0.f, 150.f / 255.f));
		m_pHUDRuntimeView->Set_SlotArcRatio(strCooldownSlot, fRatio);
		m_pHUDRuntimeView->Set_SlotVisible(strCooldownSlot, fRatio > 0.f);
	}
}

// Server가 물총을 장착한 도보 마하라카 플레이어일 때 기존 class HUD를 물총 슬롯으로 바꾼다.
void CCombatHUDPresenter::Update_WaterGunHud()
{
	// 판단 1. m_pHUDRuntimeView의 멤버 Set_ActiveOwnerClass에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();

	if (!Uses_WaterGunHUD(CGameInstance::Get().Get_CurrentLevelID(), player))
	{
		return;
	}

	// 워터팡 전용 ownerClass를 고르고 class identity·T/V를 숨긴 뒤 pickup 문양을 표시한다.
	m_pHUDRuntimeView->Set_ActiveOwnerClass("WaterpangWaterGun");

	for (const char* pHiddenSlot : KOUKU_HIDDEN_SLOTS)
	{
		m_pHUDRuntimeView->Set_SlotVisible(pHiddenSlot, false);
	}

	m_pHUDRuntimeView->Set_SlotVisible("Kouku_Emblem_Pickup", true);

	// 판단 2. Shared의 물총 스킬 표에 있는 키만 아이콘·cooldown을 표시한다. 해당 키가 없으면 아이콘과 가림 슬롯을 함께 숨긴다.
	for (size_t i = 0; i < HUD_KOUKU_SLOT_COUNT; ++i)
	{
		const string strKey = KOUKU_SLOT_KEYS[i];
		const string strIconSlot = "Skill_" + strKey + "_Icon";
		const string strCooldownSlot = "Skill_" + strKey + "_Cooldown";
		const LostArk::Shared::MAHARAKA_WATERGUN_SKILL* pGun =
			LostArk::Shared::Find_MaharakaWaterGunSkillBySlot(strKey.front());

		// 판단 2-1. pGun의 멤버 iSkillId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pGun)
		{
			m_pHUDRuntimeView->Set_SlotVisible(strIconSlot, false);
			m_pHUDRuntimeView->Set_SlotArcRatio(strCooldownSlot, 0.f);
			m_pHUDRuntimeView->Set_SlotVisible(strCooldownSlot, false);
			continue;
		}

		m_pHUDRuntimeView->Set_SlotTexture(
			strIconSlot,
			"UI/HUD/Waterpang/skill_" + std::to_string(pGun->iSkillId) + ".png");
		m_pHUDRuntimeView->Set_SlotVisible(strIconSlot, true);

		const f32_t fRatio =
			pGun->iCooldownMs > 0u
				? Resolve_HudCooldownRatio(player, pGun->iSkillId, pGun->iCooldownMs, "Skill_" + strKey)
				: 0.f;

		m_pHUDRuntimeView->Set_SlotTint(strCooldownSlot, float4_t(0.f, 0.f, 0.f, 150.f / 255.f));
		m_pHUDRuntimeView->Set_SlotArcRatio(strCooldownSlot, fRatio);
		m_pHUDRuntimeView->Set_SlotVisible(strCooldownSlot, fRatio > 0.f);
	}
}

// 현재 SPACE 동작의 cooldown 표시를 결정하고 숨기는 경우 예약된 시간 글자까지 정리한다.
void CCombatHUDPresenter::Update_SpecialSlot(const CVehicleWindowView* pVehicles)
{
	// 판단 1. m_pHUDRuntimeView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	// 선박의 SPACE는 전용 boost 버튼이 표시하므로 일반 특수 슬롯과 예약된 글자를 숨긴다.
	if (m_bShipHudActive)
	{
		m_bHudSpecialSlotShown = false;

		for (const char* pSpecial :
			 {"Special_Space", "Special_Space_Frame", "Special_Space_Icon", "Special_Space_Cooldown"})
		{
			m_pHUDRuntimeView->Set_SlotVisible(pSpecial, false);
		}

		m_HudTimedTexts.erase(
			std::remove_if(
				m_HudTimedTexts.begin(),
				m_HudTimedTexts.end(),
				[](const HUD_TIMED_TEXT& Text)
				{
					return "Special_Space" == Text.strSlotId;
				}),
			m_HudTimedTexts.end());
		return;
	}

	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();
	const HUD_KOUKU_GIMMICK_STATE& kouku = Get_CombatHUDGimmick();
	const bool_t bKoukuMode = kouku.isValid && HUD_KOUKU_HUD_MODE::NONE != kouku.eHudMode;

	// 탑승 중이면 탈것 SPACE 스킬을, 도보이면 현재 class·stance에 맞는 SPACE 스킬을 고른다.
	const char* pIcon = nullptr;
	f32_t fRatio = 0.f;

	if (0u != player.iVehicleId)
	{
		const vector<VEHICLE_SKILL_UI>* pSkills =
			nullptr != pVehicles ? pVehicles->Find_Skills(player.iVehicleId) : nullptr;

		if (nullptr != pSkills)
		{
			for (const VEHICLE_SKILL_UI& Skill : *pSkills)
			{
				if ("SPACE" != Skill.strSlot)
				{
					continue;
				}

				pIcon = Skill.strIconAsset.c_str();
				fRatio = Resolve_HudCooldownRatio(player, Skill.iSkillId, Skill.iCooldownMs, "Special_Space");
			}
		}
	}
	else if (
		const PLAYER_SKILL_DEFINITION* pSkill =
			CPlayerSkillCatalog::Find_BySlot(player.eCharacterClass, "SPACE", player.eStance);
		nullptr != pSkill)
	{
		pIcon = Find_HudSkillIcon(pSkill->iSkillId);
		fRatio = Resolve_HudCooldownRatio(player, pSkill->iSkillId, pSkill->iCooldownMs, "Special_Space");
	}

	// 일반 특수 슬롯은 쿠크 상호작용 mode가 아니고 유효 플레이어·아이콘·진행 중 cooldown이 있을 때만 표시한다.
	m_bHudSpecialSlotShown = !bKoukuMode && nullptr != pIcon && player.isValid && fRatio > 0.f;
	m_pHUDRuntimeView->Set_SlotVisible("Special_Space", m_bHudSpecialSlotShown);
	m_pHUDRuntimeView->Set_SlotVisible("Special_Space_Frame", m_bHudSpecialSlotShown);
	m_pHUDRuntimeView->Set_SlotVisible("Special_Space_Icon", m_bHudSpecialSlotShown);

	if (m_bHudSpecialSlotShown)
	{
		m_pHUDRuntimeView->Set_SlotTexture("Special_Space_Icon", pIcon);
	}

	m_pHUDRuntimeView->Set_SlotArcRatio("Special_Space_Cooldown", fRatio);
	m_pHUDRuntimeView->Set_SlotVisible("Special_Space_Cooldown", m_bHudSpecialSlotShown);

	if (!m_bHudSpecialSlotShown)
	{
		// 숨긴 슬롯에는 앞서 예약한 남은 시간 글자도 남지 않게 제거한다.
		m_HudTimedTexts.erase(
			std::remove_if(
				m_HudTimedTexts.begin(),
				m_HudTimedTexts.end(),
				[](const HUD_TIMED_TEXT& Text)
				{
					return "Special_Space" == Text.strSlotId;
				}),
			m_HudTimedTexts.end());
	}
}

// 저작된 source 순서로 최대 네 개씩 buff/debuff 표시 값을 모은 뒤 스킬 buff를 남은 자리에 추가한다.
// 아이콘 포인터는 멤버 문자열 또는 탈것 목록을 이 호출 동안만 차용하며 실제 buff 적용·만료는 Server가 소유한다.
void CCombatHUDPresenter::Update_BuffBar(const CVehicleWindowView* pVehicles)
{
	if (nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();
	constexpr size_t BUFF_SLOTS = 4;
	// CCombatHUDPresenter::Update_BuffBar의 Buffs에서 pIcon, iEndTick를 함께 보관한다.
	struct BUFF_DRAW
	{
		const string* pIcon;
		uint32_t iEndTick;
		f32_t fRatio;
	};
	vector<BUFF_DRAW> Buffs, Debuffs;
	Buffs.reserve(BUFF_SLOTS);
	Debuffs.reserve(BUFF_SLOTS);

	// 판단 1. 버프 활성 상태는 복제된 플레이어 값으로 판정하고 저작 JSON은 표시 아이콘·분류를 연결한다.
	for (const HUD_BUFF_SOURCE& Source : m_HudBuffSources)
	{
		if (!player.isValid)
		{
			break;
		}

		BUFF_DRAW Draw{&Source.strIconAsset, 0u, 0.f};
		bool_t bActive = false;

		if ("vehicle" == Source.strSource)
		{
			const string* pVehicleIcon = (0u != player.iVehicleId && nullptr != pVehicles)
											 ? pVehicles->Find_IconAsset(player.iVehicleId)
											 : nullptr;

			bActive = nullptr != pVehicleIcon && !pVehicleIcon->empty();
			Draw.pIcon = pVehicleIcon;
		}
		else if ("stance" == Source.strSource)
		{
			bActive = ("WARLORD_DEFENSE" == Source.strStance &&
					   LostArk::Shared::PLAYER_STANCE_ID::WARLORD_DEFENSE == player.eStance) ||
					  ("GUARDIANKNIGHT_DRAGON" == Source.strStance &&
					   LostArk::Shared::PLAYER_STANCE_ID::GUARDIANKNIGHT_DRAGON == player.eStance);
		}
		else if ("silence" == Source.strSource)
		{
			bActive = Is_ServerDeadlinePending(player.iServerTick, player.iSilenceEndTick);
			Draw.iEndTick = player.iSilenceEndTick;

			if (bActive && 0u != player.iSilenceDurationTicks)
			{
				Draw.fRatio = std::clamp(
					static_cast<f32_t>(player.iSilenceEndTick - player.iServerTick) /
						static_cast<f32_t>(player.iSilenceDurationTicks),
					0.f,
					1.f);
			}
		}
		else if ("fetter" == Source.strSource)
		{
			bActive = player.isPatternBound;
			Draw.iEndTick = player.iPatternBindEndTick > player.iServerTick ? player.iPatternBindEndTick : 0u;
		}
		else if ("fear" == Source.strSource)
		{
			bActive = Is_ServerDeadlinePending(player.iServerTick, player.iFearEndTick);
			Draw.iEndTick = player.iFearEndTick;
		}

		if (!bActive || nullptr == Draw.pIcon || Draw.pIcon->empty())
		{
			continue;
		}

		vector<BUFF_DRAW>& List = Source.bDebuff ? Debuffs : Buffs;

		if (List.size() < BUFF_SLOTS)
		{
			List.push_back(Draw);
		}
	}

	// 스킬이 준 활성 buff ID를 아이콘 표에서 찾아 표시한다. 현재 플레이어 buff와 보스에게 적용된 buff를 같은 조회 함수로 처리한다.
	// snapshot의 buff 배열과 아이콘 문자열을 복사하지 않고 이 호출 동안 조회한다. 만료됐거나 아이콘이 없는 항목은 건너뛴다.
	const auto AppendSkillBuffs = [&](const LostArk::Shared::ACTIVE_BUFF* pBuffs,
									  const size_t iCount,
									  const uint32_t iServerTick,
									  vector<BUFF_DRAW>& List)
	{
		for (size_t i = 0; i < iCount && List.size() < BUFF_SLOTS; ++i)
		{
			const auto Found = m_HudSkillBuffIcons.find(pBuffs[i].iBuffId);

			// 판단 2. m_HudSkillBuffIcons의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (m_HudSkillBuffIcons.end() == Found || Found->second.empty())
			{
				continue;
			}

			if (!Is_ServerDeadlinePending(iServerTick, pBuffs[i].iEndTick))
			{
				continue;
			}

			List.push_back({&Found->second, pBuffs[i].iEndTick, 0.f});
		}
	};

	if (player.isValid)
	{
		AppendSkillBuffs(player.ActiveBuffs, player.iActiveBuffCount, player.iServerTick, Buffs);
	}

	const HUD_BOSS_STATE& boss = CCombatHUDViewModel::Get().Get_Boss();

	if (boss.isValid)
	{
		AppendSkillBuffs(boss.ActiveBuffs, boss.iActiveBuffCount, player.iServerTick, Debuffs);
	}

	const auto Apply = [&](const char* pPrefix, const vector<BUFF_DRAW>& List, const bool_t bDebuff)
	{
		for (size_t i = 0; i < BUFF_SLOTS; ++i)
		{
			const string strBase = string(pPrefix) + "_" + std::to_string(i);
			const bool_t bShown = i < List.size();

			m_pHUDRuntimeView->Set_SlotVisible(strBase + "_Bg", bShown);
			m_pHUDRuntimeView->Set_SlotVisible(strBase + "_Border", bShown);
			m_pHUDRuntimeView->Set_SlotVisible(strBase + "_Icon", bShown);

			if (!bShown)
			{
				m_pHUDRuntimeView->Set_SlotVisible(strBase + "_Cooldown", false);
				continue;
			}

			const BUFF_DRAW& Draw = List[i];

			m_pHUDRuntimeView->Set_SlotTexture(strBase + "_Icon", *Draw.pIcon);
			m_pHUDRuntimeView->Set_SlotArcRatio(strBase + "_Cooldown", Draw.fRatio);
			m_pHUDRuntimeView->Set_SlotVisible(strBase + "_Cooldown", Draw.fRatio > 0.f);

			if (0u != Draw.iEndTick)
			{
				m_HudTimedTexts.push_back({strBase + "_Icon", Draw.iEndTick, bDebuff, true});
			}
		}
	};

	Apply("Buff", Buffs, false);
	Apply("Debuff", Debuffs, true);
}

// class 스킬의 종류 표식과 현재 combo 입력 window를 sprite에 표시한다.
// Server 입력 허용 판정은 바꾸지 않으며 탈것·쿠크 mode에서는 class 표식을 숨긴다.
void CCombatHUDPresenter::Update_SkillSlotMarks()
{
	if (nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();
	const HUD_KOUKU_GIMMICK_STATE& kouku = Get_CombatHUDGimmick();
	const bool_t bClassSlots =
		0u == player.iVehicleId && !(kouku.isValid && HUD_KOUKU_HUD_MODE::NONE != kouku.eHudMode);
	constexpr f32_t SERVER_TICK_HZ = 30.f;
	constexpr const char* INPUT_SLOTS[] = {"Q", "W", "E", "R", "A", "S", "D", "F", "T", "V"};

	for (const char* pInputSlot : INPUT_SLOTS)
	{
		const string strMarkSlot = string("Skill_") + pInputSlot + "_TypeMark";
		const string strChainSlot = string("Skill_") + pInputSlot + "_Chain";
		const PLAYER_SKILL_DEFINITION* pSkill =
			bClassSlots ? CPlayerSkillCatalog::Find_BySlot(player.eCharacterClass, pInputSlot, player.eStance)
						: nullptr;

		// 스킬별 표식 종류는 m_HudSkillMarks, 종류별 이미지는 m_HudSkillMarkAssets에서 연결한다.
		const string* pMarkAsset = nullptr;

		// 판단 1. pSkill의 참조를 얻은 경우에만 멤버 iSkillId에 접근한다.
		if (nullptr != pSkill)
		{
			for (const HUD_SKILL_MARK& Mark : m_HudSkillMarks)
			{
				// 판단 1-1. 이번 순회가 찾는 스킬 ID는 pSkill다. Mark.iSkillId가 다른 항목에는 같은 처리를 적용하지 않는다.
				if (Mark.iSkillId != pSkill->iSkillId)
				{
					continue;
				}

				for (const auto& Asset : m_HudSkillMarkAssets)
				{
					if (Asset.first == Mark.strMark)
					{
						pMarkAsset = &Asset.second;
					}
				}
			}
		}

		if (nullptr != pMarkAsset)
		{
			m_pHUDRuntimeView->Set_SlotTexture(strMarkSlot, *pMarkAsset);
		}

		m_pHUDRuntimeView->Set_SlotVisible(strMarkSlot, nullptr != pMarkAsset);

		// 현재 시전 스킬·combo stage가 일치할 때만 입력 window의 남은 비율을 계산한다.
		// 시작/현재 tick은 복제 상태이고 window의 열림·닫힘 ms는 같은 스킬 catalog의 stage 값이다.
		f32_t fChain = 0.f;

		if (nullptr != pSkill && pSkill->iSkillId == player.iCurrentSkillId && player.iComboStage > 0u &&
			player.iComboStage <= pSkill->ComboStages.size())
		{
			const PLAYER_COMBO_STAGE_TIMING& Stage = pSkill->ComboStages[player.iComboStage - 1u];

			if (Stage.iInputCloseMs > Stage.iInputOpenMs && player.iServerTick >= player.iActionStartTick)
			{
				const f32_t fElapsedMs =
					static_cast<f32_t>(player.iServerTick - player.iActionStartTick) * 1000.f / SERVER_TICK_HZ;

				if (fElapsedMs >= static_cast<f32_t>(Stage.iInputOpenMs) &&
					fElapsedMs <= static_cast<f32_t>(Stage.iInputCloseMs))
				{
					fChain = (static_cast<f32_t>(Stage.iInputCloseMs) - fElapsedMs) /
							 static_cast<f32_t>(Stage.iInputCloseMs - Stage.iInputOpenMs);
				}
			}
		}

		m_pHUDRuntimeView->Set_SlotArcRatio(strChainSlot, std::clamp(fChain, 0.f, 1.f));
		m_pHUDRuntimeView->Set_SlotVisible(strChainSlot, fChain > 0.f);
	}
}

// 초기화가 스킬 표식·버프 source·buff ID 아이콘의 저작 JSON을 읽는다. 먼저 기존 목록을 비우므로 실패가 이전 값을 보존하는 reload 계약은 아니다.
// 세 문서는 각각 지역 값으로 검증한 뒤 해당 목록만 확정하며 숫자 ID는 타입 검사 뒤 기존 정수 변환을 사용한다.
void CCombatHUDPresenter::Load_HudQuickSlotData()
{
	m_HudSkillMarks.clear();
	m_HudSkillMarkAssets.clear();
	m_HudBuffSources.clear();
	m_HudSkillBuffIcons.clear();

	// Data 상대 파일의 byte를 읽고 JSON object인지 확인한다. 오류 문자열은 이 helper 밖으로 전달하지 않는다.
	const auto ReadObject = [](const wchar_t* pRelative, DATA_JSON_VALUE& Root) -> bool_t
	{
		ifstream Stream(CProjectDataRoot::Resolve(pRelative), ios::binary);

		// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
		if (!Stream.is_open())
		{
			return false;
		}

		const string Text((istreambuf_iterator<char>(Stream)), istreambuf_iterator<char>());
		string Error;

		return CDataJson::Parse(Text, Root, Error) && Root.Is_Object();
	};

	DATA_JSON_VALUE Marks;

	if (ReadObject(L"UI/HUD/SkillSlotMarks.json", Marks))
	{
		vector<HUD_SKILL_MARK> StagedMarks;
		vector<pair<string, string>> StagedAssets;
		bool_t bValid = true;

		// 판단 2. pAssets의 JSON 태그를 검사한 뒤 Get_Object로 값을 읽는다.
		if (const DATA_JSON_VALUE* pAssets = Marks.Find("assets"); nullptr != pAssets && pAssets->Is_Object())
		{
			// 판단 2-1. StagedAssets에 넣을 값은 pAssets->Get_Object()의 각 항목에서 가져온다.
			for (const auto& Entry : pAssets->Get_Object())
			{
				// 판단 2-1-1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
				if (!Entry.second.Is_String())
				{
					bValid = false;
					break;
				}

				StagedAssets.emplace_back(Entry.first, Entry.second.Get_String());
			}
		}

		const DATA_JSON_VALUE* pMarks = Marks.Find("marks");

		if (nullptr == pMarks || !pMarks->Is_Array())
		{
			bValid = false;
		}
		else
		{
			// 판단 3. StagedMarks에 넣을 값은 pMarks->Get_Array()의 각 항목에서 가져온다.
			for (const DATA_JSON_VALUE& Value : pMarks->Get_Array())
			{
				const DATA_JSON_VALUE* pId = Value.Is_Object() ? Value.Find("skillId") : nullptr;
				const DATA_JSON_VALUE* pMark = Value.Is_Object() ? Value.Find("mark") : nullptr;

				// 판단 3-1. pId의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (nullptr == pId || !pId->Is_Number() || nullptr == pMark || !pMark->Is_String())
				{
					bValid = false;
					break;
				}

				StagedMarks.push_back({static_cast<uint32_t>(pId->Get_Number()), pMark->Get_String()});
			}
		}

		if (bValid)
		{
			m_HudSkillMarks = std::move(StagedMarks);
			m_HudSkillMarkAssets = std::move(StagedAssets);
		}
		else
		{
			OutputDebugStringA("[HUD] SkillSlotMarks.json is invalid -- no skill type marks.\n");
		}
	}

	DATA_JSON_VALUE Buffs;

	if (ReadObject(L"UI/HUD/HudBuffSources.json", Buffs))
	{
		vector<HUD_BUFF_SOURCE> Staged;
		bool_t bValid = true;
		const DATA_JSON_VALUE* pSources = Buffs.Find("sources");

		if (nullptr == pSources || !pSources->Is_Array())
		{
			bValid = false;
		}
		else
		{
			for (const DATA_JSON_VALUE& Value : pSources->Get_Array())
			{
				const DATA_JSON_VALUE* pSource = Value.Is_Object() ? Value.Find("source") : nullptr;
				const DATA_JSON_VALUE* pKind = Value.Is_Object() ? Value.Find("kind") : nullptr;

				// 판단 4. pSource의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (nullptr == pSource || !pSource->Is_String() || nullptr == pKind || !pKind->Is_String())
				{
					bValid = false;
					break;
				}

				HUD_BUFF_SOURCE Source{};
				Source.strSource = pSource->Get_String();
				Source.bDebuff = "debuff" == pKind->Get_String();

				if (const DATA_JSON_VALUE* pStance = Value.Find("stance"); nullptr != pStance && pStance->Is_String())
				{
					Source.strStance = pStance->Get_String();
				}

				if (const DATA_JSON_VALUE* pIcon = Value.Find("iconAsset"); nullptr != pIcon && pIcon->Is_String())
				{
					Source.strIconAsset = pIcon->Get_String();
				}

				Staged.push_back(std::move(Source));
			}
		}

		if (bValid)
		{
			m_HudBuffSources = std::move(Staged);
		}
		else
		{
			OutputDebugStringA("[HUD] HudBuffSources.json is invalid -- no buff bar.\n");
		}
	}

	DATA_JSON_VALUE BuffIcons;

	if (ReadObject(L"UI/HUD/HudBuffIcons.json", BuffIcons))
	{
		unordered_map<uint32_t, string> Staged;
		bool_t bValid = true;
		const DATA_JSON_VALUE* pIcons = BuffIcons.Find("icons");

		if (nullptr == pIcons || !pIcons->Is_Array())
		{
			bValid = false;
		}
		else
		{
			for (const DATA_JSON_VALUE& Value : pIcons->Get_Array())
			{
				const DATA_JSON_VALUE* pBuffId = Value.Is_Object() ? Value.Find("buffId") : nullptr;
				const DATA_JSON_VALUE* pAsset = Value.Is_Object() ? Value.Find("iconAsset") : nullptr;

				if (nullptr == pBuffId || !pBuffId->Is_Number() || nullptr == pAsset || !pAsset->Is_String() ||
					pAsset->Get_String().empty())
				{
					bValid = false;
					break;
				}

				Staged.emplace(static_cast<uint32_t>(pBuffId->Get_Number()), pAsset->Get_String());
			}
		}

		if (bValid)
		{
			m_HudSkillBuffIcons = std::move(Staged);
		}
		else
		{
			OutputDebugStringA("[HUD] HudBuffIcons.json is invalid -- no skill buff icons.\n");
		}
	}
}

// 초기화가 쿠크 mode의 emblem·icon 목록을 값으로 읽는다. 기존 목록을 먼저 비우고 전체 mode 검증 성공 뒤 교체하므로 실패하면 빈 목록이다.
void CCombatHUDPresenter::Load_KoukuHudModes()
{
	m_KoukuHudModes.clear();

	const filesystem::path DataPath = CProjectDataRoot::Resolve(L"UI/KoukuSaydon/KoukuHudModes.json");
	ifstream Stream(DataPath, ios::binary);

	if (!Stream.is_open())
	{
		OutputDebugStringA("[KoukuHudMode] KoukuHudModes.json missing -- no interaction mode can show.\n");
		return;
	}

	const string Text((istreambuf_iterator<char>(Stream)), istreambuf_iterator<char>());
	DATA_JSON_VALUE Root;
	string Error;

	if (!CDataJson::Parse(Text, Root, Error) || !Root.Is_Object())
	{
		OutputDebugStringA(("[KoukuHudMode] KoukuHudModes.json parse failed: " + Error + "\n").c_str());
		return;
	}

	const DATA_JSON_VALUE* pModes = Root.Find("modes");

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pModes의 JSON 형식을 먼저 확인한다.
	if (nullptr == pModes || !pModes->Is_Array())
	{
		return;
	}

	vector<KOUKU_HUD_MODE_DEF> Staged;

	// 판단 2. Mode.Skills에 넣을 값은 pModes->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& Value : pModes->Get_Array())
	{
		if (!Value.Is_Object())
		{
			return;
		}

		KOUKU_HUD_MODE_DEF Mode{};
		const DATA_JSON_VALUE* pId = Value.Find("id");
		const DATA_JSON_VALUE* pEmblem = Value.Find("emblemSlot");
		const DATA_JSON_VALUE* pSkills = Value.Find("skills");

		// 판단 2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pId의 JSON 형식을 먼저 확인한다.
		if (nullptr == pId || !pId->Is_String() || pId->Get_String().empty() || nullptr == pEmblem ||
			!pEmblem->Is_String() || nullptr == pSkills || !pSkills->Is_Array() ||
			pSkills->Get_Array().size() > HUD_KOUKU_SLOT_COUNT)
		{
			OutputDebugStringA("[KoukuHudMode] KoukuHudModes.json has an invalid mode entry -- file rejected.\n");
			return;
		}

		Mode.strId = pId->Get_String();
		Mode.strEmblemSlot = pEmblem->Get_String();

		if (const DATA_JSON_VALUE* pRandom = Value.Find("randomOrder"); nullptr != pRandom && pRandom->Is_Boolean())
		{
			Mode.bRandomOrder = pRandom->Get_Boolean();
		}

		// 판단 2-2. Mode.Skills에 넣을 값은 pSkills->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& Skill : pSkills->Get_Array())
		{
			const DATA_JSON_VALUE* pIcon = Skill.Is_Object() ? Skill.Find("iconPath") : nullptr;

			// 판단 2-2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pIcon의 JSON 형식을 먼저 확인한다.
			if (nullptr == pIcon || !pIcon->Is_String() || pIcon->Get_String().empty())
			{
				OutputDebugStringA("[KoukuHudMode] KoukuHudModes.json skill without iconPath -- file rejected.\n");
				return;
			}

			KOUKU_HUD_MODE_SKILL Entry{};
			Entry.strIconPath = pIcon->Get_String();

			if (const DATA_JSON_VALUE* pName = Skill.Find("displayName"); nullptr != pName && pName->Is_String())
			{
				Entry.strDisplayName = pName->Get_String();
			}

			Mode.Skills.push_back(std::move(Entry));
		}

		Staged.push_back(std::move(Mode));
	}

	m_KoukuHudModes = std::move(Staged);
}

// Update_CombatHUD가 복제된 현재 스킬·단계·시작 tick과 로컬 스킬 정의를 조합해 HOLD 게이지를 갱신한다.
// 표시용 경과 시간·취소 추정만 presenter에 보관하며 Server 스킬 진행이나 입력 해제 상태를 변경하지 않는다.
void CCombatHUDPresenter::Update_ChargeGauge()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.ChargeGauge.Update");
	if (nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();

	// 판단 1. HOLD 게이지는 Server snapshot의 단계·tick을 표시한다. 17240은 단계2에서 300ms씩 세 번, 분기형 HOLD는 단계2 비율로 채운다.
	// 일반 HOLD는 관측한 단계 시간을 누적해 최초 타격까지 채우며 단계 누락·50ms 초과 단축은 표시 취소로 추정한다. 실제 키 해제 원인은 받지 않는다.
	constexpr LostArk::Shared::SKILL_ID FULL_BARREL_CANNON_SKILL_ID = 17240;
	constexpr uint8_t FULL_BARREL_CANNON_PUMP_STAGE = 2u;
	constexpr f32_t FULL_BARREL_CANNON_PUMP_MS = 300.f;
	constexpr uint32_t FULL_BARREL_CANNON_PUMP_COUNT = 3u;
	constexpr f32_t SERVER_TICK_HZ = 30.f;

	// 세 단계이고 첫 단계의 comboAdvanceMs가 actionDurationMs보다 짧으면 분기형 HOLD 표시로 처리한다.
	// 단계2에서 경과 시간/해당 단계 지속 시간으로 채우며 일반 HOLD의 조기 종료 추정은 적용하지 않는다.
	constexpr uint8_t BRANCHING_HOLD_LOOP_STAGE = 2u;

	bool_t bCharging = false;
	f32_t fChargeProgress = 0.f;
	const bool_t bIsHoldAction =
		player.isValid && LostArk::Shared::PLAYER_ACTION_STATE::SKILL == player.eAction && 0u != player.iComboStage;
	const PLAYER_SKILL_DEFINITION* pSkill =
		bIsHoldAction ? CPlayerSkillCatalog::Find_ById(player.iCurrentSkillId) : nullptr;
	const bool_t bValidHoldStage = nullptr != pSkill &&
								   LostArk::Shared::PLAYER_SKILL_KIND::HOLD == pSkill->eSkillKind &&
								   player.iComboStage <= pSkill->ComboStages.size();

	if (!bValidHoldStage)
	{
		// 판단 2. 유효한 HOLD 단계가 아니면 추적 skill ID와 취소 flag를 초기화한다. 다음 일반 HOLD 시작에서 나머지 추적 상태도 새로 설정한다.
		m_iChargeGaugeTrackedSkillId = LostArk::Shared::INVALID_SKILL_ID;
		m_bChargeGaugeCancelled = false;
	}
	else if (FULL_BARREL_CANNON_SKILL_ID == pSkill->iSkillId)
	{
		if (FULL_BARREL_CANNON_PUMP_STAGE == player.iComboStage)
		{
			f32_t fStageAgeSeconds = 0.f;
			CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				player.iServerTick,
				player.iActionStartTick,
				SERVER_TICK_HZ,
				fStageAgeSeconds);

			const f32_t fStageAgeMs = fStageAgeSeconds * 1000.f;
			const f32_t fPumpTotalMs = FULL_BARREL_CANNON_PUMP_MS * FULL_BARREL_CANNON_PUMP_COUNT;
			const f32_t fClampedAgeMs = std::clamp(fStageAgeMs, 0.f, fPumpTotalMs);

			// 현재 단계 나이를0~900ms로 제한하고300ms 나머지로 한 번의 pump 진행률을 만든다. 정확히300/600/900ms에서는 나머지가0이 된다.
			const f32_t fWithinPumpMs = std::fmod(fClampedAgeMs, FULL_BARREL_CANNON_PUMP_MS);
			fChargeProgress = std::clamp(fWithinPumpMs / FULL_BARREL_CANNON_PUMP_MS, 0.f, 1.f);
			bCharging = true;
		}
		// 17240은 단계2에서만 게이지를 켠다. 단계1과3에서는 기본 false가 유지된다.
	}
	else if (
		3u == pSkill->ComboStages.size() &&
		pSkill->ComboStages[0].iComboAdvanceMs < pSkill->ComboStages[0].iActionDurationMs)
	{
		if (BRANCHING_HOLD_LOOP_STAGE == player.iComboStage)
		{
			f32_t fStageAgeSeconds = 0.f;
			CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				player.iServerTick,
				player.iActionStartTick,
				SERVER_TICK_HZ,
				fStageAgeSeconds);

			const f32_t fLoopMs =
				static_cast<f32_t>(pSkill->ComboStages[BRANCHING_HOLD_LOOP_STAGE - 1u].iActionDurationMs);

			if (fLoopMs > 0.f)
			{
				fChargeProgress = std::clamp(fStageAgeSeconds * 1000.f / fLoopMs, 0.f, 1.f);
				bCharging = true;
			}
		}
	}
	else
	{
		// 추적이 비었거나 skill ID가 바뀌거나 단계 번호가 감소했으면 새 일반 HOLD로 본다. action 시작 tick만 바뀐 같은 단계는 이 조건에 포함하지 않는다.
		const bool_t bFreshCharge = LostArk::Shared::INVALID_SKILL_ID == m_iChargeGaugeTrackedSkillId ||
									m_iChargeGaugeTrackedSkillId != pSkill->iSkillId ||
									player.iComboStage < m_iChargeGaugeTrackedComboStage;

		if (bFreshCharge)
		{
			m_iChargeGaugeTrackedSkillId = pSkill->iSkillId;
			m_iChargeGaugeTrackedComboStage = player.iComboStage;
			m_iChargeGaugeStageStartTick = player.iActionStartTick;
			m_fChargeGaugeElapsedBeforeCurrentStageMs = 0.f;
			m_bChargeGaugeCancelled = false;
		}
		else if (player.iComboStage != m_iChargeGaugeTrackedComboStage)
		{
			// 관측된 이전·새 단계의 시작 tick 차이를 초로 구한 뒤 ms로 변환한다. timeline 함수 실패는 출력0이며 이 호출부는 bool 반환을 따로 검사하지 않는다.
			f32_t fEndedStageSeconds = 0.f;
			CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				player.iActionStartTick,
				m_iChargeGaugeStageStartTick,
				SERVER_TICK_HZ,
				fEndedStageSeconds);

			const f32_t fEndedStageRealMs = fEndedStageSeconds * 1000.f;
			const size_t iEndedStageIndex = static_cast<size_t>(m_iChargeGaugeTrackedComboStage) - 1u;
			const f32_t fEndedStageAuthoredMs =
				static_cast<f32_t>(pSkill->ComboStages[iEndedStageIndex].iActionDurationMs);
			constexpr f32_t TRUNCATION_TOLERANCE_MS = 50.f;
			const bool_t bStageWasSkipped = player.iComboStage > m_iChargeGaugeTrackedComboStage + 1u;
			const bool_t bStageWasCutShort = fEndedStageRealMs < fEndedStageAuthoredMs - TRUNCATION_TOLERANCE_MS;

			if (bStageWasSkipped || bStageWasCutShort)
			{
				m_bChargeGaugeCancelled = true;
			}

			m_fChargeGaugeElapsedBeforeCurrentStageMs += fEndedStageRealMs;
			m_iChargeGaugeTrackedComboStage = player.iComboStage;
			m_iChargeGaugeStageStartTick = player.iActionStartTick;
		}

		if (!m_bChargeGaugeCancelled)
		{
			// 첫 양수 hitTimeMs가 있는 단계까지의 저작 시간을 목표로 계산한다. 그런 단계가 없으면 마지막 단계의 전체 지속 시간까지를 목표로 삼는다.
			size_t iHitStageIndex = pSkill->ComboStages.size() - 1;

			for (size_t i = 0; i < pSkill->ComboStages.size(); ++i)
			{
				if (0u != pSkill->ComboStages[i].iHitTimeMs)
				{
					iHitStageIndex = i;
					break;
				}
			}

			f32_t fTargetMs = 0.f;

			for (size_t i = 0; i < iHitStageIndex; ++i)
			{
				fTargetMs += static_cast<f32_t>(pSkill->ComboStages[i].iActionDurationMs);
			}

			fTargetMs += (0u != pSkill->ComboStages[iHitStageIndex].iHitTimeMs)
							 ? static_cast<f32_t>(pSkill->ComboStages[iHitStageIndex].iHitTimeMs)
							 : static_cast<f32_t>(pSkill->ComboStages[iHitStageIndex].iActionDurationMs);

			f32_t fStageAgeSeconds = 0.f;
			CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
				player.iServerTick,
				player.iActionStartTick,
				SERVER_TICK_HZ,
				fStageAgeSeconds);

			const f32_t fStageAgeMs = fStageAgeSeconds * 1000.f;

			if (fTargetMs > 0.f)
			{
				fChargeProgress =
					std::clamp((m_fChargeGaugeElapsedBeforeCurrentStageMs + fStageAgeMs) / fTargetMs, 0.f, 1.f);
				bCharging = true;
			}
		}
	}

	// 판단 3. 배경과 track은 충전 상태에 맞춰 켜고 채움 슬롯은 진행률이 양수일 때만 켠다. 실제 채움 비율만 바꾸며 슬롯의 저작 rect는 유지한다.
	m_pHUDRuntimeView->Set_SlotVisible("ChargeGauge_Bg", bCharging);
	m_pHUDRuntimeView->Set_SlotVisible("ChargeGauge_Track", bCharging);

	const bool_t bShowFill = bCharging && fChargeProgress > 0.f;

	m_pHUDRuntimeView->Set_SlotVisible("ChargeGauge_Fill", bShowFill);

	if (bShowFill)
	{
		m_pHUDRuntimeView->Set_SlotFillRatio("ChargeGauge_Fill", fChargeProgress);
	}
}

// 창술사 HUD의 세 구간 채움과 점화→반복 효과를 갱신한다.
// 점화 시작 시각과 직전 full 상태는 presenter가 보관하며 Server identity 수치에는 쓰지 않는다.
void CCombatHUDPresenter::Update_LanceMasterIdentityGauge()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.LanceMasterIdentityGauge.Update");
	// 최대 identity를 세 구간으로 나눈 뒤 앞 구간부터 0~100 값으로 채운다.
	// 이 함수는 복제된 수치를 표시용 구간 값으로 바꾸며 identity를 소비하거나 증가시키지 않는다.
	// 판단 1. 유효하지 않은 snapshot·최대치·view이면 기존 표시를 건드리지 않고 반환한다.
	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();

	if (!player.isValid || 0u == player.iMaximumIdentity || nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	constexpr f32_t SEGMENT_MAX = 100.f;
	const f32_t fSegmentScale = player.iMaximumIdentity / (SEGMENT_MAX * 3.f);
	f32_t fRemaining = static_cast<f32_t>(player.iCurrentIdentity) / fSegmentScale;
	f32_t fSegmentValue[3];

	for (int32_t i = 0; i < 3; ++i)
	{
		fSegmentValue[i] = (std::min)(SEGMENT_MAX, (std::max)(0.f, fRemaining));
		fRemaining -= SEGMENT_MAX;
	}

	// 채움 모양은 Gauge0/1/2Fill.json의 정수 이름 keyframe으로 표현한다.
	// 각 구간 값을 0~99의 frame 이름으로 제한하므로 100%도 마지막 99번 frame을 사용한다.
	for (int32_t i = 0; i < 3; ++i)
	{
		const int32_t iFillFrame = std::clamp(static_cast<int32_t>(fSegmentValue[i]), 0, 99);

		m_pHUDRuntimeView->Play_KeyframeAnimation(
			string("Lance_Id_GaugeFill") + std::to_string(i),
			std::to_string(iFillFrame));

		// 구간이 가득 찬 순간 점화 animation을 한 번 시작하고 고정 대기 0.9/0.8/0.9초 뒤 반복 animation으로 바꾼다.
		// 아래 상수는 40으로 나누지만 실제 Burn/BurnLoop JSON은 24fps다. 문서의 animation 완료 통지를 기다리는 전환은 아니다.
		constexpr f32_t BURN_IGNITE_SECONDS[3] = {36.f / 40.f, 32.f / 40.f, 36.f / 40.f};
		const bool_t bIsFull = fSegmentValue[i] >= SEGMENT_MAX;

		if (bIsFull && !m_bLanceGaugeSegmentWasFull[i])
		{
			m_pHUDRuntimeView->Play_KeyframeAnimation(string("Lance_Id_GaugeBurn") + std::to_string(i), "burn");
			m_dLanceGaugeIgniteStartSeconds[i] = Product_Now_Seconds();
			m_bLanceGaugeLoopStarted[i] = false;
		}

		m_bLanceGaugeSegmentWasFull[i] = bIsFull;

		const bool_t bIgniteDone =
			bIsFull && m_dLanceGaugeIgniteStartSeconds[i] >= 0.0 &&
			(Product_Now_Seconds() - m_dLanceGaugeIgniteStartSeconds[i]) >= BURN_IGNITE_SECONDS[i];

		if (bIgniteDone && !m_bLanceGaugeLoopStarted[i])
		{
			m_pHUDRuntimeView->Play_KeyframeAnimation(string("Lance_Id_GaugeBurnLoop") + std::to_string(i), "burn");
			m_bLanceGaugeLoopStarted[i] = true;
		}

		// 점화와 반복 불꽃 중 현재 단계에 맞는 것만 켠다. 구간이 가득 차 있지 않으면 두 효과를 모두 숨긴다.
		m_pHUDRuntimeView->Set_SlotVisible(string("Lance_Id_GaugeBurn") + std::to_string(i), bIsFull && !bIgniteDone);
		m_pHUDRuntimeView->Set_SlotVisible(
			string("Lance_Id_GaugeBurnLoop") + std::to_string(i),
			bIsFull && bIgniteDone);
	}
}

// 가디언 나이트의 stance 이미지·identity 구슬·Ember socket을 복제 상태에 맞춘다.
// 이 함수는 표시 rect·UV·animation만 바꾸며 자원의 잠금 해제·소모·stance 변경 요청은 하지 않는다.
void CCombatHUDPresenter::Update_GuardianKnightIdentity()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.GuardianKnightIdentity.Update");
	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();

	// 판단 1. Set_SlotVisible 호출에 필요한 player의 조건을 먼저 확인한다. !player.isValid || nullptr ==
	// m_pHUDRuntimeView인 경우에는 이 호출을 끝낸다.
	if (!player.isValid || nullptr == m_pHUDRuntimeView)
	{
		return;
	}

	// Ember socket 막대가 같은 영역을 사용하므로 기본 마나 배경·테두리·채움을 함께 숨긴다.
	m_pHUDRuntimeView->Set_SlotVisible("ManaBar_BG", false);
	m_pHUDRuntimeView->Set_SlotVisible("ManaBar", false);
	m_pHUDRuntimeView->Set_SlotVisible("ManaBar_Fill", false);

	const bool_t bDragon = LostArk::Shared::PLAYER_STANCE_ID::GUARDIANKNIGHT_DRAGON == player.eStance;

	// 구슬은 아래에서 위로 차오르도록 채움 rect와 UV 창을 같은 비율로 잘라 표시한다.
	// 텍스처 전체를 작은 rect에 눌러 넣지 않도록 UV의 시작점과 높이도 함께 바꾸며 인간·용 stance별 이미지를 고른다.
	const f32_t fIdentityRatio =
		0u != player.iMaximumIdentity
			? std::clamp(
				  static_cast<f32_t>(player.iCurrentIdentity) / static_cast<f32_t>(player.iMaximumIdentity),
				  0.f,
				  1.f)
			: 0.f;

	m_pHUDRuntimeView->Set_SlotTexture(
		"GK_Id_OrbFill",
		bDragon ? "UI/HUD/GuardianKnight/Orb_Fill_Dragon.png" : "UI/HUD/GuardianKnight/Orb_Fill_Human.png");
	m_pHUDRuntimeView->Set_SlotVisible("GK_Id_OrbFill", fIdentityRatio > 0.f);

	// 움직이지 않는 빈 구슬의 rect를 매번 기준으로 읽는다. 이미 줄인 채움 rect를 다시 기준으로 삼으면 크기가 누적해서 줄어든다.
	f32_t fOrbX = 0.f, fOrbY = 0.f, fOrbWidth = 0.f, fOrbHeight = 0.f;

	if (fIdentityRatio > 0.f && m_pHUDRuntimeView->Get_SlotRect("GK_Id_OrbEmpty", fOrbX, fOrbY, fOrbWidth, fOrbHeight))
	{
		const f32_t fFillHeight = fOrbHeight * fIdentityRatio;

		m_pHUDRuntimeView
			->Set_SlotRect("GK_Id_OrbFill", fOrbX, fOrbY + fOrbHeight - fFillHeight, fOrbWidth, fFillHeight);
		m_pHUDRuntimeView->Set_SlotUVWindow("GK_Id_OrbFill", 0.f, 1.f - fIdentityRatio, 1.f, fIdentityRatio);

		// 채움 위쪽 경계에 표시선을 배치한다. 빈 상태·가득 찬 상태에서 숨기는 판정은 아래에서 별도로 수행한다.
		f32_t fMarkX = 0.f, fMarkY = 0.f, fMarkWidth = 0.f, fMarkHeight = 0.f;

		if (m_pHUDRuntimeView->Get_SlotRect("GK_Id_OrbMark", fMarkX, fMarkY, fMarkWidth, fMarkHeight))
		{
			// 표시선의 중심을 수면 높이에 맞추되 구슬 위·아래 경계 안으로 제한한다.
			const f32_t fLevelY = fOrbY + fOrbHeight - fFillHeight - fMarkHeight * 0.5f;

			m_pHUDRuntimeView->Set_SlotPosition(
				"GK_Id_OrbMark",
				fOrbX + fOrbWidth * 0.5f - fMarkWidth * 0.5f,
				std::clamp(fLevelY, fOrbY, fOrbY + fOrbHeight - fMarkHeight));
		}
	}

	// 표시선은 채움 비율의 양 끝에서 숨긴다. 0과 1의 완전 일치 대신 0.001 여유를 두므로 아주 작거나 거의 가득 찬 구간도 숨겨진다.
	constexpr f32_t MARK_END_EPSILON = 0.001f;

	m_pHUDRuntimeView->Set_SlotVisible(
		"GK_Id_OrbMark",
		fIdentityRatio > MARK_END_EPSILON && fIdentityRatio < 1.f - MARK_END_EPSILON);

	// Z 글자는 별도 텍스트 단계가 그린다. 여기서는 글자 뒤 배경 슬롯만 켠다.
	m_pHUDRuntimeView->Set_SlotVisible("GK_Id_SkillKeyBg", true);

	// 여덟 점은 현재 상수 배열대로 표시하며 복제된 스킬 종류로 다시 계산하지 않는다.
	// 위쪽 네 칸은 숨기고 아래쪽 첫째·둘째·넷째 점을 켜는 현재 표시 설정을 두 stance에서 공통 사용한다.
	constexpr bool_t AWAKENING_SLOT_DOTS[8] = {false, false, false, false, true, true, false, true};

	m_pHUDRuntimeView->Set_SlotVisible("GK_Id_StatusPlate", true);

	for (int32_t i = 0; i < 8; ++i)
	{
		m_pHUDRuntimeView->Set_SlotVisible(string("GK_Id_StatusDot") + std::to_string(i), AWAKENING_SLOT_DOTS[i]);
	}

	// 최대 socket에서 잠긴 수를 뺀 값을 0~10으로 제한해 열린 칸 수를 구한다.
	// 복제된 Ember 구슬 수 중 열린 칸에 들어가는 만큼 채우고 나머지는 빈 칸 또는 잠금 상태로 표시한다.
	constexpr int32_t SOCKET_COUNT = 10;
	const int32_t iUnlockedSockets = std::clamp(
		static_cast<int32_t>(player.iEmberMaximumSockets) - static_cast<int32_t>(player.iEmberLockedSockets),
		0,
		SOCKET_COUNT);
	const int32_t iFilledSockets = (std::min)(static_cast<int32_t>(player.iEmberOrbs), iUnlockedSockets);
	const bool_t bHasEmberPool = 0u != player.iEmberMaximumSockets;

	m_pHUDRuntimeView->Set_SlotVisible("GK_Embereth_Frame", bHasEmberPool);

	for (int32_t i = 0; i < SOCKET_COUNT; ++i)
	{
		const string strIndex = std::to_string(i);

		m_pHUDRuntimeView->Set_SlotVisible("GK_Embereth_Socket" + strIndex, bHasEmberPool);

		const string strStateSlot = "GK_Embereth_State" + strIndex;

		m_pHUDRuntimeView->Set_SlotVisible(strStateSlot, bHasEmberPool);

		if (!bHasEmberPool)
		{
			m_EmberSocketStates[i].clear();
			continue;
		}

		// 이전 표시 상태와 달라진 socket만 lock/show/hide keyframe을 시작한다.
		// 같은 상태의 animation을 매 프레임 처음부터 재생하지 않도록 마지막 요청한 상태를 Client에 보관한다.
		const string strState = i >= iUnlockedSockets ? "lock" : (i < iFilledSockets ? "show" : "hide");

		if (m_EmberSocketStates[i] != strState)
		{
			m_pHUDRuntimeView->Play_KeyframeAnimation(strStateSlot, strState);
			m_EmberSocketStates[i] = strState;
		}
	}
}

void CCombatHUDPresenter::Update_SkillIcons()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.SkillIcons.Update");
	/* Skill_Q부터 Skill_F까지의 아이콘은 현재 직업·자세의 스킬 내용이 결정한다. 입력 처리와
	같은 CPlayerSkillCatalog::Find_BySlot을 사용해 PlayerSkills.json과 HUD에 서로 다른 슬롯
	대응표를 두지 않는다. HUD_Layout.json은 공용 슬롯의 위치·크기를 맡고, 이 함수는
	Update_CombatHUD의 표시 경로에서 현재 슬롯에 맞는 텍스처를 선택한다. */
	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();

	constexpr const char* INPUT_SLOTS[] = {"Q", "W", "E", "R", "A", "S", "D", "F", "T", "V"};

	for (const char* pInputSlot : INPUT_SLOTS)
	{
		/* 기본 슬롯은 배경을, Skill_<X>_Icon은 현재 스킬 이미지를, Skill_<X>_Frame은 테두리를
		그린다. 아이콘을 바꿔도 배경과 테두리의 별도 슬롯 배치·표시 순서를 유지한다. */
		const char* pIconPath = nullptr;
		bool_t bUsableInStance = true;

		if (const PLAYER_SKILL_DEFINITION* pSkill =
				CPlayerSkillCatalog::Find_BySlot(player.eCharacterClass, pInputSlot, player.eStance))
		{
			pIconPath = Find_HudSkillIcon(pSkill->iSkillId);
		}
		else if (
			LostArk::Shared::CHARACTER_CLASS_ID::GUARDIANKNIGHT == player.eCharacterClass &&
			0 == std::strcmp(pInputSlot, "T"))
		{
			/* 가디언나이트 T는 용 자세에서 사용하는 스킬이다. 인간 자세의 조회가 비어 있을 때에도
			용 자세의 아이콘을 찾아 어둡게 표시한다. 이 보완은 해당 직업·슬롯에만 적용한다. */
			for (const PLAYER_SKILL_DEFINITION& Skill : CPlayerSkillCatalog::Get_Skills())
			{
				if (Skill.eCharacterClass != player.eCharacterClass || Skill.strInputSlot != pInputSlot ||
					LostArk::Shared::PLAYER_STANCE_ID::NONE == Skill.eRequiredStance)
				{
					continue;
				}

				pIconPath = Find_HudSkillIcon(Skill.iSkillId);

				if (nullptr != pIconPath)
				{
					bUsableInStance = false;
					break;
				}
			}
		}

		const string strIconSlot = string("Skill_") + pInputSlot + "_Icon";

		// 판단 1. nullptr != pIconPath에 따라 실행 대상이 갈린다. 이 조건이면 Set_SlotTexture 호출로 진행하고 반대쪽은 Set_SlotVisible
		// 호출을 수행한다.
		if (nullptr != pIconPath)
		{
			m_pHUDRuntimeView->Set_SlotTexture(strIconSlot, pIconPath);
			/* 비활성 아이콘을 별도 파일로 바꾸지 않고 같은 텍스처의 RGB에 0.3을 곱한다.
			알파는 1로 유지하므로 투명도를 낮추는 것과 구분된다. */
			m_pHUDRuntimeView->Set_SlotTint(
				strIconSlot,
				bUsableInStance ? float4_t(1.f, 1.f, 1.f, 1.f) : float4_t(0.3f, 0.3f, 0.3f, 1.f));
			m_pHUDRuntimeView->Set_SlotVisible(strIconSlot, true);
		}
		else
		{
			m_pHUDRuntimeView->Set_SlotVisible(strIconSlot, false);
		}
	}
}

// 일반 스킬 칸의 침묵·남은 쿨다운 마스크를 갱신한다. player와 HUD view의 유효성은 호출한 Update_CombatHUD의 진입 검사를 따른다.
void CCombatHUDPresenter::Update_SkillCooldowns()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.SkillCooldowns.Update");
	// Update_CombatHUD의 표시 경로에서 호출한다. Server tick 차이를 초로 바꾸는 이 표시 계산은 초당 30 tick을 사용한다.
	constexpr f32_t SERVER_TICK_HZ = 30.f;
	constexpr const char* INPUT_SLOTS[] = {"Q", "W", "E", "R", "A", "S", "D", "F", "T", "V"};

	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();
	const float4_t vCooldownTint = float4_t(0.f, 0.f, 0.f, 150.f / 255.f);
	const float4_t vSilenceTint = float4_t(0.85f, 0.f, 0.f, 150.f / 255.f);
	const bool_t bSilenced = Is_ServerDeadlinePending(player.iServerTick, player.iSilenceEndTick);

	// 판단 1. Q~F·T·V의 기존 overlay를 먼저 초기화한다. 침묵 중에는 현재 player.Skills에 있는 칸만 빨간 전체 마스크로 덮고 아래 일반 쿨다운 계산은 건너뛴다.
	// 침묵이 아니면 남은 시간 비율을 arc mask로 표시하며 아이콘과 Server 쿨다운 값은 바꾸지 않는다. 초 단위 글자는 RenderSkillCooldownText가 따로 그린다.
	for (const char* pInputSlot : INPUT_SLOTS)
	{
		const string strOverlaySlot = string("Skill_") + pInputSlot + "_Cooldown";
		const bool_t bActiveSlot = std::any_of(
			player.Skills.begin(),
			player.Skills.end(),
			[pInputSlot](const HUD_SKILL_STATE& Skill)
			{
				return Skill.strInputSlot == pInputSlot;
			});

		m_pHUDRuntimeView->Set_SlotTint(strOverlaySlot, bSilenced ? vSilenceTint : vCooldownTint);
		m_pHUDRuntimeView->Set_SlotArcRatio(strOverlaySlot, bSilenced && bActiveSlot ? 1.f : 0.f);
		m_pHUDRuntimeView->Set_SlotVisible(strOverlaySlot, bSilenced && bActiveSlot);
	}

	if (bSilenced)
	{
		return;
	}

	for (const HUD_SKILL_STATE& Skill : player.Skills)
	{
		if (Skill.strInputSlot.empty() || Skill.Is_Ready(player.iServerTick))
		{
			continue;
		}

		// Z/X는 일반 arc overlay를 사용하지 않는다. 워로드의 아이콘 상태 전환과 도화가의 전용 keyframe 표현은 Update_CombatHUD가 처리한다.
		if ("Z" == Skill.strInputSlot || "X" == Skill.strInputSlot)
		{
			continue;
		}

		// 종료 tick이 현재보다 큰 경우만 차이를 사용한다. 총 지속 tick이 없으면 남은 시간을 전체 시간으로 삼아 마스크를 가득 채운다.
		const uint32_t remainingTicks =
			Skill.iCooldownEndTick > player.iServerTick ? Skill.iCooldownEndTick - player.iServerTick : 0u;

		if (0u == remainingTicks)
		{
			continue;
		}

		const f32_t fRemainingSeconds = static_cast<f32_t>(remainingTicks) / SERVER_TICK_HZ;
		const f32_t fTotalSeconds = Skill.iCooldownDurationTicks > 0u
										? static_cast<f32_t>(Skill.iCooldownDurationTicks) / SERVER_TICK_HZ
										: fRemainingSeconds;
		const f32_t fFraction =
			fTotalSeconds > 0.f ? (std::min)(1.f, (std::max)(0.f, fRemainingSeconds / fTotalSeconds)) : 0.f;

		const string strOverlaySlot = "Skill_" + Skill.strInputSlot + "_Cooldown";

		m_pHUDRuntimeView->Set_SlotArcRatio(strOverlaySlot, fFraction);
		m_pHUDRuntimeView->Set_SlotVisible(strOverlaySlot, true);
	}
}

void CCombatHUDPresenter::Update_QuickSlotFlash()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.QuickSlotFlash.Update");
	/* Update_CombatHUD의 표시 경로에서 퀵슬롯 사용 효과만 갱신한다. 아이콘과 쿨다운은
	함께 호출되는 Update_SkillIcons/Update_SkillCooldowns가 맡으므로 여기서 다시 갱신하지 않는다. */
	const HUD_PLAYER_STATE& player = Get_CombatHUDPlayer();

	constexpr const char* INPUT_SLOTS[] = {"Q", "W", "E", "R", "A", "S", "D", "F", "T", "V"};

	uint32_t iSlotIndex = 0;

	// 판단 1. INPUT_SLOTS에는 개별 적용 대상이 들어 있다. Set_SlotVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const char* pInputSlot : INPUT_SLOTS)
	{
		bool_t bIsReady = true;

		for (const HUD_SKILL_STATE& Skill : player.Skills)
		{
			if (Skill.strInputSlot == pInputSlot)
			{
				bIsReady = Skill.Is_Ready(player.iServerTick);
				break;
			}
		}

		/* 이전 프레임에는 준비됐고 지금은 준비되지 않은 전이를 사용 직후 신호로 삼는다.
		원시 종료 tick 대신 플레이어의 현재 Server tick으로 계산한 Is_Ready 결과를 비교한다. */
		if (!m_bHudSubjectChanged && m_bPreviousQuickSlotReady[iSlotIndex] && !bIsReady)
		{
			m_bHudQuickSlotFlashActive[iSlotIndex] = true;
			m_pHUDRuntimeView->Play_KeyframeAnimation(string("Skill_") + pInputSlot + "_Flash", "flash");
		}

		m_pHUDRuntimeView->Set_SlotVisible(
			string("Skill_") + pInputSlot + "_Flash",
			m_bHudQuickSlotFlashActive[iSlotIndex]);
		m_bPreviousQuickSlotReady[iSlotIndex] = bIsReady;
		++iSlotIndex;
	}
}

NS_END
