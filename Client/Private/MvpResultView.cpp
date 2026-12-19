/* WinSock2 then dinput, ahead of everything else -- the order Level_Bern.cpp and
PlayerController.cpp already use for the DIK_* constants. dinput.h drags in windows.h,
which brings winsock.h and clashes with the WinSock2.h a later Client header includes;
it also declares POINT, which Engine_Enum.h's own Engine::POINT would make ambiguous. */
#include "Client_StdDefines.h"
#include <WinSock2.h>
#include <dinput.h>
#include "MvpResultView.h"
#include "Character.h"
#include "CharacterPortraitRenderer.h"
#include "GameInstance.h"
#include "MvpAwardCatalog.h"
#include "RuntimeAssetRoot.h"
#include "UILabelFont.h"
#include "UIInputRouter.h"
#include "UILayoutRuntime.h"
#include <cstdio>

/* The movie's own stage is 1920x1080 and this project's authoring canvas is
	1280x720, so every measured coordinate is scaled by one uniform factor. The
	document is placed with pivotType "center" at widgetX 980, and its frame-1
	bounding box runs local x -20..2580 (centre 1280), which puts frame-local x at
	screen x - 300 before that scale. */
static constexpr f32_t STAGE_TO_CANVAS = 1280.f / 1920.f;
static constexpr f32_t FRAME_ORIGIN_X = -300.f;

// 대표 호출 위치 · CMvpResultView::Render_Medals
// 결과 프레임 안의 로컬 X 좌표에 원점과 스케일을 적용해 MVP 캔버스의 X 좌표로 바꾼다.
static constexpr f32_t CanvasX(const f32_t fLocalX)
{
	return (fLocalX + FRAME_ORIGIN_X) * STAGE_TO_CANVAS;
}
// 대표 호출 위치 · CMvpResultView::Render_Medals
// fLocalY와 STAGE_TO_CANVAS의 곱을 반환한다.
static constexpr f32_t CanvasY(const f32_t fLocalY)
{
	return fLocalY * STAGE_TO_CANVAS;
}
/* Authored point size -> canvas pixels. */
// 대표 호출 위치 · CMvpResultView::Render_MvpSide
// fPoints와 STAGE_TO_CANVAS의 곱을 반환한다.
static constexpr f32_t CanvasPt(const f32_t fPoints)
{
	return fPoints * STAGE_TO_CANVAS;
}

/* MvpResultFrame is 135 frames on a 40fps stage. */
static constexpr f32_t MOVIE_FPS = 40.f;
static constexpr f32_t INTRO_FRAMES = 135.f;

static const wchar_t* const FONT_YOON = TEXT("Font_YoonGasiIIM");
static const wchar_t* const FONT_YG760 = TEXT("Font_YG760");
/* CanvasPt already yields the value this page has always treated as a line
	spacing: the old code divided it by Measure_Text().y, which is the atlas line
	spacing, so a 110 pt title asked for a 110 pt line. UILabelFont wants the same
	quantity, so there is no em conversion here -- putting the other windows'
	1.25 em factor in front of it drew every label a quarter too large and ran the
	headline into the title. */

/* sys.mvp.button_confirm. Universal character names: this file stays ASCII. */
static const wchar_t* const EXIT_LABEL = L"\uB098\uAC00\uAE30[Esc]";

/* Authored colours, read from each DefineEditText's own initialText. */
static const fvector_t COLOR_WHITE = XMVectorSet(1.f, 1.f, 1.f, 1.f);
/* #f2d694 -- the award title ("Fierce Bloodsport"). */
static const fvector_t COLOR_TITLE = XMVectorSet(0.949f, 0.839f, 0.580f, 1.f);
/* #bacfd2 -- a party member's contribution name. */
static const fvector_t COLOR_PARTY_DESC = XMVectorSet(0.729f, 0.811f, 0.823f, 1.f);
/* 45663 == #00b25f, set by MvpResultFrame.mvpData over the authored #00ca98. */
static const fvector_t COLOR_GUILD = XMVectorSet(0.f, 0.698f, 0.373f, 1.f);

/* The three party columns share one motion -- y -50 -> 0 with a fade -- each
	starting seven frames after the one before it. */
static constexpr f32_t PARTY_IN_START[] = {81.f, 88.f, 94.f};
static constexpr f32_t PARTY_IN_END[] = {98.f, 105.f, 111.f};
static constexpr f32_t PARTY_RISE_LOCAL = -50.f;
/* MVP stat rows fade in last. */
static constexpr f32_t STAT_IN_START = 122.f;
static constexpr f32_t STAT_IN_END = 133.f;
/* The MVP render area slides in from local x 800 to its resting 320. */
static constexpr f32_t MAIN_BG_FROM_LOCAL_X = 800.f;
static constexpr f32_t MAIN_BG_TO_LOCAL_X = 320.f;
static constexpr f32_t MAIN_BG_SLIDE_START = 66.f;
static constexpr f32_t MAIN_BG_SLIDE_END = 92.f;
/* It is also invisible until well after the explosion. Depth 13's own
	   alphaMultTerm keys are 0 through frame 45, then a straight line to 0.949 by
	   frame 64, held from there. Retail fires the burst at frame 32 onto a page that
	   is still empty apart from the dim, which is why the award content has to wait
	   here instead of standing at full opacity from frame 1. */
static constexpr f32_t MAIN_BG_FADE_START = 45.f;
static constexpr f32_t MAIN_BG_FADE_END = 64.f;
static constexpr f32_t MAIN_BG_HOLD_ALPHA = 0.949f;

/* MVP side, frame-local.

	   The label positions below are measured off the reference capture, not read out
	   of mvp.gfx. The document places contentNameTF / characterNameTF / the stat items
	   as ARK components whose final position the host and MvpResultFrame.as decide at
	   runtime (LayoutSetter, and the AS that re-centres against measured text width),
	   so the authored translate is a starting point the client moves. Point sizes and
	   colours still come from the __setProp_* blocks. Capture pixels convert as
	   local_x = canvas * 1.5 + 300, local_y = canvas * 1.5. */
static constexpr f32_t MVP_TITLE_CENTER_LOCAL_X = 777.f;  // canvas 318.0
static constexpr f32_t MVP_TITLE_CENTER_LOCAL_Y = 679.5f; // canvas 453.0
static constexpr f32_t MVP_CONTENT_LOCAL_X = 762.75f;     // canvas 308.5
static constexpr f32_t MVP_CONTENT_LOCAL_Y = 621.75f;     // canvas 414.5
static constexpr f32_t MVP_CONTENT_POINTS = 24.f;
/* Drawn top-centred, so this y is the top of the glyph band (canvas 490). */
static constexpr f32_t MVP_NAME_LOCAL_X = 771.75f; // canvas 314.5
static constexpr f32_t MVP_NAME_LOCAL_Y = 735.f;
static constexpr f32_t MVP_NAME_POINTS = 32.f;
static constexpr f32_t MVP_GUILD_CENTER_LOCAL_X = 771.75f;
static constexpr f32_t MVP_GUILD_CENTER_LOCAL_Y = 782.f;
/* mvpStatItem0/1/2 origins; every field inside centres on originX + 156. The
	   three value columns land on canvas 154 / 316 / 478. */
static constexpr f32_t MVP_STAT_LOCAL_X[] = {375.f, 618.f, 861.f};
static constexpr f32_t MVP_STAT_LOCAL_Y = 799.75f;
static constexpr f32_t MVP_STAT_CENTER_DX = 156.f;
static constexpr f32_t MVP_STAT_TITLE_DY = 66.8f;
static constexpr f32_t MVP_STAT_DESC_DY = 96.5f;
static constexpr f32_t MVP_STAT_VALUE_DY = 139.4f;
/* The badge strip sits below the value row rather than across it; three icons
	   span canvas 165 in the capture, which is a 83.75 pitch at this icon size. */
