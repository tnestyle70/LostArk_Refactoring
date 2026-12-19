// 공통 actor의 모델·애니메이션과 네트워크 보간을 갱신하고 충돌체·재질·렌더링 제출을 처리한다.

#include "ActorObject.h"
#include "Client_StdDefines.h"
#include "AnimationTargetService.h"
#include "EffectV2_Runtime.h"
#include "Collider.h"
#include "GameInstance.h"
#include "Model.h"
#include "BinaryAsset/ModelAssetData.h"
#include "MapAssetRenderUtils.h"
#include "Profiler.h"
#include "Shader.h"
#include "Transform.h"

static constexpr f32_t HIT_FLASH_DURATION_SECONDS = 0.12f;
static constexpr f32_t HIT_FLASH_PEAK_INTENSITY = 4.f;
static constexpr const char_t* ROOT_MOTION_BONE = "b_root";
static constexpr int32_t ROOT_MOTION_VERTICAL_AXIS = 2;

NS_BEGIN(Client)
// 미뤄 둔 포즈를 즉시 준비한 뒤 BODY에 대응하는 모델·루트 변환을 outView에 전달한다. 대상 확인이 끝난 뒤에만 출력을 교체한다.
// 가상 호출 경로 · CActorObject::Try_GetAnimationModelTarget(ActorObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
bool_t CActorObject::Try_GetAnimationModelTarget(
	ANIMATION_BONE_TARGET target, ANIMATION_MODEL_TARGET_VIEW& outView) const
{
	Require_ImmediateAnimationPose();

	// 판단 1. staged.Model 갱신에 필요한 m_pModelCom의 조건을 먼저 확인한다. target != ANIMATION_BONE_TARGET::BODY ||
	// !m_pModelCom || !m_pTransformCom인 경우에는 false를 반환한다.
	if (target != ANIMATION_BONE_TARGET::BODY || !m_pModelCom || !m_pTransformCom)
	{
		return false;
	}

	ANIMATION_MODEL_TARGET_VIEW staged;
	staged.Model = m_pModelCom;
	staged.TargetRoot = *m_pTransformCom->Get_WorldMatrixPtr();
	staged.BoneRoot = staged.TargetRoot;
	outView = std::move(staged);

	return true;
}

// isLoop 값을 m_isNetworkAnimationLoop에 기록한다. 입력 pClipName와 false를 On_AnimationStarted에 전달한다.
bool_t CActorObject::Set_Animation(const char_t* pClipName, bool_t isLoop)
{
	Resolve_PendingAnimationPose();
	Reset_AnimationPlayback(false);

	if (!pClipName || !m_pModelCom)
	{
		return false;
	}

	m_isNetworkAnimationLoop = isLoop;
	m_pModelCom->Set_AnimationSpeed(1.f);

	if (!m_pModelCom->Set_Animation(pClipName, isLoop))
	{
		return false;
	}

	CEffectV2Runtime::Notify_Clip(
		EFFECT_V2_TARGET::From_Actor(static_pointer_cast<CActorObject>(shared_from_this())),
		pClipName);
	On_AnimationStarted(pClipName, false);

	return true;
}

// 호출 위치 · CActorObject::Play_DefaultIdle
// isLoop 값을 m_isNetworkAnimationLoop에 기록한다. 입력 fPlaybackRate를 m_pModelCom->Set_AnimationSpeed에 전달한다.
bool_t CActorObject::Play_NetworkAction(
	const char_t* pClipName,
	const bool_t isLoop,
	const f32_t fPlaybackRate,
	const f32_t fBlendSeconds,
	const f32_t fRootVerticalScale)
{
	Resolve_PendingAnimationPose();
	Reset_AnimationPlayback(true);

	m_isNetworkAnimationLoop = isLoop;

	// 판단 1. fPlaybackRate가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == pClipName || '\0' == pClipName[0] || nullptr == m_pModelCom || !std::isfinite(fPlaybackRate) ||
		fPlaybackRate < 0.1f || fPlaybackRate > 4.f || !std::isfinite(fBlendSeconds) || fBlendSeconds < 0.f ||
		fBlendSeconds > 2.f || !std::isfinite(fRootVerticalScale) || fRootVerticalScale < 0.f ||
		fRootVerticalScale > 1.f || (fRootVerticalScale != 1.f && !m_bSuppressRootMotion) ||
		!m_pModelCom->Set_Animation(pClipName, isLoop, fBlendSeconds))
	{
		return false;
	}

	if (!m_pModelCom->Set_RootMotionVerticalScale(fRootVerticalScale))
	{
		return false;
	}

	m_pModelCom->Set_AnimationSpeed(fPlaybackRate);
	m_fNetworkAnimationPlayRate = fPlaybackRate;

	if (!m_pModelCom->Start_Animation(m_pModelCom->Get_CurrentAnimIndex(), isLoop))
	{
		return false;
	}

	CEffectV2Runtime::Notify_Clip(
		EFFECT_V2_TARGET::From_Actor(static_pointer_cast<CActorObject>(shared_from_this())),
		pClipName);

	On_AnimationStarted(pClipName, true);

	return true;
}

