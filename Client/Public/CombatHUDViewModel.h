#pragma once

#include "Client_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Engine)
class CGameObject;
NS_END

NS_BEGIN(Client)
/* Complete Server health projection. The weak actor is presentation-only and lets
	the head bar follow the interpolated model without retaining a despawned entity. */
// ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot에서 지역 선언에 쓰고, WorldHealthBarView.cpp의 HealthBarHidden에서 매개변수로 받는다.
struct HUD_WORLD_HEALTH_BAR_STATE
{
	LostArk::Shared::NET_ENTITY_ID iNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;

	bool isPlayer = false;
	bool isLocal = false;
	bool isEnemyPlayer = false;

	string strArchetypeId;

	uint64_t iCurrentHp = 0;
	uint64_t iMaximumHp = 0;
	uint32_t iShield = 0;

	weak_ptr<Engine::CGameObject> pPresentation;
};

// CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ClassSlots에서 지역 선언에 쓰고, CombatHUDViewModel.cpp의 CCombatHUDViewModel::Build_PlayerSkills에서 매개변수로 받는다.
struct HUD_SKILL_STATE
{
	// 대표 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_ClassSlots (serverTick에 player.iServerTick 전달)
	// iCooldownEndTick 값이 serverTick 이하인지 확인한다.
	bool Is_Ready(uint32_t serverTick) const
	{
		return iCooldownEndTick <= serverTick;
	}
	LostArk::Shared::SKILL_ID iSkillId = LostArk::Shared::INVALID_SKILL_ID;
	string strInputSlot;
	string strDisplayName;
	string strActionId;
	uint32_t iCooldownDurationTicks = 0;
	uint32_t iCooldownEndTick = 0;
	uint32_t iDamage = 0;
};

// Level_Bern.cpp의 CLevel_Bern::Update_ShipCamera에서 지역 선언에 쓰고, SongCastGaugeView.cpp의 CSongCastGaugeView::Update에서 매개변수로 받는다.
struct HUD_PLAYER_STATE
{
	bool isValid = false;
	bool isPreview = false;
	CHARACTER_CLASS_ID eCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	uint32_t iServerTick = 0;
	uint32_t iCurrentHp = 0;
	uint32_t iMaximumHp = 0;
	/* Absorbs damage before HP moves; drawn as its own track over the health
		bar and printed as "(+n)" after the HP readout. */
	uint32_t iShield = 0;
	uint8_t iActiveBuffCount = 0;
	LostArk::Shared::ACTIVE_BUFF ActiveBuffs[LostArk::Shared::MAX_ACTIVE_BUFFS]{};
	uint32_t iCurrentResource = 0;
	uint32_t iMaximumResource = 0;
	/* Class identity gauge. A maximum of 0 means the class has none and the
		HUD draws nothing for it. */
	uint32_t iCurrentIdentity = 0;
	uint32_t iMaximumIdentity = 0;
	/* Guardian Knight ember pool; a maximum of 0 means the class has none. */
	uint32_t iEmberOrbs = 0;
	uint32_t iEmberLockedSockets = 0;
	uint32_t iEmberMaximumSockets = 0;
	/* KoukuSaydon madness gauge and the avatar form the Server replicates
		for it. A maximum of 0 means no Saydon encounter owns the gauge. */
	uint32_t iCurrentMadness = 0;
	uint32_t iMaximumMadness = 0;
	LostArk::Shared::PLAYER_MADNESS_FORM eMadnessForm = LostArk::Shared::PLAYER_MADNESS_FORM::NORMAL;
	// The vehicle the Server has this player riding; 0 on foot.
	uint32_t iVehicleId = 0u;
	// Maharaka Waterpang: the Server armed this body with the water gun, so Q/W/E/R shoot it.
	bool isWaterpangArmed = false;
	// Replicated effective move speed (m/s) and whether a move goal is pending; the ship HUD's knots line reads them.
	float fMoveSpeed = 0.f;
	bool hasMoveGoal = false;
	LostArk::Shared::VEHICLE_FLIGHT_PHASE eVehicleFlightPhase = LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED;
	// The honor title the Server has this player wearing; 0 = none.
	uint32_t iHonorTitleId = 0u;
	LostArk::Shared::KOUKU_HUD_MODE eKoukuHudMode = LostArk::Shared::KOUKU_HUD_MODE::NONE;
	uint8_t iMarioStage = 0u;
	uint32_t iKoukuMinigameEndTick = 0u;
	uint8_t iMarioLayoutVariant = 0u;
	// Server-popped layout slots and released colours; zero outside Mario.
	uint16_t iMarioPoppedBallMask = 0u;
	uint8_t iMarioCurseReleasedMask = 0u;
	// This entrant's objective, distinct from the marker on another player.
	uint8_t iMarioRequiredColor = 0u;
	uint8_t iMarioMatchingBallCount = 0u;
	bool isCombatReady = true;
	/* Pattern status is replicated by the Server. Bind affects locomotion/action
		state while silence is projected through the existing quick-slot cooldown
		mask; neither state is authored or inferred by the HUD. */
	bool isPatternBound = false;
	uint32_t iPatternBindEndTick = 0;
	uint32_t iSilenceEndTick = 0;
	uint32_t iSilenceDurationTicks = 0;
	/* Fear debuff end tick (0 = none); the buff bar shows it with its remaining time. */
	uint32_t iFearEndTick = 0;
	LostArk::Shared::PLAYER_ACTION_STATE eAction = LostArk::Shared::PLAYER_ACTION_STATE::NONE;
	LostArk::Shared::SKILL_ID iCurrentSkillId = LostArk::Shared::INVALID_SKILL_ID;
	LostArk::Shared::PLAYER_STANCE_ID eStance = LostArk::Shared::PLAYER_STANCE_ID::NONE;
	/* 0 outside a staged action, 1-based stage index while one runs -- combo
		stages, and start/loop/end for a HOLD skill. The Server owns it; the UI
		must not count stages itself. Paired with iActionStartTick (a changed
		start tick is how the client learns the current stage began) so a HOLD
		skill's charge gauge can derive real per-stage elapsed time via
		CActionPresentationTimeline::Try_ResolveActionAgeSeconds, the same way
		combo animation timing already does. */
	uint8_t iComboStage = 0;
	uint32_t iActionStartTick = 0;
	vector<HUD_SKILL_STATE> Skills;
	/* The raw replicated cooldown list. Skills above covers the class quick slots;
		the mounted HUD looks the ridden vehicle's SPACE/Q/W/E skill ids up here. */
	LostArk::Shared::COOLDOWN_MODE eCooldownMode = LostArk::Shared::COOLDOWN_MODE::DEBUG_THREE_SECONDS;
	vector<LostArk::Shared::SKILL_COOLDOWN_SNAPSHOT> Cooldowns;
};

