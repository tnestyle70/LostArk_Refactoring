// 문서·배치·선택·외부 World snapshot을 편집 단위로 기록하고 pane가 끝난 뒤 복원한다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonActionWorkbench_Internal.h"

using namespace Client::KoukuWorkbenchDetail;

NS_BEGIN(Client)

// Begin/Finish가 같은 draft generation의 불변 문서 snapshot을 공유한다. 선택/overlay는 현재 값으로 따로 복사한다.
// 대표 호출 위치 · CKoukuSaydonActionWorkbench::Begin_EditHistory
CKoukuSaydonActionWorkbench::EDIT_HISTORY_STATE CKoukuSaydonActionWorkbench::Capture_EditHistory(
	const bool prepareWorld)
{
	if (!m_HistoryDocument || m_HistoryDocumentGeneration != Get_DraftGeneration())
	{
		// 판단 1. const snapshot을 shared_ptr로 소유하므로 여러 이력 항목이 같은 세대를 함께 유지할 수 있다. 현재 draft를 고쳐도 이미 기록된 문서 내용은 바뀌지 않는다.
		m_HistoryDocument = std::make_shared<const KOUKU_SAYDON_COMPOSITION_DOCUMENT>(m_DraftEditor.Read());
		m_HistoryDocumentGeneration = Get_DraftGeneration();
	}

	EDIT_HISTORY_STATE state;
	state.document = m_HistoryDocument;
	state.geometry = m_StagedPresentationGeometry;

	if (m_Workbench.m_pAuthoring)
	{
		m_HistoryWorldDocument = m_Workbench.m_pAuthoring->Capture_WorldAnimationHistory(prepareWorld);
	}

	state.worldDocument = m_HistoryWorldDocument;
	state.patternSelection = m_ePatternSelection;
	state.bingoParentBox = m_iBingoParentBox;
	state.bingoEntryWaitMs = m_iBingoEntryWaitMs;
	state.bingoParentEntryId = m_strBingoParentEntryId;
	state.bingoParentReturn = m_bBingoParentReturn;
	state.gate = m_strSelectedGateId;
	state.folder = m_strSelectedFolderId;
	state.bundle = m_strSelectedBundleId;
	state.pattern = m_strSelectedPatternId;
	state.stage = m_strSelectedStageId;
	state.boxes = m_SelectedBoxes;
	state.logic = m_strSelectedLogicId;
	state.summon = m_strSelectedSummonId;
	state.world = m_strSelectedWorldId;
	state.scene = m_strSelectedSceneProfileId;
	state.presentation = m_strSelectedPresentationResourceId;
	state.timelinePattern = m_TimelinePanel.selectionPatternId;
	state.stages = m_TimelinePanel.selectedStageIds;
	state.occurrences = m_TimelinePanel.selectedOccurrenceIds;
	state.cursorPattern = m_TimelinePanel.cursorPatternId;
	state.cursor = m_TimelinePanel.cursorMs;

	return state;
}

// 문서·geometry·World가 같으면 선택/cursor만 달라진 frame을 새 문서 편집으로 기록하지 않는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Document.cpp의 CKoukuSaydonActionWorkbench::Save
void CKoukuSaydonActionWorkbench::Finish_EditHistory(const bool force)
{
	if (!m_EditHistory.Is_Pending())
	{
		return;
	}

	// 판단 1. drag나 숫자 입력이 끝날 때 한 편집으로 묶는다. Save/Undo의 force는 입력 중이어도
	// 현재까지를 먼저 닫는다.
	if (!force && ImGui::GetCurrentContext() && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsAnyItemActive()))
	{
		return;
	}

	m_EditHistory.Commit(
		Capture_EditHistory(),
		[](const auto& before, const auto& after)
		{
			return (before.document == after.document || *before.document == *after.document) &&
				   before.geometry == after.geometry && before.worldDocument == after.worldDocument;
		});
}

// 첫 변경 전 상태를 한 번만 기록한다. 복원 중이거나 이미 진행 중인 drag이면 중첩 이력을 만들지 않는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Document.cpp의 CKoukuSaydonActionWorkbench::Commit_Candidate
void CKoukuSaydonActionWorkbench::Begin_EditHistory(const bool prepareWorld)
{
	if (!m_HistoryRestoring && !m_EditHistory.Is_Pending())
	{
		m_EditHistory.Begin(Capture_EditHistory(prepareWorld));
	}
}

