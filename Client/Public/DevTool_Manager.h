#pragma once

#include "Shared_Macros.h"
#include "Client_Defines.h"
#include "ClientFrameHost.h"
#include "Engine_Defines.h"
#include "Network/PacketType.h"
#include "DeveloperToolCommands.h"
#include "DeveloperPanelState.h"
#include "ToolWorkspace.h"
#include "DeveloperEditorPanels.h"
#include "ActionWorkbenchSessions.h"
#include "KoukuCompletePlayPanel.h"
#include "ValtanCompletePlayPanel.h"
#include "KoukuArenaDebugPanel.h"
#include "AuthoringPreviewSession.h"
#include "SequencePlaybackSession.h"
#include "SequenceViewerCommands.h"

NS_BEGIN(Engine)
class CImGuiLayer;
NS_END

NS_BEGIN(Client)
class CWorldObjectTool;
class CWorldLevelTool;
class CWorldSceneTool;
class CWorldSequenceDocument;
class CActionWorkbenchSessions;
class CSequenceViewerPanel;
class CProfilerTool;
class CVehicleDebugPanel;
class CRenderingProfileService;
class CRenderingBenchmark;
class CKoukuRaidPlaybackSession;
class CKoukuSaydonPresentationPlayer;
class CRenderingWorkbench;
class CMapTool;
class CCamera_Free;
class CPlayerController;
class CClientPresentationResources;
struct CLIENT_FRAME_STATE;
struct CLASS_MOVIE_INSPECTION_CALLBACKS;
struct WORLD_LEVEL_TOOL_REQUEST;
struct KOUKU_MAP_EFFECT_PLACEMENT_REQUEST;
struct EFFECT_TOOL_KOUKU_PATTERN_PREVIEW;
struct KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW;
struct WORLD_SEQUENCE_SUBTITLE_SAMPLE;
struct SEQUENCER_PREVIEW_ROUTE;
struct COMPOSITION_ANIMATION_RESOURCE;
struct KOUKU_PREVIEW_STATE;

struct BOSS_TIMELINE_SELECTION;
struct KOUKU_WORLD_ANIMATION_EDIT;
struct KOUKU_SAYDON_COMPOSITION_PATTERN;
struct ANIMATION_MODEL_TARGET_VIEW;
enum class ANIMATION_BONE_TARGET : uint8_t;
enum class COMPOSITION_WORKBENCH_TARGET : uint8_t;

// 한 앱에 연결된 저작 세션이다. 장치와 제품 장면은 차용하고, 도구 생성·프레임·Level 이탈의 순서는 이 세션에서 조정한다.
class CDevTool_Manager final : public IClientFrameHost,
							   public ILevelSceneTools,
							   public IWorkbenchPlaybackCommands,
							   public ISequencerAuthoringCommands,
#ifdef _DEBUG
							   public IWorldAuthoringCommands,
