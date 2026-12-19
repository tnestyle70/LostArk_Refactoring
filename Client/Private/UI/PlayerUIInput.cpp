#include "PlayerUIInput.h"
#include "Client_StdDefines.h"
#include "CombatHUDPresenter.h"
#include "PlayerCommandSink.h"
#include "ChatWindowView.h"
#include "ClientReplication.h"
#include "ClientWindowDisplay.h"
#include "GameInstance.h"
#include "InventoryView.h"
#include "ItemCatalog.h"
#include "Level_Bern.h"
#include "Level_CharacterSelect.h"
#include "Level_Development.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "PlayerController.h"
#include "Profiler.h"
#include "QuickSlotDragView.h"
#include "UIInputRouter.h"
#include "UILayoutRuntime.h"
#include "UISoundPlayer.h"
#include "VehicleWindowView.h"
#include "imgui.h"

NS_BEGIN(Client)

// 생성 인자 combatHUD로 m_CombatHUD를 초기화한다. 이후 메서드는 이 멤버를 통해 대상에 접근한다.

CPlayerUIInput::CPlayerUIInput(CCombatHUDPresenter& combatHUD) : m_CombatHUD(combatHUD)
{
}

CPlayerUIInput::~CPlayerUIInput() = default;

// m_pQuickSlotDragView, m_pChatWindowView의 참조를 해제한다. m_bEnterDown를 false로 되돌린다.
void CPlayerUIInput::Shutdown_Input()
{
	m_pQuickSlotDragView.reset();
	m_pChatWindowView.reset();

	// 판단 1. m_strItemQuickSlot에는 개별 적용 대상이 들어 있다. item.clear 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (auto& item : m_strItemQuickSlot)
	{
		item.clear();
	}

	std::fill(std::begin(m_iSpecialQuickSlotVehicle), std::end(m_iSpecialQuickSlotVehicle), 0u);
	std::fill(std::begin(m_bItemKeyDown), std::end(m_bItemKeyDown), false);
	std::fill(std::begin(m_bSpecialKeyDown), std::end(m_bSpecialKeyDown), false);
	m_bEscapeDown = m_bEnterDown = false;
}

// m_pChatWindowView에 CChatWindowView를 만들어 단독 소유한다.
void CPlayerUIInput::Initialize_Chat(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	m_pChatWindowView = std::make_unique<CChatWindowView>(device, context);
}

// m_pQuickSlotDragView에 CQuickSlotDragView를 만들어 단독 소유한다.
void CPlayerUIInput::Initialize_QuickSlotDrag(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	m_pQuickSlotDragView = std::make_unique<CQuickSlotDragView>(device, context);
}

// 호출 위치 · CPlayerUIInput::Update_ItemQuickSlotInput
void CPlayerUIInput::Request_UseItem(CPlayerController* controller, const string& itemId)
{
	// 판단 1. 아이템 키는 컨트롤러가 요청을 받아들였을 때만 순번을 소비한다. 0은 예약된 값이다.
	if (controller && controller->Request_UseItem(m_iNextUseItemSequence, itemId))
	{
		if (++m_iNextUseItemSequence == 0u)
		{
			m_iNextUseItemSequence = 1u;
		}
	}
}

// 소지품은 수련장·마하라카에서도 열 수 있다.
// 대표 호출 위치 · CPlayerUIInput::Request_Repair
static IPlayerCommandSink* Find_InventoryCommandSink()
{
	// 판단 1. 단축키가 허용되는 레벨과 관계없이 현재 월드에 연결한 수신자를 사용한다.
	const auto level = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

	if (auto* development = CLevel_Development::Get_Active(level))
	{
		return development->Get_PlayerCommandSink().get();
	}

	auto* controller = CPlayerUIInput::Find_ActivePlayerController();

	return controller ? controller->Get_CommandSink() : nullptr;
}

