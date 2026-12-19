#pragma once

#include "Client_Defines.h"
#include "ActionPresentationTimeline.h"
#include "Loading_CharacterEffectCue.h"
#include "ContainerObject.h"
#include "CharacterDataFormat.h"
#include "CharacterSpec.h"
#include "SkeletalAfterimage.h"
#include "DeferredMaterialRenderUtils.h"
#include "EstherActionSoundCueDocument.h"
#include "FaceCustomizeApplier.h"
#include "FaceMorphApplier.h"
#include "NavPathFollower.h"
#include "PlayerHandGripTransform.h"
#include "Network/PacketMessages.h"
#include "LocalMovePrediction.h"

NS_BEGIN(Engine)
class CModel;
class CNavigation;
class CCollider;
class CProfiler;
class CTransform;
NS_END

NS_BEGIN(Client)

struct VEHICLE_ACTOR_ENTRY;
struct VEHICLE_RIDER_ENTRY;
struct VEHICLE_SKILL_ENTRY;
struct VEHICLE_LIFETIME_EFFECT_CUE;

struct EFFECT_PENDING_SPAWN_ADMISSION;

// 이동의 기본 위치와 그 위의 부착·연출은 서로 다른 수명을 갖는다.
// Character.cpp의 CCharacter::Update_Transform의 매개변수 형식으로 쓰인다.
struct CHARACTER_TRANSFORM_STATE final
{
	enum class SOURCE : uint8_t
	{
		LOCAL_PATH,
		NETWORK_SNAPSHOT,
		LOCAL_PREDICTION
	};
	enum class GRIP : uint8_t
	{
		NONE,
		ATTACHED,
		RELEASING
	};

	SOURCE source = SOURCE::LOCAL_PATH;
	GRIP grip = GRIP::NONE;
	bool locallyControlled{}, localPath{}, moveHandoff{}, cutsceneOverride{};
};

// 스킬과 넘어짐의 시계는 함께 진행할 수 있다. 파츠 갱신 뒤의 탑승 자세와
// 레벨 복제 뒤의 컷신 자세를 각각 그 시점에 적용한다.
// Character.cpp의 CCharacter::Update_Animation의 매개변수 형식으로 쓰인다.
struct CHARACTER_ANIMATION_STATE final
{
	enum class PART_POSE : uint8_t
	{
		BODY,
		FLIGHT_RIDER
	};

	LostArk::Shared::PLAYER_ACTION_STATE action = LostArk::Shared::PLAYER_ACTION_STATE::NONE;
	PART_POSE partPose = PART_POSE::BODY;
	bool moving{}, skillChain{}, knockdown{}, cutsceneAnimation{}, waterGunCast{}, pendingWaterGunSounds{};
};

// 외형 효과는 겹칠 수 있어 그대로 보관하고, 월드에 제출할 파츠 집합만 한 가지로 정한다.
// Character.cpp의 CCharacter::Update_Late에서 참조하는 자료형이다.
struct CHARACTER_APPEARANCE_STATE final
{
	enum class WORLD_PARTS : uint8_t
	{
		CHARACTER,
		SHIP_ONLY,
		HIDDEN
	};

	WORLD_PARTS worldParts = WORLD_PARTS::CHARACTER;
	bool mounted{}, ship{}, mario{}, maze{}, waterGun{}, creationPreview{};
};

// Character.cpp의 CCharacter::Build_PresentationState에서 지역 선언에 쓰는 형식이다.
struct CHARACTER_PRESENTATION_STATE final
{
	CHARACTER_TRANSFORM_STATE transform;
	CHARACTER_ANIMATION_STATE animation;
	CHARACTER_APPEARANCE_STATE appearance;
};

// 직업별 장비·클립 정의를 공통 캐릭터에 적용한다. 입력은 Controller, 승인된 상태는 복제 경로가 소유한다.
class CCharacter final : public CContainerObject
{
public:
	/* 서버가 승인한 스킬 하나의 연출 체인이다. ACTIVE는 저작 순서대로 모든 클립을
	재생한다. COMBO는 복제된 서버 comboStage가 바뀔 때만 다음 단계로 넘어간다. */
	// Character_Animation.cpp의 CCharacter::Load_ClipChains에서 지역 선언에 쓰고, CCharacter::Start_Clip에서 매개변수로 받는다.
	struct CLIP_STEP
	{
		string clip;
		uint32_t playMs = 0u;
		f32_t playRate = 1.f;
		bool_t loop = false;
		uint32_t sourceStartMs = 0u;
	};

	/* 각 단계는 자신의 클립을 연속 재생한다. ACTIVE는 단계 하나의 전체 체인을
	끝까지 재생한다. 여러 단계로 나뉜 스킬은 서버 콤보 단계마다 체인을 하나씩 가지며,
	현재 단계의 마지막 클립에서 다음 단계를 기다린다. */
	// Character_Animation.cpp의 CCharacter::Load_ClipChains에서 지역 선언에 쓰는 형식이다.
	struct CLIP_STAGE
	{
		vector<CLIP_STEP> clips;
	};

	// Character_Animation.cpp의 CCharacter::Play_Skill에서 지역 선언에 쓰는 형식이다.
	struct CLIP_CHAIN
	{
		int32_t iSkillId = {};
		bool_t isServerStaged = false;
		vector<CLIP_STAGE> stages;
	};

	/* 장비 표현 서비스가 런타임 복제에 필요한 값을 준비한다. 카탈로그의
		고정 ID는 CContainerObject 밖에서 관리한다. 이 구조체는
		한 번에 복제할 수 있도록 검증된 프로토타입과 부착 정보만 전달한다. */
	// Character_Equipment.cpp의 CCharacter::Apply_EquipmentPreview에서 참조하는 자료형이다.
	struct EQUIPMENT_PREVIEW_PART_DESC
	{
		string runtimePartId;
		wstring_t modelPrototypeTag;
		bool_t isSocketed = false;
		bool_t isWeaponPart = false;
		string socketBoneId;
		f32_t socketYawDegrees = 0.f;
		LostArk::Shared::PLAYER_STANCE_ID requiredStance = LostArk::Shared::PLAYER_STANCE_ID::NONE;
		uint32_t hiddenMeshMask = 0u;
	};

public:
	// 캐릭터 생성 시 원형 레벨, 캐릭터 명세와 화면에 표현할 직업을 넘긴다. 전달 직업이 END인 경우 명세의 직업을 사용한다.
	typedef struct tagCharacterDesc : public CContainerObject::CONTAINEROBJECT_DESC
	{
		uint32_t iPrototypeLevelIndex = {};
		const CHARACTER_SPEC* pSpec = {nullptr};
		/* 이 캐릭터가 표현할 서버 직업이다. END면 명세에 선언된
		직업을 쓴다. 쿠크세이튼 광대처럼 자체 직업이 없는 외형은
		착용자의 직업을 넘겨 퀵슬롯과 스킬 문서를 찾게 한다. */
		CHARACTER_CLASS_ID eCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
		const tchar_t* pNavigationPrototypeTag = {nullptr};
		float3_t vPosition = {};

		string strNickName;
		/* 캐릭터 생성에서 선택한 음성 유형(1..8)이다. 서버가 스폰 정보와 함께 복제한다. */
		uint8_t iVoiceType = {1u};
		bool_t isLocallyControlled = {false};
	} CHARACTER_DESC;

public:
	// 소유 객체의 m_PresentationState에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CDevTool_Manager::Render_DeveloperTools(DeveloperHubPanel.cpp)
	const CHARACTER_PRESENTATION_STATE& Read_PresentationState() const
	{
		return m_PresentationState;
	}

	// 재정의하는 가상 함수 · CGameObject::Update
	virtual void Update(f32_t fTimeDelta) override;
	virtual void Update_Late(f32_t fTimeDelta) override;
	virtual HRESULT Render() override;
	/* 캐릭터 정보 창 초상화는 CPipeLine에 미리보기 카메라를 바인딩한
	뒤 전용 타깃에 모든 파츠를 포워드 패스로 다시 그린다. 일반
	프레임의 파츠 등록은 계속 Update_Late가 담당한다. */
	/* 이 그리기에서만 iAvatarOverrideKinds에
	포함된 종류(1 << ETOUI(EQUIPMENT_SLOT_KIND))의 표시를
	덮어쓴다. 같은 비트가 iAvatarHiddenKinds에 있으면 숨기고
	없으면 표시한다. 나머지는 실제 장비 상태를 따른다. 정보 창 눈 버튼과
	아바타 도감 착용 미리보기가 사용하며 그린 직후 파츠 표시를 복원한다.
	실제 장착·해제는 Set_AvatarPartVisible이 처리한다. */
	// 호출 위치 · CharacterPortraitRenderer.cpp의 CCharacterPortraitRenderer::Render 내부 처리
	HRESULT Render_PreviewParts(
		uint32_t iSkinnedPassIndex,
		uint32_t iSocketedPassIndex,
		uint32_t iAvatarOverrideKinds = 0u,
		uint32_t iAvatarHiddenKinds = 0u,
		RENDERGROUP group = RENDERGROUP::NONBLEND,
		ID3D11BlendState* pCoverageBlend = nullptr);

public:
	// 대표 호출 위치 · CharacterOutfitApplier.cpp의 CCharacterOutfitApplier::Apply
	// m_pSpec에 보관한 포인터 값을 반환한다. 이 조회는 가리키는 자원의 소유권을 옮기지 않는다.
	const CHARACTER_SPEC* Get_Spec() const
	{
		return m_pSpec;
	}

