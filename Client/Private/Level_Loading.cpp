// 목적지의 로딩 화면을 구성하고 리소스 준비·실패 복구·Level 활성화 요청을 진행한다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include <DirectXColors.h>
#include "Level_Loading.h"
#include "Loading_UIPresentation.h"
#include "ColosseumLoadingView.h"
#include "WorldSequencePlayer.h"
#include "CharacterSelectionState.h"
#include "CharacterSelectWindowView.h"
#include "ClickMoveEffect.h"
#include "DataJson.h"
#include "Loading_EffectCatalog.h"
#include "EffectFailureDiagnostic.h"
#include "Loading_EffectJob.h"
#include "Effect_Presentation.h"
#include "GameInstance.h"
#include "UIInputRouter.h"
#include "UILayoutRuntime.h"
#include "LevelTransitionService.h"
#include "LevelRegistry.h"
#include "Loader.h"
#include "NetworkManager.h"
#include "ProjectDataRoot.h"
#include "UI_Sprite.h"

NS_BEGIN(Client)
using namespace LoadingPresentation;

// Level_Manager.cpp의 CLevel_Manager::Update가 현재 레벨에 프레임 경과 시간(초)을 넘겨 가상 호출한다.
void CLevel_Loading::Update(const f32_t fTimeDelta)
{
	// 판단 1. 오류를 이미 보고한 프레임부터는 작업 결과를 다시 처리하지 않고 복구 화면에 입력을 넘긴다.
	if (m_isFailureReported)
	{
		// 판단 1-1. 실패 상태에서도 복구 화면이 만들어진 경우에만 복구 명령을 읽을 수 있다.
		if (m_pRecoveryView)
		{
			Update_RecoveryInput();
		}

		return;
	}

	// 판단 2. 로더가 아직 없으면 이 프레임이 읽을 진행 상태도 없다. 다음 프레임으로 넘긴다.
	if (!m_pLoader)
	{
		return;
	}

	// 이 프레임의 실패·진행률·활성화가 같은 워커 결과를 사용한다.
	const HRESULT loaderResult = m_pLoader->Get_Result();

	// 판단 3. 실패한 작업의 HRESULT와 진행 문구를 함께 넘겨 복구 화면에서 어느 준비 단계가 멈췄는지 알 수 있게 한다.
	if (FAILED(loaderResult))
	{
		const auto progress = m_pLoader->Get_ProgressSnapshot();

		Recover_FromFailure(loaderResult, "loading.target-resource-load", progress.strStatus);
		return;
	}

	// S_FALSE인 동안에도 이펙트 명령과 화면을 진행해야 워커가 작업을 마칠 수 있다.
	const bool_t bLoaderFinished = S_OK == loaderResult;
	const HRESULT targetResult = Update_TargetPreparation(bLoaderFinished);

	// 판단 4. 리소스 작업 결과와 목적지 표현 준비 결과는 따로 온다. 표현 준비가 실패했으면 진행 표시나 활성화로 넘어가지 않는다.
	if (FAILED(targetResult))
	{
		return;
	}

	const bool_t bTargetPresentationReady = S_OK == targetResult;

	Update_LoadProgress(fTimeDelta, bLoaderFinished, bTargetPresentationReady);
	Update_ProgressSprites();

	// 판단 5. 로더와 목적지 표현이 모두 준비된 첫 프레임에만 전환을 요청한다. 이후 프레임의 중복 요청은 활성화 플래그가 막는다.
	if (bLoaderFinished && bTargetPresentationReady && !m_isActivationRequested)
	{
		Request_LevelActivation();
	}

	// 판단 6. 콜로세움 전용 화면도 공통 로딩 화면에서 계산한 표시 진행률을 읽는다.
	if (m_pColosseumLoading)
	{
		m_pColosseumLoading->Set_Progress(m_fShownProgress);
	}

	__super::Update(fTimeDelta);
}

HRESULT CLevel_Loading::Render()
{
	if (FAILED(__super::Render()))
	{
		return E_FAIL;
	}

	// 1920×1080 원본 스테이지의 글자 크기를 레이아웃 기준 좌표와 현재 뷰포트로 변환한다.
	const auto viewport = CGameInstance::Get().Get_ViewportSize();

	const float2_t viewportScale{viewport.x / m_vChromeResolution.x, viewport.y / m_vChromeResolution.y};

	// 판단 1. m_pColosseumLoading의 참조를 얻은 경우에만 멤버 Render에 접근한다.
	if (nullptr != m_pColosseumLoading)
	{
		m_pColosseumLoading->Render();
	}
	else
	{
		CLoading::Draw_LoadingLine(
			TEXT("Font_YoonGasiIIM"),
			m_strTitleText.c_str(),
			m_vTitlePos,
			TITLE_TEXT_SIZE,
			Colors::White,
			viewportScale);
	}

	if (!m_strTipText.empty() && nullptr == m_pColosseumLoading)
	{
		// 안내 분류의 색은 원본 텍스트 필드에 지정된 값을 쓴다.
		CLoading::Draw_LoadingLine(
			TEXT("Font_YoonGasiIIM"),
			m_strScenarioLabel.c_str(),
			m_vScenarioPos,
			SCENARIO_TEXT_SIZE,
			SCENARIO_TEXT_COLOR,
			viewportScale);

		CLoading::Draw_LoadingLine(
			TEXT("Font_YG760"),
			m_strTipText.c_str(),
			m_vTipPos,
			TIP_TEXT_SIZE,
			Colors::White,
			viewportScale);
	}

	Render_LoadingRecoveryProduct();

#ifdef _DEBUG
	Render_LoadingProgressDiagnostics();
	if (nullptr != m_pLoader)
	{
		m_pLoader->Print_Text();
	}
#endif
	m_bReturnChromeRendered = true;

	return S_OK;
}

