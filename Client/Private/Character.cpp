#include "Character_Internal.h"

NS_BEGIN(Client)

using namespace CharacterDetail;
using namespace LostArk::Shared;
using namespace LostArk::Shared::WorldCollision;

static ARENA_CAMERA_PROFILE g_MapPresentationSizeProfile;

// 입력 fTimeDelta를 Update_ProfiledPresentationFrame에 전달한다.
void CCharacter::Update(f32_t fTimeDelta)
{
	const auto* profiler = m_isLocallyControlled && m_pTransformCom ? CGameInstance::Get().Get_Profiler() : nullptr;

	// 판단 1. profiler && profiler->Is_Enabled()에 따라 실행 대상이 갈린다. 이 조건이면 Update_ProfiledPresentationFrame
	// 호출로 진행하고 반대쪽은 Update_PresentationFrame 호출을 수행한다.
	if (profiler && profiler->Is_Enabled())
	{
		Update_ProfiledPresentationFrame(fTimeDelta, *profiler);
	}
	else
	{
		Update_PresentationFrame(fTimeDelta);
	}
}

// Layer.cpp의 CLayer::Update_Late가 후처리 갱신에 등록된 객체에 가상 호출한다. fTimeDelta는 이번 프레임의 경과 시간(초)이다.
void CCharacter::Update_Late(f32_t fTimeDelta)
{
	// Level의 복제와 카메라가 바꾼 자세·가시성을 최종 제출 직전에 다시 읽는다.
	Apply_FinalCutscenePose();
	Set_PresentationVisibilityControls(
		m_isSourcePawnHidden,
		m_isSourceWeaponHidden,
		m_isSourceIdentityHidden,
		m_isSourceIdentityVisible);
	m_PresentationState = Build_PresentationState();
	using WORLD_PARTS = CHARACTER_APPEARANCE_STATE::WORLD_PARTS;

	switch (m_PresentationState.appearance.worldParts)
	{
	case WORLD_PARTS::HIDDEN:
		return;
	case WORLD_PARTS::SHIP_ONLY:
		m_pVehiclePart->Update_Late(fTimeDelta);
		return;
	case WORLD_PARTS::CHARACTER:
		__super::Update_Late(fTimeDelta);
		break;
	}

	Apply_FaceAndBoneChains(fTimeDelta);
#ifdef _DEBUG
	Submit_DebugPresentation(fTimeDelta);
#endif
}

// 이 구현은 추가 그리기 제출 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
// GameObject.cpp의 CGameObject::Render_Group이 이 객체의 Render를 가상 호출해 현재 그룹의 그리기를 수행한다.
HRESULT CCharacter::Render()
{
	return S_OK;
}

// pDevice, pContext를 기반 클래스 CContainerObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CCharacter::CCharacter(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CContainerObject{pDevice, pContext}
{
}

// Prototype를 기반 클래스 CContainerObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CCharacter::CCharacter(const CCharacter& Prototype) : CContainerObject{Prototype}
{
}

CCharacter::~CCharacter()
{
	for (const auto handle : m_CombatSoundHandles)
	{
		CGameInstance::Get().Stop_SoundCue(handle);
	}
}

// 이 구현은 추가 준비 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
HRESULT CCharacter::Initialize_Prototype()
{
	return S_OK;
}

HRESULT CCharacter::Initialize(void* pArg)
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Character.Initialize");
	if (nullptr == pArg)
	{
		return E_FAIL;
	}

	const auto pDesc = static_cast<CHARACTER_DESC*>(pArg);

	m_pSpec = pDesc->pSpec;
	m_eCharacterClass =
		LostArk::Shared::CHARACTER_CLASS_ID::END != pDesc->eCharacterClass
			? pDesc->eCharacterClass
			: (nullptr != m_pSpec ? m_pSpec->eCharacterClass : LostArk::Shared::CHARACTER_CLASS_ID::END);
	m_iPrototypeLevelIndex = pDesc->iPrototypeLevelIndex;
	m_fMoveSpeed = pDesc->fSpeedPerSec > 0.f ? pDesc->fSpeedPerSec : 5.f;
	m_strNickName = pDesc->strNickName;
	m_iVoiceType = pDesc->iVoiceType;
	m_isLocallyControlled = pDesc->isLocallyControlled;

	if (nullptr != pDesc->pNavigationPrototypeTag)
	{
		m_strNavigationPrototypeTag = pDesc->pNavigationPrototypeTag;
	}

	// 판단 1. m_pSpec의 멤버 eCharacterClass에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pSpec)
	{
		return E_FAIL;
	}

	/* 직업 정보가 없는 변신 외형은 자체 모델 크기를 유지한다. 착용자의
	   직업은 게임플레이를 결정하지만 변신 모델의 배율은 바꾸지 않는다. */
	if (LostArk::Shared::CHARACTER_CLASS_ID::END != m_pSpec->eCharacterClass)
	{
		const CHARACTER_ACTOR_ENTRY* pActor = CActorCatalog::Find_Character(m_pSpec->eCharacterClass);

		if (nullptr == pActor)
		{
			return E_FAIL;
		}

		m_fPresentationScale = pActor->presentationScale;
	}

	if (FAILED(__super::Initialize(pDesc)))
	{
		return E_FAIL;
	}

	m_pTransformCom->Set_State(
		STATE::POSITION,
		XMVectorSet(pDesc->vPosition.x, pDesc->vPosition.y, pDesc->vPosition.z, 1.f));

	Update_PresentationRootMatrix();

	if (FAILED(Ready_Components()))
	{
		return E_FAIL;
	}

	// 판단 2. Ready_PartObjects의 성공을 전제로 Ready_Presentation이 이어진다. 실패 경로에서는 E_FAIL를 반환해 후속 단계를 중단한다.
	if (FAILED(Ready_PartObjects()))
	{
		return E_FAIL;
	}

	Ready_Presentation();
	m_PresentationState = Build_PresentationState();

	return S_OK;
}

// 직접 호출 위치 · CCharacterPortraitRenderer::Render(CharacterPortraitRenderer.cpp).
HRESULT CCharacter::Render_PreviewParts(
	uint32_t iSkinnedPassIndex,
	uint32_t iSocketedPassIndex,
	const uint32_t iAvatarOverrideKinds,
	const uint32_t iAvatarHiddenKinds,
	const RENDERGROUP group,
	ID3D11BlendState* pCoverageBlend)
{
	// 판단 1. 미리보기용 머리·방어구 가시성을 적용해 파트를 그린 뒤 기존 장착 표시 상태를 복구한다.
	const bool_t wasHeadHidden = m_isAvatarHeadHidden;
	const bool_t wasArmorHidden = m_isAvatarArmorHidden;
	constexpr uint32_t HEAD_BIT = 1u << ETOUI(EQUIPMENT_SLOT_KIND::AVATAR_HEAD);
	constexpr uint32_t ARMOR_BIT = 1u << ETOUI(EQUIPMENT_SLOT_KIND::AVATAR_ARMOR);
	const bool_t previewHeadHidden =
		(0u != (iAvatarOverrideKinds & HEAD_BIT)) ? (0u != (iAvatarHiddenKinds & HEAD_BIT)) : wasHeadHidden;
	const bool_t previewArmorHidden =
		(0u != (iAvatarOverrideKinds & ARMOR_BIT)) ? (0u != (iAvatarHiddenKinds & ARMOR_BIT)) : wasArmorHidden;
	const bool_t previewDiffers =
		nullptr != m_pSpec && (previewHeadHidden != wasHeadHidden || previewArmorHidden != wasArmorHidden);

	if (previewDiffers)
	{
		m_isAvatarHeadHidden = previewHeadHidden;
		m_isAvatarArmorHidden = previewArmorHidden;
		Apply_DefaultEquipmentVisibility(m_iEquipmentPreviewOccupiedSlotsMask);
	}

	const HRESULT hResult = Render_PreviewPartsInternal(iSkinnedPassIndex, iSocketedPassIndex, group, pCoverageBlend);

	if (previewDiffers)
	{
		m_isAvatarHeadHidden = wasHeadHidden;
		m_isAvatarArmorHidden = wasArmorHidden;
		Apply_DefaultEquipmentVisibility(m_iEquipmentPreviewOccupiedSlotsMask);
	}

	return hResult;
}

