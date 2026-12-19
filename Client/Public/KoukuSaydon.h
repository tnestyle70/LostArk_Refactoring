#pragma once

// 쿠크·세이튼·분신의 서버 포즈와 무기 소켓을 갱신하고, 한 몸체 Part를 소유하는 보스다.

#include "ActorObject.h"
#include "Client_StdDefines.h"
#include "PlayerHandGripTransform.h"
#include "KoukuSaydonCompositionDocument.h"
#include "SkeletalAfterimage.h"

NS_BEGIN(Client)

class CBody_KoukuSaydon;

// 쿠크·세이튼·분신은 catalog 모델이 달라도 같은 보스 표현 계약을 사용한다.
// 각 스폰의 source window와 소켓은 부모가, 그 포즈의 렌더 제출과 잔상 이력은 몸체 Part가 맡는다.
class CKoukuSaydon final : public CActorObject, public IPlayerHandGripSocketSource
{
public:
	// 재정의하는 가상 함수 · CGameObject::Update
	void Update(f32_t delta) override;
	void Update_Late(f32_t delta) override;

	// m_pBody->Render에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	HRESULT Render() override;
	// m_pBody->Render_Group에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	HRESULT Render_Group(RENDERGROUP group) override;

	//빙고 연출을 의미하는 건가?
	// Layer.cpp의 CLayer::Add_GameObject가 이 값을 읽어 최종 카메라 기준 제출 목록에 객체를 추가할지 정한다.
	bool_t Uses_FinalCameraSubmission() const override
	{
		return false;
	}

	// 대표 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Update
	void Synchronize_WeaponPose() override;
	// 대표 호출 위치 · Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Render (target에 ANIMATION_BONE_TARGET::WEAPON 전달)
	// staged의 값을 출력 참조 outView로 옮긴다.
	bool_t Try_GetAnimationModelTarget(
		ANIMATION_BONE_TARGET target, ANIMATION_MODEL_TARGET_VIEW& outView) const override;

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot
	bool_t Set_PlayerHandGripLocalOffset(const PLAYER_HAND_GRIP_LOCAL_OFFSET& offset);

	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot
	// m_PlayerHandGripLocalOffset이 보유한 객체 참조를 해제한다.
	void Clear_PlayerHandGripLocalOffset();

	// 재정의하는 가상 함수 · IPlayerHandGripSocketSource::Try_Get_PlayerHandGripSocketView
	bool_t Try_Get_PlayerHandGripSocketView(
		LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot, PLAYER_HAND_GRIP_SOCKET_VIEW& outView) const override;
	// 재정의하는 가상 함수 · IPlayerHandGripSocketSource::Try_Get_PlayerHandGripLocalOffset
	bool_t Try_Get_PlayerHandGripLocalOffset(
		LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot, PLAYER_HAND_GRIP_LOCAL_OFFSET& outOffset) const override;
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (sourceStartMs에 action.iSourceStartMs 전달)
	bool_t Set_NetworkAnimationWindow(
		f32_t ageSeconds,
		f32_t holdSeconds,
		f32_t startOffsetSeconds = 0.f,
		uint32_t sourceStartMs = 0u,
		uint32_t sourceEndMs = 0u);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (windows에 action.AnimationBlendWindows 전달)
	bool_t Set_NetworkAnimationBlendWindows(
		const vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW>& windows,
		string_view semanticOccurrenceId,
		f32_t patternAgeSeconds);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (sourceMs에 action.fBlendFromSourceMs 전달)
	bool_t Apply_NetworkAnimationTransition(
		const char_t* sourceClip, f32_t sourceMs, f32_t durationMs, f32_t ageSeconds, f32_t playRate);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Sample_BundlePreview
	void Set_ChargeAfterimageEnabled(
		bool enabled,
		bool backstep = false,
		float previewClockSeconds = -1.f,
		const CSkeletalAfterimage::SETTINGS* sourceSettings = nullptr);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Reset
	void Set_CounterAfterimageEnabled(bool enabled, float previewClockSeconds = -1.f);
	// 대표 호출 위치 · KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Update_ChildBossSessions
	// m_pBody->Is_CounterAfterimageEnabled에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool Is_CounterAfterimageEnabled() const;
	// 대표 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Update_Late
	void Reset_AfterimageHistory();
#ifdef _DEBUG
	void Set_DebugWeaponScale(f32_t scale);
	void Set_DebugWeaponRotation(const float3_t& catalogDegrees, const float3_t& targetDegrees);

	// 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Synchronize_PreviewWeapon (반환값을 scale에 저장)
	// 이 객체에 저장된 m_fDebugWeaponScale 값을 반환한다.
	f32_t Get_DebugWeaponScale() const
	{
		return m_fDebugWeaponScale;
	}

