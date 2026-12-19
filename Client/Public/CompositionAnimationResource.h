#pragma once

#include "Client_StdDefines.h"

// 통합 리소스와 도구 사이에서 전달할 모델 애니메이션·시퀀스의 식별 정보와 시간 자료형을 정의한다.

// 대상 종류의 고정 개수와 순서를 보관한다.

// 길이의 ms 값을 uint32_t로 표현한다.

// asset ID와 표시 이름을 snapshot 값으로 소유한다.

// 존재 검사에서 호출자의 문자열을 복사하지 않고 읽는다. 호출 뒤 view를 저장하지 않는다.

// Sequence의 clip 개수와 순서는 저작 내용에 따라 달라진다.

// 원본 clip 이름으로 표시 이름을 찾는 조회 결과다. 재생 순서는 이 map의 순회 순서에 기대지 않는다.

NS_BEGIN(Client)

// 물리 clip의 식별에는 모델과 원본 패키지가 함께 필요하다.
// 서로 다른 골격에 같은 clip 이름이 있어도 선택 가능한 자원은 두 개로 유지한다.
// Animation_Tool_DocumentIo.cpp의 Read_CompositionAnimationResources에서 지역 선언에 쓰고, CompositionAnimationResource.h의 CompositionAnimationCategory에서 매개변수로 받는다.
struct COMPOSITION_ANIMATION_RESOURCE final
{
	// 대표 호출 위치 · SequencerPreviewRequests.cpp의 CDevTool_Manager::Update_SequencerPreviewRoute
	// strWorldObjectId가 비어 있지 않은 경우 그리고 strRuntimeClip가 비어 있는 경우 true를 반환한다.
	bool Is_WorldMotion() const
	{
		return !strWorldObjectId.empty() && strRuntimeClip.empty();
	}
	string strTargetAssetName;
	string strModelAssetId;
	string strSourceAssetId;
	string strProfileId;
	string strRuntimeClip;
	uint32_t iDurationMs = 0u;
	string strEndPolicy = "EXACT";
	// Sequence가 iDurationMs를 바꿔도 원본 tick과 tick/초를 남겨 재생 길이의 정밀도를 보존한다.
	// 저장 검증에 선택한 preview 모델의 현재 상태를 대신 사용하지 않는다.
	float fDurationTicks = 0.f;
	float fTicksPerSecond = 0.f;
	// 화면에 보이는 이름이다. 삽입할 clip의 식별은 원본 clip과 패키지 정보가 담당한다.
	string strDisplayName;
	// World 목록의 identity다. native clip과 물리/Transform Motion은 서로 다른 소비자가 처리한다.
	string strWorldObjectId, strWorldMotionId, strAnimationSetAssetId;
	vector<string> CategoryPath;
	float fModelPreScale = 0.01f;
};

// 한 Sequence의 clip을 순서대로 소유한다. vector는 순회·직렬화와 맞지만 삽입/교체 뒤 예전 원소 포인터를 보관하면 안 된다.
// AuthoringPreviewUpdate.cpp의 CDevTool_Manager::Update_CompositionResources에서 지역 선언에 쓰고, KoukuSaydonActionWorkbench_Animation.cpp의 CKoukuSaydonActionWorkbench::Queue_SequencePreview에서 매개변수로 받는다.
struct COMPOSITION_ANIMATION_SEQUENCE_RESOURCE final
{
	string strStableId;
	string strDisplayName;
	string strProfileId;
	string strTargetAssetName;
	vector<COMPOSITION_ANIMATION_RESOURCE> Clips;
};

