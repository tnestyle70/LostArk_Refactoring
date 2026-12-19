#pragma once
#include "Client_StdDefines.h"

NS_BEGIN(Client)
class CKoukuSaydonPresentationPlayer;

// 현재 Level과 미리보기 플레이어를 연결한다. Level은 도구 객체나 창 상태를 보관하지 않는다.
class ILevelSceneTools
{
public:
	virtual ~ILevelSceneTools() = default;
	// CScenePresentation::Update_World에서 쿠크 아레나 밖의 도구 대기 요청을 진행한다. 도구 매니저는 Complete Play의 관문 상태를 갱신한다.
	virtual void Update_KoukuGatePlayback() = 0;
	// CLevel_KoukuSaydonArena::Consume_PlaybackReset에서 서버 복귀 응답을 소비한 뒤 Complete Play와 시퀀서 미리보기를 중단한다.
	virtual void Reset_ArenaPlayback() = 0;
	// CScenePresentation::Update_World 등이 저작 도구가 차용할 player를 연결한다. 월드에서 재생기를 놓기 전에 nullptr를 보내 차용을 끊는다.
	virtual void Set_EffectAuthoringPlayer(CKoukuSaydonPresentationPlayer* player) = 0;
	// CScenePresentation::Update_World가 레이드 재생기를 놓기 전에 현재 도구가 소유한 미리보기를 끝낸다.
	virtual void Stop_ActiveCompositionPreview() = 0;
	// CScenePresentation::Update_World가 환경 표본을 적용한 뒤 렌더링 워크벤치의 미리보기를 갱신한다.
	virtual void Update_RenderingPreview() = 0;
};

// 현재 프레임에서 호스트가 추가로 소비한 입력이다. 제품 UI 점유와 결합한 후 폐기한다.
struct FRAME_INPUT_CAPTURE
{
	bool keyboard = false;
	bool mouse = false;
	bool leftButton = false;
	bool rightButton = false;
};

// Level 교체 전후의 차용 해제, 입력 점유, 엔진 갱신 직전의 요청을 전달한다.
class ILevelFrameTools
{
public:
	virtual ~ILevelFrameTools() = default;
	// CMainApp::Update이 활성 월드의 연출을 갱신할 동안 장면 도구 인터페이스를 빌려준다.
	virtual ILevelSceneTools& ScenePreviewTools() = 0;
	// CClientLevel_Manager::Update_LevelTransition이 이전 방의 AI 응답을 회수한 뒤 새 레벨 전환 요청을 소비한다.
	virtual void Update_AI() = 0;
	// CClientLevel_Manager::Apply_LevelRequest가 전환 요청을 꺼낸 뒤 레벨 교체 전에 현재 도구 세션에 전환 준비를 알린다.
	virtual void Prepare_LevelTransition() = 0;
	// CClientLevel_Manager::Apply_LevelRequest에서 이전 레벨에 묶인 도구 참조와 미리보기를 정리한다.
	virtual void Release_PreviousLevelBindings() = 0;
	// CClientLevel_Manager::Apply_LevelRequest가 목적지 레벨 활성화 후 도구의 바인딩을 새 레벨에 맞춘다.
	virtual void Sync_ActiveLevel() = 0;
	// CMainApp::Update_Input이 제품 UI의 포인터 검사 전에 도구 단축키의 프레임 상태를 갱신한다.
	virtual void Update_FrameShortcuts() = 0;
	// CMainApp::Update_Input에서 제품 UI가 점유를 정한 뒤 호출한다. dt는 이번 프레임의 초 단위 경과 시간이며, 도구의 키보드·마우스 점유까지 엔진에 반영한다.
	virtual FRAME_INPUT_CAPTURE Update_FrameInput(float dt) = 0;
	// CMainApp::Update이 엔진 갱신 직전에 쿠크 Complete Play의 준비 요청을 진행한다.
	virtual void Update_RaidPreparation() = 0;
};

// 제품 렌더 실패 시 열린 ImGui 프레임을 취소하고, Present 성공 뒤 분리 창을 표시한다.
class IToolFrameOutput
{
public:
	virtual ~IToolFrameOutput() = default;
	// CMainApp의 Render_Begin 또는 Render_Level이 실패했을 때 열린 ImGui 프레임을 취소한다.
	virtual void Cancel_ImGuiFrame() = 0;
	// CMainApp::Render_End에서 주 swap chain의 Present가 성공한 뒤 분리된 ImGui 창을 표시한다.
	virtual void Present_ImGuiWindows() = 0;
};
NS_END
