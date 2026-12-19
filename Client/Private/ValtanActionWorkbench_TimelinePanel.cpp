#include "ValtanPatternTree.h"
#include "Client_StdDefines.h"

// 타임라인 입력과 눈금·box를 그리는 패널이다. 적용할 시간과 소유자는 기존 편집 명령에서 검증한다.
#include "CompositionEditing.h"
#include "imgui.h"
#include "ValtanActionWorkbench.h"
#include "ValtanActionWorkbench_EditSupport.h"
#include "CompositionTimeline.h"
#include "ValtanBossTool.h"
#include "GameInstance.h"
#include "Profiler.h"
#include <cstdio>

using namespace Client::ValtanWorkbenchDetail;

NS_BEGIN(Client::ValtanWorkbenchDetail)
// 이펙트 발생 시각을 재생 기준에 맞는 밀리초 오프셋으로 계산한다.
uint32_t ResolveEffectPlaybackOffsetMs(const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue)
{
	if (cue.bHasPlaybackOffset)
	{
		return cue.iPlaybackOffsetMs;
	}

	return !cue.bUsesStageClock && cue.strEffectAssetId.starts_with("effect.valtan.action.") &&
				   cue.strEffectAssetId.ends_with(".full.restore") &&
				   !cue.strBindingId.starts_with("cue.valtan.composition.")
			   ? cue.iSourceStartMs
			   : 0u;
}

// 선택한 발탄 이펙트 호출의 배치 시각을 타임라인에서 이동한다.
bool_t MoveValtanEffectInvocation(
	Client::CAnimation_Tool* animation,
	Client::CBalanceTool* balance,
	const Client::VALTAN_PATTERN_VIEW& pattern,
	const Client::VALTAN_STAGE_VIEW& sourceStage,
	const Client::VALTAN_PRODUCT_EFFECT_CUE_VIEW& current,
	const vector<Client::CValtanActionWorkbench::TIMELINE_ITEM>& items,
	const uint32_t patternStartMs,
	string& targetStageId,
	string& targetOccurrenceId,
	string& status,
	const optional<uint32_t> fixedPatternEndMs)
{
	using Workbench = Client::CValtanActionWorkbench;
	const Workbench::TIMELINE_ITEM* target = nullptr;

	for (const auto& item : items)
	{
		if (item.eLane ==
				(current.bUsesStageClock ? Workbench::TIMELINE_LANE::STAGE : Workbench::TIMELINE_LANE::ANIMATION) &&
			item.strPatternId == pattern.strPatternId && patternStartMs >= item.iStartMs &&
			patternStartMs < item.iEndMs && (!target || item.iStartMs >= target->iStartMs))
		{
			target = &item;
		}
	}

	// 판단 1. target의 멤버 strStageId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!target || !balance)
	{
		status = current.bUsesStageClock
					 ? "Effect drag must begin inside a Stage; the existing cue was preserved."
					 : "Linked Effect drag must begin inside an Animation box; the existing cue was preserved.";
		return false;
	}

	const auto stage = std::find_if(
		pattern.Stages.begin(),
		pattern.Stages.end(),
		[&](const auto& row)
		{
			return row.strStageId == target->strStageId;
		});

	// 판단 2. pattern.Stages의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (stage == pattern.Stages.end())
	{
		return false;
	}

	const auto clip = std::find_if(
		stage->ClipOccurrences.begin(),
		stage->ClipOccurrences.end(),
		[&](const auto& row)
		{
			return row.strClipOccurrenceId == target->strStableId;
		});

	// 판단 3. stage->ClipOccurrences의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (!current.bUsesStageClock && clip == stage->ClipOccurrences.end())
	{
		return false;
	}

	const double rate = current.bUsesStageClock ? 1.0 : double(clip->fPlayRate);
	auto candidate = current;
	candidate.iPlaybackOffsetMs = ResolveEffectPlaybackOffsetMs(current);
	candidate.bHasPlaybackOffset = true;
	candidate.strStageId = stage->strStageId;
	candidate.strActionId = stage->strActionId;
	candidate.strClipOccurrenceId = current.bUsesStageClock ? string{} : clip->strClipOccurrenceId;
	candidate.iStageDurationMs = stage->iDurationMs;

	const uint64_t sourceMs = (current.bUsesStageClock ? 0u : clip->iSourceStartMs) +
							  static_cast<uint64_t>(std::llround((patternStartMs - target->iStartMs) * rate));

	if (sourceMs > 600000u)
	{
		status = "Effect drag exceeds its source timing bound.";
		return false;
	}

	candidate.iSourceStartMs = static_cast<uint32_t>(sourceMs);

	if (candidate.bUsesStageClock)
	{
		candidate.iStageOffsetMs = candidate.iSourceStartMs;
	}

	candidate.iSourceEndMs =
		current.bHasSourceEnd ? candidate.iSourceStartMs + (current.iSourceEndMs - current.iSourceStartMs) : 0u;

	if (fixedPatternEndMs)
	{
		if (*fixedPatternEndMs <= patternStartMs)
		{
			return false;
		}

		candidate.bHasSourceEnd = true;
		candidate.strStopPolicy = "cue_end";
		candidate.eStopPolicy = EFFECT_STOP_POLICY::CUE_END;

		const uint64_t end =
			sourceMs + static_cast<uint64_t>(std::llround((*fixedPatternEndMs - patternStartMs) * rate));

		if (end > 600000u)
		{
			status = "Effect end exceeds 600000 ms; the cue was preserved.";
			return false;
		}

		candidate.iSourceEndMs = static_cast<uint32_t>(end);
	}

	if (!ValidateValtanEffectInvocationClock(animation, *stage, candidate, status))
	{
		return false;
	}

	bool_t applied = false;

	if (stage->strStageId == sourceStage.strStageId)
	{
		applied = balance->Update_ValtanStageEffectCue(
			pattern.strPatternId,
			stage->strStageId,
			stage->strActionId,
			current.strBindingId,
			current.strOccurrenceId,
			candidate,
			status);
	}
	else
	{
		if (!current.strBindingId.starts_with("cue.valtan.composition."))
		{
			status = "Moving a source-owned cue across Stages requires an independent composition invocation.";
			return false;
		}

		candidate.strBindingId = BuildNextCompositionEffectCueId(pattern, *stage);

		// 판단 4. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
		if (candidate.strBindingId.empty())
		{
			status = "No free destination Effect invocation identity.";
			return false;
		}

		candidate.strOccurrenceId = candidate.strBindingId + ".occurrence.01";
		applied = balance->Apply_ValtanCompositionDraftTransaction(
			[&](string& message)
			{
				return balance->Remove_ValtanStageEffectCue(
						   pattern.strPatternId,
						   sourceStage.strStageId,
						   sourceStage.strActionId,
						   current.strBindingId,
						   current.strOccurrenceId,
						   current.strEffectAssetId,
						   current.strClipOccurrenceId,
						   message) &&
					   balance->Add_ValtanStageEffectCue(
						   pattern.strPatternId,
						   stage->strStageId,
						   stage->strActionId,
						   candidate,
						   message);
			},
			status);
	}

	if (applied)
	{
		targetStageId = stage->strStageId;
		targetOccurrenceId = candidate.strOccurrenceId;
		status = "Moved Effect to " + targetStageId + " at Pattern " + std::to_string(patternStartMs) +
				 " ms. The current draft is ready for Preview; Save commits it.";
	}

	return applied;
}
NS_END

