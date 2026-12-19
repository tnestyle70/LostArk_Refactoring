#pragma once

#include "Client_StdDefines.h"

// 쿠크 패턴과 독립 연출의 Composition 문서에서 함께 사용하는 번들 값이다. 각 멤버는 기존 패턴과 시간 오프셋을 참조한다.
#include "KoukuWorldData.h"
#include "KoukuPresentationData.h"

NS_BEGIN(Client)

// 번들에 포함한 패턴과 시작 오프셋 ms를 연결한다. 같은 패턴의 여러 배치는 member ID로 구분한다.
struct KOUKU_SAYDON_COMPOSITION_BUNDLE_MEMBER final
{
	// KOUKU_SAYDON_COMPOSITION_BUNDLE_MEMBER의 strMemberId·strPatternId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_BUNDLE_MEMBER&) const = default;
	string strMemberId;
	string strPatternId;
	uint32_t iStartOffsetMs = 0u;
};

// 여러 패턴 배치를 묶고 번들 자체의 장면 프로필과 표현 배치를 보관한다.
// 오류 행의 원본 JSON도 보존하여 다른 정상 행의 편집과 저장을 계속할 수 있게 한다.
// KoukuSaydonActionWorkbench_Patterns.cpp의 CKoukuSaydonActionWorkbench::Create_Hierarchy에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Helpers.cpp의 KoukuWorkbenchDetail::Bundle_DurationMs에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_BUNDLE final
{
	// KOUKU_SAYDON_COMPOSITION_BUNDLE의 strBundleId·strGateId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_BUNDLE&) const = default;
	string strBundleId;
	string strGateId;
	string strFolderId;
	string strDisplayName;
	string strAuthoringStatus = "DRAFT";
	uint32_t iNextMemberOrdinal = 1u;
	uint32_t iNextSceneProfileOccurrenceOrdinal = 1u;
	uint32_t iNextPresentationOccurrenceOrdinal = 1u;
	vector<KOUKU_SAYDON_COMPOSITION_BUNDLE_MEMBER> Members;
	vector<KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE> SceneProfileOccurrences;
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_OCCURRENCE> PresentationOccurrences;
	string strLoadError;
	string strPreservedJson;
};
NS_END
