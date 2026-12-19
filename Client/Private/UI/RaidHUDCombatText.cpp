#include "RaidHUDPresenter.h"
#include "Client_StdDefines.h"
#include "ClientPresentationClock.h"
#include "CombatHUDViewModel.h"
#include "GameInstance.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "UILabelFont.h"
#include "SkillWindowView.h"
#include "UIInputRouter.h"
#include "UILayoutRuntime.h"
#include "UITextConversion.h"
#include "UITextOcclusion.h"
#include "UserSettingsDocument.h"
#include <DirectXColors.h>

// 호출 위치 · CRaidHUDPresenter::RenderDamageNumbers (iValue에 number.iAmount 전달)
static wstring Format_ThousandsSeparated(uint64_t iValue)
{
	// 판단 1. Release 피해 숫자에도 사용할 수 있도록 12345를 12,345 형식의 소유 wide 문자열로 만든다.
	const wstring strDigits = std::to_wstring(iValue);
	wstring strResult;
	int32_t iDigitsSinceComma = 0;

	for (auto it = strDigits.rbegin(); it != strDigits.rend(); ++it)
	{
		if (0 != iDigitsSinceComma && 0 == iDigitsSinceComma % 3)
		{
			strResult.push_back(L',');
		}

		strResult.push_back(*it);
		++iDigitsSinceComma;
	}

	std::reverse(strResult.begin(), strResult.end());

	return strResult;
}

NS_BEGIN(Client)
// Render의 텍스트 단계가 보스 이름·HP·남은 줄 수를 그린다. 같은 HUD snapshot에서 줄 수를 다시 계산해 별도 캐시 상태를 만들지 않는다.
// 문자열은 CGameInstance::Draw_Text로 제출하며 sprite의 visible 상태 자체를 텍스트 표시 조건으로 읽지는 않는다.
// 호출한 Render가 전체 화면·MVP·미니게임 숨김을 먼저 검사하며, 이 함수도 Level·스킬 창·보스 값·view를 확인한다.
// 텍스트 슬롯 하나가 없으면 해당 글자만 생략하고 나머지 글자는 계속 그린다.
void CRaidHUDPresenter::RenderBossHealthBarText(const CSkillWindowView* skillWindow)
{
	if (Is_KoukuBossHealthBarHidden())
	{
		return;
	}

	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (currentLevel != ETOUI(LEVEL::BERN) && currentLevel != ETOUI(LEVEL::VALTAN_ARENA) &&
		currentLevel != ETOUI(LEVEL::KOUKUSAYDON_ARENA) && currentLevel != ETOUI(LEVEL::DEVELOPMENT) &&
		currentLevel != ETOUI(LEVEL::CHARACTER_SELECT) && currentLevel != ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		return;
	}

	if (nullptr != skillWindow && skillWindow->Is_Open())
	{
		return;
	}

	const HUD_BOSS_STATE& boss = CCombatHUDViewModel::Get().Get_Boss();

	if (!boss.isValid || 0u == boss.iMaximumHp)
	{
		return;
	}

	// 판단 1. m_pBossUIView의 멤버 Get_SlotRect에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBossUIView)
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	const uint32_t iMaximumBars = (std::max)(1u, boss.iMaximumHealthBars);
	const double segmentHp = static_cast<double>(boss.iMaximumHp) / static_cast<double>(iMaximumBars);
	uint32_t iBarsRemaining = 0u;

	if (boss.iCurrentHp > 0u && segmentHp > 0.0)
	{
		const double scaledHp = static_cast<double>(boss.iCurrentHp) / segmentHp;
		iBarsRemaining = (std::clamp)(static_cast<uint32_t>(std::ceil(scaledHp)), 1u, iMaximumBars);
	}

	const bool_t isMultiBar = boss.iMaximumHealthBars > 1u;

	// Boss_TitleText에 BOSS_VALTAN은 "마수군단장 발탄", 다른 보스는 HUD의 displayName을 쓴다. 이름 변환 실패·빈 이름은 BOSS로 표시한다.
	f32_t fTitleX = 0.f, fTitleY = 0.f, fTitleWidth = 0.f, fTitleHeight = 0.f;

	if (m_pBossUIView->Get_SlotRect("Boss_TitleText", fTitleX, fTitleY, fTitleWidth, fTitleHeight))
	{
		wstring strBossTitle;

		if ("BOSS_VALTAN" == boss.strArchetypeId)
		{
			strBossTitle = L"\xB9C8\xC218\xAD70\xB2E8\xC7A5 \xBC1C\xD0C4";
		}
		else if (!ConvertUtf8ToWide(boss.strDisplayName, strBossTitle) || strBossTitle.empty())
		{
			strBossTitle = L"BOSS";
		}

		// 측정한 글자 높이와 제목 슬롯 높이의 비율로 배율을 구한다. 위치는 축별 viewport 배율, 글자 크기는 작은 축 배율을 사용한다.
		const float2_t vTitleMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG760"), strBossTitle.c_str());

		const f32_t fTitleScale = (vTitleMeasured.y > 0.f) ? (fTitleHeight / vTitleMeasured.y) : 1.f;
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YG760"),
			strBossTitle.c_str(),
			float2_t((fTitleX + fTitleWidth * 0.5f) * textScaleX, (fTitleY + fTitleHeight * 0.5f) * textScaleY),
			XMVectorSet(1.f, 0.31f, 0.24f, 1.f),
			0.f,
			float2_t(0.5f, 0.5f),
			fTitleScale * textUiScale);
	}

	// Boss_HPText는 현재 / 최대 HP, Boss_BarCountText는 두 줄 이상 남은 다중 체력 보스의 X 줄 수를 표시한다.
	f32_t fHpTextX = 0.f, fHpTextY = 0.f, fHpTextWidth = 0.f, fHpTextHeight = 0.f;

	if (m_pBossUIView->Get_SlotRect("Boss_HPText", fHpTextX, fHpTextY, fHpTextWidth, fHpTextHeight))
	{
		const wstring strHpNumbers = std::to_wstring(boss.iCurrentHp) + L" / " + std::to_wstring(boss.iMaximumHp);

		// HP 숫자도 글자 측정 높이에 대한 슬롯 높이 비율을 사용한다. 측정 높이가0 이하이면 배율1을 기본으로 쓴다.
		const float2_t vHpMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG760"), strHpNumbers.c_str());

		const f32_t fHpScale = (vHpMeasured.y > 0.f) ? (fHpTextHeight / vHpMeasured.y) : 1.f;
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YG760"),
			strHpNumbers.c_str(),
			float2_t((fHpTextX + fHpTextWidth * 0.5f) * textScaleX, (fHpTextY + fHpTextHeight * 0.5f) * textScaleY),
			Colors::White,
			0.f,
			float2_t(0.5f, 0.5f),
			fHpScale * textUiScale);
	}

	if (isMultiBar && iBarsRemaining > 1u)
	{
		f32_t fCountX = 0.f, fCountY = 0.f, fCountWidth = 0.f, fCountHeight = 0.f;

		if (m_pBossUIView->Get_SlotRect("Boss_BarCountText", fCountX, fCountY, fCountWidth, fCountHeight))
		{
			const wstring strBarCount = L"X " + std::to_wstring(iBarsRemaining);
			const float2_t vCountMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YG760"), strBarCount.c_str());

			const f32_t fCountScale = (vCountMeasured.y > 0.f) ? (fCountHeight / vCountMeasured.y) : 1.f;
			CGameInstance::Get().Draw_Text(
				TEXT("Font_YG760"),
				strBarCount.c_str(),
				float2_t((fCountX + fCountWidth * 0.5f) * textScaleX, (fCountY + fCountHeight * 0.5f) * textScaleY),
				Colors::White,
				0.f,
				float2_t(0.5f, 0.5f),
				fCountScale * textUiScale);
		}
	}
}

