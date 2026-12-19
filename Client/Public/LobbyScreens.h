#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"

NS_BEGIN(Client)

class CCharacterSelectWindowView;
class CSystemOptionWindowView;
class CUILayoutRuntime;

// 로비 배경·서버 선택·캐릭터 선택 창을 제품 UI가 함께 소유한다. 캐릭터 입장은 로비의 typed 명령으로 요청한다.
class CLobbyScreens final
{
private:
	CLobbyScreens& operator=(CLobbyScreens&&) noexcept;

public:
	CLobbyScreens();
	~CLobbyScreens();

public:
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Update_ProductInput
	void Update(bool_t inLobby, f32_t delta, CSystemOptionWindowView* options);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Submit_Portraits
	void Render_SelectionPortraits();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_LobbyText();
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Render_ProductWindowText
	void Render_SelectionText();
	// 대표 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update
	void Close_ForLoading();
	// 대표 호출 위치 · LevelTransitionService.cpp의 CLevelTransitionService::Return_ToCharacterSelect
	// true 값을 m_bOpenCharacterSelectOnLobby에 기록한다.
	void Request_ReturnToSelection()
	{
		m_bOpenCharacterSelectOnLobby = true;
	}
	// 대표 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update
	bool_t Is_SelectionOpen() const;
	// 복귀 로딩에서만 선택 창의 준비 단계를 차용한다. 수명은 앱의 UI 관리자가 보장한다.
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Find_LobbyReturnStage
	CCharacterSelectWindowView* Get_ReturnStage() const;

private:
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update
	void Update_LobbyButtons(f32_t fTimeDelta);
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Update
	void Update_CharacterSelectWindow(f32_t fTimeDelta, CSystemOptionWindowView* options);
	// 호출 위치 · LobbyScreens.cpp의 CLobbyScreens::Initialize
	void Load_LobbyServers();
	// LobbyScreens.cpp의 CLobbyScreens::Load_LobbyServers에서 bCountsSavedCharacters·bCreatable 필드에 값을 기록한다.
	// LobbyScreens.cpp의 CLobbyScreens::Render_LobbyText에서 bCountsSavedCharacters·strState 값을 읽는다.
	struct LOBBY_SERVER_ENTRY
	{
		wstring strName;
		wstring strState;
		wstring strTag;
		uint32_t iCharacterCount = 0;
		// 이 행의 인원 수를 CCharacterRoster의 현재 process-session 캐릭터 수로 표시할지 결정한다. 계정·디스크 저장 캐릭터 수가 아니다.
		bool_t bCountsSavedCharacters = false;
		bool_t bCreatable = true;
	};

	// Lobby_Layout.json의 반복 배경과 버튼을 소유한다. STATIC CUI_Sprite라 엔진 경로로 그려지고 Debug ImGui보다 아래에 있다.
	unique_ptr<CUILayoutRuntime> m_pLobbyBackgroundView = {nullptr};
	vector<LOBBY_SERVER_ENTRY> m_LobbyServers;
	int32_t m_iLobbySelectedServer = -1;
	// 로비 밖에서는 false다. 다음 로비 최초 프레임에 로고 도입부를 다시 시작한다.
	bool_t m_bLobbyWasActive = false;
	bool_t m_bTitleVisible = false;
	f32_t m_fLobbyLogoIntroElapsed = 0.f;
	// 로비의 "게임 시작" 버튼으로 여는 창을 보관한다. STATIC sprite를 갱신하고 선택 의도는 이 객체가 소비한다.
	unique_ptr<CCharacterSelectWindowView> m_pCharacterSelectWindowView = {nullptr};
	// 캐릭터 선택 복귀가 예약되면 도착한 로비에서 선택 창을 열도록 남기는 상태다.
	bool_t m_bOpenCharacterSelectOnLobby = false;

public:
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Initialize_ProductWindows
	void Initialize(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	// 호출 위치 · ClientUIFrame.cpp의 CClientUIManager::Release_LobbyScreensAfterEngine
	void Shutdown();
};

NS_END
