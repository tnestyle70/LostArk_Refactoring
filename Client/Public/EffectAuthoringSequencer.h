#pragma once

#include "Client_StdDefines.h"
#include "CompositionEditing.h"
#include "DataJsonFwd.h"

// 모델·스킬·발탄의 애니메이션과 이펙트·소리·콜라이더·카메라를 함께 편집하고 미리보는 시퀀서 상태와 계약을 정의한다.

#include "EffectRecoveryCamera.h"
#include "BoxDetail.h"
#include "EditorUndoHistory.h"
#include "SequenceCameraEditor.h"
#include "RecoveryCameraAuthoringSession.h"
#include "Animation_Playback.h"
#include "Effect_TimelinePlayback.h"
#include "AnimationTargetService.h"
#include "HitAreaWire.h"
#include "CharacterPreviewPanel.h"
#include "Network/PacketMessages.h"
#include "EffectCompositionModelPreview.h"
#include "EffectDataFormat.h"
#include "ValtanCinematicCameraDocument.h"
#include "CompositionResourceTree.h"
#include "CompositionAnimationResource.h"
#include "SequencerDocument.h"
#include "CompositionWorkbenchTypes.h"
#include "EffectResourceCatalog.h"
#include "EffectV2_Catalog.h"
#include "EffectV2_Runtime.h"
#include "WorldSequencePlayer.h"

NS_BEGIN(Engine)
class CCamera;
NS_END

NS_BEGIN(Client)

struct KOUKU_SAYDON_COMPOSITION_PATTERN;
struct KOUKU_SAYDON_COMPOSITION_BUNDLE;
class CEffectObject;
class CLevel_Development;

struct EFFECT_DOCUMENT_DESC;
class CEffect_Tool;
class CEffectAuthoringV2Pane;
struct ANIMATION_SKILL_BINDING;
struct ANIMATION_EFFECT_CUE;
struct ANIMATION_EFFECT_CUE_DOCUMENT;
struct CHARACTER_ACTION_COMBAT_ROW;
struct VALTAN_CLIP_OCCURRENCE_VIEW;
struct VALTAN_PRODUCT_EFFECT_CUE_VIEW;
enum class VALTAN_PATTERN_EFFECT_SCALE_POLICY : uint8_t;

