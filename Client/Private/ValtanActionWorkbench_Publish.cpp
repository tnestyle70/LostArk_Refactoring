// 발탄 워크벤치의 저장 요청부터 owner별 결과 수락과 게시 재시도까지 같은 revision을 추적한다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "ValtanActionWorkbench.h"
#include "ValtanActionWorkbench_EditSupport.h"
#include "BalanceTool.h"
#include "EffectV2_Catalog.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "ValtanBossTool.h"
#include "ValtanPatternFlowService.h"

using namespace Client::ValtanWorkbenchDetail;

NS_BEGIN(Client)
// 패턴 사운드 초안이 저장된 기준과 달라졌는지 검사한다.
bool_t CValtanActionWorkbench::Is_PatternSoundDraftDirty(string& strOutStatus) const
{
	// 판단 1. m_pAnimationTool의 멤버 Get_ValtanCompositionPatternSoundDraft에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pAnimationTool)
	{
		strOutStatus = "Pattern Sound owner is unavailable.";
		return false;
	}

	bool_t bDirty = false;
	(void)m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(bDirty, strOutStatus);

	return bDirty;
}

// 하나 이상의 조합·연출 초안에 아직 저장하지 않은 변경이 있는지 검사한다.
bool_t CValtanActionWorkbench::Has_UnsavedCompositionDrafts(string& strOutStatus) const
{
	vector<string> DirtyOwners;

	if (nullptr != m_pBalanceTool && m_pBalanceTool->Is_ValtanDraftDirty())
	{
		DirtyOwners.emplace_back("Pattern / Balance");
	}

	string SoundStatus;

	if (Is_PatternSoundDraftDirty(SoundStatus))
	{
		DirtyOwners.emplace_back("Pattern Sound");
	}

	if (m_CombatObjectSounds.bDraftDirty)
	{
		DirtyOwners.emplace_back("Object Sound");
	}

	if (CEffectV2Catalog::Get().Has_BossValtanBindingDraft())
	{
		DirtyOwners.emplace_back("Effect V2");
	}

	// 판단 1. DirtyOwners에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (DirtyOwners.empty())
	{
		strOutStatus.clear();
		return false;
	}

	strOutStatus = "Unsaved owners:";

	for (const string& Owner : DirtyOwners)
	{
		strOutStatus += " " + Owner + ";";
	}

	if (!SoundStatus.empty())
	{
		strOutStatus += " " + SoundStatus;
	}

	return true;
}

bool_t CValtanActionWorkbench::Discard_CompositionDraftsAndReload()
{
	if (nullptr != m_pBalanceTool &&
		(m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning()))
	{
		m_strStatus =
			"Composition discard is blocked until the exact Save/publish receipt is terminal; every draft was preserved.";
		return false;
	}

	// 판단 1. m_pBalanceTool의 멤버 Is_ValtanDraftDirty에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pBalanceTool || nullptr == m_pAnimationTool)
	{
		m_strStatus =
			"Pattern switch discard requires the Pattern and Pattern Sound typed owners; the current selection was preserved.";
		return false;
	}

	const bool_t bDiscardObjectSound = m_CombatObjectSounds.bDraftDirty;
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT stagedObjectSounds;

	if (bDiscardObjectSound &&
		!CValtanCombatObjectSoundCueDocument::Load_Source(stagedObjectSounds, m_strCombatObjectSoundStatus))
	{
		m_strStatus = "Object Sound discard/reload rejected; drafts preserved. " + m_strCombatObjectSoundStatus;
		return false;
	}

	const bool_t bDiscardBalance = m_pBalanceTool->Is_ValtanDraftDirty();
	string SoundStatus;
	const bool_t bDiscardSound = Is_PatternSoundDraftDirty(SoundStatus);
	const bool_t bDiscardEffectV2 = CEffectV2Catalog::Get().Has_BossValtanBindingDraft();

	/* Sound generation 소유권은 변경을 허용할지 먼저 판단하는 공통 조건이다.
	   어느 소유 도구든 draft를 폐기하기 전에 검사해 실행 중인 Server occurrence 때문에 일부만 폐기된 탐색 이동을 줄인다. */
	if (bDiscardSound && !m_pAnimationTool->Can_CommitValtanCompositionPatternSoundGeneration(SoundStatus))
	{
		m_strStatus =
			"Pattern switch discard is pinned by the active Pattern Sound generation; the current selection and drafts were preserved. " +
			SoundStatus;
		return false;
	}

	string DiscardStatus;

	if (bDiscardBalance && !m_pBalanceTool->Discard_ValtanCompositionDraftAndReload(DiscardStatus))
	{
		m_strStatus =
			"Pattern switch could not discard/reload the Balance owner; the current selection was preserved. " +
			DiscardStatus;
		return false;
	}

	if (bDiscardSound && !m_pAnimationTool->Discard_ValtanCompositionPatternSoundDraftAndReload(DiscardStatus))
	{
		m_strStatus =
			"Pattern switch could not discard/reload the Pattern Sound owner; the current selection was preserved. " +
			DiscardStatus;
		return false;
	}

	if (bDiscardEffectV2 && !CEffectV2Catalog::Get().Discard_BossValtanBindingDraftAndReload(DiscardStatus))
	{
		m_strStatus =
			"Pattern switch could not discard/reload the Effect V2 owner; the current selection was preserved. " +
			DiscardStatus;
		return false;
	}

	if (bDiscardObjectSound)
	{
		m_CombatObjectSounds = std::move(stagedObjectSounds);
	}

	if (!Reload_Canonical())
	{
		m_strStatus =
			"Composition drafts were explicitly discarded, but canonical reload failed; the current stable Pattern selection was preserved. " +
			m_strStatus;
		return false;
	}

	m_strStatus = "Discarded every listed Composition owner draft and reloaded the canonical Pattern graph.";

	return true;
}

