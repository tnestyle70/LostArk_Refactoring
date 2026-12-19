#pragma once

#include "Character.h"
#include "Client_StdDefines.h"
#include "Loading_CharacterBoneAnimation.h"
#include "DirectXTK/DDSTextureLoader.h"
#include "Loading_Character.h"
#include "Profiler.h"
#include "ProfilerCaptureIO.h"
#include "Loading_CharacterSkillBinding.h"
#include "ActorCatalog.h"
#include "EffectFailureDiagnostic.h"
#include "ArenaCameraProfile.h"
#include "CharacterCatalog.h"
#include "Loading_BossKoukuSaydon.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"
#include "CameraShakeService.h"
#include "UserSettingsDocument.h"
#include "Collider.h"
#include "Loading_EffectCatalog.h"
#include "Effect_Presentation.h"
#include "Loading_EffectDocumentCodec.h"
#include "EstherActionSoundCueDocument.h"
#include "GameInstance.h"
#include "HitAreaWire.h"
#include "Navigation.h"
#include "Part_Body.h"
#include "Part_Equipment.h"
#include "Part_Vehicle.h"
#include "SquareHoleInstrumentCatalog.h"
#include "Loading_Vehicle.h"
#include "PlayerSkillCatalog.h"
#include "RuntimeAssetRoot.h"
#include "SourceCharacterMaterialParameters.h"
#include "SoundCueCatalog.h"
#include "CombatHUDViewModel.h"
#include "Gameplay/WorldCollisionContract.h"
#include "Gameplay/MaharakaWaterpangContract.h"
#include "MaharakaWaterpangPresentation.h"
#include <cctype>
#include <cstdio>
#include <cstdlib>

NS_BEGIN(Client::CharacterDetail)

inline constexpr f32_t CLIP_BLEND_SECONDS = 0.12f;
/* 우클릭을 누른 채 목표 지점에 닿으면 정지 허용 범위와 재전송 간격
	때문에 초당 약 두 번 서버 IDLE이 짧게 끼어든다. 이 간격보다 짧은
	정지는 RUN을 유지해 클립 전환이 번쩍이는 현상을 막고, 실제 정지는 이
	시간 뒤 반영한다.
	.md/JS/08-10/2026-08-10_LOSTARK_WARLORD_BONE_CHAIN_RESULT.md 7절 참조. */
inline constexpr f32_t LOCOMOTION_IDLE_DELAY_SECONDS = 0.15f;
/* 스킬 조준 방향으로 0.25초 이내에 돌 수 있으면서 격자 경로의
	칸마다 생기는 작은 방향 변화는 부드럽게 따라갈 수 있는 회전 속도다. */
inline constexpr f32_t TURN_DEGREES_PER_SECOND = 720.f;
/* 긴 탈것 몸체에 도보 회전 속도를 그대로 적용하면 제자리에서 급히 도는 것처럼
	보이므로 탑승 전용 회전 속도를 사용한다. */
inline constexpr f32_t VEHICLE_TURN_DEGREES_PER_SECOND = 300.f;
inline constexpr f32_t NETWORK_MOVE_HANDOFF_SECONDS = 0.12f;
/* 08-10 솔버 개편 후 기본 활성 상태다. 계산을 Update_Late로 옮긴 뒤 기존
	스폰 프레임 충돌은 재현되지 않았다. 재발 시 Client.exe의 WER LocalDumps는
	./Workspace\CrashDumps에 저장된다.
	.md/JS/08-10/2026-08-10_LOSTARK_CLOTH_SPRINGBONE_REWRITE_RESULT.md 참조. */
inline constexpr bool_t BONE_CHAINS_ENABLED = true;
inline constexpr f32_t SERVER_TICK_HZ = 30.f;
inline constexpr f32_t INTERPOLATION_DELAY_TICKS = 2.f;
inline constexpr f32_t PLAYBACK_SNAP_TICKS = 6.f;
inline constexpr f32_t PLAYBACK_DRIFT_GAIN = 4.f;
inline constexpr f32_t TELEPORT_DISTANCE_SQ = 100.f;
inline constexpr f32_t ATTACHMENT_RELEASE_BLEND_SECONDS = 0.2f;
inline constexpr f32_t ACTION_SEEK_EPSILON_SECONDS = 0.0001f;
inline constexpr uint64_t MAX_EFFECT_CUE_OCCURRENCES_PER_UPDATE = 256u;
inline constexpr const char_t* ROOT_MOTION_BONE = "b_root";
inline constexpr int32_t ROOT_MOTION_VERTICAL_AXIS = 2;
inline constexpr const wchar_t* EQUIPMENT_PREVIEW_PART_PREFIX = L"Part_80_EquipmentPreview_";

// 대표 호출 위치 · CCharacter::Ready_PartObjects
// spec.iBodyHiddenMeshMask | (isHairHidden 조건을 만족하는 경우 spec.iBodyHairMeshMask를 반환한다. 그 밖에는 0u)를 반환한다.
inline uint32_t ResolveBodyHiddenMeshMask(const CHARACTER_SPEC& spec, const uint32_t occupiedSlotsMask)
{
	const bool_t isHairHidden =
		!spec.isBodyHairFallback ||
		0u != (occupiedSlotsMask & EquipmentPresentationSlotMask(EQUIPMENT_PRESENTATION_SLOT::HEAD));
	return spec.iBodyHiddenMeshMask | (isHairHidden ? spec.iBodyHairMeshMask : 0u);
}

NS_END
