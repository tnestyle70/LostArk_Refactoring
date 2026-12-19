#pragma once

#include "CompositionEditing.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonActionWorkbench_TimelineState.h"
#include "KoukuDraftEditor.h"
#include "KoukuCompositionWorkbench.h"
#include "BoxDetailKoukuComposition.h"
#include "KoukuSaydonActionWorkbench_CameraState.h"
#include "KoukuSaydonActionWorkbench_PreviewState.h"

// 시퀀서가 쿠크 패턴 문서와 독립 시퀀스 문서마다 하나씩 빌리는 공통 편집기다.
#include "EffectRecoveryCamera.h"
#include "CompositionResourceTree.h"        // Animation/Action 검색 결과를 화면용 트리로 묶는다.
#include "EffectAuthoringResourceTree.h"    // V1/V2 Effect의 원본 자원과 폴더 분류를 표시한다.
#include "CompositionAnimationResource.h"   // 공용 Resources에서 들어오는 clip·sequence 값 계약이다.
#include "KoukuCinematicAnimationCatalog.h" // 여러 actor의 연출 Animation을 한 번에 추가할 자료형이다.
#include "CompositionWorkbenchSession.h"    // 공용 shell·MapTool이 호출하는 pane와 clipboard 인터페이스다.
#include "CompositionModel.h"
#include "CompositionSequencer.h"           // 모든 카테고리가 같이 쓰는 시퀀서와 시간축 모델이다.
#include "EditorUndoHistory.h"              // 문서·선택·외부 World snapshot을 한 편집 이력으로 보관한다.
#include "KoukuSaydonCompositionDocument.h" // 저작 정의·occurrence와 검증/원자 저장의 문서 소유자다.

NS_BEGIN(Client)
NS_BEGIN(KoukuWorkbenchDetail)
struct TIMELINE_SELECTION_MOVE;
NS_END
// 모델은 콜백에서 빌려 쓰고 World 문서는 불변 사본으로 공유하므로 여기서는 선언만 필요하다.
enum class ANIMATION_BONE_TARGET : uint8_t;
struct ANIMATION_MODEL_TARGET_VIEW;
class CWorldSequenceDocument;

// Play Pattern 클릭 시 고정한 저작 문서의 실행 준비 결과다. MainApp이 BossTool에 값으로 넘긴다.
// 임시 gameplay/presentation/encounter projection이며 저작 Save나 정식 Publish 결과가 아니다.
// revision은 저장본, draft generation은 이 세션의 편집본, world generation은 접속 월드를 구분한다.
// SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_ServerPlayRequests에서 지역 선언에 쓰고, KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_Draft에서 매개변수로 받는다.
struct KOUKU_DRAFT_PLAY_REQUEST final
{
	// bBundle에 따라 target은 Bundle 또는 Pattern ID다. 관문과 대상 배치는 준비/입장 검증에 사용한다.
	string strTargetId, strGateId;
	bool bBundle = false;
	std::uint32_t iSourceRevision = 0u;
	std::uint64_t iDraftGeneration = 0u, iWorldGeneration = 0u;
	// 게시·서버 준비 소비자가 선택한 실행 범위를 확인한다. 포인터나 화면 row index를 보내지 않는다.
	vector<string> TargetPlacementIds, PatternIds, BundleIds;
	// 임시 projection 파일에서 읽은 bytes를 요청 자체가 소유하여 준비 디렉터리 수명과 분리한다.
	string GameplayRows, PresentationJson, EncounterJson;
};

// 왼쪽 계층 선택은 타임라인의 box 선택과 별개다. 같은 ID 문자열도 이 종류로 해석한다.
enum class KOUKU_PATTERN_SELECTION : std::uint8_t
{
	GATE,
	FOLDER,
	BUNDLE,
	PATTERN,
	BINGO_PARENT
};

// MainApp이 World 문서의 Animation track을 타임라인 표시용 값으로 투영한 행이다.
// 원본 문서 포인터를 보관하지 않아 World 문서 재로드 이후에도 조회 목록 자체는 유효하다.
// SequencerPreviewOwnership.cpp의 CDevTool_Manager::Refresh_WorldObjectResources에서 지역 선언에 쓰는 형식이다.
struct KOUKU_WORLD_ANIMATION_INFO final
{
	string strClipName, strSlotId, strDisplayName;
	// local start는 Motion 내부 ms다. instance speed와 track rate는 각각 시간 변환과 clip 재생에 쓰인다.
	std::uint32_t iLocalStartMs = 0u;
	double fInstanceSpeed = 1., fTrackPlaybackRate = 1.;
	// 표시 start/end는 instance delay + local time / instance speed, 합성 rate는 두 배속의 곱이다.
	// source in/out(ms)은 원본 clip 구간이므로 표시 시계와 별도로 보존한다.
	double fStartMs = 0., fEndMs = 0., fPlaybackRate = 1.;
	std::uint32_t iSourceStartMs = 0u, iSourceEndMs = 0u;
	bool bLoop = false, bHoldLastFrame = false;
};

// World lane 드래그가 외부 문서 소유자에게 보내는 편집값이다. expectedStartMs로 같은 slot의
// 이전 시작 시각을 확인하고, 새 시작과 source 구간만 요청해 무관한 World 설정을 보존한다.
// KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Resolve_CompositionBoxChange에서 지역 선언에 쓰는 형식이다.
struct KOUKU_WORLD_ANIMATION_EDIT final
{
	string instanceId, slotId, clipName;
	std::uint32_t expectedStartMs = 0u, startMs = 0u, sourceInMs = 0u, sourceOutMs = 0u;
};

// World Resources 한 행의 값 snapshot이다. 일반 행의 strInstanceId는 Motion instance,
// bMotionGroup 행은 여러 Motion을 묶은 Object ID다. 이 구분을 Append가 소비한다.
// bound XZ는 연결된 배치의 월드 좌표(m)이며 Roulette 중심 복사에 사용한다.
// SequencerPreviewOwnership.cpp의 CDevTool_Manager::Refresh_WorldObjectResources에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Build_CompositionTimeline에서 매개변수로 받는다.
struct KOUKU_WORLD_SEQUENCE_RESOURCE final
{
	string strInstanceId;
	string strDisplayName;
	std::uint32_t iDurationMs = 0u;
	bool_t bHasBoundPlacement = false;
	f32_t fBoundX = 0.f;
	f32_t fBoundZ = 0.f;
	string strObjectResourceId;
	bool_t bEnabled = true;
	bool_t bSupportsPlacement = false;
	// 저장된 Motion 기준 위치만 복사한다. emission 간격과 key offset은 원본 local 좌표에 남는다.
	array<double, 3u> SavedPosition{};
	string strObjectDisplayName;
	string strAnchorKind = "WORLD";
	bool_t bDefaultMotion = false;
	// 모델 없는 Object의 저장된 Motion 묶음이면 strInstanceId를 group ID로 해석한다.
	bool_t bMotionGroup = false;
	// 이 기본 Motion을 유일하게 소유하는 저장 group이 있으면 Object Append가 그 group을 사용한다.
	string strAppendGroupObjectId;
	vector<string> AnimationClips;
	string strModelAssetId;
	vector<KOUKU_WORLD_ANIMATION_INFO> AnimationTracks;
	// Motion의 저작 emission 수다. seeded emitter는 1이며 Box Detail은 이 범위 안에서 행을 고른다.
	std::uint32_t iEmissionCount = 1u;
	// 파괴 수명과 최대 HP는 원본 Object의 표시/배치 정보다. 현재 전투 HP를 추적하는 값은 아니다.
	bool_t bUntilDestroyed = false;
	std::uint32_t iMaximumHp = 0u;
};

// Composition의 World box에서 Object Tool을 열 때 MainApp이 소비하는 일회성 deep link다.
// 원래 pattern/occurrence와 workspace를 함께 보내 편집 결과가 돌아갈 소유자를 구분한다.
// DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Sequencer에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Consume_WorldObjectEditRequest에서 매개변수로 받는다.
struct KOUKU_WORLD_OBJECT_EDIT_REQUEST final
{
	string strObjectId;
	string strMotionInstanceId;
	string strPatternId, strOccurrenceId;
	bool bSequenceWorkspace = false, bExplicitPlacement = false;
	bool bFocusAnimationClips = false;
	// MAP box의 임시 배치는 이 occurrence 소유다. 공유 Motion의 원점으로 덮어쓰지 않는다.
	optional<KOUKU_SAYDON_WORLD_PLACEMENT> PreviewPlacement;
};

// resource와 occurrence를 복사해 다음 MainApp update까지 보존하는 재생 요청이다.
// 편집 중 원본 vector가 바뀌어도 소비자가 dangling pointer를 읽지 않도록 값으로 전달한다.
// SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest에서 지역 선언에 쓰고, SequencerPreviewWorld.cpp의 SequencerPreview::Build_ResourcePreviewPattern에서 매개변수로 받는다.
struct KOUKU_PRESENTATION_PREVIEW_REQUEST final
{
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE Resource;
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE Occurrence;
	// 배치만 미리 볼 때 함께 표시할 World box들이다. 보스나 Logic 실행을 시작하지 않는다.
	vector<KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE> WorldBoxes;
	string strSourcePatternId;
	// 이 occurrence가 실제 활성 preview와 일치할 때만 기존 시계를 유지하며 편집값을 반영한다.
	string strEditedOccurrenceId;
};

// Summon box의 미적용 배치값을 실제 preview 소유자에게 전달한다. 저작 원본 저장과 분리된 값이다.
// SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Consume_SummonPlacementPreviewRequest에서 매개변수로 받는다.
struct KOUKU_SUMMON_PLACEMENT_PREVIEW_REQUEST final
{
	string strPatternId;
	KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE Occurrence;
};

// 동일 pattern/occurrence의 transform preview를 덮어쓸 키와 값이다.
// pending 전달 큐와 Save 전 staged overlay가 같은 자료형을 사용하되 수명은 각각 관리한다.
// SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Consume_PresentationGeometryPreviewRequest에서 매개변수로 받는다.
struct KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST final
{
	// KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST의 strPatternId·Occurrence 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST&) const = default;
	string strPatternId;
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE Occurrence;
};

// 실제 월드 picking·camera focus는 MainApp이 수행하고 결과만 편집 세션으로 돌려준다.
enum class KOUKU_MAP_EFFECT_PLACEMENT_ACTION : std::uint8_t
{
	PICK,
	FOCUS
};

// picking을 시작한 선택의 ID·transform·시간·draft generation을 함께 고정한다.
// Position은 월드 m, Scale은 무차원 배율이다. 대기 중 다른 box로 바뀌면 완료 시 적용을 거부한다.
// WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_MapEffectPlacementMarker에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Get_SelectedMapEffectPlacement에서 매개변수로 받는다.
struct KOUKU_MAP_EFFECT_PLACEMENT final
{
	// KOUKU_MAP_EFFECT_PLACEMENT의 strPatternId·Position 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_MAP_EFFECT_PLACEMENT&) const = default;
	string strPatternId, strOccurrenceId, strResourceId, strEffectAssetId;
	array<double, 3u> Position{}, Scale{1.0, 1.0, 1.0};
	std::uint32_t iStartMs = 0u, iDurationMs = 0u;
	std::uint64_t iDraftGeneration = 0u;
};

// token은 이전 비동기 picking 결과가 새 요청을 완료시키지 못하게 구분하는 세션 내 번호다.
// WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_MapEffectPlacementInput에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Consume_MapEffectPlacementRequest에서 매개변수로 받는다.
struct KOUKU_MAP_EFFECT_PLACEMENT_REQUEST final
{
	KOUKU_MAP_EFFECT_PLACEMENT_ACTION eAction = KOUKU_MAP_EFFECT_PLACEMENT_ACTION::PICK;
	std::uint64_t iRequestToken = 0u;
	KOUKU_MAP_EFFECT_PLACEMENT Selection;
};

