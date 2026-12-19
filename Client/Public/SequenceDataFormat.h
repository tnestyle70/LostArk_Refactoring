#pragma once

#include "Client_StdDefines.h"

NS_BEGIN(Client)

// descriptor의 선언 상태다. enum에 값이 있어도 각 loader가 그 상태를 실제로 허용하는지는 별도 검사한다.
enum class COMPOSITION_SOURCE_STATUS : uint8_t
{
	SHADOW,
	REFERENCE_ONLY,
	AUTHORITATIVE,
};

// 원본 파일의 역할과 저장소 Data 상대 경로다. 실제 내용 전체를 복제하지 않는다.
// BossCompositionDocument.cpp의 CBossCompositionParser::Parse_Boss에서 참조하는 자료형이다.
struct BOSS_COMPOSITION_SOURCE_DOCUMENT final
{
	string role;
	string path;
};

// 현재 reader가 지원하는 세 가지 typed 참조 종류다. 지원하지 않는 payload는 로드에서 거절한다.
enum class ARENA_SEQUENCER_TRACK_KIND : uint8_t
{
	WORLD_SEQUENCE,
	CAMERA_SHOT,
	ACTOR_PATTERN,
};

// BossCompositionDocument.cpp의 BossCompositionReading::Parse_TrackPayload에서 참조하는 자료형이다.
struct ARENA_WORLD_SEQUENCE_REFERENCE final
{
	string instanceId;
};

// BossCompositionDocument.cpp의 BossCompositionReading::Parse_TrackPayload에서 참조하는 자료형이다.
struct ARENA_CAMERA_SHOT_REFERENCE final
{
	string shotId;
};

// BossCompositionDocument.cpp의 CCompositionDocumentCatalog::Load_Pair에서 지역 선언에 쓰는 형식이다.
struct ARENA_ACTOR_PATTERN_REFERENCE final
{
	string bossCompositionId;
	string patternId;
};

// kind에 대응하는 한 종류의 참조만 저장한다. 로더가 kind와 variant의 대응을 함께 구성한다.
using ARENA_SEQUENCER_TRACK_REFERENCE =
	variant<ARENA_WORLD_SEQUENCE_REFERENCE, ARENA_CAMERA_SHOT_REFERENCE, ARENA_ACTOR_PATTERN_REFERENCE>;

// 트랙 identity와 시작 및 선택적 종료 시각을 ms로 저장한다. endMs 생략과 명시 값을 hasEndMs로 구분한다.
// BossCompositionDocument.cpp의 CBossCompositionParser::Parse_Arena에서 지역 선언에 쓰는 형식이다.
struct ARENA_SEQUENCER_TRACK final
{
	string trackId;
	ARENA_SEQUENCER_TRACK_KIND kind = ARENA_SEQUENCER_TRACK_KIND::WORLD_SEQUENCE;
	ARENA_SEQUENCER_TRACK_REFERENCE reference;
	uint32_t startMs = 0u;
	uint32_t endMs = 0u;
	bool hasEndMs = false;
};

// 두 아레나 descriptor가 저장하는 시계·원본 참조·트랙을 한 값으로 소유한다.
struct ARENA_SEQUENCE_DATA final
{
	string sequencerId;
	string displayName;
	string areaId;
	string bossCompositionId;
	uint32_t revision = 0u;
	uint32_t durationMs = 0u;
	COMPOSITION_SOURCE_STATUS status = COMPOSITION_SOURCE_STATUS::SHADOW;
	vector<BOSS_COMPOSITION_SOURCE_DOCUMENT> sourceDocuments;
	vector<ARENA_SEQUENCER_TRACK> tracks;
};

NS_END
