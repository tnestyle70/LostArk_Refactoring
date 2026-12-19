#include "Valtan_Internal.h"

NS_BEGIN(Client)

using namespace ValtanDetail;

static map<const CValtan*, weak_ptr<CValtan>> StageEnvironmentOwners;
static mutex StageEnvironmentOwnersMutex;
// 빈 레지스트리 때문에 매 프레임 뮤텍스를 잡지 않도록 등록·정리 시 실제 점유를 게시한다.
static atomic_bool HasStageEnvironmentOwners{false};

// Layer.cpp의 CLayer::Update_Priority가 우선 갱신에 등록된 객체에 가상 호출한다. fTimeDelta는 이번 프레임의 경과 시간(초)이다.
void CValtan::Update_Priority(f32_t fTimeDelta)
{
	if (m_isReplicationDormant)
	{
		return;
	}

	__super::Update_Priority(fTimeDelta);
}

// 부모의 이번 위치를 먼저 정한다. 몸체와 장비는 같은 위치에서 각자의 자세를 한 번만 갱신한다.
void CValtan::Update(f32_t fTimeDelta)
{
	Update_PresentationTimers(fTimeDelta);

	// 판단 1. 풀에 대기 중인 분신은 남은 시간만 줄이고 이동과 파츠 갱신은 쉬어야 한다.
	if (m_isReplicationDormant)
	{
		return;
	}

	Update_HitFlash(fTimeDelta);

	// 판단 2. 서버가 이동을 결정하는 보스에는 로컬 추적 경로를 적용하지 않는다.
	// 로컬 표적은 파츠 갱신이 끝날 때까지 살아 있어야 하므로 이 프레임 안에서만 참조를 보유한다.
	shared_ptr<CTransform> target;

	if (m_isServerAuthoritative)
	{
		Update_ReplicatedMotion(fTimeDelta);
	}
	else
	{
		if (m_pNavigationCom)
		{
			target = m_pTargetTransform.lock();
		}

		Update_LocalChase(target, fTimeDelta);
	}

	__super::Update(fTimeDelta);
}

// Layer.cpp의 CLayer::Update_Late가 후처리 갱신에 등록된 객체에 가상 호출한다. fTimeDelta는 이번 프레임의 경과 시간(초)이다.
void CValtan::Update_Late(f32_t fTimeDelta)
{
	if (!Is_PresentationVisible() || m_iState == VALTAN_STATE::DEAD || m_DeathPresentationClock.Has_Started())
	{
		m_HitFlash.isCombatHovered = false;
	}

	Update_ChargeAfterimage();
	Update_DefaultParticles(fTimeDelta);

	// 판단 1. 대기 상태의 파츠는 잔상과 기존 입자를 정리한 뒤 이번 제출을 건너뛴다.
	if (m_isReplicationDormant)
	{
		return;
	}

	// 판단 2. 일시적으로 숨겨도 Update에서 진행한 자세와 효과 시계는 유지한다.
	if (!m_isGhostPresentationHidden && !m_isPatternBodyHidden && !m_isCinematicPresentationSuppressed)
	{
		__super::Update_Late(fTimeDelta);
	}

	Client::CEffectV2Runtime::Tick(
		Client::EFFECT_V2_TARGET::From_Valtan(static_pointer_cast<CValtan>(shared_from_this())),
		m_pDevice,
		m_pContext);
	Submit_PresentationDebug();
}

// 몸체와 장비가 각자 Renderer에 등록된다. 부모가 다시 그리면 같은 메시가 중복 제출된다.
HRESULT CValtan::Render()
{
	return S_OK;
}

// 파괴 피드백과 BGM의 자연 종료 시간은 분신 대기 중에도 감소한다.
void CValtan::Update_PresentationTimers(f32_t fTimeDelta)
{
	if (isfinite(fTimeDelta) && fTimeDelta > 0.f)
	{
		m_fArmorBreakFeedbackRemainingSeconds = (max)(0.f, m_fArmorBreakFeedbackRemainingSeconds - fTimeDelta);
	}

	// 판단 1. 표시 중인 파츠의 카탈로그 값을 사용한다. 분신을 재사용할 때는 이전 소켓에 쓰지 않는다.
	if (!m_isReplicationDormant)
	{
		const auto* actor = CActorCatalog::Find_Boss(
			m_strPresentationPartArchetypeId.empty() ? m_strArchetypeId : m_strPresentationPartArchetypeId);

		if (actor)
		{
			if (auto* weapon = dynamic_cast<CPart_Equipment*>(Find_PartObject(WEAPON_PART_TAG)))
			{
				(void)weapon->Set_SocketTransform(
					actor->weaponSocketTransform.positionMeters,
					actor->weaponSocketTransform.rotationDegrees);
			}
		}
	}

	if (isfinite(fTimeDelta) && fTimeDelta > 0.f)
	{
		m_fRaidBgmNaturalTailRemainingSeconds = (max)(0.f, m_fRaidBgmNaturalTailRemainingSeconds - fTimeDelta);
	}
}

void CValtan::Update_HitFlash(f32_t fTimeDelta)
{
	if (m_fHitFlashRemainingSeconds > 0.f)
	{
		m_fHitFlashRemainingSeconds -= fTimeDelta;

		if (m_fHitFlashRemainingSeconds <= 0.f)
		{
			m_fHitFlashRemainingSeconds = 0.f;
			m_HitFlash.isEnabled = false;
			m_HitFlash.fIntensity = 0.f;
		}
		else
		{
			m_HitFlash.fIntensity =
				HIT_FLASH_PEAK_INTENSITY * (m_fHitFlashRemainingSeconds / HIT_FLASH_DURATION_SECONDS);
		}
	}
}

// 판단 1. 사망 연출이 시작된 뒤에는 포털 이동이나 네트워크 보간으로 같은 프레임의 위치를 덮지 않는다.
void CValtan::Update_ReplicatedMotion(f32_t fTimeDelta)
{
	if (m_DeathPresentationClock.Has_Started())
	{
		m_DeathPresentationClock.Advance(fTimeDelta);
	}
	else if (m_bGhostPortalRoutePresentationActive)
	{
		Update_GhostPortalRoutePresentation(fTimeDelta);
	}
	else
	{
		Update_NetworkTransform(fTimeDelta);
	}
}

