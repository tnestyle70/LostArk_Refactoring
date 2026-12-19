#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Engine_RenderTypes.h"

NS_BEGIN(Client)

/* Everything the system option window owns, keyed by the retail row id
(EFTable_SystemOption.CompName -- `slider_mainsound`, `checkbox_bgm`, `combobox_mouse_cursor`)
so a value round-trips to the row that edits it without a second naming scheme. Sliders and
spinners store their number, check boxes 0/1, combo boxes and radio lists the choice index.
Rows the engine cannot act on are stored all the same: the window shows them, the file keeps
them, nothing reads them yet.

Audio maps onto the Engine mixer buses; video is folded onto whatever quality the active scene
profile resolved to, so a Level change cannot silently drop it. */
enum class USER_WINDOW_MODE
{
	WINDOWED,
	BORDERLESS,
	FULLSCREEN
};

// ClientWindowDisplay.cpp의 CClientWindowDisplay::Apply에서 지역 선언에 쓰고, CClientWindowDisplay::Set_Window에서 매개변수로 받는다.
struct USER_DISPLAY_SETTINGS final
{
	// width, height, mode 값이 각 상대 멤버와 모두 같을 때 같은 항목으로 취급한다.
	bool operator==(const USER_DISPLAY_SETTINGS& other) const
	{
		return width == other.width && height == other.height && mode == other.mode;
	}
	// 사용자 표시 설정의 모든 동등성 비교 결과를 반전해 변경 여부를 판단한다.
	bool operator!=(const USER_DISPLAY_SETTINGS& other) const
	{
		return !(*this == other);
	}
	uint32_t width = 1920;
	uint32_t height = 1080;
	USER_WINDOW_MODE mode = USER_WINDOW_MODE::WINDOWED;
};

// UserSettingsDocument.cpp의 CUserSettings::Commit에서 지역 선언에 쓰고, CUserSettings::Preview에서 매개변수로 받는다.
struct USER_SETTINGS final
{
	// 대표 호출 위치 · UserSettingsDocument.cpp의 CUserSettings::Apply_Video (strRowId에 SystemOptionRowId::TEXTURE_QUALITY 전달)
	f32_t Get(const string& strRowId, f32_t fFallback) const;
	// 대표 호출 위치 · UserSettingsDocument.cpp의 CUserSettings::Apply_Audio (strRowId에 SystemOptionRowId::BACKGROUND_SOUND 전달)
	bool_t Get_Flag(const string& strRowId, bool_t bFallback) const;
	// 대표 호출 위치 · UserSettingsDocument.cpp의 CUserSettings::Commit
	bool_t Has_SameValues(const USER_SETTINGS& Other) const;
	USER_DISPLAY_SETTINGS Display;
	map<string, f32_t> Values;
};

/* Who a replicated player is to the local one, for the nametag / chat balloon rows that
retail splits by relation (own / party / other). */
enum class PLAYER_RELATION
{
	LOCAL,
	PARTY,
	OTHER
};

/* Process-wide preferences. Local JSON is loaded before window/Engine creation. */
class CUserSettings final
{
public:
	~CUserSettings();
	CUserSettings() = default;
	// 표시 설정 적용 콜백과 포인터 복원 기준을 객체 단위로 관리한다.
	// 별도의 설정을 시험할 때는 새 객체를 기본 생성한다.
	CUserSettings(const CUserSettings&) = delete;
	CUserSettings& operator=(const CUserSettings&) = delete;

public:
	static CUserSettings& Get();
	/* Only missing rows and explicit Reset use the build default; saved choices win. */
	// 대표 호출 위치 · UserSettingsDocument.cpp의 CUserSettings::Apply_Video
	static f32_t Get_DefaultTextureQuality() noexcept;

public:
	// 소유 객체의 m_Settings에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · ComparisonConditions(RenderingBenchmark.cpp)
	const USER_SETTINGS& Get_Settings() const
	{
		return m_Settings;
	}
	// 소유 객체의 m_Settings.Display에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CClientWindowDisplay::Attach_Engine(ClientWindowDisplay.cpp)
	const USER_DISPLAY_SETTINGS& Get_DisplaySettings() const
	{
		return m_Settings.Display;
	}
	using DISPLAY_APPLY = function<bool_t(const USER_DISPLAY_SETTINGS&, string&)>;
	// 대표 호출 위치 · MainApp.cpp의 CMainApp::Ready_DeviceAndSettings (callback에 CClientWindowDisplay::Apply 전달)
	// callback의 내용을 m_DisplayApply로 이동해 보관한다.
	void Set_DisplayApplyCallback(DISPLAY_APPLY callback)
	{
		m_DisplayApply = std::move(callback);
	}
	// 대표 호출 위치 · Client.cpp의 wWinMain
	bool_t Load_Persisted(string& strOutStatus);
	/* Startup display service may recover an unavailable saved mode without rewriting disk. */
	// 호출 위치 · ClientWindowDisplay.cpp의 CClientWindowDisplay::Attach_Engine
	// applied를 m_Settings.Display에 저장해 이 객체의 다음 처리에서도 사용한다.
	void Adopt_AppliedDisplay(const USER_DISPLAY_SETTINGS& applied)
	{
		m_Settings.Display = applied;
	}
	/* Live non-display preview never writes the file or resizes the window. */
	// 대표 호출 위치 · SystemOptionWindowView.cpp의 CSystemOptionWindowView::Close
	bool_t Preview(const USER_SETTINGS& Staged, string& strOutStatus);
	// 대표 호출 위치 · UserSettingsDocument.cpp의 CUserSettings::Commit (반환값을 path에 저장)
	static filesystem::path Get_SettingsPath();

