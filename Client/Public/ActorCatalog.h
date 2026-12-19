#pragma once

#include "CharacterDataFormat.h"
#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "CameraShakeService.h"
#include "Network/PacketType.h"
#include "BinaryAsset/ModelAssetData.h"

NS_BEGIN(Client)

// Server 부위 생존 비트와 연결할 수 있는 보스 갑옷 정의의 최대 수다.
inline constexpr size_t MAX_BOSS_ARMOR_PARTS = 4u;
// 보스 한 종류가 정의할 수 있는 연출 수다. 실행 중 생성된 전투 오브젝트 개수와는 별개다.
inline constexpr size_t MAX_BOSS_COMBAT_OBJECT_VISUALS = 32u;

// 보스 갑옷의 표시 정의다. 실제 파괴 여부는 Server snapshot에서 읽는다.
// Valtan.cpp의 CValtan::Ready_ArmorParts에서 참조하는 자료형이다.
struct BOSS_ARMOR_PART_ENTRY final
{
	// BossParts 밸런스 데이터와 같은 부위를 가리키는 저장 ID다.
	string partId;
	// Server의 BOSS_COMBAT_SNAPSHOT::iAlivePartMask에서 해당 부위의 생존 여부를 나타내는 한 비트다.
	uint32_t stateMask = 0u;
	string modelAssetId;
};

enum class BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND : uint8_t
{
	EFFECT_V1,
	EFFECT_V2_GROUP
};

// 독립 전투 오브젝트의 활성 연출을 Effect V2 그룹으로 재생할 때 필요한 입력이다.
struct BOSS_COMBAT_OBJECT_EFFECT_V2_GROUP final
{
	string groupId;
	f32_t playbackRate = 1.f;
	/* Server 적중과 시각 재생을 연결하는 계약이 검증된 경우에만 true다.
	false이면 아래 적중 시각·ID는 기본값으로 두고 그룹 자체의 재생 시간만 사용한다. */
	bool_t bHasHitSync = false;
	uint32_t visualHitMs = 0u;
	string serverHitId;
};

// 낙하 도끼처럼 보스의 손과 별도로 생성되는 전투 오브젝트의 표현 정의다.
// Server의 오브젝트 종류·표현 ID를 이펙트에 연결하며, 손 무기의 소켓 보정값은 사용하지 않는다.
// Valtan.cpp의 CValtan::Stage_LocalPatternAuthoringPreview에서 지역 선언에 쓰고, CValtan::Apply_CombatObjectPresentationEvent에서 매개변수로 받는다.
struct BOSS_COMBAT_OBJECT_VISUAL_ENTRY final
{
	// 복제된 위치(m)·Y축 회전(도)에 시각 배율을 합성해 이펙트 생성 입력을 만든다. 카탈로그 값은 바꾸지 않는다.
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Apply_CombatObjectPresentationEvent (yawDegrees에 event.fYawDegrees 전달)
	float4x4_t Make_WorldRoot(const float3_t& position, const f32_t yawDegrees) const
	{
		float4x4_t root{};
		DirectX::XMStoreFloat4x4(
			&root,
			DirectX::XMMatrixScaling(worldScale.x, worldScale.y, worldScale.z) *
				DirectX::XMMatrixRotationY(DirectX::XMConvertToRadians(yawDegrees)) *
				DirectX::XMMatrixTranslation(position.x, position.y, position.z));
		return root;
	}
	string combatObjectArchetypeId;
	string clientVisualId;
	/* All Effects·Composition에서 편집할 V1 참조는 effectAssetId에 유지한다.
	V2 그룹을 선택하면 제품에서 생성하는 연출만 교체하며 두 방식을 동시에 재생하지 않는다. */
	BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND activeEffectKind = BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1;
	string effectAssetId;
	BOSS_COMBAT_OBJECT_EFFECT_V2_GROUP effectV2Group;
	/* 신뢰성 전송된 HIT_PULSE마다 생성해 자체 수명이 끝날 때까지 재생할 선택적 이펙트다.
	Server는 전투 오브젝트·적중의 ID와 자세를 보내고, 실제 표현 에셋은 Client가 선택한다. */
	string hitEffectAssetId;
	// 지정한 Server 수명 이벤트를 받았을 때 경고 연출을 시작하기 위한 대응 ID다.
	string armedPresentationEventId;
	string armedEffectAssetId;
	bool_t stopActiveOnHit = false;
	// 지정한 Server 이벤트에서 기존 대기 연출을 종료하고 armed 연출로 바꾼다.
	bool_t stopActiveOnArmed = false;
	// armed V1 연출 하나가 종료 부분까지 재생한다. 미리 시작하지 못했으면 같은 에셋을 적중 때 시작한다.
	// 두 armed 플래그가 모두 false이면 armed/hit 공용 에셋은 적중 때만 시작한다.
	bool_t armedEffectOwnsTerminal = false;
	// Server가 정한 전투 오브젝트 위치·방향에 곱할 시각 배율이다.
	float3_t worldScale = {1.f, 1.f, 1.f};
};

