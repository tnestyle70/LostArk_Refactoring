#pragma once

#include "Level_CharacterSelect.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "Loading_MapCatalog.h"

// 이 Level에서 사용하는 캐릭터 선택창의 표시 항목·직업 연출·바닥 미리보기 입력을 선언한다.
NS_BEGIN(Client::CharacterSelectionPresentation)
/* Client/Default/CharacterSelectBrowse.user.log, beside the startup log. */
// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Set_BrowseStage
void Write_BrowseLog(const string& strLine);

inline constexpr f32_t ARENA_INITIAL_TARGET_X = -772.017f;

inline constexpr f32_t ARENA_INITIAL_TARGET_Y = -142.55f;

inline constexpr f32_t ARENA_INITIAL_TARGET_Z = 197.538f;

/* Owner token for the camera presentation override the customizing screen holds. */
inline constexpr uint64_t CUSTOMIZING_CAMERA_OWNER_ID = 0x4355'53544F4D'495Aull;

/* Owner token for the camera override the class-standing step holds. */
inline constexpr uint64_t SHOWCASE_CAMERA_OWNER_ID = 0x5348'4F57'4341'5345ull;

/* Shared standing-view framing. Warlord's lower battle idle uses a closer camera;
	scale eye/look offsets with distance to preserve the root anchor and viewing pitch. */
inline constexpr f32_t SHOWCASE_CAMERA_METRES = 4.6f;

inline constexpr f32_t SHOWCASE_WARLORD_CAMERA_METRES = 4.4f;

inline constexpr f32_t SHOWCASE_EYE_HEIGHT = 1.05f;

inline constexpr f32_t SHOWCASE_LOOK_HEIGHT = 0.95f;

inline constexpr f32_t SHOWCASE_FOV_DEGREES = 30.f;

inline constexpr std::chrono::seconds CONNECTION_TIMEOUT{5};

inline constexpr std::chrono::seconds CLASS_CHANGE_TIMEOUT{5};

inline constexpr std::chrono::seconds ARENA_SPAWN_REQUEST_TIMEOUT{5};

// Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ServerArena에서 pStableId 값을 읽는다.
struct ARENA_SPAWN_OPTION final
{
	const char_t* pLabel = nullptr;
	const char_t* pStableId = nullptr;
	const char_t* pArchetypeId = nullptr;
	bool_t requiresValtanPrewarm = false;
};

inline constexpr array<ARENA_SPAWN_OPTION, 3> ARENA_SPAWN_OPTIONS = {
	ARENA_SPAWN_OPTION{"Monster", "spawn.character-select.monster", "MONSTER_VALTAN_PADD_01", false},
	ARENA_SPAWN_OPTION{"Mid Boss (Lugaru)", "spawn.character-select.miniboss", "MINIBOSS_LUGARU", false},
	ARENA_SPAWN_OPTION{"Valtan", "boss.valtan.character-select.lazy", "BOSS_VALTAN", true}};

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Load_ClassMovieCategories (categoryId에 option.id 전달)
const char* Get_MovieClassForCategory(const string& categoryId);

// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Advance_DeferredClassPresentation (characterClass에 Pending.eCharacterClass 전달)
const char_t* Get_CharacterClassName(const LostArk::Shared::CHARACTER_CLASS_ID characterClass);

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Enter_Stage (반환값을 stageName에 저장)
const char_t* Get_StageName(const LOBBY_STAGE stage);

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Enter_Stage (반환값을 transitionSource에 저장)
const char_t* Get_StageTransitionSource(const LOBBY_STAGE stage);

/* Same fX/fWidth/fHeight ClassList_RowN's own JSON rect was authored with (see
	Update_ClassList) -- Update_ClassList already owns writing that rect back via
	Set_SlotPosition every frame (fY moves with the accordion), so this array stays the single
	source of the constant values instead of a round trip that would just read back what this
	same array already wrote. */
// Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ClassList에서 fHeight·iSupportedClassIndex 값을 읽는다.
struct CLASS_LIST_ENTRY
{
	f32_t fX, fWidth, fHeight;
	size_t iSupportedClassIndex;
	/* "Warlord" etc -- matches ClassSelect_Layout.json's "classes" array and each per-class
		slot's ownerClass, not Get_CharacterClassName()'s display text ("Dimension Master" has a
		space an ownerClass match would never see). */
	const char* pJsonClassName;
	const char* pCategoryLabel;
	const char* pClassLabel;
	/* File under UI/ClassSelect/Common/, or nullptr where no category symbol has been cut
		yet (Specialist(M) -- text-only per an earlier explicit "substitute for now"). Drawn as a
		small square at the row's left edge, not stretched across the row: that stretch (a
		280x48 slot layer scaling a ~76x72 source) was the exact "horizontally squashed symbol"
		this replaces. */
	const char* pCategorySymbolFile;
};

/* No fY here: rows accordion (a click pushes every row below it down by the expanded
	thumbnail's height instead of the thumbnail always drawing in one fixed spot), so each row's
	actual y is only known at update time -- see Update_ClassList's running fRowY. fX/fWidth/
	fHeight still aren't read from the JSON's own ClassList_RowN slots even though those exist
	now (added alongside this migration) -- Update_ClassList already owns writing that rect via
	Set_SlotPosition every frame, so reading it back from the same slot would be a pointless
	round trip through the exact values this array already holds. */
inline constexpr CLASS_LIST_ENTRY CLASS_LIST_ENTRIES[] = {
	{950.f,
	 280.f,
	 48.f,
	 5,
	 "Warlord",
	 "\xec\xa0\x84\xec\x82\xac(\xeb\x82\xa8)",
	 "\xec\x9b\x8c\xeb\xa1\x9c\xeb\x93\x9c",
	 "CategorySymbol_Warrior.png"},
	{950.f,
	 280.f,
	 48.f,
	 2,
	 "Slayer",
	 "\xec\xa0\x84\xec\x82\xac(\xec\x97\xac)",
	 "\xec\x8a\xac\xeb\xa0\x88\xec\x9d\xb4\xec\x96\xb4",
	 "CategorySymbol_WarriorFemale.png"},
	{950.f,
	 280.f,
	 48.f,
	 0,
	 "LanceMaster",
	 "\xeb\xac\xb4\xeb\x8f\x84\xea\xb0\x80(\xec\x97\xac)",
	 "\xec\xb0\xbd\xec\x88\xa0\xec\x82\xac",
	 "CategorySymbol_MartialW.png"},
	{950.f,
	 280.f,
	 48.f,
	 1,
	 "Gunslinger",
	 "\xed\x97\x8c\xed\x84\xb0(\xec\x97\xac)",
	 "\xea\xb1\xb4\xec\x8a\xac\xeb\xa7\x81\xea\xb1\xb0",
	 "CategorySymbol_HunterFemale.png"},
	{950.f,
	 280.f,
	 48.f,
	 3,
	 "Artist",
	 "\xec\x8a\xa4\xed\x8e\x98\xec\x85\x9c\xeb\xa6\xac\xec\x8a\xa4\xed\x8a\xb8(\xec\x97\xac)",
	 "\xeb\x8f\x84\xed\x99\x94\xea\xb0\x80",
	 "CategorySymbol_SpecialistF.png"},
	{950.f,
	 280.f,
	 48.f,
	 4,
	 "DimensionMaster",
	 "\xec\x8a\xa4\xed\x8e\x98\xec\x85\x9c\xeb\xa6\xac\xec\x8a\xa4\xed\x8a\xb8(\xeb\x82\xa8)",
	 "\xec\xb0\xa8\xec\x9b\x90\xec\x88\xa0\xec\x82\xac",
	 "CategorySymbol_Specialist_M.png"},
	{950.f,
	 280.f,
	 48.f,
	 6,
	 "GuardianKnight",
	 "\xea\xb0\x80\xeb\x94\x94\xec\x96\xb8\xeb\x82\x98\xec\x9d\xb4\xed\x8a\xb8",
	 "\xea\xb0\x80\xeb\x94\x94\xec\x96\xb8\xeb\x82\x98\xec\x9d\xb4\xed\x8a\xb8",
	 "CategorySymbol_DragonKnight.png"},
};

