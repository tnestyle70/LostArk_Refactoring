#pragma once

#include "Level_KoukuSaydonArena.h"
#include "Client_StdDefines.h"
#include "WorldSequenceDocument.h"
#include "WorldSequencePlayer.h"
#include "DataJson.h"
#include "MvpResultView.h"

// 이 Level에서 사용하는 쿠크 아레나의 관문·시퀀스·조명과 카메라 문서 입력을 선언한다.
NS_BEGIN(Client::KoukuArenaPresentation)
/* Three gate icons remain visible; the Server may also expose the Bingo encore. */
inline constexpr uint8_t KOUKU_GATE_COUNT = 3u;

// 카드미로는 방향별 행진을 반복한다. 저장 시간창의 최대 동시 수만 기존 Level
// clone pool에 예약하여 첫 등장과 다음 주기의 CModel/animation 재생성을 함께 막는다.
// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Prepare_CardMazeResources (out에 staged.clones 전달)
bool Collect_CardMazeCloneReservations(
	const CWorldSequenceDocument& document, vector<pair<string, uint32_t>>& out, string& status);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 KoukuArenaPresentation::CinematicShotShowsPlayers
bool_t CinematicShotAllowsGameplay(const string_view shotId);

// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Should_HideCinematicPlayers
bool_t CinematicShotShowsPlayers(const string_view shotId);

inline constexpr const wchar_t* KOUKU_READY_TERRACE_BGM_ASSET_ID =
	L"Sound/KoukuSaton/S_BGM_COMMANDERRAID/bgm_midnightc_ed_m12_ready_terrace_2ndcircus__559227263.wav";

// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_RaidBgm (반환값을 assetId에 저장)
const wchar_t* Resolve_KoukuRaidBgmAsset(
	const bool suppressed,
	const bool readyArea,
	const LostArk::Shared::KOUKUSAYDON_RAID_PHASE phase,
	const string_view gate,
	const uint8_t marioStage,
	const bool maze);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue (반환값을 placement에 저장)
optional<CWorldSequencePlayer::OBJECT_PLACEMENT> WorldPlacementFromCue(
	const LostArk::Shared::S2C_WORLD_SEQUENCE_PLAY& play);

// A Composition cue keeps one owner/clock while the existing World group
// expands into the same independent motions used by the World Object tool.
// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_BeginCompositionWorldPreview (id에 cue.instanceId 전달)
vector<string> CompositionWorldMotions(const CWorldSequenceDocument& document, const string& id);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue (id에 play.strSequenceInstanceId 전달)
void BindCompositionGroupOrigin(
	const CWorldSequenceDocument& document, const string& id, CWorldSequencePlayer::TARGET_SET& targets);

enum class WORLD_EFFECT_PREPARATION
{
	READY,
	PENDING,
	FAILED
};

// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue (id에 play.strSequenceInstanceId 전달)
WORLD_EFFECT_PREPARATION PrepareCompositionWorldEffects(
	const CWorldSequenceDocument& document, const string& id, string& status);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue (id에 play.strSequenceInstanceId 전달)
f32_t CompositionWorldSpan(
	const CWorldSequencePlayer& player, const string& id, const f32_t speed, const uint32_t duration);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue (id에 play.strSequenceInstanceId 전달)
bool_t PrepareCompositionWorld(
	CWorldSequencePlayer& player,
	const string& id,
	const CWorldSequencePlayer::TARGET_SET& targets,
	const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& placement,
	string& status);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Consume_OwnedWorldCue (id에 play.strSequenceInstanceId 전달)
bool_t PlayCompositionWorld(
	CWorldSequencePlayer& player,
	const string& id,
	const CWorldSequencePlayer::TARGET_SET& targets,
	const f32_t speed,
	const float3_t& offset,
	const uint32_t duration,
	const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& placement);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Try_GetCompositionWorldPivot
bool_t CompositionWorldPivot(
	const CWorldSequencePlayer& player,
	const string& id,
	float4x4_t& out,
	const uint32_t emissionIndex = 0u,
	const string& bone = {},
	const bool_t boneRotation = false,
	const string& effectTrackId = {});

// Each arena remembers its own chosen speed for this process session.
extern f32_t g_KoukuSaydonFreeCameraSpeed;

inline constexpr string_view KOUKUSAYDON_AREA_ID = "LV_LUT_MIDNIGHTC_ED";

