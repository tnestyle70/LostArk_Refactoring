// 발탄 표현 문서 묶음의 revision·파일 hash·게시 상태를 검증하고 읽기 잠금과 반영 직전 최신성 확인을 제공한다.

#include "Loading_EffectIndex.h"
#include "Client_StdDefines.h"
#include "Effect_RuntimeBinary.h"
#include "Loading_BossValtanGeneration.h"
#include "DataJson.h"
#include "EffectV2_Document.h"
#include "ProjectDataRoot.h"
#include "ValtanPatternTree.h"
#include <bcrypt.h>
#include <charconv>
#include <cwctype>

#pragma comment(lib, "bcrypt.lib")

NS_BEGIN(Client)
using LostArk::Shared::GameplayDataRevision;

constexpr uint64_t MAX_ARTIFACT_BYTES = 64ull * 1024ull * 1024ull;
constexpr string_view EFFECT_V2_BINDINGS_RELATIVE = "Data/Valtan/Published/BOSS_VALTAN.effectv2bindings.json";
constexpr string_view EFFECT_V2_AUTHORED_ROOT = "Data/Effects/V2/Authored";
constexpr string_view EFFECT_V2_GROUP_ROOT = "Data/Effects/V2/Groups";
constexpr string_view EFFECT_V2_DOCUMENT_SUFFIX = ".effectv2.json";
constexpr string_view EFFECT_V2_GROUP_SUFFIX = ".effectv2group.json";

const map<string, string> FIXED_ARTIFACTS{
	{"Data/Animation/Authored/Valtan/Valtan.patternbindings.json", "ANIMATION"},
	{"Data/Animation/Authored/Valtan/Valtan.patterneffectcues.json", "EFFECT"},
	{"Data/Animation/Authored/Valtan/Valtan.patterneffectv1aliases.json", "EFFECT"},
	{"Data/Animation/Authored/Valtan/Valtan.patternshakecues.json", "CAMERA"},
	{"Data/Valtan/Published/Valtan.patternsoundcues.json", "COMBAT_VISUAL"},
	{"Data/Animation/Authored/Valtan/Valtan.combatobjectsoundcues.json", "COMBAT_VISUAL"},
	{"Data/Sound/CharacterSoundCatalog.json", "COMBAT_VISUAL"},
	{"Data/Effects/EffectCatalog.json", "EFFECT"},
	{string(EFFECT_V2_BINDINGS_RELATIVE), "EFFECT"},
	{"Data/Encounters/Valtan/ValtanEncounter.json", "COMBAT_VISUAL"},
	{"Data/Encounters/Valtan/ValtanCombatObjects.json", "COMBAT_VISUAL"},
	{"Data/Actors/BossCatalog.json", "COMBAT_VISUAL"},
	{"Data/Encounters/Valtan/ValtanCinematicCamera.json", "CAMERA"},
	{"Data/Encounters/Valtan/ValtanWorldEvents.json", "WORLD_EVENT_SET"},
};

// 대표 호출 위치 · Load_Receipt
// 수령 정보에 기록된 경로가 절대 경로나 상위 디렉터리 탈출 없이 사용할 상대 경로인지 검사한다.
static bool Is_SafeRelativePath(const string& text)
{
	if (text.empty() || '/' == text.front() || '\\' == text.front() || string::npos != text.find('\\') ||
		(text.size() >= 2u && ':' == text[1]))
	{
		return false;
	}

	std::stringstream input(text);
	string part;

	while (std::getline(input, part, '/'))
	{
		// 판단 1. 루트가 없는 상대 이름이라도 중간에 빈 항목·현재/상위 폴더를 넣을 수 있다. 각 경로 조각을 검사해 생성 대상이 지정 공간을 벗어나지 않게 한다.
		if (part.empty() || "." == part || ".." == part)
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · Load_Receipt
// 해석한 파일 경로가 허용한 루트 디렉터리 내부에 속하는지 검사한다.
static bool Is_Descendant(const std::filesystem::path& root, const std::filesystem::path& candidate)
{
	error_code error;
	const auto canonicalRoot = std::filesystem::weakly_canonical(root, error);

	if (error || canonicalRoot.empty())
	{
		return false;
	}

	error.clear();

	const auto canonicalCandidate = std::filesystem::weakly_canonical(candidate, error);

	if (error || canonicalCandidate.empty())
	{
		return false;
	}

	auto rootPart = canonicalRoot.begin();
	auto candidatePart = canonicalCandidate.begin();

	for (; rootPart != canonicalRoot.end(); ++rootPart, ++candidatePart)
	{
		// 판단 1. canonicalCandidate의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
		if (candidatePart == canonicalCandidate.end())
		{
			return false;
		}

		wstring left = rootPart->native();
		wstring right = candidatePart->native();
		std::transform(left.begin(), left.end(), left.begin(), ::towlower);
		std::transform(right.begin(), right.end(), right.begin(), ::towlower);

		if (left != right)
		{
			return false;
		}
	}

	return candidatePart != canonicalCandidate.end();
}

// 대표 호출 위치 · Load_Receipt
// staged의 값을 출력 참조 bytes로 옮긴다.
static bool Read_File(
	const std::filesystem::path& path, string& bytes, string& status, const uint64_t maximumBytes = MAX_ARTIFACT_BYTES)
{
	error_code error;
	const uint64_t size = std::filesystem::file_size(path, error);

	if (error || 0u == size || size > maximumBytes ||
		size > static_cast<uint64_t>((numeric_limits<std::streamsize>::max)()))
	{
		status = "Valtan presentation artifact size is invalid: " + path.string();
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		status = "Valtan presentation artifact is missing: " + path.string();
		return false;
	}

	string staged(static_cast<size_t>(size), '\0');
	input.read(staged.data(), static_cast<std::streamsize>(staged.size()));

	// 판단 1. 파일의 실제 크기를 제한한 뒤 정확히 그 바이트 수를 읽었는지 확인한다. 읽는 동안 짧아진 파일은 완성된 소스 사본으로 넘기지 않는다.
	if (!input || input.gcount() != static_cast<std::streamsize>(staged.size()))
	{
		status = "Valtan presentation artifact read was incomplete: " + path.string();
		return false;
	}

	bytes = std::move(staged);

	return true;
}

// 대표 호출 위치 · Load_Receipt
static bool Hash_Bytes(const string_view bytes, GameplayDataRevision& revision)
{
	if (bytes.empty() || bytes.size() > static_cast<size_t>((numeric_limits<ULONG>::max)()))
	{
		return false;
	}

	BCRYPT_ALG_HANDLE algorithm = nullptr;
	BCRYPT_HASH_HANDLE hash = nullptr;
	DWORD objectBytes = 0u;
	DWORD hashBytes = 0u;
	DWORD written = 0u;
	vector<unsigned char> hashObject;
	bool succeeded = false;

	// 판단 1. 읽은 파일 바이트의 해시를 계산해 수령 정보의 지문과 대조할 값을 만든다.
	if (0 <= BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0u) &&
		0 <= BCryptGetProperty(
				 algorithm,
				 BCRYPT_OBJECT_LENGTH,
				 reinterpret_cast<PUCHAR>(&objectBytes),
				 sizeof(objectBytes),
				 &written,
				 0u) &&
		0 <= BCryptGetProperty(
				 algorithm,
				 BCRYPT_HASH_LENGTH,
				 reinterpret_cast<PUCHAR>(&hashBytes),
				 sizeof(hashBytes),
				 &written,
				 0u) &&
		hashBytes == revision.Bytes.size())
	{
		hashObject.resize(objectBytes);

		if (0 <= BCryptCreateHash(algorithm, &hash, hashObject.data(), objectBytes, nullptr, 0u, 0u) &&
			0 <= BCryptHashData(
					 hash,
					 reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),
					 static_cast<ULONG>(bytes.size()),
					 0u) &&
			0 <= BCryptFinishHash(hash, revision.Bytes.data(), hashBytes, 0u))
		{
			succeeded = revision.Is_Valid();
		}
	}

	if (nullptr != hash)
	{
		BCryptDestroyHash(hash);
	}

	if (nullptr != algorithm)
	{
		BCryptCloseAlgorithmProvider(algorithm, 0u);
	}

	return succeeded;
}