void CValtan::Update_LocalChase(const shared_ptr<CTransform>& target, f32_t fTimeDelta)
{
	// 판단 1. 내비게이션이나 표적이 없으면 이전 경로를 따라가던 상태도 함께 종료한다.
	if (!target)
	{
		Stop_LocalChase();
		return;
	}

	// 판단 2. 높이 차이를 제외한 XZ 평면 거리(m)로 정지 범위를 검사한다.
	const vector_t vPosition = m_pTransformCom->Get_State(STATE::POSITION);
	const vector_t vTargetPosition = target->Get_State(STATE::POSITION);
	const vector_t vHorizontalOffset = XMVectorSetY(vTargetPosition - vPosition, 0.f);
	const f32_t fTargetDistance = XMVectorGetX(XMVector3Length(vHorizontalOffset));

	if (fTargetDistance <= m_fStopDistance)
	{
		Stop_LocalChase();
		return;
	}

	// 판단 3. 0.35초마다 목표 이동 거리의 제곱을 0.5m의 제곱과 비교한다.
	// 경로가 사라졌다면 목표가 그대로여도 재탐색한다.
	m_fRepathTime -= fTimeDelta;

	if (m_fRepathTime <= 0.f)
	{
		float3_t vCurrentGoal{};

		XMStoreFloat3(&vCurrentGoal, vTargetPosition);

		const f32_t fGoalDeltaX = vCurrentGoal.x - m_vLastPathGoal.x;
		const f32_t fGoalDeltaZ = vCurrentGoal.z - m_vLastPathGoal.z;
		const bool_t isNewGoal = false == m_hasLastPathGoal ||
								 fGoalDeltaX * fGoalDeltaX + fGoalDeltaZ * fGoalDeltaZ >= 0.25f ||
								 false == m_PathFollower.Has_Path();

		if (isNewGoal)
		{
			const PATH_RESULT_CODE eResult = Request_PathToTarget(vTargetPosition);

			if (PATH_RESULT_CODE::SUCCESS == eResult)
			{
				m_vLastPathGoal = vCurrentGoal;
				m_hasLastPathGoal = true;
			}
			else
			{
				m_PathFollower.Cancel();
				m_hasLastPathGoal = false;
			}
		}

		m_fRepathTime = 0.35f;
	}

	m_PathFollower.Update(m_pTransformCom, m_fMoveSpeed, fTimeDelta);
	Set_ChaseState(m_PathFollower.Has_Path());
}

void CValtan::Stop_LocalChase()
{
	m_PathFollower.Cancel();
	m_hasLastPathGoal = false;
	Set_ChaseState(false);
}

// Update_Late의 제출 직전에 몸체가 읽을 생성 여부와 이전 표본을 맞춘다.
void CValtan::Update_ChargeAfterimage()
{
	// 원본 420604/4_01의 TrailGhost는 2461.7ms에 시작한다. 승인된
	// Stage는 2450ms부터 원본 속도 0.6배로 샘플하고 실제 돌진 판정은 서버가 맡는다.
	m_ChargeAfterimageEnabled = m_isServerAuthoritative && !m_isReplicationDormant && !m_isGhostPresentationHidden &&
								!m_isPatternBodyHidden && m_strServerPatternId == "VALTAN_DASH_CHARGE" &&
								m_strServerActionId == "valtan.attack.dash-charge.active" &&
								m_fServerActionAgeSeconds >= (2.461735964f - 2.45f) / .6f &&
								m_fServerActionAgeSeconds < (2.461735964f + .6f - 2.45f) / .6f;

	if (m_isReplicationDormant || m_isGhostPresentationHidden || m_isPatternBodyHidden)
	{
		const auto body = m_PartObjects.find(BODY_PART_TAG);

		// 판단 1. body가 m_PartObjects의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (body != m_PartObjects.end())
		{
			if (const auto part = dynamic_pointer_cast<CBody_Valtan>(body->second))
			{
				part->Reset_ChargeAfterimage();
			}
		}
	}
}

void CValtan::Submit_PresentationDebug()
{
#ifdef _DEBUG
	if (m_isNavigationDebugVisible && nullptr != m_pNavigationCom)
	{
		CGameInstance::Get().Add_DebugComponent(m_pNavigationCom);
	}
	if (m_isCombatColliderDebugVisible && nullptr != m_pColliderCom)
	{
		CGameInstance::Get().Add_DebugComponent(m_pColliderCom);
	}
	const bool_t drawHitArea = m_isPatternHitPulseDebugVisible || m_isPatternStageGeometryDebugVisible ||
							   m_isCounterProxyDebugVisible || !m_strPreviewHitActionId.empty();
#else
	// Release 촬영에서는 명시적으로 재생한 AW local preview만 범위선을 표시한다.
	const bool_t drawHitArea = m_bLocalPatternAuthoringPreview && !m_strPreviewHitActionId.empty();
#endif
	if (drawHitArea)
	{
		Draw_PatternHitAreaDebug();
	}
}

// 호출 위치 · CValtan::Replace_PresentationPartGroup
// 방어구 부위의 원형 모델을 복제할 때 조회할 프로토타입 태그를 만든다.
wstring_t CValtan::Build_ArmorModelPrototypeTag(const uint32_t iStateMask, const string_view archetypeId)
{
	wstring_t tag = TEXT("Prototype_Component_Model_ValtanArmorMask_") + to_wstring(iStateMask);

	if ("BOSS_VALTAN" != archetypeId)
	{
		tag += L"_" + wstring_t(archetypeId.begin(), archetypeId.end());
	}

	return tag;
}

// 호출 위치 · CValtan::Replace_PresentationPartGroup
// 발탄 컨테이너에서 방어구 부위를 찾을 태그를 구성한다.
wstring_t CValtan::Build_ArmorPartTag(const uint32_t iStateMask)
{
	return TEXT("Part_ArmorMask_") + to_wstring(iStateMask);
}

// 적중 피드백에 사용할 발탄의 순간 색상 강조를 시작한다.
void CValtan::Trigger_HitFlash()
{
	if (m_isReplicationDormant)
	{
		return;
	}

	m_fHitFlashRemainingSeconds = HIT_FLASH_DURATION_SECONDS;
	m_HitFlash.isEnabled = true;
	m_HitFlash.vColor = float4_t(1.f, 0.72f, 0.08f, 1.f);
	m_HitFlash.fIntensity = HIT_FLASH_PEAK_INTENSITY;
	m_HitFlash.usesSurfaceDetailMask = true;
}

