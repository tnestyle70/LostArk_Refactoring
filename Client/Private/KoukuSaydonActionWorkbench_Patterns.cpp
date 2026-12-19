// 패턴·폴더·묶음의 구조 편집과 리소스 트리를 담당한다. 참조 제거와 부모 시간 변경도 같은 문서 후보에서 검증한다.
#include "imgui.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonActionWorkbench.h"
#include "CompositionTimeline.h"
#include "KoukuSaydonActionWorkbench_Internal.h"
#include "KoukuSaydonActionWorkbench_CameraLookup.h"

// 이 도메인에서 직접 사용하는 런타임/저작 자료의 선언이다.
#include "GameInstance.h"
#include "Profiler.h"

// 후보 값 복사, stable ID 조회, 시간/좌표 계산에 필요한 표준 타입이다.

#include <cctype>
#include "KoukuWorkbenchTimelineOperations.h"

using namespace Client::KoukuWorkbenchPatterns;

using namespace Client::KoukuWorkbenchDetail;

NS_BEGIN(Client::KoukuWorkbenchPatterns)
// 빙고 흐름의 패턴에서 BINGO_BOARD 로직 occurrence를 찾는다. 활성 박스를 우선하고 없으면 첫 비활성 후보를 패턴과 함께 반환한다.
pair<const KOUKU_SAYDON_COMPOSITION_PATTERN*, const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE*> Find_BingoBoard(
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document)
{
	const auto* flow = Find_BingoFlow(document);
	pair<const KOUKU_SAYDON_COMPOSITION_PATTERN*, const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE*> disabled{};

	if (flow)
	{
		for (const auto& entry : flow->Entries)
		{
			if (entry.strKind != "PATTERN")
			{
				continue;
			}

			const auto* pattern = Find_Pattern(document, entry.strTargetId);

			// 판단 1. pattern의 멤버 LogicOccurrences에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (!pattern)
			{
				continue;
			}

			for (const auto& box : pattern->LogicOccurrences)
			{
				if (const auto* logic = Find_Logic(document, box.strLogicId);
					logic && logic->strLogicType == "DURATION" && logic->strJudgementKind == "BINGO_BOARD")
				{
					if (box.bEnabled)
					{
						return {pattern, &box};
					}

					if (!disabled.first)
					{
						disabled = {pattern, &box};
					}
				}
			}
		}
	}

	return disabled;
}

// 마지막 Logic 박스 끝을 구한다. Pattern lifetime은 이 시각보다 줄일 수 없다.
uint32_t Pattern_LogicEndMs(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	uint64_t end = 0u;

	for (const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& box : pattern.LogicOccurrences)
	{
		end = (std::max)(end, static_cast<uint64_t>(box.iStartMs) + box.iDurationMs);
	}

	return static_cast<uint32_t>((std::min)(end, static_cast<uint64_t>(MAX_EDITOR_TIME_MS)));
}

// 패턴에 배치된 소환 항목들의 종료 시각을 밀리초로 산정한다.
uint32_t Pattern_SummonEndMs(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	uint64_t end = 0u;

	for (const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE& box : pattern.SummonOccurrences)
	{
		end = (std::max)(end, static_cast<uint64_t>(box.iStartMs) + box.iDurationMs);
	}

	return static_cast<uint32_t>((std::min)(end, static_cast<uint64_t>(MAX_EDITOR_TIME_MS)));
}

/* World 박스는 시작점만 Pattern 안에 있으면 되지만 Scene Profile 박스는
	   전체 시간 구간이 Pattern 안에 있어야 한다. */
uint32_t Pattern_LaneEndMs(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	uint64_t end = 0u;

	// 판단 1. 패턴의 월드·장면·연출 트랙은 서로 겹칠 수 있다. 각 박스 시작 ms와 길이의 합 중 최댓값이 전체 트랙이
	// 끝나는 시각이다.
	for (const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& box : pattern.WorldOccurrences)
	{
		end = (std::max)(end, static_cast<uint64_t>(box.iStartMs) + 1u);
	}

	for (const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE& box : pattern.SceneProfileOccurrences)
	{
		end = (std::max)(end, static_cast<uint64_t>(box.iStartMs) + box.iDurationMs);
	}

	for (const auto& box : pattern.PresentationOccurrences)
	{
		end = (std::max)(end, static_cast<uint64_t>(box.iStartMs) + box.iDurationMs);
	}

	return static_cast<uint32_t>((std::min)(end, static_cast<uint64_t>(MAX_EDITOR_TIME_MS)));
}

// 자식이 없는 Parent의 첫 Append는 prefix Stage와 공통 행을 보존하며 순차 실행을 시작한다.
// 이미 자식이 있는 자유 배치와 반복 Parent는 명시적 전환 없이 모드를 바꾸지 않는다.
bool Is_ParentForFirstSequentialAppend(const KOUKU_SAYDON_COMPOSITION_PATTERN& parent)
{
	return parent.PatternOccurrences.empty() && parent.strLoopStartPatternOccurrenceId.empty();
}

// Resources의 예약 표시와 실제 Append가 같은 계산을 사용한다. 순차 자식은 prefix와 기존 자식 뒤에서 전체 수명을 소비한다.
bool Resolve_SequentialAppendWindow(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& parent,
	const KOUKU_SAYDON_COMPOSITION_PATTERN& child,
	const uint32_t cursorMs,
	uint32_t& startMs,
	uint32_t& durationMs,
	string& status)
{
	uint64_t next = 0u;

	// 판단 1. 순차 패턴은 부모 단계와 기존 자식이 끝나기 전에 새 자식을 시작할 수 없다. 커서와 기존 끝 중 늦은 곳을
	// 택하고 전체 구간이 편집 상한에 들어가는지 확인한다.
	for (const auto& stage : parent.Stages)
	{
		next += stage.iDurationMs;
	}

	for (const auto& box : parent.PatternOccurrences)
	{
		next = (std::max)(next, uint64_t(box.iStartMs) + box.iDurationMs);
	}

	const auto start = (std::max)(next, uint64_t(cursorMs));
	const auto duration = Pattern_DurationMs(child);

	if (!duration || start + duration > MAX_EDITOR_TIME_MS)
	{
		status = "Sequential Append needs the complete source within 600000 ms.";
		return false;
	}

	startMs = static_cast<uint32_t>(start);
	durationMs = duration;

	return true;
}

// 명시적 모드 전환만 원본 자식의 전체 길이를 복원하고 겹치는 빈 Stage 꼬리를 제거한다.
// 시작 시각과 공통 lane은 유지한다. 반복, 의미 있는 Stage, 새 길이 충돌은 후보 전체를 거절한다.
bool Stage_SequentialParent(
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, KOUKU_SAYDON_COMPOSITION_PATTERN& parent, string& status)
{
	const auto reject = [&](const string& reason)
	{
		status = "Sequential Parent conversion rejected; draft preserved: " + reason;
		return false;
	};

	if (!parent.strLoopStartPatternOccurrenceId.empty() || parent.PatternOccurrences.empty())
	{
		return reject("choose a non-looping Parent with at least one child.");
	}

	auto staged = parent;
	auto ordered = staged.PatternOccurrences;
	std::sort(
		ordered.begin(),
		ordered.end(),
		[](const auto& left, const auto& right)
		{
			return left.iStartMs < right.iStartMs;
		});
	uint64_t end = 0u;

	for (const auto& box : ordered)
	{
		const auto* child = Find_Pattern(document, box.strPatternId);

		if (!child || !child->strLoadError.empty() || box.bRepeat)
		{
			return reject("each child must be available and non-repeating.");
		}

		const auto duration = Pattern_DurationMs(*child);

		if (!duration || box.iStartMs < end || uint64_t(box.iStartMs) + duration > MAX_EDITOR_TIME_MS)
		{
			return reject("complete child windows overlap or exceed 600000 ms; move the existing starts first.");
		}

		auto found = std::find_if(
			staged.PatternOccurrences.begin(),
			staged.PatternOccurrences.end(),
			[&](const auto& row)
			{
				return row.strOccurrenceId == box.strOccurrenceId;
			});

		found->iDurationMs = duration;
		end = uint64_t(box.iStartMs) + duration;
	}

	const auto prefixEnd = ordered.front().iStartMs;
	vector<KOUKU_SAYDON_COMPOSITION_STAGE> prefix;
	uint64_t origin = 0u;

	// 판단 1. prefix에 넣을 값은 staged.Stages의 각 항목에서 가져온다.
	for (const auto& stage : staged.Stages)
	{
		const auto stageEnd = origin + stage.iDurationMs;

		if (stageEnd <= prefixEnd)
		{
			prefix.push_back(stage);
		}
		else
		{
			if (!stage.AnimationOccurrences.empty() || stage.bRetargetOnEnter || stage.RetargetTarget ||
				stage.strStageKind != "ACTIVE")
			{
				return reject("an Animation or semantic Stage overlaps the children; preserve it in the prefix first.");
			}

			if (origin < prefixEnd)
			{
				auto clipped = stage;
				clipped.iDurationMs = static_cast<uint32_t>(prefixEnd - origin);
				prefix.push_back(std::move(clipped));
			}
		}

		origin = stageEnd;
	}

	const auto commonEnd =
		(std::max)({Pattern_LogicEndMs(staged), Pattern_SummonEndMs(staged), Pattern_LaneEndMs(staged)});

	if (commonEnd > end)
	{
		return reject("common rows extend beyond the final complete child; their authored clocks were preserved.");
	}

	staged.Stages = std::move(prefix);
	staged.bPlayChildrenSequentially = true;
	staged.iDurationMs = static_cast<uint32_t>(end);
	parent = std::move(staged);

	return true;
}

