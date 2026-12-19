#pragma once

#include "Client_StdDefines.h"

// 모든 카테고리의 시간축(COMPOSITION_TIMELINE)을 같은 행·박스·입력 규칙으로 그리고, 사용자 입력을 편집 요청으로 돌려주는 공용 시퀀서다.

#include "CompositionSequencerHost.h"
// 사각 선택 시작점을 캔버스 원점 기준으로 보관한다.
#include "TimelineMarquee.h"

NS_BEGIN(Client)

struct COMPOSITION_TIMELINE;
struct COMPOSITION_BOX;

// 편집 세션마다 하나씩 값으로 보관하는 공용 시퀀서다.
// 시간축 그리기·선택·드래그·사각 선택·키보드 입력을 소유하고, 문서 변경은 편집 요청으로만 내보낸다.
class CCompositionSequencer final
{
public:
	// 시간축을 그리고 이번 프레임의 입력을 outEdits에 덧붙인다. 같은 프레임에 문서를 바꾸지 않는다.
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	void Render(
		const char* pId,
		const COMPOSITION_TIMELINE& timeline,
		const COMPOSITION_SEQUENCER_FRAME& frame,
		ICompositionSequencerHost& host,
		vector<COMPOSITION_SEQUENCER_EDIT>& outEdits);

	// 다음 프레임에 문서 길이가 창 폭에 맞도록 확대 배율을 고친다. 처음 열 때 맞추려면 세션이 부른다.
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	void Request_Fit() noexcept;
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	void Set_AllTracksCollapsed(bool bCollapsed) noexcept;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Restore_EditHistory
	void Cancel_Drag() noexcept;
	bool Is_Dragging() const noexcept;
	// 드래그나 사각 선택이 진행 중이다. 세션의 단축키 처리가 이 동안 입력을 가로채지 않게 한다.
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EditHistoryButtons
	bool Is_Interacting() const noexcept;
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	float Get_PixelsPerSecond() const noexcept;
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline (fPixelsPerSecond에 m_TimelinePanel.pixelsPerSecond 전달)
	void Set_PixelsPerSecond(float fPixelsPerSecond) noexcept;
	const string& Get_Status() const noexcept;

private:
	// 행 묶음 하나다. 트랙의 첫 묶음은 트랙 이름을, 이어지는 묶음은 strLaneLabel을 보여 준다.
	struct LANE_BLOCK final
	{
		COMPOSITION_TRACK eTrack = COMPOSITION_TRACK::ANIMATION;
		string strLaneKey;
		string strLabel;
		bool bFirstOfTrack = true;
		size_t iFirstRow = 0u;
		size_t iRowCount = 1u;
	};

	// 같은 그룹 박스를 감싸 그리는 테두리다. 행 번호는 표시용 파생 값이다.
	struct GROUP_FRAME final
	{
		string strGroupId;
		double dStartMs = 0.;
		double dEndMs = 0.;
		size_t iFirstRow = 0u;
		size_t iRowCount = 0u;
	};

	// 사각 선택 판정에 쓰는 화면 사각형이다. 사각 선택이 진행 중인 프레임에만 채운다.
	struct HIT_RECT final
	{
		size_t iIndex = 0u;
		bool bStage = false;
		float fMinX = 0.f;
		float fMinY = 0.f;
		float fMaxX = 0.f;
		float fMaxY = 0.f;
	};

	// 박스 시각·구성·접기·최소 폭이 바뀐 경우에만 행 배치를 다시 만든다.
	void Rebuild_Layout(const COMPOSITION_TIMELINE& timeline, uint64_t iMinimumBoxMs);
	bool Needs_Layout(const COMPOSITION_TIMELINE& timeline, uint64_t iMinimumBoxMs) const noexcept;
	// 드래그 입력을 읽어 미리보기를 갱신하고, 놓은 프레임에는 확정 요청을 낸다.
	void Update_Drag(
		const COMPOSITION_TIMELINE& timeline,
		const COMPOSITION_SEQUENCER_FRAME& frame,
		float fScale,
		ICompositionSequencerHost& host,
		vector<COMPOSITION_SEQUENCER_EDIT>& outEdits);
	void Begin_Drag(
		const COMPOSITION_TIMELINE& timeline,
		COMPOSITION_DRAG_MODE eMode,
		const string& strId,
		COMPOSITION_TRACK eTrack,
		int64_t iStartMs,
		int64_t iDurationMs,
		int64_t iPointerStartMs);
	// 박스 하나가 드래그 미리보기로 움직여 보일 시각을 구한다.
	void Resolve_ShownWindow(const COMPOSITION_BOX& box, int64_t& outStartMs, int64_t& outDurationMs) const;
	size_t Count_Selected(const COMPOSITION_TIMELINE& timeline) const noexcept;

	static constexpr size_t HIDDEN_ROW = static_cast<size_t>(-1);

	float m_fPixelsPerSecond = 90.f;
	bool m_bFitRequested = false;
	array<bool, COMPOSITION_TRACK_COUNT> m_Collapsed{};

	// 행 배치 캐시와 그 캐시를 만든 입력이다.
	uint64_t m_iLayoutDocumentRevision = ~0ull;
	string m_strLayoutItemId;
	size_t m_iLayoutBoxCount = 0u;
	uint64_t m_iLayoutMinimumBoxMs = 0u;
	array<bool, COMPOSITION_TRACK_COUNT> m_LayoutCollapsed{};
	bool m_bHasStageRow = false;
	vector<LANE_BLOCK> m_Lanes;
	// 박스 순번 → 절대 행 번호다. HIDDEN_ROW면 접힌 트랙의 박스다.
	vector<size_t> m_BoxRows;
	vector<GROUP_FRAME> m_Groups;
	size_t m_iRowCount = 1u;
	uint64_t m_iContentEndMs = 0u;

	// 진행 중인 드래그와 세션이 계산한 미리보기다.
	COMPOSITION_DRAG m_Drag;
	COMPOSITION_DRAG_PREVIEW m_DragPreview;
	bool m_bDragPreviewValid = false;
	uint64_t m_iDragDocumentRevision = 0u;
	string m_strDragItemId;

	CTimelineMarquee m_Marquee;
	// 사각 선택 판정용 버퍼다. 프레임마다 비우고 다시 채워 할당을 재사용한다.
	vector<HIT_RECT> m_HitRects;
	string m_strStatus;
};

NS_END