	/* 생성 인자에 직업이 지정되면 그 값을 쓰고, 그 밖에는 명세의 직업을 서버 복제 직업으로 사용한다. */
	// 대표 호출 위치 · CharacterSelectShowcase.cpp의 CCharacterSelectShowcase::Show (반환값을 characterClass에 저장)
	CHARACTER_CLASS_ID Get_CharacterClass() const
	{
		return m_eCharacterClass;
	}

	/* 직업 명세의 아바타 파츠(EQUIPMENT_SLOT_KIND::AVATAR_HEAD,
	AVATAR_ARMOR)를 실제 월드 캐릭터에 장착하거나 해제한다.
	숨기면 아바타가 덮고 있던 기본 파츠가 월드와 초상화에 다시 보인다. 캐릭터 정보
	창의 눈 버튼은 Render_PreviewParts에 미리보기 마스크만
	전달한다. 명세에 해당 종류가 없으면 조회는 false이고 설정은 무시한다. */
	// 대표 호출 위치 · Character_Equipment.cpp의 CCharacter::Is_AvatarPartVisible
	bool_t Has_AvatarPart(EQUIPMENT_SLOT_KIND eKind) const;
	// 대표 호출 위치 · Character_Equipment.cpp의 CCharacter::Set_CreationPreviewActive (eKind에 EQUIPMENT_SLOT_KIND::AVATAR_HEAD 전달)
	bool_t Is_AvatarPartVisible(EQUIPMENT_SLOT_KIND eKind) const;
	// 대표 호출 위치 · Character_Equipment.cpp의 CCharacter::Set_CreationPreviewActive (eKind에 EQUIPMENT_SLOT_KIND::AVATAR_HEAD 전달)
	void Set_AvatarPartVisible(EQUIPMENT_SLOT_KIND eKind, bool_t isVisible);
	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Update_ActionList (반환값을 pBody에 저장)
	shared_ptr<Engine::CModel> Get_BodyModel() const;
	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Spawn_Immediate 내부 처리
	// staged의 값을 출력 참조 output로 옮긴다.
	bool Collect_PresentationAfterimageModels(uint32_t sourcePartType, vector<CSkeletalAfterimage::MODEL_VIEW>& output);
	/* 실제로 보이는 배율은 카탈로그에서 승인한 배율과 현재 맵의 크기 설정을
	곱한 값이다. 본 공간 측정, 몸체와 장비의 루트가 같은 배율을 사용한다. */
	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Update_SubjectMetrics
	f32_t Get_PresentationScale() const;
	// 현재 맵의 표시 설정은 로컬·원격 캐릭터와 이후에 스폰되는 캐릭터에
	// 함께 적용한다. 게임플레이 위치와 충돌은 서버 값을 따른다.
	// 대표 호출 위치 · Level_Development.cpp의 CLevel_Development::Ready_Camera
	static bool_t Set_MapPresentationSizeProfile(const struct ARENA_CAMERA_PROFILE& profile);

	// 이 객체에 저장된 m_fPresentationScale 값을 반환한다.
	f32_t Get_CatalogPresentationScale() const
	{
		return m_fPresentationScale;
	}

	bool_t Set_PresentationSizeMultiplier(f32_t multiplier);

	// 호출 위치 · CharacterOutfitApplier.cpp의 CCharacterOutfitApplier::Apply (반환값을 iLevel에 저장)
	// 이 객체에 저장된 m_iPrototypeLevelIndex 값을 반환한다.
	uint32_t Get_PrototypeLevelIndex() const
	{
		return m_iPrototypeLevelIndex;
	}

	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Update
	// m_pTransformCom의 shared_ptr를 복사해 넘긴다. 호출 측이 함께 소유하는 동안 대상 수명이 유지된다.
	shared_ptr<Engine::CTransform> Get_Transform() const
	{
		return m_pTransformCom;
	}

	/* 몸체·장비·소켓과 자세를 읽는 코드가 공유하는 표현 전용 루트다. */
	// 대표 호출 위치 · Character.cpp의 CCharacter::Update_PresentationRootMatrix
	bool_t Try_Get_PresentationRootMatrix(float4x4_t* pOut) const;
	/* 탑승 중인 탈것 파츠의 모델과 월드 행렬을 조회한다. 도보 상태에서는 각각 null과 false를 반환한다. */
	// 호출 위치 · Effect_Presentation.cpp의 EFFECT_OWNER_VIEW::Get_Model
	shared_ptr<Engine::CModel> Get_VehicleModel() const;
	// 호출 위치 · Effect_Presentation.cpp의 EFFECT_OWNER_VIEW::Try_Get_PresentationRoot
	bool_t Try_Get_VehicleWorldMatrix(float4x4_t& outWorld) const;
	f32_t Get_VehicleDirectionalBrightness() const;
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Update_PresentationOwnerControls
	void Apply_PresentationOwnerControls(
		uint64_t token, const vector<EFFECT_OWNER_CONTROL_DESC>& controls, f32_t time, bool_t preview);
	// 호출 위치 · Effect_Object.cpp의 CEffectObject::Release_PresentationOwnerControls
	void Remove_PresentationOwnerControls(uint64_t token);
	// 호출 위치 · ScenePresentation.cpp의 CScenePresentation::Update_CameraEnvironment
	bool_t Get_PresentationDirectionalControl(f32_t& brightness, float4_t& color) const;

	// 소유 객체의 m_strNickName에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CAvatarBookWindowView::Update(AvatarBookWindowView.cpp)
	const string& Get_NickName() const
	{
		return m_strNickName;
	}

	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Prepare_FrameCamera (actionStartTick에 effect.iActionStartTick 전달)
	// 0이 아닌 액션 시작 틱을 현재 추적 중인 효과 액션의 시작 틱·스킬 상태와 대조해 오래된 효과 입력을 구분한다.
	bool_t Is_EffectActionCurrent(const uint32_t actionStartTick) const
	{
		return actionStartTick != 0u &&
			   ((actionStartTick == m_iEffectActionStartTick &&
				 m_iCurrentEffectSkillId != LostArk::Shared::INVALID_SKILL_ID) ||
				(m_eNetworkAction == LostArk::Shared::PLAYER_ACTION_STATE::INTERACTION &&
				 actionStartTick == m_iLastNetworkActionStartTick && m_pInteractionEffectAdmission != nullptr));
	}

	// 이펙트 적용을 기다리는 요청만 취소한다. 이미 재생을 시작한 이펙트는 잔여 재생을 마칠 수 있다.
	// 대표 호출 위치 · Character_Action.cpp의 CCharacter::Apply_NetworkAction
	void Cancel_PendingInteractionEffectAdmission()
	{
		m_pInteractionEffectAdmission.reset();
	}

	// 대표 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Is_CameraPresentationOwner
	// 현재 m_isLocallyControlled 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_LocallyControlled() const
	{
		return m_isLocallyControlled;
	}

	// 호출 위치 · CharacterSelectShowcase.cpp의 Create_Character
	void Set_Position(fvector_t vPosition);
	/* 마리오 진입 여부는 복제 계층이 확정한다. 입장 때 광대 몸체만 축소하고
	   퇴장 때 원래 크기로 돌린다. 네트워크 위치·크기와 콜라이더는 유지한다. */
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot
	bool_t Apply_MarioPresentation(bool_t isMario);
	// 대표 호출 위치 · Character_Action.cpp의 CCharacter::Apply_NetworkAction
	bool_t Apply_MazePresentation(bool_t isMaze);
	/* 마하라카 워터팡에서 서버가 물총 장착을 알리면 bip001-prop3에 붙이고 직업 무기를
	   숨긴 뒤 대기·달리기 클립을 교체한다. 해제하면 둘 다 복구한다. */
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot (isArmed에 player.isWaterpangArmed 전달)
	bool_t Apply_WaterGunPresentation(bool_t isArmed);
#ifdef _DEBUG
	// 대표 호출 위치 · EffectPreviewPlayback.cpp의 CEffectAuthoringSequencer::Stop
	bool_t Set_WaterGunPreviewForced(bool_t forced);

	// 대표 호출 위치 · LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls (반환값을 forced에 저장)
	// 현재 m_bWaterGunPreviewForced 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_WaterGunPreviewForced() const
	{
		return m_bWaterGunPreviewForced;
	}