HRESULT CLevel_Loading::Update_TargetPreparation(const bool_t bLoaderFinished)
{
	if (m_isActivationRequested)
	{
		return S_OK;
	}

	// 판단 1. 캐릭터 선택으로 돌아가는 동안에는 슬롯 미리보기와 표시 준비가 끝날 때까지 로딩 레벨이 화면을 소유한다.
	if (m_pCharacterSelectReturn)
	{
		// 복귀 중인 로비는 워커 자원과 선택창 모델 준비, 로딩 화면의 첫 표시를 차례로 확인한다.
		// 판단 1-1. 작업자가 자원을 준비 중이면 다음 프레임에 다시 검사할 수 있도록 S_FALSE를 돌려준다.
		if (!bLoaderFinished)
		{
			return S_FALSE;
		}

		const HRESULT ready = m_pCharacterSelectReturn->Advance_EntryPreparation(
			m_strCharacterSelectPreparationStatus,
			m_fCharacterSelectPreparationProgress);

		// 판단 1-2. E_PENDING은 다음 프레임까지 기다릴 수 있는 상태다. 다른 실패만 복구 화면으로 넘긴다.
		if (FAILED(ready) && E_PENDING != ready)
		{
			Recover_FromFailure(ready, "loading.character-presentation", m_strCharacterSelectPreparationStatus);
			return ready;
		}

		// 판단 1-3. 캐릭터 선택창 자원 준비와 복귀용 로딩 화면의 첫 그리기가 모두 끝나야 레벨을 넘긴다. 하나라도 남으면 다음 프레임에 같은 상태를 확인한다.
		return S_OK == ready && m_bReturnChromeRendered ? S_OK : S_FALSE;
	}

	const bool_t bEffectsReady = Advance_TargetEffectPreparation(bLoaderFinished);

	// 판단 2. 쿠크 필수 이펙트의 실패 원인은 작업에서 읽는다. 워커가 끝난 뒤 부분 자원을 회수한다.
	if (LEVEL::KOUKUSAYDON_ARENA == m_eNextLevelID && bLoaderFinished && m_iEffectPreparationFailedCount != 0u)
	{
		Recover_FromEffectFailure();
		return E_FAIL;
	}

	return bEffectsReady ? S_OK : S_FALSE;
}

void CLevel_Loading::Update_LoadProgress(f32_t fTimeDelta, bool_t bLoaderFinished, bool_t bTargetPresentationReady)
{
	const CLoader::PROGRESS_SNAPSHOT LoaderProgress = m_pLoader->Get_ProgressSnapshot();

	// 완료 단계 수와 진행 중인 단계의 비율을 합산한다. 정량화할 수 없는 단계에는 경과 시간을 사용하고 병렬 이펙트 준비량은 별도 비중으로 더한다.
	f32_t fLoaderLane = 0.f;

	if (bLoaderFinished)
	{
		fLoaderLane = 1.f;
	}
	else if (0u != LoaderProgress.iPhaseCount)
	{
		const size_t iPhase = (std::min)(LoaderProgress.iPhaseIndex > 0u ? LoaderProgress.iPhaseIndex - 1u : 0u,
										 LoaderProgress.iPhaseCount - 1u);
		f32_t fInPhase = 0.f;

		if (0u != LoaderProgress.iTotal)
		{
			fInPhase = static_cast<f32_t>((std::min)(LoaderProgress.iCompleted, LoaderProgress.iTotal)) /
					   static_cast<f32_t>(LoaderProgress.iTotal);
		}
		else
		{
			fInPhase = OPAQUE_PHASE_CAP *
					   (1.f - std::exp(-static_cast<f32_t>(LoaderProgress.iElapsedMs) / OPAQUE_PHASE_TAU_MS));
		}

		fLoaderLane = (static_cast<f32_t>(iPhase) + std::clamp(fInPhase, 0.f, 1.f)) /
					  static_cast<f32_t>(LoaderProgress.iPhaseCount);
	}

	if (m_pCharacterSelectReturn)
	{
		fLoaderLane = 0.2f * fLoaderLane + 0.8f * m_fCharacterSelectPreparationProgress;
	}

	f32_t fEffectLane = 0.f;
	const auto effectJob = m_pLoader->Get_EffectLoadJob();

	if (effectJob)
	{
		const auto EffectProgress = effectJob->Get_Progress();

		switch (EffectProgress.ePhase)
		{
		case EFFECT_LOAD_PROGRESS_PHASE::TARGET_STAGE:
			if (EffectProgress.bDeterminate && 0u != EffectProgress.iTotal)
			{
				fEffectLane = 0.5f * static_cast<f32_t>((std::min)(EffectProgress.iCompleted, EffectProgress.iTotal)) /
							  static_cast<f32_t>(EffectProgress.iTotal);
			}
			break;
		case EFFECT_LOAD_PROGRESS_PHASE::EPOCH_STAGE_COMPLETE:
		case EFFECT_LOAD_PROGRESS_PHASE::CLOSED:
		{
			const uint32_t iSettledCount = (min)(m_iEffectPreparationPreparedCount + m_iEffectPreparationFailedCount,
												 m_iEffectPreparationTargetCount);

			fEffectLane = 0.5f + 0.5f * (0u != m_iEffectPreparationTargetCount
											 ? static_cast<f32_t>(iSettledCount) /
												   static_cast<f32_t>(m_iEffectPreparationTargetCount)
											 : 1.f);
			break;
		}
		default:
			break;
		}

		if (bTargetPresentationReady)
		{
			fEffectLane = 1.f;
		}
	}

	if (m_isEffectLoadJobStarted && !m_isActivationRequested)
	{
		CEffectPresentationService::Advance_LoadingProductCuePreparation(
			m_pDevice,
			m_pContext,
			effectJob,
			m_iEffectLoadJobEpoch);
	}

	const bool_t bLoadComplete = bLoaderFinished && bTargetPresentationReady;
	const f32_t fEffectShare = effectJob ? EFFECT_LANE_SHARE : 0.f;
	const f32_t fDisplayProgress =
		bLoadComplete ? 1.f : (std::min)(fLoaderLane * (1.f - fEffectShare) + fEffectLane * fEffectShare, 0.99f);

	// 판단 1. 준비 작업이 재시작돼도 이미 표시한 진행률은 유지한다.
	m_fTargetProgress = (max)(m_fTargetProgress, std::clamp(fDisplayProgress, 0.f, 1.f));

	if (bLoadComplete)
	{
		// 판단 2. 두 준비 조건이 충족되면 레벨이 활성화되기 전에 진행 표시를 100%로 맞춘다.
		m_fShownProgress = 1.f;
	}
	else
	{
		const f32_t fStep = std::clamp((max)(0.f, fTimeDelta), 0.f, 0.1f);

		m_fShownProgress += (m_fTargetProgress - m_fShownProgress) * (1.f - std::exp(-6.f * fStep));
	}
}