static constexpr f32_t MVP_MEDAL_CENTER_LOCAL_X = 770.25f;  // canvas 313.5
static constexpr f32_t MVP_MEDAL_CENTER_LOCAL_Y = 1029.75f; // canvas 686.5
static constexpr f32_t MVP_MEDAL_PITCH_LOCAL = 83.75f;
/* MvpResult_BadgeListItem_L draws MvpBadgeIcon full size; the party columns use
	   MvpResult_BadgeListItem_small, which scales the same icon by 0.8099823. */
static constexpr f32_t MEDAL_ICON_LOCAL_MVP = 80.f;
static constexpr f32_t MEDAL_ICON_LOCAL_PARTY = 80.f * 0.8099823f;
static constexpr int32_t MEDAL_INDEX_MIN = 1;
static constexpr int32_t MEDAL_INDEX_MAX = 17;
static constexpr size_t MVP_MEDAL_MAX = 9u;

/* Party columns, frame-local origins of otherStatItem0/1/2. The authored 319/321
	   pitch is right -- the three columns in the capture sit 213 canvas apart -- but
	   the whole block starts 45 local further left than the authored translate, which
	   puts the name centres on canvas 731 / 944 / 1158 against the capture's
	   734 / 942 / 1159. */
static constexpr f32_t PARTY_LOCAL_X[] = {1236.f, 1555.f, 1876.f};
static constexpr f32_t PARTY_NAME_CENTER_DX = 161.f;
static constexpr f32_t PARTY_NAME_LOCAL_Y = 731.25f; // canvas 487.5
static constexpr f32_t PARTY_GUILD_LOCAL_Y = 751.25f;
static constexpr f32_t PARTY_STAT_CENTER_DX = 160.f;
static constexpr f32_t PARTY_STAT_LOCAL_Y[] = {767.5f, 835.5f, 903.5f};
static constexpr f32_t PARTY_STAT_TITLE_DY = 37.f;
static constexpr f32_t PARTY_STAT_DESC_DY = 56.4f;
/* OtherBadgeList sits at local (col + 54, 1003) and is 216 wide. */
static constexpr f32_t PARTY_MEDAL_CENTER_DX = 162.f;
static constexpr f32_t PARTY_MEDAL_CENTER_LOCAL_Y = 1026.5f; // canvas 684.3
static constexpr f32_t PARTY_MEDAL_PITCH_LOCAL = 72.f;
static constexpr size_t PARTY_MEDAL_MAX = 3u;
/* The column's classMc is a 68x68 cell, drawn at the placement's scale. */
static constexpr f32_t PARTY_CLASS_ICON_LOCAL = 68.f;

/* Only the render-target stand-ins live outside the keyframe document; the
	   column's own panel art rides its own layer in there. */
static constexpr size_t PARTY_SLOTS_PER_COLUMN = 1u;
static const char* const PARTY_COLUMN_SLOTS[] = {
	"MvpResult_Party_Bg_0",
	"MvpResult_Party_Bg_1",
	"MvpResult_Party_Bg_2",
};

/* confirmBtn's own textField is right-aligned and its box ends at local x 2184. */
static constexpr f32_t PARTICLE_BOOM_FRAME = 32.f;
static constexpr f32_t SUCCESS_BURST_FRAME = 99.f;
static constexpr f32_t EXIT_LABEL_RIGHT_LOCAL_X = 2184.f;
static constexpr f32_t EXIT_LABEL_CENTER_LOCAL_Y = 49.f;
/* confirmBtn sits at frame-local x 2032 and its text field spans -2..124 by
	-2..26 in the button's own units; the placement scales that so the label's right
	edge lands on 2184, i.e. about 1.226. The clickable area is that field, which is
	wider and taller than the glyphs. */
static constexpr f32_t EXIT_HIT_WIDTH_LOCAL = 152.f;
static constexpr f32_t EXIT_HIT_HEIGHT_LOCAL = 34.f;

static constexpr size_t PARTY_COLUMN_COUNT = MVP_RESULT_MAX_PARTY_COLUMNS;
static constexpr size_t MVP_STAT_COUNT = MVP_RESULT_MAX_STATS;
static constexpr size_t PARTY_STAT_COUNT = MVP_RESULT_MAX_STATS;

/* mvp.gfx leaves host render targets where the characters go -- MvpPlayerTexture
	   on the MVP panel and MvpSubPlayerTexture_0..2 on the columns -- so each model
	   is drawn off-screen and the slot samples that target. The four slots that
	   carry them are the ones the layout already has with no art of their own.

	   EFTable_MvpCameraOffset PrimaryKey 62907 has ZOffset 78..83 by class family
	   for the MVP and a flat ZOffsetSub 64 for the columns, with YOffsetSub -4.
	   Reading those as one camera distance in one unit is wrong: it makes the MVP
	   the *further* camera, so the winner comes out smaller than the party columns,
	   and the retail capture has the winner clearly the larger of the two. Whatever
	   the MVP path does with ZOffset, it is not the same mapping the columns use,
	   and the table does not say what either is.

	   So the columns keep the value that already framed them acceptably and the MVP
	   is set from the capture instead: the winner reads about 1.4x the column
	   characters there. Both are metres, stated outright rather than dressed up as
	   a conversion of a table value. */
static constexpr f32_t STAGE_EYE_HEIGHT = 1.05f;
static constexpr f32_t STAGE_LOOK_HEIGHT = 0.95f;
static constexpr f32_t STAGE_FOV_DEGREES = 30.f;

// MvpResultView.cpp의 CMvpResultView::Render_Portraits에서 fCameraMetres·fHeightOffset 값을 읽는다.
struct STAGE_SLOT
{
	/* The authored backdrop this panel already draws. Its rect and motion are
		   what the character has to sit on; its art must not be replaced, which is
		   what blanked the panels the first time round. */
	const char* szBackdropSlotId;
	/* The character's own slot. Authored in the layout between the backdrops
		   and MvpResult_Frame_Above so it draws under the frame's upper layers. */
	const char* szPlayerSlotId;
	f32_t fCameraMetres;
	f32_t fHeightOffset;
};

/* Every winner in the reference capture cheers with both arms overhead and a
	   vertical bob, and it is the same pose on all four classes, so the page
	   plays it rather than the player having picked an emote. That is the social
	   action sc_hurray_1, baked into each class's *_CustomizingAnimSet.wmodel. */
static constexpr const char* STAGE_CELEBRATION_CLIP = "sc_hurray_1";

/* mvp.gfx carries no audio at all -- no DefineSound, and every component sets
	soundTheme = "" under lockSoundTheme, so Scaleform plays nothing and the host owns
	the cues. UISoundTheme.loa has no MVP entry either; the real names are Wwise media
	in SOUND_UI: sys_raid_mvp_show1 / _hide1 / _badge1. _badge1 is a random container
	with three takes, which is why there are three files and why they are cycled here
	rather than one being repeated. */
static const wchar_t* const CUE_SHOW = L"Sound/UI/System/sys_raid_mvp_show1__549406185.wav";
static const wchar_t* const CUE_HIDE = L"Sound/UI/System/sys_raid_mvp_hide1__41307437.wav";
static const wchar_t* const CUE_BADGE[] = {
	L"Sound/UI/System/sys_raid_mvp_badge1__127460076.wav",
	L"Sound/UI/System/sys_raid_mvp_badge1__1065905816.wav",
	L"Sound/UI/System/sys_raid_mvp_badge1__876288551.wav",
};

