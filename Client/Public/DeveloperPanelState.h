#pragma once

#include "Client_Defines.h"
#include "LobbyCommandService.h"
#include "DeveloperToolCommands.h"
#include "ActionWorkbenchSessions.h"
#include "ToolWorkspace.h"

NS_BEGIN(LostArk::Shared)
enum class VALTAN_ARENA_PRESET : uint32_t;
NS_END

NS_BEGIN(Client)
struct KOUKU_MAP_EFFECT_PLACEMENT_REQUEST;

class CDeveloperLevelNavigation
{
public:
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Render();
	// 대표 호출 위치 · LevelNavigationPanel.cpp의 CDeveloperLevelNavigation::Render
	bool Request(LEVEL target);

private:
	// 호출 위치 · LevelNavigationPanel.cpp의 CDeveloperLevelNavigation::Request (stage에 LOBBY_STAGE::CHARACTER_SELECT 전달)
	bool Request_ThroughLobby(LEVEL currentLevel, LOBBY_STAGE stage, LEVEL finalTarget, const char_t* targetName);
	LEVEL m_eDebugLevelNavigationTarget = LEVEL::END;
	std::chrono::steady_clock::time_point m_DebugLevelNavigationDeadline{};
	bool_t m_bDebugLevelNavigationDeadlineActive = false;
	string m_strDebugLevelNavigationStatus =
		"Choose a destination. Gameplay Areas always use the existing Server-approved entry route.";
};

// DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools에서 m_iNextDebugGiveItemSequence·m_iSelectedDebugItemIndex 필드에 값을 기록한다.
// DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools에서 m_iNextDebugGiveItemSequence·m_iSelectedDebugItemIndex 값을 읽는다.
struct DEVELOPER_ARENA_CONTROLS
{
	// 호출 위치 · RaidArenaControls.cpp의 DEVELOPER_ARENA_CONTROLS::Render_ValtanState
	void Render_ValtanPreset(
		CActionWorkbenchSessions& workbenches,
		bool ready,
		const char_t* label,
		LostArk::Shared::VALTAN_ARENA_PRESET preset);
	// 대표 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_ValtanArenaControls
	void Render_ValtanState(CActionWorkbenchSessions& workbenches);
#ifdef _DEBUG
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Render_ServerState(CActionWorkbenchSessions& workbenches);
	// 호출 위치 · LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls
	void Render_CharacterSelectFloor();
#endif
#ifdef _DEBUG
	// 아직 적용하지 않은 UI draft다. 실제 설치된 바닥은 현재 Level이 소유한다.
	string m_strCharacterSelectFloorDraftId;
	float3_t m_vCharacterSelectFloorOffsetMeters{};
	f32_t m_fCharacterSelectFloorYawDegrees = 0.f;
	int32_t m_iCharacterSelectFloorEnvironment = 1;
	bool_t m_bCharacterSelectFloorShaderDefaultBrightness = false;
#endif
	string m_strServerArenaActiveStatus = "Enter the Server-approved Valtan Arena to inspect Active state.";
	bool_t m_bServerArenaPresetStatusTracking = false;
	uint32_t m_iNextKoukuStageTeleportRequestSequence = 1u;
	string m_strKoukuStageTeleportStatus = "Enter the Server-approved KoukuSaydon Arena to inspect SL01-SL05 stages.";
	// 워터팡 입장 도구에서 발행한 요청만 같은 세션의 응답에 대응시킨다.
	// LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls에서 awaiting·sequence 필드에 값을 기록한다.
	// LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls에서 sequence 값을 읽는다.
	struct WATERPANG_ROUTE_REQUEST
	{
		uint32_t sequence = 0u;
		uint32_t awaiting = 0u;
		string status;
	} m_WaterpangRouteRequest;
	// Debug 아이템 지급 목록의 catalog index와 로컬 요청 순번이다.
	// Server가 돌려준 전체 인벤토리 snapshot으로 표시를 갱신하며 이 패널이 결과를 로컬 생성하지 않는다.
	int32_t m_iSelectedDebugItemIndex = 0;
	uint32_t m_iNextDebugGiveItemSequence = 1;
	string m_strDebugItemStatus;
};

// WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_MapEffectPlacementInput에서 m_eMapEffectPlacementOwner·m_iMapEffectPlacementLevel 필드에 값을 기록한다.
// WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldLevelPlacementPickInput에서 m_WorldLevelPickMouse·m_eWorldLevelPickOwner 값을 읽는다.
struct DEVELOPER_WORLD_PICKING
{
#ifdef _DEBUG
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldSceneTool
	// level 값을 m_iWorldMeshPickLevel에 기록한다. m_WorldMeshPickMouse에 Ignore_OpeningClick를 전달한다.
	void Arm_Mesh(uint32_t level)
	{
		m_bWorldMeshPickArmed = true;
		m_WorldMeshPickMouse.Ignore_OpeningClick();
		m_iWorldMeshPickLevel = level;
	}
	bool m_bWorldMeshPickArmed = false;
	CViewportPickMouse m_WorldMeshPickMouse;
	uint32_t m_iWorldMeshPickLevel = UINT32_MAX;
#endif
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	// level 값을 m_iWorldLevelPickLevel에 기록한다. m_WorldLevelPickMouse에 Ignore_OpeningClick를 전달한다.
	void Arm_Placement(uint32_t level)
	{
		m_bWorldLevelPickArmed = true;
		m_iWorldLevelPickLevel = level;
		m_WorldLevelPickMouse.Ignore_OpeningClick();
	}
	// World Level 배치와 Guide trigger가 공유하는 단일 viewport pick 예약이다.
	bool m_bWorldLevelPickArmed = false;
	DEBUG_TOOL m_eWorldLevelPickOwner = DEBUG_TOOL::WORLD_LEVEL;
	uint32_t m_iWorldLevelPickLevel = UINT32_MAX;
	CViewportPickMouse m_WorldLevelPickMouse;
	unique_ptr<KOUKU_MAP_EFFECT_PLACEMENT_REQUEST> m_pMapEffectPlacementRequest;
	DEBUG_TOOL m_eMapEffectPlacementOwner = DEBUG_TOOL::NONE;
	uint32_t m_iMapEffectPlacementLevel = UINT32_MAX;
	CViewportPickMouse m_MapEffectPlacementMouse;
	string m_strMapEffectPlacementStatus;
};

// DeveloperHubPanel.cpp의 CDevTool_Manager::Open_DebugResourceFile에서 m_iSelectedDebugResourceFile 필드에 값을 기록한다.
struct DEVELOPER_RESOURCE_FILES
{
	// 자원 검색 행의 경로·검색어와 열 도구를 보관한다.
	// DeveloperHubPanel.cpp의 DEVELOPER_RESOURCE_FILES::Refresh에서 eTool·strDomain 필드에 값을 기록한다.
	// DeveloperHubPanel.cpp의 DEVELOPER_RESOURCE_FILES::Refresh에서 strRelativePath 값을 읽는다.
	struct DEBUG_RESOURCE_FILE
	{
		string strDomain;
		string strSource;
		string strRelativePath;
		string strSearchText;
		DEBUG_TOOL eTool = DEBUG_TOOL::NONE;
	};

	vector<DEBUG_RESOURCE_FILE> m_DebugResourceFiles;
	array<char_t, 192> m_DebugResourceSearch = {};
	bool_t m_bDebugResourceScanAttempted = false;
	size_t m_iSelectedDebugResourceFile = static_cast<size_t>(-1);
	string m_strDebugResourceStatus = "Resource Files has not been indexed yet.";
#ifdef _DEBUG
	void Refresh();

private:
	// 호출 위치 · DeveloperHubPanel.cpp의 DEVELOPER_RESOURCE_FILES::Refresh
	static string Build_ResourceSearchText(string text);
#endif
};
NS_END
