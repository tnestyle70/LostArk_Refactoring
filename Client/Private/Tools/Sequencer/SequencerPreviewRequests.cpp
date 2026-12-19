#include "DevTool_Manager.h"
#include "Client_StdDefines.h"
#include "ClientPresentationResources.h"
#include "KoukuRaidPlaybackSession.h"
#include "ActionWorkbenchSessions.h"
#include "Animation_Tool.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonBossTool.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonPresentationPlayer.h"
#include "WorldObjectTool.h"
#include "Level_KoukuSaydonArena.h"
#include "SequencerAnimationBrowser.h"
#include "SequencerPreviewWorld.h"

NS_BEGIN(Client)

void CDevTool_Manager::Update_SequencerPreviewRoute(
	const SEQUENCER_PREVIEW_ROUTE& route, SEQUENCER_PREVIEW_STATUS& result)
{
	auto* workbench = route.workbench;
	auto* browser = route.animationBrowser;

	// 판단 1. 시계 샘플링은 호출자가 계속한다. 여기서는 편집기나 설치 clip 탐색기에 실제 입력이 있을 때만 요청 payload를 꺼낸다.
	if (!workbench ||
		(!workbench->Has_PendingPreviewCommand() && (!browser || !browser->Has_PendingAnimationPreviewCommand())))
	{
		return;
	}

	if (m_pKoukuRaidPlayback->Has_ActiveGate())
	{
		// 활성 raid가 있어도 Reset/Play 요청을 잃지 않도록 기존 Server 소유자에게 정지를 요청한다.
		// raid의 종료 상태가 도착한 뒤에만 대기 중인 로컬 초안을 소비한다.
		// 대기하는 요청은 Workbench의 값 snapshot을 유지한다.
		bool resetRequested = false;

		if (workbench->Has_PendingPreviewReset())
		{
			KOUKU_PREVIEW_TRANSPORT transport;
			uint32_t seekMs = 0u;
			resetRequested = workbench->Consume_PreviewTransportRequest(transport, seekMs);
		}

		if (browser && !route.usesValtanSession)
		{
			CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT transport;

			if (browser->Consume_AnimationPreviewTransportRequest(transport))
			{
				resetRequested |= transport == CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::STOP;
			}
		}

		if (resetRequested)
		{
			m_bKoukuLocalPreviewStopRequested = false;
		}

		if (resetRequested || workbench->Has_PendingLocalPreviewRequest())
		{
			if (!m_bKoukuLocalPreviewStopRequested)
			{
				m_bKoukuLocalPreviewStopRequested = true;
				m_KoukuCompletePlay.Cancel("Stopped Complete Play for local Sequence editing.");
			}

			auto state = workbench->Get_PreviewState();
			state.strStatus = m_KoukuCompletePlay.Get_Status();
			workbench->Set_PreviewState(state);

			if (browser)
			{
				browser->Set_AnimationPreviewStatus(state.strStatus);
			}
		}

		return;
	}

	// 판단 2. browser의 참조를 얻은 경우에만 멤버 Consume_AnimationPreviewRequest에 접근한다.
	if (nullptr != browser)
	{
		COMPOSITION_ANIMATION_RESOURCE resource;

		if (browser->Consume_AnimationPreviewRequest(resource))
		{
			// 판단 2-1. World Motion은 native clip 재생기가 아니라 기존 Object 편집 owner로 전달한다.
			if (resource.Is_WorldMotion())
			{
				if (SUCCEEDED(Open_DebugTool(DEBUG_TOOL::WORLD_OBJECT)) && m_pWorldObjectTool)
				{
					(void)m_pWorldObjectTool->Open_ObjectMotion(
						resource.strWorldObjectId,
						resource.strWorldMotionId,
						m_strToolStatus);
				}
				else
				{
					m_strToolStatus = "Object Tool is unavailable; existing drafts are preserved.";
				}

				browser->Set_AnimationPreviewStatus(m_strToolStatus);
				return;
			}

			workbench->Cancel_CompleteSequencePlay();

			if (SUCCEEDED(Ensure_AnimationPreview()) && nullptr != m_ToolWorkspace.Find_Animation())
			{
				if (m_ToolWorkspace.Find_Animation()->Preview_CompositionAnimationResource(resource, m_strToolStatus))
				{
					if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
					{
						arena->Debug_StopCompositionWorldPreview();
					}

					if (m_Presentation.Find_RaidPlayer())
					{
						m_Presentation.Find_RaidPlayer()->Stop_Preview();
					}

					Claim_CompositionPreviewOwner(route.owner);
					SetInputOwner(route.owner);
				}
			}
			else
			{
				m_strToolStatus = "Animation preview backend could not initialize for the selected resource.";
			}

			browser->Set_AnimationPreviewStatus(m_strToolStatus);
		}
	}

	// Workbench는 composition 데이터만 소유한다. 클릭은 occurrence·pattern 값 snapshot을 기존 CModel preview 소유자에게 전달한다.
	// 이 경계에서 초안 포인터나 발탄 문서의 소유권을 넘기지 않는다.
	string previewRouteStatus;

	Update_AnimationAndBundleRequests(route, previewRouteStatus);
	Update_PatternPreviewRequest(route, previewRouteStatus);
	Update_PresentationResourceRequest(route, previewRouteStatus);
	Update_WorkbenchTransport(route);
	Update_SequencerTransport(route);

	if (!previewRouteStatus.empty())
	{
		auto state = workbench->Get_PreviewState();
		state.strStatus = previewRouteStatus;
		workbench->Set_PreviewState(state);

		if (browser)
		{
			browser->Set_AnimationPreviewStatus(previewRouteStatus);
		}

		if (m_AuthoringPreview.Get_Owner() == route.owner)
		{
			result.text = previewRouteStatus;
			result.owner = route.owner;
		}
	}
}