/* 원본 LookInfo의 본 부착 파티클 한 건이다. 위치는 원본 단위를 변환한 미터 값이다.
같은 ParticleSystem을 여러 번 붙여도 occurrenceId로 각 부착을 구분한다. */
// Valtan.cpp의 CValtan::Update_DefaultParticles 내부 람다의 매개변수 형식으로 쓰인다.
struct BOSS_DEFAULT_PARTICLE_ENTRY final
{
	string occurrenceId;
	string effectAssetId;
	string boneName;
	float3_t position{};
	float3_t rotationDegrees{};
	float3_t scale{1.f, 1.f, 1.f};
};

// 발탄·유령 발탄의 손 본(b_wp_r_01)에 붙는 도끼 Part의 추가 보정값이다.
// CValtan::Update가 이 값을 CPart_Equipment에 복사한다. 독립 낙하 도끼의 위치·판정과는 무관하다.
struct BOSS_WEAPON_SOCKET_TRANSFORM final
{
	// 길이를 1로 맞춘 소켓 본의 X/Y/Z축을 따른 추가 이동량(m)이다.
	// 본에 포함된 model preScale은 다시 곱하지 않으며, 이후 보스의 presentationScale은 적용된다.
	float3_t positionMeters{};
	// 소켓에 붙이기 전에 추가할 X/Y/Z 회전(pitch/yaw/roll, 도)이다. 두 벡터의 0은 추가 보정 없음이다.
	float3_t rotationDegrees{};
};

// 보스 하나의 표현 정의다. 실제 CValtan·Part 객체와 Server 전투 상태를 이 구조체가 소유하지 않는다.
// Valtan.cpp의 CValtan::Initialize에서 지역 선언에 쓰고, Resolve_ValtanPresentationClip에서 매개변수로 받는다.
struct BOSS_ACTOR_ENTRY final
{
	// BOSS_ACTOR_ENTRY가 presentationClips 멤버로 함께 보관하는 상태다. idle, chase 값은 이 멤버에 속한다.
	struct PRESENTATION_CLIPS final
	{
		string idle;
		string chase;
		string patternWindup;
		string patternActive;
		string patternRecovery;
		string dead;
	};

	string archetypeId;
	string visualAssetId;
	f32_t presentationScale = {};
	// 모델 원본 단위를 변환하는 배율이다. 보스 전체의 표시 배율보다 먼저 적용한다.
	f32_t bodyModelPreScale = {};
	/* 별도 무기가 없는 본체 일체형 표현에서만 0을 허용한다.
	발탄의 표현 계약은 본체와 별도 무기 모델을 모두 요구한다. */
	f32_t weaponModelPreScale = {};
	/* 원본 무기 축을 소켓에 맞추는 X/Y/Z 회전(pitch/yaw/roll, 도)이다.
	모델 원형을 만들 때 배율보다 먼저 적용하며, 별도 무기가 없으면 0이다.
	실행 중 손 위치를 조절하는 아래 weaponSocketTransform과 적용 단계가 다르다. */
	float3_t weaponModelPreRotationDegrees = {};
	// 손 도끼의 세션 보정값이며, 편집기의 Save가 같은 필드를 BossCatalog.json에 기록한다.
	BOSS_WEAPON_SOCKET_TRANSFORM weaponSocketTransform;
	string bodyModel;
	string weaponModel;
	/* 본체 골격의 자세를 공유하는 갑옷 모델이다. 자체 애니메이션을 재생하지 않으며
	선언한 순서대로 Part를 붙인다. */
	vector<string> armorModels;
	/* 본체 골격을 공유하면서 Server의 부위 상태에 따라 표시할 갑옷 정의다.
	배열 순서·Prototype tag가 아닌 partId/stateMask로 전투 상태와 연결한다. */
	vector<BOSS_ARMOR_PART_ENTRY> armorParts;
	vector<BOSS_COMBAT_OBJECT_VISUAL_ENTRY> combatObjectVisuals;
	vector<BOSS_DEFAULT_PARTICLE_ENTRY> defaultParticles;
	string animationSetId;
	string serverProfileId;
	string clientPresentationId;
	string presentationStatus;
	PRESENTATION_CLIPS presentationClips;
};