// m_pBodyModel의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
shared_ptr<CModel> CCharacter::Get_BodyModel() const
{
	return m_pBodyModel;
}

// 직접 호출 · CAnimationTargetService::Resolve_PresentationAfterimageModels(AnimationTargetService.cpp)
bool CCharacter::Collect_PresentationAfterimageModels(
	const uint32_t sourcePartType, vector<CSkeletalAfterimage::MODEL_VIEW>& output)
{
	// EFGame의 EFTrailGhostPartType 값은 NONE=0(기본 메시), WP=1(무기), ALL=2(전체)다.
	// 판단 1. output 갱신에 필요한 sourcePartType의 조건을 먼저 확인한다. sourcePartType > 2u인 경우에는 false를 반환한다.
	if (sourcePartType > 2u)
	{
		return false;
	}

	if (Is_WorldPresentationHidden())
	{
		output.clear();
		return true;
	}

	vector<CSkeletalAfterimage::MODEL_VIEW> staged;

	if (m_pVehiclePart && sourcePartType != 1u)
	{
		CSkeletalAfterimage::MODEL_VIEW view;

		if (!m_pVehiclePart->Get_AfterimageView(view))
		{
			return false;
		}

		staged.push_back(move(view));
		output = move(staged);
		return true;
	}

	for (const auto& [id, part] : m_PartObjects)
	{
		CSkeletalAfterimage::MODEL_VIEW view;

		if (auto* body = dynamic_cast<CPart_Body*>(part.get()))
		{
			if (sourcePartType != 1u && body->Get_AfterimageView(view))
			{
				staged.push_back(move(view));
			}
		}
		else if (auto* equipment = dynamic_cast<CPart_Equipment*>(part.get()))
		{
			const bool weapon = equipment->Is_WeaponPart();

			if ((sourcePartType == 2u || (sourcePartType == 1u) == weapon) && equipment->Get_AfterimageView(view))
			{
				staged.push_back(move(view));
			}
		}

		if (staged.size() > 32u)
		{
			return false;
		}
	}

	output = move(staged);

	return true;
}

f32_t CCharacter::Get_PresentationScale() const
{
	const auto& profile = g_MapPresentationSizeProfile;
	f32_t modelMultiplier = 1.f;

	if (m_pSpec == CCharacterCatalog::Find_ClownSpec())
	{
		modelMultiplier = m_bMarioPresentation ? profile.marioSizeMultiplier : profile.clownSizeMultiplier;
	}
	else if (m_pSpec && LostArk::Shared::Is_Supported_Playable_Character_Class(m_pSpec->eCharacterClass))
	{
		modelMultiplier = profile.classSizeMultipliers[static_cast<size_t>(m_pSpec->eCharacterClass)];
	}

	return m_fPresentationScale * m_fPresentationSizeMultiplier * profile.characterSizeMultiplier * modelMultiplier;
}

// 호출 위치 · CLevel_Bern::Set_FollowCameraProfile(Level_Bern.cpp)
// CArenaCameraProfile::Validate(profile, status) 검사를 통과하지 못한 경우 false를 반환한다. profile.characterSizeMultiplier 값을 g_MapPresentationSizeProfile.characterSizeMultiplier에 대응시켜 기록한다.
bool_t CCharacter::Set_MapPresentationSizeProfile(const ARENA_CAMERA_PROFILE& profile)
{
	string status;

	if (!CArenaCameraProfile::Validate(profile, status))
	{
		return false;
	}

	g_MapPresentationSizeProfile.characterSizeMultiplier = profile.characterSizeMultiplier;
	g_MapPresentationSizeProfile.classSizeMultipliers = profile.classSizeMultipliers;
	g_MapPresentationSizeProfile.clownSizeMultiplier = profile.clownSizeMultiplier;
	g_MapPresentationSizeProfile.marioSizeMultiplier = profile.marioSizeMultiplier;
	g_MapPresentationSizeProfile.mazeHammerPositionCm = profile.mazeHammerPositionCm;
	g_MapPresentationSizeProfile.mazeHammerRotationDegrees = profile.mazeHammerRotationDegrees;
	g_MapPresentationSizeProfile.mazeHammerScale = profile.mazeHammerScale;

	return true;
}

// 반드시 0.25~4 범위의 유한한 배율만 허용한다. 값이 바뀌었을 때만 표현 루트 행렬을 다시 계산한다.
bool_t CCharacter::Set_PresentationSizeMultiplier(const f32_t multiplier)
{
	// 판단 1. multiplier가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!isfinite(multiplier) || multiplier < 0.25f || multiplier > 4.f)
	{
		return false;
	}

	if (m_fPresentationSizeMultiplier != multiplier)
	{
		m_fPresentationSizeMultiplier = multiplier;
		Update_PresentationRootMatrix();
	}

	return true;
}

bool_t CCharacter::Try_Get_PresentationRootMatrix(float4x4_t* pOut) const
{
	if (nullptr == pOut || nullptr == m_pTransformCom)
	{
		return false;
	}

	XMStoreFloat4x4(
		pOut,
		XMMatrixScaling(Get_PresentationScale(), Get_PresentationScale(), Get_PresentationScale()) *
			XMLoadFloat4x4(&m_VehicleSeatRotation) * XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr()) *
			XMMatrixTranslation(m_vVehicleSeatOffset.x, m_vVehicleSeatOffset.y, m_vVehicleSeatOffset.z));

	return true;
}

shared_ptr<CModel> CCharacter::Get_VehicleModel() const
{
	return nullptr == m_pVehiclePart ? nullptr : m_pVehiclePart->Get_Model();
}

// m_pVehiclePart가 null인 경우 false를 반환한다. m_pVehiclePart의 Get_CombinedWorldMatrix 결과를 outWorld에 기록한다.
bool_t CCharacter::Try_Get_VehicleWorldMatrix(float4x4_t& outWorld) const
{
	// 판단 1. m_pVehiclePart의 멤버 Get_CombinedWorldMatrix에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pVehiclePart)
	{
		return false;
	}

	outWorld = m_pVehiclePart->Get_CombinedWorldMatrix();

	return true;
}

// 로컬 조종 캐릭터가 탈것 파트로 VEHICLE_SKILL을 재생할 때 방향 밝기 값을 반환한다. 그 밖에는 기본 배율 1이다.
f32_t CCharacter::Get_VehicleDirectionalBrightness() const
{
	return m_isLocallyControlled && m_pVehiclePart &&
				   m_eNetworkAction == LostArk::Shared::PLAYER_ACTION_STATE::VEHICLE_SKILL
			   ? m_fVehicleDirectionalBrightness
			   : 1.f;
}