	/* Retail defaults for the rows the engine acts on, so a missing file and a missing key
	both mean "what the retail table says". Row ids and defaults come from
	Data/UI/SystemOption/SystemOptionRows.json through CSystemOptionRowsDocument; the window
	seeds them on load, the fallbacks below only cover a run without that document. */
	// 호출 위치 · SystemOptionWindowView.cpp의 CSystemOptionWindowView::CSystemOptionWindowView (strRowId에 Row.strId 전달)
	void Set_Default(const string& strRowId, f32_t fDefault);
	/* Stages disk data, applies display, atomically saves, then commits; failure rolls back. */
	// 호출 위치 · SystemOptionWindowView.cpp의 CSystemOptionWindowView::Save_Draft
	bool_t Commit(const USER_SETTINGS& Staged, string& strOutStatus);

	/* Pushes the bus volumes into the live Engine mixer. */
	// 대표 호출 위치 · UserSettingsDocument.cpp의 CUserSettings::Initialize
	void Apply_Audio() const;
	/* Renderer hook: folds the video settings onto an already resolved effective quality.
	CRenderingProfileService::Resolve_EffectiveQuality calls this, which is the one funnel
	every Level / region commit goes through, so the preference survives scene changes. */
	// 대표 호출 위치 · RenderingProfileService.cpp의 CRenderingProfileService::Resolve_EffectiveQuality
	void Apply_Video(RENDER_QUALITY_SETTINGS& Quality) const;
	/* Retail cursor / size / outline -> the .ani/.cur the window class cursor becomes. */
	// 대표 호출 위치 · UserSettingsDocument.cpp의 CUserSettings::Initialize
	void Apply_Cursor() const;
	/* Per frame from CMainApp: with the lock row on, the OS cursor is confined to the client
	area while this window is in front, and released the moment it is not. */
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput
	void Update_CursorLock(bool_t bWindowFocused);
	/* Pointer speed / acceleration rows -> the Windows mouse settings for this session only
	(not written to the registry); the values found at first change come back on exit. */
	// 대표 호출 위치 · UserSettingsDocument.cpp의 CUserSettings::Initialize
	void Apply_PointerSpeed();

	/* Read-side helpers for the consumers the rows drive. */
	// 호출 위치 · RaidHUDCombatText.cpp의 CRaidHUDPresenter::RenderDamageNumbers
	f32_t Get_DamageFontScale() const; // combobox_battle_font_size: 0.75 .. 3.0
	// 호출 위치 · RaidHUDCombatText.cpp의 CRaidHUDPresenter::RenderDamageNumbers
	// m_Settings.Get_Flag에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_DamageNumberShown() const; // checkbox_damage
	// 호출 위치 · StatusEffectTextView.cpp의 CStatusEffectTextView::Submit
	// m_Settings.Get_Flag에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_ConditionMessageShown() const; // checkbox_condition_message
	// 대표 호출 위치 · Character.cpp의 CCharacter::Update_CameraShakeCues
	// m_Settings.Get_Flag에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_SkillCameraShakeOn() const; // checkbox_skill_camera_shake
	// 대표 호출 위치 · PlayerController.cpp의 Move_MouseButton
	// m_Settings.Get_Flag에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_MouseButtonSwapped() const; // checkbox_action_mousebuttonswap
	/* combobox_fps: 0 always, 1 in combat only, 2 never. */
	int32_t Get_FpsDisplayMode() const;
	/* 0 when the matching "use" checkbox is off, else the spinner's frames per second. */
	// 대표 호출 위치 · ProfilerTool.cpp의 CProfilerTool::Sample_Context (bForeground에 context.ProcessForeground 전달)
	int32_t Get_FrameLimit(bool_t bForeground) const;
	// 호출 위치 · WorldPlayerNameplateView.cpp의 CWorldPlayerNameplateView::Render
	bool_t Is_NametagShown(PLAYER_RELATION eRelation, bool_t bHonorTitle) const;
	// 호출 위치 · WorldPlayerChatBubbleView.cpp의 CWorldPlayerChatBubbleView::Render
	bool_t Is_ChatBubbleShown(PLAYER_RELATION eRelation) const;

private:
	// 대표 호출 위치 · UserSettingsDocument.cpp의 CUserSettings::Commit
	void Apply_Values(const USER_SETTINGS& Staged);
	USER_SETTINGS m_Settings{};
	DISPLAY_APPLY m_DisplayApply;
	string m_PersistedBytes;
	bool_t m_bPersistedExists = false;
	bool_t m_bPersistenceLoaded = false;
	bool_t m_bPersistenceValid = true;
	map<string, f32_t> m_Defaults;
	bool_t m_bCursorClipped = false;
	/* Windows mouse settings as found before the first pointer-speed change; restored on exit. */
	bool_t m_bPointerBaselineTaken = false;
	bool_t m_bPointerChanged = false;
	int32_t m_iBaselineMouseSpeed = 10;
	int32_t m_BaselineMouseAcceleration[3] = {6, 10, 1};

public:
	/* Pushes loaded preferences into consumers once the Engine exists. */
	// 호출 위치 · MainApp.cpp의 CMainApp::Ready_DeviceAndSettings
	void Initialize();
};

