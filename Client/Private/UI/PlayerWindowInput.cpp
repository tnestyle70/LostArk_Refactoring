#include "PlayerWindowSet.h"
#include "Client_StdDefines.h"
#include "PlayerUIInput.h"
#include "CombatHUDPresenter.h"
#include "RaidHUDPresenter.h"
#include "LobbyScreens.h"
#include "ItemUpgradeWindow.h"
#include "UIInputRouter.h"
#include "ClientWindowDisplay.h"
#include "UISoundPlayer.h"
#include "GameInstance.h"
#include "InventoryView.h"
#include "CharacterInfoWindowView.h"
#include "WorldMapWindowView.h"
#include "AvatarBookWindowView.h"
#include "HonorTitleWindowView.h"
#include "PartyWindowView.h"
#include "DurabilityHudView.h"
#include "SkillWindowView.h"
#include "SystemOptionWindowView.h"
#include "VehicleWindowView.h"
#include "Profiler.h"
#include "Level_Bern.h"
#include "Level_Development.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "RenderingProfileService.h"
#include "imgui.h"

NS_BEGIN(Client)
// Loading 진입을 관찰한 첫 Update가 열려 있던 창과 임시 입력 상태를 정리한다.
// 각 view의 Close/Hide 정책을 호출하고 Escape 순서 목록을 비우며 view 소유 포인터는 유지한다.
void CPlayerWindowSet::Close_RuntimeWindowsForLoading()
{
	auto* const systemOptions = Find_SystemOptionWindow();
	auto* const vehicleWindow = Find_VehicleWindow();

	// Loading 첫 Update에서 일반 창의 갱신을 생략하기 전에 호출한다. STATIC sprite는 Level 교체 뒤에도 남으므로 명시적으로 숨긴다.
	// 이 함수에 나열된 view의 닫기·숨김과 운반 취소를 수행하며, 모든 UI 객체를 파괴하는 정리는 아니다.
	m_Lobby.Close_ForLoading();

	// 판단 1. m_pInventoryView의 참조를 얻은 경우에만 멤버 Close에 접근한다.
	if (nullptr != m_pInventoryView)
	{
		m_pInventoryView->Close();
	}

	Close_RepairWindow();
	Close_ShopWindow();

	// 판단 2. 내구도 HUD는 창은 아니지만 STATIC sprite가 로딩 화면에 남지 않게 숨긴다.
	if (nullptr != m_pDurabilityHudView)
	{
		m_pDurabilityHudView->Hide();
	}

	if (nullptr != m_pCharacterInfoView)
	{
		m_pCharacterInfoView->Close();
	}

	if (nullptr != m_pAvatarBookView)
	{
		m_pAvatarBookView->Close();
	}

	if (nullptr != vehicleWindow)
	{
		vehicleWindow->Close();
	}

	if (nullptr != m_pHonorTitleWindowView)
	{
		m_pHonorTitleWindowView->Close();
	}

	if (nullptr != m_pWorldMapWindowView)
	{
		m_pWorldMapWindowView->Close();
	}

	if (nullptr != systemOptions)
	{
		systemOptions->Close();
	}

	m_Input.Cancel_QuickSlotDrag();
	m_Input.Close_AndHideChat();
	m_iEscapeWindowCount = 0u;
}

// 프레임 초에 제품 창과 단축키 입력을 한 번만 처리한다. 관전 대상을 바꾼 뒤의 재투영은 이 입력 경로에 진입하지 않는다.
// 직접 호출 · CClientUIManager::Update_ProductInput(ClientUIFrame.cpp)
void CPlayerWindowSet::Update_WindowShortcuts(const f32_t delta, CRenderingProfileService& profiles)
{
	Update_RuntimeWindowShortcuts();
	Update_SystemOptionWindow(delta, profiles);
}

// 직접 호출 · CClientUIManager::Update_ProductInput(ClientUIFrame.cpp)
// 입력 delta를 Update_Minimap에 전달한다.
void CPlayerWindowSet::Update_HUDWindows(const f32_t delta)
{
	Update_Minimap(delta);
	Update_CombatHUD(delta);
	Update_DungeonTimer(delta);
}

