// NetworkManager와 D3D 헤더를 함께 사용하므로 Windows.h보다 먼저 Winsock 2 선언을 읽는다.
#include <WinSock2.h>
#include "ClientLevel_Manager.h"
#include "ILevelFrameTools.h"
#include "ClientUIManager.h"
#include "KoukuSaydonPatternTestService.h"
#include "GameInstance.h"
#include "LevelRegistry.h"
#include "LevelTransitionService.h"
#include "Level_Loading.h"
#include "CharacterSelectionState.h"
#include "Loading_Character.h"
#include "NetworkManager.h"
#include "Presentation_Manager.h"
#include "Effect_Presentation.h"
#include "Profiler.h"

NS_BEGIN(Client)

CClientLevel_Manager::CClientLevel_Manager(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context)
	: m_pDevice(device), m_pContext(context)
{
}

void CClientLevel_Manager::Update_LevelTransition(ILevelFrameTools& tools)
{
	// AI 응답은 이전 방에 속할 수 있으므로 Level 교체 전에 회수한다.
	tools.Update_AI();
	CLevelTransitionService::Pump_ReturnToCharacterSelect();
	Apply_LevelRequest(tools);
}

// 제품의 목적지 로딩을 시작하는 경계다. Loading을 만들고 프로필을 적용한 뒤 GameInstance의 Level_Manager로 소유권을 넘긴다.
// 교체 실패 시 프로필 복원을 시도하며 목적지 Level의 실제 생성은 이후 ACTIVATE 요청에서 처리한다.
HRESULT CClientLevel_Manager::Enter_LoadingLevel(
	const LEVEL eTargetLevel, const LOBBY_COMMAND_TOKEN lobbyCommandToken, CLIENT_RECOVERY_DIAGNOSTIC* pFailure)
{
	if (pFailure)
	{
		*pFailure = {};
	}

	// STATIC 재련 UI와 반복 소리는 Loading 전환을 시작할 때 정리한다.
	// 이후 검사에서 실패해도 이미 수행한 숨김·소리 정지를 되돌리지는 않는다.
	CClientUIManager::Get().Close_UpgradeForLoading();
	CGameInstance::Get().Stop_LoopingSound();

	const CLIENT_LEVEL_DESCRIPTOR* pTarget = CLevelRegistry::Find(eTargetLevel);

	if (nullptr == pTarget || nullptr == pTarget->pRenderingProfileId ||
		!m_Presentation.Profiles.Has_Profile(pTarget->pRenderingProfileId) ||
		!m_Presentation.Profiles.Has_Profile(CRenderingProfileService::LOADING_PROFILE_ID))
	{
		return Fail_LoadingEntry(
			pFailure,
			"main-app.start-level-profile",
			"Target or Loading rendering profile is not registered.",
			E_INVALIDARG,
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_ACTIVATION_PROFILE_MISSING);
	}

	unique_ptr<CLevel_Loading> loading = CLevel_Loading::Create(
		m_pDevice,
		m_pContext,
		eTargetLevel,
		lobbyCommandToken,
		CClientUIManager::Get().Find_LobbyReturnStage(eTargetLevel),
		pFailure);

	if (nullptr == loading)
	{
		return E_FAIL;
	}

	// Loading profile만 먼저 활성화한다. Level 교체 실패에 대비해 이전 profile identity를 보관한다.
	const string previousProfileId = m_Presentation.Profiles.Get_ActiveProfileId();
	string status;

	if (!m_Presentation.Profiles.Activate_Profile(CRenderingProfileService::LOADING_PROFILE_ID, status))
	{
		return Fail_LoadingEntry(
			pFailure,
			"main-app.loading-profile-activation",
			status,
			E_FAIL,
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_ACTIVATION_PROFILE_FAILED);
	}

	CPresentation_Manager::Get().Clear_Frame();

	const HRESULT hChange = CGameInstance::Get().Change_Level(ETOUI(LEVEL::LOADING), move(loading));

	// 판단 1. 입력 FAILED(hChange)에 대응하는 반환값은 hChange이다. 이 조건을 통과하지 않은 입력에는 S_OK를 사용한다.
	if (FAILED(hChange))
	{
		Fail_LoadingEntry(pFailure, "main-app.loading-change-level", "Change_Level(LOADING) failed.", hChange);

		if (!previousProfileId.empty())
		{
			string rollbackStatus;

			if (!m_Presentation.Profiles.Activate_Profile(previousProfileId, rollbackStatus))
			{
				OutputDebugStringA(("[MainApp] Loading profile rollback failed: " + rollbackStatus + "\n").c_str());
			}
		}

		return hChange;
	}

	return S_OK;
}

