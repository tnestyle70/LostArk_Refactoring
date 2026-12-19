// 타임라인의 입력/표시와 파생 행 캐시를 소유한다. 문서 편집은 기존 Workbench 명령에 맡긴다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonActionWorkbench.h"
#include "KoukuSaydonActionWorkbench_Internal.h"
#include "KoukuSaydonActionWorkbench_CameraLookup.h"

// 승인된 test 상태와 공용 타임라인 그리기·Profiler만 직접 사용한다.
#include "KoukuSaydonPatternTestService.h"
#include "CompositionTimeline.h"
#include "GameInstance.h"
#include "Profiler.h"
#include <Windows.h>
#include <cstdio>
#include "KoukuWorkbenchTimelineOperations.h"

using namespace Client::KoukuWorkbenchTimeline;

using namespace Client::KoukuWorkbenchDetail;

NS_BEGIN(Client::KoukuWorkbenchTimeline)
// 박스 전체 이동이나 시작·종료점 다듬기가 시간축 드래그인지 구분한다.
bool Is_BoxTimeDrag(const int mode)
{
	return mode == DragMode::MoveBox || mode == DragMode::TrimStart || mode == DragMode::TrimEnd;
}

// 박스의 양끝 6픽셀은 자르기, 가운데는 이동이다. 그룹을 잡은 경우 박스 전체를 이동 손잡이로 쓴다.
int Pick_BoxDragMode(const float mouseX, const float leftX, const float width, const bool allowTrim)
{
	const auto gesture = CompositionTimeline::HitBoxGesture(mouseX, leftX, leftX + width, 6.f, allowTrim, allowTrim);

	switch (gesture)
	{
	case CompositionTimeline::BoxGesture::TRIM_START:
		return DragMode::TrimStart;
	case CompositionTimeline::BoxGesture::TRIM_END:
		return DragMode::TrimEnd;
	default:
		return DragMode::MoveBox;
	}
}
NS_END

NS_BEGIN(Client)

// 행 헤더와 표시 캐시가 같은 세션 상태를 조회한다. 저장 정의와 재생 선택은 변경하지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Set_PatternChildRowsExpanded
bool_t CKoukuSaydonActionWorkbench::Is_PatternChildRowsExpanded(
	const string_view parentId, const string_view occurrenceId) const
{
	const auto parent = m_ExpandedPatternChildOccurrenceIds.find(string(parentId));

	return parent != m_ExpandedPatternChildOccurrenceIds.end() &&
		   std::find(parent->second.begin(), parent->second.end(), occurrenceId) != parent->second.end();
}

// 유효한 헤더의 실제 변화만 기록한다. 재생 clock, 편집 선택, dirty와 문서 generation은 보존한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_PatternChildRowToggles
bool_t CKoukuSaydonActionWorkbench::Set_PatternChildRowsExpanded(
	const string_view parentId, const string_view occurrenceId, const bool_t expanded)
{
	const auto* parent = Find_Pattern(m_DraftEditor.Read(), parentId);

	// 판단 1. emplace_back도 occurrenceId를 사용하므로 먼저 Find_PatternBox의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!parent || !Find_PatternBox(*parent, occurrenceId) ||
		Is_PatternChildRowsExpanded(parentId, occurrenceId) == expanded)
	{
		return false;
	}

	if (expanded)
	{
		m_ExpandedPatternChildOccurrenceIds[string(parentId)].emplace_back(occurrenceId);
	}
	else
	{
		auto& opened = m_ExpandedPatternChildOccurrenceIds.at(string(parentId));
		std::erase(opened, string(occurrenceId));

		if (opened.empty())
		{
			m_ExpandedPatternChildOccurrenceIds.erase(string(parentId));
		}
	}

	++m_iPatternChildViewGeneration;

	return true;
}

// 문서나 펼침이 달라졌을 때만 열린 자식의 시간·행 배치를 만든다. 모두 접혔으면 확장기를 호출하지 않는다.
// 표시용 사본에서 닫힌 occurrence만 제외하고 기존 expander의 clipping/반복/ID 규칙을 재사용한다.
void CKoukuSaydonActionWorkbench::Rebuild_PatternChildRows(const KOUKU_SAYDON_COMPOSITION_PATTERN& parent)
{
	if (m_iChildRowsGeneration == Get_DraftGeneration() && m_strChildRowsPattern == parent.strPatternId &&
		m_iChildRowsViewGeneration == m_iPatternChildViewGeneration)
	{
		return;
	}

	m_iChildRowsGeneration = Get_DraftGeneration();
	m_iChildRowsViewGeneration = m_iPatternChildViewGeneration;
	m_strChildRowsPattern = parent.strPatternId;
	m_PatternChildRows.clear();
	m_PatternChildGroups.clear();
	m_iPatternChildDisplayRows = 0u;
	m_strChildRowsStatus.clear();

	// 판단 1. m_PatternChildGroups에 넣을 값은 parent.PatternOccurrences의 각 항목에서 가져온다.
	for (const auto& box : parent.PatternOccurrences)
	{
		const auto* child = Find_Pattern(m_DraftEditor.Read(), box.strPatternId);

		m_PatternChildGroups.push_back(
			{box.strOccurrenceId,
			 (child ? child->strDisplayName : box.strPatternId) + (box.bRepeat ? " [Repeat]" : ""),
			 m_iPatternChildDisplayRows++,
			 1u,
			 Is_PatternChildRowsExpanded(parent.strPatternId, box.strOccurrenceId)});
	}

	if (std::none_of(
			m_PatternChildGroups.begin(),
			m_PatternChildGroups.end(),
			[](const auto& group)
			{
				return group.bExpanded;
			}))
	{
		return;
	}

	// 필터 뒤에도 원래 Parent의 절대 수명을 유지해 마지막 닫힌 자식 때문에 시간축이 줄지 않게 한다.
	auto displaySource = m_DraftEditor.Read();
	auto* displayParent = Find_Pattern(displaySource, parent.strPatternId);
	displayParent->iDurationMs = Pattern_DurationMs(parent);

	// 판단 2. 일부 행만 남긴 표시 사본은 순차 Parent의 마지막 행 수명 검증 대상이 아니다.
	// 원래 절대 시작 시각은 유지하며, LoopStart는 기존 local preview 거절 경계를 그대로 따른다.
	if (displayParent->strLoopStartPatternOccurrenceId.empty())
	{
		displayParent->bPlayChildrenSequentially = false;
	}

	std::erase_if(
		displayParent->PatternOccurrences,
		[&](const auto& box)
		{
			return !Is_PatternChildRowsExpanded(parent.strPatternId, box.strOccurrenceId);
		});
	KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;

	if (!CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(
			displaySource,
			parent.strPatternId,
			expanded,
			m_strChildRowsStatus,
			true))
	{
		return;
	}

	const auto* result = Find_Pattern(expanded, parent.strPatternId);

	// 판단 3. result의 멤버 Stages에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!result)
	{
		return;
	}

	unordered_map<string, pair<uint32_t, uint32_t>> times;
	uint32_t clock = 0u;

	for (const auto& stage : result->Stages)
	{
		for (const auto& row : stage.AnimationOccurrences)
		{
			times.emplace(row.strOccurrenceId, std::make_pair(clock + row.iStartOffsetMs, row.iPlayMs));
		}

		clock += stage.iDurationMs;
	}

	const auto timeLane = [&](const auto& rows)
	{
		for (const auto& row : rows)
		{
			times.emplace(row.strOccurrenceId, std::make_pair(row.iStartMs, row.iDurationMs));
		}
	};

	timeLane(result->LogicOccurrences);
	timeLane(result->SummonOccurrences);
	timeLane(result->WorldOccurrences);
	timeLane(result->SceneProfileOccurrences);
	timeLane(result->PresentationOccurrences);
	m_iPatternChildDisplayRows = 0u;

	for (size_t boxIndex = 0u; boxIndex < parent.PatternOccurrences.size(); ++boxIndex)
	{
		const auto& box = parent.PatternOccurrences[boxIndex];
		auto& group = m_PatternChildGroups[boxIndex];
		group.displayRow = m_iPatternChildDisplayRows++;

		if (!group.bExpanded)
		{
			continue;
		}

		optional<size_t> animationDisplayRow;
		const auto* child = Find_Pattern(m_DraftEditor.Read(), box.strPatternId);

		if (!child)
		{
			continue; // 확장 과정에서 없는 하위 Pattern을 이미 진단했으므로 표시 행에서는 건너뛴다.
		}

		const auto duration = Pattern_DurationMs(*child);

		if (!duration)
		{
			continue;
		}

		for (uint32_t repeat = 0u; repeat < 64u && uint64_t(repeat) * duration < box.iDurationMs; ++repeat)
		{
			// 기존 확장기가 실제로 생성한 ID만 조회한다. 화면 행에는 원본 소유 ID를 보관하고,
			// 반복마다 파생된 runtime ID를 저작 문서의 편집 대상으로 사용하지 않는다.
			const auto scope = box.strOccurrenceId + ".r" + std::to_string(repeat);
			const auto add = [&](const string& runtimeId,
								 const string& stageId,
								 const string& sourceId,
								 const string& label,
								 const uint32_t color)
			{
				const auto found = times.find(runtimeId);

				if (found == times.end())
				{
					return;
				}

				const bool firstInRow = stageId.empty() || !animationDisplayRow;

				if (!stageId.empty() && !animationDisplayRow)
				{
					animationDisplayRow = m_iPatternChildDisplayRows++;
				}

				const auto displayRow = stageId.empty() ? m_iPatternChildDisplayRows++ : *animationDisplayRow;

				m_PatternChildRows.push_back(
					{runtimeId,
					 child->strPatternId,
					 stageId,
					 sourceId,
					 child->strDisplayName + " / " + label,
					 box.strOccurrenceId,
					 found->second.first,
					 found->second.second,
					 color,
					 displayRow,
					 firstInRow});
			};
			size_t animationIndex = 0u;

			for (const auto& stage : child->Stages)
			{
				for (const auto& row : stage.AnimationOccurrences)
				{
					add(scope + ".animation." + std::to_string(++animationIndex),
						stage.strStageId,
						row.strOccurrenceId,
						"Animation / " + row.strRuntimeClip,
						IM_COL32(80, 145, 205, 255));
				}
			}

			const auto lane = [&](const auto& rows, const char* kind, const char* label, const uint32_t color)
			{
				for (size_t i = 0u; i < rows.size(); ++i)
				{
					add(scope + "." + kind + "." + std::to_string(i + 1u),
						{},
						rows[i].strOccurrenceId,
						string(label) + " / " + rows[i].strOccurrenceId,
						color);
				}
			};

			lane(child->LogicOccurrences, "logic", "Logic", IM_COL32(185, 125, 65, 255));
			lane(child->SummonOccurrences, "summon", "Summon", IM_COL32(150, 125, 85, 255));
			lane(child->WorldOccurrences, "world", "World", IM_COL32(80, 160, 100, 255));
			lane(child->SceneProfileOccurrences, "sceneprofile", "Scene Profile", IM_COL32(100, 130, 170, 255));

			for (size_t i = 0u; i < child->PresentationOccurrences.size(); ++i)
			{
				const auto& row = child->PresentationOccurrences[i];
				const auto* resource = Find_DraftPresentationResource(row.strResourceId);
				const auto label = resource ? resource->strDisplayName : row.strResourceId;

				add(scope + ".presentation." + std::to_string(i + 1u),
					{},
					row.strOccurrenceId,
					string(resource ? Presentation_Label(resource->eKind) : "Presentation") + " / " + label,
					IM_COL32(130, 100, 190, 255));
			}

			if (!box.bRepeat)
			{
				break;
			}
		}

		group.rowCount = m_iPatternChildDisplayRows - group.displayRow;
	}

	// Y순 캐시는 화면 밖 행을 이분 탐색으로 건너뛴다. 같은 Animation 행의 원래 순서는 유지한다.
	std::stable_sort(
		m_PatternChildRows.begin(),
		m_PatternChildRows.end(),
		[](const auto& left, const auto& right)
		{
			return left.displayRow < right.displayRow;
		});
}

// Render_TimelineControls와 타임라인 키보드 입력이 같은 선택 조건을 소비한다.
// Stage/Animation만 순서 변경을 허용하고 다른 lane의 pattern-relative 시각은 유지한다.
// pattern은 현재 Render_Timeline 호출 동안만 차용하며 문서나 선택을 변경하지 않는다.
bool_t CKoukuSaydonActionWorkbench::Can_ReorderTimelineSelection(
	const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern) const
{
	return nullptr != pattern && pattern->strLoadError.empty() &&
		   (!m_TimelinePanel.selectedStageIds.empty() || !m_TimelinePanel.selectedOccurrenceIds.empty()) &&
		   std::all_of(
			   m_TimelinePanel.selectedOccurrenceIds.begin(),
			   m_TimelinePanel.selectedOccurrenceIds.end(),
			   [&](const auto& id)
			   {
				   return nullptr != Find_Occurrence(*pattern, id);
			   });
}

