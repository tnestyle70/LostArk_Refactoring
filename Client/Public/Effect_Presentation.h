#pragma once

// V1 이펙트의 사전 준비, 소유자·월드 배치와 재생 수명을 제어하는 공용 요청·핸들·서비스를 선언한다.

#include "Loading_CharacterEffectCue.h"
#include "Client_Defines.h"
#include "Loading_EffectCatalog.h"
#include "Effect_DocumentRenderer.h"
#include "Effect_OccurrenceTuning.h"
#include "Loading_EffectQueue.h"
#include "Effect_ReconstructedExecution.h"
#include "ValtanPatternEffectCueDocument.h"

NS_BEGIN(EffectPresentationPrivate)
struct ACTIVE_EFFECT;
struct PENDING_EFFECT_SPAWN;
struct EFFECT_OWNER_VIEW;
struct PRODUCT_CAMERA_CACHE_ENTRY;
struct PRODUCT_PREPARATION_STATE;
struct PRODUCT_TARGET_RECEIPT_COMMIT;
NS_END

NS_BEGIN(Client)

class CCharacter;
class CCamera_Free;
class CEffectLoadPreparationJob;
struct EFFECT_LOAD_JOB_RESULT;
struct EFFECT_PRODUCT_CAMERA_PREPARATION;
struct EFFECT_WORLD_PREVIEW_TARGET;
class CEffectObject;
class CEffectScreenOverlayPresentation;
class CActorObject;
class CValtan;

/* Optional pending-only admission lifetime. The producer releases its token
   when the authoritative action is superseded; active effects keep their tails. */
// Character.cpp의 CCharacter::Apply_NetworkAction에서 참조하는 자료형이다.
struct EFFECT_PENDING_SPAWN_ADMISSION final
{
};

// Character.cpp의 CCharacter::Update_EffectCues에서 지역 선언에 쓰고, Effect_Presentation.cpp의 CEffectPresentationService::Spawn에서 매개변수로 받는다.
struct EFFECT_SPAWN_DESC final
{
	string strEffectAssetId;
	string strElementId;
	weak_ptr<CCharacter> pOwner;
	optional<weak_ptr<const EFFECT_PENDING_SPAWN_ADMISSION>> PendingAdmission;
	weak_ptr<CValtan> pBossOwner;
	/* A level-owned world-root spawn whose follow anchors read this NPC's body
	   model. The NPC is never the budget/lifetime owner. */
	weak_ptr<CActorObject> pActorAnchorOwner;
	string strAnchorSlotId = "root";
	EFFECT_TRANSFORM_DESC LocalTransform{};
	EFFECT_FOLLOW_POLICY eFollowPolicy = EFFECT_FOLLOW_POLICY::FOLLOW;
	VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
	float3_t vWorldScale{1.f, 1.f, 1.f};
	EFFECT_ORIENTATION_POLICY eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ANCHOR;
	/* Valid only for ACTION_FACING and captured with iActionStartTick from the
	   same authoritative Player snapshot. */
	bool_t bHasActionFacingYaw = false;
	f32_t fActionFacingYawDegrees = 0.f;
	EFFECT_STOP_POLICY eStopPolicy = EFFECT_STOP_POLICY::NATURAL;
	// A trimmed independent Valtan cue keeps its finite clock across Stage changes.
	bool_t bPreserveBossActionTail = false;
	uint32_t iCueDurationMs = 0u;
	uint32_t iActionStartTick = 0u;
	uint32_t iCueStartMs = 0u;
	string strOccurrenceId;
	f32_t fPlaybackRate = 1.f;
	f32_t fInitialSampleTimeSeconds = 0.f;
	// Dedicated world-root entry points are the only callers that set these.
	// The boss owner remains the budget/lifetime owner; this matrix is the
	// independent network world anchor.
	bool_t bUseWorldRoot = false;
	uint64_t iWorldRootHandle = 0u;
	float4x4_t WorldRoot{};
	/* Set only by Spawn_LevelPlacement.  It is a real level-lifetime owner,
	   not a null/fake Character or Boss weak pointer. */
	bool_t bLevelOwned = false;
	uint32_t iLevelOwnerIndex = ETOUI(LEVEL::END);
	bool_t bExternallySampled = false;
	// Local boss preview only: source age = pattern timeline * playback rate + offset.
	f64_t fLocalBossPreviewClockOffsetSeconds = 0.0;
	// A real boss/level world-root or mounted Character sustains only source EmitterLoops=0.
	bool_t bOwnerSustainedSourceLoops = false;
	// LEVEL_ACTIVE ambient only: bounded static visual state pauses outside the camera.
	bool_t bAllowOffscreenPause = false;
	// External occurrence end for source loops and Lifetime=0 bursts; zero keeps authored timing.
	f32_t fSourceLoopEndSeconds = 0.f;
	// The owning Object supplies the model and every model-cue bone anchor.
	bool_t bExternalModelCueAnchors = false;
	/* Character-owned vehicle skill cue: source bones and the presentation root
	   come from the Character's vehicle part model, never its body. */
	bool_t bVehicleModelAnchors = false;
	// External occurrence end age; zero retains the authored screen-post duration.
	f32_t fExternalPlaybackEndSeconds = 0.f;
	// Set by external world-root sampling; shares the existing playback history path.
	EFFECT_FIXED_STEP_TRANSFORM_PROVIDER ExternalTransformProvider;
	// Current root can move while the simulation clock is held on a plateau.
	optional<float4x4_t> ExternalPresentationRoot;
	optional<float4x4_t> ExternalPresentationPostTransform;
	optional<vector<EFFECT_PARAMETER_INPUT>> ExternalPresentationParameters;
	string strLevelPlacementId;
	// Prepared by the authoring service and consumed only by external level clocks.
	shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET> pAuthoringPreview;
};