// 장착·수리·구매는 제출 시도를 할 때 순번을 소비한다.
void CPlayerUIInput::Request_Equipment(LostArk::Shared::EQUIPMENT_SLOT slot, bool equip, const string& itemId)
{
	// 판단 1. UI는 응답 스냅샷이 올 때까지 인벤토리 값을 유지한다.
	const auto sequence = m_iNextUseItemSequence++;

	if (auto* sink = Find_InventoryCommandSink())
	{
		(void)sink->Request_SetEquipment(sequence, slot, equip, itemId);
	}
}

// 입력 allSlots와 sequence를 sink->Request_RepairEquipment에 전달한다.
void CPlayerUIInput::Request_Repair(bool allSlots)
{
	const auto sequence = m_iNextUseItemSequence++;

	if (auto* sink = Find_InventoryCommandSink())
	{
		(void)sink->Request_RepairEquipment(sequence, allSlots);
	}
}

// 입력 npcId와 sequence, basket를 sink->Request_BuyItems에 전달한다.
void CPlayerUIInput::Request_Purchase(const string& npcId, const vector<LostArk::Shared::SHOP_BASKET_ENTRY>& basket)
{
	const auto sequence = m_iNextUseItemSequence++;

	if (auto* sink = Find_InventoryCommandSink())
	{
		(void)sink->Request_BuyItems(sequence, npcId, basket);
	}
}

void CPlayerUIInput::Update_Input()
{
	// Enter와 퀵슬롯 키가 같은 프레임에 들어와도 열린 채팅이 먼저 키보드를 점유한다.
	Update_ChatWindowInput();
	Update_ItemQuickSlotInput();
	Update_VehicleQuickSlotInput();
}

// escapeDown 값을 m_bEscapeDown에 기록한다.
void CPlayerUIInput::Sync_SuppressedInput(bool_t focused, bool_t escapeDown)
{
	const auto down = [focused](int key)
	{
		return focused && CUIInputRouter::Get().Is_ShortcutKeyDown(key);
	};

	m_bEscapeDown = escapeDown;
	m_bEnterDown = down(VK_RETURN);

	for (int i = 0; i < 4; ++i)
	{
		m_bItemKeyDown[i] = down(0x31 + i);
	}

	const int keys[] = {0x35, 0x36, 0x37, 0x38, 0x39, 0x30};

	for (int i = 0; i < 6; ++i)
	{
		m_bSpecialKeyDown[i] = down(keys[i]);
	}
}

// Update_CombatHUD가 보장한 HUD view에 인벤토리 드롭과 아이템 아이콘 상태를 반영한다.
// 드롭은 한 번 소비하며 어느 HUD 슬롯에도 맞지 않으면 배치를 바꾸지 않는다. 보관되는 item ID는 Client 표시 배치이고 사용 가능 여부·수량은 복제 인벤토리로 확인한다.
void CPlayerUIInput::Consume_ItemQuickSlotDrop(CInventoryView* inventory)
{
	// 판단 1. inventory의 멤버 Try_Consume_ItemDrop에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!inventory)
	{
		return;
	}

	auto* const layout = m_CombatHUD.Get_Layout();
	string strDroppedItemId;
	float fDropX = 0.f, fDropY = 0.f;

	if (inventory->Try_Consume_ItemDrop(strDroppedItemId, fDropX, fDropY))
	{
		// 드롭 위치는 InventoryView가 UIInputRouter에서 얻은 Client 영역의 실제 픽셀 좌표다.
		// Get_SlotRect는 1280×720 기준 좌표를 주므로 viewport의 축별 배율을 적용한 뒤 같은 좌표계에서 비교한다.
		const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

		const float scaleX = vViewportSize.x / 1280.f;
		const float scaleY = vViewportSize.y / 720.f;

		for (int32_t i = 0; i < 4; ++i)
		{
			f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

			if (!layout->Get_SlotRect(ITEM_SLOT_IDS[i], fX, fY, fWidth, fHeight))
			{
				continue;
			}

			const float left = fX * scaleX;
			const float top = fY * scaleY;
			const float right = left + fWidth * scaleX;
			const float bottom = top + fHeight * scaleY;

			if (fDropX >= left && fDropX < right && fDropY >= top && fDropY < bottom)
			{
				m_strItemQuickSlot[i] = strDroppedItemId;
				break;
			}
		}
	}
}

