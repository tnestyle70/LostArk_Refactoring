// 설치 리소스와 카테고리 색인을 구성한다. 이 파일은 문서 편집기와 ImGui 창을 참조하지 않는다.
#include "KoukuCompositionResources.h"
#include "Client_StdDefines.h"
#include <cctype>

NS_BEGIN(Client)

static string Normalize_OwnerLabel(string_view value)
{
	string result;

	// 판단 1. 소유자 표시를 비교할 때 공백 차이는 무시한다. 화면에 공백을 넣었다는 이유로 같은 소유자를 다른 대상으로
	// 판정하지 않게 한다.
	for (unsigned char c : value)
	{
		if (!std::isspace(c))
		{
			result += static_cast<char>(std::tolower(c));
		}
	}

	return result;
}

// EffectOwner의 values에서 label, normalizedLabel를 함께 보관한다.
struct OWNER_TEXT final
{
	string_view label;
	string normalizedLabel, assetPrefix;
};

static auto Build_EffectOwners()
{
	array<OWNER_TEXT, EFFECT_TOOL_ALL_EFFECTS_OWNER_OPTIONS.size()> values;

	for (size_t i = 0u; i < values.size(); ++i)
	{
		const auto& option = EFFECT_TOOL_ALL_EFFECTS_OWNER_OPTIONS[i];
		values[i].label = option.strLabel;
		values[i].normalizedLabel = Normalize_OwnerLabel(option.strLabel);
		values[i].assetPrefix = option.eKind == EFFECT_TOOL_ALL_EFFECTS_OWNER_KIND::KOUKU_BOSS
									? "effect.kouku."
									: "effect." + values[i].normalizedLabel + ".";
	}

	return values;
}

// 두 목록의 값 타입은 다르지만 통합 목록에서는 동일한 자산 ID만 등록한다.
static void Add_EffectSource(
	const string& assetId,
	unordered_set<string>& v1Assets,
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE>& resources)
{
	if (!v1Assets.insert(assetId).second)
	{
		return;
	}

	KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE row;
	row.eKind = KOUKU_SAYDON_PRESENTATION_KIND::EFFECT;
	row.strResourceKind = "V1_EFFECT";
	row.strResourceId = "v1:" + assetId;
	row.strAssetId = assetId;
	row.strDisplayName = assetId;
	row.iDurationMs = 3000u;
	resources.push_back(std::move(row));
}

// 리소스 목록의 owner 필터가 사용한다. 저장된 분류 경로의 첫 항목을 우선하고, 없으면
// asset ID 접두사로 분류한다. 알 수 없는 항목은 Other이며 원본 분류 자료를 변경하지 않는다.
string KOUKU_COMPOSITION_RESOURCES::EffectOwner(const string_view asset, const vector<string>& path)
{
	static const auto owners = Build_EffectOwners();

	// 판단 1. path에 원소가 있어야 front()를 사용할 수 있으므로 빈 경우를 먼저 나눈다.
	if (!path.empty())
	{
		const auto category = Normalize_OwnerLabel(path.front());

		for (const auto& owner : owners)
		{
			if (owner.normalizedLabel == category)
			{
				return string(owner.label);
			}
		}
	}

	for (const auto& owner : owners)
	{
		if (asset.starts_with(owner.assetPrefix))
		{
			return string(owner.label);
		}
	}

	return "Other";
}