/* Runtime placement IDs from the authored deploy placements. Rows 1 and 4
	   are the paper stage bridges; rows 2 and 3 are the levers that raise them
	   and stay visible from the first frame. */
inline constexpr array<uint64_t, 2> KOUKUSAYDON_PAPER_BRIDGE_PLACEMENT_IDS = {
	1ull,
	4ull,
};

/* One lever raises exactly one bridge. The authored sequence instances play
	   the lever pull and the bridge unfold, so the level only decides when. */
// Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Request_PaperBridgeUnfold에서 leverPlacementId 값을 읽는다.
struct PAPER_BRIDGE_LINK final
{
	uint64_t leverPlacementId;
	uint64_t bridgePlacementId;
	string_view leverSequenceInstanceId;
	string_view bridgeSequenceInstanceId;
};

inline constexpr array<PAPER_BRIDGE_LINK, 2> KOUKUSAYDON_PAPER_BRIDGE_LINKS = {
	PAPER_BRIDGE_LINK{2ull, 1ull, "world.sequence.instance.3", "world.sequence.instance.1"},
	PAPER_BRIDGE_LINK{3ull, 4ull, "world.sequence.instance.6", "world.sequence.instance.5"},
};

/* Map placement IDs the circus finale raises. They are authored standing so
	   the Map Tool can edit them in place, so the level suppresses them here
	   instead of letting the arena open with the finale already assembled. The
	   paper wall is deliberately absent: it must stand until the sequence
	   topples it. */
inline constexpr array<uint64_t, 22> KOUKUSAYDON_CIRCUS_FINALE_PLACEMENT_IDS = {
	8ull,
	10ull,
	11ull,
	12ull,
	13ull,
	14ull,
	15ull,
	16ull,
	18ull,
	19ull,
	20ull,
	21ull,
	23ull,
	24ull,
	25ull,
	26ull,
	27ull,
	28ull,
	/* The four stage curtains sweep in at the end of the finale, so they
		   stay hidden with the rest instead of framing an empty plaza. */
	33ull,
	35ull,
	38ull,
	39ull,
};

inline constexpr string_view STAGE_MARKER_SCHEMA = "lostark.kouku-stage-markers-runtime";

inline constexpr string_view STAGE_SEMANTIC_STATUS = "SOURCE_LEVEL_ID_ONLY";

inline constexpr string_view CAMERA_SHOT_SCHEMA = "lostark.camera-shots";

inline constexpr size_t CAMERA_SHOT_MAX_COUNT = 128u;

inline constexpr uint32_t CAMERA_SHOT_MAX_BLEND_MS = 10000u;

inline constexpr uint32_t CAMERA_SHOT_MAX_PRIORITY = 1000u;

inline constexpr f32_t CAMERA_SHOT_MAX_HALF_EXTENT = 1000.f;

inline constexpr f32_t CAMERA_SHOT_MAX_COORDINATE = 100000.f;

/* A shot is released only once the Character stands this far outside its
	   box, so walking the boundary cannot flip the camera every frame. */
inline constexpr f32_t CAMERA_SHOT_EXIT_MARGIN = 0.5f;

/* A cue longer than the cutscene it rides is authoring nonsense, and a
	   key list longer than this is past what one shot can be read as. */
inline constexpr uint32_t CAMERA_TRACK_MAX_DURATION_MS = 120000u;

inline constexpr size_t CAMERA_TRACK_MAX_KEYFRAMES = 4096u;

inline constexpr f32_t CAMERA_TRACK_MIN_LOOK_DISTANCE = 0.01f;

/* Distinct from the Bern and Valtan cinematic owners so the engine's
	   single-owner override never confuses this arena with theirs. */
inline constexpr uint64_t KOUKUSAYDON_CAMERA_SHOT_OWNER_ID = 0x4B414B554C534854ull;

/* The framing the telescope owner holds while the card maze runs; it
	   follows the Server role rather than a box or a sequence. */
inline constexpr const char* CARD_MAZE_TELESCOPE_SHOT_ID = "cardmaze.telescope";

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Submit_MapLightFrame (반환값을 marioLighting에 저장)
bool_t Is_LocalMarioLightingActive();

bool Is_SequenceSoundAudience(const string& instanceId);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Find_ActiveCameraShot (instanceId에 shot.strSequenceInstanceId 전달)
bool_t Is_SequenceCameraAudience(const string_view instanceId, const uint8_t localMarioStage);

/* The pop-up book cutscene and the boss prop it stages. The boss is
	   presentation only, so it leaves the arena when this sequence ends. */
