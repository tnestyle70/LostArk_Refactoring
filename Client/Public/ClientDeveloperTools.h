#pragma once

#include "Client_StdDefines.h"
#include "DeveloperToolCommands.h"

NS_BEGIN(Client)

struct WORLD_SEQUENCE_SUBTITLE_SAMPLE;

// Level과 도구가 앱 수명의 편집 명령을 조회한다. 실제 창과 세션은 MainApp의 매니저가 보유한다.
class CClientDeveloperTools final
{
public:
	static CClientDeveloperTools& Get();
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CClientDeveloperTools& operator=(const CClientDeveloperTools&) = delete;
	// 호출 위치 · MainApp.cpp의 CMainApp::Initialize
	bool Bind_Authoring(IWorkbenchPlaybackCommands& playback, IWorldAuthoringCommands* world);
	// 명령 노출을 먼저 끝내고, 마지막 도구가 사라질 때까지 새 앱의 바인딩을 막는다.
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Deactivate_Authoring
	void Deactivate_Commands();
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	void Unbind_Authoring(const IWorkbenchPlaybackCommands& playback);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render
	IWorkbenchPlaybackCommands* Find_PlaybackCommands() const;
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::SetOpen (반환값을 app에 저장)
	IWorldAuthoringCommands* Find_WorldCommands() const;
#ifdef _DEBUG
	// 호출 위치 · ScenePresentation.cpp의 CScenePresentation::Render_Subtitles
	void Collect_MapPreviewSubtitles(vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE>& out) const;
#endif
private:
	IWorkbenchPlaybackCommands* m_Playback = nullptr;
	IWorldAuthoringCommands* m_World = nullptr;
	bool m_CommandsActive = false;

public:
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CClientDeveloperTools(const CClientDeveloperTools&) = delete;

private:
	// CClientDeveloperTools의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CClientDeveloperTools() = default;
};
NS_END
