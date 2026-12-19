#include "ClientUIManager.h"
#include "Client_StdDefines.h"
#include "GameInstance.h"
#include "UIInputRouter.h"

// 처음 호출될 때 생성한 함수 지역 CClientUIManager 인스턴스를 이후 호출에서도 같은 참조로 돌려준다.
// 호출 위치 · CLevel_Bern::Advance_ServiceNpcWalk(Level_Bern.cpp)
CClientUIManager& CClientUIManager::Get()
{
	static CClientUIManager manager;

	return manager;
}

NS_BEGIN(Client)

CLobbyScreens& CClientUIManager::Lobby()
{
	return m_Lobby;
}

void CClientUIManager::Open_ItemUpgradeWindow()
{
	m_ItemUpgrade.Open();
}

CRaidHUDPresenter& CClientUIManager::RaidHUD()
{
	return m_RaidHUD;
}

CItemUpgradeWindow& CClientUIManager::ItemUpgrade()
{
	return m_ItemUpgrade;
}

CCombatHUDPresenter& CClientUIManager::Get_CombatHUD()
{
	return m_CombatHUD;
}

CPlayerWindowSet& CClientUIManager::PlayerWindows()
{
	return m_PlayerWindows;
}

// 관전 대상이 바뀌면 현재 표시 가능한 UI의 수치만 다시 투영한다.
void CClientUIManager::Refresh_RaidHudPresentation()
{
	// 판단 1. 입력은 프레임 처음에 처리했다. 여기서는 관전 대상이 실제로 바뀐 경우의 표시만 Update_Late 전에 맞춘다.
	if (!m_bRaidWindowsReady || !m_CombatHUD.Refresh_CombatHUDSubject(true) || Is_RuntimeUIScreenSuppressed())
	{
		return;
	}

	m_PlayerWindows.Refresh_SpectatorWindows();

	const CSkillWindowView* skillWindow = m_PlayerWindows.Find_SkillWindow();

	m_RaidHUD.Update_Bars(static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID()), 0.f, skillWindow);
}

// 시네마틱 입력 억제 및 현재 레벨 조건으로 제품 UI 화면을 숨겨야 하는지 결정한다.
bool_t CClientUIManager::Is_RuntimeUIScreenSuppressed()
{
	return CUIInputRouter::Get().Is_CinematicSuppressed() ||
		   ETOUI(LEVEL::LOADING) == CGameInstance::Get().Get_CurrentLevelID();
}

void CClientUIManager::Open_ShipWindow()
{
	m_PlayerWindows.Open_ShipWindow();
}

// 시스템 옵션 창 열기를 플레이어 창 관리자에 전달해 같은 UI 상태와 레이아웃 인스턴스를 사용한다.
void CClientUIManager::Open_SystemOptionsWindow()
{
	m_PlayerWindows.Open_SystemOptionsWindow();
}

// 수리 창 열기를 플레이어 창 관리자로 전달한다. 창과 레이아웃의 수명은 해당 관리자가 담당한다.
void CClientUIManager::Open_RepairWindow()
{
	m_PlayerWindows.Open_RepairWindow();
}

// 상점에 대응하는 NPC 배치 ID를 함께 전달해 플레이어 창 관리자가 해당 상점 화면을 열게 한다.
void CClientUIManager::Open_ShopWindow(const string& npcPlacementId)
{
	m_PlayerWindows.Open_ShopWindow(npcPlacementId);
}

// 플레이어 창 관리자의 수리 창 닫기 경로를 호출해 활성 수리 화면을 정리한다.
void CClientUIManager::Close_RepairWindow()
{
	m_PlayerWindows.Close_RepairWindow();
}

bool_t CClientUIManager::Is_RepairWindowOpen() const
{
	return m_PlayerWindows.Is_RepairWindowOpen();
}

bool_t CClientUIManager::Has_RepairWindow() const
{
	return m_PlayerWindows.Has_RepairWindow();
}

CClientUIManager::~CClientUIManager() = default;

// 레이드 창 투영과 플레이어 UI 자원을 해제하고 입력 요청 순번을 초기화해 다음 UI 세션으로 넘어갈 상태를 정리한다.
void CClientUIManager::Shutdown()
{
	Disable_RaidWindowProjection();
	m_PlayerWindows.Release_ServiceAndOptionWindows();
	m_Input.Shutdown_Input();
	m_CombatHUD.Shutdown();
	m_ItemUpgrade.Shutdown();
	m_RaidHUD.Shutdown();
	m_Input.Reset_ItemRequestSequence();
}
NS_END