#endif
							   public ISequenceViewerCommands
{
public:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CDevTool_Manager& operator=(const CDevTool_Manager&) = delete;
	// 호출 위치 · MainApp.cpp의 CMainApp::Initialize
	HRESULT Ready_ImGuiRuntime();
	// 호출 위치 · MainApp.cpp의 CMainApp::Initialize
	HRESULT Ready_DebugTools();

	// 현재 디버그 도구 관리자를 ILevelSceneTools 인터페이스로 빌려주어 레벨이 장면 미리보기 기능을 사용하게 한다.
	// 가상 호출 경로 · ILevelFrameTools::ScenePreviewTools(ILevelFrameTools.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
	ILevelSceneTools& ScenePreviewTools() override
	{
		return *this;
	}

	// 재정의하는 가상 함수 · ILevelFrameTools::Update_AI
	void Update_AI() override;
	// 재정의하는 가상 함수 · ILevelFrameTools::Update_FrameShortcuts
	void Update_FrameShortcuts() override;
	// 재정의하는 가상 함수 · ILevelFrameTools::Update_FrameInput
	FRAME_INPUT_CAPTURE Update_FrameInput(float dt) override;
	// 재정의하는 가상 함수 · ILevelFrameTools::Update_RaidPreparation
	void Update_RaidPreparation() override;
	// 재정의하는 가상 함수 · ILevelSceneTools::Update_KoukuGatePlayback
	void Update_KoukuGatePlayback() override;
	// 재정의하는 가상 함수 · ILevelSceneTools::Reset_ArenaPlayback
	void Reset_ArenaPlayback() override;
	// 재정의하는 가상 함수 · ILevelSceneTools::Set_EffectAuthoringPlayer
	void Set_EffectAuthoringPlayer(CKoukuSaydonPresentationPlayer* player) override;
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::On_RaidPreviewStopped
	void Stop_ActiveCompositionPreview() override;
	// 재정의하는 가상 함수 · ILevelSceneTools::Update_RenderingPreview
	void Update_RenderingPreview() override;
	// 재정의하는 가상 함수 · IToolFrameOutput::Cancel_ImGuiFrame
	void Cancel_ImGuiFrame() override;
	// 재정의하는 가상 함수 · IToolFrameOutput::Present_ImGuiWindows
	void Present_ImGuiWindows() override;
	// 호출 위치 · MainApp.cpp의 CMainApp::Update
	void Update_PublishJobs();
	// 호출 위치 · MainApp.cpp의 CMainApp::Update
	void Update_AuthoringPreviews(f32_t dt);
	// 호출 위치 · MainApp.cpp의 CMainApp::Render
	void Render();
	// 재정의하는 가상 함수 · ILevelFrameTools::Prepare_LevelTransition
	void Prepare_LevelTransition() override;
	// 재정의하는 가상 함수 · ILevelFrameTools::Release_PreviousLevelBindings
	void Release_PreviousLevelBindings() override;
	// 재정의하는 가상 함수 · ILevelFrameTools::Sync_ActiveLevel
	void Sync_ActiveLevel() override;
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	void Deactivate_Authoring();
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	void Shutdown_ImGui();
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	void Release_AuthoringTools();

	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render
	// 현재 m_HubVisible 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool IsHubVisible() const
	{
		return m_HubVisible;
	}

	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_Map (tool에 DEBUG_TOOL::MAP 전달)
	bool IsWindowVisible(DEBUG_TOOL tool) const;

	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_Map
	// m_InputOwner에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	DEBUG_TOOL InputOwner() const
	{
		return m_InputOwner;
	}

	// 호출 위치 · RenderingWorkbench.cpp의 CRenderingWorkbench::UpdatePreview (반환값을 profilerVisible에 저장)
	bool Is_ProfilerMeasurementVisible(bool visibleInMenu) const;
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	void Release_ToolWindows();
#ifdef _DEBUG
	// 호출 위치 · ClientDeveloperTools.cpp의 CClientDeveloperTools::Collect_MapPreviewSubtitles
	void Collect_MapPreviewSubtitles(vector<WORLD_SEQUENCE_SUBTITLE_SAMPLE>& out) const override;
#endif

private:
	// 등록된 활성화 함수만 도구·편집 세션의 소유자에게 직접 준비를 요청한다.
	friend class CDeveloperToolActions;

	// 같은 tick에 상태가 확정된 route의 진단만 최종 preview에 전달한다.
	// SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute에서 owner·text 필드에 값을 기록한다.
	// SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview에서 text 값을 읽는다.
	struct SEQUENCER_PREVIEW_STATUS final
	{
		DEBUG_TOOL owner = DEBUG_TOOL::NONE;
		string text;
	};

	// 대표 호출 위치 · DevToolWindows.cpp의 CDevTool_Manager::IsWindowVisible (반환값을 window에 저장)
	static DEBUG_TOOL Get_WindowSlot(DEBUG_TOOL tool);
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameShortcuts
	void Update_HubShortcut(bool focused);

	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	// ImGui::Begin에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Begin_HubWindow();

	// 같은 창을 쓰는 도구는 공통 표시 슬롯을 쓴다. 유효한 경우 실제 창 ID를 반환해
	// 호출자가 해당 세션의 미리보기 중지와 차용 해제를 기존 순서로 처리하게 한다.
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Set_DebugToolVisible (반환값을 eCanonicalTool에 저장)
	DEBUG_TOOL SetWindowVisibility(DEBUG_TOOL tool, bool visible);

	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI (tool에 DEBUG_TOOL::GUIDE_AI 전달)
	// tool 값을 m_InputOwner에 보관한다.
	void SetInputOwner(DEBUG_TOOL tool)
	{
		m_InputOwner = tool;
	}

	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Focus_ToolWindow
	// m_PendingFocus에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
	DEBUG_TOOL PendingFocus() const
	{
		return m_PendingFocus;
	}

	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Focus_ToolWindow (tool에 DEBUG_TOOL::NONE 전달)
	// tool 값을 m_PendingFocus에 보관한다.
	void RequestFocus(DEBUG_TOOL tool)
	{
		m_PendingFocus = tool;
	}

	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	void Open_Profiler(ID3D11Device* device);
	// F7 창과 F1 도구 창을 모두 숨긴 동안에도 이전 저장 작업 완료를 수거한다.
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameShortcuts
	void Poll_ProfilerSave();
	// true이면 F7이 열린 창을 닫았다. 호출자가 공용 F1 목록에서도 표시를 해제한다.
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameShortcuts
	bool Update_ProfilerShortcut(ID3D11Device* device, bool focused, bool visibleInMenu);
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Profiler
	bool Is_ProfilerWindowVisible(bool visibleInMenu) const;

	// 표시 프레임에만 기존 렌더링 도구의 측정기를 차용한다. true이면 사용자가 창을 닫았다.
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Profiler
	bool Render_ProfilerWindow(
		CRenderingProfileService& profiles, const function<CRenderingBenchmark&()>& acquireBenchmark);
#ifdef _DEBUG
	CVehicleDebugPanel& VehiclePanel();
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Ready_DebugTools
	void Initialize_ProfilerDiagnostics();
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Render_ProfilerToggle();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_DebugInspectors
	void Render_ProfilerDiagnostics(const function<bool()>& openFromMenu);
#endif
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_ValtanBoss();
#ifdef _DEBUG
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_Map(f32_t fTimeDelta);
#endif
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_ValtanPreviewClaim();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_Animation(f32_t fTimeDelta);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_PublishJobs
	void Update_ValtanEffectGraphRefresh();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_SequencerPreview();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_Camera(f32_t fTimeDelta);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectAuthoringTools
	void Update_EffectV1(f32_t fTimeDelta, const shared_ptr<CCamera_Free>& effectCamera);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectAuthoringTools
	void Update_EffectV2(f32_t fTimeDelta, const shared_ptr<CCamera_Free>& effectCamera);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_EffectAuthoringTools(f32_t fTimeDelta, bool v1, bool v2);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_ValtanWorkbenchRequests();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_SequencerPreview
	void Update_CompositionResources(span<const SEQUENCER_PREVIEW_ROUTE> compositionRoutes);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_WorldObjectAuthoring(f32_t fTimeDelta);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	void Update_AnimationAndBundleRequests(const SEQUENCER_PREVIEW_ROUTE& route, string& previewRouteStatus);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	void Update_PatternPreviewRequest(const SEQUENCER_PREVIEW_ROUTE& route, string& previewRouteStatus);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	void Update_PresentationResourceRequest(const SEQUENCER_PREVIEW_ROUTE& route, string& previewRouteStatus);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	void Update_WorkbenchTransport(const SEQUENCER_PREVIEW_ROUTE& route);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_PublishJobs
	void Update_ServerPlayRequests(CKoukuSaydonActionWorkbench& workbench);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	void Update_SequencerTransport(const SEQUENCER_PREVIEW_ROUTE& route);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_SequencerPreview
	void Update_SequencerPreviewRoute(const SEQUENCER_PREVIEW_ROUTE& route, SEQUENCER_PREVIEW_STATUS& result);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_WorkbenchTransport
	void Notify_SequencePreviewStarted(DEBUG_TOOL owner);
	// 실패한 재생을 멈추고 명령을 보낸 세션과 브라우저에 같은 진단을 전달한다.
	bool Reject_SequencePreview(
		span<const SEQUENCER_PREVIEW_ROUTE> compositionRoutes,
		KOUKU_PREVIEW_STATE& finalPreview,
		string& completedPreviewId,
		const string& patternId,
		const string& error);
	void Sample_SequencerPreview(
		span<const SEQUENCER_PREVIEW_ROUTE> compositionRoutes, const SEQUENCER_PREVIEW_STATUS& routeStatus);
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview
	void Update_SequencerPreviewDisplay(
		span<const SEQUENCER_PREVIEW_ROUTE> compositionRoutes,
		const SEQUENCER_PREVIEW_STATUS& routeStatus,
		KOUKU_PREVIEW_STATE& finalPreview,
		const string& completedPreviewId);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	bool Sample_ValtanCinematic();

	// 각 도구의 Complete Play 선택을 공용 stable Pattern ID에 모은다. 도구별 편집 draft는 유지한다.
	// 재정의하는 가상 함수 · IWorkbenchPlaybackCommands::Debug_SelectCompletePlayPattern
	bool_t Debug_SelectCompletePlayPattern(const string& strPatternId) override;
	const string& Debug_GetSelectedCompletePlayPatternId() const override;
	// 선택한 패턴을 CValtanBossTool → CValtanPatternTestService의 Server 재생 경로로 요청한다.
	// 재정의하는 가상 함수 · IWorkbenchPlaybackCommands::Debug_CompletePlaySelected
	bool_t Debug_CompletePlaySelected(string& strOutStatus) override;
#ifdef _DEBUG
	// Map Tool 편집 전에 World Scene의 placement 편집 해제를 요청한다. 실패하면 그 도구의 draft를 보존한다.
	// 재정의하는 가상 함수 · IWorldAuthoringCommands::Debug_PrepareMapToolAuthoring
	bool Debug_PrepareMapToolAuthoring(string& status) override;
	// 같은 Area의 Object Details 편집 전에 Map Tool의 미저장 변경과 preview 복원을 확인한다. 거부 이유는 status로 전달한다.
	// 재정의하는 가상 함수 · IWorldAuthoringCommands::Debug_PrepareWorldPlacementEditing
	bool Debug_PrepareWorldPlacementEditing(const string& areaId, string& status) override;
	// 현재 live Area의 stable placement를 공용 상세 창에 넘긴다. 준비·선택 실패 시 이전 창 표시 상태 복원을 시도한다.
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	bool Debug_OpenWorldObjectDetails(const string& areaId, uint64_t placementId, bool deploy, string& status) override;
#endif
	// 통합 composition 도구의 요청을 Valtan Boss Tool의 Flow 편집 창에 연결한다.
	// 재정의하는 가상 함수 · IWorkbenchPlaybackCommands::Debug_OpenValtanPatternFlow
	bool_t Debug_OpenValtanPatternFlow(string& strOutStatus) override;

	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::CDevTool_Manager
	void On_RaidPreviewStopped();
	// 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::CDevTool_Manager
	void On_RaidProfileChanged();
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Open_KoukuBingoParent(string& status);
	// 열기는 표시·입력 포커스까지 바꾼다. 백그라운드 준비는 편집·게시 세션만 확보한다.
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1 (tool에 DEBUG_TOOL::EFFECT_V2 전달)
	// Activate_DebugTool에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	HRESULT Open_DebugTool(DEBUG_TOOL tool);
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1 (tool에 DEBUG_TOOL::SEQUENCER 전달)
	HRESULT Prepare_DebugTool(DEBUG_TOOL tool);
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Open_BossTimeline (tool에 DEBUG_TOOL::SEQUENCER 전달)
	HRESULT Activate_DebugTool(DEBUG_TOOL tool, bool showWindow);
	// 리소스 선택에 필요한 공용 모델 preview·Balance·발탄·Animation 도구를 준비한다. 공용 창 표시·focus는 별도 열기 경로가 담당한다.
	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	HRESULT Ensure_AnimationPreview();
	// Effect를 열 때 공용 preview·저장 영수증·쿠크 문서 조회 callback을 연결한다.
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	void Connect_EffectWorkspace();
	// 같은 이펙트 문서가 독립 창 또는 공용 패널에 있을 때 입력과 재생 권한을 한 번만 판정한다.
	bool Is_EffectSequencerVisible() const;
	bool Has_EffectWorkspaceInput() const;
	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Connect_EffectWorkspace
	bool On_KoukuPatternPreviewRequested(
		const string& effectId, EFFECT_TOOL_KOUKU_PATTERN_PREVIEW& context, string& status);
	// 공통 시퀀서 창에 보스·캐릭터·오브젝트·Sequence 세션을 빌려 준다. 각 편집 세션의 수명은 개발 도구가 관리한다.
	// 시퀀서가 보관하는 명령은 호출 시점의 레벨과 현재 편집 대상을 다시 확인한다.
	bool Play_SelectionMovie() override;
	bool Open_MovieEffectEditor(const string& classId, bool loop, const string& assetId, string& status) override;

	// 패턴과 시퀀스가 공유하는 월드 편집, 모델 조회와 저장 명령이다.
	bool Start_SequenceGate(string_view gate, string& status) override;
	void Change_SequencerTarget(COMPOSITION_WORKBENCH_TARGET target) override;
	bool Is_ServerPlaybackActive() override;
	shared_ptr<const CWorldSequenceDocument> Capture_WorldAnimationHistory(bool prepare) override;
	bool Restore_WorldAnimationHistory(
		const shared_ptr<const CWorldSequenceDocument>& expected,
		const shared_ptr<const CWorldSequenceDocument>& desired,
		string& status) override;
	bool Edit_WorldAnimation(const KOUKU_WORLD_ANIMATION_EDIT& edit, string& status) override;
	bool Save_WorldAnimation(string& status) override;
	bool Resolve_PatternModel(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		ANIMATION_BONE_TARGET target,
		ANIMATION_MODEL_TARGET_VIEW& view) override;
	bool Load_PatternModel(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, string& status) override;
	bool Check_LinkedCompositionSave(string& status) override;
	bool Reload_LinkedComposition(bool publishPatterns, string& status) override;
	void Open_CharacterEffectResource(const string& id) override;

	// 게시 작업과 복구 카메라가 사용하는 시퀀서 명령이다.
	bool Prepare_SequencePublish() override;
	bool Needs_EditorFrame(DEBUG_TOOL tool);
	bool Preview_RecoveryCamera(const string& effectId, const string& cameraId, string& status) override;
	bool Import_RecoveryCamera(
		const string& effectId,
		const string& cameraId,
		const string& patternId,
		const string& stageId,
		uint32_t remainingMs,
		string& cueId,
		uint32_t& durationMs,
		string& status) override;
	void Rollback_RecoveryCamera(const string& cueId) override;

	// 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	HRESULT Configure_SequencerWorkspace(bool_t bShowWindow);
	// 대표 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	void Ensure_KoukuPatternSession();
	// 대표 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Ensure_KoukuPatternSession
	void Connect_CompositionServices(CKoukuCompositionWorkbench& workbench);
	// WorldObject 저장 결과를 기존 쿠크 composition의 Reload/Publish 경계로 전달한다.
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	void Connect_WorldObjectCompositionCallbacks();
	// 캐릭터 세션은 최초 요청에 생성하며 Effect 리소스 열기 요청을 기존 도구 라우팅에 연결한다.
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	void Ensure_CharacterCompositionSession();
	// 시퀀서의 Movie 명령을 현재 Character Select presentation에 전달하는 callback을 등록한다.
	// 대표 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Connect_EffectMovieEditor
	CLASS_MOVIE_INSPECTION_CALLBACKS Build_ClassMovieInspectionCallbacks();
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Configure_SequencerWorkspace
	void Connect_SequencerMovieCallbacks();
#ifdef _DEBUG
	// Effect Movie 편집기의 callback을 현재 Level과 저작 세션의 배경 편집 요청에 연결한다.
	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Connect_EffectWorkspace
	void Connect_EffectMovieEditor();
	// Movie·Area가 아직 같은지 검사한 뒤 Map Tool과 자유 카메라에 편집 입력을 넘긴다.
	// 호출 위치 · ClassMovieAuthoring.cpp의 CDevTool_Manager::Build_ClassMovieInspectionCallbacks
	bool Open_ClassMovieBackground(const string& classId, const string& expectedAreaId, string& status) override;
#endif
	// Composition Resources의 camera test은 별도 draft 없이 기존 sampler만 소유한다.
	// 대표 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Connect_KoukuPreviewCallbacks
	// m_AuthoringPreview.Preview_RecoveryCamera에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Play_RecoveryCameraPreview(
		const string& effectId, const string& cameraId, const float4x4_t& root, string& status) override;
	// 공용 표시 flag를 갱신하고 닫힐 때 입력·focus와 해당 도구 preview를 정리한다. 도구 객체와 편집 draft는 소유 멤버에 남긴다.
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI (eTool에 DEBUG_TOOL::GUIDE_AI 전달)
	void Set_DebugToolVisible(DEBUG_TOOL eTool, bool_t bVisible);
	// 도구를 숨기고 preview를 정리한다. 도구 객체와 편집 draft는 유지한다.
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Hide_AllDebugTools();
	// 현재 Level의 카메라·로컬 위치를 표시하고 명시적 Move Player를 controller에 예약한다. 물총 로컬 preview와 Server 패턴 요청은 별도 버튼이다.
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Render_ArenaCameraAndPlayerControls();
	// 지원 목적지를 Lobby 또는 Character Select의 typed 입장 경로에 예약한다. true는 요청 수락이며 실제 목적지 도착을 뜻하지 않는다.
	// 재정의하는 가상 함수 · ISequenceViewerCommands::Request_LevelNavigation
	// m_LevelNavigation.Request에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Request_LevelNavigation(LEVEL eTargetLevel) override;
	// 쿠크 아레나 관문 버튼은 보스 활성화·자기 플레이어 이동·HUD 대상 변경을 Server 경계로 요청한다.