// 현재 발탄 표현 루트의 월드 행렬을 사용할 수 있을 때만 출력한다.
bool_t CValtan::Try_Get_PresentationRootMatrix(float4x4_t* pOut) const
{
	if (m_isReplicationDormant || nullptr == pOut || nullptr == m_pBodyVisualRootCom || nullptr == m_pTransformCom)
	{
		return false;
	}

	XMStoreFloat4x4(
		pOut,
		XMLoadFloat4x4(m_pBodyVisualRootCom->Get_WorldMatrixPtr()) *
			XMLoadFloat4x4(m_pTransformCom->Get_WorldMatrixPtr()));

	return true;
}

// 로컬 미리보기에서 발탄을 유령 표현으로 표시할 상태를 설정한다.
bool_t CValtan::Set_LocalPreviewGhostPresentation(bool_t ghost, string& status)
{
	if (m_isServerAuthoritative)
	{
		status = "A local preview cannot replace a replicated Valtan presentation.";
		return false;
	}

	return Replace_PresentationPartGroup(ghost ? "BOSS_VALTAN_GHOST" : "BOSS_VALTAN", status);
}

// 호출 위치 · CValtan::Reset_LocalPatternPreviewTransport
// 시네마틱이 발탄 표시를 억제하는지 기록하고 관련 몸체 연출 상태에 반영한다.
void CValtan::Set_CinematicPresentationSuppressed(const bool_t suppressed)
{
	// 판단 1. 이미 같은 억제 상태라면 다시 진입하지 않는다. 컷신이 표현을 점유할 때 로컬 저작 미리보기와 일반 보스
	// 재생을 구별해 전환한다.
	if (m_isCinematicPresentationSuppressed == suppressed)
	{
		return;
	}

	m_isCinematicPresentationSuppressed = suppressed;

	const auto owner = static_pointer_cast<CValtan>(shared_from_this());
	CEffectV2Runtime::Set_Ignored(
		EFFECT_V2_TARGET::From_Valtan(owner),
		suppressed || m_isGhostPresentationHidden || m_isReplicationDormant);

	if (suppressed)
	{
		Stop_DefaultParticles();
	}

	if (Is_LocalPatternAuthoringPreview())
	{
		CEffectPresentationService::Set_LocalBossPreviewCinematicSuppressed(owner, suppressed);
	}
	else
	{
		CEffectPresentationService::Set_BossCinematicSuppressed(owner, suppressed);
	}
}

// 보스 원형과 실제 연결된 부위 등 현재 연출 상태를 진단용 문자열로 모은다.
string CValtan::Get_PresentationDiagnostic() const
{
	string status = "archetype=" + m_strArchetypeId + " | parts=" + m_strPresentationPartArchetypeId;
	status += " | phase=" + to_string(m_hasBossCombatState ? m_BossCombatState.iGameplayPhase : 0u);

	if (m_isReplicationDormant)
	{
		status += " | hidden: dormant replication";
	}

	if (m_isGhostPresentationHidden)
	{
		status += " | hidden: Server GHOST_HIDDEN";
	}

	if (m_isPatternBodyHidden)
	{
		status += " | hidden: authored pattern window";
	}

	if (m_isCinematicPresentationSuppressed)
	{
		status += " | hidden: source cinematic owns presentation";
	}

	const auto body = m_PartObjects.find(BODY_PART_TAG);

	// 판단 1. m_PartObjects의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (body == m_PartObjects.end())
	{
		return status + " | body part is absent";
	}

	const auto part = dynamic_pointer_cast<const CBody_Valtan>(body->second);

	return status + " | " + (part ? part->Get_RenderDiagnostic() : "body part type is invalid");
}

// 활성 포털 돌진 경로의 시작·끝 앵커를 출력한다. 휴면 상태 또는 유효한 경로가 없으면 실패한다.
bool_t CValtan::Try_Get_PortalRushAnchorMatrices(float4x4_t* pStartOut, float4x4_t* pEndOut) const
{
	if (m_isReplicationDormant || nullptr == pStartOut || nullptr == pEndOut || !m_PortalRushRoute.isValid)
	{
		return false;
	}

	const float deltaX = m_PortalRushRoute.fEndX - m_PortalRushRoute.fStartX;
	const float deltaZ = m_PortalRushRoute.fEndZ - m_PortalRushRoute.fStartZ;

	// 판단 1. deltaX가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!isfinite(deltaX) || !isfinite(deltaZ) || deltaX * deltaX + deltaZ * deltaZ <= 0.000001f)
	{
		return false;
	}

	const float yawRadians = atan2(deltaX, deltaZ);
	const matrix_t Rotation = XMMatrixRotationY(yawRadians);

	XMStoreFloat4x4(
		pStartOut,
		Rotation *
			XMMatrixTranslation(m_PortalRushRoute.fStartX, m_PortalRushRoute.fStartY, m_PortalRushRoute.fStartZ));
	XMStoreFloat4x4(
		pEndOut,
		Rotation * XMMatrixTranslation(m_PortalRushRoute.fEndX, m_PortalRushRoute.fEndY, m_PortalRushRoute.fEndZ));

	return true;
}

// 발탄 왼손 부착 슬롯, 복제 활성 여부와 모델 상태를 확인해 소켓 보기 정보를 준비한다. 출력을 마지막에 교체한다.
// 가상 호출 경로 · IPlayerHandGripSocketSource::Try_Get_PlayerHandGripSocketView(PlayerHandGripTransform.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
bool_t CValtan::Try_Get_PlayerHandGripSocketView(
	const LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot, PLAYER_HAND_GRIP_SOCKET_VIEW& outView) const
{
	// 판단 1. m_pBodyModelCom의 멤버 Get_BoneMatrix에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (LostArk::Shared::PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND != slot || m_isReplicationDormant ||
		nullptr == m_pBodyModelCom || nullptr == m_pTransformCom || !m_pBodyModelCom->Has_Bone(VALTAN_LEFT_HAND_BONE))
	{
		return false;
	}

	float4x4_t presentationRoot{};

	if (!Try_Get_PresentationRootMatrix(&presentationRoot))
	{
		return false;
	}

	PLAYER_HAND_GRIP_SOCKET_VIEW staged{};

	XMStoreFloat4x4(
		&staged.SocketWorld,
		m_pBodyModelCom->Get_BoneMatrix(VALTAN_LEFT_HAND_BONE) * XMLoadFloat4x4(&presentationRoot));
	staged.OwnerYawBasis = *m_pTransformCom->Get_WorldMatrixPtr();
	outView = staged;

	return true;
}

