#include "ActorCatalog.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"
#include "Network/PacketMessages.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include "SourceCharacterMaterialParameters.h"
#include "Loading_MapCatalog.h"
#include "BinaryAsset/ModelDecoderRegistry.h"
#include <cctype>

static vector<CHARACTER_ACTOR_ENTRY> g_Characters;
static vector<BOSS_ACTOR_ENTRY> g_Bosses;
using ModelMaterials = map<string, vector<Engine::MODEL_MATERIAL_OVERRIDE>, std::less<>>;
static ModelMaterials g_BossModelMaterials;
static ModelMaterials g_EquipmentModelMaterials;
static vector<NPC_ACTOR_ENTRY> g_Npcs;
static ModelMaterials g_NpcModelMaterials;
static vector<MONSTER_ACTOR_ENTRY> g_Monsters;
static vector<VEHICLE_ACTOR_ENTRY> g_Vehicles;
static ModelMaterials g_VehicleModelMaterials;
static string g_Status = "Actor catalog is not initialized.";
static bool_t g_isInitialized = false;

// 호출 위치 · ReadDocument
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
static bool_t ReadText(const std::filesystem::path& path, string& outText)
{
	ifstream input(path, std::ios::binary);

	if (!input.is_open())
	{
		return false;
	}

	outText.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());

	return input.good() || input.eof();
}

// 호출 위치 · CActorCatalog::Initialize
// text를 JSON 값 outRoot으로 해석한다. 해석 오류는 error에 전달한다.
static bool_t ReadDocument(const std::filesystem::path& relativePath, DATA_JSON_VALUE& outRoot)
{
	const std::filesystem::path path = CProjectDataRoot::Resolve(relativePath);
	string text;
	string error;

	return !path.empty() && ReadText(path, text) && CDataJson::Parse(text, outRoot, error) && outRoot.Is_Object();
}

// 대표 호출 위치 · Parse_Npcs
// JSON 항목에서 문자열 값을 읽어 outValue에 기록한다.
static bool_t ReadRequiredString(const DATA_JSON_VALUE& object, const char_t* pName, string& outValue)
{
	const DATA_JSON_VALUE* pValue = object.Find(pName);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
	if (nullptr == pValue || !pValue->Is_String() || pValue->Get_String().empty())
	{
		return false;
	}

	outValue = pValue->Get_String();

	return true;
}

// 대표 호출 위치 · ParseBosses
// JSON 항목에서 숫자 값을 읽어 outValue에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool_t Read_RequiredNumber(const DATA_JSON_VALUE& object, const char_t* pName, f32_t& outValue)
{
	const DATA_JSON_VALUE* pValue = object.Find(pName);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
	if (nullptr == pValue || !pValue->Is_Number() || !std::isfinite(pValue->Get_Number()))
	{
		return false;
	}

	outValue = static_cast<f32_t>(pValue->Get_Number());

	return true;
}

// 호출 위치 · ParseBosses
// object의 "worldScale" 필드를 읽는다. 해석된 값은 outScale에 기록한다.
static bool_t Read_CombatVisualWorldScale(const DATA_JSON_VALUE& object, float3_t& outScale)
{
	const DATA_JSON_VALUE* scale = object.Find("worldScale");

	// 판단 1. scale의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == scale)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 scale의 JSON 형식을 먼저 확인한다.
	if (!scale->Is_Array() || scale->Get_Array().size() != 3u)
	{
		return false;
	}

	f32_t components[3]{};

	for (size_t index = 0u; index < 3u; ++index)
	{
		const DATA_JSON_VALUE& component = scale->Get_Array()[index];

		if (!component.Is_Number() || !std::isfinite(component.Get_Number()) || component.Get_Number() <= 0.0 ||
			component.Get_Number() > 100.0)
		{
			return false;
		}

		components[index] = static_cast<f32_t>(component.Get_Number());

		if (components[index] <= 0.f)
		{
			return false;
		}
	}

	outScale = float3_t(components[0], components[1], components[2]);

	return true;
}

// 대표 호출 위치 · ParseBosses
// pValue가 null인 경우 또는 pValue가 JSON 숫자가 아닌 경우 false를 반환한다. pName로 지정한 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 outValue에 기록한다.
static bool_t Read_RequiredU32(const DATA_JSON_VALUE& object, const char_t* pName, uint32_t& outValue)
{
	const DATA_JSON_VALUE* pValue = object.Find(pName);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
	if (nullptr == pValue || !pValue->Is_Number())
	{
		return false;
	}

	const double value = pValue->Get_Number();

	// 판단 2. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(value) || value < 0.0 || value > static_cast<double>((numeric_limits<uint32_t>::max)()) ||
		std::floor(value) != value)
	{
		return false;
	}

	outValue = static_cast<uint32_t>(value);

	return true;
}

// 대표 호출 위치 · ParseBosses
// value가 비어 있는 경우 또는 value.size() 값이 64u 초과인 경우 false를 반환한다.
static bool_t IsStableId(const string& value)
{
	// 판단 1. value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
	if (value.empty() || value.size() > 64u)
	{
		return false;
	}

	return std::all_of(
		value.begin(),
		value.end(),
		[](const unsigned char character)
		{
			return 0 != std::isalnum(character) || character == '_' || character == '-' || character == '.';
		});
}

// Same shape as the Effect source validator's stable Effect ID.
// 대표 호출 위치 · ParseVehicleSkillCues
static bool_t Is_EffectAssetId(const string& value)
{
	// 판단 1. value의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
	if (value.empty() || value.size() > 128u || 0 == std::isalnum(static_cast<unsigned char>(value.front())))
	{
		return false;
	}

	return std::all_of(
		value.begin(),
		value.end(),
		[](const unsigned char character)
		{
			return (0 != std::isdigit(character) || (character >= 'a' && character <= 'z')) || character == '_' ||
				   character == '-' || character == '.';
		});
}

// 대표 호출 위치 · Parse_Npcs
static bool_t Is_ResourceId(const string& value)
{
	// 판단 1. part가 L".."이면 false로 대응한다.
	if (!value.starts_with("Character/") || !std::filesystem::path(value).is_relative())
	{
		return false;
	}

	for (const auto& part : std::filesystem::path(value))
	{
		if (part == L"..")
		{
			return false;
		}
	}

	return std::filesystem::path(value).extension() == L".wmodel";
}

// 대표 호출 위치 · ParseModelMaterialOverrides
// 입력 value를 CRuntimeAssetRoot::Resolve에 전달한다.
static bool_t Is_ModelResourceId(const string& value)
{
	return !value.empty() && value.find(':') == string::npos && !CRuntimeAssetRoot::Resolve(value).empty() &&
		   std::filesystem::path(value).extension() == L".wmodel";
}

/* A cutin flipbook's "UI/..." Resources-relative frame prefix (the _NNN.dds
	suffix is appended by the consumer, so no extension here). */
// 호출 위치 · Parse_Npcs
static bool_t Is_UiFramePrefix(const string& value)
{
	// 판단 1. part가 L".."이면 false로 대응한다.
	if (!value.starts_with("UI/") || !std::filesystem::path(value).is_relative())
	{
		return false;
	}

	for (const auto& part : std::filesystem::path(value))
	{
		if (part == L"..")
		{
			return false;
		}
	}

	return std::filesystem::path(value).extension().empty();
}

// 대표 호출 위치 · Parse_Vehicles
static CHARACTER_CLASS_ID ParseClass(const string& value)
{

	// 판단 1. value가 "LANCE_MASTER"이면 CHARACTER_CLASS_ID::LANCE_MASTER로 대응한다.
	if (value == "LANCE_MASTER")
	{
		return CHARACTER_CLASS_ID::LANCE_MASTER;
	}

	if (value == "GUNSLINGER")
	{
		return CHARACTER_CLASS_ID::GUNSLINGER;
	}

	if (value == "SLAYER")
	{
		return CHARACTER_CLASS_ID::SLAYER;
	}

	if (value == "ARTIST")
	{
		return CHARACTER_CLASS_ID::ARTIST;
	}

	if (value == "DESTROYER")
	{
		return CHARACTER_CLASS_ID::DESTROYER;
	}

	if (value == "DIMENSIONMASTER")
	{
		return CHARACTER_CLASS_ID::DIMENSIONMASTER;
	}

	if (value == "WARLORD")
	{
		return CHARACTER_CLASS_ID::WARLORD;
	}

	if (value == "GUARDIANKNIGHT")
	{
		return CHARACTER_CLASS_ID::GUARDIANKNIGHT;
	}

	return CHARACTER_CLASS_ID::END;
}

// 대표 호출 위치 · Parse_Npcs
// row에서 "modelMaterialOverrides" 필드를 찾아 해당 값으로 저작 문서를 구성한다.
static bool_t ParseModelMaterialOverrides(
	const DATA_JSON_VALUE& row,
	ModelMaterials& replacements,
	CHARACTER_ACTOR_ENTRY* character = nullptr,
	vector<CHARACTER_MATERIAL_PARAMETERS>* retainedParameters = nullptr,
	const size_t maximumRows = 128u)
{
	const auto* definitions = row.Find("modelMaterialOverrides");

	// 판단 1. definitions의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!definitions)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 definitions의 JSON 형식을 먼저 확인한다.
	if (!definitions->Is_Array() || definitions->Get_Array().size() > maximumRows)
	{
		return false;
	}

	set<pair<string, string>> names;

	// 같은 재질 목록에서 반복되는 텍스처 경로만 재사용한다. 색 공간과 슬롯은 각 행에서 검사한다.
	map<string, std::filesystem::path> texturePaths;

	// 판단 3. definitions->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& definition : definitions->Get_Array())
	{
		string asset, family, sourceIdentity;
		Engine::MODEL_MATERIAL_OVERRIDE replacement;

		// 판단 3-1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 definition의 JSON 형식을 먼저 확인한다.
		if (!definition.Is_Object() || !ReadRequiredString(definition, "modelAssetId", asset) ||
			!Is_ModelResourceId(asset) || !ReadRequiredString(definition, "materialName", replacement.materialName) ||
			!ReadRequiredString(definition, "family", family) ||
			!ReadRequiredString(definition, "sourceMaterial", sourceIdentity) ||
			!names.emplace(asset, replacement.materialName).second)
		{
			return false;
		}

		if (character && asset != character->bodyModel &&
			std::find(character->equipmentModels.begin(), character->equipmentModels.end(), asset) ==
				character->equipmentModels.end() &&
			std::find(character->weaponModels.begin(), character->weaponModels.end(), asset) ==
				character->weaponModels.end())
		{
			return false;
		}

		if (definition.Find("textureColorSpace"))
		{
			// Static actor props carry the map surface schema under their model ID.
			// Reuse its validator and immutable CMaterial input; no second renderer.
			if (character)
			{
				return false;
			}

			auto fields = definition.Get_Object();
			fields.erase("modelAssetId");
			fields["assetId"] = DATA_JSON_VALUE::String(asset);
			string status;

			if (!CMapAssetCatalog::Parse_ModelSurface(DATA_JSON_VALUE::Object(std::move(fields)), replacement, status))
			{
				g_Status = "Actor model surface " + asset + ": " + status;
				return false;
			}

			replacements[asset].push_back(std::move(replacement));
			continue;
		}

		const auto* parameters = definition.Find("parameters");
		const auto* textures = definition.Find("textures");

		/* The values are kept as well as packed: the creation screen moves named ones
            (skin colour and gloss, the make-up colours, the decal placement) and has to
            re-pack the whole row from them. See CHARACTER_MATERIAL_PARAMETERS. */
		SourceCharacterMaterial::PARAMETER_VALUES values;

		if (!parameters || !textures || !textures->Is_Array() || !SourceCharacterMaterial::Read(*parameters, values) ||
			!SourceCharacterMaterial::Configure(family, values, replacement.surface.sourceCharacter))
		{
			return false;
		}

		replacement.surface.family = Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER;

		const uint32_t required =
			replacement.surface.sourceCharacter.baseTextureMask | replacement.surface.sourceCharacter.lightTextureMask;
		uint32_t supplied = 0u;

		// 판단 3-2. textures->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const auto& texture : textures->Get_Array())
		{
			uint32_t index = 0u;
			string assetId, colorSpace;

			// 판단 3-2-1. texturePaths.try_emplace도 assetId를 사용하므로 먼저 ReadRequiredString의 결과를 확인한다. 이 경우에는 false를
			// 반환한다.
			if (!texture.Is_Object() || !Read_RequiredU32(texture, "expressionIndex", index) ||
				index >= Engine::SOURCE_CHARACTER_TEXTURE_COUNT || (supplied & (1u << index)) != 0u ||
				(required & (1u << index)) == 0u || !ReadRequiredString(texture, "assetId", assetId) ||
				!ReadRequiredString(texture, "colorSpace", colorSpace) ||
				(colorSpace != "srgb" && colorSpace != "linear") || (character && !assetId.starts_with("Character/")) ||
				assetId.find(':') != string::npos)
			{
				return false;
			}

			auto [path, inserted] = texturePaths.try_emplace(assetId);

			if (inserted)
			{
				path->second = CRuntimeAssetRoot::Resolve(assetId);

				// 판단 3-2-2. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
				if (path->second.empty())
				{
					return false;
				}
			}

			replacement.sourceCharacterTextures[index].path = path->second;
			replacement.sourceCharacterTextures[index].srgb = colorSpace == "srgb";
			supplied |= 1u << index;
		}

		if (supplied != required)
		{
			return false;
		}

		if (character)
		{
			character->modelMaterialParameters[asset].push_back(
				CHARACTER_MATERIAL_PARAMETERS{replacement.materialName, family, std::move(values)});
		}

		if (retainedParameters)
		{
			retainedParameters->push_back(
				CHARACTER_MATERIAL_PARAMETERS{replacement.materialName, family, std::move(values)});
		}

		replacements[asset].push_back(std::move(replacement));
	}

	return true;
}

