#pragma once

// 발탄 본체·장비·갑옷과 패턴 연출을 묶고 Server 복제 및 저작 미리보기 상태를 적용하는 보스 객체를 선언한다.

#include "Client_Defines.h"
#include "ActionPresentationTimeline.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "ContainerObject.h"
#include "DeferredMaterialRenderUtils.h"
#include "NavPathFollower.h"
#include "PlayerHandGripTransform.h"
#include "Gameplay/AttackHitTemplate.h"
#include "Network/PacketMessages.h"
#include "ValtanPatternEffectCueDocument.h"
#include "ValtanPatternShakeCueDocument.h"
#include "ValtanPatternSoundCueDocument.h"
#include "ValtanCombatObjectSoundCueDocument.h"
#include "Loading_BossValtanGeneration.h"

NS_BEGIN(Engine)
class CModel;
class CNavigation;
class CTransform;
class CCollider;
NS_END

NS_BEGIN(Client)

struct VALTAN_PATTERN_VIEW;
struct BOSS_DEFAULT_PARTICLE_ENTRY;
struct VALTAN_COMBAT_OBJECT_HIT_VIEW;
enum class VALTAN_PATTERN_PREVIEW_PATH : uint8_t;

inline constexpr size_t VALTAN_MAX_PATTERN_EFFECT_OCCURRENCES_PER_SCAN = 256u;

// Valtan_Cues.cpp의 CValtan::Spawn_DuePatternShakeCues에서 bEachLoop·bHasPreviousActionAge 필드에 값을 기록한다.
struct VALTAN_PATTERN_EFFECT_OCCURRENCE_SCAN_DESC final
{
	f32_t fPreviousActionAgeSeconds = 0.f;
	f32_t fCurrentActionAgeSeconds = 0.f;
	f32_t fFirstOccurrenceWallSeconds = 0.f;
	f32_t fLoopWallDurationSeconds = 0.f;
	f32_t fPlaybackRate = 1.f;
	f32_t fLiveSourceDurationSeconds = 0.f;
	bool_t bHasPreviousActionAge = false;
	bool_t bEachLoop = false;
};

// Valtan_Cues.cpp의 CValtan::Spawn_DuePatternSoundCues에서 fInitialSampleSeconds 값을 읽는다.
struct VALTAN_PATTERN_EFFECT_OCCURRENCE_SAMPLE final
{
	uint64_t iLoopEpoch = 0u;
	f32_t fOccurrenceWallSeconds = 0.f;
	f32_t fInitialSampleSeconds = 0.f;
};

// 이펙트·효과음·화면 흔들림이 같은 행동 시계에서 발생 횟수를 결정한다.
bool_t Resolve_ValtanPatternEffectOccurrenceScan(
	const VALTAN_PATTERN_EFFECT_OCCURRENCE_SCAN_DESC& Desc,
	vector<VALTAN_PATTERN_EFFECT_OCCURRENCE_SAMPLE>& OutSamples);

class CValtan final : public CContainerObject, public IPlayerHandGripSocketSource
{
public:
	static constexpr const tchar_t* BODY_PART_TAG = TEXT("Part_Body");
	static constexpr const tchar_t* WEAPON_PART_TAG = TEXT("Part_Weapon_R");
	static constexpr const char_t* WEAPON_SOCKET_BONE = "b_wp_r_01";

	// 발탄 인스턴스 초기화에 사용할 내비게이션 원형 태그·레벨, 추적 대상 Transform과 초기 위치·배율을 전달한다.
	typedef struct tagValtanDesc : public CContainerObject::CONTAINEROBJECT_DESC
	{
		const tchar_t* pNavigationPrototypeTag = {nullptr};
		uint32_t iPrototypeLevelIndex = {};
		shared_ptr<CTransform> pTargetTransform = {nullptr};
		float3_t vPosition = {};
		f32_t fScale = {};
		bool_t isServerAuthoritative = false;
		// 미리 복제한 분신은 Layer에서 대기한다. 서버가 활성화하기 전까지 갱신·그리기·이펙트 타깃 등록을 건너뛴다.
		bool_t bStartReplicationDormant = false;
		string strArchetypeId = "BOSS_VALTAN";
		LostArk::Shared::NET_ENTITY_ID iOwnerBossNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		f32_t fCollisionRadius = 0.f;
	} VALTAN_DESC;

	enum VALTAN_STATE
	{
		IDLE = 0x00000001,
		CHASE = 0x00000002,
		PATTERN_WINDUP = 0x00000004,
		PATTERN_ACTIVE = 0x00000008,
		PATTERN_RECOVERY = 0x00000010,
		DEAD = 0x00000020,
	};

	// 같은 스냅샷에서 보스 시계와 대상을 함께 읽는다. 대상 ID가 있어도 해당 포즈가 없으면 그 대상의 큐를 건너뛴다.
	// ClientReplication.cpp의 ClientReplicationDetail::Resolve_ValtanPatternTargetSnapshotPose에서 bHasFinitePose·fYawDegrees 필드에 값을 기록한다.
	// Valtan_Network.cpp의 CValtan::Apply_NetworkState에서 iNetEntityId 값을 읽는다.
	struct PATTERN_TARGET_SNAPSHOT_POSE final
	{
		LostArk::Shared::NET_ENTITY_ID iNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		float3_t vPosition = {};
		f32_t fYawDegrees = 0.f;
		bool_t bHasFinitePose = false;
	};

public:
	virtual void Update_Priority(f32_t fTimeDelta) override;
	// 재정의하는 가상 함수 · CGameObject::Update
	virtual void Update(f32_t fTimeDelta) override;
	virtual void Update_Late(f32_t fTimeDelta) override;
	virtual HRESULT Render() override;

public:
	// 장갑판은 몸체 골격으로 스키닝한다. 배열 순서가 달라도 고정 비트로 서버 부위 상태를 찾는다.
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Ready_ArmorParts (iStateMask에 armorPart.stateMask 전달)
	static wstring_t Build_ArmorModelPrototypeTag(uint32_t iStateMask, string_view archetypeId = "BOSS_VALTAN");
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Ready_ArmorParts (iStateMask에 armorPart.stateMask 전달)
	static wstring_t Build_ArmorPartTag(uint32_t iStateMask);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot
	void Trigger_HitFlash();

	// 발탄이 화면에 보이는 경우에만 전투 호버를 켜 숨은 보스에 강조가 남지 않게 한다.
	void Set_CombatHovered(bool_t hovered)
	{
		m_HitFlash.isCombatHovered = hovered && Is_PresentationVisible();
	}

	// 마지막 위치 스냅샷보다 사망 통지가 먼저 도착할 수 있다.
	// 대표 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_NetworkState
	bool_t Begin_NetworkDeathPresentation();
	// 대표 호출 위치 · Valtan_Network.cpp의 CValtan::Begin_NetworkDeathPresentation
	bool_t Is_NetworkDeathPresentationComplete() const;

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntitySpawn
	// 이 객체에 저장된 m_iState 값을 반환한다.
	uint32_t Get_State() const
	{
		return m_iState;
	}