NS_BEGIN(Client)
// 공통 툴바는 패널의 행 차용이 끝났을 때 호출한다. 이 프레임의 읽기·수정 승인과 현재 선택을
// 다시 확인한 뒤 같은 이동 시계와 초안 transaction을 쓴다. 서버 재생은 Boss Tool이 소유한다.
bool CValtanActionWorkbench::Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION action, string& status)
{
	if (!m_bWorkbenchFrameActive)
	{
		status = "Open the Valtan timeline before using its toolbar.";
		return false;
	}

	if (action == COMPOSITION_WORKBENCH_ACTION::DELETE_SELECTION)
	{
		if (!m_bWorkbenchFramePatternMutationAdmitted || m_TimelineSelection.empty() || !m_pBalanceTool ||
			m_iWorkbenchFrameDraftGeneration != m_pBalanceTool->Get_ValtanDraftGeneration())
		{
			status = "Select editable boxes in the current Valtan draft.";
			return false;
		}

		// 단일·다중 삭제 모두 선택 ID와 허용된 행을 검증하는 기존 transaction에 맡긴다.
		return Delete_SelectedBoxes(m_strSelectedPatternId, status);
	}

	// 판단 1. m_pAnimationTool의 멤버 Stop_ValtanCompositionPattern에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pAnimationTool || IsValtanServerPlaybackBusy(m_pValtanBossTool))
	{
		status = "The local Valtan preview player is unavailable while Server playback owns the timeline.";
		return false;
	}

	if (action == COMPOSITION_WORKBENCH_ACTION::STOP_PREVIEW)
	{
		m_PendingLocalPreview.reset();
		m_pAnimationTool->Stop_ValtanCompositionPattern(status);
		m_iPlayheadMs = 0u;
		m_iPreviewDraftGeneration = 0u;
		return true;
	}

	const auto preview = m_pAnimationTool->Get_ValtanCompositionPreviewState();

	if (preview.bSourceSequencePlaying)
	{
		const auto cursor = m_iPlayheadMs < preview.iDurationMs ? m_iPlayheadMs : 0u;

		m_BoneEditor.Stop();
		return m_pAnimationTool->Seek_ValtanCompositionSourceSequence(cursor, false, status);
	}

	if (!m_bWorkbenchFrameLocalPreviewAdmitted || !m_pWorkbenchFramePattern ||
		m_pWorkbenchFramePattern->strPatternId != m_strSelectedPatternId)
	{
		status = "Select an admitted Valtan pattern for local preview.";
		return false;
	}

	const auto cursor = m_iPlayheadMs < m_iTimelineDurationMs ? m_iPlayheadMs : 0u;

	return Seek_EffectivePreview(*m_pWorkbenchFramePattern, cursor, false, status);
}

// 다중 선택한 박스에 같은 이동량을 적용해 타임라인 상대 배치를 유지한다.
bool CValtanActionWorkbench::Move_SelectedBoxes(const string& patternId, int64_t deltaMs, string& status)
{
	const auto* pattern = Find_PatternById(patternId);

	if (!pattern)
	{
		status = "The selected pattern changed before the box move.";
		return false;
	}

	return Apply_TimelineGroupEdit(*pattern, TIMELINE_GROUP_EDIT::MOVE_BOXES, deltaMs, status);
}

bool CValtanActionWorkbench::Delete_SelectedBoxes(const string& patternId, string& status)
{
	// 저작 중 추가한 Stage는 저장본에 없을 수 있다. 현재 프레임이면 같은 draft 세대의 읽기 사본을 쓴다.
	const auto* pattern =
		m_bWorkbenchFrameActive && m_pWorkbenchFramePattern && m_pWorkbenchFramePattern->strPatternId == patternId
			? m_pWorkbenchFramePattern
			: Find_PatternById(patternId);

	// 판단 1. pattern의 멤버 bManualServerTest에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!pattern)
	{
		status = "The selected pattern changed before box deletion.";
		return false;
	}

	// Stage 삭제는 종속된 clip·cue도 하나의 transaction으로 처리한다.
	const bool hasStage = std::any_of(
		m_TimelineSelection.begin(),
		m_TimelineSelection.end(),
		[](const auto& key)
		{
			return key.eOwner == DETAIL_OWNER::GAMEPLAY_STAGE && key.strStableId == key.strStageId;
		});

	if (hasStage)
	{
		if (!pattern->bManualServerTest)
		{
			status = "Stage deletion is available only for manual test patterns.";
			return false;
		}

		return Delete_SelectedStages(*pattern, status);
	}

	if (m_TimelineSelection.size() == 1u)
	{
		const auto& key = m_TimelineSelection.front();
		const auto* stage = Find_SelectedStage(pattern);
		const auto row = std::find_if(
			m_TimelineItems.begin(),
			m_TimelineItems.end(),
			[&](const TIMELINE_ITEM& item)
			{
				return Timeline_SelectionKey(item) == key;
			});

		// 판단 2. m_TimelineItems의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (!stage || key.strPatternId != patternId || key.strStageId != stage->strStageId ||
			!Read_SelectedBox().Matches(key.eOwner, key.strStableId) || row == m_TimelineItems.end() || !row->bEditable)
		{
			status = "The selected timeline box is stale or read-only.";
			return false;
		}

		return Delete_SelectedTimelineBox(*pattern, *stage, status);
	}

	return Apply_TimelineGroupEdit(*pattern, TIMELINE_GROUP_EDIT::DELETE_BOXES, 0, status);
}

