#include "PlayableCharacterPreviewContract.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"

#include "ActorCatalog.h"
#include "AnimationPreviewAssets.h"
#include "CharacterCatalog.h"
#include "CharacterSpec.h"

// 호출 위치 · CPlayableCharacterPreviewContract::Stage
// CharacterClass가 CHARACTER_CLASS_ID::LANCE_MASTER인 분기에서는 PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR를 반환한다. CHARACTER_CLASS_ID::WARLORD 분기의 결과는 PLAYER_STANCE_ID::WARLORD_NORMAL다.
static LostArk::Shared::PLAYER_STANCE_ID Resolve_FallbackStance(const CHARACTER_CLASS_ID CharacterClass)
{
	switch (CharacterClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
	case CHARACTER_CLASS_ID::WARLORD:
		return PLAYER_STANCE_ID::WARLORD_NORMAL;
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return PLAYER_STANCE_ID::GUARDIANKNIGHT_HUMAN;
	default:
		return PLAYER_STANCE_ID::NONE;
	}
}

// 호출 위치 · CPlayableCharacterPreviewContract::Stage
// 현재 플레이어 자세와 무기 표시 규칙을 적용했을 때 보이는 무기 부위 수를 센다.
static uint32_t Count_VisibleWeapons(const Client::CHARACTER_SPEC& Spec, const LostArk::Shared::PLAYER_STANCE_ID Stance)
{
	uint32_t Count = 0u;

	for (uint32_t Index = 0u; Index < Spec.iNumWeapons; ++Index)
	{
		const Client::WEAPON_PART_SPEC& Weapon = Spec.pWeapons[Index];

		if (PLAYER_STANCE_ID::NONE == Weapon.eRequiredStance || Weapon.eRequiredStance == Stance)
		{
			++Count;
		}
	}

	return Count;
}

// 호출 위치 · CPlayableCharacterPreviewContract::Stage
// Client::CCharacterCatalog::Find_Spec에 CharacterClass를 인자로 전달한다. Classes를 순회해 조건에 맞는 항목의 Spec를 반환한다. 찾지 못하면 nullptr다.
static const Client::CHARACTER_SPEC* Find_SpecByAssetName(const string_view AssetName)
{
	constexpr array<CHARACTER_CLASS_ID, 7> Classes = {
		CHARACTER_CLASS_ID::LANCE_MASTER,
		CHARACTER_CLASS_ID::GUNSLINGER,
		CHARACTER_CLASS_ID::SLAYER,
		CHARACTER_CLASS_ID::ARTIST,
		CHARACTER_CLASS_ID::DIMENSIONMASTER,
		CHARACTER_CLASS_ID::WARLORD,
		CHARACTER_CLASS_ID::GUARDIANKNIGHT};

	// 판단 1. Classes의 항목이 조건을 만족하면 Spec을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const CHARACTER_CLASS_ID CharacterClass : Classes)
	{
		const Client::CHARACTER_SPEC* Spec = Client::CCharacterCatalog::Find_Spec(CharacterClass);

		if (nullptr != Spec && nullptr != Spec->pAssetName && AssetName == Spec->pAssetName)
		{
			return Spec;
		}
	}

	return nullptr;
}

NS_BEGIN(Client)
// Asset.pAssetName가 유효해야 Stage의 결과를 돌려준다. 조건이 맞지 않으면 false를 반환한다.
bool_t CPlayableCharacterPreviewContract::Stage(
	const ANIMATION_PREVIEW_ASSET& Asset, PLAYABLE_CHARACTER_PREVIEW_COMPOSITION& OutComposition)
{
	if (nullptr == Asset.pAssetName)
	{
		return false;
	}

	const CHARACTER_SPEC* Spec = Find_SpecByAssetName(Asset.pAssetName);

	// 판단 1. Spec의 멤버 eCharacterClass에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == Spec)
	{
		return false;
	}

	const CHARACTER_ACTOR_ENTRY* Actor = CActorCatalog::Find_Character(Spec->eCharacterClass);

	if (nullptr == Actor)
	{
		return false;
	}

	return Stage(Asset, *Spec, *Actor, OutComposition);
}