// 직접 호출 · CClientUIManager::Update_ProductInput(ClientUIFrame.cpp)
// 입력 focused를 Sync_RuntimeWindowShortcutKeys에 전달한다.
bool_t CPlayerWindowSet::Sync_SuppressedShortcuts(const bool_t focused)
{
	Sync_RuntimeWindowShortcutKeys(focused);
	m_bSystemOptionKeyDown = focused && CUIInputRouter::Get().Is_ShortcutKeyDown(VK_ESCAPE);

	return m_bSystemOptionKeyDown;
}

// 현재 아레나의 cinematic 표시 조건을 UI router에 맞춘다.
// 처음 억제되는 프레임에는 열린 창의 gesture와 운반 icon을 취소해 연출 종료 뒤 지연 클릭이 확정되지 않게 한다.
void CPlayerWindowSet::Sync_CinematicUI()
{
	auto* const systemOptions = Find_SystemOptionWindow();
	auto* const vehicleWindow = Find_VehicleWindow();
	auto* arena = CLevel_KoukuSaydonArena::Get_Active();

	// 판단 1. composition 카메라는 Engine.Update_Late 뒤 샘플되므로 body·장비·shadow 제출 전에 캐릭터 표시 소유 상태를 맞춘다.
	// 이 함수는 제품 UI 입력 억제와 캐릭터의 시네마틱 표시 상태를 같은 프레임에 동기화한다.
	if (arena)
	{
		arena->Sync_CinematicPlayerVisibility();
	}

	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	auto* valtanArena = CLevel_ValtanArena::Get_Active();

	if (valtanArena && currentLevel == ETOUI(LEVEL::VALTAN_ARENA))
	{
		valtanArena->Sync_CinematicPlayerVisibility();
	}

	auto* colosseum =
		currentLevel == ETOUI(LEVEL::COLOSSEUM) ? CLevel_Development::Get_Active(LEVEL::COLOSSEUM) : nullptr;
	const bool_t colosseumResult = colosseum && colosseum->Get_Replication().Get_ColosseumMatchState().iMatchId != 0u &&
								   colosseum->Get_Replication().Get_ColosseumMatchState().ePhase ==
									   LostArk::Shared::COLOSSEUM_MATCH_PHASE::FINISHED;
	const bool_t suppressed =
		(arena && currentLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA) && arena->Is_CinematicInputBlocked()) ||
		(valtanArena && currentLevel == ETOUI(LEVEL::VALTAN_ARENA) && valtanArena->Is_CinematicHUDSuppressed()) ||
		(colosseum && (colosseum->Is_ColosseumIntroActive() || colosseumResult));
	auto& router = CUIInputRouter::Get();

	if (suppressed && !router.Is_CinematicSuppressed())
	{
		// 갱신을 숨긴 사이 mouse release가 들어올 수 있으므로 시네마틱 진입 edge에서 진행 중 UI gesture를 취소한다.
		if (m_pInventoryView)
		{
			m_pInventoryView->Cancel_Interaction();
		}

		Cancel_ServiceWindowInteractions();

		if (m_pCharacterInfoView)
		{
			m_pCharacterInfoView->Cancel_Interaction();
		}

		if (m_pAvatarBookView)
		{
			m_pAvatarBookView->Cancel_Interaction();
		}

		if (vehicleWindow)
		{
			vehicleWindow->Cancel_Interaction();
		}

		if (m_pHonorTitleWindowView)
		{
			m_pHonorTitleWindowView->Cancel_Interaction();
		}

		if (m_pWorldMapWindowView)
		{
			m_pWorldMapWindowView->Cancel_Interaction();
		}

		if (systemOptions)
		{
			systemOptions->Cancel_Interaction();
		}

		m_Input.Cancel_ChatInteraction();

		if (m_pPartyWindowView)
		{
			m_pPartyWindowView->Cancel_Interaction();
		}

		m_Input.Cancel_QuickSlotDrag();
	}

	router.Set_CinematicSuppressed(suppressed);
}