// Server의 NPC 종류·행동을 Client 모델과 재생 클립에 연결하는 정의다.
// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_NpcTarget에서 지역 선언에 쓰고, EstherCutinPresentationService.cpp의 BuildFramePaths에서 매개변수로 받는다.
struct NPC_ACTOR_ENTRY final
{
	string archetypeId;
	string clientPresentationId;
	string modelAssetId;
	string animationSetId;
	string idleClip;
	string runtimeStatus;
	/* 에스더 소환처럼 Server snapshot의 행동 ID로 재생할 클립 목록이다.
	각 클립을 한 번씩 순서대로 재생하며, 등록되지 않은 행동은 idleClip으로 표시한다. */
	map<string, vector<string>, std::less<>> actionClips;
	/* 에스더 타격 행동의 시작을 기준으로 delayMs 뒤 한 번 재생하는 전체 화면 컷인이다.
	원본 Esther_Skill_<Name> 영상을 UI 기준 해상도의 <framePrefix>_NNN.dds로 변환하며,
	000부터 frameCount-1까지 fps 속도로 재생한다. frameCount가 0이면 컷인이 없다.
	delayMs는 시전자의 호출 기준 SkillDecoDelayTime에서 Server의 소환 착지 대기 1000ms를
	뺀 값이며 음수가 되면 0으로 맞춘다. */
	// EstherCutinPresentationService.cpp의 CEstherCutinPresentationService::Begin에서 지역 선언에 쓰고, BuildFramePaths에서 매개변수로 받는다.
	struct CUTIN_MOVIE final
	{
		string framePrefix;
		uint32_t frameCount = 0;
		f32_t fps = 0.f;
		uint32_t delayMs = 0;
	};
	CUTIN_MOVIE cutinMovie;
	/* "esther"이면 전용 NPC 셰이더를 사용하고, 빈 값이면 공용 애니메이션 메시 셰이더를 쓴다.
	등록되지 않은 프로필은 JSON을 읽을 때 거부한다. */
	string shaderProfile;
};

/* 탑승 중 직업별 본체가 재생할 자세다. 해당 직업 모델에 변환해 둔
"<armature>_ride_<mode>_*" 클립 이름을 참조한다. */
// Character.cpp의 CCharacter::Resolve_LocomotionClip에서 지역 선언에 쓰는 형식이다.
struct VEHICLE_RIDER_ENTRY final
{
	CHARACTER_CLASS_ID characterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	string idleClip;
	string runClip;
};

// 같은 탈것 스킬이라도 직업별 탑승자 본체가 재생할 클립 체인은 다를 수 있다.
// Character.cpp의 CCharacter::Apply_NetworkAction에서 지역 선언에 쓰는 형식이다.
struct VEHICLE_SKILL_RIDER_ENTRY final
{
	CHARACTER_CLASS_ID characterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	vector<string> clips;
};

/* 탈것 스킬의 Particle notify 묶음을 V1 Effect 문서 하나로 복원한 재생 항목이다.
startMs는 전체 스킬이 아니라 clipIndex가 가리키는 클립 시작부터의 시간(ms)이다. */
// Character.cpp의 CCharacter::Update_VehicleSkillCues에서 지역 선언에 쓰는 형식이다.
struct VEHICLE_SKILL_EFFECT_CUE final
{
	uint32_t clipIndex = 0u;
	string effectAssetId;
	uint32_t startMs = 0u;
	bool_t bStopAtCueEnd = false;
	/* "followPolicy": "SNAPSHOT"이면 스킬 시작 위치에 이펙트 root를 남겨
	탈것 이동에 끌려가지 않게 한다. 문서 내부의 본 부착 항목은 계속 해당 본을 따른다. */
	bool_t bSnapshotRoot = false;
};