// 호출 위치 · CActorCatalog::Initialize
// root의 "schema", "formatVersion", "characters" 필드를 읽는다.
static bool_t Parse_Characters(const DATA_JSON_VALUE& root)
{
	const DATA_JSON_VALUE* pSchema = root.Find("schema");
	const DATA_JSON_VALUE* pVersion = root.Find("formatVersion");
	const DATA_JSON_VALUE* pEntries = root.Find("characters");

	// 판단 1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != "lostark.character-catalog" ||
		nullptr == pVersion || !pVersion->Is_Number() || pVersion->Get_Number() != 4.0 || nullptr == pEntries ||
		!pEntries->Is_Array())
	{
		return false;
	}

	set<string> archetypes;
	set<CHARACTER_CLASS_ID> classes;
	vector<CHARACTER_ACTOR_ENTRY> staged;

	// 판단 2. pEntries->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : pEntries->Get_Array())
	{
		// 판단 2-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!value.Is_Object())
		{
			return false;
		}

		CHARACTER_ACTOR_ENTRY entry;
		string networkClassId;

		// 판단 2-2. ParseClass도 networkClassId를 사용하므로 먼저 ReadRequiredString의 결과를 확인한다. 이 경우에는 false를 반환한다.
		if (!ReadRequiredString(value, "archetypeId", entry.archetypeId) ||
			!ReadRequiredString(value, "networkClassId", networkClassId) ||
			!ReadRequiredString(value, "assetId", entry.assetId) ||
			!ReadRequiredString(value, "bodyModel", entry.bodyModel) ||
			!ReadRequiredString(value, "animationSetId", entry.animationSetId) ||
			!ReadRequiredString(value, "runtimeStatus", entry.runtimeStatus))
		{
			return false;
		}

		/* Existing v4 catalogs omit this field and retain their original size. */
		// 판단 2-3. entry.presentationScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (nullptr != value.Find("presentationScale") &&
			(!Read_RequiredNumber(value, "presentationScale", entry.presentationScale) ||
			 !std::isfinite(entry.presentationScale) || entry.presentationScale <= 0.f ||
			 entry.presentationScale > 100.f))
		{
			return false;
		}

		entry.networkClassId = ParseClass(networkClassId);

		const DATA_JSON_VALUE* pEquipment = value.Find("equipmentModels");
		const DATA_JSON_VALUE* pWeapons = value.Find("weaponModels");
		const DATA_JSON_VALUE* pAnimSetModels = value.Find("animationSetModels");

		// 판단 2-4. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pAnimSetModels의 JSON 형식을 먼저 확인한다.
		// 예외 1. 직업과 몸체가 유효한 원형을 가리켜야 한다.
		if (LostArk::Shared::CHARACTER_CLASS_ID::END == entry.networkClassId || !Is_ResourceId(entry.bodyModel))
		{
			return false;
		}

		// 예외 2. 애니메이션·장비·무기 목록이 배열이어야 하며 장착 가능한 무기 수를 넘길 수 없다.
		if (nullptr == pAnimSetModels || !pAnimSetModels->Is_Array() || nullptr == pEquipment ||
			!pEquipment->Is_Array() || nullptr == pWeapons || !pWeapons->Is_Array() ||
			pWeapons->Get_Array().size() > 4u)
		{
			return false;
		}

		// 예외 3. 런타임 지원 상태를 확인하고 같은 직업·원형 키가 두 번 등록되는지 검사한다.
		if ((entry.runtimeStatus != "supported" && entry.runtimeStatus != "reserved") ||
			!archetypes.insert(entry.archetypeId).second || !classes.insert(entry.networkClassId).second)
		{
			return false;
		}

		// 판단 2-5. entry.animationSetModels에 넣을 값은 pAnimSetModels->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& animationSet : pAnimSetModels->Get_Array())
		{
			// 판단 2-5-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 animationSet의 JSON 형식을 먼저 확인한다.
			if (!animationSet.Is_String() || !Is_ResourceId(animationSet.Get_String()))
			{
				return false;
			}

			entry.animationSetModels.push_back(animationSet.Get_String());
		}

		if (const DATA_JSON_VALUE* pWaterGunSets = value.Find("waterGunAnimationSetModels"))
		{
			if (!pWaterGunSets->Is_Array())
			{
				return false;
			}

			for (const DATA_JSON_VALUE& animationSet : pWaterGunSets->Get_Array())
			{
				if (!animationSet.Is_String() || !Is_ResourceId(animationSet.Get_String()))
				{
					return false;
				}

				entry.waterGunAnimationSetModels.push_back(animationSet.Get_String());
			}
		}

		for (const DATA_JSON_VALUE& equipment : pEquipment->Get_Array())
		{
			if (!equipment.Is_String() || !Is_ResourceId(equipment.Get_String()))
			{
				return false;
			}

			entry.equipmentModels.push_back(equipment.Get_String());
		}

		for (const DATA_JSON_VALUE& weapon : pWeapons->Get_Array())
		{
			if (!weapon.Is_String() || !Is_ResourceId(weapon.Get_String()))
			{
				return false;
			}

			entry.weaponModels.push_back(weapon.Get_String());
		}

		if (!ParseModelMaterialOverrides(value, entry.modelMaterialOverrides, &entry))
		{
			return false;
		}

		const bool_t hasEquipment = !entry.equipmentModels.empty();
		const bool_t hasWeapon = !entry.weaponModels.empty();

		if (entry.runtimeStatus == "supported" && !hasWeapon)
		{
			return false;
		}

		if (entry.runtimeStatus == "reserved" && (hasEquipment || hasWeapon))
		{
			return false;
		}

		staged.push_back(std::move(entry));
	}

	// Optional named surfaces for lazily loaded customization parts. They are
	// not default equipment and must not change a character's loadout/ownership.
	ModelMaterials stagedEquipment;

	if (!ParseModelMaterialOverrides(root, stagedEquipment, nullptr, nullptr, 4096u))
	{
		return false;
	}

	for (const auto& [asset, materials] : stagedEquipment)
	{
		if (!asset.starts_with("Character/") || asset.find("/Equipment/") == string::npos)
		{
			return false;
		}

		for (const auto& actor : staged)
		{
			if (asset == actor.bodyModel ||
				std::find(actor.equipmentModels.begin(), actor.equipmentModels.end(), asset) !=
					actor.equipmentModels.end() ||
				std::find(actor.weaponModels.begin(), actor.weaponModels.end(), asset) != actor.weaponModels.end())
			{
				return false;
			}
		}

		for (const auto& material : materials)
		{
			if (material.surface.family != Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER)
			{
				return false;
			}
		}
	}

	g_EquipmentModelMaterials = std::move(stagedEquipment);
	g_Characters = std::move(staged);

	return !g_Characters.empty();
}

// 호출 위치 · Read_DefaultParticles
// JSON 항목에서 숫자 값을 읽어 result[axis]에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool_t Read_DefaultParticleVector(
	const DATA_JSON_VALUE& row, const char* name, const double minimum, const double maximum, float3_t& output)
{
	const DATA_JSON_VALUE* values = row.Find(name);

	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 values의 JSON 형식을 먼저 확인한다.
	if (nullptr == values || !values->Is_Array() || values->Get_Array().size() != 3u)
	{
		return false;
	}

	f32_t result[3]{};

	for (size_t axis = 0u; axis < 3u; ++axis)
	{
		const auto& value = values->Get_Array()[axis];

		if (!value.Is_Number() || !std::isfinite(value.Get_Number()) || value.Get_Number() < minimum ||
			value.Get_Number() > maximum)
		{
			return false;
		}

		result[axis] = static_cast<f32_t>(value.Get_Number());
	}

	output = {result[0], result[1], result[2]};

	return true;
}

// 호출 위치 · ParseBosses
// object의 "defaultParticles" 필드를 읽는다. 해석된 값은 output에 기록한다.
static bool_t Read_DefaultParticles(const DATA_JSON_VALUE& object, vector<BOSS_DEFAULT_PARTICLE_ENTRY>& output)
{
	const auto* particles = object.Find("defaultParticles");

	// 판단 1. particles의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == particles)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 particles의 JSON 형식을 먼저 확인한다.
	if (!particles->Is_Array() || particles->Get_Array().size() > 16u)
	{
		return false;
	}

	set<string> occurrenceIds;

	// 판단 3. output에 넣을 값은 particles->Get_Array()의 각 항목에서 가져온다.
	for (const auto& row : particles->Get_Array())
	{
		BOSS_DEFAULT_PARTICLE_ENTRY entry;

		// 판단 3-1. occurrenceIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 예외 1. 파티클 배치 행은 정해진 필드 수의 객체여야 식별자와 본 이름을 읽을 수 있다.
		if (!row.Is_Object() || row.Get_Object().size() != 6u ||
			!ReadRequiredString(row, "occurrenceId", entry.occurrenceId) ||
			!ReadRequiredString(row, "effectAssetId", entry.effectAssetId) ||
			!ReadRequiredString(row, "boneName", entry.boneName))
		{
			return false;
		}

		// 예외 2. 발생 ID·자산 ID와 본 이름의 길이를 검사한다.
		if (!IsStableId(entry.occurrenceId) || !IsStableId(entry.effectAssetId) || entry.boneName.size() > 128u)
		{
			return false;
		}

		// 예외 3. 위치·회전·스케일을 읽은 뒤 발생 ID의 중복을 검사한다.
		if (!Read_DefaultParticleVector(row, "position", -1000.0, 1000.0, entry.position) ||
			!Read_DefaultParticleVector(row, "rotationDegrees", -360.0, 360.0, entry.rotationDegrees) ||
			!Read_DefaultParticleVector(row, "scale", 0.0001, 100.0, entry.scale) ||
			!occurrenceIds.insert(entry.occurrenceId).second)
		{
			return false;
		}

		output.push_back(std::move(entry));
	}

	return true;
}

