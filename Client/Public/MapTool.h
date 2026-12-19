#pragma once

#include "Client_Defines.h"
#include "Loading_MapCatalog.h"
#include "MapDataFormat.h"
#include "MapAssetManager.h"
#include "MapPublishRunner.h"
#include "WorldSequencePlayer.h"
#include "MapLightPresentationRuntime.h"
#include "DeployPropRuntime.h"
#include "DestructionSimulationDocument.h"
#include "EncounterPatternReference.h"
#include "WorldDestructionDocument.h"
#include "NavGridBaker.h"
#include "NavGridPaintDocument.h"
#include "Loading_MapNavigation.h"
#include "NavRuntimeBlockerDocument.h"
#include "WorldGameplayDocument.h"
#include "SpawnGroupDocument.h"

/* The integrated cutscene view borrows the Composition session the Sequencer
   shell already owns. Declared, not included, so this header stays light. */
NS_BEGIN(Client)
class ICompositionWorkbenchSession;
NS_END

NS_BEGIN(Client)

class CMapAssetObject;
class CMapAssetPreview;
#ifdef _DEBUG
class CMapModelLowPolyPanel;
#endif
class CMapStaticBatchObject;
class CTrigger_Box;
class CActorObject;
class CCamera_Free;
class CDestructionSimulationController;
class CWorldSequenceToolPanel;
struct VALTAN_CINEMATIC_CAMERA_POSE;
class CMapTool final
{
public:
	/* Multiple authoring windows may stay visible at once. Only the workspace's
	   focused input owner may mutate the world viewport; background document,
	   preload and playback updates continue for every open Map Tool window. */
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_Map
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update(f32_t fTimeDelta, bool_t bAllowWorldInput = true);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	void Render();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	bool Needs_AuthoringFrame() const;

	void Toggle();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Toggle
	void SetOpen(bool_t isOpen);
	// 대표 호출 위치 · ToolWorkspace.cpp의 CToolWorkspace::Open_Map
	bool IsOpen() const;
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameInput
	bool_t ConsumesWorldLeftMouse() const;

private:
	enum class TOOL_MODE
	{
		MAP_ASSETS,
		WORLD_GAMEPLAY,
		WORLD_DESTRUCTION,
		WORLD_SEQUENCE,
		NAVIGATION,
		CAMERA,
	};

	enum class EDITOR_NAVIGATION_POLICY
	{
		NONE,
		SOURCE_PAINT,
		SOURCE_PAINT_BLOCKERS,
	};

	enum class EDITOR_GAMEPLAY_POLICY
	{
		NONE,
		REQUIRED,
	};

	/* One authored camera shot. The product level holds this exact pose while
	   the local Character stands inside the box, so what is framed here is
	   what ships. */
	// MapTool_CameraShots.cpp의 CMapTool::Render_CameraShotSection에서 eye·fovYDegrees 필드에 값을 기록한다.
	// MapTool.cpp의 CMapTool::Sample_ShotCameraTrack에서 eye·fovYDegrees 값을 읽는다.
	struct EDITOR_CAMERA_KEYFRAME final
	{
		/* Stable within its shot; the runtime rejects duplicates. Never a
		   list index, so reordering keys cannot silently rebind one. */
		string sceneId;
		int32_t timeMs = 0;
		float3_t eye = {};
		float3_t lookAt = {};
		f32_t fovYDegrees = 50.f;
		float3_t up = {0.f, 1.f, 0.f};
		bool_t hasUp = false;
	};

	// MapTool_CameraShots.cpp의 CMapTool::Parse_CameraShotDocument에서 blendInMs·blendOutMs 필드에 값을 기록한다.
	// MapTool.cpp의 CMapTool::Sample_ShotCameraTrack에서 easingIndex·eye 값을 읽는다.
	struct EDITOR_CAMERA_SHOT final
	{
		string shotId;
		string displayName;
		int32_t defaultHoldMs = 3000;
		bool_t patternOnly = false;
		bool_t linearTransition = false;
		/* Empty means the box decides. Naming a sequence instance makes
		   the shot hold for exactly that sequence. */
		string sequenceInstanceId;
		float3_t center = {};
		float3_t halfExtents = float3_t(8.f, 4.f, 8.f);
		f32_t yawDegrees = 0.f;
		float3_t eye = {};
		float3_t lookAt = {};
		f32_t fovYDegrees = 60.f;
		int32_t blendInMs = 2000;
		int32_t blendOutMs = 1000;
		int32_t priority = 10;
		/* On: the shot slides with the local Character instead of pinning
		   one pose. Both offsets are added to that Character's position. */
		bool_t followsPlayer = false;
		float3_t followEyeOffset = {};
		float3_t followLookAtOffset = {};
		/* An empty list keeps the shot pose; one key holds an explicit pose
		   and two or more keys animate on the product sequence clock. */
		vector<EDITOR_CAMERA_KEYFRAME> keyframes;
		int32_t trackDurationMs = 0;
		int32_t interpolationIndex = 1;
		int32_t easingIndex = 1;
	};

	/* One camera occurrence inside a cutscene. The shot owns the framing and
	   its own key times; this owns only where that shot starts on the whole
	   cutscene clock, so two cutscenes can reuse one shot at different times. */
	// MapTool_CameraShots.cpp의 CMapTool::Parse_CameraShotDocument에서 cutId·shotId 필드에 값을 기록한다.
	// MapTool_CameraShots.cpp의 CMapTool::Parse_CameraShotDocument에서 cutId·shotId 값을 읽는다.
	struct EDITOR_CUTSCENE_CUT final
	{
		string cutId;
		string shotId;
		int32_t startMs = 0;
	};

	/* The authoring-side cutscene: the list the editor picks from. It is not a
	   combat pattern and never auto-plays; it exists so one Play shows every
	   camera cut and every World actor on one clock. */
	// MapTool_CameraShots.cpp의 CMapTool::Parse_CameraShotDocument에서 cutsceneId·displayName 필드에 값을 기록한다.
	// MapTool_Cutscenes.cpp의 CMapTool::Play_EditorCutscene에서 cutsceneId·displayName 값을 읽는다.
	struct EDITOR_CUTSCENE final
	{
		string cutsceneId;
		string displayName;
		/* The whole cutscene, which outlives the last camera cut when the
		   original hands the camera back before the actors finish. */
		int32_t durationMs = 0;
		vector<EDITOR_CUTSCENE_CUT> cameraCuts;
		/* World Sequence instances this cutscene drives. Empty is valid and
		   means camera-only, which must still play. */
		vector<string> worldInstanceIds;
	};

	enum class EDITOR_CUTSCENE_STATE
	{
		STOPPED,
		PLAYING,
		PAUSED,
	};

	// MapTool_Area.cpp의 CMapTool::Load_EditorAreaRegistry에서 allowNavigationBootstrap·areaId 필드에 값을 기록한다.
	// MapTool_Area.cpp의 CMapTool::Switch_EditorArea에서 areaId·encounterReference 값을 읽는다.
	struct EDITOR_AREA_DESCRIPTOR
	{
		string areaId;
		string label;
		std::filesystem::path sourceCatalog;
		std::filesystem::path sourcePlacements;
		std::filesystem::path sourceMaterials;
		std::filesystem::path sourceLights;
		std::filesystem::path sourceDeployCatalog;
		std::filesystem::path sourceDeployPlacements;
		std::filesystem::path navigationSource;
		std::filesystem::path navigationPaint;
		std::filesystem::path navigationBlockers;
		std::filesystem::path gameplayDocument;
		std::filesystem::path encounterReference;
		std::filesystem::path worldEventsDocument;
		std::filesystem::path destructionSimulationDocument;
		std::filesystem::path cameraShotDocument;
		EDITOR_NAVIGATION_POLICY navigationPolicy = EDITOR_NAVIGATION_POLICY::NONE;
		EDITOR_GAMEPLAY_POLICY gameplayPolicy = EDITOR_GAMEPLAY_POLICY::NONE;
		bool_t allowNavigationBootstrap = false;
	};

	/* An Area switch admits every model of the target Area before it stages a
	   single placement. Bern alone is 1003 prototypes over 1.8 GB, so that
	   admission runs on a per-frame budget and the editor keeps drawing its
	   progress instead of stalling inside one frame. */
	// MapTool_Area.cpp의 CMapTool::Begin_EditorAreaSwitch에서 Catalog·iDescriptorIndex 필드에 값을 기록한다.
	// MapTool_Area.cpp의 CMapTool::Update_EditorAreaPreload에서 iDescriptorIndex 값을 읽는다.
	struct EDITOR_AREA_PRELOAD_STATE final
	{
		// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update
		// SIZE_MAX 값이 iDescriptorIndex와 다른지 확인한다.
		bool_t Is_Active() const noexcept
		{
			return SIZE_MAX != iDescriptorIndex;
		}
		size_t iDescriptorIndex = SIZE_MAX;
		CMapAssetCatalog Catalog;
		size_t iNextEntry = 0;
	};