// BalanceTool.cpp의 CBalanceTool::RenderBossEditor에서 지역 선언에 쓰고, ValtanBossTool.cpp의 CValtanBossTool::Render_LogicPatternInspector에서 매개변수로 받는다.
struct HUD_BOSS_STATE
{
	bool isValid = false;
	// Exact replicated entity whose presentation anchors the mechanic gauge.
	LostArk::Shared::NET_ENTITY_ID iNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	string strArchetypeId;
	string strDisplayName;
	uint64_t iCurrentHp = 0;
	uint64_t iMaximumHp = 0;
	uint32_t iMaximumHealthBars = 0;
	/* Debuffs a player skill marked this boss with, drawn in the HUD's own
		debuff row. */
	uint8_t iActiveBuffCount = 0;
	LostArk::Shared::ACTIVE_BUFF ActiveBuffs[LostArk::Shared::MAX_ACTIVE_BUFFS]{};
	uint8_t iPhase = 1;
	uint32_t iBossCombatStateRevision = 0;
	uint32_t iAlivePartMask = 0;
	uint16_t iBossCombatFlags = 0;
	uint32_t iCurrentStagger = 0;
	uint32_t iMaximumStagger = 0;
	uint32_t iCurrentShield = 0;
	uint32_t iMaximumShield = 0;
	uint32_t iResponseProgress = 0;
	uint32_t iResponseThreshold = 0;
	LostArk::Shared::BOSS_MECHANIC_GAUGE_KIND eMechanicGaugeKind = LostArk::Shared::BOSS_MECHANIC_GAUGE_KIND::NONE;
	uint64_t iCurrentMechanicGauge = 0;
	uint64_t iMaximumMechanicGauge = 0;
	/* Replicated ground position of the boss entity, for gauges drawn at the boss
		in world space (CBossImmuneGaugeView). False for the Debug boss preview, which
		has no entity. */
	bool hasPosition = false;
	float fPositionX = 0.f;
	float fPositionY = 0.f;
	float fPositionZ = 0.f;
	uint32_t iServerTick = 0;
	LostArk::Shared::WORLD_ENTITY_ACTION eAction = LostArk::Shared::WORLD_ENTITY_ACTION::IDLE;
	string strActionId;
	string strPatternId;
	uint32_t iPatternSequence = 0;
	uint32_t iPatternStageIndex = 0;
	uint32_t iActionStartTick = 0;
	LostArk::Shared::GameplayDataRevision PinnedDefinitionRevision{};
};

// BalanceTool.cpp의 CBalanceTool::RenderLiveVerification에서 지역 선언에 쓰는 형식이다.
struct HUD_DAMAGE_EVENT
{
	uint32_t iServerTick = 0;
	LostArk::Shared::DAMAGE_EVENT Event;
};

/* Combat analyzer read model (CCombatAnalysisFrameView, later the MVP award): the local
	player's own hits totalled from DAMAGE_EVENT.iSourcePlayerId from the first hit after
	entering the level until the level is left (Reset_RuntimeState) -- one raid, one total; a
	quiet pattern phase does not reset anything. Elapsed time is Server ticks from that first
	hit, so DPS is Server truth / wall clock, not a Client estimate. */
// CombatAnalysisFrameView.cpp의 CCombatAnalysisFrameView::Update에서 지역 선언에 쓰는 형식이다.
struct HUD_COMBAT_ANALYSIS
{
	/* Ticks since the first own hit; >= 1 while active. */
	// 호출 위치 · CombatAnalysisFrameView.cpp의 CCombatAnalysisFrameView::Render_Text (반환값을 iElapsedTicks에 저장)
	// 활성이고 시작 틱에 도달한 경우 시작 프레임을 포함해 경과 틱 수를 반환한다.
	uint32_t Get_ElapsedTicks(uint32_t iServerTick) const
	{
		// 판단 1. 시작 전이면 0이다.
		if (!isActive || iServerTick < iStartTick)
		{
			return 0u;
		}
		return iServerTick - iStartTick + 1u;
	}
	bool isActive = false;
	uint32_t iStartTick = 0;
	uint32_t iLastHitTick = 0;
	uint64_t iTotalDamage = 0;
	uint64_t iTotalStagger = 0;
	uint32_t iCounterSuccesses = 0;
};

