#include "PlayerWindowSet.h"
#include "Client_StdDefines.h"
#include "PlayerUIInput.h"
#include "CombatHUDPresenter.h"
#include "RaidHUDPresenter.h"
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
#include "UILayoutRuntime.h"
#include "UIInputRouter.h"
#include "VehicleWindowView.h"
#include "Character.h"
#include "PlayerController.h"
#include "ClientReplication.h"
#include "PlayerCommandSink.h"
#include "NetworkManager.h"

#ifdef _DEBUG
#include "imgui.h"
#include <random>
#endif

NS_BEGIN(Client)
// Update가 복제 HUD 상태로 현재 class·자원·장착 표시를 갱신한다. 지원하지 않거나 overlay가 대신 표시되는 화면에서는 STATIC 슬롯도 명시적으로 숨긴다.
// 장비·구매·수리 요청은 기존 Server 명령 경로로 보내며 이 함수가 권위 인벤토리 값을 직접 확정하지 않는다.
// 직접 호출 · CPlayerWindowSet::Update_HUDWindows(PlayerWindowInput.cpp)
void CPlayerWindowSet::Update_CombatHUD(const f32_t fTimeDelta)
{
	auto* const vehicleWindow = Find_VehicleWindow();

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.CombatHUD.Update");
	if (!Prepare_CombatHUDSlots())
	{
		return;
	}

	auto& combatHUD = m_CombatHUD;
	const auto currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (!combatHUD.Is_Spectating())
	{
		m_Input.Consume_ItemQuickSlotDrop(m_pInventoryView.get());
		m_Input.Update_QuickSlotPresentation(m_pInventoryView.get(), vehicleWindow);
	}

	// 판단 1. 전투 분석 view는 발탄·쿠크 raid에서만 갱신하고 다른 지원 Level에서는 명시적으로 숨긴다.
	if (nullptr != m_pCombatAnalysisView)
	{
		if (!combatHUD.Is_Spectating() &&
			(ETOUI(LEVEL::VALTAN_ARENA) == currentLevel || ETOUI(LEVEL::KOUKUSAYDON_ARENA) == currentLevel))
		{
			m_pCombatAnalysisView->Update(fTimeDelta, combatHUD.Get_CombatHUDPlayer());
		}
		else
		{
			m_pCombatAnalysisView->Hide();
		}
	}

	combatHUD.Update_ModeSlots(vehicleWindow);

	if (!combatHUD.Is_Spectating())
	{
		Update_LocalPlayerWindows(fTimeDelta, currentLevel);
	}

	if (combatHUD.Is_Spectating())
	{
		Hide_SpectatorPrivateHUD();
	}

	combatHUD.Finish_Update(fTimeDelta);
}

// 레이드 관전 대상 교체는 같은 프레임의 입력·드래그·재생 시계를 다시 소비하지 않는다.
void CPlayerWindowSet::Refresh_CombatHUDSlots()
{
	auto* const vehicleWindow = Find_VehicleWindow();

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.CombatHUD.Update");
	// 판단 1. Update_ModeSlots 호출은 Prepare_CombatHUDSlots 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로
	// 처리할 수 없다.
	if (!Prepare_CombatHUDSlots())
	{
		return;
	}

	auto& combatHUD = m_CombatHUD;

	if (!combatHUD.Is_Spectating())
	{
		m_Input.Update_QuickSlotPresentation(m_pInventoryView.get(), vehicleWindow);
	}

	combatHUD.Update_ModeSlots(vehicleWindow);

	if (combatHUD.Is_Spectating())
	{
		Hide_SpectatorPrivateHUD();
	}

	combatHUD.Finish_Update(0.f);
}

