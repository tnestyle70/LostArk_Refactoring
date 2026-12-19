// 현재 편집 문서의 검증·저장과 후보 commit을 소유한다. ImGui 행 표시나 실제 전투를 실행하지 않는다.
#include "KoukuSaydonActionWorkbench.h"

#include "KoukuSaydonActionWorkbench_Internal.h"

NS_BEGIN(Client)

static bool_t Reject_ParentTiming(const string& strPatternId, string& strStatus, const string& strReason)
{
	strStatus = "Parent " + strPatternId + ": " + strReason;
	return false;
}

static bool_t Compare_ChildStart(
	const KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE& Left, const KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE& Right)
{
	return Left.iStartMs < Right.iStartMs;
}

template <typename TRow> static void Collect_OccurrenceIds(const vector<TRow>& Rows, unordered_set<string>& Ids)
{
	for (const auto& Row : Rows)
	{
		Ids.insert(Row.strOccurrenceId);
	}
}

static bool_t Is_SingletonGroup(const KOUKU_SAYDON_COMPOSITION_TIMELINE_SELECTION_GROUP& Group)
{
	return Group.OccurrenceIds.size() < 2u;
}
// 원래 부모 끝에 맞던 공통 행만 새 끝까지 늘린다. 더 짧은 고정 행과 source 시계·배속은 유지한다.
template <typename TRow>
static bool_t Retime_ParentEnd(
	const string& strPatternId,
	const uint64_t iOldEndMs,
	const uint64_t iEndMs,
	vector<TRow>& CurrentRows,
	const vector<TRow>& OldRows,
	string& strStatus)
{
	for (auto& Row : CurrentRows)
	{
		const auto Old = std::ranges::find(OldRows, Row.strOccurrenceId, &TRow::strOccurrenceId);

		if (Old != OldRows.end() && uint64_t(Old->iStartMs) + Old->iDurationMs == iOldEndMs)
		{
			if (Row.iStartMs != Old->iStartMs || Row.iDurationMs != Old->iDurationMs)
			{
				return Reject_ParentTiming(
					strPatternId,
					strStatus,
					"end-bound row " + Row.strOccurrenceId + " was also edited; its window was preserved.");
			}

			if (Row.iStartMs >= iEndMs)
			{
				return Reject_ParentTiming(
					strPatternId,
					strStatus,
					"new end " + std::to_string(iEndMs) + " ms precedes row " + Row.strOccurrenceId + ".");
			}

			Row.iDurationMs = static_cast<uint32_t>(iEndMs - Row.iStartMs);
		}

		if (uint64_t(Row.iStartMs) + Row.iDurationMs > iEndMs)
		{
			return Reject_ParentTiming(
				strPatternId,
				strStatus,
				"fixed row " + Row.strOccurrenceId + " exceeds the new end " + std::to_string(iEndMs) + " ms.");
		}
	}

	return true;
}