void CRaidHUDPresenter::RenderEstherGaugeText(const CSkillWindowView* skillWindow)
{
	/* 이 문자는 에스더 창의 슬롯 rect를 사용하므로 현재 레이드·최대 게이지·스킬 창·플레이어
	유효성을 먼저 확인한다. Update_EstherGauge의 추가 미니게임 숨김 조건까지 이 함수가 재검사하는 것은 아니다. */
	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	const bool_t isRaidArena =
		ETOUI(LEVEL::VALTAN_ARENA) == currentLevel || ETOUI(LEVEL::KOUKUSAYDON_ARENA) == currentLevel;

	if (nullptr == m_pEstherUIView || !isRaidArena)
	{
		return;
	}

	const uint32_t maximum = CCombatHUDViewModel::Get().Get_EstherGaugeMaximum();

	if (0u == maximum || (nullptr != skillWindow && skillWindow->Is_Open()) ||
		!CCombatHUDViewModel::Get().Get_Player().isValid)
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	/* 초상화 아래 키판에 Ctrl+Z/X/C의 축약 표기를 중앙 정렬한다. 최대 게이지 전에는 흰색,
	도달 후에는 금색(#FFD200)을 쓰며, 글자 높이는 1080p 기준 12px를 720p 기준으로 환산한다. */
	const uint32_t gauge = CCombatHUDViewModel::Get().Get_EstherGauge();

	const vector_t vColor = gauge >= maximum ? XMVectorSet(1.f, 210.f / 255.f, 0.f, 1.f) : Colors::White;
	// CRaidHUDPresenter::RenderEstherGaugeText의 KEY_LABELS 표에서 한 행을 구성한다. pPlateSlot, pLabel를 같은 행에서 읽는다.
	struct ESTHER_KEY_LABEL
	{
		const char_t* pPlateSlot;
		const wchar_t* pLabel;
	};
	constexpr ESTHER_KEY_LABEL KEY_LABELS[] = {
		{"Esther_Slot1_KeyBg", L"C+Z"},
		{"Esther_Slot2_KeyBg", L"C+X"},
		{"Esther_Slot3_KeyBg", L"C+C"},
	};
	constexpr f32_t LABEL_HEIGHT = 12.f * (2.f / 3.f);

	for (const ESTHER_KEY_LABEL& Label : KEY_LABELS)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		// 판단 1. 레이아웃에서 이 슬롯의 사각형을 얻은 뒤에야 화면 위치를 결정할 수 있다. 조회가 실패하면 그 좌표를 사용하지 않는다.
		if (!m_pEstherUIView->Get_SlotRect(Label.pPlateSlot, fX, fY, fWidth, fHeight))
		{
			continue;
		}

		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), Label.pLabel);

		const f32_t fScale = (vMeasured.y > 0.f) ? (LABEL_HEIGHT / vMeasured.y) : 1.f;

		/* 원본 키판의 y+5, 높이 22px 배치를 기준으로 중심을 위쪽에서 16px 아래에 둔다. */
		const f32_t fCenterX = fX + fWidth * 0.5f;
		const f32_t fCenterY = fY + 16.f * (2.f / 3.f);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			Label.pLabel,
			float2_t(fCenterX * textScaleX + 1.f, fCenterY * textScaleY + 1.f),
			XMVectorSet(0.f, 0.f, 0.f, 220.f / 255.f),
			0.f,
			float2_t(0.5f, 0.5f),
			fScale * textUiScale);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			Label.pLabel,
			float2_t(fCenterX * textScaleX, fCenterY * textScaleY),
			vColor,
			0.f,
			float2_t(0.5f, 0.5f),
			fScale * textUiScale);
	}
}