static constexpr size_t STAGE_SLOT_COUNT = 4u;
static const STAGE_SLOT STAGE_SLOTS[STAGE_SLOT_COUNT] = {
	{"MvpResult_MainBackground", "MvpResult_StagePlayer_Mvp", 3.70f, 0.f},
	{"MvpResult_Party_Bg_0", "MvpResult_StagePlayer_Party0", 5.12f, -0.04f},
	{"MvpResult_Party_Bg_1", "MvpResult_StagePlayer_Party1", 5.12f, -0.04f},
	{"MvpResult_Party_Bg_2", "MvpResult_StagePlayer_Party2", 5.12f, -0.04f},
};

// 대표 호출 위치 · CMvpResultView::Render_MvpSide (fStart에 Placement.fBigFadeInStartFrame 전달)
// fFrame 값이 fStart 이하인 경우 0을 반환한다.
static f32_t Ramp(const f32_t fFrame, const f32_t fStart, const f32_t fEnd)
{
	if (fFrame <= fStart)
	{
		return 0.f;
	}

	if (fEnd <= fStart || fFrame >= fEnd)
	{
		return 1.f;
	}

	return (fFrame - fStart) / (fEnd - fStart);
}

/* The badge stamp-in, straight off mvpBadgeList.motionPreset[5]
	   "...,6,150,0,0.3,0.1,1" as RollingRepositionList's case 5 reads it: scaleValue,
	   marginY, init_alpha, tween_time and the per-index delay. */
static constexpr f32_t BADGE_START_SCALE = 6.f;
static constexpr f32_t BADGE_START_RISE_LOCAL = 150.f;
static constexpr f32_t BADGE_TWEEN_SECONDS = 0.3f;
static constexpr f32_t BADGE_STAGGER_SECONDS = 0.1f;
/* MvpResultFrame does not put the badge list on the timeline -- RollingRepositionList
	   tweens each item in when the list is populated, after a setTimeout the frame reads
	   from its own Setting component:

	     setting.properties = ["몇초뒤에mvp리스트를 보여줄꺼냐,3.5"]

	   so the delay is authored, not measured. It was 3.45 here, read off capture frame
	   1608; the authored value supersedes that. */
static constexpr f32_t BADGE_DELAY_SECONDS = 3.5f;

/* TweenMax Back.easeOut with its default overshoot, which is what gives the badge
	   the slight past-and-back settle. */
// 호출 위치 · CMvpResultView::Render_Medals
// MVP 등장 모션에서 목표를 살짝 지나간 뒤 정착하는 ease-out 보간 계수를 계산한다.
static f32_t Back_EaseOut(const f32_t fT)
{
	constexpr f32_t fOvershoot = 1.70158f;
	const f32_t fU = fT - 1.f;

	return 1.f + fU * fU * ((fOvershoot + 1.f) * fU + fOvershoot);
}

NS_BEGIN(Client)
// Data 값을 m_Data에 기록한다. 0.f 값을 m_fElapsedSeconds에 대응시켜 기록한다.
void CMvpResultView::Show(const MVP_RESULT_DATA& Data)
{
	m_Data = Data;

	if (m_Data.Party.size() > PARTY_COLUMN_COUNT)
	{
		m_Data.Party.resize(PARTY_COLUMN_COUNT);
	}

	m_bVisible = true;
	m_fElapsedSeconds = 0.f;
	m_bParticleBoomStarted = false;
	m_bSuccessBurstStarted = false;
	m_bBadgeEffectStarted = false;
	m_iBadgeCuesPlayed = 0u;
	/* Whatever opened the page may still be holding Esc; seeding the edge here
	stops that same press from closing it again on the next frame. */
	m_bEscapeDownLastFrame = 0 != (CGameInstance::Get().Get_DIKeyState(DIK_ESCAPE) & 0x80);
	Play_Cue(CUE_SHOW);
	m_pView->Set_AllSlotsVisible(true);
	/* Every authored image layer of MvpResultFrame plays from the extracted
		keyframe document, so its own per-frame transform drives them instead of a
		hand-written envelope. */
	/* One authored document, split into the three bands mvp.gfx's own depths make:
	   under the winner (< 13), over the winner but under the columns (13..26 -- the
	   opaque column panels live here), and over everything (>= 27, where each
	   otherStatItem and its own lower gradient sit). The four staged characters are
	   authored between them. */
	m_pView->Play_KeyframeAnimation("MvpResult_Frame_Below", "intro");
	m_pView->Play_KeyframeAnimation("MvpResult_Frame_Mid", "intro");
	m_pView->Play_KeyframeAnimation("MvpResult_Frame_Above", "intro");

	// 판단 1. m_MedalSlotIds에는 개별 적용 대상이 들어 있다. Set_SlotVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const string& strMedalSlot : m_MedalSlotIds)
	{
		m_pView->Set_SlotVisible(strMedalSlot, false);
	}

	for (const string& strEmblemSlot : m_EmblemSlotIds)
	{
		m_pView->Set_SlotVisible(strEmblemSlot, false);
	}

	/* Set_AllSlotsVisible above would otherwise show last run's portraits for
	   the frame before Render_Portraits redraws them. */
	for (size_t i = 0; i < STAGE_SLOT_COUNT; ++i)
	{
		m_pView->Set_SlotVisible(STAGE_SLOTS[i].szPlayerSlotId, false);
	}

	/* A replay would otherwise resume these mid-sparkle from the previous run. */
	for (size_t i = 0; i < MVP_MEDAL_MAX; ++i)
	{
		char szSlotId[64] = {};
		(void)sprintf_s(szSlotId, "MvpResult_BadgeEffect_%zu", i);
		m_pView->Set_SlotVisible(szSlotId, false);
	}

	Apply_Timeline();
}

// m_fElapsedSeconds를 0.f로 되돌린다.
void CMvpResultView::Hide()
{
	m_bVisible = false;
	m_fElapsedSeconds = 0.f;
	Play_Cue(CUE_HIDE);

	/* The celebration loop and the stowed weapons belong to this page, so the arena
	   gets its character back on its own locomotion clip, armed, when it closes.
	   Apply_NetworkStance rather than a plain show: stance decides which of a
	   class's weapons are the ones on screen. */
	for (size_t i = 0; i < STAGE_SLOT_COUNT; ++i)
	{
		const shared_ptr<CCharacter> pCharacter = m_pStageCharacter[i].lock();

		// 판단 1. pCharacter의 멤버 Set_Animation에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pCharacter)
		{
			continue;
		}

		pCharacter->Set_Animation(CHARACTER_ANIM::IDLE, true);
		LostArk::Shared::PLAYER_STANCE_ID eStance{};

		if (pCharacter->Try_Get_NetworkStance(eStance))
		{
			pCharacter->Apply_NetworkStance(eStance);
		}
		else
		{
			pCharacter->Set_WeaponPartsVisible(true);
		}
	}

	m_pView->Set_AllSlotsVisible(false);
}

// 직접 호출 · CLevel_KoukuSaydonArena::Update_RaidProgress(Level_KoukuSaydonArena.cpp)
// m_bVisible 조건이 꺼진 경우 이 단계에서 반환한다. m_pView에 Update를 호출해 현재 프레임의 갱신을 맡긴다. 입력에는 fTimeDelta를 사용한다.
void CMvpResultView::Update(const f32_t fTimeDelta)
{
	if (!m_bVisible)
	{
		return;
	}

	if (Poll_ExitRequest())
	{
		Hide();
		return;
	}

	m_fElapsedSeconds += fTimeDelta;
	Drive_StageCelebration();
	Apply_Timeline();
	m_pView->Update(fTimeDelta);
}

NS_END

