#include "Client_StdDefines.h"
#include <WinSock2.h>
#include <dinput.h>
#include "imgui.h"
#include "Camera_Free.h"
#include "CombatHUDViewModel.h"
#include "Effect_Presentation.h"
#include "CameraShakeService.h"
#include "Transform.h"
#include "UIInputRouter.h"

static constexpr f32_t SHAKE_TRANSLATION_METERS_PER_UNIT = 0.01f;
static constexpr f32_t MIN_SHAKE_FOVY = 10.f;
static constexpr f32_t MAX_SHAKE_FOVY = 170.f;
static constexpr f32_t FOLLOW_TARGET_DISCONTINUITY_METERS = 12.f;
static constexpr uint32_t ANCIENT_SEA_VEHICLE_ID = 9523u;
static constexpr f32_t VEHICLE_ORBIT_RADIANS_PER_PIXEL = 0.0035f;
static constexpr f32_t VEHICLE_ORBIT_MIN_PITCH = -0.15f;
static constexpr f32_t VEHICLE_ORBIT_MAX_PITCH = 1.35f;

NS_BEGIN(Client)
// pDevice, pContext를 기반 클래스 CCamera의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CCamera_Free::CCamera_Free(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CCamera{pDevice, pContext}

{
}

CCamera_Free::~CCamera_Free()
{
}

void CCamera_Free::Update_Priority(f32_t fTimeDelta)
{
	// 판단 1. Layer.cpp의 CLayer::Update_Priority가 우선 갱신에 등록된 객체에 가상 호출한다. fTimeDelta는 이번 프레임의 경과 시간(초)이다.
	Update_Shortcuts();

	if (!m_bFollowEnabled && !Is_PresentationOverrideActive())
	{
		Update_FreeCamera(fTimeDelta);
		__super::Update_PipeLine();
	}
}

// 자유 이동은 우선 갱신에서, 추적은 대상의 이동이 끝난 뒤 후처리에서 계산한다.
void CCamera_Free::Update(f32_t fTimeDelta)
{
}

// Layer.cpp의 CLayer::Update_Late가 후처리 갱신에 등록된 객체에 가상 호출한다. fTimeDelta는 이번 프레임의 경과 시간(초)이다.
void CCamera_Free::Update_Late(f32_t fTimeDelta)
{
	CEffectPresentationService::Set_FrameCamera(static_pointer_cast<CCamera_Free>(shared_from_this()));
	Update_VehicleOrbitInput();

	// 판단 1. 연출이 정한 자세는 유지한다. 일반 카메라는 이전 프레임에 적용한 흔들림부터 뺀다.
	const bool_t hasOverride = Is_PresentationOverrideActive();

	if (hasOverride)
	{
		m_bFollowInitialized = false;
		m_vAppliedShakeOffset = {};
	}
	else
	{
		Remove_AppliedCameraShake();
	}

	// 판단 2. 연출·자유 이동에서도 흔들림의 시간은 흐른다. 추적 카메라만 표본을 자세에 더한다.
	if (hasOverride || !m_bFollowEnabled)
	{
		CAMERA_SHAKE_SAMPLE Unused;
		CCameraShakeService::Sample(fTimeDelta, Unused);
		return;
	}

	Update_FollowCamera(fTimeDelta);
	Apply_CameraShake(fTimeDelta);

	if (m_bFollowEnabled)
	{
		__super::Update_PipeLine();
	}
}

// 카메라의 결과는 다른 객체가 사용할 뷰와 투영 행렬이다. 자체 메시를 제출할 일은 없다.
HRESULT CCamera_Free::Render()
{
	return S_OK;
}

// pFollowTarget 값을 m_pFollowTarget에 기록한다. Update_FollowCamera에 0.f를 인자로 전달한다.
void CCamera_Free::Set_FollowTarget(const shared_ptr<CTransform>& pFollowTarget)
{
	const bool_t targetChanged = m_pFollowTarget.lock() != pFollowTarget;

	if (targetChanged)
	{
		m_bFollowInitialized = false;
		m_isVehicleOrbitActive = false;
		m_isVehicleOrbitDragging = false;
	}

	m_pFollowTarget = pFollowTarget;
	m_bFollowEnabled = m_bFollowRequested && nullptr != pFollowTarget;

	if (targetChanged && m_bFollowEnabled && !Is_PresentationOverrideActive())
	{
		Update_FollowCamera(0.f);
		__super::Update_PipeLine();
	}
}