// 유효한 발생 토큰과 시각으로 소유자 제어 트랙을 표본화해 캐릭터 표현 상태에 반영한다.
void CCharacter::Apply_PresentationOwnerControls(
	uint64_t token, const vector<EFFECT_OWNER_CONTROL_DESC>& controls, f32_t time, bool_t preview)
{
	if (!token || !isfinite(time))
	{
		return;
	}

	vector<OWNER_CONTROL_SAMPLE> active;

	// 판단 1. active에 넣을 값은 controls의 각 항목에서 가져온다.
	for (const auto& control : controls)
	{
		const float age = time - control.fStartSeconds;

		if ((control.bOnlyLocalPlayer && !m_isLocallyControlled && !preview) || control.Keys.size() < 2u || age < 0.f ||
			age >= control.Keys.back().fSeconds)
		{
			continue;
		}

		const auto upper = ranges::upper_bound(control.Keys, age, {}, &EFFECT_OWNER_CONTROL_KEY::fSeconds);
		const auto& right = upper == control.Keys.end() ? control.Keys.back() : *upper;
		const auto& left = upper == control.Keys.begin() ? *upper : *(upper - 1);
		const float ratio =
			right.fSeconds > left.fSeconds ? (age - left.fSeconds) / (right.fSeconds - left.fSeconds) : 0.f;
		float4_t value;

		XMStoreFloat4(&value, XMVectorLerp(XMLoadFloat4(&left.Value), XMLoadFloat4(&right.Value), ratio));
		active.push_back({control, value});
	}

	if (active.empty())
	{
		m_PresentationOwnerControls.erase(token);
	}
	else
	{
		m_PresentationOwnerControls[token] = move(active);
	}

	Rebuild_PresentationOwnerControls();
}

// token으로 등록된 캐릭터 연출 제어권을 제거한다.
void CCharacter::Remove_PresentationOwnerControls(uint64_t token)
{
	// 판단 1. 실제로 제거한 경우에만 나머지 소유자 상태를 다시 합성한다.
	if (m_PresentationOwnerControls.erase(token))
	{
		Rebuild_PresentationOwnerControls();
	}
}

// m_fPresentationDirectionalBrightness 값을 인자 brightness에 기록한다.
bool_t CCharacter::Get_PresentationDirectionalControl(f32_t& brightness, float4_t& color) const
{
	brightness = m_fPresentationDirectionalBrightness;
	color = m_PresentationDirectionalColor;

	return m_bPresentationDirectionalControl;
}

// 입력 vPosition와 STATE::POSITION를 m_pTransformCom->Set_State에 전달한다.
void CCharacter::Set_Position(fvector_t vPosition)
{
	m_pTransformCom->Set_State(STATE::POSITION, vPosition);
	Update_PresentationRootMatrix();
}

// 호출 위치 · CCharacter::Apply_NetworkAction
// m_pSpec 값이 CCharacterCatalog::Find_ClownSpec()와 같은 경우 true를 반환한다. isMaze 값을 m_bMazePresentation에 기록한다. 입력 isMaze와 partTag를 Set_PartVisible에 전달한다.
bool_t CCharacter::Apply_MazePresentation(const bool_t isMaze)
{
	// 판단 1. CCharacterCatalog::Find_ClownSpec인 경우의 반환값은 true이다. 다른 상태에서 사용하는 m_bMazePresentation 갱신까지
	// 진행하지 않는다.
	if (m_pSpec == CCharacterCatalog::Find_ClownSpec())
	{
		return true;
	}

	if (isMaze == m_bMazePresentation)
	{
		return true;
	}

	constexpr const wchar_t* partTag = L"Part_95_MazeHammer";

	if (isMaze && !__super::Find_PartObject(partTag))
	{
		if (!m_pBodyModel || !m_pBodyModel->Has_Bone(KOUKU_MAZE_HAMMER_SOCKET_BONE) ||
			FAILED(CLoading_BossKoukuSaydon::Ensure_MazeHammerPrototype(m_pDevice, m_pContext, m_iPrototypeLevelIndex)))
		{
			return false;
		}

		CPart_Equipment::PART_EQUIPMENT_DESC desc{};
		desc.pParentMatrix = &m_PresentationRootMatrix;
		desc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
		desc.strModelTag = KOUKU_MAZE_HAMMER_PROTOTYPE_TAG;
		desc.strShaderTag = TEXT("Prototype_Component_Shader_VtxMeshBinary");
		desc.pSkeletonModel = m_pBodyModel;
		desc.pSocketBoneName = KOUKU_MAZE_HAMMER_SOCKET_BONE;

		if (const auto body =
				dynamic_pointer_cast<CTransform>(__super::Get_Component(TEXT("Part_00_Body"), TEXT("Com_Transform"))))
		{
			desc.pSocketRootMatrix = body->Get_WorldMatrixPtr();
		}

		if (FAILED(
				__super::Add_PartObject(
					m_iPrototypeLevelIndex,
					TEXT("Prototype_GameObject_Part_Equipment"),
					partTag,
					&desc)))
		{
			return false;
		}
	}

	m_bMazePresentation = isMaze;
	Set_PartVisible(partTag, isMaze);
	Apply_NetworkStance(m_eStance);

	return true;
}

// 직접 호출 · CCharacterSelectShowcase::Hide(CharacterSelectShowcase.cpp)
void CCharacter::Set_CinematicPresentationSuppressed(const bool_t suppressed)
{
	m_isCinematicPresentationSuppressed = suppressed;

	const auto owner = static_pointer_cast<CCharacter>(shared_from_this());

	// 판단 1. Update_Late가 파츠를 등록한 뒤 카메라가 시작될 수 있다. 그리는
	// 시점에 현재 소유자의 표시 상태를 읽어 방금 교체된 몸체와 장비도 반영한다.
	for (const auto& [id, part] : m_PartObjects)
	{
		if (auto* body = dynamic_cast<CPart_Body*>(part.get()))
		{
			body->Set_CharacterPresentationOwner(owner);
		}
		else if (auto* equipment = dynamic_cast<CPart_Equipment*>(part.get()))
		{
			equipment->Set_CharacterPresentationOwner(owner);
		}
		else if (auto* vehicle = dynamic_cast<CPart_Vehicle*>(part.get()))
		{
			vehicle->Set_CharacterPresentationOwner(owner);
		}
	}
}

// 호출 위치 · CCharacter::Rebuild_PresentationOwnerControls
void CCharacter::Set_PresentationVisibilityControls(
	const bool_t all, const bool_t weapon, const bool_t identity, const bool_t showIdentity)
{
	m_isSourcePawnHidden = all;
	m_isSourceWeaponHidden = weapon;
	m_isSourceIdentityHidden = identity;
	m_isSourceIdentityVisible = showIdentity;

	for (const auto& [id, part] : m_PartObjects)
	{
		if (auto* equipment = dynamic_cast<CPart_Equipment*>(part.get()))
		{
			// 저작 스탠스와 사용자가 선택한 표시 여부가 기본이다. 원본
			// IdentityParts 구간이 활성인 동안에만 그 위에 표시 규칙을 덧씌운다.
			equipment->Set_PresentationVisible(showIdentity && 0u == m_iVehicleId);

			/* 스퀘어홀 노래는 서버가 동작을 유지하는 시간만큼
            무기를 숨기고 악기를 표시한다. 탈것을 탄
            동안은 악기를 표시하지 않는다. */
			const bool_t isSongInstrument = CSquareHoleInstrumentCatalog::PART_TAG == id;
			const bool_t songActive = LostArk::Shared::PLAYER_ACTION_STATE::SQUAREHOLE_SONG == m_eNetworkAction;
			equipment->Set_PresentationSuppressed(
				all || (isSongInstrument && (!songActive || 0u != m_iVehicleId)) ||
				((weapon || songActive) && equipment->Is_WeaponPart()) || (identity && equipment->Is_IdentityPart()));
		}
	}
}

