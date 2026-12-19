#pragma once

#include "Client_StdDefines.h"

// 캔버스와 편집 세션이 교환하는 한 프레임의 입력·결과다. 위치는 절대 ms, 이동량은 부호 있는 ms를 쓴다.
#include "CompositionWorkbenchTypes.h"
#include "CompositionEditTypes.h"

NS_BEGIN(Client)

class ISequencerDocument;

// 드래그 종류다. 박스 하나 이동은 MOVE, 선택 전체 이동은 MOVE_SELECTION이다.
enum class COMPOSITION_DRAG_MODE : uint8_t
{
	NONE,
	MOVE,
	MOVE_SELECTION,
	TRIM_START,
	TRIM_END,
	RESIZE_STAGE
};

// 진행 중인 드래그의 입력이다. 세션은 이 값으로 자기 문서 규칙의 미리보기와 확정 값을 같은 함수로 계산한다.
// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionTrim의 매개변수 형식으로 쓰인다.
struct COMPOSITION_DRAG final
{
	COMPOSITION_DRAG_MODE eMode = COMPOSITION_DRAG_MODE::NONE;
	// 누른 박스 ID다. RESIZE_STAGE이면 Stage ID다.
	string strBoxId;
	COMPOSITION_TRACK eTrack = COMPOSITION_TRACK::ANIMATION;
	// 드래그 시작 때 화면에 보인 시각(절대 ms)이다.
	int64_t iOriginStartMs = 0;
	int64_t iOriginDurationMs = 0;
	// 마우스 이동량을 ms로 바꾼 값이다. 어떤 제한도 적용하지 않은 원래 값이다.
	int64_t iDeltaMs = 0;
	// 누른 순간의 마우스 시각(ms, 0 이상)이다. 놓은 위치로 대상 Stage를 고르는 세션이 쓴다.
	int64_t iPointerStartMs = 0;
};

// 세션이 계산한 드래그 미리보기다.
// MOVE_SELECTION은 선택 박스 전부에 같은 iMoveDeltaMs를, 나머지는 누른 박스 하나의 새 구간을 쓴다.
// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Preview_CompositionDrag의 매개변수 형식으로 쓰인다.
struct COMPOSITION_DRAG_PREVIEW final
{
	int64_t iMoveDeltaMs = 0;
	int64_t iStartMs = 0;
	int64_t iDurationMs = 0;
};

// 시퀀서가 이번 프레임에 돌려주는 편집 요청 종류다. 세션이 행 참조를 놓은 뒤 기존 편집 함수로 적용한다.
enum class COMPOSITION_SEQUENCER_EDIT_KIND : uint8_t
{
	// 새 선택이다. bAdditive면 BoxIds·StageIds를 현재 선택에 더하거나 뺀다. 빈 목록 + !bAdditive는 선택 해제다.
	SELECT,
	// 드래그를 놓았다. Drag에 마지막 입력이 있다.
	COMMIT_DRAG,
	DELETE_SELECTION,
	SELECT_ALL,
	// 선택 Stage를 iDirection(-1/+1)만큼 옮긴다.
	MOVE_STAGE,
	// 눈금자에서 재생 위치를 바꿨다.
	SET_CURSOR
};

// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Apply_CompositionSelection의 매개변수 형식으로 쓰인다.
struct COMPOSITION_SEQUENCER_EDIT final
{
	// 문서 명령이면 성공·거절에 관계없이 한 번 소비한다. 이후 빌린 행을 다시 사용하지 않는다.
	bool Dispatch_DocumentCommand(ISequencerDocument& document, string& status) const;
	// 한 순서열에 담아 선택 변경과 문서 쓰기의 처리 순서를 보존한다.
	variant<COMPOSITION_SEQUENCER_EDIT_KIND, COMPOSITION_EDIT_COMMAND> operation =
		COMPOSITION_SEQUENCER_EDIT_KIND::SELECT;
	vector<string> BoxIds;
	vector<string> StageIds;
	// 상세 창이 보여 줄 박스 또는 Stage ID다. 비면 상세 대상을 바꾸지 않는다.
	string strFocusId;
	bool bFocusIsStage = false;
	bool bAdditive = false;
	// 사각 선택 결과다. 현재 선택에 더하고 마지막 박스로 상세 대상을 맞춘다(클릭 토글과 구분).
	bool bMarquee = false;
	// COMMIT_DRAG이면 마지막 드래그 입력이다. SELECT이면 같은 누름으로 시작한 드래그이며 eMode가 NONE이면 드래그 없이 고른 것이다.
	COMPOSITION_DRAG Drag;
	int32_t iDirection = 0;
	uint32_t iCursorMs = 0u;
};

// 사각 선택이 박스를 고르는 규칙이다. WHOLE_TIME_RANGE는 시간 구간 전체를 감싼 박스만 고른다.
// 쿠크는 짧은 공격 구간을 고를 때 오래 유지되는 Logic·World가 함께 잡히지 않게 이 규칙을 쓴다.
enum class COMPOSITION_MARQUEE_POLICY : uint8_t
{
	INTERSECTION,
	WHOLE_TIME_RANGE
};

// 세션이 매 프레임 넘기는 값이다.
// ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline에서 지역 선언에 쓰는 형식이다.
struct COMPOSITION_SEQUENCER_FRAME final
{
	// 재생 위치(ms)다. bCursorLive면 재생 중인 노란 선으로 그린다.
	uint32_t iCursorMs = 0u;
	bool bCursorLive = false;
	// false면 선택만 허용하고 이동·자르기·삭제를 막는다(서버 재생 중, 저장 중 등).
	bool bCanEdit = true;
	// 독립 캔버스가 중복 단축키를 받는다. 공통 도구에서는 문서 패널이 한 번 제출한다.
	bool bOwnsDuplicateShortcut = false;
	bool bCanScrub = true;
	// 방향키로 선택 Stage를 옮길 수 있다.
	bool bCanReorderStages = false;
	// 선택 전체 이동 박스의 손잡이를 잡으면 선택 전체 이동 대신 그 박스 하나를 자르고,
	// 드래그 없이 놓으면 선택을 그 박스 하나로 줄인다. false면 손잡이 위치와 관계없이 선택 전체를 옮긴다.
	bool bHandleBeforeSelectionMove = false;
	COMPOSITION_MARQUEE_POLICY eMarqueePolicy = COMPOSITION_MARQUEE_POLICY::INTERSECTION;
};

// 드래그 미리보기를 세션이 계산하게 하는 연결이다.
// 원본 clip 길이·Stage 안 위치·그룹 이동 같은 문서별 제한은 세션의 기존 함수가 그대로 적용한다.
class ICompositionSequencerHost
{
public:
	virtual ~ICompositionSequencerHost() = default;
	// false면 시퀀서가 드래그를 취소하고 outStatus를 표시한다. 문서는 바꾸지 않는다.
	virtual bool Preview_CompositionDrag(
		const COMPOSITION_DRAG& drag, COMPOSITION_DRAG_PREVIEW& outPreview, string& outStatus) = 0;
};

NS_END
