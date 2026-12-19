#include "DevTool_Manager.h"
#include "Shared_Macros.h"
#include "SequenceViewerPanel.h"
#include "MapTool.h"

NS_BEGIN(Client)

void CDevTool_Manager::Render_SequenceViewer()
{
	m_pSequenceViewer->Render_Tools();
}

void CDevTool_Manager::Update_SequenceViewer()
{
	m_pSequenceViewer->Update();
}

// 입력 tool를 Open_DebugTool에 전달한다.
void CDevTool_Manager::Open_SequenceViewerBoss(DEBUG_TOOL tool)
{
	// 판단 1. Open_DebugTool의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 Set_DebugToolVisible을 호출한다.
	if (SUCCEEDED(Open_DebugTool(tool)))
	{
		Set_DebugToolVisible(tool, true);
	}
}

// MAP 디버그 도구를 연 뒤 실제 작업공간의 맵 도구를 반환해 시퀀스 뷰어가 같은 인스턴스를 사용하게 한다.
// 가상 호출 경로 · ISequenceViewerCommands::Open_SequenceViewerMap(SequenceViewerCommands.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
CMapTool* CDevTool_Manager::Open_SequenceViewerMap()
{
	// 판단 1. Set_DebugToolVisible 호출은 Find_Map 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (FAILED(Open_DebugTool(DEBUG_TOOL::MAP)) || !m_ToolWorkspace.Find_Map())
	{
		return nullptr;
	}

	Set_DebugToolVisible(DEBUG_TOOL::MAP, true);

	return m_ToolWorkspace.Find_Map();
}

// 가상 호출 경로 · ISequenceViewerCommands::Read_SequenceViewerValtanOptions(SequenceViewerCommands.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
SEQUENCE_VIEWER_VALTAN_OPTIONS CDevTool_Manager::Read_SequenceViewerValtanOptions()
{
	return m_ValtanCompletePlay.Read_Options();
}

NS_END
