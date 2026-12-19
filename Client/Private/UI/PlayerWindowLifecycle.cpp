#include "PlayerWindowSet.h"
#include "Client_StdDefines.h"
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
#include "ShopWindowView.h"
#include "RepairWindowView.h"
#include "VehicleWindowView.h"
#include "SystemOptionWindowView.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "Level_Bern.h"
#include "Level_CharacterSelect.h"
#include "Level_Development.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_ValtanArena.h"
#include "EffectFailureDiagnostic.h"
#include "LevelTransitionService.h"
#include "Character.h"

// 같은 다섯 월드의 복제 원본을 빌려 쓴다. 포인터 선점에서는 명단 유무만 읽고 표시 단계에서 한 번 복사한다.
// 호출 위치 · CPlayerWindowSet::Claim_PartyGameplayPointer
template <typename F> static bool Visit_PartyLevel(LEVEL levelId, const F& visit)
{
	switch (levelId)
	{
	case LEVEL::BERN:
		visit(CLevel_Bern::Get_Active());
		break;
	case LEVEL::VALTAN_ARENA:
		visit(CLevel_ValtanArena::Get_Active());
		break;
	case LEVEL::KOUKUSAYDON_ARENA:
		visit(CLevel_KoukuSaydonArena::Get_Active());
		break;
	case LEVEL::MAHARAKA:
	case LEVEL::COLOSSEUM:
		visit(CLevel_Development::Get_Active(levelId));
		break;
	default:
		return false;
	}

	return true;
}

NS_BEGIN(Client)
// Initialize가 STATIC UI view를 생성 순서대로 보유하고 초기 표시 상태를 정한다.
// 앞서 준비한 장치·폰트·원형·catalog를 사용하며, 생성 순서와 기존 실패 처리 방식을 유지한다.
void CPlayerWindowSet::Initialize_CombatAnalysis(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context)
{
	m_pCombatAnalysisView = std::make_unique<CCombatAnalysisFrameView>(device, context);
}

// m_pDungeonTimerView에 CDungeonTimerView를 만들어 단독 소유한다.
void CPlayerWindowSet::Initialize_DungeonTimer(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context)
{
	m_pDungeonTimerView = std::make_unique<CDungeonTimerView>(device, context, ETOUI(LEVEL::STATIC));
}

void CPlayerWindowSet::Initialize_Inventory(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context)
{
	// 현재 스킬 창은 생성하지 않는다. 관련 갱신 분기는 view가 있을 때만 실행된다.
	m_pInventoryView = std::make_unique<CInventoryView>(device, context);
}

// m_pDurabilityHudView에 CDurabilityHudView를 만들어 단독 소유한다.
void CPlayerWindowSet::Initialize_Durability(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context)
{
	m_pDurabilityHudView = std::make_unique<CDurabilityHudView>(device, context);
}

void CPlayerWindowSet::Initialize_PartyAndCharacterWindows(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context)
{
	m_pPartyWindowView = std::make_unique<CPartyWindowView>(device, context);
	m_pMinimapView = std::make_unique<CMinimapView>(device, context, ETOUI(LEVEL::STATIC));
	// 캐릭터 정보 창은 앞서 만든 인벤토리·채팅·파티 위에 그린다. router의 창 우선순위도 해당 view가 관리한다.
	m_pCharacterInfoView = std::make_unique<CCharacterInfoWindowView>(device, context);
	// 아바타 창은 캐릭터 정보 창에서 열리고 그 위에 표시하도록 뒤에 생성한다.
	m_pAvatarBookView = std::make_unique<CAvatarBookWindowView>(device, context);
}

void CPlayerWindowSet::Initialize_TitleMapAndSong(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context)
{
	// 칭호 창은 캐릭터 정보 창에서 열고 그 위에 표시한다.
	m_pHonorTitleWindowView = std::make_unique<CHonorTitleWindowView>(device, context);
	// M 월드 지도 창은 화면 중앙의 큰 패널로 앞선 창 위에 표시한다.
	m_pWorldMapWindowView = std::make_unique<CWorldMapWindowView>(device, context);
	m_pSongCastGaugeView = std::make_unique<CSongCastGaugeView>(device, context);
}

