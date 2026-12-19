#include "Client_StdDefines.h"
#include <WinSock2.h>
#include "ClientUIManager.h"
#include "EstherCutinPresentationService.h"
#include "ClientWindowDisplay.h"
#include "ScenePresentation.h"
#include "Level_Bern.h"
#include "Level_CharacterSelect.h"
#include "SystemOptionWindowView.h"
#include "VehicleWindowView.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "UIInputRouter.h"
#include "NetworkManager.h"
#include "UITextOcclusion.h"
#include "UserSettingsDocument.h"
#include "RaidBossShowcaseService.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "Level_Development.h"

NS_BEGIN(Client)
void CClientUIManager::Initialize_ProductWindows(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context)
{
	m_CombatHUD.Initialize_Layout(device, context);
	m_PlayerWindows.Initialize_CombatAnalysis(device, context);
	m_CombatHUD.Load_SlotDefinitions();
	m_RaidHUD.Initialize_BossLayout(device, context);
	m_PlayerWindows.Initialize_DungeonTimer(device, context);
	m_RaidHUD.Initialize_WorldAndEsther(device, context);
	m_ItemUpgrade.Initialize(device, context);
	m_Lobby.Initialize(device, context);
	m_PlayerWindows.Initialize_Inventory(device, context);
	m_PlayerWindows.Initialize_ServiceWindows(device, context);
	m_PlayerWindows.Initialize_Durability(device, context);
	m_Input.Initialize_Chat(device, context);
	m_PlayerWindows.Initialize_PartyAndCharacterWindows(device, context);
	// N 탈것 창은 앞서 생성한 창들 위에 표시한다.
	m_PlayerWindows.Initialize_VehicleWindow(device, context);
	m_PlayerWindows.Initialize_TitleMapAndSong(device, context);
	// Escape 환경설정 창은 앞선 runtime 창들 위에 표시한다.
	m_PlayerWindows.Initialize_SystemOptionWindow(device, context);
	m_bRaidWindowsReady = true;
	// 운반 중인 quick-slot 아이콘은 마지막에 생성해 모든 창 위에 표시한다.
	m_Input.Initialize_QuickSlotDrag(device, context);
}

// 시네마틱 중 플레이어 창을 어떻게 표시할지 실제 창 관리자와 동기화한다.
void CClientUIManager::Sync_CinematicUI()
{
	m_PlayerWindows.Sync_CinematicUI();
}

bool_t CClientUIManager::Is_CharacterSelectionOpen() const
{
	return m_Lobby.Is_SelectionOpen();
}

// 로딩 전환을 시작할 때 장비 강화 UI를 닫아 이전 월드의 강화 화면이 이어지지 않게 한다.
void CClientUIManager::Close_UpgradeForLoading()
{
	m_ItemUpgrade.Close();
}

// 목적 레벨이 LOBBY일 때만 저장한 로비 복귀 단계를 제공하고 그 밖에는 nullptr를 반환한다.
CCharacterSelectWindowView* CClientUIManager::Find_LobbyReturnStage(const LEVEL target) const
{
	return target == LEVEL::LOBBY ? m_Lobby.Get_ReturnStage() : nullptr;
}

// 레이드 창 준비 플래그를 내려 이후 프레임에서 준비되지 않은 레이드 UI를 투영하지 않게 한다.
void CClientUIManager::Disable_RaidWindowProjection()
{
	m_bRaidWindowsReady = false;
}

void CClientUIManager::Release_LobbyScreensAfterEngine()
{
	m_Lobby.Shutdown();
}

// 엔진 정리 후에 해제하도록 둔 플레이어 창 자원을 정리하고 이전 로딩 레벨 여부도 초기화한다.
void CClientUIManager::Release_PlayerWindowsAfterEngine()
{
	m_PlayerWindows.Release_PlayerWindowsAfterEngine();
	m_bWasLoadingLevel = false;
}

void CClientUIManager::Begin_InputFrame()
{
	// 각 view가 widget 입력을 읽기 전에 프레임별 클릭 추적을 초기화한다.
	// 이전·현재 버튼과 전경 창의 교대는 그리기 성공 여부와 독립적이다.
	CUIInputRouter::Get().Begin_Frame(CNetworkManager::Get().Get_WorldInboundGeneration());
	CUITextOcclusion::Get().Begin_Frame();
	m_PlayerWindows.Sync_CinematicUI();
	m_CombatHUD.Refresh_CombatHUDSubject(false);
}

