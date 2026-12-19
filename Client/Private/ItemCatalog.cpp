#include "ItemCatalog.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"

static vector<Client::ITEM_DEFINITION> g_Items;
static vector<Client::SHOP_DEFINITION> g_Shops;
static vector<Client::CURRENCY_DEFINITION> g_Currencies;

// 호출 위치 · CItemCatalog::Load
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
static bool ReadDocument(const std::filesystem::path& relativePath, DATA_JSON_VALUE& output)
{
	const std::filesystem::path path = CProjectDataRoot::Resolve(relativePath);
	ifstream input(path, std::ios::binary);

	if (path.empty() || !input)
	{
		return false;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	string error;

	return CDataJson::Parse(text, output, error) && output.Is_Object();
}

// 대표 호출 위치 · Read_GroundPreview
// value가 유효한 경우 그리고 value->Get_Type() 값이 type와 같은 경우 value를 반환한다. 그 밖에는 nullptr를 반환한다.
static const DATA_JSON_VALUE* Required(const DATA_JSON_VALUE& object, const char* name, const DATA_JSON_TYPE type)
{
	const DATA_JSON_VALUE* value = object.Find(name);

	return nullptr != value && value->Get_Type() == type ? value : nullptr;
}

// 호출 위치 · Read_GroundPreview
// JSON 항목에서 숫자 값을 읽어 components[index]에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool Read_PreviewTint(const DATA_JSON_VALUE* value, float4_t& output)
{
	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value || !value->Is_Array() || value->Get_Array().size() != 4u)
	{
		return false;
	}

	float components[4]{};

	for (size_t index = 0u; index < 4u; ++index)
	{
		const auto& entry = value->Get_Array()[index];

		if (!entry.Is_Number() || !std::isfinite(entry.Get_Number()) || entry.Get_Number() < 0. ||
			entry.Get_Number() > 100. || (index == 3u && entry.Get_Number() > 1.))
		{
			return false;
		}

		components[index] = static_cast<float>(entry.Get_Number());
	}

	output = {components[0], components[1], components[2], components[3]};

	return true;
}

// 호출 위치 · CItemCatalog::Load
// 입력 JSON에서 "textureAssetId", "coverageChannel", "textureDiameterFraction" 등의 필드를 찾아 해당 값으로 저작 문서를 구성한다.
static bool Read_GroundPreview(const DATA_JSON_VALUE* value, Client::PLAYER_SKILL_TARGET_PREVIEW& output)
{
	// 판단 1. value의 멤버 Find에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!value || !value->Is_Object() || value->Get_Object().size() != 8u)
	{
		return false;
	}

	const auto* asset = Required(*value, "textureAssetId", DATA_JSON_TYPE::STRING);
	const auto* coverage = Required(*value, "coverageChannel", DATA_JSON_TYPE::STRING);
	const auto* diameterFraction = Required(*value, "textureDiameterFraction", DATA_JSON_TYPE::NUMBER);
	const auto* identity = Required(*value, "assetIdentityBasis", DATA_JSON_TYPE::STRING);
	const auto* usage = Required(*value, "usageBasis", DATA_JSON_TYPE::STRING);
	const auto* evidence = Required(*value, "sourceEvidence", DATA_JSON_TYPE::STRING);

	if (!asset || !coverage || !identity || !usage || !evidence || !diameterFraction ||
		!std::isfinite(diameterFraction->Get_Number()) || diameterFraction->Get_Number() <= 0. ||
		diameterFraction->Get_Number() > 1. || coverage->Get_String() != "R" ||
		identity->Get_String() != "SOURCE_VERIFIED" || usage->Get_String() != "PROJECT_COMPOSITION" ||
		evidence->Get_String().empty() || !Read_PreviewTint(value->Find("validTint"), output.vValidTint) ||
		!Read_PreviewTint(value->Find("invalidTint"), output.vInvalidTint))
	{
		return false;
	}

	const auto& path = asset->Get_String();

	if (path.rfind("Effect/", 0u) != 0u || path.size() > 260u || path.size() < 4u ||
		path.substr(path.size() - 4u) != ".dds" || path.find('\\') != string::npos || path.find(':') != string::npos)
	{
		return false;
	}

	for (const auto& component : std::filesystem::path(path))
	{
		if (component == ".." || component == ".")
		{
			return false;
		}
	}

	output.fDiameter = static_cast<float>(1. / diameterFraction->Get_Number());

	// 판단 2. output.fDiameter가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(output.fDiameter))
	{
		return false;
	}

	output.strAssetId = path;
	output.strAssetIdentityBasis = identity->Get_String();
	output.strUsageBasis = usage->Get_String();
	output.strSourceEvidence = evidence->Get_String();

	return true;
}

