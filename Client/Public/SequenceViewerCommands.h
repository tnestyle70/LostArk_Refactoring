#pragma once

#include "Client_Defines.h"
#include "DeveloperToolId.h"

NS_BEGIN(Client)
class CMapTool;

// 한 번의 목록 갱신에서 같은 인덱스의 stable ID와 표시 이름을 읽는다. 저장소의 수명은 앱이 보장한다.
struct SEQUENCE_VIEWER_VALTAN_OPTIONS
{
	const vector<string>& ids;
	const vector<string>& labels;
};

// Viewer는 다른 창의 생성·표시나 레벨 수명을 직접 소유하지 않는다. 앱에 필요한 명령만 전달한다.
class ISequenceViewerCommands
{
public:
	// 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Render_Tools
	virtual bool Request_LevelNavigation(LEVEL target) = 0;
	// 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Execute
	virtual void Open_SequenceViewerBoss(DEBUG_TOOL tool) = 0;
	// 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Execute
	virtual CMapTool* Open_SequenceViewerMap() = 0;
	virtual SEQUENCE_VIEWER_VALTAN_OPTIONS Read_SequenceViewerValtanOptions() = 0;

protected:
	// ISequenceViewerCommands의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	~ISequenceViewerCommands() = default;
};

NS_END
