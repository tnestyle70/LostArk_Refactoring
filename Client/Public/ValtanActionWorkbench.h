#pragma once

// 발탄 시간축은 모든 카테고리가 쓰는 공용 시퀀서로 그린다. 시퀀서와 시간축 사본을 값 멤버로 보관한다.
#include "CompositionModel.h"
#include "CompositionSequencer.h"
#include "ValtanActionWorkbench_Publish.h"
#include "ValtanActionWorkbench_AnimationState.h"
#include "ValtanActionWorkbench_TimelineState.h"
#include "ValtanActionWorkbench_CameraState.h"

// 이 헤더는 Workbench 세션의 선택·미적용 입력·표시 cache를 선언한다.
// BalanceTool의 gameplay draft와 UI의 값 복사본을 구분해야 Reload·Undo·여러 pane의 수명을 설명할 수 있다.
// Client/Engine 공통 타입과 매크로는 아래 선언의 bool_t·f32_t·NS_BEGIN 등에 필요하다.
#include "Client_Defines.h"
#include "Engine_Defines.h"
// graph는 Boss Pattern 경로를 화면에 투영한 값이며 Server 실행 graph의 소유권을 가져오지 않는다.
// Animation_Tool의 중첩 COMPOSITION_SEQUENCE_VIEW와 BoneEditor 값 멤버는 완전한 타입 정의가 필요하다.
#include "ActionCompositionGraphModel.h"
#include "Animation_Tool.h"
#include "BoneAnimationWorkbench.h"
// resource tree는 목록 표시용 분류이고 session은 공용 pane·명령·전달 인터페이스다.
// Effect 문서·resource key·Undo 이력은 아래 값 멤버와 요청 타입에 사용한다.
#include "CompositionResourceTree.h"
#include "CompositionWorkbenchSession.h"
#include "EffectV2_Document.h"
#include "EditorUndoHistory.h"
#include "EffectResourceCatalog.h"
#include "EffectRecoveryCamera.h"
// 저장 Pattern·Sound·Shake의 읽기 모델과 source 기준본을 값으로 보관한다.
// ValtanViewAdmission은 표시 가능 여부와 변경 가능 여부를 나누는 세션 상태다.
#include "EncounterPatternReference.h"
#include "ValtanCombatObjectSoundCueDocument.h"
#include "ValtanPatternShakeCueDocument.h"
#include "ValtanPatternSoundCueDocument.h"
#include "ValtanPatternTree.h"
#include "ValtanCinematicEffectLibrary.h"
#include "Loading_BossValtanView.h"

// array는 lane 개수와 ImGui 입력 버퍼처럼 크기가 정해진 저장소에, vector는 순서가 있는 표시 행에 쓴다.
// optional은 대기 요청의 유무를 값과 묶고, map은 resource ID에 label 정보를 연결한다. 저장 ID는 이 container의 위치와 별개다.

// Client 이름 공간에 편집기 계약을 모은다. 이름 공간은 이름 충돌 범위를 정하며 객체나 상태의 소유자가 아니다.
NS_BEGIN(Client)

// 아래 도구는 포인터로만 선언하므로 전방 선언이면 된다. 실제 메서드를 호출하는 CPP에서 해당 헤더를 포함한다.
NS_BEGIN(ValtanWorkbenchDetail)
struct VALTAN_STAGE_BATCH;
struct VALTAN_PRESENTATION_BATCH;
NS_END
class EFFECT_V2_CATALOG_SNAPSHOT;
class CBalanceTool;
class CValtanBossTool;
struct CAMERA_TOOL_OPEN_REQUEST;
struct EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST;

/* 기존 타입별 소유 도구를 하나의 편집 화면으로 연결한다. 런타임 실행 상태나 게시 Product 문서를 새로 소유하지 않는다.
   CValtanPatternTree가 읽기 모델을 제공하고 CBalanceTool이 gameplay draft를, Animation Tool이 모델 자세 미리보기를 소유한다.
   Effect/Camera 편집은 기존 소유 도구를 여는 요청으로 전달한다. 이 클래스에는 화면 선택·입력 대기·표시용 복사본을 둔다. */