// Commit_Candidate가 완전한 자식 재생을 약속한 부모만 동기화한다. 변경 전 gap을 보존하며 뒤 행의 시각을 이동한다.
// 후보를 부분 수정한 뒤 실패할 수 있지만 아직 m_Draft에 commit하지 않았으므로 기존 편집본은 유지된다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Commit_Candidate
static bool_t Synchronize_CompleteParentWindows(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Previous, KOUKU_SAYDON_COMPOSITION_DOCUMENT& Candidate, string& strStatus)
{
	// 순차/loop 부모는 각 자식의 전체 수명을 재생한다. 자유 trim/repeat 창과 달리 자식 길이 변경에 따라 늘린다.
	for (auto& Parent : Candidate.Patterns)
	{
		if (!Parent.strLoadError.empty() ||
			(!Parent.bPlayChildrenSequentially && Parent.strLoopStartPatternOccurrenceId.empty()))
		{
			continue;
		}

		const auto* pOldParent = KoukuWorkbenchDetail::Find_Pattern(Previous, Parent.strPatternId);

		// 판단 1. 기존 부모의 자식 목록과 재생 범위를 알아야 변경 전 간격을 보존할 수 있다.
		if (!pOldParent || !pOldParent->strLoadError.empty() ||
			(!pOldParent->bPlayChildrenSequentially && pOldParent->strLoopStartPatternOccurrenceId.empty()))
		{
			continue;
		}

		bool_t bChangedChild = false;

		for (const auto& Row : pOldParent->PatternOccurrences)
		{
			const auto* pBefore = KoukuWorkbenchDetail::Find_Pattern(Previous, Row.strPatternId);
			const auto* pAfter = KoukuWorkbenchDetail::Find_Pattern(Candidate, Row.strPatternId);
			bChangedChild |=
				pBefore && pAfter && pBefore->strLoadError.empty() && pAfter->strLoadError.empty() &&
				KoukuWorkbenchDetail::Pattern_DurationMs(*pBefore) != KoukuWorkbenchDetail::Pattern_DurationMs(*pAfter);
		}

		if (!bChangedChild)
		{
			continue;
		}

		if (Parent.PatternOccurrences != pOldParent->PatternOccurrences ||
			Parent.iDurationMs != pOldParent->iDurationMs)
		{
			return Reject_ParentTiming(
				Parent.strPatternId,
				strStatus,
				"child lifetime and Parent windows were both edited; update them separately.");
		}

		auto Rows = pOldParent->PatternOccurrences;
		std::sort(Rows.begin(), Rows.end(), Compare_ChildStart);

		// 앞 자식들의 길이 변화량(ms)을 누적해 뒤 자식의 시작만 옮기고 원래 간격을 유지한다.
		int64_t iShiftMs = 0;
		uint64_t iEndMs = 0u;

		for (const auto& OldRow : Rows)
		{
			const auto* pBefore = KoukuWorkbenchDetail::Find_Pattern(Previous, OldRow.strPatternId);
			const auto* pAfter = KoukuWorkbenchDetail::Find_Pattern(Candidate, OldRow.strPatternId);

			if (!pBefore || !pAfter || OldRow.bRepeat ||
				OldRow.iDurationMs != KoukuWorkbenchDetail::Pattern_DurationMs(*pBefore))
			{
				return Reject_ParentTiming(
					Parent.strPatternId,
					strStatus,
					"cannot retime incomplete child " + OldRow.strOccurrenceId + ".");
			}

			const auto iLifetimeMs = KoukuWorkbenchDetail::Pattern_DurationMs(*pAfter);
			const auto iStartMs = int64_t(OldRow.iStartMs) + iShiftMs;

			if (!iLifetimeMs || iStartMs < 0 || iStartMs + iLifetimeMs > KoukuWorkbenchDetail::MAX_EDITOR_TIME_MS)
			{
				return Reject_ParentTiming(
					Parent.strPatternId,
					strStatus,
					"child " + OldRow.strOccurrenceId + " exceeds the 1..600000 ms timeline.");
			}

			auto Found = std::ranges::find(
				Parent.PatternOccurrences,
				OldRow.strOccurrenceId,
				&KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE::strOccurrenceId);

			Found->iStartMs = static_cast<uint32_t>(iStartMs);
			Found->iDurationMs = iLifetimeMs;
			iShiftMs += int64_t(iLifetimeMs) - OldRow.iDurationMs;
			iEndMs = uint64_t(iStartMs) + iLifetimeMs;
		}

		if (!iEndMs || iEndMs > KoukuWorkbenchDetail::MAX_EDITOR_TIME_MS)
		{
			return Reject_ParentTiming(
				Parent.strPatternId,
				strStatus,
				"complete children leave an invalid Parent lifetime.");
		}

		const auto iOldEndMs = KoukuWorkbenchDetail::Pattern_DurationMs(*pOldParent);

		if (!Retime_ParentEnd(
				Parent.strPatternId,
				iOldEndMs,
				iEndMs,
				Parent.LogicOccurrences,
				pOldParent->LogicOccurrences,
				strStatus) ||
			!Retime_ParentEnd(
				Parent.strPatternId,
				iOldEndMs,
				iEndMs,
				Parent.SummonOccurrences,
				pOldParent->SummonOccurrences,
				strStatus) ||
			!Retime_ParentEnd(
				Parent.strPatternId,
				iOldEndMs,
				iEndMs,
				Parent.WorldOccurrences,
				pOldParent->WorldOccurrences,
				strStatus) ||
			!Retime_ParentEnd(
				Parent.strPatternId,
				iOldEndMs,
				iEndMs,
				Parent.SceneProfileOccurrences,
				pOldParent->SceneProfileOccurrences,
				strStatus) ||
			!Retime_ParentEnd(
				Parent.strPatternId,
				iOldEndMs,
				iEndMs,
				Parent.PresentationOccurrences,
				pOldParent->PresentationOccurrences,
				strStatus))
		{
			return false;
		}

		Parent.iDurationMs = static_cast<uint32_t>(iEndMs);
		KoukuWorkbenchDetail::Mark_Draft(Candidate, Parent);
	}

	return true;
}