//I/P/N/M 키로 열고 닫기, Update의 UI 표시 허용 분기에서 네 창의 단축키를 처리한다.
void CPlayerWindowSet::Update_RuntimeWindowShortcuts()
{
	auto* const vehicleWindow = Find_VehicleWindow();
	auto& combatHUD = m_CombatHUD;

	if (combatHUD.Is_Spectating())
	{
		Sync_RuntimeWindowShortcutKeys(CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow()));
		return;
	}

	// 판단 1. 창 존재 문자 입력 확인 -> 전경과 키 상태 확인 -> 새로 누른 순간에 토글 -> 소리 재생
	//이전 키 상태 저장
	//I: 인벤토리 열기 닫기
	if (nullptr != m_pInventoryView && !ImGui::GetIO().WantTextInput && !CUIInputRouter::Get().Is_TextInputActive())
	{
		//GetForegrondWindow 함수가 반환하는 것과 그거를 IsWindowOwnedByCurrentProcess가
		//어떤 원리로 반환을 하는 거지?
		const bool_t windowFocused = CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow());

		//I 키 입력 GetAsyncKeyState <- InputManager가 없나?
		const bool_t iDown = windowFocused && CUIInputRouter::Get().Is_ShortcutKeyDown('I');

		if (iDown && !m_bIDown)
		{
			m_pInventoryView->Toggle();

			Play_UISound(m_pInventoryView->Is_Open() ? UI_SOUND_CUE::WINDOW_OPEN : UI_SOUND_CUE::WINDOW_CLOSE);
		}

		m_bIDown = iDown;
	}

	// P는 캐릭터 정보 창을 토글하며 I와 같은 텍스트 입력·전경·Loading 조건을 사용한다.
	if (nullptr != m_pCharacterInfoView && !ImGui::GetIO().WantTextInput && !CUIInputRouter::Get().Is_TextInputActive())
	{
		const bool_t windowFocused = CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow());
		const bool_t keyDown = windowFocused && CUIInputRouter::Get().Is_ShortcutKeyDown('P');

		if (keyDown && !m_bCharacterInfoKeyDown)
		{
			m_pCharacterInfoView->Toggle();

			Play_UISound(m_pCharacterInfoView->Is_Open() ? UI_SOUND_CUE::WINDOW_OPEN : UI_SOUND_CUE::WINDOW_CLOSE);
		}

		m_bCharacterInfoKeyDown = keyDown;
	}

	// N은 탈것 창을 토글하며 기존 제품 창과 같은 입력 허용 조건을 사용한다.
	if (nullptr != vehicleWindow && !ImGui::GetIO().WantTextInput && !CUIInputRouter::Get().Is_TextInputActive())
	{
		const bool_t windowFocused = CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow());
		const bool_t keyDown = windowFocused && CUIInputRouter::Get().Is_ShortcutKeyDown('N');

		if (keyDown && !m_bVehicleWindowKeyDown)
		{
			vehicleWindow->Toggle();

			Play_UISound(vehicleWindow->Is_Open() ? UI_SOUND_CUE::WINDOW_OPEN : UI_SOUND_CUE::WINDOW_CLOSE);
		}

		m_bVehicleWindowKeyDown = keyDown;
	}

	// M은 월드 지도 창을 토글한다. 실제 지도 영역이 없는 Level의 표시는 Update_Minimap이 별도로 제한한다.
	if (nullptr != m_pWorldMapWindowView && !ImGui::GetIO().WantTextInput &&
		!CUIInputRouter::Get().Is_TextInputActive())
	{
		const bool_t windowFocused = CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow());
		const bool_t keyDown = windowFocused && CUIInputRouter::Get().Is_ShortcutKeyDown('M');

		if (keyDown && !m_bWorldMapKeyDown)
		{
			m_pWorldMapWindowView->Toggle();

			Play_UISound(m_pWorldMapWindowView->Is_Open() ? UI_SOUND_CUE::WINDOW_OPEN : UI_SOUND_CUE::WINDOW_CLOSE);
		}

		m_bWorldMapKeyDown = keyDown;
	}
}