/* One raid Esther strike -> one full-screen cutin movie. iGeneration bumps
	per request so the presentation consumer replays even the same archetype. */
// EstherCutinPresentationService.cpp의 CEstherCutinPresentationService::Update에서 지역 선언에 쓰는 형식이다.
struct HUD_ESTHER_CUTIN_REQUEST
{
	uint32_t iGeneration = 0;
	string strArchetypeId;
};

/* Reference-resolution rects for the DeadScene labels CRaidHUDPresenter::Render_DeathText() draws
	in the product text pass, after the world and ImGui submissions. The level draws the
	DeadScene panel/button images. CLevel_ValtanArena::Update_DeadScene()
	fills this from its own m_pDeadSceneView (Get_SlotRect) every frame the player is dead, so
	repositioning a slot in the HUD Layout Tool moves its text along with it instead of leaving a
	second set of text coordinates to drift out of sync. */
// RaidHUDCombatText.cpp의 CRaidHUDPresenter::Render_DeathText에서 지역 선언에 쓰고, CombatHUDViewModel.h의 CCombatHUDViewModel::Set_DeadSceneTextRects에서 매개변수로 받는다.
struct HUD_DEADSCENE_TEXT_RECTS
{
	bool isValid = false;
	bool isSpectating = false;
	float fTitleX = 0.f, fTitleY = 0.f, fTitleWidth = 0.f, fTitleHeight = 0.f;
	float fReviveTextX = 0.f, fReviveTextY = 0.f, fReviveTextWidth = 0.f, fReviveTextHeight = 0.f;
	float fSpectateX = 0.f, fSpectateY = 0.f, fSpectateWidth = 0.f, fSpectateHeight = 0.f;
	/* DeadScene_ReviveMessageMarker -- a free-standing message box positioned above the
		revive button, independent of the "부활" label drawn on the button itself (fReviveText*
		above). The raid HUD draws the resurrection question in this rect while the player is dead
		and has not entered spectator mode. */
	float fMessageX = 0.f, fMessageY = 0.f, fMessageWidth = 0.f, fMessageHeight = 0.f;
};

/* Reference-resolution rect for the Raid Clear headline CRaidHUDPresenter::Render_RaidClearText() draws
	in the same product text pass as HUD_DEADSCENE_TEXT_RECTS above.
	CLevel_ValtanArena::Update_RaidClear() fills this from its own m_pRaidClearView
	(Get_SlotRect("RaidClear_TitleTextBox")) every frame the overlay is showing. */
// Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidClear에서 지역 선언에 쓰고, CombatHUDViewModel.h의 CCombatHUDViewModel::Set_RaidClearTextRects에서 매개변수로 받는다.
struct HUD_RAIDCLEAR_TEXT_RECTS
{
	bool isValid = false;
	float fTitleX = 0.f, fTitleY = 0.f, fTitleWidth = 0.f, fTitleHeight = 0.f;
	/* RaidClear_ReturnButton's own rect + the "돌아가기" label drawn over it.
		Deliberately its OWN validity flag, not shared with isValid above: the
		button only appears AFTER the celebration overlay's reveal/hold timeline
		finishes and every fading slot has already hidden itself -- the two
		states are mutually exclusive in time, never both true at once. */
	bool isButtonValid = false;
	float fButtonX = 0.f, fButtonY = 0.f, fButtonWidth = 0.f, fButtonHeight = 0.f;
};

/* Reference-resolution rect + already-localized "OO을(를) 획득하였습니다" text
	CRaidHUDPresenter::Render_ItemAnnounceText() draws in the product text pass. The text itself (not just a rect,
	unlike RaidClear's static headline) is built once per shown item by
	CLevel_ValtanArena::Update_ItemAnnounce() from the real inventory diff and item catalog, so
	this ViewModel stays a plain read-only mirror -- it never picks an item or a particle itself. */
// Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_ItemAnnounce에서 지역 선언에 쓰고, CombatHUDViewModel.h의 CCombatHUDViewModel::Set_ItemAnnounceTextRects에서 매개변수로 받는다.
struct HUD_ITEMANNOUNCE_TEXT_RECTS
{
	bool isValid = false;
	float fTextX = 0.f, fTextY = 0.f, fTextWidth = 0.f, fTextHeight = 0.f;
	/* Kept as two separate pieces (not one combined string) so
		CRaidHUDPresenter::Render_ItemAnnounceText() can draw the item name in its own grade
		color and the "을(를) 획득하였습니다." suffix in plain white. */
	wstring strItemName;
	wstring strSuffix;
	uint32_t iNameRgb = 0xFFFFFFu;
	/* The text line's own timeline alpha and the quality row's (whole-item) alpha. */
	float fTextAlpha = 1.f;
	float fQualityAlpha = 1.f;
	/* Quality row: the "품질" label box and the right-aligned value box. */
	float fQualityLabelX = 0.f, fQualityLabelY = 0.f, fQualityLabelWidth = 0.f, fQualityLabelHeight = 0.f;
	float fQualityValueX = 0.f, fQualityValueY = 0.f, fQualityValueWidth = 0.f, fQualityValueHeight = 0.f;
	wstring strQualityValue;
	uint32_t iQualityRgb = 0xFFFFFFu;
};

