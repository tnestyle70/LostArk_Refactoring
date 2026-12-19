#include "RaidHUDPresenter.h"
#include "Client_StdDefines.h"
#include "ClientPresentationClock.h"
#include "ClientUIManager.h"
#include "CombatHUDViewModel.h"
#include "EstherCutinPresentationService.h"
#include "GameInstance.h"
#include "Level_CharacterSelect.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "Profiler.h"
#include "SkillWindowView.h"
#include "UILayoutRuntime.h"
#include "UITextOcclusion.h"
#include "WorldHealthBarView.h"

NS_BEGIN(Client)
// CRaidHUDPresenter의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
CRaidHUDPresenter::CRaidHUDPresenter() = default;

CRaidHUDPresenter::~CRaidHUDPresenter() = default;
NS_END
CRaidHUDPresenter& CRaidHUDPresenter::operator=(CRaidHUDPresenter&&) noexcept = default;

NS_BEGIN(Client)
void CRaidHUDPresenter::Initialize_BossLayout(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	m_pBossUIView = std::make_unique<CUILayoutRuntime>(
		device,
		context,
		ETOUI(LEVEL::STATIC),
		TEXT("Layer_UI"),
		L"UI/BossUI/BossUI.json");

	// 판단 1. 저작 기준 rect를 먼저 보관하고 화면 배율·offset을 적용한다. 기준 자체를 preview 값으로 덮어쓰지 않는다.
	for (size_t i = 0u; i < m_MechanicBarBaseRects.size(); ++i)
	{
		auto& base = m_MechanicBarBaseRects[i];

		m_MechanicBarHasBase[i] = m_pBossUIView->Get_SlotRect(HUD_MECHANIC_SLOTS[i], base.x, base.y, base.z, base.w);
	}

	Apply_MechanicBarRect();
}

void CRaidHUDPresenter::Initialize_WorldAndEsther(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	// 보스가 없는 초기 프레임에 저작된 불투명 슬롯이 나타나지 않도록 생성 직후 숨긴다.
	Hide_BossHealthBar();
	m_pWorldHealthBarView = std::make_unique<CWorldHealthBarView>(device, context);
	(void)Reload_HealthBarPositions(m_strHealthBarPositionStatus);
	m_pEstherUIView = std::make_unique<CUILayoutRuntime>(
		device,
		context,
		ETOUI(LEVEL::STATIC),
		TEXT("Layer_UI"),
		L"UI/Esther/EstherUI.json");
	// 실제 raid gauge의 표시 조건을 만족하기 전에는 에스더 슬롯도 숨긴다.
	Hide_EstherUI();
	m_pEstherCutinService = std::make_unique<CEstherCutinPresentationService>(device, context);
}

// MVP 결과 화면은 전면 modal이다.
bool_t CRaidHUDPresenter::Is_MvpResultPageOpen()
{
	// 판단 1. 표시 중에는 전투 HUD·보스 bar와 그 글자의 표시를 함께 제한한다.
	const CLevel_KoukuSaydonArena* pArena = CLevel_KoukuSaydonArena::Get_Active();

	if (nullptr != pArena && pArena->Debug_Is_MvpResultVisible())
	{
		return true;
	}

	const CLevel_ValtanArena* pValtan = CLevel_ValtanArena::Get_Active();

	return nullptr != pValtan && pValtan->Is_MvpResultVisible();
}