void CDevTool_Manager::Notify_SequencePreviewStarted(DEBUG_TOOL owner)
{
	// 판단 1. 시퀀서 벤치마크가 재생을 시작하고 쿠크 아레나가 활성 상태이면 해당 레벨에 시퀀스 시작을 알린다.
	if (owner == DEBUG_TOOL::SEQUENCER_BENCHMARK)
	{
		if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
		{
			arena->Notify_SequencePlaybackStarted();
		}
	}
}

// 워크벤치가 보낸 애니메이션·번들 재생 요청을 소비하고 대상 리소스와 시계를 확인해 미리보기를 시작하거나 중지·일시정지한다.
void CDevTool_Manager::Update_AnimationAndBundleRequests(
	const SEQUENCER_PREVIEW_ROUTE& route, string& previewRouteStatus)
{
	auto* workbench = route.workbench;
	KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE occurrence;

	if (workbench->Consume_AnimationPreviewRequest(occurrence))
	{
		// 판단 1. 애니메이션 미리보기 요청을 소비한 뒤에도 실제 재생기를 준비해야 한다. 재생기 준비가 성공한 경우에만 선택한 요청을 재생한다.
		if (SUCCEEDED(Ensure_AnimationPreview()) && nullptr != m_ToolWorkspace.Find_Animation())
		{
			const bool_t previewed =
				m_ToolWorkspace.Find_Animation()->Preview_KoukuSaydonCompositionAnimation(occurrence, m_strToolStatus);

			if (previewed)
			{
				if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
				{
					arena->Debug_StopCompositionWorldPreview();
				}

				if (m_Presentation.Find_RaidPlayer())
				{
					m_Presentation.Find_RaidPlayer()->Stop_Preview();
				}

				Claim_CompositionPreviewOwner(route.owner);
				SetInputOwner(route.owner);
			}
			else
			{
				previewRouteStatus = m_strToolStatus;
			}
		}
		else
		{
			m_strToolStatus = "Animation Tool could not open for KoukuSaydon resource preview.";
			previewRouteStatus = m_strToolStatus;
		}
	}

	string bundlePreviewId;
	uint32_t bundleClockMs = 0;
	bool_t bundlePaused = false;

	if (workbench->Consume_BundlePreviewRequest(bundlePreviewId, bundleClockMs, bundlePaused))
	{
		if (m_Presentation.Find_RaidPlayer() && m_Presentation.Find_RaidPlayer()->Begin_BundlePreview(
													workbench->Get_PatternPreviewDocument(),
													bundlePreviewId,
													bundleClockMs,
													bundlePaused,
													previewRouteStatus,
													Find_CompositionPreviewWorldSource()))
		{
			if (m_ToolWorkspace.Find_Animation())
			{
				string stoppedAnimationStatus;
				(void)m_ToolWorkspace.Find_Animation()->Stop_KoukuCompositionPreview(stoppedAnimationStatus);
			}

			if (auto* arena = CLevel_KoukuSaydonArena::Get_Active())
			{
				arena->Debug_StopCompositionWorldPreview();
			}

			Claim_CompositionPreviewOwner(route.owner);
			SetInputOwner(route.owner);
			workbench->Notify_SequencePreviewAdmission(true, previewRouteStatus);

			if (!bundlePaused)
			{
				Notify_SequencePreviewStarted(route.owner);
			}
		}
		else
		{
			if (!m_Presentation.Find_RaidPlayer())
			{
				previewRouteStatus = "Bundle preview requires the KoukuSaydon Arena.";
			}

			workbench->Notify_SequencePreviewAdmission(false, previewRouteStatus);
			m_AuthoringPreview.Pause_LocalPreview(
				route.owner,
				m_Presentation.Find_RaidPlayer(),
				m_ToolWorkspace.Find_Animation());
		}
	}
}