bool_t CPlayerWindowSet::Prepare_CombatHUDSlots()
{
	auto* const vehicleWindow = Find_VehicleWindow();
	auto& combatHUD = m_CombatHUD;

	if (nullptr == combatHUD.Get_Layout())
	{
		return false;
	}

	if (combatHUD.Is_Spectating())
	{
		Hide_SpectatorPrivateHUD();
	}

	const uint32_t currentLevel = CGameInstance::Get().Get_CurrentLevelID();

	const bool_t isSupportedLevel =
		currentLevel == ETOUI(LEVEL::BERN) || currentLevel == ETOUI(LEVEL::VALTAN_ARENA) ||
		currentLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA) || currentLevel == ETOUI(LEVEL::DEVELOPMENT) ||
		currentLevel == ETOUI(LEVEL::CHARACTER_SELECT) || currentLevel == ETOUI(LEVEL::COLOSSEUM) ||
		CCombatHUDPresenter::Uses_WaterGunHUD(currentLevel, combatHUD.Get_CombatHUDPlayer());
	const bool_t skillWindowOpen = nullptr != m_pSkillWindowView && m_pSkillWindowView->Is_Open();
	const auto* selection =
		currentLevel == ETOUI(LEVEL::CHARACTER_SELECT) ? CLevel_CharacterSelect::Get_Active() : nullptr;
	const bool_t isCharSelectOverlayOpen = selection && selection->Is_ProductPresentationOpen();

	const HUD_PLAYER_STATE& player = combatHUD.Get_CombatHUDPlayer();

	if (!isSupportedLevel || skillWindowOpen || isCharSelectOverlayOpen || CRaidHUDPresenter::Is_MvpResultPageOpen() ||
		!player.isValid || 0u == player.iMaximumHp || 0u == player.iMaximumResource)
	{
		combatHUD.Hide_CombatHUD();

		// 판단 1. m_pCombatAnalysisView의 참조를 얻은 경우에만 멤버 Hide에 접근한다.
		if (nullptr != m_pCombatAnalysisView)
		{
			m_pCombatAnalysisView->Hide();
		}

		// 인벤토리 등 제품 창도 STATIC sprite를 사용해 Level 전환 뒤 상태가 남는다.
		// 지원하지 않는 화면에서는 호출을 생략하는 대신 명시적으로 숨긴다.
		if (nullptr != m_pInventoryView)
		{
			m_pInventoryView->Hide();
		}

		Hide_ServiceWindows();

		if (nullptr != m_pDurabilityHudView)
		{
			m_pDurabilityHudView->Hide();
		}

		if (nullptr != m_pCharacterInfoView)
		{
			m_pCharacterInfoView->Hide();
		}

		if (nullptr != m_pAvatarBookView)
		{
			m_pAvatarBookView->Hide();
		}

		if (nullptr != vehicleWindow)
		{
			vehicleWindow->Hide();
		}

		if (nullptr != m_pHonorTitleWindowView)
		{
			m_pHonorTitleWindowView->Hide();
		}

		m_Input.Hide_QuickSlotDrag();
		return false;
	}

	combatHUD.Update_ClassSlots();

	return true;
}