// 선택 Stage(없으면 첫 Stage)에 트랙별 리소스를 추가하는 + 버튼 줄이다. 공용 시퀀서의 행 이름 칸에는 접기 버튼만 두므로
// 기존 행별 + 버튼을 시간축 위 한 줄로 옮겼다. Collider는 기존 박스가 있거나 Add가 허용된 Stage에서만 연다.
// 호출 위치 · CValtanActionWorkbench::Render_Timeline
bool_t CValtanActionWorkbench::Render_LaneAuthoringButtons(
	const VALTAN_PATTERN_VIEW& Pattern, const bool_t bPatternMutationAdmitted)
{
	static constexpr array<TIMELINE_LANE, 11> LANE_ORDER = {
		TIMELINE_LANE::STAGE,
		TIMELINE_LANE::ANIMATION,
		TIMELINE_LANE::LOGIC,
		TIMELINE_LANE::SUMMON,
		TIMELINE_LANE::WORLD,
		TIMELINE_LANE::SCENE_PROFILE,
		TIMELINE_LANE::EFFECT,
		TIMELINE_LANE::SOUND,
		TIMELINE_LANE::CAMERA,
		TIMELINE_LANE::COLLIDER,
		TIMELINE_LANE::LIGHT,
	};
	static_assert(LANE_ORDER.size() == static_cast<size_t>(TIMELINE_LANE::COUNT));
	const VALTAN_STAGE_VIEW* pLaneStage = Find_SelectedStage(&Pattern);

	if (nullptr == pLaneStage && !Pattern.Stages.empty())
	{
		pLaneStage = &Pattern.Stages.front();
	}

	CBalanceTool::PATTERN_STAGE_EDIT LaneColliderDraft;
	string LaneColliderDraftStatus;
	const bool_t bLaneColliderDraftReady = nullptr != pLaneStage && nullptr != m_pBalanceTool &&
										   m_pBalanceTool->Get_ValtanStageDraft(
											   Pattern.strPatternId,
											   pLaneStage->strStageId,
											   LaneColliderDraft,
											   LaneColliderDraftStatus);
	const bool_t bLaneColliderExists = bLaneColliderDraftReady ? "NONE" != LaneColliderDraft.hitShape
															   : (nullptr != pLaneStage && pLaneStage->Has_HitShape());

	ImGui::TextDisabled("Add to %s:", nullptr == pLaneStage ? "(no Stage)" : pLaneStage->strStageId.c_str());

	const ImGuiStyle& Style = ImGui::GetStyle();
	const float fRightX = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
	bool_t bClicked = false;
	char Label[48]{};

	for (const TIMELINE_LANE eLane : LANE_ORDER)
	{
		std::snprintf(Label, sizeof(Label), "+ %s", Lane_Label(eLane));

		// 창 폭을 넘는 버튼은 다음 줄로 내린다.
		const float fButtonWidth = ImGui::CalcTextSize(Label).x + Style.FramePadding.x * 2.f;

		if (ImGui::GetItemRectMax().x + Style.ItemSpacing.x + fButtonWidth <= fRightX)
		{
			ImGui::SameLine();
		}

		ImGui::PushID(static_cast<int32_t>(eLane));

		const bool_t bColliderLaneButtonAdmitted =
			TIMELINE_LANE::COLLIDER != eLane || bLaneColliderExists ||
			(bPatternMutationAdmitted && bLaneColliderDraftReady && LaneColliderDraft.colliderAddAdmitted);

		ImGui::BeginDisabled(nullptr == pLaneStage || !bColliderLaneButtonAdmitted);

		if (ImGui::SmallButton(Label) && nullptr != pLaneStage)
		{
			Request_LaneAuthoring(eLane, Pattern, *pLaneStage);
			bClicked = true;
		}

		ImGui::EndDisabled();

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			if (TIMELINE_LANE::COLLIDER != eLane)
			{
				ImGui::SetTooltip("Open %s authoring/detail for the selected Stage.", Lane_Label(eLane));
			}
			else if (bLaneColliderExists)
			{
				ImGui::SetTooltip("Open the existing Server collider geometry and timing Details.");
			}
			else if (bColliderLaneButtonAdmitted)
			{
				ImGui::SetTooltip("Create a Server collider box on the selected Stage.");
			}
			else if (nullptr != pLaneStage && "WAIT" == pLaneStage->strSequenceRole)
			{
				ImGui::SetTooltip("WAIT is clock-only; a Server collider cannot be added here.");
			}
			else if (bLaneColliderDraftReady && LaneColliderDraft.colliderAddAdmitted && !bPatternMutationAdmitted)
			{
				ImGui::SetTooltip(
					"Collider Add requires the admitted mutable Pattern view. Reload Canonical before editing this manual test Stage.");
			}
			else if (bLaneColliderDraftReady)
			{
				ImGui::SetTooltip(
					"%s is %s. New collider Add is unavailable; create or select a non-WAIT manual test Stage.",
					Pattern.strPatternId.c_str(),
					Client::Get_ValtanPatternModeLabel(Pattern.strAdmissionState));
			}
			else if (!LaneColliderDraftStatus.empty())
			{
				ImGui::SetTooltip("Collider Add unavailable: %s", LaneColliderDraftStatus.c_str());
			}
			else
			{
				ImGui::SetTooltip(
					"Canonical Stages without a hit are add-locked. Create or select a non-WAIT manual test Stage.");
			}
		}

		ImGui::PopID();

		// 판단 2. 소유 도구가 바뀌었을 수 있으니 이번 프레임의 Stage 포인터를 더 쓰지 않는다.
		if (bClicked)
		{
			break;
		}
	}

	return bClicked;
}