// Render_Timeline이 선택·cursor와 두 재생 상태를 결정한 뒤 호출한다.
// ImGui 호출과 ID, 명령 우선순위를 기존 순서대로 유지하며 값 입력은 세션 필드에 남긴다.
// Save/삭제/복제/수명·순서 변경을 요청했으면 성공 여부와 관계없이 true를 반환한다.
// 호출자는 즉시 이번 Render_Timeline을 끝내어 commit 이전 pattern 포인터를 다시 쓰지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_Timeline
bool_t CKoukuSaydonActionWorkbench::Render_TimelineControls(
	const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern,
	const string& patternId,
	const bool_t patternReady,
	const uint32_t durationMs,
	const bool_t patternPreview,
	const bool_t serverPlayback)
{
	const bool_t canPlayPattern =
		patternReady && durationMs > 0u && !serverPlayback && !m_bServerPlayPreparationPending;

	if (serverPlayback && m_bServerSelectionFollowSuspended)
	{
		ImGui::TextDisabled("Server playback continues. Automatic selection is paused to preserve editor input.");
	}

	const bool_t publishing = Is_PublishRunning();
	ImGui::BeginDisabled(publishing || !Has_Composition() || !Is_Dirty());

	const bool_t saveRequested = ImGui::Button("Save##KoukuSequencer");
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!canPlayPattern);

	// 판단 1. ‘Play’에 선택 입력이 들어온 프레임에만 Request_PatternPreview을 호출한다.
	if (ImGui::Button("Play##KoukuSequencer"))
	{
		string status;
		(void)Request_PatternPreview(patternId, m_TimelinePanel.cursorMs, status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(
		!m_PreviewPanel.playback.bPlaying && !m_PreviewPanel.patternPreviewRequestPending &&
		!m_PreviewPanel.animationRequestPending);

	if (ImGui::Button("Stop##KoukuSequencer"))
	{
		(void)Request_PreviewPause();
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(serverPlayback || m_bServerPlayPreparationPending);

	if (ImGui::Button("Reset##KoukuSequencer"))
	{
		Request_PreviewReset();
	}

	ImGui::EndDisabled();
	ImGui::EndDisabled();
	Render_ServerPlayButton("Play Pattern##KoukuSequencerServer");
	ImGui::SameLine();
	ImGui::TextDisabled(
		"%s | %u / %u ms%s",
		Is_Dirty() ? "Unsaved changes" : "Saved",
		patternPreview ? m_PreviewPanel.playback.iClockMs : m_TimelinePanel.cursorMs,
		durationMs,
		patternPreview && m_PreviewPanel.playback.bPaused ? " (paused)" : "");

	if (publishing)
	{
		ImGui::TextWrapped(
			"Publishing saved rev %u (%llu s). You can edit the timeline; Save becomes available when publishing finishes.",
			m_DraftEditor.Read().iRevision,
			static_cast<unsigned long long>((GetTickCount64() - m_iPublishStartedAtMilliseconds) / 1000u));
	}

	if (!m_strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
	}

	ImGui::SetNextItemWidth(155.f);

	if (ImGui::SliderFloat("Zoom##KoukuSequencer", &m_TimelinePanel.pixelsPerSecond, 1.f, 500.f, "%.1f px/s"))
	{
		m_TimelinePanel.fitRequested = false;
	}

	ImGui::SameLine();

	const bool_t durationEditable = patternReady;
	ImGui::BeginDisabled(!durationEditable);
	ImGui::SetNextItemWidth(145.f);
	ImGui::InputInt("Full lifetime ms##KoukuSequencer", &m_iPatternDurationMs, 100, 1000);
	bool_t durationRequested =
		durationEditable && (ImGui::IsItemActive() || ImGui::IsItemDeactivated()) &&
		(ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"Lifetime of all rows. Enter or Apply preserves Stage and Animation clocks. The boss advances when its last Stage ends; remaining rows keep playing.");
	}

	ImGui::SameLine();
	durationRequested |= ImGui::Button("Apply##KoukuSequencerLifetime");
	ImGui::EndDisabled();
	ImGui::SameLine();

	if (ImGui::Button("Fit##KoukuSequencer"))
	{
		m_TimelinePanel.fitRequested = true;
	}

	ImGui::TextUnformatted("Selected Box");
	ImGui::SameLine();

	const bool_t hasSelection =
		!m_TimelinePanel.selectedStageIds.empty() || !m_TimelinePanel.selectedOccurrenceIds.empty();

	ImGui::BeginDisabled(!patternReady || !hasSelection);
	bool_t deleteRequested = ImGui::Button("Delete##KoukuSequencerSelection");
	ImGui::SameLine();
	bool_t duplicateRequested = ImGui::Button("Duplicate##KoukuSequencerSelection");
	ImGui::SameLine();
	ImGui::BeginDisabled(m_TimelinePanel.selectedStageIds.size() + m_TimelinePanel.selectedOccurrenceIds.size() < 2u);

	const bool groupRequested = ImGui::Button("Set Group##KoukuSequencerSelection");
	ImGui::EndDisabled();
	ImGui::SameLine();

	const bool ungroupRequested = ImGui::Button("Ungroup##KoukuSequencerSelection");
	ImGui::SameLine();
	// 순서 변경은 Stage/Animation만 처리한다. 다른 lane의 시각은 Pattern 시작 기준 ms로 유지한다.
	ImGui::BeginDisabled(!Can_ReorderTimelineSelection(pattern));

	const int32_t moveRequested = CompositionTimeline::Render_ReorderButtons("KoukuSequencerSelection");
	ImGui::EndDisabled();
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled(
		"%zu Stages + %zu lane boxes",
		m_TimelinePanel.selectedStageIds.size(),
		m_TimelinePanel.selectedOccurrenceIds.size());
	ImGui::TextWrapped("%s", Get_Status().c_str());

	if (saveRequested || deleteRequested || duplicateRequested || durationRequested || groupRequested ||
		ungroupRequested || 0 != moveRequested)
	{
		string status;

		if (groupRequested || ungroupRequested)
		{
			(void)Set_TimelineSelectionGroup(groupRequested, status);
		}
		else if (0 != moveRequested)
		{
			(void)Move_SelectedStage(patternId, moveRequested, status);
		}
		else if (deleteRequested)
		{
			(void)Delete_TimelineSelection(
				patternId,
				m_TimelinePanel.selectedStageIds,
				m_TimelinePanel.selectedOccurrenceIds,
				status);
		}
		else if (duplicateRequested)
		{
			(void)Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION, status);
		}
		else if (durationRequested)
		{
			(void)Set_PatternDuration(patternId, static_cast<uint32_t>((std::max)(m_iPatternDurationMs, 0)), status);
		}
		else
		{
			(void)Save(status);
		}

		// 명령이 draft 전체를 교체할 수 있으므로 차용한 포인터를 더 쓰지 않고 다음 프레임에 다시 조회한다.
		return true;
	}

	return false;
}

// 영구 시간 선택 그룹은 종류별 기하/기믹 그룹과 별개의 Pattern 저작 메타데이터다.
// 현재 선택과 기존 그룹의 합집합을 한 후보에 묶고, 기존 presentation group ID는 변경하지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_TimelineControls
bool_t CKoukuSaydonActionWorkbench::Set_TimelineSelectionGroup(const bool_t grouped, string& outStatus)
{
	const auto reject = [&](const string& reason)
	{
		outStatus = m_strStatus = reason;
		return false;
	};

	if (!Has_Composition() || m_TimelinePanel.selectionPatternId != m_strSelectedPatternId)
	{
		return reject("Select boxes in the current Pattern before grouping.");
	}

	auto candidate = m_DraftEditor.Read();
	auto* pattern = Find_Pattern(candidate, m_strSelectedPatternId);

	// 판단 1. pattern의 멤버 TimelineSelectionGroups에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!pattern)
	{
		return reject("Pattern is unavailable; previous groups preserved.");
	}

	auto ids = m_TimelinePanel.selectedOccurrenceIds;

	// 판단 2. ids에 넣을 값은 m_TimelinePanel.selectedStageIds의 각 항목에서 가져온다.
	for (const auto& id : m_TimelinePanel.selectedStageIds)
	{
		if (const auto* stage = Find_Stage(*pattern, id))
		{
			// 판단 2-1. ids에 넣을 값은 stage->AnimationOccurrences의 각 항목에서 가져온다.
			for (const auto& row : stage->AnimationOccurrences)
			{
				if (std::find(ids.begin(), ids.end(), row.strOccurrenceId) == ids.end())
				{
					ids.push_back(row.strOccurrenceId);
				}
			}
		}
	}

	Expand_TimelineSelection(*pattern, ids);

	if (grouped)
	{
		if (ids.size() < 2u)
		{
			return reject("Select at least two timeline boxes to group.");
		}
	}

	const unordered_set<string> selected(ids.begin(), ids.end());
	unordered_set<string> used;

	for (const auto& group : pattern->TimelineSelectionGroups)
	{
		used.insert(group.strGroupId);
	}

	for (const auto& row : pattern->PresentationOccurrences)
	{
		if (!row.strSelectionGroupId.empty())
		{
			used.insert(row.strSelectionGroupId);
		}
	}

	const auto removed = std::erase_if(
		pattern->TimelineSelectionGroups,
		[&](const auto& group)
		{
			return std::any_of(
				group.OccurrenceIds.begin(),
				group.OccurrenceIds.end(),
				[&](const auto& id)
				{
					return selected.contains(id);
				});
		});

	if (!grouped && !removed)
	{
		outStatus = m_strStatus = "The selection has no timeline group.";
		return true;
	}

	if (grouped)
	{
		string groupId;

		while (pattern->iNextTimelineSelectionGroupOrdinal < 1000000u)
		{
			groupId = pattern->strPatternId + ".timelinegroup." +
					  std::to_string(pattern->iNextTimelineSelectionGroupOrdinal++);

			if (!used.contains(groupId))
			{
				break;
			}
		}

		if (groupId.empty() || used.contains(groupId))
		{
			return reject("Timeline group IDs are exhausted; previous groups preserved.");
		}

		auto& group = pattern->TimelineSelectionGroups.emplace_back();
		group.strGroupId = std::move(groupId);
		group.OccurrenceIds = ids;
	}

	Mark_Draft(candidate, *pattern);

	if (!Commit_Candidate(
			std::move(candidate),
			grouped ? "Grouped the selected timeline boxes. Drag any member to move them together; press Save."
					: "Removed the timeline group. Existing geometry and mechanic groups are preserved; press Save.",
			outStatus))
	{
		return false;
	}

	m_TimelinePanel.selectedStageIds.clear();
	m_TimelinePanel.selectedOccurrenceIds = std::move(ids);

	return true;
}

bool_t CKoukuSaydonActionWorkbench::Render_TimelineSelectionDetails(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	// 판단 1. 모든 lane의 시간 그룹을 같은 상세 진입점에서 제공한다. 혼합 선택은 Collider 기하 상세가 잘못
	// 가로채지 않게 여기서 끝내고, 동종 선택은 기존 개별/기하 편집을 이어서 그린다.
	if (m_TimelinePanel.selectionPatternId != pattern.strPatternId ||
		m_TimelinePanel.selectedStageIds.size() + m_TimelinePanel.selectedOccurrenceIds.size() < 2u)
	{
		return false;
	}

	if (m_TimelinePanel.selectionSummaryGeneration != Get_DraftGeneration() ||
		m_TimelinePanel.summaryPatternId != pattern.strPatternId ||
		m_TimelinePanel.summaryStageIds != m_TimelinePanel.selectedStageIds ||
		m_TimelinePanel.summaryOccurrenceIds != m_TimelinePanel.selectedOccurrenceIds)
	{
		unordered_set<int> kinds;

		for (const auto& id : m_TimelinePanel.selectedOccurrenceIds)
		{
			if (const auto* row = Find_PresentationBox(pattern, id))
			{
				const auto* resource = Find_DraftPresentationResource(row->strResourceId);
				kinds.insert(resource ? 10 + static_cast<int>(resource->eKind) : -1);
			}
			else if (Find_Occurrence(pattern, id))
			{
				kinds.insert(0);
			}
			else if (Find_LogicBox(pattern, id))
			{
				kinds.insert(1);
			}
			else if (Find_SummonBox(pattern, id))
			{
				kinds.insert(2);
			}
			else if (Find_WorldBox(pattern, id))
			{
				kinds.insert(3);
			}
			else if (Find_SceneProfileBox(pattern, id))
			{
				kinds.insert(4);
			}
			else if (Find_PatternBox(pattern, id))
			{
				kinds.insert(5);
			}
		}

		if (!m_TimelinePanel.selectedStageIds.empty())
		{
			kinds.insert(0);
		}

		const bool hasGroup = std::any_of(
			pattern.TimelineSelectionGroups.begin(),
			pattern.TimelineSelectionGroups.end(),
			[&](const auto& group)
			{
				return std::any_of(
					group.OccurrenceIds.begin(),
					group.OccurrenceIds.end(),
					[&](const auto& id)
					{
						return std::find(
								   m_TimelinePanel.selectedOccurrenceIds.begin(),
								   m_TimelinePanel.selectedOccurrenceIds.end(),
								   id) != m_TimelinePanel.selectedOccurrenceIds.end();
					});
			});

		m_TimelinePanel.selectionSummaryMixed = kinds.size() > 1u;
		m_TimelinePanel.selectionSummaryHasGroup = hasGroup;
		m_TimelinePanel.summaryStageIds = m_TimelinePanel.selectedStageIds;
		m_TimelinePanel.summaryOccurrenceIds = m_TimelinePanel.selectedOccurrenceIds;
		m_TimelinePanel.summaryPatternId = pattern.strPatternId;
		m_TimelinePanel.selectionSummaryGeneration = Get_DraftGeneration();
	}

	ImGui::SeparatorText("Timeline selection");
	ImGui::Text(
		"%zu boxes selected",
		m_TimelinePanel.selectedStageIds.size() + m_TimelinePanel.selectedOccurrenceIds.size());

	const bool setGroup = ImGui::Button("Set Group##TimelineSelection");
	ImGui::SameLine();
	ImGui::BeginDisabled(!m_TimelinePanel.selectionSummaryHasGroup);

	const bool ungroup = ImGui::Button("Ungroup##TimelineSelection");
	ImGui::EndDisabled();

	if (setGroup || ungroup)
	{
		string status;
		(void)Set_TimelineSelectionGroup(setGroup, status);
		return true; // commit했으면 이번 frame의 pattern 참조를 다시 읽지 않는다.
	}

	ImGui::TextWrapped(
		"Drag any selected box to move the whole selection. Set Group keeps this selection after Save and Reload.");

	if (!m_strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
	}

	return m_TimelinePanel.selectionSummaryMixed;
}