/* Re-asserted every frame instead of once on Show: a run-to-idle edge that was
still pending when the raid ended fires Commit_Locomotion afterwards and would
stomp the pose. Set_Animation on the clip already running neither restarts the
blend nor rewinds it, so holding it costs nothing. The same character can fill
several panels, so each one is only told once. */
NS_BEGIN(Client)
void CMvpResultView::Apply_Timeline()
{
	const f32_t fFrame = (std::min)(m_fElapsedSeconds * MOVIE_FPS, INTRO_FRAMES);

	/* The burst is a one-shot flipbook, so it is rewound the frame it enters
	   rather than left wherever the previous play stopped. */
	if (!m_bParticleBoomStarted && fFrame >= PARTICLE_BOOM_FRAME)
	{
		m_pView->Restart_Animation("MvpResult_ParticleBoom");
		m_bParticleBoomStarted = true;
	}

	if (!m_bSuccessBurstStarted && fFrame >= SUCCESS_BURST_FRAME)
	{
		m_pView->Restart_Animation("MvpResult_SuccessBurst");
		m_bSuccessBurstStarted = true;
	}

	/* The badge sparkles. RollingRepositionList arms one setTimeout of
	   tween_and_delay_totalTime = min(column, count) * delay and then calls
	   playAllEffect(), which does iconEffect.gotoAndPlay(2) on every item at once --
	   so these are not staggered the way the stamp-in is. Only MvpResult_BadgeListItem_L
	   owns an iconEffect; the party columns' small item has none. */
	const size_t iMvpBadges = (std::min)(m_Data.Mvp.Medals.size(), MVP_MEDAL_MAX);

	/* 메달이 차례로 찍히는 시각에 맞춰 메달마다 소리를 한 번
	   재생한다. 같은 줄에서도 소리가 달라지도록 저작본에 담긴 세 음원을
	   순서대로 돌려 쓴다. */
	while (m_iBadgeCuesPlayed < iMvpBadges &&
		   m_fElapsedSeconds >= BADGE_DELAY_SECONDS + BADGE_STAGGER_SECONDS * static_cast<f32_t>(m_iBadgeCuesPlayed))
	{
		Play_Cue(CUE_BADGE[m_iBadgeCuesPlayed % _countof(CUE_BADGE)]);
		++m_iBadgeCuesPlayed;
	}

	const f32_t fBadgeEffectStart = BADGE_DELAY_SECONDS + BADGE_STAGGER_SECONDS * static_cast<f32_t>(iMvpBadges);

	if (!m_bBadgeEffectStarted && 0u < iMvpBadges && m_fElapsedSeconds >= fBadgeEffectStart)
	{
		const f32_t fRowLeft =
			MVP_MEDAL_CENTER_LOCAL_X - MVP_MEDAL_PITCH_LOCAL * (static_cast<f32_t>(iMvpBadges) - 1.f) * 0.5f;

		for (size_t i = 0; i < iMvpBadges; ++i)
		{
			char szSlotId[64] = {};
			(void)sprintf_s(szSlotId, "MvpResult_BadgeEffect_%zu", i);

			/* The effect's own coordinates are relative to the badge item's origin,
			   which is the icon's top-left. */
			const f32_t fCenterLocalX = fRowLeft + MVP_MEDAL_PITCH_LOCAL * static_cast<f32_t>(i);

			m_pView->Set_SlotPosition(
				szSlotId,
				CanvasX(fCenterLocalX - MEDAL_ICON_LOCAL_MVP * 0.5f),
				CanvasY(MVP_MEDAL_CENTER_LOCAL_Y - MEDAL_ICON_LOCAL_MVP * 0.5f));
			m_pView->Set_SlotVisible(szSlotId, true);
			m_pView->Play_KeyframeAnimation(szSlotId, "play");
		}

		m_bBadgeEffectStarted = true;
	}

	/* The MVP render area slides left while it is already opaque. */
	const f32_t fSlide = Ramp(fFrame, MAIN_BG_SLIDE_START, MAIN_BG_SLIDE_END);
	const f32_t fMainLocalX = MAIN_BG_FROM_LOCAL_X + (MAIN_BG_TO_LOCAL_X - MAIN_BG_FROM_LOCAL_X) * fSlide;
	f32_t fSlotX = 0.f, fSlotY = 0.f, fSlotW = 0.f, fSlotH = 0.f;

	if (m_pView->Get_SlotRect("MvpResult_MainBackground", fSlotX, fSlotY, fSlotW, fSlotH))
	{
		m_pView->Set_SlotPosition("MvpResult_MainBackground", CanvasX(fMainLocalX), fSlotY);
	}

	/* Multiplier, not Set_SlotAlpha: that one rewrites the tint to white and drops the
	   authored colour. */
	m_pView->Set_SlotTintMultiplier(
		"MvpResult_MainBackground",
		float4_t(1.f, 1.f, 1.f, Ramp(fFrame, MAIN_BG_FADE_START, MAIN_BG_FADE_END) * MAIN_BG_HOLD_ALPHA));
	/* The content-name flash is a one-shot that only belongs on screen from its own
	   frame; leaving the slot visible parks it on its last frame until then. */
	m_pView->Set_SlotVisible("MvpResult_SuccessBurst", fFrame >= SUCCESS_BURST_FRAME);

	for (size_t i = 0; i < PARTY_COLUMN_COUNT; ++i)
	{
		const f32_t fT = Ramp(fFrame, PARTY_IN_START[i], PARTY_IN_END[i]);
		const f32_t fAlpha = (i < m_Data.Party.size()) ? fT : 0.f;

		/* Absolute, never relative: Get_SlotRect reads back what this function
		   already wrote, so adding the offset every frame would drift. */
		const f32_t fRiseCanvas = CanvasY(PARTY_RISE_LOCAL * (1.f - fT));

		for (size_t k = 0; k < PARTY_SLOTS_PER_COLUMN; ++k)
		{
			const AUTHORED_SLOT& Authored = m_PartyAuthored[i * PARTY_SLOTS_PER_COLUMN + k];

			// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
			if (Authored.strId.empty())
			{
				continue;
			}

			m_pView->Set_SlotTintMultiplier(Authored.strId, float4_t(1.f, 1.f, 1.f, fAlpha));
			m_pView->Set_SlotPosition(Authored.strId, Authored.fX, Authored.fY + fRiseCanvas);
		}
	}
}

// MVP 무대 슬롯마다 유효한 캐릭터를 찾아 중복 없이 축하 애니메이션과 무기 표시를 적용한다.
void CMvpResultView::Drive_StageCelebration()
{
	const CCharacter* pDriven[STAGE_SLOT_COUNT] = {};
	size_t iDriven = 0u;

	for (size_t i = 0; i < STAGE_SLOT_COUNT; ++i)
	{
		const shared_ptr<CCharacter> pCharacter = m_pStageCharacter[i].lock();

		// 판단 1. pCharacter의 멤버 Set_Animation에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == pCharacter)
		{
			continue;
		}

		if (pDriven + iDriven != std::find(pDriven, pDriven + iDriven, pCharacter.get()))
		{
			continue;
		}

		pDriven[iDriven++] = pCharacter.get();
		pCharacter->Set_Animation(STAGE_CELEBRATION_CLIP, true);
		/* Retail poses all four winners unarmed -- none of them holds a weapon on
		   the award page -- while keeping the gear they cleared in. */
		pCharacter->Set_WeaponPartsVisible(false);
	}
}

// 호출 위치 · CMvpResultView::Show
// Resolved가 비어 있는 경우 이 단계에서 반환한다. 입력 pRelativePath를 CRuntimeAssetRoot::Resolve에 전달한다.
void CMvpResultView::Play_Cue(const wchar_t* const pRelativePath)
{
	const filesystem::path Resolved = CRuntimeAssetRoot::Resolve(pRelativePath);

	if (Resolved.empty())
	{
		return;
	}

	CGameInstance::Get().Play_Sound(Resolved.wstring(), 1.f);
}