// 호출 위치 · CKoukuSaydonActionWorkbench::Commit_Candidate
static void Prune_TimelineSelectionGroups(KOUKU_SAYDON_COMPOSITION_DOCUMENT& Document)
{
	// 판단 1. 편집 중 삭제된 occurrence만 정리한다. 외부 Load는 이 함수를 쓰지 않아 손상된 저장 그룹을
	// 조용히 수용하지 않는다.
	for (auto& Pattern : Document.Patterns)
	{
		if (!Pattern.strLoadError.empty() || Pattern.TimelineSelectionGroups.empty())
		{
			continue;
		}

		unordered_set<string> OwnIds;

		for (const auto& Stage : Pattern.Stages)
		{
			Collect_OccurrenceIds(Stage.AnimationOccurrences, OwnIds);
		}

		Collect_OccurrenceIds(Pattern.LogicOccurrences, OwnIds);
		Collect_OccurrenceIds(Pattern.SummonOccurrences, OwnIds);
		Collect_OccurrenceIds(Pattern.WorldOccurrences, OwnIds);
		Collect_OccurrenceIds(Pattern.SceneProfileOccurrences, OwnIds);
		Collect_OccurrenceIds(Pattern.PresentationOccurrences, OwnIds);
		Collect_OccurrenceIds(Pattern.PatternOccurrences, OwnIds);

		for (auto& Group : Pattern.TimelineSelectionGroups)
		{
			auto& Ids = Group.OccurrenceIds;

			// 남은 배치의 순서를 유지하며 빈자리를 채운 뒤 마지막 구간만 지운다.
			auto Write = Ids.begin();

			for (auto Read = Ids.begin(); Read != Ids.end(); ++Read)
			{
				if (OwnIds.contains(*Read))
				{
					if (Write != Read)
					{
						*Write = std::move(*Read);
					}

					++Write;
				}
			}

			Ids.erase(Write, Ids.end());
		}

		std::erase_if(Pattern.TimelineSelectionGroups, Is_SingletonGroup);
	}
}

// Collider/Sound의 무참조 singleton만 정리한다. Effect는 한 배치도 유효한 그룹이며
// Set Effect Group과 후속 Save가 같은 계약을 유지해야 하므로 다른 편집 중에도 ID를 보존한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Commit_Candidate
static void Remove_SingletonPresentationGroups(KOUKU_SAYDON_COMPOSITION_DOCUMENT& Document)
{
	for (auto& Pattern : Document.Patterns)
	{
		if (!Pattern.strLoadError.empty())
		{
			continue;
		}

		// Logic이 대상 ID로 참조하는 group은 구성원 수만으로 삭제할 수 없다.
		unordered_set<string> ReferencedGroups;

		for (const auto& Occurrence : Pattern.LogicOccurrences)
		{
			if (const auto* pLogic = KoukuWorkbenchDetail::Find_Logic(Document, Occurrence.strLogicId))
			{
				if (!pLogic->SelectedFlight.strSelectedEffectGroupId.empty())
				{
					ReferencedGroups.insert(pLogic->SelectedFlight.strSelectedEffectGroupId);
				}

				if (!pLogic->Tracking.strFixedSelectionGroupId.empty())
				{
					ReferencedGroups.insert(pLogic->Tracking.strFixedSelectionGroupId);
				}
			}
		}

		// 판단 1. 참조 존재 여부는 set, 구성원 수는 map에 담는다. 둘 다 이번 후보 정리에만 쓰며 PresentationOccurrences의 저장·표시 순서는 바꾸지 않는다.
		unordered_map<string, size_t> Counts;

		for (const auto& Box : Pattern.PresentationOccurrences)
		{
			if (!Box.strSelectionGroupId.empty())
			{
				++Counts[Box.strSelectionGroupId];
			}
		}

		for (auto& Box : Pattern.PresentationOccurrences)
		{
			if (Box.strSelectionGroupId.empty() || Counts.at(Box.strSelectionGroupId) >= 2u ||
				ReferencedGroups.contains(Box.strSelectionGroupId))
			{
				continue;
			}

			// 실제 정리 후보만 리소스를 조회하여 무관한 모든 배치의 선형 lookup을 반복하지 않는다.
			const auto* pResource = KoukuWorkbenchDetail::Find_PresentationResource(Document, Box.strResourceId);
			const bool_t bRequiresMembers =
				pResource && (pResource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER ||
								 pResource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND);

			if (bRequiresMembers)
			{
				Box.strSelectionGroupId.clear();
			}
		}
	}
}

