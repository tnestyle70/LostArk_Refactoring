#include "KoukuSaydon.h"
#include "KoukuSaydonCompositionDocument.h"
#include "Body_KoukuSaydon.h"
#include "Profiler.h"
#include "KoukuSaydonAnimationBlend.h"
#include "Loading_BossKoukuSaydon.h"
#include "KoukuSaydonPresentationPartsService.h"
#include "AnimationTargetService.h"
#include "CombatHUDViewModel.h"
#include "RuntimeAssetRoot.h"
#include "SoundCueCatalog.h"
#include "GameInstance.h"
#include "Model.h"
#include "Transform.h"
#include <random>

NS_BEGIN(Client)

static constexpr const char_t* PLAYER_LEFT_HAND_BONE = "bip001-l-hand";

void CKoukuSaydon::Update(f32_t delta)
{
	// 서버가 정한 자세를 샘플링한 뒤 같은 포즈에 무기와 이펙트를 맞춘다.
	// Engine::CProfilerWorkScope workScope(
	// CGameInstance::Get().Get_Profiler(), Engine::EProfilerWork::NpcUpdate);

	Update_ActorTransform(delta);

	Update_BodyAnimation(delta);
	Synchronize_WeaponPose();

	Update_CombatCollider();
	Update_HitReactionSound();
	Update_ActorEffects(delta);
}

// 판단 1. 숨긴 프레임의 잔상을 버린다. 보이는 동안에는 몸체 한 곳에서 렌더 그룹을 선택한다.
void CKoukuSaydon::Update_Late(f32_t delta)
{
	// Engine::CProfilerWorkScope workScope(
	// CGameInstance::Get().Get_Profiler(), Engine::EProfilerWork::NpcLateUpdate);
	if (!Is_PresentationVisible())
	{
		m_HitFlash.isCombatHovered = false;
		Reset_AfterimageHistory();
		return;
	}

	m_pBody->Update_Late(delta);
	Submit_CombatColliderDebug();
}

// Layer에는 부모가 들어가고 Renderer에는 몸체 Part만 들어간다.
// 직접 Render를 호출하는 경우에도 Part와 같은 그리기 경로를 사용한다.
HRESULT CKoukuSaydon::Render()
{
	return m_pBody->Render();
}

// Renderer.cpp의 CRenderer가 객체가 제출된 렌더 그룹을 인자로 가상 호출한다. 같은 객체도 그룹에 따라 다른 패스로 그릴 수 있다.
HRESULT CKoukuSaydon::Render_Group(RENDERGROUP group)
{
	return m_pBody->Render_Group(group);
}

// 패턴과 애니메이션은 같은 경과 시간으로 이동한다. 무기·충돌체·효과는 이 호출이 끝난 자세를 읽는다.
void CKoukuSaydon::Update_BodyAnimation(f32_t delta)
{
	const f32_t frameDelta = (max)(0.f, delta);

	m_fNetworkAnimationAgeSeconds += frameDelta;
	m_fNetworkPatternAgeSeconds += frameDelta;

	// 판단 1. 서버 패턴이 지정한 구간과 기본 idle 중 하나만 진행시킨 뒤, 같은 포즈로 무기와 본 부착 효과를 갱신한다.
	if (m_bNetworkAnimationWindow)
	{
		Sample_NetworkAnimationWindow();
	}
	else
	{
		Update_DefaultAnimation(frameDelta);
	}
}

// 현재 보스 자세에 맞추어 부위 서비스가 세이돈 망치의 자세를 동기화하도록 한다.
void CKoukuSaydon::Synchronize_WeaponPose()
{
	CKoukuSaydonPresentationPartsService::Synchronize_SaydonHammerPose(
		m_pModelCom,
		m_pWeaponModelCom,
		m_WeaponRestPose);
}