// Update_CompositionResources에서 모은 설치 목록을 두 문서가 공유한다.
// 메타데이터 읽기 실패 시 그 출처의 마지막 성공 결과를 사용한다.
void KOUKU_COMPOSITION_RESOURCES::Replace_Presentation(
	vector<KOUKU_SAYDON_COMPOSITION_PRESENTATION_RESOURCE> resources, string status, vector<string> profileIds)
{
	// 읽기 결과는 먼저 임시 vector로 받는다. 성공한 자료만 ID 기반 조회 map에 옮겨 실패한 쪽의 이전 메타데이터를 보존한다.
	vector<CEffectAuthoringResourceTree::RESOURCE> inventory, organization;
	string inventoryStatus, organizationStatus;

	if (CEffectAuthoringResourceTree::Read_V1Inventory(inventory, inventoryStatus))
	{
		EffectSourceInventory.clear();

		for (auto& row : inventory)
		{
			EffectSourceInventory.emplace(row.strAssetId, std::move(row));
		}
	}

	if (CEffectAuthoringResourceTree::Read_V1Organization(organization, organizationStatus))
	{
		EffectSourceOrganization.clear();

		for (auto& row : organization)
		{
			EffectSourceOrganization.emplace(row.strAssetId, std::move(row));
		}
	}

	EffectMetadataStatus = inventoryStatus;

	if (!organizationStatus.empty())
	{
		EffectMetadataStatus += (EffectMetadataStatus.empty() ? "" : "\n") + organizationStatus;
	}

	// 두 metadata 목록을 합칠 때 기존 V1 ID를 한 번만 색인한다. 중복의 첫 행은 유지한다.
	unordered_set<string> v1Assets;

	for (const auto& row : resources)
	{
		if (row.strResourceKind == "V1_EFFECT")
		{
			v1Assets.insert(row.strAssetId);
		}
	}

	for (const auto& [id, entry] : EffectSourceInventory)
	{
		Add_EffectSource(entry.strAssetId, v1Assets, resources);
	}

	for (const auto& [id, entry] : EffectSourceOrganization)
	{
		Add_EffectSource(entry.strAssetId, v1Assets, resources);
	}

	// 판단 1. 분류표의 별칭, 저장 목록의 이름 순으로 고른다.
	// 메타데이터가 없으면 일반 목록은 기존 표시명, 쿠크 트리는 자산 ID를 유지한다.
	vector<EFFECT_TOOL_KOUKU_EFFECT_VIEW> koukuViews;

	for (auto& row : resources)
	{
		if (row.strResourceKind != "V1_EFFECT")
		{
			continue;
		}

		const auto organized = EffectSourceOrganization.find(row.strAssetId);
		const auto saved = EffectSourceInventory.find(row.strAssetId);
		const string* displayName = nullptr;

		if (organized != EffectSourceOrganization.end() && !organized->second.strDisplayName.empty())
		{
			displayName = &organized->second.strDisplayName;
		}
		else if (saved != EffectSourceInventory.end() && !saved->second.strDisplayName.empty())
		{
			displayName = &saved->second.strDisplayName;
		}

		if (displayName)
		{
			row.strDisplayName = *displayName;
		}

		// 판단 1-1. 소유자 필터는 트리에만 적용한다. 다른 직업의 원본도 통합 목록에는 남아야 한다.
		const auto path =
			organized == EffectSourceOrganization.end() ? vector<string>{} : organized->second.CategoryPath;

		if (EffectOwner(row.strAssetId, path) == "KoukuSaydon")
		{
			const string& name = displayName ? *displayName : row.strAssetId;
			koukuViews.push_back(Describe_KoukuSavedEffect(row.strAssetId, name, path));
		}
	}

	// 판단 2. 목록 교체로 이전 인덱스가 무효가 된다. 같은 ID가 여러 번 들어오면 emplace로 첫 행을 유지한다.
	KoukuEffectTree = Build_KoukuSavedEffectTree(std::move(koukuViews));
	Presentation = std::move(resources);
	V1SourceIndices.clear();

	for (size_t i = 0u; i < Presentation.size(); ++i)
	{
		if (Presentation[i].strResourceKind == "V1_EFFECT")
		{
			V1SourceIndices.emplace(Presentation[i].strAssetId, i);
		}
	}

	RenderingProfileStatus = "Loaded " + std::to_string(profileIds.size()) + " admitted rendering profiles.";
	RenderingProfileIds = std::move(profileIds);
	PresentationStatus = std::move(status);
}

bool KOUKU_COMPOSITION_RESOURCES::Replace_Animations(
	vector<COMPOSITION_ANIMATION_RESOURCE> clips,
	string clipStatus,
	vector<COMPOSITION_ANIMATION_SEQUENCE_RESOURCE> sequences,
	string sequenceStatus,
	bool sequencesLoaded)
{
	const bool clipsReplaced = !clips.empty();

	// 판단 1. 클립 교체와 시퀀스 로드는 각자 성공 여부가 있다. 실제 교체·로드된 결과에만 후속 정리를 적용해 실패한
	// 입력이 기존 재생 목록을 덮지 않게 한다.
	if (clipsReplaced)
	{
		ModelClips = std::move(clips);
	}

	if (sequencesLoaded)
	{
		AnimationSequences = std::move(sequences);
	}

	ModelStatus = std::move(clipStatus);
	SequenceStatus = std::move(sequenceStatus);

	return clipsReplaced;
}

NS_END
