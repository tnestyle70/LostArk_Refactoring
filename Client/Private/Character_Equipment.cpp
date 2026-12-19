#include "Character_Internal.h"

NS_BEGIN(Client)

using namespace CharacterDetail;

// 호출 위치 · CCharacter::Apply_EquipmentPreview (value에 part.runtimePartId 전달)
// value가 비어 있는 경우 또는 value.size() 값이 256u 초과인 경우 false를 반환한다. value에 empty를 전달한다.
static bool_t Is_RuntimePartId(const string& value)
{
	if (value.empty() || value.size() > 256u)
	{
		return false;
	}

	// 판단 1. value의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const unsigned char character : value)
	{
		if (0 == isalnum(character) && character != '_' && character != '-' && character != '.')
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CCharacter::Apply_EquipmentPreview (value에 part.runtimePartId 전달)
// 런타임 파트 ID의 바이트를 순차적으로 넓은 문자 표현으로 옮겨 엔진에서 쓸 이름을 만든다.
static wstring_t Widen_RuntimePartId(const string& value)
{
	wstring_t result;
	result.reserve(value.size());

	// 판단 1. result에 넣을 값은 value의 각 항목에서 가져온다.
	for (const unsigned char character : value)
	{
		result.push_back(static_cast<wchar_t>(character));
	}

	return result;
}

constexpr const wchar_t* WATER_GUN_PART_TAG = L"Part_96_WaterGun";
constexpr const wchar_t* WATER_GUN_PROTOTYPE_TAG = L"Prototype_Component_Model_MaharakaWaterGun";
// LookInfo의 플레이어 소켓 SC_Prop3_01은 모든 직업 몸체에서 오프셋이 0인 bip001-prop3에 대응한다.
constexpr const char* WATER_GUN_SOCKET_BONE = "bip001-prop3";
// 서브메시 1은 반투명 물통(itr_02164_02_mi)이다. 원본의 반투명 표현은 아직 복원되지 않았다.
constexpr uint32_t WATER_GUN_HIDDEN_MESH_MASK = 1u << 1;
constexpr const char* WATER_GUN_EFFECT_PREFIX = "effect.maharaka.watergun.watergun_att_";
constexpr const char* WATER_GUN_EFFECT_SUFFIX = ".full.restore";

/* GADGET.loa의 발사 동작에 붙은 AKEvent 알림이다. 이벤트당 같은 가중치의 세 가지 소리를
	   Sound/Maharaka/WaterGun/<event>.variantNN.wav로 준비한다. */
constexpr const char* WATER_GUN_SOUND_ROOT = "Sound/Maharaka/WaterGun/";
constexpr uint32_t WATER_GUN_SOUND_VARIANTS = 3u;

// CCharacter::Play_WaterGunAttack에서 참조하는 자료형이다.
struct WATER_GUN_SOUND_NOTIFY
{
	uint32_t attack;
	f32_t delaySeconds;
	const char* event;
};

constexpr WATER_GUN_SOUND_NOTIFY WATER_GUN_SOUND_NOTIFIES[] = {
	{1u, 0.f, "Gadget_WaterPistol1_Attack1_Cast1"},
	{1u, 0.2f, "Gadget_WaterPistol1_Attack3_Shot1"},
	{2u, 0.f, "Gadget_WaterPistol1_Attack1_Cast1"},
	{2u, 0.55f, "Gadget_WaterPistol1_Attack1_Shot1"},
	{4u, 0.f, "Gadget_WaterPistol1_Attack1_Cast1"},
	{4u, 0.55f, "Gadget_WaterPistol1_Attack4_Shot1"},
	{5u, 0.1f, "Gadget_Enviska1_Attack1_Shot1"},
};

// 대표 호출 위치 · CCharacter::Play_WaterGunAttack
// 입력 detail와 "maharaka.watergun"를 Write_EffectFailureDiagnostic에 전달한다.
static void Write_WaterGunDiagnostic(const string& detail)
{
	if (ETOUI(LEVEL::MAHARAKA) == CGameInstance::Get().Get_CurrentLevelID())
	{
		Write_EffectFailureDiagnostic("maharaka.watergun", detail);
	}
}

bool_t CCharacter::Apply_WaterGunPresentation(bool_t isArmed)
{
	m_bWaterGunServerArmed = isArmed;
#ifdef _DEBUG
	isArmed = isArmed || m_bWaterGunPreviewForced;
#endif
	if (m_pSpec == CCharacterCatalog::Find_ClownSpec())
	{
		isArmed = false;
	}

	const char* className = nullptr != m_pSpec && nullptr != m_pSpec->pAssetName ? m_pSpec->pAssetName : "?";

	/* 물총과 해당 클립은 마하라카 전용 선택 리소스다. 섬 밖이거나 이 직업의
	   물총 세트를 사용할 수 없으면 장착 요청을 받아도 직업 무기를 유지한다. */
	if (isArmed && !m_bWaterGunPresentation)
	{
		CLIP_STEP idle{}, run{};
		idle.clip = "watergun_idle";
		run.clip = "watergun_run";
		uint32_t clip = UINT32_MAX;
		f32_t clipDuration = 0.f;

		if (ETOUI(LEVEL::MAHARAKA) != m_iPrototypeLevelIndex)
		{
			isArmed = false;
		}
		else if (!Resolve_ClipTiming(idle, clip, clipDuration) || !Resolve_ClipTiming(run, clip, clipDuration))
		{
			Write_WaterGunDiagnostic(
				string("kind=arm-skipped class=") + className + " reason=animation-set-unavailable");
			isArmed = false;
		}
	}

	if (isArmed == m_bWaterGunPresentation)
	{
		return true;
	}

	if (isArmed && !__super::Find_PartObject(WATER_GUN_PART_TAG))
	{
		string status = "body has no " + string(WATER_GUN_SOCKET_BONE);

		// 판단 1. m_pBodyModel의 멤버 Has_Bone에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!m_pBodyModel || !m_pBodyModel->Has_Bone(WATER_GUN_SOCKET_BONE) ||
			FAILED(
				CMaharakaWaterpangPresentation::Ensure_WaterGunPrototype(
					m_pDevice,
					m_pContext,
					m_iPrototypeLevelIndex,
					status)))
		{
			Write_WaterGunDiagnostic(string("kind=arm-failed class=") + className + " reason=" + status);
			return false;
		}

		CPart_Equipment::PART_EQUIPMENT_DESC desc{};
		desc.pParentMatrix = &m_PresentationRootMatrix;
		desc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
		desc.strModelTag = WATER_GUN_PROTOTYPE_TAG;
		desc.strShaderTag = TEXT("Prototype_Component_Shader_VtxMeshBinary");
		desc.pSkeletonModel = m_pBodyModel;
		desc.pSocketBoneName = WATER_GUN_SOCKET_BONE;
		desc.iHiddenMeshMask = WATER_GUN_HIDDEN_MESH_MASK;

		if (const auto body =
				dynamic_pointer_cast<CTransform>(__super::Get_Component(TEXT("Part_00_Body"), TEXT("Com_Transform"))))
		{
			desc.pSocketRootMatrix = body->Get_WorldMatrixPtr();
		}

		if (FAILED(
				__super::Add_PartObject(
					m_iPrototypeLevelIndex,
					TEXT("Prototype_GameObject_Part_Equipment"),
					WATER_GUN_PART_TAG,
					&desc)))
		{
			Write_WaterGunDiagnostic(string("kind=arm-failed class=") + className + " reason=part");
			return false;
		}
	}

	m_bWaterGunPresentation = isArmed;
	Set_PartVisible(WATER_GUN_PART_TAG, isArmed);
	CLIP_STEP idle{}, run{};
	idle.clip = "watergun_idle";
	run.clip = "watergun_run";
	uint32_t animation = UINT32_MAX;
	f32_t duration = 0.f;

	m_hasWaterGunClips =
		isArmed && Resolve_ClipTiming(idle, animation, duration) && Resolve_ClipTiming(run, animation, duration);
	// 직업 무기 표시 상태는 Set_PartVisible에서 다시 계산한다. 물총을 든 동안에는 직업 무기를 숨긴다.
	Apply_NetworkStance(m_eStance);

	if (!Is_PlayingSkill() && LostArk::Shared::PLAYER_ACTION_STATE::NONE == m_eNetworkAction &&
		KNOCKDOWN_STEP::NONE == m_eKnockdownStep)
	{
		Set_Animation(m_isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
	}

	if (isArmed)
	{
		vector<string> targets, admitted;

		for (uint32_t attack = 1u; attack <= 4u; ++attack)
		{
			targets.push_back(WATER_GUN_EFFECT_PREFIX + to_string(attack) + WATER_GUN_EFFECT_SUFFIX);
		}

		string status;

		if (!CEffectPresentationService::Queue_ProductTargets_Priority(targets, admitted, status))
		{
			Write_WaterGunDiagnostic("kind=effect-queue-failed reason=" + status);
		}
	}

	char detail[384]{};
	float3_t socket{};
	f32_t basis = 0.f;

	if (m_pBodyModel && m_pBodyModel->Has_Bone(WATER_GUN_SOCKET_BONE))
	{
		const matrix_t bone = m_pBodyModel->Get_BoneMatrix(WATER_GUN_SOCKET_BONE);
		basis = XMVectorGetX(XMVector3Length(bone.r[0]));
		XMStoreFloat3(&socket, XMVector3TransformCoord(bone.r[3], XMLoadFloat4x4(&m_PresentationRootMatrix)));
	}

	snprintf(
		detail,
		sizeof(detail),
		"kind=%s class=%s local=%d clips=%d socketBasis=%.5f socketWorld=(%.3f,%.3f,%.3f)",
		isArmed ? "arm" : "disarm",
		className,
		m_isLocallyControlled ? 1 : 0,
		m_hasWaterGunClips ? 1 : 0,
		basis,
		socket.x,
		socket.y,
		socket.z);
	Write_WaterGunDiagnostic(detail);

	return true;
}

// 직접 호출 · CEffectAuthoringSequencer::Select_MaharakaWaterGunEffect(EffectAuthoringSequencer.cpp)
// forced 값을 m_bWaterGunPreviewForced에 기록한다. m_bWaterGunServerArmed를 Apply_WaterGunPresentation에 전달하고 이 단계의 결과를 호출자에게 반환한다.
#ifdef _DEBUG
bool_t CCharacter::Set_WaterGunPreviewForced(const bool_t forced)
{
	m_bWaterGunPreviewForced = forced;
	return Apply_WaterGunPresentation(m_bWaterGunServerArmed);
}

// 직접 호출 · CDevTool_Manager::Render_ArenaCameraAndPlayerControls(LevelNavigationPanel.cpp)
// attack를 Play_WaterGunAttack에 넘겨 그 결과를 반환한다.
bool_t CCharacter::Play_WaterGunAttackPreview(const uint32_t attack)
{
	return Play_WaterGunAttack(attack);
}
#endif

// 호출 위치 · CCharacter::Is_AvatarPartVisible
// m_pSpec가 null인 경우 false를 반환한다.
bool_t CCharacter::Has_AvatarPart(const EQUIPMENT_SLOT_KIND eKind) const
{
	// 판단 1. m_pSpec의 멤버 iNumEquipment에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pSpec)
	{
		return false;
	}

	for (uint32_t index = 0u; index < m_pSpec->iNumEquipment; ++index)
	{
		if (eKind == m_pSpec->pEquipment[index].eSlotKind)
		{
			return true;
		}
	}

	return false;
}

// 호출 위치 · CCharacter::Set_CreationPreviewActive
// Has_AvatarPart(eKind) 검사를 통과하지 못한 경우 false를 반환한다.
bool_t CCharacter::Is_AvatarPartVisible(const EQUIPMENT_SLOT_KIND eKind) const
{
	// 판단 1. 해당 부위가 없는 캐릭터에는 조회할 가시성 상태가 없다. 실제로 제공하는 부위에 대해서만 표시 설정을 읽는다.
	if (!Has_AvatarPart(eKind))
	{
		return false;
	}

	if (EQUIPMENT_SLOT_KIND::AVATAR_HEAD == eKind)
	{
		return !m_isAvatarHeadHidden;
	}

	if (EQUIPMENT_SLOT_KIND::AVATAR_ARMOR == eKind)
	{
		return !m_isAvatarArmorHidden;
	}

	return false;
}

// 호출 위치 · CCharacter::Set_CreationPreviewActive
void CCharacter::Set_AvatarPartVisible(const EQUIPMENT_SLOT_KIND eKind, const bool_t isVisible)
{
	// 판단 1. 보유하지 않은 부위에 표시 플래그만 저장하면 실제 장착 상태와 어긋난다. 부위를 확인한 뒤 해당 슬롯 설정을 바꾼다.
	if (!Has_AvatarPart(eKind))
	{
		return;
	}

	if (EQUIPMENT_SLOT_KIND::AVATAR_HEAD == eKind)
	{
		m_isAvatarHeadHidden = !isVisible;
	}
	else if (EQUIPMENT_SLOT_KIND::AVATAR_ARMOR == eKind)
	{
		m_isAvatarArmorHidden = !isVisible;
	}
	else
	{
		return;
	}

	/* 갱신된 상태로 기본·아바타 파츠의 표시를 다시 계산한다. 진행 중인 장비
	미리보기가 차지한 슬롯은 기존처럼 숨긴다. */
	Apply_DefaultEquipmentVisibility(m_iEquipmentPreviewOccupiedSlotsMask);
}

bool_t CCharacter::Apply_MarioPresentation(bool_t isMario)
{
	if (m_pSpec != CCharacterCatalog::Find_ClownSpec())
	{
		return true;
	}

	const auto bodyTransform =
		dynamic_pointer_cast<CTransform>(__super::Get_Component(TEXT("Part_00_Body"), TEXT("Com_Transform")));

	// 판단 1. bodyTransform의 멤버 Scale에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == bodyTransform)
	{
		return false;
	}

	// 기존 로드 배율 0.012053에서 대기 시작 자세의 메시 전체 높이를 사용한다. 모자도 높이에 포함한다.
	constexpr f32_t CLOWN_REFERENCE_HEIGHT_METERS = 2.3730526f;
	const f32_t scale = isMario ? 1.5f / CLOWN_REFERENCE_HEIGHT_METERS : 1.f;
	// Scale은 축의 절대 길이를 지정한다. 여기서 Scaling을 쓰면 스냅샷을 받을 때마다 크기가 줄어든다.
	bodyTransform->Scale(scale, scale, scale);
	m_bMarioPresentation = isMario;
	Set_WeaponPartsVisible(isMario);
	Update_PresentationRootMatrix();

	/* 무기는 Ready_Parts에서 같은 파츠 변환을 소켓
	루트로 사용하므로 몸체와 함께 크기가 바뀐다. */
	return true;
}

// 호출 위치 · CCharacter::Play_WaterGunAttackPreview
bool_t CCharacter::Play_WaterGunAttack(const uint32_t attack)
{
	if (!m_bWaterGunPresentation || attack < 1u || attack > 6u)
	{
		return false;
	}

	CLIP_STEP step{};
	step.clip = "watergun_att_" + to_string(attack);

	if (!Start_Clip(step))
	{
		return false;
	}

	/* 서 있거나 달리더라도 발사 클립이 끝날 때까지 몸체 자세를 결정한다. 종료 후 Update_WaterGunCast가
	   이동 애니메이션에 제어를 돌려준다. */
	m_bWaterGunCastActive = true;
	m_PendingWaterGunSounds.clear();

	// 판단 1. m_PendingWaterGunSounds에 넣을 값은 WATER_GUN_SOUND_NOTIFIES의 각 항목에서 가져온다.
	for (const WATER_GUN_SOUND_NOTIFY& notify : WATER_GUN_SOUND_NOTIFIES)
	{
		if (notify.attack == attack)
		{
			m_PendingWaterGunSounds.emplace_back(notify.delaySeconds, notify.event);
		}
	}

	// GADGET.loa의 물폭탄(att_5)과 물지뢰(att_6)에는 원본 파티클이 없다.
	if (attack > 4u)
	{
		return true;
	}

	EFFECT_SPAWN_DESC desc;
	desc.strEffectAssetId = WATER_GUN_EFFECT_PREFIX + to_string(attack) + WATER_GUN_EFFECT_SUFFIX;
	desc.pOwner = static_pointer_cast<CCharacter>(shared_from_this());
	desc.strOccurrenceId = "watergun.fire:" + to_string(attack) + ":" + to_string(++m_iWaterGunCastSequence);
	string status;
	const bool_t spawned = CEffectPresentationService::Spawn(desc, status);

	Write_WaterGunDiagnostic(
		"kind=fire attack=" + to_string(attack) + " spawned=" + to_string(spawned ? 1 : 0) +
		(spawned ? string() : " reason=" + status));

	return spawned;
}

// 직접 호출 · CClientReplication::Apply_PlayerSnapshot(ClientReplication.cpp)
void CCharacter::Apply_NetworkWaterGunCast(const uint32_t skillId, const uint32_t castTick, const uint32_t serverTick)
{
	// 판단 1. m_iWaterGunCastTickSeen 갱신에 필요한 skillId의 조건을 먼저 확인한다. 0u == skillId || 0u == castTick ||
	// castTick == m_iWaterGunCastTickSeen인 경우에는 이 호출을 끝낸다.
	if (0u == skillId || 0u == castTick || castTick == m_iWaterGunCastTickSeen)
	{
		return;
	}

	m_iWaterGunCastTickSeen = castTick;

	const LostArk::Shared::MAHARAKA_WATERGUN_SKILL* const skill = LostArk::Shared::Find_MaharakaWaterGunSkill(skillId);

	/* 늦은 합류나 스냅샷 재전송으로 도착한 시전이 자체 동작 시간을 넘겼으면 이미 끝난
	   발사이므로 다시 재생하지 않는다. */
	if (nullptr == skill || 0u == skill->iAttackClip ||
		static_cast<int32_t>(serverTick - castTick) >
			static_cast<int32_t>(LostArk::Shared::Get_MaharakaWaterGunTicks(skill->iActionMs)))
	{
		return;
	}

	(void)Play_WaterGunAttack(skill->iAttackClip);
}

// 호출 위치 · CCharacter::Apply_MarioPresentation
// m_pSpec가 null인 경우 이 단계에서 반환한다. 입력 isVisible를 Set_PartVisible에 전달한다.
void CCharacter::Set_WeaponPartsVisible(const bool_t isVisible)
{
	// 판단 1. m_pSpec의 멤버 iNumWeapons에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pSpec)
	{
		return;
	}

	for (uint32_t index = 0u; index < m_pSpec->iNumWeapons; ++index)
	{
		Set_PartVisible(m_pSpec->pWeapons[index].pPartTag, isVisible);
	}
}

// 직접 호출 · CEquipmentPresentationService::Apply_Preview(EquipmentPresentationService.cpp)
// m_pSpec가 null인 경우 또는 m_pBodyModel가 null인 경우 false를 반환한다. StagedStances의 내용을 m_EquipmentPreviewPartStances로 이동해 보관한다. 입력 occupiedSlotsMask를 Apply_DefaultEquipmentVisibility에 전달한다.
bool_t CCharacter::Apply_EquipmentPreview(
	const vector<EQUIPMENT_PREVIEW_PART_DESC>& parts, const uint32_t occupiedSlotsMask, string& outError)
{
	// 판단 1. m_pSpec의 멤버 iNumEquipment에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pSpec || nullptr == m_pBodyModel)
	{
		outError = "Equipment preview target is not initialized.";
		return false;
	}

	if (0u != (occupiedSlotsMask & ~EQUIPMENT_PRESENTATION_SLOT_MASK_ALL))
	{
		outError = "Equipment preview occupied-slot mask is invalid.";
		return false;
	}

	for (uint32_t index = 0u; index < m_pSpec->iNumEquipment; ++index)
	{
		if (!Is_ValidEquipmentPresentationPart(m_pSpec->pEquipment[index], m_pSpec->eCharacterClass))
		{
			outError = "Default equipment has an invalid presentation slot or stance.";
			return false;
		}
	}

	PART_OBJECT_MAP StagedParts;
	vector<pair<wstring_t, LostArk::Shared::PLAYER_STANCE_ID>> StagedStances;
	StagedStances.reserve(parts.size());

	for (const EQUIPMENT_PREVIEW_PART_DESC& part : parts)
	{
		// 판단 2. part.socketYawDegrees가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!Is_RuntimePartId(part.runtimePartId) || part.modelPrototypeTag.empty() ||
			!isfinite(part.socketYawDegrees) || abs(part.socketYawDegrees) > 360.f ||
			part.requiredStance >= LostArk::Shared::PLAYER_STANCE_ID::END ||
			(part.isSocketed != !part.socketBoneId.empty()))
		{
			outError = "Equipment preview part descriptor is invalid: " + part.runtimePartId;
			return false;
		}

		const wstring_t partTag = wstring_t(EQUIPMENT_PREVIEW_PART_PREFIX) + Widen_RuntimePartId(part.runtimePartId);

		if (StagedParts.contains(partTag))
		{
			outError = "Equipment preview part ID is duplicated: " + part.runtimePartId;
			return false;
		}

		CPart_Equipment::PART_EQUIPMENT_DESC equipmentDesc{};
		equipmentDesc.pParentMatrix = &m_PresentationRootMatrix;
		equipmentDesc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
		equipmentDesc.strModelTag = part.modelPrototypeTag;
		equipmentDesc.strShaderTag = part.isSocketed ? m_pSpec->pWeaponShaderTag : m_pSpec->pShaderTag;
		equipmentDesc.iHiddenMeshMask = part.hiddenMeshMask;
		equipmentDesc.isWeaponPart = part.isWeaponPart;
		equipmentDesc.isIdentityPart =
			!part.isWeaponPart && part.requiredStance != LostArk::Shared::PLAYER_STANCE_ID::NONE;
		equipmentDesc.pSkeletonModel = m_pBodyModel;
		equipmentDesc.pSocketBoneName = part.isSocketed ? part.socketBoneId.c_str() : nullptr;
		equipmentDesc.fSocketYawDegrees = part.socketYawDegrees;
		equipmentDesc.pEmissiveOverride = &m_ActionEmissiveOverride;

		shared_ptr<CPartObject> stagedPart;

		if (FAILED(
				__super::Clone_PartObject(
					m_iPrototypeLevelIndex,
					TEXT("Prototype_GameObject_Part_Equipment"),
					&equipmentDesc,
					stagedPart)))
		{
			outError = "Equipment preview part clone failed: " + part.runtimePartId;
			return false;
		}

		auto equipmentPart = dynamic_pointer_cast<CPart_Equipment>(stagedPart);

		// 판단 3. equipmentPart의 멤버 Set_Visible에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
		if (nullptr == equipmentPart)
		{
			outError = "Equipment preview prototype has the wrong type.";
			return false;
		}

		equipmentPart->Set_Visible(
			LostArk::Shared::PLAYER_STANCE_ID::NONE == part.requiredStance || part.requiredStance == m_eStance);
		StagedParts.emplace(partTag, move(stagedPart));
		StagedStances.emplace_back(partTag, part.requiredStance);
	}

	if (FAILED(__super::Replace_PartObjectGroup(EQUIPMENT_PREVIEW_PART_PREFIX, move(StagedParts))))
	{
		outError = "Equipment preview group commit failed.";
		return false;
	}

	m_EquipmentPreviewPartStances = move(StagedStances);
	m_isEquipmentPreviewActive = true;
	m_iEquipmentPreviewOccupiedSlotsMask = occupiedSlotsMask;
	Apply_DefaultEquipmentVisibility(occupiedSlotsMask);
	outError.clear();

	return true;
}

// m_EquipmentPreviewPartStances를 비우고 m_iEquipmentPreviewOccupiedSlotsMask 값을 0u로 되돌린다.
bool_t CCharacter::Reset_EquipmentPreview(string& outError)
{
	PART_OBJECT_MAP EmptyParts;

	if (FAILED(__super::Replace_PartObjectGroup(EQUIPMENT_PREVIEW_PART_PREFIX, move(EmptyParts))))
	{
		outError = "Equipment preview reset commit failed.";
		return false;
	}

	m_EquipmentPreviewPartStances.clear();
	m_isEquipmentPreviewActive = false;
	m_iEquipmentPreviewOccupiedSlotsMask = 0u;
	Restore_DefaultEquipmentVisibility();
	outError.clear();

	return true;
}

// 직접 호출 · CCustomizingView::Apply_SurfaceColor(CustomizingView.cpp)
bool_t CCharacter::Set_DyeColor(const DYE_SURFACE eSurface, const float4_t& vColor, const float4_t& vTwoTone)
{
	// 판단 1. m_pBodyModel의 멤버 Override_SourceCharacterConstants에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pBodyModel || eSurface >= DYE_SURFACE::END)
	{
		return false;
	}

	/* 홍채 재질을 고를 때와 같은 방식으로, 표면마다 모든 직업 모델에 통하는 고유
	재질 이름 조각 하나를 사용한다. 다른 표면의 재질과 겹치지 않아야 한다. */
	static constexpr const char_t* SURFACE_FRAGMENT[] = {"_hair", "_eye_", "_face"};
	const char_t* const pFragment = SURFACE_FRAGMENT[ETOI(eSurface)];

	/* 머리카락은 영역 마스크를 통해 염색한다. 피부와 눈은 원본
	게임처럼 각각의 diffuse에 색을 곱한다. 두 재질에는 염색
	마스크가 없으므로 강제로 사용하면 질감이 사라진다. */
	const bool_t isTintSurface = DYE_SURFACE::HAIR != eSurface;
	const float4_t vApplied = vColor.w < 0.f ? float4_t(1.f, 1.f, 1.f, 1.f) : vColor;

	bool_t isNativeHairApplied = false;

	if (!isTintSurface)
	{
		static constexpr const char_t* HAIR_COLOR_PARAMETERS[] = {
			"var_base_haircolor_base_ui",
			"var_base_hairtwotonecolor_ui"};

		if (vColor.w >= 0.f)
		{
			isNativeHairApplied |= Set_FaceMaterialParameter(HAIR_COLOR_PARAMETERS[0], vColor);
			isNativeHairApplied |= Set_FaceMaterialParameter(HAIR_COLOR_PARAMETERS[1], vTwoTone);
		}
		else if (Prepare_NativeMaterials())
		{
			/* 이 몸체의 원본 머리카락 색만 복구한다. 원본 재질 덮어쓰기를
			전부 지우면 같은 모델의 얼굴·눈·화장 선택도 사라진다. */
			const CHARACTER_ACTOR_ENTRY* const actor = CActorCatalog::Find_Character(m_eCharacterClass);

			// 판단 2. actor의 참조를 얻은 경우에만 멤버 modelMaterialParameters에 접근한다.
			if (nullptr != actor)
			{
				const auto source = actor->modelMaterialParameters.find(actor->bodyModel);

				// 판단 2-1. source가 actor->modelMaterialParameters의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
				if (source != actor->modelMaterialParameters.end())
				{
					for (CHARACTER_MATERIAL_PARAMETERS& material : m_NativeMaterials)
					{
						auto authored = source->second.begin();

						for (; authored != source->second.end(); ++authored)
						{
							if (authored->materialName == material.materialName && authored->family == material.family)
							{
								break;
							}
						}

						// 판단 2-1-1. source->second의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
						if (authored == source->second.end())
						{
							continue;
						}

						auto values = material.values;
						bool_t hasHairColor = false;

						for (const char_t* name : HAIR_COLOR_PARAMETERS)
						{
							const auto original = authored->values.find(name);

							if (original == authored->values.end())
							{
								continue;
							}

							values[name] = original->second;
							hasHairColor = true;
						}

						if (!hasHairColor)
						{
							continue;
						}

						Engine::MODEL_SOURCE_CHARACTER_PARAMETERS packed{};

						if (SourceCharacterMaterial::Configure(material.family, values, packed) &&
							0u !=
								m_pBodyModel->Override_SourceCharacterConstants(material.materialName.c_str(), packed))
						{
							material.values = move(values);
							isNativeHairApplied = true;
						}
					}
				}
			}
		}
	}

	uint32_t iMatched = 0u;

	if (isTintSurface)
	{
		iMatched = m_pBodyModel->Override_MaterialDiffuseTint(pFragment, vApplied);
	}
	else if (vColor.w < 0.f)
	{
		/* 이 모델의 복구는 원래 색을 한꺼번에 되돌린다. 다른 표면은
		다음 선택 때 각 담당 코드가 다시 적용한다. */
		m_pBodyModel->Clear_MaterialDyeColorOverrides();
		iMatched = 1u;
	}
	else
	{
		iMatched = m_pBodyModel->Override_MaterialDyeColor(pFragment, vColor, vTwoTone);
	}

	/* 머리카락은 독립 파츠로 착용하므로 몸체와 해당 파츠에 모두 반영한다. */
	if (DYE_SURFACE::HAIR == eSurface)
	{
		for (const auto& [partTag, requiredStance] : m_EquipmentPreviewPartStances)
		{
			(void)requiredStance;

			auto pPart = dynamic_cast<CPart_Equipment*>(__super::Find_PartObject(partTag.c_str()));

			// 판단 3. pPart의 멤버 Get_Model에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (nullptr == pPart)
			{
				continue;
			}

			const shared_ptr<CModel> pModel = pPart->Get_Model();

			if (nullptr == pModel)
			{
				continue;
			}

			if (vColor.w < 0.f)
			{
				pModel->Clear_MaterialDyeColorOverrides();
			}
			else
			{
				iMatched += pModel->Override_MaterialDyeColor(pFragment, vColor, vTwoTone);
			}
		}
	}

	OutputDebugStringA(("[Dye] fragment " + string(pFragment) + " -> " + to_string(iMatched) + " material(s)" +
						(isTintSurface ? " (tint)" : " (dye)") + (isNativeHairApplied ? " + native hair" : "") + "\n")
						   .c_str());

	return 0u != iMatched || isNativeHairApplied;
}

// 직접 호출 · CLevel_CharacterSelect::Close_Customizing(Level_CharacterSelect.cpp)
void CCharacter::Set_CreationPreviewActive(const bool_t isActive)
{
	if (nullptr == m_pSpec)
	{
		return;
	}

	/* 표시 플래그를 먼저 바꾼 뒤 대기
	자세를 다시

	선택해 생성 화면 진입·종료에 맞는 클립을
	쓴다. 화면은 매 프레임 이 함수를
	호출하므로 매번 자세를

	교체하면 방금 선택한 동작이 한 프레임 뒤
	사라진다. 직업이 바뀌어 새 모델이 기본
	전투 대기로 시작할 때에는 그 클립만
	생성 자세로 바꾸고 사용자가 고른 동작은
	계속 재생한다. */
	const bool_t wasActive = m_isCreationPreviewActive;

	m_isCreationPreviewActive = isActive;

	if (wasActive != isActive)
	{
		Set_Animation(CHARACTER_ANIM::IDLE, true);
	}
	else if (isActive && nullptr != m_pBodyModel)
	{
		const char_t* pPlaying = m_pBodyModel->Get_AnimationName(m_pBodyModel->Get_CurrentAnimIndex());
		const char_t* pLocomotionIdle = Resolve_LocomotionClip(CHARACTER_ANIM::IDLE);

		if (nullptr != pPlaying && nullptr != pLocomotionIdle && 0 == strcmp(pPlaying, pLocomotionIdle))
		{
			Set_Animation(CHARACTER_ANIM::IDLE, true);
		}
	}

	/* 무기는 별도 파츠 목록이므로 일반 장비 표시 규칙과
	별도로 다시 표시한다. */
	Set_WeaponPartsVisible(!isActive);

	if (!isActive)
	{
		/* 미리보기 시작 때 착용하던 아바타를 복구한다. 숨김을 풀면 기본·아바타
		표시 규칙을 함께 다시 계산한다. 착용한 아바타가 없었던 경우에만
		기본 파츠를 따로 복구한다. */
		if (m_isCreationPreviewAvatarHeadRestored)
		{
			Set_AvatarPartVisible(EQUIPMENT_SLOT_KIND::AVATAR_HEAD, true);
		}

		if (m_isCreationPreviewAvatarArmorRestored)
		{
			Set_AvatarPartVisible(EQUIPMENT_SLOT_KIND::AVATAR_ARMOR, true);
		}

		m_isCreationPreviewAvatarHeadRestored = false;
		m_isCreationPreviewAvatarArmorRestored = false;

		if (m_isEquipmentPreviewActive)
		{
			Apply_DefaultEquipmentVisibility(m_iEquipmentPreviewOccupiedSlotsMask);
		}
		else
		{
			Restore_DefaultEquipmentVisibility();
		}

		return;
	}

	/* 모코코 의상 같은 아바타는 생성 화면에서 보여
	줄 직업 기본 의상을 가린다. 아바타를 실제
	해제하면 아래의 기본 파츠가 다시 보인다. */
	if (Is_AvatarPartVisible(EQUIPMENT_SLOT_KIND::AVATAR_HEAD))
	{
		m_isCreationPreviewAvatarHeadRestored = true;
		Set_AvatarPartVisible(EQUIPMENT_SLOT_KIND::AVATAR_HEAD, false);
	}

	if (Is_AvatarPartVisible(EQUIPMENT_SLOT_KIND::AVATAR_ARMOR))
	{
		m_isCreationPreviewAvatarArmorRestored = true;
		Set_AvatarPartVisible(EQUIPMENT_SLOT_KIND::AVATAR_ARMOR, false);
	}

	/* 투구는 HEAD 슬롯의 기본 파츠다. 아바타를 해제하면 다시 보이므로 마지막에 숨긴다. */
	for (uint32_t index = 0u; index < m_pSpec->iNumEquipment; ++index)
	{
		const EQUIPMENT_PART_SPEC& equipment = m_pSpec->pEquipment[index];

		// 판단 1. EQUIPMENT_PRESENTATION_SLOT::HEAD 상태에 들어온 경우의 동작은 Set_PartVisible 호출로 처리한다.
		if (EQUIPMENT_PRESENTATION_SLOT::HEAD == equipment.ePresentationSlot)
		{
			Set_PartVisible(equipment.pPartTag, false);
		}
	}
}

void CCharacter::Load_FaceSliders()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Character.FaceSliders.Admit");
	if (nullptr == m_pSpec || nullptr == m_pSpec->pFaceSliderRace || nullptr == m_pBodyModel)
	{
		return;
	}

	string error;
	bool loaded = false;

	// 판단 1. LostArk::Shared::Is_Supported_Playable_Character_Class(m_pSpec->eCharacterClass)에 따라 실행 대상이
	// 갈린다. 이 조건이면 Get_PreparedPresentation 호출로 진행하고 반대쪽은 Load 호출을 수행한다.
	if (LostArk::Shared::Is_Supported_Playable_Character_Class(m_pSpec->eCharacterClass))
	{
		const auto prepared =
			CLoading_Character::Get_PreparedPresentation(m_iPrototypeLevelIndex, m_pSpec->eCharacterClass);

		if (prepared)
		{
			loaded = prepared->HasFaceSliders;
			m_FaceSliderDocument = prepared->FaceSliders;
			error = prepared->FaceSliderStatus;
		}
		else
		{
			error = "Face sliders were not prepared with the character models.";
		}
	}
	else
	{
		loaded = m_FaceSliderDocument.Load(m_pSpec->pFaceSliderRace, error);
	}

	if (!loaded)
	{
		OutputDebugStringA(("[Character] face sliders unavailable: " + error + "\n").c_str());
		return;
	}

	// 판단 2. Get_SliderCount 호출은 Initialize 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_FaceCustomize.Initialize(m_pBodyModel, m_FaceSliderDocument))
	{
		OutputDebugStringA("[Character] face sliders: no slider bone matched the body skeleton.\n");
		return;
	}

	/* 성공 여부도 기록해 원래 슬라이더가 없는 직업과 슬라이더 본 연결에
	실패한 직업을 구분한다. 두 경우는 화면만으로 구별하기 어렵다. */
	OutputDebugStringA(("[Character] face sliders ready for " + string(m_pSpec->pFaceSliderRace) + ": " +
						to_string(m_FaceCustomize.Get_SliderCount()) + " sliders\n")
						   .c_str());
}