inline constexpr f32_t REF_WIDTH = 1280.f;

inline constexpr f32_t REF_HEIGHT = 720.f;

/* <Class>_IdentityDescription's rect ended up identical for every class once LanceMaster/
	Artist/DimensionMaster were lined up on Warlord's values, so one shared rect (rather than
	one per class) drives where this centers each class's identity blurb. */
inline constexpr f32_t IDENTITY_DESC_X = 19.2857151f;

inline constexpr f32_t IDENTITY_DESC_Y = 568.571472f;

inline constexpr f32_t IDENTITY_DESC_WIDTH = 210.f;

inline constexpr f32_t IDENTITY_DESC_LINE_HEIGHT = 18.f;

inline constexpr const char* WARLORD_IDENTITY_DESC[] = {
	"\xec\xa0\x81\xec\x9d\x84\x20\xea\xb3\xb5\xea\xb2\xa9\xed\x95\xb4\x20\xec\x8b\xa4\xeb\x93\x9c\x20\xea\xb2\x8c\xec\x9d\xb4\xec\xa7\x80\xeb\xa5\xbc\x20\xeb\xaa\xa8\xec\x9d\x80\x20\xeb\x92\xa4",
	"\x5a\xed\x82\xa4\xeb\xa1\x9c\x20\xec\x9e\x90\xec\x8b\xa0\xec\x9d\x84\x20\xeb\xb3\xb4\xed\x98\xb8\xed\x95\x98\xea\xb3\xa0\x20\x58\xed\x82\xa4\xeb\xa1\x9c\x20\xed\x8c\x8c\xed\x8b\xb0\xec\x9b\x90\xec\x9d\x84\x20\xec\xa7\x80\xec\xbc\x9c",
	"\xec\xa4\x84\x20\xec\x88\x98\x20\xec\x9e\x88\xec\x8a\xb5\xeb\x8b\x88\xeb\x8b\xa4",
};

inline constexpr const char* LANCEMASTER_IDENTITY_DESC[] = {
	"\x5a\xed\x82\xa4\xeb\xa5\xbc\x20\xec\x82\xac\xec\x9a\xa9\xed\x95\x98\xec\x97\xac\x20\xeb\x82\x9c\xeb\xac\xb4\xec\x99\x80\x20\xec\xa7\x91\xec\xa4\x91\x20\xec\x8a\xa4\xed\x83\xa0\xec\x8a\xa4\xeb\xa1\x9c",
	"\xec\x9e\x90\xec\x9c\xa0\xeb\xa1\xad\xea\xb2\x8c\x20\xeb\xb3\x80\xea\xb2\xbd\xed\x95\xa0\x20\xec\x88\x98\x20\xec\x9e\x88\xea\xb3\xa0\x20\xea\xb2\x8c\xec\x9d\xb4\xec\xa7\x80\xeb\xa5\xbc\x20\xeb\xaa\xa8\xec\x9d\x80",
	"\xed\x9b\x84\x20\xeb\xb3\x80\xea\xb2\xbd\x20\xec\x8b\x9c\x20\xec\xb6\x94\xea\xb0\x80\xed\x9a\xa8\xea\xb3\xbc\xeb\xa5\xbc\x20\xec\x96\xbb\xec\x9d\x84\x20\xec\x88\x98\x20\xec\x9e\x88\xec\x8a\xb5\xeb\x8b\x88\xeb\x8b\xa4\x2e",
};

