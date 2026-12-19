#pragma once

#include "Level_ValtanArena.h"
#include "Client_StdDefines.h"

// 이 Level에서 사용하는 발탄 아레나의 기둥·카메라, 레이드 클리어와 보상 표시 기준을 선언한다.
NS_BEGIN(Client::ValtanArenaPresentation)
// Each arena remembers its own chosen speed for this process session.
extern f32_t g_ValtanFreeCameraSpeed;

inline constexpr string_view VALTAN_PILLAR_SET_ID = "encounterprop.valtan.four-pillars";

inline constexpr string_view VALTAN_STAGE_TWO_PLACEMENT_PREFIX = "spawn.valtan.stage02.miniboss.";

inline constexpr string_view VALTAN_STAGE_TWO_ARCHETYPE_ID = "MINIBOSS_LUGARU";

inline constexpr const wchar_t* VALTAN_BGM_M01_ASSET_ID = L"Sound/BGM/Valtan/M01_KeepGoing__992459057.wav";

inline constexpr const wchar_t* VALTAN_BGM_M04_ASSET_ID = L"Sound/BGM/Valtan/M04_KeepGoing2__106505321.wav";

inline constexpr const char* RAID_CLEAR_TEST_MODE_ENV = "LOSTARK_RAID_CLEAR_TEST_MODE";

// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_RaidClear
bool_t Is_RaidClearTestModeEnabled();

inline constexpr array<string_view, 4> VALTAN_PILLAR_SLOT_IDS = {
	"pillar.valtan.slot00", "pillar.valtan.slot01", "pillar.valtan.slot02", "pillar.valtan.slot03"};

/* The Server currently owns the four inner repeatable slots. Keep this
	   slot-to-placement mapping stable when applying an encounter-prop sync. */
/* The stele bursts instead of toppling, so its twelve pieces leave along
	   the full hemisphere around the upward axis rather than the narrow cone a
	   falling wall slab uses. */
inline constexpr f32_t VALTAN_PILLAR_BURST_SPEED_METERS_PER_SECOND = 7.f;

inline constexpr f32_t VALTAN_PILLAR_BURST_GRAVITY_SCALE = 2.f;

inline constexpr f32_t VALTAN_PILLAR_BURST_LIFETIME_SECONDS = 4.f;

inline constexpr array<uint64_t, 4> VALTAN_PILLAR_SLOT_PLACEMENT_IDS = {
	14226635865317864635ull, 14753860598629869201ull, 16421721927631310369ull, 13580356114054111471ull};

/* All eight DEPLOY_ITR_02326 occurrences are encounter props, not permanent
	   arena dressing. Suppress every occurrence before the first rendered frame;
	   later authored trigger work can assign the remaining four stable IDs to
	   their own slots without restoring them at level load. */
inline constexpr array<uint64_t, 8> VALTAN_ALL_PILLAR_PLACEMENT_IDS = {
	9528847514271106184ull,
	13580356114054111471ull,
	14224868475885080166ull,
	14226635865317864635ull,
	14351557328510348857ull,
	14753860598629869201ull,
	16068006371995901944ull,
	16421721927631310369ull};

// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
std::filesystem::path Find_ValtanWorldDataFile(const std::filesystem::path& fileName);

/* A refused level activation drops the player back to the Lobby with the
	   socket already closed, which looks exactly like a dropped connection.
	   Every refusal therefore hands the Lobby the stage that actually said no,
	   not just E_FAIL. */
// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Initialize
HRESULT Report_InitFailure(const char_t* pStage, const string& status);

/* Every slot m_pRaidClearView owns while showing (RaidClear_TitleTextBox is a separate,
	always-Set_SlotVisible(false) marker -- see Update_RaidClear). Shared by Initialize() (hides
	them before this Level's very first Render(), which the engine's activation-frame ordering can
	call before this Level's own first Update() -- otherwise every one of these full-opacity
	default-visible slots, BgFlash included, flashes across the whole screen for that frame) and
	Update_RaidClear's own real per-frame visibility/alpha drive. */