bool_t CMvpResultView::Poll_ExitRequest()
{
	/* A full-screen modal owns the pointer for the frame, so a click that lands on
	the page never also reaches the arena underneath. */
	CUIInputRouter& Router = CUIInputRouter::Get();
	Router.Claim_Mouse_This_Frame();

	const f32_t fWidth = EXIT_HIT_WIDTH_LOCAL * STAGE_TO_CANVAS;
	const f32_t fHeight = EXIT_HIT_HEIGHT_LOCAL * STAGE_TO_CANVAS;
	const f32_t fX = CanvasX(EXIT_LABEL_RIGHT_LOCAL_X) - fWidth;
	const f32_t fY = CanvasY(EXIT_LABEL_CENTER_LOCAL_Y) - fHeight * 0.5f;
	const bool_t bClicked = Router.Is_Clicked(
		fX,
		fY,
		fWidth,
		fHeight,
		static_cast<f32_t>(m_pView->Get_ResolutionWidth()),
		static_cast<f32_t>(m_pView->Get_ResolutionHeight()));

	const bool_t bEscapeDown = 0 != (CGameInstance::Get().Get_DIKeyState(DIK_ESCAPE) & 0x80);

	const bool_t bEscapePressed = bEscapeDown && !m_bEscapeDownLastFrame;

	m_bEscapeDownLastFrame = bEscapeDown;

	return bClicked || bEscapePressed;
}

// 호출 위치 · CMvpResultView::Render_MvpSide
// strText가 비어 있는 경우 이 단계에서 반환한다. 입력 pFontTag와 fLineSpacingPx, fGlyphScale를 UILabelFont::Resolve_LatinDisplay에 전달한다.
void CMvpResultView::Draw_Label(
	const wchar_t* const pFontTag,
	const wstring_t& strText,
	const f32_t fCenterX,
	const f32_t fCenterY,
	const f32_t fFontPx,
	const float2_t& vOrigin,
	const fvector_t vColor,
	const bool_t bLatinDisplay) const
{
	if (strText.empty())
	{
		return;
	}

	/* Same convention as CRaidHUDPresenter::Render_RaidClearText: authored 1280x720 coords are
	stretched per axis, while the glyph scale follows the smaller of the two so text
	never distorts. */
	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewport.x / 1280.f;
	const f32_t fScaleY = vViewport.y / 720.f;
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);

	/* Every label on this page used to be one family atlas resampled to size, which is
	why the small white rows turned to mush (16pt off a 42px bake is a 0.38x minify with
	no mips) and the 110pt title looked like a blown-up image (3.4x magnify off a 27px
	glyph). UILabelFont picks the variant baked nearest the on-screen line spacing and
	draws it 1:1 when one matches. */
	f32_t fGlyphScale = 1.f;
	const f32_t fLineSpacingPx = fFontPx * fUiScale;
	const wstring_t strFont = bLatinDisplay ? UILabelFont::Resolve_LatinDisplay(pFontTag, fLineSpacingPx, fGlyphScale)
											: UILabelFont::Resolve(pFontTag, fLineSpacingPx, fGlyphScale);

	/* CCustomFont::Draw calls SpriteBatch::Begin() with no blend state, so DirectXTK
	uses its premultiplied CommonStates::AlphaBlend (SrcBlend ONE). A straight
	(rgb, a) colour would draw at full strength no matter what a is -- the whole page
	of labels would sit there from frame one. Premultiply so the fade actually fades. */
	const f32_t fAlpha = XMVectorGetW(vColor);
	const fvector_t vPremultiplied = XMVectorSetW(XMVectorScale(vColor, fAlpha), fAlpha);

	if (fAlpha <= 0.f)
	{
		return;
	}

	CGameInstance::Get().Draw_Text(
		strFont,
		strText.c_str(),
		float2_t(fCenterX * fScaleX, fCenterY * fScaleY),
		vPremultiplied,
		0.f,
		vOrigin,
		fGlyphScale);
}
NS_END

/* The headline is one centred line made of differently coloured pieces, so it
cannot go through Draw_Label: the whole line has to be measured first to find
where it starts, then each run drawn left to right from there. */
NS_BEGIN(Client)
// 직접 호출 · CLevel_KoukuSaydonArena::Update_RaidProgress(Level_KoukuSaydonArena.cpp)
// pCharacter 입력으로 계산한 값을 m_pStageCharacter[iSlot]에 저장해 다음 처리에서 사용한다.
void CMvpResultView::Set_StageCharacter(const size_t iSlot, const shared_ptr<CCharacter>& pCharacter)
{
	if (iSlot < STAGE_SLOT_COUNT)
	{
		m_pStageCharacter[iSlot] = pCharacter;
	}
}

// m_bVisible 조건이 꺼진 경우 이 단계에서 반환한다. m_pView->Set_SlotRect에 Slot.szPlayerSlotId, fWidth, fHeight를 인자로 전달한다.
void CMvpResultView::Render_Portraits()
{
	if (!m_bVisible)
	{
		return;
	}

	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	if (vViewport.x <= 0.f || vViewport.y <= 0.f)
	{
		return;
	}

	const f32_t fFrame = m_fElapsedSeconds * CMvpAwardCatalog::Get().Get_StageRevealFrameRate();

	for (size_t i = 0; i < STAGE_SLOT_COUNT; ++i)
	{
		const STAGE_SLOT& Slot = STAGE_SLOTS[i];
		const shared_ptr<CCharacter> pCharacter = m_pStageCharacter[i].lock();

		if (nullptr == pCharacter)
		{
			m_pView->Set_SlotVisible(Slot.szPlayerSlotId, false);
			continue;
		}

		/* mvp.gfx reveals the four panels one at a time -- the winner fades up and
		   slides in, then each column follows about a sixth of a second apart -- so
		   the character rides its panel's authored curve instead of appearing with
		   the others the instant the page opens. */
		f32_t fRevealAlpha = 1.f, fRevealX = 0.f, fRevealY = 0.f;
		(void)CMvpAwardCatalog::Get().Sample_StageReveal(i, fFrame, fRevealAlpha, fRevealX, fRevealY);

		if (fRevealAlpha <= 0.f)
		{
			m_pView->Set_SlotVisible(Slot.szPlayerSlotId, false);
			continue;
		}

		/* The character rides the backdrop: same rect, same slide, drawn over it.
		   The target is that rect in real pixels, so nothing is stretched and the
		   narrow columns do not pay for a wide one. */
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pView->Get_SlotRect(Slot.szBackdropSlotId, fX, fY, fWidth, fHeight) || fWidth <= 0.f || fHeight <= 0.f)
		{
			continue;
		}

		const uint32_t iWidth = static_cast<uint32_t>(fWidth * vViewport.x / m_pView->Get_ResolutionWidth());
		const uint32_t iHeight = static_cast<uint32_t>(fHeight * vViewport.y / m_pView->Get_ResolutionHeight());

		if (0u == iWidth || 0u == iHeight)
		{
			continue;
		}

		if (nullptr == m_pStagePortrait[i])
		{
			m_pStagePortrait[i] = std::make_unique<CCharacterPortraitRenderer>(m_pStageDevice, m_pStageContext);
		}

		CCharacterPortraitRenderer::CAMERA Camera{};
		Camera.fDistance = Slot.fCameraMetres;
		Camera.fEyeHeight = STAGE_EYE_HEIGHT + Slot.fHeightOffset;
		Camera.fLookHeight = STAGE_LOOK_HEIGHT + Slot.fHeightOffset;
		Camera.fFovDegrees = STAGE_FOV_DEGREES;

		const HRESULT hResult = m_pStagePortrait[i]->Render(pCharacter, iWidth, iHeight, Camera, 0u, 0u);

		if (S_OK != hResult)
		{
			m_pView->Set_SlotVisible(Slot.szPlayerSlotId, false);
			continue;
		}

		/* The layout authors this slot between the panel backdrops and
		   MvpResult_Frame_Above, which is the only way it draws under the frame's
		   upper layers: sprites are layer objects rendered in creation order, so a
		   slot made here would sit on top of everything no matter where it went in
		   the slot list. This call is the fallback for an older layout document --
		   it no-ops whenever the authored slot exists, and the SRV below is what
		   either version actually draws. */
		m_pView
			->Ensure_RuntimeSlot(Slot.szPlayerSlotId, fX, fY, fWidth, fHeight, "UI/MVP/MvpResult_MainBackground.png");
		m_pView->Set_SlotRect(Slot.szPlayerSlotId, fX + fRevealX, fY + fRevealY, fWidth, fHeight);
		m_pView->Set_SlotTintMultiplier(Slot.szPlayerSlotId, float4_t(1.f, 1.f, 1.f, fRevealAlpha));
		m_pView->Set_SlotTextureSRV(Slot.szPlayerSlotId, m_pStagePortrait[i]->Get_SRV());
		m_pView->Set_SlotVisible(Slot.szPlayerSlotId, true);
	}
}

