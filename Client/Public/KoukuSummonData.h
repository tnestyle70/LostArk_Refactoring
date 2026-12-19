#pragma once

#include "Client_StdDefines.h"

// 재사용 소환 정책 및 패턴에서 선택한 spawn 배치를 담는다.
#include "Engine_Typedef.h"

NS_BEGIN(Client)

// 재사용할 소환 정책이다. 실제 생성 시각과 수명은 각 occurrence가 소유한다.
// KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Create_Summon에서 지역 선언에 쓰고, CKoukuSaydonActionWorkbench::Render_SummonPolicy에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION final
{
	// KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION의 strSummonId·strDisplayName 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION&) const = default;
	string strSummonId;
	string strDisplayName;
	string strSummonKind;
	// REAL_GAZE_CLONES는 원본 Logic 설정을 공유하고 occurrence가 생성 시각과 수명을 소유한다.
	string strSourceLogicId;
	Engine::bool_t bRandomRealSlot = false;
	vector<string> DirectionPatternIds;
	string strCloneEndStageId;
	string strRealPatternId;
};

// 해석을 끝낸 읽기 전용 실행 구간이다. 숨겨진 Logic 정의로 저작 문서에 저장하지 않는다.
// KoukuSaydonActionWorkbench_Timeline.cpp의 CKoukuSaydonActionWorkbench::Render_Timeline에서 참조하는 자료형이다.
struct KOUKU_SAYDON_COMPOSITION_CROSS_DIRECTION_WINDOW final
{
	string strOccurrenceId;
	uint32_t iStartMs = 0u;
	uint32_t iDurationMs = 0u;
	vector<string> DirectionPatternIds;
	string strCloneEndStageId;
	string strRealPatternId;
};

// KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Render_SummonSpawnRows에서 지역 선언에 쓰는 형식이다.
struct KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN final
{
	// KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN의 strSpawnId·strPatternId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN&) const = default;
	string strSpawnId;
	string strPatternId;
	// BOSS는 소유자 기준 오프셋과 회전, MAP은 절대 월드 위치와 회전이다.
	string strAnchorKind = "BOSS";
	array<double, 3u> PositionOffset{};
	double fYawOffsetDegrees = 0.0;
};

// 소환 배치 하나다. iStartMs는 패턴 시작 기준 생성 시각이고 iDurationMs는 생성 이후 수명이다.
// KoukuSaydonActionWorkbench_Summon.cpp의 CKoukuSaydonActionWorkbench::Append_SummonBox에서 지역 선언에 쓰고, KoukuSaydonPresentationPlayer.cpp의 CKoukuSaydonPresentationPlayer::Preview_SummonPlacement에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE final
{
	// KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE의 strOccurrenceId·strSummonId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_SUMMON_OCCURRENCE&) const = default;
	string strOccurrenceId;
	string strSummonId;
	uint32_t iStartMs = 0u;
	uint32_t iDurationMs = 0u;
	// 비어 있으면 이름만 지정했던 기존 Summon 동작을 유지한다.
	vector<KOUKU_SAYDON_COMPOSITION_SUMMON_PATTERN_SPAWN> PatternSpawns;
};
NS_END