// 입력 inventory를 Update_ItemQuickSlots에 전달한다.
void CPlayerUIInput::Update_QuickSlotPresentation(CInventoryView* inventory, const CVehicleWindowView* vehicles)
{
	Update_ItemQuickSlots(inventory);
	Update_SpecialQuickSlots(vehicles);
}

// 전투 HUD가 인벤토리·탈것 창에서 고른 값을 운반하고 내려놓은 슬롯에 세션용 단축 연결만 저장한다.
// 아이템 사용·장착이나 탈것 탑승 요청 자체는 여기서 보내지 않는다.
void CPlayerUIInput::Update_QuickSlotDrag(CInventoryView* inventory, CVehicleWindowView* vehicles)
{
	auto* const layout = m_CombatHUD.Get_Layout();

	if (nullptr == m_pQuickSlotDragView || nullptr == layout)
	{
		return;
	}

	string strItemId, strIconPath;

	if (nullptr != inventory && inventory->Try_Consume_ItemPick(strItemId, strIconPath))
	{
		m_pQuickSlotDragView->Begin_ItemCarry(strItemId, strIconPath);
	}

	uint32_t iVehicleId = 0u;

	if (nullptr != vehicles && vehicles->Take_IconPick(iVehicleId, strIconPath))
	{
		m_pQuickSlotDragView->Begin_VehicleCarry(iVehicleId, strIconPath);
	}

	if (!m_pQuickSlotDragView->Update())
	{
		return;
	}

	// 내려놓은 위치가 운반 종류에 맞는 슬롯이면 세션의 단축 슬롯 값을 바꾸고, 어느 경우든 운반 상태를 끝낸다.
	CUIInputRouter& Router = CUIInputRouter::Get();

	const f32_t fRefWidth = layout->Get_ResolutionWidth();
	const f32_t fRefHeight = layout->Get_ResolutionHeight();
	const auto Hovered = [&](const char* pSlotId)
	{
		f32_t fX = 0.f, fY = 0.f, fWidth = 0.f, fHeight = 0.f;

		return layout->Get_SlotRect(pSlotId, fX, fY, fWidth, fHeight) &&
			   Router.Is_Hovered(fX, fY, fWidth, fHeight, fRefWidth, fRefHeight);
	};

	// 판단 1. 아이템과 탈것은 같은 드래그 표면을 쓰지만 놓았을 때 보낼 명령이 다르다. 시작 시 보관한 페이로드 종류로 실제 요청을 선택한다.
	if (CQuickSlotDragView::PAYLOAD::ITEM == m_pQuickSlotDragView->Get_Payload())
	{
		for (int32_t i = 0; i < 4; ++i)
		{
			if (!Hovered(ITEM_SLOT_IDS[i]))
			{
				continue;
			}

			m_strItemQuickSlot[i] = m_pQuickSlotDragView->Get_ItemId();
			Play_UISound(UI_SOUND_CUE::BUTTON_CLICK);
			break;
		}
	}
	else if (CQuickSlotDragView::PAYLOAD::VEHICLE == m_pQuickSlotDragView->Get_Payload())
	{
		constexpr const char* SPECIAL_SLOT_IDS[6] = {
			"SpecialSkill_1",
			"SpecialSkill_2",
			"SpecialSkill_3",
			"SpecialSkill_4",
			"SpecialSkill_5",
			"SpecialSkill_6"};

		for (int32_t i = 0; i < 6; ++i)
		{
			if (!Hovered(SPECIAL_SLOT_IDS[i]))
			{
				continue;
			}

			m_iSpecialQuickSlotVehicle[i] = m_pQuickSlotDragView->Get_VehicleId();
			Play_UISound(UI_SOUND_CUE::BUTTON_CLICK);
			break;
		}
	}

	m_pQuickSlotDragView->Cancel();
}