void CMvpResultView::Render()
{
	// 판단 1. m_bVisible 조건이 꺼진 경우 이 단계에서 반환한다. Render_PartyColumn에 i를 인자로 전달한다.
	if (!m_bVisible)
	{
		return;
	}

	Render_MvpSide();

	for (size_t i = 0; i < m_Data.Party.size(); ++i)
	{
		Render_PartyColumn(i);
	}
}

// 호출 위치 · CMvpResultView::Render_MvpSide
// m_Data.ContentName가 비어 있는 경우 또는 fAlpha 값이 0.f 이하인 경우 이 단계에서 반환한다. UILabelFont::Resolve에 FONT_YOON, fGlyphScale를 인자로 전달한다.
void CMvpResultView::Draw_ContentName(
	const f32_t fCenterX, const f32_t fCenterY, const f32_t fFontPx, const f32_t fAlpha) const
{
	if (m_Data.ContentName.empty() || fAlpha <= 0.f)
	{
		return;
	}

	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewport.x / 1280.f;
	const f32_t fScaleY = vViewport.y / 720.f;
	const f32_t fUiScale = (std::min)(fScaleX, fScaleY);

	f32_t fGlyphScale = 1.f;
	const wstring_t strFont = UILabelFont::Resolve(FONT_YOON, fFontPx * fUiScale, fGlyphScale);

	/* One space of separation between pieces, the way the retail string reads. */
	const wstring_t strGap = TEXT(" ");
	const f32_t fGapWidth = CGameInstance::Get().Measure_Text(strFont, strGap.c_str()).x * fGlyphScale;

	f32_t fTotalWidth = 0.f;

	for (size_t i = 0; i < m_Data.ContentName.size(); ++i)
	{
		if (m_Data.ContentName[i].strText.empty())
		{
			continue;
		}

		if (fTotalWidth > 0.f)
		{
			fTotalWidth += fGapWidth;
		}

		fTotalWidth +=
			CGameInstance::Get().Measure_Text(strFont, m_Data.ContentName[i].strText.c_str()).x * fGlyphScale;
	}

	f32_t fPenX = fCenterX * fScaleX - fTotalWidth * 0.5f;
	const f32_t fPenY = fCenterY * fScaleY;
	bool_t bFirst = true;

	// 판단 1. m_Data.ContentName에는 개별 적용 대상이 들어 있다. Draw_Text 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const MVP_TEXT_RUN& Run : m_Data.ContentName)
	{
		if (Run.strText.empty())
		{
			continue;
		}

		if (!bFirst)
		{
			fPenX += fGapWidth;
		}

		bFirst = false;

		const fvector_t vColor = XMVectorSet(Run.vColor.x, Run.vColor.y, Run.vColor.z, fAlpha);
		const fvector_t vPremultiplied = XMVectorSetW(XMVectorScale(vColor, fAlpha), fAlpha);
		CGameInstance::Get().Draw_Text(
			strFont,
			Run.strText.c_str(),
			float2_t(fPenX, fPenY),
			vPremultiplied,
			0.f,
			float2_t(0.f, 0.5f),
			fGlyphScale);
		fPenX += CGameInstance::Get().Measure_Text(strFont, Run.strText.c_str()).x * fGlyphScale;
	}
}

// Render_ClassEmblem에 m_Data.Mvp.Emblem, "Mvp", m_Data.Mvp.Emblem.strBigAsset를 인자로 전달한다.
void CMvpResultView::Render_MvpSide() const
{
	const f32_t fFrame = (std::min)(m_fElapsedSeconds * MOVIE_FPS, INTRO_FRAMES);
	const f32_t fPlateAlpha = Ramp(fFrame, 93.f, 108.f);
	const f32_t fStatAlpha = Ramp(fFrame, STAT_IN_START, STAT_IN_END);
	const float2_t vCenter(0.5f, 0.5f);
	const float2_t vTopLeft(0.f, 0.f);

	/* The class watermark sits behind everything on this side: classMc is placed
	   at depth 194 with alphaMultTerm 0 and stepped up one keyframe at a time
	   until its colorTransform is dropped, which is full opacity. */
	{
		const CMvpAwardCatalog::EMBLEM_PLACEMENT& Placement = CMvpAwardCatalog::Get().Get_EmblemPlacement();

		const f32_t fEmblemAlpha = Ramp(fFrame, Placement.fBigFadeInStartFrame, Placement.fBigFadeInEndFrame);

		Render_ClassEmblem(
			m_Data.Mvp.Emblem,
			"Mvp",
			m_Data.Mvp.Emblem.strBigAsset,
			Placement.fBigStageX + m_Data.Mvp.Emblem.fOffsetX,
			Placement.fBigStageY + m_Data.Mvp.Emblem.fOffsetY,
			m_Data.Mvp.Emblem.fWidth,
			m_Data.Mvp.Emblem.fHeight,
			fEmblemAlpha);
	}

	/* The window's own headline, "MVP" (sys.mvp.main_title). */
	Draw_Label(
		FONT_YOON,
		TEXT("MVP"),
		CanvasX(MVP_TITLE_CENTER_LOCAL_X),
		CanvasY(MVP_TITLE_CENTER_LOCAL_Y),
		CanvasPt(110.f),
		vCenter,
		XMVectorSetW(COLOR_WHITE, fPlateAlpha),
		true);

	/* contentNameTF and characterNameTF are host-substituted SimpleLabels, but their
	size and alignment are not lost with the symbol: MvpResultFrame's generated
	__setProp_* blocks carry them.
	  contentNameTF    size 24, color 0xFFFFFF, align centre / centre
	  characterNameTF  size 32, color 0xFFFFFF, align centre / top
	alignHorizontal "center" makes each PlaceObject translate that label's own box
	centre, so the two sit on their own x rather than a shared axis. */
	Draw_ContentName(
		CanvasX(MVP_CONTENT_LOCAL_X),
		CanvasY(MVP_CONTENT_LOCAL_Y),
		CanvasPt(MVP_CONTENT_POINTS),
		fPlateAlpha);
	/* alignVertical "top": this translate is the box top, not its middle. */
	Draw_Label(
		FONT_YOON,
		m_Data.Mvp.strCharacterName,
		CanvasX(MVP_NAME_LOCAL_X),
		CanvasY(MVP_NAME_LOCAL_Y),
		CanvasPt(MVP_NAME_POINTS),
		float2_t(0.5f, 0.f),
		XMVectorSetW(COLOR_WHITE, fPlateAlpha));

	/* sys.mvp.button_confirm, on confirmBtn's right-aligned field. */
	Draw_Label(
		FONT_YOON,
		EXIT_LABEL,
		CanvasX(EXIT_LABEL_RIGHT_LOCAL_X),
		CanvasY(EXIT_LABEL_CENTER_LOCAL_Y),
		CanvasPt(20.f),
		float2_t(1.f, 0.5f),
		XMVectorSetW(COLOR_WHITE, fPlateAlpha));

	/* guildNameTF and serverNameTF are authored on boxes that overlap by design in
	the source (both centre on local x 800, y 782 and 791). */
	Draw_Label(
		FONT_YG760,
		m_Data.Mvp.strGuildName,
		CanvasX(MVP_GUILD_CENTER_LOCAL_X),
		CanvasY(MVP_GUILD_CENTER_LOCAL_Y),
		CanvasPt(20.f),
		vCenter,
		XMVectorSetW(COLOR_GUILD, fPlateAlpha));

	const size_t iStatCount = (std::min)(m_Data.Mvp.Stats.size(), MVP_STAT_COUNT);

	for (size_t i = 0; i < iStatCount; ++i)
	{
		const MVP_RESULT_STAT& Stat = m_Data.Mvp.Stats[i];
		const f32_t fCenterLocalX = MVP_STAT_LOCAL_X[i] + MVP_STAT_CENTER_DX;

		Draw_Label(
			FONT_YOON,
			Stat.strTitle,
			CanvasX(fCenterLocalX),
			CanvasY(MVP_STAT_LOCAL_Y + MVP_STAT_TITLE_DY),
			CanvasPt(24.f),
			vCenter,
			XMVectorSetW(COLOR_TITLE, fStatAlpha));
		Draw_Label(
			FONT_YG760,
			Stat.strDescription,
			CanvasX(fCenterLocalX),
			CanvasY(MVP_STAT_LOCAL_Y + MVP_STAT_DESC_DY),
			CanvasPt(16.f),
			vCenter,
			XMVectorSetW(COLOR_WHITE, fStatAlpha));
		Draw_Label(
			FONT_YOON,
			Stat.strValue,
			CanvasX(fCenterLocalX),
			CanvasY(MVP_STAT_LOCAL_Y + MVP_STAT_VALUE_DY),
			CanvasPt(44.f),
			vCenter,
			XMVectorSetW(COLOR_WHITE, fStatAlpha),
			true);
	}

	Render_Medals(
		m_Data.Mvp.Medals,
		"Mvp",
		MVP_MEDAL_CENTER_LOCAL_X,
		MVP_MEDAL_CENTER_LOCAL_Y,
		MVP_MEDAL_PITCH_LOCAL,
		MEDAL_ICON_LOCAL_MVP,
		MVP_MEDAL_MAX,
		true);
}