// 애니메이션이 비어 있어도 배우가 필요한 소환·이동 명령은 미리보기 모델을 먼저 준비한다.
static bool Requires_ActorPreview(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	for (const auto& summon : pattern.SummonOccurrences)
	{
		if (!summon.PatternSpawns.empty())
		{
			return true;
		}

		for (const auto& definition : document.Summons)
		{
			if (definition.strSummonId == summon.strSummonId && definition.strSummonKind == "CROSS_DIRECTION_CLONES")
			{
				return true;
			}
		}
	}

	// 판단 1. pattern.LogicOccurrences의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& box : pattern.LogicOccurrences)
	{
		if (!box.bEnabled)
		{
			continue;
		}

		for (const auto& logic : document.Logics)
		{
			// 판단 1-1. 이번 순회의 ID 기준은 box이다. logic.strLogicId 값이 다르면 이 항목을 건너뛴다.
			if (logic.strLogicId != box.strLogicId)
			{
				continue;
			}

			if (logic.strJudgementKind == "CROSS_DIRECTION_CLONES" || logic.strJudgementKind == "BOSS_TRACK_TARGET" ||
				logic.strJudgementKind == "SHOWTIME_PLAYER_TARGETS" || logic.strTriggerKind == "BOSS_TELEPORT_XZ" ||
				logic.strTriggerKind == "BOSS_TELEPORT_GROUNDED" || logic.strTriggerKind == "ALBION_AIRBORNE" ||
				logic.strTriggerKind == "ALBION_BLUE_CIRCLE")
			{
				return true;
			}
		}
	}

	return false;
}