// 직접 호출 · CBody_KoukuSaydon::Render(Body_KoukuSaydon.cpp)
// 몸체·부착 대상별 모델과 본의 루트 행렬을 담는다. 즉시 자세를 확보한 뒤 유효한 모델·변환이 있을 때만 결과를 제공한다.
bool_t CKoukuSaydon::Try_GetAnimationModelTarget(
	const ANIMATION_BONE_TARGET target, ANIMATION_MODEL_TARGET_VIEW& outView) const
{
	Require_ImmediateAnimationPose();

	// 판단 1. m_pModelCom의 멤버 Has_Bone에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!m_pModelCom || !m_pTransformCom)
	{
		return false;
	}

	ANIMATION_MODEL_TARGET_VIEW staged;
	staged.TargetRoot = *m_pTransformCom->Get_WorldMatrixPtr();

	if (target == ANIMATION_BONE_TARGET::BODY)
	{
		staged.Model = m_pModelCom;
		staged.BoneRoot = staged.TargetRoot;
	}
	else if (target == ANIMATION_BONE_TARGET::WEAPON)
	{
		if (!m_pWeaponModelCom || !m_pModelCom->Has_Bone(m_strWeaponSocketBone.c_str()))
		{
			return false;
		}

		matrix_t weaponLocal = XMMatrixIdentity();
#ifdef _DEBUG
		weaponLocal = XMLoadFloat4x4(&m_DebugWeaponRotation) *
					  XMMatrixScaling(m_fDebugWeaponScale, m_fDebugWeaponScale, m_fDebugWeaponScale);
#endif
		staged.Model = m_pWeaponModelCom;
		XMStoreFloat4x4(
			&staged.BoneRoot,
			weaponLocal * m_pModelCom->Get_BoneMatrix(m_strWeaponSocketBone.c_str()) *
				XMLoadFloat4x4(&staged.TargetRoot));
	}
	else
	{
		return false;
	}

	outView = move(staged);

	return true;
}

// 왼손 본이 있고 오프셋이 유효한 경우에만 플레이어 손잡이의 본 기준 보정을 저장한다.
bool_t CKoukuSaydon::Set_PlayerHandGripLocalOffset(const PLAYER_HAND_GRIP_LOCAL_OFFSET& offset)
{
	if (!m_pModelCom || !m_pModelCom->Has_Bone(PLAYER_LEFT_HAND_BONE) ||
		!CPlayerHandGripTransform::Is_ValidGripLocalOffset(offset))
	{
		return false;
	}

	m_PlayerHandGripLocalOffset = offset;

	return true;
}

void CKoukuSaydon::Clear_PlayerHandGripLocalOffset()
{
	m_PlayerHandGripLocalOffset.reset();
}

// 가상 호출 경로 · IPlayerHandGripSocketSource::Try_Get_PlayerHandGripSocketView(PlayerHandGripTransform.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
bool_t CKoukuSaydon::Try_Get_PlayerHandGripSocketView(
	const LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot, PLAYER_HAND_GRIP_SOCKET_VIEW& outView) const
{
	// 판단 1. 지원하는 보스 손 부착 슬롯의 소켓 정보를 임시로 준비한 뒤 성공했을 때만 outView를 교체한다.
	if (slot != LostArk::Shared::PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND || !m_PlayerHandGripLocalOffset ||
		!m_pModelCom || !m_pTransformCom || !m_pModelCom->Has_Bone(PLAYER_LEFT_HAND_BONE))
	{
		return false;
	}

	Require_ImmediateAnimationPose();
	PLAYER_HAND_GRIP_SOCKET_VIEW staged{};
	const auto* root = m_pTransformCom->Get_WorldMatrixPtr();

	XMStoreFloat4x4(&staged.SocketWorld, m_pModelCom->Get_BoneMatrix(PLAYER_LEFT_HAND_BONE) * XMLoadFloat4x4(root));
	staged.OwnerYawBasis = *root;

	// The same composition validates matrices and metre offsets for every owner.
	float3_t position{};

	if (!CPlayerHandGripTransform::Compose_WorldPosition(staged, *m_PlayerHandGripLocalOffset, position))
	{
		return false;
	}

	outView = staged;

	return true;
}