void CClientUIManager::Update_ProductInput(const f32_t delta, CRenderingProfileService& profiles)
{
	// 각 뷰가 입력을 처리하기 전에 현재 전경 창에 맞춰 커서 잠금을 갱신한다.
	CUserSettings::Get().Update_CursorLock(CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow()));

	auto* const systemOptions = m_PlayerWindows.Find_SystemOptionWindow();

	// 판단 1. Loading 동안 이전 Level의 열린 창을 닫고 새 창 토글도 막아 로딩 화면의 입력 소유권을 유지한다.
	const auto level = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

	const bool_t bLoadingLevel = level == LEVEL::LOADING;

	if (bLoadingLevel && !m_bWasLoadingLevel)
	{
		m_PlayerWindows.Close_RuntimeWindowsForLoading();
	}

	m_bWasLoadingLevel = bLoadingLevel;

	if (!Is_RuntimeUIScreenSuppressed())
	{
		m_PlayerWindows.Update_WindowShortcuts(delta, profiles);
		m_Lobby.Update(level == LEVEL::LOBBY, delta, systemOptions);
		m_PlayerWindows.Update_HUDWindows(delta);
		m_ItemUpgrade.Update(delta);
		m_RaidHUD.Update_Bars(level, delta, m_PlayerWindows.Find_SkillWindow());

		if (auto* cutin = m_RaidHUD.Find_EstherCutin(); cutin && cutin->Needs_FrameUpdate())
		{
			cutin->Update(delta);
		}

		m_PlayerWindows.Claim_PartyGameplayPointer(level);
		m_Input.Update_Input();
	}
	else
	{
		// 시네마틱으로 창을 숨겨도 실제 키 edge는 갱신하되 창의 열림 상태를 바꾸지는 않는다.
		const bool_t focused = CClientWindowDisplay::IsWindowOwnedByCurrentProcess(GetForegroundWindow());
		const bool_t escapeDown = m_PlayerWindows.Sync_SuppressedShortcuts(focused);

		m_Input.Sync_SuppressedInput(focused, escapeDown);
	}
}

void CClientUIManager::Update_HUDProjection(const f32_t fTimeDelta)
{
	// 각 제품 표면의 화면 영역과 layer를 등록해 위쪽 창이 가리는 부분의 글자만 숨긴다.
	m_PlayerWindows.Sync_CinematicUI();

	// 두 표시기는 같은 레벨·컷신 상태를 기준으로 이전 프레임의 체력바와 앵커도 정리한다.
	const bool_t screenSuppressed = Is_RuntimeUIScreenSuppressed();

	m_RaidHUD.Update_WorldHealthBars(fTimeDelta, screenSuppressed);
	m_RaidHUD.Update_MechanicBarAnchor(screenSuppressed);

	if (!screenSuppressed)
	{
		// 레벨 모달이 클릭을 먼저 처리했고 수신 메시지와 roster도 이 프레임의 값으로 확정됐다.
		m_Input.Update_Chat();
		m_PlayerWindows.Update_Party();
	}

	if (!CUIInputRouter::Get().Is_CinematicSuppressed())
	{
		m_PlayerWindows.Register_UITextOccluders();
	}
}

void CClientUIManager::Submit_Portraits(const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context)
{
	// 월드/UI가 SRV를 읽기 전에 실행할 초상화 draw를 예약한다. 실제 target 렌더는 뒤의 Engine Renderer가 처리한다.
	// 판단 1. 시네마틱이 HUD를 숨기는 동안에는 레이드 초상화도 제출하지 않는다. 레벨별 대상을 모으기 전에 공통 표시 상태를 확인한다.
	if (!CUIInputRouter::Get().Is_CinematicSuppressed())
	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Render.Portraits");
		// Engine::CProfilerGpuScope gpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Render.Portraits");
		m_PlayerWindows.Render_PlayerPortraits();
		m_Lobby.Render_SelectionPortraits();

		if (auto* pArena = CLevel_KoukuSaydonArena::Get_Active();
			nullptr != pArena && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::KOUKUSAYDON_ARENA))
		{
			pArena->Render_MvpPortraits();
		}

		if (auto* pValtan = CLevel_ValtanArena::Get_Active();
			nullptr != pValtan && CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::VALTAN_ARENA))
		{
			pValtan->Render_MvpPortraits();
		}
	}

	m_PlayerWindows.Render_ColosseumTransferPortrait(device, context);

	if (auto* colosseum = CLevel_Development::Get_Active(LEVEL::COLOSSEUM))
	{
		colosseum->Submit_ColosseumLoadingPortraits();
	}
}