// 호출 위치 · CCharacter::Apply_MazePresentation
// 태그로 장비 파트를 찾아 표시 요청을 반영한다. 미로·물총·광대 등 연출 상태에서 허용하지 않는 무기는 표시 요청이 와도 숨긴다.
void CCharacter::Set_PartVisible(const tchar_t* pPartTag, const bool_t isVisible)
{
	const auto pPart = dynamic_cast<CPart_Equipment*>(__super::Find_PartObject(pPartTag));

	// 판단 1. pPart의 참조를 얻은 경우에만 멤버 Set_Visible에 접근한다.
	if (nullptr != pPart)
	{
		bool_t allowed = isVisible;

		if (allowed && m_pSpec &&
			(m_bMazePresentation || m_bWaterGunPresentation ||
			 (m_pSpec == CCharacterCatalog::Find_ClownSpec() && !m_bMarioPresentation)))
		{
			for (uint32_t i = 0u; i < m_pSpec->iNumWeapons; ++i)
			{
				if (0 == wcscmp(pPartTag, m_pSpec->pWeapons[i].pPartTag))
				{
					allowed = false;
				}
			}
		}

		pPart->Set_Visible(allowed);
	}
}

// 호출 위치 · CCharacter::Apply_EquipmentPreview
void CCharacter::Apply_DefaultEquipmentVisibility(const uint32_t occupiedSlotsMask)
{
	// 판단 1. m_pSpec의 멤버 iNumEquipment에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pSpec)
	{
		return;
	}

	/* 독립 기본 머리카락 파츠가 있는 직업은 몸체에 구워진 머리카락을 숨긴다. 몸체
	머리카락이 기본인 직업은 HEAD 파츠가 실제 적용된 뒤에만 이를 교체한다. */
	if (auto pBody = dynamic_cast<CPart_Body*>(__super::Find_PartObject(TEXT("Part_00_Body"))))
	{
		pBody->Set_HiddenMeshes(ResolveBodyHiddenMeshMask(*m_pSpec, occupiedSlotsMask));
	}

	/* Set_AvatarPartVisible로 숨긴 아바타는 그려지지 않으며 아래의 기본 파츠도
	가리지 않는다. 여기서는 파츠가 있고 현재 표시 중일 때만 착용으로 센다. */
	bool_t hasAvatarHead = false;
	bool_t hasAvatarArmor = false;

	for (uint32_t index = 0u; index < m_pSpec->iNumEquipment; ++index)
	{
		if (EQUIPMENT_SLOT_KIND::AVATAR_HEAD == m_pSpec->pEquipment[index].eSlotKind)
		{
			hasAvatarHead = !m_isAvatarHeadHidden;
		}
		else if (EQUIPMENT_SLOT_KIND::AVATAR_ARMOR == m_pSpec->pEquipment[index].eSlotKind)
		{
			hasAvatarArmor = !m_isAvatarArmorHidden;
		}
	}

	for (uint32_t index = 0u; index < m_pSpec->iNumEquipment; ++index)
	{
		const EQUIPMENT_PART_SPEC& equipment = m_pSpec->pEquipment[index];
		bool_t isVisible = !equipment.isHidden;

		if (EQUIPMENT_SLOT_KIND::DEFAULT_HELMET == equipment.eSlotKind && hasAvatarHead)
		{
			isVisible = false;
		}
		else if (EQUIPMENT_SLOT_KIND::DEFAULT == equipment.eSlotKind && hasAvatarArmor)
		{
			isVisible = false;
		}
		else if (EQUIPMENT_SLOT_KIND::AVATAR_HEAD == equipment.eSlotKind && m_isAvatarHeadHidden)
		{
			isVisible = false;
		}
		else if (EQUIPMENT_SLOT_KIND::AVATAR_ARMOR == equipment.eSlotKind && m_isAvatarArmorHidden)
		{
			isVisible = false;
		}

		if (LostArk::Shared::PLAYER_STANCE_ID::NONE != equipment.eRequiredStance &&
			equipment.eRequiredStance != m_eStance)
		{
			isVisible = false;
		}

		if (0u != (occupiedSlotsMask & EquipmentPresentationSlotMask(equipment.ePresentationSlot)))
		{
			isVisible = false;
		}

		/* 생성 화면은 머리 모양을 고를 수 있게 기본 투구를
		숨긴다. Set_CreationPreviewActive
		직후뿐 아니라 의상 변경으로 표시 규칙을 다시 계산할 때도
		빈 머리 슬롯의 투구가 되살아나지 않게 한다. */
		if (m_isCreationPreviewActive && EQUIPMENT_PRESENTATION_SLOT::HEAD == equipment.ePresentationSlot)
		{
			isVisible = false;
		}

		Set_PartVisible(equipment.pPartTag, isVisible);
	}

	const bool_t isDefaultWeaponReplaced =
		0u != (occupiedSlotsMask & EquipmentPresentationSlotMask(EQUIPMENT_PRESENTATION_SLOT::WEAPON));

	for (uint32_t index = 0u; index < m_pSpec->iNumWeapons; ++index)
	{
		const WEAPON_PART_SPEC& weapon = m_pSpec->pWeapons[index];

		Set_PartVisible(
			weapon.pPartTag,
			!isDefaultWeaponReplaced && 0u == m_iVehicleId &&
				(LostArk::Shared::PLAYER_STANCE_ID::NONE == weapon.eRequiredStance ||
				 weapon.eRequiredStance == m_eStance));
	}
}

