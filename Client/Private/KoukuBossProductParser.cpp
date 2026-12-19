#include "KoukuBossProductParser.h"
#include "Client_StdDefines.h"
#include "KoukuSaydonCompositionDocument.h"
#include "ProjectDataRoot.h"
#include "Network/PacketMessages.h"

NS_BEGIN(Client)
// 호출 위치 · KoukuSaydonBossTool.cpp의 CKoukuSaydonBossTool::Reload
// root에서 "schema" 필드를 문자열로 요구한다. 같은 문서에 필요한 "formatVersion", "encounterId", "bossArchetypeId"도 각 필드 형식에 맞춰 읽는다.
bool CKoukuBossProductParser::Load_ProductIndex(
	vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_PATTERN>& outPatterns,
	vector<string>& outPlayAll,
	vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_FOLDER>& outFolders,
	vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE>& outBundles,
	uint32_t& outSourceRevision,
	string& outStatus)
{
	const auto path = CProjectDataRoot::Resolve(L"Encounters/KoukuSaydon/KoukuSaydonEncounter.json");
	error_code error;
	const auto size = std::filesystem::file_size(path, error);

	if (error || size == 0u)
	{
		outStatus =
			"KoukuSaydon Product index is missing, empty or unreadable: " + path.string() + "; previous list retained.";
		return false;
	}

	if (size > MAX_PRODUCT_BYTES)
	{
		outStatus = "KoukuSaydon Product index exceeds the 64 MiB limit (" + std::to_string(size) +
					" bytes); previous list retained.";
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		outStatus = "KoukuSaydon Product index could not be opened; previous list retained.";
		return false;
	}

	string text(static_cast<size_t>(size), '\0');
	input.read(text.data(), static_cast<std::streamsize>(size));

	if (!input || input.peek() != std::char_traits<char>::eof())
	{
		outStatus =
			"KoukuSaydon Product index changed while reading; reload the inventory after publishing; previous list retained.";
		return false;
	}

	DATA_JSON_VALUE root;
	DATA_JSON_PARSE_LIMITS limits;
	limits.iMaximumBytes = static_cast<size_t>(MAX_PRODUCT_BYTES);
	limits.iMaximumValues = MAX_PRODUCT_VALUES;

	// 판단 1. Required도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(text, root, outStatus, limits))
	{
		outStatus = "KoukuSaydon Product index could not be parsed: " + outStatus + "; previous list retained.";
		return false;
	}

	const auto* schema = Required(root, "schema", DATA_JSON_TYPE::STRING);
	const auto* version = Required(root, "formatVersion", DATA_JSON_TYPE::NUMBER);
	const auto* encounter = Required(root, "encounterId", DATA_JSON_TYPE::STRING);
	const auto* boss = Required(root, "bossArchetypeId", DATA_JSON_TYPE::STRING);
	const auto* revision = Required(root, "sourceRevision", DATA_JSON_TYPE::NUMBER);
	const auto* patterns = Required(root, "patterns", DATA_JSON_TYPE::ARRAY);
	uint32_t parsedVersion = 0u, parsedRevision = 0u;

	if (!schema || schema->Get_String() != PRODUCT_SCHEMA || !version ||
		!Parse_U32(*version, PRODUCT_VERSION, parsedVersion) || parsedVersion != PRODUCT_VERSION || !encounter ||
		encounter->Get_String() != ENCOUNTER_ID || !boss || boss->Get_String() != BOSS_ARCHETYPE_ID || !revision ||
		!Parse_U32(*revision, UINT32_MAX, parsedRevision) || parsedRevision == 0u || !patterns ||
		patterns->Get_Array().size() > LostArk::Shared::MAX_VALTAN_PATTERN_FLOW_SLOTS)
	{
		outStatus = "KoukuSaydon Product header is invalid; previous list retained.";
		return false;
	}

	vector<KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_PATTERN> staged;
	unordered_set<string> ids;
	size_t errors = 0u;

	for (const auto& value : patterns->Get_Array())
	{
		KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_PATTERN pattern;
		const auto* id = Required(value, "patternId", DATA_JSON_TYPE::STRING);
		const auto* name = Required(value, "displayName", DATA_JSON_TYPE::STRING);
		const auto* category = Required(value, "category", DATA_JSON_TYPE::STRING);
		const auto* stages = Required(value, "stages", DATA_JSON_TYPE::ARRAY);
		pattern.strPatternId = id ? id->Get_String() : "";
		pattern.strDisplayName = name ? name->Get_String() : "Invalid pattern";
		pattern.strCategory = category ? category->Get_String() : "";

		if (const auto* folder = value.Find("folderId"))
		{
			if (!folder->Is_String() || !Is_StableId(folder->Get_String()))
			{
				pattern.strLoadError = "Pattern parent identity is invalid.";
			}
			else
			{
				pattern.strFolderId = folder->Get_String();
			}
		}

		if (const auto* gate = value.Find("gateId"))
		{
			const auto* target = Required(value, "targetBossPlacementId", DATA_JSON_TYPE::STRING);
			const auto* actor = Required(value, "actorProfileId", DATA_JSON_TYPE::STRING);

			if (!gate->Is_String() || !CKoukuSaydonCompositionDocument::Is_KnownGate(gate->Get_String()) || !target ||
				!actor ||
				CKoukuSaydonCompositionDocument::Resolve_DefaultPlacementId(gate->Get_String(), actor->Get_String()) !=
					target->Get_String() ||
				CKoukuSaydonCompositionDocument::Resolve_ActorProfileForPlacement(target->Get_String()) !=
					actor->Get_String())
			{
				pattern.strLoadError = "Pattern Gate or target actor binding is invalid.";
			}
			else
			{
				pattern.strGateId = gate->Get_String();
				pattern.strTargetBossPlacementId = target->Get_String();
				pattern.strActorProfileId = actor->Get_String();
			}
		}

		if (!id || !Is_StableId(pattern.strPatternId) || !ids.insert(pattern.strPatternId).second || !stages ||
			stages->Get_Array().empty() || stages->Get_Array().size() > 64u)
		{
			pattern.strLoadError = "Pattern identity or stages are invalid.";
		}

		if (stages && pattern.strLoadError.empty())
		{
			unordered_set<string> stageIds;

			// 판단 2. pattern.Stages에 넣을 값은 stages->Get_Array()의 각 항목에서 가져온다.
			for (const auto& stageValue : stages->Get_Array())
			{
				const auto* stageId = Required(stageValue, "stageId", DATA_JSON_TYPE::STRING);
				const auto* actionId = Required(stageValue, "actionId", DATA_JSON_TYPE::STRING);
				const auto* kind = Required(stageValue, "stageKind", DATA_JSON_TYPE::STRING);
				const auto* duration = Required(stageValue, "durationMs", DATA_JSON_TYPE::NUMBER);
				KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_STAGE stage;

				// 판단 2-1. stageIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 여기서 현재 탐색을 마친다.
				if (!stageId || !Is_StableId(stageId->Get_String()) || !stageIds.insert(stageId->Get_String()).second ||
					!actionId || !Is_StableId(actionId->Get_String()) || !kind || !duration ||
					!Parse_U32(*duration, 600000u, stage.iDurationMs) || stage.iDurationMs == 0u)
				{
					pattern.strLoadError = "A stage has invalid ID or timing.";
					break;
				}

				stage.strStageId = stageId->Get_String();
				stage.strActionId = actionId->Get_String();
				stage.strStageKind = kind->Get_String();
				pattern.Stages.push_back(std::move(stage));
			}
		}

		if (!pattern.strLoadError.empty())
		{
			++errors;
		}

		staged.push_back(std::move(pattern));
	}

	vector<string> playOrder;
	const auto* order = Required(root, "playAllPatternIds", DATA_JSON_TYPE::ARRAY);
	bool validOrder = errors == 0u && order && order->Get_Array().size() == staged.size();

	if (validOrder)
	{
		for (size_t i = 0u; i < staged.size(); ++i)
		{
			const auto& id = order->Get_Array()[i];

			// 판단 3. id의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
			if (!id.Is_String() || id.Get_String() != staged[i].strPatternId)
			{
				validOrder = false;
				break;
			}

			playOrder.push_back(id.Get_String());
		}
	}

	if (!validOrder)
	{
		playOrder.clear();
	}

	vector<KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_FOLDER> folders;
	vector<KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE> bundles;
	const auto* folderRows = root.Find("folders");
	const auto* bundleRows = root.Find("bundles");

	// 판단 4. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 folderRows의 JSON 형식을 먼저 확인한다.
	if ((folderRows && !folderRows->Is_Array()) || (bundleRows && !bundleRows->Is_Array()))
	{
		outStatus = "Invalid Product hierarchy; previous inventory retained.";
		return false;
	}

	unordered_set<string> hierarchyIds;

	if (folderRows)
	{
		for (const auto& row : folderRows->Get_Array())
		{
			const auto* id = Required(row, "folderId", DATA_JSON_TYPE::STRING);
			const auto* gate = Required(row, "gateId", DATA_JSON_TYPE::STRING);
			const auto* name = Required(row, "displayName", DATA_JSON_TYPE::STRING);

			// 판단 5. hierarchyIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!id || !gate || !name || !Is_StableId(id->Get_String()) ||
				!hierarchyIds.insert(id->Get_String()).second ||
				!CKoukuSaydonCompositionDocument::Is_KnownGate(gate->Get_String()))
			{
				outStatus = "Invalid Product parent identity; previous inventory retained.";
				return false;
			}

			const auto* timeline = row.Find("timelinePatternId");

			if (timeline && (!timeline->Is_String() || !Is_StableId(timeline->Get_String())))
			{
				outStatus = "Invalid Parent timeline; previous inventory retained.";
				return false;
			}

			folders.push_back(
				{id->Get_String(), gate->Get_String(), name->Get_String(), timeline ? timeline->Get_String() : ""});
		}
	}

	for (auto& pattern : staged)
	{
		if (pattern.strFolderId.empty() || std::any_of(
											   folders.begin(),
											   folders.end(),
											   [&](const auto& folder)
											   {
												   return folder.strFolderId == pattern.strFolderId &&
														  folder.strGateId == pattern.strGateId;
											   }))
		{
			continue;
		}

		if (pattern.strLoadError.empty())
		{
			++errors;
		}

		pattern.strLoadError = "Pattern parent is missing or belongs to another Gate.";
		validOrder = false;
		playOrder.clear();
	}

	// 판단 6. bundleRows->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	if (bundleRows)
	{
		for (const auto& row : bundleRows->Get_Array())
		{
			KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE bundle;
			const auto* id = Required(row, "bundleId", DATA_JSON_TYPE::STRING);
			const auto* folder = Required(row, "folderId", DATA_JSON_TYPE::STRING);
			const auto* gate = Required(row, "gateId", DATA_JSON_TYPE::STRING);
			const auto* name = Required(row, "displayName", DATA_JSON_TYPE::STRING);
			const auto* duration = Required(row, "durationMs", DATA_JSON_TYPE::NUMBER);
			const auto* members = Required(row, "members", DATA_JSON_TYPE::ARRAY);

			// 판단 6-1. hierarchyIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!id || !folder || !gate || !name || !duration || !members || !Is_StableId(id->Get_String()) ||
				!hierarchyIds.insert(id->Get_String()).second)
			{
				outStatus = "Invalid Product bundle identity; previous inventory retained.";
				return false;
			}

			bundle.strBundleId = id->Get_String();
			bundle.strFolderId = folder->Get_String();
			bundle.strGateId = gate->Get_String();
			bundle.strDisplayName = name->Get_String();

			if (!Parse_U32(*duration, 600000, bundle.iDurationMs) || !bundle.iDurationMs ||
				members->Get_Array().empty() || members->Get_Array().size() > 4 ||
				!std::any_of(
					folders.begin(),
					folders.end(),
					[&](const auto& f)
					{
						return f.strFolderId == bundle.strFolderId && f.strGateId == bundle.strGateId;
					}))
			{
				bundle.strLoadError = "Bundle parent, Gate or lifetime is invalid.";
			}

			unordered_set<string> actors, memberIds;

			// 판단 6-2. bundle.Members에 넣을 값은 members->Get_Array()의 각 항목에서 가져온다.
			for (const auto& member : members->Get_Array())
			{
				KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE_MEMBER item;
				const auto* memberId = Required(member, "memberId", DATA_JSON_TYPE::STRING);
				const auto* patternId = Required(member, "patternId", DATA_JSON_TYPE::STRING);
				const auto* target = Required(member, "targetBossPlacementId", DATA_JSON_TYPE::STRING);
				const auto* actor = Required(member, "actorProfileId", DATA_JSON_TYPE::STRING);
				const auto* offset = Required(member, "startOffsetMs", DATA_JSON_TYPE::NUMBER);

				// 판단 6-2-1. memberId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (!memberId || !patternId || !target || !actor || !offset ||
					!Parse_U32(*offset, 600000, item.iStartOffsetMs))
				{
					bundle.strLoadError = "Invalid bundle member.";
					continue;
				}

				item.strMemberId = memberId->Get_String();
				item.strPatternId = patternId->Get_String();
				item.strTargetBossPlacementId = target->Get_String();
				item.strActorProfileId = actor->Get_String();

				const auto p = std::find_if(
					staged.begin(),
					staged.end(),
					[&](const auto& x)
					{
						return x.strPatternId == item.strPatternId;
					});

				if (!Is_StableId(item.strMemberId) || !memberIds.insert(item.strMemberId).second ||
					!actors.insert(item.strTargetBossPlacementId).second || p == staged.end() ||
					(p != staged.end() && (!p->strLoadError.empty() || p->strGateId != bundle.strGateId ||
										   p->strTargetBossPlacementId != item.strTargetBossPlacementId ||
										   p->strActorProfileId != item.strActorProfileId)))
				{
					bundle.strLoadError = "Bundle child, Gate or actor reference is invalid.";
				}

				bundle.Members.push_back(std::move(item));
			}

			bundles.push_back(std::move(bundle));
		}
	}

	if (!Apply_PatternInventory(root, staged, folders, bundles, outStatus))
	{
		return false;
	}

	errors = std::count_if(
		staged.begin(),
		staged.end(),
		[](const auto& pattern)
		{
			return !pattern.strLoadError.empty();
		});

	const auto unavailableBundles = std::count_if(
		bundles.begin(),
		bundles.end(),
		[](const auto& bundle)
		{
			return !bundle.strLoadError.empty();
		});

	outFolders = std::move(folders);
	outBundles = std::move(bundles);
	outPatterns = std::move(staged);
	outPlayAll = std::move(playOrder);
	outSourceRevision = parsedRevision;
	outStatus = "Loaded Boss Patterns tree: " + std::to_string(outPatterns.size()) + " patterns / " +
				std::to_string(outFolders.size()) + " parents / " + std::to_string(outBundles.size()) + " bundles; " +
				std::to_string(errors) + " patterns and " + std::to_string(unavailableBundles) +
				" bundles unavailable." + (validOrder ? "" : " Play All unavailable.");

	return true;
}