// 고정 whitelist를 헤더에서 공유한다. inline은 여러 CPP의 동일 정의를 허용하며 함수의 강제 인라인화나 속도 보장이 아니다.
inline constexpr array<const char*, 28u> COMPOSITION_ANIMATION_TARGET_ASSET_NAMES = {
	"LanceMaster",
	"GunSlinger",
	"Slayer",
	"Artist",
	"DimensionMaster",
	"Warlord",
	"GuardianKnight",
	"Valtan",
	"Valtan_Ghost_MN_RPBF_02",
	"MN_RPCT_00",
	"MN_RPCT_03",
	"MN_RPCT_05",
	"MN_RPCT_06",
	"MN_RPCZ_00",
	"MN_RPCZ_00-1",
	"Monster_480001_MN_PADD_01",
	"Monster_480002_MN_SJFC_00_4",
	"Monster_480003_MN_0019_05",
	"Monster_480005_Lugaru_MN_RPRS_02",
	"Monster_Valtan_SJFC_Elite",
	"Monster_Kouku_CMDUP_02",
	"Monster_Kouku_REUP_04",
	"Monster_Kouku_RHKP_06",
	"Monster_Kouku_CMDGR_03",
	"Monster_Card_Heart",
	"Monster_Card_Diamond",
	"Monster_Card_Club",
	"Monster_Card_Spade"};

// 선택적인 원본 표시 이름만 조회한다. clip의 존재나 재생 가능 여부를 이 이름 목록으로 결정하지 않는다.
// 대표 호출 위치 · Animation_Tool_DocumentIo.cpp의 Read_CompositionAnimationResources (반환값을 displayNames에 저장)
unordered_map<string, string> Read_CompositionAnimationDisplayNames(const string& assetName);

// 설치 모델의 전체 clip과 저장 World Object Motion을 읽는다. 실패한 source는 이전 snapshot을 유지한다.
// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_TargetAsset
// resources의 값을 출력 참조 outResources로 옮긴다.
bool Read_CompositionAnimationResources(vector<COMPOSITION_ANIMATION_RESOURCE>& resources, string& status);

// 목록 UI가 사용할 category 경로를 값으로 반환한다. 몇 단계의 작은 경로이며 문서나 자원의 소유권은 변경하지 않는다.
// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Refresh_CompositionResourceInventory (assetName에 recovery.asset 전달)
inline vector<string> CompositionAnimationCategory(const string& assetName)
{
	for (size_t i = 0u; i < 7u; ++i)
	{
		if (assetName == COMPOSITION_ANIMATION_TARGET_ASSET_NAMES[i])
		{
			return {"Character", assetName == "GunSlinger" ? "Gunslinger" : assetName};
		}
	}

	if (assetName == "MN_RPCZ_00-1")
	{
		return {"Character Transform", "Mario / Clown"};
	}

	if (assetName == "Valtan")
	{
		return {"Boss", "Valtan"};
	}

	if (assetName == "Valtan_Ghost_MN_RPBF_02")
	{
		return {"Boss", "Ghost Valtan"};
	}
	// 판단 1. 실제 전투 보스와 원본 참고 몸체를 분리한다. 분류만 바꾸며 저장 모델·clip identity는 보존한다.
	if (assetName == "MN_RPCT_00")
	{
		return {"Other models", "Source Reference: Saydon (MN_RPCT_00)"};
	}

	if (assetName == "MN_RPCT_03")
	{
		return {"Other models", "Source Reference: Colorless Saydon (MN_RPCT_03)"};
	}

	if (assetName == "MN_RPCT_05")
	{
		return {"Boss", "Saydon (Server Boss, Gate 1, 3, Bingo, MN_RPCT_05)"};
	}

	if (assetName == "MN_RPCT_06")
	{
		return {"Boss", "Large Saydon (Server Boss, Gate 2, MN_RPCT_06)"};
	}

	if (assetName == "MN_RPCZ_00")
	{
		return {"Boss", "Kouku (Server Boss, Gate 1, 2, MN_RPCZ_00)"};
	}

	return {"Other models", assetName};
}

// 대표 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Render_WorldAnimationResources (resource에 row.animation 전달)
// resource.CategoryPath가 비어 있는 경우 CompositionAnimationCategory(resource.strTargetAssetName)를 반환한다. 그 밖에는 resource.CategoryPath를 반환한다.
inline vector<string> CompositionAnimationCategory(const COMPOSITION_ANIMATION_RESOURCE& resource)
{
	return resource.CategoryPath.empty() ? CompositionAnimationCategory(resource.strTargetAssetName)
										 : resource.CategoryPath;
}

