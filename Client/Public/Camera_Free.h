#pragma once

#include "Client_Defines.h"
#include "Camera.h"

NS_BEGIN(Engine)
class CTransform;
NS_END

NS_BEGIN(Client)

class CCamera_Free final : public CCamera
{
public:
	static constexpr f32_t DEFAULT_ARENA_MOVE_SPEED = 20.f;
	static constexpr f32_t MIN_FREE_MOVE_SPEED = 0.1f;
	static constexpr f32_t MAX_FREE_MOVE_SPEED = 400.f;
	static constexpr f32_t FREE_MOVE_SPRINT_MULTIPLIER = 30.f;

	// 자유 카메라를 초기화할 때 마우스 감도와 추적 대상을 지정한다. 대상에 대한 카메라 위치 오프셋과 시선 오프셋은 따로 조정한다.
	typedef struct tagCameraFreeDesc : public CCamera::CAMERA_DESC
	{
		f32_t fMouseSensor = 0.1f;
		shared_ptr<CTransform> pFollowTarget = {nullptr};
		float3_t vPositionOffset = {0.4f, 7.5f, 4.5f};
		float3_t vLookOffset = {0.f, 1.2f, 0.f};
		f32_t fFollowResponse = 18.f;
		f32_t fFollowRollDegrees = 0.f;
		bool_t isFollowEnabled = {false};
		bool_t allowCapturedKeyboardInput = {false};
	} CAMERA_FREE_DESC;

private:
	// 호출 위치 · Camera_Free.cpp의 CCamera_Free::Create
	CCamera_Free(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CCamera_Free();

public:
	virtual void Update_Priority(f32_t fTimeDelta) override;
	// 재정의하는 가상 함수 · CGameObject::Update
	virtual void Update(f32_t fTimeDelta) override;
	virtual void Update_Late(f32_t fTimeDelta) override;
	virtual HRESULT Render() override;

public:
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::End_EntranceCinematic
	void Set_FollowTarget(const shared_ptr<CTransform>& pFollowTarget);

	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraPanel
	void Set_FollowEnabled(bool_t isEnabled);
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Bind_CameraToLocalCharacter
	void Set_SpectateFrozen(bool_t frozen);

	// 대표 호출 위치 · VehicleDebugPanel.cpp의 CVehicleDebugPanel::Render
	// 현재 m_bFollowEnabled 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_FollowEnabled() const
	{
		return m_bFollowEnabled;
	}
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_EntranceCinematic
	// 현재 m_bFollowRequested 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_FollowRequested() const
	{
		return m_bFollowRequested;
	}
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ShipCamera
	// m_pFollowTarget.lock에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	shared_ptr<CTransform> Get_FollowTarget() const
	{
		return m_pFollowTarget.lock();
	}
	// 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraPanel
	// 현재 m_bMouseLookEnabled 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_MouseLookEnabled() const
	{
		return m_bMouseLookEnabled;
	}
	// 대표 호출 위치 · ClassSelectionPresentation_Inspection.cpp의 CClassSelectionPresentation::Inspect_World
	// isEnabled 값을 m_bMouseLookEnabled에 보관한다.
	void Set_MouseLookEnabled(bool_t isEnabled);
	// 호출 위치 · VehicleDebugPanel.cpp의 CameraDebugControls::Render (반환값을 speed에 저장)
	// 이 객체에 저장된 m_fFreeMoveSpeed 값을 반환한다.
	f32_t Get_FreeMoveSpeed() const
	{
		return m_fFreeMoveSpeed;
	}
	// 대표 호출 위치 · Level_ValtanArena.cpp의 CLevel_ValtanArena::Set_DebugCameraSpeed
	bool_t Set_FreeMoveSpeed(f32_t metersPerSecond);
	// 대표 호출 위치 · MapTool_CameraShots.cpp의 CMapTool::Render_CameraPanel
	void Set_PositionOffset(const float3_t& vPositionOffset);
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ShipCamera (vPositionOffset에 base.positionOffset 전달)
	bool_t Set_FollowPose(
		const float3_t& vPositionOffset,
		const float3_t& vLookOffset,
		f32_t rollDegrees,
		f32_t fovYDegrees,
		f32_t followResponse);
	// Retunes the follow offsets and FOV without restarting the follow blend, for a
	// lens that eases between presets every frame (the ship zoom steps).
	// 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ShipCamera
	bool_t Set_FollowLens(const float3_t& vPositionOffset, const float3_t& vLookOffset, f32_t fovYDegrees);
	// 대표 호출 위치 · MapTool.cpp의 CMapTool::Debug_SequenceViewer
	void Frame_Area(const float3_t& center, f32_t radius);
	// 호출 위치 · VehicleDebugPanel.cpp의 CVehicleDebugPanel::Render
	void Get_DragonCameraSettings(
		f32_t& distance, f32_t& pitch, f32_t& height, bool_t& enabled, bool_t& followHeading) const;
	// 호출 위치 · VehicleDebugPanel.cpp의 CVehicleDebugPanel::Render
	bool_t Set_DragonCameraSettings(f32_t distance, f32_t pitch, f32_t height, bool_t enabled, bool_t followHeading);
	// 소유 객체의 m_vPositionOffset에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CMapTool::Render_CameraPanel(MapTool_CameraShots.cpp)
	const float3_t& Get_PositionOffset() const
	{
		return m_vPositionOffset;
	}

private:
	// 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_Priority
	void Update_Shortcuts();
	// 대표 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_Late
	void Update_FollowCamera(f32_t fTimeDelta);
	// 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_Late
	void Update_VehicleOrbitInput();
	// 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_FollowCamera
	void Update_VehicleOrbitOffsets(
		f32_t fTimeDelta, const shared_ptr<CTransform>& target, float3_t& positionOffset, float3_t& lookOffset);
	// 대표 호출 위치 · Camera_Free.cpp의 CCamera_Free::Initialize
	void Apply_FollowRoll();
	// 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_Priority
	void Update_FreeCamera(f32_t fTimeDelta);
	// 대표 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_Late
	void Remove_AppliedCameraShake();
	// 호출 위치 · Camera_Free.cpp의 CCamera_Free::Update_Late
	void Apply_CameraShake(f32_t fTimeDelta);

private:
	f32_t m_fMouseSensor = 0.1f;
	f32_t m_fInitialMoveSpeed = DEFAULT_ARENA_MOVE_SPEED;
	f32_t m_fFreeMoveSpeed = DEFAULT_ARENA_MOVE_SPEED;
	bool_t m_bFollowEnabled = false;
	bool_t m_bFollowRequested = false;
	bool_t m_bFollowInitialized = false;
	bool_t m_bMouseLookEnabled = true;
	// 추적 대상의 수명은 Layer_Player가 소유하므로 카메라는 약한 참조만 유지한다.
	weak_ptr<CTransform> m_pFollowTarget;
	float3_t m_vPositionOffset = {0.4f, 7.5f, 4.5f};
	float3_t m_vLookOffset = {0.f, 1.2f, 0.f};
	float3_t m_vCurrentLookAt = {};
	float3_t m_vPreviousFollowTarget = {};
	f32_t m_fFollowResponse = 18.f;
	f32_t m_fFollowRollDegrees = 0.f;
	bool_t m_allowCapturedKeyboardInput = false;
	float3_t m_vAppliedShakeOffset = {};
	f32_t m_fBaseFovy = 60.f;
	// Session-only orbit; authored follow profiles remain unchanged on dismount.
	bool_t m_isVehicleOrbitActive = false;
	bool_t m_isVehicleOrbitDragging = false;
	bool_t m_wasVehicleOrbitLeftDown = false;
	f32_t m_fVehicleOrbitYaw = 0.f;
	f32_t m_fVehicleOrbitPitch = 0.f;
	f32_t m_fVehicleOrbitRadius = 0.f;
	f32_t m_fVehiclePreviousHeading = 0.f;
	f32_t m_fDragonCameraDistance = 16.f;
	f32_t m_fDragonCameraPitchDegrees = 24.f;
	f32_t m_fDragonCameraLookHeight = 2.4f;
	bool_t m_bDragonOrbitEnabled = true;
	bool_t m_bDragonFollowHeading = true;

public:
	// 호출 위치 · Camera_Free.cpp의 CCamera_Free::Create
	virtual HRESULT Initialize_Prototype() override;
	// 호출 위치 · Camera_Free.cpp의 CCamera_Free::Clone
	virtual HRESULT Initialize(void* pArg) override;
	// 호출 위치 · Loader.cpp의 CLoader::Ready_Camera_Prototype
	static unique_ptr<CCamera_Free> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	virtual shared_ptr<CPrototype> Clone(void* pArg) override;
};

NS_END