	// m_PathFollower.Get_LastResult에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	PATH_RESULT_CODE Get_PathResult() const
	{
		return m_PathFollower.Get_LastResult();
	}

	// m_PathFollower.Get_LastExpandedNodes에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint32_t Get_PathExpandedNodes() const
	{
		return m_PathFollower.Get_LastExpandedNodes();
	}

	// m_PathFollower.Get_NumWaypoints에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	uint32_t Get_PathWaypointCount() const
	{
		return m_PathFollower.Get_NumWaypoints();
	}

	// 대표 호출 위치 · Animation_Tool.cpp의 CAnimation_Tool::Update
	// m_pBodyModelCom의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<Engine::CModel> Get_BodyModel() const
	{
		return m_pBodyModelCom;
	}

	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Move_Target
	// m_pTransformCom의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<Engine::CTransform> Get_Transform() const
	{
		return m_pTransformCom;
	}

	// 무기 소켓과 도구는 동일한 루트로 계산한다. 원본 축을 -90도 보정한 몸체 로컬 행렬에 배우 월드를 곱한다.
	// 대표 호출 위치 · Valtan_Effect.cpp의 CValtan::Update_DefaultParticles
	bool_t Try_Get_PresentationRootMatrix(float4x4_t* pOut) const;
	// 편집용 복제도 서버와 같은 페이즈별 외형을 선택할 수 있다.
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Play_ValtanStageSequence (status에 m_Preview.strPreviewAnimationStatus 전달)
	bool_t Set_LocalPreviewGhostPresentation(bool_t ghost, string& status);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Stop_SourceCinematic
	void Set_CinematicPresentationSuppressed(bool_t suppressed);

	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate
	// 현재 m_isCinematicPresentationSuppressed 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_CinematicPresentationSuppressed() const
	{
		return m_isCinematicPresentationSuppressed;
	}

	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Get_DebugValtanPresentationDiagnostic
	string Get_PresentationDiagnostic() const;
	// 늦게 받은 돌진 장면에서도 포털은 서버가 고정한 위치에 남는다.
	// 호출 위치 · EffectV2_Object.cpp의 CEffectV2Object::Resolve_TargetView
	bool_t Try_Get_PortalRushAnchorMatrices(float4x4_t* pStartOut, float4x4_t* pEndOut) const;
	// 왼손 잡기는 무기와 동일한 표현 루트에 bip001-l-hand 본을 연결한다. 대기 중인 분신에는 적용하지 않는다.
	// 재정의하는 가상 함수 · IPlayerHandGripSocketSource::Try_Get_PlayerHandGripSocketView
	bool_t Try_Get_PlayerHandGripSocketView(
		LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot, PLAYER_HAND_GRIP_SOCKET_VIEW& outView) const override;
	// 재정의하는 가상 함수 · IPlayerHandGripSocketSource::Try_Get_PlayerHandGripLocalOffset
	bool_t Try_Get_PlayerHandGripLocalOffset(
		LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot, PLAYER_HAND_GRIP_LOCAL_OFFSET& outOffset) const override;
	// 내구도가 소진된 부위의 비트만 읽어 해당 장갑판을 숨긴다.
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot
	bool_t Apply_BrokenArmorMask(uint8_t iBrokenArmorMask);
	// 월드 HUD가 서버의 기믹 상태를 읽는다.
	// 호출 위치 · WorldHealthBarView.cpp의 CWorldHealthBarView::Update
	bool_t Is_ArmorBreakAvailable() const;
	// 호출 위치 · WorldHealthBarView.cpp의 CWorldHealthBarView::Update (반환값을 remaining에 저장)
	f32_t Get_ArmorBreakFeedbackRemainingSeconds() const;
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (yawDegrees에 entity.fYawDegrees 전달)
	bool_t Apply_NetworkState(
		const float3_t& position,
		f32_t yawDegrees,
		LostArk::Shared::WORLD_ENTITY_ACTION action,
		string_view patternId,
		string_view actionId,
		uint32_t iServerTick,
		uint32_t iActionStartTick,
		uint32_t iPatternSequence,
		uint32_t iPatternStageIndex,
		const PATTERN_TARGET_SNAPSHOT_POSE& PatternTargetPose,
		const LostArk::Shared::PORTAL_RUSH_ROUTE_SNAPSHOT& PortalRushRoute,
		const LostArk::Shared::PATTERN_LANDING_SNAPSHOT& PatternLanding = {});
	// 이미 승인한 공통 연출만 풀 슬롯으로 옮긴다. 분신의 모델 호환성을 다시 확인하고 재생 커서와 이펙트는 별도로 시작한다.
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Prepare_ValtanGhostPresentationPool
	bool_t Copy_AdmittedPatternPresentationFrom(
		const CValtan& Source,
		const LostArk::Shared::GameplayDataRevision& ExpectedServerRevision,
		const Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
		string& strOutStatus);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Checkout_ValtanGhostPresentation
	bool_t Activate_ReplicatedPoolOccurrence(
		const float3_t& position, f32_t yawDegrees, bool_t bHoldBodyHiddenUntilPatternSnapshot);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Checkin_ValtanGhostPresentation
	bool_t Return_ToReplicatedPool();

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Checkout_ValtanGhostPresentation
	// 현재 m_isReplicationDormant 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_ReplicationDormant() const
	{
		return m_isReplicationDormant;
	}

	// 대표 호출 위치 · Valtan.cpp의 CValtan::Update_Late
	// 복제된 발탄을 현재 화면에서 표시할 수 있는지 인스턴스의 표현 상태로 판정한다.
	bool_t Is_PresentationVisible() const
	{
		return !m_isReplicationDormant && !m_isGhostPresentationHidden && !m_isPatternBodyHidden &&
			   !m_isCinematicPresentationSuppressed;
	}

	// 애니메이션 도구는 같은 패턴 샘플러로 포즈만 확인한다. 이동과 판정, 이펙트와 소리는 진행하지 않는다.
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Apply_ValtanTimeline
	bool_t Apply_LocalPatternPresentationSample(
		LostArk::Shared::WORLD_ENTITY_ACTION patternAction,
		string_view actionId,
		f32_t fActionAgeSeconds,
		bool_t bForceAnimationEdge,
		bool_t bRebuildEffectHistory = false);
	// 액션 조합 초안은 편집용 보스에만 적용한다. 실행 중인 제품용 캐시는 유지한다.
	// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Start_ValtanPatternMasterPreview
	bool_t Stage_LocalPatternAuthoringPreview(
		const VALTAN_PATTERN_VIEW& Pattern,
		string& strOutStatus,
		bool_t selectAuthoredPhasePresentation = false,
		optional<VALTAN_PATTERN_PREVIEW_PATH> previewPath = nullopt);

	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn
	// 지금 재생 상태가 서버 실행과 별도로 편집기가 사용하는 로컬 패턴 미리보기인지 검사한다.
	bool_t Is_LocalPatternAuthoringPreview() const
	{
		return !m_isServerAuthoritative && m_bLocalPatternAuthoringPreview;
	}

	// Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Append_ValtanCombatObjectPreviewSounds에서 fTimelineStartMs·strArchetypeId 값을 읽는다.
	struct LOCAL_COMBAT_OBJECT_SOUND_EVENT final
	{
		string strOccurrenceId;
		string strArchetypeId;
		string strSourceId;
		double fTimelineStartMs = 0.0;
	};

	// 효과음도 이펙트·충돌 표시와 같은 인스턴스 시각을 사용한다.
	// 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Append_ValtanCombatObjectPreviewSounds
	// 출력 events의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	void Collect_LocalCombatObjectSoundEvents(vector<LOCAL_COMBAT_OBJECT_SOUND_EVENT>& events) const;
	// 전투 오브젝트의 시간만 이동한다. 대기 중인 보스의 애니메이션과 기존 큐는 유지한다.
	// 호출 위치 · Effect_Tool_Valtan.cpp의 CEffect_Tool::Sync_ValtanCombatObjectIndependentPreview (fActionAgeSeconds에 m_Preview.fTimeSeconds 전달)
	bool_t Apply_LocalCombatObjectAuthoringPreviewSample(
		string_view actionId, f32_t fActionAgeSeconds, bool_t bResetTransport, string& strOutStatus);
	// 시퀀서 이동과 반복 직전에 편집용 인스턴스만 되감는다. 읽어 둔 초안은 보존한다.
	// 대표 호출 위치 · Valtan_Preview.cpp의 CValtan::Stage_LocalPatternAuthoringPreview
	void Reset_LocalPatternPreviewTransport();
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Stop_ValtanTimeline
	void Reset_LocalPatternPresentationSample();
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (state에 entity.BossCombat 전달)
	bool_t Apply_BossCombatState(const LostArk::Shared::BOSS_COMBAT_SNAPSHOT& state);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot
	bool_t Apply_BossCombatEvent(const LostArk::Shared::BOSS_COMBAT_EVENT& event);
	// 선택 효과음의 재생 결과와 관계없이 오브젝트의 상태를 확정한다.
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatObjectPresentationEvent (반환값을 applied에 저장)
	// hitEffectStatus의 값을 출력 참조 outStatus로 옮긴다.
	bool_t Apply_CombatObjectPresentationEvent(
		const LostArk::Shared::S2C_COMBAT_OBJECT_PRESENTATION_EVENT& event,
		string& strOutStatus,
		bool_t* pOutVisualCommitted = nullptr);
	// 저장 후 클라이언트 연출을 모두 읽어 검증한 뒤 교체한다. 서버의 판정 시각과 타격 ID는 변경하지 않는다.
	// Reload_PatternPresentationAuthoring에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Reload_PatternBindings(string& strOutStatus);
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Initialize
	bool_t Reload_PatternPresentationAuthoring(string& strOutStatus);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldEntitySpawn (ExpectedServerRevision에 spawned.PinnedDefinitionRevision 전달)
	// Reload_PatternPresentationAuthoring_Impl에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Reload_PatternPresentationAuthoring(
		const LostArk::Shared::GameplayDataRevision& ExpectedServerRevision,
		const Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
		string& strOutStatus);
	// Reload_PatternPresentationAuthoring에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Reload_PatternSoundCues(string& strOutStatus);
	// Reload_PatternPresentationAuthoring에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Reload_CombatObjectSoundCues(string& strOutStatus);

	// 소유 객체의 m_PatternSoundSourceReceipt에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CClientReplication::Get_PrimaryValtanPatternSoundSourceReceipt(ClientReplication.cpp)
	const Client::VALTAN_PATTERN_SOUND_SOURCE_RECEIPT& Get_PatternSoundSourceReceipt() const
	{
		return m_PatternSoundSourceReceipt;
	}

	// 소유 객체의 m_PresentationGenerationReceipt에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const Client::VALTAN_PRESENTATION_GENERATION_RECEIPT& Get_PresentationGenerationReceipt() const
	{
		return m_PresentationGenerationReceipt;
	}

	// 소유 객체의 m_strServerPatternId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_ServerPatternId() const
	{
		return m_strServerPatternId;
	}

	// 소유 객체의 m_strServerActionId에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const string& Get_ServerActionId() const
	{
		return m_strServerActionId;
	}
#ifdef _DEBUG
	// 현재 실행에서만 두 표현을 비교한다. 두 경로는 동일한 서버 패턴 시계와 제품 큐 문서를 사용한다.
	static void Set_PatternEffectV1TestEnabled(bool_t bEnabled);
	// 호출 위치 · Valtan_Effect.cpp의 CValtan::Spawn_DuePatternEffectCues
	static bool_t Is_PatternEffectV1TestEnabled();

	// isVisible를 m_isNavigationDebugVisible에 저장해 이 객체의 다음 처리에서도 사용한다.
	void Set_NavigationDebugVisible(bool_t isVisible)
	{
		m_isNavigationDebugVisible = isVisible;
	}

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatDebugVisibility (bPatternHitPulse에 Visibility.bBossPatternHitPulse 전달)
	// 전투 디버그 표시를 요청한 상태를 발탄 인스턴스에 기록한다.
	void Set_CombatDebugVisibility(
		bool_t bBossBodyCollider, bool_t bPatternHitPulse, bool_t bStageGeometry, bool_t bCounterProxy)
	{
		m_isCombatColliderDebugVisible = bBossBodyCollider;
		m_isPatternHitPulseDebugVisible = bPatternHitPulse;
		m_isPatternStageGeometryDebugVisible = bStageGeometry;
		m_isCounterProxyDebugVisible = bCounterProxy;
	}
#endif
	// Release AW도 명시적으로 선택한 로컬 preview의 Stage clock만 이 표시 입력에 제출한다.
	// 애니메이션 도구에서는 사용자 지정 시각으로 타격 범위를 그린다.
	// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Update_ValtanPatternHitAreaPreview (stageActionId에 pStage->actionId 전달)
	void Set_PatternHitAreaPreview(const string& stageActionId, f32_t fStageAgeSeconds);
	// 대표 호출 위치 · Animation_Tool_ValtanPlayback.cpp의 CAnimation_Tool::Reset_ValtanPatternPreviewState
	void Clear_PatternHitAreaPreview();