// 로컬 플레이어의 제품 창 입력을 한 번 소비한다. 관전 대상의 표시 재적용은 이 함수에 진입하지 않는다.
// 호출 위치 · CPlayerWindowSet::Update_CombatHUD
void CPlayerWindowSet::Update_LocalPlayerWindows(const f32_t fTimeDelta, const uint32_t currentLevel)
{
	auto* const vehicleWindow = Find_VehicleWindow();
	const HUD_PLAYER_STATE& player = CCombatHUDViewModel::Get().Get_Player();

	Update_ServiceWindows();

	// 판단 1. 내구도 view는 유효 플레이어·지원 Level 검사 뒤 실제 장착 아이템의 snapshot을 읽는다.
	// 아래에서 손상 부품이 하나도 없으면 silhouette까지 숨긴다.
	if (nullptr != m_pDurabilityHudView)
	{
		// 판단 1-1. 내구도 표시는 Bern·발탄·쿠크에서만 켜며 다른 Level에서는 숨긴다.
		if (currentLevel == ETOUI(LEVEL::BERN) || currentLevel == ETOUI(LEVEL::VALTAN_ARENA) ||
			currentLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA))
		{
			// 장착 슬롯의 내구도가 0이면 파괴, 30% 미만이면 손상이다. 빈 슬롯이나 정상 장비는 NORMAL이며 손상 부품이 있을 때만 전체 view를 갱신한다.
			using LostArk::Shared::EQUIPMENT_SLOT;
			// CPlayerWindowSet::Update_LocalPlayerWindows의 PART_SLOTS 표에서 한 행을 구성한다. ePart, eSlot를 같은 행에서 읽는다.
			struct HUD_PART_SLOT
			{
				CDurabilityHudView::PART ePart;
				EQUIPMENT_SLOT eSlot;
			};
			constexpr HUD_PART_SLOT PART_SLOTS[] = {
				{CDurabilityHudView::PART::WEAPON, EQUIPMENT_SLOT::WEAPON},
				{CDurabilityHudView::PART::HELMET, EQUIPMENT_SLOT::HELMET},
				{CDurabilityHudView::PART::TOP, EQUIPMENT_SLOT::TOP},
				{CDurabilityHudView::PART::GLOVES, EQUIPMENT_SLOT::GLOVES},
				{CDurabilityHudView::PART::BOTTOMS, EQUIPMENT_SLOT::PANTS},
				{CDurabilityHudView::PART::SHOULDER, EQUIPMENT_SLOT::SHOULDER},
			};
			const auto& InventoryItems = CCombatHUDViewModel::Get().Get_Inventory().Items;

			bool_t bAnyRed = false;

			for (const HUD_PART_SLOT& PartSlot : PART_SLOTS)
			{
				CDurabilityHudView::PART_STATE eState = CDurabilityHudView::PART_STATE::NORMAL;

				for (const LostArk::Shared::INVENTORY_ITEM_SNAPSHOT& Item : InventoryItems)
				{
					// 판단 1-1-1. 이번 순회가 찾는 슬롯은 PartSlot다. Item.eEquippedSlot가 다른 항목에는 같은 처리를 적용하지 않는다.
					if (Item.eEquippedSlot != PartSlot.eSlot)
					{
						continue;
					}

					if (0u == Item.iDurabilityPercent)
					{
						eState = CDurabilityHudView::PART_STATE::DESTROYED;
					}
					else if (Item.iDurabilityPercent < 30u)
					{
						eState = CDurabilityHudView::PART_STATE::DAMAGED;
					}

					break;
				}

				m_pDurabilityHudView->Set_PartState(PartSlot.ePart, eState);
				bAnyRed = bAnyRed || CDurabilityHudView::PART_STATE::NORMAL != eState;
			}

			if (bAnyRed)
			{
				m_pDurabilityHudView->Update();
			}
			else
			{
				m_pDurabilityHudView->Hide();
			}
		}
		else
		{
			m_pDurabilityHudView->Hide();
		}
	}

	if (m_pInventoryView)
	{
		Update_Inventory(*m_pInventoryView, m_pAvatarBookView.get());
	}

	// 판단 2. m_pCharacterInfoView의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pCharacterInfoView)
	{
		// 현재 지원 Level에서 실제 캐릭터의 shared_ptr를 잠시 받아 정보·외형 view 갱신 동안 수명을 유지한다.
		shared_ptr<CCharacter> pLocalCharacter;

		if (ETOUI(LEVEL::BERN) == currentLevel)
		{
			if (CLevel_Bern* pBern = CLevel_Bern::Get_Active())
			{
				pLocalCharacter = pBern->Get_LocalCharacter();
			}
		}
		else if (ETOUI(LEVEL::VALTAN_ARENA) == currentLevel)
		{
			if (CLevel_ValtanArena* pValtanArena = CLevel_ValtanArena::Get_Active())
			{
				pLocalCharacter = pValtanArena->Get_LocalCharacter();
			}
		}
		else if (ETOUI(LEVEL::CHARACTER_SELECT) == currentLevel)
		{
			if (CLevel_CharacterSelect* pCharacterSelect = CLevel_CharacterSelect::Get_Active())
			{
				pLocalCharacter = pCharacterSelect->Get_CharacterInfoCharacter();
			}
		}
		else if (ETOUI(LEVEL::KOUKUSAYDON_ARENA) == currentLevel)
		{
			if (CLevel_KoukuSaydonArena* pKoukuArena = CLevel_KoukuSaydonArena::Get_Active())
			{
				pLocalCharacter = pKoukuArena->Get_LocalCharacter();
			}
		}

		m_pCharacterInfoView->Update(fTimeDelta, pLocalCharacter, player);
		LostArk::Shared::EQUIPMENT_SLOT eUnequipSlot = LostArk::Shared::EQUIPMENT_SLOT::NONE;

		if (m_pCharacterInfoView->Take_UnequipRequest(eUnequipSlot))
		{
			m_Input.Request_Equipment(eUnequipSlot, false, {});
		}

		// 판단 2-1. m_pAvatarBookView의 참조를 얻은 경우에만 멤버 Is_Open에 접근한다.
		if (nullptr != m_pAvatarBookView)
		{
			// 아바타 도감은 캐릭터 정보 창의 버튼으로 토글하며 정보 창을 닫으면 함께 닫는다.
			// 도감의 슬롯·아이템 표시 입력은 기존 정보 view에서 가져온다.
			if (m_pCharacterInfoView->Take_AvatarBookRequest())
			{
				if (m_pAvatarBookView->Is_Open())
				{
					m_pAvatarBookView->Close();
				}
				else
				{
					m_pAvatarBookView->Open();
				}
			}

			if (!m_pCharacterInfoView->Is_Open())
			{
				m_pAvatarBookView->Close();
			}

			m_pCharacterInfoView->Set_Covered(m_pAvatarBookView->Is_Open());
			m_pAvatarBookView->Update(fTimeDelta, pLocalCharacter, player, *m_pCharacterInfoView);
		}

		if (nullptr != vehicleWindow)
		{
			vehicleWindow->Update(fTimeDelta, pLocalCharacter, player);

			// 탈것 창은 stable vehicle ID를 요청한다. 현재 Level의 PlayerController가 대기 sequence와 Server 응답을 소유한다.
			// 여기서는 controller 부재·요청 거부·전송 실패를 기록하며 실제 탑승 가능 여부는 기존 Server 왕복 경계에서 판정한다.
			uint32_t iVehicleId = 0u;

			if (vehicleWindow->Take_RidingRequest(iVehicleId))
			{
				CPlayerController* pController = CPlayerUIInput::Find_ActivePlayerController();

				if (nullptr == pController || !pController->Request_VehicleRiding(iVehicleId))
				{
					OutputDebugStringA(
						"[Client][VehicleWindow] Riding request not sent (no controller, or one is still pending).\n");
				}
			}
		}

		if (nullptr != m_pHonorTitleWindowView)
		{
			// 칭호 창도 정보 창 버튼으로 토글하고 정보 창을 닫으면 함께 닫는다. Server 왕복은 현재 PlayerController로 위임한다.
			if (m_pCharacterInfoView->Take_HonorTitleWindowRequest())
			{
				m_pHonorTitleWindowView->Toggle();
			}

			if (!m_pCharacterInfoView->Is_Open())
			{
				m_pHonorTitleWindowView->Close();
			}

			// 칭호 창이 열렸으면 아래 정보 창 글자를 가리는 표시 상태를 설정한다.
			if (m_pHonorTitleWindowView->Is_Open())
			{
				m_pCharacterInfoView->Set_Covered(true);
			}

			m_pHonorTitleWindowView->Update(fTimeDelta, player);
			uint32_t iTitleId = 0u;

			if (m_pHonorTitleWindowView->Take_TitleRequest(iTitleId))
			{
				CPlayerController* pController = CPlayerUIInput::Find_ActivePlayerController();

				if (nullptr == pController || !pController->Request_HonorTitle(iTitleId))
				{
					OutputDebugStringA(
						"[Client][HonorTitleWindow] Title request not sent (no controller, or one is still pending).\n");
				}
			}
		}
	}

	m_Input.Update_QuickSlotDrag(m_pInventoryView.get(), vehicleWindow);
}

