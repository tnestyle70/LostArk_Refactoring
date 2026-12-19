#pragma once

#include "Client_StdDefines.h"

struct ID3D11Device;
struct ID3D11DeviceContext;

NS_BEGIN(Client)

class CCharacterPreviewPanel;
class CGuideAITool;
class CMaharakaAITool;
class CHUDLayoutTool;
class CEquipmentAuthoringTool;
class CLevelNavigationDebug;

// 개발 도구의 지연 생성과 숨긴 창의 요청 진행을 소유한다. Guide 월드 피킹과 두 AI 창의
// 입력 포커스 중재는 기존 앱 바인딩이 현재 세션만 차용하며 열기 자체는 이 객체가 담당한다.
class CDeveloperEditorPanels final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CDeveloperEditorPanels& operator=(const CDeveloperEditorPanels&) = delete;

	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	// m_Guide이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CGuideAITool* Guide() const
	{
		return m_Guide.get();
	}
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MaharakaAI
	// m_Maharaka이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CMaharakaAITool* Maharaka() const
	{
		return m_Maharaka.get();
	}
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	void Open_Guide();
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	void Open_Maharaka();
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	void Prepare_Colosseum();
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_AI
	void Update_AI();
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Deactivate_Authoring
	void Release_AI();

#ifdef _DEBUG
	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Ready_DebugTools
	void Ensure_HUDLayout(ID3D11Device* device, ID3D11DeviceContext* context);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ProductOverlays
	void Render_HUDPreview(const string& classId);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_RenderingAndLayout
	void Render_HUDLayout(const function<void()>& focus);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ProductOverlays
	void Render_NavigationOverlay();
	// 호출 위치 · LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls
	void Render_NavigationControls();
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	void Ensure_Equipment(
		ID3D11Device* device, ID3D11DeviceContext* context, const shared_ptr<CCharacterPreviewPanel>& preview);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_DebugInspectors
	void Render_Equipment(const function<void()>& focus, const function<bool()>& ownsInput);
#endif
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Sync_ActiveLevel
	void On_LevelChanged();
	// 장비 창은 공용 미리보기를 차용한다. 앱이 미리보기를 해제하기 전에 먼저 정리한다.
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Release_Equipment();
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Release_HUDLayoutAndNavigation();

private:
	static bool Is_ConnectedMaharaka();
	void Ensure_Maharaka();
	unique_ptr<CGuideAITool> m_Guide;
	unique_ptr<CMaharakaAITool> m_Maharaka;
#ifdef _DEBUG
	unique_ptr<CHUDLayoutTool> m_HUDLayout;
	unique_ptr<CEquipmentAuthoringTool> m_Equipment;
	unique_ptr<CLevelNavigationDebug> m_Navigation;
#endif

public:
	CDeveloperEditorPanels();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CDeveloperEditorPanels(const CDeveloperEditorPanels&) = delete;
	~CDeveloperEditorPanels();
};
NS_END
