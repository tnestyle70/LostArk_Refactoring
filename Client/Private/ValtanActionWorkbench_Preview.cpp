#include "ValtanPatternTree.h"
#include "Client_StdDefines.h"

// 저작 Pattern의 preview 준비·seek·transport와 Server 검증 요청을 기존 소유자에 연결한다.
// preview는 Animation Tool의 local 재생과 MainApp의 Server 검증 명령을 연결한다.
// 같은 재생 버튼처럼 보여도 준비할 snapshot·허용 revision·실행 권위가 다르므로 두 경로의 조건을 각각 검사한다.
#include "imgui.h"
#include "ValtanActionWorkbench.h"
#include "BalanceTool.h"
#include "Animation_Tool.h"
#include "Loading_EffectCatalog.h"
#include "Effect_Presentation.h"
#include "EffectV2_Catalog.h"
#include "ClientDeveloperTools.h"
#include "Level_ValtanArena.h"
#include "ValtanBossTool.h"
#include "ValtanPatternTestService.h"
#include "ValtanPatternFlowService.h"
#include "CombatHUDViewModel.h"
#include "NetworkManager.h"
#include "ActionPresentationTimeline.h"
#include "ValtanActionWorkbench_EditSupport.h"

// 재생 중 여부와 경로 이름은 본체·Details도 쓰는 구현 보조 이름을 참조한다. 이 선언으로 세션 상태가 새로 생성되지는 않는다.

using namespace Client::ValtanWorkbenchDetail;

NS_BEGIN(Client)
// ruler와 Detail 입력이 요청한 ms 위치로 preview를 맞춘다. draft 세대나 경로가 달라지면 먼저 재생 snapshot을 준비하며, 준비 대기 중에는 위치·pause를 값으로 보관한다.
// 호출 위치 · CValtanActionWorkbench::Refresh_EffectV2LocalPreviewAfterMutation
bool_t CValtanActionWorkbench::Seek_EffectivePreview(
	const VALTAN_PATTERN_VIEW& Pattern, const uint32_t iPositionMs, const bool_t bPause, string& status)
{
	if (IsValtanServerPlaybackBusy(m_pValtanBossTool))
	{
		status = "Preview is unavailable while a Server Pattern owns playback.";
		return false;
	}

	// 판단 1. m_pAnimationTool의 멤버 Get_ValtanCompositionPreviewState에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pAnimationTool)
	{
		status = "Animation preview owner is unavailable.";
		return false;
	}

	const CAnimation_Tool::COMPOSITION_PREVIEW_STATE Preview = m_pAnimationTool->Get_ValtanCompositionPreviewState();
	const uint64_t iDraftGeneration = nullptr == m_pBalanceTool ? 0u : m_pBalanceTool->Get_ValtanDraftGeneration();

	if (!Preview.bPlaying || Preview.strPatternId != Pattern.strPatternId ||
		m_iPreviewDraftGeneration != iDraftGeneration || m_eStagedPreviewPath != m_ePreviewPath)
	{
		if (!Play_EffectivePreview(Pattern, status))
		{
			if (m_PendingLocalPreview)
			{
				m_PendingLocalPreview->positionMs = iPositionMs;
				m_PendingLocalPreview->pause = bPause;
			}

			return false;
		}
	}

	const bool_t bSeeked =
		m_pAnimationTool->Seek_ValtanCompositionPattern(Pattern.strPatternId, iPositionMs, bPause, status);

	if (bSeeked)
	{
		m_bPreviewOwnerClaimRequested = true;
	}

	return bSeeked;
}