// 타인의 inventory/장착/개인 퀵슬롯은 snapshot에 없으므로 내 정보를 타인 HUD로 표시하지 않는다.
// 창을 닫되 장착·수량·퀵슬롯 저장 값은 보존하며, 관전 종료 뒤 기존 키로 다시 열 수 있다.
void CPlayerWindowSet::Hide_SpectatorPrivateHUD()
{
	auto* const vehicleWindow = Find_VehicleWindow();
	auto& combatHUD = m_CombatHUD;
	auto* const layout = combatHUD.Get_Layout();

	if (m_pCombatAnalysisView)
	{
		m_pCombatAnalysisView->Hide();
	}

	if (m_pDurabilityHudView)
	{
		m_pDurabilityHudView->Hide();
	}

	if (m_pInventoryView)
	{
		m_pInventoryView->Close();
		m_pInventoryView->Hide();
	}

	Close_RepairWindow();
	Close_ShopWindow();
	Hide_ServiceWindows();

	if (m_pCharacterInfoView)
	{
		m_pCharacterInfoView->Close();
		m_pCharacterInfoView->Hide();
	}

	if (m_pAvatarBookView)
	{
		m_pAvatarBookView->Close();
		m_pAvatarBookView->Hide();
	}

	if (vehicleWindow)
	{
		vehicleWindow->Close();
		vehicleWindow->Hide();
	}

	if (m_pHonorTitleWindowView)
	{
		m_pHonorTitleWindowView->Close();
		m_pHonorTitleWindowView->Hide();
	}

	if (m_pSkillWindowView && m_pSkillWindowView->Is_Open())
	{
		m_pSkillWindowView->Toggle();
	}

	m_Input.Hide_QuickSlotDrag();

	// 판단 1. layout의 멤버 Set_SlotVisible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!layout)
	{
		return;
	}

	for (int32_t i = 1; i <= 6; ++i)
	{
		const string slot = "SpecialSkill_" + std::to_string(i);
		layout->Set_SlotVisible(slot, false);
		layout->Set_SlotVisible(slot + "_Icon", false);
	}

	for (int32_t i = 1; i <= 4; ++i)
	{
		const string slot = "Item_" + std::to_string(i);
		layout->Set_SlotVisible(slot, false);
		layout->Set_SlotVisible(slot + "_Icon", false);
	}
}

