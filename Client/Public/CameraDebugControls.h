#pragma once
#include "Client_StdDefines.h"

NS_BEGIN(Client::CameraDebugControls)
// 현재 Level의 자유 카메라 속도를 조절한다. F1 촬영용 Release 카메라도 같은 화면을 사용한다.
// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
void Render();
NS_END