// 현재 Pattern을 기존 Animation Tool preview 경로에 stage한다. Effect 준비가 끝나야 시작하고 대기 상태는 ID·세대·revision을 값으로 소유하여 프레임 밖에 Pattern 포인터를 남기지 않는다.
// 호출 위치 · CValtanActionWorkbench::Seek_EffectivePreview
bool_t CValtanActionWorkbench::Play_EffectivePreview(
	const VALTAN_PATTERN_VIEW& Pattern, string& status, const uint64_t iPreparedEffectV2Revision)
{
	if (IsValtanServerPlaybackBusy(m_pValtanBossTool))
	{
		status = "Preview is unavailable while a Server Pattern is preparing or running.";
		return false;
	}

	// 판단 1. 첫 Play만 디스크 freshness를 확인한다. 준비 중 catalog가 바뀌면 기존 preview를 유지하고 새 요청을 기다린다.
	if (0u != iPreparedEffectV2Revision && iPreparedEffectV2Revision != CEffectV2Catalog::Get().Get_Revision())
	{
		status =
			"Preview preparation rejected because the Effect V2 revision changed. The previous preview was preserved.";
		return false;
	}

	m_BoneEditor.Stop();

	// 판단 2. m_pAnimationTool의 멤버 Play_ValtanCompositionDraftPattern에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pAnimationTool)
	{
		status = "Animation preview owner is unavailable.";
		return false;
	}

	string EffectV2Status;

	if (0u == iPreparedEffectV2Revision && !CEffectV2Catalog::Get().Has_BossValtanBindingDraft() &&
		!CEffectV2Catalog::Get().Reload_BossValtan(EffectV2Status))
	{
		status =
			"Arena Clone play rejected because the current Effect V2 authoring set did not validate. The previous snapshot was preserved: " +
			EffectV2Status;
		return false;
	}

	// catalog가 제공한 불변 snapshot을 shared_ptr로 보유해 이 호출의 확인 동안 저장소 수명을 유지한다.
	// 반면 previewStages의 원소는 입력 Pattern 내부 주소이므로 프레임을 넘기는 대기 상태에는 복사하지 않는다.
	const shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> pEffectV2Snapshot = CEffectV2Catalog::Get().Get_Snapshot();

	// 판단 3. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (nullptr == pEffectV2Snapshot || !pEffectV2Snapshot->Is_Ready())
	{
		status =
			"Arena Clone play rejected because no ready Effect V2 authoring snapshot was staged. The previous preview was preserved.";
		return false;
	}

	vector<const VALTAN_STAGE_VIEW*> previewStages;

	if (!CValtanPatternTree::Build_PreviewStagePath(Pattern, m_ePreviewPath, previewStages, status))
	{
		return false;
	}

	// 같은 Effect가 여러 Stage/cue에 등장해도 준비 대상 ID는 한 번만 넣는다.
	// set의 정렬된 ID를 vector로 바꿔 기존 준비 API에 전달하며 이 집합은 한 번의 재생 준비 호출에만 존재한다.
	set<string> targets;

	for (const auto* stage : previewStages)
	{
		for (const auto& cue : stage->ProductCues)
		{
			if (!cue.strEffectAssetId.empty())
			{
				targets.insert(cue.strEffectAssetId);
			}
		}
	}

	vector<string> preparedTargets;

	if (!targets.empty() && !CEffectPresentationService::Queue_ProductTargets_Priority(
								vector<string>(targets.begin(), targets.end()),
								preparedTargets,
								status))
	{
		m_PendingLocalPreview.reset();
		status = "Preview Effect preparation rejected: " + status;
		return false;
	}

	const auto preparation = CEffectPresentationService::Get_ProductCuePreparationProbe(preparedTargets);

	if (!preparedTargets.empty() &&
		(preparation.iFailedCount || preparation.iUnavailableCount || !preparation.strBlockingFailure.empty()))
	{
		m_PendingLocalPreview.reset();
		status = "Preview Effect preparation failed: " + preparation.strBlockingFailure;

		for (const auto& id : preparedTargets)
		{
			const auto failure = CEffectPresentationService::Get_ProductCuePreparationFailure(id);

			if (!failure.empty())
			{
				status += " " + id + ": " + failure;
			}
		}

		return false;
	}

	if (!preparedTargets.empty() && (!preparation.bCatalogRevisionCurrent || !preparation.bSettled ||
									 preparation.iPreparedCount != preparedTargets.size()))
	{
		PENDING_LOCAL_PREVIEW pending;
		pending.patternId = Pattern.strPatternId;
		pending.effectIds = std::move(preparedTargets);
		// 보존한 저장 view의 generation은 0이므로 더 새로운 live draft generation과 비교하지 않는다.
		pending.draftGeneration = &Pattern == Find_SelectedPattern()
									  ? 0u
									  : (m_pBalanceTool ? m_pBalanceTool->Get_ValtanDraftGeneration() : 0u);
		pending.canonicalGeneration = m_iCanonicalDisplayGeneration;
		pending.v1Revision = CEffectCatalog::Get_RuntimeRevision();
		pending.v2Revision = CEffectV2Catalog::Get().Get_Revision();
		pending.path = m_ePreviewPath;
		m_PendingLocalPreview = std::move(pending);
		status = "Preparing Preview Effects " + std::to_string(preparation.iPreparedCount) + "/" +
				 std::to_string(m_PendingLocalPreview->effectIds.size()) + "; playback starts when ready.";
		return false;
	}

	m_PendingLocalPreview.reset();
	Ensure_TimelineCache(&Pattern);

	if (!m_pAnimationTool->Play_ValtanCompositionDraftPattern(
			Pattern,
			m_ePreviewPath,
			status,
			m_iTimelineDurationMs,
			m_bCombatObjectSoundsReady ? &m_CombatObjectSounds : nullptr))
	{
		return false;
	}
#ifdef _DEBUG
	if (auto* arena = CLevel_ValtanArena::Get_Active();
		arena && !arena->Debug_PrepareActionWorkbenchDestruction(Pattern, status))
	{
		string stopped;

		m_pAnimationTool->Stop_ValtanCompositionPattern(stopped);
		return false;
	}
#endif
	m_iPreviewDraftGeneration = nullptr == m_pBalanceTool ? 0u : m_pBalanceTool->Get_ValtanDraftGeneration();
	m_eStagedPreviewPath = m_ePreviewPath;
	m_bPreviewOwnerClaimRequested = true;

	return true;
}