void CValtanActionWorkbench::Resolve_PendingPatternSelection()
{
	if (!m_PendingPatternSelection.has_value() ||
		PENDING_PATTERN_SELECTION_DECISION::NONE == m_ePendingPatternSelectionDecision)
	{
		return;
	}

	const PENDING_PATTERN_SELECTION Pending = *m_PendingPatternSelection;
	const PENDING_PATTERN_SELECTION_DECISION Decision = m_ePendingPatternSelectionDecision;

	m_ePendingPatternSelectionDecision = PENDING_PATTERN_SELECTION_DECISION::NONE;

	const string strCurrentPatternId = m_strSelectedPatternId;
	const auto PreservePendingFailure = [this, &Pending, &strCurrentPatternId](string Failure)
	{
		m_bPendingPatternSelectionModalRequested = true;
		m_strStatus = "Pattern switch failed; current Pattern " + strCurrentPatternId + " and requested Pattern " +
					  Pending.strPatternId + " remain selected/pending. " + Failure;
	};

	string CompletionPrefix;

	if (PENDING_PATTERN_SELECTION_DECISION::SAVE_AND_SELECT == Decision)
	{
		const bool_t bSaveStarted = Save_Reload();

		m_strPatternSaveStatus = m_strStatus;

		if (!bSaveStarted)
		{
			m_bPatternSaveSucceeded = false;
			m_bPatternSaveResultAvailable = true;
			PreservePendingFailure(m_strPatternSaveStatus);
			return;
		}

		if (0u != m_Publish.jobId)
		{
			/* 선택 이동은 process 실행 성공이 아니라 정확한 작업의 최종 완료 결과에서 이어진다.
			   소유 도구의 수락과 canonical 재로드가 다음 프레임에 끝날 때까지 두 stable ID를 고정한다. */
			m_Publish.selectAfterSave = true;
			m_bPatternSaveResultAvailable = false;
			return;
		}

		CompletionPrefix = "No Composition owner remained dirty; switched to Pattern ";
	}
	else if (PENDING_PATTERN_SELECTION_DECISION::DISCARD_AND_SELECT == Decision)
	{
		if (!Discard_CompositionDraftsAndReload())
		{
			PreservePendingFailure(m_strStatus);
			return;
		}

		CompletionPrefix = "Discarded the listed drafts and switched to Pattern ";
	}
	else
	{
		CompletionPrefix = "Selected Pattern ";
	}

	// 판단 1. 저장이나 폐기 뒤에는 패턴 목록이 달라질 수 있다.
	// 대기할 때 기록한 패턴·단계 ID로 대상을 다시 찾은 다음에만 현재 선택을 바꾼다.
	const VALTAN_PATTERN_VIEW* const pTarget = Find_PatternById(Pending.strPatternId);
	const VALTAN_STAGE_VIEW* pTargetStage = nullptr;

	if (nullptr != pTarget && !Pending.strStageId.empty())
	{
		const auto FoundStage = std::find_if(
			pTarget->Stages.begin(),
			pTarget->Stages.end(),
			[&Pending](const VALTAN_STAGE_VIEW& Stage)
			{
				return Stage.strStageId == Pending.strStageId;
			});

		if (pTarget->Stages.end() != FoundStage)
		{
			pTargetStage = &*FoundStage;
		}
	}

	if (nullptr == pTarget || (!Pending.strStageId.empty() && nullptr == pTargetStage))
	{
		if (PENDING_PATTERN_SELECTION_DECISION::SELECT == Decision)
		{
			m_PendingPatternSelection.reset();
			m_strStatus = "Pattern switch rejected a stale requested stable ID; the current selection was preserved: " +
						  Pending.strPatternId + (Pending.strStageId.empty() ? string{} : "/" + Pending.strStageId) +
						  ".";
		}
		else
		{
			PreservePendingFailure("The requested stable ID was not present after canonical reload.");
		}

		return;
	}

	if (Pending.bOpenSequencer)
	{
		if (m_pAnimationTool)
		{
			string StopStatus;

			m_pAnimationTool->Stop_ValtanCompositionPattern(StopStatus);
		}

		m_bSequencerWindowVisible = true;
	}

	Select_Pattern(*pTarget);

	if (nullptr != pTargetStage)
	{
		Select_Stage(*pTarget, *pTargetStage, Pending.eDetailOwner, Pending.strStableId);
	}

	m_PendingPatternSelection.reset();
	m_bPendingPatternSelectionModalRequested = false;
	m_strStatus = CompletionPrefix + Pending.strPatternId +
				  (Pending.strStageId.empty() ? string{} : " / Stage " + Pending.strStageId) + ".";
}

