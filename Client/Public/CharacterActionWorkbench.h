#pragma once

#include "Client_StdDefines.h"
#include "DeveloperToolCommands.h"

// 캐릭터 스킬의 통합 리소스·타임라인 편집과 모델 미리보기를 공용 Workbench 세션으로 제공한다.

#include "Loading_CharacterEffectCue.h"
#include "Loading_CharacterSkillBinding.h"
#include "CharacterActionCombatDocument.h"
#include "CompositionResourceTree.h"
#include "CompositionWorkbenchSession.h"
#include "CompositionModel.h"
#include "SoundCueCatalog.h"

NS_BEGIN(Engine)
class CCamera;
NS_END
NS_BEGIN(Client)

class CAnimation_Tool;
class CCharacterPreviewPanel;
class CEffectAuthoringSequencer;
class CBoneAnimationWorkbench;
class CCharacterModelWorkbench;

class CCharacterActionWorkbench final : public ICompositionWorkbenchSession, public ISequencerDocument
{
public:
	CCharacterActionWorkbench(
		shared_ptr<CCharacterPreviewPanel> panel,
		shared_ptr<CEffectAuthoringSequencer> sequencer,
		CAnimation_Tool* animationTool);
	~CCharacterActionWorkbench() override;

public:
	// 이 세션의 원본과 선택을 수정하는 명령은 같은 도메인 객체가 처리한다.
	ISequencerDocument& Get_EditCommands() noexcept override
	{
		return *this;
	}
	bool Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION action, string& status) override;
	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::Begin_WorkbenchFrame
	void Begin_WorkbenchFrame() override;
	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::Render_ContentPane
	void Render_ContentPane(COMPOSITION_WORKBENCH_PANE pane) override;
	void Render_SelectedBoxDetail(BOX_DETAIL_HOST host) override;
	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::End_WorkbenchFrame
	void End_WorkbenchFrame() override;
	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::Consume_WorkbenchViewRequest
	COMPOSITION_WORKBENCH_VIEW_REQUEST Consume_WorkbenchViewRequest() override;
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Load_Class
	void On_WorkbenchDeactivated() override;
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::On_LevelChanged
	void On_LevelChanged();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	void Update(float dt, bool active);
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Sequencer
	bool Consume_InteractionRequest();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectAuthoringTools
	void Set_Camera(const shared_ptr<Engine::CCamera>& camera);
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Ensure_CharacterCompositionSession
	void Set_AuthoringCommands(ISequencerAuthoringCommands& commands);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_AnimationResources (반환값을 canAppend에 저장)
	bool Can_AppendCompositionAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE& resource, bool replace, string& status) const override;
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_AnimationResources
	bool Append_CompositionAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE& resource, bool replace, string& status) override;

	// 재정의하는 가상 함수 · ISequencerDocument::Execute_CompositionEdit
	bool Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND command, string& status) override;
	// 재정의하는 가상 함수 · ISequencerDocument::Insert_CompositionTransfer
	bool Insert_CompositionTransfer(const COMPOSITION_TRANSFER& transfer, string& status) override;