// 편집 시계는 하나다. 각 리소스 소유자는 고유 코덱과 개별
// occurrence의 준비를 담당하고 어댑터는 재생 수명과 샘플링을 관리한다.
class CEffectAuthoringSequencer final : public ISequencerDocument,
										public IBoxDetailSource,
										private ISequenceCameraSource
{
public:
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Set_AuthoringPlayer
	void Set_Player(CKoukuSaydonPresentationPlayer* player);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Set_AuthoringCamera
	void Set_Camera(const shared_ptr<Engine::CCamera>& camera);
	// V2 편집 창이 열려 있을 때만 저장 전 초안을 먼저 조회한다.
	void Set_V2Pane(CEffectAuthoringV2Pane& pane);

	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Resolve_AuthoringSourceAnchors
	bool Resolve_KoukuSourceAnchors(
		const EFFECT_DOCUMENT_DESC& document,
		const float4x4_t& root,
		float seconds,
		unordered_map<string, float4x4_t>& anchors,
		string& error) const;

	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render
	// Render_BoxDetail에 true를 인자로 전달한다.
	void Render_WorkbenchDetail();

	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render
	void Render_WorkbenchResources(bool showEffectTree = false)
	{
		Render_CompositionResources(true, showEffectTree);
	}

	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Has_Draft
	// m_Dirty, m_RecoveryCameraSession.Is_Dirty()가 참인 조건이 하나라도 맞으면 true다.
	bool Is_Dirty() const
	{
		return m_Dirty || m_RecoveryCameraSession.Is_Dirty();
	}

	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Preview
	bool Ensure_RecoveryCameraSaved(string& status);
	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Select
	bool Open_CharacterModelSequence(const string& sequenceId, bool loadSaved = true);
	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Save_Product
	// staged의 값을 출력 참조 binding로 옮긴다.
	bool Export_CharacterModelAction(
		ANIMATION_SKILL_BINDING& binding,
		ANIMATION_EFFECT_CUE_DOCUMENT& cues,
		const string& soundOwner,
		string& status,
		bool presentationOnly = false);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Append_CharacterAnimation
	bool Can_AppendCharacterAnimation(
		const COMPOSITION_ANIMATION_RESOURCE& resource, bool replace, string& status) const;
	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Insert_CompositionTransfer
	bool Append_CharacterAnimation(const COMPOSITION_ANIMATION_RESOURCE& resource, bool replace, string& status);
	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render
	bool Rebind_CharacterModel(string& status);
	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer (command에 COMPOSITION_EDIT_COMMAND::COPY 전달)
	// 각 시퀀서가 자신의 편집본과 저장 기준을 유지한다. 다른 도구에 열린 Effect 원본은 건드리지 않는다.
	bool Can_Undo() const;
	bool Can_Redo() const;
	bool Undo();
	bool Redo();
	bool Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION action, string& status);
	bool Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND command, string& status) override;
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Insert_CompositionTransfer
	bool Insert_CompositionTransfer(const COMPOSITION_TRANSFER& transfer, string& status) override;

	bool Can_AppendCompositionAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE& resource, bool replace, string& status) const override
	{
		return Can_AppendCharacterAnimation(resource, replace, status);
	}

	bool Append_CompositionAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE& resource, bool replace, string& status) override
	{
		return Append_CharacterAnimation(resource, replace, status);
	}

	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render
	// callback의 내용을 m_WorkbenchSave로 이동해 보관한다.
	void Set_WorkbenchSaveCallback(function<bool()> callback);

	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Save_Composition
	// Save_Sequence에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Save_WorkbenchSequence();

	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Begin_WorkbenchFrame
	// 모델 자원 목록의 세대 번호를 무효화해 다음 조회에서 최신 리소스를 다시 수집하도록 한다.
	void Refresh_ModelResources();

	// 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Configure_AuthoringWorkspace
	// enabled 값을 m_AnimationResourcePreviewEnabled에 보관한다.
	void Set_AnimationResourcePreviewEnabled(bool enabled);

	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Update_AllEffects_RefreshCategory
	// false 값을 m_ResourcesLoaded에 기록한다.
	void Refresh_AnimationResources();

	// 호출 위치 · Effect_Tool_AllEffects.cpp의 CEffect_Tool::Render_AllEffects_World
	void Render_WorldAnimationResources(const string& search);
	void Render_CameraResources();
	// Boss Resources는 저장 sequence를 차용하지 않고 원본 camera의 임시 재생만 요청한다.
	// 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Preview_RecoveryCamera (반환값을 ready에 저장)
	bool Preview_CameraSource(const string& effectId, const string& cameraId, const float4x4_t& root);

	// 대표 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
	void Render_ModelView(); // 기존 Model View 창 안에 그릴 내용이다.
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_AuthoringResourceTree
	void Render_PreviewPlacementControls();
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Update_AuthoringPlacementInput
	bool Update_PreviewPlacementInput(bool active);
	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Render
	void Render_Sequencer(
		const char* title = "Sequencer##EffectAuthoring",
		bool integratedEffectWorkspace = false,
		bool embedded = false); // 기존 Effect Tool에서 이 패널을 호출한다.
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Update_AuthoringWorkspace
	void Update(float dt, bool active);
	// 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Prepare_RecoveryPreviewTarget
	bool Select_CharacterSkill(const string& asset, uint32_t skillId, optional<uint32_t> stageIndex = nullopt);
	// 대표 호출 위치 · CharacterModelWorkbench.cpp의 CCharacterModelWorkbench::Select
	// externalOwnerCues의 Cues 값을 입력으로 사용한다.
	bool Stage_CharacterAction(
		const string& asset,
		const ANIMATION_SKILL_BINDING& binding,
		const ANIMATION_EFFECT_CUE_DOCUMENT& cues,
		const vector<CHARACTER_ACTION_COMBAT_ROW>& combat,
		optional<uint32_t> stageIndex = nullopt,
		const string& soundOwner = {},
		const ANIMATION_EFFECT_CUE_DOCUMENT* externalOwnerCues = nullptr);

	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Timeline
	// 애니메이션과 카메라 리소스 미리보기 목록이 모두 비었을 때만 시퀀서 충돌체 오버레이를 그린다.
	void Render_PreviewOverlays();

	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PlayRecoveryEffect
	// DurationMs에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint32_t Preview_DurationMs() const
	{
		return DurationMs();
	}

	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PreviewElementsTimeline (assetId에 key.strStableId 전달)
	// Select_SceneEffectTarget에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Select_KoukuEffect(
		const string& assetId,
		bool requiresSourceModel,
		bool reusePlayerAnchor = false,
		const EFFECT_DOCUMENT_DESC* sourceDocument = nullptr,
		optional<uint32_t> previewDurationMs = nullopt,
		uint32_t modelStartMs = 0u,
		bool loopEffectToDuration = false);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Preview
	bool Select_WorldEffect(const string& assetId, bool reusePlayerAnchor = false);
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_OpenEffectTimeline (assetId에 key.strStableId 전달)
	bool Select_ValtanEffect(const string& assetId, const vector<VALTAN_CLIP_OCCURRENCE_VIEW>& clips);
	// Open Editor는 저장된 행을 정지 상태로 연다. Effect GPU/카메라 재생은 명시 Play가 소유한다.
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateDocument
	bool Can_OpenEffectTimeline(const EFFECT_RESOURCE_KEY& key);

	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_OpenEffectTimeline
	// m_Dirty, Has_PendingBoxEdit(), m_RecoveryCameraSession.Is_Dirty()가 참인 조건이 하나라도 맞으면 true다.
	bool Has_EffectTimelineEdits() const
	{
		return m_Dirty || Has_PendingBoxEdit() || m_RecoveryCameraSession.Is_Dirty();
	}

	// 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_OpenEffectTimeline
	bool Open_RecoveryTimeline(const EFFECT_RESOURCE_KEY& key, bool* savedSequenceFound = nullptr);
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateDocument
	bool Initialize_EffectTimeline(const EFFECT_RESOURCE_KEY& key, uint32_t durationMs, bool preparedTarget);
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PlayUnifiedEffect
	bool Has_RecoveryTimeline(const EFFECT_RESOURCE_KEY& key, bool savedOnly = false) const;
	// 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PlayRecoveryEffect
	bool Restart_RecoveryTimeline(const EFFECT_RESOURCE_KEY& key);

	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	// m_EditorTimelineSourceError에 원소가 있으면 true를 반환한다.
	bool Has_EffectTimelineSourceError() const
	{
		return !m_EditorTimelineSourceError.empty();
	}

	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_OpenValtanStandaloneEffect (error에 m_Preview.strStatus 전달)
	// 현재 복구 타임라인 키와 일치하는 경우에만 입력된 원본 오류를 해당 타임라인에 기록한다.
	void Set_EffectTimelineSourceError(const EFFECT_RESOURCE_KEY& key, const string& error);

	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_OpenEffectTimeline
	bool Set_WorldEffectTimelineOccurrence(
		const EFFECT_RESOURCE_KEY& key, uint32_t startMs, uint32_t naturalSourceDurationMs, const float4x4_t& world);
	// 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_OpenEffectTimeline (clipOffsetMs에 owner.iOwningClipTimelineOffsetMs 전달)
	bool Set_ValtanEffectTimelineOccurrence(
		const EFFECT_RESOURCE_KEY& key,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue,
		const VALTAN_CLIP_OCCURRENCE_VIEW& clip,
		uint32_t clipOffsetMs,
		uint32_t stageOffsetMs,
		uint32_t naturalSourceDurationMs);
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PlayRecoveryEffect
	bool Preview(const EFFECT_RESOURCE_KEY& key, uint32_t durationMs = 3000u);
	// 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PreviewElementsTimeline
	// Preview_Elements에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Preview_Element(
		const EFFECT_RESOURCE_KEY& key,
		const string& elementId,
		const string& label,
		uint32_t durationMs,
		uint32_t focusMs);
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Try_PreviewElementsTimeline
	bool Preview_Elements(
		const EFFECT_RESOURCE_KEY& key,
		const vector<string>& elementIds,
		const string& label,
		uint32_t durationMs,
		uint32_t focusMs,
		bool loop);
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Render_AuthoringCommands
	bool Append(const EFFECT_RESOURCE_KEY& key, uint32_t durationMs = 3000u, bool screenPost = false);
	// 새 문서는 Element가 없어도 timeline 위치를 먼저 소유한다. 저장 전에는 문서 저장을 요구한다.
	bool Append_DraftEffect(const EFFECT_RESOURCE_KEY& key);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Append_DraftEffect
	bool Can_AppendDraftEffect();
	// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CommitDocument
	bool Uses_DraftEffect(const EFFECT_RESOURCE_KEY& key) const;
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Seek
	bool Play(bool paused = false);

	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	// 편집 중인 타임라인이 활성일 때 다음 재생 델타를 한 번 건너뛰게 하여 작업 전후의 재생 위치를 보존한다.
	void Preserve_ClockDuringAuthoring();

	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	bool Uses_Resource(const EFFECT_RESOURCE_KEY& key) const;
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	bool Refresh_Effects(const EFFECT_RESOURCE_KEY* key = nullptr, const vector<string>* availableElementIds = nullptr);
	// 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Try_SetDocumentBloomIntensity
	bool Set_BloomIntensity(const EFFECT_RESOURCE_KEY& key, float value, string& error);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Prepare_Preview
	bool Seek(uint32_t clockMs);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Timeline
	void Pause(bool paused);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Deactivate
	void Stop();

	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	// 현재 m_Active 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Active() const
	{
		return m_Active;
	}

	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateDocument
	// 임시 미리보기 상태에 선택된 요소 ID가 있어 요소 단위 미리보기를 하는지 판정한다.
	bool Is_ElementPreview() const
	{
		return m_Transient && !m_Transient->previewElementIds.empty();
	}

	// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ModelViewWindow
	// 시퀀서가 활성이고 카메라 리소스 미리보기가 없으며 모델 시퀀스나 애니메이션 리소스가 있으면 모델의 재생 시간을 직접 진행한다.
	bool Owns_ModelClock() const
	{
		return m_Active && s_pModelClockOwner == this;
	}

	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Transport
	// 현재 m_Paused 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Paused() const
	{
		return m_Paused;
	}

	// 호출 위치 · Effect_Tool.cpp의 CEffect_Tool::Resolve_AuthoringSourceAnchors (assetId에 found->second->strEffectAssetId 전달)
	// 현재 미리보기가 지정 assetId의 발탄 원본 효과를 사용하고 있는지 대조한다.
	bool Is_ValtanSourcePreview(const string& assetId) const
	{
		return m_ValtanEffectPreview && m_ValtanEffectPreview->assetId == assetId;
	}

	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Consume_AuthoringInteraction
	bool Consume_InteractionRequest();
	// 대표 호출 위치 · Effect_Tool_Workspace.cpp의 CEffect_Tool::Consume_WorldMotionRequest
	bool Consume_WorldMotionRequest(COMPOSITION_ANIMATION_RESOURCE& resource);

	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAuthoringPreviewSession::Preview_RecoveryCamera(AuthoringPreviewSession.cpp)
	const string& Status() const
	{
		return m_Status;
	}

	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	// m_ClockMs에서 얻은 값을 std::uint32_t 형으로 변환해 반환한다.
	uint32_t ClockMs() const
	{
		return static_cast<uint32_t>(m_ClockMs);
	}

