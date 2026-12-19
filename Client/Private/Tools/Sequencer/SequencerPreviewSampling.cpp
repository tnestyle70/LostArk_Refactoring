#include "DevTool_Manager.h"
#include "Client_StdDefines.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "ClientPresentationResources.h"
#include "KoukuRaidPlaybackSession.h"
#include "ActionWorkbenchSessions.h"
#include "AnimationTargetService.h"
#include "Animation_Tool.h"
#include "Character.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "ValtanActionWorkbench.h"
#include "Valtan.h"
#include "CameraTool.h"
#include "Level_ValtanArena.h"
#include "Level_KoukuSaydonArena.h"
#include "SequencerTool.h"
#include "SequencerAnimationBrowser.h"

NS_BEGIN(Client)

// 이번 프레임에 어느 편집기의 몇 ms를 월드와 화면에 반영할까? Update_SequencerPreview가 패턴과 독립 Sequence의
// 재생·정지·탐색 요청을 처리한 뒤 한 번 호출한다. 재생 중에는 새 입력이 없어도 시계를 읽어야 한다.
// compositionRoutes는 호출자의 패턴·Sequence 경로 배열을 빌린 span이다. 문서는 CKoukuCompositionWorkbench, 설치 clip 탐색기는 CActionWorkbenchSessions가 소유한다.
// 아직 열지 않은 문서나 이 경로에 연결되지 않은 탐색기은 nullptr다. 활성 아레나와 레이드 재생기 포인터도 호출 중에만 빌린다.
// routeStatus는 이번 프레임에 요청을 처리한 재생 소유자와 진단 문구다. 둘 다 이 호출을 넘겨 보관하지 않는다.
// 반환값은 없다. 유효한 재생 시각으로 아레나와 연출을 샘플하고, Update_SequencerPreviewDisplay에 시각·상태·완료 ID를 건넨다.
void CDevTool_Manager::Sample_SequencerPreview(
	span<const SEQUENCER_PREVIEW_ROUTE> compositionRoutes, const SEQUENCER_PREVIEW_STATUS& routeStatus)
{
	// 모델 참조를 시작하면 이펙트 시퀀서가 월드와 배우의 시각을 직접 제출한다.
	// 이전 패턴의 도착 큐·선택 상태만 반환하고 참조 세대의 완료 사건이나 시계는 소비하지 않는다.
	auto* player = m_Presentation.Find_RaidPlayer();

	if (player && player->Preview_IsModelReference() && m_AuthoringPreview.Get_Owner() != DEBUG_TOOL::NONE)
	{
		Stop_CompositionPreview(m_AuthoringPreview.Get_Owner());
	}

	if (CAuthoringPreviewSession::Can_ControlSequencerPreviewClock(player))
	{
		KOUKU_PREVIEW_STATE finalPreview;
		string worldAnchorWaitingStatus;
		string completedPreviewId;
		bool previewFailed = false;

		// 판단 1. 실패·완료는 한 번 소비하는 사건이다. 진행 중이면 시계를 소유한 레이드 재생기, 그 밖에는 Animation 상태를 읽는다.
		if (m_Presentation.Find_RaidPlayer())
		{
			string failedPatternId, failureStatus;

			if (m_Presentation.Find_RaidPlayer()->Consume_FailedPreview(failedPatternId, failureStatus))
			{
				previewFailed = Reject_SequencePreview(
					compositionRoutes,
					finalPreview,
					completedPreviewId,
					failedPatternId,
					failureStatus);
			}
			else
			{
				(void)m_Presentation.Find_RaidPlayer()->Consume_CompletedPreview(completedPreviewId);
			}
		}

		const bool ownedClock =
			m_Presentation.Find_RaidPlayer() && m_Presentation.Find_RaidPlayer()->Preview_OwnsClock();

		if (previewFailed)
		{ /* 실패 처리에서 이미 finalPreview에 종료 오류를 기록했다. */
		}
		else if (!completedPreviewId.empty())
		{
			finalPreview.strPatternId = completedPreviewId;
			finalPreview.iClockMs = finalPreview.iDurationMs = m_Presentation.Find_RaidPlayer()->Preview_DurationMs();
			finalPreview.strStatus = "Sequence preview completed.";
		}
		else if (ownedClock)
		{
			finalPreview.strPatternId = m_Presentation.Find_RaidPlayer()->Preview_PatternId();
			finalPreview.bPlaying = m_Presentation.Find_RaidPlayer()->Preview_Playing();
			finalPreview.bPaused = m_Presentation.Find_RaidPlayer()->Preview_Paused();
			finalPreview.iClockMs = m_Presentation.Find_RaidPlayer()->Preview_ClockMs();
			finalPreview.iDurationMs = m_Presentation.Find_RaidPlayer()->Preview_DurationMs();
			finalPreview.strStatus = m_Presentation.Find_RaidPlayer()->Status();
		}
		else if (m_ToolWorkspace.Find_Animation())
		{
			const auto sampled = m_ToolWorkspace.Find_Animation()->Get_KoukuCompositionPreviewState();
			finalPreview.strPatternId = sampled.strPatternId;
			finalPreview.bPlaying = sampled.bPlaying;
			finalPreview.bPaused = sampled.bPaused;
			finalPreview.iClockMs = sampled.iClockMs;
			finalPreview.iDurationMs = sampled.iDurationMs;
			finalPreview.strStatus = sampled.strStatus;
		}

		if (!previewFailed && finalPreview.bPlaying && m_Presentation.Find_RaidPlayer() &&
			!m_Presentation.Find_RaidPlayer()->Preview_IsBundle())
		{
			uint32_t effectiveMs = finalPreview.iClockMs;

			if (!m_Presentation.Find_RaidPlayer()->Resolve_PreviewCaptureClock(finalPreview.iClockMs, effectiveMs))
			{
				const string captureError = m_Presentation.Find_RaidPlayer()->Status();
				previewFailed = Reject_SequencePreview(
					compositionRoutes,
					finalPreview,
					completedPreviewId,
					finalPreview.strPatternId,
					captureError);
			}
			else
			{
				// 사용자가 요청한 cursor를 표시하기 전에 WORLD·애니메이션·카메라가 같은 capture 경계를 샘플해야 한다.
				// 필요하면 animation 시계도 해당 effectiveMs로 맞춘다.
				if (effectiveMs != finalPreview.iClockMs && !ownedClock && m_ToolWorkspace.Find_Animation())
				{
					string captureStatus;

					if (!m_ToolWorkspace.Find_Animation()->Seek_KoukuCompositionPreview(effectiveMs, captureStatus))
					{
						previewFailed = Reject_SequencePreview(
							compositionRoutes,
							finalPreview,
							completedPreviewId,
							finalPreview.strPatternId,
							captureStatus);
					}
				}

				finalPreview.iClockMs = effectiveMs;
			}
		}

		// 판단 2. 현재 레벨에서만 월드 배치를 샘플한다. Bundle은 재생기가 멤버별 시각으로 월드를 샘플하므로 이 경로를 건너뛴다.
		if (auto* arena = CLevel_KoukuSaydonArena::Get_Active();
			!previewFailed && arena &&
			(!m_Presentation.Find_RaidPlayer() || !m_Presentation.Find_RaidPlayer()->Preview_IsBundle()))
		{
			string worldPreviewStatus;

			if (!arena->Debug_SampleCompositionWorldPreview(
					finalPreview.strPatternId,
					finalPreview.bPlaying,
					finalPreview.iClockMs,
					worldPreviewStatus))
			{
				previewFailed = Reject_SequencePreview(
					compositionRoutes,
					finalPreview,
					completedPreviewId,
					finalPreview.strPatternId,
					worldPreviewStatus);
			}
			else
			{
				worldAnchorWaitingStatus = worldPreviewStatus;
			}
		}

		if (!previewFailed && m_Presentation.Find_RaidPlayer() && !m_Presentation.Find_RaidPlayer()->Preview_IsBundle())
		{
			// pivot에는 월드 행렬을 복사한다. model의 공유 참조는 이 호출 동안 모델을 살리고, 재생기는 이후 조회용 약한 참조를 남긴다.
			// Collider 리소스는 아레나 캐릭터를 기준으로 삼는다. 다른 리소스도 도구의 모델 기준을 구할 수 없으면 캐릭터를 조회한다.
			float4x4_t pivot{};
			const bool colliderResource = m_Presentation.Find_RaidPlayer()->Preview_IsColliderResource();
			auto model = colliderResource ? shared_ptr<Engine::CModel>{} : CAnimationTargetService::Resolve_Model();
			bool pivotReady = !colliderResource && CAnimationTargetService::Resolve_RootTransform(&pivot);

			if (!pivotReady)
			{
				const auto* arena = CLevel_KoukuSaydonArena::Get_Active();
				const auto character = arena ? arena->Get_LocalCharacter() : nullptr;

				if (character && character->Get_Transform())
				{
					pivot = *character->Get_Transform()->Get_WorldMatrixPtr();
					model = character->Get_BodyModel();
					pivotReady = true;
				}
			}

			if (pivotReady && finalPreview.strPatternId == m_Presentation.Find_RaidPlayer()->Preview_PatternId())
			{
				m_Presentation.Find_RaidPlayer()
					->Sample_Preview(finalPreview.iClockMs, finalPreview.bPlaying, finalPreview.bPaused, pivot, model);

				if (!m_Presentation.Find_RaidPlayer()->Status().empty())
				{
					finalPreview.strStatus = m_Presentation.Find_RaidPlayer()->Status();
				}
			}
			else if (!pivotReady && finalPreview.bPlaying)
			{
				finalPreview.strStatus = "Preview requires an active arena character or animation target.";
			}
		}

		// 판단 3. 독립 Sequence의 플레이어 도착 명령은 서버 승인을 기다릴 수 있다. 마지막 시각에 도달해도 응답 전에는 완료 ID를 보류한다.
		if (!previewFailed && m_AuthoringPreview.Get_Owner() == DEBUG_TOOL::SEQUENCER_BENCHMARK)
		{
			string arrivalStatus;

			if (!m_SequencePlayback.Sample_Arrivals(
					finalPreview.iClockMs,
					(finalPreview.bPlaying && !finalPreview.bPaused) || !completedPreviewId.empty(),
					arrivalStatus))
			{
				previewFailed = Reject_SequencePreview(
					compositionRoutes,
					finalPreview,
					completedPreviewId,
					finalPreview.strPatternId,
					arrivalStatus);
			}
			else
			{
				m_SequencePlayback.Update_PreviewCompletion(completedPreviewId, finalPreview.strStatus);
			}
		}

		// 판단 4. 요청 처리 뒤 소유권이 바뀔 수 있어 같은 소유자의 진단만 채택한다. 정상 샘플의 월드 기준점 대기 문구는 마지막에 표시한다.
		if (routeStatus.owner == m_AuthoringPreview.Get_Owner() && !routeStatus.text.empty())
		{
			finalPreview.strStatus = routeStatus.text;
		}

		if (!previewFailed && !worldAnchorWaitingStatus.empty())
		{
			finalPreview.strStatus = worldAnchorWaitingStatus;
		}

		Update_SequencerPreviewDisplay(compositionRoutes, routeStatus, finalPreview, completedPreviewId);
	}
}

