#include "imgui.h"
#include "Client_StdDefines.h"
#include "MapTool_Internal.h"
#include "WorldSequenceToolPanel.h"
#include "BinaryAsset/ModelDecoderRegistry.h"
#include "Camera_Free.h"
#include "GameInstance.h"
#include "LevelTransitionService.h"
#include "Level_CharacterSelect.h"
#include "ClientDeveloperTools.h"
#include "MapEditorWorkspaceService.h"
#include "MapStaticBatchObject.h"
#include "MapAssetPreview.h"
#include "MapAssetObject.h"
#include "DestructionSimulationController.h"
#include "Model.h"
#include "Profiler.h"
#ifdef _DEBUG
#include "UIInputRouter.h"
#include "MapModelLowPolyPanel.h"
#include "MapModelLowPolyService.h"
#endif
#include "ValtanCinematicCameraController.h"
#include <cctype>
#include <cstring>
#include "MapTool_NavigationResources.h"

NS_BEGIN(Client)
// 직접 호출 · CDevTool_Manager::Update_Map(AuthoringPreviewUpdate.cpp)
// 현재 레벨이 바뀌었는지 확인해 저작 대상을 맞추고 게시 작업·Area 사전 로드·자체 모션·파괴 시뮬레이션과 허용된 월드 입력을 프레임마다 갱신한다.
void CMapTool::Update(f32_t fTimeDelta, const bool_t bAllowWorldInput)
{
	const uint32_t currentLevelIndex = CGameInstance::Get().Get_CurrentLevelID();

	const bool_t isMapAuthoringLevel = Is_MapAuthoringLevel();

	Handle_LevelTransition(currentLevelIndex, isMapAuthoringLevel);
#ifdef _DEBUG
	if (m_ModelLowPolyPanel)
	{
		m_ModelLowPolyPanel->Poll();
	}
#endif

#ifdef _DEBUG
	if (Runtime_AuthoringTargets().pPlacements)
	{
		Apply_RuntimeAuthoringActive(m_bOpen && m_bRuntimeAuthoring && bAllowWorldInput);
	}
#endif
	Poll_PlacementPublish();
	Update_EditorAreaPreload();

	/* The editor is where this content is checked, so the same idle motion
	   the arena level plays runs here as well. Rebinding is keyed on the
	   area id, which is what changes when the workspace switches maps. */
	if (isMapAuthoringLevel && !m_bRuntimeAuthoring)
	{
		const EDITOR_AREA_DESCRIPTOR* motionArea = Get_ActiveEditorArea();
		const string motionAreaId = nullptr != motionArea ? motionArea->areaId : m_Catalog.Get_AreaId();

		if (motionAreaId != m_strSelfMotionAreaId)
		{
			m_strSelfMotionAreaId = motionAreaId;
			m_fSelfMotionElapsedSeconds = 0.f;
			m_SelfMotionModels.clear();
			(void)CMapAssetManager::Read_SelfMotions(motionAreaId, Authoring_Placements(), m_SelfMotions);
		}

		if (!m_SelfMotions.empty() && std::isfinite(fTimeDelta))
		{
			m_fSelfMotionElapsedSeconds += fTimeDelta;

			if (m_fSelfMotionElapsedSeconds > CMapAssetManager::SELF_MOTION_WRAP_SECONDS)
			{
				m_fSelfMotionElapsedSeconds -= CMapAssetManager::SELF_MOTION_WRAP_SECONDS;
			}

			CMapAssetManager::Sample_SelfMotions(
				m_SelfMotions,
				m_fSelfMotionElapsedSeconds,
				m_iAuthoringLevelIndex,
				m_Catalog,
				m_SelfMotionModels,
				Authoring_Placements());
		}
	}

	if (nullptr != m_pWorldSequenceToolPanel && m_Catalog.Is_Ready())
	{
		m_pWorldSequenceToolPanel->Update(
			fTimeDelta,
			isMapAuthoringLevel && m_bOpen && TOOL_MODE::WORLD_SEQUENCE == m_eToolMode,
			m_iAuthoringLevelIndex,
			m_Catalog,
			Authoring_Placements(),
			Authoring_Deploy());
	}

	if (isMapAuthoringLevel && !m_bRuntimeAuthoring && nullptr != m_pMapLightPresentation &&
		!m_pMapLightPresentation->Submit_Frame() && !m_bMapLightSubmissionFailureReported)
	{
		m_bMapLightSubmissionFailureReported = true;
		OutputDebugStringA(("[MapTool][MapLight] " + m_pMapLightPresentation->Get_Status() + "\n").c_str());
	}

	/* The editor cutscene session owns its own clock and returns at once
	   when nothing is playing. It must not sit behind the KoukuSaydon
	   cutscene flags below: a Valtan cutscene sets none of them, so the
	   clock would never advance after Play. */
	Update_EditorCutscene(fTimeDelta);

	/* Server and cutscene code can replace the Deploy state while it plays.
	   Reapply the independent camera overlay after those updates. */
	if (m_bCameraPreviewSurroundingsCleared)
	{
		Refresh_CameraPreviewSurroundings();
	}

	Update_CutsceneArenaRise(fTimeDelta, isMapAuthoringLevel);

	if (isMapAuthoringLevel && !m_bRuntimeAuthoring)
	{
		Update_MarioIntro();
	}

	Update_DestructionSimulation(fTimeDelta, isMapAuthoringLevel);
	Update_WorldInteraction(
		bAllowWorldInput && isMapAuthoringLevel && (!Runtime_AuthoringTargets().pPlacements || m_bRuntimeAuthoring) &&
		!m_EditorAreaPreload.Is_Active());

	if (m_bOpen && TOOL_MODE::WORLD_DESTRUCTION == m_eToolMode && m_bDestructionTimelinePlaying)
	{
		const ENCOUNTER_PATTERN_REFERENCE* pattern =
			m_SelectedDestructionPatternId.empty() ? nullptr
												   : m_EncounterReference.Find_Pattern(m_SelectedDestructionPatternId);

		// 판단 1. nullptr == pattern || 0u == pattern->iTotalDurationMs에 따라 실행 대상이 갈린다. 이 조건이면
		// m_bDestructionTimelinePlaying 갱신을 수행하고 반대쪽은 m_fDestructionTimelineMs 갱신을 수행한다.
		if (nullptr == pattern || 0u == pattern->iTotalDurationMs)
		{
			m_bDestructionTimelinePlaying = false;
		}
		else
		{
			m_fDestructionTimelineMs += (std::max)(0.f, fTimeDelta) * 1000.f;

			const f32_t duration = static_cast<f32_t>(pattern->iTotalDurationMs);

			if (m_fDestructionTimelineMs >= duration)
			{
				if (m_bDestructionTimelineLoop)
				{
					m_fDestructionTimelineMs = std::fmod(m_fDestructionTimelineMs, duration);
				}
				else
				{
					m_fDestructionTimelineMs = duration;
					m_bDestructionTimelinePlaying = false;
				}
			}
		}
	}
}

// “LostArk Map Tool” 편집 컨트롤을 isOpen에 연결해 입력값이 바뀐 프레임에 반영한다.
void CMapTool::Render()
{
	if (!m_bOpen)
	{
		return;
	}

	const uint32_t currentLevelIndex = CGameInstance::Get().Get_CurrentLevelID();

	const bool_t isMapAuthoringLevel = Is_MapAuthoringLevel();

	Render_WorldOverlay(isMapAuthoringLevel);

	ImGui::SetNextWindowSize(ImVec2(1180.f, 900.f), ImGuiCond_FirstUseEver);
	bool_t isOpen = m_bOpen;

	if (ImGui::Begin("LostArk Map Tool", &isOpen))
	{
#ifdef _DEBUG
		if (ImGui::Button("Complete Play (Server/Arena)##MapTool"))
		{
			if (auto* const app = CClientDeveloperTools::Get().Find_PlaybackCommands())
			{
				(void)app->Debug_CompletePlaySelected(m_CompletePlayStatus);
			}
			else
			{
				m_CompletePlayStatus = "Complete Play workspace is unavailable.";
			}
		}
		ImGui::SameLine();
		ImGui::TextDisabled("%s", m_CompletePlayStatus.c_str());
#endif
		Render_WorkspaceBar(isMapAuthoringLevel);
		ImGui::Separator();
		Render_ModeBar();
		ImGui::Separator();
		// 판단 1. Area 준비 중이거나 런타임 배치가 아직 편집 대상으로 연결되지 않으면 편집 모드를 잠근다. 위의 작업공간
		// 선택과 상태 표시는 계속 읽을 수 있다.
		ImGui::BeginDisabled(
			m_EditorAreaPreload.Is_Active() || (Runtime_AuthoringTargets().pPlacements && !m_bRuntimeAuthoring));
		Render_ActiveMode(isMapAuthoringLevel);
		ImGui::EndDisabled();
	}

	ImGui::End();

	if (isOpen != m_bOpen)
	{
		SetOpen(isOpen);
	}

	Render_DestructionSimulationWindow(isMapAuthoringLevel);
}

bool CMapTool::Needs_AuthoringFrame() const
{
#ifdef _DEBUG
	if (m_ModelLowPolyPanel && m_ModelLowPolyPanel->Has_PendingJob())
	{
		return true;
	}
#endif
	// 독립 맵 편집 레벨은 창을 닫아도 배치·조명·시퀀스의 실제 월드 소유자다.
	return (CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::DEVELOPMENT) &&
			CMapEditorWorkspaceService::Is_Active()) ||
		   m_PlacementPublishRunner.Is_Running() || m_EditorAreaPreload.Is_Active() || m_isEditorAreaSwitchPending ||
		   m_isEditorExitPending || m_eCutsceneState != EDITOR_CUTSCENE_STATE::STOPPED ||
		   Is_CutsceneOriginalPlaying() || m_bDestructionTimelinePlaying || m_bMarioIntroRunning ||
		   m_bMarioSequenceLoopRunning || m_bCameraPreviewSurroundingsCleared || m_bCameraShotPreviewActive;
}

// 현재 맵 도구의 열림 값을 뒤집어 SetOpen 경로를 통해 창을 열거나 닫는다.
void CMapTool::Toggle()
{
	SetOpen(!m_bOpen);
}

