#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "PlayerWindowSet.h"
#include "PlayerUIInput.h"
#include "CombatHUDPresenter.h"
#include "ItemUpgradeWindow.h"
#include "RaidHUDPresenter.h"
#include "LobbyScreens.h"

NS_BEGIN(Client)

class CPlayerController;
class CCharacterSelectWindowView;
class CKoukuSaydonPresentationPlayer;
class CRenderingProfileService;
// 제품 창을 여는 외부 명령과 프레임의 입력·표시를 연결한다. View의 장치 참조는 앱 종료 때 명시적으로 반납한다.
class CClientUIManager final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CClientUIManager& operator=(const CClientUIManager&) = delete;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CClientUIManager(const CClientUIManager&) = delete;

private:
	// CClientUIManager의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CClientUIManager() = default;
	~CClientUIManager();

public:
	static CClientUIManager& Get();

	// 직접 호출 · CLevelTransitionService::Pump_ReturnToCharacterSelect(LevelTransitionService.cpp)
	// UI 관리자가 소유한 로비 화면에 접근해 현재 세션의 로비 상태를 사용하게 한다.
	CLobbyScreens& Lobby();
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Advance_ItemUpgradeNpcWalk
	// UI 관리자가 보유한 장비 강화 창을 열어 이후 화면 갱신에서 표시하게 한다.
	void Open_ItemUpgradeWindow();
	// 직접 호출 · CDevTool_Manager::Render_DeveloperTools(DeveloperHubPanel.cpp)
	// UI 관리자가 소유한 레이드 HUD를 제공해 현재 레이드 표시 상태를 조회하거나 갱신하게 한다.
	CRaidHUDPresenter& RaidHUD();
	// 클라이언트 UI 관리자가 보유한 아이템 강화 화면 상태에 접근하게 한다.
	CItemUpgradeWindow& ItemUpgrade();
	// 소유 객체의 m_CombatHUD에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	// 직접 호출 · CDevTool_Manager::Render_DeveloperTools(DeveloperHubPanel.cpp)
	CCombatHUDPresenter& Get_CombatHUD();
	// 소유 객체의 m_PlayerWindows에 대한 수정 가능한 참조를 돌려준다. 참조를 통해 바꾼 값은 같은 객체에 남는다.
	// 직접 호출 · CDevTool_Manager::Render_ProductOverlays(DeveloperToolFrame.cpp)
	CPlayerWindowSet& PlayerWindows();
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update
	void Refresh_RaidHudPresentation();
	// 대표 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput
	static bool_t Is_RuntimeUIScreenSuppressed();
	// 호출 위치 · MainApp.cpp의 CMainApp::Initialize
	void Initialize_ProductWindows(const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context);
	// 호출 위치 · MainApp.cpp의 CMainApp::Render_Begin
	void Sync_CinematicUI();
	// 대표 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Build_FrameSample
	// m_Lobby.Is_SelectionOpen에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_CharacterSelectionOpen() const;
	// 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Enter_LoadingLevel
	void Close_UpgradeForLoading();
	// 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Enter_LoadingLevel
	CCharacterSelectWindowView* Find_LobbyReturnStage(LEVEL target) const;
	// 대표 호출 위치 · MainApp.cpp의 CMainApp::Free
	void Disable_RaidWindowProjection();
	// Loading worker가 선택 창 차용을 끝낸 뒤 호출한다. UI 객체 해제는 기존 Engine 자원 정리 순서를 따른다.
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	void Release_LobbyScreensAfterEngine();
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	void Release_PlayerWindowsAfterEngine();
	// STATIC 레이어의 제품 UI는 레벨을 바꿔도 살아 있다. 입력 시작 → 활성 창 처리 → 레벨 갱신 뒤 화면 투영 순서다.
	// 호출 위치 · MainApp.cpp의 CMainApp::Update_Input
	void Begin_InputFrame();
	// 호출 위치 · MainApp.cpp의 CMainApp::Update_Input
	// CMainApp가 프레임 경과 시간과 렌더 프로필 서비스를 넘긴다.
	// 여러 창이 같은 마우스를 읽으므로 개별 창에 입력을 전달하는 순서는 UI 관리자가 정한다.
	void Update_ProductInput(f32_t delta, CRenderingProfileService& profiles);
	// 무입력에도 새 서버 표본을 반영한다. HUD를 가린 프레임에는 이전 체력바의 숨김·회수를 끝낸다.
	// 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Update_Presentation
	void Update_HUDProjection(f32_t delta);
	// 호출 위치 · MainApp.cpp의 CMainApp::Render_Level
	void Submit_Portraits(const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context);
	// 호출 위치 · MainApp.cpp의 CMainApp::Render_UI
	void Render_BossShowcase(const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context);
	// 현재 레벨의 글자를 제출하고, 일반 HUD가 가려져도 자막과 피해 표시 사건의 소비 시점은 유지한다.
	// 호출 위치 · MainApp.cpp의 CMainApp::Render_UI
	void Render_ProductText(const CKoukuSaydonPresentationPlayer* player);

	// Level과 F1의 외부 명령은 해당 창을 소유한 플레이어 창 집합에 전달한다.
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Advance_ShipNpcWalk
	void Open_ShipWindow();
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_SystemMenuButtons
	void Open_SystemOptionsWindow();
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Advance_ServiceNpcWalk
	void Open_RepairWindow();
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Advance_ServiceNpcWalk (npcPlacementId에 npcIt->strPlacementId 전달)
	void Open_ShopWindow(const string& npcPlacementId);
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_BalanceTestLauncher
	void Close_RepairWindow();
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_BalanceTestLauncher (반환값을 bRepairOpen에 저장)
	// m_PlayerWindows.Is_RepairWindowOpen에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_RepairWindowOpen() const;
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_BalanceTestLauncher
	// m_PlayerWindows.Has_RepairWindow에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Has_RepairWindow() const;

	// 대표 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools (반환값을 controller에 저장)
	// CPlayerUIInput::Find_ActivePlayerController에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static CPlayerController* Find_ActivePlayerController()
	{
		return CPlayerUIInput::Find_ActivePlayerController();
	}

private:
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductText
	// Render_ProductText가 제품 창의 글자를 그리는 단계에서 호출한다.
	// 창별 텍스트 순서는 프레임의 공용 텍스트 경로에 두어 호출자가 중복으로 그리지 않게 한다.
	void Render_ProductWindowText();
	bool m_bRaidWindowsReady = false;
	bool_t m_bWasLoadingLevel = false;
	CCombatHUDPresenter m_CombatHUD;
	CItemUpgradeWindow m_ItemUpgrade;
	CRaidHUDPresenter m_RaidHUD;
	CLobbyScreens m_Lobby;
	CPlayerUIInput m_Input{m_CombatHUD};
	CPlayerWindowSet m_PlayerWindows{m_CombatHUD, m_RaidHUD, m_Lobby, m_ItemUpgrade, m_Input};

public:
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	void Shutdown();
};

NS_END