// 드래그 시작의 문서 세대와 두 선택 집합이 그대로일 때만 후보를 만든다. 모든 lane과
// 동반 Logic/World 표현에 공통 delta를 한 번 적용하고 기존 owner·자식 확장 검증을 거쳐 commit한다.
// 이 함수를 누가 호출할까?
// 호출 위치 · CKoukuSaydonActionWorkbench::Move_SelectedBoxes
bool_t CKoukuSaydonActionWorkbench::Move_TimelineSelection(
	const string_view patternId,
	const vector<string>& stageIds,
	const vector<string>& occurrenceIds,
	const int64_t deltaMs,
	const uint64_t generation,
	string& outStatus)
{
	//람다식, 함수 객체, 작은 함수? 굳이 header에 추가하기는 그렇고, 함수 내에 작은 객체로써 선언을 하고 사용하는 방식?
	//왜 사용을 할까에 대해서 생각을 해보면, 해당 Move_TimelineSelection 함수 내부 아래에서
	//outStatus에 매개변수로 받는 문자열을 그대로 적용 시키고, return false를 해야 하는 경우가 많기 때문이다.
	//이거를 굳이 header에 선언하지 않고, 함수 내부에 지역 람다로 선언해서 여러 개의 조건식과 조건문에 적용을 시킨다.
	const auto reject = [&](const string& reason)
	{
		outStatus = m_strStatus = reason;
		return false;
	};

	if (!Has_Composition() || generation != Get_DraftGeneration() || m_strSelectedPatternId != patternId ||
		m_TimelinePanel.selectionPatternId != patternId || m_TimelinePanel.selectedStageIds != stageIds ||
		m_TimelinePanel.selectedOccurrenceIds != occurrenceIds)
	{
		return reject("편집본이나 타임라인 선택이 드래그하는 동안 바뀌었다. 이전 타이밍이 예약되었다?");
	}

	//기존 정본 문서가 존재하고, auto candidate로 현재 현집본을 매개변수로 설정한다.
	auto candidate = m_DraftEditor.Read();

	//매개변수로 받은 pattenrId를 통해서 KOUKUSAYDON_COMPOSITION_PATTERN의 주소를 받는다.
	//위에서 m_Draft를 auto candidate로 선언해서 find pattern으로 넘기는데 그런 이유가 존재하나?
	//왜 굳이 m_Draft로 안 넘기고, candidate를 선언해서 넘겨야 하는 거지?
	auto* pattern = Find_Pattern(candidate, patternId);

	// 판단 1. pattern의 멤버 bPlayChildrenSequentially에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!pattern)
	{
		return reject("패턴이 유효하지 않습니다. 이전 타이밍이 예약되었습니다?");
	}

	TIMELINE_SELECTION_MOVE move;

	// 판단 2. std::find도 occurrenceIds를 사용하므로 먼저 Prepare_TimelineSelectionMove의 결과를 확인한다. 이 경우에는
	// reject(outStatus)를 반환한다.
	if (!Prepare_TimelineSelectionMove(candidate, *pattern, stageIds, occurrenceIds, deltaMs, move, outStatus))
	{
		return reject(outStatus);
	}

	if (!move.deltaMs)
	{
		outStatus = m_strStatus = "Selection is at its lane time boundary. Timing is unchanged.";
		return true;
	}

	Apply_TimelineSelectionMove(*pattern, move);

	// 판단 3. 순차 자식은 원본 길이를 유지하며 parent end만 재계산한다. 자식 원본/clip은 수정하지 않는다.
	if (pattern->bPlayChildrenSequentially &&
		std::any_of(
			pattern->PatternOccurrences.begin(),
			pattern->PatternOccurrences.end(),
			[&](const auto& row)
			{
				return std::find(move.occurrenceIds.begin(), move.occurrenceIds.end(), row.strOccurrenceId) !=
					   move.occurrenceIds.end();
			}))
	{
		uint64_t end = 0u;

		for (const auto& row : pattern->PatternOccurrences)
		{
			end = (std::max)(end, uint64_t(row.iStartMs) + row.iDurationMs);
		}

		pattern->iDurationMs = static_cast<uint32_t>(end);
	}

	Mark_Draft(candidate, *pattern);

	KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;

	if (!CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(candidate, patternId, expanded, outStatus))
	{
		return reject(outStatus);
	}

	return Commit_Candidate(
		std::move(candidate),
		"Moved all selected timeline boxes and their linked windows together. Relative timing is preserved; press Save.",
		outStatus);
}

// 호출 위치 · CKoukuSaydonActionWorkbench::Apply_CompositionSelection
bool CKoukuSaydonActionWorkbench::Update_TimelineBoxSelection(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const string& stageId,
	const string& occurrenceId,
	const bool additive,
	TIMELINE_SELECTION_MOVE& groupMove)
{
	const auto& selectedOccurrences = m_TimelinePanel.selectedOccurrenceIds;
	const auto& selectedStages = m_TimelinePanel.selectedStageIds;
	const bool occurrenceSelected = std::ranges::find(selectedOccurrences, occurrenceId) != selectedOccurrences.end();
	const bool stageSelected = !stageId.empty() && std::ranges::find(selectedStages, stageId) != selectedStages.end();
	const bool keep = CompositionTimeline::Keep_BoxSelection(
		additive,
		m_TimelinePanel.selectionPatternId == pattern.strPatternId,
		selectedStages.size() + selectedOccurrences.size(),
		occurrenceSelected || stageSelected);

	if (!keep)
	{
		Select_TimelineBox(stageId, occurrenceId, additive);
	}

	m_TimelinePanel.groupDragOccurrenceId.clear();
	m_TimelinePanel.groupDragOccurrenceIds.clear();
	m_TimelinePanel.groupDragStageIds.clear();

	if (additive)
	{
		m_TimelinePanel.dragMode = DragMode::Inactive;
		return false;
	}

	if (m_TimelinePanel.selectedStageIds.size() + m_TimelinePanel.selectedOccurrenceIds.size() <= 1u)
	{
		return false;
	}

	string status;

	// 판단 1. 클릭한 행과 modifier로 다음 선택을 결정한다. 여러 박스를 함께 움직일 때만 이 프레임의 이동 후보와
	// stable ID·generation을 준비한다. 실패하면 문서는 그대로 두고 상태를 표시한다.
	if (Prepare_TimelineSelectionMove(
			m_DraftEditor.Read(),
			pattern,
			m_TimelinePanel.selectedStageIds,
			m_TimelinePanel.selectedOccurrenceIds,
			0,
			groupMove,
			status))
	{
		m_TimelinePanel.dragMode = DragMode::MoveSelection;
		m_TimelinePanel.groupDragOccurrenceId = occurrenceId;
		m_TimelinePanel.groupDragOccurrenceIds = m_TimelinePanel.selectedOccurrenceIds;
		m_TimelinePanel.groupDragStageIds = m_TimelinePanel.selectedStageIds;
		m_TimelinePanel.groupDragGeneration = Get_DraftGeneration();
		return true;
	}

	m_TimelinePanel.dragMode = DragMode::Inactive;
	m_strStatus = std::move(status);

	return false;
}

void CKoukuSaydonActionWorkbench::Render_Timeline()
{
	if (m_ePatternSelection != KOUKU_PATTERN_SELECTION::PATTERN &&
		m_ePatternSelection != KOUKU_PATTERN_SELECTION::BUNDLE)
	{
		Render_EditHistoryButtons("EmptyTimelineHistory");
	}

	const auto& io = ImGui::GetIO();
	const bool additiveSelection = io.KeyCtrl || io.KeyShift;

	// Engine::CProfilerScope paneScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.Timeline");
	Render_CompleteSequenceTransport();

	// 판단 1. KOUKU_PATTERN_SELECTION::BINGO_PARENT 상태에 들어온 경우의 동작은 Render_BingoParentTimeline 호출로 처리한다.
	if (m_ePatternSelection == KOUKU_PATTERN_SELECTION::BINGO_PARENT)
	{
		Render_BingoParentTimeline();
		return;
	}

	// 판단 2. ‘Back to Bingo Parent’에 선택 입력이 들어온 프레임에만 Select_BingoParent을 호출한다.
	if (m_bBingoParentReturn && ImGui::Button("Back to Bingo Parent"))
	{
		string status;
		(void)Select_BingoParent(status);
		return;
	}

	if (m_ePatternSelection == KOUKU_PATTERN_SELECTION::BUNDLE)
	{
		Render_BundleTimeline();
		return;
	}

	if (m_ePatternSelection == KOUKU_PATTERN_SELECTION::FOLDER)
	{
		const auto* folder = Find_Folder(m_DraftEditor.Read(), m_strSelectedFolderId);

		// 판단 3. folder의 멤버 strDisplayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!folder)
		{
			ImGui::TextDisabled("The selected Parent is unavailable.");
			return;
		}

		ImGui::SeparatorText("Parent Timeline");
		ImGui::TextWrapped("%s", folder->strDisplayName.c_str());

		if (!folder->strLoadError.empty())
		{
			ImGui::TextWrapped("%s", folder->strLoadError.c_str());
			return;
		}

		ImGui::TextWrapped(
			"This Parent has no timeline yet. Use Append Pattern beside Publish All Patterns to place a complete child Pattern, or create an empty timeline to edit common Animation, Effect, Logic and World rows.");
		ImGui::BeginDisabled(!Has_Composition() || !m_DraftEditor.Source().Is_Fresh());

		if (ImGui::Button("Create Parent Timeline##Sequencer"))
		{
			const auto folderId = folder->strFolderId;
			string status;
			(void)Create_ParentTimeline(folderId, status);
		}

		ImGui::EndDisabled();

		if (!m_strStatus.empty())
		{
			ImGui::TextWrapped("%s", m_strStatus.c_str());
		}

		return;
	}

	if (m_ePatternSelection != KOUKU_PATTERN_SELECTION::PATTERN)
	{
		ImGui::TextDisabled("Select a Parent, playback bundle or Pattern to edit its sequence.");
		return;
	}

	if (m_TimelinePanel.selectionPatternId != m_strSelectedPatternId)
	{
		Clear_TimelineSelection();
		m_TimelinePanel.selectionPatternId = m_strSelectedPatternId;
	}

	const auto* pattern = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);
	const bool_t patternReady = nullptr != pattern && pattern->strLoadError.empty();
	const string patternId = nullptr == pattern ? string{} : pattern->strPatternId;

	if (patternReady && Find_TimelineParent(m_DraftEditor.Read(), patternId))
	{
		ImGui::TextDisabled("Parent child Pattern boxes: %zu", pattern->PatternOccurrences.size());

		if (pattern->PatternOccurrences.empty())
		{
			vector<KOUKU_SAYDON_COMPOSITION_CROSS_DIRECTION_WINDOW> directions;
			string resolveStatus;

			if (CKoukuSaydonCompositionDocument::Try_ResolveCrossDirectionWindows(
					m_DraftEditor.Read(),
					*pattern,
					directions,
					resolveStatus) &&
				!directions.empty())
			{
				ImGui::TextWrapped(
					"This Parent runs its four-direction Summon. Separate child Pattern boxes are unnecessary; the Summon chooses one real body and three clones.");
			}
			else if (
				!pattern->Stages.empty() || !pattern->LogicOccurrences.empty() || !pattern->SummonOccurrences.empty() ||
				!pattern->WorldOccurrences.empty() || !pattern->SceneProfileOccurrences.empty() ||
				!pattern->PresentationOccurrences.empty())
			{
				ImGui::TextWrapped(
					"This Parent plays its common timeline rows. A named Summon needs a configured playback policy or explicit spawned Patterns to create actors.");
			}
			else
			{
				ImGui::TextWrapped(
					"This Parent has no playback rows yet. Append a Pattern or add an Animation, Effect, Logic, Summon or World row.");
			}
		}
	}

	// 판단 4. 모든 lane의 선택은 stable occurrence ID로 보관하고 Detail 종류는 별도로 정한다.
	// Append/Detail에서 box만 먼저 선택한 경우 현재 batch 선택에도 그 ID를 반영한다.
	if (patternReady && m_TimelinePanel.selectedStageIds.empty() && m_TimelinePanel.selectedOccurrenceIds.empty())
	{
		for (const auto track :
			 {BOX_DETAIL_TRACK::ANIMATION,
			  BOX_DETAIL_TRACK::LOGIC,
			  BOX_DETAIL_TRACK::SUMMON,
			  BOX_DETAIL_TRACK::WORLD,
			  BOX_DETAIL_TRACK::SCENE_PROFILE,
			  BOX_DETAIL_TRACK::PRESENTATION,
			  BOX_DETAIL_TRACK::PATTERN})
		{
			const auto focus = Read_SelectedBox(track);

			if (focus.Has_Box())
			{
				m_TimelinePanel.selectedOccurrenceIds.emplace_back(focus.boxId);
				break;
			}
		}
	}

	const auto durationMs = patternReady ? Pattern_DurationMs(*pattern) : 0u;

	if (m_TimelinePanel.cursorPatternId != patternId)
	{
		m_TimelinePanel.cursorPatternId = patternId;
		m_TimelinePanel.cursorMs = 0u;
	}

	m_TimelinePanel.cursorMs = (std::min)(m_TimelinePanel.cursorMs, durationMs);

	const bool_t patternPreview =
		patternReady && m_PreviewPanel.playback.bPlaying && m_PreviewPanel.playback.strPatternId == patternId;
	const bool_t serverPlayback =
		!m_bSequenceWorkspace && CKoukuSaydonPatternTestService::Get().Get_Snapshot().Is_InFlight();

	if (Render_TimelineControls(pattern, patternId, patternReady, durationMs, patternPreview, serverPlayback))
	{
		return;
	}

	if (!patternReady)
	{
		if (nullptr == pattern)
		{
			ImGui::TextDisabled("Select a Pattern.");
		}
		else
		{
			ImGui::TextWrapped("%s", pattern->strLoadError.c_str());
		}

		return;
	}

	// 공용 시퀀서가 그릴 시간축 사본을 문서·선택이 바뀐 경우에만 다시 만든다. 자식 행은 사본보다 먼저 준비한다.
	{
		// Engine::CProfilerScope layoutScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.Timeline.Layout");
		Rebuild_PatternChildRows(*pattern);
		Ensure_CompositionTimeline(*pattern, durationMs);
	}

	if (!m_strChildRowsStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strChildRowsStatus.c_str());
	}

	Render_PatternChildRowToggles(*pattern);

	if (ImGui::Button("Collapse rows##KoukuDirectLanes"))
	{
		m_CompositionSequencer.Set_AllTracksCollapsed(true);
	}

	ImGui::SameLine();

	if (ImGui::Button("Expand rows##KoukuDirectLanes"))
	{
		m_CompositionSequencer.Set_AllTracksCollapsed(false);
	}

	// 쿠크 패널의 확대 배율·Fit 요청을 공용 시퀀서와 주고받는다. Bundle 화면도 같은 배율을 읽는다.
	if (m_TimelinePanel.fitRequested)
	{
		m_CompositionSequencer.Request_Fit();
		m_TimelinePanel.fitRequested = false;
	}

	m_CompositionSequencer.Set_PixelsPerSecond(m_TimelinePanel.pixelsPerSecond);

	// Server 재생 중에도 편집은 허용하고 재생 위치 끌기만 막는다. 사각 선택은 시간 구간 전체를 감싼 박스만 고른다.
	COMPOSITION_SEQUENCER_FRAME frame;
	frame.iCursorMs = patternPreview ? m_PreviewPanel.playback.iClockMs : m_TimelinePanel.cursorMs;
	frame.bCursorLive = patternPreview || serverPlayback;
	frame.bCanEdit = true;
	frame.bOwnsDuplicateShortcut = !m_bSharedWorkspaceActive;
	frame.bCanScrub = !serverPlayback;
	frame.bCanReorderStages = Can_ReorderTimelineSelection(pattern);
	frame.eMarqueePolicy = COMPOSITION_MARQUEE_POLICY::WHOLE_TIME_RANGE;

	m_Workbench.Draw_Timeline(*this, frame, patternId);
}