// isEnabled 값을 m_bFollowRequested에 기록한다. Update_FollowCamera에 0.f를 인자로 전달한다.
void CCamera_Free::Set_FollowEnabled(bool_t isEnabled)
{
	m_bFollowRequested = isEnabled;

	const bool_t nextEnabled = m_bFollowRequested && !m_pFollowTarget.expired();

	// 판단 1. 추적을 계속하는 프레임과 추적으로 처음 들어가는 프레임은 시작 자세가 다르다. 모드가 바뀔 때만 전환 상태를 갱신한다.
	if (m_bFollowEnabled != nextEnabled)
	{
		m_bFollowInitialized = false;
	}

	m_bFollowEnabled = nextEnabled;

	if (!nextEnabled)
	{
		m_isVehicleOrbitActive = false;
		m_isVehicleOrbitDragging = false;
	}

	if (m_bFollowEnabled && !m_bFollowInitialized && !Is_PresentationOverrideActive())
	{
		Update_FollowCamera(0.f);
		__super::Update_PipeLine();
	}
}

// 이 구현은 추가 준비 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
HRESULT CCamera_Free::Initialize_Prototype()
{
	return S_OK;
}

// Clone이 넘긴 CAMERA_FREE_DESC로 이동 속도·추적 자세를 설정한다. 인자가 없거나 속도·롤·추적 응답이 유효하지 않으면 카메라를 등록하기 전에 실패한다.
HRESULT CCamera_Free::Initialize(void* pArg)
{
	if (nullptr == pArg)
	{
		return E_FAIL;
	}

	auto pDesc = static_cast<CAMERA_FREE_DESC*>(pArg);

	// 판단 1. pDesc->fSpeedPerSec가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(pDesc->fSpeedPerSec) || pDesc->fSpeedPerSec <= 0.f ||
		!std::isfinite(pDesc->fFollowRollDegrees) || !std::isfinite(pDesc->fFollowResponse) ||
		pDesc->fFollowResponse < 0.f)
	{
		return E_INVALIDARG;
	}

	m_fInitialMoveSpeed = pDesc->fSpeedPerSec;
	m_fFreeMoveSpeed = pDesc->fSpeedPerSec;

	m_fMouseSensor = pDesc->fMouseSensor;
	m_pFollowTarget = pDesc->pFollowTarget;
	m_vPositionOffset = pDesc->vPositionOffset;
	m_vLookOffset = pDesc->vLookOffset;
	m_fFollowResponse = pDesc->fFollowResponse;
	m_fFollowRollDegrees = pDesc->fFollowRollDegrees;
	m_allowCapturedKeyboardInput = pDesc->allowCapturedKeyboardInput;
	m_bFollowRequested = pDesc->isFollowEnabled;
	m_bFollowEnabled = m_bFollowRequested && nullptr != pDesc->pFollowTarget;
	m_vCurrentLookAt = pDesc->vAt;

	if (FAILED(__super::Initialize(pArg)))
	{
		return E_FAIL;
	}

	if (0.f != m_fFollowRollDegrees)
	{
		Apply_FollowRoll();
		__super::Update_PipeLine();
	}

	m_fBaseFovy = m_fFovy;
	m_vAppliedShakeOffset = {};
	CCameraShakeService::Clear();

	return S_OK;
}