//Timeline/Preview pane이 서버 소유자의 읽기 모델을 관측한다. 별도 시계나 명령을 만들지 않고
//현재 표시된 Stage 행의 시작 ms에 승인된 Stage 경과 ms를 더한다. 스크롤·확대는 이 관측을 막지 않는다.
// 호출 위치 · CValtanActionWorkbench::Render_Preview
void CValtanActionWorkbench::Synchronize_ServerPatternPlayback(const VALTAN_PATTERN_VIEW* const pPattern)
{
	const CLevel_ValtanArena* const pArena = CLevel_ValtanArena::Get_Active();
	const CNetworkManager& Network = CNetworkManager::Get();

	if (!pPattern || !m_pValtanBossTool || !pArena || !Network.Is_Connected() ||
		m_strSelectedPatternId != pPattern->strPatternId || m_strTimelineCachePatternId != pPattern->strPatternId)
	{
		return;
	}

	const HUD_BOSS_STATE& Boss = CCombatHUDViewModel::Get().Get_Boss();

	const VALTAN_PATTERN_TEST_SNAPSHOT& Test = CValtanPatternTestService::Get().Get_Snapshot();

	const VALTAN_PATTERN_FLOW_SNAPSHOT& Flow = CValtanPatternFlowService::Get().Get_Snapshot();

	const uint64_t iWorldGeneration = Network.Get_WorldInboundGeneration();
	const bool_t bTestMatches =
		Test.eState == VALTAN_PATTERN_TEST_STATE::ACTIVE && Test.iWorldInboundGeneration == iWorldGeneration &&
		Test.strPatternId == Boss.strPatternId && Test.iObservedPatternSequence == Boss.iPatternSequence &&
		Test.PinnedDefinitionRevision == Boss.PinnedDefinitionRevision;
	const bool_t bFlowMatches =
		Flow.eState == VALTAN_PATTERN_FLOW_STATE::ACTIVE && Flow.iWorldInboundGeneration == iWorldGeneration &&
		Flow.strCurrentPatternId == Boss.strPatternId && Flow.iPatternSequence == Boss.iPatternSequence &&
		Flow.PinnedDefinitionRevision == Boss.PinnedDefinitionRevision;

	if (!Boss.isValid || 0u == Boss.iPatternSequence || Boss.strPatternId != pPattern->strPatternId ||
		(!bTestMatches && !bFlowMatches) || !Boss.PinnedDefinitionRevision.Is_Valid() ||
		!Network.Is_PresentationRevisionAvailable(Boss.PinnedDefinitionRevision))
	{
		return;
	}

	const CEncounterPatternReference* const pTiming =
		m_pValtanBossTool->Get_PatternTimingReference(Boss.PinnedDefinitionRevision);

	if (!pTiming)
	{
		return;
	}

	const CEncounterPatternReference& Timing = *pTiming;
	const ENCOUNTER_PATTERN_REFERENCE* const pPublished = Timing.Find_Pattern(Boss.strPatternId);

	// 판단 1. Boss.iPatternStageIndex를 pPublished->stages의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (!Timing.Is_Ready() || 0u == Timing.Get_FixedTickHz() || !pPublished ||
		Boss.iPatternStageIndex >= pPublished->stages.size())
	{
		return;
	}

	const ENCOUNTER_STAGE_REFERENCE& LiveStage = pPublished->stages[Boss.iPatternStageIndex];

	if (LiveStage.actionId != Boss.strActionId)
	{
		return;
	}

	//Flow 순서/HP나 다른 패턴의 편집으로 관측을 막지 않는다. 보이는 경로의 Stage timing만
	//게시 본문과 대조하여 미게시 길이를 실제 Server 시각처럼 표시하는 것을 방지한다.
	const TIMELINE_ITEM* pLiveRow = nullptr;
	uint64_t iExpectedStartMs = 0u;

	for (const TIMELINE_ITEM& Row : m_TimelineItems)
	{
		if (Row.eLane != TIMELINE_LANE::STAGE)
		{
			continue;
		}

		const auto Saved = std::find_if(
			pPublished->stages.begin(),
			pPublished->stages.end(),
			[&Row](const ENCOUNTER_STAGE_REFERENCE& Stage)
			{
				return Stage.stageId == Row.strStageId;
			});
		const auto Displayed = std::find_if(
			pPattern->Stages.begin(),
			pPattern->Stages.end(),
			[&Row](const VALTAN_STAGE_VIEW& Stage)
			{
				return Stage.strStageId == Row.strStageId;
			});

		if (Row.strPatternId != pPattern->strPatternId || Saved == pPublished->stages.end() ||
			Displayed == pPattern->Stages.end() || Displayed->strActionId != Saved->actionId ||
			Row.iStartMs != iExpectedStartMs || Row.iEndMs < Row.iStartMs ||
			Row.iEndMs - Row.iStartMs != Saved->iDurationMs)
		{
			return;
		}

		iExpectedStartMs += Saved->iDurationMs;

		if (Row.strStageId == LiveStage.stageId)
		{
			pLiveRow = &Row;
		}
	}

	// 판단 2. Counter/벽 충돌 등의 실제 분기가 현재 표시 경로 밖이면 선택과 기존 커서를 보존한다.
	if (!pLiveRow)
	{
		return;
	}

	const uint32_t iArenaTick = pArena->Get_PresentationServerTick();
	const uint32_t iServerTick =
		CActionPresentationTimeline::Is_ForwardTick(iArenaTick, Boss.iServerTick) ? iArenaTick : Boss.iServerTick;
	float fAgeSeconds = 0.f;

	if (!CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
			iServerTick,
			Boss.iActionStartTick,
			static_cast<float>(Timing.Get_FixedTickHz()),
			fAgeSeconds))
	{
		return;
	}

	const uint64_t iElapsedMs = static_cast<uint64_t>(
		(std::min)(static_cast<double>(fAgeSeconds) * 1000.0, static_cast<double>(LiveStage.iDurationMs)));

	m_iPlayheadMs = static_cast<uint32_t>((std::min)(static_cast<uint64_t>(pLiveRow->iStartMs) + iElapsedMs,
													 static_cast<uint64_t>(m_iTimelineDurationMs)));
}

