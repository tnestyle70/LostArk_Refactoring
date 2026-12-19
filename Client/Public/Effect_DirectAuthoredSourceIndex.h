#pragma once

#include "Client_Defines.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)

// Effect_DirectAuthoredSourceIndex.cpp의 CEffectDirectAuthoredSourceIndex::Build에서 참조하는 자료형이다.
struct EFFECT_DIRECT_AUTHORED_SCANNED_FILE final
{
	string strEffectAssetId;
	std::filesystem::path Path;
};

using EFFECT_DIRECT_AUTHORED_OWNER_SET = set<pair<CHARACTER_CLASS_ID, LostArk::Shared::SKILL_ID>>;

enum class EFFECT_DIRECT_AUTHORED_OWNER_KIND : uint8_t
{
	PLAYER_SKILL,
	BOSS_PATTERN,
	BOSS_COMBAT_OBJECT,
	END
};

// Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_DirectAuthoredEditableIndex에서 지역 선언에 쓰는 형식이다.
struct EFFECT_DIRECT_AUTHORED_BOSS_OWNER final
{
	string strOwnerArchetypeId;
	string strPatternId;
	string strStageId;
	string strActionId;
};

using EFFECT_DIRECT_AUTHORED_BOSS_OWNER_MAP = map<string, EFFECT_DIRECT_AUTHORED_BOSS_OWNER, std::less<>>;

// Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_DirectAuthoredEditableIndex에서 지역 선언에 쓰는 형식이다.
struct EFFECT_DIRECT_AUTHORED_BOSS_COMBAT_OBJECT_OWNER final
{
	string strOwnerArchetypeId;
	string strCombatObjectArchetypeId;
	string strClientVisualId;
};

using EFFECT_DIRECT_AUTHORED_BOSS_COMBAT_OBJECT_OWNER_MAP =
	map<string, EFFECT_DIRECT_AUTHORED_BOSS_COMBAT_OBJECT_OWNER, std::less<>>;

// Effect_DirectAuthoredSourceIndex.cpp의 CEffectDirectAuthoredSourceIndex::Build에서 지역 선언에 쓰고, CEffectDirectAuthoredSourceIndex::Validate_RegistryBoundTestCatalogProvenanceFresh에서 매개변수로 받는다.
struct EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY final
{
	EFFECT_DIRECT_AUTHORED_OWNER_KIND eOwnerKind = EFFECT_DIRECT_AUTHORED_OWNER_KIND::END;
	CHARACTER_CLASS_ID eCharacterClass = LostArk::Shared::CHARACTER_CLASS_ID::END;
	LostArk::Shared::SKILL_ID iSkillId = LostArk::Shared::INVALID_SKILL_ID;
	string strOwnerArchetypeId;
	string strPatternId;
	string strStageId;
	string strActionId;
	string strCombatObjectArchetypeId;
	string strClientVisualId;
	string strEffectAssetId;
	std::filesystem::path Path;
	bool bRegistryBoundTestOnly = false;
	bool bTestSourceFreshnessValid = true;
	string strSourceEffectAssetId;
	std::filesystem::path SourceDocumentPath;
	string strSourceDocumentRawSha256;
	std::filesystem::file_time_type LastWriteTime{};
	uint64_t iFileSize = 0u;
};

// Effect_DirectAuthoredSourceIndex.cpp의 CEffectDirectAuthoredSourceIndex::Build에서 지역 선언에 쓰고, ValtanPatternEffectCueAuthoringContractTests.cpp의 VerifyRegistryBoundTestSourceIndexContract에서 매개변수로 받는다.
struct EFFECT_DIRECT_AUTHORED_SOURCE_INDEX final
{
	vector<EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY> Entries;
	size_t iCatalogDirectCount = 0u;
	size_t iEditorRecoveryCount = 0u;
	size_t iUnavailableCount = 0u;
	string strFirstUnavailable;
	size_t iOwnerJoinUnavailableCount = 0u;
	string strFirstOwnerJoinUnavailable;
};

class CEffectDirectAuthoredSourceIndex final
{
public:
	// 최초 색인과 재생·저장 전 재검사에서 같은 파일을 선택한다. 옛 이름은 새 파일이 없을 때만 읽는다.
	static std::filesystem::path Resolve_TestCatalogPath();

	/* Builds the Effect Tool's saved-unified editor list from source-catalog
	   metadata. Exact source-path admission is independent from Product-owner
	   joins: an owner failure leaves eOwnerKind == END but never removes an
	   otherwise valid authored document from Entries. A catalog-level error
	   preserves InOutIndex; invalid rows are isolated, while a structurally valid
	   test with a stale source pin remains visible but freshness-locked.
	   Scanned local *.restore, *.full.restore and *.tuning.restore files may inherit
	   an ordinary catalogued *.unified or *.restore player identity for editor-only
	   discovery; these comparison copies do not gain a Product owner. */
	// 대표 호출 위치 · Effect_Tool_CatalogPreview.cpp의 CEffect_Tool::Refresh_DirectAuthoredEditableIndex
	// Staged의 값을 출력 참조 InOutIndex로 옮긴다.
	static bool Build(
		const std::filesystem::path& CatalogPath,
		const std::filesystem::path& TestCatalogPath,
		const std::filesystem::path& AuthoredRoot,
		const vector<EFFECT_DIRECT_AUTHORED_SCANNED_FILE>& ScannedFiles,
		const EFFECT_DIRECT_AUTHORED_OWNER_SET& ValidOwners,
		const EFFECT_DIRECT_AUTHORED_BOSS_OWNER_MAP& ValidBossOwners,
		const EFFECT_DIRECT_AUTHORED_BOSS_COMBAT_OBJECT_OWNER_MAP& ValidBossCombatObjectOwners,
		EFFECT_DIRECT_AUTHORED_SOURCE_INDEX& InOutIndex,
		string& strOutStatus);

	/* Re-reads the catalog for an already opened registry-bound test. This
	   prevents Play/Save from trusting an index snapshot after the exact row or
	   its ordinary Product source row was deleted, reclassified, or retargeted. */
	// 대표 호출 위치 · Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_LoadDocumentPathStaged
	static bool Validate_RegistryBoundTestCatalogProvenanceFresh(
		const std::filesystem::path& ProductCatalogPath,
		const std::filesystem::path& TestCatalogPath,
		const std::filesystem::path& AuthoredRoot,
		const EFFECT_DIRECT_AUTHORED_SOURCE_ENTRY& Expected,
		string& strOutStatus);
};

NS_END
