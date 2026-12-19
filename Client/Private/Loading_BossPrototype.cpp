#include "Loading_BossPrototype.h"
#include "Loading_BossValtan.h"
#include "Loading_BossKoukuSaydon.h"
#include "ActorCatalog.h"

NS_BEGIN(Client)

// 발탄 client presentation 계약을 가진 정의만 허용해 기본/파생 tag를 구분한다.
// 대표 호출 위치 · CLoading_BossValtan::Get_BodyModelPrototypeTag
static wstring_t Valtan_ModelPrototypeTag(const wchar_t* baseTag, const string_view archetypeId)
{
	const BOSS_ACTOR_ENTRY* actor = CActorCatalog::Find_Boss(archetypeId);

	if (nullptr == actor || actor->clientPresentationId != "boss.valtan.client.v1")
	{
		return {};
	}

	if ("BOSS_VALTAN" == archetypeId)
	{
		return baseTag;
	}

	return wstring_t(baseTag) + L"_" + wstring_t(archetypeId.begin(), archetypeId.end());
}

// 호출 위치 · CLoading_BossValtan::Ensure_Prototypes
// 발탄 몸체 모델을 복제할 때 조회할 원형 태그를 반환한다.
wstring_t CLoading_BossValtan::Get_BodyModelPrototypeTag(const string_view archetypeId)
{
	return Valtan_ModelPrototypeTag(TEXT("Prototype_Component_Model_Valtan"), archetypeId);
}

// 호출 위치 · CLoading_BossValtan::Ensure_Prototypes
// 발탄 무기 모델을 복제할 때 조회할 원형 태그를 반환한다.
wstring_t CLoading_BossValtan::Get_WeaponModelPrototypeTag(const string_view archetypeId)
{
	return Valtan_ModelPrototypeTag(TEXT("Prototype_Component_Model_ValtanWeapon"), archetypeId);
}

// 호출 위치 · CLoading_BossKoukuSaydon::Get_ModelPrototypeTag
// ASCII 식별자의 바이트를 엔진의 wide 문자열 형식으로 옮긴다.
static wstring Widen_Ascii(const string_view value)
{
	wstring wide;
	wide.reserve(value.size());

	// 판단 1. wide에 넣을 값은 value의 각 항목에서 가져온다.
	for (const char c : value)
	{
		wide.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
	}

	return wide;
}

// 호출 위치 · CLoading_BossKoukuSaydon::Get_WeaponModelPrototypeTag
// 원형 ID에 맞는 몸체 모델의 엔진 프로토타입 태그를 조회한다.
wstring CLoading_BossKoukuSaydon::Get_ModelPrototypeTag(const string_view archetypeId)
{
	if (archetypeId == BossPrototype::KOUKU_ARCHETYPE)
	{
		return L"Prototype_Component_Model_KoukuSaydon_MN_RPCZ_00";
	}

	if (!Is_ArenaBossArchetype(archetypeId))
	{
		return {};
	}

	return L"Prototype_Component_Model_KoukuSaydon_" + Widen_Ascii(archetypeId);
}

// 호출 위치 · CLoading_BossKoukuSaydon::Ensure_Prototypes
// 부착 무기 모델을 복제할 때 사용할 프로토타입 태그를 조회한다.
wstring CLoading_BossKoukuSaydon::Get_WeaponModelPrototypeTag(const string_view archetypeId)
{
	const BOSS_ACTOR_ENTRY* actor = CActorCatalog::Find_Boss(archetypeId);

	if (nullptr == actor || actor->weaponModel.empty() || !Is_ArenaBossArchetype(archetypeId))
	{
		return {};
	}

	return Get_ModelPrototypeTag(archetypeId) + L"_Weapon";
}

// 세이튼의 두 몸체 모델(MN_RPCT_05·06)이 같은 본에 소품을 부착한다.
const char_t* CLoading_BossKoukuSaydon::Get_WeaponSocketBone()
{
	return "b_wp_1";
}

// 레벨 원형 등록과 서버 스폰이 같은 게임 오브젝트 태그를 사용한다.
const wchar_t* CLoading_BossKoukuSaydon::Get_GameObjectPrototypeTag()
{
	return L"Prototype_GameObject_KoukuSaydonPresentation";
}

NS_END