// ClickMoveEffect.cpp의 CClickMoveEffect::Spawn_Marker에서 지역 선언에 쓰고, Effect_Presentation.cpp의 CEffectPresentationService::Seek_WorldRoot에서 매개변수로 받는다.
struct EFFECT_WORLD_ROOT_HANDLE final
{
	// 대표 호출 위치 · ClickMoveEffect.cpp의 CClickMoveEffect::Update_Late
	// 0u 값이 iValue와 다른지 확인한다.
	bool_t Is_Valid() const
	{
		return 0u != iValue;
	}
	uint64_t iValue = 0u;
};

// Valtan.cpp의 CValtan::Apply_CombatObjectPresentationEvent에서 지역 선언에 쓰고, Effect_Presentation.cpp의 CEffectPresentationService::Spawn_WorldRoot에서 매개변수로 받는다.
struct EFFECT_WORLD_ROOT_SPAWN_DESC final
{
	string strEffectAssetId;
	weak_ptr<CValtan> pBossBudgetAndLifetimeOwner;
	float4x4_t RootWorld{};
	string strOccurrenceId;
	uint32_t iSpawnTick = 0u;
	f32_t fInitialSampleTimeSeconds = 0.f;
};

// ClickMoveEffect.cpp의 CClickMoveEffect::Play에서 지역 선언에 쓰고, Effect_Presentation.cpp의 CEffectPresentationService::Spawn_LevelPlacement에서 매개변수로 받는다.
struct EFFECT_LEVEL_PLACEMENT_SPAWN_DESC final
{
	uint32_t iLevelIndex = ETOUI(LEVEL::END);
	string strPlacementId;
	string strEffectAssetId;
	string strElementId;
	float4x4_t RootWorld{};
	uint32_t iSpawnTick = 0u;
	f32_t fInitialSampleTimeSeconds = 0.f;
	bool_t bExternallySampled = false;
	// Native infinite emitters advance naturally until the level releases the handle.
	bool_t bOwnerSustainedSourceLoops = false;
	// LEVEL_ACTIVE ambient only: bounded static visual state pauses outside the camera.
	bool_t bAllowOffscreenPause = false;
	// External occurrence end for native infinite source emitters; zero keeps authored timing.
	f32_t fSourceLoopEndSeconds = 0.f;
	// The owning Object supplies the model and every model-cue bone anchor.
	bool_t bExternalModelCueAnchors = false;
	// Source socket follow anchors read this NPC's body model each frame.
	weak_ptr<CActorObject> pAnchorOwner;
	shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET> pAuthoringPreview;
};

// Effect_Presentation.cpp의 Resolve_SourceAnchors에서 지역 선언에 쓰고, CEffectPresentationService::Build_SourceBoneAnchorWorld에서 매개변수로 받는다.
struct EFFECT_SOURCE_BONE_ANCHOR_BUILD_DESC final
{
	float4x4_t RawBone{};
	float4x4_t OwnerWorld{};
};

/* Conservative admission cost computed once from an immutable prepared
	Document.  These are capacity/upper-bound units, not a claim about the exact
	GPU work of a particular frame. */
// Effect_Presentation.cpp의 CEffectPresentationService::Spawn에서 지역 선언에 쓰고, Add_BudgetCost에서 매개변수로 받는다.
struct EFFECT_SCENE_BUDGET_COST final
{
	// EFFECT_SCENE_BUDGET_COST의 iEffects·iParticles 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const EFFECT_SCENE_BUDGET_COST&) const = default;
	uint64_t iEffects = 0u;
	uint64_t iParticles = 0u;
	uint64_t iMeshParticles = 0u;
	uint64_t iTrailPoints = 0u;
	uint64_t iAfterImages = 0u;
	uint64_t iLights = 0u;
	uint64_t iScreenPosts = 0u;
	uint64_t iScreenOverlays = 0u;
	uint64_t iEstimatedDrawSubmissions = 0u;
};

/* Immutable Loader-worker candidate for one Product target.  Catalog parsing,
   overlay resource validation, budget/duration derivation and D3D11
   device-object creation finish before this object crosses to the owner thread.
   Nothing in this bundle is globally published until the owner commits it. */
// Loading_Effect.cpp의 CLoading_Effect::PREPARATION_WINDOW::Prepare_Target에서 참조하는 자료형이다.
struct EFFECT_PRODUCT_LOADING_TARGET_STAGE final
{
	shared_ptr<const EFFECT_PRODUCT_LOAD_STAGE_RESULT> pCatalogStage;
	shared_ptr<CEffectDocumentRenderer::PRODUCT_TARGET_STAGE> pRendererStage;
	EFFECT_SCENE_BUDGET_COST BudgetCost;
	f32_t fPlaybackDurationSeconds = 0.f;
	shared_ptr<const CEffectScreenOverlayPresentation> pScreenOverlayTemplate;
	// Optional camera parsing also finishes on the preparation worker.
	bool_t bCameraReceiptValid = false;
	shared_ptr<const EFFECT_PRODUCT_CAMERA_PREPARATION> pCameraPreparation;
};

