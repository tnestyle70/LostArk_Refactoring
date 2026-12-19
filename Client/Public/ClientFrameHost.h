#pragma once

#include <WinSock2.h>
#include "Engine_Defines.h"
#include "ClientEntry.h"
#include "Client_Defines.h"
#include "ILevelFrameTools.h"

NS_BEGIN(Client)

// 두 실행 파일은 장치·레벨·네트워크를 공유하는 같은 루프에 서로 다른 프레임 소비자를 주입한다.
// 레벨과 장치는 호스트보다 오래 살며, 종료 때 차용 해제와 GPU 창 정리를 분리한다.
class IClientFrameHost : public ILevelFrameTools, public IToolFrameOutput
{
public:
	virtual HRESULT Initialize_Host() = 0;
	virtual void Update_PublishJobs()
	{
	}
	virtual void Update_AuthoringPreviews(float)
	{
	}
	virtual void Render() = 0;
	virtual void Deactivate_Authoring()
	{
	}
	virtual void Release_AuthoringTools()
	{
	}
	virtual void Release_ToolWindows() = 0;
	virtual void Shutdown_ImGui() = 0;
};

NS_END
