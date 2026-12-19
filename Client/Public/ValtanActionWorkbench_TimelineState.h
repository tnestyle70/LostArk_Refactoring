#pragma once
#include "Client_StdDefines.h"

NS_BEGIN(Client)
// 시간축 창의 표시 상태다. 드래그·사각 선택은 공용 시퀀서(CCompositionSequencer)가 소유한다.
// ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline에서 maximized·pixelsPerSecond 필드에 값을 기록한다.
// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SequencerWindow에서 maximized 값을 읽는다.
struct VALTAN_TIMELINE_PANEL_STATE final
{
	bool maximized = false;
	int groupMoveMs = 0;
	float pixelsPerSecond = 120.f;
};
NS_END