// 왼손 부착 슬롯에 해당하고 저장된 오프셋이 있을 때만 플레이어 손잡이의 로컬 오프셋을 전달한다.
// 가상 호출 경로 · IPlayerHandGripSocketSource::Try_Get_PlayerHandGripLocalOffset(PlayerHandGripTransform.h)에서 선언한 가상 함수로 호출할 때 실제 객체 형식에 따라 이 구현이 선택된다.
bool_t CValtan::Try_Get_PlayerHandGripLocalOffset(
	const LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot, PLAYER_HAND_GRIP_LOCAL_OFFSET& outOffset) const
{
	// 판단 1. m_PlayerHandGripLocalOffset가 비면 뒤에서 값을 꺼낼 수 없다. 값이 없을 때의 결과는 false이다.
	if (LostArk::Shared::PLAYER_ATTACHMENT_SLOT::BOSS_LEFT_HAND != slot || !m_PlayerHandGripLocalOffset.has_value() ||
		!CPlayerHandGripTransform::Is_ValidGripLocalOffset(*m_PlayerHandGripLocalOffset))
	{
		return false;
	}

	outOffset = *m_PlayerHandGripLocalOffset;

	return true;
}

// 판단 1. 장비는 몸체의 골격과 시각 루트를 빌린다. 두 참조가 모두 준비된 뒤에만 연결한다.
HRESULT CValtan::Ready_PartObjects()
{
	if (FAILED(Ready_Body()))
	{
		return E_FAIL;
	}

	if (FAILED(Ready_Weapon()))
	{
		return E_FAIL;
	}

	Ready_ArmorParts();

	return S_OK;
}

HRESULT CValtan::Ready_Body()
{
	CBody_Valtan::BODY_VALTAN_DESC bodyDesc{};

	bodyDesc.pParentMatrix = m_pTransformCom->Get_WorldMatrixPtr();
	bodyDesc.pParentState = &m_iState;
	bodyDesc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
	bodyDesc.strModelPrototypeTag = CLoading_BossValtan::Get_BodyModelPrototypeTag(m_strArchetypeId);
	bodyDesc.pEmissiveOverride = &m_HitFlash;
	bodyDesc.pChargeAfterimageEnabled = &m_ChargeAfterimageEnabled;

	if (FAILED(
			__super::Add_PartObject(
				m_iPrototypeLevelIndex,
				TEXT("Prototype_GameObject_Body_Valtan"),
				BODY_PART_TAG,
				&bodyDesc)))
	{
		return E_FAIL;
	}

	m_pBodyModelCom = dynamic_pointer_cast<CModel>(__super::Get_Component(BODY_PART_TAG, TEXT("Com_Model")));

	m_pBodyVisualRootCom =
		dynamic_pointer_cast<CTransform>(__super::Get_Component(BODY_PART_TAG, g_strTransformComTag));

	// 판단 1. m_pBodyModelCom의 멤버 Enable_RootMotionSuppression에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pBodyModelCom || nullptr == m_pBodyVisualRootCom)
	{
		return E_FAIL;
	}

	/* 제품 발탄의 XYZ 위치는 서버가 보낸다. b_root의
	이동이 수평·수직으로 중복 적용되지 않게 한다. 비네트워크
	도구에서는 빠른 점프의 저작 시각을 확인할 수 있도록 로컬
	Z를 유지한다. 소켓 파츠의 골격은 몸체가 소유한다. */
	m_pBodyModelCom->Enable_RootMotionSuppression(
		ROOT_MOTION_BONE,
		m_isServerAuthoritative ? ROOT_MOTION_LOCK_ALL_AXES : ROOT_MOTION_VERTICAL_AXIS);

	return S_OK;
}

HRESULT CValtan::Ready_Weapon()
{
	CPart_Equipment::PART_EQUIPMENT_DESC weaponDesc{};
	weaponDesc.pParentMatrix = m_pTransformCom->Get_WorldMatrixPtr();
	weaponDesc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
	weaponDesc.strModelTag = CLoading_BossValtan::Get_WeaponModelPrototypeTag(m_strArchetypeId);
	weaponDesc.strShaderTag = TEXT("Prototype_Component_Shader_VtxMeshBinary");
	weaponDesc.pSkeletonModel = m_pBodyModelCom;
	weaponDesc.pSocketBoneName = WEAPON_SOCKET_BONE;
	weaponDesc.pSocketRootMatrix = m_pBodyVisualRootCom->Get_WorldMatrixPtr();
	weaponDesc.strMaterialProfileId = "material.valtan.monster-base.v1";
	weaponDesc.pEmissiveOverride = &m_HitFlash;

	if (FAILED(
			__super::Add_PartObject(
				m_iPrototypeLevelIndex,
				TEXT("Prototype_GameObject_Part_Equipment"),
				WEAPON_PART_TAG,
				&weaponDesc)))
	{
		return E_FAIL;
	}

	return S_OK;
}

void CValtan::Ready_PatternPresentation()
{
	// 판단 1. 풀에서 대기하는 분신은 포즈를 정지한다. 편집용 보스는 카탈로그 위에 선택한 패턴 문서를 연결한다.
	if (m_isReplicationDormant && nullptr != m_pBodyModelCom)
	{
		m_pBodyModelCom->Set_AnimPaused(true);
	}

	string PatternPresentationStatus;

	if (!m_isServerAuthoritative && !Reload_PatternPresentationAuthoring(PatternPresentationStatus))
	{
		OutputDebugStringA(("[Client][Valtan] joined Product presentation isolated; catalog clips remain: " +
							PatternPresentationStatus + "\n")
							   .c_str());
	}
#ifdef _DEBUG
	if (m_isServerAuthoritative)
	{
		Load_PatternHitAreaDebug();
	}
#endif
}

