#pragma once

#include "Client_StdDefines.h"
#include "SequenceViewerCommands.h"

NS_BEGIN(Client)

class CActionWorkbenchSessions;
class CAuthoringPreviewSession;
class CToolWorkspace;

// F1·Viewer·Effect가 동일한 stable 패턴 선택과 제출 결과를 사용한다.
class CValtanCompletePlayPanel final
{
public:
	CValtanCompletePlayPanel(
		CActionWorkbenchSessions& workbenches, CToolWorkspace& workspace, CAuthoringPreviewSession& preview);

public:
	bool Select_Pattern(const string& id);
	const string& Get_SelectedPatternId() const;
	bool Try_PlaySelected(string& status);
	// 호출 위치 · SequenceViewerCommands.cpp의 CDevTool_Manager::Read_SequenceViewerValtanOptions
	SEQUENCE_VIEWER_VALTAN_OPTIONS Read_Options();
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Render();

private:
	void Refresh_Options();
	CActionWorkbenchSessions& m_ActionWorkbenches;
	CToolWorkspace& m_ToolWorkspace;
	CAuthoringPreviewSession& m_AuthoringPreview;
	vector<string> m_CompletePlayPatternIds;
	vector<string> m_CompletePlayPatternLabels;
	string m_strCompletePlayPatternId;
	bool m_bCompletePlayPatternLoadAttempted = false;
	bool m_bCompletePlayStatusTracking = false;
	string m_strCompletePlayTrackedPatternId;
	string m_strCompletePlayStatus = "Select a saved semantic pattern, then submit Complete Play to the Server.";

};
NS_END