// 후보 문서 안의 폴더·부모 타임라인 관계를 구성한 뒤 후속 편집에 넘긴다.
bool Stage_ParentTimeline(
	KOUKU_SAYDON_COMPOSITION_DOCUMENT& candidate,
	const string_view folderId,
	const string_view actorProfileId,
	string& patternId,
	string& status)
{
	auto folder = std::find_if(
		candidate.Folders.begin(),
		candidate.Folders.end(),
		[&](const auto& row)
		{
			return row.strFolderId == folderId;
		});

	if (folder == candidate.Folders.end() || !folder->strLoadError.empty())
	{
		status = "Select a valid Parent.";
		return false;
	}

	// 판단 1. 폴더에 부모 타임라인이 이미 있으면 같은 대상을 재사용한다. 없는 폴더에만 새 패턴 ID를 발급해 자식들의
	// 소유 타임라인이 중복되지 않게 한다.
	if (!folder->strTimelinePatternId.empty())
	{
		patternId = folder->strTimelinePatternId;
		return true;
	}

	if (candidate.iNextPatternOrdinal >= 1000000u)
	{
		status = "Parent timeline Pattern IDs are exhausted.";
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_PATTERN timeline;
	timeline.strPatternId = "KOUKUSAYDON_G1_PATTERN_" + std::to_string(candidate.iNextPatternOrdinal++);
	timeline.strActorProfileId = actorProfileId;
	timeline.strGateId = folder->strGateId;
	timeline.strTargetBossPlacementId =
		CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(timeline.strGateId, actorProfileId);

	if (timeline.strTargetBossPlacementId.empty())
	{
		status = "Choose a model supported by this Parent's Gate.";
		return false;
	}

	timeline.strFolderId = folder->strFolderId;
	timeline.strDisplayName = folder->strDisplayName;
	timeline.strCategory = "MECHANIC";
	timeline.strAuthoringStatus = "DRAFT";
	timeline.iDurationMs = 15000u;
	patternId = timeline.strPatternId;
	folder->strTimelinePatternId = patternId;
	candidate.Patterns.push_back(std::move(timeline));

	return true;
}
NS_END

NS_BEGIN(Client)

bool CKoukuSaydonActionWorkbench::Open_BossTimeline(const BOSS_TIMELINE_SELECTION& selection, string& status)
{
	// 판단 1. 최초 열기만 canonical을 읽는다. 다른 창에서 보유한 미저장 draft는 그대로 조회한다.
	if (!m_bLoadAttempted)
	{
		m_bLoadAttempted = true;

		if (!Reload(status))
		{
			return false;
		}
	}

	// 판단 2. BOSS_TIMELINE_KIND::PATTERN은 Select_PatternById, BOSS_TIMELINE_KIND::BUNDLE은
	// Select_BundleById에서 처리한다.
	switch (selection.kind)
	{
	case BOSS_TIMELINE_KIND::PATTERN:
		return Select_PatternById(selection.id, status);
	case BOSS_TIMELINE_KIND::BUNDLE:
		return Select_BundleById(selection.id, status);
	case BOSS_TIMELINE_KIND::BINGO_PARENT:
		return Select_BingoParent(status);
	case BOSS_TIMELINE_KIND::FOLDER:
		if (const auto* folder = Find_Folder(m_DraftEditor.Read(), selection.id))
		{
			if (!folder->strTimelinePatternId.empty())
			{
				return Select_PatternById(folder->strTimelinePatternId, status);
			}

			Select_Hierarchy(KOUKU_PATTERN_SELECTION::FOLDER, selection.id);
			status = m_strStatus;
			return true;
		}
		break;
	}

	status = "The selected Parent is not in the current composition.";

	return false;
}

// 현재 작업 공간과 초안에 맞는 빙고 부모 타임라인을 찾아 선택을 전환한다.
bool_t CKoukuSaydonActionWorkbench::Select_BingoParent(string& outStatus)
{
	if (m_bSequenceWorkspace || !Has_Composition() || !Find_BingoFlow(m_DraftEditor.Read()))
	{
		outStatus = m_strStatus = "Load the saved Bingo Pattern Flow before opening its Parent.";
		return false;
	}

	Select_Hierarchy(KOUKU_PATTERN_SELECTION::GATE, "BINGO");
	m_ePatternSelection = KOUKU_PATTERN_SELECTION::BINGO_PARENT;
	m_bBingoParentReturn = false;
	Select_BingoParentBox(0);
	outStatus = m_strStatus = "Bingo Parent: common board, special interruption and repeating Pattern Flow.";

	return true;
}

bool_t CKoukuSaydonActionWorkbench::Set_BingoFlow(
	const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow, string& outStatus)
{
	const auto* original = Find_BingoFlow(m_DraftEditor.Read());

	// 판단 1. Bingo 흐름 전체를 후보에 교체하여 공통 문서 검증을 통과한 경우에만 반영한다. UI 박스 선택 상태와
	// 실행 흐름 정의를 구분한다.
	if (!original || flow.strGateId != "BINGO" || flow.strFlowId != original->strFlowId)
	{
		outStatus = m_strStatus = "Bingo Parent edits must retain the saved Flow identity.";
		return false;
	}

	auto candidate = m_DraftEditor.Read();

	for (auto& row : candidate.PatternFlows)
	{
		if (row.strFlowId == flow.strFlowId)
		{
			row = flow;
		}
	}

	return Commit_Candidate(
		std::move(candidate),
		"Updated Bingo Parent. Play Pattern tests this draft; Save preserves it and Publish All Patterns updates the saved runtime separately.",
		outStatus);
}

// 대표 호출 위치 · CKoukuSaydonActionWorkbench::Render_BingoParentTimeline (entryId에 entry.strEntryId 전달)
// 빙고 부모 타임라인에서 편집할 박스의 식별자를 선택 상태에 저장한다.
void CKoukuSaydonActionWorkbench::Select_BingoParentBox(const int kind, const string& entryId)
{
	m_iBingoParentBox = kind;
	m_strBingoParentEntryId = entryId;
	Clear_TimelineSelection();
	m_strSelectedPatternId.clear();
	m_SelectedBoxes = {};
	m_strSelectedStageId.clear();

	// 판단 1. 빙고 부모의 항목을 고르면 이전 자식 패턴·단계 선택을 해제한다. 흐름의 대기 시간은 선택한 항목 ID로
	// 찾아 다른 항목의 값을 표시하지 않는다.
	if (kind == 0)
	{
		const auto [pattern, box] = Find_BingoBoard(m_DraftEditor.Read());

		if (pattern && box)
		{
			m_strSelectedPatternId = pattern->strPatternId;
			m_SelectedBoxes[BOX_DETAIL_TRACK::LOGIC] = box->strOccurrenceId;
		}
	}

	if (const auto* flow = Find_BingoFlow(m_DraftEditor.Read()))
	{
		for (const auto& entry : flow->Entries)
		{
			if (entry.strEntryId == entryId)
			{
				m_iBingoEntryWaitMs = static_cast<int>(entry.iWaitAfterMs);
			}
		}
	}

	Synchronize_EditorFields();
}

// 보드·개시·반복·특수 Parent에 같은 박스 hit 영역을 제공한다. stable ID 안에서 클릭만 돌려주며
// 선택과 문서 교체는 Render_BingoParentTimeline이 현재 Parent 종류에 맞게 적용한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_BingoParentTimeline
bool CKoukuSaydonActionWorkbench::Render_BingoParentCard(
	const char* id, const string& label, const bool selected, const uint32_t color, const float height)
{
	ImGui::PushID(id);

	const auto origin = ImGui::GetCursorScreenPos();
	const float width = (std::max)(80.f, ImGui::GetContentRegionAvail().x);
	const auto rect = CompositionTimeline::BOX_RECT::From_Size(origin, {width, height});
	const bool clicked = CompositionTimeline::Register_Box("box", origin, {width, height});
	CompositionTimeline::Render_Box(
		ImGui::GetWindowDrawList(),
		rect,
		color,
		selected,
		label.c_str(),
		false,
		false,
		CompositionTimeline::BOX_DISPLAY::FLOW_ENTRY);
	ImGui::PopID();

	return clicked;
}

void CKoukuSaydonActionWorkbench::Render_BingoParentTimeline()
{
	const auto* source = Find_BingoFlow(m_DraftEditor.Read());

	if (!source)
	{
		ImGui::TextDisabled("The saved Bingo Flow is unavailable.");
		return;
	}

	const auto flow = *source; // UI 명령이 draft를 교체할 수 있으므로 이후에는 이 프레임의 행 포인터를 쓰지 않는다.
	ImGui::SeparatorText("Bingo Complete [Parent]");
	ImGui::TextWrapped("%s", flow.strDisplayName.c_str());
	ImGui::BeginDisabled(!Is_Dirty() || Is_PublishRunning());

	// 판단 1. ‘Save’에 선택 입력이 들어온 프레임에만 Save을 호출한다.
	if (ImGui::Button("Save##BingoParent"))
	{
		string status;
		(void)Save(status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(
		Is_Dirty() || Is_PublishRunning() || (!m_Workbench.m_pAuthoring && !m_PreviewPanel.completeSequenceAdmission));

	if (ImGui::Button("Play Bingo Parent"))
	{
		string status;

		if (m_Workbench.m_pAuthoring)
		{
			(void)m_Workbench.m_pAuthoring->Start_SequenceGate("BINGO", status);
		}
		else if (m_PreviewPanel.completeSequenceAdmission)
		{
			(void)m_PreviewPanel.completeSequenceAdmission("BINGO", status);
		}

		m_strStatus = status;
	}

	ImGui::EndDisabled();
	ImGui::TextWrapped(
		"Common Logic runs alongside normal Patterns. Every third head mark interrupts the current Pattern with the special Parent; afterwards that Pattern restarts. Select a box to edit its details.");
	ImGui::TextDisabled(
		"Pattern lengths below describe one pass. The Server advances after actual completion and follow-ups.");

	if (!m_strStatus.empty())
	{
		ImGui::TextWrapped("%s", m_strStatus.c_str());
	}

	if (ImGui::BeginChild("BingoParentFlow", ImVec2(0, 0), ImGuiChildFlags_Borders))
	{
		ImGui::SeparatorText("Common Logic / concurrent with all Patterns");

		const auto [boardPattern, boardBox] = Find_BingoBoard(m_DraftEditor.Read());
		const auto* board = boardBox ? Find_Logic(m_DraftEditor.Read(), boardBox->strLogicId) : nullptr;
		string boardLabel = board ? board->strDisplayName : "BINGO_BOARD is not connected to this Flow";

		if (board)
		{
			boardLabel += "\n" + board->Bingo.strBingoActiveMode + " | start " + std::to_string(boardBox->iStartMs) +
						  (board->Bingo.strBingoActiveMode == "WINDOW"
							   ? " ms | lifetime " + std::to_string(boardBox->iDurationMs) + " ms"
							   : " ms | until encounter ends") +
						  " | first bomb " + std::to_string(board->Bingo.iBingoFirstBombDelayMs) + " ms | interval " +
						  std::to_string(board->Bingo.iBingoBombIntervalMs) + " ms" +
						  (boardBox->bEnabled ? "" : " | DISABLED");
		}

		if (Render_BingoParentCard("board", boardLabel, m_iBingoParentBox == 0, IM_COL32(47, 95, 75, 255), 82))
		{
			Select_BingoParentBox(0);
		}

		// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
		if (board && ImGui::BeginTable("BombLifecycle", 4, ImGuiTableFlags_SizingStretchSame))
		{
			const array<pair<const char*, uint32_t>, 4> phases = {
				{{"First delay", board->Bingo.iBingoFirstBombDelayMs},
				 {"Head mark", board->Bingo.iBingoBombMarkMs},
				 {"Drop delay", board->Bingo.iBingoBombDropDelayMs},
				 {"Planted fuse", board->Bingo.iBingoBombFuseMs}}};

			for (const auto& [name, duration] : phases)
			{
				ImGui::TableNextColumn();

				if (Render_BingoParentCard(
						name,
						string(name) + "\n" + std::to_string(duration) + " ms",
						false,
						IM_COL32(38, 69, 60, 255),
						60))
				{
					Select_BingoParentBox(0);
				}
			}

			ImGui::EndTable();
			ImGui::TextDisabled(
				"Each mark repeats at the authored interval. Fuse completion flips the centre cell and its four neighbours.");
		}

		ImGui::SeparatorText("Special Patterns / every third head mark");

		const auto* special = Find_Pattern(m_DraftEditor.Read(), flow.strBingoSpecialPatternId);

		if (Render_BingoParentCard(
				"special",
				special
					? special->strDisplayName + "\n[Special Parent] Select to change its target or open child Logic."
					: "Select the special Parent in Box Detail",
				m_iBingoParentBox == 1,
				IM_COL32(110, 65, 48, 255),
				72))
		{
			Select_BingoParentBox(1);
		}

		if (special)
		{
			for (const auto& child : special->PatternOccurrences)
			{
				const auto* pattern = Find_Pattern(m_DraftEditor.Read(), child.strPatternId);
				ImGui::PushID(child.strOccurrenceId.c_str());

				const auto label = std::to_string(child.iStartMs) + " - " +
								   std::to_string(child.iStartMs + child.iDurationMs) + " ms | " +
								   (pattern ? pattern->strDisplayName : child.strPatternId);

				if (ImGui::Selectable(label.c_str()))
				{
					string status;

					if (Select_PatternById(child.strPatternId, status))
					{
						m_bBingoParentReturn = true;
					}

					ImGui::PopID();
					ImGui::EndChild();
					return;
				}

				ImGui::PopID();
			}
		}

		const auto loop = std::find_if(
			flow.Entries.begin(),
			flow.Entries.end(),
			[&](const auto& entry)
			{
				return entry.strEntryId == flow.strLoopStartEntryId;
			});
		const size_t loopIndex = static_cast<size_t>(loop - flow.Entries.begin());
		const auto drawSection = [&](const char* title, const size_t first, const size_t last)
		{
			ImGui::SeparatorText(title);

			const int columns = std::clamp(static_cast<int>(ImGui::GetContentRegionAvail().x / 260.f), 1, 4);

			if (!ImGui::BeginTable(title, columns, ImGuiTableFlags_SizingStretchSame))
			{
				return;
			}

			for (size_t i = first; i < last; ++i)
			{
				const auto& entry = flow.Entries[i];
				const auto* pattern =
					entry.strKind == "PATTERN" ? Find_Pattern(m_DraftEditor.Read(), entry.strTargetId) : nullptr;

				// 공통 controller는 이미 위쪽에 전용 lane으로 표시했다.
				if (pattern && Is_BingoBoardControl(m_DraftEditor.Read(), *pattern))
				{
					continue;
				}

				const auto foundBundle = std::find_if(
					m_DraftEditor.Read().Bundles.begin(),
					m_DraftEditor.Read().Bundles.end(),
					[&](const auto& row)
					{
						return entry.strKind == "BUNDLE" && row.strBundleId == entry.strTargetId;
					});
				const auto* bundle = foundBundle == m_DraftEditor.Read().Bundles.end() ? nullptr : &*foundBundle;
				ImGui::TableNextColumn();

				const string name = pattern  ? pattern->strDisplayName
									: bundle ? bundle->strDisplayName
											 : entry.strTargetId;
				string label = std::to_string(i + 1) + ". " + name + "\n";

				if (pattern)
				{
					label += std::to_string(Pattern_DurationMs(*pattern)) + " ms + ";
				}

				label += "wait " + std::to_string(entry.iWaitAfterMs) + " ms";

				if (entry.strEntryId == flow.strLoopStartEntryId)
				{
					label += "\nLOOP START";
				}

				if (Render_BingoParentCard(
						entry.strEntryId.c_str(),
						label,
						m_iBingoParentBox == 2 && m_strBingoParentEntryId == entry.strEntryId,
						i >= loopIndex ? IM_COL32(42, 78, 109, 255) : IM_COL32(60, 64, 80, 255),
						104))
				{
					Select_BingoParentBox(2, entry.strEntryId);
				}
			}

			ImGui::EndTable();
		};

		drawSection("Opening Patterns / once", 0, loopIndex);
		drawSection("Repeating Patterns / return to LOOP START", loopIndex, flow.Entries.size());

		if (ImGui::Button("Append Pattern to Flow"))
		{
			ImGui::OpenPopup("BingoFlowAppend");
		}

		if (ImGui::BeginPopup("BingoFlowAppend"))
		{
			// 판단 3. edited.Entries에 넣을 값은 m_DraftEditor.Read().Patterns의 각 항목에서 가져온다.
			for (const auto& pattern : m_DraftEditor.Read().Patterns)
			{
				if (!pattern.strLoadError.empty() || pattern.strPatternId == flow.strBingoSpecialPatternId ||
					pattern.strGateId != "BINGO")
				{
					continue;
				}

				if (ImGui::Selectable((pattern.strDisplayName + "##" + pattern.strPatternId).c_str()))
				{
					auto edited = flow;
					KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY entry;
					unsigned ordinal = 1;

					do
					{
						entry.strEntryId = flow.strFlowId + ".entry." + std::to_string(ordinal++);
					} while (std::any_of(
						edited.Entries.begin(),
						edited.Entries.end(),
						[&](const auto& row)
						{
							return row.strEntryId == entry.strEntryId;
						}));

					entry.strKind = "PATTERN";
					entry.strTargetId = pattern.strPatternId;
					edited.Entries.push_back(entry);
					string status;

					if (Set_BingoFlow(edited, status))
					{
						Select_BingoParentBox(2, entry.strEntryId);
					}

					ImGui::EndPopup();
					ImGui::EndChild();
					return;
				}
			}

			ImGui::EndPopup();
		}
	}

	ImGui::EndChild();
}

// 선택한 빙고 부모의 타임라인과 개별 박스 편집 항목을 그린다.
void CKoukuSaydonActionWorkbench::Render_BingoParentDetails()
{
	const auto* source = Find_BingoFlow(m_DraftEditor.Read());

	if (!source)
	{
		ImGui::TextDisabled("Bingo Parent is unavailable.");
		return;
	}

	const auto flow = *source;
	ImGui::SeparatorText("Bingo Parent / Box Detail");

	if (m_iBingoParentBox == 0)
	{
		const auto [pattern, box] = Find_BingoBoard(m_DraftEditor.Read());

		if (!pattern || !box)
		{
			ImGui::TextWrapped("Append a Pattern containing BINGO_BOARD to this Flow to connect its common Logic.");
			return;
		}

		if (m_strSelectedPatternId != pattern->strPatternId ||
			m_SelectedBoxes[BOX_DETAIL_TRACK::LOGIC] != box->strOccurrenceId)
		{
			Select_BingoParentBox(0);
		}

		ImGui::TextWrapped(
			"The common board shares the whole battle. Its Logic window does not delay the normal attack sequence. ENCOUNTER ignores Lifetime; WINDOW uses Start and Lifetime to stop new spawns.");

		if (ImGui::Button("Open Board Pattern Timeline"))
		{
			const auto patternId = pattern->strPatternId, boxId = box->strOccurrenceId;
			string status;

			if (Select_PatternById(patternId, status))
			{
				m_bBingoParentReturn = true;
				m_SelectedBoxes[BOX_DETAIL_TRACK::LOGIC] = boxId;
				Synchronize_EditorFields();
			}

			return;
		}

		Render_LogicBoxDetails(*pattern);
		return;
	}

	if (m_iBingoParentBox == 1)
	{
		const auto* pattern = Find_Pattern(m_DraftEditor.Read(), flow.strBingoSpecialPatternId);
		ImGui::TextWrapped(
			"The third bomb head mark interrupts the normal row. The special Parent owns teleport, Medusa, black hole and its child Logic.");
		string replacement;

		// 판단 1. ‘Special Parent’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
		if (ImGui::BeginCombo("Special Parent", pattern ? pattern->strDisplayName.c_str() : "Select Parent"))
		{
			for (const auto& item : m_DraftEditor.Read().Patterns)
			{
				string error;

				if (!CKoukuSaydonCompositionDocument::Validate_BingoSpecialPatternTarget(
						m_DraftEditor.Read(),
						item.strPatternId,
						error))
				{
					continue;
				}

				if (ImGui::Selectable(
						(item.strDisplayName + "##" + item.strPatternId).c_str(),
						item.strPatternId == flow.strBingoSpecialPatternId))
				{
					replacement = item.strPatternId;
				}
			}

			ImGui::EndCombo();
		}

		if (!replacement.empty())
		{
			auto edited = flow;
			edited.strBingoSpecialPatternId = replacement;
			string status;
			(void)Set_BingoFlow(edited, status);
			return;
		}

		if (pattern && ImGui::Button("Open Special Parent Timeline"))
		{
			string status;

			if (Select_PatternById(pattern->strPatternId, status))
			{
				m_bBingoParentReturn = true;
			}
		}

		return;
	}

	const auto selected = std::find_if(
		flow.Entries.begin(),
		flow.Entries.end(),
		[&](const auto& entry)
		{
			return entry.strEntryId == m_strBingoParentEntryId;
		});

	if (selected == flow.Entries.end())
	{
		ImGui::TextDisabled("Select a Pattern box in the Parent.");
		return;
	}

	const auto index = static_cast<size_t>(selected - flow.Entries.begin());
	const auto* pattern =
		selected->strKind == "PATTERN" ? Find_Pattern(m_DraftEditor.Read(), selected->strTargetId) : nullptr;

	ImGui::TextWrapped("%s", pattern ? pattern->strDisplayName.c_str() : selected->strTargetId.c_str());
	ImGui::TextDisabled("%s", selected->strEntryId.c_str());

	if (ImGui::Button("Open Pattern / Bundle Timeline"))
	{
		string status;
		const bool opened = pattern ? Select_PatternById(selected->strTargetId, status)
									: Select_BundleById(selected->strTargetId, status);

		if (opened)
		{
			m_bBingoParentReturn = true;
		}

		return;
	}

	ImGui::InputInt("Wait after completion (ms)", &m_iBingoEntryWaitMs, 100, 1000);
	m_iBingoEntryWaitMs = std::clamp(m_iBingoEntryWaitMs, 0, 600000);

	if (ImGui::Button("Apply Wait"))
	{
		auto edited = flow;
		edited.Entries[index].iWaitAfterMs = static_cast<unsigned>(m_iBingoEntryWaitMs);
		string status;
		(void)Set_BingoFlow(edited, status);
		return;
	}

	ImGui::BeginDisabled(index == 0);

	if (ImGui::Button("< Earlier##BingoFlow"))
	{
		auto edited = flow;
		std::swap(edited.Entries[index], edited.Entries[index - 1]);
		string status;
		(void)Set_BingoFlow(edited, status);
		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(index + 1 == flow.Entries.size());

	if (ImGui::Button("Later >##BingoFlow"))
	{
		auto edited = flow;
		std::swap(edited.Entries[index], edited.Entries[index + 1]);
		string status;
		(void)Set_BingoFlow(edited, status);
		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();

	if (ImGui::Button("Set Loop Start Here"))
	{
		auto edited = flow;
		edited.strLoopStartEntryId = selected->strEntryId;
		string status;
		(void)Set_BingoFlow(edited, status);
		return;
	}

	ImGui::TextWrapped(
		"Rows before Loop Start play once. The remaining rows repeat. A special interruption restarts the interrupted row afterwards.");

	const bool referenced =
		selected->strEntryId == flow.strLoopStartEntryId ||
		std::any_of(
			flow.EntryGroups.begin(),
			flow.EntryGroups.end(),
			[&](const auto& group)
			{
				return group.strStartEntryId == selected->strEntryId || group.strEndEntryId == selected->strEntryId;
			});

	ImGui::BeginDisabled(flow.Entries.size() <= 1 || referenced);

	if (ImGui::Button("Remove from Flow"))
	{
		auto edited = flow;
		edited.Entries.erase(edited.Entries.begin() + index);
		string status;

		if (Set_BingoFlow(edited, status))
		{
			Select_BingoParentBox(0);
		}

		ImGui::EndDisabled();
		return;
	}

	ImGui::EndDisabled();

	if (referenced)
	{
		ImGui::TextDisabled("Move the Loop Start or group boundary before removing this row.");
	}
}

// 호출 위치 · CKoukuSaydonActionWorkbench::Create_Pattern
// 새 패턴을 넣을 대상으로 사용할 폴더·카테고리 선택을 지정한다.
bool_t CKoukuSaydonActionWorkbench::Set_PatternCreationDestination(
	const string_view folderId, const string_view bundleId, string& outStatus)
{
	if (!Has_Composition())
	{
		outStatus = m_strStatus = "Load the Composition before choosing a Pattern destination.";
		return false;
	}

	// 판단 1. 새 패턴을 넣을 폴더와 묶음은 현재 관문에 속해야 한다. 선택 경로를 확인한 뒤 대상 ID를 저장해 다른
	// 관문으로 잘못 추가되는 것을 막는다.
	if (!folderId.empty())
	{
		const auto folder = std::find_if(
			m_DraftEditor.Read().Folders.begin(),
			m_DraftEditor.Read().Folders.end(),
			[&](const auto& row)
			{
				return row.strFolderId == folderId;
			});

		if (folder == m_DraftEditor.Read().Folders.end() || folder->strGateId != m_strSelectedGateId ||
			!folder->strLoadError.empty())
		{
			outStatus = m_strStatus = "Choose a valid Parent from the selected Gate.";
			return false;
		}
	}

	if (!bundleId.empty())
	{
		const auto bundle = std::find_if(
			m_DraftEditor.Read().Bundles.begin(),
			m_DraftEditor.Read().Bundles.end(),
			[&](const auto& row)
			{
				return row.strBundleId == bundleId;
			});

		if (bundle == m_DraftEditor.Read().Bundles.end() || bundle->strGateId != m_strSelectedGateId ||
			bundle->strFolderId != folderId || !bundle->strLoadError.empty())
		{
			outStatus = m_strStatus = "Choose a valid Bundle under the selected Parent, or None.";
			return false;
		}
	}

	const string parent(folderId), bundle(bundleId);

	m_strCreateFolderId = parent;
	m_strCreateBundleId = bundle;
	outStatus = "Pattern creation destination selected.";

	return true;
}

// 현재 관문/actor와 생성 목적지를 확인하고 새 stable ID를 문서 후보에 부여한다. 성공한 commit 이후에만 새 Pattern을 선택한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_PatternsAndResources
bool_t CKoukuSaydonActionWorkbench::Create_Pattern(
	const string_view displayName, const string_view category, string& outPatternId, string& outStatus)
{
	if (!Has_Composition() || m_DraftEditor.Read().iNextPatternOrdinal >= 1000000u)
	{
		outStatus = "KoukuSaydon Pattern creation requires a loaded draft and available ordinal.";
		return false;
	}

	if (!Set_PatternCreationDestination(m_strCreateFolderId, m_strCreateBundleId, outStatus))
	{
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
	pattern.strFolderId = m_strCreateBundleId.empty() ? m_strCreateFolderId : string{};
	pattern.strPatternId = "KOUKUSAYDON_G1_PATTERN_" + std::to_string(candidate.iNextPatternOrdinal++);
	pattern.strDisplayName = string(displayName);
	pattern.strActorProfileId = m_strCreateActorProfileId;
	pattern.strGateId = m_strSelectedGateId;
	pattern.strTargetBossPlacementId =
		CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(pattern.strGateId, pattern.strActorProfileId);

	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (pattern.strTargetBossPlacementId.empty())
	{
		outStatus = "Select a valid target boss for this Gate.";
		return false;
	}

	pattern.strAuthoringStatus = "DRAFT";
	pattern.strCategory = string(category);
	pattern.iNextStageOrdinal = 1u;
	pattern.iNextAnimationOrdinal = 1u;

	const string patternId = pattern.strPatternId;
	candidate.Patterns.push_back(std::move(pattern));

	if (!m_strCreateBundleId.empty())
	{
		auto bundle = std::find_if(
			candidate.Bundles.begin(),
			candidate.Bundles.end(),
			[&](const auto& item)
			{
				return item.strBundleId == m_strCreateBundleId;
			});

		if (bundle == candidate.Bundles.end() || bundle->strGateId != m_strSelectedGateId)
		{
			outStatus = "The selected destination bundle is unavailable.";
			return false;
		}

		bundle->Members.push_back(
			{bundle->strBundleId + ".member." + std::to_string(bundle->iNextMemberOrdinal++), patternId, 0u});
		bundle->strAuthoringStatus = "DRAFT";
	}

	Rebuild_PlayAllPatternIds(candidate);

	if (!Commit_Candidate(std::move(candidate), "Created KoukuSaydon draft Pattern " + patternId + ".", outStatus))
	{
		return false;
	}

	Stop_Preview();
	m_bPresentationPreviewRequestPending = false;
	Clear_TimelineSelection();
	m_TimelinePanel.fitRequested = true;
	m_ePatternSelection = KOUKU_PATTERN_SELECTION::PATTERN;
	m_strSelectedFolderId = m_strCreateFolderId;
	m_strSelectedBundleId = m_strCreateBundleId;
	m_strBundleReturnId = m_strCreateBundleId;
	m_strSelectedPatternId = patternId;
	m_strSelectedStageId.clear();
	m_SelectedBoxes[BOX_DETAIL_TRACK::ANIMATION].clear();
	Normalize_Selection();
	Synchronize_EditorFields();
	outPatternId = patternId;

	return true;
}

// 호출 위치 · CKoukuSaydonActionWorkbench::Render_HierarchyDetails
bool_t CKoukuSaydonActionWorkbench::Create_ParentTimeline(const string_view folderId, string& outStatus)
{
	auto candidate = m_DraftEditor.Read();
	auto folder = std::find_if(
		candidate.Folders.begin(),
		candidate.Folders.end(),
		[&](const auto& row)
		{
			return row.strFolderId == folderId;
		});

	if (folder != candidate.Folders.end() && !folder->strTimelinePatternId.empty())
	{
		return Select_PatternById(folder->strTimelinePatternId, outStatus);
	}

	string actorProfileId = m_strCreateActorProfileId;

	for (const auto& child : candidate.Patterns)
	{
		if (child.strFolderId == folderId && child.strLoadError.empty())
		{
			actorProfileId = child.strActorProfileId;
			break;
		}
	}

	string id;

	if (!Stage_ParentTimeline(candidate, folderId, actorProfileId, id, outStatus))
	{
		m_strStatus = outStatus;
		return false;
	}

	// 판단 1. 폴더의 순차 timeline 소유 Pattern을 후보에 만든다. 기존 부모 참조와 자식 시간 검증은 공통
	// commit 경로를 사용한다.
	if (!Commit_Candidate(
			std::move(candidate),
			"Created Parent timeline. Add common rows and Append Pattern, then Save.",
			outStatus))
	{
		return false;
	}

	return Select_PatternById(id, outStatus);
}

// 부모 timeline에 자식 Pattern 참조를 새 occurrence로 배치한다. 대상/시간/중첩 관계가 유효한 후보만 반영한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_PatternResources
bool_t CKoukuSaydonActionWorkbench::Append_PatternBox(
	const string_view ownerId,
	const string_view childId,
	const uint32_t startMs,
	const uint32_t durationMs,
	string& outStatus)
{
	auto candidate = m_DraftEditor.Read();
	string parentId(ownerId);
	auto* parent = Find_Pattern(candidate, parentId);

	if (!parent)
	{
		const auto* child = Find_Pattern(candidate, childId);

		// 판단 1. child의 멤버 strActorProfileId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!child || !child->strLoadError.empty())
		{
			outStatus = m_strStatus = "Choose an available source Pattern.";
			return false;
		}

		const auto actorProfileId = child->strActorProfileId;

		if (!Stage_ParentTimeline(candidate, ownerId, actorProfileId, parentId, outStatus))
		{
			m_strStatus = outStatus;
			return false;
		}

		parent = Find_Pattern(candidate, parentId);
	}

	// 판단 2. Find_Pattern도 candidate를 사용하므로 먼저 Find_TimelineParent의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!parent || !Find_TimelineParent(candidate, parentId) || parent->iNextPatternOccurrenceOrdinal >= 1000000u)
	{
		outStatus = m_strStatus = "Append Pattern requires an editable Parent timeline.";
		return false;
	}

	uint32_t scheduledStart = startMs, scheduledDuration = durationMs;
	const bool sequential = parent->bPlayChildrenSequentially || Is_ParentForFirstSequentialAppend(*parent);

	if (sequential)
	{
		const auto* child = Find_Pattern(candidate, childId);

		if (!child || !child->strLoadError.empty())
		{
			outStatus = m_strStatus = "Choose an available source Pattern.";
			return false;
		}

		if (!Resolve_SequentialAppendWindow(*parent, *child, startMs, scheduledStart, scheduledDuration, outStatus))
		{
			m_strStatus = outStatus;
			return false;
		}

		// 첫 Append는 모드, 전체 자식 창과 부모 끝을 한 후보에서 설정한다. 원본 Pattern은 변경하지 않는다.
		parent->bPlayChildrenSequentially = true;
		parent->iDurationMs = scheduledStart + scheduledDuration;
	}

	const string id = parent->strPatternId + ".pattern." + std::to_string(parent->iNextPatternOccurrenceOrdinal++);
	parent->PatternOccurrences.push_back({id, string(childId), scheduledStart, scheduledDuration, false});
	Mark_Draft(candidate, *parent);
	KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;

	if (!CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(candidate, parentId, expanded, outStatus))
	{
		m_strStatus = outStatus;
		return false;
	}

	if (!Commit_Candidate(
			std::move(candidate),
			sequential
				? "Appended the full source sequentially. Parent end updated; source preserved. Press Save."
				: "Appended the complete Pattern. Its source remains shared; this box owns its start, window and repeat.",
			outStatus))
	{
		return false;
	}

	if (m_ePatternSelection != KOUKU_PATTERN_SELECTION::PATTERN || m_strSelectedPatternId != parentId)
	{
		(void)Select_PatternById(parentId, outStatus);
	}

	Select_TimelineBox({}, id, false);

	return true;
}

// 호출 위치 · CKoukuSaydonActionWorkbench::Render_PatternReferenceControls
// 패턴 박스의 시작·끝 시간 범위를 검증한 뒤 후보 문서에 기록한다.
bool_t CKoukuSaydonActionWorkbench::Set_PatternBoxWindow(
	const string_view ownerId,
	const string_view occurrenceId,
	const uint32_t startMs,
	const uint32_t durationMs,
	const bool_t repeat,
	string& outStatus)
{
	auto candidate = m_DraftEditor.Read();
	auto* parent = Find_Pattern(candidate, ownerId);

	// 판단 1. parent의 멤버 PatternOccurrences에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!parent)
	{
		outStatus = m_strStatus = "Pattern box owner is missing.";
		return false;
	}

	const auto found = std::find_if(
		parent->PatternOccurrences.begin(),
		parent->PatternOccurrences.end(),
		[&](const auto& row)
		{
			return row.strOccurrenceId == occurrenceId;
		});

	// 판단 2. parent->PatternOccurrences의 끝 반복자는 실제 항목을 가리키지 않는다. 찾지 못한 이유를 outStatus에 기록한다.
	if (found == parent->PatternOccurrences.end())
	{
		outStatus = m_strStatus = "Pattern box is missing.";
		return false;
	}

	if (parent->bPlayChildrenSequentially)
	{
		const auto* child = Find_Pattern(candidate, found->strPatternId);

		if (!child || repeat || durationMs != Pattern_DurationMs(*child))
		{
			outStatus = m_strStatus = "Sequential children keep their complete source lifetime and cannot repeat.";
			return false;
		}
	}

	found->iStartMs = startMs;
	found->iDurationMs = durationMs;
	found->bRepeat = repeat;

	if (parent->bPlayChildrenSequentially)
	{
		uint64_t end = 0u;

		for (const auto& box : parent->PatternOccurrences)
		{
			end = (std::max)(end, uint64_t(box.iStartMs) + box.iDurationMs);
		}

		if (end > MAX_EDITOR_TIME_MS)
		{
			outStatus = m_strStatus = "Sequential Parent exceeds 600000 ms.";
			return false;
		}

		parent->iDurationMs = static_cast<uint32_t>(end);
	}

	Mark_Draft(candidate, *parent);
	KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;

	if (!CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(candidate, ownerId, expanded, outStatus))
	{
		m_strStatus = outStatus;
		return false;
	}

	const string_view message =
		parent->bPlayChildrenSequentially
			? "Updated the sequential child start and Parent end. Full source lifetime preserved. Press Save."
			: "Updated Pattern box. Its remaining actions cancel at the window end.";

	return Commit_Candidate(std::move(candidate), message, outStatus);
}

// 부모 cycle을 펼친 snapshot에서 새 저작 Pattern을 구성한다. 실행 파생 ID를 저장용 ID로 바꾸고 원본 자식과 Logic 소유권을 분리한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_PatternReferenceControls
bool_t CKoukuSaydonActionWorkbench::Repeat_ParentCycle(
	const string_view ownerId, const uint32_t loopWindowMs, string& outCyclePatternId, string& outStatus)
{
	const string parentId(ownerId);
	const auto reject = [&](const string& reason)
	{
		outStatus = m_strStatus = "Repeat Parent Cycle rejected; draft preserved: " + reason;
		return false;
	};
	const auto* original = Find_Pattern(m_DraftEditor.Read(), parentId);

	if (!Has_Composition() || !original || !original->strLoadError.empty() ||
		!Find_TimelineParent(m_DraftEditor.Read(), parentId))
	{
		return reject("Select an editable Parent timeline.");
	}

	const auto cycleDuration = Pattern_DurationMs(*original);

	if (!cycleDuration || loopWindowMs < cycleDuration || loopWindowMs > MAX_EDITOR_TIME_MS)
	{
		return reject("Loop Window must cover one complete cycle and be at most 600000 ms.");
	}

	if (m_DraftEditor.Read().iNextPatternOrdinal >= 1000000u || original->iNextPatternOccurrenceOrdinal >= 1000000u)
	{
		return reject("Parent or Pattern stable IDs are exhausted.");
	}

	// Preview/Server Play와 같은 clipping 및 typed 참조 규칙으로 현재 cycle을 펼친다.
	// 저장된 자식 원본은 별개로 유지한다.
	auto previewSource = m_DraftEditor.Read();

	if (!Apply_PresentationPreviewPlacements(previewSource, m_StagedPresentationGeometry, {parentId}, outStatus))
	{
		return reject(outStatus);
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;

	// 판단 1. Find_Pattern도 expanded를 사용하므로 먼저 Try_ExpandPatternDocument의 결과를 확인한다. 이 경우에는
	// reject(outStatus)를 반환한다.
	if (!CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(previewSource, parentId, expanded, outStatus))
	{
		return reject(outStatus);
	}

	const auto* flattened = Find_Pattern(expanded, parentId);

	if (!flattened || flattened->BossMotion)
	{
		return reject("A repeating cycle cannot own an absolute boss movement path.");
	}

	auto candidate = m_DraftEditor.Read();
	auto cycle = *flattened;
	const string cycleId = "KOUKUSAYDON_G1_PATTERN_" + std::to_string(candidate.iNextPatternOrdinal++);
	cycle.strPatternId = cycleId;
	cycle.strDisplayName += " / Cycle";
	cycle.strAuthoringStatus = "DRAFT";
	cycle.iDurationMs = cycleDuration;
	cycle.bEnterCombatOnFinish = false;
	cycle.bResetBossToSpawn = false;
	cycle.ResetBossYawDegrees.reset();
	cycle.AnimationBlendWindows.clear();
	cycle.iNextStageOrdinal = cycle.iNextAnimationOrdinal = cycle.iNextLogicOccurrenceOrdinal = 1u;
	cycle.iNextSummonOccurrenceOrdinal = cycle.iNextWorldOccurrenceOrdinal = cycle.iNextSceneProfileOccurrenceOrdinal =
		1u;
	cycle.iNextPresentationOccurrenceOrdinal = cycle.iNextPatternOccurrenceOrdinal = 1u;

	// 실행 snapshot은 파생 ID를 사용한다. 재사용할 저작 Pattern에는
	// 정식 ID를 부여하고 occurrence별 Logic 정의를 독립시킨다.
	unordered_map<string, string> ids;

	for (auto& stage : cycle.Stages)
	{
		const auto ordinal = std::to_string(cycle.iNextStageOrdinal++);
		stage.strStageId = "STAGE_" + ordinal;
		stage.strActionId = cycleId + ".stage." + ordinal;

		for (auto& row : stage.AnimationOccurrences)
		{
			const auto old = row.strOccurrenceId;
			row.strOccurrenceId = cycleId + ".animation." + std::to_string(cycle.iNextAnimationOrdinal++);
			ids.emplace(old, row.strOccurrenceId);
		}
	}

	const auto remapLane = [&](auto& rows, uint32_t& ordinal, const char* family)
	{
		for (auto& row : rows)
		{
			const auto old = row.strOccurrenceId;
			row.strOccurrenceId = cycleId + family + std::to_string(ordinal++);
			ids.emplace(old, row.strOccurrenceId);
		}
	};

	remapLane(cycle.LogicOccurrences, cycle.iNextLogicOccurrenceOrdinal, ".logic.");
	remapLane(cycle.SummonOccurrences, cycle.iNextSummonOccurrenceOrdinal, ".summon.");
	remapLane(cycle.WorldOccurrences, cycle.iNextWorldOccurrenceOrdinal, ".world.");
	remapLane(cycle.SceneProfileOccurrences, cycle.iNextSceneProfileOccurrenceOrdinal, ".sceneprofile.");
	remapLane(cycle.PresentationOccurrences, cycle.iNextPresentationOccurrenceOrdinal, ".presentation.");

	for (auto& row : cycle.PresentationOccurrences)
	{
		if (!row.Card.strRegionId.empty())
		{
			ids.emplace(row.Card.strRegionId, row.strOccurrenceId + ".region");
		}
	}

	const auto remap = [&](string& id)
	{
		const auto found = ids.find(id);

		// 판단 2. found가 ids의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (found != ids.end())
		{
			id = found->second;
		}
	};
	unordered_set<string> usedLogic;

	for (const auto& row : cycle.LogicOccurrences)
	{
		usedLogic.insert(row.strLogicId);

		for (const auto* outcomes : {&row.OnSuccessLogicIds, &row.OnFailLogicIds, &row.OnTimeoutLogicIds})
		{
			usedLogic.insert(outcomes->begin(), outcomes->end());
		}
	}

	for (const auto& definition : expanded.Logics)
	{
		if (usedLogic.contains(definition.strLogicId))
		{
			if (candidate.iNextLogicOrdinal >= 1000000u)
			{
				return reject("Logic stable IDs are exhausted.");
			}

			ids.emplace(definition.strLogicId, "koukusaydon.g1.logic." + std::to_string(candidate.iNextLogicOrdinal++));
		}
	}

	for (const auto& id : usedLogic)
	{
		if (!ids.contains(id))
		{
			return reject("A cycle Logic definition is missing: " + id);
		}
	}

	uint32_t contactOrdinal = 1u;

	// 판단 3. candidate.Logics에 넣을 값은 expanded.Logics의 각 항목에서 가져온다.
	for (const auto& definition : expanded.Logics)
	{
		if (!usedLogic.contains(definition.strLogicId))
		{
			continue;
		}

		auto copy = definition;

		remap(copy.strLogicId);
		copy.strDisplayName += " (cycle)";

		for (auto& id : copy.Region.RegionIds)
		{
			remap(id);
		}

		for (auto& id : copy.BossMovement.TargetWorldOccurrenceIds)
		{
			remap(id);
		}

		for (auto& id : copy.PlayerEffects.PlayerEntryEffectOccurrenceIds)
		{
			remap(id);
		}

		for (auto& motion : copy.Contact.ContactMotions)
		{
			remap(motion.strTargetWorldOccurrenceId);
		}

		remap(copy.PatternCompletion.strSummonOccurrenceId);
		remap(copy.Bomb.strBombPresentationOccurrenceId);
		remap(copy.Bomb.strBombExplosionPresentationOccurrenceId);
		remap(copy.Bomb.strBombSectorPresentationOccurrenceId);
		remap(copy.BossMovement.strTargetLogicOccurrenceId);
		remap(copy.Contact.strContactTargetWorldOccurrenceId);
		remap(copy.Attachment.strTargetWorldInstanceId);

		if (!copy.Contact.strContactGroupId.empty())
		{
			const auto [group, inserted] =
				ids.emplace(copy.Contact.strContactGroupId, cycleId + ".contact." + std::to_string(contactOrdinal++));

			copy.Contact.strContactGroupId = group->second;
		}

		candidate.Logics.push_back(std::move(copy));
	}

	for (auto& row : cycle.LogicOccurrences)
	{
		remap(row.strLogicId);
		remap(row.strHoldLogicOccurrenceId);

		for (auto* outcomes : {&row.OnSuccessLogicIds, &row.OnFailLogicIds, &row.OnTimeoutLogicIds})
		{
			for (auto& id : *outcomes)
			{
				remap(id);
			}
		}
	}

	for (auto& row : cycle.PresentationOccurrences)
	{
		remap(row.Anchor.strLogicOccurrenceId);
		remap(row.Anchor.strWorldOccurrenceId);
		remap(row.Card.strRegionId);
		remap(row.Anchor.strAnchorPresentationOccurrenceId);
	}

	auto* parent = Find_Pattern(candidate, parentId);
	const string boxId = parentId + ".pattern." + std::to_string(parent->iNextPatternOccurrenceOrdinal++);
	parent->Stages.clear();
	parent->AnimationBlendWindows.clear();
	parent->LogicOccurrences.clear();
	parent->SummonOccurrences.clear();
	parent->WorldOccurrences.clear();
	parent->SceneProfileOccurrences.clear();
	parent->PresentationOccurrences.clear();
	parent->PatternOccurrences = {{boxId, cycleId, 0u, loopWindowMs, true}};
	parent->iDurationMs = loopWindowMs;
	Mark_Draft(candidate, *parent);
	candidate.Patterns.push_back(std::move(cycle));
	Rebuild_PlayAllPatternIds(candidate);

	if (!CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(candidate, parentId, expanded, outStatus))
	{
		return reject(outStatus);
	}

	if (!Commit_Candidate(
			std::move(candidate),
			"Parent cycle repeats within its window. Open Source Pattern to edit the cycle; Apply Pattern Window changes the repeat duration. Press Save.",
			outStatus))
	{
		return false;
	}

	std::erase_if(
		m_StagedPresentationGeometry,
		[&](const auto& edit)
		{
			return edit.strPatternId == parentId;
		});
	Stop_Preview();
	Clear_TimelineSelection();

	if (m_ePatternSelection != KOUKU_PATTERN_SELECTION::PATTERN || m_strSelectedPatternId != parentId)
	{
		(void)Select_PatternById(parentId, outStatus);
	}

	Select_TimelineBox({}, boxId, false);
	m_TimelinePanel.fitRequested = true;
	outCyclePatternId = cycleId;
	outStatus = m_strStatus =
		"Parent cycle repeats within its window. Open Source Pattern to edit the cycle; Apply Pattern Window changes the repeat duration. Press Save.";

	return true;
}

// 선택 패턴이 참조하는 다른 자원을 확인하고 변경할 편집 명령을 표시한다.
bool_t CKoukuSaydonActionWorkbench::Render_PatternReferenceControls(
	const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
{
	if (!Find_TimelineParent(m_DraftEditor.Read(), pattern.strPatternId))
	{
		return false;
	}

	const string ownerId = pattern.strPatternId;
	ImGui::SeparatorText("Pattern row");

	if (Render_AppendPatternButton())
	{
		return true;
	}

	ImGui::TextWrapped(
		"Choose a source in Composition Resources > Pattern. Each box includes its Animation, Effect, Collider and Logic.");

	if (pattern.bPlayChildrenSequentially)
	{
		ImGui::TextWrapped(
			"Sequential: full children keep their start/reset actions. Append extends the Parent after existing children.");
		ImGui::TextWrapped("Play previews the authored child timeline. Play Pattern runs the server sequence.");
	}
	else if (pattern.strLoopStartPatternOccurrenceId.empty() && !pattern.PatternOccurrences.empty())
	{
		ImGui::TextWrapped(
			"Sequential conversion restores full child lengths and removes overlapping empty ACTIVE padding. Existing starts and common rows stay fixed.");

		// 판단 1. ‘Use sequential playback’에 선택 입력이 들어온 프레임에만 m_strStatus에 status 값을 저장한다.
		if (ImGui::Button("Use sequential playback"))
		{
			auto candidate = m_DraftEditor.Read();
			auto* edited = Find_Pattern(candidate, ownerId);
			string status;

			if (edited && Stage_SequentialParent(candidate, *edited, status))
			{
				Mark_Draft(candidate, *edited);
				KOUKU_SAYDON_COMPOSITION_DOCUMENT expanded;

				if (CKoukuSaydonCompositionDocument::Try_ExpandPatternDocument(candidate, ownerId, expanded, status))
				{
					if (Commit_Candidate(
							std::move(candidate),
							"Sequential Parent ready. Undo restores the previous layout; Save keeps this mode.",
							status))
					{
						m_TimelinePanel.fitRequested = true;
					}
				}
			}

			m_strStatus = status;
			return true;
		}
	}

	ImGui::BeginDisabled(pattern.bPlayChildrenSequentially);

	if (ImGui::Button("Repeat Parent Cycle"))
	{
		m_iParentLoopWindowMs =
			static_cast<int32_t>((std::min)(uint64_t(MAX_EDITOR_TIME_MS), uint64_t(Pattern_DurationMs(pattern)) * 2u));
		ImGui::OpenPopup("Repeat Parent Cycle##Window");
	}

	ImGui::EndDisabled();

	if (ImGui::BeginPopup("Repeat Parent Cycle##Window"))
	{
		const auto duration = Pattern_DurationMs(pattern);
		ImGui::Text("One cycle: %u ms", duration);
		ImGui::InputInt("Loop Window ms", &m_iParentLoopWindowMs, 1000, 10000);

		if (duration && m_iParentLoopWindowMs > 0)
		{
			ImGui::Text("Cycles: %.2f", double(m_iParentLoopWindowMs) / duration);
		}

		ImGui::TextWrapped(
			"Move the current rows and a snapshot of their child Patterns into one editable Cycle Pattern. The Parent repeats it for this window; a partial last cycle stops at the window end.");

		if (ImGui::Button("Apply Parent Loop"))
		{
			string cycleId, status;

			if (m_iParentLoopWindowMs <= 0)
			{
				m_strStatus = "Loop Window must be positive.";
			}
			else
			{
				(void)Repeat_ParentCycle(ownerId, static_cast<uint32_t>(m_iParentLoopWindowMs), cycleId, status);
			}

			ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
			return true;
		}

		ImGui::EndPopup();
	}

	const auto* box = Find_PatternBox(pattern, m_SelectedBoxes[BOX_DETAIL_TRACK::PATTERN]);

	// 판단 2. box의 멤버 strOccurrenceId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!box)
	{
		return false;
	}

	const string boxId = box->strOccurrenceId, childId = box->strPatternId;
	const auto* child = Find_Pattern(m_DraftEditor.Read(), childId);
	ImGui::TextWrapped("%s | source %s", boxId.c_str(), child ? child->strDisplayName.c_str() : childId.c_str());
	ImGui::InputInt("Start ms##PatternBox", &m_iPatternBoxStartMs, 100, 1000);
	ImGui::BeginDisabled(pattern.bPlayChildrenSequentially);
	ImGui::InputInt("Window ms##PatternBox", &m_iPatternBoxDurationMs, 100, 1000);
	ImGui::Checkbox("Repeat within window", &m_bPatternBoxRepeat);
	ImGui::EndDisabled();

	if (child)
	{
		ImGui::TextDisabled("Source duration: %u ms", Pattern_DurationMs(*child));
	}

	ImGui::TextWrapped(
		pattern.bPlayChildrenSequentially
			? "Sequential mode keeps the full source lifetime. Start changes preserve other child starts; overlaps and common rows outside the new end are rejected."
			: "The window keeps its authored end. A short window cancels unfinished actions; a longer non-repeating window leaves the boss idle after the source finishes.");

	if (ImGui::Button("Apply Pattern Window"))
	{
		string status;

		if (m_iPatternBoxStartMs < 0 || m_iPatternBoxDurationMs <= 0)
		{
			m_strStatus = "Start must be nonnegative and window must be positive.";
		}
		else
		{
			(void)Set_PatternBoxWindow(
				ownerId,
				boxId,
				m_iPatternBoxStartMs,
				m_iPatternBoxDurationMs,
				m_bPatternBoxRepeat,
				status);
		}

		return true;
	}

	if (ImGui::Button("Open Source Pattern"))
	{
		string status;

		if (Select_PatternById(childId, status))
		{
			m_strParentReturnPatternId = ownerId;
		}

		return true;
	}

	ImGui::SameLine();

	if (ImGui::Button("Remove Pattern Box"))
	{
		string status;
		(void)Delete_TimelineSelection(ownerId, {}, {boxId}, status);
		return true;
	}

	ImGui::TextWrapped(
		"Editing the source changes every reference. Start, window and repeat change only this placement.");

	return false;
}

// 삭제 확인 UI가 보여 줄 실제 소비 참조를 모은다. 목록을 만드는 단계에서는 문서나 현재 선택을 변경하지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Delete_Pattern
vector<string> CKoukuSaydonActionWorkbench::Collect_PatternDeleteReferences(
	const string_view patternId, const bool onlyBlocking) const
{
	vector<string> references;
	const auto collectIds = [&](const vector<string>& ids, const string& owner)
	{
		const auto count = std::count(ids.begin(), ids.end(), patternId);

		if (count)
		{
			references.push_back(owner + " (" + std::to_string(count) + " references)");
		}
	};

	// 판단 1. references에 넣을 값은 m_DraftEditor.Read().Logics의 각 항목에서 가져온다.
	for (const auto& logic : m_DraftEditor.Read().Logics)
	{
		const auto owner = "Logic: " + logic.strDisplayName + " [" + logic.strLogicId + "]";

		collectIds(logic.Clones.DirectionPatternIds, owner + " / directionPatternIds");
		collectIds(logic.PatternCompletion.PatternIds, owner + " / patternIds");

		if (!logic.Outcome.strFollowupPatternId.empty() && logic.Outcome.strFollowupPatternId == patternId)
		{
			references.push_back(owner + " / followupPatternId");
		}

		if (!logic.Clones.strClonePatternId.empty() && logic.Clones.strClonePatternId == patternId)
		{
			references.push_back(owner + " / clonePatternId");
		}
	}

	for (const auto& summon : m_DraftEditor.Read().Summons)
	{
		collectIds(
			summon.DirectionPatternIds,
			"Summon: " + summon.strDisplayName + " [" + summon.strSummonId + "] / directionPatternIds");
	}

	for (const auto& parent : m_DraftEditor.Read().Patterns)
	{
		if (parent.strPatternId == patternId)
		{
			continue;
		}

		for (const auto& box : parent.PatternOccurrences)
		{
			if (box.strPatternId == patternId && (!onlyBlocking || !parent.strLoadError.empty()))
			{
				references.push_back(
					"Parent Pattern: " + parent.strDisplayName + " [" + parent.strPatternId + "] / " +
					box.strOccurrenceId);
			}
		}

		for (const auto& box : parent.SummonOccurrences)
		{
			for (const auto& spawn : box.PatternSpawns)
			{
				if (spawn.strPatternId == patternId)
				{
					references.push_back(
						"Summon in Pattern: " + parent.strDisplayName + " [" + parent.strPatternId + "] / " +
						box.strOccurrenceId + " / " + spawn.strSpawnId);
				}
			}
		}
	}

	for (const auto& folder : m_DraftEditor.Read().Folders)
	{
		if (folder.strTimelinePatternId == patternId && (!onlyBlocking || !folder.strLoadError.empty()))
		{
			references.push_back("Parent timeline: " + folder.strDisplayName + " [" + folder.strFolderId + "]");
		}
	}

	for (const auto& bundle : m_DraftEditor.Read().Bundles)
	{
		for (const auto& member : bundle.Members)
		{
			if (member.strPatternId == patternId && (!onlyBlocking || !bundle.strLoadError.empty()))
			{
				references.push_back(
					"Bundle: " + bundle.strDisplayName + " [" + bundle.strBundleId + "] / " + member.strMemberId);
			}
		}
	}

	for (const auto& flow : m_DraftEditor.Read().PatternFlows)
	{
		if (!onlyBlocking && flow.strBingoSpecialPatternId == patternId)
		{
			references.push_back("Bingo special: " + flow.strDisplayName + " [" + flow.strFlowId + "]");
		}

		for (const auto& entry : flow.Entries)
		{
			if (!onlyBlocking && entry.strKind == "PATTERN" && entry.strTargetId == patternId)
			{
				references.push_back(
					"Pattern Flow: " + flow.strDisplayName + " [" + flow.strFlowId + "] / " + entry.strEntryId);
			}
		}
	}

	return references;
}

// 삭제할 Pattern의 소비 참조를 먼저 확인한다. 정의와 허용된 참조 정리를 하나의 후보로 검증하여 dangling ID를 남기지 않는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_PatternDeleteConfirmation
bool_t CKoukuSaydonActionWorkbench::Delete_Pattern(const string_view patternId, string& outStatus)
{
	// 호출자가 m_DraftEditor.Read() 내부의 view를 넘길 수 있으므로 문서 교체 전에 값을 보존한다.
	const string targetId(patternId);

	if (!Has_Composition() || Is_PublishRunning())
	{
		outStatus = m_strStatus =
			"Delete requires a loaded Composition and no publication in progress; draft preserved.";
		return false;
	}

	const auto references = Collect_PatternDeleteReferences(targetId, true);

	if (!references.empty())
	{
		outStatus = "Pattern is still used. Remove these references before deleting:";

		for (const auto& reference : references)
		{
			outStatus += "\n- " + reference;
		}

		m_strStatus = outStatus;
		return false;
	}

	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	const auto found = std::find_if(
		candidate.Patterns.begin(),
		candidate.Patterns.end(),
		[&targetId](const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern)
		{
			return pattern.strPatternId == targetId;
		});

	// 판단 1. candidate.Patterns의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == candidate.Patterns.end())
	{
		outStatus = m_strStatus = "KoukuSaydon Pattern delete target is absent.";
		return false;
	}

	candidate.Patterns.erase(found);

	// 판단 2. 삭제할 정의의 배치 인스턴스다. 공유 원본 리소스는 유지하고 이 행들은
	// 같은 검증 후보에서 제거하여 Save에 끊어진 ID가 남지 않게 한다.
	for (auto& parent : candidate.Patterns)
	{
		if (std::erase_if(
				parent.PatternOccurrences,
				[&](const auto& box)
				{
					return box.strPatternId == targetId;
				}))
		{
			Mark_Draft(candidate, parent);
		}
	}

	for (auto& folder : candidate.Folders)
	{
		if (folder.strTimelinePatternId == targetId)
		{
			folder.strTimelinePatternId.clear();
		}
	}

	for (auto& bundle : candidate.Bundles)
	{
		if (std::erase_if(
				bundle.Members,
				[&](const auto& member)
				{
					return member.strPatternId == targetId;
				}))
		{
			bundle.strAuthoringStatus = "DRAFT";
		}
	}

	for (auto& flow : candidate.PatternFlows)
	{
		if (flow.strBingoSpecialPatternId == targetId)
		{
			flow.strBingoSpecialPatternId.clear();
		}

		std::erase_if(
			flow.Entries,
			[&](const auto& entry)
			{
				return entry.strKind == "PATTERN" && entry.strTargetId == targetId;
			});

		if (!flow.strLoopStartEntryId.empty() && std::none_of(
													 flow.Entries.begin(),
													 flow.Entries.end(),
													 [&](const auto& entry)
													 {
														 return entry.strEntryId == flow.strLoopStartEntryId;
													 }))
		{
			flow.strLoopStartEntryId.clear();
		}
	}

	Rebuild_PlayAllPatternIds(candidate);

	if (!Commit_Candidate(
			std::move(candidate),
			"Deleted Pattern and its listed timeline, bundle and flow links from the draft. Save stores the change; review affected drafts before Publish All Patterns.",
			outStatus))
	{
		return false;
	}

	if (m_strAppendPatternId == targetId)
	{
		m_strAppendPatternId.clear();
	}

	if (m_strParentReturnPatternId == targetId)
	{
		m_strParentReturnPatternId.clear();
	}

	if (m_PreviewPanel.playback.strPatternId == targetId)
	{
		Stop_Preview();
	}

	m_strStatus = outStatus;

	return true;
}

// 즉시 문서를 지우지 않고 삭제 대상 stable ID와 확인 창 상태를 보관한다. 실제 참조 점검/반영은 Delete_Pattern 경계에서 다시 수행한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_PatternDeleteContext
void CKoukuSaydonActionWorkbench::Request_PatternDelete(const string_view patternId)
{
	if (!Has_Composition() || Is_PublishRunning() || !Find_Pattern(m_DraftEditor.Read(), patternId))
	{
		return;
	}

	m_strDeletePatternId = string(patternId);
	m_iDeletePatternGeneration = Get_DraftGeneration();
	m_bPatternDeleteConfirmationRequested = true;
}

// 호출 위치 · CKoukuSaydonActionWorkbench::Render_PatternTree
// 패턴 삭제 명령과 삭제가 가능한 조건을 편집 메뉴에 표시한다.
void CKoukuSaydonActionWorkbench::Render_PatternDeleteContext(const string_view patternId)
{
	if (!ImGui::BeginPopupContextItem())
	{
		return;
	}

	// 판단 1. 게시 프로세스가 실행 중이면 패턴 삭제 메뉴를 잠근다. 입력을 받아도 바로 문서를 지우지 않고 해당 패턴
	// ID의 삭제 요청으로 넘긴다.
	if (ImGui::MenuItem(
			m_bSequenceWorkspace ? "Delete Sequence..." : "Delete Pattern...",
			nullptr,
			false,
			!Is_PublishRunning()))
	{
		Request_PatternDelete(patternId);
	}

	ImGui::EndPopup();
}

// 확인 창에서 삭제할 대상과 참조를 보여 준다. 확인 클릭은 공통 삭제 명령으로 보내고 취소는 예약 상태만 비운다.
void CKoukuSaydonActionWorkbench::Render_PatternDeleteConfirmation()
{
	const char* const popup = m_bSequenceWorkspace ? "Delete Sequence?###SequenceDeleteConfirmation"
												   : "Delete Pattern?###PatternDeleteConfirmation";

	if (m_bPatternDeleteConfirmationRequested)
	{
		ImGui::OpenPopup(popup);
		m_bPatternDeleteConfirmationRequested = false;
	}

	ImGui::SetNextWindowSize(ImVec2(620.f, 0.f), ImGuiCond_Appearing);

	if (!ImGui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}

	const auto* pattern = Find_Pattern(m_DraftEditor.Read(), m_strDeletePatternId);
	ImGui::TextWrapped("%s", pattern ? pattern->strDisplayName.c_str() : m_strDeletePatternId.c_str());
	ImGui::TextWrapped("ID: %s", m_strDeletePatternId.c_str());

	auto references = Collect_PatternDeleteReferences(m_strDeletePatternId);
	const auto blockers = Collect_PatternDeleteReferences(m_strDeletePatternId, true);
	std::erase_if(
		references,
		[&](const auto& reference)
		{
			return std::find(blockers.begin(), blockers.end(), reference) != blockers.end();
		});

	const bool current = pattern && m_iDeletePatternGeneration == Get_DraftGeneration();

	if (!current)
	{
		ImGui::TextWrapped("The draft changed. Cancel and request Delete again to review the current Pattern.");
	}

	if (!references.empty())
	{
		ImGui::TextWrapped(
			"Delete also removes the listed Pattern boxes, Bundle memberships, Flow entries and Parent timeline links. Shared resources remain available.");

		if (ImGui::BeginChild("##PatternDeleteReferences", ImVec2(0.f, 220.f), ImGuiChildFlags_Borders))
		{
			for (const auto& reference : references)
			{
				ImGui::TextWrapped("- %s", reference.c_str());
			}
		}

		ImGui::EndChild();
	}
	else
	{
		ImGui::TextWrapped(
			"Delete this Pattern and its timeline boxes from the draft? Save stores the deletion. Shared Animation, Effect, Logic and other source resources remain available.");
	}

	if (!blockers.empty())
	{
		ImGui::TextWrapped("These required Logic/Summon targets or invalid owners must be repaired before deletion:");

		for (const auto& blocker : blockers)
		{
			ImGui::TextWrapped("- %s", blocker.c_str());
		}
	}

	ImGui::BeginDisabled(!current || !blockers.empty() || Is_PublishRunning());

	if (ImGui::Button("Delete from Draft"))
	{
		string status;

		if (Delete_Pattern(m_strDeletePatternId, status))
		{
			m_strDeletePatternId.clear();
			ImGui::CloseCurrentPopup();
		}
	}

	ImGui::EndDisabled();
	ImGui::SameLine();

	// 판단 1. ‘Cancel’에 선택 입력이 들어온 프레임에만 m_strDeletePatternId의 내용을 비운다.
	if (ImGui::Button("Cancel"))
	{
		m_strDeletePatternId.clear();
		ImGui::CloseCurrentPopup();
	}

	ImGui::TextWrapped("%s", m_strStatus.c_str());
	ImGui::EndPopup();
}

// Render_PatternProperties의 이름 입력이 patternId와 displayName을 함수 동안만 string_view로 빌려 준다. m_DraftEditor.Read() 전체를 값 후보로 복사하는 비용을 들여 원본과 변경을 분리한다.
// 후보의 Pattern과 같은 patternId를 참조하는 Folder 표시 이름을 함께 고친 뒤 Commit_Candidate로 검증·확정을 요청한다. 검색이나 검증에 실패하면 이전 draft를 보존한다.
// 직접 호출 · CKoukuSaydonActionWorkbench::Render_PatternProperties(KoukuSaydonActionWorkbench.cpp)
bool_t CKoukuSaydonActionWorkbench::Rename_Pattern(
	const string_view patternId, const string_view displayName, string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_PATTERN* const pattern = Find_Pattern(candidate, patternId);

	// 판단 1. pattern의 멤버 strDisplayName에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pattern)
	{
		outStatus = "KoukuSaydon Pattern rename target is absent.";
		return false;
	}

	pattern->strDisplayName = string(displayName);

	for (auto& folder : candidate.Folders)
	{
		if (folder.strTimelinePatternId == patternId)
		{
			folder.strDisplayName = string(displayName);
		}
	}

	return Commit_Candidate(std::move(candidate), "Renamed KoukuSaydon Pattern display name.", outStatus);
}

// 호출 위치 · CKoukuSaydonActionWorkbench::Render_RenameControl
bool_t CKoukuSaydonActionWorkbench::Rename_Item(
	const RENAME_TARGET target, const string_view id, const string_view displayName, string& outStatus)
{
	// 판단 1. 종류별 stable ID로 후보의 표시 이름을 변경한다. ID를 이름으로 대체하지 않으며 문서 검증 후에만
	// 편집 입력을 동기화한다.
	if (displayName.empty() || displayName.size() >= std::size(m_RenameDisplayName) ||
		std::all_of(
			displayName.begin(),
			displayName.end(),
			[](const unsigned char c)
			{
				return std::isspace(c) != 0;
			}))
	{
		outStatus = m_strStatus = "Enter a non-empty display name of at most 255 UTF-8 bytes.";
		return false;
	}

	auto candidate = m_DraftEditor.Read();
	string* name = nullptr;

	switch (target)
	{
	case RENAME_TARGET::PATTERN:
		if (auto* row = Find_Pattern(candidate, id); row && row->strLoadError.empty())
		{
			name = &row->strDisplayName;
		}
		break;
	case RENAME_TARGET::FOLDER:
		for (auto& row : candidate.Folders)
		{
			if (row.strFolderId == id && row.strLoadError.empty())
			{
				name = &row.strDisplayName;
			}
		}
		break;
	case RENAME_TARGET::BUNDLE:
		for (auto& row : candidate.Bundles)
		{
			if (row.strBundleId == id && row.strLoadError.empty())
			{
				name = &row.strDisplayName;
			}
		}
		break;
	case RENAME_TARGET::LOGIC:
		for (auto& row : candidate.Logics)
		{
			if (row.strLogicId == id)
			{
				name = &row.strDisplayName;
			}
		}
		break;
	case RENAME_TARGET::SUMMON:
		for (auto& row : candidate.Summons)
		{
			if (row.strSummonId == id)
			{
				name = &row.strDisplayName;
			}
		}
		break;
	case RENAME_TARGET::WORLD:
		for (auto& row : candidate.Worlds)
		{
			if (row.strWorldId == id)
			{
				name = &row.strDisplayName;
			}
		}
		break;
	case RENAME_TARGET::SCENE_PROFILE:
		for (auto& row : candidate.SceneProfiles)
		{
			if (row.strSceneProfileId == id)
			{
				name = &row.strDisplayName;
			}
		}
		break;
	case RENAME_TARGET::PRESENTATION:
		for (auto& row : candidate.PresentationResources)
		{
			if (row.strResourceId == id)
			{
				name = &row.strDisplayName;
			}
		}
		break;
	}

	if (!Has_Composition() || !name)
	{
		outStatus = m_strStatus = "Rename target is unavailable; the previous name is preserved.";
		return false;
	}

	if (*name == displayName)
	{
		outStatus = m_strStatus = "The display name is unchanged.";
		return true;
	}

	*name = string(displayName);

	for (auto& folder : candidate.Folders)
	{
		if (target == RENAME_TARGET::PATTERN && folder.strTimelinePatternId == id)
		{
			folder.strDisplayName = string(displayName);
		}

		if (target == RENAME_TARGET::FOLDER && folder.strFolderId == id && !folder.strTimelinePatternId.empty())
		{
			if (auto* timeline = Find_Pattern(candidate, folder.strTimelinePatternId))
			{
				timeline->strDisplayName = string(displayName);
			}
		}
	}

	return Commit_Candidate(
		std::move(candidate),
		"Renamed selected item. Save keeps the name and all existing connections.",
		outStatus);
}

// 호출 위치 · CKoukuSaydonActionWorkbench::Render_PatternsAndResources
// 선택한 항목의 이름 변경 입력을 받아 실제 이름 변경 작업으로 전달한다.
bool_t CKoukuSaydonActionWorkbench::Render_RenameControl(
	const RENAME_TARGET target, const string_view id, const string_view displayName)
{
	const char* const popup =
		m_bSequenceWorkspace ? "Rename selected item###SequenceRenameSelectedItem" : "Rename selected item";

	ImGui::PushID(static_cast<int>(target));
	bool_t applied = false;

	if (ImGui::Button("Rename"))
	{
		// 판단 1. 이름 변경 팝업은 표시 이름을 편집 버퍼에 제대로 복사한 항목의 ID를 기억한다. 같은 이름을 가진 다른
		// 항목에 변경을 적용하지 않기 위해서다.
		if (Copy_Text(m_RenameDisplayName, std::size(m_RenameDisplayName), displayName))
		{
			m_strRenameItemId = id;
			ImGui::OpenPopup(popup);
		}
		else
		{
			m_strStatus = "The current name exceeds the editor capacity; the previous name is preserved.";
		}
	}

	if (ImGui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextWrapped("%s", m_strRenameItemId.c_str());

		if (ImGui::IsWindowAppearing())
		{
			ImGui::SetKeyboardFocusHere();
		}

		ImGui::SetNextItemWidth(380.f);

		const bool enter = ImGui::InputText(
			"Display name",
			m_RenameDisplayName,
			std::size(m_RenameDisplayName),
			ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);

		ImGui::BeginDisabled(m_RenameDisplayName[0] == '\0');

		if (ImGui::Button("Apply name") || (enter && m_RenameDisplayName[0] != '\0'))
		{
			string status;
			applied = Rename_Item(target, m_strRenameItemId, m_RenameDisplayName, status);

			if (applied)
			{
				ImGui::CloseCurrentPopup();
			}
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::TextDisabled("Apply changes the draft. Save writes the composition.");

		if (!m_strStatus.empty())
		{
			ImGui::TextWrapped("%s", m_strStatus.c_str());
		}

		ImGui::EndPopup();
	}

	ImGui::PopID();

	return applied;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Render_PatternProperties(KoukuSaydonActionWorkbench.cpp)
// 선택 패턴이 속할 폴더를 후보 문서에서 변경한다.
bool_t CKoukuSaydonActionWorkbench::Set_PatternFolder(
	const string_view patternId, const string_view folderId, string& outStatus)
{
	const auto* source = Find_Pattern(m_DraftEditor.Read(), patternId);

	// 판단 1. source의 멤버 strGateId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Has_Composition() || !source || !source->strLoadError.empty())
	{
		outStatus = m_strStatus = "Choose a valid Pattern before changing its Parent.";
		return false;
	}

	if (!folderId.empty())
	{
		const auto folder = std::find_if(
			m_DraftEditor.Read().Folders.begin(),
			m_DraftEditor.Read().Folders.end(),
			[&](const auto& row)
			{
				return row.strFolderId == folderId;
			});

		if (folder == m_DraftEditor.Read().Folders.end() || folder->strGateId != source->strGateId ||
			!folder->strLoadError.empty())
		{
			outStatus = m_strStatus = "Choose a valid Parent from the Pattern's Gate.";
			return false;
		}
	}

	if (source->strFolderId == folderId)
	{
		outStatus = "Pattern Parent is unchanged.";
		return true;
	}

	if (Find_TimelineParent(m_DraftEditor.Read(), patternId))
	{
		outStatus = m_strStatus = "This timeline belongs to its Parent. Move independent child Patterns instead.";
		return false;
	}

	const string parent(folderId);
	const bool_t selected = m_strSelectedPatternId == patternId;
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();

	Find_Pattern(candidate, patternId)->strFolderId = parent;

	if (!Commit_Candidate(std::move(candidate), "Changed Pattern Parent.", outStatus))
	{
		return false;
	}

	if (selected)
	{
		m_strSelectedFolderId = parent;
		m_strCreateFolderId = parent;
		m_strSelectedBundleId.clear();
		m_strCreateBundleId.clear();
		m_strBundleReturnId.clear();
	}

	return true;
}

// 직접 호출 · CKoukuSaydonActionWorkbench::Render_PatternProperties(KoukuSaydonActionWorkbench.cpp)
// 패턴의 분류를 변경하고 편집기의 현재 선택과 함께 반영한다.
bool_t CKoukuSaydonActionWorkbench::Set_PatternCategory(
	const string_view patternId, const string_view category, string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_PATTERN* const pattern = Find_Pattern(candidate, patternId);

	// 판단 1. pattern의 멤버 strCategory에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pattern)
	{
		outStatus = "KoukuSaydon Pattern category target is absent.";
		return false;
	}

	if (pattern->strCategory == category)
	{
		outStatus = "KoukuSaydon Pattern category is unchanged.";
		return true;
	}

	pattern->strCategory = string(category);
	Mark_Draft(candidate, *pattern);

	return Commit_Candidate(
		std::move(candidate),
		"Changed KoukuSaydon Pattern category and returned it to DRAFT.",
		outStatus);
}

// 기존 초안의 사본에서 지정 패턴의 저작 상태를 바꾸고 변경 후보를 검증해 적용한다.
// 검증 코드 호출 위치 · VerifyKoukuEditorRoundtrip(BossCompositionDocumentContractTests.cpp), VerifyKoukuLogicControls(BossCompositionDocumentContractTests.cpp), VerifyKoukuObjectPlacement(BossCompositionDocumentContractTests.cpp).
bool_t CKoukuSaydonActionWorkbench::Set_PatternAuthoringStatus(
	const string_view patternId, const string_view authoringStatus, string& outStatus)
{
	KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate = m_DraftEditor.Read();
	KOUKU_SAYDON_COMPOSITION_PATTERN* const pattern = Find_Pattern(candidate, patternId);

	// 판단 1. pattern의 멤버 strAuthoringStatus에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pattern)
	{
		outStatus = "KoukuSaydon Pattern status target is absent.";
		return false;
	}

	pattern->strAuthoringStatus = string(authoringStatus);
	Rebuild_PlayAllPatternIds(candidate);

	return Commit_Candidate(std::move(candidate), "Changed KoukuSaydon Pattern authoring status.", outStatus);
}

// 관문/폴더/Bundle 선택에 맞춰 Detail과 timeline 선택을 정리한다. 기존 preview와 남은 요청의 정리는 같은 세션에서 수행한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Open_BossTimeline
void CKoukuSaydonActionWorkbench::Select_Hierarchy(const KOUKU_PATTERN_SELECTION kind, const string_view id)
{
	m_bBingoParentReturn = false;
	Stop_Preview();
	m_bPresentationPreviewRequestPending = false;
	m_bServerPlayRequestPending = false;
	m_strPendingBundleServerId.clear();
	m_strSelectedPatternId.clear();
	m_strSelectedStageId.clear();
	m_SelectedBoxes = {};
	Clear_TimelineSelection();
	m_strBundleDragMemberId.clear();
	m_ePatternSelection = kind;
	m_HierarchyName[0] = '\0';

	// 판단 1. 관문·폴더·묶음을 바꾸면 이전 타임라인의 재생과 대기 미리보기를 먼저 정리한다. 새 선택이 가리키는 같은
	// 문서 안에서 편집할 자식을 다시 찾는다.
	if (kind == KOUKU_PATTERN_SELECTION::GATE)
	{
		m_strSelectedGateId = string(id);
		m_strSelectedFolderId.clear();
		m_strCreateFolderId.clear();
		m_strSelectedBundleId.clear();
		m_strCreateBundleId.clear();
		m_strBundleReturnId.clear();
		m_strModelViewProfile.clear();
		m_strCreateActorProfileId = id == "GATE2" ? "MN_RPCZ_00" : "MN_RPCT_05";
	}
	else if (kind == KOUKU_PATTERN_SELECTION::FOLDER)
	{
		m_strSelectedFolderId = string(id);
		m_strCreateFolderId = string(id);
		m_strSelectedBundleId.clear();
		m_strCreateBundleId.clear();
		m_strBundleReturnId.clear();

		if (const auto* folder = Find_Folder(m_DraftEditor.Read(), id))
		{
			m_strSelectedGateId = folder->strGateId;
			Copy_Text(m_HierarchyName, std::size(m_HierarchyName), folder->strDisplayName);

			if (!folder->strTimelinePatternId.empty())
			{
				const auto timelineId = folder->strTimelinePatternId;
				string status;
				(void)Select_PatternById(timelineId, status);
				return;
			}
		}
	}
	else if (kind == KOUKU_PATTERN_SELECTION::BUNDLE)
	{
		m_strSelectedBundleId = string(id);
		m_strCreateBundleId = string(id);
		m_strBundleReturnId = string(id);

		if (const auto* bundle = Find_Bundle(m_DraftEditor.Read(), id))
		{
			m_strSelectedGateId = bundle->strGateId;
			m_strSelectedFolderId = bundle->strFolderId;
			m_strCreateFolderId = bundle->strFolderId;
			Copy_Text(m_HierarchyName, std::size(m_HierarchyName), bundle->strDisplayName);
		}
	}

	m_TimelinePanel.cursorPatternId = string(id);
	m_TimelinePanel.cursorMs = 0;
	m_TimelinePanel.fitRequested = true;
	m_strStatus = "Selected " + string(id);
}

// 호출 위치 · CKoukuSaydonActionWorkbench::Open_BossTimeline
// stable bundle ID로 편집할 번들을 찾아 선택 상태를 전환한다.
bool_t CKoukuSaydonActionWorkbench::Select_BundleById(const string_view id, string& status)
{
	if (!Find_Bundle(m_DraftEditor.Read(), id))
	{
		status = "Bundle is not present in this document.";
		return false;
	}

	Select_Hierarchy(KOUKU_PATTERN_SELECTION::BUNDLE, id);
	status = m_strStatus;

	return true;
}

// 호출 위치 · CKoukuSaydonActionWorkbench::Render_PatternsAndResources
// 새 편집 계층을 후보 문서에 추가한 뒤 사용자가 방금 만든 항목을 편집하도록 선택한다.
bool_t CKoukuSaydonActionWorkbench::Create_Hierarchy(const bool_t createBundle)
{
	auto candidate = m_DraftEditor.Read();
	string id, status;

	if (createBundle)
	{
		const auto* folder = Find_Folder(candidate, m_strSelectedFolderId);

		// 판단 1. folder의 멤버 strFolderId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!folder || folder->strGateId != m_strSelectedGateId || !folder->strLoadError.empty())
		{
			m_strStatus = "Select a valid parent folder first.";
			return false;
		}

		KOUKU_SAYDON_COMPOSITION_BUNDLE bundle;
		bundle.strBundleId = "koukusaydon.bundle." + std::to_string(candidate.iNextBundleOrdinal++);
		bundle.strFolderId = folder->strFolderId;
		bundle.strGateId = folder->strGateId;
		bundle.strDisplayName = m_NewBundleName;
		id = bundle.strBundleId;
		candidate.Bundles.push_back(std::move(bundle));
	}
	else
	{
		KOUKU_SAYDON_COMPOSITION_FOLDER folder;
		folder.strFolderId = "koukusaydon.folder." + std::to_string(candidate.iNextFolderOrdinal++);
		folder.strGateId = m_strSelectedGateId;
		folder.strDisplayName = m_NewFolderName;
		id = folder.strFolderId;
		candidate.Folders.push_back(std::move(folder));
	}

	if (!Commit_Candidate(std::move(candidate), "Created hierarchy item.", status))
	{
		return false;
	}

	Select_Hierarchy(createBundle ? KOUKU_PATTERN_SELECTION::BUNDLE : KOUKU_PATTERN_SELECTION::FOLDER, id);
	(createBundle ? m_NewBundleName : m_NewFolderName)[0] = '\0';

	return true;
}

// 선택 Bundle이 재생할 Pattern 참조를 문서 후보에 추가한다. 실제 재생 데이터 복사/실행은 preview와 Server 준비 경로가 맡는다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_HierarchyDetails
bool_t CKoukuSaydonActionWorkbench::Link_BundlePattern(const string_view patternId)
{
	auto candidate = m_DraftEditor.Read();
	auto* bundle = Find_Bundle(candidate, m_strSelectedBundleId);
	const auto* pattern = Find_Pattern(candidate, patternId);

	// 판단 1. bundle의 멤버 Members에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!bundle || !pattern || bundle->strGateId != pattern->strGateId)
	{
		m_strStatus = "Choose a Pattern from this Gate.";
		return false;
	}

	if (std::any_of(
			bundle->Members.begin(),
			bundle->Members.end(),
			[&](const auto& member)
			{
				return member.strPatternId == patternId;
			}))
	{
		m_strStatus = "This Pattern is already linked.";
		return false;
	}

	bundle->Members.push_back(
		{bundle->strBundleId + ".member." + std::to_string(bundle->iNextMemberOrdinal++), string(patternId), 0u});
	bundle->strAuthoringStatus = "DRAFT";
	string status;

	return Commit_Candidate(std::move(candidate), "Linked existing Pattern; source clips preserved.", status);
}

// 패턴 추가가 가능한 상태에서만 버튼을 활성화하고 실제 클릭 여부를 반환한다.
bool_t CKoukuSaydonActionWorkbench::Render_AppendPatternButton()
{
	ImGui::BeginDisabled(!Has_Composition());

	const bool requested = ImGui::Button("Append Pattern##ParentEntry");
	ImGui::EndDisabled();

	if (requested)
	{
		m_bResourcesOpen = true;
		m_RequestedResourceTrack = COMPOSITION_TRACK::PATTERN;
		m_WorkbenchViewRequest.showResources = true;
		m_WorkbenchViewRequest.focusResources = true;
		m_WorkbenchViewRequest.restoreSequencer = true;
	}

	return requested;
}

// 추가 대상으로 고른 패턴 자원의 ID와 재생 기간을 확인해 타임라인 박스를 만들 입력을 준비한다.
bool_t CKoukuSaydonActionWorkbench::Resolve_PatternResourceAppend(
	string& ownerId, uint32_t& startMs, uint32_t& durationMs, string& status) const
{
	ownerId.clear();
	startMs = durationMs = 0u;

	if (!Has_Composition() || !m_DraftEditor.Source().Is_Fresh())
	{
		status = "Load a valid Composition before adding a Pattern.";
		return false;
	}

	const auto* folder = m_ePatternSelection == KOUKU_PATTERN_SELECTION::FOLDER
							 ? Find_Folder(m_DraftEditor.Read(), m_strSelectedFolderId)
							 : (m_ePatternSelection == KOUKU_PATTERN_SELECTION::PATTERN
									? Find_TimelineParent(m_DraftEditor.Read(), m_strSelectedPatternId)
									: nullptr);

	// 판단 1. folder의 멤버 strLoadError에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!folder)
	{
		status = "Select the destination Parent in Composition Actions, then choose a source in this Pattern Tree.";
		return false;
	}

	if (!folder->strLoadError.empty())
	{
		status = folder->strLoadError;
		return false;
	}

	const auto* timeline = Find_Pattern(m_DraftEditor.Read(), folder->strTimelinePatternId);

	if (!folder->strTimelinePatternId.empty() && (!timeline || !timeline->strLoadError.empty()))
	{
		status = timeline ? timeline->strLoadError : "The destination Parent timeline is missing.";
		return false;
	}

	const auto* source = Find_Pattern(m_DraftEditor.Read(), m_strAppendPatternId);

	if (!source)
	{
		status = "Choose a source Pattern in the Pattern Tree below.";
		return false;
	}

	if (!source->strLoadError.empty())
	{
		status = source->strLoadError;
		return false;
	}

	if (Find_TimelineParent(m_DraftEditor.Read(), source->strPatternId) || !source->PatternOccurrences.empty())
	{
		status = "Choose an independent source Pattern; nested Parent timelines are not supported.";
		return false;
	}

	if (source->strGateId != folder->strGateId)
	{
		status = "Source and destination must belong to the same Gate.";
		return false;
	}

	if (timeline && (source->strActorProfileId != timeline->strActorProfileId ||
					 source->strTargetBossPlacementId != timeline->strTargetBossPlacementId))
	{
		status = "Source and destination must use the same model and target boss.";
		return false;
	}

	if (!Pattern_DurationMs(*source))
	{
		status = "The source Pattern needs a positive lifetime before it can be appended.";
		return false;
	}

	ownerId = timeline ? timeline->strPatternId : folder->strFolderId;

	// 판단 2. timeline의 멤버 strLoopStartPatternOccurrenceId에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!timeline || timeline->bPlayChildrenSequentially || Is_ParentForFirstSequentialAppend(*timeline))
	{
		const KOUKU_SAYDON_COMPOSITION_PATTERN emptyParent;

		if (!Resolve_SequentialAppendWindow(
				timeline ? *timeline : emptyParent,
				*source,
				timeline ? m_TimelinePanel.cursorMs : 0u,
				startMs,
				durationMs,
				status))
		{
			return false;
		}

		status.clear();
		return true;
	}

	if (timeline->strLoopStartPatternOccurrenceId.empty() &&
		(source->bResetBossToSpawn || source->ResetBossYawDegrees || source->bEnterCombatOnFinish))
	{
		status =
			"This source keeps Pattern-start actions. In the Parent's Pattern row, use 'Use sequential playback' before appending it.";
		return false;
	}

	const auto parentDuration = Pattern_DurationMs(*timeline);
	startMs = timeline ? m_TimelinePanel.cursorMs : 0u;

	if (startMs >= parentDuration)
	{
		status = "Move the cursor before the Parent end or extend its full lifetime.";
		return false;
	}

	ownerId = timeline ? timeline->strPatternId : folder->strFolderId;
	durationMs = (std::min)(Pattern_DurationMs(*source), parentDuration - startMs);
	status.clear();

	return true;
}

// 선택 패턴에 붙일 수 있는 자원을 표시하고 추가 요청을 현재 타임라인에 전달한다.
void CKoukuSaydonActionWorkbench::Render_PatternResources()
{
	ImGui::SeparatorText("Pattern Resources");

	const auto* target = m_ePatternSelection == KOUKU_PATTERN_SELECTION::PATTERN
							 ? Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId)
							 : nullptr;
	const auto* folder = m_ePatternSelection == KOUKU_PATTERN_SELECTION::FOLDER
							 ? Find_Folder(m_DraftEditor.Read(), m_strSelectedFolderId)
							 : nullptr;

	ImGui::TextWrapped(
		"Append target: %s",
		target ? target->strDisplayName.c_str()
			   : (folder ? folder->strDisplayName.c_str() : "Select a Parent in Composition Actions"));
	ImGui::TextWrapped("Selecting a source here keeps the current timeline, cursor and preview.");

	if (ImGui::BeginChild("##KoukuPatternResourceList", ImVec2(0.f, 360.f), ImGuiChildFlags_Borders))
	{
		Render_PatternTree(true);
	}

	ImGui::EndChild();

	const auto* source = Find_Pattern(m_DraftEditor.Read(), m_strAppendPatternId);
	ImGui::TextWrapped("Source: %s", source ? source->strDisplayName.c_str() : "None");
	string ownerId, reason;
	uint32_t startMs = 0u, durationMs = 0u;
	const bool canAppend = Resolve_PatternResourceAppend(ownerId, startMs, durationMs, reason);
	ImGui::BeginDisabled(!canAppend);

	const auto* appendParent = Find_Pattern(m_DraftEditor.Read(), ownerId);
	const bool sequentialAppend =
		!appendParent || appendParent->bPlayChildrenSequentially || Is_ParentForFirstSequentialAppend(*appendParent);
	const bool append =
		ImGui::Button(sequentialAppend ? "Append complete Pattern after children" : "Append Pattern at Cursor");

	ImGui::EndDisabled();

	if (source)
	{
		ImGui::Text("Source lifetime: %u ms", Pattern_DurationMs(*source));
	}

	if (canAppend)
	{
		ImGui::Text("Start %u ms | window %u ms | end %u ms", startMs, durationMs, startMs + durationMs);

		// 판단 1. 목적 패턴에 실제로 들어갈 시작 ms와 길이를 계산해 추가 버튼을 연다. 버튼에 표시한 허용 구간과 실제
		// 추가 명령에 넘기는 구간이 일치한다.
		if (sequentialAppend)
		{
			ImGui::TextWrapped(
				"Start follows the cursor, prefix and children. The full source extends the Parent to this end.");
			ImGui::TextWrapped("Play previews the authored child timeline. Play Pattern runs the server sequence.");
		}

		if (durationMs < Pattern_DurationMs(*source))
		{
			ImGui::TextWrapped(
				"The source is longer than the remaining Parent lifetime. Extend the Parent lifetime to include the complete source.");
		}
	}
	else
	{
		ImGui::TextWrapped("%s", reason.c_str());
	}

	ImGui::TextWrapped("%s", m_strStatus.c_str());

	if (append && canAppend)
	{
		const string sourceId = m_strAppendPatternId;
		string status;
		(void)Append_PatternBox(ownerId, sourceId, startMs, durationMs, status);
		return;
	}
}

// draft 세대가 바뀌면 전체 Gate/Folder/Bundle/Pattern 관계를 표시 행으로 다시 만든다.
// 선택과 필터는 캐시 key가 아니며, 이 화면용 값 복사본이 문서 소유권이나 stable ID를 대신하지 않는다.
void CKoukuSaydonActionWorkbench::Rebuild_PatternTreeView()
{
	if (m_iPatternTreeViewGeneration == Get_DraftGeneration())
	{
		return;
	}

	// Engine::CProfilerScope rebuildScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.PatternTree.Rebuild");
	// 화면에 여러 번 등장하는 같은 Pattern도 별도 표시 행을 가진다. 문서 포인터 대신 label·stable ID 사본을 저장해 다음 프레임의 클릭을 다시 해석한다.
	vector<PATTERN_TREE_GATE> view;
	const auto append = [&](PATTERN_TREE_LEAVES& leaves,
							const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern,
							const string& patternId,
							const string& widgetId,
							const string_view gate)
	{
		PATTERN_TREE_LEAF row;
		row.patternId = patternId;
		row.exists = pattern != nullptr;
		row.matchesGate = pattern && pattern->strGateId == gate;
		row.label = (pattern ? pattern->strDisplayName + " [" +
								   Actor_Label(pattern->strActorProfileId, pattern->strGateId) + "]"
							 : patternId + " [Missing]") +
					"##" + widgetId;
		leaves.hasMultilineLabel |= row.label.find('\n') != string::npos;
		leaves.rows.push_back(std::move(row));
	};

	// 판단 1. folderView.bundles에 넣을 값은 {"GATE1", "GATE2", "GATE3", "BINGO"}의 각 항목에서 가져온다.
	for (const auto* visibleGate : {"GATE1", "GATE2", "GATE3", "BINGO"})
	{
		PATTERN_TREE_GATE gate;
		gate.id = visibleGate;
		gate.label = string(Gate_Label(visibleGate)) + "##" + visibleGate;

		// 판단 1-1. folderView.bundles에 넣을 값은 m_DraftEditor.Read().Folders의 각 항목에서 가져온다.
		for (const auto& folder : m_DraftEditor.Read().Folders)
		{
			// 판단 1-1-1. 이번 순회의 ID 기준은 visibleGate이다. folder.strGateId 값이 다르면 이 항목을 건너뛴다.
			if (folder.strGateId != visibleGate)
			{
				continue;
			}

			PATTERN_TREE_FOLDER folderView;
			folderView.id = folder.strFolderId;
			folderView.label = folder.strDisplayName + " [Parent]##" + folder.strFolderId;
			folderView.timelinePatternId = folder.strTimelinePatternId;

			// 판단 1-1-2. folderView.bundles에 넣을 값은 m_DraftEditor.Read().Bundles의 각 항목에서 가져온다.
			for (const auto& bundle : m_DraftEditor.Read().Bundles)
			{
				// 판단 1-1-2-1. 이번 순회의 ID 기준은 folder이다. bundle.strFolderId 값이 다르면 이 항목을 건너뛴다.
				if (bundle.strFolderId != folder.strFolderId || bundle.strGateId != visibleGate)
				{
					continue;
				}

				PATTERN_TREE_BUNDLE bundleView;
				bundleView.id = bundle.strBundleId;
				bundleView.label = bundle.strDisplayName + " [Bundle]##" + bundle.strBundleId;

				for (const auto& member : bundle.Members)
				{
					append(
						bundleView.leaves,
						Find_Pattern(m_DraftEditor.Read(), member.strPatternId),
						member.strPatternId,
						member.strMemberId,
						visibleGate);
				}

				folderView.bundles.push_back(std::move(bundleView));
			}

			for (const auto& pattern : m_DraftEditor.Read().Patterns)
			{
				if (pattern.strFolderId == folder.strFolderId && pattern.strPatternId != folder.strTimelinePatternId &&
					pattern.strGateId == visibleGate)
				{
					append(folderView.leaves, &pattern, pattern.strPatternId, pattern.strPatternId, visibleGate);
				}
			}

			gate.folders.push_back(std::move(folderView));
		}

		for (const auto& pattern : m_DraftEditor.Read().Patterns)
		{
			const auto* parent = Find_Folder(m_DraftEditor.Read(), pattern.strFolderId);

			// 판단 1-2. 이번 순회의 ID 기준은 visibleGate이다. pattern.strGateId 값이 다르면 이 항목을 건너뛴다.
			if (pattern.strGateId != visibleGate || (parent && parent->strGateId == pattern.strGateId))
			{
				continue;
			}

			const bool linked = std::any_of(
				m_DraftEditor.Read().Bundles.begin(),
				m_DraftEditor.Read().Bundles.end(),
				[&](const auto& bundle)
				{
					const auto* folder = Find_Folder(m_DraftEditor.Read(), bundle.strFolderId);

					return bundle.strGateId == visibleGate && folder && folder->strGateId == visibleGate &&
						   std::any_of(
							   bundle.Members.begin(),
							   bundle.Members.end(),
							   [&](const auto& member)
							   {
								   return member.strPatternId == pattern.strPatternId;
							   });
				});

			if (!linked)
			{
				append(gate.leaves, &pattern, pattern.strPatternId, pattern.strPatternId, visibleGate);
			}
		}

		view.push_back(std::move(gate));
	}

	m_PatternTreeView = std::move(view);
	m_iPatternTreeViewGeneration = Get_DraftGeneration();
}

// 현재 draft generation의 stable resource ID를 행 index로 찾는 캐시다. 캐시가 반환하는 포인터는 다음 문서 교체 전까지만 차용한다.
// 직접 호출 · CKoukuSaydonActionWorkbench::Build_CompositionTimeline(KoukuSaydonActionWorkbench_Timeline.cpp)
const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE* CKoukuSaydonActionWorkbench::
	Find_DraftPresentationResource(const string& resourceId)
{
	if (m_iDraftPresentationIndexGeneration != Get_DraftGeneration())
	{
		// 판단 1. Engine::CProfilerScope indexScope(
		// CGameInstance::Get().Get_Profiler(), "ImGui.Composition.PresentationIndex.Rebuild");
		// 본문 vector는 문서의 값과 순서를 소유하고 이 map은 ID→index만 소유한다. 문서 세대가 바뀌면 index를 재구축해 예전 vector 위치를 새 행으로 착각하지 않는다.
		m_DraftPresentationResourceIndices.clear();
		m_DraftPresentationResourceIndices.reserve(m_DraftEditor.Read().PresentationResources.size());

		for (size_t i = 0u; i < m_DraftEditor.Read().PresentationResources.size(); ++i)
		{
			m_DraftPresentationResourceIndices.emplace(m_DraftEditor.Read().PresentationResources[i].strResourceId, i);
		}

		m_iDraftPresentationIndexGeneration = Get_DraftGeneration();
	}

	const auto found = m_DraftPresentationResourceIndices.find(resourceId);

	return found == m_DraftPresentationResourceIndices.end()
			   ? nullptr
			   : &m_DraftEditor.Read().PresentationResources[found->second];
}

// generation 기반 트리 행에 화면 선택/filter를 적용한다. 항목 선택/삭제/추가 명령은 stable ID로 해당 편집 함수에 전달한다.
// 호출 위치 · CKoukuSaydonActionWorkbench::Render_PatternResources
void CKoukuSaydonActionWorkbench::Render_PatternTree(const bool_t resourcePicker)
{
	// Engine::CProfilerScope treeScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.PatternTree");
	Rebuild_PatternTreeView();
	ImGui::PushID(resourcePicker ? "PatternResourceTree" : "PatternEditorTree");
	ImGui::SeparatorText("Pattern Tree");

	const auto& selectedId = resourcePicker ? m_strAppendPatternId : m_strSelectedPatternId;
	const auto selectPattern = [&](const string& patternId, const string& bundleId)
	{
		if (resourcePicker)
		{
			m_strAppendPatternId = patternId;
			return;
		}

		m_strBundleReturnId = bundleId;
		m_strCreateBundleId = bundleId;
		string status;
		(void)Select_PatternById(patternId, status);
	};
	const auto drawLeaves = [&](const PATTERN_TREE_LEAVES& leaves, const string& bundleId)
	{
		const auto drawRow = [&](const PATTERN_TREE_LEAF& row)
		{
			const bool highlight =
				!resourcePicker && !bundleId.empty() && row.exists && !m_strModelViewProfile.empty() && row.matchesGate;

			if (highlight)
			{
				ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(.45f, .85f, 1.f, 1.f));
			}

			if (ImGui::Selectable(row.label.c_str(), selectedId == row.patternId))
			{
				selectPattern(row.patternId, bundleId);
			}

			if (!resourcePicker && row.exists)
			{
				Render_PatternDeleteContext(row.patternId);
			}

			if (highlight)
			{
				ImGui::PopStyleColor();
			}
		};

		// 판단 1. 스크롤 후에도 열린 context menu가 원래 widget/ID를 유지하게 한다.
		// 행 높이가 다른 label이므로 고정 높이를 가정하는 list clipper를 쓰지 않는다.
		if (leaves.hasMultilineLabel ||
			ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
		{
			for (const auto& row : leaves.rows)
			{
				drawRow(row);
			}

			return;
		}

		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(leaves.rows.size()), ImGui::GetTextLineHeightWithSpacing());

		while (clipper.Step())
		{
			for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
			{
				drawRow(leaves.rows[i]);
			}
		}
	};

	for (const auto& gate : m_PatternTreeView)
	{
		// 판단 2. m_strSelectedGateId와 gate.id가 일치하는 항목만 대상으로 삼기 위해 나머지는 이번 순회에서 건너뛴다.
		if (!resourcePicker && m_bSequenceWorkspace && m_strSelectedGateId != gate.id)
		{
			continue;
		}

		const bool gateOpen = ImGui::TreeNodeEx(
			gate.label.c_str(),
			ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow |
				(!resourcePicker && m_ePatternSelection == KOUKU_PATTERN_SELECTION::GATE &&
						 m_strSelectedGateId == gate.id
					 ? ImGuiTreeNodeFlags_Selected
					 : 0));

		// 판단 3. 화면을 갱신할 때마다 명령이 반복되지 않도록 클릭이 들어온 시점에만 Select_Hierarchy을 호출한다.
		if (!resourcePicker && ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
		{
			Select_Hierarchy(KOUKU_PATTERN_SELECTION::GATE, gate.id);
		}

		if (!gateOpen)
		{
			continue;
		}

		if (!resourcePicker && !m_bSequenceWorkspace && gate.id == "BINGO" && Find_BingoFlow(m_DraftEditor.Read()))
		{
			// 판단 4. ‘Bingo Complete [Parent]’에 선택 입력이 들어온 프레임에만 Select_BingoParent을 호출한다.
			if (ImGui::Selectable(
					"Bingo Complete [Parent]##BingoFlowRoot",
					m_ePatternSelection == KOUKU_PATTERN_SELECTION::BINGO_PARENT))
			{
				string status;
				(void)Select_BingoParent(status);
			}

			if (!ImGui::TreeNode("Authored Patterns##BingoInventory"))
			{
				ImGui::TreePop();
				continue;
			}
		}

		for (const auto& folder : gate.folders)
		{
			const auto flags =
				ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen |
				(!resourcePicker &&
						 ((m_ePatternSelection == KOUKU_PATTERN_SELECTION::FOLDER &&
						   m_strSelectedFolderId == folder.id) ||
						  (!folder.timelinePatternId.empty() && m_strSelectedPatternId == folder.timelinePatternId))
					 ? ImGuiTreeNodeFlags_Selected
					 : 0);
			const bool open = ImGui::TreeNodeEx(folder.label.c_str(), flags);

			if (!resourcePicker && ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
			{
				Select_Hierarchy(KOUKU_PATTERN_SELECTION::FOLDER, folder.id);
			}

			if (!open)
			{
				continue;
			}

			for (const auto& bundle : folder.bundles)
			{
				const bool childOpen = ImGui::TreeNodeEx(
					bundle.label.c_str(),
					ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen |
						(!resourcePicker && m_ePatternSelection == KOUKU_PATTERN_SELECTION::BUNDLE &&
								 m_strSelectedBundleId == bundle.id
							 ? ImGuiTreeNodeFlags_Selected
							 : 0));

				if (!resourcePicker && ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
				{
					Select_Hierarchy(KOUKU_PATTERN_SELECTION::BUNDLE, bundle.id);
				}

				if (childOpen)
				{
					drawLeaves(bundle.leaves, bundle.id);
					ImGui::TreePop();
				}
			}

			drawLeaves(folder.leaves, {});
			ImGui::TreePop();
		}

		drawLeaves(gate.leaves, {});

		if (!resourcePicker && !m_bSequenceWorkspace && gate.id == "BINGO" && Find_BingoFlow(m_DraftEditor.Read()))
		{
			ImGui::TreePop();
		}

		ImGui::TreePop();
	}

	ImGui::PopID();
}

// 편집기에서 패턴 목록과 자원을 함께 표시하고 새 패턴 생성 요청을 받는다.
void CKoukuSaydonActionWorkbench::Render_PatternsAndResources()
{
	// Engine::CProfilerScope paneScope(CGameInstance::Get().Get_Profiler(), "ImGui.Composition.Patterns");
	ImGui::SeparatorText(m_bSequenceWorkspace ? "Sequences by Gate" : "Boss Actions");
	ImGui::BeginDisabled(Is_PublishRunning() || Is_Dirty());

	// 판단 1. ‘Reload Patterns’에 선택 입력이 들어온 프레임에만 Reload을 호출한다.
	if (ImGui::Button("Reload Patterns"))
	{
		string status;
		(void)Reload(status);
	}

	ImGui::EndDisabled();

	if (!Has_Composition())
	{
		ImGui::TextWrapped("Patterns could not load: %s", m_strStatus.c_str());
		return;
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(Is_PublishRunning() || !Has_Composition() || !Is_Dirty());

	if (ImGui::Button("Save##PatternsByGate"))
	{
		string status;
		(void)Save(status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextUnformatted(Is_Dirty() ? "Unsaved changes" : "Saved");

	// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip(
			"%s",
			m_bSequenceWorkspace
				? "Save stores all sequences in this independent workspace."
				: "Save stores changes across all gates, parents, bundles and patterns. Publish All Patterns synchronizes F1 separately.");
	}

	if (m_bSequenceWorkspace && ImGui::BeginCombo("Gate##Composition", Gate_Label(m_strSelectedGateId)))
	{
		for (const auto* gate : {"GATE1", "GATE2", "GATE3", "BINGO"})
		{
			if (ImGui::Selectable(Gate_Label(gate), m_strSelectedGateId == gate))
			{
				Select_Hierarchy(KOUKU_PATTERN_SELECTION::GATE, gate);
			}
		}

		ImGui::EndCombo();
	}

	if (m_bSequenceWorkspace &&
		ImGui::BeginCombo(
			"Model View",
			m_strModelViewProfile.empty() ? "All" : Actor_Label(m_strModelViewProfile, m_strSelectedGateId)))
	{
		string status;

		if (ImGui::Selectable("All", m_strModelViewProfile.empty()))
		{
			(void)Select_ActorProfile({}, status);
		}

		for (const auto* actor : ACTOR_PROFILES)
		{
			if (!CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(m_strSelectedGateId, actor).empty() &&
				ImGui::Selectable(Actor_Label(actor, m_strSelectedGateId), m_strModelViewProfile == actor))
			{
				(void)Select_ActorProfile(actor, status);
			}
		}

		ImGui::EndCombo();
	}

	ImGui::BeginDisabled(
		Is_PublishRunning() || m_ePatternSelection != KOUKU_PATTERN_SELECTION::PATTERN ||
		!Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId));

	if (ImGui::Button(m_bSequenceWorkspace ? "Delete Selected Sequence..." : "Delete Selected Pattern..."))
	{
		Request_PatternDelete(m_strSelectedPatternId);
	}

	ImGui::EndDisabled();

	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip(
			"%s",
			Is_PublishRunning() ? "Wait for publication to finish before deleting a Pattern."
			: (m_ePatternSelection != KOUKU_PATTERN_SELECTION::PATTERN ||
			   !Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId))
				? "Select an individual Pattern in the tree. A Gate or Bundle selection does not select a Pattern for deletion."
				: "Review the selected Pattern and the links removed with it. Save stores the deletion.");
	}

	if (ImGui::BeginChild("##KoukuPatternList", ImVec2(0.f, 480.f), ImGuiChildFlags_Borders))
	{
		Render_PatternTree(false);
	}

	ImGui::EndChild();

	if (m_ePatternSelection == KOUKU_PATTERN_SELECTION::PATTERN)
	{
		if (const auto* item = Find_Pattern(m_DraftEditor.Read(), m_strSelectedPatternId);
			item && item->strLoadError.empty())
		{
			if (Render_RenameControl(RENAME_TARGET::PATTERN, item->strPatternId, item->strDisplayName))
			{
				return;
			}
		}
	}
	else if (m_ePatternSelection == KOUKU_PATTERN_SELECTION::FOLDER)
	{
		if (const auto* item = Find_Folder(m_DraftEditor.Read(), m_strSelectedFolderId);
			item && item->strLoadError.empty())
		{
			if (Render_RenameControl(RENAME_TARGET::FOLDER, item->strFolderId, item->strDisplayName))
			{
				return;
			}
		}
	}
	else if (m_ePatternSelection == KOUKU_PATTERN_SELECTION::BUNDLE)
	{
		if (const auto* item = Find_Bundle(m_DraftEditor.Read(), m_strSelectedBundleId);
			item && item->strLoadError.empty())
		{
			if (Render_RenameControl(RENAME_TARGET::BUNDLE, item->strBundleId, item->strDisplayName))
			{
				return;
			}
		}
	}

	if (!m_bSequenceWorkspace)
	{
		ImGui::BeginDisabled(
			Is_PublishRunning() || !Has_Composition() || Is_Dirty() || !m_DraftEditor.Source().Is_Fresh());

		if (ImGui::Button("Publish All Patterns##PatternList"))
		{
			string status;
			(void)Publish_AllPatterns(status);
		}

		ImGui::EndDisabled();
		ImGui::SameLine();

		if (Render_AppendPatternButton())
		{
			return;
		}

		ImGui::TextWrapped(
			"Publishes every saved Parent, Bundle and Pattern across all gates. Unavailable items stay in the F1 tree with a reason; no individual publish selection is needed.");

		if (Is_Dirty())
		{
			ImGui::TextDisabled("Save changes before Publish All Patterns.");
		}

		ImGui::TextDisabled(
			"Play Pattern runs the current applied draft, including newly created Patterns, without Save or Publish. Stop an active replay before testing updated values.");
	}

	ImGui::SeparatorText("Create Parent");
	ImGui::InputTextWithHint("##NewFolder", "Parent name", m_NewFolderName, std::size(m_NewFolderName));
	ImGui::BeginDisabled(!Has_Composition() || m_NewFolderName[0] == '\0');

	if (ImGui::Button("Create Parent"))
	{
		(void)Create_Hierarchy(false);
	}

	ImGui::EndDisabled();
	ImGui::InputTextWithHint("##NewBundle", "Playback bundle name", m_NewBundleName, std::size(m_NewBundleName));
	ImGui::BeginDisabled(!Find_Folder(m_DraftEditor.Read(), m_strSelectedFolderId) || m_NewBundleName[0] == '\0');

	if (ImGui::Button("Create Bundle"))
	{
		(void)Create_Hierarchy(true);
	}

	ImGui::EndDisabled();
	ImGui::SeparatorText(m_bSequenceWorkspace ? "Create Sequence" : "Create Pattern");
	ImGui::InputTextWithHint(
		"##NewKoukuPattern",
		m_bSequenceWorkspace ? "Sequence display name" : "Pattern display name",
		m_NewPatternName,
		std::size(m_NewPatternName));

	if (ImGui::BeginCombo("Target Boss", Actor_Label(m_strCreateActorProfileId, m_strSelectedGateId)))
	{
		for (const auto* actor : ACTOR_PROFILES)
		{
			if (!CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(m_strSelectedGateId, actor).empty() &&
				ImGui::Selectable(Actor_Label(actor, m_strSelectedGateId), m_strCreateActorProfileId == actor))
			{
				m_strCreateActorProfileId = actor;
			}
		}

		ImGui::EndCombo();
	}

	const auto* parent = Find_Folder(m_DraftEditor.Read(), m_strCreateFolderId);

	if (ImGui::BeginCombo(
			"Parent##CreatePattern",
			parent ? parent->strDisplayName.c_str()
				   : (m_strCreateFolderId.empty() ? "None (Gate root)" : "Missing Parent")))
	{
		string status;

		if (ImGui::Selectable("None (Gate root)", m_strCreateFolderId.empty()))
		{
			(void)Set_PatternCreationDestination({}, {}, status);
		}

		for (const auto& folder : m_DraftEditor.Read().Folders)
		{
			if (folder.strGateId == m_strSelectedGateId && folder.strLoadError.empty() &&
				ImGui::Selectable(
					(folder.strDisplayName + "##" + folder.strFolderId).c_str(),
					folder.strFolderId == m_strCreateFolderId))
			{
				(void)Set_PatternCreationDestination(folder.strFolderId, {}, status);
			}
		}

		ImGui::EndCombo();
	}

	const auto* destination = Find_Bundle(m_DraftEditor.Read(), m_strCreateBundleId);

	if (ImGui::BeginCombo("Bundle", destination ? destination->strDisplayName.c_str() : "None (Independent)"))
	{
		string status;

		if (ImGui::Selectable("None (Independent)", m_strCreateBundleId.empty()))
		{
			(void)Set_PatternCreationDestination(m_strCreateFolderId, {}, status);
		}

		for (const auto& bundle : m_DraftEditor.Read().Bundles)
		{
			if (bundle.strGateId == m_strSelectedGateId && bundle.strFolderId == m_strCreateFolderId &&
				bundle.strLoadError.empty() &&
				ImGui::Selectable(
					(bundle.strDisplayName + "##" + bundle.strBundleId).c_str(),
					bundle.strBundleId == m_strCreateBundleId))
			{
				(void)Set_PatternCreationDestination(m_strCreateFolderId, bundle.strBundleId, status);
			}
		}

		ImGui::EndCombo();
	}

	parent = Find_Folder(m_DraftEditor.Read(), m_strCreateFolderId);
	destination = Find_Bundle(m_DraftEditor.Read(), m_strCreateBundleId);
	ImGui::TextWrapped(
		"Destination: %s / %s / %s",
		Gate_Label(m_strSelectedGateId),
		parent ? parent->strDisplayName.c_str() : "Gate root",
		destination ? destination->strDisplayName.c_str()
					: (m_bSequenceWorkspace ? "Independent Sequence" : "Independent Pattern"));
	ImGui::Combo(
		"Category##CreatePattern",
		&m_iNewPatternCategory,
		PATTERN_CATEGORIES.data(),
		static_cast<int>(PATTERN_CATEGORIES.size()));
	ImGui::BeginDisabled(!Has_Composition() || m_NewPatternName[0] == '\0');

	if (ImGui::Button(m_bSequenceWorkspace ? "Create Sequence###Create Pattern" : "Create Pattern"))
	{
		string id, status;

		if (Create_Pattern(m_NewPatternName, PATTERN_CATEGORIES[m_iNewPatternCategory], id, status))
		{
			m_NewPatternName[0] = '\0';
		}
	}

	ImGui::EndDisabled();
}

// Bundle의 member 시간과 공통 표현 행을 그린다. Bundle은 frame 시작에 값 복사하여 편집 뒤에도 순회할 수 있게 하고, 각 member의 Pattern은 필요한 순서에서 현재 draft로 다시 조회한다.
void CKoukuSaydonActionWorkbench::Render_BundleTimeline()
{
	const auto* selected = Find_Bundle(m_DraftEditor.Read(), m_strSelectedBundleId);

	if (!selected)
	{
		ImGui::TextDisabled("The selected bundle is unavailable.");
		return;
	}

	const auto bundle = *selected;
	ImGui::BeginDisabled(Is_PublishRunning() || !Has_Composition() || !Is_Dirty());

	// 판단 1. ‘Save’에 선택 입력이 들어온 프레임에만 Save을 호출한다.
	if (ImGui::Button("Save##BundleSequence"))
	{
		string status;
		(void)Save(status);
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	Render_BundleTransport();

	const auto duration = Bundle_DurationMs(m_DraftEditor.Read(), bundle);
	ImGui::SliderFloat("Zoom##BundleSequence", &m_TimelinePanel.pixelsPerSecond, 1.f, 500.f, "%.1f px/s");
	ImGui::SameLine();

	if (ImGui::Button("Fit##Bundle"))
	{
		m_TimelinePanel.fitRequested = true;
	}

	const float labelWidth = 230.f;

	if (m_TimelinePanel.fitRequested && duration > 0)
	{
		m_TimelinePanel.pixelsPerSecond =
			(std::clamp)((ImGui::GetContentRegionAvail().x - labelWidth - 20.f) * 1000.f / duration, 1.f, 500.f);
		m_TimelinePanel.fitRequested = false;
	}

	const float width = (std::max)(ImGui::GetContentRegionAvail().x - labelWidth - 20.f,
								   (std::max)(duration, 1000u) * m_TimelinePanel.pixelsPerSecond / 1000.f);
	const bool active = m_PreviewPanel.playback.bPlaying && m_PreviewPanel.playback.strPatternId == bundle.strBundleId;

	if (ImGui::BeginChild(
			"##BundleTimeline",
			ImVec2(0, 0),
			ImGuiChildFlags_Borders,
			ImGuiWindowFlags_HorizontalScrollbar))
	{
		const auto origin = ImGui::GetCursorScreenPos();
		const float timeX = origin.x + labelWidth;
		auto* draw = ImGui::GetWindowDrawList();
		ImGui::SetCursorScreenPos(ImVec2(timeX, origin.y));
		ImGui::InvisibleButton("##BundleRuler", ImVec2(width, 24));

		if (ImGui::IsItemActive() || ImGui::IsItemDeactivated())
		{
			m_TimelinePanel.cursorMs = static_cast<uint32_t>(
				(std::clamp)((ImGui::GetIO().MousePos.x - timeX) * 1000.f / m_TimelinePanel.pixelsPerSecond,
							 0.f,
							 float(duration)));
			(void)Request_BundleScrub(m_TimelinePanel.cursorMs);
		}

		const uint32_t step = m_TimelinePanel.pixelsPerSecond < 30.f ? 5000u : 1000u;

		for (uint32_t tick = 0; tick <= (std::max)(duration, 1000u); tick += step)
		{
			const float x = timeX + tick * m_TimelinePanel.pixelsPerSecond / 1000.f;
			draw->AddText(
				ImVec2(x + 2, origin.y + 2),
				IM_COL32(185, 195, 210, 255),
				(std::to_string(tick) + " ms").c_str());
		}

		float y = origin.y + 28;

		for (const auto& member : bundle.Members)
		{
			const auto* pattern = Find_Pattern(m_DraftEditor.Read(), member.strPatternId);
			const auto name = pattern ? pattern->strDisplayName : member.strPatternId + " [Missing]";
			ImGui::PushID(member.strMemberId.c_str());
			ImGui::SetCursorScreenPos(ImVec2(origin.x, y));

			if (ImGui::Selectable(
					name.c_str(),
					false,
					ImGuiSelectableFlags_AllowDoubleClick,
					ImVec2(labelWidth - 5, 24)) &&
				ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && pattern)
			{
				m_strBundleReturnId = bundle.strBundleId;
				string status;
				(void)Select_PatternById(member.strPatternId, status);
			}

			const float start = timeX + member.iStartOffsetMs * m_TimelinePanel.pixelsPerSecond / 1000.f;
			const float span =
				(std::max)(6.f,
						   (pattern ? Pattern_DurationMs(*pattern) : 0u) * m_TimelinePanel.pixelsPerSecond / 1000.f);

			draw->AddRectFilled(ImVec2(timeX, y), ImVec2(timeX + width, y + 24), IM_COL32(29, 35, 43, 255));

			const auto rect = CompositionTimeline::BOX_RECT::From_Size({start, y + 2}, {span, 20});
			CompositionTimeline::Render_Box(
				draw,
				rect,
				pattern ? IM_COL32(60, 120, 177, 255) : IM_COL32(160, 60, 60, 255),
				false,
				nullptr,
				false,
				false,
				CompositionTimeline::BOX_DISPLAY::OFFSET_BAR);
			CompositionTimeline::Register_Box("##MemberBar", rect.min, {span, 20});

			// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"%s\nStart %u ms. Double-click to edit child. Drag to move start.",
					member.strPatternId.c_str(),
					member.iStartOffsetMs);
			}

			if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && pattern)
			{
				m_strBundleReturnId = bundle.strBundleId;
				string status;
				(void)Select_PatternById(member.strPatternId, status);
			}

			if (ImGui::IsItemActivated())
			{
				m_strBundleDragMemberId = member.strMemberId;
				m_TimelinePanel.dragOriginOffsetMs = member.iStartOffsetMs;
			}

			if (ImGui::IsItemDeactivated() && m_strBundleDragMemberId == member.strMemberId)
			{
				const auto delta =
					ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x * 1000.f / m_TimelinePanel.pixelsPerSecond;
				auto candidate = m_DraftEditor.Read();
				auto* edit = Find_Bundle(candidate, bundle.strBundleId);

				if (edit)
				{
					for (auto& m : edit->Members)
					{
						if (m.strMemberId == member.strMemberId)
						{
							m.iStartOffsetMs =
								static_cast<uint32_t>((std::clamp)(m_TimelinePanel.dragOriginOffsetMs + delta,
																   0.f,
																   float(MAX_EDITOR_TIME_MS)));
						}
					}
				}

				if (edit && delta != 0)
				{
					edit->strAuthoringStatus = "DRAFT";
					string status;
					(void)Commit_Candidate(std::move(candidate), "Changed bundle start offset.", status);
				}

				m_strBundleDragMemberId.clear();
			}

			ImGui::PopID();
			y += 28;
		}

		const auto commonRow = [&](const auto& row, const char* label)
		{
			draw->AddText(ImVec2(origin.x, y + 3), IM_COL32(195, 200, 210, 255), label);

			const float x = timeX + row.iStartMs * m_TimelinePanel.pixelsPerSecond / 1000.f;
			draw->AddRectFilled(
				ImVec2(x, y + 2),
				ImVec2(x + (std::max)(6.f, row.iDurationMs * m_TimelinePanel.pixelsPerSecond / 1000.f), y + 22),
				IM_COL32(121, 83, 165, 255),
				2.f);
			y += 28;
		};

		for (const auto& row : bundle.SceneProfileOccurrences)
		{
			commonRow(row, "Scene Profile (Common)");
		}

		for (const auto& row : bundle.PresentationOccurrences)
		{
			const float rowY = y;

			commonRow(row, "Camera (Common)");

			if (const auto* resource = Find_PresentationResource(m_DraftEditor.Read(), row.strResourceId))
			{
				if (const auto* shot = Find_AuthoringCamera(resource->strAssetId); shot && shot->iBlendOutMs)
				{
					const float tailX =
						timeX + (row.iStartMs + row.iDurationMs) * m_TimelinePanel.pixelsPerSecond / 1000.f;

					draw->AddRectFilled(
						ImVec2(tailX, rowY + 5),
						ImVec2(tailX + shot->iBlendOutMs * m_TimelinePanel.pixelsPerSecond / 1000.f, rowY + 19),
						IM_COL32(121, 83, 165, 70));
					draw->AddText(ImVec2(tailX + 2, rowY + 3), IM_COL32(195, 170, 220, 255), "return");
				}
			}
		}

		const float cursorX = timeX + (active ? m_PreviewPanel.playback.iClockMs : m_TimelinePanel.cursorMs) *
										  m_TimelinePanel.pixelsPerSecond / 1000.f;

		draw->AddLine(ImVec2(cursorX, origin.y), ImVec2(cursorX, y + 8), IM_COL32(250, 190, 70, 255), 2);
		ImGui::SetCursorScreenPos(ImVec2(origin.x, y + 8));
		ImGui::Dummy(ImVec2(labelWidth + width, 4));
	}

	ImGui::EndChild();
}

// 현재 선택한 폴더·패턴 계층에 맞는 상세 항목과 선택 명령을 표시한다.
void CKoukuSaydonActionWorkbench::Render_HierarchyDetails()
{
	if (m_ePatternSelection == KOUKU_PATTERN_SELECTION::GATE)
	{
		ImGui::Text("%s", Gate_Label(m_strSelectedGateId));
		ImGui::TextWrapped("Create a parent and playback bundle, or create an independent Pattern.");
		return;
	}

	const auto* folder = Find_Folder(m_DraftEditor.Read(), m_strSelectedFolderId);
	const auto* bundlePtr = Find_Bundle(m_DraftEditor.Read(), m_strSelectedBundleId);
	const bool isBundle = m_ePatternSelection == KOUKU_PATTERN_SELECTION::BUNDLE;

	if ((isBundle && !bundlePtr) || (!isBundle && !folder))
	{
		ImGui::TextDisabled("Selection is no longer in the document.");
		return;
	}

	const auto id = isBundle ? bundlePtr->strBundleId : folder->strFolderId;
	const auto error = isBundle ? bundlePtr->strLoadError : folder->strLoadError;
	ImGui::SeparatorText(isBundle ? "Playback Bundle" : "Parent Folder");
	ImGui::TextWrapped("%s | %s", Gate_Label(m_strSelectedGateId), id.c_str());

	if (!error.empty())
	{
		ImGui::TextWrapped("%s", error.c_str());
		ImGui::TextDisabled("Original JSON preserved. Repair and Reload.");
		return;
	}

	// 판단 1. ‘Display Name’의 값이 실제로 바뀐 경우에만 Commit_Candidate을 호출한다.
	if (ImGui::InputText(
			"Display Name##Hierarchy",
			m_HierarchyName,
			std::size(m_HierarchyName),
			ImGuiInputTextFlags_EnterReturnsTrue))
	{
		auto candidate = m_DraftEditor.Read();

		if (isBundle)
		{
			Find_Bundle(candidate, id)->strDisplayName = m_HierarchyName;
		}
		else
		{
			Find_Folder(candidate, id)->strDisplayName = m_HierarchyName;
		}

		string status;
		(void)Commit_Candidate(std::move(candidate), "Renamed hierarchy item.", status);
		return;
	}

	if (!isBundle)
	{
		ImGui::TextWrapped("Add a timeline to keep common rows running while complete child Patterns play.");

		if (ImGui::Button(folder->strTimelinePatternId.empty() ? "Create Parent Timeline" : "Open Parent Timeline"))
		{
			string status;
			(void)Create_ParentTimeline(id, status);
			return;
		}

		bool hasChildren = false;

		// 판단 2. m_DraftEditor.Read().Bundles에서 id에 대응하는 항목을 찾기 위해 bundle를 하나씩 대조한다.
		for (const auto& bundle : m_DraftEditor.Read().Bundles)
		{
			if (bundle.strFolderId == id)
			{
				hasChildren = true;

				if (ImGui::Selectable((bundle.strDisplayName + "##Detail" + bundle.strBundleId).c_str()))
				{
					Select_Hierarchy(KOUKU_PATTERN_SELECTION::BUNDLE, bundle.strBundleId);
					return;
				}
			}
		}

		for (const auto& pattern : m_DraftEditor.Read().Patterns)
		{
			if (pattern.strFolderId == id)
			{
				hasChildren = true;

				if (ImGui::Selectable((pattern.strDisplayName + " [Pattern]##Detail" + pattern.strPatternId).c_str()))
				{
					m_strBundleReturnId.clear();
					string status;
					(void)Select_PatternById(pattern.strPatternId, status);
					return;
				}
			}
		}

		ImGui::BeginDisabled(hasChildren);

		if (ImGui::Button("Delete Empty Parent"))
		{
			auto candidate = m_DraftEditor.Read();
			std::erase_if(
				candidate.Folders,
				[&](const auto& item)
				{
					return item.strFolderId == id;
				});
			string status;

			if (Commit_Candidate(std::move(candidate), "Deleted empty parent.", status))
			{
				Select_Hierarchy(KOUKU_PATTERN_SELECTION::GATE, m_strSelectedGateId);
			}
		}

		ImGui::EndDisabled();

		if (hasChildren)
		{
			ImGui::TextDisabled("Move or remove child bundles and Patterns before deleting this parent.");
		}

		return;
	}

	const auto bundle = *bundlePtr;

	if (ImGui::BeginCombo("Parent Folder", folder ? folder->strDisplayName.c_str() : "Missing"))
	{
		string destination;

		for (const auto& item : m_DraftEditor.Read().Folders)
		{
			if (item.strGateId == bundle.strGateId &&
				ImGui::Selectable(item.strDisplayName.c_str(), item.strFolderId == bundle.strFolderId))
			{
				destination = item.strFolderId;
			}
		}

		ImGui::EndCombo();

		if (!destination.empty())
		{
			auto candidate = m_DraftEditor.Read();

			Find_Bundle(candidate, id)->strFolderId = destination;
			string status;

			if (Commit_Candidate(std::move(candidate), "Moved bundle to parent.", status))
			{
				m_strSelectedFolderId = destination;

				if (m_strCreateBundleId == id)
				{
					m_strCreateFolderId = destination;
				}
			}

			return;
		}
	}

	if (!m_bSequenceWorkspace)
	{
		ImGui::TextDisabled("Publish All Patterns checks this bundle and its children together.");
	}

	ImGui::SeparatorText(m_bSequenceWorkspace ? "Connected Sequences" : "Connected Patterns");

	for (const auto& member : bundle.Members)
	{
		const auto* pattern = Find_Pattern(m_DraftEditor.Read(), member.strPatternId);
		ImGui::PushID(member.strMemberId.c_str());

		if (ImGui::Selectable(pattern ? pattern->strDisplayName.c_str() : member.strPatternId.c_str()))
		{
			m_strBundleReturnId = id;
			string status;
			(void)Select_PatternById(member.strPatternId, status);
			ImGui::PopID();
			return;
		}

		if (pattern)
		{
			ImGui::TextWrapped(
				"%s | %s",
				Actor_Label(pattern->strActorProfileId, pattern->strGateId),
				pattern->strTargetBossPlacementId.c_str());
		}
		else
		{
			ImGui::TextColored(ImVec4(1, .35f, .35f, 1), "Missing child; bundle playback is unavailable.");
		}

		int offset = static_cast<int>(member.iStartOffsetMs);

		if (ImGui::InputInt("Start ms", &offset))
		{
			auto candidate = m_DraftEditor.Read();
			auto* edit = Find_Bundle(candidate, id);

			for (auto& item : edit->Members)
			{
				if (item.strMemberId == member.strMemberId)
				{
					item.iStartOffsetMs = static_cast<uint32_t>((std::clamp)(offset, 0, int(MAX_EDITOR_TIME_MS)));
				}
			}

			edit->strAuthoringStatus = "DRAFT";
			string status;
			(void)Commit_Candidate(std::move(candidate), "Changed child start offset.", status);
			ImGui::PopID();
			return;
		}

		const auto ticks = (uint64_t(member.iStartOffsetMs) * m_DraftEditor.Read().iFixedTickHz + 999u) / 1000u;
		ImGui::TextDisabled(
			"Scheduled tick +%llu (%.2f ms)",
			static_cast<unsigned long long>(ticks),
			ticks * 1000.0 / m_DraftEditor.Read().iFixedTickHz);

		if (ImGui::SmallButton("Remove From Bundle"))
		{
			auto candidate = m_DraftEditor.Read();
			auto* edit = Find_Bundle(candidate, id);
			std::erase_if(
				edit->Members,
				[&](const auto& item)
				{
					return item.strMemberId == member.strMemberId;
				});
			edit->strAuthoringStatus = "DRAFT";
			string status;
			(void)Commit_Candidate(std::move(candidate), "Removed link; original Pattern preserved.", status);
			ImGui::PopID();
			return;
		}

		ImGui::PopID();
		ImGui::Separator();
	}

	if (ImGui::BeginCombo(
			m_bSequenceWorkspace ? "Link Existing Sequence###Link Existing Pattern" : "Link Existing Pattern",
			m_bSequenceWorkspace ? "Choose a Sequence from this Gate" : "Choose a Pattern from this Gate"))
	{
		string target;

		for (const auto& pattern : m_DraftEditor.Read().Patterns)
		{
			if (pattern.strGateId == bundle.strGateId &&
				ImGui::Selectable((pattern.strDisplayName + " [" +
								   Actor_Label(pattern.strActorProfileId, pattern.strGateId) + "]##" +
								   pattern.strPatternId)
									  .c_str()))
			{
				target = pattern.strPatternId;
			}
		}

		ImGui::EndCombo();

		if (!target.empty())
		{
			(void)Link_BundlePattern(target);
			return;
		}
	}

	Render_BundleCommonDetails();
	ImGui::BeginDisabled(
		!bundle.Members.empty() || !bundle.SceneProfileOccurrences.empty() || !bundle.PresentationOccurrences.empty());

	if (ImGui::Button("Delete Empty Bundle"))
	{
		auto candidate = m_DraftEditor.Read();
		std::erase_if(
			candidate.Bundles,
			[&](const auto& item)
			{
				return item.strBundleId == id;
			});
		string status;

		if (Commit_Candidate(std::move(candidate), "Deleted empty bundle.", status))
		{
			Select_Hierarchy(KOUKU_PATTERN_SELECTION::FOLDER, bundle.strFolderId);
		}
	}

	ImGui::EndDisabled();
}

// 번들의 공통 속성과 연출 박스를 추가하는 편집 항목을 그린다.
void CKoukuSaydonActionWorkbench::Render_BundleCommonDetails()
{
	const auto* source = Find_Bundle(m_DraftEditor.Read(), m_strSelectedBundleId);

	if (!source)
	{
		return;
	}

	const auto bundle = *source;
	ImGui::SeparatorText("Common Scene Profile / Camera");
	ImGui::TextWrapped(
		"Common lanes run once on the bundle clock. Child global lanes must be moved here before publishing the bundle.");

	for (const auto& row : bundle.SceneProfileOccurrences)
	{
		ImGui::PushID(row.strOccurrenceId.c_str());

		const auto* resource = Find_SceneProfile(m_DraftEditor.Read(), row.strSceneProfileId);
		ImGui::TextWrapped("Scene: %s", resource ? resource->strDisplayName.c_str() : row.strSceneProfileId.c_str());
		int start = int(row.iStartMs), length = int(row.iDurationMs), blend = int(row.iBlendMs);
		bool changed = ImGui::InputInt("Start ms", &start);
		changed |= ImGui::InputInt("Duration ms", &length);
		changed |= ImGui::InputInt("Blend metadata ms", &blend);

		const bool remove = ImGui::SmallButton("Remove Scene");
		ImGui::PopID();

		if (changed || remove)
		{
			auto candidate = m_DraftEditor.Read();
			auto* edit = Find_Bundle(candidate, bundle.strBundleId);
			edit->strAuthoringStatus = "DRAFT";

			if (remove)
			{
				std::erase_if(
					edit->SceneProfileOccurrences,
					[&](const auto& item)
					{
						return item.strOccurrenceId == row.strOccurrenceId;
					});
			}
			else
			{
				for (auto& item : edit->SceneProfileOccurrences)
				{
					if (item.strOccurrenceId == row.strOccurrenceId)
					{
						item.iStartMs = (std::clamp)(start, 0, int(MAX_EDITOR_TIME_MS));
						item.iDurationMs = (std::clamp)(length, 1, int(MAX_EDITOR_TIME_MS));
						item.iBlendMs = (std::clamp)(blend, 0, int(MAX_EDITOR_TIME_MS));
					}
				}
			}

			string status;
			(void)Commit_Candidate(std::move(candidate), "Updated common Scene Profile.", status);
			return;
		}
	}

	for (const auto& row : bundle.PresentationOccurrences)
	{
		ImGui::PushID(row.strOccurrenceId.c_str());

		const auto* resource = Find_PresentationResource(m_DraftEditor.Read(), row.strResourceId);
		ImGui::TextWrapped("Camera: %s", resource ? resource->strDisplayName.c_str() : row.strResourceId.c_str());

		if (resource)
		{
			Render_CameraAuthoring(resource->strAssetId);
		}

		auto value = row;
		int start = int(row.iStartMs), length = int(row.iDurationMs);
		bool changed = ImGui::InputInt("Start ms", &start);
		changed |= ImGui::InputInt("Duration ms", &length);
		float offset[3] = {
			float(row.Transform.PositionOffset[0]),
			float(row.Transform.PositionOffset[1]),
			float(row.Transform.PositionOffset[2])};

		// 판단 1. ‘Camera offset’의 값이 실제로 바뀐 경우에만 changed에 true 값을 저장한다.
		if (ImGui::DragFloat3("Camera offset", offset, .05f))
		{
			for (int i = 0; i < 3; ++i)
			{
				value.Transform.PositionOffset[i] = offset[i];
			}

			changed = true;
		}

		const bool remove = ImGui::SmallButton("Remove Camera");
		ImGui::PopID();

		if (changed || remove)
		{
			auto candidate = m_DraftEditor.Read();
			auto* edit = Find_Bundle(candidate, bundle.strBundleId);
			edit->strAuthoringStatus = "DRAFT";

			if (remove)
			{
				std::erase_if(
					edit->PresentationOccurrences,
					[&](const auto& item)
					{
						return item.strOccurrenceId == row.strOccurrenceId;
					});
			}
			else
			{
				for (auto& item : edit->PresentationOccurrences)
				{
					if (item.strOccurrenceId == row.strOccurrenceId)
					{
						value.iStartMs = (std::clamp)(start, 0, int(MAX_EDITOR_TIME_MS));
						value.iDurationMs = (std::clamp)(length, 1, int(MAX_EDITOR_TIME_MS));
						item = value;
					}
				}
			}

			string status;
			(void)Commit_Candidate(std::move(candidate), "Updated common Camera.", status);
			return;
		}
	}

	if (ImGui::BeginCombo("Append Scene Profile", "Choose a saved resource"))
	{
		string chosen;

		for (const auto& resource : m_DraftEditor.Read().SceneProfiles)
		{
			if (ImGui::Selectable(resource.strDisplayName.c_str()))
			{
				chosen = resource.strSceneProfileId;
			}
		}

		ImGui::EndCombo();

		if (!chosen.empty())
		{
			const auto duration = Bundle_DurationMs(m_DraftEditor.Read(), bundle);
			string occurrenceId, status;
			(void)Append_SceneProfileBox(
				{},
				chosen,
				m_TimelinePanel.cursorMs,
				duration > m_TimelinePanel.cursorMs ? duration - m_TimelinePanel.cursorMs : 1000u,
				occurrenceId,
				status);
			return;
		}
	}

	if (ImGui::BeginCombo("Append Camera", "Choose a saved resource"))
	{
		string chosen;

		for (const auto& resource : m_DraftEditor.Read().PresentationResources)
		{
			if (resource.eKind == KOUKU_SAYDON_PRESENTATION_KIND::CAMERA &&
				ImGui::Selectable(resource.strDisplayName.c_str()))
			{
				chosen = resource.strResourceId;
			}
		}

		ImGui::EndCombo();

		if (!chosen.empty())
		{
			string status;
			(void)Append_PresentationBox(chosen, status);
		}
	}
}

// 명시 lifetime의 최솟값은 Stage 누적 길이와 Logic/Summon/Scene/Presentation 끝, World 시작점 다음 ms로 계산한다. 빈 일반 Pattern은 첫 Stage를 만들며 나머지 후보는 공용 검증·부모 시간 조정 경계로 보낸다.
// 직접 호출 · CKoukuSaydonActionWorkbench::Render_TimelineControls(KoukuSaydonActionWorkbench_Timeline.cpp)
bool_t CKoukuSaydonActionWorkbench::Set_PatternDuration(
	const string_view patternId, const uint32_t durationMs, string& outStatus)
{
	auto candidate = m_DraftEditor.Read();
	auto* pattern = Find_Pattern(candidate, patternId);

	// 판단 1. pattern의 멤버 Stages에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pattern || !pattern->strLoadError.empty())
	{
		outStatus = m_strStatus = "Full lifetime requires an editable Pattern.";
		return false;
	}

	if (pattern->Stages.empty() && !pattern->iDurationMs && !Find_TimelineParent(candidate, patternId))
	{
		string stageId;

		return Add_Stage(patternId, "ACTIVE", durationMs, stageId, outStatus);
	}

	uint64_t stageEndMs = 0u;

	for (const auto& stage : pattern->Stages)
	{
		stageEndMs += stage.iDurationMs;
	}

	const auto minimumMs =
		(std::
			 max)({uint64_t{1u}, stageEndMs, uint64_t(Pattern_LaneEndMs(*pattern)), uint64_t(Pattern_LogicEndMs(*pattern)), uint64_t(Pattern_SummonEndMs(*pattern))});

	if (durationMs < minimumMs || durationMs > MAX_EDITOR_TIME_MS)
	{
		outStatus = m_strStatus = "Timeline lifetime must cover the existing rows (" + std::to_string(minimumMs) +
								  "..600000 ms). Resize a Stage to change boss progression.";
		return false;
	}

	pattern->iDurationMs = durationMs;
	Mark_Draft(candidate, *pattern);

	if (!Commit_Candidate(
			std::move(candidate),
			"Updated row lifetime; Stage clocks and next-pattern timing are unchanged. Press Save.",
			outStatus))
	{
		return false;
	}

	m_TimelinePanel.fitRequested = true;

	return true;
}

NS_END