// 호출 시점에 배우가 가진 상태를 한 번 읽는다. Level이 중간에 복제를 적용하므로
// Update의 이동·클립 판단과 Update_Late의 제출 판단은 각각 그 시점의 값을 사용한다.
CHARACTER_PRESENTATION_STATE CCharacter::Build_PresentationState() const
{
	CHARACTER_PRESENTATION_STATE state;
	auto& transform = state.transform;

	// 판단 1. 서버 상태가 도착했는지에 따라 표현에 사용할 행동의 출처가 달라진다. 잡힘·부착·탑승 같은 특수 자세도 그 상태와 함께 해석한다.
	if (m_hasNetworkState)
	{
		transform.source = m_isLocallyControlled && m_isLocalMovePredictionEnabled
							   ? CHARACTER_TRANSFORM_STATE::SOURCE::LOCAL_PREDICTION
							   : CHARACTER_TRANSFORM_STATE::SOURCE::NETWORK_SNAPSHOT;
	}

	if (m_eNetworkAction == PLAYER_ACTION_STATE::GRABBED && m_eAttachmentSlot != PLAYER_ATTACHMENT_SLOT::NONE)
	{
		transform.grip = CHARACTER_TRANSFORM_STATE::GRIP::ATTACHED;
	}
	else if (m_bAttachmentPresented || m_fAttachmentReleaseBlendSeconds >= 0.f)
	{
		transform.grip = CHARACTER_TRANSFORM_STATE::GRIP::RELEASING;
	}

	transform.locallyControlled = m_isLocallyControlled;
	transform.localPath = m_PathFollower.Has_Path();
	transform.moveHandoff = m_isNetworkMoveHandoffPending || m_fNetworkMoveHandoffRemaining > 0.f;
	transform.cutsceneOverride = m_hasNetworkState && m_isCutscenePoseOverride;

	auto& animation = state.animation;
	animation.moving = m_isMoving;
	animation.action = m_eNetworkAction;
	animation.skillChain = Is_PlayingSkill();
	animation.knockdown = m_eKnockdownStep != KNOCKDOWN_STEP::NONE;
	animation.cutsceneAnimation = m_hasCutsceneAnimation;

	if (m_pVehiclePart && m_iVehicleFlightRiderAnimation != UINT32_MAX &&
		m_eVehicleFlightPhase != VEHICLE_FLIGHT_PHASE::GROUNDED)
	{
		animation.partPose = CHARACTER_ANIMATION_STATE::PART_POSE::FLIGHT_RIDER;
	}

	animation.waterGunCast = m_bWaterGunCastActive;
	animation.pendingWaterGunSounds = !m_PendingWaterGunSounds.empty();

	auto& appearance = state.appearance;
	appearance.mounted = m_pVehiclePart != nullptr;
	appearance.ship = m_isShipPresentation;
	appearance.mario = m_bMarioPresentation;
	appearance.maze = m_bMazePresentation;
	appearance.waterGun = m_bWaterGunPresentation;
	appearance.creationPreview = m_isCreationPreviewActive;

	if (Is_WorldPresentationHidden())
	{
		appearance.worldParts = CHARACTER_APPEARANCE_STATE::WORLD_PARTS::HIDDEN;
	}
	else if (appearance.ship && appearance.mounted)
	{
		appearance.worldParts = CHARACTER_APPEARANCE_STATE::WORLD_PARTS::SHIP_ONLY;
	}

	return state;
}

void CCharacter::Update_PresentationFrame(f32_t fTimeDelta)
{
	// 관객이 바뀌면 이미 끝난 스킬의 잔향도 정리한 뒤 새 큐를 재생한다.
	Update_CombatSoundAudience();
	m_PresentationState = Build_PresentationState();
	Update_Transform(fTimeDelta, m_PresentationState.transform);
	Update_Animation(fTimeDelta, m_PresentationState.animation);
	Update_PartPoseAndCollider(fTimeDelta, m_PresentationState.animation.partPose);
	Update_Cues(fTimeDelta, m_PresentationState.appearance.mounted);
}

// 로컬 이동 진단도 일반 배우와 같은 Update를 한 번 호출하며 그 앞뒤 자세만 샘플한다.
void CCharacter::Update_ProfiledPresentationFrame(f32_t fTimeDelta, const Engine::CProfiler& profiler)
{
	FProfilerMovementSample sample;
	sample.Kind = EProfilerMovementKind::Frame;
	sample.CharacterClass = static_cast<uint32_t>(m_eCharacterClass);
	sample.DeltaSeconds = fTimeDelta;

	const auto before = Get_LocalMovePose();
	sample.Before = {before.position.x, before.position.y, before.position.z};

	const bool hadLocalPath = m_LocalMovePrediction.UsesLocalPath() && m_PathFollower.Has_Path();

	Update_PresentationFrame(fTimeDelta);

	const auto after = Get_LocalMovePose();
	sample.After = {after.position.x, after.position.y, after.position.z};

	if (m_hasNetworkState && m_isLocalMovePredictionEnabled)
	{
		sample.MotionSeconds = m_LocalMovePrediction.Get_LocalPathDeltaSeconds();
	}

	if (m_LocalMovePrediction.UsesLocalPath())
	{
		sample.Flags |= static_cast<uint32_t>(EProfilerMovementFlags::PendingLocalPath);

		// 판단 1. 방금 로컬 경로의 끝에 도달한 프레임을 구별해야 이미 끝난 이동을 다음 예측 프레임에 계속 적용하지 않는다.
		if (hadLocalPath && !m_PathFollower.Has_Path())
		{
			sample.Flags |= static_cast<uint32_t>(EProfilerMovementFlags::LocalPathCompleted);
		}
	}

	if (m_isLocalMovePredictionEnabled)
	{
		sample.Flags |= static_cast<uint32_t>(EProfilerMovementFlags::PredictionActive);
	}

	if (after.isMoving)
	{
		sample.Flags |= static_cast<uint32_t>(EProfilerMovementFlags::Moving);
	}

	CProfilerCaptureIO::Record_MovementSample(&profiler, sample);
}

// 예측이 경로·시각을 채택하지 않은 프레임에는 같은 서버 샘플을 보간한다.
// 부착 해제 블렌드는 방금 구한 기본 위치를 소비하고, 컷신은 그 뒤 최종 위치를 쓴다.
void CCharacter::Update_Transform(f32_t fTimeDelta, const CHARACTER_TRANSFORM_STATE& state)
{
	using SOURCE = CHARACTER_TRANSFORM_STATE::SOURCE;

	// 판단 1. SOURCE::LOCAL_PATH 상태에 들어온 경우의 동작은 Update 호출로 처리한다.
	if (state.source == SOURCE::LOCAL_PATH)
	{
		m_PathFollower.Update(m_pTransformCom, m_fMoveSpeed, fTimeDelta);
		Set_Locomotion(m_PathFollower.Has_Path());
		return;
	}

	if (state.source != SOURCE::LOCAL_PREDICTION || !Update_LocalMovePrediction(fTimeDelta))
	{
		Update_NetworkTransform(fTimeDelta);
	}

	if (state.grip != CHARACTER_TRANSFORM_STATE::GRIP::NONE)
	{
		Update_NetworkAttachmentTransform(fTimeDelta);
	}

	if (state.cutsceneOverride && m_pTransformCom)
	{
		m_pTransformCom->Set_State(
			STATE::POSITION,
			XMVectorSet(m_vCutscenePosePosition.x, m_vCutscenePosePosition.y, m_vCutscenePosePosition.z, 1.f));
		m_pTransformCom->Rotation(0.f, m_fCutscenePoseYawDegrees, 0.f);
	}
}