// 장갑판은 몸체의 본 팔레트를 공유한다. 생성에 성공한 부위만 등록하고 파괴 시 개별적으로 숨긴다.
void CValtan::Ready_ArmorParts()
{
	m_ArmorPartTagsByStateMask.clear();

	const BOSS_ACTOR_ENTRY* pActor = CActorCatalog::Find_Boss(m_strArchetypeId);

	// 판단 1. pActor의 멤버 armorParts에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pActor)
	{
		return;
	}

	const size_t armorCount = pActor->armorParts.size();

	m_ArmorPartTagsByStateMask.reserve(armorCount);

	for (const BOSS_ARMOR_PART_ENTRY& armorPart : pActor->armorParts)
	{
		CPart_Equipment::PART_EQUIPMENT_DESC armorDesc{};

		armorDesc.pParentMatrix = m_pTransformCom->Get_WorldMatrixPtr();
		armorDesc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
		armorDesc.strModelTag = Build_ArmorModelPrototypeTag(armorPart.stateMask, m_strArchetypeId);
		armorDesc.strShaderTag = TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
		armorDesc.pSkeletonModel = m_pBodyModelCom;
		/* 소켓 본을 지정하지 않아 장갑판이 몸체 골격에 스키닝된 상태로 유지된다. */
		armorDesc.pSocketBoneName = nullptr;
		armorDesc.pSocketRootMatrix = m_pBodyVisualRootCom->Get_WorldMatrixPtr();
		armorDesc.strMaterialProfileId = "material.valtan.monster-base.v1";
		armorDesc.pEmissiveOverride = &m_HitFlash;

		wstring_t armorPartTag = Build_ArmorPartTag(armorPart.stateMask);

		if (FAILED(
				__super::Add_PartObject(
					m_iPrototypeLevelIndex,
					TEXT("Prototype_GameObject_Part_Equipment"),
					armorPartTag,
					&armorDesc)))
		{
			/* 장갑판 하나의 부착 실패만 기록하고 보스 생성은 계속한다. */
			OutputDebugStringA(("[Client][Valtan] armour part " + armorPart.partId + " failed to attach.\n").c_str());
			continue;
		}

		m_ArmorPartTagsByStateMask.emplace(armorPart.stateMask, move(armorPartTag));
	}

	OutputDebugStringA(("[Client][Valtan] armour parts attached: " + to_string(m_ArmorPartTagsByStateMask.size()) +
						" / catalog " + to_string(pActor->armorParts.size()) + "\n")
						   .c_str());
}