// 직접 호출 · CLevel_KoukuSaydonArena::Bind_CameraToLocalCharacter(Level_KoukuSaydonArena.cpp)
// Begin_PresentationOverride에 owner, PRESENTATION_PRIORITY::OBSERVER_HOLD를 인자로 전달한다.
void CCamera_Free::Set_SpectateFrozen(const bool_t frozen)
{
	constexpr uint64_t owner = 0x5350454354444541ull;

	if (frozen)
	{
		// Retain the displayed pose (including an ALT_V cut) until this same player revives.
		(void)Begin_PresentationOverride(owner, PRESENTATION_PRIORITY::OBSERVER_HOLD);
	}
	else if (Is_PresentationOverrideOwnedBy(owner))
	{
		(void)End_PresentationOverrideAtCurrentPose(owner);
	}
}

void CCamera_Free::Set_MouseLookEnabled(bool_t isEnabled)
{
	m_bMouseLookEnabled = isEnabled;
}

// 직접 호출 · CLevel_KoukuSaydonArena::Set_DebugCameraSpeed(Level_KoukuSaydonArena.cpp)
// metersPerSecond 값을 m_fFreeMoveSpeed에 기록한다.
bool_t CCamera_Free::Set_FreeMoveSpeed(const f32_t metersPerSecond)
{
	// 판단 1. metersPerSecond가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(metersPerSecond) || metersPerSecond < MIN_FREE_MOVE_SPEED ||
		metersPerSecond > MAX_FREE_MOVE_SPEED)
	{
		return false;
	}

	m_fFreeMoveSpeed = metersPerSecond;

	return true;
}

// vPositionOffset 값을 m_vPositionOffset에 기록한다.
void CCamera_Free::Set_PositionOffset(const float3_t& vPositionOffset)
{
	if (!std::isfinite(vPositionOffset.x) || !std::isfinite(vPositionOffset.y) || !std::isfinite(vPositionOffset.z))
	{
		return;
	}

	m_vPositionOffset = vPositionOffset;
}

// 직접 호출 · CLevel_Bern::Set_FollowCameraProfile(Level_Bern.cpp)
// vPositionOffset 값을 m_vPositionOffset에 기록한다. Update_FollowCamera에 0.f를 인자로 전달한다.
bool_t CCamera_Free::Set_FollowPose(
	const float3_t& vPositionOffset,
	const float3_t& vLookOffset,
	const f32_t rollDegrees,
	const f32_t fovYDegrees,
	const f32_t followResponse)
{
	// 판단 1. vPositionOffset.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (nullptr == m_pTransformCom || !std::isfinite(vPositionOffset.x) || !std::isfinite(vPositionOffset.y) ||
		!std::isfinite(vPositionOffset.z) || !std::isfinite(vLookOffset.x) || !std::isfinite(vLookOffset.y) ||
		!std::isfinite(vLookOffset.z) || !std::isfinite(rollDegrees) || !std::isfinite(fovYDegrees) ||
		fovYDegrees <= 1.f || fovYDegrees >= 179.f || !std::isfinite(followResponse) || followResponse < 0.f)
	{
		return false;
	}

	const vector_t direction = XMLoadFloat3(&vLookOffset) - XMLoadFloat3(&vPositionOffset);
	const f32_t lengthSquared = XMVectorGetX(XMVector3LengthSq(direction));
	const f32_t horizontalSquared = (vLookOffset.x - vPositionOffset.x) * (vLookOffset.x - vPositionOffset.x) +
									(vLookOffset.z - vPositionOffset.z) * (vLookOffset.z - vPositionOffset.z);

	if (!std::isfinite(lengthSquared) || lengthSquared <= 0.000001f || horizontalSquared <= lengthSquared * 0.000001f)
	{
		return false;
	}

	// An active cinematic keeps the visible pose; the next follow frame uses
	// these settings without changing ownership or the user's F6 mode.
	if (!Is_PresentationOverrideActive())
	{
		Remove_AppliedCameraShake();
	}

	m_vPositionOffset = vPositionOffset;
	m_vLookOffset = vLookOffset;
	m_fFollowRollDegrees = rollDegrees;
	m_fFollowResponse = followResponse;
	m_fBaseFovy = fovYDegrees;
	m_bFollowInitialized = false;

	if (!Is_PresentationOverrideActive())
	{
		m_fFovy = fovYDegrees;

		if (m_bFollowEnabled)
		{
			Update_FollowCamera(0.f);
		}

		__super::Update_PipeLine();
	}

	return true;
}