void CDevTool_Manager::Update_SequencerPreviewDisplay(
	span<const SEQUENCER_PREVIEW_ROUTE> compositionRoutes,
	const SEQUENCER_PREVIEW_STATUS& routeStatus,
	KOUKU_PREVIEW_STATE& finalPreview,
	const string& completedPreviewId)
{
	for (const auto& route : compositionRoutes)
	{
		if (route.owner != m_AuthoringPreview.Get_Owner())
		{
			continue;
		}

		// 판단 1. 종료 전이는 한 번 전달하되, 이미 멈춘 backend의 과거 문구로
		// 리소스 준비 실패나 완료 진단을 다음 프레임마다 덮어쓰지 않는다.
		if (!finalPreview.bPlaying && finalPreview.strPatternId.empty() && routeStatus.text.empty() &&
			route.workbench && !route.workbench->Get_PreviewState().bPlaying)
		{
			continue;
		}

		if (route.workbench)
		{
			route.workbench->Set_PreviewState(finalPreview);
			string completedGate;

			if (!completedPreviewId.empty() &&
				route.workbench->Advance_CompleteSequencePlay(completedPreviewId, &completedGate))
			{
				finalPreview.strStatus = route.workbench->Get_Status();

				if (!route.workbench->Is_CompleteSequencePlaying())
				{
					Stop_CompositionPreview(route.owner);

					if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
					{
						arena->Debug_ReturnToPlayerCamera();
					}
				}

				if (!completedGate.empty() && route.owner == DEBUG_TOOL::SEQUENCER_BENCHMARK)
				{
					finalPreview.strStatus = "The Server owns cinematic completion and the next combat flow.";
				}

				route.workbench->Set_PreviewState(finalPreview);
			}
			else if (!completedPreviewId.empty() && route.owner == DEBUG_TOOL::SEQUENCER_BENCHMARK)
			{
				Stop_CompositionPreview(route.owner);

				if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
				{
					arena->Debug_ReturnToPlayerCamera();
				}

				SetInputOwner(DEBUG_TOOL::NONE);
				finalPreview.strStatus = "Sequence finished. Player camera restored; combat was not started.";
				route.workbench->Set_PreviewState(finalPreview);
			}
		}

		// 판단 2. route.animationBrowser의 멤버 Set_AnimationPreviewState에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!route.animationBrowser)
		{
			continue;
		}

		CSequencerAnimationBrowser::ANIMATION_PREVIEW_STATE state;
		state.strPatternId = finalPreview.strPatternId;
		state.strStatus = finalPreview.strStatus;
		state.bPlaying = finalPreview.bPlaying;
		state.bPaused = finalPreview.bPaused;
		state.iClockMs = finalPreview.iClockMs;
		state.iDurationMs = finalPreview.iDurationMs;
		route.animationBrowser->Set_AnimationPreviewState(std::move(state));
	}

	if (m_ActionWorkbenches.Sequencer() && m_ActionWorkbenches.Sequencer()->Uses_ValtanSession() &&
		m_ToolWorkspace.Find_Animation())
	{
		const auto valtan = m_ToolWorkspace.Find_Animation()->Get_ValtanCompositionPreviewState();

		// 판단 3. Workbench가 공용 리소스 경로를 점유하지 않고 재생했어도 정지 상태를 도구에 전달한다.
		// 따라서 재생 중인 상태만 골라서 게시하지 않는다.
		if (valtan.bPlaying || !finalPreview.bPlaying)
		{
			CSequencerAnimationBrowser::ANIMATION_PREVIEW_STATE state;
			state.strPatternId = valtan.strPatternId;
			state.strStatus = valtan.strStatus;
			state.bPlaying = valtan.bPlaying;
			state.bPaused = valtan.bPaused;
			state.iClockMs = valtan.iPositionMs;
			state.iDurationMs = valtan.iDurationMs;
			m_ActionWorkbenches.AnimationBrowser()->Set_AnimationPreviewState(std::move(state));
		}
	}
}