// 수동 단계 구조 변경에 필요한 애니메이션·밸런스 도구와 음향 의존성을 검사하고 충족하지 못한 이유를 출력한다.
bool_t CValtanActionWorkbench::Validate_ManualStageTopologySoundDependencies(
	const VALTAN_PATTERN_VIEW& CandidatePattern, string& strOutStatus) const
{
	// 판단 1. m_pAnimationTool의 멤버 Validate_ValtanCompositionPatternSoundGraphDependencies에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pAnimationTool || nullptr == m_pBalanceTool)
	{
		strOutStatus = "Manual Stage topology requires both the Pattern owner and Pattern Sound dependency owner.";
		return false;
	}

	vector<VALTAN_PATTERN_VIEW> BaselinePatterns;
	vector<VALTAN_PATTERN_VIEW> CandidatePatterns;
	const vector<const VALTAN_PATTERN_VIEW*> Patterns = Collect_CanonicalPatternsForDependencyValidation();
	BaselinePatterns.reserve(Patterns.size());
	CandidatePatterns.reserve(Patterns.size());
	bool_t bCandidateReplaced = false;

	for (const VALTAN_PATTERN_VIEW* const pPattern : Patterns)
	{
		BaselinePatterns.push_back(*pPattern);

		if (pPattern->strPatternId == CandidatePattern.strPatternId)
		{
			CandidatePatterns.push_back(CandidatePattern);
			bCandidateReplaced = true;
			continue;
		}

		VALTAN_PATTERN_VIEW Candidate = *pPattern;

		if (pPattern->bAuthoringMasterManaged &&
			!m_pBalanceTool->Get_ValtanPatternDraft(pPattern->strPatternId, Candidate, strOutStatus))
		{
			strOutStatus = "Manual Stage topology could not assemble the effective Pattern graph: " + strOutStatus;
			return false;
		}

		CandidatePatterns.push_back(std::move(Candidate));
	}

	if (!bCandidateReplaced)
	{
		strOutStatus = "Manual Stage topology candidate is not part of the admitted canonical Pattern graph.";
		return false;
	}

	if (!m_pAnimationTool->Validate_ValtanCompositionPatternSoundGraphDependencies(
			BaselinePatterns,
			CandidatePatterns,
			strOutStatus))
	{
		strOutStatus = "Manual Stage topology rejected before the gameplay draft changed: " + strOutStatus;
		return false;
	}

	return true;
}

void CValtanActionWorkbench::Update_SaveState()
{
	// 판단 1. m_pBalanceTool의 멤버 Get_ValtanSaveJobState에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBalanceTool)
	{
		return;
	}

	if (0u != m_Publish.jobId)
	{
		CBalanceTool::VALTAN_SAVE_JOB_RECEIPT Observed;
		const CBalanceTool::VALTAN_SAVE_JOB_STATE State = m_pBalanceTool->Get_ValtanSaveJobState(Observed);

		if (Observed.jobId != m_Publish.jobId)
		{
			m_bPatternSaveSucceeded = false;
			m_bPatternSaveResultAvailable = true;
			m_strPatternSaveStatus =
				"SAVE_RECEIPT_MISMATCH: the active Balance Save job no longer matches this Composition request; local drafts and selection were preserved.";
			m_strStatus = m_strPatternSaveStatus;
			return;
		}

		if (CBalanceTool::VALTAN_SAVE_JOB_STATE::RUNNING == State)
		{
			m_strPatternSaveStatus = Observed.status;
			return;
		}

		if (CBalanceTool::VALTAN_SAVE_JOB_STATE::OBSERVATION_LOST == State)
		{
			m_bPatternSaveSucceeded = false;
			m_bPatternSaveResultAvailable = true;
			m_strPatternSaveStatus = Observed.status;
			m_strStatus = Observed.status;
			return;
		}

		if (CBalanceTool::VALTAN_SAVE_JOB_STATE::IDLE == State)
		{
			m_bPatternSaveSucceeded = false;
			m_bPatternSaveResultAvailable = true;
			m_strPatternSaveStatus =
				"SAVE_RECEIPT_MISSING: Composition retained a pending job ID after the Balance owner returned to IDLE; local drafts were preserved.";
			m_strStatus = m_strPatternSaveStatus;
			return;
		}

		const bool_t bTerminalSucceeded = CBalanceTool::VALTAN_SAVE_JOB_STATE::SUCCEEDED == State;
		const bool_t bExactRevision = 64u == Observed.committedSourceRevision.size();
		string PublishableRevision;
		string RevisionStatus;
		const bool_t bExactPublishable =
			bExactRevision && m_pBalanceTool->Get_ValtanPublishSourceRevision(PublishableRevision, RevisionStatus) &&
			PublishableRevision == Observed.committedSourceRevision;

		string LocalOwnerStatus;
		bool_t bLocalOwnersAccepted = true;

		if ((bTerminalSucceeded || Observed.canonicalCommitted) && bExactRevision)
		{
			bLocalOwnersAccepted = Accept_PendingSaveOwners(LocalOwnerStatus);
		}

		CBalanceTool::VALTAN_SAVE_JOB_RECEIPT Receipt;
		string ConsumeStatus;

		if (!m_pBalanceTool->Consume_ValtanSaveJobReceipt(m_Publish.jobId, Receipt, ConsumeStatus))
		{
			m_bPatternSaveSucceeded = false;
			m_bPatternSaveResultAvailable = true;
			m_strPatternSaveStatus = ConsumeStatus;
			m_strStatus = ConsumeStatus;
			return;
		}

		m_Publish.jobId = 0u;
		bool_t bGraphsReopened = false;
		string GraphStatus;

		if (bTerminalSucceeded && bExactPublishable && bLocalOwnersAccepted)
		{
			/* Consume은 Balance 소유 도구를 IDLE로 되돌린다.
			   Save 결과가 아직 활성 상태이면 일반 읽기가 거절되므로 canonical graph 재로드는 이 경계 뒤에서 수행한다. */
			bGraphsReopened = Reload_AfterPendingSave(GraphStatus);
		}

		if ((Receipt.canonicalCommitted ||
			 (!m_Publish.sourceRevision.empty() && m_Publish.sourceRevision == Receipt.committedSourceRevision)) &&
			64u == Receipt.committedSourceRevision.size())
		{
			Mark_SourceCommitted(Receipt.committedSourceRevision);
		}

		if (!bTerminalSucceeded || !bExactPublishable)
		{
			m_bPatternSaveSucceeded = false;
			m_bPatternSaveResultAvailable = true;
			m_Publish.phase =
				Receipt.canonicalCommitted ? VALTAN_POST_SAVE_STATE::APPLY_FAILED : VALTAN_POST_SAVE_STATE::IDLE;
			m_Publish.applyStatus = Receipt.status;

			if (!bExactPublishable && bExactRevision)
			{
				m_Publish.applyStatus +=
					" STALE_REVISION: the terminal Save receipt is not the current durable publish source. " +
					RevisionStatus;
			}

			if (!LocalOwnerStatus.empty())
			{
				m_Publish.applyStatus += " " + LocalOwnerStatus;
			}

			m_strPatternSaveStatus = m_Publish.applyStatus;
			m_strStatus = m_strPatternSaveStatus;

			if (!Receipt.canonicalCommitted)
			{
				Clear_PendingSaveOwnerReceipt();
			}

			if (m_Publish.selectAfterSave)
			{
				m_Publish.selectAfterSave = false;
				m_bPendingPatternSelectionModalRequested = true;
			}

			m_Publish.publishRuntime = false;
			return;
		}

		m_Publish.applyStatus = Receipt.status;

		if (!LocalOwnerStatus.empty())
		{
			m_Publish.applyStatus += " " + LocalOwnerStatus;
		}

		if (!GraphStatus.empty())
		{
			m_Publish.applyStatus += " " + GraphStatus;
		}

		const bool_t bEditorReopened = bLocalOwnersAccepted && bGraphsReopened;

		m_bPatternSaveSucceeded = bEditorReopened;
		m_bPatternSaveResultAvailable = true;
		m_strPatternSaveStatus =
			bEditorReopened
				? "Source saved; every staged Composition owner reopened the exact committed revision. Publish status is tracked separately."
				: "The canonical Save committed, but one editor-local exact reopen failed; the previous snapshot and any newer draft were preserved. " +
					  m_Publish.applyStatus;
		m_strStatus = m_strPatternSaveStatus;

		const bool_t bPublishRuntime = m_Publish.publishRuntime && Receipt.runtimePublishRequested;

		if (bPublishRuntime && !bEditorReopened)
		{
			m_Publish.phase = VALTAN_POST_SAVE_STATE::PUBLISH_FAILED;
			m_Publish.applyStatus +=
				" [Publish] NOT_STARTED: exact editor graph reopen must succeed before Full DataOnly can consume this revision.";
		}
		else if (bPublishRuntime)
		{
			string PublishStatus;

			if (m_pBalanceTool->Publish_ServerRuntimeSet(Receipt.committedSourceRevision, PublishStatus))
			{
				m_Publish.phase = VALTAN_POST_SAVE_STATE::PUBLISH_RUNNING;
				m_Publish.applyStatus += " [Publish] " + PublishStatus;
			}
			else
			{
				m_Publish.phase = VALTAN_POST_SAVE_STATE::PUBLISH_FAILED;
				m_Publish.applyStatus += " [Publish] FAILED: " + PublishStatus;
			}
		}
		else
		{
			m_Publish.phase = VALTAN_POST_SAVE_STATE::SOURCE_COMMITTED;
		}

		if (m_Publish.selectAfterSave)
		{
			m_Publish.selectAfterSave = false;

			if (bEditorReopened)
			{
				m_ePendingPatternSelectionDecision = PENDING_PATTERN_SELECTION_DECISION::SELECT;
			}
			else
			{
				m_bPendingPatternSelectionModalRequested = true;
			}
		}

		Clear_PendingSaveOwnerReceipt();
		m_Publish.publishRuntime = false;
	}

	Update_PostSaveState();
}