/* KoukuSaydon arena HUD mode. Retail switches the quick-slot frame into an
	"interaction" layout for the clown polymorph, the Mario side-scroll, the dance
	time and the card maze: the class emblem swaps to an interaction emblem and the
	Q..F row keeps only that mode's skills. Which mode is active is Server truth
	(or the Debug preview until the Server contract exists); the HUD only draws it. */
enum class HUD_KOUKU_HUD_MODE : uint8_t
{
	NONE,
	POLYMORPH,
	MARIO,
	DANCE,
	MAZE,
};

/* Q W E R A S D F in this order -- the same order Update_SkillIcons walks. */
constexpr size_t HUD_KOUKU_SLOT_COUNT = 8;

// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Render에서 지역 선언에 쓰고, KoukuMadnessGaugeView.cpp의 CKoukuMadnessGaugeView::Update에서 매개변수로 받는다.
struct HUD_KOUKU_GIMMICK_STATE
{
	// 대표 호출 위치 · CombatHUDPresenter.cpp의 CCombatHUDPresenter::Update_KoukuHudMode
	// 현재 쿠크 HUD 모드와 슬롯 범위를 대조해 해당 스킬 슬롯을 표시할 수 있는지 검사한다.
	bool Has_VisibleSkillSlot(const size_t slot) const noexcept
	{
		// MAZE uses the W wire slot for LMB, but presents only the Q skill.
		return slot < HUD_KOUKU_SLOT_COUNT && eHudMode != HUD_KOUKU_HUD_MODE::NONE &&
			   (eHudMode != HUD_KOUKU_HUD_MODE::MAZE || slot == 0u) && ModeSkillIndexBySlot[slot] >= 0;
	}
	bool isValid = false;
	/* Madness (retail ZoneContentsGauge 3708100): 0..iMadnessMaximum, drawn under
		the local character by CKoukuMadnessGaugeView. */
	uint32_t iMadnessGauge = 0;
	uint32_t iMadnessMaximum = 100;
	HUD_KOUKU_HUD_MODE eHudMode = HUD_KOUKU_HUD_MODE::NONE;
	/* Per quick slot (Q..F): index into the active mode's skill list from
		KoukuHudModes.json, or -1 for an empty slot. The dance mode shuffles this;
		the HUD never decides the order itself. */
	int8_t ModeSkillIndexBySlot[HUD_KOUKU_SLOT_COUNT] = {-1, -1, -1, -1, -1, -1, -1, -1};
	/* Server-tick cooldowns for the mode skills sitting in each slot, same
		semantics as HUD_SKILL_STATE (end <= server tick means ready). */
	uint32_t CooldownEndTicks[HUD_KOUKU_SLOT_COUNT] = {};
	uint32_t CooldownDurationTicks[HUD_KOUKU_SLOT_COUNT] = {};
	/* Card maze: the suit this player hunts and the kills toward the
		target (0/0 with role NONE). The TELESCOPE role hunts nothing. */
	LostArk::Shared::CARD_MAZE_ROLE eCardMazeRole = LostArk::Shared::CARD_MAZE_ROLE::NONE;
	LostArk::Shared::MECHANIC_CARD_SYMBOL eCardMazeSuit = LostArk::Shared::MECHANIC_CARD_SYMBOL::NONE;
	uint8_t iCardMazeKills = 0u;
	uint8_t iCardMazeKillTarget = 0u;
	LostArk::Shared::CARD_MAZE_PRESENTATION CardMaze;
};

/* KoukuSaydon minigame time limit (retail dungeontimer.gfx, titleImageType
	KOUKUSATON) -- a screen-anchored widget, unlike the world-anchored madness
	gauge, so CPlayerWindowSet owns its view and this is its own state rather than part of
	HUD_KOUKU_GIMMICK_STATE. The Server owns no minigame deadline yet: no card maze
	or Mario field carries one, so today the Debug preview is the only producer. */
// PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_DungeonTimer에서 지역 선언에 쓰고, CombatHUDViewModel.h의 CCombatHUDViewModel::Set_DungeonTimer에서 매개변수로 받는다.
struct HUD_DUNGEON_TIMER_STATE
{
	bool isVisible = false;
	float fSeconds = 0.f;
	/* Below this the movie swaps to the seconds-and-hundredths readout and the
		warning colour. The class default is 10. */
	float fWarningSeconds = 10.f;
};

