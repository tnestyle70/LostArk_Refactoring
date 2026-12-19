#include "Character_Internal.h"

NS_BEGIN(Client)

using namespace CharacterDetail;

// 직접 호출 · CClientReplication::Apply_PlayerSnapshot(ClientReplication.cpp)
void CCharacter::Apply_NetworkVehicle(const uint32_t vehicleId)
{
	static const wstring_t VEHICLE_PART_TAG = TEXT("Part_Vehicle");
#ifdef _DEBUG
	// 판단 1. 서버 상태가 바뀌면 이전 실패 기록의 적용이 끝난다. 같은 스냅샷이 반복되는 동안은 리소스 I/O를 재시도하지 않는다.
	if (vehicleId != m_iRejectedVehicleId)
	{
		m_iRejectedVehicleId = 0u;
	}
#endif
	if (vehicleId == m_iVehicleId || (0u != vehicleId && vehicleId == m_iRejectedVehicleId))
	{
		return;
	}

	PART_OBJECT_MAP candidates;
	shared_ptr<CPart_Vehicle> pPart;

	if (0u != vehicleId)
	{
		const VEHICLE_ACTOR_ENTRY* pVehicle = CActorCatalog::Find_Vehicle(vehicleId);

		if (nullptr == pVehicle || nullptr == pVehicle->Find_Rider(m_eCharacterClass))
		{
			return Reject_Vehicle(vehicleId, "no rider pose for this class");
		}

		if (!CLoading_Vehicle::Is_Ready(m_iPrototypeLevelIndex, vehicleId))
		{
#ifdef _DEBUG
			// 판단 2. 서버가 선택한 탈것만 첫 사용 시 로드 대상으로 승인한다. 리소스 캐시는 레벨이 소유한다.
			if (FAILED(CLoading_Vehicle::Ensure_Prototypes(m_pDevice, m_pContext, m_iPrototypeLevelIndex, vehicleId)))
			{
				return Reject_Vehicle(vehicleId, CLoading_Vehicle::Get_Status());
			}
#else
			return Reject_Vehicle(vehicleId, "vehicle prototypes are not admitted in this level");
#endif
		}

		CPart_Vehicle::PART_VEHICLE_DESC desc{};
		desc.pParentMatrix = &m_VehicleRootMatrix;
		desc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
		desc.strModelTag = CLoading_Vehicle::Get_ModelPrototypeTag(vehicleId);
		desc.strShaderTag = m_pSpec->pShaderTag;
		desc.strIdleClip = pVehicle->vehicleIdleClip;
		desc.strRunClip = pVehicle->vehicleRunClip;
		desc.strSeatBone = pVehicle->seatBone;
		desc.vSeatOffset = pVehicle->seatOffset;
		shared_ptr<CPartObject> pObject;

		if (FAILED(
				__super::Clone_PartObject(
					m_iPrototypeLevelIndex,
					TEXT("Prototype_GameObject_Part_Vehicle"),
					&desc,
					pObject)) ||
			nullptr == (pPart = dynamic_pointer_cast<CPart_Vehicle>(pObject)))
		{
			return Reject_Vehicle(vehicleId, "vehicle part clone failed");
		}

		candidates.emplace(VEHICLE_PART_TAG, pObject);
	}

	if (FAILED(__super::Replace_PartObjectGroup(VEHICLE_PART_TAG, move(candidates))))
	{
		return Reject_Vehicle(vehicleId, "vehicle part group replacement failed");
	}

	// 위의 복제나 파츠 그룹 적용에 실패하면 이전 탈것과 큐를 유지한다.
	// 교체에 성공한 뒤에만 이 캐릭터의 기존 탈것 큐를 중지한다.
	CEffectPresentationService::Stop_VehicleOwner(static_pointer_cast<CCharacter>(shared_from_this()));
	m_VehicleAmbientCueStates.clear();
	m_VehicleMountCueStates.clear();
	m_bShipWakeHasPosition = false;
	m_bShipWakeOn = false;
	m_fShipWakeSpeed = 0.f;
	m_fShipWakeLogSeconds = 0.f;
	m_iVehicleControlSkillId = 0u;
	m_fVehicleControlAgeSeconds = 0.f;
	m_fVehicleDirectionalBrightness = 1.f;
	m_bVehicleMaterialControlsApplied = false;
	m_fVehicleEffectAgeSeconds = 0.f;
	m_iVehicleEffectGeneration = m_iVehicleEffectGeneration == UINT32_MAX ? 1u : m_iVehicleEffectGeneration + 1u;

	// 같은 스냅샷과 준비 실패는 위에서 반환한다. 실제 탑승 전환마다
	// 이전 탈것 하차와 새 탈것 탑승 이벤트를 각각 한 번 처리한다.

	if (const auto* previous = CActorCatalog::Find_Vehicle(m_iVehicleId))
	{
		Play_VehicleEvent(previous->dismountSoundEvent);
	}

	if (const auto* next = CActorCatalog::Find_Vehicle(vehicleId))
	{
		Play_VehicleEvent(next->mountSoundEvent);
	}

	m_iVehicleId = vehicleId;
	m_iRejectedVehicleId = 0u;
	m_pVehiclePart = pPart;
	{
		/* 원본 연출은 수면을 지나는 배만 그리므로 탑승 캐릭터는 숨긴다. */
		const VEHICLE_ACTOR_ENTRY* pMounted = 0u == vehicleId ? nullptr : CActorCatalog::Find_Vehicle(vehicleId);
		const bool_t isShip = nullptr != pMounted && pMounted->isShip && nullptr != pPart;

		if (isShip != m_isShipPresentation)
		{
			m_isShipPresentation = isShip;
			Write_EffectFailureDiagnostic(
				"ship.rider.hidden",
				string(m_isLocallyControlled ? "local" : "remote") +
					(isShip ? " boarded ship " + to_string(vehicleId) +
								  ": the rider body, gear and nameplate are hidden, only the ship is drawn"
							: string(" left the ship: the rider is drawn again")));
		}
	}
	m_fPreviousVehicleCueAgeSeconds = -1.f;

	// 판단 3. m_pVehiclePart의 참조를 얻은 경우에만 멤버 Set_Moving에 접근한다.
	if (nullptr != m_pVehiclePart)
	{
		(void)m_pVehiclePart->Set_Moving(m_isMoving);

		if (const VEHICLE_ACTOR_ENTRY* pVehicle = CActorCatalog::Find_Vehicle(vehicleId))
		{
			Queue_VehicleSkillEffects(*pVehicle);
		}
	}

	Apply_NetworkStance(m_eStance);
	Update_PresentationRootMatrix();

	if (!Is_PlayingSkill())
	{
		Set_Animation(m_isMoving ? CHARACTER_ANIM::RUN : CHARACTER_ANIM::IDLE, true);
	}
}