// 호출 위치 · CActorCatalog::Initialize
static bool_t ParseBosses(const DATA_JSON_VALUE& root)
{
	const DATA_JSON_VALUE* pSchema = root.Find("schema");
	const DATA_JSON_VALUE* pVersion = root.Find("formatVersion");
	const DATA_JSON_VALUE* pEntries = root.Find("bosses");

	// 판단 1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != "lostark.boss-catalog" ||
		nullptr == pVersion || !pVersion->Is_Number() || pVersion->Get_Number() != 8.0 || nullptr == pEntries ||
		!pEntries->Is_Array() || root.Get_Object().size() != (root.Find("modelMaterialOverrides") ? 4u : 3u))
	{
		return false;
	}

	set<string> archetypes;
	vector<BOSS_ACTOR_ENTRY> staged;

	// 판단 2. pEntries->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : pEntries->Get_Array())
	{
		// 판단 2-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!value.Is_Object() || value.Get_Object().size() != (16u + (value.Find("defaultParticles") ? 1u : 0u) +
																(value.Find("weaponSocketTransform") ? 1u : 0u)))
		{
			return false;
		}

		BOSS_ACTOR_ENTRY entry;
		const DATA_JSON_VALUE* pClips = value.Find("presentationClips");
		const DATA_JSON_VALUE* pArmor = value.Find("armorModels");
		const DATA_JSON_VALUE* pArmorParts = value.Find("armorParts");
		const DATA_JSON_VALUE* pCombatObjectVisuals = value.Find("combatObjectVisuals");
		const DATA_JSON_VALUE* pWeaponModel = value.Find("weaponModel");
		const DATA_JSON_VALUE* pWeaponScale = value.Find("weaponModelPreScale");
		const DATA_JSON_VALUE* pWeaponRotation = value.Find("weaponModelPreRotationDegrees");

		// 판단 2-2. pCombatObjectVisuals의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
		if (nullptr != pCombatObjectVisuals && pCombatObjectVisuals->Is_Array() &&
			pCombatObjectVisuals->Get_Array().size() > MAX_BOSS_COMBAT_OBJECT_VISUALS)
		{
			const auto* archetype = value.Find("archetypeId");
			const string owner = nullptr != archetype && archetype->Is_String() ? archetype->Get_String() : "<unknown>";
			g_Status = "Actor catalog contract mismatch: Actors/BossCatalog.json / " + owner +
					   " combatObjectVisuals has " + std::to_string(pCombatObjectVisuals->Get_Array().size()) +
					   " entries (maximum " + std::to_string(MAX_BOSS_COMBAT_OBJECT_VISUALS) + ").";
			return false;
		}

		// 판단 2-3. entry.bodyModelPreScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		// 예외 1. 보스 원형·표현 자산·모델·애니메이션·프로필의 필수 값을 먼저 읽는다.
		if (!ReadRequiredString(value, "archetypeId", entry.archetypeId) ||
			!ReadRequiredString(value, "visualAssetId", entry.visualAssetId) ||
			!Read_RequiredNumber(value, "presentationScale", entry.presentationScale) ||
			!Read_RequiredNumber(value, "bodyModelPreScale", entry.bodyModelPreScale) ||
			!ReadRequiredString(value, "bodyModel", entry.bodyModel) ||
			!ReadRequiredString(value, "animationSetId", entry.animationSetId) ||
			!ReadRequiredString(value, "serverProfileId", entry.serverProfileId) ||
			!ReadRequiredString(value, "clientPresentationId", entry.clientPresentationId) ||
			!ReadRequiredString(value, "presentationStatus", entry.presentationStatus))
		{
			return false;
		}

		// 예외 2. 클립 목록이 있어야 대기·추적·패턴·사망에 필요한 여섯 클립을 확인할 수 있다.
		if (nullptr == pClips || !pClips->Is_Object() || 6u != pClips->Get_Object().size() ||
			!ReadRequiredString(*pClips, "idle", entry.presentationClips.idle) ||
			!ReadRequiredString(*pClips, "chase", entry.presentationClips.chase) ||
			!ReadRequiredString(*pClips, "patternWindup", entry.presentationClips.patternWindup) ||
			!ReadRequiredString(*pClips, "patternActive", entry.presentationClips.patternActive) ||
			!ReadRequiredString(*pClips, "patternRecovery", entry.presentationClips.patternRecovery) ||
			!ReadRequiredString(*pClips, "dead", entry.presentationClips.dead))
		{
			return false;
		}

		// 예외 3. 원본 자원의 식별자와 두 종류의 모델 배율이 허용 범위 안인지 검사한다.
		if (!IsStableId(entry.archetypeId) || !Is_ResourceId(entry.bodyModel) || !Is_ResourceId(entry.animationSetId) ||
			entry.presentationScale <= 0.f || entry.presentationScale > 100.f ||
			!std::isfinite(entry.bodyModelPreScale) || entry.bodyModelPreScale <= 0.f ||
			entry.bodyModelPreScale > 100.f)
		{
			return false;
		}

		// 예외 4. 방어구와 부위 목록의 수가 맞고 전투 객체 표현 목록도 지원 한도 안이어야 한다.
		if (nullptr == pArmor || !pArmor->Is_Array() || pArmor->Get_Array().size() > 4u ||
			pArmor->Get_Array().size() > MAX_BOSS_ARMOR_PARTS || nullptr == pArmorParts || !pArmorParts->Is_Array() ||
			pArmorParts->Get_Array().size() != pArmor->Get_Array().size() || nullptr == pCombatObjectVisuals ||
			!pCombatObjectVisuals->Is_Array() ||
			pCombatObjectVisuals->Get_Array().size() > MAX_BOSS_COMBAT_OBJECT_VISUALS)
		{
			return false;
		}

		// 예외 5. 같은 보스 원형을 다시 등록하거나 허용하지 않은 표현 상태를 게시하지 않는다.
		if (!archetypes.insert(entry.archetypeId).second ||
			(entry.presentationStatus != "complete" && entry.presentationStatus != "fallback"))
		{
			return false;
		}

		if (!Read_DefaultParticles(value, entry.defaultParticles) ||
			(!entry.defaultParticles.empty() && entry.clientPresentationId != "boss.valtan.client.v1"))
		{
			return false;
		}

		const bool_t hasSeparateWeapon = nullptr != pWeaponModel && pWeaponModel->Is_String() &&
										 nullptr != pWeaponScale && pWeaponScale->Is_Number();

		/* Every KoukuSaydon arena boss (BOSS_KOUKUSAYDON_* with a
			boss.koukusaydon.*.client.v1 contract) may present an embedded body
			without a separate weapon; CLoading_BossKoukuSaydon owns
			that shape. Valtan rows stay body-and-weapon exact. */
		const bool_t isKoukuSaydonFamily = entry.archetypeId.starts_with("BOSS_KOUKUSAYDON_") &&
										   entry.clientPresentationId.starts_with("boss.koukusaydon.") &&
										   entry.clientPresentationId.ends_with(".client.v1");
		const bool_t hasEmbeddedBodyOnly =
			nullptr != pWeaponModel && pWeaponModel->Is_Null() && nullptr != pWeaponScale && pWeaponScale->Is_Null() &&
			nullptr != pWeaponRotation && pWeaponRotation->Is_Null() && isKoukuSaydonFamily;

		if (hasSeparateWeapon)
		{
			entry.weaponModel = pWeaponModel->Get_String();
			entry.weaponModelPreScale = static_cast<f32_t>(pWeaponScale->Get_Number());

			/* 별도 무기 모델은 소켓 회전의 세 축 각도를 도 단위의 유한한 수로 저장해야 한다. 값이
				빠지거나 유효하지 않으면 로드를 거부해 저장된 회전이 사라지는 일을 막는다. */
			if (nullptr == pWeaponRotation || !pWeaponRotation->Is_Array() || 3u != pWeaponRotation->Get_Array().size())
			{
				return false;
			}

			f32_t rotation[3]{};

			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				const DATA_JSON_VALUE& degrees = pWeaponRotation->Get_Array()[axis];

				if (!degrees.Is_Number() || !std::isfinite(degrees.Get_Number()) ||
					std::fabs(degrees.Get_Number()) > 360.0)
				{
					return false;
				}

				rotation[axis] = static_cast<f32_t>(degrees.Get_Number());
			}

			entry.weaponModelPreRotationDegrees = float3_t(rotation[0], rotation[1], rotation[2]);

			if (!Is_ResourceId(entry.weaponModel) || !std::isfinite(entry.weaponModelPreScale) ||
				entry.weaponModelPreScale <= 0.f || entry.weaponModelPreScale > 100.f)
			{
				return false;
			}
		}
		else if (!hasEmbeddedBodyOnly)
		{
			return false;
		}

		if (entry.clientPresentationId == "boss.valtan.client.v1" && !hasSeparateWeapon)
		{
			return false;
		}

		if (const auto* socket = value.Find("weaponSocketTransform"))
		{
			if ((entry.archetypeId != "BOSS_VALTAN" && entry.archetypeId != "BOSS_VALTAN_GHOST") ||
				!socket->Is_Object() || socket->Get_Object().size() != 2u)
			{
				return false;
			}

			const auto readVector = [](const DATA_JSON_VALUE* vector, float3_t& out)
			{
				if (!vector || !vector->Is_Array() || vector->Get_Array().size() != 3u)
				{
					return false;
				}

				f32_t* axes[] = {&out.x, &out.y, &out.z};

				for (size_t i = 0u; i < 3u; ++i)
				{
					const auto& value = vector->Get_Array()[i];

					if (!value.Is_Number() || !std::isfinite(value.Get_Number()) ||
						std::abs(value.Get_Number()) > 360.0)
					{
						return false;
					}

					*axes[i] = static_cast<f32_t>(value.Get_Number());
				}

				return true;
			};

			if (!readVector(socket->Find("positionMeters"), entry.weaponSocketTransform.positionMeters) ||
				!readVector(socket->Find("rotationDegrees"), entry.weaponSocketTransform.rotationDegrees) ||
				!CActorCatalog::Validate_BossWeaponSocketTransform(entry.weaponSocketTransform))
			{
				return false;
			}
		}

		// 판단 2-4. entry.armorModels에 넣을 값은 pArmor->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& armor : pArmor->Get_Array())
		{
			// 판단 2-4-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 armor의 JSON 형식을 먼저 확인한다.
			if (!armor.Is_String() || !Is_ResourceId(armor.Get_String()))
			{
				return false;
			}

			entry.armorModels.push_back(armor.Get_String());
		}

		set<string> armorPartIds;
		set<uint32_t> armorStateMasks;

		for (const DATA_JSON_VALUE& armorPartValue : pArmorParts->Get_Array())
		{
			BOSS_ARMOR_PART_ENTRY armorPart;

			// 판단 2-5. armorPartIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			// 예외 1. 부위 객체에서 ID·상태 비트·모델 ID를 읽어야 등록할 원형을 정할 수 있다.
			if (!armorPartValue.Is_Object() || 3u != armorPartValue.Get_Object().size() ||
				!ReadRequiredString(armorPartValue, "partId", armorPart.partId) ||
				!Read_RequiredU32(armorPartValue, "stateMask", armorPart.stateMask) ||
				!ReadRequiredString(armorPartValue, "modelAssetId", armorPart.modelAssetId))
			{
				return false;
			}

			// 예외 2. 상태 마스크가 하나의 비트를 나타내고 유효한 모델을 가리키는지 검사한다.
			if (!IsStableId(armorPart.partId) || 0u == armorPart.stateMask ||
				0u != (armorPart.stateMask & (armorPart.stateMask - 1u)) || !Is_ResourceId(armorPart.modelAssetId))
			{
				return false;
			}

			// 예외 3. 부위 ID와 마스크 중 어느 한쪽이라도 재사용되면 상태에서 모델을 하나로 결정할 수 없다.
			if (!armorPartIds.insert(armorPart.partId).second || !armorStateMasks.insert(armorPart.stateMask).second)
			{
				return false;
			}

			entry.armorParts.push_back(std::move(armorPart));
		}

		set<string> combatObjectArchetypeIds;
		set<string> clientVisualIds;

		// 판단 2-6. pCombatObjectVisuals->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& visual : pCombatObjectVisuals->Get_Array())
		{
			BOSS_COMBAT_OBJECT_VISUAL_ENTRY entryVisual;
			const DATA_JSON_VALUE* pEffectAssetId = visual.Is_Object() ? visual.Find("effectAssetId") : nullptr;
			const DATA_JSON_VALUE* pEffectV2Group = visual.Is_Object() ? visual.Find("effectV2Group") : nullptr;
			const DATA_JSON_VALUE* pHitEffectAssetId = visual.Is_Object() ? visual.Find("hitEffectAssetId") : nullptr;
			const DATA_JSON_VALUE* pArmedEventId =
				visual.Is_Object() ? visual.Find("armedPresentationEventId") : nullptr;
			const DATA_JSON_VALUE* pArmedEffectId = visual.Is_Object() ? visual.Find("armedEffectAssetId") : nullptr;
			const DATA_JSON_VALUE* pStopActiveOnHit = visual.Is_Object() ? visual.Find("stopActiveOnHit") : nullptr;
			const DATA_JSON_VALUE* pStopActiveOnArmed = visual.Is_Object() ? visual.Find("stopActiveOnArmed") : nullptr;
			const DATA_JSON_VALUE* pArmedOwnsTerminal =
				visual.Is_Object() ? visual.Find("armedEffectOwnsTerminal") : nullptr;

			// 판단 2-6-1. pArmedEventId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
			// 예외 1. 무장 이벤트와 그에 대응하는 부가 설정은 정해진 조합으로만 존재할 수 있다.
			if ((nullptr != pArmedEventId) != (nullptr != pArmedEffectId) ||
				(nullptr != pArmedEventId && (!pArmedEventId->Is_String() || !IsStableId(pArmedEventId->Get_String()) ||
											  !pArmedEffectId->Is_String() ||
											  !IsStableId(pArmedEffectId->Get_String()) || nullptr != pEffectV2Group)))
			{
				return false;
			}

			// 예외 2. 충돌·무장 시 중단 플래그와 종료 소유 옵션은 각 옵션이 존재할 때만 타입과 전제를 검사한다.
			if ((nullptr != pStopActiveOnHit && !pStopActiveOnHit->Is_Boolean()) ||
				(nullptr != pStopActiveOnArmed && (!pStopActiveOnArmed->Is_Boolean() || nullptr == pArmedEventId)) ||
				(nullptr != pArmedOwnsTerminal &&
				 (!pArmedOwnsTerminal->Is_Boolean() ||
				  (pArmedOwnsTerminal->Get_Boolean() &&
				   (nullptr == pArmedEffectId || nullptr == pHitEffectAssetId || !pHitEffectAssetId->Is_String() ||
					pArmedEffectId->Get_String() != pHitEffectAssetId->Get_String())))))
			{
				return false;
			}

			const size_t expectedVisualFields =
				3u + (nullptr != pArmedEventId ? 2u : 0u) + (nullptr != pStopActiveOnHit ? 1u : 0u) +
				(nullptr != pStopActiveOnArmed ? 1u : 0u) + (nullptr != pArmedOwnsTerminal ? 1u : 0u) +
				(nullptr != pEffectV2Group ? 1u : 0u) +
				(visual.Is_Object() && nullptr != visual.Find("worldScale") ? 1u : 0u) +
				(nullptr != pHitEffectAssetId ? 1u : 0u);

			// 판단 2-6-2. combatObjectArchetypeIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			// 예외 1. 전투 객체·클라이언트 표현·효과 ID를 읽을 수 있는 행이어야 한다.
			if (!visual.Is_Object() || expectedVisualFields != visual.Get_Object().size() ||
				!ReadRequiredString(visual, "combatObjectArchetypeId", entryVisual.combatObjectArchetypeId) ||
				!ReadRequiredString(visual, "clientVisualId", entryVisual.clientVisualId) ||
				!ReadRequiredString(visual, "effectAssetId", entryVisual.effectAssetId))
			{
				return false;
			}

			// 예외 2. 선택 타격 효과가 존재할 때의 형식과 각 참조의 안정적인 ID를 확인한다.
			if ((nullptr != pHitEffectAssetId &&
				 (!pHitEffectAssetId->Is_String() || pHitEffectAssetId->Get_String().empty())) ||
				!IsStableId(entryVisual.combatObjectArchetypeId) || !IsStableId(entryVisual.clientVisualId) ||
				!IsStableId(entryVisual.effectAssetId) ||
				(nullptr != pHitEffectAssetId && !IsStableId(pHitEffectAssetId->Get_String())))
			{
				return false;
			}

			// 예외 3. 월드 배율과 두 종류의 중복 키까지 확인해야 같은 원형에 서로 다른 표현이 등록되지 않는다.
			if (!Read_CombatVisualWorldScale(visual, entryVisual.worldScale) ||
				!combatObjectArchetypeIds.insert(entryVisual.combatObjectArchetypeId).second ||
				!clientVisualIds.insert(entryVisual.clientVisualId).second)
			{
				return false;
			}

			entryVisual.activeEffectKind = BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V1;

			// 판단 2-6-3. pEffectV2Group의 참조를 얻은 경우에만 멤버 Is_Object에 접근한다.
			if (nullptr != pEffectV2Group)
			{
				const DATA_JSON_VALUE* pGroupId =
					pEffectV2Group->Is_Object() ? pEffectV2Group->Find("groupId") : nullptr;
				const DATA_JSON_VALUE* pPlaybackRate =
					pEffectV2Group->Is_Object() ? pEffectV2Group->Find("playbackRate") : nullptr;
				const DATA_JSON_VALUE* pVisualHitMs =
					pEffectV2Group->Is_Object() ? pEffectV2Group->Find("visualHitMs") : nullptr;
				const DATA_JSON_VALUE* pServerHitId =
					pEffectV2Group->Is_Object() ? pEffectV2Group->Find("serverHitId") : nullptr;
				const bool_t bHasVisualHitMs = nullptr != pVisualHitMs;
				const bool_t bHasServerHitId = nullptr != pServerHitId;
				const bool_t bHasHitSync = bHasVisualHitMs && bHasServerHitId;

				// 판단 2-6-3-1. pGroupId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
				// 예외 1. 시각 타격 시점과 서버 타격 ID는 함께 존재해야 동기화할 수 있다.
				if (!pEffectV2Group->Is_Object() || bHasVisualHitMs != bHasServerHitId ||
					(bHasHitSync ? 4u : 2u) != pEffectV2Group->Get_Object().size())
				{
					return false;
				}

				// 예외 2. 그룹 ID는 실제 문자열이고 저장 가능한 키여야 한다.
				if (nullptr == pGroupId || !pGroupId->Is_String() || !IsStableId(pGroupId->Get_String()))
				{
					return false;
				}

				// 예외 3. 재생 배속은 양수인 유한한 수로 제한한다. 타격 동기화가 켜졌을 때만 시각·서버 ID 조합을 검사한다.
				if (nullptr == pPlaybackRate || !pPlaybackRate->Is_Number() ||
					!std::isfinite(pPlaybackRate->Get_Number()) || pPlaybackRate->Get_Number() <= 0.0 ||
					pPlaybackRate->Get_Number() > 16.0 ||
					(bHasHitSync && (!pVisualHitMs->Is_Number() || pVisualHitMs->Get_Number() < 1.0 ||
									 pVisualHitMs->Get_Number() > 60000.0 ||
									 std::floor(pVisualHitMs->Get_Number()) != pVisualHitMs->Get_Number() ||
									 !pServerHitId->Is_String() || !IsStableId(pServerHitId->Get_String()))))
				{
					return false;
				}

				entryVisual.activeEffectKind = BOSS_COMBAT_OBJECT_ACTIVE_EFFECT_KIND::EFFECT_V2_GROUP;
				entryVisual.effectV2Group.groupId = pGroupId->Get_String();
				entryVisual.effectV2Group.playbackRate = static_cast<f32_t>(pPlaybackRate->Get_Number());
				entryVisual.effectV2Group.bHasHitSync = bHasHitSync;

				if (bHasHitSync)
				{
					entryVisual.effectV2Group.visualHitMs = static_cast<uint32_t>(pVisualHitMs->Get_Number());
					entryVisual.effectV2Group.serverHitId = pServerHitId->Get_String();
				}
			}

			if (nullptr != pHitEffectAssetId)
			{
				entryVisual.hitEffectAssetId = pHitEffectAssetId->Get_String();
			}

			if (nullptr != pArmedEventId)
			{
				entryVisual.armedPresentationEventId = pArmedEventId->Get_String();
				entryVisual.armedEffectAssetId = pArmedEffectId->Get_String();
			}

			entryVisual.stopActiveOnHit = nullptr != pStopActiveOnHit && pStopActiveOnHit->Get_Boolean();
			entryVisual.stopActiveOnArmed = nullptr != pStopActiveOnArmed && pStopActiveOnArmed->Get_Boolean();
			entryVisual.armedEffectOwnsTerminal = nullptr != pArmedOwnsTerminal && pArmedOwnsTerminal->Get_Boolean();
			entry.combatObjectVisuals.push_back(std::move(entryVisual));
		}

		staged.push_back(std::move(entry));
	}

	ModelMaterials stagedMaterials;

	if (!ParseModelMaterialOverrides(root, stagedMaterials))
	{
		return false;
	}

	g_BossModelMaterials = std::move(stagedMaterials);
	g_Bosses = std::move(staged);

	return !g_Bosses.empty();
}