/* 탈것 스킬 클립의 원본 AKEvent를 Vehicle 사운드 카탈로그에서 찾아 재생한다.
startMs는 clipIndex가 가리키는 클립 시작 기준 시간(ms)이다. */
// Character.cpp의 CCharacter::Update_VehicleSkillCues에서 참조하는 자료형이다.
struct VEHICLE_SKILL_SOUND_CUE final
{
	uint32_t clipIndex = 0u;
	string event;
	uint32_t startMs = 0u;
};

/* 반복 이동 클립에서 발이 지면에 닿는 원본 floor-material notify에 대응한다.
startMs는 스킬 시작이 아닌 clip의 시작을 기준으로 한 발소리 시점(ms)이다. */
// Character.cpp의 CCharacter::Update_VehicleLocomotionSoundCues에서 참조하는 자료형이다.
struct VEHICLE_LOCOMOTION_SOUND_CUE final
{
	string clip;
	uint32_t startMs = 0u;
	string event;
};

// 지정 클립의 startMs에서 CAMERA_SHAKE_SPEC으로 카메라 흔들림을 요청한다.
struct VEHICLE_SKILL_SHAKE_CUE final
{
	uint32_t clipIndex = 0u;
	uint32_t startMs = 0u;
	string payload;
	CAMERA_SHAKE_SPEC Spec;
};

// 스킬 클립의 특정 시점부터 조명 밝기 배율을 적용하고 초 단위로 진입·유지·종료한다.
struct VEHICLE_DIRECTIONAL_LIGHT_CUE final
{
	uint32_t clipIndex = 0u, startMs = 0u;
	f32_t fadeInSeconds = 0.f, holdSeconds = 0.f, fadeOutSeconds = 0.f;
	f32_t brightnessMultiplier = 1.f;
};

// 재질 벡터 변화에서 사용할 시간(초)과 네 성분의 값이다.
struct VEHICLE_MATERIAL_VECTOR_KEY final
{
	f32_t seconds = 0.f;
	array<f32_t, 4> value{};
};
// 클립 내 startMs에서 지정 재질 매개변수의 키 목록을 재생한다.
struct VEHICLE_MATERIAL_VECTOR_CUE final
{
	uint32_t clipIndex = 0u, startMs = 0u;
	string parameter;
	vector<VEHICLE_MATERIAL_VECTOR_KEY> keys;
};

// Server가 수행하는 탈것 스킬에 대응할 단축 슬롯과 탈것·직업별 탑승자의 연속 클립·연출이다.
// Character.cpp의 CCharacter::Apply_NetworkAction에서 지역 선언에 쓰고, CCharacter::Update_VehicleSkillCues에서 매개변수로 받는다.
struct VEHICLE_SKILL_ENTRY final
{
	// 이 항목의 riders 원소를 차용한다. 없으면 nullptr이며, 소유 항목 파괴·목록 재할당 뒤에는 다시 찾아야 한다.
	// 호출 위치 · Character.cpp의 CCharacter::Apply_NetworkAction
	const VEHICLE_SKILL_RIDER_ENTRY* Find_Rider(const CHARACTER_CLASS_ID characterClass) const
	{
		// 판단 1. riders의 항목이 조건을 만족하면 &rider을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
		for (const VEHICLE_SKILL_RIDER_ENTRY& rider : riders)
		{
			if (rider.characterClass == characterClass)
			{
				return &rider;
			}
		}
		return nullptr;
	}
	uint32_t skillId = 0u;
	string inputSlot;
	vector<string> vehicleClips;
	f32_t flightLoopStartSeconds = 0.f;
	f32_t flightLoopEndSeconds = 0.f;
	f32_t flightLandingStartSeconds = 0.f;
	vector<VEHICLE_SKILL_RIDER_ENTRY> riders;
	vector<VEHICLE_SKILL_EFFECT_CUE> effectCues;
	vector<VEHICLE_SKILL_SOUND_CUE> soundCues;
	vector<VEHICLE_SKILL_SHAKE_CUE> shakeCues;
	vector<VEHICLE_DIRECTIONAL_LIGHT_CUE> directionalLightCues;
	vector<VEHICLE_MATERIAL_VECTOR_CUE> materialVectorCues;
};

