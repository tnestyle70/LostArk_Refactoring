#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

class CRenderingProfileService;
class CKoukuSaydonPresentationPlayer;
class CClientPresentationResources;
class ILevelSceneTools;

// 캐릭터 화면과 관문이 잠시 소유하는 장면 설정을 추적한다. 실제 profile catalog와 장치 설정은 기존 서비스가 소유한다.
class CScenePresentation final
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CScenePresentation& operator=(const CScenePresentation&) = delete;
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CScenePresentation(const CScenePresentation&) = delete;

private:
	// CScenePresentation의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	CScenePresentation() = default;

public:
	static CScenePresentation& Get();
	// 호출 위치 · MainApp.cpp의 CMainApp::Update_Input
	// m_strSceneProfileBeforeCustomizing에 원소가 있으면 true를 반환한다.
	bool Has_CustomizingProfileOverride() const
	{
		return !m_strSceneProfileBeforeCustomizing.empty();
	}
	// 호출 위치 · MainApp.cpp의 CMainApp::Update_Input
	void Update_CustomizingSceneProfile(CRenderingProfileService& profiles);
	// 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Update_Presentation
	void Update_CameraEnvironment(f32_t fTimeDelta, CRenderingProfileService& profiles, bool_t characterSelectOpen);
	// 수신된 레이드 승인·요청을 소진한 뒤 Engine이 같은 프레임에 소비한다.
	// 호출 위치 · MainApp.cpp의 CMainApp::Update
	void Update_RaidRequests();
	// Engine 갱신이 끝난 보스·카드·환경을 제품 시계에 반영한다. 장치와 플레이어 수명은 앱이 보유한다.
	// 호출 위치 · MainApp.cpp의 CMainApp::Update
	void Update_World(
		f32_t delta,
		const ComPtr<ID3D11Device>& device,
		const ComPtr<ID3D11DeviceContext>& context,
		CClientPresentationResources& resources,
		ILevelSceneTools& tools);
	// 호출 위치 · MainApp.cpp의 CMainApp::Render_Level
	void Submit_World(const CRenderingProfileService& profiles);
	// 제품과 Debug 미리보기의 자막을 한 번만 투영한다. 재생 소스는 현재 프레임에만 차용한다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductText
	void Render_Subtitles(const CKoukuSaydonPresentationPlayer* koukuPlayer) const;

private:
	// 호출 위치 · ScenePresentation.cpp의 CScenePresentation::Update_CameraEnvironment
	void Update_ClassShowcaseShadowFocus();
	// 캐릭터 생성의 어두운 무대 프로필을 활성화하기 전 ID다. 열기/닫기 전환에서만 프로필을 바꾼다.
	string m_strSceneProfileBeforeCustomizing;
	bool_t m_bClassShowcaseShadowFocusActive = false;
	float4_t m_vShadowFocusBeforeClassShowcase{};
	float4_t m_vClassShowcaseShadowFocus{};

public:
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	void Shutdown();
};

NS_END