bool_t CValtanActionWorkbench::Save_Reload()
{
	Finish_EditHistory(true);

	const bool_t bPublishAfterSave = std::exchange(m_bPublishWithPendingSave, false);

	// Engine::CProfilerScope Profile(
	// CGameInstance::Get().Get_Profiler(), "Tool.Composition.SaveReload");
	// 판단 1. m_pBalanceTool의 멤버 Is_ValtanSaveJobBlockingAuthoring에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (VALTAN_VIEW_ADMISSION::ADMITTED != m_eAdmission || nullptr == m_pBalanceTool)
	{
		m_strStatus = "[Pattern] Save is not ready. Reload the Pattern list and try again; no file was changed.";
		return false;
	}

	if (0u != m_Publish.jobId || m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() ||
		m_pBalanceTool->Is_ServerRuntimeSetPublishRunning())
	{
		m_strStatus =
			"[Pipeline] Save is blocked while an earlier Save or full DataOnly publish receipt is unresolved; no file was changed.";
		return false;
	}

	string CurrentAuthoringRevision;
	string CurrentCanonicalSourceRevision;
	string CurrentRevisionStatus;
	bool_t bCurrentAuthoringDirty = false;

	if (!m_pBalanceTool
			 ->Get_ValtanAuthoringState(CurrentAuthoringRevision, bCurrentAuthoringDirty, CurrentRevisionStatus) ||
		!m_pBalanceTool->Get_ValtanCanonicalSourceRevision(CurrentCanonicalSourceRevision, CurrentRevisionStatus) ||
		CurrentAuthoringRevision != m_strPinnedAuthoringSourceRevision ||
		CurrentCanonicalSourceRevision != m_strPinnedCanonicalSourceRevision)
	{
		m_eAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
		m_strStatus =
			"[Pattern] The Pattern files changed after this window opened. Reload, then try again; no file was changed. " +
			CurrentRevisionStatus;
		return false;
	}

	// 판단 2. 모든 pane이 그리기를 마칠 때까지 Save를 대기시킨다. 숨겨진 입력이 있거나
	// 입력 완료 시 검증에 실패했다면 이전 값을 조용히 저장하지 않는다.
	if (!m_strEffectEditIdentity.empty() && m_eDetailOwner == DETAIL_OWNER::EFFECT)
	{
		VALTAN_PATTERN_VIEW DetailPattern;

		if (!m_pBalanceTool->Get_ValtanPatternDraft(m_strSelectedPatternId, DetailPattern, m_strStatus))
		{
			return false;
		}

		if (Has_PendingSelectedEffectDetails(&DetailPattern))
		{
			const auto detailStage = std::find_if(
				DetailPattern.Stages.begin(),
				DetailPattern.Stages.end(),
				[&](const auto& row)
				{
					return row.strStageId == m_strSelectedStageId;
				});
			const auto detailCue = std::find_if(
				detailStage->ProductCues.begin(),
				detailStage->ProductCues.end(),
				[&](const auto& row)
				{
					return row.strOccurrenceId == m_strSelectedStableId;
				});

			if (!Apply_EffectOccurrenceDetails(
					DetailPattern,
					*detailStage,
					*detailCue,
					m_EffectCueEditDraft,
					m_strStatus))
			{
				m_strStatus = "Save canceled: the pending Effect detail could not be applied. " + m_strStatus;
				return false;
			}

			m_strEffectEditIdentity.clear();
			bCurrentAuthoringDirty = m_pBalanceTool->Is_ValtanDraftDirty();
		}
	}

	const bool_t bSavePattern = bCurrentAuthoringDirty;
	string SoundStatus;
	const bool_t bSaveSound = Is_PatternSoundDraftDirty(SoundStatus);
	const bool_t bSaveEffectV2 = CEffectV2Catalog::Get().Has_BossValtanBindingDraft();

	const bool_t bSaveObjectSound = m_CombatObjectSounds.bDraftDirty;
	const bool_t bSaveShake = m_PatternShakes.bDraftDirty;

	if (!bSavePattern && !bSaveSound && !bSaveEffectV2 && !bSaveShake && !bSaveObjectSound)
	{
		if (bPublishAfterSave)
		{
			string PublishableRevision;

			if (!m_pBalanceTool->Get_ValtanPublishSourceRevision(PublishableRevision, m_strStatus) ||
				PublishableRevision != CurrentCanonicalSourceRevision)
			{
				m_strStatus = "Publish rejected a changed source revision; local edits were preserved. " + m_strStatus;
				return false;
			}

			m_Publish.sourceRevision = PublishableRevision;
			Publish_AfterSave();
			m_strStatus = m_Publish.applyStatus;
			return 0u != m_Publish.jobId;
		}

		m_strStatus = "Source is already saved. Use Save & Publish to update the runtime files.";
		return true;
	}

	if (bSaveSound && nullptr == m_pAnimationTool)
	{
		m_strStatus = "[Sound] The changed Sound owner is unavailable; no file was changed.";
		return false;
	}

	// Product와 native resource의 결합은 Publish에서 수행한다.
	// 저장 형식 검증·소유 도구의 기준본·원자적 commit은 source Save transaction이 담당한다.
	string PatternSoundBaselineBytes;
	string PatternSoundCandidateBytes;
	uint64_t iPatternSoundDraftGeneration = 0u;
	bool_t bPreparedPatternSoundDirty = false;

	if (bSaveSound)
	{
		if (!m_pAnimationTool->Prepare_ValtanCompositionPatternSoundSave(
				PatternSoundBaselineBytes,
				PatternSoundCandidateBytes,
				iPatternSoundDraftGeneration,
				bPreparedPatternSoundDirty,
				SoundStatus))
		{
			m_strStatus =
				"[Sound] Sound data could not be staged for the single Save transaction; no file was changed. " +
				SoundStatus;
			return false;
		}
	}

	if (bPreparedPatternSoundDirty != bSaveSound)
	{
		m_strStatus = "[Sound] Sound data changed while Save was being prepared; no file was changed. Try Save again.";
		return false;
	}

	string EffectV2BaselineBytes;
	string EffectV2CandidateBytes;
	string EffectV2ReadSetBytes;
	uint64_t iEffectV2DraftRevision = 0u;
	bool_t bEffectV2Dirty = false;
	string EffectV2Status;

	if (bSaveEffectV2)
	{
		if (!CEffectV2Catalog::Get().Prepare_BossValtanBindingDraftSave(
				EffectV2BaselineBytes,
				EffectV2CandidateBytes,
				EffectV2ReadSetBytes,
				iEffectV2DraftRevision,
				bEffectV2Dirty,
				EffectV2Status))
		{
			m_strStatus =
				"[EffectV2] Effect V2 data could not be staged for the single Save transaction; no file was changed. " +
				EffectV2Status;
			return false;
		}
	}

	if (bEffectV2Dirty != bSaveEffectV2)
	{
		m_strStatus =
			"[EffectV2] Effect V2 data changed while Save was being prepared; no file was changed. Try Save again.";
		return false;
	}

	string PatternShakeBaselineBytes, PatternShakeCandidateBytes;
	uint64_t iPatternShakeDraftGeneration = 0u;

	if (bSaveShake && !CValtanPatternShakeCueDocument::Prepare_Save(
						  m_PatternShakes,
						  PatternShakeBaselineBytes,
						  PatternShakeCandidateBytes,
						  iPatternShakeDraftGeneration,
						  m_strShakeStatus))
	{
		m_strStatus = "[Camera Shake] Nothing was saved. " + m_strShakeStatus;
		return false;
	}

	string ObjectSoundBaselineBytes, ObjectSoundCandidateBytes;
	uint64_t iObjectSoundDraftGeneration = 0u;

	if (bSaveObjectSound && !CValtanCombatObjectSoundCueDocument::Prepare_Save(
								m_CombatObjectSounds,
								ObjectSoundBaselineBytes,
								ObjectSoundCandidateBytes,
								iObjectSoundDraftGeneration,
								m_strCombatObjectSoundStatus))
	{
		m_strStatus = "[Object Sound] Nothing was saved. " + m_strCombatObjectSoundStatus;
		return false;
	}

	CBalanceTool::VALTAN_COMPOSITION_OWNER_DRAFTS OwnerDrafts;

	if (bSaveObjectSound)
	{
		OwnerDrafts.combatObjectSoundBaselineBytes = std::move(ObjectSoundBaselineBytes);
		OwnerDrafts.combatObjectSoundCandidateBytes = ObjectSoundCandidateBytes;
	}

	if (bSaveShake)
	{
		OwnerDrafts.patternShakeBaselineBytes = std::move(PatternShakeBaselineBytes);
		OwnerDrafts.patternShakeCandidateBytes = PatternShakeCandidateBytes;
	}

	if (bPreparedPatternSoundDirty)
	{
		OwnerDrafts.patternSoundBaselineBytes = std::move(PatternSoundBaselineBytes);
		OwnerDrafts.patternSoundCandidateBytes = PatternSoundCandidateBytes;
	}

	if (bEffectV2Dirty)
	{
		OwnerDrafts.effectV2BaselineBytes = std::move(EffectV2BaselineBytes);
		OwnerDrafts.effectV2CandidateBytes = EffectV2CandidateBytes;
		OwnerDrafts.effectV2ReadSetBytes = std::move(EffectV2ReadSetBytes);
	}

	uint64_t iSaveJobId = 0u;
	string SaveStatus;

	if (!m_pBalanceTool->Begin_ValtanCompositionSave(OwnerDrafts, bPublishAfterSave, iSaveJobId, SaveStatus))
	{
		m_strStatus = "[Pipeline] Nothing was saved. " + SaveStatus;
		return false;
	}

	m_Publish.jobId = iSaveJobId;
	m_Publish.patternSound.generation = iPatternSoundDraftGeneration;
	m_Publish.effectV2.generation = iEffectV2DraftRevision;
	m_Publish.combatObjectSound.generation = iObjectSoundDraftGeneration;
	m_Publish.combatObjectSound.candidateBytes = std::move(ObjectSoundCandidateBytes);
	m_Publish.combatObjectSound.participates = bSaveObjectSound;
	m_Publish.patternShake.generation = iPatternShakeDraftGeneration;
	m_Publish.patternShake.candidateBytes = std::move(PatternShakeCandidateBytes);
	m_Publish.patternShake.participates = bSaveShake;
	m_Publish.patternSound.candidateBytes = std::move(PatternSoundCandidateBytes);
	m_Publish.effectV2.candidateBytes = std::move(EffectV2CandidateBytes);
	m_Publish.patternSound.participates = bPreparedPatternSoundDirty;
	m_Publish.effectV2.participates = bEffectV2Dirty;
	m_Publish.publishRuntime = bPublishAfterSave;
	m_bPatternSaveResultAvailable = false;
	m_bPatternSaveSucceeded = false;
	m_Publish.phase = VALTAN_POST_SAVE_STATE::IDLE;
	m_Publish.sourceRevision.clear();
	m_Publish.applyStatus.clear();
	m_strStatus = "[Pipeline] " + SaveStatus;

	return true;
}

