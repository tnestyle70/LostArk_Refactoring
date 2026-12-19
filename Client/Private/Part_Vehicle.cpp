#include "Part_Vehicle.h"
#include "Client_StdDefines.h"
#include "Character.h"
#include "BinaryAsset/ModelAssetData.h"
#include "DeferredMaterialRenderUtils.h"
#include "GameInstance.h"
#include "MapAssetRenderUtils.h"

static constexpr uint32_t SOURCE_TRANSLUCENT_TWO_SIDED_PASS = 9u;
static constexpr uint32_t SOURCE_TRANSLUCENT_ONE_SIDED_PASS = 10u;
static constexpr f32_t LOCOMOTION_BLEND_SECONDS = 0.12f;
static constexpr const char_t* ROOT_MOTION_BONE = "b_root";
static constexpr int32_t ROOT_MOTION_VERTICAL_AXIS = 2;

// 대표 호출 위치 · CPart_Vehicle::Render
// surface의 family·sourceCharacter 값을 입력으로 사용한다.
static uint32_t Resolve_TranslucentSourcePass(const Engine::MODEL_SURFACE_PARAMETERS* surface)
{
	// 판단 1. surface의 멤버 sourceCharacter에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == surface || surface->family != Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
	{
		return 0u;
	}

	switch (surface->sourceCharacter.program)
	{
	case 18u:
		return SOURCE_TRANSLUCENT_TWO_SIDED_PASS;
	case 88u:
		return SOURCE_TRANSLUCENT_ONE_SIDED_PASS;
	default:
		return 0u;
	}
}

// 대표 호출 위치 · CPart_Vehicle::Initialize
// staged 값을 인자 Out에 기록한다.
static bool_t Try_Get_NormalizedRotation(const matrix_t& Source, matrix_t& Out)
{
	matrix_t staged = Source;
	staged.r[3] = XMVectorSet(0.f, 0.f, 0.f, 1.f);

	for (int32_t axis = 0; axis < 3; ++axis)
	{
		const f32_t length = XMVectorGetX(XMVector3Length(staged.r[axis]));

		// 판단 1. length가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(length) || length <= 1.0e-6f)
		{
			return false;
		}

		staged.r[axis] = XMVectorScale(staged.r[axis], 1.f / length);
		staged.r[axis] = XMVectorSetW(staged.r[axis], 0.f);
	}

	Out = staged;

	return true;
}

NS_BEGIN(Client)

// pDevice, pContext를 기반 클래스 CPartObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CPart_Vehicle::CPart_Vehicle(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CPartObject{pDevice, pContext}
{
}

CPart_Vehicle::~CPart_Vehicle()
{
}

void CPart_Vehicle::Set_CharacterPresentationOwner(const shared_ptr<CCharacter>& owner)
{
	m_pCharacterPresentationOwner = owner;
}

// 직접 호출 · CCharacter::Apply_NetworkVehicle(Character.cpp)
// m_pModelCom가 유효해야 m_pModelCom.Set_Animation의 결과를 돌려준다. 조건이 맞지 않으면 false를 반환한다.
bool_t CPart_Vehicle::Set_Moving(const bool_t isMoving)
{
	// 판단 1. m_pModelCom의 멤버 Set_Animation에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pModelCom)
	{
		return false;
	}

	if (m_isMoving == isMoving)
	{
		return true;
	}

	m_isMoving = isMoving;

	if (m_isPlayingSkill)
	{
		return true;
	}

	return m_pModelCom->Set_Animation(
		(isMoving ? m_strRunClip : m_strIdleClip).c_str(),
		true,
		LOCOMOTION_BLEND_SECONDS);
}

// staged 값을 인자 outPosition에 기록한다. m_pModelCom->Get_BoneMatrix에 m_strSeatBone.c_str()를 인자로 전달한다.
bool_t CPart_Vehicle::Try_Get_SeatWorldPosition(float3_t& outPosition) const
{
	// 판단 1. m_pModelCom의 멤버 Get_BoneMatrix에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pModelCom || nullptr == m_pTransformCom || nullptr == m_pParentMatrix ||
		!m_pModelCom->Has_Bone(m_strSeatBone.c_str()))
	{
		return false;
	}

	const matrix_t seat = m_pModelCom->Get_BoneMatrix(m_strSeatBone.c_str()) *
						  XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr()) * XMLoadFloat4x4(m_pParentMatrix);
	float3_t staged{};

	/* The offset is in the vehicle root frame (metres), so it turns with the vehicle. */
	const matrix_t rootFrame = XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr()) * XMLoadFloat4x4(m_pParentMatrix);

	XMStoreFloat3(&staged, XMVectorAdd(seat.r[3], XMVector3TransformNormal(XMLoadFloat3(&m_vSeatOffset), rootFrame)));

	// 판단 2. staged.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(staged.x) || !std::isfinite(staged.y) || !std::isfinite(staged.z))
	{
		return false;
	}

	outPosition = staged;

	return true;
}