// HP와 게이지의 입력은 같은 HUD snapshot이다.
// 관전 대상 변경도 같은 경로에서 0초를 전달해 현재 프레임의 수치만 다시 표시한다.
// 직접 호출 · CClientUIManager::Update_ProductInput(ClientUIFrame.cpp)
void CRaidHUDPresenter::Update_Bars(const LEVEL level, const f32_t delta, const CSkillWindowView* skillWindow)
{
	// 판단 1. 표시 조건이 사라진 첫 프레임에만 STATIC 슬롯을 숨긴다.
	const bool skillWindowOpen = skillWindow && skillWindow->Is_Open();
	const bool raid = level == LEVEL::VALTAN_ARENA || level == LEVEL::KOUKUSAYDON_ARENA;
	const bool bossLevel =
		raid || level == LEVEL::CHARACTER_SELECT || level == LEVEL::DEVELOPMENT || level == LEVEL::BERN;
	const auto& hud = CCombatHUDViewModel::Get();

	const auto& boss = hud.Get_Boss();
	bool showBoss = bossLevel && !skillWindowOpen && boss.isValid && boss.iMaximumHp;

	if (showBoss && level == LEVEL::CHARACTER_SELECT)
	{
		if (const auto* selection = CLevel_CharacterSelect::Get_Active())
		{
			showBoss = !selection->Is_ProductPresentationOpen();
		}
	}

	if (showBoss && !Is_KoukuBossHealthBarHidden() && !Is_MvpResultPageOpen())
	{
		Update_BossHealthBar();
	}
	else if (m_bMechanicBarUIAllowed)
	{
		Hide_BossHealthBar();
	}

	const auto maximum = hud.Get_EstherGaugeMaximum();

	if (raid && !skillWindowOpen && maximum && hud.Get_Player().isValid)
	{
		Update_EstherGauge(delta, level, maximum);
	}
	else if (m_bEstherVisible)
	{
		Hide_EstherUI();
	}
}

// Update 끝에서 복제된 월드 체력바 목록을 값으로 복사해 view에 전달한다.
// 쿠크 관전/연출 정책에 따라 숨길 player만 복사본에서 제거하고 실제 HUD snapshot이나 Server 상태는 바꾸지 않는다.
// 직접 호출 · CClientUIManager::Update_HUDProjection(ClientUIFrame.cpp)
void CRaidHUDPresenter::Update_WorldHealthBars(const f32_t fTimeDelta, const bool_t screenSuppressed)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.WorldHealthBars.Update");
	if (nullptr == m_pWorldHealthBarView)
	{
		return;
	}

	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	const bool_t isSupportedLevel = currentLevel == ETOUI(LEVEL::BERN) || currentLevel == ETOUI(LEVEL::VALTAN_ARENA) ||
									currentLevel == ETOUI(LEVEL::DEVELOPMENT) ||
									currentLevel == ETOUI(LEVEL::CHARACTER_SELECT) ||
									currentLevel == ETOUI(LEVEL::MAHARAKA) || currentLevel == ETOUI(LEVEL::COLOSSEUM) ||
									currentLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA);
	const bool_t characterPresentation = currentLevel == ETOUI(LEVEL::CHARACTER_SELECT) &&
										 CLevel_CharacterSelect::Get_Active() &&
										 CLevel_CharacterSelect::Get_Active()->Is_ProductPresentationOpen();
	const auto& hud = CCombatHUDViewModel::Get();

	const auto gimmick = hud.Get_KoukuGimmick();
	const auto* arena =
		currentLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA) ? CLevel_KoukuSaydonArena::Get_Active() : nullptr;
	const auto* subject = arena ? arena->Get_CameraPlayerSnapshot() : nullptr;
	const bool cardMazeActive = subject ? subject->eKoukuHudMode == LostArk::Shared::KOUKU_HUD_MODE::MAZE
										: (LostArk::Shared::CARD_MAZE_ROLE::NONE != gimmick.eCardMazeRole ||
										   LostArk::Shared::KOUKU_HUD_MODE::MAZE == hud.Get_Player().eKoukuHudMode);

	// 표시할 목록은 복사본이다. camera subject가 있으면 그 subject의 쿠크 모드를 우선해 카드 미로 상태를 판단한다.
	auto worldBars = hud.Get_WorldHealthBars();

	if (arena)
	{
		std::erase_if(
			worldBars,
			[arena](const auto& state)
			{
				return state.isPlayer && !arena->Should_ShowPlayerWorldUI(state.iNetEntityId);
			});
	}

	// 발탄 tuning의 뒤 네 값은 갑옷 파괴 표시가 소비한다. 화면 허용 여부와 카드 미로 상태는 view의 Update에 따로 전달한다.
	(void)m_pWorldHealthBarView->Set_ValtanArmorBreakTuning(
		float2_t(m_ValtanMechanicTuning[4], m_ValtanMechanicTuning[5]),
		float2_t(m_ValtanMechanicTuning[6], m_ValtanMechanicTuning[7]),
		m_bValtanArmorBreakDebug && currentLevel == ETOUI(LEVEL::VALTAN_ARENA));
	m_pWorldHealthBarView->Update(
		fTimeDelta,
		worldBars,
		isSupportedLevel && !screenSuppressed && !characterPresentation && !Is_MvpResultPageOpen(),
		cardMazeActive);
}

