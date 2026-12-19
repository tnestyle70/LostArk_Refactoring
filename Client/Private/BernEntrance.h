#pragma once

#include "Level_Bern.h"
#include "Client_StdDefines.h"
#include "DataJson.h"

// 이 Level에서 사용하는 베른 최초 입장 연출의 카메라 입력과 세션 재생 상태를 선언한다.
NS_BEGIN(Client::BernEntrance)
inline constexpr const wchar_t* BERN_CASTLE_BGM_ASSET_ID = L"Sound/BGM/BernCastle/bgm_berntown_mscene01_thecapital.wav";

/* Bern entrance cinematic: an authoring-owned single camera cue that plays
	   once on entry. The validation mirrors the pattern-free death-cue rules of
	   the Valtan cinematic camera document so both consume the same sampler. */
inline constexpr uint64_t BERN_ENTRANCE_CINEMATIC_OWNER_ID = 0x4245524E43494E45ull;

// Advance the shared cue clock at half speed, including sampling and completion.
inline constexpr f32_t BERN_ENTRANCE_PLAYBACK_RATE = 0.5f;

// Main-thread presentation state outlives Level instances, not the Client process.
extern bool_t s_hasPresentedBernEntranceThisSession;

// Main-thread only; survives level changes and is never written to the authored JSON.
// 이번 세션의 기본 컷신 FOV만 35도로 시작한다. 저작 cue와 일반 카메라는 보존한다.
extern optional<f32_t> s_bernEntranceFovYOverride;

inline constexpr const char_t* BERN_ENTRANCE_CAMERA_SCHEMA = "lostark.level-entrance-camera";

inline constexpr uint32_t BERN_ENTRANCE_CAMERA_FORMAT_VERSION = 1u;

inline constexpr uint32_t BERN_ENTRANCE_MAX_DURATION_MS = 60000u;

inline constexpr size_t BERN_ENTRANCE_MAX_KEYFRAME_COUNT = 64u;

inline constexpr f32_t BERN_ENTRANCE_MAX_SHAKE_AMPLITUDE = 2.f;

inline constexpr uint32_t BERN_ENTRANCE_MAX_SHAKE_DURATION_MS = 1000u;

inline constexpr f32_t BERN_ENTRANCE_MAX_WORLD_COORDINATE = 100000.f;

// 호출 위치 · Level_Bern.cpp의 BernEntrance::Parse_BernEntranceCamera (value에 cue.strCueId 전달)
bool_t Is_EntranceStableId(const string& value);

// 호출 위치 · Level_Bern.cpp의 BernEntrance::Parse_BernEntranceCamera
bool_t Is_ExactEntranceObject(const DATA_JSON_VALUE& value, const std::initializer_list<const char_t*> keys);

// 호출 위치 · Level_Bern.cpp의 BernEntrance::Parse_BernEntranceCamera (outValue에 cue.strCueId 전달)
bool_t Read_EntranceString(const DATA_JSON_VALUE& parent, const char_t* key, string& outValue);

// 호출 위치 · Level_Bern.cpp의 BernEntrance::Parse_BernEntranceCamera (outValue에 cue.iDurationMs 전달)
bool_t Read_EntranceUnsigned(
	const DATA_JSON_VALUE& parent, const char_t* key, const uint32_t maximum, uint32_t& outValue);

// 호출 위치 · Level_Bern.cpp의 BernEntrance::Parse_BernEntranceCamera (outValue에 keyframe.vEye 전달)
bool_t Read_EntranceFloat3(const DATA_JSON_VALUE& parent, const char_t* key, float3_t& outValue);

// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Ready_EntranceCinematic
// cue의 값을 출력 참조 outCue로 옮긴다.
bool_t Parse_BernEntranceCamera(
	const std::filesystem::path& path, VALTAN_CINEMATIC_CAMERA_CUE& outCue, string& outStatus);
NS_END
