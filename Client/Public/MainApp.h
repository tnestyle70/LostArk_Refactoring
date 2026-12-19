#pragma once

// Client.cpp의 메인 루프와 제품 레벨·도구의 생성, 프레임, 종료 순서를 연결한다.

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "ClientFrameHost.h"

NS_BEGIN(Client)

class CClientLevel_Manager;

// Update 순서
//   Level 전환(AI 응답·도구 차용 해제) → 제품 입력 사이 F1/F7·도구 입력 → 네트워크
//   → 레이드 준비 → Engine의 현재 Level → 월드 연출과 미리보기 → DevTool → 카메라·HUD
// wWinMain이 소유한다. 새 Level 활성화와 각 도메인의 프레임 순서는 이 셸에서 결정한다.
class CMainApp final
{
private:
	// Create가 빈 소유자만 만든다. 실패할 수 있는 준비는 Initialize가 맡는다.
	CMainApp();

public:
	// wWinMain의 지역 소유자나 생성 도중의 임시 소유자가 사라질 때 Free를 호출한다.
	~CMainApp();
	// 프레임 호스트와 레벨 관리자의 생성·종료 순서는 실행 진입점이 보유한 CMainApp 하나가 맡는다.
	CMainApp(const CMainApp&) = delete;
	CMainApp& operator=(const CMainApp&) = delete;

public:
	// wWinMain이 Timer_60으로 잰 경과 시간(초)을 넘긴다. 제품 입력과 네트워크를 처리한 뒤 도구 미리보기와 최종 HUD를 갱신한다.
	void Update(f32_t fTimeDelta);
	// wWinMain이 Update 직후 호출한다. 앞선 렌더 단계가 실패해도 Render_End를 거치고, 실패 HRESULT는 프레임 루프를 끝낸다.
	HRESULT Render();

private:
	// UI와 도구가 소비한 키와 버튼을 현재 레벨의 명령 처리에서 제외한다.
	void Update_Input(f32_t fTimeDelta);
	// 수신 큐를 메인 스레드에서 처리한 뒤 현재 레벨이 갱신된 상태를 읽는다.
	void Update_Network();

private:
	// 렌더 실패 시에도 Render_End가 입력 점유를 해제한다. 성공한 프레임만 화면에 제출한다.
	HRESULT Render_Begin();
	HRESULT Render_Level();
	void Render_UI();
	HRESULT Render_End(HRESULT hrFrameResult);

public:
	// 소멸자에서 도구의 장면 차용을 먼저 끊는다. 엔진이 Loading 작업자를 정리한 뒤 작업자가 쓰던 이펙트 자원을 놓는다.
	void Free();

private:
	// 메인 스레드의 CoInitializeEx가 S_OK 또는 S_FALSE를 반환했을 때만 이 앱이 해제 한 번을 담당한다.
	bool_t m_bOwnsComInitialization = false;
	ComPtr<ID3D11Device> m_pDevice;
	ComPtr<ID3D11DeviceContext> m_pContext;
	unique_ptr<CClientLevel_Manager> m_pLevels;
	// 이 앱이 도구 수명을 소유한다. 도구가 차용하는 장면·장치는 도구보다 오래 산다.
	unique_ptr<IClientFrameHost> m_pFrameHost;

public:
	// Create에서 장치·제품 자원·도구를 준비하고 로비 Loading으로 전환한다. 준비를 마친 단계는 Free에서 정리한다.
	HRESULT Initialize(CLIENT_FRAME_HOST_FACTORY pCreateHost);

private:
	// Initialize가 주 창의 실제 픽셀 크기로 엔진을 준비한다. 이후 Level과 도구가 쓸 장치·컨텍스트를 앱 멤버에 받는다.
	HRESULT Ready_DeviceAndSettings();

	// 첫 Loading과 이후 레벨이 공통으로 복제할 원형은 STATIC에 한 번만 등록한다.
	HRESULT Ready_Prototype_For_Static();
	// Loader가 읽을 게임 정의를 준비한다. 필수 이펙트와 선택 자료의 실패 조건은 각각 유지한다.
	HRESULT Ready_Catalogs();
	HRESULT Ready_Level(LEVEL eStartLevelID);

public:
	// Client.cpp의 wWinMain이 주 창을 만든 뒤 호출한다. 초기화에 실패하면 지역 소유자가 앱을 정리하고 빈 포인터를 돌려준다.
	static unique_ptr<CMainApp> Create(CLIENT_FRAME_HOST_FACTORY pCreateHost);
};
NS_END