bool CDevTool_Manager::Sample_ValtanCinematic()
{
	// 현재 프레임의 Seek/Stop 이후 모델·환경·카메라를 다시 샘플해 Render 전 시각을 맞춘다.
	// 소유권을 넘기면 카메라 override도 종료한다.
	const auto valtanPreview = m_ToolWorkspace.Find_Animation()
								   ? m_ToolWorkspace.Find_Animation()->Get_ValtanCompositionPreviewState()
								   : CAnimation_Tool::COMPOSITION_PREVIEW_STATE{};
	const bool activeValtanSession =
		m_ActionWorkbenches.Sequencer() && m_ActionWorkbenches.Sequencer()->Uses_ValtanSession() && IsHubVisible() &&
		IsWindowVisible(DEBUG_TOOL::SEQUENCER) && m_ToolWorkspace.Find_Animation() && valtanPreview.bPlaying;
	bool valtanCinematicSampleReady = true;
	string cinematicStatus;

	if (auto* arena = CLevel_ValtanArena::Get_Active())
	{
		if (activeValtanSession)
		{
			string wallStatus;
			const bool wallReady = arena->Debug_SampleActionWorkbenchDestruction(
				valtanPreview.strPatternId,
				valtanPreview.iPositionMs,
				wallStatus);

			valtanCinematicSampleReady = arena->Debug_SampleActionWorkbenchCinematic(
				valtanPreview.strPatternId,
				valtanPreview.iPositionMs,
				valtanPreview.bPaused,
				CAnimationTargetService::Resolve_Boss(),
				cinematicStatus);

			if (!wallReady)
			{
				cinematicStatus += " | " + wallStatus;
				m_strToolStatus = wallStatus;
			}
			else if (valtanPreview.strPatternId == "VALTAN_ARENA_BREAK_109")
			{
				cinematicStatus += " | " + wallStatus;
			}

			if (!valtanCinematicSampleReady && !cinematicStatus.empty())
			{
				m_strToolStatus = cinematicStatus;
			}
		}
		else
		{
			string wallStatus;

			if (!arena->Debug_StopActionWorkbenchDestruction(wallStatus))
			{
				m_strToolStatus = wallStatus;
			}

			arena->Debug_StopActionWorkbenchCinematic();
		}
	}

	if (m_ActionWorkbenches.Valtan())
	{
		m_ActionWorkbenches.Valtan()->Set_CinematicPreviewStatus(cinematicStatus);
	}

	vector<BOSS_STAGE_ENVIRONMENT_SAMPLE> currentValtanSamples;
	CValtan::Collect_StageEnvironmentSamples(currentValtanSamples);

	if (m_Presentation.Find_RaidPlayer())
	{
		m_Presentation.Find_RaidPlayer()->Update_BossStageEnvironments(currentValtanSamples);
	}

	// 판단 1. 발탄 Workbench의 카메라 preview는 독립 Camera Tool 창을 열지 않아도 동작해야 한다.
	// 첫 활성 preview에서 문서·sampler 소유자를 지연 생성한다.
	if (activeValtanSession)
	{
		m_ToolWorkspace.Ensure_Camera();
	}

	if (m_ToolWorkspace.Find_Camera())
	{
		const auto local = std::ranges::find(currentValtanSamples, true, &BOSS_STAGE_ENVIRONMENT_SAMPLE::bPreview);

		if (activeValtanSession && valtanCinematicSampleReady && local != currentValtanSamples.end())
		{
			string cameraStatus;

			if (!m_ToolWorkspace.Find_Camera()->Sample_CompositionPreview(*local, cameraStatus) &&
				!cameraStatus.empty())
			{
				m_strToolStatus = std::move(cameraStatus);
			}
		}
		else
		{
			m_ToolWorkspace.Find_Camera()->Stop_CompositionPreview();
		}
	}

	return activeValtanSession;
}