	enum class NAVIGATION_MODE
	{
		BAKE,
		WALKABILITY,
		DESTRUCTION_AREA,
	};

	enum class NAVIGATION_EDIT_ACTION
	{
		APPLY,
		FORCE_WALKABLE,
		ERASE,
	};
	// PLACING 동안 표면 클릭을 기다린다. 배치가 확정되면 IDLE로 돌아가 같은 클릭으로 범위를 다시 지정하지 않는다.
	enum class NAV_BOUNDS_STATE
	{
		IDLE,
		PLACING,
	};

	struct NAVIGATION_RENDER_RESOURCES;

	enum class PLACEMENT_STATE
	{
		IDLE,
		ARMED,
	};

	using PLACED_ENTRY = MAP_RUNTIME_PLACED_ENTRY;
	using STATIC_BATCH_ENTRY = MAP_RUNTIME_STATIC_BATCH_ENTRY;

	enum class ENVIRONMENT_PHASE
	{
		BASELINE,
		SPACEHOLE,
		CHAOS_GATE,
	};

	// MapTool_WorldGameplay.cpp의 CMapTool::Load_SpawnGroups에서 참조하는 자료형이다.
	struct TRIGGER_BOX_ENTRY
	{
		string placementId;
		shared_ptr<CTrigger_Box> object;
	};

	// MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel에서 object·placementId 값을 읽는다.
	struct NPC_PREVIEW_ENTRY
	{
		string placementId;
		string archetypeId;
		shared_ptr<CActorObject> object;
	};

public:
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Save_CameraShots (path에 descriptor->cameraShotDocument 전달)
	static bool_t Save_CameraShotDocumentAtomic(
		const std::filesystem::path& path, string_view expectedText, string_view text, string& outStatus);

	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Collect_MapPreviewSubtitles
	// 입력 out를 m_ArenaRisePlayer.Collect_Subtitles에 전달한다.
	void Collect_WorldSequenceSubtitles(vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE>& out) const
	{
		m_ArenaRisePlayer.Collect_Subtitles(out);
	}

private:
	/* Frame Update */
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update (반환값을 isMapAuthoringLevel에 저장)
	bool_t Is_MapAuthoringLevel() const;
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update
	CWorldSequencePlayer::TARGET_SET Runtime_AuthoringTargets(const string* classMovieBackgroundArea = nullptr) const;
	vector<PLACED_ENTRY>& Authoring_Placements();
	const vector<PLACED_ENTRY>& Authoring_Placements() const;
	vector<STATIC_BATCH_ENTRY>& Authoring_Batches();
	const vector<STATIC_BATCH_ENTRY>& Authoring_Batches() const;
	CDeployPropRuntime& Authoring_Deploy();
	const CDeployPropRuntime& Authoring_Deploy() const;
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Load_Placements
	bool_t Can_ChangeRuntimeStructure();
	/* The runtime map belongs to whichever arena Level is current. */
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update
	void Apply_RuntimeAuthoringActive(bool_t active);
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Can_ChangeRuntimeStructure
	bool_t Can_ReplaceRuntimeAuthoringTargets() const;
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector
	void Remember_RuntimePlacement(const MAP_PLACEMENT_RECORD& record);
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Load_Placements
	void Reset_RuntimePlacementDraft(const vector<MAP_PLACEMENT_RECORD>& records);
	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Remove_Placement
	void Forget_RuntimePlacement(uint64_t placementId);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::SetOpen
	void Rebase_RuntimeMotions();
	const MAP_PLACEMENT_RECORD& Authored_Placement(const PLACED_ENTRY& entry) const;
	// 호출 위치 · MapTool.cpp의 CMapTool::Update
	void Update_DestructionSimulation(f32_t fTimeDelta, bool_t isMapAuthoringLevel);
	// 호출 위치 · MapTool.cpp의 CMapTool::Update
	void Update_WorldInteraction(bool_t isAssetTest);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update
	void Handle_LevelTransition(uint32_t currentLevelIndex, bool_t isMapAuthoringLevel);

