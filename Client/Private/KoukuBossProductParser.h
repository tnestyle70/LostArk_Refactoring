#pragma once

#include "Client_StdDefines.h"
#include "DataJson.h"
#include "KoukuBossProductIndex.h"

// 서버에 게시된 encounter를 UI 목록으로 읽는다. 검증된 행만 호출자의 후보에 담으며,
// Boss Tool이 전체 읽기 성공을 확인한 다음 표시 중인 revision과 목록을 교체한다.
NS_BEGIN(Client)

class CKoukuBossProductParser final
{
public:
	static bool Load_ProductIndex(KOUKU_BOSS_PRODUCT_INDEX& result, string& status);
	// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Reload
	static bool Load_ProductIndex(
		vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_PATTERN>& outPatterns,
		vector<string>& outPlayAll,
		vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_FOLDER>& outFolders,
		vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE>& outBundles,
		uint32_t& outSourceRevision,
		string& outStatus);

private:
	static const Client::DATA_JSON_VALUE* Required(
		const Client::DATA_JSON_VALUE& object, const char* const name, const Client::DATA_JSON_TYPE type);
	static bool Has_ExactProperties(const Client::DATA_JSON_VALUE& object, const initializer_list<string_view> names);
	static bool Parse_U32(const Client::DATA_JSON_VALUE& value, const uint32_t maximum, uint32_t& out);
	static bool Is_StableId(const string_view value);
	static bool Apply_PatternInventory(
		const Client::DATA_JSON_VALUE& root,
		vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_PATTERN>& patterns,
		vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_FOLDER>& folders,
		vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE>& bundles,
		string& status);
	static constexpr string_view PRODUCT_SCHEMA = "lostark.encounter-profile";
	static constexpr uint32_t PRODUCT_VERSION = 4u;
	static constexpr string_view ENCOUNTER_ID = "ENCOUNTER_KOUKUSAYDON_G1";
	static constexpr string_view BOSS_ARCHETYPE_ID = "BOSS_KOUKUSAYDON_G1_KOUKU";
	static constexpr std::uintmax_t MAX_PRODUCT_BYTES = 64u * 1024u * 1024u;
	static constexpr size_t MAX_PRODUCT_VALUES = 4'000'000u;
};
NS_END