void CValtanActionWorkbench::Publish_AfterSave()
{
	// 판단 1. m_pBalanceTool의 멤버 Is_ValtanSaveJobBlockingAuthoring에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBalanceTool)
	{
		m_Publish.phase = VALTAN_POST_SAVE_STATE::APPLY_FAILED;
		m_Publish.applyStatus = "Balance Tool is unavailable; publish the committed revision from the Balance Tool.";
		return;
	}

	if (0u != m_Publish.jobId || m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() ||
		m_pBalanceTool->Is_ServerRuntimeSetPublishRunning())
	{
		m_Publish.applyStatus =
			"A Save or runtime publish receipt is still unresolved; Retry Publish once it finishes.";
		return;
	}

	/* 이 후속 처리는 Workbench가 받은 작업 결과의 revision을 기준으로 한다.
	   창이 숨겨진 동안 다른 소유 도구가 더 새 revision을 저장·재로드했을 수 있다.
	   PublishCandidate/Apply의 부작용 전에 그 차이를 거절하며, candidate 단계도 process 경계를 지나므로 이후에 다시 검사한다. */
	string PublishableRevision;
	string RevisionStatus;

	if (!m_pBalanceTool->Get_ValtanPublishSourceRevision(PublishableRevision, RevisionStatus) ||
		PublishableRevision != m_Publish.sourceRevision)
	{
		m_Publish.phase = VALTAN_POST_SAVE_STATE::PUBLISH_FAILED;
		m_Publish.applyStatus =
			"[Apply] STALE_REVISION: the committed Save receipt no longer matches the publishable canonical source. " +
			RevisionStatus;
		return;
	}

	uint64_t iSaveJobId = 0u;
	string BeginStatus;

	if (!m_pBalanceTool->Begin_ValtanProductPublishRetry(true, iSaveJobId, BeginStatus))
	{
		m_Publish.phase = VALTAN_POST_SAVE_STATE::APPLY_FAILED;
		m_Publish.applyStatus = "[Apply] FAILED: " + BeginStatus;
		return;
	}

	m_Publish.jobId = iSaveJobId;
	m_Publish.publishRuntime = true;
	m_Publish.applyStatus = "[Apply] " + BeginStatus;
}