// 직접 호출 · CClientReplication::Apply_PlayerSnapshot(ClientReplication.cpp)
// phase 값을 m_eVehicleFlightPhase에 기록한다. 0.f 값을 m_fVehicleFlightPhaseAgeSeconds에 대응시켜 기록한다.
void CCharacter::Apply_NetworkVehicleFlight(
	const LostArk::Shared::VEHICLE_FLIGHT_PHASE phase,
	const uint32_t serverTick,
	const uint32_t phaseStartTick,
	const f32_t phaseDurationSeconds)
{
	const bool wasFlying = m_eVehicleFlightPhase != LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED;

	m_eVehicleFlightPhase = phase;
	m_fVehicleFlightPhaseDurationSeconds = phaseDurationSeconds;
	m_fVehicleFlightPhaseAgeSeconds = 0.f;

	if (phase != LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED)
	{
		CActionPresentationTimeline::Try_ResolveActionAgeSeconds(
			serverTick,
			phaseStartTick,
			SERVER_TICK_HZ,
			m_fVehicleFlightPhaseAgeSeconds);
	}

	// 판단 1. 계속 비행 중인 프레임과 비행이 끝나는 프레임을 구별해 종료 전환을 한 번만 처리한다.
	if (wasFlying && phase == LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED)
	{
		m_iVehicleFlightRiderAnimation = UINT32_MAX;

		if (m_pVehiclePart)
		{
			m_pVehiclePart->Clear_FlightPlayback();
		}

		if (m_pBodyModel)
		{
			m_pBodyModel->Clear_AnimationTransitionPose();
			m_pBodyModel->Set_AnimPaused(false);
		}
	}
}