inline constexpr const char* const RAIDCLEAR_FADING_SLOTS[] = {
	"RaidClear_BgFlash",
	"RaidClear_avtive02",
	"RaidClear_CoreShine",
	"RaidClear_particleLooping",
	"RaidClear_particleLighting",
	"RaidClear_lineLeft",
	"RaidClear_lineRight",
	"RaidClear_Emblem",
};

inline constexpr uint64_t TEST_RETRY_INTERVAL_MILLISECONDS = 750u;

inline constexpr uint32_t TEST_MAX_RETRY_COUNT = 3u;

#ifdef _DEBUG

/* This owner is outside the uint32 Server entity range, so a Debug reference
	view can never impersonate the owner of an authoritative cinematic cue. */
inline constexpr uint64_t VALTAN_REFERENCE_CAMERA_OWNER_ID = 0x56414C54414E5246ull;

inline constexpr string_view VALTAN_REFERENCE_PHASE_SOURCE_LEVEL = "DEBUG_REFERENCE_VALTAN_PHASE_SPACEHOLE";

inline constexpr size_t VALTAN_REFERENCE_PHASE_PLACEMENT_COUNT = 3u;

// Level_ValtanArena.cpp의 CLevel_ValtanArena::Begin_ReferenceCamera에서 지역 선언에 쓰는 형식이다.
struct VALTAN_REFERENCE_CAMERA_POSE final
{
	float3_t vEye;
	float3_t vLookAt;
	f32_t fFovYDegrees = 60.f;
};

/* Stable comparison poses for the two supplied references. The top-down
	shot keeps a small Z offset so LookAt never becomes parallel to world-up. */
inline const VALTAN_REFERENCE_CAMERA_POSE VALTAN_REFERENCE_TOP_DOWN = {
	float3_t(156.03f, 132.f, -111.f), float3_t(156.03f, 23.f, -122.06f), 48.f};

inline const VALTAN_REFERENCE_CAMERA_POSE VALTAN_REFERENCE_EXTERIOR = {
	float3_t(156.03f, 96.f, -18.f), float3_t(156.03f, 23.f, -122.06f), 54.f};

#endif

// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Submit_Test
uint64_t Get_TestMonotonicMilliseconds();

// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_TestTransaction (result에 result.eResult 전달)
const char_t* Describe_TestResult(const LostArk::Shared::VALTAN_TEST_RESULT result);

inline constexpr f32_t RAIDCLEAR_REVEAL_SECONDS = 90.f / 40.f;

inline constexpr f32_t RAIDCLEAR_HOLD_SECONDS = 296.f / 40.f;

inline constexpr f32_t RAIDCLEAR_TOTAL_SECONDS = RAIDCLEAR_REVEAL_SECONDS + RAIDCLEAR_HOLD_SECONDS;

/* EFTable_ZoneEpicGate.GroupId 101 = Valtan, gate 1, normal; an eight-player raid
	   takes the eight-player cutoffs. */
inline constexpr int32_t VALTAN_RAID_GROUP_ID = 101;

inline constexpr const char* VALTAN_DIFFICULTY_ID = "normal";

inline constexpr int32_t VALTAN_MVP_PARTY_SIZE = 8;

/* announce.gfx ItemSlotAnnounceListItem (sprite 360) runs at 40 fps. Frames 1..10 bring the
	band, slot frame and icon from alpha 0 to 1 while the band slides 10 stage px right; frames
	1..16 do the same for the text line. The quality row carries no colour transform, so it is up
	from frame 1. Frame 29 dispatches "complete"; the host's `time` then holds the item and
	BaseAnnounceListItem::initComplete fades it out over 0.35 s. The list fades a new item in over
	0.15 s (DefaultAnnounceListCtrl::addListItem). The hold is the one value the movie does not
	carry; 2 s is the project's choice. */
inline constexpr f32_t ITEM_ANNOUNCE_FPS = 40.f;

inline constexpr f32_t ITEM_ANNOUNCE_INTRO_SECONDS = 29.f / ITEM_ANNOUNCE_FPS;

inline constexpr f32_t ITEM_ANNOUNCE_CHROME_IN_FRAMES = 9.f;

inline constexpr f32_t ITEM_ANNOUNCE_TEXT_IN_FRAMES = 15.f;