private:
	enum class RAID_BGM_STATE : uint8_t
	{
		NONE,
		M05_INTRO,
		M06_PHASE_ONE,
		M07_GHOST_TRANSITION,
		M08_GHOST_PHASE,
		M09_DEATH,
	};

	uint32_t m_iState = {VALTAN_STATE::IDLE};
	f32_t m_fMoveSpeed = {3.f};
	f32_t m_fRepathTime = {};
	f32_t m_fStopDistance = {2.5f};
	bool_t m_hasLastPathGoal = {false};
	float3_t m_vLastPathGoal = {};
	wstring_t m_strNavigationPrototypeTag;
	weak_ptr<CTransform> m_pTargetTransform;
	shared_ptr<CNavigation> m_pNavigationCom = {nullptr};
	shared_ptr<Engine::CCollider> m_pColliderCom = {nullptr};
	shared_ptr<CModel> m_pBodyModelCom = {nullptr};
	shared_ptr<Engine::CTransform> m_pBodyVisualRootCom = {nullptr};
	// 누락된 장갑판은 해당 비트만 비운다. 이후 장갑판의 서버 비트는 그대로 사용한다.
	unordered_map<uint32_t, wstring_t> m_ArmorPartTagsByStateMask;
	LostArk::Shared::BOSS_COMBAT_SNAPSHOT m_BossCombatState;
	bool_t m_hasBossCombatState = false;
	// 3페이즈 재배치 중에 부위 그리기만 일시 중단한다. 생존과 피해 판정은 서버가 계속 처리한다.
	bool_t m_isGhostPresentationHidden = false;
	bool_t m_isCinematicPresentationSuppressed = false;
	// 패턴이 몸체 표시를 끈 구간에도 이펙트 시계는 유지한다.
	bool_t m_isPatternBodyHidden = false;
	uint8_t m_iBrokenArmorMask = 0u;
	uint64_t m_iLastBossCombatEventSequence = 0u;
	uint32_t m_iArmorBreakFeedbackPartMask = 0u;
	f32_t m_fArmorBreakFeedbackRemainingSeconds = 0.f;
	DEFERRED_EMISSIVE_OVERRIDE m_HitFlash;
	f32_t m_fHitFlashRemainingSeconds = {0.f};
	CNavPathFollower m_PathFollower;
	uint32_t m_iPrototypeLevelIndex = {};
	bool_t m_isServerAuthoritative = false;
	bool_t m_isReplicationDormant = false;
	// 포털 돌진은 첫 300ms 동안 몸체를 숨긴다. 생성 패킷에는 시각이 없으므로 첫 패턴 스냅샷까지 숨김을 유지한다.
	bool_t m_bHoldSpawnBodyHiddenUntilPatternSnapshot = false;
	bool_t m_bGhostPortalRoutePresentationActive = false;
	f32_t m_fGhostPortalRoutePresentationAgeSeconds = 0.f;
	string m_strArchetypeId = "BOSS_VALTAN";
	// 네트워크 ID는 m_strArchetypeId에 남긴다. 이 ID는 교체가 끝난 몸체·무기·장갑판 묶음을 가리킨다.
	string m_strPresentationPartArchetypeId = "BOSS_VALTAN";

	// Valtan_Effect.cpp의 CValtan::Update_DefaultParticles에서 strOccurrenceId 값을 읽는다.
	struct DEFAULT_PARTICLE_OCCURRENCE final
	{
		string strOccurrenceId;
		uint64_t iWorldRootHandle = 0u;
	};

	vector<DEFAULT_PARTICLE_OCCURRENCE> m_DefaultParticleOccurrences;
	bool_t m_bDefaultParticlesAttempted = false;
	LostArk::Shared::NET_ENTITY_ID m_iOwnerBossNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	bool_t m_isRaidBgmEnabled = false;
	uint64_t m_iRaidBgmOwnershipGeneration = 0u;
	f32_t m_fRaidBgmNaturalTailRemainingSeconds = 0.f;
	CDeathPresentationClock m_DeathPresentationClock;
	uint32_t m_iDeathAnimationIndex = (numeric_limits<uint32_t>::max)();
	bool_t m_hasObservedEntrancePattern = false;
	RAID_BGM_STATE m_eRaidBgmState = RAID_BGM_STATE::NONE;

	// 패턴 시계는 Apply_NetworkState에서 확정한다. Update에서는 이 버퍼의 위치와 방향만 보간한다.
	// Valtan_Network.cpp의 CValtan::Queue_NetworkTransformSample에서 fYawDegrees·iServerTick 필드에 값을 기록한다.
	// Valtan_Network.cpp의 CValtan::Update_NetworkTransform에서 fYawDegrees 값을 읽는다.
	struct NETWORK_TRANSFORM_SAMPLE
	{
		uint32_t iServerTick = 0u;
		float3_t vPosition = {};
		f32_t fYawDegrees = 0.f;
	};

	static constexpr size_t NETWORK_SAMPLE_CAPACITY = 8u;
	NETWORK_TRANSFORM_SAMPLE m_NetworkSamples[NETWORK_SAMPLE_CAPACITY] = {};
	size_t m_iNetworkSampleCount = 0u;
	f32_t m_fPlaybackServerTick = 0.f;
	f32_t m_fPresentationYawDegrees = 0.f;
	bool_t m_hasNetworkTransformState = false;
	string m_strServerPatternId;
	string m_strServerActionId;
	uint32_t m_iLastServerTick = 0u;
	uint32_t m_iServerActionStartTick = 0u;
	uint32_t m_iServerPatternSequence = 0u;
	uint32_t m_iServerPatternStageIndex = 0u;
	f32_t m_fServerActionAgeSeconds = 0.f;
	bool m_ChargeAfterimageEnabled = false;
	// 패턴이 발생한 순간 서버가 지정한 방향을 한 번 저장한다.
	f32_t m_fServerPatternFacingYawDegrees = 0.f;
	// 움직이는 아레나 루트에는 가장 최근에 수락한 서버 방향을 쓴다.
	f32_t m_fServerPatternCurrentYawDegrees = 0.f;
	// 패턴 순번과 대상 ID가 모두 일치하는 동안만 해당 스냅샷의 포즈로 가상 앵커를 계산한다.
	LostArk::Shared::NET_ENTITY_ID m_iServerPatternTargetNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	uint32_t m_iServerPatternTargetPoseSequence = 0u;
	float3_t m_vServerPatternTargetSnapshotPosition = {};
	f32_t m_fServerPatternTargetSnapshotYawDegrees = 0.f;
	bool_t m_bHasServerPatternTargetSnapshotPose = false;
	bool_t m_bServerPatternTargetIdentityStable = false;
	LostArk::Shared::NET_ENTITY_ID m_iServerCurrentPatternTargetNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
	bool_t m_bHasServerCurrentPatternTargetPose = false;
	LostArk::Shared::PORTAL_RUSH_ROUTE_SNAPSHOT m_PortalRushRoute;
	// 해당 패턴에서 서버가 확정한 착지 지점이다.
	LostArk::Shared::PATTERN_LANDING_SNAPSHOT m_PatternLanding;

	// 하나의 복합 연출은 루트 핸들 하나를 공유한다. 대상 ID를 유지하면서 고정 틱에 맞춰 방향을 갱신한다.
	// Valtan_Effect.cpp의 CValtan::Spawn_DuePatternEffectCues에서 LocalTransform·bAllowTargetChanges 필드에 값을 기록한다.
	struct PATTERN_TARGET_FOLLOW_EFFECT_ROOT final
	{
		uint64_t iWorldRootHandle = 0u;
		uint32_t iPatternSequence = 0u;
		LostArk::Shared::NET_ENTITY_ID iTargetNetEntityId = LostArk::Shared::INVALID_NET_ENTITY_ID;
		float3_t vArenaCenter = {};
		bool_t bAllowTargetChanges = false;
		EFFECT_TRANSFORM_DESC LocalTransform{};
		VALTAN_PATTERN_EFFECT_SCALE_POLICY eScalePolicy = VALTAN_PATTERN_EFFECT_SCALE_POLICY::OWNER_RELATIVE;
		float3_t vWorldScale{1.f, 1.f, 1.f};
	};

	// 현재 대상을 따라가는 루트만 매 프레임 순회한다. 대상이 사라진 행은 마지막 승인 위치와 핸들을 기준으로 정리하고 다른
	// 효과의 루트는 계속 갱신한다.
	vector<PATTERN_TARGET_FOLLOW_EFFECT_ROOT> m_PatternTargetFollowEffectRoots;
	// 편집 화면에서는 타임라인을 샘플링할 때만 고정된 대상을 추적한다.
	weak_ptr<CTransform> m_LocalPreviewFollowTarget;
	bool_t m_bLocalPreviewUsesSceneTarget = false;
	bool_t m_bLocalPreviewTargetFollowClockValid = false;
	f32_t m_fLocalPreviewTargetFollowClockSeconds = 0.f;
	vector<PATTERN_TARGET_FOLLOW_EFFECT_ROOT> m_LocalPreviewTargetFollowEffectRoots;
	size_t m_iPatternPresentationClipOccurrenceIndex = (numeric_limits<size_t>::max)();
	// 스테이지 동작 ID로 클립 체인을 찾는다. 명시적으로 빈 체인은 직전 포즈를 유지하고 누락된 동작은 카탈로그에서 찾는다.
	unordered_map<string, vector<BOSS_PATTERN_ANIMATION_CLIP>> m_PatternClipByActionId;

	// Valtan_Preview.cpp의 CValtan::Stage_LocalPatternAuthoringPreview에서 참조하는 자료형이다.
	struct PATTERN_BODY_VISIBILITY_WINDOW final
	{
		uint32_t iHiddenFromMs = 0u;
		uint32_t iHiddenToMs = 0u;
	};

	// 제품의 몸체 숨김 구간은 행동 ID로 찾는다. 매 프레임 전체 큐를 훑지 않고 현재 행동이 지정한 시작·끝 ms만
	// 확인한다.
	unordered_map<string, PATTERN_BODY_VISIBILITY_WINDOW> m_PatternBodyVisibilityByActionId;
	// 잡기 타격은 같은 손 오프셋을 쓴다. 같은 틱에 후속 동작으로 전환해도 대상 위치가 튀지 않게 한다.
	optional<PLAYER_HAND_GRIP_LOCAL_OFFSET> m_PlayerHandGripLocalOffset;
	bool_t m_bLocalPatternAuthoringPreview = false;
	// 로컬 초안에서 행동 ID로 그 단계의 클립 목록을 찾은 뒤 발생 순서로 샘플한다. 같은 원본 클립인 행도 시작 오프셋과
	// 구간을 각각 보존한다.
	unordered_map<string, vector<BOSS_PATTERN_ANIMATION_CLIP>> m_LocalPreviewClipByActionId;
	// 행동별로 이펙트 큐를 모아 현재 단계의 후보만 확인한다. 안쪽 vector에는 동일 자산의 여러 발생이 각자 원본
	// 시각과 핸들 정책을 가진 채 남는다.
	unordered_map<string, vector<VALTAN_PATTERN_EFFECT_CUE>> m_LocalPreviewEffectCuesByActionId;
	// 미리보기 행동 ID에서 단계 순번을 찾는다. 현재 행동이 로컬 초안에 있는지 확인한 뒤에만 그 단계의 클립·편집 시각을
	// 사용한다.
	unordered_map<string, uint32_t> m_LocalPreviewStageIndexByActionId;
	// 행동 ID로 해당 단계가 패턴 전체에서 시작하는 ms를 찾는다. 클립 안에서 잰 초를 타임라인 전체의 ms로 옮길 때
	// 이 오프셋을 쓴다.
	unordered_map<string, uint32_t> m_LocalPreviewStageStartMsByActionId;
	// 같은 행동의 로컬 재생 시각을 구간 끝으로 제한할 때 쓸 단계 길이다. 시작 ms와 길이를 분리해 시각과 지속 시간을
	// 혼용하지 않는다.
	unordered_map<string, uint32_t> m_LocalPreviewStageDurationMsByActionId;

	// Valtan_Preview.cpp의 CValtan::Stage_LocalPatternAuthoringPreview에서 bArenaCenterPivot·bHasResponseScale 필드에 값을 기록한다.
	struct LOCAL_PATTERN_AIM_WINDOW final
	{
		uint32_t iEndMs = 0u;
		bool_t bTrack = false;
		bool_t bArenaCenterPivot = false;
		bool_t bHasResponseScale = false;
		f32_t fResponseScale = 1.f;
	};

	unordered_map<string, LOCAL_PATTERN_AIM_WINDOW> m_LocalPreviewAimByActionId;
	string m_strLocalPreviewAimActionId;
	uint64_t m_iLocalPreviewAimElapsedTicks = 0u;
	f32_t m_fLocalPreviewAimYawDegrees = 0.f;
	f32_t m_fLocalPreviewAimInitialYawDegrees = 0.f;
	bool_t m_bLocalPreviewAimInitialized = false;
	bool_t m_bLocalPreviewAimSeedsTarget = false;
	unordered_map<string, PATTERN_BODY_VISIBILITY_WINDOW> m_LocalPreviewBodyVisibilityByActionId;
	unordered_map<string, f32_t> m_LocalPreviewPortalRushDistanceByActionId;
	unordered_map<string, float3_t> m_LocalPreviewArenaCenterAnchors;
	LostArk::Shared::PATTERN_LANDING_SNAPSHOT m_LocalPreviewPatternLanding;

	// Valtan_Preview.cpp의 CValtan::Stage_LocalPatternAuthoringPreview에서 iAtMs·strPresentationEventId 필드에 값을 기록한다.
	// Valtan_Preview.cpp의 CValtan::Collect_LocalCombatObjectSoundEvents에서 strPresentationEventId 값을 읽는다.
	struct LOCAL_PATTERN_COMBAT_OBJECT_EVENT final
	{
		string strPresentationEventId;
		uint32_t iAtMs = 0u;
	};

	// Valtan_Preview.cpp의 CValtan::Stage_LocalPatternAuthoringPreview에서 Hits·bArenaCenterOrigin 필드에 값을 기록한다.
	// Valtan_CombatObject.cpp의 CValtan::Sync_LocalPatternCombatObjectPreview에서 PresentationEvents·bArmedEffectOwnsTerminal 값을 읽는다.
	// 객체를 만들기 전에 행동에서 읽은 타격·연출 시간표다. 하나의 정의로 여러 개체가 생성될 수 있어 실행 중 위치와
	// 핸들은 각 인스턴스가 맡는다.
	struct LOCAL_PATTERN_COMBAT_OBJECT_TEMPLATE final
	{
		string strOwnerActionId;
		uint32_t iOwnerStageStartMs = 0u;
		uint32_t iTemplateOrdinal = 0u;
		string strCombatObjectArchetypeId;
		string strClientVisualId;
		string strActiveEffectAssetId;
		string strTerminalEffectAssetId;
		string strArmedEffectAssetId;
		string strArmedPresentationEventId;
		bool_t bStopActiveOnHit = false;
		bool_t bStopActiveOnArmed = false;
		bool_t bArmedEffectOwnsTerminal = false;
		bool_t bOwnerHitChain = false;
		uint32_t iChainDelayMs = 0u;
		f32_t fCoverRadiusM = 0.f;
		f32_t fChainConeLength = 0.f;
		f32_t fChainConeAngleDegrees = 0.f;
		f32_t fChainForwardOffsetM = 0.f;
		f32_t fChainRightOffsetM = 0.f;
		f32_t fChainYawOffsetDegrees = 0.f;
		// 연쇄 타격이 발생할 패턴 기준 시각을 목록으로 보관한다. 한 객체가 여러 번 맞힐 수 있어 첫 타격이나 마지막 타격
		// 하나로 줄이지 않는다.
		vector<uint32_t> ChainHitPatternClocks;
		uint32_t iCount = 0u;
		f32_t fRadiusM = 0.f;
		f32_t fStartAngleDegrees = 0.f;
		f32_t fAngleStepDegrees = 0.f;
		uint32_t iFirstSpawnOffsetMs = 0u;
		uint32_t iLifetimeMs = 0u;
		// ARENA_CENTER 사격은 아레나 중심 위치에 월드 기준 각도를 적용한다.
		bool_t bArenaCenterOrigin = false;
		vector<LOCAL_PATTERN_COMBAT_OBJECT_EVENT> PresentationEvents;
		vector<VALTAN_COMBAT_OBJECT_HIT_VIEW> Hits;
	};

	// Valtan_CombatObject.cpp의 CValtan::Sync_LocalPatternCombatObjectPreview에서 Template·fYawDegrees 필드에 값을 기록한다.
	// Valtan_CombatObject.cpp의 CValtan::Sync_LocalPatternCombatObjectPreview에서 Template·fChainArmedPatternMs 값을 읽는다.
	// 한 번 생성한 전투 객체의 순번·위치·방향과 활성 효과 핸들을 묶는다. 같은 원형을 여러 번 소환해도 정지 때 서로의
	// 잔여 효과를 끄지 않는다.
	struct LOCAL_PATTERN_COMBAT_OBJECT_INSTANCE final
	{
		LOCAL_PATTERN_COMBAT_OBJECT_TEMPLATE Template;
		uint32_t iOrdinal = 0u;
		float3_t vPosition = {};
		f32_t fYawDegrees = 0.f;
		uint64_t iActiveHandle = 0u;
		uint64_t iArmedHandle = 0u;
		uint64_t iChainTerminalHandle = 0u;
		double fChainArmedPatternMs = -1.0;
		double fChainExplosionPatternMs = -1.0;
		// 서버에서 사라진 뒤에도 잔여 효과를 재생할 수 있도록 중지 또는 초기화 시점까지 핸들을 유지한다.
		vector<uint64_t> TerminalHandles;
	};

	unordered_map<string, vector<LOCAL_PATTERN_COMBAT_OBJECT_TEMPLATE>> m_LocalPreviewCombatObjectsByActionId;
	// 원형 하나에서 여러 실제 객체가 생길 수 있다. 프레임 갱신과 정지 때 현재 발생 인스턴스들을 순회해 각자의 위치와
	// 활성 효과를 정리한다.
	vector<LOCAL_PATTERN_COMBAT_OBJECT_INSTANCE> m_LocalPreviewCombatObjectInstances;
	string m_strLocalPreviewCombatObjectScopeId;
	double m_fLocalPreviewCombatObjectSampleMs = -1.0;
	float3_t m_vLocalPreviewCombatObjectBossPosition = {};
	f32_t m_fLocalPreviewCombatObjectBossYawDegrees = 0.f;
	string m_strLocalPreviewCombatObjectStatus;
	string m_strLocalPreviewPatternId;
	string m_strLocalPreviewActionId;
	bool_t m_bLocalPreviewV2StageRetired = false;
	uint32_t m_iLocalPreviewStageIndex = 0u;
	uint32_t m_iLocalPreviewEffectGeneration = 0u;
	// 패턴 큐·카탈로그·루트·본 앵커가 모두 확인된 뒤 동작 ID별 이펙트 목록을 교체한다.
	unordered_map<string, vector<VALTAN_PATTERN_EFFECT_CUE>> m_PatternEffectCuesByActionId;
	// 제품 큐 문서와 동일한 패턴에서 읽은 값이다.
	unordered_map<string, float3_t> m_PatternArenaCenterAnchors;
	unordered_set<string> m_PatternNearestAimActions;
	unordered_set<string> m_AttemptedPatternEffectOccurrenceKeys;
	bool_t m_bPatternEffectCueScanAgeValid = false;
	f32_t m_fPatternEffectCueScanAgeSeconds = 0.f;
	// 보스 음성과 타격음은 이펙트와 별개로 재생 시도와 발생 시각을 기록한다.
	unordered_map<string, vector<VALTAN_PATTERN_SOUND_CUE>> m_PatternSoundCuesByActionId;
	// 소리 목록과 동시에 갱신한다. 도구가 서버 재생을 요청하기 전에 원본이 바뀌었는지 대조한다.
	Client::VALTAN_PATTERN_SOUND_SOURCE_RECEIPT m_PatternSoundSourceReceipt;
	// 게시된 연출과 서버 개정 번호의 대응을 보관한다. 패턴 소리의 원본 확인 정보는 별도로 유지한다.
	Client::VALTAN_PRESENTATION_GENERATION_RECEIPT m_PresentationGenerationReceipt;
	unordered_set<string> m_AttemptedPatternSoundOccurrenceKeys;
	bool_t m_bPatternSoundCueScanAgeValid = false;
	f32_t m_fPatternSoundCueScanAgeSeconds = 0.f;
	unordered_map<string, VALTAN_COMBAT_OBJECT_SOUND_CUE> m_CombatObjectSoundCuesBySource;
	uint64_t m_iLastCombatObjectPresentationEventSequence = 0u;
	// 종료 이벤트를 기다리는 발생 ID별로 서버 시작 틱을 보관한다.
	unordered_map<uint64_t, uint32_t> m_ArmedCombatObjectTerminalOwners;
	// 이 보스를 표시하는 모든 클라이언트에 카메라 흔들림을 적용한다.
	unordered_map<string, vector<VALTAN_PATTERN_SHAKE_CUE>> m_PatternShakeCuesByActionId;
	unordered_set<string> m_AttemptedPatternShakeOccurrenceKeys;
	bool_t m_bPatternShakeCueScanAgeValid = false;
	f32_t m_fPatternShakeCueScanAgeSeconds = 0.f;

	// 서버 판정의 표시용 복사본이다. 현재 스테이지 ID로 와이어 모양을 찾는다.
	// Valtan_Debug.cpp의 CValtan::Load_PatternHitAreaDebug에서 AttackContacts·HitOffsetsMs 필드에 값을 기록한다.
	// Valtan_Debug.cpp의 CValtan::Draw_PatternHitAreaDebug에서 HitOffsetsMs·bHasCounterProxy 값을 읽는다.
	struct PATTERN_HIT_AREA_DEBUG
	{
		string strHitShape;
		f32_t fOuterRadius = 0.f;
		f32_t fInnerRadius = 0.f;
		f32_t fAngleDegrees = 0.f;
		f32_t fLength = 0.f;
		f32_t fHalfWidth = 0.f;
		uint32_t iHitCount = 0u;
		uint32_t iHitIntervalMs = 0u;
		uint32_t iHitDelayMs = 0u;
		uint32_t iStageDurationMs = 0u;
		// 하나의 타격 영역에 여러 순간 타격이 있을 수 있다. 각 오프셋을 단계 기준 ms로 유지해 디버그 표시가 실제 타격
		// 시각에만 켜지게 한다.
		vector<uint32_t> HitOffsetsMs;
		vector<LostArk::Shared::ATTACK_HIT_TEMPLATE> AttackContacts;
		bool_t bContactAnchorSupported = true;
		f32_t fContactAnchorForwardM = 0.f;
		f32_t fContactAnchorRightM = 0.f;
		f32_t fContactAnchorYawDegrees = 0.f;
		bool_t bHasActivation = false;
		uint32_t iActivationStartMs = 0u;
		uint32_t iActivationLifetimeMs = 0u;
		// 준비 구간 내내 플레이어 공격을 받는 부위다. 보스 공격 범위와 구분해 그린다.
		bool_t bHasCounterProxy = false;
		string strCounterProxyKind = "BOSS_LOCAL_CIRCLE";
		f32_t fCounterProxyForwardOffsetM = 0.f;
		f32_t fCounterProxyRightOffsetM = 0.f;
		f32_t fCounterProxyRadiusM = 0.f;
		f32_t fCounterProxyArcDegrees = 0.f;
	};

	bool_t m_isNavigationDebugVisible = {false};
	bool_t m_isCombatColliderDebugVisible = {false};
	bool_t m_isPatternHitPulseDebugVisible = {true};
	bool_t m_isPatternStageGeometryDebugVisible = {true};
	bool_t m_isCounterProxyDebugVisible = {true};
	bool_t m_isPatternHitAreaDebugLoadAttempted = {false};
	unordered_map<string, PATTERN_HIT_AREA_DEBUG> m_PatternHitAreaByActionId;
	unordered_map<string, PATTERN_HIT_AREA_DEBUG> m_LocalPreviewHitAreaByActionId;
	string m_strPreviewHitActionId;
	f32_t m_fPreviewHitAgeSeconds = {0.f};

