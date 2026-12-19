#pragma once

#include "Client_StdDefines.h"

struct ID3D11Device;
struct ID3D11DeviceContext;

NS_BEGIN(Client)

class CActionWorkbenchSessions;
class CAnimation_Tool;
class CBalanceTool;
class CCameraTool;
class CCharacterPreviewPanel;
class CEffect_Tool;
class CEffect_Tool_V2;
class CKoukuSaydonPresentationPlayer;
class CMapTool;

class CWorldSequenceDocument;

// 각 일회 선택은 시작 클릭을 무시하고, 소비한 버튼을 모두 놓을 때까지 게임 입력을 차단한다.
// 배치·Guide·메시가 각각 하나를 소유하므로 다른 채널을 취소해도 직전 클릭이 되살아나지 않는다.
class CViewportPickMouse final
{
public:
	// 대표 호출 위치 · DeveloperPanelState.h의 DEVELOPER_WORLD_PICKING::Arm_Mesh
	// true 값을 m_wasLeftDown에 기록한다.
	void Ignore_OpeningClick()
	{
		m_wasLeftDown = true;
	}
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_MapEffectPlacementInput (반환값을 pressed에 저장)
	bool Detect_LeftPress(bool leftDown);
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_MapEffectPlacementInput
	void Release_IfButtonsUp(bool leftDown, bool rightDown);
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_MapEffectPlacementInput
	// anyDown 값을 m_suppressMouse에 보관한다.
	void Suppress_HeldButtons(bool anyDown)
	{
		m_suppressMouse = anyDown;
	}
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_MapEffectPlacementInput
	// 현재 m_suppressMouse 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Suppressed() const
	{
		return m_suppressMouse;
	}

private:
	bool m_wasLeftDown = true;
	bool m_suppressMouse = false;
};

// Level 문서 주소는 차용하며 역참조하지 않는다. 같은 주소의 새 저장 세대나 revision도 다시 표시한다.
class CWorldObjectCatalogSource final
{
public:
	// 호출 위치 · SequencerPreviewOwnership.cpp의 CDevTool_Manager::Refresh_WorldObjectResources
	bool Update_IfChanged(const CWorldSequenceDocument* document, uint64_t generation, uint32_t revision);
	// 대표 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Prepare_LevelTransition
	void Invalidate();

private:
	const CWorldSequenceDocument* m_document = nullptr;
	uint64_t m_generation = UINT64_MAX;
	uint32_t m_revision = 0;
};

// 도구 창이 닫혀도 편집기와 공용 모델을 유지한다. Level 교체는 빌린 장면만 분리한다.
class CToolWorkspace final
{
public:
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_Map
	// m_pMapTool이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CMapTool* Find_Map() const
	{
		return m_pMapTool.get();
	}
	// 대표 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Stop
	// m_pAnimationTool이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CAnimation_Tool* Find_Animation() const
	{
		return m_pAnimationTool.get();
	}
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_EffectV1
	// m_pEffectTool이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CEffect_Tool* Find_Effect() const
	{
		return m_pEffectTool.get();
	}
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_EffectV2
	// m_pEffectToolV2이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CEffect_Tool_V2* Find_EffectV2() const
	{
		return m_pEffectToolV2.get();
	}
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_Camera
	// m_pCameraTool이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CCameraTool* Find_Camera() const
	{
		return m_pCameraTool.get();
	}
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews (반환값을 previewPanel에 저장)
	// m_pCharacterPreviewPanel이 관리하는 객체를 원시 포인터로 빌려준다. 호출자는 이 포인터로 객체를 해제하지 않는다.
	CCharacterPreviewPanel* Find_CharacterPreview() const
	{
		return m_pCharacterPreviewPanel.get();
	}
	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	// m_pCharacterPreviewPanel의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<CCharacterPreviewPanel> Share_CharacterPreview() const
	{
		return m_pCharacterPreviewPanel;
	}

#ifdef _DEBUG
	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	bool Open_Map(ID3D11Device* device, ID3D11DeviceContext* context);
#endif
	// 대표 호출 위치 · ToolWorkspace.cpp의 CToolWorkspace::Open_EffectV2
	void Ensure_CharacterPreview(ID3D11Device* device, ID3D11DeviceContext* context);
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Ensure_AnimationPreview
	void Ensure_Animation(ID3D11Device* device, ID3D11DeviceContext* context, CActionWorkbenchSessions& workbenches);
	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Connect_EffectWorkspace
	void Ensure_Effect(ID3D11Device* device, ID3D11DeviceContext* context, CBalanceTool* balance);
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	void Open_EffectV2(ID3D11Device* device, ID3D11DeviceContext* context, CKoukuSaydonPresentationPlayer* player);
	CCameraTool& Ensure_Camera();
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Set_EffectAuthoringPlayer
	void Set_AuthoringPlayer(CKoukuSaydonPresentationPlayer* player);
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_PreviousLevelBindings
	void Release_PreviousLevelBindings();
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Sync_ActiveLevel
	void Sync_ActiveLevel();

	// 시퀀서·장비 편집기 같은 외부 차용자가 해제되는 사이에 소유자가 각각 종료된다.
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Release_Animation();
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Release_Effects();
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Release_CharacterPreview();
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Release_AuthoringTools
	void Release_CameraAndMap();

private:
	unique_ptr<CMapTool> m_pMapTool;
	unique_ptr<CEffect_Tool> m_pEffectTool;
	unique_ptr<CEffect_Tool_V2> m_pEffectToolV2;
	unique_ptr<CAnimation_Tool> m_pAnimationTool;
	shared_ptr<CCharacterPreviewPanel> m_pCharacterPreviewPanel;
	unique_ptr<CCameraTool> m_pCameraTool;

public:
	CToolWorkspace();
	~CToolWorkspace();
};
NS_END