//Boss Tool의 Play Selected Pattern과 같은 저장 Pattern 명령을 전달한다.
//편집 draft의 admission·게시 표시 cache로 재생을 막지 않고, 공용 명령이 현재 Product·Sound·Server revision을 검증한다.
//미저장 draft는 이 호출에서 저장하거나 전송하지 않으며, 거부되면 기존 preview와 편집 상태를 유지한다.
bool_t CValtanActionWorkbench::Play_ServerVerification(const VALTAN_PATTERN_VIEW& Pattern, string& status)
{
	if (IsValtanServerPlaybackBusy(m_pValtanBossTool))
	{
		status = "Another Server Pattern or preparation owns playback.";
		return false;
	}

	auto* const app = CClientDeveloperTools::Get().Find_PlaybackCommands();

	// 판단 1. app의 멤버 Debug_SelectCompletePlayPattern에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == app)
	{
		status = "Server-exact Pattern verification owner is unavailable.";
		return false;
	}

	if (!app->Debug_SelectCompletePlayPattern(Pattern.strPatternId))
	{
		status = "The selected Pattern is absent from the Server-admitted verification inventory.";
		return false;
	}

	return app->Debug_CompletePlaySelected(status);
}

// 직접 호출 · CValtanActionWorkbench::Delete_SelectedTimelineBox(ValtanActionWorkbench.cpp)
void CValtanActionWorkbench::Refresh_EffectV2LocalPreviewAfterMutation(
	const VALTAN_PATTERN_VIEW* const pPattern, string& strInOutStatus)
{
	const CAnimation_Tool::COMPOSITION_PREVIEW_STATE Preview =
		nullptr == m_pAnimationTool ? CAnimation_Tool::COMPOSITION_PREVIEW_STATE{}
									: m_pAnimationTool->Get_ValtanCompositionPreviewState();
	const bool_t bRestartLocalClone =
		nullptr != pPattern && Preview.bPlaying && Preview.strPatternId == pPattern->strPatternId;

	if (bRestartLocalClone)
	{
		string StopStatus;

		m_pAnimationTool->Stop_ValtanCompositionPattern(StopStatus);
	}

	Invalidate_TimelineCache();

	const string ResourceStatus = strInOutStatus;

	if (!bRestartLocalClone)
	{
		strInOutStatus =
			ResourceStatus +
			" Local V2 draft restaged; the next Arena Clone Play reads it. Use Save to commit it with Pattern and Sound.";
		return;
	}

	string PreviewStatus;
	const uint32_t iRestorePositionMs = (std::min)(Preview.iPositionMs, m_iTimelineDurationMs);

	// 판단 1. V2 초안 변경 뒤 현재 재생 위치·pause를 값으로 보관하고 기존 preview 경로를 다시 요청한다.
	// 실패 진단은 초안 보존과 재생 재시작 실패를 구분한다.
	if (!Seek_EffectivePreview(*pPattern, iRestorePositionMs, Preview.bPaused, PreviewStatus))
	{
		if (m_PendingLocalPreview)
		{
			strInOutStatus = ResourceStatus + " " + PreviewStatus;
			return;
		}

		strInOutStatus = ResourceStatus + " V2 draft was preserved, but Arena Clone restart failed: " + PreviewStatus +
						 " Saved data is unchanged until Save succeeds.";
		return;
	}

	m_iPlayheadMs = iRestorePositionMs;
	strInOutStatus =
		ResourceStatus +
		" Local V2 draft was restaged and the Arena Clone was restarted at the same timeline position. Use Save to commit every owner together.";
}