// Effect_Presentation.cpp의 CEffectPresentationService::Get_SceneBudgetProbe에서 지역 선언에 쓰는 형식이다.
struct EFFECT_SCENE_BUDGET_PROBE final
{
	EFFECT_SCENE_BUDGET_COST Active;
	EFFECT_SCENE_BUDGET_COST Pending;
	uint64_t iRejectedSpawnCount = 0u;
};

// Effect_Presentation.cpp의 CEffectPresentationService::Stop_BossAction에서 지역 선언에 쓰는 형식이다.
struct EFFECT_BOSS_ACTION_STOP_RESULT final
{
	// EFFECT_BOSS_ACTION_STOP_RESULT의 iPendingStopped·iActiveStopped 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const EFFECT_BOSS_ACTION_STOP_RESULT&) const = default;
	uint64_t iPendingStopped = 0u;
	uint64_t iActiveStopped = 0u;
	uint64_t iActiveRetainedNatural = 0u;
};

/* Opaque process-local identities for the one immutable Artist F Core33 cache.
   The Tool and authoritative gameplay paths publish successful consumption
   receipts so an executable harness can prove that neither path rebuilt or
   substituted the document/prepared-resource pair. */
// Effect_Presentation.cpp의 Resolve_Artist31470Cache에서 지역 선언에 쓰고, Attach_Artist31470CoreCache에서 매개변수로 받는다.
struct EFFECT_ARTIST_31470_CACHE_IDENTITY final
{
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	// 세대·카탈로그 리비전·준비 및 문서 식별자가 기록됐는지 확인한다. CORE_RENDERERS 범위에서 문서 요소 35개와 가시 요소 33개가 맞아야 승인한다.
	bool_t Is_ExactCoreScope() const
	{
		return iGeneration != 0u && iCatalogRevision != 0u && iPreparationIdentity != 0u && iDocumentIdentity != 0u &&
			   iPreparedDocumentIdentity != 0u && eVisualScope == EFFECT_RECONSTRUCTED_VISUAL_SCOPE::CORE_RENDERERS &&
			   iDocumentElementCount == 35u && iVisibleElementCount == 33u;
	}

	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview (Other에 CacheProbe.LastToolPreviewConsumption 전달)
	// iGeneration, iCatalogRevision, iPreparationIdentity, iDocumentIdentity 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
	bool_t Matches(const EFFECT_ARTIST_31470_CACHE_IDENTITY& Other) const
	{
		return iGeneration == Other.iGeneration && iCatalogRevision == Other.iCatalogRevision &&
			   iPreparationIdentity == Other.iPreparationIdentity && iDocumentIdentity == Other.iDocumentIdentity &&
			   iPreparedDocumentIdentity == Other.iPreparedDocumentIdentity && eVisualScope == Other.eVisualScope &&
			   iDocumentElementCount == Other.iDocumentElementCount &&
			   iVisibleElementCount == Other.iVisibleElementCount;
	}
	uint64_t iGeneration = 0u;
	uint64_t iCatalogRevision = 0u;
	uintptr_t iPreparationIdentity = 0u;
	uintptr_t iDocumentIdentity = 0u;
	uintptr_t iPreparedDocumentIdentity = 0u;
	EFFECT_RECONSTRUCTED_VISUAL_SCOPE eVisualScope = EFFECT_RECONSTRUCTED_VISUAL_SCOPE::END;
	uint32_t iDocumentElementCount = 0u;
	uint32_t iVisibleElementCount = 0u;
};

// Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview에서 지역 선언에 쓰고, Effect_Presentation.cpp의 CEffectPresentationService::Get_ReconstructedArtist31470CacheProbe에서 매개변수로 받는다.
struct EFFECT_ARTIST_31470_CACHE_PROBE final
{
	EFFECT_ARTIST_31470_CACHE_IDENTITY Current;
	EFFECT_ARTIST_31470_CACHE_IDENTITY LastToolPreviewConsumption;
	EFFECT_ARTIST_31470_CACHE_IDENTITY LastGameplayConsumption;
	uint64_t iToolPreviewConsumeCount = 0u;
	uint64_t iGameplayConsumeCount = 0u;
};

// Effect_Presentation.cpp의 CEffectPresentationService::Get_ReconstructedOccurrenceInfo에서 지역 선언에 쓰는 형식이다.
struct EFFECT_RECONSTRUCTED_OCCURRENCE_INFO final
{
	string strEffectAssetId;
	string strOccurrenceId;
	string strSourceOccurrenceRowSha256;
	string strSourceElementId;
	string strSourceEmitterPath;
	EFFECT_RUNTIME_RENDERER_KIND eRenderer = EFFECT_RUNTIME_RENDERER_KIND::SPRITE_PARTICLE;
	EFFECT_OCCURRENCE_LOCAL_TRANSFORM SourceLocalTransform;
	EFFECT_OCCURRENCE_LOCAL_TRANSFORM EffectiveLocalTransform;
};

class CEffectPresentationService final
{
public:
	// 재생 요청은 갱신이 끝난 뒤 레이어에 추가한다.