	// watergun_att_1..6을 로컬에서 미리 본다. att_1..4는 원본 총구 이펙트도 생성한다.
	// 호출 위치 · LevelNavigationPanel.cpp의 CDevTool_Manager::Render_ArenaCameraAndPlayerControls
	// Play_WaterGunAttack에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Play_WaterGunAttackPreview(uint32_t attack);
#endif
	/* 워터팡 발사는 이동을 유지한 채 watergun_att_1..6을 재생한다. att_1..4는
	   원본 총구 이펙트도 생성한다. 발사 클립이 끝나면 이동 애니메이션이 자세를 다시
	   결정한다. */
	// 대표 호출 위치 · Character_Equipment.cpp의 CCharacter::Apply_NetworkWaterGunCast (attack에 skill->iAttackClip 전달)
	bool_t Play_WaterGunAttack(uint32_t attack);
	/* 복제된 스킬 ID와 시작 서버 틱으로 새 시전을 식별해 한 번만
	   재생한다. 이미 동작 시간이 지난 시전은 건너뛴다. */
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot (skillId에 player.iWaterGunSkillId 전달)
	void Apply_NetworkWaterGunCast(uint32_t skillId, uint32_t castTick, uint32_t serverTick);
	//서버 틱에 확정된 위치·방향·이동 여부를 캐릭터 표현에 반영한다.
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot (yawDegrees에 player.fYawDegrees 전달)
	bool_t Apply_NetworkState(const float3_t& position, f32_t yawDegrees, bool_t isMoving, uint32_t iServerTick);
	// 복제 계층이 서버가 확정한 이동 상태를 제공한다. 컨트롤러는 정해진
	// 타입의 이동 명령을 전송한 뒤에만 로컬 이동 표현을 요청한다.
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot
	void Apply_LocalMoveSnapshot(const CLocalMovePrediction::Snapshot& snapshot, bool_t isSkillAction);
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Request_MoveToPointResolved
	bool_t Predict_NetworkMoveGoal(uint32_t sequence, const float3_t& goal);
	// 호출 위치 · PlayerController.cpp의 CPlayerController::Update_DebugPlayerPlacement
	void Cancel_NetworkMovePrediction();
	/* comboStage는 서버가 정한 1부터 시작하는 단계다. 콤보 밖에서는 0이며 클라이언트가
	단계 번호를 자체 증가시키지 않는다. */
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot (action에 player.eAction 전달)
	bool_t Apply_NetworkAction(
		LostArk::Shared::PLAYER_ACTION_STATE action,
		LostArk::Shared::SKILL_ID skillId,
		uint32_t serverTick,
		uint32_t actionStartTick,
		f32_t actionFacingYawDegrees,
		uint8_t comboStage = 0,
		bool_t hasSkillTarget = false,
		const float3_t& skillTarget = {},
		LostArk::Shared::KOUKU_HUD_MODE interactionMode = LostArk::Shared::KOUKU_HUD_MODE::NONE,
		LostArk::Shared::PLAYER_ATTACHMENT_SLOT grabSlot = LostArk::Shared::PLAYER_ATTACHMENT_SLOT::NONE,
		bool_t isKnockbackAirborne = false);

	// 대표 호출 위치 · ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Update
	// m_eNetworkAction 값을 인자 outAction에 기록한다.
	bool_t Try_Get_NetworkActionState(LostArk::Shared::PLAYER_ACTION_STATE& outAction) const
	{
		if (!m_hasNetworkState)
		{
			return false;
		}
		outAction = m_eNetworkAction;
		return true;
	}

	// 호출 위치 · Effect_Presentation.cpp의 Resolve_Anchor
	bool_t Try_Get_SkillTargetRoot(float4x4_t& outWorld) const;
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot (stance에 player.eStance 전달)
	void Apply_NetworkStance(LostArk::Shared::PLAYER_STANCE_ID stance);

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Commit_PlayerSpawn
	// hidden 값을 m_isNetworkPresentationHidden에 보관한다.
	void Apply_NetworkPresentationHidden(bool_t hidden)
	{
		m_isNetworkPresentationHidden = hidden;
	}

	/* 배를 타는 동안 true다. 탑승자는 숨기고 수면 위를 이동하는 배만 그린다. */
	// 대표 호출 위치 · ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Build_Actors
	bool_t Is_ShipPresentation() const
	{
		return m_isShipPresentation;
	}

	// 대표 호출 위치 · CharacterSelectShowcase.cpp의 CCharacterSelectShowcase::Hide (suppressed에 m_State->replicaWasSuppressed 전달)
	void Set_CinematicPresentationSuppressed(bool_t suppressed);

	// 대표 호출 위치 · CharacterSelectShowcase.cpp의 CCharacterSelectShowcase::Show
	// 현재 m_isCinematicPresentationSuppressed 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_CinematicPresentationSuppressed() const
	{
		return m_isCinematicPresentationSuppressed;
	}

	/* 콜로세움 입장 연출에서 선수 정렬 자세를 적용한다. Update마다
	   표현 위치와 방향만 덮어쓰며 서버 위치와 스냅샷 수신을 유지한다.
	   연출을 해제하면 최신 서버 위치로 곧바로 돌아간다. */
	// 대표 호출 위치 · ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Update (position에 actor.vPosition 전달)
	void Set_CutscenePoseOverride(const float3_t& position, f32_t yawDegrees);

	// 대표 호출 위치 · ColosseumIntroCutscene.h의 CColosseumIntroCutscene::Clear_Actors
	// m_isCutscenePoseOverride를 false로 되돌린다.
	void Clear_CutscenePoseOverride()
	{
		m_isCutscenePoseOverride = false;
	}

	// 연출 시간에 맞춘 원본 클립을 스냅샷 동작 샘플링 뒤, 장비·얼굴
	// 처리 전에 적용한다. 게임플레이 동작과 HP는 서버가 결정한다.
	// 호출 위치 · ColosseumMatchView.cpp의 CColosseumMatchView::Sample_Presentation
	bool_t Sample_CutsceneAnimation(const string& clip, f32_t seconds, bool_t loop);
	// 대표 호출 위치 · Character.cpp의 CCharacter::Apply_FinalCutscenePose
	void Clear_CutsceneAnimation();

	// 대표 호출 위치 · Character.cpp의 CCharacter::Build_PresentationState
	// m_isNetworkPresentationHidden, m_isSourcePawnHidden, m_isCinematicPresentationSuppressed가 참인 조건이 하나라도 맞으면 true다.
	bool_t Is_WorldPresentationHidden() const
	{
		return m_isNetworkPresentationHidden || m_isSourcePawnHidden || m_isCinematicPresentationSuppressed;
	}

	// 잠시 재생하는 큐는 서버가 복제한 스탠스와 사용자가 정한 파츠 표시 상태를 유지한다.
	// 대표 호출 위치 · Character.cpp의 CCharacter::Update_Late
	void Set_PresentationVisibilityControls(bool_t all, bool_t weapon, bool_t identity, bool_t showIdentity);
	/* 복제 계층에서 받은 탈것 ID가 0이면 내린다. 해당 탈것
	표현을 사용할 수 없으면 한 번 기록하고 캐릭터를 도보 모습으로
	유지한다. 실제 탑승 상태는 서버가 결정한다. */
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot (vehicleId에 player.iVehicleId 전달)
	void Apply_NetworkVehicle(uint32_t vehicleId);
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot (phase에 player.eVehicleFlightPhase 전달)
	void Apply_NetworkVehicleFlight(
		LostArk::Shared::VEHICLE_FLIGHT_PHASE phase,
		uint32_t serverTick,
		uint32_t phaseStartTick,
		f32_t phaseDurationSeconds);
	/* 서버 상태가 GRABBED이면 복제 계층에서 잡은 대상의
	   표현을 받는다. 캐릭터는 약한 참조와 검증된 손잡이 정보만
	   보관하고 Update마다 소켓을 다시 찾는다. 소유자가 사라지면
	   해당 캐릭터의 서버 위치를 적용한다. */
	// 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_PlayerSnapshot (slot에 player.eAttachmentSlot 전달)
	bool_t Apply_NetworkAttachment(
		const shared_ptr<const IPlayerHandGripSocketSource>& pSource, LostArk::Shared::PLAYER_ATTACHMENT_SLOT slot);
	// 대표 호출 위치 · Character_Network.cpp의 CCharacter::Apply_NetworkAttachment
	void Clear_NetworkAttachment();

	/* 저작 도구의 복제본은 자체 표현 상태를 가지며 네트워크 스냅샷을
	   소비하지 않는다. 이 함수는 미리보기 상태를 복원할 때 사용한다. */
	// 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Apply_CharacterPreviewStance
	bool_t Try_Get_PresentationStance(LostArk::Shared::PLAYER_STANCE_ID& outStance) const
	{
		// 판단 1. CEffectAuthoringSequencer::Apply_CharacterPreviewStance에서 이 반환값을 받으면 m_Status 값을 갱신한다.
		if (m_eStance >= LostArk::Shared::PLAYER_STANCE_ID::END)
		{
			return false;
		}
		outStance = m_eStance;
		return true;
	}

	/* Model View 복제본은 장면 캐릭터가 첫 서버 스냅샷을
	   적용한 뒤에만 그 스탠스를 따라간다. 그 전의 NONE은
	   초기값이어서 창술사 스탠스로 해석할 수 없다. */
	// 대표 호출 위치 · MvpResultView.cpp의 CMvpResultView::Hide
	bool_t Try_Get_NetworkStance(LostArk::Shared::PLAYER_STANCE_ID& outStance) const
	{
		if (!m_hasNetworkState || m_eStance >= LostArk::Shared::PLAYER_STANCE_ID::END)
		{
			return false;
		}
		outStance = m_eStance;
		return true;
	}