// 월드 체력바 뷰가 있을 때 체력바 위에 표시할 텍스트를 그린다.
void CRaidHUDPresenter::Render_WorldHealthBarText()
{
	if (m_pWorldHealthBarView)
	{
		m_pWorldHealthBarView->Render_Text();
	}
}

// 미로의 Q·기본 HUD 복원과 별개로 보스 체력바는 미로와 댄스에서 숨긴다.
bool_t CRaidHUDPresenter::Is_KoukuBossHealthBarHidden() const
{
	auto& combatHUD = CClientUIManager::Get().Get_CombatHUD();

	// 판단 1. 현재 활성 레벨과 KOUKUSAYDON_ARENA의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (ETOUI(LEVEL::KOUKUSAYDON_ARENA) != CGameInstance::Get().Get_CurrentLevelID())
	{
		return false;
	}

	const auto gimmick = combatHUD.Get_CombatHUDGimmick();

	return gimmick.isValid &&
		   (gimmick.eHudMode == HUD_KOUKU_HUD_MODE::MAZE || gimmick.eHudMode == HUD_KOUKU_HUD_MODE::DANCE);
}

void CRaidHUDPresenter::Shutdown()
{
	// STATIC view의 장치 참조와 Server tick·대상별 표시 이력을 다음 앱에 넘기지 않는다.
	*this = CRaidHUDPresenter{};
}

