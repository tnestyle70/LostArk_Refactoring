#pragma once

#include "DataJsonFwd.h"

// 쿠크 composition의 제품 재생과 저작 미리보기를 위한 연출 세션·리소스·시간 제어 인터페이스를 선언한다.

#include "Client_Defines.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "CardMazeVisualPolicy.h"
#include "KoukuSaydonDataFormat.h"
#include "KoukuSaydonPreviewRootMotion.h"
#include "Network/PacketMessages.h"
#include "HitAreaWire.h"

NS_BEGIN(Engine)
class CModel;
NS_END

NS_BEGIN(Client)
class CKoukuSaydon;
class CMonster;
class CWorldSequencePlayer;
class CUILayoutRuntime;
class CWorldSequenceDocument;
class CCharacter;
class CRenderingProfileService;
class CLightResourceCatalog;
class EFFECT_V2_CATALOG_SNAPSHOT;
class EFFECT_V2_PIVOT_HISTORY;
struct EFFECT_V2_TARGET;
struct EFFECT_V2_TARGET_VIEW;
struct ANIMATION_MODEL_TARGET_VIEW;
enum class ANIMATION_BONE_TARGET : uint8_t;
struct EFFECT_DOCUMENT_DESC;
struct EFFECT_SOURCE_MODEL_PREVIEW;

// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update에서 참조하는 자료형이다.
struct KOUKU_BOSS_PRESENTATION_VIEW final
{
	weak_ptr<CKoukuSaydon> pNpc;
	LostArk::Shared::WORLD_ENTITY_SNAPSHOT Snapshot;
	uint32_t iServerTick = 0;
	LostArk::Shared::NET_ENTITY_ID iOwnerBossNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	string strArchetypeId;
};

// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update에서 참조하는 자료형이다.
struct KOUKU_CARD_PRESENTATION_VIEW final
{
	weak_ptr<CCharacter> pCharacter;
	LostArk::Shared::PLAYER_SNAPSHOT Snapshot;
	bool isRaidParticipant = true;
};

// ClientReplication.cpp의 CClientReplication::Collect_KoukuMazeTargets에서 참조하는 자료형이다.
struct KOUKU_MAZE_TARGET_VIEW final
{
	weak_ptr<CMonster> npc;
	uint32_t entityId = 0u;
	string archetypeId;
};

// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Collect_Subtitles에서 참조하는 자료형이다.
struct KOUKU_SUBTITLE_VIEW final
{
	string strText;
	bool bUpper = false;
	// Screen pixels at 1080 reference height; positive Y moves down.
	float2_t vScreenOffset{};
	float fTextScale = 1.f;
};