	// 대표 호출 위치 · Character.cpp의 CCharacter::Update_EffectCues
	static bool_t Spawn(const EFFECT_SPAWN_DESC& Desc, string& strOutStatus);

	/* Product cue requests can originate while Object Manager is iterating its
	   layer map.  Commit them only after Update_Engine finishes. */
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	static void Commit_PendingSpawns();
	/* Commits only the listed pending world-root spawns.  This is used by a
	   staged aggregate admission probe and deliberately leaves every unrelated
	   gameplay request queued for the normal post-update commit seam. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_AnchorMarker
	static void Commit_PendingWorldRootSpawns(const vector<EFFECT_WORLD_ROOT_HANDLE>& Handles);

	// 카메라와 부착 위치를 갱신한 뒤 종료된 재생을 제거한다.

	// 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_Late
	static void Set_FrameCamera(const shared_ptr<CCamera_Free>& camera);
	// 대표 호출 위치 · Character.cpp의 CCharacter::Update_CameraShakeCues
	static bool_t Is_CameraPresentationOwner(const CCharacter* character);
	// Called before follow-anchor sampling and particle advancement on the same frame.
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	static void Prepare_FrameCamera(f32_t timeDelta);

	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	static void Update(f32_t fTimeDelta);
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	static void Synchronize_FollowAnchors();
	// 대표 호출 위치 · ClientReplication_WaterGun.cpp의 CClientReplication::Apply_WaterGunSpeed (occurrenceId에 found->second.occurrence 전달)
	static void Stop_CharacterOccurrence(const shared_ptr<CCharacter>& owner, const string& occurrenceId);
	static void Stop_Owner(const shared_ptr<CCharacter>& pOwner);
	// 대표 호출 위치 · Character.cpp의 CCharacter::Update_ShipWakeGate
	static void Stop_VehicleOwner(const shared_ptr<CCharacter>& pOwner);

	/* A replicated boss stage owns every queued cue and every active cue created
	   from its non-zero actionStartTick.  Stage replacement cancels queued work
	   and active CUE_END work; an already-active NATURAL cue keeps updating until
	   its document finishes.  Stop_BossOwner remains the unconditional death,
	   despawn and level-teardown boundary. A Server interruption can explicitly
	   retire preserved CUE_END tails without affecting unrelated actions. */
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Apply_NetworkState
	static EFFECT_BOSS_ACTION_STOP_RESULT Stop_BossAction(
		const shared_ptr<CValtan>& pOwner, uint32_t iActionStartTick, bool_t bStopPreservedTails = false);
	/* The local composition owns every cue clock, including retained NATURAL
	   tails. Repeated timeline samples hold both queued and active effects.
	   Explicit seek reconstruction must bypass the real-time catch-up budget. */
	// 호출 위치 · Valtan.cpp의 CValtan::Apply_LocalPatternPresentationSample
	static void Sample_LocalBossPreview(
		const shared_ptr<CValtan>& pOwner, f32_t fTimelineSeconds, bool_t bRebuildEffectHistory = false);
	// Tool-only, outside ObjectManager iteration: prepare this sampled owner for
	// the next Update_Late without committing unrelated Product spawn requests.
	// 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Apply_ValtanPatternMasterPose
	static void Commit_LocalBossPreviewSpawns(const shared_ptr<CValtan>& pOwner);
	// Finite Pattern tails retain their clock while a source cinematic owns the screen.
	// 호출 위치 · Valtan.cpp의 CValtan::Set_CinematicPresentationSuppressed
	static void Set_BossCinematicSuppressed(const shared_ptr<CValtan>& pOwner, bool_t suppressed);
	// Source cinematics hide local authored cues without discarding their clocks.
	// 호출 위치 · Valtan.cpp의 CValtan::Set_CinematicPresentationSuppressed
	static void Set_LocalBossPreviewCinematicSuppressed(const shared_ptr<CValtan>& pOwner, bool_t suppressed);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Clear_ValtanGhostPresentationPool (pOwner에 Slot.pValtan 전달)
	static void Stop_BossOwner(const shared_ptr<CValtan>& pOwner);

	// 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Apply_LevelRequest
	static void Clear_Level(uint32_t iLevelIndex);
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	static void Clear_All();
	/* Requires Clear_All while ObjectManager is alive and a quiescent Loading
	   worker.  This function releases only process-global prepared/cache state. */
	// 호출 위치 · MainApp.cpp의 CMainApp::Free
	static void Release_PreparedResources();
	static const string& Get_Status();

public:
	// 로딩 단계에서 문서와 리소스를 준비하고 실행 중인 세대와 교체한다.