// Update가 복제 보스 상태를 읽어 화면 고정 HP 막대와 피격 효과의 표시 값을 갱신한다.
// Update_Bars가 표시 가능한 보스 snapshot을 선택한 뒤 호출한다. Server HP와 줄 수는 읽기만 한다.
void CRaidHUDPresenter::Update_BossHealthBar()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.BossHealthBar.Update");
	if (nullptr == m_pBossUIView)
	{
		return;
	}

	const auto& boss = CCombatHUDViewModel::Get().Get_Boss();

	// Server의 최대 HP를 체력 줄 수로 나눠 현재 줄의 채움과 남은 줄 수를 구한다. 전투 HP는 바꾸지 않고 한 줄씩 줄어드는 보스 HUD로 표현한다.
	const uint32_t iMaximumBars = (std::max)(1u, boss.iMaximumHealthBars);
	const double segmentHp = static_cast<double>(boss.iMaximumHp) / static_cast<double>(iMaximumBars);
	float healthRatio = 0.f;
	uint32_t iBarsRemaining = 0u;

	if (boss.iCurrentHp > 0u && segmentHp > 0.0)
	{
		const double scaledHp = static_cast<double>(boss.iCurrentHp) / segmentHp;
		const double fraction = scaledHp - std::floor(scaledHp);
		// 줄 경계에 정확히 도달한 양수 HP는 다음 남은 줄이 가득 찬 상태다. 최대 HP일 때도 비율1로 표시한다.
		healthRatio = static_cast<float>(0.0 == fraction ? 1.0 : fraction);
		iBarsRemaining = (std::clamp)(static_cast<uint32_t>(std::ceil(scaledHp)), 1u, iMaximumBars);
	}

	// 판단 1. 직전 표시와 비교해 줄 감소·HP 감소 시각을 기록한다. archetype 또는 최대 HP가 바뀌면 비교 기준과 효과 시각을 초기화한다.
	// 여기서는 entity ID까지 비교하지 않으므로 같은 archetype·최대 HP를 가진 다른 대상의 교체를 별도로 구분하지 않는다.
	if (boss.strArchetypeId != m_strPreviousBossArchetypeId || boss.iMaximumHp != m_iPreviousBossMaximumHp)
	{
		m_strPreviousBossArchetypeId = boss.strArchetypeId;
		m_iPreviousBossMaximumHp = boss.iMaximumHp;
		m_iPreviousBossBarsRemaining = iBarsRemaining;
		m_iPreviousBossCurrentHp = boss.iCurrentHp;
		m_dBossBarTickFlashStartSeconds = -1.0;
		m_dBossHitGlowStartSeconds = -1.0;
	}
	else
	{
		if (iBarsRemaining < m_iPreviousBossBarsRemaining)
		{
			m_dBossBarTickFlashStartSeconds = Product_Now_Seconds();
		}

		if (boss.iCurrentHp < m_iPreviousBossCurrentHp)
		{
			m_dBossHitGlowStartSeconds = Product_Now_Seconds();
			m_fBossHitGlowFillRatio = healthRatio;
		}

		m_iPreviousBossBarsRemaining = iBarsRemaining;
		m_iPreviousBossCurrentHp = boss.iCurrentHp;
	}

	// Boss UI 문서의 슬롯별 위치·크기를 사용한다. HP 채움 슬롯을 찾지 못하면 보스 HUD를 숨긴다.
	// 이 함수의 separator/flash/glow는 채움 rect에서 계산하며, mechanic 슬롯의 머리 배치는 별도 anchor 갱신이 맡는다.
	f32_t fFillRectX = 0.f, fFillRectY = 0.f, fFillRectWidth = 0.f, fFillRectHeight = 0.f;

	if (!m_pBossUIView->Get_SlotRect("Boss_Fill", fFillRectX, fFillRectY, fFillRectWidth, fFillRectHeight))
	{
		Hide_BossHealthBar();
		return;
	}

	// 위 표시 조건을 통과하면 HP frame을 켠다. 이 경로 자체는 현재 HP0을 거절하지 않으며 mechanic 막대는 별도 상태 검사를 거친다.
	m_pBossUIView->Set_SlotVisible("Boss_Frame", true);

	// 현재 줄 수를 1부터 시작하는 여섯 색 순환 index로 바꾼다.
	// 목록은 청록·파랑·보라·주황·빨강·초록이며 현재 줄의 이미지만 채움 비율로 자른다.
	constexpr const char* FILL_COLOR_CYCLE[] = {
		"UI/BossUI/boss_bar_fill_teal.png",
		"UI/BossUI/boss_bar_fill_blue.png",
		"UI/BossUI/boss_bar_fill_purple.png",
		"UI/BossUI/boss_bar_fill_orange.png",
		"UI/BossUI/boss_bar_fill_red.png",
		"UI/BossUI/boss_bar_fill_green.png",
	};
	constexpr uint32_t FILL_COLOR_COUNT = static_cast<uint32_t>(sizeof(FILL_COLOR_CYCLE) / sizeof(FILL_COLOR_CYCLE[0]));
	const uint32_t iColorCycleValue = (std::max)(1u, iBarsRemaining);
	const uint32_t iColorIndex =
		((iColorCycleValue % FILL_COLOR_COUNT == 0) ? FILL_COLOR_COUNT : (iColorCycleValue % FILL_COLOR_COUNT)) - 1u;

	m_pBossUIView->Set_SlotTexture("Boss_Fill", FILL_COLOR_CYCLE[iColorIndex]);
	m_pBossUIView->Set_SlotFillRatio("Boss_Fill", healthRatio > 0.f ? healthRatio : 0.f);
	m_pBossUIView->Set_SlotVisible("Boss_Fill", healthRatio > 0.f);

	// separator와 효과 배치는 문서 기준 좌표에서 계산한다. 실제 화면 배율은 UI sprite 표시 경로가 처리하므로 여기서 다시 곱하지 않는다.
	const f32_t fFillInset = 2.f;
	const f32_t fFillMinX = fFillRectX + fFillInset;
	const f32_t fFillMinY = fFillRectY + fFillInset;
	const f32_t fFillMaxX = fFillRectX + fFillRectWidth - fFillInset;
	const f32_t fFillMaxY = fFillRectY + fFillRectHeight - fFillInset;
	const f32_t fFillBoundaryX = fFillMinX + (fFillMaxX - fFillMinX) * healthRatio;

	// 판단 2. 두 줄 이상 남아 있으면 다음 줄의 색을 뒤쪽 슬롯으로 켠다. 마지막 한 줄과 HP0에서는 뒤쪽 슬롯을 숨긴다.
	// 뒤쪽 슬롯의 위치·크기·채움 비율을 여기서 다시 설정하지는 않는다.
	if (iBarsRemaining > 1u)
	{
		const uint32_t iNextColorCycleValue = iBarsRemaining - 1u;
		const uint32_t iNextColorIndex =
			((iNextColorCycleValue % FILL_COLOR_COUNT == 0) ? FILL_COLOR_COUNT
															: (iNextColorCycleValue % FILL_COLOR_COUNT)) -
			1u;

		m_pBossUIView->Set_SlotTexture("Boss_FillBehind", FILL_COLOR_CYCLE[iNextColorIndex]);
		m_pBossUIView->Set_SlotVisible("Boss_FillBehind", true);
	}
	else
	{
		m_pBossUIView->Set_SlotVisible("Boss_FillBehind", false);
	}

	// mechanic 막대 갱신을 허용한다. 실제 보스 머리 위치·최종 카메라·Server mechanic 값은 Update 끝의 anchor 갱신에서 다시 검사한다.
	// 화면에 고정된 HP 막대와 머리를 따라가는 mechanic 막대는 별도 배치 경로를 사용한다.
	m_bMechanicBarUIAllowed = true;

	// 현재 줄이 일부만 찼을 때 채움 경계에 폭6의 separator를 놓는다. 비율0과1에서는 경계 표시를 숨긴다.
	const bool_t bShowSeparator = healthRatio > 0.f && healthRatio < 1.f;

	m_pBossUIView->Set_SlotVisible("Boss_Separator", bShowSeparator);

	if (bShowSeparator)
	{
		constexpr f32_t SEPARATOR_HALF_WIDTH = 3.f;

		m_pBossUIView->Set_SlotRect(
			"Boss_Separator",
			fFillBoundaryX - SEPARATOR_HALF_WIDTH,
			fFillMinY,
			SEPARATOR_HALF_WIDTH * 2.f,
			fFillMaxY - fFillMinY);
	}

	// 줄 수가 감소한 뒤 0.3초 동안 채움 내부 rect의 흰 flash alpha를 선형으로 줄인다.
	// 아래 분기는 색과 rect를 갱신하며 visible을 true로 되돌리는 호출은 포함하지 않는다.
	bool_t bShowTickFlash = false;

	if (m_dBossBarTickFlashStartSeconds >= 0.0)
	{
		constexpr f64_t BAR_TICK_FLASH_SECONDS = 0.3;
		const f64_t fFlashAge = Product_Now_Seconds() - m_dBossBarTickFlashStartSeconds;

		if (fFlashAge < BAR_TICK_FLASH_SECONDS)
		{
			bShowTickFlash = true;

			const f32_t fFlashAlpha = 1.f - static_cast<f32_t>(fFlashAge / BAR_TICK_FLASH_SECONDS);

			m_pBossUIView
				->Set_SlotRect("Boss_TickFlash", fFillMinX, fFillMinY, fFillMaxX - fFillMinX, fFillMaxY - fFillMinY);
			// Set_SlotAlpha는 RGB를 흰색으로 맞추고 alpha를 기록한다. 현재 CUI_Sprite의 Set_Visible과는 별개이므로 이미 숨긴 sprite를 이 호출만으로 다시 켜지지는 않는다.
			m_pBossUIView->Set_SlotAlpha("Boss_TickFlash", (220.f / 255.f) * fFlashAlpha);
		}
	}

	if (!bShowTickFlash)
	{
		m_pBossUIView->Set_SlotVisible("Boss_TickFlash", false);
	}

	// HP 감소 순간 저장한 채움 경계에서 0.35초 동안 반경을6에서16으로 늘리고 glow alpha를 줄인다.
	// 위치는 현재 HP가 아닌 피격 순간의 비율을 사용하며, 이 분기도 visible을 true로 바꾸지 않는다.
	bool_t bShowHitGlow = false;

	if (m_dBossHitGlowStartSeconds >= 0.0)
	{
		constexpr f64_t HIT_GLOW_SECONDS = 0.35;
		const f64_t fGlowAge = Product_Now_Seconds() - m_dBossHitGlowStartSeconds;

		if (fGlowAge < HIT_GLOW_SECONDS)
		{
			bShowHitGlow = true;

			const f32_t fGlowT = static_cast<f32_t>(fGlowAge / HIT_GLOW_SECONDS);
			const f32_t fGlowAlpha = 1.f - fGlowT;
			const f32_t fGlowRadius = 6.f + 10.f * fGlowT;
			const f32_t fGlowCenterX = fFillMinX + (fFillMaxX - fFillMinX) * m_fBossHitGlowFillRatio;
			const f32_t fGlowCenterY = (fFillMinY + fFillMaxY) * 0.5f;

			m_pBossUIView->Set_SlotRect(
				"Boss_HitGlow",
				fGlowCenterX - fGlowRadius,
				fGlowCenterY - fGlowRadius,
				fGlowRadius * 2.f,
				fGlowRadius * 2.f);
			// glow는 따뜻한 흰색 RGB를 유지하도록 Set_SlotTint로 alpha까지 함께 쓴다. 이 API는 tint만 바꾸며 숨김 여부는 별도 상태다.
			m_pBossUIView->Set_SlotTint(
				"Boss_HitGlow",
				float4_t(1.f, 250.f / 255.f, 230.f / 255.f, (200.f / 255.f) * fGlowAlpha));
		}
	}

	if (!bShowHitGlow)
	{
		m_pBossUIView->Set_SlotVisible("Boss_HitGlow", false);
	}
}