// staged 값을 인자 outRotation에 기록한다. m_pModelCom->Get_BoneMatrix에 m_strSeatBone.c_str()를 인자로 전달한다.
bool_t CPart_Vehicle::Try_Get_SeatRotationDelta(float4x4_t& outRotation) const
{
	matrix_t current{};

	if (nullptr == m_pModelCom || !m_hasRestSeatRotation || !m_pModelCom->Has_Bone(m_strSeatBone.c_str()) ||
		!Try_Get_NormalizedRotation(m_pModelCom->Get_BoneMatrix(m_strSeatBone.c_str()), current))
	{
		return false;
	}

	float4x4_t staged{};

	XMStoreFloat4x4(&staged, XMLoadFloat4x4(&m_RestSeatRotationInverse) * current);

	for (const f32_t value :
		 {staged._11, staged._12, staged._13, staged._21, staged._22, staged._23, staged._31, staged._32, staged._33})
	{
		// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!std::isfinite(value))
		{
			return false;
		}
	}

	outRotation = staged;

	return true;
}

// 호출 위치 · CPart_Vehicle::Set_FlightPlayback
// 스킬 동작의 경과 초를 탈것 클립들의 길이에 순서대로 배분해 해당 클립과 트랙 틱 위치를 맞춘다. 클립이나 시간 정보가 유효하지 않으면 실패한다.
bool_t CPart_Vehicle::Seek_SkillChain(const vector<string>& clips, const f32_t actionAgeSeconds)
{
	// 판단 1. actionAgeSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == m_pModelCom || clips.empty() || !std::isfinite(actionAgeSeconds) || actionAgeSeconds < 0.f)
	{
		return false;
	}

	f32_t remaining = actionAgeSeconds;

	for (size_t step = 0u; step < clips.size(); ++step)
	{
		uint32_t animation = UINT32_MAX;

		for (uint32_t index = 0u; index < m_pModelCom->Get_NumAnimations(); ++index)
		{
			const char_t* pName = m_pModelCom->Get_AnimationName(index);

			if (nullptr != pName && clips[step] == pName)
			{
				animation = index;
				break;
			}
		}

		f32_t position = 0.f;
		f32_t duration = 0.f;
		const f32_t ticksPerSecond = UINT32_MAX == animation ? 0.f : m_pModelCom->Get_AnimationTickPerSecond(animation);

		if (UINT32_MAX == animation || !m_pModelCom->Get_AnimationProgress(animation, position, duration) ||
			!std::isfinite(duration) || duration <= 0.f || !std::isfinite(ticksPerSecond) || ticksPerSecond <= 0.f)
		{
			return false;
		}

		const f32_t seconds = duration / ticksPerSecond;

		if (remaining < seconds || step + 1u == clips.size())
		{
			if (!m_isPlayingSkill || m_pModelCom->Get_CurrentAnimIndex() != animation)
			{
				if (!m_pModelCom->Set_Animation(clips[step].c_str(), false, LOCOMOTION_BLEND_SECONDS))
				{
					return false;
				}
			}

			m_isPlayingSkill = true;

			const f32_t local = (std::min)(remaining, (std::max)(0.f, seconds - 0.0001f));

			return m_pModelCom->Set_AnimTrackPosition(animation, local * ticksPerSecond);
		}

		remaining -= seconds;
	}

	return false;
}

// m_pModelCom가 null인 경우 또는 m_isPlayingSkill 조건이 꺼진 경우 이 단계에서 반환한다. false 값을 m_isPlayingSkill에 기록한다. m_pModelCom->Set_Animation에 true, LOCOMOTION_BLEND_SECONDS를 인자로 전달한다.
void CPart_Vehicle::Resume_Locomotion()
{
	Clear_FlightPlayback();

	// 판단 1. m_isPlayingSkill 갱신에 필요한 m_pModelCom의 조건을 먼저 확인한다. nullptr == m_pModelCom ||
	// !m_isPlayingSkill인 경우에는 이 호출을 끝낸다.
	if (nullptr == m_pModelCom || !m_isPlayingSkill)
	{
		return;
	}

	m_isPlayingSkill = false;
	(void)
		m_pModelCom->Set_Animation((m_isMoving ? m_strRunClip : m_strIdleClip).c_str(), true, LOCOMOTION_BLEND_SECONDS);
}