// 호출 위치 · CActorCatalog::Initialize
// root의 "schema", "formatVersion", "npcs" 필드를 읽는다.
static bool_t Parse_Npcs(const DATA_JSON_VALUE& root)
{
	const DATA_JSON_VALUE* pSchema = root.Find("schema");
	const DATA_JSON_VALUE* pVersion = root.Find("formatVersion");
	const DATA_JSON_VALUE* pEntries = root.Find("npcs");

	// 판단 1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != "lostark.npc-catalog" ||
		nullptr == pVersion || !pVersion->Is_Number() || pVersion->Get_Number() != 2.0 || nullptr == pEntries ||
		!pEntries->Is_Array())
	{
		return false;
	}

	set<string> archetypes;
	set<string> presentations;
	vector<NPC_ACTOR_ENTRY> staged;

	// 판단 2. pEntries->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : pEntries->Get_Array())
	{
		const DATA_JSON_VALUE* pActionClips = value.Is_Object() ? value.Find("actionClips") : nullptr;
		const DATA_JSON_VALUE* pCutinMovie = value.Is_Object() ? value.Find("cutinMovie") : nullptr;
		const DATA_JSON_VALUE* pShaderProfile = value.Is_Object() ? value.Find("shaderProfile") : nullptr;
		size_t expectedFields = 6u;

		if (nullptr != pActionClips)
		{
			++expectedFields;
		}

		if (nullptr != pCutinMovie)
		{
			++expectedFields;
		}

		if (nullptr != pShaderProfile)
		{
			++expectedFields;
		}

		// 판단 2-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!value.Is_Object() || expectedFields != value.Get_Object().size())
		{
			return false;
		}

		NPC_ACTOR_ENTRY entry;
		const DATA_JSON_VALUE* pAnimSet = value.Find("animationSetId");

		// 판단 2-2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pAnimSet의 JSON 형식을 먼저 확인한다.
		// 예외 1. NPC 원형과 표현 ID, 모델·대기 클립·지원 상태를 먼저 읽는다.
		if (!ReadRequiredString(value, "archetypeId", entry.archetypeId) ||
			!ReadRequiredString(value, "clientPresentationId", entry.clientPresentationId) ||
			!ReadRequiredString(value, "modelAssetId", entry.modelAssetId) ||
			!ReadRequiredString(value, "idleClip", entry.idleClip) ||
			!ReadRequiredString(value, "runtimeStatus", entry.runtimeStatus))
		{
			return false;
		}

		// 예외 2. 모델 자원과 선택 애니메이션 설정의 타입을 확인한다.
		if (!Is_ResourceId(entry.modelAssetId) || nullptr == pAnimSet ||
			(!pAnimSet->Is_Null() && !pAnimSet->Is_String()))
		{
			return false;
		}

		// 예외 3. 지원하는 원형만 받아들이며 원형 ID와 표현 ID의 중복을 각각 거절한다.
		if (entry.runtimeStatus != "supported" || !archetypes.insert(entry.archetypeId).second ||
			!presentations.insert(entry.clientPresentationId).second)
		{
			return false;
		}

		if (pAnimSet->Is_String())
		{
			entry.animationSetId = pAnimSet->Get_String();

			if (!Is_ResourceId(entry.animationSetId))
			{
				return false;
			}
		}

		// 판단 2-3. pActionClips의 참조를 얻은 경우에만 멤버 Is_Object에 접근한다.
		if (nullptr != pActionClips)
		{
			// 판단 2-3-1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 pActionClips의 JSON 형식을 먼저 확인한다.
			if (!pActionClips->Is_Object() || pActionClips->Get_Object().empty())
			{
				return false;
			}

			for (const auto& [actionId, clip] : pActionClips->Get_Object())
			{
				vector<string> chain;

				if (clip.Is_String())
				{
					chain.push_back(clip.Get_String());
				}
				else if (clip.Is_Array())
				{
					// 판단 2-3-2. chain에 넣을 값은 clip.Get_Array()의 각 항목에서 가져온다.
					for (const DATA_JSON_VALUE& element : clip.Get_Array())
					{
						// 판단 2-3-2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 element의 JSON 형식을 먼저 확인한다.
						if (!element.Is_String() || element.Get_String().empty())
						{
							return false;
						}

						chain.push_back(element.Get_String());
					}
				}

				// 판단 2-3-3. entry.actionClips의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (actionId.empty() || chain.empty() || chain.front().empty() ||
					!entry.actionClips.emplace(actionId, std::move(chain)).second)
				{
					return false;
				}
			}
		}

		if (nullptr != pCutinMovie)
		{
			const DATA_JSON_VALUE* pPrefix = pCutinMovie->Is_Object() ? pCutinMovie->Find("framePrefix") : nullptr;
			const DATA_JSON_VALUE* pFrameCount = pCutinMovie->Is_Object() ? pCutinMovie->Find("frameCount") : nullptr;
			const DATA_JSON_VALUE* pFps = pCutinMovie->Is_Object() ? pCutinMovie->Find("fps") : nullptr;
			const DATA_JSON_VALUE* pDelayMs = pCutinMovie->Is_Object() ? pCutinMovie->Find("delayMs") : nullptr;

			// 실패 조건 1. NPC 컷인의 동작 클립과 무비 정보가 정해진 구조여야 한다.
			// 실패 조건 2. 액션과 프레임 범위·재생 속도를 확인해 올바른 시간축으로 재생할 수 있는 행만 받는다.
			if (nullptr == pActionClips || !pCutinMovie->Is_Object() || 4u != pCutinMovie->Get_Object().size() ||
				nullptr == pDelayMs || !pDelayMs->Is_Number() || pDelayMs->Get_Number() < 0.0 ||
				pDelayMs->Get_Number() > 60000.0 || nullptr == pPrefix || !pPrefix->Is_String() ||
				!Is_UiFramePrefix(pPrefix->Get_String()) || nullptr == pFrameCount || !pFrameCount->Is_Number() ||
				pFrameCount->Get_Number() < 1.0 || pFrameCount->Get_Number() > 100000.0 || nullptr == pFps ||
				!pFps->Is_Number() || pFps->Get_Number() <= 0.0)
			{
				return false;
			}

			entry.cutinMovie.framePrefix = pPrefix->Get_String();
			entry.cutinMovie.frameCount = static_cast<uint32_t>(pFrameCount->Get_Number());
			entry.cutinMovie.fps = static_cast<f32_t>(pFps->Get_Number());
			entry.cutinMovie.delayMs = static_cast<uint32_t>(pDelayMs->Get_Number());
		}

		if (nullptr != pShaderProfile)
		{
			if (!pShaderProfile->Is_String() || pShaderProfile->Get_String() != "esther")
			{
				return false;
			}

			entry.shaderProfile = pShaderProfile->Get_String();
		}

		staged.push_back(std::move(entry));
	}

	ModelMaterials stagedMaterials;

	if (!ParseModelMaterialOverrides(root, stagedMaterials))
	{
		return false;
	}

	for (const auto& [model, overrides] : stagedMaterials)
	{
		if (std::none_of(
				staged.begin(),
				staged.end(),
				[&model](const auto& npc)
				{
					return npc.modelAssetId == model;
				}))
		{
			return false;
		}
	}

	g_NpcModelMaterials = std::move(stagedMaterials);
	g_Npcs = std::move(staged);

	return !g_Npcs.empty();
}