#ifdef _DEBUG
	// 대표 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_ValtanArenaControls (arenaLevel에 LEVEL::VALTAN_ARENA 전달)
	static void Render_WaveMonsterButtons(CPlayerController& controller, LEVEL arenaLevel);
#endif
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Render_KoukuSaydonArenaControls();
	// 발탄 아레나 안에서 Stage_1/Stage_2 일반 몬스터 재소환을 Server에 요청한다.
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Render_ValtanArenaControls();
	// 목록 index를 검사한 뒤 해당 domain 도구를 연다. 지원하는 보스·직업 경로만 구체적 문서에 연결하고 임의 raw 파일을 편집본으로 취급하지 않는다.
	void Open_DebugResourceFile(size_t iFile);
	// Action·Sequence workbench의 월드 애니메이션 편집·저장·이력 callback을 World Object 소유자에 연결한다.
	// 문서 포인터·세대·revision이 바뀌면 draft 또는 현재 Level 문서에서 리소스 목록을 재구성한다.
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_WorldObjectAuthoring
	void Refresh_WorldObjectResources();
	// 통합 연출 창만 미저장 Motion 편집을 미리 본다. 다른 소비 경로는 이미 읽은 저장 문서를 유지한다.
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PatternPreviewRequest
	const CWorldSequenceDocument* Find_CompositionPreviewWorldSource() const;
	// Development 편집기의 열린 Area 또는 제품 Level descriptor의 Area를 반환한다. 대응 Area가 없으면 빈 문자열이다.
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI
	string Find_WorldLevelAreaId() const;
	// 선택 위치(m)와 반경을 현재 저작 카메라에 전달한다. 카메라 확보에 실패하면 false이며, preview 중지를 시도한 뒤 override 해제에 실패할 수도 있다.
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool (radius에 request.focusRadius 전달)
	bool Focus_WorldLevelPosition(const float3_t& position, float radius, string& status);
	// workbench의 token·draft·Area를 확인해 한 클릭의 GPU 월드 위치를 전달한다. 저장은 해당 도구가 담당한다.
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameInput
	bool Update_MapEffectPlacementInput();
	// Guide trigger 박스가 예약한 한 번의 표면 위치 선택을 처리한다. 취소·소유권 변경은 기존 위치를 유지하고 표면 miss는 다음 클릭을 기다린다.
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameInput (반환값을 worldLevelPickConsumed에 저장)
	bool Update_WorldLevelPlacementPickInput();
	// 예약한 live mesh 선택의 소유 도구·Level·focus를 검사한다. 성공은 stable 배치 선택만 바꾸고 TRS는 수정하지 않는다.
	// 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Update_FrameInput (반환값을 worldMeshPickConsumed에 저장)
	bool Update_WorldMeshInspectionInput();
	// 현재 Level의 저작 host가 있으면 World Scene 진입 버튼을 표시한다.
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Render_WorldMeshInspection();
	// World Scene 창의 선택·focus·일회 picking을 중재한다. 새 picking을 예약할 때 다른 저작 소비자의 예약을 해제한다.
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_WorldTools
	void Render_WorldSceneTool();
	// 선택 위치와 1m 축을 화면에 투영한다. 저작 시작·종료 ms는 안내할 때 초로 환산한다.
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	void Render_MapEffectPlacementMarker();
	// 활성 Area와 composition draft 세대를 통합 목록에 전달한다. Map Tool 준비 대기는 60초 안에서 재조회하고 완료·닫힘 때 해제한다.
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_WorldLevelTool();
	// runtime generation과 stable ID를 확인해 통합 목록의 요청을 기존 저작 소유자에게 연결한다.
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_WorldTools
	void Render_WorldLevelTool();
	// preview 소유자가 바뀌면 이전 workbench 재생을 멈추고 collider 저작 세대를 비운 뒤 새 소유자를 기록한다.
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_ServerPlayRequests (owner에 DEBUG_TOOL::NONE 전달)
	void Claim_CompositionPreviewOwner(DEBUG_TOOL owner);
	// 현재 로컬 preview 소유자가 요청한 경우에만 정리한다. Server 시각으로 재생 중인 presentation은 이 경로로 멈추지 않는다.
	// 대표 호출 위치 · AuthoringFrame.cpp의 CDevTool_Manager::Reset_ArenaPlayback (owner에 DEBUG_TOOL::SEQUENCER 전달)
	void Stop_CompositionPreview(DEBUG_TOOL owner);
	// Balance 도구 열기와 수리 창 표시 버튼을 제공한다. 수치 편집과 요청 처리는 각 기존 도구에 남긴다.
	// 호출 위치 · LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls
	void Render_BalanceTestLauncher();
	// F1 허브의 Level·카메라·도구 버튼을 기존 소유자의 명령에 연결한다.
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_DeveloperTools();
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools (tool에 DEBUG_TOOL::VALTAN_BOSS 전달)
	void Render_ToolCell(const char_t* label, DEBUG_TOOL tool);

	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render
	void Render_ToolWindows();
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_GuideAI (tool에 DEBUG_TOOL::GUIDE_AI 전달)
	void Focus_ToolWindow(DEBUG_TOOL tool);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render
	void Render_ProductOverlays();