// 호출 위치 · Parse_Bootstrap (반환값을 header에 저장)
// 탭으로 구분한 수령 정보 한 행을 개별 필드로 나눈다.
static vector<string_view> Split_Tabs(const string& line)
{
	vector<string_view> fields;
	string_view remaining(line);

	for (;;)
	{
		const size_t split = remaining.find('\t');
		fields.push_back(remaining.substr(0u, split));

		if (string_view::npos == split)
		{
			break;
		}

		remaining.remove_prefix(split + 1u);
	}

	return fields;
}

// 호출 위치 · Load_Receipt
// 크기 제한을 확인하고 Gameplay.bootstrap에서 서버 gameplay revision과 연출 세대 정보를 읽는다.
static bool Parse_Bootstrap(
	const string& bytes, GameplayDataRevision& gameplayRevision, GameplayDataRevision& generationId, string& status)
{
	if (bytes.empty() || bytes.size() > LostArk::Shared::GAMEPLAY_BOOTSTRAP_MAX_BYTES)
	{
		status = "Gameplay.bootstrap byte size is outside the supported bound.";
		return false;
	}

	if (!Hash_Bytes(bytes, gameplayRevision))
	{
		status = "Gameplay.bootstrap SHA-256 could not be calculated.";
		return false;
	}

	istringstream input(bytes);
	string line;

	if (!std::getline(input, line))
	{
		status = "Gameplay.bootstrap is empty.";
		return false;
	}

	if (!line.empty() && '\r' == line.back())
	{
		line.pop_back();
	}

	const auto header = Split_Tabs(line);
	uint32_t version = 0u;
	uint32_t rowCount = 0u;
	const auto ParseUnsigned = [](const string_view text, uint32_t& value)
	{
		// 판단 1. text에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
		if (text.empty())
		{
			return false;
		}

		const auto result = std::from_chars(text.data(), text.data() + text.size(), value);

		return result.ec == std::errc{} && result.ptr == text.data() + text.size();
	};

	if (3u != header.size() || "LOSTARK_GAMEPLAY_BOOTSTRAP" != header[0] || !ParseUnsigned(header[1], version) ||
		!ParseUnsigned(header[2], rowCount))
	{
		status = "Gameplay.bootstrap header is invalid.";
		return false;
	}

	if (LostArk::Shared::GAMEPLAY_BOOTSTRAP_FORMAT_VERSION != version || 0u == rowCount ||
		rowCount > LostArk::Shared::GAMEPLAY_BOOTSTRAP_MAX_ROWS)
	{
		status = "Gameplay.bootstrap version or row count is invalid.";
		return false;
	}

	for (uint32_t index = 0u; index < rowCount; ++index)
	{
		if (!std::getline(input, line))
		{
			status = "Gameplay.bootstrap row set is truncated.";
			return false;
		}

		if (!line.empty() && '\r' == line.back())
		{
			line.pop_back();
		}

		const auto fields = Split_Tabs(line);

		if (!fields.empty() && "PATTERNPRESENTATIONGENERATION" == fields[0])
		{
			if (3u != fields.size() || "ENCOUNTER_VALTAN" != fields[1] || generationId.Is_Valid() ||
				!LostArk::Shared::Try_Parse_GameplayDataRevision(fields[2], generationId))
			{
				status = "Gameplay.bootstrap presentation generation row is invalid.";
				return false;
			}
		}
	}

	while (std::getline(input, line))
	{
		if (!line.empty() && '\r' == line.back())
		{
			line.pop_back();
		}

		if (!line.empty())
		{
			status = "Gameplay.bootstrap row count does not match its payload.";
			return false;
		}
	}

	if (!generationId.Is_Valid())
	{
		status = "Gameplay.bootstrap has no Valtan presentation generation.";
		return false;
	}

	return true;
}

// 대표 호출 위치 · Build_EffectClosure
// 연출 수령 문서의 필드를 문자열로 확인해 출력에 기록한다.
static bool Read_String(const DATA_JSON_VALUE& object, const char* field, string& value)
{
	const DATA_JSON_VALUE* found = object.Find(field);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 found의 JSON 형식을 먼저 확인한다.
	if (nullptr == found || !found->Is_String())
	{
		return false;
	}

	value = found->Get_String();

	return true;
}

