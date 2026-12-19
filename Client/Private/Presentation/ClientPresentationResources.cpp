#include <WinSock2.h>
#include "ClientPresentationResources.h"
#include "ClientUIManager.h"
#include "GameInstance.h"
#include "KoukuRaidPlaybackSession.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "Level_CharacterSelect.h"
#include "Level_KoukuSaydonArena.h"
#include "Level_Lobby.h"
#include "LevelTransitionService.h"
#include "Model.h"
#include "NetworkManager.h"
#include "RuntimeAssetRoot.h"
#include "ScenePresentation.h"
#include "UIInputRouter.h"

NS_BEGIN(Client)

const char* CLIENT_FRAME_SAMPLE::Get_PhaseName() const
{
	// 판단 1. phase의 각 값에 대응하는 문자열을 여기서 선택한다. CLIENT_PHASE::UNAVAILABLE에는 "No active level"이 대응한다.
	switch (phase)
	{
	case CLIENT_PHASE::UNAVAILABLE:
		return "No active level";
	case CLIENT_PHASE::LOADING:
		return "Loading";
	case CLIENT_PHASE::LOBBY_TITLE:
		return "Lobby title";
	case CLIENT_PHASE::LOBBY_ROSTER:
		return "Lobby character slots";
	case CLIENT_PHASE::SERVER_START:
		return "Waiting for local server";
	case CLIENT_PHASE::ENTRY_APPROVAL:
		return "Waiting for world approval";
	case CLIENT_PHASE::CLASS_BROWSE:
		return "Class selection";
	case CLIENT_PHASE::CLASS_TRIAL:
		return "Character trial";
	case CLIENT_PHASE::CLASS_SHOWCASE:
		return "Class showcase";
	case CLIENT_PHASE::CLASS_CREATION:
		return "Character creation";
	case CLIENT_PHASE::CINEMATIC:
		return "Cinematic";
	case CLIENT_PHASE::WORLD:
		return "World gameplay";
	}

	return "Unknown";
}

CClientPresentationResources::CClientPresentationResources() = default;

CClientPresentationResources::~CClientPresentationResources() = default;

// 최종 카메라를 먼저 확정해야 HUD와 F1이 같은 프레임의 장면을 읽는다.
void CClientPresentationResources::Update_Presentation(f32_t dt)
{
	auto& ui = CClientUIManager::Get();
	CScenePresentation::Get().Update_CameraEnvironment(dt, Profiles, ui.Is_CharacterSelectionOpen());
	ui.Update_HUDProjection(dt);
	m_Frame.previous = m_Frame.current;
	m_Frame.current = Build_FrameSample();
}

CKoukuSaydonPresentationPlayer& CClientPresentationResources::Ensure_RaidPlayer(
	const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context)
{
	// 판단 1. 최초 요청에서만 재생기를 만든다. 도구와 HUD는 앱이 보관한 재생기를 차용한다.
	if (!m_RaidPlayer)
	{
		m_RaidPlayer = std::make_unique<CKoukuSaydonPresentationPlayer>(device, context, Profiles);
	}

	return *m_RaidPlayer;
}

void CClientPresentationResources::Release_RaidPlayer()
{
	if (m_RaidPlayer)
	{
		m_RaidPlayer->Reset();
	}

	m_RaidPlayer.reset();
}

