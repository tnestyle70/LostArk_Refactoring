#pragma once

#include "Client_StdDefines.h"

// 이 파일은 재생 구현에서만 공유하는 타입과 내부 함수 선언을 모은다. 실제 목록과 캐시는 Effect_Presentation.cpp에 한 번만 정의한다.

#include "Effect_Presentation.h"
#include "Loading_Effect.h"
#include "EffectFailureDiagnostic.h"
#include "EffectRecoveryCamera.h"
#include "Camera_Free.h"
#include <charconv>
#include "Character.h"
#include "Loading.h"
#include "Loading_EffectCatalog.h"
#include "Effect_MaterialProgramRegistry.h"
#include "Loading_EffectJob.h"
#include "Effect_Object.h"
#include "Effect_Playback.h"
#include "Loading_EffectQueue.h"
#include "Effect_ReconstructedExecution.h"
#include "Effect_ScreenOverlayPresentation.h"
#include "Effect_VisualProgramCorpus.h"
#include "GameInstance.h"
#include "Model.h"
#include "MapAssetRenderUtils.h"
#include "ActorObject.h"
#include "Profiler.h"
#include "RuntimeAssetRoot.h"
#include "Transform.h"
#include "Valtan.h"
#include <cfloat>
#include <cstring>
#include <new>

// REPLACEMENT의 target에서 shared_ptr로 수명을 공유한다.
struct Client::EFFECT_WORLD_PREVIEW_TARGET final
{
	shared_ptr<const EFFECT_DOCUMENT_DESC> document;
	shared_ptr<const CEffectDocumentRenderer::PREPARED_DOCUMENT> prepared;
	EFFECT_SCENE_BUDGET_COST budget;
	optional<vector<string>> drawElementIds;
};

// EFFECT_PRODUCT_LOADING_TARGET_STAGE의 pCameraPreparation에서 shared_ptr로 수명을 공유한다.
struct Client::EFFECT_PRODUCT_CAMERA_PREPARATION final
{
	string asset;
	uint32_t skillId = 0u;
	vector<Client::EFFECT_CAMERA_ROW> rows;
	vector<string> localOnlyElementIds;
};

NS_BEGIN(EffectPresentationPrivate)
constexpr const wchar_t* EFFECT_LAYER = L"Layer_Effect";

// 호출 위치 · CEffectPresentationService::Submit_VisibleLevelPresentations (rawDeltaSeconds에 effect.fAmbientTickDelta 전달)
// rawDeltaSeconds가 유한하지 않은 경우 또는 rawDeltaSeconds 값이 0.f 이하인 경우 0을 반환한다.
f32_t Commit_AmbientVisualDeltaSeconds(const f32_t rawDeltaSeconds);

inline constexpr const char_t* RECONSTRUCTED_ARTIST_31470_ASSET_ID = "effect.artist.skill.31470";
inline constexpr Client::EFFECT_RECONSTRUCTED_VISUAL_SCOPE RECONSTRUCTED_ARTIST_31470_VISUAL_SCOPE =
	Client::EFFECT_RECONSTRUCTED_VISUAL_SCOPE::CORE_RENDERERS;
inline constexpr uint32_t RECONSTRUCTED_ARTIST_31470_ELEMENT_COUNT = 35u;
inline constexpr uint32_t RECONSTRUCTED_ARTIST_31470_VISIBLE_ELEMENT_COUNT = 33u;
inline constexpr size_t ARTIST_31470_ANCHOR_BINDING_COUNT = 5u;
inline constexpr const char_t* ARTIST_31470_RUNTIME_ANCHOR_SLOT_ID = "WP_SDM_R_Battle";
inline constexpr const char_t* ARTIST_31470_RUNTIME_BONE_NAME = "b_wp_1";
inline constexpr const char_t* ARTIST_31470_ANIMATION_CLIP_NAME = "sdm_sk_onestroke";
inline constexpr f64_t ARTIST_31470_FIXED_STEP_SECONDS_EXACT = 1.0 / 60.0;
inline constexpr f32_t ARTIST_31470_TRACK_TOLERANCE_TICKS = 0.01f;
inline constexpr size_t ARTIST_31470_MAX_HISTORY_SAMPLE_COUNT = 4096u;
// The playable Artist prototype contributes a 0.0001 admission transform,
// while the Artist rig's sdm root contributes a scale of 100. b_wp_1 is a
// combined bone matrix, so its admitted effective basis is 0.01. Keep this
// contract Artist-specific and fail closed instead of normalizing an
// arbitrary observed scale.
inline constexpr f32_t ARTIST_SOURCE_BONE_COMBINED_SCALE = 0.01f;
inline constexpr f32_t ARTIST_SOURCE_BONE_COMBINED_SCALE_TOLERANCE = 0.00005f;
inline constexpr f32_t ARTIST_SOURCE_BONE_UNIFORM_SCALE_TOLERANCE = 0.000005f;
// Source-bone scale manifest for the separately measured Warlord Q document.
// 워로드 Q 이펙트가 원본 본에 부착될 때 모델 반입과 루트 골격의 배율이 어떻게 합쳐지는지 기록한다. 역수는 그 배율을 보정할 때 쓴다.
struct SOURCE_BONE_IMPORT_SCALE_CONTRACT final
{
	string_view strEffectAssetId;
	f32_t fPrototypeAdmissionScale;
	f32_t fRigRootScale;
	f32_t fCombinedAnchorScale;
	f32_t fReciprocal;
};
inline constexpr SOURCE_BONE_IMPORT_SCALE_CONTRACT WARLORD_Q_SOURCE_BONE_SCALE = {
	"effect.warlord.skill.17030.full.restore", 0.0001f, 100.f, 0.01f, 100.f};