// 호출 위치 · CMvpResultView::Render
// iColumn 값이 PARTY_COLUMN_COUNT 이상인 경우 또는 iColumn 값이 m_Data.Party.size() 이상인 경우 이 단계에서 반환한다. Draw_Label에 FONT_YOON, Entry.strCharacterName, vCenter를 인자로 전달한다.
void CMvpResultView::Render_PartyColumn(const size_t iColumn) const
{
	// 판단 1. iColumn를 m_Data.Party의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (iColumn >= PARTY_COLUMN_COUNT || iColumn >= m_Data.Party.size())
	{
		return;
	}

	const MVP_RESULT_ENTRY& Entry = m_Data.Party[iColumn];
	const f32_t fFrame = (std::min)(m_fElapsedSeconds * MOVIE_FPS, INTRO_FRAMES);
	const f32_t fAlpha = Ramp(fFrame, PARTY_IN_START[iColumn], PARTY_IN_END[iColumn]);
	const f32_t fColumnLocalX = PARTY_LOCAL_X[iColumn];
	const f32_t fRiseLocal = PARTY_RISE_LOCAL * (1.f - fAlpha);
	const float2_t vCenter(0.5f, 0.5f);

	Draw_Label(
		FONT_YOON,
		Entry.strCharacterName,
		CanvasX(fColumnLocalX + PARTY_NAME_CENTER_DX),
		CanvasY(PARTY_NAME_LOCAL_Y + fRiseLocal),
		CanvasPt(22.f),
		vCenter,
		XMVectorSetW(COLOR_WHITE, fAlpha));
	Draw_Label(
		FONT_YG760,
		Entry.strGuildName,
		CanvasX(fColumnLocalX + PARTY_NAME_CENTER_DX),
		CanvasY(PARTY_GUILD_LOCAL_Y + fRiseLocal),
		CanvasPt(14.f),
		vCenter,
		XMVectorSetW(COLOR_GUILD, fAlpha));

	const size_t iStatCount = (std::min)(Entry.Stats.size(), PARTY_STAT_COUNT);

	for (size_t j = 0; j < iStatCount; ++j)
	{
		const MVP_RESULT_STAT& Stat = Entry.Stats[j];
		const f32_t fCenterLocalX = fColumnLocalX + PARTY_STAT_CENTER_DX;

		Draw_Label(
			FONT_YOON,
			Stat.strTitle,
			CanvasX(fCenterLocalX),
			CanvasY(PARTY_STAT_LOCAL_Y[j] + PARTY_STAT_TITLE_DY + fRiseLocal),
			CanvasPt(20.f),
			vCenter,
			XMVectorSetW(COLOR_TITLE, fAlpha));
		Draw_Label(
			FONT_YG760,
			Stat.strDescription,
			CanvasX(fCenterLocalX),
			CanvasY(PARTY_STAT_LOCAL_Y[j] + PARTY_STAT_DESC_DY + fRiseLocal),
			CanvasPt(16.f),
			vCenter,
			XMVectorSetW(COLOR_PARTY_DESC, fAlpha));
	}

	char szOwner[16] = {};
	(void)sprintf_s(szOwner, "Party%zu", iColumn);

	/* The column carries its own classMc at a constant local spot; it has no
	   fade of its own and rides the column's entry motion. */
	{
		const CMvpAwardCatalog::EMBLEM_PLACEMENT& Placement = CMvpAwardCatalog::Get().Get_EmblemPlacement();

		const f32_t fIconLocal = PARTY_CLASS_ICON_LOCAL * Placement.fColumnScale;

		Render_ClassEmblem(
			Entry.Emblem,
			szOwner,
			Entry.Emblem.strSmallAsset,
			fColumnLocalX + Placement.fColumnLocalX,
			Placement.fColumnLocalY + fRiseLocal,
			fIconLocal,
			fIconLocal,
			fAlpha);
	}

	Render_Medals(
		Entry.Medals,
		szOwner,
		fColumnLocalX + PARTY_MEDAL_CENTER_DX,
		PARTY_MEDAL_CENTER_LOCAL_Y + fRiseLocal,
		PARTY_MEDAL_PITCH_LOCAL,
		MEDAL_ICON_LOCAL_PARTY,
		PARTY_MEDAL_MAX,
		false);
}
NS_END