void CLevel_Loading::Update_ProgressSprites()
{
	// 레이아웃의 마스크 왼쪽은 고정하고 진행률에 따라 오른쪽 끝을 이동한다.
	const f32_t fRevealLeft = m_fProgressMaskLeft;
	const f32_t fRevealRight = fRevealLeft + m_fProgressMaskWidth * std::clamp(m_fShownProgress, 0.f, 1.f);

	if (nullptr != m_pProgressFill && m_fProgressFillWidth > 0.f)
	{
		// 채움 이미지의 원래 폭에서 현재 드러나는 부분의 UV와 사각형을 함께 구한다.
		const f32_t fLeftU = std::clamp((fRevealLeft - m_fProgressFillLeft) / m_fProgressFillWidth, 0.f, 1.f);
		const f32_t fRightU = std::clamp((fRevealRight - m_fProgressFillLeft) / m_fProgressFillWidth, 0.f, 1.f);
		const f32_t fWindowWidth = (fRightU - fLeftU) * m_fProgressFillWidth;

		// 너비가 0이면 변환 축이 사라지므로 유효한 너비가 생길 때까지 채움 스프라이트를 숨긴다.
		m_pProgressFill->Set_Visible(fWindowWidth > 0.f);

		if (fWindowWidth > 0.f)
		{
			m_pProgressFill->Set_UVWindow(float2_t(fLeftU, 0.f), float2_t(fRightU - fLeftU, 1.f));
			m_pProgressFill->Set_Rect(
				m_fProgressFillLeft + fLeftU * m_fProgressFillWidth + fWindowWidth * 0.5f,
				m_fProgressFillCenterY,
				fWindowWidth,
				m_fProgressFillHeight);
		}
	}

	// 판단 1. m_pProgressGlow의 참조를 얻은 경우에만 멤버 Set_Rect에 접근한다.
	if (nullptr != m_pProgressGlow)
	{
		// 끝점 이미지의 기준점이 마스크 오른쪽 끝에 오도록 GLOW_ANCHOR_RATIO를 적용한다.
		m_pProgressGlow->Set_Rect(
			fRevealRight - (GLOW_ANCHOR_RATIO - 0.5f) * m_fProgressGlowWidth,
			m_fProgressGlowCenterY,
			m_fProgressGlowWidth,
			m_fProgressGlowHeight);
	}
}

// Write_EffectFailureDiagnostic에 "Kouku.Loading.GateReady"를 인자로 전달한다.
void CLevel_Loading::Request_LevelActivation()
{
	if (CLevelTransitionService::Request_Activation(m_eNextLevelID, "loading.complete", m_iLobbyCommandToken))
	{
		m_isActivationRequested = true;
		m_iLobbyCommandToken = INVALID_LOBBY_COMMAND_TOKEN;

		// 판단 1. LEVEL::KOUKUSAYDON_ARENA 상태에 들어온 경우의 동작은 Write_EffectFailureDiagnostic 호출로 처리한다.
		if (LEVEL::KOUKUSAYDON_ARENA == m_eNextLevelID)
		{
			Write_EffectFailureDiagnostic(
				"Kouku.Loading.GateReady",
				"elapsed_ms=" + std::to_string(GetTickCount64() - m_iKoukuLoadStartedMs) +
					" v1_targets=" + std::to_string(m_iEffectPreparationTargetCount) +
					" v2_targets=" + std::to_string(m_KoukuV2EffectTargets.size()));
		}
	}
	else
	{
		OutputDebugStringA("[Level_Loading] Activation request was rejected; retrying.\n");
	}
}