//UI가 숨겨진 동안 네 단축키의 눌림 상태만 갱신한다.
void CPlayerWindowSet::Sync_RuntimeWindowShortcutKeys(bool_t bFocused)
{
	m_bIDown = bFocused && CUIInputRouter::Get().Is_ShortcutKeyDown('I');
	m_bCharacterInfoKeyDown = bFocused && CUIInputRouter::Get().Is_ShortcutKeyDown('P');
	m_bVehicleWindowKeyDown = bFocused && CUIInputRouter::Get().Is_ShortcutKeyDown('N');
	m_bWorldMapKeyDown = bFocused && CUIInputRouter::Get().Is_ShortcutKeyDown('M');
}

// Update의 제품 창 순서에서 먼저 Escape를 배분하고 환경설정 자체의 입력·화면을 갱신한다.
// 텍스트 입력 중에는 이 키 추적을 갱신하지 않으며, foreground가 같은 process인지도 검사한다.
// 호출 위치 · CPlayerWindowSet::Update_WindowShortcuts
void CPlayerWindowSet::Update_SystemOptionWindow(const f32_t fTimeDelta, CRenderingProfileService& profiles)
{
	auto* const systemOptions = Find_SystemOptionWindow();

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.SystemOptionWindow.Update");
	// 판단 1. systemOptions의 멤버 Is_Open에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == systemOptions)
	{
		return;
	}

	// 다른 창의 이번 프레임 Update 전에 열린 상태를 읽고 Escape의 눌림 전환을 한 곳에서 판정한다.
	// 환경설정→결과 화면→강화 화면→별도 입력 소유자→순서 배열의 창 순으로 처리하며, 다른 창이 없을 때만 환경설정을 연다.
	const bool_t bOtherWindowOpen = Is_AnyRuntimeWindowOpen();

	Sync_EscapeWindowOrder();

	if (!ImGui::GetIO().WantTextInput && !CUIInputRouter::Get().Is_TextInputActive())
	{
		const bool_t bWindowFocused = CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow());
		const bool_t bKeyDown = bWindowFocused && CUIInputRouter::Get().Is_ShortcutKeyDown(VK_ESCAPE);

		if (bKeyDown && !m_bSystemOptionKeyDown)
		{
			if (systemOptions->Is_Open())
			{
				systemOptions->Handle_EscapeEdge();
			}
			else if (CRaidHUDPresenter::Is_MvpResultPageOpen())
			{
				// 판단 2. 결과 화면이 열려 있으면 해당 아레나의 결과 표시만 닫는다. 같은 Escape로 환경설정을 여는 분기는 실행하지 않는다.
				if (CLevel_KoukuSaydonArena* pArena = CLevel_KoukuSaydonArena::Get_Active())
				{
					pArena->Debug_Hide_MvpResult();
				}

				if (CLevel_ValtanArena* pValtan = CLevel_ValtanArena::Get_Active())
				{
					pValtan->Hide_MvpResult();
				}
			}
			else if (m_ItemUpgrade.Is_Open())
			{
				m_ItemUpgrade.Close();
			}
			else if (Is_EscapeOwnedElsewhere())
			{
				// 운반·팝업 쪽이 이 입력을 처리하므로 여기서는 추가 창 동작을 하지 않는다.
			}
			else if (Close_TopEscapeWindow())
			{
				// 이번 눌림은 순서 배열에서 마지막으로 등록된 열린 창 하나에만 전달했다.
			}
			else if (!bOtherWindowOpen)
			{
				systemOptions->Open();
				Play_UISound(UI_SOUND_CUE::BUTTON_CLICK);
			}
		}

		m_bSystemOptionKeyDown = bKeyDown;
	}

	systemOptions->Update(fTimeDelta);

	// 판단 3. 화면 설정 변경 표시는 Take_VideoDirty에서 한 번 소비한다. 현재 활성 렌더링 프로필을 다시 적용해 설정을 반영한다.
	// 활성 ID가 없으면 별도 적용하지 않고, 재적용 실패는 로그로 남기며 이 함수에서 변경을 재시도하지 않는다.
	if (systemOptions->Take_VideoDirty())
	{
		const string strActiveProfileId = profiles.Get_ActiveProfileId();
		string strStatus;

		if (!strActiveProfileId.empty() && !profiles.Activate_Profile(strActiveProfileId, strStatus))
		{
			OutputDebugStringA(("[MainApp] System option video re-apply failed: " + strStatus + "\n").c_str());
		}
	}
}