class CCombatHUDViewModel final
{
public:
	static CCombatHUDViewModel& Get();

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Initialize
	bool Initialize_Definitions();
	// 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	bool Apply_CharacterPreview(CHARACTER_CLASS_ID characterClass);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot (characterClass에 localRecord->eCharacterClass 전달)
	void Apply_LocalPlayer(
		uint32_t serverTick, CHARACTER_CLASS_ID characterClass, const LostArk::Shared::PLAYER_SNAPSHOT& snapshot);
	// CCombatHUDPresenter의 관전 HUD는 이 변환 결과만 사용한다. 로컬 입력·인벤토리·복제 상태는 변경하지 않는다.
	// snapshot은 현재 프레임의 복제 소유자가 보유하며 출력 두 값은 호출자가 소유한다.
	// 대표 호출 위치 · CombatHUDViewModel.cpp의 CCombatHUDViewModel::Apply_LocalPlayer
	void Build_PlayerPresentation(
		uint32_t serverTick,
		CHARACTER_CLASS_ID characterClass,
		const LostArk::Shared::PLAYER_SNAPSHOT& snapshot,
		HUD_PLAYER_STATE& outPlayer,
		HUD_KOUKU_GIMMICK_STATE& outKouku) const;
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (serverTick에 snapshot.iServerTick 전달)
	void Apply_Boss(
		uint32_t serverTick, const string& archetypeId, const LostArk::Shared::WORLD_ENTITY_SNAPSHOT& snapshot);
	/* Apply_Boss only runs while a BOSS-kind entity is still present in the current
		S2C_WORLD_SNAPSHOT, so despawning it (it simply stops appearing in future snapshots) never
		calls Apply_Boss again -- m_Boss stayed isValid with stale HP forever, so the boss health
		bar HUD never disappeared. CClientReplication::Apply_WorldEntityDespawn calls this
		explicitly for a despawned BOSS-kind entity instead. */
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntityDespawn
	// m_Boss를 {}로 되돌린다.
	void Clear_Boss()
	{
		m_Boss = {};
	}
	/* The interact-gated trigger box the Server is offering this player, or
		   empty when none. Read-only view: the Server decides both when it
		   appears and when it goes away. */
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	// triggerPlacementId 값을 m_strInteractPromptTriggerId에 보관한다.
	void Set_InteractPromptTriggerId(const string& triggerPlacementId)
	{
		m_strInteractPromptTriggerId = triggerPlacementId;
	}
	// 소유 객체의 m_strInteractPromptTriggerId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_ArenaCameraAndPlayerControls(LevelNavigationPanel.cpp)
	const string& Get_InteractPromptTriggerId() const
	{
		return m_strInteractPromptTriggerId;
	}
	/* Debug arena focus. While a focus archetype is set, Apply_Boss keeps only
		that boss, so a room holding several primary bosses shows the one the F1
		gate button chose. An empty focus restores "last primary boss wins". */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Commit_GatePresentation (archetypeId에 gate.pHudFocusArchetypeId 전달)
	void Set_BossFocusArchetype(const string& archetypeId);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::~CLevel_KoukuSaydonArena
	// m_strBossFocusArchetype를 비우고 m_bBossHidden 값을 false로 되돌린다.
	void Clear_BossFocus()
	{
		m_strBossFocusArchetype.clear();
		m_bBossHidden = false;
	}
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Commit_GatePresentation
	// hidden 값을 m_bBossHidden에 기록한다.
	void Set_BossHidden(bool hidden)
	{
		m_bBossHidden = hidden;
		if (hidden)
		{
			m_Boss = {};
		}
	}
	// 소유 객체의 m_strBossFocusArchetype에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_KoukuSaydonArenaControls(RaidArenaControls.cpp)
	const string& Get_BossFocusArchetype() const
	{
		return m_strBossFocusArchetype;
	}
	/* Despawn edge of a non-Valtan primary boss: drops the bar only when the
		bar currently shows that archetype. */
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntityDespawn (archetypeId에 iter->second.strArchetypeId 전달)
	void Clear_BossIfArchetype(const string& archetypeId);
	/* localPlayerId picks the events the combat analyzer totals (the caller's own
		PLAYER_ID; INVALID totals nothing). */
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (serverTick에 snapshot.iServerTick 전달)
	void Apply_DamageEvents(
		uint32_t serverTick,
		const vector<LostArk::Shared::DAMAGE_EVENT>& events,
		LostArk::Shared::PLAYER_ID localPlayerId = LostArk::Shared::INVALID_PLAYER_ID,
		bool playerCombat = false);
	/* Room-shared raid Esther gauge straight from the world snapshot. A
		maximum of 0 means this world has no Esther and the HUD draws nothing. */
	/* Room state, not per player: the bingo board as the Server owns it. */
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (board에 snapshot.Bingo 전달)
	// board 값을 m_BingoBoard에 보관한다.
	void Apply_BingoBoard(const LostArk::Shared::BINGO_BOARD_SNAPSHOT& board)
	{
		m_BingoBoard = board;
	}
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (gauge에 snapshot.iEstherGauge 전달)
	// gauge 값을 m_iEstherGauge에 기록한다.
	void Apply_EstherGauge(uint32_t gauge, uint32_t gaugeMaximum)
	{
		m_iEstherGauge = gauge;
		m_iEstherGaugeMaximum = gaugeMaximum;
	}
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (archetypeId에 iter->second.strArchetypeId 전달)
	// archetypeId 값을 m_EstherCutinRequest.strArchetypeId에 기록한다.
	void Apply_EstherCutinAction(const string& archetypeId)
	{
		++m_EstherCutinRequest.iGeneration;
		m_EstherCutinRequest.strArchetypeId = archetypeId;
	}
	// 대표 호출 위치 · NetworkManager.cpp의 CNetworkManager::Reset_WorldInboundState
	void Apply_ServerNumericSnapshot(const vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY>& entries);
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
	void Reset_RuntimeState();
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot
	void Apply_WorldHealthBars(vector<HUD_WORLD_HEALTH_BAR_STATE>&& states);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_Despawn (entityId에 despawned.iNetEntityId 전달)
	void Remove_WorldHealthBar(LostArk::Shared::NET_ENTITY_ID entityId);
	// 소유 객체의 m_WorldHealthBars에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CRaidHUDPresenter::Update_MechanicBarAnchor(RaidHUDBarTuning.cpp)
	const vector<HUD_WORLD_HEALTH_BAR_STATE>& Get_WorldHealthBars() const
	{
		return m_WorldHealthBars;
	}

	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Initialize
	// rects 값을 m_DeadSceneTextRects에 보관한다.
	void Set_DeadSceneTextRects(const HUD_DEADSCENE_TEXT_RECTS& rects)
	{
		m_DeadSceneTextRects = rects;
	}
	// 소유 객체의 m_DeadSceneTextRects에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CRaidHUDPresenter::Render_DeathText(RaidHUDCombatText.cpp)
	const HUD_DEADSCENE_TEXT_RECTS& Get_DeadSceneTextRects() const
	{
		return m_DeadSceneTextRects;
	}

	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidClear
	// rects 값을 m_RaidClearTextRects에 보관한다.
	void Set_RaidClearTextRects(const HUD_RAIDCLEAR_TEXT_RECTS& rects)
	{
		m_RaidClearTextRects = rects;
	}
	// 소유 객체의 m_RaidClearTextRects에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CRaidHUDPresenter::Render_RaidClearText(RaidHUDCombatText.cpp)
	const HUD_RAIDCLEAR_TEXT_RECTS& Get_RaidClearTextRects() const
	{
		return m_RaidClearTextRects;
	}

	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_ItemAnnounce
	// rects 값을 m_ItemAnnounceTextRects에 보관한다.
	void Set_ItemAnnounceTextRects(const HUD_ITEMANNOUNCE_TEXT_RECTS& rects)
	{
		m_ItemAnnounceTextRects = rects;
	}
	// 소유 객체의 m_ItemAnnounceTextRects에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CRaidHUDPresenter::Render_ItemAnnounceText(RaidHUDCombatText.cpp)
	const HUD_ITEMANNOUNCE_TEXT_RECTS& Get_ItemAnnounceTextRects() const
	{
		return m_ItemAnnounceTextRects;
	}