// 호출 위치 · CValtan::Stage_LocalPatternAuthoringPreview
bool_t CValtan::Replace_PresentationPartGroup(
	const string_view presentationArchetypeId, string& strOutStatus, const Client::VALTAN_PATTERN_VIEW* requiredPattern)
{
	strOutStatus.clear();

	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (presentationArchetypeId.empty())
	{
		strOutStatus = "Valtan presentation part archetype is empty.";
		return false;
	}

	if (m_strPresentationPartArchetypeId == presentationArchetypeId)
	{
		return true;
	}

	const BOSS_ACTOR_ENTRY* pActor = CActorCatalog::Find_Boss(presentationArchetypeId);

	// 판단 2. pActor의 멤버 armorParts에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pActor || pActor->clientPresentationId != "boss.valtan.client.v1")
	{
		strOutStatus =
			"Valtan presentation part catalog entry is unavailable: " + string(presentationArchetypeId) + ".";
		return false;
	}

	// 판단 3. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!CLoading_BossValtan::Is_Ready(m_iPrototypeLevelIndex, presentationArchetypeId) &&
		FAILED(
			CLoading_BossValtan::Ensure_Prototypes(
				m_pDevice,
				m_pContext,
				m_iPrototypeLevelIndex,
				presentationArchetypeId)))
	{
		strOutStatus = "Valtan presentation part resources are unavailable: " + string(presentationArchetypeId) + ".";
		return false;
	}

	PART_OBJECT_MAP StagedParts;
	unordered_map<uint32_t, wstring_t> StagedArmorPartTags;
	string StagedPresentationArchetypeId(presentationArchetypeId);

	CBody_Valtan::BODY_VALTAN_DESC bodyDesc{};
	bodyDesc.pParentMatrix = m_pTransformCom->Get_WorldMatrixPtr();
	bodyDesc.pParentState = &m_iState;
	bodyDesc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
	bodyDesc.strModelPrototypeTag = CLoading_BossValtan::Get_BodyModelPrototypeTag(presentationArchetypeId);
	bodyDesc.pEmissiveOverride = &m_HitFlash;
	bodyDesc.pChargeAfterimageEnabled = &m_ChargeAfterimageEnabled;
	shared_ptr<CPartObject> StagedBodyPart;

	if (FAILED(
			__super::Clone_PartObject(
				m_iPrototypeLevelIndex,
				TEXT("Prototype_GameObject_Body_Valtan"),
				&bodyDesc,
				StagedBodyPart)))
	{
		strOutStatus = "Valtan presentation body clone failed: " + string(presentationArchetypeId) + ".";
		return false;
	}

	const shared_ptr<CModel> StagedBodyModel =
		dynamic_pointer_cast<CModel>(StagedBodyPart->Get_Component(TEXT("Com_Model")));
	const shared_ptr<CTransform> StagedBodyVisualRoot =
		dynamic_pointer_cast<CTransform>(StagedBodyPart->Get_Component(g_strTransformComTag));

	if (nullptr == StagedBodyModel || nullptr == StagedBodyVisualRoot)
	{
		strOutStatus = "Valtan presentation body components are incomplete: " + string(presentationArchetypeId) + ".";
		return false;
	}

	if (requiredPattern)
	{
		// 판단 4. clips에 넣을 값은 requiredPattern->Stages의 각 항목에서 가져온다.
		for (const auto& stage : requiredPattern->Stages)
		{
			vector<Client::BOSS_PATTERN_ANIMATION_CLIP> clips;

			// 판단 4-1. clips에 넣을 값은 stage.ClipOccurrences의 각 항목에서 가져온다.
			for (const auto& source : stage.ClipOccurrences)
			{
				Client::BOSS_PATTERN_ANIMATION_CLIP clip;
				clip.strClipName = source.strClipName;
				clip.iSourceStartMs = source.iSourceStartMs;
				clip.iPlayMs = source.iPlayMs;
				clip.fPlayRate = source.fPlayRate;
				clip.bLoop = source.bLoop;
				clips.push_back(move(clip));
			}

			vector<Client::ACTION_PRESENTATION_CLIP_TIMING> timings;

			if (!stage.bSuppressAnimation && !Build_PatternTimeline(
												 StagedBodyModel,
												 span<const Client::BOSS_PATTERN_ANIMATION_CLIP>(clips),
												 timings))
			{
				strOutStatus = "Authored phase model rejected the clip/source clock for " + stage.strActionId + ".";
				return false;
			}

			for (const auto& cue : stage.ProductCues)
			{
				if (!Is_ArenaCenterCueAnchor(cue.strAnchorSlotId) &&
					!Is_PatternTargetSnapshotCueAnchor(cue.strAnchorSlotId) &&
					!Is_PatternLandingSnapshotCueAnchor(cue.strAnchorSlotId) && !Is_MapCueAnchor(cue.strAnchorSlotId) &&
					"root" != cue.strAnchorSlotId && !StagedBodyModel->Has_Bone(cue.strAnchorSlotId.c_str()))
				{
					strOutStatus = "Authored phase model has no Effect anchor: " + cue.strAnchorSlotId + ".";
					return false;
				}
			}
		}
	}

	StagedBodyModel->Enable_RootMotionSuppression(
		ROOT_MOTION_BONE,
		m_isServerAuthoritative ? ROOT_MOTION_LOCK_ALL_AXES : ROOT_MOTION_VERTICAL_AXIS);
	StagedParts.emplace(BODY_PART_TAG, StagedBodyPart);

	CPart_Equipment::PART_EQUIPMENT_DESC weaponDesc{};
	weaponDesc.pParentMatrix = m_pTransformCom->Get_WorldMatrixPtr();
	weaponDesc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
	weaponDesc.strModelTag = CLoading_BossValtan::Get_WeaponModelPrototypeTag(presentationArchetypeId);
	weaponDesc.strShaderTag = TEXT("Prototype_Component_Shader_VtxMeshBinary");
	weaponDesc.pSkeletonModel = StagedBodyModel;
	weaponDesc.pSocketBoneName = WEAPON_SOCKET_BONE;
	weaponDesc.pSocketRootMatrix = StagedBodyVisualRoot->Get_WorldMatrixPtr();
	weaponDesc.strMaterialProfileId = "material.valtan.monster-base.v1";
	weaponDesc.pEmissiveOverride = &m_HitFlash;
	shared_ptr<CPartObject> StagedWeaponPart;

	if (FAILED(
			__super::Clone_PartObject(
				m_iPrototypeLevelIndex,
				TEXT("Prototype_GameObject_Part_Equipment"),
				&weaponDesc,
				StagedWeaponPart)) ||
		nullptr == dynamic_pointer_cast<CPart_Equipment>(StagedWeaponPart))
	{
		strOutStatus = "Valtan presentation weapon clone failed: " + string(presentationArchetypeId) + ".";
		return false;
	}

	StagedParts.emplace(WEAPON_PART_TAG, StagedWeaponPart);

	StagedArmorPartTags.reserve(pActor->armorParts.size());

	for (const BOSS_ARMOR_PART_ENTRY& armorPart : pActor->armorParts)
	{
		CPart_Equipment::PART_EQUIPMENT_DESC armorDesc{};
		armorDesc.pParentMatrix = m_pTransformCom->Get_WorldMatrixPtr();
		armorDesc.iPrototypeLevelIndex = m_iPrototypeLevelIndex;
		armorDesc.strModelTag = Build_ArmorModelPrototypeTag(armorPart.stateMask, presentationArchetypeId);
		armorDesc.strShaderTag = TEXT("Prototype_Component_Shader_VtxAnimMeshBinary");
		armorDesc.pSkeletonModel = StagedBodyModel;
		armorDesc.pSocketBoneName = nullptr;
		armorDesc.pSocketRootMatrix = StagedBodyVisualRoot->Get_WorldMatrixPtr();
		armorDesc.strMaterialProfileId = "material.valtan.monster-base.v1";
		armorDesc.pEmissiveOverride = &m_HitFlash;

		const wstring_t armorPartTag = Build_ArmorPartTag(armorPart.stateMask);
		shared_ptr<CPartObject> StagedArmorPart;

		// 판단 5. StagedParts의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (FAILED(
				__super::Clone_PartObject(
					m_iPrototypeLevelIndex,
					TEXT("Prototype_GameObject_Part_Equipment"),
					&armorDesc,
					StagedArmorPart)) ||
			nullptr == dynamic_pointer_cast<CPart_Equipment>(StagedArmorPart) ||
			!StagedParts.emplace(armorPartTag, StagedArmorPart).second ||
			!StagedArmorPartTags.emplace(armorPart.stateMask, armorPartTag).second)
		{
			strOutStatus = "Valtan presentation armour group clone failed: " + armorPart.partId + ".";
			return false;
		}
	}

	/* 몸체·무기·방어구는 준비를 모두 마친 뒤 한 그룹으로
	   교체한다. 리소스나 복제 실패는 앞에서
	   반환하므로 기존 파츠 맵과 컴포넌트 포인터가 유지된다. */
	if (FAILED(__super::Replace_PartObjectGroup(TEXT("Part_"), move(StagedParts))))
	{
		strOutStatus = "Valtan presentation part group commit failed: " + string(presentationArchetypeId) + ".";
		return false;
	}

	Stop_DefaultParticles();
	m_pBodyModelCom = StagedBodyModel;
	m_pBodyVisualRootCom = StagedBodyVisualRoot;
	m_ArmorPartTagsByStateMask = move(StagedArmorPartTags);
	m_strPresentationPartArchetypeId = move(StagedPresentationArchetypeId);
	strOutStatus = "Committed Valtan presentation part group: " + m_strPresentationPartArchetypeId + ".";

	return true;
}

// 호출 위치 · CValtan::Refresh_ArmorPartVisibility
// 지정한 방어구 부위의 실제 표시 여부를 변경한다.
void CValtan::Set_ArmorPartVisible(const uint32_t iStateMask, const bool_t isVisible)
{
	const auto tag = m_ArmorPartTagsByStateMask.find(iStateMask);

	if (tag == m_ArmorPartTagsByStateMask.end())
	{
		return;
	}

	const auto pPart = dynamic_cast<CPart_Equipment*>(__super::Find_PartObject(tag->second));

	// 판단 1. pPart의 참조를 얻은 경우에만 멤버 Set_Visible에 접근한다.
	if (nullptr != pPart)
	{
		pPart->Set_Visible(isVisible);
	}
}