#ifdef _DEBUG
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_WorldTools();
#endif
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_MaharakaAI();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_GuideAI();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_ColosseumAI();
#ifdef _DEBUG
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_MapWorkspace();
#endif
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_Animation();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_EffectV1();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_EffectV2();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_RenderingAndLayout();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_Sequencer();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_Balance();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_ValtanBoss();
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_KoukuBoss
	string Open_BossTimeline(const BOSS_TIMELINE_SELECTION& selection);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_KoukuBoss();
#ifdef _DEBUG
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_ValtanLogic();
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ToolWindows
	void Render_DebugInspectors();
#endif
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render
	void Render_Profiler();
#ifdef _DEBUG
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ProductOverlays (characterClass에 hudPlayer.eCharacterClass 전달)
	static const char_t* Resolve_HUDLayoutClassId(CHARACTER_CLASS_ID characterClass);
#endif
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Sequencer
	void Open_WorldMotion(const COMPOSITION_ANIMATION_RESOURCE& motion);
	// 두 Area의 trigger·연출·보스 패턴 목록과 필터를 표시한다. 선택한 버튼만 실행 요청 경계로 전달한다.
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools
	void Render_SequenceViewer();
	// 아레나 playback 응답과 편집기 준비를 확인한다. 5초 응답·60초 편집기 timeout 뒤 자동 Server 재전송은 하지 않는다.
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update_SequenceViewer();
	// 재정의하는 가상 함수 · ISequenceViewerCommands::Open_SequenceViewerBoss
	void Open_SequenceViewerBoss(DEBUG_TOOL tool) override;
	// 재정의하는 가상 함수 · ISequenceViewerCommands::Open_SequenceViewerMap
	CMapTool* Open_SequenceViewerMap() override;
	// m_ValtanCompletePlay.Read_Options에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	SEQUENCE_VIEWER_VALTAN_OPTIONS Read_SequenceViewerValtanOptions() override;