// 호출 위치 · CRaidHUDPresenter::Update_Bars
void CRaidHUDPresenter::Update_EstherGauge(const f32_t fTimeDelta, const LEVEL level, const uint32_t maximum)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.EstherGauge.Update");
	// 판단 1. m_pEstherUIView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pEstherUIView)
	{
		return;
	}

	m_bEstherVisible = true;

	/* 프레임·초상화·트랙은 창이 표시되는 동안 함께 보인다. Esther_GaugeFill은 별도 rect를
	가진 슬롯이므로 위치 편집과 실제 게이지 비율 적용을 분리한다. 아래에서 비율을 0~1로
	제한하고, 세 Ready 슬롯은 게이지가 최대값에 도달했을 때만 켠다. */
	constexpr const char_t* ESTHER_STATIC_SLOTS[] = {
		"Esther_HeaderFrame",
		"Esther_Slot1_Frame",
		"Esther_Slot1_KeyBg",
		"Esther_Slot1_Icon",
		"Esther_Slot2_Frame",
		"Esther_Slot2_KeyBg",
		"Esther_Slot2_Icon",
		"Esther_Slot3_Frame",
		"Esther_Slot3_KeyBg",
		"Esther_Slot3_Icon",
		"Esther_GaugeTrack",
	};

	for (const char_t* pSlotId : ESTHER_STATIC_SLOTS)
	{
		m_pEstherUIView->Set_SlotVisible(pSlotId, true);
	}

	/* 같은 UI view가 Level 전환 뒤에도 남을 수 있으므로 현재 레이드의 세 초상화를 모두
	지정한다. 쿠크와 발탄의 슬롯별 이미지 경로를 여기서 선택해 이전 레이드의 그림이 남지 않게 한다. */
	// 판단 2. LEVEL::KOUKUSAYDON_ARENA 상태에 들어온 경우의 동작은 Set_SlotTexture 호출로 처리한다.
	if (level == LEVEL::KOUKUSAYDON_ARENA)
	{
		m_pEstherUIView->Set_SlotTexture("Esther_Slot1_Icon", "UI/Esther/esther_icon_3.png");
		m_pEstherUIView->Set_SlotTexture("Esther_Slot2_Icon", "UI/Esther/esther_portrait_wei.png");
		m_pEstherUIView->Set_SlotTexture("Esther_Slot3_Icon", "UI/Esther/esther_icon_4.png");
	}
	else
	{
		m_pEstherUIView->Set_SlotTexture("Esther_Slot1_Icon", "UI/Esther/esther_portrait_sillian.png");
		m_pEstherUIView->Set_SlotTexture("Esther_Slot2_Icon", "UI/Esther/esther_portrait_wei.png");
		m_pEstherUIView->Set_SlotTexture("Esther_Slot3_Icon", "UI/Esther/esther_portrait_bahuntur.png");
	}

	const uint32_t gauge = CCombatHUDViewModel::Get().Get_EstherGauge();

	const float fillRatio = (std::clamp)(static_cast<float>(gauge) / static_cast<float>(maximum), 0.f, 1.f);

	m_pEstherUIView->Set_SlotFillRatio("Esther_GaugeFill", fillRatio);
	m_pEstherUIView->Set_SlotVisible("Esther_GaugeFill", fillRatio > 0.f);

	const bool_t bReady = gauge >= maximum;

	m_pEstherUIView->Set_SlotVisible("Esther_Slot1_Ready", bReady);
	m_pEstherUIView->Set_SlotVisible("Esther_Slot2_Ready", bReady);
	m_pEstherUIView->Set_SlotVisible("Esther_Slot3_Ready", bReady);
	/* Ready 효과를 포함한 슬롯 애니메이션은 view의 Update에 전달한 시간으로 진행한다. */
	m_pEstherUIView->Update(fTimeDelta);
	CUITextOcclusion::Get().Add_SlotOccluder(UI_TEXT_LAYER::HUD, *m_pEstherUIView, "Esther_HeaderFrame");
}