// Initialize가 목적지를 저장한 뒤 호출한다. 제목·분류·안내 문구만 선택하며 화면 객체는 만들지 않는다.
// 캐릭터 선택창 복귀를 먼저 판정하고, 베른의 마하라카 복귀 문구는 이전 월드에 따라 고른다.
void CLevel_Loading::Initialize_LoadingText()
{
	m_strScenarioLabel = L"시나리오";

	if (LEVEL::CHARACTER_SELECT == m_eNextLevelID || m_pCharacterSelectReturn)
	{
		m_strTitleText = L"시작되는 운명";
		m_strScenarioLabel = L"정보";
		m_strTipText = L"161기는 원래 11명 이었습니다";
	}
	else if (LEVEL::VALTAN_ARENA == m_eNextLevelID)
	{
		m_strTitleText = L"부활한 마수의 심장";
		m_strTipText = L"부활한 마수의 심장에서 짐승들의 울부짖음이 들려옵니다.";
	}
	else if (LEVEL::KOUKUSAYDON_ARENA == m_eNextLevelID)
	{
		m_strTitleText = L"한밤중의 서커스";
		m_strTipText = L"한밤중의 서커스는 당신을 진심으로 환영합니다.";
	}
	else if (LEVEL::MAHARAKA == m_eNextLevelID)
	{
		// 마하라카 이름은 zone 57009, 안내는 sys.hint.zone_island_323의 색상 태그를 제거한 문구.
		m_strTitleText = L"마하라카 파라다이스";
		m_strScenarioLabel = L"정보";
		m_strTipText = L"마하라카 섬의 다양한 놀이에 참여하면 마하라카 잎새를 얻을 수 있습니다.";
	}
	else if (LEVEL::COLOSSEUM == m_eNextLevelID)
	{
		// 콜로세움 제목은 colosseumLoadingS3, 안내는 sys.hint.zone_colosseum_010의 문구.
		m_strTitleText = L"섬멸전 - 콜로세움";
		m_strScenarioLabel = L"팁";
		m_strTipText = L"상대팀 PvP 계급이 너무 높나요? 걱정 마세요. 실력 평점은 비슷합니다.";
	}
	else if (LEVEL::BERN == m_eNextLevelID && LEVEL::MAHARAKA == CLevelTransitionService::Get_LastWorldTransferOrigin())
	{
		// 마하라카에서 베른 바다로 복귀할 때는 zone 30703의 이름과 항해 안내 문구를 사용.
		m_strTitleText = L"기에나의 바다";
		m_strScenarioLabel = L"정보";
		m_strTipText = L"각종 주화를 통해 더 좋은 선원을 획득할 수 있습니다.";
	}
	// 판단 1. LEVEL::LOBBY == m_eNextLevelID에 따라 실행 대상이 갈린다. 이 조건이면 m_strScenarioLabel.clear 호출로 진행하고 반대쪽은
	// m_strTitleText 갱신을 수행한다.
	else if (LEVEL::LOBBY == m_eNextLevelID)
	{
		// 일반 Lobby 로딩은 문구를 표시하지 않는다. 실패 안내 화면은 별도로 준비한다.
		m_strScenarioLabel.clear();
	}
	else
	{
		m_strTitleText = L"베른 성";
		m_strScenarioLabel = L"정보";
		m_strTipText = L"제 1대 이펙트 담당자는 극심한 우울증을 호소하며 이펙트 담당직을 사퇴했습니다";
	}
}

HRESULT CLevel_Loading::Ready_LoadingScreen()
{
	// 판단 1. 첫 로비는 공통 배경을 생략하고, 콜로세움은 전용 매치 화면을 쓴다.
	const bool_t bLobby = LEVEL::LOBBY == m_eNextLevelID;
	const bool_t bLobbyWithoutRoster = bLobby && nullptr == m_pCharacterSelectReturn;
	const bool_t bColosseum = LEVEL::COLOSSEUM == m_eNextLevelID;

	if (!bLobbyWithoutRoster && !bColosseum)
	{
		if (FAILED(Ready_Layer_Chrome()))
		{
			return E_FAIL;
		}
	}

	if (bColosseum)
	{
		Ready_ColosseumMatchView();
	}

	if (bLobby)
	{
		m_pRecoveryView = make_unique<CUILayoutRuntime>(
			m_pDevice,
			m_pContext,
			ETOUI(LEVEL::LOADING),
			TEXT("Layer_UI"),
			L"UI/Loading/LoadingRecovery.json");
		m_pRecoveryView->Set_SlotVisible("LoadingRecovery_Panel", false);
		m_pRecoveryView->Set_SlotVisible("LoadingRecovery_RetryButton", false);
	}

	return S_OK;
}

// 새 세대의 이펙트 입력을 확정한 뒤 워커를 시작한다.
HRESULT CLevel_Loading::Ready_Loader(CLIENT_RECOVERY_DIAGNOSTIC* pFailure)
{
	// 판단 1. 생성 실패의 구체적인 사유는 로비에 전달한다.
	const bool_t bPrepareEffects = CClickMoveEffect::Uses_LevelMarkers(m_eNextLevelID);
	uint64_t iCatalogRevision = 0u;

	if (bPrepareEffects)
	{
		m_iEffectLoadJobEpoch = CEffectPresentationService::Allocate_ProductPreparationEpoch();

		if (0u == m_iEffectLoadJobEpoch)
		{
			return Fail_LoadingEntry(
				pFailure,
				"loading.initialize.effect-epoch",
				"Effect preparation did not allocate a valid epoch.",
				E_FAIL);
		}

		iCatalogRevision = CEffectCatalog::Get_RuntimeRevision();

		if (0u == iCatalogRevision)
		{
			return Fail_LoadingEntry(
				pFailure,
				"loading.initialize.effect-catalog",
				CEffectCatalog::Get_Status(),
				E_FAIL);
		}
	}

	m_pLoader = CLoader::Create(m_pDevice, m_pContext, m_eNextLevelID, m_iEffectLoadJobEpoch, iCatalogRevision);

	if (!m_pLoader)
	{
		return Fail_LoadingEntry(pFailure, "loading.initialize.loader", "Could not start the level loader.", E_FAIL);
	}

	if (m_pCharacterSelectReturn)
	{
		m_pCharacterSelectReturn->Begin_EntryPreparation(this);
	}

	if (bPrepareEffects)
	{
		// 초기 요청을 먼저 보내고, 완료 확인이 필요한 준비는 다음 Update에서 진행한다.
		Advance_TargetEffectPreparation(false);
	}

	return S_OK;
}

// 세 실패 진입점이 메인 스레드에서 호출한다. 접속 종료 전에 최초 원인을 복사하고,
// 두 worker의 종료를 확인한 뒤에만 목적 레벨의 부분 자원을 회수한다.
void CLevel_Loading::Recover_FromFailure(HRESULT result, const char_t* source, const string& detail)
{
	if (m_isFailureReported)
	{
		return;
	}

	m_isFailureReported = true;
	CLevelTransitionService::Report_Recovery(
		LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_LOAD_FAILED,
		source,
		detail,
		result);

	if (m_pCharacterSelectReturn)
	{
		m_pCharacterSelectReturn->End_EntryPreparation(this, false);
		m_pCharacterSelectReturn = nullptr;
	}

	CCharacterSelectionState::Cancel_PendingCreation();
	Cancel_LobbyCommand("target level loading failed");
	CNetworkManager::Get().Close_ServerConnection();

	// 판단 1. 이펙트 로딩 세대가 발급되고 그 세대를 소유한 로더가 남아 있을 때만 실패한 준비 작업을 정리한다.
	if (m_iEffectLoadJobEpoch != 0u && m_pLoader)
	{
		CEffectPresentationService::Cancel_LoadingProductCuePreparation(
			m_pLoader->Get_EffectLoadJob(),
			m_iEffectLoadJobEpoch);
	}

	m_isEffectLoadJobStarted = false;
	m_iEffectLoadJobEpoch = 0u;
	m_pLoader.reset();

	if (FAILED(CGameInstance::Get().Clear_Resources(ETOUI(m_eNextLevelID))))
	{
		OutputDebugStringA("[Level_Loading] Failed to clear partial target resources.\n");
	}

	if (LEVEL::LOBBY == m_eNextLevelID)
	{
		if (m_pRecoveryView)
		{
			Show_LoadingRecovery();
		}

		return;
	}

	Retry_LobbyLoad();
}