private:
	// 재생할 원본 클립과 캐릭터의 월드 기준점을 확인한다.
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Render_ModelView (name에 sequence.label 전달)
	static const char* Label(const string& name, const string& id);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Resolve_ScenePreviewPlacement
	static bool Capture_ScenePlayerPreviewRoot(float4x4_t& root, string& error);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Save_Sequence (kind에 row.key.eOwnerKind 전달)
	static const char* Owner_Key(const EFFECT_RESOURCE_OWNER_KIND kind);

	// 카메라 소유권과 투영·모델 상대 포즈 변환을 미리보기 경로에서 처리한다.
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Sample_Camera
	static uint64_t Camera_Owner(const void* sampler);
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Capture_CameraKey (eye에 pose.vEye 전달)
	static bool Camera_ValidUp(const float3_t& eye, const float3_t& target, const float3_t& up);
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Capture_CameraKey (fov에 pose.fFovYDegrees 전달)
	static bool Camera_ConvertFov(float& fov, const float aspect, const bool toHorizontal);
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Capture_CameraKey
	static bool Camera_CurrentAspect(float& aspect);
	// 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Render_RecoveryCameraTool 내부 람다
	static bool Camera_ToModelPose(const float4x4_t& root, VALTAN_CINEMATIC_CAMERA_POSE& pose, string& status);

	// 트랙의 저장 ID로 선택한 행을 찾고 편집 좌표를 확인한다.
	// 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Apply_EffectRow (value에 value.offset 전달)
	static bool FinitePosition(const float3_t& value);
	// V1과 V2의 독립 시퀀스가 하나의 모델을 샘플링한다. UI 스레드에서만 빌리고 Stop에서 해제한다.
	inline static CEffectAuthoringSequencer* s_pModelClockOwner = nullptr;
	static const uint32_t MAX_SEQUENCE_MS;
	static constexpr size_t MAX_TRACK_ROWS = 256u;
	static constexpr const char* RESOURCE_TABS[] = {
		"Animation", "Effect", "Collider", "Sound", "Camera", "Screen Post"};

	// 직접 호출 위치 · CEffectAuthoringSequencer::Apply_AnimationRow(EffectAuthoringSequencer_Timeline.cpp), CEffectAuthoringSequencer::Apply_ColliderRow(EffectAuthoringSequencer_Timeline.cpp), CEffectAuthoringSequencer::Apply_EffectRow(EffectAuthoringSequencer_Timeline.cpp).
	template <class Rows> static auto Find_TimelineRow(Rows& rows, const string& id)
	{
		// 서로 다른 트랙 행이 공유하는 키는 id다. 검색하는 동안 입력 id를 빌린다.
		using ROW = typename Rows::value_type;
		return std::ranges::find(rows, id, &ROW::id);
	}

	// 저작한 사운드와 Collider 값을 검증하고 월드 미리보기 단위로 변환한다.
	// 대표 호출 위치 · EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Collider_Resource
	static bool Presentation_Text(const string& text, size_t maximum, bool empty = false);
	// 대표 호출 위치 · EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Collider_Resource (duration에 resource.iDurationMs 전달)
	static bool Presentation_Time(uint32_t start, uint32_t duration);
	// 호출 위치 · EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Validate_ColliderRows (value에 row.offset 전달)
	static bool Presentation_Vector(const float3_t& value, float minimum, float maximum);
	// 대표 호출 위치 · EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Append_Sound (반환값을 path에 저장)
	static std::filesystem::path Sound_Path(const string& assetId);
	// 호출 위치 · EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Validate_ColliderRows
	static bool Collider_Resource(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource);
	// 호출 위치 · EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Render_Colliders
	static HIT_AREA_SHAPE Collider_Wire(
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource, const float3_t& scale);

	// Resources 목록의 카테고리와 검색, Box Detail 위젯을 구성한다.
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_CameraResources
	static void RenderResourceOperationStatus(const string& status);
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Refresh_CompositionResourceInventory
	static string ResourcePathUtf8(const std::filesystem::path& path);
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_WorldAnimationResources (text에 row.label 전달)
	static bool ResourceMatches(const string& text, const string& query);
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Rebuild_CompositionResourceTrees
	static vector<string> ResourceSegments(const string& category);
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Refresh_CompositionResourceInventory (assetId에 source.strAssetId 전달)
	static string SavedEffectCategory(const string& assetId, const vector<string>& categoryPath);
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Refresh_CompositionResourceInventory
	static bool ReadColliderDefinitions(vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE>& rows, string& error);
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail_Sound
	static bool DetailMs(const char* label, uint32_t& value, bool& commit, const int minimum = 0);
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail_Effect
	static bool DetailVector(
		const char* label, float3_t& value, bool& commit, const float minimum = 0.f, const float maximum = 0.f);

	enum class TRACK_KIND
	{
		ANIMATION,
		EFFECT,
		COLLIDER,
		SOUND,
		CAMERA,
		SCREEN_POST
	};

	using CLIP = CAnimation_Playback::CLIP;

	// 잘라낸 원본 구간에서 큐가 속하는지 확인하고 편집기의 상대 시각을 구한다.
	struct CLIP_SOURCE_TIME final
	{
		bool Contains(uint32_t timeMs) const
		{
			return startMs <= timeMs && timeMs < endMs;
		}

		uint32_t Local_Milliseconds(uint32_t timeMs) const
		{
			return static_cast<uint32_t>((timeMs - startMs) / playRate);
		}
		uint32_t startMs;
		uint32_t endMs;
		float playRate;
	};

	// EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Reload_ModelSequences에서 error·id 필드에 값을 기록한다.
	// EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Reload_ModelSequences에서 clips·durationMs 값을 읽는다.
	struct MODEL_SEQUENCE final
	{
		string id, label, error;
		vector<CLIP> clips;
		uint32_t durationMs = 0u;
		uint32_t skillId = 0u; // 미리보기 스탠스를 조회할 제품 측의 읽기 전용 소유자다.
	};

	using V1_ANCHOR_HISTORY = CEffect_TimelinePlayback::ANCHOR_HISTORY;

	// EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Authoring_EffectRow에서 anchorSlotId·bloomIntensityOverride 필드에 값을 기록한다.
	// EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Authoring_EffectRow에서 anchorSlotId·bloomIntensityOverride 값을 읽는다.
	struct EFFECT_ROW final
	{
		string id;
		EFFECT_RESOURCE_KEY key;
		// 문서를 임시로 투영한 값이다. 저장되는 시퀀스 occurrence에 넣지 않는다.
		vector<string> previewElementIds;
		string previewElementLabel;
		uint32_t previewStartMs = 0u;
		bool previewLoop = false;
		string anchorSlotId = "root";
		uint32_t startMs = 0u, durationMs = 3000u;
		float3_t offset{}, rotation{};
		float3_t scale{1.f, 1.f, 1.f};
		bool worldAnchor = false;
		bool muted = false;
		bool screenPost = false;
		bool draftDocument = false; // 메모리에서 만든 V1 문서 참조. sequence JSON에는 기록하지 않는다.
		// 제품 큐를 화면에 투영한 값이며 실제 소유자는 animevents다.
		bool productNaturalDuration = false, productSnapshot = false, productActionFacing = false;
		bool productExternalOwner =
			false; // 탈것 수명을 화면에 투영한다. 시퀀스를 저장할 때 스킬 큐 소유자의 값을 덮지 않는다.
		optional<uint32_t> productStopDuration;
		optional<float4x4_t> productSpawnPivot, productSpawnOwner;
		float productFacingDegrees = 0.f;
		// Valtan cue의 원본 시간과 owner scale 정책을 occurrence 저장/재생까지 유지한다.
		float productSourcePlayRate = 1.f;
		uint32_t productSourceOffsetMs = 0u;
		optional<VALTAN_PATTERN_EFFECT_SCALE_POLICY> productScalePolicy;
		float3_t productWorldScale{1.f, 1.f, 1.f};
		shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT> snapshot;
		shared_ptr<CEffectObject> v1;
		// 저장하지 않은 문서의 스칼라 값은 재생 시작이 지연되거나 Play·Stop으로 다시 준비해도 유지한다.
		optional<float> bloomIntensityOverride;
		uint32_t v2 = 0u;
		shared_ptr<EFFECT_V2_PIVOT_HISTORY> history;
		shared_ptr<V1_ANCHOR_HISTORY> anchorHistory;
		float recordedAge = -1.f;
		CEffect_TimelinePlayback playback;
		float4x4_t recordedRoot{};
	};

	using CAMERA_ROW = EFFECT_CAMERA_ROW;

	// EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Append_Sound에서 assetId·durationMs 필드에 값을 기록한다.
	// EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Sample_Sounds에서 id·sampledAge 값을 읽는다.
	struct SOUND_ROW final
	{
		string id, label, assetId;
		uint32_t startMs = 0u, durationMs = 3000u, sourceStartMs = 0u;
		float volume = 1.f;
		bool muted = false;
		uint64_t handle = 0u;
		int64_t sampledAge = -1;
	};

	// EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Append_Collider에서 anchorSlotId·durationMs 필드에 값을 기록한다.
	// EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Render_Colliders에서 anchorSlotId·id 값을 읽는다.
	struct COLLIDER_ROW final
	{
		string id, label;
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE resource;
		uint32_t startMs = 0u, durationMs = 1000u;
		float3_t offset{}, rotation{}, scale{1.f, 1.f, 1.f};
		string anchorSlotId = "root";
		bool muted = false, debugRender = true;
		optional<HIT_AREA_SHAPE> productShape;
	};

	// 편집 명령의 양 끝에서 얻은 값이다. 채널·모델·GPU 인스턴스와 저장 파일의 기준 버전은 포함하지 않는다.
	struct TIMELINE_HISTORY_STATE final
	{
		string document, modelAsset, sequence, koukuId, sourceEffect, anchor, anchorSlot, explicitPattern;
		vector<CLIP> animations;
		vector<EFFECT_ROW> effects;
		vector<SOUND_ROW> sounds;
		vector<COLLIDER_ROW> colliders;
		vector<CAMERA_ROW> cameras;
		float4x4_t worldRoot{};
		uint32_t skillId = 0u;
		string selectedRow;
		TRACK_KIND selectedTrack = TRACK_KIND::EFFECT;
		bool customAnimation = false, useKouku = false, bundle = false, modelRoot = false;
	};

	using HISTORY_STATE = shared_ptr<const TIMELINE_HISTORY_STATE>;

	// Append가 내부에서 임시 행까지 편집해도 가장 바깥의 사용자 명령이 이력 한 건을 확정한다.
	class TIMELINE_EDIT final
	{
	public:
		TIMELINE_EDIT& operator=(const TIMELINE_EDIT&) = delete;

	private:
		CEffectAuthoringSequencer& m_Owner;
		bool m_Outer;

	public:
		explicit TIMELINE_EDIT(CEffectAuthoringSequencer& owner)
			: m_Owner(owner), m_Outer(!owner.m_TimelineHistory.Is_Pending())
		{
			if (m_Outer)
			{
				owner.Begin_TimelineEdit();
			}
		}
		~TIMELINE_EDIT()
		{
			if (m_Outer)
			{
				m_Owner.Finish_TimelineEdit();
			}
		}
		TIMELINE_EDIT(const TIMELINE_EDIT&) = delete;
	};

	HISTORY_STATE Capture_TimelineHistory() const;
	void Begin_TimelineEdit();
	void Finish_TimelineEdit();
	void Reset_TimelineHistory();
	bool Restore_TimelineHistory(const HISTORY_STATE& state, const HISTORY_STATE& expected);
	string Serialize_Sequence() const;
	CEditorUndoHistory<HISTORY_STATE> m_TimelineHistory{12u};
	optional<string> m_CleanTimelineDocument;

	// EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Capture_CompositionSelection에서 animation·asset 필드에 값을 기록한다.
	// EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Insert_CompositionTransfer에서 animation·camera 값을 읽는다.
	struct ROW_TRANSFER final : COMPOSITION_EFFECT_TRANSFER
	{
		// 캐릭터 시퀀서의 발생 행 전송 자료에 character.occurrence.v1 타입을 부여한다.
		// 가상 호출 경로 · COMPOSITION_EFFECT_TRANSFER::Type(CompositionEditing.h), COMPOSITION_TRANSFER_SNAPSHOT::Type(CompositionEditing.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
		string_view Type() const noexcept override
		{
			return "character.occurrence.v1";
		}
		TRACK_KIND kind = TRACK_KIND::EFFECT;
		string asset;
		CLIP animation;
		EFFECT_ROW effect;
		SOUND_ROW sound;
		COLLIDER_ROW collider;
		CAMERA_ROW camera;
	};

	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Insert_CompositionTransfer (source에 native->effect 전달)
	static EFFECT_ROW Authoring_EffectRow(const EFFECT_ROW& source);
	static CEffect_TimelinePlayback::SOURCE_TIMING Read_SourceTiming(const EFFECT_ROW& row);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Save_Sequence
	static void Write_ProductOccurrencePolicy(std::ostream& out, const EFFECT_ROW& row);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
	static bool Read_ProductOccurrencePolicy(const DATA_JSON_VALUE& value, EFFECT_ROW& row, string& error);
	// 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Execute_CompositionEdit 내부 람다
	COMPOSITION_TRANSFER Capture_CompositionSelection(string& status);
	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Duplicate_SelectedRow
	struct TIMELINE_BOX;
	static void Add_TimelineBox(
		array<vector<TIMELINE_BOX>, 13>& lanes,
		bool embedded,
		TRACK_KIND kind,
		const string& id,
		const string& label,
		uint32_t start,
		uint32_t duration,
		bool muted,
		bool editable = true,
		const string* resourceLabel = nullptr,
		bool effectPreview = false);
	bool Reject_EffectRows(vector<EFFECT_ROW>& rows, string& status, const string& reason);
	bool Insert_EffectRows(vector<EFFECT_ROW> rows, string& status);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Can_AppendDraftEffect
	bool Has_PendingBoxEdit() const;

	// 이 UI 인스턴스만 소유하는 표시 배치 입력이다. 원본/BOX 포인터를 보관하지 않아
	// Stop, 로드, vector 재할당 뒤에도 다음 프레임의 실제 입력과 안전하게 대조한다.
	// EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer에서 duration·id 값을 읽는다.
	struct TIMELINE_LAYOUT_INPUT final
	{
		string id;
		uint32_t start = 0u, duration = 0u;
	};

	// EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer에서 minimumBoxMs·rowCount 필드에 값을 기록한다.
	// EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer에서 minimumBoxMs·valid 값을 읽는다.
	struct TIMELINE_LANE_LAYOUT final
	{
		vector<TIMELINE_LAYOUT_INPUT> inputs;
		vector<size_t> displayRows;
		double minimumBoxMs = 0.;
		size_t rowCount = 1u;
		bool valid = false;
	};

	// EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Refresh_CompositionResourceInventory에서 animation·cameraEffectId 필드에 값을 기록한다.
	// EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_CompositionResources에서 durationMs·id 값을 읽는다.
	struct RESOURCE_ENTRY final
	{
		TRACK_KIND kind = TRACK_KIND::EFFECT;
		string id, label, category, status;
		EFFECT_RESOURCE_KEY key;
		uint32_t durationMs = 3000u;
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE collider;
		COMPOSITION_ANIMATION_RESOURCE animation;
		// 원본 camera owner는 stable ID로 보존하고 실제 키는 Preview/Append 시 다시 읽는다.
		string cameraEffectId, cameraSourceId;
		bool loadedModelSupplement = false;
	};

	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	bool Validate_AnimationRows(const vector<CLIP>& rows);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	bool Validate_SoundRows(const vector<SOUND_ROW>& rows);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	bool Validate_ColliderRows(const vector<COLLIDER_ROW>& rows);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
	bool Parse_AdditionalRows(
		const DATA_JSON_VALUE& document,
		uint32_t version,
		vector<CLIP>& animations,
		bool& customAnimation,
		vector<SOUND_ROW>& sounds,
		vector<COLLIDER_ROW>& colliders);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Save_Sequence
	void Write_AdditionalRows(std::ostream& out) const;
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Append_CharacterAnimation (clipName에 resource.strRuntimeClip 전달)
	bool Append_Animation(const string& clipName, bool atEnd = false);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Append_Animation
	bool Refresh_AnimationTiming();
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Append
	bool Commit_TransientPreview();
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_CompositionResources (assetId에 selected->id 전달)
	bool Append_Sound(const string& assetId, uint32_t durationMs);
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_CompositionResources (resource에 selected->collider 전달)
	bool Append_Collider(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	bool Sample_Sounds(bool forceSeek = false);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Stop
	void Stop_Sounds();
	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer
	void Render_Colliders();
	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer
	void Render_CompositionResources(bool embedded = false, bool showEffectTree = false);
	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer
	void Render_BoxDetail(bool embedded = false);
	// 새 목록에 오류가 난 트랙만 이전 항목을 유지한다.
	void Preserve_Resources(
		TRACK_KIND kind, const string& error, vector<RESOURCE_ENTRY>& staged, string& problems) const;
	static string Join_ResourceCategory(const vector<string>& segments);
	static bool Compare_ResourceEntries(const RESOURCE_ENTRY& left, const RESOURCE_ENTRY& right);
	static bool Compare_AnimationCategories(
		const COMPOSITION_RESOURCE_TREE_NODE& left, const COMPOSITION_RESOURCE_TREE_NODE& right);
	static bool Matches_Resource(const RESOURCE_ENTRY& row, const string& query, const vector<string>& category = {});
	size_t Find_ResourceIndex(TRACK_KIND kind, const string& id, bool worldAnimationOnly) const;
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_CameraResources
	bool Refresh_CompositionResourceInventory();
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_CompositionResources
	void Refresh_LoadedModelAnimationResources();
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_CompositionResources (resource에 selected->animation 전달)
	void Render_AnimationResourceActions(const COMPOSITION_ANIMATION_RESOURCE& resource);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Preview_AnimationResource
	bool Load_AnimationResource(const COMPOSITION_ANIMATION_RESOURCE& resource);
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_AnimationResourceActions
	bool Preview_AnimationResource(const COMPOSITION_ANIMATION_RESOURCE& resource);
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_CameraResources
	void Rebuild_CompositionResourceTrees();
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_CameraResources (반환값을 selected에 저장)
	const RESOURCE_ENTRY* Selected_CompositionResource(TRACK_KIND kind, bool worldAnimationOnly = false);
	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer
	SEQUENCER_BOX_VIEW<TRACK_KIND> Read_SelectedBox() const noexcept;
	// 대표 호출 위치 · EffectAuthoringSequencer_Presentation.cpp의 CEffectAuthoringSequencer::Append_Sound (kind에 TRACK_KIND::SOUND 전달)
	void Select_TimelineRow(TRACK_KIND kind, const string& id);
	// 재생 전용 행의 상세를 열되, Stop 후 돌아갈 저작 행과 미적용 값은 보관한다.
	void Select_EffectPreviewBox() noexcept;
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Update_BoxDetail_Apply (row에 draft.animation 전달)
	bool Apply_AnimationRow(const CLIP& row);
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Update_BoxDetail_Apply (row에 draft.effect 전달)
	bool Apply_EffectRow(const EFFECT_ROW& row);
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Update_BoxDetail_Apply (row에 draft.sound 전달)
	bool Apply_SoundRow(const SOUND_ROW& row);
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Update_BoxDetail_Apply (row에 draft.collider 전달)
	bool Apply_ColliderRow(const COLLIDER_ROW& row);
	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer
	bool Remove_SelectedRow();
	// 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Execute_CompositionEdit 내부 람다 (반환값을 changed에 저장)
	bool Duplicate_SelectedRow();
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	// CEffectRecoveryCamera::Validate에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Validate_CameraRows(const vector<CAMERA_ROW>& rows);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Load_Sequence
	// CEffectRecoveryCamera::Parse에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Parse_CameraRows(const DATA_JSON_VALUE& document, bool required, vector<CAMERA_ROW>& rows);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Save_Sequence
	void Write_CameraRows(std::ostream& out) const;
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Preview
	// staged의 값을 출력 참조 rows로 옮긴다.
	bool Read_RecoveryCameras(const EFFECT_RESOURCE_KEY& key, vector<CAMERA_ROW>& rows, vector<CLIP>& animations);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	bool Sample_Camera(uint32_t clockMs, const float4x4_t& root, const vector<CAMERA_ROW>* overrideRows = nullptr);
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Capture_CameraKey
	bool Sort_CameraKeys(CAMERA_ROW& row);
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Render_CameraEditor
	bool Capture_CameraKey(CAMERA_ROW& row, uint32_t time);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Stop
	void Release_Camera();
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Append_CameraResource
	bool Resolve_CameraResource(const RESOURCE_ENTRY& resource, CAMERA_ROW& row);
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Preview_CameraSource
	bool Preview_CameraResource(const RESOURCE_ENTRY& resource, const float4x4_t* rootOverride = nullptr);
	// 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Render_CameraResourceActions
	bool Append_CameraResource(const RESOURCE_ENTRY& resource);
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_CameraResources
	void Render_CameraResourceActions(const RESOURCE_ENTRY& resource);
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail_Selection
	void Render_CameraEditor();
	// 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer
	void Render_RecoveryCameraTool();
	// 대표 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Draw_CameraRows
	bool Open_RecoveryCameraTool(const CAMERA_ROW& row);
	// 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Render_RecoveryCameraTool 내부 람다
	bool Refresh_RecoveryCameraDraft();
	void Draw_CameraRows(float labels, float rowHeight, float width);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Render_ModelView
	bool Reload_ModelSequences(bool replaceEditorTarget = false);
	static void Append_ModelClip(
		const shared_ptr<Engine::CModel>& model, MODEL_SEQUENCE& sequence, CLIP clip, uint32_t wallMs);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Render_ModelView
	bool Select_ModelSequence(const string& id);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Draw_KoukuInventory 내부 람다 (id에 pattern.strPatternId 전달)
	bool Select_Kouku(const string& id, bool bundle);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Preview
	// sourceDocument의 SourceModelPreview 값을 입력으로 사용한다.
	bool Select_SceneEffectTarget(
		const string& assetId,
		bool requiresSourceModel,
		bool reusePlayerAnchor,
		optional<bool> loopPolicy,
		optional<uint32_t> previewDurationMs = nullopt,
		const EFFECT_DOCUMENT_DESC* sourceDocument = nullptr,
		uint32_t modelStartMs = 0u,
		bool loopEffectToDuration = false);

	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer
	// 임시 실행 상태에서 개별 요소나 지정 쿠크 미리보기처럼 반복 처리가 필요한 조건인지 판정한다.
	bool Uses_TransientLoop() const
	{
		return m_Transient &&
			   (Is_ElementPreview() || (m_KoukuEffectPreview && m_KoukuEffectPreview->loopPolicy.has_value()));
	}

	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Record_V1Anchors
	// !m_ValtanEffectPreview && (m_KoukuEffectPreview 조건을 만족하는 경우 m_KoukuEffectPreview->model.has_value()를 반환한다. 그 밖에는 m_UseKouku)를 반환한다.
	bool Uses_KoukuSourceModel() const
	{
		return !m_ValtanEffectPreview && (m_KoukuEffectPreview ? m_KoukuEffectPreview->model.has_value() : m_UseKouku);
	}

	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Record_RowPivot
	// 발탄·쿠크 미리보기의 모델 유무와 임시 애니메이션·사용자 애니메이션·선택 시퀀스를 보고 모델 동작을 재생할 대상이 있는지 판정한다.
	bool Has_ModelSequence() const
	{
		return m_ValtanEffectPreview || !m_TransientAnimationRows.empty() ||
			   (m_KoukuEffectPreview ? m_KoukuEffectPreview->model.has_value()
									 : (m_UseKouku || m_CustomAnimation || !m_SelectedSequence.empty()));
	}

	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	void Prepare_PlaybackRow(EFFECT_ROW& row, bool wasActive) const;
	bool Begin_Model();
	// 모델과 소스 세대를 확인한 편집기만 이전 모델 소유자에게 정지를 전달한다.
	void Claim_EffectPreviewModelClock();
	// 월드 전용 이펙트로 전환하거나 정지할 때 이 편집기가 점유한 모델 자세만 돌려놓는다.
	void Release_EffectPreviewModelClock();
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Sample_Row (clockMs에 row.startMs 전달)
	bool Sample_Model(uint32_t clockMs);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	bool Resolve_Root(float4x4_t& root);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Select_SceneEffectTarget (root에 target.playerRoot 전달)
	bool Resolve_ScenePreviewPlacement(float4x4_t& root);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Update_PreviewPlacementInput
	bool Set_WorldPreviewPlacement(const float3_t& position, float yawDegrees);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Sample_Row
	bool Resolve_RowPivot(const EFFECT_ROW& row, const float4x4_t& root, float4x4_t& pivot);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Sample_Row
	bool Record_PivotSample(EFFECT_ROW& row, float seconds, const float4x4_t& world);
	bool Record_RowPivot(EFFECT_ROW& row, const float4x4_t& pivot, float age);
	// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail_Effect (anchor에 row.anchorSlotId 전달)
	bool Render_AnchorChoice(const char* label, string& anchor);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Stage_Row
	bool Validate_EffectPlacement(const EFFECT_ROW& row);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play (anchor에 row.anchorSlotId 전달)
	bool Validate_Anchor(const string& anchor, bool modelRoot, bool useKouku);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	bool Stage_Row(EFFECT_ROW& row, const float4x4_t& root);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	bool Sample_Row(EFFECT_ROW& row, const float4x4_t& root);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Sample_Row
	bool Record_V1Anchors(EFFECT_ROW& row, const float4x4_t& pivot, float age);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	static void Reset_RowTiming(EFFECT_ROW& row);
	void Release_Row(EFFECT_ROW& row);
	// 일반 저작 재생과 단일 자원 미리보기는 다른 커서를 소유한다. 두 읽기 경로가 같은 우선순위를 사용한다.
	enum class PLAYBACK_SOURCE : uint8_t
	{
		TIMELINE,
		CAMERA_RESOURCE,
		ANIMATION_RESOURCE
	};
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Sample (반환값을 source에 저장)
	PLAYBACK_SOURCE Read_PlaybackSource() const;
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Sample
	bool Sample_Resource(PLAYBACK_SOURCE source);
	// 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Update
	void Update_ResourcePlayback(PLAYBACK_SOURCE source, optional<double> deltaMs);
	// 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Update
	void Update_TimelinePlayback(optional<double> deltaMs);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Play
	bool Sample(bool forceSeekSounds = false);
	// 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Begin_Model
	bool Apply_CharacterPreviewStance(uint32_t skillId);
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Stop
	void Restore_CharacterPreviewStance();
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Seek
	uint32_t DurationMs() const;
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::DurationMs (반환값을 sequence에 저장)
	const MODEL_SEQUENCE* Selected_Sequence() const;
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Render_ModelView
	void Draw_KoukuInventory();
	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer
	bool Save_Sequence();
	// 대표 호출 위치 · EffectAuthoringSequencer_Timeline.cpp의 CEffectAuthoringSequencer::Render_Sequencer
	bool Load_Sequence(bool discard = false);

	ComPtr<ID3D11Device> m_Device;
	function<bool()> m_WorkbenchSave;
	ComPtr<ID3D11DeviceContext> m_Context;
	shared_ptr<CCharacterPreviewPanel> m_Panel;
	CEffectCompositionModelPreview m_Kouku;

	// EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Select_SceneEffectTarget에서 assetId·loopEffectToDuration 필드에 값을 기록한다.
	// EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Select_SceneEffectTarget에서 assetId·model 값을 읽는다.
	struct KOUKU_EFFECT_PREVIEW_TARGET final
	{
		string assetId;
		string worldContextPatternId; // 저작본에 저장된 손 소품을 미리보기에서만 사용한다.
		string worldOccurrenceId;     // 값이 비면 원본 본을 사용한다. 총이 지정돼 있으면 바로 그 총이 루트를 제공한다.
		uint64_t propReferenceRevision = 0u;
		float4x4_t playerRoot{};
		uint64_t placementRevision = 0u;
		optional<CEffectCompositionModelPreview> model;
		// 독립 미리보기만 이 값을 소비한다. 저장된 시퀀스의 Loop 설정을 유지한다.
		optional<bool> loopPolicy;
		optional<uint32_t> previewDurationMs;
		uint32_t modelStartMs = 0u;
		bool loopEffectToDuration = false;
		optional<EFFECT_SOURCE_MODEL_PREVIEW> sourceModelPreview;
	};

	// 미리보기를 교체하는 동안에만 이전 모델과 클립을 보관한다. 새 행이 준비되면 이전 모델을 정지한다.
	struct PREVIEW_TRANSITION final
	{
		bool replacedTarget = false;
		optional<KOUKU_EFFECT_PREVIEW_TARGET> previousTarget;
		bool wasActive = false;
		double previousClock = 0.0;
		vector<CLIP> previousAnimations;
	};

	bool Stage_PreviewTarget(const EFFECT_RESOURCE_KEY& key, PREVIEW_TRANSITION& transition);
	void Save_PreviewPlayback(PREVIEW_TRANSITION& transition);
	void Restore_PreviewTarget(PREVIEW_TRANSITION& transition);
	bool Resume_PreviewModel();
	void Restore_PreviewPlayback(PREVIEW_TRANSITION& transition);
	void Release_StagedPreview(EFFECT_ROW& staged, PREVIEW_TRANSITION& transition, bool startedKoukuModel);
	void Commit_PreviewRow(EFFECT_ROW& staged, PREVIEW_TRANSITION& transition);

	// 도구 안에서만 쓰는 대상이다. 저장할 배치와 초안의 변경 여부는 건드리지 않는다.
	optional<KOUKU_EFFECT_PREVIEW_TARGET> m_KoukuEffectPreview, m_PendingKoukuEffectPreview;
	CKoukuSaydonPresentationPlayer* m_Player = nullptr;

	// EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Select_MaharakaWorldEffect에서 assetId·durationMs 필드에 값을 기록한다.
	// EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Preview_MaharakaWorldEffect에서 durationMs·instanceId 값을 읽는다.
	struct WORLD_EFFECT_PREVIEW final
	{
		string assetId, instanceId;
		shared_ptr<CWorldSequencePlayer> player;
		CWorldSequencePlayer::TARGET_SET targets;
		CLevel_Development* level = nullptr;
		uint32_t durationMs = 1u;
	};
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Preview_MaharakaWorldEffect (assetId에 key.strStableId 전달)
	bool Select_MaharakaWorldEffect(const string& assetId);
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Select_WorldEffect
	bool Select_MaharakaWaterGunEffect(const string& assetId);

	optional<WORLD_EFFECT_PREVIEW> m_WorldEffectPreview, m_PendingWorldEffectPreview;
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Preview
	bool Preview_MaharakaWorldEffect(
		const EFFECT_RESOURCE_KEY& key, const vector<string>& elements = {}, uint32_t focusMs = 0u, bool loop = false);
	weak_ptr<CCharacter> m_WaterGunPreviewCharacter;
	bool m_PreviousWaterGunPreviewForced = false;
	string m_WaterGunEffectId;
	vector<CLIP> m_WaterGunClips;
	// 툴이 먼저 만든 편집 창을 빌린다. 카메라 단독 미리보기에는 양쪽 모두 없다.
	CEffect_Tool* m_pEffectTool = nullptr;
	CEffectAuthoringV2Pane* m_pV2Pane = nullptr;
	vector<MODEL_SEQUENCE> m_Sequences;
	vector<CLIP> m_AnimationRows;
	// 복구 미리보기가 클립의 로컬 애니메이션을 소유한다. 저장된 배치는 유지한다.
	vector<CLIP> m_TransientAnimationRows;

	// EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Select_ValtanEffect에서 assetId·modelGeneration 필드에 값을 기록한다.
	// EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Preview에서 clips 값을 읽는다.
	struct VALTAN_EFFECT_PREVIEW_TARGET final
	{
		string assetId;
		vector<CLIP> clips;
		uint64_t modelGeneration = 0u;
	};

	// 원본 애니메이션은 임시 이펙트에 속한다. 저장된 배치에 넣지 않는다.
	optional<VALTAN_EFFECT_PREVIEW_TARGET> m_ValtanEffectPreview;
	bool m_CustomAnimation = false;
	vector<SOUND_ROW> m_Sounds;
	vector<COLLIDER_ROW> m_Colliders;
	vector<EFFECT_ROW> m_Effects;
	optional<EFFECT_ROW> m_Transient;
	weak_ptr<Engine::CCamera> m_Camera;
	vector<CAMERA_ROW> m_CameraRows, m_TransientCameraRows;
	// Camera resource test은 기존 배치·시계·dirty를 건드리지 않는 임시 샘플이다.
	vector<CAMERA_ROW> m_CameraResourcePreviewRows;
	float4x4_t m_CameraResourceRoot{};
	double m_CameraResourceClockMs = 0.0;
	CRecoveryCameraAuthoringSession m_RecoveryCameraSession;
	SEQUENCE_CAMERA_EDITOR_STATE m_RecoveryCameraEditor;
	optional<CAMERA_ROW> m_RecoveryCameraDraft;
	bool m_RecoveryCameraOpen = false, m_RecoveryCameraPending = false;
	string m_RecoveryCameraStatus;
	string m_SelectedCamera;
	bool m_CameraOwned = false;
	string m_AssetName, m_SelectedSequence, m_AnchorMember, m_SelectedEffect, m_Status;
	weak_ptr<CCharacter> m_StancePreviewCharacter;
	LostArk::Shared::PLAYER_STANCE_ID m_PreviousPreviewStance = LostArk::Shared::PLAYER_STANCE_ID::NONE;
	uint32_t m_CharacterActionSkillId = 0u;
	weak_ptr<Engine::CModel> m_Model;
	uint64_t m_ModelGeneration = 0u, m_InventoryGeneration = 0u;
	uint32_t m_PreviousClip = 0u, m_NextEffectOrdinal = 1u;
	float m_PreviousPosition = 0.f;
	bool m_PreviousPaused = true, m_PreviousLoop = false;
	string m_SourceModelEffectId;
	string m_ExplicitKoukuPatternId;
	bool m_PreviewSavedHandProps = false; // Model View가 참조하는 값으로 시퀀스에는 저장하지 않는다.
	vector<EFFECT_COMPOSITION_MODEL_PROP> m_PreviewPropChoices;
	string m_PreviewPropPatternId, m_PreviewWorldOccurrenceId;
	uint64_t m_PreviewPropReferenceRevision = 0u;
	float4x4_t m_WorldRoot{};
	// 명시적으로 선택한 Play All의 배치는 세션 상태다. Append할 때 해당 occurrence 안에 배치를 저장한다.
	optional<float4x4_t> m_ScenePreviewWorldRoot;
	uint32_t m_ScenePreviewWorldLevel = UINT32_MAX, m_PreviewPlacementPickLevel = UINT32_MAX;
	uint64_t m_PreviewPlacementRevision = 0u;
	bool m_PreviewPlacementPickPending = false, m_PreviewPlacementLeftDown = false;
	bool m_PreviewPlacementSuppressMouse = false;
	double m_ClockMs = 0.0;
	float m_Zoom = 80.f;
	array<TIMELINE_LANE_LAYOUT, 13u> m_TimelineLaneLayouts;
	bool m_Active = false, m_Paused = false, m_Loop = false, m_UseKouku = false;
	bool m_Interaction = false;
	bool m_SkipNextPlaybackDelta = false;
	bool m_ModelRoot = true;
	string m_DefaultAnchorSlotId = "root";
	string m_DragEffect;
	float m_DragMouseX = 0.f;
	uint32_t m_DragStartMs = 0u, m_DragDurationMs = 0u;
	int m_DragKind = 0;
	char m_SequenceId[128] = "effect.sequence.default";
	string m_SequenceBaseline;
	string m_PersistedSequenceId;
	// Effect Detail과 표시 행의 공통 편집 owner. 저장 파일 존재 여부와 독립이다.
	string m_EditorEffectId;
	string m_EditorTimelineSourceError;
	bool m_SequenceExisted = false, m_Dirty = false;
	TRACK_KIND m_SelectedTrack = TRACK_KIND::EFFECT;
	string m_SelectedRowId;
	bool m_bEffectPreviewSelected = false;
	array<COMPOSITION_RESOURCE_TREE_NODE, 6> m_ResourceTrees;
	array<string, 6> m_ResourceQueries, m_SelectedResourceIds;
	// UI thread의 선택 조회 결과는 index만 보관한다. inventory/tree 재구성 때 무효화해
	// vector 교체·정렬 뒤 주소를 차용하지 않고, 없는 선택도 매 프레임 다시 검색하지 않는다.
	array<string, 7> m_SelectedResourceLookupIds;
	array<size_t, 7> m_SelectedResourceLookupIndices{};
	array<array<char, 160>, 6> m_ResourceSearch{};
	vector<RESOURCE_ENTRY> m_CompositionResources;
	vector<COMPOSITION_ANIMATION_RESOURCE> m_AnimationLibrary;
	// Resource test은 저장할 occurrence/커서와 분리하며 Stop은 임시 model/anchor 설정을 복원한다.
	vector<CLIP> m_AnimationResourcePreviewRows;

	// EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Stop에서 assetName·defaultAnchorSlotId 값을 읽는다.
	struct ANIMATION_RESOURCE_PREVIEW_STATE final
	{
		string assetName, defaultAnchorSlotId;
		uint64_t inventoryGeneration = 0u;
		bool modelRoot = false, useKouku = false, hasModelOwner = false;
	};

	optional<ANIMATION_RESOURCE_PREVIEW_STATE> m_AnimationResourcePreviewState;
	double m_AnimationResourceClockMs = 0.0;
	bool m_AnimationResourcePreviewEnabled = false;
	COMPOSITION_RESOURCE_TREE_NODE m_WorldAnimationResourceTree;
	string m_WorldAnimationResourceQuery;
	bool m_WorldAnimationResourceTreeDirty = true;
	optional<COMPOSITION_ANIMATION_RESOURCE> m_WorldMotionRequest;
	array<char, 128u> m_AnchorSearch{};
	int m_ResourceTab = 0;
	bool m_ResourcesLoaded = false, m_ResourcesOpen = true, m_BoxDetailOpen = true;
	uint64_t m_ResourceModelGeneration = ~uint64_t{0u};

	// EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Update_BoxDetail_Draft에서 id·kind 필드에 값을 기록한다.
	// EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Update_BoxDetail_Draft에서 effect·sound 값을 읽는다.
	struct BOX_DETAIL_DRAFT final
	{
		TRACK_KIND kind = TRACK_KIND::EFFECT;
		string id;
		CLIP animation;
		EFFECT_ROW effect;
		SOUND_ROW sound;
		COLLIDER_ROW collider;
		bool dirty = false;
	};

	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail
	void Render_SelectedBoxDetail(BOX_DETAIL_HOST host) override;
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail_Selection
	bool Update_BoxDetail_Draft();
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail_Selection
	void Render_BoxDetail_Fields(BOX_DETAIL_DRAFT& draft);
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail_Fields (row에 draft.animation 전달)
	void Render_BoxDetail_Animation(CLIP& row, bool& changed, bool& commit);
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail_Fields
	void Render_BoxDetail_Effect(BOX_DETAIL_DRAFT& draft, bool& changed, bool& commit);
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail_Fields (row에 draft.sound 전달)
	void Render_BoxDetail_Sound(SOUND_ROW& row, bool& changed, bool& commit);
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail_Fields (row에 draft.collider 전달)
	void Render_BoxDetail_Collider(COLLIDER_ROW& row, bool& changed, bool& commit);
	// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_BoxDetail_Fields
	bool Update_BoxDetail_Apply(BOX_DETAIL_DRAFT& draft);
	shared_ptr<BOX_DETAIL_DRAFT> m_BoxDetailDraft;
	string m_ResourceStatus;
	string m_DragRowId;
	TRACK_KIND m_DragTrack = TRACK_KIND::EFFECT;
	bool m_DragWasPaused = true;
	uint32_t m_DragPreviewStartMs = 0u, m_DragPreviewDurationMs = 0u;

private:
	// 편집 이력과 시퀀스 검증
	bool Has_NamedAnchors() const;
	static bool Apply_RowBloom(EFFECT_ROW& row, const EFFECT_RESOURCE_KEY& key, float value, string& error);
	static string Build_CueSignature(const ANIMATION_EFFECT_CUE& cue);
	static bool Is_SameTimelineState(const HISTORY_STATE& a, const HISTORY_STATE& b);
	bool Uses_CurrentModel(const EFFECT_ROW& row) const;
	bool Has_ModelBoundRows() const;
	bool Load_SequenceSnapshot(EFFECT_ROW& row);
	static bool Is_ValidAnchorVector(const float3_t& value);
	static bool Is_BoundedVector(const float3_t& v, const float limit);
	bool Duplicate_CompositionSelection(string& message);
	static bool Can_AppendDuplicate(uint32_t start, uint32_t duration);

private:
	// 리소스 목록과 드래그
	void Render_InventoryPattern(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	void Render_InventoryBundle(const KOUKU_SAYDON_COMPOSITION_BUNDLE& bundle);
	void Render_WorldAnimationEntry(size_t index);
	void Render_CameraEntry(size_t family, size_t index);
	void Render_ResourceEntry(size_t family, size_t index);
	static COMPOSITION_TRANSFER Build_ResourceTransfer(const RESOURCE_ENTRY& row);

private:
	// 카메라 초안과 원본 키
	bool Apply_CameraDraft();
	bool Save_CameraDraft();
	bool Capture_FreeCamera(VALTAN_CINEMATIC_CAMERA_POSE& pose, string& status) override;
	bool Project_CameraRows(vector<CAMERA_ROW>& rows, const bool directPreview);

private:
	// 선택 ID가 같은 행만 상세 패널의 사본으로 옮긴다.
	template <typename Row>
	static bool Copy_SelectedRow(
		const SEQUENCER_BOX_VIEW<TRACK_KIND>& selected, const vector<Row>& rows, Row& destination)
	{
		const auto row = selected.Find_Row(rows, &Row::id);
		// 판단 1. rows의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (row == rows.end())
		{
			return false;
		}
		destination = *row;
		return true;
	}

public:
	CEffectAuthoringSequencer(
		ComPtr<ID3D11Device> device,
		ComPtr<ID3D11DeviceContext> context,
		shared_ptr<CCharacterPreviewPanel> panel,
		const char* sequenceId = "effect.sequence.default",
		CEffect_Tool* pEffectTool = nullptr);
	~CEffectAuthoringSequencer() override;
};

NS_END