// 보스 HUD를 닫을 때 mechanic 표시 허용·머리 anchor를 먼저 해제하고 지정된 보스 슬롯을 숨긴다.
// WorldHealthBarView의 개별 배우 체력바나 다른 HUD의 visible 상태까지 바꾸는 함수는 아니다.
void CRaidHUDPresenter::Hide_BossHealthBar()
{
	m_bMechanicBarUIAllowed = false;
	m_bMechanicBarHasHeadAnchor = false;

	// 판단 1. m_pBossUIView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBossUIView)
	{
		return;
	}

	constexpr const char_t* BOSS_UI_ALL_SLOTS[] = {
		"Boss_Frame",
		"Boss_FillBehind",
		"Boss_Fill",
		"Boss_StaggerBg",
		"Boss_StaggerFill",
		"Boss_StaggerTrack",
		"Boss_Separator",
		"Boss_TickFlash",
		"Boss_HitGlow",
		// 텍스트 위치용 슬롯도 이미지가 연결되어 있으면 자체 sprite를 가진다.
		// STATIC Layer에 남는 이 슬롯들을 함께 숨겨 Lobby 등 다음 화면에 placeholder 이미지가 남지 않게 한다. 글자는 별도 텍스트 함수가 그린다.
		"Boss_TitleText",
		"Boss_HPText",
		"Boss_BarCountText",
	};

	for (const char_t* pSlotId : BOSS_UI_ALL_SLOTS)
	{
		m_pBossUIView->Set_SlotVisible(pSlotId, false);
	}
}

// m_bEstherVisible를 false로 되돌린다.
void CRaidHUDPresenter::Hide_EstherUI()
{
	m_bEstherVisible = false;

	// 판단 1. m_pEstherUIView의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pEstherUIView)
	{
		return;
	}

	constexpr const char_t* ESTHER_ALL_SLOTS[] = {
		"Esther_HeaderFrame",
		"Esther_Slot1_Frame",
		"Esther_Slot1_KeyBg",
		"Esther_Slot1_Icon",
		"Esther_Slot1_Ready",
		"Esther_Slot2_Frame",
		"Esther_Slot2_KeyBg",
		"Esther_Slot2_Icon",
		"Esther_Slot2_Ready",
		"Esther_Slot3_Frame",
		"Esther_Slot3_KeyBg",
		"Esther_Slot3_Icon",
		"Esther_Slot3_Ready",
		"Esther_GaugeTrack",
		"Esther_GaugeFill",
	};

	for (const char_t* pSlotId : ESTHER_ALL_SLOTS)
	{
		m_pEstherUIView->Set_SlotVisible(pSlotId, false);
	}
}
NS_END