// 대표 호출 위치 · Build_EffectV2Closure
// 연출 수령 문서의 수치 필드를 부호 없는 범위에서 검증해 읽는다.
static bool Read_Unsigned(const DATA_JSON_VALUE& object, const char* field, uint64_t& value)
{
	const DATA_JSON_VALUE* found = object.Find(field);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 found의 JSON 형식을 먼저 확인한다.
	if (nullptr == found || !found->Is_Number() || found->Was_FloatingPointToken() || found->Get_Number() < 0.0 ||
		found->Get_Number() > static_cast<double>((numeric_limits<uint64_t>::max)()))
	{
		return false;
	}

	value = static_cast<uint64_t>(found->Get_Number());

	return static_cast<double>(value) == found->Get_Number();
}

// 호출 위치 · Build_EffectV2Closure
// 수령 정보 JSON의 속성 집합이 해당 스키마와 정확히 일치하는지 확인한다.
static bool Has_ExactProperties(const DATA_JSON_VALUE& object, const initializer_list<string_view> properties)
{
	if (!object.Is_Object() || object.Get_Object().size() != properties.size())
	{
		return false;
	}

	return std::all_of(
		properties.begin(),
		properties.end(),
		[&object](const string_view property)
		{
			return nullptr != object.Find(property);
		});
}

// 호출 위치 · Build_EffectV2Relative
// V2 이펙트의 식별자가 에셋 조회에 사용할 stable ID 규칙을 지키는지 검사한다.
static bool Is_StableEffectV2Id(const string& id)
{
	return !id.empty() && id.size() <= 80u &&
		   std::all_of(
			   id.begin(),
			   id.end(),
			   [](const char value)
			   {
				   return ('A' <= value && value <= 'Z') || ('a' <= value && value <= 'z') ||
						  ('0' <= value && value <= '9') || '.' == value || '_' == value || '-' == value;
			   });
}

// 대표 호출 위치 · Build_EffectV2Closure (stableId에 child.strResourceId 전달)
// V2 에셋 식별자에서 저장소 루트 기준의 파일 경로를 구성한다.
static bool Build_EffectV2Relative(
	const string_view relativeRoot,
	const string& stableId,
	const string_view suffix,
	const string_view context,
	string& relative,
	string& status)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!Is_StableEffectV2Id(stableId))
	{
		status = string(context) + " is not a stable Effect V2 ID: " + stableId;
		return false;
	}

	relative = string(relativeRoot) + "/" + stableId + string(suffix);

	if (!Is_SafeRelativePath(relative))
	{
		status = string(context) + " produced an unsafe Effect V2 path: " + relative;
		return false;
	}

	return true;
}

// 호출 위치 · Build_EffectV2Closure
// V2 이펙트 문서를 읽어 JSON 값과 검증에 필요한 원본 바이트를 준비한다.
static bool Read_EffectV2Json(
	const std::filesystem::path& root,
	const string& relative,
	const string_view context,
	DATA_JSON_VALUE& document,
	string& status,
	string* const pSourceBytes = nullptr)
{
	if (!Is_SafeRelativePath(relative))
	{
		status = string(context) + " path is unsafe: " + relative;
		return false;
	}

	const std::filesystem::path physical = root / std::filesystem::path(relative);

	if (!Is_Descendant(root, physical))
	{
		status = string(context) + " escaped the repository root: " + relative;
		return false;
	}

	error_code error;
	const std::filesystem::file_status fileStatus = std::filesystem::symlink_status(physical, error);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (error || !std::filesystem::is_regular_file(fileStatus) || std::filesystem::is_symlink(fileStatus))
	{
		status = string(context) + " is missing or is not a regular file: " + relative;
		return false;
	}

	string bytes;

	// 판단 2. Client::CDataJson::Parse도 bytes를 사용하므로 먼저 Read_File의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_File(physical, bytes, status))
	{
		return false;
	}

	if (nullptr != pSourceBytes)
	{
		*pSourceBytes = bytes;
	}

	string parseError;

	if (!Client::CDataJson::Parse(bytes, document, parseError) || !document.Is_Object())
	{
		status = string(context) + " JSON parse failed: " + parseError;
		return false;
	}

	return true;
}

// row의 "effectId", "group", "clip", "stage" 필드를 읽는다.
static bool Read_EffectV2BindingIdentity(
	const DATA_JSON_VALUE& row,
	const size_t ordinal,
	set<tuple<string, string, string, string, uint64_t, string>>& identities,
	set<string>& leafIds,
	set<string>& groupIds,
	string& status)
{
	const string context = "BOSS_VALTAN Effect V2 bindings[" + std::to_string(ordinal) + "]";

	// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!row.Is_Object())
	{
		status = context + " is not an object.";
		return false;
	}

	const DATA_JSON_VALUE* effect = row.Find("effectId");
	const DATA_JSON_VALUE* group = row.Find("group");
	const bool hasEffect = nullptr != effect;
	const bool hasGroup = nullptr != group;

	if (hasEffect == hasGroup)
	{
		status = context + " must contain exactly one of effectId/group.";
		return false;
	}

	string effectId;
	string groupId;
	string ignoredRelative;

	if (hasEffect)
	{
		// 판단 2. Build_EffectV2Relative도 effectId를 사용하므로 먼저 Read_String의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!Read_String(row, "effectId", effectId))
		{
			status = context + ".effectId is invalid.";
			return false;
		}

		if (!Build_EffectV2Relative(
				EFFECT_V2_AUTHORED_ROOT,
				effectId,
				EFFECT_V2_DOCUMENT_SUFFIX,
				context + ".effectId",
				ignoredRelative,
				status))
		{
			return false;
		}

		leafIds.insert(effectId);
	}
	else
	{
		if (!Read_String(row, "group", groupId))
		{
			status = context + ".group is invalid.";
			return false;
		}

		if (!Build_EffectV2Relative(
				EFFECT_V2_GROUP_ROOT,
				groupId,
				EFFECT_V2_GROUP_SUFFIX,
				context + ".group",
				ignoredRelative,
				status))
		{
			return false;
		}

		groupIds.insert(groupId);
	}

	const DATA_JSON_VALUE* clip = row.Find("clip");
	const DATA_JSON_VALUE* stage = row.Find("stage");
	const bool hasClip = nullptr != clip;
	const bool hasStage = nullptr != stage;
	string clipId;
	string stageId;
	string bone;
	uint64_t startMs = 0u;

	if (hasClip == hasStage || (hasClip && (!Read_String(row, "clip", clipId) || clipId.empty())) ||
		(hasStage && (!Read_String(row, "stage", stageId) || stageId.empty())) ||
		!Read_Unsigned(row, "startMs", startMs) || startMs > 600000u || !Read_String(row, "bone", bone))
	{
		status = context + " has an invalid exact subject/clock/startMs/bone identity.";
		return false;
	}

	const auto identity = std::make_tuple(effectId, groupId, clipId, stageId, startMs, bone);

	// 판단 3. identities의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
	if (!identities.insert(identity).second)
	{
		status = context + " duplicates an earlier binding identity: " + (hasEffect ? effectId : groupId) + ".";
		return false;
	}

	return true;
}