	/* Debug-only inventory slice. CClientReplication pushes its
		replace-in-full inventory state here the same way it pushes
		Apply_LocalPlayer, so the level-agnostic F1 debug panel can read it
		without reaching into whichever Level currently owns the live
		CClientReplication instance. */
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_InventorySnapshot
	// snapshot 값을 m_Inventory에 기록한다.
	void Apply_Inventory(const LostArk::Shared::S2C_INVENTORY_SNAPSHOT& snapshot)
	{
		m_Inventory = snapshot;
		m_bHasInventory = true;
	}
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	// 현재 m_bHasInventory 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Has_Inventory() const
	{
		return m_bHasInventory;
	}
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Update (result에 event.UpgradeEquipmentResult 전달)
	// result 값을 m_UpgradeEquipmentResult에 보관한다.
	void Apply_UpgradeEquipmentResult(const LostArk::Shared::S2C_UPGRADE_EQUIPMENT_RESULT& result)
	{
		m_UpgradeEquipmentResult = result;
	}
	// 소유 객체의 m_UpgradeEquipmentResult에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CItemUpgradeWindow::Update_ItemUpgradeServerResult(ItemUpgradeWindow.cpp)
	const LostArk::Shared::S2C_UPGRADE_EQUIPMENT_RESULT& Get_UpgradeEquipmentResult() const
	{
		return m_UpgradeEquipmentResult;
	}
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Update
	// title를 m_Player.iHonorTitleId에 저장해 이 객체의 다음 처리에서도 사용한다.
	void Apply_RestoredHonorTitle(LostArk::Shared::HONOR_TITLE_ID title)
	{
		m_Player.iHonorTitleId = title;
	}
	// 소유 객체의 m_Inventory에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAvatarBookWindowView::Is_EntryWorn(AvatarBookWindowView.cpp)
	const LostArk::Shared::S2C_INVENTORY_SNAPSHOT& Get_Inventory() const
	{
		return m_Inventory;
	}

	/* Debug-only: lets the HUD Layout Tool preview the boss bar with sample numbers without
		requiring a live Valtan encounter (real Server snapshot). Enabling stamps fixed sample data
		into m_Boss every call; disabling drops back to isValid=false so real Apply_Boss() snapshots
		take over normally the next time one arrives. Never touches Server truth. */
	// 호출 위치 · HUDLayoutTool.cpp의 CHUDLayoutTool::Render
	void Debug_Set_Boss_Preview(bool enable);

	/* Debug-only: lets the HUD Layout Tool preview the Esther gauge fill/label with a sample
		ratio without a live Valtan encounter. Enabling stamps a fixed sample gauge and marks the
		player valid (RenderEstherGauge requires isValid); disabling zeroes the maximum, which is
		all RenderEstherGauge checks to skip drawing. Never touches Server truth. */
	// 호출 위치 · HUDLayoutTool.cpp의 CHUDLayoutTool::Render
	void Debug_Set_Esther_Preview(bool enable);