	// 호출 위치 · Character.cpp의 CCharacter::Load_EffectCues
	static bool_t Queue_ProductCues(const vector<ANIMATION_EFFECT_CUE>& Cues, string& strOutStatus);
	// 대표 호출 위치 · Loading_EffectTargets.cpp의 CLevel_Loading::Advance_TargetEffectPreparation
	static bool_t Queue_ProductCues_Priority(
		const vector<ANIMATION_EFFECT_CUE>& Cues, vector<string>& OutEffectAssetIds, string& strOutStatus);
	/* Boss and other action-qualified presentation contracts are not clip cue
	   documents.  This typed target-only entry point reuses the same priority
	   preparation queue without fabricating animation clip ownership. */
	// 대표 호출 위치 · Level_KoukuSaydonArena.cpp의 CLevel_KoukuSaydonArena::Prepare_CardMazeResources (EffectAssetIds에 staged.v1 전달)
	static bool_t Queue_ProductTargets_Priority(
		const vector<string>& EffectAssetIds, vector<string>& OutEffectAssetIds, string& strOutStatus);
	// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Begin_WorkbenchFrame (EffectAssetIds에 pending.effectIds 전달)
	static EFFECT_PRODUCT_PREWARM_TARGET_PROBE Get_ProductCuePreparationProbe(const vector<string>& EffectAssetIds);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Start_OccurrenceEffectV1 (EffectAssetId에 resource.strAssetId 전달)
	static string Get_ProductCuePreparationFailure(const string& EffectAssetId);
	// 대표 호출 위치 · Loading_EffectTargets.cpp의 CLevel_Loading::Advance_TargetEffectPreparation
	static bool_t Begin_LoadingProductCuePreparation(
		const shared_ptr<CEffectLoadPreparationJob>& pJob,
		uint64_t iJobEpoch,
		const vector<string>& EffectAssetIds,
		string& strOutStatus);
	// 워커의 임시 결과에 재생 정보만 채운다. 카탈로그와 렌더러의 공개는 메인 스레드가 담당한다.
	static bool_t Prepare_ProductMetadata(
		ComPtr<ID3D11Device> pDevice,
		const EFFECT_PRODUCT_LOAD_STAGE_REQUEST& Request,
		EFFECT_PRODUCT_LOADING_TARGET_STAGE& Target,
		string& strOutStatus);
	/* Main-thread non-blocking result consumer.  It commits at most one staged
	   worker result and never waits for the Loader producer. */
	// 대표 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Update_LoadProgress
	static void Advance_LoadingProductCuePreparation(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const shared_ptr<CEffectLoadPreparationJob>& pJob,
		uint64_t iJobEpoch);
	// 대표 호출 위치 · Level_Loading.cpp의 CLevel_Loading::~CLevel_Loading
	static void Cancel_LoadingProductCuePreparation(
		const shared_ptr<CEffectLoadPreparationJob>& pJob, uint64_t iJobEpoch);
	/* Natural late-join scheduling consults only metadata committed with the
	   prepared Product target.  It never loads or stages an Effect from a boss
	   snapshot callback. */
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Update_DefaultParticles (strEffectAssetId에 particle.effectAssetId 전달)
	static bool_t Try_Get_PreparedProductDurationSeconds(const string& strEffectAssetId, f32_t& fOutDurationSeconds);
	/* Called once from the main thread.  It consumes at most one queued
	   document and performs no work on the registration frame. */
	// A bounded staging window and ordered ACK serve Loading and in-level preparation.
	// 대표 호출 위치 · Level_Loading.cpp의 CLevel_Loading::Initialize
	static uint64_t Allocate_ProductPreparationEpoch();
	// Main-thread poll: cancels runtime staging and yields until worker cleanup finishes.
	// 호출 위치 · Loading_EffectTargets.cpp의 CLevel_Loading::Advance_TargetEffectPreparation
	static bool_t Drain_RuntimePreparationForLoading();
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	static void Advance_ProductCuePreparation(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	/* Commits one already-staged catalog candidate into the Product GPU cache.
	   The catalog revision and every unrelated prepared target remain unchanged.
	   Active occurrences retain their old shared resources; the candidate and
	   its budget/duration receipts are used by subsequent spawns only. */
	// 대표 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Try_RegisterSavedEffectForPattern
	// pDocument의 strEffectAssetId 값을 입력으로 사용한다.
	static bool_t Replace_ProductPreparedTarget(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint64_t iCatalogRevision,
		const string& strEffectAssetId,
		shared_ptr<const EFFECT_DOCUMENT_DESC> pDocument,
		shared_ptr<const EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProgramProjection,
		string& strOutStatus);
	/* Save-time Debug transaction for exactly one direct-authored Effect.  The
	   catalog stages and commits the new immutable document at the same runtime
	   revision, then the renderer/queue/budget/duration selected-target caches are
	   replaced.  Any preparation failure restores the old catalog pointers and
	   leaves the old prepared target available. */
	// 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument
	static bool_t Reload_SelectedProductEffect(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const string& strEffectAssetId,
		const std::filesystem::path& AuthoredPath,
		string& strOutStatus);
	// Explicit camera-only Publish. Stages the current canonical recovery
	// sequence before replacing this Effect's Client camera cache.
	// 호출 위치 · EffectAuthoringSequencer_Camera.cpp의 CEffectAuthoringSequencer::Render_RecoveryCameraTool
	static bool_t Reload_ProductCamera(const string& effectAssetId, string& status);
	static bool_t Reprepare_ProductTargets(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const vector<string>& AdditionalEffectAssetIds,
		string& strOutStatus);

public:
	// 장면 예산과 본 부착 좌표를 계산한다.

	// 대표 호출 위치 · Effect_Presentation.cpp의 Prepare_ProductTarget (OutCost에 Result.BudgetCost 전달)
	static bool_t Estimate_DocumentBudget(
		const EFFECT_DOCUMENT_DESC& Document, EFFECT_SCENE_BUDGET_COST& OutCost, string& strOutStatus);
	static EFFECT_SCENE_BUDGET_PROBE Get_SceneBudgetProbe();
	// Only measured document/anchor contracts may remove the source import basis scale.
	// 대표 호출 위치 · Effect_Tool_Editing.cpp의 EffectToolDetail::Create_IndependentElementGroup
	static bool_t Requires_SourceBoneImportScaleNormalization(
		const string& strEffectAssetId, const string& strRuntimeAnchorSlotId = {});
	// 대표 호출 위치 · Effect_Presentation.cpp의 Resolve_SourceAnchors
	static bool_t Build_SourceBoneAnchorWorld(const EFFECT_SOURCE_BONE_ANCHOR_BUILD_DESC& Desc, float4x4_t& OutWorld);
	/* Effect Tool and product runtime must use the same owner-basis replacement
	   for Valtan cue-v3 scale policies.  These helpers validate the sampled
	   owner transform and never mutate it on failure. */
	// 대표 호출 위치 · Effect_Tool_TransformHistory.cpp의 CEffect_Tool::Build_ValtanBossPatternTransformSample (WorldScale에 Cue.vWorldScale 전달)
	// Try_BuildCueScalePolicyAnchor에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Build_CueScalePolicyAnchor(
		VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy,
		const float3_t& WorldScale,
		const float4x4_t& SampledOwnerAnchor,
		float4x4_t& OutAnchor);
	// 대표 호출 위치 · Effect_Tool_Playback.cpp의 CEffect_Tool::Resolve_PreviewRoot (WorldScale에 Cue.vWorldScale 전달)
	// Try_ComposeCueScalePolicyRoot에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	static bool_t Build_CueScalePolicyRoot(
		const EFFECT_TRANSFORM_DESC& LocalTransform,
		VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy,
		const float3_t& WorldScale,
		const float4x4_t& SampledOwnerAnchor,
		float4x4_t& OutRoot);