// 보스 왼손 부착 슬롯에 대응하는 로컬 오프셋이 있어야 출력에 전달한다. 조건이 맞지 않으면 false다.
// 가상 호출 경로 · IPlayerHandGripSocketSource::Try_Get_PlayerHandGripLocalOffset(PlayerHandGripTransform.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
bool_t CKoukuSaydon::Try_Get_PlayerHandGripLocalOffset(
	const LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot, PLAYER_HAND_GRIP_LOCAL_OFFSET& outOffset) const
{
	if (slot != LostArk::Shared::PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND || !m_PlayerHandGripLocalOffset ||
		!CPlayerHandGripTransform::Is_ValidGripLocalOffset(*m_PlayerHandGripLocalOffset))
	{
		return false;
	}

	outOffset = *m_PlayerHandGripLocalOffset;

	return true;
}

// 시퀀서와 복제 계층은 보스를 통해 연출을 제어하고 실제 이력은 몸체 Part에 보관한다.
void CKoukuSaydon::Set_ChargeAfterimageEnabled(
	bool enabled, bool backstep, float previewClockSeconds, const CSkeletalAfterimage::SETTINGS* sourceSettings)
{
	m_pBody->Set_ChargeAfterimageEnabled(enabled, backstep, previewClockSeconds, sourceSettings);
}

// 현재 몸체에 enabled와 previewClockSeconds를 전달해 카운터 잔상의 사용 여부와 샘플 시점을 맞춘다.
void CKoukuSaydon::Set_CounterAfterimageEnabled(bool enabled, float previewClockSeconds)
{
	m_pBody->Set_CounterAfterimageEnabled(enabled, previewClockSeconds);
}

bool CKoukuSaydon::Is_CounterAfterimageEnabled() const
{
	return m_pBody->Is_CounterAfterimageEnabled();
}

// 저장해 둔 잔상 포즈 이력을 비워 이전 클립이나 위치의 잔상이 다음 장면에 이어지지 않게 한다.
void CKoukuSaydon::Reset_AfterimageHistory()
{
	m_pBody->Reset_AfterimageHistory();
}

// 판단 1. 무기 없는 모델을 허용한다. 태그와 소켓 중 하나만 지정한 경우에는 파츠를 조립할 수 없다.
HRESULT CKoukuSaydon::Ready_PartObjects(const ACTOR_DESC& desc)
{
	if (FAILED(Ready_Weapon(desc)))
	{
		return E_FAIL;
	}

	return Ready_Body(desc);
}

HRESULT CKoukuSaydon::Ready_Weapon(const ACTOR_DESC& descriptor)
{
	if (descriptor.strWeaponModelTag.empty() && !descriptor.pWeaponSocketBone)
	{
		return S_OK;
	}

	if (descriptor.strWeaponModelTag.empty() || !descriptor.pWeaponSocketBone || !descriptor.pWeaponSocketBone[0] ||
		!m_pModelCom->Has_Bone(descriptor.pWeaponSocketBone))
	{
		return E_INVALIDARG;
	}

	// 판단 1. m_pWeaponModelCom의 멤버 Get_BoneRestLocalMatrix에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (FAILED(Add_Component(
			descriptor.iPrototypeLevelIndex,
			descriptor.strWeaponModelTag,
			TEXT("Com_WeaponModel"),
			m_pWeaponModelCom)) ||
		!m_pWeaponModelCom)
	{
		return E_FAIL;
	}

	m_strWeaponSocketBone = descriptor.pWeaponSocketBone;

	// 몸체 clip에 대응하는 망치 clip이 없으면 로드된 기준 포즈로 복귀한다.
	matrix_t local;

	for (uint32_t i = 0; m_pWeaponModelCom->Get_BoneRestLocalMatrix(i, local); ++i)
	{
		float4x4_t stored;

		XMStoreFloat4x4(&stored, local);
		m_WeaponRestPose.push_back(stored);
	}

	m_pWeaponModelCom->Set_AnimPaused(true);
	m_pWeaponModelCom->Refresh_BoneCombinedMatrices();

	return S_OK;
}

