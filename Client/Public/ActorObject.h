#pragma once

// NPC·몬스터·쿠크 보스가 공유하는 모델·애니메이션·렌더링 계약과 네트워크 위치·회전 보간을 정의한다.

#include "Client_Defines.h"
#include "DeferredMaterialRenderUtils.h"
#include "GameObject.h"

NS_BEGIN(Engine)
class CShader;
class CModel;
class CCollider;
NS_END
NS_BEGIN(Client)
enum class ANIMATION_BONE_TARGET : uint8_t;
struct ANIMATION_MODEL_TARGET_VIEW;
// ActorObject.h의 CActorNetworkTransformInterpolator::Advance에서 fYawDegrees·vPosition 필드에 값을 기록한다.
// ActorObject.cpp의 CActorObject::Update_NetworkTransform에서 fYawDegrees·vPosition 값을 읽는다.
struct ACTOR_NETWORK_TRANSFORM_FRAME final
{
	float3_t vPosition = {};
	f32_t fYawDegrees = 0.f;
};

/* Pure fixed-tick sample buffer used directly by CActorObject and by the focused
client harness. It owns interpolation delay and shortest-arc yaw smoothing;
the GameObject owns only applying the resulting frame to CTransform. */
class CActorNetworkTransformInterpolator final
{
private:
	// ActorObject.h의 CActorNetworkTransformInterpolator::Push에서 fYawDegrees·iServerTick 필드에 값을 기록한다.
	// ActorObject.h의 CActorNetworkTransformInterpolator::Advance에서 fYawDegrees·vPosition 값을 읽는다.
	struct SAMPLE final
	{
		uint32_t iServerTick = 0u;
		float3_t vPosition = {};
		f32_t fYawDegrees = 0.f;
	};

	static constexpr size_t SAMPLE_CAPACITY = 8u;
	static constexpr f32_t SERVER_TICK_HZ = 30.f;
	static constexpr f32_t INTERPOLATION_DELAY_TICKS = 2.f;
	static constexpr f32_t PLAYBACK_SNAP_TICKS = 6.f;
	static constexpr f32_t PLAYBACK_DRIFT_GAIN = 4.f;
	static constexpr f32_t TELEPORT_DISTANCE_SQ = 100.f;
	static constexpr f32_t TURN_DEGREES_PER_SECOND = 720.f;

public:
	// 호출 위치 · ActorObject.cpp의 CActorObject::Apply_NetworkState
	// m_hasState를 false로 되돌린다.
	void Reset()
	{
		m_iSampleCount = 0u;
		m_fPlaybackServerTick = 0.f;
		m_fPresentationYawDegrees = 0.f;
		m_hasState = false;
	}

	// 호출 위치 · ActorObject.cpp의 CActorObject::Apply_NetworkState
	// true 값을 m_hasState에 기록한다.
	bool_t Push(const float3_t& position, const f32_t yawDegrees, const uint32_t iServerTick)
	{
		// 판단 1. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (0u == iServerTick || !std::isfinite(position.x) || !std::isfinite(position.y) ||
			!std::isfinite(position.z) || !std::isfinite(yawDegrees))
		{
			return false;
		}

		bool_t reset = !m_hasState;
		if (!reset && m_iSampleCount > 0u)
		{
			const SAMPLE& newest = m_Samples[m_iSampleCount - 1u];
			const f32_t dx = position.x - newest.vPosition.x;
			const f32_t dy = position.y - newest.vPosition.y;
			const f32_t dz = position.z - newest.vPosition.z;
			reset = dx * dx + dy * dy + dz * dz > TELEPORT_DISTANCE_SQ;
		}
		if (reset)
		{
			m_iSampleCount = 0u;
			m_fPresentationYawDegrees = yawDegrees;
			m_fPlaybackServerTick = static_cast<f32_t>(iServerTick) - INTERPOLATION_DELAY_TICKS;
		}