public:
	// 월드와 시퀀서는 핸들을 통해 같은 재생 객체의 시간을 제어한다.

	// 대표 호출 위치 · Valtan.cpp의 CValtan::Apply_CombatObjectPresentationEvent
	static bool_t Spawn_WorldRoot(
		const EFFECT_WORLD_ROOT_SPAWN_DESC& Desc, EFFECT_WORLD_ROOT_HANDLE& OutHandle, string& strOutStatus);
	// RootWorld already includes the cue local transform and scale policy.
	// Preserve the cue clock/stop policy while allocating through the same path.
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Update_DefaultParticles
	static bool_t Spawn_WorldRoot(
		const EFFECT_SPAWN_DESC& CueDesc,
		const float4x4_t& RootWorld,
		EFFECT_WORLD_ROOT_HANDLE& OutHandle,
		string& strOutStatus);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Submit_TriggerMarkers (OutHandle에 marker.handle 전달)
	static bool_t Spawn_LevelPlacement(
		const EFFECT_LEVEL_PLACEMENT_SPAWN_DESC& Desc, EFFECT_WORLD_ROOT_HANDLE& OutHandle, string& strOutStatus);
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Preview_EffectDocument
	static bool_t Prepare_WorldPreviewTarget(
		ComPtr<ID3D11Device> device,
		ComPtr<ID3D11DeviceContext> context,
		const EFFECT_DOCUMENT_DESC& document,
		shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>& target,
		string& status,
		const vector<string>* drawElementIds = nullptr);
	// Null target restores the current catalog snapshot. All handles stage first.
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Commit_EffectPreviews
	static bool_t Replace_WorldRootPreviews(
		const vector<pair<EFFECT_WORLD_ROOT_HANDLE, shared_ptr<const EFFECT_WORLD_PREVIEW_TARGET>>>& replacements,
		string& status);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Update_OccurrencePlayback (RootWorld에 row.pivot 전달)
	// Handle의 iValue 값을 입력으로 사용한다.
	static bool_t Update_WorldRoot(EFFECT_WORLD_ROOT_HANDLE Handle, const float4x4_t& RootWorld);
	// External cinematic clocks can extend an admitted source playback window
	// without restarting its particles at a camera-loop boundary.
	// 호출 위치 · ClassSelectionPresentation.cpp의 CClassSelectionPresentation::Sample_Effects
	// Handle의 iValue 값을 입력으로 사용한다.
	static bool_t Set_WorldRootSourceLoopEndSeconds(
		EFFECT_WORLD_ROOT_HANDLE Handle, f32_t fEndSeconds, string& strOutStatus);
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Submit_TriggerMarkers (반환값을 sampled에 저장)
	// Handle의 iValue 값을 입력으로 사용한다.
	static bool_t Seek_WorldRoot(
		EFFECT_WORLD_ROOT_HANDLE Handle,
		f32_t fSampleTimeSeconds,
		const EFFECT_FIXED_STEP_TRANSFORM_PROVIDER& TransformProvider = {},
		bool_t bRebuildHistory = false,
		f32_t fPlaybackEndSeconds = 0.f,
		const float4x4_t* pPresentationRoot = nullptr,
		const vector<EFFECT_PARAMETER_INPUT>* pPresentationParameters = nullptr,
		const float4x4_t* pPresentationPostTransform = nullptr);
	// The owner calls once after the final camera, before rendering the world.
	// Level-owned external placements keep their objects while hidden; visible
	// samples commit before using the ordinary Effect rendergroup submission.
	// Conservative presentation-only sphere, queried after the final camera.
	// Invalid inputs retain visibility. No gameplay or lifetime is changed.
	// Final-camera phase; consumes each admitted ambient tick at most once.
	// 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Submit_World
	static void Submit_VisibleLevelPresentations();
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Submit_TriggerMarkers (recentlyVisible에 marker.active 전달)
	static bool_t Is_WorldPresentationVisible(const float3_t& center, f32_t radius, bool_t recentlyVisible);
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Submit_TriggerMarkers
	static HRESULT Submit_LevelPlacementSample(EFFECT_WORLD_ROOT_HANDLE Handle, bool_t visible);
	// Draw-only mask for current Level-owned external roots, including queued
	// spawns. It preserves the handle, authored visibility and sampled history.
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Commit_EffectPreviews
	// Handle의 iValue 값을 입력으로 사용한다.
	static bool_t Set_WorldRootInspectionVisible(EFFECT_WORLD_ROOT_HANDLE Handle, bool_t visible);
	// Completes only this external preview handle after its final WORLD sample.
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer_Occurrence.cpp의 CKoukuSaydonPresentationPlayer::Update_OccurrencePlayback
	static HRESULT Commit_WorldRootCaptureSample(EFFECT_WORLD_ROOT_HANDLE Handle);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Seek_Preview
	static void Set_ScreenPostCaptureAllowed(EFFECT_WORLD_ROOT_HANDLE Handle, bool_t allowed);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Resolve_PreviewCaptureClock (elementId에 element.strElementId 전달)
	static bool_t Has_CapturedScreenPost(EFFECT_WORLD_ROOT_HANDLE Handle, const string& elementId);
	// 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Resolve_PreviewCaptureClock (elementId에 element.strElementId 전달)
	static HRESULT Get_ScreenPostCaptureResult(EFFECT_WORLD_ROOT_HANDLE Handle, const string& elementId);
	// 대표 호출 위치 · ClickMoveEffect.cpp의 CClickMoveEffect::Play
	// Handle의 iValue 값을 입력으로 사용한다.
	static void Stop_WorldRoot(EFFECT_WORLD_ROOT_HANDLE Handle);

