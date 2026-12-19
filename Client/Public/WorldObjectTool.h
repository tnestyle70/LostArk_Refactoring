#pragma once

#include "Client_StdDefines.h"
#include "DeveloperToolCommands.h"

// 월드 오브젝트·모션의 편집 상태와 공용 시퀀서 연동·미리보기·저장·게시 계약을 선언한다.

#include "CompositionEditing.h"
#include "WorldSequenceDocument.h"
#include "WorldSequencePlayer.h"
#include "PhysicalResourceCatalog.h"
#include "CompositionResourceTree.h"
#include "EffectV2_Catalog.h"
#include "EffectAuthoringResourceTree.h"
#include "CompositionWorkbenchSession.h"
#include "EditorUndoHistory.h"

NS_BEGIN(Client)

class CLevel_KoukuSaydonArena;
struct WORLD_OBJECT_TRAVEL_DRAFT;

class CWorldObjectTool final : public ICompositionWorkbenchSession, public ISequencerDocument
{
public:
	~CWorldObjectTool();

public:
	// 이 세션의 원본과 선택을 수정하는 명령은 같은 도메인 객체가 처리한다.
	ISequencerDocument& Get_EditCommands() noexcept override
	{
		return *this;
	}
	bool Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION action, string& status) override;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Open_ObjectMotion
	void Open();
	// Select stable authoring IDs without reloading or saving an existing draft.
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Sequencer (objectId에 request.strObjectId 전달)
	bool Open_ObjectMotion(
		const string& objectId,
		const string& instanceId,
		string& status,
		const optional<CWorldSequencePlayer::OBJECT_PLACEMENT>& previewPlacement = {},
		const string& patternId = {},
		const string& occurrenceId = {},
		bool sequenceWorkspace = false,
		bool explicitPlacement = false,
		bool focusAnimationClips = false);
	// 대표 호출 위치 · DevTool_Manager.cpp의 CDevTool_Manager::Deactivate_Authoring
	void Deactivate();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_WorldObjectAuthoring
	void Update(f32_t seconds, bool_t active);
	void Render();
	void Render_QuickTransformTuning(const string& objectId, const string& instanceId);
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	void Render_BingoSizeTuning();
	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::Begin_WorkbenchFrame
	void Begin_WorkbenchFrame() override;
	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::Render_ContentPane
	void Render_ContentPane(COMPOSITION_WORKBENCH_PANE pane) override;
	void Render_SelectedBoxDetail(BOX_DETAIL_HOST host) override;
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
	void End_WorkbenchFrame() override;
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::End_WorkbenchFrame
	bool Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND command, string& status) override;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::End_WorkbenchFrame
	bool Insert_CompositionTransfer(const COMPOSITION_TRANSFER& transfer, string& status) override;
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Append_CompositionAnimationResource
	bool Can_AppendCompositionAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE& resource, bool replace, string& status) const override;
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Insert_CompositionTransfer
	bool Append_CompositionAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE& resource, bool replace, string& status) override;
	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::On_WorkbenchDeactivated
	// 워크벤치 비활성화 시 진행 중인 편집 제스처를 끝내고 타임라인 드래그·재생 미리보기·선택한 미리보기 대상을 정리한다.
	void On_WorkbenchDeactivated() override
	{
		Deactivate();
	}
	// 현재 m_Open 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Open() const
	{
		return m_Open;
	}
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Sequencer
	bool Consume_InteractionRequest();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_AuthoringPreviews
	// m_PreviewActive, m_PreviewPreparationPending, m_ServerStopRequested가 참 또는 m_PendingServerPatternId.empty()가 거짓인 조건이 하나라도 맞으면 true다.
	bool Has_ActivePreviewOrRequest() const
	{
		return m_PreviewActive || m_PreviewPreparationPending || m_ServerStopRequested ||
			   !m_PendingServerPatternId.empty();
	}
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_WorldObjectAuthoring
	// m_PendingServerPatternId의 값을 출력 참조 patternId로 옮긴다.
	bool Consume_ServerPlayRequest(string& patternId, uint32_t& sourceRevision);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_WorldObjectAuthoring
	// false 값을 m_ServerStopRequested에 기록한다.
	bool Consume_ServerStopRequest();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_WorldObjectAuthoring
	// pending 값을 m_ServerPreparationPending에 보관한다.
	void Set_ServerPlayPreparationPending(bool pending);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_WorldObjectAuthoring
	// 서버 재생 요청 결과를 설명하는 문구를 월드 오브젝트 도구의 전용 상태 문자열에 저장한다.
	void Set_ServerPlayStatus(string status);
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Connect_WorldObjectCompositionCallbacks
	void Set_AuthoringCommands(ISequencerAuthoringCommands& commands);
	// Only a saved document may become a Workbench resource inventory.
	// 월드 오브젝트 도구가 준비된 경우에만 마지막 저장 문서의 주소를 빌려준다. 준비 전에는 nullptr다.
	const CWorldSequenceDocument* Get_SavedDocument() const
	{
		return m_Ready ? &m_SavedDocument : nullptr;
	}
	/* The in-edit document the tool already previews with. Only the integrated
       authoring preview consumes it; product playback and publish keep the
       saved document above. */
	// 대표 호출 위치 · SequencerPreviewOwnership.cpp의 CDevTool_Manager::Refresh_WorldObjectResources
	// m_Ready 조건을 만족하는 경우 &Preview_Document()를 반환한다. 그 밖에는 nullptr를 반환한다.
	const CWorldSequenceDocument* Get_AuthoringDraftDocument() const
	{
		return m_Ready ? &Preview_Document() : nullptr;
	}
	// 호출 위치 · SequencerPreviewOwnership.cpp의 CDevTool_Manager::Refresh_WorldObjectResources
	// 이 객체에 저장된 m_SavedGeneration 값을 반환한다.
	uint64_t Get_SavedGeneration() const
	{
		return m_SavedGeneration;
	}
	/* publishRuntime=false saves the authoring sources and stops there, so the
       integrated cutscene Save cannot also run the Area publisher or the
       linked battle pattern publish. The default keeps the standalone Save. */
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Toolbar
	bool Save_Source(bool publishRuntime = true);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_PublishButton
	bool Publish_Source();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Commit_TimelineDrag (expectedStartMs에 edit.originalStart 전달)
	bool Edit_AnimationTimeline(
		const string& instanceId,
		const string& slotId,
		const string& clipName,
		uint32_t expectedStartMs,
		uint32_t startMs,
		uint32_t sourceInMs,
		uint32_t sourceOutMs,
		string& status);
	// The integrated Animation lane stores this owner's immutable draft beside
	// its Composition snapshot. Restore rejects intervening Object edits.
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Restore_TimelineHistory (반환값을 current에 저장)
	shared_ptr<const CWorldSequenceDocument> Capture_TimelineHistory(bool prepare = false);
	// 호출 위치 · SequencerPreviewOwnership.cpp의 CDevTool_Manager::Refresh_WorldObjectResources 내부 람다
	bool Restore_TimelineHistory(
		const shared_ptr<const CWorldSequenceDocument>& expected,
		const shared_ptr<const CWorldSequenceDocument>& desired,
		string& status);
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	// 현재 m_Dirty 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_Dirty() const noexcept
	{
		return m_Dirty;
	}
	// 소유 객체의 m_Status에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_Status() const noexcept
	{
		return m_Status;
	}

