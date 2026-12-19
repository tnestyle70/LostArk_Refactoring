#pragma once

#include "Client_StdDefines.h"
#include <WinSock2.h>
#include "DeveloperToolId.h"

NS_BEGIN(Client)

class CDevTool_Manager;

// 표의 순서는 허브 버튼 순서다. focusOrder는 별도 콤보에 보이는 순서이며 0이면 콤보에서 제외한다.
struct DEVELOPER_TOOL_REGISTRATION final
{
	DEBUG_TOOL tool;
	const char* label;
	HRESULT (*activate)(CDevTool_Manager&, DEBUG_TOOL, bool);

	const char* Focus_Label() const
	{
		return focusLabel ? focusLabel : label;
	}
	unsigned focusOrder = 0;
	bool inHub = true;
	bool canPrepare = false;
	bool takesInput = true;
	DEBUG_TOOL activationParent = DEBUG_TOOL::NONE;
	DEBUG_TOOL windowAlias = DEBUG_TOOL::NONE;
	const char* focusLabel = nullptr;
};

// 모든 뷰는 프로세스 수명의 읽기 전용 등록표를 참조한다. Release에 없는 도구나 잘못된 ID는 nullptr다.
span<const DEVELOPER_TOOL_REGISTRATION> Get_DeveloperTools();
const DEVELOPER_TOOL_REGISTRATION* Find_DeveloperTool(DEBUG_TOOL tool);
#ifdef _DEBUG
span<const DEVELOPER_TOOL_REGISTRATION* const> Get_DeveloperFocusOptions();
#endif
NS_END
