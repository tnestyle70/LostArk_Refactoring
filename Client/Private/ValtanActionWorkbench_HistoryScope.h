#pragma once

#include "ValtanActionWorkbench.h"

// 편집 세션 프레임 밖에서 호출된 도메인 명령도 한 건의 Undo로 닫는다.
struct Client::CValtanActionWorkbench::HISTORY_SCOPE final
{
	CValtanActionWorkbench& owner;
	bool standalone;
	// 독립 편집일 때만 편집 이력을 시작한다. 이미 진행 중인 묶음 편집에는 별도 이력을 만들지 않는다.
	explicit HISTORY_SCOPE(CValtanActionWorkbench& value)
		: owner(value),
		  standalone(!value.m_bWorkbenchFrameActive && !value.m_FrameHistoryBefore && !value.m_EditHistory.Is_Pending())
	{
		if (standalone)
		{
			owner.Begin_EditHistory();
		}
	}
	// 독립 편집으로 시작한 범위만 이력에 완료 처리해 하나의 되돌리기 단위를 닫는다.
	~HISTORY_SCOPE()
	{
		if (standalone)
		{
			owner.Finish_EditHistory(true);
		}
	}
};