// 첫 frame·Reload 버튼·외부 저장 연계가 호출한다. dirty composition은 명시 폐기 전 거부하고 읽기 성공 후에만 draft를 교체한다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
bool_t CKoukuSaydonActionWorkbench::Reload(string& strOutStatus)
{
	return Reload_Document(false, strOutStatus);
}

bool_t CKoukuSaydonActionWorkbench::Reload_Document(const bool_t bDiscardDraft, string& strOutStatus)
{
	m_bLoadAttempted = true;

	if (!bDiscardDraft && Is_CompositionDirty())
	{
		strOutStatus = "KoukuSaydon composition Reload requires an explicit draft discard.";
		m_strStatus = strOutStatus;
		return false;
	}

	// 판단 1. composition 읽기 실패여도 별도 읽기 전용 Action 참조는 갱신할 수 있다. 기존 draft는 여기서 교체하지 않는다.
	if (!m_DraftEditor.Reload(strOutStatus))
	{
		m_bResourceTreeDirty = true;
		m_strStatus = strOutStatus;
		return false;
	}

	if (Is_CompleteSequencePlaying())
	{
		Stop_Preview();
	}

	const string strPreviousPatternId = m_strSelectedPatternId;

	m_StagedPresentationGeometry.clear();
	m_EditHistory.Clear();
	m_HistoryDocument.reset();
	m_PendingHistoryDirection = 0;
	m_strLogicValueDraftId.clear();
	m_InlineLogicValueDrafts.clear();
	m_BoxDetailKouku.Invalidate_ColliderBinding();
	m_bResourceTreeDirty = true;
	m_strSelectedPatternId = strPreviousPatternId;

	if (nullptr == KoukuWorkbenchDetail::Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId))
	{
		m_strSelectedPatternId.clear();

		if (m_ePatternSelection == KOUKU_PATTERN_SELECTION::PATTERN)
		{
			m_ePatternSelection = KOUKU_PATTERN_SELECTION::GATE;
		}

		m_strSelectedStageId.clear();
		m_SelectedBoxes[BOX_DETAIL_TRACK::ANIMATION].clear();
	}

	const KOUKU_SAYDON_COMPOSITION_PATTERN* const pSelectedPattern =
		KoukuWorkbenchDetail::Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);

	if (nullptr != pSelectedPattern && m_strSelectedStageId.empty() && !pSelectedPattern->Stages.empty())
	{
		m_strSelectedStageId = pSelectedPattern->Stages.front().strStageId;
	}

	Normalize_Selection();
	Synchronize_EditorFields();
	m_strStatus = strOutStatus;

	return true;
}