	/* Frame Render */
	// 호출 위치 · MapTool.cpp의 CMapTool::Render
	void Render_WorldOverlay(bool_t isAssetTest);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorldOverlay
	void Render_WorldNpcRouteOverlay();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorldOverlay
	void Render_WorldNpcBatchOverlay();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render
	void Render_WorkspaceBar(bool_t isAssetTest);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render
	void Render_ActiveMode(bool_t isAssetTest);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_ActiveMode
	void Render_MapAssetsPanel(bool_t isAssetTest);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_ActiveMode
	void Render_WorldGameplayPanel(bool_t isAssetTest);
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
	void Render_SpawnGroupsPanel();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_ActiveMode
	void Render_WorldDestructionPanel(bool_t isAssetTest);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_ActiveMode
	void Render_WorldSequencePanel(bool_t isAssetTest);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_WorldDestructionPanel
	void Render_DestructionSimpleEditor();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimpleEditor
	void Render_DestructionSimpleWallList();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimpleEditor
	void Render_DestructionSimpleInspector();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimpleInspector
	void Render_DestructionSimpleTimeline();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render
	void Render_DestructionSimulationWindow(bool_t isAssetTest);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationWindow
	void Render_DestructionSimulationOutliner();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationWindow
	void Render_DestructionSimulationDetail();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationWindow
	void Render_DestructionSimulationTimeline();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_WorldDestructionPanel
	void Render_DestructionEncounterSource();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_WorldDestructionPanel
	void Render_DestructionDeployList();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_WorldDestructionPanel
	void Render_DestructionWorldRows();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_WorldDestructionPanel
	void Render_DestructionNavigationRegions();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_WorldDestructionPanel
	void Render_DestructionGroupEditor();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_WorldDestructionPanel
	void Render_DestructionBindingEditor();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_WorldDestructionPanel
	void Render_DestructionTimeline();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_WorldDestructionPanel
	void Render_DestructionDiagnostics();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render
	void Render_ModeBar();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_ActiveMode
	void Render_CameraPanel();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_ActiveMode
	void Render_NavigationPanel();
	// 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationPanel
	void Render_DestructionAreaControls();
	// 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationPanel
	void Render_NavigationDiagnostics();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorldOverlay
	void Render_NavigationOverlay();
	// 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationPanel
	void Render_NavigationBakeControls();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorldOverlay
	void Render_NavigationBoundsOverlay();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_MapAssetsPanel
	void Render_Toolbar();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorldSequencePanel
	void Render_AnimatedPropsAuthoring();
	/* Authoring keeps the arena visible so it can be edited. This previews the
	   product level's cutscene start state without touching a saved document. */
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorldSequencePanel
	void Render_CutsceneArenaPreview();
	/* Runs the four card maze march states on the editor Level so the
	   crossing can be watched without a Server or an arena entry. */
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Render_CutsceneArenaPreview
	bool_t Play_CardMiroMarch();
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Render_CutsceneArenaPreview
	void Stop_CardMiroMarch();
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Update_CutsceneArenaRise
	void Apply_CutsceneCameraTrack(f32_t timeDelta);
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Stop_MarioIntro
	void End_CutsceneCameraTrack();
	/* Marshals a shot's authored track into the one cinematic cue the
	   product samples, then samples it on the given clock. A shot with
	   fewer than two keys yields its single pose. */
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Apply_CutsceneCameraTrack
	bool_t Sample_ShotCameraTrack(
		const EDITOR_CAMERA_SHOT& shot, f32_t elapsedMs, VALTAN_CINEMATIC_CAMERA_POSE& outPose) const;
	/* Plays one stage's intro camera shot -- the shot bound to
	   `world.sequence.instance.mario_<stage>_intro` -- from the top, with
	   no player and no Server, and hands the camera back when it ends. */
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Render_CutsceneArenaPreview (반환값을 introStages에 저장)
	vector<string> Collect_MarioIntroStages() const;
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Render_CutsceneArenaPreview
	bool_t Play_MarioIntro(const string& stageToken);
	// 호출 위치 · MapTool.cpp의 CMapTool::Update
	void Update_MarioIntro();
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Play_MarioIntro
	void Stop_MarioIntro();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Debug_SequenceViewer
	void Apply_CutsceneArenaVisibility(bool_t hidden);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Debug_SequenceViewer
	void Hide_CutsceneSet();
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Play_CutsceneArenaRise
	void Release_CutsceneBookPreview(uint64_t placementId);
	// 호출 위치 · MapTool.cpp의 CMapTool::Update
	void Update_CutsceneArenaRise(f32_t fTimeDelta, bool_t isMapAuthoringLevel);
	/* The generated rise is split across instances by the 32-track template
	   limit, so previewing the whole arena starts all of them together. */
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Render_CutsceneArenaPreview
	bool_t Play_CutsceneArenaRise();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Needs_AuthoringFrame
	bool_t Is_CutsceneOriginalPlaying() const;
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Debug_SequenceViewer (반환값을 started에 저장)
	bool_t Play_CutsceneOriginalRise();
	/* The camera track runs on the clock of the sequence its own shot
	   names, so key editing asks about that sequence rather than about
	   the one cutscene this Area happens to ship with. */
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraShotSection (반환값을 cutscenePlaying에 저장)
	bool_t Is_ShotCutsceneClockPlaying(const EDITOR_CAMERA_SHOT& shot) const;
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraShotSection
	bool_t Ensure_ShotCutsceneClock(const EDITOR_CAMERA_SHOT& shot);
	/* Editor cutscene session. The clock lives here rather than in the World
	   player so a cutscene with no World actors still plays: the camera is
	   sampled from absolute session time, and World instances, when the
	   cutscene names any, are seeked to that same time. */
	/* The full target set for the Area being edited, including the device and
	   context the object-resource actors need to build their models. */
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Seek_EditorCutsceneWorld
	bool_t Build_CutsceneTargets(CWorldSequencePlayer::TARGET_SET& outTargets);
	/* Only the Kouku arena Level adds the World Object prototype under its own
	   index. The isolated editor shell and every other runtime Level need the
	   tool to register it, or each actor clone fails and the cutscene plays
	   over an empty stage. */
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Play_CardMiroMarch
	bool_t Ensure_WorldObjectPrototype();
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Play_EditorCutscene (반환값을 cutscene에 저장)
	const EDITOR_CUTSCENE* Find_EditorCutscene(const string& cutsceneId) const;
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Find_CutsceneCutAt (반환값을 shot에 저장)
	const EDITOR_CAMERA_SHOT* Find_CameraShot(const string& shotId) const;
	/* The cut that owns T, plus the local time inside its shot. Null between
	   cuts, which is an authored gap and hands the camera back. */
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CutsceneSection
	const EDITOR_CUTSCENE_CUT* Find_CutsceneCutAt(
		const EDITOR_CUTSCENE& cutscene, f32_t timeMs, f32_t& outLocalMs) const;
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CutsceneSection
	bool_t Play_EditorCutscene(const string& cutsceneId);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::SetOpen
	void Stop_EditorCutscene();
	// 호출 위치 · MapTool.cpp의 CMapTool::Update
	void Update_EditorCutscene(f32_t fTimeDelta);
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Update_EditorCutscene
	bool_t Apply_EditorCutsceneCamera();
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Play_EditorCutscene
	bool_t Prepare_EditorCutsceneWorld(const EDITOR_CUTSCENE& cutscene);
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Update_EditorCutscene
	void Seek_EditorCutsceneWorld();
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraPanel
	void Render_CutsceneSection();
	/* Stops every World instance this session started, whether or not it is
	   still healthy, so a partial failure never leaves survivors behind. */
	// 대표 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Stop_EditorCutscene
	void Release_EditorCutsceneWorld(bool_t restorePlacements);
	/* A Level transition has already torn the old Level down: only the tool's
	   own references are dropped, with no placement restore. */
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Handle_LevelTransition
	void Abandon_EditorCutscene(const string& reason);
	/* Re-admits the World draft and replays the session actors after an edit,
	   so the next frame shows the unsaved change at the same time. */
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Update_EditorCutscene
	bool_t Refresh_EditorCutsceneWorldDraft();
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CutsceneSection
	void Render_CutsceneActorSection(const EDITOR_CUTSCENE& cutscene, bool_t isSession);
	/* Saves this Area's camera shots and World sequences as one unit: both
	   drafts are validated first, and a failed second write restores the
	   first. Nothing is published. */
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CutsceneSection
	bool_t Save_CutsceneAuthoring();
	/* Replays every authored Mario sequence for as long as the editor asks,
	   so a trigger box can be placed against motion that is on screen
	   instead of against a coordinate. */
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Render_CutsceneArenaPreview
	bool_t Toggle_MarioSequenceLoop();
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Update_CutsceneArenaRise
	void Update_MarioSequenceLoop(f32_t fTimeDelta, const CWorldSequencePlayer::TARGET_SET& targets);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_MapAssetsPanel
	void Render_Palette(f32_t childHeight);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_MapAssetsPanel
	void Render_Hierarchy(f32_t childHeight);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_MapAssetsPanel
	void Render_Inspector();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_MapAssetsPanel
	void Render_AssetPreview();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_AssetPreview
	void Render_DecoderReport() const;

	/* Camera Runtime */
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraPanel
	bool_t Find_AssetTestCamera();
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	bool_t Focus_ActiveEditorAreaCamera();
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	void Rebuild_EditorSublevelJumps();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_WorkspaceBar
	bool_t Jump_ToEditorSublevel(size_t jumpIndex);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorkspaceBar
	void Update_EditorSublevelJumpShortcuts();

	/* Navigation Document and Runtime */
	// 대표 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Bake_Navigation
	bool_t Load_NavigationDocument();
	bool_t Load_RuntimeBlockers();
	// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Load_RuntimeBlockers
	bool_t Register_RuntimeBlockers();
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Set_DeployPhase
	bool_t Set_NavigationCondition(const string& conditionId, bool_t value);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Save_AllAuthoring
	bool_t Save_Navigation();
	/* Resolves the paths of the grid currently selected in the Navigation
	   panel: the Area's base grid when no region is selected, otherwise
	   "<AreaId>.<regionId>". */
	// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Save_Navigation
	bool_t Resolve_SelectedNavigationContract(MAP_NAVIGATION_CONTRACT& outContract, string& outStatus) const;
	/* Switches the panel to another grid and reloads its documents. A failed
	   load restores the previous selection so the editor never shows one
	   grid's paint over another grid's cells. */
	// 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationRegionControls
	bool_t Select_NavigationRegion(string regionId);
	/* Adds the freshly baked region to the Area manifest. Called only after
	   Bake_Navigation has written its navsource. */
	// 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Bake_Navigation
	bool_t Commit_NavigationRegionManifest();
	// 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationPanel
	void Render_NavigationRegionControls();
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	bool_t Load_CameraShots(const EDITOR_AREA_DESCRIPTOR& descriptor);
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraShotSection
	bool_t Save_CameraShots();
	/* Writer text for the current draft. The revision is a parameter so a
	   dirty check can compare drafts without reading the file. */
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Load_CameraShots
	string Build_CameraShotDocumentText(const string& areaId, uint32_t revision) const;
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_WorkspaceBar
	bool_t Is_CameraShotDraftDirty() const;
	/* Shot IDs unique and non-empty, box extents positive: what the writer
	   requires before any byte of a camera document is written. */
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Save_CameraShots
	bool_t Validate_CameraShotDraft(string& outError) const;
	/* Parses one camera document without touching the loaded state, so a bad
	   Reload keeps the draft, the selection and the reason on screen. */
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Load_CameraShots
	// staged의 값을 출력 참조 outShots로 옮긴다.
	static bool_t Parse_CameraShotDocument(
		const string& text,
		const string& areaId,
		vector<EDITOR_CAMERA_SHOT>& outShots,
		vector<EDITOR_CUTSCENE>& outCutscenes,
		string& outError);
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraPanel
	void Render_IntegratedCutsceneView();
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraShotSection
	void Render_CameraTrackTimeline(EDITOR_CAMERA_SHOT& shot);
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraPanel
	void Render_CameraShotSection();
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Load_CameraShots
	void End_CameraShotPreview();
	/* Preview-only Valtan Arena outer-wall overlay. It addresses the exact
	   destruction-owned Deploy ring and remains independent from Server state,
	   cutscene sampling, floor, water and all ordinary map placements. */
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::SetOpen
	bool_t Set_CameraPreviewSurroundingsCleared(bool_t cleared);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update
	bool_t Refresh_CameraPreviewSurroundings();
	/* Picks rendered surface height, including cells with no baked floor.
	   Failed picks explain their cause through m_NavigationStatus. */
	// 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Try_PaintNavigation
	bool_t Try_PickNavigationCell(int32_t& outCellX, int32_t& outCellZ, f32_t& outWorldY);
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Try_PaintNavigation();
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Try_PlaceNavigationBounds();
	/* Bake is split so pressing it is not already the irreversible act.
	   Preview builds the grid in memory and reports what it found; only
	   Bake_Navigation writes navsource and drops the incompatible paint. */
	// 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Render_NavigationBakeControls
	bool_t Preview_NavigationBake();
	// 대표 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Bake_Navigation
	void Discard_NavigationBakePreview();
	// 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Render_NavigationBakeControls
	bool_t Bake_Navigation();
	// 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Preview_NavigationBake
	bool_t Collect_NavigationBakePlacements(vector<NAVGRID_BAKE_PLACEMENT>& outPlacements, string& outStatus) const;
	// 호출 위치 · MapTool_NavigationPanels.cpp의 CMapTool::Render_NavigationOverlay
	bool_t Is_CellInsideNavigationBounds(f32_t worldX, f32_t worldZ) const;
	// 대표 호출 위치 · MapTool_NavigationBake.cpp의 CMapTool::Preview_NavigationBake
	static bool_t Is_ValidNavigationBakeDesc(const NAVGRID_BAKE_DESC& desc);