// 기존 파서가 모든 행을 검증한 뒤 출력 목록을 한 번에 교체한다.
bool CKoukuBossProductParser::Load_ProductIndex(KOUKU_BOSS_PRODUCT_INDEX& result, string& status)
{
	return Load_ProductIndex(
		result.patterns,
		result.playOrder,
		result.folders,
		result.bundles,
		result.sourceRevision,
		status);
}

// 대표 호출 위치 · CKoukuBossProductParser::Load_ProductIndex
// JSON 객체에서 이름이 같은 필드를 찾아 요청한 타입일 때만 원본 노드의 주소를 빌려준다.
const Client::DATA_JSON_VALUE* CKoukuBossProductParser::Required(
	const Client::DATA_JSON_VALUE& object, const char* const name, const Client::DATA_JSON_TYPE type)
{
	const Client::DATA_JSON_VALUE* const value = object.Find(name);

	return nullptr != value && value->Get_Type() == type ? value : nullptr;
}

// 호출 위치 · CKoukuBossProductParser::Apply_PatternInventory
// 필수 키의 개수와 각 키의 존재를 함께 검사해 누락과 미지원 필드를 걸러낸다.
bool CKoukuBossProductParser::Has_ExactProperties(
	const Client::DATA_JSON_VALUE& object, const initializer_list<string_view> names)
{
	// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!object.Is_Object() || object.Get_Object().size() != names.size())
	{
		return false;
	}

	return std::all_of(
		names.begin(),
		names.end(),
		[&object](const string_view name)
		{
			return nullptr != object.Find(name);
		});
}