// 직접 호출 · CClientReplication::Apply_WorldSnapshot(ClientReplication.cpp)
// 입력 fBlendSeconds와 m_strDefaultIdleClip.c_str(), true를 Play_NetworkAction에 전달한다.
bool_t CActorObject::Play_DefaultIdle(const f32_t fBlendSeconds)
{
	return !m_strDefaultIdleClip.empty() && Play_NetworkAction(m_strDefaultIdleClip.c_str(), true, 1.f, fBlendSeconds);
}

// 직접 호출 · CClientReplication::Apply_WorldEntitySpawn(ClientReplication.cpp)
// m_bInterpolateNetworkTransform 조건이 꺼진 경우 true를 반환한다. 입력 position와 yawDegrees를 Apply_ImmediateTransform에 전달한다.
bool_t CActorObject::Apply_NetworkState(
	const float3_t& position, const f32_t yawDegrees, const uint32_t iServerTick, const bool_t snapToSnapshot)
{
	// 판단 1. position.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == m_pTransformCom || !std::isfinite(position.x) || !std::isfinite(position.y) ||
		!std::isfinite(position.z) || !std::isfinite(yawDegrees))
	{
		return false;
	}

	if (!m_bInterpolateNetworkTransform)
	{
		Apply_ImmediateTransform(position, yawDegrees);
		return true;
	}

	/* Spawn messages carry no simulation tick. They place the object exactly;
	interpolation begins with the first world snapshot that has a tick. */
	if (0u == iServerTick)
	{
		m_NetworkTransformInterpolator.Reset();
		Apply_ImmediateTransform(position, yawDegrees);
		return true;
	}

	// A new Server pattern can commit a discontinuous position and facing.
	// Seed both the rendered root and interpolation history before its first cue.
	if (snapToSnapshot)
	{
		m_NetworkTransformInterpolator.Reset();
	}

	if (!m_NetworkTransformInterpolator.Push(position, yawDegrees, iServerTick))
	{
		return false;
	}

	if (snapToSnapshot)
	{
		Apply_ImmediateTransform(position, yawDegrees);
	}

	return true;
}

// true 값을 m_HitFlash.isEnabled에 기록한다.
void CActorObject::Trigger_HitFlash()
{
	m_fHitFlashRemainingSeconds = HIT_FLASH_DURATION_SECONDS;
	m_HitFlash.isEnabled = true;
	m_HitFlash.vColor = float4_t(1.f, 0.72f, 0.08f, 1.f);
	m_HitFlash.fIntensity = HIT_FLASH_PEAK_INTENSITY;
	m_HitFlash.usesSurfaceDetailMask = true;
}

void CActorObject::Set_CombatHovered(bool_t hovered)
{
	m_HitFlash.isCombatHovered = hovered && Is_PresentationVisible();
}

void CActorObject::Set_PresentationVisible(bool visible)
{
	m_bPresentationVisible = visible;
}

void CActorObject::Acquire_CompositionPreviewSuppression()
{
	++m_iCompositionPreviewSuppressions;
}

void CActorObject::Release_CompositionPreviewSuppression()
{
	if (m_iCompositionPreviewSuppressions)
	{
		--m_iCompositionPreviewSuppressions;
	}
}

void CActorObject::Set_CombatColliderDebugVisible(bool_t visible)
{
	m_isCombatColliderDebugVisible = visible;
}

// 일반 몬스터의 일시 동작은 Before에서 복귀한다. After에서는 이번 자세로 효과와 피격음을 처리한다.
void CActorObject::Update(f32_t fTimeDelta)
{
	// Engine::CProfilerWorkScope workScope(
	// CGameInstance::Get().Get_Profiler(), Engine::EProfilerWork::NpcUpdate);
	Update_ActorTransform(fTimeDelta);
	Before_AnimationUpdate(fTimeDelta);

	const f32_t frameDelta = (std::max)(0.f, fTimeDelta);

	Update_DefaultAnimation(frameDelta);

	// 판단 1. 최종 카메라까지 자세 계산을 미룬 NPC는 아직 이전 프레임의 본을 가지고 있다.
	if (!m_bPendingAnimationPose)
	{
		Synchronize_WeaponPose();
	}

	Update_CombatCollider();
	After_AnimationUpdate(frameDelta);
	Update_ActorEffects(fTimeDelta);
}