// 직접 호출 · CValtanActionWorkbench::Render_DocumentTimeline(ValtanActionWorkbench.cpp)
void CValtanActionWorkbench::Render_Timeline(
	const VALTAN_PATTERN_VIEW* const pPattern,
	const bool_t bLocalPreviewAdmitted,
	const bool_t bMutationAdmitted,
	const bool_t bPatternMutationAdmitted)
{
	const bool_t bHasUnsavedChanges =
		m_bAuthoringDraftDirty || m_bPatternSoundDependencyDirty || m_CombatObjectSounds.bDraftDirty ||
		CEffectV2Catalog::Get().Has_BossValtanBindingDraft() || Has_PendingSelectedEffectDetails(pPattern);

	const bool_t bSaveJobBlocking = m_pBalanceTool && (m_pBalanceTool->Is_ValtanSaveJobBlockingAuthoring() ||
													   m_pBalanceTool->Is_ServerRuntimeSetPublishRunning());

	ImGui::BeginDisabled(!pPattern || !bPatternMutationAdmitted || !bHasUnsavedChanges || bSaveJobBlocking);

	// 판단 1. ‘Save’에 선택 입력이 들어온 프레임에만 m_bPublishWithPendingSave에 false 값을 저장한다.
	if (ImGui::Button("Save##CompositionSequencer"))
	{
		m_bPublishWithPendingSave = false;
		m_bSavePatternRequested = true;
	}

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Save current edits to source. Published runtime files and the active Server revision are shown below.");
	}

	const bool keyboard =
		ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput;

	if (keyboard && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false) && pPattern &&
		bPatternMutationAdmitted && bHasUnsavedChanges && !bSaveJobBlocking)
	{
		m_bPublishWithPendingSave = false;
		m_bSavePatternRequested = true;
	}

	ImGui::EndDisabled();

	CAnimation_Tool::COMPOSITION_PREVIEW_STATE Preview;

	if (m_pAnimationTool)
	{
		m_pAnimationTool->Set_ValtanCompositionLoop(m_bLoopPreview);
		Preview = m_pAnimationTool->Get_ValtanCompositionPreviewState();
	}

	const bool serverPlayback = IsValtanServerPlaybackBusy(m_pValtanBossTool);
	const bool sourcePreview = !serverPlayback && Preview.bSourceSequencePlaying;

	Synchronize_ServerPatternPlayback(pPattern);

	const bool matchingPreview = !serverPlayback && Preview.bPlaying &&
								 (sourcePreview || (pPattern && Preview.strPatternId == pPattern->strPatternId));

	if (matchingPreview)
	{
		m_iPlayheadMs = Preview.iPositionMs;
	}

	const uint32_t duration = sourcePreview ? Preview.iDurationMs : m_iTimelineDurationMs;
	const bool canPreview =
		m_pAnimationTool && !serverPlayback && (sourcePreview || (pPattern && bLocalPreviewAdmitted));

	ImGui::SameLine();
	ImGui::BeginDisabled(!canPreview);

	if (ImGui::Button("Play Preview"))
	{
		(void)Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION::PLAY_PREVIEW, m_strStatus);
	}

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Preview the current draft from the cursor using the selected Server Stage path. Pause and seek inspect presentation; damage and live player decisions require Play Pattern.");
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!canPreview || !matchingPreview);

	if (ImGui::Button(Preview.bPaused ? "Resume" : "Pause"))
	{
		const uint32_t cursor = Preview.bPaused && m_iPlayheadMs >= duration ? 0u : m_iPlayheadMs;

		if (sourcePreview)
		{
			(void)m_pAnimationTool->Seek_ValtanCompositionSourceSequence(cursor, !Preview.bPaused, m_strStatus);
		}
		else
		{
			(void)Seek_EffectivePreview(*pPattern, cursor, !Preview.bPaused, m_strStatus);
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!m_pAnimationTool || serverPlayback);

	if (ImGui::Button("Reset"))
	{
		(void)Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION::STOP_PREVIEW, m_strStatus);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	//Server 재생은 Boss Tool과 같은 저장 Pattern 명령이다. 편집 draft의 admission은 재생 권한이 아니다.
	//실제 Product·Sound·Server revision 검사는 버튼을 누를 때 공용 명령에서 수행한다.
	ImGui::BeginDisabled(!pPattern || !m_pValtanBossTool || bSaveJobBlocking || serverPlayback);

	if (ImGui::Button("Play Pattern"))
	{
		(void)Play_ServerVerification(*pPattern, m_strStatus);
	}

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Same as Valtan Boss Tool: Play Selected Pattern (Keep Arena). Runs the saved Server Pattern after Product, Sound and Server revision checks. Keeps the arena and preserves unsaved local drafts; Save & Publish is required to change the Server Pattern.");
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	Render_EditHistoryButtons("TimelineHistory");
	ImGui::SameLine();
	ImGui::Checkbox("Loop", &m_bLoopPreview);
	ImGui::SameLine();
	ImGui::TextDisabled(
		"%s | %.3f / %.3f s%s%s",
		bHasUnsavedChanges ? "Unsaved source edits" : "Source saved",
		m_iPlayheadMs * 0.001,
		duration * 0.001,
		matchingPreview && Preview.bPaused ? " (paused)" : "",
		serverPlayback  ? " | Server Pattern"
		: sourcePreview ? " | source clip"
						: "");

	const float publishWidth = ImGui::CalcTextSize("Save & Publish").x + ImGui::GetStyle().FramePadding.x * 2.f;
	const float publishAfterStatus =
		ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + ImGui::GetStyle().ItemSpacing.x;

	ImGui::SameLine((std::max)(publishAfterStatus, ImGui::GetWindowContentRegionMax().x - publishWidth));
	ImGui::BeginDisabled(!pPattern || !bPatternMutationAdmitted || bSaveJobBlocking);

	if (ImGui::Button("Save & Publish##CompositionSequencer"))
	{
		m_bPublishWithPendingSave = true;
		m_bSavePatternRequested = true;
	}

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"Save current edits, validate and publish that exact revision. Already saved source can also be published here. Server activation still requires the matching runtime revision.");
	}

	ImGui::EndDisabled();

	const bool_t bPublishedSource =
		!bHasUnsavedChanges &&
		(m_bProductSourceReady || (VALTAN_POST_SAVE_STATE::PUBLISHED_RESTART_REQUIRED == m_Publish.phase &&
								   m_Publish.sourceRevision == m_strPinnedCanonicalSourceRevision));
	LostArk::Shared::GameplayDataRevision ActiveRevision{};
	string ActiveRevisionStatus;
	const bool_t bServerRevisionObserved =
		m_pValtanBossTool &&
		m_pValtanBossTool->Observe_ServerActivePatternRevision(ActiveRevision, ActiveRevisionStatus);
	const bool_t bPublishJobRunning = (0u != m_Publish.jobId && m_Publish.publishRuntime) ||
									  (m_pBalanceTool && m_pBalanceTool->Is_ServerRuntimeSetPublishRunning());
	const char* publishState = bPublishJobRunning ? "running"
							   : VALTAN_POST_SAVE_STATE::PUBLISH_FAILED == m_Publish.phase ||
									   VALTAN_POST_SAVE_STATE::APPLY_FAILED == m_Publish.phase
								   ? "failed"
							   : bPublishedSource   ? "published"
							   : bHasUnsavedChanges ? "pending after save"
													: "pending";

	ImGui::TextWrapped(
		"Source: %s | Publish: %s | Server Play: %s",
		bHasUnsavedChanges                                ? "unsaved edits"
		: VALTAN_VIEW_ADMISSION::ADMITTED == m_eAdmission ? "saved"
														  : "not admitted",
		publishState,
		bServerRevisionObserved ? "connected; revision checked on Play"
		: !bPublishedSource && VALTAN_VIEW_ADMISSION::ADMITTED == m_eAdmission
			? "waiting for published source; Source Save and local Preview are available"
		: ActiveRevisionStatus.empty() ? "unavailable"
									   : ActiveRevisionStatus.c_str());

	if (bHasUnsavedChanges)
	{
		ImGui::TextDisabled("Play Pattern uses the saved Server Pattern; unsaved local drafts are preserved.");
	}

	if (sourcePreview)
	{
		ImGui::TextDisabled(
			"Previewing a source animation. Open its owning Pattern from Resources to view and edit the complete effect sequence.");
	}

	if (ImGui::TreeNode("Save / Publish details"))
	{
		Render_PostSaveState();

		if (m_pBalanceTool)
		{
			ImGui::BeginDisabled(
				bHasUnsavedChanges || m_bSavePatternRequested || serverPlayback || Preview.bPlaying ||
				m_Publish.jobId != 0u);
			m_pBalanceTool->Render_CatalogCommands();
			ImGui::EndDisabled();
		}

		ImGui::BeginDisabled(!m_pBalanceTool || bSaveJobBlocking || m_Publish.jobId != 0u);

		if (ImGui::Button("Validate Pattern Files"))
		{
			m_pBalanceTool->Process_ValtanReadablePatterns(false, m_strPinnedCanonicalSourceRevision, m_strStatus);
		}

		ImGui::SameLine();
		ImGui::BeginDisabled(
			!bPatternMutationAdmitted || bHasUnsavedChanges || m_bSavePatternRequested || serverPlayback ||
			Preview.bPlaying || m_strPinnedCanonicalSourceRevision.empty());

		if (ImGui::Button("Apply Pattern Files & Reload") &&
			m_pBalanceTool->Process_ValtanReadablePatterns(true, m_strPinnedCanonicalSourceRevision, m_strStatus))
		{
			// 이 프레임에서 사용 중인 패턴은 모든 패널을 그린 뒤 교체한다. 게시가 끝날 때까지 서버는 그대로 둔다.
			m_bProductSourceReady = false;
			m_bWorkbenchReloadRequested = CEffectV2Catalog::Get().Discard_BossValtanBindingDraftAndReload(m_strStatus);

			if (!m_bWorkbenchReloadRequested)
			{
				m_eAdmission = VALTAN_VIEW_ADMISSION::STALE_PRESERVED;
				m_strStatus = "Files saved. Reload Effect V2 and canonical source before editing. " + m_strStatus;
			}
		}

		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip(
				"Save Data/Bosses/Valtan edits to the Valtan sources, then reload. Publish separately. Finish existing drafts and stop playback first.");
		}

		ImGui::EndDisabled();
		ImGui::EndDisabled();

		if (!m_strStatus.empty())
		{
			ImGui::TextWrapped("%s", m_strStatus.c_str());
		}

		if (!m_bProductSourceReady)
		{
			ImGui::TextWrapped("Publish required: %s", m_strProductReadiness.c_str());
		}

		ImGui::TreePop();
	}

	if (!m_strCinematicPreviewStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strCinematicPreviewStatus.c_str());
	}

	if (!m_strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
	}

	int32_t iPreviewPath = static_cast<int32_t>(m_ePreviewPath);
	ImGui::SetNextItemWidth(250.f);
	ImGui::BeginDisabled(serverPlayback);

	if (ImGui::Combo(
			"Preview Branch",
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

	const uint32_t iFitDurationMs = (std::min)(m_iTimelineDurationMs, MAX_TIMELINE_RENDER_DURATION_MS);
	const float fFitClockWidth =
		(std::max)(1.f,
				   ImGui::GetContentRegionAvail().x - TIMELINE_LANE_LABEL_WIDTH - TIMELINE_CANVAS_END_PADDING_PX -
					   ImGui::GetStyle().ScrollbarSize - ImGui::GetStyle().ChildBorderSize * 2.f);

	ImGui::SetNextItemWidth(220.f);

	if (ImGui::SliderFloat(
			"Zoom (px/sec)",
			&m_TimelinePanel.pixelsPerSecond,
			1.f,
			500.f,
			"%.0f",
			ImGuiSliderFlags_Logarithmic))
	{
		m_TimelinePanel.pixelsPerSecond = (std::clamp)(m_TimelinePanel.pixelsPerSecond, 1.f, 500.f);
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(0u == m_iTimelineDurationMs);

	if (ImGui::Button("Fit Timeline") && 0u < iFitDurationMs)
	{
		m_TimelinePanel.pixelsPerSecond =
			(std::clamp)(fFitClockWidth * 1000.f / static_cast<float>(iFitDurationMs), 1.f, 500.f);
	}

	ImGui::EndDisabled();

	if (!m_bSharedPaneRendering)
	{
		ImGui::SameLine();

		if (ImGui::Button(m_TimelinePanel.maximized ? "Restore Timeline" : "Maximize Timeline"))
		{
			if (m_TimelinePanel.maximized)
			{
				m_TimelinePanel.maximized = false;
			}
			else
			{
				m_TimelinePanel.maximized = true;
			}
		}
	}

	if (nullptr == pPattern)
	{
		ImGui::TextDisabled("Select one Pattern to build its joined tracks.");
		return;
	}

	const VALTAN_STAGE_VIEW* const pSelectedStage = Find_SelectedStage(pPattern);
	ImGui::BeginDisabled(
		nullptr == pSelectedStage || nullptr == m_pAnimationTool || serverPlayback || !bLocalPreviewAdmitted);

	if (ImGui::Button("Play Selected Stage (All Slots)") && nullptr != pSelectedStage)
	{
		const array<VALTAN_PATTERN_PREVIEW_PATH, 6u> CandidatePaths = {
			m_ePreviewPath,
			VALTAN_PATTERN_PREVIEW_PATH::NORMAL,
			VALTAN_PATTERN_PREVIEW_PATH::COUNTER_GROGGY,
			VALTAN_PATTERN_PREVIEW_PATH::WALL_GROGGY,
			VALTAN_PATTERN_PREVIEW_PATH::PART_BREAK,
			VALTAN_PATTERN_PREVIEW_PATH::CAPTURE_SUCCESS,
		};
		bool_t bFoundPath = false;
		uint32_t iSelectedStageStartMs = 0u;
		set<VALTAN_PATTERN_PREVIEW_PATH> TriedPaths;
		string Status;

		for (const VALTAN_PATTERN_PREVIEW_PATH eCandidatePath : CandidatePaths)
		{
			// 판단 3. TriedPaths의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (!TriedPaths.insert(eCandidatePath).second)
			{
				continue;
			}

			vector<const VALTAN_STAGE_VIEW*> CandidateStages;

			if (!CValtanPatternTree::Build_PreviewStagePath(*pPattern, eCandidatePath, CandidateStages, Status))
			{
				continue;
			}

			uint64_t iStageStartMs = 0u;

			for (const VALTAN_STAGE_VIEW* const pCandidateStage : CandidateStages)
			{
				// 판단 4. pCandidateStage의 멤버 strActionId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
				if (nullptr == pCandidateStage)
				{
					continue;
				}

				if (pCandidateStage->strActionId == pSelectedStage->strActionId)
				{
					m_ePreviewPath = eCandidatePath;
					iSelectedStageStartMs = static_cast<uint32_t>(SaturatingU32(iStageStartMs));
					bFoundPath = true;
					break;
				}

				iStageStartMs += pCandidateStage->iDurationMs;
			}

			if (bFoundPath)
			{
				break;
			}
		}

		if (bFoundPath)
		{
			m_iPreviewDraftGeneration = 0u;
			Invalidate_TimelineCache();
			m_iPlayheadMs = iSelectedStageStartMs;
			(void)Seek_EffectivePreview(*pPattern, iSelectedStageStartMs, false, Status);
		}
		else
		{
			Status = "Selected Stage is not reachable on any admitted preview branch.";
		}

		m_strStatus = std::move(Status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled(
		"Starts this Stage on the Arena Clone with Animation, Effect and collider mirror joined on one clock.");

	if (ImGui::CollapsingHeader("Animation resource to Stage"))
	{
		const auto SelectedSequence = std::find_if(
			m_AnimationPanel.sequences.begin(),
			m_AnimationPanel.sequences.end(),
			[this](const CAnimation_Tool::COMPOSITION_SEQUENCE_VIEW& Sequence)
			{
				return Sequence.strStableId == m_AnimationPanel.selectedStableId;
			});

		ImGui::SeparatorText("Selected Sequence -> Selected Stage");

		if (SelectedSequence == m_AnimationPanel.sequences.end())
		{
			ImGui::TextDisabled(
				"Choose one Animation resource on the left; click an Animation block below to choose its Stage.");
		}
		else
		{
			ImGui::Text("%s | %zu clips", SelectedSequence->strDisplayName.c_str(), SelectedSequence->Clips.size());
			ImGui::SameLine();
			ImGui::TextDisabled(
				"-> %s",
				nullptr == pSelectedStage ? "select a Stage" : pSelectedStage->strStageId.c_str());
			ImGui::BeginDisabled(nullptr == m_pAnimationTool);

			if (ImGui::Button("Preview Candidate on Arena Clone"))
			{
				string Status;

				if (m_pAnimationTool->Preview_ValtanCompositionSequence(
						SelectedSequence->iSkillId,
						SelectedSequence->iSequenceIndex,
						Status))
				{
					m_bPreviewOwnerClaimRequested = true;
				}

				m_strStatus = std::move(Status);
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(nullptr == pSelectedStage || !bPatternMutationAdmitted);

			if (ImGui::Button("Replace Stage Slots"))
			{
				(void)Apply_SelectedSequenceToStage(*pPattern, *pSelectedStage, false);
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!bPatternMutationAdmitted);

			if (ImGui::Button("Append to Pattern End"))
			{
				(void)Append_SelectedSequenceToPattern(*pPattern);
				ImGui::EndDisabled();
				return;
			}

			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(nullptr == m_pAnimationTool || !bPatternMutationAdmitted);

			if (ImGui::Button("Use for Create New Pattern"))
			{
				string Status;

				if (m_pAnimationTool->Stage_ValtanCompositionIntakeSequence(
						SelectedSequence->iSkillId,
						SelectedSequence->iSequenceIndex,
						nullptr == pPattern ? string{} : pPattern->strPatternId,
						nullptr == pSelectedStage ? string{} : pSelectedStage->strStageId,
						Status))
				{
					m_bPatternsWindowVisible = true;
					m_iRequestedPatternTab = 1;
				}

				m_strStatus = std::move(Status);
			}

			ImGui::EndDisabled();
		}
	}

	Prune_TimelineSelection();

	const auto selectedBoxIt = std::find_if(
		m_TimelineItems.begin(),
		m_TimelineItems.end(),
		[this, pPattern, pSelectedStage](const TIMELINE_ITEM& Item)
		{
			return pSelectedStage && Item.strPatternId == pPattern->strPatternId &&
				   Item.strStageId == pSelectedStage->strStageId && Item.eLane != TIMELINE_LANE::STAGE &&
				   Read_SelectedBox().Matches(Item.eOwner, Item.strStableId);
		});

	// 버튼 callback에서 preview를 다시 준비하면 timeline cache가 재생성될 수 있다.
	const optional<TIMELINE_ITEM> SelectedTimelineBox =
		selectedBoxIt != m_TimelineItems.end() ? optional<TIMELINE_ITEM>{*selectedBoxIt} : nullopt;
	const bool_t bTimelineBoxSelected = SelectedTimelineBox.has_value();
	const bool_t bGroupSelection = m_TimelineSelection.size() > 1u;
	const bool_t bSelectedSoundBox = bTimelineBoxSelected && DETAIL_OWNER::SOUND == SelectedTimelineBox->eOwner;
	const bool_t bSelectedV2Box = bTimelineBoxSelected && SelectedTimelineBox->bEffectV2Binding;
	const bool_t bSelectedLogicBox = bTimelineBoxSelected &&
									 DETAIL_OWNER::GAMEPLAY_STAGE == SelectedTimelineBox->eOwner &&
									 TIMELINE_LANE::LOGIC == SelectedTimelineBox->eLane;
	const bool_t bSelectedColliderBox = bTimelineBoxSelected &&
										DETAIL_OWNER::GAMEPLAY_STAGE == SelectedTimelineBox->eOwner &&
										TIMELINE_LANE::COLLIDER == SelectedTimelineBox->eLane;
	const bool_t bSelectedStatusBox =
		bSelectedLogicBox && string::npos != SelectedTimelineBox->strStableId.find("/action/SET_");
	const bool_t bSelectedReadOnlyBox = bTimelineBoxSelected && !SelectedTimelineBox->bEditable;
	const bool_t bSelectedDuplicateOwner =
		bTimelineBoxSelected &&
		(SelectedTimelineBox->eOwner == DETAIL_OWNER::ANIMATION ||
		 SelectedTimelineBox->eOwner == DETAIL_OWNER::EFFECT || SelectedTimelineBox->eOwner == DETAIL_OWNER::SOUND ||
		 (SelectedTimelineBox->eLane == TIMELINE_LANE::COLLIDER &&
		  SelectedTimelineBox->strStableId == SelectedTimelineBox->strStageId + "/collider"));
	const bool_t bSelectedBoxMutationAdmitted =
		bTimelineBoxSelected && !bSelectedReadOnlyBox &&
		(bSelectedV2Box ? bMutationAdmitted : (bSelectedSoundBox ? bMutationAdmitted : bPatternMutationAdmitted));

	ImGui::SeparatorText("Selected Box");

	const bool_t bCanReorderSelection =
		m_TimelineSelection.empty()
			? (m_eDetailOwner == DETAIL_OWNER::ANIMATION ||
			   (m_eDetailOwner == DETAIL_OWNER::GAMEPLAY_STAGE && pSelectedStage &&
				m_strSelectedStableId == pSelectedStage->strStageId))
			: std::all_of(
				  m_TimelineSelection.begin(),
				  m_TimelineSelection.end(),
				  [](const auto& key)
				  {
					  return key.eOwner == DETAIL_OWNER::ANIMATION ||
							 (key.eOwner == DETAIL_OWNER::GAMEPLAY_STAGE && key.strStableId == key.strStageId);
				  });

	ImGui::BeginDisabled(
		!bCanReorderSelection || !bPatternMutationAdmitted || !pPattern->bManualServerTest || bSaveJobBlocking);

	const int32_t reorderDirection = CompositionTimeline::Render_ReorderButtons("ValtanSequencerSelection");
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled("Move selected Stages and their Animation together by one slot.");

	if (reorderDirection != 0)
	{
		(void)Reorder_SelectedStages(*pPattern, reorderDirection, m_strStatus);
		return; // 소유 도구 transaction과 preview 갱신이 끝난 뒤 view를 다시 조회한다.
	}

	ImGui::TextDisabled(
		"Drag empty track space to select boxes. Shift adds to selection; Esc cancels. Drag a selected box to move it.");

	if (bGroupSelection)
	{
		ImGui::Text("%zu boxes selected", m_TimelineSelection.size());
		ImGui::TextDisabled(
			"Move, Copy, Paste, Duplicate and Delete apply to the selected boxes together. Animation moves snap to Sequence boundaries.");
		ImGui::BeginDisabled(!bPatternMutationAdmitted || bSaveJobBlocking);
		ImGui::SetNextItemWidth(130.f);
		ImGui::InputInt("Move selection (ms)", &m_TimelinePanel.groupMoveMs);
		ImGui::SameLine();

		if (ImGui::Button("Move Selected"))
		{
			(void)Move_SelectedBoxes(pPattern->strPatternId, m_TimelinePanel.groupMoveMs, m_strStatus);
		}

		ImGui::SameLine();

		if (ImGui::Button("Duplicate Selected"))
		{
			(void)Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION, m_strStatus);
		}

		ImGui::SameLine();

		if (ImGui::Button("Delete Selected") ||
			(keyboard && bPatternMutationAdmitted && !bSaveJobBlocking && ImGui::IsKeyPressed(ImGuiKey_Delete, false)))
		{
			const bool changed = Delete_SelectedBoxes(pPattern->strPatternId, m_strStatus);
			ImGui::EndDisabled();

			if (changed)
			{
				return;
			}
		}
		else
		{
			ImGui::EndDisabled();
		}
	}

	if (bTimelineBoxSelected)
	{
		ImGui::TextDisabled("%s | %s", Owner_Label(SelectedTimelineBox->eOwner), SelectedTimelineBox->strLabel.c_str());

		if (bSelectedReadOnlyBox)
		{
			ImGui::TextDisabled(
				"This row follows another clock. Select its owning box in Box Detail to edit that timing.");
		}
	}
	else
	{
		ImGui::TextDisabled("Select a box to open Box Detail. Use the track + button to add a resource.");
	}

	if (bSelectedDuplicateOwner && !bGroupSelection)
	{
		ImGui::SameLine();
		ImGui::BeginDisabled(!bSelectedBoxMutationAdmitted);

		if (ImGui::Button("Duplicate Box"))
		{
			string Status;
			(void)Duplicate_SelectedTimelineBox(*pPattern, *pSelectedStage, Status);
			m_strStatus = std::move(Status);
		}

		ImGui::EndDisabled();
	}

	if (bSelectedDuplicateOwner && !bGroupSelection)
	{
		ImGui::SameLine();
		ImGui::BeginDisabled(!bSelectedBoxMutationAdmitted);

		if (ImGui::Button("Delete Box") ||
			(keyboard && bSelectedBoxMutationAdmitted && ImGui::IsKeyPressed(ImGuiKey_Delete, false)))
		{
			string Status;
			const bool changed = Delete_SelectedTimelineBox(*pPattern, *pSelectedStage, Status);

			m_strStatus = std::move(Status);
			ImGui::EndDisabled();

			if (changed)
			{
				return; // 변경 뒤에는 소유 도구와 cache의 포인터를 다시 조회한다.
			}
		}
		else
		{
			ImGui::EndDisabled();
		}
	}

	const bool_t bStageSelected = !bGroupSelection && pSelectedStage &&
								  m_eDetailOwner == DETAIL_OWNER::GAMEPLAY_STAGE &&
								  m_strSelectedStableId == pSelectedStage->strStageId;

	if (bStageSelected)
	{
		ImGui::BeginDisabled(!bPatternMutationAdmitted || !pPattern->bManualServerTest || bSaveJobBlocking);

		if (ImGui::Button("Duplicate Stage"))
		{
			(void)Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION, m_strStatus);
		}

		ImGui::SameLine();

		const char* label = pPattern->Stages.size() == 1u ? "Clear Stage" : "Delete Stage";

		if (ImGui::Button(label) || (keyboard && bPatternMutationAdmitted && pPattern->bManualServerTest &&
									 !bSaveJobBlocking && ImGui::IsKeyPressed(ImGuiKey_Delete, false)))
		{
			const bool changed = Delete_SelectedStage(*pPattern, *pSelectedStage, m_strStatus);
			ImGui::EndDisabled();

			if (changed)
			{
				return;
			}
		}
		else
		{
			ImGui::EndDisabled();
		}

		if (!pPattern->bManualServerTest)
		{
			ImGui::TextDisabled(
				"Stage topology is protected for this encounter Pattern. Manual test Patterns support Stage Delete.");
		}
		else
		{
			ImGui::TextDisabled(
				"Deletes this Stage and its owned clips, effects, sounds and collider. The final Stage is cleared for reuse.");
		}
	}

	Render_SelectedStageGapControl(*pPattern, bPatternMutationAdmitted);

	const uint32_t iTransportDurationMs = Preview.bSourceSequencePlaying
											  ? (std::max)(m_iTimelineDurationMs, Preview.iSourceSequenceDurationMs)
											  : m_iTimelineDurationMs;
	const uint32_t iRenderDurationMs = (std::min)(iTransportDurationMs, MAX_TIMELINE_RENDER_DURATION_MS);

	if (m_iTimelineDurationMs > iRenderDurationMs)
	{
		ImGui::TextColored(
			ImVec4(1.f, 0.72f, 0.25f, 1.f),
			"Timeline display capped at %u ms; authored duration is %u ms.",
			iRenderDurationMs,
			m_iTimelineDurationMs);
	}

	// 판단 5. 트랙별 + 버튼은 선택 Stage에 리소스를 추가하는 기존 저작 진입점이다. 누른 프레임에는 소유 도구가 바뀌었을 수 있어
	// 시간축을 그리지 않고 다음 프레임에 view를 다시 조회한다.
	if (Render_LaneAuthoringButtons(*pPattern, bPatternMutationAdmitted))
	{
		return;
	}

	// 공용 시퀀서에 넘길 이번 프레임의 문서와 승인 값이다. 드래그 미리보기도 같은 값을 읽는다.
	bool_t bTimelineSoundDraftDirty = false;
	string TimelineSoundStatus;
	COMPOSITION_FRAME_INPUT Input;
	Input.pPattern = pPattern;
	Input.pSounds =
		VALTAN_VIEW_ADMISSION::ADMITTED != m_eAdmission || nullptr == m_pAnimationTool
			? nullptr
			: m_pAnimationTool->Get_ValtanCompositionPatternSoundDraft(bTimelineSoundDraftDirty, TimelineSoundStatus);
	Input.iRenderDurationMs = iRenderDurationMs;
	Input.bMutationAdmitted = bMutationAdmitted;
	Input.bPatternMutationAdmitted = bPatternMutationAdmitted;
	{
		// Engine::CProfilerScope layoutScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.Timeline.Layout");
		Ensure_CompositionTimeline(Input);
	}

	// 서버 재생 중에는 재생 위치 끌기만 막는다. 여러 박스 선택 중 손잡이를 잡으면 그 박스 하나를 자르고,
	// 드래그 없이 놓으면 선택을 그 박스 하나로 줄인다(기존 발탄 규칙). 사각 선택은 겹친 박스를 모두 고른다.
	COMPOSITION_SEQUENCER_FRAME Frame;
	Frame.iCursorMs = (std::min)(m_iPlayheadMs, iRenderDurationMs);
	Frame.bCursorLive = matchingPreview || serverPlayback;
	Frame.bCanEdit = true;
	Frame.bCanScrub = !serverPlayback;
	Frame.bCanReorderStages =
		bCanReorderSelection && bPatternMutationAdmitted && pPattern->bManualServerTest && !bSaveJobBlocking;
	Frame.bHandleBeforeSelectionMove = true;
	Frame.eMarqueePolicy = COMPOSITION_MARQUEE_POLICY::INTERSECTION;

	m_CompositionSequencer.Set_PixelsPerSecond(m_TimelinePanel.pixelsPerSecond);
	m_CompositionInput = Input;
	m_CompositionEdits.clear();
	{
		// Engine::CProfilerScope drawScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.Timeline.Draw");
		m_CompositionSequencer.Render("ValtanTimeline", m_CompositionTimeline, Frame, *this, m_CompositionEdits);
	}
	m_TimelinePanel.pixelsPerSecond = m_CompositionSequencer.Get_PixelsPerSecond();

	if (m_CompositionSequencer.Get_Status() != m_strCompositionLastStatus)
	{
		m_strCompositionLastStatus = m_CompositionSequencer.Get_Status();

		if (!m_strCompositionLastStatus.empty())
		{
			m_strStatus = m_strCompositionLastStatus;
		}
	}

	// 이번 프레임에 그린 행 참조를 놓은 뒤 편집 요청을 기존 편집 명령으로 적용한다.
	Apply_CompositionSequencerEdits(Input, bLocalPreviewAdmitted, sourcePreview, Frame.bCanReorderStages);
	m_CompositionInput = {};
}

// 호출 위치 · CValtanActionWorkbench::Render_Timeline
// 선택 단계 사이의 간격을 조정할 수 있는 컨트롤을 표시한다.
void CValtanActionWorkbench::Render_SelectedStageGapControl(
	const VALTAN_PATTERN_VIEW& Pattern, const bool_t bPatternMutationAdmitted)
{
	const VALTAN_STAGE_VIEW* const pStage = Find_SelectedStage(&Pattern);

	if (nullptr == pStage || nullptr == m_pBalanceTool || VALTAN_VIEW_ADMISSION::ADMITTED != m_eAdmission)
	{
		return;
	}

	CBalanceTool::PATTERN_STAGE_EDIT Draft;
	string Status;
	uint32_t iAnimationWallMs = 0u;

	if (!m_pBalanceTool->Get_ValtanStageDraft(Pattern.strPatternId, pStage->strStageId, Draft, Status) ||
		!Draft.durationEditable || !Draft.animationEditable || "LOOP_TO_STAGE_END" == Draft.animationEndPolicy ||
		!ComputeExactAnimationWallMs(Draft, iAnimationWallMs))
	{
		return;
	}

	int32_t iGapMs =
		static_cast<int32_t>(Draft.durationMs > iAnimationWallMs ? Draft.durationMs - iAnimationWallMs : 0u);

	ImGui::PushID("##SelectedStageSequencerGap");
	ImGui::SetNextItemWidth(220.f);
	ImGui::BeginDisabled(!bPatternMutationAdmitted);
	(void)ImGui::InputInt("Selected Stage Gap (ms)", &iGapMs, 10, 100);

	// 판단 1. 드래그 중 매 프레임 저장하지 않고 편집 종료 시점에 단계 길이를 적용한다. 선택과 초안을 확인하고 편집
	// 상한 안의 ms만 넘긴다.
	if (ImGui::IsItemDeactivatedAfterEdit())
	{
		iGapMs = (std::clamp)(iGapMs, 0, 120000);

		const uint64_t iDurationMs = static_cast<uint64_t>(iAnimationWallMs) + static_cast<uint32_t>(iGapMs);

		if (iDurationMs <= 600000u)
		{
			Draft.durationMs = static_cast<uint32_t>(iDurationMs);
			Draft.animationEndPolicy = 0 == iGapMs ? "EXACT" : "HOLD_LAST_POSE";

			if (SetValtanStageDraftWithSoundDependencyAdmission(
					m_pAnimationTool,
					m_pBalanceTool,
					m_bPatternShakesReady ? &m_PatternShakes : nullptr,
					Pattern,
					*pStage,
					Draft,
					Status))
			{
				Invalidate_TimelineCache();
			}

			m_strStatus = std::move(Status);
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled(
		"%s | Animation %u ms -> Stage %u ms | Save when ready",
		pStage->strStageId.c_str(),
		iAnimationWallMs,
		Draft.durationMs);
	ImGui::PopID();
}
NS_END