private:
	// 목록에서 고른 Object/Motion과 그 안에서 누른 박스를 구분한다. 선택과 Undo 사본이 같은 값을 쓴다.
	enum class BOX_KIND : uint8_t
	{
		TRANSFORM,
		ANIMATION,
		EFFECT,
		COLLIDER,
		STAGE,
		NONE
	};
	// WorldObjectTool.cpp의 CWorldObjectTool::Capture_HistoryState에서 animation·boxKind 필드에 값을 기록한다.
	// WorldObjectTool.cpp의 CWorldObjectTool::Apply_HistoryState에서 animation·boxKind 값을 읽는다.
	struct HISTORY_STATE
	{
		shared_ptr<const CWorldSequenceDocument> document;
		string object, group, instance, folder, resourceAnchor, selectionAnchor;
		set<string> resources, editedMotions;
		size_t track = 0, animation = 0, effect = 0, collider = 0, key = 0;
		BOX_KIND boxKind = BOX_KIND::NONE;
		float clockMs = 0.f;
		string previewObject, pattern, occurrence;
		optional<CWorldSequencePlayer::OBJECT_PLACEMENT> previewPlacement, editedPlacement;
		bool sequenceWorkspace = false, previewAtCharacter = false;
		uint64_t savedGeneration = 0;
		map<string, vector<uint32_t>> emissionOrigins;
	};
	// WorldObjectTool.cpp의 CWorldObjectTool::Edit_AnimationTimeline에서 지역 선언에 쓰는 형식이다.
	struct HISTORY_SCOPE
	{
		CWorldObjectTool& owner;
		// 편집 범위에 진입할 때 월드 오브젝트 도구의 이력 프레임을 시작한다.
		explicit HISTORY_SCOPE(CWorldObjectTool& value) : owner(value)
		{
			owner.Begin_HistoryFrame();
		}
		// 편집 범위를 벗어날 때 이력 프레임을 끝내 그 범위의 변경을 되돌리기 단위로 마무리한다.
		~HISTORY_SCOPE()
		{
			owner.End_HistoryFrame();
		}
	};
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source
	HISTORY_STATE Capture_HistoryState();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
	void Begin_HistoryFrame();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::End_WorkbenchFrame
	void End_HistoryFrame();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Update
	void Finish_HistoryGesture(bool force = false);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Restore_TimelineHistory
	bool Apply_HistoryState(const HISTORY_STATE& state);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Toolbar
	void Render_HistoryControls(const char* id);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Load_Source
	void Remember_HistoryPlacementBaseline();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source
	void Remember_HistorySave();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Apply_HistoryState (sequence에 state.sequenceWorkspace 전달)
	static string History_PlacementKey(const string& pattern, const string& occurrence, bool sequence);
	CEditorUndoHistory<HISTORY_STATE> m_History{8u};
	shared_ptr<const CWorldSequenceDocument> m_HistoryDocument;
	uint32_t m_HistoryFrameDepth = 0u;
	int m_HistoryRequest = 0;
	// WorldObjectTool.cpp의 CWorldObjectTool::Remember_HistorySave에서 generation 필드에 값을 기록한다.
	// WorldObjectTool.cpp의 CWorldObjectTool::Apply_HistoryState에서 origins 값을 읽는다.
	struct HISTORY_SAVE
	{
		uint64_t generation = 0u;
		map<string, vector<uint32_t>> origins;
	};
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Open
	bool Load_Source();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Resources 내부 람다
	COMPOSITION_TRANSFER Capture_CompositionObject(
		const string& objectId, const string& motionId, string& status) const;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Insert_CompositionTransfer
	bool Paste_CompositionObject(const COMPOSITION_WORLD_OBJECT_TRANSFER& transfer, bool duplicate, string& status);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Insert_CompositionTransfer
	bool Insert_CompositionEffects(const COMPOSITION_EFFECT_TRANSFER& transfer, string& status);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	bool Render_SaveButton();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Toolbar
	void Render_PublishButton();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	void Render_SaveStatus() const;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
	void Render_ColliderPreview();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source
	bool Matches_SourceBaseline();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Publish_Source
	bool Refresh_LinkedPublication();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Save_Source
	void Start_Publish();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Update
	void Poll_Publish();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Create_State
	void Mark_Dirty();
	vector<uint32_t>& Emission_Origins(const WORLD_SEQUENCE_TEMPLATE& sequence);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Seek
	void Stop_Preview();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Seek
	bool Begin_Preview();
	const CWorldSequenceDocument& Preview_Document() const;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Begin_Preview (targetId에 group->objectId 전달)
	bool Prepare_PreviewEffects(const CWorldSequenceDocument& document, const string& targetId);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Update
	bool Begin_EffectPreview(CWorldSequenceDocument staged, const string& instanceId);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Play_AtPlayer
	void Play_Preview();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence
	void Play_AtPlayer();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_ServerPlayControls (반환값을 ids에 저장)
	vector<string> Server_ColliderMotionIds() const;
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_ServerPlayControls
	bool Refresh_ServerPlayPatterns(const vector<string>& motionIds);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence
	void Render_ServerPlayControls();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::SpanMs (반환값을 instance에 저장)
	const WORLD_SEQUENCE_INSTANCE* Preview_Instance() const;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Update
	void Seek(f32_t clockMs);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Begin_Preview
	f32_t SpanMs() const;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Seek
	f32_t PreviewSpanMs() const;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Create_Object (id에 resource.objectId 전달)
	void Select_Object(const string& id);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Create_ResourceParent (id에 folder.folderId 전달)
	void Select_ResourceRow(const string& id, const vector<string>& visibleRows, bool control, bool shift);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Resource_Label
	string Resource_Parent(const string& id) const;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Create_Object (id에 resource.parentId 전달)
	string Resource_Anchor(const string& id) const;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	string Resource_Label(const string& id) const;
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Resources
	vector<string> Selected_ResourceRoots() const;
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Move_Resources
	bool Can_MoveResources(const vector<string>& ids, const string& parentId) const;
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Resources
	bool Move_Resources(const vector<string>& ids, const string& parentId);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Resources
	bool Create_ResourceParent(const vector<string>& ids);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Create_Object (id에 resource.objectId 전달)
	void Reveal_Resource(const string& id);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Create_State (id에 instance.instanceId 전달)
	void Select_State(const string& id);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Mark_Dirty
	vector<string> StateIds(const WORLD_SEQUENCE_OBJECT_RESOURCE& resource) const;
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Resources
	bool Create_Object();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_ObjectDetail
	void Create_State();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Create_State
	bool Build_State(
		const WORLD_SEQUENCE_OBJECT_RESOURCE& resource,
		const string& stateName,
		WORLD_SEQUENCE_TEMPLATE& sequence,
		WORLD_SEQUENCE_INSTANCE& instance);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_ObjectDetail
	void Change_ResourceAnchor(WORLD_SEQUENCE_OBJECT_RESOURCE& resource, const string& anchorKind);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render 내부 람다
	void Render_WindowMenu();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
	void Render_Toolbar();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Resources
	void Refresh_ResourceTreeView(const string& search);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
	void Render_Resources(bool fillPane = false);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Animation_EndMs
	void Refresh_AnimationResources();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
	void Render_AnimationResources();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
	void Render_EffectResources();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_EffectResources
	bool Append_SelectedEffect();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_EffectResources
	bool Play_SelectedEffect();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Play_SelectedEffect
	bool Build_SelectedEffectCandidate(CWorldSequenceDocument& staged, string& instanceId);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Play_SelectedEffect (반환값을 instance에 저장)
	const WORLD_SEQUENCE_INSTANCE* Effect_TargetInstance() const;
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	void Render_EffectRows(WORLD_SEQUENCE_TEMPLATE& sequence);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	void Render_ColliderRows(WORLD_SEQUENCE_TEMPLATE& sequence);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_ColliderRows
	bool Append_ColliderTrack(WORLD_SEQUENCE_TEMPLATE& sequence);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence
	bool Duplicate_ColliderTrack(WORLD_SEQUENCE_TEMPLATE& sequence, size_t index);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_AnimationResources
	bool Append_SelectedAnimation();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence
	bool Duplicate_TimelineBox(WORLD_SEQUENCE_TEMPLATE& sequence, bool animation, size_t index);
	bool Remove_TimelineBox(WORLD_SEQUENCE_TEMPLATE& sequence, BOX_KIND kind, size_t index);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_KeyEditor
	bool Split_AnimationAtCursor(WORLD_SEQUENCE_TEMPLATE& sequence, size_t index);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_KeyEditor
	bool Apply_AnimationEdit(
		WORLD_SEQUENCE_TEMPLATE& sequence, size_t index, const WORLD_SEQUENCE_ANIMATION_TRACK& edited, uint32_t endMs);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Assign_SelectedModel
	bool Stage_SelectedModel(CWorldSequenceDocument& candidate);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_AnimationResources
	bool Assign_SelectedModel();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
	void Begin_WorkbenchPane(COMPOSITION_WORKBENCH_PANE pane);
	void Render_Detail();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	bool Render_TravelEditor(WORLD_SEQUENCE_INSTANCE& instance, WORLD_SEQUENCE_TEMPLATE& sequence);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	void Use_AuthoredMapPreview();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_GroupDetail
	bool Render_MapAnchor(const WORLD_SEQUENCE_OBJECT_RESOURCE& resource);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	void Render_ObjectDetail(WORLD_SEQUENCE_OBJECT_RESOURCE& resource);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::SpanMs
	const WORLD_SEQUENCE_OBJECT_RESOURCE* Preview_Group() const;
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	void Render_GroupDetail(WORLD_SEQUENCE_OBJECT_RESOURCE& resource);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_SelectedSequence
	void Render_GroupSequence(const WORLD_SEQUENCE_OBJECT_RESOURCE& resource, bool parentOverview = false);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
	void Render_SelectedSequence();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_SelectedSequence
	void Render_Sequence(WORLD_SEQUENCE_TEMPLATE& sequence);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Sequence (반환값을 rowsEnd에 저장)
	float Render_TimelineRows(
		WORLD_SEQUENCE_TEMPLATE& sequence,
		const string& instanceId,
		float originX,
		float startY,
		float width,
		float labelWidth,
		float pixelsPerMs,
		float timeOffsetMs = 0.f,
		float playbackRate = 1.f);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::End_WorkbenchFrame
	void Commit_TimelineDrag();
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_TimelineRows (반환값을 nativeMs에 저장)
	double Timeline_AnimationDuration(const string& instanceId, const string& slotId, const string& clipName);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Resize_Stage
	bool Animation_EndMs(const WORLD_SEQUENCE_TEMPLATE& sequence, bool preserveWindows, uint32_t& outEnd);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	bool Resize_Stage(WORLD_SEQUENCE_TEMPLATE& sequence, uint32_t durationMs);
	// 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_Detail
	void Render_KeyEditor(WORLD_SEQUENCE_TEMPLATE& sequence);
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render
	void Render_PhysicalResources();
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Update
	void Rebuild_PhysicalTree();
	vector<HISTORY_SAVE> m_HistorySaves;
	map<string, pair<optional<CWorldSequencePlayer::OBJECT_PLACEMENT>, bool>> m_HistoryPlacementBaselines;

	int m_ColliderPreviewFrame = -1;
	bool m_Open = false;
	bool m_ResourcesOpen = true;
	bool m_SequencerOpen = true;
	bool m_DetailOpen = true;
	bool m_FocusAnimationClips = false;
	bool m_ResetLayoutRequested = false;
	bool m_InteractionRequested = false;
	bool m_CompositionResourceFocused = false;
	bool m_NativeResourceSelected = false;
	optional<COMPOSITION_EDIT_COMMAND> m_PendingCompositionEdit;
	COMPOSITION_TRANSFER m_PendingCompositionTransfer;
	bool m_PreviewAtCharacter = true;
	string m_ServerPlayScope, m_ServerPatternId, m_ServerPlayStatus, m_PendingServerPatternId;
	vector<pair<string, string>> m_ServerPatterns;
	uint32_t m_ServerSourceRevision = 0u, m_PendingServerSourceRevision = 0u;
	bool m_ServerStopRequested = false, m_ServerPreparationPending = false;
	// Read-only context from a Composition box, valid only while this Object is selected.
	optional<CWorldSequencePlayer::OBJECT_PLACEMENT> m_CompositionPreviewPlacement;
	string m_CompositionPreviewObjectId;
	string m_CompositionPatternId, m_CompositionOccurrenceId;
	bool m_CompositionSequenceWorkspace = false, m_CompositionPlacementDirty = false,
		 m_CompositionExplicitPlacement = false;
	optional<CWorldSequencePlayer::OBJECT_PLACEMENT> m_CompositionSavedPlacement, m_CompositionEditedPlacement;
	bool m_Ready = false;
	// Retry only an initial load deferred until the arena is fully active.
	bool m_SourceLoadDeferred = false;
	bool m_Dirty = false;
	bool m_PreviewActive = false;
	bool m_PreviewDirty = false;
	bool m_Playing = false;
	CLevel_KoukuSaydonArena* m_PreviewLevel = nullptr;
	f32_t m_ClockMs = 0.f;
	f32_t m_VerticalArcHeight = 2.f;
	shared_ptr<WORLD_OBJECT_TRAVEL_DRAFT> m_TravelDraft;
	// Distribute on Ring preset inputs; rows are the saved truth, not these.
	int m_GroupCount = 1;
	float3_t m_EmissionStep{1.f, 0.f, 0.f};
	uint32_t m_EmissionDelayStepMs = 0u;
	float3_t m_SpacingMultiplier{1.f, 1.f, 1.f};
	int m_RingCount = 10;
	f32_t m_RingStartDegrees = 0.f;
	f32_t m_Zoom = 100.f;
	CWorldSequenceDocument m_Document;
	CWorldSequenceDocument m_SavedDocument;
	// Temporary Play Effect candidate; Append alone commits it to authoring.
	optional<CWorldSequenceDocument> m_EffectPreviewDocument;
	optional<CWorldSequenceDocument> m_PendingEffectPreviewDocument;
	string m_PendingEffectInstance;
	vector<string> m_PreviewPreparationTargets;
	bool m_PreviewPreparationPending = false;
	bool m_PlayAfterPreparation = false;
	map<string, vector<uint32_t>> m_EmissionOrigins;
	set<string> m_EditedMotionIds;
	ISequencerAuthoringCommands* m_pAuthoring = nullptr;
	bool m_LinkedSavePending = false;
	bool m_PublishLinkedPatterns = false;
	WORLD_SEQUENCE_PLACEMENT_MAP m_MapTargets;
	WORLD_SEQUENCE_DEPLOY_MAP m_DeployTargets;
	std::filesystem::path m_SourcePath;
	std::filesystem::path m_PlacementPath;
	std::filesystem::path m_DeployPath;
	string m_SourceBytes;
	string m_PlacementBytes;
	string m_DeployBytes;
	string m_Status;
	string m_PreviewStatus;
	string m_SelectedObject;
	// Organizational selection never changes Motion bindings or model transforms.
	set<string> m_SelectedResources;
	string m_ResourceSelectionAnchor;
	string m_SelectedFolder;
	string m_ResourceAnchorKind = "WORLD";
	set<string> m_RevealResourceParents;
	// Resource 창이 소유하는 표시 값이다. 문서 revision·저장 세대·검색어가 같을 때
	// 계층과 각 Object의 Motion ID를 재사용하며 원본 포인터는 보관하지 않는다.
	// WorldObjectTool.cpp의 CWorldObjectTool::Refresh_ResourceTreeView에서 revision·savedGeneration 필드에 값을 기록한다.
	// WorldObjectTool.cpp의 CWorldObjectTool::Render_Resources에서 children·directMatches 값을 읽는다.
	struct RESOURCE_TREE_VIEW
	{
		bool valid = false;
		uint32_t revision = 0u;
		uint64_t savedGeneration = 0u;
		string search;
		map<string, vector<string>> children, states;
		set<string> directMatches, matchingBranches;
		array<size_t, 3> counts{};
	};
	RESOURCE_TREE_VIEW m_ResourceTreeView;
	vector<string> m_ParentEditSelection;
	string m_MoveResourceParent;
	string m_NewObjectParent;
	array<char, 128> m_NewParentName{};
	// Preview scope stays on the combined resource while the editor selects a member.
	string m_SelectedGroup;
	string m_SelectedInstance;
	size_t m_SelectedTrack = 0;
	size_t m_SelectedAnimationRow = 0;
	BOX_KIND m_SelectedBoxKind = BOX_KIND::NONE;
	bool m_TimelineFitRequested = false;
	// Session-only display state: folding never changes preview or authored visibility.
	map<string, bool> m_TimelineLaneOpen;
	// WorldObjectTool.cpp의 CWorldObjectTool::Render_TimelineRows에서 boxId·changed 필드에 값을 기록한다.
	// WorldObjectTool.cpp의 CWorldObjectTool::Render_TimelineRows에서 boxId·end 값을 읽는다.
	struct TIMELINE_DRAG
	{
		string instanceId, sequenceId, boxId, slotId, clipName;
		BOX_KIND kind = BOX_KIND::TRANSFORM;
		int gesture = 0;
		uint32_t revision = 0, originalStart = 0, originalEnd = 0, start = 0, end = 0;
		uint32_t sourceIn = 0, sourceOut = 0, nativeEnd = 0;
		float sourceRate = 1.f, pixelsPerLocalMs = 1.f;
		bool pending = false, changed = false;
	};
	optional<TIMELINE_DRAG> m_TimelineDrag;
	string m_StageResizeSequence;
	uint32_t m_StageResizeOriginalMs = 0, m_StageResizeDurationMs = 0;
	float m_StageResizePixelsPerMs = 1.f;
	size_t m_SelectedColliderRow = 0;
	size_t m_SelectedKey = 0;
	uint64_t m_SavedGeneration = 0;
	array<char, 128> m_NewObjectName{};
	int m_NewObjectAnchor = 0;
	bool m_CreateObjectFailed = false;
	array<char, 128> m_NewStateName{};
	string m_PristinePatternId;
	// WorldObjectTool.cpp의 CWorldObjectTool::Animation_EndMs에서 durationMs 값을 읽는다.
	struct ANIMATION_RESOURCE
	{
		string clipName;
		double durationMs = 0.;
	};
	vector<ANIMATION_RESOURCE> m_AnimationResources;
	map<string, vector<ANIMATION_RESOURCE>> m_TimelineAnimationCatalogs;
	string m_AnimationObjectId;
	string m_AnimationModelAssetId;
	string m_AnimationCandidateModelAssetId;
	string m_AnimationCandidateObjectId;
	string m_MaterialSourceObjectId;
	string m_MaterialSourceCandidate;
	string m_MaterialSourceStatus;
	bool m_AnimationCatalogReady = false;
	string m_AnimationResourceStatus;
	string m_SelectedAnimationClip;
	array<char, 256> m_AnimationSearch{};
	vector<EFFECT_V2_RESOURCE_SUMMARY> m_EffectResources;
	vector<CEffectAuthoringResourceTree::RESOURCE> m_AuthoredEffectResources;
	bool m_SelectedEffectAuthored = false;
	string m_SelectedEffectResource;
	EFFECT_V2_RESOURCE_KIND m_SelectedEffectKind = EFFECT_V2_RESOURCE_KIND::GROUP;
	string m_EffectResourceStatus;
	bool m_EffectInventoryLoaded = false;
	size_t m_SelectedEffectRow = 0;
	array<char, 256> m_EffectSearch{};
	array<char, 256> m_ObjectSearch{};
	array<char, 256> m_PhysicalSearch{};
	vector<PHYSICAL_RESOURCE_ASSET> m_PhysicalAssets;
	COMPOSITION_RESOURCE_TREE_NODE m_PhysicalTree;
	string m_PhysicalStatus;
	string m_SelectedPhysical;
	bool m_PhysicalScanned = false;
	bool m_PhysicalScanRunning = false;
	CPhysicalResourceScan m_PhysicalScan;
	int m_PhysicalSlot = 0;
	HANDLE m_PublishProcess = nullptr;
	std::filesystem::path m_PublishLog;
	string m_RuntimePublishStatus = "Publication has not been checked in this session.";

};
NS_END