inline constexpr f32_t ITEM_ANNOUNCE_SLIDE_REF_PX = 10.f * 2.f / 3.f;

inline constexpr f32_t ITEM_ANNOUNCE_HOLD_SECONDS = 2.f;

inline constexpr f32_t ITEM_ANNOUNCE_LIST_FADE_IN_SECONDS = 0.15f;

inline constexpr f32_t ITEM_ANNOUNCE_FADE_OUT_SECONDS = 0.35f;

inline constexpr f32_t ITEM_ANNOUNCE_TOTAL_SECONDS =
	ITEM_ANNOUNCE_INTRO_SECONDS + ITEM_ANNOUNCE_HOLD_SECONDS + ITEM_ANNOUNCE_FADE_OUT_SECONDS;

/* qualityProgress.colorList "cut,frame,colour": the gauge shows the frame of the highest cut
	the value reaches and the value text takes its colour. */
// Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_ItemAnnounce에서 iColor 값을 읽는다.
struct ITEM_ANNOUNCE_QUALITY_TIER
{
	int32_t iCut;
	int32_t iFrame;
	uint32_t iColor;
};

inline constexpr ITEM_ANNOUNCE_QUALITY_TIER ITEM_ANNOUNCE_QUALITY_TIERS[] = {
	{0, 1, 0x686660u},
	{1, 1, 0xff6000u},
	{10, 2, 0xffd200u},
	{30, 3, 0x91fe02u},
	{70, 4, 0x00b5ffu},
	{90, 5, 0xce43fcu},
	{100, 6, 0xfe9600u}};

const ITEM_ANNOUNCE_QUALITY_TIER& Item_AnnounceQualityTier(const int32_t iQuality);

/* Light sweep over the icon: sprite 360 depth 7 (masked by depth 6) lives on frames 10..28;
	build_item_announce_ui.py bakes one image per frame. */
inline constexpr int32_t ITEM_ANNOUNCE_SWEEP_FIRST_FRAME = 10;

inline constexpr int32_t ITEM_ANNOUNCE_SWEEP_LAST_FRAME = 28;

inline constexpr const char* ITEM_ANNOUNCE_ART_SLOTS[] = {
	"ItemAnnounce_Band",
	"ItemAnnounce_SlotFrame",
	"ItemAnnounce_Icon",
	"ItemAnnounce_Sweep",
	"ItemAnnounce_QualityPlate",
	"ItemAnnounce_QualityWell",
	"ItemAnnounce_QualityGauge"};

/* The project keeps no item quality; the announce shows a fixed 70..90 per item id so the
	row reads like retail's and never changes between two pickups of the same item. */
// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_ItemAnnounce (반환값을 iQuality에 저장)
int32_t Item_AnnounceQuality(const string& strItemId);

/* Item grade colours as GameMsg writes them: tooltip / setup-pass / recommendation strings
	colour 고대 #E3C7A1, 유물 #FF6000, 전설 #FE9600, 영웅 #CE43FC, 희귀 #00B5FF, 고급 #91FE02. */
// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_ItemAnnounce
uint32_t Item_GradeRgb(const string& strGrade);

/* Standard Hangul syllable-block final-consonant test (Unicode Hangul Syllables block,
	U+AC00..U+D7A3 = 28 trailing-consonant slots per syllable): (codepoint - 0xAC00) % 28 == 0
	means the syllable has no final consonant. A non-Hangul last character (Latin, digit, ...)
	falls back to "를" -- every real item name here ends in a Hangul syllable, so this only
	matters if a future catalog entry doesn't. */
// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_ItemAnnounce
bool_t Has_HangulFinalConsonant(const wchar_t lastCharacter);

// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_ItemAnnounce (strUtf8에 pDefinition->strDisplayName 전달)
bool_t ConvertUtf8ToWide(const string& strUtf8, wstring& outWide);

#ifdef _DEBUG

inline constexpr array<const char*, 2u> EFFECT_CINEMATIC_ENTRANCE_INSTANCES = {
	"world.sequence.instance.valtan.source-preview.entrance",
	"world.sequence.instance.valtan.source-preview.entrance.colorless"};
#endif
NS_END
