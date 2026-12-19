#pragma once

#include "Client_Defines.h"
#include "PartObject.h"
#include "SkeletalAfterimage.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Engine)
class CShader;
class CModel;
NS_END

NS_BEGIN(Client)

class CCharacter;

class CPart_Vehicle final : public CPartObject
{
public:
	// 탈것 파트를 초기화할 레벨·모델·셰이더 원형 태그와 정지·이동 클립 이름을 한 번에 전달한다.
	typedef struct tagPartVehicleDesc : public CPartObject::PARTOBJECT_DESC
	{
		uint32_t iPrototypeLevelIndex = {};
		wstring_t strModelTag;
		wstring_t strShaderTag;
		string strIdleClip;
		string strRunClip;
		string strSeatBone;
		float3_t vSeatOffset = {0.f, 0.f, 0.f};
	} PART_VEHICLE_DESC;

private:
	// 호출 위치 · Part_Vehicle.cpp의 CPart_Vehicle::Create
	CPart_Vehicle(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

public:
	virtual ~CPart_Vehicle();

public:
	// 호출 위치 · Character.cpp의 CCharacter::Set_CinematicPresentationSuppressed
	// owner 값을 m_pCharacterPresentationOwner에 보관한다.
	void Set_CharacterPresentationOwner(const shared_ptr<CCharacter>& owner);
	// 대표 호출 위치 · Character.cpp의 CCharacter::Commit_Locomotion
	bool_t Set_Moving(bool_t isMoving);
	// 호출 위치 · Character.cpp의 CCharacter::Update_PresentationRootMatrix
	bool_t Try_Get_SeatWorldPosition(float3_t& outPosition) const;
	/* How far the seat bone has turned from the pose it had when the vehicle was
	attached. A clip that spins the vehicle body can then turn the rider with it
	without the model's own import basis reaching the character. */
	// 호출 위치 · Character.cpp의 CCharacter::Update_PresentationRootMatrix
	bool_t Try_Get_SeatRotationDelta(float4x4_t& outRotation) const;
	/* Poses the vehicle on its skill chain at the Server action age, clips back to
	back and the last one held. Locomotion switches are ignored until Resume. */
	// 대표 호출 위치 · Character.cpp의 CCharacter::Apply_NetworkAction (clips에 vehicleSkill->vehicleClips 전달)
	bool_t Seek_SkillChain(const vector<string>& clips, f32_t actionAgeSeconds);
	// 호출 위치 · Character.cpp의 CCharacter::Apply_NetworkAction
	void Resume_Locomotion();
	// 호출 위치 · Character.cpp의 CCharacter::Apply_NetworkAction (clips에 vehicleSkill->vehicleClips 전달)
	bool Set_FlightPlayback(
		const vector<string>& clips,
		LostArk::Shared::VEHICLE_FLIGHT_PHASE phase,
		f32_t phaseAge,
		f32_t phaseDuration,
		f32_t loopStart,
		f32_t loopEnd,
		f32_t landingStart);
	// 대표 호출 위치 · Part_Vehicle.cpp의 CPart_Vehicle::Resume_Locomotion
	void Clear_FlightPlayback();
	// 호출 위치 · Character.cpp의 CCharacter::Apply_NetworkAction
	f32_t Get_FlightClipSeconds() const;
	// 호출 위치 · Character.cpp의 CCharacter::Update_PresentationRootMatrix
	// 이 객체에 저장된 m_fFlightBobOffset 값을 반환한다.
	f32_t Get_FlightBobOffset() const
	{
		return m_fFlightBobOffset;
	}
	// 대표 호출 위치 · Character.cpp의 CCharacter::Apply_NetworkAction
	bool Pose_FlightRider(const shared_ptr<CModel>& model, uint32_t animation) const;
	/* Start and length of one chain clip on the same clock Seek_SkillChain uses. */
	// 대표 호출 위치 · Character.cpp의 CCharacter::Update_VehicleSkillCues (clips에 skill.vehicleClips 전달)
	bool_t Try_Get_SkillClipWindow(
		const vector<string>& clips, size_t clipIndex, f32_t& outStartSeconds, f32_t& outDurationSeconds) const;
	/* Where the looping idle/run clip currently sits. Fails while a skill chain
	owns the model, so locomotion cues stop at the action edge. */
	// 호출 위치 · Character.cpp의 CCharacter::Update_VehicleLocomotionSoundCues
	bool_t Try_Get_LocomotionClipTime(string& outClip, f32_t& outSeconds, f32_t& outDurationSeconds) const;
	// 대표 호출 위치 · Character.cpp의 CCharacter::Get_VehicleModel
	// m_pModelCom의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<CModel> Get_Model() const
	{
		return m_pModelCom;
	}
	// 호출 위치 · Character.cpp의 CCharacter::Collect_PresentationAfterimageModels
	// view.paletteModel에 m_pModelCom 값을 기록한다.
	bool Get_AfterimageView(CSkeletalAfterimage::MODEL_VIEW& view) const;
	// 소유 객체의 m_CombinedWorldMatrix에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CCharacter::Try_Get_VehicleWorldMatrix(Character.cpp)
	const float4x4_t& Get_CombinedWorldMatrix() const
	{
		return m_CombinedWorldMatrix;
	}

public:
	virtual void Update_Priority(f32_t fTimeDelta) override;
	// 재정의하는 가상 함수 · CGameObject::Update
	virtual void Update(f32_t fTimeDelta) override;
	// 호출 위치 · Character.cpp의 CCharacter::Update_Late
	virtual void Update_Late(f32_t fTimeDelta) override;
	// 호출 위치 · Part_Vehicle.cpp의 CPart_Vehicle::Render_Group
	virtual HRESULT Render() override;
	virtual HRESULT Render_Group(RENDERGROUP group) override;
	virtual HRESULT Render_Shadow() override;

private:
	// 대표 호출 위치 · Part_Vehicle.cpp의 CPart_Vehicle::Render
	bool_t Is_CharacterPresentationHidden() const;
	weak_ptr<CCharacter> m_pCharacterPresentationOwner;
	shared_ptr<CShader> m_pShaderCom = {nullptr};
	shared_ptr<CModel> m_pModelCom = {nullptr};
	string m_strIdleClip;
	string m_strRunClip;
	string m_strSeatBone;
	float3_t m_vSeatOffset = {0.f, 0.f, 0.f};
	bool_t m_isMoving = {false};
	bool_t m_isPlayingSkill = {false};
	bool_t m_hasTranslucentMeshes = {false};
	bool_t m_hasRestSeatRotation = {false};
	float4x4_t m_RestSeatRotationInverse = {};
	LostArk::Shared::VEHICLE_FLIGHT_PHASE m_FlightPhase = LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED;
	uint32_t m_iFlightAnimation = UINT32_MAX;
	f32_t m_fFlightAge = 0.f, m_fFlightDuration = 0.f, m_fFlightClipDuration = 0.f;
	f32_t m_fFlightLoopStart = 0.f, m_fFlightLoopEnd = 0.f, m_fFlightLandingStart = 0.f;
	f32_t m_fFlightSteerYaw = 0.f, m_fFlightSteerPitch = 0.f;
	f32_t m_fFlightPreviousHeading = 0.f, m_fFlightPreviousY = 0.f;
	bool m_bFlightSteeringInitialized = false;
	f32_t m_fFlightBobOffset = 0.f;
	f32_t m_fFlightAgeCorrection = 0.f;

private:
	HRESULT Ready_Components(const PART_VEHICLE_DESC* pDesc);
	// 탑승 위치를 정할 기준 자세와 렌더 큐 분류를 준비한다.
	HRESULT Ready_MountPose();
	HRESULT Bind_ShaderResources();
	HRESULT Bind_ShadowShaderResources();
	HRESULT Render_Translucent();
	// 색상과 그림자가 같은 자세를 쓰도록 재질을 고른 뒤 본 행렬과 패스를 연결한다.
	HRESULT Render_Mesh(uint32_t mesh, uint32_t pass);
	// 대표 호출 위치 · Part_Vehicle.cpp의 CPart_Vehicle::Update
	bool Pose_FlightMount();
	// 호출 위치 · Part_Vehicle.cpp의 CPart_Vehicle::Update
	// deltaSeconds는 이번 갱신에서 경과한 시간(초)이다.
	void Apply_FlightHeadIK(f32_t deltaSeconds);
	// 대표 호출 위치 · Part_Vehicle.cpp의 CPart_Vehicle::Pose_FlightRider
	void Resolve_FlightPoseTimes(f32_t& sourceSeconds, f32_t& targetSeconds, f32_t& blend) const;

public:
	// 호출 위치 · Part_Vehicle.cpp의 CPart_Vehicle::Create
	virtual HRESULT Initialize_Prototype() override;
	// 호출 위치 · Part_Vehicle.cpp의 CPart_Vehicle::Clone
	virtual HRESULT Initialize(void* pArg) override;
	// 호출 위치 · Loading_CharacterPrototype.cpp의 CLoader::Ready_Character_Shared_Prototypes
	static unique_ptr<CPart_Vehicle> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	virtual shared_ptr<CPrototype> Clone(void* pArg) override;
};

NS_END