void CValtan::Refresh_ArmorPartVisibility()
{
	const BOSS_ACTOR_ENTRY* pActor = CActorCatalog::Find_Boss(m_strArchetypeId);

	// 판단 1. pActor의 멤버 armorParts에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pActor)
	{
		return;
	}

	/* 장갑판은 월드 엔티티 내구도의 파괴 비트와
	   보스 전투 상태의 생존 마스크가 모두
	   착용을 나타낼 때만 보인다. 어느 쪽이
	   먼저 파괴해도 숨기며 다른 쪽의 오래된
	   값으로 다시 표시하지 않는다. */
	uint32_t plateIndex = 0u;

	for (const BOSS_ARMOR_PART_ENTRY& armorPart : pActor->armorParts)
	{
		const bool_t brokenByDurability = 0u != (m_iBrokenArmorMask & (1u << plateIndex));
		const bool_t aliveInCombatState =
			!m_hasBossCombatState || 0u != (m_BossCombatState.iAlivePartMask & armorPart.stateMask);

		Set_ArmorPartVisible(armorPart.stateMask, aliveInCombatState && !brokenByDurability);
		++plateIndex;
	}
}

// 호출 위치 · CValtan::Initialize
// 발탄 인스턴스에 필요한 변환·모델 등 컴포넌트를 연결한다.
HRESULT CValtan::Ready_Components(const f32_t collisionRadius)
{
	// 판단 1. 충돌 반경이 양수인 배치만 월드 엔티티 콜라이더를 만든다. 내비게이션 원형이 없는 배치도 유효하므로 빈
	// 태그로 컴포넌트를 요청하지 않는다.
	if (collisionRadius > 0.f)
	{
		Engine::CBounding_Sphere::BOUNDING_SPHERE_DESC colliderDesc{};
		colliderDesc.vCenter = float3_t(0.f, collisionRadius, 0.f);
		colliderDesc.fRadius = collisionRadius;

		if (FAILED(
				__super::Add_Component(
					m_iPrototypeLevelIndex,
					TEXT("Prototype_Component_Collider_WorldEntity"),
					TEXT("Com_CombatCollider"),
					m_pColliderCom,
					&colliderDesc)))
		{
			return E_FAIL;
		}
	}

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

// HasStageEnvironmentOwners의 load를 호출해 그 결과를 반환한다.
bool CValtan::Has_StageEnvironmentOwners()
{
	return HasStageEnvironmentOwners.load();
}

void CValtan::Collect_StageEnvironmentSamples(vector<BOSS_STAGE_ENVIRONMENT_SAMPLE>& samples)
{
	samples.clear();

	const lock_guard lock(StageEnvironmentOwnersMutex);

	// 판단 1. StageEnvironmentOwners에서 원소를 지우면 기존 반복자는 무효가 된다. erase가 반환한 다음 위치를 it에 이어 받는다.
	for (auto it = StageEnvironmentOwners.begin(); it != StageEnvironmentOwners.end();)
	{
		const auto actor = it->second.lock();

		// 판단 1-1. actor의 멤버 m_isServerAuthoritative에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
		if (!actor)
		{
			it = StageEnvironmentOwners.erase(it);
			continue;
		}

		++it;

		const bool local = !actor->m_isServerAuthoritative && actor->m_bLocalPatternAuthoringPreview;

		if ((!local && !actor->m_isServerAuthoritative) || actor->m_isReplicationDormant ||
			actor->m_DeathPresentationClock.Has_Started())
		{
			continue;
		}

		const auto& action = local ? actor->m_strLocalPreviewActionId : actor->m_strServerActionId;
		const auto& environments = local ? actor->m_LocalStageEnvironments : actor->m_StageEnvironments;
		const auto found = environments.find(action);

		// 판단 1-2. environments의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (found == environments.end())
		{
			continue;
		}

		auto sample = found->second;

		if (sample.SceneProfileOccurrences.empty() && sample.LightOccurrences.empty() &&
			sample.CameraInvocations.empty())
		{
			continue;
		}

		if (!actor->Try_Get_PresentationRootMatrix(&sample.Root))
		{
			continue;
		}

		sample.strOwnerKey = to_string(reinterpret_cast<uintptr_t>(actor.get()));
		sample.strActionId = action;
		sample.bPreview = local;
		sample.fClockMs = local ? actor->m_fLocalStageEnvironmentClockMs : actor->m_fServerActionAgeSeconds * 1000.f;
		samples.push_back(move(sample));
	}

	if (StageEnvironmentOwners.empty())
	{
		HasStageEnvironmentOwners.store(false);
	}
}

// 등록된 환경 소유자를 확인해 현재 활성인 단계 카메라 연출을 수집한다.
bool_t CValtan::Get_ActiveStageCameraInvocations(string_view actionId, vector<BOSS_STAGE_CAMERA_SAMPLE>& cameras)
{
	const lock_guard lock(StageEnvironmentOwnersMutex);

	// 판단 1. StageEnvironmentOwners의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const auto& [key, weak] : StageEnvironmentOwners)
	{
		// 판단 1-1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (const auto actor = weak.lock(); actor && actor->m_isServerAuthoritative && !actor->m_isReplicationDormant &&
											actor->m_strServerActionId == actionId)
		{
			const auto found = actor->m_StageEnvironments.find(string(actionId));

			if (found != actor->m_StageEnvironments.end() && found->second.bHasCameraInvocations)
			{
				cameras = found->second.CameraInvocations;
				return true;
			}
		}
	}

	return false;
}

// 해당 발탄 인스턴스의 단계 환경 연출을 조회할 수 있도록 소유자 등록을 갱신한다.
void CValtan::Register_StageEnvironmentOwner()
{
	const lock_guard lock(StageEnvironmentOwnersMutex);
	StageEnvironmentOwners[this] = static_pointer_cast<CValtan>(shared_from_this());
	HasStageEnvironmentOwners.store(true);
}