	/* Product receives a Server deadline; only explicit authoring preview runs locally. */
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_DungeonTimer
	// state 값을 m_DungeonTimer에 기록한다.
	void Set_DungeonTimer(const HUD_DUNGEON_TIMER_STATE& state, const bool running)
	{
		m_DungeonTimer = state;
		m_bDungeonTimerRunning = running;
	}
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::RenderKoukuUiPreviewControls
	// 입력 state와 running를 Set_DungeonTimer에 전달한다.
	void Debug_Set_DungeonTimer(const HUD_DUNGEON_TIMER_STATE& state, const bool running)
	{
		Set_DungeonTimer(state, running);
	}
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_DungeonTimer
	// 현재 m_bDungeonTimerRunning 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_DungeonTimerRunning() const
	{
		return m_bDungeonTimerRunning;
	}
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_DungeonTimer
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Debug_Tick_DungeonTimer(const float fTimeDelta)
	{
		if (!m_bDungeonTimerRunning || !m_DungeonTimer.isVisible)
		{
			return;
		}
		m_DungeonTimer.fSeconds -= fTimeDelta;
		if (m_DungeonTimer.fSeconds <= 0.f)
		{
			m_DungeonTimer.fSeconds = 0.f;
			m_bDungeonTimerRunning = false;
		}
	}

#ifdef _DEBUG
	/* The explicit F1 override never replaces the replicated player values.
		Disabling it exposes the latest snapshot immediately. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::RenderKoukuUiPreviewControls
	// state 값을 m_KoukuGimmickPreview에 보관한다.
	void Debug_Set_KoukuGimmickPreview(const HUD_KOUKU_GIMMICK_STATE& state)
	{
		m_KoukuGimmickPreview = state;
	}
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::RenderKoukuUiPreviewControls
	// 현재 m_KoukuGimmickPreview.isValid 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_KoukuGimmickPreviewEnabled() const
	{
		return m_KoukuGimmickPreview.isValid;
	}
	/* Debug-only: F1 fires one status word over the local character without any
		Server truth. The serial is the occurrence key -- the arena spawns a word
		whenever it changes, so pressing the button twice pops two words. Server
		FEAR keeps using the snapshot's own action start tick. */
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::RenderKoukuUiPreviewControls
	// 상태 효과 텍스트 미리보기의 일련번호를 올려 다음 HUD 갱신이 새 표시 요청을 식별하도록 한다.
	void Debug_Fire_StatusEffectTextPreview()
	{
		++m_iStatusEffectTextPreviewSerial;
	}
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_StatusEffectText (반환값을 previewSerial에 저장)
	// 이 객체에 저장된 m_iStatusEffectTextPreviewSerial 값을 반환한다.
	uint32_t Get_StatusEffectTextPreviewSerial() const
	{
		return m_iStatusEffectTextPreviewSerial;
	}
#endif
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Render (반환값을 maze에 저장)
	HUD_KOUKU_GIMMICK_STATE Get_KoukuGimmick() const;
	// 소유 객체의 m_DungeonTimer에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CPlayerWindowSet::RenderKoukuUiPreviewControls(PlayerHUDWindows.cpp)
	const HUD_DUNGEON_TIMER_STATE& Get_DungeonTimer() const
	{
		return m_DungeonTimer;
	}
	// 소유 객체의 m_BingoBoard에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CKoukuSaydonPresentationPlayer::Update_BingoBombs(KoukuSaydonPresentationPlayer.cpp)
	const LostArk::Shared::BINGO_BOARD_SNAPSHOT& Get_BingoBoard() const
	{
		return m_BingoBoard;
	}

	// 소유 객체의 m_Player에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAvatarBookWindowView::Render_Text(AvatarBookWindowView.cpp)
	const HUD_PLAYER_STATE& Get_Player() const
	{
		return m_Player;
	}
	/* Display-only attack power from Data/Balance/PlayerProfiles.json for the character info
		window; false when the class has no profile row. The Server stays the only authority. */
	// 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update (characterClass에 Player.eCharacterClass 전달)
	// characterClass를 키로 m_PlayerProfiles에서 대응 항목을 찾는다.
	bool Try_Get_ProfileAttackPower(CHARACTER_CLASS_ID characterClass, uint32_t& outAttackPower) const
	{
		const auto it = m_PlayerProfiles.find(characterClass);
		// 판단 1. m_PlayerProfiles의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (it == m_PlayerProfiles.end())
		{
			return false;
		}
		outAttackPower = it->second.iAttackPower;
		return true;
	}
	// 소유 객체의 m_Boss에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CBalanceTestPanel::Render(BalanceTestPanel.cpp)
	const HUD_BOSS_STATE& Get_Boss() const
	{
		return m_Boss;
	}
	/* Set from either the raw incoming WORLD_ENTITY_SNAPSHOT.eAction or the
		reliable DEAD despawn. The latter is the normal terminal edge because the
		Server may remove the boss before producing a final DEAD snapshot. The latch
		stays true only for this replication/world lifetime; Reset_RuntimeState clears
		it before another Level session can observe it. */
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot
	// isDead 입력으로 계산한 값을 m_bBossDeadRaw에 저장해 다음 처리에서 사용한다.
	void Set_BossDeadRaw(bool isDead)
	{
		m_bBossDeadRaw = m_bBossDeadRaw || isDead;
	}
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidClear (반환값을 isBossDead에 저장)
	// 현재 m_bBossDeadRaw 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Get_BossDeadRaw() const
	{
		return m_bBossDeadRaw;
	}
	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_EstherGauge (반환값을 gauge에 저장)
	// 이 객체에 저장된 m_iEstherGauge 값을 반환한다.
	uint32_t Get_EstherGauge() const
	{
		return m_iEstherGauge;
	}
	// 대표 호출 위치 · RaidHUDPresenter.cpp의 CRaidHUDPresenter::Update_Bars (반환값을 maximum에 저장)
	// 이 객체에 저장된 m_iEstherGaugeMaximum 값을 반환한다.
	uint32_t Get_EstherGaugeMaximum() const
	{
		return m_iEstherGaugeMaximum;
	}
	// 소유 객체의 m_EstherCutinRequest에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CEstherCutinPresentationService::Needs_FrameUpdate(EstherCutinPresentationService.cpp)
	const HUD_ESTHER_CUTIN_REQUEST& Get_EstherCutinRequest() const
	{
		return m_EstherCutinRequest;
	}
	// 소유 객체의 m_DamageEvents에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CBalanceTool::RenderLiveVerification(BalanceTool.cpp)
	const vector<HUD_DAMAGE_EVENT>& Get_DamageEvents() const
	{
		return m_DamageEvents;
	}
	// 소유 객체의 m_CombatAnalysis에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CCombatAnalysisFrameView::Render_Text(CombatAnalysisFrameView.cpp)
	const HUD_COMBAT_ANALYSIS& Get_CombatAnalysis() const
	{
		return m_CombatAnalysis;
	}
	/* New encounter inside the same level (a KoukuSaydon gate change): the raid total
		starts over. Level exit resets through Reset_RuntimeState. */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Commit_GatePresentation
	// m_CombatAnalysis를 {}로 되돌린다.
	void Reset_CombatAnalysis()
	{
		m_CombatAnalysis = {};
	}
	// 소유 객체의 m_strStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CLevel_CharacterSelect::Initialize(Level_CharacterSelect.cpp)
	const string& Get_Status() const
	{
		return m_strStatus;
	}

private:
	// CombatHUDViewModel.cpp의 CCombatHUDViewModel::Initialize_Definitions에서 지역 선언에 쓰는 형식이다.
	struct PLAYER_PROFILE_DEFINITION
	{
		uint32_t iMaximumHp = 0;
		uint32_t iMaximumResource = 0;
		/* Display-only multiplicand for skill damage rates. The server keeps
			its own copy in the gameplay bootstrap and is the only authority. */
		uint32_t iAttackPower = 0;
		LostArk::Shared::PLAYER_STANCE_ID eDefaultStance = LostArk::Shared::PLAYER_STANCE_ID::NONE;
	};