class CValtanActionWorkbench final : public ICompositionTimelineSession,
									 public ISequencerDocument,
									 public ICompositionSequencerHost
{
public:
	// 이 세션의 원본과 선택을 수정하는 명령은 같은 도메인 객체가 처리한다.
	ISequencerDocument& Get_EditCommands() noexcept override
	{
		return *this;
	}
	// DETAIL_OWNER는 선택 시 열 편집 주체, TIMELINE_LANE은 행의 표시 위치다.
	// 같은 lane에도 다른 주체의 행이 들어올 수 있어 하나의 enum으로 합치지 않는다.
	enum class DETAIL_OWNER : uint8_t
	{
		PATTERN,
		GAMEPLAY_STAGE,
		ANIMATION,
		EFFECT,
		SOUND,
		CAMERA,
		WORLD,
		COMBAT_OBJECT,
		SCENE_PROFILE,
		LIGHT,
	};

	enum class TIMELINE_LANE : uint8_t
	{
		STAGE,
		ANIMATION,
		LOGIC,
		SUMMON,
		WORLD,
		SCENE_PROFILE,
		EFFECT,
		COLLIDER,
		SOUND,
		CAMERA,
		LIGHT,
		COUNT,
	};

	using RESOURCE_DOMAIN = COMPOSITION_TRACK;

	enum class EFFECT_RESOURCE_KIND : uint8_t
	{
		V1_PATTERN,
		V2_LEAF,
		V2_GROUP,
	};

	// timeline 한 행의 표시용 값이다. Pattern/Stage/occurrence ID를 복사해 vector 재배치와 원본 교체 후에도 대상을 다시 찾는다.
	// iStartMs/iEndMs는 선택 preview 경로 전체의 ms다. 겹침을 피하는 표시 행은 공용 시퀀서가 배치한다.
	// 표시 행을 수정하는 것으로 원본을 바꾸지 않고 해당 소유 도구의 typed setter에 변경을 보낸다.
	// ValtanActionWorkbench_TimelineLayout.cpp의 CValtanActionWorkbench::Build_Timeline에서 bLoopsToStageEnd 필드에 값을 기록한다.
	// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Resolve_TimelineBoxRules에서 bEditable·eLane 값을 읽는다.
	struct TIMELINE_ITEM final
	{
		DETAIL_OWNER eOwner = DETAIL_OWNER::GAMEPLAY_STAGE;
		TIMELINE_LANE eLane = TIMELINE_LANE::STAGE;
		string strPatternId;
		string strStageId;
		string strStableId;
		string strAssetId;
		string strLabel;
		uint32_t iStartMs = 0u;
		uint32_t iEndMs = 0u;
		bool_t bEditable = false;
		bool_t bEffectV2Binding = false;
		bool_t bEffectV2Group = false;
		uint32_t iEffectV2BindingStartMs = 0u;
		/* 타입이 정해진 clip binding은 occurrence 하나를 정확히 가리킨다.
		   Details 편집·드래그·재생이 같은 원본 구간을 찾도록 bindingId와 clip occurrence ID를 함께 보관한다. */
		string strEffectV2ClipOccurrenceId;
		f32_t fEffectV2ClipPlayRate = 1.f;
		/* 반복 slot의 끝은 Server Stage의 시각에 맞춘다. 오른쪽 경계는 Stage 길이를 나타내며 다른 Stage로 옮기지 않는다. */
		bool_t bLoopsToStageEnd = false;
	};

	/* 정확한 PRIMARY 원본 Sequence에서 이를 연결한 저작 관리 Pattern을 역으로 찾는 표시용 인덱스다.
	   Server Complete Play 허용 여부는 별도로 확인한다. Owners의 포인터는 m_iCanonicalDisplayGeneration의 view를 차용하며
	   새 canonical view를 표시하기 전에 폐기한다. */
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Ensure_SourceSequenceOwnerIndex에서 iSequenceIndex·iSourceActionId 필드에 값을 기록한다.
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Ensure_SourceSequenceOwnerIndex에서 iSequenceIndex·iSourceActionId 값을 읽는다.
	// 원본 행동 번호와 시퀀스 순번을 한 조회 키로 연결한다. 같은 조합을 공유하는 패턴들을 함께 찾아 어느 편집 초안이
	// 영향을 받는지 확인한다.
	struct SOURCE_SEQUENCE_OWNER_INDEX_ENTRY final
	{
		uint32_t iSourceActionId = 0u;
		uint32_t iSequenceIndex = 0u;
		// 원본 시퀀스를 참조하는 모든 패턴을 가리키는 비소유 목록이다. 같은 시퀀스가 여러 패턴에 쓰일 수 있어 어느 하나로
		// 축약하지 않는다.
		vector<const VALTAN_PATTERN_VIEW*> Owners;
	};

	/* Browser의 이동 요청은 canonical frame view 안의 포인터를 보관하지 않는다.
	   모든 Composition 창의 그리기와 Save/Discard 선택이 끝날 때까지 Pattern·선택적 Stage를 stable ID로 기억한다. */
	// ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Resolve_PendingPatternSelection에서 strPatternId·strStageId 값을 읽는다.
	struct PENDING_PATTERN_SELECTION final
	{
		string strPatternId;
		string strStageId;
		DETAIL_OWNER eDetailOwner = DETAIL_OWNER::GAMEPLAY_STAGE;
		string strStableId;
		bool_t bOpenSequencer = false;
	};

	enum class PENDING_PATTERN_SELECTION_DECISION : uint8_t
	{
		NONE,
		SELECT,
		SAVE_AND_SELECT,
		DISCARD_AND_SELECT,
	};

public:
	// 대표 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_ValtanSave
	void Update_SaveState();
	void Render();
	/* 이 Workbench가 시작한 비동기 Save 작업의 정확한 완료 결과만 진행·소비한다.
	   CDevTool_Manager이 매 프레임 호출하므로 Composition 창이 숨겨져도 소유 도구 재열기·graph 갱신·runtime 게시 후속 처리를 마친다. */
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_PublishJobs
	bool Has_PendingSave() const
	{
		return m_Publish.jobId != 0u || m_Publish.phase == VALTAN_POST_SAVE_STATE::PUBLISH_RUNNING;
	}

	void Set_AuthoringCommands(ISequencerAuthoringCommands& commands);
	// 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Open_DebugResourceFile
	bool_t Open_Valtan();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_CompositionResources
	// 장면 프로필 ID 목록과 조명 리소스 ID 목록을 워크벤치로 이동해 환경 편집 목록의 기준으로 삼는다.
	void Set_EnvironmentResources(vector<string> profiles, vector<string> lights);
	/* Sequencer가 Workbench 창의 표시 여부와 관계없이 같은 canonical 로드·선택·draft·timeline cache를 사용하는 진입점이다.
	   소유 도구에 미저장 draft가 있으면 선택 변경을 거절해 Workbench의 확인 창을 통한 명시적 폐기 절차를 유지한다. */
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Select_PatternById
	bool_t Ensure_CanonicalLoaded(string& strOutStatus);
	vector<string> Get_PatternIds() const;
	// 대표 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Open_BossTimeline (strPatternId에 selection.id 전달)
	bool_t Select_PatternById(const string& strPatternId, string& strOutStatus);
	// Effect Tool의 명시 요청을 기존 Composition draft에 추가한다. 저장·게시와 Undo는 이 Workbench가 소유한다.
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_EffectV1
	bool_t Append_SavedEffectToPattern(
		const string& strPatternId, const string& strEffectAssetId, string& strOutStatus);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Select_PatternById
	bool_t Ensure_SelectedTimeline(string& strOutStatus);
	// 정본 뷰의 발탄 패턴 수가 0보다 클 때 화면에 표시할 스냅샷이 있다고 판정한다.
	bool_t Has_DisplaySnapshot() const
	{
		return 0u != m_CanonicalView.Get_PatternCount();
	}
	/* 불변 canonical 표시 복사본이 교체될 때 증가하는 식별값이다.
	   다른 view는 읽기 전용 파생 결과를 무효화할 때만 사용하며, source나 Product의 저장 revision으로 해석하지 않는다. */
	std::uint64_t Get_CanonicalDisplayGeneration() const noexcept
	{
		return m_iCanonicalDisplayGeneration;
	}
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Capture_EditHistory
	// Can_MutateValtanView에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Is_FullyAdmitted() const
	{
		return Can_MutateValtanView(m_eAdmission);
	}
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::On_LevelChanged
	void On_LevelChanged();
	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::On_WorkbenchDeactivated
	void On_WorkbenchDeactivated() override;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render
	void Begin_WorkbenchFrame() override;
	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::Render_ContentPane
	void Render_ContentPane(COMPOSITION_WORKBENCH_PANE pane) override;
	bool Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION action, string& status) override;
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline (patternId에 pPattern->strPatternId 전달)
	bool Move_SelectedBoxes(const string& patternId, std::int64_t deltaMs, string& status);
	// 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline (patternId에 pPattern->strPatternId 전달)
	bool Delete_SelectedBoxes(const string& patternId, string& status);
	// 공용 시퀀서의 드래그 미리보기다. 놓을 때 확정하는 편집 함수와 같은 소유 규칙으로 계산한다.
	bool Preview_CompositionDrag(
		const COMPOSITION_DRAG& drag, COMPOSITION_DRAG_PREVIEW& outPreview, string& outStatus) override;

	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render
	void End_WorkbenchFrame() override;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Process_EditHistoryRequest
	bool Undo_Edit(string& status);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Process_EditHistoryRequest
	bool Redo_Edit(string& status);
	// 재정의하는 가상 함수 · ICompositionWorkbenchSession::Consume_WorkbenchViewRequest
	COMPOSITION_WORKBENCH_VIEW_REQUEST Consume_WorkbenchViewRequest() override;
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	bool Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND command, string& status) override;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Execute_CompositionEdit 내부 람다
	bool Insert_CompositionTransfer(const COMPOSITION_TRANSFER& transfer, string& status) override;
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_CompositionResourceAppend
	bool Can_AppendCompositionAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE& resource, bool asNewStage, string& status) const override;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Insert_CompositionTransfer
	bool Append_CompositionAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE& resource, bool asNewStage, string& status) override;
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests
	bool_t Consume_EffectToolOpenRequest(EFFECT_TOOL_VALTAN_PRODUCT_OPEN_REQUEST& OutRequest);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests
	bool_t Consume_EffectResourceOpenRequest(EFFECT_RESOURCE_KEY& OutKey);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests
	bool_t Consume_EffectResourcePreviewRequest(EFFECT_RESOURCE_KEY& OutKey);
	/* Publish 완료 시 저장된 Product 결과의 revision을 기록해 All Effects가 같은 결과를 다시 열게 한다.
	   CDevTool_Manager이 창 표시와 무관하게 소비하며 Effect 소유 도구가 아직 없으면 이 요청은 대기 상태로 남는다. */
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_PublishJobs
	bool Has_EffectGraphRefreshRequest() const
	{
		return m_bEffectGraphRefreshRequested;
	}
	// 대표 호출 위치 · DeveloperToolLifecycle.cpp의 CDevTool_Manager::Connect_EffectWorkspace
	// 이펙트 그래프를 다시 읽을 요청을 꺼내고 대기 표시를 비운다.
	bool_t Consume_EffectGraphRefreshRequest(string& strOutExpectedSourceRevision);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests
	bool_t Consume_CameraToolOpenRequest(CAMERA_TOOL_OPEN_REQUEST& OutRequest);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests
	bool_t Consume_AnimationToolOpenRequest();
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanPreviewClaim
	bool_t Consume_PreviewOwnerClaimRequest();
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_ValtanCinematic
	// status 값을 m_strCinematicPreviewStatus에 보관한다.
	void Set_CinematicPreviewStatus(const string& status);
	// 대표 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_ValtanWorkbenchRequests
	// bActive 값을 m_bPreviewOwnerActive에 보관한다.
	void Set_PreviewOwnerActive(bool_t bActive);
	/* Sequencer에 제공하는 읽기 전용 timeline 투영이다.
	   Get_TimelineCachePatternId()에 해당하는 마지막 Build_Timeline 결과를 차용한다. */
	const vector<TIMELINE_ITEM>& Get_TimelineItems() const
	{
		return m_TimelineItems;
	}
	// 소유 객체의 m_strTimelineCachePatternId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_TimelineCachePatternId() const
	{
		return m_strTimelineCachePatternId;
	}
	// 소유 객체의 m_strSelectedPatternId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAuthoringPreviewSession::Preview_RecoveryCamera(AuthoringPreviewSession.cpp)
	const string& Get_SelectedPatternId() const
	{
		return m_strSelectedPatternId;
	}
	// 이 객체에 저장된 m_iPlayheadMs(밀리초) 값을 반환한다.
	uint32_t Get_PlayheadMs() const
	{
		return m_iPlayheadMs;
	}
	// 이 객체에 저장된 m_iTimelineDurationMs(밀리초) 값을 반환한다.
	uint32_t Get_TimelineDurationMs() const
	{
		return m_iTimelineDurationMs;
	}
	/* Workbench 눈금자와 같은 경로로 공용 playhead와 현재 preview를 탐색한다.
	   Server가 재생을 소유하면 false와 기존 playhead를 유지한다. 그 외에는 local preview 탐색을 요청한다. */
	bool_t Set_PlayheadMs(uint32_t iPlayheadMs);

