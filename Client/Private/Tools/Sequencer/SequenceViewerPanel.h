#pragma once

#include "Client_StdDefines.h"
#include "SequenceViewerCatalog.h"

NS_BEGIN(Client)

class CSequencePlaybackSession;
class CActionWorkbenchSessions;

// 창의 검색·선택·편집기 대기를 소유한다. 네트워크 응답은 공용 재생 세션이 창 표시와 무관하게 소비한다.
class CSequenceViewerPanel final
{
public:
	CSequenceViewerPanel(
		ISequenceViewerCommands& commands, CSequencePlaybackSession& playback, CActionWorkbenchSessions& workbenches);

public:
	// 호출 위치 · SequenceViewerCommands.cpp의 CDevTool_Manager::Render_SequenceViewer
	void Render_Tools();
	// 호출 위치 · SequenceViewerCommands.cpp의 CDevTool_Manager::Update_SequenceViewer
	void Update();

	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	// m_iSequenceViewerPendingEditorAction 값이 0 이상인지 확인한다.
	bool Has_PendingEditorAction() const
	{
		return m_iSequenceViewerPendingEditorAction >= 0;
	}

private:
	// 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Render_Tools
	void Refresh();
	// 대표 호출 위치 · SequenceViewerPanel.cpp의 CSequenceViewerPanel::Update
	void Execute(int action);
	ISequenceViewerCommands& m_Commands;
	CSequencePlaybackSession& m_SequencePlayback;
	CActionWorkbenchSessions& m_ActionWorkbenches;
	CSequenceViewerCatalog m_Catalog;
	string m_SequenceViewerSelection;
	string m_SequenceViewerStatus;
	array<char, 256> m_SequenceViewerSearch{};
	bool m_bSequenceViewerLoaded = false;
	int m_iSequenceViewerArea = 0, m_iSequenceViewerKind = 0;
	int m_iSequenceViewerPendingEditorAction = -1;
	std::chrono::steady_clock::time_point m_SequenceViewerPendingDeadline{};

};

NS_END
