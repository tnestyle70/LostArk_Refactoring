// 보스가 갱신한 단일 포즈를 사용해 쿠크·세이튼 본체와 장비를 Renderer의 각 단계에 제출한다.
#include "Body_KoukuSaydon.h"
#include "AnimationTargetService.h"
#include "DeferredMaterialRenderUtils.h"
#include "KoukuSaydon.h"
#include "KoukuSaydonPresentationPartsService.h"
#include "Model.h"
#include "Profiler.h"
#include "Shader.h"
#include "Transform.h"

NS_BEGIN(Client)

CBody_KoukuSaydon::CBody_KoukuSaydon(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
	: CPartObject(device, context)
{
}

// 부모가 한 번 호출한다. Renderer가 보유할 대상은 부모와 같은 Transform을 쓰는 이 파츠다.
void CBody_KoukuSaydon::Update_Late(f32_t delta)
{
	const auto owner = m_Owner.lock();

	// 판단 1. 부모가 사라지거나 숨겨졌으면 빌린 행렬을 사용하지 않고 표본을 버린다.
	if (!owner || !owner->Is_PresentationVisible())
	{
		Reset_AfterimageHistory();
		return;
	}

	auto& game = CGameInstance::Get();

	const auto part = static_pointer_cast<CGameObject>(shared_from_this());

	if (m_bNativeBinaryBasePass)
	{
		Update_Afterimages(*owner, delta);

		if (m_BodyAfterimage.Has_Samples() || m_WeaponAfterimage.Has_Samples() || m_HatAfterimage.Has_Samples())
		{
			game.Add_RenderObject(RENDERGROUP::BLEND, part);
		}
	}

	game.Add_RenderObject(RENDERGROUP::NONBLEND, part);

	if (m_bNativeBinaryBasePass && m_pHitFlash->isCombatHovered)
	{
		game.Add_RenderObject(RENDERGROUP::DEFERRED_OVERLAY, part);
	}
}

HRESULT CBody_KoukuSaydon::Render()
{
	// Engine::CProfilerWorkScope work(CGameInstance::Get().Get_Profiler(), Engine::EProfilerWork::NpcRender);

	const auto owner = m_Owner.lock();

	// 판단 1. 제출 뒤에도 부모가 사라질 수 있다. 이번 그리기가 끝날 때까지 소유자를 유지한다.
	if (!owner || !owner->Is_PresentationVisible())
	{
		return S_OK;
	}

	if (FAILED(Bind_ShaderResources()))
	{
		return E_FAIL;
	}

	if (FAILED(Render_SkinnedModel(m_pModelCom)))
	{
		return E_FAIL;
	}

	if (FAILED(Render_Hat()))
	{
		return E_FAIL;
	}

	return Render_Weapon(*owner);
}

// 판단 1. 투명 패스에서는 잔상만 그린다. 본체 재질은 일반 패스에서 한 번만 바인딩한다.
HRESULT CBody_KoukuSaydon::Render_Group(RENDERGROUP group)
{
	if (group != RENDERGROUP::BLEND)
	{
		return Render();
	}

	const auto owner = m_Owner.lock();

	if (!owner || !owner->Is_PresentationVisible())
	{
		return S_OK;
	}

	Render_Afterimages(*owner);

	return S_OK;
}

HRESULT CBody_KoukuSaydon::Render_DeferredOverlay()
{
	// 전체 배우에 MASK → OUTLINE → CLEAR를 적용하는 actor 공통 경로는 같은 부착 모델 목록을 읽는다.
	const auto owner = m_Owner.lock();

	if (!owner || !owner->Is_PresentationVisible())
	{
		return S_OK;
	}

	return owner->CActorObject::Render_DeferredOverlay();
}

void CBody_KoukuSaydon::Visit_AttachmentModels(
	const function<void(const shared_ptr<CModel>&, const float4x4_t&)>& visit) const
{
	// 판단 1. 소유 보스의 약한 참조를 잠가 현재 모델이 보이는 경우에만 부착 모델을 방문자에게 제공한다.
	const auto owner = m_Owner.lock();

	if (!owner || !owner->Is_PresentationVisible())
	{
		return;
	}

	float4x4_t hatWorld;

	if (m_pSaydonHatModel &&
		CKoukuSaydonPresentationPartsService::Try_GetSaydonHatWorld(m_pModelCom, *m_pParentMatrix, hatWorld))
	{
		visit(m_pSaydonHatModel, hatWorld);
	}

	ANIMATION_MODEL_TARGET_VIEW weapon;

	if (m_pWeaponModelCom && !CKoukuSaydonPresentationPartsService::Is_SaydonHammerSuppressed(m_pModelCom) &&
		owner->Try_GetAnimationModelTarget(ANIMATION_BONE_TARGET::WEAPON, weapon))
	{
		visit(weapon.Model, weapon.BoneRoot);
	}
}

void CBody_KoukuSaydon::Set_ChargeAfterimageEnabled(
	bool enabled, bool backstep, float previewClockSeconds, const CSkeletalAfterimage::SETTINGS* sourceSettings)
{
	const bool externalClock = std::isfinite(previewClockSeconds) && previewClockSeconds >= 0.f;

	// 판단 1. 시계 소유자가 바뀌거나 외부 미리보기 시각이 뒤로 이동하면 이전 돌진 자세를 이어 그릴 수 없다. 잔상
	// 이력을 초기화하고 새 시각부터 기록한다.
	if (externalClock != m_ChargeAfterimageExternalClock ||
		(externalClock && previewClockSeconds < m_ChargeAfterimageClockSeconds))
	{
		Reset_AfterimageHistory();
	}

	m_ChargeAfterimageEnabled = enabled;
	m_ChargeAfterimageExternalClock = externalClock;

	if (externalClock)
	{
		m_ChargeAfterimageClockSeconds = previewClockSeconds;
	}

	if (enabled)
	{
		m_BackstepAfterimageStyle = backstep;
		m_HasSourceAfterimageSettings = sourceSettings && sourceSettings->sourceChannels;

		if (m_HasSourceAfterimageSettings)
		{
			m_SourceAfterimageSettings = *sourceSettings;
		}
	}
}

void CBody_KoukuSaydon::Set_CounterAfterimageEnabled(bool enabled, float previewClockSeconds)
{
	const bool externalClock = std::isfinite(previewClockSeconds) && previewClockSeconds >= 0.f;

	if (enabled != m_CounterAfterimageEnabled || externalClock != m_CounterAfterimageExternalClock)
	{
		// 카운터 전환 중에도 원본 TrailGhost에서 이미 생성한 샘플은 수명을 마친다.
		// 판단 1. 원본 TrailGhost가 기록한 몸체 표본은 카운터 표시 전환 뒤에도 수명을 마쳐야 한다. 그 이력의
		// 소유자가 따로 있으면 모자 잔상만 초기화한다.
		if (!m_SourceAfterimageOwnsHistory)
		{
			Reset_AfterimageHistory();
		}
		else
		{
			m_HatAfterimage.Reset();
		}

		m_CounterAfterimageClockSeconds = 0.f;
	}

	m_CounterAfterimageEnabled = enabled;
	m_CounterAfterimageExternalClock = externalClock;

	if (externalClock)
	{
		m_CounterAfterimageClockSeconds = previewClockSeconds;
	}
}

// 다음 표본은 새 시각에서 시작해야 하므로 모든 부위의 이력을 함께 비운다.
void CBody_KoukuSaydon::Reset_AfterimageHistory()
{
	m_ChargeAfterimageLastSampleSeconds = -1.f;
	m_SourceAfterimageOwnsHistory = false;
	m_BodyAfterimage.Reset();
	m_WeaponAfterimage.Reset();
	m_HatAfterimage.Reset();
}

// 모든 메시가 같은 카메라를 쓴다. 장비의 월드 행렬만 해당 장비를 그릴 때 바꾼다.
HRESULT CBody_KoukuSaydon::Bind_ShaderResources()
{
	auto& game = CGameInstance::Get();

	if (FAILED(m_pShaderCom->Bind_Matrix("g_WorldMatrix", m_pParentMatrix)))
	{
		return E_FAIL;
	}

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

HRESULT CBody_KoukuSaydon::Render_SkinnedModel(const shared_ptr<CModel>& model)
{
	// 판단 1. 몸체와 무기는 동일한 pass를 사용하지만 각자의 메시 재질과 현재 본 palette를 바인딩한다.
	for (uint32_t mesh = 0; mesh < model->Get_NumMeshes(); ++mesh)
	{
		if (FAILED(Bind_DeferredMaterialInputs(
				*model,
				m_pShaderCom,
				mesh,
				{},
				m_pHitFlash,
				nullptr,
				m_bNativeBinaryBasePass)))
		{
			return E_FAIL;
		}

		if (FAILED(model->Bind_BoneMatrices(m_pShaderCom, "g_BoneMatrices", mesh)))
		{
			return E_FAIL;
		}

		if (FAILED(m_pShaderCom->Begin(0u)))
		{
			return E_FAIL;
		}

		if (FAILED(model->Render(mesh)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

HRESULT CBody_KoukuSaydon::Render_Hat()
{
	// 모자까지 그린 뒤 한 번에 외곽선을 찍는다. 모자 단독 hover pass의 중복을 피한다.
	auto hatPresentation = *m_pHitFlash;
	hatPresentation.isCombatHovered = false;

	if (FAILED(
			CKoukuSaydonPresentationPartsService::Render_SaydonHat(
				m_pModelCom,
				m_pSaydonHatModel,
				m_pShaderCom,
				*m_pParentMatrix,
				0u,
				m_bNativeBinaryBasePass,
				false,
				&hatPresentation)))
	{
		return E_FAIL;
	}

	return S_OK;
}

HRESULT CBody_KoukuSaydon::Render_Weapon(const CKoukuSaydon& owner)
{
	// 판단 1. 장비가 없거나 현재 동작에서 감추면 부모 행렬을 그대로 둔다.
	if (!m_pWeaponModelCom || CKoukuSaydonPresentationPartsService::Is_SaydonHammerSuppressed(m_pModelCom))
	{
		return S_OK;
	}

	ANIMATION_MODEL_TARGET_VIEW weapon;

	if (!owner.Try_GetAnimationModelTarget(ANIMATION_BONE_TARGET::WEAPON, weapon) ||
		FAILED(m_pShaderCom->Bind_Matrix("g_WorldMatrix", &weapon.BoneRoot)))
	{
		return E_FAIL;
	}

	// 판단 2. 메시 그리기에 실패해도 부모 행렬을 복구한다. 두 작업이 모두 실패하면 그리기 오류를 먼저 돌려준다.
	const HRESULT result = Render_SkinnedModel(m_pWeaponModelCom);
	const HRESULT restored = m_pShaderCom->Bind_Matrix("g_WorldMatrix", m_pParentMatrix);

	return FAILED(result) ? result : restored;
}

void CBody_KoukuSaydon::Update_Afterimages(CKoukuSaydon& owner, f32_t delta)
{
	// 판단 1. 원본 TrailGhost의 마지막 샘플이 사라질 때까지 같은 설정을 유지한다.
	const bool useSourceTrail =
		m_HasSourceAfterimageSettings &&
		(m_ChargeAfterimageEnabled ||
		 (m_SourceAfterimageOwnsHistory && (m_BodyAfterimage.Has_Samples() || m_WeaponAfterimage.Has_Samples())));

	m_SourceAfterimageOwnsHistory = useSourceTrail;

	const bool useCounterPulse = m_CounterAfterimageEnabled && !useSourceTrail;
	CSkeletalAfterimage::SETTINGS settings;
	settings.color = {.8f, .8f, .8f, .38f};
	settings.endColor = {.8f, .8f, .8f, 0.f};

	if (useSourceTrail)
	{
		settings = m_SourceAfterimageSettings;
	}
	else if (useCounterPulse)
	{
		settings = {};
		settings.sampleIntervalSeconds = .24f;
		settings.sampleLifetimeSeconds = .16f;
		settings.maxSamples = 1u;
		settings.color = {.05f, .3f, 1.f, .70f};
		settings.endColor = {.05f, .3f, 1.f, 0.f};
		settings.sourceColorIntensity = 0.f;
	}
	else if (m_BackstepAfterimageStyle)
	{
		// 4219951/stage004의 백스텝은 5ms 간격, 500ms 수명으로 자세를 보관한다.
		settings.sampleIntervalSeconds = .005f;
		settings.sampleLifetimeSeconds = .5f;
		settings.maxSamples = 64u;
		settings.sourceColorIntensity = .5f;
		settings.capturePoseChanges = true;
		settings.color = {.5f, .5f, .5f, .19f};
		settings.endColor = {.5f, .5f, .5f, 0.f};
	}

	(void)m_BodyAfterimage.Configure(settings);
	(void)m_WeaponAfterimage.Configure(settings);

	const bool initialPreviewPose = m_ChargeAfterimageExternalClock && m_ChargeAfterimageLastSampleSeconds < 0.f;
	float sampleDelta = delta;

	if (m_ChargeAfterimageExternalClock)
	{
		// 멈춘 미리보기에서는 자세의 나이도 멈춘다. 시작 시 이미 주어진 자세를 한 번만 캡처한다.
		sampleDelta = initialPreviewPose
						  ? 0.f
						  : (std::max)(0.f, m_ChargeAfterimageClockSeconds - m_ChargeAfterimageLastSampleSeconds);
		m_ChargeAfterimageLastSampleSeconds = m_ChargeAfterimageClockSeconds;
	}

	Sample_Afterimage(
		m_BodyAfterimage,
		m_pModelCom,
		*m_pParentMatrix,
		useCounterPulse,
		initialPreviewPose,
		sampleDelta);
	ANIMATION_MODEL_TARGET_VIEW weapon;

	if (m_pWeaponModelCom && !CKoukuSaydonPresentationPartsService::Is_SaydonHammerSuppressed(m_pModelCom) &&
		owner.Try_GetAnimationModelTarget(ANIMATION_BONE_TARGET::WEAPON, weapon))
	{
		Sample_Afterimage(
			m_WeaponAfterimage,
			m_pWeaponModelCom,
			weapon.BoneRoot,
			useCounterPulse,
			initialPreviewPose,
			sampleDelta);
	}
	else
	{
		m_WeaponAfterimage.Reset();
	}

	float4x4_t hatWorld;

	if (useCounterPulse && m_pSaydonHatModel &&
		CKoukuSaydonPresentationPartsService::Try_GetSaydonHatWorld(m_pModelCom, *m_pParentMatrix, hatWorld))
	{
		(void)m_HatAfterimage.Configure(settings);
		Sample_Afterimage(
			m_HatAfterimage,
			m_pSaydonHatModel,
			hatWorld,
			useCounterPulse,
			initialPreviewPose,
			sampleDelta);
	}
	else
	{
		m_HatAfterimage.Reset();
	}

	if (m_CounterAfterimageEnabled && !m_CounterAfterimageExternalClock && std::isfinite(delta) && delta > 0.f)
	{
		m_CounterAfterimageClockSeconds += delta;
	}
}

// 판단 1. 카운터는 절대 시각, 정지된 미리보기 첫 자세는 0초, 나머지는 직전 표본부터의 경과 초를 쓴다.
void CBody_KoukuSaydon::Sample_Afterimage(
	CSkeletalAfterimage& history,
	const shared_ptr<CModel>& model,
	const float4x4_t& world,
	bool useCounterPulse,
	bool initialPreviewPose,
	float sampleDelta)
{
	if (useCounterPulse)
	{
		history.Sample_Pulse(m_CounterAfterimageClockSeconds, model, world);
		return;
	}

	if (initialPreviewPose && m_ChargeAfterimageEnabled && model && model->Is_Skinned())
	{
		CSkeletalAfterimage::MODEL_VIEW view;
		view.model = model;
		view.world = world;
		(void)history.Capture_Initial(view, 0.f);
		return;
	}

	history.Update(sampleDelta, m_ChargeAfterimageEnabled, model, world);
}

// m_BodyAfterimage.Render에 m_pModelCom, m_pShaderCom를 인자로 전달한다. m_BodyAfterimage에 Render를 호출해 이번 프레임의 그리기를 맡긴다. 입력에는 m_pModelCom, m_pShaderCom를 사용한다.
void CBody_KoukuSaydon::Render_Afterimages(const CKoukuSaydon& owner)
{
	m_BodyAfterimage.Render(m_pModelCom, m_pShaderCom, *m_pParentMatrix);
	ANIMATION_MODEL_TARGET_VIEW weapon;

	// 판단 1. 무기와 모자는 몸체와 다른 부착 행렬을 쓴다. 각 모델과 해당 부착 위치를 모두 확보한 경우에만 그 부위의
	// 잔상을 그린다.
	if (m_pWeaponModelCom && owner.Try_GetAnimationModelTarget(ANIMATION_BONE_TARGET::WEAPON, weapon))
	{
		m_WeaponAfterimage.Render(m_pWeaponModelCom, m_pShaderCom, weapon.BoneRoot);
	}

	float4x4_t hatWorld;

	if (m_pSaydonHatModel &&
		CKoukuSaydonPresentationPartsService::Try_GetSaydonHatWorld(m_pModelCom, *m_pParentMatrix, hatWorld))
	{
		m_HatAfterimage.Render(m_pSaydonHatModel, m_pShaderCom, hatWorld);
	}
}

void CBody_KoukuSaydon::Ready_Components(
	const BODY_DESC& desc, const shared_ptr<CKoukuSaydon>& owner, const shared_ptr<CTransform>& parentTransform)
{
	// 이 몸체의 local 변환은 항등이다. Renderer가 BLEND를 정렬할 때 조회하는 Com_Transform도
	// 부모와 공유해야 제출 뒤 Preview가 이동해도 정렬 위치와 실제 draw의 월드 행렬이 일치한다.
	m_pTransformCom = parentTransform;
	m_Components.at(g_strTransformComTag) = m_pTransformCom;
	m_Owner = owner;
	m_pModelCom = desc.Model;
	m_pWeaponModelCom = desc.Weapon;
	m_pShaderCom = desc.Shader;
	m_pHitFlash = desc.HitFlash;
	m_bNativeBinaryBasePass = desc.NativeBinaryBasePass;
}

HRESULT CBody_KoukuSaydon::Initialize(void* argument)
{
	const auto* desc = static_cast<const BODY_DESC*>(argument);

	// 판단 1. 같은 부모에서 얻은 행렬과 모델만 사용한다. 모자와 무기는 선택 사항이다.
	if (!desc || !desc->Model || !desc->Shader || !desc->HitFlash)
	{
		return E_INVALIDARG;
	}

	const auto owner = desc->Owner.lock();
	const auto parentTransform = owner ? owner->Get_Transform() : nullptr;

	if (!parentTransform || parentTransform->Get_WorldMatrixPtr() != desc->pParentMatrix)
	{
		return E_INVALIDARG;
	}

	if (FAILED(CPartObject::Initialize(argument)))
	{
		return E_FAIL;
	}

	Ready_Components(*desc, owner, parentTransform);

	// 판단 2. 모자를 불러오지 못한 경우에도 본체는 표시한다.
	if (FAILED(
			CKoukuSaydonPresentationPartsService::Prepare_SaydonHat(
				m_pDevice,
				m_pContext,
				m_pModelCom,
				m_pSaydonHatModel)))
	{
		OutputDebugStringA("[SaydonHat] Boss head prop unavailable; body preserved.\n");
	}

	return S_OK;
}

// 쿠크 몸체 원형을 지정한 장치와 컨텍스트로 만든다. 원형 초기화가 실패하면 nullptr를 반환한다.
unique_ptr<CBody_KoukuSaydon> CBody_KoukuSaydon::Create(
	ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	auto part = unique_ptr<CBody_KoukuSaydon>(new CBody_KoukuSaydon(device, context));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(part->Initialize_Prototype()))
	{
		return nullptr;
	}

	return part;
}

// 원형을 복사한 몸체 파트를 argument로 초기화한다. 실패하면 부분 초기화한 복제본을 반환하지 않고 nullptr를 돌려준다.
// 가상 호출 경로 · CBody_KoukuSaydon::Clone(Body_KoukuSaydon.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
shared_ptr<CPrototype> CBody_KoukuSaydon::Clone(void* argument)
{
	auto part = shared_ptr<CBody_KoukuSaydon>(new CBody_KoukuSaydon(*this));

	if (FAILED(part->Initialize(argument)))
	{
		return nullptr;
	}

	return part;
}

NS_END
