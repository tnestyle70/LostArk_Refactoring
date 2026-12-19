#include "Client_StdDefines.h"
#include <WinSock2.h>
#include "Loading_BossValtanAnimationBinding.h"
#include "ScenePresentation.h"
#include "ClientPresentationResources.h"
#include "ILevelFrameTools.h"
#include "KoukuSaydonPatternTestService.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "Level.h"
#include "ILevelScenePresentation.h"
#include "ILevelWorldPresentation.h"
#include "Valtan.h"
#include "ValtanPatternTestService.h"
#include "ValtanPatternFlowService.h"
#include "ValtanTuningCommandService.h"
#include "NetworkManager.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "Effect_Presentation.h"
#include "EffectV2_Runtime.h"

NS_BEGIN(Client)
void CScenePresentation::Update_RaidRequests()
{
	const auto& network = CNetworkManager::Get();

	const auto generation = network.Get_WorldInboundGeneration();

	// 다른 세션의 방송이나 캐릭터 선택 아레나의 소환도 같은 큐로 도착한다.
	auto& kouku = CKoukuSaydonPatternTestService::Get();

	// 판단 1. 새 패킷이 없어도 이전 요청이 아직 처리 중일 수 있다. 쿠크 테스트 서비스는 수신 큐와 매 프레임의 진행 필요 여부를 모두 확인한다.
	if (network.Has_KoukuTestEvents() || kouku.Needs_FrameUpdate())
	{
		kouku.Update();
	}

	// 판단 2. 레이드 표현을 지원하는 현재 레벨만 입장이 승인된 연출을 진행한다.
	if (auto* arena = dynamic_cast<ILevelRaidPresentation*>(CGameInstance::Get().Get_CurrentLevel()))
	{
		arena->Update_AdmittedPresentation();
	}

	auto& valtan = CValtanPatternTestService::Get();

	// 판단 3. 발탄 테스트는 연결 상태와 수신 세대까지 비교한다. 연결 교체 후 이전 테스트를 현재 세션의 요청으로 계속 처리하지 않도록 서비스에 현재 세대를 넘긴다.
	if (network.Has_ValtanPatternTestEvents() || valtan.Needs_FrameUpdate(network.Is_Connected(), generation))
	{
		valtan.Update();
	}

	auto& flow = CValtanPatternFlowService::Get();

	if (network.Has_ValtanFlowEvents() || flow.Needs_FrameUpdate(generation))
	{
		flow.Update();
	}

	auto& tuning = CValtanTuningCommandService::Get();

	if (tuning.Needs_FrameUpdate())
	{
		tuning.Update();
	}
}

void CScenePresentation::Update_World(
	const f32_t fTimeDelta,
	const ComPtr<ID3D11Device>& device,
	const ComPtr<ID3D11DeviceContext>& context,
	CClientPresentationResources& resources,
	ILevelSceneTools& tools)
{
	auto* raid = dynamic_cast<ILevelRaidPresentation*>(CGameInstance::Get().Get_CurrentLevel());

	if (raid)
	{
		raid->Update_GateSceneProfile(resources.Profiles, resources.ProfileStatus);
	}

	// 판단 1. 아레나 밖에서는 도구의 대기 요청을 처리한다. 아레나 안에서는 reset을 먼저 소비한다.
	if (!raid)
	{
		tools.Update_KoukuGatePlayback();
	}
	else
	{
		raid->Consume_PlaybackReset(tools);
	}

	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "MainApp.Presentation.Prepare");
		vector<BOSS_STAGE_ENVIRONMENT_SAMPLE> valtanEnvironmentSamples;

		// 수련장·캐릭터 선택·도구 미리보기에도 발탄이 생길 수 있으므로 실제 등록된 배우를 기준으로 한다.
		if (CValtan::Has_StageEnvironmentOwners())
		{
			CValtan::Collect_StageEnvironmentSamples(valtanEnvironmentSamples);
		}

		const auto* level = dynamic_cast<const ILevelScenePresentation*>(CGameInstance::Get().Get_CurrentLevel());

		if (raid)
		{
			raid->Update_ScenePresentation(fTimeDelta, device, context, resources, tools);
		}
		else if (
			resources.Find_RaidPlayer() && (!level || !level->Keeps_RaidPlayer()) && valtanEnvironmentSamples.empty())
		{
			tools.Set_EffectAuthoringPlayer(nullptr);
			tools.Stop_ActiveCompositionPreview();
			resources.Release_RaidPlayer();
		}

		if (!valtanEnvironmentSamples.empty())
		{
			resources.Ensure_RaidPlayer(device, context);
		}

		if (resources.Find_RaidPlayer())
		{
			resources.Find_RaidPlayer()->Set_LightResources(&resources.Lights);

			// 판단 2. 마지막 배우가 사라진 프레임에는 빈 목록을 전달해 기존 조명·환경을 해제한다.
			if (!valtanEnvironmentSamples.empty() || resources.Find_RaidPlayer()->Has_BossStageEnvironments())
			{
				resources.Find_RaidPlayer()->Update_BossStageEnvironments(valtanEnvironmentSamples);
			}
		}

		tools.Update_RenderingPreview();

		if (ETOUI(LEVEL::LOADING) != CGameInstance::Get().Get_CurrentLevelID())
		{
			CEffectPresentationService::Advance_ProductCuePreparation(device, context);
		}

		CEffectPresentationService::Commit_PendingSpawns();
		CEffectPresentationService::Prepare_FrameCamera(fTimeDelta);
		CEffectPresentationService::Synchronize_FollowAnchors();
	}
	CEffectPresentationService::Update(fTimeDelta);
	// 제품 전투 오브젝트와 Effect 도구가 같은 free-group 시계를 사용한다.
	// Engine 객체 tick 뒤 MainApp이 한 번만 진행시켜 양쪽에서 시간이 중복 누적되지 않게 한다.
	{
		// Engine::CProfilerScope cpuPhaseScope(CGameInstance::Get().Get_Profiler(), "Effect.ProductGroups.Update");
		CEffectV2Runtime::Advance_ProductGroups(fTimeDelta, device, context);
	}
}

void CScenePresentation::Submit_World(const CRenderingProfileService& profiles)
{
	CEffectPresentationService::Submit_VisibleLevelPresentations();

	// 이번 프레임 Composition의 WORLD/Seek/Stop을 반영한 뒤 맵 조명의 소유자를 선택한다.
	auto* level = CGameInstance::Get().Get_CurrentLevel();

	if (auto* presentation = dynamic_cast<ILevelWorldPresentation*>(level))
	{
		presentation->Submit_WorldPresentation(profiles.Get_ActiveProfileId());
	}
}
NS_END