// 대표 호출 위치 · CKoukuBossProductParser::Load_ProductIndex
// JSON 숫자를 정수 여부와 32비트 범위까지 검사한 뒤 출력에 기록한다.
bool CKoukuBossProductParser::Parse_U32(const Client::DATA_JSON_VALUE& value, const uint32_t maximum, uint32_t& out)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Number() || value.Was_FloatingPointToken())
	{
		return false;
	}

	const double number = value.Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.0 || number > static_cast<double>(maximum) || std::floor(number) != number)
	{
		return false;
	}

	out = static_cast<uint32_t>(number);

	return true;
}

// 대표 호출 위치 · CKoukuBossProductParser::Load_ProductIndex
// 카탈로그나 경로에 사용할 식별자의 길이·문자 규칙을 검사하고 상대 경로 표식을 거른다.
bool CKoukuBossProductParser::Is_StableId(const string_view value)
{
	return !value.empty() && value.size() <= 128u && value != "." && value != ".." &&
		   std::all_of(
			   value.begin(),
			   value.end(),
			   [](const unsigned char c)
			   {
				   return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
						  c == '-' || c == '.';
			   });
}

// 호출 위치 · CKoukuBossProductParser::Load_ProductIndex
// row에서 "folderId" 필드를 문자열로 요구한다. 같은 문서에 필요한 "gateId", "displayName", "patternId"도 각 필드 형식에 맞춰 읽는다.
bool CKoukuBossProductParser::Apply_PatternInventory(
	const Client::DATA_JSON_VALUE& root,
	vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_PATTERN>& patterns,
	vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_FOLDER>& folders,
	vector<Client::KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE>& bundles,
	string& status)
{
	const auto* inventory = root.Find("patternInventory");

	if (!inventory)
	{
		return true; // Legacy published Products contain only executable rows.
	}

	const auto fail = [&](const string& reason)
	{
		status = "Invalid Boss Patterns inventory: " + reason + "; previous inventory retained.";
		return false;
	};
	const auto* patternRows = Required(*inventory, "patterns", DATA_JSON_TYPE::ARRAY);
	const auto* folderRows = Required(*inventory, "folders", DATA_JSON_TYPE::ARRAY);
	const auto* bundleRows = Required(*inventory, "bundles", DATA_JSON_TYPE::ARRAY);

	// 판단 1. patternRows의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!Has_ExactProperties(*inventory, {"folders", "patterns", "bundles"}) || !patternRows || !folderRows ||
		!bundleRows || patternRows->Get_Array().size() > 4096u || folderRows->Get_Array().size() > 4096u ||
		bundleRows->Get_Array().size() > 4096u)
	{
		return fail("invalid or oversized hierarchy");
	}

	vector<KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_FOLDER> fullFolders;
	vector<KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_PATTERN> fullPatterns;
	vector<KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE> fullBundles;
	unordered_set<string> hierarchyIds, patternIds;

	// 판단 2. fullFolders에 넣을 값은 folderRows->Get_Array()의 각 항목에서 가져온다.
	for (const auto& row : folderRows->Get_Array())
	{
		const auto* id = Required(row, "folderId", DATA_JSON_TYPE::STRING);
		const auto* gate = Required(row, "gateId", DATA_JSON_TYPE::STRING);
		const auto* name = Required(row, "displayName", DATA_JSON_TYPE::STRING);
		const auto* timeline = row.Find("timelinePatternId");

		// 판단 2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 timeline의 JSON 형식을 먼저 확인한다.
		if (!(timeline ? Has_ExactProperties(row, {"folderId", "gateId", "displayName", "timelinePatternId"})
					   : Has_ExactProperties(row, {"folderId", "gateId", "displayName"})) ||
			(timeline && (!timeline->Is_String() || !Is_StableId(timeline->Get_String()))) || !id || !gate || !name ||
			!Is_StableId(id->Get_String()) || name->Get_String().empty() ||
			!hierarchyIds.insert(id->Get_String()).second ||
			!CKoukuSaydonCompositionDocument::Is_KnownGate(gate->Get_String()))
		{
			return fail("invalid parent identity");
		}

		fullFolders.push_back(
			{id->Get_String(), gate->Get_String(), name->Get_String(), timeline ? timeline->Get_String() : ""});
	}

	const auto hasParent = [&](const string& id, const string& gate)
	{
		return std::any_of(
			fullFolders.begin(),
			fullFolders.end(),
			[&](const auto& folder)
			{
				return folder.strFolderId == id && folder.strGateId == gate;
			});
	};

	for (const auto& folder : folders)
	{
		if (!std::any_of(
				fullFolders.begin(),
				fullFolders.end(),
				[&](const auto& row)
				{
					return row.strFolderId == folder.strFolderId && row.strGateId == folder.strGateId &&
						   row.strDisplayName == folder.strDisplayName;
				}))
		{
			return fail("executable parent metadata differs from the tree");
		}
	}

	size_t readyPatterns = 0u, readyBundles = 0u;

	for (const auto& row : patternRows->Get_Array())
	{
		const auto* id = Required(row, "patternId", DATA_JSON_TYPE::STRING);
		const auto* name = Required(row, "displayName", DATA_JSON_TYPE::STRING);
		const auto* category = Required(row, "category", DATA_JSON_TYPE::STRING);
		const auto* gate = Required(row, "gateId", DATA_JSON_TYPE::STRING);
		const auto* actor = Required(row, "actorProfileId", DATA_JSON_TYPE::STRING);
		const auto* target = Required(row, "targetBossPlacementId", DATA_JSON_TYPE::STRING);
		const auto* reason = Required(row, "unavailableReason", DATA_JSON_TYPE::STRING);
		const auto* folder = row.Find("folderId");
		const bool exact = folder ? Has_ExactProperties(
										row,
										{"patternId",
										 "displayName",
										 "category",
										 "gateId",
										 "actorProfileId",
										 "targetBossPlacementId",
										 "folderId",
										 "unavailableReason"})
								  : Has_ExactProperties(
										row,
										{"patternId",
										 "displayName",
										 "category",
										 "gateId",
										 "actorProfileId",
										 "targetBossPlacementId",
										 "unavailableReason"});

		// 판단 3. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 folder의 JSON 형식을 먼저 확인한다.
		if (!exact || !id || !name || !category || !gate || !actor || !target || !reason ||
			!Is_StableId(id->Get_String()) || !patternIds.insert(id->Get_String()).second ||
			name->Get_String().empty() ||
			(category->Get_String() != "NORMAL" && category->Get_String() != "MECHANIC") ||
			!CKoukuSaydonCompositionDocument::Is_KnownGate(gate->Get_String()) || !Is_StableId(actor->Get_String()) ||
			!Is_StableId(target->Get_String()) ||
			(folder && (!folder->Is_String() || !hasParent(folder->Get_String(), gate->Get_String()))))
		{
			return fail("invalid pattern identity or parent");
		}

		KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_PATTERN pattern;
		pattern.strPatternId = id->Get_String();
		pattern.strDisplayName = name->Get_String();
		pattern.strCategory = category->Get_String();
		pattern.strGateId = gate->Get_String();
		pattern.strActorProfileId = actor->Get_String();
		pattern.strTargetBossPlacementId = target->Get_String();
		pattern.strFolderId = folder ? folder->Get_String() : "";
		pattern.strLoadError = reason->Get_String();

		const auto executable = std::find_if(
			patterns.begin(),
			patterns.end(),
			[&](const auto& item)
			{
				return item.strPatternId == pattern.strPatternId;
			});

		if (pattern.strLoadError.empty())
		{
			if (executable == patterns.end() || !executable->strLoadError.empty() || executable->Stages.empty() ||
				executable->strDisplayName != pattern.strDisplayName ||
				executable->strCategory != pattern.strCategory || executable->strGateId != pattern.strGateId ||
				executable->strFolderId != pattern.strFolderId ||
				executable->strActorProfileId != pattern.strActorProfileId ||
				executable->strTargetBossPlacementId != pattern.strTargetBossPlacementId)
			{
				return fail("ready pattern metadata differs from executable pattern " + pattern.strPatternId);
			}

			pattern.Stages = executable->Stages;
			++readyPatterns;
		}
		else if (executable != patterns.end())
		{
			return fail("unavailable pattern is executable: " + pattern.strPatternId);
		}

		fullPatterns.push_back(std::move(pattern));
	}

	if (readyPatterns != patterns.size())
	{
		return fail("executable patterns are missing from the tree");
	}

	for (const auto& row : bundleRows->Get_Array())
	{
		const auto* id = Required(row, "bundleId", DATA_JSON_TYPE::STRING);
		const auto* folder = Required(row, "folderId", DATA_JSON_TYPE::STRING);
		const auto* gate = Required(row, "gateId", DATA_JSON_TYPE::STRING);
		const auto* name = Required(row, "displayName", DATA_JSON_TYPE::STRING);
		const auto* members = Required(row, "members", DATA_JSON_TYPE::ARRAY);
		const auto* reason = Required(row, "unavailableReason", DATA_JSON_TYPE::STRING);

		// 판단 4. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
		if (!Has_ExactProperties(
				row,
				{"bundleId", "folderId", "gateId", "displayName", "members", "unavailableReason"}) ||
			!id || !folder || !gate || !name || !members || !reason || !Is_StableId(id->Get_String()) ||
			!hierarchyIds.insert(id->Get_String()).second || name->Get_String().empty() ||
			members->Get_Array().size() > 8u || !hasParent(folder->Get_String(), gate->Get_String()))
		{
			return fail("invalid bundle identity or parent");
		}

		KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE bundle;
		bundle.strBundleId = id->Get_String();
		bundle.strFolderId = folder->Get_String();
		bundle.strGateId = gate->Get_String();
		bundle.strDisplayName = name->Get_String();
		bundle.strLoadError = reason->Get_String();
		unordered_set<string> memberIds, memberPatterns;

		for (const auto& member : members->Get_Array())
		{
			const auto* memberId = Required(member, "memberId", DATA_JSON_TYPE::STRING);
			const auto* patternId = Required(member, "patternId", DATA_JSON_TYPE::STRING);
			const auto* offset = Required(member, "startOffsetMs", DATA_JSON_TYPE::NUMBER);
			KOUKU_BOSS_PRODUCT_INDEX::PRODUCT_BUNDLE_MEMBER item;

			if (!Has_ExactProperties(member, {"memberId", "patternId", "startOffsetMs"}) || !memberId || !patternId ||
				!offset || !Is_StableId(memberId->Get_String()) || !memberIds.insert(memberId->Get_String()).second ||
				!memberPatterns.insert(patternId->Get_String()).second ||
				!Parse_U32(*offset, 600000u, item.iStartOffsetMs))
			{
				return fail("invalid bundle member: " + bundle.strBundleId);
			}

			const auto pattern = std::find_if(
				fullPatterns.begin(),
				fullPatterns.end(),
				[&](const auto& item)
				{
					return item.strPatternId == patternId->Get_String();
				});

			if (pattern == fullPatterns.end() || pattern->strGateId != bundle.strGateId)
			{
				return fail("bundle child is missing or belongs to another Gate: " + bundle.strBundleId);
			}

			item.strMemberId = memberId->Get_String();
			item.strPatternId = patternId->Get_String();
			item.strTargetBossPlacementId = pattern->strTargetBossPlacementId;
			item.strActorProfileId = pattern->strActorProfileId;
			bundle.Members.push_back(std::move(item));
		}

		const auto executable = std::find_if(
			bundles.begin(),
			bundles.end(),
			[&](const auto& item)
			{
				return item.strBundleId == bundle.strBundleId;
			});

		if (bundle.strLoadError.empty())
		{
			if (executable == bundles.end() || !executable->strLoadError.empty() || executable->Members.empty() ||
				executable->strDisplayName != bundle.strDisplayName || executable->strFolderId != bundle.strFolderId ||
				executable->strGateId != bundle.strGateId || executable->Members.size() != bundle.Members.size())
			{
				return fail("ready bundle metadata differs from executable bundle " + bundle.strBundleId);
			}

			for (size_t i = 0u; i < bundle.Members.size(); ++i)
			{
				const auto& source = bundle.Members[i];
				const auto& targetMember = executable->Members[i];

				if (source.strMemberId != targetMember.strMemberId ||
					source.strPatternId != targetMember.strPatternId ||
					source.iStartOffsetMs != targetMember.iStartOffsetMs ||
					source.strActorProfileId != targetMember.strActorProfileId ||
					source.strTargetBossPlacementId != targetMember.strTargetBossPlacementId)
				{
					return fail("ready bundle membership differs from executable bundle " + bundle.strBundleId);
				}
			}

			bundle.iDurationMs = executable->iDurationMs;
			++readyBundles;
		}
		else if (executable != bundles.end())
		{
			return fail("unavailable bundle is executable: " + bundle.strBundleId);
		}

		fullBundles.push_back(std::move(bundle));
	}

	if (readyBundles != bundles.size())
	{
		return fail("executable bundles are missing from the tree");
	}

	folders = std::move(fullFolders);
	patterns = std::move(fullPatterns);
	bundles = std::move(fullBundles);

	return true;
}
NS_END