void CRaidHUDPresenter::RenderDamageNumbers(const CSkillWindowView* skillWindow)
{
	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	if (!player.isValid || player.iServerTick < m_iLastRenderedDamageServerTick)
	{
		m_iLastRenderedDamageServerTick = 0u;
		m_FloatingDamageNumbers.clear();
	}

	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	// 콜로세움도 Server 피해 이벤트를 같은 폰트로 표시하므로 공용 HUD 경로를 허용한다.
	if (currentLevel != ETOUI(LEVEL::COLOSSEUM) && currentLevel != ETOUI(LEVEL::BERN) &&
		currentLevel != ETOUI(LEVEL::VALTAN_ARENA) && currentLevel != ETOUI(LEVEL::DEVELOPMENT) &&
		currentLevel != ETOUI(LEVEL::CHARACTER_SELECT) && currentLevel != ETOUI(LEVEL::KOUKUSAYDON_ARENA))
	{
		return;
	}

	if (CUIInputRouter::Get().Is_CinematicSuppressed())
	{
		for (const auto& event : CCombatHUDViewModel::Get().Get_DamageEvents())
		{
			m_iLastRenderedDamageServerTick = (std::max)(m_iLastRenderedDamageServerTick, event.iServerTick);
		}

		m_FloatingDamageNumbers.clear();
		return;
	}

	if (nullptr != skillWindow && skillWindow->Is_Open())
	{
		return;
	}

	/* 아래 값은 피해 숫자에 쓰는 30fps 배율 키다. 5프레임까지 2.65배로 커지고 18프레임에
	1배로 돌아온다. 글자 크기는 1080p 기준 32px로 계산하며, 위치와 종료 투명도는
	아래 화면 좌표 변환·fade 처리에서 별도로 적용한다. */
	constexpr f32_t DAMAGE_TIMELINE_FPS = 30.f;
	constexpr f32_t DAMAGE_SCALE_NORMAL[] = {
		1.00f,
		1.25f,
		2.00f,
		2.33f,
		2.65f,
		2.60f,
		2.55f,
		2.50f,
		2.17f,
		1.83f,
		1.50f,
		1.37f,
		1.26f,
		1.16f,
		1.09f,
		1.04f,
		1.01f,
		1.00f};

	/* 회복 숫자는 전체 구간에서 1.5배를 유지한다. */
	constexpr f32_t DAMAGE_SCALE_HEAL = 1.5f;
	constexpr f32_t DAMAGE_FONT_PX_START = 32.f;

	/* 배율 키를 모두 지난 뒤에는 마지막 크기를 유지한다. 유지·사라짐 시간은 아래
	상수로 정하고, 숫자 위치는 유지한 채 종료 구간의 알파만 줄인다. */
	constexpr f64_t DAMAGE_HOLD_SECONDS = 0.25;
	constexpr f64_t DAMAGE_FADE_SECONDS = 0.25;
	constexpr f64_t DAMAGE_NUMBER_LIFETIME_SECONDS =
		std::size(DAMAGE_SCALE_NORMAL) / DAMAGE_TIMELINE_FPS + DAMAGE_HOLD_SECONDS + DAMAGE_FADE_SECONDS;

	/* 피해 숫자 애니메이션을 동시에 보관할 최대 개수는 20개다. */
	constexpr size_t MAX_FLOATING_DAMAGE_NUMBERS = 20u;

	/* Get_DamageEvents는 이전에 보관한 타격도 반환하므로 마지막 처리 Server tick보다
	새로운 사건만 숫자로 만든다. 배열 위치 대신 tick을 기억해 앞쪽 항목 제거에 영향받지 않는다. */
	const vector<HUD_DAMAGE_EVENT>& damageEvents = CCombatHUDViewModel::Get().Get_DamageEvents();

	/* 이번 순회를 시작할 때의 커서와 비교한다. 같은 snapshot의 여러 타격이 같은 tick을
	가지므로 루프 안에서 비교 기준을 앞당기면 같은 tick의 후속 타격을 놓칠 수 있다. */
	const uint32_t iSpawnedUpToTick = m_iLastRenderedDamageServerTick;
	const auto* arena =
		currentLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA) ? CLevel_KoukuSaydonArena::Get_Active() : nullptr;

	// 판단 1. m_FloatingDamageNumbers에 넣을 값은 damageEvents의 각 항목에서 가져온다.
	for (const HUD_DAMAGE_EVENT& damageEvent : damageEvents)
	{
		if (damageEvent.iServerTick <= iSpawnedUpToTick)
		{
			continue;
		}

		m_iLastRenderedDamageServerTick = (std::max)(m_iLastRenderedDamageServerTick, damageEvent.iServerTick);

		if (arena &&
			!arena->Should_ShowDamageWorldUI(damageEvent.Event.iTargetNetEntityId, damageEvent.Event.iSourcePlayerId))
		{
			continue;
		}

		/* 카드 조각은 해당 문양을 배정받은 사냥꾼에게만 보이도록 로컬 플레이어 ID를 확인한다. */
		if (LostArk::Shared::MECHANIC_CARD_SYMBOL::NONE != damageEvent.Event.eCardMazeSuit &&
			damageEvent.Event.eCardMazeSuit != CCombatHUDViewModel::Get().Get_KoukuGimmick().eCardMazeSuit)
		{
			continue;
		}

		FLOATING_DAMAGE_NUMBER number{};
		number.iTargetNetEntityId = damageEvent.Event.iTargetNetEntityId;
		number.iSourcePlayerId = damageEvent.Event.iSourcePlayerId;
		number.dSpawnSeconds = Product_Now_Seconds();
		number.vWorldPosition =
			float3_t(damageEvent.Event.fPositionX, damageEvent.Event.fPositionY, damageEvent.Event.fPositionZ);
		number.iAmount = damageEvent.Event.iAmount;
		number.isOutgoing = damageEvent.Event.isOutgoing;
		number.eCardMazeSuit = damageEvent.Event.eCardMazeSuit;
		number.eHitFlag = damageEvent.Event.eHitFlag;
		/* 한 번에 발생한 숫자가 한 점에 겹치지 않도록 타격별 초기 오프셋을 만든다.
		아래 범위는 이 프로젝트의 화면 공간 분산값이다. */
		{
			static std::mt19937 scatterRandom{std::random_device{}()};
			std::uniform_real_distribution<f32_t> spreadX(-42.f, 42.f);
			std::uniform_real_distribution<f32_t> spreadY(-26.f, 12.f);
			number.fScatterX = spreadX(scatterRandom);
			number.fScatterY = spreadY(scatterRandom);
		}
		m_dLastDamageSeconds = number.dSpawnSeconds;

		if (number.iAmount != 0u || number.eHitFlag == LostArk::Shared::DAMAGE_HIT_FLAG::INVINCIBLE)
		{
			m_FloatingDamageNumbers.push_back(number);
		}

		const auto appendSuccess = [&](const uint8_t kind, const f32_t offsetY)
		{
			auto success = number;
			success.iMechanicSuccess = kind;
			success.fScatterX = 0.f;
			success.fScatterY = offsetY;
			m_FloatingDamageNumbers.push_back(success);
		};

		if (damageEvent.Event.isCounterSuccess)
		{
			appendSuccess(1u, -64.f);
		}

		if (damageEvent.Event.isStaggerSuccess)
		{
			appendSuccess(2u, damageEvent.Event.isCounterSuccess ? -104.f : -64.f);
		}
	}

	/* 피해 숫자 표시 옵션을 꺼도 위에서 사건 커서는 진행시켜 다시 켤 때 지난 타격을 재생하지 않는다. */
	if (!CUserSettings::Get().Is_DamageNumberShown())
	{
		std::erase_if(
			m_FloatingDamageNumbers,
			[](const auto& number)
			{
				return number.iMechanicSuccess == 0u;
			});
	}

	while (m_FloatingDamageNumbers.size() > MAX_FLOATING_DAMAGE_NUMBERS)
	{
		// 같은 tick의 연속 숫자가 카운터·무력화 성공 문구를 첫 렌더 전에 밀어내지 않게 한다.
		const auto amount = std::find_if(
			m_FloatingDamageNumbers.begin(),
			m_FloatingDamageNumbers.end(),
			[](const auto& number)
			{
				return number.iMechanicSuccess == 0u;
			});

		m_FloatingDamageNumbers.erase(
			amount == m_FloatingDamageNumbers.end() ? m_FloatingDamageNumbers.begin() : amount);
	}

	const f64_t dNow = Product_Now_Seconds();

	m_FloatingDamageNumbers.erase(
		std::remove_if(
			m_FloatingDamageNumbers.begin(),
			m_FloatingDamageNumbers.end(),
			[dNow](const FLOATING_DAMAGE_NUMBER& number)
			{
				return dNow - number.dSpawnSeconds >= DAMAGE_NUMBER_LIFETIME_SECONDS;
			}),
		m_FloatingDamageNumbers.end());

	if (m_FloatingDamageNumbers.empty())
	{
		return;
	}

	const float2_t viewportSize = CGameInstance::Get().Get_ViewportSize();

	if (viewportSize.x <= 0.f || viewportSize.y <= 0.f)
	{
		return;
	}

	const matrix_t view = XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::VIEW));

	const matrix_t projection = XMLoadFloat4x4(CGameInstance::Get().Get_Transform(D3DTS::PROJ));

	/* 전투 글자 크기 옵션(75~300%)을 전체 배율 애니메이션에 함께 적용한다. */
	const f32_t stageScale = viewportSize.y / 1080.f * CUserSettings::Get().Get_DamageFontScale();

	/* 카드 조각은 타격 위치에 문양·조각·개수를 표시한다. 한글 문자열은 아래 universal
	   character name 표기를 유지하며 Font_EventDamage로 그린다. */
	const auto shardText = [](const LostArk::Shared::MECHANIC_CARD_SYMBOL suit, const uint64_t count) -> wstring
	{
		const wchar_t* name = L"\uBB38\uC591";

		switch (suit)
		{
		case LostArk::Shared::MECHANIC_CARD_SYMBOL::HEART:
			name = L"\uD558\uD2B8";
			break;
		case LostArk::Shared::MECHANIC_CARD_SYMBOL::SPADE:
			name = L"\uC2A4\uD398\uC774\uB4DC";
			break;
		case LostArk::Shared::MECHANIC_CARD_SYMBOL::CLUB:
			name = L"\uD074\uB85C\uBC84";
			break;
		case LostArk::Shared::MECHANIC_CARD_SYMBOL::DIAMOND:
			name = L"\uB2E4\uC774\uC544";
			break;
		default:
			break;
		}

		return wstring(name) + L" \uC870\uAC01 x " + std::to_wstring(count);
	};

	for (const FLOATING_DAMAGE_NUMBER& number : m_FloatingDamageNumbers)
	{
		if (arena && !arena->Should_ShowDamageWorldUI(number.iTargetNetEntityId, number.iSourcePlayerId))
		{
			continue;
		}

		const f64_t dAge = dNow - number.dSpawnSeconds;

		/* 해당 숫자의 프레임을 따라가되 키 범위를 지나면 마지막 배율을 유지한다. */
		const bool_t isHeal = LostArk::Shared::DAMAGE_HIT_FLAG::HEAL == number.eHitFlag;

		/* 치명타 여부는 아래 색상 분기에서 표현하고 배율 곡선은 일반 피해와 공유한다. */
		const f32_t* pCurve = DAMAGE_SCALE_NORMAL;
		const size_t iCurveKeys = std::size(DAMAGE_SCALE_NORMAL);
		const f32_t fFrame = static_cast<f32_t>(dAge) * DAMAGE_TIMELINE_FPS;
		f32_t fTimelineScale = DAMAGE_SCALE_HEAL;

		if (!isHeal)
		{
			const size_t iKey = (std::min)(static_cast<size_t>((std::max)(fFrame, 0.f)), iCurveKeys - 1u);
			const size_t iNext = (std::min)(iKey + 1u, iCurveKeys - 1u);
			const f32_t fBlend = (std::clamp)(fFrame - static_cast<f32_t>(iKey), 0.f, 1.f);
			fTimelineScale = pCurve[iKey] + (pCurve[iNext] - pCurve[iKey]) * fBlend;
		}

		const f32_t fFontPx = DAMAGE_FONT_PX_START * fTimelineScale;

		/* 숫자의 위치는 유지하고 마지막 구간에서만 알파를 줄인다. */
		const f64_t dTimeline = iCurveKeys / DAMAGE_TIMELINE_FPS;
		const f32_t fAlpha =
			dAge <= dTimeline + DAMAGE_HOLD_SECONDS
				? 1.f
				: 1.f - (std::clamp)(static_cast<f32_t>((dAge - dTimeline - DAMAGE_HOLD_SECONDS) / DAMAGE_FADE_SECONDS),
									 0.f,
									 1.f);

		/* 사건의 월드 바닥 위치에서 조금 위를 기준점으로 잡고 투영한 뒤 화면 공간 오프셋을 더한다. */
		const vector_t vProjected = XMVector3Project(
			XMVectorSet(number.vWorldPosition.x, number.vWorldPosition.y + 1.f, number.vWorldPosition.z, 1.f),
			0.f,
			0.f,
			viewportSize.x,
			viewportSize.y,
			0.f,
			1.f,
			projection,
			view,
			XMMatrixIdentity());

		if (XMVectorGetZ(vProjected) < 0.f || XMVectorGetZ(vProjected) > 1.f)
		{
			continue;
		}

		const bool_t isShard = LostArk::Shared::MECHANIC_CARD_SYMBOL::NONE != number.eCardMazeSuit;
		const bool_t isInvincible = LostArk::Shared::DAMAGE_HIT_FLAG::INVINCIBLE == number.eHitFlag;
		const bool_t isAbsorb = LostArk::Shared::DAMAGE_HIT_FLAG::ABSORB == number.eHitFlag;
		const wstring strAmount = number.iMechanicSuccess == 1u   ? L"\uCE74\uC6B4\uD130"
								  : number.iMechanicSuccess == 2u ? L"\uBB34\uB825\uD654"
								  : isInvincible                  ? L"\uBB34\uC801"
								  : isAbsorb                      ? L"\uD761\uC218"
								  : isShard                       ? shardText(number.eCardMazeSuit, number.iAmount)
																  : Format_ThousandsSeparated(number.iAmount);
		const float2_t vMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_EventDamage"), strAmount.c_str());

		const f32_t fScale = vMeasured.y > 0.f ? (fFontPx * stageScale) / vMeasured.y : 1.f;

		/* 나가는 피해는 흰색, 받는 피해는 빨간색을 기본으로 한다. Server가 전달한 hit flag에
		따라 치명타·빗나감·회복·흡수·무적의 색을 아래에서 덮어쓴다. 어떤 flag를 발행할지는
		이 렌더 함수가 판정하지 않는다. */
		vector_t vColor = number.isOutgoing ? XMVectorSet(1.f, 1.f, 1.f, fAlpha) : XMVectorSet(1.f, 0.f, 0.f, fAlpha);

		switch (number.eHitFlag)
		{
		case LostArk::Shared::DAMAGE_HIT_FLAG::CRITICAL:
		case LostArk::Shared::DAMAGE_HIT_FLAG::CRITICAL_DAMAGE_REDUCED:
			vColor = XMVectorSet(1.f, 204.f / 255.f, 0.f, fAlpha);
			break;
		case LostArk::Shared::DAMAGE_HIT_FLAG::MISS:
			vColor = XMVectorSet(0.6f, 0.6f, 0.6f, fAlpha);
			break;
		case LostArk::Shared::DAMAGE_HIT_FLAG::HEAL:
			vColor = XMVectorSet(0.f, 1.f, 0.f, fAlpha);
			break;
		case LostArk::Shared::DAMAGE_HIT_FLAG::ABSORB:
			vColor = XMVectorSet(0.2f, 0.65f, 1.f, fAlpha);
			break;
		case LostArk::Shared::DAMAGE_HIT_FLAG::INVINCIBLE:
			vColor = XMVectorSet(0.2f, 0.6f, 1.f, fAlpha);
			break;
		default:
			break;
		}

		/* 카드 조각은 피해 판정 대신 획득 표시이므로 흰색을 사용한다. */
		if (isShard)
		{
			vColor = XMVectorSet(1.f, 1.f, 1.f, fAlpha);
		}

		if (number.iMechanicSuccess == 1u)
		{
			vColor = XMVectorSet(0.15f, 0.55f, 1.f, fAlpha);
		}

		if (number.iMechanicSuccess == 2u)
		{
			vColor = XMVectorSet(1.f, 0.9f, 0.f, fAlpha);
		}

		const float2_t vDrawPosition(
			XMVectorGetX(vProjected) + number.fScatterX * stageScale,
			XMVectorGetY(vProjected) + number.fScatterY * stageScale);

		/* 밝은 배경에서도 글자를 읽을 수 있도록 색상 글자를 그리기 전에 주변 방향에 검은
		글자를 한 번씩 찍는다. 이 sprite font 경로는 흐림 필터 대신 외곽선을 근사한다. */
		const f32_t fGlowOffset = (std::max)(1.f, fFontPx * 0.06f * stageScale);
		const fvector_t vGlowColor = XMVectorSet(0.f, 0.f, 0.f, fAlpha);

		for (const float2_t& vStep :
			 {float2_t(-1.f, 0.f),
			  float2_t(1.f, 0.f),
			  float2_t(0.f, -1.f),
			  float2_t(0.f, 1.f),
			  float2_t(-0.7f, -0.7f),
			  float2_t(0.7f, -0.7f),
			  float2_t(-0.7f, 0.7f),
			  float2_t(0.7f, 0.7f)})
		{
			CGameInstance::Get().Draw_Text(
				TEXT("Font_EventDamage"),
				strAmount.c_str(),
				float2_t(vDrawPosition.x + vStep.x * fGlowOffset, vDrawPosition.y + vStep.y * fGlowOffset),
				vGlowColor,
				0.f,
				float2_t(0.5f, 0.5f),
				fScale);
		}

		CGameInstance::Get().Draw_Text(
			TEXT("Font_EventDamage"),
			strAmount.c_str(),
			vDrawPosition,
			vColor,
			0.f,
			float2_t(0.5f, 0.5f),
			fScale);

		if (number.eHitFlag == LostArk::Shared::DAMAGE_HIT_FLAG::DAMAGE_REDUCED ||
			number.eHitFlag == LostArk::Shared::DAMAGE_HIT_FLAG::CRITICAL_DAMAGE_REDUCED)
		{
			constexpr const wchar_t* label = L"\uD53C\uD574 \uAC10\uC18C";
			const float2_t measured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), label);

			const f32_t height = fFontPx * stageScale * 0.72f;
			const f32_t scale = measured.y > 0.f ? height / measured.y : fScale * 0.72f;
			const float2_t position(
				vDrawPosition.x,
				vDrawPosition.y + fFontPx * stageScale * 0.5f + height * 0.5f + 2.f * stageScale);

			CGameInstance::Get().Draw_Text(
				TEXT("Font_YoonGasiIIM"),
				label,
				float2_t(position.x + stageScale, position.y + stageScale),
				vGlowColor,
				0.f,
				float2_t(0.5f, 0.5f),
				scale);
			CGameInstance::Get().Draw_Text(
				TEXT("Font_YoonGasiIIM"),
				label,
				position,
				XMVectorSet(1.f, 1.f, 1.f, fAlpha),
				0.f,
				float2_t(0.5f, 0.5f),
				scale);
		}
	}
}