// 등록된 몸체 원형을 복제해 보스 부위로 연결하며 유효한 몸체를 얻어야 성공한다.
HRESULT CKoukuSaydon::Ready_Body(const ACTOR_DESC& descriptor)
{
	CBody_KoukuSaydon::BODY_DESC body{};
	body.pParentMatrix = m_pTransformCom->Get_WorldMatrixPtr();
	body.Owner = static_pointer_cast<CKoukuSaydon>(shared_from_this());
	body.Model = m_pModelCom;
	body.Weapon = m_pWeaponModelCom;
	body.Shader = m_pShaderCom;
	body.HitFlash = &m_HitFlash;
	body.NativeBinaryBasePass = m_bNativeBinaryBasePass;
	m_pBody = dynamic_pointer_cast<CBody_KoukuSaydon>(
		CGameInstance::Get().Clone_Prototype(descriptor.iPrototypeLevelIndex, CBody_KoukuSaydon::PrototypeTag, &body));

	return m_pBody ? S_OK : E_FAIL;
}

// 디버그 무기 배율은 유한한 양수이고 10000 이하일 때만 저장한다. 조건 밖의 입력은 기존 배율을 유지한다.
#ifdef _DEBUG
void CKoukuSaydon::Set_DebugWeaponScale(const f32_t fScale)
{
	if (isfinite(fScale) && fScale > 0.f && fScale <= 10000.f)
	{
		m_fDebugWeaponScale = fScale;
	}
}

// 카탈로그의 축별 회전각이 유한한지 확인한 뒤 기준 회전과 목표 회전에서 디버그 무기 회전 보정값을 계산한다.
void CKoukuSaydon::Set_DebugWeaponRotation(const float3_t& vCatalogDegrees, const float3_t& vTargetDegrees)
{
	if (!isfinite(vCatalogDegrees.x) || !isfinite(vCatalogDegrees.y) || !isfinite(vCatalogDegrees.z) ||
		!isfinite(vTargetDegrees.x) || !isfinite(vTargetDegrees.y) || !isfinite(vTargetDegrees.z))
	{
		return;
	}

	const matrix_t catalogRotation = XMMatrixRotationRollPitchYaw(
		XMConvertToRadians(vCatalogDegrees.x),
		XMConvertToRadians(vCatalogDegrees.y),
		XMConvertToRadians(vCatalogDegrees.z));
	const matrix_t targetRotation = XMMatrixRotationRollPitchYaw(
		XMConvertToRadians(vTargetDegrees.x),
		XMConvertToRadians(vTargetDegrees.y),
		XMConvertToRadians(vTargetDegrees.z));

	// 순수 회전의 전치는 역행렬이다. 카탈로그 회전 뒤에 이 차이를 곱하면 저장한 회전이 된다.
	XMStoreFloat4x4(&m_DebugWeaponRotation, XMMatrixTranspose(catalogRotation) * targetRotation);
}
#endif

// 단발 피격 클립이 시작된 경우에만 대응하는 효과음을 예약하고 이전 예약은 먼저 비운다.
void CKoukuSaydon::Arm_HitReactionSound(const char_t* clip)
{
	m_iPendingHitReactionSoundClip = UINT32_MAX;

	if (!clip || !m_pModelCom || m_isNetworkAnimationLoop)
	{
		return;
	}

	const string_view name(clip);

	// 판단 1. 피격 클립 이름이 맞더라도 관문 1·2의 쿠크 모델에서만 현재 애니메이션 번호를 예약한다.
	// 같은 이름을 다른 모델이 써도 이 피격음이 따라가지 않는다.
	if ((name == "rpcz00_dmg_idle_1" || name == "rpcz00_dmg_idle_2") &&
		(m_strModelTag == CLoading_BossKoukuSaydon::Get_ModelPrototypeTag("BOSS_KOUKUSAYDON_G1_KOUKU") ||
		 m_strModelTag == CLoading_BossKoukuSaydon::Get_ModelPrototypeTag("BOSS_KOUKUSAYDON_G2_KOUKU")))
	{
		m_iPendingHitReactionSoundClip = m_pModelCom->Get_CurrentAnimIndex();
	}
}