/* 탑승 성공부터의 경과 시간(ms)으로 시작한다. ambient 반복 연출은 탈것 교체까지 유지하고,
mount 연출은 한 번 재생한 뒤 자체 수명에 따라 끝난다. */
// Character.cpp의 CCharacter::Update_VehicleLifetimeEffects 내부 람다에서 참조하는 자료형이다.
struct VEHICLE_LIFETIME_EFFECT_CUE final
{
	string effectAssetId;
	uint32_t startMs = 0u;
};

/* Server가 복제하는 EFTable_Vehicle의 vehicleId를 Client의 탈것 표현과 연결한다.
모델·탑승 자세·연출의 정의이며, 현재 탑승 상태나 이동 판정을 소유하지 않는다. */
// Character.cpp의 CCharacter::Find_VehicleRider에서 지역 선언에 쓰고, CCharacter::Queue_VehicleSkillEffects에서 매개변수로 받는다.
struct VEHICLE_ACTOR_ENTRY final
{
	// 아래 조회는 이 항목의 vector 원소를 차용하며, 해당 조건이 없으면 nullptr이다.
	// 소유 항목을 파괴하거나 목록을 재할당하면 차용 주소도 무효가 되므로 저장한 주소를 재사용하지 않는다.
	// 대표 호출 위치 · DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools (characterClass에 ridingPlayer.eCharacterClass 전달)
	const VEHICLE_RIDER_ENTRY* Find_Rider(const CHARACTER_CLASS_ID characterClass) const
	{
		// 판단 1. riders의 항목이 조건을 만족하면 &rider을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
		for (const VEHICLE_RIDER_ENTRY& rider : riders)
		{
			if (rider.characterClass == characterClass)
			{
				return &rider;
			}
		}
		return nullptr;
	}

	// 대표 호출 위치 · Character.cpp의 CCharacter::Apply_NetworkAction
	// skills를 순회해 조건에 맞는 항목의 &skill를 반환한다. 찾지 못하면 nullptr다.
	const VEHICLE_SKILL_ENTRY* Find_Skill(const uint32_t skillId) const
	{
		// 판단 1. skills의 항목이 조건을 만족하면 &skill을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
		for (const VEHICLE_SKILL_ENTRY& skill : skills)
		{
			if (skill.skillId == skillId)
			{
				return &skill;
			}
		}
		return nullptr;
	}

	// 호출 위치 · PlayerController.cpp의 CPlayerController::Poll_VehicleSkillSlots (inputSlot에 slot.pInputSlot 전달)
	// skills를 순회해 조건에 맞는 항목의 &skill를 반환한다. 찾지 못하면 nullptr다.
	const VEHICLE_SKILL_ENTRY* Find_SkillBySlot(const string_view inputSlot) const
	{
		// 판단 1. skills의 항목이 조건을 만족하면 &skill을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
		for (const VEHICLE_SKILL_ENTRY& skill : skills)
		{
			if (skill.inputSlot == inputSlot)
			{
				return &skill;
			}
		}
		return nullptr;
	}
	uint32_t vehicleId = 0u;
	string archetypeId;
	string modelAssetId;
	f32_t modelPreScale = 0.f;
	string seatBone;
	string vehicleIdleClip;
	string vehicleRunClip;
	vector<VEHICLE_RIDER_ENTRY> riders;
	vector<VEHICLE_SKILL_ENTRY> skills;
	vector<VEHICLE_LOCOMOTION_SOUND_CUE> locomotionSoundCues;
	vector<VEHICLE_LIFETIME_EFFECT_CUE> ambientEffectCues;
	vector<VEHICLE_LIFETIME_EFFECT_CUE> mountEffectCues;
	string mountSoundEvent;
	string dismountSoundEvent;
	vector<CHARACTER_MATERIAL_PARAMETERS> modelMaterialParameters;
	string runtimeStatus;
	bool_t seatBoneRotatesRider = false;
	// EFTable_VoyageShip에서 온 배는 선박 NPC 창의 목록에만 표시한다.
	bool_t isShip = false;
	// 원본 선박 1레벨의 최대 보급량이다. 항해 HUD가 게이지 용량으로 읽으며 0이면 해당 값이 없다.
	uint32_t iMaxSupply = 0u;
	/* 좌석 본에 더할 탈것 root 공간의 이동량(m)이다. 배처럼 수면 위 좌석 본이 없는 경우
	갑판에 서도록 탑승자 위치를 보정한다. */
	float3_t seatOffset = {0.f, 0.f, 0.f};
	// 모델 원형에 적용할 Y축 회전(도)이다. -90은 원본의 +X 전방을 +Z로 맞춘다.
	f32_t modelYawDegrees = -90.f;
	/* 모델 원형의 배율 적용 뒤 +Y로 올릴 높이(m)다. 메시와 본을 함께 이동한다.
	배의 용골 기준 원점을 보정해 가장 낮은 정점이 Server의 해상 이동 높이에 놓이게 한다.
	다른 탈것은 0으로 둔다. */
	f32_t modelLiftMeters = 0.f;
};