// 호출 위치 · CCharacter::Resolve_LocomotionClip
// 0u 값이 m_iVehicleId와 같은 경우 또는 m_pVehiclePart가 null인 경우 nullptr를 반환한다. CActorCatalog::Find_Vehicle에 m_iVehicleId를 인자로 전달한다.
const VEHICLE_RIDER_ENTRY* CCharacter::Find_VehicleRider() const
{
	if (0u == m_iVehicleId || nullptr == m_pVehiclePart)
	{
		return nullptr;
	}

	const VEHICLE_ACTOR_ENTRY* pVehicle = CActorCatalog::Find_Vehicle(m_iVehicleId);

	return nullptr != pVehicle ? pVehicle->Find_Rider(m_eCharacterClass) : nullptr;
}

// 호출 위치 · CCharacter::Apply_NetworkAction
void CCharacter::Update_VehicleSkillCues(
	const VEHICLE_SKILL_ENTRY& skill, const uint32_t actionStartTick, const f32_t actionAgeSeconds)
{
	// 서버 동작 경과 시간이 체인에 기록한 시각을 처음 넘을 때 큐를 한 번
	// 실행한다. 늦게 합류하면 이펙트는 경과 시점에서 재생하고 이미 지난 소리는 생략한다.
	constexpr f32_t LATE_SOUND_SECONDS = 0.25f;
	const f32_t previous = m_fPreviousVehicleCueAgeSeconds;

	if (nullptr == m_pVehiclePart || actionAgeSeconds <= previous)
	{
		return;
	}

	m_fPreviousVehicleCueAgeSeconds = actionAgeSeconds;

	const shared_ptr<CCharacter> owner = static_pointer_cast<CCharacter>(shared_from_this());

	for (size_t index = 0u; index < skill.effectCues.size(); ++index)
	{
		const VEHICLE_SKILL_EFFECT_CUE& cue = skill.effectCues[index];
		f32_t clipStart = 0.f;
		f32_t clipDuration = 0.f;

		if (!m_pVehiclePart->Try_Get_SkillClipWindow(skill.vehicleClips, cue.clipIndex, clipStart, clipDuration))
		{
			continue;
		}

		const f32_t start = clipStart + static_cast<f32_t>(cue.startMs) * 0.001f;

		if (start <= previous || start > actionAgeSeconds)
		{
			continue;
		}

		const f32_t late = actionAgeSeconds - start;
		f32_t effectSeconds = 0.f;

		if (CEffectPresentationService::Try_Get_PreparedProductDurationSeconds(cue.effectAssetId, effectSeconds) &&
			late >= effectSeconds)
		{
			continue;
		}

		const f32_t cueSeconds = clipDuration - static_cast<f32_t>(cue.startMs) * 0.001f;

		if (cue.bStopAtCueEnd && (cueSeconds <= 0.f || late >= cueSeconds))
		{
			continue;
		}

		EFFECT_SPAWN_DESC desc;
		desc.strEffectAssetId = cue.effectAssetId;
		desc.pOwner = owner;
		desc.strAnchorSlotId = "root";
		desc.eFollowPolicy = cue.bSnapshotRoot ? EFFECT_FOLLOW_POLICY::SNAPSHOT : EFFECT_FOLLOW_POLICY::FOLLOW;
		desc.eOrientationPolicy = EFFECT_ORIENTATION_POLICY::ANCHOR;
		desc.eStopPolicy = cue.bStopAtCueEnd ? EFFECT_STOP_POLICY::CUE_END : EFFECT_STOP_POLICY::NATURAL;
		desc.iCueDurationMs = cue.bStopAtCueEnd ? static_cast<uint32_t>(cueSeconds * 1000.f) : 0u;
		desc.iActionStartTick = actionStartTick;
		desc.iCueStartMs = static_cast<uint32_t>(start * 1000.f);
		desc.strOccurrenceId = "vehicle-skill:" + to_string(skill.skillId) + "/cue:" + to_string(index);
		desc.fInitialSampleTimeSeconds = late;
		desc.bVehicleModelAnchors = true;
		string status;

		if (!CEffectPresentationService::Spawn(desc, status))
		{
			const string preparation = CEffectPresentationService::Get_ProductCuePreparationFailure(cue.effectAssetId);

			OutputDebugStringA(("[Client][Character] Vehicle skill Effect isolated: " + cue.effectAssetId + ": " +
								status + (preparation.empty() ? string{} : " Preparation: " + preparation) + "\n")
								   .c_str());
		}
	}

	if (CEffectPresentationService::Is_CameraPresentationOwner(this) && CUserSettings::Get().Is_SkillCameraShakeOn())
	{
		for (const auto& cue : skill.shakeCues)
		{
			f32_t clipStart = 0.f, clipDuration = 0.f;

			// 판단 1. m_pVehiclePart->Try_Get_SkillClipWindow도 clipDuration를 사용하므로 먼저 Try_Get_SkillClipWindow의
			// 결과를 확인한다. 이 항목은 건너뛴다.
			if (!m_pVehiclePart->Try_Get_SkillClipWindow(skill.vehicleClips, cue.clipIndex, clipStart, clipDuration))
			{
				continue;
			}

			const f32_t start = clipStart + static_cast<f32_t>(cue.startMs) * .001f;

			if (start > previous && start <= actionAgeSeconds)
			{
				CCameraShakeService::Trigger(cue.Spec, actionAgeSeconds - start);
			}
		}
	}

	for (const VEHICLE_SKILL_SOUND_CUE& cue : skill.soundCues)
	{
		f32_t clipStart = 0.f;
		f32_t clipDuration = 0.f;

		if (!m_pVehiclePart->Try_Get_SkillClipWindow(skill.vehicleClips, cue.clipIndex, clipStart, clipDuration))
		{
			continue;
		}

		const f32_t start = clipStart + static_cast<f32_t>(cue.startMs) * 0.001f;

		if (start <= previous || start > actionAgeSeconds || actionAgeSeconds - start > LATE_SOUND_SECONDS)
		{
			continue;
		}

		const vector<string>& variants = CSoundCueCatalog::Find_Variants("Vehicle", cue.event);

		if (variants.empty())
		{
			continue;
		}

		const size_t variant = variants.size() == 1u ? 0u : (static_cast<size_t>(rand()) % variants.size());

		Play_CombatSound(CRuntimeAssetRoot::Resolve(variants[variant]).wstring(), 1.f);
	}
}