void CActorObject::Visit_PresentationModels(const MODEL_VISITOR& visit) const
{
	if (m_pModelCom && m_pTransformCom)
	{
		visit(m_pModelCom, *m_pTransformCom->Get_WorldMatrixPtr());
	}
}

void CActorObject::Update_ActorTransform(f32_t fTimeDelta)
{
	// 프로파일러는 숨긴 배우의 갱신 횟수만 센다. 숨김 상태에서도 네트워크 위치를 계속 따라간다.
	auto* profiler = CGameInstance::Get().Get_Profiler();

	if (profiler && !Is_PresentationVisible())
	{
		profiler->Add_Counter(Engine::EProfilerCounter::NpcAuthoredHiddenUpdates);
	}

	if (m_bInterpolateNetworkTransform)
	{
		Update_NetworkTransform(fTimeDelta);
	}
}

void CActorObject::Update_DefaultAnimation(f32_t frameDelta)
{
	f32_t envelopeRadius = 0.f;

	// 판단 1. 자세를 나중에 계산해도 되는 NPC는 시계만 진행한다. 카메라에 들어오면 이 시각의 자세를 계산한다.
	if (Can_DeferAnimationPose(envelopeRadius))
	{
		(void)m_pModelCom->Advance_AnimationClock(frameDelta, m_bSuppressRootMotion);
		m_bPendingAnimationPose = true;
		return;
	}

	Resolve_PendingAnimationPose();

	// 판단 2. 위치를 별도로 전달받는 모델은 설정한 루트 이동 제한을 적용한다.
	if (m_bSuppressRootMotion)
	{
		m_pModelCom->Update_Animation(frameDelta);
	}
	else
	{
		m_pModelCom->Play_Animation(frameDelta);
	}
}

// m_pColliderCom가 null인 경우 또는 m_pTransformCom가 null인 경우 이 단계에서 반환한다. m_pColliderCom에 Update를 호출해 현재 프레임의 갱신을 맡긴다. 입력에는 world를 사용한다.
void CActorObject::Update_CombatCollider()
{
	// 판단 1. Get_WorldMatrixPtr 호출에 필요한 m_pColliderCom의 조건을 먼저 확인한다. nullptr == m_pColliderCom || nullptr
	// == m_pTransformCom인 경우에는 이 호출을 끝낸다.
	if (nullptr == m_pColliderCom || nullptr == m_pTransformCom)
	{
		return;
	}

	matrix_t world = XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr());
#ifdef _DEBUG
	// Presentation tuning must not move or resize the Server-radius mirror.
	if (m_fDebugPresentationScale != 1.f || m_vDebugPresentationOffset.x != 0.f ||
		m_vDebugPresentationOffset.y != 0.f || m_vDebugPresentationOffset.z != 0.f)
	{
		for (size_t axis = 0u; axis < 3u; ++axis)
		{
			world.r[axis] = XMVector3Normalize(world.r[axis]);
		}

		world.r[3] =
			XMVectorSet(m_vDebugUnadjustedPosition.x, m_vDebugUnadjustedPosition.y, m_vDebugUnadjustedPosition.z, 1.f);
	}
#endif
	m_pColliderCom->Update(world);
}

void CActorObject::Update_ActorEffects(f32_t fTimeDelta)
{
	// EffectV2가 이번 프레임의 모델·소켓을 읽은 뒤 피격 발광의 남은 시간을 반영한다.
	CEffectV2Runtime::Tick(
		EFFECT_V2_TARGET::From_Actor(static_pointer_cast<CActorObject>(shared_from_this())),
		m_pDevice,
		m_pContext);

	if (m_fHitFlashRemainingSeconds > 0.f)
	{
		m_fHitFlashRemainingSeconds -= fTimeDelta;

		// 판단 1. m_fHitFlashRemainingSeconds <= 0.f에 따라 실행 대상이 갈린다. 이 조건이면 m_fHitFlashRemainingSeconds 갱신을
		// 수행하고 반대쪽은 m_HitFlash.fIntensity 갱신을 수행한다.
		if (m_fHitFlashRemainingSeconds <= 0.f)
		{
			m_fHitFlashRemainingSeconds = 0.f;
			m_HitFlash.isEnabled = false;
			m_HitFlash.fIntensity = 0.f;
		}
		else
		{
			m_HitFlash.fIntensity =
				HIT_FLASH_PEAK_INTENSITY * (m_fHitFlashRemainingSeconds / HIT_FLASH_DURATION_SECONDS);
		}
	}
}