	// 대표 호출 위치 · MvpResultView.cpp의 CMvpResultView::Hide (eAnim에 CHARACTER_ANIM::IDLE 전달)
	bool_t Set_Animation(CHARACTER_ANIM eAnim, bool_t isLoop);
	// 대표 호출 위치 · Character_Animation.cpp의 CCharacter::Start_Clip (isLoop에 Step.loop 전달)
	bool_t Set_Animation(const char_t* pClipName, bool_t isLoop);
	/* 직업의 무기 파츠 전체를 표시하거나 숨긴다. 무기는
	일반 장비 표시와 별도로 관리한다. 캐릭터 생성 미리보기와
	MVP 시상 화면은 이 함수를 공유하며, 시상 화면은
	네 캐릭터의 무기만 숨기고 착용 장비를 보여 준다. */
	// 대표 호출 위치 · MvpResultView.cpp의 CMvpResultView::Hide
	void Set_WeaponPartsVisible(bool_t isVisible);
	PATH_RESULT_CODE Request_Move(fvector_t vGoalPosition);
	// 대표 호출 위치 · PlayerController.cpp의 CPlayerController::Update
	bool_t Try_SampleTargetGround(f32_t x, f32_t z, float3_t& outPosition) const;
	void Cancel_Move();

	// 현재 m_isMoving 플래그를 읽는다. 조회 후에도 기존 값이 유지된다.
	bool_t Is_Moving() const
	{
		return m_isMoving;
	}

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatDebugVisibility (isVisible에 Visibility.bPlayerBodyCollider 전달)
	// isVisible 값을 m_isCombatColliderDebugVisible에 보관한다.
	void Set_CombatColliderDebugVisible(bool_t isVisible)
	{
		m_isCombatColliderDebugVisible = isVisible;
	}

// isVisible를 m_isNavigationDebugVisible에 저장해 이 객체의 다음 처리에서도 사용한다.
#ifdef _DEBUG
	void Set_NavigationDebugVisible(bool_t isVisible)
	{
		m_isNavigationDebugVisible = isVisible;
	}

	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatDebugVisibility (isVisible에 Visibility.bPlayerSkillHitGeometry 전달)
	// isVisible 값을 m_isSkillHitAreaDebugVisible에 보관한다.
	void Set_SkillHitAreaDebugVisible(bool_t isVisible)
	{
		m_isSkillHitAreaDebugVisible = isVisible;
	}
#endif

	/* 서버가 승인한 스킬 동작을 표현에 적용한다. 입력 코드에서 직접 호출하지
	않는다. 서버의 comboStage로 isCombo를 정해 ACTIVE
	스킬이 참조용 COMBO 트라이포드 체인에 들어가지 않게 한다. */
	// 호출 위치 · Character_Action.cpp의 CCharacter::Apply_NetworkAction (반환값을 presented에 저장)
	bool_t Play_Skill(int32_t iSkillId, bool_t isCombo);
	/* Animation Tool에서 저장하면 런타임 로더가 새
	체인을 준비한다. 실행 중인 동작은 기존 벡터를 계속 쓰며
	다음 서버 동작이 시작될 때 교체한다. 로드 실패 시 기존
	체인을 유지한다. */
	// 호출 위치 · Animation_Tool_SkillBindings.cpp의 CAnimation_Tool::Save_SkillBindings
	// Load_ClipChains에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Reload_SkillAnimationBindings();
	// 호출 위치 · EquipmentPresentationService.cpp의 CEquipmentPresentationService::Apply_Preview
	bool_t Apply_EquipmentPreview(
		const vector<EQUIPMENT_PREVIEW_PART_DESC>& parts, uint32_t occupiedSlotsMask, string& outError);
	// 호출 위치 · EquipmentPresentationService.cpp의 CEquipmentPresentationService::Reset_Preview
	bool_t Reset_EquipmentPreview(string& outError);

	/* 얼굴 커스터마이징 슬라이더는 원본 add_*_ui 가산 자세로 외형만 바꾼다. 명세에
	얼굴 슬라이더용 종족이 없는 직업은 목록이 비어 있다. */
	// 호출 위치 · CustomizingView.cpp의 CCustomizingView::Update_FaceTab
	bool_t Has_FaceSliders() const
	{
		return m_FaceCustomize.Get_SliderCount() > 0;
	}

	// 소유 객체의 m_FaceCustomize에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	// 직접 호출 · CCustomizingView::Apply_Appearance(CustomizingView.cpp)
	const CFaceCustomizeApplier& Get_FaceCustomize() const
	{
		return m_FaceCustomize;
	}

	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Update_FaceTab
	// m_FaceCustomize.Set_Weight에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Set_FaceSliderWeight(size_t iSlider, f32_t fWeight)
	{
		return m_FaceCustomize.Set_Weight(iSlider, fWeight);
	}

	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Reset_All
	// 캐릭터 얼굴 슬라이더의 가중치를 초기값으로 되돌린다.
	void Reset_FaceSliders()
	{
		m_FaceCustomize.Reset_Weights();
	}

	/* 캐릭터 생성 기본 탭용 얼굴 MorphTargets다. 몸체 모델이 MODEL_ASSET_LOAD_DESC::retainMorphBaseVertices
	= true로 로드되고 <Class>.facemorphs와 .facemorphmap이
	모두 있어야 채워진다. 로드 지점은 Loading_Character.cpp에 있다. */
	// 호출 위치 · CustomizingView.cpp의 CCustomizingView::Apply_FacePreset
	bool_t Has_FaceMorphs() const
	{
		return m_FaceMorph.Get_MorphCount() > 0;
	}

	// 소유 객체의 m_FaceMorph에 대한 읽기 전용 참조를 돌려준다. 이 참조를 쓰는 동안 소유 객체가 살아 있어야 한다.
	const CFaceMorphApplier& Get_FaceMorph() const
	{
		return m_FaceMorph;
	}

	// m_FaceMorph.Set_Weight에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Set_FaceMorphWeight(size_t iMorph, f32_t fWeight)
	{
		return m_FaceMorph.Set_Weight(iMorph, fWeight);
	}

	// 호출 위치 · CustomizingView.cpp의 CCustomizingView::Apply_FacePreset (strName에 Morph.first 전달)
	// m_FaceMorph.Set_Weight_ByName에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
	bool_t Set_FaceMorphWeight(const string& strName, f32_t fWeight)
	{
		return m_FaceMorph.Set_Weight_ByName(strName, fWeight);
	}

	// 호출 위치 · CustomizingView.cpp의 CCustomizingView::Apply_FacePreset
	// 캐릭터 얼굴 모프가 적용한 변형 가중치를 초기값으로 되돌린다.
	void Reset_FaceMorphs()
	{
		m_FaceMorph.Reset_Weights();
	}