void CCharacter::Update_VehicleLocomotionSoundCues()
{
	string clip;
	f32_t seconds = 0.f;
	f32_t duration = 0.f;
	const VEHICLE_ACTOR_ENTRY* pVehicle = 0u == m_iVehicleId ? nullptr : CActorCatalog::Find_Vehicle(m_iVehicleId);

	// 판단 1. m_strVehicleLocomotionClip 갱신은 Try_Get_LocomotionClipTime 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면 이 두
	// 작업을 모두 끝낸 것으로 처리할 수 없다.
	if (nullptr == pVehicle || nullptr == m_pVehiclePart ||
		!m_pVehiclePart->Try_Get_LocomotionClipTime(clip, seconds, duration))
	{
		m_fPreviousVehicleLocomotionSeconds = -1.f;
		return;
	}

	/* 같은 클립을 연속 재생한 이전·현재 시각이 있어야 이번에 접촉점을 지났는지
	판정할 수 있다. 클립 전환 직후 첫 프레임은 비교 시작 시각만 기록한다. */
	const f32_t previous = m_strVehicleLocomotionClip == clip ? m_fPreviousVehicleLocomotionSeconds : -1.f;

	m_strVehicleLocomotionClip = clip;
	m_fPreviousVehicleLocomotionSeconds = seconds;

	if (previous < 0.f)
	{
		return;
	}

	// 판단 2. pVehicle->locomotionSoundCues에는 개별 적용 대상이 들어 있다. Play_CombatSound 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const VEHICLE_LOCOMOTION_SOUND_CUE& cue : pVehicle->locomotionSoundCues)
	{
		if (cue.clip != clip)
		{
			continue;
		}

		const f32_t at = static_cast<f32_t>(cue.startMs) * 0.001f;

		if (at > duration)
		{
			continue;
		}

		const bool_t crossed =
			previous <= seconds ? (at > previous && at <= seconds) : (at > previous || at <= seconds);

		if (!crossed)
		{
			continue;
		}

		const vector<string>& variants = CSoundCueCatalog::Find_Variants("Vehicle", cue.event);

		if (variants.empty())
		{
			continue;
		}

		const size_t variant = variants.size() == 1u ? 0u : (static_cast<size_t>(rand()) % variants.size());

		Play_CombatSound(CRuntimeAssetRoot::Resolve(variants[variant]).wstring(), 1.f);
	}
}