void CDevTool_Manager::Update_PatternPreviewRequest(const SEQUENCER_PREVIEW_ROUTE& route, string& previewRouteStatus)
{
	auto* workbench = route.workbench;
	KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
	uint32_t startClockMs = 0u;
	bool_t startPaused = false;
	string targetAssetName;

	if (workbench->Consume_PatternPreviewRequest(pattern, startClockMs, startPaused, targetAssetName))
	{
		const bool completeSequenceRequested = workbench->Is_CompleteSequencePlaying();

		if (!completeSequenceRequested && route.owner == DEBUG_TOOL::SEQUENCER_BENCHMARK &&
			m_pKoukuRaidPlayback->Has_ActiveGate())
		{
			m_KoukuCompletePlay.Cancel("Switched to Play Sequence; automatic combat entry was cancelled.");
		}

		bool previewAccepted = false;
		bool hasAnimation = false;

		for (const auto& stage : pattern.Stages)
		{
			if (!stage.AnimationOccurrences.empty())
			{
				hasAnimation = true;
				break;
			}
		}

		const auto& previewDocument = workbench->Get_PatternPreviewDocument();
		const bool hasActorLogic = Requires_ActorPreview(pattern, previewDocument);

		if ((hasAnimation || hasActorLogic) &&
			(!pattern.strActorProfileId.empty() || pattern.BossMotion || pattern.fAnimationRootVerticalScale != 1.0) &&
			targetAssetName.empty())
		{
			auto document = workbench->Get_PatternPreviewDocument();

			for (auto& previewPattern : document.Patterns)
			{
				if (previewPattern.strPatternId == pattern.strPatternId)
				{
					previewPattern = pattern;
					break;
				}
			}

			KOUKU_SAYDON_COMPOSITION_BUNDLE single;
			single.strBundleId = pattern.strPatternId;
			single.strGateId = pattern.strGateId;
			single.Members.push_back({pattern.strPatternId + ".preview.member", pattern.strPatternId, 0u});
			document.Bundles.push_back(std::move(single));

			if (m_Presentation.Find_RaidPlayer() && m_Presentation.Find_RaidPlayer()->Begin_BundlePreview(
														document,
														pattern.strPatternId,
														startClockMs,
														startPaused,
														previewRouteStatus,
														Find_CompositionPreviewWorldSource(),
														true,
														true))
			{
				if (m_ToolWorkspace.Find_Animation())
				{
					string stoppedAnimationStatus;
					(void)m_ToolWorkspace.Find_Animation()->Stop_KoukuCompositionPreview(stoppedAnimationStatus);
				}

				Claim_CompositionPreviewOwner(route.owner);
				previewAccepted = SequencerPreview::Begin_KoukuWorldPreview(
					document,
					pattern,
					previewRouteStatus,
					Find_CompositionPreviewWorldSource());

				if (!previewAccepted)
				{
					Stop_CompositionPreview(route.owner);
				}

				SetInputOwner(route.owner);
			}
			else if (!m_Presentation.Find_RaidPlayer())
			{
				previewRouteStatus = "Pattern actor preview requires the KoukuSaydon Arena.";
			}
		}
		else
		{
			bool previewed = !hasAnimation;

			if (hasAnimation && SUCCEEDED(Ensure_AnimationPreview()) && m_ToolWorkspace.Find_Animation())
			{
				previewed = targetAssetName.empty()
								? m_ToolWorkspace.Find_Animation()->Preview_KoukuSaydonCompositionPattern(
									  pattern,
									  m_strToolStatus,
									  startClockMs,
									  startPaused)
								: m_ToolWorkspace.Find_Animation()->Preview_CompositionResourcePattern(
									  pattern,
									  targetAssetName,
									  m_strToolStatus,
									  startClockMs,
									  startPaused);
			}

			if (previewed && m_Presentation.Find_RaidPlayer())
			{
				const auto& document = workbench->Get_PatternPreviewDocument();
				previewed = m_Presentation.Find_RaidPlayer()->Begin_Preview(
					document,
					pattern,
					!hasAnimation,
					startClockMs,
					startPaused,
					previewRouteStatus);

				if (previewed)
				{
					if (!hasAnimation && m_ToolWorkspace.Find_Animation())
					{
						string stoppedAnimationStatus;
						(void)m_ToolWorkspace.Find_Animation()->Stop_KoukuCompositionPreview(stoppedAnimationStatus);
					}

					Claim_CompositionPreviewOwner(route.owner);
					SetInputOwner(route.owner);
					previewAccepted = SequencerPreview::Begin_KoukuWorldPreview(
						document,
						pattern,
						previewRouteStatus,
						Find_CompositionPreviewWorldSource());

					if (!previewAccepted)
					{
						workbench->Notify_SequencePreviewAdmission(false, previewRouteStatus);
						Stop_CompositionPreview(route.owner);
					}
				}
			}
			else if (previewed)
			{
				previewRouteStatus = "Presentation preview requires the KoukuSaydon Arena.";
			}
			else
			{
				previewRouteStatus = m_strToolStatus;
			}
		}

		if (previewAccepted && route.owner == DEBUG_TOOL::SEQUENCER_BENCHMARK)
		{
			previewAccepted = m_SequencePlayback.Begin_Arrivals(
				workbench->Get_PatternPreviewDocument(),
				pattern,
				startClockMs,
				previewRouteStatus);

			if (!previewAccepted)
			{
				Stop_CompositionPreview(route.owner);
			}
		}

		workbench->Notify_SequencePreviewAdmission(previewAccepted, previewRouteStatus);

		if (previewAccepted && !startPaused)
		{
			Notify_SequencePreviewStarted(route.owner);
		}

		if (!previewAccepted && !completeSequenceRequested)
		{
			m_AuthoringPreview.Pause_LocalPreview(
				route.owner,
				m_Presentation.Find_RaidPlayer(),
				m_ToolWorkspace.Find_Animation());
		}

		if (completeSequenceRequested && !previewAccepted)
		{
			Stop_CompositionPreview(route.owner);

			// 판단 1. DEBUG_TOOL::SEQUENCER_BENCHMARK 상태에 들어온 경우의 동작은 Cancel 호출로 처리한다.
			if (route.owner == DEBUG_TOOL::SEQUENCER_BENCHMARK)
			{
				m_KoukuCompletePlay.Cancel(previewRouteStatus);
			}
		}
	}
}

