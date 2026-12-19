#pragma once

#include "Valtan.h"
#include "Client_StdDefines.h"
#include "Loading_BossValtan.h"
#include "ActionPresentationTimeline.h"
#include "ActorCatalog.h"
#include "Loading_BossValtanAnimationBinding.h"
#include "AnimationTargetService.h"
#include "Character.h"
#include "Body_Valtan.h"
#include "Collider.h"
#include "CameraShakeService.h"
#include "EffectV2_Catalog.h"
#include "EffectV2_Runtime.h"
#include "Effect_Presentation.h"
#include "EncounterPatternReference.h"
#include "GameInstance.h"
#include "Gameplay/CombatObjectHitChain.h"
#include "Model.h"
#include "Navigation.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "ValtanPatternTree.h"
#include "WorldGameplayDocument.h"
#include "HitAreaWire.h"
#include "Part_Equipment.h"
#include "Transform.h"
#include "Gameplay/KoukuTargetTracking.h"
#include <cstdlib>

NS_BEGIN(Client::ValtanDetail)

inline uint64_t g_iRaidBgmOwnershipGeneration = 0u;
inline constexpr const char_t* VALTAN_LEFT_HAND_BONE = "bip001-l-hand";

inline constexpr f32_t VALTAN_SERVER_TICK_HZ = 30.f;
inline constexpr f32_t VALTAN_PRESENTATION_SEEK_EPSILON_SECONDS = 1.f / 120.f;
inline constexpr f32_t HIT_FLASH_DURATION_SECONDS = 0.12f;
inline constexpr f32_t HIT_FLASH_PEAK_INTENSITY = 4.f;
inline constexpr f32_t NETWORK_INTERPOLATION_DELAY_TICKS = 2.f;
inline constexpr f32_t NETWORK_PLAYBACK_SNAP_TICKS = 6.f;
inline constexpr f32_t NETWORK_PLAYBACK_DRIFT_GAIN = 4.f;
inline constexpr f32_t NETWORK_TELEPORT_DISTANCE_SQ = 100.f;
inline constexpr f32_t NETWORK_TURN_DEGREES_PER_SECOND = 720.f;
inline constexpr f32_t VALTAN_GHOST_PORTAL_RUSH_START_SECONDS = 0.3f;
inline constexpr f32_t VALTAN_GHOST_PORTAL_RUSH_END_SECONDS = 1.6f;
inline constexpr f32_t VALTAN_GHOST_PORTAL_BODY_TERMINAL_HIDE_MS = 1600.f;
inline constexpr f32_t VALTAN_TARGET_FOLLOW_ROOT_YAW_OFFSET_DEGREES = 180.f;
inline constexpr const char_t* ROOT_MOTION_BONE = "b_root";
inline constexpr int32_t ROOT_MOTION_VERTICAL_AXIS = 2;
inline constexpr int32_t ROOT_MOTION_LOCK_ALL_AXES = -1;
inline constexpr const char_t* VALTAN_ENTRANCE_PATTERN_ID = "VALTAN_ENTRANCE_WHIRLWIND";
inline constexpr const char_t* VALTAN_CINEMATIC_ENTRANCE_PATTERN_ID = "VALTAN_ENTRANCE_CINEMATIC";
inline constexpr const char_t* VALTAN_IDLE_CINEMATIC_ENTRANCE_PATTERN_ID = "VALTAN_ENTRANCE_CINEMATIC_IDLE";
inline constexpr const char_t* VALTAN_GHOST_TRANSITION_PATTERN_ID = "VALTAN_GHOST_TRANSITION_15";
inline constexpr const char_t* VALTAN_GHOST_PHASE_ACTION_ID = "valtan.mechanic.ghost-transition-15.ghost";
inline constexpr const wchar_t* VALTAN_BGM_M05_ASSET_ID = L"Sound/BGM/Valtan/EventMixes/"
														  L"bgm_heartrb_ed_m05_mscene_valtanrevive.wav";
inline constexpr const wchar_t* VALTAN_BGM_M06_ASSET_ID = L"Sound/BGM/Valtan/EventMixes/"
														  L"bgm_heartrb_ed_m06_battle_valtan_1stphase_out.wav";
inline constexpr const wchar_t* VALTAN_BGM_M07_ASSET_ID = L"Sound/BGM/Valtan/M07_FakeDead__477456395.wav";
inline constexpr const wchar_t* VALTAN_BGM_M08_ASSET_ID = L"Sound/BGM/Valtan/M08_ValtanPhase2__575767475.wav";
inline constexpr const wchar_t* VALTAN_BGM_M09_ASSET_ID = L"Sound/BGM/Valtan/EventMixes/"
														  L"bgm_heartrb_ed_m09_mscene_valtandead.wav";

