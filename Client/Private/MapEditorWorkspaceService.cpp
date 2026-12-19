#include "MapEditorWorkspaceService.h"
#include "Client_StdDefines.h"

// 프로세스 수명의 두 독립 플래그다. Level·MapTool 인스턴스를 저장하지 않는다.
static atomic_bool g_isRequested = false;
static atomic_bool g_isActive = false;

NS_BEGIN(Client)
// 호출자가 요청만 게시한다. 여기서 Level 전환이나 자원 생성은 하지 않는다.
// 호출 위치 · Level_Lobby.cpp의 CLevel_Lobby::Consume_EnterAccepted
void CMapEditorWorkspaceService::Request()
{
	g_isRequested.store(true, std::memory_order_release);
}

// 활성부터 해제한 뒤 요청을 해제한다.
// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
void CMapEditorWorkspaceService::Cancel()
{
	g_isActive.store(false, std::memory_order_release);
	g_isRequested.store(false, std::memory_order_release);
}

// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
bool_t CMapEditorWorkspaceService::Is_Requested()
{
	return g_isRequested.load(std::memory_order_acquire);
}

// Development가 초기화 성공을 게시한다.
// 호출 위치 · Level_Development.cpp의 CLevel_Development::Initialize
void CMapEditorWorkspaceService::Set_Active(const bool_t isActive)
{
	// 판단 1. 비활성화만 하면 재진입 요청은 보존된다.
	g_isActive.store(isActive, std::memory_order_release);

	if (isActive)
	{
		g_isRequested.store(true, std::memory_order_release);
	}
}

// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Save_Navigation
bool_t CMapEditorWorkspaceService::Is_Active()
{
	return g_isActive.load(std::memory_order_acquire);
}
NS_END