		if (m_iSampleCount > 0u && m_Samples[m_iSampleCount - 1u].iServerTick >= iServerTick)
		{
			SAMPLE& newest = m_Samples[m_iSampleCount - 1u];
			newest.vPosition = position;
			newest.fYawDegrees = yawDegrees;
		}
		else
		{
			if (SAMPLE_CAPACITY == m_iSampleCount)
			{
				for (size_t i = 1u; i < SAMPLE_CAPACITY; ++i)
				{
					m_Samples[i - 1u] = m_Samples[i];
				}
				--m_iSampleCount;
			}
			SAMPLE& sample = m_Samples[m_iSampleCount++];
			sample.iServerTick = iServerTick;
			sample.vPosition = position;
			sample.fYawDegrees = yawDegrees;
		}
		m_hasState = true;
		return true;
	}

	// 호출 위치 · ActorObject.cpp의 CActorObject::Update_NetworkTransform
	// outFrame.vPosition에 to.vPosition 값을 기록한다.
	bool_t Advance(const f32_t fTimeDelta, ACTOR_NETWORK_TRANSFORM_FRAME& outFrame)
	{
		// 판단 1. fTimeDelta가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!m_hasState || 0u == m_iSampleCount || !std::isfinite(fTimeDelta) || fTimeDelta < 0.f)
		{
			return false;
		}

		const f32_t oldestTick = static_cast<f32_t>(m_Samples[0u].iServerTick);
		const f32_t newestTick = static_cast<f32_t>(m_Samples[m_iSampleCount - 1u].iServerTick);
		m_fPlaybackServerTick += fTimeDelta * SERVER_TICK_HZ;
		const f32_t targetTick = newestTick - INTERPOLATION_DELAY_TICKS;
		const f32_t drift = targetTick - m_fPlaybackServerTick;
		if (std::fabs(drift) > PLAYBACK_SNAP_TICKS)
		{
			m_fPlaybackServerTick = targetTick;
		}
		else
		{
			m_fPlaybackServerTick += drift * (std::min)(1.f, PLAYBACK_DRIFT_GAIN * fTimeDelta);
		}
		m_fPlaybackServerTick = (std::max)(oldestTick, (std::min)(newestTick, m_fPlaybackServerTick));

		size_t older = m_iSampleCount - 1u;
		for (size_t i = 0u; i + 1u < m_iSampleCount; ++i)
		{
			if (m_fPlaybackServerTick <= static_cast<f32_t>(m_Samples[i + 1u].iServerTick))
			{
				older = i;
				break;
			}
		}
		const SAMPLE& from = m_Samples[older];
		const SAMPLE& to = m_Samples[(std::min)(older + 1u, m_iSampleCount - 1u)];
		outFrame.vPosition = to.vPosition;
		f32_t targetYawDegrees = to.fYawDegrees;
		if (to.iServerTick > from.iServerTick)
		{
			const f32_t ratio = (m_fPlaybackServerTick - static_cast<f32_t>(from.iServerTick)) /
								static_cast<f32_t>(to.iServerTick - from.iServerTick);
			outFrame.vPosition.x = from.vPosition.x + (to.vPosition.x - from.vPosition.x) * ratio;
			outFrame.vPosition.y = from.vPosition.y + (to.vPosition.y - from.vPosition.y) * ratio;
			outFrame.vPosition.z = from.vPosition.z + (to.vPosition.z - from.vPosition.z) * ratio;
			f32_t yawSpan = to.fYawDegrees - from.fYawDegrees;
			while (yawSpan > 180.f)
			{
				yawSpan -= 360.f;
			}
			while (yawSpan < -180.f)
			{
				yawSpan += 360.f;
			}
			targetYawDegrees = from.fYawDegrees + yawSpan * ratio;
		}

		f32_t yawDifference = targetYawDegrees - m_fPresentationYawDegrees;
		while (yawDifference > 180.f)
		{
			yawDifference -= 360.f;
		}
		while (yawDifference < -180.f)
		{
			yawDifference += 360.f;
		}
		const f32_t yawStep = TURN_DEGREES_PER_SECOND * fTimeDelta;
		if (std::fabs(yawDifference) <= yawStep)
		{
			m_fPresentationYawDegrees = targetYawDegrees;
		}
		else
		{
			m_fPresentationYawDegrees += yawDifference > 0.f ? yawStep : -yawStep;
		}
		outFrame.fYawDegrees = m_fPresentationYawDegrees;
		return true;
	}