	/* Map Asset Document and Runtime */
	bool_t Ensure_AuthoringPrototypes();
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	bool_t Ensure_AuthoringPrototypes(const CMapAssetCatalog& catalog);
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Update_EditorAreaPreload
	bool_t Admit_AuthoringPrototype(const MAP_ASSET_ENTRY& asset);
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Stage_DeployProps
	bool_t Ensure_DeployAuthoringPrototypes(const CDeployPropCatalog& catalog);
	/* The arena attach is decided after this runs, so it is passed in. */
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	bool_t Ensure_DestructionDebrisAuthoringPrototypes(bool_t runtimeAttach);
	// 호출 위치 · MapTool_Area.cpp의 CMapTool::Handle_LevelTransition
	bool_t Load_EditorAreaRegistry();

public:
	/* MainApp hands over the same session pointer the Sequencer shell uses.
	   One owner, one draft: this tool never copies the document. */
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	// session 값을 m_pSequenceCompositionSession에 보관한다.
	void Set_SequenceCompositionSession(ICompositionWorkbenchSession* session)
	{
		m_pSequenceCompositionSession = session;
	}
	/* Valtan edits its own split source, so the integrated view hosts the
	   Valtan workbench in that Area instead of the KoukuSaydon Sequence
	   session, which only reads the KoukuSaydon composition. */
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	// session 값을 m_pValtanCompositionSession에 보관한다.
	void Set_ValtanCompositionSession(ICompositionWorkbenchSession* session)
	{
		m_pValtanCompositionSession = session;
	}
	/* The Object session owns Motion authoring. The integrated view shows its
	   detail beneath the timeline so a Motion edit stays on one screen. */
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	// session 값을 m_pObjectCompositionSession에 보관한다.
	void Set_ObjectCompositionSession(ICompositionWorkbenchSession* session)
	{
		m_pObjectCompositionSession = session;
	}
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	// m_bHostingObjectSession이면 m_pObjectCompositionSession 값을 선택하고 그 밖에는 nullptr 값을 돌려준다.
	ICompositionWorkbenchSession* Get_HostedObjectSession() const
	{
		return m_bHostingObjectSession ? m_pObjectCompositionSession : nullptr;
	}
	/* Stable across the frame order, unlike the per-frame host flag: the
	   preview route runs before this tool renders. */
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	// 현재 m_bIntegratedCutsceneView 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_IntegratedCutsceneViewOpen() const
	{
		return m_bIntegratedCutsceneView;
	}
	/* The concrete owners live in MainApp, so this tool only raises the ask and
	   displays what MainApp reports back. */
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	// sequenceDirty 값을 m_bIntegratedSequenceDirty에 기록한다.
	void Set_IntegratedSaveState(bool_t sequenceDirty, bool_t objectDirty, string status)
	{
		m_bIntegratedSequenceDirty = sequenceDirty;
		m_bIntegratedObjectDirty = objectDirty;
		if (!status.empty())
		{
			m_IntegratedSaveStatus = std::move(status);
		}
	}
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	// m_bIntegratedSaveRequested, false를 std의 exchange에 전달해 얻은 결과를 반환한다.
	bool_t Consume_IntegratedSaveRequest()
	{
		return std::exchange(m_bIntegratedSaveRequested, false);
	}
	/* True while this tool owns the session frame for the current frame, so
	   the Sequencer shell skips its own Begin/End for that session. */
	// 현재 m_bHostingCompositionSession 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_HostingCompositionSession() const
	{
		return m_bHostingCompositionSession;
	}
	/* Which session the integrated view actually opened this frame. The shell
	   suppresses that exact session, so an Area switch cannot leave the other
	   one drawn twice. */
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	// m_bHostingCompositionSession이면 m_pHostedCompositionSession 값을 선택하고 그 밖에는 nullptr 값을 돌려준다.
	ICompositionWorkbenchSession* Get_HostedCompositionSession() const
	{
		return m_bHostingCompositionSession ? m_pHostedCompositionSession : nullptr;
	}
	/* Explicitly borrows the loaded Movie background. Empty/primary Area restores
	   the ordinary map target; a dirty target is never replaced. */
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_WorkspaceBar
	bool_t Open_ClassMovieBackground(const string& areaId, string& status);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector
	string Debug_GetActiveAreaId() const;
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Debug_OpenWorldObjectDetails
	// Has_UnsavedAuthoring(), Is_CameraShotDraftDirty(), m_PlacementPublishRunner.Is_Running()가 참인 조건이 하나라도 맞으면 true다.
	bool Debug_HasPendingAuthoring() const
	{
		return Has_UnsavedAuthoring() || Is_CameraShotDraftDirty() || m_PlacementPublishRunner.Is_Running();
	}
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Focus_WorldLevelPosition
	// m_pAssetTestCamera.lock에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CCamera_Free> Debug_GetCamera() const
	{
		return m_pAssetTestCamera.lock();
	}
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldLevelTool
	int Debug_WorldLevelSelection(const string& areaId, uint64_t placementId, bool_t deploy, string& status);
	// -1 rejected, 0 Area preparation in progress, 1 completed. No authoring writes.
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldLevelTool (sequenceId에 request.sequenceInstanceId 전달)
	int Debug_SequenceViewer(
		const string& areaId,
		const string& sequenceId,
		const string& triggerId,
		bool_t play,
		bool_t stop,
		const float3_t* focus,
		string& status);

private:
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Debug_SequenceViewer (반환값을 ready에 저장)
	int Debug_PrepareEditorArea(const string& areaId, string& status);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_WorkspaceBar
	bool_t Begin_EditorAreaSwitch(size_t descriptorIndex);
	// 호출 위치 · MapTool.cpp의 CMapTool::Update
	void Update_EditorAreaPreload();
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Begin_EditorAreaSwitch
	void Report_EditorAreaPreloadProgress();
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Handle_LevelTransition
	bool_t Switch_EditorArea(size_t descriptorIndex, const string* classMovieBackgroundArea = nullptr);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Toolbar
	bool_t Save_AllAuthoring();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Toolbar
	bool_t Save_AndPublishPlacements();
	// 호출 위치 · MapTool.cpp의 CMapTool::Update
	void Poll_PlacementPublish();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_WorkspaceBar
	bool_t Saved_BackgroundDiffersFromRuntime() const;
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_Placements
	bool_t Save_PlacementsAndWorldSequences();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Toolbar
	bool_t Has_UnsavedAuthoring() const;
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update (반환값을 motionArea에 저장)
	const EDITOR_AREA_DESCRIPTOR* Get_ActiveEditorArea() const;
#ifdef _DEBUG
	// Inspector가 예약한 한 번의 클릭을 기존 map triangle 피킹으로 stable 선택에 반영한다.
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Try_PickExistingModel();
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector
	void Render_ModelLowPolyPanel(const PLACED_ENTRY& entry);
#endif
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Try_PlaceSelected
	bool_t Try_PickPlacementPosition(float3_t& outPosition) const;
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Try_PlaceSelected();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector
	// CMapAssetManager::Create_Placement에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Create_Placement(const MAP_PLACEMENT_RECORD& record, PLACED_ENTRY& outEntry);
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Load_Placements
	// CMapAssetManager::Stage_PlacementRuntime에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Stage_PlacementRuntime(
		const vector<MAP_PLACEMENT_RECORD>& records,
		vector<PLACED_ENTRY>& outPlacements,
		vector<STATIC_BATCH_ENTRY>& outBatches);
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Load_Placements
	void Remove_PlacementRuntime(vector<PLACED_ENTRY>& placements, vector<STATIC_BATCH_ENTRY>& batches);
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Load_Placements (visible에 previous->second 전달)
	// CMapAssetManager::Set_RuntimeVisible에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Set_RuntimeVisible(PLACED_ENTRY& entry, bool_t visible);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector
	bool_t Remove_Placement(uint64_t placementId);
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_Toolbar
	void Remove_AllPlacements();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Save_AllAuthoring
	bool_t Save_Placements(
		bool_t linkedTransactionAlreadyLocked = false, vector<MAP_PLACEMENT_RECORD>* outSavedRecords = nullptr);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Toolbar
	bool_t Load_Placements();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Toolbar
	bool_t Load_DeployProps();
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Load_DeployProps
	bool_t Stage_DeployProps(const EDITOR_AREA_DESCRIPTOR& descriptor, CDeployPropRuntime& outRuntime);
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Try_PlaceSelectedDeploy
	bool_t Commit_DeployCatalog(CDeployPropCatalog catalog, const string& successStatus);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Save_AllAuthoring
	bool_t Save_DeployPlacements();
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Try_PlaceSelectedDeploy();
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Render_AnimatedPropsAuthoring
	bool_t Apply_AnimatedPropTransform();
	// 호출 위치 · MapTool_Cutscenes.cpp의 CMapTool::Render_AnimatedPropsAuthoring
	bool_t Remove_SelectedAnimatedProp();
	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Try_PlaceSelectedDeploy (반환값을 placementId에 저장)
	uint64_t Allocate_AnimatedPropPlacementId() const;
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Try_PlaceSelectedDeploy (반환값을 asset에 저장)
	const DEPLOY_PROP_ASSET_ENTRY* Get_SelectedDeployAsset() const;
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Apply_AnimatedPropTransform (반환값을 selected에 저장)
	const DEPLOY_RUNTIME_ENTRY* Get_SelectedAnimatedProp() const;
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Load_DeployProps
	void Sync_AnimatedPropTransformDraft();
	void Remove_DeployProps();
	void Set_DeployPhase(DEPLOY_PROP_STATE state);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Toolbar (phase에 ENVIRONMENT_PHASE::BASELINE 전달)
	void Set_EnvironmentPhase(ENVIRONMENT_PHASE phase);
	// 호출 위치 · MapTool_Placements.cpp의 CMapTool::Try_PlaceSelected (반환값을 placementId에 저장)
	uint64_t Allocate_EditorPlacementId();
	// CMapAssetManager::Make_LayerTag에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	wstring Make_LayerTag(const string& sourceLevel) const;
	// 호출 위치 · MapTool.cpp의 CMapTool::Render_Palette 내부 람다
	void Select_Asset(const MAP_ASSET_ENTRY& asset);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Toolbar
	void Arm_SelectedAsset();

	/* World Gameplay Authoring */
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
	bool_t Load_WorldGameplay();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Save_AllAuthoring
	bool_t Save_WorldGameplay();
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Try_PlaceWorldGameplay();
	// 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Try_PlaceWorldGameplay
	string Allocate_WorldNpcPlacementId(const string& archetypeId) const;
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Try_PickWorldTriggerTarget();
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Try_PickWorldNpcWaypoint();
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Try_PickWorldNpcBatchCenter();
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
	bool_t Place_WorldNpcBatch();
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
	bool_t Commit_WorldNpcBatch();
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
	void Sync_WorldNpcBehaviorDraft(const WORLD_GAMEPLAY_PLACEMENT& placement);
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Save_WorldGameplay
	bool_t Apply_WorldNpcBehaviorDraft();
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Try_PlaceWorldGameplay
	bool_t Validate_WorldNpcBehaviorNavigation(
		const WORLD_GAMEPLAY_PLACEMENT& placement,
		const CNavGridPaintDocument& navigation,
		const CNavRuntimeBlockerDocument& blockers,
		string& outStatus) const;
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Try_PlaceSpawnAnchor();
	// 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_SpawnGroupsPanel
	bool_t Load_SpawnGroups();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Save_AllAuthoring
	bool_t Save_SpawnGroups();
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Load_SpawnGroups
	// 출력 outEntries의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	bool_t Stage_SpawnAnchorBoxes(const CSpawnGroupDocument& document, vector<TRIGGER_BOX_ENTRY>& outEntries);
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	// 출력 outEntries의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	bool_t Stage_WorldTriggerBoxes(const CWorldGameplayDocument& document, vector<TRIGGER_BOX_ENTRY>& outEntries);
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Load_SpawnGroups
	void Remove_WorldTriggerBoxes(vector<TRIGGER_BOX_ENTRY>& entries);
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	bool_t Stage_WorldNpcPreviews(
		const CWorldGameplayDocument& document,
		vector<NPC_PREVIEW_ENTRY>& outEntries,
		const CNavGridPaintDocument* pNavigation = nullptr,
		const CNavRuntimeBlockerDocument* pBlockers = nullptr);
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	void Remove_WorldNpcPreviews(vector<NPC_PREVIEW_ENTRY>& entries);
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	void Update_WorldTriggerBoxPresentation(bool_t isVisible);
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Load_WorldGameplay (반환값을 path에 저장)
	std::filesystem::path Get_WorldGameplayPath() const;
	// 대표 호출 위치 · MapTool_WorldGameplay.cpp의 CMapTool::Load_SpawnGroups (반환값을 path에 저장)
	std::filesystem::path Get_SpawnGroupsPath() const;

	/* Reusable World Sequence Authoring */
	// 대표 호출 위치 · MapTool_Placements.cpp의 CMapTool::Save_Placements (반환값을 sequencePath에 저장)
	std::filesystem::path Get_WorldSequencePath() const;

	/* World Destruction Authoring */
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionEncounterSource
	bool_t Load_EncounterReference();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimpleEditor
	bool_t Reload_DestructionAuthoring();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionGroupEditor
	bool_t Load_WorldDestruction();
	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimpleEditor
	// Save_DestructionAuthoringPair에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Save_WorldDestruction();
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Save_AllAuthoring
	bool_t Save_DestructionAuthoringPair();
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Load_WorldDestruction (반환값을 path에 저장)
	std::filesystem::path Get_WorldDestructionPath() const;
	// 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Try_PickDeployProp(uint64_t& outRuntimePlacementId, string& outFailure) const;
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Update_WorldInteraction
	bool_t Select_DestructionWall(uint64_t runtimePlacementId, const char_t* source);
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Select_DestructionWall
	void Sync_DestructionDraftFromSelection();
	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimpleInspector
	void Load_DestructionDraftFromBinding(const DESTRUCTION_BINDING& binding);
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Load_DestructionDraftFromBinding (반환값을 stage에 저장)
	const ENCOUNTER_STAGE_REFERENCE* Find_SelectedDestructionStage() const;
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimpleInspector
	bool_t Apply_SimpleDestructionAuthoring();
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	bool_t Validate_DestructionExternalReferences(
		const CWorldDestructionDocument& destruction,
		const CDeployPropRuntime& deployRuntime,
		const CNavRuntimeBlockerDocument& blockers,
		const CWorldGameplayDocument& worldGameplay,
		const CEncounterPatternReference& encounter,
		string& outStatus) const;
	// 대표 호출 위치 · MapTool_Navigation.cpp의 CMapTool::Save_Navigation
	bool_t Validate_CurrentDestructionReferences(string& outStatus) const;
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimpleTimeline
	void Use_DestructionTimelineTime();
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationWindow
	bool_t Load_DestructionSimulation();
	// Save_DestructionAuthoringPair에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Save_DestructionSimulation();
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Load_DestructionSimulation (반환값을 path에 저장)
	std::filesystem::path Get_DestructionSimulationPath() const;
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationWindow
	bool_t Create_DefaultDestructionSimulationProfile();
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Select_DestructionWall
	bool_t Modify_DestructionGroupMember(uint64_t placementId, bool_t addMember);
	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationDetail
	bool_t Request_StageDestructionSimulation(
		const DESTRUCTION_SIMULATION_PROFILE& profile, bool_t preserveSampleTime, bool_t playAfterStage);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationDetail
	bool_t Stage_DestructionElementDraftPreview();
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	void Select_DestructionSimulationProfile(const string& profileId);
	// 대표 호출 위치 · MapTool_DestructionAuthoring.cpp의 CMapTool::Select_DestructionSimulationProfile
	void Select_DestructionSimulationElement(const string& elementId);
	// 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationOutliner
	void Select_DestructionSimulationFragment(const string& elementId, const string& fragmentId);
	// 대표 호출 위치 · MapTool_Area.cpp의 CMapTool::Switch_EditorArea
	void Reset_DestructionSimulationUI();
	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionSimulationDetail (반환값을 profile에 저장)
	const DESTRUCTION_SIMULATION_PROFILE* Get_SelectedDestructionSimulationProfile() const;
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::SetOpen
	bool_t Refresh_DestructionHighlight();
	// 대표 호출 위치 · MapTool_DestructionPanels.cpp의 CMapTool::Render_DestructionGroupEditor (state에 DEPLOY_PROP_STATE::INTACT 전달)
	void Apply_DestructionPreview(DEPLOY_PROP_STATE state);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::SetOpen
	void Restore_DestructionPreview();

	/* Queries */
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Inspector (반환값을 pEntry에 저장)
	PLACED_ENTRY* Find_Placement(uint64_t placementId);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Render_Toolbar
	// m_Catalog.Find에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	const MAP_ASSET_ENTRY* Get_SelectedAsset() const;