// 호출 위치 · CActorCatalog::Initialize
// root의 "schema", "formatVersion", "monsters" 필드를 읽는다.
static bool_t Parse_Monsters(const DATA_JSON_VALUE& root)
{
	const DATA_JSON_VALUE* pSchema = root.Find("schema");
	const DATA_JSON_VALUE* pVersion = root.Find("formatVersion");
	const DATA_JSON_VALUE* pEntries = root.Find("monsters");

	// 판단 1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != "lostark.monster-catalog" ||
		nullptr == pVersion || !pVersion->Is_Number() || pVersion->Get_Number() != 2.0 || nullptr == pEntries ||
		!pEntries->Is_Array())
	{
		return false;
	}

	set<string> archetypes;
	set<string> presentations;
	vector<MONSTER_ACTOR_ENTRY> staged;

	// 판단 2. pEntries->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : pEntries->Get_Array())
	{
		// 판단 2-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
		if (!value.Is_Object() || 9u != value.Get_Object().size())
		{
			return false;
		}

		MONSTER_ACTOR_ENTRY entry;
		const DATA_JSON_VALUE* pClips = value.Find("presentationClips");
		const DATA_JSON_VALUE* pAttacks = value.Find("attackPresentations");

		// 판단 2-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pAttacks의 JSON 형식을 먼저 확인한다.
		// 실패 조건 1. 몬스터의 정의와 표현 자산을 식별할 필수 필드를 읽는다.
		// 실패 조건 2. 원본 모델·애니메이션 참조, 클립과 배율의 조건을 확인한 뒤 기존 원형·표현과 키가 겹치는지 검사한다.
		if (!ReadRequiredString(value, "archetypeId", entry.archetypeId) ||
			!ReadRequiredString(value, "clientPresentationId", entry.clientPresentationId) ||
			!ReadRequiredString(value, "modelAssetId", entry.modelAssetId) ||
			!Read_RequiredNumber(value, "modelScale", entry.modelScale) ||
			!Read_RequiredNumber(value, "modelYawDegrees", entry.modelYawDegrees) ||
			!Read_RequiredNumber(value, "hitDurationSeconds", entry.hitDurationSeconds) || nullptr == pAttacks ||
			!pAttacks->Is_Array() || pAttacks->Get_Array().empty() || pAttacks->Get_Array().size() > 8u ||
			nullptr == pClips || !pClips->Is_Object() || 4u != pClips->Get_Object().size() ||
			!ReadRequiredString(*pClips, "idle", entry.presentationClips.idle) ||
			!ReadRequiredString(*pClips, "chase", entry.presentationClips.chase) ||
			!ReadRequiredString(*pClips, "hit", entry.presentationClips.hit) ||
			!ReadRequiredString(*pClips, "dead", entry.presentationClips.dead) ||
			!ReadRequiredString(value, "runtimeStatus", entry.runtimeStatus) || !Is_ResourceId(entry.modelAssetId) ||
			entry.modelScale <= 0.f || entry.modelScale > 100.f || std::abs(entry.modelYawDegrees) > 360.f ||
			entry.hitDurationSeconds < 0.05f || entry.hitDurationSeconds > 2.f || entry.runtimeStatus != "supported" ||
			!archetypes.insert(entry.archetypeId).second || !presentations.insert(entry.clientPresentationId).second)
		{
			return false;
		}

		set<string> attackClips;

		// 판단 2-3. entry.attackPresentations에 넣을 값은 pAttacks->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& attack : pAttacks->Get_Array())
		{
			MONSTER_ACTOR_ENTRY::ATTACK_PRESENTATION presentation;
			const auto* endEffect = attack.Find("endEffectAssetId");

			// 판단 2-3-1. attackClips의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!attack.Is_Object() || attack.Get_Object().size() != (endEffect ? 3u : 2u) ||
				(endEffect && (!endEffect->Is_String() || endEffect->Get_String().empty() ||
							   endEffect->Get_String().find_first_of("/\\:") != string::npos)) ||
				!ReadRequiredString(attack, "clip", presentation.clip) ||
				!Read_RequiredNumber(attack, "playbackRate", presentation.playbackRate) ||
				presentation.playbackRate < 0.1f || presentation.playbackRate > 4.f ||
				!attackClips.insert(presentation.clip).second)
			{
				return false;
			}

			if (endEffect)
			{
				presentation.endEffectAssetId = endEffect->Get_String();
			}

			entry.attackPresentations.push_back(std::move(presentation));
		}

		staged.push_back(std::move(entry));
	}

	g_Monsters = std::move(staged);

	return !g_Monsters.empty();
}

/* formatVersion 3 cue arrays are required. A malformed cue is dropped on its
	own so the vehicle and its skill keep their clips; an unknown effectAssetId is
	rejected later by the prepared Effect catalog lookup. */
// 호출 위치 · Parse_Vehicles
// skillValue의 "effectCues", "soundCues", "directionalLightCues", "materialVectorCues" 필드를 읽는다.
static bool_t ParseVehicleSkillCues(const DATA_JSON_VALUE& skillValue, VEHICLE_SKILL_ENTRY& skill)
{
	const DATA_JSON_VALUE* pEffects = skillValue.Find("effectCues");
	const DATA_JSON_VALUE* pSounds = skillValue.Find("soundCues");

	// 판단 1. pEffects의 멤버 Get_Array에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (nullptr == pEffects || !pEffects->Is_Array() || pEffects->Get_Array().size() > 16u || nullptr == pSounds ||
		!pSounds->Is_Array() || pSounds->Get_Array().size() > 16u)
	{
		return false;
	}

	const uint32_t clipCount = static_cast<uint32_t>(skill.vehicleClips.size());
	const auto number = [](const DATA_JSON_VALUE& value, const char* name, float& out, float maximum)
	{
		const auto* field = value.Find(name);

		// 판단 2. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 field의 JSON 형식을 먼저 확인한다.
		if (!field || !field->Is_Number() || !std::isfinite(field->Get_Number()) || field->Get_Number() < 0.0 ||
			field->Get_Number() > maximum)
		{
			return false;
		}

		out = static_cast<float>(field->Get_Number());
		return true;
	};

	if (const auto* cues = skillValue.Find("directionalLightCues"))
	{
		if (!cues->Is_Array() || cues->Get_Array().size() > 16u)
		{
			return false;
		}

		// 판단 3. skill.directionalLightCues에 넣을 값은 cues->Get_Array()의 각 항목에서 가져온다.
		for (const auto& value : cues->Get_Array())
		{
			VEHICLE_DIRECTIONAL_LIGHT_CUE cue;

			// 판단 3-1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
			if (!value.Is_Object() || value.Get_Object().size() != 6u ||
				!Read_RequiredU32(value, "clipIndex", cue.clipIndex) || cue.clipIndex >= clipCount ||
				!Read_RequiredU32(value, "startMs", cue.startMs) || cue.startMs > 60000u ||
				!number(value, "fadeInSeconds", cue.fadeInSeconds, 60.f) ||
				!number(value, "holdSeconds", cue.holdSeconds, 60.f) ||
				!number(value, "fadeOutSeconds", cue.fadeOutSeconds, 60.f) ||
				!number(value, "brightnessMultiplier", cue.brightnessMultiplier, 16.f) ||
				cue.fadeInSeconds + cue.holdSeconds + cue.fadeOutSeconds <= 0.f)
			{
				return false;
			}

			skill.directionalLightCues.push_back(std::move(cue));
		}
	}

	if (const auto* cues = skillValue.Find("materialVectorCues"))
	{
		if (!cues->Is_Array() || cues->Get_Array().size() > 16u)
		{
			return false;
		}

		for (const auto& value : cues->Get_Array())
		{
			VEHICLE_MATERIAL_VECTOR_CUE cue;
			const auto* keys = value.Find("keys");

			// 판단 4. key.Find도 value를 사용하므로 먼저 ReadRequiredU32의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!value.Is_Object() || value.Get_Object().size() != 4u ||
				!Read_RequiredU32(value, "clipIndex", cue.clipIndex) || cue.clipIndex >= clipCount ||
				!Read_RequiredU32(value, "startMs", cue.startMs) || cue.startMs > 60000u ||
				!ReadRequiredString(value, "parameter", cue.parameter) || !IsStableId(cue.parameter) || !keys ||
				!keys->Is_Array() || keys->Get_Array().size() < 2u || keys->Get_Array().size() > 128u)
			{
				return false;
			}

			for (const auto& key : keys->Get_Array())
			{
				VEHICLE_MATERIAL_VECTOR_KEY point;
				const auto* vector = key.Find("value");

				// 판단 5. cue.keys에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
				if (!key.Is_Object() || key.Get_Object().size() != 2u || !number(key, "seconds", point.seconds, 60.f) ||
					(!cue.keys.empty() && point.seconds <= cue.keys.back().seconds) || !vector || !vector->Is_Array() ||
					vector->Get_Array().size() != 4u)
				{
					return false;
				}

				for (size_t i = 0u; i < 4u; ++i)
				{
					const auto& component = vector->Get_Array()[i];

					if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
						std::abs(component.Get_Number()) > 65536.0)
					{
						return false;
					}

					point.value[i] = static_cast<float>(component.Get_Number());
				}

				cue.keys.push_back(point);
			}

			if (cue.keys.front().seconds != 0.f)
			{
				return false;
			}

			skill.materialVectorCues.push_back(std::move(cue));
		}
	}

	if (const auto* shakes = skillValue.Find("shakeCues"))
	{
		if (!shakes->Is_Array() || shakes->Get_Array().size() > 16u)
		{
			return false;
		}

		for (const auto& value : shakes->Get_Array())
		{
			VEHICLE_SKILL_SHAKE_CUE cue;
			string status;

			if (!value.Is_Object() || value.Get_Object().size() != 3u ||
				!Read_RequiredU32(value, "clipIndex", cue.clipIndex) || cue.clipIndex >= clipCount ||
				!Read_RequiredU32(value, "startMs", cue.startMs) ||
				!ReadRequiredString(value, "payload", cue.payload) || cue.payload.size() > 4096u ||
				!CCameraShakeService::Parse_PayloadSpec(cue.payload, cue.Spec, status))
			{
				return false;
			}

			skill.shakeCues.push_back(std::move(cue));
		}
	}

	for (const DATA_JSON_VALUE& value : pEffects->Get_Array())
	{
		VEHICLE_SKILL_EFFECT_CUE cue;
		string stopPolicy;
		const DATA_JSON_VALUE* pFollowPolicy = value.Is_Object() ? value.Find("followPolicy") : nullptr;

		// 실패 조건 1. 차량 스킬 큐는 선택 추적 정책의 유무에 따라 필요한 필드 수가 달라진다.
		// 실패 조건 2. 선택 정책까지 해석할 수 없는 큐는 이 항목만 건너뛰고 다음 큐를 읽는다.
		if (!value.Is_Object() || (nullptr == pFollowPolicy ? 4u : 5u) != value.Get_Object().size() ||
			!Read_RequiredU32(value, "clipIndex", cue.clipIndex) || cue.clipIndex >= clipCount ||
			!ReadRequiredString(value, "effectAssetId", cue.effectAssetId) || !Is_EffectAssetId(cue.effectAssetId) ||
			!Read_RequiredU32(value, "startMs", cue.startMs) || !ReadRequiredString(value, "stopPolicy", stopPolicy) ||
			(stopPolicy != "NATURAL" && stopPolicy != "CUE_END") ||
			(nullptr != pFollowPolicy && (!pFollowPolicy->Is_String() || (pFollowPolicy->Get_String() != "FOLLOW" &&
																		  pFollowPolicy->Get_String() != "SNAPSHOT"))))
		{
			continue;
		}

		cue.bStopAtCueEnd = stopPolicy == "CUE_END";
		cue.bSnapshotRoot = nullptr != pFollowPolicy && pFollowPolicy->Get_String() == "SNAPSHOT";
		skill.effectCues.push_back(std::move(cue));
	}

	for (const DATA_JSON_VALUE& value : pSounds->Get_Array())
	{
		VEHICLE_SKILL_SOUND_CUE cue;

		if (!value.Is_Object() || 3u != value.Get_Object().size() ||
			!Read_RequiredU32(value, "clipIndex", cue.clipIndex) || cue.clipIndex >= clipCount ||
			!ReadRequiredString(value, "event", cue.event) || cue.event.empty() ||
			!Read_RequiredU32(value, "startMs", cue.startMs))
		{
			continue;
		}

		skill.soundCues.push_back(std::move(cue));
	}

	return true;
}