// 공통 Composition Resources의 표시 경로다. Action Workbench가 Boss를 제외하는 원래 분류와
// 모델/profile/clip identity는 유지하고, 같은 native resource를 목록에 한 번만 배치한다.
// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Rebuild_CompositionResourceTrees (resource에 row.animation 전달)
inline vector<string> CompositionAnimationDisplayCategory(const COMPOSITION_ANIMATION_RESOURCE& resource)
{
	const auto category = CompositionAnimationCategory(resource);

	// 판단 1. category에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (category.empty() || category.front() != "Boss")
	{
		return category;
	}

	const auto& assetName = resource.strTargetAssetName;

	if (assetName == "Valtan" || assetName == "Valtan_Ghost_MN_RPBF_02")
	{
		return {"Valtan", assetName == "Valtan" ? "Valtan" : "Ghost Valtan"};
	}

	if (assetName == "MN_RPCZ_00")
	{
		// Reference가 여러 Action 이름을 한 clip에 합친 경우 큰 쿠크 이름이 하나라도 있으면
		// Large Kouku에만 둔다. 공유 idle도 중복 leaf 없이 동일한 모델과 원본 clip으로 재생한다.
		constexpr string_view largeKoukuPrefix = "\xEB\x8C\x80\xED\x98\x95 \xEC\xBF\xA0\xED\x81\xAC_";

		const auto offset = resource.strDisplayName.find(largeKoukuPrefix);

		const bool isLarge =
			offset != string::npos &&
			(offset == 0u || (offset >= 3u && resource.strDisplayName.compare(offset - 3u, 3u, " / ") == 0));

		return {isLarge ? "Large Kouku" : "Kouku", assetName};
	}
	if (assetName == "MN_RPCT_07")
	{
		return {"Kouku", assetName};
	}

	if (assetName == "MN_RPCT_00" || assetName == "MN_RPCT_03" || assetName == "MN_RPCT_05" ||
		assetName == "MN_RPCT_06")
	{
		return {"Saydon", category.back()};
	}

	return category;
}

// native 모델을 먼저 찾는 공통 목록 순서다.
// 호출 위치 · EffectAuthoringSequencer_Resources.cpp의 CEffectAuthoringSequencer::Rebuild_CompositionResourceTrees 내부 람다 (category에 left.strSegment 전달)
inline size_t CompositionAnimationDisplayCategoryOrder(const string_view category)
{
	// 판단 1. 알 수 없는 분류도 제거하지 않고 마지막에 남긴다.
	constexpr array<string_view, 8u> order =
		{"Kouku", "Large Kouku", "Saydon", "Valtan", "Character", "Character Transform", "Other models", "World"};

	for (size_t index = 0u; index < order.size(); ++index)
	{
		if (order[index] == category)
		{
			return index;
		}
	}

	return order.size();
}

// 28개 고정 항목을 선형 대조한다. 추가 hash 저장소가 없지만 조회량이 커져도 최적이라는 측정은 아니다.
// 대표 호출 위치 · CharacterPreviewPanel.cpp의 CCharacterPreviewPanel::Select_Asset (name에 asset.pAssetName 전달)
inline bool Is_CompositionAnimationTargetAsset(const string_view name)
{
	if (name.starts_with("WorldObject:"))
	{
		return true; // 실제 model은 preview panel이 저장 inventory로 검증한다.
	}

	// 판단 1. COMPOSITION_ANIMATION_TARGET_ASSET_NAMES의 항목이 조건을 만족하면 true를 반환한다. 끝까지 일치하지 않을 때의 결과는 false이다.
	for (const char* candidate : COMPOSITION_ANIMATION_TARGET_ASSET_NAMES)
	{
		if (name == candidate)
		{
			return true;
		}
	}

	return false;
}

NS_END