// 직접 호출 · CCharacter::Apply_NetworkAction(Character.cpp)
// phase 값을 m_FlightPhase에 기록한다. m_pModelCom의 Get_CurrentAnimIndex 결과를 m_iFlightAnimation에 기록한다.
bool CPart_Vehicle::Set_FlightPlayback(
	const vector<string>& clips,
	const LostArk::Shared::VEHICLE_FLIGHT_PHASE phase,
	const f32_t phaseAge,
	const f32_t phaseDuration,
	const f32_t loopStart,
	const f32_t loopEnd,
	const f32_t landingStart)
{
	using LostArk::Shared::VEHICLE_FLIGHT_PHASE;
	f32_t start = 0.f, duration = 0.f;

	// 판단 1. phaseAge가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pModelCom || clips.size() != 1u || phase <= VEHICLE_FLIGHT_PHASE::GROUNDED ||
		phase >= VEHICLE_FLIGHT_PHASE::END || !std::isfinite(phaseAge) || phaseAge < 0.f ||
		!std::isfinite(phaseDuration) || phaseDuration < 0.f || !std::isfinite(loopStart) || !std::isfinite(loopEnd) ||
		!std::isfinite(landingStart) || loopStart <= 0.f || loopEnd <= loopStart || landingStart < loopEnd ||
		!Try_Get_SkillClipWindow(clips, 0u, start, duration) || landingStart >= duration ||
		(phase != VEHICLE_FLIGHT_PHASE::FLYING && phaseDuration <= 0.f))
	{
		return false;
	}

	if (!Seek_SkillChain(clips, 0.f))
	{
		return false;
	}

	m_iFlightAnimation = m_pModelCom->Get_CurrentAnimIndex();

	// Preserve the render clock across normal 30 Hz snapshots. Large corrections or
	// phase transitions still seek immediately; tiny age jitter must not reverse a wing stroke.
	if (m_FlightPhase == phase && std::abs(m_fFlightAge - phaseAge) < .25f)
	{
		m_fFlightAgeCorrection = (phaseAge - m_fFlightAge) * .2f;
	}
	else
	{
		m_fFlightAge = phaseAge;
		m_fFlightAgeCorrection = 0.f;
	}

	m_FlightPhase = phase;
	m_fFlightDuration = phaseDuration;
	m_fFlightClipDuration = duration;
	m_fFlightLoopStart = loopStart;
	m_fFlightLoopEnd = loopEnd;
	m_fFlightLandingStart = landingStart;

	return Pose_FlightMount();
}

// m_fFlightSteerPitch를 0.f로 되돌린다.
void CPart_Vehicle::Clear_FlightPlayback()
{
	if (m_FlightPhase == LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED)
	{
		return;
	}

	m_FlightPhase = LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED;
	m_iFlightAnimation = UINT32_MAX;
	m_bFlightSteeringInitialized = false;
	m_fFlightSteerYaw = m_fFlightSteerPitch = 0.f;

	if (m_pModelCom)
	{
		m_pModelCom->Clear_AnimationTransitionPose();
		m_pModelCom->Set_AnimPaused(false);
	}
}

// m_FlightPhase 값이 LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED와 같은 경우 0을 반환한다. Resolve_FlightPoseTimes에 source, target, blend를 인자로 전달한다.
f32_t CPart_Vehicle::Get_FlightClipSeconds() const
{
	// 판단 1. LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED 상태에서는 호출자에게 0.f를 반환한다.
	if (m_FlightPhase == LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED)
	{
		return 0.f;
	}

	f32_t source = 0.f, target = 0.f, blend = 0.f;

	Resolve_FlightPoseTimes(source, target, blend);

	return target;
}

// 호출 위치 · CPart_Vehicle::Pose_FlightMount
// 입력 animation를 model->Get_AnimationTickPerSecond에 전달한다. model가 해당 처리를 맡는다.
bool CPart_Vehicle::Pose_FlightRider(const shared_ptr<CModel>& model, const uint32_t animation) const
{
	// 판단 1. model의 멤버 Get_AnimationTickPerSecond에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!model || m_FlightPhase == LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED)
	{
		return false;
	}

	f32_t cursor = 0.f, duration = 0.f;
	const f32_t rate = model->Get_AnimationTickPerSecond(animation);

	if (!model->Get_AnimationProgress(animation, cursor, duration) || rate <= 0.f)
	{
		return false;
	}

	f32_t source = 0.f, target = 0.f, blend = 0.f;

	Resolve_FlightPoseTimes(source, target, blend);
	CModel::ANIMATION_TRANSITION_POSE pose{};
	pose.sourceIndex = pose.targetIndex = animation;
	pose.sourceTicks = (std::min)(source * rate, duration);
	pose.targetTicks = (std::min)(target * rate, duration);
	pose.durationSeconds = 1.f;
	pose.elapsedSeconds = blend;

	if (!model->Set_AnimationTransitionPose(pose))
	{
		return false;
	}

	model->Set_AnimPaused(true);

	return true;
}