// 호출 위치 · Load_Receipt
// V2 바인딩이 참조하는 이펙트·하위 자료를 따라가 수령 정보에 포함되어야 할 경로 집합을 만든다.
static bool Build_EffectV2Closure(const std::filesystem::path& root, set<string>& expected, string& status)
{
	DATA_JSON_VALUE bindings;
	string bindingBytes;

	if (!Read_EffectV2Json(
			root,
			string(EFFECT_V2_BINDINGS_RELATIVE),
			"BOSS_VALTAN Effect V2 bindings",
			bindings,
			status,
			&bindingBytes))
	{
		return false;
	}

	string schema;
	string archetypeId;
	uint64_t version = 0u;
	const DATA_JSON_VALUE* rows = bindings.Find("bindings");

	if (!Has_ExactProperties(bindings, {"schema", "formatVersion", "archetypeId", "bindings"}) ||
		!Read_String(bindings, "schema", schema) || "lostark.effect-v2-bindings" != schema ||
		!Read_Unsigned(bindings, "formatVersion", version) || 2u != version ||
		!Read_String(bindings, "archetypeId", archetypeId) || "BOSS_VALTAN" != archetypeId || nullptr == rows ||
		!rows->Is_Array() || rows->Get_Array().empty())
	{
		status = "BOSS_VALTAN Effect V2 binding header/rows are invalid.";
		return false;
	}

	vector<Client::EFFECT_V2_BINDING> parsedBindings;
	string parseError;

	if (!Client::CEffectV2Document::Parse_Bindings(bindingBytes, "BOSS_VALTAN", parsedBindings, parseError) ||
		parsedBindings.empty())
	{
		status = "BOSS_VALTAN Effect V2 bindings failed strict v2 admission: " + parseError;
		return false;
	}

	set<string> leafIds;
	set<string> groupIds;

	for (const Client::EFFECT_V2_BINDING& binding : parsedBindings)
	{
		// 판단 1. Client::EFFECT_V2_RESOURCE_KIND::LEAF 상태에 들어온 경우의 동작은 insert 호출로 처리한다.
		if (Client::EFFECT_V2_RESOURCE_KIND::LEAF == binding.eResourceKind)
		{
			leafIds.insert(binding.strResourceId);
		}
		else
		{
			groupIds.insert(binding.strResourceId);
		}
	}

	DATA_JSON_VALUE bossCatalog;

	// 판단 2. Has_ExactProperties도 bossCatalog를 사용하므로 먼저 Read_EffectV2Json의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_EffectV2Json(root, "Data/Actors/BossCatalog.json", "BossCatalog Effect V2 owners", bossCatalog, status))
	{
		return false;
	}

	string bossSchema;
	uint64_t bossVersion = 0u;
	const DATA_JSON_VALUE* bosses = bossCatalog.Find("bosses");
	const DATA_JSON_VALUE* materialOverrides = bossCatalog.Find("modelMaterialOverrides");

	/* ActorCatalog owns each material row; this closure reader admits its
	   optional catalog array without blocking the same boss's animation,
	   Effect and Sound lanes. Unknown root fields still fail closed. */
	const bool hasCatalogFields =
		nullptr == materialOverrides
			? Has_ExactProperties(bossCatalog, {"schema", "formatVersion", "bosses"})
			: Has_ExactProperties(bossCatalog, {"schema", "formatVersion", "bosses", "modelMaterialOverrides"});

	// 판단 3. bosses의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!hasCatalogFields ||
		(nullptr != materialOverrides &&
		 (!materialOverrides->Is_Array() || materialOverrides->Get_Array().size() > 128u)) ||
		!Read_String(bossCatalog, "schema", bossSchema) || "lostark.boss-catalog" != bossSchema ||
		!Read_Unsigned(bossCatalog, "formatVersion", bossVersion) || 8u != bossVersion || nullptr == bosses ||
		!bosses->Is_Array())
	{
		status = "BossCatalog Effect V2 owner header is invalid.";
		return false;
	}

	size_t valtanOwnerCount = 0u;

	for (const DATA_JSON_VALUE& boss : bosses->Get_Array())
	{
		string bossArchetypeId;

		if (!boss.Is_Object() || !Read_String(boss, "archetypeId", bossArchetypeId) || "BOSS_VALTAN" != bossArchetypeId)
		{
			continue;
		}

		++valtanOwnerCount;

		const DATA_JSON_VALUE* visuals = boss.Find("combatObjectVisuals");

		// 판단 4. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 visuals의 JSON 형식을 먼저 확인한다.
		if (nullptr == visuals || !visuals->Is_Array())
		{
			status = "BOSS_VALTAN combatObjectVisuals are invalid.";
			return false;
		}

		for (const DATA_JSON_VALUE& visual : visuals->Get_Array())
		{
			const DATA_JSON_VALUE* group = visual.Is_Object() ? visual.Find("effectV2Group") : nullptr;

			// 판단 5. group의 멤버 Is_Object에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
			if (nullptr == group)
			{
				continue;
			}

			const bool_t hasVisualHitMs = group->Is_Object() && nullptr != group->Find("visualHitMs");
			const bool_t hasServerHitId = group->Is_Object() && nullptr != group->Find("serverHitId");
			const bool_t hasHitSync = hasVisualHitMs && hasServerHitId;
			string groupId;
			string ignoredRelative;

			// 판단 5-1. 시각 타격·서버 타격 ID·동기화 설정은 함께 사용되는 필드다.
			// 그룹의 필드 조합과 리소스 경로가 유효할 때만 그룹 ID를 등록한다.
			if (hasVisualHitMs != hasServerHitId ||
				!(hasHitSync ? Has_ExactProperties(*group, {"groupId", "playbackRate", "visualHitMs", "serverHitId"})
							 : Has_ExactProperties(*group, {"groupId", "playbackRate"})) ||
				!Read_String(*group, "groupId", groupId) ||
				!Build_EffectV2Relative(
					EFFECT_V2_GROUP_ROOT,
					groupId,
					EFFECT_V2_GROUP_SUFFIX,
					"BossCatalog combat-object Effect V2 groupId",
					ignoredRelative,
					status))
			{
				return false;
			}

			groupIds.insert(groupId);
		}
	}

	if (1u != valtanOwnerCount)
	{
		status = "BossCatalog has no unique BOSS_VALTAN owner.";
		return false;
	}

	for (const string& leafId : leafIds)
	{
		if (groupIds.contains(leafId))
		{
			status = "BOSS_VALTAN Effect V2 IDs collide between a leaf and group: " + leafId;
			return false;
		}
	}

	for (const string& groupId : groupIds)
	{
		string relative;

		if (!Build_EffectV2Relative(
				EFFECT_V2_GROUP_ROOT,
				groupId,
				EFFECT_V2_GROUP_SUFFIX,
				"BOSS_VALTAN Effect V2 groupId",
				relative,
				status))
		{
			return false;
		}

		DATA_JSON_VALUE group;
		string groupBytes;

		if (!Read_EffectV2Json(root, relative, "BOSS_VALTAN Effect V2 group " + groupId, group, status, &groupBytes))
		{
			return false;
		}

		Client::EFFECT_V2_GROUP parsedGroup;

		if (!Client::CEffectV2Document::Parse_Group(groupBytes, parsedGroup, parseError) ||
			parsedGroup.strGroupId != groupId)
		{
			status = "BOSS_VALTAN Effect V2 group failed strict v2 admission: " + groupId + ": " + parseError;
			return false;
		}

		string loadedGroupId;
		string groupSchema;
		uint64_t groupVersion = 0u;
		const DATA_JSON_VALUE* children = group.Find("children");

		if (!Has_ExactProperties(group, {"schema", "formatVersion", "groupId", "durationMs", "children"}) ||
			!Read_String(group, "schema", groupSchema) || "lostark.effect-v2-group" != groupSchema ||
			!Read_Unsigned(group, "formatVersion", groupVersion) || 2u != groupVersion ||
			!Read_String(group, "groupId", loadedGroupId) || loadedGroupId != groupId || nullptr == children ||
			!children->Is_Array() || children->Get_Array().empty())
		{
			status = "BOSS_VALTAN Effect V2 group identity/children are invalid: " + groupId;
			return false;
		}

		// 판단 6. expected의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!expected.insert(relative).second)
		{
			status = "BOSS_VALTAN Effect V2 closure has a duplicate group path: " + relative;
			return false;
		}

		for (size_t ordinal = 0u; ordinal < parsedGroup.Children.size(); ++ordinal)
		{
			const string context =
				"BOSS_VALTAN Effect V2 group " + groupId + ".children[" + std::to_string(ordinal) + "]";
			const Client::EFFECT_V2_GROUP_CHILD& child = parsedGroup.Children[ordinal];
			string ignoredRelative;

			if (Client::EFFECT_V2_RESOURCE_KIND::GROUP == child.eResourceKind)
			{
				status =
					context + " references a nested group, which the current Valtan Effect V2 runtime does not admit.";
				return false;
			}

			if (!Build_EffectV2Relative(
					EFFECT_V2_AUTHORED_ROOT,
					child.strResourceId,
					EFFECT_V2_DOCUMENT_SUFFIX,
					context + ".resource.id",
					ignoredRelative,
					status))
			{
				return false;
			}

			if (child.strResourceId == groupId || groupIds.contains(child.strResourceId))
			{
				status = context + " refers to a group instead of an authored leaf: " + child.strResourceId;
				return false;
			}

			leafIds.insert(child.strResourceId);
		}
	}

	for (const string& effectId : leafIds)
	{
		string relative;

		if (!Build_EffectV2Relative(
				EFFECT_V2_AUTHORED_ROOT,
				effectId,
				EFFECT_V2_DOCUMENT_SUFFIX,
				"BOSS_VALTAN Effect V2 leaf effectId",
				relative,
				status))
		{
			return false;
		}

		DATA_JSON_VALUE leaf;

		if (!Read_EffectV2Json(root, relative, "BOSS_VALTAN Effect V2 leaf " + effectId, leaf, status))
		{
			return false;
		}

		string leafSchema;
		string loadedEffectId;
		uint64_t leafVersion = 0u;

		if (!Has_ExactProperties(
				leaf,
				{"schema", "formatVersion", "effectId", "effectType", "slots", "params", "parts"}) ||
			!Read_String(leaf, "schema", leafSchema) || "lostark.effect-v2" != leafSchema ||
			!Read_Unsigned(leaf, "formatVersion", leafVersion) || 1u != leafVersion ||
			!Read_String(leaf, "effectId", loadedEffectId) || loadedEffectId != effectId)
		{
			status = "BOSS_VALTAN Effect V2 leaf identity is invalid: " + effectId;
			return false;
		}

		if (!expected.insert(relative).second)
		{
			status = "BOSS_VALTAN Effect V2 closure has a duplicate leaf path: " + relative;
			return false;
		}
	}

	return !leafIds.empty();
}