/* formatVersion 4's locomotion cues are optional per vehicle: only the ones
	whose run clip has a ground contact carry the array. A malformed cue is
	dropped on its own so the vehicle keeps its clips and its other cues. */
// 호출 위치 · Parse_Vehicles
// value에서 "locomotionSoundCues" 필드를 찾아 해당 값으로 저작 문서를 구성한다.
static bool_t Parse_VehicleLocomotionCues(const DATA_JSON_VALUE& value, VEHICLE_ACTOR_ENTRY& entry)
{
	const DATA_JSON_VALUE* pCues = value.Find("locomotionSoundCues");

	// 판단 1. pCues의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pCues)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pCues의 JSON 형식을 먼저 확인한다.
	if (!pCues->Is_Array() || pCues->Get_Array().size() > 16u)
	{
		return false;
	}

	// 판단 3. entry.locomotionSoundCues에 넣을 값은 pCues->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& cueValue : pCues->Get_Array())
	{
		VEHICLE_LOCOMOTION_SOUND_CUE cue;

		if (!cueValue.Is_Object() || 3u != cueValue.Get_Object().size() ||
			!ReadRequiredString(cueValue, "clip", cue.clip) || cue.clip.empty() ||
			!Read_RequiredU32(cueValue, "startMs", cue.startMs) || !ReadRequiredString(cueValue, "event", cue.event) ||
			cue.event.empty())
		{
			continue;
		}

		entry.locomotionSoundCues.push_back(std::move(cue));
	}

	return true;
}

// 호출 위치 · Parse_Vehicles
// field로 지정한 JSON 값을 객체 형식으로 읽는다.
static bool_t Parse_VehicleLifetimeCues(
	const DATA_JSON_VALUE& value,
	const char* field,
	const char* requiredStopPolicy,
	vector<VEHICLE_LIFETIME_EFFECT_CUE>& output)
{
	const auto* cues = value.Find(field);

	// 판단 1. cues의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!cues)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 cues의 JSON 형식을 먼저 확인한다.
	if (!cues->Is_Array() || cues->Get_Array().size() > 16u)
	{
		return false;
	}

	set<pair<string, uint32_t>> identities;

	// 판단 3. output에 넣을 값은 cues->Get_Array()의 각 항목에서 가져온다.
	for (const auto& row : cues->Get_Array())
	{
		VEHICLE_LIFETIME_EFFECT_CUE cue;
		string policy;

		// 판단 3-1. identities의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!row.Is_Object() || row.Get_Object().size() != 3u ||
			!ReadRequiredString(row, "effectAssetId", cue.effectAssetId) || !Is_EffectAssetId(cue.effectAssetId) ||
			!Read_RequiredU32(row, "startMs", cue.startMs) || cue.startMs > 60000u ||
			!ReadRequiredString(row, "stopPolicy", policy) || policy != requiredStopPolicy ||
			!identities.emplace(cue.effectAssetId, cue.startMs).second)
		{
			return false;
		}

		output.push_back(std::move(cue));
	}

	return true;
}