	/* 눈 재질의 diffuse를
	Character/<Class>/FaceTextures/iris/...에 있는 홍채 텍스처로
	바꾼다. 빈 ID는 원본으로 복원한다. 이미 불러온 텍스처는
	재사용한다. 로드 실패나 눈 재질 누락 시 false를 반환하고
	기존 눈을 유지한다. */
	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Apply_Appearance
	bool_t Set_FaceIrisTexture(const string& strTextureAssetId);
	/* 생성 화면의 색 선택이 적용될 표면을 구분한다. 열거값에 대응하는 재질 이름의
	일부로 직업별 모델에서 대상을 찾는다. */
	enum class DYE_SURFACE
	{
		HAIR,
		EYE,
		SKIN,
		END
	};
	/* 염색할 표면 하나를 바꾼다. vTwoTone은 머리카락의 두
	번째 색이어서 단색 표면은 사용하지 않는다. 이 모델에 대상 표면이
	없으면 false를 반환한다. 색을 해제하면(w < 0) 에셋
	원래 색을 복원한다. */
	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Reapply_HairControls (eSurface에 CCharacter::DYE_SURFACE::HAIR 전달)
	bool_t Set_DyeColor(DYE_SURFACE eSurface, const float4_t& vColor, const float4_t& vTwoTone);
	/* 머리카락 탭의 두 슬라이더는 저작 색을 보존하면서 두 번째 색의
	혼합량과 모발을 따라 퍼지는 범위만 조절한다. */
	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Apply_Appearance
	bool_t Set_HairTwoTone(f32_t fStrength, f32_t fRange);
	/* 원본 머리 재질의 피부색·광택·주근깨·화장색·데칼
	배치를 var_base_skincolor_ui 등의
	원래 변수 이름으로 지정한다. 직업별 저작값에서 상수
	행 전체를 다시 구성해 선택하지 않은 값도 보존한다.
	스칼라 매개변수는 x만 읽는다. 해당 얼굴이 원본

	머리 셰이더를 쓰지 않으면 false를 반환해 화면에
	미연결 상태를 표시할 수 있다. */
	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Update_SecondaryTabs (strName에 Slider.pParameter 전달)
	bool_t Set_FaceMaterialParameter(const string& strName, const float4_t& vValue);
	/* 얼굴 재질에서 현재 표시 중인 매개변수 값을 읽어 조작기의
	초기값으로 쓴다. 원본 머리 셰이더를 사용하지 않거나 재질에 그
	이름이 없으면 false를 반환한다. */
	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Update_SecondaryTabs (strName에 Slider.pParameter 전달)
	bool_t Try_Get_FaceMaterialParameter(const string& strName, float4_t& outValue);
	/* 화장 무늬 텍스처가 교체할 레지스터다. Data/UI/Customizing/CustomizingMeshTypes.json과
	셰이더에서 각 텍스처와 함께 샘플하는 색을
	대조해 원본 레지스터 번호를 사용한다. */
	enum class FACE_STAMP
	{
		LIP = 4,
		EYE_MAKEUP = 5,
		CHEEK = 6,
		DECAL = 7
	};
	/* 선택한 무늬(Character/<Class>/FaceTextures/<kind>/...)를
	해당 재질 레지스터에 넣는다. 빈 ID는 원본 재질의 투명 Null
	텍스처로 복원해 무늬 없음을 표현한다. */
	// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Apply_Appearance
	bool_t Set_FaceStampTexture(FACE_STAMP eStamp, const string& strTextureAssetId);
	/* 얼굴 재질에 적용한 모든 선택을 현재 직업의 저작 기본값으로 복원한다. */
	// 호출 위치 · CustomizingView.cpp의 CCustomizingView::Reset_All
	void Reset_FaceMaterial();

private:
	/* 첫 외형 선택 때 액터 카탈로그에서 이 직업의 원본 재질값을 읽는다.
	몸체 모델에 원본 셰이더를 쓰는 재질이 없으면 false를 반환한다. */
	// 대표 호출 위치 · Character_Equipment.cpp의 CCharacter::Set_DyeColor
	bool_t Prepare_NativeMaterials();

public:
	/* 캐릭터 생성 미리보기는 기본 의상만 보이도록 투구와
	아바타 의상, 무기를 숨긴다. false로 해제하면
	무기와 미리보기 전에 착용하던 아바타를 복원한다. */
	// 대표 호출 위치 · Level_CharacterSelect.cpp의 CLevel_CharacterSelect::Close_Customizing
	void Set_CreationPreviewActive(bool_t isActive);
	/* 생성 화면에서 서버가 복제한 방향에 더할 표현용 회전각(도)이다. 서버
	yaw는 유지하며 천이 회전에 반응하도록 본 체인에도 회전을 반영한다. */
	// 대표 호출 위치 · CharacterSelectShowcase.cpp의 Create_Character (fDegrees에 config.characterYaw 전달)
	void Set_CreationPreviewYawOffset(f32_t fDegrees);

	// 대표 호출 위치 · Character.cpp의 CCharacter::Commit_Locomotion
	// nullptr 값이 m_pChain와 다른지 확인한다.
	bool_t Is_PlayingSkill() const
	{
		return nullptr != m_pChain;
	}

	// 호출 위치 · Effect_Presentation.cpp의 CEffectPresentationService::Prepare_FrameCamera
	// m_pChain가 유효한 경우 m_pChain->iSkillId를 선택하고 그 밖에는 0를 반환한다.
	int32_t Get_PlayingSkillId() const
	{
		return nullptr != m_pChain ? m_pChain->iSkillId : 0;
	}

private:
	// 같은 이동 목표는 경로를 재사용한다. 새 경로는 제출 성공 뒤에 교체한다.
	bool_t Submit_LocalMove(uint32_t sequence, const float3_t& goal, double now);
	CHARACTER_PRESENTATION_STATE Build_PresentationState() const;
	// 대표 호출 위치 · Character.cpp의 CCharacter::Update
	void Update_PresentationFrame(f32_t fTimeDelta);
	// 호출 위치 · Character.cpp의 CCharacter::Update
	void Update_ProfiledPresentationFrame(f32_t fTimeDelta, const Engine::CProfiler& profiler);
	// 호출 위치 · Character.cpp의 CCharacter::Update_PresentationFrame (state에 m_PresentationState.transform 전달)
	void Update_Transform(f32_t fTimeDelta, const CHARACTER_TRANSFORM_STATE& state);
	// 호출 위치 · Character.cpp의 CCharacter::Update_PresentationFrame (state에 m_PresentationState.animation 전달)
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_Animation(f32_t fTimeDelta, const CHARACTER_ANIMATION_STATE& state);
	// 호출 위치 · Character.cpp의 CCharacter::Update_PresentationFrame
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_PartPoseAndCollider(f32_t fTimeDelta, CHARACTER_ANIMATION_STATE::PART_POSE partPose);
	// 호출 위치 · Character.cpp의 CCharacter::Update_PresentationFrame
	void Update_Cues(f32_t fTimeDelta, bool_t mounted);
	// 호출 위치 · Character.cpp의 CCharacter::Update_Late
	void Apply_FinalCutscenePose();
	// 호출 위치 · Character.cpp의 CCharacter::Update_Late
	void Apply_FaceAndBoneChains(f32_t fTimeDelta);
#ifdef _DEBUG
	// 호출 위치 · Character.cpp의 CCharacter::Update_Late
	void Submit_DebugPresentation(f32_t fTimeDelta);
#endif
	CHARACTER_PRESENTATION_STATE m_PresentationState{};
	const CHARACTER_SPEC* m_pSpec = {nullptr};
	CHARACTER_CLASS_ID m_eCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	shared_ptr<Engine::CModel> m_pBodyModel = {nullptr};
	shared_ptr<Engine::CNavigation> m_pNavigationCom = {nullptr};
	shared_ptr<Engine::CCollider> m_pColliderCom = {nullptr};
	CNavPathFollower m_PathFollower;
	uint32_t m_iPrototypeLevelIndex = {};
	f32_t m_fMoveSpeed = {5.f};
	f32_t m_fPresentationScale = 1.f;
	f32_t m_fPresentationSizeMultiplier = 1.f;
	bool_t m_bMarioPresentation = false;
	bool_t m_bMazePresentation = false;
	bool_t m_bWaterGunPresentation = false;
	bool_t m_bWaterGunServerArmed = false;
	bool_t m_hasWaterGunClips = false;
#ifdef _DEBUG
	bool_t m_bWaterGunPreviewForced = false;
	uint32_t m_iWaterGunPreviewSequence = 0u;
#endif
	bool_t m_bWaterGunCastActive = false;
	uint32_t m_iWaterGunCastTickSeen = 0u;
	uint32_t m_iWaterGunCastSequence = 0u;
	// 재생 중인 발사 클립의 AkEvent 알림마다 소리 재생까지 남은 초와 카탈로그 이벤트를 보관한다.
	vector<pair<f32_t, string>> m_PendingWaterGunSounds;
	// 파츠가 보관하는 부모 포인터는 파츠가 살아 있는 동안 이 캐릭터 인스턴스의 멤버를 가리킨다.
	float4x4_t m_PresentationRootMatrix = {};
	bool_t m_isMoving = {false};
	/* 음수이면 지연 적용을 기다리는 대기 자세가 없다. */
	f32_t m_fPendingIdleSeconds = {-1.f};
	wstring_t m_strNavigationPrototypeTag;
	bool_t m_isNetworkPresentationHidden = false;
	bool_t m_isCinematicPresentationSuppressed = false;
	bool_t m_isCutscenePoseOverride = false;
	bool_t m_hasCutsceneAnimation = false;
	string m_strCutsceneAnimation;
	uint32_t m_iCutsceneAnimation = UINT32_MAX;
	uint32_t m_iBeforeCutsceneAnimation = UINT32_MAX;
	bool_t m_bBeforeCutsceneLoop = false;
	f32_t m_fCutsceneAnimationTicks = 0.f;
	float3_t m_vCutscenePosePosition = {};
	f32_t m_fCutscenePoseYawDegrees = 0.f;
	bool_t m_isSourcePawnHidden = false, m_isSourceWeaponHidden = false, m_isSourceIdentityHidden = false;
	bool_t m_isSourceIdentityVisible = false;
	uint32_t m_iVehicleId = 0u;
	bool_t m_isShipPresentation = false;
	uint32_t m_iRejectedVehicleId = 0u;
	shared_ptr<class CPart_Vehicle> m_pVehiclePart;
	/* 이전 프레임에 탈것 이동 루프가 재생되던 시각이다. 이전·현재 시각 사이에서
	지면 접촉점을 지날 때 한 번만 처리한다. 음수면 비교할 이전 시각이 없다. */
	string m_strVehicleLocomotionClip;
	f32_t m_fPreviousVehicleLocomotionSeconds = {-1.f};
	// 탈것 파츠의 부모 행렬은 지면 변환을 사용한다. 좌석 높이와 직업별 배율은 이 행렬에 더하지 않는다.
	float4x4_t m_VehicleRootMatrix = {};
	// 지면 변환을 기준으로 탈것 좌석 본까지 올라가는 월드 공간 변위다.
	float3_t m_vVehicleSeatOffset = {};
	/* 탑승 후 좌석 본이 회전한 양이다. 카탈로그가 탑승자 회전을 지정한 탈것에만
	적용하며 기본값은 단위 회전이다. */
	float4x4_t m_VehicleSeatRotation = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};

	bool_t m_isCombatColliderDebugVisible = {false};