void CDevTool_Manager::Update_PresentationResourceRequest(
	const SEQUENCER_PREVIEW_ROUTE& route, string& previewRouteStatus)
{
	auto* workbench = route.workbench;
	KOUKU_SUMMON_PLACEMENT_PREVIEW_REQUEST summonPlacementPreview;

	if (workbench->Consume_SummonPlacementPreviewRequest(summonPlacementPreview) && m_Presentation.Find_RaidPlayer() &&
		m_AuthoringPreview.Get_Owner() == route.owner &&
		CAuthoringPreviewSession::Can_ControlSequencerPreviewClock(m_Presentation.Find_RaidPlayer()))
	{
		if (!m_Presentation.Find_RaidPlayer()->Preview_SummonPlacement(
				summonPlacementPreview.strPatternId,
				summonPlacementPreview.Occurrence))
		{
			workbench->Notify_WorldObjectEditResult(
				"Summon placement preview is unavailable. Use World Preview to rebuild this box.");
		}
	}

	KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST presentationGeometryPreview;

	// 판단 1. 소환 배치와 기하 미리보기는 요구하는 자원과 실행 대상이 다르다. 해당 종류의 요청을 실제로 소비했을 때만 처리한다.
	while (workbench->Consume_PresentationGeometryPreviewRequest(presentationGeometryPreview))
	{
		if (m_Presentation.Find_RaidPlayer() && m_AuthoringPreview.Get_Owner() == route.owner &&
			CAuthoringPreviewSession::Can_ControlSequencerPreviewClock(m_Presentation.Find_RaidPlayer()))
		{
			(void)m_Presentation.Find_RaidPlayer()->Preview_PresentationGeometry(
				presentationGeometryPreview.strPatternId,
				presentationGeometryPreview.Occurrence);
		}
	}

	KOUKU_PRESENTATION_PREVIEW_REQUEST resourcePreview;

	if (workbench->Consume_PresentationPreviewRequest(resourcePreview))
	{
		if (m_pWorldObjectTool)
		{
			m_pWorldObjectTool->Deactivate();
		}

		const bool keepCurrentPreview =
			m_AuthoringPreview.Get_Owner() == route.owner && m_Presentation.Find_RaidPlayer() &&
			m_Presentation.Find_RaidPlayer()->Preview_HasActiveWorldBox(resourcePreview.strEditedOccurrenceId);

		if (!keepCurrentPreview)
		{
			if (m_Presentation.Find_RaidPlayer())
			{
				auto document = workbench->Get_Composition();
				auto resourcePattern = SequencerPreview::Build_ResourcePreviewPattern(
					document,
					resourcePreview,
					workbench->Get_SelectedPatternId());
				const auto* worldSource = Find_CompositionPreviewWorldSource();
				bool worldRequiresActor = false;
				bool previewWorldAtCharacter = false;
				bool contextReady = true;

				if (resourcePreview.Resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::WORLD)
				{
					const auto* arena = CLevel_KoukuSaydonArena::Get_Active();

					if (!arena)
					{
						previewRouteStatus = "World Object Preview requires the KoukuSaydon Arena.";
						contextReady = false;
					}
					else
					{
						const auto& sequences = worldSource ? *worldSource : arena->Get_WorldSequenceDocument();

						if (resourcePreview.WorldBoxes.empty())
						{
							contextReady = SequencerPreview::Prepare_KoukuWorldResourcePreview(
								document,
								sequences,
								resourcePattern,
								previewWorldAtCharacter,
								previewRouteStatus);
						}

						if (contextReady)
						{
							contextReady = SequencerPreview::Resolve_KoukuWorldPreviewActor(
								document,
								sequences,
								resourcePreview.strSourcePatternId.empty() ? workbench->Get_SelectedPatternId()
																		   : resourcePreview.strSourcePatternId,
								resourcePattern,
								worldRequiresActor,
								previewRouteStatus);
						}
					}
				}

				bool resourceStarted = false;

				if (contextReady && worldRequiresActor)
				{
					// 손 소품은 Pattern Play와 같은 actor·pose 소유자를 사용한다.
					// WORLD 표시·배치·조명 복원 책임은 계속 Level에 남는다.
					document.Patterns.push_back(resourcePattern);
					KOUKU_SAYDON_COMPOSITION_BUNDLE bundle;
					bundle.strBundleId = resourcePattern.strPatternId;
					bundle.strGateId = resourcePattern.strGateId;
					bundle.Members.push_back(
						{resourcePattern.strPatternId + ".member", resourcePattern.strPatternId, 0u});
					document.Bundles.push_back(std::move(bundle));
					resourceStarted = m_Presentation.Find_RaidPlayer()->Begin_BundlePreview(
						document,
						resourcePattern.strPatternId,
						0u,
						!resourcePreview.WorldBoxes.empty(),
						previewRouteStatus,
						worldSource,
						true,
						true);
				}
				else if (contextReady)
				{
					resourceStarted = m_Presentation.Find_RaidPlayer()->Begin_Preview(
						document,
						resourcePattern,
						true,
						0u,
						!resourcePreview.WorldBoxes.empty(),
						previewRouteStatus);
				}

				if (resourceStarted)
				{
					if (m_ToolWorkspace.Find_Animation())
					{
						string stoppedAnimationStatus;
						(void)m_ToolWorkspace.Find_Animation()->Stop_KoukuCompositionPreview(stoppedAnimationStatus);
					}

					Claim_CompositionPreviewOwner(route.owner);
					SetInputOwner(route.owner);

					if ((worldRequiresActor || !m_Presentation.Find_RaidPlayer()->Preview_IsBundle()) &&
						!SequencerPreview::Begin_KoukuWorldPreview(
							document,
							resourcePattern,
							previewRouteStatus,
							worldSource,
							!worldRequiresActor && previewWorldAtCharacter))
					{
						Stop_CompositionPreview(route.owner);
					}
				}
			}
			else
			{
				previewRouteStatus = "Presentation preview requires the KoukuSaydon Arena.";
			}
		}
	}
}