// 호출 위치 · CActorObject::Initialize
// position 값을 m_vDebugUnadjustedPosition에 기록한다. m_pTransformCom->Set_State에 STATE::POSITION를 인자로 전달한다.
void CActorObject::Apply_ImmediateTransform(const float3_t& position, const f32_t yawDegrees)
{
	float3_t drawn = position;
	f32_t drawnYaw = yawDegrees;
#ifdef _DEBUG
	m_vDebugUnadjustedPosition = position;
	m_fDebugUnadjustedYawDegrees = yawDegrees;
	drawn.x += m_vDebugPresentationOffset.x;
	drawn.y += m_vDebugPresentationOffset.y;
	drawn.z += m_vDebugPresentationOffset.z;
	drawnYaw += m_fDebugPresentationYawOffset;
#endif
	m_pTransformCom->Set_State(STATE::POSITION, XMVectorSet(drawn.x, drawn.y, drawn.z, 1.f));
	// Rotation keeps the transform's current scale, so a Debug scale set once
	// through Set_DebugPresentationScale survives every replicated pose.
	m_pTransformCom->Rotation(0.f, drawnYaw, 0.f);
	Update_CombatCollider();
}

// 호출 위치 · CActorObject::Update_ActorTransform
// m_pTransformCom가 null인 경우 이 단계에서 반환한다. frame.vPosition 값을 m_vDebugUnadjustedPosition에 대응시켜 기록한다.
void CActorObject::Update_NetworkTransform(const f32_t fTimeDelta)
{
	// 판단 1. m_pTransformCom의 멤버 Set_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pTransformCom)
	{
		return;
	}

	ACTOR_NETWORK_TRANSFORM_FRAME frame{};

	if (!m_NetworkTransformInterpolator.Advance(fTimeDelta, frame))
	{
		return;
	}

	float3_t drawn = frame.vPosition;
	f32_t drawnYaw = frame.fYawDegrees;
#ifdef _DEBUG
	m_vDebugUnadjustedPosition = frame.vPosition;
	m_fDebugUnadjustedYawDegrees = frame.fYawDegrees;
	drawn.x += m_vDebugPresentationOffset.x;
	drawn.y += m_vDebugPresentationOffset.y;
	drawn.z += m_vDebugPresentationOffset.z;
	drawnYaw += m_fDebugPresentationYawOffset;
#endif
	m_pTransformCom->Set_State(STATE::POSITION, XMVectorSet(drawn.x, drawn.y, drawn.z, 1.f));
	m_pTransformCom->Rotation(0.f, drawnYaw, 0.f);
}

NS_END

#ifdef _DEBUG
//디버그 모드에서 스케일을 조절하는 용도로써 사용한다.
void CActorObject::Set_DebugPresentationScale(const f32_t fScale)
{
	if (!std::isfinite(fScale) || fScale <= 0.f || nullptr == m_pTransformCom)
	{
		return;
	}

	m_fDebugPresentationScale = fScale;

	m_pTransformCom->Scale(fScale, fScale, fScale);
}

// 세 축이 모두 유한한 디버그 오프셋만 채택한다. 원래 위치에 오프셋을 적용한 뒤 전투 콜라이더도 새 위치에 맞춘다.
void CActorObject::Set_DebugPresentationOffset(const float3_t& vOffset)
{
	if (!std::isfinite(vOffset.x) || !std::isfinite(vOffset.y) || !std::isfinite(vOffset.z))
	{
		return;
	}

	m_vDebugPresentationOffset = vOffset;

	// 판단 1. m_pTransformCom의 참조를 얻은 경우에만 멤버 Set_State에 접근한다.
	if (nullptr != m_pTransformCom)
	{
		m_pTransformCom->Set_State(
			STATE::POSITION,
			XMVectorSet(
				m_vDebugUnadjustedPosition.x + vOffset.x,
				m_vDebugUnadjustedPosition.y + vOffset.y,
				m_vDebugUnadjustedPosition.z + vOffset.z,
				1.f));
	}

	Update_CombatCollider();
}

// 직접 호출 · CKoukuArenaDebugPanel::Render_EncoreRotation(RaidArenaControls.cpp)
// fYawOffsetDegrees가 유한하지 않은 경우 이 단계에서 반환한다. fYawOffsetDegrees 값을 m_fDebugPresentationYawOffset에 기록한다.
void CActorObject::Set_DebugPresentationYawOffset(const f32_t fYawOffsetDegrees)
{
	if (!std::isfinite(fYawOffsetDegrees))
	{
		return;
	}

	m_fDebugPresentationYawOffset = fYawOffsetDegrees;

	// Rotation keeps the current scale; the collider re-reads the Server yaw.
	// 판단 1. m_pTransformCom의 참조를 얻은 경우에만 멤버 Rotation에 접근한다.
	if (nullptr != m_pTransformCom)
	{
		m_pTransformCom->Rotation(0.f, m_fDebugUnadjustedYawDegrees + fYawOffsetDegrees, 0.f);
	}

	Update_CombatCollider();
}
#endif

