#pragma once

#include "Client_StdDefines.h"
#include "PlayerSkillCatalog.h"

NS_BEGIN(Client)

// DeveloperHubPanel.cpp의 CDevTool_Manager::Render_DeveloperTools에서 itemId 값을 읽는다.
struct BATTLE_ITEM_EFFECT_BINDING
{
	const char* itemId;
	const char* effectAssetId;
};
inline constexpr array<BATTLE_ITEM_EFFECT_BINDING, 4u> BATTLE_ITEM_EFFECTS = {
	{{"BATTLE_DESTRUCTION_BOMB", "effect.world.item.destruction_bomb"},
	 {"BATTLE_WHIRLWIND_GRENADE", "effect.world.item.whirlwind_grenade"},
	 {"BATTLE_HOLY_CHARM", "effect.world.item.holy_charm"},
	 {"BATTLE_TIME_STOP_POTION", "effect.world.item.time_stop"}}};
/* Read-only item presentation from Data/Items/ItemCatalog.json. Inventory and
	quick slots use these names/icons; Server bootstrap remains use authority. */
// ItemUpgradeWindow.cpp의 BuildItemUpgradeSlots에서 strIconPath·strItemId 값을 읽는다.
struct ITEM_DEFINITION
{
	string strItemId;
	string strDisplayName;
	uint32_t iMaxStack = 0;
	// Resources-relative path, or empty for an item with no icon art yet.
	string strIconPath;
	// 0 for a non-consumable; otherwise the percent of maximum HP a single
	// use restores. Display/UI-only -- the Server's own copy is what's
	// actually authoritative when a use is applied.
	uint32_t iHealPercent = 0;
	float fTargetRangeM = 0.f;
	// Client-only arm/confirm presentation; diameters derive from battleUse cm.
	bool isGroundTargeted = false;
	PLAYER_SKILL_TARGET_PREVIEW RangePreview;
	PLAYER_SKILL_TARGET_PREVIEW TargetPreview;
	uint32_t iBattleSkillId = 0u;
	uint32_t iCooldownMs = 0u;
	// "combat" (equipment, shown under the InventoryView Combat filter and
	// the item-upgrade window) or "use" (consumables/materials/currency,
	// shown under the Use filter). Display/filter-only, never sent to Server.
	string strCategory;
	/* Optional Client-only equipment presentation (absent = not equipment): the character
		info window slot this item fills ("weapon", "helmet", "shoulder", "top", "pants", "gloves",
		"necklace", "earring", "ring", "stone", "bracelet"), the class it belongs to ("Warlord",
		empty = any) and the grade background it is drawn on ("legend", "relic", ...). */
	string strEquipSlot;
	string strCharacterClass;
	string strGrade;
	/* Avatar only: the EquipmentPresentationCatalog visual set the character wears when
		   this item sits in its avatar slot. Empty for gear and for a shop template. */
	string strVisualSetId;
	/* Shop template only: characterClass -> the class item the Server hands the buyer.
		   Shown in the shop under the template's own name and icon; never equippable itself. */
	unordered_map<string, string> ClassVariants;
};

/* One stock line of an NPC shop (ItemCatalog.json "shops"). The Server's copy, published
	into Items.bootstrap, is what prices a purchase; this one only fills the shop window. */
// ShopWindowView.cpp의 CShopWindowView::Update_Stock에서 strItemId 값을 읽는다.
struct SHOP_ITEM_DEFINITION
{
	string strItemId;
	/* "SILVER" or "GOLD" -- a currencies entry, not an item. */
	string strCurrencyId;
	uint32_t iPrice = 0;
};

/* One ItemCatalog.json "currencies" entry: the player's purse, shown under the inventory. */
// CItemCatalog::Load가 화폐 ID, 표시 이름과 아이콘 경로를 카탈로그에 설치한다. Find_Currency가 ID로 해당 정의를 조회한다.
struct CURRENCY_DEFINITION
{
	string strCurrencyId;
	string strDisplayName;
	string strIconPath;
};

// ShopWindowView.cpp의 CShopWindowView::Get_PageCount에서 Items 값을 읽는다.
struct SHOP_DEFINITION
{
	string strShopId;
	vector<string> NpcPlacementIds;
	vector<SHOP_ITEM_DEFINITION> Items;
};

class CItemCatalog final
{
public:
	/* On failure the previously loaded set is kept and outStatus explains
		why, same contract as CPlayerSkillCatalog::Load. */
	// 대표 호출 위치 · MainApp.cpp의 CMainApp::Ready_Catalogs
	static bool Load(string& outStatus);

	static const vector<ITEM_DEFINITION>& Get_Items();

	// 대표 호출 위치 · InventoryView.cpp의 CInventoryView::Render_Text (itemId에 Item.strItemId 전달)
	static const ITEM_DEFINITION* Find_ById(const string& itemId);

	/* The shop the NPC placement runs, or null. */
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Ready_ServiceNpcs (npcPlacementId에 placement.placementId 전달)
	static const SHOP_DEFINITION* Find_ShopByNpc(const string& npcPlacementId);
	static const vector<SHOP_DEFINITION>& Get_Shops();
	static const CURRENCY_DEFINITION* Find_Currency(const string& currencyId);
};
NS_END