// 호출 위치 · CCharacter::Update_Cues
void CCharacter::Update_VehicleLifetimeEffects(const f32_t deltaSeconds)
{
	const auto* vehicle = m_pVehiclePart && m_iVehicleId ? CActorCatalog::Find_Vehicle(m_iVehicleId) : nullptr;

	// 판단 1. vehicle의 멤버 isShip에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!vehicle)
	{
		return;
	}

	if (isfinite(deltaSeconds) && deltaSeconds > 0.f)
	{
		m_fVehicleEffectAgeSeconds = (min)(m_fVehicleEffectAgeSeconds + deltaSeconds, 86400.f);
	}

	const auto owner = static_pointer_cast<CCharacter>(shared_from_this());

	// 판단 2. 배가 움직이는 동안에만 항적을 표시한다. LookInfo에는 속도 스위치가
	// 없으며 월드 공간 파티클은 선체가 이동한 속도에 따라 뒤에 남는다.
	if (vehicle->isShip)
	{
		Update_ShipWakeGate(deltaSeconds, owner);
	}

	if (!vehicle->isShip || m_isMoving)
	{
		Spawn_VehicleLifetimeCues(owner, vehicle->ambientEffectCues, m_VehicleAmbientCueStates, true);
	}

	Spawn_VehicleLifetimeCues(owner, vehicle->mountEffectCues, m_VehicleMountCueStates, false);
}