// 퀵슬롯 드래그 뷰가 존재하고 아이콘을 집어 이동하는 중인지 입력 처리에 알려 준다.
bool_t CPlayerUIInput::Is_CarryingQuickSlot() const
{
	return m_pQuickSlotDragView && m_pQuickSlotDragView->Is_Carrying();
}

void CPlayerUIInput::Cancel_QuickSlotDrag()
{
	// 판단 1. 퀵슬롯 드래그 뷰가 존재할 때 진행 중인 드래그를 취소한다.
	if (m_pQuickSlotDragView)
	{
		m_pQuickSlotDragView->Cancel();
	}
}

// 퀵슬롯의 진행 중 드래그를 취소한 뒤 드래그 화면을 숨긴다.
void CPlayerUIInput::Hide_QuickSlotDrag()
{
	// 판단 1. m_pQuickSlotDragView의 멤버 Cancel에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pQuickSlotDragView)
	{
		return;
	}

	m_pQuickSlotDragView->Cancel();
	m_pQuickSlotDragView->Hide();
}

// 입력 skillWindowOpen와 m_strItemQuickSlot를 m_CombatHUD.RenderSkillCooldownText에 전달한다.
void CPlayerUIInput::Render_CooldownText(bool_t skillWindowOpen)
{
	m_CombatHUD.RenderSkillCooldownText(skillWindowOpen, m_strItemQuickSlot);
}

// 네트워크와 레벨 갱신 뒤에 같은 프레임의 수신 채팅을 먼저 반영한다. 자신의 메시지도 서버 방송으로만 추가한다.
void CPlayerUIInput::Update_Chat()
{
	// 판단 1. m_pChatWindowView의 멤버 Append_ReceivedLine에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pChatWindowView)
	{
		return;
	}

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.Chat.Update");
	const auto update = [this](auto* level)
	{
		vector<CClientReplication::CHAT_LINE> lines;

		if (level)
		{
			level->Drain_ChatLines(lines);
		}

		for (const auto& line : lines)
		{
			m_pChatWindowView->Append_ReceivedLine(line.strNickname, line.strText);
		}

		m_pChatWindowView->Update(level ? level->Get_PlayerCommandSink() : nullptr);
	};
	const auto level = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

	switch (level)
	{
	case LEVEL::BERN:
		update(CLevel_Bern::Get_Active());
		break;
	case LEVEL::VALTAN_ARENA:
		update(CLevel_ValtanArena::Get_Active());
		break;
	case LEVEL::KOUKUSAYDON_ARENA:
		update(CLevel_KoukuSaydonArena::Get_Active());
		break;
	case LEVEL::MAHARAKA:
	case LEVEL::COLOSSEUM:
		update(CLevel_Development::Get_Active(level));
		break;
	default:
		break;
	}
}

// 채팅 뷰가 존재하고 열려 있는지 확인해 플레이어 입력을 채팅에서 처리할지 판단하는 데 쓴다.
bool_t CPlayerUIInput::Is_ChatOpen() const
{
	return m_pChatWindowView && m_pChatWindowView->Is_Open();
}

// 현재 레벨에서 제품 채팅을 표시하는지 검사하고 지원되는 월드에서만 채팅 뷰의 텍스트를 그린다.
void CPlayerUIInput::Render_ChatText()
{
	const uint32_t chatTextLevel = CGameInstance::Get().Get_CurrentLevelID();

	const bool_t bChatTextLevel = ETOUI(LEVEL::BERN) == chatTextLevel || ETOUI(LEVEL::VALTAN_ARENA) == chatTextLevel ||
								  ETOUI(LEVEL::KOUKUSAYDON_ARENA) == chatTextLevel ||
								  ETOUI(LEVEL::MAHARAKA) == chatTextLevel || ETOUI(LEVEL::COLOSSEUM) == chatTextLevel;

	if (nullptr != m_pChatWindowView && bChatTextLevel)
	{
		m_pChatWindowView->RenderText();
	}
}