private:
	// 부모의 표시 상태와 이동을 결정한 뒤 컨테이너가 파츠를 갱신한다.
	void Update_PresentationTimers(f32_t fTimeDelta);
	void Update_HitFlash(f32_t fTimeDelta);
	void Update_ReplicatedMotion(f32_t fTimeDelta);
	void Update_LocalChase(const shared_ptr<CTransform>& target, f32_t fTimeDelta);
	void Stop_LocalChase();
	void Update_ChargeAfterimage();
	void Submit_PresentationDebug();

	// Initialize가 사용하는 복제본 전용 값과 부착 순서.
	bool Prepare_Descriptor(VALTAN_DESC& desc);
	HRESULT Ready_Components(f32_t collisionRadius);
	HRESULT Ready_PartObjects();
	HRESULT Ready_Body();
	HRESULT Ready_Weapon();
	void Ready_PatternPresentation();
	void Ready_ArmorParts();

	// 호출 위치 · Valtan_Pattern.cpp의 CValtan::Reload_PatternPresentationAuthoring
	bool_t Reload_PatternPresentationAuthoring_Impl(
		const LostArk::Shared::GameplayDataRevision* pExpectedServerRevision,
		const Client::VALTAN_PRESENTATION_GENERATION_RECEIPT* pExpectedReceipt,
		string& strOutStatus);
	// 대표 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_BossCombatState
	// requiredPattern의 Stages 값을 입력으로 사용한다.
	bool_t Replace_PresentationPartGroup(
		string_view presentationArchetypeId,
		string& strOutStatus,
		const VALTAN_PATTERN_VIEW* requiredPattern = nullptr);
	// 서버가 파괴를 확정한 비트와 일치하는 장갑판만 숨긴다.
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Refresh_ArmorPartVisibility (iStateMask에 armorPart.stateMask 전달)
	void Set_ArmorPartVisible(uint32_t iStateMask, bool_t isVisible);
	// 대표 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_BossCombatState
	void Refresh_ArmorPartVisibility();