/* Row ids the engine acts on (EFTable_SystemOption.CompName). Anything else is display-only. */
NS_BEGIN(SystemOptionRowId)
constexpr const char* RESOLUTION = "combobox_resolution";
constexpr const char* WINDOW_MODE = "combobox_monitor";
constexpr const char* MASTER_VOLUME = "slider_mainsound";
constexpr const char* MASTER_ON = "checkbox_mainsound";
constexpr const char* UI_VOLUME = "slider_uisound";
constexpr const char* UI_ON = "checkbox_uisound";
constexpr const char* MUSIC_VOLUME = "slider_bgm";
constexpr const char* MUSIC_ON = "checkbox_bgm";
constexpr const char* EFFECT_VOLUME = "slider_effectsound";
constexpr const char* EFFECT_ON = "checkbox_effectsound";
constexpr const char* BACKGROUND_SOUND = "checkbox_backgroundsound";
constexpr const char* BRIGHTNESS = "slider_monitor_gamma";
constexpr const char* TEXTURE_QUALITY = "combobox_texturequality"; // best/high/medium/low -> min mip 0/1/2/3
constexpr const char* BLOOM = "checkbox_filter_effect_bloom";
constexpr const char* ANTIALIASING = "checkbox_antialiasing"; // combo: high/low/off
constexpr const char* SSAO = "combobox_antialiasing";         // combo: high/low/off
constexpr const char* CURSOR_PRESET = "combobox_mouse_cursor";
constexpr const char* CURSOR_PRESET_SIZE = "combobox_mouse_cursor_size";
constexpr const char* CURSOR_PRESET_OUTLINE = "CursorOutline";
constexpr const char* MOUSE_LOCK = "checkbox_mouselock";
constexpr const char* POINTER_SPEED = "slider_pointer_speed";
constexpr const char* POINTER_ACCELERATE = "slider_pointer_accelerate";
constexpr const char* COLOR_FILTER_TYPE = "combobox_color_filter_type"; // off / protan / deutan / tritan
constexpr const char* COLOR_FILTER_VALUE = "slider_color_filter_value"; // 0..100
constexpr const char* GRAPHICS_PRESET = "combobox_totalgrapicoption";   // 0..3 presets, 4 custom
constexpr const char* FPS_LIMIT_FOREGROUND = "slider_fps_limet_foreground";
constexpr const char* FPS_LIMIT_FOREGROUND_ON = "checkbox_fps_limet_foreground_use";
constexpr const char* FPS_LIMIT_BACKGROUND = "slider_fps_limet_background";
constexpr const char* FPS_LIMIT_BACKGROUND_ON = "checkbox_fps_limet_background_use";
constexpr const char* FPS_DISPLAY = "combobox_fps";
constexpr const char* BATTLE_FONT_SIZE = "combobox_battle_font_size"; // 75/100/150/200/300 %
constexpr const char* SHOW_DAMAGE = "checkbox_damage";
constexpr const char* SHOW_CONDITION_MESSAGE = "checkbox_condition_message";
constexpr const char* SKILL_CAMERA_SHAKE = "checkbox_skill_camera_shake";
constexpr const char* MOUSE_BUTTON_SWAP = "checkbox_action_mousebuttonswap";
constexpr const char* PLAYER_NAMETAG_NAME = "checkbox_player_nametag_name";
constexpr const char* PLAYER_NAMETAG_TITLE = "checkbox_player_nametag_honortitle";
constexpr const char* PLAYER_BALLOON = "checkbox_messageballoon_local";
constexpr const char* PARTY_NAMETAG_NAME = "checkbox_party_nametag_name";
constexpr const char* PARTY_NAMETAG_TITLE = "checkbox_party_nametag_honortitle";
constexpr const char* PARTY_BALLOON = "checkbox_messageballoon_party";
constexpr const char* OTHER_NAMETAG_NAME = "checkbox_other_nametag_name";
constexpr const char* OTHER_NAMETAG_TITLE = "checkbox_other_nametag_honortitle";
constexpr const char* OTHER_BALLOON = "checkbox_messageballoon_other";
NS_END

NS_END