// 셸과 MapTool은 같은 UI 스레드에서 각각의 문서를 그린다. 드래그·확대·행 배치는
// 문서의 위젯에 남긴다. 한 호출의 명령은 로컬에서 적용해 다른 문서의 명령과 섞이지 않는다.
void CKoukuCompositionWorkbench::Draw_Timeline(
	CKoukuCompositionEditor& document, const COMPOSITION_SEQUENCER_FRAME& frame, const string& patternId)
{
	auto edits = std::move(m_TimelineEdits);
	edits.clear();
	auto& sequencer = document.m_CompositionSequencer;
	{
		// Engine::CProfilerScope drawScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.Timeline.Draw");
		sequencer.Render("KoukuTimeline", document.m_CompositionTimeline, frame, document, edits);
	}
	document.m_TimelinePanel.pixelsPerSecond = sequencer.Get_PixelsPerSecond();

	if (sequencer.Get_Status() != document.m_strCompositionLastStatus)
	{
		document.m_strCompositionLastStatus = sequencer.Get_Status();

		if (!document.m_strCompositionLastStatus.empty())
		{
			document.m_strStatus = document.m_strCompositionLastStatus;
		}
	}

	// 판단 1. 위젯이 문서 행을 다 읽은 뒤에만 편집한다. 다음 창에는 비워 둔 버퍼만 넘긴다.
	document.Apply_CompositionSequencerEdits(patternId, edits);
	edits.clear();
	m_TimelineEdits = std::move(edits);
}
NS_END

// 박스 하나의 드래그 결과다. 미리보기와 확정이 같은 값을 쓰도록 Resolve_CompositionBoxChange 한 곳에서 만든다.
struct Client::CKoukuSaydonActionWorkbench::COMPOSITION_BOX_CHANGE final
{
	enum class KIND : uint8_t
	{
		STAGE,
		ANIMATION,
		TIMED,
		PRESENTATION,
		WORLD_CLIP
	};

	KIND eKind = KIND::TIMED;
	// 시퀀서가 그릴 Pattern 기준 시각(ms)이다.
	int64_t iStartMs = 0;
	int64_t iDurationMs = 0;
	// 원래 값과 달라졌는지다. 같으면 확정하지 않는다.
	bool_t bChanged = false;
	// STAGE
	string strStageId;
	uint32_t iStageDurationMs = 0u;
	// ANIMATION: Stage 기준 offset과 원본 clip 구간
	string strOccurrenceId;
	uint32_t iOffsetMs = 0u;
	uint32_t iSourceStartMs = 0u;
	uint32_t iSourceEndMs = 0u;
	uint32_t iPlayMs = 0u;
	// TIMED: Pattern·Logic·Summon·World·Scene Profile 박스
	TIMED_BOX_KIND eTimedKind = TIMED_BOX_KIND::LOGIC;
	bool_t bRepeat = false;
	// PRESENTATION: 시각·원본 시작·fade를 고친 occurrence 사본
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE Presentation;
	// WORLD_CLIP
	KOUKU_WORLD_ANIMATION_EDIT WorldClip;
};

NS_BEGIN(Client)

// 카메라 꼬리와 문서·World·펼침·선택의 변화를 확인하고 바뀐 경우에만 시간축 사본을 다시 만든다.
// 문서 쪽 입력이 바뀌면 문서 세대를 올려 시퀀서가 행 배치를 다시 계산하게 한다. 선택만 바뀌면 플래그만 다시 칠한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_Timeline
void CKoukuSaydonActionWorkbench::Ensure_CompositionTimeline(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const uint32_t durationMs)
{
	// 카메라 복귀 꼬리는 별도 소유자(카메라 저작값)가 바꿀 수 있어 매 프레임 비교한다. 버퍼는 재사용한다.
	vector<uint32_t>& tails = m_CompositionCameraTailScratch;
	tails.clear();

	// 판단 1. tails에 넣을 값은 pattern.PresentationOccurrences의 각 항목에서 가져온다.
	for (const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box : pattern.PresentationOccurrences)
	{
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE* resource =
			Find_DraftPresentationResource(box.strResourceId);

		// 판단 1-1. resource의 멤버 strAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == resource || resource->eKind != KOUKU_SAYDON_PRESENTATION_KIND::CAMERA)
		{
			continue;
		}

		const auto* shot = Find_AuthoringCamera(resource->strAssetId);
		tails.push_back(nullptr == shot ? 0u : shot->iBlendOutMs);
	}

	const bool_t documentChanged = m_iCompositionDraftGeneration != Get_DraftGeneration() ||
								   m_iCompositionWorldGeneration != m_Workbench.m_iWorldSequenceResourceGeneration ||
								   m_iCompositionChildViewGeneration != m_iPatternChildViewGeneration ||
								   m_strCompositionPatternId != pattern.strPatternId ||
								   m_bCompositionCanEditWorld != static_cast<bool_t>(m_Workbench.m_pAuthoring) ||
								   m_CompositionCameraTails != tails || m_CompositionTimeline.iDurationMs != durationMs;
	const bool_t selectionChanged = m_CompositionSelectedStageIds != m_TimelinePanel.selectedStageIds ||
									m_CompositionSelectedOccurrenceIds != m_TimelinePanel.selectedOccurrenceIds ||
									m_strCompositionSelectedWorldClipId != m_SelectedWorldAnimationId ||
									m_strCompositionSelectionPatternId != m_TimelinePanel.selectionPatternId;

	if (!documentChanged && !selectionChanged)
	{
		return;
	}

	if (documentChanged)
	{
		m_iCompositionDraftGeneration = Get_DraftGeneration();
		m_iCompositionWorldGeneration = m_Workbench.m_iWorldSequenceResourceGeneration;
		m_iCompositionChildViewGeneration = m_iPatternChildViewGeneration;
		m_strCompositionPatternId = pattern.strPatternId;
		m_bCompositionCanEditWorld = static_cast<bool_t>(m_Workbench.m_pAuthoring);
		m_CompositionCameraTails = tails;
		++m_iCompositionDocumentRevision;
	}

	m_CompositionSelectedStageIds = m_TimelinePanel.selectedStageIds;
	m_CompositionSelectedOccurrenceIds = m_TimelinePanel.selectedOccurrenceIds;
	m_strCompositionSelectedWorldClipId = m_SelectedWorldAnimationId;
	m_strCompositionSelectionPatternId = m_TimelinePanel.selectionPatternId;
	Build_CompositionTimeline(pattern, durationMs);
}