// 직접 호출 · CValtanActionWorkbench::Append_EffectResourceAtPatternEnd(ValtanActionWorkbench.cpp)
void CValtanActionWorkbench::Refresh_PatternLocalPreviewAfterMutation(
	const VALTAN_PATTERN_VIEW* const pPattern, string& strInOutStatus)
{
	const CAnimation_Tool::COMPOSITION_PREVIEW_STATE Preview =
		nullptr == m_pAnimationTool ? CAnimation_Tool::COMPOSITION_PREVIEW_STATE{}
									: m_pAnimationTool->Get_ValtanCompositionPreviewState();
	const bool_t bRestartLocalClone =
		nullptr != pPattern && Preview.bPlaying && Preview.strPatternId == pPattern->strPatternId;

	Invalidate_TimelineCache();

	const string MutationStatus = strInOutStatus;

	if (!bRestartLocalClone)
	{
		strInOutStatus =
			MutationStatus +
			" The next Arena Clone Play Preview reads this Pattern draft; Save commits it to the physical Pattern JSON.";
		return;
	}

	VALTAN_PATTERN_VIEW EffectivePattern;
	string EffectiveStatus;

	// 판단 1. Pattern 변경 뒤 BalanceTool의 유효 초안을 다시 조립해 현재 preview 위치를 복원한다.
	// 저장 파일 반영은 이 함수의 책임이 아니다.
	if (nullptr == m_pBalanceTool ||
		!m_pBalanceTool->Get_ValtanPatternDraft(pPattern->strPatternId, EffectivePattern, EffectiveStatus))
	{
		strInOutStatus =
			MutationStatus +
			" Pattern draft was preserved, but the effective Pattern could not be assembled for Arena Clone restage: " +
			EffectiveStatus + " Use Play Preview to retry.";
		return;
	}

	string StopStatus;

	m_pAnimationTool->Stop_ValtanCompositionPattern(StopStatus);
	string PreviewStatus;
	const uint32_t iRestorePositionMs = (std::min)(Preview.iPositionMs, m_iTimelineDurationMs);

	if (!Seek_EffectivePreview(EffectivePattern, iRestorePositionMs, Preview.bPaused, PreviewStatus))
	{
		if (m_PendingLocalPreview)
		{
			strInOutStatus = MutationStatus + " " + PreviewStatus;
			return;
		}

		strInOutStatus = MutationStatus +
						 " Pattern draft was preserved, but Arena Clone restart failed: " + PreviewStatus +
						 " Use Play Preview to retry; saved data is unchanged until Save succeeds.";
		return;
	}

	m_iPlayheadMs = iRestorePositionMs;
	strInOutStatus =
		MutationStatus +
		" The Pattern draft was restaged and Arena Clone resumed at the same timeline position. Use Save to commit the physical Pattern JSON.";
}