void CLevel_Loading::Recover_FromEffectFailure()
{
	const auto job = m_pLoader->Get_EffectLoadJob();

	if (job)
	{
		const auto firstFailure = job->Get_FirstFailure();

		// 판단 1. 큐에 남은 첫 실패가 이번 세대에서 발생했는지 확인한다. 지난 로딩의 오류를 현재 레벨 실패의 원인으로 표시하지 않는다.
		if (firstFailure && firstFailure->iJobEpoch == m_iEffectLoadJobEpoch)
		{
			const HRESULT rootCode = static_cast<HRESULT>(firstFailure->iRootCode);
			string detail = firstFailure->strRootMessage;

			if (!firstFailure->strEffectAssetId.empty())
			{
				detail += " [asset=" + firstFailure->strEffectAssetId + "]";
			}

			Recover_FromFailure(FAILED(rootCode) ? rootCode : E_FAIL, "loading.effect-preparation", detail);
			return;
		}
	}

	Recover_FromFailure(E_FAIL, "loading.effect-preparation", m_strEffectPreparationStatus);
}

// INVALID_LOBBY_COMMAND_TOKEN 값이 m_iLobbyCommandToken와 같은 경우 이 단계에서 반환한다. 입력 pReason와 m_iLobbyCommandToken를 CLobbyCommandService::Cancel에 전달한다.
void CLevel_Loading::Cancel_LobbyCommand(const char_t* pReason)
{
	// 판단 1. m_iLobbyCommandToken 갱신에 필요한 m_iLobbyCommandToken의 조건을 먼저 확인한다. INVALID_LOBBY_COMMAND_TOKEN
	// == m_iLobbyCommandToken인 경우에는 이 호출을 끝낸다.
	if (INVALID_LOBBY_COMMAND_TOKEN == m_iLobbyCommandToken)
	{
		return;
	}

	CLobbyCommandService::Cancel(m_iLobbyCommandToken, pReason);
	m_iLobbyCommandToken = INVALID_LOBBY_COMMAND_TOKEN;
}

// CLevelTransitionService::Request_Load에 LEVEL::LOBBY, "loading.recovery"를 넘겨 요청을 제출한다.
void CLevel_Loading::Retry_LobbyLoad()
{
	if (!CLevelTransitionService::Request_Load(LEVEL::LOBBY, "loading.recovery"))
	{
		OutputDebugStringA("[Level_Loading] Failed to stage Lobby recovery.\n");
	}
}

