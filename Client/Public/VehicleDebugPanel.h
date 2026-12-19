#pragma once

#ifdef _DEBUG
#include "Client_Defines.h"

NS_BEGIN(Client)
class CPlayerController;

// 개발 도구가 종료까지 소유한다. 창을 숨기거나 Level을 바꿔도 세 속도·저장 기준·게시 작업의
// 관찰 HANDLE을 유지한다. 탑승 명령은 클릭 당시 Level의 플레이어 controller로 전달한다.
class CVehicleDebugPanel final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CVehicleDebugPanel& operator=(const CVehicleDebugPanel&) = delete;
	// CVehicleDebugPanel의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	// 생성 위치 · CDevTool_Manager::VehiclePanel(DevToolWindows.cpp)에서 이 형식의 소유 객체를 생성한다.
	CVehicleDebugPanel() = default;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CVehicleDebugPanel(const CVehicleDebugPanel&) = delete;
	~CVehicleDebugPanel();

	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Render(const function<CPlayerController*()>& activeController);

private:
	// 대표 호출 위치 · VehicleDebugPanel.cpp의 CVehicleDebugPanel::Poll
	void Load();
	// 호출 위치 · VehicleDebugPanel.cpp의 CVehicleDebugPanel::Render
	void Start(bool publish);
	// 호출 위치 · VehicleDebugPanel.cpp의 CVehicleDebugPanel::Render
	void Poll();
	float m_Speeds[3]{10.f, 16.f, 8.f};
	float m_Baseline[3]{10.f, 16.f, 8.f};
	bool m_Loaded = false;
	HANDLE m_Process = nullptr;
	string m_Status;

};
NS_END
#endif