// 호출 위치 · CPlayerWindowSet::Refresh_SpectatorWindows
void CPlayerWindowSet::Update_DungeonTimer(const f32_t fTimeDelta)
{
	auto& combatHUD = m_CombatHUD;

	// 화면 좌표를 쓰는 HUD이므로 특정 월드에 한정하지 않고 저작 도구가 열린 Level에서도 갱신한다.
	// 판단 1. m_pDungeonTimerView의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pDungeonTimerView)
	{
#ifdef _DEBUG
		CCombatHUDViewModel::Get().Debug_Tick_DungeonTimer(fTimeDelta);
#endif
		// 만료 tick은 Server가 정한다. 받은 tick 사이의 표시만 로컬 경과 시간으로 보간한다.
		{
			CCombatHUDViewModel& HudModel = CCombatHUDViewModel::Get();

			const HUD_PLAYER_STATE& player = combatHUD.Get_CombatHUDPlayer();
			const auto deadline = player.iKoukuMinigameEndTick;

			if (m_PrevTimerTick != player.iServerTick || m_PrevTimerDeadline != deadline ||
				m_PrevTimerSubject != combatHUD.Get_SubjectId())
			{
				m_PrevTimerTick = player.iServerTick;
				m_PrevTimerSubject = combatHUD.Get_SubjectId();
				m_PrevTimerDeadline = deadline;
				m_TimerSnapshotAge = 0.f;
			}
			else
			{
				m_TimerSnapshotAge += (std::max)(0.f, fTimeDelta);
			}

			bool_t previewVisible = false;
#ifdef _DEBUG
			previewVisible = m_bDungeonTimerPreview;
#endif
			if (deadline != 0u || (!HudModel.Is_DungeonTimerRunning() && !previewVisible))
			{
				HUD_DUNGEON_TIMER_STATE state{};
				state.isVisible = player.isValid && deadline != 0u;

				const auto remainingTicks = deadline - player.iServerTick;
				state.fSeconds = state.isVisible && remainingTicks <= 0x7fffffffu
									 ? (std::max)(0.f, static_cast<float>(remainingTicks) / 30.f - m_TimerSnapshotAge)
									 : 0.f;
				HudModel.Set_DungeonTimer(state, false);
			}
		}
		m_pDungeonTimerView->Update(fTimeDelta, CCombatHUDViewModel::Get().Get_DungeonTimer());
	}
}