private:
	// STAGE, GAP and TIMING rows are synthetic read-only mirrors of PlayerSkills;
	// they never own a saved id and keep the existing kinds' indices stable.
	enum class ROW_KIND
	{
		ANIMATION,
		EFFECT,
		SOUND,
		SHAKE,
		COLLIDER,
		LOGIC,
		RESULT,
		STAGE,
		GAP,
		TIMING
	};
	// Fixed lane order mirrors the Boss workbench strip.
	enum class LANE : size_t
	{
		STAGE,
		ANIMATION,
		LOGIC,
		EFFECT,
		COLLIDER,
		SOUND,
		CAMERA,
		COUNT
	};
	// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Rebuild_Rows에서 editable·source 필드에 값을 기록한다.
	// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Timeline에서 duration·editable 값을 읽는다.
	struct ROW final
	{
		ROW_KIND kind = ROW_KIND::ANIMATION;
		string id, label, clip, asset, detail;
		uint32_t start = 0u, duration = 1u, stage = 0u;
		LANE lane = LANE::ANIMATION;
		uint32_t source = 0u; // Cue rows: authored source ms inside the model clip.
		bool editable = false, warning = false;
	};
	// Server truth read from Data/Balance/PlayerSkills.json (skill row or one
	// comboStages row). The Workbench displays it and never writes it.
	// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Load_SkillTimings에서 combo 필드에 값을 기록한다.
	// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Collider_LimitMs에서 actionDurationMs·combo 값을 읽는다.
	struct STAGE_TIMING final
	{
		uint32_t actionDurationMs = 0u, hitTimeMs = 0u, comboAdvanceMs = 0u;
		uint32_t inputOpenMs = 0u, inputCloseMs = 0u;
		bool combo = false;
	};
	// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_StageDetail에서 지역 선언에 쓰는 형식이다.
	struct STAGE_SUMMARY final
	{
		uint32_t startMs = 0u, clipEndMs = 0u, actionDurationMs = 0u;
		bool hasTiming = false;
	};
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_ContentPane
	void Render_Actions();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Actions
	void Render_CreateSkills();
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Select_Action
	bool Open_Composition(bool loadSaved = false);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_ContentPane
	bool Save_Composition();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_ContentPane
	void Render_Timeline();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_ContentPane
	void Render_Resources();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Resources
	void Render_AnimationResources();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Timeline
	void Open_LaneResources(LANE lane);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Resources
	void Render_LogicResources();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Resources
	void Render_EffectResources();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Resources
	void Render_ColliderResources();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Resources
	void Render_SoundResources();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Resources
	void Render_CameraResources();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Resources
	void Render_PatternResources();
	// Render_ContentPane과 Render_SelectedBoxDetail에서 호출한다.
	void Track_WorkbenchFocus(COMPOSITION_WORKBENCH_PANE pane);
	void Render_Details();
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Timeline
	void Render_Transport();
	bool Duplicate_AnimationClip(const string& occurrenceId);
	bool Remove_AnimationClip(const string& occurrenceId);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Details
	void Render_CombatDetail(const ROW& row);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Details
	void Render_AnimationDetail(const ROW& row);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Details
	void Render_StageDetail(const ROW& row);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Details
	void Render_SoundDetail(const ROW& row);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Details
	void Render_CueOwnerSection(const ROW& row);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_CueOwnerSection
	void Render_CueEditor(const ROW& row);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Actions (skillId에 first->iSkillId 전달)
	bool Select_Action(int classIndex, uint32_t skillId, optional<uint32_t> stage);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Select_Action
	bool Load_Class(int classIndex);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Reload_Selected
	bool Load_SkillTimings();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::End_WorkbenchFrame
	bool Reload_Selected();
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Select_Action
	bool Rebuild_Rows();
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Timeline
	bool Prepare_Preview();
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Select_Action
	bool Restore_PreviewTarget();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::End_WorkbenchFrame
	bool Save_Bindings();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::End_WorkbenchFrame
	bool Save_Combat();
	// Collider and Sound rows are created and retired through their own data
	// owners; this Workbench only stages the request and re-reads the result.
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::End_WorkbenchFrame
	bool Add_Collider();
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::End_WorkbenchFrame
	bool Remove_Collider(const string& colliderId);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Remove_Sound
	bool Refresh_Cues();
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Apply_BoxGesture (eventName에 moved.asset 전달)
	bool Apply_SoundEdit(const ROW& row, uint32_t startMs, const string& eventName);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_SoundDetail
	bool Remove_Sound(const ROW& row);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_SoundResources
	bool Add_SoundAtPlayhead(const string& eventName);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Apply_BoxGesture
	bool Sound_SourceMs(const ROW& row, int deltaMs, uint32_t& sourceMs) const;
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Add_Collider (반환값을 clock에 저장)
	uint32_t Playhead_Ms() const;
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Load_Class
	bool Has_Draft() const;
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Remove_Sound
	bool Target_IsCurrent() const;
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Rebuild_Rows
	bool Clip_Duration(const ANIMATION_SKILL_CLIP& clip, uint32_t& duration) const;
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Rebuild_Rows (반환값을 timing에 저장)
	const STAGE_TIMING* Stage_Timing(uint32_t stage) const;
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Apply_BoxGesture (stage에 candidate.iStageIndex 전달)
	uint32_t Collider_LimitMs(uint32_t stage) const;
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_SoundDetail (eventName에 row.asset 전달)
	bool Preview_Sound(const string& eventName);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Preview_Sound
	void Stop_SoundPreview();
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Find_Clip
	ANIMATION_SKILL_BINDING* Selected_Binding();
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Sound_SourceMs (반환값을 binding에 저장)
	const ANIMATION_SKILL_BINDING* Selected_Binding() const;
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Apply_BoxGesture (반환값을 clip에 저장)
	ANIMATION_SKILL_CLIP* Find_Clip(const string& id);
	// 대표 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Apply_BoxGesture
	void Move_Clip(const string& id, int direction);
	// 호출 위치 · CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Timeline
	void Apply_BoxGesture(const string& id, ROW_KIND kind, int gesture, int deltaMs);

	shared_ptr<CCharacterPreviewPanel> m_Panel;
	shared_ptr<CEffectAuthoringSequencer> m_Sequencer;
	CAnimation_Tool* m_AnimationTool = nullptr;
	unique_ptr<CBoneAnimationWorkbench> m_BoneEditor;
	unique_ptr<CCharacterModelWorkbench> m_ModelEditor;
	bool m_ModelMode = false;
	bool m_CompositionMode = true;
	bool m_CompositionReady = false;
	bool m_CompositionResourcesFocused = false;
	ISequencerAuthoringCommands* m_pAuthoring = nullptr;
	ANIMATION_SKILL_BINDING_DOCUMENT m_Bindings;
	ANIMATION_SKILL_BINDING m_CompositionBaselineBinding;
	string m_CompositionCueBaseline;
	ANIMATION_EFFECT_CUE_DOCUMENT m_Cues;
	CCharacterActionCombatDocument m_Combat;
	vector<CHARACTER_ACTION_COMBAT_ROW> m_CombatRows;
	vector<string> m_ClipNames, m_EffectIds;
	vector<ROW> m_Rows;
	// Rebuild_Rows가 commit한 m_Rows와 최소 box 시간에만 의존한다. 화면 위치/scroll은 보관하지 않는다.
	// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Timeline에서 minimumMs·ready 필드에 값을 기록한다.
	// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_Timeline에서 laneFirstRow·totalRows 값을 읽는다.
	struct TIMELINE_DISPLAY_CACHE final
	{
		bool ready = false;
		uint64_t minimumMs = 0u;
		array<size_t, static_cast<size_t>(LANE::COUNT)> laneFirstRow{};
		vector<size_t> displayRows;
		size_t totalRows = 0u;
	} m_TimelineDisplay;
	// CCharacterActionWorkbench::ANIMATION_RESOURCE_CACHE가 skills의 원소로 보관한다. 한 원소에는 skillId, inputSlot 값이 함께 들어간다.
	struct RESOURCE_SKILL_LABEL final
	{
		uint32_t skillId;
		string inputSlot, displayName;
	};
	// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_AnimationResources에서 query 필드에 값을 기록한다.
	// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_AnimationResources에서 query·skills 값을 읽는다.
	struct ANIMATION_RESOURCE_CACHE final
	{
		COMPOSITION_RESOURCE_TREE_NODE tree;
		vector<string> clips;
		vector<RESOURCE_SKILL_LABEL> skills;
		string query;
	} m_AnimationResources;
	// 값만 보유하는 UI 파생 자료다. binding/model 변경과 검색/skill 표시명 변경을 각각 검사한다.
	bool m_AnimationResourcesDirty = true;
	// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Render_SoundResources에서 id 값을 읽는다.
	struct NAMED_RESOURCE_ROW final
	{
		string id, label;
	};
	// CharacterActionWorkbench.cpp의 CCharacterActionWorkbench::Load_Class에서 dirty 필드에 값을 기록한다.
	struct NAMED_RESOURCE_CACHE final
	{
		COMPOSITION_RESOURCE_TREE_NODE tree;
		vector<NAMED_RESOURCE_ROW> rows;
		bool dirty = true;
	} m_EffectResources, m_SoundResources;
	unordered_map<uint32_t, vector<STAGE_TIMING>> m_SkillTimings;
	vector<STAGE_SUMMARY> m_StageSummaries;
	CSoundCueCatalog::EVENT_VARIANTS m_SoundEvents;
	vector<string> m_SoundEventNames;
	string m_Asset, m_Baseline, m_Status, m_CueStatus, m_SoundStatus, m_SelectedRow;
	string m_SelectedResource, m_CueEditorClip;
	// Deferred owner mutations: the render pass only records the request so no
	// draft row is erased while the lanes or the resource lists are drawn.
	string m_RemoveCollider, m_SoundEditRow, m_SoundEditEvent;
	uint32_t m_SoundEditStartMs = 0u;
	int m_ClassIndex = -1;
	int m_CreateClass = 0;
	uint32_t m_CreateSkill = 0u;
	string m_CreateClip;
	uint32_t m_SkillId = 0u, m_Duration = 1u, m_CanvasMs = 1u, m_PreviewClock = 0u;
	optional<uint32_t> m_Stage;
	uint64_t m_Generation = 0u, m_SoundPreviewHandle = 0u;
	float m_Zoom = 120.f;
	bool m_BindingsDirty = false, m_CombatDirty = false, m_RowsDirty = false;
	bool m_PreviewDirty = true, m_Interaction = false, m_CatalogLoaded = false;
	bool m_SaveBindings = false, m_SaveCombat = false, m_Reload = false;
	bool m_EffectInventoryLoaded = false, m_TimingsLoaded = false, m_CombatPublishPending = false;
	bool m_AddCollider = false;
	char m_Search[160]{}, m_AnimationSearch[160]{};
	optional<COMPOSITION_TRACK> m_RequestedResourceTrack;
	COMPOSITION_WORKBENCH_VIEW_REQUEST m_ViewRequest;
	string m_DragId;
	ROW_KIND m_DragKind = ROW_KIND::ANIMATION;
	int m_DragGesture = 0;
	float m_DragX = 0.f;

};
NS_END