void CPlayerUIInput::Cancel_ChatInteraction()
{
	// 판단 1. 채팅창의 진행 중인 포인터 조작을 취소하고 키 입력도 일시 중단한다.
	if (m_pChatWindowView)
	{
		m_pChatWindowView->Cancel_Interaction();
		m_pChatWindowView->Suspend_Input();
	}
}

// 채팅 입력을 닫고 레이아웃 슬롯을 모두 숨겨 입력창과 표시물이 함께 사라지게 한다.
void CPlayerUIInput::Close_AndHideChat()
{
	// 판단 1. m_pChatWindowView의 멤버 Close_Input에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pChatWindowView)
	{
		return;
	}

	m_pChatWindowView->Close_Input();
	m_pChatWindowView->Hide_AllSlots();
}

// 탈것·칭호·아이템 UI가 현재 지원 Level의 controller를 차용한다.
// 호출 위치 · Find_InventoryCommandSink
CPlayerController* CPlayerUIInput::Find_ActivePlayerController()
{
	// 판단 1. Level이 교체되면 보관해 재사용하지 않으며 미지원 Level은 nullptr다.
	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (ETOUI(LEVEL::BERN) == currentLevel)
	{
		if (CLevel_Bern* pBern = CLevel_Bern::Get_Active())
		{
			return &pBern->Get_PlayerController();
		}
	}
	else if (ETOUI(LEVEL::CHARACTER_SELECT) == currentLevel)
	{
		if (CLevel_CharacterSelect* pCharacterSelect = CLevel_CharacterSelect::Get_Active())
		{
			return &pCharacterSelect->Get_DebugPlayerController();
		}
	}
	else if (ETOUI(LEVEL::VALTAN_ARENA) == currentLevel)
	{
		if (CLevel_ValtanArena* pValtanArena = CLevel_ValtanArena::Get_Active())
		{
			return &pValtanArena->Get_DebugPlayerController();
		}
	}
	else if (ETOUI(LEVEL::KOUKUSAYDON_ARENA) == currentLevel)
	{
		if (CLevel_KoukuSaydonArena* pKoukuArena = CLevel_KoukuSaydonArena::Get_Active())
		{
			return &pKoukuArena->Get_DebugPlayerController();
		}
	}
	else if (ETOUI(LEVEL::COLOSSEUM) == currentLevel)
	{
		if (CLevel_Development* pColosseum = CLevel_Development::Get_Active(LEVEL::COLOSSEUM))
		{
			return &pColosseum->Get_PlayerController();
		}
	}

	return nullptr;
}

// 입력/UI 단계가 아이템 키의 상승 edge를 확인한다.
void CPlayerUIInput::Update_ItemQuickSlotInput()
{
	// UI capture·전경 이탈 중에도 실제 키 edge를 기록해 눌러 둔 키가 창을 닫을 때 새 요청이 되지 않게 한다.
	// 던지는 아이템은 sequence를 로컬 예약하고 PlayerController의 조준 확인 후 제출한다.
	// 판단 1. 요청 실패에도 키 기록은 유지하고 성공한 요청만 sequence를 전진시킨다.
	{
		constexpr int VIRTUAL_KEYS[4] = {0x31, 0x32, 0x33, 0x34};
		const bool_t inputAllowed =
			!m_CombatHUD.Is_Spectating() && GetForegroundWindow() == g_hWnd && !ImGui::GetIO().WantTextInput &&
			!ImGui::GetIO().WantCaptureKeyboard && !CUIInputRouter::Get().Is_TextInputActive() &&
			!CUIInputRouter::Get().Is_MouseClaimedThisFrame() && !CUIInputRouter::Get().Is_CinematicSuppressed() &&
			!(m_pQuickSlotDragView && m_pQuickSlotDragView->Is_Carrying());

		for (int32_t i = 0; i < 4; ++i)
		{
			const bool_t keyDown = CUIInputRouter::Get().Is_ShortcutKeyDown(VIRTUAL_KEYS[i]);

			if (inputAllowed && keyDown && !m_bItemKeyDown[i] && !m_strItemQuickSlot[i].empty())
			{
				Request_UseItem(Find_ActivePlayerController(), m_strItemQuickSlot[i]);
			}

			m_bItemKeyDown[i] = keyDown;
		}
	}
}