// Pattern의 Stage·Animation·Logic·Summon·World·Scene Profile·Presentation·자식 Pattern을 공통 트랙으로 옮긴다.
// Presentation은 공유 리소스의 종류(eKind)로 트랙을 고르고, 월드 액터 clip은 액터별 행 묶음으로 나눈다.
// 같은 문서 세대에서는 항상 같은 순서로 박스를 만든다(시퀀서의 행 배치가 박스 순번을 차용한다).
// 호출 위치 · CKoukuSaydonActionWorkbench::Ensure_CompositionTimeline
void CKoukuSaydonActionWorkbench::Build_CompositionTimeline(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const uint32_t durationMs)
{
	COMPOSITION_TIMELINE& timeline = m_CompositionTimeline;
	timeline.Clear();
	m_CompositionWorldClips.clear();
	timeline.eCategory = m_bSequenceWorkspace ? COMPOSITION_CATEGORY::SEQUENCE : COMPOSITION_CATEGORY::BOSS_KOUKU;
	timeline.strItemId = pattern.strPatternId;
	timeline.strItemLabel = pattern.strDisplayName;
	timeline.iDurationMs = durationMs;
	timeline.iDocumentRevision = m_iCompositionDocumentRevision;

	const vector<string>& selectedStages = m_TimelinePanel.selectedStageIds;
	const vector<string>& selectedBoxes = m_TimelinePanel.selectedOccurrenceIds;
	const size_t selectedCount = selectedStages.size() + selectedBoxes.size();
	const bool_t samePattern = m_TimelinePanel.selectionPatternId == pattern.strPatternId;

	// 종류 독립 Timeline 그룹의 멤버다. 멤버를 누르면 Select_TimelineBox가 그룹 전체로 넓혀 함께 옮긴다.
	unordered_set<string> timelineGroupMembers;

	for (const KOUKU_SAYDON_COMPOSITION_TIMELINE_SELECTION_GROUP& group : pattern.TimelineSelectionGroups)
	{
		for (const string& id : group.OccurrenceIds)
		{
			timelineGroupMembers.insert(id);
		}
	}

	// 모든 occurrence 종류가 같은 선택 규칙(Keep_BoxSelection)을 쓰므로 표시·이동 플래그를 한 곳에서 계산한다.
	// 선택 Stage의 Animation은 강조만 하고, 이미 선택한 여러 박스나 그룹 멤버를 누르면 선택 전체를 옮긴다.
	const auto selectionFlags = [&](const string& occurrenceId, const string& stageId, const bool_t grouped)
	{
		uint32_t flags = 0u;
		const bool_t occurrenceSelected =
			std::find(selectedBoxes.begin(), selectedBoxes.end(), occurrenceId) != selectedBoxes.end();
		const bool_t stageSelected =
			!stageId.empty() &&
			std::find(selectedStages.begin(), selectedStages.end(), stageId) != selectedStages.end();

		if (occurrenceSelected)
		{
			flags |= COMPOSITION_BOX_SELECTED;
		}
		else if (stageSelected)
		{
			flags |= COMPOSITION_BOX_HIGHLIGHTED;
		}

		if (grouped || timelineGroupMembers.contains(occurrenceId) ||
			CompositionTimeline::Keep_BoxSelection(
				false,
				samePattern,
				selectedCount,
				occurrenceSelected || stageSelected))
		{
			flags |= COMPOSITION_BOX_MOVES_SELECTION;
		}

		return flags;
	};

	char text[512]{};

	// Stage와 Stage 안 Animation. Animation 시각은 Stage 시작을 더한 Pattern 기준 ms로 싣는다.
	uint32_t stageStartMs = 0u;

	// 판단 1. timeline.Stages에 넣을 값은 pattern.Stages의 각 항목에서 가져온다.
	for (const KOUKU_SAYDON_COMPOSITION_STAGE& stage : pattern.Stages)
	{
		COMPOSITION_STAGE& stageRow = timeline.Stages.emplace_back();
		stageRow.strStageId = stage.strStageId;
		stageRow.strLabel = stage.strStageId;
		stageRow.iStartMs = stageStartMs;
		stageRow.iDurationMs = stage.iDurationMs;
		stageRow.iFlags =
			COMPOSITION_STAGE_RESIZABLE |
			(std::find(selectedStages.begin(), selectedStages.end(), stage.strStageId) != selectedStages.end()
				 ? COMPOSITION_BOX_SELECTED
				 : 0u);

		// 판단 1-1. timeline.Boxes에 넣을 값은 stage.AnimationOccurrences의 각 항목에서 가져온다.
		for (const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence : stage.AnimationOccurrences)
		{
			COMPOSITION_BOX& box = timeline.Boxes.emplace_back();
			box.strBoxId = occurrence.strOccurrenceId;
			box.eTrack = COMPOSITION_TRACK::ANIMATION;
			box.strStageId = stage.strStageId;
			box.strLabel = occurrence.strRuntimeClip;
			std::snprintf(
				text,
				sizeof(text),
				"%s\n%s | offset %u ms | source %u ms | play %u ms | x%.2f | %s",
				occurrence.strOccurrenceId.c_str(),
				stage.strStageId.c_str(),
				occurrence.iStartOffsetMs,
				occurrence.iSourceStartMs,
				occurrence.iPlayMs,
				occurrence.fPlayRate,
				occurrence.strEndPolicy.c_str());
			box.strTooltip = text;
			box.iStartMs = stageStartMs + occurrence.iStartOffsetMs;
			box.iDurationMs = occurrence.iPlayMs;
			box.iFlags = selectionFlags(occurrence.strOccurrenceId, stage.strStageId, false);
		}

		stageStartMs += stage.iDurationMs;
	}

	// 월드 occurrence가 재생하는 액터 clip. World·slot별 행 묶음으로 나눠 다른 액터의 clip이 한 행에 섞이지 않게 한다.
	for (const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& worldBox : pattern.WorldOccurrences)
	{
		const KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION* world = Find_World(m_DraftEditor.Read(), worldBox.strWorldId);

		// 판단 2. world의 멤버 strSequenceInstanceId에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (nullptr == world)
		{
			continue;
		}

		const auto source = std::find_if(
			m_Workbench.m_WorldSequenceResources.begin(),
			m_Workbench.m_WorldSequenceResources.end(),
			[&](const KOUKU_WORLD_SEQUENCE_RESOURCE& row)
			{
				return row.strInstanceId == world->strSequenceInstanceId;
			});

		// 판단 3. worldBox.fPlaybackSpeed는 뒤 계산의 분모다. 0으로 나눌 수 없는 경우를 계산 전에 분리한다.
		if (source == m_Workbench.m_WorldSequenceResources.end() || worldBox.fPlaybackSpeed <= 0.f)
		{
			continue;
		}

		for (size_t index = 0u; index < source->AnimationTracks.size(); ++index)
		{
			const auto& clip = source->AnimationTracks[index];
			const uint32_t start = static_cast<uint32_t>(std::llround(clip.fStartMs / worldBox.fPlaybackSpeed));
			const uint32_t end = (std::min)(worldBox.iDurationMs,
											static_cast<uint32_t>(std::llround(clip.fEndMs / worldBox.fPlaybackSpeed)));

			if (end <= start)
			{
				continue;
			}

			COMPOSITION_WORLD_CLIP& row = m_CompositionWorldClips.emplace_back();
			row.strBoxId = worldBox.strOccurrenceId + ".clip-info." + std::to_string(index);
			row.strOccurrenceId = worldBox.strOccurrenceId;
			row.iStartMs = worldBox.iStartMs + start;
			row.iDurationMs = end - start;
			row.Edit = {
				source->strInstanceId,
				clip.strSlotId,
				clip.strClipName,
				clip.iLocalStartMs,
				clip.iLocalStartMs,
				clip.iSourceStartMs,
				clip.iSourceEndMs};
			row.fLocalSpeed = clip.fInstanceSpeed * worldBox.fPlaybackSpeed;
			row.fNativeSpeed = clip.fPlaybackRate * worldBox.fPlaybackSpeed;
			row.fTrackRate = clip.fTrackPlaybackRate;
			row.bEditable = !clip.bLoop && clip.iSourceEndMs > clip.iSourceStartMs && row.fLocalSpeed > 0. &&
							row.fNativeSpeed > 0. && static_cast<bool_t>(m_Workbench.m_pAuthoring);

			const string& actorLabel =
				!source->strObjectDisplayName.empty()
					? source->strObjectDisplayName
					: (!world->strDisplayName.empty() ? world->strDisplayName : source->strDisplayName);
			COMPOSITION_BOX& box = timeline.Boxes.emplace_back();
			box.strBoxId = row.strBoxId;
			box.eTrack = COMPOSITION_TRACK::ANIMATION;
			box.strLabel = clip.strDisplayName.empty() ? clip.strClipName : clip.strDisplayName;
			box.strLaneKey = worldBox.strOccurrenceId + "|" + clip.strSlotId;
			box.strLaneLabel = actorLabel;
			std::snprintf(
				text,
				sizeof(text),
				"%s\nActor: %s\nWorld occurrence: %s | Slot: %s\n%u - %u ms | Source %u - %u ms\n%s",
				box.strLabel.c_str(),
				actorLabel.c_str(),
				worldBox.strOccurrenceId.c_str(),
				clip.strSlotId.c_str(),
				row.iStartMs,
				row.iStartMs + row.iDurationMs,
				clip.iSourceStartMs,
				clip.iSourceEndMs,
				row.bEditable ? "Drag center: move. Drag either edge: trim this clip. Save commits the animation."
							  : "This legacy clip has no explicit Source Out.");
			box.strTooltip = text;
			box.iStartMs = row.iStartMs;
			box.iDurationMs = row.iDurationMs;
			box.iColor = IM_COL32(105, 151, 186, 240);
			box.iFlags = COMPOSITION_BOX_EXCLUSIVE_SELECTION | (row.bEditable ? 0u : COMPOSITION_BOX_READ_ONLY) |
						 (m_SelectedWorldAnimationId == row.strBoxId ? COMPOSITION_BOX_SELECTED : 0u);
		}
	}

	// Logic. 결과 칸(Success/Fail/Timeout)의 RESULT Logic ID를 함께 싣는다.
	for (const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& logicBox : pattern.LogicOccurrences)
	{
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* logic = Find_Logic(m_DraftEditor.Read(), logicBox.strLogicId);
		COMPOSITION_BOX& box = timeline.Boxes.emplace_back();
		box.strBoxId = logicBox.strOccurrenceId;
		box.eTrack = COMPOSITION_TRACK::LOGIC;
		box.strResourceId = logicBox.strLogicId;
		box.strLabel =
			nullptr == logic ? logicBox.strLogicId : logic->strDisplayName + " [" + logic->strLogicType + "]";

		for (const KOUKU_SAYDON_OUTCOME_SLOT slot :
			 {KOUKU_SAYDON_OUTCOME_SLOT::SUCCESS, KOUKU_SAYDON_OUTCOME_SLOT::FAIL, KOUKU_SAYDON_OUTCOME_SLOT::TIMEOUT})
		{
			const vector<string>& targets = logicBox.Outcomes(slot);

			// 판단 4. targets에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			if (targets.empty())
			{
				continue;
			}

			const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* first = Find_Logic(m_DraftEditor.Read(), targets.front());
			box.strLabel += string("  ") + Outcome_SlotLabel(slot) + ">" +
							(nullptr == first ? targets.front() : first->strDisplayName) +
							(targets.size() > 1u ? " +" + std::to_string(targets.size() - 1u) : string());
		}

		std::snprintf(
			text,
			sizeof(text),
			"%s\n%s | start %u ms | lifetime %u ms",
			logicBox.strOccurrenceId.c_str(),
			box.strLabel.c_str(),
			logicBox.iStartMs,
			logicBox.iDurationMs);
		box.strTooltip = text;
		box.iStartMs = logicBox.iStartMs;
		box.iDurationMs = logicBox.iDurationMs;
		box.Results.SuccessResultIds = logicBox.OnSuccessLogicIds;
		box.Results.FailResultIds = logicBox.OnFailLogicIds;
		box.Results.TimeoutResultIds = logicBox.OnTimeoutLogicIds;
		box.iFlags =
			selectionFlags(logicBox.strOccurrenceId, {}, false) | (logicBox.bEnabled ? 0u : COMPOSITION_BOX_DISABLED);
	}

	// Summon
	for (const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE& summonBox : pattern.SummonOccurrences)
	{
		const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION* summon =
			Find_Summon(m_DraftEditor.Read(), summonBox.strSummonId);
		COMPOSITION_BOX& box = timeline.Boxes.emplace_back();
		box.strBoxId = summonBox.strOccurrenceId;
		box.eTrack = COMPOSITION_TRACK::SUMMON;
		box.strResourceId = summonBox.strSummonId;
		box.strLabel = nullptr == summon ? summonBox.strSummonId : summon->strDisplayName;
		std::snprintf(
			text,
			sizeof(text),
			"%s\n%s | spawn %u ms | lifetime %u ms",
			summonBox.strOccurrenceId.c_str(),
			box.strLabel.c_str(),
			summonBox.iStartMs,
			summonBox.iDurationMs);
		box.strTooltip = text;
		box.iStartMs = summonBox.iStartMs;
		box.iDurationMs = summonBox.iDurationMs;
		box.iFlags = selectionFlags(summonBox.strOccurrenceId, {}, false);
	}

	// World. 왼쪽은 sequence 시작 ms, 폭은 저작한 표시 구간이다.
	for (const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& worldBox : pattern.WorldOccurrences)
	{
		const KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION* world = Find_World(m_DraftEditor.Read(), worldBox.strWorldId);
		COMPOSITION_BOX& box = timeline.Boxes.emplace_back();
		box.strBoxId = worldBox.strOccurrenceId;
		box.eTrack = COMPOSITION_TRACK::WORLD;
		box.strResourceId = worldBox.strWorldId;
		std::snprintf(text, sizeof(text), " x%.2f", worldBox.fPlaybackSpeed);
		box.strLabel = (nullptr == world ? worldBox.strWorldId : world->strDisplayName) + text;
		std::snprintf(
			text,
			sizeof(text),
			"%s\n%s | start %u ms | shown %u ms | speed x%.2f",
			worldBox.strOccurrenceId.c_str(),
			box.strLabel.c_str(),
			worldBox.iStartMs,
			worldBox.iDurationMs,
			worldBox.fPlaybackSpeed);
		box.strTooltip = text;
		box.iStartMs = worldBox.iStartMs;
		box.iDurationMs = worldBox.iDurationMs;
		box.iFlags = selectionFlags(worldBox.strOccurrenceId, {}, false);
	}

	// 판단 5. Scene Profile. 폭은 해당 profile을 유지하는 저작 구간이다.
	for (const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE& sceneBox : pattern.SceneProfileOccurrences)
	{
		const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION* profile =
			Find_SceneProfile(m_DraftEditor.Read(), sceneBox.strSceneProfileId);
		COMPOSITION_BOX& box = timeline.Boxes.emplace_back();
		box.strBoxId = sceneBox.strOccurrenceId;
		box.eTrack = COMPOSITION_TRACK::SCENE_PROFILE;
		box.strResourceId = sceneBox.strSceneProfileId;
		box.strLabel = nullptr == profile ? sceneBox.strSceneProfileId : profile->strDisplayName;
		std::snprintf(
			text,
			sizeof(text),
			"%s\n%s | start %u ms | lifetime %u ms | blend %u ms",
			sceneBox.strOccurrenceId.c_str(),
			box.strLabel.c_str(),
			sceneBox.iStartMs,
			sceneBox.iDurationMs,
			sceneBox.iBlendMs);
		box.strTooltip = text;
		box.iStartMs = sceneBox.iStartMs;
		box.iDurationMs = sceneBox.iDurationMs;
		box.iFlags = selectionFlags(sceneBox.strOccurrenceId, {}, false);
	}

	// Presentation. 공유 리소스의 종류로 트랙을 고르고, 카메라는 복귀 꼬리를, Collider는 연결 Logic을 싣는다.
	for (const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& presentationBox : pattern.PresentationOccurrences)
	{
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE* resource =
			Find_DraftPresentationResource(presentationBox.strResourceId);

		if (nullptr == resource)
		{
			continue;
		}

		COMPOSITION_TRACK track = COMPOSITION_TRACK::EFFECT;

		switch (resource->eKind)
		{
		case KOUKU_SAYDON_PRESENTATION_KIND::EFFECT:
			track = COMPOSITION_TRACK::EFFECT;
			break;
		case KOUKU_SAYDON_PRESENTATION_KIND::SOUND:
			track = COMPOSITION_TRACK::SOUND;
			break;
		case KOUKU_SAYDON_PRESENTATION_KIND::CAMERA:
			track = COMPOSITION_TRACK::CAMERA;
			break;
		case KOUKU_SAYDON_PRESENTATION_KIND::COLLIDER:
			track = COMPOSITION_TRACK::COLLIDER;
			break;
		case KOUKU_SAYDON_PRESENTATION_KIND::LIGHT:
			track = COMPOSITION_TRACK::LIGHT;
			break;
		case KOUKU_SAYDON_PRESENTATION_KIND::WORLD:
			track = COMPOSITION_TRACK::WORLD;
			break;
		case KOUKU_SAYDON_PRESENTATION_KIND::SCENE_PROFILE:
			track = COMPOSITION_TRACK::SCENE_PROFILE;
			break;
		case KOUKU_SAYDON_PRESENTATION_KIND::SUBTITLE:
			track = COMPOSITION_TRACK::SUBTITLE;
			break;
		}

		COMPOSITION_BOX& box = timeline.Boxes.emplace_back();
		box.strBoxId = presentationBox.strOccurrenceId;
		box.eTrack = track;
		box.strResourceId = presentationBox.strResourceId;
		box.strLabel = resource->strDisplayName;
		box.strGroupId = presentationBox.strSelectionGroupId;
		box.strLinkedBoxId = presentationBox.Anchor.strLogicOccurrenceId;

		const char* groupPrefix = presentationBox.strSelectionGroupId.empty() ? "" : "\nGroup: ";

		if (resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND)
		{
			std::snprintf(
				text,
				sizeof(text),
				"%s\n%s\nTimeline %u..%u ms | WAV %u..%u ms\nLeft/right edge: trim | Middle: move",
				presentationBox.strOccurrenceId.c_str(),
				resource->strDisplayName.c_str(),
				presentationBox.iStartMs,
				presentationBox.iStartMs + presentationBox.iDurationMs,
				presentationBox.Sound.iSoundSourceStartMs,
				presentationBox.Sound.iSoundSourceStartMs + presentationBox.iDurationMs);
		}
		else if (resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT)
		{
			std::snprintf(
				text,
				sizeof(text),
				"%s\n%s\nTimeline %u..%u ms | Effect source in %u ms\nLeft/right edge: trim | Middle: move%s%s",
				presentationBox.strOccurrenceId.c_str(),
				resource->strDisplayName.c_str(),
				presentationBox.iStartMs,
				presentationBox.iStartMs + presentationBox.iDurationMs,
				presentationBox.Effect.iEffectSourceStartMs,
				groupPrefix,
				presentationBox.strSelectionGroupId.c_str());
		}
		else
		{
			std::snprintf(
				text,
				sizeof(text),
				"%s\n%s | start %u ms | lifetime %u ms%s%s",
				presentationBox.strOccurrenceId.c_str(),
				resource->strDisplayName.c_str(),
				presentationBox.iStartMs,
				presentationBox.iDurationMs,
				groupPrefix,
				presentationBox.strSelectionGroupId.c_str());
		}

		box.strTooltip = text;
		box.iStartMs = presentationBox.iStartMs;
		box.iDurationMs = presentationBox.iDurationMs;

		if (resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::CAMERA)
		{
			if (const auto* shot = Find_AuthoringCamera(resource->strAssetId))
			{
				box.iTailMs = shot->iBlendOutMs;
			}
		}

		box.iFlags = selectionFlags(presentationBox.strOccurrenceId, {}, !presentationBox.strSelectionGroupId.empty());
	}

	// 자식 Pattern 배치. occurrence마다 행 묶음을 따로 두고, 펼친 자식 행은 같은 묶음의 읽기 전용 박스로 싣는다.
	for (size_t index = 0u; index < pattern.PatternOccurrences.size(); ++index)
	{
		const KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE& childBox = pattern.PatternOccurrences[index];
		const string label =
			index < m_PatternChildGroups.size() ? m_PatternChildGroups[index].label : childBox.strPatternId;
		COMPOSITION_BOX& box = timeline.Boxes.emplace_back();
		box.strBoxId = childBox.strOccurrenceId;
		box.eTrack = COMPOSITION_TRACK::PATTERN;
		box.strResourceId = childBox.strPatternId;
		box.strLabel = label;
		box.strLaneKey = childBox.strOccurrenceId;
		box.strLaneLabel = label;
		std::snprintf(
			text,
			sizeof(text),
			"%s\n%s | spawn %u ms | lifetime %u ms",
			childBox.strOccurrenceId.c_str(),
			label.c_str(),
			childBox.iStartMs,
			childBox.iDurationMs);
		box.strTooltip = text;
		box.iStartMs = childBox.iStartMs;
		box.iDurationMs = childBox.iDurationMs;
		box.iFlags = selectionFlags(childBox.strOccurrenceId, {}, false);
	}

	for (const PATTERN_CHILD_ROW& childRow : m_PatternChildRows)
	{
		COMPOSITION_BOX& box = timeline.Boxes.emplace_back();
		box.strBoxId = childRow.runtimeId;
		box.eTrack = COMPOSITION_TRACK::PATTERN;
		box.strLabel = childRow.label;
		box.strLaneKey = childRow.ownerOccurrenceId;
		std::snprintf(
			text,
			sizeof(text),
			"%s\n%u..%u ms in Parent\nSource: %s / %s\nClick to edit the shared source box.",
			childRow.label.c_str(),
			childRow.startMs,
			childRow.startMs + childRow.durationMs,
			childRow.patternId.c_str(),
			childRow.occurrenceId.c_str());
		box.strTooltip = text;
		box.iStartMs = childRow.startMs;
		box.iDurationMs = childRow.durationMs;
		box.iColor = childRow.color;
		box.iFlags = COMPOSITION_BOX_READ_ONLY | COMPOSITION_BOX_EXCLUSIVE_SELECTION;
	}
}