void CDevTool_Manager::Update_WorkbenchTransport(const SEQUENCER_PREVIEW_ROUTE& route)
{
	auto* workbench = route.workbench;

	// 같은 프레임의 preview 시작 뒤 transport를 적용하고 결과 identity·시계를 함께 Workbench로 돌려준다.
	KOUKU_PREVIEW_TRANSPORT transport = KOUKU_PREVIEW_TRANSPORT::NONE;
	uint32_t seekMs = 0u;

	if (workbench->Consume_PreviewTransportRequest(transport, seekMs) &&
		m_AuthoringPreview.Get_Owner() == route.owner &&
		CAuthoringPreviewSession::Can_ControlSequencerPreviewClock(m_Presentation.Find_RaidPlayer()))
	{
		const bool ownClock = m_Presentation.Find_RaidPlayer() && m_Presentation.Find_RaidPlayer()->Preview_OwnsClock();
		bool previewResumed = false;

		if (ownClock)
		{
			// 판단 1. KOUKU_PREVIEW_TRANSPORT::PAUSE 상태에 들어온 경우의 동작은 Seek_Preview 호출로 처리한다.
			if (transport == KOUKU_PREVIEW_TRANSPORT::PAUSE)
			{
				// 이 프레임 Update에서 시계가 진행됐으므로 화면에 표시했던 시각으로 되돌린 뒤 일시 정지한다.
				m_Presentation.Find_RaidPlayer()->Seek_Preview(seekMs);
				m_Presentation.Find_RaidPlayer()->Pause_Preview(true);
			}

			if (transport == KOUKU_PREVIEW_TRANSPORT::RESUME)
			{
				m_Presentation.Find_RaidPlayer()->Pause_Preview(false);
				previewResumed = m_Presentation.Find_RaidPlayer()->Preview_Playing();
			}

			if (transport == KOUKU_PREVIEW_TRANSPORT::SEEK)
			{
				m_Presentation.Find_RaidPlayer()->Seek_Preview(seekMs);
			}
		}
		else if (m_ToolWorkspace.Find_Animation())
		{
			if (transport == KOUKU_PREVIEW_TRANSPORT::PAUSE &&
				m_ToolWorkspace.Find_Animation()->Seek_KoukuCompositionPreview(seekMs, m_strToolStatus))
			{
				(void)m_ToolWorkspace.Find_Animation()->Set_KoukuCompositionPreviewPaused(true, m_strToolStatus);

				if (m_Presentation.Find_RaidPlayer())
				{
					m_Presentation.Find_RaidPlayer()->Seek_Preview(seekMs);
				}
			}

			if (transport == KOUKU_PREVIEW_TRANSPORT::RESUME)
			{
				previewResumed =
					m_ToolWorkspace.Find_Animation()->Set_KoukuCompositionPreviewPaused(false, m_strToolStatus);
			}

			if (transport == KOUKU_PREVIEW_TRANSPORT::SEEK &&
				m_ToolWorkspace.Find_Animation()->Seek_KoukuCompositionPreview(seekMs, m_strToolStatus))
			{
				if (m_Presentation.Find_RaidPlayer())
				{
					m_Presentation.Find_RaidPlayer()->Seek_Preview(seekMs);
				}
			}
		}

		if (previewResumed)
		{
			Notify_SequencePreviewStarted(route.owner);
		}

		if (transport == KOUKU_PREVIEW_TRANSPORT::STOP)
		{
			Stop_CompositionPreview(route.owner);
		}
	}
}