private:
	const ComPtr<ID3D11Device>& m_pDevice;
	const ComPtr<ID3D11DeviceContext>& m_pContext;
	CClientPresentationResources& m_Presentation;
	const CLIENT_FRAME_STATE& m_Frame;
	CDeveloperLevelNavigation m_LevelNavigation;
	DEVELOPER_ARENA_CONTROLS m_ArenaControls;
	DEVELOPER_WORLD_PICKING m_WorldPicking;
	DEVELOPER_RESOURCE_FILES m_ResourceFiles;
	CToolWorkspace m_ToolWorkspace;
	CAuthoringPreviewSession m_AuthoringPreview;
	// START 준비부터 서버 응답, READY, 관문 재생까지 앱 수명의 한 세션이 소유한다.
	unique_ptr<CKoukuRaidPlaybackSession> m_pKoukuRaidPlayback;
	bool_t m_bKoukuLocalPreviewStopRequested = false;
	// 미리보기와 Viewer가 같은 세션의 요청 번호·응답 경로를 사용한다.
	CSequencePlaybackSession m_SequencePlayback;
	unique_ptr<CRenderingWorkbench> m_pRenderingWorkbench;
	unique_ptr<Engine::CImGuiLayer> m_pImGuiLayer = {nullptr};
	// 각 창은 같은 매니저가 소유한 세션을 빌린다. 아래 미리보기 패널보다 세션을 먼저 생성한다.
	CKoukuArenaDebugPanel m_KoukuArenaDebug;
	CActionWorkbenchSessions m_ActionWorkbenches;
	CValtanCompletePlayPanel m_ValtanCompletePlay;
	CKoukuCompletePlayPanel m_KoukuCompletePlay;
	unique_ptr<CSequenceViewerPanel> m_pSequenceViewer;
	unique_ptr<CWorldObjectTool> m_pWorldObjectTool;