	// CombatHUDViewModel.cpp의 CCombatHUDViewModel::Initialize_Definitions에서 지역 선언에 쓰는 형식이다.
	struct BOSS_PROFILE_DEFINITION
	{
		string strDisplayName;
		uint32_t iMaximumHealthBars = 0;
	};

	// 로컬과 관전의 직업·stance·cooldown 변환을 같은 catalog 경로로 계산한다.
	// 대표 호출 위치 · CombatHUDViewModel.cpp의 CCombatHUDViewModel::Apply_ServerNumericSnapshot (characterClass에 m_Player.eCharacterClass 전달)
	void Build_PlayerSkills(
		HUD_PLAYER_STATE& player,
		CHARACTER_CLASS_ID characterClass,
		uint32_t serverTick,
		const vector<LostArk::Shared::SKILL_COOLDOWN_SNAPSHOT>* pCooldowns) const;

	/* Skill definitions live in CPlayerSkillCatalog because the input
		controller reads the same rows; only the boss names are HUD-only. */
	unordered_map<CHARACTER_CLASS_ID, PLAYER_PROFILE_DEFINITION> m_PlayerProfiles;
	unordered_map<string, BOSS_PROFILE_DEFINITION> m_BossProfiles;
	vector<LostArk::Shared::BALANCE_NUMERIC_ENTRY> m_ServerNumbers;
	HUD_PLAYER_STATE m_Player;
	HUD_KOUKU_GIMMICK_STATE m_KoukuGimmick;
	HUD_DUNGEON_TIMER_STATE m_DungeonTimer;
	bool m_bDungeonTimerRunning = false;
	LostArk::Shared::BINGO_BOARD_SNAPSHOT m_BingoBoard;
	HUD_BOSS_STATE m_Boss;
	vector<HUD_WORLD_HEALTH_BAR_STATE> m_WorldHealthBars;
	string m_strInteractPromptTriggerId;
	bool m_bBossDeadRaw = false;
	string m_strBossFocusArchetype;
	bool m_bBossHidden = false;
	vector<HUD_DAMAGE_EVENT> m_DamageEvents;
	HUD_COMBAT_ANALYSIS m_CombatAnalysis;
	uint32_t m_iEstherGauge = 0;
	uint32_t m_iEstherGaugeMaximum = 0;
	HUD_ESTHER_CUTIN_REQUEST m_EstherCutinRequest;
	HUD_DEADSCENE_TEXT_RECTS m_DeadSceneTextRects;
	HUD_RAIDCLEAR_TEXT_RECTS m_RaidClearTextRects;
	HUD_ITEMANNOUNCE_TEXT_RECTS m_ItemAnnounceTextRects;
#ifdef _DEBUG
	HUD_KOUKU_GIMMICK_STATE m_KoukuGimmickPreview;
	uint32_t m_iStatusEffectTextPreviewSerial = 0u;
#endif
	LostArk::Shared::S2C_INVENTORY_SNAPSHOT m_Inventory{};
	bool m_bHasInventory = false;
	LostArk::Shared::S2C_UPGRADE_EQUIPMENT_RESULT m_UpgradeEquipmentResult{};
	string m_strStatus;

public:
	CCombatHUDViewModel() = default;
	// 복제 스냅샷과 HUD가 같은 전투 상태를 읽어야 하므로 Get()으로 받은 뷰 모델을 값으로 복사하지 않는다.
	CCombatHUDViewModel(const CCombatHUDViewModel&) = delete;
	CCombatHUDViewModel& operator=(const CCombatHUDViewModel&) = delete;
};
NS_END
