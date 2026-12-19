// 공용 시퀀서의 행 배치·그리기·선택·드래그·사각 선택·키보드 입력을 처리하고 세션에 보낼 편집 요청을 만든다.

#include "CompositionSequencer.h"
#include "Client_StdDefines.h"
#include "CompositionModel.h"

// 눈금자·행·박스 그리기, 행 배치, 손잡이 판정의 기존 공용 알고리즘을 쓴다.
#include "CompositionTimeline.h"
#include "imgui.h"

NS_BEGIN(Client)

// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline

void CCompositionSequencer::Render(
	const char* pId,
	const COMPOSITION_TIMELINE& timeline,
	const COMPOSITION_SEQUENCER_FRAME& frame,
	ICompositionSequencerHost& host,
	vector<COMPOSITION_SEQUENCER_EDIT>& outEdits)
{
	const CompositionTimeline::ROW_METRICS metrics = CompositionTimeline::GetCompactRowMetrics();
	const float fLabelWidth = CompositionTimeline::LabelWidth;
	const float fLaneHeight = metrics.laneHeight;
	const float fBoxHeight = metrics.boxHeight;
	const float fRulerHeight = metrics.rulerHeight;
	const ImVec2 available = ImGui::GetContentRegionAvail();
	const ImGuiIO& io = ImGui::GetIO();

	// 처음 열거나 Fit을 요청한 프레임에 문서 길이를 창 폭에 맞춘다.
	if (m_bFitRequested && timeline.iDurationMs > 0u)
	{
		m_fPixelsPerSecond = CompositionTimeline::FitPixelsPerSecond(
			available.x - fLabelWidth - 24.f,
			static_cast<double>(timeline.iDurationMs));
		m_bFitRequested = false;
	}

	const float fScale = m_fPixelsPerSecond * 0.001f;

	// 최소 표시 폭(px)을 ms로 바꿔 짧은 박스도 행 배치에서 서로 겹치지 않게 한다.
	const uint64_t iMinimumBoxMs = static_cast<uint64_t>(std::ceil(CompositionTimeline::MinimumBoxWidth / fScale));

	if (Needs_Layout(timeline, iMinimumBoxMs))
	{
		Rebuild_Layout(timeline, iMinimumBoxMs);
	}

	// 이전 프레임에 시작한 드래그를 먼저 갱신해 이번 프레임의 박스를 미리보기 위치에 그린다.
	Update_Drag(timeline, frame, fScale, host, outEdits);

	const double dContentEndMs =
		static_cast<double>((std::max)(static_cast<uint64_t>(timeline.iDurationMs), m_iContentEndMs));
	const float fTimelineWidth =
		(std::max)(available.x, fLabelWidth + static_cast<float>(dContentEndMs) * fScale + 24.f);
	const float fHeight = fRulerHeight + fLaneHeight * static_cast<float>(m_iRowCount);

	ImGui::PushID(pId);

	if (!ImGui::BeginChild(
			"##CompositionSequencer",
			ImVec2(0.f, 0.f),
			ImGuiChildFlags_Borders,
			ImGuiWindowFlags_HorizontalScrollbar))
	{
		ImGui::EndChild();
		ImGui::PopID();
		return;
	}

	const ImVec2 origin = ImGui::GetCursorScreenPos();
	ImDrawList* pDraw = ImGui::GetWindowDrawList();
	const ImVec2 clipMin = pDraw->GetClipRectMin();
	const ImVec2 clipMax = pDraw->GetClipRectMax();
	const bool bAdditive = io.KeyCtrl || io.KeyShift;

	// 다른 창의 글자 입력 중에는 시간축 입력을 받지 않는다. 진행 중인 드래그·사각 선택도 끝낸다.
	const bool bCanInteract = !io.WantTextInput;

	if (!bCanInteract)
	{
		m_Marquee.End();
		Cancel_Drag();
	}

	// 판단 1. Ctrl+휠은 창 폭 대신 마우스 위치의 확대 배율만 바꾼다. 문서 시각은 그대로다.
	if (ImGui::IsWindowHovered() && io.KeyCtrl && io.MouseWheel != 0.f)
	{
		const float fFactor = io.MouseWheel > 0.f ? 1.25f : 0.8f;

		m_fPixelsPerSecond = std::clamp(m_fPixelsPerSecond * fFactor, 1.f, 500.f);
	}

	// Stage·행 배경·그룹 테두리·박스가 같은 행 번호 → 화면 y 변환을 쓴다.
	const float fFirstLaneY = origin.y + fRulerHeight;
	const bool bMarqueeActive = m_Marquee.IsActive();

	m_HitRects.clear();

	// 판단 2. 행 배경과 이름표. 트랙의 첫 묶음에만 접기 화살표를 둔다.
	if (m_bHasStageRow)
	{
		CompositionTimeline::DrawCategoryLane(
			pDraw,
			ImVec2(origin.x, fFirstLaneY),
			fTimelineWidth,
			fLabelWidth,
			1u,
			fLaneHeight,
			Get_CompositionTrackInfo(COMPOSITION_TRACK::STAGE).pLabel,
			Get_CompositionTrackInfo(COMPOSITION_TRACK::STAGE).iLabelColor);
	}

	bool bFoldInteraction = false;

	for (size_t iLane = 0u; iLane < m_Lanes.size(); ++iLane)
	{
		const LANE_BLOCK& lane = m_Lanes[iLane];
		const COMPOSITION_TRACK_INFO& info = Get_CompositionTrackInfo(lane.eTrack);
		CompositionTimeline::DrawCategoryLane(
			pDraw,
			ImVec2(origin.x, (fFirstLaneY + fLaneHeight * static_cast<float>(lane.iFirstRow))),
			fTimelineWidth,
			fLabelWidth,
			lane.iRowCount,
			fLaneHeight,
			lane.strLabel.c_str(),
			info.iLabelColor,
			static_cast<size_t>(lane.eTrack) % 2u == 0u,
			ImGui::GetFrameHeight() + 4.f);

		if (!lane.bFirstOfTrack)
		{
			continue;
		}

		ImGui::PushID(static_cast<int>(lane.eTrack));
		ImGui::SetCursorScreenPos(ImVec2(
			origin.x + fLabelWidth - ImGui::GetFrameHeight() - 4.f,
			(fFirstLaneY + fLaneHeight * static_cast<float>(lane.iFirstRow))));

		const size_t iTrack = static_cast<size_t>(lane.eTrack);

		if (ImGui::ArrowButton("##Fold", m_LayoutCollapsed[iTrack] ? ImGuiDir_Right : ImGuiDir_Down))
		{
			// 이번 프레임의 기하와 입력은 유지하고 다음 프레임에 새 접기 상태로 행을 배치한다.
			m_Collapsed[iTrack] = !m_LayoutCollapsed[iTrack];
			bFoldInteraction = true;
		}

		ImGui::PopID();
	}

	// 같은 그룹 박스를 감싸는 테두리. 선택 전체 이동 중이면 미리보기 이동량만큼 함께 옮긴다.
	for (const GROUP_FRAME& group : m_Groups)
	{
		double dShiftMs = 0.;

		if (m_Drag.eMode == COMPOSITION_DRAG_MODE::MOVE_SELECTION && m_bDragPreviewValid)
		{
			const auto member = std::ranges::find(timeline.Boxes, group.strGroupId, &COMPOSITION_BOX::strGroupId);

			if (member != timeline.Boxes.end() && 0u != (member->iFlags & COMPOSITION_BOX_SELECTED))
			{
				dShiftMs = static_cast<double>(m_DragPreview.iMoveDeltaMs);
			}
		}

		const float fX = origin.x + fLabelWidth + static_cast<float>((group.dStartMs + dShiftMs) * fScale);
		const float fEndX = origin.x + fLabelWidth + static_cast<float>((group.dEndMs + dShiftMs) * fScale);
		const float fY = (fFirstLaneY + fLaneHeight * static_cast<float>(group.iFirstRow));
		const float fBottom = fY + fLaneHeight * static_cast<float>(group.iRowCount);

		if (fEndX + 4.f < clipMin.x || fX - 4.f > clipMax.x || fBottom + 2.f < clipMin.y || fY - 2.f > clipMax.y)
		{
			continue;
		}

		pDraw->AddRectFilled(ImVec2(fX - 2.f, fY), ImVec2(fEndX + 2.f, fBottom), IM_COL32(95, 186, 180, 25), 3.f);
		pDraw->AddRect(ImVec2(fX - 2.f, fY), ImVec2(fEndX + 2.f, fBottom), IM_COL32(125, 205, 198, 125), 3.f);
	}

	// 눈금자. 누른 채 움직이면 재생 위치를 바꾸는 요청을 낸다.
	CompositionTimeline::DrawRuler(
		pDraw,
		ImVec2(origin.x + fLabelWidth, origin.y),
		ImVec2(origin.x + fTimelineWidth, origin.y + fRulerHeight),
		static_cast<uint32_t>(dContentEndMs),
		m_fPixelsPerSecond);
	ImGui::SetCursorScreenPos(ImVec2(origin.x + fLabelWidth, origin.y));
	ImGui::InvisibleButton(
		"##Ruler",
		ImVec2((std::max)(8.f, static_cast<float>(timeline.iDurationMs) * fScale), fRulerHeight));

	if (bCanInteract && frame.bCanScrub && !bMarqueeActive && ImGui::IsItemActive() && timeline.iDurationMs > 0u)
	{
		const double dMouseMs = (io.MousePos.x - (origin.x + fLabelWidth)) / fScale;
		const uint32_t iCursorMs = static_cast<uint32_t>(
			std::clamp<long long>(std::llround(dMouseMs), 0ll, static_cast<long long>(timeline.iDurationMs)));

		if (iCursorMs != frame.iCursorMs)
		{
			COMPOSITION_SEQUENCER_EDIT& edit = outEdits.emplace_back();
			edit.operation = COMPOSITION_SEQUENCER_EDIT_KIND::SET_CURSOR;
			edit.iCursorMs = iCursorMs;
		}
	}

	// 재생 위치 선. 재생 중이면 노란색이다.
	if (static_cast<double>(frame.iCursorMs) <= dContentEndMs)
	{
		const float fPlayheadX = origin.x + fLabelWidth + static_cast<float>(frame.iCursorMs) * fScale;
		pDraw->AddLine(
			ImVec2(fPlayheadX, origin.y),
			ImVec2(fPlayheadX, origin.y + fHeight),
			frame.bCursorLive ? IM_COL32(255, 220, 72, 230) : IM_COL32(200, 200, 200, 140),
			1.5f);
	}

	// 누른 순간의 마우스 시각이다. 놓은 위치로 대상 Stage를 고르는 세션이 드래그 입력으로 받는다.
	const int64_t iPointerMs =
		(std::max)(int64_t{0}, static_cast<int64_t>(std::llround((io.MousePos.x - (origin.x + fLabelWidth)) / fScale)));

	// Stage 상자. 끝 손잡이로 길이를 바꾸고, 세션이 허용한 Stage는 가운데를 잡아 옮긴다.
	if (m_bHasStageRow)
	{
		const float fStageY = fFirstLaneY;

		for (size_t iStage = 0u; iStage < timeline.Stages.size(); ++iStage)
		{
			const COMPOSITION_STAGE& stage = timeline.Stages[iStage];
			const float fX = origin.x + fLabelWidth + static_cast<float>(stage.iStartMs) * fScale;
			const float fWidth = (std::max)(8.f, static_cast<float>(stage.iDurationMs) * fScale);
			float fShownX = fX;
			float fShownWidth = fWidth;

			if (Is_Dragging() && m_bDragPreviewValid)
			{
				if (m_Drag.eMode == COMPOSITION_DRAG_MODE::MOVE_SELECTION)
				{
					if (0u != (stage.iFlags & COMPOSITION_BOX_SELECTED) &&
						0u != (stage.iFlags & COMPOSITION_BOX_MOVES_SELECTION))
					{
						fShownX += static_cast<float>(m_DragPreview.iMoveDeltaMs) * fScale;
					}
				}
				else if (m_Drag.eTrack == COMPOSITION_TRACK::STAGE && m_Drag.strBoxId == stage.strStageId)
				{
					fShownX = origin.x + fLabelWidth + static_cast<float>(m_DragPreview.iStartMs) * fScale;
					fShownWidth = (std::max)(8.f, static_cast<float>(m_DragPreview.iDurationMs) * fScale);
				}
			}

			if (bMarqueeActive)
			{
				m_HitRects.push_back({iStage, true, fShownX, fStageY, fShownX + fShownWidth, fStageY + fBoxHeight});
			}

			if (fShownX + fShownWidth + 2.f < clipMin.x || fShownX - 2.f > clipMax.x ||
				fStageY + fBoxHeight + 2.f < clipMin.y || fStageY - 2.f > clipMax.y)
			{
				continue;
			}

			ImGui::PushID(stage.strStageId.c_str());
			CompositionTimeline::Register_Box("##Stage", ImVec2(fX, fStageY), ImVec2(fWidth, fBoxHeight));

			if (bCanInteract && !bMarqueeActive && ImGui::IsItemActivated())
			{
				// 끝 손잡이·선택 전체 이동·Stage 이동 중 하나를 고른다. 선택 요청에 시작한 드래그 종류를 함께 싣는다.
				COMPOSITION_DRAG_MODE eMode = COMPOSITION_DRAG_MODE::NONE;

				if (!bAdditive && frame.bCanEdit)
				{
					const bool bOnEndGrip =
						0u != (stage.iFlags & COMPOSITION_STAGE_RESIZABLE) && io.MousePos.x > fX + fWidth - 7.f;
					const bool bMovesSelection = 0u != (stage.iFlags & COMPOSITION_BOX_MOVES_SELECTION);

					if (bMovesSelection && (!frame.bHandleBeforeSelectionMove || !bOnEndGrip))
					{
						eMode = COMPOSITION_DRAG_MODE::MOVE_SELECTION;
					}
					else if (bOnEndGrip)
					{
						eMode = COMPOSITION_DRAG_MODE::RESIZE_STAGE;
					}
					else if (0u != (stage.iFlags & COMPOSITION_STAGE_MOVABLE))
					{
						eMode = COMPOSITION_DRAG_MODE::MOVE;
					}
				}

				COMPOSITION_SEQUENCER_EDIT& edit = outEdits.emplace_back();
				edit.operation = COMPOSITION_SEQUENCER_EDIT_KIND::SELECT;
				edit.StageIds.push_back(stage.strStageId);
				edit.strFocusId = stage.strStageId;
				edit.bFocusIsStage = true;
				edit.bAdditive = bAdditive;
				edit.Drag.eMode = eMode;

				if (eMode != COMPOSITION_DRAG_MODE::NONE)
				{
					Begin_Drag(
						timeline,
						eMode,
						stage.strStageId,
						COMPOSITION_TRACK::STAGE,
						stage.iStartMs,
						stage.iDurationMs,
						iPointerMs);
				}
			}

			// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered() && !Is_Dragging())
			{
				ImGui::SetTooltip(
					"%s\nstart %u ms | duration %u ms",
					stage.strTooltip.empty() ? stage.strLabel.c_str() : stage.strTooltip.c_str(),
					stage.iStartMs,
					stage.iDurationMs);
			}

			CompositionTimeline::Render_Box(
				pDraw,
				{ImVec2(fShownX, fStageY), ImVec2(fShownX + fShownWidth, fStageY + fBoxHeight)},
				Get_CompositionTrackInfo(COMPOSITION_TRACK::STAGE).iBoxColor,
				0u != (stage.iFlags & COMPOSITION_BOX_SELECTED),
				stage.strLabel.c_str(),
				false,
				0u != (stage.iFlags & COMPOSITION_STAGE_RESIZABLE));
			ImGui::PopID();
		}
	}

	// 트랙 박스. 접힌 트랙의 박스는 그리지 않는다.
	for (size_t iBox = 0u; iBox < timeline.Boxes.size() && iBox < m_BoxRows.size(); ++iBox)
	{
		const size_t iRow = m_BoxRows[iBox];

		if (HIDDEN_ROW == iRow)
		{
			continue;
		}

		const COMPOSITION_BOX& box = timeline.Boxes[iBox];
		int64_t iShownStartMs = 0;
		int64_t iShownDurationMs = 0;

		Resolve_ShownWindow(box, iShownStartMs, iShownDurationMs);

		const float fX = origin.x + fLabelWidth + static_cast<float>(box.iStartMs) * fScale;
		const float fWidth = (std::max)(8.f, static_cast<float>(box.iDurationMs) * fScale);
		const float fShownX = origin.x + fLabelWidth + static_cast<float>(iShownStartMs) * fScale;
		const float fShownWidth = (std::max)(8.f, static_cast<float>(iShownDurationMs) * fScale);
		const float fTailWidth = static_cast<float>(box.iTailMs) * fScale;
		const float fY = (fFirstLaneY + fLaneHeight * static_cast<float>(iRow));

		if (bMarqueeActive)
		{
			m_HitRects.push_back({iBox, false, fShownX, fY, fShownX + fShownWidth, fY + fBoxHeight});
		}

		if (fShownX + fShownWidth + fTailWidth + 2.f < clipMin.x || fShownX - 2.f > clipMax.x ||
			fY + fBoxHeight + 2.f < clipMin.y || fY - 2.f > clipMax.y)
		{
			continue;
		}

		const bool bReadOnly = 0u != (box.iFlags & COMPOSITION_BOX_READ_ONLY);
		const bool bAllowTrimStart = !bReadOnly && 0u == (box.iFlags & COMPOSITION_BOX_NO_TRIM_START);
		const bool bAllowTrimEnd = !bReadOnly && 0u == (box.iFlags & COMPOSITION_BOX_NO_TRIM_END);

		ImGui::PushID(box.strBoxId.c_str());
		CompositionTimeline::Register_Box("##Box", ImVec2(fX, fY), ImVec2(fWidth, fBoxHeight));

		if (bCanInteract && !bMarqueeActive && ImGui::IsItemActivated())
		{
			// 세션이 "선택 전체 이동"으로 표시한 박스를 잡으면 선택 전체를 옮긴다. 세션이 손잡이를 우선하면
			// 손잡이 위치에서는 그 박스 하나를 자른다. 그 밖에는 손잡이 위치로 자르기·단독 이동을 고른다.
			COMPOSITION_DRAG_MODE eMode = COMPOSITION_DRAG_MODE::NONE;

			if (!bAdditive && frame.bCanEdit && !bReadOnly)
			{
				const CompositionTimeline::BoxGesture gesture = CompositionTimeline::HitBoxGesture(
					io.MousePos.x,
					fX,
					fX + fWidth,
					6.f,
					bAllowTrimStart,
					bAllowTrimEnd);
				const bool bMovesSelection = 0u != (box.iFlags & COMPOSITION_BOX_MOVES_SELECTION);

				if (bMovesSelection &&
					(!frame.bHandleBeforeSelectionMove || gesture == CompositionTimeline::BoxGesture::MOVE))
				{
					eMode = COMPOSITION_DRAG_MODE::MOVE_SELECTION;
				}
				else if (gesture == CompositionTimeline::BoxGesture::TRIM_START)
				{
					eMode = COMPOSITION_DRAG_MODE::TRIM_START;
				}
				else if (gesture == CompositionTimeline::BoxGesture::TRIM_END)
				{
					eMode = COMPOSITION_DRAG_MODE::TRIM_END;
				}
				else if (0u == (box.iFlags & COMPOSITION_BOX_NO_MOVE))
				{
					eMode = COMPOSITION_DRAG_MODE::MOVE;
				}
			}

			COMPOSITION_SEQUENCER_EDIT& edit = outEdits.emplace_back();
			edit.operation = COMPOSITION_SEQUENCER_EDIT_KIND::SELECT;
			edit.BoxIds.push_back(box.strBoxId);
			edit.strFocusId = box.strBoxId;
			edit.bAdditive = bAdditive;
			edit.Drag.eMode = eMode;

			if (eMode != COMPOSITION_DRAG_MODE::NONE)
			{
				Begin_Drag(timeline, eMode, box.strBoxId, box.eTrack, box.iStartMs, box.iDurationMs, iPointerMs);
			}
		}

		if (ImGui::IsItemHovered() && !Is_Dragging() && !bMarqueeActive)
		{
			ImGui::SetTooltip("%s", box.strTooltip.empty() ? box.strLabel.c_str() : box.strTooltip.c_str());
		}

		// 판단 4. 카메라 복귀처럼 길이 밖에 이어지는 꼬리
		if (box.iTailMs > 0u)
		{
			const float fEndX = fShownX + fShownWidth;
			pDraw->AddRectFilled(
				ImVec2(fEndX, fY + 4.f),
				ImVec2(fEndX + fTailWidth, fY + fBoxHeight - 4.f),
				IM_COL32(94, 165, 151, 70));

			// 판단 4-1. COMPOSITION_TRACK::CAMERA 상태에 들어온 경우의 동작은 AddText 호출로 처리한다.
			if (box.eTrack == COMPOSITION_TRACK::CAMERA)
			{
				pDraw->AddText(ImVec2(fEndX + 3.f, fY + 3.f), IM_COL32(154, 205, 191, 255), "return");
			}
		}

		uint32_t iColor = 0u != box.iColor ? box.iColor : Get_CompositionTrackInfo(box.eTrack).iBoxColor;

		if (0u != (box.iFlags & COMPOSITION_BOX_DISABLED))
		{
			iColor = (iColor & 0x00FFFFFFu) | (110u << 24u);
		}

		CompositionTimeline::Render_Box(
			pDraw,
			{ImVec2(fShownX, fY), ImVec2(fShownX + fShownWidth, fY + fBoxHeight)},
			iColor,
			0u != (box.iFlags & (COMPOSITION_BOX_SELECTED | COMPOSITION_BOX_HIGHLIGHTED)),
			box.strLabel.c_str(),
			bAllowTrimStart,
			bAllowTrimEnd);

		// 박스 안의 키 시각
		if (!box.KeyTimesMs.empty())
		{
			const int64_t iShiftMs = iShownStartMs - static_cast<int64_t>(box.iStartMs);

			for (const uint32_t iKeyMs : box.KeyTimesMs)
			{
				const float fKeyX =
					origin.x + fLabelWidth + static_cast<float>(static_cast<int64_t>(iKeyMs) + iShiftMs) * fScale;

				if (fKeyX >= fShownX && fKeyX <= fShownX + fShownWidth)
				{
					pDraw->AddLine(
						ImVec2(fKeyX, fY + 3.f),
						ImVec2(fKeyX, fY + fBoxHeight - 3.f),
						IM_COL32(255, 236, 160, 220),
						1.f);
				}
			}
		}

		ImGui::PopID();
	}

	// 배경 입력은 박스·눈금자 뒤에 등록해 앞선 항목이 먼저 입력을 받게 한다.
	// 빈 곳을 누르면 창 이동 대신 사각 선택을 시작한다.
	ImGui::SetCursorScreenPos(origin);

	const float fCanvasHeight = (std::max)(fHeight + 2.f * fLaneHeight, ImGui::GetWindowSize().y + ImGui::GetScrollY());
	ImGui::InvisibleButton("##Marquee", ImVec2(fTimelineWidth, fCanvasHeight));

	if (bCanInteract && !bFoldInteraction && ImGui::IsItemActivated())
	{
		if (!bAdditive)
		{
			COMPOSITION_SEQUENCER_EDIT& edit = outEdits.emplace_back();
			edit.operation = COMPOSITION_SEQUENCER_EDIT_KIND::SELECT;
			edit.bAdditive = false;
		}

		m_Marquee.Begin(io.MousePos, origin);
		Cancel_Drag();
	}

	if (bMarqueeActive && m_Marquee.IsActive())
	{
		const CompositionTimeline::BOX_RECT marquee =
			CompositionTimeline::BOX_RECT::From_Corners(m_Marquee.ScreenAnchor(origin), io.MousePos);

		marquee.Render_Marquee(*pDraw, IM_COL32(90, 160, 240, 35));

		const CompositionTimeline::MARQUEE_HIT eHit =
			frame.eMarqueePolicy == COMPOSITION_MARQUEE_POLICY::WHOLE_TIME_RANGE
				? CompositionTimeline::MARQUEE_HIT::WHOLE_TIME_RANGE
				: CompositionTimeline::MARQUEE_HIT::INTERSECTION;
		const bool bReleased = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
		COMPOSITION_SEQUENCER_EDIT selection;
		selection.operation = COMPOSITION_SEQUENCER_EDIT_KIND::SELECT;
		selection.bAdditive = true;
		selection.bMarquee = true;

		// 판단 5. selection.StageIds에 넣을 값은 m_HitRects의 각 항목에서 가져온다.
		for (const HIT_RECT& hit : m_HitRects)
		{
			const CompositionTimeline::BOX_RECT rect{ImVec2(hit.fMinX, hit.fMinY), ImVec2(hit.fMaxX, hit.fMaxY)};

			if (!marquee.Hits_Box(rect, eHit))
			{
				continue;
			}

			pDraw->AddRect(rect.min, rect.max, IM_COL32(255, 224, 92, 255), 3.f, 0, 2.f);

			if (!bReleased)
			{
				continue;
			}

			if (hit.bStage)
			{
				selection.StageIds.push_back(timeline.Stages[hit.iIndex].strStageId);
				selection.strFocusId = timeline.Stages[hit.iIndex].strStageId;
				selection.bFocusIsStage = true;
			}
			else
			{
				selection.BoxIds.push_back(timeline.Boxes[hit.iIndex].strBoxId);
				selection.strFocusId = timeline.Boxes[hit.iIndex].strBoxId;
				selection.bFocusIsStage = false;
			}
		}

		if (bReleased)
		{
			m_Marquee.End();

			if (!selection.BoxIds.empty() || !selection.StageIds.empty())
			{
				outEdits.push_back(std::move(selection));
			}
		}
		else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
		{
			m_Marquee.End();
		}
	}

	// 키보드 명령. 글자 입력·다른 항목 조작·사각 선택 중에는 받지 않는다.
	if (bCanInteract && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !m_Marquee.IsActive() &&
		!ImGui::IsAnyItemActive())
	{
		if (io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_A, false))
		{
			outEdits.emplace_back().operation = COMPOSITION_SEQUENCER_EDIT_KIND::SELECT_ALL;
		}
		else if (frame.bCanEdit && ImGui::IsKeyPressed(ImGuiKey_Delete, false) && Count_Selected(timeline) > 0u)
		{
			outEdits.emplace_back().operation = COMPOSITION_SEQUENCER_EDIT_KIND::DELETE_SELECTION;
		}
		else if (
			frame.bCanEdit && frame.bOwnsDuplicateShortcut && io.KeyCtrl && !io.KeyAlt &&
			ImGui::IsKeyPressed(ImGuiKey_D, false) && Count_Selected(timeline) > 0u)
		{
			outEdits.emplace_back().operation = COMPOSITION_EDIT_COMMAND::DUPLICATE_SELECTION;
		}
		else if (frame.bCanEdit && frame.bCanReorderStages && !io.KeyCtrl)
		{
			int32_t iDirection = 0;

			if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false))
			{
				iDirection = -1;
			}
			else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false))
			{
				iDirection = 1;
			}

			if (0 != iDirection)
			{
				COMPOSITION_SEQUENCER_EDIT& edit = outEdits.emplace_back();
				edit.operation = COMPOSITION_SEQUENCER_EDIT_KIND::MOVE_STAGE;
				edit.iDirection = iDirection;
			}
		}
	}

	ImGui::SetCursorScreenPos(origin);
	ImGui::Dummy(ImVec2(fTimelineWidth, fHeight + 2.f * fLaneHeight));
	ImGui::EndChild();
	ImGui::PopID();
}

// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
void CCompositionSequencer::Request_Fit() noexcept
{
	m_bFitRequested = true;
}

// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
// bCollapsed를 모든 합성 트랙에 일괄 적용해 타임라인 행을 함께 접거나 펼친다.
void CCompositionSequencer::Set_AllTracksCollapsed(const bool bCollapsed) noexcept
{
	m_Collapsed.fill(bCollapsed);
}

// 대표 호출 위치 · CCompositionSequencer::Render
// m_bDragPreviewValid를 false로 되돌린다.
void CCompositionSequencer::Cancel_Drag() noexcept
{
	m_Drag = {};
	m_DragPreview = {};
	m_bDragPreviewValid = false;
}

// 대표 호출 위치 · CCompositionSequencer::Render
// m_Drag.eMode 값이 COMPOSITION_DRAG_MODE::NONE와 다른지 확인한다.
bool CCompositionSequencer::Is_Dragging() const noexcept
{
	return m_Drag.eMode != COMPOSITION_DRAG_MODE::NONE;
}

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EditHistoryButtons
bool CCompositionSequencer::Is_Interacting() const noexcept
{
	return Is_Dragging() || m_Marquee.IsActive();
}

// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
float CCompositionSequencer::Get_PixelsPerSecond() const noexcept
{
	return m_fPixelsPerSecond;
}

// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
// fPixelsPerSecond 값을 1.f~500.f 범위로 제한해 계산한다.
void CCompositionSequencer::Set_PixelsPerSecond(const float fPixelsPerSecond) noexcept
{
	m_fPixelsPerSecond = std::clamp(fPixelsPerSecond, 1.f, 500.f);
}

// 소유 객체의 m_strStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
// 직접 호출 · CKoukuSaydonActionWorkbench::Render_Timeline(KoukuSaydonActionWorkbench_Timeline.cpp)
const string& CCompositionSequencer::Get_Status() const noexcept
{
	return m_strStatus;
}

// 트랙 표 순서로 행 묶음을 만들고, 묶음마다 기존 AllocateDisplayRows로 겹치지 않는 표시 행을 고른다.
// 행 번호와 그룹 테두리는 화면 좌표 계산만을 위한 파생 값이며 문서 시각을 바꾸지 않는다.
// 호출 위치 · CCompositionSequencer::Render
void CCompositionSequencer::Rebuild_Layout(const COMPOSITION_TIMELINE& timeline, const uint64_t iMinimumBoxMs)
{
	m_Lanes.clear();
	m_Groups.clear();
	m_BoxRows.assign(timeline.Boxes.size(), HIDDEN_ROW);

	const uint32_t iTrackMask = Get_CompositionCategoryInfo(timeline.eCategory).iTrackMask;

	m_bHasStageRow = !timeline.Stages.empty() || 0u != (iTrackMask & Get_CompositionTrackBit(COMPOSITION_TRACK::STAGE));
	size_t iNextRow = m_bHasStageRow ? 1u : 0u;

	// 트랙별 박스 순번과 표시 끝 시각
	array<vector<size_t>, COMPOSITION_TRACK_COUNT> trackBoxes;

	m_iContentEndMs = timeline.iDurationMs;

	for (const COMPOSITION_STAGE& stage : timeline.Stages)
	{
		m_iContentEndMs = (std::max)(m_iContentEndMs, static_cast<uint64_t>(stage.iStartMs) + stage.iDurationMs);
	}

	for (size_t iBox = 0u; iBox < timeline.Boxes.size(); ++iBox)
	{
		const COMPOSITION_BOX& box = timeline.Boxes[iBox];
		const size_t iTrack = static_cast<size_t>(box.eTrack);

		if (iTrack >= COMPOSITION_TRACK_COUNT || box.eTrack == COMPOSITION_TRACK::STAGE)
		{
			continue;
		}

		trackBoxes[iTrack].push_back(iBox);
		m_iContentEndMs =
			(std::max)(m_iContentEndMs, static_cast<uint64_t>(box.iStartMs) + box.iDurationMs + box.iTailMs);
	}

	for (size_t iTrack = 0u; iTrack < COMPOSITION_TRACK_COUNT; ++iTrack)
	{
		const COMPOSITION_TRACK eTrack = static_cast<COMPOSITION_TRACK>(iTrack);

		if (eTrack == COMPOSITION_TRACK::STAGE)
		{
			continue;
		}

		const bool bSupported = 0u != (iTrackMask & Get_CompositionTrackBit(eTrack));
		const vector<size_t>& boxes = trackBoxes[iTrack];

		if (!bSupported && boxes.empty())
		{
			continue;
		}

		const char* pTrackLabel = Get_CompositionTrackInfo(eTrack).pLabel;

		// 판단 1. 접혔거나 박스가 없는 트랙은 이름표 한 행만 남긴다.
		if (m_Collapsed[iTrack] || boxes.empty())
		{
			LANE_BLOCK& lane = m_Lanes.emplace_back();
			lane.eTrack = eTrack;
			lane.strLabel = pTrackLabel;
			lane.bFirstOfTrack = true;
			lane.iFirstRow = iNextRow++;
			lane.iRowCount = 1u;
			continue;
		}

		// 키는 이 호출 동안 변하지 않는 timeline의 문자열을 빌린다. 해시는 위치만 찾고
		// 출력 레인과 동일 시각 박스의 순서는 최초 입력 순서를 유지하는 두 vector가 정한다.
		unordered_map<string_view, size_t> laneIndexByKey;
		vector<vector<size_t>> laneMembers;

		// 판단 2. laneMembers에 넣을 값은 boxes의 각 항목에서 가져온다.
		for (const size_t iBox : boxes)
		{
			const auto [lane, inserted] =
				laneIndexByKey.try_emplace(timeline.Boxes[iBox].strLaneKey, laneMembers.size());

			if (inserted)
			{
				laneMembers.emplace_back();
			}

			laneMembers[lane->second].push_back(iBox);
		}

		bool bFirst = true;

		for (const auto& members : laneMembers)
		{
			const string& strKey = timeline.Boxes[members.front()].strLaneKey;
			vector<CompositionTimeline::DISPLAY_INTERVAL> intervals;
			intervals.reserve(members.size());
			string strLaneLabel;

			for (const size_t iBox : members)
			{
				const COMPOSITION_BOX& box = timeline.Boxes[iBox];

				if (strLaneLabel.empty() && !box.strLaneLabel.empty())
				{
					strLaneLabel = box.strLaneLabel;
				}

				intervals.push_back(
					{std::to_string(iBox),
					 static_cast<double>(box.iStartMs),
					 static_cast<double>(box.iDurationMs),
					 static_cast<double>(box.iTailMs),
					 box.strGroupId});
			}

			const CompositionTimeline::DISPLAY_LAYOUT layout =
				CompositionTimeline::AllocateDisplayRows(std::move(intervals), static_cast<double>(iMinimumBoxMs));

			for (const size_t iBox : members)
			{
				const auto row = layout.occurrenceRows.find(std::to_string(iBox));

				m_BoxRows[iBox] = row == layout.occurrenceRows.end() ? iNextRow : iNextRow + row->second;
			}

			for (const CompositionTimeline::DISPLAY_GROUP& group : layout.groups)
			{
				GROUP_FRAME& frame = m_Groups.emplace_back();
				frame.strGroupId = group.groupId;
				frame.dStartMs = group.startMs;
				frame.dEndMs = group.endMs;
				frame.iFirstRow = iNextRow + group.firstRow;
				frame.iRowCount = group.rowCount;
			}

			LANE_BLOCK& lane = m_Lanes.emplace_back();
			lane.eTrack = eTrack;
			lane.strLaneKey = strKey;

			if (bFirst)
			{
				lane.strLabel = strKey.empty() || strLaneLabel.empty() ? string(pTrackLabel)
																	   : string(pTrackLabel) + ": " + strLaneLabel;
			}
			else
			{
				lane.strLabel = strLaneLabel.empty() ? strKey : strLaneLabel;
			}

			lane.bFirstOfTrack = bFirst;
			lane.iFirstRow = iNextRow;
			lane.iRowCount = (std::max)(size_t{1u}, layout.rowCount);
			iNextRow += lane.iRowCount;
			bFirst = false;
		}
	}

	m_iRowCount = (std::max)(size_t{1u}, iNextRow);
	m_iLayoutDocumentRevision = timeline.iDocumentRevision;
	m_strLayoutItemId = timeline.strItemId;
	m_iLayoutBoxCount = timeline.Boxes.size();
	m_iLayoutMinimumBoxMs = iMinimumBoxMs;
	m_LayoutCollapsed = m_Collapsed;
}