private:
	/* Shared Tool State */
	ComPtr<ID3D11Device> m_pDevice = {nullptr};
	ComPtr<ID3D11DeviceContext> m_pContext = {nullptr};
	bool_t m_bOpen = false;
	uint32_t m_iAuthoringLevelIndex = ETOUI(LEVEL::END);
	TOOL_MODE m_eToolMode = TOOL_MODE::MAP_ASSETS;
	vector<EDITOR_AREA_DESCRIPTOR> m_EditorAreas;
	size_t m_iActiveEditorArea = SIZE_MAX;
	size_t m_iPendingEditorArea = SIZE_MAX;
	bool_t m_isEditorAreaSwitchPending = false;
	bool_t m_isEditorExitPending = false;
	EDITOR_AREA_PRELOAD_STATE m_EditorAreaPreload;
	unordered_map<wstring, std::filesystem::path> m_PrototypeModelPaths;

	/* World Interaction State */
	bool_t m_bPreviousMouseDown = false;
#ifdef _DEBUG
	// 새 placement 생성과 별도의 일회 입력이다. 선택 결과만 저장하고 runtime 포인터는 보관하지 않는다.
	unique_ptr<CMapModelLowPolyPanel> m_ModelLowPolyPanel;
	bool m_bModelPickArmed = false;
	bool m_bModelPickSuppressMouse = false;
	uint32_t m_iModelPickLevel = UINT32_MAX;
	string m_ModelPickAreaId;
	uint64_t m_iModelPickedPlacementId = 0u;
	uint32_t m_iModelPickedMeshIndex = UINT32_MAX;