// 쿠크 패턴 세션이 준비한 명령은 BossTool의 서버 승인 경로로 한 번만 넘긴다.
// 준비 거절 시 현재 로컬 재생은 유지한다.
void CDevTool_Manager::Update_ServerPlayRequests(CKoukuSaydonActionWorkbench& workbench)
{
	// 판단 1. 준비를 수락하면 기존 소유자가 모델·월드·도착 큐를 함께 해제한다.
	m_ActionWorkbenches.Ensure_KoukuBoss();
	m_KoukuCompletePlay.Configure_BossPlayback();
	auto& boss = *m_ActionWorkbenches.KoukuBoss();
	string targetId;
	uint32_t sourceRevision = 0u;
	KOUKU_DRAFT_PLAY_REQUEST draftPlay;
	bool accepted = false;

	if (workbench.Consume_BundleServerPlayRequest(targetId, sourceRevision))
	{
		accepted = boss.Play_BundleById(targetId, sourceRevision, m_strToolStatus);
	}
	else if (workbench.Consume_DraftServerPlayRequest(draftPlay))
	{
		accepted = boss.Play_Draft(std::move(draftPlay), m_strToolStatus);
	}
	else if (workbench.Consume_ServerPlayRequest(targetId, sourceRevision))
	{
		accepted = boss.Play_PatternById(targetId, sourceRevision, m_strToolStatus);
	}
	else
	{
		return;
	}

	if (accepted)
	{
		Stop_CompositionPreview(m_AuthoringPreview.Get_Owner());
	}

	workbench.Set_ServerPlayPreparationPending(boss.Is_PlayPreparationPending(), m_strToolStatus);
}