// 호출 위치 · CCharacter::Update_VehicleLifetimeEffects
void CCharacter::Update_ShipWakeGate(const f32_t deltaSeconds, const shared_ptr<CCharacter>& owner)
{
	if (nullptr == m_pTransformCom || nullptr == m_pVehiclePart || !(deltaSeconds > 0.f))
	{
		return;
	}

	float3_t position = {};

	XMStoreFloat3(&position, m_pTransformCom->Get_State(STATE::POSITION));

	// 판단 1. 첫 위치 표본만으로는 배의 이동량을 알 수 없다. 이전 표본이 생긴 뒤 수평 변위를 비교해 항적을 켤지 결정한다.
	if (m_bShipWakeHasPosition)
	{
		const f32_t dx = position.x - m_vShipWakeLastPosition.x;
		const f32_t dz = position.z - m_vShipWakeLastPosition.z;
		const f32_t speed = sqrt(dx * dx + dz * dz) / deltaSeconds;

		m_fShipWakeSpeed += (speed - m_fShipWakeSpeed) * (min)(1.f, deltaSeconds * 8.f);

		if (dx * dx + dz * dz > 1.0e-8f)
		{
			m_fShipWakeTravelYawDegrees = XMConvertToDegrees(atan2(dx, dz));
		}
	}

	m_vShipWakeLastPosition = position;
	m_bShipWakeHasPosition = true;

	const bool_t underway = m_isMoving;
	const bool_t wasOn = m_bShipWakeOn;

	if (!underway && wasOn)
	{
		// 선체가 멈추면 항적을 끄고 다음 출발 때 새로 생성한다.
		CEffectPresentationService::Stop_VehicleOwner(owner);

		for (uint8_t& state : m_VehicleAmbientCueStates)
		{
			if (1u == state)
			{
				state = 0u;
			}
		}
	}

	m_bShipWakeOn = underway;

	if (!m_isLocallyControlled || LEVEL::BERN != static_cast<LEVEL>(CGameInstance::Get().Get_CurrentLevelID()))
	{
		return;
	}

	// 베른 항적 진단은 상태가 바뀔 때마다, 항해 중에는 약 2초마다 기록한다.
	m_fShipWakeLogSeconds += deltaSeconds;

	const bool_t edge = underway != wasOn;

	if (m_iShipWakeLogCount >= 240u || (!edge && (!underway || m_fShipWakeLogSeconds < 2.f)))
	{
		return;
	}

	m_fShipWakeLogSeconds = 0.f;
	++m_iShipWakeLogCount;

	const float4x4_t& hull = m_pVehiclePart->Get_CombinedWorldMatrix();

	// 그려지는 선체의 모델 +X축을 반대로 취해 선미 방향으로 항적을 보낸다.
	const f32_t bowYaw = XMConvertToDegrees(atan2(hull._11, hull._13));
	f32_t aimVsTravel = fmod(bowYaw + 180.f - m_fShipWakeTravelYawDegrees, 360.f);

	if (aimVsTravel > 180.f)
	{
		aimVsTravel -= 360.f;
	}

	if (aimVsTravel < -180.f)
	{
		aimVsTravel += 360.f;
	}

	char line[320] = {};

	snprintf(
		line,
		sizeof(line),
		"vehicle=%u state=%s speed_mps=%.2f pos=(%.2f,%.2f,%.2f) bow_yaw_deg=%.1f travel_yaw_deg=%.1f "
		"wake_aim_yaw_deg=%.1f aim_minus_travel_deg=%.1f hull_scale_x=%.4f",
		m_iVehicleId,
		underway ? "on" : "off",
		m_fShipWakeSpeed,
		position.x,
		position.y,
		position.z,
		bowYaw,
		m_fShipWakeTravelYawDegrees,
		bowYaw + 180.f,
		aimVsTravel,
		sqrt(hull._11 * hull._11 + hull._12 * hull._12 + hull._13 * hull._13));
	Write_EffectFailureDiagnostic("ShipWake.Bern", line);
}

