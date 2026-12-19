#pragma once

// 쿠크·세이튼의 보스가 확정한 자세를 본체·장비·잔상으로 그리는 Part다.
#include "Client_Defines.h"
#include "PartObject.h"
#include "SkeletalAfterimage.h"

NS_BEGIN(Client)

class CKoukuSaydon;
struct DEFERRED_EMISSIVE_OVERRIDE;

class CBody_KoukuSaydon final : public CPartObject
{
public:
	static constexpr const wchar_t* PrototypeTag = L"Prototype_GameObject_Body_KoukuSaydon";
	// KoukuSaydon.cpp의 CKoukuSaydon::Ready_Body에서 HitFlash·Model 필드에 값을 기록한다.
	// Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Initialize에서 HitFlash·Model 값을 읽는다.
	struct BODY_DESC : PARTOBJECT_DESC
	{
		// 모델·셰이더는 보스 Clone에서 준비한 인스턴스를 공유한다. 애니메이션 시계는 보스만 갱신한다.
		weak_ptr<CKoukuSaydon> Owner;
		shared_ptr<CModel> Model, Weapon;
		shared_ptr<CShader> Shader;
		const DEFERRED_EMISSIVE_OVERRIDE* HitFlash = nullptr;
		bool NativeBinaryBasePass = false;
	};

private:
	// 호출 위치 · Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Create
	CBody_KoukuSaydon(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);

public:
	// 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Update_Late
	void Update_Late(f32_t delta) override;
	// 대표 호출 위치 · Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Render_Group
	HRESULT Render() override;
	// 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Render_Group
	HRESULT Render_Group(RENDERGROUP group) override;
	HRESULT Render_DeferredOverlay() override;

	// 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Visit_PresentationModels
	void Visit_AttachmentModels(const function<void(const shared_ptr<CModel>&, const float4x4_t&)>& visit) const;
	// 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Set_ChargeAfterimageEnabled
	// sourceSettings의 sourceChannels 값을 입력으로 사용한다.
	void Set_ChargeAfterimageEnabled(
		bool enabled,
		bool backstep = false,
		float previewClockSeconds = -1.f,
		const CSkeletalAfterimage::SETTINGS* sourceSettings = nullptr);
	// 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Set_CounterAfterimageEnabled
	void Set_CounterAfterimageEnabled(bool enabled, float previewClockSeconds = -1.f);
	// 호출 위치 · KoukuSaydon.cpp의 CKoukuSaydon::Is_CounterAfterimageEnabled
	// 현재 m_CounterAfterimageEnabled 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool Is_CounterAfterimageEnabled() const
	{
		return m_CounterAfterimageEnabled;
	}
	// 대표 호출 위치 · Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Update_Late
	void Reset_AfterimageHistory();

private:
	HRESULT Bind_ShaderResources();
	HRESULT Render_SkinnedModel(const shared_ptr<CModel>& model);
	HRESULT Render_Hat();
	HRESULT Render_Weapon(const CKoukuSaydon& owner);

	// 한 프레임의 동일한 시각을 몸체·망치·모자의 서로 다른 자세 이력에 적용한다.
	void Update_Afterimages(CKoukuSaydon& owner, f32_t delta);
	void Sample_Afterimage(
		CSkeletalAfterimage& history,
		const shared_ptr<CModel>& model,
		const float4x4_t& world,
		bool useCounterPulse,
		bool initialPreviewPose,
		float sampleDelta);
	void Render_Afterimages(const CKoukuSaydon& owner);

	// 원형 복제 없이 부모가 준비한 컴포넌트를 공유한다.
	void Ready_Components(
		const BODY_DESC& desc, const shared_ptr<CKoukuSaydon>& owner, const shared_ptr<CTransform>& parentTransform);

	// Renderer의 큐는 Part만 보유할 수 있다. 부모 행렬·피격 입력은 owner를 lock한 동안만 읽는다.
	weak_ptr<CKoukuSaydon> m_Owner;
	shared_ptr<CModel> m_pModelCom, m_pWeaponModelCom, m_pSaydonHatModel;
	shared_ptr<CShader> m_pShaderCom;
	const DEFERRED_EMISSIVE_OVERRIDE* m_pHitFlash = nullptr;
	bool m_bNativeBinaryBasePass = false;

	bool m_ChargeAfterimageEnabled = false;
	bool m_BackstepAfterimageStyle = false;
	bool m_HasSourceAfterimageSettings = false;
	bool m_SourceAfterimageOwnsHistory = false;
	CSkeletalAfterimage::SETTINGS m_SourceAfterimageSettings;
	bool m_ChargeAfterimageExternalClock = false;
	float m_ChargeAfterimageClockSeconds = 0.f;
	float m_ChargeAfterimageLastSampleSeconds = -1.f;
	CSkeletalAfterimage m_BodyAfterimage, m_WeaponAfterimage, m_HatAfterimage;
	bool m_CounterAfterimageEnabled = false;
	bool m_CounterAfterimageExternalClock = false;
	float m_CounterAfterimageClockSeconds = 0.f;

public:
	// 호출 위치 · Body_KoukuSaydon.cpp의 CBody_KoukuSaydon::Clone
	HRESULT Initialize(void* argument) override;
	// 호출 위치 · Loading_BossKoukuSaydon.cpp의 CLoading_BossKoukuSaydon::Ensure_Prototypes
	static unique_ptr<CBody_KoukuSaydon> Create(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context);
	shared_ptr<CPrototype> Clone(void* argument) override;
};

NS_END