// 원본 저장이 성공한 편집 내용을 새 기준으로 표시한다.
void CValtanActionWorkbench::Mark_SourceCommitted(const string& strExactSourceRevision)
{
	m_Publish.phase = VALTAN_POST_SAVE_STATE::SOURCE_COMMITTED;
	m_Publish.sourceRevision = strExactSourceRevision;
}

// 저장 작업에 연결해 두었던 소유자 확인 정보를 비운다.
void CValtanActionWorkbench::Clear_PendingSaveOwnerReceipt()
{
	m_Publish.combatObjectSound.generation = 0u;
	m_Publish.combatObjectSound.candidateBytes.clear();
	m_Publish.combatObjectSound.participates = false;
	m_Publish.patternShake.generation = 0u;
	m_Publish.patternShake.candidateBytes.clear();
	m_Publish.patternShake.participates = false;
	m_Publish.patternSound.generation = 0u;
	m_Publish.effectV2.generation = 0u;
	m_Publish.patternSound.candidateBytes.clear();
	m_Publish.effectV2.candidateBytes.clear();
	m_Publish.patternSound.participates = false;
	m_Publish.effectV2.participates = false;
}

bool_t CValtanActionWorkbench::Accept_PendingSaveOwners(string& strOutStatus)
{
	// 판단 1. 저장 완료가 확인된 소유자들의 상태를 워크벤치에 반영한다.
	bool_t bAccepted = true;
	string OwnerStatus;

	if (m_Publish.patternSound.participates)
	{
		if (nullptr == m_pAnimationTool || !m_pAnimationTool->Accept_ValtanCompositionPatternSoundSave(
											   m_Publish.patternSound.generation,
											   m_Publish.patternSound.candidateBytes,
											   OwnerStatus))
		{
			bAccepted = false;
			strOutStatus =
				"[Sound] The durable Save completed, but the exact local Pattern Sound generation was not reopened: " +
				(nullptr == m_pAnimationTool ? string("owner unavailable.") : OwnerStatus);
		}
		else
		{
			m_Publish.patternSound.participates = false;
			m_Publish.patternSound.candidateBytes.clear();
			m_Publish.patternSound.generation = 0u;
			m_LastPatternSoundAutoApplyRevision = {};
		}
	}

	if (m_Publish.effectV2.participates)
	{
		OwnerStatus.clear();

		if (!CEffectV2Catalog::Get().Accept_BossValtanBindingDraftSave(
				m_Publish.effectV2.generation,
				m_Publish.effectV2.candidateBytes,
				OwnerStatus))
		{
			bAccepted = false;

			if (!strOutStatus.empty())
			{
				strOutStatus += " ";
			}

			strOutStatus +=
				"[EffectV2] The durable Save completed, but the exact local binding generation was not reopened: " +
				OwnerStatus;
		}
		else
		{
			m_Publish.effectV2.participates = false;
			m_Publish.effectV2.candidateBytes.clear();
			m_Publish.effectV2.generation = 0u;
		}
	}

	if (m_Publish.combatObjectSound.participates)
	{
		if (!CValtanCombatObjectSoundCueDocument::Accept_Save(
				m_CombatObjectSounds,
				m_Publish.combatObjectSound.generation,
				m_Publish.combatObjectSound.candidateBytes,
				OwnerStatus))
		{
			bAccepted = false;
			strOutStatus += " [Object Sound] " + OwnerStatus;
		}
		else
		{
			m_Publish.combatObjectSound.participates = false;
			m_Publish.combatObjectSound.generation = 0u;
			m_Publish.combatObjectSound.candidateBytes.clear();
		}
	}

	if (m_Publish.patternShake.participates)
	{
		if (!CValtanPatternShakeCueDocument::Accept_Save(
				m_PatternShakes,
				m_Publish.patternShake.generation,
				m_Publish.patternShake.candidateBytes,
				OwnerStatus))
		{
			bAccepted = false;
			strOutStatus += " [Camera Shake] " + OwnerStatus;
		}
		else
		{
			m_Publish.patternShake.participates = false;
			m_Publish.patternShake.generation = 0u;
			m_Publish.patternShake.candidateBytes.clear();
		}
	}

	return bAccepted;
}