// 호출 위치 · CCharacter::Update_Cues
void CCharacter::Update_VehiclePresentationControls(const f32_t deltaSeconds)
{
	m_fVehicleDirectionalBrightness = 1.f;

	// 판단 1. m_pVehiclePart의 멤버 Get_Model에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!m_pVehiclePart)
	{
		return;
	}

	const auto model = m_pVehiclePart->Get_Model();
	const auto* vehicle = CActorCatalog::Find_Vehicle(m_iVehicleId);
	const auto* skill = vehicle && m_eNetworkAction == LostArk::Shared::PLAYER_ACTION_STATE::VEHICLE_SKILL
							? vehicle->Find_Skill(m_iVehicleControlSkillId)
							: nullptr;

	if (!skill || !model)
	{
		Reset_VehicleMaterials(model);
		return;
	}

	if (isfinite(deltaSeconds) && deltaSeconds > 0.f)
	{
		m_fVehicleControlAgeSeconds += deltaSeconds;
	}

	if (m_isLocallyControlled)
	{
		for (const auto& cue : skill->directionalLightCues)
		{
			float age = 0.f;

			if (!Try_Get_VehicleCueAge(*skill, cue.clipIndex, cue.startMs, age))
			{
				continue;
			}

			const float holdEnd = cue.fadeInSeconds + cue.holdSeconds;

			if (age >= holdEnd + cue.fadeOutSeconds)
			{
				continue;
			}

			float weight = 1.f;

			if (cue.fadeInSeconds > 0.f && age < cue.fadeInSeconds)
			{
				weight = age / cue.fadeInSeconds;
			}
			else if (cue.fadeOutSeconds > 0.f && age > holdEnd)
			{
				weight = 1.f - (age - holdEnd) / cue.fadeOutSeconds;
			}

			m_fVehicleDirectionalBrightness = 1.f + (cue.brightnessMultiplier - 1.f) * clamp(weight, 0.f, 1.f);
		}
	}

	auto materials = vehicle->modelMaterialParameters;
	bool changed = false;

	for (const auto& cue : skill->materialVectorCues)
	{
		float age = 0.f;

		// 판단 2. ranges::upper_bound도 age를 사용하므로 먼저 Try_Get_VehicleCueAge의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!Try_Get_VehicleCueAge(*skill, cue.clipIndex, cue.startMs, age) || age >= cue.keys.back().seconds)
		{
			continue;
		}

		const auto upper = ranges::upper_bound(cue.keys, age, {}, &VEHICLE_MATERIAL_VECTOR_KEY::seconds);
		const auto& right = upper == cue.keys.end() ? cue.keys.back() : *upper;
		const auto& left = upper == cue.keys.begin() ? *upper : *(upper - 1);
		const float blend = right.seconds > left.seconds ? (age - left.seconds) / (right.seconds - left.seconds) : 0.f;
		array<float, 4> value{};

		for (size_t i = 0u; i < 4u; ++i)
		{
			value[i] = left.value[i] + (right.value[i] - left.value[i]) * blend;
		}

		for (auto& material : materials)
		{
			if (auto parameter = material.values.find(cue.parameter); parameter != material.values.end())
			{
				parameter->second = value;
				changed = true;
			}
		}
	}

	if (!changed)
	{
		Reset_VehicleMaterials(model);
		return;
	}

	// 원본 재질군의 상수 전체를 먼저 조립한 뒤 복제본에 적용한다. 잘못된 벡터
	// 때문에 현재 모델의 재질 상수 일부만 바뀌는 일을 막는다.
	vector<pair<string, Engine::MODEL_SOURCE_CHARACTER_PARAMETERS>> packed;

	// 판단 3. packed에 넣을 값은 materials의 각 항목에서 가져온다.
	for (const auto& material : materials)
	{
		Engine::MODEL_SOURCE_CHARACTER_PARAMETERS parameters{};

		if (!SourceCharacterMaterial::Configure(material.family, material.values, parameters))
		{
			return;
		}

		packed.emplace_back(material.materialName, parameters);
	}

	for (const auto& [name, parameters] : packed)
	{
		model->Override_SourceCharacterConstants(name.c_str(), parameters);
	}

	m_bVehicleMaterialControlsApplied = true;
}

void CCharacter::Spawn_VehicleLifetimeCues(
	const shared_ptr<CCharacter>& owner,
	const vector<VEHICLE_LIFETIME_EFFECT_CUE>& cues,
	vector<uint8_t>& states,
	const bool_t ambient)
{
	states.resize(cues.size(), 0u);

	for (size_t index = 0u; index < cues.size(); ++index)
	{
		const auto& cue = cues[index];
		const f32_t start = static_cast<f32_t>(cue.startMs) * .001f;

		// 판단 1. desc.strEffectAssetId 갱신에 필요한 states의 조건을 먼저 확인한다. states[index] ||
		// m_fVehicleEffectAgeSeconds < start인 경우에는 다음 항목으로 넘어간다.
		if (states[index] || m_fVehicleEffectAgeSeconds < start)
		{
			continue;
		}

		f32_t duration = 0.f;

		// 판단 2. desc.strEffectAssetId 갱신은 Try_Get_PreparedProductDurationSeconds 단계를 통과한 뒤에 실행한다. 앞 단계가 실패하면
		// 이 두 작업을 모두 끝낸 것으로 처리할 수 없다.
		if (!CEffectPresentationService::Try_Get_PreparedProductDurationSeconds(cue.effectAssetId, duration))
		{
			const auto failure = CEffectPresentationService::Get_ProductCuePreparationFailure(cue.effectAssetId);

			if (!failure.empty())
			{
				states[index] = 2u;
				OutputDebugStringA(("[VehicleLifetime] " + cue.effectAssetId + ": " + failure + "\n").c_str());
			}

			continue; // 아직 준비 중이면 소비 완료로 기록하지 않고 이후 다시 시도한다.
		}

		EFFECT_SPAWN_DESC desc;
		desc.strEffectAssetId = cue.effectAssetId;
		desc.pOwner = owner;
		desc.bVehicleModelAnchors = true;
		desc.bOwnerSustainedSourceLoops = ambient;
		desc.strOccurrenceId =
			"vehicle:" + to_string(m_iVehicleId) + (ambient ? "/ambient:" : "/mount:") + to_string(index);
		desc.iActionStartTick = m_iVehicleEffectGeneration;
		// 탈것 표현은 복제되는 동작 시계가 없다. 처음 리소스를 준비하는
		// 동안 일회성 동작을 소비하지 않고 준비 완료 시 한 번 재생한다.
		desc.fInitialSampleTimeSeconds = 0.f;
		string status;
		states[index] = CEffectPresentationService::Spawn(desc, status) ? 1u : 2u;

		if (states[index] == 2u)
		{
			OutputDebugStringA(("[VehicleLifetime] " + cue.effectAssetId + ": " + status + "\n").c_str());
		}
	}
}