// 직접 호출 · CLevel_Bern::Update_ShipCamera(Level_Bern.cpp)
// vPositionOffset 값을 m_vPositionOffset에 기록한다.
bool_t CCamera_Free::Set_FollowLens(
	const float3_t& vPositionOffset, const float3_t& vLookOffset, const f32_t fovYDegrees)
{
	const f32_t dx = vLookOffset.x - vPositionOffset.x;
	const f32_t dy = vLookOffset.y - vPositionOffset.y;
	const f32_t dz = vLookOffset.z - vPositionOffset.z;

	// 판단 1. dx가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz) || !std::isfinite(fovYDegrees) ||
		fovYDegrees <= 1.f || fovYDegrees >= 179.f || dx * dx + dz * dz <= (dx * dx + dy * dy + dz * dz) * 0.000001f)
	{
		return false;
	}

	// Unlike Set_FollowPose the follow keeps its eased eye, so each frame's
	// offset change travels through the same follow response.
	m_vPositionOffset = vPositionOffset;
	m_vLookOffset = vLookOffset;
	m_fBaseFovy = fovYDegrees;

	if (!Is_PresentationOverrideActive())
	{
		m_fFovy = fovYDegrees;
	}

	return true;
}

// 직접 호출 · CClassSelectionPresentation::Inspect_World(ClassSelectionPresentation_Inspection.cpp)
// false 값을 m_bFollowEnabled에 기록한다. m_pTransformCom->Set_State에 STATE::POSITION, eye를 인자로 전달한다.
void CCamera_Free::Frame_Area(const float3_t& center, const f32_t radius)
{
	if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(center.z) || !std::isfinite(radius) ||
		radius <= 0.f || nullptr == m_pTransformCom)
	{
		return;
	}

	m_bFollowEnabled = false;
	m_bFollowRequested = false;
	m_bFollowInitialized = false;
	m_vAppliedShakeOffset = {};

	const vector_t lookAt = XMLoadFloat3(&center);
	const vector_t eye = XMVectorSet(center.x, center.y + radius * 0.65f, center.z - radius, 1.f);

	m_pTransformCom->Set_State(STATE::POSITION, eye);
	m_pTransformCom->LookAt(lookAt);
	XMStoreFloat3(&m_vCurrentLookAt, lookAt);
	__super::Update_PipeLine();
}

// m_fDragonCameraDistance 값을 인자 distance에 기록한다.
void CCamera_Free::Get_DragonCameraSettings(
	f32_t& distance, f32_t& pitch, f32_t& height, bool_t& enabled, bool_t& followHeading) const
{
	distance = m_fDragonCameraDistance;
	pitch = m_fDragonCameraPitchDegrees;
	height = m_fDragonCameraLookHeight;
	enabled = m_bDragonOrbitEnabled;
	followHeading = m_bDragonFollowHeading;
}

// 직접 호출 · CVehicleDebugPanel::Render(VehicleDebugPanel.cpp)
// pitch를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
bool_t CCamera_Free::Set_DragonCameraSettings(
	const f32_t distance, const f32_t pitch, const f32_t height, const bool_t enabled, const bool_t followHeading)
{
	// 판단 1. distance가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(distance) || !std::isfinite(pitch) || !std::isfinite(height) || distance < 4.f ||
		distance > 80.f || pitch < -8.f || pitch > 75.f || height < 0.f || height > 15.f)
	{
		return false;
	}

	m_fDragonCameraDistance = m_fVehicleOrbitRadius = distance;
	m_fDragonCameraPitchDegrees = pitch;
	m_fVehicleOrbitPitch = XMConvertToRadians(pitch);
	m_fDragonCameraLookHeight = height;
	m_bDragonOrbitEnabled = enabled;
	m_bDragonFollowHeading = followHeading;

	return true;
}