void CCharacter::Update_Animation(f32_t fTimeDelta, const CHARACTER_ANIMATION_STATE& state)
{
	// 판단 1. 이동 직후에 예약된 idle을 검사해야 이번 프레임에 취소한 idle이 클립을 다시 바꾸지 않는다.
	if (m_fPendingIdleSeconds >= 0.f)
	{
		m_fPendingIdleSeconds -= fTimeDelta;

		if (m_fPendingIdleSeconds < 0.f)
		{
			Commit_Locomotion(false);
		}
	}

	if (state.skillChain)
	{
		Update_Chain();
	}

	if (state.knockdown)
	{
		Update_KnockdownPresentation();
	}

	if (state.waterGunCast || state.pendingWaterGunSounds)
	{
		Update_WaterGunCast(fTimeDelta);
	}
}

void CCharacter::Update_PartPoseAndCollider(f32_t fTimeDelta, CHARACTER_ANIMATION_STATE::PART_POSE partPose)
{
	Update_PresentationRootMatrix();
	__super::Update(fTimeDelta);

	if (partPose == CHARACTER_ANIMATION_STATE::PART_POSE::FLIGHT_RIDER)
	{
		(void)m_pVehiclePart->Pose_FlightRider(m_pBodyModel, m_iVehicleFlightRiderAnimation);
		Update_PresentationRootMatrix();
	}

	// 판단 1. 체인이 이번 Update에서 진행된 다음의 실제 클립 시각을 채널들이 함께 사용한다.
	if (LostArk::Shared::PLAYER_ACTION_STATE::SKILL == m_eNetworkAction && nullptr != m_pChain &&
		isfinite(fTimeDelta) && fTimeDelta > 0.f)
	{
		m_fActionPresentationSeconds += fTimeDelta;
	}

	// 판단 2. m_pColliderCom의 참조를 얻은 경우에만 멤버 Update에 접근한다.
	if (nullptr != m_pColliderCom)
	{
		m_pColliderCom->Update(XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr()));
	}
}

void CCharacter::Update_Cues(f32_t fTimeDelta, bool_t mounted)
{
	vector<ACTION_PRESENTATION_CLIP_TIMING> cueTimings;
	const bool hasCueTimeline = m_pBodyModel && m_iEffectActionStartTick != 0u && Build_ActiveStageTimeline(cueTimings);

	if (hasCueTimeline)
	{
		Update_EffectCues(cueTimings);
		Update_SoundCues(cueTimings);
	}

	// 판단 1. mounted에 따라 실행 대상이 갈린다. 이 조건이면 Update_VehicleLocomotionSoundCues 호출로 진행하고 반대쪽은
	// m_fPreviousVehicleLocomotionSeconds 갱신을 수행한다.
	if (mounted)
	{
		Update_VehicleLocomotionSoundCues();
		Update_VehicleLifetimeEffects(fTimeDelta);
		Update_VehiclePresentationControls(fTimeDelta);
	}
	else
	{
		// 하차한 프레임에 이전 발소리 구간과 스킬 조명을 풀어 다음 탑승으로 넘기지 않는다.
		m_fPreviousVehicleLocomotionSeconds = -1.f;
		m_fVehicleDirectionalBrightness = 1.f;
	}

	if (hasCueTimeline)
	{
		Update_CameraShakeCues(cueTimings);
	}
}

// Level 복제에서 클립을 seek할 수 있으므로 장비가 팔레트를 빌리기 전에 마지막 컷신 자세를 적용한다.
void CCharacter::Apply_FinalCutscenePose()
{
	// 판단 1. pose.sourceIndex 갱신에 필요한 m_pBodyModel의 조건을 먼저 확인한다. !m_hasCutsceneAnimation ||
	// !m_pBodyModel인 경우에는 이 호출을 끝낸다.
	if (!m_hasCutsceneAnimation || !m_pBodyModel)
	{
		return;
	}

	Engine::CModel::ANIMATION_TRANSITION_POSE pose;
	pose.sourceIndex = pose.targetIndex = m_iCutsceneAnimation;
	pose.sourceTicks = pose.targetTicks = m_fCutsceneAnimationTicks;

	if (!m_pBodyModel->Set_AnimationTransitionPose(pose))
	{
		Clear_CutsceneAnimation();
	}
}

void CCharacter::Apply_FaceAndBoneChains(f32_t fTimeDelta)
{
	// 판단 1. 얼굴 보정을 먼저 적용해 머리카락 체인이 이번 머리 자세를 따라가게 한다.
	if (m_pBodyModel)
	{
		m_FaceCustomize.Apply(m_pBodyModel);
		m_FaceMorph.Apply(m_pBodyModel);
	}

	// 복제의 seek가 본을 다시 만들 수 있어 모든 자세 적용 뒤에 옷·머리 체인을 푼다.
	if (BONE_CHAINS_ENABLED && m_BoneChains.Is_Active() && m_pTransformCom && m_pBodyModel)
	{
		m_BoneChains.Update(
			m_pBodyModel,
			fTimeDelta,
			m_pTransformCom->Get_State(STATE::POSITION),
			m_fPresentationYawDegrees + m_fCreationPreviewYawOffsetDegrees);
	}
}