static_assert(
	WARLORD_Q_SOURCE_BONE_SCALE.fPrototypeAdmissionScale * WARLORD_Q_SOURCE_BONE_SCALE.fRigRootScale ==
	WARLORD_Q_SOURCE_BONE_SCALE.fCombinedAnchorScale);
static_assert(WARLORD_Q_SOURCE_BONE_SCALE.fCombinedAnchorScale == ARTIST_SOURCE_BONE_COMBINED_SCALE);
static_assert(WARLORD_Q_SOURCE_BONE_SCALE.fReciprocal * WARLORD_Q_SOURCE_BONE_SCALE.fCombinedAnchorScale == 1.f);
inline constexpr f32_t SOURCE_BONE_ORTHOGONAL_TOLERANCE = 0.001f;
inline constexpr f32_t SOURCE_BONE_AFFINE_TOLERANCE = 0.00001f;
inline constexpr f32_t SOURCE_BONE_MINIMUM_BASIS_LENGTH = 0.00000001f;
inline constexpr f32_t SOURCE_BONE_MINIMUM_NORMALIZED_DETERMINANT = 0.0001f;
/* GAMEPLAY_FOOTPRINT removes the owner's presentation scale, but it must
	   only absorb the sub-percent drift observed on the live Valtan root.  A
	   genuinely anisotropic owner transform is still an invalid cue anchor. */
inline constexpr f32_t CUE_OWNER_MAXIMUM_SCALE_DRIFT_RATIO = 0.005f;
inline constexpr f32_t CUE_OWNER_ORTHOGONAL_TOLERANCE = 0.001f;
inline constexpr f32_t CUE_OWNER_MINIMUM_SIGNED_DETERMINANT = 0.999f;
inline constexpr f32_t CUE_MAXIMUM_AUTHORED_WORLD_SCALE = 1000.f;

// 호출 위치 · Try_BuildCueScalePolicyAnchor
// 0.f 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
inline constexpr bool_t Is_CueOwnerScaleDriftWithinLimit(const f32_t fScaleX, const f32_t fScaleY, const f32_t fScaleZ)
{
	const f32_t fMaximumScale = (std::max)(fScaleX, (std::max)(fScaleY, fScaleZ));
	const f32_t fMinimumScale = (std::min)(fScaleX, (std::min)(fScaleY, fScaleZ));
	return 0.f < fMaximumScale && fMaximumScale - fMinimumScale <= fMaximumScale * CUE_OWNER_MAXIMUM_SCALE_DRIFT_RATIO;
}

static_assert(Is_CueOwnerScaleDriftWithinLimit(0.997025f, 1.f, 0.997025f));
static_assert(Is_CueOwnerScaleDriftWithinLimit(0.99501f, 1.f, 1.f));
static_assert(!Is_CueOwnerScaleDriftWithinLimit(0.99499f, 1.f, 1.f));
static_assert(!Is_CueOwnerScaleDriftWithinLimit(0.99f, 1.f, 1.f));

// Effect_Presentation.cpp의 Collect_ReconstructedAnchorRequests에서 bNormalizeSourceImportScale·strRuntimeAnchorSlotId 필드에 값을 기록한다.
// Effect_Presentation.cpp의 Resolve_SourceAnchors에서 SocketLocalTransform 값을 읽는다.
struct SOURCE_ANCHOR_REQUEST final
{
	string strRuntimeAnchorSlotId;
	string strRuntimeBoneName;
	Client::EFFECT_TRANSFORM_DESC SocketLocalTransform{};
	bool_t bNormalizeSourceImportScale = false;
	Client::EFFECT_ATTACHMENT_ORIENTATION eOrientation = Client::EFFECT_ATTACHMENT_ORIENTATION::BONE;
	bool_t bAllowMeasuredUnitSourceBasis = false;
};

// Effect_Presentation.cpp의 Prepare_Artist31470TransformHistory에서 fSampleTimeSeconds 필드에 값을 기록한다.
// Effect_Presentation.cpp의 Build_Artist31470TransformSample에서 fSampleTimeSeconds 값을 읽는다.
struct ARTIST_31470_ANCHOR_HISTORY_SAMPLE final
{
	f32_t fSampleTimeSeconds = 0.f;
	float4x4_t AnchorWorld{};
};

// Effect_Presentation.cpp의 Prepare_Artist31470TransformHistory에서 ActionStartRootWorld·bEnabled 필드에 값을 기록한다.
// Effect_Presentation.cpp의 Build_Artist31470TransformSample에서 ActionStartRootWorld·pModel 값을 읽는다.
// 본 인덱스는 계약에 정해진 수라 배열에 두고, 시간 표본은 실제 클립 길이에 따라 벡터에 쌓는다.
// 과거 포즈를 읽기 위해 원본 모델의 수명을 연장하지는 않는다.
struct ARTIST_31470_TRANSFORM_HISTORY final
{
	bool_t bEnabled = false;
	weak_ptr<Engine::CModel> pModel;
	uint32_t iAnimationIndex = UINT32_MAX;
	string strAnimationClipName;
	f32_t fAnimationTickRate = 0.f;
	f32_t fAnimationDurationTicks = 0.f;
	f32_t fAnimationDurationSeconds = 0.f;
	float4x4_t ActionStartRootWorld{};
	array<uint32_t, ARTIST_31470_ANCHOR_BINDING_COUNT> BoneIndices{};
	vector<ARTIST_31470_ANCHOR_HISTORY_SAMPLE> Samples;
};

// Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate에서 pActorAnchors·pBoss 값을 읽는다.
struct EFFECT_OWNER_VIEW final
{
	// 대표 호출 위치 · CEffectPresentationService::Spawn
	bool_t Is_Valid() const
	{
		// 판단 1. 캐릭터·보스 등 가능한 표현 소유자 가운데 정확히 하나만 설정됐는지 확인한다.
		const uint32_t ownerCount = (nullptr != pCharacter ? 1u : 0u) + (nullptr != pBoss ? 1u : 0u) +
									(iLevelIndex < ETOUI(Client::LEVEL::END) ? 1u : 0u);
		return 1u == ownerCount;
	}

	// 대표 호출 위치 · Resolve_Anchor
	// pActorAnchors가 유효한 경우 그리고 Try_Get_OwnerWorld(Out) 검사를 통과한 경우 true를 반환한다.
	bool_t Try_Get_PresentationRoot(float4x4_t& Out) const
	{
		// 판단 1. pCharacter의 참조를 얻은 경우에만 멤버 Try_Get_VehicleWorldMatrix에 접근한다.
		if (nullptr != pCharacter)
		{
			return bVehicleModel ? pCharacter->Try_Get_VehicleWorldMatrix(Out)
								 : pCharacter->Try_Get_PresentationRootMatrix(&Out);
		}
		if (nullptr != pBoss)
		{
			return pBoss->Try_Get_PresentationRootMatrix(&Out);
		}
		/* The NPC renders its body at the bare transform world; the 0.01
			   import basis lives in the bones and is normalized per anchor. */
		return nullptr != pActorAnchors && Try_Get_OwnerWorld(Out);
	}

	// 대표 호출 위치 · Resolve_Anchor
	// pTransform가 null인 경우 false를 반환한다. pTransform가 관리하는 상태의 조회를 Get_WorldMatrixPtr에 맡긴다.
	bool_t Try_Get_OwnerWorld(float4x4_t& Out) const
	{
		const shared_ptr<Engine::CTransform> pTransform = nullptr != pBoss           ? pBoss->Get_Transform()
														  : nullptr != pCharacter    ? pCharacter->Get_Transform()
														  : nullptr != pActorAnchors ? pActorAnchors->Get_Transform()
																					 : nullptr;
		// 판단 1. pTransform의 멤버 Get_WorldMatrixPtr에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == pTransform)
		{
			return false;
		}
		Out = *pTransform->Get_WorldMatrixPtr();
		return true;
	}

	// 대표 호출 위치 · CEffectPresentationService::Spawn
	// pActorAnchors가 유효한 경우 pActorAnchors->Get_Model()를 반환한다. 그 밖에는 nullptr를 반환한다.
	shared_ptr<Engine::CModel> Get_Model() const
	{
		// 판단 1. pCharacter의 참조를 얻은 경우에만 멤버 Get_VehicleModel에 접근한다.
		if (nullptr != pCharacter)
		{
			return bVehicleModel ? pCharacter->Get_VehicleModel() : pCharacter->Get_BodyModel();
		}
		if (nullptr != pBoss)
		{
			return pBoss->Get_BodyModel();
		}
		return nullptr != pActorAnchors ? pActorAnchors->Get_Model() : nullptr;
	}
	shared_ptr<Client::CCharacter> pCharacter;
	shared_ptr<Client::CValtan> pBoss;
	uint32_t iLevelIndex = ETOUI(Client::LEVEL::END);
	bool_t bVehicleModel = false;
	/* Anchor model of a level-owned NPC action spawn; not an owner. */
	shared_ptr<Client::CActorObject> pActorAnchors;
};

using PRODUCT_CAMERA_PREPARED = Client::EFFECT_PRODUCT_CAMERA_PREPARATION;

// Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate에서 AdmissionCost·CameraSubjectElementIds 필드에 값을 기록한다.
// Effect_Presentation.cpp의 CEffectPresentationService::Replace_WorldRootPreviews에서 AdmissionCost·WorldRoot 값을 읽는다.
// 실행 중인 이펙트 객체는 공유 소유하지만 캐릭터·보스·앵커는 weak_ptr로 관찰한다.
// 재생 이력이 원래 캐릭터의 수명까지 연장하지 않도록 한 발생의 상태를 이 구조체에 묶는다.
struct ACTIVE_EFFECT final
{
	shared_ptr<Client::CEffectObject> pObject;
	weak_ptr<Client::CCharacter> pOwner;
	weak_ptr<Client::CValtan> pBossOwner;
	weak_ptr<Client::CActorObject> pActorAnchorOwner;
	uint32_t iLevelIndex = UINT32_MAX;
	string strEffectAssetId;
	string strAnchorSlotId;
	vector<string> CameraSubjectElementIds;
	vector<string> OtherPlayerElementIds;
	bool_t bCameraSubjectElementsVisible = false;
	Client::EFFECT_TRANSFORM_DESC LocalTransform{};
	Client::EFFECT_FOLLOW_POLICY eFollowPolicy = Client::EFFECT_FOLLOW_POLICY::FOLLOW;
	Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy =
		Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
	float3_t vWorldScale{1.f, 1.f, 1.f};
	Client::EFFECT_ORIENTATION_POLICY eOrientationPolicy = Client::EFFECT_ORIENTATION_POLICY::ANCHOR;
	f32_t fActionFacingYawDegrees = 0.f;
	Client::EFFECT_STOP_POLICY eStopPolicy = Client::EFFECT_STOP_POLICY::NATURAL;
	bool_t bPreserveBossActionTail = false;
	uint32_t iCueDurationMs = 0u;
	uint32_t iActionStartTick = 0u;
	uint32_t iCueStartMs = 0u;
	string strOccurrenceId;
	f32_t fPlaybackRate = 1.f;
	f32_t fElapsedCueTimeSeconds = 0.f;
	f32_t fPendingInitialSampleTimeSeconds = 0.f;
	bool_t bPendingInitialSeek = true;
	bool_t bSupersededRecoveryCue = false;
	bool_t bFollowAnchorMissing = false;
	bool_t bRuntimeFailureDiagnosticRecorded = false;
	vector<SOURCE_ANCHOR_REQUEST> SourceAnchorRequests;
	unordered_map<string, float4x4_t> SourceAnchorWorldsScratch;
	ARTIST_31470_TRANSFORM_HISTORY Artist31470TransformHistory;
	Client::EFFECT_SCENE_BUDGET_COST AdmissionCost;
	uint64_t iWorldRootHandle = 0u;
	float4x4_t WorldRoot{};
	bool_t bLevelOwned = false;
	bool_t bExternallySampled = false;
	f64_t fLocalBossPreviewClockOffsetSeconds = 0.0;
	bool_t bLocalBossPreviewSamplePending = false;
	bool_t bInspectionVisible = true;
	bool_t bDeferredAmbientPresentation = false;
	bool_t bStaticAmbientBoundsValid = false;
	bool_t bAmbientRecentlyVisible = false;
	bool_t bAmbientTickReady = false;
	f32_t fAmbientWorldRadius = 0.f;
	f32_t fAmbientTickDelta = 0.f;
	Client::EFFECT_FIXED_STEP_TRANSFORM_PROVIDER ExternalTransformProvider;
	optional<float4x4_t> ExternalPresentationRoot;
	optional<float4x4_t> ExternalPresentationPostTransform;
	optional<vector<EFFECT_PARAMETER_INPUT>> ExternalPresentationParameters;
	bool_t bExternalHistorySampled = false;
	f32_t fSourceLoopEndSeconds = 0.f;
	f32_t fExternalPlaybackEndSeconds = 0.f;
	string strLevelPlacementId;
	bool_t bVehicleModelAnchors = false;
};

void Record_ActiveEffectRuntimeFailure(ACTIVE_EFFECT& Effect, const char* phase, const string_view reason) noexcept;

bool_t Commit_ExternalTransformHistorySample(
	ACTIVE_EFFECT& Effect, string& strOutError, const bool_t bBoundedForwardCatchUp = false);

EFFECT_OWNER_VIEW Resolve_Owner(const Client::EFFECT_SPAWN_DESC& Desc);

EFFECT_OWNER_VIEW Resolve_Owner(const ACTIVE_EFFECT& Effect);

bool_t Same_Owner(const EFFECT_OWNER_VIEW& Left, const EFFECT_OWNER_VIEW& Right);

// Effect_Presentation.cpp의 CEffectPresentationService::Prepare_ReconstructedArtist31470에서 eVisualScope·iGeneration 필드에 값을 기록한다.
// Effect_Presentation.cpp의 Build_Artist31470CacheIdentity에서 eVisualScope·iGeneration 값을 읽는다.
struct RECONSTRUCTED_SOURCE_RUNTIME_CACHE final
{
	shared_ptr<const Client::EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation;
	shared_ptr<const Client::EFFECT_DOCUMENT_DESC> pDocument;
	shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProjection;
	shared_ptr<const Client::CEffectDocumentRenderer::PREPARED_DOCUMENT> pPrepared;
	Client::EFFECT_RECONSTRUCTED_VISUAL_SCOPE eVisualScope = Client::EFFECT_RECONSTRUCTED_VISUAL_SCOPE::END;
	uint64_t iGeneration = 0u;
	uint32_t iVisibleElementCount = 0u;
};

// 호출 위치 · CEffectPresentationService::Stop_BossAction
// Client::EFFECT_STOP_POLICY::NATURAL 값이 eStopPolicy와 다른지 확인한다.
inline constexpr bool Should_StopBossActionActiveEffect(const Client::EFFECT_STOP_POLICY eStopPolicy)
{
	return Client::EFFECT_STOP_POLICY::NATURAL != eStopPolicy;
}

static_assert(!Should_StopBossActionActiveEffect(Client::EFFECT_STOP_POLICY::NATURAL));
static_assert(Should_StopBossActionActiveEffect(Client::EFFECT_STOP_POLICY::CUE_END));

// Effect_Presentation.cpp의 Resolve_Artist31470Cache에서 Identity·pDocument 필드에 값을 기록한다.
// Effect_Presentation.cpp의 Attach_Artist31470CoreCache에서 Identity 값을 읽는다.
struct RECONSTRUCTED_SOURCE_RUNTIME_CACHE_VIEW final
{
	shared_ptr<const Client::EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION> pPreparation;
	shared_ptr<const Client::EFFECT_DOCUMENT_DESC> pDocument;
	shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION> pVisualProjection;
	shared_ptr<const Client::CEffectDocumentRenderer::PREPARED_DOCUMENT> pPrepared;
	Client::EFFECT_ARTIST_31470_CACHE_IDENTITY Identity;
};

// Effect_Presentation.cpp의 CEffectPresentationService::Spawn에서 AdmissionCost·Desc 필드에 값을 기록한다.
// Effect_Presentation.cpp의 CEffectPresentationService::Replace_WorldRootPreviews에서 Desc·iLevelIndex 값을 읽는다.
// 아직 레이어에 추가하지 않은 발생도 요청 당시의 레벨과 승인 비용·표시 선택을 보관한다.
// 나중에 실제 객체를 만들 때 그 요청의 값을 재사용한다.
struct PENDING_EFFECT_SPAWN final
{
	Client::EFFECT_SPAWN_DESC Desc;
	uint32_t iLevelIndex = UINT32_MAX;
	Client::EFFECT_SCENE_BUDGET_COST AdmissionCost;
	bool_t bInspectionVisible = true;
};