// Undo/Redo가 후보 문서와 geometry를 검증하고 외부 World의 expected snapshot 일치를 확인한다.
// 외부 복원 거부까지는 현재 draft를 유지한다. 성공 뒤에는 preview를 중지하고 stable 선택을 복원한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Undo_Edit
bool CKoukuSaydonActionWorkbench::Restore_EditHistory(
	const EDIT_HISTORY_STATE& state, const EDIT_HISTORY_STATE& expected, string& status)
{
	if (!state.document || !Has_Composition() || Is_PublishRunning() || m_bServerPlayPreparationPending)
	{
		status = "Finish the active save or playback preparation before Undo / Redo.";
		return false;
	}

	auto candidate = *state.document;
	// Undo는 메모리 편집본을 바꾼다. 저장 revision은 현재 baseline에 맞추며 디스크를 과거 파일로 되돌리지 않는다.
	candidate.iRevision = m_DraftEditor.Source().Get_LastGood().iRevision;

	for (const auto& edit : state.geometry)
	{
		auto* pattern = Find_Pattern(candidate, edit.strPatternId);
		const auto* resource = Find_PresentationResource(candidate, edit.Occurrence.strResourceId);

		// 판단 1. pattern의 멤버 PresentationOccurrences에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!pattern || !resource || !Valid_PresentationPlacement(*resource, edit.Occurrence) ||
			!Valid_GameplayColliderScale(*resource, edit.Occurrence))
		{
			status = "Undo / Redo placement failed validation; draft and history are preserved.";
			return false;
		}

		const auto box = std::find_if(
			pattern->PresentationOccurrences.begin(),
			pattern->PresentationOccurrences.end(),
			[&](const auto& row)
			{
				return row.strOccurrenceId == edit.Occurrence.strOccurrenceId &&
					   row.strResourceId == edit.Occurrence.strResourceId;
			});

		// 판단 2. pattern->PresentationOccurrences의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (box == pattern->PresentationOccurrences.end())
		{
			status = "Undo / Redo placement identity is unavailable; draft and history are preserved.";
			return false;
		}

		Copy_PresentationPlacement(
			edit.Occurrence,
			*box,
			resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT ||
				resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER);
	}

	if (!CKoukuSaydonCompositionDocument::Validate(candidate, m_DraftEditor.References(), status))
	{
		return false;
	}

	// 아래 선택 문자열은 move할 수 있도록 이력 원본을 복사한다. shared snapshot 자체는 계속 불변으로 남는다.
	auto restored = state;

	if (state.worldDocument && expected.worldDocument && state.worldDocument != expected.worldDocument)
	{
		if (!m_Workbench.m_pAuthoring || !m_Workbench.m_pAuthoring->Restore_WorldAnimationHistory(
											 expected.worldDocument,
											 state.worldDocument,
											 status))
		{
			return false;
		}

		m_HistoryWorldDocument = state.worldDocument;
		m_WorldAnimationEditsPending = true;
	}

	// 외부 World 복원까지 성공한 뒤 local 반영을 시작한다. 새 Undo 항목이 생기지 않게 복원 중 flag를 둔다.
	m_HistoryRestoring = true;
	Stop_Preview();
	m_DraftEditor.Restore_History(std::move(candidate));
	m_StagedPresentationGeometry.clear();
	m_ePatternSelection = state.patternSelection;
	m_iBingoParentBox = state.bingoParentBox;
	m_iBingoEntryWaitMs = state.bingoEntryWaitMs;
	m_strBingoParentEntryId = state.bingoParentEntryId;
	m_bBingoParentReturn = state.bingoParentReturn;
	m_strSelectedGateId = std::move(restored.gate);
	m_strSelectedFolderId = std::move(restored.folder);
	m_strSelectedBundleId = std::move(restored.bundle);
	m_strSelectedPatternId = std::move(restored.pattern);
	m_strSelectedStageId = std::move(restored.stage);
	m_SelectedBoxes = std::move(restored.boxes);
	m_strSelectedLogicId = std::move(restored.logic);
	m_strSelectedSummonId = std::move(restored.summon);
	m_strSelectedWorldId = std::move(restored.world);
	m_strSelectedSceneProfileId = std::move(restored.scene);
	m_strSelectedPresentationResourceId = std::move(restored.presentation);
	m_TimelinePanel.selectionPatternId = std::move(restored.timelinePattern);
	m_TimelinePanel.selectedStageIds = std::move(restored.stages);
	m_TimelinePanel.selectedOccurrenceIds = std::move(restored.occurrences);
	m_TimelinePanel.cursorPatternId = std::move(restored.cursorPattern);
	m_TimelinePanel.cursorMs = state.cursor;
	// history에는 적용된 정의가 들어 있으므로 오래된 미적용 Logic 입력과 drag 기준은 다시 만든다.
	m_strLogicValueDraftId.clear();
	m_BoxDetailKouku.Invalidate_ColliderBinding();
	m_InlineLogicValueDrafts.clear();
	m_bResourceTreeDirty = true;
	m_TimelinePanel.dragMode = 0;
	m_TimelinePanel.groupDragOccurrenceId.clear();
	Normalize_Selection();
	Synchronize_EditorFields();
	m_HistoryRestoring = false;
	status = "Restored draft and selection. Save keeps this state.";

	return true;
}