// 환경설정 창을 새로 열기 전에 다른 제품 화면이 Escape를 사용할 가능성이 있는지 조회한다.
bool_t CPlayerWindowSet::Is_AnyRuntimeWindowOpen() const
{
	auto* const vehicleWindow = Find_VehicleWindow();

	// 환경설정 창 외에 열린 제품 창·미리보기·결과 화면이 있는지 조회한다.
	// 이 목록과 아래 ESCAPE_WINDOW 순서 배열은 범위가 다르며 환경설정 창 자체의 Escape는 호출자가 먼저 처리한다.
	const bool_t bOpen =
		(nullptr != m_pInventoryView && m_pInventoryView->Is_Open()) || (Is_RepairWindowOpen()) ||
		(Is_ShopWindowOpen()) || (nullptr != m_pCharacterInfoView && m_pCharacterInfoView->Is_Open()) ||
		(nullptr != m_pAvatarBookView && m_pAvatarBookView->Is_Open()) ||
		(nullptr != vehicleWindow && vehicleWindow->Is_Open()) ||
		(nullptr != m_pHonorTitleWindowView && m_pHonorTitleWindowView->Is_Open()) ||
		(nullptr != m_pWorldMapWindowView && m_pWorldMapWindowView->Is_Open()) ||
		(nullptr != m_pSkillWindowView && m_pSkillWindowView->Is_Open()) || m_Input.Is_ChatOpen() ||
		(m_Lobby.Is_SelectionOpen()) || m_ItemUpgrade.Is_Open() || CRaidHUDPresenter::Is_MvpResultPageOpen();

	return bOpen;
}

// Escape 순서 배열이 관리하는 여덟 종류만 조회한다. 지원하지 않는 enum은 닫힌 것으로 반환한다.
// 호출 위치 · CPlayerWindowSet::Sync_EscapeWindowOrder
bool_t CPlayerWindowSet::Is_EscapeWindowOpen(const ESCAPE_WINDOW eWindow) const
{
	auto* const vehicleWindow = Find_VehicleWindow();

	// 판단 1. ESCAPE_WINDOW::REPAIR은 Is_RepairWindowOpen, ESCAPE_WINDOW::SHOP은 Is_ShopWindowOpen에서 처리한다.
	switch (eWindow)
	{
	case ESCAPE_WINDOW::INVENTORY:
		return nullptr != m_pInventoryView && m_pInventoryView->Is_Open();
	case ESCAPE_WINDOW::REPAIR:
		return Is_RepairWindowOpen();
	case ESCAPE_WINDOW::SHOP:
		return Is_ShopWindowOpen();
	case ESCAPE_WINDOW::CHARACTER_INFO:
		return nullptr != m_pCharacterInfoView && m_pCharacterInfoView->Is_Open();
	case ESCAPE_WINDOW::AVATAR_BOOK:
		return nullptr != m_pAvatarBookView && m_pAvatarBookView->Is_Open();
	case ESCAPE_WINDOW::HONOR_TITLE:
		return nullptr != m_pHonorTitleWindowView && m_pHonorTitleWindowView->Is_Open();
	case ESCAPE_WINDOW::VEHICLE:
		return nullptr != vehicleWindow && vehicleWindow->Is_Open();
	case ESCAPE_WINDOW::WORLD_MAP:
		return nullptr != m_pWorldMapWindowView && m_pWorldMapWindowView->Is_Open();
	default:
		return false;
	}
}

