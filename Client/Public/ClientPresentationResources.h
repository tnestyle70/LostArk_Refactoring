#pragma once

#include "Client_StdDefines.h"
#include "Client_Defines.h"
#include "RenderingProfileService.h"
#include "LightResourceCatalog.h"

NS_BEGIN(Client)

class CKoukuSaydonPresentationPlayer;

// Build_FrameSample이 현재 Level과 열린 화면에서 하나를 선택한다. F1은 이 값으로 로딩·입장 대기·실제 조작 단계를 표시한다.
enum class CLIENT_PHASE
{
	UNAVAILABLE,
	LOADING,
	LOBBY_TITLE,
	LOBBY_ROSTER,
	SERVER_START,
	ENTRY_APPROVAL,
	CLASS_BROWSE,
	CLASS_TRIAL,
	CLASS_SHOWCASE,
	CLASS_CREATION,
	CINEMATIC,
	WORLD
};

// Build_FrameSample이 Update 종료 시 레벨, 수신 세대, UI 점유를 한 표본에 담는다. F1은 그 뒤 Render 중에 생긴 점유와 구별해 표시한다.
struct CLIENT_FRAME_SAMPLE final
{
	// DeveloperHubPanel.cpp의 F1 창이 이전·현재 phase를 표시할 때 읽는 정적 문자열이다.
	const char* Get_PhaseName() const;
	LEVEL level = LEVEL::END;
	CLIENT_PHASE phase = CLIENT_PHASE::UNAVAILABLE;
	uint64_t worldGeneration = 0u;
	// 같은 프레임의 서버 상태에서 고른 정적 표시 문자열이다. 다른 레벨에는 관문이 없다.
	const char* koukuRaidPhase = nullptr;
	bool connected = false;
	bool transitionPending = false;
	bool pointerClaimed = false;
	bool textInputActive = false;
};

// Update_Presentation이 current를 previous에 보관하고 새 표본으로 교체한다. F1은 두 레벨·단계·월드 세대를 비교해 방금 지난 전환을 표시한다.
struct CLIENT_FRAME_STATE final
{
	CLIENT_FRAME_SAMPLE previous;
	CLIENT_FRAME_SAMPLE current;
};

// 앱 수명에 귀속된 제품 표현 자원이다. 장면과 저작 세션이 한 플레이어·지정된 프로필을 함께 차용한다.
class CClientPresentationResources final
{
public:
	// CClientLevel_Manager의 값 멤버로 생성한다. 게시 프로필 읽기와 재생기 생성은 별도 단계에 둔다.
	CClientPresentationResources();
	// Level 매니저의 수명이 끝날 때 남아 있는 재생기와 앱에서 읽은 프로필·조명 목록을 함께 해제한다.
	~CClientPresentationResources();

public:
	// 월드와 도구의 미리보기가 끝난 뒤 카메라와 HUD를 확정하고 F1용 표본을 보관한다.
	void Update_Presentation(f32_t dt);
	const CLIENT_FRAME_STATE& Get_FrameState() const
	{
		return m_Frame;
	}

	// CMainApp::Render_UI 등이 이미 만든 레이드 재생기를 잠시 빌려 쓴다. 생성 전이나 Release_RaidPlayer 이후에는 nullptr가 돌아온다.
	CKoukuSaydonPresentationPlayer* Find_RaidPlayer() const
	{
		return m_RaidPlayer.get();
	}
	// ClientWorldFrame.cpp의 CScenePresentation::Update_World 등이 호출한다. 최초 요청 때 device·context와 활성 프로필을 연결하고 이후에는 같은 재생기를 돌려준다.
	CKoukuSaydonPresentationPlayer& Ensure_RaidPlayer(
		const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context);
	// CMainApp::Free 또는 월드 연출 종료 경로에서 재생 중인 상태를 Reset하고 소유권을 해제한다. 이때까지 빌린 포인터의 수명도 끝난다.
	void Release_RaidPlayer();
	CRenderingProfileService Profiles;
	CLightResourceCatalog Lights;
	string ProfileStatus = "Rendering profiles are loaded from the published runtime catalog.";

private:
	CLIENT_FRAME_SAMPLE Build_FrameSample() const;

private:
	unique_ptr<CKoukuSaydonPresentationPlayer> m_RaidPlayer;
	CLIENT_FRAME_STATE m_Frame;

public:
	// MainApp.cpp의 CMainApp::Initialize가 호출한다. 게시 렌더 프로필 읽기 실패는 앱 생성을 중단하고, 선택적 조명 목록 실패는 진단만 기록한다.
	HRESULT Initialize();
};
NS_END
