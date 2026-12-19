#pragma once

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Loading_CharacterSkillBinding.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "KoukuSaydonAnimationActionDocument.h"
#include "KoukuSaydonAnimationPatternDocument.h"
#include "KoukuSaydonCompositionDocument.h"
#include "KoukuSaydonPreviewRootMotion.h"
#include "CompositionAnimationResource.h"
#include "Loading_CharacterEffectCue.h"
#include "EffectV2_Target.h"
#include "EncounterPatternReference.h"
#include "ValtanPatternPreviewDocument.h"
#include "ValtanPatternSoundCueDocument.h"
#include "ValtanPatternShakeCueDocument.h"
#include "ValtanCombatObjectSoundCueDocument.h"
#include "ValtanDataFormat.h"
#include "Loading_BossValtanView.h"
#include "GameplayDataRevision.h"

NS_BEGIN(LostArk::Shared)
enum class VALTAN_ARENA_PRESET : uint32_t;
NS_END

NS_BEGIN(Engine)
class CModel;
NS_END

NS_BEGIN(Client)

class CCharacter;
class CCharacterPreviewPanel;
class CValtan;
class CBalanceTool;
class CValtanBossTool;
struct EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST;
struct CAMERA_TOOL_OPEN_REQUEST;

class CAnimation_Tool final
{
public:
	// 워크벤치가 선택한 패턴의 실제 모델 포즈와 재생 목록은 이 도구가 관리한다.
	// Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Get_ValtanCompositionPreviewState에서 bModelReady·bPaused 필드에 값을 기록한다.
	// SequencerPreviewSampling.cpp의 CDevTool_Manager::Update_SequencerPreviewDisplay에서 bPaused·bPlaying 값을 읽는다.
	struct COMPOSITION_PREVIEW_STATE final
	{
		bool_t bModelReady = false;
		bool_t bPlaying = false;
		bool_t bPaused = false;
		bool_t bSourceSequencePlaying = false;
		bool_t bSourceSequencePaused = false;
		uint32_t iSourceSequencePositionMs = 0u;
		uint32_t iSourceSequenceDurationMs = 0u;
		uint32_t iPositionMs = 0u;
		uint32_t iDurationMs = 0u;
		string strPatternId;
		string strStatus;
		string strSourceSequenceStatus;
	};

	// Animation_Tool_Helpers.cpp의 AnimationToolDetail::Load_ValtanCompositionSequenceLibrary에서 bUsesNativeDuration·iDurationMs 필드에 값을 기록한다.
	// AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_CompositionResources에서 iDurationMs·strClipName 값을 읽는다.
	struct COMPOSITION_SEQUENCE_CLIP_VIEW final
	{
		string strClipName;
		uint32_t iDurationMs = 0u;
		bool_t bUsesNativeDuration = false;
	};

	// Animation_Tool_Helpers.cpp의 AnimationToolDetail::Load_ValtanCompositionSequenceLibrary에서 Clips·bValtanPatternCompatible 필드에 값을 기록한다.
	// ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Render_SequenceBrowser에서 Clips·iSequenceIndex 값을 읽는다.
	struct COMPOSITION_SEQUENCE_VIEW final
	{
		int32_t iSkillId = 0;
		int32_t iSequenceIndex = 0;
		string strStableId;
		string strCategory;
		string strProfileId;
		string strDisplayName;
		string strMode;
		bool_t bValtanPatternCompatible = false;
		vector<COMPOSITION_SEQUENCE_CLIP_VIEW> Clips;
	};