// UI·Level·Loader가 예약한 LOAD/ACTIVATE를 Update_LevelTransition에서 소비한다. 갱신 중인 Level의 수명이 그 호출 안에서 끝나는 일을 막는다.
// LOAD 실패는 pending 정리·연결 종료 후 현 Level을 유지한다. ACTIVATE 실패는 대상 자원 정리와 필요 시 프로필 복원 후 Lobby 복구를 예약한다.
void CClientLevel_Manager::Apply_LevelRequest(ILevelFrameTools& tools)
{
	// 판단 1. 모델 decode는 협력 취소 경계에서 끝난다. 준비 작업이 종료될 때까지 요청을 큐에 남기고 현재 장면을 갱신한다.
	// 취소 완료를 확인한 뒤에만 전환 요청을 소비한다.
	if (CLevelTransitionService::Is_Pending())
	{
		// Engine::CProfilerScope drainScope(CGameInstance::Get().Get_Profiler(), "CharacterAssets.LevelTransition.Drain");
		CLoading_Character::Cancel_AllAsyncPreparations();

		if (CLoading_Character::Has_ActivePreparations())
		{
			return;
		}
	}

	LEVEL_TRANSITION_REQUEST request{};

	if (!CLevelTransitionService::Try_Consume(request))
	{
		return;
	}

	// 두 구성의 Character 세션과 Effect 도구가 차용한 preview를 Level 교체 전에 해제한다.
	tools.Prepare_LevelTransition();

	const uint32_t iPreviousLevel = CGameInstance::Get().Get_CurrentLevelID();

	if (LEVEL_TRANSITION_PHASE::LOAD == request.ePhase)
	{
		// 캐릭터 선택·연결 종료 등으로 월드에서 로비로 복귀할 때 현재 캐릭터 보유 상태를 capture한다.
		if (LEVEL::LOBBY == request.eTargetLevel &&
			(iPreviousLevel == ETOUI(LEVEL::BERN) || iPreviousLevel == ETOUI(LEVEL::VALTAN_ARENA) ||
			 iPreviousLevel == ETOUI(LEVEL::KOUKUSAYDON_ARENA) || iPreviousLevel == ETOUI(LEVEL::MAHARAKA) ||
			 iPreviousLevel == ETOUI(LEVEL::COLOSSEUM)))
		{
			CCharacterSelectionState::Capture_ActiveWorldState();
		}

		CLIENT_RECOVERY_DIAGNOSTIC failure;
		const HRESULT result = Enter_LoadingLevel(request.eTargetLevel, request.iLobbyCommandToken, &failure);

		if (FAILED(result))
		{
			CCharacterSelectionState::Cancel_PendingCreation();

			if (INVALID_LOBBY_COMMAND_TOKEN != request.iLobbyCommandToken)
			{
				CLobbyCommandService::Cancel(request.iLobbyCommandToken, "target level loading could not start");
			}

			CLevelTransitionService::Report_Recovery(
				failure.eReason,
				failure.strSource,
				failure.strDetail,
				failure.hResult);
			// Server 입장 승인으로 확보한 연결을 닫아 다음 로비 시도가 새 연결 진단 세대로 시작하게 한다.
			// Loading 전환에 실패한 기존 바인딩을 재사용하지 않는다.
			// 실제 연결 종료·룸 회수는 기존 Network/Server 경계가 처리한다.
			CNetworkManager::Get().Close_ServerConnection();
		}
		else
		{
			CEffectPresentationService::Clear_Level(iPreviousLevel);
		}

		return;
	}

	const CLIENT_LEVEL_DESCRIPTOR* pTarget = CLevelRegistry::Find(request.eTargetLevel);
	const bool_t hasTargetProfile = nullptr != pTarget && nullptr != pTarget->pRenderingProfileId &&
									m_Presentation.Profiles.Has_Profile(pTarget->pRenderingProfileId);

	if (!hasTargetProfile)
	{
		OutputDebugStringA("[MainApp] Activation target has no registered rendering profile.\n");
	}

	unique_ptr<CLevel> nextLevel =
		hasTargetProfile ? CLevelRegistry::Create_Level(request.eTargetLevel, m_pDevice, m_pContext) : nullptr;
	const bool_t levelCreated = nullptr != nextLevel;

	if (hasTargetProfile && nullptr == nextLevel)
	{
		OutputDebugStringA("[MainApp] Create_Level returned null (target Level::Initialize failed).\n");
	}

	const string previousProfileId = m_Presentation.Profiles.Get_ActiveProfileId();
	const string previousLevelQualityId = m_Presentation.Profiles.Get_LevelQualityProfileId();
	string profileStatus;
	const bool_t profileActivated =
		nullptr != nextLevel &&
		m_Presentation.Profiles.Activate_LevelProfile(pTarget->pRenderingProfileId, profileStatus);

	if (nullptr != nextLevel && !profileActivated)
	{
		OutputDebugStringA(("[MainApp] Target rendering profile activation failed: " + profileStatus + "\n").c_str());
	}

	if (profileActivated)
	{
		tools.Release_PreviousLevelBindings();
		CPresentation_Manager::Get().Clear_Frame();
	}

	// 대상 생성과 profile 활성화가 모두 성공해야 Change_Level로 소유권을 넘긴다. identity 생성 확정은 실제 Bern 교체 성공 뒤다.
	const bool_t levelChanged =
		profileActivated && SUCCEEDED(CGameInstance::Get().Change_Level(ETOUI(request.eTargetLevel), move(nextLevel)));

	if (levelChanged)
	{
		tools.Sync_ActiveLevel();
		CKoukuSaydonPatternTestService::Get().Reset(
			"Level changed; no KoukuSaydon Server pattern is Live in this Client session.");
		CEffectPresentationService::Clear_Level(iPreviousLevel);

		if (LEVEL::BERN == request.eTargetLevel && CCharacterSelectionState::Has_PendingCreation() &&
			!CCharacterSelectionState::Commit_PendingCreation())
		{
			OutputDebugStringA("[MainApp] Bern identity commit invariant failed.\n");
			CNetworkManager::Get().Close_ServerConnection();
			CLevelTransitionService::Report_Recovery(
				LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_IDENTITY_COMMIT_FAILED,
				"main-app.identity-commit",
				"Bern pending identity commit invariant failed.",
				E_FAIL);

			if (!CLevelTransitionService::Request_Load(LEVEL::LOBBY, "main-app.identity-commit-failure"))
			{
				OutputDebugStringA("[MainApp] Failed to stage Lobby after identity commit failure.\n");
			}

			return;
		}

		return;
	}

	// 판단 2. 메모리 교체 전 실패한 profile 변경은 기존 품질·장면 ID로 복원을 시도한다. 복원 실패를 원래 실패의 성공으로 처리하지 않는다.
	if (profileActivated && !previousProfileId.empty())
	{
		string rollbackStatus;
		const string& rollbackQualityId = previousLevelQualityId.empty() ? previousProfileId : previousLevelQualityId;

		if (!m_Presentation.Profiles.Activate_LevelProfile(rollbackQualityId, rollbackStatus) ||
			(previousProfileId != rollbackQualityId &&
			 !m_Presentation.Profiles.Activate_Profile(previousProfileId, rollbackStatus)))
		{
			OutputDebugStringA(
				("[MainApp] Rendering profile rollback failed after level activation failure: " + rollbackStatus + "\n")
					.c_str());
		}
	}

	CCharacterSelectionState::Cancel_PendingCreation();

	if (INVALID_LOBBY_COMMAND_TOKEN != request.iLobbyCommandToken)
	{
		CLobbyCommandService::Cancel(request.iLobbyCommandToken, "target level activation failed");
	}

	// 활성화 실패의 대상 자원만 정리하고 최초 실패 단계에 맞는 복구 진단을 남긴다.
	CGameInstance::Get().Clear_Resources(ETOUI(request.eTargetLevel));

	if (!hasTargetProfile)
	{
		CLevelTransitionService::Report_Recovery(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_ACTIVATION_PROFILE_MISSING,
			"main-app.target-profile-missing",
			request.strSource,
			E_FAIL);
	}
	else if (!levelCreated)
	{
		CLevelTransitionService::Report_Recovery(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_ACTIVATION_LEVEL_CREATE_FAILED,
			"main-app.target-level-create",
			request.strSource,
			E_FAIL);
	}
	else if (!profileActivated)
	{
		CLevelTransitionService::Report_Recovery(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_ACTIVATION_PROFILE_FAILED,
			"main-app.target-profile-activation",
			profileStatus,
			E_FAIL);
	}
	else
	{
		CLevelTransitionService::Report_Recovery(
			LostArk::Shared::SESSION_DIAGNOSTIC_REASON::CLIENT_ACTIVATION_CHANGE_LEVEL_FAILED,
			"main-app.target-change-level",
			request.strSource,
			E_FAIL);
	}

	CNetworkManager::Get().Close_ServerConnection();

	if (!CLevelTransitionService::Request_Load(LEVEL::LOBBY, "main-app.activation-failure"))
	{
		OutputDebugStringA("[MainApp] Failed to stage Lobby recovery after activation failure.\n");
	}
}

NS_END
