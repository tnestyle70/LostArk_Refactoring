#include "ClientDeveloperTools.h"
#include "Client_StdDefines.h"

// 처음 호출될 때 생성한 함수 지역 CClientDeveloperTools 인스턴스를 이후 호출에서도 같은 참조로 돌려준다.
// 호출 위치 · CAnimation_Tool::Poll_ValtanPatternCreateCommand(Animation_Tool_PatternAuthoring.cpp)
CClientDeveloperTools& CClientDeveloperTools::Get()
{
	static CClientDeveloperTools service;

	return service;
}

NS_BEGIN(Client)
// true 값을 m_CommandsActive에 기록한다.
bool CClientDeveloperTools::Bind_Authoring(IWorkbenchPlaybackCommands& playback, IWorldAuthoringCommands* world)
{
	if (m_Playback)
	{
		return false;
	}

	m_Playback = &playback;
	m_World = world;
	m_CommandsActive = true;

	return true;
}

void CClientDeveloperTools::Deactivate_Commands()
{
	m_CommandsActive = false;
}

// false 값을 m_CommandsActive에 기록한다.
void CClientDeveloperTools::Unbind_Authoring(const IWorkbenchPlaybackCommands& playback)
{
	if (m_Playback != &playback)
	{
		return;
	}

	m_CommandsActive = false;
	m_Playback = nullptr;
	m_World = nullptr;
}

// 직접 호출 · CAnimation_Tool::Poll_ValtanPatternCreateCommand(Animation_Tool_PatternAuthoring.cpp)
// m_CommandsActive이면 m_Authoring 값을 선택하고 그 밖에는 nullptr 값을 돌려준다.
IWorkbenchPlaybackCommands* CClientDeveloperTools::Find_PlaybackCommands() const
{
	return m_CommandsActive ? m_Playback : nullptr;
}

// 직접 호출 · CMapTool::Render_Inspector(MapTool.cpp)
// 디버그 빌드에서 월드 명령이 활성인 경우에만 저작 대상을 반환한다. 그 밖에는 nullptr다.
IWorldAuthoringCommands* CClientDeveloperTools::Find_WorldCommands() const
{
	return m_CommandsActive ? m_World : nullptr;
}
NS_END

// 입력 out를 m_Authoring->Collect_MapPreviewSubtitles에 전달한다.
#ifdef _DEBUG
void CClientDeveloperTools::Collect_MapPreviewSubtitles(vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE>& out) const
{
	if (m_CommandsActive && m_World)
	{
		m_World->Collect_MapPreviewSubtitles(out);
	}
}
#endif