void CCamera_Free::Update_Shortcuts()
{
	// 판단 1. GetForegroundWindow() 값이 g_hWnd와 다른 경우 이 단계에서 반환한다.
	if (GetForegroundWindow() != g_hWnd)
	{
		return;
	}

	if (ImGui::GetIO().WantTextInput || CUIInputRouter::Get().Is_TextInputActive())
	{
		return;
	}

	const bool_t useRawKeyboard = m_allowCapturedKeyboardInput;
	const auto keyPressed = [useRawKeyboard](const uint8_t keyCode)
	{
		return useRawKeyboard ? CGameInstance::Get().Get_DIKeyPressedRaw(keyCode)
							  : CGameInstance::Get().Get_DIKeyPressed(keyCode);
	};

	if (keyPressed(DIK_F6) && !m_pFollowTarget.expired())
	{
		Set_FollowEnabled(!m_bFollowRequested);
	}

	if (!m_bFollowEnabled && keyPressed(DIK_TAB))
	{
		m_bMouseLookEnabled = !m_bMouseLookEnabled;
	}
}

// pFollowTarget가 null인 경우 이 단계에서 반환한다. 입력 fTimeDelta와 pFollowTarget, positionOffset를 Update_VehicleOrbitOffsets에 전달한다.
void CCamera_Free::Update_FollowCamera(f32_t fTimeDelta)
{
	const shared_ptr<CTransform> pFollowTarget = m_pFollowTarget.lock();

	// 판단 1. pFollowTarget의 멤버 Get_State에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pFollowTarget)
	{
		m_bFollowEnabled = false;
		m_bFollowInitialized = false;
		return;
	}

	const vector_t vTargetPosition = pFollowTarget->Get_State(STATE::POSITION);

	if (XMVector3IsNaN(vTargetPosition) || XMVector3IsInfinite(vTargetPosition))
	{
		return;
	}

	const vector_t targetDelta = vTargetPosition - XMLoadFloat3(&m_vPreviousFollowTarget);
	const bool_t targetDiscontinuity =
		m_bFollowInitialized && XMVectorGetX(XMVector3LengthSq(targetDelta)) >
									FOLLOW_TARGET_DISCONTINUITY_METERS * FOLLOW_TARGET_DISCONTINUITY_METERS;
	float3_t positionOffset = m_vPositionOffset;
	float3_t lookOffset = m_vLookOffset;

	Update_VehicleOrbitOffsets(fTimeDelta, pFollowTarget, positionOffset, lookOffset);

	const vector_t vDesiredEye = XMVectorSetW(vTargetPosition + XMLoadFloat3(&positionOffset), 1.f);
	const vector_t vDesiredAt = XMVectorSetW(vTargetPosition + XMLoadFloat3(&lookOffset), 1.f);

	if (!m_bFollowInitialized || targetDiscontinuity || m_fFollowResponse <= 0.f)
	{
		m_pTransformCom->Set_State(STATE::POSITION, vDesiredEye);
		XMStoreFloat3(&m_vCurrentLookAt, vDesiredAt);
		m_vAppliedShakeOffset = {};
		m_bFollowInitialized = true;
	}
	else if (std::isfinite(fTimeDelta) && fTimeDelta > 0.f)
	{
		// Exponential decay is stable across frame rates and does not delay input.
		const f32_t alpha = -std::expm1(-m_fFollowResponse * fTimeDelta);
		const vector_t vNextEye = XMVectorLerp(m_pTransformCom->Get_State(STATE::POSITION), vDesiredEye, alpha);
		const vector_t vNextAt = XMVectorLerp(XMLoadFloat3(&m_vCurrentLookAt), vDesiredAt, alpha);

		m_pTransformCom->Set_State(STATE::POSITION, XMVectorSetW(vNextEye, 1.f));
		XMStoreFloat3(&m_vCurrentLookAt, vNextAt);
	}

	XMStoreFloat3(&m_vPreviousFollowTarget, vTargetPosition);
	m_pTransformCom->LookAt(XMLoadFloat3(&m_vCurrentLookAt));

	if (0.f != m_fFollowRollDegrees)
	{
		Apply_FollowRoll();
	}
}