NS_BEGIN(Client)

void CActorObject::Update_Late(f32_t fTimeDelta)
{
	// Engine::CProfilerWorkScope workScope(
	// CGameInstance::Get().Get_Profiler(), Engine::EProfilerWork::NpcLateUpdate);
	// 판단 1. 지난 프레임의 제출이 생략됐더라도 이번 자세로 다시 결정한다.
	// 포즈 계산을 미룬 경우 최종 카메라가 정해진 뒤 Submit_FinalCamera가 여기로 돌아온다.
	m_bDeferredLateUpdate = false;

	if (m_bPendingAnimationPose && !m_bFinalCameraSubmission)
	{
		m_bDeferredLateUpdate = true;
		m_fDeferredLateDelta = fTimeDelta;
		return;
	}

	if (!Is_PresentationVisible())
	{
		m_HitFlash.isCombatHovered = false;
		return;
	}

	Update_LatePresentation(fTimeDelta);
	auto& game = CGameInstance::Get();

	const auto actor = static_pointer_cast<CGameObject>(shared_from_this());
	game.Add_RenderObject(RENDERGROUP::NONBLEND, actor);

	if (m_bNativeBinaryBasePass && m_HitFlash.isCombatHovered)
	{
		game.Add_RenderObject(RENDERGROUP::DEFERRED_OVERLAY, actor);
	}

	Submit_CombatColliderDebug();
	Submit_PresentationDebug(fTimeDelta);
}

void CActorObject::Submit_FinalCamera()
{
	// 판단 1. Update_Late에서 보류한 경우만 한 번 처리한다. 그 사이 도구가 자세를 요청했을 수 있어 조건을 다시 읽는다.
	if (!m_bDeferredLateUpdate)
	{
		return;
	}

	m_bDeferredLateUpdate = false;

	auto* profiler = CGameInstance::Get().Get_Profiler();

	f32_t radius = 0.f;

	if (Can_DeferAnimationPose(radius))
	{
		if (!Is_PresentationVisible())
		{
			return;
		}

		if (profiler)
		{
			profiler->Add_Counter(Engine::EProfilerCounter::NpcCullingCandidates);
		}

		if (Is_AnimationEnvelopeOutsideCamera(radius))
		{
			if (profiler)
			{
				profiler->Add_Counter(Engine::EProfilerCounter::NpcCulled);
			}

			return;
		}
	}

	// 판단 2. 실제 자세가 필요하면 앞서 진행한 시각으로 평가하고 같은 프레임의 제출 절차를 끝낸다.
	Resolve_PendingAnimationPose();
	m_bFinalCameraSubmission = true;
	Update_Late(m_fDeferredLateDelta);
	m_bFinalCameraSubmission = false;
}

// 일반 배우는 자신의 모델을 그린다. 쿠크처럼 파츠가 그리는 배우는 해당 파츠의 Render를 사용한다.
HRESULT CActorObject::Render()
{
	// Engine::CProfilerWorkScope workScope(
	// CGameInstance::Get().Get_Profiler(), Engine::EProfilerWork::NpcRender);
	Resolve_PendingAnimationPose();

	if (!Is_PresentationVisible())
	{
		return S_OK;
	}

	if (FAILED(Bind_ShaderResources()))
	{
		return E_FAIL;
	}

	// 행렬은 배우마다 한 번, 재질과 본은 현재 메시마다 다시 연결한다.
	const uint32_t count = m_pModelCom->Get_NumMeshes();

	for (uint32_t mesh = 0; mesh < count; ++mesh)
	{
		if (FAILED(Bind_DeferredMaterialInputs(
				*m_pModelCom,
				m_pShaderCom,
				mesh,
				{},
				&m_HitFlash,
				nullptr,
				m_bNativeBinaryBasePass)))
		{
			return E_FAIL;
		}

		if (FAILED(m_pModelCom->Bind_BoneMatrices(m_pShaderCom, "g_BoneMatrices", mesh)))
		{
			return E_FAIL;
		}

		if (FAILED(m_pShaderCom->Begin(0)))
		{
			return E_FAIL;
		}

		if (FAILED(m_pModelCom->Render(mesh)))
		{
			return E_FAIL;
		}
	}

	return Render_Attachments();
}