// Save 버튼이 staged geometry를 문서 후보에 합쳐 source를 원자 저장한 뒤 외부 World 편집을 저장한다.
// 두 저장은 별개다. 뒤 World 저장 실패는 앞 composition 저장 성공을 rollback하지 않으며 World pending을 남긴다.
// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
bool_t CKoukuSaydonActionWorkbench::Save(string& strOutStatus)
{
	if (!Has_Composition() || Is_PublishRunning())
	{
		strOutStatus = m_strStatus =
			!Has_Composition()
				? "No composition is loaded."
				: "Publish is reading the saved source. Keep editing the draft; Save is available after publish finishes.";
		return false;
	}

	Finish_EditHistory(true);
	bool_t bResetPreview = false;

	if (Is_CompositionDirty())
	{
		auto Candidate = m_DraftEditor.Read();

		for (const auto& Edit : m_StagedPresentationGeometry)
		{
			auto* pPattern = KoukuWorkbenchDetail::Find_Pattern(Candidate, Edit.strPatternId);
			const auto* pSource =
				pPattern ? KoukuWorkbenchDetail::Find_PresentationBox(*pPattern, Edit.Occurrence.strOccurrenceId)
						 : nullptr;
			const auto* pResource =
				pSource ? KoukuWorkbenchDetail::Find_PresentationResource(Candidate, pSource->strResourceId) : nullptr;

			if (!pSource || pSource->strResourceId != Edit.Occurrence.strResourceId || !pResource ||
				(pResource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::EFFECT &&
					pResource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER &&
					pResource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE) ||
				!KoukuWorkbenchDetail::Valid_PresentationPlacement(*pResource, Edit.Occurrence))
			{
				strOutStatus = m_strStatus =
					"Save rejected: correct or revert the pending presentation placement. Applied draft and source are unchanged.";
				return false;
			}

			auto Geometry = *pSource;
			KoukuWorkbenchDetail::Copy_PresentationPlacement(
				Edit.Occurrence,
				Geometry,
				pResource && (pResource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
								 pResource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER));

			if (!KoukuWorkbenchDetail::Valid_GameplayColliderScale(*pResource, Geometry))
			{
				strOutStatus = m_strStatus =
					"Save rejected: Collider scale must be finite and positive. Adjust Scale / size for " +
					Edit.Occurrence.strOccurrenceId + ". Pending edits and previous source are preserved.";
				return false;
			}

			for (auto& Box : pPattern->PresentationOccurrences)
			{
				if (Box.strOccurrenceId == Edit.Occurrence.strOccurrenceId)
				{
					KoukuWorkbenchDetail::Copy_PresentationPlacement(
						Edit.Occurrence,
						Box,
						pResource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
							pResource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER);
					break;
				}
			}
		}

		// 최신 source와의 stable ID 병합·freshness·원자 교체는 Document가 책임진다. 실패 시 staged overlay도 유지한다.
		bool_t bMerged = false;

		if (!m_DraftEditor.Save(Candidate, bMerged, strOutStatus))
		{
			m_strStatus = strOutStatus;
			return false;
		}

		if (bMerged)
		{
			m_EditHistory.Clear();

			if (!m_BoxDetailKouku.m_Collider.executionEditId.empty() &&
				!m_BoxDetailKouku.Has_SameColliderSource(Candidate, m_DraftEditor.Read()))
			{
				m_BoxDetailKouku.Invalidate_ColliderBinding();
			}
		}

		m_bResourceTreeDirty = true;
		m_StagedPresentationGeometry.clear();
		Normalize_Selection();
		Synchronize_EditorFields();
		bResetPreview = Has_StaleLocalPreviewSnapshot();
	}

	// 외부 World의 저장/이력 갱신은 실제 소유자 callback으로 처리한다. 실패하면 pending을 지우지 않는다.
	if (m_WorldAnimationEditsPending)
	{
		// 판단 1. m_Workbench.m_pAuthoring의 멤버 Capture_WorldAnimationHistory에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!m_Workbench.m_pAuthoring || !m_Workbench.m_pAuthoring->Save_WorldAnimation(strOutStatus))
		{
			m_strStatus =
				strOutStatus.empty() ? "World animation Save is unavailable. Edits are preserved." : strOutStatus;
			return false;
		}

		m_WorldAnimationEditsPending = false;

		if (m_Workbench.m_pAuthoring)
		{
			m_HistoryWorldDocument = m_Workbench.m_pAuthoring->Capture_WorldAnimationHistory(false);
		}
	}

	if (bResetPreview)
	{
		Stop_StaleLocalPreview(
			"Saved changes. The previous preview was reset; Play uses the saved timeline from this cursor.");
		strOutStatus = m_strStatus;
		return true;
	}

	strOutStatus = m_strStatus =
		m_bSequenceWorkspace ? "Saved all Sequence changes to the independent Sequencer workspace."
							 : "Saved all Composition changes. Use Publish All Patterns to synchronize the F1 tree.";

	return true;
}

// 현재 draft와 고정 Action 참조를 문서 검증기에 넘긴다. 저장·게시·실행이나 UI 상태 변경은 하지 않는다.
bool_t CKoukuSaydonActionWorkbench::Validate_Draft(string& strOutStatus) const
{
	if (!Has_Composition())
	{
		strOutStatus = "No KoukuSaydon composition draft is loaded.";
		return false;
	}

	return CKoukuSaydonCompositionDocument::Validate(m_DraftEditor.Read(), m_DraftEditor.References(), strOutStatus);
}