// Parent Pattern의 자식 행 펼침 체크 목록이다. 체크하면 그 자식 Pattern의 행을 Pattern 트랙 아래에 읽기 전용으로 보여 준다.
void CKoukuSaydonActionWorkbench::Render_PatternChildRowToggles(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	// 판단 1. 자식 패턴이 있어야 접기 선택에 의미가 있다. 펼침 상태는 자식 발생 ID별로 기록해 같은 패턴을 여러 번
	// 배치해도 각각 따로 열 수 있다.
	if (pattern.PatternOccurrences.empty())
	{
		return;
	}

	if (!ImGui::TreeNodeEx("Child Pattern rows##KoukuChildRows", ImGuiTreeNodeFlags_DefaultOpen))
	{
		return;
	}

	for (size_t index = 0u; index < pattern.PatternOccurrences.size(); ++index)
	{
		const KOUKU_SAYDON_COMPOSITION_PATTERN_OCCURRENCE& childBox = pattern.PatternOccurrences[index];
		bool expanded = Is_PatternChildRowsExpanded(pattern.strPatternId, childBox.strOccurrenceId);
		const char* label = index < m_PatternChildGroups.size() ? m_PatternChildGroups[index].label.c_str()
																: childBox.strPatternId.c_str();

		ImGui::PushID(childBox.strOccurrenceId.c_str());

		if (ImGui::Checkbox(label, &expanded))
		{
			(void)Set_PatternChildRowsExpanded(pattern.strPatternId, childBox.strOccurrenceId, expanded);
		}

		ImGui::PopID();
	}

	ImGui::TreePop();
}