// 상위 화면이 preview 소유권 요청을 한 번 소비한다. 요청 flag만 비우고 preview 객체의 수명을 이 함수에서 변경하지 않는다.
bool_t CValtanActionWorkbench::Consume_PreviewOwnerClaimRequest()
{
	const bool_t bRequested = m_bPreviewOwnerClaimRequested;

	m_bPreviewOwnerClaimRequested = false;

	return bRequested;
}

bool_t CValtanActionWorkbench::Set_PlayheadMs(const uint32_t iPlayheadMs)
{
	// 판단 1. 현재 직접 호출 지점은 확인되지 않았다. iPlayheadMs를 현재 타임라인 길이 안으로 제한하고 선택
	// Pattern의 정지 preview를 요청한다. cursor는 멤버에 저장하고 seek 성공 여부를 반환한다.
	if (IsValtanServerPlaybackBusy(m_pValtanBossTool))
	{
		return false;
	}

	m_iPlayheadMs = (std::min)(iPlayheadMs, m_iTimelineDurationMs);

	const VALTAN_PATTERN_VIEW* const pPattern = Find_SelectedPattern();

	if (nullptr == pPattern || nullptr == m_pAnimationTool || !Can_MutateValtanView(m_eAdmission))
	{
		return false;
	}

	string Status;
	const bool_t bSought = Seek_EffectivePreview(*pPattern, m_iPlayheadMs, true, Status);

	m_strStatus = std::move(Status);

	return bSought;
}