// Server 몬스터 종류를 시각 모델과 행동별 클립에 연결한다. 공격 판정·피해량은 포함하지 않는다.
// ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot에서 지역 선언에 쓰는 형식이다.
struct MONSTER_ACTOR_ENTRY final
{
	// MONSTER_ACTOR_ENTRY가 attackPresentations의 원소로 보관한다. 한 원소에는 clip, playbackRate 값이 함께 들어간다.
	struct ATTACK_PRESENTATION final
	{
		string clip;
		f32_t playbackRate = 1.f;
		// 공격 클립 종료 때 생성하고 자체 수명에 따라 끝낼 선택적 이펙트다.
		string endEffectAssetId;
	};

	// MONSTER_ACTOR_ENTRY가 presentationClips 멤버로 함께 보관하는 상태다. idle, chase 값은 이 멤버에 속한다.
	struct PRESENTATION_CLIPS final
	{
		string idle;
		string chase;
		string hit;
		string dead;
	};

	string archetypeId;
	string clientPresentationId;
	string modelAssetId;
	f32_t modelScale = 1.f;
	f32_t modelYawDegrees = 0.f;
	vector<ATTACK_PRESENTATION> attackPresentations;
	f32_t hitDurationSeconds = 0.f;
	PRESENTATION_CLIPS presentationClips;
	string runtimeStatus;
};