// Only immutable device-stage inputs cross this persistent worker and its children.
// Catalog publication, queue ownership and result ACK remain on the main thread.
class PRODUCT_PREPARATION_WORKER final
{
public:
	// 호출 위치 · CEffectPresentationService::Advance_ProductCuePreparation
	// device의 내용을 m_Device로 이동해 보관한다. m_Device가 가진 상태를 Reset으로 초기화한다.
	bool Submit(
		ComPtr<ID3D11Device> device,
		ComPtr<ID3D11DeviceContext> context,
		const shared_ptr<Client::CEffectLoadPreparationJob>& job)
	{
		lock_guard lock(m_Mutex);
		// 판단 1. 앞 작업 완료가 공개되고 종료 요청이 없을 때만 새 일감을 넣는다. 같은 워커가 아직 읽는 배치나 장치 참조를 다음 요청이 덮지 않게 한다.
		if (!m_Done.load(std::memory_order_acquire) || m_Stop)
		{
			return false;
		}
		m_Device = std::move(device);
		m_Context = std::move(context);
		m_Job = job;
		m_Cancellation.store(false, std::memory_order_release);
		m_Done.store(false, std::memory_order_release);
		m_HasWork = true;
		try
		{
			if (!m_Thread.joinable())
			{
				m_Thread = thread(&PRODUCT_PREPARATION_WORKER::Run, this);
			}
		}
		catch (...)
		{
			m_Job.reset();
			m_Device.Reset();
			m_Context.Reset();
			m_HasWork = false;
			m_Done.store(true, std::memory_order_release);
			return false;
		}
		m_Wake.notify_one();
		return true;
	}
	// 대표 호출 위치 · CEffectPresentationService::Advance_ProductCuePreparation
	// m_Done.load에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Is_Done() const
	{
		return m_Done.load(std::memory_order_acquire);
	}
	// 호출 위치 · CEffectPresentationService::Advance_ProductCuePreparation
	// m_Result.load에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	HRESULT Result() const
	{
		return m_Result.load(std::memory_order_relaxed);
	}
	// 대표 호출 위치 · PRODUCT_PREPARATION_WORKER::Stop
	// 다른 스레드가 볼 수 있도록 취소 플래그를 release 순서로 기록하고 대기 중인 준비 배치를 취소한다.
	void Cancel_Pending()
	{
		m_Cancellation.store(true, std::memory_order_release);
		m_Batch.Cancel_SynchronousIo();
		lock_guard lock(m_Mutex);
		if (m_Thread.joinable())
		{
			CancelSynchronousIo(static_cast<HANDLE>(m_Thread.native_handle()));
		}
	}

private:
	// 호출 위치 · PRODUCT_PREPARATION_WORKER::Submit에서 시작한 작업자
	// device가 가진 상태를 Reset으로 초기화한다.
	void Run() noexcept
	{
		const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		for (;;)
		{
			shared_ptr<Client::CEffectLoadPreparationJob> job;
			ComPtr<ID3D11Device> device;
			ComPtr<ID3D11DeviceContext> context;
			{
				unique_lock lock(m_Mutex);
				while (!m_Stop && !m_HasWork)
				{
					m_Wake.wait(lock);
				}
				if (m_Stop)
				{
					break;
				}
				job = m_Job;
				device = m_Device;
				context = m_Context;
				m_HasWork = false;
			}
			HRESULT result = com;
			try
			{
				if (SUCCEEDED(com))
				{
					result = Client::CLoading_Effect::Run_ProductPreparationWorker(
						device,
						context,
						job,
						&m_Cancellation,
						&m_Batch);
				}
			}
			catch (...)
			{
				result = E_FAIL;
			}
			// Retire queued payload on this worker before completion reaches the frame.
			if (job)
			{
				Client::EFFECT_LOAD_JOB_RESULT retired;
				while (job->Try_Pop_Result(retired))
				{
					retired = {};
				}
			}
			// All target payload and retired cache references die before completion is visible.
			job.reset();
			device.Reset();
			context.Reset();
			{
				lock_guard lock(m_Mutex);
				m_Job.reset();
				m_Device.Reset();
				m_Context.Reset();
			}
			m_Result.store(result, std::memory_order_relaxed);
			m_Done.store(true, std::memory_order_release);
		}
		// 판단 1. com의 HRESULT가 실패를 나타내면 후속 호출을 생략한다. 성공 경로에서는 CoUninitialize을 호출한다.
		if (SUCCEEDED(com))
		{
			CoUninitialize();
		}
	}
	mutex m_Mutex;
	condition_variable m_Wake;
	thread m_Thread;
	ComPtr<ID3D11Device> m_Device;
	ComPtr<ID3D11DeviceContext> m_Context;
	shared_ptr<Client::CEffectLoadPreparationJob> m_Job;
	atomic<bool> m_Done{true};
	atomic<HRESULT> m_Result{S_OK};
	atomic_bool m_Cancellation{false};
	Client::CLoading::CBatch m_Batch;
	bool m_HasWork = false;
	bool m_Stop = false;

public:
	// 제품 자원 준비 워커의 수명이 끝날 때 Stop 경로로 작업을 중단하고 정리한다.
	~PRODUCT_PREPARATION_WORKER()
	{
		Stop();
	}
	// 대표 호출 위치 · CEffectPresentationService::Release_PreparedResources
	// m_Job의 참조를 해제한다. m_Stop를 false로 되돌린다.
	void Stop()
	{
		if (!m_Thread.joinable())
		{
			return;
		}
		shared_ptr<Client::CEffectLoadPreparationJob> job;
		{
			lock_guard lock(m_Mutex);
			m_Stop = true;
			job = m_Job;
		}
		if (job && !job->Is_Closed() && !job->Is_Cancelled())
		{
			optional<Client::EFFECT_LOAD_JOB_COMMAND> displaced;
			string status;
			(void)job->Post_Command(
				Client::EFFECT_LOAD_JOB_COMMAND::Cancel(job->Get_CurrentEpoch(), job->Get_CurrentCatalogRevision()),
				displaced,
				status);
		}
		m_Wake.notify_one();
		Cancel_Pending();
		const HANDLE handle = static_cast<HANDLE>(m_Thread.native_handle());
		// 판단 1. 취소를 알리고 대기를 깨운 뒤에도 워커가 10초 안에 종료되어야 한다. 제한을 넘기면 공유 장치와 작업을 해제한 채 프로세스를 계속 실행할 수 없어 종료한다.
		if (WAIT_OBJECT_0 != WaitForSingleObject(handle, 10000u))
		{
			OutputDebugStringA("[EffectPreparation] Worker did not stop within 10 seconds.\n");
			TerminateProcess(GetCurrentProcess(), ERROR_TIMEOUT);
			std::terminate();
		}
		m_Thread.join();
		m_Job.reset();
		m_Device.Reset();
		m_Context.Reset();
		m_HasWork = false;
		m_Stop = false;
		m_Done.store(true, std::memory_order_release);
	}
};