// 미리보기 에셋이 플레이어 직업 본체이고 필요한 이름을 제공하는지 확인해 완성된 합성 설명만 출력한다.
bool_t CPlayableCharacterPreviewContract::Stage(
	const ANIMATION_PREVIEW_ASSET& Asset,
	const CHARACTER_SPEC& Spec,
	const CHARACTER_ACTOR_ENTRY& Actor,
	PLAYABLE_CHARACTER_PREVIEW_COMPOSITION& OutComposition)
{
	// 실패 조건 1. 실제 플레이 가능 직업의 몸체와 필요한 자원이 마련되어야 한다.
	// 실패 조건 2. 장비·무기 목록의 포인터까지 확인한 뒤 해당 모델의 미리보기 계약을 준비한다.
	if (!Asset.bPlayableClassBody || nullptr == Asset.pAssetName || nullptr == Asset.pModelAssetId ||
		nullptr == Asset.pPrototypeTag || nullptr == Spec.pAssetName || nullptr == Spec.pBodyModelTag ||
		nullptr == Spec.pShaderTag || nullptr == Spec.pWeaponShaderTag ||
		Spec.eCharacterClass != Actor.networkClassId || Asset.pAssetName != string_view(Spec.pAssetName) ||
		0 != wcscmp(Asset.pPrototypeTag, Spec.pBodyModelTag) || Actor.assetId != Asset.pAssetName ||
		Actor.bodyModel != Asset.pModelAssetId || Actor.runtimeStatus != "supported" ||
		Actor.equipmentModels.size() != Spec.iNumEquipment || Actor.weaponModels.size() != Spec.iNumWeapons ||
		0u == Spec.iNumWeapons || (0u != Spec.iNumEquipment && nullptr == Spec.pEquipment) || nullptr == Spec.pWeapons)
	{
		return false;
	}

	set<wstring_view> PartTags;

	for (uint32_t Index = 0u; Index < Spec.iNumEquipment; ++Index)
	{
		const EQUIPMENT_PART_SPEC& Part = Spec.pEquipment[Index];

		// 판단 1. PartTags의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (nullptr == Part.pPartTag || nullptr == Part.pModelTag ||
			!Is_ValidEquipmentPresentationPart(Part, Spec.eCharacterClass) || !PartTags.insert(Part.pPartTag).second)
		{
			return false;
		}
	}

	for (uint32_t Index = 0u; Index < Spec.iNumWeapons; ++Index)
	{
		const WEAPON_PART_SPEC& Part = Spec.pWeapons[Index];

		// 판단 2. Part.fSocketYawDegrees가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (nullptr == Part.pPartTag || nullptr == Part.pModelTag || nullptr == Part.pSocketBone ||
			'\0' == Part.pSocketBone[0] || !std::isfinite(Part.fSocketYawDegrees) ||
			!PartTags.insert(Part.pPartTag).second)
		{
			return false;
		}
	}

	PLAYABLE_CHARACTER_PREVIEW_COMPOSITION Staged;
	Staged.pSpec = &Spec;
	Staged.pActor = &Actor;
	Staged.eOwnerKind = PLAYABLE_PREVIEW_OWNER_KIND::CHARACTER;
	/* CCharacter::Ready_PartObjects supplies the body model as skeleton/palette
	   provider to every equipment part and as socket provider to every weapon. */
	Staged.iBodyPalettePartCount = Spec.iNumEquipment;
	Staged.iBodySocketPartCount = Spec.iNumWeapons;
	Staged.eFallbackStance = Resolve_FallbackStance(Spec.eCharacterClass);
	Staged.iFallbackVisibleWeaponPartCount = Count_VisibleWeapons(Spec, Staged.eFallbackStance);
	OutComposition = Staged;

	return true;
}
NS_END