// Renderer.cpp의 CRenderer가 객체가 제출된 렌더 그룹을 인자로 가상 호출한다. 같은 객체도 그룹에 따라 다른 패스로 그릴 수 있다.
HRESULT CActorObject::Render_Group(RENDERGROUP group)
{
	return group == RENDERGROUP::BLEND ? S_OK : Render();
}

HRESULT CActorObject::Render_DeferredOverlay()
{
	Resolve_PendingAnimationPose();

	if (!Is_PresentationVisible() || !m_bNativeBinaryBasePass || !m_HitFlash.isCombatHovered)
	{
		return S_OK;
	}

	// 판단 1. Bind_ShaderResources의 성공을 전제로 m_pTransformCom->Get_WorldMatrixPtr이 이어진다. 실패 경로에서는 E_FAIL를
	// 반환해 후속 단계를 중단한다.
	if (FAILED(Bind_ShaderResources()))
	{
		return E_FAIL;
	}

	const auto& world = *m_pTransformCom->Get_WorldMatrixPtr();
	HRESULT result = S_OK;

	// 판단 2. 먼저 액터 전체를 스텐실의 0x80 비트에 표시한 뒤 외곽선을 확장한다.
	// 마지막에 사용한 비트만 지워 하위 7비트와 장면 깊이, 원래 몸체 픽셀을 보존한다.
	for (const auto phase : {COMBAT_HOVER_PHASE::MASK, COMBAT_HOVER_PHASE::OUTLINE, COMBAT_HOVER_PHASE::CLEAR})
	{
		const auto render = [&](const shared_ptr<CModel>& model, const float4x4_t& root)
		{
			if (FAILED(m_pShaderCom->Bind_Matrix("g_WorldMatrix", &root)))
			{
				result = E_FAIL;
				return;
			}

			for (uint32_t mesh = 0; mesh < model->Get_NumMeshes(); ++mesh)
			{
				if (FAILED(Bind_DeferredMaterialInputs(*model, m_pShaderCom, mesh, {}, &m_HitFlash, nullptr, true)) ||
					FAILED(model->Bind_BoneMatrices(m_pShaderCom, "g_BoneMatrices", mesh)) ||
					FAILED(Render_CombatHoverSilhouetteMesh(*model, m_pShaderCom, mesh, phase)))
				{
					result = E_FAIL;
				}
			}
		};

		Visit_PresentationModels(render);
	}

	(void)m_pShaderCom->Bind_Matrix("g_WorldMatrix", &world);

	return result;
}

// 미뤄 둔 포즈를 반영하고 화면에 표시한 모델들에 광선을 검사한다.
bool_t CActorObject::Try_PickPresentation(const float3_t& origin, const float3_t& direction, f32_t& distance) const
{
	// A picking request consumes the actual pose even when the preceding frame
	// was culled. It does not permanently turn a town actor into a bone owner.
	// 판단 1. 맞은 경우에만 가장 가까운 거리를 distance에 쓴다.
	const_cast<CActorObject*>(this)->Resolve_PendingAnimationPose();

	if (!Is_PresentationVisible() || !m_pTransformCom)
	{
		return false;
	}

	bool hit = false;
	float closest = (numeric_limits<float>::max)();
	const auto pick = [&](const shared_ptr<CModel>& model, const float4x4_t& world)
	{
		float candidate;

		if (model && model->Try_PickCurrentPose(world, origin, direction, candidate) && candidate < closest)
		{
			closest = candidate;
			hit = true;
		}
	};

	Visit_PresentationModels(pick);

	if (hit)
	{
		distance = closest;
	}

	return hit;
}

void CActorObject::Submit_CombatColliderDebug()
{
#ifdef _DEBUG
	// 판단 1. Collider 갱신은 모든 빌드에 필요하고, 범위선 렌더 큐에는 Debug만 등록한다.
	if (m_isCombatColliderDebugVisible && m_pColliderCom)
	{
		CGameInstance::Get().Add_DebugComponent(m_pColliderCom);
	}
#endif
}

// false 값을 m_bPendingAnimationPose에 기록한다. profiler->Add_Counter에 Engine::EProfilerCounter::NpcDeferredPoseEvaluations를 인자로 전달한다.
void CActorObject::Resolve_PendingAnimationPose()
{
	if (!m_bPendingAnimationPose || !m_pModelCom)
	{
		return;
	}

	m_bPendingAnimationPose = false;

	// The clock already contains every hidden frame. Evaluate once at that
	// time; never replay hidden frames or advance the clip a second time.
	(void)m_pModelCom->Play_Animation(0.f);
	Synchronize_WeaponPose();

	if (auto* profiler = CGameInstance::Get().Get_Profiler())
	{
		profiler->Add_Counter(Engine::EProfilerCounter::NpcDeferredPoseEvaluations);
	}
}