// 호출 위치 · CActorCatalog::Initialize
// root의 "schema", "formatVersion", "vehicles" 필드를 읽는다.
static bool_t Parse_Vehicles(const DATA_JSON_VALUE& root)
{
	const DATA_JSON_VALUE* pSchema = root.Find("schema");
	const DATA_JSON_VALUE* pVersion = root.Find("formatVersion");
	const DATA_JSON_VALUE* pEntries = root.Find("vehicles");

	// 판단 1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (3u != root.Get_Object().size() || nullptr == pSchema || !pSchema->Is_String() ||
		pSchema->Get_String() != "lostark.vehicle-catalog" || nullptr == pVersion || !pVersion->Is_Number() ||
		(pVersion->Get_Number() != 2.0 && pVersion->Get_Number() != 3.0 && pVersion->Get_Number() != 4.0) ||
		nullptr == pEntries || !pEntries->Is_Array())
	{
		return false;
	}

	const bool_t hasSkillCues = pVersion->Get_Number() >= 3.0;
	const bool_t hasLocomotionCues = pVersion->Get_Number() >= 4.0;

	const auto readClips = [](const DATA_JSON_VALUE* pClips, vector<string>& outClips)
	{
		// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pClips의 JSON 형식을 먼저 확인한다.
		if (nullptr == pClips || !pClips->Is_Array() || pClips->Get_Array().empty() || pClips->Get_Array().size() > 16u)
		{
			return false;
		}

		// 판단 3. outClips에 넣을 값은 pClips->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& clip : pClips->Get_Array())
		{
			// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 clip의 JSON 형식을 먼저 확인한다.
			if (!clip.Is_String() || clip.Get_String().empty())
			{
				return false;
			}

			outClips.push_back(clip.Get_String());
		}

		return true;
	};

	set<uint32_t> vehicleIds;
	set<string> archetypes;
	vector<VEHICLE_ACTOR_ENTRY> staged;
	ModelMaterials stagedMaterials;

	// 판단 4. pEntries->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : pEntries->Get_Array())
	{
		const size_t keyCount = value.Is_Object() ? value.Get_Object().size() : 0u;

		/* Optional "seatBoneRotatesRider": a vehicle whose clip spins its own
			body turns the rider with the seat bone instead of only moving them. */
		const DATA_JSON_VALUE* pSeatRotation = value.Is_Object() ? value.Find("seatBoneRotatesRider") : nullptr;
		const DATA_JSON_VALUE* pShip = value.Is_Object() ? value.Find("ship") : nullptr;
		const DATA_JSON_VALUE* pSeatOffset = value.Is_Object() ? value.Find("seatOffset") : nullptr;
		const DATA_JSON_VALUE* pModelYaw = value.Is_Object() ? value.Find("modelYawDegrees") : nullptr;
		const DATA_JSON_VALUE* pModelLift = value.Is_Object() ? value.Find("modelLiftMeters") : nullptr;
		const DATA_JSON_VALUE* pMaxSupply = value.Is_Object() ? value.Find("maxSupply") : nullptr;
		const size_t optionalCount = (pSeatRotation ? 1u : 0u) + (pShip ? 1u : 0u) + (pSeatOffset ? 1u : 0u) +
									 (pModelYaw ? 1u : 0u) + (pModelLift ? 1u : 0u) + (pMaxSupply ? 1u : 0u) +
									 (hasLocomotionCues && value.Find("locomotionSoundCues") ? 1u : 0u) +
									 (hasLocomotionCues && value.Find("ambientEffectCues") ? 1u : 0u) +
									 (hasLocomotionCues && value.Find("mountEffectCues") ? 1u : 0u) +
									 (hasLocomotionCues && value.Find("mountSoundEvent") ? 1u : 0u) +
									 (hasLocomotionCues && value.Find("dismountSoundEvent") ? 1u : 0u);

		if (keyCount != 11u + optionalCount)
		{
			return false;
		}

		// 판단 4-1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 pSeatRotation의 JSON 형식을 먼저 확인한다.
		if (nullptr != pSeatRotation && !pSeatRotation->Is_Boolean())
		{
			return false;
		}

		VEHICLE_ACTOR_ENTRY entry;
		entry.seatBoneRotatesRider = nullptr != pSeatRotation && pSeatRotation->Get_Boolean();

		// 판단 4-2. pShip의 참조를 얻은 경우에만 멤버 Is_Boolean에 접근한다.
		if (nullptr != pShip)
		{
			// 판단 4-2-1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 pShip의 JSON 형식을 먼저 확인한다.
			if (!pShip->Is_Boolean())
			{
				return false;
			}

			entry.isShip = pShip->Get_Boolean();
		}

		if (nullptr != pSeatOffset)
		{
			if (!pSeatOffset->Is_Array() || 3u != pSeatOffset->Get_Array().size())
			{
				return false;
			}

			f32_t offset[3] = {};

			for (size_t axis = 0u; axis < 3u; ++axis)
			{
				const DATA_JSON_VALUE& component = pSeatOffset->Get_Array()[axis];

				if (!component.Is_Number() || !std::isfinite(component.Get_Number()) ||
					std::abs(component.Get_Number()) > 20.0)
				{
					return false;
				}

				offset[axis] = static_cast<f32_t>(component.Get_Number());
			}

			entry.seatOffset = float3_t(offset[0], offset[1], offset[2]);
		}

		if (nullptr != pModelYaw)
		{
			if (!pModelYaw->Is_Number() || !std::isfinite(pModelYaw->Get_Number()) ||
				std::abs(pModelYaw->Get_Number()) > 360.0)
			{
				return false;
			}

			entry.modelYawDegrees = static_cast<f32_t>(pModelYaw->Get_Number());
		}

		if (nullptr != pModelLift)
		{
			if (!pModelLift->Is_Number() || !std::isfinite(pModelLift->Get_Number()) ||
				std::abs(pModelLift->Get_Number()) > 20.0)
			{
				return false;
			}

			entry.modelLiftMeters = static_cast<f32_t>(pModelLift->Get_Number());
		}

		if (nullptr != pMaxSupply)
		{
			if (!pMaxSupply->Is_Number() || !std::isfinite(pMaxSupply->Get_Number()) ||
				pMaxSupply->Get_Number() < 1.0 || pMaxSupply->Get_Number() > 100000.0 ||
				std::floor(pMaxSupply->Get_Number()) != pMaxSupply->Get_Number())
			{
				return false;
			}

			entry.iMaxSupply = static_cast<uint32_t>(pMaxSupply->Get_Number());
		}

		// 판단 4-3. ParseVehicleLifetimeCues도 entry를 사용하므로 먼저 ParseVehicleLocomotionCues의 결과를 확인한다. 이 경우에는
		// false를 반환한다.
		if (hasLocomotionCues && !Parse_VehicleLocomotionCues(value, entry))
		{
			return false;
		}

		if (hasLocomotionCues &&
			(!Parse_VehicleLifetimeCues(value, "ambientEffectCues", "MOUNT_END", entry.ambientEffectCues) ||
			 !Parse_VehicleLifetimeCues(value, "mountEffectCues", "NATURAL", entry.mountEffectCues)))
		{
			return false;
		}

		if (hasLocomotionCues)
		{
			const auto readSoundEvent = [&value](const char* key, string& event)
			{
				if (!value.Find(key))
				{
					return true;
				}

				return ReadRequiredString(value, key, event) && !event.empty();
			};

			if (!readSoundEvent("mountSoundEvent", entry.mountSoundEvent) ||
				!readSoundEvent("dismountSoundEvent", entry.dismountSoundEvent))
			{
				return false;
			}
		}

		const DATA_JSON_VALUE* pRiders = value.Find("riders");
		const DATA_JSON_VALUE* pSkills = value.Find("skills");

		// 실패 조건 1. 차량 ID의 0은 실제 등록 항목으로 쓸 수 없으며 필수 모델·표현 정보도 읽을 수 있어야 한다.
		// 실패 조건 2. 차량·원형 ID가 입력 안에서 다시 등장하면 어떤 정의를 쓸지 모호해지므로 등록을 거절한다.
		if (!Read_RequiredU32(value, "vehicleId", entry.vehicleId) || 0u == entry.vehicleId ||
			!ReadRequiredString(value, "archetypeId", entry.archetypeId) || !IsStableId(entry.archetypeId) ||
			!ReadRequiredString(value, "modelAssetId", entry.modelAssetId) || !Is_ResourceId(entry.modelAssetId) ||
			!Read_RequiredNumber(value, "modelPreScale", entry.modelPreScale) || entry.modelPreScale <= 0.f ||
			entry.modelPreScale > 1.f || !ReadRequiredString(value, "seatBone", entry.seatBone) ||
			!ReadRequiredString(value, "vehicleIdleClip", entry.vehicleIdleClip) ||
			!ReadRequiredString(value, "vehicleRunClip", entry.vehicleRunClip) ||
			!ReadRequiredString(value, "runtimeStatus", entry.runtimeStatus) || entry.runtimeStatus != "supported" ||
			nullptr == pRiders || !pRiders->Is_Array() || pRiders->Get_Array().empty() ||
			pRiders->Get_Array().size() > 16u || nullptr == value.Find("modelMaterialOverrides") ||
			!vehicleIds.insert(entry.vehicleId).second || !archetypes.insert(entry.archetypeId).second)
		{
			return false;
		}

		set<CHARACTER_CLASS_ID> riderClasses;

		// 판단 4-4. entry.riders에 넣을 값은 pRiders->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& riderValue : pRiders->Get_Array())
		{
			VEHICLE_RIDER_ENTRY rider;
			string characterClass;

			// 판단 4-4-1. ParseClass도 characterClass를 사용하므로 먼저 ReadRequiredString의 결과를 확인한다. 이 경우에는 false를 반환한다.
			if (!riderValue.Is_Object() || 3u != riderValue.Get_Object().size() ||
				!ReadRequiredString(riderValue, "characterClass", characterClass) ||
				!ReadRequiredString(riderValue, "idleClip", rider.idleClip) ||
				!ReadRequiredString(riderValue, "runClip", rider.runClip))
			{
				return false;
			}

			rider.characterClass = ParseClass(characterClass);

			// 판단 4-4-2. riderClasses의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (LostArk::Shared::CHARACTER_CLASS_ID::END == rider.characterClass ||
				!riderClasses.insert(rider.characterClass).second)
			{
				return false;
			}

			entry.riders.push_back(std::move(rider));
		}

		if (nullptr == pSkills || !pSkills->Is_Array() || pSkills->Get_Array().size() > 4u)
		{
			return false;
		}

		set<string> skillSlots;

		for (const DATA_JSON_VALUE& skillValue : pSkills->Get_Array())
		{
			VEHICLE_SKILL_ENTRY skill;
			const DATA_JSON_VALUE* pSkillRiders = skillValue.Find("riders");
			const size_t optionalShake = hasLocomotionCues ? (skillValue.Find("shakeCues") ? 1u : 0u) +
																 (skillValue.Find("directionalLightCues") ? 1u : 0u) +
																 (skillValue.Find("materialVectorCues") ? 1u : 0u) +
																 (skillValue.Find("flightWindow") ? 1u : 0u)
														   : 0u;

			// 판단 4-5. skillSlots의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			// 실패 조건 1. 스킬 큐와 선택 카메라 설정의 유무에 맞는 행 형식을 먼저 검사한다.
			// 실패 조건 2. 탑승자 클립 목록의 형식·개수가 지원 범위에 들어야 각 좌석의 표현을 대응시킬 수 있다.
			if (!skillValue.Is_Object() || (hasSkillCues ? 6u : 4u) + optionalShake != skillValue.Get_Object().size() ||
				!Read_RequiredU32(skillValue, "skillId", skill.skillId) || 0u == skill.skillId ||
				!ReadRequiredString(skillValue, "inputSlot", skill.inputSlot) ||
				(skill.inputSlot != "SPACE" && skill.inputSlot != "Q" && skill.inputSlot != "W" &&
				 skill.inputSlot != "E") ||
				!skillSlots.insert(skill.inputSlot).second || nullptr != entry.Find_Skill(skill.skillId) ||
				!readClips(skillValue.Find("vehicleClips"), skill.vehicleClips) || nullptr == pSkillRiders ||
				!pSkillRiders->Is_Array() || pSkillRiders->Get_Array().size() > 16u)
			{
				return false;
			}

			set<CHARACTER_CLASS_ID> skillRiderClasses;

			for (const DATA_JSON_VALUE& riderValue : pSkillRiders->Get_Array())
			{
				VEHICLE_SKILL_RIDER_ENTRY rider;
				string characterClass;

				if (!riderValue.Is_Object() || 2u != riderValue.Get_Object().size() ||
					!ReadRequiredString(riderValue, "characterClass", characterClass) ||
					!readClips(riderValue.Find("clips"), rider.clips))
				{
					return false;
				}

				rider.characterClass = ParseClass(characterClass);

				if (LostArk::Shared::CHARACTER_CLASS_ID::END == rider.characterClass ||
					!skillRiderClasses.insert(rider.characterClass).second)
				{
					return false;
				}

				skill.riders.push_back(std::move(rider));
			}

			if (hasSkillCues && !ParseVehicleSkillCues(skillValue, skill))
			{
				return false;
			}

			if (const auto* window = skillValue.Find("flightWindow"))
			{
				if (entry.vehicleId != LostArk::Shared::ANCIENT_SEA_VEHICLE_ID || skill.inputSlot != "E" ||
					!window->Is_Object() || window->Get_Object().size() != 3u || skill.vehicleClips.size() != 1u ||
					!Read_RequiredNumber(*window, "loopStartSeconds", skill.flightLoopStartSeconds) ||
					!Read_RequiredNumber(*window, "loopEndSeconds", skill.flightLoopEndSeconds) ||
					!Read_RequiredNumber(*window, "landingStartSeconds", skill.flightLandingStartSeconds) ||
					skill.flightLoopStartSeconds <= 0.f || skill.flightLoopEndSeconds <= skill.flightLoopStartSeconds ||
					skill.flightLandingStartSeconds < skill.flightLoopEndSeconds ||
					skill.flightLandingStartSeconds > 60.f)
				{
					return false;
				}
			}

			entry.skills.push_back(std::move(skill));
		}

		if (!ParseModelMaterialOverrides(value, stagedMaterials, nullptr, &entry.modelMaterialParameters))
		{
			return false;
		}

		staged.push_back(std::move(entry));
	}

	for (const auto& [asset, materials] : stagedMaterials)
	{
		(void)materials;

		if (std::none_of(
				staged.begin(),
				staged.end(),
				[&asset](const VEHICLE_ACTOR_ENTRY& vehicle)
				{
					return vehicle.modelAssetId == asset;
				}))
		{
			return false;
		}
	}

	g_Vehicles = std::move(staged);
	g_VehicleModelMaterials = std::move(stagedMaterials);

	return !g_Vehicles.empty();
}

NS_BEGIN(Client)
// 대표 호출 위치 · Effect_Tool_V2.cpp의 Register_PreviewBodyPrototype
// 입력 modelAssetId로 임시 결과 staged를 구성한다. 검증에 성공했을 때 완성한 값을 outDesc로 옮긴다.
bool_t CActorCatalog::Build_ModelLoadDescription(
	const string_view modelAssetId,
	Engine::MODEL_ASSET_LOAD_DESC& outDesc,
	string& outStatus,
	const string_view characterAssetId)
{
	if (!Initialize())
	{
		outStatus = Get_Status();
		return false;
	}

	const string asset(modelAssetId);

	if (!Is_ModelResourceId(asset))
	{
		outStatus = "Model asset is not a Resources-relative identity: " + asset;
		return false;
	}

	const auto ownsModel = [&asset](const CHARACTER_ACTOR_ENTRY& actor)
	{
		return actor.bodyModel == asset ||
			   std::find(actor.equipmentModels.begin(), actor.equipmentModels.end(), asset) !=
				   actor.equipmentModels.end() ||
			   std::find(actor.weaponModels.begin(), actor.weaponModels.end(), asset) != actor.weaponModels.end();
	};
	const CHARACTER_ACTOR_ENTRY* owner = nullptr;

	for (const auto& actor : g_Characters)
	{
		// 판단 1. 이번 순회가 찾는 자산 ID는 characterAssetId다. actor.assetId가 다른 항목에는 같은 처리를 적용하지 않는다.
		if ((!characterAssetId.empty() && actor.assetId != characterAssetId) ||
			(characterAssetId.empty() && !ownsModel(actor)))
		{
			continue;
		}

		if (owner || !ownsModel(actor) || actor.runtimeStatus != "supported")
		{
			outStatus = "Character model ownership is invalid or ambiguous: " + asset;
			return false;
		}

		owner = &actor;
	}

	if (!characterAssetId.empty() && !owner)
	{
		outStatus = "Character catalog identity is absent: " + string(characterAssetId);
		return false;
	}

	Engine::MODEL_ASSET_LOAD_DESC staged;
	staged.assetRoot = CRuntimeAssetRoot::Get_ResourceRoot();
	staged.meshPath = CRuntimeAssetRoot::Resolve(asset);

	if (staged.assetRoot.empty() || staged.meshPath.empty())
	{
		outStatus = "Model asset escaped or failed to resolve below Resources: " + asset;
		return false;
	}

	if (owner)
	{
		const auto found = owner->modelMaterialOverrides.find(asset);

		// 판단 2. found가 owner->modelMaterialOverrides의 끝 반복자와 다를 때만 찾은 항목의 값을 읽을 수 있다.
		if (found != owner->modelMaterialOverrides.end())
		{
			staged.materialOverrides = found->second;
		}
	}
	else
	{
		const auto found = g_BossModelMaterials.find(asset);
		const auto vehicle = g_VehicleModelMaterials.find(asset);
		const auto equipment = g_EquipmentModelMaterials.find(asset);
		const auto npc = g_NpcModelMaterials.find(asset);
		const unsigned int owners =
			unsigned(found != g_BossModelMaterials.end()) + unsigned(vehicle != g_VehicleModelMaterials.end()) +
			unsigned(equipment != g_EquipmentModelMaterials.end()) + unsigned(npc != g_NpcModelMaterials.end());

		if (owners > 1u)
		{
			outStatus = "Model material ownership is ambiguous: " + asset;
			return false;
		}

		if (found != g_BossModelMaterials.end())
		{
			staged.materialOverrides = found->second;
		}
		else if (vehicle != g_VehicleModelMaterials.end())
		{
			staged.materialOverrides = vehicle->second;
		}
		else if (equipment != g_EquipmentModelMaterials.end())
		{
			staged.materialOverrides = equipment->second;
		}
		else if (npc != g_NpcModelMaterials.end())
		{
			staged.materialOverrides = npc->second;
		}
	}

	outDesc = std::move(staged);
	outStatus.clear();

	return true;
}

