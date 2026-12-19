#pragma once

#include "Client_Defines.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "EncounterPatternReference.h"
#include "ValtanCinematicCameraDocument.h"

NS_BEGIN(Engine)
class CCollider;
NS_END

NS_BEGIN(Client)

class CCamera_Free;
struct VALTAN_CINEMATIC_CAMERA_INPUT;
struct VALTAN_CINEMATIC_CAMERA_POSE;

// AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests에서 지역 선언에 쓰고, CameraTool.cpp의 CCameraTool::Open_Cue에서 매개변수로 받는다.
struct CAMERA_TOOL_OPEN_REQUEST final
{
	string strCueId;
};

/* Level-owned, read-only actor sample for Debug preview. Product playback and
   gameplay authority stay in Level_ValtanArena; the Tool receives only the
   same replicated presentation inputs needed by the public camera sampler. */
// Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_CinematicCamera에서 지역 선언에 쓰고, CameraTool.cpp의 CCameraTool::Publish_ActorPreviewContext에서 매개변수로 받는다.
struct CAMERA_TOOL_ACTOR_PREVIEW_CONTEXT final
{
	bool_t isValid = false;
	uint32_t iLevelIndex = 0u;
	float3_t vBossPosition = {};
	f32_t fBossYawDegrees = 0.f;
	bool_t hasLocalPlayerPosition = false;
	float3_t vLocalPlayerPosition = {};
};

/* Debug authoring session for the exact product cinematic-camera document.
   It owns draft/UI/preview state, but never owns encounter gameplay or a
   second camera playback format. */
struct BOSS_STAGE_ENVIRONMENT_SAMPLE;

class CCameraTool final
{
public:
	/* Capture a valid runtime pose (1 < vertical FOV < 179); preserve output on failure.
	   Authoring consumers validate their own document limits before committing. */
public:
	// CCameraTool의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	// 생성 위치 · CToolWorkspace::Ensure_Camera(ToolWorkspace.cpp)에서 이 형식의 소유 객체를 생성한다.
	CCameraTool() = default;
	~CCameraTool();