HRESULT CLevel_Loading::Ready_Layer_Chrome()
{
	const filesystem::path layoutPath = CProjectDataRoot::Resolve(L"UI/Loading/LoadingLayout.json");

	ifstream stream(layoutPath);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!stream.is_open())
	{
		return S_OK;
	}

	const string text((istreambuf_iterator<char>(stream)), istreambuf_iterator<char>());

	DATA_JSON_VALUE root;
	string error;

	if (!CDataJson::Parse(text, root, error))
	{
		return S_OK;
	}

	// 판단 2. resolution의 JSON 태그를 검사한 뒤 Get_Object로 값을 읽는다.
	if (const auto* resolution = root.Find("resolution"); resolution && resolution->Is_Object())
	{
		const auto* width = resolution->Find("width");
		const auto* height = resolution->Find("height");

		// 판단 2-1. width의 JSON 태그를 검사한 뒤 Get_Number로 값을 읽는다.
		if (width && height && width->Is_Number() && height->Is_Number() && width->Get_Number() > 0 &&
			height->Get_Number() > 0)
		{
			m_vChromeResolution = {static_cast<float>(width->Get_Number()), static_cast<float>(height->Get_Number())};
		}
	}

	const DATA_JSON_VALUE* pSlots = root.Find("slots");

	if (nullptr == pSlots || !pSlots->Is_Array())
	{
		return S_OK;
	}

	// 스프라이트 생성 전 저장 공간을 잡아 배치된 복제본을 빠짐없이 추적한다.
	m_ChromeSprites.reserve(m_ChromeSprites.size() + pSlots->Get_Array().size());

	for (const DATA_JSON_VALUE& slot : pSlots->Get_Array())
	{
		const DATA_JSON_VALUE* pId = slot.Find("id");
		const DATA_JSON_VALUE* pRect = slot.Find("rect");
		const DATA_JSON_VALUE* pLayers = slot.Find("layers");

		if (nullptr == pId || !pId->Is_String() || nullptr == pRect || !pRect->Is_Object())
		{
			continue;
		}

		const DATA_JSON_VALUE* pX = pRect->Find("x");
		const DATA_JSON_VALUE* pY = pRect->Find("y");
		const DATA_JSON_VALUE* pW = pRect->Find("width");
		const DATA_JSON_VALUE* pH = pRect->Find("height");

		// 판단 3. pX의 멤버 Get_Number에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == pX || nullptr == pY || nullptr == pW || nullptr == pH)
		{
			continue;
		}

		const f32_t fX = static_cast<f32_t>(pX->Get_Number());
		const f32_t fY = static_cast<f32_t>(pY->Get_Number());
		const f32_t fWidth = static_cast<f32_t>(pW->Get_Number());
		const f32_t fHeight = static_cast<f32_t>(pH->Get_Number());

		const string& strId = pId->Get_String();

		string strTexturePath;
		bool_t bFlipX = false;

		if (nullptr != pLayers && pLayers->Is_Array() && !pLayers->Get_Array().empty())
		{
			const DATA_JSON_VALUE& layer = pLayers->Get_Array().front();
			const DATA_JSON_VALUE* pPath = layer.Find("path");

			if (nullptr != pPath && pPath->Is_String())
			{
				strTexturePath = pPath->Get_String();
			}

			// 같은 측면 그라데이션 이미지를 양쪽에 배치하므로 두 번째 이미지를 뒤집는다.
			const DATA_JSON_VALUE* pFlipX = layer.Find("flipX");

			if (nullptr != pFlipX && pFlipX->Is_Boolean())
			{
				bFlipX = pFlipX->Get_Boolean();
			}
		}

		// 발탄 전용 배경을 제외한 로딩 장식은 공통 JSON 배치를 사용한다.
		if ("Background" == strId && LEVEL::VALTAN_ARENA == m_eNextLevelID)
		{
			strTexturePath = "UI/Loading/Loading_Background_Valtan.png";
		}

		// 캐릭터 생성으로 들어갈 때에는 시작되는 운명의 성운 이미지를 표시한다.
		if ("Background" == strId && (LEVEL::CHARACTER_SELECT == m_eNextLevelID || m_pCharacterSelectReturn))
		{
			strTexturePath = "UI/Loading/Loading_Background_Prologue.png";
		}

		// 쿠크의 '한밤중의 서커스' 배경. 이름은 sys.commander.dungeon_name_koukusaton,
		// 안내 문구는 sys.hint.zone_commanderraid_011에 대응한다.
		if ("Background" == strId && LEVEL::KOUKUSAYDON_ARENA == m_eNextLevelID)
		{
			strTexturePath = "UI/Loading/Loading_Background_Kouku.png";
		}

		// 마하라카는 지역 57009의 섬 로딩 배경을 사용한다.
		if ("Background" == strId && LEVEL::MAHARAKA == m_eNextLevelID)
		{
			strTexturePath = "UI/Loading/Loading_Background_Maharaka.png";
		}

		// 콜로세움은 지역 30201의 로딩 배경을 사용한다.
		if ("Background" == strId && LEVEL::COLOSSEUM == m_eNextLevelID)
		{
			strTexturePath = "UI/Loading/Loading_Background_Colosseum.png";
		}

		// 판단 4. 마하라카를 떠날 때는 지역 30703이 참조하는 30700 그룹의 세 배경 중 하나를 선택한다.
		if ("Background" == strId && LEVEL::BERN == m_eNextLevelID &&
			LEVEL::MAHARAKA == CLevelTransitionService::Get_LastWorldTransferOrigin())
		{
			strTexturePath = "UI/Loading/Loading_Background_Sea_0.png";
		}

		// 판단 5. 레이어 이미지가 없는 슬롯은 HUD 도구가 배치한 위치 기준점으로 읽는다.
		if (strTexturePath.empty())
		{
			// 여러 줄용 원본 상자에서 상단 중앙 기준점을 구해 한 줄 안내 글자에 사용한다.
			const float2_t vTopCenter(fX + fWidth * 0.5f, fY);

			if ("TitleText" == strId)
			{
				m_vTitlePos = vTopCenter;
			}
			else if ("ScenarioLabel" == strId)
			{
				m_vScenarioPos = vTopCenter;
			}
			else if ("TipText" == strId)
			{
				m_vTipPos = vTopCenter;
			}
			else if ("ProgressMask" == strId)
			{
				// crashLoadingTarget의 왼쪽을 고정한 채 현재 진행 비율만큼의 폭을 표시한다.
				m_fProgressMaskLeft = fX;
				m_fProgressMaskWidth = fWidth;
			}

			continue;
		}

		// 문서의 좌상단과 너비·높이를 스프라이트가 사용하는 중심 좌표로 변환한다.
		const wstring_t widePath(strTexturePath.begin(), strTexturePath.end());

		CUI_Sprite::UI_SPRITE_DESC Desc{};
		Desc.fX = fX + fWidth * 0.5f;
		Desc.fY = fY + fHeight * 0.5f;
		Desc.fSizeX = fWidth;
		Desc.fSizeY = fHeight;
		Desc.strTextureTag = widePath;
		Desc.referenceResolution = m_vChromeResolution;

		shared_ptr<CGameObject> pObject;

		if (FAILED(
				CGameInstance::Get().Add_GameObject_to_Layer(
					ETOUI(LEVEL::STATIC),
					TEXT("Prototype_GameObject_UI_Sprite"),
					ETOUI(LEVEL::LOADING),
					TEXT("Layer_Chrome"),
					&Desc,
					&pObject)))
		{
			// 장식 텍스처 하나의 누락은 해당 장식에서 처리하고 나머지 로딩 화면은 준비한다.
			continue;
		}

		m_ChromeSprites.push_back(static_pointer_cast<CUI_Sprite>(pObject));

		if (bFlipX)
		{
			static_pointer_cast<CUI_Sprite>(pObject)->Set_FlipX(true);
		}

		if ("ProgressFill" == strId)
		{
			m_pProgressFill = static_pointer_cast<CUI_Sprite>(pObject);
			m_fProgressFillLeft = fX;
			m_fProgressFillWidth = fWidth;
			m_fProgressFillCenterY = Desc.fY;
			m_fProgressFillHeight = fHeight;
		}
		else if ("ProgressGlow" == strId)
		{
			m_pProgressGlow = static_pointer_cast<CUI_Sprite>(pObject);
			m_fProgressGlowCenterY = Desc.fY;
			m_fProgressGlowWidth = fWidth;
			m_fProgressGlowHeight = fHeight;
		}
	}

	return S_OK;
}