// 호출 위치 · CMapTool::Toggle
// isOpen 값을 m_bOpen에 기록한다. Apply_RuntimeAuthoringActive에 m_bOpen를 인자로 전달한다.
void CMapTool::SetOpen(const bool_t isOpen)
{
#ifdef _DEBUG
	if (isOpen && !m_bOpen)
	{
		if (auto* app = CClientDeveloperTools::Get().Find_WorldCommands();
			app && !app->Debug_PrepareMapToolAuthoring(m_Status))
		{
			return;
		}
	}
#endif
	if (isOpen && !m_bOpen && !m_bRuntimeAuthoring && Runtime_AuthoringTargets().pPlacements)
	{
		m_iAuthoringLevelIndex = ETOUI(LEVEL::END);
	}

	if (m_bOpen && !isOpen)
	{
		/* Closing the tool hands the camera and every cutscene actor back
		   while the Level that owns them is still alive. */
		Set_CameraPreviewSurroundingsCleared(false);
		Stop_EditorCutscene();
		Restore_DestructionPreview();
		Refresh_DestructionHighlight();
		m_bDestructionTimelinePlaying = false;
		m_bDestructionPickArmed = false;
		m_bDestructionAddMemberArmed = false;

		if (nullptr != m_pWorldSequenceToolPanel && m_Catalog.Is_Ready())
		{
			m_pWorldSequenceToolPanel
				->Stop_AndRestore(m_iAuthoringLevelIndex, m_Catalog, Authoring_Placements(), Authoring_Deploy());

			// 판단 1. 닫기 요청이 들어와도 시퀀스 미리보기가 카메라·배치를 놓지 못했으면 창을 열어 둔다. 복구 상태를 표시해야
			// 소유 레벨이 살아 있을 때 다시 정리를 시도할 수 있다.
			if (m_pWorldSequenceToolPanel->Is_PreviewActive())
			{
				m_Status = m_pWorldSequenceToolPanel->Get_Status();
				return;
			}
		}
	}
#ifdef _DEBUG
	if (!isOpen)
	{
		m_bModelPickArmed = false;
	}
#endif
	m_bOpen = isOpen;
#ifdef _DEBUG
	if (m_bRuntimeAuthoring && Runtime_AuthoringTargets().pPlacements)
	{
		Rebase_RuntimeMotions();
		Apply_RuntimeAuthoringActive(m_bOpen);
	}
#endif
	if (!m_bOpen)
	{
		m_bDestructionSimulationClearRequested = true;
	}
}

// 현재 m_bOpen 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
bool CMapTool::IsOpen() const
{
	return m_bOpen;
}

bool_t CMapTool::ConsumesWorldLeftMouse() const
{
	if (!m_bOpen || m_iAuthoringLevelIndex != CGameInstance::Get().Get_CurrentLevelID())
	{
		return false;
	}

#ifdef _DEBUG
	// 판단 1. m_bModelPickArmed 조건이 켜진 경우 또는 m_bModelPickSuppressMouse 조건이 켜진 경우 true를 반환한다.
	if (m_bModelPickArmed || m_bModelPickSuppressMouse)
	{
		return true;
	}
#endif
	return TOOL_MODE::NAVIGATION == m_eToolMode ||
		   (TOOL_MODE::WORLD_DESTRUCTION == m_eToolMode && m_bDestructionPickArmed) ||
		   (TOOL_MODE::WORLD_GAMEPLAY == m_eToolMode &&
			(m_bWorldGameplayPlacementArmed || m_bWorldTriggerTargetPickArmed || m_bWorldNpcWaypointPickArmed ||
			 m_bWorldNpcBatchCenterPickArmed || m_bSpawnAnchorPlacementArmed)) ||
		   (TOOL_MODE::WORLD_DESTRUCTION == m_eToolMode && m_bDestructionPickArmed) ||
		   (TOOL_MODE::WORLD_SEQUENCE == m_eToolMode && m_bAnimatedPropPlacementArmed) ||
		   PLACEMENT_STATE::ARMED == m_ePlacementState;
}

void CMapTool::Update_WorldInteraction(bool_t isAssetTest)
{
	const bool_t mouseDown = 0 != (GetAsyncKeyState(VK_LBUTTON) & 0x8000);
	const bool_t mousePressed = mouseDown && !m_bPreviousMouseDown;

	m_bPreviousMouseDown = mouseDown;
#ifdef _DEBUG
	if (!mouseDown)
	{
		m_bModelPickSuppressMouse = false;
	}
	// 판단 1. 다른 Area/모드/입력 소유자로 넘어간 예약은 새 화면의 객체를 선택하지 않는다.
	if (m_bModelPickArmed && (!m_bOpen || !isAssetTest || TOOL_MODE::MAP_ASSETS != m_eToolMode ||
							  m_iModelPickLevel != CGameInstance::Get().Get_CurrentLevelID() ||
							  m_ModelPickAreaId != m_Catalog.Get_AreaId() || GetForegroundWindow() != g_hWnd ||
							  (GetAsyncKeyState(VK_RBUTTON) & 0x8000)))
	{
		m_bModelPickArmed = false;
	}
#endif

	Update_WorldTriggerBoxPresentation(m_bOpen && isAssetTest && TOOL_MODE::WORLD_GAMEPLAY == m_eToolMode);

	if (!m_bOpen || !isAssetTest)
	{
		m_bNavigationStrokeActive = false;
		return;
	}

	if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
	{
		m_ePlacementState = PLACEMENT_STATE::IDLE;
		m_bWorldGameplayPlacementArmed = false;
		m_bWorldNpcContinuousPlacement = false;
		m_bWorldTriggerTargetPickArmed = false;
		m_bWorldNpcWaypointPickArmed = false;
		m_bWorldNpcBatchCenterPickArmed = false;
		m_bSpawnAnchorPlacementArmed = false;
		m_bDestructionPickArmed = false;
		m_bDestructionAddMemberArmed = false;
		m_bAnimatedPropPlacementArmed = false;
		m_eNavigationBoundsState = NAV_BOUNDS_STATE::IDLE;
#ifdef _DEBUG
		m_bModelPickArmed = false;
#endif
		m_Status = "Placement cancelled";

		if (TOOL_MODE::NAVIGATION == m_eToolMode)
		{
			m_NavigationBakeStatus = "Nav Bounds placement cancelled";
		}
	}

	const bool_t canUseWorldMouse = GetForegroundWindow() == g_hWnd && !ImGui::GetIO().WantCaptureMouse;

	if (TOOL_MODE::NAVIGATION == m_eToolMode)
	{
		if (NAVIGATION_MODE::BAKE == m_eNavigationMode)
		{
			m_bNavigationStrokeActive = false;

			if (canUseWorldMouse && mousePressed && NAV_BOUNDS_STATE::PLACING == m_eNavigationBoundsState)
			{
				Try_PlaceNavigationBounds();
			}

			return;
		}

		if (!mouseDown || !canUseWorldMouse)
		{
			m_bNavigationStrokeActive = false;
			return;
		}

		if (mousePressed)
		{
			m_bNavigationStrokeActive = true;
		}

		if (m_bNavigationStrokeActive)
		{
			Try_PaintNavigation();
		}

		return;
	}

	if (!canUseWorldMouse)
	{
		return;
	}
#ifdef _DEBUG
	if (m_bModelPickArmed && mousePressed)
	{
		// gameplay 이동과 새 placement 생성까지 같은 클릭이 흘러가지 않게 먼저 소비한다.
		CUIInputRouter::Get().Claim_Mouse_This_Frame();
		m_bModelPickSuppressMouse = true;
		m_bModelPickArmed = false;
		(void)Try_PickExistingModel();
		return;
	}
#endif
	if (TOOL_MODE::WORLD_DESTRUCTION == m_eToolMode)
	{
		uint64_t pickedPlacementId = 0u;
		string pickFailure;

		if (m_bDestructionPickArmed && mousePressed)
		{
			if (Try_PickDeployProp(pickedPlacementId, pickFailure))
			{
				Select_DestructionWall(pickedPlacementId, "viewport");
			}
			else
			{
				m_DestructionStatus = std::move(pickFailure);
			}
		}

		return;
	}

	if (TOOL_MODE::WORLD_GAMEPLAY == m_eToolMode)
	{
		if (m_bWorldNpcWaypointPickArmed && mousePressed)
		{
			Try_PickWorldNpcWaypoint();
		}
		else if (m_bWorldNpcBatchCenterPickArmed && mousePressed)
		{
			Try_PickWorldNpcBatchCenter();
		}
		else if (m_bWorldTriggerTargetPickArmed && mousePressed)
		{
			Try_PickWorldTriggerTarget();
		}
		else if (m_bSpawnAnchorPlacementArmed && mousePressed)
		{
			Try_PlaceSpawnAnchor();
		}
		else if (m_bWorldGameplayPlacementArmed && mousePressed)
		{
			Try_PlaceWorldGameplay();
		}

		return;
	}

	if (TOOL_MODE::WORLD_SEQUENCE == m_eToolMode)
	{
		/* Sequence targets are selected from the stable Map Objects list.
		   Only an explicitly armed Animated Prop placement consumes a
		   viewport click; ordinary map placement never falls through. */
		if (m_bAnimatedPropPlacementArmed && mousePressed)
		{
			(void)Try_PlaceSelectedDeploy();
		}

		return;
	}

	if (PLACEMENT_STATE::ARMED == m_ePlacementState && mousePressed)
	{
		Try_PlaceSelected();
	}
}

// TOOL_MODE::NAVIGATION 값이 m_eToolMode와 다른 경우 이 단계에서 반환한다.
void CMapTool::Render_WorldOverlay(bool_t isAssetTest)
{
	if (!isAssetTest)
	{
		return;
	}

	// 판단 1. TOOL_MODE::WORLD_GAMEPLAY 상태에 들어온 경우의 동작은 Render_WorldNpcRouteOverlay 호출로 처리한다.
	if (TOOL_MODE::WORLD_GAMEPLAY == m_eToolMode)
	{
		Render_WorldNpcRouteOverlay();
		Render_WorldNpcBatchOverlay();
		return;
	}

	if (TOOL_MODE::NAVIGATION != m_eToolMode)
	{
		return;
	}

	if (NAVIGATION_MODE::BAKE == m_eNavigationMode)
	{
		Render_NavigationBoundsOverlay();

		/* Bake mode used to draw the bounds alone, which is exactly the mode
		   a staged bake has to be visible in: the numbers say how many cells
		   were found, and this says where they landed. */
		if (m_bNavigationBakePreviewReady)
		{
			Render_NavigationOverlay();
		}
	}
	else
	{
		Render_NavigationOverlay();
	}
}