struct PRODUCT_TARGET_PREPARATION_RESULT;
using PRODUCT_BUDGET_COSTS = map<string, Client::EFFECT_SCENE_BUDGET_COST, std::less<>>;
using PRODUCT_DURATIONS = map<string, f32_t, std::less<>>;
using PRODUCT_SCREEN_OVERLAYS = map<string, shared_ptr<const Client::CEffectScreenOverlayPresentation>, std::less<>>;

// 레벨과 편집기에서 재사용하는 준비본이다. 워커는 참조하는 큐와 작업보다 먼저 소멸해야 한다.
struct PRODUCT_PREPARATION_STATE final
{
	void Fail_RuntimePreparationTarget(
		const string& effectId, const uint64_t revision, const HRESULT result, const string& status);
	void Fail_RuntimePreparationBatch(
		const vector<string>& effectIds, const uint64_t revision, const HRESULT result, const string& status);
	bool_t Queue_ProductCueTargets(
		const vector<Client::ANIMATION_EFFECT_CUE>& Cues,
		const bool_t bPriority,
		vector<string>* pOutCurrentTargets,
		string& strOutStatus);
	bool_t Prepare_TargetSet(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const set<string, std::less<>>& Targets,
		string& strOutStatus);
	bool_t Resolve_ProductScreenOverlayTemplate(
		const string& EffectAssetId,
		shared_ptr<const Client::CEffectScreenOverlayPresentation>& Out,
		string& strOutStatus);
	uint64_t Next_Artist31470CacheGeneration();
	bool_t Resolve_Artist31470Cache(
		const shared_ptr<const Client::EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pExpectedPreparation,
		RECONSTRUCTED_SOURCE_RUNTIME_CACHE_VIEW& OutCache,
		string& strOutStatus);
	void Record_Artist31470ToolPreviewConsumption(const Client::EFFECT_ARTIST_31470_CACHE_IDENTITY& Identity);
	void Record_Artist31470GameplayConsumption(const Client::EFFECT_ARTIST_31470_CACHE_IDENTITY& Identity);
	bool_t Attach_Artist31470CoreCache(
		const shared_ptr<Client::CEffectObject>& pObject,
		const shared_ptr<const Client::EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pExpectedPreparation,
		Client::EFFECT_ARTIST_31470_CACHE_IDENTITY& OutIdentity,
		string& strOutStatus);
	void Commit_ProductTargetReceipts(const string& EffectId, PRODUCT_TARGET_PREPARATION_RESULT&& Result);
	Client::CEffectProductPrewarmQueue ProductPrewarmQueue;
	PRODUCT_BUDGET_COSTS ProductEffectBudgetCosts;
	PRODUCT_DURATIONS ProductEffectPlaybackDurations;
	PRODUCT_SCREEN_OVERLAYS ProductScreenOverlayTemplates;
	RECONSTRUCTED_SOURCE_RUNTIME_CACHE ReconstructedArtist31470;
	uint64_t iReconstructedArtist31470CacheGeneration = 0u;
	Client::EFFECT_ARTIST_31470_CACHE_IDENTITY LastArtist31470ToolPreviewConsumption;
	Client::EFFECT_ARTIST_31470_CACHE_IDENTITY LastArtist31470GameplayConsumption;
	uint64_t iArtist31470ToolPreviewConsumeCount = 0u;
	uint64_t iArtist31470GameplayConsumeCount = 0u;
	string strStatus = "Effect presentation service is idle.";
	atomic<uint64_t> NextProductPreparationEpoch{1u};
	shared_ptr<Client::CEffectLoadPreparationJob> RuntimePreparationJob;
	uint64_t RuntimePreparationEpoch = 0u;
	vector<string> RuntimePreparationEffectIds;
	string RuntimePreparationFailureStatus;
	bool RuntimePreparationAbandoned = false;
	uint64_t RuntimePreparationFailureRevision = 0u;
	string RuntimePreparationBlockingStatus;
	PRODUCT_PREPARATION_WORKER RuntimePreparationWorker;
};