void CCharacter::Rebuild_PresentationOwnerControls()
{
	m_fPresentationDirectionalBrightness = 1.f;
	m_PresentationDirectionalColor = {};
	m_bPresentationDirectionalControl = false;

	// 판단 1. 큐 적용 직전의 상수부터 복원해 사용자 외형과 원본 텍스처를 유지한다. 개별
	// occurrence를 제거하면 계속 활성인 나머지 항목을 다시 적용한다.
	for (const auto& baseline : m_PresentationMaterialBaselines)
	{
		// 판단 1-1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto model = baseline.Model.lock())
		{
			model->Override_SourceCharacterConstants(baseline.MaterialName.c_str(), baseline.Parameters);
		}
	}

	bool materialActive = false;
	bool hideAll = false, hideWeapon = false, hideIdentity = false, showIdentity = false;

	for (const auto& [token, samples] : m_PresentationOwnerControls)
	{
		(void)token;

		// 판단 2. models에 넣을 값은 samples의 각 항목에서 가져온다.
		for (const auto& sample : samples)
		{
			const auto& cue = sample.Control;

			if (cue.strKind == "IDENTITY_VISIBILITY")
			{
				hideIdentity |= sample.Value.x < .5f;
				showIdentity |= sample.Value.x >= .5f;
				continue;
			}

			if (cue.strKind == "PAWN_VISIBILITY")
			{
				if (cue.iSourceTargetType == 9u)
				{
					hideWeapon |= sample.Value.x < .5f;
				}
				else
				{
					hideAll |= sample.Value.x < .5f;
				}

				continue;
			}

			if (cue.strKind == "DIRECTIONAL_BRIGHTNESS")
			{
				m_fPresentationDirectionalBrightness = clamp(sample.Value.x, 0.f, 16.f);
				m_bPresentationDirectionalControl = true;
				continue;
			}

			if (cue.strKind == "DIRECTIONAL_COLOR")
			{
				m_PresentationDirectionalColor = sample.Value;
				m_bPresentationDirectionalControl = true;
				continue;
			}

			if (cue.strKind != "MATERIAL_VECTOR")
			{
				continue;
			}

			vector<shared_ptr<CModel>> models;

			for (const auto& [id, part] : m_PartObjects)
			{
				(void)id;

				if (auto* body = dynamic_cast<CPart_Body*>(part.get()))
				{
					if ((cue.iSourceTargetType == 3u || cue.iSourceTargetType == 4u) && body->Get_Model())
					{
						models.push_back(body->Get_Model());
					}
				}
				else if (auto* equipment = dynamic_cast<CPart_Equipment*>(part.get()))
				{
					const bool weapon = equipment->Is_WeaponPart();
					const bool wanted = cue.iSourceTargetType == 4u || cue.iSourceTargetType == 2u ||
										(weapon ? cue.iSourceTargetType == 1u : cue.iSourceTargetType == 0u);

					if (wanted && equipment->Is_Visible() && equipment->Get_Model())
					{
						models.push_back(equipment->Get_Model());
					}
				}
			}

			// 판단 2-1. m_PresentationMaterialBaselines에 넣을 값은 models의 각 항목에서 가져온다.
			for (const auto& model : models)
			{
				for (uint32_t mesh = 0u; mesh < model->Get_NumMeshes(); ++mesh)
				{
					const auto* surface = model->Get_MaterialSurface(mesh);

					// 판단 2-1-1. surface의 멤버 sourceCharacter에 접근하기 전에 참조할 대상이 있는지 확인한다.
					if (!surface || surface->family != Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
					{
						continue;
					}

					const auto& name = model->Get_MaterialName(mesh);
					auto combined = surface->sourceCharacter;

					if (!SourceCharacterMaterial::Patch_NamedVector(combined, cue.strParameter, sample.Value))
					{
						continue;
					}

					bool saved = false;

					for (const auto& entry : m_PresentationMaterialBaselines)
					{
						if (entry.Model.lock() == model && entry.MaterialName == name)
						{
							saved = true;
							break;
						}
					}

					if (!saved)
					{
						m_PresentationMaterialBaselines.push_back({model, name, surface->sourceCharacter});
					}

					materialActive |= 0u != model->Override_SourceCharacterConstants(name.c_str(), combined);
				}
			}
		}
	}

	if (!materialActive)
	{
		m_PresentationMaterialBaselines.clear();
	}

	Set_PresentationVisibilityControls(hideAll, hideWeapon, hideIdentity, showIdentity);
}

// m_strNavigationPrototypeTag가 비어 있는 경우 추가 처리 없이 S_OK로 완료한다. m_iPrototypeLevelIndex, m_strNavigationPrototypeTag, m_pNavigationCom를 __super::Add_Component에 전달하고 이 단계의 결과를 호출자에게 반환한다.
HRESULT CCharacter::Ready_Components()
{
	CBounding_OBB::BOUNDING_OBB_DESC colliderDesc{};
	colliderDesc.vCenter = float3_t(0.f, PLAYER_CENTER_OFFSET_Y, 0.f);
	colliderDesc.vSize = float3_t(PLAYER_HALF_EXTENT_X * 2.f, PLAYER_HALF_EXTENT_Y * 2.f, PLAYER_HALF_EXTENT_Z * 2.f);

	// 판단 1. Update 호출은 Add_Component 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (FAILED(
			__super::Add_Component(
				m_iPrototypeLevelIndex,
				TEXT("Prototype_Component_Collider_Player"),
				TEXT("Com_Collider"),
				m_pColliderCom,
				&colliderDesc)))
	{
		return E_FAIL;
	}

	m_pColliderCom->Update(XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr()));

	if (m_strNavigationPrototypeTag.empty())
	{
		return S_OK;
	}

	return __super::Add_Component(
		m_iPrototypeLevelIndex,
		m_strNavigationPrototypeTag,
		TEXT("Com_Navigation"),
		m_pNavigationCom);
}

// Initialize가 공통 컴포넌트를 준비한 뒤 호출한다. 필수 파츠가 모두 생성돼야 Ready_Presentation이 같은 모델에 클립을 연결한다.
HRESULT CCharacter::Ready_PartObjects()
{
	// 판단 1. 몸체에서 얻은 모델을 장비가 공유한다. 생성에 실패하면 골격을 사용하는 파츠를 더 만들지 않는다.
	if (FAILED(Ready_BodyPart()))
	{
		return E_FAIL;
	}

	if (FAILED(Ready_SkinnedEquipment()))
	{
		return E_FAIL;
	}

	if (FAILED(Ready_SocketEquipment()))
	{
		return E_FAIL;
	}

	// 판단 2. 노래 동작은 악기 없이도 진행할 수 있다. 선택 파츠의 실패는 캐릭터 생성 실패로 올리지 않는다.
	Ready_SquareHoleInstrument();

	return S_OK;
}

HRESULT CCharacter::Ready_BodyPart()
{
	/* CContainerObject는 파츠를 map에 저장해 태그
	순서로 Update한다. 소켓 파츠가 Update에서 몸체 본 행렬을 읽으므로
	몸체 태그가 먼저 오도록 정한다. */
	CPart_Body::PART_BODY_DESC bodyDesc{};
	bodyDesc.pParentMatrix = &m_PresentationRootMatrix;
	bodyDesc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
	bodyDesc.strModelTag = m_pSpec->pBodyModelTag;
	bodyDesc.strShaderTag = m_pSpec->pShaderTag;
	bodyDesc.iHiddenMeshMask = ResolveBodyHiddenMeshMask(*m_pSpec, 0u);
	bodyDesc.pInitialAnimation = m_pSpec->AnimationClips[ETOUI(CHARACTER_ANIM::IDLE)];
	bodyDesc.pEmissiveOverride = &m_ActionEmissiveOverride;

	if (FAILED(
			__super::Add_PartObject(
				m_iPrototypeLevelIndex,
				TEXT("Prototype_GameObject_Part_Body"),
				TEXT("Part_00_Body"),
				&bodyDesc)))
	{
		return E_FAIL;
	}

	m_pBodyModel = dynamic_pointer_cast<CModel>(__super::Get_Component(TEXT("Part_00_Body"), TEXT("Com_Model")));

	// 판단 1. 몸체 파츠 안에 골격을 소유한 모델이 있어야 루트 이동을 억제하고 장비에도 같은 포즈를 연결할 수 있다.
	if (nullptr == m_pBodyModel)
	{
		return E_FAIL;
	}

	m_pBodyModel->Enable_RootMotionSuppression(ROOT_MOTION_BONE, ROOT_MOTION_VERTICAL_AXIS);

	return S_OK;
}