// 호출 위치 · CPart_Vehicle::Set_FlightPlayback
// m_pModelCom가 null인 경우 또는 clipIndex 값이 clips.size() 이상인 경우 false를 반환한다. m_pModelCom->Get_AnimationName에 index를 인자로 전달한다.
bool_t CPart_Vehicle::Try_Get_SkillClipWindow(
	const vector<string>& clips, const size_t clipIndex, f32_t& outStartSeconds, f32_t& outDurationSeconds) const
{
	// 판단 1. clipIndex를 clips의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
	if (nullptr == m_pModelCom || clipIndex >= clips.size())
	{
		return false;
	}

	f32_t start = 0.f;

	for (size_t step = 0u; step <= clipIndex; ++step)
	{
		uint32_t animation = UINT32_MAX;

		for (uint32_t index = 0u; index < m_pModelCom->Get_NumAnimations(); ++index)
		{
			const char_t* pName = m_pModelCom->Get_AnimationName(index);

			if (nullptr != pName && clips[step] == pName)
			{
				animation = index;
				break;
			}
		}

		f32_t position = 0.f;
		f32_t duration = 0.f;
		const f32_t ticksPerSecond = UINT32_MAX == animation ? 0.f : m_pModelCom->Get_AnimationTickPerSecond(animation);

		// 판단 2. duration가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (UINT32_MAX == animation || !m_pModelCom->Get_AnimationProgress(animation, position, duration) ||
			!std::isfinite(duration) || duration <= 0.f || !std::isfinite(ticksPerSecond) || ticksPerSecond <= 0.f)
		{
			return false;
		}

		if (step == clipIndex)
		{
			outStartSeconds = start;
			outDurationSeconds = duration / ticksPerSecond;
			return true;
		}

		start += duration / ticksPerSecond;
	}

	return false;
}

// m_pModelCom가 null인 경우 또는 m_isPlayingSkill 조건이 켜진 경우 false를 반환한다. clip 값을 인자 outClip에 기록한다. m_pModelCom->Get_AnimationName에 animation를 인자로 전달한다.
bool_t CPart_Vehicle::Try_Get_LocomotionClipTime(string& outClip, f32_t& outSeconds, f32_t& outDurationSeconds) const
{
	// 판단 1. m_pModelCom의 멤버 Get_CurrentAnimIndex에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pModelCom || m_isPlayingSkill)
	{
		return false;
	}

	const string& clip = m_isMoving ? m_strRunClip : m_strIdleClip;
	const uint32_t animation = m_pModelCom->Get_CurrentAnimIndex();
	const char_t* pName = m_pModelCom->Get_AnimationName(animation);

	/* A locomotion switch blends for a moment; until the new clip owns the
	track its position belongs to the previous one. */
	if (nullptr == pName || clip != pName)
	{
		return false;
	}

	f32_t position = 0.f;
	f32_t duration = 0.f;
	const f32_t ticksPerSecond = m_pModelCom->Get_AnimationTickPerSecond(animation);

	// 판단 2. position가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!m_pModelCom->Get_AnimationProgress(animation, position, duration) || !std::isfinite(position) ||
		position < 0.f || !std::isfinite(duration) || duration <= 0.f || !std::isfinite(ticksPerSecond) ||
		ticksPerSecond <= 0.f)
	{
		return false;
	}

	outClip = clip;
	outSeconds = position / ticksPerSecond;
	outDurationSeconds = duration / ticksPerSecond;

	return true;
}

bool CPart_Vehicle::Get_AfterimageView(CSkeletalAfterimage::MODEL_VIEW& view) const
{
	// 판단 1. view.model 갱신에 필요한 m_pModelCom의 조건을 먼저 확인한다. !m_pModelCom || !m_pShaderCom인 경우에는 false를
	// 반환한다.
	if (!m_pModelCom || !m_pShaderCom)
	{
		return false;
	}

	view.model = view.paletteModel = m_pModelCom;
	view.shader = m_pShaderCom;
	view.world = m_CombinedWorldMatrix;
	view.hiddenMeshMask = 0u;
	view.socketed = false;

	return true;
}

// Layer.cpp의 CLayer::Update_Priority가 우선 갱신에 등록된 객체에 가상 호출한다. fTimeDelta는 이번 프레임의 경과 시간(초)이다.
void CPart_Vehicle::Update_Priority(f32_t fTimeDelta)
{
}

// 탈것의 비행 포즈와 결합 월드 행렬을 갱신한 뒤 상하 흔들림과 머리 IK를 적용해 탑승 중 자세를 맞춘다.
void CPart_Vehicle::Update(f32_t fTimeDelta)
{
	const f32_t previousBob = m_fFlightBobOffset;
	const bool flight = m_FlightPhase != LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED;

	if (flight)
	{
		// 판단 1. 애니메이션이 전진한 양으로 비행 자세를 갱신한다. 음수나 유한하지 않은 경과 시간이 자세 이력에 들어가지 않게 한다.
		if (std::isfinite(fTimeDelta) && fTimeDelta > 0.f)
		{
			const f32_t correction = std::clamp(m_fFlightAgeCorrection, -.5f * fTimeDelta, .5f * fTimeDelta);

			m_fFlightAge += fTimeDelta + correction;
			m_fFlightAgeCorrection -= correction;
		}

		(void)Pose_FlightMount();
	}
	else
	{
		m_pModelCom->Update_Animation(fTimeDelta);
	}

	if (std::isfinite(fTimeDelta) && fTimeDelta > 0.f)
	{
		const f32_t span = m_fFlightLoopEnd - m_fFlightLoopStart;
		const f32_t period = (std::max)(.2f, span - (std::min)(.12f, span * .2f));
		const f32_t targetBob = m_FlightPhase == LostArk::Shared::VEHICLE_FLIGHT_PHASE::FLYING
									? .16f * std::sin(XM_2PI * m_fFlightAge / period)
									: 0.f;

		m_fFlightBobOffset += (targetBob - m_fFlightBobOffset) * (1.f - std::exp(-10.f * fTimeDelta));
	}

	__super::Update_CombinedWorldMatrix(XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr()));
	// Character supplies the previous bob before part update, then refreshes the
	// rider root afterward. Apply this frame's delta so mount, seat and anchors agree.
	m_CombinedWorldMatrix._42 += m_fFlightBobOffset - previousBob;

	if (flight)
	{
		Apply_FlightHeadIK(fTimeDelta);
	}
}