private:
	SAMPLE m_Samples[SAMPLE_CAPACITY] = {};
	size_t m_iSampleCount = 0u;
	f32_t m_fPlaybackServerTick = 0.f;
	f32_t m_fPresentationYawDegrees = 0.f;
	bool_t m_hasState = false;
};

// Client의 공통 actor 표현 기반이다. 서버의 종류나 개별 전투 연출을 소유하지 않는다.
// 파생 타입은 도메인 상태를 직접 소유하고 아래 훅으로 공통 프레임 순서에 참여한다.
class CActorObject : public CGameObject
{
public:
	// 액터 인스턴스 초기화 입력이다. 어떤 레벨에서 모델·셰이더 원형 태그를 찾을지 지정하며, 이펙트 바인딩에는 별도의 소유자 ID를 전달한다.
	typedef struct tagActorDesc : public CGameObject::GAMEOBJECT_DESC
	{
		uint32_t iPrototypeLevelIndex = {};
		wstring_t strModelTag;
		wstring_t strShaderTag;
		// 각 도메인의 stable Effect binding owner이며 구체 타입 식별에는 쓰지 않는다.
		string strEffectV2BindingOwner;

		// 초기 clip이 없으면 실제 모델의 첫 clip을 사용해 유효한 bone pose를 만든다.
		const char_t* pIdleClip = {nullptr};
		bool_t isLoop = {true};

		float3_t vPosition = {};
		/* Degrees about Y. Town NPCs face doors and counters, not always north. */
		f32_t fYawDegree = {};
		/* Zero for non-combat NPCs; Server-replicated radius for monsters. */
		f32_t fCollisionRadius = {};
		/* Product town behavior and MapTool previews are transform-authoritative
		outside the model. Esther summons leave this false because their authored
		action chains intentionally carry root motion. */
		bool_t bSuppressRootMotion = false;
		/* Independent from root-motion policy. Server-owned town NPCs and
		monsters interpolate snapshot transforms; local previews and Esther keep
		their existing immediate-transform behavior. */
		bool_t bInterpolateNetworkTransform = false;
		// Only ordinary Server-owned town placements opt in. Combat/cinematic
		// callers retain their current pose and attachment update contract.
		bool_t bAllowOffscreenAnimationCulling = false;
		/* Inverted-hull outline in world metres; 0 disables. Only shaders that
		expose an Outline pass (esther) honour it. */
		f32_t fOutlineWidth = {};
		float4_t vOutlineColor = {1.f, 1.f, 1.f, 1.f};
		/* Optional socketed weapon: a second animated CModel prototype drawn in
		its rest pose from one bone of the body skeleton. Both fields are set
		together or neither is; a socket the body lacks fails the clone instead
		of drawing the weapon at the origin. Unit conversion is baked into the
		weapon prototype's pre-transform, so no scale travels here. */
		wstring_t strWeaponModelTag;
		const char_t* pWeaponSocketBone = {nullptr};
	} ACTOR_DESC;

public:
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_NpcTarget
	// m_pModelCom의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<Engine::CModel> Get_Model() const
	{
		return m_pModelCom;
	}
	// 대표 호출 위치 · Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Initialize
	// m_pTransformCom의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<Engine::CTransform> Get_Transform() const
	{
		return m_pTransformCom;
	}
	// 소유 객체의 m_strModelTag에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · Resolve_Archetype(EffectV2_Runtime.cpp)
	const wstring_t& Get_ModelTag() const
	{
		return m_strModelTag;
	}
	// 소유 객체의 m_strEffectV2BindingOwner에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · EFFECT_V2_TARGET::From_Actor(EffectV2_Object.cpp)
	const string& Get_EffectV2BindingOwner() const
	{
		return m_strEffectV2BindingOwner;
	}
	virtual bool_t Try_GetAnimationModelTarget(
		ANIMATION_BONE_TARGET target, ANIMATION_MODEL_TARGET_VIEW& outView) const;
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Update
	// 무기를 따로 표시하는 파생 액터가 몸체 자세를 동기화하는 가상 확장점이다. 기반 액터의 처리는 비어 있다.
	virtual void Synchronize_WeaponPose()
	{
	}
	// 대표 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
	bool_t Set_Animation(const char_t* clip, bool_t loop);
	// 대표 호출 위치 · MapTool_WorldGameplayPanels.cpp의 CMapTool::Render_WorldGameplayPanel
	bool_t Play_NetworkAction(
		const char_t* clip, bool_t loop, f32_t rate, f32_t blendSeconds, f32_t rootVerticalScale = 1.f);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot
	bool_t Play_DefaultIdle(f32_t blendSeconds = 0.12f);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot
	bool_t Apply_NetworkState(
		const float3_t& position, f32_t yawDegrees, uint32_t serverTick = 0u, bool_t snap = false);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot
	void Trigger_HitFlash();
	// 액터가 실제 화면에 표시되는 동안에만 전투 호버를 활성화해 보이지 않는 대상이 강조되지 않게 한다.
	void Set_CombatHovered(bool_t hovered);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Update_WaterpangNpcPlayer
	// visible 값을 m_bPresentationVisible에 보관한다.
	void Set_PresentationVisible(bool visible);
	// Preview는 render suppression만 빌리며 네트워크 상태와 원래 visibility를 소유하지 않는다.
	// 대표 호출 위치 · WorldSequencePlayer_Objects.cpp의 CWorldSequencePlayer::Apply_Objects
	void Acquire_CompositionPreviewSuppression();
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Release_BundlePreviewMembers
	// 조합 미리보기의 표시 억제 요청 하나를 반납한다. 카운트가 이미 0이면 더 줄이지 않는다.
	void Release_CompositionPreviewSuppression();
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Render
	// m_bPresentationVisible 조건이 켜진 경우 그리고 m_iCompositionPreviewSuppressions 값이 0u와 같은 경우 true를 반환한다.
	bool Is_PresentationVisible() const
	{
		return m_bPresentationVisible && m_iCompositionPreviewSuppressions == 0u;
	}
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatDebugVisibility (visible에 Visibility.bBossBodyCollider 전달)
	// visible 값을 m_isCombatColliderDebugVisible에 보관한다.
	void Set_CombatColliderDebugVisible(bool_t visible);
#ifdef _DEBUG
	void Set_DebugPresentationScale(f32_t scale);
	void Set_DebugPresentationOffset(const float3_t& offset);
	// 호출 위치 · RaidArenaControls.cpp의 CKoukuArenaDebugPanel::Render_EncoreRotation
	void Set_DebugPresentationYawOffset(f32_t yawDegrees);
	// 호출 위치 · CharacterPreviewPanel.cpp의 Resolve_KoukuPreviewBodyMultiplier
	// 이 객체에 저장된 m_fDebugPresentationScale 값을 반환한다.
	f32_t Get_DebugPresentationScale() const
	{
		return m_fDebugPresentationScale;
	}
	// 소유 객체의 m_vDebugPresentationOffset에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const float3_t& Get_DebugPresentationOffset() const
	{
		return m_vDebugPresentationOffset;
	}
	// 소유 객체의 m_vDebugUnadjustedPosition에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const float3_t& Get_DebugUnadjustedPosition() const
	{
		return m_vDebugUnadjustedPosition;
	}
	// 호출 위치 · RaidArenaControls.cpp의 CKoukuArenaDebugPanel::Render_EncoreRotation
	// 이 객체에 저장된 m_fDebugUnadjustedYawDegrees(도) 값을 반환한다.
	f32_t Get_DebugUnadjustedYawDegrees() const
	{
		return m_fDebugUnadjustedYawDegrees;
	}
	// 이 객체에 저장된 m_fDebugPresentationYawOffset 값을 반환한다.
	f32_t Get_DebugPresentationYawOffset() const
	{
		return m_fDebugPresentationYawOffset;
	}
#endif
	// 재정의하는 가상 함수 · CGameObject::Update
	void Update(f32_t delta) override;
	// 호출 위치 · ActorObject.cpp의 CActorObject::Submit_FinalCamera
	void Update_Late(f32_t delta) override;
	// Layer.cpp의 CLayer::Add_GameObject가 반환 비트를 읽어 이 객체를 호출할 프레임 단계 목록에 등록한다.
	uint8_t Get_UpdatePhaseMask() const override
	{
		return UPDATE_PHASE_UPDATE | UPDATE_PHASE_LATE;
	}
	// Layer.cpp의 CLayer::Add_GameObject가 이 값을 읽어 최종 카메라 기준 제출 목록에 객체를 추가할지 정한다.
	bool_t Uses_FinalCameraSubmission() const override
	{
		return true;
	}
	void Submit_FinalCamera() override;
	// 호출 위치 · ActorObject.cpp의 CActorObject::Render_Group
	HRESULT Render() override;
	HRESULT Render_Group(RENDERGROUP group) override;
	// 호출 위치 · Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Render_DeferredOverlay
	HRESULT Render_DeferredOverlay() override;
	bool_t Try_PickPresentation(const float3_t& origin, const float3_t& direction, f32_t& distance) const;

protected:
	// 초기화 실패는 Create/Clone 경계에서 정리된다. 기본 훅은 도메인 자원을 만들지 않는다.
	// 호출 위치 · ActorObject.cpp의 CActorObject::Initialize
	virtual HRESULT Initialize_Presentation(const ACTOR_DESC&)
	{
		return S_OK;
	}
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Set_Animation
	// 파생 액터가 재생 커서를 재설정할 수 있는 훅이다. 이 기반 구현은 추가 재생 상태를 변경하지 않는다.
	virtual void Reset_AnimationPlayback(bool_t networkAction)
	{
	}
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Set_Animation
	// 호출자가 알림을 전달할 때 실행되는 훅이다. 이 구현은 별도 등록 상태를 변경하지 않는다.
	virtual void On_AnimationStarted(const char_t* clip, bool_t networkAction)
	{
	}
	// 호출 위치 · ActorObject.cpp의 CActorObject::Update
	// 공통 애니메이션 갱신 직전의 파생 처리 위치다. 기본 구현은 별도 자세 보정을 하지 않는다.
	virtual void Before_AnimationUpdate(f32_t delta)
	{
	}
	// 호출 위치 · ActorObject.cpp의 CActorObject::Update
	// 공통 애니메이션 갱신 직후 파생 액터가 부착물 등을 동기화할 수 있는 훅이며 기본 본문은 비어 있다.
	virtual void After_AnimationUpdate(f32_t delta)
	{
	}
	// 호출 위치 · ActorObject.cpp의 CActorObject::Update_Late
	// 늦은 갱신 단계에서 파생 액터가 자체 연출을 진행할 때 사용하는 훅이다. 기반 구현에는 추가 처리가 없다.
	virtual void Update_LatePresentation(f32_t delta)
	{
	}
	// 호출 위치 · ActorObject.cpp의 CActorObject::Update_Late
	// 파생 액터의 표현 디버그 드로우를 제출하는 확장점이다. 기본 액터는 디버그 드로우를 제출하지 않는다.
	virtual void Submit_PresentationDebug(f32_t delta)
	{
	}
	// 호출 위치 · ActorObject.cpp의 CActorObject::Render
	// S_OK 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
	virtual HRESULT Render_Attachments()
	{
		return S_OK;
	}
	// 호출 위치 · ActorObject.cpp의 CActorObject::Can_DeferAnimationPose
	// 기본 액터는 지연 포즈 갱신을 지원하지 않는다고 반환한다. 지원하는 파생형이 이 정책을 재정의한다.
	virtual bool_t Supports_DeferredAnimationPose() const
	{
		return false;
	}
	using MODEL_VISITOR = function<void(const shared_ptr<Engine::CModel>&, const float4x4_t&)>;
	// 본체와 부착물을 같은 picking/hover phase로 묶되 부착물 소유는 파생 타입에 둔다.
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Try_PickPresentation
	virtual void Visit_PresentationModels(const MODEL_VISITOR& visit) const;
	// 일반 actor와 쿠크 보스 모두 같은 보간·기본 모델 재생·이펙트 시계를 사용한다.
	// 각 Update가 자기 모델의 pose를 결정한 뒤 collider와 이펙트를 한 번씩 갱신한다.
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Update
	void Update_ActorTransform(f32_t delta);
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Update
	void Update_DefaultAnimation(f32_t frameDelta);
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Update
	void Update_CombatCollider();
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Update
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_ActorEffects(f32_t delta);
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Update_Late
	void Submit_CombatColliderDebug();
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Render
	void Resolve_PendingAnimationPose();
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Try_GetAnimationModelTarget
	void Require_ImmediateAnimationPose() const;
	shared_ptr<Engine::CShader> m_pShaderCom;
	shared_ptr<Engine::CModel> m_pModelCom;
	shared_ptr<Engine::CCollider> m_pColliderCom;
	bool_t m_bNativeBinaryBasePass = false;
	wstring_t m_strModelTag;
	string m_strEffectV2BindingOwner;
	string m_strDefaultIdleClip;
	DEFERRED_EMISSIVE_OVERRIDE m_HitFlash;
	f32_t m_fHitFlashRemainingSeconds = 0.f;
	bool_t m_isNetworkAnimationLoop = false;
	f32_t m_fNetworkAnimationPlayRate = 1.f;
	bool_t m_bSuppressRootMotion = false;
#ifdef _DEBUG
	f32_t m_fDebugPresentationScale = 1.f;
	float3_t m_vDebugPresentationOffset = {};
	float3_t m_vDebugUnadjustedPosition = {};
	f32_t m_fDebugPresentationYawOffset = 0.f;
	f32_t m_fDebugUnadjustedYawDegrees = 0.f;
#endif
private:
	// 호출 위치 · ActorObject.cpp의 CActorObject::Initialize
	// pDesc의 fCollisionRadius·iPrototypeLevelIndex·strEffectV2BindingOwner 값을 입력으로 사용한다.
	HRESULT Ready_Components(const ACTOR_DESC* descriptor);
	// 실제 대기 동작 이름과 루트 이동 정책은 파츠가 자세를 처음 읽기 전에 확정한다.
	HRESULT Ready_DefaultAnimation(const ACTOR_DESC& desc);
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Render
	HRESULT Bind_ShaderResources();
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Initialize (position에 pDesc->vPosition 전달)
	void Apply_ImmediateTransform(const float3_t& position, f32_t yawDegrees);
	// 호출 위치 · ActorObject.cpp의 CActorObject::Update_ActorTransform
	void Update_NetworkTransform(f32_t delta);
	// 대표 호출 위치 · ActorObject.cpp의 CActorObject::Ready_DefaultAnimation
	bool_t Can_DeferAnimationPose(f32_t& radius) const;
	// 호출 위치 · ActorObject.cpp의 CActorObject::Submit_FinalCamera
	bool_t Is_AnimationEnvelopeOutsideCamera(f32_t radius) const;
	CActorNetworkTransformInterpolator m_NetworkTransformInterpolator;
	bool_t m_bInterpolateNetworkTransform = false;
	bool m_bPresentationVisible = true;
	uint32_t m_iCompositionPreviewSuppressions = 0u;
	bool_t m_isCombatColliderDebugVisible = false;
	bool_t m_bAllowOffscreenAnimationCulling = false;
	mutable bool_t m_bExternalPoseConsumer = false;
	bool_t m_bPendingAnimationPose = false;
	bool_t m_bFinalCameraSubmission = false;
	bool_t m_bDeferredLateUpdate = false;
	f32_t m_fDeferredLateDelta = 0.f;

protected:
	CActorObject(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);

public:
	// CActorObject의 멤버와 기반 클래스에 등록된 소멸 순서를 사용한다. 소멸 시 각 멤버의 자원은 선언의 역순으로 정리된다.
	virtual ~CActorObject() = default;
	// 대표 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Create
	HRESULT Initialize_Prototype() override;
	// 대표 호출 위치 · EstherSummon.cpp의 CEstherSummon::Clone
	HRESULT Initialize(void* argument) override;
	shared_ptr<CPrototype> Clone(void* argument) override = 0;
};
NS_END