// pDevice, pContext를 기반 클래스 CContainerObject의 생성자에 그대로 넘긴다. 공통 인스턴스 상태의 초기화는 기반 클래스가 맡는다.
CValtan::CValtan(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CContainerObject{pDevice, pContext}
{
}

CValtan::~CValtan()
{
	Stop_LocalPatternCombatObjectPreview();
	Stop_DefaultParticles();

	// 길이가 정해진 M09 음원에는 원본의 Stop 사건과 페이드가 들어 있다.
	// 배우 퇴장 시 이 음원을 끊지 않는다. 레벨에서 나갈 때는 음악도 멈춘다.
	if (m_isRaidBgmEnabled && RAID_BGM_STATE::NONE != m_eRaidBgmState &&
		(RAID_BGM_STATE::M09_DEATH != m_eRaidBgmState || !m_DeathPresentationClock.Has_Started() ||
		 !m_DeathPresentationClock.Is_Complete()) &&
		m_iRaidBgmOwnershipGeneration == g_iRaidBgmOwnershipGeneration)
	{
		CGameInstance::Get().Stop_Music();
	}
}

// 이 구현은 추가 준비 없이 S_OK를 돌려준다. 호출자는 이 단계를 성공으로 처리한다.
HRESULT CValtan::Initialize_Prototype()
{
	return S_OK;
}

// Clone 1회에 사용할 사본에서만 기본 이동 속도를 보완한다. 원본 스폰 명령은 수정하지 않는다.
HRESULT CValtan::Initialize(void* pArg)
{
	// 판단 1. 보스 종류에 맞는 소유자와 복제 모드가 확정되기 전에 컴포넌트를 만들지 않는다.
	if (nullptr == pArg)
	{
		return E_INVALIDARG;
	}

	VALTAN_DESC desc = *static_cast<VALTAN_DESC*>(pArg);

	if (!Prepare_Descriptor(desc))
	{
		return E_INVALIDARG;
	}

	if (FAILED(__super::Initialize(&desc)))
	{
		return E_FAIL;
	}

	m_pTransformCom->Scale(desc.fScale, desc.fScale, desc.fScale);

	m_pTransformCom->Set_State(STATE::POSITION, XMVectorSet(desc.vPosition.x, desc.vPosition.y, desc.vPosition.z, 1.f));

	if (!isfinite(desc.fCollisionRadius) || desc.fCollisionRadius < 0.f)
	{
		return E_INVALIDARG;
	}

	// 판단 2. 먼저 부모의 충돌 중심을 확정해야 같은 위치에 파츠와 패턴을 배치할 수 있다.
	if (FAILED(Ready_Components(desc.fCollisionRadius)))
	{
		return E_FAIL;
	}

	if (nullptr != m_pColliderCom)
	{
		m_pColliderCom->Update(XMMatrixTranslationFromVector(m_pTransformCom->Get_State(STATE::POSITION)));
	}

	if (FAILED(Ready_PartObjects()))
	{
		return E_FAIL;
	}

	Ready_PatternPresentation();

	return S_OK;
}

bool CValtan::Prepare_Descriptor(VALTAN_DESC& desc)
{
	// 판단 1. 네트워크 분신만 소유 보스 ID를 갖는다. 풀 대기는 그 분신에만 허용한다.
	const BOSS_ACTOR_ENTRY* actor = CActorCatalog::Find_Boss(desc.strArchetypeId);

	if (!actor || actor->clientPresentationId != "boss.valtan.client.v1")
	{
		return false;
	}

	const bool isGhost = desc.strArchetypeId == "BOSS_VALTAN_GHOST";
	const bool hasOwner = desc.iOwnerBossNetEntityId != LostArk::Shared::INVALID_NET_ENTITY_ID;

	if (desc.isServerAuthoritative && isGhost != hasOwner)
	{
		return false;
	}

	if (desc.bStartReplicationDormant && (!desc.isServerAuthoritative || !isGhost))
	{
		return false;
	}

	// 판단 1-1. 범위 비교만으로는 NaN을 거를 수 없어 배율이 유한한지도 확인한다.
	if (!isfinite(desc.fScale) || desc.fScale <= 0.f || desc.fScale > 100.f)
	{
		return false;
	}

	// 판단 2. 속도 기본값은 부모 Transform과 로컬 추적에 같은 값이 전달되어야 한다.
	if (desc.fSpeedPerSec <= 0.f)
	{
		desc.fSpeedPerSec = 3.f;
	}

	if (desc.fRotationPerSec <= 0.f)
	{
		desc.fRotationPerSec = 180.f;
	}

	m_fMoveSpeed = desc.fSpeedPerSec;
	m_iPrototypeLevelIndex = desc.iPrototypeLevelIndex;
	m_isServerAuthoritative = desc.isServerAuthoritative;
	m_isReplicationDormant = desc.bStartReplicationDormant;
	m_strArchetypeId = desc.strArchetypeId;
	m_strPresentationPartArchetypeId = desc.strArchetypeId;
	m_iOwnerBossNetEntityId = desc.iOwnerBossNetEntityId;
	m_isRaidBgmEnabled = m_isServerAuthoritative && LostArk::Shared::INVALID_NET_ENTITY_ID == m_iOwnerBossNetEntityId &&
						 ETOUI(LEVEL::VALTAN_ARENA) == m_iPrototypeLevelIndex;
	m_pTargetTransform = desc.pTargetTransform;

	if (nullptr != desc.pNavigationPrototypeTag)
	{
		m_strNavigationPrototypeTag = desc.pNavigationPrototypeTag;
	}

	return true;
}

// 발탄의 엔진 원형 후보를 만들고 원형 초기화까지 성공한 객체만 반환한다.
unique_ptr<CValtan> CValtan::Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
{
	auto pInstance = unique_ptr<CValtan>(new CValtan(pDevice, pContext));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize_Prototype()))
	{
		OutputDebugStringA("[Client][Valtan] Create failed.\n");
		return nullptr;
	}

	return pInstance;
}

// Prototype_Manager.cpp의 CPrototype_Manager::Clone_Prototype이 원형 태그를 찾은 뒤 가상 호출한다. pArg는 이번 인스턴스의 초기화 입력이다.
shared_ptr<CPrototype> CValtan::Clone(void* pArg)
{
	auto pInstance = shared_ptr<CValtan>(new CValtan(*this));

	// 판단 1. 호출자가 받을 포인터는 초기화까지 마친 객체를 뜻한다. 초기화 실패는 빈 포인터로 전달한다.
	if (FAILED(pInstance->Initialize(pArg)))
	{
		OutputDebugStringA("[Client][Valtan] Clone failed.\n");
		return nullptr;
	}

	return pInstance;
}

NS_END