// 지원하는 네 Level의 marker snapshot 하나로 미니맵과 월드맵을 갱신한다.
// 지역 값의 포인터는 이 호출 동안만 전달하며, 월드맵 요청과 Bern 시전 게이지 갱신도 같은 UI 순서에서 처리한다.
// 직접 호출 · CPlayerWindowSet::Update_HUDWindows(PlayerWindowInput.cpp)
void CPlayerWindowSet::Update_Minimap(const f32_t fTimeDelta)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.Minimap.Update");
	if (nullptr == m_pMinimapView)
	{
		return;
	}

	// 현재 지원 Level의 replication 소유자에게 지역 marker snapshot 값을 수집한다.
	// 이 함수는 복제 객체를 교체하거나 마커 위치를 Server로 보내지 않는다.
	const uint32_t iLevel = CGameInstance::Get().Get_CurrentLevelID();

	CClientReplication::MINIMAP_MARKER_SNAPSHOT Snapshot{};
	LEVEL eLevel = LEVEL::END;
	bool_t bHasSnapshot = false;

	if (ETOUI(LEVEL::BERN) == iLevel)
	{
		if (CLevel_Bern* pBern = CLevel_Bern::Get_Active())
		{
			pBern->Collect_MinimapMarkers(Snapshot);
			eLevel = LEVEL::BERN;
			bHasSnapshot = true;
		}
	}
	else if (ETOUI(LEVEL::VALTAN_ARENA) == iLevel)
	{
		if (CLevel_ValtanArena* pValtanArena = CLevel_ValtanArena::Get_Active())
		{
			pValtanArena->Collect_MinimapMarkers(Snapshot);
			eLevel = LEVEL::VALTAN_ARENA;
			bHasSnapshot = true;
		}
	}
	else if (ETOUI(LEVEL::KOUKUSAYDON_ARENA) == iLevel)
	{
		if (CLevel_KoukuSaydonArena* pKoukuSaydonArena = CLevel_KoukuSaydonArena::Get_Active())
		{
			pKoukuSaydonArena->Collect_MinimapMarkers(Snapshot);
			eLevel = LEVEL::KOUKUSAYDON_ARENA;
			bHasSnapshot = true;
		}
	}
	else if (ETOUI(LEVEL::COLOSSEUM) == iLevel)
	{
		if (CLevel_Development* pColosseum = CLevel_Development::Get_Active(LEVEL::COLOSSEUM))
		{
			pColosseum->Collect_MinimapMarkers(Snapshot);
			eLevel = LEVEL::COLOSSEUM;
			bHasSnapshot = true;
		}
	}

	// 판단 1. 결과 화면에서는 snapshot 전달을 막는다. 카드미로의 기본 미니맵은 유지하며 nullptr 입력만 슬롯을 숨긴다.
	if (CRaidHUDPresenter::Is_MvpResultPageOpen())
	{
		bHasSnapshot = false;
	}

	m_pMinimapView->Update(fTimeDelta, eLevel, bHasSnapshot ? &Snapshot : nullptr);

	// 판단 2. 같은 지역 snapshot을 월드맵에도 전달한다. 유효 지역·로컬 위치가 없으면 월드맵은 자기 표시를 숨긴다.
	if (nullptr != m_pWorldMapWindowView)
	{
		m_pWorldMapWindowView->Update(fTimeDelta, eLevel, bHasSnapshot ? &Snapshot : nullptr);

		// 월드맵이 보관한 이동 intent를 한 번 꺼내 현재 controller의 typed 요청으로 넘긴다.
		// controller 부재·입력 거부·전송 실패는 로그로만 남기며, 실제 이동과 시전 상태 확정은 Server가 맡는다.
		uint16_t iHoleId = 0u;

		if (m_pWorldMapWindowView->Take_SquareHoleRequest(iHoleId))
		{
			CPlayerController* pController = CPlayerUIInput::Find_ActivePlayerController();

			// 콜로세움 종료 후 참가자 복귀인지 복제된 match·local entity로 확인한다. 이 값은 controller의 현재 action 제한 예외에 쓰인다.
			bool_t finishedColosseumReturn = false;

			if (const auto arena = CLevel_Development::Get_Active(LEVEL::COLOSSEUM))
			{
				const auto& match = arena->Get_Replication().Get_ColosseumMatchState();
				const auto local = CNetworkManager::Get().Get_LocalEntityId();
				finishedColosseumReturn =
					match.iMatchId != 0u && match.ePhase == LostArk::Shared::COLOSSEUM_MATCH_PHASE::FINISHED &&
					std::any_of(
						match.Players.begin(),
						match.Players.end(),
						[local](const auto& row)
						{
							return row.iNetEntityId == local && row.bParticipant && row.iTeam < 2u;
						});
			}

			if (nullptr == pController || !pController->Request_UseSquareHole(iHoleId, finishedColosseumReturn))
			{
				OutputDebugStringA(
					"[Client][WorldMapWindow] Square hole request not sent (no controller, or the player is busy).\n");
			}
		}

		// 선박 출발도 별도 local 이동 대신 예약 destination ID를 같은 SquareHole 요청으로 보낸다.
		if (m_pWorldMapWindowView->Take_ShipTravelRequest())
		{
			CPlayerController* pController = CPlayerUIInput::Find_ActivePlayerController();

			if (nullptr == pController ||
				!pController->Request_UseSquareHole(LostArk::Shared::WORLD_MAP_SHIP_TRAVEL_DESTINATION_ID))
			{
				OutputDebugStringA(
					"[Client][WorldMapWindow] Ship travel request not sent (no controller, or the player is busy).\n");
			}
		}
	}

	// 판단 3. m_pSongCastGaugeView의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pSongCastGaugeView)
	{
		m_pSongCastGaugeView->Update(
			fTimeDelta,
			CCombatHUDViewModel::Get().Get_Player(),
			ETOUI(LEVEL::BERN) == CGameInstance::Get().Get_CurrentLevelID());
	}
}
NS_END