// 닫힌 항목을 제거하고 새로 관찰한 창을 뒤에 추가한다. 클릭에 의한 시각적 포커스 순서를 추적하는 배열은 아니다.
void CPlayerWindowSet::Sync_EscapeWindowOrder()
{
	uint32_t iKept = 0u;

	for (uint32_t i = 0u; i < m_iEscapeWindowCount; ++i)
	{
		if (Is_EscapeWindowOpen(m_EscapeWindowOrder[i]))
		{
			m_EscapeWindowOrder[iKept++] = m_EscapeWindowOrder[i];
		}
	}

	m_iEscapeWindowCount = iKept;

	// 판단 1. 같은 갱신에서 처음 발견한 창은 enum 순서대로 뒤에 추가한다. 기존에 열린 창의 상대 순서는 유지한다.
	for (uint32_t iWindow = 0u; iWindow < ETOUI(ESCAPE_WINDOW::END); ++iWindow)
	{
		const ESCAPE_WINDOW eWindow = static_cast<ESCAPE_WINDOW>(iWindow);

		if (!Is_EscapeWindowOpen(eWindow))
		{
			continue;
		}

		bool_t bListed = false;

		for (uint32_t i = 0u; i < m_iEscapeWindowCount && !bListed; ++i)
		{
			bListed = m_EscapeWindowOrder[i] == eWindow;
		}

		if (!bListed)
		{
			m_EscapeWindowOrder[m_iEscapeWindowCount++] = eWindow;
		}
	}
}

// 정리한 순서 배열의 마지막 창에 Escape를 전달한다. true는 입력을 맡겼다는 뜻이며 내부 dialog만 닫혀 창이 남을 수도 있다.
bool_t CPlayerWindowSet::Close_TopEscapeWindow()
{
	auto* const vehicleWindow = Find_VehicleWindow();

	Sync_EscapeWindowOrder();

	if (0u == m_iEscapeWindowCount)
	{
		return false;
	}

	const ESCAPE_WINDOW eTop = m_EscapeWindowOrder[--m_iEscapeWindowCount];

	switch (eTop)
	{
	case ESCAPE_WINDOW::INVENTORY:
		m_pInventoryView->Close();
		break;
	case ESCAPE_WINDOW::REPAIR:
		Close_RepairWindow();
		break;
	case ESCAPE_WINDOW::SHOP:
		Close_ShopWindow();
		break;
	case ESCAPE_WINDOW::CHARACTER_INFO:
		m_pCharacterInfoView->Close();
		break;
	case ESCAPE_WINDOW::AVATAR_BOOK:
		m_pAvatarBookView->Close();
		break;
	case ESCAPE_WINDOW::HONOR_TITLE:
		m_pHonorTitleWindowView->Close();
		break;
	case ESCAPE_WINDOW::VEHICLE:
		vehicleWindow->Close();
		break;
	case ESCAPE_WINDOW::WORLD_MAP:
		// 판단 1. 월드맵 내부의 이동 확인 창이 먼저 Escape를 받는다. 월드맵이 여전히 열려 있으면 순서 배열의 맨 위 자리를 유지한다.
		m_pWorldMapWindowView->Handle_EscapeEdge();
		if (m_pWorldMapWindowView->Is_Open())
		{
			++m_iEscapeWindowCount;
		}
		break;
	default:
		break;
	}

	return true;
}

// 섬 이동·물건 운반·레이드 입장 팝업이 Escape를 별도로 처리하는지 읽는다. 여기서는 대상 상태를 변경하지 않는다.
bool_t CPlayerWindowSet::Is_EscapeOwnedElsewhere() const
{
	if (const auto* island = CLevel_Development::Get_Active(LEVEL::MAHARAKA); island && island->Is_TravelModalOpen())
	{
		return true;
	}

	// 판단 1. 운반 중인 값과 입장 팝업은 각자의 입력 처리에서 Escape를 소비하므로 일반 창을 함께 닫지 않는다.
	if (m_Input.Is_CarryingQuickSlot())
	{
		return true;
	}

	// 판단 2. 현재 활성 레벨과 BERN의 관계를 먼저 검사한다. 레벨별 객체를 조회하거나 갱신할 경로가 여기서 갈린다.
	if (CLevel_Bern* pBern = CLevel_Bern::Get_Active();
		nullptr != pBern && ETOUI(LEVEL::BERN) == CGameInstance::Get().Get_CurrentLevelID() &&
		pBern->Is_ValtanEntryModalOpen())
	{
		return true;
	}

	return false;
}
NS_END