// 시네마틱 UI 억제 여부를 확인한 뒤 레이드 보스 쇼케이스 서비스에 장치·컨텍스트를 넘겨 화면을 그린다.
void CClientUIManager::Render_BossShowcase(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context)
{
	// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Render.BossShowcase");
	// Engine::CProfilerGpuScope gpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Render.BossShowcase");
	if (!CUIInputRouter::Get().Is_CinematicSuppressed())
	{
		CRaidBossShowcaseService::Render(device, context);
	}
}

void CClientUIManager::Render_ProductText(const CKoukuSaydonPresentationPlayer* player)
{
	// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Render.UIText");
	// Engine::CProfilerGpuScope gpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Render.UIText");
	Render_ProductWindowText();
	// 일반 전투 UI를 숨긴 시네마틱 중에도 자막은 별도 경로로 표시한다.
	CScenePresentation::Get().Render_Subtitles(player);
	// 자막 뒤 월드 피해 글자는 자신의 가림 레이어에서 그린다.
	CUITextOcclusion::Get().Apply(UI_TEXT_LAYER::WORLD);

	// 판단 1. 시네마틱으로 피해 표시가 숨겨져도 이벤트 cursor는 진행시켜 나중에 이전 피격을 다시 재생하지 않는다.
	if (CUIInputRouter::Get().Is_CinematicSuppressed())
	{
		m_RaidHUD.RenderDamageNumbers(m_PlayerWindows.Find_SkillWindow());
	}
}
NS_END

// 호출 위치 · CClientUIManager::Render_ProductWindowText
static void Render_LevelText(LEVEL level, CLevel_CharacterSelect* selection, bool_t selectionOverlay)
{
	// 판단 1. 그리기 시작 시 정한 활성 레벨 한 곳에만 전용 텍스트를 제출한다.
	switch (level)
	{
	case LEVEL::CHARACTER_SELECT:
		if (selection)
		{
			if (!selectionOverlay)
			{
				CUITextLayerScope hud(UI_TEXT_LAYER::HUD);
				selection->Render_ArenaSpawnLabels();
			}

			{
				CUITextLayerScope hud(UI_TEXT_LAYER::HUD);
				selection->Render_BrowseLabels();
			}
			CUITextLayerScope modal(UI_TEXT_LAYER::MODAL);
			selection->Render_CreateCharacterModalText();
			selection->Render_CustomizingText();
		}
		break;
	case LEVEL::BERN:
		if (auto* bern = CLevel_Bern::Get_Active())
		{
			{
				CUITextLayerScope hud(UI_TEXT_LAYER::HUD);
				bern->Render_SystemMenuText();
			}
			CUITextLayerScope modal(UI_TEXT_LAYER::MODAL);
			bern->Render_ValtanEntryModalText();
			bern->Render_PartyInviteText();
		}
		break;
	case LEVEL::VALTAN_ARENA:
		if (auto* valtan = CLevel_ValtanArena::Get_Active())
		{
			CUITextLayerScope modal(UI_TEXT_LAYER::MODAL);
			valtan->Render_PartyInviteText();
		}
		break;
	case LEVEL::KOUKUSAYDON_ARENA:
		if (auto* kouku = CLevel_KoukuSaydonArena::Get_Active())
		{
			CUITextLayerScope modal(UI_TEXT_LAYER::MODAL);
			kouku->Render_TransferFailureNotice();
		}
		break;
	case LEVEL::MAHARAKA:
	case LEVEL::COLOSSEUM:
		if (auto* social = CLevel_Development::Get_Active(level))
		{
			CUITextLayerScope modal(UI_TEXT_LAYER::MODAL);
			social->Render_PartyInviteText();
			social->Render_TravelModalText();
		}
		break;
	default:
		break;
	}
}