// 실패한 재생 소유자를 정지 전에 기록해야 Stop이 소유권을 해제해도 원래 문서와 셸에 오류를 돌려줄 수 있다.
bool CDevTool_Manager::Reject_SequencePreview(
	span<const SEQUENCER_PREVIEW_ROUTE> compositionRoutes,
	KOUKU_PREVIEW_STATE& finalPreview,
	string& completedPreviewId,
	const string& patternId,
	const string& error)
{
	// 판단 1. 완료 ID를 함께 지워 실패한 패턴이 다음 완주 단계로 이어지지 않게 한다.
	completedPreviewId.clear();
	finalPreview.strPatternId = patternId;
	finalPreview.bPlaying = finalPreview.bPaused = false;
	finalPreview.strStatus = error;

	const auto failedOwner = m_AuthoringPreview.Get_Owner();

	if (failedOwner == DEBUG_TOOL::SEQUENCER_BENCHMARK && m_pKoukuRaidPlayback->Has_ActiveGate())
	{
		m_KoukuCompletePlay.Cancel(error);
	}
	else
	{
		Stop_CompositionPreview(failedOwner);
	}

	for (const auto& route : compositionRoutes)
	{
		if (route.owner == failedOwner)
		{
			if (route.workbench)
			{
				route.workbench->Notify_SequencePreviewAdmission(false, error);
				route.workbench->Set_PreviewState(finalPreview);
			}

			if (route.animationBrowser)
			{
				route.animationBrowser->Set_AnimationPreviewStatus(error);
			}
		}
	}

	return true;
}

NS_END