void CCamera_Free::Update_VehicleOrbitInput()
{
	const bool_t leftDown = 0 != (CGameInstance::Get().Get_DIMouseStateRaw(DIM::LB) & 0x80);

	const bool_t leftPressed = leftDown && !m_wasVehicleOrbitLeftDown;

	m_wasVehicleOrbitLeftDown = leftDown;

	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	const auto& ui = CUIInputRouter::Get();

	const bool_t allowed = m_isVehicleOrbitActive && m_bFollowEnabled && player.isValid &&
						   player.iVehicleId == ANCIENT_SEA_VEHICLE_ID &&
						   player.eVehicleFlightPhase != LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED &&
						   !Is_PresentationOverrideActive() && GetForegroundWindow() == g_hWnd &&
						   !CGameInstance::Get().IsMouseInputBlocked() && !ImGui::GetIO().WantCaptureMouse &&
						   !ImGui::GetIO().WantTextInput && !ui.Is_TextInputActive() &&
						   !ui.Is_MouseClaimedThisFrame() && !ui.Was_MouseClaimedLastFrame();

	if (!allowed || !leftDown)
	{
		m_isVehicleOrbitDragging = false;
	}
	else if (leftPressed)
	{
		m_isVehicleOrbitDragging = true;
	}

	// 판단 1. m_isVehicleOrbitDragging 조건이 꺼진 경우 이 단계에서 반환한다.
	if (!m_isVehicleOrbitDragging)
	{
		return;
	}

	// DirectInput deltas already integrate mouse motion over this frame.
	// Multiplying by delta time would make the orbit frame-rate dependent.
	m_fVehicleOrbitYaw = std::remainder(
		m_fVehicleOrbitYaw - CGameInstance::Get().Get_DIMouseMove(DIMM::X) * VEHICLE_ORBIT_RADIANS_PER_PIXEL,
		XM_2PI);
	m_fVehicleOrbitPitch = std::clamp(
		m_fVehicleOrbitPitch + CGameInstance::Get().Get_DIMouseMove(DIMM::Y) * VEHICLE_ORBIT_RADIANS_PER_PIXEL,
		VEHICLE_ORBIT_MIN_PITCH,
		VEHICLE_ORBIT_MAX_PITCH);
}

// 호출 위치 · CCamera_Free::Update_FollowCamera
// m_fDragonCameraPitchDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
void CCamera_Free::Update_VehicleOrbitOffsets(
	const f32_t fTimeDelta, const shared_ptr<CTransform>& target, float3_t& positionOffset, float3_t& lookOffset)
{
	const auto& player = CCombatHUDViewModel::Get().Get_Player();

	if (!player.isValid || player.iVehicleId != ANCIENT_SEA_VEHICLE_ID ||
		player.eVehicleFlightPhase == LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED || !m_bDragonOrbitEnabled)
	{
		m_isVehicleOrbitActive = false;
		m_isVehicleOrbitDragging = false;
		return;
	}

	const vector_t look = target->Get_State(STATE::LOOK);
	const f32_t x = XMVectorGetX(look), z = XMVectorGetZ(look);

	// 판단 1. 차량 방향의 수평 성분이 유한하고 길이가 있어야 궤도 방향을 구할 수 있다. 영벡터로 회전 기준을 만들지 않는다.
	if (!std::isfinite(x) || !std::isfinite(z) || x * x + z * z < 0.000001f)
	{
		return;
	}

	const f32_t heading = std::atan2(x, z);

	if (!m_isVehicleOrbitActive)
	{
		const vector_t offset = XMLoadFloat3(&positionOffset) - XMLoadFloat3(&lookOffset);
		const f32_t radius = XMVectorGetX(XMVector3Length(offset));

		if (!std::isfinite(radius) || radius < 0.001f)
		{
			return;
		}

		m_fVehicleOrbitRadius = m_fDragonCameraDistance;
		m_fVehicleOrbitYaw = std::atan2(XMVectorGetX(offset), XMVectorGetZ(offset));
		m_fVehicleOrbitPitch = XMConvertToRadians(m_fDragonCameraPitchDegrees);
		m_fVehiclePreviousHeading = heading;
		m_isVehicleOrbitActive = true;
	}
	else if (m_bDragonFollowHeading && !m_isVehicleOrbitDragging && std::isfinite(fTimeDelta) && fTimeDelta > 0.f)
	{
		// Keep the user's viewing side while following the dragon's shortest turn.
		m_fVehicleOrbitYaw =
			std::remainder(m_fVehicleOrbitYaw + std::remainder(heading - m_fVehiclePreviousHeading, XM_2PI), XM_2PI);
	}

	m_fVehiclePreviousHeading = heading;
	lookOffset.y = m_fDragonCameraLookHeight;

	const f32_t horizontal = m_fVehicleOrbitRadius * std::cos(m_fVehicleOrbitPitch);
	positionOffset = {
		lookOffset.x + horizontal * std::sin(m_fVehicleOrbitYaw),
		lookOffset.y + m_fVehicleOrbitRadius * std::sin(m_fVehicleOrbitPitch),
		lookOffset.z + horizontal * std::cos(m_fVehicleOrbitYaw)};
}