NS_BEGIN(Client)
void CClientUIManager::Render_ProductWindowText()
{
	// 판단 1. 월드와 제품 창의 기존 가림 레이어·그리기 순서를 한 프레임에서 조합한다.
	if (Is_RuntimeUIScreenSuppressed())
	{
		return;
	}

	const LEVEL level = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

	auto* selection = level == LEVEL::CHARACTER_SELECT ? CLevel_CharacterSelect::Get_Active() : nullptr;
	const bool_t selectionOverlay = selection && selection->Is_ProductPresentationOpen();
	const bool_t mvpPage = CRaidHUDPresenter::Is_MvpResultPageOpen();

	// 미니게임이 전투 HUD를 숨겨도 마감 타이머는 Debug/Release 공통 제품 UI로 표시한다.
	if (!selectionOverlay && !mvpPage)
	{
		m_PlayerWindows.Render_DungeonTimerText();
		CUITextLayerScope HudText(UI_TEXT_LAYER::HUD);

		m_CombatHUD.RenderCombatHUDText(m_PlayerWindows.Is_SkillWindowOpen());
		m_RaidHUD.RenderBossHealthBarText(m_PlayerWindows.Find_SkillWindow());

		m_CombatHUD.RenderChargeGaugeText();
		m_Input.Render_CooldownText(m_PlayerWindows.Is_SkillWindowOpen());
		// 에스더 gauge 글자도 같은 전투 HUD 표시 조건으로 묶는다. 실제 raid 지원 여부는 RenderEstherGaugeText가 검사한다.
		m_RaidHUD.RenderEstherGaugeText(m_PlayerWindows.Find_SkillWindow());
		// 퀵슬롯 키 글자도 HUD의 일부다. popup 위에 남지 않도록 같은 숨김 조건 안에서 그린다.
		m_CombatHUD.RenderQuickSlotKeyLabels();
	}

	{
		CUITextLayerScope HudText(UI_TEXT_LAYER::HUD);

		m_RaidHUD.Render_DeathText();
		m_RaidHUD.Render_RaidClearText();
		m_RaidHUD.Render_ItemAnnounceText();
	}
	m_RaidHUD.RenderDamageNumbers(m_PlayerWindows.Find_SkillWindow());
	m_RaidHUD.Render_WorldHealthBarText();
	m_PlayerWindows.Render_AnalysisAndInventoryText();
	m_PlayerWindows.Render_ServiceWindowText();
	{
		CUITextLayerScope HudText(UI_TEXT_LAYER::HUD);

		m_Lobby.Render_LobbyText();
		m_Lobby.Render_SelectionText();

		if (!mvpPage)
		{
			m_PlayerWindows.Render_MinimapText();
		}
	}
	{
		CUITextLayerScope WindowText(UI_TEXT_LAYER::WINDOW_ITEM_UPGRADE);

		m_ItemUpgrade.Render_Text();
	}
	Render_LevelText(level, selection, selectionOverlay);
	CUITextLayerScope HudText(UI_TEXT_LAYER::HUD);

	// 채팅 sprite를 그리는 Level과 글자의 Level 조건을 맞춘다. 이전 방의 문구가 Loading이나 다른 Level 위에 남지 않게 한다.
	m_Input.Render_ChatText();
	// 파티 글자도 해당 sprite를 그리는 같은 Level에서만 제출한다. 마지막 방의 이름이 전환 화면에 남지 않게 한다.
	m_PlayerWindows.Render_PartyText();

	// 제품 창 글자는 Register_UITextOccluders가 사용한 각 창 layer로 그려 위쪽 창이 덮은 영역에서 숨긴다.
	// Loading에는 sprite가 숨겨지므로 대응하는 창 글자도 제출하지 않는다.
	if (level != LEVEL::LOADING)
	{
		CUITextOcclusion& Occlusion = CUITextOcclusion::Get();

		m_PlayerWindows.Render_CharacterAndAvatarText();
		Occlusion.Apply(UI_TEXT_LAYER::WINDOW_VEHICLE);

		if (auto* vehicleWindow = m_PlayerWindows.Find_VehicleWindow())
		{
			vehicleWindow->Render_Text();
		}

		m_PlayerWindows.Render_TitleAndMapText();
		Occlusion.Apply(UI_TEXT_LAYER::WINDOW_SYSTEM_OPTION);

		if (auto* systemOptions = m_PlayerWindows.Find_SystemOptionWindow())
		{
			systemOptions->Render_Text();
		}

		m_PlayerWindows.Render_SongGaugeText();
	}
}
NS_END