// Apply_DefaultEquipmentVisibility에 0u를 인자로 전달한다.
void CCharacter::Restore_DefaultEquipmentVisibility()
{
	Apply_DefaultEquipmentVisibility(0u);
}

// 미리보기 장비별 요구 스탠스를 현재 캐릭터 상태와 비교해 스탠스 제한이 없거나 일치하는 파트만 표시한다.
void CCharacter::Sync_EquipmentPreviewStanceVisibility()
{
	// 판단 1. m_EquipmentPreviewPartStances에는 개별 적용 대상이 들어 있다. Set_PartVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const auto& [partTag, requiredStance] : m_EquipmentPreviewPartStances)
	{
		Set_PartVisible(
			partTag.c_str(),
			LostArk::Shared::PLAYER_STANCE_ID::NONE == requiredStance || requiredStance == m_eStance);
	}
}

// 호출 위치 · CCharacter::Update_Animation
void CCharacter::Update_WaterGunCast(const f32_t fTimeDelta)
{
	for (auto& pending : m_PendingWaterGunSounds)
	{
		pending.first -= fTimeDelta;
	}

	for (const auto& pending : m_PendingWaterGunSounds)
	{
		if (pending.first > 0.f)
		{
			continue;
		}

		const uint32_t variant = 1u + static_cast<uint32_t>(rand()) % WATER_GUN_SOUND_VARIANTS;

		Play_CombatSound(
			CRuntimeAssetRoot::Resolve(
				string(WATER_GUN_SOUND_ROOT) + pending.second + ".variant0" + to_string(variant) + ".wav")
				.wstring(),
			1.f);
	}

	// 판단 1. m_PendingWaterGunSounds에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = m_PendingWaterGunSounds.begin(); it != m_PendingWaterGunSounds.end();)
	{
		if (it->first <= 0.f)
		{
			it = m_PendingWaterGunSounds.erase(it);
		}
		else
		{
			++it;
		}
	}

	if (!m_bWaterGunCastActive)
	{
		return;
	}

	/* 다른 상태가 몸체 애니메이션을 결정하기 시작하면 물총 발사 클립이 제어를 넘긴다. */
	if (!m_bWaterGunPresentation || Is_PlayingSkill() ||
		LostArk::Shared::PLAYER_ACTION_STATE::NONE != m_eNetworkAction || KNOCKDOWN_STEP::NONE != m_eKnockdownStep)
	{
		m_bWaterGunCastActive = false;
		return;
	}

	if (!Is_ClipFinished())
	{
		return;
	}

	m_bWaterGunCastActive = false;
	Set_Animation(m_isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
}

/* 플레이어 얼굴이 사용하는 원본 머리 재질이다. 피부·화장·데칼 변수가 여기에 선언되어
있다. Data/Actors/CharacterCatalog.json 참조. */
static constexpr const char_t* FACE_MATERIAL_FAMILY = "source.character.classic-head.v1";

bool_t CCharacter::Set_FaceIrisTexture(const string& strTextureAssetId)
{
	// 판단 1. m_pBodyModel의 멤버 Override_MaterialTexture에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBodyModel)
	{
		return false;
	}

	/* 홍채 검색에는 "_eye_"를 사용한다. "eye"만 쓰면 주변광 차폐용
	pc_*_eyeao_mi와 속눈썹 pc_ft_eyelashes_mi까지 선택된다. 실제 눈 재질
	pc_<race>_eye_mi와 pc_sp_av_eye_05_mi는 모두 "_eye_"를
	포함한다. */
	static constexpr const char_t* EYE_MATERIAL_FRAGMENT = "_eye_";

	if (strTextureAssetId.empty())
	{
		m_pBodyModel->Override_MaterialTexture(EYE_MATERIAL_FRAGMENT, aiTextureType_DIFFUSE, 0, nullptr);
		return true;
	}

	ComPtr<ID3D11ShaderResourceView>& pTexture = m_FaceIrisTextures[strTextureAssetId];

	if (nullptr == pTexture)
	{
		const filesystem::path path = CRuntimeAssetRoot::Resolve(strTextureAssetId);

		if (path.empty() || !filesystem::exists(path))
		{
			OutputDebugStringA(("[FaceIris] no file for " + strTextureAssetId + "\n").c_str());
			m_FaceIrisTextures.erase(strTextureAssetId);
			return false;
		}

		/* 홍채는 색상 슬롯이므로 교체할 CMaterial의 원본 diffuse와
		같은 sRGB로 해석한다. 그래야 교체 전과 같은 기준으로
		눈에 조명이 적용된다. */
		if (FAILED(
				DirectX::CreateDDSTextureFromFileEx(
					m_pDevice.Get(),
					path.c_str(),
					0,
					D3D11_USAGE_DEFAULT,
					D3D11_BIND_SHADER_RESOURCE,
					0,
					0,
					DirectX::DDS_LOADER_FORCE_SRGB,
					nullptr,
					&pTexture)))
		{
			OutputDebugStringA(("[FaceIris] DDS decode failed for " + strTextureAssetId + "\n").c_str());
			m_FaceIrisTextures.erase(strTextureAssetId);
			return false;
		}
	}

	const uint32_t iMatched =
		m_pBodyModel->Override_MaterialTexture(EYE_MATERIAL_FRAGMENT, aiTextureType_DIFFUSE, 0, pTexture);

	return 0u != iMatched;
}

// 직접 호출 · CCustomizingView::Apply_Appearance(CustomizingView.cpp)
bool_t CCharacter::Set_HairTwoTone(const f32_t fStrength, const f32_t fRange)
{
	// 판단 1. m_pBodyModel의 멤버 Override_MaterialDyeTwoTone에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == m_pBodyModel)
	{
		return false;
	}

	static constexpr const char_t* HAIR_FRAGMENT = "_hair";

	/* 원본 셰이더는 이 값을 혼합 색에 곱한다. 모발의 적용 범위는
	별도의 A/B 매개변수이므로 기존 단일 범위 슬라이더로 대체하지 않는다. */
	const f32_t nativeStrength = isfinite(fStrength) ? clamp(fStrength, 0.f, 1.f) : 0.f;
	const bool_t isNativeHairApplied = Set_FaceMaterialParameter(
		"var_base_hairtwotone_bool_ui",
		float4_t(nativeStrength, nativeStrength, nativeStrength, nativeStrength));
	uint32_t iMatched = m_pBodyModel->Override_MaterialDyeTwoTone(HAIR_FRAGMENT, fStrength, fRange);

	for (const auto& [partTag, requiredStance] : m_EquipmentPreviewPartStances)
	{
		(void)requiredStance;

		auto pPart = dynamic_cast<CPart_Equipment*>(__super::Find_PartObject(partTag.c_str()));

		if (nullptr == pPart)
		{
			continue;
		}

		const shared_ptr<CModel> pModel = pPart->Get_Model();

		// 판단 2. pModel의 참조를 얻은 경우에만 멤버 Override_MaterialDyeTwoTone에 접근한다.
		if (nullptr != pModel)
		{
			iMatched += pModel->Override_MaterialDyeTwoTone(HAIR_FRAGMENT, fStrength, fRange);
		}
	}

	return 0u != iMatched || isNativeHairApplied;
}

bool_t CCharacter::Set_FaceMaterialParameter(const string& strName, const float4_t& vValue)
{
	if (!Prepare_NativeMaterials())
	{
		return false;
	}

	/* 이름이 일치하는 모든 재질에 값을 적용한다. 피부색은
	얼굴과 신체 각 파츠에 선언되어 한 번의 선택으로 전신에
	적용된다. 화장색은 머리에만 선언돼 얼굴에만 반영된다. */
	uint32_t iApplied = 0u;

	for (CHARACTER_MATERIAL_PARAMETERS& material : m_NativeMaterials)
	{
		const auto found = material.values.find(strName);

		// 판단 1. material.values의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (found == material.values.end())
		{
			continue;
		}

		const array<f32_t, 4> previous = found->second;
		found->second = {vValue.x, vValue.y, vValue.z, vValue.w};
		Engine::MODEL_SOURCE_CHARACTER_PARAMETERS packed{};

		if (!SourceCharacterMaterial::Configure(material.family, material.values, packed) ||
			0u == m_pBodyModel->Override_SourceCharacterConstants(material.materialName.c_str(), packed))
		{
			/* 일부 매개변수만 바꾸지 않도록 이 재질이 현재 보여 주는 값을 그대로 유지한다. */
			found->second = previous;
			continue;
		}

		++iApplied;
	}

	if (0u == iApplied)
	{
		OutputDebugStringA(("[FaceMaterial] no native material states " + strName + "\n").c_str());
	}

	return 0u != iApplied;
}

bool_t CCharacter::Try_Get_FaceMaterialParameter(const string& strName, float4_t& outValue)
{
	if (!Prepare_NativeMaterials())
	{
		return false;
	}

	// 판단 1. m_NativeMaterials의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const CHARACTER_MATERIAL_PARAMETERS& material : m_NativeMaterials)
	{
		const auto found = material.values.find(strName);

		// 판단 1-1. material.values의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (found == material.values.end())
		{
			continue;
		}

		outValue = float4_t(found->second[0], found->second[1], found->second[2], found->second[3]);
		return true;
	}

	return false;
}

// 직접 호출 · CCustomizingView::Apply_Appearance(CustomizingView.cpp)
bool_t CCharacter::Set_FaceStampTexture(const FACE_STAMP eStamp, const string& strTextureAssetId)
{
	if (!Prepare_NativeMaterials() || m_strFaceMaterialName.empty())
	{
		return false;
	}

	const uint32_t iRegister = static_cast<uint32_t>(eStamp);

	// 판단 1. 빈 텍스처 ID는 새 파일을 읽을 요청과 구별한다. 실제 자산이 지정된 경우에만 경로와 DDS 로드 결과를 확인한다.
	if (strTextureAssetId.empty())
	{
		return 0u != m_pBodyModel->Override_SourceCharacterTexture(m_strFaceMaterialName.c_str(), iRegister, nullptr);
	}

	ComPtr<ID3D11ShaderResourceView>& pTexture = m_FaceIrisTextures[strTextureAssetId];

	if (nullptr == pTexture)
	{
		const filesystem::path path = CRuntimeAssetRoot::Resolve(strTextureAssetId);

		if (path.empty() || !filesystem::exists(path))
		{
			OutputDebugStringA(("[FaceMaterial] no file for " + strTextureAssetId + "\n").c_str());
			m_FaceIrisTextures.erase(strTextureAssetId);
			return false;
		}

		/* 화장 무늬는 색 텍스처이므로 해당 레지스터의 원래 투명 Null
		텍스처와 같은 sRGB로 읽는다. 얼굴과 화장에 조명이 일관되게
		적용되어야 한다. */
		if (FAILED(
				DirectX::CreateDDSTextureFromFileEx(
					m_pDevice.Get(),
					path.c_str(),
					0,
					D3D11_USAGE_DEFAULT,
					D3D11_BIND_SHADER_RESOURCE,
					0,
					0,
					DirectX::DDS_LOADER_FORCE_SRGB,
					nullptr,
					&pTexture)))
		{
			OutputDebugStringA(("[FaceMaterial] DDS decode failed for " + strTextureAssetId + "\n").c_str());
			m_FaceIrisTextures.erase(strTextureAssetId);
			return false;
		}
	}

	return 0u != m_pBodyModel->Override_SourceCharacterTexture(m_strFaceMaterialName.c_str(), iRegister, pTexture);
}

void CCharacter::Reset_FaceMaterial()
{
	// 판단 1. m_pBodyModel의 참조를 얻은 경우에만 멤버 Clear_SourceCharacterOverrides에 접근한다.
	if (nullptr != m_pBodyModel)
	{
		m_pBodyModel->Clear_SourceCharacterOverrides();
	}

	m_NativeMaterials.clear();
	m_strFaceMaterialName.clear();
	m_hasPreparedNativeMaterials = false;
}

bool_t CCharacter::Prepare_NativeMaterials()
{
	if (m_hasPreparedNativeMaterials)
	{
		return !m_NativeMaterials.empty();
	}

	if (nullptr == m_pBodyModel)
	{
		return false;
	}

	m_hasPreparedNativeMaterials = true;

	const CHARACTER_ACTOR_ENTRY* pActor = CActorCatalog::Find_Character(m_eCharacterClass);

	// 판단 1. pActor의 멤버 modelMaterialParameters에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pActor)
	{
		return false;
	}

	const auto found = pActor->modelMaterialParameters.find(pActor->bodyModel);

	// 판단 2. pActor->modelMaterialParameters의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == pActor->modelMaterialParameters.end())
	{
		return false;
	}

	m_NativeMaterials = found->second;

	for (const CHARACTER_MATERIAL_PARAMETERS& material : m_NativeMaterials)
	{
		if (material.family != FACE_MATERIAL_FAMILY)
		{
			continue;
		}

		m_strFaceMaterialName = material.materialName;
		break;
	}

	return !m_NativeMaterials.empty();
}

void CCharacter::Load_FaceMorphs()
{
	// Engine::CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "Character.FaceMorph.Admit");
	if (nullptr == m_pSpec || nullptr == m_pSpec->pAssetName || nullptr == m_pBodyModel)
	{
		return;
	}

	if (LostArk::Shared::Is_Supported_Playable_Character_Class(m_pSpec->eCharacterClass))
	{
		if (const auto prepared =
				CLoading_Character::Get_PreparedPresentation(m_iPrototypeLevelIndex, m_pSpec->eCharacterClass))
		{
			m_FaceMorph =
				prepared->FaceMorphs; // 가중치는 캐릭터 인스턴스별로 저장한다. 변경되지 않는 타깃 배열은 공유한다.
		}

		return;
	}

	const string strClassId = m_pSpec->pAssetName;
	const filesystem::path FaceMorphsPath =
		CRuntimeAssetRoot::Resolve("Character/" + strClassId + "/FaceMorphs/" + strClassId + ".facemorphs");
	const filesystem::path FaceMorphMapPath =
		CRuntimeAssetRoot::Resolve("Character/" + strClassId + "/FaceMorphs/" + strClassId + ".facemorphmap");

	if (FaceMorphsPath.empty() || FaceMorphMapPath.empty() || !filesystem::exists(FaceMorphsPath) ||
		!filesystem::exists(FaceMorphMapPath))
	{
		/* 창술사는 전용 얼굴 모델을 로드하지 않고 건슬링어·슬레이어는
		변환한 원본 데이터가 없다. 얼굴 슬라이더용 종족이 없는 직업처럼
		이 기능을 생략한다. */
		return;
	}

	// 판단 1. Get_MorphCount 호출은 Initialize 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (!m_FaceMorph.Initialize(m_pBodyModel, FaceMorphsPath, FaceMorphMapPath))
	{
		OutputDebugStringA(("[Character] face morphs failed for " + strClassId + "\n").c_str());
		return;
	}

	OutputDebugStringA(("[Character] face morphs ready for " + strClassId + ": " +
						to_string(m_FaceMorph.Get_MorphCount()) + " morphs\n")
						   .c_str());
}

NS_END