#ifdef _DEBUG
	bool_t m_isNavigationDebugVisible = {false};
	bool_t m_isSkillHitAreaDebugVisible = {true};

	/* 현재 클립이 생성한 투사체의 클라이언트 예상 경로를 와이어로
	표시해 서버 판정을 살펴볼 수 있게 한다. 시선 방향으로 저작
	속도만큼 이동하며 정해진 거리나 수명에 도달하면 사라진다. */
	// Character_Debug.cpp의 CCharacter::Update_SkillProjectileDebug에서 지역 선언에 쓰는 형식이다.
	struct DEBUG_PROJECTILE_WIRE
	{
		size_t iCue = 0;
		f32_t fX = 0.f;
		f32_t fY = 0.f;
		f32_t fZ = 0.f;
		f32_t fDirectionX = 0.f;
		f32_t fDirectionZ = 1.f;
		f32_t fRemainingDistance = -1.f;
		f32_t fRemainingSeconds = 0.f;
	};

	vector<DEBUG_PROJECTILE_WIRE> m_DebugProjectiles;
	string m_strDebugProjectileClip;
	f32_t m_fDebugProjectileClipMs = {0.f};
#endif

	vector<CLIP_CHAIN> m_Chains;
	vector<CLIP_CHAIN> m_PendingChains;
	/* 현재 스킬 체인과 그 안의 재생 위치다. 대기 중에는 체인 포인터가 비어 있다. */
	const CLIP_CHAIN* m_pChain = {nullptr};
	int32_t m_iChainStage = {};
	int32_t m_iChainStep = {};

	string m_strNickName;
	uint8_t m_iVoiceType = {1u};
	bool_t m_isLocallyControlled = {false};

	//마지막 서버 스냅샷에서 받은 동작·이동 상태와 그 상태를 그리는 데 필요한 값을 보관한다.
	bool_t m_hasNetworkState = {false};
	LostArk::Shared::PLAYER_ACTION_STATE m_eNetworkAction = LostArk::Shared::PLAYER_ACTION_STATE::NONE;
	/* 복제된 KNOCKDOWN을 낙하, 착지, 누운 자세 반복 순서로 재생한다. 서버가
	동작을 해제하면 일어서기를 한 번 재생한다. 이 단계는 클라이언트 표현에만 쓰인다. */
	enum class KNOCKDOWN_STEP : uint8_t
	{
		NONE,
		FALLING,
		LANDING,
		DOWN,
		STANDUP
	};
	KNOCKDOWN_STEP m_eKnockdownStep = KNOCKDOWN_STEP::NONE;
	bool_t m_isKnockbackAirborne = false;
	// 잡힘 종류는 스냅샷이 정한다. 보스 손 소켓을 사용할 수 있는지와 별도로 보관한다.
	LostArk::Shared::PLAYER_ATTACHMENT_SLOT m_eNetworkGrabSlot = LostArk::Shared::PLAYER_ATTACHMENT_SLOT::NONE;
	LostArk::Shared::PLAYER_STANCE_ID m_eStance = LostArk::Shared::PLAYER_STANCE_ID::NONE;
	uint32_t m_iLastNetworkActionStartTick = 0;
	ESTHER_ACTION_SOUND_PLAYBACK_STATE m_EstherActionSoundState;
	f32_t m_fActionPresentationSeconds = 0.f;
	ANIMATION_EFFECT_CUE_DOCUMENT m_EffectCueDocument;
	f32_t m_fPreviousEffectCueStageWallSeconds = -1.f;
	f32_t m_fPreviousSoundCueStageWallSeconds = -1.f;
	f32_t m_fPreviousShakeCueStageWallSeconds = -1.f;
	f32_t m_fPreviousVehicleCueAgeSeconds = -1.f;
	f32_t m_fVehicleEffectAgeSeconds = 0.f;
	uint32_t m_iVehicleControlSkillId = 0u;
	f32_t m_fVehicleControlAgeSeconds = 0.f;
	uint32_t m_iVehicleFlightRiderAnimation = UINT32_MAX;
	LostArk::Shared::VEHICLE_FLIGHT_PHASE m_eVehicleFlightPhase = LostArk::Shared::VEHICLE_FLIGHT_PHASE::GROUNDED;
	f32_t m_fVehicleFlightPhaseAgeSeconds = 0.f;
	f32_t m_fVehicleFlightPhaseDurationSeconds = 0.f;

	// Character.cpp의 CCharacter::Apply_PresentationOwnerControls에서 참조하는 자료형이다.
	struct OWNER_CONTROL_SAMPLE final
	{
		EFFECT_OWNER_CONTROL_DESC Control;
		float4_t Value;
	};

	// 캐릭터 표현에 재질 조정을 적용하기 전의 모델·재질 이름과 원래 매개변수를 보관한다. 모델은 weak_ptr로 기록해 수명을 연장하지 않는다.
	struct OWNER_MATERIAL_BASELINE final
	{
		weak_ptr<Engine::CModel> Model;
		string MaterialName;
		Engine::MODEL_SOURCE_CHARACTER_PARAMETERS Parameters;
	};
	// 대표 호출 위치 · Character.cpp의 CCharacter::Apply_PresentationOwnerControls
	void Rebuild_PresentationOwnerControls();

	map<uint64_t, vector<OWNER_CONTROL_SAMPLE>> m_PresentationOwnerControls;
	vector<OWNER_MATERIAL_BASELINE> m_PresentationMaterialBaselines;
	f32_t m_fPresentationDirectionalBrightness = 1.f;
	float4_t m_PresentationDirectionalColor{};
	bool_t m_bPresentationDirectionalControl = false;
	f32_t m_fVehicleDirectionalBrightness = 1.f;
	bool m_bVehicleMaterialControlsApplied = false;
	uint32_t m_iVehicleEffectGeneration = 0u;
	vector<uint8_t> m_VehicleAmbientCueStates;
	vector<uint8_t> m_VehicleMountCueStates;
	float3_t m_vShipWakeLastPosition = {};
	f32_t m_fShipWakeTravelYawDegrees = 0.f;
	f32_t m_fShipWakeSpeed = 0.f;
	f32_t m_fShipWakeLogSeconds = 0.f;
	uint32_t m_iShipWakeLogCount = 0u;
	bool_t m_bShipWakeHasPosition = false;
	bool_t m_bShipWakeOn = false;
	uint32_t m_iEffectActionStartTick = 0u;
	f32_t m_fEffectActionFacingYawDegrees = 0.f;
	bool_t m_bHasEffectActionFacingYaw = false;
	LostArk::Shared::SKILL_ID m_iCurrentEffectSkillId = LostArk::Shared::INVALID_SKILL_ID;
	bool_t m_hasNetworkSkillTarget = false;
	float3_t m_NetworkSkillTarget{};
	DEFERRED_EMISSIVE_OVERRIDE m_ActionEmissiveOverride;

	// Character_Network.cpp의 CCharacter::Apply_NetworkState에서 지역 선언에 쓰는 형식이다.
	struct NETWORK_TRANSFORM_SAMPLE
	{
		uint32_t iServerTick = 0;
		float3_t vPosition = {};
		f32_t fYawDegrees = 0.f;
	};

	static constexpr size_t NETWORK_SAMPLE_CAPACITY = 8;
	NETWORK_TRANSFORM_SAMPLE m_NetworkSamples[NETWORK_SAMPLE_CAPACITY] = {};
	CLocalMovePrediction m_LocalMovePrediction;
	bool_t m_isLocalMovePredictionEnabled = false;
	// 로컬 이동 예측에서 스킬 표현으로 넘어갈 때만 사용하는 잔여 오차다.
	bool_t m_isNetworkMoveHandoffPending = false;
	float3_t m_NetworkMoveHandoffOffset{};
	f32_t m_fNetworkMoveHandoffRemaining = 0.f;
	size_t m_iNetworkSampleCount = 0;
	f32_t m_fPlaybackServerTick = 0.f;
	/* 표현 방향은 TURN_DEGREES_PER_SECOND의 속도로
	서버 yaw를 따라간다. 게임플레이는 서버 방향을 그대로 읽는다. */
	f32_t m_fPresentationYawDegrees = {0.f};
	/* 서버가 GRABBED를 보고하는 동안의 표현용 부착 상태다.
	   m_NetworkSamples에는 서버 위치를 보존한다. 파츠가
	   월드 행렬을 구성하기 직전에 발 위치만 소켓으로 바꿔
	   몸체·장비·콜라이더 와이어·이름표가 같은 위치를 읽게 한다. */
	weak_ptr<const IPlayerHandGripSocketSource> m_pAttachmentSocketSource;
	LostArk::Shared::PLAYER_ATTACHMENT_SLOT m_eAttachmentSlot = LostArk::Shared::PLAYER_ATTACHMENT_SLOT::NONE;
	PLAYER_HAND_GRIP_LOCAL_OFFSET m_AttachmentGripLocalOffset{};
	bool_t m_bAttachmentPresented = {false};
	float3_t m_LastAttachedPosition{};
	/* 음수면 부착 해제 후 위치 보간이 진행 중이지 않다. */
	f32_t m_fAttachmentReleaseBlendSeconds = {-1.f};
	CBoneChainSimulation m_BoneChains;
	FACE_SLIDER_DOCUMENT m_FaceSliderDocument;
	CFaceCustomizeApplier m_FaceCustomize;
	CFaceMorphApplier m_FaceMorph;
	/* 이 캐릭터가 불러온 홍채 diffuse를 Resources
	상대 ID별로 보관한다. 같은 텍스처의 중복 로드를 막고 재질이
	사용하는 동안 SRV의 수명을 유지한다. */
	unordered_map<string, ComPtr<ID3D11ShaderResourceView>> m_FaceIrisTextures;
	/* 외형을 처음 변경할 때 액터 카탈로그에서 원본 재질
	매개변수를 캐릭터별로 복사한다. 같은 직업도 각각의
	얼굴을 유지하며 이름이 일치하는 모든

	재질에 값을 반영한다. 원본은 얼굴과 신체 파츠에
	var_base_skincolor_ui를 공통 선언하고 각
	재질의 마스크로 피부를 구분한다. */
	vector<CHARACTER_MATERIAL_PARAMETERS> m_NativeMaterials;
	/* 화장 무늬를 바인딩할 텍스처 레지스터를 가진 머리 재질이다. 해당 직업이 원본
	머리 셰이더를 사용하지 않으면 비어 있다. */
	string m_strFaceMaterialName;
	bool_t m_hasPreparedNativeMaterials = false;
	bool_t m_isEquipmentPreviewActive = false;
	uint32_t m_iEquipmentPreviewOccupiedSlotsMask = 0u;
	/* Set_AvatarPartVisible이 저장하는 상태다. Apply_DefaultEquipmentVisibility가 이 값을 읽어 실제 파츠 표시 여부를 정한다. */
	bool_t m_isAvatarHeadHidden = false;
	/* 생성 미리보기 직전의 아바타 착용 상태를 보관한다. 미리보기를 닫으면
	각 파츠를 원래 착용 상태로 돌린다. */
	f32_t m_fCreationPreviewYawOffsetDegrees = {0.f};
	bool_t m_isCreationPreviewActive = false;
	bool_t m_isCreationPreviewAvatarHeadRestored = false;
	bool_t m_isCreationPreviewAvatarArmorRestored = false;
	bool_t m_isAvatarArmorHidden = false;
	vector<pair<wstring_t, LostArk::Shared::PLAYER_STANCE_ID>> m_EquipmentPreviewPartStances;