public:
	// 대표 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	static bool Has_StageEnvironmentOwners();
	// 대표 호출 위치 · ClientWorldFrame.cpp의 CScenePresentation::Update_World
	// 출력 samples의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	static void Collect_StageEnvironmentSamples(vector<BOSS_STAGE_ENVIRONMENT_SAMPLE>& samples);
	// 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Update_CinematicCamera (actionId에 input.strStageActionId 전달)
	static bool_t Get_ActiveStageCameraInvocations(string_view actionId, vector<BOSS_STAGE_CAMERA_SAMPLE>& cameras);

private:
	// 대표 호출 위치 · Valtan_Preview.cpp의 CValtan::Stage_LocalPatternAuthoringPreview
	void Register_StageEnvironmentOwner();
	void Load_PatternBindings();
	// 호출 위치 · Valtan_Pattern.cpp의 CValtan::Reload_PatternPresentationAuthoring_Impl
	bool_t Reload_PatternBindings_WhileAdmitted(string& strOutStatus);
	// 호출 위치 · Valtan_Pattern.cpp의 CValtan::Reload_PatternPresentationAuthoring_Impl
	bool_t Reload_PlayerHandGripLocalOffset_WhileAdmitted(string& strOutStatus);
	// 대표 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_NetworkState
	bool_t Apply_PatternPresentationSample(
		string_view actionId,
		string_view fallbackClipName,
		f32_t fActionAgeSeconds,
		bool_t bAnimationEdgeChanged,
		size_t iCurrentClipOccurrenceIndex,
		size_t& iOutClipOccurrenceIndex);
	// 대표 호출 위치 · Valtan.cpp의 CValtan::~CValtan
	void Stop_DefaultParticles();
	// 본의 단위 배율을 분리한 뒤 현재 배우의 좌표계에서 발생 루트를 만든다.
	bool_t Build_DefaultParticleRoot(
		const float4x4_t& ownerWorld, const BOSS_DEFAULT_PARTICLE_ENTRY& particle, float4x4_t& root) const;
	void Update_DefaultParticles(f32_t fTimeDelta);
	void Load_PatternEffectCues();
	// 호출 위치 · Valtan_Pattern.cpp의 CValtan::Reload_PatternPresentationAuthoring_Impl
	bool_t Reload_PatternEffectCues_WhileAdmitted(string& strOutStatus);
	// 대표 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_NetworkState
	void Spawn_DuePatternEffectCues(f32_t fActionAgeSeconds);
	// 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_NetworkState
	void Update_PatternTargetFollowEffectRoots();
	// 호출 위치 · Valtan_Preview.cpp의 CValtan::Apply_LocalPatternPresentationSample
	void Update_LocalPreviewPatternAim(string_view actionId, f32_t fActionAgeSeconds);
	// 호출 위치 · Valtan_Preview.cpp의 CValtan::Apply_LocalPatternPresentationSample
	void Update_LocalPreviewTargetFollowEffectRoots(f32_t fPreviewTimelineSeconds);
	// 대표 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_NetworkState
	void Detach_PatternTargetFollowEffectRoots();
	// 대표 호출 위치 · Valtan_Preview.cpp의 CValtan::Apply_LocalPatternPresentationSample
	bool_t Sync_LocalPatternCombatObjectPreview(
		string_view actionId, f32_t fActionAgeSeconds, string& strOutStatus, bool_t bIndependentOwnerOnly = false);
	// 준비 도중 생성한 핸들을 해제하고 도구에 마지막 오류를 남긴다.
	bool_t Reject_CombatObjectPreview(const string& status);
	void Stop_LocalPatternCombatObjectPreview();
	// 호출 위치 · Valtan_CombatObject.cpp의 CValtan::Sync_LocalPatternCombatObjectPreview
	void Update_LocalPreviewCombatObjectHitChains(double fPatternAgeMs);
	void Load_PatternSoundCues();
	// 호출 위치 · Valtan_Pattern.cpp의 CValtan::Reload_PatternPresentationAuthoring_Impl
	bool_t Reload_PatternSoundCues_WhileAdmitted(string& strOutStatus);
	// 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_NetworkState
	void Spawn_DuePatternSoundCues(f32_t fActionAgeSeconds);
	void Load_CombatObjectSoundCues();
	// 호출 위치 · Valtan_Pattern.cpp의 CValtan::Reload_PatternPresentationAuthoring_Impl
	bool_t Reload_CombatObjectSoundCues_WhileAdmitted(string& strOutStatus);
	void Load_PatternShakeCues();
	// 호출 위치 · Valtan_Pattern.cpp의 CValtan::Reload_PatternPresentationAuthoring_Impl
	bool_t Reload_PatternShakeCues_WhileAdmitted(string& strOutStatus);
	// 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_NetworkState
	void Spawn_DuePatternShakeCues(f32_t fActionAgeSeconds);
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Initialize
	void Load_PatternHitAreaDebug();
	// 호출 위치 · Valtan.cpp의 CValtan::Update_Late
	void Draw_PatternHitAreaDebug() const;
	// 호출 위치 · Valtan.cpp의 CValtan::Update_LocalChase (반환값을 eResult에 저장)
	PATH_RESULT_CODE Request_PathToTarget(fvector_t vGoalPosition);
	// 호출 위치 · Valtan.cpp의 CValtan::Update_LocalChase
	void Set_ChaseState(bool_t isChasing);
	// 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_NetworkState
	void Queue_NetworkTransformSample(const float3_t& position, f32_t yawDegrees, uint32_t iServerTick);
	// 호출 위치 · Valtan.cpp의 CValtan::Update_ReplicatedMotion
	void Update_NetworkTransform(f32_t fTimeDelta);
	// 대표 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_NetworkState
	void Update_RaidBgm(LostArk::Shared::WORLD_ENTITY_ACTION action, string_view patternId, string_view actionId);
	// 호출 위치 · Valtan_Cues.cpp의 CValtan::Update_RaidBgm (nextState에 RAID_BGM_STATE::M09_DEATH 전달)
	void Transition_RaidBgm(RAID_BGM_STATE nextState);
	// 대표 호출 위치 · Valtan_Network.cpp의 CValtan::Return_ToReplicatedPool
	void Reset_ReplicatedOccurrenceState();
	// 대표 호출 위치 · Valtan_Network.cpp의 CValtan::Apply_NetworkState
	void Update_PatternBodyVisibilityAtAge(
		const string& actionId, f32_t actionAgeSeconds, bool_t bGhostPortalRushStage);
	// 호출 위치 · Valtan.cpp의 CValtan::Update
	void Update_GhostPortalRoutePresentation(f32_t fTimeDelta);
	unordered_map<string, BOSS_STAGE_ENVIRONMENT_SAMPLE> m_StageEnvironments;
	unordered_map<string, BOSS_STAGE_ENVIRONMENT_SAMPLE> m_LocalStageEnvironments;
	f32_t m_fLocalStageEnvironmentClockMs = 0.f;

private:
	// 호출 위치 · Valtan.cpp의 CValtan::Create
	CValtan(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CValtan();
	// 호출 위치 · Valtan.cpp의 CValtan::Create
	virtual HRESULT Initialize_Prototype() override;
	// 호출 위치 · Valtan.cpp의 CValtan::Clone
	virtual HRESULT Initialize(void* pArg) override;
	// 호출 위치 · Loading_BossValtan.cpp의 CLoading_BossValtan::Ensure_Prototypes
	static unique_ptr<CValtan> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	virtual shared_ptr<CPrototype> Clone(void* pArg) override;
};

NS_END