	// 조합 미리보기의 재생 시각과 모델 상태를 워크벤치에 한 번에 돌려준다.
	// Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Get_KoukuCompositionPreviewState에서 bPaused·bPlaying 필드에 값을 기록한다.
	// SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview에서 bPaused·bPlaying 값을 읽는다.
	struct KOUKU_COMPOSITION_PREVIEW_STATE final
	{
		string strPatternId;
		string strStatus;
		bool_t bPlaying = false;
		bool_t bPaused = false;
		std::uint32_t iClockMs = 0u;
		std::uint32_t iDurationMs = 0u;
	};

public:
	explicit CAnimation_Tool(
		shared_ptr<CCharacterPreviewPanel> pPreviewPanel,
		CBalanceTool* pBalanceTool,
		CValtanBossTool* pValtanBossTool,
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext);
	~CAnimation_Tool();

public:
	// 선택 대상과 포즈를 갱신한 뒤 도구 창을 그린다.
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_Animation
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update(f32_t fTimeDelta, bool_t bIsActiveTool);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Animation
	void Render();

	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	// 발탄 패턴 생성 프로세스나 보스·조합 미리보기 재생 등 애니메이션 도구에 계속 진행할 작업이 남았는지 확인한다.
	bool Has_ActivePreviewOrJob() const
	{
		return m_hValtanPatternCreateProcess || m_bValtanPatternMasterPlaying || m_bValtanPatternPreviewPlaying ||
			   m_bKoukuCompositionTimelinePlaying || m_bKoukuSaydonPatternPreviewPlaying ||
			   m_bKoukuSaydonCompositionAnimationPreviewPending || m_bKoukuSaydonCompositionPatternPreviewPending;
	}

public:
	// MainApp이 Render 뒤 한 번 소비해 다른 도구에서 돌아온 창에 preview 입력 소유권을 부여한다.
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Animation
	bool_t Consume_AuthoringInteraction();
	// 호출 위치 · ToolWorkspace.cpp의 CToolWorkspace::Sync_ActiveLevel
	void On_LevelChanged();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests
	bool_t Consume_EffectToolOpenRequest(EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST& outRequest);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests
	bool_t Consume_CameraToolOpenRequest(CAMERA_TOOL_OPEN_REQUEST& outRequest);

public:
	// 캐릭터 동작 편집과 저장
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Restore_PreviewTarget
	bool_t Restore_CharacterActionPreview(const string& asset, string& status);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_CueEditor
	bool_t Render_CharacterActionCueEditor(
		const string& asset,
		uint64_t expectedGeneration,
		const string& clip,
		string& status,
		bool_t explicitSourceSelection = false);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Has_Draft
	bool_t Has_CharacterActionCueChanges(const string& asset) const;
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Save_Composition
	bool_t Save_CharacterActionCompositionCues(
		const string& asset,
		const ANIMATION_SKILL_BINDING& previous,
		const ANIMATION_SKILL_BINDING& proposed,
		const ANIMATION_EFFECT_CUE_DOCUMENT& cues,
		const string& expectedBytes,
		string& committedBytes,
		string& status,
		bool validateOnly = false);
	/* Atomic .animevents SOUND row authoring for the Character Action
       Workbench.  This class stays the one owner of the cue document: each
       call refuses while any Animation Tool draft is dirty, then validates and
       saves through the existing Validate_Events / Write_EventsToPath path.
       The caller re-reads its cue document afterwards. */
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Apply_SoundEdit (clipName에 row.clip 전달)
	bool_t Apply_CharacterActionSoundEdit(
		const string& assetId,
		const string& clipName,
		uint32_t oldStartMs,
		uint32_t newStartMs,
		const string& eventName,
		string& outStatus);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Add_SoundAtPlayhead (clipName에 row.clip 전달)
	bool_t Add_CharacterActionSoundEvent(
		const string& assetId, const string& clipName, uint32_t startMs, const string& eventName, string& outStatus);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Remove_Sound (clipName에 row.clip 전달)
	bool_t Remove_CharacterActionSoundEvent(
		const string& assetId, const string& clipName, uint32_t startMs, const string& eventName, string& outStatus);

public:
	// 대상 모델과 조합 리소스의 미리보기
	/* Opens the canonical Valtan data workspace even when a local preview model
	   cannot be staged. The Product data shell and Server Complete Play remain
	   available; only model-dependent preview/edit capabilities are disabled. */
	// 대표 호출 위치 · Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Stage_ValtanCompositionPreview
	bool_t Open_ValtanWorkspace();
	/* Typed Resource Files handoff for one extracted KoukuSaydon profile. 07 is an
	   authoring profile alias whose physical preview body is MN_RPCT_05. */
	// 대표 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Open_KoukuSaydonAction
	bool_t Open_KoukuSaydonProfile(const string& profileId);
	bool_t Open_KoukuSaydonAction(const string& profileId, std::uint32_t iSourceActionId);
	/* K Composition Workbench hands off value snapshots only. This remains the
	   sole owner of the staged physical CModel and never mutates either source
	   document when servicing a preview request. */
	// Metadata-only refresh. A failed package keeps its previous clip rows.
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	bool_t Read_CompositionAnimationResources(
		vector<COMPOSITION_ANIMATION_RESOURCE>& outResources, string& outStatus) const;
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	bool_t Preview_CompositionAnimationResource(const COMPOSITION_ANIMATION_RESOURCE& resource, string& strOutStatus);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Preview_CompositionAnimationResource
	bool_t Preview_CompositionResourcePattern(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const string& targetAssetName,
		string& strOutStatus,
		std::uint32_t startClockMs = 0u,
		bool_t startPaused = false);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_AnimationAndBundleRequests (반환값을 previewed에 저장)
	bool_t Preview_KoukuSaydonCompositionAnimation(
		const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence, string& strOutStatus);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PatternPreviewRequest
	bool_t Preview_KoukuSaydonCompositionPattern(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		string& strOutStatus,
		std::uint32_t startClockMs = 0u,
		bool_t startPaused = false);

public:
	// 쿠크 조합 재생 제어
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview (반환값을 sampled에 저장)
	KOUKU_COMPOSITION_PREVIEW_STATE
	Get_KoukuCompositionPreviewState() const;
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_WorkbenchTransport
	bool_t Set_KoukuCompositionPreviewPaused(bool_t bPaused, string& strOutStatus);
	// 대표 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview
	bool_t Seek_KoukuCompositionPreview(std::uint32_t iClockMs, string& strOutStatus);
	// 대표 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Stop
	bool_t Stop_KoukuCompositionPreview(string& strOutStatus);

public:
	// 발탄 조합과 원본 시퀀스 제어
	// 대표 호출 위치 · ValtanActionWorkbench_Preview.cpp의 CValtanActionWorkbench::Render_Preview
	bool_t Stage_ValtanCompositionPreview(string& strOutStatus);
	// 호출 위치 · Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Seek_ValtanCompositionPattern (ePath에 VALTAN_PATTERN_PREVIEW_PATH::NORMAL 전달)
	bool_t Play_ValtanCompositionPattern(
		const string& strPatternId, VALTAN_PATTERN_PREVIEW_PATH ePath, string& strOutStatus);
	/* Local-only preview of the effective typed authoring draft.  It never
	   changes Server state or reads a generated Product as an owner; the value
	   copy is compiled into the same real-model playlist as canonical preview. */
	// 대표 호출 위치 · Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Seek_ValtanCompositionPattern (ePath에 VALTAN_PATTERN_PREVIEW_PATH::NORMAL 전달)
	bool_t Play_ValtanCompositionDraftPattern(
		const VALTAN_PATTERN_VIEW& Pattern,
		VALTAN_PATTERN_PREVIEW_PATH ePath,
		string& strOutStatus,
		uint32_t iPresentationDurationMs = 0u,
		const VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT* objectSounds = nullptr);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Begin_WorkbenchFrame (strPatternId에 pending.patternId 전달)
	bool_t Seek_ValtanCompositionPattern(
		const string& strPatternId, uint32_t iPositionMs, bool_t bPause, string& strOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench_Preview.cpp의 CValtanActionWorkbench::Render_Preview
	bool_t Seek_ValtanCompositionSourceSequence(uint32_t iPositionMs, bool_t bPause, string& strOutStatus);
	/* Stops this composition's pattern and source-sequence preview owners. */
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	void Stop_ValtanCompositionPattern(string& strOutStatus);
	/* A submitted Server replay retires the local clone without discarding drafts.
	   Explicit local staging re-enables preview creation. */
	// 호출 위치 · ValtanCompletePlayPanel.cpp의 CValtanCompletePlayPanel::Try_PlaySelected
	void Release_ValtanCompositionPreviewForServerPlayback();
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_Animation
	COMPOSITION_PREVIEW_STATE Get_ValtanCompositionPreviewState() const;
	// 대표 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Reload_AnimationSequences (strOutStatus에 m_AnimationPanel.status 전달)
	bool_t Get_ValtanCompositionSequences(vector<COMPOSITION_SEQUENCE_VIEW>& OutSequences, string& strOutStatus);
	/* One model-independent authoring catalog assembled only from the fixed
	   Valtan and Kouku/Saydon typed source documents. It never scans Resources
	   or the repository, and is re-read only when its owning UI explicitly
	   reloads the catalog. */
	bool_t Get_ActionCompositionSequenceCatalog(vector<COMPOSITION_SEQUENCE_VIEW>& OutSequences, string& strOutStatus);
	/* Native source-window admission reads exact body + AnimSet metadata. It is
	   independent of the selected preview and never treats a .clipcuts wall
	   duration as the native source play time. */
	// 대표 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Apply_AnimationOccurrenceTiming
	bool_t Resolve_ValtanCompositionNativeClipDurationMs(
		const string& strClipName,
		uint32_t& iOutRoundedDurationMs,
		string& strOutStatus,
		f32_t* pOutNativeDurationSeconds = nullptr) const;
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 ValtanWorkbenchDetail::SetValtanStageDraftWithSoundDependencyAdmission
	bool_t Validate_ValtanCompositionAnimationStageMutation(
		const VALTAN_STAGE_VIEW& BaselineStage, const VALTAN_STAGE_VIEW& CandidateStage, string& strOutStatus) const;
	bool_t Validate_ValtanCompositionAnimationGraphMutations(
		const vector<VALTAN_PATTERN_VIEW>& BaselinePatterns,
		const vector<VALTAN_PATTERN_VIEW>& CandidatePatterns,
		string& strOutStatus) const;
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	bool_t Preview_ValtanCompositionSequence(int32_t iSkillId, int32_t iSequenceIndex, string& strOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	bool_t Stage_ValtanCompositionIntakeSequence(
		int32_t iSkillId,
		int32_t iSequenceIndex,
		const string& strTargetPatternId,
		const string& strTargetStageId,
		string& strOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench_Preview.cpp의 CValtanActionWorkbench::Render_Preview
	// bLoop 값을 m_bValtanCompositionLoop에 보관한다.
	void Set_ValtanCompositionLoop(bool_t bLoop);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_PatternsPane
	void Render_ValtanCompositionPatternCreator();
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Begin_WorkbenchFrame
	// m_strValtanCompositionPatternCreatedId의 값을 출력 참조 strOutPatternId로 옮긴다.
	bool_t Consume_ValtanCompositionPatternCreated(string& strOutPatternId);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Restore_EditHistory
	bool_t Is_ValtanCompositionPatternTransactionActive() const;

public:
	// 발탄 패턴의 소리 편집과 저장
	// 대표 호출 위치 · Animation_Tool_CompositionSounds.cpp의 CAnimation_Tool::Restore_ValtanCompositionSoundHistory
	bool_t Ensure_ValtanCompositionPatternSounds(string& strOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details (반환값을 bReloaded에 저장)
	bool_t Reload_ValtanCompositionPatternSounds(string& strOutStatus);
	/* Explicit Save/Discard/Cancel navigation boundary.  Ordinary reload
	   callers never imply consent to lose a Pattern Sound draft. */
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Discard_CompositionDraftsAndReload
	bool_t Discard_ValtanCompositionPatternSoundDraftAndReload(string& strOutStatus);
	/* Save/reload/runtime Apply alter the exact S generation or consumer cue
	   cache.  Draft edits remain local, but these operations are fail-closed
	   while any Server test, Restart, Next or Flow occurrence owns it. */
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	bool_t Can_CommitValtanCompositionPatternSoundGeneration(string& strOutStatus);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_Toolbar
	bool_t Retry_ValtanCompositionPatternSoundRuntimeApply(
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_Toolbar
	bool_t Is_ValtanCompositionPatternSoundRuntimeReady(
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus) const;
	void Invalidate_ValtanCompositionPatternSoundRuntimeApply(const string& strStatus);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	const VALTAN_PATTERN_SOUND_CUE_DOCUMENT* Get_ValtanCompositionPatternSoundDraft(
		bool_t& bOutDirty, string& strOutStatus) const;

	// 대표 호출 위치 · ValtanActionWorkbench_TimelineLayout.cpp의 CValtanActionWorkbench::Build_Timeline
	// 이 객체에 저장된 m_iValtanPatternSoundDraftGeneration 값을 반환한다.
	uint64_t Get_ValtanCompositionPatternSoundDraftGeneration() const
	{
		return m_iValtanPatternSoundDraftGeneration;
	}

	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	vector<string> Collect_ValtanCompositionPatternSoundEvents() const;
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	bool_t Resolve_ValtanCompositionPatternSoundWindow(
		const VALTAN_STAGE_VIEW& Stage,
		const string& strClipOccurrenceId,
		uint32_t& iOutMinimumStartMs,
		uint32_t& iOutMaximumStartMs,
		bool_t& bOutLoop,
		string& strOutStatus) const;
	/* Cross-owner dependency admission.  A Pattern/Animation mutation may not
	   delete a Sound-qualified clip occurrence or move its cue outside the
	   candidate Stage/model timeline.  An explicit PROJECT_AUTHORED resource
	   replacement may preserve the logical occurrence ID only after the new
	   source window/repeat policy is revalidated.  Stages with no Sound rows
	   remain valid without a model. */
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 ValtanWorkbenchDetail::SetValtanStageDraftWithSoundDependencyAdmission
	bool_t Validate_ValtanCompositionPatternSoundStageDependencies(
		const VALTAN_PATTERN_VIEW& BaselinePattern,
		const VALTAN_STAGE_VIEW& BaselineStage,
		const VALTAN_STAGE_VIEW& CandidateStage,
		string& strOutStatus) const;
	/* Canonical Save uses the complete effective Pattern draft, not just the
	   selected Stage, so mutations staged through another typed view cannot
	   leave the separate Pattern Sound source pointing at an old generation. */
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Validate_ManualStageTopologySoundDependencies
	bool_t Validate_ValtanCompositionPatternSoundGraphDependencies(
		const vector<VALTAN_PATTERN_VIEW>& BaselinePatterns,
		const vector<VALTAN_PATTERN_VIEW>& CandidatePatterns,
		string& strOutStatus) const;
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	bool_t Patch_ValtanCompositionPatternSound(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const string& strOccurrenceId,
		const string& strSoundEvent,
		uint32_t iStartMs,
		VALTAN_PATTERN_SOUND_REPEAT_POLICY eRepeatPolicy,
		string& strOutStatus);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_SoundTimelinePlacement (strTargetClipOccurrenceId에 clip->strClipOccurrenceId 전달)
	bool_t Patch_ValtanCompositionPatternSoundPlacement(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& SourceStage,
		const VALTAN_STAGE_VIEW& TargetStage,
		const string& strOccurrenceId,
		const string& strTargetClipOccurrenceId,
		uint32_t iStartMs,
		uint32_t iPlaybackOffsetMs,
		optional<uint32_t> iPlaybackDurationMs,
		VALTAN_PATTERN_SOUND_REPEAT_POLICY eRepeatPolicy,
		string& strOutStatus);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Restore_EditHistory 내부 람다
	bool_t Restore_ValtanCompositionSoundHistory(const VALTAN_PATTERN_SOUND_CUE_DOCUMENT& document, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Delete_SelectedStage (반환값을 applied에 저장)
	bool_t Apply_ValtanCompositionPatternSoundDraftTransaction(
		const function<bool(string&)>& Mutation, string& strOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_PastedStages (strClipOccurrenceId에 clip->second 전달)
	bool_t Add_ValtanCompositionPatternSound(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const string& strClipOccurrenceId,
		const string& strSoundEvent,
		uint32_t iStartMs,
		VALTAN_PATTERN_SOUND_REPEAT_POLICY eRepeatPolicy,
		VALTAN_PATTERN_SOUND_CUE_ROW_ID& OutCreatedRowId,
		string& strOutStatus,
		optional<uint32_t> iPlaybackOffsetMs = nullopt,
		optional<uint32_t> iPlaybackDurationMs = nullopt);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	bool_t Remove_ValtanCompositionPatternSound(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const VALTAN_PATTERN_SOUND_CUE_ROW_ID& RowId,
		string& strOutStatus);
	/* Deleting one Animation occurrence may intentionally retire the Sound rows
	   that are qualified by that exact occurrence.  The Workbench snapshots the
	   typed Sound draft here, stages every exact dependent removal together, and
	   restores the snapshot if the paired Pattern mutation is rejected. */
	// 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Remove_AnimationOccurrence 내부 람다
	bool_t Stage_ValtanCompositionPatternSoundCascadeForAnimationDelete(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const string& strClipOccurrenceId,
		VALTAN_PATTERN_SOUND_CUE_DOCUMENT& OutPreviousDraft,
		bool_t& bOutPreviousDirty,
		uint64_t& iOutMutationGeneration,
		size_t& iOutRemovedRowCount,
		string& strOutStatus);
	bool_t Restore_ValtanCompositionPatternSoundCascade(
		const VALTAN_PATTERN_SOUND_CUE_DOCUMENT& PreviousDraft,
		bool_t bPreviousDirty,
		uint64_t iExpectedMutationGeneration,
		string& strOutStatus);
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
	bool_t Prepare_ValtanCompositionPatternSoundSave(
		string& strOutBaselineBytes,
		string& strOutCandidateBytes,
		uint64_t& iOutDraftGeneration,
		bool_t& bOutDirty,
		string& strOutStatus) const;
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Accept_PendingSaveOwners (iExpectedDraftGeneration에 m_Publish.patternSound.generation 전달)
	bool_t Accept_ValtanCompositionPatternSoundSave(
		uint64_t iExpectedDraftGeneration, const string& strExpectedCandidateBytes, string& strOutStatus);
	// 호출 위치 · Animation_Tool_ValtanInspector.cpp의 CAnimation_Tool::Render_ValtanPatternSoundInspector
	bool_t Save_ValtanCompositionPatternSounds(string& strOutStatus);

private:
	// 미리보기와 편집 문서가 소유하는 내부 자료형
	/* One exact occurrence on the admitted split Valtan gameplay/presentation
	   wall-clock. Source time remains independent: sourceStart/playMs/playRate
	   select the pose, while authoringWallMs decides when the Server stage
	   advances. */
	// Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Build_ValtanPatternMasterTimeline에서 bRepeatUntilStageEnd·bSuppressAnimation 필드에 값을 기록한다.
	// Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Rebuild_ValtanPatternPreviewSounds에서 iStageTimelineStartMs·iTimelineStartMs 값을 읽는다.
	struct VALTAN_PATTERN_MASTER_PLAY_ITEM final
	{
		string strPatternId;
		string strPatternDisplayName;
		string strStageId;
		string strSequenceRole;
		string strStageKind;
		string strActionId;
		string strClipOccurrenceId;
		string strClipName;
		uint32_t iSourceStartMs = 0u;
		uint32_t iPlayMs = 0u;
		uint32_t iAuthoringWallMs = 0u;
		uint32_t iTimelineStartMs = 0u;
		uint32_t iStageTimelineStartMs = 0u;
		uint32_t iOccurrenceNumber = 0u;
		uint32_t iOccurrenceCount = 0u;
		f32_t fPlayRate = 1.f;
		bool_t bRepeatUntilStageEnd = false;
		bool_t bSuppressAnimation = false;
		f32_t fModelSourceDurationSeconds = 0.f;
	};

	/* Window kinds own a start..end span; point kinds fire on one instant and
	carry a payload naming the cue or particle. Everything before SOUND is a
	window (see Is_Window). Keeping SOUND and EFFECT apart rather than folding
	them into one payload kind is deliberate: different subsystems fire them. */
	enum class EVENT_KIND
	{
		/* Window kinds first; Is_Window relies on the ordering. */
		HIT,
		CANCEL,
		SUPERARMOR,
		INVULN,
		MOVE,
		COUNTER,
		/* Point kinds. */
		SOUND,
		EFFECT,
		SHAKE,
		STAGE,
		END,
	};

	enum class EFFECT_REFERENCE_KIND
	{
		NONE,
		SOURCE_REFERENCE,
		EFFECT_ASSET_ID,
	};

	/* The Valtan Outliner persists semantic identity, never a vector position.
	   m_iValtanPatternMasterSelected remains a derived compatibility cursor for
	   the existing preview transport only. */
	enum class VALTAN_WORKBENCH_SELECTION_KIND
	{
		TARGET,
		PATTERN,
		STAGE,
	};

	enum class VALTAN_WORKBENCH_DETAIL_OWNER
	{
		GAMEPLAY,
		ANIMATION,
		EFFECT,
		SOUND,
		CAMERA,
		WORLD,
	};

	/* Extracted combat values shared by an authored HIT and a reference row, so
	stamping is a copy rather than a field-by-field translation. Distances stay in
	raw game units; whoever consumes them owns the conversion to our world scale. */
	// Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_EventsFromPath에서 iAreaAngle·iAreaHeight 필드에 값을 기록한다.
	// Animation_Tool.cpp의 CAnimation_Tool::Get_TickMs에서 iRepeatMs 값을 읽는다.
	struct HIT_PARAMS
	{
		/* Hits after the first fire every iRepeatMs; the window is the tolerance
		of each hit, not a span the hits are spread across. */
		int32_t iRepeatCount = {1};
		int32_t iRepeatMs = {};

		/* Hitstop: hold for iFreezeMs, easing in and out over the blend times. */
		int32_t iFreezeMs = {};
		int32_t iFreezeInMs = {};
		int32_t iFreezeOutMs = {};

		/* Knockback. A negative iPushMs is a pull toward the caster. */
		int32_t iPushMs = {};
		int32_t iPushRange = {};

		/* 0 none, 1 circle/ring, 2 box (iAreaAngle is the width in cm), 3 fan
		(iAreaAngle is the sweep in degrees); iAreaInner is the ring hole. */
		int32_t iAreaType = {};
		int32_t iAreaRange = {};
		int32_t iAreaAngle = {};
		int32_t iAreaHeight = {};
		int32_t iAreaOffsetX = {};
		int32_t iAreaInner = {};
		int32_t iMaxTargets = {};
	};

	// Animation_Tool.cpp의 CAnimation_Tool::Save_CharacterActionCompositionCues에서 EffectLocalTransform·bImported 필드에 값을 기록한다.
	// Animation_Tool.cpp의 CAnimation_Tool::Get_ActiveTick에서 hit·iEndMs 값을 읽는다.
	struct ANIM_EVENT
	{
		string clipName;
		EVENT_KIND eKind = EVENT_KIND::HIT;
		/* Milliseconds from the clip start. Frames are only a view: the tool
		converts with the clip's own tick rate, so a clip re-exported at another
		rate keeps its events where they were authored. */
		int32_t iStartMs = {};
		int32_t iEndMs = {};
		/* Point kinds only: which cue/particle to fire. */
		string sPayload;
		EFFECT_REFERENCE_KIND eEffectReferenceKind = EFFECT_REFERENCE_KIND::NONE;
		string sAnchorSlotId = "root";
		EFFECT_FOLLOW_POLICY eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
		EFFECT_ORIENTATION_POLICY eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ANCHOR;
		EFFECT_STOP_POLICY eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
		EFFECT_TRANSFORM_DESC EffectLocalTransform{};
		/* HIT only. */
		HIT_PARAMS hit;
		/* Came from Import_Notifies rather than being authored here. Re-importing
		drops these and keeps everything else, so the button stays idempotent
		without discarding hand-made work. */
		bool_t bImported = false;
	};

	/* One row of the .animnotify timeline lifted out of the game's Action table.
	Times are seconds from the clip start, the same clock the tool authors in. */
	// Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_ClipNotify에서 eKind·fDuration 필드에 값을 기록한다.
	// Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Import_Notifies에서 eKind·fTime 값을 읽는다.
	struct NOTIFY_ROW
	{
		f32_t fTime = {};
		f32_t fDuration = {};
		EVENT_KIND eKind = EVENT_KIND::EFFECT;
		string sAsset;
		/* What the window is for, straight from the game's own comment on the
		notify ("이동캔슬", "[선콤]"). Only the input-timing windows carry one. */
		string sLabel;
	};

	/* One playback chain of a skill: the clips in the order the game plays them.
	A skill has several because each tripod build takes a different route, so a
	clip can appear in more than one chain. */
	// Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_ClipSeq에서 iSeqIndex·iSkillId 필드에 값을 기록한다.
	// Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Start_ValtanSequencePreview에서 clips·cuts 값을 읽는다.
	struct CLIP_SEQ
	{
		int32_t iSkillId = {};
		int32_t iSeqIndex = {};
		string name;
		/* How the chain is driven: COMBO advances a step per press, HOLD is a
		charge, ONESHOT and SEQUENCE run to the end on one press. Inferred from
		clip naming by the extractor -- the game data has no such field. */
		string sMode;
		vector<string> clips;
		/* Per-step playback seconds from the source stage's unconditional
		handover notify, aligned with clips; empty when the sidecar is absent
		or misaligned. */
		vector<f32_t> cuts;
	};

	/* One step of a chain the animator assembles by hand instead of reading it
	out of .clipseq. The duration carries the same meaning the source cuts do:
	zero plays the clip's native length, shorter cuts it, longer loops it until
	the step is filled. Session-scoped -- nothing here is authoring data yet. */
	// Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Stage_ValtanCompositionIntakeSequence에서 clipName·fDurationSeconds 필드에 값을 기록한다.
	struct CUSTOM_CHAIN_STEP
	{
		string clipName;
		f32_t fDurationSeconds = {};
	};

	/* A saved chain in Valtan.presentation.debug.json. The target ids are the
	stage this chain is meant for and stay free text on purpose: the pattern may
	not be promoted into Valtan.gameplay.json yet, and the debug file is a
	handoff note rather than a document the publisher joins. */
	// Read_CustomChainDocument가 읽는 사용자 체인 한 건이다. 체인 ID와 적용할 패턴·단계 ID를 순서 있는 스텝 목록과 함께 보관한다.
	struct CUSTOM_CHAIN_ENTRY
	{
		string chainId;
		string targetPatternId;
		string targetStageId;
		vector<CUSTOM_CHAIN_STEP> steps;
	};

	/* One hit of a .skilltiming row. v2 files spell these out on "hit" lines; a
	v1 file only has windows, so the rest stays zero. */
	// Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_SkillReference에서 bTimed·iTimeMs 필드에 값을 기록한다.
	// Animation_Tool.cpp의 CAnimation_Tool::Render_SkillReference에서 hit·iTimeMs 값을 읽는다.
	struct SKILL_HIT
	{
		int32_t iTimeMs = {};
		int32_t iWidthMs = {};
		bool_t bTimed = {true};
		string sSourceKeys;
		HIT_PARAMS hit;
	};

	// Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_SkillReference에서 iBaseSkillId·iMoveSpeed 필드에 값을 기록한다.
	// Animation_Tool.cpp의 CAnimation_Tool::Render_SkillReference에서 hits·iBaseSkillId 값을 읽는다.
	struct SKILL_TIMING
	{
		/* iSkillId is the tripod variant; iBaseSkillId is the skill it belongs to
		and is what the clip map is keyed by. */
		int32_t iSkillId = {};
		int32_t iBaseSkillId = {};
		string name;
		vector<SKILL_HIT> hits;
		/* Per-skill flags from the Skill table, shown as context only. */
		int32_t iSuperArmor = {};
		int32_t iMoveSpeed = {};
	};

	/* Which skill a model clip belongs to, read from the .clipmap the extractor
	builds out of the game's Action table. Clip names are English and the skill
	names are Korean, so without this the two lists cannot be lined up by eye. */
	// Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_ClipMap에서 iSkillId·name 필드에 값을 기록한다.
	// Animation_Tool.cpp의 CAnimation_Tool::Render_Playback에서 name 값을 읽는다.
	struct CLIP_INFO
	{
		int32_t iSkillId = {};
		string name;
	};

private:
	// 대상 모델과 편집 권한
	// 대표 호출 위치 · Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Resolve_ValtanCompositionNativeClipDurationMs
	bool_t Ensure_ValtanCompositionNativeResources(string& strOutStatus) const;
	// 호출 위치 · Animation_Tool_CompositionSounds.cpp의 CAnimation_Tool::Retry_ValtanCompositionPatternSoundRuntimeApply (반환값을 bApplied에 저장)
	bool_t Apply_ValtanCompositionPatternSoundsToActiveConsumers(
		const LostArk::Shared::GameplayDataRevision& ExpectedRevision, string& strOutStatus);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render (반환값을 pModel에 저장)
	// CAnimationTargetService::Resolve_Model에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<Engine::CModel> Resolve_Model() const;
	/* The character owning that model. Its spec names the data files, so the tool
	follows whichever class the level placed instead of assuming one. */
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	// CAnimationTargetService::Resolve_Character에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CCharacter> Resolve_Character() const;
	/* Points the file paths at the resolved character's asset and drops anything
	loaded for a previous one. */
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	bool_t Sync_AssetName();
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Sync_AssetName
	void Adopt_AssetName(const string& assetName);
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_TargetConflict();
	// 현재 ImGui 창의 focus·클릭만 기록하며 실제 입력 소유자 선택은 MainApp에 맡긴다.
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Claim_AuthoringInteraction();
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	bool_t Is_ValtanDocumentDirty() const;

private:
	// 발탄 패널과 편집 명령
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_Playback(const shared_ptr<Engine::CModel>& pModel);
	void Render_ValtanWorkspaceTabs(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_ValtanAnimationSourceWorkspace(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_ValtanPatternPreview(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanWorkspaceTabs
	void Render_ValtanPatternMaster(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster
	void Render_ValtanPatternMasterUnavailableShell(size_t iAdmittedPatternCount, bool_t bHasPreviewModel);
	// 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster
	// pStage의 Actions·Branches·CameraInvocations 값을 입력으로 사용한다.
	void Render_ValtanSelectedResourceUsage(const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW* pStage);
	// 대표 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster
	const char_t* ValtanPatternMasterAdmissionLabel() const;
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_ValtanPatternReferenceWindow(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_ValtanCustomChainWindow(const shared_ptr<Engine::CModel>& pModel);
	/* Feeds the hand-built steps through the same preview playlist the source
	   sequences use, so transport, cuts and looping behave identically. */
	bool_t Start_ValtanCustomChainPreview(const shared_ptr<Engine::CModel>& pModel);
	std::filesystem::path Get_CustomChainFilePath() const;
	/* One reader for every chain document, so an imported file and a reloaded
	   one are admitted by exactly the same rules. */
	bool_t Parse_CustomChainDocument(const string& text, vector<CUSTOM_CHAIN_ENTRY>& Out, string& strOutError) const;
	bool_t Read_CustomChainDocument(
		const std::filesystem::path& source, vector<CUSTOM_CHAIN_ENTRY>& Out, string& strOutError) const;
	bool_t Load_CustomChainLibrary();
	bool_t Load_CustomChainLibrary(const std::filesystem::path& source);
	// 호출 위치 · Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Render_ValtanCompositionPatternCreator
	bool_t Load_ValtanCustomChainLibrary();
	/* Whole-file atomic replace. A rejected write leaves the previous library
	   on disk and in memory so a failed save never costs saved chains. */
	bool_t Save_CustomChainLibrary();
	/* Exact source identity is attached only while the current hand-built chain
	   is still the untouched copy staged from one extracted Sequence.  Any
	   manual edit drops the identity instead of publishing a misleading
	   (actionId, sequenceIndex) owner for a different chain. */
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Adopt_AssetName
	void Invalidate_ValtanPatternCreateExactSourceSelection();
	// 호출 위치 · Animation_Tool_ValtanComposition.cpp의 CAnimation_Tool::Render_ValtanCompositionPatternCreator
	void Render_ValtanPatternCreatePanel();
	bool_t Build_ValtanPatternCreateRequest(string& strOutRequest, string& strOutError) const;
	bool_t Start_ValtanPatternCreateCommand(bool_t bApply);
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Poll_ValtanPatternCreateCommand();
	bool_t Parse_ValtanPatternCreateResult(const string& strDiagnostic, string& strOutError) const;
	// 대표 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster
	bool_t Reload_ValtanPatternMaster();
	// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Reload_ValtanPatternMaster
	bool_t Reload_ValtanPatternSoundCues();
	// 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Reload_ValtanPatternMaster
	bool_t Reload_ValtanPatternShakeCues();
	// 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Reload_ValtanPatternMaster
	bool_t Reload_ValtanCombatObjectSoundCues();
	// 호출 위치 · Animation_Tool_ValtanInspector.cpp의 CAnimation_Tool::Render_ValtanAnimationBindingInspector
	bool_t Load_ValtanAnimationBindingDraft(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster
	bool_t Render_ValtanAnimationBindingInspector(
		const shared_ptr<Engine::CModel>& pModel, const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage);
	// 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster
	void Render_ValtanCounterWindowInspector(const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& SavedStage);
	// 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster
	bool_t Render_ValtanPatternSoundInspector(
		const shared_ptr<Engine::CModel>& pModel, const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage);
	// 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster
	void Render_ValtanStageDraftInspector(const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& SavedStage);
	// 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster (strStageFilter에 pSelectedStage->strStageId 전달)
	void Render_ValtanPresentationLanes(const VALTAN_PATTERN_VIEW& Pattern, string_view strStageFilter = {});
	// 대표 호출 위치 · Animation_Tool_ValtanInspector.cpp의 CAnimation_Tool::Render_ValtanPresentationLanes
	bool_t Preview_ValtanSoundAsset(const string& strResourceAssetId, uint32_t iPlaybackOffsetMs = 0u);
	// 대표 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster (반환값을 Patterns에 저장)
	vector<const VALTAN_PATTERN_VIEW*> Collect_ValtanPatternMasterPatterns() const;

private:
	// 발탄 재생 목록, 위치 이동과 이벤트
	// 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Start_ValtanPatternMasterPreview
	bool_t Build_ValtanPatternMasterTimeline(
		const VALTAN_PATTERN_VIEW& Pattern,
		VALTAN_PATTERN_PREVIEW_PATH ePath,
		const shared_ptr<Engine::CModel>& pModel,
		vector<VALTAN_PATTERN_MASTER_PLAY_ITEM>& OutPlaylist,
		uint32_t& iOutDurationMs,
		string& strOutStatus) const;
	// 대표 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster
	bool_t Start_ValtanPatternMasterPreview(
		const shared_ptr<Engine::CModel>& pModel,
		const VALTAN_PATTERN_VIEW& Pattern,
		VALTAN_PATTERN_PREVIEW_PATH ePath);
	// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Seek_ValtanPatternMasterPreview
	bool_t Activate_ValtanPatternMasterItem(
		const shared_ptr<Engine::CModel>& pModel,
		size_t iItem,
		f32_t fLocalWallSeconds,
		bool_t bRebuildEffectHistory = false);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	bool_t Apply_ValtanPatternMasterPose(
		const shared_ptr<Engine::CModel>& pModel,
		const VALTAN_PATTERN_MASTER_PLAY_ITEM& Item,
		f32_t fLocalWallSeconds,
		bool_t bForceAnimationEdge,
		bool_t bRebuildEffectHistory = false) const;
	// 대표 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster
	bool_t Seek_ValtanPatternMasterPreview(
		const shared_ptr<Engine::CModel>& pModel,
		f32_t fTimelineSeconds,
		bool_t bPause,
		bool_t bResetPresentationTransport);
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Advance_ValtanPatternMasterPreview(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Stop_ValtanPatternMasterPreview(const shared_ptr<Engine::CModel>& pModel, const string& status);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Reset_ValtanPatternMasterPreviewState(const string& status);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Update_ValtanPatternMasterHitAreaPreview();
	// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Start_ValtanPatternMasterPreview
	void Rebuild_ValtanPatternPreviewSounds();
	// 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Sample_ValtanPatternPreviewSounds
	void Append_ValtanCombatObjectPreviewSounds(bool_t resetTransport);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Sample_ValtanPatternPreviewSounds(bool_t bResetTransport = false);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Adopt_AssetName
	void Reset_ValtanPatternPreviewSounds();
	// 대표 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternMaster
	static const char_t* ValtanPatternMasterPathName(VALTAN_PATTERN_PREVIEW_PATH ePath);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_ClipChain
	bool_t Start_ValtanSequencePreview(const shared_ptr<Engine::CModel>& pModel, size_t iSequenceIndex);
	// 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternPreview
	bool_t Start_ValtanPatternPreview(
		const shared_ptr<Engine::CModel>& pModel, uint32_t iFirstPattern, uint32_t iLastPattern);
	// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Seek_ValtanPatternPreview
	bool_t Activate_ValtanPatternPreviewItem(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	bool_t Seek_ValtanPatternPreview(const shared_ptr<Engine::CModel>& pModel, f32_t fTimelineSeconds, bool_t bPause);
	// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Seek_ValtanPatternPreview
	bool_t Sample_ValtanPatternPreviewPose(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool_ValtanPanels.cpp의 CAnimation_Tool::Render_ValtanPatternPreview
	void Advance_ValtanPatternPreview(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Stop_ValtanPatternPreview(const shared_ptr<Engine::CModel>& pModel, const string& status);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Reset_ValtanPatternPreviewState(const string& status);
	/* Mirrors the arena's pattern hit wires during tool playback: joins the
	   playing item's source action to its encounter pattern and hands the
	   boss preview the active stage actionId and stage-local clock. */
	// 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Seek_ValtanPatternPreview
	void Update_ValtanPatternHitAreaPreview();

private:
	// 클립, 노티파이, 피격 및 스킬 패널
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_ClipChain(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_NotifyReference(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_NotifyReference (sourceKey에 row.sAsset 전달)
	void Bind_ReferenceWire(const string& sourceKey);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_HitEvents(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_HitEvents
	void Render_HitDetail(ANIM_EVENT& evt);
	/* Wire overlay of the selected and playhead-active HIT areas, drawn on the
	scene character so an authored box/fan/circle can be judged against the
	pose. Reads the same ANIM_EVENT rows the list edits; nothing new is
	stored. */
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_HitAreaWires(const shared_ptr<Engine::CModel>& pModel) const;
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_AnimationList(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Consume_EffectTransfer(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_SkillReference(const shared_ptr<Engine::CModel>& pModel, bool_t bReadOnly);
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_SkillBindings(const shared_ptr<Engine::CModel>& pModel, const shared_ptr<CCharacter>& pCharacter);
	// 호출 위치 · Animation_Tool_SkillBindings.cpp의 CAnimation_Tool::Render_SkillBindings (characterClass에 spec->eCharacterClass 전달)
	void Render_SkillBindingReloadConfirmation(
		const shared_ptr<Engine::CModel>& pModel, LostArk::Shared::CHARACTER_CLASS_ID characterClass);

private:
	// 쿠크 동작 바인딩과 패턴 미리보기
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	void Render_KoukuSaydonActionBindings(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool_KoukuAuthoring.cpp의 CAnimation_Tool::Render_KoukuSaydonActionBindings
	bool_t Load_KoukuSaydonActionBindings(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool_KoukuAuthoring.cpp의 CAnimation_Tool::Render_KoukuSaydonActionBindings
	bool_t Save_KoukuSaydonActionBindings(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool_KoukuAuthoring.cpp의 CAnimation_Tool::Render_KoukuSaydonActionBindings
	bool_t Save_KoukuSaydonAnimationPatterns(const shared_ptr<Engine::CModel>& pModel);
	// 한 동작의 다른 단계나 슬롯을 덮어쓰지 않도록 조회와 삭제에서 같은 키를 비교한다.
	static bool Is_SameActionSlot(
		const KOUKU_SAYDON_ANIMATION_ACTION_BINDING& Binding,
		uint32_t iSourceActionId,
		const string& strStageId,
		const string& strSlotId);
	// 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Upsert_KoukuSaydonActionBinding (반환값을 pBinding에 저장)
	KOUKU_SAYDON_ANIMATION_ACTION_BINDING* Find_KoukuSaydonActionBinding(
		std::uint32_t iSourceActionId, const string& strStageId, const string& strSlotId);
	// 대표 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Resolve_KoukuSaydonIdleClip
	const KOUKU_SAYDON_ANIMATION_ACTION_BINDING* Find_KoukuSaydonActionBinding(
		std::uint32_t iSourceActionId, const string& strStageId, const string& strSlotId) const;
	// 호출 위치 · Animation_Tool_KoukuAuthoring.cpp의 CAnimation_Tool::Render_KoukuSaydonActionBindings
	void Upsert_KoukuSaydonActionBinding(
		const KOUKU_SAYDON_ANIMATION_ACTION_SLOT_REFERENCE& ReferenceSlot,
		std::uint32_t iSourceActionId,
		const string& strStageId,
		const string& strRuntimeClip,
		std::uint32_t iSourceStartMs,
		std::uint32_t iPlayMs,
		f32_t fPlayRate,
		bool_t bLoop);
	// 호출 위치 · Animation_Tool_KoukuAuthoring.cpp의 CAnimation_Tool::Render_KoukuSaydonActionBindings
	void Remove_KoukuSaydonActionBinding(
		std::uint32_t iSourceActionId, const string& strStageId, const string& strSlotId);
	void Render_KoukuSaydonPatternAuthoring(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool_KoukuAuthoring.cpp의 CAnimation_Tool::Render_KoukuSaydonPatternAuthoring
	bool_t Build_KoukuSaydonPatternFromAction(
		const shared_ptr<Engine::CModel>& pModel,
		const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE& Action,
		const string& strPatternId,
		KOUKU_SAYDON_ANIMATION_PATTERN& outPattern,
		string& strOutStatus) const;
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Sample_KoukuSaydonCompositionPreview(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::~CAnimation_Tool
	void Reset_KoukuCompositionEffects();
	// 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Sample_KoukuSaydonCompositionPreview
	void Sample_KoukuCompositionEffects(const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& row, f32_t fSourceSeconds);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Apply_KoukuSaydonPreviewScale(const shared_ptr<Engine::CModel>& pModel, f32_t multiplier);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	bool_t Start_PendingKoukuSaydonCompositionPreview(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool_KoukuAuthoring.cpp의 CAnimation_Tool::Render_KoukuSaydonPatternAuthoring
	bool_t Start_KoukuSaydonPatternPreview(
		const shared_ptr<Engine::CModel>& pModel,
		const KOUKU_SAYDON_ANIMATION_PATTERN& Pattern,
		const string& strLabel);
	// 대표 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Start_KoukuSaydonPatternPreview
	bool_t Activate_KoukuSaydonPatternPreviewClip(const shared_ptr<Engine::CModel>& pModel);
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Advance_KoukuSaydonPatternPreview(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Stop_KoukuSaydonPatternPreview(const shared_ptr<Engine::CModel>& pModel, const string& strStatus);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	void Reset_KoukuSaydonPatternPreviewState(const string& strStatus);
	// 호출 위치 · Animation_Tool_KoukuPlayback.cpp의 CAnimation_Tool::Stop_KoukuSaydonPatternPreview (반환값을 strIdleClip에 저장)
	string Resolve_KoukuSaydonIdleClip() const;
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Adopt_AssetName
	void Reset_KoukuSaydonActionDocumentState(bool_t bClearProfile);

private:
	// 문서 읽기, 검증과 저장
	/* Adopts the Character Workbench's cue owner for one SOUND write, and
	commits the candidate rows through the existing atomic Save.  A rejected
	commit restores the previous clean document. */
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Add_CharacterActionSoundEvent
	bool_t Prepare_CharacterActionSoundOwner(
		const string& assetId, shared_ptr<Engine::CModel>& outModel, string& outStatus);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Add_CharacterActionSoundEvent
	bool_t Commit_CharacterActionSoundEvents(
		const shared_ptr<Engine::CModel>& pModel, vector<ANIM_EVENT> candidate, string& outStatus);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_HitEvents
	bool_t Save_Events(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	bool_t Load_Events(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Save_Events
	// staged의 값을 출력 참조 outEvents로 옮긴다.
	bool_t Load_EventsFromPath(
		const std::filesystem::path& path,
		const shared_ptr<Engine::CModel>& pModel,
		vector<ANIM_EVENT>& outEvents,
		int32_t& outSourceVersion,
		string& outStatus) const;
	// 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Save_Events
	bool_t Write_EventsToPath(
		const std::filesystem::path& path, const vector<ANIM_EVENT>& events, string& outStatus) const;
	// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Save_Events
	bool_t Validate_Events(
		const shared_ptr<Engine::CModel>& pModel, const vector<ANIM_EVENT>& events, string& outStatus) const;
	// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Save_Events
	bool_t Events_AreEqual(const vector<ANIM_EVENT>& left, const vector<ANIM_EVENT>& right) const;
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_HitEvents
	void Render_ReloadConfirmation(const shared_ptr<Engine::CModel>& pModel);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	bool_t Load_SkillReference();
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	bool_t Load_ClipMap();
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	bool_t Load_ClipNotify();
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render
	bool_t Load_ClipSeq();
	// 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_ClipSeq
	void Load_ClipCuts();
	// 대표 호출 위치 · Animation_Tool_SkillBindings.cpp의 CAnimation_Tool::Render_SkillBindings (characterClass에 spec->eCharacterClass 전달)
	bool_t Load_SkillBindings(
		const shared_ptr<Engine::CModel>& pModel, LostArk::Shared::CHARACTER_CLASS_ID characterClass);
	// 호출 위치 · Animation_Tool_SkillBindings.cpp의 CAnimation_Tool::Render_SkillBindings
	bool_t Save_SkillBindings(const shared_ptr<Engine::CModel>& pModel, const shared_ptr<CCharacter>& pCharacter);
	// 호출 위치 · Animation_Tool_SkillBindings.cpp의 CAnimation_Tool::Render_SkillBindings (characterClass에 spec->eCharacterClass 전달)
	bool_t Create_SkillBindingDraft(
		const shared_ptr<Engine::CModel>& pModel, LostArk::Shared::CHARACTER_CLASS_ID characterClass);
	// 대표 호출 위치 · Animation_Tool_SkillBindings.cpp의 CAnimation_Tool::Load_SkillBindings
	vector<string> Collect_ClipNames(const shared_ptr<Engine::CModel>& pModel) const;
	// 호출 위치 · Animation_Tool_SkillBindings.cpp의 CAnimation_Tool::Render_SkillBindings (skillId에 definition->iSkillId 전달)
	ANIMATION_SKILL_BINDING* Find_SkillBinding(LostArk::Shared::SKILL_ID skillId);

private:
	// 클립 조회와 프레임 단위 변환
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render (반환값을 isTargetLocked에 저장)
	bool_t Is_AnyDocumentDirty() const;
	/* Milliseconds of clip that play before iIndex in seq, i.e. where that clip
	starts on the whole-cast clock the .skilltiming rows use. */
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_ClipChain (반환값을 iOffsetMs에 저장)
	int32_t Get_ChainOffsetMs(const CLIP_SEQ& seq, int32_t iIndex) const;
	/* Replaces this clip's previously imported events with the original notifies
	of the kinds currently ticked. Returns how many were added. */
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_HitEvents (반환값을 iAdded에 저장)
	int32_t Import_Notifies(const char_t* pClipName, f32_t fTickRate, int32_t& iShapedHits);
	// 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Import_Notifies
	const SKILL_TIMING* Find_ReferenceRow(const char_t* pClipName) const;
	// 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Import_Notifies
	int32_t Count_PrecedingChainHits(const char_t* pClipName) const;
	// 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Count_PrecedingChainHits (rows에 it->second 전달)
	static int32_t Count_DistinctHitNotifies(const vector<NOTIFY_ROW>& rows);
	/* Korean skill name owning the clip, or nullptr when it is unmapped. */
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_Playback
	const CLIP_INFO* Find_ClipInfo(const char_t* pClipName) const;
	/* Selects the named clip in the model, or does nothing if it has no such clip. */
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_SkillReference (clipName에 entry.first 전달)
	void Select_Clip(const shared_ptr<Engine::CModel>& pModel, const string& clipName);
	// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Save_Events
	string Get_EventFilePath() const;
	// 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_SkillReference (반환값을 path에 저장)
	string Get_SkillReferencePath() const;
	// 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_ClipMap (반환값을 path에 저장)
	string Get_ClipMapPath() const;
	// 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_ClipNotify (반환값을 path에 저장)
	string Get_ClipNotifyPath() const;
	// 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Load_ClipSeq (반환값을 path에 저장)
	string Get_ClipSeqPath() const;

	/* Tick rate of the named clip, falling back to DEFAULT_TICK_RATE when the
	clip is unknown or the asset carries no rate. */
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_HitEvents (반환값을 fRate에 저장)
	static f32_t Get_ClipTickRate(const shared_ptr<Engine::CModel>& pModel, const string& clipName);

	// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 CAnimation_Tool::Validate_Events
	static bool_t Is_Window(EVENT_KIND eKind);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_HitEvents
	static const char_t* Kind_Name(EVENT_KIND eKind);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_HitDetail
	static const char_t* Area_Name(int32_t iAreaType);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_HitEvents (iMs에 evt.iStartMs 전달)
	static int32_t Ms_To_Frame(int32_t iMs, f32_t fTickRate);
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_HitEvents (반환값을 iNowMs에 저장)
	static int32_t Frame_To_Ms(int32_t iFrame, f32_t fTickRate);
	/* When the iTickIndex'th hit of evt lands. */
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Get_ActiveTick (반환값을 iTick에 저장)
	static int32_t Get_TickMs(const ANIM_EVENT& evt, int32_t iTickIndex);
	/* Which hit covers iMs, or -1 when the event is not active there. */
	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Render_HitEvents
	static int32_t Get_ActiveTick(const ANIM_EVENT& evt, int32_t iMs);

private:
	// 미리보기 대상과 재생 커서
	bool_t Reject_CompositionPreview(string& strOutStatus, const string& reason);

	// Render에서 모은 대상과 세대를 함께 교체한다. 모델과 보스는 이 프레임 동안만 참조한다.
	struct PREVIEW_TARGET final
	{
		string strResolvedAssetName;
		shared_ptr<CValtan> pResolvedValtanBoss;
		shared_ptr<Engine::CModel> pResolvedModel;
		bool_t bExactValtanPreview = false;
		uint64_t iResolvedTargetGeneration = 0u;
	};

	void Refresh_PreviewTarget(PREVIEW_TARGET& target);
	bool_t Try_StageValtanPreview(PREVIEW_TARGET& target, bool_t isTargetLocked, const char_t* pTargetLockReason);
	static bool_t Is_EventInClipWindow(const ANIMATION_SKILL_BINDING& proposed, const ANIM_EVENT& row);
	bool_t Append_ActionCue(vector<ANIM_EVENT>& candidate, string& status, ANIM_EVENT row);
	void Add_EventAtPlayhead(const char_t* pCurrentName, int32_t iNowMs, EVENT_KIND eKind);
	static void Draw_HitArea(const float4x4_t& Root, const HIT_PARAMS& p, uint32_t iColor);

private:
	// 쿠크 편집 사본의 검증과 교체
	bool_t Commit_KoukuPatternEdit(
		const shared_ptr<Engine::CModel>& pModel,
		KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT&& Candidate,
		const string& strSuccess);

private:
	// 발탄 패널과 선택 상태
	void Render_ArenaPresetButton(const char_t* label, const LostArk::Shared::VALTAN_ARENA_PRESET preset);
	void Select_WorkbenchItem(
		const vector<const VALTAN_PATTERN_VIEW*>& Patterns,
		const VALTAN_PATTERN_VIEW*& pSelected,
		const VALTAN_STAGE_VIEW*& pSelectedStage,
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW* pStage,
		const VALTAN_WORKBENCH_SELECTION_KIND eKind);
	void Render_PatternSave(bool_t& bReloadPatternMasterAfterSave, bool_t bMutationAdmitted);
	void Render_DetailOwnerButton(const char_t* pLabel, const VALTAN_WORKBENCH_DETAIL_OWNER eOwner);

private:
	// 발탄 단계 편집과 세부 항목
	void Render_SemanticSlot(
		const char_t* pSlot,
		const VALTAN_WORKBENCH_DETAIL_OWNER eOwner,
		const string& Meaning,
		const string_view ExactOwner);
	struct VALTAN_STAGE_EDITOR;

private:
	// 패턴 소리 초안 복원
	void Restore_PatternSoundDraft(
		const VALTAN_PATTERN_SOUND_CUE_DOCUMENT& PreviousDraft, bool_t bPreviousDirty, const string& strOutStatus);

private:
	// 발탄 미리보기 상태
	bool_t Reject_PatternMasterReload(string Diagnostic);
	void Report_SoundPreviewFailure(const string& Reason);

private:
	// 문서 비교
	static bool_t Is_SameHit(const HIT_PARAMS& a, const HIT_PARAMS& b);

private:
	// 실행 상태는 기존 생성과 소멸 순서를 유지한다.
	char m_Filter[128]{};
	// UI 스레드에서 Render가 세우고 MainApp의 consume이 지우는 일회성 요청이다.
	bool_t m_bAuthoringInteraction = false;
	bool_t m_bLoop = true;
	bool_t m_bShowHitAreas = true;

private:
	// 발탄 패턴 상태와 미리보기 대상
	VALTAN_PATTERN_TREE_VIEW m_ValtanPatternMasterView;
	VALTAN_PATTERN_VIEW m_ValtanCompositionDraftPreview;
	optional<VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT> m_ValtanCompositionObjectSoundPreview;
	bool_t m_bValtanCompositionDraftPreviewReady = false;
	vector<VALTAN_PATTERN_MASTER_PLAY_ITEM> m_ValtanPatternMasterPlaylist;
	bool_t m_bValtanPatternMasterLoadAttempted = false;
	VALTAN_VIEW_ADMISSION m_eValtanPatternMasterAdmission = VALTAN_VIEW_ADMISSION::UNLOADED;
	bool_t m_bValtanPatternMasterPlaying = false;
	bool_t m_bValtanPatternMasterPaused = false;
	bool_t m_bValtanCompositionLoop = false;
	bool_t m_bShowValtanSourceReferenceWindow = false;
	bool_t m_bShowValtanCustomChainWindow = false;
	vector<CUSTOM_CHAIN_STEP> m_CustomChainSteps;
	vector<CUSTOM_CHAIN_ENTRY> m_CustomChainLibrary;
	bool_t m_bCustomChainLibraryLoadAttempted = false;
	char m_CustomChainFilter[128]{};
	char m_CustomChainId[64]{};
	char m_CustomChainTargetPatternId[64]{};
	char m_CustomChainTargetStageId[64]{};
	string m_strCustomChainStatus;
	/* Create New Pattern is a separate explicit transaction over either the
	   current unsaved steps or one stable saved intake chain. The validated
	   request digest gates Apply so changed fields can never inherit an earlier
	   green result. Request and diagnostic files remain on disk for inspection. */
	int32_t m_iValtanPatternCreateSourceKind = 2;
	int32_t m_iValtanPatternCreateSavedIndex = 0;
	char m_ValtanPatternCreatePatternId[161]{};
	char m_ValtanPatternCreateDisplayName[256]{};
	int32_t m_iValtanPatternCreateAuthoringPhase = 1;
	int32_t m_iValtanPatternCreateTargetPolicy = 0;
	int32_t m_iValtanPatternCreateAimPolicy = 0;
	void* m_hValtanPatternCreateProcess = nullptr;
	std::filesystem::path m_ValtanPatternCreateRequestPath;
	std::filesystem::path m_ValtanPatternCreateDiagnosticPath;
	string m_strValtanPatternCreateStatus;
	string m_strValtanPatternCreateDiagnostic;
	string m_strValtanPatternCreateActiveRequestSha256;
	string m_strValtanPatternCreateValidatedRequestSha256;
	string m_strValtanPatternCreateActivePatternId;
	bool_t m_bValtanPatternCreateExactSourceSelection = false;
	int32_t m_iValtanPatternCreateSourceActionId = -1;
	int32_t m_iValtanPatternCreateSourceSequenceIndex = -1;
	bool_t m_bValtanPatternCreateActiveApply = false;
	bool_t m_bValtanPatternCreateActiveEmpty = false;
	bool_t m_bValtanPatternCreateHasExitCode = false;
	uint32_t m_iValtanPatternCreateExitCode = 0u;
	uint32_t m_iValtanPatternCreateCommandSequence = 0u;
	uint64_t m_iValtanPatternCreateStartedAtMilliseconds = 0u;
	bool_t m_bValtanCompositionPatternCreatedPending = false;
	string m_strValtanCompositionPatternCreatedId;
	/* Preview-only cross-fade between chain steps. CCharacter already blends
	   its clips at 0.12 s; the product Valtan does not blend at all yet, so a
	   sequence judged here reads smoother than the live boss until the boss
	   owner adopts the same value. */
	f32_t m_fPreviewBlendSeconds = 0.12f;
	VALTAN_WORKBENCH_SELECTION_KIND m_eValtanWorkbenchSelection = VALTAN_WORKBENCH_SELECTION_KIND::STAGE;
	VALTAN_WORKBENCH_DETAIL_OWNER m_eValtanWorkbenchDetailOwner = VALTAN_WORKBENCH_DETAIL_OWNER::GAMEPLAY;
	bool_t m_bValtanWorkbenchFocusDetailRequested = false;
	string m_strValtanWorkbenchPatternId;
	string m_strValtanWorkbenchStageId;
	BOSS_PATTERN_ANIMATION_BINDING_DOCUMENT
	m_ValtanPatternAnimationBindingDraft;
	bool_t m_bValtanPatternAnimationBindingLoadAttempted = false;
	bool_t m_bValtanPatternAnimationBindingReady = false;
	bool_t m_bValtanPatternAnimationBindingDirty = false;
	string m_strValtanPatternAnimationBindingBaselineSourceBytes;
	string m_strValtanPatternAnimationBindingStatus;
	string m_strValtanAnimationBindingDetailActionId;
	string m_strValtanAnimationBindingNewClip;
	int32_t m_iValtanPatternMasterSelected = 0;
	size_t m_iValtanPatternMasterItem = 0u;
	f32_t m_fValtanPatternMasterItemElapsedSeconds = 0.f;
	uint32_t m_iValtanPatternMasterDurationMs = 0u;
	VALTAN_PATTERN_PREVIEW_PATH m_eValtanPatternMasterPath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
	string m_strValtanPatternMasterStatus;

	// Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Append_ValtanCombatObjectPreviewSounds에서 Path·bCombatObject 필드에 값을 기록한다.
	// Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Sample_ValtanPatternPreviewSounds에서 fTimelineStartMs·iPlaybackOffsetMs 값을 읽는다.
	struct VALTAN_PREVIEW_SOUND_OCCURRENCE final
	{
		string strOccurrenceId;
		wstring Path;
		f64_t fTimelineStartMs = 0.0;
		uint32_t iDurationMs = 0u;
		uint32_t iPlaybackOffsetMs = 0u;
		uint64_t iHandle = 0u;
		bool_t bAttempted = false;
		bool_t bCombatObject = false;
	};

	vector<VALTAN_PREVIEW_SOUND_OCCURRENCE> m_ValtanPreviewSounds;
	uint64_t m_iValtanPreviewSoundGeneration = 0u;
	f64_t m_fValtanPreviewSoundClockMs = -1.0;
	bool_t m_bValtanPreviewSoundPaused = false;
	string m_strValtanPreviewSoundStatus;
	VALTAN_PATTERN_SOUND_CUE_DOCUMENT m_ValtanPatternSoundCues;
	bool_t m_bValtanPatternSoundCuesReady = false;
	bool_t m_bValtanPatternSoundCuesDirty = false;
	uint64_t m_iValtanPatternSoundDraftGeneration = 0u;
	bool_t m_bValtanPatternSoundRuntimeApplyReady = false;
	LostArk::Shared::GameplayDataRevision m_ValtanPatternSoundRuntimeAppliedRevision{};
	string m_strValtanPatternSoundCueBaselineSourceBytes;
	string m_strValtanPatternSoundCueStatus;
	/* Sound Detail can ask for the same clip window every ImGui frame.  Cache
	   immutable native durations per resolved model instead of walking every
	   animation on each draw; authoring mutations still revalidate on submit. */
	mutable weak_ptr<Engine::CModel> m_ValtanPatternSoundDurationModel;
	mutable unordered_map<string, f32_t> m_ValtanPatternSoundClipDurations;
	string m_strValtanPatternSoundAddClipOccurrenceId;
	string m_strValtanPatternSoundAddEvent;
	uint32_t m_iValtanPatternSoundAddStartMs = 0u;
	VALTAN_PATTERN_SOUND_REPEAT_POLICY m_eValtanPatternSoundAddRepeatPolicy = VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE;
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT m_ValtanPatternShakeCues;
	bool_t m_bValtanPatternShakeCuesReady = false;
	string m_strValtanPatternShakeCueStatus;
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT m_ValtanCombatObjectSoundCues;
	bool_t m_bValtanCombatObjectSoundCuesReady = false;
	bool_t m_bValtanCombatObjectSoundCuesDirty = false;
	string m_strValtanCombatObjectSoundCueStatus;
	bool_t m_hasEffectToolOpenRequest = false;
	string m_strEffectToolOpenPatternId;
	string m_strEffectToolOpenStageId;
	string m_strEffectToolOpenCueOccurrenceId;
	string m_strEffectToolOpenEffectAssetId;
	bool_t m_hasCameraToolOpenRequest = false;
	string m_strCameraToolOpenCueId;
	weak_ptr<Engine::CModel> m_ValtanPatternMasterModel;
	weak_ptr<CValtan> m_ValtanPatternMasterBoss;
	uint64_t m_iValtanPatternMasterTargetGeneration = 0u;
	VALTAN_PATTERN_PREVIEW_DOCUMENT m_ValtanPatternPreviewDocument;
	vector<VALTAN_PATTERN_PREVIEW_PLAY_ITEM> m_ValtanPatternPreviewPlaylist;
	vector<f32_t> m_ValtanPatternPreviewDurations;
	f32_t m_fValtanPatternPreviewTimelineSeconds = 0.f;
	f32_t m_fValtanPatternPreviewDurationSeconds = 0.f;
	bool_t m_bValtanPatternPreviewLoadAttempted = false;
	bool_t m_bValtanPatternPreviewPlaying = false;
	bool_t m_bValtanPatternPreviewPaused = false;
	int32_t m_iValtanPatternPreviewSelected = 0;
	size_t m_iValtanPatternPreviewItem = 0u;
	f32_t m_fValtanPatternPreviewElapsedSeconds = 0.f;
	f32_t m_fValtanPatternPreviewItemDurationSeconds = 0.f;
	f32_t m_fValtanPatternPreviewSpeed = 1.f;
	string m_strValtanPatternPreviewStatus;
	weak_ptr<Engine::CModel> m_ValtanPatternPreviewModel;
	uint64_t m_iValtanPatternPreviewTargetGeneration = 0u;
	char_t m_ValtanPatternFilter[128]{};
	int32_t m_iValtanSequenceSelected = -1;
	bool_t m_bValtanRaidSequencesOnly = false;
	CEncounterPatternReference m_ValtanEncounterReference;
	bool_t m_bValtanEncounterReferenceLoadAttempted = false;
	/* Seconds of finished same-sequence items before the current one, so the
	   encounter stage lookup runs on the whole-pattern clock. */
	f32_t m_fValtanPatternHitTimelineBaseSeconds = 0.f;
	/* Shared with Effect Tool through MainApp. This tool only contributes the
	unsaved Animation document lock to that one preview session. */
	shared_ptr<CCharacterPreviewPanel> m_pPreviewPanel;
	ComPtr<ID3D11Device> m_pPreviewDevice;
	ComPtr<ID3D11DeviceContext> m_pPreviewContext;
	/* Non-owning orchestration endpoints. MainApp creates these before the
	   Workbench and owns all three until Client shutdown. */
	CBalanceTool* m_pBalanceTool = nullptr;
	CValtanBossTool* m_pValtanBossTool = nullptr;
	bool_t m_bResetWorkbenchLayoutRequested = false;
	bool_t m_bValtanDataWorkspaceRequested = false;
	bool_t m_bValtanWorkspaceTabInitialized = false;
	uint64_t m_iValtanAutoPreviewAttemptGeneration = 0u;
	uint64_t m_iValtanAutoPreviewSuccessGeneration = 0u;
	bool_t m_bValtanAutoPreviewSuppressedForServerPlayback = false;

private:
	// 클립별 이벤트와 노티파이 목록
	vector<ANIM_EVENT> m_Events;
	string m_EventSourceBaseline;
	bool_t m_bEventSourceBaselineKnown = false;
	/* Empty until a character resolves; Sync_AssetName fills it from the spec. */
	string m_AssetName;
	string m_Status;
	bool_t m_bDirty = false;
	bool_t m_bReloadConfirmationRequested = false;
	bool_t m_bLoadAttempted = false;
	string m_PendingAssetName;
	int32_t m_iSelectedEvent = -1;

	/* Buffer backing the payload text field of the selected point event. */
	char m_PayloadEdit[128]{};

	vector<SKILL_TIMING> m_SkillRef;
	bool_t m_bRefLoadAttempted = false;
	char m_RefFilter[128]{};
	int32_t m_iRefWireSkillId = 0;
	int32_t m_iRefWireHitIndex = -1;

	map<string, CLIP_INFO> m_ClipMap;
	bool_t m_bClipMapLoadAttempted = false;

	// 클립 이름으로 알림 목록을 찾아 체인 앞부분의 타격 횟수를 계산한다. 한 클립에서 여러 번 발생한 알림을 보존해야 하므로 키 하나에 행 목록 하나를 둔다.
	map<string, vector<NOTIFY_ROW>> m_ClipNotify;
	/* Clip length in seconds, off the .animnotify headers. The game's own value,
	which is what the chain offsets have to be summed from. */
	map<string, f32_t> m_ClipLength;
	bool_t m_bClipNotifyLoadAttempted = false;

	vector<CLIP_SEQ> m_ClipSeqs;
	bool_t m_bClipSeqLoadAttempted = false;
	unordered_map<string, int32_t> m_ClipChainCounts;
	unordered_set<string> m_DuplicateBodyClips;
	bool_t m_bDuplicateScanDone = false;

private:
	// 스킬 바인딩 편집 상태
	ANIMATION_SKILL_BINDING_DOCUMENT m_SkillBindingDocument;
	string m_SkillBindingSourceBaseline;
	bool_t m_bSkillBindingSourceBaselineKnown = false;
	bool_t m_bSkillBindingLoadAttempted = false;
	bool_t m_bSkillBindingDirty = false;
	bool_t m_bSkillBindingReloadConfirmationRequested = false;
	int32_t m_iSelectedSkillBinding = -1;
	int32_t m_iSelectedSkillStage = 0;
	int32_t m_iSelectedSkillClip = 0;
	string m_SkillBindingStatus;

private:
	// 쿠크 동작 미리보기와 선택 상태
	string m_strKoukuSaydonProfileId;
	KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT m_KoukuSaydonActionReference;
	KOUKU_SAYDON_ANIMATION_ACTION_AUTHORED_DOCUMENT m_KoukuSaydonActionAuthored;
	KOUKU_SAYDON_ANIMATION_PATTERN_DOCUMENT m_KoukuSaydonAnimationPatterns;
	bool_t m_bKoukuSaydonActionLoadAttempted = false;
	bool_t m_bKoukuSaydonActionDirty = false;
	bool_t m_bKoukuSaydonPatternDirty = false;
	bool_t m_bKoukuSaydonActionReloadConfirmationRequested = false;
	int32_t m_iSelectedKoukuSaydonAction = -1;
	std::uint32_t m_iRequestedKoukuSaydonSourceActionId = 0u;
	int32_t m_iSelectedKoukuSaydonStage = 0;
	int32_t m_iSelectedKoukuSaydonSlot = 0;
	int32_t m_iSelectedKoukuSaydonActionClip = 0;
	int32_t m_iSelectedKoukuSaydonPattern = -1;
	int32_t m_iSelectedKoukuSaydonPatternClip = 0;
	f32_t m_fKoukuSaydonActionListWidth = 320.f;
	char m_KoukuSaydonActionFilter[128]{};
	char m_KoukuSaydonPatternFilter[128]{};
	string m_strKoukuSaydonActionStatus;
	string m_strKoukuSaydonPatternStatus;
	mutable vector<COMPOSITION_ANIMATION_RESOURCE> m_CompositionAnimationResources;
	mutable bool_t m_bCompositionResourcesReadAttempted = false;
	mutable string m_strCompositionAnimationResourceStatus;
	string m_strPendingCompositionPreviewTargetAssetName;
	// 미리보기 표본은 발생 행과 같은 인덱스의 재생 배율을 함께 읽는다. 패턴이 바뀔 때 두 목록을 같이 비워 이전 발생의 배율이 섞이지 않게 한다.
	vector<KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE> m_KoukuCompositionPreviewRows;
	vector<f32_t> m_KoukuCompositionPreviewScales;
	unique_ptr<CKoukuSaydonPreviewRootMotion> m_KoukuCompositionRootMotion;
	vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> m_KoukuCompositionBlendWindows;
	EFFECT_V2_TARGET m_KoukuCompositionEffectTarget;
	string m_strKoukuCompositionEffectOccurrence;
	f32_t m_fKoukuCompositionEffectSourceSeconds = -1.f;
	weak_ptr<Engine::CModel> m_KoukuScaledPreviewModel;
	f32_t m_fKoukuSaydonPatternPreviewScale = 1.f;
	double m_fKoukuCompositionPreviewClockMs = 0.0;
	std::uint32_t m_iKoukuCompositionPreviewDurationMs = 0u;
	std::uint32_t m_iKoukuCompositionInitialAnimation = 0u;
	f32_t m_fKoukuCompositionInitialTrackTicks = 0.f;
	bool_t m_bKoukuCompositionTimelinePlaying = false;
	vector<KOUKU_SAYDON_ANIMATION_PATTERN_CLIP> m_KoukuSaydonPatternPreviewClips;
	string m_strKoukuSaydonPatternPreviewId;
	string m_strKoukuSaydonPatternPreviewLabel;
	weak_ptr<Engine::CModel> m_KoukuSaydonPatternPreviewModel;
	std::uint64_t m_iKoukuSaydonPatternPreviewTargetGeneration = 0u;
	size_t m_iKoukuSaydonPatternPreviewClip = 0u;
	f32_t m_fKoukuSaydonPatternPreviewElapsedSeconds = 0.f;
	f32_t m_fKoukuSaydonPatternPreviewClipDurationSeconds = 0.f;
	bool_t m_bKoukuSaydonPatternPreviewPlaying = false;
	bool_t m_bKoukuSaydonPatternPreviewPaused = false;
	KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE
	m_PendingKoukuSaydonCompositionAnimationPreview;
	KOUKU_SAYDON_COMPOSITION_PATTERN
	m_PendingKoukuSaydonCompositionPatternPreview;
	bool_t m_bKoukuSaydonCompositionAnimationPreviewPending = false;
	bool_t m_bKoukuSaydonCompositionPatternPreviewPending = false;
	std::uint32_t m_iPendingKoukuCompositionStartClockMs = 0u;
	bool_t m_bPendingKoukuCompositionStartPaused = false;
	/* Which kinds Import_Notifies takes. Effects alone run to a few thousand
	rows, so being able to pull in just hits and cancels matters. */
	bool_t m_bImportKind[ETOI(EVENT_KIND::END)]{};
	/* Reference times run from the skill's first clip, so a mid-cast clip needs
	its own start subtracted before a stamp lands on the right local time. In
	milliseconds, matching both the reference file and ANIM_EVENT. */
	int32_t m_iCastOffsetMs = {};

};

NS_END