// 하나의 저작 파일에 해당하는 명령과 편집 상태다. 소유 워크벤치가 같은 타입을 두 번 연다.
class CKoukuCompositionEditor final : public ICompositionTimelineSession,
									  public ISequencerDocument,
									  public ICompositionSequencerHost
{
#ifdef LOSTARK_VALTAN_TEST_SERVICE_HARNESS
	friend struct CKoukuSaydonWorkbenchTestAccess;
#endif
	friend class CKoukuCompositionWorkbench;
	friend class CBoxDetailKoukuComposition;

public:
	// 대표 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_PublishJobs
	void Tick_Background();
	// 독립 창 진입점이다. 현재 공용 Action Workbench는 아래 Begin/Pane/End 경로를 사용한다.
	void Render();
	// 창이 닫혀도 MainApp이 호출한다. 프로세스 완료·진단 수신을 Render 호출 여부에 묶지 않는다.
	// 대표 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_PublishJobs
	bool Has_BackgroundProcess() const
	{
		return m_hPublishProcess || m_hDraftPlayProcess;
	}

	void Open();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternsAndResources
	bool_t Select_ActorProfile(string_view actorProfileId, string& outStatus);
	// host가 읽는 창 표시 상태다. 값만 조회하며 문서 로드나 preview 정지는 이 getter에서 일어나지 않는다.
	bool_t Is_Open() const noexcept
	{
		return m_bOpen;
	}
	// 호출 위치 · RaidArenaControls.cpp의 CDevTool_Manager::Render_KoukuSaydonArenaControls
	void Render_WorldPlacementTuning(string_view patternId, string_view occurrenceId);
	// ICompositionWorkbenchSession의 프레임 계약 · Begin_WorkbenchFrame
	ISequencerDocument& Get_EditCommands() noexcept override
	{
		return *this;
	}
	void Begin_WorkbenchFrame() override;
	// ICompositionWorkbenchSession의 프레임 계약 · Render_ContentPane
	void Render_ContentPane(COMPOSITION_WORKBENCH_PANE pane) override;
	bool Execute_WorkbenchAction(COMPOSITION_WORKBENCH_ACTION action, string& status) override;
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Commit_CompositionDrag (반환값을 moved에 저장)
	// Move_TimelineSelection에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Move_SelectedBoxes(const string& patternId, std::int64_t deltaMs, string& status);
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Apply_CompositionSequencerEdits
	// Delete_TimelineSelection에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Delete_SelectedBoxes(const string& patternId, string& status);
	// 공용 시퀀서가 드래그 중 매 프레임 묻는다. 확정(Commit_CompositionDrag)과 같은 계산으로 미리보기 시각을 돌려준다.
	bool Preview_CompositionDrag(
		const COMPOSITION_DRAG& drag, COMPOSITION_DRAG_PREVIEW& outPreview, string& outStatus) override;

	// ICompositionWorkbenchSession의 프레임 계약 · End_WorkbenchFrame
	void End_WorkbenchFrame() override;
	// 문서와 선택, staged geometry, 연결된 World 편집을 함께 되돌린다. pane의 행 참조가 끝난 뒤 처리한다.
	// 대표 호출 위치 · BossCompositionDocumentContractTests.cpp의 Run_KoukuFixedDamageContractTests
	bool Undo_Edit(string& status);
	// 대표 호출 위치 · BossCompositionDocumentContractTests.cpp의 Run_KoukuFixedDamageContractTests
	bool Redo_Edit(string& status);
	// ICompositionWorkbenchSession의 프레임 계약 · Consume_WorkbenchViewRequest
	COMPOSITION_WORKBENCH_VIEW_REQUEST Consume_WorkbenchViewRequest() override;
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_PublishJobs
	// 초안 재생 준비 완료, 대기 중 서버 재생 요청, 대기 중인 번들 ID 중 하나라도 있으면 서버 재생 처리가 필요하다.
	bool Has_ServerPlayRequest() const
	{
		return m_bDraftPlayReady || m_bServerPlayRequestPending || !m_strPendingBundleServerId.empty();
	}
	// 게시 완료 edge를 한 번만 돌려줘 BossTool의 제품 목록을 다시 읽게 한다. 시퀀스 세션은 제외한다.
	// 대표 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_KoukuPublish
	bool_t Consume_ProductInventoryRefreshRequest();
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest
	// m_PendingPresentationPreviewRequest의 값을 출력 참조 outRequest로 옮긴다.
	bool_t Consume_PresentationPreviewRequest(KOUKU_PRESENTATION_PREVIEW_REQUEST& outRequest);
	using WORLD_HISTORY_DOCUMENT = CKoukuCompositionWorkbench::WORLD_HISTORY_DOCUMENT;
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Sequencer
	// m_PendingWorldObjectEditRequest의 값을 출력 참조 outRequest로 옮긴다.
	bool_t Consume_WorldObjectEditRequest(KOUKU_WORLD_OBJECT_EDIT_REQUEST& outRequest);
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_Sequencer
	// 월드 오브젝트 편집 처리기가 보낸 결과 문자열을 현재 작업 상태로 이동해 도구에 표시한다.
	void Notify_WorldObjectEditResult(string status);
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_CompositionResources
	bool_t Consume_PresentationResourceRefreshRequest();
	// 공용 Resources의 drag/drop 계약이다. 가능 여부 질의는 읽기 전용, Append만 후보 문서를 commit한다.
	// 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Append_CompositionAnimationResource
	bool Can_AppendCompositionAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE& resource, bool asNewStage, string& outStatus) const override;
	// 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Insert_CompositionTransfer
	bool Append_CompositionAnimationResource(
		const COMPOSITION_ANIMATION_RESOURCE& resource, bool asNewStage, string& outStatus) override;
	// MainApp이 갱신 요청을 한 번 가져가면 flag를 비운다. 설치 목록과 읽기 결과는 상위 워크벤치가 한 번 갱신한다.
	// 호출 위치 · AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_CompositionResources
	bool Consume_ResourceRefreshRequest();
	// shell의 관문 선택은 세션 선택 상태로만 반영한다. local preview 명령은 아래 Consume 경계로 나간다.
	// 대표 호출 위치 · BossCompositionDocumentContractTests.cpp의 VerifyKoukuEditorRoundtrip
	void Select_WorkbenchBoss(COMPOSITION_WORKBENCH_BOSS boss) override;
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	bool_t Consume_PreviewTransportRequest(KOUKU_PREVIEW_TRANSPORT& outTransport, std::uint32_t& outSeekMs);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	// 외부 미리보기 실행자가 아직 소비하지 않은 로컬 재생 요청이 있는지 조회한다.
	bool_t Has_PendingLocalPreviewRequest() const noexcept
	{
		return m_PreviewPanel.patternPreviewRequestPending || m_PreviewPanel.bundlePreviewRequestPending ||
			   m_PreviewPanel.animationRequestPending || m_bPresentationPreviewRequestPending;
	}
	// 전투 중단이 필요한 새 재생 요청과 달리 이동·도형·transport 명령도 편집 route의 소비 대상이다.
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	bool_t Has_PendingPreviewCommand() const noexcept
	{
		return Has_PendingLocalPreviewRequest() || m_PendingSummonPlacementPreview.has_value() ||
			   !m_PendingPresentationGeometryPreviews.empty() ||
			   m_PreviewPanel.pendingTransport != KOUKU_PREVIEW_TRANSPORT::NONE;
	}
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	// 기존 미리보기를 초기화할 요청이 대기 중인지 확인한다.
	bool_t Has_PendingPreviewReset() const noexcept
	{
		return m_PreviewPanel.explicitPreviewReset && m_PreviewPanel.pendingTransport == KOUKU_PREVIEW_TRANSPORT::STOP;
	}
	// 실제 소비자가 돌려준 상태를 표시한다. 시작 결과를 기다리던 프레임에는 반복된 진단도 다시 노출한다.
	// 대표 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Claim
	void Set_PreviewState(const KOUKU_PREVIEW_STATE& state);
	// 이 참조 getter들은 세션의 현재 표시값을 차용한다. 다음 상태 갱신 뒤에도 이전 내용을 보존하려면 호출자가 값을 복사한다.
	// 직접 호출 · CActionWorkbenchSessions::Update_KoukuPublish(ActionWorkbenchSessions.cpp)
	const string& Get_Status() const noexcept
	{
		return m_strStatus;
	}
	// 소유 객체의 m_PreviewPanel.playback에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAuthoringPreviewSession::Claim(AuthoringPreviewSession.cpp)
	const KOUKU_PREVIEW_STATE& Get_PreviewState() const noexcept
	{
		return m_PreviewPanel.playback;
	}

	// 저작 문서 수명: Reload는 읽기 성공 후 draft를 교체하고, Save는 source 저장을 요청한다.
	// UI는 dirty Reload 전에 확인 창을 띄운다. 공개 Reload 자체가 확인 대화를 소유하지는 않는다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	bool_t Reload(string& outStatus);
	// 대표 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_MapWorkspace
	bool_t Save(string& outStatus);
	// Publish는 전체 저장 트리를 대상으로 별도 process를 준비한다. Save 성공을 runtime 게시 성공으로 취급하지 않는다.
	// 대표 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Update_KoukuPublish
	bool_t Publish_AllPatterns(string& outStatus);
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	// 게시 프로세스가 실행 중인지 확인해 같은 문서의 작업 가능 상태를 판단한다.
	bool_t Is_PublishRunning() const noexcept
	{
		return nullptr != m_hPublishProcess;
	}
	// 호출 위치 · BossCompositionDocumentContractTests.cpp의 VerifyKoukuTimelineControls
	bool_t Validate_Draft(string& outStatus) const;
	// 대표 호출 위치 · RaidArenaControls.cpp의 CKoukuArenaDebugPanel::Render_Sight
	// 현재 Has_Composition() 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Has_Composition() const noexcept
	{
		return m_DraftEditor.Has_Draft();
	}
	// 문서에 아직 합치지 않은 geometry overlay도 저장 대상이며, 외부 World 편집은 전체 dirty에만 더한다.
	// 대표 호출 위치 · CKoukuSaydonActionWorkbench::Is_Dirty
	bool_t Is_CompositionDirty() const noexcept
	{
		return m_DraftEditor.Is_Dirty() || !m_StagedPresentationGeometry.empty();
	}
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	// 조합 문서 수정이나 외부 월드 애니메이션 편집 중 하나라도 미저장 상태면 true다.
	bool_t Is_Dirty() const noexcept
	{
		return Is_CompositionDirty() || m_WorldAnimationEditsPending;
	}
	// 대표 호출 위치 · SequencerPreviewOwnership.cpp의 CDevTool_Manager::Refresh_WorldObjectResources 내부 람다
	// 월드 애니메이션 저장 완료를 받아 해당 편집 대기 플래그를 내린다. 조합 문서 자체의 변경 상태는 따로 관리한다.
	void Notify_WorldAnimationSaved() noexcept;
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_WorldLevelTool
	// 이 객체에 저장된 Get_DraftGeneration() 값을 반환한다.
	std::uint64_t Get_DraftGeneration() const noexcept
	{
		return m_DraftEditor.Generation();
	}
	// 반환 참조는 이 세션 소유다. 다음 commit/reload까지의 동기 조회에 쓰고 외부에 오래 저장하지 않는다.
	// preview getter는 재생을 위해 확장한 자식 snapshot이 있으면 그것을 우선한다.
	// 직접 호출 · CAuthoringPreviewSession::Refresh_Collider(AuthoringPreviewSession.cpp)
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Get_Composition() const noexcept
	{
		return m_DraftEditor.Read();
	}
	// 직접 호출 · CDevTool_Manager::Update_AnimationAndBundleRequests(SequencerPreviewRequests.cpp)
	// 확장한 미리보기 패턴 문서가 있으면 그 문서를, 없으면 현재 편집 초안을 읽기용으로 제공한다.
	const KOUKU_SAYDON_COMPOSITION_DOCUMENT& Get_PatternPreviewDocument() const noexcept
	{
		return m_PreviewPanel.expandedPattern ? *m_PreviewPanel.expandedPattern : m_DraftEditor.Read();
	}
	// 소유 객체의 m_DraftEditor.Read().Patterns에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const vector<KOUKU_SAYDON_COMPOSITION_PATTERN>& Get_AuthoringPatterns() const noexcept
	{
		return m_DraftEditor.Read().Patterns;
	}

	// 계층·box 선택은 stable ID로 주고받는다. 문서 vector 위치는 외부 저장/선택 계약이 아니다.
	// 직접 호출 · CAuthoringPreviewSession::Preview_RecoveryCamera(AuthoringPreviewSession.cpp)
	const string& Get_SelectedPatternId() const noexcept
	{
		return m_strSelectedPatternId;
	}
	// 직접 호출 · CDevTool_Manager::On_KoukuPatternPreviewRequested(DeveloperToolLifecycle.cpp)
	// 현재 PRESENTATION 트랙에 선택된 박스의 occurrence ID를 빌려준다.
	const string& Get_SelectedPresentationOccurrenceId() const noexcept
	{
		return m_SelectedBoxes[BOX_DETAIL_TRACK::PRESENTATION];
	}
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	bool_t Select_BingoParent(string& outStatus);
	// 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Open_BossTimeline
	bool Open_BossTimeline(const BOSS_TIMELINE_SELECTION& selection, string& status);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_BingoParentDetails
	bool_t Set_BingoFlow(const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW& flow, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Open_BossTimeline (patternId에 selection.id 전달)
	bool_t Select_PatternById(string_view patternId, string& outStatus);
	// MainApp이 picking/focus를 실행한다. 완료 시 token·generation·선택 snapshot을 검사해 다른 편집을 덮어쓰지 않는다.
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_MapEffectPlacementMarker
	// Get_MapEffectPlacementSelection에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Get_SelectedMapEffectPlacement(KOUKU_MAP_EFFECT_PLACEMENT& outPlacement) const;
	// 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationAnchor
	bool_t Request_MapEffectPlacement(KOUKU_MAP_EFFECT_PLACEMENT_ACTION action);
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_MapEffectPlacementInput
	bool_t Consume_MapEffectPlacementRequest(KOUKU_MAP_EFFECT_PLACEMENT_REQUEST& outRequest);
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_MapEffectPlacementInput
	bool_t Is_MapEffectPlacementRequestCurrent(const KOUKU_MAP_EFFECT_PLACEMENT_REQUEST& request) const;
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_MapEffectPlacementInput (반환값을 completed에 저장)
	bool_t Complete_MapEffectPlacementRequest(
		const KOUKU_MAP_EFFECT_PLACEMENT_REQUEST& request, const array<double, 3u>& position, string& outStatus);
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Update_MapEffectPlacementInput (token에 request.iRequestToken 전달)
	void Cancel_MapEffectPlacementRequest(std::uint64_t token = 0u);
	// 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	bool_t Select_WorldBoxById(string_view patternId, string_view occurrenceId, string& outStatus);
	// 대표 호출 위치 · WorldLevelAuthoring.cpp의 CDevTool_Manager::Render_WorldLevelTool
	bool_t Select_PresentationBoxById(string_view patternId, string_view occurrenceId, string& outStatus);
	// 단일 Collider를 조절 대상으로 선택하되 저장된 선택 group 연결은 유지한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Collider.cpp의 CKoukuSaydonActionWorkbench::Render_ColliderGroupDetails
	bool_t Select_ColliderGroupMemberById(string_view patternId, string_view occurrenceId, string& outStatus);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_AnimationAndBundleRequests
	bool_t Consume_AnimationPreviewRequest(KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& outRequest);
	// 끝 시각에서 Play하면 처음으로 돌아가고, 정지 상태 scrub은 끝점 자세를 그대로 샘플링한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Render_Transport
	bool_t Request_PatternPreview(
		string_view patternId,
		std::uint32_t startClockMs,
		string& outStatus,
		bool_t startPaused = false,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE* presentationOverride = nullptr);
	// 완주 요청은 주입된 승인 callback으로 넘긴다. callback이 없으면 선택 Gate의 유효한 전투 진입 Sequence 하나를 0 ms에서 요청한다.
	bool_t Request_CompleteSequencePlay(string& outStatus, string_view gateId = {});
	// 대표 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Ensure_Sequence
	// 완전 시퀀스 재생을 시작할 수 있는지 판단할 외부 승인 함수를 연결한다.
	void Set_CompleteSequenceAdmission(function<bool_t(string_view, string&)> admission);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PatternPreviewRequest
	void Notify_SequencePreviewAdmission(bool_t succeeded, const string& status);
	// 대표 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Update_SequencerPreviewDisplay
	bool_t Advance_CompleteSequencePlay(string_view completedPatternId, string* completedGate = nullptr);
	// 대표 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Claim
	void Cancel_CompleteSequencePlay();
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Render
	// m_PreviewPanel.completeSequencePatternIds에 원소가 있으면 true다.
	bool_t Is_CompleteSequencePlaying() const noexcept
	{
		return !m_PreviewPanel.completeSequencePatternIds.empty();
	}
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Render_Transport
	void Request_PreviewReset();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Render_Transport
	bool_t Request_PreviewPause();
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerTransport
	bool_t Request_PreviewResume();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Apply_CompositionSequencerEdits (clockMs에 edit.iCursorMs 전달)
	bool_t Request_PatternScrub(string_view patternId, std::uint32_t clockMs, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_BundleTimeline (clockMs에 m_TimelinePanel.cursorMs 전달)
	bool_t Request_BundleScrub(std::uint32_t clockMs);
	// Bone Collider 상세 preview는 actor Animation을 유지하고 해당 box 시작 또는 현재 pause 시각에서 재생한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Queue_PresentationPreview
	bool_t Request_ColliderBoxPreview(
		string_view patternId, const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& value, string& outStatus);
	// transform만 staged overlay로 보관한다. 활성 preview의 시계·actor·session을 재생성하지 않고 갱신한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Transform_SelectedEffects
	bool_t Request_PresentationGeometryPreview(
		string_view patternId, const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& value, string& outStatus);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest
	bool_t Consume_PresentationGeometryPreviewRequest(KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST& outRequest);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest
	bool_t Consume_SummonPlacementPreviewRequest(KOUKU_SUMMON_PLACEMENT_PREVIEW_REQUEST& outRequest);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Synchronize_EditorFields
	void Cancel_PresentationGeometryPreview(bool_t discardStagedGeometry = true);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PatternPreviewRequest
	bool_t Consume_PatternPreviewRequest(
		KOUKU_SAYDON_COMPOSITION_PATTERN& outPattern,
		std::uint32_t& outStartClockMs,
		bool_t& outStartPaused,
		string& outTargetAssetName);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_AnimationAndBundleRequests
	bool_t Consume_BundlePreviewRequest(string& bundleId, std::uint32_t& clockMs, bool_t& paused);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_ServerPlayRequests
	// m_strPendingBundleServerId의 값을 출력 참조 id로 옮긴다.
	bool_t Consume_BundleServerPlayRequest(string& bundleId, std::uint32_t& revision);
	// 선택한 Pattern/Bundle의 draft snapshot을 검증해 임시 실행 projection 준비를 시작한다.
	// 월드가 바뀌면 결과를 거부한다. 준비 중 draft 편집은 클릭 snapshot을 유지하되 자동 선택 추적을 보류한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_Toolbar
	bool_t Request_SelectedServerPlay(string& outStatus);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_ServerPlayRequests
	// m_DraftPlayRequest의 값을 출력 참조 request로 옮긴다.
	bool_t Consume_DraftServerPlayRequest(KOUKU_DRAFT_PLAY_REQUEST& request);
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Update_Preparation
	void Cancel_DraftPlayPreparation();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Open_BossTimeline (bundleId에 selection.id 전달)
	bool_t Select_BundleById(string_view bundleId, string& status);
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_ServerPlayRequests
	// m_strPendingServerPlayPatternId의 값을 출력 참조 outPatternId로 옮긴다.
	bool_t Consume_ServerPlayRequest(string& outPatternId, std::uint32_t& outSourceRevision);
	// BossTool 준비가 끝나도 이 세션의 projection process나 미소비 결과가 있으면 pending을 유지한다.
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Update_Preparation
	bool Needs_ServerPreparationSync() const
	{
		return m_bServerPlayPreparationPending != (m_hDraftPlayProcess != nullptr || m_bDraftPlayReady);
	}
	// 대표 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Update_Preparation
	// 서버 재생 준비가 진행 중인 상태를 워크벤치에 반영한다.
	void Set_ServerPlayPreparationPending(bool_t pending, string_view status = {})
	{
		m_bServerPlayPreparationPending = pending || m_hDraftPlayProcess != nullptr || m_bDraftPlayReady;
		if (!status.empty())
		{
			m_strStatus = status;
		}
	}
	// MainApp에 취소 의사를 한 번 전달하는 통로다. false로 돌리는 것은 요청 소비이며 Server의 취소 완료 판정이 아니다.
	// 호출 위치 · KoukuCompletePlayPanel.cpp의 CKoukuCompletePlayPanel::Update_Preparation
	bool_t Consume_ServerPlayCancelRequest();

	// Create Pattern의 목적지 선택은 Parent/Bundle 관계를 검증한 뒤 세션 상태를 바꾼다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternsAndResources (folderId에 folder.strFolderId 전달)
	bool_t Set_PatternCreationDestination(string_view folderId, string_view bundleId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternsAndResources
	bool_t Create_Pattern(string_view displayName, string_view category, string& outPatternId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	bool_t Create_ParentTimeline(string_view folderId, string& outStatus);
	// Parent folder 또는 timeline Pattern ID를 받는다. timeline 신규 생성과 자식 box 추가를 한 후보로 commit한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternResources
	bool_t Append_PatternBox(
		string_view ownerId, string_view childId, std::uint32_t startMs, std::uint32_t durationMs, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Update_Timeline_BoxWindow
	bool_t Set_PatternBoxWindow(
		string_view ownerId,
		string_view occurrenceId,
		std::uint32_t startMs,
		std::uint32_t durationMs,
		bool_t repeat,
		string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternReferenceControls
	bool_t Repeat_ParentCycle(
		string_view ownerId, std::uint32_t loopWindowMs, string& outCyclePatternId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternDeleteConfirmation
	bool_t Delete_Pattern(string_view patternId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_PatternProperties
	bool_t Rename_Pattern(string_view patternId, string_view displayName, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_PatternProperties
	bool_t Set_PatternFolder(string_view patternId, string_view folderId, string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_PatternProperties
	bool_t Set_PatternCategory(string_view patternId, string_view category, string& outStatus);
	// 대표 호출 위치 · BossCompositionDocumentContractTests.cpp의 VerifyKoukuLogicControls
	bool_t Set_PatternAuthoringStatus(string_view patternId, string_view authoringStatus, string& outStatus);

	// Stage/Animation 편집: Stage 시간은 보스 진행, occurrence의 source 구간과 재생 창은 clip 소비를 결정한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Set_PatternDuration
	bool_t Add_Stage(
		string_view patternId, string_view stageKind, std::uint32_t durationMs, string& outStageId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationResources
	bool_t Append_AnimationAsStage(
		string_view patternId,
		const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& source,
		string& outStageId,
		string& outOccurrenceId,
		string& outStatus);
	// 추출 Action의 원본 stage마다 Stage를 만들고 그 slot들을 연속 배치한다. 참조 원본은 변경하지 않는다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationResources (profileId에 selectedDocument->strProfileId 전달)
	bool_t Append_ActionAsStages(
		string_view patternId, string_view profileId, std::uint32_t sourceActionId, string& outStatus);
	// 기존 Stage의 마지막 box 뒤에 slot들을 추가하고 이를 담을 만큼 Stage 시간을 늘린다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationResources (profileId에 selectedDocument->strProfileId 전달)
	bool_t Append_ActionToStage(
		string_view patternId,
		string_view stageId,
		string_view profileId,
		std::uint32_t sourceActionId,
		string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_StageProperties
	// Delete_TimelineSelection에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Delete_Stage(string_view patternId, string_view stageId, string& outStatus);
	// 모든 선택 ID를 먼저 확인한 뒤 Stage와 여러 lane의 선택을 한 문서 commit으로 삭제한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Delete_SelectedBoxes (stageIds에 m_TimelinePanel.selectedStageIds 전달)
	bool_t Delete_TimelineSelection(
		string_view patternId, const vector<string>& stageIds, const vector<string>& occurrenceIds, string& outStatus);
	// Copy는 선택과 소유 참조를 값 snapshot으로 고정한다. Paste는 목적지의 기존 시계를 밀지 않고 끝에 붙인다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Append_LogicSetup
	bool_t Copy_TimelineSelection(
		string_view patternId, const vector<string>& stageIds, const vector<string>& occurrenceIds, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Insert_CompositionTransfer
	// Paste_TimelineClipboardAt에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Paste_TimelineClipboard(string_view patternId, string& outStatus);
	// Resources에서 원본 Logic box를 골라 판정·결과·영역을 함께 재사용한다.
	// 기존 clipboard와 원본은 유지하고 목적지 draft만 하나의 Undo 단위로 교체한다.
	// 호출 위치 · BossCompositionDocumentContractTests.cpp의 VerifyKoukuMechanicReuseOnNewPatterns (sourcePatternId에 item.pattern 전달)
	bool_t Append_LogicSetup(
		string_view targetPatternId,
		string_view sourcePatternId,
		string_view sourceOccurrenceId,
		std::uint32_t startMs,
		string& outStatus);
	// 호출 위치 · BossCompositionDocumentContractTests.cpp의 VerifyKoukuColliderSelectionGroups
	// m_TimelineClipboard.has_value에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Has_TimelineClipboard() const noexcept
	{
		return m_TimelineClipboard.has_value();
	}
	// Stage 전체와 개별 lane 선택을 함께 복제해도 같은 자식 box는 한 번만 복사한다.
	// 상대 시각과 소유 참조를 새 ID로 재연결하며 atOriginalTime에 따라 원래 위치 또는 뒤에 배치한다.
	// 대표 호출 위치 · BossCompositionDocumentContractTests.cpp의 VerifyKoukuTimelineControls
	bool_t Duplicate_TimelineSelection(
		string_view patternId,
		const vector<string>& stageIds,
		const vector<string>& occurrenceIds,
		string& outStatus,
		bool_t atOriginalTime = false);
	// group은 함께 선택할 저작 metadata다. Collider geometry의 소유자는 각 occurrence로 유지한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Collider.cpp의 CKoukuSaydonActionWorkbench::Render_ColliderGroupDetails (occurrenceIds에 m_TimelinePanel.selectedOccurrenceIds 전달)
	// Set_PresentationSelectionGroup에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Set_ColliderSelectionGroup(
		string_view patternId, const vector<string>& occurrenceIds, bool_t grouped, string& outStatus);
	// 각 Effect anchor를 유지하고 공통 기준으로 중심 이동·회전을 계산한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_EffectGroupDetails (patternId에 pattern.strPatternId 전달)
	// Set_PresentationSelectionGroup에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Set_EffectSelectionGroup(
		string_view patternId, const vector<string>& occurrenceIds, bool_t grouped, string& outStatus);
	// Sound의 각 원본 구간을 보존하면서 timeline 이동만 묶는다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_SoundGroupDetails (patternId에 pattern.strPatternId 전달)
	// Set_PresentationSelectionGroup에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Set_SoundSelectionGroup(
		string_view patternId, const vector<string>& occurrenceIds, bool_t grouped, string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_EffectGroupDetails
	bool_t Transform_SelectedEffects(
		const array<double, 3u>& translation, const array<double, 4u>& rotationDelta, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Collider.cpp의 CKoukuSaydonActionWorkbench::Render_ColliderGroupDetails
	bool_t Transform_SelectedColliders(const array<double, 3u>& translation, double yawDeltaDegrees, string& outStatus);
	// 전체 lane 수명을 바꾸며 기존 Stage 시계는 유지한다. 모든 기존 행의 끝보다 짧은 입력은 거부한다.
	// Stage도 명시 수명도 없는 최초 빈 Pattern은 ACTIVE Stage 생성으로 진입한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_TimelineControls
	bool_t Set_PatternDuration(string_view patternId, std::uint32_t durationMs, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_StageProperties
	bool_t Move_Stage(string_view patternId, string_view stageId, int32_t direction, string& outStatus);
	// Earlier/Later가 선택 Stage와 Animation 소유 관계를 함께 재정렬한다.
	// 선택의 내부 순서·ID는 유지하고 Pattern 경계를 넘는 이동은 전체 거부한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Apply_CompositionSequencerEdits (direction에 edit.iDirection 전달)
	bool_t Move_SelectedStage(string_view patternId, int32_t direction, string& outStatus);
	// 첫 Animation의 offset과 뒤따르는 Stage 시각을 조정한다. 다른 lane의 절대 시각은 유지한다.
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_PatternProperties
	bool_t Set_PatternStartOffset(string_view patternId, std::uint32_t startOffsetMs, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Commit_CompositionDrag (stageId에 change.strStageId 전달)
	bool_t Set_StageDuration(string_view patternId, string_view stageId, std::uint32_t durationMs, string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_StageProperties
	bool_t Set_StageKind(string_view patternId, string_view stageId, string_view stageKind, string& outStatus);

	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_StageProperties
	bool_t Set_StageRetargetOnEnter(
		string_view patternId, string_view stageId, bool_t retargetOnEnter, string& outStatus);

	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_StageProperties
	bool_t Bind_Animation(
		string_view patternId,
		string_view targetStageId,
		const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& source,
		std::uint32_t startOffsetMs,
		string& outOccurrenceId,
		string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationProperties
	bool_t Move_Animation(
		string_view patternId, string_view occurrenceId, std::uint32_t startOffsetMs, string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationProperties
	bool_t Trim_Animation(
		string_view patternId,
		string_view occurrenceId,
		std::uint32_t sourceStartMs,
		std::uint32_t playMs,
		string& outStatus,
		std::uint32_t sourceEndMs = 0u);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationProperties
	bool_t Loop_AnimationToStageEnd(string_view patternId, string_view occurrenceId, string& outStatus);
	// 배속·종료 정책은 occurrence 소유다. EXACT로 원본 clip 구간을 넘는 재생은 거부한다.
	// drag/trim으로 늘어난 창은 Normalize_EndPolicyForWindow가 HOLD_LAST_POSE로 바꿀 수 있다.
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationProperties
	bool_t Set_AnimationPlayback(
		string_view patternId, string_view occurrenceId, f32_t playRate, string_view endPolicy, string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationProperties
	bool_t Set_AnimationBlend(
		string_view patternId, string_view occurrenceId, std::uint32_t blendInMs, string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationProperties
	bool_t Duplicate_Animation(
		string_view patternId, string_view occurrenceId, string& outOccurrenceId, string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationProperties
	bool_t Delete_Animation(string_view patternId, string_view occurrenceId, string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationProperties
	bool_t Move_AnimationToStage(
		string_view patternId,
		string_view occurrenceId,
		string_view targetStageId,
		std::uint32_t startOffsetMs,
		string& outStatus);

	// Logic 정의는 Resources가 공유하고 box는 Pattern 기준 실행 창과 결과 연결을 소유한다.
	// 현재 typed 판단/결과 값과 Server 소비 경로가 있으며, 편집 검증과 게시 가능 여부 검증은 구분한다.
	// 정의 변경은 그 정의를 쓰는 box의 호환되지 않는 hold/outcome/collider 연결도 후보 안에서 정리한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicResources
	bool_t Create_Logic(string_view displayName, string_view logicType, string& outLogicId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicResources
	bool_t Delete_Logic(string_view logicId, string& outStatus);
	// Resources의 현재 입력을 받으면 달라진 값만 새 정의로 고정해 공유 원본을 보존한다.
	// values는 호출 동안만 차용하며, 생략하면 저장된 정의를 그대로 배치한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicResources
	bool_t Append_LogicBox(
		string_view patternId,
		string_view logicId,
		std::uint32_t startMs,
		std::uint32_t durationMs,
		string& outOccurrenceId,
		string& outStatus,
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION* values = nullptr);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicBoxDetails
	bool_t Set_LogicBoxWindow(
		string_view patternId,
		string_view occurrenceId,
		std::uint32_t startMs,
		std::uint32_t durationMs,
		string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicBoxDetails
	// Delete_TimelineSelection에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Delete_LogicBox(string_view patternId, string_view occurrenceId, string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicOutcomeSlots
	bool_t Set_LogicBoxHold(
		string_view patternId, string_view occurrenceId, string_view holdOccurrenceId, string& outStatus);
	// DURATION box의 결과 slot 하나를 순서 있는 최대 네 RESULT ID로 교체한다. 빈 목록은 해제다.
	// 연결은 box 소유라서 같은 판단 정의도 Pattern마다 서로 다른 후속 결과로 이어질 수 있다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicOutcomeSlots
	bool_t Set_LogicBoxOutcomes(
		string_view patternId,
		string_view occurrenceId,
		KOUKU_SAYDON_OUTCOME_SLOT slot,
		const vector<string>& resultLogicIds,
		string& outStatus);
	// 정의 ID·표시 이름·Logic 종류를 유지하면서 typed 판단/결과 값만 교체한다.
	// 대표 호출 위치 · CBoxDetailKoukuComposition::Render_LogicConnection
	bool_t Set_LogicDefinitionValues(
		string_view logicId, const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& values, string& outStatus);

	// 선택한 정의를 찾아 아래 transaction에 넘긴다. 정의가 없으면 기존 Collider 연결을 보존한다.
	// 대표 호출 위치 · BossCompositionDocumentContractTests.cpp의 VerifyKoukuPreviewTransportContracts (logicId에 contact.strLogicId 전달)
	bool_t Connect_ColliderLogic(
		const string& patternId,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence,
		const string& logicId,
		string& outStatus);
	// 정의 값, 정확한 Logic 실행 창, Collider 연결을 같은 후보 문서에서 검증하고 함께 commit한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Collider.cpp의 CKoukuSaydonActionWorkbench::Connect_ColliderLogic
	bool_t Set_ColliderLogicValues(
		string_view patternId,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence,
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& values,
		string& outStatus);
	// 앞뒤 trim 시 timeline 창과 source 구간을 함께 조정한다. 인수 row만 바꾸며 문서 commit은 호출자가 한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 KoukuWorkbenchPresentation::Edit_PresentationBoxTime (sourceDurationMs에 definition.iDurationMs 전달)
	static void Trim_PresentationWindow(
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& row,
		std::int64_t deltaMs,
		bool_t trimStart,
		std::uint32_t timelineDurationMs,
		std::uint32_t sourceDurationMs,
		bool_t effect);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Commit_CompositionDrag (value에 change.Presentation 전달)
	bool_t Set_PresentationBox(
		string_view patternId, const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& value, string& outStatus);
	// 표시 flag 하나만 반영하므로 아직 Apply하지 않은 다른 Box Detail 입력을 덮어쓰지 않는다.
	// 대표 호출 위치 · CBoxDetailKoukuComposition::Render_Motion
	bool_t Set_PresentationBoxDebugRender(
		string_view patternId, string_view occurrenceId, bool_t visible, string& outStatus);

	// ENTER_AREA와 피해 RESULT를 함께 연결하고 다른 결과 slot은 유지한다. 과거 문서 전체를 직접 덮어쓰지 않는다.
	// 대표 호출 위치 · CKoukuSaydonActionWorkbench::Set_ColliderTriggerDamage
	bool_t Set_ColliderTriggerDamage(
		const string& patternId,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence,
		const KOUKU_COLLIDER_DAMAGE_SETTINGS& settings,
		string& outStatus);
	// 대표 호출 위치 · BossCompositionDocumentContractTests.cpp의 Run_KoukuFixedDamageContractTests
	bool_t Set_ColliderTriggerDamage(
		const string& patternId,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence,
		std::uint32_t percent,
		string& outStatus);

	// Summon 정의는 소환 방식·공유 정책, box는 Pattern 안의 시작/수명과 개별 배치를 소유한다.
	// 현재 명시 Pattern 소환과 네 방향 clone 정책을 저작하므로 단순 이름 catalog로 한정하지 않는다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonResources
	bool_t Create_Summon(string_view displayName, string& outSummonId, string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonResources
	bool_t Delete_Summon(string_view summonId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonResources (startMs에 m_TimelinePanel.cursorMs 전달)
	bool_t Append_SummonBox(
		string_view patternId,
		string_view summonId,
		std::uint32_t startMs,
		std::uint32_t durationMs,
		string& outOccurrenceId,
		string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonBoxDetails (startMs에 box->iStartMs 전달)
	bool_t Set_SummonBoxWindow(
		string_view patternId,
		string_view occurrenceId,
		std::uint32_t startMs,
		std::uint32_t durationMs,
		string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonBoxDetails
	bool_t Delete_SummonBox(string_view patternId, string_view occurrenceId, string& outStatus);

	// 보스 패턴만 배치 기준을 관문·대상 보스에서 구한다. 공통 전방 배치는 워크벤치가 제공한다.
	using WORLD_APPEND_PLACEMENT_RESOLVER =
		function<bool_t(const KOUKU_SAYDON_COMPOSITION_PATTERN&, KOUKU_SAYDON_WORLD_PLACEMENT&, string&)>;
	// 대표 호출 위치 · ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Ensure_KoukuPattern
	// 월드에 새 항목을 추가할 때 기준 배치를 찾는 조회 함수를 등록한다.
	void Set_WorldAppendPlacementResolver(WORLD_APPEND_PLACEMENT_RESOLVER resolver);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Append_WorldObject (instanceId에 source->strInstanceId 전달)
	bool_t Append_WorldResource(string_view instanceId, string& outStatus, bool_t asObject = false);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Append_WorldResource (objectResourceId에 source->strAppendGroupObjectId 전달)
	bool_t Append_WorldObject(string_view objectResourceId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_WorldBoxDetails
	bool_t Set_WorldBoxPlacement(
		string_view patternId,
		string_view occurrenceId,
		const KOUKU_SAYDON_WORLD_PLACEMENT& placement,
		string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_WorldBoxDetails
	bool_t Place_WorldBoxNearCharacter(string_view patternId, string_view occurrenceId, string& outStatus);
	// 대표 호출 위치 · BossCompositionDocumentContractTests.cpp의 VerifyKoukuPresentationDocument
	bool_t Create_World(string_view displayName, string_view sequenceInstanceId, string& outWorldId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_WorldCompanionSelector
	bool_t Set_WorldCompanionEffect(string_view worldId, string_view resourceId, string& outStatus);
	bool_t Delete_World(string_view worldId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_WorldResources
	bool_t Append_WorldBox(
		string_view patternId,
		string_view worldId,
		std::uint32_t startMs,
		std::uint32_t durationMs,
		string& outOccurrenceId,
		string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_WorldBoxDetails
	bool_t Set_WorldBoxWindow(
		string_view patternId,
		string_view occurrenceId,
		std::uint32_t startMs,
		std::uint32_t durationMs,
		f32_t playbackSpeed,
		string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_WorldBoxDetails
	bool_t Delete_WorldBox(string_view patternId, string_view occurrenceId, string& outStatus);

	// Scene Profile 정의는 기존 rendering profile ID를 참조하고 box는 적용 창·blend(ms)를 소유한다.
	// 여기서 팀장 조율값 자체를 바꾸지 않으며 실제 profile 전환은 preview/runtime 소비자가 수행한다.
	// 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_SceneProfileResources
	bool_t Create_SceneProfile(
		string_view displayName, string_view renderingProfileId, string& outSceneProfileId, string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_SceneProfileResources
	bool_t Delete_SceneProfile(string_view sceneProfileId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_BundleCommonDetails (startMs에 m_TimelinePanel.cursorMs 전달)
	bool_t Append_SceneProfileBox(
		string_view patternId,
		string_view sceneProfileId,
		std::uint32_t startMs,
		std::uint32_t durationMs,
		string& outOccurrenceId,
		string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_SceneProfileBoxDetails (startMs에 box->iStartMs 전달)
	bool_t Set_SceneProfileBoxWindow(
		string_view patternId,
		string_view occurrenceId,
		std::uint32_t startMs,
		std::uint32_t durationMs,
		std::uint32_t blendMs,
		string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_SceneProfileBoxDetails
	bool_t Delete_SceneProfileBox(string_view patternId, string_view occurrenceId, string& outStatus);

	// 공용 shell의 clipboard 명령과 resource drop을 이 세션의 검증/commit 경계로 받는다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_TimelineControls
	bool Execute_CompositionEdit(COMPOSITION_EDIT_COMMAND command, string& status) override;
	// 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Execute_CompositionEdit 내부 람다
	bool Insert_CompositionTransfer(const COMPOSITION_TRANSFER& transfer, string& status) override;

private:
	// 현재 프레임의 문서·선택·승인 값을 각 pane의 기존 편집 동작에 전달한다.
	// 상세 편집기는 선택을 트랙별로 유지한다. UI가 stable ID를 읽고 같은 프레임에서만 사용한다.
	enum class BOX_DETAIL_TRACK : std::uint8_t
	{
		ANIMATION,
		PATTERN,
		LOGIC,
		SUMMON,
		WORLD,
		SCENE_PROFILE,
		PRESENTATION,
		COUNT
	};
	// 각 상세 창이 기억하는 occurrence ID다. 선택·삭제는 해당 종류만 바꿀 수 있고 Undo는 일곱 종류를 함께 복원한다.
	// 타임라인 복수 선택은 m_TimelinePanel이 소유하며 JSON에는 어느 쪽도 저장하지 않는다.
	struct BOX_SELECTION final
	{
		// 트랙 종류를 배열 인덱스로 바꿔 해당 트랙에서 선택한 발생 ID에 접근한다.
		string& operator[](BOX_DETAIL_TRACK track) noexcept
		{
			return occurrenceIds[static_cast<size_t>(track)];
		}
		// 읽기 전용 조회에서도 트랙별 배열에 저장된 선택 발생 ID를 반환한다.
		const string& operator[](BOX_DETAIL_TRACK track) const noexcept
		{
			return occurrenceIds[static_cast<size_t>(track)];
		}
		array<string, static_cast<size_t>(BOX_DETAIL_TRACK::COUNT)> occurrenceIds;
	};
	// 대표 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render (track에 BOX_DETAIL_TRACK::PATTERN 전달)
	SEQUENCER_BOX_VIEW<BOX_DETAIL_TRACK> Read_SelectedBox(BOX_DETAIL_TRACK track) const noexcept;
	// ICompositionTimelineSession의 패널 · Render_DocumentToolbar
	void Render_DocumentToolbar() override;
	// ICompositionTimelineSession의 패널 · Render_PatternInventory
	void Render_PatternInventory(bool bossPattern) override;
	// ICompositionTimelineSession의 패널 · Render_CompositionResources
	void Render_CompositionResources() override;
	// ICompositionTimelineSession의 패널 · Render_DocumentTimeline
	void Render_DocumentTimeline() override;
	// ICompositionTimelineSession의 패널 · Render_SelectedBoxDetail
	void Render_SelectedBoxDetail(BOX_DETAIL_HOST host) override;
	// ICompositionTimelineSession의 패널 · Render_PreviewTransport
	void Render_PreviewTransport() override;

	// 표시 이름과 삭제 확인: stable ID는 유지하고 참조 영향·확인 시점 generation을 검사한다.
	enum class RENAME_TARGET : std::uint8_t
	{
		PATTERN,
		FOLDER,
		BUNDLE,
		LOGIC,
		SUMMON,
		WORLD,
		SCENE_PROFILE,
		PRESENTATION
	};
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationResources (target에 RENAME_TARGET::PRESENTATION 전달)
	bool_t Rename_Item(RENAME_TARGET target, string_view id, string_view displayName, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicResources (target에 RENAME_TARGET::LOGIC 전달)
	bool_t Render_RenameControl(RENAME_TARGET target, string_view id, string_view displayName);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Delete_Pattern (반환값을 references에 저장)
	vector<string> Collect_PatternDeleteReferences(string_view patternId, bool onlyBlocking = false) const;
	// 대표 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	void Request_PatternDelete(string_view patternId);
	// 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternTree 내부 람다
	void Render_PatternDeleteContext(string_view patternId);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Render_PatternDeleteConfirmation();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationAnchor
	void Render_PresentationWorldAnchor(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence);
	// 대표 호출 위치 · CBoxDetailKoukuComposition::Render_Collider
	void Render_PresentationAnchor(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence,
		bool_t effect);

	// resource tree의 leaf는 이 세션이 보관한 참조 snapshot 안의 조회 index다.
	// 일반 Action은 document/action index, sequence leaf는 bSequence에 따라 sequence 목록 index로 해석한다.
	// KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Rebuild_ResourceTree에서 지역 선언에 쓰는 형식이다.
	struct RESOURCE_ACTION_LEAF final
	{
		size_t iDocument = 0u;
		size_t iAction = 0u;
		bool_t bSequence = false;
	};

	// 편집 명령의 공통 반영점이다. 부모 시간 동기화·문서 검증을 통과한 후보만 draft와 교체한다.
	// 실패는 기존 draft를 유지한다. 성공은 history·dirty·generation·선택/입력 동기화를 함께 갱신한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Add_Stage
	bool_t Reload_Document(bool discardDraft, string& status);
	bool_t Commit_Candidate(KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate, string_view successStatus, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Append_CinematicGroup (source에 key.Animation 전달)
	bool_t Is_AppendAdmitted(const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& source, string& outStatus) const;
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Validate_SourceStart
	bool_t Resolve_NativeClipMs(
		const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence, std::uint32_t& outNativeMs) const;
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Trim_Animation
	bool_t Validate_SourceStart(
		const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence, string& outStatus) const;
	// Ctrl+D/Ctrl+V가 공유하는 복제 처리다. 선택의 소유 참조까지 모으고 새 ID를 할당한 뒤
	// region/group/hold/outcome을 재연결하며 필요한 Logic 정의를 복사한다. mode가 배치·이동 범위를 정한다.
	enum class TIMELINE_CLONE_MODE : std::uint8_t
	{
		DUPLICATE_AFTER,
		DUPLICATE_SAME_TIME,
		PASTE_APPEND
	};
	// KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Paste_TimelineClipboardAt에서 지역 선언에 쓰는 형식이다.
	struct TIMELINE_CLONE_RESULT final
	{
		vector<string> NewStageIds, NewBoxIds;
		std::uint32_t iDetachedBoundaryBlends = 0u;
		// 빈 Pattern에 붙일 때 임시 수명 뒤가 아니라 0 ms부터 놓았다는 결과를 진단에 사용한다.
		bool_t bPlacedFromZero = false;
	};
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Paste_TimelineClipboardAt (source에 clipboard.Pattern 전달)
	bool_t Clone_TimelineSelectionInto(
		KOUKU_SAYDON_COMPOSITION_DOCUMENT& candidate,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& source,
		KOUKU_SAYDON_COMPOSITION_PATTERN& target,
		const vector<string>& stageIds,
		const vector<string>& occurrenceIds,
		TIMELINE_CLONE_MODE mode,
		TIMELINE_CLONE_RESULT& outResult,
		string& outStatus,
		optional<std::uint32_t> pasteAtMs = nullopt);
	// Ctrl+V는 끝에, Logic setup은 cursor에 놓는다. 검증·정의 복원·commit은 같은 경로다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Paste_TimelineClipboard (startMs에 std::nullopt 전달)
	bool_t Paste_TimelineClipboardAt(string_view patternId, string& outStatus, optional<std::uint32_t> startMs);
	// 복제한 새 행들을 선택하고 이전 단일 종류 선택을 비운다. Ctrl+D와 Ctrl+V가 같은 후처리를 쓴다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Paste_TimelineClipboardAt
	void Select_ClonedTimelineRows(const string& targetId, TIMELINE_CLONE_RESULT result);
	// 요청 준비는 값 snapshot만 만든다. MainApp의 Consume가 실제 재생을 실행한 뒤 preview state로 결과를 돌려준다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Render_Transport
	void Queue_AnimationPreview(const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Bind_Animation
	bool_t Normalize_EndPolicyForWindow(
		KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE& occurrence, string& outNote) const;
	// 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationResources
	void Queue_ModelResourcePreview(const COMPOSITION_ANIMATION_RESOURCE& resource);
	// 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationResources
	void Queue_SequencePreview(const COMPOSITION_ANIMATION_SEQUENCE_RESOURCE& sequence);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Queue_SequencePreview (targetAssetName에 sequence.strTargetAssetName 전달)
	void Queue_ResourcePatternPreview(KOUKU_SAYDON_COMPOSITION_PATTERN pattern, const string& targetAssetName);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Request_BundleScrub
	bool_t Has_StaleLocalPreviewSnapshot() const;
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Request_BundleScrub (paused에 m_PreviewPanel.playback.bPaused 전달)
	bool_t Refresh_LocalPreviewSnapshot(std::uint32_t clockMs, bool_t paused, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Request_BundleScrub
	void Stop_StaleLocalPreview(string_view status);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Request_BundlePreview
	bool_t Queue_BundleDocumentPreview(string_view bundleId, std::uint32_t clockMs, bool_t paused);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Queue_SequenceEffectPreview (startClockMs에 row.iStartMs 전달)
	bool_t Queue_PatternDocumentPreview(
		KOUKU_SAYDON_COMPOSITION_DOCUMENT previewDraft,
		string_view patternId,
		std::uint32_t startClockMs,
		string& outStatus,
		bool_t startPaused);
	// 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Queue_PresentationPreview
	void Queue_SequenceEffectPreview(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& source);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Request_MapEffectPlacement
	// candidate의 값을 출력 참조 outPlacement로 옮긴다.
	bool_t Get_MapEffectPlacementSelection(
		KOUKU_MAP_EFFECT_PLACEMENT& outPlacement, bool_t allowWorldPositionPick) const;
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Queue_SequenceEffectPreview
	void Configure_SequenceEffectOccurrence(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource,
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence) const;
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Append_PresentationSource
	bool_t Stage_PresentationSource(
		KOUKU_SAYDON_COMPOSITION_DOCUMENT& candidate,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& source,
		string& resourceId,
		string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationResources 내부 람다
	void Queue_SlotPreview(
		const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
		const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE& action,
		const KOUKU_SAYDON_ANIMATION_ACTION_STAGE_REFERENCE& stage,
		const KOUKU_SAYDON_ANIMATION_ACTION_SLOT_REFERENCE& slot);
	// 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationResources
	// selectedStage의 strStageId 값을 입력으로 사용한다.
	void Queue_ActionPreview(
		const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE_DOCUMENT& reference,
		const KOUKU_SAYDON_ANIMATION_ACTION_REFERENCE& action,
		const KOUKU_SAYDON_ANIMATION_ACTION_STAGE_REFERENCE* selectedStage);
	// 화면용 파생 view와 선택/입력 buffer를 재구성한다. 이 cache 자체를 저작 정의로 저장하지 않는다.
	// 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Render_AnimationResources
	void Rebuild_ResourceTree();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Create_Pattern
	void Normalize_Selection();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Add_Stage
	void Synchronize_EditorFields();
	// 공용 shell이 위임하는 pane 내용이다. 표시 중 얻은 문서 포인터를 commit 뒤 다시 사용하지 않는다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Render_Toolbar();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Render_PatternsAndResources();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternsAndResources
	bool_t Render_AppendPatternButton();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternResources
	void Render_PatternTree(bool_t resourcePicker);
	// 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternTree
	void Rebuild_PatternTreeView();
	// 배치의 strResourceId로 m_DraftEditor.Read().PresentationResources에서 공유 정의를 찾는다. 없으면 nullptr를 반환한다.
	// 반환 포인터는 문서가 교체되기 전까지만 유효하다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Rebuild_PatternChildRows (resourceId에 row.strResourceId 전달)
	const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE* Find_DraftPresentationResource(const string& resourceId);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_ResourceTree
	void Render_PatternResources();
	// 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternResources (반환값을 canAppend에 저장)
	bool_t Resolve_PatternResourceAppend(
		string& ownerId, std::uint32_t& startMs, std::uint32_t& durationMs, string& status) const;
	// 대표 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render (kind에 KOUKU_PATTERN_SELECTION::BUNDLE 전달)
	void Select_Hierarchy(KOUKU_PATTERN_SELECTION kind, string_view id);
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	void Render_HierarchyDetails();
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	bool_t Render_PatternReferenceControls(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	void Render_BundleTimeline();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Render_Transport
	void Render_BundleTransport();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Render_BundleTransport
	// Queue_BundleDocumentPreview에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Request_BundlePreview(std::uint32_t clockMs, bool_t paused = false);
	// 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternsAndResources
	bool_t Create_Hierarchy(bool_t bundle);
	// 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_HierarchyDetails
	bool_t Link_BundlePattern(string_view patternId);
	// 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_HierarchyDetails
	void Render_BundleCommonDetails();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_ResourcesWindow
	void Render_ResourceTree();
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_ResourceTree
	void Render_AnimationResources();
	// 펼침은 occurrence별 세션 표시 상태다. 문서·선택·재생 상태를 바꾸지 않는다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Rebuild_PatternChildRows (parentId에 parent.strPatternId 전달)
	bool_t Is_PatternChildRowsExpanded(string_view parentId, string_view occurrenceId) const;
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_PatternChildRowToggles (parentId에 pattern.strPatternId 전달)
	bool_t Set_PatternChildRowsExpanded(string_view parentId, string_view occurrenceId, bool_t expanded);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	void Rebuild_PatternChildRows(const KOUKU_SAYDON_COMPOSITION_PATTERN& parent);
	bool_t Render_CinematicResources();
	// 호출 위치 · KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Render_CinematicResources
	bool_t Append_CinematicGroup(const KOUKU_CINEMATIC_ANIMATION_GROUP& group);
	// 자원 종류별 UI는 미적용 입력을 유지하고 해당 typed 편집 명령으로만 문서에 반영한다.
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_ResourceTree
	void Render_LogicResources();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicBoxDetails
	void Render_LogicDefinitionValues(
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic,
		string_view colliderPatternId = {},
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE* collider = nullptr,
		bool_t inlineDetail = false);
	// Logic 값 편집의 종류별 panel이다. 전달받은 미적용 draft만 바꾸며,
	// 검증·Apply와 문서 commit은 Render_LogicDefinitionValues의 공통 완료 경로가 소유한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicTriggerValues
	void Render_LogicPursuitValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicJudgementValues
	void Render_LogicRouletteRegionValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicShowtimeValues
	// pattern의 PresentationOccurrences 값을 입력으로 사용한다.
	void Render_LogicShowtimeVolleyValues(
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft, const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicJudgementValues
	void Render_LogicShowtimeValues(
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft, const string_view colliderPatternId);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicJudgementValues
	void Render_LogicCrossDirectionValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicJudgementValues
	void Render_LogicTrackTargetValues(
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft, const string_view colliderPatternId);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicOutcomeValues
	void Render_LogicKnockbackValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicOutcomeValues
	void Render_LogicFearValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicOutcomeValues
	void Render_LogicWorldMotionValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicOutcomeValues
	void Render_LogicContactMotionValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicTriggerValues
	void Render_LogicObjectContactValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicTriggerValues
	void Render_LogicAlbionCircleValues(KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicTriggerValues
	void Render_LogicMazeEntryValues(
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic, KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicTriggerValues
	void Render_LogicAirborneValues(
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft, const string_view colliderPatternId);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicDefinitionValues
	void Render_LogicJudgementValues(
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic,
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft,
		const string_view colliderPatternId);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicDefinitionValues
	void Render_LogicOutcomeValues(
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic, KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicDefinitionValues
	void Render_LogicTriggerValues(
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic,
		KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& draft,
		const string_view colliderPatternId,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE* collider);
	// 호출 위치 · KoukuSaydonActionWorkbench_Logic.cpp의 CKoukuSaydonActionWorkbench::Render_LogicTrackTargetValues
	// pattern의 PresentationOccurrences 값을 입력으로 사용한다.
	void Render_BombEffectSelection(
		const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern, const char* label, string& selected, bool sector);
	// 대표 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	void Render_LogicBoxDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// 대표 호출 위치 · CBoxDetailKoukuComposition::Render_LogicConnection
	bool_t Render_LogicOutcomeSlots(const string& patternId, const string& occurrenceId);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonResources
	// parent의 strActorProfileId·strGateId·strPatternId 값을 입력으로 사용한다.
	bool_t Render_SummonPolicy(
		const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION& summon, const KOUKU_SAYDON_COMPOSITION_PATTERN* parent);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_ResourceTree
	void Render_SummonResources();
	// 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonBoxDetails
	void Render_SummonSpawnRows(
		vector<KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN>& spawns,
		const vector<const KOUKU_SAYDON_COMPOSITION_PATTERN*>& choices,
		bool& changed);
	// 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonBoxDetails
	void Render_SummonFormation(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const string& occurrenceId,
		vector<KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN>& spawns,
		const vector<const KOUKU_SAYDON_COMPOSITION_PATTERN*>& choices,
		bool& changed);
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	void Render_SummonBoxDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// Presentation 자원/배치·카메라·그룹 UI다. 모델·오디오·카메라의 실행 소유권은 외부 소비자에 남는다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationResources
	std::uint32_t Resolve_SoundDurationMs(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_ResourceTree (kind에 KOUKU_SAYDON_PRESENTATION_KIND::EFFECT 전달)
	void Render_PresentationResources(KOUKU_SAYDON_PRESENTATION_KIND kind);
	// 선택 shot의 공유 소비자 목록은 draft/Area 참조 설정이 바뀔 때만 다시 만든다.
	const vector<string>& Get_CameraConsumers(string_view shotId, bool patternOnly, string_view sequenceInstanceId);
	void Render_CameraAuthoring(string_view shotId, string_view patternId = {}, string_view occurrenceId = {});
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Render_CameraWindow();
	// 호출 위치 · KoukuSaydonActionWorkbench_Camera.cpp의 CKoukuSaydonActionWorkbench::Render_CameraWindow (patternId에 contextPattern->strPatternId 전달)
	bool_t Make_DedicatedCameraShot(string_view patternId, string_view occurrenceId, string& outStatus);
	// 여러 박스를 하나의 선택 그룹으로 묶거나 해제한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_TimelineControls
	bool_t Set_TimelineSelectionGroup(bool_t grouped, string& outStatus);
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	bool_t Render_TimelineSelectionDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// 선택된 배치들의 간격을 유지하도록 같은 시간 차이(ms)를 적용하고, 후보 전체를 검증한다.
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Move_SelectedBoxes (stageIds에 m_TimelinePanel.groupDragStageIds 전달)
	bool_t Move_TimelineSelection(
		string_view patternId,
		const vector<string>& stageIds,
		const vector<string>& occurrenceIds,
		std::int64_t deltaMs,
		std::uint64_t generation,
		string& outStatus);
	// 호출 위치 · BossCompositionDocumentContractTests.cpp의 CKoukuSaydonWorkbenchTestAccess::Move
	bool_t Move_PresentationTimelineSelection(
		string_view patternId,
		const vector<string>& occurrenceIds,
		std::int64_t deltaMs,
		std::uint64_t generation,
		string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Transform_SelectedEffects (occurrenceIds에 m_TimelinePanel.selectedOccurrenceIds 전달)
	bool_t Collect_EffectPlacements(
		string_view patternId,
		const vector<string>& occurrenceIds,
		vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE>& outBoxes,
		string& outStatus) const;
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Collider.cpp의 CKoukuSaydonActionWorkbench::Transform_SelectedColliders (occurrenceIds에 m_TimelinePanel.selectedOccurrenceIds 전달)
	// 출력 outBoxes의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	bool_t Collect_ColliderPlacements(
		string_view patternId,
		const vector<string>& occurrenceIds,
		vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE>& outBoxes,
		string& outStatus) const;
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Set_SoundSelectionGroup (kind에 KOUKU_SAYDON_PRESENTATION_KIND::SOUND 전달)
	bool_t Set_PresentationSelectionGroup(
		string_view patternId,
		const vector<string>& occurrenceIds,
		KOUKU_SAYDON_PRESENTATION_KIND kind,
		bool_t grouped,
		string& outStatus);
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	bool_t Render_SoundGroupDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	bool_t Render_EffectGroupDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	bool_t Render_ColliderGroupDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// Render_Motion에서 요청한 개별 Shape 복제와 공유 치수 변경을 각각 한 번에 적용한다.
	bool Change_ColliderShape(const string& patternId, const string& occurrenceId, const string& shape, string& status);
	bool Set_SharedColliderBounds(
		const string& resourceId, double halfAngleDegrees, double innerRadiusM, string& status);
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	void Render_PresentationBoxDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationResources
	bool_t Create_PresentationResource(
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& source, string_view displayName, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Camera.cpp의 CKoukuSaydonActionWorkbench::Render_CameraWindow
	bool_t Append_PresentationSource(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& source, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationResources (resourceId에 resource.strResourceId 전달)
	// Append_PresentationCandidate에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Append_PresentationBox(string_view resourceId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Append_PresentationBox
	bool_t Append_PresentationCandidate(
		KOUKU_SAYDON_COMPOSITION_DOCUMENT candidate, string_view resourceId, string& outStatus);
	// 대표 호출 위치 · CBoxDetailKoukuComposition::Render_Collider
	bool_t Delete_PresentationBox(string_view patternId, string_view occurrenceId, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Append_WorldResource
	void Queue_WorldBoxPreview(string_view patternId, string_view occurrenceId);
	// 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_WorldBoxDetails
	void Queue_WorldObjectEdit(
		string_view patternId, string_view occurrenceId, string_view motionId = {}, bool focusAnimationClips = false);
	// 호출 위치 · KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonBoxDetails
	void Queue_SummonBoxPreview(string_view patternId, string_view occurrenceId, bool rebuild);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Camera.cpp의 CKoukuSaydonActionWorkbench::Render_CameraWindow
	// occurrence의 Anchor·Effect·Sound 값을 입력으로 사용한다.
	void Queue_PresentationPreview(
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE* occurrence = nullptr);
	// World/Scene Profile pane는 외부 inventory와 내부 occurrence를 연결한다.
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_ResourceTree
	void Render_WorldResources();
	// 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Render_WorldBoxDetails
	bool_t Render_WorldCompanionSelector(const KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION& world);
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	void Render_WorldBoxDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_ResourceTree
	void Render_SceneProfileResources();
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	void Render_SceneProfileBoxDetails(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Render_ResourcesWindow();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	// pattern의 strLoadError 값을 입력으로 사용한다.
	bool_t Can_ReorderTimelineSelection(const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern) const;
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	bool_t Render_TimelineControls(
		const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern,
		const string& patternId,
		bool_t patternReady,
		std::uint32_t durationMs,
		bool_t patternPreview,
		bool_t serverPlayback);
	// 공용 시퀀서 연결이다. 박스 하나의 드래그 결과(미리보기·확정 공용)와 월드 액터 clip 편집 값이다.
	struct COMPOSITION_BOX_CHANGE;
	// KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Build_CompositionTimeline에서 지역 선언에 쓰는 형식이다.
	struct COMPOSITION_WORLD_CLIP final
	{
		string strBoxId;
		string strOccurrenceId;
		// Pattern 기준 화면 시작·길이(ms)다.
		std::uint32_t iStartMs = 0u;
		std::uint32_t iDurationMs = 0u;
		KOUKU_WORLD_ANIMATION_EDIT Edit;
		// localSpeed=instance×box, nativeSpeed=원본 합성 배속×box, trackRate는 local 시간과 source trim을 잇는 무차원 배속이다.
		double fLocalSpeed = 1.;
		double fNativeSpeed = 1.;
		double fTrackRate = 1.;
		bool bEditable = false;
	};
	// 문서·World·자식 펼침·카메라 꼬리·선택이 바뀐 경우에만 시간축 사본을 다시 만든다.
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	void Ensure_CompositionTimeline(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, std::uint32_t durationMs);
	// Pattern의 Stage·각 트랙 occurrence·월드 액터 clip·자식 Pattern 행을 공통 시간축 모델로 옮긴다.
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Ensure_CompositionTimeline
	void Build_CompositionTimeline(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, std::uint32_t durationMs);
	// Parent Pattern의 자식 행 펼침 체크 목록이다. 펼친 자식은 Pattern 행 아래 읽기 전용 박스로 그린다.
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	void Render_PatternChildRowToggles(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern);
	// 박스 하나의 이동·자르기·Stage 길이 결과를 기존 문서 규칙으로 계산한다. 미리보기와 확정이 같이 쓴다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Commit_CompositionDrag
	bool_t Resolve_CompositionBoxChange(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const COMPOSITION_DRAG& drag,
		COMPOSITION_BOX_CHANGE& outChange,
		string& outStatus);
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Apply_CompositionSequencerEdits
	bool_t Commit_CompositionDrag(const string& patternId, const COMPOSITION_DRAG& drag, string& outStatus);
	// 이번 프레임의 시퀀서 요청을 순서대로 적용한다. 문서를 바꾼 요청 뒤에는 남은 요청을 버린다.
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	void Apply_CompositionSequencerEdits(const string& patternId, const vector<COMPOSITION_SEQUENCER_EDIT>& edits);
	// 선택 요청을 기존 선택 함수로 반영한다. 다른 Pattern으로 이동했으면 true다.
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Apply_CompositionSequencerEdits
	bool_t Apply_CompositionSelection(const string& patternId, const COMPOSITION_SEQUENCER_EDIT& edit);
	// 한 프레임에서 여러 종류의 box가 입력을 받을 수 있다. 기존 우선순위대로 첫 명령만
	// 안정적인 occurrence ID로 적용한 뒤, 이번 프레임에서 차용한 원본 행을 다시 읽지 않는다.
	enum class TIMED_BOX_KIND : std::uint8_t
	{
		PATTERN,
		LOGIC,
		SUMMON,
		WORLD,
		SCENE_PROFILE,
		COUNT
	};
	// 패턴 타임라인에서 편집할 박스의 발생 ID와 시작·지속 시간(밀리초), 반복 여부를 종류별 편집 상태로 보관한다.
	struct TIMED_BOX_EDIT final
	{
		string occurrenceId;
		std::uint32_t startMs = 0, durationMs = 0;
		bool repeat = false;
	};
	using TIMED_BOX_EDITS = array<TIMED_BOX_EDIT, static_cast<size_t>(TIMED_BOX_KIND::COUNT)>;
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Commit_CompositionDrag
	bool Update_Timeline_BoxWindow(const string& patternId, const TIMED_BOX_EDITS& edits, string& status);

	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Render_Timeline();
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Apply_CompositionSelection (additive에 edit.bAdditive 전달)
	bool Update_TimelineBoxSelection(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const string& stageId,
		const string& occurrenceId,
		bool additive,
		KoukuWorkbenchDetail::TIMELINE_SELECTION_MOVE& groupMove);
	// 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_BingoParentTimeline
	static bool Render_BingoParentCard(
		const char* id, const string& label, bool selected, std::uint32_t color, float height);
	// 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	void Render_BingoParentTimeline();
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	void Render_BingoParentDetails();
	void Select_BingoParentBox(int kind, const string& entryId = {});
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Create_Pattern
	void Clear_TimelineSelection();
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Process_TimelineClipboardShortcuts();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Apply_CompositionSelection (toggle에 edit.bAdditive 전달)
	void Select_TimelineBox(const string& stageId, const string& occurrenceId, bool_t toggle);
	// 로컬 preview와 Server 재생의 표시/요청을 구분한다. Server snapshot을 따라가는 선택은 입력 중 중단할 수 있다.
	// 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render_PreviewTransport
	void Render_Transport();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Render_Transport
	void Render_ServerPlayButton(const char_t* label);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Synchronize_ServerPatternPlayback();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Request_CompleteSequencePlay
	bool_t Queue_CompleteSequenceItem(vector<string> patternIds, size_t index, string& outStatus);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	void Render_CompleteSequenceTransport();
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Create_Pattern
	void Stop_Preview();
	// 상세 frame은 Pattern → 선택 lane → Stage → Animation 순서다. 편집 commit이 발생하면 즉시 끝낸다.
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	// pattern의 BossMotion·ResetBossYawDegrees·Stages 값을 입력으로 사용한다.
	bool Render_PatternProperties(const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern, const string& patternId);
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render (반환값을 stage에 저장)
	const KOUKU_SAYDON_COMPOSITION_STAGE* Render_StageProperties(
		const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern, const string& patternId);
	// 호출 위치 · BoxDetailKoukuComposition.cpp의 CBoxDetailKoukuComposition::Render
	// pattern의 Stages 값을 입력으로 사용한다.
	void Render_AnimationProperties(
		const KOUKU_SAYDON_COMPOSITION_PATTERN* pattern,
		const KOUKU_SAYDON_COMPOSITION_STAGE* stage,
		const string& patternId);
	// Box Detail이 Parent·Bundle 선택과 빈 타임라인의 제거를 위임한다.
	bool Render_ParentNavigation(const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern, const string& patternId);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Render_ReloadConfirmation();
	// 외부 process의 관찰 handle·진단 파일을 소비한다. Render가 아닌 MainApp background tick에서도 호출한다.
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Poll_PublishProcess();
	// 호출 위치 · KoukuSaydonActionWorkbench_Preview.cpp의 CKoukuSaydonActionWorkbench::Request_SelectedServerPlay
	bool_t Start_DraftPlayPreparation(
		KOUKU_DRAFT_PLAY_REQUEST request, const KOUKU_SAYDON_COMPOSITION_DOCUMENT& snapshot, string& status);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Poll_DraftPlayProcess();

private:
	void Invalidate_PresentationResourceViews(const string& status);
	void Invalidate_AnimationResourceView(bool clipsReplaced);
	// 상위 워크벤치는 문서보다 오래 살아 공통 서비스와 설치 리소스를 제공한다.
	CKoukuCompositionWorkbench& m_Workbench;
	const bool m_bSequenceWorkspace;
	CKoukuDraftEditor m_DraftEditor;

	string m_strSelectedSequenceResourceId;
	string m_strSelectedResourceTargetAsset;

	char m_ResourceSearch[128]{};

	bool m_bResourcesOpen = true;
	bool m_bResourceRefreshRequested = true;

	// 표시용 트리와 leaf index는 inventory/검색 변경 시 다시 만든다. 원본 resource ID를 대신하지 않는다.
	COMPOSITION_RESOURCE_TREE_NODE m_ResourceTree;
	COMPOSITION_RESOURCE_TREE_NODE m_PhysicalResourceTree;

	vector<RESOURCE_ACTION_LEAF> m_ResourceLeaves;
	string m_strResourceTreeQuery;
	bool_t m_bResourceTreeDirty = true;
	string m_strSelectedResourceProfileId;
	std::uint32_t m_iSelectedResourceActionId = 0u;
	// 펼친 Action/Stage는 stable source ID로 기억해 검색·catalog 재구성 뒤에도 유지한다.
	string m_strExpandedResourceActionId;
	string m_strExpandedResourceStageId;
	// Resources 탭과 새 Logic 입력 buffer는 UI 상태다. Apply 전까지 저장 문서의 정의와 구분한다.
	int32_t m_iNewLogicType = 0;
	int32_t m_iNewLogicBoxDurationMs = 1000;
	char_t m_NewLogicName[256]{};
	// Bingo 부모 UI는 Flow 저작값을 편집한다. 실행 중 자식 Pattern의 시계는 Server 소유다.
	int m_iBingoParentBox = 0; // 0 공통 board, 1 special, 2 normal entry 선택이다.
	string m_strBingoParentEntryId;
	int m_iBingoEntryWaitMs = 0;
	bool m_bBingoParentReturn = false;
	string m_strSelectedLogicId;
	// 원본 선택은 stable ID로 기억한다. 다른 Logic으로 바꾸면 해당 정의의 첫 사용처로 갱신한다.
	string m_strLogicSetupPatternId, m_strLogicSetupOccurrenceId;
	// 일반 Logic 배치가 기본이다. 기존 Collider·Result 복사는 사용자가 선택한 경우에만 한다.
	bool_t m_bReuseLogicSetup = false;

	int32_t m_iLogicBoxStartMs = 0;
	int32_t m_iLogicBoxDurationMs = 1000;
	// 새 Summon box는 기본적으로 Pattern의 남은 수명을 사용한다. 개별 미적용 정책은 정의 ID별로 격리한다.
	char_t m_NewSummonName[256]{};
	string m_strSelectedSummonId;
	// pair의 첫 값은 입력을 시작한 정의, 둘째는 편집값이다. 외부 commit으로 정의가 바뀌면 둘 다 다시 읽는다.
	// source와 summon 정의가 달라질 때만 입력을 다시 맞춘다. 매 frame 문서값을 덮어쓰면 Apply 전 편집을 계속 잃기 때문이다.
	map<string, pair<KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION, KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION>>
		m_SummonPolicyDrafts;

	int32_t m_iNewSummonBoxDurationMs = 1000;
	bool_t m_bNewSummonBoxToPatternEnd = true;
	int32_t m_iSummonBoxStartMs = 0;
	int32_t m_iSummonBoxDurationMs = 1000;
	string m_strSummonFormationOwnerId, m_strSummonFormationPatternId;
	float m_SummonFormationCenter[3]{};
	float m_fSummonFormationHalfWidth = 5.f, m_fSummonFormationSpacing = 2.f;
	float m_fSummonFormationYaw = 0.f;
	// 분류 node의 rows는 아래 view가 소유한 vector의 index다. tree와 rows를 같은 무효화 단위로 다룬다.
	// KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationResources 내부 람다의 매개변수 형식으로 쓰인다.
	struct EFFECT_RESOURCE_CATEGORY_NODE final
	{
		map<string, EFFECT_RESOURCE_CATEGORY_NODE> children;
		vector<size_t> rows;
		bool selected = false, kouku = false;
	};
	// 세션별 자원 표시 projection이다. 외부 refresh는 inventory를 바꾸고 draft 편집은 Created 목록을 무효화한다.
	// rows가 값을 소유하고 sourceIndices는 조회용이다. generation·검색 조건이 달라지면 함께 다시 만든다.
	// 검색할 때마다 원본 문서를 바꾸지 않고 표시용 행을 만든다. 원본·검색·generation 중 하나가 달라지면 이 파생 결과를 다시 만든다.
	// KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationResources 내부 람다의 매개변수 형식으로 쓰인다.
	struct EFFECT_RESOURCE_VIEW_CACHE final
	{
		bool valid = false, treeValid = false;
		int version = -1;
		std::uint64_t draftGeneration = 0u;
		string owner, search;
		vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE> rows;
		unordered_map<string, size_t> sourceIndices;
		EFFECT_RESOURCE_CATEGORY_NODE categories;
		EFFECT_TOOL_KOUKU_EFFECT_TREE koukuTree;
		vector<size_t> koukuRows;
	};
	// Sound도 source inventory와 draft에서 만든 목록을 분리해 저장하고 같은 ID→index 조회 규칙을 쓴다.
	struct SOUND_RESOURCE_VIEW_CACHE final
	{
		bool valid = false;
		std::uint64_t draftGeneration = 0u;
		string search;
		vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE> rows;
		unordered_map<string, size_t> sourceIndices;
	};
	// 호출 위치 · KoukuSaydonActionWorkbench_Presentation.cpp의 CKoukuSaydonActionWorkbench::Render_PresentationResources
	void Render_RecoveryCameraActions(const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& source);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Append_WorldBox (instanceId에 world->strSequenceInstanceId 전달)
	bool_t Stage_NewWorldPlacement(
		string_view instanceId,
		optional<KOUKU_SAYDON_WORLD_PLACEMENT>& outPlacement,
		string& outStatus,
		const KOUKU_SAYDON_COMPOSITION_PATTERN* appendPattern = nullptr) const;
	SOUND_RESOURCE_VIEW_CACHE m_SoundSourceView, m_CreatedSoundView;
	// 원본 WAV 길이(ms) cache다. occurrence의 재생 창·trim 구간을 저장하는 곳이 아니다.
	unordered_map<string, std::uint32_t> m_SoundNativeDurations;
	char_t m_SoundResourceSearch[256]{};
	EFFECT_RESOURCE_VIEW_CACHE m_EffectSourceView, m_CreatedEffectView;
	// Effect/Sound 밖의 source와 Created 목록도 세션에 보관한다. version은 종류,
	// owner는 Light 분류를 구분하며 Refresh 또는 draft generation 변경 때 다시 만든다.
	EFFECT_RESOURCE_VIEW_CACHE m_OtherSourceView, m_OtherCreatedView;
	// Camera rows는 Area shot의 ID/name/duration과 ALT V inventory refresh를 반영한다.
	// 분류 index는 같은 rows를 차용하므로 행 교체와 함께 다시 만든다.
	EFFECT_RESOURCE_VIEW_CACHE m_CameraSourceView;
	vector<size_t> m_CameraBossSourceRows;
	map<string, vector<size_t>> m_CameraRecoverySourceRows;
	// 효과 자산 ID로 편집 소유자를 찾는 색인이다. 자산을 처음 발견했을 때 try_emplace로 소유자를 기록하고,
	// 화면 분류의 순회 순서와 독립해 조회한다.
	unordered_map<string, string> m_EffectResourceOwners;

	string m_strPresentationResourceStatus;
	string m_strSelectedPresentationResourceId;
	string m_strSelectedPresentationSourceId;

	KOUKU_TIMELINE_PANEL_STATE m_TimelinePanel;
	CBoxDetailKoukuComposition m_BoxDetailKouku;
	string m_strColliderGroupSelection;
	float m_fColliderGroupYaw = 0.f;
	KOUKU_CAMERA_PANEL_STATE m_CameraPanel;
	KOUKU_PREVIEW_PANEL_STATE m_PreviewPanel;

	int32_t m_iLightResourceCategory = 0;
	int32_t m_iEffectResourceVersion = 0;
	// Sequence Effect의 Play/Append가 같은 선택 모델과 시작 시계를 소비한다.
	int32_t m_iSequenceEffectStart = 0;
	string m_strEffectResourceOwner = "KoukuSaydon";
	bool_t m_bLocatePresentationSource = false;
	string m_strExpandedV1EffectId;
	string m_strV1ElementResourceStatus;
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE> m_V1ElementResources;
	char_t m_PresentationResourceSearch[128]{};
	// Rename 입력은 Apply 전까지 UI buffer다. 표시 이름을 바꿔도 stable ID와 참조는 바꾸지 않는다.
	string m_strRenameItemId;
	char_t m_RenameDisplayName[256]{};
	// 삭제 확인을 시작한 ID와 generation이다. 그동안 문서가 바뀌면 오래된 확인을 그대로 적용하지 않는다.
	string m_strDeletePatternId;
	std::uint64_t m_iDeletePatternGeneration = 0u;
	bool_t m_bPatternDeleteConfirmationRequested = false;

	char_t m_NewPresentationName[256]{};
	string m_strEffectSelectionTransformKey;
	array<float, 3u> m_EffectSelectionRotationDegrees{};
	// picking 대기 동안 선택과 미적용 Box Detail을 함께 고정한다. 완료 결과는 token과 snapshot 일치를 확인한다.
	KOUKU_MAP_EFFECT_PLACEMENT_REQUEST m_MapEffectPlacementRequest;
	KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE m_MapEffectPlacementEditSnapshot;
	std::uint64_t m_iNextMapEffectPlacementToken = 0u;
	bool_t m_bMapEffectPlacementRequestPending = false;

	// pending은 MainApp에 아직 전달하지 않은 요청, staged는 draft에 아직 합치지 않은 geometry다.
	// 요청을 소비했다고 staged 편집을 버리지 않는다. Save·취소·history가 각각 반영/폐기 시점을 결정한다.
	optional<KOUKU_SUMMON_PLACEMENT_PREVIEW_REQUEST> m_PendingSummonPlacementPreview;
	vector<KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST> m_PendingPresentationGeometryPreviews;
	vector<KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST> m_StagedPresentationGeometry;
	string m_strPresentationGeometryPreviewPatternId;
	string m_strPresentationGeometryPreviewOccurrenceId;
	KOUKU_WORLD_OBJECT_EDIT_REQUEST m_PendingWorldObjectEditRequest;
	// 문서별 이력에는 외부 월드의 불변 snapshot을 기록한다.
	WORLD_HISTORY_DOCUMENT m_HistoryWorldDocument;
	bool m_WorldAnimationEditsPending = false;
	string m_SelectedWorldAnimationId;
	KOUKU_PRESENTATION_PREVIEW_REQUEST m_PendingPresentationPreviewRequest;
	bool_t m_bPresentationPreviewRequestPending = false;
	bool_t m_bPresentationResourceRefreshRequested = true;
	bool_t m_bProductInventoryRefreshRequested = false;
	// World 문서에서 받은 값 목록과 선택 box 입력이다. 실제 arena 객체 포인터를 목록에 보관하지 않는다.
	vector<EFFECT_RECOVERY_CAMERA_RESOURCE> m_RecoveryCameraResources;
	bool m_RecoveryCameraResourcesLoaded = false;
	array<char_t, 128u> m_PresentationBoneSearch{};
	WORLD_APPEND_PLACEMENT_RESOLVER m_WorldAppendPlacementResolver;
	char_t m_NewWorldName[256]{};
	string m_strNewWorldObjectId;
	char m_WorldObjectFilter[128]{};
	string m_strSelectedWorldId;

	int32_t m_iWorldBoxStartMs = 0;
	int32_t m_iWorldBoxDurationMs = 1000;
	f32_t m_fWorldBoxPlaybackSpeed = 1.f;
	// rendering profile ID 목록과 선택 box의 시간/보간 입력이다. profile 품질 값의 소유권은 없다.

	char_t m_NewSceneProfileName[256]{};
	string m_strNewSceneProfileRenderingId;
	string m_strSelectedSceneProfileId;

	bool_t m_bNewSceneProfileBoxToPatternEnd = true;
	int32_t m_iNewSceneProfileBoxDurationMs = 1000;
	int32_t m_iSceneProfileBoxStartMs = 0;
	int32_t m_iSceneProfileBoxDurationMs = 1000;
	int32_t m_iSceneProfileBoxBlendMs = 500;
	// Apply Values 전의 typed Logic 입력이다. 문서 draft와 분리해 미완성 숫자 입력을 유지한다.
	KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION m_LogicValueDraft;
	string m_strLogicValueDraftId;
	// 정의 stable ID별로 inline Outcome의 미적용 입력을 격리한다.
	// 여러 Outcome을 동시에 펼쳐도 입력이 섞이지 않도록 정의 ID별 사본을 둔다. Apply/복원 경로가 해당 사본을 비우거나 갱신한다.
	map<string, KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION> m_InlineLogicValueDrafts;
	// shell에서 선택한 보스 관문의 표시값이다. 실행 중 Server state와 독립된 UI 선택이다.
	string m_strBossVariantLabel;

	string m_strParentReturnPatternId;
	// Resources에서 고른 추가 대상은 현재 편집 Pattern·cursor·preview 선택을 바꾸지 않는다.
	string m_strAppendPatternId;
	optional<COMPOSITION_TRACK> m_RequestedResourceTrack;
	COMPOSITION_WORKBENCH_VIEW_REQUEST m_WorkbenchViewRequest;
	int32_t m_iPatternBoxStartMs = 0, m_iPatternBoxDurationMs = 1000;
	int32_t m_iParentLoopWindowMs = 30000;
	bool_t m_bPatternBoxRepeat = false;
	// Copy 당시 source와 참조 정의를 값으로 보관한다. 원본 삭제/수정 뒤 Paste의 복원·충돌 판단에 필요하다.
	// KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Copy_TimelineSelection에서 지역 선언에 쓰는 형식이다.
	struct TIMELINE_CLIPBOARD final
	{
		string strCompositionId, strAreaId, strActorProfileId, strGateId, strTargetBossPlacementId;
		// Copy 시점의 ID 발급 counter다. Paste가 목적지 counter를 올려 복원된 정의와 신규 ID가 겹치지 않게 한다.
		std::uint32_t iNextPresentationResourceOrdinal = 1u, iNextWorldOrdinal = 1u, iNextLogicOrdinal = 1u,
					  iNextSummonOrdinal = 1u, iNextSceneProfileOrdinal = 1u;
		std::uint32_t iDetachedBoundaryBlends = 0u;
		// 미적용 배치까지 합친 source Pattern 복사본이다. 각 행의 Pattern 기준 시각을 유지한다.
		KOUKU_SAYDON_COMPOSITION_PATTERN Pattern;
		// Stage 자식 등 소유 관계까지 포함한 선택이다. Stage ID와 모든 lane의 occurrence ID를 구분한다.
		vector<string> SelectedStageIds, SelectedOccurrenceIds;
		// 선택이 참조하는 정의다. 목적지에서 사라진 정의는 복원하고 같은 ID의 달라진 정의는 충돌로 거부한다.
		vector<KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION> Logics;
		vector<KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION> Worlds;
		vector<KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION> Summons;
		vector<KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION> SceneProfiles;
		vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE> Resources;
		// 상태 표시용 수량이다. 순서는 Stage/Animation/Pattern/Logic/Summon/World/SceneProfile/Effect/Collider/기타 Presentation이다.
		array<size_t, 10u> Counts{};
	};
	// 공용 clipboard가 타입을 식별하는 payload다. 이 세션의 native snapshot을 다른 Composition 세션에 전달한다.
	// KoukuSaydonActionWorkbench_Clipboard.cpp의 CKoukuSaydonActionWorkbench::Insert_CompositionTransfer에서 참조하는 자료형이다.
	struct COMPOSITION_NATIVE_TRANSFER final : COMPOSITION_EFFECT_TRANSFER
	{
		// 쿠크 워크벤치의 타임라인 전송 자료를 kouku.timeline.v1 타입으로 식별한다.
		// 가상 호출 경로 · COMPOSITION_EFFECT_TRANSFER::Type(CompositionEditing.h), COMPOSITION_TRANSFER_SNAPSHOT::Type(CompositionEditing.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
		string_view Type() const noexcept override
		{
			return "kouku.timeline.v1";
		}
		TIMELINE_CLIPBOARD clipboard;
	};
	optional<TIMELINE_CLIPBOARD> m_TimelineClipboard;
	bool m_CompositionResourcesFocused = false;
	// Undo에는 문서 사본과 미적용 배치, 외부 World 사본, 선택 ID와 커서를 함께 담아 한 시점으로 복원한다.
	struct EDIT_HISTORY_STATE
	{
		shared_ptr<const KOUKU_SAYDON_COMPOSITION_DOCUMENT> document;
		vector<KOUKU_PRESENTATION_GEOMETRY_PREVIEW_REQUEST> geometry;
		WORLD_HISTORY_DOCUMENT worldDocument;
		KOUKU_PATTERN_SELECTION patternSelection = KOUKU_PATTERN_SELECTION::GATE;
		BOX_SELECTION boxes;
		string gate, folder, bundle, pattern, stage, logic, summon;
		string world, scene, presentation, timelinePattern, cursorPattern;
		vector<string> stages, occurrences;
		std::uint32_t cursor = 0u;
		int bingoParentBox = 0, bingoEntryWaitMs = 0;
		string bingoParentEntryId;
		bool bingoParentReturn = false;
	};
	EDIT_HISTORY_STATE Capture_EditHistory(bool prepareWorld = false);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Commit_CompositionDrag
	void Begin_EditHistory(bool prepareWorld = false);
	bool Restore_EditHistory(const EDIT_HISTORY_STATE& state, const EDIT_HISTORY_STATE& expected, string& status);
	// 호출 위치 · BossCompositionDocumentContractTests.cpp의 CKoukuSaydonWorkbenchTestAccess::FinishHistory
	void Finish_EditHistory(bool force = false);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline
	void Render_EditHistoryButtons(const char* id);
	// 대표 호출 위치 · KoukuSaydonActionWorkbench.cpp의 CKoukuSaydonActionWorkbench::Render
	void Process_EditHistoryRequest();
	// 최근 편집 16건을 보관하며, 같은 문서 세대의 이력은 불변 사본을 공유한다.
	CEditorUndoHistory<EDIT_HISTORY_STATE> m_EditHistory{16u};
	shared_ptr<const KOUKU_SAYDON_COMPOSITION_DOCUMENT> m_HistoryDocument;
	std::uint64_t m_HistoryDocumentGeneration = UINT64_MAX;
	int m_PendingHistoryDirection = 0;
	bool m_HistoryRestoring = false;
	bool m_HistoryWindowFocused = false;
	// tree view는 표시 이름과 stable ID를 소유한다. 교체된 draft의 행 포인터를 cache하지 않는다.
	// KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Rebuild_PatternTreeView 내부 람다에서 지역 선언에 쓰는 형식이다.
	struct PATTERN_TREE_LEAF
	{
		string patternId, label;
		bool exists = false, matchesGate = false;
	};
	// KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_PatternTree 내부 람다의 매개변수 형식으로 쓰인다.
	struct PATTERN_TREE_LEAVES
	{
		vector<PATTERN_TREE_LEAF> rows;
		bool hasMultilineLabel = false;
	};
	// KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Rebuild_PatternTreeView에서 지역 선언에 쓰는 형식이다.
	struct PATTERN_TREE_BUNDLE
	{
		string id, label;
		PATTERN_TREE_LEAVES leaves;
	};
	// KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Rebuild_PatternTreeView에서 지역 선언에 쓰는 형식이다.
	struct PATTERN_TREE_FOLDER
	{
		string id, label, timelinePatternId;
		vector<PATTERN_TREE_BUNDLE> bundles;
		PATTERN_TREE_LEAVES leaves;
	};
	// KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Rebuild_PatternTreeView에서 지역 선언에 쓰는 형식이다.
	struct PATTERN_TREE_GATE
	{
		string id, label;
		vector<PATTERN_TREE_FOLDER> folders;
		PATTERN_TREE_LEAVES leaves;
	};
	vector<PATTERN_TREE_GATE> m_PatternTreeView;
	std::uint64_t m_iPatternTreeViewGeneration = UINT64_MAX;
	// 편집본의 리소스 ID를 현재 정의 목록의 인덱스에 연결한다. 문서 세대가 달라지면 Find_DraftPresentationResource가 다시 만든다.
	unordered_map<string, size_t> m_DraftPresentationResourceIndices;
	std::uint64_t m_iDraftPresentationIndexGeneration = UINT64_MAX;
	// 계층 선택·생성 목적지와 Bundle 복귀/drag 상태다. stable ID로 다시 찾아 vector 교체를 견딘다.
	KOUKU_PATTERN_SELECTION m_ePatternSelection = KOUKU_PATTERN_SELECTION::GATE;
	string m_strSelectedGateId = "GATE1";
	string m_strModelViewProfile;
	string m_strSelectedFolderId;
	string m_strSelectedBundleId;
	string m_strCreateFolderId;
	string m_strCreateBundleId;
	string m_strCreateActorProfileId = "MN_RPCT_05";
	string m_strBundleReturnId;
	string m_strBundleDragMemberId;
	char m_NewFolderName[256]{};
	char m_NewBundleName[256]{};
	char m_HierarchyName[256]{};
	// Bundle 로컬 preview와 Server 재생 요청은 별개다. 각 Consume가 해당 pending 상태만 비운다.
	string m_strPendingBundleServerId;
	std::uint32_t m_iPendingBundleServerRevision = 0;
	string m_strSelectedPatternId;
	string m_strSelectedActorProfileId = "MN_RPCT_05";
	string m_strSelectedStageId;
	BOX_SELECTION m_SelectedBoxes;
	// 자원 선택과 실제 요청 snapshot을 분리해 클릭 이후 선택 변경이 대기 중 실행값을 바꾸지 않게 한다.
	KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE m_SelectedResource;
	string m_strStatus;
	// 외부 Publish/임시 draft projection process의 관찰 상태다. handle은 이 객체가 닫지만
	// 소멸 시 process를 강제 종료하지 않는다. world generation은 결과 채택, draft generation은 선택 추적에 쓴다.
	std::filesystem::path m_PublishDiagnosticPath;
	void* m_hPublishProcess = nullptr;
	void* m_hDraftPlayProcess = nullptr;
	std::filesystem::path m_DraftPlayDirectory;
	KOUKU_DRAFT_PLAY_REQUEST m_DraftPlayRequest;
	bool_t m_bDraftPlayReady = false, m_bDraftPlayCancelled = false;
	std::uint64_t m_iServerFollowDraftGeneration = 0u;
	std::uint64_t m_iPublishStartedAtMilliseconds = 0u;
	string m_strPendingServerPlayPatternId;
	std::uint32_t m_iPendingServerPlaySourceRevision = 0u;
	// 서버 실행 root/live ID와 요청 번호로 선택을 따라간다. 사용자 편집 중에는 자동 추적을 보류한다.
	string m_strServerFollowRootPatternId;
	string m_strServerFollowLivePatternId;
	std::uint32_t m_iServerFollowPreviousRequest = 0u;
	bool_t m_bServerSelectionFollowSuspended = false;

	// 열린 occurrence의 표시용 행만 보관한다. source ID는 원본 상세 열기에 쓰고,
	// ownerOccurrenceId는 같은 Pattern을 여러 번 배치했을 때 각 헤더의 독립 펼침을 구분한다.
	// KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Apply_CompositionSelection에서 지역 선언에 쓰는 형식이다.
	struct PATTERN_CHILD_ROW
	{
		string runtimeId, patternId, stageId, occurrenceId, label, ownerOccurrenceId;
		std::uint32_t startMs = 0u, durationMs = 0u, color = 0u;
		// Pattern 영역 시작을 기준으로 한 행 번호다. 같은 Animation 행의 이름표는 한 번만 그린다.
		size_t displayRow = 0u;
		bool_t bFirstInRow = false;
	};
	// 패턴 하위 묶음의 발생 ID, 첫 표시 행과 행 수를 보관한다. 펼침 상태에 따라 워크벤치가 보여 줄 행 범위를 정한다.
	struct PATTERN_CHILD_GROUP
	{
		string occurrenceId, label;
		// 헤더 다음에 열린 자식 행이 이어진다. 접힌 occurrence도 헤더 한 행은 유지한다.
		size_t displayRow = 0u, rowCount = 1u;
		bool_t bExpanded = false;
	};
	vector<PATTERN_CHILD_ROW> m_PatternChildRows;
	vector<PATTERN_CHILD_GROUP> m_PatternChildGroups;
	// 부모 패턴 ID로 먼저 찾고 그 부모에서 펼친 자식 발생 ID만 담는다. 같은 패턴을 여러 번 배치해도 펼침 상태를
	// 한꺼번에 바꾸지 않는다.
	unordered_map<string, vector<string>> m_ExpandedPatternChildOccurrenceIds;
	size_t m_iPatternChildDisplayRows = 0u;
	string m_strChildRowsPattern, m_strChildRowsStatus;
	std::uint64_t m_iChildRowsGeneration = UINT64_MAX, m_iChildRowsViewGeneration = UINT64_MAX;
	// 펼침 변화는 표시 캐시만 무효화한다. draft generation을 올리거나 저장/Undo 대상으로 삼지 않는다.
	std::uint64_t m_iPatternChildViewGeneration = 0u;
	// 공용 시퀀서와 그 시퀀서가 그리는 시간축 사본이다. 사본은 문서를 소유하지 않는 표시·편집 요청용 값이다.
	CCompositionSequencer m_CompositionSequencer;
	COMPOSITION_TIMELINE m_CompositionTimeline;
	vector<COMPOSITION_WORLD_CLIP> m_CompositionWorldClips;
	// 시간축 사본을 만든 입력이다. 문서 쪽 입력이 바뀌면 m_iCompositionDocumentRevision을 올려 행 배치를 다시 하게 한다.
	std::uint64_t m_iCompositionDraftGeneration = UINT64_MAX;
	std::uint64_t m_iCompositionWorldGeneration = UINT64_MAX;
	std::uint64_t m_iCompositionChildViewGeneration = UINT64_MAX;
	string m_strCompositionPatternId;
	bool_t m_bCompositionCanEditWorld = false;
	vector<std::uint32_t> m_CompositionCameraTails;
	vector<std::uint32_t> m_CompositionCameraTailScratch;
	std::uint64_t m_iCompositionDocumentRevision = 0u;
	// 선택 표시 플래그를 다시 칠할지 판단하는 마지막 선택 사본이다.
	vector<string> m_CompositionSelectedStageIds;
	vector<string> m_CompositionSelectedOccurrenceIds;
	string m_strCompositionSelectedWorldClipId;
	string m_strCompositionSelectionPatternId;
	string m_strCompositionLastStatus;
	// ImGui의 입력 buffer다. typed 편집 함수에 전달해 검증받기 전에는 문서값과 다를 수 있다.
	char_t m_PatternName[256]{};
	char_t m_NewPatternName[256]{};
	int m_iNewPatternCategory = 1;
	int32_t m_iPatternDurationMs = 0;
	int32_t m_iNewStageDurationMs = 1000;
	int32_t m_iOccurrenceStartOffsetMs = 0;
	int32_t m_iOccurrenceSourceStartMs = 0;
	int32_t m_iOccurrenceSourceEndMs = 0;
	int32_t m_iOccurrencePlayMs = 1;
	f32_t m_fOccurrencePlayRate = 1.f;
	int32_t m_iOccurrenceEndPolicy = 0;
	int32_t m_iOccurrenceBlendInMs = 0;
	int32_t m_iSelectedNewStageKind = 0;
	// 독립 창 상태, 공유 pane 활성 frame, 초기 로드, dirty 상태를 구분한다. 숨김은 draft 폐기가 아니다.
	bool_t m_bOpen = true;
	bool_t m_bSharedWorkspaceActive = false;
	bool_t m_bLoadAttempted = false;
	bool_t m_bReloadConfirmationRequested = false;
	bool_t m_bHasSelectedResource = false;
	bool_t m_bServerPlayRequestPending = false;
	bool_t m_bServerPlayPreparationPending = false;
	bool_t m_bServerPlayCancelRequested = false;

private:
	CKoukuCompositionEditor(CKoukuCompositionWorkbench& workbench, KOUKU_COMPOSITION_WORKSPACE workspace);

public:
	~CKoukuCompositionEditor();
};
NS_END
