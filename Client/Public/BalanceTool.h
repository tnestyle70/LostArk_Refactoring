#pragma once

#include "DataJsonFwd.h"

// 플레이어·전투 밸런스와 발탄 패턴의 편집 상태 및 검증·저장·게시 인터페이스를 정의한다.

#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "Network/PacketMessages.h"
#include "ValtanPatternTree.h"
#include "Loading_BossValtanView.h"

NS_BEGIN(Client)

class CBalanceTestPanel;

class CBalanceTool final
{
public:
	// BalanceTool.cpp의 BuildValtanStageDraft에서 clip·clipOccurrenceId 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::Set_ValtanStageDraft에서 clip·clipOccurrenceId 값을 읽는다.
	struct ANIMATION_SLOT_EDIT final
	{
		string clipOccurrenceId;
		string clip;
		string mappingBasis = "PROJECT_AUTHORED";
		uint32_t sourceStartMs = 0u;
		uint32_t playMs = 0u;
		double playRate = 1.0;
		bool repeatUntilStageEnd = false;
	};

	/* Typed Valtan Stage draft shared by Balance Tool and Action Composition
	   Workbench. Stable identities/topology and DamageProfile ownership remain
	   read-only. Server timing/hit/reaction, presentation Sequence slots, and
	   MANUAL_SERVER_AUDITION Stage kind are staged through explicit adapters. */
	// BalanceTool.cpp의 BuildValtanStageDraft에서 actionId·actions 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::Set_ValtanStageDraft에서 actions·animationEndPolicy 값을 읽는다.
	struct PATTERN_STAGE_EDIT final
	{
		string stageId;
		string actionId;
		string stageKind;
		uint32_t durationMs = 0;
		string hitShape;
		double hitOuterRadius = 0.0;
		double hitInnerRadius = 0.0;
		double hitAngleDegrees = 0.0;
		double hitLength = 0.0;
		double hitHalfWidth = 0.0;
		uint32_t hitCount = 0;
		uint32_t hitIntervalMs = 0;
		uint32_t hitDelayMs = 0;
		vector<uint32_t> hitOffsetsMs;
		vector<LostArk::Shared::ATTACK_HIT_TEMPLATE> attackContacts;
		bool hasHitAnchor = false;
		string hitAnchorKind = "BOSS_CURRENT";
		double hitAnchorForwardOffsetM = 0.0;
		double hitAnchorRightOffsetM = 0.0;
		double hitAnchorYawOffsetDegrees = 0.0;
		bool hasHitActivation = false;
		uint32_t hitActivationStartMs = 0u;
		uint32_t hitActivationLifetimeMs = 0u;
		string damageProfileId;
		double pushRangeM = 0.0;
		uint32_t pushMs = 0;
		bool knockdown = false;
		uint32_t downMs = 0;
		string playerResponse = "DAMAGE";
		string attachmentSlot = "NONE";
		bool hasGripLocalOffset = false;
		double gripForwardM = 0.0;
		double gripUpM = 0.0;
		double gripRightM = 0.0;
		string aimTargetPolicy;
		bool_t bHasAimEnd = false;
		uint32_t iAimEndMs = 0u;
		bool_t bHasAimResponseScale = false;
		f32_t fAimResponseScale = 1.f;
		string motionKind;
		uint32_t portalRetargetDelayMs = 0;
		double portalSpeedMps = 0.0;
		double portalDistanceM = 0.0;
		/* Full joined family rows are copied into the shared draft so Workbench
		   can show every saved action/effect value. The broad Stage setter keeps
		   joined Effect rows read-only; the exact Add/Update/Remove adapters below
		   own full invocation timing, anchor, transform and scale-policy edits. */
		vector<VALTAN_STAGE_ACTION_VIEW> actions;
		vector<VALTAN_PRODUCT_EFFECT_CUE_VIEW> productCues;
		string animationEndPolicy;
		uint32_t animationRepeatCount = 0u;
		vector<ANIMATION_SLOT_EDIT> animationSlots;
		/* Create New Pattern promotes a MANUAL_SERVER_AUDITION with stable
		   Stage/Action identities.  Only that admission class may retag an
		   existing Stage for typed Counter -> Groggy composition. */
		bool stageKindEditable = false;
		bool durationEditable = false;
		bool colliderAddAdmitted = false;
		bool colliderTuneAdmitted = false;
		bool colliderRemoveAdmitted = false;
		/* Animation Tool still consumes the former tune-only view.  New Collider
		   authoring must use the three operation-specific admissions above. */
		bool hitEditable = false;
		bool portalRushMotionEditable = false;
		bool animationEditable = false;
	};

	/* One Server-owned combat-object RING hit.  The stable Pattern/Stage owner,
	   combat-object archetype, and hit identity are immutable; only the two
	   canonical radii may be staged through this narrow adapter. */
	// BalanceTool.cpp의 CBalanceTool::Get_ValtanCombatObjectRingHitDraft에서 combatObjectArchetypeId·hitId 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::Set_ValtanCombatObjectRingHitDraft에서 combatObjectArchetypeId·hitId 값을 읽는다.
	struct VALTAN_COMBAT_OBJECT_RING_HIT_EDIT final
	{
		string combatObjectArchetypeId;
		string hitId;
		double innerRadiusM = 0.0;
		double outerRadiusM = 0.0;
	};

	/* VALTAN_WARP owns one first rush leg and seven cadence legs.  The first
	   waits retargetDelayMs after its portal appears.  Later legs add
	   trailingGapMs before that same lead, allowing the preceding NATURAL
	   portal to linger and the replacement portal to start at the boundary.
	   legDurationMs is the repeated cadence clock; every Stage clock and swept
	   hit schedule is derived atomically for all eight legs. */
	// BalanceTool.cpp의 CBalanceTool::Get_ValtanWarpRushDraft에서 distanceM·hitCount 필드에 값을 기록한다.
	// Animation_Tool_ValtanInspector.cpp의 CAnimation_Tool::Render_ValtanStageDraftInspector에서 distanceM·hitCount 값을 읽는다.
	struct VALTAN_WARP_RUSH_EDIT final
	{
		uint32_t legDurationMs = 0u;
		uint32_t retargetDelayMs = 0u;
		double speedMps = 0.0;
		double distanceM = 0.0;
		double travelMs = 0.0;
		uint32_t trailingGapMs = 0u;
		uint32_t hitCount = 0u;
	};

	/* One typed Server-gameplay fork: a WINDUP Stage, or an authored ACTIVE
	   BOSS_FORWARD_ARC Stage, owns paired COUNTER_HIT/TIMEOUT branches. Success
	   may resolve to a later local Stage or a typed cross-Pattern entry. The
	   generic Counter editor mutates local targets only; cross-Pattern targets
	   are retained as read-only stable identities during unrelated saves. */
	// BalanceTool.cpp의 ReadValtanCounterWindow에서 enabled·successActionId 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::BuildValtanDraftPatch에서 enabled·successActionId 값을 읽는다.
	struct VALTAN_COUNTER_WINDOW_EDIT final
	{
		bool enabled = false;
		string successPatternId;
		string successStageId;
		string successActionId;
		string timeoutStageId;
		string timeoutActionId;
	};