void CKoukuSaydon::Update_HitReactionSound()
{
	const auto& listener = CCombatHUDViewModel::Get().Get_Player();

	const bool muteBoss = listener.isValid && !listener.isPreview && listener.iMarioStage != 0u;

	if (muteBoss && m_iKoukuHitReactionSound)
	{
		CGameInstance::Get().Stop_SoundCue(m_iKoukuHitReactionSound);
		m_iKoukuHitReactionSound = 0u;
	}

	if (m_iPendingHitReactionSoundClip == UINT32_MAX)
	{
		return;
	}

	const uint32_t clip = m_iPendingHitReactionSoundClip;

	if (muteBoss || !m_pModelCom || !Is_PresentationVisible() || m_pModelCom->Get_CurrentAnimIndex() != clip ||
		(m_bNetworkAnimationWindow && m_iNetworkAnimationSourceStartMs > 1u))
	{
		m_iPendingHitReactionSoundClip = UINT32_MAX;
		return;
	}

	float position = 0.f, duration = 0.f;
	const float ticksPerSecond = m_pModelCom->Get_AnimationTickPerSecond(clip);

	// 판단 1. ticksPerSecond가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!isfinite(ticksPerSecond) || ticksPerSecond <= 0.f ||
		!m_pModelCom->Get_AnimationProgress(clip, position, duration) || !isfinite(position) || !isfinite(duration) ||
		duration <= 0.f)
	{
		m_iPendingHitReactionSoundClip = UINT32_MAX;
		return;
	}

	if (position / ticksPerSecond < .001f)
	{
		return;
	}

	// 누락 자산을 매 프레임 재시도하지 않도록 notify를 먼저 소비한다.
	m_iPendingHitReactionSoundClip = UINT32_MAX;

	const auto& variants = CSoundCueCatalog::Find_Variants("KoukuSaydon", "s_mob_g_kouku1.g_kouku1_damage1");

	if (variants.empty())
	{
		return;
	}

	static string previousAsset;
	vector<size_t> eligible;

	for (size_t i = 0u; i < variants.size(); ++i)
	{
		if (variants[i] != previousAsset)
		{
			eligible.push_back(i);
		}
	}

	if (eligible.empty())
	{
		for (size_t i = 0u; i < variants.size(); ++i)
		{
			eligible.push_back(i);
		}
	}

	static mt19937 random(random_device{}());
	uniform_int_distribution<size_t> choose(0u, eligible.size() - 1u);
	previousAsset = variants[eligible[choose(random)]];

	const auto path = CRuntimeAssetRoot::Resolve(previousAsset);

	if (m_iKoukuHitReactionSound)
	{
		CGameInstance::Get().Stop_SoundCue(m_iKoukuHitReactionSound);
	}

	m_iKoukuHitReactionSound = CGameInstance::Get().Play_SoundCue(path.wstring(), 1.f);
}
CKoukuSaydon::CKoukuSaydon(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
	: CActorObject(device, context)
{
}
CKoukuSaydon::~CKoukuSaydon()
{
	if (m_iKoukuHitReactionSound)
	{
		CGameInstance::Get().Stop_SoundCue(m_iKoukuHitReactionSound);
	}
}

// 부모가 Transform과 모델·셰이더를 준비한다. 몸체는 그 참조와 소켓에 연결한 무기를 공유한다.
HRESULT CKoukuSaydon::Initialize(void* argument)
{
	if (FAILED(CActorObject::Initialize(argument)))
	{
		return E_FAIL;
	}

	const auto& desc = *static_cast<const ACTOR_DESC*>(argument);

	return Ready_PartObjects(desc);
}

// 등록 단계는 unique_ptr, 성공한 Clone만 Layer의 shared 소유권으로 전달한다.
unique_ptr<CKoukuSaydon> CKoukuSaydon::Create(ComPtr<ID3D11Device> device, ComPtr<ID3D11DeviceContext> context)
{
	auto instance = unique_ptr<CKoukuSaydon>(new CKoukuSaydon(device, context));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize_Prototype()))
	{
		MSG_BOX("Failed to create CKoukuSaydon");
		return nullptr;
	}

	return instance;
}

// 가상 호출 경로 · CActorObject::Clone(ActorObject.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
shared_ptr<CPrototype> CKoukuSaydon::Clone(void* argument)
{
	auto instance = shared_ptr<CKoukuSaydon>(new CKoukuSaydon(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(instance->Initialize(argument)))
	{
		// 임시 clone의 component/부착물은 RAII로 정리되고 기존 prototype은 보존한다.
		MSG_BOX("Failed to clone CKoukuSaydon");
		return nullptr;
	}

	return instance;
}

NS_END