inline constexpr const char* ARTIST_IDENTITY_DESC[] = {
	"\xec\xa0\x81\xec\x9d\x84\x20\xea\xb3\xb5\xea\xb2\xa9\xed\x95\xb4\x20\xec\xa1\xb0\xed\x99\x94\x20\xea\xb2\x8c\xec\x9d\xb4\xec\xa7\x80\xeb\xa5\xbc\x20\xeb\xaa\xa8\xec\x9d\x80\x20\xeb\x92\xa4\x20\x5a\xed\x82\xa4\xeb\xa1\x9c",
	"\xed\x8c\x8c\xed\x8b\xb0\xec\x9b\x90\xec\x9d\x98\x20\xea\xb3\xb5\xea\xb2\xa9\xeb\xa0\xa5\xec\x9d\x84\x20\xec\xa6\x9d\xea\xb0\x80\xec\x8b\x9c\xed\x82\xa4\xea\xb1\xb0\xeb\x82\x98\x2c\x20\x58\xed\x82\xa4\xeb\xa1\x9c",
	"\xed\x8c\x8c\xed\x8b\xb0\xec\x9b\x90\x20\xed\x95\x9c\x20\xeb\xaa\x85\xec\x9d\x84\x20\xed\x9a\x8c\xeb\xb3\xb5\xec\x8b\x9c\xed\x82\xac\x20\xec\x88\x98\x20\xec\x9e\x88\xec\x8a\xb5\xeb\x8b\x88\xeb\x8b\xa4\x2e",
};

inline constexpr const char* DIMENSIONMASTER_IDENTITY_DESC[] = {
	"\xec\xb0\xa8\xec\x9b\x90\xec\x88\xa0\xec\x82\xac\xec\x9d\x98\x20\xec\x95\x84\xec\x9d\xb4\xeb\x8d\xb4\xed\x8b\xb0\xed\x8b\xb0\xec\x9d\xb8\x20\x27\xec\xb0\xa8\xec\x9b\x90\xec\x8b\x9c\xea\xb3\x84\x27\xeb\x8a\x94\x20\xec\xa0\x81\xec\x97\x90\xea\xb2\x8c",
	"\xec\x8a\xa4\xed\x82\xac\xec\x9d\x84\x20\xec\xa0\x81\xec\xa4\x91\xec\x8b\x9c\xed\x82\xac\x20\xeb\x95\x8c\x20\xeb\xa7\x88\xeb\x8b\xa4\x20\xec\x8b\x9c\xea\xb0\x84\xec\x9d\xb4\x20\xea\xb0\x80\xec\x86\x8d\xeb\x90\xa9\xeb\x8b\x88\xeb\x8b\xa4\x2e",
	"\xec\xb0\xa8\xec\x9b\x90\x20\xec\x8b\x9c\xea\xb3\x84\xeb\x8a\x94\x20\xec\xb0\xa8\xec\x9b\x90\xec\x88\xa0\xec\x82\xac\xea\xb0\x80\x20\xec\x86\x8d\xed\x95\x9c\x20\xec\x8b\x9c\xea\xb0\x84\xea\xb3\xbc\x20\xeb\x8f\x99\xea\xb8\xb0\xed\x99\x94",
	"\xeb\x90\x98\xec\x96\xb4\x20\xec\x9e\x88\xec\x96\xb4\x2c\x20\xec\xb0\xa8\xec\x9b\x90\xec\x8b\x9c\xea\xb3\x84\xec\x9d\x98\x20\xec\x8b\x9c\xea\xb0\x84\xec\x9d\xb4\x20\xeb\xb9\xa0\xeb\xa5\xb4\xea\xb2\x8c\x20\xed\x9d\x90\xeb\xa5\xb4\xeb\xa9\xb4",
	"\xec\xb0\xa8\xec\x9b\x90\xec\x88\xa0\xec\x82\xac\x20\xeb\xb3\xb8\xec\x9d\xb8\x20\xeb\x98\x90\xed\x95\x9c\x20\xea\xb0\x80\xec\x86\x8d\xeb\x90\x98\xeb\x8a\x94\x20\xed\x8a\xb9\xec\xa7\x95\xec\x9d\x84\x20\xea\xb0\x80\xec\xa7\x80\xea\xb3\xa0",
	"\xec\x9e\x88\xec\x8a\xb5\xeb\x8b\x88\xeb\x8b\xa4\x2e",
};