// 대기 중이던 저장이 완료된 뒤 최신 디스크 자료로 워크벤치의 저작 상태를 다시 읽는다.
bool_t CValtanActionWorkbench::Reload_AfterPendingSave(string& strOutStatus)
{
	m_bKeepHistoryOnReload = true;

	const bool_t reopened = Reload_Canonical(!m_Publish.publishRuntime);

	m_bKeepHistoryOnReload = false;
	strOutStatus = m_strStatus;

	if (reopened && m_bProductSourceReady && m_pValtanBossTool)
	{
		string productStatus;
		(void)m_pValtanBossTool->Reload_CanonicalGraph(productStatus);
	}

	return reopened;
}

// 저장 요청의 결과에 따라 게시·재로드 등 후속 상태를 갱신한다.
void CValtanActionWorkbench::Update_PostSaveState()
{
	if (VALTAN_POST_SAVE_STATE::PUBLISH_RUNNING != m_Publish.phase || nullptr == m_pBalanceTool)
	{
		return;
	}

	string JobStatus;
	double fElapsedSeconds = 0.0;
	string JobRevision;

	switch (m_pBalanceTool->Get_ServerRuntimeSetPublishState(JobStatus, fElapsedSeconds, &JobRevision))
	{
	case CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE::SUCCEEDED:
		// 판단 1. 게시 작업이 성공했어도 완료 리비전이 이번 저장과 같아야 이펙트 그래프를 새로 읽는다.
		// 이전 작업의 성공을 이번 변경의 반영으로 표시하지 않기 위해서다.
		if (JobRevision != m_Publish.sourceRevision)
		{
			m_Publish.phase = VALTAN_POST_SAVE_STATE::PUBLISH_FAILED;
			m_Publish.applyStatus +=
				" [Publish] STALE_REVISION: the completed runtime job belongs to a different Save receipt.";
		}
		else
		{
			m_Publish.phase = VALTAN_POST_SAVE_STATE::PUBLISHED_RESTART_REQUIRED;
			m_Publish.applyStatus += " [Publish] " + JobStatus;
			m_strEffectGraphRefreshRevision = m_Publish.sourceRevision;
			m_bEffectGraphRefreshRequested = true;
		}
		break;
	case CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE::FAILED:
	case CBalanceTool::SERVER_RUNTIME_PUBLISH_STATE::OBSERVATION_LOST:
		m_Publish.phase = VALTAN_POST_SAVE_STATE::PUBLISH_FAILED;
		m_Publish.applyStatus += " [Publish] FAILED: " + JobStatus;
		break;
	default:
		break;
	}
}