// Effect_Presentation.cpp의 Prepare_ProductCamera에서 revision·value 필드에 값을 기록한다.
// Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate에서 value 값을 읽는다.
struct PRODUCT_CAMERA_CACHE_ENTRY final
{
	uint64_t revision = 0u;
	shared_ptr<const PRODUCT_CAMERA_PREPARED> value;
};
using PRODUCT_CAMERA_CACHE = map<string, PRODUCT_CAMERA_CACHE_ENTRY, std::less<>>;
constexpr uint64_t PRODUCT_CAMERA_OWNER = 0x45464650524f4341ull;

bool Stage_ProductCamera(
	const string& effectId,
	shared_ptr<const PRODUCT_CAMERA_PREPARED>& value,
	string& error,
	const std::filesystem::path* capturedAuthoredPath = nullptr);

bool_t SourceModuleClassMatches(const Client::EFFECT_SOURCE_MODULE_DESC& Module, const string_view strBaseClass);

bool_t Try_ResolveProductPlaybackDuration(
	const Client::EFFECT_DOCUMENT_DESC& Document,
	const shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& pProjection,
	f32_t& fOutDurationSeconds,
	string& strOutStatus);

bool_t Prepare_ProductScreenOverlayTemplateFromBinding(
	ComPtr<ID3D11Device> pDevice,
	const string& EffectAssetId,
	const shared_ptr<const Client::EFFECT_SCREEN_OVERLAY_PRODUCT_BINDING>& Binding,
	shared_ptr<const Client::CEffectScreenOverlayPresentation>& OutTemplate,
	string& strOutStatus);

bool_t Prepare_ProductScreenOverlayTemplate(
	ComPtr<ID3D11Device> pDevice,
	const string& EffectAssetId,
	shared_ptr<const Client::CEffectScreenOverlayPresentation>& OutTemplate,
	string& strOutStatus);

bool_t Apply_ProductScreenOverlayReceipt(
	const shared_ptr<const Client::CEffectScreenOverlayPresentation>& pTemplate,
	Client::EFFECT_SCENE_BUDGET_COST& InOutBudget,
	f32_t& fInOutDurationSeconds,
	string& strOutStatus);

bool_t Add_BudgetValue(uint64_t& Target, const uint64_t Increment);

bool_t Add_BudgetCost(Client::EFFECT_SCENE_BUDGET_COST& InOut, const Client::EFFECT_SCENE_BUDGET_COST& Value);

string Budget_Diagnostic(const Client::EFFECT_SCENE_BUDGET_COST& cost);

bool_t Is_FiniteMatrix(const float4x4_t& Value);

f32_t Basis_Length(const f32_t X, const f32_t Y, const f32_t Z);

f32_t Basis_Dot(const f32_t AX, const f32_t AY, const f32_t AZ, const f32_t BX, const f32_t BY, const f32_t BZ);

f32_t Basis_Determinant(const float4x4_t& Value);

bool_t Is_NonDegenerateAffineMatrix(const float4x4_t& Value);

bool_t Is_ValidCueScaleDescriptor(const Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY ePolicy, const float3_t& WorldScale);

bool_t Try_BuildCueScalePolicyAnchor(
	const Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY ePolicy,
	const float3_t& WorldScale,
	const float4x4_t& SampledOwnerAnchor,
	float4x4_t& OutAnchor);

bool_t Try_ComposeCueScalePolicyRoot(
	const Client::EFFECT_TRANSFORM_DESC& LocalTransform,
	const Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy,
	const float3_t& WorldScale,
	const float4x4_t& SampledOwnerAnchor,
	const Client::EFFECT_ORIENTATION_POLICY eOrientationPolicy,
	const f32_t fActionFacingYawDegrees,
	float4x4_t& OutRoot);

bool_t Has_ExpectedArtistSourceBoneCombinedScale(
	const float4x4_t& RawBone, const f32_t fExpectedScale = ARTIST_SOURCE_BONE_COMBINED_SCALE);

// 호출 위치 · CEffectPresentationService::Spawn_Immediate
// eFollowPolicy, eStopPolicy 등의 값을 대응하는 항목과 비교한다. 모두 일치해야 true다.
template <typename TEffect> bool_t Is_CinematicIndependentMapTail(const TEffect& Effect)
{
	// A finite map snapshot belongs to the scene; its boss only owns its lifetime.
	return !Effect.bLevelOwned && Effect.iWorldRootHandle != 0u && Effect.strAnchorSlotId == "map" &&
		   Effect.eFollowPolicy == Client::EFFECT_FOLLOW_POLICY::SNAPSHOT && Effect.bPreserveBossActionTail &&
		   Effect.eStopPolicy == Client::EFFECT_STOP_POLICY::CUE_END && Effect.iCueDurationMs != 0u;
}

shared_ptr<const Client::CEffectDocumentRenderer::PREPARED_DOCUMENT> Find_ProductPrepared(
	const string& strEffectAssetId, const Client::EFFECT_DOCUMENT_DESC& Document);

bool Resolve_Anchor(
	const EFFECT_OWNER_VIEW& Owner,
	const string& strAnchorSlotId,
	float4x4_t& Out,
	const char** pFailureReason = nullptr);

vector<SOURCE_ANCHOR_REQUEST> Collect_SourceAnchorRequests(const Client::EFFECT_DOCUMENT_DESC& Document);

vector<SOURCE_ANCHOR_REQUEST> Collect_ReconstructedAnchorRequests(
	const shared_ptr<const Client::EFFECT_RECONSTRUCTED_RUNTIME_PREPARATION>& pPreparation);