HRESULT CCharacter::Ready_SkinnedEquipment()
{
	/* AVATAR_HEAD는 DEFAULT_HELMET만
	가린다. AVATAR_ARMOR는 투구를 제외한
	일반 DEFAULT 파츠를 가린다. 각 직업은
	보유 파츠를 선언하고 머리·갑옷의 독립 표시 관계는
	이곳에서 결정한다. */
	bool_t hasAvatarHead = false;
	bool_t hasAvatarArmor = false;

	for (uint32_t i = 0; i < m_pSpec->iNumEquipment; ++i)
	{
		if (EQUIPMENT_SLOT_KIND::AVATAR_HEAD == m_pSpec->pEquipment[i].eSlotKind)
		{
			hasAvatarHead = true;
		}
		else if (EQUIPMENT_SLOT_KIND::AVATAR_ARMOR == m_pSpec->pEquipment[i].eSlotKind)
		{
			hasAvatarArmor = true;
		}
	}

	/* 스킨 장비는 소켓을 쓰지 않고 몸체의 본 행렬 배열을 공유한다. */
	for (uint32_t i = 0; i < m_pSpec->iNumEquipment; ++i)
	{
		CPart_Equipment::PART_EQUIPMENT_DESC equipmentDesc{};
		equipmentDesc.pParentMatrix = &m_PresentationRootMatrix;
		equipmentDesc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
		equipmentDesc.strModelTag = m_pSpec->pEquipment[i].pModelTag;
		equipmentDesc.isIdentityPart =
			m_pSpec->pEquipment[i].eRequiredStance != LostArk::Shared::PLAYER_STANCE_ID::NONE;
		equipmentDesc.strShaderTag = m_pSpec->pShaderTag;
		equipmentDesc.iHiddenMeshMask = m_pSpec->pEquipment[i].iHiddenMeshMask;
		equipmentDesc.pSkeletonModel = m_pBodyModel;
		equipmentDesc.pEmissiveOverride = &m_ActionEmissiveOverride;

		if (FAILED(
				__super::Add_PartObject(
					m_iPrototypeLevelIndex,
					TEXT("Prototype_GameObject_Part_Equipment"),
					m_pSpec->pEquipment[i].pPartTag,
					&equipmentDesc)))
		{
			return E_FAIL;
		}

		const EQUIPMENT_SLOT_KIND eKind = m_pSpec->pEquipment[i].eSlotKind;
		bool_t isHidden = m_pSpec->pEquipment[i].isHidden;

		if (EQUIPMENT_SLOT_KIND::DEFAULT_HELMET == eKind && hasAvatarHead)
		{
			isHidden = true;
		}
		else if (EQUIPMENT_SLOT_KIND::DEFAULT == eKind && hasAvatarArmor)
		{
			isHidden = true;
		}

		if (isHidden)
		{
			Set_PartVisible(m_pSpec->pEquipment[i].pPartTag, false);
		}
	}

	return S_OK;
}

HRESULT CCharacter::Ready_SocketEquipment()
{
	/* 무기도 같은 파츠 클래스를 소켓 모드로 사용한다. 무기 전용 타격 구간과
	궤적을 관리해야 할 때 별도 클래스가 필요하다. */
	for (uint32_t i = 0; i < m_pSpec->iNumWeapons; ++i)
	{
		CPart_Equipment::PART_EQUIPMENT_DESC weaponDesc{};
		weaponDesc.pParentMatrix = &m_PresentationRootMatrix;
		weaponDesc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
		weaponDesc.strModelTag = m_pSpec->pWeapons[i].pModelTag;
		weaponDesc.isWeaponPart = true;
		weaponDesc.strShaderTag = m_pSpec->pWeaponShaderTag;
		weaponDesc.pSkeletonModel = m_pBodyModel;
		weaponDesc.pSocketBoneName = m_pSpec->pWeapons[i].pSocketBone;
		weaponDesc.fSocketYawDegrees = m_pSpec->pWeapons[i].fSocketYawDegrees;
		weaponDesc.pEmissiveOverride = &m_ActionEmissiveOverride;

		/* 몸체는 스킨 정점 × 본 × 몸체 파츠 변환 ×
		루트 순서로 그린다. 무기를 자체 변환 × 본 ×
		루트로만 조합하면 몸체 파츠에서 1.5 m로 줄인 마리오
		인형의 손과 무기 위치가 달라진다. 몸체 파츠
		행렬을 무기의 소켓 루트로 쓰면 두 변환이 일치한다.
		몸체 파츠 행렬이 단위행렬인 직업의 결과는 같다. */
		if (const auto bodyTransform =
				dynamic_pointer_cast<CTransform>(__super::Get_Component(TEXT("Part_00_Body"), TEXT("Com_Transform"))))
		{
			weaponDesc.pSocketRootMatrix = bodyTransform->Get_WorldMatrixPtr();
		}

		if (FAILED(
				__super::Add_PartObject(
					m_iPrototypeLevelIndex,
					TEXT("Prototype_GameObject_Part_Equipment"),
					m_pSpec->pWeapons[i].pPartTag,
					&weaponDesc)))
		{
			return E_FAIL;
		}
	}

	return S_OK;
}

void CCharacter::Ready_SquareHoleInstrument()
{
	/* 스퀘어홀 악기는 원본 소켓이 지정한 본에 부착하는 정적 파츠다.
	Set_PresentationVisibilityControls가 서버
	노래 동작 동안만 표시한다. 직업에 악기가 없거나 파츠 생성이 실패하면
	맨손으로 노래 동작을 재생한다. */
	if (m_pSpec != CCharacterCatalog::Find_ClownSpec())
	{
		const auto prepared = CLoading_Character::Get_PreparedPresentation(m_iPrototypeLevelIndex, m_eCharacterClass);
		const auto instrument = CSquareHoleInstrumentCatalog::Find(m_eCharacterClass);

		if (prepared && prepared->HasSquareHoleInstrument && instrument)
		{
			CPart_Equipment::PART_EQUIPMENT_DESC instrumentDesc{};
			instrumentDesc.pParentMatrix = &m_PresentationRootMatrix;
			instrumentDesc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
			instrumentDesc.strModelTag = CSquareHoleInstrumentCatalog::Get_ModelTag(m_eCharacterClass);
			instrumentDesc.strShaderTag = m_pSpec->pWeaponShaderTag;
			instrumentDesc.pSkeletonModel = m_pBodyModel;
			instrumentDesc.pSocketBoneName = instrument->strSocketBone.c_str();
			instrumentDesc.pEmissiveOverride = &m_ActionEmissiveOverride;

			if (const auto bodyTransform = dynamic_pointer_cast<CTransform>(
					__super::Get_Component(TEXT("Part_00_Body"), TEXT("Com_Transform"))))
			{
				instrumentDesc.pSocketRootMatrix = bodyTransform->Get_WorldMatrixPtr();
			}

			if (FAILED(
					__super::Add_PartObject(
						m_iPrototypeLevelIndex,
						TEXT("Prototype_GameObject_Part_Equipment"),
						CSquareHoleInstrumentCatalog::PART_TAG,
						&instrumentDesc)))
			{
				OutputDebugStringA("[Character] Square Hole instrument part could not be built.\n");
			}
			else if (
				const auto pPart =
					dynamic_cast<CPart_Equipment*>(__super::Find_PartObject(CSquareHoleInstrumentCatalog::PART_TAG)))
			{
				(void)pPart->Set_SocketTransform(instrument->vPositionMeters, instrument->vRotationDegrees);
			}
		}
	}
}

// 몸체에 클립과 이펙트 큐를 연결한 뒤 본과 얼굴을 준비한다.
void CCharacter::Ready_Presentation()
{
	// 판단 1. 선택 문서가 없어도 기본 이동과 편집은 가능하다.
	if (m_pBodyModel && m_pSpec && m_pSpec->pAssetName)
	{
		string authoredStatus;
		const string authoredAsset =
			m_pSpec == CCharacterCatalog::Find_ClownSpec() ? "MN_RPCZ_00-1" : m_pSpec->pAssetName;

		if (!CBoneAnimationDocument::Load_IntoModel(*m_pBodyModel, authoredAsset, authoredStatus))
		{
			OutputDebugStringA(("[Character authored clips] " + authoredStatus + "\n").c_str());
		}
	}

	Load_ClipChains();
	Load_InteractionAnimationBindings();
	Load_EffectCues();
	/* 보조 움직임은 직업별 선택 기능이다. 명세에 본 체인이 없으면 솔버를
	활성화하지 않는다. */
	m_BoneChains.Initialize(m_pBodyModel, m_pSpec->pBoneChains, m_pSpec->iNumBoneChains);
	Load_FaceSliders();
	Load_FaceMorphs();
}

