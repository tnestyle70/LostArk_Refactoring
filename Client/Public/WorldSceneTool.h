#pragma once

#include "Client_Defines.h"

#ifdef _DEBUG
#include "DeployPropRuntime.h"
#include "MapPlacementEditSession.h"

NS_BEGIN(Client)

class IMapAuthoringHost;
class CMapModelLowPolyPanel;

// Independent F1 presentation/authoring view of the current Level's live models.
// Level containers and the existing model/animation runtimes remain their owners.
class CWorldSceneTool final
{
public:
	CWorldSceneTool();
	~CWorldSceneTool();

public:
	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	void Open();
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render
	void Hide();
	// Inventory handoff uses the same live selection and one-shot click owner.
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	// true 값을 m_bPickRequested에 기록한다.
	void Request_ScenePick()
	{
		m_bPickRequested = true;
	}
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Debug_OpenWorldObjectDetails
	bool Inspect_Placement(uint64_t placementId, bool deploy);
	// WorldLevel의 선택값을 현재 live scope와 검증한 뒤 공용 저폴리 저작 세션으로 넘긴다.
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool (primaryPlacementId에 request.placementId 전달)
	bool Inspect_OptimizationSelection(
		const string& areaId,
		uint64_t runtimeGeneration,
		const vector<uint64_t>& placementIds,
		uint64_t primaryPlacementId,
		string& status);
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldSceneTool
	// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Open() const
	{
		return m_bOpen;
	}
	// 대표 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameInput
	void Update(float deltaSeconds, bool visible);
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldSceneTool
	void Render();
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldMeshInspection
	// enabled 값을 m_bDetailsMode에 보관한다.
	void Set_DetailsMode(bool enabled)
	{
		m_bDetailsMode = enabled;
	}
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	// 현재 m_bDetailsMode 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_DetailsMode() const
	{
		return m_bDetailsMode;
	}
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render
	void Render_WorldDetails();
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render (반환값을 selection에 저장)
	bool Get_SelectedPlacement(uint64_t& placementId, bool& deploy) const;
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render
	bool Request_SelectedFocus();
	// A clean owner can hand placement editing back to Map Tool.
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Debug_PrepareMapToolAuthoring
	bool Release_PlacementEditing(string& status);
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldSceneTool
	bool Consume_PickRequest();
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldSceneTool
	bool Consume_InteractionRequest();
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldSceneTool
	bool Consume_FocusRequest(float3_t& position, float& radius);
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldSceneTool
	// 월드 장면 도구가 표시할 현재 작업 결과 문구를 넘겨받아 저장한다.
	void Set_Status(string status)
	{
		m_Status = std::move(status);
	}
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldMeshInspectionInput
	void Complete_MapPick(MAP_WORLD_MESH_PICK selected);
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldMeshInspectionInput
	void Complete_DeployPick(DEPLOY_WORLD_MESH_PICK selected);
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldSceneTool
	bool Try_GetSelectedHit(float3_t& position) const;
	// m_Edit.Is_Publishing에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Is_Publishing() const
	{
		return m_Edit.Is_Publishing();
	}
	// 소유 객체의 m_AreaId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_WorldSceneTool(WorldLevelAuthoring.cpp)
	const string& Get_AreaId() const
	{
		return m_AreaId;
	}

private:
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render (반환값을 host에 저장)
	IMapAuthoringHost* Host() const;
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Update
	void Refresh_Rows();
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_Rows (placementId에 row.id 전달)
	void Select_Map(uint64_t placementId);
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_Rows (placementId에 row.id 전달)
	void Select_Deploy(uint64_t placementId);
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render
	void Render_Rows();
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	void Render_MapDetails();
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_MapDetails
	void Render_ModelLowPolyDetails();
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_ModelLowPolyDetails
	void Render_ModelLowPolyHlodReview();
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Hide
	void Stop_ModelLowPolyPreview();
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render
	void Render_DetailsBody();
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	void Render_MaterialDetails();
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	bool Begin_Editing();
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	void Render_AnimationControls();
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Render_DetailsBody
	void Render_DeployDetails();
	// 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Update
	void Update_AnimationPreview(float deltaSeconds);
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Hide
	void Stop_AnimationPreview();
	// 대표 호출 위치 · WorldSceneTool.cpp의 CWorldSceneTool::Hide
	void Stop_SelfMotionPreview();
	bool Begin_DeployPreview();
	bool Begin_SelfMotionPreview();

