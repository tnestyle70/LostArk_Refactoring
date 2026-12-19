#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "CombatHUDViewModel.h"

NS_BEGIN(Client)

class CCombatHUDPresenter;
class CRaidHUDPresenter;
class CLobbyScreens;
class CItemUpgradeWindow;
class CPlayerUIInput;
class CRepairWindowView;
class CShopWindowView;
class CVehicleWindowView;
class CSystemOptionWindowView;
class CAvatarBookWindowView;
class CInventoryView;
class CRenderingProfileService;
class CCombatAnalysisFrameView;
class CDungeonTimerView;
class CMinimapView;
class CSkillWindowView;
class CDurabilityHudView;
class CCharacterInfoWindowView;
class CCharacterPortraitRenderer;
class CHonorTitleWindowView;
class CWorldMapWindowView;
class CSongCastGaugeView;
class CPartyWindowView;

// 한 클라이언트의 플레이어 창과 열린 순서, 단축키 edge를 함께 소유한다.
// 전투 HUD·로비·재련·입력은 각 기능의 소유자를 차용한다. 제품 프레임의 순서는 상위 관리자가 정한다.
class CPlayerWindowSet final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CPlayerWindowSet& operator=(const CPlayerWindowSet&) = delete;

	// STATIC sprite 생성 순서는 화면 겹침 순서다. Level이 아직 살아 있는 종료 초입에는 관전 갱신만 차단한다.
	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Shutdown
	void Release_ServiceAndOptionWindows();
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	// m_pSystemOptions이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CSystemOptionWindowView* Find_SystemOptionWindow() const
	{
		return m_pSystemOptions.get();
	}
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_CombatHUD
	// m_pVehicleWindow이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CVehicleWindowView* Find_VehicleWindow() const
	{
		return m_pVehicleWindow.get();
	}
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_ServiceWindows(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_VehicleWindow(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_SystemOptionWindow(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Open_ShipWindow
	void Open_ShipWindow();
	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Open_SystemOptionsWindow
	void Open_SystemOptionsWindow();
	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Open_RepairWindow
	void Open_RepairWindow();
	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Open_ShopWindow
	void Open_ShopWindow(const string& npcPlacementId);
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Close_TopEscapeWindow
	void Close_RepairWindow();
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Is_EscapeWindowOpen
	bool_t Is_RepairWindowOpen() const;
	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Has_RepairWindow
	bool_t Has_RepairWindow() const;
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_ServiceWindowText();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_CombatAnalysis(const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_DungeonTimer(const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_Inventory(const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_Durability(const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_PartyAndCharacterWindows(
		const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize_TitleMapAndSong(const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context);
	// Loading 진입 때 runtime 창을 닫는다. STATIC sprite만 숨기고 열린 상태를 남겨 글자가 Loading 위에 그려지는 일을 막는다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput
	void Close_RuntimeWindowsForLoading();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Release_PlayerWindowsAfterEngine
	void Release_PlayerWindowsAfterEngine();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput
	void Update_WindowShortcuts(f32_t delta, CRenderingProfileService& profiles);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput
	void Update_HUDWindows(f32_t delta);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput (반환값을 escapeDown에 저장)
	bool_t Sync_SuppressedShortcuts(bool_t focused);
	// 대표 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductText
	// m_pSkillWindowView이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	const CSkillWindowView* Find_SkillWindow() const
	{
		return m_pSkillWindowView.get();
	}
	// 대표 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Begin_InputFrame
	void Sync_CinematicUI();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_HUDProjection
	void Register_UITextOccluders();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Submit_Portraits
	void Render_PlayerPortraits();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Submit_Portraits
	void Render_ColosseumTransferPortrait(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput
	void Claim_PartyGameplayPointer(LEVEL level) const;
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_HUDProjection
	void Update_Party();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_DungeonTimerText();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_AnalysisAndInventoryText();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_PartyText();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_CharacterAndAvatarText();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_TitleAndMapText();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_SongGaugeText();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_MinimapText();
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ProductOverlays (반환값을 skillWindowOpenForPreview에 저장)
	bool Is_SkillWindowOpen() const;
#ifdef _DEBUG
	// 호출 위치 · LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls
	void RenderKoukuUiPreviewControls();
#endif
	// 호출 위치 · ClientUIManager.cpp의 CClientUIManager::Refresh_RaidHudPresentation
	void Refresh_SpectatorWindows();

private:
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Close_TopEscapeWindow
	void Close_ShopWindow();
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Is_EscapeWindowOpen
	bool_t Is_ShopWindowOpen() const;
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_CinematicUI
	void Cancel_ServiceWindowInteractions();
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Prepare_CombatHUDSlots
	void Hide_ServiceWindows();
	// 호출 위치 · PlayerWindowPresentation.cpp의 CPlayerWindowSet::Register_UITextOccluders
	void Register_ServiceWindowOccluders();
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	void Update_ServiceWindows();
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_LocalPlayerWindows
	void Update_Inventory(CInventoryView& inventory, CAvatarBookWindowView* avatarBook);
	CCombatHUDPresenter& m_CombatHUD;
	CRaidHUDPresenter& m_RaidHUD;
	CLobbyScreens& m_Lobby;
	CItemUpgradeWindow& m_ItemUpgrade;
	CPlayerUIInput& m_Input;
	unique_ptr<CVehicleWindowView> m_pVehicleWindow;
	unique_ptr<CSystemOptionWindowView> m_pSystemOptions;
	unique_ptr<CRepairWindowView> m_pRepairWindowView;
	unique_ptr<CShopWindowView> m_pShopWindowView;

	enum class ESCAPE_WINDOW : uint8_t
	{
		INVENTORY,
		CHARACTER_INFO,
		AVATAR_BOOK,
		HONOR_TITLE,
		VEHICLE,
		WORLD_MAP,
		REPAIR,
		SHOP,
		END
	};
	//I/P/N/M 키로 열고 닫기
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_WindowShortcuts
	void Update_RuntimeWindowShortcuts();
	//UI가 숨겨진 동안 네 단축키의 눌림 상태만 갱신한다.
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_SuppressedShortcuts
	void Sync_RuntimeWindowShortcutKeys(bool_t bFocused);
	// 프레임 시작에 다른 runtime 창이 없을 때만 Escape로 환경설정을 연다.
	// 같은 Escape로 다른 창을 닫으며 환경설정까지 열지 않고, 영상 옵션 변경 후 장면 프로필을 다시 활성화한다.
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_WindowShortcuts
	void Update_SystemOptionWindow(f32_t fTimeDelta, CRenderingProfileService& profiles);
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_SystemOptionWindow (반환값을 bOtherWindowOpen에 저장)
	bool_t Is_AnyRuntimeWindowOpen() const;
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Sync_EscapeWindowOrder
	bool_t Is_EscapeWindowOpen(ESCAPE_WINDOW eWindow) const;
	// 닫힌 창은 순서에서 빼고 새로 열린 창을 맨 뒤에 추가한다.
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Close_TopEscapeWindow
	void Sync_EscapeWindowOrder();
	// 가장 최근에 연 창 하나를 닫는다. 열린 창이 없으면 false다.
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_SystemOptionWindow
	bool_t Close_TopEscapeWindow();
	// 이 프레임의 Escape를 나중에 직접 소비할 팝업·아이콘 운반 상태가 있는지 확인한다.
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_SystemOptionWindow
	bool_t Is_EscapeOwnedElsewhere() const;
	// 복제 상태를 HUD_Layout의 STATIC sprite에 반영한다. 표시 대상이 아니면 남아 있는 슬롯을 명시적으로 숨긴다.
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_HUDWindows
	void Update_CombatHUD(f32_t fTimeDelta);
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Refresh_SpectatorWindows
	void Refresh_CombatHUDSlots();
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_CombatHUD
	bool_t Prepare_CombatHUDSlots();
	// 아이템 요청 성공 때만 sequence를 전진시키고 입력 차단 중에도 눌림 기록을 갱신한다.
	// 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_CombatHUD
	void Update_LocalPlayerWindows(f32_t fTimeDelta, uint32_t currentLevel);
	// 대표 호출 위치 · PlayerHUDWindows.cpp의 CPlayerWindowSet::Update_CombatHUD
	void Hide_SpectatorPrivateHUD();
	// 대표 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_HUDWindows
	void Update_DungeonTimer(f32_t fTimeDelta);
	// 현재 Level이 제공하는 복제 marker snapshot으로 우측 상단 미니맵을 갱신한다. 지원하지 않는 Level에서는 숨긴다.
	// 호출 위치 · PlayerWindowInput.cpp의 CPlayerWindowSet::Update_HUDWindows
	void Update_Minimap(f32_t fTimeDelta);

	// HUD 다음에 생성하는 전투 분석 창이다. ViewModel 통계를 읽어 다른 runtime 창 아래에 표시한다.
	unique_ptr<CCombatAnalysisFrameView> m_pCombatAnalysisView = {nullptr};
	// 쿠크 미니게임 제한 시간 UI다. Server deadline을 읽어 화면에 고정 표시한다.
	unique_ptr<CDungeonTimerView> m_pDungeonTimerView;
	// 현재 Level의 복제 marker로 갱신하는 STATIC 미니맵 view를 보관한다.
	unique_ptr<CMinimapView> m_pMinimapView = {nullptr};
	// 현재 제품에서는 비워 두며 K 단축키도 연결하지 않는다.
	unique_ptr<CSkillWindowView> m_pSkillWindowView = {nullptr};
	// Release에서도 I 키로 여는 인벤토리다.
	unique_ptr<CInventoryView> m_pInventoryView = {nullptr};
	// 미니맵 아래 내구도 HUD다. 창이 아니므로 별도의 열림 상태나 Escape 순서를 갖지 않는다.
	unique_ptr<CDurabilityHudView> m_pDurabilityHudView = {nullptr};
	// Release에서도 P 키로 여는 캐릭터 정보 창이다. 초상화는 Render의 월드 pass 전에 준비한다.
	unique_ptr<CCharacterInfoWindowView> m_pCharacterInfoView = {nullptr};
	// 캐릭터 정보 창이 여는 아바타 view다. 장착 상태는 Server 복제값을 읽는다.
	unique_ptr<CAvatarBookWindowView> m_pAvatarBookView = {nullptr};
	// 베른에 콜로세움 LOAD 요청이 남아 있는 Render에서 로컬 캐릭터를 그리는 초상화다. 요청 소비가 늦어지면 반복해서 그릴 수 있다.
	// 전환 서비스가 결과 SRV의 COM 참조를 보관하므로 이후 Loading에서도 이미지 수명을 유지한다.
	unique_ptr<CCharacterPortraitRenderer> m_pTransferPortrait = {nullptr};
	// 캐릭터 정보의 칭호 변경 버튼이 열며 먼저 생성된 창들 위에 표시한다.
	unique_ptr<CHonorTitleWindowView> m_pHonorTitleWindowView = {nullptr};
	// M 키로 여는 구역 단계의 월드 지도 창이다.
	unique_ptr<CWorldMapWindowView> m_pWorldMapWindowView = {nullptr};
	// 네모난 구멍의 노래를 연주하는 동안 표시하는 주황색 시전 gauge다.
	unique_ptr<CSongCastGaugeView> m_pSongCastGaugeView = {nullptr};
	// Release에서도 표시하는 파티 창이다. 현재 Level의 복제된 party roster·체력 view를 받아 표시한다.
	unique_ptr<CPartyWindowView> m_pPartyWindowView = {nullptr};
	bool_t m_bIDown = false;
	bool_t m_bCharacterInfoKeyDown = false;
	bool_t m_bVehicleWindowKeyDown = false;
	bool_t m_bWorldMapKeyDown = false;
	bool_t m_bSystemOptionKeyDown = false;
	// 열린 창을 오래된 순서로 보관한다. 유효 구간은 [0, m_iEscapeWindowCount)다.
	ESCAPE_WINDOW m_EscapeWindowOrder[ETOUI(ESCAPE_WINDOW::END)] = {};
	uint32_t m_iEscapeWindowCount = 0u;
	// 표시 대상·서버 tick이 바뀌면 타이머의 로컬 보간 시간을 다시 시작한다.
	uint32_t m_PrevTimerTick = 0, m_PrevTimerDeadline = 0;
	f32_t m_TimerSnapshotAge = 0.f;
	LostArk::Shared::NET_ENTITY_ID m_PrevTimerSubject = LostArk::Shared::INVALID_NET_ENTITY_ID;
#ifdef _DEBUG
	// 명시적 저작 미리보기 시간이다. 제품의 제한 시간은 Server deadline을 읽는다.
	bool_t m_bDungeonTimerPreview = false;
	f32_t m_fDungeonTimerStartSeconds = 90.f;
	f32_t m_fDungeonTimerWarningSeconds = 10.f;
	bool_t m_bKoukuUiPreview = false;
	HUD_KOUKU_GIMMICK_STATE m_KoukuUiPreview;
#endif

public:
	CPlayerWindowSet(
		CCombatHUDPresenter& combatHUD,
		CRaidHUDPresenter& raidHUD,
		CLobbyScreens& lobby,
		CItemUpgradeWindow& upgrade,
		CPlayerUIInput& input);
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CPlayerWindowSet(const CPlayerWindowSet&) = delete;
	~CPlayerWindowSet();
};

NS_END