	static bool_t Capture_ViewPose(VALTAN_CINEMATIC_CAMERA_POSE& outPose);
	// Resources는 원본 camera를 변경하지 않고 현재 발탄 frame의 WORLD 사본만 저작 owner에 요청한다.
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Import_RecoveryCameraToStage
	static bool_t Resolve_RecoveryCameraRoot(float4x4_t& root, string& status);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests 내부 람다
	bool_t Import_RecoveryCameraToStage(
		const string& effectId,
		const string& cameraId,
		const string& patternId,
		const string& stageId,
		uint32_t remainingMs,
		string& outCueId,
		uint32_t& outDurationMs,
		string& status);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests 내부 람다
	void Rollback_RecoveryCameraImport(const string& cueId);
	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Activate_DebugTool
	void Open();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests
	bool_t Open_Cue(const CAMERA_TOOL_OPEN_REQUEST& request);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_Camera
	void Update(f32_t timeDelta, bool_t toolVisible);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_DebugInspectors
	void Render();
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Update
	void Deactivate();
	// 호출 위치 · ToolWorkspace.cpp의 CToolWorkspace::Release_PreviousLevelBindings
	void On_LevelChanged();
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_ValtanCinematic
	bool_t Sample_CompositionPreview(const BOSS_STAGE_ENVIRONMENT_SAMPLE& sample, string& status);
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::~CCameraTool
	void Stop_CompositionPreview();
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_CinematicCamera
	static void Publish_ActorPreviewContext(const CAMERA_TOOL_ACTOR_PREVIEW_CONTEXT& context);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::~CLevel_ValtanArena
	static void Clear_ActorPreviewContext(uint32_t levelIndex);

private:
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Open
	bool_t Select_Source(bool_t kouku);
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Save
	bool_t Reload_Kouku();
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Render
	bool_t Reload();
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Save
	bool_t Validate_Draft(CValtanCinematicCameraDocument& outDocument, string& outText, string& outStatus) const;
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render
	bool_t Save();
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Reload
	void Commit_LoadedDocument(
		CEncounterPatternReference encounter,
		CValtanCinematicCameraDocument document,
		string sourceText,
		const string& preferredCueId);

	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Open_Cue (cueId에 request.strCueId 전달)
	VALTAN_CINEMATIC_CAMERA_CUE* Find_DraftCue(const string& cueId);
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Get_SelectedCue
	const VALTAN_CINEMATIC_CAMERA_CUE* Find_DraftCue(const string& cueId) const;
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Update (반환값을 cue에 저장)
	// Find_DraftCue에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	VALTAN_CINEMATIC_CAMERA_CUE* Get_SelectedCue();
	// Find_DraftCue에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	const VALTAN_CINEMATIC_CAMERA_CUE* Get_SelectedCue() const;
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Render_CueList
	bool_t Is_DeathCueSelected() const;
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Open_Cue (cueId에 request.strCueId 전달)
	void Select_Cue(const string& cueId);

	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Acquire_PreviewCamera (반환값을 camera에 저장)
	shared_ptr<CCamera_Free> Find_CurrentCamera() const;
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Append_CapturedPos
	bool_t Capture_CurrentPose(
		const VALTAN_CINEMATIC_CAMERA_CUE& cue, VALTAN_CINEMATIC_CAMERA_KEYFRAME& outKeyframe) const;
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Capture_CurrentPose
	bool_t Build_TrackingInput(const VALTAN_CINEMATIC_CAMERA_CUE& cue, VALTAN_CINEMATIC_CAMERA_INPUT& outInput) const;
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Apply_DummyToSelectedScene
	bool_t Resolve_SceneWorldPose(
		const VALTAN_CINEMATIC_CAMERA_CUE& cue,
		const VALTAN_CINEMATIC_CAMERA_KEYFRAME& scene,
		VALTAN_CINEMATIC_CAMERA_POSE& outPose) const;
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Apply_PreviewPose
	bool_t Acquire_PreviewCamera();
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Update
	bool_t Apply_PreviewPose();
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Deactivate
	void Stop_Preview(bool_t resetCursor);
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Update
	void Handle_PreviewPreemption();

	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render
	void Render_CueList();
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_CueList
	void Render_CutManagement();
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render
	void Render_CueEditor();
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_CueEditor
	void Render_KeyframeEditor(VALTAN_CINEMATIC_CAMERA_CUE& cue);
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_CueEditor
	void Render_AdvancedEditor(VALTAN_CINEMATIC_CAMERA_CUE& cue);
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_KeyframeEditor
	void Render_LookAtDummyEditor(VALTAN_CINEMATIC_CAMERA_CUE& cue);
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Create_Cut
	void Mark_Dirty(const char_t* status);
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_AdvancedEditor
	bool_t Insert_Keyframe(VALTAN_CINEMATIC_CAMERA_CUE& cue);
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_AdvancedEditor
	bool_t Insert_CapturedScene(VALTAN_CINEMATIC_CAMERA_CUE& cue);
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_AdvancedEditor
	bool_t Delete_SelectedKeyframe(VALTAN_CINEMATIC_CAMERA_CUE& cue);
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_CutManagement
	bool_t Create_Cut();
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_CutManagement
	bool_t Delete_SelectedCut();
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_CueEditor
	bool_t Append_CapturedPos(VALTAN_CINEMATIC_CAMERA_CUE& cue);
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_CueEditor
	bool_t Delete_SelectedPos(VALTAN_CINEMATIC_CAMERA_CUE& cue);
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Append_CapturedPos
	void Respace_PosTimes(VALTAN_CINEMATIC_CAMERA_CUE& cue);
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Insert_Keyframe
	string Make_UniqueSceneId(const VALTAN_CINEMATIC_CAMERA_CUE& cue) const;
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Render_KeyframeEditor (반환값을 arcLength에 저장)
	f32_t Calculate_SegmentArcLength(const VALTAN_CINEMATIC_CAMERA_CUE& cue, size_t rightSceneIndex) const;
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_KeyframeEditor
	bool_t Apply_SelectedSegmentSpeed(VALTAN_CINEMATIC_CAMERA_CUE& cue, f32_t targetSpeed);
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Render_AdvancedEditor (반환값을 maximumDuration에 저장)
	uint32_t Get_MaximumCueDuration(const VALTAN_CINEMATIC_CAMERA_CUE& cue) const;
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Update_LookAtDummy
	bool_t Ensure_LookAtDummy();
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Update
	void Update_LookAtDummy();
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Deactivate
	void Reset_LookAtDummy();
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Ensure_LookAtDummy
	void Disable_LookAtDummy(const char_t* status);
	// 대표 호출 위치 · CameraTool.cpp의 CCameraTool::Select_Cue
	bool_t Sync_DummyFromSelectedScene(const VALTAN_CINEMATIC_CAMERA_CUE& cue);
	// 호출 위치 · CameraTool.cpp의 CCameraTool::Render_LookAtDummyEditor
	bool_t Apply_DummyToSelectedScene(VALTAN_CINEMATIC_CAMERA_CUE& cue);

private:
	static constexpr uint64_t PREVIEW_OWNER_ID = 0x43414D455241544Cull;
	static constexpr uint64_t COMPOSITION_OWNER_ID = 0x56414C54434F4D50ull;
	weak_ptr<CCamera_Free> m_pCompositionCamera;
	string m_strCompositionOwner;
	CValtanCinematicCameraDocument m_CompositionDocument;