// 캐릭터가 파츠를 갱신한 뒤 호출한다. 반투명 메시와 그림자의 필요 여부는 서로 독립적이다.
void CPart_Vehicle::Update_Late(f32_t fTimeDelta)
{
	// 판단 1. 탑승자를 숨길 때 탈것이나 그림자만 남지 않게 큐 등록 전에 확인한다.
	if (Is_CharacterPresentationHidden())
	{
		return;
	}

	auto& game = CGameInstance::Get();
	game.Add_RenderObject(RENDERGROUP::NONBLEND, static_pointer_cast<CGameObject>(shared_from_this()));

	if (m_hasTranslucentMeshes)
	{
		game.Add_RenderObject(RENDERGROUP::BLEND, static_pointer_cast<CGameObject>(shared_from_this()));
	}

	if (game.Is_ShadowLightEnabled())
	{
		game.Add_RenderObject(RENDERGROUP::SHADOW, static_pointer_cast<CGameObject>(shared_from_this()));
	}
}

// 불투명 메시만 그린다. 같은 모델의 반투명 메시는 Render_Group이 별도 호출한다.
HRESULT CPart_Vehicle::Render()
{
	if (Is_CharacterPresentationHidden())
	{
		return S_OK;
	}

	if (FAILED(Bind_ShaderResources()))
	{
		return E_FAIL;
	}

	for (uint32_t i = 0; i < m_pModelCom->Get_NumMeshes(); ++i)
	{
		const auto* surface = m_pModelCom->Get_MaterialSurface(i);

		// 판단 1. 원본 프로그램 18과 88은 반투명 큐가 맡는다. 여기서도 그리면 표면이 중복된다.
		if (Resolve_TranslucentSourcePass(surface) != 0u)
		{
			continue;
		}

		// 판단 2. 지정된 캐릭터 재질에만 기존 6번 패스를 적용한다.
		uint32_t materialPass = 0u;

		if (surface && surface->family == Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
		{
			const auto program = surface->sourceCharacter.program;

			if (program == 6u || program == 7u || program == 19u || program == 20u)
			{
				materialPass = 6u;
			}
		}

		if (FAILED(Bind_DeferredMaterialInputs(*m_pModelCom, m_pShaderCom, i, {}, nullptr)) ||
			FAILED(Render_Mesh(i, materialPass)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// Renderer.cpp의 CRenderer가 객체가 제출된 렌더 그룹을 인자로 가상 호출한다. 같은 객체도 그룹에 따라 다른 패스로 그릴 수 있다.
HRESULT CPart_Vehicle::Render_Group(RENDERGROUP group)
{
	return RENDERGROUP::BLEND == group ? Render_Translucent() : Render();
}

// 이 구현은 추가 준비 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
HRESULT CPart_Vehicle::Initialize_Prototype()
{
	return S_OK;
}

HRESULT CPart_Vehicle::Initialize(void* pArg)
{
	if (nullptr == pArg)
	{
		return E_FAIL;
	}

	const auto pDesc = static_cast<PART_VEHICLE_DESC*>(pArg);

	m_strIdleClip = pDesc->strIdleClip;
	m_strRunClip = pDesc->strRunClip;
	m_strSeatBone = pDesc->strSeatBone;
	m_vSeatOffset = pDesc->vSeatOffset;

	// 판단 1. 부모 변환과 모델을 먼저 준비해야 좌석 본과 대기 클립을 검사할 수 있다.
	if (FAILED(__super::Initialize(pArg)) || FAILED(Ready_Components(pDesc)))
	{
		return E_FAIL;
	}

	return Ready_MountPose();
}

HRESULT CPart_Vehicle::Ready_MountPose()
{
	// 판단 1. 좌석이 없거나 대기 자세를 시작할 수 없으면 복제 중인 파츠를 등록하지 않는다.
	if (!m_pModelCom->Has_Bone(m_strSeatBone.c_str()) || !m_pModelCom->Set_Animation(m_strIdleClip.c_str(), true))
	{
		return E_FAIL;
	}

	// 같은 모델의 재질 구성은 바뀌지 않으므로 매 프레임 모든 메시를 검사할 필요가 없다.
	for (uint32_t i = 0; i < m_pModelCom->Get_NumMeshes(); ++i)
	{
		m_hasTranslucentMeshes |= 0u != Resolve_TranslucentSourcePass(m_pModelCom->Get_MaterialSurface(i));
	}

	// 판단 2. 루트 이동과 좌석 회전 보정은 지원하는 모델에서만 적용한다.
	if (m_pModelCom->Has_Bone(ROOT_MOTION_BONE))
	{
		(void)m_pModelCom->Enable_RootMotionSuppression(ROOT_MOTION_BONE, ROOT_MOTION_VERTICAL_AXIS);
	}

	// 기준 회전의 역행렬을 보관해 탑승자가 현재 좌석의 회전 변화량만 따라가게 한다.
	matrix_t restRotation{};

	if (Try_Get_NormalizedRotation(m_pModelCom->Get_BoneMatrix(m_strSeatBone.c_str()), restRotation))
	{
		XMStoreFloat4x4(&m_RestSeatRotationInverse, XMMatrixTranspose(restRotation));
		m_hasRestSeatRotation = true;
	}

	return S_OK;
}

// Renderer.cpp의 CRenderer::Render_Shadow가 그림자 그룹에 제출된 객체에 가상 호출한다.
HRESULT CPart_Vehicle::Render_Shadow()
{
	// 판단 1. 색상 큐에서 나눈 재질도 그림자에서는 같은 1번 패스로 그린다.
	if (Is_CharacterPresentationHidden())
	{
		return S_OK;
	}

	constexpr uint32_t ANIMATED_SHADOW_PASS = 1u;

	if (FAILED(Bind_ShadowShaderResources()))
	{
		return E_FAIL;
	}

	for (uint32_t i = 0; i < m_pModelCom->Get_NumMeshes(); ++i)
	{
		if (FAILED(m_pModelCom->Bind_Material(m_pShaderCom, "g_DiffuseTexture", i, aiTextureType_DIFFUSE, 0)) ||
			FAILED(Render_Mesh(i, ANIMATED_SHADOW_PASS)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// 탈것 파트의 약한 소유자 참조가 유효하면 캐릭터의 월드 표현 숨김 요청을 따른다.
bool_t CPart_Vehicle::Is_CharacterPresentationHidden() const
{
	const auto owner = m_pCharacterPresentationOwner.lock();

	return owner && owner->Is_WorldPresentationHidden();
}

HRESULT CPart_Vehicle::Ready_Components(const PART_VEHICLE_DESC* pDesc)
{
	if (FAILED(
			__super::Add_Component(pDesc->iPrototypeLevelIndex, pDesc->strShaderTag, TEXT("Com_Shader"), m_pShaderCom)))
	{
		return E_FAIL;
	}

	if (FAILED(__super::Add_Component(pDesc->iPrototypeLevelIndex, pDesc->strModelTag, TEXT("Com_Model"), m_pModelCom)))
	{
		return E_FAIL;
	}

	return S_OK;
}

HRESULT CPart_Vehicle::Bind_ShaderResources()
{
	// 판단 1. 탈것 모델의 월드 행렬과 카메라 뷰·투영을 셰이더에 연결하고 하나라도 실패하면 E_FAIL을 반환한다.
	if (FAILED(__super::Bind_WorldMatrix(m_pShaderCom, "g_WorldMatrix")) ||
		FAILED(CGameInstance::Get().Bind_Transform(m_pShaderCom, "g_ViewMatrix", D3DTS::VIEW)) ||
		FAILED(CGameInstance::Get().Bind_Transform(m_pShaderCom, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	return S_OK;
}

HRESULT CPart_Vehicle::Bind_ShadowShaderResources()
{
	// 판단 1. 탈것 그림자 패스에 모델의 월드 행렬과 광원의 뷰·투영 행렬을 연결하며 실패 시 E_FAIL을 반환한다.
	if (FAILED(__super::Bind_WorldMatrix(m_pShaderCom, "g_WorldMatrix")) ||
		FAILED(CGameInstance::Get().Bind_ShadowLight_ShaderResource(m_pShaderCom, "g_ViewMatrix", D3DTS::VIEW)) ||
		FAILED(CGameInstance::Get().Bind_ShadowLight_ShaderResource(m_pShaderCom, "g_ProjMatrix", D3DTS::PROJ)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// 반투명 표면은 공통 광원을 준비하고 메시마다 해당 광원과 재질을 연결한다.
HRESULT CPart_Vehicle::Render_Translucent()
{
	if (Is_CharacterPresentationHidden())
	{
		return S_OK;
	}

	if (FAILED(Bind_ShaderResources()) || FAILED(CMapAssetRenderUtils::Bind_SourceCharacterForwardLights(m_pShaderCom)))
	{
		return E_FAIL;
	}

	for (uint32_t i = 0; i < m_pModelCom->Get_NumMeshes(); ++i)
	{
		const uint32_t pass = Resolve_TranslucentSourcePass(m_pModelCom->Get_MaterialSurface(i));

		if (0u == pass)
		{
			continue;
		}

		if (FAILED(Bind_DeferredMaterialInputs(*m_pModelCom, m_pShaderCom, i, {}, nullptr)) ||
			FAILED(m_pModelCom->Bind_SourceCharacterForwardLight(m_pShaderCom, i)) || FAILED(Render_Mesh(i, pass)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

// 불투명, 반투명, 그림자가 각자 재질을 준비한 다음 호출한다.
// 판단 1. 현재 메시의 본 행렬까지 연결한 뒤 패스를 적용해야 이전 자세로 그리지 않는다.
HRESULT CPart_Vehicle::Render_Mesh(uint32_t mesh, uint32_t pass)
{
	if (FAILED(m_pModelCom->Bind_BoneMatrices(m_pShaderCom, "g_BoneMatrices", mesh)))
	{
		return E_FAIL;
	}

	if (FAILED(m_pShaderCom->Begin(pass)))
	{
		return E_FAIL;
	}

	if (FAILED(m_pModelCom->Render(mesh)))
	{
		return E_FAIL;
	}

	return S_OK;
}

// m_pModelCom->Set_BoneLocalMatrix에 body, local를 인자로 전달한다.
bool CPart_Vehicle::Pose_FlightMount()
{
	if (!Pose_FlightRider(m_pModelCom, m_iFlightAnimation))
	{
		return false;
	}

	// Snapshot application follows Object::Update and can install another pose
	// before rendering. Correct every mount pose, not just the frame update:
	// the installed bip001 local Z contains about 1.2 m of authored ascent,
	// while the Server already owns that altitude. Rider bones stay unchanged.
	const int body = m_pModelCom->Find_BoneIndex("bip001");
	matrix_t local{}, rest{};

	if (body >= 0 && m_pModelCom->Get_BoneLocalMatrix(body, local) && m_pModelCom->Get_BoneRestLocalMatrix(body, rest))
	{
		local.r[3] = XMVectorSetZ(local.r[3], XMVectorGetZ(rest.r[3]));
		m_pModelCom->Set_BoneLocalMatrix(body, local);
		m_pModelCom->Refresh_BoneCombinedMatrices();
	}

	return true;
}

// 호출 위치 · CPart_Vehicle::Update
// 위치 벡터를 입력 행렬 기준으로 변환한다. 계산 입력은 headPose.r[3], world이다.
void CPart_Vehicle::Apply_FlightHeadIK(const f32_t deltaSeconds)
{
	if (!m_pModelCom || !m_pParentMatrix || !std::isfinite(deltaSeconds) || deltaSeconds <= 0.f)
	{
		return;
	}

	const matrix_t world = XMLoadFloat4x4(&m_CombinedWorldMatrix);
	const matrix_t owner = XMLoadFloat4x4(m_pParentMatrix);
	const float heading = std::atan2(XMVectorGetX(owner.r[2]), XMVectorGetZ(owner.r[2]));
	const float y = XMVectorGetY(owner.r[3]);

	if (!m_bFlightSteeringInitialized)
	{
		m_fFlightPreviousHeading = heading;
		m_fFlightPreviousY = y;
		m_bFlightSteeringInitialized = true;
	}

	const float turn = std::remainder(heading - m_fFlightPreviousHeading, XM_2PI) / deltaSeconds;
	const float climb = (y - m_fFlightPreviousY) / deltaSeconds;

	m_fFlightPreviousHeading = heading;
	m_fFlightPreviousY = y;

	const float alpha = 1.f - std::exp(-7.f * deltaSeconds);

	m_fFlightSteerYaw += (std::clamp(turn * .18f, -.45f, .45f) - m_fFlightSteerYaw) * alpha;
	m_fFlightSteerPitch += (std::clamp(climb * .08f, -.25f, .25f) - m_fFlightSteerPitch) * alpha;

	const int head = m_pModelCom->Find_BoneIndex("bip001-head");
	const int tip = m_pModelCom->Find_BoneIndex("b_m_00");
	matrix_t headPose{}, tipPose{};

	// 판단 1. 머리와 끝 본이 모두 있어야 두 위치의 차이로 비행 방향을 정할 수 있다. 다른 골격에 잘못된 본 인덱스를 적용하지 않는다.
	if (head < 0 || tip < 0 || !m_pModelCom->Get_BoneCombinedMatrix(head, headPose) ||
		!m_pModelCom->Get_BoneCombinedMatrix(tip, tipPose))
	{
		return;
	}

	const vector_t headPosition = XMVector3TransformCoord(headPose.r[3], world);
	const vector_t tipPosition = XMVector3TransformCoord(tipPose.r[3], world);
	vector_t forward = tipPosition - headPosition;

	if (XMVectorGetX(XMVector3LengthSq(forward)) < .000001f)
	{
		return;
	}

	const vector_t right = XMVector3Normalize(owner.r[0]);
	forward = XMVector3TransformNormal(
		forward,
		XMMatrixRotationY(m_fFlightSteerYaw) * XMMatrixRotationAxis(right, -m_fFlightSteerPitch));

	const vector_t target = headPosition + forward;

	// CCD on the installed neck/head chain. Each local rotation is expressed in its
	// actual parent basis; no imported bone-axis or 90-degree correction is assumed.
	const char* chain[] = {"bip001-neck", "bip001-neck1", "bip001-neck2", "bip001-head"};

	for (const char* name : chain)
	{
		const int joint = m_pModelCom->Find_BoneIndex(name);

		if (joint < 0)
		{
			continue;
		}

		const int parent = m_pModelCom->Get_BoneParentIndex(joint);
		matrix_t local{}, parentPose{}, jointPose{};

		if (parent < 0 || !m_pModelCom->Get_BoneLocalMatrix(joint, local) ||
			!m_pModelCom->Get_BoneCombinedMatrix(parent, parentPose) ||
			!m_pModelCom->Get_BoneCombinedMatrix(joint, jointPose) ||
			!m_pModelCom->Get_BoneCombinedMatrix(tip, tipPose))
		{
			continue;
		}

		const matrix_t inverseParent = XMMatrixInverse(nullptr, parentPose * world);
		const vector_t pivot = XMVector3TransformCoord(jointPose.r[3], world);
		vector_t from = XMVector3TransformNormal(XMVector3TransformCoord(tipPose.r[3], world) - pivot, inverseParent);
		vector_t to = XMVector3TransformNormal(target - pivot, inverseParent);

		if (XMVectorGetX(XMVector3LengthSq(from)) < .000001f || XMVectorGetX(XMVector3LengthSq(to)) < .000001f)
		{
			continue;
		}

		from = XMVector3Normalize(from);
		to = XMVector3Normalize(to);
		vector_t axis = XMVector3Cross(from, to);

		if (XMVectorGetX(XMVector3LengthSq(axis)) < .000001f)
		{
			continue;
		}

		const float angle = (std::min)(.12f, std::acos(std::clamp(XMVectorGetX(XMVector3Dot(from, to)), -1.f, 1.f)));
		const vector_t translation = local.r[3];
		local = local * XMMatrixRotationAxis(XMVector3Normalize(axis), angle);
		local.r[3] = translation;
		m_pModelCom->Set_BoneLocalMatrix(joint, local);
		m_pModelCom->Refresh_BoneCombinedMatrices();
	}
}

// 1.f 값을 인자 blend에 기록한다.
void CPart_Vehicle::Resolve_FlightPoseTimes(f32_t& source, f32_t& target, f32_t& blend) const
{
	using LostArk::Shared::VEHICLE_FLIGHT_PHASE;
	blend = 1.f;

	// 판단 1. 이륙과 착륙은 비행 루프와 다른 시간 범위를 사용한다. 현재 비행 단계에 맞는 구간을 정한 뒤 겹치는 구간을 보간한다.
	if (m_FlightPhase == VEHICLE_FLIGHT_PHASE::TAKEOFF)
	{
		source = target = m_fFlightLoopStart * std::clamp(m_fFlightAge / m_fFlightDuration, 0.f, 1.f);
	}
	else if (m_FlightPhase == VEHICLE_FLIGHT_PHASE::LANDING)
	{
		source = target = m_fFlightLandingStart + (m_fFlightClipDuration - m_fFlightLandingStart) *
													  std::clamp(m_fFlightAge / m_fFlightDuration, 0.f, 1.f);
	}
	else
	{
		const f32_t span = m_fFlightLoopEnd - m_fFlightLoopStart;
		const f32_t overlap = (std::min)(.12f, span * .2f);

		// Overlap the end with the start, then resume after that already-played prefix.
		const f32_t time =
			m_fFlightAge < span ? m_fFlightAge : overlap + std::fmod(m_fFlightAge - span, span - overlap);

		source = target = m_fFlightLoopStart + time;

		if (time > span - overlap)
		{
			target = m_fFlightLoopStart + time - (span - overlap);
			blend = (time - (span - overlap)) / overlap;
			blend = blend * blend * (3.f - 2.f * blend);
		}
	}

	source = std::clamp(source, 0.f, m_fFlightClipDuration - .0001f);
	target = std::clamp(target, 0.f, m_fFlightClipDuration - .0001f);
}

// 탑승물 파트 원형의 초기화를 끝내고 단독 소유권을 반환한다. 실패하면 진단을 남기고 nullptr를 반환한다.
unique_ptr<CPart_Vehicle> CPart_Vehicle::Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto pInstance = unique_ptr<CPart_Vehicle>(new CPart_Vehicle(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize_Prototype()))
	{
		OutputDebugStringA("[Client][PartVehicle] Create failed.\n");
		return nullptr;
	}

	return pInstance;
}

// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 원형 태그를 찾은 뒤 가상 호출한다. pArg는 이번 인스턴스의 초기화 입력이다.
shared_ptr<CPrototype> CPart_Vehicle::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CPart_Vehicle>(new CPart_Vehicle(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		OutputDebugStringA("[Client][PartVehicle] Clone failed.\n");
		return nullptr;
	}

	return pInstance;
}

NS_END