// Render의 HUD 텍스트 단계에서 발탄·쿠크의 사망 안내를 그린다. 유효한 DEAD snapshot과 Level이 게시한 rect가 모두 필요하다.
// 관전 중에는 제목·부활 질문만 생략하고 부활·관전 버튼 글자는 계속 그린다. 부활·관전 명령 처리는 Level이 맡는다.
void CRaidHUDPresenter::Render_DeathText()
{
	if (ETOUI(LEVEL::VALTAN_ARENA) != CGameInstance::Get().Get_CurrentLevelID() &&
		ETOUI(LEVEL::KOUKUSAYDON_ARENA) != CGameInstance::Get().Get_CurrentLevelID())
	{
		return;
	}

	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	// 판단 1. Get_DeadSceneTextRects 호출에 필요한 isValid의 조건을 먼저 확인한다. !player.isValid ||
	// LostArk::Shared::PLAYER_ACTION_STATE::DEAD != player.eAction인 경우에는 이 호출을 끝낸다.
	if (!player.isValid || LostArk::Shared::PLAYER_ACTION_STATE::DEAD != player.eAction)
	{
		return;
	}

	const HUD_DEADSCENE_TEXT_RECTS& rects = CCombatHUDViewModel::Get().Get_DeadSceneTextRects();

	if (!rects.isValid)
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	// 발탄·쿠크 Level의 Update_DeadScene이 자기 view의 제목·부활·관전·질문 슬롯 rect를 HUD view model에 값으로 전달한다.
	// CRaidHUDPresenter는 전달받은 기준 좌표에 viewport 배율을 적용해 해당 슬롯에 글자를 맞춘다.
	const wstring strTitle = L"\xC0AC\xB9DD\xD558\xC600\xC2B5\xB2C8\xB2E4"; // 사망하였습니다
	const float2_t vTitleMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strTitle.c_str());

	const f32_t fTitleScale = (vTitleMeasured.y > 0.f) ? (rects.fTitleHeight * 0.6f / vTitleMeasured.y) : 1.f;

	if (!rects.isSpectating)
	{
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			strTitle.c_str(),
			float2_t(
				(rects.fTitleX + rects.fTitleWidth * 0.5f) * textScaleX,
				(rects.fTitleY + rects.fTitleHeight * 0.5f) * textScaleY),
			Colors::White,
			0.f,
			float2_t(0.5f, 0.5f),
			fTitleScale * textUiScale);
	}

	const wstring strReviveLabel = L"\xBD80\xD65C"; // 부활
	const float2_t vReviveMeasured =
		CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strReviveLabel.c_str());

	const f32_t fReviveScale = (vReviveMeasured.y > 0.f) ? (rects.fReviveTextHeight * 0.55f / vReviveMeasured.y) : 1.f;
	CGameInstance::Get().Draw_Text(
		TEXT("Font_YoonGasiIIM"),
		strReviveLabel.c_str(),
		float2_t(
			(rects.fReviveTextX + rects.fReviveTextWidth * 0.5f) * textScaleX,
			(rects.fReviveTextY + rects.fReviveTextHeight * 0.5f) * textScaleY),
		Colors::White,
		0.f,
		float2_t(0.5f, 0.5f),
		fReviveScale * textUiScale);

	const wstring strSpectateLabel = L"\xAD00\xC804\xD558\xAE30"; // 관전하기
	const float2_t vSpectateMeasured =
		CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strSpectateLabel.c_str());

	const f32_t fSpectateScale =
		(vSpectateMeasured.y > 0.f) ? (rects.fSpectateHeight * 0.5f / vSpectateMeasured.y) : 1.f;

	CGameInstance::Get().Draw_Text(
		TEXT("Font_YoonGasiIIM"),
		strSpectateLabel.c_str(),
		float2_t(
			(rects.fSpectateX + rects.fSpectateWidth * 0.5f) * textScaleX,
			(rects.fSpectateY + rects.fSpectateHeight * 0.5f) * textScaleY),
		Colors::White,
		0.f,
		float2_t(0.5f, 0.5f),
		fSpectateScale * textUiScale);

	const wstring strReviveMessage = L"\xBD80\xD65C\xD558\xC2DC\xACA0\xC2B5\xB2C8\xAE4C?"; // 부활하시겠습니까?
	const float2_t vMessageMeasured =
		CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strReviveMessage.c_str());

	const f32_t fMessageScale = (vMessageMeasured.y > 0.f) ? (rects.fMessageHeight * 0.6f / vMessageMeasured.y) : 1.f;

	if (!rects.isSpectating)
	{
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			strReviveMessage.c_str(),
			float2_t(
				(rects.fMessageX + rects.fMessageWidth * 0.5f) * textScaleX,
				(rects.fMessageY + rects.fMessageHeight * 0.5f) * textScaleY),
			Colors::White,
			0.f,
			float2_t(0.5f, 0.5f),
			fMessageScale * textUiScale);
	}
}