inline constexpr const char* GUARDIANKNIGHT_IDENTITY_DESC[] = {
	"\xec\xa0\x81\xec\x9d\x84\x20\xea\xb3\xb5\xea\xb2\xa9\xed\x95\xb4",
	"\xec\x97\xa0\xeb\xb2\x84\xeb\xa0\x88\xec\x8a\xa4\x20\xec\x98\xa4\xeb\xb8\x8c\x20\xea\xb2\x8c\xec\x9d\xb4\xec\xa7\x80\xeb\xa5\xbc\x20\xed\x9a\x8c\xeb\xb3\xb5\xed\x95\xa9\xeb\x8b\x88\xeb\x8b\xa4\x2e",
	"\xea\xb2\x8c\xec\x9d\xb4\xec\xa7\x80\xea\xb0\x80\x20\xea\xb0\x80\xeb\x93\x9d\x20\xec\xb0\xbc\xec\x9d\x84\x20\xeb\x95\x8c\x20\x5a\xed\x82\xa4\x20\xec\x82\xac\xec\x9a\xa9\x20\xec\x8b\x9c\x2c",
	"\xed\x99\x94\xec\x8b\xa0\x20\xec\x83\x81\xed\x83\x9c\xeb\xa1\x9c\x20\xec\xa0\x84\xed\x99\x98\xeb\x90\x98\xec\x96\xb4",
	"\xeb\x8d\x94\xec\x9a\xb1\x20\xea\xb0\x95\xeb\xa0\xa5\xed\x95\x9c\x20\xea\xb3\xb5\xea\xb2\xa9\xec\x9d\x84\x20\xed\x8d\xbc\xeb\xb6\x93\xec\x8a\xb5\xeb\x8b\x88\xeb\x8b\xa4\x2e",
};

// Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Render_ClassListText에서 iLineCount 값을 읽는다.
struct IDENTITY_DESCRIPTION
{
	const char* pJsonClassName;
	const char* const* ppLines;
	int32_t iLineCount;
};

inline constexpr IDENTITY_DESCRIPTION IDENTITY_DESCRIPTIONS[] = {
	{"Warlord", WARLORD_IDENTITY_DESC, static_cast<int32_t>(std::size(WARLORD_IDENTITY_DESC))},
	{"LanceMaster", LANCEMASTER_IDENTITY_DESC, static_cast<int32_t>(std::size(LANCEMASTER_IDENTITY_DESC))},
	{"Artist", ARTIST_IDENTITY_DESC, static_cast<int32_t>(std::size(ARTIST_IDENTITY_DESC))},
	{"DimensionMaster", DIMENSIONMASTER_IDENTITY_DESC, static_cast<int32_t>(std::size(DIMENSIONMASTER_IDENTITY_DESC))},
	{"GuardianKnight", GUARDIANKNIGHT_IDENTITY_DESC, static_cast<int32_t>(std::size(GUARDIANKNIGHT_IDENTITY_DESC))},
};

// Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Hide_ClassList에서 참조하는 자료형이다.
struct CLASS_OWNED_SLOT final
{
	const char* pSlotId;
	const char* pOwnerClass;
};

/* ClassSelect_Layout.json's own ownerClass-tagged right panel slots -- CHUDRuntimeView's
	Render(strSelectedClass, revision) used to filter these automatically (show if ownerClass ==
	strSelectedClass); CUILayoutRuntime has no such pass, so Update_ClassList applies the same
	filter by hand against this mirror of the JSON's own ownerClass field. Slayer/Gunslinger
	have no slots here at all (never authored) -- selecting either one simply shows none of this,
	same gap as before this migration. Tag_5 only exists for Warlord/Artist (5 tags); LanceMaster/
	DimensionMaster stop at Tag_4. */
