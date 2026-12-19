#include "PlayerWindowSet.h"
#include "Client_StdDefines.h"
#include "RaidHUDPresenter.h"
#include "ItemUpgradeWindow.h"
#include "CombatAnalysisFrameView.h"
#include "DungeonTimerView.h"
#include "MinimapView.h"
#include "SkillWindowView.h"
#include "InventoryView.h"
#include "DurabilityHudView.h"
#include "CharacterInfoWindowView.h"
#include "AvatarBookWindowView.h"
#include "CharacterPortraitRenderer.h"
#include "HonorTitleWindowView.h"
#include "WorldMapWindowView.h"
#include "SongCastGaugeView.h"
#include "PartyWindowView.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "Level_Bern.h"
#include "Level_CharacterSelect.h"
#include "Level_Development.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "UIInputRouter.h"
#include "UITextOcclusion.h"
#include "SystemOptionWindowView.h"
#include "VehicleWindowView.h"

NS_BEGIN(Client)
// Render의 텍스트 pass가 이 목록을 읽으며 닫힌 view의 rect 노출 여부는 각 view가 판단한다.
void CPlayerWindowSet::Register_UITextOccluders()
{
	// 판단 1. Update 끝에서 현재 제품 창·HUD의 화면 pixel 영역과 layer를 수집한다.
	auto* const systemOptions = Find_SystemOptionWindow();
	auto* const vehicleWindow = Find_VehicleWindow();
	CUITextOcclusion& Occlusion = CUITextOcclusion::Get();

	f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

	// sprite 생성 순서와 같은 창 layer를 사용해 화면 rect를 occluder로 등록한다.
	if (nullptr != m_pInventoryView && m_pInventoryView->Get_ScreenRect(fX, fY, fWidth, fHeight))
	{
		Occlusion.Add_Occluder(UI_TEXT_LAYER::WINDOW_INVENTORY, fX, fY, fWidth, fHeight);
	}

	Register_ServiceWindowOccluders();

	if (nullptr != m_pCharacterInfoView && m_pCharacterInfoView->Get_ScreenRect(fX, fY, fWidth, fHeight))
	{
		Occlusion.Add_Occluder(UI_TEXT_LAYER::WINDOW_CHARACTER_INFO, fX, fY, fWidth, fHeight);
	}

	if (nullptr != m_pAvatarBookView && m_pAvatarBookView->Get_ScreenRect(fX, fY, fWidth, fHeight))
	{
		Occlusion.Add_Occluder(UI_TEXT_LAYER::WINDOW_AVATAR_BOOK, fX, fY, fWidth, fHeight);
	}

	if (nullptr != vehicleWindow && vehicleWindow->Get_ScreenRect(fX, fY, fWidth, fHeight))
	{
		Occlusion.Add_Occluder(UI_TEXT_LAYER::WINDOW_VEHICLE, fX, fY, fWidth, fHeight);
	}

	if (nullptr != m_pHonorTitleWindowView && m_pHonorTitleWindowView->Get_ScreenRect(fX, fY, fWidth, fHeight))
	{
		Occlusion.Add_Occluder(UI_TEXT_LAYER::WINDOW_HONOR_TITLE, fX, fY, fWidth, fHeight);
	}

	if (nullptr != m_pWorldMapWindowView && m_pWorldMapWindowView->Get_ScreenRect(fX, fY, fWidth, fHeight))
	{
		Occlusion.Add_Occluder(UI_TEXT_LAYER::WINDOW_WORLD_MAP, fX, fY, fWidth, fHeight);
	}

	if (nullptr != systemOptions && systemOptions->Get_ScreenRect(fX, fY, fWidth, fHeight))
	{
		Occlusion.Add_Occluder(UI_TEXT_LAYER::WINDOW_SYSTEM_OPTION, fX, fY, fWidth, fHeight);
	}

	// 재련의 대기·결과 화면도 전체 창 배경 영역을 사용한다. 중앙 panel만 등록하면 양옆 목록 위로 월드 이름표가 보인다.
	m_ItemUpgrade.Register_TextOccluder();

	// 파티 HUD를 표시하는 Level에서만 해당 view의 가림 영역을 등록한다.
	const uint32_t iLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (nullptr != m_pPartyWindowView && (ETOUI(LEVEL::BERN) == iLevel || ETOUI(LEVEL::VALTAN_ARENA) == iLevel ||
										  ETOUI(LEVEL::KOUKUSAYDON_ARENA) == iLevel))
	{
		m_pPartyWindowView->Register_TextOccluders();
	}

	// MVP 결과와 캐릭터 생성은 viewport 전체를 가린다. Bern의 입장 창은 해당 Level이 별도로 등록한다.
	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	if (CRaidHUDPresenter::Is_MvpResultPageOpen())
	{
		Occlusion.Add_Occluder(UI_TEXT_LAYER::PAGE, 0.f, 0.f, vViewport.x, vViewport.y);
	}

	if (ETOUI(LEVEL::CHARACTER_SELECT) == iLevel && nullptr != CLevel_CharacterSelect::Get_Active() &&
		CLevel_CharacterSelect::Get_Active()->Is_CustomizingOpen())
	{
		Occlusion.Add_Occluder(UI_TEXT_LAYER::MODAL, 0.f, 0.f, vViewport.x, vViewport.y);
	}
}