// preview의 재생 상태와 transport 입력을 표시한다. ImGui 범위와 명령 순서는 유지하며 pose·Effect 실행은 기존 Animation Tool 소유자에 요청한다.
// 직접 호출 · CValtanActionWorkbench::Render_PreviewTransport(ValtanActionWorkbench.cpp)
void CValtanActionWorkbench::Render_Preview(
	const VALTAN_PATTERN_VIEW* const pPattern,
	const bool_t bLocalPreviewAdmitted,
	const bool_t bServerVerificationAdmitted)
{
	ImGui::SeparatorText("Server-Exact Pattern Verification");
	ImGui::TextWrapped(
		"Same as Valtan Boss Tool: Play Selected Pattern (Keep Arena). Runs the saved Server Pattern from its first Stage, resets only the boss replay state, and keeps the current arena.");

	const bool_t bSaveJobBlocking = m_pBalanceTool && (m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() ||
													   m_pBalanceTool->Is_ServerRuntimeSetPublishRunning());

	ImGui::BeginDisabled(
		nullptr == pPattern || nullptr == m_pValtanBossTool || bSaveJobBlocking ||
		IsValtanServerPlaybackBusy(m_pValtanBossTool));

	// 판단 1. ‘Play Pattern’에 선택 입력이 들어온 프레임에만 Play_ServerVerification을 호출한다.
	if (ImGui::Button("Play Pattern##PreviewPanel"))
	{
		string Status;
		(void)Play_ServerVerification(*pPattern, Status);
		m_strStatus = std::move(Status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	Render_EditHistoryButtons("PreviewHistory");

	if (!bServerVerificationAdmitted || !m_bProductSourceReady || m_bAuthoringDraftDirty ||
		m_bPatternSoundDependencyDirty || m_CombatObjectSounds.bDraftDirty ||
		CEffectV2Catalog::Get().Has_BossValtanBindingDraft())
	{
		ImGui::TextDisabled(
			"Play Pattern checks the saved Server Pattern when pressed and preserves local drafts. Use Save & Publish to change the Server Pattern.");
	}

	ImGui::SeparatorText("Local Timeline Editing Preview");

	if (!m_strCinematicPreviewStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strCinematicPreviewStatus.c_str());
	}

	ImGui::TextDisabled(
		"This transport supports pause, seek and unsaved draft inspection. It is not Server verification; its clone uses the canonical arena boss transform instead of the player position.");
	CAnimation_Tool::COMPOSITION_PREVIEW_STATE Preview;

	// 판단 2. m_pAnimationTool의 참조를 얻은 경우에만 멤버 Set_ValtanCompositionLoop에 접근한다.
	if (nullptr != m_pAnimationTool)
	{
		if (bLocalPreviewAdmitted)
		{
			m_pAnimationTool->Set_ValtanCompositionLoop(m_bLoopPreview);
		}

		Preview = m_pAnimationTool->Get_ValtanCompositionPreviewState();
	}

	const bool_t bServerPlayback = IsValtanServerPlaybackBusy(m_pValtanBossTool);
	const bool_t bSourcePreview = !bServerPlayback && Preview.bSourceSequencePlaying;

	Synchronize_ServerPatternPlayback(pPattern);

	const bool_t bTransportReady = nullptr != m_pAnimationTool && !IsValtanServerPlaybackBusy(m_pValtanBossTool) &&
								   bLocalPreviewAdmitted && (bSourcePreview || nullptr != pPattern);

	ImGui::TextColored(
		Preview.bModelReady ? ImVec4(0.35f, 0.86f, 0.45f, 1.f) : ImVec4(1.f, 0.72f, 0.24f, 1.f),
		"Dedicated Valtan Model View: %s",
		Preview.bModelReady ? "READY" : "DATA-ONLY");
	ImGui::TextDisabled(
		"The game viewport remains the real preview surface; this panel owns only typed transport and selection.");
	ImGui::TextColored(
		m_bPreviewOwnerActive ? ImVec4(0.35f, 0.86f, 0.45f, 1.f) : ImVec4(1.f, 0.72f, 0.24f, 1.f),
		"Viewport preview owner: %s",
		m_bPreviewOwnerActive ? "ACTIVE" : (m_bPreviewOwnerClaimRequested ? "CLAIM PENDING" : "INACTIVE"));
	ImGui::SameLine();
	ImGui::BeginDisabled(m_bPreviewOwnerActive || m_bPreviewOwnerClaimRequested);

	if (ImGui::Button("Claim Preview Owner"))
	{
		m_bPreviewOwnerClaimRequested = true;
	}

	ImGui::EndDisabled();

	if (!m_bPreviewOwnerActive)
	{
		ImGui::TextDisabled(
			"Effect/Camera/Animation deep-links transfer viewport input. Claim it here before using Workbench transport again.");
	}

	ImGui::TextColored(
		ImVec4(0.35f, 0.86f, 0.45f, 1.f),
		"LIVE transport: effective Animation slots + collider mirror + V1 Effect cue timing/yaw + Product V2 stage bindings.");
	ImGui::TextDisabled(
		"Preview samples Animation, Effects, Sound, Camera and object lifetimes on the selected Stage path. Preview Outcome selects conditional Logic results; live collisions, player decisions and damage run in Play Pattern.");
	int32_t iPreviewPath = static_cast<int32_t>(m_ePreviewPath);
	ImGui::SetNextItemWidth(260.f);
	ImGui::BeginDisabled(bServerPlayback);

	if (ImGui::Combo(
			"Preview Outcome",
			&iPreviewPath,
			"Normal / Timeout\0Counter Hit -> Groggy\0Wall Contact -> Groggy\0Wall Contact -> Part Break\0Capture Success -> Throw\0"))
	{
		if (Preview.bPlaying && nullptr != m_pAnimationTool)
		{
			string StopStatus;

			m_pAnimationTool->Stop_ValtanCompositionPattern(StopStatus);
		}

		m_ePreviewPath = static_cast<VALTAN_PATTERN_PREVIEW_PATH>(iPreviewPath);
		m_iPreviewDraftGeneration = 0u;
		m_iPlayheadMs = 0u;
		Invalidate_TimelineCache();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled("%s", PreviewPathLabel(m_ePreviewPath));

	ImGui::BeginDisabled(nullptr == m_pAnimationTool || bServerPlayback || !bLocalPreviewAdmitted);

	if (ImGui::Button("Stage Valtan Model View"))
	{
		string Status;
		(void)m_pAnimationTool->Stage_ValtanCompositionPreview(Status);
		m_strStatus = std::move(Status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!bTransportReady);

	if (ImGui::Button(Preview.bPlaying && !Preview.bPaused ? "Pause Preview" : "Play Preview"))
	{
		string Status;

		if (bSourcePreview)
		{
			const uint32_t position =
				Preview.bPaused && Preview.iPositionMs >= Preview.iDurationMs ? 0u : Preview.iPositionMs;

			(void)m_pAnimationTool->Seek_ValtanCompositionSourceSequence(position, !Preview.bPaused, Status);
		}
		else if (Preview.bPlaying)
		{
			(void)Seek_EffectivePreview(*pPattern, Preview.iPositionMs, !Preview.bPaused, Status);
		}
		else
		{
			(void)Seek_EffectivePreview(
				*pPattern,
				m_iPlayheadMs >= m_iTimelineDurationMs ? 0u : m_iPlayheadMs,
				false,
				Status);
		}

		m_strStatus = std::move(Status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	/* Stop은 이미 실행 중인 local preview를 종료하는 조작이다.
	   승인 상태가 STALE_PRESERVED로 바뀌어도 이 종료 조작은 계속 허용한다. */
	ImGui::BeginDisabled(
		nullptr == m_pAnimationTool || bServerPlayback || (!Preview.bPlaying && !m_PendingLocalPreview));

	if (ImGui::Button("Reset##PreviewPanel"))
	{
		m_PendingLocalPreview.reset();
		string Status;

		m_pAnimationTool->Stop_ValtanCompositionPattern(Status);
		m_iPlayheadMs = 0u;
		m_iPreviewDraftGeneration = 0u;
		m_strStatus = std::move(Status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!bTransportReady);

	if (ImGui::Button("Restart Local Timeline"))
	{
		string Status;

		if (bSourcePreview)
		{
			(void)m_pAnimationTool->Seek_ValtanCompositionSourceSequence(0u, false, Status);
		}
		else
		{
			(void)Play_EffectivePreview(*pPattern, Status);
		}

		m_strStatus = std::move(Status);
	}

	ImGui::EndDisabled();

	if (!m_strStatus.empty())
	{
		ImGui::TextWrapped("Preview status: %s", m_strStatus.c_str());
	}

	if (m_pAnimationTool)
	{
		Preview = m_pAnimationTool->Get_ValtanCompositionPreviewState();
	}

	if (!bServerPlayback && Preview.bPlaying &&
		(Preview.bSourceSequencePlaying ||
		 (Preview.strPatternId == m_strSelectedPatternId && m_eStagedPreviewPath == m_ePreviewPath)))
	{
		m_iPlayheadMs = Preview.iPositionMs;
	}

	const uint32_t iDurationMs = (std::max)(bSourcePreview ? Preview.iDurationMs : m_iTimelineDurationMs, 1u);
	int32_t iPlayhead = static_cast<int32_t>((std::min)(m_iPlayheadMs, static_cast<uint32_t>(INT32_MAX)));
	const int32_t iMaximum = static_cast<int32_t>((std::min)(iDurationMs, static_cast<uint32_t>(INT32_MAX)));
	ImGui::SetNextItemWidth(-1.f);
	ImGui::BeginDisabled(bServerPlayback);

	if (ImGui::SliderInt("##CompositionPlayhead", &iPlayhead, 0, iMaximum, "%d ms", ImGuiSliderFlags_AlwaysClamp))
	{
		m_iPlayheadMs = static_cast<uint32_t>((std::max)(iPlayhead, 0));

		if (bTransportReady && Preview.bModelReady)
		{
			string Status;

			if (bSourcePreview)
			{
				(void)m_pAnimationTool->Seek_ValtanCompositionSourceSequence(m_iPlayheadMs, true, Status);
			}
			else
			{
				(void)Seek_EffectivePreview(*pPattern, m_iPlayheadMs, true, Status);
			}

			m_strStatus = std::move(Status);
		}
	}

	ImGui::EndDisabled();
	ImGui::Text("%u / %u ms", m_iPlayheadMs, iDurationMs);
	ImGui::SameLine();
	ImGui::BeginDisabled(nullptr == m_pAnimationTool || !bLocalPreviewAdmitted);

	if (ImGui::Checkbox("Loop Preview", &m_bLoopPreview) && nullptr != m_pAnimationTool)
	{
		m_pAnimationTool->Set_ValtanCompositionLoop(m_bLoopPreview);
	}

	ImGui::EndDisabled();

	if (!Preview.strStatus.empty())
	{
		ImGui::TextWrapped("Preview: %s", Preview.strStatus.c_str());
	}
}
NS_END