private:
	// 호출 위치 · Character.cpp의 CCharacter::Initialize
	HRESULT Ready_Components();
	// 호출 위치 · Character.cpp의 CCharacter::Initialize
	HRESULT Ready_PartObjects();

	// 몸체 모델의 수명 안에서 스킨 장비는 골격을 공유하고 소켓 장비는 지정한 본을 따라간다.
	HRESULT Ready_BodyPart();
	HRESULT Ready_SkinnedEquipment();
	HRESULT Ready_SocketEquipment();
	// 준비된 직업만 사용하는 선택 파츠다. 없어도 노래 동작과 캐릭터 생성은 유지한다.
	void Ready_SquareHoleInstrument();

	void Ready_Presentation();
	/* 직업 명세의 얼굴 슬라이더 문서를 불러와 몸체 골격의 본에
	대응시킨다. 실패해도 슬라이더 기능만 빠지고 캐릭터는 계속 동작한다. */
	// 호출 위치 · Character.cpp의 CCharacter::Initialize
	void Load_FaceSliders();
	// 호출 위치 · Character.cpp의 CCharacter::Initialize
	void Load_FaceMorphs();
	// 대표 호출 위치 · Character_Network.cpp의 CCharacter::Cancel_Move
	void Set_Locomotion(bool_t isMoving);
	/* Set_Locomotion에서 결정한 상태를 적용한다. LOCOMOTION_IDLE_DELAY_SECONDS
	동안 다시 달리지 않았을 때만 대기 자세를 확정한다. */
	// 대표 호출 위치 · Character.cpp의 CCharacter::Set_Locomotion
	void Commit_Locomotion(bool_t isMoving);
	/* IDLE과 RUN은 현재 스탠스에 지정된 동작을 사용할 수 있다.
	나머지 상태는 직업 명세에서 바로 찾는다. */
	// 대표 호출 위치 · Character_Equipment.cpp의 CCharacter::Set_CreationPreviewActive (eAnim에 CHARACTER_ANIM::IDLE 전달)
	const char_t* Resolve_LocomotionClip(CHARACTER_ANIM eAnim) const;
	// 호출 위치 · Character_Animation.cpp의 CCharacter::Resolve_LocomotionClip
	const VEHICLE_RIDER_ENTRY* Find_VehicleRider() const;
	// 대표 호출 위치 · Character.cpp의 CCharacter::Initialize
	bool_t Load_ClipChains(bool_t reloadSource = false);
	// 호출 위치 · Character.cpp의 CCharacter::Initialize
	void Load_InteractionAnimationBindings();
	array<vector<CLIP_STEP>, 5> m_InteractionClips;
	array<vector<vector<ANIMATION_EFFECT_CUE>>, 5> m_InteractionEffectCues;

	// Character_Animation.cpp의 CCharacter::Load_InteractionAnimationBindings에서 참조하는 자료형이다.
	struct INTERACTION_SOUND_CUE
	{
		string event;
		uint32_t startMs = 0u;
	};
	// 호출 위치 · Character_Action.cpp의 CCharacter::Apply_NetworkAction
	void Commit_PendingClipChains();
	/* 클립의 첫 프레임부터 재생한다. Set_Animation은 인덱스만
	바꾸므로 체인에서 이미 끝난 클립을 다시 사용할 때는 재생
	위치도 초기화해야 한다. */
	// 대표 호출 위치 · Character_Animation.cpp의 CCharacter::Play_Skill
	bool_t Start_Clip(const CLIP_STEP& Step);
	/* 서버 단계가 시작된 뒤 실제 경과한 시간을 저작 순서의 클립 체인에
	대응시킨다. playRate를 적용해 해당 원본 클립의 재생 시각을 구한다. */
	// 호출 위치 · Character_Action.cpp의 CCharacter::Apply_NetworkAction
	bool_t Seek_ActiveStageForward(f32_t fActionAgeSeconds);
	// 대표 호출 위치 · Character_Animation.cpp의 CCharacter::Start_Clip
	bool_t Resolve_ClipTiming(const CLIP_STEP& Step, uint32_t& iOutAnimation, f32_t& fOutSourceDurationSeconds) const;
	// 대표 호출 위치 · Character.cpp의 CCharacter::Update_Cues
	// 출력 OutTimings의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
	bool_t Build_ActiveStageTimeline(
		vector<ACTION_PRESENTATION_CLIP_TIMING>& OutTimings, vector<uint32_t>* pOutAnimations = nullptr) const;
	// 대표 호출 위치 · Character.cpp의 CCharacter::Ready_SkinnedEquipment
	void Set_PartVisible(const tchar_t* pPartTag, bool_t isVisible);
	// 호출 위치 · Character.cpp의 CCharacter::Render_PreviewParts (반환값을 hResult에 저장)
	HRESULT Render_PreviewPartsInternal(
		uint32_t iSkinnedPassIndex, uint32_t iSocketedPassIndex, RENDERGROUP group, ID3D11BlendState* pCoverageBlend);
	// 대표 호출 위치 · Character.cpp의 CCharacter::Render_PreviewParts
	void Apply_DefaultEquipmentVisibility(uint32_t occupiedSlotsMask);
	// 대표 호출 위치 · Character_Equipment.cpp의 CCharacter::Reset_EquipmentPreview
	void Restore_DefaultEquipmentVisibility();
	// 호출 위치 · Character_Action.cpp의 CCharacter::Apply_NetworkStance
	void Sync_EquipmentPreviewStanceVisibility();
	/* 실행 중인 체인을 서버가 확정한 단계로 이동한다. 체인이 없거나 단계를
	벗어나면 실패를 반환해 호출부가 기존 자세를 유지하게 한다. */
	// 호출 위치 · Character_Action.cpp의 CCharacter::Apply_NetworkAction
	bool_t Advance_ComboStage(uint8_t comboStage);
	// 대표 호출 위치 · Character_Animation.cpp의 CCharacter::Update_Chain
	bool_t Is_ClipFinished() const;
	/* 현재 클립이 끝나면 다음 클립으로 이동하고 마지막 클립이 끝나면 대기
	상태로 돌아간다. */
	// 호출 위치 · Character.cpp의 CCharacter::Update_Animation
	void Update_Chain();
	/* 넘어짐 클립이 끝날 때마다 낙하에서 착지, 착지에서 누운 자세
	반복으로 진행한다. 일어서기를 마치면 이동 자세로 돌아간다. */
	// 호출 위치 · Character.cpp의 CCharacter::Update_Animation
	void Update_KnockdownPresentation();
	/* 발사 클립에 예약된 원본 소리를 시각에 맞춰 재생한다. 클립이 끝나면 이동 애니메이션이 자세를 다시 결정한다. */
	// 호출 위치 · Character.cpp의 CCharacter::Update_Animation
	void Update_WaterGunCast(f32_t fTimeDelta);

	// 대표 호출 위치 · Character.cpp의 CCharacter::Initialize
	void Update_PresentationRootMatrix();

	//서버 스냅샷 사이의 위치와 방향을 보간해 표현에 사용한다.
	// 대표 호출 위치 · Character_Network.cpp의 CCharacter::Apply_LocalMoveSnapshot (반환값을 visualBefore에 저장)
	CLocalMovePrediction::Pose Get_LocalMovePose() const;
	// 대표 호출 위치 · Character_Network.cpp의 CCharacter::Apply_LocalMoveSnapshot
	void Apply_LocalMovePose(const CLocalMovePrediction::Pose& pose, f32_t fTimeDelta, bool_t snapRotation = false);
	// 대표 호출 위치 · Character_Network.cpp의 CCharacter::Apply_LocalMovePose (targetYawDegrees에 pose.yawDegrees 전달)
	void Update_PresentationYaw(f32_t targetYawDegrees, f32_t fTimeDelta);
	// 호출 위치 · Character.cpp의 CCharacter::Update_Transform
	bool_t Update_LocalMovePrediction(f32_t fTimeDelta);
	// 호출 위치 · Character.cpp의 CCharacter::Update_Transform
	void Update_NetworkTransform(f32_t fTimeDelta);
	/* Update_NetworkTransform 뒤, 파츠의 월드 행렬 조합
	   전에 실행한다. GRABBED이면 보간 위치를 소유자의 소켓 위치로 교체한다.
	   해제 후 ATTACHMENT_RELEASE_BLEND_SECONDS 동안
	   마지막 소켓 위치에서 서버 넉백 경로로 보간한다. */
	// 호출 위치 · Character.cpp의 CCharacter::Update_Transform
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_NetworkAttachmentTransform(f32_t fTimeDelta);

	array<vector<vector<INTERACTION_SOUND_CUE>>, 5> m_InteractionSoundCues;
	vector<bool_t> m_InteractionSoundsSubmitted;
	/* 기본 AnimSet을 아직 변환하지 않은 직업이 서버 movePlayer를
	받아도 기존 이동 루프를 유지할 수 있도록 선택 클립으로 취급한다. */
	bool_t m_hasTerrainJumpClip = false;
	CLIP_STEP m_TerrainJumpClip{};
	/* 발탄 TrackMove가 6초 동안의 월드 위치를 결정한다. 두
	   선택 클립은 그 서버 이동에 맞춰 벽을 오르는 동안 반복한 뒤 원본 턱
	   오르기 동작으로 마무리한다. */
	bool_t m_hasWallClimbClips = false;
	CLIP_STEP m_WallClimbLoopClip{};
	CLIP_STEP m_WallClimbEndClip{};
	f32_t m_fWallClimbEndStartSeconds = 4.f;
	bool_t m_isWallClimbEndClipActive = false;
	bool_t m_isWallClimbRootMotionSuppressed = false;
	LostArk::Shared::KOUKU_HUD_MODE m_eInteractionMode = LostArk::Shared::KOUKU_HUD_MODE::NONE;
	uint32_t m_iInteractionIndex = UINT32_MAX;
	vector<bool> m_InteractionEffectsSubmitted;
	shared_ptr<const EFFECT_PENDING_SPAWN_ADMISSION> m_pInteractionEffectAdmission;