// 모든 typed 편집 명령이 새 후보를 제출하는 공통 경계다. 부모 시각/참조/문서 검증 전에 기존 draft를 교체하지 않는다.
// 성공하면 history 시작, 문서 교체, generation 증가, 선택/입력 재동기화를 같은 순서로 수행한다.
// candidate를 값으로 받아 검증 중 수정해도 현재 m_Draft를 건드리지 않는다.
// 검증되고 값이 달라진 경우 문서를 move 교체하므로 이전 행 포인터는 버리고 stable ID로 다시 조회한다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Add_Stage
bool_t CKoukuSaydonActionWorkbench::Commit_Candidate(
	KOUKU_SAYDON_COMPOSITION_DOCUMENT Candidate, const string_view strSuccessStatus, string& strOutStatus)
{
	// 판단 1. Find_Logic도 candidate를 사용하므로 먼저 Prepare_Candidate의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!m_DraftEditor.Prepare_Candidate(Candidate, strOutStatus))
	{
		m_strStatus = strOutStatus;
		return false;
	}

	// 판단 2. 실제로 달라진 Logic 정의의 미적용 입력만 무효화한다. 다른 geometry/time 편집은 각 panel 입력을 유지한다.
	for (auto* pDraftId : {&m_strLogicValueDraftId, &m_BoxDetailKouku.m_Collider.logicValueDraftId})
	{
		if (pDraftId->empty())
		{
			continue;
		}

		const auto* pPrevious = KoukuWorkbenchDetail::Find_Logic(m_DraftEditor.Read(), *pDraftId);
		const auto* pNext = KoukuWorkbenchDetail::Find_Logic(Candidate, *pDraftId);

		if (!pPrevious || !pNext || *pPrevious != *pNext)
		{
			pDraftId->clear();
		}
	}

	for (auto It = m_InlineLogicValueDrafts.begin(); It != m_InlineLogicValueDrafts.end();)
	{
		const auto* pPrevious = KoukuWorkbenchDetail::Find_Logic(m_DraftEditor.Read(), It->first);
		const auto* pNext = KoukuWorkbenchDetail::Find_Logic(Candidate, It->first);

		if (!pPrevious || !pNext || *pPrevious != *pNext)
		{
			It = m_InlineLogicValueDrafts.erase(It);
		}
		else
		{
			++It;
		}
	}

	if (Candidate == m_DraftEditor.Read())
	{
		strOutStatus = m_strStatus = string(strSuccessStatus);
		return true;
	}

	// 판단 3. 모든 검증이 끝난 반영 경계다. 호출자의 후보와 이전 draft가 같으면 위에서 성공만 반환한다.
	if (!m_BoxDetailKouku.m_Collider.executionEditId.empty() &&
		!m_BoxDetailKouku.Has_SameColliderSource(m_DraftEditor.Read(), Candidate))
	{
		m_BoxDetailKouku.Invalidate_ColliderBinding();
	}

	Begin_EditHistory();
	m_DraftEditor.Commit_Edit(std::move(Candidate));

	Normalize_Selection();
	Synchronize_EditorFields();

	strOutStatus = string(strSuccessStatus);

	m_strStatus = strOutStatus;

	return true;
}

CKoukuDraftEditor::CKoukuDraftEditor(std::filesystem::path Path) : m_Document(std::move(Path))
{
}

bool_t CKoukuDraftEditor::Reload(string& strStatus)
{
	// 판단 1. 저장 문서를 다시 못 읽으면 성공본으로 채택하지 않는다. 이때도 읽기 전용 행동 참조를 별도로 확보할 수
	// 있어 원본 문제를 고칠 단서를 남긴다.
	if (!m_Document.Reload(strStatus))
	{
		KOUKU_SAYDON_ACTION_REFERENCE_SET References;
		string strReason;

		if (CKoukuSaydonCompositionDocument::Load_ImmutableActionReferences(References, strReason))
		{
			m_ResourceReferences = std::move(References);
		}

		return false;
	}

	Adopt_SavedDocument();

	return true;
}