// true 값을 m_bExternalPoseConsumer에 기록한다.
void CActorObject::Require_ImmediateAnimationPose() const
{
	// Socket/effect/tool consumers can need bones before the final camera.
	// Keep their actor on the original eager path for the rest of its lifetime.
	m_bExternalPoseConsumer = true;
	const_cast<CActorObject*>(this)->Resolve_PendingAnimationPose();
}

// Add_Component는 태그의 실제 타입이 다르면 출력 포인터가 비어 있을 수 있다.
// 모델을 사용하기 전에 이 Clone을 실패시켜 미완성 객체가 Layer에 들어가지 않도록 한다.
HRESULT CActorObject::Ready_Components(const ACTOR_DESC* pDesc)
{
	if (FAILED(
			__super::Add_Component(
				pDesc->iPrototypeLevelIndex,
				pDesc->strShaderTag,
				TEXT("Com_Shader"),
				m_pShaderCom)) ||
		!m_pShaderCom)
	{
		return E_FAIL;
	}

	m_bNativeBinaryBasePass = pDesc->strShaderTag == TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");

	if (FAILED(
			__super::Add_Component(pDesc->iPrototypeLevelIndex, pDesc->strModelTag, TEXT("Com_Model"), m_pModelCom)) ||
		!m_pModelCom)
	{
		return E_FAIL;
	}

	m_strModelTag = pDesc->strModelTag;
	m_strEffectV2BindingOwner = pDesc->strEffectV2BindingOwner;

	if (pDesc->fCollisionRadius > 0.f)
	{
		Engine::CBounding_Sphere::BOUNDING_SPHERE_DESC colliderDesc{};
		colliderDesc.vCenter = float3_t(0.f, pDesc->fCollisionRadius, 0.f);
		colliderDesc.fRadius = pDesc->fCollisionRadius;

		if (FAILED(
				__super::Add_Component(
					pDesc->iPrototypeLevelIndex,
					TEXT("Prototype_Component_Collider_WorldEntity"),
					TEXT("Com_CombatCollider"),
					m_pColliderCom,
					&colliderDesc)) ||
			!m_pColliderCom)
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// 요청한 클립이 없어도 0번 클립으로 시작할 수 있다. 복귀 시 다시 찾을 이름은 실제로 시작한 클립에서 읽는다.
HRESULT CActorObject::Ready_DefaultAnimation(const ACTOR_DESC& desc)
{
	if (!desc.pIdleClip || !m_pModelCom->Set_Animation(desc.pIdleClip, desc.isLoop))
	{
		if (0 == m_pModelCom->Get_NumAnimations())
		{
			return E_FAIL;
		}

		m_pModelCom->Set_Animation(0u, desc.isLoop);
	}

	const char_t* idle = m_pModelCom->Get_AnimationName(m_pModelCom->Get_CurrentAnimIndex());

	if (!idle || '\0' == idle[0])
	{
		return E_FAIL;
	}

	m_strDefaultIdleClip = idle;
	m_pModelCom->Set_AnimationSpeed(1.f);

	if (m_bSuppressRootMotion)
	{
		m_pModelCom->Enable_RootMotionSuppression(ROOT_MOTION_BONE, ROOT_MOTION_VERTICAL_AXIS);
	}

	if (m_bAllowOffscreenAnimationCulling)
	{
		m_pModelCom->Enable_AnimationSampleReuse();

		f32_t envelopeRadius = 0.f;

		(void)Can_DeferAnimationPose(envelopeRadius);
	}

	return S_OK;
}

HRESULT CActorObject::Bind_ShaderResources()
{
	if (FAILED(m_pTransformCom->Bind_ShaderResource(m_pShaderCom, "g_WorldMatrix")))
	{
		return E_FAIL;
	}

	auto& game = CGameInstance::Get();

	if (FAILED(game.Bind_Transform(m_pShaderCom, "g_ViewMatrix", D3DTS::VIEW)))
	{
		return E_FAIL;
	}

	if (FAILED(game.Bind_Transform(m_pShaderCom, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	return S_OK;
}

bool_t CActorObject::Can_DeferAnimationPose(f32_t& radius) const
{
	// 판단 1. 구체 마을 NPC만 opt-in한다. 전투·소환·preview pose는 항상 즉시 확정한다.
	if (!Supports_DeferredAnimationPose() || !m_bAllowOffscreenAnimationCulling || m_bExternalPoseConsumer ||
		!m_pModelCom || !m_pTransformCom || !m_bNativeBinaryBasePass || !m_strEffectV2BindingOwner.empty())
	{
		return false;
	}

	if (CEffectV2Runtime::Requires_CurrentPose(this))
	{
		return false;
	}

	// The geometric envelope does not claim to enclose arbitrary native
	// shader vertex displacement. Bern's town models use the legacy skin VS.
	for (uint32_t mesh = 0u; mesh < m_pModelCom->Get_NumMeshes(); ++mesh)
	{
		const auto* surface = m_pModelCom->Get_MaterialSurface(mesh);

		if (surface && surface->family != Engine::MODEL_SURFACE_FAMILY::LEGACY)
		{
			return false;
		}
	}

	return m_pModelCom->Try_GetAnimationEnvelopeRadius(radius);
}

// 호출 위치 · CActorObject::Submit_FinalCamera
// policy, 0u, center를 CMapAssetRenderUtils::Evaluate_FrustumVisibility에 전달하고 이 단계의 결과를 호출자에게 반환한다.
bool_t CActorObject::Is_AnimationEnvelopeOutsideCamera(const f32_t radius) const
{
	// 판단 1. radius가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pTransformCom || !std::isfinite(radius) || radius <= 0.f)
	{
		return false;
	}

	const auto* camera = CMapAssetRenderUtils::Capture_CameraCullSnapshotView();

	if (!camera)
	{
		return false;
	}

	const auto& world = *m_pTransformCom->Get_WorldMatrixPtr();

	for (const auto& row : world.m)
	{
		for (const float value : row)
		{
			if (!std::isfinite(value))
			{
				return false;
			}
		}
	}

	if (world._14 != 0.f || world._24 != 0.f || world._34 != 0.f || world._44 != 1.f)
	{
		return false;
	}

	// sqrt(||A A^T||_infinity) bounds the spectral norm, including shear.
	double normSquared = 0.0;

	for (size_t row = 0u; row < 3u; ++row)
	{
		double sum = 0.0;

		for (size_t other = 0u; other < 3u; ++other)
		{
			double dot = 0.0;

			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				dot += double(world.m[row][axis]) * world.m[other][axis];
			}

			sum += std::abs(dot);
		}

		normSquared = (std::max)(normSquared, sum);
	}

	const double worldRadius = double(radius) * std::sqrt(normSquared) * 1.00001 + 0.001;

	if (!std::isfinite(worldRadius) || worldRadius <= 0.0 || worldRadius > 1.e6)
	{
		return false;
	}

	MAP_FRUSTUM_CULLING_POLICY policy;
	policy.baseMargin = 0.f;
	policy.largeObjectRadiusThreshold = 0.f;
	policy.largeObjectAbsoluteMargin = 0.f;
	policy.largeObjectRelativeMargin = 0.f;
	MAP_FRUSTUM_RUNTIME_STATE state;
	MAP_FRUSTUM_CULL_DECISION decision;
	const float3_t center(world._41, world._42, world._43);

	return CMapAssetRenderUtils::Evaluate_FrustumVisibility(
			   policy,
			   *camera,
			   {},
			   {},
			   0u,
			   center,
			   static_cast<f32_t>(worldRadius),
			   state,
			   decision) &&
		   !decision.shouldRender;
}
// device, context를 기반 클래스 CGameObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CActorObject::CActorObject(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
	: CGameObject(device, context)
{
}
// 이 구현은 추가 준비 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
HRESULT CActorObject::Initialize_Prototype()
{
	return S_OK;
}
// Clone이 빌려 준 입력은 이 함수 안에서만 읽는다. 파생 객체의 전용 표현도 공통 모델을 확보한 뒤 준비한다.
HRESULT CActorObject::Initialize(void* pArg)
{
	if (nullptr == pArg)
	{
		return E_FAIL;
	}

	const ACTOR_DESC* pDesc = static_cast<const ACTOR_DESC*>(pArg);

	if (!std::isfinite(pDesc->fCollisionRadius) || pDesc->fCollisionRadius < 0.f)
	{
		return E_INVALIDARG;
	}

	if (FAILED(__super::Initialize(pArg)))
	{
		return E_FAIL;
	}

	if (FAILED(Ready_Components(pDesc)))
	{
		return E_FAIL;
	}

	if (FAILED(Initialize_Presentation(*pDesc)))
	{
		return E_FAIL;
	}

	Apply_ImmediateTransform(pDesc->vPosition, pDesc->fYawDegree);

	m_bSuppressRootMotion = pDesc->bSuppressRootMotion;
	m_bInterpolateNetworkTransform = pDesc->bInterpolateNetworkTransform;
	m_bAllowOffscreenAnimationCulling = pDesc->bAllowOffscreenAnimationCulling;

	return Ready_DefaultAnimation(*pDesc);
}

NS_END