void CCharacter::Reset_VehicleMaterials(const shared_ptr<CModel>& model)
{
	if (model && m_bVehicleMaterialControlsApplied)
	{
		model->Clear_SourceCharacterOverrides();
	}

	m_bVehicleMaterialControlsApplied = false;
}

bool CCharacter::Try_Get_VehicleCueAge(
	const VEHICLE_SKILL_ENTRY& skill, uint32_t clipIndex, uint32_t startMs, float& age) const
{
	float start = 0.f, duration = 0.f;

	// 판단 1. CCharacter::Update_VehiclePresentationControls에서 이 반환값을 받으면 현재 항목을 건너뛴다.
	if (!m_pVehiclePart->Try_Get_SkillClipWindow(skill.vehicleClips, clipIndex, start, duration))
	{
		return false;
	}

	age = m_fVehicleControlAgeSeconds - start - static_cast<float>(startMs) * .001f;

	return age >= 0.f;
}

void CCharacter::Reject_Vehicle(uint32_t vehicleId, const string& reason)
{
	m_iRejectedVehicleId = vehicleId;
	OutputDebugStringA(
		("[Client][Character] Vehicle " + to_string(vehicleId) + " presentation isolated: " + reason + "\n").c_str());
}

void CCharacter::Play_VehicleEvent(const string& event)
{
	if (event.empty())
	{
		return;
	}

	const auto& variants = CSoundCueCatalog::Find_Variants("Vehicle", event);

	if (variants.empty())
	{
		return;
	}

	const size_t variant = variants.size() == 1u ? 0u : static_cast<size_t>(rand()) % variants.size();

	Play_CombatSound(CRuntimeAssetRoot::Resolve(variants[variant]).wstring(), 1.f);
}

// targets가 비어 있는 경우 이 단계에서 반환한다.
void CCharacter::Queue_VehicleSkillEffects(const VEHICLE_ACTOR_ENTRY& vehicle) const
{
	vector<string> targets;

	// 판단 1. targets에 넣을 값은 vehicle.ambientEffectCues의 각 항목에서 가져온다.
	for (const auto& cue : vehicle.ambientEffectCues)
	{
		targets.push_back(cue.effectAssetId);
	}

	for (const auto& cue : vehicle.mountEffectCues)
	{
		if (find(targets.begin(), targets.end(), cue.effectAssetId) == targets.end())
		{
			targets.push_back(cue.effectAssetId);
		}
	}

	for (const VEHICLE_SKILL_ENTRY& skill : vehicle.skills)
	{
		for (const VEHICLE_SKILL_EFFECT_CUE& cue : skill.effectCues)
		{
			if (find(targets.begin(), targets.end(), cue.effectAssetId) == targets.end())
			{
				targets.push_back(cue.effectAssetId);
			}
		}
	}

	if (targets.empty())
	{
		return;
	}

	vector<string> admitted;
	string status;

	if (!CEffectPresentationService::Queue_ProductTargets_Priority(targets, admitted, status))
	{
		OutputDebugStringA(("[Client][Character] Vehicle skill Effect preparation isolated: " + status + "\n").c_str());
	}
}

NS_END