// 호출 위치 · CItemCatalog::Load
// document에서 "formatVersion" 필드를 찾아 해당 값으로 요청된 항목을 확인한다.
static bool HasFormatVersion(const DATA_JSON_VALUE& document, const double expected)
{
	const DATA_JSON_VALUE* version = document.Find("formatVersion");

	return nullptr != version && version->Get_Type() == DATA_JSON_TYPE::NUMBER && version->Get_Number() == expected;
}

NS_BEGIN(Client)
// 대표 호출 위치 · MainApp.cpp의 CMainApp::Ready_Catalogs
// root에서 "items" 필드를 배열로 요구한다. 같은 문서에 필요한 "itemId", "displayName", "maxStack"도 각 필드 형식에 맞춰 읽는다.
bool CItemCatalog::Load(string& outStatus)
{
	DATA_JSON_VALUE root;

	// 판단 1. HasFormatVersion도 root를 사용하므로 먼저 ReadDocument의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!ReadDocument(L"Items/ItemCatalog.json", root))
	{
		outStatus = "Missing item catalog document";
		return false;
	}

	if (!HasFormatVersion(root, 2.0))
	{
		outStatus = "Item catalog document is not formatVersion 2";
		return false;
	}

	const DATA_JSON_VALUE* items = Required(root, "items", DATA_JSON_TYPE::ARRAY);

	// 판단 2. items의 멤버 Get_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == items)
	{
		outStatus = "ItemCatalog.json has no items array";
		return false;
	}

	/* Staged into a local first: a document that fails halfway must leave the
	catalog on its previous contents rather than half of the new ones. */
	vector<ITEM_DEFINITION> staged;

	// 판단 3. items->Get_Array()에서 id에 대응하는 항목을 찾기 위해 value를 하나씩 대조한다.
	for (const DATA_JSON_VALUE& value : items->Get_Array())
	{
		const DATA_JSON_VALUE* id = Required(value, "itemId", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* name = Required(value, "displayName", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* maxStack = Required(value, "maxStack", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* iconPath = Required(value, "iconPath", DATA_JSON_TYPE::STRING);
		const DATA_JSON_VALUE* healPercent = Required(value, "healPercent", DATA_JSON_TYPE::NUMBER);
		const DATA_JSON_VALUE* category = Required(value, "category", DATA_JSON_TYPE::STRING);

		// 판단 3-1. id의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (nullptr == id || id->Get_String().empty() || nullptr == name || name->Get_String().empty() ||
			nullptr == maxStack || maxStack->Get_Number() < 1.0 || nullptr == iconPath || nullptr == healPercent ||
			healPercent->Get_Number() < 0.0 || healPercent->Get_Number() > 100.0 || nullptr == category ||
			(category->Get_String() != "combat" && category->Get_String() != "use"))
		{
			outStatus = "ItemCatalog.json has an invalid item";
			return false;
		}

		ITEM_DEFINITION definition{};
		definition.strItemId = id->Get_String();
		definition.strDisplayName = name->Get_String();
		definition.iMaxStack = static_cast<uint32_t>(maxStack->Get_Number());
		definition.strIconPath = iconPath->Get_String();
		definition.iHealPercent = static_cast<uint32_t>(healPercent->Get_Number());

		if (const auto* battle = value.Find("battleUse"))
		{
			const auto* range = Required(*battle, "rangeCm", DATA_JSON_TYPE::NUMBER);

			if (!range || !std::isfinite(range->Get_Number()) || range->Get_Number() < 0. ||
				range->Get_Number() > 5000.)
			{
				outStatus = "ItemCatalog.json has an invalid battle target range";
				return false;
			}

			const auto* skillId = Required(*battle, "skillId", DATA_JSON_TYPE::NUMBER);
			const auto* cooldownMs = Required(*battle, "cooldownMs", DATA_JSON_TYPE::NUMBER);
			const auto IsUnsignedInteger = [](const DATA_JSON_VALUE* number)
			{
				return number && std::isfinite(number->Get_Number()) && number->Get_Number() >= 0. &&
					   number->Get_Number() <= (numeric_limits<uint32_t>::max)() &&
					   std::floor(number->Get_Number()) == number->Get_Number();
			};

			if (!IsUnsignedInteger(skillId) || skillId->Get_Number() == 0. || !IsUnsignedInteger(cooldownMs))
			{
				outStatus = "ItemCatalog.json has an invalid battle cooldown";
				return false;
			}

			definition.fTargetRangeM = static_cast<float>(range->Get_Number() * .01);
			definition.iBattleSkillId = static_cast<uint32_t>(skillId->Get_Number());
			definition.iCooldownMs = static_cast<uint32_t>(cooldownMs->Get_Number());

			const auto* kind = Required(*battle, "kind", DATA_JSON_TYPE::STRING);

			// 판단 3-2. kind의 멤버 Get_String에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
			if (!kind)
			{
				outStatus = "ItemCatalog.json has an invalid battle kind";
				return false;
			}

			definition.isGroundTargeted = kind->Get_String() == "DESTRUCTION" || kind->Get_String() == "WHIRLWIND";

			if (definition.isGroundTargeted)
			{
				const auto* radius = Required(*battle, "radiusCm", DATA_JSON_TYPE::NUMBER);
				const auto* preview = Required(value, "groundTargetPreview", DATA_JSON_TYPE::OBJECT);

				if (!radius || !std::isfinite(radius->Get_Number()) || radius->Get_Number() <= 0. ||
					radius->Get_Number() > 5000. || definition.fTargetRangeM <= 0.f || !preview ||
					preview->Get_Object().size() != 2u ||
					!Read_GroundPreview(preview->Find("rangePreview"), definition.RangePreview) ||
					!Read_GroundPreview(preview->Find("targetPreview"), definition.TargetPreview))
				{
					outStatus = "ItemCatalog.json has an invalid ground target preview";
					return false;
				}

				definition.RangePreview.fDiameter *= 2.f * definition.fTargetRangeM;
				definition.TargetPreview.fDiameter *= static_cast<float>(radius->Get_Number() * .02);

				// 판단 3-3. definition.RangePreview.fDiameter가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
				if (!std::isfinite(definition.RangePreview.fDiameter) ||
					!std::isfinite(definition.TargetPreview.fDiameter))
				{
					outStatus = "ItemCatalog.json has an invalid ground preview extent";
					return false;
				}
			}
		}

		if (value.Find("groundTargetPreview") && !definition.isGroundTargeted)
		{
			outStatus = "ItemCatalog.json assigns a ground preview to a non-thrown item";
			return false;
		}

		definition.strCategory = category->Get_String();

		const auto ReadOptionalText = [&value](const char* pKey, string& outText)
		{
			const DATA_JSON_VALUE* pText = value.Find(pKey);

			if (nullptr != pText && pText->Get_Type() == DATA_JSON_TYPE::STRING)
			{
				outText = pText->Get_String();
			}
		};

		ReadOptionalText("equipSlot", definition.strEquipSlot);
		ReadOptionalText("characterClass", definition.strCharacterClass);
		ReadOptionalText("grade", definition.strGrade);
		ReadOptionalText("visualSetId", definition.strVisualSetId);

		if (const DATA_JSON_VALUE* pVariants = value.Find("classVariants");
			nullptr != pVariants && pVariants->Get_Type() == DATA_JSON_TYPE::OBJECT)
		{
			for (const auto& [strClass, variant] : pVariants->Get_Object())
			{
				if (variant.Get_Type() != DATA_JSON_TYPE::STRING || variant.Get_String().empty())
				{
					outStatus = "ItemCatalog.json has an invalid classVariants entry";
					return false;
				}

				definition.ClassVariants[strClass] = variant.Get_String();
			}
		}

		for (const ITEM_DEFINITION& existing : staged)
		{
			if (existing.strItemId == definition.strItemId)
			{
				outStatus = "ItemCatalog.json repeats an item id";
				return false;
			}
		}

		staged.push_back(std::move(definition));
	}

	/* Optional currencies and shops. Same all-or-nothing rule as the items: a bad entry keeps
	every list on its previous contents. */
	vector<CURRENCY_DEFINITION> stagedCurrencies;

	if (const DATA_JSON_VALUE* currencies = root.Find("currencies"))
	{
		if (currencies->Get_Type() != DATA_JSON_TYPE::ARRAY)
		{
			outStatus = "ItemCatalog.json currencies is not an array";
			return false;
		}

		// 판단 4. stagedCurrencies에 넣을 값은 currencies->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& value : currencies->Get_Array())
		{
			const DATA_JSON_VALUE* currencyId = Required(value, "currencyId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* name = Required(value, "displayName", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* iconPath = Required(value, "iconPath", DATA_JSON_TYPE::STRING);

			// 판단 4-1. currencyId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == currencyId || nullptr == name || nullptr == iconPath)
			{
				outStatus = "ItemCatalog.json has an invalid currency";
				return false;
			}

			stagedCurrencies.push_back({currencyId->Get_String(), name->Get_String(), iconPath->Get_String()});
		}
	}

	vector<SHOP_DEFINITION> stagedShops;

	if (const DATA_JSON_VALUE* shops = root.Find("shops"))
	{
		if (shops->Get_Type() != DATA_JSON_TYPE::ARRAY)
		{
			outStatus = "ItemCatalog.json shops is not an array";
			return false;
		}

		for (const DATA_JSON_VALUE& value : shops->Get_Array())
		{
			const DATA_JSON_VALUE* shopId = Required(value, "shopId", DATA_JSON_TYPE::STRING);
			const DATA_JSON_VALUE* npcIds = Required(value, "npcPlacementIds", DATA_JSON_TYPE::ARRAY);
			const DATA_JSON_VALUE* stock = Required(value, "items", DATA_JSON_TYPE::ARRAY);

			// 판단 5. shopId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (nullptr == shopId || nullptr == npcIds || nullptr == stock)
			{
				outStatus = "ItemCatalog.json has an invalid shop";
				return false;
			}

			SHOP_DEFINITION shop{};
			shop.strShopId = shopId->Get_String();

			for (const DATA_JSON_VALUE& npcId : npcIds->Get_Array())
			{
				if (npcId.Get_Type() != DATA_JSON_TYPE::STRING)
				{
					outStatus = "ItemCatalog.json has an invalid shop NPC";
					return false;
				}

				shop.NpcPlacementIds.push_back(npcId.Get_String());
			}

			for (const DATA_JSON_VALUE& line : stock->Get_Array())
			{
				const DATA_JSON_VALUE* itemId = Required(line, "itemId", DATA_JSON_TYPE::STRING);
				const DATA_JSON_VALUE* currency = Required(line, "currencyId", DATA_JSON_TYPE::STRING);
				const DATA_JSON_VALUE* price = Required(line, "price", DATA_JSON_TYPE::NUMBER);

				if (nullptr == itemId || nullptr == currency || nullptr == price || price->Get_Number() < 1.0)
				{
					outStatus = "ItemCatalog.json has an invalid shop item";
					return false;
				}

				shop.Items.push_back(
					{itemId->Get_String(), currency->Get_String(), static_cast<uint32_t>(price->Get_Number())});
			}

			stagedShops.push_back(std::move(shop));
		}
	}

	g_Items = std::move(staged);
	g_Currencies = std::move(stagedCurrencies);
	g_Shops = std::move(stagedShops);
	outStatus = "Loaded " + std::to_string(g_Items.size()) + " items";

	return true;
}

// 대표 호출 위치 · ShopWindowView.cpp의 CShopWindowView::Open
// g_Shops를 순회해 조건에 맞는 항목의 &shop를 반환한다. 찾지 못하면 nullptr다.
const Client::SHOP_DEFINITION* CItemCatalog::Find_ShopByNpc(const string& npcPlacementId)
{
	// 판단 1. g_Shops의 항목이 조건을 만족하면 &shop을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const SHOP_DEFINITION& shop : g_Shops)
	{
		// 판단 1-1. shop.NpcPlacementIds의 항목이 조건을 만족하면 &shop을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
		for (const string& npcId : shop.NpcPlacementIds)
		{
			if (npcId == npcPlacementId)
			{
				return &shop;
			}
		}
	}

	return nullptr;
}

// 아이템 카탈로그가 보유한 상점 정의 목록을 조회한다.
const vector<SHOP_DEFINITION>& CItemCatalog::Get_Shops()
{
	return g_Shops;
}

// currencyId가 일치하는 화폐 정의의 주소를 반환한다. 카탈로그에 없는 화폐는 nullptr다.
const Client::CURRENCY_DEFINITION* CItemCatalog::Find_Currency(const string& currencyId)
{
	// 판단 1. g_Currencies의 항목이 조건을 만족하면 &currency을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const CURRENCY_DEFINITION& currency : g_Currencies)
	{
		if (currency.strCurrencyId == currencyId)
		{
			return &currency;
		}
	}

	return nullptr;
}

// 호출 위치 · CAvatarBookWindowView::Rebuild_Entries(AvatarBookWindowView.cpp)
// g_Items에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
const vector<ITEM_DEFINITION>& CItemCatalog::Get_Items()
{
	return g_Items;
}

// 대표 호출 위치 · ShopWindowView.cpp의 Owns_ShopItem
// g_Items를 순회해 조건에 맞는 항목의 &definition를 반환한다. 찾지 못하면 nullptr다.
const Client::ITEM_DEFINITION* CItemCatalog::Find_ById(const string& itemId)
{
	// 판단 1. g_Items의 항목이 조건을 만족하면 &definition을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const ITEM_DEFINITION& definition : g_Items)
	{
		if (definition.strItemId == itemId)
		{
			return &definition;
		}
	}

	return nullptr;
}
NS_END