#endif

	/* Map Asset State */
	bool_t m_bDirty = false;
	CMapPublishRunner m_PlacementPublishRunner;
	string m_PlacementPublishStatus;
	std::filesystem::path m_PlacementPublishSource;
	string m_PlacementPublishSavedBytes;
	PLACEMENT_STATE m_ePlacementState = PLACEMENT_STATE::IDLE;

	CMapAssetCatalog m_Catalog;
	// The arena owns live objects. This full-source draft excludes sampled animation poses.
	bool_t m_bRuntimeAuthoring = false;
	// Fixed until an explicit, clean target switch; never follows the active class.
	string m_ClassMovieBackgroundAreaId;
	vector<MAP_PLACEMENT_RECORD> m_RuntimePlacementDraft;
	unordered_map<uint64_t, size_t> m_RuntimePlacementIndex;
	CDeployPropRuntime m_DeployRuntime;
	bool_t m_bDeployDirty = false;
	bool_t m_bAnimatedPropPlacementArmed = false;
	string m_SelectedDeployAssetId;
	char m_AnimatedPropFilter[128]{};
	uint64_t m_iSelectedAnimatedPropPlacementId = 0;
	uint64_t m_iAnimatedPropDraftPlacementId = 0;
	float3_t m_AnimatedPropDraftPosition = {};
	float4_t m_AnimatedPropDraftRotation = float4_t(0.f, 0.f, 0.f, 1.f);
	f32_t m_fAnimatedPropDraftScale = 1.f;
	shared_ptr<CMapLightPresentationRuntime> m_pMapLightPresentation;
	bool_t m_bMapLightSubmissionFailureReported = false;
	unique_ptr<CMapAssetPreview> m_pAssetPreview;
	string m_SelectedAssetId;
	string m_Status = "Open Map Tool in the current level or Lobby > Test > Map Editor.";
	string m_CompletePlayStatus = "Complete Play uses the workspace's selected saved Server pattern.";
	char m_Filter[128]{};
	char m_PlacementFilter[128]{};
	unordered_set<string> m_FavoriteAssetIds;

	vector<PLACED_ENTRY> m_Placements;
	/* Idle EFActorMotion for the loaded area, bound to the entries above.
	   Rebound when the active area changes so a stale index never writes
	   onto a different placement. */
	vector<MAP_RUNTIME_SELF_MOTION_ENTRY> m_SelfMotions;
	unordered_map<string, shared_ptr<Engine::CModel>> m_SelfMotionModels;
	string m_strSelfMotionAreaId;
	f32_t m_fSelfMotionElapsedSeconds = 0.f;
	vector<STATIC_BATCH_ENTRY> m_StaticBatches;
	DEPLOY_PROP_STATE m_DeployPhase = DEPLOY_PROP_STATE::INTACT;
	ENVIRONMENT_PHASE m_EnvironmentPhase = ENVIRONMENT_PHASE::BASELINE;
	bool_t m_bShowBernLandscape = false;
	/* Preview-only. Never saved, so reopening the Area restores full visibility. */
	bool_t m_bCutsceneArenaHidden = false;
	/* Visibility each arena placement had before the preview hid it. Culling
	   boxes are invisible helpers, so a blanket restore would reveal them. */
	vector<pair<uint64_t, bool_t>> m_CutsceneArenaRestoreVisibility;
	/* Same playback path the product level uses, so the preview cannot drift
	   from what the cutscene will actually do. */
	CWorldSequencePlayer m_ArenaRisePlayer;
	bool_t m_bArenaRiseAreaLoaded = false;
	/* Which Area's World document the player currently holds. Kouku was the
	   only caller once, so the id was implicit; an Area cutscene has to know
	   when the loaded document belongs to a different map. */
	string m_strArenaRiseLoadedArea;
	/* The Mario instances resolved once when the loop starts, so the
	   document is not walked every frame. Empty means the loop is off. */
	vector<string> m_MarioLoopInstanceIds;
	bool_t m_bMarioSequenceLoopRunning = false;
	/* Negative means no cutscene is running. Stays at zero while the arena
	   instances play and counts up once they have settled, so the book can be
	   despawned after a short hold. */
	f32_t m_fCutsceneBookHoldMs = -1.f;
	/* True while the original cutscene owes the arena back. */
	bool_t m_bCutsceneOriginalRunning = false;
	/* True while the cutscene preview holds the editor camera. */
	bool_t m_bCutsceneCameraHeld = false;
	/* Authoring scrub: the cutscene holds on one frame so a key can be moved
	   and judged in place. Negative means the preview runs normally. */
	f32_t m_fCutsceneScrubMs = -1.f;
	int32_t m_iCutsceneSelectedKey = -1;
	/* Looping one key's own stretch. Negative start means no loop is armed. */
	f32_t m_fCutsceneLoopStartMs = -1.f;
	f32_t m_fCutsceneLoopEndMs = -1.f;
	/* The pose the preview held when the shot took over, frozen once so
	   advancing both ends of the blend cannot shorten it. */
	float3_t m_vCutsceneCameraFromEye = {};
	float3_t m_vCutsceneCameraFromLook = {};
	f32_t m_fCutsceneCameraFromFov = 60.f;
	f32_t m_fCutsceneCameraBlendSeconds = 0.f;
	/* Stage intro preview. The flag keeps the camera track gate open for
	   as long as the bound sequence plays. */
	bool_t m_bMarioIntroRunning = false;
	string m_MarioIntroInstanceId;
	string m_MarioWalkStatus = "No stage intro has run in this session";
	string m_CardMiroMarchStatus = "No card maze march has run in this session";
	/* The arena Level registers the world object prototype; the editor
	   Level does not, so the first march here registers it. */
	bool_t m_bWorldObjectPrototypeReady = false;
	/* Why the prototype is ready or not: registered here, already present on
	   the Level, owned by the Kouku Level, or a real creation failure. */
	string m_strWorldObjectPrototypeStatus;
	uint64_t m_iSelectedPlacementId = {};
	// Inspector 전용 UI 상태. Area/placement 또는 외부 quaternion 변경에만 재분해하며 파일에는 저장하지 않는다.
	string m_InspectorRotationAreaId;
	uint64_t m_iInspectorRotationPlacementId = 0u;
	float3_t m_vInspectorRotationDegrees = {};
	float4_t m_vInspectorRotationQuaternion = float4_t(0.f, 0.f, 0.f, 1.f);
	uint64_t m_iNextPlacementId = 1;

	/* World Gameplay State */
	CWorldGameplayDocument m_WorldGameplayDocument;
	vector<TRIGGER_BOX_ENTRY> m_WorldTriggerBoxes;
	vector<NPC_PREVIEW_ENTRY> m_WorldNpcPreviews;
	int32_t m_iWorldNpcArchetypeIndex = 0;
	CSpawnGroupDocument m_SpawnGroupDocument;
	vector<TRIGGER_BOX_ENTRY> m_SpawnAnchorBoxes;
	bool_t m_bWorldGameplayDirty = false;
	bool_t m_bSpawnGroupsDirty = false;
	bool_t m_bWorldGameplayPlacementArmed = false;
	bool_t m_bWorldTriggerTargetPickArmed = false;
	bool_t m_bWorldNpcWaypointPickArmed = false;
	bool_t m_bWorldNpcBatchCenterPickArmed = false;
	bool_t m_bSpawnAnchorPlacementArmed = false;
	WORLD_PLACEMENT_KIND m_eWorldPlacementKind = WORLD_PLACEMENT_KIND::PLAYER_SPAWN;
	string m_SelectedWorldPlacementId;
	string m_WorldGameplayStatus = "Open Map Tool from F1 Developer Tools";
	char m_WorldPlacementId[128] = "player.spawn.editor";
	char m_WorldArchetypeId[128] = "";
	char m_WorldEncounterId[128] = "";
	char m_SpawnAnchorId[128] = "anchor.valtan.editor";
	char m_SpawnGroupId[128] = "spawn.valtan.stage01";
	char m_SpawnWaveId[128] = "wave.01";
	string m_SelectedSpawnAnchorId;
	string m_SelectedSpawnGroupId;
	string m_SelectedSpawnWaveId;
	uint32_t m_iSpawnArchetypeOption = 0;
	uint32_t m_iSpawnEntryCount = 1;
	uint32_t m_iSpawnInitialDelayMs = 0;
	uint32_t m_iSpawnIntervalMs = 250;
	uint32_t m_iSpawnWaveStartDelayMs = 0;
	uint32_t m_iSpawnGroupMaxAlive = 8;
	float3_t m_WorldPlacementPositionDelta = {};
	float3_t m_WorldTriggerHalfExtents = float3_t(2.f, 1.f, 2.f);
	bool_t m_bWorldTriggerOnce = true;
	string m_WorldNpcBehaviorDraftPlacementId;
	optional<WORLD_NPC_BEHAVIOR> m_WorldNpcBehaviorDraft;
	bool_t m_bWorldNpcBehaviorDraftDirty = false;
	bool_t m_bWorldNpcContinuousPlacement = false;
	bool_t m_bWorldNpcBrushRandomYaw = true;
	optional<WORLD_GAMEPLAY_PLACEMENT> m_WorldNpcBrushPreset;
	f32_t m_fWorldNpcQuickWanderRadius = 5.f;
	f32_t m_fWorldNpcQuickMoveSpeed = 1.2f;
	float3_t m_WorldNpcBatchCenter = {};
	bool_t m_bWorldNpcBatchCenterValid = false;
	f32_t m_fWorldNpcBatchRadius = 10.f;
	f32_t m_fWorldNpcBatchMinimumSpacing = 1.5f;
	uint32_t m_iWorldNpcBatchCount = 8;
	uint32_t m_iWorldNpcBatchSeed = 1;
	bool_t m_bWorldNpcBatchRandomYaw = true;
	bool_t m_bWorldNpcBatchCopySelectedBehavior = false;
	char m_WorldNpcBatchIdPrefix[128] = "npc.batch";
	unordered_set<string> m_WorldNpcBatchArchetypePool;
	vector<WORLD_GAMEPLAY_PLACEMENT> m_WorldNpcBatchDraft;
	uint32_t m_iWorldNpcBatchDraftBaseRevision = 0;
	unique_ptr<CWorldSequenceToolPanel> m_pWorldSequenceToolPanel;

	/* World Destruction State */
	CEncounterPatternReference m_EncounterReference;
	string m_EncounterReferenceStatus = "Press Reload Encounter Reference";
	string m_SelectedDestructionPatternId;
	uint64_t m_iSelectedDeployPlacementId = 0;
	bool_t m_bDestructionOnlyWithOffAction = false;
	char m_DestructionDeployFilter[128]{};
	CWorldDestructionDocument m_DestructionDocument;
	std::filesystem::path m_WorldEventsPath;
	string m_DestructionStatus = "Select Valtan to author world destruction";
	string m_SelectedDestructionGroupId;
	string m_SelectedDestructionBindingId;
	/* Which encounter stage the next binding will attach to. Set from the
	   timeline; not a binding identity. */
	string m_SelectedDestructionStageId;
	vector<TRIGGER_BOX_ENTRY> m_DestructionHighlightBoxes;
	vector<pair<uint64_t, DEPLOY_PROP_STATE>> m_DestructionPreviewPreviousStates;
	bool_t m_bDestructionPickArmed = false;
	bool_t m_bDestructionAddMemberArmed = false;
	bool_t m_bDestructionAdvancedMode = false;
	bool_t m_bDestructionOnlyUnassigned = false;
	bool_t m_bDestructionBindingEnabled = false;
	bool_t m_bDestructionNewSettingArmed = false;
	bool_t m_bDestructionTimelinePlaying = false;
	bool_t m_bDestructionTimelineLoop = true;
	f32_t m_fDestructionTimelineMs = 0.f;
	char m_DestructionGroupId[129] = "destroyable.group.valtan.wall.01";
	char m_DestructionMutationId[129] = "mutation.valtan.wall.01.break";
	char m_DestructionBindingId[129] = "binding.valtan.wall.01.break";
	char m_DestructionReceiverId[129] = "collision.valtan.wall.01";
	char m_DestructionRegionId[129]{};
	int32_t m_iDestructionTriggerKind = 1;
	int32_t m_iDestructionBreakingMs = 1900;
	int32_t m_iDestructionOffsetMs = 0;

	/* Destruction Physics Test State */
	unique_ptr<CDestructionSimulationController> m_pDestructionSimulationController;
	CDestructionSimulationDocument m_DestructionSimulationDocument;
	string m_SelectedDestructionSimulationProfileId;
	string m_SelectedDestructionSimulationElementId;
	string m_SelectedDestructionSimulationFragmentId;
	optional<DESTRUCTION_SIMULATION_ELEMENT> m_DestructionSimulationElementDraft;
	string m_DestructionSimulationStatus = "Select a destruction group and stage a simulation";
	char m_DestructionSimulationFilter[128]{};
	char m_DestructionSimulationReceiverId[128]{};
	bool_t m_bDestructionSimulationElementDraftDirty = false;
	bool_t m_bDestructionDebrisPrototypesReady = false;
	string m_DestructionDebrisPrototypeStatus = "PROJECT_AUTHORED debris models are not admitted";
	bool_t m_bDestructionSimulationLoop = true;
	bool_t m_bDestructionSimulationClearRequested = false;

	/* Navigation State */
	bool_t m_bNavigationStrokeActive = false;
	NAVIGATION_MODE m_eNavigationMode = NAVIGATION_MODE::BAKE;
	NAV_BOUNDS_STATE m_eNavigationBoundsState = NAV_BOUNDS_STATE::IDLE;
	NAVGRID_BAKE_DESC m_NavigationBakeDesc;
	string m_NavigationBakeStatus = "Create Nav Bounds";
	bool_t m_bNavigationBakeResetConfirmed = false;
	bool_t m_bNavigationBakeResetPending = false;
	/* The staged bake between Preview and Apply. Nothing here has touched
	   disk yet, so discarding it leaves the current navigation untouched. */
	bool_t m_bNavigationBakePreviewReady = false;
	bool_t m_bNavigationBakePreviewLayoutChanged = false;
	uint32_t m_iNavigationBakePreviewWalkable = {};
	NAVGRID_BAKE_RESULT m_NavigationBakePreview;

	NAVIGATION_EDIT_ACTION m_eNavigationEditAction = NAVIGATION_EDIT_ACTION::APPLY;
	uint32_t m_iBrushRadius = {};
	bool_t m_bNavigationUsePickedHeight = false;
	/* Cells without a baked surface carry no height, so the overlay has to
	   draw them on the Nav Bounds floor. On a large bake they outnumber the
	   real surface cells and hide it, so they stay off unless asked for. */
	bool_t m_bShowUnresolvedCells = false;

	/* Empty means the Area's base grid. Otherwise the region whose grid id is
	   "<AreaId>.<regionId>"; every navigation path in this tool then points at
	   that grid instead. */
	string m_NavigationRegionId;
	/* The Area manifest as loaded, so the combo does not read the file every
	   frame. Rewritten by Commit_NavigationRegionManifest. */
	vector<MAP_NAVIGATION_REGION> m_NavigationRegions;
	char m_NewNavigationRegionId[33] = "stage1";
	f32_t m_NewNavigationRegionStepHeight = 1.f;

	CNavGridPaintDocument m_NavigationDocument;
	CNavRuntimeBlockerDocument m_RuntimeBlockerDocument;
	std::filesystem::path m_NavigationSourcePath;
	std::filesystem::path m_NavigationPaintPath;
	std::filesystem::path m_NavigationRuntimePath;
	std::filesystem::path m_RuntimeBlockerPath;
	string m_NavigationStatus = "Open ASSET_TEST with F2";
	size_t m_iSelectedRuntimeRegion = {};
	char m_RuntimeBlockerId[128] = "VALTAN_OUTER_RING_COLLAPSE";
	char m_RuntimeConditionId[128] = "VALTAN_ARENA_DESTROYED";
	bool_t m_RuntimeActivateWhenConditionTrue = true;
	unordered_map<string, bool_t> m_NavigationConditions;
	unique_ptr<NAVIGATION_RENDER_RESOURCES> m_pNavigationRenderResources;

	/* Camera State */
	weak_ptr<CCamera_Free> m_pAssetTestCamera;
	vector<EDITOR_CAMERA_SHOT> m_CameraShots;
	string m_strCameraShotBaselineText;
	/* Writer text of the state last loaded or saved. A draft is dirty only
	   when the editor changed it, not when the source used other number text. */
	string m_strCameraShotLoadedDocumentText;
	/* Area whose camera document is loaded. A failed Reload of the same Area
	   keeps the draft; a switch to another Area never keeps a stale one. */
	string m_strCameraShotAreaId;
	bool_t m_bCameraShotReloadConfirmPending = false;
	size_t m_iSelectedCameraShot = 0u;
	string m_CameraShotStatus = "No camera shot document for this Area";
	bool_t m_bCameraShotPreviewActive = false;
	/* Never saved. Closing Map Tool always clears this overlay. */
	bool_t m_bCameraPreviewSurroundingsCleared = false;
	vector<uint64_t> m_CameraPreviewSuppressedDeployPlacementIds;
	/* Area cutscenes. Loaded from the same camera document, so a file without
	   them keeps the previous single-shot editing untouched. */
	vector<EDITOR_CUTSCENE> m_Cutscenes;
	size_t m_iSelectedCutscene = 0u;
	/* Session state. Only one cutscene previews at a time; its Area is kept so
	   switching Area tears the preview down instead of driving the wrong map. */
	EDITOR_CUTSCENE_STATE m_eCutsceneState = EDITOR_CUTSCENE_STATE::STOPPED;
	string m_strCutsceneSessionId;
	string m_strCutsceneSessionArea;
	f32_t m_fCutsceneSessionMs = 0.f;
	bool_t m_bCutsceneSoundNaturallyFinished = false;
	bool_t m_bCutsceneSoundSeekRequested = false;
	/* The cut that owned the camera last frame, so a cut change can restart
	   the blend and a gap can hand the camera back exactly once. */
	string m_strCutsceneActiveCutId;
	bool_t m_bCutsceneWorldPrepared = false;
	string m_CutsceneStatus;
	/* Instances this session started. Kept apart from the prepared flag so a
	   Stop after a partial failure still releases every survivor. */
	vector<string> m_CutsceneSessionInstanceIds;
	/* Where the session actors came from: the World draft or the published
	   runtime document, shown so a preview is never mistaken for the other. */
	string m_CutsceneWorldSource;
	bool_t m_bCutsceneWorldFailed = false;
	bool_t m_bCutsceneWorldPreviewStale = false;
	size_t m_iSelectedCutsceneActor = 0u;
	string m_CutsceneSaveStatus;
	/* Taken when an actor field becomes active and restored if the finished
	   edit fails document validation, so a bad value never stays in the draft. */
	optional<WORLD_SEQUENCE_INSTANCE> m_CutsceneEditInstanceSnapshot;
	optional<WORLD_SEQUENCE_TEMPLATE> m_CutsceneEditTemplateSnapshot;
	int32_t m_iCutsceneSelectedActorKey = 0;
	string m_CutsceneActorEditStatus;
	string m_CutsceneSubtitleSequenceId;
	optional<WORLD_SEQUENCE_SUBTITLE_TRACK> m_CutsceneSubtitleDraft;
	string m_CutsceneSoundSequenceId;
	optional<WORLD_SEQUENCE_SOUND_TRACK> m_CutsceneSoundDraft;
	string m_CutsceneEffectSequenceId;
	optional<WORLD_SEQUENCE_EFFECT_TRACK> m_CutsceneEffectDraft;
	/* Integrated cutscene view. The session and its documents stay with their
	   existing owners; only the view state lives here. */
	ICompositionWorkbenchSession* m_pSequenceCompositionSession = nullptr;
	ICompositionWorkbenchSession* m_pValtanCompositionSession = nullptr;
	/* Set for the frame the integrated view opens a session frame. */
	ICompositionWorkbenchSession* m_pHostedCompositionSession = nullptr;
	ICompositionWorkbenchSession* m_pObjectCompositionSession = nullptr;
	bool_t m_bHostingObjectSession = false;
	bool_t m_bIntegratedSequenceDirty = false;
	bool_t m_bIntegratedObjectDirty = false;
	bool_t m_bIntegratedSaveRequested = false;
	string m_IntegratedSaveStatus;
	bool_t m_bIntegratedCutsceneView = false;
	bool_t m_bHostingCompositionSession = false;
	/* Camera track timeline view state. Display only: zoom and drag never
	   change an authored value on their own. */
	f32_t m_fCameraTrackZoomPxPerSecond = 120.f;
	/* Captured once per gesture so an accumulated drag delta is applied to
	   the value the key had when the drag started, never to itself. */
	int32_t m_iCameraTrackDragKey = -1;
	int32_t m_iCameraTrackDragOriginMs = 0;
	/* Sorted key indices. A group drag captures every origin once so the
	   accumulated delta is applied to the values the gesture started from. */
	vector<int32_t> m_CameraTrackSelection;
	vector<int32_t> m_CameraTrackDragOriginsMs;
	bool_t m_bCameraTrackMarqueeActive = false;
	float2_t m_CameraTrackMarqueeStart = {};
	string m_CameraStatus = "Open ASSET_TEST with F2";
	/* One camera jump target per authored source sublevel of the active
	Area, rebuilt from the committed placements. An Area whose placements
	carry no sublevel simply produces none, which is what keeps the number
	shortcuts inert outside the Areas that need them. */
	// MapTool_Area.cpp의 CMapTool::Rebuild_EditorSublevelJumps에서 center·label 필드에 값을 기록한다.
	// MapTool_Area.cpp의 CMapTool::Jump_ToEditorSublevel에서 label 값을 읽는다.
	struct EDITOR_SUBLEVEL_JUMP final
	{
		string label;
		float3_t center = {};
		f32_t radius = 0.f;
		size_t placementCount = 0u;
	};
	vector<EDITOR_SUBLEVEL_JUMP> m_EditorSublevelJumps;

public:
	CMapTool();
	~CMapTool();
	// 호출 위치 · ToolWorkspace.cpp의 CToolWorkspace::Open_Map
	HRESULT Initialize(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
};

NS_END