CLIENT_FRAME_SAMPLE CClientPresentationResources::Build_FrameSample() const
{
	CLIENT_FRAME_SAMPLE frame;
	auto& game = CGameInstance::Get();

	auto& network = CNetworkManager::Get();
	frame.level = static_cast<LEVEL>(game.Get_CurrentLevelID());
	frame.worldGeneration = network.Get_WorldInboundGeneration();
	frame.connected = network.Is_Connected();
	frame.transitionPending = CLevelTransitionService::Is_Pending();

	const auto& input = CUIInputRouter::Get();
	frame.pointerClaimed = input.Is_MouseClaimedThisFrame();
	frame.textInputActive = input.Is_TextInputActive();

	// 판단 1. 같은 프레임 시간도 로딩 중인지, 입장 대기 중인지에 따라 의미가 다르다. 측정값에 현재 레벨과 해당 레벨의 세부 상태를 함께 남긴다.
	if (frame.level == LEVEL::LOADING)
	{
		frame.phase = CLIENT_PHASE::LOADING;
	}
	else if (const auto* lobby = dynamic_cast<const CLevel_Lobby*>(game.Get_CurrentLevel()))
	{
		switch (lobby->Get_EntryState())
		{
		case CLevel_Lobby::ENTRY_STATE::WAITING_FOR_LOCAL_SERVER:
			frame.phase = CLIENT_PHASE::SERVER_START;
			break;
		case CLevel_Lobby::ENTRY_STATE::WAITING_FOR_APPROVAL:
			frame.phase = CLIENT_PHASE::ENTRY_APPROVAL;
			break;
		case CLevel_Lobby::ENTRY_STATE::IDLE:
			frame.phase = CClientUIManager::Get().Is_CharacterSelectionOpen() ? CLIENT_PHASE::LOBBY_ROSTER
																			  : CLIENT_PHASE::LOBBY_TITLE;
			break;
		}
	}
	else if (const auto* selection = dynamic_cast<const CLevel_CharacterSelect*>(game.Get_CurrentLevel()))
	{
		if (selection->Is_ClassCinematicActive())
		{
			frame.phase = CLIENT_PHASE::CINEMATIC;
		}
		else if (selection->Is_CustomizingOpen())
		{
			frame.phase = CLIENT_PHASE::CLASS_CREATION;
		}
		else if (selection->Is_ClassShowcaseOpen())
		{
			frame.phase = CLIENT_PHASE::CLASS_SHOWCASE;
		}
		else if (selection->Is_ProductPresentationOpen())
		{
			frame.phase = CLIENT_PHASE::CLASS_BROWSE;
		}
		else
		{
			frame.phase = CLIENT_PHASE::CLASS_TRIAL;
		}
	}
	else if (game.Get_CurrentLevel())
	{
		frame.phase = CUIInputRouter::Get().Is_CinematicSuppressed() ? CLIENT_PHASE::CINEMATIC : CLIENT_PHASE::WORLD;
	}

	if (frame.level == LEVEL::KOUKUSAYDON_ARENA)
	{
		if (const auto* arena = CLevel_KoukuSaydonArena::Get_Active())
		{
			frame.koukuRaidPhase = CKoukuRaidPlaybackSession::Get_PhaseName(arena->Get_KoukuRaidState().ePhase);
		}
	}

	return frame;
}

HRESULT CClientPresentationResources::Initialize()
{
	string renderingProfileStatus;

	if (!Profiles.Load_Runtime(renderingProfileStatus))
	{
		OutputDebugStringA(
			("[MainApp] Rendering profile initialization failed: " + renderingProfileStatus + "\n").c_str());
#ifdef _DEBUG
		MessageBoxA(g_hWnd, renderingProfileStatus.c_str(), "Rendering Profile Load Failed", MB_OK | MB_ICONERROR);
#endif
		return E_FAIL;
	}

	// 판단 1. Loader가 모델을 준비하기 전에 검증된 설치 LOD 위치를 한 번 전달한다.
	// 패키지 부재/손상은 기존 로컬 캐시·생성 경로로 격리하며 원본 모델 로드를 막지 않는다.
	if (FAILED(CModel::Set_StaticMeshLodPackageRoot(CRuntimeAssetRoot::Resolve(L"Map/Derived/Bern/StaticLod"))))
	{
		OutputDebugStringA("[MainApp] Static LOD package root was rejected; preserving the existing cache path.\n");
	}

	// 선택적 조명 inventory는 실패를 기록하고 계속한다. 필수 profile 로드와 같은 실패 정책으로 묶지 않는다.
	string lightStatus;

	if (!Lights.Load_Runtime(lightStatus))
	{
		OutputDebugStringA(("[MainApp] Light resources unavailable: " + lightStatus + "\n").c_str());
	}

	if (!Lights.Refresh_RuntimeMapResources("LV_LUT_MIDNIGHTC_ED", lightStatus))
	{
		OutputDebugStringA(("[MainApp] Map light resources unavailable: " + lightStatus + "\n").c_str());
	}

	return S_OK;
}

NS_END