// 저장 후 처리 상황과 남은 작업을 워크벤치에 표시한다.
void CValtanActionWorkbench::Render_PostSaveState()
{
	if (0u != m_Publish.jobId && nullptr != m_pBalanceTool)
	{
		CBalanceTool::VALTAN_SAVE_JOB_RECEIPT Receipt;
		const CBalanceTool::VALTAN_SAVE_JOB_STATE State = m_pBalanceTool->Get_ValtanSaveJobState(Receipt);
		const bool_t bObservationLost = CBalanceTool::VALTAN_SAVE_JOB_STATE::OBSERVATION_LOST == State;
		ImGui::TextColored(
			bObservationLost ? ImVec4(1.f, 0.45f, 0.35f, 1.f) : ImVec4(1.f, 0.72f, 0.25f, 1.f),
			"Save job: %s | id %llu",
			bObservationLost ? "OBSERVATION_LOST" : "RUNNING",
			static_cast<unsigned long long>(m_Publish.jobId));

		if (!Receipt.status.empty())
		{
			ImGui::TextWrapped("%s", Receipt.status.c_str());
		}
	}

	if (VALTAN_POST_SAVE_STATE::IDLE == m_Publish.phase)
	{
		return;
	}

	const char* pStateName = "";
	ImVec4 Color(0.8f, 0.8f, 0.8f, 1.f);

	switch (m_Publish.phase)
	{
	case VALTAN_POST_SAVE_STATE::SOURCE_COMMITTED:
		pStateName = "SOURCE_COMMITTED / PUBLISH_PENDING";
		Color = ImVec4(1.f, 0.72f, 0.25f, 1.f);
		break;
	case VALTAN_POST_SAVE_STATE::APPLY_FAILED:
		pStateName = "APPLY_FAILED";
		Color = ImVec4(1.f, 0.45f, 0.35f, 1.f);
		break;
	case VALTAN_POST_SAVE_STATE::PUBLISH_RUNNING:
		pStateName = "PUBLISH_RUNNING";
		Color = ImVec4(1.f, 0.72f, 0.25f, 1.f);
		break;
	case VALTAN_POST_SAVE_STATE::PUBLISH_FAILED:
		pStateName = "PUBLISH_FAILED";
		Color = ImVec4(1.f, 0.45f, 0.35f, 1.f);
		break;
	case VALTAN_POST_SAVE_STATE::PUBLISHED_RESTART_REQUIRED:
		pStateName = "PUBLISHED / SERVER_RESTART_REQUIRED";
		Color = ImVec4(0.35f, 0.86f, 0.45f, 1.f);
		break;
	default:
		break;
	}

	ImGui::TextColored(
		Color,
		"Save receipt: %s | revision %s",
		pStateName,
		m_Publish.sourceRevision.empty() ? "(unknown)" : m_Publish.sourceRevision.c_str());

	if (VALTAN_POST_SAVE_STATE::PUBLISH_RUNNING == m_Publish.phase && nullptr != m_pBalanceTool)
	{
		string JobStatus;
		double fElapsedSeconds = 0.0;
		(void)m_pBalanceTool->Get_ServerRuntimeSetPublishState(JobStatus, fElapsedSeconds);
		ImGui::SameLine();
		ImGui::Text("(%.0f s)", fElapsedSeconds);
	}

	const bool_t bRetryable = VALTAN_POST_SAVE_STATE::SOURCE_COMMITTED == m_Publish.phase ||
							  VALTAN_POST_SAVE_STATE::APPLY_FAILED == m_Publish.phase ||
							  VALTAN_POST_SAVE_STATE::PUBLISH_FAILED == m_Publish.phase;

	if (bRetryable)
	{
		ImGui::SameLine();
		ImGui::BeginDisabled(nullptr == m_pBalanceTool || m_pBalanceTool->Is_ServerRuntimeSetPublishRunning());

		// 판단 1. ‘Retry Publish’에 선택 입력이 들어온 프레임에만 Publish_AfterSave을 호출한다.
		if (ImGui::SmallButton("Retry Publish##CompositionPostSave"))
		{
			Publish_AfterSave();
		}

		ImGui::EndDisabled();
	}

	if (!m_Publish.applyStatus.empty())
	{
		ImGui::TextWrapped("%s", m_Publish.applyStatus.c_str());
	}

	if (VALTAN_POST_SAVE_STATE::PUBLISHED_RESTART_REQUIRED == m_Publish.phase)
	{
		ImGui::TextDisabled(
			"Restart Server.exe on the server host, re-enter the arena, then Restart Saved Flow on this exact revision.");
	}
}
NS_END
