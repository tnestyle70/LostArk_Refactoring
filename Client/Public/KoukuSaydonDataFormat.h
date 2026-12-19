#pragma once

#include "Client_StdDefines.h"

// 폴더·번들·Flow와 문서 전체의 카탈로그, ordinal 및 편집 배열을 소유한다.
#include "KoukuPatternData.h"
#include "KoukuBundleData.h"

NS_BEGIN(Client)

// 모든 플레이어에 적용할 광기 최댓값과 광대 유지 시간이다. projector가 실행 제품 데이터에 복사한다.
struct KOUKU_SAYDON_COMPOSITION_MADNESS_POLICY final
{
	// KOUKU_SAYDON_COMPOSITION_MADNESS_POLICY의 iMaximum·iClownHoldMs 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_MADNESS_POLICY&) const = default;
	uint32_t iMaximum = 100u;
	uint32_t iClownHoldMs = 15000u;
};

// 관문 안의 편집 폴더다. 목록 정리와 선택적인 실행 타임라인 참조를 보관한다.
// KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Create_Hierarchy에서 지역 선언에 쓰고, KoukuSaydonCompositionDocument.cpp의 KoukuCompositionValidation::Validate_Folder에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_FOLDER final
{
	// KOUKU_SAYDON_COMPOSITION_FOLDER의 strFolderId·strGateId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_FOLDER&) const = default;
	string strFolderId;
	string strGateId;
	string strDisplayName;
	// 선택적인 실행 타임라인이다. 같은 폴더 안에 있는 일반 패턴 ID를 참조한다.
	string strTimelinePatternId;
	string strLoadError;
	string strPreservedJson;
};

// 관문 재생 순서의 한 항목이다. 종류와 대상 ID, 실행 뒤 대기 시간 ms를 저장한다.
// KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Render_BingoParentTimeline에서 지역 선언에 쓰는 형식이다.
struct KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY final
{
	// KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY의 strEntryId·strKind 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY&) const = default;
	string strEntryId;
	string strKind;
	string strTargetId;
	uint32_t iWaitAfterMs = 0u;
};

// 시작과 끝 entry ID로 반복 구간을 지정한다. 선택적인 체력줄 조건과 전환 경계를 함께 저장한다.
// KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Render_PatternFlowEditor에서 지역 선언에 쓰는 형식이다.
struct KOUKU_SAYDON_COMPOSITION_FLOW_GROUP final
{
	// KOUKU_SAYDON_COMPOSITION_FLOW_GROUP의 strGroupId·RepeatUntilHealthBars 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_FLOW_GROUP&) const = default;
	string strGroupId, strDisplayName, strStartEntryId, strEndEntryId;
	optional<uint32_t> RepeatUntilHealthBars;
	bool bTransitionAtGroupEnd = false;
};

// 관문별 패턴과 번들의 실행 순서 및 반복 구간을 소유한다. 대상 정의는 문서 안의 ID로 연결한다.
// KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Play_PatternFlow에서 지역 선언에 쓰고, CKoukuSaydonBossTool::Read_BattleSections에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW final
{
	// KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW의 strFlowId·strGateId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW&) const = default;
	string strFlowId;
	string strGateId;
	string strDisplayName;
	string strLoopStartEntryId;
	string strBingoSpecialPatternId;
	// 흐름 실행은 현재 항목 인덱스에서 다음 항목으로 전진한다. 편집자가 지정한 재생 순서와 각 항목의 대기 시간을 함께
	// 보관한다.
	vector<KOUKU_SAYDON_COMPOSITION_FLOW_ENTRY> Entries;
	vector<KOUKU_SAYDON_COMPOSITION_FLOW_GROUP> EntryGroups;
	// 연출 문서의 stable ID다. 구버전 Flow의 빈 참조는 게시기가 이전 관문 연결로 해석한다.
	string strIntroSequenceId;
	string strClearSequenceId;
};

// 쿠크 패턴과 같은 형식을 쓰는 독립 Sequence의 저작 원본이다. 편집기가 이 문서를 소유하고
// 선택한 패턴·Stage의 배치를 공통 시간축으로 펼친다. Movie는 자기 Intro·Loop 문서를 읽는다.
struct KOUKU_SAYDON_COMPOSITION_DOCUMENT final
{
	// KOUKU_SAYDON_COMPOSITION_DOCUMENT의 iFormatVersion·iRevision 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_DOCUMENT&) const = default;
	// reader가 확인할 스키마 버전과 게시 시 원본을 식별할 리비전이다.
	uint32_t iFormatVersion = 3u;
	uint32_t iRevision = 1u;
	// 보스 정의와 전장 배치를 참조하는 저장 ID다. 생성한 런타임 객체의 주소는 저장하지 않는다.
	string strCompositionId;
	string strEncounterId;
	string strBossArchetypeId;
	string strBossPlacementId;
	string strAreaId;
	// 게시 계약의 초당 30틱. 번들 미리보기도 배치 오프셋(ms)을 같은 틱 경계로 올림한다.
	uint32_t iFixedTickHz = 30u;
	// 다음 새 ID에 붙일 일련번호다. 항목을 삭제해도 다음 생성이 기존 ID를 재사용하지 않는다.
	uint32_t iNextPatternOrdinal = 1u;
	uint32_t iNextFolderOrdinal = 1u;
	uint32_t iNextBundleOrdinal = 1u;
	uint32_t iNextLogicOrdinal = 1u;
	uint32_t iNextSummonOrdinal = 1u;
	uint32_t iNextWorldOrdinal = 1u;
	uint32_t iNextSceneProfileOrdinal = 1u;
	uint32_t iNextPresentationResourceOrdinal = 1u;
	// 게시기가 읽는 쿠크 전투 규칙이다. 플레이어 광기 최댓값과 광대 변신 유지 시간(ms)을 저장한다.
	KOUKU_SAYDON_COMPOSITION_MADNESS_POLICY MadnessPolicy;
	// Rebuild_PlayAllPatternIds가 오류 없는 PRODUCT 패턴만 문서 순서대로 모아 Play All에 넘긴다.
	vector<string> PlayAllPatternIds;
	// 앞의 다섯 목록은 여러 패턴에서 참조할 정의다. Stage 안의 배치는 정의 ID와 재생 시각을 보관한다.
	vector<KOUKU_SAYDON_COMPOSITION_LOGIC_DEFINITION> Logics;
	vector<KOUKU_SAYDON_COMPOSITION_SUMMON_DEFINITION> Summons;
	vector<KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION> Worlds;
	vector<KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION> SceneProfiles;
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE> PresentationResources;
	// 패턴은 실제 Stage·배치를, 폴더는 편집 목록을, 번들은 패턴 배치와 시작 오프셋을 소유한다.
	vector<KOUKU_SAYDON_COMPOSITION_PATTERN> Patterns;
	vector<KOUKU_SAYDON_COMPOSITION_FOLDER> Folders;
	vector<KOUKU_SAYDON_COMPOSITION_BUNDLE> Bundles;
	// 관문별 재생 순서는 이미 저장된 패턴과 번들의 ID를 참조한다.
	vector<KOUKU_SAYDON_COMPOSITION_PATTERN_FLOW> PatternFlows;
};
NS_END