// JSON에서 읽은 표현 정의를 프로세스 메모리에 보관한다. GameObject 생성·수명 관리는 각 소비자가 맡는다.
// 여기서 canonical(정본)은 편집하여 저장하는 Data/Actors/BossCatalog.json 같은 저작 원본을 뜻한다.
// 현재 Initialize는 CProjectDataRoot로 그 원본을 직접 읽는다. publisher의 DataFiles 산출물과 이 캐시는 별개다.
// 초기화 성공 후 파일을 다시 읽는 API는 없으며, 런타임 값을 바꾸거나 파일을 저장해도 서로 자동 동기화되지 않는다.
class CActorCatalog final
{
public:
	// 모델을 소유한 카탈로그 항목의 재질 설정으로 제품과 미리보기의 로드 입력을 함께 만든다.
	// characterAssetId가 있으면 그 캐릭터가 소유한 모델만 허용하고, 비어 있으면 등록된 비플레이어 모델도 찾는다.
	// 실패하면 outDesc를 보존하고 원인은 outStatus로 돌려준다.
	// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset
	static bool_t Build_ModelLoadDescription(
		string_view modelAssetId,
		Engine::MODEL_ASSET_LOAD_DESC& outDesc,
		string& outStatus,
		string_view characterAssetId = {});
	// 파생 static/skinned 모델에 재질을 제공할 원본 모델을 명시한다. 빈 원본은 정확한 모델 ID 조회를 유지한다.
	// 원본을 지정하면 실제 재질 슬롯이 대응해야 하며, 재질 이름 검색이나 셰이더 계열 대체로 추정하지 않는다.
	// 실패하면 outDesc를 보존하고 원인은 outStatus로 돌려준다.
	// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Stage_SelectedModel
	static bool_t Build_DerivedModelLoadDescription(
		string_view modelAssetId,
		string_view materialSourceModelAssetId,
		Engine::MODEL_ASSET_LOAD_DESC& outDesc,
		string& outStatus);
	// Find_*는 초기화 실패·대상 없음에 nullptr을 반환하고, 성공하면 캐시 원소의 주소를 빌려준다.
	// Get_* 목록 참조도 캐시를 차용한다. 초기화 성공 후 목록을 교체하지 않아 종료까지 주소가 유지되지만,
	// 도끼 보정값은 setter로 바뀔 수 있으므로 반환값은 독립된 스냅샷이 아니며 호출자가 해제해서는 안 된다.
	// 대표 호출 위치 · Character.cpp의 CCharacter::Initialize (networkClassId에 m_pSpec->eCharacterClass 전달)
	static const CHARACTER_ACTOR_ENTRY* Find_Character(CHARACTER_CLASS_ID networkClassId);
	// 대표 호출 위치 · Valtan.cpp의 CValtan::Initialize (archetypeId에 desc.strArchetypeId 전달)
	static const BOSS_ACTOR_ENTRY* Find_Boss(string_view archetypeId);
	static const vector<BOSS_ACTOR_ENTRY>& Get_Bosses();
	// 각 성분이 유한하고 위치 ±10m·회전 ±360도 이내인지 검사한다. 입력이나 캐시는 변경하지 않는다.
	static bool_t Validate_BossWeaponSocketTransform(const BOSS_WEAPON_SOCKET_TRANSFORM& value);
	// 메인 스레드의 도끼 편집기가 발탄/유령 발탄의 메모리 캐시 값만 바꾼다.
	// CValtan::Update가 다음 갱신에 읽으며, JSON 저장·게시·Server 전투 상태 변경은 수행하지 않는다.
	// 대상·범위 검증에 실패하면 기존 값을 유지하고 status에 이유를 돌려준다.
	static bool_t Set_ValtanWeaponSocketTransform(
		string_view archetypeId, const BOSS_WEAPON_SOCKET_TRANSFORM& value, string& status);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_CombatObjectSpawn (bossArchetypeId에 source->second.strArchetypeId 전달)
	static const BOSS_COMBAT_OBJECT_VISUAL_ENTRY* Find_BossCombatObjectVisual(
		string_view bossArchetypeId, string_view combatObjectArchetypeId, string_view clientVisualId);
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (archetypeId에 iter->second.strArchetypeId 전달)
	static const NPC_ACTOR_ENTRY* Find_Npc(string_view archetypeId);
	static const vector<NPC_ACTOR_ENTRY>& Get_Npcs();
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Update_ShipCamera (vehicleId에 player.iVehicleId 전달)
	static const VEHICLE_ACTOR_ENTRY* Find_Vehicle(uint32_t vehicleId);
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_Target
	static const VEHICLE_ACTOR_ENTRY* Find_VehicleByArchetype(string_view archetypeId);
	static const vector<VEHICLE_ACTOR_ENTRY>& Get_Vehicles();
	// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot (archetypeId에 iter->second.strArchetypeId 전달)
	static const MONSTER_ACTOR_ENTRY* Find_Monster(string_view archetypeId);
	static const vector<MONSTER_ACTOR_ENTRY>& Get_Monsters();
	// 마지막 초기화 결과 문자열을 차용한다. 이 조회 자체는 초기화를 시작하지 않는다.
	static const string& Get_Status();

public:
	// 최초 성공 때만 전체 카탈로그를 준비한다. 하나라도 실패하면 준비한 목록을 모두 비우고 false를 반환한다.
	// 내부 동기화가 없으므로 여러 스레드가 읽기 시작하기 전에 초기화를 끝내야 한다.
	// 대표 호출 위치 · CharacterSelectWindowView.cpp의 CCharacterSelectWindowView::Update_Stage
	static bool_t Initialize();
};

NS_END