// 박스 하나의 이동·자르기·Stage 길이 결과를 기존 문서 규칙으로 계산한다. 문서는 바꾸지 않는다.
// Animation은 Stage 안 offset과 원본 clip 구간, Effect·Sound는 원본 시작 위치, World는 시작만 Pattern 안에 둔다.
bool_t CKoukuSaydonActionWorkbench::Resolve_CompositionBoxChange(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
	const COMPOSITION_DRAG& drag,
	COMPOSITION_BOX_CHANGE& outChange,
	string& outStatus)
{
	const uint32_t durationMs = Pattern_DurationMs(pattern);
	const CompositionTimeline::BoxGesture gesture =
		drag.eMode == COMPOSITION_DRAG_MODE::TRIM_START ? CompositionTimeline::BoxGesture::TRIM_START
		: drag.eMode == COMPOSITION_DRAG_MODE::TRIM_END ? CompositionTimeline::BoxGesture::TRIM_END
														: CompositionTimeline::BoxGesture::MOVE;
	const bool_t trim = gesture != CompositionTimeline::BoxGesture::MOVE;

	// Stage 길이. 안의 Animation이 차지한 끝보다 짧게 줄이지 않는다.
	if (drag.eMode == COMPOSITION_DRAG_MODE::RESIZE_STAGE)
	{
		const KOUKU_SAYDON_COMPOSITION_STAGE* stage = Find_Stage(pattern, drag.strBoxId);

		// 판단 1. stage의 멤버 AnimationOccurrences에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == stage)
		{
			outStatus = "The Stage changed before the resize; previous timing preserved.";
			return false;
		}

		uint32_t occupiedEnd = 1u;

		for (const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& box : stage->AnimationOccurrences)
		{
			occupiedEnd = (std::max)(occupiedEnd, box.iStartOffsetMs + box.iPlayMs);
		}

		const uint32_t changed = static_cast<uint32_t>(std::clamp(
			static_cast<int64_t>(stage->iDurationMs) + drag.iDeltaMs,
			static_cast<int64_t>(occupiedEnd),
			static_cast<int64_t>(MAX_EDITOR_TIME_MS)));

		outChange.eKind = COMPOSITION_BOX_CHANGE::KIND::STAGE;
		outChange.strStageId = stage->strStageId;
		outChange.iStageDurationMs = changed;
		outChange.iStartMs = drag.iOriginStartMs;
		outChange.iDurationMs = changed;
		outChange.bChanged = changed != stage->iDurationMs;
		return true;
	}

	if (drag.eTrack == COMPOSITION_TRACK::ANIMATION)
	{
		// 월드 액터 clip. 액터 시계(local)와 원본 clip 시계(native)를 각 배속으로 바꿔 자른다.
		const auto clip = std::find_if(
			m_CompositionWorldClips.begin(),
			m_CompositionWorldClips.end(),
			[&](const COMPOSITION_WORLD_CLIP& row)
			{
				return row.strBoxId == drag.strBoxId;
			});

		// 판단 2. clip가 m_CompositionWorldClips의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (clip != m_CompositionWorldClips.end())
		{
			if (!clip->bEditable)
			{
				outStatus = "This world clip cannot be edited here.";
				return false;
			}

			KOUKU_WORLD_ANIMATION_EDIT changed = clip->Edit;
			const double deltaMs = static_cast<double>(drag.iDeltaMs);

			if (gesture == CompositionTimeline::BoxGesture::TRIM_START)
			{
				const int64_t minimum =
					-(std::min)(int64_t(changed.startMs),
								static_cast<int64_t>(std::floor(changed.sourceInMs / clip->fTrackRate)));
				const int64_t maximum = static_cast<int64_t>(
					std::floor((changed.sourceOutMs - changed.sourceInMs - 1u) / clip->fTrackRate));
				const int64_t delta =
					std::clamp(static_cast<int64_t>(std::llround(deltaMs * clip->fLocalSpeed)), minimum, maximum);

				changed.startMs = static_cast<uint32_t>(int64_t(changed.startMs) + delta);
				changed.sourceInMs = static_cast<uint32_t>(std::clamp(
					int64_t(changed.sourceInMs) + static_cast<int64_t>(std::llround(delta * clip->fTrackRate)),
					int64_t{0},
					int64_t(changed.sourceOutMs) - 1));
			}
			else if (gesture == CompositionTimeline::BoxGesture::TRIM_END)
			{
				changed.sourceOutMs = static_cast<uint32_t>(std::clamp(
					int64_t(changed.sourceOutMs) + static_cast<int64_t>(std::llround(deltaMs * clip->fNativeSpeed)),
					int64_t(changed.sourceInMs) + 1,
					int64_t{600000}));
			}
			else
			{
				changed.startMs = static_cast<uint32_t>(std::clamp(
					int64_t(changed.startMs) + static_cast<int64_t>(std::llround(deltaMs * clip->fLocalSpeed)),
					int64_t{0},
					int64_t{599999}));
			}

			outChange.eKind = COMPOSITION_BOX_CHANGE::KIND::WORLD_CLIP;
			outChange.WorldClip = changed;
			outChange.iStartMs = static_cast<int64_t>(clip->iStartMs) +
								 static_cast<int64_t>(std::llround(
									 (static_cast<double>(changed.startMs) - static_cast<double>(clip->Edit.startMs)) /
									 clip->fLocalSpeed));
			outChange.iDurationMs = static_cast<int64_t>(
				std::llround(static_cast<double>(changed.sourceOutMs - changed.sourceInMs) / clip->fNativeSpeed));
			outChange.bChanged = changed.startMs != clip->Edit.startMs || changed.sourceInMs != clip->Edit.sourceInMs ||
								 changed.sourceOutMs != clip->Edit.sourceOutMs;
			return true;
		}

		// 보스 Animation. Stage 안에서만 움직이고, 자르기는 원본 clip 길이 안에서 Trim_AnimationWindow 규칙을 쓴다.
		const KOUKU_SAYDON_COMPOSITION_STAGE* stage = nullptr;
		const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE* occurrence =
			Find_Occurrence(pattern, drag.strBoxId, &stage);

		// 판단 3. occurrence의 멤버 iStartOffsetMs에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == occurrence || nullptr == stage)
		{
			outStatus = "The Animation box changed before the edit; previous timing preserved.";
			return false;
		}

		uint32_t stageStartMs = 0u;

		for (const KOUKU_SAYDON_COMPOSITION_STAGE& row : pattern.Stages)
		{
			if (&row == stage)
			{
				break;
			}

			stageStartMs += row.iDurationMs;
		}

		int64_t offset = occurrence->iStartOffsetMs;
		int64_t source = occurrence->iSourceStartMs;
		int64_t play = occurrence->iPlayMs;
		KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE trimmed = *occurrence;

		if (trim)
		{
			uint32_t nativeMs = 0u;
			(void)Resolve_NativeClipMs(*occurrence, nativeMs);
			(void)CKoukuSaydonCompositionDocument::Trim_AnimationWindow(
				trimmed,
				drag.iDeltaMs,
				gesture == CompositionTimeline::BoxGesture::TRIM_START,
				stage->iDurationMs,
				nativeMs);
			offset = trimmed.iStartOffsetMs;
			source = trimmed.iSourceStartMs;
			play = trimmed.iPlayMs;
		}
		else
		{
			offset = std::clamp(
				offset + drag.iDeltaMs,
				int64_t{0},
				(std::max)(int64_t{0}, static_cast<int64_t>(stage->iDurationMs) - play));
		}

		outChange.eKind = COMPOSITION_BOX_CHANGE::KIND::ANIMATION;
		outChange.strOccurrenceId = occurrence->strOccurrenceId;
		outChange.iOffsetMs = static_cast<uint32_t>(offset);
		outChange.iSourceStartMs = static_cast<uint32_t>(source);
		outChange.iSourceEndMs = trimmed.iSourceEndMs;
		outChange.iPlayMs = static_cast<uint32_t>(play);
		outChange.iStartMs = static_cast<int64_t>(stageStartMs) + offset;
		outChange.iDurationMs = play;
		outChange.bChanged =
			offset != occurrence->iStartOffsetMs || source != occurrence->iSourceStartMs || play != occurrence->iPlayMs;
		return true;
	}

	// Pattern 기준 시각을 쓰는 박스. World는 재생 꼬리가 Pattern 밖으로 나가도 시작만 Pattern 안에 둔다.
	const auto timedWindow = [&](const TIMED_BOX_KIND kind,
								 const string& occurrenceId,
								 const uint32_t startMs,
								 const uint32_t lengthMs,
								 const CompositionTimeline::BOX_TIME_POLICY policy,
								 const bool_t repeat)
	{
		const CompositionTimeline::BOX_TIME_WINDOW window =
			CompositionTimeline::Update_BoxWindow(gesture, {startMs, lengthMs}, drag.iDeltaMs, policy, durationMs);

		outChange.eKind = COMPOSITION_BOX_CHANGE::KIND::TIMED;
		outChange.eTimedKind = kind;
		outChange.strOccurrenceId = occurrenceId;
		outChange.bRepeat = repeat;
		outChange.iStartMs = window.startMs;
		outChange.iDurationMs = window.durationMs;
		outChange.bChanged = window.startMs != startMs || window.durationMs != lengthMs;
		return true;
	};

	switch (drag.eTrack)
	{
	case COMPOSITION_TRACK::LOGIC:
		if (const auto* box = Find_LogicBox(pattern, drag.strBoxId))
		{
			return timedWindow(
				TIMED_BOX_KIND::LOGIC,
				box->strOccurrenceId,
				box->iStartMs,
				box->iDurationMs,
				CompositionTimeline::BOX_TIME_POLICY::CONTAINED,
				false);
		}
		break;
	case COMPOSITION_TRACK::SUMMON:
		if (const auto* box = Find_SummonBox(pattern, drag.strBoxId))
		{
			return timedWindow(
				TIMED_BOX_KIND::SUMMON,
				box->strOccurrenceId,
				box->iStartMs,
				box->iDurationMs,
				CompositionTimeline::BOX_TIME_POLICY::CONTAINED,
				false);
		}
		break;
	case COMPOSITION_TRACK::SCENE_PROFILE:
		if (const auto* box = Find_SceneProfileBox(pattern, drag.strBoxId))
		{
			return timedWindow(
				TIMED_BOX_KIND::SCENE_PROFILE,
				box->strOccurrenceId,
				box->iStartMs,
				box->iDurationMs,
				CompositionTimeline::BOX_TIME_POLICY::CONTAINED,
				false);
		}
		break;
	case COMPOSITION_TRACK::PATTERN:
		if (const auto* box = Find_PatternBox(pattern, drag.strBoxId))
		{
			return timedWindow(
				TIMED_BOX_KIND::PATTERN,
				box->strOccurrenceId,
				box->iStartMs,
				box->iDurationMs,
				CompositionTimeline::BOX_TIME_POLICY::CONTAINED,
				box->bRepeat);
		}
		break;
	case COMPOSITION_TRACK::WORLD:
		if (const auto* box = Find_WorldBox(pattern, drag.strBoxId))
		{
			return timedWindow(
				TIMED_BOX_KIND::WORLD,
				box->strOccurrenceId,
				box->iStartMs,
				box->iDurationMs,
				CompositionTimeline::BOX_TIME_POLICY::WORLD_TAIL,
				false);
		}
		break;
	default:
		break;
	}

	// Presentation. Effect·Sound를 자르면 원본 시작 위치도 함께 옮긴다. 나머지는 Pattern 안에서 움직인다.
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE* presentation = Find_PresentationBox(pattern, drag.strBoxId);
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE* resource =
		nullptr == presentation ? nullptr : Find_DraftPresentationResource(presentation->strResourceId);

	if (nullptr == presentation || nullptr == resource)
	{
		outStatus = "The timeline box changed before the edit; previous timing preserved.";
		return false;
	}

	int64_t start = presentation->iStartMs;
	int64_t length = presentation->iDurationMs;
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE mediaWindow = *presentation;
	const bool_t effect = resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
	const bool_t sound = resource->eKind == KOUKU_SAYDON_PRESENTATION_KIND::SOUND;

	if ((sound || effect) && trim)
	{
		Trim_PresentationWindow(
			mediaWindow,
			drag.iDeltaMs,
			gesture == CompositionTimeline::BoxGesture::TRIM_START,
			durationMs,
			effect ? resource->iDurationMs : Resolve_SoundDurationMs(*resource),
			effect);
		start = mediaWindow.iStartMs;
		length = mediaWindow.iDurationMs;
	}
	else
	{
		const CompositionTimeline::BOX_TIME_WINDOW window = CompositionTimeline::Update_BoxWindow(
			gesture,
			{start, length},
			drag.iDeltaMs,
			CompositionTimeline::BOX_TIME_POLICY::CONTAINED,
			durationMs);

		start = window.startMs;
		length = window.durationMs;
	}

	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE edited = *presentation;
	edited.iStartMs = static_cast<uint32_t>(start);
	edited.iDurationMs = static_cast<uint32_t>(length);

	if (effect)
	{
		edited.Effect.iEffectSourceStartMs = mediaWindow.Effect.iEffectSourceStartMs;
		edited.Effect.EffectSourceTimeKeys = mediaWindow.Effect.EffectSourceTimeKeys;
	}
	else if (sound)
	{
		edited.Sound.iSoundSourceStartMs = mediaWindow.Sound.iSoundSourceStartMs;
	}

	edited.Effect.iFadeInMs = (std::min)(presentation->Effect.iFadeInMs, edited.iDurationMs);
	edited.Effect.iFadeOutMs =
		(std::min)(presentation->Effect.iFadeOutMs, edited.iDurationMs - edited.Effect.iFadeInMs);
	outChange.eKind = COMPOSITION_BOX_CHANGE::KIND::PRESENTATION;
	outChange.Presentation = std::move(edited);
	outChange.iStartMs = start;
	outChange.iDurationMs = length;
	outChange.bChanged = start != presentation->iStartMs || length != presentation->iDurationMs;

	return true;
}

// 공용 시퀀서가 드래그 중 매 프레임 묻는다. 선택 전체 이동은 Prepare_TimelineSelectionMove가 공통 이동량을 제한한다.
// 가상 호출 경로 · ICompositionSequencerHost::Preview_CompositionDrag(CompositionSequencer.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
bool CKoukuSaydonActionWorkbench::Preview_CompositionDrag(
	const COMPOSITION_DRAG& drag, COMPOSITION_DRAG_PREVIEW& outPreview, string& outStatus)
{
	const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);

	if (nullptr == pattern || !pattern->strLoadError.empty())
	{
		outStatus = "The Pattern changed during the timeline drag; previous timing preserved.";
		return false;
	}

	if (drag.eMode == COMPOSITION_DRAG_MODE::MOVE_SELECTION)
	{
		TIMELINE_SELECTION_MOVE move;

		// 판단 1. 드래그 중에는 원본 문서에 바로 쓰지 않고 현재 선택의 이동·크기 후보를 계산한다. 읽기에 실패한 패턴이나
		// 허용 범위를 벗어난 후보는 미리보기에 반환하지 않는다.
		if (!Prepare_TimelineSelectionMove(
				m_DraftEditor.Read(),
				*pattern,
				m_TimelinePanel.selectedStageIds,
				m_TimelinePanel.selectedOccurrenceIds,
				drag.iDeltaMs,
				move,
				outStatus))
		{
			return false;
		}

		outPreview.iMoveDeltaMs = move.deltaMs;
		return true;
	}

	COMPOSITION_BOX_CHANGE change;

	if (!Resolve_CompositionBoxChange(*pattern, drag, change, outStatus))
	{
		return false;
	}

	outPreview.iStartMs = change.iStartMs;
	outPreview.iDurationMs = change.iDurationMs;

	return true;
}

// 드래그를 놓은 프레임에 미리보기와 같은 계산으로 결과를 만들고 기존 편집 명령으로 확정한다.
bool_t CKoukuSaydonActionWorkbench::Commit_CompositionDrag(
	const string& patternId, const COMPOSITION_DRAG& drag, string& outStatus)
{
	const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern = Find_Pattern(m_DraftEditor.Read(), patternId);

	if (nullptr == pattern || !pattern->strLoadError.empty())
	{
		outStatus = m_strStatus = "The Pattern changed before the timeline edit; previous timing preserved.";
		return false;
	}

	if (drag.eMode == COMPOSITION_DRAG_MODE::MOVE_SELECTION)
	{
		TIMELINE_SELECTION_MOVE move;

		if (!Prepare_TimelineSelectionMove(
				m_DraftEditor.Read(),
				*pattern,
				m_TimelinePanel.selectedStageIds,
				m_TimelinePanel.selectedOccurrenceIds,
				drag.iDeltaMs,
				move,
				outStatus))
		{
			m_strStatus = outStatus;
			return false;
		}

		const bool_t moved = Move_SelectedBoxes(patternId, move.deltaMs, outStatus);

		m_TimelinePanel.dragMode = DragMode::Inactive;
		m_TimelinePanel.groupDragOccurrenceId.clear();
		m_TimelinePanel.groupDragOccurrenceIds.clear();
		m_TimelinePanel.groupDragStageIds.clear();
		return moved;
	}

	COMPOSITION_BOX_CHANGE change;

	if (!Resolve_CompositionBoxChange(*pattern, drag, change, outStatus))
	{
		m_strStatus = outStatus;
		return false;
	}

	if (!change.bChanged)
	{
		return false;
	}

	switch (change.eKind)
	{
	case COMPOSITION_BOX_CHANGE::KIND::STAGE:
		return Set_StageDuration(patternId, change.strStageId, change.iStageDurationMs, outStatus);
	case COMPOSITION_BOX_CHANGE::KIND::TIMED:
	{
		TIMED_BOX_EDITS edits{};
		edits[static_cast<size_t>(change.eTimedKind)] = {
			change.strOccurrenceId,
			static_cast<uint32_t>(change.iStartMs),
			static_cast<uint32_t>(change.iDurationMs),
			change.bRepeat};
		return Update_Timeline_BoxWindow(patternId, edits, outStatus);
	}
	case COMPOSITION_BOX_CHANGE::KIND::PRESENTATION:
		return Set_PresentationBox(patternId, change.Presentation, outStatus);
	case COMPOSITION_BOX_CHANGE::KIND::WORLD_CLIP:
	{
		Begin_EditHistory(true);

		const bool_t edited = m_Workbench.m_pAuthoring->Edit_WorldAnimation(change.WorldClip, outStatus);

		if (edited)
		{
			m_WorldAnimationEditsPending = true;
			m_DraftEditor.Notify_WorldChanged();
		}

		m_strStatus = outStatus;
		return edited;
	}
	case COMPOSITION_BOX_CHANGE::KIND::ANIMATION:
	{
		KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
		KOUKU_SAYDON_COMPOSITION_PATTERN* editedPattern = Find_Pattern(candidate, patternId);

		if (nullptr == editedPattern)
		{
			outStatus = m_strStatus = "The Pattern changed before the timeline edit; previous timing preserved.";
			return false;
		}

		const MUTABLE_OCCURRENCE found = Find_Occurrence(*editedPattern, change.strOccurrenceId);

		// 판단 1. found.pOccurrence의 멤버 iStartOffsetMs에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == found.pOccurrence)
		{
			outStatus = m_strStatus = "The Animation box changed before the edit; previous timing preserved.";
			return false;
		}

		found.pOccurrence->iStartOffsetMs = change.iOffsetMs;
		found.pOccurrence->iSourceStartMs = change.iSourceStartMs;
		found.pOccurrence->iSourceEndMs = change.iSourceEndMs;
		found.pOccurrence->iBlendInMs = (std::min)(found.pOccurrence->iBlendInMs, change.iPlayMs);
		found.pOccurrence->iPlayMs = change.iPlayMs;
		string policyNote;
		(void)Normalize_EndPolicyForWindow(*found.pOccurrence, policyNote);
		Mark_Draft(candidate, *editedPattern);
		return Commit_Candidate(std::move(candidate), "Updated animation box timing." + policyNote, outStatus);
	}
	}

	return false;
}