// The Server supplies identity and time. This owner only samples presentation
// resources and releases its own effects, audio and temporary scene/camera state.
class CKoukuSaydonPresentationPlayer final
{
public:
	CKoukuSaydonPresentationPlayer(
		ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context, CRenderingProfileService& profiles);
	~CKoukuSaydonPresentationPlayer();

public:
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Prepare_AdmittedRun (expectedSourceRevision에 run.iPinnedSourceRevision 전달)
	bool Reload_Product(string& status, uint32_t expectedSourceRevision = 0u);
	// 호출 위치 · Loading_BossKoukuSaydon.cpp의 CLoading_BossKoukuSaydon::Prepare_DraftProduct
	// Validate_ProductJson에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool Validate_DraftProductJson(const string& text, uint32_t sourceRevision, string& status);
	// 대표 호출 위치 · Loading_BossKoukuSaydon.cpp의 CLoading_BossKoukuSaydon::Prepare_ProductBindings (status에 staged->presentationStatus 전달)
	static bool Validate_ProductJson(
		const string& text, uint32_t sourceRevision, string& status, bool allowIsolatedResources);
	// Loading owns collection/prewarm; playback borrows these immutable V2 snapshots.
	// The pair is (LEAF/GROUP, stable asset ID), never a prototype or vector index.
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Prepare_CompletePlayResources (v1Targets에 staged.resources.V1EffectIds 전달)
	static bool Collect_ProductEffectTargets(
		vector<string>& v1Targets, vector<pair<string, string>>& v2Targets, string& status);
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Prepare_CardMazeResources
	static bool Prewarm_ProductEffectResources(
		const ComPtr<ID3D11Device>& device,
		const ComPtr<ID3D11DeviceContext>& context,
		const vector<pair<string, string>>& targets,
		string& status);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatObjectSpawn (archetypeId에 spawned.strCombatObjectArchetypeId 전달)
	static bool Is_TargetedCombatObjectArchetype(string_view archetypeId) noexcept;
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Spawn_CombatObjectPresentation
	bool Start_TargetedCombatVisual(const LostArk::Shared::S2C_COMBAT_OBJECT_SPAWNED& spawn, string& status);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Update_CombatObjectPresentation (반환값을 updated에 저장)
	bool Update_TargetedCombatVisual(
		const LostArk::Shared::COMBAT_OBJECT_SNAPSHOT& snapshot, uint32_t serverTick, string& status);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Start_TargetedCombatVisual (objectId에 spawn.iCombatObjectId 전달)
	void Stop_TargetedCombatVisual(LostArk::Shared::COMBAT_OBJECT_ID objectId);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatObjectPresentationEvent
	bool Play_TargetedCombatContact(const LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event, string& status);
	using WORLD_EMISSION_ANCHOR = function<bool_t(f32_t, float4x4_t&)>;
	// 대표 호출 위치 · SequencerPreviewWorld.cpp의 SequencerPreview::Begin_KoukuWorldPreview
	static WORLD_EMISSION_ANCHOR Make_WorldEmissionAnchor(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION& world,
		const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE& occurrence);
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_ScenePresentation 내부 람다
	bool Resolve_ProductWorldEmissionAnchor(
		uint32_t sourceRevision, string_view patternId, string_view occurrenceId, WORLD_EMISSION_ANCHOR& out) const;
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	// m_ExternalStageEnvironments에 원소가 있으면 true를 반환한다.
	bool Has_BossStageEnvironments() const
	{
		return !m_ExternalStageEnvironments.empty();
	}
	// 대표 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	void Update_BossStageEnvironments(const vector<BOSS_STAGE_ENVIRONMENT_SAMPLE>& samples);
	// 대표 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	// catalog 값을 m_pLightResources에 보관한다.
	void Set_LightResources(const CLightResourceCatalog* catalog)
	{
		m_pLightResources = catalog;
	}
	size_t Light_SkippedByBudget() const;
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Update_ScenePresentation
	void Update(
		float dt,
		const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses,
		const vector<KOUKU_CARD_PRESENTATION_VIEW>& players);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PatternPreviewRequest
	bool Begin_Preview(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		bool ownClock,
		uint32_t clockMs,
		bool paused,
		string& status);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_Preview
	bool Begin_BundlePreview(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const string& bundleId,
		uint32_t clockMs,
		bool paused,
		string& status,
		const CWorldSequenceDocument* sourceDocument = nullptr,
		bool automaticRootMotion = true,
		bool externalWorldPreview = false);
	// Optional Effect Workbench reference: existing actors and model sampler,
	// with Pattern presentation disabled and an external master clock. Only an
	// explicit source document enables validated actor-bound WORLD props.
	// 호출 위치 · EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Begin
	bool Begin_ModelReferencePreview(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const string& selectionId,
		bool bundle,
		uint32_t clockMs,
		bool paused,
		string& status,
		const CWorldSequenceDocument* propSequences = nullptr);
	// 호출 위치 · EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Sample
	void Sample_ModelReferencePreview(uint32_t clockMs, bool paused);
	// 호출 위치 · EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Place_Root
	bool Place_ModelReferenceRoot(const float4x4_t& root);
	// 호출 위치 · EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Resolve_WorldPropPivot
	bool Resolve_ModelReferenceWorldPivot(const string& memberId, const string& occurrenceId, float4x4_t& out) const;
	// 호출 위치 · EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Resolve_Target
	// stagedTarget의 값을 출력 참조 target로 옮긴다.
	bool Resolve_ModelReferenceTarget(
		const string& memberId, EFFECT_V2_TARGET& target, EFFECT_V2_TARGET_VIEW& view) const;
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Connect_KoukuPreviewCallbacks 내부 람다
	bool Resolve_PatternModelTarget(
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		ANIMATION_BONE_TARGET target,
		ANIMATION_MODEL_TARGET_VIEW& view) const;
	// Source sockets use the same CKoukuSaydon/CModel as the selected animation target.
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_SourceAnchorWorlds
	static bool Resolve_SourceAnchorWorlds(
		const EFFECT_DOCUMENT_DESC& document,
		const EFFECT_V2_TARGET_VIEW& view,
		const float4x4_t& root,
		unordered_map<string, float4x4_t>& anchors,
		string& error);
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Resolve_KoukuSourceAnchors
	static bool Sample_SourceAnchorWorlds(
		const EFFECT_DOCUMENT_DESC& document,
		const EFFECT_V2_TARGET_VIEW& view,
		const float4x4_t& root,
		float seconds,
		unordered_map<string, float4x4_t>& anchors,
		string& error,
		const EFFECT_SOURCE_MODEL_PREVIEW* sourceOverride = nullptr);
	using V1_SOURCE_ANCHOR_SAMPLER =
		function<bool(float, const float4x4_t&, unordered_map<string, float4x4_t>&, string&)>;
	// 호출 위치 · EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Is_Active
	// 현재 m_bModelReferencePreview 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Preview_IsModelReference() const
	{
		return m_bModelReferencePreview;
	}
	// 대표 호출 위치 · EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Begin
	// 미리보기 관측값이 어느 실행 세대에 속하는지 비교하도록 세대 번호를 반환한다.
	uint64_t Preview_Generation() const
	{
		return m_iPreviewGeneration;
	}
	// 대표 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview
	// m_PreviewBundleId에 원소가 있으면 true를 반환한다.
	bool Preview_IsBundle() const
	{
		return !m_PreviewBundleId.empty();
	}
	// MainApp resolves this before WORLD/model sampling, for either clock owner.
	// 대표 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview (requestedMs에 finalPreview.iClockMs 전달)
	bool Resolve_PreviewCaptureClock(uint32_t requestedMs, uint32_t& effectiveMs);
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview (clockMs에 finalPreview.iClockMs 전달)
	void Sample_Preview(
		uint32_t clockMs, bool playing, bool paused, const float4x4_t& pivot, const shared_ptr<Engine::CModel>& model);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_Preview
	void Set_PreviewPivot(const float4x4_t& pivot, const shared_ptr<Engine::CModel>& model);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_WorkbenchTransport
	void Pause_Preview(bool paused);
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_WorkbenchTransport
	void Seek_Preview(uint32_t clockMs);
	// 호출 위치 · KoukuRaidPlaybackSession.cpp의 CKoukuRaidPlaybackSession::Update_Presentation
	void Sample_ServerSequence(uint32_t clockMs);
	// 대표 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Stop
	// 현재 m_bServerSequenceClock 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Preview_IsServerClock() const
	{
		return m_bServerSequenceClock;
	}
	// 대표 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Stop
	void Stop_Preview();
	// 대표 호출 위치 · ClientPresentationResources.cpp의 CClientPresentationResources::Release_RaidPlayer
	void Reset();
	// Called after ImGui NewFrame; sampling never draws from a loader/update thread.
	// 호출 위치 · DeveloperToolFrame.cpp의 CDevTool_Manager::Render_ProductOverlays
	void Render_Debug() const;
	// 호출 위치 · ScenePresentation.cpp의 CScenePresentation::Render_Subtitles
	vector<KOUKU_SUBTITLE_VIEW> Collect_Subtitles() const;
	// 호출 위치 · AuthoringPreviewSession.cpp의 CAuthoringPreviewSession::Refresh_Collider
	void Refresh_ColliderAuthoring(const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, uint64_t generation);
	// Only the selected Collider/Effect placement changes; clocks and unrelated cues remain live.
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest
	bool Preview_PresentationGeometry(
		const string& patternId, const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& occurrence);
	// Repositions existing Summon actors without rebuilding models or unrelated sessions.
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest (patternId에 summonPlacementPreview.strPatternId 전달)
	bool Preview_SummonPlacement(const string& patternId, const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE& occurrence);
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview
	// m_strCompletedPreviewPatternId의 값을 출력 참조 patternId로 옮긴다.
	bool Consume_CompletedPreview(string& patternId);
	// Terminal WORLD failure is separate from natural completion and consumed once.
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview
	// m_strFailedPreviewPatternId의 값을 출력 참조 patternId로 옮긴다.
	bool Consume_FailedPreview(string& patternId, string& status);
	// 대표 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview
	// 현재 m_bOwnPreviewClock 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Preview_OwnsClock() const
	{
		return m_bOwnPreviewClock;
	}
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview (반환값을 colliderResource에 저장)
	// 현재 m_bColliderResourcePreview 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Preview_IsColliderResource() const
	{
		return m_bColliderResourcePreview;
	}
	// 대표 호출 위치 · EffectCompositionModelPreview.cpp의 CEffectCompositionModelPreview::Is_Active
	// 현재 m_bPreviewPlaying 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Preview_Playing() const
	{
		return m_bPreviewPlaying;
	}
	// 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_PresentationResourceRequest (occurrenceId에 resourcePreview.strEditedOccurrenceId 전달)
	bool Preview_HasActiveWorldBox(string_view occurrenceId) const;
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview
	// 현재 m_bPreviewPaused 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Preview_Paused() const
	{
		return m_bPreviewPaused;
	}
	// 대표 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview
	// 미리보기의 현재 재생 위치를 밀리초로 반환한다.
	uint32_t Preview_ClockMs() const
	{
		return static_cast<uint32_t>(m_fPreviewClockMs);
	}
	// 호출 위치 · SequencerPreviewSampling.cpp의 CDevTool_Manager::Sample_SequencerPreview
	// 미리보기의 전체 재생 가능 길이를 밀리초로 반환한다.
	uint32_t Preview_DurationMs() const
	{
		return m_iPreviewDurationMs;
	}
	// 소유 객체의 m_PreviewPattern.strPatternId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Sample_SequencerPreview(SequencerPreviewSampling.cpp)
	const string& Preview_PatternId() const
	{
		return m_PreviewPattern.strPatternId;
	}
	// 소유 객체의 m_strStatus에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Sample_SequencerPreview(SequencerPreviewSampling.cpp)
	const string& Status() const
	{
		return m_strStatus;
	}
	// 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Submit_JokerTargetMarker 내부 람다 (patternId에 state.strPatternId 전달)
	bool Is_RandomTargetActive(const string& patternId, uint32_t serverTick, uint32_t startTick) const;

private:
	// 사운드 이벤트로 변형 목록을 먼저 찾은 뒤 그 이벤트에 속한 음원만 선택한다. 카탈로그 전체의 행 순서는 조회 키가
	// 아니다.
	unordered_map<string, vector<string>> m_SoundEventVariants;
	// KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Sample_Occurrence에서 지역 선언에 쓰는 형식이다.
	struct PLAYING_ROW final
	{
		KOUKU_SAYDON_PRESENTATION_KIND kind = KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
		uint32_t effectHandle = 0;
		uint64_t v1EffectHandle = 0;
		float v1FiniteLoopSeconds = 0.f;
		float v1CycleStartSeconds = 0.f;
		shared_ptr<EFFECT_V2_PIVOT_HISTORY> effectPivotHistory;
		V1_SOURCE_ANCHOR_SAMPLER sourceAnchorSampler;
		uint64_t soundHandle = 0;
		float lastAge = -1.f;
		float startMs = 0.f;
		uint32_t cameraDurationMs = 0u;
		float4x4_t pivot{};
		string assetId;
		string subtitleText;
		bool subtitleUpper = false;
		float2_t subtitleScreenOffset{};
		float subtitleTextScale = 1.f;
		float3_t cameraOffset{};
		HIT_AREA_SHAPE wire{};
		float4x4_t placementAnchor{};
		array<double, 3u> placementAnchorScale{1.0, 1.0, 1.0};
		bool hasPlacementAnchor = false;
		KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE lightBox;
		float lightWeight = 1.f;
		bool failed = false;
		string failureStatus;
		bool waitingForAnchor = false;
		bool suppressedForLocalMario = false;
		bool debugRender = true;
	};
	// CKoukuSaydonPresentationPlayer::SESSION가 effectAnchorHistories의 키와 값 사이 대응을 보관할 때 사용하는 자료형이다.
	struct EFFECT_ANCHOR_HISTORY final
	{
		shared_ptr<EFFECT_V2_PIVOT_HISTORY> samples;
		float recordedSeconds = -1.f;
		float4x4_t recordedPivot{};
		bool missingSinceSample = false;
	};
	// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ChildBossSessions에서 지역 선언에 쓰고, CKoukuSaydonPresentationPlayer::Sample에서 매개변수로 받는다.
	// 한 패턴 실행이 실제 띄운 연출 행과 앵커를 묶는다. 중지·되감기는 이 세션이 가진 효과·음원·월드 재생기만 정리한다.
	struct SESSION final
	{
		string key;
		function<bool(float, float4x4_t&, string&)> exactRootOverride;
		string productPatternId;
		uint32_t bossEntityId = 0u, patternSequence = 0u, patternStartTick = 0u;
		float lastClockMs = -1.f;
		// 캡처 hold의 lastClockMs 초기화와 사용자의 명시적 scrub을 구분한다.
		bool exactEffectSample = false;
		optional<float3_t> presentationTarget;
		// 발생 키마다 활성 음원·이펙트 등 재생 상태 한 벌을 둔다. 같은 자원을 두 번 배치해도 한 발생을 정지·샘플할 때
		// 다른 발생의 핸들이 바뀌지 않는다.
		map<string, PLAYING_ROW> rows;
		uint32_t runEpoch = 0;
		string memberId;
		shared_ptr<EFFECT_V2_PIVOT_HISTORY> rootHistory;
		// 고정 앵커는 처음 결정한 행렬을 발생 키로 다시 찾는다. 매 프레임 다시 계산해 이미 시작한 효과가 움직이는 것을
		// 막는다.
		map<string, float4x4_t> fixedPresentationAnchors;
		float rootRecordedSeconds = -1.f;
		float4x4_t rootRecordedPivot{};
		// Pattern time, recorded before each following bone/WORLD cue starts.
		// 효과의 루트 이력은 같은 세션 안에서도 발생마다 다르다. 되감기나 시각 샘플 요청 시 그 발생의 앵커 이력만 복구한다.
		map<string, EFFECT_ANCHOR_HISTORY> effectAnchorHistories;
		// 프리뷰 월드별 재생기를 키로 찾아 수명과 정지를 세션이 관리한다. 별도 월드가 같은 시퀀스 자산을 써도 활성 재생
		// 객체를 공유하지 않는다.
		map<string, shared_ptr<CWorldSequencePlayer>> previewWorlds;
		shared_ptr<CUILayoutRuntime> encoreClearView;
		bool encoreClearAttempted = false;
		float encoreSourceStartMs = 0.f;
		float encoreClearHideMs = 0.f;
	};
	// 외부 단계 연출의 세션·행동 식별값과 합성 문서·패턴을 m_ExternalStageEnvironments에 보관해 실행별 환경을 구분한다.
	struct EXTERNAL_STAGE_ENVIRONMENT final
	{
		SESSION session;
		string actionId, signature;
		bool preview = false;
		KOUKU_SAYDON_COMPOSITION_DOCUMENT document;
		KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
	};
	map<string, EXTERNAL_STAGE_ENVIRONMENT> m_ExternalStageEnvironments;
	// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot에서 지역 선언에 쓰는 형식이다.
	struct PRODUCT_PATTERN final
	{
		KOUKU_SAYDON_COMPOSITION_DOCUMENT document;
		KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
		uint32_t durationMs = 0, stageDurationMs = 0;
		bool diceBindVisual = false;
		map<string, WORLD_EMISSION_ANCHOR> worldEmissionAnchors;
	};
	// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Retire_ProductSession에서 지역 선언에 쓰는 형식이다.
	struct PRODUCT_TAIL final
	{
		SESSION playback;
		PRODUCT_PATTERN definition;
		weak_ptr<CKoukuSaydon> owner;
		bool bundleCommon = false;
	};
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ChildBossSessions (session에 session->second 전달)
	void Retire_ProductSession(SESSION& session, const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ProductSessions
	// dt는 이번 갱신에서 경과한 시간(초)이다.
	void Update_ProductTails(float dt, const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Reset
	void Clear_ProductTails();
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ProductBundle
	void Retire_ProductBundleSession();
	vector<PRODUCT_TAIL> m_ProductTails;
	map<uint32_t, string> m_CancelledBossSessionKeys, m_CancelledChildSessionKeys;
	// CKoukuSaydonPresentationPlayer::LOGIC_PREVIEW_TRIGGER가 spawns의 원소로 보관한다. 한 원소에는 session, pivot 값이 함께 들어간다.
	struct LOGIC_PREVIEW_SPAWN final
	{
		SESSION session;
		float4x4_t pivot{};
	};
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_TargetedCombatVisual
	static float4x4_t Sample_SelectedFlightPivot(
		const float3_t& source, const float4x4_t& target, double ageMs, uint32_t flightMs, double arcHeightM);
	// CKoukuSaydonPresentationPlayer::LOGIC_PREVIEW_TRIGGER가 projectiles의 원소로 보관한다. 한 원소에는 presentation, flight 값이 함께 들어간다.
	struct PURSUIT_PREVIEW_PROJECTILE final
	{
		PRODUCT_PATTERN presentation;
		SESSION flight, contact;
		LostArk::Shared::NET_ENTITY_ID targetId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		// One pose per 30 Hz tick, including birth. Retained across paused seek.
		vector<float4x4_t> poses;
		float traveledM = 0.f;
		uint32_t terminalTick = UINT32_MAX;
		// Ticks from the trigger birth to this projectile's own wave. Zero for a
		// single-volley Logic; wave index times the authored interval otherwise.
		uint32_t birthTickOffset = 0u;
		bool contactBurst = false;
	};
	// 논리 미리보기 트리거 한 건에 시작·접촉 연출, 생성 대상과 추적 투사체 목록을 보관한다.
	// 로직 발생 하나에서 소환·접촉·투사체가 이어지는 동안 보관하는 실행 상태다. 트리거를 해제할 때 파생된 세션도 함께
	// 정지할 수 있다.
	struct LOGIC_PREVIEW_TRIGGER final
	{
		PRODUCT_PATTERN presentation;
		// 한 트리거가 만든 소환을 모두 보관해 해당 트리거를 정리할 때 각 소환 세션을 멈춘다. 마지막 하나만 기억하면 앞서
		// 띄운 연출이 남는다.
		vector<LOGIC_PREVIEW_SPAWN> spawns;
		PRODUCT_PATTERN contactPresentation;
		vector<PURSUIT_PREVIEW_PROJECTILE> projectiles;
		double pursuitBirthMs = -1.0;
		bool awaitingPlayer = false;
		bool captured = false;
	};
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample
	void Sample_LogicPreview(
		SESSION& session,
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		float clockMs,
		bool paused);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Stop_Preview
	void Clear_LogicPreview();
	void Sample_PursuitPreview(
		SESSION& owner,
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic,
		const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& occurrence,
		float clockMs,
		bool paused);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Prepare_PreviewEffects 내부 람다
	bool Collect_LogicPreviewEffects(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		set<string>& targets);
	static bool Build_SelectedAirbornePresentation(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		const KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION& logic,
		const KOUKU_SAYDON_COMPOSITION_LOGIC_OCCURRENCE& occurrence,
		PRODUCT_PATTERN& output,
		string& error);
	// 첫 키는 로직 프리뷰 소유자, 둘째는 발생 ID다. 같은 로직 정의를 여러 배우·여러 시점에 배치해도 각 트리거의
	// 소환과 투사체 이력을 따로 유지한다.
	map<string, map<string, LOGIC_PREVIEW_TRIGGER>> m_LogicPreviewTriggers;
	vector<KOUKU_CARD_PRESENTATION_VIEW> m_LogicPreviewPlayers;
	// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot에서 지역 선언에 쓰는 형식이다.
	struct PRODUCT_BUNDLE final
	{
		PRODUCT_PATTERN common;
		vector<string> patternIds;
	};
	// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Read_TargetedCombatVisuals에서 참조하는 자료형이다.
	struct TARGETED_COMBAT_VISUAL final
	{
		PRODUCT_PATTERN presentation;
		PRODUCT_PATTERN sourceBossPresentation;
		string archetypeId;
		string contactVisualId, contactEffectAssetId;
		uint32_t selectedFlightMs = 0u;
		double selectedFlightArcHeightM = 0.0;
		float3_t selectedFlightSourceOffset{};
		bool loop = false;
	};
	// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Start_TargetedCombatVisual에서 지역 선언에 쓰는 형식이다.
	struct TARGETED_COMBAT_SESSION final
	{
		shared_ptr<const TARGETED_COMBAT_VISUAL> definition;
		SESSION playback;
		SESSION sourceBossPlayback;
		LostArk::Shared::NET_ENTITY_ID sourceId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		LostArk::Shared::GameplayDataRevision pinnedRevision{};
		uint32_t spawnTick = 0u, serverTick = 0u;
		double elapsedMs = 0.0;
		float uniformScale = 1.f;
		uint64_t cycle = 0u;
		float4x4_t root{};
		bool flightSourceCaptured = false;
		float3_t flightSource{};
		bool finished = false;
		bool contactReceived = false;
		string failure;
	};
	// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Play_TargetedCombatContact에서 지역 선언에 쓰는 형식이다.
	struct CONTACT_COMBAT_EFFECT final
	{
		LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT event;
		shared_ptr<const TARGETED_COMBAT_VISUAL> definition;
		float ageSeconds = 0.f;
		bool queued = false;
	};
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Update_ContactCombatEffects(float dt);
	map<uint64_t, CONTACT_COMBAT_EFFECT> m_ContactCombatEffects;
	using TARGETED_COMBAT_VISUALS = map<string, shared_ptr<const TARGETED_COMBAT_VISUAL>>;
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Parse_ProductRoot (반환값을 stagedTargeted에 저장)
	static TARGETED_COMBAT_VISUALS Read_TargetedCombatVisuals(const DATA_JSON_VALUE& root);
	// Parse_ProductRoot가 읽은 패턴·공포 연출·번들과 대상 전투 표현을 한 교체 후보에 모은다.
	struct PRODUCT_REPLACEMENT final
	{
		map<string, PRODUCT_PATTERN> patterns, fears;
		map<string, PRODUCT_BUNDLE> bundles;
		TARGETED_COMBAT_VISUALS targeted;
		size_t isolatedLights = 0u, isolatedSceneProfiles = 0u;
		string isolatedSceneStatus;
	};
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Reload_Product (반환값을 replacement에 저장)
	static PRODUCT_REPLACEMENT Parse_ProductRoot(const DATA_JSON_VALUE& root);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Start_TargetedCombatVisual
	// sourceBoss의 Snapshot·pNpc 값을 입력으로 사용한다.
	bool Sample_TargetedCombatVisual(
		TARGETED_COMBAT_SESSION& session, const KOUKU_BOSS_PRESENTATION_VIEW* sourceBoss = nullptr);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Update_TargetedCombatVisuals(float dt, const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses);
	// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Preview_SummonPlacement에서 지역 선언에 쓰고, CKoukuSaydonPresentationPlayer::Sample_BundlePreviewPose에서 매개변수로 받는다.
	// 묶음 안에서 한 번 등장한 배우의 재생 상태다. 같은 패턴에서 만든 배우도 각자 시작 시각과 자세 이력을 가져 여러
	// 멤버를 한 프레임에 샘플할 수 있다.
	struct BUNDLE_PREVIEW_MEMBER final
	{
		string memberId;
		uint32_t offsetTicks = 0, durationMs = 0;
		KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
		shared_ptr<CKoukuSaydon> actor;
		string sourceArchetypeId;
		weak_ptr<CKoukuSaydon> suppressedSourceActor;
		SESSION session;
		vector<KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE> animations;
		vector<KOUKU_SAYDON_COMPOSITION_STAGE> facingStages;
		vector<pair<uint32_t, KOUKU_SAYDON_COMPOSITION_STAGE>> selectedFacingStages;
		bool finiteActorLifetime = false;
		bool spatialLogicPreview = false;
		map<string, pair<uint32_t, uint32_t>> cloneAnimationWindows;
		map<string, float3_t> worldOffsets;
		uint32_t initialAnimation = 0;
		float initialTicks = 0.f;
		float initialYawDegrees = 0.f;
		float3_t initialPosition{};
		float3_t arenaCenterPosition{};
		unique_ptr<CKoukuSaydonPreviewRootMotion> rootMotion;
		// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_BundlePreviewPose에서 지역 선언에 쓰는 형식이다.
		struct TARGET_TRACKING_WINDOW final
		{
			string occurrenceId;
			uint32_t startMs = 0u, durationMs = 0u, targetEntityId = 0u;
			bool immediate = false, nearestOnce = false;
			uint32_t clockOffsetTicks = 0u;
			// Each first-visited fixed tick pins the then-current replicated target
			// position. Replaying those inputs reproduces facing on any later seek.
			map<uint32_t, optional<float3_t>> targetSamples;
			// Zero rotates only. Above zero the body also walks along its current
			// facing at this multiple of the tracked player's own replicated speed.
			double followSpeedScale = 0.0;
			map<uint32_t, float> targetMoveSpeeds;
		};
		vector<TARGET_TRACKING_WINDOW> targetTracking;
		// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_BundlePreviewPose 내부 람다에서 지역 선언에 쓰는 형식이다.
		// 방향 적분을 재개할 때 필요한 회전값을 한 시점에 묶는다. 조향 구간을 되감을 때 마지막 프레임의 방향에서 거꾸로
		// 적분하지 않고 이 표본부터 다시 진행한다.
		struct FACING_CHECKPOINT final
		{
			float yawDegrees = 0.f;
			vector<float> animationYaws;
			float3_t followOffset{};
		};
		// Only complete same-clock event groups are cached. Pinned inputs stay
		// immutable until this preview member is replaced or explicitly moved.
		// 멤버의 로컬 시각을 키로 정렬한다. 되감기 때 upper_bound로 목표 ms 직전의 방향 체크포인트를 찾아 그 이후
		// 동작만 재평가한다.
		map<double, FACING_CHECKPOINT> facingCheckpoints;
		// 같은 로컬 ms를 다시 탐색하면 위치·방향 샘플을 정확한 키로 되찾는다. 16384개에 이르면 map의 첫 항목인 가장
		// 이른 표본을 지워 원본 트랙은 남기고 캐시 크기만 제한한다.
		map<double, pair<float3_t, float>> spatialPoseSamples;
		map<string, float> stageFacingYawDegrees;
		map<string, pair<uint32_t, float3_t>> airborneSelections;
		map<string, float3_t> airborneAppearancePositions;
		uint32_t airborneSelectionSeed = 0u;
	};
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview
	static void Append_PreviewTargetTracking(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& source,
		BUNDLE_PREVIEW_MEMBER& member,
		uint32_t offsetTicks = 0u,
		const string& prefix = {});
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview
	bool Prepare_CloneSplitPreview(
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document, vector<BUNDLE_PREVIEW_MEMBER>& members, string& status);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_BundlePreview (반환값을 animation에 저장)
	static const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE* Resolve_PreviewAnimation(
		const BUNDLE_PREVIEW_MEMBER& member,
		double localMs,
		const KOUKU_SAYDON_COMPOSITION_ANIMATION_OCCURRENCE*& previous);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Seek_Preview
	void Sample_BundlePreview();
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Begin_BundlePreview
	void Sync_PreviewSourceVisibility();
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Sync_PreviewSourceVisibility(const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_PreviewClock
	bool Prepare_PreviewEffects();
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_BundlePreview
	void Fail_Preview(string status);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Prepare_CloneSplitPreview (localMs에 box.iStartMs 전달)
	bool Sample_BundlePreviewFacing(BUNDLE_PREVIEW_MEMBER& member, double localMs);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Preview_SummonPlacement (localMs에 occurrence.iStartMs 전달)
	bool Sample_BundlePreviewPose(
		BUNDLE_PREVIEW_MEMBER& member, double localMs, float3_t& position, float& yaw, bool recordTargets);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Refresh_ColliderAuthoring
	void Refresh_WorldPlacementAuthoring(const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Stop_Preview
	void Release_BundlePreviewMembers(vector<BUNDLE_PREVIEW_MEMBER>& members);
	// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_PlayerCards에서 지역 선언에 쓰고, CKoukuSaydonPresentationPlayer::Sync_MazeMark에서 매개변수로 받는다.
	struct CARD final
	{
		string assetId;
		uint32_t handle = 0;
		// Used only by the eight cardmaze mark/exit groups.
		CARD_MAZE_MARK_RETRY mazeRetry;
	};
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_MazeMarks
	void Sync_MazeMark(CARD& mark, const string& asset, const float4x4_t& pivot);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	// dt는 이번 갱신에서 경과한 시간(초)이다.
	void Update_FearPresentation(float dt, const vector<KOUKU_CARD_PRESENTATION_VIEW>& players);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Update_MazeMarks(const vector<KOUKU_CARD_PRESENTATION_VIEW>& players);
	// 마리오 표식의 재생 세션·합성 문서·패턴과 색상 값을 m_MarioMarks의 한 항목에 보관한다.
	struct MARIO_MARK final
	{
		SESSION session;
		KOUKU_SAYDON_COMPOSITION_DOCUMENT document;
		KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
		uint8_t colour = 0u;
	};
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Update_MarioMarks(const vector<KOUKU_CARD_PRESENTATION_VIEW>& players);
	// 주사위 속박 연출의 세션·합성 문서·패턴과 종료 서버 틱, 재생 시계(밀리초)를 함께 기록한다.
	struct DICE_BIND_VISUAL final
	{
		SESSION session;
		KOUKU_SAYDON_COMPOSITION_DOCUMENT document;
		KOUKU_SAYDON_COMPOSITION_PATTERN pattern;
		uint32_t endTick = 0u;
		float clockMs = 0.f;
		bool releasing = false;
	};
	// Update의 프레임 처리 단계. 패턴 재생 세션과 편집 미리보기는 각각의 시계와 정리 시점을 유지한다.
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Rebuild_LightTargets(
		const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses, const vector<KOUKU_CARD_PRESENTATION_VIEW>& players);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Update_BossAfterimages(const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	bool Update_ProductSessions(
		float dt,
		const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses,
		const vector<KOUKU_CARD_PRESENTATION_VIEW>& players);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ProductSessions
	// dt는 이번 갱신에서 경과한 시간(초)이다.
	void Update_ProductBundle(
		float dt, const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE& run, uint32_t presentationServerTick);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ProductSessions (반환값을 liveMarioEntries에 저장)
	// run의 Members·iPinnedSourceRevision·iRunEpoch 값을 입력으로 사용한다.
	set<uint32_t> Update_MarioEntrySessions(
		const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE* run, uint32_t presentationServerTick);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ProductSessions
	// dt는 이번 갱신에서 경과한 시간(초)이다.
	void Update_ParentBossSessions(
		float dt,
		const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses,
		const vector<KOUKU_CARD_PRESENTATION_VIEW>& players,
		const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE* run,
		bool runLive,
		const set<uint32_t>& liveMarioEntries);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ProductSessions
	// dt는 이번 갱신에서 경과한 시간(초)이다.
	void Update_ChildBossSessions(
		float dt,
		const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses,
		const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE* run,
		bool runLive);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Update_PlayerCards(const vector<KOUKU_CARD_PRESENTATION_VIEW>& players);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Update_PreviewClock(float dt);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Update_DiceBindVisuals(
		float dt,
		const vector<KOUKU_BOSS_PRESENTATION_VIEW>& bosses,
		const vector<KOUKU_CARD_PRESENTATION_VIEW>& players);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_TargetedCombatVisual
	void Sample(
		SESSION& session,
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PATTERN& pattern,
		float clockMs,
		bool paused,
		const float4x4_t& pivot,
		const shared_ptr<Engine::CModel>& model,
		const ANIMATION_MODEL_TARGET_VIEW* weaponView = nullptr);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample 내부 람다
	bool Sample_PreviewMemberRoot(
		const string& memberId, uint64_t generation, float seconds, float4x4_t& output, string& error);
	struct OCCURRENCE_SAMPLE_FRAME;
	struct OCCURRENCE_PLAYBACK_CLOCK;
	struct ROW_FAILURE_GUARD;
	// 한 행을 구간·권한·배치 순서로 검사한 뒤 종류별 핸들을 시작하고 현재 프레임을 재생한다. 다른 행은 독립적으로 계속 처리된다.
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample
	void Sample_Occurrence(
		const OCCURRENCE_SAMPLE_FRAME& frame,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box);
	// Effect·Light·Collider를 배치할 피벗과 wire를 갱신한다. 기준 시점이나 World·본이 준비되지 않으면 이 행의 재생을 멈춘다.
	// 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Sample_Occurrence
	bool Update_OccurrenceAnchor(
		const OCCURRENCE_SAMPLE_FRAME& frame,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box,
		PLAYING_ROW& row,
		bool inserted,
		bool randomTarget);
	// 이 행이 지목한 World에서만 피벗을 구한다. 미리보기에서 두 월드가 일치하거나 제품 월드가 미준비면 실패한다.
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample
	bool Resolve_OccurrenceWorldPivot(
		const SESSION& session,
		const KOUKU_SAYDON_COMPOSITION_DOCUMENT& document,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box,
		float4x4_t& anchor);
	// 원본 V1 준비 여부와 반복 길이를 확인하고, 원래 source 시각에서 배치 핸들을 연다. 준비 중인 행은 다음 프레임에서 재시도한다.
	// 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Sample_Occurrence
	void Start_OccurrenceEffectV1(
		const OCCURRENCE_SAMPLE_FRAME& frame,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box,
		PLAYING_ROW& row,
		OCCURRENCE_PLAYBACK_CLOCK& clock);
	// 게시된 Group·Leaf와 외부 시계로 V2 핸들을 연다. 시작 실패 상태는 이 행에 남긴다.
	// 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Sample_Occurrence
	void Start_OccurrenceEffectV2(
		const OCCURRENCE_SAMPLE_FRAME& frame,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box,
		PLAYING_ROW& row,
		const OCCURRENCE_PLAYBACK_CLOCK& clock);
	// 서버 실행과 occurrence ID로 사운드 변형을 선택한다. 음원이 이미 끝난 시점이면 재생을 건너뛴다.
	// 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Sample_Occurrence
	void Start_OccurrenceSound(
		const OCCURRENCE_SAMPLE_FRAME& frame,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE& resource,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box,
		PLAYING_ROW& row,
		const OCCURRENCE_PLAYBACK_CLOCK& clock);
	// 이 행의 핸들을 외부 시계에 맞춰 샘플링하고 정지 여부를 전달한다. 실패 핸들은 정리한 뒤 상태를 남긴다.
	// 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Sample_Occurrence
	void Update_OccurrencePlayback(
		const OCCURRENCE_SAMPLE_FRAME& frame,
		const KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE& box,
		PLAYING_ROW& row,
		const OCCURRENCE_PLAYBACK_CLOCK& clock);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Reset (session에 session.playback 전달)
	void Stop_Session(SESSION& session);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Start_OccurrenceEffectV2 (kind에 resource.strResourceKind 전달)
	bool Ensure_EffectResource(
		const string& kind, const string& asset, shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>& snapshot);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Reset
	void Restore_Scene();
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Refresh_SharedPresentation();
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Refresh_SharedPresentation
	void Collect_FrameLights();
	struct FRAME_LIGHT_PROVIDER;
	shared_ptr<FRAME_LIGHT_PROVIDER> m_LightProvider;
	const CLightResourceCatalog* m_pLightResources = nullptr;
	vector<float4x4_t> m_LightPlayerPivots;
	// 조명이 추적할 보스의 엔티티 ID와 약한 객체 참조를 한 쌍으로 보관한다. 이 연결로 보스 객체의 수명이 연장되지 않는다.
	struct LIGHT_BOSS_FOLLOWER final
	{
		uint32_t entityId = 0u;
		weak_ptr<CKoukuSaydon> npc;
	};
	// 보스 ID로 해당 보스를 따르는 조명 목록만 찾는다. 한 보스의 위치 갱신이 다른 보스의 조명이나 독립 조명의 기점을
	// 덮지 않는다.
	map<uint32_t, vector<LIGHT_BOSS_FOLLOWER>> m_LightBossFollowers;
	ComPtr<ID3D11Device> m_Device;
	ComPtr<ID3D11DeviceContext> m_Context;
	CRenderingProfileService& m_Profiles;
	// 준비한 이펙트 키로 읽기 전용 카탈로그 스냅샷을 공유한다. 게시 세대가 달라지면 목록을 비워 같은 이름의 이전 리소스를
	// 재사용하지 않는다.
	map<string, shared_ptr<const EFFECT_V2_CATALOG_SNAPSHOT>> m_EffectResources;
	// 같은 세대에서 준비에 실패한 자원 키와 원인을 짝지어 둔다. 성공 스냅샷이 없는 이유를 유지하고 매 프레임 같은 실패를
	// 다시 수행하지 않는다.
	map<string, string> m_EffectResourceFailures;
	uint64_t m_iEffectCacheGeneration = 0u;
	set<string> m_QueuedV1Effects;
	uint64_t m_iV1CatalogRevision = 0u;
	TARGETED_COMBAT_VISUALS m_TargetedCombatVisuals;
	// 서버가 발급한 전투 객체 ID로 그 대상 연출의 시계와 세션을 찾는다. 원형이 같아도 서로 다른 투사체는 별도 시간에
	// 끝낼 수 있다.
	map<LostArk::Shared::COMBAT_OBJECT_ID, TARGETED_COMBAT_SESSION> m_TargetedCombatSessions;
	map<string, PRODUCT_PATTERN> m_FearPresentations;
	SESSION m_FearSession;
	string m_strCompletedFearKey;
	map<string, PRODUCT_PATTERN> m_Product;
	// 제품의 묶음 ID로 멤버가 속한 제품 정의를 직접 찾는다. 실행 중인 프리뷰 멤버 목록과 분리해 여러 실행이 같은
	// 정의를 참조한다.
	map<string, PRODUCT_BUNDLE> m_ProductBundles;
	SESSION m_ProductBundleSession;
	uint32_t m_iProductSourceRevision = 0u;
	LostArk::Shared::GameplayDataRevision m_ProductDraftRowsRevision{};
	// KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Prepare_AdmittedRun에서 지역 선언에 쓰는 형식이다.
	struct PRODUCT_RUN_PREPARATION final
	{
		// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Prepare_AdmittedRun
		// 실행 epoch·고정 source revision·초안 행 revision이 같은 재생 대상인지 대조한다.
		bool Matches(const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE& run) const
		{
			return runEpoch == run.iRunEpoch && sourceRevision == run.iPinnedSourceRevision &&
				   rowsRevision == run.DraftRowsRevision;
		}
		uint32_t runEpoch = 0u, sourceRevision = 0u;
		LostArk::Shared::GameplayDataRevision rowsRevision{};
		bool ready = false;
		string failureStatus;
	};
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ProductSessions
	bool Prepare_AdmittedRun(const LostArk::Shared::S2C_KOUKUSAYDON_BUNDLE_STATE& run);
	PRODUCT_RUN_PREPARATION m_ProductRunPreparation;
	set<string> m_MissingProductPatterns;
	// 잔상을 요청한 보스는 엔티티 ID로 찾되 약한 참조로 둔다. 잔상 표시 상태가 이미 철수한 복제 배우의 수명을 연장하지
	// 않는다.
	map<uint32_t, weak_ptr<CKoukuSaydon>> m_CounterAfterimageOwners;
	// 보스 엔티티 ID마다 현재 패턴의 연출 세션이 하나 있다. 같은 원형으로 등장한 다른 보스라도 조명·효과·사운드의 진행
	// 상태는 독립적이다.
	map<uint32_t, SESSION> m_BossSessions;
	map<uint32_t, SESSION> m_ChildBossSessions;
	map<uint32_t, SESSION> m_MarioEntrySessions;
	map<uint32_t, CARD> m_Cards;
	map<uint32_t, DICE_BIND_VISUAL> m_DiceBindVisuals;
	map<uint32_t, MARIO_MARK> m_MarioMarks;
	map<uint32_t, CARD> m_MazeExits;
	map<uint32_t, CARD> m_MazePlayerMarks;
	map<uint32_t, CARD> m_MazeTargetMarks;
	// 빙고 칸 표식의 시퀀스 플레이어를 소유하고 인스턴스 ID, 적색 표시 여부와 재시도 상태를 함께 기록한다.
	struct BINGO_MARK final
	{
		unique_ptr<CWorldSequencePlayer> player;
		string instanceId;
		bool red = false;
		CARD_MAZE_MARK_RETRY retry;
	};
	// Each Server-painted cell plays the same saved Object motions at its own pivot.
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Update_BingoMarks(float dt);
	// 빙고 표시를 보드상의 칸 키로 찾는다. 프레임마다 보드가 다시 오더라도 같은 칸의 표시 상태를 새 인스턴스로 만들지
	// 않고 이어 간다.
	map<int32_t, BINGO_MARK> m_BingoMarks;
	shared_ptr<const CWorldSequenceDocument> m_BingoWorldDocument;
	/* Keyed by the Server's bomb slot, so a mark turning into a planted
    bomb replaces the same entry instead of leaving two on screen. */
	// 빙고 폭탄 표식의 시퀀스 플레이어를 소유한다. 운반자 엔티티 ID와 재시도 상태를 함께 보관한다.
	struct BINGO_BOMB_MARK final
	{
		unique_ptr<CWorldSequencePlayer> player;
		uint32_t carrierId = 0u;
		CARD_MAZE_MARK_RETRY retry;
	};
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update
	void Update_BingoBombs(float dt, const vector<KOUKU_CARD_PRESENTATION_VIEW>& players);
	// 폭탄 표시는 슬롯 번호별로 두고 그 안에서 운반자 엔티티 ID를 다시 확인한다. 같은 슬롯에 새 운반자가 오면 이전
	// 효과 상태를 비운다.
	map<int32_t, BINGO_BOMB_MARK> m_BingoBombs;
	shared_ptr<const CWorldSequenceDocument> m_BingoBombWorldDocument;
	map<string, bool> m_ColliderDebugOverrides;
	uint64_t m_iColliderAuthoringGeneration = UINT64_MAX;
	bool m_bProductLoaded = false, m_bProductAttempted = false;
	string m_strScenePrevious, m_strSceneOwner, m_strSceneApplied;
	bool m_bSceneUsed = false, m_bCameraUsed = false;
	SESSION m_PreviewSession;
	string m_PreviewBundleId;
	// 묶음의 각 멤버는 별도 시계·배우·세션을 갖는다. 전체 샘플과 정지 때 이 목록을 순회하므로 한 멤버가 끝나도 다른
	// 멤버의 재생 시각은 남는다.
	vector<BUNDLE_PREVIEW_MEMBER> m_BundlePreviewMembers;
	KOUKU_SAYDON_COMPOSITION_DOCUMENT m_PreviewDocument;
	KOUKU_SAYDON_COMPOSITION_PATTERN m_PreviewPattern;
	float4x4_t m_PreviewPivot{};
	weak_ptr<Engine::CModel> m_PreviewModel;
	string m_strCompletedPreviewPatternId;
	string m_strFailedPreviewPatternId, m_strFailedPreviewStatus;
	bool m_bOwnPreviewClock = false, m_bPreviewPlaying = false, m_bPreviewPaused = false;
	bool m_bPreviewClockAwaitingFirstUpdate = false;
	bool m_bPreviewPreparationQueued = false;
	vector<string> m_PreviewPreparationTargets;
	bool m_bPreviewCaptureClockHeld = false;
	bool m_bPreviewCaptureBoundarySampled = false, m_bPreviewCaptureAllowed = true;
	uint32_t m_iPreviewCaptureResumeMs = 0u, m_iPreviewCaptureBoundaryMs = 0u;
	uint32_t m_iPreviewCaptureWaitFrames = 0u;
	bool m_bPreviewPivotReady = false;
	bool m_bColliderResourcePreview = false;
	bool m_bModelReferencePreview = false;
	bool m_bBundleWorldExternal = false;
	uint64_t m_iPreviewGeneration = 0u;
	double m_fPreviewClockMs = 0;
	bool m_bServerSequenceClock = false;
	uint32_t m_iPreviewDurationMs = 0;
	string m_strStatus;

};
NS_END