// 대표 호출 위치 · CValtan::Stage_LocalPatternAuthoringPreview
// 발탄 패턴의 월드 기준점으로 사용할 아레나 중심을 읽어 성공한 경우에만 출력 좌표에 전달한다.
bool Try_ReadValtanArenaCenter(float3_t& center, string& status);

// 대표 호출 위치 · CValtan::Spawn_DuePatternEffectCues (slot에 Cue.strAnchorSlotId 전달)
// 큐의 앵커 종류가 고정 아레나 중심을 가리키는지 판정한다.
inline bool Is_ArenaCenterCueAnchor(const string_view slot)
{
	return slot == "arena.center" || slot == "arena.center.facing" || slot == "arena.center.target-follow";
}

// 대표 호출 위치 · CValtan::Spawn_DuePatternEffectCues (Center에 center->second 전달)
// 로컬 미리보기가 사용할 대상의 수평 회전각을 찾아 출력한다.
bool Try_ReadLocalPreviewTargetYaw(const shared_ptr<CTransform>& Target, const float3_t& Center, f32_t& OutYawDegrees);

// 대표 호출 위치 · CValtan::Spawn_DuePatternEffectCues (slot에 Cue.strAnchorSlotId 전달)
// 큐 위치를 맵 기준 앵커에서 가져와야 하는지 검사한다.
inline bool Is_MapCueAnchor(const string_view slot)
{
	return slot == "map";
}

// 대표 호출 위치 · CValtan::Spawn_DuePatternEffectCues (slot에 Cue.strAnchorSlotId 전달)
// 패턴의 착지 순간에 보관한 위치를 사용할 큐인지 판정한다.
inline bool Is_PatternLandingSnapshotCueAnchor(const string_view slot)
{
	return slot == "pattern.landing.snapshot";
}

// 대표 호출 위치 · CValtan::Spawn_DuePatternEffectCues (slot에 Cue.strAnchorSlotId 전달)
// 패턴 대상의 스냅샷 위치를 기준으로 사용할 큐인지 구분한다.
inline bool Is_PatternTargetSnapshotCueAnchor(const string_view slot)
{
	return slot == "pattern.target.snapshot";
}

// 대표 호출 위치 · CValtan::Apply_CombatObjectPresentationEvent (archetypeId에 event.strCombatObjectArchetypeId 전달)
// 전투 오브젝트에서 재생하는 소리가 어느 발생원에 속하는지 구분할 키를 만든다.
inline string Make_CombatObjectSoundSourceKey(const string_view archetypeId, const string_view hitId)
{
	return string(archetypeId) + "\n" + string(hitId);
}

// 대표 호출 위치 · CValtan::Spawn_DuePatternSoundCues
// 출력 OutTimings의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
bool Build_PatternTimeline(
	const shared_ptr<Engine::CModel>& pModel,
	const span<const Client::BOSS_PATTERN_ANIMATION_CLIP> Clips,
	vector<Client::ACTION_PRESENTATION_CLIP_TIMING>& OutTimings,
	vector<uint32_t>* pOutAnimationIndices = nullptr);

// 호출 위치 · Build_EffectV2OccurrenceClocksForAction
// 출력 OutClocks의 기존 원소를 비우고 이번 호출에서 수집한 항목을 담는다.
bool Build_EffectV2OccurrenceClocks(
	const shared_ptr<Engine::CModel>& pModel,
	const span<const Client::BOSS_PATTERN_ANIMATION_CLIP> Clips,
	vector<Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK>& OutClocks);

// 대표 호출 위치 · CValtan::Apply_NetworkState
// 현재 액션의 V2 이펙트 occurrence별 시작·재생 기준 시각을 구성한다.
bool Build_EffectV2OccurrenceClocksForAction(
	const shared_ptr<Engine::CModel>& pModel,
	const unordered_map<string, vector<Client::BOSS_PATTERN_ANIMATION_CLIP>>& Bindings,
	const string_view strActionId,
	vector<Client::EFFECT_V2_CLIP_OCCURRENCE_CLOCK>& OutClocks);

// 대표 호출 위치 · CValtan::Apply_NetworkState (반환값을 pClip에 저장)
// 발탄의 현재 연출 액션에 배정한 애니메이션 클립을 결정한다.
const string* Resolve_ValtanPresentationClip(
	const Client::BOSS_ACTOR_ENTRY& Actor, const LostArk::Shared::WORLD_ENTITY_ACTION action);

// 시각이 같은 이펙트·효과음·카메라 흔들림도 동일한 발생 ID 순서로 소비한다.
template <typename TCue> bool Compare_CueTime(const TCue& left, const TCue& right)
{
	return tie(left.strClipOccurrenceId, left.iStartMs, left.strOccurrenceId) <
		   tie(right.strClipOccurrenceId, right.iStartMs, right.strOccurrenceId);
}

NS_END