#ifdef _DEBUG
	unique_ptr<CWorldLevelTool> m_pWorldLevelTool;
	unique_ptr<CWorldSceneTool> m_pWorldSceneTool;
	unique_ptr<WORLD_LEVEL_TOOL_REQUEST> m_pWorldLevelPendingMapRequest;
#endif
	std::chrono::steady_clock::time_point m_WorldLevelMapDeadline{};
	// 현재 선택한 문서를 차용하는 cache다. generation/revision과 함께 검사하고 Level 전환에서 차용 포인터를 비운다.
	CWorldObjectCatalogSource m_WorldObjectCatalogSource;
	string m_strToolStatus = "Select a tool. Map authoring targets the current level Area.";
#ifdef _DEBUG
	unique_ptr<CVehicleDebugPanel> m_VehiclePanel;
	// 호출 위치 · DevToolWindows.cpp의 CDevTool_Manager::Render_ProfilerDiagnostics
	void Render_ProfilerOverlay();
	// 호출 위치 · DevToolWindows.cpp의 CDevTool_Manager::Render_ProfilerDiagnostics
	void Render_ProfilerSettings(const function<bool()>& openFromMenu);
	string m_strProfilerCaptureStatus;
	bool m_bProfilerVisible = false;
#endif
	unique_ptr<CProfilerTool> m_pProfilerTool;
	CDeveloperEditorPanels m_Editors;
	array<bool, static_cast<size_t>(DEBUG_TOOL::COUNT)> m_Visible{};
	// 창을 닫은 첫 프레임까지 입력 소유권과 카메라를 반환한다.
	array<bool, static_cast<size_t>(DEBUG_TOOL::COUNT)> m_PreviousEditorVisibility{};
	bool m_ValtanCinematicPreviewActive = false;
	DEBUG_TOOL m_InputOwner = DEBUG_TOOL::NONE;
	DEBUG_TOOL m_PendingFocus = DEBUG_TOOL::NONE;
	bool m_HubVisible = true;
	bool m_F1Down = false;
	bool m_bRuntimeProfilerVisible = false;
	bool m_bF7Down = false;

public:
	CDevTool_Manager(
		const ComPtr<ID3D11Device>& device,
		const ComPtr<ID3D11DeviceContext>& context,
		CClientPresentationResources& resources,
		const CLIENT_FRAME_STATE& frame);
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CDevTool_Manager(const CDevTool_Manager&) = delete;
	~CDevTool_Manager() override;
	HRESULT Initialize_Host() override;
};

NS_END