void CDevTool_Manager::Update_SequencerTransport(const SEQUENCER_PREVIEW_ROUTE& route)
{
	auto* workbench = route.workbench;
	auto* browser = route.animationBrowser;

	// 예약된 시작 요청을 모두 처리한 뒤 공용 transport를 적용한다.
	// Resources의 Stop이 같은 UI 프레임에 들어온 Pattern·행 시작도 취소할 수 있게 한다.
	// 판단 1. browser의 참조를 얻은 경우에만 멤버 Consume_AnimationPreviewTransportRequest에 접근한다.
	if (nullptr != browser)
	{
		CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT transport =
			CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::NONE;
		const bool completeEntryPending =
			route.owner == DEBUG_TOOL::SEQUENCER_BENCHMARK && m_pKoukuRaidPlayback->Has_ActiveGate();
		bool hasTransport = browser->Consume_AnimationPreviewTransportRequest(transport);

		if (hasTransport && route.usesValtanSession && m_ToolWorkspace.Find_Animation())
		{
			const auto valtan = m_ToolWorkspace.Find_Animation()->Get_ValtanCompositionPreviewState();

			if (valtan.bPlaying)
			{
				if (transport == CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::STOP)
				{
					m_ToolWorkspace.Find_Animation()->Stop_ValtanCompositionPattern(m_strToolStatus);
				}
				else if (valtan.bSourceSequencePlaying)
				{
					const bool pause = transport == CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::PAUSE;
					const uint32_t position =
						!pause && valtan.bPaused && valtan.iPositionMs >= valtan.iDurationMs ? 0u : valtan.iPositionMs;

					(void)m_ToolWorkspace.Find_Animation()->Seek_ValtanCompositionSourceSequence(
						position,
						pause,
						m_strToolStatus);
				}
				else
				{
					(void)m_ToolWorkspace.Find_Animation()->Seek_ValtanCompositionPattern(
						valtan.strPatternId,
						valtan.iPositionMs,
						transport == CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::PAUSE,
						m_strToolStatus);
				}

				browser->Set_AnimationPreviewStatus(m_strToolStatus);
				hasTransport = false;
			}
		}

		if (hasTransport &&
			((m_AuthoringPreview.Get_Owner() == route.owner &&
			  CAuthoringPreviewSession::Can_ControlSequencerPreviewClock(m_Presentation.Find_RaidPlayer())) ||
			 (completeEntryPending && transport == CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::STOP)))
		{
			if (transport == CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::STOP)
			{
				if (completeEntryPending)
				{
					m_KoukuCompletePlay.Cancel("Complete Play stopped before Pattern Flow.");
				}
				else
				{
					Stop_CompositionPreview(route.owner);
				}
			}
			else if (transport == CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::RESUME && workbench)
			{
				// 재개 전에 Workbench가 변경 불가능한 snapshot을 검증한다.
				// 생성된 transport 또는 갱신 요청은 다음 프레임에 소비한다.
				(void)workbench->Request_PreviewResume();
			}
			else if (m_Presentation.Find_RaidPlayer() && m_Presentation.Find_RaidPlayer()->Preview_OwnsClock())
			{
				if (transport == CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::PAUSE)
				{
					m_Presentation.Find_RaidPlayer()->Pause_Preview(true);
				}

				if (transport == CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::RESUME)
				{
					m_Presentation.Find_RaidPlayer()->Pause_Preview(false);
				}
			}
			else if (nullptr != m_ToolWorkspace.Find_Animation())
			{
				switch (transport)
				{
				case CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::PAUSE:
					(void)m_ToolWorkspace.Find_Animation()->Set_KoukuCompositionPreviewPaused(true, m_strToolStatus);
					break;
				case CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::RESUME:
					(void)m_ToolWorkspace.Find_Animation()->Set_KoukuCompositionPreviewPaused(false, m_strToolStatus);
					break;
				case CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::STOP:
				case CSequencerAnimationBrowser::ANIMATION_PREVIEW_TRANSPORT::NONE:
					break;
				}
			}
			else
			{
				m_strToolStatus = "No animation preview backend is active.";
			}

			browser->Set_AnimationPreviewStatus(m_strToolStatus);
		}
	}
}

NS_END