public:
	// 복원한 문서의 준비, 편집 미리보기와 재생

	static bool_t Prepare_ReconstructedRuntimeProgram(
		const string& strEffectAssetId,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& OutPreparation,
		string& strOutStatus);
	/* Debug/non-Product Artist F keeps its source runtime separate from Product
	   cue admission.  Preparation performs all document/resource work before an
	   authoritative action edge; Spawn only attaches the immutable result. */
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Acquire_ReconstructedArtist31470
	static bool_t Prepare_ReconstructedArtist31470(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, string& strOutStatus);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	static bool_t Acquire_ReconstructedArtist31470(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& OutPreparation,
		string& strOutStatus);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	static bool_t Stage_ReconstructedArtist31470Preview(
		const shared_ptr<CEffectObject>& pObject,
		const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pExpectedPreparation,
		string& strOutStatus);
	static bool_t Get_ReconstructedOccurrenceInfo(
		const string& strEffectAssetId,
		const string& strOccurrenceId,
		EFFECT_RECONSTRUCTED_OCCURRENCE_INFO& OutInfo,
		string& strOutStatus);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	static bool_t Stage_ReconstructedOccurrenceTuningPreview(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const shared_ptr<CEffectObject>& pObject,
		const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pExpectedPreparation,
		const EFFECT_OCCURRENCE_TUNING_DOCUMENT& Tuning,
		string& strOutStatus);
	// 대표 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	static bool_t Stage_ReconstructedSourceAuthoringOverlayPreview(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const shared_ptr<CEffectObject>& pObject,
		const shared_ptr<const EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pExpectedPreparation,
		const EFFECT_SOURCE_AUTHORING_OVERLAY_DOCUMENT& Overlay,
		string& strOutStatus);
	/* Details selection is independent from submission isolation. A restage
	   resets submission to ALL, so preserve the prior explicit All, carrier
	   Family, stable occurrence Solo, or canonical visual-family ElementSet
	   transactionally. */
	// 호출 위치 · CEffect_Tool::OCCURRENCE_PREVIEW::Restage (반환값을 Normalized에 저장)
	// 반환할 Normalized의 eFamily에 Previous.eFamily를 기록한다. strElementId에는 Previous.strElementId를 대응시킨다.
	static EFFECT_PREVIEW_SUBMISSION_ISOLATION Normalize_OccurrencePreviewIsolation(
		const EFFECT_PREVIEW_SUBMISSION_ISOLATION& Previous)
	{
		EFFECT_PREVIEW_SUBMISSION_ISOLATION Normalized;
		// 판단 1. EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::ALL 상태에서는 호출자에게 Normalized를 반환한다.
		if (Previous.eKind == EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::ALL)
		{
			return Normalized;
		}
		if (Previous.eKind == EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::FAMILY && Previous.strElementId.empty() &&
			Previous.ElementIds.empty() &&
			(Previous.eFamily == EFFECT_GPU_RENDER_FAMILY::MESH ||
			 Previous.eFamily == EFFECT_GPU_RENDER_FAMILY::SPRITE ||
			 Previous.eFamily == EFFECT_GPU_RENDER_FAMILY::DECAL ||
			 Previous.eFamily == EFFECT_GPU_RENDER_FAMILY::RIBBON))
		{
			Normalized.eKind = EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::FAMILY;
			Normalized.eFamily = Previous.eFamily;
			return Normalized;
		}
		if (Previous.eKind == EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::OCCURRENCE &&
			Previous.eFamily == EFFECT_GPU_RENDER_FAMILY::END && !Previous.strElementId.empty() &&
			Previous.ElementIds.empty())
		{
			Normalized.eKind = EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::OCCURRENCE;
			Normalized.strElementId = Previous.strElementId;
			return Normalized;
		}
		if (Previous.eKind == EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::ELEMENT_SET &&
			Previous.eFamily == EFFECT_GPU_RENDER_FAMILY::END && Previous.strElementId.empty() &&
			!Previous.ElementIds.empty())
		{
			Normalized.eKind = EFFECT_PREVIEW_SUBMISSION_ISOLATION_KIND::ELEMENT_SET;
			Normalized.ElementIds = Previous.ElementIds;
			return Normalized;
		}
		return Normalized;
	}

	static bool_t Spawn_ReconstructedArtist31470(const EFFECT_SPAWN_DESC& Desc, string& strOutStatus);
	// 호출 위치 · Effect_Tool_OccurrenceAuthoring.cpp의 CEffect_Tool::Try_StartArtist31470FullPreview
	static bool_t Get_ReconstructedArtist31470CacheProbe(
		EFFECT_ARTIST_31470_CACHE_PROBE& OutProbe, string& strOutStatus);

