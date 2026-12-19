#pragma once

#include "Client_StdDefines.h"
#include "TimelineMarquee.h"

NS_BEGIN(Client)

// 타임라인 한 패널의 선택·드래그·표시 시계다. 문서 변경은 기존 typed 편집 명령을 통해 적용한다.
struct KOUKU_TIMELINE_PANEL_STATE final
{
	uint32_t cursorMs = 0u;
	string cursorPatternId;

	// 드래그 시작값과 generation을 고정한다. 매 프레임 누적 오차나 다른 commit에 대한 적용을 피한다.
	uint32_t dragOriginOffsetMs = 0u;
	uint32_t dragOriginSourceMs = 0u;
	uint32_t dragOriginPlayMs = 0u;
	int dragMode = 0; // 0 이동, 1/2 앞뒤 trim, 3 Stage 길이, 4 전체 선택 시간 이동이다.
	string groupDragOccurrenceId;
	vector<string> groupDragOccurrenceIds, groupDragStageIds;
	uint64_t groupDragGeneration = 0u;
	// 여러 lane의 선택은 소유 Pattern ID와 함께 보관한다. 사각 선택의 시작점은 타임라인 원점 기준이다.
	string selectionPatternId;
	vector<string> selectedStageIds;
	vector<string> selectedOccurrenceIds;
	// 상세의 종류/그룹 유무는 선택과 draft가 바뀔 때만 조사한다. idle frame은 ID vector 비교만 한다.
	uint64_t selectionSummaryGeneration = UINT64_MAX;
	string summaryPatternId;
	vector<string> summaryStageIds, summaryOccurrenceIds;
	bool selectionSummaryMixed = false, selectionSummaryHasGroup = false;
	CTimelineMarquee marquee;
	float pixelsPerSecond = 90.f;

	bool clipboardFocusThisFrame = false;
	int32_t clipboardShortcutFrame = -1;

	bool maximized = false;
	bool fitRequested = true;
};
NS_END