bool_t CKoukuDraftEditor::Save(KOUKU_SAYDON_COMPOSITION_DOCUMENT& Candidate, bool_t& bMerged, string& strStatus)
{
	if (!m_Document.Save_Atomic(Candidate, strStatus))
	{
		return false;
	}

	Candidate.iRevision = m_Document.Get_LastGood().iRevision;
	bMerged = Candidate != m_Document.Get_LastGood();
	Adopt_SavedDocument();

	return true;
}

bool_t CKoukuDraftEditor::Prepare_Candidate(KOUKU_SAYDON_COMPOSITION_DOCUMENT& Candidate, string& strOutStatus) const
{
	string strParentTimingStatus;

	if (!Synchronize_CompleteParentWindows(m_Draft, Candidate, strParentTimingStatus))
	{
		strOutStatus = "KoukuSaydon edit rejected; draft preserved: " + strParentTimingStatus;
		return false;
	}

	KoukuWorkbenchDetail::Prune_UnreferencedPlacementLogics(Candidate);
	Remove_SingletonPresentationGroups(Candidate);
	Prune_TimelineSelectionGroups(Candidate);

	// 판단 1. 읽기 실패한 행의 원문은 수정할 수 없다. 삭제 또는 source 수리 후 Reload 경로만 허용한다.

	for (const auto& Previous : m_Draft.Patterns)
	{
		if (Previous.strLoadError.empty())
		{
			continue;
		}

		const auto* pCurrent = KoukuWorkbenchDetail::Find_Pattern(Candidate, Previous.strPatternId);

		if (nullptr != pCurrent && *pCurrent != Previous)
		{
			strOutStatus = "Repair and reload the invalid Pattern, or delete it before editing.";
			return false;
		}
	}

	for (const auto& Previous : m_Draft.Folders)
	{
		if (!Previous.strLoadError.empty())
		{
			for (const auto& Current : Candidate.Folders)
			{
				if (Current.strFolderId == Previous.strFolderId && Current != Previous)
				{
					strOutStatus = "Repair and Reload the invalid parent before editing.";
					return false;
				}
			}
		}
	}

	for (const auto& Previous : m_Draft.Bundles)
	{
		if (!Previous.strLoadError.empty())
		{
			for (const auto& Current : Candidate.Bundles)
			{
				if (Current.strBundleId == Previous.strBundleId && Current != Previous)
				{
					strOutStatus = "Repair and Reload the invalid bundle before editing.";
					return false;
				}
			}
		}
	}

	for (auto& Bundle : Candidate.Bundles)
	{
		if (Bundle.strLoadError.empty())
		{
			for (const auto& Member : Bundle.Members)
			{
				if (const auto* pChild = KoukuWorkbenchDetail::Find_Pattern(Candidate, Member.strPatternId);
					pChild && pChild->strAuthoringStatus != "PRODUCT")
				{
					if (const auto* pOldChild = KoukuWorkbenchDetail::Find_Pattern(m_Draft, Member.strPatternId);
						pOldChild && *pChild != *pOldChild)
					{
						Bundle.strAuthoringStatus = "DRAFT";
					}
				}
			}
		}
	}

	string strValidationStatus;

	if (!m_bHasDraft ||
		!CKoukuSaydonCompositionDocument::Validate(Candidate, m_ResourceReferences, strValidationStatus))
	{
		strOutStatus = "KoukuSaydon edit rejected; draft preserved: " + strValidationStatus;
		return false;
	}

	return true;
}

void CKoukuDraftEditor::Commit_Edit(KOUKU_SAYDON_COMPOSITION_DOCUMENT&& Candidate)
{
	m_Draft = std::move(Candidate);
	m_bDirty = true;
	++m_iGeneration;
}

void CKoukuDraftEditor::Restore_History(KOUKU_SAYDON_COMPOSITION_DOCUMENT&& Candidate)
{
	m_bDirty = Candidate != m_Document.Get_LastGood();
	m_Draft = std::move(Candidate);
	++m_iGeneration;
}
void CKoukuDraftEditor::Notify_WorldChanged() noexcept
{
	++m_iGeneration;
}

// 문서 저장소가 읽기와 원자 저장에 성공한 경우에만 새 기준을 채택한다.
void CKoukuDraftEditor::Adopt_SavedDocument()
{
	m_Draft = m_Document.Get_LastGood();
	m_ResourceReferences = m_Document.Get_References();
	m_bHasDraft = true;
	m_bDirty = false;
	++m_iGeneration;
}

NS_END
