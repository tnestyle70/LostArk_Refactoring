#pragma once
#include "Client_StdDefines.h"

// 시퀀서 창과 세션이 공유하는 선택 값이다. 대상은 화면의 선택지, 카테고리는 문서 소유자,
// 패널은 같은 문서를 보여 주는 창이다. 이 값은 저장 ID나 네트워크 메시지에 쓰지 않는다.

NS_BEGIN(Client)
// 시퀀서의 행 종류다. 모든 카테고리가 이 enum 하나를 쓰고, 카테고리는 지원하는 행만 고른다.
// 순서가 화면의 행 순서다. 저장 형식이 아니므로 값을 바꿔도 문서는 바뀌지 않는다.
enum class COMPOSITION_TRACK : uint8_t
{
	STAGE,
	ANIMATION,
	LOGIC,
	SUMMON,
	WORLD,
	SCENE_PROFILE,
	EFFECT,
	SOUND,
	CAMERA,
	COLLIDER,
	LIGHT,
	SUBTITLE,
	MATERIAL,
	TRANSFORM,
	TIME_CONTROL,
	SCREEN_POST,
	COMBAT_OBJECT,
	PATTERN,
	COUNT
};

inline constexpr size_t COMPOSITION_TRACK_COUNT = static_cast<size_t>(COMPOSITION_TRACK::COUNT);

// 편집 대상은 저작 상태의 소유자를 고르는 값이다. gameplay의 직업 ID나 보스 ID와 혼용하지 않는다.
enum class COMPOSITION_WORKBENCH_TARGET : uint8_t
{
	BOSS,
	CHARACTER,
	WORLD_OBJECT,
	SEQUENCE,
	MOVIE,
	EFFECT
};

// 공통 버튼에서 활성 편집 세션으로 보내는 요청이다. 보스 서버 시험은 별도의 명령을 쓴다.
enum class COMPOSITION_WORKBENCH_ACTION : uint8_t
{
	PLAY_PREVIEW,
	STOP_PREVIEW,
	DELETE_SELECTION
};

enum class COMPOSITION_WORKBENCH_PANE : uint8_t
{
	SEQUENCER,
	ACTIONS,
	RESOURCES,
	DETAILS,
	PREVIEW,
	BOSS_PATTERN,
	TOOLBAR,
	COUNT,
};

// 쿠크 항목은 아레나 관문 선택이다. 하나의 저작 Composition을 같은 세션에서 편집하고, 관문에 따라 표시할 보스 목록만 바꾼다.
enum class COMPOSITION_WORKBENCH_BOSS : uint8_t
{
	VALTAN,
	KOUKU_SAYDON,
	KOUKU_SAYDON_GATE2,
	KOUKU_SAYDON_GATE3,
	KOUKU_SAYDON_ENCORE,
};

// Composition Actions 패널의 카테고리다. 카테고리 하나가 편집 세션 하나에 대응한다.
enum class COMPOSITION_CATEGORY : uint8_t
{
	EFFECT,
	CHARACTER,
	BOSS_VALTAN,
	BOSS_KOUKU,
	WORLD_OBJECT,
	SEQUENCE,
	MOVIE,
	COUNT
};

inline constexpr size_t COMPOSITION_CATEGORY_COUNT = static_cast<size_t>(COMPOSITION_CATEGORY::COUNT);
NS_END