void Resolve_SourceAnchors(
	const EFFECT_OWNER_VIEW& Owner,
	const Client::VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy,
	const float3_t& WorldScale,
	const vector<SOURCE_ANCHOR_REQUEST>& Requests,
	unordered_map<string, float4x4_t>& InOutResult);

bool_t Is_FiniteTransform(const Client::EFFECT_TRANSFORM_DESC& Value);

bool_t Is_ValidOrientationDescriptor(const Client::EFFECT_SPAWN_DESC& Desc);

bool_t Has_EqualTransform(const Client::EFFECT_TRANSFORM_DESC& Left, const Client::EFFECT_TRANSFORM_DESC& Right);

bool_t Has_ExactArtist31470AnchorContract(const vector<SOURCE_ANCHOR_REQUEST>& Requests);

bool_t Sample_Artist31470AnchorWorld(
	const shared_ptr<Engine::CModel>& pModel,
	const ARTIST_31470_TRANSFORM_HISTORY& History,
	const vector<SOURCE_ANCHOR_REQUEST>& Requests,
	const f32_t fSampleTimeSeconds,
	float4x4_t& OutAnchorWorld,
	string& strOutError);

bool_t Prepare_Artist31470TransformHistory(
	const shared_ptr<Client::CCharacter>& pOwner,
	const vector<SOURCE_ANCHOR_REQUEST>& Requests,
	const float4x4_t& ActionStartRootWorld,
	const f32_t fInitialSampleTimeSeconds,
	ARTIST_31470_TRANSFORM_HISTORY& OutHistory,
	string& strOutError);

bool_t Build_Artist31470TransformSample(
	ACTIVE_EFFECT& Effect,
	const f32_t fSampleTimeSeconds,
	Client::EFFECT_FIXED_STEP_TRANSFORM_SAMPLE& OutSample,
	string& strOutError);

bool_t Validate_Artist31470CoreDocument(
	const Client::EFFECT_DOCUMENT_DESC& Document, uint32_t& iOutVisibleElementCount, string& strOutStatus);

bool_t Create_Artist31470VisualAdapterProjection(
	const Client::EFFECT_DOCUMENT_DESC& Document,
	shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& OutProjection,
	string& strOutStatus);

Client::EFFECT_ARTIST_31470_CACHE_IDENTITY Build_Artist31470CacheIdentity(
	const RECONSTRUCTED_SOURCE_RUNTIME_CACHE& Cache);

// Effect_Presentation.cpp의 Prepare_ProductTarget에서 bPrepared·strStatus 필드에 값을 기록한다.
// Effect_Presentation.cpp의 Commit_ProductTargetReceipts에서 BudgetCost 값을 읽는다.
struct PRODUCT_TARGET_PREPARATION_RESULT final
{
	bool_t bPrepared = false;
	Client::EFFECT_SCENE_BUDGET_COST BudgetCost;
	f32_t fPlaybackDurationSeconds = 0.f;
	shared_ptr<const Client::CEffectScreenOverlayPresentation> pScreenOverlayTemplate;
	string strStatus;
};

PRODUCT_TARGET_PREPARATION_RESULT Prepare_ProductTarget(
	ComPtr<ID3D11Device> pDevice,
	ComPtr<ID3D11DeviceContext> pContext,
	const uint64_t iCatalogRevision,
	const string& EffectId,
	const shared_ptr<const Client::EFFECT_DOCUMENT_DESC>& Document,
	const shared_ptr<const Client::EFFECT_VISUAL_PROGRAM_DOCUMENT_PROJECTION>& Projection,
	const shared_ptr<const Client::CEffectMaterialProgramRegistry>& MaterialProgramRegistry);

// Effect_Presentation.cpp의 Build_ProductTargetReceiptCommit에서 BudgetCost·Camera 필드에 값을 기록한다.
// Effect_Presentation.cpp의 Commit_ProductTargetReceipts에서 BudgetCost 값을 읽는다.
// 예산·재생 길이·화면·카메라가 같은 준비 대상에 속한다.
// 맵에서 분리한 노드를 함께 보유해 준비 과정의 할당과 실제 캐시 반영 시점을 나눈다.
struct PRODUCT_TARGET_RECEIPT_COMMIT final
{
	PRODUCT_BUDGET_COSTS::node_type BudgetCost;
	PRODUCT_DURATIONS::node_type PlaybackDuration;
	PRODUCT_SCREEN_OVERLAYS::node_type ScreenOverlayTemplate;
	PRODUCT_CAMERA_CACHE::node_type Camera;
	bool_t bEraseScreenOverlayTemplate = false;
};

// 호출 위치 · Commit_ProductTargetReceipts
// 반영 전에 할당한 맵 노드를 대상 캐시에 이동한다. 같은 키가 이미 있으면 기존 위치의 값만 준비한 값으로 교체한다.
template <typename MapType>
void Commit_ProductTargetReceiptNode(MapType& Target, typename MapType::node_type&& Node) noexcept
{
	/* The node's allocation was completed while the bundle could still fail.
		   Inserting a compatible node allocates nothing.  If the exact key already
		   exists, insert returns both its position and the still-owned staged node,
		   so replacing the trivially movable/shared mapped value is also no-fail. */
	auto Inserted = Target.insert(std::move(Node));
	if (!Inserted.inserted)
	{
		Inserted.position->second = std::move(Inserted.node.mapped());
	}
}

bool_t Build_ProductTargetReceiptCommit(
	const string& EffectId,
	const Client::EFFECT_PRODUCT_LOADING_TARGET_STAGE& Result,
	PRODUCT_TARGET_RECEIPT_COMMIT& OutCommit,
	string& strOutStatus);

NS_END