// m_fFollowRollDegrees를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
void CCamera_Free::Apply_FollowRoll()
{
	const matrix_t rotation = XMMatrixRotationAxis(
		XMVector3Normalize(m_pTransformCom->Get_State(STATE::LOOK)),
		XMConvertToRadians(m_fFollowRollDegrees));

	m_pTransformCom->Set_State(
		STATE::RIGHT,
		XMVector3TransformNormal(m_pTransformCom->Get_State(STATE::RIGHT), rotation));
	m_pTransformCom->Set_State(STATE::UP, XMVector3TransformNormal(m_pTransformCom->Get_State(STATE::UP), rotation));
}

void CCamera_Free::Update_FreeCamera(f32_t fTimeDelta)
{
	// 판단 1. DirectInput은 백그라운드에서도 표본을 받을 수 있다. 주 창에 포커스가 있을 때만 자유 카메라를 조작한다.
	if (GetForegroundWindow() != g_hWnd)
	{
		return;
	}

	const bool_t textInputActive = ImGui::GetIO().WantTextInput || CUIInputRouter::Get().Is_TextInputActive();

	const bool_t useRawKeyboard = m_allowCapturedKeyboardInput && !textInputActive;
	const auto keyState = [useRawKeyboard](const uint8_t keyCode)
	{
		return useRawKeyboard ? CGameInstance::Get().Get_DIKeyStateRaw(keyCode)
							  : CGameInstance::Get().Get_DIKeyState(keyCode);
	};

	const bool_t sprintHeld =
		!textInputActive && (0 != (keyState(DIK_LSHIFT) & 0x80) || 0 != (keyState(DIK_RSHIFT) & 0x80));

	// Scale only translation; the Transform keeps its initialized speed and
	// mouse rotation and follow-camera response retain their original time step.
	const f32_t fMoveDelta =
		fTimeDelta * (m_fFreeMoveSpeed / m_fInitialMoveSpeed) * (sprintHeld ? FREE_MOVE_SPRINT_MULTIPLIER : 1.f);

	if (!textInputActive && keyState(DIK_W) & 0x80)
	{
		m_pTransformCom->Go_Straight(fMoveDelta);
	}

	if (!textInputActive && keyState(DIK_S) & 0x80)
	{
		m_pTransformCom->Go_Backward(fMoveDelta);
	}

	if (!textInputActive && keyState(DIK_A) & 0x80)
	{
		m_pTransformCom->Go_Left(fMoveDelta);
	}

	if (!textInputActive && keyState(DIK_D) & 0x80)
	{
		m_pTransformCom->Go_Right(fMoveDelta);
	}

	if (!m_bMouseLookEnabled)
	{
		return;
	}

	// 시선 조작이 켜지면 DirectInput의 상대 이동량으로 회전한다. 별도 마우스 버튼을 누를 필요는 없다.
	const int32_t mouseMoveX = CGameInstance::Get().Get_DIMouseMove(DIMM::X);

	const int32_t mouseMoveY = CGameInstance::Get().Get_DIMouseMove(DIMM::Y);

	if (0 != mouseMoveX)
	{
		m_pTransformCom->Turn(XMVectorSet(0.f, 1.f, 0.f, 0.f), m_fMouseSensor * mouseMoveX * fTimeDelta);
	}

	if (0 != mouseMoveY)
	{
		m_pTransformCom->Turn(m_pTransformCom->Get_State(STATE::RIGHT), m_fMouseSensor * mouseMoveY * fTimeDelta);
	}
}

