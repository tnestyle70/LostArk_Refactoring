#pragma once

#include "Server_Defines.h"

// 게시 bootstrap에서 읽어 서버가 보관하는 발탄 타임라인 행과 패턴 실행 조건이다.

NS_BEGIN(LostArk::Server)

enum class VALTAN_TIMELINE_ARENA_STATE : uint8_t
{
	FRESH,
	ORDINARY_WALLS_GONE,
	ALL_WALLS_GONE,
	FLOOR84_GONE,
	FLOOR84_AND_30_GONE,
	// Debug 프리셋이다. 제품 진행에서는 84줄 이후 30줄 지형 상태로 넘어간다.
	FLOOR30_GONE
};

enum class VALTAN_TIMELINE_PROP_STATE : uint8_t
{
	HIDDEN,
	FOUR_PILLARS_INTACT
};

enum class VALTAN_TIMELINE_ENTRY_TYPE : uint8_t
{
	MECHANIC,
	NORMAL
};

// Timeline의 한 행에서 실행할 pattern ID와 반복 횟수다. 실행은 기존 ValtanBrain의 패턴 경로를 사용한다.
// 주요 사용처 · CGameRoom::Prepare_ValtanTimelineRowBeforeBrain(GameRoom_ValtanTest.cpp), CGameRoom::Restore_ValtanTimelineRowAfterBrain(GameRoom_ValtanTest.cpp)
struct VALTAN_TIMELINE_PATTERN_ACTION final
{
	string strPatternId;
	uint32_t iRepeat = 0;
};

// Debug에서 선택할 시간 순서 occurrence다. 한 행에 여러 패턴을 묶어도 각 action은 기존 CValtanBrain 경로로 실행한다.
// 주요 사용처 · CGameRoom::Prepare_ValtanTimelineRowBeforeBrain(GameRoom_ValtanTest.cpp), CGameRoom::Restore_ValtanTimelineRowAfterBrain(GameRoom_ValtanTest.cpp)
struct VALTAN_TIMELINE_ROW final
{
	string strRowId;
	// strRowId에서 FNV-1a32로 만든 wire 명령 키다. 화면 순번과 분리하여 저작 순서를 바꿔도 같은 ID를 유지한다.
	uint32_t iCommandId = 0;
	uint32_t iOrdinal = 0;
	uint32_t iSectionHealthBar = 0;
	VALTAN_TIMELINE_ENTRY_TYPE eEntryType = VALTAN_TIMELINE_ENTRY_TYPE::NORMAL;
	VALTAN_TIMELINE_ARENA_STATE eArenaState = VALTAN_TIMELINE_ARENA_STATE::FRESH;
	VALTAN_TIMELINE_PROP_STATE ePropState = VALTAN_TIMELINE_PROP_STATE::HIDDEN;
	vector<VALTAN_TIMELINE_PATTERN_ACTION> PatternActions;
};

// 게시된 발탄 발생 순서의 서버 판정용 정의다. 행의 wire command ID와 표시 순번은 서로 다른 값이다.
// 주요 사용처 · CGameRoom::Prepare_ValtanTimelineRowBeforeBrain(GameRoom_ValtanTest.cpp), CGameRoom::Restore_ValtanTimelineRowAfterBrain(GameRoom_ValtanTest.cpp)
struct VALTAN_TIMELINE_DEFINITION final
{
	string strEncounterId;
	string strTimelineId;
	vector<VALTAN_TIMELINE_ROW> Rows;
};

NS_END