inline constexpr CLASS_OWNED_SLOT CLASS_OWNED_SLOTS[] = {
	{"Warlord_DifficultyFill", "Warlord"},
	{"LanceMaster_DifficultyFill", "LanceMaster"},
	{"Artist_DifficultyFill", "Artist"},
	{"DimensionMaster_DifficultyFill", "DimensionMaster"},
	{"Warlord_Tag_1", "Warlord"},
	{"Warlord_Tag_2", "Warlord"},
	{"Warlord_Tag_3", "Warlord"},
	{"Warlord_Tag_4", "Warlord"},
	{"Warlord_Tag_5", "Warlord"},
	{"LanceMaster_Tag_1", "LanceMaster"},
	{"LanceMaster_Tag_2", "LanceMaster"},
	{"LanceMaster_Tag_3", "LanceMaster"},
	{"LanceMaster_Tag_4", "LanceMaster"},
	{"Artist_Tag_1", "Artist"},
	{"Artist_Tag_2", "Artist"},
	{"Artist_Tag_3", "Artist"},
	{"Artist_Tag_4", "Artist"},
	{"Artist_Tag_5", "Artist"},
	{"DimensionMaster_Tag_1", "DimensionMaster"},
	{"DimensionMaster_Tag_2", "DimensionMaster"},
	{"DimensionMaster_Tag_3", "DimensionMaster"},
	{"DimensionMaster_Tag_4", "DimensionMaster"},
	{"Warlord_Illustration", "Warlord"},
	{"Warlord_NameSymbol", "Warlord"},
	{"Warlord_Description", "Warlord"},
	{"Warlord_IdentityID", "Warlord"},
	{"Warlord_IdentityDescription", "Warlord"},
	{"LanceMaster_Illustration", "LanceMaster"},
	{"LanceMaster_NameSymbol", "LanceMaster"},
	{"LanceMaster_Description", "LanceMaster"},
	{"LanceMaster_IdentityID", "LanceMaster"},
	{"LanceMaster_IdentityDescription", "LanceMaster"},
	{"Artist_Illustration", "Artist"},
	{"Artist_NameSymbol", "Artist"},
	{"Artist_Description", "Artist"},
	{"Artist_IdentityID", "Artist"},
	{"Artist_IdentityDescription", "Artist"},
	{"DimensionMaster_Illustration", "DimensionMaster"},
	{"DimensionMaster_NameSymbol", "DimensionMaster"},
	{"DimensionMaster_Description", "DimensionMaster"},
	{"DimensionMaster_IdentityID", "DimensionMaster"},
	{"DimensionMaster_IdentityDescription", "DimensionMaster"},
	{"Slayer_DifficultyFill", "Slayer"},
	{"Slayer_Tag_1", "Slayer"},
	{"Slayer_Tag_2", "Slayer"},
	{"Slayer_Tag_3", "Slayer"},
	{"Slayer_Tag_4", "Slayer"},
	{"Slayer_Illustration", "Slayer"},
	{"Slayer_NameSymbol", "Slayer"},
	{"Slayer_Description", "Slayer"},
	{"Slayer_IdentityID", "Slayer"},
	{"Slayer_IdentityDescription", "Slayer"},
	{"Gunslinger_DifficultyFill", "Gunslinger"},
	{"Gunslinger_Tag_1", "Gunslinger"},
	{"Gunslinger_Tag_2", "Gunslinger"},
	{"Gunslinger_Tag_3", "Gunslinger"},
	{"Gunslinger_Tag_4", "Gunslinger"},
	{"Gunslinger_Illustration", "Gunslinger"},
	{"Gunslinger_NameSymbol", "Gunslinger"},
	{"Gunslinger_Description", "Gunslinger"},
	{"Gunslinger_IdentityID", "Gunslinger"},
	{"Gunslinger_IdentityDescription", "Gunslinger"},
	{"GuardianKnight_DifficultyFill", "GuardianKnight"},
	{"GuardianKnight_Tag_1", "GuardianKnight"},
	{"GuardianKnight_Tag_2", "GuardianKnight"},
	{"GuardianKnight_Tag_3", "GuardianKnight"},
	{"GuardianKnight_Tag_4", "GuardianKnight"},
	{"GuardianKnight_Tag_5", "GuardianKnight"},
	{"GuardianKnight_Illustration", "GuardianKnight"},
	{"GuardianKnight_NameSymbol", "GuardianKnight"},
	{"GuardianKnight_Description", "GuardianKnight"},
	{"GuardianKnight_IdentityID", "GuardianKnight"},
	{"GuardianKnight_IdentityDescription", "GuardianKnight"},
};