private:
	struct TIMELINE_SELECTION;
	// 현재 프레임의 문서·선택·승인 값을 각 pane의 기존 편집 동작에 전달한다.
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	SEQUENCER_BOX_VIEW<DETAIL_OWNER> Read_SelectedBox() const noexcept;
	// 재정의하는 가상 함수 · ICompositionTimelineSession::Render_DocumentToolbar
	void Render_DocumentToolbar() override;
	// 재정의하는 가상 함수 · ICompositionTimelineSession::Render_PatternInventory
	void Render_PatternInventory(bool bossPattern) override;
	// 재정의하는 가상 함수 · ICompositionTimelineSession::Render_CompositionResources
	void Render_CompositionResources() override;
	// 재정의하는 가상 함수 · ICompositionTimelineSession::Render_DocumentTimeline
	void Render_DocumentTimeline() override;
	// 재정의하는 가상 함수 · ICompositionTimelineSession::Render_SelectedBoxDetail
	void Render_SelectedBoxDetail(BOX_DETAIL_HOST host) override;
	// 재정의하는 가상 함수 · ICompositionTimelineSession::Render_PreviewTransport
	void Render_PreviewTransport() override;

	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Duplicate_SelectedComposition
	COMPOSITION_TRANSFER Capture_CompositionSelection(string& status);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_PastedStages (transfer에 stages.extras 전달)
	bool Apply_CompositionTransfer(
		const COMPOSITION_TRANSFER& transfer,
		const string& patternId,
		const string& stageId,
		uint32_t playheadMs,
		bool duplicate,
		string& status);
	// 선택 리소스의 복사본을 만들어 프레임 중에는 붙여넣기를 예약하고 다른 때에는 같은 명령을 즉시 적용한다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Execute_CompositionEdit 내부 람다
	bool Duplicate_SelectedComposition(string& message);
	// 복사한 순서대로 stage와 소유 cue를 붙이고 새 ID를 모은다. 오류는 바깥의 중첩 transaction에 전달한다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_CompositionTransfer 내부 람다
	bool Stage_PastedStages(
		const ValtanWorkbenchDetail::VALTAN_STAGE_BATCH& stages,
		const string& patternId,
		const string& stageId,
		uint64_t insertionStart,
		VALTAN_PATTERN_SHAKE_CUE_DOCUMENT& candidateShakes,
		vector<TIMELINE_SELECTION>& createdSelection,
		string& diagnostic);
	struct PRESENTATION_PASTE_DRAFT;
	// 정렬한 애니메이션을 먼저 붙여 소스→새 clip ID를 확정하고 나머지 Effect·Sound·Collider 행을 같은 초안에 연결한다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_CompositionTransfer 내부 람다
	bool Stage_PastedPresentationBoxes(PRESENTATION_PASTE_DRAFT& draft, string& diagnostic);
	// 원본 도메인의 편집이 성공한 경우에만 새 occurrence를 선택하고 미리보기 캐시를 비운다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_CompositionTransfer (owner에 DETAIL_OWNER::GAMEPLAY_STAGE 전달)
	bool Select_PastedOccurrence(
		const string& patternId,
		const string& stageId,
		string& status,
		bool success,
		DETAIL_OWNER owner,
		const string& id);
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Insert_CompositionTransfer에서 참조하는 자료형이다.
	struct PENDING_COMPOSITION_PASTE final
	{
		COMPOSITION_TRANSFER transfer;
		string patternId, stageId;
		uint32_t playheadMs = 0u;
		bool duplicate = false;
	};
	optional<PENDING_COMPOSITION_PASTE> m_PendingCompositionPaste;
	bool m_bCompositionResourcesFocused = false;
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_CompositionResourceAppend에서 strPatternId 값을 읽는다.
	struct PENDING_RESOURCE_APPEND final
	{
		COMPOSITION_ANIMATION_RESOURCE Resource;
		bool bAsNewStage = false;
		string strPatternId;
		string strStageId;
	};
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::End_WorkbenchFrame
	bool Apply_CompositionResourceAppend(const PENDING_RESOURCE_APPEND& command, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Open_Valtan
	bool_t Reload_Canonical(bool_t bReuseCommittedSource = false);
	// 저작본 결합이 실패하면 기존 화면을 유지한다. 첫 진입은 읽기 승인을 다시 확인한 뒤에만 후보를 표시한다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical
	bool_t Preserve_OrCommitReadOnlyProduct(
		CValtanCanonicalProductReadAdmission& CanonicalAdmission,
		VALTAN_PATTERN_TREE_VIEW& Staged,
		const string& Diagnostic,
		const VALTAN_TOOL_TEST_INVENTORY& Inventory,
		const string& Cause);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical
	bool_t Stage_ProductFallback(const CValtanCanonicalProductReadAdmission& Admission, const string& strStrictFailure);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::End_WorkbenchFrame (반환값을 bSaveStarted에 저장)
	bool_t Save_Reload();
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
	void Publish_AfterSave();
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Update_SaveState (strExactSourceRevision에 Receipt.committedSourceRevision 전달)
	void Mark_SourceCommitted(const string& strExactSourceRevision);
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Update_SaveState
	void Clear_PendingSaveOwnerReceipt();
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Update_SaveState
	bool_t Accept_PendingSaveOwners(string& strOutStatus);
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Update_SaveState
	bool_t Reload_AfterPendingSave(string& strOutStatus);
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Update_SaveState
	void Update_PostSaveState();
	// 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	void Render_PostSaveState();
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload (반환값을 bSaveSound에 저장)
	bool_t Is_PatternSoundDraftDirty(string& strOutStatus) const;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Request_PatternSelection
	bool_t Has_UnsavedCompositionDrafts(string& strOutStatus) const;
	// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Resolve_PendingPatternSelection
	bool_t Discard_CompositionDraftsAndReload();
	bool_t Validate_ManualStageTopologySoundDependencies(
		const VALTAN_PATTERN_VIEW& CandidatePattern, string& strOutStatus) const;
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical
	void Normalize_Selection();
	optional<PENDING_RESOURCE_APPEND> m_PendingResourceAppend;
	bool_t m_bCompositionResourceDraftReady = false;
	bool_t m_bWorkbenchBossLoadAttempted = false;
	bool_t m_bEffectGraphRefreshRequested = false;
	string m_strEffectGraphRefreshRevision;
	// 대표 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Render_SequenceBrowser (eDetailOwner에 DETAIL_OWNER::PATTERN 전달)
	void Request_PatternSelection(
		const VALTAN_PATTERN_VIEW& Pattern,
		const string& strStageId = {},
		DETAIL_OWNER eDetailOwner = DETAIL_OWNER::GAMEPLAY_STAGE,
		const string& strStableId = {},
		bool_t bOpenSequencer = false);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_PatternsWindow
	void Render_PendingPatternSelectionModal();
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::End_WorkbenchFrame
	void Resolve_PendingPatternSelection();
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Select_PatternById
	void Select_Pattern(const VALTAN_PATTERN_VIEW& Pattern);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Request_LaneAuthoring
	void Select_Stage(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		DETAIL_OWNER eOwner = DETAIL_OWNER::GAMEPLAY_STAGE,
		const string& strStableId = {},
		bool_t bPreserveTimelineSelection = false);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	// Find_PatternById에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	const VALTAN_PATTERN_VIEW* Find_SelectedPattern() const;
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Select_PatternById
	const VALTAN_PATTERN_VIEW* Find_PatternById(const string& strPatternId) const;
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	// pPattern의 Stages 값을 입력으로 사용한다.
	const VALTAN_STAGE_VIEW* Find_SelectedStage(const VALTAN_PATTERN_VIEW* pPattern) const;
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Get_PatternIds
	vector<const VALTAN_PATTERN_VIEW*> Collect_Patterns() const;
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_Browser (반환값을 Patterns에 저장)
	vector<const VALTAN_PATTERN_VIEW*> Collect_CanonicalPatternsForDependencyValidation() const;
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical
	void Invalidate_SourceSequenceOwnerIndex();
	// 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Render_SequenceBrowser
	void Ensure_SourceSequenceOwnerIndex();
	// 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Render_SequenceBrowser
	const SOURCE_SEQUENCE_OWNER_INDEX_ENTRY* Find_SourceSequenceOwners(
		uint32_t iSourceActionId, uint32_t iSequenceIndex) const;
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Select_Pattern
	void Invalidate_TimelineCache();
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical
	void Invalidate_EffectivePatternCache();
	// Begin_WorkbenchFrame에서 애니메이션 도구의 생성 완료 요청을 소비해 선택을 복원한다.
	void Select_NewlyCreatedPattern();
	// 이번 프레임에 저장본 대신 Balance 초안의 캐시를 표시할 수 있는지 반환한다.
	bool_t Update_EffectivePatternCache(const VALTAN_PATTERN_VIEW* pSavedPattern);
	// 패널들이 같은 Pattern/Stage를 빌리기 전에 대기 상태였던 로컬 미리보기 요청을 처리한다.
	void Update_PendingLocalPreview(
		const VALTAN_PATTERN_VIEW* pPattern, bool_t bLocalPreviewAdmitted, std::uint64_t iPatternViewDraftGeneration);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Begin_WorkbenchFrame
	// pPattern의 strPatternId 값을 입력으로 사용한다.
	void Ensure_TimelineCache(const VALTAN_PATTERN_VIEW* pPattern);
	// 호출 위치 · ValtanActionWorkbench_TimelineLayout.cpp의 CValtanActionWorkbench::Ensure_TimelineCache
	void Build_Timeline(const VALTAN_PATTERN_VIEW& Pattern);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details (iSourceMs에 Draft.iSourceStartMs 전달)
	uint32_t Resolve_ClipSourceToStageMs(
		const VALTAN_STAGE_VIEW& Stage, const string& strClipOccurrenceId, uint32_t iSourceMs) const;

	/* true이면 canonical 재로드 또는 저장을 시도한 상태다.
	   현재 ImGui 프레임에서 이미 얻은 Pattern/Stage 포인터를 이후에 재사용하면 안 된다. */
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SessionWindow
	// pPattern의 strPatternId 값을 입력으로 사용한다.
	bool_t Render_Toolbar(const VALTAN_PATTERN_VIEW* pPattern, bool_t bMutationAdmitted);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_PatternsPane
	// pEffectiveSelectedPattern의 strPatternId 값을 입력으로 사용한다.
	void Render_Browser(const VALTAN_PATTERN_VIEW* pEffectiveSelectedPattern);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_Browser
	void Render_ProductFallbackBrowser();
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_PatternInventory
	void Render_WorldObjectResources();
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_ResourcesPane (domain에 tab.eTrack 전달)
	// pattern의 strPatternId 값을 입력으로 사용한다.
	void Render_SupplementalResources(
		RESOURCE_DOMAIN domain, const VALTAN_PATTERN_VIEW* pattern, const VALTAN_STAGE_VIEW* stage, bool editable);
	// 리소스 창이 수정한 draft를 화면 시간축과 미리보기에서 다시 읽는다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SupplementalResources
	void Refresh_ResourceEditPreview(const VALTAN_PATTERN_VIEW* pattern, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	bool_t Validate_EffectV2BindingClock(
		const VALTAN_STAGE_VIEW& Stage, const EFFECT_V2_BINDING& Binding, string& strOutStatus) const;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_ResourcesPane (pPattern에 target.pattern 전달)
	// pPattern의 strPatternId 값을 입력으로 사용한다.
	void Render_SequenceBrowser(
		const VALTAN_PATTERN_VIEW* pPattern, const VALTAN_STAGE_VIEW* pStage, bool_t bMutationAdmitted);
	// 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Render_SequenceBrowser
	bool_t Reload_AnimationSequences();
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	bool_t Append_SelectedSequenceToPattern(const VALTAN_PATTERN_VIEW& Pattern);
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	bool_t Apply_SelectedSequenceToStage(
		const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, bool_t bAppend);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_TimelineGroupEdit (strClipOccurrenceId에 row->item.strStableId 전달)
	bool_t Remove_AnimationOccurrence(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const string& strClipOccurrenceId,
		string& strOutStatus);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Duplicate_SelectedTimelineBox
	bool_t Duplicate_AnimationOccurrence(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const string& strClipOccurrenceId,
		string& strOutStatus);
	// 호출 위치 · ValtanActionWorkbench_Animation.cpp의 CValtanActionWorkbench::Transfer_AnimationOccurrence
	bool_t Reorder_AnimationOccurrence(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const string& strClipOccurrenceId,
		size_t iTargetIndex,
		string& strOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionMove (strClipOccurrenceId에 Item.strStableId 전달)
	bool_t Transfer_AnimationOccurrence(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& SourceStage,
		const VALTAN_STAGE_VIEW& TargetStage,
		const string& strClipOccurrenceId,
		size_t iTargetIndex,
		string& strOutStatus);
	enum class TIMELINE_GROUP_EDIT : uint8_t
	{
		MOVE_BOXES,
		DUPLICATE_BOXES,
		DELETE_BOXES
	};
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_TimelineGroupEdit에서 strStableId·strStageId 필드에 값을 기록한다.
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Capture_CompositionSelection에서 eOwner·strPatternId 값을 읽는다.
	struct TIMELINE_SELECTION final
	{
		// TIMELINE_SELECTION의 strPatternId·eOwner 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
		bool operator==(const TIMELINE_SELECTION&) const = default;
		string strPatternId, strStageId, strStableId;
		DETAIL_OWNER eOwner = DETAIL_OWNER::GAMEPLAY_STAGE;
	};
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Select_TimelineBox (반환값을 key에 저장)
	static TIMELINE_SELECTION Timeline_SelectionKey(const TIMELINE_ITEM& Item);
	// 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Build_CompositionTimeline 내부 람다
	bool_t Is_TimelineBoxSelected(const TIMELINE_ITEM& Item) const;
	// 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Apply_CompositionSelection
	void Select_TimelineBox(const TIMELINE_ITEM& Item, bool_t bToggle);
	// 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	void Prune_TimelineSelection();
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Move_SelectedBoxes (edit에 TIMELINE_GROUP_EDIT::MOVE_BOXES 전달)
	bool_t Apply_TimelineGroupEdit(
		const VALTAN_PATTERN_VIEW& Pattern, TIMELINE_GROUP_EDIT edit, int64_t iWallDeltaMs, string& status);
	struct TIMELINE_GROUP_EDIT_ROW;
	// 세 저작 소유자가 rollback할 수 있는 동안 선택 박스의 이동·삭제와 다음 선택 후보를 함께 구성한다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_TimelineGroupEdit 내부 람다
	bool Stage_TimelineGroupEdit(
		const VALTAN_PATTERN_VIEW& Pattern,
		TIMELINE_GROUP_EDIT edit,
		vector<TIMELINE_GROUP_EDIT_ROW>& rows,
		const set<string>& animationIds,
		int64_t& delta,
		vector<TIMELINE_SELECTION>& nextSelection,
		string& message);
	// 기존 stage의 삭제 허용 여부를 확인하고 Balance draft에 빈 Collider를 적용한다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Stage_TimelineGroupEdit (stageId에 stage->strStageId 전달)
	bool Clear_EditableCollider(const VALTAN_PATTERN_VIEW& Pattern, const string& stageId, string& message);
	// 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	// DraftStatus의 값을 출력 참조 strOutStatus로 옮긴다.
	bool_t Duplicate_SelectedTimelineBox(
		const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, string& strOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionMove
	bool_t Move_SelectedStages(const VALTAN_PATTERN_VIEW& Pattern, int64_t deltaMs, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Apply_CompositionSequencerEdits (direction에 Edit.iDirection 전달)
	bool_t Reorder_SelectedStages(const VALTAN_PATTERN_VIEW& Pattern, int32_t direction, string& status);
	// Balance의 동기 편집 transaction 안에서 선택 stage를 이웃과 교환하고 순서가 반영된 후보를 돌려준다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reorder_SelectedStages 내부 람다
	bool Stage_ReorderedTimelineStages(
		const VALTAN_PATTERN_VIEW& original,
		const set<string>& selected,
		int32_t direction,
		VALTAN_PATTERN_VIEW& candidate,
		string& diagnostic);
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Delete_SelectedBoxes
	bool_t Delete_SelectedStages(const VALTAN_PATTERN_VIEW& Pattern, string& strOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline (반환값을 changed에 저장)
	bool_t Delete_SelectedStage(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		string& strOutStatus,
		bool_t bRefreshPreview = true);
	// 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline (반환값을 changed에 저장)
	// DraftStatus의 값을 출력 참조 strOutStatus로 옮긴다.
	bool_t Delete_SelectedTimelineBox(
		const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, string& strOutStatus);

	/* 공용 시퀀서 연결이다. m_TimelineItems를 공통 시간축 사본으로 옮기고, 시퀀서의 편집 요청을 기존 편집 함수로 적용한다.
	   이번 프레임에 시퀀서로 넘긴 문서와 승인 값은 Render_Timeline 안에서만 채우며, 드래그 미리보기가 같은 값을 읽는다. */
	// ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline에서 bMutationAdmitted·bPatternMutationAdmitted 필드에 값을 기록한다.
	// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Ensure_CompositionTimeline에서 bMutationAdmitted·bPatternMutationAdmitted 값을 읽는다.
	struct COMPOSITION_FRAME_INPUT final
	{
		const VALTAN_PATTERN_VIEW* pPattern = nullptr;
		const VALTAN_PATTERN_SOUND_CUE_DOCUMENT* pSounds = nullptr;
		uint32_t iRenderDurationMs = 0u;
		bool_t bMutationAdmitted = false;
		bool_t bPatternMutationAdmitted = false;
	};
	// 시간축 사본의 선택·강조·편집 가능 플래그를 정한 입력이다. 바뀌면 사본을 다시 칠한다.
	// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Ensure_CompositionTimeline에서 Selection·bHasSounds 필드에 값을 기록한다.
	// ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Ensure_CompositionTimeline에서 Selection 값을 읽는다.
	struct COMPOSITION_FLAG_KEY final
	{
		vector<TIMELINE_SELECTION> Selection;
		string strFocusPatternId;
		string strFocusStageId;
		string strFocusStableId;
		DETAIL_OWNER eFocusOwner = DETAIL_OWNER::PATTERN;
		bool_t bMutationAdmitted = false;
		bool_t bPatternMutationAdmitted = false;
		bool_t bHasSounds = false;
		bool_t bManualTest = false;
	};
	// 박스 하나의 소유 규칙(자르기·이동 가능 여부와 원본 cue)이다. 표시 플래그·미리보기·확정이 같은 값을 쓴다.
	struct TIMELINE_BOX_RULES;
	// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Preview_CompositionDrag (반환값을 Rules에 저장)
	TIMELINE_BOX_RULES Resolve_TimelineBoxRules(const COMPOSITION_FRAME_INPUT& Input, const TIMELINE_ITEM& Item) const;
	// 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	void Ensure_CompositionTimeline(const COMPOSITION_FRAME_INPUT& Input);
	// 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Ensure_CompositionTimeline
	void Build_CompositionTimeline(const COMPOSITION_FRAME_INPUT& Input);
	// 시간축 사본의 박스·Stage ID를 m_TimelineItems의 행으로 되돌린다. 같은 문서 세대 안에서만 유효하다.
	// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Preview_CompositionDrag (strId에 drag.strBoxId 전달)
	const TIMELINE_ITEM* Find_CompositionItem(const string& strId, bool_t bStage) const;
	// 선택 Stage에 트랙별 리소스를 추가하는 + 버튼 줄이다. 버튼을 눌렀으면 true이며 호출자는 이번 프레임의 시간축을 그리지 않는다.
	// 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	bool_t Render_LaneAuthoringButtons(const VALTAN_PATTERN_VIEW& Pattern, bool_t bPatternMutationAdmitted);
	// 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	void Apply_CompositionSequencerEdits(
		const COMPOSITION_FRAME_INPUT& Input,
		bool_t bLocalPreviewAdmitted,
		bool_t bSourcePreview,
		bool_t bCanReorderStages);
	// 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Apply_CompositionSequencerEdits
	void Apply_CompositionSelection(const VALTAN_PATTERN_VIEW& Pattern, const COMPOSITION_SEQUENCER_EDIT& Edit);
	// 놓은 드래그를 박스 종류별 기존 편집 함수로 확정한다. 문서를 바꾸면 true다.
	// 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Apply_CompositionSequencerEdits
	bool_t Commit_CompositionTrim(
		const COMPOSITION_FRAME_INPUT& Input,
		const TIMELINE_ITEM& Item,
		const TIMELINE_BOX_RULES& Rules,
		const COMPOSITION_DRAG& Drag);
	// 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Apply_CompositionSequencerEdits
	bool_t Commit_CompositionMove(
		const COMPOSITION_FRAME_INPUT& Input,
		const TIMELINE_ITEM& Item,
		const TIMELINE_BOX_RULES& Rules,
		const COMPOSITION_DRAG& Drag);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EffectResourceTab (pPattern에 target.pattern 전달)
	// pPattern의 strPatternId 값을 입력으로 사용한다.
	void Refresh_EffectV2LocalPreviewAfterMutation(const VALTAN_PATTERN_VIEW* pPattern, string& strInOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EffectResourceTab (pPattern에 target.pattern 전달)
	// pPattern의 strPatternId 값을 입력으로 사용한다.
	void Refresh_PatternLocalPreviewAfterMutation(const VALTAN_PATTERN_VIEW* pPattern, string& strInOutStatus);
	// 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionTrim (occurrenceId에 Item.strStableId 전달)
	bool_t Trim_AnimationOccurrence(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const string& occurrenceId,
		bool_t startEdge,
		int64_t wallDeltaMs,
		string& status);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_SelectedAnimationTiming (strClipOccurrenceId에 Found->clipOccurrenceId 전달)
	bool_t Apply_AnimationOccurrenceTiming(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const string& strClipOccurrenceId,
		uint32_t iSourceStartMs,
		uint32_t iPlayMs,
		string& strOutStatus);
	void Render_SelectedAnimationTiming(const VALTAN_PATTERN_VIEW& Pattern, bool_t bMutationAdmitted);
	// 대표 호출 위치 · ValtanActionWorkbench_Preview.cpp의 CValtanActionWorkbench::Refresh_PatternLocalPreviewAfterMutation (bPause에 Preview.bPaused 전달)
	bool_t Seek_EffectivePreview(
		const VALTAN_PATTERN_VIEW& Pattern, uint32_t iPositionMs, bool_t bPause, string& status);
	//준비 완료 재시도만 Effect V2 revision을 전달한다. 0은 명시적 새 Play의 디스크 freshness 검사다.
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Update_PendingLocalPreview (iPreparedEffectV2Revision에 pending.v2Revision 전달)
	bool_t Play_EffectivePreview(
		const VALTAN_PATTERN_VIEW& Pattern, string& status, uint64_t iPreparedEffectV2Revision = 0u);
	//승인된 Server occurrence의 Stage 시각을 현재 표시 경로에 투영한다. 편집·선택·서버 상태는 변경하지 않는다.
	// 대표 호출 위치 · ValtanActionWorkbench_Preview.cpp의 CValtanActionWorkbench::Render_Preview
	// pPattern의 Stages·strPatternId 값을 입력으로 사용한다.
	void Synchronize_ServerPatternPlayback(const VALTAN_PATTERN_VIEW* pPattern);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_Toolbar
	bool_t Play_ServerVerification(const VALTAN_PATTERN_VIEW& Pattern, string& status);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	void Render_AnimationStageDetails(
		const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, bool_t bMutationAdmitted);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_PreviewWindow
	void Render_Preview(
		const VALTAN_PATTERN_VIEW* pPattern, bool_t bLocalPreviewAdmitted, bool_t bServerVerificationAdmitted);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SelectedBoxDetail
	// pFramePattern의 strPatternId 값을 입력으로 사용한다.
	void Render_Details(
		const VALTAN_PATTERN_VIEW* pPattern,
		const VALTAN_STAGE_VIEW* pStage,
		bool_t bMutationAdmitted,
		bool_t bPatternMutationAdmitted);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	void Render_GameplayStageDetails(
		const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, bool_t bMutationAdmitted);
	// 호출 위치 · ValtanActionWorkbench_Timeline.cpp의 CValtanActionWorkbench::Apply_AuxiliaryTimelineTiming
	bool_t Apply_StageDurationDraft(
		const VALTAN_PATTERN_VIEW& pattern, const string& stageId, uint32_t requestedDurationMs, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionTrim
	bool_t Apply_AuxiliaryTimelineTiming(
		const VALTAN_PATTERN_VIEW& pattern,
		const TIMELINE_ITEM& item,
		uint32_t newStartMs,
		uint32_t newEndMs,
		bool trim,
		string& status);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_AuxiliaryDetails (archetypeId에 cue.strCombatObjectArchetypeId 전달)
	void Render_CombatObjectSoundDetails(const string& archetypeId, const string& hitId, bool_t editable);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	bool_t Render_AuxiliaryDetails(const VALTAN_PATTERN_VIEW& pattern, const VALTAN_STAGE_VIEW& stage, bool editable);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SequencerWindow
	// pPattern의 Stages·bManualServerTest·strPatternId 값을 입력으로 사용한다.
	void Render_Timeline(
		const VALTAN_PATTERN_VIEW* pPattern,
		bool_t bLocalPreviewAdmitted,
		bool_t bMutationAdmitted,
		bool_t bPatternMutationAdmitted);
	// 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_Timeline
	void Render_SelectedStageGapControl(const VALTAN_PATTERN_VIEW& Pattern, bool_t bPatternMutationAdmitted);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Apply_EffectOccurrenceTiming
	// pEffectOverride의 strBindingId·strOccurrenceId 값을 입력으로 사용한다.
	bool_t Validate_TimelineDependencyWindows(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW* pEffectOverride,
		const VALTAN_PATTERN_SOUND_CUE* pSoundOverride,
		string& strOutStatus) const;
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
	// Pattern의 Stages·strPatternId 값을 입력으로 사용한다.
	bool_t Has_PendingSelectedEffectDetails(const VALTAN_PATTERN_VIEW* Pattern) const;
	// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
	bool_t Apply_EffectOccurrenceDetails(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Current,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Candidate,
		string& status);
	// 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionTrim
	bool_t Apply_EffectOccurrenceTiming(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Current,
		uint32_t iSourceStartMs,
		uint32_t iSourceEndMs,
		string& strOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench_Composition.cpp의 CValtanActionWorkbench::Commit_CompositionTrim
	bool_t Apply_SoundTimelinePlacement(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& SourceStage,
		const VALTAN_PATTERN_SOUND_CUE& Current,
		uint32_t iPatternStartMs,
		uint32_t iPlaybackOffsetMs,
		optional<uint32_t> PlaybackDurationMs,
		string& strOutStatus,
		bool_t bRefreshPreview = true);
	bool_t Apply_PatternSoundOccurrenceTiming(
		const VALTAN_PATTERN_VIEW& Pattern,
		const VALTAN_STAGE_VIEW& Stage,
		const VALTAN_PATTERN_SOUND_CUE& Current,
		uint32_t iSourceStartMs,
		string& strOutStatus);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_SemanticLinkedRows
	static bool Begin_LinkedDetailTable(const char_t* id);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_SemanticLinkedRows (owner에 DETAIL_OWNER::ANIMATION 전달)
	void Render_LinkedDetailRow(
		DETAIL_OWNER owner, const string& stableId, const string& label, const char_t* ownerLabel);
	// pPattern의 WorldEventTriggerRefs·strPatternId 값을 입력으로 사용한다.
	void Render_SemanticLinkedRows(const VALTAN_PATTERN_VIEW* pPattern, const VALTAN_STAGE_VIEW* pStage);
	// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	void Request_EffectOwner(
		const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, const VALTAN_PRODUCT_EFFECT_CUE_VIEW& Cue);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EffectResourceTab (patternId에 target.pattern->strPatternId 전달)
	bool_t Append_EffectResourceAtPatternEnd(const string& patternId, string& status);
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Append_EffectResourceAtPatternEnd에서 지역 선언에 쓰고, CValtanActionWorkbench::Stage_AppendedEffect에서 매개변수로 받는다.
	struct EFFECT_APPEND_RESULT
	{
		VALTAN_PATTERN_VIEW candidate;
		string stageId, occurrenceId;
		uint64_t endMs = 0u;
	};
	// Effect 추가에 필요한 stage와 cue를 만든다. 호출자는 두 draft의 commit 성공 뒤에만 결과를 선택한다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Append_EffectResourceAtPatternEnd 내부 람다
	bool Stage_AppendedEffect(
		const string& patternId, uint32_t durationMs, bool v1, EFFECT_APPEND_RESULT& result, string& diagnostic);
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	void Reload_SemanticValtanEffects(bool_t bReloadCatalog = true);
	// V2 리소스 목록을 갱신할 때 현재 읽기 세대의 binding과 패턴 이름으로 검색 정보를 만든다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_SemanticValtanEffects (id에 Document.strEffectId 전달)
	void Describe_EffectV2Resource(const EFFECT_V2_CATALOG_SNAPSHOT& snapshot, const string& id, const string& name);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Select_Stage
	void Reset_EffectCueEditor();
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SessionWindow
	void Render_WindowMenu();
	bool_t Render_SessionWindow(
		const VALTAN_PATTERN_VIEW* pPattern, const VALTAN_STAGE_VIEW* pStage, bool_t bPatternMutationAdmitted);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render
	void Render_PatternsWindow(
		const VALTAN_PATTERN_VIEW* pPattern, const VALTAN_STAGE_VIEW* pStage, bool_t bPatternMutationAdmitted);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_PatternsWindow
	void Render_PatternsPane(
		const VALTAN_PATTERN_VIEW* pPattern, const VALTAN_STAGE_VIEW* pStage, bool_t bPatternMutationAdmitted);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render
	void Render_PreviewWindow(
		const VALTAN_PATTERN_VIEW* pPattern, bool_t bLocalPreviewAdmitted, bool_t bServerVerificationAdmitted);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render
	void Render_SequencerWindow(
		const VALTAN_PATTERN_VIEW* pPattern,
		bool_t bLocalPreviewAdmitted,
		bool_t bMutationAdmitted,
		bool_t bPatternMutationAdmitted);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render
	void Render_DetailsWindow();
	bool m_bObjectWorkspace = false;
	// 열린 탭이 이 프레임에 차용하는 편집 대상이다. 패턴 교체 뒤에는 두 포인터 모두 다시 구한다.
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_ResourcesPane에서 stage 필드에 값을 기록한다.
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EffectResourceTab에서 canEditPattern·pattern 값을 읽는다.
	struct RESOURCE_EDIT_TARGET final
	{
		const VALTAN_PATTERN_VIEW* pattern{};
		const VALTAN_STAGE_VIEW* stage{};
		bool_t canEditStage{};
		bool_t canEditPattern{};
	};
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render
	void Render_ResourcesWindow(
		const VALTAN_PATTERN_VIEW* pPattern, bool_t bMutationAdmitted, bool_t bPatternMutationAdmitted);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_ResourcesWindow
	// pPattern의 Stages·strPatternId 값을 입력으로 사용한다.
	void Render_ResourcesPane(
		const VALTAN_PATTERN_VIEW* pPattern, bool_t bMutationAdmitted, bool_t bPatternMutationAdmitted);
	// Effect Append가 패턴 저장소를 교체하면 true를 반환해 이번 프레임의 차용을 끝낸다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_ResourcesPane
	bool Render_EffectResourceTab(const RESOURCE_EDIT_TARGET& target);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_ResourcesPane
	void Render_SoundResourceTab(const RESOURCE_EDIT_TARGET& target);
	// 현재 표시 이름이 한 줄인 리소스 행을 표시한 뒤 같은 규칙을 자식 카테고리에 적용한다.
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EffectResourceTab
	void Mark_EffectResourceLeafLayout(COMPOSITION_RESOURCE_TREE_NODE& node);
	// 검색 중 카테고리를 펼치고, 브랜치별 ID를 유지한 채 하위 행 선택을 같은 렌더 함수로 보낸다.
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EffectResourceTab
	void Render_EffectResourceCategory(const COMPOSITION_RESOURCE_TREE_NODE& node, bool restoreBranch, bool searching);
	// 현재 행의 stable ID로 선택을 바꾸고 드래그 시 그 리소스의 값 사본을 제공한다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EffectResourceCategory 내부 람다
	void Render_EffectResourceRow(size_t index);
	// Event 선택은 이 패널이 소유한 Sound 탭과 상세 창에만 적용한다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SoundResourceTab 내부 람다
	void Render_SoundResourceRow(size_t i);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render
	void Render_BossPatternWindow(
		const VALTAN_PATTERN_VIEW* pPattern,
		std::uint64_t iPatternViewDraftGeneration,
		bool_t bMutationAdmitted,
		bool_t bPatternMutationAdmitted);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_PatternInventory
	// pPattern의 Stages·strDisplayName·strPatternId 값을 입력으로 사용한다.
	void Render_BossPatternPane(
		const VALTAN_PATTERN_VIEW* pPattern,
		std::uint64_t iPatternViewDraftGeneration,
		bool_t bMutationAdmitted,
		bool_t bPatternMutationAdmitted);
	// 호출 위치 · ValtanActionWorkbench_Blueprint.cpp의 CValtanActionWorkbench::Render_BossPatternPane
	bool_t Render_BossPatternStageTopologyControls(
		const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, bool_t bPatternMutationAdmitted);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SupplementalResources (eLane에 TIMELINE_LANE::COLLIDER 전달)
	void Request_LaneAuthoring(TIMELINE_LANE eLane, const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage);
	// 선택한 트랙의 추가 버튼이 같은 패턴·stage·clip을 리소스 창의 Append 대상으로 연다.
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Request_LaneAuthoring (eDomain에 RESOURCE_DOMAIN::ANIMATION 전달)
	void Open_LaneResources(
		const VALTAN_PATTERN_VIEW& Pattern, const VALTAN_STAGE_VIEW& Stage, RESOURCE_DOMAIN eDomain);

	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_PatternsPane
	const char_t* Admission_Label() const;
	// 대표 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_Details
	static const char_t* Owner_Label(DETAIL_OWNER eOwner);
	// 호출 위치 · ValtanActionWorkbench_TimelinePanel.cpp의 CValtanActionWorkbench::Render_LaneAuthoringButtons
	static const char_t* Lane_Label(TIMELINE_LANE eLane);

private:
	// 공용 shell의 각 pane은 End_WorkbenchFrame까지 같은 불변 view를 차용한다.
	const VALTAN_PATTERN_VIEW* m_pWorkbenchFramePattern = nullptr;
	const VALTAN_STAGE_VIEW* m_pWorkbenchFrameStage = nullptr;
	std::uint64_t m_iWorkbenchFrameDraftGeneration = 0u;
	bool_t m_bWorkbenchFrameLocalPreviewAdmitted = false;
	bool_t m_bWorkbenchFrameMutationAdmitted = false;
	bool_t m_bWorkbenchFramePatternMutationAdmitted = false;
	bool_t m_bWorkbenchFrameActive = false;
	bool_t m_bWorkbenchReloadRequested = false;
	bool_t m_bSharedPaneRendering = false;
	int32_t m_iWorkbenchReportedPatternTab = -1;
	bool_t m_bWorkbenchReportedTimelineMaximized = false;

	// CToolWorkspace의 애니메이션 도구와 CActionWorkbenchSessions의 밸런스·보스 도구를 차용한다. 생성자가 받은 주소를 보관하며 이 클래스가 delete하지 않는다.
	// CDevTool_Manager::Release_AuthoringTools는 이 Workbench를 먼저 해제한 뒤 차용 대상을 해제한다.
	// 프레임·pane 호출과 이 멤버 갱신은 저작 세션의 UI 스레드에서 수행하며 worker가 이 포인터로 UI 상태를 직접 바꾸지 않는다.
	CAnimation_Tool* m_pAnimationTool = nullptr;
	CBalanceTool* m_pBalanceTool = nullptr;
	CValtanBossTool* m_pValtanBossTool = nullptr;

	// 로드에 성공한 정본의 읽기 모델을 값으로 소유한다. 원본 파일 자체나 BalanceTool의 편집 draft가 아니다.
	// 선택·프레임 포인터와 역방향 인덱스는 이 저장소 또는 effective cache를 차용하므로 교체 시 함께 무효화해야 한다.
	VALTAN_PATTERN_TREE_VIEW m_CanonicalView;
	CEncounterPatternReference m_ProductFallbackEncounter;
	/* Valtan Boss Tool의 Complete Play 허용 여부를 조회하는 Product 목록이다.
	   Browser의 canonical 목록과 역할이 다르다. Find_PatternById는 호환 Pattern도 찾지만 Server 재생은 이 목록으로 별도 판단한다. */
	VALTAN_TOOL_TEST_INVENTORY m_PlayableInventory;
	// 원본 행동·시퀀스 조합 키로 정렬한 색인이다. lower_bound로 후보를 찾고 일치한 항목의 소유 패턴 목록을
	// 확인한다.
	vector<SOURCE_SEQUENCE_OWNER_INDEX_ENTRY> m_SourceSequenceOwnerIndex;
	std::uint64_t m_iCanonicalDisplayGeneration = 0u;
	std::uint64_t m_iSourceSequenceOwnerIndexGeneration = ~std::uint64_t{0u};
	VALTAN_PATTERN_SHAKE_CUE_DOCUMENT m_PatternShakes;
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT m_CombatObjectSounds;
	VALTAN_VIEW_ADMISSION m_eAdmission = VALTAN_VIEW_ADMISSION::UNLOADED;
	DETAIL_OWNER m_eDetailOwner = DETAIL_OWNER::PATTERN;
	bool_t m_bLoadAttempted = false;
	bool_t m_bProductFallbackReady = false;
	/* publisher가 canonical 바이트 범위 잠금을 가진 동안 읽기 승인이 일시 실패할 수 있다.
	   이를 영구적인 빈 Browser로 굳히지 않도록 Render가 재시도 시각을 확인하고 다시 로드를 요청한다. */
	bool_t m_bCanonicalReloadRetryPending = false;
	double m_dNextCanonicalReloadRetrySeconds = 0.0;
	bool_t m_bPatternShakesReady = false;
	bool_t m_bCombatObjectSoundsReady = false;
	bool_t m_bResetLayoutRequested = false;
	bool_t m_bApplyResetLayoutThisFrame = false;
	bool_t m_bPatternsWindowVisible = true;
	/* Sequence에서 Pattern 편집으로 이어지는 한 번의 탭 이동 요청이다.
	   0은 저장 Pattern Browser, 1은 Create New Pattern을 선택한다. */
	int32_t m_iRequestedPatternTab = -1;
	bool_t m_bPreviewWindowVisible = true;
	bool_t m_bSequencerWindowVisible = true;
	bool_t m_bDetailsWindowVisible = true;
	bool_t m_bResourcesWindowVisible = true;
	bool_t m_bSessionWindowVisible = false;
	bool_t m_bBossPatternWindowVisible = false;
	bool_t m_bBossPatternFocusRequested = false;
	bool_t m_bBossPatternFitRequested = false;
	bool_t m_bLoopPreview = true;
	VALTAN_PATTERN_PREVIEW_PATH m_ePreviewPath = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
	VALTAN_PATTERN_PREVIEW_PATH m_eStagedPreviewPath = VALTAN_PATTERN_PREVIEW_PATH::END;
	std::uint64_t m_iPreviewDraftGeneration = 0u;
	bool_t m_bPreviewOwnerClaimRequested = false;
	bool_t m_bPreviewOwnerActive = false;
	string m_strCinematicPreviewStatus;
	/* 사용자의 Save & Publish 요청 한 번을 기억한다. source Save가 소비·해제하며
	   실제 publisher 실행과 Server revision 승인은 이후의 별도 절차다. */
	bool_t m_bPublishWithPendingSave = false;
	bool_t m_bProductSourceReady = false;
	string m_strProductReadiness;
	bool_t m_bOpenAnimationToolRequested = false;
	bool_t m_bEffectToolOpenRequested = false;
	CBoneAnimationWorkbench m_BoneEditor;

	// Undo는 선택과 소유 도구의 값 복사본을 기록한다. shared_ptr<const>는 이력 항목들이 같은 불변 값을 공유하도록 한다.
	// 디스크 revision을 과거로 돌리는 기능은 아니며 복원할 때 현재 소유 도구의 generation을 먼저 대조한다.
	struct HISTORY_SCOPE;
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_SupplementalResources (cameraId에 camera.id 전달)
	bool Append_RecoveryCameraResource(
		const string& effectId,
		const string& cameraId,
		const string& patternId,
		const string& stageId,
		uint32_t startMs,
		string& status);
	struct EDIT_HISTORY_VALUES;
	struct EDIT_HISTORY_STATE;
	using HISTORY_STATE = shared_ptr<const EDIT_HISTORY_STATE>;
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Begin_EditHistory
	HISTORY_STATE Capture_EditHistory();
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Begin_WorkbenchFrame
	void Begin_EditHistory();
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Undo_Edit
	void Finish_EditHistory(bool force = false);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Undo_Edit 내부 람다
	bool Restore_EditHistory(const EDIT_HISTORY_STATE& state, string& status);
	// 대표 호출 위치 · ValtanActionWorkbench_Preview.cpp의 CValtanActionWorkbench::Render_Preview
	void Render_EditHistoryButtons(const char* id);
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::End_WorkbenchFrame
	void Process_EditHistoryRequest();
	// 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical
	void Clear_EditHistory();
	CEditorUndoHistory<HISTORY_STATE> m_EditHistory{16u};
	shared_ptr<const EDIT_HISTORY_VALUES> m_HistoryValues;
	HISTORY_STATE m_FrameHistoryBefore;
	array<std::uint64_t, 5> m_HistoryGenerations{};
	int m_PendingHistoryDirection = 0;
	bool m_bKeepHistoryOnReload = false;
	bool m_bHistoryWindowFocused = false;
	vector<TIMELINE_SELECTION> m_TimelineSelection;
	// 선택은 포인터나 vector index 대신 stable ID로 남긴다. 목록 정렬·행 추가·canonical 재로드 뒤에는 이 ID로 다시 조회한다.
	// 종류가 다른 occurrence는 DETAIL_OWNER와 Stage ID까지 함께 사용해 같은 문자열만으로 대상을 혼동하지 않게 한다.
	string m_strSelectedPatternId;
	string m_strSelectedStageId;
	string m_strSelectedStableId;
	bool_t m_bDetailFocusRequested = false;
	optional<RESOURCE_DOMAIN> m_RequestedResourceTrack;
	bool_t m_bResourcesWindowExpandRequested = false;
	bool_t m_bResourcesWindowFocusRequested = false;
	string m_strResourceTargetPatternId;
	string m_strResourceTargetStageId;
	string m_strResourceTargetClipOccurrenceId;
	string m_strPinnedAuthoringSourceRevision;
	string m_strPinnedCanonicalSourceRevision;
	string m_strDisplayProvenance = "No canonical Product display has been admitted.";
	string m_strStatus = "Load the canonical Valtan graph to begin composition.";
	string m_strPatternSaveStatus;
	string m_strSoundStatus;
	LostArk::Shared::GameplayDataRevision m_LastPatternSoundAutoApplyRevision{};
	vector<string> m_PatternSoundEvents;
	string m_strSoundAddClipOccurrenceId;
	string m_strSoundAddEvent;
	uint32_t m_iSoundAddStartMs = 0u;
	VALTAN_PATTERN_SOUND_REPEAT_POLICY m_eSoundAddRepeatPolicy = VALTAN_PATTERN_SOUND_REPEAT_POLICY::ONCE;
	string m_strShakeStatus;
	string m_strCombatObjectSoundStatus;
	array<char_t, 160u> m_PatternSearch{};
	array<char_t, 160u> m_ResourceSearch{};
	array<char_t, 160u> m_EffectSearch{};
	array<char_t, 160u> m_SoundSearch{};
	int32_t m_iDamageProfileSelection = 0;
	uint32_t m_iManualStageInsertDurationMs = 1000u;
	bool_t m_bAuthoringDraftDirty = false;
	bool_t m_bPatternSoundDependencyDirty = false;
	bool_t m_bConfirmDiscardPatternSoundDraft = false;
	optional<PENDING_PATTERN_SELECTION> m_PendingPatternSelection;
	PENDING_PATTERN_SELECTION_DECISION m_ePendingPatternSelectionDecision = PENDING_PATTERN_SELECTION_DECISION::NONE;
	bool_t m_bPendingPatternSelectionModalRequested = false;
	bool_t m_bSavePatternRequested = false;
	bool_t m_bPatternSaveResultAvailable = false;
	bool_t m_bPatternSaveSucceeded = false;
	VALTAN_WORKBENCH_PUBLISH_STATE m_Publish;
	VALTAN_ANIMATION_PANEL_STATE m_AnimationPanel;
	VALTAN_TIMELINE_PANEL_STATE m_TimelinePanel;
	VALTAN_CAMERA_PANEL_STATE m_CameraPanel;

	// timeline은 한 번 결합한 표시 행을 순서대로 그리므로 vector로 보관한다. lane별 겹침 수는 고정 크기 array다.
	// Pattern·경로·각 소유 도구의 generation/revision이 cache key이며 내용이 바뀌면 Build_Timeline로 다시 계산한다.
	vector<TIMELINE_ITEM> m_TimelineItems;
	// Build_Timeline이 m_TimelineItems를 다시 만든 횟수다. 공용 시퀀서 사본이 이 값으로 다시 만들지 정한다.
	std::uint64_t m_iTimelineBuildSerial = 0u;
	// 공용 시퀀서와 그 시간축 사본이다. 사본의 박스·Stage 순번은 아래 두 vector로 m_TimelineItems 행 번호에 대응한다.
	CCompositionSequencer m_CompositionSequencer;
	COMPOSITION_TIMELINE m_CompositionTimeline;
	vector<COMPOSITION_SEQUENCER_EDIT> m_CompositionEdits;
	// 조합 문서의 박스 순번에서 현재 화면 행으로 가는 표다. 선택 항목을 찾을 때 행 범위를 다시 확인하며 저장 ID로
	// 쓰지 않는다.
	vector<size_t> m_CompositionBoxItems;
	// 단계와 개별 박스는 별도로 매핑한다. 같은 번호가 있어도 단계 헤더와 그 안의 타임라인 박스를 혼동하지 않는다.
	vector<size_t> m_CompositionStageItems;
	COMPOSITION_FRAME_INPUT m_CompositionInput;
	// 사본을 만든 문서 입력이다. 행 세대가 바뀌어도 내용 해시가 같으면 문서 세대를 올리지 않아 진행 중 드래그를 유지한다.
	std::uint64_t m_iCompositionBuildSerial = ~std::uint64_t{0u};
	std::uint64_t m_iCompositionContentHash = 0u;
	std::uint32_t m_iCompositionRenderDurationMs = 0u;
	string m_strCompositionPatternId;
	std::uint64_t m_iCompositionDocumentRevision = 0u;
	COMPOSITION_FLAG_KEY m_CompositionFlagKey;
	string m_strCompositionLastStatus;
	string m_strTimelineCachePatternId;
	VALTAN_PATTERN_PREVIEW_PATH m_eTimelineCachePreviewPath = VALTAN_PATTERN_PREVIEW_PATH::END;
	std::uint64_t m_iTimelineCacheDraftGeneration = ~std::uint64_t{0u};
	std::uint64_t m_iTimelineCacheSoundGeneration = ~std::uint64_t{0u};
	std::uint64_t m_iTimelineCacheEffectV2Revision = ~std::uint64_t{0u};
	std::uint64_t m_iTimelineCacheEffectV1Revision = ~std::uint64_t{0u};
	uint32_t m_iTimelineDurationMs = 0u;
	uint32_t m_iPlayheadMs = 0u;

	/* 타입이 정해진 Pattern draft를 표시용 값으로 만들면 string/vector도 복사된다.
	   선택 Pattern·canonical revision·draft generation을 cache key로 사용해 같은 key의 프레임에서는 그 복사본을 재사용한다. */
	VALTAN_PATTERN_VIEW m_EffectivePatternCache;
	string m_strEffectivePatternCachePatternId;
	string m_strEffectivePatternCacheCanonicalRevision;
	std::uint64_t m_iEffectivePatternCacheDraftGeneration = ~std::uint64_t{0u};
	bool_t m_bEffectivePatternCacheReady = false;
	// Effect 준비는 다음 프레임까지 이어질 수 있다. Pattern 포인터 대신 ID·revision·재생 위치를 복사해 대기한다.
	// 재개할 때 generation이 달라졌으면 오래된 요청을 적용하지 않는다. effectIds는 준비 상태를 다시 조회할 대상 목록이다.
	// ValtanActionWorkbench_Preview.cpp의 CValtanActionWorkbench::Play_EffectivePreview에서 canonicalGeneration·draftGeneration 필드에 값을 기록한다.
	struct PENDING_LOCAL_PREVIEW final
	{
		string patternId;
		vector<string> effectIds;
		uint64_t draftGeneration = 0u, canonicalGeneration = 0u, v1Revision = 0u, v2Revision = 0u;
		VALTAN_PATTERN_PREVIEW_PATH path = VALTAN_PATTERN_PREVIEW_PATH::NORMAL;
		uint32_t positionMs = 0u;
		bool pause = false;
	};
	optional<PENDING_LOCAL_PREVIEW> m_PendingLocalPreview;

	// graph snapshot은 현재 선택과 preview 분기 override의 파생 결과다. node/edge index는 이 snapshot 내부에서만 유효하다.
	// 시도 key도 기록하므로 잘못된 동일 입력을 매 프레임 재투영하지 않고 새 입력에서 다시 시도한다.
	ACTION_COMPOSITION_GRAPH_SNAPSHOT m_BossPatternGraphSnapshot;
	ACTION_COMPOSITION_GRAPH_ERROR m_BossPatternGraphError;
	vector<ACTION_COMPOSITION_GRAPH_OUTCOME_OVERRIDE> m_BossPatternOutcomeOverrides;
	string m_strBossPatternRoutePatternId;
	string m_strBossPatternGraphAttemptPatternId;
	string m_strBossPatternGraphAttemptCanonicalRevision;
	std::uint64_t m_iBossPatternGraphAttemptDraftGeneration = ~std::uint64_t{0u};
	std::uint64_t m_iBossPatternGraphAttemptRouteGeneration = ~std::uint64_t{0u};
	std::uint64_t m_iBossPatternRouteGeneration = 0u;
	bool_t m_bBossPatternGraphAttempted = false;
	bool_t m_bBossPatternGraphReady = false;
	f32_t m_fBossPatternPanX = 0.f;
	f32_t m_fBossPatternPanY = 0.f;
	f32_t m_fBossPatternZoom = 1.f;

	string m_strEffectPatternId;
	string m_strEffectStageId;
	string m_strEffectOccurrenceId;
	string m_strEffectAssetId;
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_SemanticValtanEffects에서 categories·displayName 필드에 값을 기록한다.
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_SemanticValtanEffects에서 displayName·fullRestore 값을 읽는다.
	struct EFFECT_RESOURCE_LABEL final
	{
		string displayName;
		string searchText;
		bool fullRestore = false;
		string status;
		vector<string> categories;
		vector<vector<string>> patternCategories;
	};
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EffectResourceTab에서 displayName·label 필드에 값을 기록한다.
	// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Render_EffectResourceRow에서 assetId·displayName 값을 읽는다.
	struct EFFECT_RESOURCE_ITEM final
	{
		EFFECT_RESOURCE_KIND kind = EFFECT_RESOURCE_KIND::V1_PATTERN;
		string assetId;
		// 기존 filter/catalog revision으로 함께 갱신되는 UI 값이며 저장 ID가 아니다.
		string displayName, label;
	};
	vector<EFFECT_RESOURCE_ITEM> m_EffectResourceRows;
	// resource ID를 key로 label·검색 정보를 찾는다. 표시는 m_EffectResourceRows의 순서를 사용하고 map을 저장 ID 발급기로 쓰지 않는다.
	// std::less<>는 string_view 등으로 조회할 때 임시 std::string을 만들지 않는 이종 key 비교를 허용한다.
	map<string, EFFECT_RESOURCE_LABEL, std::less<>> m_EffectResourceLabels;
	VALTAN_CINEMATIC_EFFECT_LIBRARY m_CinematicEffectLibrary;
	string m_strCinematicEffectLibraryStatus;
	bool_t m_bCinematicEffectLibraryLoadAttempted = false;
	optional<EFFECT_RESOURCE_KEY> m_PendingEffectResourceOpen;
	optional<EFFECT_RESOURCE_KEY> m_PendingEffectResourcePreview;
	bool_t m_bShowOtherEffectOwners = false;
	vector<string> m_SemanticValtanEffectAssetIds;
	// 필터 결과는 원본 리소스 행 번호만 가리킨다. 검색할 때마다 자산 이름과 분류를 복제하지 않고 같은 행의 표시 정보에
	// 접근한다.
	vector<size_t> m_FilteredEffectAssetIndices;
	vector<string> m_EffectV2DocumentIds;
	vector<int32_t> m_EffectV2DocumentTypes;
	vector<string> m_EffectV2GroupIds;
	vector<size_t> m_FilteredEffectV2DocumentIndices;
	vector<size_t> m_FilteredEffectV2GroupIndices;
	COMPOSITION_RESOURCE_TREE_NODE m_EffectResourceTree;
	string m_strEffectFilterQuery;
	bool_t m_bEffectFilterDirty = true;
	bool_t m_bSemanticValtanEffectLoadAttempted = false;
	std::uint64_t m_iEffectV2CatalogRevision = 0u;
	string m_strEffectCatalogStatus;
	EFFECT_RESOURCE_KIND m_eEffectAddResourceKind = EFFECT_RESOURCE_KIND::V1_PATTERN;
	uint32_t m_iEffectV2AddStartMs = 0u;
	bool_t m_bEffectAddUsesStageClock = true;
	string m_strEffectAddAssetId;
	string m_strEffectAddClipOccurrenceId;
	/* Box Details의 입력은 Apply가 검증하고 기존 V2 소유 도구에 정확한 binding을 stage할 때까지 세션 draft로 남는다. */
	EFFECT_V2_BINDING m_EffectV2BindingEditDraft;
	string m_strEffectV2BindingEditId;
	uint64_t m_iEffectV2BindingEditRevision = 0u;
	array<char_t, 160u> m_EffectV2AnchorSlot{};
	array<char_t, 160u> m_WorldObjectSearch{};
	array<char_t, 160u> m_SummonResourceSearch{};
	vector<string> m_SceneProfileResourceIds;
	vector<string> m_LightResourceIds;
	string m_strEffectEditIdentity;
	VALTAN_PRODUCT_EFFECT_CUE_VIEW m_EffectCueEditDraft;
	vector<size_t> m_FilteredSoundEventIndices;
	COMPOSITION_RESOURCE_TREE_NODE m_SoundResourceTree;
	string m_strSoundFilterQuery;
	bool_t m_bSoundFilterDirty = true;

public:
	CValtanActionWorkbench(
		CAnimation_Tool* pAnimationTool, CBalanceTool* pBalanceTool, CValtanBossTool* pValtanBossTool);
};

// Client 이름 공간 끝. 문서 데이터의 정의·게시·Server 실행은 각각 기존 소유 계층에 남는다.
NS_END