// 같은 이펙트가 여러 큐에서 쓰여도 게시본 검증은 한 번만 한다.
// 서버와 비교할 때는 인덱스가 보관한 원문 경로·크기·해시를 사용한다.
using EFFECT_SOURCES = map<string, CLoading_EffectIndex::SOURCE>;

static bool Build_EffectClosure(const std::filesystem::path& root, EFFECT_SOURCES& sources, string& status)
{
	CLoading_EffectIndex index;
	const auto dataRoot = root / "Data";

	if (!Is_Descendant(root, dataRoot) || !index.Load(dataRoot, status))
	{
		if (status.empty())
		{
			status = "Valtan Effect index is outside the repository.";
		}

		return false;
	}

	string cueText;

	// 판단 1. CDataJson::Parse도 cueText를 사용하므로 먼저 Read_File의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_File(root / "Data/Animation/Authored/Valtan/Valtan.patterneffectcues.json", cueText, status))
	{
		return false;
	}

	DATA_JSON_VALUE cues;
	string parseError;

	if (!CDataJson::Parse(cueText, cues, parseError) || !cues.Is_Object())
	{
		status = "Valtan Effect cue JSON parse failed: " + parseError;
		return false;
	}

	const auto* cueRows = cues.Find("cues");

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 cueRows의 JSON 형식을 먼저 확인한다.
	if (!cueRows || !cueRows->Is_Array() || cueRows->Get_Array().empty())
	{
		status = "Valtan Effect cues are unavailable.";
		return false;
	}

	sources.emplace("Data/Effects/EffectCatalog.json", index.Get_CatalogSource());

	for (const auto& cue : cueRows->Get_Array())
	{
		string id;

		if (!cue.Is_Object() || !Read_String(cue, "effectAssetId", id))
		{
			status = "Pattern Effect cue has no stable Effect ID.";
			return false;
		}

		const auto found = index.Get_Entries().find(id);

		if (found == index.Get_Entries().end())
		{
			status = "Pattern Effect cue is absent from the product index: " + id;
			return false;
		}

		const auto& entry = found->second;
		const string logical = "Data/" + entry.strAuthoredPath;

		if (sources.contains(logical))
		{
			continue;
		}

		const auto binary = CLoading_EffectIndex::Get_BinaryPath(dataRoot / entry.strResolvedPath);

		if (!Is_Descendant(dataRoot / "Effects/Authored", binary))
		{
			status = "Valtan Effect product escaped its content directory: " + id;
			return false;
		}

		if (!CEffectRuntimeBinary::Verify(binary, entry.Source.Hash, status))
		{
			return false;
		}

		sources.emplace(logical, entry.Source);
	}

	return true;
}