	// WorldSceneTool.cpp의 CWorldSceneTool::Refresh_Rows에서 deploy·id 필드에 값을 기록한다.
	// WorldSceneTool.cpp의 CWorldSceneTool::Render_Rows에서 deploy 값을 읽는다.
	struct ROW final
	{
		uint64_t id = 0;
		bool deploy = false;
		string label, search;
	};
	bool m_bOpen = false, m_bPickRequested = false, m_bInteraction = false;
	bool m_bFocusRequested = false, m_bDetailsMode = false;
	float3_t m_FocusPosition{};
	float m_FocusRadius = 8.f;
	uint32_t m_LevelIndex = UINT32_MAX;
	uint64_t m_RuntimeGeneration = UINT64_MAX;
	string m_AreaId, m_Status;
	array<char, 256> m_Search{};
	vector<ROW> m_Rows;
	vector<size_t> m_FilteredRows;
	bool m_bRowsDirty = true;
	bool m_bDeploySelected = false;
	uint32_t m_InspectMeshIndex = UINT32_MAX;
	unique_ptr<CMapModelLowPolyPanel> m_ModelLowPolyPanel;
	// 그룹 선택은 stable ID만 소유한다. runtime lease는 현재 Area/세대에서만 해제한다.
	vector<uint64_t> m_LowPolySelectionIds;
	uint64_t m_LowPolyPreviewLease = 0u, m_LowPolyCandidateGeneration = 0u;
	IMapAuthoringHost* m_pLowPolyPreviewHost = nullptr; // identity 비교 전용, 저장 포인터로 접근하지 않는다.
	bool m_bLowPolyHlodReview = false;
	optional<MAP_WORLD_MESH_PICK> m_MapSelection;
	optional<DEPLOY_WORLD_MESH_PICK> m_DeploySelection;
	CMapPlacementEditSession m_Edit;
	optional<MAP_PLACEMENT_RECORD> m_SelectedOriginal;

	// Animation methods live in WorldSceneTool_Animation.cpp. Only this tool's
	// Begin success grants it permission to Sample/End the borrowed preview.
	weak_ptr<CDeployPropObject> m_AnimationObject;
	uint64_t m_AnimationPlacementId = 0;
	string m_AnimationClip;
	bool m_bAnimationOwned = false, m_bAnimationPlaying = false, m_bAnimationLoop = true;
	float m_AnimationTimeSeconds = 0.f, m_AnimationDuration = 0.f, m_AnimationRate = 1.f;
	float3_t m_DeployPreviewPosition{};
	float3_t m_DeployPreviewRotationDegrees{};
	float m_DeployPreviewOpacity = 1.f;
	bool m_bRevealHidden = false;
	float4_t m_DeployPreviewBaseRotation = float4_t(0.f, 0.f, 0.f, 1.f);
	bool m_bDeployPoseDirty = false, m_bAnimationHasClip = false;
	float m_DeployPreviewUniformScale = 1.f;
	string m_AnimationAreaId;
	uint32_t m_AnimationLevelIndex = UINT32_MAX;

	bool m_bSelfMotionOwned = false, m_bSelfMotionPlaying = false;
	float m_SelfMotionTime = 0.f, m_SelfMotionRate = 1.f;
	float m_SavedSelfMotionTime = 0.f, m_SavedSelfMotionRate = 1.f;
	bool m_bSavedSelfMotionPaused = false;
	string m_SelfMotionAreaId;
	uint32_t m_SelfMotionLevelIndex = UINT32_MAX;
	uint64_t m_SelfMotionGeneration = UINT64_MAX;
	IMapAuthoringHost* m_pSelfMotionHost = nullptr; // Equality guard only; never dereferenced.

public:
	// MainApp이 staged tool에 device/context를 전달한다. 패널 준비 실패는 이전 tool 상태를 보존한다.
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	HRESULT Initialize(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
};

NS_END
#endif