// Loading과 Engine이 정리한 뒤 원래 앱 멤버의 역순으로 창의 COM 참조를 놓는다.
// 일부 창만 초기화된 실패 경로와 재시작도 같은 경로를 사용한다.
void CPlayerWindowSet::Release_PlayerWindowsAfterEngine()
{
	m_pPartyWindowView.reset();
	m_pSongCastGaugeView.reset();
	m_pWorldMapWindowView.reset();
	m_pHonorTitleWindowView.reset();
	m_pTransferPortrait.reset();
	m_pAvatarBookView.reset();
	m_pCharacterInfoView.reset();
	m_pDurabilityHudView.reset();
	m_pInventoryView.reset();
	m_pSkillWindowView.reset();
	m_pMinimapView.reset();
	m_pDungeonTimerView.reset();
	m_pCombatAnalysisView.reset();
	m_bIDown = m_bCharacterInfoKeyDown = m_bVehicleWindowKeyDown = false;
	m_bWorldMapKeyDown = m_bSystemOptionKeyDown = false;
	m_iEscapeWindowCount = 0;
	m_PrevTimerTick = m_PrevTimerDeadline = 0;
	m_TimerSnapshotAge = 0.f;
	m_PrevTimerSubject = LostArk::Shared::INVALID_NET_ENTITY_ID;
#ifdef _DEBUG
	m_bDungeonTimerPreview = m_bKoukuUiPreview = false;
	m_KoukuUiPreview = {};
	m_fDungeonTimerStartSeconds = 90.f;
	m_fDungeonTimerWarningSeconds = 10.f;
#endif
}

// 캐릭터 정보창과 아바타 도감이 보유한 초상화 뷰의 그리기를 각각 요청한다.
void CPlayerWindowSet::Render_PlayerPortraits()
{
	// 판단 1. m_pCharacterInfoView의 참조를 얻은 경우에만 멤버 Render_Portrait에 접근한다.
	if (nullptr != m_pCharacterInfoView)
	{
		(void)m_pCharacterInfoView->Render_Portrait();
	}

	if (nullptr != m_pAvatarBookView)
	{
		(void)m_pAvatarBookView->Render_Portrait();
	}
}

// 생성 인자 combatHUD로 m_CombatHUD를 초기화한다. 이후 메서드는 이 멤버를 통해 대상에 접근한다.
CPlayerWindowSet::CPlayerWindowSet(
	CCombatHUDPresenter& combatHUD,
	CRaidHUDPresenter& raidHUD,
	CLobbyScreens& lobby,
	CItemUpgradeWindow& upgrade,
	CPlayerUIInput& input)
	: m_CombatHUD(combatHUD), m_RaidHUD(raidHUD), m_Lobby(lobby), m_ItemUpgrade(upgrade), m_Input(input)
{
}

CPlayerWindowSet::~CPlayerWindowSet() = default;