/* ownerClass == null chrome that used to show via the same generic Render(strSelectedClass,
	revision) pass -- always visible while SERVER_ARENA regardless of selected class. */
inline constexpr const char* ALWAYS_VISIBLE_CLASS_LIST_CHROME[] = {
	"PanelBgLeft",
	"PanelBgRight",
	"PanelBgRightBottom",
	"Frame",
	"DifficultyBg",
	"TagsBg",
	"New_Slot",
	"InfoSeparateBar",
	"IdentitySeparateBar",
};

inline constexpr f32_t ROW_Y_START = 60.f;

inline constexpr f32_t ROW_GAP = 7.f;

/* The right panel is a body plate with a separate bottom cap, and the list it frames is
	an accordion: expanding a category pushes every row below it down by the thumbnail's
	height. So the panel cannot keep the fixed rect ClassSelect_Layout.json authored -- that
	one frames the retail row count and our six categories already overrun it collapsed, and
	by a further thumbnail expanded, which is why the panel stopped halfway down the list.
	Only the body grows; the cap keeps its authored height and the overlap it was authored
	at (296.29 - 235.71 into the body, 305.71 - 296.29 below it). */
inline constexpr f32_t PANEL_BODY_X = 930.f;

inline constexpr f32_t PANEL_BODY_Y = 4.29f;

inline constexpr f32_t PANEL_WIDTH = 340.f;

inline constexpr f32_t PANEL_CAP_X = 950.f;

inline constexpr f32_t PANEL_CAP_HEIGHT = 70.f;

inline constexpr f32_t PANEL_CAP_OVERLAP = 60.57f;

inline constexpr f32_t PANEL_CAP_BELOW_BODY = 9.43f;

/* Below the last row, to the panel's own edge. */
inline constexpr f32_t PANEL_BOTTOM_MARGIN = 14.f;

inline constexpr f32_t THUMB_W = 134.f;

inline constexpr f32_t THUMB_H = 78.f;

inline constexpr f32_t THUMB_MARGIN_TOP = 10.f;

inline constexpr f32_t THUMB_MARGIN_BOTTOM = 10.f;

// Level_CharacterSelect.cpp의 CharacterSelectionPresentation::Resolve_ProductButtonRect에서 fHeight·fWidth 값을 읽는다.
struct CHARACTER_SELECT_PRODUCT_SLOT final
{
	const char_t* pSlotId;
	const char_t* pIdlePath;
	const char_t* pHoverPath;
	f32_t fX;
	f32_t fY;
	f32_t fWidth;
	f32_t fHeight;
};