// 대표 호출 위치 · CValtanPresentationGenerationReadAdmission::Validate_StillCurrent (root에 m_pState->RepositoryRoot 전달)
// 수령 문서를 읽고 세대 식별자와 기록된 산출물 정보를 검증한다.
static bool Load_Receipt(
	const std::filesystem::path& root, VALTAN_PRESENTATION_GENERATION_RECEIPT& receipt, string& status)
{
	string bootstrapBytes;

	// 판단 1. Parse_Bootstrap도 bootstrapBytes를 사용하므로 먼저 Read_File의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_File(
			root / "Server/Bin/DataFiles/Gameplay/Gameplay.bootstrap",
			bootstrapBytes,
			status,
			LostArk::Shared::GAMEPLAY_BOOTSTRAP_MAX_BYTES))
	{
		return false;
	}

	GameplayDataRevision gameplayRevision{};
	GameplayDataRevision generationId{};

	if (!Parse_Bootstrap(bootstrapBytes, gameplayRevision, generationId, status))
	{
		return false;
	}

	map<string, string> expected = FIXED_ARTIFACTS;

	// Optional product-only authored clips join the same animation closure.
	// Source bone drafts are never admitted as a published boss artifact.
	error_code boneError;
	const string bonePath = "Data/Valtan/Published/Valtan.boneclips.json";

	if (std::filesystem::is_regular_file(root / bonePath, boneError))
	{
		expected.emplace(bonePath, "ANIMATION");
	}
	else if (boneError && boneError != std::errc::no_such_file_or_directory)
	{
		status = "Cannot inspect published Valtan bone clips";
		return false;
	}

	set<string> expectedPaths;

	for (const auto& [path, lane] : expected)
	{
		expectedPaths.insert(path);
	}

	EFFECT_SOURCES effectSources;

	if (!Build_EffectClosure(root, effectSources, status) || !Build_EffectV2Closure(root, expectedPaths, status))
	{
		return false;
	}

	for (const auto& [logical, source] : effectSources)
	{
		expectedPaths.insert(logical);
	}

	for (const string& path : expectedPaths)
	{
		if (!expected.contains(path))
		{
			expected.emplace(path, "EFFECT");
		}
	}

	/* Local authoring consumes the current typed physical closure directly.
	   The packaged generation manifest is a build receipt and may legitimately
	   lag behind source edits; using its bytes, hashes, or inventory as a Lobby
	   admission gate made normal authoring disconnect the user. */
	vector<VALTAN_PRESENTATION_GENERATION_ARTIFACT_RECEIPT> rows;
	rows.reserve(expected.size());

	for (const auto& [path, lane] : expected)
	{
		if (!Is_SafeRelativePath(path) || lane.empty())
		{
			status = "Valtan presentation source inventory is invalid.";
			return false;
		}

		const auto effect = effectSources.find(path);

		// 판단 2. effect가 effectSources의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (effect != effectSources.end())
		{
			const auto& source = effect->second;
			rows.push_back({path, lane, GameplayDataRevision{source.Hash}, source.iBytes});
			continue;
		}

		const auto physical = root / std::filesystem::path(path);

		if (!Is_Descendant(root, physical))
		{
			status = "Valtan presentation generation artifact escaped the repository root.";
			return false;
		}

		string physicalBytes;
		GameplayDataRevision physicalRevision{};

		if (!Read_File(physical, physicalBytes, status))
		{
			return false;
		}

		if (physicalBytes.empty() || physicalBytes.size() > MAX_ARTIFACT_BYTES)
		{
			status = "Valtan presentation source is empty or too large: " + path;
			return false;
		}

		if (!Hash_Bytes(physicalBytes, physicalRevision))
		{
			status = "Valtan presentation artifact SHA-256 could not be calculated: " + path;
			return false;
		}

		rows.push_back({path, lane, physicalRevision, static_cast<uint64_t>(physicalBytes.size())});
	}

	std::sort(
		rows.begin(),
		rows.end(),
		[](const auto& left, const auto& right)
		{
			return std::tie(left.strRelativePath, left.strLane) < std::tie(right.strRelativePath, right.strLane);
		});
	receipt.ServerGameplayRevision = gameplayRevision;
	receipt.PresentationGenerationId = generationId;
	receipt.Artifacts = std::move(rows);

	return true;
}
NS_END

// 패키지 기준본을 읽도록 승인된 동안 저장소 경로, 정본 읽기 권한 객체와 이번 연출 세대의 확인 기록을 함께 유지한다.
struct Client::CValtanPresentationGenerationReadAdmission::STATE final
{
	std::filesystem::path RepositoryRoot;
	unique_ptr<CValtanCanonicalProductReadAdmission> CanonicalAdmission;
	VALTAN_PRESENTATION_GENERATION_RECEIPT Receipt;
};