// pDevice, pContext를 기반 클래스 CLevel의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CLevel_Loading::CLevel_Loading(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CLevel{pDevice, pContext}
{
}

CLevel_Loading::~CLevel_Loading()
{
	if (m_pCharacterSelectReturn)
	{
		m_pCharacterSelectReturn->End_EntryPreparation(this, m_isActivationRequested);
	}

	if (m_isEffectLoadJobStarted && nullptr != m_pLoader)
	{
		CEffectPresentationService::Cancel_LoadingProductCuePreparation(
			m_pLoader->Get_EffectLoadJob(),
			m_iEffectLoadJobEpoch);
	}

	if (m_pRecoveryView)
	{
		m_pRecoveryView->Release_Sprites();
	}

	m_pColosseumLoading.reset();

	// 판단 1. m_ChromeSprites에는 개별 적용 대상이 들어 있다. Set_Visible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const auto& sprite : m_ChromeSprites)
	{
		// 레벨 교체로 레이어가 이미 제거됐을 수 있으므로 대기 중인 그리기도 먼저 숨긴다.
		sprite->Set_Visible(false);
		(void)CGameInstance::Get().Remove_GameObject_from_Layer(ETOUI(LEVEL::LOADING), TEXT("Layer_Chrome"), sprite);
	}
}

// Create가 전달한 목적지와 복귀 대상을 저장한 뒤 로딩 화면과 Loader를 순서대로 준비한다.
// 실패하면 해당 단계에서 반환하고, 부분 생성 자원은 이 Level의 소멸 경로가 정리한다.
// 직접 호출 · CLevel_Loading::Create
HRESULT CLevel_Loading::Initialize(
	LEVEL eNextLevelID,
	LOBBY_COMMAND_TOKEN lobbyCommandToken,
	CCharacterSelectWindowView* pCharacterSelectReturn,
	CLIENT_RECOVERY_DIAGNOSTIC* pFailure)
{
	// 판단 1. m_eNextLevelID 갱신은 Initialize 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (FAILED(__super::Initialize()))
	{
		return Fail_LoadingEntry(pFailure, "loading.initialize.base", "Base Level initialization failed.", E_FAIL);
	}

	// 판단 2. m_eNextLevelID 갱신에 필요한 lobbyCommandToken의 조건을 먼저 확인한다. INVALID_LOBBY_COMMAND_TOKEN !=
	// lobbyCommandToken && LEVEL::LOBBY != eNextLevelID인 경우에는 이 호출을 끝낸다.
	if (INVALID_LOBBY_COMMAND_TOKEN != lobbyCommandToken && LEVEL::LOBBY != eNextLevelID)
	{
		return Fail_LoadingEntry(
			pFailure,
			"loading.initialize.command",
			"A Lobby command token cannot target a non-Lobby Level.",
			E_INVALIDARG);
	}

	if (pCharacterSelectReturn && LEVEL::LOBBY != eNextLevelID)
	{
		return Fail_LoadingEntry(
			pFailure,
			"loading.initialize.character-select",
			"Roster return must target Lobby.",
			E_INVALIDARG);
	}

	m_eNextLevelID = eNextLevelID;
	m_iLobbyCommandToken = lobbyCommandToken;
	m_pCharacterSelectReturn = pCharacterSelectReturn;

	if (LEVEL::KOUKUSAYDON_ARENA == m_eNextLevelID)
	{
		m_iKoukuLoadStartedMs = GetTickCount64();
	}

	Initialize_LoadingText();

	if (FAILED(Ready_LoadingScreen()))
	{
		return Fail_LoadingEntry(
			pFailure,
			"loading.initialize.chrome",
			"Loading chrome initialization failed.",
			E_FAIL);
	}

	return Ready_Loader(pFailure);
}

void CLevel_Loading::Show_LoadingRecovery()
{
	// 실패를 한 번 받은 시점에 영역과 표시를 확정한다. 누락되거나 잘못된 슬롯에도 재시도할 기본 영역이 있다.
	constexpr RECOVERY_RECT DEFAULT_MESSAGE_RECT{310.f, 292.f, 660.f, 72.f};
	constexpr RECOVERY_RECT DEFAULT_RETRY_RECT{569.f, 388.f, 142.f, 48.f};

	m_RecoveryMessageRect = Read_RecoveryRect("LoadingRecovery_Message", DEFAULT_MESSAGE_RECT);
	m_RecoveryRetryRect = Read_RecoveryRect("LoadingRecovery_RetryButton", DEFAULT_RETRY_RECT);
	m_pRecoveryView->Set_SlotVisible("LoadingRecovery_Panel", true);
	m_pRecoveryView->Set_SlotVisible("LoadingRecovery_RetryButton", true);
}

CLevel_Loading::RECOVERY_RECT CLevel_Loading::Read_RecoveryRect(
	const char_t* slotId, const RECOVERY_RECT& fallback) const
{
	RECOVERY_RECT AuthoredRect{};

	// 판단 1. AuthoredRect.fX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pRecoveryView
			 ->Get_SlotRect(slotId, AuthoredRect.fX, AuthoredRect.fY, AuthoredRect.fWidth, AuthoredRect.fHeight) ||
		!std::isfinite(AuthoredRect.fX) || !std::isfinite(AuthoredRect.fY) || !std::isfinite(AuthoredRect.fWidth) ||
		!std::isfinite(AuthoredRect.fHeight) || AuthoredRect.fWidth <= 0.f || AuthoredRect.fHeight <= 0.f)
	{
		return fallback;
	}

	return AuthoredRect;
}