// HUD 텍스트 레이어에서 던전 타이머를 그린다.
void CPlayerWindowSet::Render_DungeonTimerText()
{
	if (m_pDungeonTimerView)
	{
		CUITextLayerScope TimerText(UI_TEXT_LAYER::HUD);

		m_pDungeonTimerView->Render();
	}
}

// 전투 분석은 HUD 레이어, 인벤토리 글자는 인벤토리 창 레이어에서 각각 그린다.
void CPlayerWindowSet::Render_AnalysisAndInventoryText()
{
	{
		CUITextLayerScope HudText(UI_TEXT_LAYER::HUD);

		// 판단 1. m_pCombatAnalysisView의 참조를 얻은 경우에만 멤버 Render_Text에 접근한다.
		if (nullptr != m_pCombatAnalysisView)
		{
			m_pCombatAnalysisView->Render_Text();
		}
	}
	{
		CUITextLayerScope WindowText(UI_TEXT_LAYER::WINDOW_INVENTORY);

		if (nullptr != m_pInventoryView)
		{
			m_pInventoryView->Render_Text();
		}
	}
}

// 현재 레벨이 파티 UI를 표시하는 월드인지 확인한 뒤 해당 레벨에서만 파티 관련 텍스트를 그린다.
void CPlayerWindowSet::Render_PartyText()
{
	const uint32_t partyTextLevel = CGameInstance::Get().Get_CurrentLevelID();

	const bool_t bPartyTextLevel =
		ETOUI(LEVEL::BERN) == partyTextLevel || ETOUI(LEVEL::VALTAN_ARENA) == partyTextLevel ||
		ETOUI(LEVEL::KOUKUSAYDON_ARENA) == partyTextLevel || ETOUI(LEVEL::MAHARAKA) == partyTextLevel ||
		ETOUI(LEVEL::COLOSSEUM) == partyTextLevel;

	if (nullptr != m_pPartyWindowView && bPartyTextLevel)
	{
		m_pPartyWindowView->RenderText();
	}
}

// Occlusion.Apply에 UI_TEXT_LAYER::WINDOW_CHARACTER_INFO를 인자로 전달한다.
void CPlayerWindowSet::Render_CharacterAndAvatarText()
{
	auto& Occlusion = CUITextOcclusion::Get();
	Occlusion.Apply(UI_TEXT_LAYER::WINDOW_CHARACTER_INFO);

	// 판단 1. m_pCharacterInfoView의 참조를 얻은 경우에만 멤버 Render_Text에 접근한다.
	if (nullptr != m_pCharacterInfoView)
	{
		m_pCharacterInfoView->Render_Text();
	}

	Occlusion.Apply(UI_TEXT_LAYER::WINDOW_AVATAR_BOOK);

	if (nullptr != m_pAvatarBookView)
	{
		m_pAvatarBookView->Render_Text();
	}
}

// Occlusion.Apply에 UI_TEXT_LAYER::WINDOW_HONOR_TITLE를 인자로 전달한다.
void CPlayerWindowSet::Render_TitleAndMapText()
{
	auto& Occlusion = CUITextOcclusion::Get();
	Occlusion.Apply(UI_TEXT_LAYER::WINDOW_HONOR_TITLE);

	// 판단 1. m_pHonorTitleWindowView의 참조를 얻은 경우에만 멤버 Render_Text에 접근한다.
	if (nullptr != m_pHonorTitleWindowView)
	{
		m_pHonorTitleWindowView->Render_Text();
	}

	Occlusion.Apply(UI_TEXT_LAYER::WINDOW_WORLD_MAP);

	if (nullptr != m_pWorldMapWindowView)
	{
		m_pWorldMapWindowView->Render_Text();
	}
}

// Occlusion.Apply에 UI_TEXT_LAYER::HUD를 인자로 전달한다.
void CPlayerWindowSet::Render_SongGaugeText()
{
	auto& Occlusion = CUITextOcclusion::Get();
	Occlusion.Apply(UI_TEXT_LAYER::HUD);

	// 판단 1. m_pSongCastGaugeView의 참조를 얻은 경우에만 멤버 Render_Text에 접근한다.
	if (nullptr != m_pSongCastGaugeView)
	{
		m_pSongCastGaugeView->Render_Text();
	}
}

// Render의 텍스트 단계가 미니맵 view에 출력을 위임한다. 대상 view가 없으면 건너뛴다.
void CPlayerWindowSet::Render_MinimapText()
{
	// 판단 1. m_pMinimapView의 참조를 얻은 경우에만 멤버 RenderText에 접근한다.
	if (nullptr != m_pMinimapView)
	{
		m_pMinimapView->RenderText();
	}
}
NS_END