	CEncounterPatternReference m_Encounter;
	CValtanCinematicCameraDocument m_LoadedDocument;
	CValtanCinematicCameraDocument m_PreviewDocument;
	vector<VALTAN_CINEMATIC_CAMERA_CUE> m_DraftCues;
	map<string, string> m_KoukuCameraNames;
	set<string> m_KoukuReservedShotIds;
	bool_t m_bKoukuSource = false;
	// Workbench의 동기 invocation 추가가 실패할 때 방금 추가한 사본만 되돌리는 복구 표식이다.
	string m_strRecoveryImportId, m_strRecoveryImportPreviousSelection;
	bool_t m_bRecoveryImportPreviousDirty = false;
	VALTAN_CINEMATIC_CAMERA_CUE m_DraftDeathCue;
	bool_t m_hasDraftDeathCue = false;

	std::filesystem::path m_CameraPath;
	string m_strBaselineText;
	string m_strSelectedCueId;
	string m_strPendingOpenCueId;
	string m_strStatus = "Reload the Valtan cinematic camera document.";
	string m_strCompletePlayStatus = "Complete Play uses the workspace's selected saved Server pattern.";
	int32_t m_iSelectedKeyframe = -1;
	f32_t m_fPreviewSeconds = 0.f;
	f32_t m_fPreviewRate = 1.f;
	f32_t m_fTargetSegmentSpeed = 5.f;
	/* New-cut authoring inputs. The typed name becomes the stable cueId and the
	   pattern/stage selection satisfies the document's one-cue-per-stage rule. */
	char_t m_szNewCutName[129] = {};
	int32_t m_iNewCutPatternIndex = 0;
	int32_t m_iNewCutStageIndex = 0;
	bool_t m_bNewCutTargetsDeath = false;
	float3_t m_vLookAtDummyWorld = {};
	f32_t m_fLookAtDummyRadius = 0.35f;
	shared_ptr<Engine::CCollider> m_pLookAtDummyCollider;
	uint32_t m_iLookAtDummyLevel = static_cast<uint32_t>(-1);
	weak_ptr<CCamera_Free> m_pPreviewCamera;
	bool_t m_bLoaded = false;
	bool_t m_bDirty = false;
	bool_t m_bOpen = false;
	bool_t m_bFocusPending = false;
	bool_t m_bPreviewOwned = false;
	bool_t m_bPreviewDraftStale = true;
	bool_t m_bPlaying = false;
	bool_t m_bLookAtDummyEnabled = false;

};

NS_END