// 입력/UI 단계가 탈것 키를 서버 명령으로 전달한다.
void CPlayerUIInput::Update_VehicleQuickSlotInput()
{
	// 5/6/7/8/9/0은 SpecialSkill_1..6에 등록한 탈것의 탑승을 요청한다. 같은 탈것의 키는 하차를 요청하며 결과는 Server 왕복을 따른다.
	// 판단 1. 텍스트 입력 중에는 기존 눌림 기록까지 보존한다.
	if (!ImGui::GetIO().WantTextInput && !CUIInputRouter::Get().Is_TextInputActive())
	{
		constexpr int SPECIAL_VIRTUAL_KEYS[6] = {0x35, 0x36, 0x37, 0x38, 0x39, 0x30}; // 5~9와 0의 가상 키 코드 순서다.
		const bool_t windowFocused = CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow());

		for (int32_t i = 0; i < 6; ++i)
		{
			const bool_t keyDown = windowFocused && CUIInputRouter::Get().Is_ShortcutKeyDown(SPECIAL_VIRTUAL_KEYS[i]);

			if (!m_CombatHUD.Is_Spectating() && keyDown && !m_bSpecialKeyDown[i] && 0u != m_iSpecialQuickSlotVehicle[i])
			{
				const HUD_PLAYER_STATE& quickSlotPlayer = CCombatHUDViewModel::Get().Get_Player();

				const uint32_t iRequest =
					quickSlotPlayer.iVehicleId == m_iSpecialQuickSlotVehicle[i] ? 0u : m_iSpecialQuickSlotVehicle[i];

				if (CPlayerController* pController = Find_ActivePlayerController())
				{
					(void)pController->Request_VehicleRiding(iRequest);
				}
			}

			m_bSpecialKeyDown[i] = keyDown;
		}
	}
}

// 입력/UI 단계가 채팅 열기·닫기와 키 기록을 갱신한다. Enter와 Escape의 서로 다른 입력 허용 조건을 유지한다.
void CPlayerUIInput::Update_ChatWindowInput()
{
	// 판단 1. m_pChatWindowView의 멤버 Is_Open에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pChatWindowView)
	{
		return;
	}

	const auto level = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

	const bool_t supported = level == LEVEL::BERN || level == LEVEL::VALTAN_ARENA ||
							 level == LEVEL::KOUKUSAYDON_ARENA || level == LEVEL::MAHARAKA || level == LEVEL::COLOSSEUM;
	const bool_t focused = supported && GetForegroundWindow() == g_hWnd;
	auto& router = CUIInputRouter::Get();

	const bool_t enterDown = router.Is_ShortcutKeyDown(VK_RETURN);
	const bool_t escapeDown = router.Is_ShortcutKeyDown(VK_ESCAPE);

	if (m_pChatWindowView->Is_Open())
	{
		if (!focused)
		{
			m_pChatWindowView->Suspend_Input();
		}
		else if (escapeDown && !m_bEscapeDown)
		{
			m_pChatWindowView->Close_Input();
		}
	}
	else if (focused && enterDown && !m_bEnterDown && !ImGui::GetIO().WantTextInput && !router.Is_TextInputActive())
	{
		m_pChatWindowView->Open_Input();
	}

	// 포커스 상실·다른 입력창 점유 중에도 키 상태를 기록해야 누른 채 복귀할 때 다시 열리지 않는다.
	m_bEnterDown = enterDown;
	m_bEscapeDown = escapeDown;

	if (focused)
	{
		m_pChatWindowView->Claim_GameplayPointer();
	}
}