#ifdef _DEBUG
	// 호출 위치 · Character_Debug.cpp의 CCharacter::Submit_DebugPresentation
	void Draw_SkillHitAreaDebug() const;
	// 호출 위치 · Character_Debug.cpp의 CCharacter::Submit_DebugPresentation
	// fTimeDelta는 이번 갱신에서 경과한 시간(초)이다.
	void Update_SkillProjectileDebug(f32_t fTimeDelta);
	/* 서버가 현재 스킬 단계에 기존 maximumRange 대체값을
	   쓸 때만 true다. 표현 진단에 사용하며 클라이언트
	   피격 판정을 만들거나 서버 타깃을 바꾸지 않는다. */
	// 호출 위치 · Character_Debug.cpp의 CCharacter::Draw_SkillHitAreaDebug
	bool_t Try_Get_CurrentFallbackHitRange(f32_t& fOutRangeMeters) const;
#endif
	// 호출 위치 · Character.cpp의 CCharacter::Initialize
	bool_t Load_EffectCues();
	// 호출 위치 · Character_Action.cpp의 CCharacter::Apply_NetworkAction
	void Reset_EffectCueCursor(uint32_t iActionStartTick, f32_t fActionFacingYawDegrees);
	// 호출 위치 · Character.cpp의 CCharacter::Update_Cues
	void Update_EffectCues(const vector<ACTION_PRESENTATION_CLIP_TIMING>& timings);
	// 호출 위치 · Character.cpp의 CCharacter::Update_Cues
	void Update_SoundCues(const vector<ACTION_PRESENTATION_CLIP_TIMING>& timings);
	// 대표 호출 위치 · Character_Cues.cpp의 CCharacter::Play_CombatSound
	bool_t Is_CombatSoundAudible() const;
	// 대표 호출 위치 · Character_Cues.cpp의 CCharacter::Play_CombatSound
	void Update_CombatSoundAudience();
	// 대표 호출 위치 · Character_Cues.cpp의 CCharacter::Update_SoundCues
	void Play_CombatSound(const wstring& path, f32_t volume);
	// 호출 위치 · Character.cpp의 CCharacter::Update_Cues
	void Update_CameraShakeCues(const vector<ACTION_PRESENTATION_CLIP_TIMING>& timings);
	// 호출 위치 · Character_Action.cpp의 CCharacter::Apply_NetworkAction
	void Update_VehicleSkillCues(const VEHICLE_SKILL_ENTRY& skill, uint32_t actionStartTick, f32_t actionAgeSeconds);
	// 호출 위치 · Character.cpp의 CCharacter::Update_Cues
	void Update_VehicleLocomotionSoundCues();
	// 호출 위치 · Character.cpp의 CCharacter::Update_Cues
	void Update_VehicleLifetimeEffects(f32_t deltaSeconds);
	// 선체가 이동하는 동안만 항적 이펙트 큐를 재생한다.
	// 호출 위치 · Character_Vehicle.cpp의 CCharacter::Update_VehicleLifetimeEffects
	// deltaSeconds는 이번 갱신에서 경과한 시간(초)이다.
	void Update_ShipWakeGate(f32_t deltaSeconds, const shared_ptr<CCharacter>& owner);
	// 호출 위치 · Character.cpp의 CCharacter::Update_Cues
	// deltaSeconds는 이번 갱신에서 경과한 시간(초)이다.
	void Update_VehiclePresentationControls(f32_t deltaSeconds);
	// 탑승 시 한 번 재생하는 큐와 타는 동안 유지할 큐를 별도 상태로 관리한다.
	void Spawn_VehicleLifetimeCues(
		const shared_ptr<CCharacter>& owner,
		const vector<VEHICLE_LIFETIME_EFFECT_CUE>& cues,
		vector<uint8_t>& states,
		bool_t ambient);
	void Reset_VehicleMaterials(const shared_ptr<CModel>& model);
	bool Try_Get_VehicleCueAge(
		const VEHICLE_SKILL_ENTRY& skill, uint32_t clipIndex, uint32_t startMs, float& age) const;
	void Reject_Vehicle(uint32_t vehicleId, const string& reason);
	void Play_VehicleEvent(const string& event);
	void Queue_VehicleSkillEffects(const VEHICLE_ACTOR_ENTRY& vehicle) const;
	// 호출 위치 · Character_Action.cpp의 CCharacter::Apply_NetworkAction
	void Spawn_FallbackEffect(LostArk::Shared::SKILL_ID iSkillId);
	// 호출 위치 · Character_Cues.cpp의 CCharacter::Spawn_FallbackEffect
	f32_t Get_EffectPlaybackRate() const;
	// 호출 위치 · Character_Action.cpp의 CCharacter::Apply_NetworkAction
	void Update_ActionEmissiveOverride(LostArk::Shared::PLAYER_ACTION_STATE action, LostArk::Shared::SKILL_ID skillId);
	vector<uint64_t> m_CombatSoundHandles;

private:
	// 호출 위치 · Character.cpp의 CCharacter::Create
	CCharacter(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	// 호출 위치 · Character.cpp의 CCharacter::Clone
	CCharacter(const CCharacter& Prototype);

public:
	virtual ~CCharacter();
	// 호출 위치 · Character.cpp의 CCharacter::Create
	virtual HRESULT Initialize_Prototype() override;
	// 호출 위치 · Character.cpp의 CCharacter::Clone
	virtual HRESULT Initialize(void* pArg) override;
	// 호출 위치 · Loading_CharacterPrototype.cpp의 CLoader::Ready_Character_Shared_Prototypes
	static unique_ptr<CCharacter> Create(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	virtual shared_ptr<CPrototype> Clone(void* pArg) override;
};

NS_END
