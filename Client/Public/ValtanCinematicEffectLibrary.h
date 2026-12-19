#pragma once

#include "Client_StdDefines.h"

// 발탄 원본 시네마틱 sequence에서 공용으로 조회할 이펙트 리소스·배치 시간 목록을 선언한다.

#include "EffectResourceCatalog.h"

NS_BEGIN(Client)

// The Arena preview and authoring library share the exact source sequence routes.
// Effect IDs are read from those sequences, never inferred from asset names.
// Level_ValtanArena.cpp의 CLevel_ValtanArena::Debug_SampleActionWorkbenchCinematic에서 firstStageId·patternId 값을 읽는다.
struct VALTAN_SOURCE_CINEMATIC_ROUTE final
{
	string_view patternId, suffix, firstStageId;
	uint32_t stageOffsetMs;
	std::u8string_view displayName;
};
inline constexpr array<VALTAN_SOURCE_CINEMATIC_ROUTE, 5u> VALTAN_SOURCE_CINEMATIC_ROUTES = {{
	{"VALTAN_ENTRANCE_CINEMATIC", "entrance", "ESTABLISH", 0u, u8"\uc9c4\uc785 / Entrance"},
	{"VALTAN_ARENA_BREAK_109", "phase2", "IMPACT_HOLD", 600u, u8"2\ud398\uc774\uc988 / Phase 2"},
	{"VALTAN_SIX_PIZZA_106", "roar", "STEP_04", 0u, u8"\ud53c\uc790 / Roar"},
	{"VALTAN_TRASH", "trash", "STEP_05", 0u, u8"\ubc84\ub7ec\uc9c0 / Trash"},
	{"VALTAN_GHOST_DEATH_AUDITION", "finale", "STEP_01", 0u, u8"\uc0ac\ub9dd / Finale"},
}};

// Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanCinematicEffectSection에서 Key 값을 읽는다.
struct VALTAN_CINEMATIC_EFFECT_OCCURRENCE final
{
	string strTrackId;
	EFFECT_RESOURCE_KEY Key;
	uint32_t iStartMs = 0u, iDurationMs = 0u;
	bool bLoopEffectToDuration = false, bFitEffectToDuration = false;
};
// ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_SemanticValtanEffects에서 strDisplayName·strPatternId 값을 읽는다.
struct VALTAN_CINEMATIC_EFFECT_GROUP final
{
	string strPatternId, strInstanceId, strSequenceId, strDisplayName;
	string strSourceDisplayName;
	uint32_t iDurationMs = 0u;
	vector<VALTAN_CINEMATIC_EFFECT_OCCURRENCE> Effects;
};
// Load_ValtanCinematicEffectLibrary가 읽은 문서 경로와 시네마틱 이펙트 그룹 목록을 출력으로 전달한다.
struct VALTAN_CINEMATIC_EFFECT_LIBRARY final
{
	std::filesystem::path SourcePath;
	vector<VALTAN_CINEMATIC_EFFECT_GROUP> Groups;
};

// Read-only authoring projection. The Arena still consumes its published Map
// document. Parse/validation failure leaves the caller's previous library intact.
// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Refresh_ValtanCinematicEffectLibrary
bool Load_ValtanCinematicEffectLibrary(VALTAN_CINEMATIC_EFFECT_LIBRARY& output, string& status);
NS_END