inline constexpr const char* KOUKUSAYDON_CUTSCENE_SEQUENCE_ID = "world.sequence.instance.original_kouku";

inline constexpr uint64_t KOUKUSAYDON_CUTSCENE_BOSS_PLACEMENT_ID = 5ull;

inline constexpr uint64_t KOUKUSAYDON_CUTSCENE_BOOK_PLACEMENT_ID = 7ull;

/* The card maze telescope visual and the Server clown box archetype that
	   must be broken before it appears (original triggers 2201/2202). */
inline constexpr uint64_t KOUKUSAYDON_CARD_MAZE_TELESCOPE_PLACEMENT_ID = 8ull;

inline constexpr const char* CARD_MAZE_CLOWN_BOX_ARCHETYPE_ID = "MONSTER_KOUKU_CLOWN_BOX";

/* Every instance whose id starts with this belongs to the same show. */
inline constexpr const char* KOUKUSAYDON_CUTSCENE_INSTANCE_PREFIX = "world.sequence.instance.original_";

/* The unfolding copy of the tent. These placements are hidden while the
	   arena stands and take over for the length of the cutscene. */
inline constexpr uint64_t KOUKUSAYDON_CUTSCENE_SET_FIRST_ID = 41ull;

inline constexpr uint64_t KOUKUSAYDON_CUTSCENE_SET_END_ID = 300ull;

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_BeginCompositionWorldPreview
bool_t Is_PopupBookHoldInstance(const WORLD_SEQUENCE_INSTANCE& instance);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Submit_MapLightFrame
bool_t Same_MapLightSource(const CMapLightDocument& a, const CMapLightDocument& b);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 KoukuArenaPresentation::Prepare_GateMapLights
// staged의 값을 출력 참조 result로 옮긴다.
bool_t Prepare_PopupMapLights(
	const CMapLightDocument& source,
	shared_ptr<CMapLightPresentationRuntime>& result,
	string& status,
	const bool_t sourceOnly = false);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_ActivateGate
// staged의 값을 출력 참조 result로 옮긴다.
bool_t Prepare_GateMapLights(
	const CMapLightDocument& source,
	const size_t gateIndex,
	shared_ptr<CMapLightPresentationRuntime>& result,
	string& status,
	const bool_t sourceOnly = false);

/* The follow camera this level installs. Reused when a shot hands the
	   camera back so the released pose matches the follow pose exactly. */

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 KoukuArenaPresentation::Read_CameraTrack (type에 Client::DATA_JSON_TYPE::STRING 전달)
const Client::DATA_JSON_VALUE* Required(
	const Client::DATA_JSON_VALUE& object, const char* name, const Client::DATA_JSON_TYPE type);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 KoukuArenaPresentation::Read_CameraTrack
bool Has_ExactProperties(const Client::DATA_JSON_VALUE& object, const std::initializer_list<string_view> names);

/* The shot object carries optional blocks. Counting the required names
	   and allowing only the known optional ones rejects unknown properties
	   just as strictly as one exact list per combination would. */
// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 KoukuArenaPresentation::Read_CameraTrack
bool Has_ShotProperties(
	const Client::DATA_JSON_VALUE& object,
	const std::initializer_list<string_view> required,
	const std::initializer_list<string_view> optional);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Debug_BeginCompositionWorldPreview (value에 cue.occurrenceId 전달)
bool Is_StableId(const string_view value);

// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Load_StageMarkers
bool Is_DisplayText(const string_view value);

// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Load_CameraShots (반환값을 path에 저장)
std::filesystem::path Find_CameraShotDocument();

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 KoukuArenaPresentation::Read_CameraTrack (out에 keyframe.vEye 전달)
bool Read_Float3(const Client::DATA_JSON_VALUE* value, const f32_t limit, float3_t& out);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Parse_CameraShots (out에 shot.iBlendInMs 전달)
bool Read_Uint(const Client::DATA_JSON_VALUE* value, const uint32_t maximum, uint32_t& out);

/* Same yawed box test the Server applies to trigger boxes, so a shot
	   authored with the trigger tools covers the ground it appears to. */
// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Parse_CameraShots (shotId에 shot.strShotId 전달)
bool Read_CameraTrack(
	const Client::DATA_JSON_VALUE& value,
	const string& shotId,
	Client::VALTAN_CINEMATIC_CAMERA_CUE& outCue,
	string& outStatus);

// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Find_ActiveCameraShot
bool Contains_CameraShot(
	const Client::CLevel_KoukuSaydonArena::KOUKU_CAMERA_SHOT& shot, const float3_t& position, const f32_t margin);

// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_CameraShots (반환값을 eye에 저장)
float3_t Lerp_Float3(const float3_t& from, const float3_t& to, const f32_t t);

// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Load_StageMarkers (반환값을 path에 저장)
std::filesystem::path Find_StageMarkerDocument();

/* KoukuSaydon is a four-player raid -- the award page seats one MVP and three
	   party columns -- so the four-player cutoffs apply. */
inline constexpr int32_t MVP_PARTY_SIZE = 4;

/* EFTable_ZoneEpicGate.GroupId for KoukuSaydon; Valtan is 101, and the
	   headline follows whichever raid is handed in. SecondaryKey 0 on that row is
	   the normal difficulty, 2 the hard one. */
inline constexpr int32_t KOUKU_RAID_GROUP_ID = 103;

inline constexpr const char* KOUKU_DIFFICULTY_ID = "normal";

/* Sample page for the Debug award button when no Server result has arrived. */
// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Show_MvpResult
Client::MVP_RESULT_DATA Build_MvpResultPreviewData(const int32_t iGate);

/* epicgatecommonclear.gfx runs at 40fps and every Set variant is 309 frames, so elapsed
	   seconds * 40 is the Set's own current frame and the keyframe document plays on the
	   same clock. EpicGateCommonClearFrame picks its variant by an integer the client hands
	   it -- result_<ClearNoticeImage> -- and EFTable_ZoneEpicGate gives KoukuSaydon 103,
	   which is epicGateCommanderClearSuccess_Set02, the Set this document was built from. */
inline constexpr f32_t CLEAR_FPS = 40.f;

/* The Set sprite is authored 309 frames and fades itself out over 300..308, but retail
	   never gets there: in the reference capture the clear screen is still at full strength
	   when it is cut outright, and the award page starts in the same instant. Anchoring the
	   capture to the document (its light enters at f108, crest f118, caption f126) puts
	   document frame 1 at capture frame 1038.5 and the cut at capture 1401, i.e. f243.
	   Document-to-document sequencing lives in the client's C++ and is not in the .gfx, so
	   this one number is measured rather than extracted. */
inline constexpr f32_t CLEAR_END_FRAME = 243.f;

// Keep a visual tail while admission waits. At the Server's 5s handoff,
// cinematic suppression yields this UI to the encore's source-5s sample.
inline constexpr f32_t ENCORE_CLEAR_END_FRAME = 320.f;

/* Layer entry, position, size, alpha and tint all live in the keyframe document now,
	   so nothing is listed here. The one thing the document cannot carry is the caption:
	   the clear title is a DefineEditText (char 364, 66pt, scale 1.3 settling to 1.0 over
	   frames 126..136) and text is drawn by CRaidHUDPresenter::Render_RaidClearText from a rect.
	   HUD_RAIDCLEAR_TEXT_RECTS has no alpha field, so the caption is gated on at the frame
	   its own alphaMultTerm leaves 0; its 126..136 scale-in is not reproduced yet. */
inline constexpr f32_t CLEAR_CAPTION_IN_FRAME = 126.f;

/* The document's first 91 frames are empty -- nothing in it has a non-zero alpha
	until the white flash at frame 92 -- so the clear cue waits for that frame too.
	Firing it when the clock starts put the whole 5.77s sound 2.3s ahead of the
	picture. A delay on screen is a delay on the sound. */
inline constexpr f32_t CLEAR_FLASH_IN_FRAME = 92.f;

inline const wchar_t* const CLEAR_CUE = L"Sound/UI/System/sys_raid_success1__457395004.wav";

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Save_CameraShots
// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
std::filesystem::path Camera_AuthoringPath();

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Save_CameraShots
string Camera_JsonText(const DATA_JSON_VALUE& value, const unsigned depth = 0u);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Save_CameraShots
DATA_JSON_VALUE Camera_ShotJson(
	const CLevel_KoukuSaydonArena::KOUKU_CAMERA_SHOT& shot, const DATA_JSON_VALUE* existing);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 KoukuArenaPresentation::Camera_ShotJson (cue에 shot.CameraTrack 전달)
DATA_JSON_VALUE Camera_TrackJson(const VALTAN_CINEMATIC_CAMERA_CUE& cue);

// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Save_CameraShots
string Camera_EmptyDocument();
NS_END