// 서버 gameplay revision·연출 세대·산출물 목록이 유효한 수령 정보인지 검사한다.
bool Client::VALTAN_PRESENTATION_GENERATION_RECEIPT::Is_Valid() const
{
	if (!ServerGameplayRevision.Is_Valid() || !PresentationGenerationId.Is_Valid() || Artifacts.empty())
	{
		return false;
	}

	set<string> paths;

	// 판단 1. Artifacts의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& artifact : Artifacts)
	{
		// 판단 1-1. paths의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!artifact.Revision.Is_Valid() || artifact.strLane.empty() || 0u == artifact.iBytes ||
			!paths.insert(artifact.strRelativePath).second)
		{
			return false;
		}
	}

	return true;
}

NS_BEGIN(Client)

// 설치 기준 세대를 확보하는 작업의 상세 진단을 상태 문자열로 변환해 호출자에게 전달한다.
bool CValtanPresentationGenerationReadAdmission::Acquire_PackagedBaseline(
	VALTAN_PRESENTATION_GENERATION_RECEIPT& OutReceipt, string& strOutStatus)
{
	VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;
	const bool_t bAcquired = Acquire_PackagedBaseline(OutReceipt, Diagnostic);
	strOutStatus = std::move(Diagnostic.strStatus);

	return bAcquired;
}

NS_END
NS_BEGIN(Client)

bool CValtanPresentationGenerationReadAdmission::Acquire_PackagedBaseline(
	VALTAN_PRESENTATION_GENERATION_RECEIPT& OutReceipt, VALTAN_CANONICAL_READ_DIAGNOSTIC& OutDiagnostic)
{
	return Acquire_PackagedBaselineFromRoot(CProjectDataRoot::Get().parent_path(), OutReceipt, OutDiagnostic);
}

// 지정 저장소 루트의 설치 기준 세대를 확보하고 상세 진단을 문자열로 전달하는 오버로드다.
bool CValtanPresentationGenerationReadAdmission::Acquire_PackagedBaselineFromRoot(
	const std::filesystem::path& RepositoryRoot,
	VALTAN_PRESENTATION_GENERATION_RECEIPT& OutReceipt,
	string& strOutStatus)
{
	VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;
	const bool_t bAcquired = Acquire_PackagedBaselineFromRoot(RepositoryRoot, OutReceipt, Diagnostic);
	strOutStatus = std::move(Diagnostic.strStatus);

	return bAcquired;
}

// 지정 루트의 기준 수령 자료와 실제 파일을 검사해 확보한 세대 또는 구조화된 실패 이유를 출력한다.
bool CValtanPresentationGenerationReadAdmission::Acquire_PackagedBaselineFromRoot(
	const std::filesystem::path& RepositoryRoot,
	VALTAN_PRESENTATION_GENERATION_RECEIPT& OutReceipt,
	VALTAN_CANONICAL_READ_DIAGNOSTIC& OutDiagnostic)
{
	OutDiagnostic.Clear();

	if (nullptr != m_pState)
	{
		OutDiagnostic.eFailure = VALTAN_CANONICAL_READ_FAILURE_KIND::ADMISSION_STATE_INVALID;
		OutDiagnostic.strStatus = "Valtan presentation generation admission is already held.";
		return false;
	}

	auto staged = std::make_unique<STATE>();
	staged->RepositoryRoot = RepositoryRoot;
	staged->CanonicalAdmission = std::make_unique<CValtanCanonicalProductReadAdmission>();

	// 판단 1. Load_Receipt도 OutDiagnostic를 사용하므로 먼저 Acquire의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (nullptr == staged->CanonicalAdmission || !staged->CanonicalAdmission->Acquire(OutDiagnostic))
	{
		if (nullptr == staged->CanonicalAdmission)
		{
			OutDiagnostic.eFailure = VALTAN_CANONICAL_READ_FAILURE_KIND::ADMISSION_IO;
			OutDiagnostic.strStatus = "Valtan canonical presentation admission allocation failed.";
		}

		return false;
	}

	if (!Load_Receipt(RepositoryRoot, staged->Receipt, OutDiagnostic.strStatus))
	{
		OutDiagnostic.eFailure = VALTAN_CANONICAL_READ_FAILURE_KIND::PRODUCT_INVALID;
		return false;
	}

	if (!staged->Receipt.Is_Valid())
	{
		OutDiagnostic.eFailure = VALTAN_CANONICAL_READ_FAILURE_KIND::PRODUCT_INVALID;
		OutDiagnostic.strStatus = "Valtan presentation source receipt is incomplete.";
		return false;
	}

	const auto receipt = staged->Receipt;

	m_pState = std::move(staged);
	OutReceipt = receipt;
	OutDiagnostic.Clear();
	OutDiagnostic.strStatus = "Admitted the current validated Valtan presentation sources.";

	return true;
}

NS_END

// CValtanPresentationGenerationReadAdmission의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
Client::CValtanPresentationGenerationReadAdmission::CValtanPresentationGenerationReadAdmission() = default;

Client::CValtanPresentationGenerationReadAdmission::~CValtanPresentationGenerationReadAdmission() = default;

NS_BEGIN(Client)
// 직접 호출 · CNetworkManager::Is_CurrentPresentationBaselineIntact(NetworkManager_Revision.cpp)
// 현재 발탄 정본의 읽기 수령 정보를 확보해 이후 작업이 같은 세대를 사용하는지 확인할 기준을 만든다.
bool CValtanPresentationGenerationReadAdmission::Acquire_Receipt(
	const GameplayDataRevision& ExpectedServerRevision,
	const VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
	string& strOutStatus)
{
	return Acquire_ReceiptFromRoot(
		CProjectDataRoot::Get().parent_path(),
		ExpectedServerRevision,
		ExpectedReceipt,
		strOutStatus);
}

// 현재 프로젝트 데이터 루트의 경로와 기대 리비전·확인 기록을 정확 일치 읽기 경로에 넘긴다.
// 검증 코드 호출 위치 · Run_ValtanPresentationGenerationAdmissionContractTests(ValtanPresentationGenerationAdmissionContractTests.cpp).
bool CValtanPresentationGenerationReadAdmission::Acquire_ExactReceipt(
	const GameplayDataRevision& ExpectedServerRevision,
	const VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
	string& strOutStatus)
{
	return Acquire_ExactReceiptFromRoot(
		CProjectDataRoot::Get().parent_path(),
		ExpectedServerRevision,
		ExpectedReceipt,
		strOutStatus);
}