// 대표 호출 위치 · WorldObjectTool.cpp의 CWorldObjectTool::Render_ObjectDetail
// 입력 modelAssetId로 임시 결과 staged를 구성한다. 검증에 성공했을 때 완성한 값을 outDesc로 옮긴다.
bool_t CActorCatalog::Build_DerivedModelLoadDescription(
	const string_view modelAssetId,
	const string_view materialSourceModelAssetId,
	Engine::MODEL_ASSET_LOAD_DESC& outDesc,
	string& outStatus)
{
	if (materialSourceModelAssetId.empty())
	{
		return Build_ModelLoadDescription(modelAssetId, outDesc, outStatus);
	}

	const auto target = CRuntimeAssetRoot::Resolve(modelAssetId);

	if (!Is_ModelResourceId(string(modelAssetId)) || target.empty())
	{
		outStatus = "Derived model is not a Resources-relative identity: " + string(modelAssetId);
		return false;
	}

	Engine::MODEL_ASSET_LOAD_DESC staged;

	// 판단 1. string도 materialSourceModelAssetId를 사용하므로 먼저 Build_ModelLoadDescription의 결과를 확인한다. 이 경우에는
	// false를 반환한다.
	if (!Build_ModelLoadDescription(materialSourceModelAssetId, staged, outStatus))
	{
		return false;
	}

	// 판단 2. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (staged.materialOverrides.empty())
	{
		outStatus = "Original model has no catalog material overrides: " + string(materialSourceModelAssetId);
		return false;
	}

	error_code error;

	// 판단 3. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!std::filesystem::is_regular_file(staged.meshPath, error) || error)
	{
		outStatus = "Original model resource is absent: " + string(materialSourceModelAssetId);
		return false;
	}

	for (const auto& material : staged.materialOverrides)
	{
		for (const auto& texture : material.sourceCharacterTextures)
		{
			if (!texture.path.empty() && (!std::filesystem::is_regular_file(texture.path, error) || error))
			{
				outStatus = "Original material texture is absent: " + texture.path.string();
				return false;
			}
		}
	}

	staged.meshPath = target;
	Engine::MODEL_ASSET_DATA asset;

	if (!Engine::CModelDecoderRegistry::Get().Decode(staged, asset))
	{
		outStatus = "Derived model material slots cannot be read: " + string(modelAssetId) + ": " +
					Engine::CModelDecoderRegistry::Get().Get_LastReport().error;
		return false;
	}

	for (const auto& material : staged.materialOverrides)
	{
		const auto count = std::count_if(
			asset.materials.begin(),
			asset.materials.end(),
			[&](const auto& row)
			{
				return row.name == material.materialName;
			});

		if (count != 1)
		{
			outStatus = "Derived model must retain one original material slot: " + material.materialName + " / " +
						string(modelAssetId);
			return false;
		}
	}

	outDesc = std::move(staged);
	outStatus.clear();

	return true;
}

// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_NpcTarget
// g_Npcs를 순회해 조건에 맞는 항목의 &entry를 반환한다. 찾지 못하면 nullptr다.
const Client::NPC_ACTOR_ENTRY* CActorCatalog::Find_Npc(const string_view archetypeId)
{
	if (!Initialize())
	{
		return nullptr;
	}

	// 판단 1. g_Npcs의 항목이 조건을 만족하면 &entry을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const NPC_ACTOR_ENTRY& entry : g_Npcs)
	{
		if (entry.archetypeId == archetypeId)
		{
			return &entry;
		}
	}

	return nullptr;
}

// 호출 위치 · CEffect_Tool_V2::Render_AttachWindow(Effect_Tool_V2.cpp)
// g_Npcs 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
const vector<NPC_ACTOR_ENTRY>& CActorCatalog::Get_Npcs()
{
	Initialize();
	return g_Npcs;
}

// 대표 호출 위치 · CharacterModelWorkbench.cpp의 ValidateFlightWindow
// g_Vehicles를 순회해 조건에 맞는 항목의 &entry를 반환한다. 찾지 못하면 nullptr다.
const Client::VEHICLE_ACTOR_ENTRY* CActorCatalog::Find_Vehicle(const uint32_t vehicleId)
{
	if (!Initialize())
	{
		return nullptr;
	}

	// 판단 1. g_Vehicles의 항목이 조건을 만족하면 &entry을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const VEHICLE_ACTOR_ENTRY& entry : g_Vehicles)
	{
		if (entry.vehicleId == vehicleId)
		{
			return &entry;
		}
	}

	return nullptr;
}

// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Spawn_Target
// g_Vehicles를 순회해 조건에 맞는 항목의 &entry를 반환한다. 찾지 못하면 nullptr다.
const Client::VEHICLE_ACTOR_ENTRY* CActorCatalog::Find_VehicleByArchetype(const string_view archetypeId)
{
	if (!Initialize())
	{
		return nullptr;
	}

	// 판단 1. g_Vehicles의 항목이 조건을 만족하면 &entry을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const VEHICLE_ACTOR_ENTRY& entry : g_Vehicles)
	{
		if (entry.archetypeId == archetypeId)
		{
			return &entry;
		}
	}

	return nullptr;
}

// 호출 위치 · CCharacterModelWorkbench::Refresh(CharacterModelWorkbench.cpp)
// g_Vehicles 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
const vector<VEHICLE_ACTOR_ENTRY>& CActorCatalog::Get_Vehicles()
{
	Initialize();
	return g_Vehicles;
}

// 대표 호출 위치 · ClientReplication.cpp의 CClientReplication::Apply_WorldSnapshot
// g_Monsters를 순회해 조건에 맞는 항목의 &entry를 반환한다. 찾지 못하면 nullptr다.
const Client::MONSTER_ACTOR_ENTRY* CActorCatalog::Find_Monster(const string_view archetypeId)
{
	if (!Initialize())
	{
		return nullptr;
	}

	// 판단 1. g_Monsters의 항목이 조건을 만족하면 &entry을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const MONSTER_ACTOR_ENTRY& entry : g_Monsters)
	{
		if (entry.archetypeId == archetypeId)
		{
			return &entry;
		}
	}

	return nullptr;
}

// 호출 위치 · CCharacterModelWorkbench::Refresh_Monsters(CharacterModelWorkbench.cpp)
// g_Monsters 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
const vector<MONSTER_ACTOR_ENTRY>& CActorCatalog::Get_Monsters()
{
	Initialize();
	return g_Monsters;
}

// 대표 호출 위치 · Character.cpp의 CCharacter::Initialize
// g_Characters를 순회해 조건에 맞는 항목의 &entry를 반환한다. 찾지 못하면 nullptr다.
const Client::CHARACTER_ACTOR_ENTRY* CActorCatalog::Find_Character(const CHARACTER_CLASS_ID networkClassId)
{
	if (!Initialize())
	{
		return nullptr;
	}

	// 판단 1. g_Characters의 항목이 조건을 만족하면 &entry을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const CHARACTER_ACTOR_ENTRY& entry : g_Characters)
	{
		if (entry.networkClassId == networkClassId)
		{
			return &entry;
		}
	}

	return nullptr;
}

// 대표 호출 위치 · Valtan.cpp의 CValtan::Update
// g_Bosses를 순회해 조건에 맞는 항목의 &entry를 반환한다. 찾지 못하면 nullptr다.
const Client::BOSS_ACTOR_ENTRY* CActorCatalog::Find_Boss(const string_view archetypeId)
{
	if (!Initialize())
	{
		return nullptr;
	}

	// 판단 1. g_Bosses의 항목이 조건을 만족하면 &entry을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const BOSS_ACTOR_ENTRY& entry : g_Bosses)
	{
		if (entry.archetypeId == archetypeId)
		{
			return &entry;
		}
	}

	return nullptr;
}

// 호출 위치 · CLevel_KoukuSaydonArena::Prepare_EntryRaidResources(Level_KoukuSaydonArena.cpp)
// g_Bosses 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
const vector<BOSS_ACTOR_ENTRY>& CActorCatalog::Get_Bosses()
{
	Initialize();
	return g_Bosses;
}

// 대표 호출 위치 · ParseBosses
bool_t CActorCatalog::Validate_BossWeaponSocketTransform(const BOSS_WEAPON_SOCKET_TRANSFORM& value)
{
	const auto valid = [](const float3_t& v, const float bound)
	{
		return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::abs(v.x) <= bound &&
			   std::abs(v.y) <= bound && std::abs(v.z) <= bound;
	};

	return valid(value.positionMeters, 10.f) && valid(value.rotationDegrees, 360.f);
}

// 대표 호출 위치 · ValtanBossTool_Axe.cpp의 CValtanBossTool::Save_AxeDraft
// 입력 value를 Validate_BossWeaponSocketTransform에 전달한다.
bool_t CActorCatalog::Set_ValtanWeaponSocketTransform(
	const string_view archetypeId, const BOSS_WEAPON_SOCKET_TRANSFORM& value, string& status)
{
	if ((archetypeId != "BOSS_VALTAN" && archetypeId != "BOSS_VALTAN_GHOST") ||
		!Validate_BossWeaponSocketTransform(value) || !Initialize())
	{
		status = "Axe transform requires Valtan, finite position +/-10 m and rotation +/-360 degrees.";
		return false;
	}

	for (auto& actor : g_Bosses)
	{
		// 판단 1. 이번 순회의 ID 기준은 archetypeId이다. actor.archetypeId 값이 다르면 이 항목을 건너뛴다.
		if (actor.archetypeId != archetypeId)
		{
			continue;
		}

		actor.weaponSocketTransform = value;
		status = "Applied axe transform to this Client presentation; Save persists it.";
		return true;
	}

	status = "Valtan weapon owner is unavailable.";

	return false;
}

// 대표 호출 위치 · KoukuSaydonPresentationPlayer_LogicPreview.cpp의 KoukuLogicPreview::Find_BlueCircleVisual
// boss가 null인 경우 nullptr를 반환한다. boss->combatObjectVisuals를 순회해 조건에 맞는 항목의 &visual를 반환한다. 찾지 못하면 nullptr다.
const Client::BOSS_COMBAT_OBJECT_VISUAL_ENTRY* CActorCatalog::Find_BossCombatObjectVisual(
	const string_view bossArchetypeId, const string_view combatObjectArchetypeId, const string_view clientVisualId)
{
	const BOSS_ACTOR_ENTRY* boss = Find_Boss(bossArchetypeId);

	// 판단 1. boss의 멤버 combatObjectVisuals에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == boss)
	{
		return nullptr;
	}

	// 판단 2. boss->combatObjectVisuals의 항목이 조건을 만족하면 &visual을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const BOSS_COMBAT_OBJECT_VISUAL_ENTRY& visual : boss->combatObjectVisuals)
	{
		if (visual.combatObjectArchetypeId == combatObjectArchetypeId && visual.clientVisualId == clientVisualId)
		{
			return &visual;
		}
	}

	return nullptr;
}
// 대표 호출 위치 · CActorCatalog::Find_Npc
bool_t CActorCatalog::Initialize()
{
	if (g_isInitialized)
	{
		return true;
	}

	g_Status.clear();
	DATA_JSON_VALUE characters;
	DATA_JSON_VALUE bosses;
	DATA_JSON_VALUE npcs;
	DATA_JSON_VALUE monsters;
	DATA_JSON_VALUE vehicles;

	// 판단 1. CLoader::Capture_CharacterInputs에서 이 반환값을 받으면 m_ePreparedCharacterClass 단계에 들어가기 전에 반환한다.
	if (!ReadDocument(L"Actors/CharacterCatalog.json", characters) ||
		!ReadDocument(L"Actors/BossCatalog.json", bosses) || !ReadDocument(L"Actors/NpcCatalog.json", npcs) ||
		!ReadDocument(L"Actors/MonsterCatalog.json", monsters) ||
		!ReadDocument(L"Actors/VehicleCatalog.json", vehicles) || !Parse_Characters(characters) ||
		!ParseBosses(bosses) || !Parse_Npcs(npcs) || !Parse_Monsters(monsters) || !Parse_Vehicles(vehicles))
	{
		g_Characters.clear();
		g_Bosses.clear();
		g_BossModelMaterials.clear();
		g_EquipmentModelMaterials.clear();
		g_Npcs.clear();
		g_NpcModelMaterials.clear();
		g_Monsters.clear();
		g_Vehicles.clear();
		g_VehicleModelMaterials.clear();

		if (g_Status.empty())
		{
			g_Status = "Actor catalog contract mismatch.";
		}

		return false;
	}

	g_isInitialized = true;
	g_Status = "Actor catalogs ready.";

	return true;
}

// 호출 위치 · CActorCatalog::Build_ModelLoadDescription
// g_Status에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
const string& CActorCatalog::Get_Status()
{
	return g_Status;
}

NS_END