	/* Optional Server counter-hit area owned by the same WINDUP Stage.  The
	   counter clock remains the Stage duration; this preset only controls the
	   BOSS_LOCAL source area accepted while that clock is open. */
	// BalanceTool.cpp의 CBalanceTool::Get_ValtanCounterProxyDraft에서 exists·forwardOffsetM 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::Set_ValtanCounterProxyDraft에서 forwardOffsetM·radiusM 값을 읽는다.
	struct VALTAN_COUNTER_PROXY_EDIT final
	{
		bool exists = false;
		float forwardOffsetM = 1.f;
		float rightOffsetM = 0.f;
		float radiusM = 2.25f;
	};

public:
	explicit CBalanceTool(bool loadImmediately = true);
	~CBalanceTool();

	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Open_Valtan
	bool Ensure_Initialized();
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Render
	void Open();
	void Open_Valtan();
	/* Re-stage the exact split Valtan source after another typed authoring
	   transaction (for example Create New Pattern) commits it. Dirty Balance
	   drafts are never discarded implicitly. */
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical
	bool Reload_ValtanSource(string& status);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical
	bool Get_ValtanAuthoringView(VALTAN_PATTERN_TREE_VIEW& view, string& status) const;
	struct VALTAN_EDIT_SNAPSHOT;
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Restore_ValtanEditHistory (반환값을 previous에 저장)
	shared_ptr<const VALTAN_EDIT_SNAPSHOT> Capture_ValtanEditHistory() const;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Restore_EditHistory 내부 람다
	bool Restore_ValtanEditHistory(const VALTAN_EDIT_SNAPSHOT& state, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Move_SelectedStages (반환값을 applied에 저장)
	bool Apply_ValtanCompositionDraftTransaction(const function<bool(string&)>& edit, string& status);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_AuxiliaryDetails (patternId에 pattern.strPatternId 전달)
	bool Upsert_ValtanSummonDraft(
		const string& patternId, const string& stageId, const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& summon, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SupplementalResources (patternId에 pattern->strPatternId 전달)
	bool Clone_ValtanSummonDraft(
		const string& patternId,
		const string& stageId,
		const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& source,
		const string& sourceRevision,
		uint32_t startMs,
		VALTAN_COMBAT_OBJECT_EFFECT_VIEW& created,
		string& status);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_AuxiliaryDetails (patternId에 pattern.strPatternId 전달)
	bool Remove_ValtanSummonDraft(
		const string& patternId, const string& stageId, const VALTAN_COMBAT_OBJECT_EFFECT_VIEW& summon, string& status);

	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_AuxiliaryDetails (patternId에 pattern.strPatternId 전달)
	bool Set_ValtanStageLightOccurrences(
		const string& patternId,
		const string& stageId,
		const vector<BOSS_STAGE_LIGHT_OCCURRENCE>& occurrences,
		string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_AuxiliaryDetails (patternId에 pattern.strPatternId 전달)
	bool Set_ValtanStageSceneProfileOccurrences(
		const string& patternId,
		const string& stageId,
		const vector<BOSS_STAGE_SCENE_PROFILE_OCCURRENCE>& occurrences,
		string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_AuxiliaryDetails (patternId에 pattern.strPatternId 전달)
	bool Upsert_ValtanStageActionDraft(
		const string& patternId, const string& stageId, const VALTAN_STAGE_ACTION_VIEW& action, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_AuxiliaryDetails (patternId에 pattern.strPatternId 전달)
	bool Remove_ValtanStageActionDraft(
		const string& patternId, const string& stageId, const VALTAN_STAGE_ACTION_VIEW& action, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_AuxiliaryDetails (patternId에 pattern.strPatternId 전달)
	bool Upsert_ValtanCameraInvocationDraft(
		const string& patternId,
		const string& stageId,
		const VALTAN_CAMERA_INVOCATION_VIEW& invocation,
		string& status);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_AuxiliaryDetails (patternId에 pattern.strPatternId 전달)
	bool Remove_ValtanCameraInvocationDraft(
		const string& patternId,
		const string& stageId,
		const VALTAN_CAMERA_INVOCATION_VIEW& invocation,
		string& status);

	/* Explicit Workbench navigation boundary.  This is the only reload entry
	   that may replace an unsaved Balance-owned Valtan composition draft, and
	   its underlying Reload stages every physical owner before commit. */
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Discard_CompositionDraftsAndReload
	bool Discard_ValtanCompositionDraftAndReload(string& status);
	// 파일 검사와 저장은 같은 결합 검사를 쓴다. 저장할 때 현재 편집기가 연 세대를 다시 확인한다.
	bool Process_ValtanReadablePatterns(bool bApply, const string& expectedRevision, string& status) const;
	/* Verify the physical repository source/Product identity while the caller
	   holds the same canonical read admission used for its separate tree load.
	   This prevents a Workbench from pairing a Balance draft from generation A
	   with a canonical tree loaded from generation B. */
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Refresh_ValtanPatternTree
	bool Verify_ValtanCanonicalSourceRevision_WhileAdmitted(
		const CValtanCanonicalProductReadAdmission& admission,
		const string& expectedRepositoryRevision,
		string& status) const;
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Balance
	void Render();
	// 발탄·밸런스 도구의 같은 메뉴에서 외부 문서 확인과 저장을 요청한다.
	void Render_CatalogCommands();
	// Collect numeric Save/Publish completion even while its window is hidden.
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_PublishJobs
	void Update_EmbeddedPanel();
	/* Action Presentation Workbench consumes this narrow stable-ID boundary
	   instead of reaching into Balance Tool widgets or constructing a second
	   Valtan draft.  Both windows therefore edit and publish one in-memory
	   transaction. */
	bool Get_ValtanStageDurationDraft(
		const string& patternId, const string& stageId, uint32_t& durationMs, string& status) const;
	bool Set_ValtanStageDurationDraft(
		const string& patternId, const string& stageId, uint32_t durationMs, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details (patternId에 pPattern->strPatternId 전달)
	bool Get_ValtanStageDraft(
		const string& patternId, const string& stageId, PATTERN_STAGE_EDIT& stage, string& status) const;
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details (patternId에 pPattern->strPatternId 전달)
	bool Get_ValtanCombatObjectRingHitDraft(
		const string& patternId,
		const string& stageId,
		const string& combatObjectArchetypeId,
		const string& hitId,
		VALTAN_COMBAT_OBJECT_RING_HIT_EDIT& hit,
		string& status) const;
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_AuxiliaryDetails (patternId에 pattern.strPatternId 전달)
	bool Set_ValtanCombatObjectImpactDraft(
		const string& patternId,
		const string& stageId,
		const string& archetypeId,
		const VALTAN_COMBAT_OBJECT_HIT_VIEW& hit,
		uint32_t chainDelayMs,
		string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details (patternId에 pPattern->strPatternId 전달)
	bool Set_ValtanCombatObjectRingHitDraft(
		const string& patternId, const string& stageId, const VALTAN_COMBAT_OBJECT_RING_HIT_EDIT& hit, string& status);
	/* Returns the effective in-memory authoring Pattern, including every typed
	   draft staged through this owner.  The Valtan Action Workbench uses a
	   value copy so its Details, Sequencer, and local model preview can never
	   fall back to a stale repository-only projection while edits are pending. */
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details (patternId에 pFramePattern->strPatternId 전달)
	bool Get_ValtanPatternDraft(const string& patternId, VALTAN_PATTERN_VIEW& pattern, string& status) const;
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
	bool Get_ValtanAuthoringState(string& sourceRevision, bool_t& dirty, string& status) const;
	/* Pattern Flow is an editor over the same gameplay authoring draft.  It
	   stages only the inline scriptedSequence fields; the ordinary canonical
	   Save then commits Pattern definitions, order and generated Products as one
	   source revision. */
	bool Get_ValtanScriptedSequenceDraft(
		vector<string>& patternIds,
		uint32_t& interStepPursuitMs,
		vector<uint32_t>& transitionPursuitMs,
		string& status) const;
	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Save_FlowDocument (interStepPursuitMs에 pFlow->iInterStepPursuitMs 전달)
	bool Set_ValtanScriptedSequenceDraft(
		const vector<string>& patternIds,
		uint32_t interStepPursuitMs,
		const vector<uint32_t>& transitionPursuitMs,
		string& status);
	// Battle Patterns는 기존 selection draft를 차용한다. setter는 목록 전체를 원자적으로 stage한다.
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_BattlePatternsTab
	bool Get_ValtanBattlePatternsDraft(
		vector<VALTAN_SELECTION_SET_VIEW>& sets,
		vector<VALTAN_SELECTION_WINDOW_VIEW>& windows,
		vector<VALTAN_MECHANIC_VIEW>& mechanics,
		string& status) const;
	// 순서와 HP만 변경한 draft를 실행별 Preview 입력으로 고정한다. 저장/게시나 전역 활성화를 수행하지 않는다.
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_BattlePatterns
	// staged의 값을 출력 참조 preview로 옮긴다.
	bool Get_ValtanBattlePatternsPreview(
		LostArk::Shared::VALTAN_BATTLE_PREVIEW_WIRE& preview, string& previewRevision, string& status) const;
	// 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Render_BattlePatternsTab 내부 람다
	bool Set_ValtanBattlePatternsDraft(
		const vector<VALTAN_SELECTION_SET_VIEW>& sets,
		const vector<VALTAN_SELECTION_WINDOW_VIEW>& windows,
		const vector<VALTAN_MECHANIC_VIEW>& mechanics,
		string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
	bool Get_ValtanCanonicalSourceRevision(string& repositoryRevision, string& status) const;
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Clear_EditableCollider (patternId에 Pattern.strPatternId 전달)
	bool Set_ValtanStageDraft(
		const string& patternId, const string& stageId, const PATTERN_STAGE_EDIT& stage, string& status);
	/* Moving one stable Animation occurrence across Stage boundaries changes two
	   Stage-owned clocks.  Apply both validated drafts as one in-memory command;
	   if either side fails, the Pattern and dirty/revision state are restored. */
	// 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Transfer_AnimationOccurrence (patternId에 Pattern.strPatternId 전달)
	bool Set_ValtanAnimationTransferDrafts(
		const string& patternId,
		const string& sourceStageId,
		const PATTERN_STAGE_EDIT& sourceStage,
		const string& targetStageId,
		const PATTERN_STAGE_EDIT& targetStage,
		string& status);
	/* Cross-source Sequence assignment is one authoring transaction: the exact
	   Stage draft and its gameplay/presentation provenance either both enter the
	   in-memory draft or neither does.  The first source remains PRIMARY; this
	   API appends only the selected validated secondary source to the managed
	   Pattern; topology and gameplay authority remain unchanged. */
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_PastedPresentationBoxes (sourceActionId에 source.iSourceActionId 전달)
	bool Set_ValtanStageSequenceDraft(
		const string& patternId,
		const string& stageId,
		uint32_t sourceActionId,
		uint32_t sourceSequenceIndex,
		const PATTERN_STAGE_EDIT& stage,
		string& status);
	/* The normalizer is shared by every portal-rush editor. It validates the
	   four authored inputs, derives ceil(delay + travel + trailing gap), and
	   regenerates the exact 50 ms travel-only swept-hit schedule. */
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Get_ValtanWarpRushDraft
	static bool Normalize_ValtanPortalRushDraft(PATTERN_STAGE_EDIT& stage, uint32_t trailingGapMs, string& status);
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Set_ValtanWarpRushDraft
	bool Get_ValtanWarpRushDraft(VALTAN_WARP_RUSH_EDIT& rush, string& status) const;
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails
	bool Set_ValtanWarpRushDraft(const VALTAN_WARP_RUSH_EDIT& rush, string& status);
	/* Pattern Effect invocations are presentation-source rows, not generated
	   Product rows and not Effect document bodies.  These explicit adapters
	   keep the broad Stage editor's joined inventory read-only while staging
	   one exact cue identity against one animation occurrence. */
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details (patternId에 pPattern->strPatternId 전달)
	bool Add_ValtanStageEffectCue(
		const string& patternId,
		const string& stageId,
		const string& actionId,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue,
		string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 ValtanWorkbenchDetail::MoveValtanEffectInvocation (patternId에 pattern.strPatternId 전달)
	bool Update_ValtanStageEffectCue(
		const string& patternId,
		const string& stageId,
		const string& actionId,
		const string& cueId,
		const string& occurrenceId,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& cue,
		string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details (patternId에 pPattern->strPatternId 전달)
	bool Remove_ValtanStageEffectCue(
		const string& patternId,
		const string& stageId,
		const string& actionId,
		const string& cueId,
		const string& occurrenceId,
		const string& effectAssetId,
		const string& clipOccurrenceId,
		string& status);
	/* Manual Server tests alone may change their ordered Stage topology.
	   WAIT is a presentation/authoring role stored as an ACTIVE Server Stage
	   with animation NONE; it does not introduce a second runtime stage kind.
	   Every operation preserves existing stable Stage/Action identities and is
	   serialized through the same canonical source transaction as field edits. */
	// Raw clip authoring validates only the selected document candidate. It does
	// not require a preview model or cross-owner presentation admission.
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Can_AppendCompositionAnimationResource (patternId에 pattern.strPatternId 전달)
	bool Can_AppendValtanAnimationClip(
		const string& patternId,
		const string& stageId,
		const string& clip,
		uint32_t durationMs,
		bool asNewStage,
		string& status) const;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_CompositionResourceAppend (patternId에 command.strPatternId 전달)
	bool Append_ValtanAnimationClip(
		const string& patternId,
		const string& stageId,
		const string& clip,
		uint32_t durationMs,
		bool asNewStage,
		VALTAN_PATTERN_VIEW& outPattern,
		string& outStageId,
		string& outOccurrenceId,
		string& status);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_PastedStages (source에 item.stage 전달)
	bool Insert_ValtanStageCopyAfter(
		const string& patternId,
		const string& afterStageId,
		const VALTAN_STAGE_VIEW& source,
		VALTAN_STAGE_VIEW& outStage,
		string& status);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_AppendedEffect
	bool Insert_ValtanManualStageAfter(
		const string& patternId,
		const string& afterStageId,
		const string& stageId,
		const string& actionId,
		const string& stageRole,
		uint32_t durationMs,
		string& status);
	/* Promotion keeps the existing Stage/Action IDs and clock, but changes one
	   dependency-free manual WAIT into a real authoring role. Animation remains
	   NONE until Workbench assigns an exact Sequence in the same or later draft. */
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails (patternId에 Pattern.strPatternId 전달)
	bool Promote_ValtanManualWaitStage(
		const string& patternId, const string& stageId, const string& stageRole, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Append_SelectedSequenceToPattern (patternId에 current.strPatternId 전달)
	bool Can_Edit_ValtanManualStageTopology(const string& patternId, string& status) const;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Delete_SelectedStage 내부 람다 (patternId에 original.strPatternId 전달)
	bool Remove_ValtanManualStage(const string& patternId, const string& stageId, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_ReorderedTimelineStages (patternId에 original.strPatternId 전달)
	bool Move_ValtanManualStage(
		const string& patternId, const string& stageId, const string& anchorStageId, bool beforeAnchor, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Request_LaneAuthoring (반환값을 DamageProfiles에 저장)
	vector<string> Get_ValtanDamageProfileIds() const;
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails
	bool Get_ValtanDamageRateDraft(const string& damageProfileId, uint32_t& ratePercent, string& status) const;
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails
	bool Get_ValtanDamageProfileStageUserCountDraft(
		const string& damageProfileId, size_t& stageUserCount, string& status) const;
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails
	bool Set_ValtanDamageRateDraft(const string& damageProfileId, uint32_t ratePercent, string& status);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails
	bool Get_ValtanBossAttackPowerDraft(uint32_t& attackPower, string& status) const;
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderValtanManagedPattern (patternId에 pattern.strPatternId 전달)
	bool Get_ValtanCounterWindowDraft(
		const string& patternId, const string& stageId, VALTAN_COUNTER_WINDOW_EDIT& counter, string& status) const;
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderValtanManagedPattern (patternId에 pattern.strPatternId 전달)
	bool Set_ValtanCounterWindowDraft(
		const string& patternId, const string& stageId, const VALTAN_COUNTER_WINDOW_EDIT& counter, string& status);
	/* Ordinary branch retarget: an existing outcome of one Stage points at a
	   forward same-pattern Stage action or at the pattern end. Save emits
	   SET_STAGE_BRANCH. COUNTER_HIT/TIMEOUT keep their typed Counter/topology
	   owners and cross-pattern follow-ups stay read-only. */
	// BalanceTool.cpp의 CBalanceTool::Get_ValtanStageBranchDrafts에서 crossPattern·nextActionId 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::Set_ValtanStageBranchDraft에서 nextActionId·outcome 값을 읽는다.
	struct VALTAN_STAGE_BRANCH_EDIT final
	{
		string outcome;
		string nextActionId;
		bool crossPattern = false;
	};
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails (patternId에 Pattern.strPatternId 전달)
	// 출력 branches의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	bool Get_ValtanStageBranchDrafts(
		const string& patternId,
		const string& stageId,
		vector<VALTAN_STAGE_BRANCH_EDIT>& branches,
		vector<string>& targetActionIds,
		string& status) const;
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails 내부 람다 (patternId에 Pattern.strPatternId 전달)
	bool Set_ValtanStageBranchDraft(
		const string& patternId, const string& stageId, const VALTAN_STAGE_BRANCH_EDIT& branch, string& status);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails (patternId에 Pattern.strPatternId 전달)
	bool Get_ValtanCounterProxyDraft(
		const string& patternId, const string& stageId, VALTAN_COUNTER_PROXY_EDIT& proxy, string& status) const;
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_GameplayStageDetails (patternId에 Pattern.strPatternId 전달)
	bool Set_ValtanCounterProxyDraft(
		const string& patternId, const string& stageId, const VALTAN_COUNTER_PROXY_EDIT& proxy, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	bool Get_ValtanHighJumpAxeCountDraft(
		uint32_t& draftCount,
		uint32_t& savedCount,
		uint32_t& arenaRandomCount,
		uint32_t& maximumTotalObjects,
		string& status) const;
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	bool Set_ValtanHighJumpAxeCountDraft(uint32_t countPerAlivePlayer, string& status);
	/* One user-facing Save contract: validate the joined draft, atomically
	   commit canonical split JSON/Product data when dirty, build the immutable
	   runtime bundle, and
	   request the existing two-phase live apply when it is currently safe.
	   Internal stages remain explicit for rollback and diagnostics. */
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Render (반환값을 applied에 저장)
	bool Save_ValtanProduct(string& status);
	/* Publish/apply-only continuation for a clean, already committed Valtan
	   source: validate, publish the candidate, record the activation
	   expectation and live-apply when the change class allows. Never writes
	   source. Composition Save calls this after its own single commit edge. */
	// Retry_ValtanProductPublishApply에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Apply_CommittedValtanProduct(string& status);

	/* Canonical data publish job (Run-FullPipeline.ps1 -DataOnly): every Save
	   uses the same receipt-based domain executor as the manual full pipeline,
	   pinned to the exact committed Valtan source revision. It runs as a
	   detached child process polled once per frame so a Save never stalls the
	   Client tick, and it is never terminated by a timeout because each domain
	   transaction must finish or roll back on its own. One job at a time. */
	enum class SERVER_RUNTIME_PUBLISH_STATE : uint8_t
	{
		IDLE,
		RUNNING,
		SUCCEEDED,
		FAILED,
		/* WaitForSingleObject failed, so the child may still own the
		   transaction. Keep authoring locked and never start a second job. */
		OBSERVATION_LOST,
	};
	/* Publish is always bound to one immutable canonical source receipt. The
	   child verifies this revision while holding the canonical writer admission
	   both before staging and immediately before commit completion. */
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Update_SaveState (expectedValtanSourceRevision에 Receipt.committedSourceRevision 전달)
	bool Publish_ServerRuntimeSet(const string& expectedValtanSourceRevision, string& status);
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_PublishJobs
	void Update_ServerRuntimeSetPublishJob();
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Render (반환값을 publishState에 저장)
	SERVER_RUNTIME_PUBLISH_STATE Get_ServerRuntimeSetPublishState(
		string& status, double& elapsedSeconds, string* expectedValtanSourceRevision = nullptr) const;
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload
	// SERVER_RUNTIME_PUBLISH_STATE::RUNNING 값이 m_publishJobState와 같은 경우 또는 SERVER_RUNTIME_PUBLISH_STATE::OBSERVATION_LOST 값이 m_publishJobState와 같은 경우 true를 반환한다.
	bool Is_ServerRuntimeSetPublishRunning() const
	{
		return SERVER_RUNTIME_PUBLISH_STATE::RUNNING == m_publishJobState ||
			   SERVER_RUNTIME_PUBLISH_STATE::OBSERVATION_LOST == m_publishJobState;
	}
	/* Returns the exact durable receipt eligible for Product/runtime publish.
	   After COMMIT_SUCCEEDED_REOPEN_FAILED this is the pending commit receipt,
	   not the last successfully displayed editor revision. */
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Render
	bool Get_ValtanPublishSourceRevision(string& sourceRevision, string& status) const;
	// ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload에서 combatObjectSoundBaselineBytes·combatObjectSoundCandidateBytes 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::RunValtanDraftCommand에서 combatObjectSoundBaselineBytes·combatObjectSoundCandidateBytes 값을 읽는다.
	struct VALTAN_COMPOSITION_OWNER_DRAFTS final
	{
		string patternSoundBaselineBytes;
		string patternSoundCandidateBytes;
		string combatObjectSoundBaselineBytes;
		string combatObjectSoundCandidateBytes;
		string patternShakeBaselineBytes;
		string patternShakeCandidateBytes;
		string effectV2BaselineBytes;
		string effectV2CandidateBytes;
		string effectV2ReadSetBytes;
	};
	/* Save is a durable asynchronous transaction. The immutable request is
	   staged before the child starts; callers observe one job id and consume its
	   terminal receipt exactly once on the main thread. */
	enum class VALTAN_SAVE_JOB_STATE : uint8_t
	{
		IDLE,
		RUNNING,
		SUCCEEDED,
		FAILED,
		/* The child may still own the canonical writer. This state deliberately
		   remains authoring-blocking and cannot be consumed in-process. */
		OBSERVATION_LOST,
	};
	// BalanceTool.cpp의 CBalanceTool::Get_ValtanSaveJobState에서 applyClass·candidateRevision 필드에 값을 기록한다.
	// ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Update_SaveState에서 canonicalCommitted·status 값을 읽는다.
	struct VALTAN_SAVE_JOB_RECEIPT final
	{
		uint64_t jobId = 0u;
		VALTAN_SAVE_JOB_STATE state = VALTAN_SAVE_JOB_STATE::IDLE;
		bool canonicalCommitted = false;
		bool runtimePublishRequested = false;
		string expectedSourceRevision;
		string committedSourceRevision;
		string candidateRevision;
		string applyClass;
		string status;
		vector<string> durableLogs;
	};
	/* Balance/Boss Save commits the dirty canonical draft, or publishes the
	   already-clean exact source when no write is needed. Full DataOnly starts
	   only after the caller consumes this receipt and reopens its local owners. */
	// Begin_ValtanSaveJob에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Begin_ValtanProductSave(uint64_t& jobId, string& status);
	/* Composition uses the same transaction and may add immutable Sound/Effect
	   owner pairs to the single canonical commit. */
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
	// Begin_ValtanSaveJob에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Begin_ValtanCompositionSave(
		const VALTAN_COMPOSITION_OWNER_DRAFTS& ownerDrafts, bool publishAfterSave, uint64_t& jobId, string& status);
	/* Post-commit retry never repeats a source write. */
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Publish_AfterSave
	bool Begin_ValtanProductPublishRetry(bool publishAfterSave, uint64_t& jobId, string& status);
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_PublishJobs
	void Update_ValtanSaveJob();
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Update_SaveState (반환값을 State에 저장)
	VALTAN_SAVE_JOB_STATE Get_ValtanSaveJobState(VALTAN_SAVE_JOB_RECEIPT& receipt) const;
	/* SUCCEEDED consumer order, within one main-thread callback, is exact-
	   revision check -> local owner byte accept -> Consume (returns IDLE) ->
	   Workbench/Boss graph reopen -> optional Publish_ServerRuntimeSet with the
	   same committedSourceRevision. A FAILED committed receipt must use
	   Begin_ValtanProductPublishRetry instead. */
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Update_SaveState
	bool Consume_ValtanSaveJobReceipt(uint64_t jobId, VALTAN_SAVE_JOB_RECEIPT& receipt, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
	// VALTAN_SAVE_JOB_STATE::IDLE 값이 m_valtanSaveJobState와 다른지 확인한다.
	bool Is_ValtanSaveJobBlockingAuthoring() const
	{
		return VALTAN_SAVE_JOB_STATE::IDLE != m_valtanSaveJobState;
	}
	/* Commits the Pattern split source/Product closure and optional independent
	   Sound/V2 owners through the existing shared Valtan writer generation.
	   Every candidate is staged and validated before one rollback-safe commit. */
	bool Save_ValtanCompositionProduct(const VALTAN_COMPOSITION_OWNER_DRAFTS& ownerDrafts, string& status);
	/* Action Composition owns repository authoring, not a live gameplay-only
	   candidate.  This commits the typed joined draft to the split gameplay and
	   presentation sources plus every generated Product in one shared-writer
	   transaction.  Runtime activation remains explicitly restart/version gated. */
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Save_ValtanProduct
	// stepStatus의 값을 출력 참조 status로 옮긴다.
	bool Save_ValtanCanonicalProduct(string& status);
	/* Resume only the post-commit Product path. A clean saved source is
	   validated and published without another canonical source write. If the
	   preceding canonical commit succeeded but its editor reopen failed, the
	   exact committed revision may be reopened first while its unchanged draft
	   generation is still pinned. New user edits are never discarded. */
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Render (반환값을 retried에 저장)
	bool Retry_ValtanProductPublishApply(string& status);
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Save_ValtanProduct
	// RunValtanDraftCommand에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Validate_ValtanDraft(string& status);
	// RunValtanDraftCommand에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Save_ValtanAuthoring(string& status);
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Save_ValtanProduct
	// RunValtanDraftCommand에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Publish_ValtanCandidate(string& status);
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Save_ValtanProduct
	bool Apply_ValtanRevision(string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
	// 현재 m_dirty 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_ValtanDraftDirty() const
	{
		return m_dirty;
	}
	// 대표 호출 위치 · ValtanBossTool.cpp의 CValtanBossTool::Start_BattlePatterns
	// 이 객체에 저장된 m_valtanDraftGeneration 값을 반환한다.
	uint64_t Get_ValtanDraftGeneration() const
	{
		return m_valtanDraftGeneration;
	}
	// 소유 객체의 m_valtanCandidateApplyClass에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 위치 · CAnimation_Tool::Render_ValtanPatternMaster(Animation_Tool_ValtanPanels.cpp).
	const string& Get_ValtanCandidateApplyClass() const
	{
		return m_valtanCandidateApplyClass;
	}
	/* Loads the tracked authoring documents and exercises the same serializer
	used by Save without touching disk or launching the publisher. */
	static bool Run_ReadOnlyRoundTripContractTest(string& status);

private:
	// BalanceTool.cpp의 CBalanceTool::ValidateDraft에서 characterClass 값을 읽는다.
	struct PLAYER_EDIT
	{
		string characterClass;
		uint32_t maximumHp = 0;
		uint32_t maximumResource = 0;
		uint32_t resourceRegenPerSecond = 0;
		uint32_t attackPower = 0;
		uint32_t defense = 0;
		double moveSpeed = 0.0;
		double defenseStanceMoveSpeedScale = 1.0;
		uint32_t maximumIdentity = 0;
		uint32_t identityRegenPerSecond = 0;
		uint32_t identityDrainPerSecond = 0;
		uint32_t identityStanceSwitchCost = 0;
		uint32_t identityCyclic = 0;
		string defaultStance;
	};

	// BalanceTool.cpp의 CBalanceTool::ValidateDraft에서 actionDurationMs 값을 읽는다.
	struct COMBO_STAGE_EDIT
	{
		uint32_t actionDurationMs = 0;
		uint32_t hitTimeMs = 0;
		uint32_t comboAdvanceMs = 0;
		uint32_t inputOpenMs = 0;
		uint32_t inputCloseMs = 0;
	};

	// BalanceTool.cpp의 CBalanceTool::Reload에서 rootMotionScale 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::ValidateDraft에서 comboStages·damageProfileId 값을 읽는다.
	struct SKILL_EDIT
	{
		uint32_t skillId = 0;
		string characterClass;
		string inputSlot;
		string displayName;
		string actionId;
		string skillKind;
		uint32_t staggerDamage = 0;
		uint32_t partDamage = 0;
		uint32_t counterPower = 0;
		uint32_t cooldownMs = 0;
		uint32_t actionDurationMs = 0;
		uint32_t hitTimeMs = 0;
		uint32_t resourceCost = 0;
		uint32_t identityCost = 0;
		double movementDistance = 0.0;
		optional<double> rootMotionScale;
		double maximumRange = 0.0;
		string damageProfileId;
		string effectId;
		string requiredStance;
		string setsStance;
		vector<COMBO_STAGE_EDIT> comboStages;
	};

	// 구형 패턴의 선택적 serverMotion이다. 이동이 없으면 enabled를 false로 유지하고 저장할 때 키를 생략한다.
	struct SERVER_MOTION_EDIT
	{
		bool enabled = false;
		string kind;
		string anchorId;
		double landingX = 0.0;
		double landingY = 0.0;
		double landingZ = 0.0;
		double apexHeight = 0.0;
		string travelStageId;
		uint32_t takeoffStartMs = 0;
		uint32_t takeoffEndMs = 0;
		uint32_t travelStartMs = 0;
		uint32_t travelEndMs = 0;
	};

	// BalanceTool.cpp의 CBalanceTool::RestoreValtanSavedAuthoring에서 damageRatePercent 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::FindDamageRate에서 damageProfileId·damageRatePercent 값을 읽는다.
	struct DAMAGE_EDIT
	{
		string damageProfileId;
		uint32_t damageRatePercent = 0;
	};

	// BalanceTool.cpp의 CBalanceTool::Reload에서 phasePolicyKind 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::RenderValtanPatternAuthoring에서 archetypeId·maximumHealthBars 값을 읽는다.
	struct BOSS_EDIT
	{
		string archetypeId;
		string encounterId;
		string displayName;
		uint64_t maximumHp = 0;
		uint32_t maximumHealthBars = 0;
		uint32_t attackPower = 0;
		double collisionRadius = 0.0;
		double engageDistance = 0.0;
		double moveSpeed = 0.0;
		string phasePolicyKind;
		uint32_t phasePolicyThresholdPercent = 0;
	};

	// BalanceTool.cpp의 CBalanceTool::Reload에서 allowOverlap·angleStepDegrees 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::RestoreValtanSavedAuthoring에서 allowOverlap·arenaAnchor 값을 읽는다.
	struct VALTAN_AXE_VOLLEY_EDIT final
	{
		string patternId = "VALTAN_HIGH_JUMP";
		string stageId = "AIRBORNE";
		string eventId = "event.valtan.high-jump.airborne.spawn-target-axe";
		uint32_t countPerResolvedTarget = 0u;
		string layoutKind;
		double radiusM = 0.0;
		double startAngleDegrees = 0.0;
		double angleStepDegrees = 0.0;
		bool allowOverlap = false;
		uint32_t maximumTotalObjects = 0u;
		string spawnScheduleKind;
		uint32_t spawnCount = 0u;
		uint32_t spawnFirstOffsetMs = 0u;
		uint32_t spawnIntervalMs = 0u;
		string arenaRandomKind;
		string arenaAnchor;
		uint32_t arenaRandomCount = 0u;
		double arenaRandomRadiusM = 0.0;
		double arenaHeightToleranceM = 0.0;
	};

	// 구형 Encounter v3의 patterns 한 행을 편집하는 동안 보관한다. 발탄 v4의 선택 집합과 기믹은 VALTAN_PATTERN_TREE_VIEW가 소유한다.
	struct PATTERN_EDIT
	{
		string patternId;
		string displayName;
		string actionId;
		vector<uint32_t> sourceActionIds;
		string selectionMode;
		// 패턴 후보를 거르는 갑옷과 페이즈 조건이다. 두 조건 모두 원문을 유지해야 다시 읽었을 때 같은 상태에서 선택된다.
		string armorRequirement;
		string phaseRequirement;
		// 패턴 실행 중 받는 피해를 막을지 결정한다.
		bool invulnerableWhileRunning = false;
		// NORMAL의 선택 범위와 HEALTH_BAR의 발동 줄·순서를 구분한다. 쓰지 않는 쪽은 0이다.
		uint32_t minimumHealthBar = 0;
		uint32_t maximumHealthBar = 0;
		uint32_t triggerHealthBar = 0;
		uint32_t triggerOrder = 0;
		uint32_t selectionWeight = 0;
		uint32_t maximumConsecutiveUses = 0;
		double minimumRange = 0.0;
		double maximumRange = 0.0;
		SERVER_MOTION_EDIT serverMotion;
		vector<PATTERN_STAGE_EDIT> stages;
	};

	// BalanceTool.cpp의 CBalanceTool::Save에서 bosses·damage 필드에 값을 기록한다.
	struct SERIALIZED_DRAFT_DOCUMENTS
	{
		string players;
		string skills;
		string damage;
		string bosses;
		string encounter;
	};

	// BalanceTool.cpp의 CBalanceTool::Reload에서 hasNext·next 필드에 값을 기록한다.
	struct ENCOUNTER_STATE_EDIT
	{
		string id;
		string actionId;
		string next;
		bool hasNext = false;
	};

	// BalanceTool.cpp의 CBalanceTool::ReloadValtanPatternAuthoring에서 stageCount 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::RenderValtanPatternAuthoring에서 displayName·patternId 값을 읽는다.
	struct LEGACY_PATTERN_SUMMARY final
	{
		string patternId;
		string displayName;
		string actionId;
		string selectionMode;
		string phaseRequirement;
		uint32_t selectionWeight = 0u;
		uint32_t stageCount = 0u;
	};

	enum class VALTAN_SOURCE_JOIN_STATE : uint8_t
	{
		SPLIT_SOURCE_INCOMPLETE,
		SPLIT_SOURCE_UNVERIFIED,
		JOINED_VALIDATED,
		END
	};

	/* The two authoring lanes have different owners even while the transition
	   pipeline still projects them through one internal v2 document.  Keep the
	   physical source identities and the admitted joined closure separate so
	   the UI can never report a hash-only source manifest as a successful join. */
	// BalanceTool.cpp의 CBalanceTool::Update_ValtanSaveJob에서 diagnostic·gameplayRevision 필드에 값을 기록한다.
	// BalanceTool.cpp의 CBalanceTool::QueryValtanSourceRevision에서 gameplayRevision 값을 읽는다.
	struct VALTAN_SOURCE_JOIN_STATUS final
	{
		string gameplaySourcePath = "Data/Valtan/Valtan.gameplay.json";
		string presentationSourcePath = "Data/Valtan/Valtan.presentation.json";
		string gameplayRevision;
		string presentationRevision;
		string repositoryRevision;
		string joinedRevision;
		string diagnostic;
		VALTAN_SOURCE_JOIN_STATE state = VALTAN_SOURCE_JOIN_STATE::SPLIT_SOURCE_INCOMPLETE;
	};

	// 구형 패턴의 한 행을 새 임시 객체에 읽는다. 오류가 나면 Reload가 해당 객체와 임시 목록을 함께 폐기한다.
	static bool Read_LegacyServerMotion(const DATA_JSON_VALUE& value, SERVER_MOTION_EDIT& motion);
	static bool Read_LegacyPatternStage(const DATA_JSON_VALUE& value, PATTERN_STAGE_EDIT& stage);
	static bool Read_LegacyPattern(const DATA_JSON_VALUE& value, PATTERN_EDIT& row);
	bool Reload();
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Begin_ValtanSaveJob
	bool Require_ValtanAuthoringAdmission(const char* operation, string& status) const;
	// 구형 문서 비교에만 사용하는 직렬화 경로다. 현행 발탄 저장은 Begin_ValtanCompositionSave에서 처리한다.
	static void Write_LegacyServerMotion(std::ostream& encounter, const SERVER_MOTION_EDIT& motion);
	static void Write_LegacyPatternStage(std::ostream& encounter, const PATTERN_STAGE_EDIT& stage);
	static void Write_LegacyPattern(std::ostream& encounter, const PATTERN_EDIT& pattern);
	bool Save(SERIALIZED_DRAFT_DOCUMENTS* readOnlyCapture = nullptr);
	static bool Is_ValidPatternSelection(const PATTERN_EDIT& pattern, uint32_t maximumHealthBars);
	bool ValidateDraft(string& status) const;
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderBossEditor
	static void NormalizePatternStageForShape(PATTERN_STAGE_EDIT& stage);
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderBossEditor
	static void NormalizePatternStagePush(PATTERN_STAGE_EDIT& stage);
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Save
	bool RunPipeline(
		const wchar_t* scriptName, const wchar_t* arguments, string& status, string* capturedOutput = nullptr) const;
	// 비동기 작업은 폴링·영수증 확인을 위해 로그를 보관하고, 동기 호출은 결과를 읽은 뒤 임시 로그를 지운다.
	enum class PIPELINE_LOG_STORAGE : uint8_t
	{
		DURABLE_JOB,
		TEMPORARY_CAPTURE
	};
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::RunPipeline
	bool LaunchPipelineProcess(
		const wchar_t* scriptName,
		const wchar_t* arguments,
		void*& outProcessHandle,
		std::filesystem::path& outOutputPath,
		string& status,
		PIPELINE_LOG_STORAGE logStorage = PIPELINE_LOG_STORAGE::DURABLE_JOB) const;
	// 프레임은 진행 상황만 확인하며, 실제 저장과 교체 실패 시 복구는 자식 프로세스가 맡는다.
	void* m_pCatalogProcess = nullptr;
	std::filesystem::path m_CatalogLog;
	string m_strCatalogStatus;
	bool m_bCatalogSave = false;

	void* m_publishJobProcess = nullptr;
	std::filesystem::path m_publishJobOutputPath;
	string m_publishJobExpectedRevision;
	uint64_t m_publishJobStartTick = 0u;
	bool m_publishJobWarned = false;
	SERVER_RUNTIME_PUBLISH_STATE m_publishJobState = SERVER_RUNTIME_PUBLISH_STATE::IDLE;
	string m_publishJobStatus;
	enum class VALTAN_SAVE_JOB_PHASE : uint8_t
	{
		NONE,
		SAVE_COMMAND_RUNNING,
		WAITING_RELOAD_MANIFEST_ADMISSION,
		RELOAD_MANIFEST_RUNNING,
	};
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Begin_ValtanProductSave
	bool Begin_ValtanSaveJob(
		bool commitCanonical,
		bool publishAfterSave,
		const VALTAN_COMPOSITION_OWNER_DRAFTS* ownerDrafts,
		uint64_t& jobId,
		string& status,
		bool sourceOnly = false);
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Begin_ValtanSaveJob
	// ownerDrafts의 combatObjectSoundBaselineBytes·combatObjectSoundCandidateBytes·effectV2BaselineBytes 값을 입력으로 사용한다.
	bool Launch_ValtanSaveCommand(
		bool commitCanonical, const VALTAN_COMPOSITION_OWNER_DRAFTS* ownerDrafts, string& status);
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Update_ValtanSaveJob
	bool TryLaunch_ValtanSaveReloadManifest(string& status);
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Update_ValtanSaveJob
	void Fail_ValtanSaveJob(string status, bool observationLost = false);
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Begin_ValtanSaveJob
	void Reset_ValtanSaveJob();
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Update_ValtanSaveJob
	bool Complete_ValtanCandidateActivation(string& status);
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload
	bool QueryValtanSourceRevision(
		string& sourceRevision, string& authoringRevision, VALTAN_SOURCE_JOIN_STATUS& sourceJoin, string& status) const;
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::RunValtanDraftCommand
	bool BuildValtanDraftPatch(string& output, string& status) const;
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::Validate_ValtanDraft
	// pOwnerDrafts의 combatObjectSoundBaselineBytes·combatObjectSoundCandidateBytes·effectV2BaselineBytes 값을 입력으로 사용한다.
	bool RunValtanDraftCommand(
		const wchar_t* mode, string& status, const VALTAN_COMPOSITION_OWNER_DRAFTS* pOwnerDrafts = nullptr);
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Apply_ValtanRevision
	bool RequestValtanHotReload(string& status);
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderValtanDecisionTrace
	bool RequestValtanDecisionTrace(uint32_t serverTick, bool force, string* status = nullptr);
	void RenderPlayerEditor();
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Render
	void RenderBossEditor();
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderBossEditor
	void RenderValtanPatternAuthoring();
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderValtanPatternAuthoring
	void RenderValtanSourceJoinStatus() const;
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderValtanPatternAuthoring
	void RenderValtanManagedPattern(VALTAN_PATTERN_VIEW& pattern, const char* groupLabel, size_t stableIndex);
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload
	// stagedTree의 값을 출력 참조 patternTree로 옮긴다.
	bool ReloadValtanPatternAuthoring(
		const CValtanCanonicalProductReadAdmission& canonicalAdmission,
		const DATA_JSON_VALUE& encounterRoot,
		VALTAN_PATTERN_TREE_VIEW& patternTree,
		vector<LEGACY_PATTERN_SUMMARY>& legacyPatterns,
		string& patternStatus,
		string& status);
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Reload
	// savedPatternTree의 값을 출력 참조 patternTree로 옮긴다.
	bool RestoreValtanSavedAuthoring(
		vector<DAMAGE_EDIT>& damageProfiles,
		vector<BOSS_EDIT>& bosses,
		VALTAN_PATTERN_TREE_VIEW& patternTree,
		VALTAN_AXE_VOLLEY_EDIT& axeVolley,
		const string& sourceRevision,
		const string& authoringRevision,
		string& status) const;
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::Render
	void RenderLiveVerification();
	// 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderLiveVerification (serverTick에 player.iServerTick 전달)
	void RenderValtanDecisionTrace(uint32_t serverTick);
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderBossEditor
	void RenderBasis(const string& document, const string& targetId, const string& field) const;
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderValtanManagedPattern (damageProfileId에 stage.strServerDamageProfileId 전달)
	uint32_t* FindDamageRate(const string& damageProfileId);
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::ValidateDraft
	const uint32_t* FindDamageRate(const string& damageProfileId) const;
	// 대표 호출 위치 · BalanceTool.cpp의 CBalanceTool::RenderBossEditor
	void MarkDirty(bool changed);
	void* m_valtanSaveJobProcess = nullptr;
	unique_ptr<CValtanCanonicalProductReadAdmission> m_valtanSaveJobReadAdmission;
	std::filesystem::path m_valtanSaveJobDirectory;
	std::filesystem::path m_valtanSaveJobResultPath;
	std::filesystem::path m_valtanSaveJobCurrentOutputPath;
	vector<std::filesystem::path> m_valtanSaveJobOutputPaths;
	uint64_t m_valtanSaveJobNextId = 1u;
	uint64_t m_valtanSaveJobId = 0u;
	uint64_t m_valtanSaveJobDraftGeneration = 0u;
	uint64_t m_valtanSaveJobStartTick = 0u;
	bool m_valtanSaveJobWarned = false;
	bool m_valtanSaveJobCommitCanonicalRequested = false;
	bool m_valtanSaveJobCanonicalCommitted = false;
	bool m_valtanSaveJobPublishAfterSave = true;
	bool m_valtanSaveJobSourceOnly = false;
	string m_valtanSaveJobExpectedSourceRevision;
	string m_valtanSaveJobCommittedSourceRevision;
	string m_valtanSaveJobCandidateRevision;
	string m_valtanSaveJobApplyClass;
	string m_valtanSaveJobStatus;
	VALTAN_SAVE_JOB_STATE m_valtanSaveJobState = VALTAN_SAVE_JOB_STATE::IDLE;
	VALTAN_SAVE_JOB_PHASE m_valtanSaveJobPhase = VALTAN_SAVE_JOB_PHASE::NONE;
	/* Non-empty only while Update_ValtanSaveJob performs a verified, shared-lock
	   canonical reload. Normal Reload still obtains its identity from the
	   source-manifest command. */
	string m_valtanVerifiedReloadSourceRevision;
	VALTAN_SOURCE_JOIN_STATUS m_valtanVerifiedReloadSourceJoin;

	shared_ptr<CBalanceTestPanel> m_commonPanel;
	bool m_commonVisible = false;
	vector<PLAYER_EDIT> m_players;
	vector<SKILL_EDIT> m_skills;
	vector<DAMAGE_EDIT> m_damageProfiles;
	vector<BOSS_EDIT> m_bosses;
	vector<PATTERN_EDIT> m_patterns;
	vector<ENCOUNTER_STATE_EDIT> m_encounterStates;
	VALTAN_PATTERN_TREE_VIEW m_valtanPatternTree;
	// BalanceTool.cpp의 CBalanceTool::Clone_ValtanSummonDraft에서 sourceArchetypeId 값을 읽는다.
	struct SUMMON_CLONE final
	{
		string sourceArchetypeId, archetypeId;
	};
	vector<SUMMON_CLONE> m_valtanSummonClones;
	vector<DAMAGE_EDIT> m_loadedDamageProfiles;
	vector<BOSS_EDIT> m_loadedBosses;
	VALTAN_PATTERN_TREE_VIEW m_loadedValtanPatternTree;
	VALTAN_AXE_VOLLEY_EDIT m_valtanAxeVolley;
	VALTAN_AXE_VOLLEY_EDIT m_loadedValtanAxeVolley;
	vector<LEGACY_PATTERN_SUMMARY> m_legacyPatterns;
	string m_valtanPatternStatus;
	string m_valtanSourceRevision;
	unordered_map<string, string> m_valtanSourceOwnerBaselines;
	string m_valtanAuthoringRevision;
	string m_valtanCandidateRevision;
	string m_valtanCandidateApplyClass;
	/* Durable CommitCanonicalDraft success may precede an in-process reopen
	   failure. Keep that exact receipt separate from dirty authoring state so a
	   typed retry can reopen it once, but only while no later edit advanced the
	   draft generation. */
	string m_valtanCommittedRevisionPendingReopen;
	uint64_t m_valtanCommittedReopenDraftGeneration = 0u;
	VALTAN_SOURCE_JOIN_STATUS m_valtanSourceJoin;
	/* The editable snapshot and its command authority are separate. A failed
	   reload preserves the last-good Balance/Workbench rows for inspection but
	   revokes every mutation until one complete canonical reload commits. */
	VALTAN_VIEW_ADMISSION m_eValtanViewAdmission = VALTAN_VIEW_ADMISSION::UNLOADED;
	bool m_valtanDraftValidated = false;
	string m_encounterId;
	string m_encounterBossArchetypeId;
	string m_encounterAuthority;
	string m_encounterIntroPatternId;
	uint32_t m_fixedTickHz = 30;
	unordered_map<string, string> m_basisByField;
	size_t m_selectedPlayer = 0;
	size_t m_selectedBoss = 0;
	bool m_showPlayers = true;
	bool m_dirty = false;
	uint64_t m_valtanDraftGeneration = 1u;
	mutable shared_ptr<const VALTAN_EDIT_SNAPSHOT> m_valtanHistorySnapshot;
	mutable uint64_t m_valtanHistoryGeneration = ~uint64_t{0};
	bool m_reloadConfirmationOpen = false;
	bool m_initializationAttempted = false;
	bool m_initialized = false;
	bool m_open = true;
	bool m_focusPending = false;
	string m_status;
	uint32_t m_valtanDecisionTraceRequestSequence = 0u;
	uint32_t m_valtanDecisionLastQueryServerTick = 0u;

};

NS_END