// 호출 위치 · CCompositionSequencer::Render
// 캐시를 만들 때의 문서 revision과 현재 타임라인의 선택·배치 기준을 비교해 레이아웃을 다시 계산할지 판정한다.
bool CCompositionSequencer::Needs_Layout(
	const COMPOSITION_TIMELINE& timeline, const uint64_t iMinimumBoxMs) const noexcept
{
	return m_iLayoutDocumentRevision != timeline.iDocumentRevision || m_strLayoutItemId != timeline.strItemId ||
		   m_iLayoutBoxCount != timeline.Boxes.size() || m_iLayoutMinimumBoxMs != iMinimumBoxMs ||
		   m_LayoutCollapsed != m_Collapsed;
}

// 드래그 중이면 마우스 이동량을 ms로 바꿔 세션에 미리보기를 묻고, 놓은 프레임에는 확정 요청을 낸다.
// 호출 위치 · CCompositionSequencer::Render
void CCompositionSequencer::Update_Drag(
	const COMPOSITION_TIMELINE& timeline,
	const COMPOSITION_SEQUENCER_FRAME& frame,
	const float fScale,
	ICompositionSequencerHost& host,
	vector<COMPOSITION_SEQUENCER_EDIT>& outEdits)
{
	// 판단 1. 문서 세대나 항목이 바뀌면 드래그를 취소해 다른 문서에 이전 드래그 값을 적용하지 않는다.
	if (!Is_Dragging())
	{
		return;
	}

	if (!frame.bCanEdit || timeline.iDocumentRevision != m_iDragDocumentRevision ||
		timeline.strItemId != m_strDragItemId)
	{
		m_strStatus = "Timeline drag canceled because the document or edit state changed; previous timing preserved.";
		Cancel_Drag();
		return;
	}

	if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
	{
		m_strStatus = "Timeline drag canceled by Escape; previous timing preserved.";
		Cancel_Drag();
		return;
	}

	const bool bReleased = ImGui::IsMouseReleased(ImGuiMouseButton_Left) || !ImGui::IsMouseDown(ImGuiMouseButton_Left);

	// ImGui의 드래그 문턱(기본 6px)을 넘기 전에는 0이다. 짧은 클릭이 시각을 바꾸지 않는다.
	const float fDeltaX = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x;

	m_Drag.iDeltaMs = fScale > 0.f ? static_cast<int64_t>(std::llround(fDeltaX / fScale)) : 0;

	string strStatus;

	m_bDragPreviewValid = host.Preview_CompositionDrag(m_Drag, m_DragPreview, strStatus);

	if (!m_bDragPreviewValid)
	{
		m_strStatus = strStatus.empty() ? "Timeline drag was rejected; previous timing preserved." : strStatus;
		Cancel_Drag();
		return;
	}

	if (bReleased)
	{
		if (0 != m_Drag.iDeltaMs)
		{
			COMPOSITION_SEQUENCER_EDIT& edit = outEdits.emplace_back();
			edit.operation = COMPOSITION_SEQUENCER_EDIT_KIND::COMMIT_DRAG;
			edit.Drag = m_Drag;
		}
		else if (frame.bHandleBeforeSelectionMove && m_Drag.eMode == COMPOSITION_DRAG_MODE::MOVE_SELECTION)
		{
			// 움직이지 않고 놓았다. 선택을 누른 박스 하나로 줄이는 일반 선택 요청을 낸다.
			COMPOSITION_SEQUENCER_EDIT& edit = outEdits.emplace_back();
			edit.operation = COMPOSITION_SEQUENCER_EDIT_KIND::SELECT;
			edit.bFocusIsStage = m_Drag.eTrack == COMPOSITION_TRACK::STAGE;
			(edit.bFocusIsStage ? edit.StageIds : edit.BoxIds).push_back(m_Drag.strBoxId);
			edit.strFocusId = m_Drag.strBoxId;
		}

		Cancel_Drag();
	}
}