#ifdef _DEBUG
void CPlayerWindowSet::RenderKoukuUiPreviewControls()
{
	auto& combatHUD = m_CombatHUD;

	// Engine::CProfilerScope panelScope(CGameInstance::Get().Get_Profiler(), "ImGui.Hub.KoukuUIPreview");
	if (!ImGui::CollapsingHeader("Kouku UI Preview (Debug)", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	CCombatHUDViewModel& viewModel = CCombatHUDViewModel::Get();

	// 아레나 세션 종료의 replication 초기화가 이 덮어쓰기 상태를 해제한다.
	m_bKoukuUiPreview = viewModel.Is_KoukuGimmickPreviewEnabled();

	auto mode = combatHUD.Get_ModePreview(m_KoukuUiPreview.eHudMode);

	/* 목록의 k번째 스킬을 k번째 슬롯에 대응시킨다. 춤 모드는 네 항목을 섞어
	활성화할 때마다 QWER에 배정되는 스킬 순서를 바꾼다. */
	const auto assignSlots = [this, &mode]()
	{
		for (int8_t& iIndex : m_KoukuUiPreview.ModeSkillIndexBySlot)
		{
			iIndex = -1;
		}

		for (uint32_t& iTick : m_KoukuUiPreview.CooldownEndTicks)
		{
			iTick = 0u;
		}

		// 판단 1. mode의 멤버 iSkillCount에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!mode)
		{
			return;
		}

		const size_t iCount = (std::min)(mode->iSkillCount, HUD_KOUKU_SLOT_COUNT);
		vector<int8_t> Order;

		for (size_t k = 0; k < iCount; ++k)
		{
			Order.push_back(static_cast<int8_t>(k));
		}

		if (mode->bRandomOrder)
		{
			std::mt19937 Rng(static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()));
			std::shuffle(Order.begin(), Order.end(), Rng);
		}

		for (size_t k = 0; k < iCount; ++k)
		{
			m_KoukuUiPreview.ModeSkillIndexBySlot[k] = Order[k];
		}
	};

	bool_t bChanged = false;

	// 판단 2. ‘Enable preview’의 값이 실제로 바뀐 경우에만 bChanged에 true 값을 저장한다.
	if (ImGui::Checkbox("Enable preview##Kouku", &m_bKoukuUiPreview))
	{
		bChanged = true;
	}

	int32_t iGauge = static_cast<int32_t>(m_KoukuUiPreview.iMadnessGauge);

	if (ImGui::SliderInt("Madness gauge##Kouku", &iGauge, 0, 100))
	{
		m_KoukuUiPreview.iMadnessGauge = static_cast<uint32_t>(iGauge);
		bChanged = true;
	}

	m_RaidHUD.RenderHUDBarPositionControls();
	constexpr const char* MODE_LABELS[] = {"None", "Clown", "Mario", "Dance", "Card maze"};
	int32_t iMode = static_cast<int32_t>(m_KoukuUiPreview.eHudMode);

	if (ImGui::Combo(
			"HUD mode##Kouku",
			&iMode,
			MODE_LABELS,
			static_cast<int32_t>(sizeof(MODE_LABELS) / sizeof(MODE_LABELS[0]))))
	{
		m_KoukuUiPreview.eHudMode = static_cast<HUD_KOUKU_HUD_MODE>(iMode);
		mode = combatHUD.Get_ModePreview(m_KoukuUiPreview.eHudMode);
		assignSlots();
		bChanged = true;
	}

	if (ImGui::Button("Reroll slot order##Kouku"))
	{
		assignSlots();
		bChanged = true;
	}

	ImGui::SameLine();

	if (ImGui::Button("Start 5s cooldowns##Kouku"))
	{
		const uint32_t iTick = viewModel.Get_Player().iServerTick;

		for (size_t i = 0; i < HUD_KOUKU_SLOT_COUNT; ++i)
		{
			if (m_KoukuUiPreview.ModeSkillIndexBySlot[i] < 0)
			{
				continue;
			}

			m_KoukuUiPreview.CooldownDurationTicks[i] = 150u;
			m_KoukuUiPreview.CooldownEndTicks[i] = iTick + 150u;
		}

		bChanged = true;
	}

	/* 쿠크 아레나의 로컬 캐릭터 위에 공포 상태 문구를 시험 표시한다. 이 버튼은
	Server의 공포 적용을 기다리지 않고 Debug_Fire_StatusEffectTextPreview에 표시를 요청하므로
	문구의 움직임을 확인하는 경로이며 실제 전투 상태를 결정하지 않는다. */
	if (ImGui::Button("Fire fear status word##Kouku"))
	{
		viewModel.Debug_Fire_StatusEffectTextPreview();
	}

	ImGui::SameLine();
	ImGui::TextDisabled("KoukuSaydon arena only");
	/* 구석 미니게임 타이머의 로컬 미리보기다. m_pDungeonTimerView가 실제 화면에
	   표시하며 HUD Layout Tool은 문양 배치를 맡는다. 아래 버튼은 CCombatHUDViewModel의
	   preview 타이머만 조절하고 Server의 제한 시간을 변경하지 않는다. */
	ImGui::SeparatorText("Dungeon timer (Debug)");
	{
		HUD_DUNGEON_TIMER_STATE timer = viewModel.Get_DungeonTimer();
		bool_t bRunning = viewModel.Is_DungeonTimerRunning();
		bool_t bTimerChanged = false;

		if (ImGui::Checkbox("Show timer##Kouku", &m_bDungeonTimerPreview))
		{
			timer.isVisible = m_bDungeonTimerPreview;
			timer.fSeconds = m_fDungeonTimerStartSeconds;

			if (!m_bDungeonTimerPreview)
			{
				bRunning = false;
			}

			bTimerChanged = true;
		}

		ImGui::SameLine();
		ImGui::SetNextItemWidth(90.f);

		if (ImGui::InputFloat("Start s##Kouku", &m_fDungeonTimerStartSeconds, 0.f, 0.f, "%.0f"))
		{
			m_fDungeonTimerStartSeconds = (std::clamp)(m_fDungeonTimerStartSeconds, 0.f, 3599.f);
			timer.fSeconds = m_fDungeonTimerStartSeconds;
			bTimerChanged = true;
		}

		ImGui::SameLine();
		ImGui::SetNextItemWidth(90.f);

		if (ImGui::InputFloat("Warn s##Kouku", &m_fDungeonTimerWarningSeconds, 0.f, 0.f, "%.0f"))
		{
			m_fDungeonTimerWarningSeconds = (std::clamp)(m_fDungeonTimerWarningSeconds, 0.f, 600.f);
			bTimerChanged = true;
		}

		if (ImGui::Button(bRunning ? "Pause##KoukuTimer" : "Run##KoukuTimer"))
		{
			bRunning = !bRunning;

			if (bRunning)
			{
				m_bDungeonTimerPreview = true;
				timer.isVisible = true;

				/* 0초에서 멈춘 타이머는 남은 시간을 설정한 뒤 새로 시작한다. 0초를 그대로
				   재개해 처음부터 경고 색상과 분리 표시가 나오는 것을 피한다. */
				if (timer.fSeconds <= 0.f)
				{
					timer.fSeconds = m_fDungeonTimerStartSeconds;
				}
			}

			bTimerChanged = true;
		}

		ImGui::SameLine();

		if (ImGui::Button("Reset##KoukuTimer"))
		{
			timer.fSeconds = m_fDungeonTimerStartSeconds;
			bRunning = false;
			bTimerChanged = true;
		}

		ImGui::SameLine();
		ImGui::TextDisabled(
			"%02d:%02d",
			static_cast<int32_t>(timer.fSeconds) / 60,
			static_cast<int32_t>(timer.fSeconds) % 60);

		if (bTimerChanged)
		{
			timer.fWarningSeconds = m_fDungeonTimerWarningSeconds;
			viewModel.Debug_Set_DungeonTimer(timer, bRunning);
		}
	}

	if (bChanged)
	{
		m_KoukuUiPreview.isValid = m_bKoukuUiPreview;
		m_KoukuUiPreview.iMadnessMaximum = 100u;
		viewModel.Debug_Set_KoukuGimmickPreview(m_KoukuUiPreview);
	}

	ImGui::TextDisabled("Preview only (no Server truth). Modes: %zu loaded.", combatHUD.Get_ModeCount());
}
#endif

NS_BEGIN(Client)
// Update_DungeonTimer에 0.f를 인자로 전달한다.
void CPlayerWindowSet::Refresh_SpectatorWindows()
{
	Refresh_CombatHUDSlots();
	Update_DungeonTimer(0.f);
}
NS_END