// 진행 중 편집을 먼저 닫고 history의 이전 상태를 복원한다. 복원 callback이 거부하면 history 이동도 완료되지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Process_EditHistoryRequest
bool CKoukuSaydonActionWorkbench::Undo_Edit(string& status)
{
	Finish_EditHistory(true);

	const bool changed = m_EditHistory.Undo(
		[&](const auto& state, const auto& expected)
		{
			return Restore_EditHistory(state, expected, status);
		});

	m_strStatus = status;

	return changed;
}

// Undo 이후 다음 상태를 같은 검증/복원 경계로 적용한다. 결과 진단을 세션에 남긴다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Process_EditHistoryRequest
bool CKoukuSaydonActionWorkbench::Redo_Edit(string& status)
{
	Finish_EditHistory(true);

	const bool changed = m_EditHistory.Redo(
		[&](const auto& state, const auto& expected)
		{
			return Restore_EditHistory(state, expected, status);
		});

	m_strStatus = status;

	return changed;
}

// 버튼과 Ctrl+Z/Y는 방향만 예약한다. pane가 문서 행을 읽는 동안 바로 Undo하여 포인터를 무효화하지 않는다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
void CKoukuSaydonActionWorkbench::Render_EditHistoryButtons(const char* id)
{
	m_HistoryWindowFocused = m_HistoryWindowFocused || ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
	ImGui::PushID(id);

	const bool busy = Is_PublishRunning() || m_bServerPlayPreparationPending;
	ImGui::BeginDisabled(busy || !m_EditHistory.Can_Undo());

	// 판단 1. ‘Undo’에 선택 입력이 들어온 프레임에만 m_PendingHistoryDirection에 -1 값을 저장한다.
	if (ImGui::Button("Undo"))
	{
		m_PendingHistoryDirection = -1;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(busy || !m_EditHistory.Can_Redo());

	if (ImGui::Button("Redo"))
	{
		m_PendingHistoryDirection = 1;
	}

	ImGui::EndDisabled();
	ImGui::PopID();

	if (!busy && m_HistoryWindowFocused && !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
		ImGui::GetIO().KeyCtrl)
	{
		if (ImGui::IsKeyPressed(ImGuiKey_Z, false))
		{
			m_PendingHistoryDirection = ImGui::GetIO().KeyShift ? 1 : -1;
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_Y, false))
		{
			m_PendingHistoryDirection = 1;
		}
	}
}

// End_WorkbenchFrame 또는 독립 Render 끝에서 요청을 한 번 소비한다. draft 교체 전에 pane-local 참조가 모두 끝나야 한다.
// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
void CKoukuSaydonActionWorkbench::Process_EditHistoryRequest()
{
	Finish_EditHistory();

	const int direction = std::exchange(m_PendingHistoryDirection, 0);

	// 판단 1. 한 프레임에 예약한 이력 방향을 0으로 되돌리면서 가져온다. 음수는 되돌리기, 양수는 다시 실행으로 한 번만
	// 처리한다.
	if (direction < 0)
	{
		(void)Undo_Edit(m_strStatus);
	}
	else if (direction > 0)
	{
		(void)Redo_Edit(m_strStatus);
	}
}

NS_END