/* One class emblem as a runtime image slot, in the same on-demand way the medal
rows work. The asset is passed in because the two sides use different art off
the same class: the watermark is the big shareimagev2 icon, the column is the
68x68 cell mvp.gfx carries for that class. */
NS_BEGIN(Client)
// 호출 위치 · CMvpResultView::Render_MvpSide
// 직업 문양 에셋을 표시할 런타임 슬롯을 준비하고 위치·크기·투명도를 반영한다. 만든 슬롯 ID를 기록해 이후 표시를 정리할 수 있게 한다.
void CMvpResultView::Render_ClassEmblem(
	const MVP_CLASS_EMBLEM& Emblem,
	const char* const szOwner,
	const wstring_t& strAsset,
	const f32_t fLeftLocalX,
	const f32_t fTopLocalY,
	const f32_t fWidthLocal,
	const f32_t fHeightLocal,
	const f32_t fAlpha) const
{
	if (!Emblem.Is_Valid() || strAsset.empty() || fAlpha <= 0.f)
	{
		return;
	}

	char szSlotId[96] = {};
	(void)sprintf_s(szSlotId, "MvpResult_ClassEmblem_%s_%d", szOwner, Emblem.iClassKey);

	/* Ensure_RuntimeSlot takes the asset id as UTF-8; the document stores it as
	   an ASCII Resources-relative path, so the narrowing is lossless. */
	string strNarrow;
	strNarrow.reserve(strAsset.size());

	// 판단 1. strNarrow에 넣을 값은 strAsset의 각 항목에서 가져온다.
	for (const wchar_t cCharacter : strAsset)
	{
		strNarrow.push_back(static_cast<char_t>(cCharacter));
	}

	m_pView->Ensure_RuntimeSlot(
		szSlotId,
		CanvasX(fLeftLocalX),
		CanvasY(fTopLocalY),
		fWidthLocal * STAGE_TO_CANVAS,
		fHeightLocal * STAGE_TO_CANVAS,
		strNarrow.c_str());
	m_pView->Set_SlotRect(
		szSlotId,
		CanvasX(fLeftLocalX),
		CanvasY(fTopLocalY),
		fWidthLocal * STAGE_TO_CANVAS,
		fHeightLocal * STAGE_TO_CANVAS);
	m_pView->Set_SlotTintMultiplier(szSlotId, float4_t(1.f, 1.f, 1.f, fAlpha));
	m_pView->Set_SlotVisible(szSlotId, true);

	if (m_EmblemSlotIds.end() == std::find(m_EmblemSlotIds.begin(), m_EmblemSlotIds.end(), szSlotId))
	{
		m_EmblemSlotIds.push_back(szSlotId);
	}
}

// 호출 위치 · CMvpResultView::Render_MvpSide
// m_fElapsedSeconds 값이 BADGE_DELAY_SECONDS 미만인 경우 이 단계에서 반환한다.
void CMvpResultView::Render_Medals(
	const vector<int32_t>& Medals,
	const char* const szOwner,
	const f32_t fCenterLocalX,
	const f32_t fCenterLocalY,
	const f32_t fPitchLocal,
	const f32_t fIconLocal,
	const size_t iMaxShown,
	const bool_t bStampIn) const
{
	if (m_fElapsedSeconds < BADGE_DELAY_SECONDS)
	{
		return;
	}

	const size_t iCount = (std::min)(Medals.size(), iMaxShown);

	for (size_t i = 0; i < iCount; ++i)
	{
		const int32_t iMedal = Medals[i];

		if (iMedal < MEDAL_INDEX_MIN || iMedal > MEDAL_INDEX_MAX)
		{
			continue;
		}

		/* The stamp-in. RollingRepositionList's preset 5 reads its numbers out of
		   mvpBadgeList.motionPreset[5] = "...,6,150,0,0.3,0.1,1": start at 6x scale,
		   150 above the resting spot and alpha 0, then TweenMax.to over 0.3s with
		   Back.easeOut, each item delayed by its own index * 0.1s. Only the MVP's
		   items carry it -- MvpResult_BadgeListItem_small has no iconEffect and the
		   party columns just appear. */
		const f32_t fItemStart = BADGE_DELAY_SECONDS + (bStampIn ? BADGE_STAGGER_SECONDS * static_cast<f32_t>(i) : 0.f);
		const f32_t fT = bStampIn ? Ramp(m_fElapsedSeconds, fItemStart, fItemStart + BADGE_TWEEN_SECONDS) : 1.f;

		if (fT <= 0.f)
		{
			continue;
		}

		const f32_t fEased = bStampIn ? Back_EaseOut(fT) : 1.f;
		const f32_t fScale = BADGE_START_SCALE + (1.f - BADGE_START_SCALE) * fEased;
		const f32_t fRiseLocal = -BADGE_START_RISE_LOCAL * (1.f - fEased);

		char szSlotId[96] = {};
		/* The medal number is part of the id, not just the row position: a slot
		   keeps the texture it was created with, so reusing the id across a
		   replay would draw the previous run's medal. */
		(void)sprintf_s(szSlotId, "MvpResult_MedalIcon_%s_%zu_%02d", szOwner, i, iMedal);
		char szTexture[64] = {};
		(void)sprintf_s(szTexture, "UI/MVP/MvpResult_Medal_%02d.png", iMedal);

		const f32_t fRowLeft = fCenterLocalX - fPitchLocal * (static_cast<f32_t>(iCount) - 1.f) * 0.5f;
		const f32_t fSlotCenterLocalX = fRowLeft + fPitchLocal * static_cast<f32_t>(i);
		const f32_t fDrawnLocal = fIconLocal * fScale;
		const f32_t fIconCanvas = fIconLocal * STAGE_TO_CANVAS;

		m_pView->Ensure_RuntimeSlot(
			szSlotId,
			CanvasX(fSlotCenterLocalX - fIconLocal * 0.5f),
			CanvasY(fCenterLocalY - fIconLocal * 0.5f),
			fIconCanvas,
			fIconCanvas,
			szTexture);
		/* Grows about its own centre, so the rect is rewritten every frame rather
		   than only positioned. */
		m_pView->Set_SlotRect(
			szSlotId,
			CanvasX(fSlotCenterLocalX - fDrawnLocal * 0.5f),
			CanvasY(fCenterLocalY + fRiseLocal - fDrawnLocal * 0.5f),
			fDrawnLocal * STAGE_TO_CANVAS,
			fDrawnLocal * STAGE_TO_CANVAS);
		m_pView->Set_SlotTintMultiplier(szSlotId, float4_t(1.f, 1.f, 1.f, fEased));
		m_pView->Set_SlotVisible(szSlotId, true);

		// 판단 1. szSlotId 항목을 m_MedalSlotIds 끝에 추가해 수집한 순서를 보존한다.
		if (m_MedalSlotIds.end() == std::find(m_MedalSlotIds.begin(), m_MedalSlotIds.end(), szSlotId))
		{
			m_MedalSlotIds.push_back(szSlotId);
		}
	}
}
// MVP 결과를 표시할 D3D 장치·컨텍스트와 레이아웃을 보관하고 파티 열마다 대응 슬롯 ID를 연결한다.
// 생성 위치 · CLevel_KoukuSaydonArena::Initialize(Level_KoukuSaydonArena.cpp), CLevel_ValtanArena::Initialize(Level_ValtanArena.cpp)에서 이 형식의 소유 객체를 생성한다.
CMvpResultView::CMvpResultView(
	ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, const uint32_t iGameObjectLevelIndex)
{
	m_pStageDevice = pDevice;
	m_pStageContext = pContext;
	m_pView = std::make_unique<CUILayoutRuntime>(
		pDevice,
		pContext,
		iGameObjectLevelIndex,
		TEXT("Layer_UI"),
		L"UI/MVP/MvpResult_Layout.json");
	m_pView->Set_AllSlotsVisible(false);

	for (size_t i = 0; i < PARTY_COLUMN_COUNT * PARTY_SLOTS_PER_COLUMN; ++i)
	{
		AUTHORED_SLOT& Authored = m_PartyAuthored[i];
		f32_t fW = 0.f, fH = 0.f;

		if (m_pView->Get_SlotRect(PARTY_COLUMN_SLOTS[i], Authored.fX, Authored.fY, fW, fH))
		{
			Authored.strId = PARTY_COLUMN_SLOTS[i];
		}
	}
}
CMvpResultView::~CMvpResultView()
{
}
NS_END