void CLevel_Loading::Update_RecoveryInput()
{
	const auto& rect = m_RecoveryRetryRect;
	const f32_t width = m_pRecoveryView->Get_ResolutionWidth();
	const f32_t height = m_pRecoveryView->Get_ResolutionHeight();
	auto& Router = CUIInputRouter::Get();

	const bool_t hovered = Router.Is_Hovered(rect.fX, rect.fY, rect.fWidth, rect.fHeight, width, height);

	m_pRecoveryView->Set_SlotTexture(
		"LoadingRecovery_RetryButton",
		hovered ? "UI/Lobby/create_character_button_hover.png" : "");

	if (!hovered)
	{
		return;
	}

	Router.Claim_Mouse_This_Frame();

	// 판단 1. 같은 눌림을 한 번 소비한다. 전환 서비스가 다음 레벨 교체 단계에서 요청을 가져간다.
	if (Router.Is_Clicked(rect.fX, rect.fY, rect.fWidth, rect.fHeight, width, height))
	{
		Retry_LobbyLoad();
	}
}

void CLevel_Loading::Render_LoadingRecoveryProduct()
{
	// 판단 1. 복구용 제품 로딩 화면의 기준 해상도를 실제 뷰포트에 맞춘 뒤 상태와 선택 안내를 지정된 영역 중앙에 그린다.
	if (!m_isFailureReported || !m_pRecoveryView)
	{
		return;
	}

	const f32_t fRefWidth = m_pRecoveryView->Get_ResolutionWidth();
	const f32_t fRefHeight = m_pRecoveryView->Get_ResolutionHeight();
	const float2_t vViewportSize = CGameInstance::Get().Get_ViewportSize();

	const f32_t fScaleX = fRefWidth > 0.f ? vViewportSize.x / fRefWidth : 1.f;
	const f32_t fScaleY = fRefHeight > 0.f ? vViewportSize.y / fRefHeight : 1.f;
	const float2_t viewportScale{fScaleX, fScaleY};

	CLoading::Draw_RecoveryText(
		m_RecoveryMessageRect,
		"Lobby resources could not be loaded. Partial resources were rolled back.",
		16.f,
		viewportScale);
	CLoading::Draw_RecoveryText(m_RecoveryRetryRect, "Retry Lobby", 18.f, viewportScale);
}

void CLevel_Loading::Ready_ColosseumMatchView()
{
	m_pColosseumLoading = std::make_unique<CColosseumLoadingView>(m_pDevice, m_pContext, ETOUI(LEVEL::LOADING));
}

// 현재 도구 창에 “Loading progress” 항목을 구성해 표시한다.
#ifdef _DEBUG
void CLevel_Loading::Render_LoadingProgressDiagnostics()
{
	const ImGuiViewport* viewport = ImGui::GetMainViewport();

	if (nullptr == viewport || nullptr == m_pLoader)
	{
		return;
	}

	const CLoader::PROGRESS_SNAPSHOT Progress = m_pLoader->Get_ProgressSnapshot();
	string loadingStatus = "Level resources: " + Progress.strStatus;

	if (0u != Progress.iTotal)
	{
		loadingStatus += " " + std::to_string(Progress.iCompleted) + "/" + std::to_string(Progress.iTotal);
	}

	loadingStatus += " (" + std::to_string(Progress.iElapsedMs) + " ms)";
	ImGui::SetNextWindowViewport(viewport->ID);
	ImGui::SetNextWindowPos(
		ImVec2(viewport->WorkPos.x + viewport->WorkSize.x * 0.5f, viewport->WorkPos.y + 16.f),
		ImGuiCond_Always,
		ImVec2(0.5f, 0.f));
	ImGui::SetNextWindowBgAlpha(0.82f);

	if (ImGui::Begin(
			"Loading progress",
			nullptr,
			ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
				ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing))
	{
		ImGui::TextUnformatted(loadingStatus.c_str());

		if ((LEVEL::CHARACTER_SELECT == m_eNextLevelID || LEVEL::BERN == m_eNextLevelID ||
			 LEVEL::VALTAN_ARENA == m_eNextLevelID || LEVEL::KOUKUSAYDON_ARENA == m_eNextLevelID) &&
			!m_strEffectPreparationStatus.empty())
		{
			const string EffectStatus = "Effects: " + m_strEffectPreparationStatus;
			ImGui::TextUnformatted(EffectStatus.c_str());

			const shared_ptr<CEffectLoadPreparationJob> Job = m_pLoader->Get_EffectLoadJob();

			// 판단 1. Job의 참조를 얻은 경우에만 멤버 Get_Progress에 접근한다.
			if (nullptr != Job)
			{
				const EFFECT_LOAD_PROGRESS_SNAPSHOT EffectProgress = Job->Get_Progress();

				if (!EffectProgress.strStatus.empty())
				{
					string WorkerStatus = "Effect worker: " + EffectProgress.strStatus;

					if (EffectProgress.bDeterminate)
					{
						WorkerStatus += " " + std::to_string(EffectProgress.iCompleted) + "/" +
										std::to_string(EffectProgress.iTotal);
					}

					if (!EffectProgress.strCurrentId.empty())
					{
						WorkerStatus += " - " + EffectProgress.strCurrentId;
					}

					ImGui::TextUnformatted(WorkerStatus.c_str());
				}
			}
		}
	}

	ImGui::End();
}
#endif

// 로딩 레벨을 단독 소유로 생성해 초기화한다. 실패하면 생성 중이던 레벨을 정리하고 nullptr를 반환한다.
// 직접 호출 위치 · CClientLevel_Manager::Enter_LoadingLevel(ClientLevel_Manager.cpp).
unique_ptr<CLevel_Loading> CLevel_Loading::Create(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	LEVEL eNextLevelID,
	LOBBY_COMMAND_TOKEN lobbyCommandToken,
	CCharacterSelectWindowView* pCharacterSelectReturn,
	CLIENT_RECOVERY_DIAGNOSTIC* pFailure)
{
	CScopedEngineMessages loadingMessages;

	if (pFailure)
	{
		*pFailure = {};
	}

	auto pInstance = unique_ptr<CLevel_Loading>(new CLevel_Loading(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize(eNextLevelID, lobbyCommandToken, pCharacterSelectReturn, pFailure)))
	{
		return nullptr;
	}

	return pInstance;
}
NS_END