private:
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Commit_LocalBossPreviewSpawns
	static void Synchronize_FollowAnchors(const shared_ptr<CValtan>& pOnlyBossOwner);
	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Commit_PendingSpawns
	static bool_t Spawn_Immediate(const EFFECT_SPAWN_DESC& Desc, string& strOutStatus);

	// 등록 대기 중에는 요청만 소유한다. 생성에 성공한 객체만 활성 목록에서 매 프레임 갱신한다.
	struct EFFECT_SPAWN_FAILURE_DIAGNOSTIC;
	static EFFECT_SCENE_BUDGET_COST Current_ActiveBudget();
	static EFFECT_SCENE_BUDGET_COST Current_PendingBudget();
	static bool_t Validate_BudgetAccounting(
		const EffectPresentationPrivate::EFFECT_OWNER_VIEW& Owner,
		const EFFECT_SCENE_BUDGET_COST& Candidate,
		bool_t bIncludePending,
		string& strOutStatus);
	static void Retire_PreviousRecoveryCueBeforeAdmission(
		const EFFECT_SPAWN_DESC& Desc, const EffectPresentationPrivate::EFFECT_OWNER_VIEW& Owner);
	static void Remove_At(size_t iIndex);
	static void Prepare_ProductCamera(const string& effectId, uint64_t revision, bool force = false);
	static void Release_ProductCamera();
	static void Cancel_LoadingResult(
		const shared_ptr<CEffectLoadPreparationJob>& pJob,
		uint64_t iJobEpoch,
		EFFECT_LOAD_JOB_RESULT& WorkerResult,
		const string& Status);
	static bool_t Finish_LoadingBatch(
		CEffectLoadPreparationJob& Job, const EFFECT_LOAD_JOB_RESULT& Result, string& Error);
	static bool_t Skip_LoadingEffect(const EFFECT_LOAD_JOB_RESULT& Result, string& Status);
	static bool_t Register_LoadingResources(const EFFECT_PRODUCT_LOADING_TARGET_STAGE& Effect, string& Error);
	static bool_t Commit_LoadingEffect(const EFFECT_LOAD_JOB_RESULT& Result, string& Status);
	static bool_t Apply_LoadingResult(CEffectLoadPreparationJob& Job, EFFECT_LOAD_JOB_RESULT& Result, string& Status);
	static void Commit_ProductTargetReceipts(
		EffectPresentationPrivate::PRODUCT_TARGET_RECEIPT_COMMIT&& Commit) noexcept;
	static vector<EffectPresentationPrivate::ACTIVE_EFFECT> m_ActiveEffects;
	static vector<EffectPresentationPrivate::PENDING_EFFECT_SPAWN> m_PendingEffectSpawns;
	static uint64_t m_iNextWorldRootHandle;
	static uint64_t m_iSceneBudgetRejectedSpawnCount;

	// 프레임 카메라와 연출 대상은 외부 소유다. 대상 제거 시 이 서비스가 획득한 연출만 해제한다.
	static weak_ptr<CCamera_Free> m_FrameCamera;
	static weak_ptr<CEffectObject> m_CameraEffect;
	static weak_ptr<CCharacter> m_CameraCharacter;
	static uint32_t m_FrameCameraLevel;
	static map<string, EffectPresentationPrivate::PRODUCT_CAMERA_CACHE_ENTRY, std::less<>> m_ProductCameraCache;

	// 준비 작업과 캐시는 실행 중인 이펙트와 수명이 다르다. 로딩 워커를 멈춘 뒤 별도로 정리한다.
	static EffectPresentationPrivate::PRODUCT_PREPARATION_STATE m_Preparation;
};

NS_END