	// 소유 객체의 m_DebugWeaponRotation에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CCharacterPreviewPanel::Synchronize_PreviewWeapon(CharacterPreviewPanel.cpp)
	const float4x4_t& Get_DebugWeaponRotation() const
	{
		return m_DebugWeaponRotation;
	}
#endif
private:
	// Update에서 부모의 자세를 먼저 맞춘 뒤 부착 모델이 같은 포즈를 읽는다.
	void Update_BodyAnimation(f32_t delta);

	// 부모의 Ready_Components 이후 무기 원형을 준비하고 몸체와 참조를 공유한다.
	HRESULT Ready_PartObjects(const ACTOR_DESC& desc);
	HRESULT Ready_Weapon(const ACTOR_DESC& descriptor);
	HRESULT Ready_Body(const ACTOR_DESC& descriptor);

	// Update_BodyAnimation이 서버의 현재 재생 구간을 선택했을 때만 호출한다.
	void Sample_NetworkAnimationWindow();
	// 재정의하는 가상 함수 · CActorObject::Reset_AnimationPlayback
	void Reset_AnimationPlayback(bool_t networkAction) override;
	// 재정의하는 가상 함수 · CActorObject::On_AnimationStarted
	void On_AnimationStarted(const char_t* clip, bool_t networkAction) override;
	// 재정의하는 가상 함수 · CActorObject::Visit_PresentationModels
	void Visit_PresentationModels(const MODEL_VISITOR& visit) const override;
	// 호출 위치 · KoukuSaydon_Animation.cpp의 CKoukuSaydon::On_AnimationStarted
	void Arm_HitReactionSound(const char_t* clip);
	// 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Update
	void Update_HitReactionSound();
	// 대표 호출 위치 · KoukuSaydon_Animation.cpp의 CKoukuSaydon::Apply_NetworkAnimationTransition (outTicks에 pose.targetTicks 전달)
	bool_t Try_SampleNetworkAnimationTicks(
		f32_t animationAgeSeconds, uint32_t clip, f32_t playRate, f32_t& outTicks) const;
	uint32_t m_iPendingHitReactionSoundClip = UINT32_MAX;
	uint64_t m_iKoukuHitReactionSound = 0u;
	// Layer는 부모를, 부모는 몸체 Part를 소유한다. 두 객체는 같은 모델의 현재 포즈를 사용한다.
	shared_ptr<CBody_KoukuSaydon> m_pBody;
	// 소켓 무기는 부모의 source clip 시계를 따라가므로 모델 포즈도 이곳에서 동기화한다.
	shared_ptr<Engine::CModel> m_pWeaponModelCom = {nullptr};
	vector<float4x4_t> m_WeaponRestPose;
	string m_strWeaponSocketBone;
	optional<PLAYER_HAND_GRIP_LOCAL_OFFSET> m_PlayerHandGripLocalOffset;
	// 블렌딩이 서버의 동작보다 먼저 시작될 수 있어 동작 클립을 현재 포즈와 구분해 보관한다.
	uint32_t m_iNetworkSemanticClip = UINT32_MAX;
	uint32_t m_iNetworkSemanticAbsoluteStartMs = UINT32_MAX;
	vector<KOUKU_SAYDON_ANIMATION_BLEND_WINDOW> m_NetworkAnimationBlendWindows;
	double m_fNetworkPatternAgeSeconds = 0.0;
	bool_t m_bNetworkAnimationWindow = false;
	bool_t m_bNetworkAnimationTransition = false;
	f32_t m_fNetworkAnimationAgeSeconds = 0.f, m_fNetworkAnimationHoldSeconds = 0.f;
	f32_t m_fNetworkAnimationStartOffsetSeconds = 0.f;
	uint32_t m_iNetworkAnimationSourceStartMs = 0u, m_iNetworkAnimationSourceEndMs = 0u;
	uint32_t m_iTransitionSourceIndex = UINT32_MAX;
	f32_t m_fTransitionSourceTicks = 0.f, m_fTransitionDurationSeconds = 0.f;
	f32_t m_fTransitionAgeSeconds = 0.f, m_fTransitionPlayRate = 1.f;

#ifdef _DEBUG
	f32_t m_fDebugWeaponScale = 1.f;
	float4x4_t m_DebugWeaponRotation = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
#endif

private:
	// 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Create
	CKoukuSaydon(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);

public:
	~CKoukuSaydon() override;
	// 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Clone
	HRESULT Initialize(void* argument) override;
	// 호출 위치 · Loading_BossKoukuSaydon.cpp의 CLoading_BossKoukuSaydon::Ensure_Prototypes
	static unique_ptr<CKoukuSaydon> Create(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	shared_ptr<CPrototype> Clone(void* argument) override;
};

NS_END