// Bern에서 Colosseum LOAD 요청이 남아 있는 Render에서 현재 캐릭터를 전용 target으로 그린다.
// 이후 Level 교체 뒤에도 Loading이 사용할 수 있도록 SRV의 COM 소유 참조를 전환 service에 전달한다.
void CPlayerWindowSet::Render_ColosseumTransferPortrait(
	ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	const uint32_t iLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (ETOUI(LEVEL::BERN) != iLevel)
	{
		// 판단 1. LOADING 동안은 초상화를 유지하고 다른 Level이 활성화되면 service의 참조를 해제한다.
		if (ETOUI(LEVEL::LOADING) != iLevel)
		{
			CLevelTransitionService::Set_TransferPortraitSRV(nullptr);
		}

		return;
	}

	LEVEL_TRANSITION_REQUEST Request;

	if (!CLevelTransitionService::Peek_Pending(Request) || LEVEL_TRANSITION_PHASE::LOAD != Request.ePhase ||
		LEVEL::COLOSSEUM != Request.eTargetLevel)
	{
		return;
	}

	CLevel_Bern* pBern = CLevel_Bern::Get_Active();
	const shared_ptr<CCharacter> pCharacter = nullptr != pBern ? pBern->Get_LocalCharacter() : nullptr;
	const float2_t vViewport = CGameInstance::Get().Get_ViewportSize();

	if (nullptr == pCharacter || vViewport.x <= 0.f || vViewport.y <= 0.f)
	{
		CLevelTransitionService::Set_TransferPortraitSRV(nullptr);
		OutputDebugStringA("[Colosseum.MatchLoading] portrait snapshot skipped: no local character\n");
		return;
	}

	if (nullptr == m_pTransferPortrait)
	{
		m_pTransferPortrait = std::make_unique<CCharacterPortraitRenderer>(device, context);
	}

	// 1280×720 저작 layout에서 373.333×324인 초상화 슬롯을 현재 viewport pixel 크기로 환산한다.
	const uint32_t iWidth = static_cast<uint32_t>(std::lround(373.333f * vViewport.x / 1280.f));
	const uint32_t iHeight = static_cast<uint32_t>(std::lround(324.f * vViewport.y / 720.f));

	// 기존 튜닝 기록은 capture 171625의 머리·눈 위치를 기준으로 class별 눈높이에 비례한 화면 span을 사용했다.
	// 고정 1.3m span 대신 각 캐릭터 크기를 반영한 배경이며 아래 상수는 후속 조정값이다.
	// 기존 후속 튜닝 기록은 capture 052127/211807 비교 뒤 span을 눈높이의 0.71배로 조정했다.
	// 아래 상수는 그 후속값을 사용하며 화면 옆 이동과 yaw를 0으로 둔다.
	constexpr f32_t PORTRAIT_SPAN_PER_EYE = 0.71f;
	constexpr f32_t PORTRAIT_LOOK_PER_EYE = 0.767f;
	constexpr f32_t PORTRAIT_FOV_DEGREES = 30.f;
	constexpr f32_t PORTRAIT_YAW_DEGREES = 0.f;
	constexpr f32_t PORTRAIT_SHIFT_RIGHT = 0.f;
	const f32_t fScale = (std::max)(pCharacter->Get_PresentationScale(), 0.1f);
	f32_t fEyeHeight = 0.f;

	if (!CCharacterPortraitRenderer::Try_Measure_EyeHeight(*pCharacter, fEyeHeight))
	{
		fEyeHeight = 1.04f * fScale;
	}

	// 모델의 눈높이로 세로 span(m)을 정하고 수직 FOV의 반각으로 필요한 카메라 거리(m)를 구한다.
	const f32_t fSpan = PORTRAIT_SPAN_PER_EYE * fEyeHeight;
	CCharacterPortraitRenderer::CAMERA Camera{};
	Camera.fFovDegrees = PORTRAIT_FOV_DEGREES;
	Camera.fLookHeight = PORTRAIT_LOOK_PER_EYE * fEyeHeight;
	Camera.fEyeHeight = Camera.fLookHeight;
	Camera.fDistance = fSpan / (2.f * std::tan(XMConvertToRadians(Camera.fFovDegrees) * 0.5f));
	Camera.fYawDegrees = PORTRAIT_YAW_DEGREES;
	Camera.fLateralOffset = -PORTRAIT_SHIFT_RIGHT * fSpan * static_cast<f32_t>(iWidth) / static_cast<f32_t>(iHeight);
	// 장착 외형은 유지하고 무기만 숨긴 뒤 초상화를 그린다. 곧 Level이 바뀌는 경로이며 이 함수에서 무기 표시를 복원하지 않는다.
	pCharacter->Set_WeaponPartsVisible(false);

	const HRESULT hResult = m_pTransferPortrait->Render(pCharacter, iWidth, iHeight, Camera, 0u, 0u);
	{
		char szLog[256];

		sprintf_s(
			szLog,
			"portrait=3d eyeWorld=%.3f dist=%.2f camH=%.2f look=%.2f fov=%.0f yaw=%.0f lateral=%.3f scale=%.2f rt=%ux%u\n",
			fEyeHeight,
			Camera.fDistance,
			Camera.fEyeHeight,
			Camera.fLookHeight,
			Camera.fFovDegrees,
			Camera.fYawDegrees,
			Camera.fLateralOffset,
			fScale,
			iWidth,
			iHeight);
		OutputDebugStringA("[Colosseum.MatchLoading] ");
		OutputDebugStringA(szLog);
		Write_EffectFailureDiagnostic("Colosseum.MatchLoading", szLog);
	}
	// 정확히 S_OK인 렌더 결과만 Loading으로 넘긴다. 실패하면 이전 service 이미지를 비워 2D 대체 표시를 허용한다.
	CLevelTransitionService::Set_TransferPortraitSRV(S_OK == hResult ? m_pTransferPortrait->Get_SRV() : nullptr);

	if (S_OK != hResult)
	{
		OutputDebugStringA("[Colosseum.MatchLoading] portrait snapshot failed: render returned not-OK\n");
	}
}

// 아직 새 명단을 그리기 전이므로 현재 월드와 직전에 표시한 제목이 모두 유효할 때만 선점한다.
void CPlayerWindowSet::Claim_PartyGameplayPointer(LEVEL levelId) const
{
	// 판단 1. m_pPartyWindowView의 멤버 Claim_GameplayPointer에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pPartyWindowView)
	{
		return;
	}

	Visit_PartyLevel(
		levelId,
		[this](const auto* level)
		{
			if (!level)
			{
				return;
			}

			const auto& roster = level->Get_PartyRoster();

			if (!roster.Members.empty() || roster.GuideCompanion)
			{
				m_pPartyWindowView->Claim_GameplayPointer();
			}
		});
}

// 현재 레벨의 roster와 HP를 읽어 스프라이트와 제목 드래그를 Update에서 확정한다.
void CPlayerWindowSet::Update_Party()
{
	// 판단 1. m_pPartyWindowView의 멤버 Sync_From_Roster에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pPartyWindowView)
	{
		return;
	}

	const auto levelId = static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID());

	const bool supported = Visit_PartyLevel(
		levelId,
		[this](const auto* level)
		{
			if (level)
			{
				m_pPartyWindowView->Sync_From_Roster(level->Get_PartyRoster(), level->Get_PlayerHealth());
			}
		});

	if (!supported)
	{
		return;
	}

	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "UI.Runtime.Party.Update");
	m_pPartyWindowView->Update();
}

// 플레이어의 스킬 창 뷰가 존재하고 열려 있는지 창 관리자에서 확인한다.
bool CPlayerWindowSet::Is_SkillWindowOpen() const
{
	return m_pSkillWindowView && m_pSkillWindowView->Is_Open();
}
NS_END