// 호출 위치 · CCompositionSequencer::Render
// eMode 값을 m_Drag.eMode에 기록한다. timeline.iDocumentRevision 값을 m_iDragDocumentRevision에 대응시켜 기록한다.
void CCompositionSequencer::Begin_Drag(
	const COMPOSITION_TIMELINE& timeline,
	const COMPOSITION_DRAG_MODE eMode,
	const string& strId,
	const COMPOSITION_TRACK eTrack,
	const int64_t iStartMs,
	const int64_t iDurationMs,
	const int64_t iPointerStartMs)
{
	m_Drag = {};
	m_Drag.eMode = eMode;
	m_Drag.strBoxId = strId;
	m_Drag.eTrack = eTrack;
	m_Drag.iOriginStartMs = iStartMs;
	m_Drag.iOriginDurationMs = iDurationMs;
	m_Drag.iPointerStartMs = iPointerStartMs;
	m_DragPreview = {};
	m_DragPreview.iStartMs = iStartMs;
	m_DragPreview.iDurationMs = iDurationMs;
	m_bDragPreviewValid = false;
	m_iDragDocumentRevision = timeline.iDocumentRevision;
	m_strDragItemId = timeline.strItemId;
	m_strStatus.clear();
}

// 호출 위치 · CCompositionSequencer::Render
void CCompositionSequencer::Resolve_ShownWindow(
	const COMPOSITION_BOX& box, int64_t& outStartMs, int64_t& outDurationMs) const
{
	outStartMs = box.iStartMs;
	outDurationMs = box.iDurationMs;

	// 판단 1. 드래그 중에 유효한 미리보기 구간이 있을 때만 임시 위치를 표시한다. 그 밖의 프레임에는 문서의 저장 구간이 기준이다.
	if (!Is_Dragging() || !m_bDragPreviewValid)
	{
		return;
	}

	if (m_Drag.eMode == COMPOSITION_DRAG_MODE::MOVE_SELECTION)
	{
		if (0u != (box.iFlags & COMPOSITION_BOX_SELECTED))
		{
			outStartMs += m_DragPreview.iMoveDeltaMs;
		}

		return;
	}

	// Stage 드래그(길이·이동)는 박스를 움직이지 않는다.
	if (m_Drag.eTrack != COMPOSITION_TRACK::STAGE && box.strBoxId == m_Drag.strBoxId)
	{
		outStartMs = m_DragPreview.iStartMs;
		outDurationMs = m_DragPreview.iDurationMs;
	}
}

// 호출 위치 · CCompositionSequencer::Render
size_t CCompositionSequencer::Count_Selected(const COMPOSITION_TIMELINE& timeline) const noexcept
{
	// 판단 1. 타임라인의 단계와 소속 항목을 순회해 현재 선택된 항목 수를 센다.
	size_t iCount = 0u;

	for (const COMPOSITION_STAGE& stage : timeline.Stages)
	{
		if (0u != (stage.iFlags & COMPOSITION_BOX_SELECTED))
		{
			++iCount;
		}
	}

	for (const COMPOSITION_BOX& box : timeline.Boxes)
	{
		if (0u != (box.iFlags & COMPOSITION_BOX_SELECTED))
		{
			++iCount;
		}
	}

	return iCount;
}

NS_END