// m_isMoving 값이 isMoving와 같은 경우 이 단계에서 반환한다. 입력 isMoving를 Commit_Locomotion에 전달한다.
void CCharacter::Set_Locomotion(bool_t isMoving)
{
	if (isMoving)
	{
		m_fPendingIdleSeconds = -1.f;
	}

	if (m_isMoving == isMoving)
	{
		return;
	}

	if (!isMoving)
	{
		// 판단 1. 정지 입력 직후의 짧은 틈마다 대기 자세를 다시 시작하지 않도록, 정지가 처음 관측된 때부터 경과 시간을 센다.
		if (m_fPendingIdleSeconds < 0.f)
		{
			m_fPendingIdleSeconds = LOCOMOTION_IDLE_DELAY_SECONDS;
		}

		return;
	}

	Commit_Locomotion(isMoving);
}

void CCharacter::Commit_Locomotion(bool_t isMoving)
{
	m_isMoving = isMoving;

	// 판단 1. m_pVehiclePart의 참조를 얻은 경우에만 멤버 Set_Moving에 접근한다.
	if (nullptr != m_pVehiclePart)
	{
		(void)m_pVehiclePart->Set_Moving(isMoving);
	}

	/* 에스더 호출은 스킬 체인 없이 재생된다. 시전 직전의 달리기→대기
	전환이 호출 클립을 덮지 않게 하고, 서버가 ESTHER_CAST를
	해제하는 동작 경계에서 이동 자세를 복구한다. */
	if (Is_PlayingSkill() || m_bWaterGunCastActive || LostArk::Shared::PLAYER_ACTION_STATE::NONE != m_eNetworkAction ||
		KNOCKDOWN_STEP::NONE != m_eKnockdownStep)
	{
		return;
	}

	Set_Animation(isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
}

// 호출 위치 · CCharacter::Render_PreviewParts
HRESULT CCharacter::Render_PreviewPartsInternal(
	uint32_t iSkinnedPassIndex, uint32_t iSocketedPassIndex, const RENDERGROUP group, ID3D11BlendState* pCoverageBlend)
{
	Set_PresentationVisibilityControls(
		m_isSourcePawnHidden,
		m_isSourceWeaponHidden,
		m_isSourceIdentityHidden,
		m_isSourceIdentityVisible);

	// 판단 1. m_isSourcePawnHidden 조건이 켜진 경우 추가 처리 없이 S_OK로 완료한다. 입력 iSkinnedPassIndex를 pBody->Render_Pass에 전달한다.
	if (m_isSourcePawnHidden)
	{
		return S_OK;
	}

	for (auto& Pair : m_PartObjects)
	{
		if (CPart_Body* pBody = dynamic_cast<CPart_Body*>(Pair.second.get()))
		{
			if (FAILED(
					group == RENDERGROUP::NONBLEND
						? pBody->Render_Pass(iSkinnedPassIndex)
						: pBody->Render_ForwardSource(group == RENDERGROUP::NONLIGHT, pCoverageBlend)))
			{
				return E_FAIL;
			}

			continue;
		}

		if (CPart_Equipment* pEquipment = dynamic_cast<CPart_Equipment*>(Pair.second.get()))
		{
			if (!pEquipment->Is_Visible() || group == RENDERGROUP::NONLIGHT)
			{
				continue;
			}

			if (FAILED(
					group == RENDERGROUP::BLEND ? pEquipment->Render_Translucent(pCoverageBlend)
												: pEquipment->Render_Pass(iSkinnedPassIndex, iSocketedPassIndex)))
			{
				return E_FAIL;
			}
		}
	}

	return S_OK;
}

// p.mazeHammerRotationDegrees.x를 도에서 라디안으로 변환해 삼각함수·변환에 쓰는 각도를 구한다.
void CCharacter::Update_PresentationRootMatrix()
{
	if (m_bMazePresentation)
	{
		if (const auto part = dynamic_pointer_cast<CTransform>(
				__super::Get_Component(TEXT("Part_95_MazeHammer"), TEXT("Com_Transform"))))
		{
			const auto& p = g_MapPresentationSizeProfile;
			const matrix_t local =
				XMMatrixScaling(p.mazeHammerScale.x, p.mazeHammerScale.y, p.mazeHammerScale.z) *
				XMMatrixRotationRollPitchYaw(
					XMConvertToRadians(p.mazeHammerRotationDegrees.x),
					XMConvertToRadians(p.mazeHammerRotationDegrees.y),
					XMConvertToRadians(p.mazeHammerRotationDegrees.z)) *
				XMMatrixTranslation(p.mazeHammerPositionCm.x, p.mazeHammerPositionCm.y, p.mazeHammerPositionCm.z);

			part->Set_State(STATE::RIGHT, local.r[0]);
			part->Set_State(STATE::UP, local.r[1]);
			part->Set_State(STATE::LOOK, local.r[2]);
			part->Set_State(STATE::POSITION, local.r[3]);
		}
	}

	m_vVehicleSeatOffset = {};
	XMStoreFloat4x4(&m_VehicleSeatRotation, XMMatrixIdentity());

	// 판단 1. m_pTransformCom의 참조를 얻은 경우에만 멤버 Get_WorldMatrixPtr에 접근한다.
	if (nullptr != m_pTransformCom)
	{
		m_VehicleRootMatrix = *m_pTransformCom->Get_WorldMatrixPtr();

		if (m_pVehiclePart)
		{
			m_VehicleRootMatrix._42 += m_pVehiclePart->Get_FlightBobOffset();
		}

		float3_t seat{};

		if (nullptr != m_pVehiclePart && m_pVehiclePart->Try_Get_SeatWorldPosition(seat))
		{
			m_vVehicleSeatOffset = float3_t(
				seat.x - m_VehicleRootMatrix._41,
				seat.y - m_pTransformCom->Get_WorldMatrixPtr()->_42,
				seat.z - m_VehicleRootMatrix._43);
		}

		const VEHICLE_ACTOR_ENTRY* pVehicle = 0u == m_iVehicleId ? nullptr : CActorCatalog::Find_Vehicle(m_iVehicleId);
		float4x4_t seatRotation{};

		if (nullptr != pVehicle && pVehicle->seatBoneRotatesRider && nullptr != m_pVehiclePart &&
			m_pVehiclePart->Try_Get_SeatRotationDelta(seatRotation))
		{
			m_VehicleSeatRotation = seatRotation;
		}
	}

	Try_Get_PresentationRootMatrix(&m_PresentationRootMatrix);
}

// 캐릭터 원형의 초기화를 끝낸 뒤 단독 소유권을 반환한다. 실패하면 진단을 남기고 임시 캐릭터를 해제한다.
unique_ptr<CCharacter> CCharacter::Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto pInstance = unique_ptr<CCharacter>(new CCharacter(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize_Prototype()))
	{
		OutputDebugStringA("[Client][Character] Create failed.\n");
		return nullptr;
	}

	return pInstance;
}

// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 원형 태그를 찾은 뒤 가상 호출한다. pArg는 이번 인스턴스의 초기화 입력이다.
shared_ptr<CPrototype> CCharacter::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CCharacter>(new CCharacter(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		OutputDebugStringA("[Client][Character] Clone failed.\n");
		return nullptr;
	}

	return pInstance;
}

NS_END