inline constexpr array<CHARACTER_SELECT_PRODUCT_SLOT, 5> PRODUCT_BUTTON_SLOTS = {{
	{"SpawnMonsterButton",
	 "UI/ClassSelect/Common/SpawnMonsterButton.png",
	 "UI/ClassSelect/Common/SpawnMonsterButtonHover.png",
	 1036.84436f,
	 624.437317f,
	 70.f,
	 69.f},
	{"BossSpawnButton",
	 "UI/ClassSelect/Common/BossSpawnButton.png",
	 "UI/ClassSelect/Common/BossSpawnButtonHover.png",
	 1099.70178f,
	 624.437317f,
	 70.f,
	 69.f},
	{"SpawnCancelButton",
	 "UI/ClassSelect/Common/SpawnCancelButton.png",
	 "UI/ClassSelect/Common/SpawnCancelButtonHover.png",
	 1165.41553f,
	 624.437317f,
	 70.f,
	 69.f},
	{"CreateCharacterButton",
	 "UI/ClassSelect/Common/CreateCharacterButton.png",
	 "UI/ClassSelect/Common/CreateCharacterButtonHover.png",
	 1105.71472f,
	 565.714478f,
	 140.f,
	 47.f},
	{"GoBackIcon",
	 "UI/ClassSelect/Common/GoBackIcon.png",
	 "UI/ClassSelect/Common/GoBackIconHover.png",
	 44.7142868f,
	 674.648804f,
	 40.f,
	 39.f},
}};

// 대표 호출 위치 · Level_CharacterSelect.cpp의 CharacterSelectionPresentation::Resolve_ProductButtonRect
bool_t Is_ValidProductSlotRect(const f32_t fX, const f32_t fY, const f32_t fWidth, const f32_t fHeight);

// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Render_ArenaSpawnLabels (반환값을 pSlot에 저장)
const CHARACTER_SELECT_PRODUCT_SLOT* Find_ProductButtonSlot(const char_t* pSlotId);

// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ClassList (반환값을 hasCompleteProductButtons에 저장)
bool_t Has_CompleteProductButtonSlots(CUILayoutRuntime* pView);

// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Render_ArenaSpawnLabels
void Resolve_ProductButtonRect(
	CUILayoutRuntime* pView,
	const CHARACTER_SELECT_PRODUCT_SLOT& Slot,
	const bool_t hasCompleteAuthoredSlots,
	f32_t& outX,
	f32_t& outY,
	f32_t& outWidth,
	f32_t& outHeight);

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ClassList (pClassName에 Entry.pJsonClassName 전달)
string Build_ClassSelectAssetPath(const char* pClassName, const char* pFileName);

// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Select_ClassCinematic (반환값을 classId에 저장)
const char* Get_CinematicClassId(const size_t index);

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Update_ClassList
string Get_SelectedJsonClassName(const size_t iSelectedClassIndex);

#ifdef _DEBUG

// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ReloadFloorSwapOptions (out에 label.id 전달)
bool_t FloorSwapString(const DATA_JSON_VALUE* value, string& out);

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ReloadFloorSwapOptions
bool_t FloorSwapId(const DATA_JSON_VALUE* value, uint64_t& out);

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ApplyFloorSwap (value에 settings.offsetMeters 전달)
bool_t FloorSwapOffsetValid(const float3_t& value);

// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ApplyFloorSwap (sourceId에 pair->floorSourcePlacementId 전달)
const MAP_PLACEMENT_RECORD* FloorSwapRecord(const CMapAssetManager& runtime, const string& sourceId);

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ApplyFloorSwap
matrix_t FloorSwapMatrix(const MAP_PLACEMENT_RECORD& record);

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ApplyFloorSwap
bool_t FloorSwapDecompose(fmatrix_t matrix, MAP_PLACEMENT_RECORD& record);

// 호출 위치 · Level_CharacterSelect.cpp의 CharacterSelectionPresentation::FloorSwapEnvironment
bool_t FloorSwapIsPbr(const Engine::MODEL_MATERIAL_OVERRIDE& material);

// 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Debug_ApplyFloorSwap (mode에 settings.environment 전달)
bool_t FloorSwapEnvironment(
	const MAP_ASSET_ENTRY& source,
	const MAP_ASSET_ENTRY& center,
	const CHARACTER_SELECT_FLOOR_ENVIRONMENT mode,
	const f32_t groupYaw,
	vector<Engine::MODEL_MATERIAL_OVERRIDE>& out,
	string& status);
#endif
NS_END