// 발탄·쿠크가 게시한 클리어 제목과 선택적 버튼 rect를 읽어 글자를 그린다.
void CRaidHUDPresenter::Render_RaidClearText()
{
	// 두 아레나는 각자의 클리어 화면에서 읽은 rect를 같은 HUD_RAIDCLEAR_TEXT_RECTS로 전달한다. 실제 슬롯 이름·연출은 각 Level이 소유한다.
	// 판단 1. 클리어 판정·연출 시각·퇴장 요청은 Level이 소유하며 이 함수는 유효 flag별 텍스트만 제출한다.
	const uint32_t iRaidClearLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (ETOUI(LEVEL::VALTAN_ARENA) != iRaidClearLevel && ETOUI(LEVEL::KOUKUSAYDON_ARENA) != iRaidClearLevel)
	{
		return;
	}

	const HUD_RAIDCLEAR_TEXT_RECTS& rects = CCombatHUDViewModel::Get().Get_RaidClearTextRects();

	if (!rects.isValid && !rects.isButtonValid)
	{
		return;
	}

	const float2_t vTextViewportSize = CGameInstance::Get().Get_ViewportSize();

	const float textScaleX = vTextViewportSize.x / 1280.f;
	const float textScaleY = vTextViewportSize.y / 720.f;
	const float textUiScale = (std::min)(textScaleX, textScaleY);

	if (rects.isValid)
	{
		// 던전 클리어 제목은 현재 고정 한국어 문자열을 사용하며 이 함수에서 별도 localization key를 조회하지 않는다.
		const wstring strTitle = L"\xB358\xC804 \xD074\xB9AC\xC5B4"; // 던전 클리어
		const float2_t vTitleMeasured = CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strTitle.c_str());

		const f32_t fTitleScale = (vTitleMeasured.y > 0.f) ? (rects.fTitleHeight * 0.6f / vTitleMeasured.y) : 1.f;
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			strTitle.c_str(),
			float2_t(
				(rects.fTitleX + rects.fTitleWidth * 0.5f) * textScaleX,
				(rects.fTitleY + rects.fTitleHeight * 0.5f) * textScaleY),
			Colors::White,
			0.f,
			float2_t(0.5f, 0.5f),
			fTitleScale * textUiScale);
	}

	// "돌아가기"는 isButtonValid일 때 버튼 rect에 맞춰 그린다. 현재 발탄·쿠크 생산자는 이 flag를 켜지 않으므로 여기의 버튼 글자도 표시되지 않는다.
	if (rects.isButtonValid)
	{
		const wstring strReturnLabel = L"\xB3CC\xC544\xAC00\xAE30"; // 돌아가기
		const float2_t vReturnMeasured =
			CGameInstance::Get().Measure_Text(TEXT("Font_YoonGasiIIM"), strReturnLabel.c_str());

		const f32_t fScaleByHeight = (vReturnMeasured.y > 0.f) ? (rects.fButtonHeight * 0.6f / vReturnMeasured.y) : 1.f;
		const f32_t fScaleByWidth = (vReturnMeasured.x > 0.f) ? (rects.fButtonWidth * 0.85f / vReturnMeasured.x) : 1.f;
		const f32_t fReturnScale = (std::min)(fScaleByHeight, fScaleByWidth);
		CGameInstance::Get().Draw_Text(
			TEXT("Font_YoonGasiIIM"),
			strReturnLabel.c_str(),
			float2_t(
				(rects.fButtonX + rects.fButtonWidth * 0.5f) * textScaleX,
				(rects.fButtonY + rects.fButtonHeight * 0.5f) * textScaleY),
			Colors::White,
			0.f,
			float2_t(0.5f, 0.5f),
			fReturnScale * textUiScale);
	}
}