// inventory에서 strItemId 값이 m_strItemQuickSlot와 일치하는 항목을 찾는다.
void CPlayerUIInput::Update_ItemQuickSlots(CInventoryView* inventory)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.ItemQuickSlots.Update");
	auto* const layout = m_CombatHUD.Get_Layout();

	if (!inventory)
	{
		return;
	}

	constexpr const char* ITEM_ICON_SLOT_IDS[4] = {"Item_1_Icon", "Item_2_Icon", "Item_3_Icon", "Item_4_Icon"};

	for (int32_t i = 0; i < 4; ++i)
	{
		const ITEM_DEFINITION* pDefinition =
			m_strItemQuickSlot[i].empty() ? nullptr : CItemCatalog::Find_ById(m_strItemQuickSlot[i]);

		// 판단 1. pDefinition의 멤버 strIconPath에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == pDefinition || pDefinition->strIconPath.empty())
		{
			layout->Set_SlotVisible(ITEM_ICON_SLOT_IDS[i], false);
			continue;
		}

		layout->Set_SlotTexture(ITEM_ICON_SLOT_IDS[i], pDefinition->strIconPath);
		layout->Set_SlotVisible(ITEM_ICON_SLOT_IDS[i], true);

		const auto& inventory = CCombatHUDViewModel::Get().Get_Inventory().Items;

		const auto owned = std::find_if(
			inventory.begin(),
			inventory.end(),
			[&](const auto& item)
			{
				return item.strItemId == m_strItemQuickSlot[i] &&
					   item.eEquippedSlot == LostArk::Shared::EQUIPMENT_SLOT::NONE && item.iQuantity > 0u;
			});
		const f32_t cooldown = m_CombatHUD.Resolve_HudCooldownRatio(
			CCombatHUDViewModel::Get().Get_Player(),
			pDefinition->iBattleSkillId,
			pDefinition->iCooldownMs,
			ITEM_SLOT_IDS[i]);

		const f32_t brightness = owned == inventory.end() ? 0.25f : cooldown > 0.f ? 0.45f : 1.f;
		layout->Set_SlotTint(ITEM_ICON_SLOT_IDS[i], float4_t(brightness, brightness, brightness, 1.f));
	}
}

// 세션의 여섯 vehicle ID를 창의 아이콘 목록에서 조회해 특수 퀵슬롯에 표시한다. 정의가 없으면 해당 아이콘만 숨긴다.
void CPlayerUIInput::Update_SpecialQuickSlots(const CVehicleWindowView* vehicles)
{
	auto* const layout = m_CombatHUD.Get_Layout();

	// 판단 1. layout의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == layout)
	{
		return;
	}

	constexpr const char* SPECIAL_ICON_SLOT_IDS[6] = {
		"SpecialSkill_1_Icon",
		"SpecialSkill_2_Icon",
		"SpecialSkill_3_Icon",
		"SpecialSkill_4_Icon",
		"SpecialSkill_5_Icon",
		"SpecialSkill_6_Icon"};

	for (int32_t i = 0; i < 6; ++i)
	{
		const string* pIcon = (0u != m_iSpecialQuickSlotVehicle[i] && nullptr != vehicles)
								  ? vehicles->Find_IconAsset(m_iSpecialQuickSlotVehicle[i])
								  : nullptr;

		if (nullptr == pIcon || pIcon->empty())
		{
			layout->Set_SlotVisible(SPECIAL_ICON_SLOT_IDS[i], false);
			continue;
		}

		layout->Set_SlotTexture(SPECIAL_ICON_SLOT_IDS[i], *pIcon);
		layout->Set_SlotVisible(SPECIAL_ICON_SLOT_IDS[i], true);
	}
}

NS_END