// 호출 위치 · CMapTool::Render
// 화면의 “Apply saved background placements” 항목의 입력 분기에서 Load_Placements를 호출해 편집 명령을 적용한다.
void CMapTool::Render_WorkspaceBar(const bool_t isAssetTest)
{
	ImGui::TextUnformatted("Map Editor Workspace");
	ImGui::SameLine();
	ImGui::TextDisabled("Data authoring only; Client/Server runtime publish is separate");

	if (Runtime_AuthoringTargets().pPlacements)
	{
		ImGui::TextWrapped(
			"Editing the current level's runtime map. Save changes authoring files, not Server collision or gameplay.");

		// 판단 1. ‘Retry runtime map binding’에 선택 입력이 들어온 프레임에만 m_iAuthoringLevelIndex에 ETOUI(LEVEL::END) 값을
		// 저장한다.
		if (!m_bRuntimeAuthoring && ImGui::Button("Retry runtime map binding"))
		{
			m_iAuthoringLevelIndex = ETOUI(LEVEL::END);
		}
	}
#ifdef _DEBUG
	if (CGameInstance::Get().Get_CurrentLevelID() == ETOUI(LEVEL::CHARACTER_SELECT))
	{
		if (auto* level = CLevel_CharacterSelect::Get_Active())
		{
			const auto& movie = level->Get_ClassSelectionPresentation();
			const auto background =
				movie.Is_Active() ? level->Get_ClassCinematicBackgroundArea(movie.Get_ActiveClass()) : string{};
			const auto primary = level->Get_AuthoringMapAssetManager().Get_Catalog().Get_AreaId();
			const auto selectedTarget = m_ClassMovieBackgroundAreaId.empty() ? primary : m_ClassMovieBackgroundAreaId;
			ImGui::SetNextItemWidth(440.f);

			if (ImGui::BeginCombo("Character Select target", selectedTarget.c_str()))
			{
				if (ImGui::Selectable(("Primary map: " + primary).c_str(), m_ClassMovieBackgroundAreaId.empty()))
				{
					(void)Open_ClassMovieBackground(primary, m_Status);
				}

				if (!background.empty() && background != primary &&
					level->Find_ClassCinematicBackgroundMapAssets(background))
				{
					if (ImGui::Selectable(
							("Current Movie background: " + background).c_str(),
							selectedTarget == background))
					{
						(void)Open_ClassMovieBackground(background, m_Status);
					}
				}

				ImGui::EndCombo();
			}

			if (!m_ClassMovieBackgroundAreaId.empty())
			{
				ImGui::TextWrapped(
					"Background target stays fixed when the Movie class changes. Hierarchy search: sky, asset ID or source placement ID.");
				ImGui::TextWrapped(
					"Visible off mutes only that placement and is saved. Movie Show background is a separate preview filter.");
				ImGui::TextWrapped(
					"Map folder: Data/Catalog/Maps.json, area %s, Placements/Scene",
					m_ClassMovieBackgroundAreaId.c_str());
				ImGui::TextWrapped("Save Data + publish placements updates this background for the next level entry.");

				if (Saved_BackgroundDiffersFromRuntime())
				{
					ImGui::TextWrapped(
						"Saved background placements differ from the current preview. Inspector values show the saved data.");
					ImGui::BeginDisabled(
						Has_UnsavedAuthoring() || Is_CameraShotDraftDirty() || m_PlacementPublishRunner.Is_Running());

					if (ImGui::Button("Apply saved background placements"))
					{
						(void)Load_Placements();
					}

					ImGui::EndDisabled();
				}

				(void)Can_ChangeRuntimeStructure();
			}
		}
	}
#endif
	if (!isAssetTest)
	{
		ImGui::TextWrapped("Waiting for the isolated Development editor shell.");
		return;
	}

	const EDITOR_AREA_DESCRIPTOR* active = Get_ActiveEditorArea();
	const char_t* preview = nullptr != active ? active->label.c_str() : "<select Area>";
	const bool_t isAreaAdmissionBusy = m_EditorAreaPreload.Is_Active();
	ImGui::SetNextItemWidth(320.f);
	ImGui::BeginDisabled(isAreaAdmissionBusy || Runtime_AuthoringTargets().pPlacements != nullptr);

	if (ImGui::BeginCombo("Area", preview))
	{
		for (size_t index = 0; index < m_EditorAreas.size(); ++index)
		{
			const bool_t selected = index == m_iActiveEditorArea;
			const string label = m_EditorAreas[index].label + "  [" + m_EditorAreas[index].areaId + "]";

			if (ImGui::Selectable(label.c_str(), selected))
			{
				if (selected)
				{
					if (!Focus_ActiveEditorAreaCamera())
					{
						m_Status = m_CameraStatus;
					}
				}
				else if (Has_UnsavedAuthoring())
				{
					m_iPendingEditorArea = index;
					m_isEditorAreaSwitchPending = true;
				}
				else
				{
					Begin_EditorAreaSwitch(index);
				}
			}

			if (selected)
			{
				ImGui::SetItemDefaultFocus();
			}
		}

		ImGui::EndCombo();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(nullptr == active);

	if (ImGui::Button("Focus Area") && !Focus_ActiveEditorAreaCamera())
	{
		m_Status = m_CameraStatus;
	}

	ImGui::EndDisabled();

	/* Sublevel jumps. The shortcut poll lives here so the keys exist only
	   while this bar is on screen, which is only inside the isolated
	   Development editor shell. */
	if (!m_bRuntimeAuthoring)
	{
		Update_EditorSublevelJumpShortcuts();
	}

	if (!m_EditorSublevelJumps.empty())
	{
		ImGui::TextDisabled("Sublevel jump (number row or keypad):");

		for (size_t index = 0u; index < m_EditorSublevelJumps.size(); ++index)
		{
			const EDITOR_SUBLEVEL_JUMP& jump = m_EditorSublevelJumps[index];

			if (index < 9u)
			{
				ImGui::SameLine();
			}

			const string caption = index < 9u ? std::to_string(index + 1u) + ". " + jump.label : jump.label;

			if (ImGui::Button(caption.c_str()))
			{
				(void)Jump_ToEditorSublevel(index);
			}

			// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip(
					"%s\n%zu placements\ncenter %.0f, %.0f, %.0f",
					jump.label.c_str(),
					jump.placementCount,
					jump.center.x,
					jump.center.y,
					jump.center.z);
			}
		}
	}

	if ("LV_BER_BERNCASTLE" == m_Catalog.Get_AreaId())
	{
		ImGui::SameLine();

		const bool_t sequenceOwnsPreviewTargets =
			nullptr != m_pWorldSequenceToolPanel && m_pWorldSequenceToolPanel->Is_PreviewActive();

		ImGui::BeginDisabled(sequenceOwnsPreviewTargets);

		if (ImGui::Checkbox("Show Bern Landscape", &m_bShowBernLandscape))
		{
			Set_EnvironmentPhase(m_EnvironmentPhase);
			m_Status = m_bShowBernLandscape ? "Bern Landscape preview enabled"
											: "Bern Landscape hidden; authoring data preserved";
		}

		ImGui::EndDisabled();

		if (sequenceOwnsPreviewTargets && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("연출 미리보기를 Stop / Restore한 뒤 Landscape 표시를 변경할 수 있습니다.");
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Exit to Lobby"))
	{
		if (Has_UnsavedAuthoring())
		{
			m_isEditorExitPending = true;
		}
		else if (!CLevelTransitionService::Request_Load(LEVEL::LOBBY, "debug.map-editor.exit"))
		{
			m_Status = CLevelTransitionService::Get_Status();
		}
	}

	if (isAreaAdmissionBusy)
	{
		const size_t iTotalEntries = m_EditorAreaPreload.Catalog.Get_Entries().size();
		const f32_t fProgress =
			0 == iTotalEntries ? 0.f
							   : static_cast<f32_t>(m_EditorAreaPreload.iNextEntry) / static_cast<f32_t>(iTotalEntries);

		ImGui::ProgressBar(fProgress, ImVec2(-1.f, 0.f));
	}

	if (!m_PlacementPublishStatus.empty())
	{
		ImGui::TextWrapped("Placement publish: %s", m_PlacementPublishStatus.c_str());
	}

	if (!m_Status.empty())
	{
		ImGui::Separator();
		ImGui::TextWrapped("Workspace status: %s", m_Status.c_str());
	}

	if (m_isEditorAreaSwitchPending || m_isEditorExitPending)
	{
		ImGui::OpenPopup("Unsaved map authoring");
	}

	if (ImGui::BeginPopupModal("Unsaved map authoring", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextWrapped("The active Area has unsaved Data authoring changes.");

		if (ImGui::Button("Save and Continue"))
		{
			if (Save_AllAuthoring())
			{
				if (m_isEditorExitPending)
				{
					CLevelTransitionService::Request_Load(LEVEL::LOBBY, "debug.map-editor.exit");
				}
				else
				{
					Begin_EditorAreaSwitch(m_iPendingEditorArea);
				}

				m_isEditorAreaSwitchPending = false;
				m_isEditorExitPending = false;
				ImGui::CloseCurrentPopup();
			}
		}

		ImGui::SameLine();

		if (ImGui::Button("Discard and Continue"))
		{
			if (m_isEditorExitPending)
			{
				CLevelTransitionService::Request_Load(LEVEL::LOBBY, "debug.map-editor.exit");
			}
			else
			{
				Begin_EditorAreaSwitch(m_iPendingEditorArea);
			}

			m_isEditorAreaSwitchPending = false;
			m_isEditorExitPending = false;
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			m_iPendingEditorArea = SIZE_MAX;
			m_isEditorAreaSwitchPending = false;
			m_isEditorExitPending = false;
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}
}

// 입력 isAssetTest를 Render_MapAssetsPanel에 전달한다.
void CMapTool::Render_ActiveMode(bool_t isAssetTest)
{
	// 판단 1. TOOL_MODE::MAP_ASSETS은 Render_MapAssetsPanel, TOOL_MODE::WORLD_GAMEPLAY은
	// Render_WorldGameplayPanel에서 처리한다.
	switch (m_eToolMode)
	{
	case TOOL_MODE::MAP_ASSETS:
		Render_MapAssetsPanel(isAssetTest);
		break;

	case TOOL_MODE::WORLD_GAMEPLAY:
		Render_WorldGameplayPanel(isAssetTest);
		break;

	case TOOL_MODE::WORLD_DESTRUCTION:
		ImGui::BeginDisabled(!isAssetTest);
		Render_WorldDestructionPanel(isAssetTest);
		ImGui::EndDisabled();
		break;

	case TOOL_MODE::WORLD_SEQUENCE:
		ImGui::BeginDisabled(!isAssetTest);
		Render_WorldSequencePanel(isAssetTest);
		ImGui::EndDisabled();
		break;

	case TOOL_MODE::NAVIGATION:
		ImGui::BeginDisabled(!isAssetTest);
		Render_NavigationPanel();
		ImGui::EndDisabled();
		break;

	case TOOL_MODE::CAMERA:
		ImGui::BeginDisabled(!isAssetTest);
		Render_CameraPanel();
		ImGui::EndDisabled();
		break;
	}
}

void CMapTool::Render_MapAssetsPanel(bool_t isAssetTest)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Map.Assets");
	ImGui::Text("Level: %u", m_iAuthoringLevelIndex);
	ImGui::SameLine();
	ImGui::Text("| Area: %s", isAssetTest && m_Catalog.Is_Ready() ? m_Catalog.Get_AreaId().c_str() : "NO MAP AREA");
	ImGui::SameLine();
	ImGui::Text("| Catalog: %s", m_Catalog.Is_Ready() ? "READY" : "NOT READY");
	ImGui::TextWrapped("%s", m_Status.c_str());
	ImGui::Separator();

	ImGui::BeginDisabled(!isAssetTest || !m_Catalog.Is_Ready());

	const f32_t availableHeight = ImGui::GetContentRegionAvail().y;
	const f32_t topPanelHeight = (std::max)(280.f, (std::min)(480.f, availableHeight * 0.48f));

	// 판단 1. 선택 배치의 편집에 공간을 우선 배정하고 에셋 목록/미리보기는 명시적으로 펼칠 때만 준비한다.
	if (ImGui::BeginTable("MapPlacementEditorColumns", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
	{
		ImGui::TableSetupColumn("Hierarchy", ImGuiTableColumnFlags_WidthStretch, 0.35f);
		ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthStretch, 0.65f);
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		Render_Hierarchy(topPanelHeight);
		ImGui::TableSetColumnIndex(1);
		Render_Inspector();
		ImGui::EndTable();
	}

	if (ImGui::CollapsingHeader("Map file / placement tools"))
	{
		Render_Toolbar();
	}

	if (ImGui::CollapsingHeader("Add models / Asset preview"))
	{
		Render_Palette(topPanelHeight);
		Render_AssetPreview();
	}

	ImGui::EndDisabled();
}

// 호출 위치 · CMapTool::Render_ActiveMode
// m_pWorldSequenceToolPanel가 null인 경우 이 단계에서 반환한다. m_pWorldSequenceToolPanel에 Render를 호출해 이번 프레임의 그리기를 맡긴다. 입력에는 isAssetTest, m_iAuthoringLevelIndex를 사용한다.
void CMapTool::Render_WorldSequencePanel(const bool_t isAssetTest)
{
	// 판단 1. m_pWorldSequenceToolPanel의 멤버 Render에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pWorldSequenceToolPanel)
	{
		ImGui::TextDisabled("World Sequence tool is unavailable.");
		return;
	}

	if (isAssetTest)
	{
		Render_AnimatedPropsAuthoring();
		ImGui::Separator();

		/* The arena rise, pop-up book and Mario previews address
		   KoukuSaydon placements by stable ID, so they only belong to that
		   Area. Other arenas keep their own World Sequence document. */
		const EDITOR_AREA_DESCRIPTOR* cutsceneArea = Get_ActiveEditorArea();

		if (nullptr != cutsceneArea && cutsceneArea->areaId == KOUKU_AREA_ID)
		{
			Render_CutsceneArenaPreview();
			ImGui::Separator();
		}
	}

	m_pWorldSequenceToolPanel->Render(
		isAssetTest,
		m_iAuthoringLevelIndex,
		m_Catalog,
		Authoring_Placements(),
		m_iSelectedPlacementId,
		Authoring_Deploy());

	if (m_pWorldSequenceToolPanel->Consume_ReloadAllRequest())
	{
		const bool_t reloaded = Load_Placements();

		if (!reloaded && nullptr != m_pWorldSequenceToolPanel)
		{
			m_pWorldSequenceToolPanel->Report_ReloadAllResult(false, m_Status);
		}

		return;
	}

	if (m_pWorldSequenceToolPanel->Consume_SaveAllRequest())
	{
		const bool_t saved = Save_AllAuthoring();

		m_pWorldSequenceToolPanel->Report_SaveAllResult(saved, m_Status);
	}
}

// 화면의 “Map Assets” 값을 바꾸면 Restore_DestructionPreview를 호출해 편집 명령을 적용한다.
void CMapTool::Render_ModeBar()
{
	if (!m_ClassMovieBackgroundAreaId.empty())
	{
		m_eToolMode = TOOL_MODE::MAP_ASSETS;
		ImGui::TextUnformatted("Movie background placements");
		return;
	}

	const TOOL_MODE previousMode = m_eToolMode;

	// 판단 1. ‘Map Assets’에 선택 입력이 들어온 프레임에만 Restore_DestructionPreview을 호출한다.
	if (ImGui::RadioButton("Map Assets", TOOL_MODE::MAP_ASSETS == m_eToolMode))
	{
		Restore_DestructionPreview();
		m_eToolMode = TOOL_MODE::MAP_ASSETS;
		m_bWorldGameplayPlacementArmed = false;
		m_bDestructionPickArmed = false;
		m_bDestructionAddMemberArmed = false;
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("World Gameplay", TOOL_MODE::WORLD_GAMEPLAY == m_eToolMode))
	{
		Restore_DestructionPreview();
		m_eToolMode = TOOL_MODE::WORLD_GAMEPLAY;
		m_ePlacementState = PLACEMENT_STATE::IDLE;
		m_bNavigationStrokeActive = false;
		m_bDestructionPickArmed = false;
		m_bDestructionAddMemberArmed = false;
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("World Destruction", TOOL_MODE::WORLD_DESTRUCTION == m_eToolMode))
	{
		m_eToolMode = TOOL_MODE::WORLD_DESTRUCTION;
		m_ePlacementState = PLACEMENT_STATE::IDLE;
		m_bWorldGameplayPlacementArmed = false;
		m_bWorldTriggerTargetPickArmed = false;
		m_bSpawnAnchorPlacementArmed = false;
		m_bNavigationStrokeActive = false;
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("World Sequence", TOOL_MODE::WORLD_SEQUENCE == m_eToolMode))
	{
		Restore_DestructionPreview();
		m_eToolMode = TOOL_MODE::WORLD_SEQUENCE;
		m_ePlacementState = PLACEMENT_STATE::IDLE;
		m_bWorldGameplayPlacementArmed = false;
		m_bWorldTriggerTargetPickArmed = false;
		m_bSpawnAnchorPlacementArmed = false;
		m_bNavigationStrokeActive = false;
		m_bDestructionPickArmed = false;
		m_bDestructionAddMemberArmed = false;
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("Navigation", TOOL_MODE::NAVIGATION == m_eToolMode))
	{
		Restore_DestructionPreview();
		m_eToolMode = TOOL_MODE::NAVIGATION;
		m_ePlacementState = PLACEMENT_STATE::IDLE;
		m_bWorldGameplayPlacementArmed = false;
		m_bDestructionPickArmed = false;
		m_bDestructionAddMemberArmed = false;
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("Camera", TOOL_MODE::CAMERA == m_eToolMode))
	{
		Restore_DestructionPreview();
		m_eToolMode = TOOL_MODE::CAMERA;
		m_ePlacementState = PLACEMENT_STATE::IDLE;
		m_bWorldGameplayPlacementArmed = false;
		m_bNavigationStrokeActive = false;
		m_bDestructionPickArmed = false;
		m_bDestructionAddMemberArmed = false;
	}

	if (TOOL_MODE::WORLD_DESTRUCTION == previousMode && TOOL_MODE::WORLD_DESTRUCTION != m_eToolMode &&
		nullptr != m_pDestructionSimulationController)
	{
		m_bDestructionSimulationClearRequested = true;
	}

	if (TOOL_MODE::WORLD_SEQUENCE == previousMode && TOOL_MODE::WORLD_SEQUENCE != m_eToolMode)
	{
		m_bAnimatedPropPlacementArmed = false;
	}

	if (TOOL_MODE::WORLD_SEQUENCE == previousMode && TOOL_MODE::WORLD_SEQUENCE != m_eToolMode &&
		nullptr != m_pWorldSequenceToolPanel && m_Catalog.Is_Ready())
	{
		m_pWorldSequenceToolPanel
			->Stop_AndRestore(m_iAuthoringLevelIndex, m_Catalog, Authoring_Placements(), Authoring_Deploy());

		if (m_pWorldSequenceToolPanel->Is_PreviewActive())
		{
			m_eToolMode = previousMode;
			m_Status = m_pWorldSequenceToolPanel->Get_Status();
		}
	}
}

// 화면의 “Save Data + publish placements” 항목의 입력 분기에서 Save_AndPublishPlacements를 호출해 편집 명령을 적용한다.
void CMapTool::Render_Toolbar()
{
	ImGui::BeginDisabled(m_PlacementPublishRunner.Is_Running());

	// 판단 1. ‘Save Data + publish placements’에 선택 입력이 들어온 프레임에만 Save_AndPublishPlacements을 호출한다.
	if (ImGui::Button("Save Data + publish placements"))
	{
		(void)Save_AndPublishPlacements();
	}

	ImGui::SameLine();

	if (ImGui::Button("Save Data only"))
	{
		Save_AllAuthoring();
	}

	ImGui::EndDisabled();
	ImGui::TextDisabled("Placement publish updates the next level entry. Data only saves authoring files.");
	ImGui::SameLine();

	if (ImGui::Button("Reload"))
	{
		if (!m_ClassMovieBackgroundAreaId.empty() && Has_UnsavedAuthoring())
		{
			m_Status = "Save the background placement draft before reloading.";
		}
		else if (m_bDeployDirty)
		{
			m_Status = "Save or discard the animated prop changes before reloading";
		}
		else if (Load_Placements())
		{
			Load_DeployProps();
		}
	}

	ImGui::SameLine();

	if (ImGui::Button("Clear"))
	{
		ImGui::OpenPopup("Clear all placements?");
	}

	ImGui::SameLine();
	ImGui::BeginDisabled(nullptr == Get_SelectedAsset() || PLACEMENT_STATE::ARMED == m_ePlacementState);

	if (ImGui::Button("Arm placement"))
	{
		Arm_SelectedAsset();
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::Text("Objects: %zu%s", Authoring_Placements().size(), m_bDirty ? "  *unsaved" : "");
	ImGui::TextDisabled("DeployProp authoring is excluded until its source/stage contract is complete.");
	ImGui::BeginDisabled(!m_ClassMovieBackgroundAreaId.empty());
	ImGui::TextUnformatted("Sky phase:");
	ImGui::SameLine();

	if (ImGui::RadioButton("Baseline##EnvironmentPhase", m_EnvironmentPhase == ENVIRONMENT_PHASE::BASELINE))
	{
		Set_EnvironmentPhase(ENVIRONMENT_PHASE::BASELINE);
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("SpaceHole##EnvironmentPhase", m_EnvironmentPhase == ENVIRONMENT_PHASE::SPACEHOLE))
	{
		Set_EnvironmentPhase(ENVIRONMENT_PHASE::SPACEHOLE);
	}

	ImGui::SameLine();

	if (ImGui::RadioButton("ChaosGate##EnvironmentPhase", m_EnvironmentPhase == ENVIRONMENT_PHASE::CHAOS_GATE))
	{
		Set_EnvironmentPhase(ENVIRONMENT_PHASE::CHAOS_GATE);
	}

	ImGui::EndDisabled();

	if (ImGui::BeginPopupModal("Clear all placements?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::TextUnformatted("Remove every placed map object from this level?");

		if (ImGui::Button("Clear all"))
		{
			Remove_AllPlacements();
			m_Status = "Cleared all placements (not saved yet)";
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();

		if (ImGui::Button("Cancel"))
		{
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	if (PLACEMENT_STATE::ARMED == m_ePlacementState)
	{
		ImGui::TextColored(ImVec4(1.f, 0.85f, 0.2f, 1.f), "PLACEMENT ARMED: click the world (Esc cancels)");
	}

	ImGui::Separator();
}

// 직접 호출 · CMapTool::Apply_CutsceneCameraTrack(MapTool_Cutscenes.cpp)
// cue.Keyframes가 비어 있는 경우 true를 반환한다. outPose.vEye에 shot.eye 값을 기록한다.
bool_t CMapTool::Sample_ShotCameraTrack(
	const EDITOR_CAMERA_SHOT& shot, const f32_t elapsedMs, VALTAN_CINEMATIC_CAMERA_POSE& outPose) const
{
	/* Built here rather than stored so every preview samples what the
	   editor currently shows, and so the product runtime keeps the single
	   cinematic sampler as the only implementation of this motion. */
	VALTAN_CINEMATIC_CAMERA_CUE cue{};
	cue.strCueId = shot.shotId;
	cue.iDurationMs = static_cast<uint32_t>((std::max)(1, shot.trackDurationMs));
	cue.eInterpolation = 0 == shot.interpolationIndex ? VALTAN_CINEMATIC_CAMERA_INTERPOLATION::LINEAR
													  : VALTAN_CINEMATIC_CAMERA_INTERPOLATION::CATMULL_ROM;
	cue.eEasing = 0 == shot.easingIndex ? VALTAN_CINEMATIC_CAMERA_EASING::LINEAR
										: (1 == shot.easingIndex ? VALTAN_CINEMATIC_CAMERA_EASING::SMOOTHSTEP
																 : VALTAN_CINEMATIC_CAMERA_EASING::HOLD);
	cue.eTrackingMode = VALTAN_CINEMATIC_TRACKING_MODE::WORLD;
	cue.Keyframes.reserve(shot.keyframes.size());

	// 판단 1. cue.Keyframes에 넣을 값은 shot.keyframes의 각 항목에서 가져온다.
	for (const EDITOR_CAMERA_KEYFRAME& source : shot.keyframes)
	{
		VALTAN_CINEMATIC_CAMERA_KEYFRAME keyframe{};
		keyframe.strSceneId = source.sceneId;
		keyframe.iTimeMs = static_cast<uint32_t>((std::max)(0, source.timeMs));
		keyframe.vEye = source.eye;
		keyframe.vLookAt = source.lookAt;
		keyframe.fFovYDegrees = source.fovYDegrees;
		keyframe.vUp = source.up;
		keyframe.hasUp = source.hasUp;
		cue.Keyframes.push_back(std::move(keyframe));
	}

	outPose.vEye = shot.eye;
	outPose.vLookAt = shot.lookAt;
	outPose.fFovYDegrees = shot.fovYDegrees;

	if (cue.Keyframes.empty())
	{
		return true;
	}

	return CValtanCinematicCameraController::Sample_Cue(cue, elapsedMs / 1000.f, outPose);
}

// 현재 도구 창에 “Palette”, “AssetPaletteList” 항목을 구성해 표시한다.
void CMapTool::Render_Palette(f32_t childHeight)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Map.Palette");
	ImGui::TextUnformatted("Palette");
	ImGui::SetNextItemWidth(-FLT_MIN);
	ImGui::InputTextWithHint("##AssetFilter", "search name, id, group, evidence...", m_Filter, sizeof(m_Filter));

	const f32_t listHeight = (std::max)(120.f, childHeight - ImGui::GetTextLineHeightWithSpacing() * 2.f);
	ImGui::BeginChild("AssetPaletteList", ImVec2(0.f, listHeight), true);

	const auto renderAssetRow = [&](const MAP_ASSET_ENTRY& asset)
	{
		ImGui::PushID(asset.id.c_str());

		const bool_t favorite = m_FavoriteAssetIds.contains(asset.id);

		if (ImGui::SmallButton(favorite ? "*" : "+"))
		{
			if (favorite)
			{
				m_FavoriteAssetIds.erase(asset.id);
			}
			else
			{
				m_FavoriteAssetIds.insert(asset.id);
			}
		}

		// 판단 1. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
		if (ImGui::IsItemHovered())
		{
			ImGui::SetTooltip(favorite ? "Remove from candidate board" : "Add to candidate board");
		}

		ImGui::SameLine();

		const bool_t selected = asset.id == m_SelectedAssetId;

		if (ImGui::Selectable(asset.label.c_str(), selected))
		{
			Select_Asset(asset);
		}

		if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
		{
			if (!selected)
			{
				Select_Asset(asset);
			}

			Arm_SelectedAsset();
		}

		if (ImGui::IsItemHovered())
		{
			ImGui::BeginTooltip();
			ImGui::TextUnformatted(asset.id.c_str());
			ImGui::TextWrapped("%s", asset.modelRelativePath.string().c_str());
			ImGui::TextWrapped("Evidence: %s", asset.evidence.c_str());
			ImGui::TextDisabled("Single click: preview | Double click: arm placement");
			ImGui::EndTooltip();
		}

		ImGui::PopID();
	};

	const bool_t hasFilter = '\0' != m_Filter[0];

	if (!m_FavoriteAssetIds.empty())
	{
		size_t visibleFavorites = 0;

		for (const MAP_ASSET_ENTRY& asset : m_Catalog.Get_Entries())
		{
			if (m_FavoriteAssetIds.contains(asset.id) &&
				MatchesFilter(asset.label + " " + asset.id + " " + asset.groupLabel + " " + asset.evidence, m_Filter))
			{
				++visibleFavorites;
			}
		}

		if (0 != visibleFavorites)
		{
			if (hasFilter)
			{
				ImGui::SetNextItemOpen(true, ImGuiCond_Always);
			}

			const string header = "Candidate Board (" + std::to_string(visibleFavorites) + ")###favorite-assets";

			if (ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
			{
				for (const MAP_ASSET_ENTRY& asset : m_Catalog.Get_Entries())
				{
					if (m_FavoriteAssetIds.contains(asset.id) &&
						MatchesFilter(
							asset.label + " " + asset.id + " " + asset.groupLabel + " " + asset.evidence,
							m_Filter))
					{
						renderAssetRow(asset);
					}
				}
			}
		}
	}

	vector<string> groupOrder;
	unordered_map<string, vector<const MAP_ASSET_ENTRY*>> groups;

	// 판단 2. groupOrder에 넣을 값은 m_Catalog.Get_Entries()의 각 항목에서 가져온다.
	for (const MAP_ASSET_ENTRY& asset : m_Catalog.Get_Entries())
	{
		if (!MatchesFilter(asset.label + " " + asset.id + " " + asset.groupLabel + " " + asset.evidence, m_Filter))
		{
			continue;
		}

		if (!groups.contains(asset.groupId))
		{
			groupOrder.push_back(asset.groupId);
		}

		groups[asset.groupId].push_back(&asset);
	}

	for (const string& groupId : groupOrder)
	{
		const vector<const MAP_ASSET_ENTRY*>& assets = groups[groupId];

		// 판단 3. assets에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
		if (assets.empty())
		{
			continue;
		}

		if (hasFilter)
		{
			ImGui::SetNextItemOpen(true, ImGuiCond_Always);
		}

		const string header =
			assets.front()->groupLabel + " (" + std::to_string(assets.size()) + ")###group-" + groupId;
		const ImGuiTreeNodeFlags flags =
			"valtan-confirmed" == groupId ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;

		if (ImGui::CollapsingHeader(header.c_str(), flags))
		{
			for (const MAP_ASSET_ENTRY* pAsset : assets)
			{
				renderAssetRow(*pAsset);
			}
		}
	}

	ImGui::EndChild();
}

// 현재 도구 창에 “Hierarchy”, “PlacementHierarchy” 항목을 구성해 표시한다.
void CMapTool::Render_Hierarchy(f32_t childHeight)
{
	ImGui::TextUnformatted("Hierarchy");
	ImGui::InputTextWithHint(
		"##PlacementFilter",
		"name, asset ID, source placement ID...",
		m_PlacementFilter,
		sizeof(m_PlacementFilter));

	const auto& placements = Authoring_Placements();
	const bool_t hasFilter = m_PlacementFilter[0] != '\0';
	vector<const PLACED_ENTRY*> filtered;

	if (hasFilter)
	{
		// 판단 1. filtered에 넣을 값은 placements의 각 항목에서 가져온다.
		for (const auto& entry : placements)
		{
			const auto* asset = m_Catalog.Find(entry.record.assetId);

			if (MatchesFilter(
					(asset ? asset->label : string{}) + " " + entry.record.assetId + " " +
						entry.record.sourcePlacementId,
					m_PlacementFilter))
			{
				filtered.push_back(&entry);
			}
		}
	}

	const f32_t listHeight = (std::max)(120.f, childHeight - ImGui::GetTextLineHeightWithSpacing() * 3.f);
	ImGui::BeginChild("PlacementHierarchy", ImVec2(0.f, listHeight), true);
	ImGuiListClipper clipper;
	clipper.Begin(static_cast<int>(hasFilter ? filtered.size() : placements.size()));

	while (clipper.Step())
	{
		for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index)
		{
			const PLACED_ENTRY& entry = hasFilter ? *filtered[index] : placements[index];
			const MAP_ASSET_ENTRY* pAsset = m_Catalog.Find(entry.record.assetId);
			const string assetLabel = nullptr == pAsset ? entry.record.assetId : pAsset->label;
			const string label = "[" + entry.record.sourceLevel + "] " + assetLabel + " | " +
								 entry.record.sourcePlacementId + "###placement-" +
								 std::to_string(entry.record.placementId);

			ImGui::PushID(reinterpret_cast<void*>(static_cast<uintptr_t>(entry.record.placementId)));

			const bool_t selected = entry.record.placementId == m_iSelectedPlacementId;

			if (ImGui::Selectable(label.c_str(), selected))
			{
				m_iSelectedPlacementId = entry.record.placementId;
			}

			// 판단 2. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("%s", entry.record.sourcePlacementId.c_str());
			}

			ImGui::PopID();
		}
	}

	ImGui::EndChild();
}

void CMapTool::Render_Inspector()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "ImGui.Tool.Map.Inspector");
	ImGui::TextUnformatted("Inspector");
#ifdef _DEBUG
	if (ImGui::Button(m_bModelPickArmed ? "Cancel model pick" : "Pick Model"))
	{
		m_bModelPickArmed = !m_bModelPickArmed;

		if (m_bModelPickArmed)
		{
			m_ePlacementState = PLACEMENT_STATE::IDLE;
			m_iModelPickLevel = CGameInstance::Get().Get_CurrentLevelID();
			m_ModelPickAreaId = m_Catalog.Get_AreaId();
			m_bPreviousMouseDown = true;
			m_Status = "Click a map model to edit its Transform. Escape or right-click cancels.";
		}
	}
	if (m_bModelPickArmed)
	{
		ImGui::TextDisabled("Click an existing map model in the scene.");
	}
#endif

	PLACED_ENTRY* pEntry = Find_Placement(m_iSelectedPlacementId);

	// 판단 1. pEntry의 멤버 record에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pEntry)
	{
		ImGui::TextDisabled("Pick a model in the scene or select it in Hierarchy.");
		return;
	}

	const MAP_ASSET_ENTRY* selectedAsset = m_Catalog.Find(pEntry->record.assetId);
	ImGui::TextWrapped("%s", selectedAsset ? selectedAsset->label.c_str() : pEntry->record.assetId.c_str());
	ImGui::TextDisabled("Placement #%llu", static_cast<unsigned long long>(pEntry->record.placementId));
	ImGui::SeparatorText("Transform");
	ImGui::BeginDisabled(
		m_PlacementPublishRunner.Is_Running() || (m_bRuntimeAuthoring && !Can_ChangeRuntimeStructure()));

	// runtime carrier나 full-source draft가 갱신되어도 현재 입력의 기준값은 이 프레임의 복사본으로 유지한다.
	const MAP_PLACEMENT_RECORD authored = Authored_Placement(*pEntry);
	float3_t position = authored.position;
	float4_t quaternion = authored.rotationQuaternion;
	float3_t scale = authored.signedScale;
	bool_t visible = authored.visible;

	// Euler는 표시용이며 저장 정본은 quaternion이다. 같은 선택의 성공한 각도를 보존하여
	// 드래그 도중 yaw ±180/pitch ±90에서 매 프레임 재분해되는 축 뒤집힘을 막는다.
	const float4_t& previousQuaternion = m_vInspectorRotationQuaternion;
	const bool_t sameRotation = (quaternion.x == previousQuaternion.x && quaternion.y == previousQuaternion.y &&
								 quaternion.z == previousQuaternion.z && quaternion.w == previousQuaternion.w) ||
								(quaternion.x == -previousQuaternion.x && quaternion.y == -previousQuaternion.y &&
								 quaternion.z == -previousQuaternion.z && quaternion.w == -previousQuaternion.w);

	if (m_InspectorRotationAreaId != m_Catalog.Get_AreaId() ||
		m_iInspectorRotationPlacementId != authored.placementId || !sameRotation)
	{
		m_InspectorRotationAreaId = m_Catalog.Get_AreaId();
		m_iInspectorRotationPlacementId = authored.placementId;
		m_vInspectorRotationDegrees = DeployQuaternionToEulerDegrees(quaternion);
		m_vInspectorRotationQuaternion = quaternion;
	}

	float3_t rotationDegrees = m_vInspectorRotationDegrees;
	ImGui::PushItemWidth(-ImGui::GetFontSize() * 11.f);

	const bool_t positionChanged = ImGui::DragFloat3("Position (m)", &position.x, 0.1f);
	const bool_t rotationChanged = ImGui::DragFloat3("Rotation (deg XYZ)", &rotationDegrees.x, 0.25f);

	if (rotationChanged)
	{
		quaternion = DeployEulerDegreesToQuaternion(rotationDegrees);
	}

	const bool_t scaleChanged = ImGui::DragFloat3("Scale XYZ", &scale.x, 0.01f, -1000.f, 1000.f);
	ImGui::PopItemWidth();
	ImGui::TextDisabled("X / Y / Z | Ctrl+click a value to type | Negative scale mirrors an axis.");

	if (positionChanged || rotationChanged || scaleChanged)
	{
		const vector_t rawQuaternion = XMLoadFloat4(&quaternion);
		const float quaternionLength = XMVectorGetX(XMVector4Length(rawQuaternion));
		const bool_t scaleIsValid =
			std::abs(scale.x) >= 0.000001f && std::abs(scale.y) >= 0.000001f && std::abs(scale.z) >= 0.000001f;

		if (!std::isfinite(quaternionLength) || quaternionLength < 0.000001f || !scaleIsValid)
		{
			m_Status = "Transform edit rejected: zero quaternion/scale axis";
		}
		else
		{
			// 판단 2. 위치/크기만 바꾸면 저장된 quaternion을 그대로 유지한다. 회전 입력에만 정규화를 적용한다.
			if (rotationChanged)
			{
				vector_t normalized = XMQuaternionNormalize(rawQuaternion);

				if (XMVectorGetW(normalized) < 0.f)
				{
					normalized = XMVectorNegate(normalized);
				}

				XMStoreFloat4(&quaternion, normalized);
			}

			MAP_PLACEMENT_RECORD staged = authored;
			staged.position = position;
			staged.rotationQuaternion = quaternion;
			staged.signedScale = scale;

			const auto result = CMapAssetManager::Apply_PlacementTransform(
				m_iAuthoringLevelIndex,
				m_Catalog,
				*pEntry,
				staged,
				m_Status);

			if (result == CMapAssetManager::PLACEMENT_TRANSFORM_RESULT::APPLIED)
			{
				Remember_RuntimePlacement(pEntry->record);
				m_bDirty = true;

				if (rotationChanged)
				{
					m_vInspectorRotationDegrees = rotationDegrees;
					m_vInspectorRotationQuaternion = quaternion;
				}
			}
		}
	}

	if (ImGui::Checkbox("Visible", &visible))
	{
		if (Set_RuntimeVisible(*pEntry, visible))
		{
			pEntry->record.visible = visible;
			MAP_PLACEMENT_RECORD saved = Authored_Placement(*pEntry);
			saved.visible = visible;
			Remember_RuntimePlacement(saved);
			m_bDirty = true;

			if (!m_bRuntimeAuthoring)
			{
				Set_EnvironmentPhase(m_EnvironmentPhase);
			}
		}
		else
		{
			m_Status = "Visibility edit failed";
		}
	}

	ImGui::EndDisabled();

	ImGui::BeginDisabled(m_PlacementPublishRunner.Is_Running());

	const bool_t saveRequested = ImGui::Button("Save changes##PlacementInspector");

	// 판단 3. 직전에 그린 위젯 위에 포인터가 있을 때만 그 위젯의 도움말을 표시한다.
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
	{
		ImGui::SetTooltip("Save all current map placement changes and publish them for the next level entry.");
	}

	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextDisabled(
		"%s",
		m_PlacementPublishRunner.Is_Running() ? "Publishing..."
											  : (m_bDirty ? "Unsaved map changes" : "Map changes saved"));

	if (saveRequested)
	{
		// 기존 linked save/CAS/publisher가 정본을 갱신한다. 저장 이후 차용한 배치 포인터는 다시 쓰지 않는다.
		(void)Save_AndPublishPlacements();
		return;
	}

	ImGui::TextWrapped("%s", m_Status.c_str());

	// 접힌 상태에서는 원본 진단 DTO와 LowPoly 패널의 모델/재질 준비도 수행하지 않는다.
	// 판단 4. ‘Advanced / Source and model details’ 항목을 펼친 동안에만 하위 편집 위젯을 구성한다.
	if (ImGui::CollapsingHeader("Advanced / Source and model details"))
	{
		ImGui::TextWrapped("Source: %s", pEntry->record.sourcePlacementId.c_str());
		ImGui::TextWrapped(
			"Level: %s | Transform: %s",
			pEntry->record.sourceLevel.c_str(),
			pEntry->record.transformSource.c_str());
		ImGui::TextWrapped("Asset: %s", pEntry->record.assetId.c_str());
		ImGui::Text("Runtime: %s", pEntry->batch ? "Static Batch" : "Standalone Fallback");

		const bool_t mirrored =
			pEntry->record.signedScale.x * pEntry->record.signedScale.y * pEntry->record.signedScale.z < 0.f;

		ImGui::Text("Mirrored pass: %s", mirrored ? "YES" : "NO");
#ifdef _DEBUG
		if (ImGui::Button("Open Object Details"))
		{
			if (auto* app = CClientDeveloperTools::Get().Find_WorldCommands())
			{
				(void)app->Debug_OpenWorldObjectDetails(
					Debug_GetActiveAreaId(),
					pEntry->record.placementId,
					false,
					m_Status);
			}

			return;
		}
		Render_ModelLowPolyPanel(*pEntry);
		// Save and apply는 현재 runtime carrier를 교체할 수 있으므로 stable ID로 다시 찾는다.
		pEntry = Find_Placement(m_iSelectedPlacementId);
		// 판단 4-1. pEntry의 멤버 record에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!pEntry)
		{
			return;
		}
#endif
		ImGui::BeginDisabled(
			m_PlacementPublishRunner.Is_Running() || (m_bRuntimeAuthoring && !Can_ChangeRuntimeStructure()));

		if (ImGui::Button("Delete selected"))
		{
			const uint64_t deletedId = pEntry->record.placementId;

			if (Remove_Placement(deletedId))
			{
				m_Status = "Deleted placement #" + std::to_string(deletedId);
			}
		}

		ImGui::EndDisabled();
	}
}

// area 조건을 만족하는 경우 area->areaId를 반환한다. 그 밖에는 ""를 반환한다.
string CMapTool::Debug_GetActiveAreaId() const
{
	const auto* area = Get_ActiveEditorArea();

	return area ? area->areaId : "";
}

// 직접 호출 · CDevTool_Manager::Update_WorldLevelTool(WorldLevelAuthoring.cpp)
// entries에서 runtimePlacementId 값이 placementId와 일치하는 항목을 찾는다.
int CMapTool::Debug_WorldLevelSelection(
	const string& areaId, const uint64_t placementId, const bool_t deploy, string& status)
{
	const int ready = Debug_PrepareEditorArea(areaId, status);

	if (ready != 1)
	{
		return ready;
	}

	if (placementId != 0u)
	{
		if (deploy)
		{
			const auto& entries = m_DeployRuntime.Get_Entries();
			const auto entry = std::find_if(
				entries.begin(),
				entries.end(),
				[placementId](const auto& value)
				{
					return value.placement.runtimePlacementId == placementId;
				});

			// 판단 1. entries의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 -1를 반환한다.
			if (entry == entries.end())
			{
				status = "The Deploy placement is absent from the current Map Tool draft.";
				return -1;
			}

			const auto* asset = m_DeployRuntime.Get_Catalog().Find(entry->placement.assetId);

			if (!asset || asset->kind != DEPLOY_PROP_MODEL_KIND::ANIM)
			{
				status =
					"Static Deploy placements are read-only in this owner. Their position remains available in World Level Tool.";
				return -1;
			}

			if (m_iSelectedAnimatedPropPlacementId != placementId)
			{
				m_iSelectedAnimatedPropPlacementId = placementId;
				Sync_AnimatedPropTransformDraft();
			}
		}
		else
		{
			if (!Find_Placement(placementId))
			{
				status = "The Map placement is absent from the current Map Tool draft.";
				return -1;
			}

			m_iSelectedPlacementId = placementId;
		}
	}

	m_eToolMode = deploy ? TOOL_MODE::WORLD_SEQUENCE : TOOL_MODE::MAP_ASSETS;
	status =
		"Selected in Map Tool. Use Save Data + publish placements to persist map changes for the next level entry.";

	return 1;
}

// 직접 호출 · CSequenceViewerPanel::Execute(SequenceViewerPanel.cpp)
// sequenceId가 비어 있는 경우 -1을 반환한다. true 값을 m_bArenaRiseAreaLoaded에 기록한다. sequenceId가 "world.sequence.instance.original_kouku"인 분기에서는 m_bCutsceneOriginalRunning에 false를 기록한다.
int CMapTool::Debug_SequenceViewer(
	const string& areaId,
	const string& sequenceId,
	const string& triggerId,
	const bool_t play,
	const bool_t stop,
	const float3_t* focus,
	string& status)
{
	const int ready = Debug_PrepareEditorArea(areaId, status);

	if (ready != 1)
	{
		return ready;
	}

	if (!triggerId.empty())
	{
		if (!m_WorldGameplayDocument.Find(triggerId))
		{
			status = "현재 편집 문서에 트리거가 없습니다: " + triggerId;
			return -1;
		}

		m_SelectedWorldPlacementId = triggerId;
		m_eToolMode = TOOL_MODE::WORLD_GAMEPLAY;
	}
	else
	{
		// 판단 1. m_pWorldSequenceToolPanel의 멤버 Get_Document에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!m_pWorldSequenceToolPanel || !m_pWorldSequenceToolPanel->Select_Instance(sequenceId))
		{
			status = "현재 편집 문서에 시퀀스가 없습니다: " + sequenceId;
			return -1;
		}

		m_eToolMode = TOOL_MODE::WORLD_SEQUENCE;
	}

	if (focus)
	{
		const auto camera = m_pAssetTestCamera.lock();

		// 판단 2. camera의 멤버 Frame_Area에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (!camera)
		{
			status = "편집 카메라가 준비되지 않았습니다.";
			return -1;
		}

		if (m_bCutsceneOriginalRunning || m_bMarioIntroRunning || 0.f <= m_fCutsceneScrubMs)
		{
			status = "컷신 카메라가 재생/편집 중입니다. 해당 연출을 Stop하고 Go To를 다시 눌러 주세요.";
			return -1;
		}

		End_CutsceneCameraTrack();
		camera->Frame_Area(*focus, 8.f);
		status = "선택한 트리거 위치로 편집 카메라를 이동했습니다.";
		return 1;
	}

	if (!play && !stop)
	{
		status = "Map Tool에서 선택했습니다. 변경은 Save 후 Publish가 필요합니다.";
		return 1;
	}

	CWorldSequencePlayer::TARGET_SET targets{};
	targets.levelIndex = m_iAuthoringLevelIndex;
	targets.pCatalog = &m_Catalog;
	targets.pPlacements = &Authoring_Placements();
	targets.pDeployRuntime = &Authoring_Deploy();
	targets.device = m_pDevice;
	targets.context = m_pContext;

	if (stop)
	{
		if (sequenceId == "world.sequence.instance.original_kouku")
		{
			for (const auto& instance : m_ArenaRisePlayer.Get_Document().Get_Instances())
			{
				if (instance.instanceId.starts_with(KOUKU_ORIGINAL_INSTANCE_PREFIX))
				{
					m_ArenaRisePlayer.Stop_Instance(instance.instanceId, targets, true);
				}
			}

			m_bCutsceneOriginalRunning = false;
			Hide_CutsceneSet();
			Apply_CutsceneArenaVisibility(false);
			End_CutsceneCameraTrack();
		}

		m_ArenaRisePlayer.Stop_Instance(sequenceId, targets, true);
		Stop_MarioIntro();
		m_fCutsceneScrubMs = m_fCutsceneLoopStartMs = m_fCutsceneLoopEndMs = -1.f;
		m_ArenaRisePlayer.Set_Paused(false);
		End_CutsceneCameraTrack();
		status = "선택 시퀀스의 편집 미리보기를 정지했습니다.";
		return 1;
	}

	// 판단 3. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 -1를 반환한다.
	if (sequenceId.empty())
	{
		status = "이 트리거는 서버 동작입니다. 아레나에서 Play를 사용해 주세요.";
		return -1;
	}

	if (!m_pWorldSequenceToolPanel ||
		!m_ArenaRisePlayer.Set_Document(m_pWorldSequenceToolPanel->Get_Document(), targets, status))
	{
		return -1;
	}

	m_bArenaRiseAreaLoaded = true;
	m_fCutsceneScrubMs = m_fCutsceneLoopStartMs = m_fCutsceneLoopEndMs = -1.f;
	m_ArenaRisePlayer.Set_Paused(false);

	if (sequenceId == "world.sequence.instance.original_kouku")
	{
		const bool_t started = Play_CutsceneOriginalRise();
		status = m_Status;
		return started ? 1 : -1;
	}

	if (!m_ArenaRisePlayer.Play(sequenceId, targets))
	{
		status = m_ArenaRisePlayer.Get_Status();
		return -1;
	}

	const auto camera = std::find_if(
		m_CameraShots.begin(),
		m_CameraShots.end(),
		[&](const EDITOR_CAMERA_SHOT& shot)
		{
			return shot.sequenceInstanceId == sequenceId;
		});

	Stop_MarioIntro();

	if (camera != m_CameraShots.end())
	{
		m_iSelectedCameraShot = static_cast<size_t>(camera - m_CameraShots.begin());
		m_MarioIntroInstanceId = sequenceId;
		m_bMarioIntroRunning = true;
	}

	status = "편집 시퀀스 미리보기 시작 (서버 상태는 바뀌지 않습니다).";

	return 1;
}

// m_EditorAreas에서 areaId 값이 areaId와 일치하는 항목을 찾는다.
int CMapTool::Debug_PrepareEditorArea(const string& areaId, string& status)
{
	if (m_iAuthoringLevelIndex != ETOUI(LEVEL::DEVELOPMENT) || !CMapEditorWorkspaceService::Is_Active())
	{
		status = "Lobby > Test에서 편집 미리보기를 사용할 수 있습니다.";
		return -1;
	}

	if (m_EditorAreaPreload.Is_Active())
	{
		status = m_Status;
		return 0;
	}

	const auto* area = Get_ActiveEditorArea();

	// 판단 1. 입력 !area || area->areaId != areaId에 대응하는 반환값은 0이다. 이 조건을 통과하지 않은 입력에는 1를 사용한다.
	if (!area || area->areaId != areaId)
	{
		if (Has_UnsavedAuthoring())
		{
			status = "Map Tool의 수정 사항을 저장한 뒤 다시 실행해 주세요.";
			return -1;
		}

		const auto found = std::find_if(
			m_EditorAreas.begin(),
			m_EditorAreas.end(),
			[&](const EDITOR_AREA_DESCRIPTOR& value)
			{
				return value.areaId == areaId;
			});

		if (found == m_EditorAreas.end() || !Begin_EditorAreaSwitch(static_cast<size_t>(found - m_EditorAreas.begin())))
		{
			status = "Area 준비 실패: " + m_Status;
			return -1;
		}

		status = "Area를 준비하고 있습니다.";
		return 0;
	}

	return 1;
}

// m_WorldNpcBatchDraft가 비어 있지 않은 경우 false를 반환한다. m_pWorldSequenceToolPanel->Save에 m_Catalog, sequenceStatus를 인자로 전달한다.
bool_t CMapTool::Save_AllAuthoring()
{
	if (m_PlacementPublishRunner.Is_Running())
	{
		m_Status = "Placement publish is in progress; wait before saving.";
		return false;
	}

	if (nullptr != m_pWorldSequenceToolPanel && m_pWorldSequenceToolPanel->Is_Ready())
	{
		string sequenceStatus;

		if (!m_pWorldSequenceToolPanel->Validate(m_Catalog, Authoring_Placements(), Authoring_Deploy(), sequenceStatus))
		{
			m_Status = sequenceStatus;
			return false;
		}
	}

	if (!m_WorldNpcBatchDraft.empty())
	{
		m_WorldGameplayStatus = "Confirm or Discard the staged NPC batch before saving";
		m_Status = m_WorldGameplayStatus;
		return false;
	}

	if (m_bDestructionSimulationElementDraftDirty)
	{
		m_DestructionSimulationStatus = "Apply or Revert the debris Detail draft before saving";
		m_Status = m_DestructionSimulationStatus;
		return false;
	}

	if (m_DestructionDocument.Is_Ready() && (m_bWorldGameplayDirty || m_NavigationDocument.Is_Dirty() ||
											 m_RuntimeBlockerDocument.Is_Dirty() || m_DestructionDocument.Is_Dirty()))
	{
		string status;

		if (!Validate_CurrentDestructionReferences(status))
		{
			m_Status = status;
			m_DestructionStatus = status;
			return false;
		}
	}

	/* World sequence animation tracks reference Deploy placements by their
	   stable runtime ID, so the Deploy document is replaced first and the
	   linked map/sequence transaction only runs once it is on disk. */
	if (m_bDeployDirty && !Save_DeployPlacements())
	{
		return false;
	}

	bool_t savedLinkedMapAndSequences = false;

	if (nullptr != m_pWorldSequenceToolPanel && m_pWorldSequenceToolPanel->Is_Ready())
	{
		if (m_bDirty || m_pWorldSequenceToolPanel->Is_Dirty())
		{
			if (!Save_PlacementsAndWorldSequences())
			{
				return false;
			}

			savedLinkedMapAndSequences = true;
		}
	}

	// 판단 1. m_Status 갱신은 Save_Placements 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!savedLinkedMapAndSequences && m_bDirty && !Save_Placements())
	{
		return false;
	}

	if (m_bSpawnGroupsDirty && !Save_SpawnGroups())
	{
		m_Status = m_WorldGameplayStatus;
		return false;
	}

	if ((m_bWorldGameplayDirty || m_bWorldNpcBehaviorDraftDirty) && !Save_WorldGameplay())
	{
		m_Status = m_WorldGameplayStatus;
		return false;
	}

	if ((m_NavigationDocument.Is_Dirty() || m_RuntimeBlockerDocument.Is_Dirty()) && !Save_Navigation())
	{
		m_Status = m_NavigationStatus;
		return false;
	}

	if ((m_DestructionDocument.Is_Dirty() || m_DestructionSimulationDocument.Is_Dirty()) &&
		!Save_DestructionAuthoringPair())
	{
		m_Status = m_DestructionStatus;
		return false;
	}

	if (!savedLinkedMapAndSequences && nullptr != m_pWorldSequenceToolPanel && m_pWorldSequenceToolPanel->Is_Dirty())
	{
		string sequenceStatus;

		if (!m_pWorldSequenceToolPanel->Save(m_Catalog, Authoring_Placements(), Authoring_Deploy(), sequenceStatus))
		{
			m_Status = sequenceStatus;
			return false;
		}
	}

	m_Status = "Saved all changed MapTool authoring documents";

	return true;
}

// 맵·배치 소품·게임플레이·스폰·NPC·내비게이션·파괴 등 도구가 소유한 문서와 개별 초안의 미저장 변경을 함께 확인한다.
bool_t CMapTool::Has_UnsavedAuthoring() const
{
	return m_bDirty || m_bDeployDirty || m_bWorldGameplayDirty || m_bSpawnGroupsDirty ||
		   m_bWorldNpcBehaviorDraftDirty || !m_WorldNpcBatchDraft.empty() || m_NavigationDocument.Is_Dirty() ||
		   m_RuntimeBlockerDocument.Is_Dirty() || m_DestructionDocument.Is_Dirty() ||
		   m_DestructionSimulationDocument.Is_Dirty() || m_bDestructionSimulationElementDraftDirty ||
		   (nullptr != m_pWorldSequenceToolPanel && m_pWorldSequenceToolPanel->Is_Dirty());
}

// 현재 편집 Area ID로 해당 월드 시퀀스 저작 문서 경로를 구성한다.
std::filesystem::path CMapTool::Get_WorldSequencePath() const
{
	const EDITOR_AREA_DESCRIPTOR* active = Get_ActiveEditorArea();

	return nullptr == active
			   ? std::filesystem::path{}
			   : active->sourcePlacements.parent_path() /
					 std::filesystem::path(active->sourcePlacements.stem().wstring() + L".worldsequences.json");
}

NS_END

#ifdef _DEBUG
NS_BEGIN(Client)

// Inspector의 현재 선택에서 값 DTO만 만든다. batch CModel은 같은 asset의 여러 instance가
// 공유할 수 있으므로 여기서 buffer를 고치지 않고 생성·저장 정책은 공용 서비스에 맡긴다.
void CMapTool::Render_ModelLowPolyPanel(const PLACED_ENTRY& entry)
{
	if (!m_ModelLowPolyPanel)
	{
		return;
	}

	const auto* asset = m_Catalog.Find(entry.record.assetId);

	// 판단 1. asset의 멤버 id에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!asset)
	{
		return;
	}

	MAP_MODEL_LOW_POLY_SELECTION selection;
	selection.areaId = m_Catalog.Get_AreaId();
	selection.assetId = asset->id;
	selection.placementId = entry.record.placementId;
	selection.levelIndex = m_iAuthoringLevelIndex;
	selection.meshIndex = m_iModelPickedPlacementId == entry.record.placementId ? m_iModelPickedMeshIndex : UINT32_MAX;
	selection.modelRelativePath = asset->modelRelativePath;
	selection.resolvedModelPath = asset->resolvedModelPath;
	selection.materialOverrides = asset->materialOverrides;
	shared_ptr<Engine::CModel> model;

	if (entry.object)
	{
		model = std::dynamic_pointer_cast<Engine::CModel>(entry.object->Get_Component(L"Com_Model"));
	}
	else if (entry.batch)
	{
		model = std::dynamic_pointer_cast<Engine::CModel>(entry.batch->Get_Component(L"Com_Model"));
	}

	if (model)
	{
		for (uint32_t mesh = 0u; mesh < model->Get_NumMeshes(); ++mesh)
		{
			selection.currentVertexCount += model->Get_MeshVertexCount(mesh);
			selection.currentIndexCount += model->Get_MeshIndexCount(mesh);
		}
	}

	m_ModelLowPolyPanel->Render(selection);
}

NS_END
#endif

NS_BEGIN(Client)
// 화면의 “Reset view” 항목의 입력 분기에서 Reset_Camera를 호출해 편집 명령을 적용한다.
void CMapTool::Render_AssetPreview()
{
	ImGui::SeparatorText("Selected Asset Preview");

	const MAP_ASSET_ENTRY* pAsset = Get_SelectedAsset();

	if (nullptr == pAsset || nullptr == m_pAssetPreview || !m_pAssetPreview->Has_Asset())
	{
		ImGui::BeginChild("AssetPreviewEmpty", ImVec2(0.f, 280.f), true);
		ImGui::TextDisabled("Select an asset from a folder. No world placement is required.");

		// 판단 1. m_pAssetPreview의 참조를 얻은 경우에만 멤버 Get_Status에 접근한다.
		if (nullptr != m_pAssetPreview)
		{
			ImGui::TextWrapped("%s", m_pAssetPreview->Get_Status().c_str());
		}

		Render_DecoderReport();
		ImGui::EndChild();
		return;
	}

	const f32_t panelHeight = (std::max)(320.f, ImGui::GetContentRegionAvail().y);
	ImGui::BeginChild("AssetPreviewPanel", ImVec2(0.f, panelHeight), true);

	// 판단 2. 표가 현재 프레임에 열렸을 때만 열과 행을 제출한다.
	if (ImGui::BeginTable("AssetPreviewColumns", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
	{
		ImGui::TableSetupColumn("Preview Image", ImGuiTableColumnFlags_WidthStretch, 0.68f);
		ImGui::TableSetupColumn("Preview Information", ImGuiTableColumnFlags_WidthStretch, 0.32f);
		ImGui::TableNextRow();

		ImGui::TableSetColumnIndex(0);

		const ImVec2 available = ImGui::GetContentRegionAvail();
		const ImVec2 imageSize((std::max)(256.f, available.x), (std::max)(256.f, panelHeight - 12.f));

		m_pAssetPreview->Render(static_cast<uint32_t>(imageSize.x), static_cast<uint32_t>(imageSize.y));

		ID3D11ShaderResourceView* pTexture = m_pAssetPreview->Get_TextureView();

		if (nullptr != pTexture)
		{
			const ImTextureID textureId = static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(pTexture));
			ImGui::Image(ImTextureRef(textureId), imageSize, ImVec2(0.f, 0.f), ImVec2(1.f, 1.f));

			if (ImGui::IsItemHovered())
			{
				const ImGuiIO& io = ImGui::GetIO();

				if (ImGui::IsMouseDragging(ImGuiMouseButton_Left))
				{
					m_pAssetPreview->Orbit(io.MouseDelta.x, io.MouseDelta.y);
				}

				if (0.f != io.MouseWheel)
				{
					m_pAssetPreview->Zoom(io.MouseWheel);
				}
			}
		}
		else
		{
			ImGui::TextWrapped("Preview texture is unavailable: %s", m_pAssetPreview->Get_Status().c_str());
		}

		ImGui::TableSetColumnIndex(1);
		ImGui::TextWrapped("%s", m_pAssetPreview->Get_Label().c_str());
		ImGui::Separator();
		ImGui::TextWrapped("Group: %s", pAsset->groupLabel.c_str());
		ImGui::TextWrapped("Evidence: %s", pAsset->evidence.c_str());
		ImGui::TextWrapped("Asset ID: %s", m_pAssetPreview->Get_AssetId().c_str());
		ImGui::TextWrapped("Model: %s", m_pAssetPreview->Get_ModelPath().c_str());

		const float3_t dimensions = m_pAssetPreview->Get_Dimensions();
		ImGui::Text("Meshes: %u", m_pAssetPreview->Get_MeshCount());
		ImGui::Text("Bounds: %.3f x %.3f x %.3f", dimensions.x, dimensions.y, dimensions.z);
		ImGui::TextWrapped("Preview: %s", m_pAssetPreview->Get_Status().c_str());

		// 판단 2-1. ‘Reset view’에 선택 입력이 들어온 프레임에만 m_pAssetPreview->Reset_Camera을 호출한다.
		if (ImGui::Button("Reset view"))
		{
			m_pAssetPreview->Reset_Camera();
		}

		ImGui::SameLine();

		if (ImGui::Button("Arm placement"))
		{
			Arm_SelectedAsset();
		}

		ImGui::TextDisabled("LMB drag: orbit | Mouse wheel: zoom");
		Render_DecoderReport();
		ImGui::EndTable();
	}

	ImGui::EndChild();
}

// 현재 도구 창에 “Last .wmodel decode” 항목을 구성해 표시한다.
void CMapTool::Render_DecoderReport() const
{
	ImGui::SeparatorText("Last .wmodel decode");

	const MODEL_DECODE_REPORT report = CModelDecoderRegistry::Get().Get_LastReport();

	// 판단 1. 경로가 비었으면 아직 디코딩한 모델이 없다. 시도한 경로가 있으면 성공한 모델의 구성 수와 실패한 디코더의
	// 진단을 구별해 표시한다.
	if (report.meshPath.empty())
	{
		ImGui::TextDisabled("No binary model decode has been requested yet.");
		return;
	}

	ImGui::Text(
		"Status: %s | Decoder: %s",
		report.succeeded ? "LOADED" : "FAILED",
		report.decoderName.empty() ? "not recognized" : report.decoderName.c_str());
	ImGui::TextWrapped("Source: %s", report.meshPath.string().c_str());

	if (report.succeeded)
	{
		ImGui::Text(
			"Meshes: %u | Materials: %u | Vertices: %llu | Indices: %llu",
			report.meshCount,
			report.materialCount,
			static_cast<unsigned long long>(report.vertexCount),
			static_cast<unsigned long long>(report.indexCount));
	}
	else
	{
		ImGui::TextWrapped("Reason: %s", report.error.c_str());
	}
}

// PLACEMENT_STATE::IDLE 값을 m_ePlacementState에 기록한다. asset.id 값을 m_SelectedAssetId에 대응시켜 기록한다.
void CMapTool::Select_Asset(const MAP_ASSET_ENTRY& asset)
{
	m_SelectedAssetId = asset.id;
	m_ePlacementState = PLACEMENT_STATE::IDLE;

	if (nullptr == m_pAssetPreview || FAILED(m_pAssetPreview->Select_Asset(m_iAuthoringLevelIndex, asset)))
	{
		m_Status = nullptr == m_pAssetPreview ? "Preview service is not initialized." : m_pAssetPreview->Get_Status();
		return;
	}

	m_Status = "Previewing " + asset.label + "; use Arm placement or double-click the Palette row to place it.";
}

// pAsset가 null인 경우 이 단계에서 반환한다. PLACEMENT_STATE::ARMED 값을 m_ePlacementState에 기록한다.
void CMapTool::Arm_SelectedAsset()
{
	const MAP_ASSET_ENTRY* pAsset = Get_SelectedAsset();

	// 판단 1. pAsset의 멤버 label에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pAsset)
	{
		m_Status = "Select an asset before arming placement.";
		return;
	}

	m_ePlacementState = PLACEMENT_STATE::ARMED;
	m_Status = "Placement armed for " + pAsset->label + "; click the first rendered triangle surface.";
}

// 호출 위치 · CMapTool::Render_Toolbar
// m_SelectedAssetId를 m_Catalog의 Find에 전달해 얻은 결과를 반환한다.
const MAP_ASSET_ENTRY* CMapTool::Get_SelectedAsset() const
{
	return m_Catalog.Find(m_SelectedAssetId);
}
// CMapTool의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
// 생성 위치 · CToolWorkspace::Open_Map(ToolWorkspace.cpp)에서 이 형식의 소유 객체를 생성한다.
CMapTool::CMapTool() = default;
CMapTool::~CMapTool() = default;
// preview의 내용을 m_pAssetPreview로 이동해 보관한다. 입력 pDevice와 pContext를 lowPolyPanel->Initialize에 전달한다.
HRESULT CMapTool::Initialize(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
#ifdef _DEBUG
	auto lowPolyPanel = std::make_unique<CMapModelLowPolyPanel>();
	if (FAILED(lowPolyPanel->Initialize(pDevice, pContext)))
	{
		return E_FAIL;
	}
#endif
	auto preview = std::make_unique<CMapAssetPreview>();

	// 판단 1. preview->Initialize의 성공을 전제로 pContext.Get이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를 중단한다.
	if (FAILED(preview->Initialize(pDevice, pContext)))
	{
		return E_FAIL;
	}

	auto navigationResources = std::make_unique<NAVIGATION_RENDER_RESOURCES>();
	auto destructionSimulationController = std::make_unique<CDestructionSimulationController>();
	auto worldSequenceToolPanel = std::make_unique<CWorldSequenceToolPanel>();
	navigationResources->pBatch = make_shared<PrimitiveBatch<VertexPositionColor>>(pContext.Get());
	navigationResources->pEffect = make_shared<BasicEffect>(pDevice.Get());
	navigationResources->pEffect->SetVertexColorEnabled(true);

	const void* vertexShaderByteCode = nullptr;
	size_t byteCodeLength = {};
	navigationResources->pEffect->GetVertexShaderBytecode(&vertexShaderByteCode, &byteCodeLength);

	if (FAILED(pDevice->CreateInputLayout(
			VertexPositionColor::InputElements,
			VertexPositionColor::InputElementCount,
			vertexShaderByteCode,
			byteCodeLength,
			navigationResources->pInputLayout.GetAddressOf())))
	{
		return E_FAIL;
	}

	m_pDevice = pDevice;
	m_pContext = pContext;
	m_pAssetPreview = std::move(preview);
#ifdef _DEBUG
	m_ModelLowPolyPanel = std::move(lowPolyPanel);
#endif
	m_pNavigationRenderResources = std::move(navigationResources);
	m_pDestructionSimulationController = std::move(destructionSimulationController);
	m_pWorldSequenceToolPanel = std::move(worldSequenceToolPanel);

	return S_OK;
}
NS_END