// m_pTransformCom->Set_State에 STATE::POSITION를 인자로 전달한다.
void CCamera_Free::Remove_AppliedCameraShake()
{
	if (0.f != m_vAppliedShakeOffset.x || 0.f != m_vAppliedShakeOffset.y || 0.f != m_vAppliedShakeOffset.z)
	{
		m_pTransformCom->Set_State(
			STATE::POSITION,
			XMVectorSetW(m_pTransformCom->Get_State(STATE::POSITION) - XMLoadFloat3(&m_vAppliedShakeOffset), 1.f));
		m_vAppliedShakeOffset = {};
	}

	// Free inspection retains a cinematic handoff's FOV. The authored follow
	// profile becomes authoritative again when follow is requested.
	if (m_bFollowEnabled)
	{
		m_fFovy = m_fBaseFovy;
	}
}

// 방향 벡터를 단위 길이로 정규화한다. 계산 입력은 m_pTransformCom->Get_State(STATE::LOOK)이다.
void CCamera_Free::Apply_CameraShake(f32_t fTimeDelta)
{
	CAMERA_SHAKE_SAMPLE Sample;
	const bool_t bActive = CCameraShakeService::Sample(fTimeDelta, Sample);

	if (!bActive || !m_bFollowEnabled || Is_PresentationOverrideActive())
	{
		return;
	}

	const vector_t vLook = XMVector3Normalize(m_pTransformCom->Get_State(STATE::LOOK));
	const vector_t vRight = XMVector3Normalize(m_pTransformCom->Get_State(STATE::RIGHT));
	const vector_t vUp = XMVector3Normalize(m_pTransformCom->Get_State(STATE::UP));
	const vector_t vOffset =
		(vLook * Sample.fForward + vRight * Sample.fRight + vUp * Sample.fUp) * SHAKE_TRANSLATION_METERS_PER_UNIT;

	XMStoreFloat3(&m_vAppliedShakeOffset, vOffset);
	m_pTransformCom->Set_State(
		STATE::POSITION,
		XMVectorSetW(m_pTransformCom->Get_State(STATE::POSITION) + vOffset, 1.f));
	m_fFovy = std::clamp(m_fBaseFovy + Sample.fFovDeltaDegrees, MIN_SHAKE_FOVY, MAX_SHAKE_FOVY);
}

// 자유 카메라 원형을 생성해 단독 소유권을 반환한다. 원형 초기화가 실패하면 진단을 남기고 nullptr를 반환한다.
unique_ptr<CCamera_Free> CCamera_Free::Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto pInstance = unique_ptr<CCamera_Free>(new CCamera_Free(pDevice, pContext));

	// 판단 1. pInstance->Initialize_Prototype의 성공을 전제로 move이 이어진다. 실패 경로에서는 nullptr를 반환해 후속 단계를 중단한다.
	if (FAILED(pInstance->Initialize_Prototype()))
	{
		OutputDebugStringA("[Client][Camera] Create failed.\n");
		return nullptr;
	}

	return move(pInstance);
}

// CPrototype_Manager::Clone_Prototype(Prototype_Manager.cpp)이 자유 카메라 원형을 복제한다. CAMERA_FREE_DESC로 초기화하지 못하면 복제 중인 shared_ptr를 해제하고 nullptr를 반환한다.
shared_ptr<CPrototype> CCamera_Free::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CCamera_Free>(new CCamera_Free(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		OutputDebugStringA("[Client][Camera] Clone failed.\n");
		return nullptr;
	}

	return pInstance;
}
NS_END