// 이번 프레임의 시퀀서 요청을 순서대로 적용한다. 문서를 바꾼 요청(드래그 확정·삭제·복제·Stage 이동) 뒤에는
// 이번 프레임에 만든 나머지 요청을 버린다. 그 요청들은 바뀌기 전 문서를 기준으로 만들어졌기 때문이다.
void CKoukuCompositionEditor::Apply_CompositionSequencerEdits(
	const string& patternId, const vector<COMPOSITION_SEQUENCER_EDIT>& edits)
{
	for (const COMPOSITION_SEQUENCER_EDIT& edit : edits)
	{
		string status;

		if (edit.Dispatch_DocumentCommand(*this, status))
		{
			return;
		}

		switch (std::get<COMPOSITION_SEQUENCER_EDIT_KIND>(edit.operation))
		{
		case COMPOSITION_SEQUENCER_EDIT_KIND::SELECT:
			if (Apply_CompositionSelection(patternId, edit))
			{
				return;
			}
			break;
		case COMPOSITION_SEQUENCER_EDIT_KIND::COMMIT_DRAG:
			(void)Commit_CompositionDrag(patternId, edit.Drag, status);
			return;
		case COMPOSITION_SEQUENCER_EDIT_KIND::DELETE_SELECTION:
			(void)Delete_SelectedBoxes(patternId, status);
			return;
		case COMPOSITION_SEQUENCER_EDIT_KIND::SELECT_ALL:
		{
			// 화면의 행이 아니라 현재 Pattern의 직접 저작 ID 전체를 고른다. 접힌 행·화면 밖 행도 포함한다.
			const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern = Find_Pattern(m_DraftEditor.Read(), patternId);

			if (nullptr == pattern)
			{
				return;
			}

			vector<string> ids = Collect_TimelineOccurrenceIds(*pattern);

			// 판단 1. ids에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
			if (!ids.empty())
			{
				Select_TimelineBox({}, ids.front(), false);
			}

			m_TimelinePanel.selectedStageIds.clear();
			m_TimelinePanel.selectedOccurrenceIds = std::move(ids);
			m_TimelinePanel.selectionPatternId = patternId;
			break;
		}
		case COMPOSITION_SEQUENCER_EDIT_KIND::MOVE_STAGE:
			(void)Move_SelectedStage(patternId, edit.iDirection, status);
			return;
		case COMPOSITION_SEQUENCER_EDIT_KIND::SET_CURSOR:
			(void)Request_PatternScrub(patternId, edit.iCursorMs, status);
			break;
		}
	}
}

// 선택 요청을 기존 선택 함수로 반영한다. 자식 Pattern 행을 누르면 그 원본 Pattern을 열어 true를 돌려준다.
bool_t CKoukuSaydonActionWorkbench::Apply_CompositionSelection(
	const string& patternId, const COMPOSITION_SEQUENCER_EDIT& edit)
{
	const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern = Find_Pattern(m_DraftEditor.Read(), patternId);

	if (nullptr == pattern)
	{
		return true;
	}

	// 빈 곳을 눌렀다. 추가 선택이 아니면 모든 행의 선택과 상세 대상을 비운다.
	// 판단 1. edit.BoxIds에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (edit.BoxIds.empty() && edit.StageIds.empty())
	{
		if (!edit.bAdditive)
		{
			m_TimelinePanel.selectedStageIds.clear();
			m_TimelinePanel.selectedOccurrenceIds.clear();
			m_strSelectedStageId.clear();
			m_SelectedBoxes = {};
			Synchronize_EditorFields();
		}

		return false;
	}

	const auto isProxyRow = [&](const string& id)
	{
		return std::any_of(
				   m_PatternChildRows.begin(),
				   m_PatternChildRows.end(),
				   [&](const PATTERN_CHILD_ROW& row)
				   {
					   return row.runtimeId == id;
				   }) ||
			   std::any_of(
				   m_CompositionWorldClips.begin(),
				   m_CompositionWorldClips.end(),
				   [&](const COMPOSITION_WORLD_CLIP& row)
				   {
					   return row.strBoxId == id;
				   });
	};

	// 사각 선택. 다른 문서의 표시 행(자식 행·월드 clip)은 빼고 현재 선택에 더한 뒤 마지막 박스로 상세 대상을 맞춘다.
	if (edit.bMarquee)
	{
		string focusStage;
		string focusOccurrence;

		// 판단 2. m_TimelinePanel.selectedStageIds에 넣을 값은 edit.StageIds의 각 항목에서 가져온다.
		for (const string& stageId : edit.StageIds)
		{
			if (std::find(m_TimelinePanel.selectedStageIds.begin(), m_TimelinePanel.selectedStageIds.end(), stageId) ==
				m_TimelinePanel.selectedStageIds.end())
			{
				m_TimelinePanel.selectedStageIds.push_back(stageId);
			}

			focusStage = stageId;
			focusOccurrence.clear();
		}

		for (const string& boxId : edit.BoxIds)
		{
			if (isProxyRow(boxId))
			{
				continue;
			}

			if (std::find(
					m_TimelinePanel.selectedOccurrenceIds.begin(),
					m_TimelinePanel.selectedOccurrenceIds.end(),
					boxId) == m_TimelinePanel.selectedOccurrenceIds.end())
			{
				m_TimelinePanel.selectedOccurrenceIds.push_back(boxId);
			}

			focusOccurrence = boxId;
			focusStage.clear();
		}

		if (focusStage.empty() && focusOccurrence.empty())
		{
			Synchronize_EditorFields();
			return false;
		}

		vector<string> selectedStages = m_TimelinePanel.selectedStageIds;

		Expand_TimelineSelection(*pattern, m_TimelinePanel.selectedOccurrenceIds);
		vector<string> selectedOccurrences = m_TimelinePanel.selectedOccurrenceIds;

		if (!focusOccurrence.empty())
		{
			const KOUKU_SAYDON_COMPOSITION_STAGE* stage = nullptr;

			if (Find_Occurrence(*pattern, focusOccurrence, &stage) && nullptr != stage)
			{
				focusStage = stage->strStageId;
			}
		}

		Select_TimelineBox(focusStage, focusOccurrence, false);
		m_TimelinePanel.selectedStageIds = std::move(selectedStages);
		m_TimelinePanel.selectedOccurrenceIds = std::move(selectedOccurrences);
		return false;
	}

	// Stage 클릭
	if (edit.bFocusIsStage && !edit.StageIds.empty())
	{
		Select_TimelineBox(edit.StageIds.front(), {}, edit.bAdditive);
		return false;
	}

	// 판단 3. edit.BoxIds에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (edit.BoxIds.empty())
	{
		return false;
	}

	const string& boxId = edit.BoxIds.front();

	// 펼친 자식 행: 공유 원본 Pattern을 열고 그 박스를 고른다.
	const auto childRow = std::find_if(
		m_PatternChildRows.begin(),
		m_PatternChildRows.end(),
		[&](const PATTERN_CHILD_ROW& row)
		{
			return row.runtimeId == boxId;
		});

	if (childRow != m_PatternChildRows.end())
	{
		const PATTERN_CHILD_ROW selected = *childRow;
		string status;

		if (Select_PatternById(selected.patternId, status))
		{
			m_strParentReturnPatternId = patternId;
			Select_TimelineBox(selected.stageId, selected.occurrenceId, false);
		}

		return true;
	}

	// 판단 4. 월드 액터 clip: Pattern 선택과 별도로 한 clip만 고른다.
	if (std::any_of(
			m_CompositionWorldClips.begin(),
			m_CompositionWorldClips.end(),
			[&](const COMPOSITION_WORLD_CLIP& row)
			{
				return row.strBoxId == boxId;
			}))
	{
		m_TimelinePanel.selectedStageIds.clear();
		m_TimelinePanel.selectedOccurrenceIds.clear();
		m_SelectedWorldAnimationId = boxId;
		return false;
	}

	// 일반 박스: Animation이면 소유 Stage를 같이 넘긴다. 여러 박스 선택 중의 멤버를 누르면 기존 선택을 유지한다.
	string stageId;
	const KOUKU_SAYDON_COMPOSITION_STAGE* stage = nullptr;

	if (Find_Occurrence(*pattern, boxId, &stage) && nullptr != stage)
	{
		stageId = stage->strStageId;
	}

	TIMELINE_SELECTION_MOVE groupMove;
	(void)Update_TimelineBoxSelection(*pattern, stageId, boxId, edit.bAdditive, groupMove);

	return false;
}

bool CKoukuSaydonActionWorkbench::Move_SelectedBoxes(const string& patternId, int64_t deltaMs, string& status)
{
	// 마우스를 놓은 프레임에도 시작할 때 선택했던 stage·occurrence와 문서 세대로 한 번만 검증한다.
	return Move_TimelineSelection(
		patternId,
		m_TimelinePanel.groupDragStageIds,
		m_TimelinePanel.groupDragOccurrenceIds,
		deltaMs,
		m_TimelinePanel.groupDragGeneration,
		status);
}

bool CKoukuSaydonActionWorkbench::Delete_SelectedBoxes(const string& patternId, string& status)
{
	return Delete_TimelineSelection(
		patternId,
		m_TimelinePanel.selectedStageIds,
		m_TimelinePanel.selectedOccurrenceIds,
		status);
}

bool CKoukuSaydonActionWorkbench::Update_Timeline_BoxWindow(
	const string& patternId, const TIMED_BOX_EDITS& edits, string& status)
{
	// 판단 1. true는 이번 프레임에서 한 편집 요청을 소비했다는 뜻이다. 검증 실패 때도 하위 요청을
	// 이어서 적용하지 않는다. 각 setter가 기존 문서와 Undo를 보존하고 원인을 status에 남긴다.
	for (size_t i = 0; i < edits.size(); ++i)
	{
		const auto& edit = edits[i];

		// 판단 1-1. 빈 배치 ID로는 대상을 지정할 수 없다. 이 항목은 건너뛴다.
		if (edit.occurrenceId.empty())
		{
			continue;
		}

		switch (static_cast<TIMED_BOX_KIND>(i))
		{
		case TIMED_BOX_KIND::PATTERN:
			Set_PatternBoxWindow(patternId, edit.occurrenceId, edit.startMs, edit.durationMs, edit.repeat, status);
			break;
		case TIMED_BOX_KIND::LOGIC:
			Set_LogicBoxWindow(patternId, edit.occurrenceId, edit.startMs, edit.durationMs, status);
			break;
		case TIMED_BOX_KIND::SUMMON:
			Set_SummonBoxWindow(patternId, edit.occurrenceId, edit.startMs, edit.durationMs, status);
			break;
		case TIMED_BOX_KIND::WORLD:
		case TIMED_BOX_KIND::SCENE_PROFILE:
		{
			const auto* pattern = Find_Pattern(m_DraftEditor.Read(), patternId);

			if (!pattern)
			{
				status = m_strStatus = "The pattern changed before the timing edit.";
				return true;
			}

			if (static_cast<TIMED_BOX_KIND>(i) == TIMED_BOX_KIND::WORLD)
			{
				const auto* box = Find_WorldBox(*pattern, edit.occurrenceId);

				Set_WorldBoxWindow(
					patternId,
					edit.occurrenceId,
					edit.startMs,
					edit.durationMs,
					box ? box->fPlaybackSpeed : 1.f,
					status);
			}
			else
			{
				const auto* box = Find_SceneProfileBox(*pattern, edit.occurrenceId);

				Set_SceneProfileBoxWindow(
					patternId,
					edit.occurrenceId,
					edit.startMs,
					edit.durationMs,
					box ? box->iBlendMs : 500u,
					status);
			}

			break;
		}
		case TIMED_BOX_KIND::COUNT:
			break;
		}

		return true;
	}

	return false;
}

NS_END