// 호출 위치 · CValtanPresentationGenerationReadAdmission::Acquire_Receipt
// 지정 루트에서 발탄 정본 자료를 대조해 일관된 읽기 세대의 수령 정보를 확보한다.
bool CValtanPresentationGenerationReadAdmission::Acquire_ReceiptFromRoot(
	const std::filesystem::path& RepositoryRoot,
	const GameplayDataRevision& ExpectedServerRevision,
	const VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
	string& strOutStatus)
{
	if (!ExpectedServerRevision.Is_Valid())
	{
		strOutStatus = "Expected Server gameplay revision is invalid.";
		return false;
	}

	(void)ExpectedReceipt;
	VALTAN_PRESENTATION_GENERATION_RECEIPT physical;

	if (!Acquire_PackagedBaselineFromRoot(RepositoryRoot, physical, strOutStatus))
	{
		return false;
	}

	/* The caller pins only the authoritative Server gameplay revision. The
	   presentation receipt supplied at world entry is historical context, not an
	   identity gate for ordinary typed local authoring files. Keep the current
	   validated physical closure held by this admission so Validate_StillCurrent
	   can still reject a concurrent write before the caller commits its caches. */
	physical.ServerGameplayRevision = ExpectedServerRevision;
	m_pState->Receipt = physical;
	strOutStatus = "Admitted the current validated Valtan presentation files.";

	return true;
}

// 호출 위치 · CValtanPresentationGenerationReadAdmission::Acquire_ExactReceipt
bool CValtanPresentationGenerationReadAdmission::Acquire_ExactReceiptFromRoot(
	const std::filesystem::path& RepositoryRoot,
	const GameplayDataRevision& ExpectedServerRevision,
	const VALTAN_PRESENTATION_GENERATION_RECEIPT& ExpectedReceipt,
	string& strOutStatus)
{
	if (!ExpectedServerRevision.Is_Valid() || !ExpectedReceipt.Is_Valid() ||
		ExpectedReceipt.ServerGameplayRevision != ExpectedServerRevision)
	{
		strOutStatus = "Prepared Valtan presentation receipt or Server revision is invalid.";
		return false;
	}

	VALTAN_PRESENTATION_GENERATION_RECEIPT physical;

	if (!Acquire_PackagedBaselineFromRoot(RepositoryRoot, physical, strOutStatus))
	{
		return false;
	}

	physical.ServerGameplayRevision = ExpectedServerRevision;

	// 판단 1. 기대하는 정확한 수령 정보와 현재 원본·게시 세대의 일치를 검사해 같은 세대만 승인한다.
	if (physical != ExpectedReceipt)
	{
		m_pState.reset();
		strOutStatus = "Saved Valtan presentation files changed after this Server generation was prepared.";
		return false;
	}

	m_pState->Receipt = physical;
	strOutStatus = "Admitted the exact saved Valtan presentation generation prepared for the Server revision.";

	return true;
}

// 앞서 확보한 수령 정보가 계속 유효한지 재검사하고 진단을 상태 문자열로 전달한다.
bool CValtanPresentationGenerationReadAdmission::Validate_StillCurrent(string& strOutStatus) const
{
	VALTAN_CANONICAL_READ_DIAGNOSTIC Diagnostic;
	const bool_t bCurrent = Validate_StillCurrent(Diagnostic);
	strOutStatus = std::move(Diagnostic.strStatus);

	return bCurrent;
}

// 앞서 확보한 세대와 현재 정본을 대조하고 변경·충돌 여부를 구조화된 진단으로 출력한다.
bool CValtanPresentationGenerationReadAdmission::Validate_StillCurrent(
	VALTAN_CANONICAL_READ_DIAGNOSTIC& OutDiagnostic) const
{
	OutDiagnostic.Clear();

	// 판단 1. m_pState의 멤버 CanonicalAdmission에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pState || nullptr == m_pState->CanonicalAdmission)
	{
		OutDiagnostic.eFailure = VALTAN_CANONICAL_READ_FAILURE_KIND::ADMISSION_STATE_INVALID;
		OutDiagnostic.strStatus = "Valtan presentation generation admission is not held.";
		return false;
	}

	// 판단 2. Load_Receipt도 OutDiagnostic를 사용하므로 먼저 Validate_StillCurrent의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!m_pState->CanonicalAdmission->Validate_StillCurrent(OutDiagnostic))
	{
		return false;
	}

	VALTAN_PRESENTATION_GENERATION_RECEIPT physical;

	if (!Load_Receipt(m_pState->RepositoryRoot, physical, OutDiagnostic.strStatus))
	{
		OutDiagnostic.eFailure = VALTAN_CANONICAL_READ_FAILURE_KIND::PRODUCT_INVALID;
		return false;
	}

	physical.ServerGameplayRevision = m_pState->Receipt.ServerGameplayRevision;

	if (physical != m_pState->Receipt)
	{
		OutDiagnostic.eFailure = VALTAN_CANONICAL_READ_FAILURE_KIND::GENERATION_CHANGED;
		OutDiagnostic.strStatus = "Valtan presentation generation changed during typed cache staging.";
		return false;
	}

	OutDiagnostic.Clear();
	OutDiagnostic.strStatus = "Valtan presentation sources remained unchanged through commit.";

	return true;
}

// 살아 있는 읽기 승인 상태가 보관한 현재 수령 정보를 출력으로 복사한다.
bool CValtanPresentationGenerationReadAdmission::Try_Get_CurrentReceipt(
	VALTAN_PRESENTATION_GENERATION_RECEIPT& OutReceipt) const
{
	// 판단 1. m_pState의 멤버 Receipt에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == m_pState || !m_pState->Receipt.Is_Valid())
	{
		return false;
	}

	OutReceipt = m_pState->Receipt;

	return true;
}

// 연출 세대를 읽을 권한 상태 객체를 보유하고 있는지 확인한다.
bool CValtanPresentationGenerationReadAdmission::Is_Acquired() const
{
	return nullptr != m_pState;
}
NS_END
