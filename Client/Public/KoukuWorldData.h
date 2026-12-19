#pragma once

#include "Client_StdDefines.h"

// 월드 리소스와 그 배치, 렌더링 프로필 리소스와 배치를 담는다.
#include "Engine_Typedef.h"

NS_BEGIN(Client)

// Area에서 저작한 월드 시퀀스 인스턴스를 참조한다. 배치는 패턴 시계와 자신의 재생 속도로 이를 실행한다.
// KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Create_World에서 지역 선언에 쓰고, KoukuWorkbenchWorldScene::Append_WorldCompanionEffect에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION final
{
	// KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION의 strWorldId·strDisplayName 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_WORLD_DEFINITION&) const = default;
	string strWorldId;
	string strDisplayName;
	string strSequenceInstanceId;
	// 선택적인 부모 Object다. sequenceInstanceId는 배치를 추가할 때 선택한 초기 상태를 지정한다.
	string strObjectResourceId;
	array<double, 3u> PositionOffset{};
	string strAnchorKind = "NONE";
	array<double, 3u> AnchorPosition{};
	string strCompanionEffectResourceId;
};

// 복제한 Object occurrence의 절대 월드 배치다. 저장된 motion 자체의 좌표는 계속 로컬 기준이다.
// WorldObjectTool.cpp의 CWorldObjectTool::Save_Source에서 지역 선언에 쓰고, ActionWorkbenchSessions.cpp의 CActionWorkbenchSessions::Resolve_ForwardPlacement에서 매개변수로 받는다.
struct KOUKU_SAYDON_WORLD_PLACEMENT final
{
	// KOUKU_SAYDON_WORLD_PLACEMENT의 Position·RotationDegrees 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_WORLD_PLACEMENT&) const = default;
	array<double, 3u> Position{};
	array<double, 3u> RotationDegrees{};
	array<double, 3u> Scale{1.0, 1.0, 1.0};
};

// World 정의를 타임라인에 배치한다. 생성 시점, 수명, 재생 속도와 선택적인 월드 배치 변환을 소유한다.
// KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Append_WorldBox에서 지역 선언에 쓰고, KoukuSaydonPresentationPlayer_Sampling.cpp의 KoukuPresentation::WorldPlacementFromOccurrence에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE final
{
	// KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE의 strOccurrenceId·strWorldId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_WORLD_OCCURRENCE&) const = default;
	string strOccurrenceId;
	string strWorldId;
	uint32_t iStartMs = 0u;
	uint32_t iDurationMs = 0u;
	Engine::f32_t fPlaybackSpeed = 1.f;

	optional<KOUKU_SAYDON_WORLD_PLACEMENT> Placement;
};

// 렌더링 프로필 참조를 재사용한다. 각 배치가 패턴 시계에서 적용 구간과 블렌드 시간을 정한다.
// KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Create_SceneProfile에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Helpers.cpp의 KoukuWorkbenchDetail::Find_SceneProfile에서 매개변수로 받는다.
struct KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION final
{
	// KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION의 strSceneProfileId·strDisplayName 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_DEFINITION&) const = default;
	string strSceneProfileId;
	string strDisplayName;
	string strRenderingProfileId;
};

// 공유 렌더링 프로필을 적용할 시간 구간이다. 적용 길이와 블렌드 길이는 ms이며 원본 프로필 값은 이 구조에 복제하지 않는다.
// KoukuSaydonActionWorkbench_WorldScene.cpp의 CKoukuSaydonActionWorkbench::Append_SceneProfileBox에서 지역 선언에 쓰는 형식이다.
struct KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE final
{
	// KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE의 strOccurrenceId·strSceneProfileId 등 멤버를 선언 순서대로 비교한다. 두 값의 모든 멤버가 같아야 true다.
	bool operator==(const KOUKU_SAYDON_COMPOSITION_SCENE_PROFILE_OCCURRENCE&) const = default;
	string strOccurrenceId;
	string strSceneProfileId;
	uint32_t iStartMs = 0u;
	uint32_t iDurationMs = 0u;
	uint32_t iBlendMs = 0u;
};
NS_END