// 발탄 Level이 게시한 획득 알림의 이름·접미사·품질 문자열을 표시한다.
void CRaidHUDPresenter::Render_ItemAnnounceText()
{
	// 판단 1. 유효하지 않은 rect나 빈 이름은 전체 알림 글자를 생략한다. 인벤토리 지급·등급·품질 판정은 여기서 수행하지 않는다.
	if (ETOUI(LEVEL::VALTAN_ARENA) != CGameInstance::Get().Get_CurrentLevelID())
	{
		return;
	}

	const HUD_ITEMANNOUNCE_TEXT_RECTS& rects = CCombatHUDViewModel::Get().Get_ItemAnnounceTextRects();

	if (!rects.isValid || rects.strItemName.empty())
	{
		return;
	}

	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = vViewport.x / 1280.f;
	const f32_t fScaleY = vViewport.y / 720.f;

	// 기준 글자 높이16·품질12에 1920→1280 변환2/3과 현재 확대값1.3을 곱한다.
	// 최종 글자 높이는 viewport의 세로 배율을 사용하며 가로 배율은 위치 계산에만 사용한다.
	constexpr f32_t ITEM_ANNOUNCE_TEXT_SCALE = 1.3f;
	const f32_t fTextPx = 16.f * 2.f / 3.f * ITEM_ANNOUNCE_TEXT_SCALE * fScaleY;
	const f32_t fQualityPx = 12.f * 2.f / 3.f * ITEM_ANNOUNCE_TEXT_SCALE * fScaleY;

	// 이름과 접미사의 측정 폭을 합쳐 한 줄 전체를 가운데 맞춘다. 이름은 전달된 등급 RGB, 접미사는 흰색으로 그린다.
	f32_t fNameScale = 1.f, fSuffixScale = 1.f;
	const wstring_t strNameFont = UILabelFont::Resolve(TEXT("Font_YG760"), fTextPx, fNameScale);
	const wstring_t strSuffixFont = UILabelFont::Resolve(TEXT("Font_YG760"), fTextPx, fSuffixScale);
	const f32_t fNameWidth = CGameInstance::Get().Measure_Text(strNameFont, rects.strItemName.c_str()).x * fNameScale;

	const float2_t vSuffixSize = CGameInstance::Get().Measure_Text(strSuffixFont, rects.strSuffix.c_str());

	const f32_t fLineWidth = fNameWidth + vSuffixSize.x * fSuffixScale;
	const f32_t fLineLeft = std::round((rects.fTextX + rects.fTextWidth * 0.5f) * fScaleX - fLineWidth * 0.5f);
	const f32_t fLineTop =
		std::round((rects.fTextY + rects.fTextHeight * 0.5f) * fScaleY - vSuffixSize.y * fSuffixScale * 0.5f);

	// 입력 정수의 RGB 각 byte를0~1로 바꾸고 전달받은 alpha를 붙인다. alpha의 범위를 이 함수에서 다시 제한하지는 않는다.
	const auto Rgb = [](const uint32_t iRgb, const f32_t fAlpha)
	{
		return XMVectorSet(
			((iRgb >> 16) & 0xffu) / 255.f,
			((iRgb >> 8) & 0xffu) / 255.f,
			(iRgb & 0xffu) / 255.f,
			fAlpha);
	};
	const fvector_t vNameColor = Rgb(rects.iNameRgb, rects.fTextAlpha);
	CGameInstance::Get().Draw_Text(
		strNameFont,
		rects.strItemName.c_str(),
		float2_t(fLineLeft, fLineTop),
		vNameColor,
		0.f,
		float2_t(0.f, 0.f),
		fNameScale);
	CGameInstance::Get().Draw_Text(
		strSuffixFont,
		rects.strSuffix.c_str(),
		float2_t(std::round(fLineLeft + fNameWidth), fLineTop),
		XMVectorSet(1.f, 1.f, 1.f, rects.fTextAlpha),
		0.f,
		float2_t(0.f, 0.f),
		fSuffixScale);

	// Level이 전달한 품질 제목은 중앙, 값은 오른쪽에 맞춘다. 등급별 색·문자열·alpha도 Level의 표시값을 사용한다.
	UILabelFont::Draw_Centered(
		TEXT("Font_YG760"),
		L"\xD488\xC9C8",
		(rects.fQualityLabelX + rects.fQualityLabelWidth * 0.5f) * fScaleX,
		(rects.fQualityLabelY + rects.fQualityLabelHeight * 0.5f) * fScaleY,
		fQualityPx,
		XMVectorSet(1.f, 1.f, 1.f, rects.fQualityAlpha));
	f32_t fValueScale = 1.f;
	const wstring_t strValueFont = UILabelFont::Resolve(TEXT("Font_YG760"), fQualityPx, fValueScale);
	const float2_t vValueSize = CGameInstance::Get().Measure_Text(strValueFont, rects.strQualityValue.c_str());
	CGameInstance::Get().Draw_Text(
		strValueFont,
		rects.strQualityValue.c_str(),
		float2_t(
			std::round((rects.fQualityValueX + rects.fQualityValueWidth) * fScaleX - vValueSize.x * fValueScale),
			std::round(
				(rects.fQualityValueY + rects.fQualityValueHeight * 0.5f) * fScaleY -
				vValueSize.y * fValueScale * 0.5f)),
		Rgb(rects.iQualityRgb, rects.fQualityAlpha),
		0.f,
		float2_t(0.f, 0.f),
		fValueScale);
}
NS_END
