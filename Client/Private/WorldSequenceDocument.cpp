// 월드 시퀀스 문서를 읽고 참조·시간·배치 관계를 검증하며 편집·저장과 재생에 필요한 부분 문서를 구성한다.

#include "WorldSequenceDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "RuntimeDocument.h"
#include "GameInstance.h"
#include "Profiler.h"
#include "SourceCharacterMaterialParameters.h"
#include <cctype>
#include <charconv>
#include <new>
#include <ranges>

NS_BEGIN(WorldSequenceDocumentDetail)

constexpr const char_t* SCHEMA = "lostark.world-sequences";
constexpr uint32_t FORMAT_VERSION = 3;
constexpr uint32_t LEGACY_FORMAT_VERSION = 1;
constexpr f32_t MIN_SCALE = 0.000001f;
constexpr f32_t MIN_RUNTIME_SCALE_DETERMINANT = 0.000001f;
constexpr f32_t MAX_COMPONENT = 100000.f;
constexpr uintmax_t MAX_DOCUMENT_BYTES = 16u * 1024u * 1024u;

// 대표 호출 위치 · CWorldSequenceDocument::Validate
// 표시용 문자열의 UTF-8 시퀀스와 코드 포인트를 검증하고 제어 문자를 거절한다. 줄바꿈은 allowLineFeed를 켠 경우에만 허용한다.
bool_t Is_ValidUtf8DisplayText(const string& value, const bool_t allowLineFeed = false)
{
	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t offset = 0u; offset < value.size();)
	{
		const uint8_t first = static_cast<uint8_t>(value[offset]);

		if (first < 0x80u)
		{
			if ((first < 0x20u && !(allowLineFeed && first == 0x0au)) || 0x7fu == first)
			{
				return false;
			}

			++offset;
			continue;
		}

		size_t length = 0u;
		uint32_t codePoint = 0u;
		uint32_t minimum = 0u;

		if (first >= 0xc2u && first <= 0xdfu)
		{
			length = 2u;
			codePoint = first & 0x1fu;
			minimum = 0x80u;
		}
		else if (first >= 0xe0u && first <= 0xefu)
		{
			length = 3u;
			codePoint = first & 0x0fu;
			minimum = 0x800u;
		}
		else if (first >= 0xf0u && first <= 0xf4u)
		{
			length = 4u;
			codePoint = first & 0x07u;
			minimum = 0x10000u;
		}
		else
		{
			return false;
		}

		if (offset + length > value.size())
		{
			return false;
		}

		for (size_t index = 1u; index < length; ++index)
		{
			const uint8_t next = static_cast<uint8_t>(value[offset + index]);

			if ((next & 0xc0u) != 0x80u)
			{
				return false;
			}

			codePoint = (codePoint << 6u) | (next & 0x3fu);
		}

		if (codePoint < minimum || codePoint > 0x10ffffu || (codePoint >= 0xd800u && codePoint <= 0xdfffu))
		{
			return false;
		}

		offset += length;
	}

	return true;
}

// 호출 위치 · Read_Uint32
// 입력 숫자를 내림값과 비교해 소수 부분이 있는지 확인한다. 정수 조건을 통과한 값만 이후 처리에 사용한다.
bool_t Is_IntegerNumber(const DATA_JSON_VALUE* value)
{
	return nullptr != value && value->Is_Number() && std::isfinite(value->Get_Number()) &&
		   std::floor(value->Get_Number()) == value->Get_Number();
}

// 대표 호출 위치 · CWorldSequenceDocument::Load_Text
// keys의 원소를 검사해 모든 원소가 주어진 조건을 충족할 때 true다.
bool_t Is_ExactObject(const DATA_JSON_VALUE& value, const initializer_list<const char_t*> keys)
{
	if (!value.Is_Object() || value.Get_Object().size() != keys.size())
	{
		return false;
	}

	// 판단 1. keys의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const char_t* key : keys)
	{
		if (!value.Find(key))
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CWorldSequenceDocument::Load_Text
// value가 JSON 객체가 아닌 경우 false를 반환한다. key로 지정한 JSON 값을 객체 형식으로 읽는다.
bool_t Is_ObjectShape(
	const DATA_JSON_VALUE& value,
	const initializer_list<const char_t*> required,
	const initializer_list<const char_t*> optional)
{
	// 판단 1. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_Object())
	{
		return false;
	}

	for (const char_t* key : required)
	{
		if (nullptr == value.Find(key))
		{
			return false;
		}
	}

	// 판단 2. value.Get_Object()의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& entry : value.Get_Object())
	{
		if (std::find(required.begin(), required.end(), entry.first) == required.end() &&
			std::find(optional.begin(), optional.end(), entry.first) == optional.end())
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · CWorldSequenceDocument::Validate (value에 object.scale 전달)
// value.x, value.y, value.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
bool_t Is_BoundedFloat3(const float3_t& value)
{
	return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) &&
		   std::abs(value.x) <= MAX_COMPONENT && std::abs(value.y) <= MAX_COMPONENT &&
		   std::abs(value.z) <= MAX_COMPONENT;
}

// 대표 호출 위치 · CWorldSequenceDocument::Validate (value에 object.modelAssetId 전달)
// value에 “..”, “.wmodel” 표기를 결합해 파일 경로를 구성한다.
bool_t Is_ResourcePath(const string& value, const bool_t model)
{
	// 판단 1. value에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
	if (value.empty() || value.size() > 1024u || value.front() == '/' || value.find(':') != string::npos ||
		value.find('\\') != string::npos || !Is_ValidUtf8DisplayText(value))
	{
		return false;
	}

	istringstream parts(value);
	string part;

	while (std::getline(parts, part, '/'))
	{
		if (part.empty() || part == "." || part == "..")
		{
			return false;
		}
	}

	string extension = value.size() > 7u ? value.substr(value.size() - 7u) : string();

	for (char_t& character : extension)
	{
		character = static_cast<char_t>(std::tolower(static_cast<unsigned char>(character)));
	}

	return value.back() != '/' && (!model || extension == ".wmodel");
}

// 대표 호출 위치 · CWorldSequenceDocument::Validate
// supplied 값이 required와 다른 경우 false를 반환한다. supplied에 bit 비트를 OR해 기존 플래그를 유지하면서 해당 상태를 표시한다.
bool_t Validate_MaterialProfile(
	const WORLD_SEQUENCE_MATERIAL_PROFILE& profile, Engine::MODEL_SOURCE_CHARACTER_PARAMETERS* out = nullptr)
{
	Engine::MODEL_SOURCE_CHARACTER_PARAMETERS packed;

	if (profile.materialName.empty() || profile.materialName.size() > 63u ||
		!Is_ValidUtf8DisplayText(profile.materialName) || profile.sourceMaterial.empty() ||
		profile.sourceMaterial.size() > 512u || !Is_ValidUtf8DisplayText(profile.sourceMaterial) ||
		!SourceCharacterMaterial::Configure(profile.family, profile.parameters, packed))
	{
		return false;
	}

	for (const auto& [name, values] : profile.parameters)
	{
		for (const auto value : values)
		{
			// 판단 1. value가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			if (!std::isfinite(value) || std::abs(value) > 1000000.f)
			{
				return false;
			}
		}
	}

	const uint32_t required = packed.baseTextureMask | packed.lightTextureMask;
	uint32_t supplied = 0u;

	for (const auto& texture : profile.textures)
	{
		if (texture.expressionIndex >= Engine::SOURCE_CHARACTER_TEXTURE_COUNT ||
			!Is_ResourcePath(texture.assetId, false))
		{
			return false;
		}

		const auto bit = 1u << texture.expressionIndex;

		if ((supplied & bit) != 0u || (required & bit) == 0u)
		{
			return false;
		}

		supplied |= bit;
	}

	if (supplied != required)
	{
		return false;
	}

	if (out)
	{
		*out = packed;
	}

	return true;
}

/* Authored rows must agree with the seeded fields they replace, so a
	   document never carries two different answers for the emission count. */
// 호출 위치 · CWorldSequenceDocument::Validate
// motion.emissions가 비어 있는 경우 true를 반환한다.
bool_t Is_ValidEmissionList(const WORLD_SEQUENCE_OBJECT_MOTION& motion)
{
	// 판단 1. motion.emissions에서 처리할 원소가 하나도 없을 때 반환할 값은 true이다. 이 경우 순회를 시작할 필요가 없다.
	if (motion.emissions.empty())
	{
		return true;
	}

	if (motion.emissions.size() > 128u || motion.count != motion.emissions.size() || 0u != motion.intervalMs ||
		0.f != motion.spreadDegrees)
	{
		return false;
	}

	// 판단 2. motion.emissions의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const auto& emission : motion.emissions)
	{
		// 판단 2-1. emission.yawDegrees가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
		if (!Is_BoundedFloat3(emission.positionOffset) || !std::isfinite(emission.yawDegrees) ||
			emission.yawDegrees < -36000.f || emission.yawDegrees > 36000.f ||
			emission.startDelayMs > CWorldSequenceDocument::MAX_DURATION_MS)
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · CWorldSequenceDocument::Load_Text (outValue에 body.maxHp 전달)
// JSON 항목에서 숫자 값을 읽어 outValue에 기록한다.
bool_t Read_Uint32(const DATA_JSON_VALUE* value, uint32_t& outValue, const uint32_t maximum = UINT32_MAX)
{
	if (!Is_IntegerNumber(value) || value->Get_Number() < 0.0 || value->Get_Number() > maximum)
	{
		return false;
	}

	outValue = static_cast<uint32_t>(value->Get_Number());

	return true;
}

// 대표 호출 위치 · CWorldSequenceDocument::Load_Text (outValue에 object.modelPreScale 전달)
// JSON 항목에서 숫자 값을 읽어 outValue에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool_t Read_FiniteFloat(const DATA_JSON_VALUE* value, f32_t& outValue)
{
	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number() || !std::isfinite(value->Get_Number()))
	{
		return false;
	}

	outValue = static_cast<f32_t>(value->Get_Number());

	return std::isfinite(outValue);
}

// 대표 호출 위치 · CWorldSequenceDocument::Load_Text (outValue에 object.scale 전달)
// &values[2], outValue.z를 Read_FiniteFloat에 넘긴다.  입력 JSON 값을 배열 형식으로 읽는다.
bool_t Read_Float3(const DATA_JSON_VALUE* value, float3_t& outValue)
{
	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || 3u != value->Get_Array().size())
	{
		return false;
	}

	const auto& values = value->Get_Array();

	return Read_FiniteFloat(&values[0], outValue.x) && Read_FiniteFloat(&values[1], outValue.y) &&
		   Read_FiniteFloat(&values[2], outValue.z);
}

// 호출 위치 · CWorldSequenceDocument::Parse_TransformTrack (outValue에 parsedKey.rotationQuaternion 전달)
// 입력 JSON 값을 배열 형식으로 읽는다.
bool_t Read_Quaternion(const DATA_JSON_VALUE* value, float4_t& outValue)
{
	// 판단 1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Array() || 4u != value->Get_Array().size())
	{
		return false;
	}

	const auto& values = value->Get_Array();

	if (!Read_FiniteFloat(&values[0], outValue.x) || !Read_FiniteFloat(&values[1], outValue.y) ||
		!Read_FiniteFloat(&values[2], outValue.z) || !Read_FiniteFloat(&values[3], outValue.w))
	{
		return false;
	}

	const vector_t raw = XMLoadFloat4(&outValue);
	const f32_t length = XMVectorGetX(XMVector4Length(raw));

	// 판단 2. length가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(length) || std::abs(length - 1.f) > 0.001f)
	{
		return false;
	}

	if (outValue.w < 0.f)
	{
		outValue.x = -outValue.x;
		outValue.y = -outValue.y;
		outValue.z = -outValue.z;
		outValue.w = -outValue.w;
	}

	return true;
}

// 호출 위치 · CWorldSequenceDocument::Load_Text
// 입력 JSON 값을 문자열 형식으로 읽는다.
bool_t Parse_Uint64String(const DATA_JSON_VALUE* value, uint64_t& outValue)
{
	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_String() || value->Get_String().empty())
	{
		return false;
	}

	const string& text = value->Get_String();
	const char_t* const begin = text.data();
	const char_t* const end = begin + text.size();
	const auto result = std::from_chars(begin, end, outValue);

	return std::errc{} == result.ec && result.ptr == end && 0u != outValue;
}

// 호출 위치 · CWorldSequenceDocument::Validate (text에 binding.targetId 전달)
// text가 비어 있는 경우 false를 반환한다.
bool_t Parse_Uint64Text(const string& text, uint64_t& outValue)
{
	// 판단 1. text에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (text.empty())
	{
		return false;
	}

	const char_t* const begin = text.data();
	const char_t* const end = begin + text.size();
	const auto result = std::from_chars(begin, end, outValue);

	return std::errc{} == result.ec && result.ptr == end && 0u != outValue;
}

// 호출 위치 · CWorldSequenceDocument::Validate_TransformTrack
// rotationQuaternion.w 값을 조건식에서 대조해 허용 가능한 상태인지 검사한다.
static bool Is_BoundedComponent(const f32_t value)
{
	return std::isfinite(value) && std::abs(value) <= MAX_COMPONENT;
}

bool_t Is_FiniteTransform(const WORLD_SEQUENCE_TRANSFORM_KEY& key)
{

	if (!Is_BoundedComponent(key.positionOffset.x) || !Is_BoundedComponent(key.positionOffset.y) ||
		!Is_BoundedComponent(key.positionOffset.z) || !Is_BoundedComponent(key.scaleMultiplier.x) ||
		!Is_BoundedComponent(key.scaleMultiplier.y) || !Is_BoundedComponent(key.scaleMultiplier.z) ||
		std::abs(key.scaleMultiplier.x) < MIN_SCALE || std::abs(key.scaleMultiplier.y) < MIN_SCALE ||
		std::abs(key.scaleMultiplier.z) < MIN_SCALE)
	{
		return false;
	}

	const vector_t quaternion = XMLoadFloat4(&key.rotationQuaternion);
	const f32_t length = XMVectorGetX(XMVector4Length(quaternion));

	return std::isfinite(length) && std::abs(length - 1.f) <= 0.001f && key.rotationQuaternion.w >= 0.f;
}

// 호출 위치 · CWorldSequenceDocument::Save
// temporary에 준비한 파일을 destination 경로로 교체한다.
bool_t CommitTemporaryFile(const std::filesystem::path& destination, const std::filesystem::path& temporary)
{
	error_code existsError;

	if (std::filesystem::exists(destination, existsError) && !existsError &&
		ReplaceFileW(destination.c_str(), temporary.c_str(), nullptr, REPLACEFILE_WRITE_THROUGH, nullptr, nullptr))
	{
		return true;
	}

	return MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

// objectMotion 벡터는 JSON의 XYZ 순서와 기존 출력 정밀도를 그대로 유지한다.
static void Write_MotionVector(ofstream& output, const char_t* name, const float3_t& value)
{
	output << "        \"" << name << "\": [" << value.x << ", " << value.y << ", " << value.z << "],\n";
}

// 월드 오브젝트가 어느 부모의 어떤 앵커에 연결되는지 한 쌍으로 보관한다. 부모 이름만으로는 실제 부착점을 정할 수 없다.
struct OBJECT_HIERARCHY_NODE final
{
	const string* parent;
	const string* anchor;
};

// 계층 검사 동안 문서가 가진 부모 ID와 앵커를 차용한다. 폴더와 객체가 같은 ID 공간을 사용한다.
static bool Add_HierarchyNode(
	unordered_map<string, OBJECT_HIERARCHY_NODE>& nodes,
	const string& id,
	const string& name,
	const string& anchor,
	const string& parent)
{
	// 판단 1. CWorldSequenceDocument::Validate_ObjectHierarchy에서 이 반환값을 받으면 outStatus 값을 갱신한다.
	if (!CWorldSequenceDocument::Is_ValidStableId(id) || name.empty() || name.size() > 128u ||
		!Is_ValidUtf8DisplayText(name) || (anchor != "WORLD" && anchor != "PLAYER" && anchor != "BOSS") ||
		(!parent.empty() && !CWorldSequenceDocument::Is_ValidStableId(parent)))
	{
		return false;
	}

	return nodes.emplace(id, OBJECT_HIERARCHY_NODE{&parent, &anchor}).second;
}

static bool Uses_ObjectResource(const WORLD_SEQUENCE_INSTANCE& instance, const string& objectId)
{
	for (const auto& binding : instance.bindings)
	{
		// 판단 1. CWorldSequenceDocument::Build_PlaybackSubset에서 이 반환값을 받으면 pending.push_back 단계를 실행한다.
		if (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE && binding.targetId == objectId)
		{
			return true;
		}
	}

	return false;
}
NS_END

using namespace WorldSequenceDocumentDetail;

NS_BEGIN(Client)

// Loader와 레벨 재진입은 원문 없이 게시된 시퀀스를 읽는다. 검증은 편집기와 공유한다.
bool_t CWorldSequenceDocument::Load_Runtime(
	const std::filesystem::path& path,
	const string& expectedAreaId,
	const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
	const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
	string& outStatus)
{
	DATA_JSON_VALUE root;

	// 판단 1. Load_Root도 root를 사용하므로 먼저 Load_MapLayer의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CRuntimeDocument::Load_MapLayer(path, root))
	{
		outStatus = "Invalid or missing world sequence binary: " + CRuntimeDocument::Get_MapLayerPath(path).string();
		return false;
	}

	return Load_Root(root, expectedAreaId, availablePlacements, availableDeployPlacements, outStatus);
}

// path 경로를 바이너리 스트림 input으로 열어 읽는다.
bool_t CWorldSequenceDocument::Load(
	const std::filesystem::path& path,
	const string& expectedAreaId,
	const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
	const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
	string& outStatus)
{
	// CProfilerScope loadScope(CGameInstance::Get().Get_Profiler(), "WorldSequence.Document.Load");
	error_code existsError;

	if (!std::filesystem::exists(path, existsError))
	{
		if (existsError)
		{
			outStatus = "Could not inspect world sequence document";
			return false;
		}

		Reset_Empty(expectedAreaId);
		outStatus = "No world sequence document; starting empty";
		return true;
	}

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!std::filesystem::is_regular_file(path, existsError) || existsError)
	{
		outStatus = "World sequence document is not a regular file";
		return false;
	}

	const uintmax_t fileBytes = std::filesystem::file_size(path, existsError);

	if (existsError || fileBytes > MAX_DOCUMENT_BYTES)
	{
		outStatus = existsError ? "Could not inspect world sequence document size"
								: "World sequence document exceeds the 16 MiB parse limit";
		return false;
	}

	ifstream input(path, std::ios::binary);

	if (!input)
	{
		outStatus = "Could not open world sequence document file";
		return false;
	}

	string text;

	try
	{
		text.resize(static_cast<size_t>(fileBytes));
	}
	catch (const std::bad_alloc&)
	{
		outStatus = "Could not allocate bounded world sequence input";
		return false;
	}

	if (!text.empty())
	{
		input.read(text.data(), static_cast<std::streamsize>(text.size()));
	}

	if (input.bad() || input.gcount() != static_cast<std::streamsize>(text.size()) ||
		std::char_traits<char_t>::eof() != input.peek())
	{
		outStatus = "World sequence document changed or failed while reading";
		return false;
	}

	return Load_Text(text, expectedAreaId, availablePlacements, availableDeployPlacements, outStatus);
}

// 호출 위치 · CWorldSequenceDocument::Load
// text를 JSON 값 root으로 해석한다. 결과의 "schema", "formatVersion", "areaId" 필드를 확인한다.
bool_t CWorldSequenceDocument::Load_Text(
	const string_view text,
	const string& expectedAreaId,
	const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
	const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
	string& outStatus)
{
	// 판단 1. Load_Root 호출에 필요한 text의 조건을 먼저 확인한다. text.size() > MAX_DOCUMENT_BYTES인 경우에는 false를 반환한다.
	if (text.size() > MAX_DOCUMENT_BYTES)
	{
		outStatus = "World sequence document exceeds the 16 MiB parse limit";
		return false;
	}

	DATA_JSON_VALUE root;
	string parseError;
	bool_t parsed = false;
	{
		// CProfilerScope parseScope(CGameInstance::Get().Get_Profiler(), "WorldSequence.Document.Parse");
		parsed = CDataJson::Parse(text, root, parseError);
	}

	if (!parsed)
	{
		outStatus = "World sequence JSON root is invalid: " + parseError;
		return false;
	}

	return Load_Root(root, expectedAreaId, availablePlacements, availableDeployPlacements, outStatus);
}

bool_t CWorldSequenceDocument::Load_Root(
	const DATA_JSON_VALUE& root,
	const string& expectedAreaId,
	const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
	const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
	string& outStatus)
{
	if (!Is_ObjectShape(
			root,
			{"schema", "formatVersion", "areaId", "revision", "templates", "instances"},
			{"objectResources", "objectFolders"}))
	{
		outStatus = "World sequence root is invalid";
		return false;
	}

	const DATA_JSON_VALUE* schema = root.Find("schema");
	const DATA_JSON_VALUE* version = root.Find("formatVersion");
	const DATA_JSON_VALUE* areaId = root.Find("areaId");
	const DATA_JSON_VALUE* revision = root.Find("revision");
	const DATA_JSON_VALUE* templates = root.Find("templates");
	const DATA_JSON_VALUE* instances = root.Find("instances");
	uint32_t parsedFormatVersion = 0;
	uint32_t parsedRevision = 0;

	// 판단 1. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == schema || !schema->Is_String() || schema->Get_String() != SCHEMA ||
		!Read_Uint32(version, parsedFormatVersion) ||
		(parsedFormatVersion < LEGACY_FORMAT_VERSION || parsedFormatVersion > FORMAT_VERSION) || nullptr == areaId ||
		!areaId->Is_String() || areaId->Get_String() != expectedAreaId || !Read_Uint32(revision, parsedRevision) ||
		0u == parsedRevision || nullptr == templates || !templates->Is_Array() ||
		templates->Get_Array().size() > MAX_TEMPLATE_COUNT || nullptr == instances || !instances->Is_Array() ||
		instances->Get_Array().size() > MAX_INSTANCE_COUNT)
	{
		outStatus = "World sequence header is invalid or belongs to another Area";
		return false;
	}

	CWorldSequenceDocument staged;
	staged.m_AreaId = expectedAreaId;
	staged.m_iRevision = parsedRevision;

	if (const auto* folders = root.Find("objectFolders"))
	{
		// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 folders의 JSON 형식을 먼저 확인한다.
		if (parsedFormatVersion != 3u || !folders->Is_Array() || folders->Get_Array().size() > MAX_INSTANCE_COUNT)
		{
			outStatus = "World object folder list is invalid";
			return false;
		}

		// 판단 3. staged.m_ObjectFolders에 넣을 값은 folders->Get_Array()의 각 항목에서 가져온다.
		for (const auto& row : folders->Get_Array())
		{
			if (!Is_ObjectShape(row, {"folderId", "displayName"}, {"anchorKind", "parentId"}) ||
				!row.Find("folderId")->Is_String() || !row.Find("displayName")->Is_String())
			{
				outStatus = "World object folder fields are invalid";
				return false;
			}

			WORLD_SEQUENCE_OBJECT_FOLDER folder;
			folder.folderId = row.Find("folderId")->Get_String();
			folder.displayName = row.Find("displayName")->Get_String();

			for (const char_t* key : {"anchorKind", "parentId"})
			{
				if (const auto* value = row.Find(key))
				{
					// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
					if (!value->Is_String())
					{
						outStatus = "World object folder anchor and parent must be text";
						return false;
					}

					(string(key) == "anchorKind" ? folder.anchorKind : folder.parentId) = value->Get_String();
				}
			}

			staged.m_ObjectFolders.push_back(std::move(folder));
		}
	}

	const DATA_JSON_VALUE* objects = root.Find("objectResources");

	if ((parsedFormatVersion < 3u && nullptr != objects) ||
		(parsedFormatVersion == 3u &&
		 (nullptr == objects || !objects->Is_Array() || objects->Get_Array().size() > MAX_INSTANCE_COUNT)))
	{
		outStatus = "World object resource list is invalid";
		return false;
	}

	// 판단 4. objects의 참조를 얻은 경우에만 멤버 Get_Array에 접근한다.
	if (nullptr != objects)
	{
		// 판단 4-1. objects->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& row : objects->Get_Array())
		{
			WORLD_SEQUENCE_OBJECT_RESOURCE object;

			if (!Is_ObjectShape(
					row,
					{"objectId", "displayName", "modelAssetId", "modelPreScale", "animated", "scale"},
					{"diffuseTextureAssetId",
					 "sequenceInstanceId",
					 "anchorKind",
					 "defaultMotionInstanceId",
					 "anchorBossArchetypeId",
					 "anchorBone",
					 "materialProfile",
					 "materialSourceModelAssetId",
					 "mapMaterialBindings",
					 "motionInstanceIds",
					 "combatBody",
					 "animationSetAssetId",
					 "presentationBossArchetypeId",
					 "parentId"}) ||
				!row.Find("objectId")->Is_String() || !row.Find("displayName")->Is_String() ||
				!row.Find("modelAssetId")->Is_String() || !row.Find("animated")->Is_Boolean() ||
				!Read_FiniteFloat(row.Find("modelPreScale"), object.modelPreScale) ||
				!Read_Float3(row.Find("scale"), object.scale))
			{
				outStatus = "World object resource fields are invalid";
				return false;
			}

			object.objectId = row.Find("objectId")->Get_String();
			object.displayName = row.Find("displayName")->Get_String();

			if (const auto* parent = row.Find("parentId"))
			{
				// 판단 4-1-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 parent의 JSON 형식을 먼저 확인한다.
				if (!parent->Is_String())
				{
					outStatus = "World object parent ID must be text";
					return false;
				}

				object.parentId = parent->Get_String();
			}

			object.modelAssetId = row.Find("modelAssetId")->Get_String();
			object.animated = row.Find("animated")->Get_Boolean();

			if (const auto* value = row.Find("combatBody"))
			{
				WORLD_SEQUENCE_COMBAT_BODY body;

				if (!Is_ObjectShape(*value, {"maxHp", "localCenterM", "halfExtentsM", "lifetimePolicy"}, {"shape"}) ||
					!Read_Uint32(value->Find("maxHp"), body.maxHp, 1000000000u) ||
					!Read_Float3(value->Find("localCenterM"), body.localCenterM) ||
					!Read_Float3(value->Find("halfExtentsM"), body.halfExtentsM) ||
					!value->Find("lifetimePolicy")->Is_String())
				{
					outStatus = "Invalid World Object combat body";
					return false;
				}

				if (const auto* shape = value->Find("shape"))
				{
					if (!shape->Is_String())
					{
						outStatus = "World Object combat shape must be text";
						return false;
					}

					body.shape = shape->Get_String();
				}

				body.lifetimePolicy = value->Find("lifetimePolicy")->Get_String();
				object.combatBody = std::move(body);
			}

			if (const auto* members = row.Find("motionInstanceIds"))
			{
				if (!members->Is_Array() || members->Get_Array().empty() || members->Get_Array().size() > 32u)
				{
					outStatus = "Object group requires 1..32 motion instance IDs";
					return false;
				}

				// 판단 4-1-2. object.motionInstanceIds에 넣을 값은 members->Get_Array()의 각 항목에서 가져온다.
				for (const auto& member : members->Get_Array())
				{
					// 판단 4-1-2-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 member의 JSON 형식을 먼저 확인한다.
					if (!member.Is_String())
					{
						outStatus = "Object group member ID must be text";
						return false;
					}

					object.motionInstanceIds.push_back(member.Get_String());
				}
			}

			if (const auto* motion = row.Find("defaultMotionInstanceId"))
			{
				if (!motion->Is_String())
				{
					outStatus = "Default Motion instance ID must be text";
					return false;
				}

				object.defaultMotionInstanceId = motion->Get_String();
			}

			if (const auto* anchor = row.Find("anchorKind"))
			{
				if (!anchor->Is_String())
				{
					outStatus = "World object resource anchor must be WORLD, PLAYER or BOSS";
					return false;
				}

				object.anchorKind = anchor->Get_String();
			}

			for (const char_t* key : {"anchorBossArchetypeId", "anchorBone"})
			{
				const auto* field = row.Find(key);

				// 판단 4-1-3. field의 멤버 Is_String에 접근하려면 대상이 있어야 한다. 대상이 없으면 다음 항목으로 넘어간다.
				if (!field)
				{
					continue;
				}

				if (!field->Is_String())
				{
					outStatus = "World object boss anchor fields must be text";
					return false;
				}

				(string(key) == "anchorBone" ? object.anchorBone : object.anchorBossArchetypeId) = field->Get_String();
			}

			for (const char_t* key : {"diffuseTextureAssetId", "sequenceInstanceId"})
			{
				const auto* field = row.Find(key);

				if (nullptr == field)
				{
					continue;
				}

				if (!field->Is_String())
				{
					outStatus = "Invalid world object optional path/reference";
					return false;
				}

				(string(key) == "sequenceInstanceId" ? object.sequenceInstanceId : object.diffuseTextureAssetId) =
					field->Get_String();
			}

			if (const auto* source = row.Find("materialSourceModelAssetId"))
			{
				if (!source->Is_String() || !Is_ResourcePath(source->Get_String(), true))
				{
					outStatus = "Invalid world object material source model: " + object.objectId;
					return false;
				}

				object.materialSourceModelAssetId = source->Get_String();
			}

			if (const auto* animationSet = row.Find("animationSetAssetId"))
			{
				if (!animationSet->Is_String() || !Is_ResourcePath(animationSet->Get_String(), true))
				{
					outStatus = "Invalid world object animation set: " + object.objectId;
					return false;
				}

				object.animationSetAssetId = animationSet->Get_String();
			}

			if (const auto* presentation = row.Find("presentationBossArchetypeId"))
			{
				if (!presentation->Is_String())
				{
					outStatus = "Invalid world object presentation boss: " + object.objectId;
					return false;
				}

				object.presentationBossArchetypeId = presentation->Get_String();
			}

			if (const auto* bindings = row.Find("mapMaterialBindings"))
			{
				if (!bindings->Is_Array() || bindings->Get_Array().size() > 64u)
				{
					outStatus = "Invalid world object map material bindings";
					return false;
				}

				for (const auto& binding : bindings->Get_Array())
				{
					if (!Is_ObjectShape(
							binding,
							{"materialName", "sourceAssetId", "sourceMaterialName"},
							{"diffuseTextureAssetId", "unlit"}) ||
						!binding.Find("materialName")->Is_String() || !binding.Find("sourceAssetId")->Is_String() ||
						!binding.Find("sourceMaterialName")->Is_String())
					{
						outStatus = "Invalid world object map material binding";
						return false;
					}

					WORLD_SEQUENCE_MAP_MATERIAL_BINDING material;
					material.materialName = binding.Find("materialName")->Get_String();
					material.sourceAssetId = binding.Find("sourceAssetId")->Get_String();
					material.sourceMaterialName = binding.Find("sourceMaterialName")->Get_String();

					if (const auto* diffuse = binding.Find("diffuseTextureAssetId"))
					{
						if (!diffuse->Is_String() || !Is_ResourcePath(diffuse->Get_String(), false))
						{
							outStatus = "Invalid map material diffuse texture";
							return false;
						}

						material.diffuseTextureAssetId = diffuse->Get_String();
					}

					if (const auto* unlit = binding.Find("unlit"))
					{
						if (!unlit->Is_Boolean())
						{
							outStatus = "Invalid map material unlit flag";
							return false;
						}

						material.unlit = unlit->Get_Boolean();
					}

					object.mapMaterialBindings.push_back(std::move(material));
				}
			}

			if (const auto* value = row.Find("materialProfile"))
			{
				WORLD_SEQUENCE_MATERIAL_PROFILE profile;

				if (!Is_ExactObject(*value, {"materialName", "sourceMaterial", "family", "parameters", "textures"}) ||
					!value->Find("materialName")->Is_String() || !value->Find("sourceMaterial")->Is_String() ||
					!value->Find("family")->Is_String() || !value->Find("textures")->Is_Array() ||
					!SourceCharacterMaterial::Read(*value->Find("parameters"), profile.parameters))
				{
					outStatus = "Invalid world object material profile: " + object.objectId;
					return false;
				}

				profile.materialName = value->Find("materialName")->Get_String();
				profile.sourceMaterial = value->Find("sourceMaterial")->Get_String();
				profile.family = value->Find("family")->Get_String();

				for (const auto& texture : value->Find("textures")->Get_Array())
				{
					WORLD_SEQUENCE_MATERIAL_TEXTURE input;

					if (!Is_ExactObject(texture, {"expressionIndex", "assetId", "colorSpace"}) ||
						!Read_Uint32(texture.Find("expressionIndex"), input.expressionIndex) ||
						!texture.Find("assetId")->Is_String() || !texture.Find("colorSpace")->Is_String() ||
						(texture.Find("colorSpace")->Get_String() != "srgb" &&
						 texture.Find("colorSpace")->Get_String() != "linear"))
					{
						outStatus = "Invalid world object material texture: " + object.objectId;
						return false;
					}

					input.assetId = texture.Find("assetId")->Get_String();
					input.srgb = texture.Find("colorSpace")->Get_String() == "srgb";
					profile.textures.push_back(std::move(input));
				}

				if (!Validate_MaterialProfile(profile))
				{
					outStatus = "World object material input contract failed: " + object.objectId;
					return false;
				}

				object.materialProfile = std::move(profile);
			}

			staged.m_ObjectResources.push_back(std::move(object));
		}
	}

	// 판단 5. templates->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& templateValue : templates->Get_Array())
	{
		const bool_t validTemplateShape =
			LEGACY_FORMAT_VERSION == parsedFormatVersion
				? Is_ExactObject(
					  templateValue,
					  {"sequenceId", "displayName", "category", "durationMs", "interpolation", "tracks"})
				: Is_ObjectShape(
					  templateValue,
					  {"sequenceId",
					   "displayName",
					   "category",
					   "durationMs",
					   "interpolation",
					   "tracks",
					   "animationTracks"},
					  {"objectMotion",
					   "effectTracks",
					   "colliderTracks",
					   "soundTracks",
					   "subtitleTracks",
					   "materialTracks"});

		if (!validTemplateShape)
		{
			outStatus = "World sequence template shape is invalid";
			return false;
		}

		const DATA_JSON_VALUE* sequenceId = templateValue.Find("sequenceId");
		const DATA_JSON_VALUE* displayName = templateValue.Find("displayName");
		const DATA_JSON_VALUE* category = templateValue.Find("category");
		const DATA_JSON_VALUE* interpolation = templateValue.Find("interpolation");
		const DATA_JSON_VALUE* tracks = templateValue.Find("tracks");
		const DATA_JSON_VALUE* animationTracks = templateValue.Find("animationTracks");
		WORLD_SEQUENCE_TEMPLATE parsedTemplate;

		// 판단 5-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 sequenceId의 JSON 형식을 먼저 확인한다.
		// 실패 조건 1. 월드 시퀀스의 ID와 필수 자료형이 있어야 템플릿을 만들 수 있다.
		// 실패 조건 2. 문서 버전별로 요구하는 필드가 달라 지원 버전에 맞는 조건을 적용한다.
		if (nullptr == sequenceId || !sequenceId->Is_String() || nullptr == displayName || !displayName->Is_String() ||
			nullptr == category || !category->Is_String() ||
			!Read_Uint32(templateValue.Find("durationMs"), parsedTemplate.durationMs, MAX_DURATION_MS) ||
			nullptr == interpolation || !interpolation->Is_String() ||
			!Try_ParseInterpolation(interpolation->Get_String(), parsedTemplate.interpolation) || nullptr == tracks ||
			!tracks->Is_Array() || tracks->Get_Array().size() > MAX_TRACK_COUNT ||
			(2u <= parsedFormatVersion &&
			 (nullptr == animationTracks || !animationTracks->Is_Array() ||
			  animationTracks->Get_Array().size() > MAX_TRACK_COUNT ||
			  tracks->Get_Array().size() + animationTracks->Get_Array().size() > MAX_TRACK_COUNT)))
		{
			outStatus = "World sequence template fields are invalid";
			return false;
		}

		parsedTemplate.sequenceId = sequenceId->Get_String();
		parsedTemplate.displayName = displayName->Get_String();
		parsedTemplate.category = category->Get_String();

		if (const DATA_JSON_VALUE* motion = templateValue.Find("objectMotion"))
		{
			auto& value = parsedTemplate.objectMotion;

			// 실패 조건 1. 객체 모션은 이를 지원하는 문서 버전에서만 허용한다.
			// 실패 조건 2. 종류와 타이밍·다음 모션 연결 정보를 지정 형식으로 읽어야 실행할 수 있다.
			if (parsedFormatVersion < 3u ||
				!Is_ObjectShape(
					*motion,
					{"velocity",
					 "acceleration",
					 "angularVelocityDegrees",
					 "revolutionDegreesPerSecond",
					 "revolutionOffset",
					 "count",
					 "intervalMs",
					 "spreadDegrees",
					 "seed"},
					{"spawnHalfExtents", "emissions"}) ||
				!Read_Float3(motion->Find("velocity"), value.velocity) ||
				!Read_Float3(motion->Find("acceleration"), value.acceleration) ||
				!Read_Float3(motion->Find("angularVelocityDegrees"), value.angularVelocityDegrees) ||
				!Read_Float3(motion->Find("revolutionDegreesPerSecond"), value.revolutionDegreesPerSecond) ||
				!Read_Float3(motion->Find("revolutionOffset"), value.revolutionOffset) ||
				(motion->Find("spawnHalfExtents") &&
				 !Read_Float3(motion->Find("spawnHalfExtents"), value.spawnHalfExtents)) ||
				!Read_Uint32(motion->Find("count"), value.count, 128u) ||
				!Read_Uint32(motion->Find("intervalMs"), value.intervalMs, MAX_DURATION_MS) ||
				!Read_FiniteFloat(motion->Find("spreadDegrees"), value.spreadDegrees) ||
				!Read_Uint32(motion->Find("seed"), value.seed))
			{
				outStatus = "World object motion is invalid";
				return false;
			}

			if (const DATA_JSON_VALUE* emissions = motion->Find("emissions"))
			{
				if (!emissions->Is_Array() || emissions->Get_Array().size() > 128u)
				{
					outStatus = "World object emissions are invalid";
					return false;
				}

				// 판단 5-2. value.emissions에 넣을 값은 emissions->Get_Array()의 각 항목에서 가져온다.
				for (const DATA_JSON_VALUE& emissionValue : emissions->Get_Array())
				{
					WORLD_SEQUENCE_OBJECT_EMISSION emission;

					if (!Is_ExactObject(emissionValue, {"positionOffset", "yawDegrees", "startDelayMs"}) ||
						!Read_Float3(emissionValue.Find("positionOffset"), emission.positionOffset) ||
						!Read_FiniteFloat(emissionValue.Find("yawDegrees"), emission.yawDegrees) ||
						!Read_Uint32(emissionValue.Find("startDelayMs"), emission.startDelayMs, MAX_DURATION_MS))
					{
						outStatus = "World object emission row is invalid";
						return false;
					}

					value.emissions.push_back(emission);
				}
			}
		}

		for (const DATA_JSON_VALUE& trackValue : tracks->Get_Array())
		{
			WORLD_SEQUENCE_TRACK parsedTrack;

			if (!Parse_TransformTrack(trackValue, parsedTemplate.durationMs, parsedTrack, outStatus))
			{
				return false;
			}

			parsedTemplate.tracks.push_back(std::move(parsedTrack));
		}

		if (2u <= parsedFormatVersion)
		{
			// 판단 5-3. animationTracks->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
			for (const DATA_JSON_VALUE& trackValue : animationTracks->Get_Array())
			{
				if (!Is_ObjectShape(
						trackValue,
						{"slotId", "clipName", "playbackRate", "loop", "holdLastFrame"},
						{"startMs", "displayName", "sourceStartMs", "sourceEndMs"}))
				{
					outStatus = "World sequence animation track shape is invalid";
					return false;
				}

				const DATA_JSON_VALUE* slotId = trackValue.Find("slotId");
				const DATA_JSON_VALUE* clipName = trackValue.Find("clipName");
				const DATA_JSON_VALUE* trackDisplayName = trackValue.Find("displayName");
				const DATA_JSON_VALUE* loop = trackValue.Find("loop");
				const DATA_JSON_VALUE* holdLastFrame = trackValue.Find("holdLastFrame");
				WORLD_SEQUENCE_ANIMATION_TRACK parsedTrack;

				// 판단 5-3-1. slotId의 멤버 Get_String에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (nullptr == slotId || !slotId->Is_String() || nullptr == clipName || !clipName->Is_String() ||
					(nullptr != trackDisplayName && !trackDisplayName->Is_String()) ||
					!Read_FiniteFloat(trackValue.Find("playbackRate"), parsedTrack.playbackRate) || nullptr == loop ||
					!loop->Is_Boolean() || nullptr == holdLastFrame || !holdLastFrame->Is_Boolean())
				{
					outStatus = "World sequence animation track fields are invalid";
					return false;
				}

				const DATA_JSON_VALUE* startMs = trackValue.Find("startMs");

				// 판단 5-3-2. Read_Uint32도 MAX_DURATION_MS를 사용하므로 먼저 Read_Uint32의 결과를 확인한다. 이 경우에는 false를 반환한다.
				if (nullptr != startMs && !Read_Uint32(startMs, parsedTrack.startMs, MAX_DURATION_MS))
				{
					outStatus = "World sequence animation track start is invalid";
					return false;
				}

				if (const auto* sourceStart = trackValue.Find("sourceStartMs"))
				{
					if (!Read_Uint32(sourceStart, parsedTrack.sourceStartMs, MAX_DURATION_MS))
					{
						outStatus = "World sequence animation source start is invalid";
						return false;
					}
				}

				if (const auto* sourceEnd = trackValue.Find("sourceEndMs"))
				{
					if (!Read_Uint32(sourceEnd, parsedTrack.sourceEndMs, MAX_DURATION_MS))
					{
						outStatus = "World sequence animation source end is invalid";
						return false;
					}
				}

				parsedTrack.slotId = slotId->Get_String();
				parsedTrack.clipName = clipName->Get_String();

				// 판단 5-3-3. trackDisplayName의 참조를 얻은 경우에만 멤버 Get_String에 접근한다.
				if (nullptr != trackDisplayName)
				{
					parsedTrack.displayName = trackDisplayName->Get_String();
				}

				parsedTrack.loop = loop->Get_Boolean();
				parsedTrack.holdLastFrame = holdLastFrame->Get_Boolean();
				parsedTemplate.animationTracks.push_back(std::move(parsedTrack));
			}
		}

		if (const auto* materials = templateValue.Find("materialTracks"))
		{
			if (parsedFormatVersion < 3u || !materials->Is_Array() || materials->Get_Array().size() > MAX_TRACK_COUNT)
			{
				outStatus = "World materialTracks must be a bounded v3 array";
				return false;
			}

			for (const auto& row : materials->Get_Array())
			{
				WORLD_SEQUENCE_MATERIAL_TRACK track;

				if (!Is_ObjectShape(row, {"slotId", "materialName", "curves"}, {}) ||
					!row.Find("slotId")->Is_String() || !row.Find("materialName")->Is_String() ||
					!row.Find("curves")->Is_Array() || row.Find("curves")->Get_Array().size() > 64u)
				{
					outStatus = "World material track fields are invalid";
					return false;
				}

				track.slotId = row.Find("slotId")->Get_String();
				track.materialName = row.Find("materialName")->Get_String();

				for (const auto& curve : row.Find("curves")->Get_Array())
				{
					WORLD_SEQUENCE_MATERIAL_CURVE parsed;

					if (!Is_ObjectShape(curve, {"parameter", "keys"}, {}) || !curve.Find("parameter")->Is_String() ||
						!curve.Find("keys")->Is_Array() || curve.Find("keys")->Get_Array().size() > 4096u)
					{
						outStatus = "World material curve fields are invalid";
						return false;
					}

					parsed.parameter = curve.Find("parameter")->Get_String();

					for (const auto& key : curve.Find("keys")->Get_Array())
					{
						WORLD_SEQUENCE_MATERIAL_KEY sample;

						if (!Is_ObjectShape(key, {"timeMs", "value", "interpolation"}, {}) ||
							!Read_Uint32(key.Find("timeMs"), sample.timeMs, MAX_DURATION_MS) ||
							!key.Find("interpolation")->Is_String() || !key.Find("value")->Is_Array() ||
							key.Find("value")->Get_Array().size() != 4u)
						{
							outStatus = "World material key fields are invalid";
							return false;
						}

						const auto& mode = key.Find("interpolation")->Get_String();

						if (mode != "LINEAR" && mode != "CONSTANT")
						{
							outStatus = "World material interpolation is invalid";
							return false;
						}

						sample.constant = mode == "CONSTANT";

						for (size_t axis = 0u; axis < 4u; ++axis)
						{
							if (!Read_FiniteFloat(&key.Find("value")->Get_Array()[axis], sample.value[axis]))
							{
								outStatus = "World material value is not finite";
								return false;
							}
						}

						parsed.keys.push_back(sample);
					}

					track.curves.push_back(std::move(parsed));
				}

				parsedTemplate.materialTracks.push_back(std::move(track));
			}
		}

		if (const auto* effects = templateValue.Find("effectTracks"))
		{
			if (parsedFormatVersion < 3u || !effects->Is_Array() || effects->Get_Array().size() > MAX_TRACK_COUNT)
			{
				outStatus = "World Object effectTracks must be a bounded v3 array";
				return false;
			}

			for (const auto& row : effects->Get_Array())
			{
				WORLD_SEQUENCE_EFFECT_TRACK effect;

				if (!Is_ObjectShape(
						row,
						{"effectTrackId",
						 "slotId",
						 "resourceKind",
						 "resourceId",
						 "timing",
						 "startMs",
						 "durationMs",
						 "positionOffset",
						 "rotationDegrees",
						 "scale"},
						{"followObject",
						 "inheritObjectRotation",
						 "bone",
						 "fitEffectToDuration",
						 "loopEffectToDuration"}))
				{
					outStatus = "World Object effect track shape is invalid";
					return false;
				}

				for (const char* key : {"effectTrackId", "slotId", "resourceKind", "resourceId", "timing"})
				{
					if (!row.Find(key)->Is_String())
					{
						outStatus = "World Object effect identity must be text";
						return false;
					}
				}

				effect.effectTrackId = row.Find("effectTrackId")->Get_String();
				effect.slotId = row.Find("slotId")->Get_String();
				effect.resourceKind = row.Find("resourceKind")->Get_String();
				effect.resourceId = row.Find("resourceId")->Get_String();
				effect.timing = row.Find("timing")->Get_String();

				if (const auto* fit = row.Find("fitEffectToDuration"))
				{
					if (!fit->Is_Boolean())
					{
						outStatus = "World Object effect fit must be boolean";
						return false;
					}

					effect.fitEffectToDuration = fit->Get_Boolean();
				}

				if (const auto* loop = row.Find("loopEffectToDuration"))
				{
					if (!loop->Is_Boolean())
					{
						outStatus = "World Object effect loop must be boolean";
						return false;
					}

					effect.loopEffectToDuration = loop->Get_Boolean();
				}

				if (const auto* follow = row.Find("followObject"))
				{
					if (!follow->Is_Boolean())
					{
						outStatus = "World Object effect followObject must be boolean";
						return false;
					}

					effect.followObject = follow->Get_Boolean();
				}

				if (const auto* inherit = row.Find("inheritObjectRotation"))
				{
					if (!inherit->Is_Boolean())
					{
						outStatus = "World Object effect inheritObjectRotation must be boolean";
						return false;
					}

					effect.inheritObjectRotation = inherit->Get_Boolean();
				}

				if (const auto* bone = row.Find("bone"))
				{
					if (!bone->Is_String())
					{
						outStatus = "World Object effect bone must be text";
						return false;
					}

					effect.bone = bone->Get_String();
				}

				if (!Read_Uint32(row.Find("startMs"), effect.startMs, MAX_DURATION_MS) ||
					!Read_Uint32(row.Find("durationMs"), effect.durationMs, MAX_DURATION_MS) ||
					!Read_Float3(row.Find("positionOffset"), effect.positionOffset) ||
					!Read_Float3(row.Find("rotationDegrees"), effect.rotationDegrees) ||
					!Read_Float3(row.Find("scale"), effect.scale))
				{
					outStatus = "World Object effect timing or transform is invalid";
					return false;
				}

				parsedTemplate.effectTracks.push_back(std::move(effect));
			}
		}

		if (const auto* colliders = templateValue.Find("colliderTracks"))
		{
			if (parsedFormatVersion < 3u || !colliders->Is_Array() || colliders->Get_Array().size() > MAX_TRACK_COUNT)
			{
				outStatus = "World Object colliderTracks must be a bounded v3 array";
				return false;
			}

			for (const auto& row : colliders->Get_Array())
			{
				WORLD_SEQUENCE_COLLIDER_TRACK collider;

				if (!Is_ObjectShape(
						row,
						{"colliderTrackId",
						 "slotId",
						 "startMs",
						 "durationMs",
						 "positionOffset",
						 "halfExtents",
						 "yawDegrees",
						 "behavior",
						 "damagePercent",
						 "gripLocalOffset"},
						{"attachmentBone", "shape"}))
				{
					outStatus = "World Object collider track shape is invalid";
					return false;
				}

				for (const char* key : {"colliderTrackId", "slotId", "behavior"})
				{
					if (!row.Find(key)->Is_String())
					{
						outStatus = "World Object collider identity must be text";
						return false;
					}
				}

				collider.colliderTrackId = row.Find("colliderTrackId")->Get_String();
				collider.slotId = row.Find("slotId")->Get_String();
				collider.behavior = row.Find("behavior")->Get_String();

				if (const auto* shape = row.Find("shape"))
				{
					if (!shape->Is_String())
					{
						outStatus = "World Object collider shape must be text";
						return false;
					}

					collider.shape = shape->Get_String();
				}

				if (const auto* bone = row.Find("attachmentBone"))
				{
					if (!bone->Is_String())
					{
						outStatus = "World Object collider attachmentBone must be text";
						return false;
					}

					collider.attachmentBone = bone->Get_String();
				}

				if (!Read_Uint32(row.Find("startMs"), collider.startMs, MAX_DURATION_MS) ||
					!Read_Uint32(row.Find("durationMs"), collider.durationMs, MAX_DURATION_MS) ||
					!Read_Float3(row.Find("positionOffset"), collider.positionOffset) ||
					!Read_Float3(row.Find("halfExtents"), collider.halfExtents) ||
					!Read_Float3(row.Find("gripLocalOffset"), collider.gripLocalOffset) ||
					!row.Find("yawDegrees")->Is_Number() || !row.Find("damagePercent")->Is_Number())
				{
					outStatus = "World Object collider timing or values are invalid";
					return false;
				}

				collider.yawDegrees = static_cast<f32_t>(row.Find("yawDegrees")->Get_Number());
				collider.damagePercent = static_cast<f32_t>(row.Find("damagePercent")->Get_Number());
				parsedTemplate.colliderTracks.push_back(std::move(collider));
			}
		}

		if (const auto* sounds = templateValue.Find("soundTracks"))
		{
			if (parsedFormatVersion < 3u || !sounds->Is_Array() || sounds->Get_Array().size() > MAX_TRACK_COUNT)
			{
				outStatus = "World soundTracks must be a bounded v3 array";
				return false;
			}

			for (const auto& row : sounds->Get_Array())
			{
				WORLD_SEQUENCE_SOUND_TRACK sound;

				if (!Is_ObjectShape(
						row,
						{"soundTrackId", "assetId", "startMs", "durationMs", "volume"},
						{"loopToDuration", "sourceStartMs"}) ||
					!row.Find("soundTrackId")->Is_String() || !row.Find("assetId")->Is_String() ||
					!row.Find("volume")->Is_Number() ||
					!Read_Uint32(row.Find("startMs"), sound.startMs, MAX_DURATION_MS) ||
					!Read_Uint32(row.Find("durationMs"), sound.durationMs, MAX_DURATION_MS))
				{
					outStatus = "World sound track fields are invalid";
					return false;
				}

				sound.soundTrackId = row.Find("soundTrackId")->Get_String();
				sound.assetId = row.Find("assetId")->Get_String();
				sound.volume = static_cast<f32_t>(row.Find("volume")->Get_Number());

				if (const auto* loop = row.Find("loopToDuration"))
				{
					if (!loop->Is_Boolean())
					{
						outStatus = "World sound loopToDuration must be boolean";
						return false;
					}

					sound.loopToDuration = loop->Get_Boolean();
				}

				if (const auto* source = row.Find("sourceStartMs");
					source && !Read_Uint32(source, sound.sourceStartMs, MAX_DURATION_MS))
				{
					outStatus = "World sound sourceStartMs must be bounded integer milliseconds";
					return false;
				}

				parsedTemplate.soundTracks.push_back(std::move(sound));
			}
		}

		if (const auto* subtitles = templateValue.Find("subtitleTracks"))
		{
			if (parsedFormatVersion < 3u || !subtitles->Is_Array() || subtitles->Get_Array().size() > MAX_TRACK_COUNT)
			{
				outStatus = "World subtitleTracks must be a bounded v3 array";
				return false;
			}

			for (const auto& row : subtitles->Get_Array())
			{
				WORLD_SEQUENCE_SUBTITLE_TRACK subtitle;

				if (!Is_ExactObject(
						row,
						{"subtitleTrackId", "stringId", "text", "position", "slotId", "startMs", "durationMs"}))
				{
					outStatus = "World subtitle track shape is invalid";
					return false;
				}

				for (const auto* key : {"subtitleTrackId", "stringId", "text", "position", "slotId"})
				{
					if (!row.Find(key)->Is_String())
					{
						outStatus = "World subtitle identity and text must be strings";
						return false;
					}
				}

				if (!Read_Uint32(row.Find("startMs"), subtitle.startMs, MAX_DURATION_MS) ||
					!Read_Uint32(row.Find("durationMs"), subtitle.durationMs, MAX_DURATION_MS))
				{
					outStatus = "World subtitle timing is invalid";
					return false;
				}

				subtitle.subtitleTrackId = row.Find("subtitleTrackId")->Get_String();
				subtitle.stringId = row.Find("stringId")->Get_String();
				subtitle.text = row.Find("text")->Get_String();
				subtitle.position = row.Find("position")->Get_String();
				subtitle.slotId = row.Find("slotId")->Get_String();
				parsedTemplate.subtitleTracks.push_back(std::move(subtitle));
			}
		}

		staged.m_Templates.push_back(std::move(parsedTemplate));
	}

	for (const DATA_JSON_VALUE& instanceValue : instances->Get_Array())
	{
		if (!Is_ObjectShape(
				instanceValue,
				{"instanceId", "templateId", "enabled", "startDelayMs", "playbackSpeed", "bindings"},
				{"anchorKind", "position", "motionEnd", "nextMotionId", "walkableSurface", "loopFullPresentation"}))
		{
			outStatus = "World sequence instance shape is invalid";
			return false;
		}

		const DATA_JSON_VALUE* instanceId = instanceValue.Find("instanceId");
		const DATA_JSON_VALUE* templateId = instanceValue.Find("templateId");
		const DATA_JSON_VALUE* enabled = instanceValue.Find("enabled");
		const DATA_JSON_VALUE* bindings = instanceValue.Find("bindings");
		WORLD_SEQUENCE_INSTANCE parsedInstance;

		if (nullptr == instanceId || !instanceId->Is_String() || nullptr == templateId || !templateId->Is_String() ||
			nullptr == enabled || !enabled->Is_Boolean() ||
			!Read_Uint32(instanceValue.Find("startDelayMs"), parsedInstance.startDelayMs, MAX_DURATION_MS) ||
			!Read_FiniteFloat(instanceValue.Find("playbackSpeed"), parsedInstance.playbackSpeed) ||
			nullptr == bindings || !bindings->Is_Array() || bindings->Get_Array().size() > MAX_TRACK_COUNT)
		{
			outStatus = "World sequence instance fields are invalid";
			return false;
		}

		parsedInstance.instanceId = instanceId->Get_String();
		parsedInstance.templateId = templateId->Get_String();
		parsedInstance.enabled = enabled->Get_Boolean();

		if (const auto* loop = instanceValue.Find("loopFullPresentation"))
		{
			if (parsedFormatVersion < 3u || !loop->Is_Boolean())
			{
				outStatus = "World Object full presentation loop must be a v3 boolean";
				return false;
			}

			parsedInstance.loopFullPresentation = loop->Get_Boolean();
		}

		const DATA_JSON_VALUE* anchor = instanceValue.Find("anchorKind");
		const DATA_JSON_VALUE* position = instanceValue.Find("position");

		if ((parsedFormatVersion < 3u && (anchor || position)) || (anchor && !anchor->Is_String()) ||
			(position && !Read_Float3(position, parsedInstance.position)))
		{
			outStatus = "World object instance anchor is invalid";
			return false;
		}

		if (anchor)
		{
			parsedInstance.anchorKind = anchor->Get_String();
		}

		const DATA_JSON_VALUE* motionEnd = instanceValue.Find("motionEnd");
		const DATA_JSON_VALUE* nextMotionId = instanceValue.Find("nextMotionId");

		if ((parsedFormatVersion < 3u && (motionEnd || nextMotionId)) ||
			(motionEnd &&
			 (!motionEnd->Is_String() || !Try_ParseMotionEnd(motionEnd->Get_String(), parsedInstance.motionEnd))) ||
			(nextMotionId && !nextMotionId->Is_String()))
		{
			outStatus = "World object motion completion is invalid";
			return false;
		}

		if (nextMotionId)
		{
			parsedInstance.nextMotionId = nextMotionId->Get_String();
		}

		if (const DATA_JSON_VALUE* surface = instanceValue.Find("walkableSurface"))
		{
			WORLD_SEQUENCE_WALKABLE_SURFACE parsed;

			if (parsedFormatVersion < 3u || !Is_ExactObject(*surface, {"radiusM", "localHeightM"}) ||
				!Read_FiniteFloat(surface->Find("radiusM"), parsed.radiusM) ||
				!Read_FiniteFloat(surface->Find("localHeightM"), parsed.localHeightM))
			{
				outStatus = "Invalid walkable surface fields: " + parsedInstance.instanceId;
				return false;
			}

			parsedInstance.walkableSurface = parsed;
		}

		for (const DATA_JSON_VALUE& bindingValue : bindings->Get_Array())
		{
			const bool_t validBindingShape =
				LEGACY_FORMAT_VERSION == parsedFormatVersion
					? Is_ExactObject(bindingValue, {"slotId", "placementId"})
					: Is_ObjectShape(bindingValue, {"slotId", "targetKind", "targetId"}, {"previewNpcPlacementId"});

			if (!validBindingShape)
			{
				outStatus = "World sequence binding shape is invalid";
				return false;
			}

			const DATA_JSON_VALUE* slotId = bindingValue.Find("slotId");
			WORLD_SEQUENCE_BINDING parsedBinding;

			if (nullptr == slotId || !slotId->Is_String())
			{
				outStatus = "World sequence binding fields are invalid";
				return false;
			}

			parsedBinding.slotId = slotId->Get_String();

			if (LEGACY_FORMAT_VERSION == parsedFormatVersion)
			{
				uint64_t placementId = 0;

				if (!Parse_Uint64String(bindingValue.Find("placementId"), placementId))
				{
					outStatus = "World sequence binding fields are invalid";
					return false;
				}

				parsedBinding.targetKind = WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT;
				parsedBinding.targetId = std::to_string(placementId);
			}
			else
			{
				const DATA_JSON_VALUE* targetKind = bindingValue.Find("targetKind");
				const DATA_JSON_VALUE* targetId = bindingValue.Find("targetId");

				if (nullptr == targetKind || !targetKind->Is_String() ||
					!Try_ParseTargetKind(targetKind->Get_String(), parsedBinding.targetKind) || nullptr == targetId ||
					!targetId->Is_String())
				{
					outStatus = "World sequence binding fields are invalid";
					return false;
				}

				parsedBinding.targetId = targetId->Get_String();

				if (parsedFormatVersion < 3u && parsedBinding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
				{
					outStatus = "Object resource binding requires formatVersion 3";
					return false;
				}
			}

			if (const auto* placement = bindingValue.Find("previewNpcPlacementId"))
			{
				if (!placement->Is_String() || !Is_ValidStableId(placement->Get_String()))
				{
					outStatus = "Invalid NPC preview placement";
					return false;
				}

				parsedBinding.previewNpcPlacementId = placement->Get_String();
			}

			parsedInstance.bindings.push_back(std::move(parsedBinding));
		}

		staged.m_Instances.push_back(std::move(parsedInstance));
	}

	if (!staged.Validate(availablePlacements, availableDeployPlacements, outStatus))
	{
		return false;
	}

	*this = std::move(staged);
	outStatus = "Loaded world sequences: " + std::to_string(m_Templates.size()) + " templates, " +
				std::to_string(m_Instances.size()) + " instances";

	return true;
}

// Validate에서 availablePlacements, availableDeployPlacements, outStatus를 먼저 확인한다.
bool_t CWorldSequenceDocument::Save(
	const std::filesystem::path& path,
	const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
	const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
	string& outStatus) const
{
	// 판단 1. 이 단계가 실패하면 후속 처리를 시작하기 전에 false를 반환한다.
	if (!Validate(availablePlacements, availableDeployPlacements, outStatus))
	{
		return false;
	}

	error_code directoryError;
	std::filesystem::create_directories(path.parent_path(), directoryError);

	if (directoryError)
	{
		outStatus = "Could not create world sequence authoring directory";
		return false;
	}

	const std::filesystem::path temporary = path.wstring() + L".tmp";
	ofstream output(temporary, std::ios::binary | std::ios::trunc);

	if (!output)
	{
		outStatus = "Could not create world sequence temporary file";
		return false;
	}

	output << std::setprecision(9) << "{\n"
		   << "  \"schema\": \"" << SCHEMA << "\",\n"
		   << "  \"formatVersion\": " << FORMAT_VERSION << ",\n"
		   << "  \"areaId\": \"" << CDataJson::Escape(m_AreaId) << "\",\n"
		   << "  \"revision\": " << m_iRevision << ",\n";

	if (!m_ObjectFolders.empty())
	{
		output << "  \"objectFolders\": [";

		for (size_t index = 0; index < m_ObjectFolders.size(); ++index)
		{
			const auto& folder = m_ObjectFolders[index];
			output << (index ? ",\n" : "\n") << "    {\n"
				   << "      \"folderId\": \"" << CDataJson::Escape(folder.folderId) << "\",\n"
				   << "      \"displayName\": \"" << CDataJson::Escape(folder.displayName) << "\",\n"
				   << "      \"anchorKind\": \"" << CDataJson::Escape(folder.anchorKind) << "\"";

			if (!folder.parentId.empty())
			{
				output << ",\n      \"parentId\": \"" << CDataJson::Escape(folder.parentId) << "\"";
			}

			output << "\n    }";
		}

		output << "\n  ],\n";
	}

	output << "  \"objectResources\": [";

	for (size_t index = 0u; index < m_ObjectResources.size(); ++index)
	{
		const auto& object = m_ObjectResources[index];
		output << (index == 0u ? "\n" : ",\n") << "    {\n"
			   << "      \"objectId\": \"" << CDataJson::Escape(object.objectId) << "\",\n"
			   << "      \"displayName\": \"" << CDataJson::Escape(object.displayName) << "\",\n"
			   << "      \"modelAssetId\": \"" << CDataJson::Escape(object.modelAssetId) << "\",\n"
			   << "      \"anchorKind\": \"" << CDataJson::Escape(object.anchorKind) << "\",\n"
			   << "      \"diffuseTextureAssetId\": \"" << CDataJson::Escape(object.diffuseTextureAssetId) << "\",\n"
			   << "      \"modelPreScale\": " << object.modelPreScale << ",\n"
			   << "      \"animated\": " << (object.animated ? "true" : "false") << ",\n"
			   << "      \"scale\": [" << object.scale.x << ", " << object.scale.y << ", " << object.scale.z << "],\n"
			   << "      \"sequenceInstanceId\": \"" << CDataJson::Escape(object.sequenceInstanceId) << "\"";

		if (!object.parentId.empty())
		{
			output << ",\n      \"parentId\": \"" << CDataJson::Escape(object.parentId) << "\"";
		}

		if (object.anchorKind == "BOSS")
		{
			output << ",\n      \"anchorBossArchetypeId\": \"" << CDataJson::Escape(object.anchorBossArchetypeId)
				   << "\",\n      \"anchorBone\": \"" << CDataJson::Escape(object.anchorBone) << "\"";
		}

		if (!object.defaultMotionInstanceId.empty())
		{
			output << ",\n      \"defaultMotionInstanceId\": \"" << CDataJson::Escape(object.defaultMotionInstanceId)
				   << "\"";
		}

		if (!object.motionInstanceIds.empty())
		{
			output << ",\n      \"motionInstanceIds\": [";

			for (size_t i = 0; i < object.motionInstanceIds.size(); ++i)
			{
				output << (i ? ", " : "") << "\"" << CDataJson::Escape(object.motionInstanceIds[i]) << "\"";
			}

			output << "]";
		}

		if (object.combatBody)
		{
			const auto& body = *object.combatBody;
			output << ",\n      \"combatBody\": { \"maxHp\": " << body.maxHp << ", \"localCenterM\": ["
				   << body.localCenterM.x << ", " << body.localCenterM.y << ", " << body.localCenterM.z
				   << "], \"halfExtentsM\": [" << body.halfExtentsM.x << ", " << body.halfExtentsM.y << ", "
				   << body.halfExtentsM.z << "], \"lifetimePolicy\": \"UNTIL_DESTROYED\"";

			if (body.shape != "BOX")
			{
				output << ", \"shape\": \"" << CDataJson::Escape(body.shape) << "\"";
			}

			output << " }";
		}

		if (!object.materialSourceModelAssetId.empty())
		{
			output << ",\n      \"materialSourceModelAssetId\": \""
				   << CDataJson::Escape(object.materialSourceModelAssetId) << "\"";
		}

		if (!object.animationSetAssetId.empty())
		{
			output << ",\n      \"animationSetAssetId\": \"" << CDataJson::Escape(object.animationSetAssetId) << "\"";
		}

		if (!object.presentationBossArchetypeId.empty())
		{
			output << ",\n      \"presentationBossArchetypeId\": \""
				   << CDataJson::Escape(object.presentationBossArchetypeId) << "\"";
		}

		if (!object.mapMaterialBindings.empty())
		{
			output << ",\n      \"mapMaterialBindings\": [";

			for (size_t i = 0; i < object.mapMaterialBindings.size(); ++i)
			{
				const auto& binding = object.mapMaterialBindings[i];
				output << (i ? "," : "") << "\n        {\"materialName\": \"" << CDataJson::Escape(binding.materialName)
					   << "\", \"sourceAssetId\": \"" << CDataJson::Escape(binding.sourceAssetId)
					   << "\", \"sourceMaterialName\": \"" << CDataJson::Escape(binding.sourceMaterialName) << "\"";

				if (!binding.diffuseTextureAssetId.empty())
				{
					output << ", \"diffuseTextureAssetId\": \"" << CDataJson::Escape(binding.diffuseTextureAssetId)
						   << "\"";
				}

				if (binding.unlit)
				{
					output << ", \"unlit\": true";
				}

				output << "}";
			}

			output << "\n      ]";
		}

		if (object.materialProfile)
		{
			const auto& profile = *object.materialProfile;
			output << ",\n      \"materialProfile\": {\n        \"materialName\": \""
				   << CDataJson::Escape(profile.materialName) << "\",\n        \"sourceMaterial\": \""
				   << CDataJson::Escape(profile.sourceMaterial) << "\",\n        \"family\": \""
				   << CDataJson::Escape(profile.family) << "\",\n        \"parameters\": {";
			bool first = true;

			for (const auto& [name, value] : profile.parameters)
			{
				output << (first ? "" : ",") << "\n          \"" << CDataJson::Escape(name) << "\": [" << value[0]
					   << ", " << value[1] << ", " << value[2] << ", " << value[3] << "]";
				first = false;
			}

			output << "\n        },\n        \"textures\": [";

			for (size_t i = 0u; i < profile.textures.size(); ++i)
			{
				const auto& texture = profile.textures[i];
				output << (i ? "," : "") << "\n          {\"expressionIndex\": " << texture.expressionIndex
					   << ", \"assetId\": \"" << CDataJson::Escape(texture.assetId) << "\", \"colorSpace\": \""
					   << (texture.srgb ? "srgb" : "linear") << "\"}";
			}

			output << "\n        ]\n      }";
		}

		output << "\n    }";
	}

	output << (m_ObjectResources.empty() ? "],\n" : "\n  ],\n") << "  \"templates\": [";

	for (size_t templateIndex = 0; templateIndex < m_Templates.size(); ++templateIndex)
	{
		const WORLD_SEQUENCE_TEMPLATE& value = m_Templates[templateIndex];
		output << (0u == templateIndex ? "\n" : ",\n") << "    {\n"
			   << "      \"sequenceId\": \"" << CDataJson::Escape(value.sequenceId) << "\",\n"
			   << "      \"displayName\": \"" << CDataJson::Escape(value.displayName) << "\",\n"
			   << "      \"category\": \"" << CDataJson::Escape(value.category) << "\",\n"
			   << "      \"durationMs\": " << value.durationMs << ",\n"
			   << "      \"interpolation\": \"" << Interpolation_ToString(value.interpolation) << "\",\n"
			   << "      \"objectMotion\": {\n";

		const auto& motion = value.objectMotion;

		Write_MotionVector(output, "velocity", motion.velocity);
		Write_MotionVector(output, "acceleration", motion.acceleration);
		Write_MotionVector(output, "angularVelocityDegrees", motion.angularVelocityDegrees);
		Write_MotionVector(output, "revolutionDegreesPerSecond", motion.revolutionDegreesPerSecond);
		Write_MotionVector(output, "revolutionOffset", motion.revolutionOffset);

		if (motion.spawnHalfExtents.x != 0.f || motion.spawnHalfExtents.y != 0.f || motion.spawnHalfExtents.z != 0.f)
		{
			Write_MotionVector(output, "spawnHalfExtents", motion.spawnHalfExtents);
		}

		output << "        \"count\": " << motion.count << ", \"intervalMs\": " << motion.intervalMs
			   << ", \"spreadDegrees\": " << motion.spreadDegrees << ", \"seed\": " << motion.seed;

		if (!motion.emissions.empty())
		{
			output << ",\n        \"emissions\": [";

			for (size_t emissionIndex = 0; emissionIndex < motion.emissions.size(); ++emissionIndex)
			{
				const auto& emission = motion.emissions[emissionIndex];
				output << (0u == emissionIndex ? "\n" : ",\n") << "          {\"positionOffset\": ["
					   << emission.positionOffset.x << ", " << emission.positionOffset.y << ", "
					   << emission.positionOffset.z << "], \"yawDegrees\": " << emission.yawDegrees
					   << ", \"startDelayMs\": " << emission.startDelayMs << "}";
			}

			output << "\n        ]";
		}

		output << "\n      },\n"
			   << "      \"tracks\": [";

		for (size_t trackIndex = 0; trackIndex < value.tracks.size(); ++trackIndex)
		{
			const WORLD_SEQUENCE_TRACK& track = value.tracks[trackIndex];
			output << (0u == trackIndex ? "\n" : ",\n") << "        {\n"
				   << "          \"slotId\": \"" << CDataJson::Escape(track.slotId) << "\",\n"
				   << "          \"keys\": [";

			for (size_t keyIndex = 0; keyIndex < track.keys.size(); ++keyIndex)
			{
				const WORLD_SEQUENCE_TRANSFORM_KEY& key = track.keys[keyIndex];
				output << (0u == keyIndex ? "\n" : ",\n") << "            {\n"
					   << "              \"timeMs\": " << key.timeMs << ",\n"
					   << "              \"positionOffset\": [" << key.positionOffset.x << ", " << key.positionOffset.y
					   << ", " << key.positionOffset.z << "],\n"
					   << "              \"rotationQuaternion\": [" << key.rotationQuaternion.x << ", "
					   << key.rotationQuaternion.y << ", " << key.rotationQuaternion.z << ", "
					   << key.rotationQuaternion.w << "],\n"
					   << "              \"scaleMultiplier\": [" << key.scaleMultiplier.x << ", "
					   << key.scaleMultiplier.y << ", " << key.scaleMultiplier.z << "],\n"
					   << "              \"visible\": " << (key.visible ? "true" : "false") << "\n"
					   << "            }";
			}

			output << (track.keys.empty() ? "]\n" : "\n          ]\n") << "        }";
		}

		output << (value.tracks.empty() ? "],\n" : "\n      ],\n") << "      \"animationTracks\": [";

		for (size_t trackIndex = 0; trackIndex < value.animationTracks.size(); ++trackIndex)
		{
			const WORLD_SEQUENCE_ANIMATION_TRACK& track = value.animationTracks[trackIndex];
			output << (0u == trackIndex ? "\n" : ",\n") << "        { \"slotId\": \"" << CDataJson::Escape(track.slotId)
				   << "\", \"clipName\": \"" << CDataJson::Escape(track.clipName) << "\"";

			if (!track.displayName.empty())
			{
				output << ", \"displayName\": \"" << CDataJson::Escape(track.displayName) << "\"";
			}

			if (track.sourceStartMs != 0u)
			{
				output << ", \"sourceStartMs\": " << track.sourceStartMs;
			}

			if (track.sourceEndMs != 0u)
			{
				output << ", \"sourceEndMs\": " << track.sourceEndMs;
			}

			output << ", \"startMs\": " << track.startMs << ", \"playbackRate\": " << track.playbackRate
				   << ", \"loop\": " << (track.loop ? "true" : "false")
				   << ", \"holdLastFrame\": " << (track.holdLastFrame ? "true" : "false") << " }";
		}

		output << (value.animationTracks.empty() ? "]" : "\n      ]");

		if (!value.materialTracks.empty())
		{
			output << ",\n      \"materialTracks\": [";

			for (size_t index = 0u; index < value.materialTracks.size(); ++index)
			{
				const auto& track = value.materialTracks[index];
				output << (index ? "," : "") << "{\"slotId\":\"" << CDataJson::Escape(track.slotId)
					   << "\",\"materialName\":\"" << CDataJson::Escape(track.materialName) << "\",\"curves\":[";

				for (size_t curveIndex = 0u; curveIndex < track.curves.size(); ++curveIndex)
				{
					const auto& curve = track.curves[curveIndex];
					output << (curveIndex ? "," : "") << "{\"parameter\":\"" << CDataJson::Escape(curve.parameter)
						   << "\",\"keys\":[";

					for (size_t keyIndex = 0u; keyIndex < curve.keys.size(); ++keyIndex)
					{
						const auto& key = curve.keys[keyIndex];
						output << (keyIndex ? "," : "") << "{\"timeMs\":" << key.timeMs << ",\"value\":[";

						for (size_t axis = 0u; axis < 4u; ++axis)
						{
							output << (axis ? "," : "") << key.value[axis];
						}

						output << "],\"interpolation\":\"" << (key.constant ? "CONSTANT" : "LINEAR") << "\"}";
					}

					output << "]}";
				}

				output << "]}";
			}

			output << "]";
		}

		if (!value.effectTracks.empty())
		{
			output << ",\n      \"effectTracks\": [";

			for (size_t index = 0; index < value.effectTracks.size(); ++index)
			{
				const auto& effect = value.effectTracks[index];
				output << (index ? ",\n" : "\n") << "        { \"effectTrackId\": \""
					   << CDataJson::Escape(effect.effectTrackId) << "\", \"slotId\": \""
					   << CDataJson::Escape(effect.slotId) << "\", \"resourceKind\": \"" << effect.resourceKind
					   << "\", \"resourceId\": \"" << CDataJson::Escape(effect.resourceId) << "\", \"timing\": \""
					   << effect.timing << "\", \"followObject\": " << (effect.followObject ? "true" : "false")
					   << ", \"bone\": \"" << CDataJson::Escape(effect.bone) << "\", \"startMs\": " << effect.startMs
					   << ", \"durationMs\": " << effect.durationMs << ", \"positionOffset\": ["
					   << effect.positionOffset.x << ", " << effect.positionOffset.y << ", " << effect.positionOffset.z
					   << "], \"rotationDegrees\": [" << effect.rotationDegrees.x << ", " << effect.rotationDegrees.y
					   << ", " << effect.rotationDegrees.z << "], \"scale\": [" << effect.scale.x << ", "
					   << effect.scale.y << ", " << effect.scale.z << "]";

				if (!effect.inheritObjectRotation)
				{
					output << ", \"inheritObjectRotation\": false";
				}

				if (effect.fitEffectToDuration)
				{
					output << ", \"fitEffectToDuration\": true";
				}

				if (effect.loopEffectToDuration)
				{
					output << ", \"loopEffectToDuration\": true";
				}

				output << " }";
			}

			output << "\n      ]";
		}

		if (!value.colliderTracks.empty())
		{
			output << ",\n      \"colliderTracks\": [";

			for (size_t index = 0; index < value.colliderTracks.size(); ++index)
			{
				const auto& collider = value.colliderTracks[index];
				output << (index ? ",\n" : "\n") << "        { \"colliderTrackId\": \""
					   << CDataJson::Escape(collider.colliderTrackId) << "\", \"slotId\": \""
					   << CDataJson::Escape(collider.slotId) << "\", \"startMs\": " << collider.startMs
					   << ", \"durationMs\": " << collider.durationMs << ", \"positionOffset\": ["
					   << collider.positionOffset.x << ", " << collider.positionOffset.y << ", "
					   << collider.positionOffset.z << "], \"halfExtents\": [" << collider.halfExtents.x << ", "
					   << collider.halfExtents.y << ", " << collider.halfExtents.z
					   << "], \"yawDegrees\": " << collider.yawDegrees << ", \"behavior\": \"" << collider.behavior
					   << "\", \"damagePercent\": " << collider.damagePercent << ", \"gripLocalOffset\": ["
					   << collider.gripLocalOffset.x << ", " << collider.gripLocalOffset.y << ", "
					   << collider.gripLocalOffset.z << "]";

				if (collider.shape != "BOX")
				{
					output << ", \"shape\": \"" << CDataJson::Escape(collider.shape) << "\"";
				}

				if (!collider.attachmentBone.empty())
				{
					output << ", \"attachmentBone\": \"" << CDataJson::Escape(collider.attachmentBone) << "\"";
				}

				output << " }";
			}

			output << "\n      ]";
		}

		if (!value.soundTracks.empty())
		{
			output << ",\n      \"soundTracks\": [";

			for (size_t index = 0; index < value.soundTracks.size(); ++index)
			{
				const auto& sound = value.soundTracks[index];
				output << (index ? ",\n" : "\n") << "        { \"soundTrackId\": \""
					   << CDataJson::Escape(sound.soundTrackId) << "\", \"assetId\": \""
					   << CDataJson::Escape(sound.assetId) << "\", \"startMs\": " << sound.startMs
					   << ", \"durationMs\": " << sound.durationMs << ", \"volume\": " << sound.volume;

				if (sound.sourceStartMs)
				{
					output << ", \"sourceStartMs\": " << sound.sourceStartMs;
				}

				if (sound.loopToDuration)
				{
					output << ", \"loopToDuration\": true";
				}

				output << " }";
			}

			output << "\n      ]";
		}

		if (!value.subtitleTracks.empty())
		{
			output << ",\n      \"subtitleTracks\": [";

			for (size_t index = 0; index < value.subtitleTracks.size(); ++index)
			{
				const auto& subtitle = value.subtitleTracks[index];
				output << (index ? ",\n" : "\n") << "        { \"subtitleTrackId\": \""
					   << CDataJson::Escape(subtitle.subtitleTrackId) << "\", \"stringId\": \""
					   << CDataJson::Escape(subtitle.stringId) << "\", \"text\": \"" << CDataJson::Escape(subtitle.text)
					   << "\", \"position\": \"" << subtitle.position << "\", \"slotId\": \""
					   << CDataJson::Escape(subtitle.slotId) << "\", \"startMs\": " << subtitle.startMs
					   << ", \"durationMs\": " << subtitle.durationMs << " }";
			}

			output << "\n      ]";
		}

		output << "\n    }";
	}

	output << (m_Templates.empty() ? "],\n" : "\n  ],\n") << "  \"instances\": [";

	for (size_t instanceIndex = 0; instanceIndex < m_Instances.size(); ++instanceIndex)
	{
		const WORLD_SEQUENCE_INSTANCE& value = m_Instances[instanceIndex];
		output << (0u == instanceIndex ? "\n" : ",\n") << "    {\n"
			   << "      \"instanceId\": \"" << CDataJson::Escape(value.instanceId) << "\",\n"
			   << "      \"templateId\": \"" << CDataJson::Escape(value.templateId) << "\",\n"
			   << "      \"enabled\": " << (value.enabled ? "true" : "false") << ",\n"
			   << "      \"startDelayMs\": " << value.startDelayMs << ",\n"
			   << "      \"playbackSpeed\": " << value.playbackSpeed << ",\n"
			   << "      \"anchorKind\": \"" << CDataJson::Escape(value.anchorKind) << "\",\n"
			   << "      \"position\": [" << value.position.x << ", " << value.position.y << ", " << value.position.z
			   << "],\n"
			   << "      \"motionEnd\": \"" << MotionEnd_ToString(value.motionEnd) << "\",\n"
			   << "      \"nextMotionId\": \"" << CDataJson::Escape(value.nextMotionId) << "\",\n";

		if (value.loopFullPresentation)
		{
			output << "      \"loopFullPresentation\": true,\n";
		}

		if (value.walkableSurface)
		{
			output << "      \"walkableSurface\": { \"radiusM\": " << value.walkableSurface->radiusM
				   << ", \"localHeightM\": " << value.walkableSurface->localHeightM << " },\n";
		}

		output << "      \"bindings\": [";

		for (size_t bindingIndex = 0; bindingIndex < value.bindings.size(); ++bindingIndex)
		{
			const WORLD_SEQUENCE_BINDING& binding = value.bindings[bindingIndex];
			output << (0u == bindingIndex ? "\n" : ",\n") << "        { \"slotId\": \""
				   << CDataJson::Escape(binding.slotId) << "\", \"targetKind\": \""
				   << TargetKind_ToString(binding.targetKind) << "\", \"targetId\": \""
				   << CDataJson::Escape(binding.targetId) << "\"";

			if (!binding.previewNpcPlacementId.empty())
			{
				output << ", \"previewNpcPlacementId\": \"" << CDataJson::Escape(binding.previewNpcPlacementId) << "\"";
			}

			output << " }";
		}

		output << (value.bindings.empty() ? "]\n" : "\n      ]\n") << "    }";
	}

	output << (m_Instances.empty() ? "]\n" : "\n  ]\n") << "}\n";
	output.flush();
	bool_t writeSucceeded = output.good();
	output.close();
	writeSucceeded = writeSucceeded && !output.fail();

	if (!writeSucceeded || !CommitTemporaryFile(path, temporary))
	{
		error_code removeError;
		std::filesystem::remove(temporary, removeError);
		outStatus = "Failed to commit world sequence document atomically";
		return false;
	}

	outStatus = "Saved world sequences: " + std::to_string(m_Templates.size()) + " templates, " +
				std::to_string(m_Instances.size()) + " instances";

	return true;
}

static size_t Count_BoundSlots(const WORLD_SEQUENCE_TEMPLATE& value)
{
	unordered_set<string> slots;

	// 판단 1. value.tracks에는 개별 적용 대상이 들어 있다. slots.insert 호출은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const WORLD_SEQUENCE_TRACK& track : value.tracks)
	{
		slots.insert(track.slotId);
	}

	for (const WORLD_SEQUENCE_ANIMATION_TRACK& track : value.animationTracks)
	{
		slots.insert(track.slotId);
	}

	return slots.size();
}

bool_t CWorldSequenceDocument::Validate(
	const WORLD_SEQUENCE_PLACEMENT_MAP& availablePlacements,
	const WORLD_SEQUENCE_DEPLOY_MAP& availableDeployPlacements,
	string& outStatus) const
{
	// CProfilerScope scope(CGameInstance::Get().Get_Profiler(), "WorldSequence.Document.Validate");
	if (m_AreaId.empty() || m_AreaId.size() > 128u || 0u == m_iRevision || m_Templates.size() > MAX_TEMPLATE_COUNT ||
		m_Instances.size() > MAX_INSTANCE_COUNT || m_ObjectResources.size() > MAX_INSTANCE_COUNT)
	{
		outStatus = "World sequence document header is invalid";
		return false;
	}

	if (!Validate_ObjectHierarchy(outStatus))
	{
		return false;
	}

	unordered_set<string> objectIds;

	for (const WORLD_SEQUENCE_OBJECT_RESOURCE& object : m_ObjectResources)
	{
		if (!object.motionInstanceIds.empty())
		{
			// 판단 1. object.modelPreScale가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
			// 실패 조건 1. 모델이 없는 그룹도 안정적인 객체 ID와 그룹으로서의 허용 필드를 가져야 한다.
			// 실패 조건 2. 모델 전용 재질·변환이 남으면 단순 그룹으로 해석할 수 없으므로 거절한다.
			if (!Is_ValidStableId(object.objectId) || !objectIds.insert(object.objectId).second ||
				object.displayName.empty() || object.displayName.size() > 128u ||
				!Is_ValidUtf8DisplayText(object.displayName) || object.motionInstanceIds.size() > 32u ||
				object.anchorKind != "WORLD" || !object.modelAssetId.empty() || !object.sequenceInstanceId.empty() ||
				!object.defaultMotionInstanceId.empty() || object.animated || !object.diffuseTextureAssetId.empty() ||
				object.materialProfile || object.combatBody || !object.materialSourceModelAssetId.empty() ||
				!object.mapMaterialBindings.empty() || !object.animationSetAssetId.empty() ||
				!object.presentationBossArchetypeId.empty() || !object.anchorBossArchetypeId.empty() ||
				!object.anchorBone.empty() || !std::isfinite(object.modelPreScale) ||
				object.modelPreScale < MIN_SCALE || object.modelPreScale > MAX_COMPONENT ||
				!Is_BoundedFloat3(object.scale) || object.scale.x != 1.f || object.scale.y != 1.f ||
				object.scale.z != 1.f)
			{
				outStatus = "Invalid model-less Object group: " + object.objectId;
				return false;
			}

			unordered_set<string> members;

			for (const auto& id : object.motionInstanceIds)
			{
				const auto* instance = Find_Instance(id);

				// 판단 2. members의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
				if (!Is_ValidStableId(id) || !members.insert(id).second || !instance ||
					instance->anchorKind != "WORLD" ||
					(instance->motionEnd != WORLD_SEQUENCE_MOTION_END::STOP &&
					 instance->motionEnd != WORLD_SEQUENCE_MOTION_END::LOOP) ||
					instance->bindings.size() != 1u ||
					instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
				{
					outStatus = "Object group needs unique existing Map Object motions ending with Stop or Loop: " + id;
					return false;
				}

				const auto* model = Find_ObjectResource(instance->bindings.front().targetId);

				if (!model || model->modelAssetId.empty() || !model->motionInstanceIds.empty())
				{
					outStatus = "Object group member must bind a model, not another group: " + id;
					return false;
				}
			}

			continue;
		}

		const bool_t alias = !object.sequenceInstanceId.empty();

		// 실패 조건 1. 객체 리소스의 저장 ID는 유효하고 중복되지 않아야 한다.
		// 실패 조건 2. 다른 객체를 가리키는 별칭과 직접 모델을 소유하는 정의가 서로의 필드를 사용하지 않는지 확인한다.
		if (!Is_ValidStableId(object.objectId) || !objectIds.insert(object.objectId).second ||
			object.displayName.empty() || object.displayName.size() > 128u ||
			!Is_ValidUtf8DisplayText(object.displayName) ||
			(object.anchorKind != "WORLD" && object.anchorKind != "PLAYER" && object.anchorKind != "BOSS") ||
			(object.anchorKind == "BOSS" ? !Is_ValidStableId(object.anchorBossArchetypeId)
										 : (!object.anchorBossArchetypeId.empty() || !object.anchorBone.empty())) ||
			object.anchorBone.size() > 128u || !Is_ValidUtf8DisplayText(object.anchorBone) ||
			(alias && object.anchorKind != "WORLD") || !std::isfinite(object.modelPreScale) ||
			object.modelPreScale < MIN_SCALE || object.modelPreScale > MAX_COMPONENT ||
			!Is_BoundedFloat3(object.scale) || object.scale.x < MIN_SCALE || object.scale.y < MIN_SCALE ||
			object.scale.z < MIN_SCALE ||
			(alias
				 ? (!object.modelAssetId.empty() || !Is_ValidStableId(object.sequenceInstanceId) ||
					nullptr == Find_Instance(object.sequenceInstanceId) || !object.diffuseTextureAssetId.empty() ||
					object.animated)
				 : (!Is_ResourcePath(object.modelAssetId, true) ||
					(!object.diffuseTextureAssetId.empty() && !Is_ResourcePath(object.diffuseTextureAssetId, false)))))
		{
			outStatus = "Invalid or duplicate world object resource: " + object.objectId;
			return false;
		}

		if (object.combatBody)
		{
			const auto& body = *object.combatBody;

			if (alias || object.anchorKind != "WORLD" || body.maxHp == 0u || body.maxHp > 1000000000u ||
				(body.shape != "BOX" && body.shape != "ELLIPSOID") || body.lifetimePolicy != "UNTIL_DESTROYED" ||
				!Is_BoundedFloat3(body.localCenterM) || !Is_BoundedFloat3(body.halfExtentsM) ||
				body.halfExtentsM.x < .001f || body.halfExtentsM.y < .001f || body.halfExtentsM.z < .001f ||
				body.halfExtentsM.x > 1000.f || body.halfExtentsM.y > 1000.f || body.halfExtentsM.z > 1000.f)
			{
				outStatus = "Combat body requires a WORLD model with bounded HP and local bounds: " + object.objectId;
				return false;
			}
		}

		if ((!object.materialSourceModelAssetId.empty() &&
			 (alias || !Is_ResourcePath(object.materialSourceModelAssetId, true))) ||
			object.mapMaterialBindings.size() > 64u || (alias && !object.mapMaterialBindings.empty()))
		{
			outStatus = "Invalid world object material source: " + object.objectId;
			return false;
		}

		/* A clip donor only makes sense for a skinned body that plays clips. */
		if (!object.animationSetAssetId.empty() &&
			(alias || !object.animated || !Is_ResourcePath(object.animationSetAssetId, true)))
		{
			outStatus = "Invalid world object animation set: " + object.objectId;
			return false;
		}

		/* The product boss assembly borrows this skinned body's bone palette. */
		if (!object.presentationBossArchetypeId.empty() &&
			(alias || !object.animated || !Is_ValidStableId(object.presentationBossArchetypeId)))
		{
			outStatus = "Invalid world object presentation boss: " + object.objectId;
			return false;
		}

		unordered_set<string> materialNames;

		if (object.materialProfile)
		{
			materialNames.insert(object.materialProfile->materialName);
		}

		for (const auto& binding : object.mapMaterialBindings)
		{
			if (binding.materialName.empty() || binding.materialName.size() > 63u ||
				!Is_ValidUtf8DisplayText(binding.materialName) || !Is_ValidStableId(binding.sourceAssetId) ||
				binding.sourceMaterialName.empty() || binding.sourceMaterialName.size() > 63u ||
				!Is_ValidUtf8DisplayText(binding.sourceMaterialName) ||
				!materialNames.insert(binding.materialName).second ||
				(!binding.diffuseTextureAssetId.empty() && !Is_ResourcePath(binding.diffuseTextureAssetId, false)))
			{
				outStatus = "Invalid or duplicate world object map material binding: " + object.objectId;
				return false;
			}
		}

		if (object.materialProfile && (alias || !Validate_MaterialProfile(*object.materialProfile)))
		{
			outStatus = "Invalid world object material profile: " + object.objectId;
			return false;
		}

		if (!object.defaultMotionInstanceId.empty())
		{
			const auto* motion = Find_Instance(object.defaultMotionInstanceId);

			if (!Is_ValidStableId(object.defaultMotionInstanceId) || nullptr == motion || !motion->enabled ||
				(alias ? object.defaultMotionInstanceId != object.sequenceInstanceId
					   : (motion->bindings.size() != 1u ||
						  motion->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
						  motion->bindings.front().targetId != object.objectId)))
			{
				outStatus = "Default Motion must be an enabled instance of the same Object: " + object.objectId;
				return false;
			}
		}
	}

	unordered_set<string> templateIds;

	for (const WORLD_SEQUENCE_TEMPLATE& value : m_Templates)
	{
		// 실패 조건 1. 시퀀스 템플릿의 안정적인 ID와 재생 길이가 유효해야 한다.
		// 실패 조건 2. 종류별 트랙을 합친 개수도 지원 범위 안이어야 템플릿을 준비한다.
		if (!Is_ValidStableId(value.sequenceId) || !templateIds.insert(value.sequenceId).second ||
			value.displayName.empty() || value.displayName.size() > 128u ||
			!Is_ValidUtf8DisplayText(value.displayName) || value.category.empty() || value.category.size() > 64u ||
			!Is_ValidUtf8DisplayText(value.category) || 0u == value.durationMs || value.durationMs > MAX_DURATION_MS ||
			(WORLD_SEQUENCE_INTERPOLATION::LINEAR != value.interpolation &&
			 WORLD_SEQUENCE_INTERPOLATION::SMOOTH_STEP != value.interpolation) ||
			(value.tracks.empty() && value.animationTracks.empty()) ||
			value.tracks.size() + value.animationTracks.size() + value.effectTracks.size() +
					value.colliderTracks.size() + value.materialTracks.size() + value.soundTracks.size() +
					value.subtitleTracks.size() >
				MAX_TRACK_COUNT)
		{
			outStatus = "Invalid or duplicate world sequence template: " + value.sequenceId;
			return false;
		}

		unordered_set<string> soundIds, subtitleIds;

		for (const auto& sound : value.soundTracks)
		{
			if (!Is_ValidStableId(sound.soundTrackId) || !soundIds.insert(sound.soundTrackId).second ||
				!Is_ResourcePath(sound.assetId, false) || !sound.assetId.starts_with("Sound/") ||
				!sound.assetId.ends_with(".wav") || sound.startMs > value.durationMs || sound.durationMs == 0u ||
				uint64_t(sound.startMs) + sound.durationMs > MAX_DURATION_MS ||
				uint64_t(sound.sourceStartMs) + sound.durationMs > MAX_DURATION_MS || !std::isfinite(sound.volume) ||
				sound.volume < 0.f || sound.volume > 4.f)
			{
				outStatus = "Invalid World sound track: " + value.sequenceId + "/" + sound.soundTrackId;
				return false;
			}
		}

		for (const auto& subtitle : value.subtitleTracks)
		{
			const bool balloon = subtitle.position == "BALLOON";
			const bool slotExists =
				(ranges::find(value.tracks, subtitle.slotId, &WORLD_SEQUENCE_TRACK::slotId) != value.tracks.end());

			if (!Is_ValidStableId(subtitle.subtitleTrackId) || !subtitleIds.insert(subtitle.subtitleTrackId).second ||
				!Is_ValidStableId(subtitle.stringId) || subtitle.text.empty() || subtitle.text.size() > 4096u ||
				!Is_ValidUtf8DisplayText(subtitle.text, true) || subtitle.text.find_first_of("<>") != string::npos ||
				(!balloon && subtitle.position != "NORMAL" && subtitle.position != "UPPER") ||
				(balloon ? !Is_ValidStableId(subtitle.slotId) || !slotExists : !subtitle.slotId.empty()) ||
				!subtitle.durationMs || uint64_t(subtitle.startMs) + subtitle.durationMs > value.durationMs)
			{
				outStatus = "Invalid World subtitle track: " + value.sequenceId + "/" + subtitle.subtitleTrackId;
				return false;
			}
		}

		const auto& motion = value.objectMotion;

		if (!Is_BoundedFloat3(motion.velocity) || !Is_BoundedFloat3(motion.acceleration) ||
			!Is_BoundedFloat3(motion.angularVelocityDegrees) || !Is_BoundedFloat3(motion.revolutionDegreesPerSecond) ||
			!Is_BoundedFloat3(motion.revolutionOffset) || !Is_BoundedFloat3(motion.spawnHalfExtents) ||
			motion.spawnHalfExtents.x < 0.f || motion.spawnHalfExtents.y < 0.f || motion.spawnHalfExtents.z < 0.f ||
			motion.count < 1u || motion.count > 128u || motion.intervalMs > MAX_DURATION_MS ||
			(value.effectTracks.empty() && motion.LastEmissionDelayMs() >= value.durationMs) ||
			!Is_ValidEmissionList(motion) || !std::isfinite(motion.spreadDegrees) || motion.spreadDegrees < 0.f ||
			motion.spreadDegrees > (value.effectTracks.empty() ? 180.f : 360.f))
		{
			outStatus = "Invalid object motion in template: " + value.sequenceId;
			return false;
		}

		unordered_set<string> effectIds;

		for (const auto& effect : value.effectTracks)
		{
			const bool slotExists =
				(ranges::find(value.tracks, effect.slotId, &WORLD_SEQUENCE_TRACK::slotId) != value.tracks.end()) ||
				(ranges::find(value.animationTracks, effect.slotId, &WORLD_SEQUENCE_ANIMATION_TRACK::slotId) !=
				 value.animationTracks.end());

			// 실패 조건 1. 효과 트랙에는 실제로 참조할 안정적인 ID와 실행 조건이 필요하다.
			// 실패 조건 2. 시작·지속·표현 구간이 허용 범위 안인지 검사해 유효한 시간에만 재생한다.
			if (!Is_ValidStableId(effect.effectTrackId) || !effectIds.insert(effect.effectTrackId).second ||
				!Is_ValidStableId(effect.slotId) || !slotExists || !Is_ValidStableId(effect.resourceId) ||
				(effect.resourceKind != "LEAF" && effect.resourceKind != "GROUP" &&
				 effect.resourceKind != "V1_EFFECT") ||
				((effect.fitEffectToDuration || effect.loopEffectToDuration) && effect.resourceKind != "V1_EFFECT") ||
				(effect.fitEffectToDuration && effect.loopEffectToDuration) || effect.bone.size() > 256u ||
				!Is_ValidUtf8DisplayText(effect.bone) || (effect.timing != "TIME" && effect.timing != "MOTION_END") ||
				(effect.timing == "MOTION_END" && effect.startMs != 0u) || effect.startMs > value.durationMs ||
				effect.durationMs == 0u || effect.durationMs > MAX_DURATION_MS ||
				!Is_BoundedFloat3(effect.positionOffset) || !Is_BoundedFloat3(effect.rotationDegrees) ||
				!Is_BoundedFloat3(effect.scale) || effect.scale.x < MIN_SCALE || effect.scale.y < MIN_SCALE ||
				effect.scale.z < MIN_SCALE || value.PresentationSpanMs() > MAX_DURATION_MS)
			{
				outStatus = "Invalid World Object effect track: " + value.sequenceId + "/" + effect.effectTrackId;
				return false;
			}
		}

		if (!value.colliderTracks.empty() && (motion.spawnHalfExtents.x != 0.f || motion.spawnHalfExtents.y != 0.f ||
											  motion.spawnHalfExtents.z != 0.f || motion.spreadDegrees != 0.f))
		{
			outStatus = "Collider tracks require deterministic Motion emission positions: " + value.sequenceId;
			return false;
		}

		unordered_set<string> colliderIds;

		for (const auto& collider : value.colliderTracks)
		{
			const bool hook = collider.behavior == "HOOK_CAPTURE";
			const bool damage = collider.behavior == "DAMAGE";
			const bool slotExists =
				(ranges::find(value.tracks, collider.slotId, &WORLD_SEQUENCE_TRACK::slotId) != value.tracks.end());

			// 실패 조건 1. 충돌 트랙의 저장 ID와 대상·시간·모양 입력은 같은 판정 계약을 만족해야 한다.
			// 실패 조건 2. 훅이나 부착을 쓰는 종류에서만 전용 필드를 허용해 일반 충돌체와 구분한다.
			if (!Is_ValidStableId(collider.colliderTrackId) || !colliderIds.insert(collider.colliderTrackId).second ||
				!Is_ValidStableId(collider.slotId) || !slotExists ||
				(collider.shape != "BOX" && collider.shape != "CYLINDER") ||
				(collider.shape == "CYLINDER" &&
				 (hook || std::abs(collider.halfExtents.x - collider.halfExtents.z) > .0001f)) ||
				collider.durationMs == 0u || uint64_t(collider.startMs) + collider.durationMs > value.durationMs ||
				!Is_BoundedFloat3(collider.positionOffset) || !Is_BoundedFloat3(collider.halfExtents) ||
				collider.halfExtents.x <= .001f || collider.halfExtents.y <= .001f || collider.halfExtents.z <= .001f ||
				collider.halfExtents.x > 1000.f || collider.halfExtents.y > 1000.f || collider.halfExtents.z > 1000.f ||
				!std::isfinite(collider.yawDegrees) || std::abs(collider.yawDegrees) > 36000.f ||
				(!hook && !damage && collider.behavior != "INSTANT_DEATH") || !std::isfinite(collider.damagePercent) ||
				(damage ? collider.damagePercent < 1.f || collider.damagePercent > 100.f ||
							  std::floor(collider.damagePercent) != collider.damagePercent
						: collider.damagePercent != 0.f) ||
				!Is_BoundedFloat3(collider.gripLocalOffset) || collider.attachmentBone.size() > 256u ||
				!Is_ValidUtf8DisplayText(collider.attachmentBone) ||
				(!hook && (!collider.attachmentBone.empty() || collider.gripLocalOffset.x != 0.f ||
						   collider.gripLocalOffset.y != 0.f || collider.gripLocalOffset.z != 0.f)))
			{
				outStatus = "Invalid World Object collider track: " + value.sequenceId + "/" + collider.colliderTrackId;
				return false;
			}
		}

		unordered_set<string> slotIds;

		for (const WORLD_SEQUENCE_TRACK& track : value.tracks)
		{
			// 판단 3. 서로 다른 track이 같은 slot을 소유하지 않도록 문서 단위 중복 검사 유지.
			if (!slotIds.insert(track.slotId).second)
			{
				outStatus = "Invalid track in world sequence template: " + value.sequenceId;
				return false;
			}

			if (!Validate_TransformTrack(track, value.durationMs, outStatus))
			{
				outStatus += " in template: " + value.sequenceId;
				return false;
			}
		}

		unordered_set<string> materialTargets;

		for (const auto& track : value.materialTracks)
		{
			if (!Is_ValidStableId(track.slotId) || track.materialName.empty() || track.materialName.size() > 256u ||
				!Is_ValidUtf8DisplayText(track.materialName) ||
				!materialTargets.insert(track.slotId + ":" + track.materialName).second || track.curves.empty() ||
				track.curves.size() > 64u ||
				((ranges::find(value.tracks, track.slotId, &WORLD_SEQUENCE_TRACK::slotId) == value.tracks.end()) &&
				 (ranges::find(value.animationTracks, track.slotId, &WORLD_SEQUENCE_ANIMATION_TRACK::slotId) ==
				  value.animationTracks.end())))
			{
				outStatus = "Invalid World material track target: " + value.sequenceId;
				return false;
			}

			unordered_set<string> parameters;

			for (const auto& curve : track.curves)
			{
				if (curve.parameter.empty() || curve.parameter.size() > 128u ||
					!Is_ValidUtf8DisplayText(curve.parameter) || !parameters.insert(curve.parameter).second ||
					curve.keys.empty() || curve.keys.size() > 4096u || curve.keys.front().timeMs != 0u ||
					curve.keys.back().timeMs != value.durationMs)
				{
					outStatus = "World material curve must cover its motion: " + value.sequenceId;
					return false;
				}

				for (size_t index = 0u; index < curve.keys.size(); ++index)
				{
					const auto& key = curve.keys[index];
					bool invalidValue = false;

					for (float valueComponent : key.value)
					{
						if (!std::isfinite(valueComponent) || std::abs(valueComponent) > 1000000.f)
						{
							invalidValue = true;
							break;
						}
					}

					if (key.timeMs > value.durationMs || (index && key.timeMs <= curve.keys[index - 1u].timeMs) ||
						invalidValue)
					{
						outStatus = "Invalid World material key: " + value.sequenceId;
						return false;
					}
				}
			}
		}

		/* An animation slot may carry an ordered clip chain, so its rows are
		   checked against the slot's previous start instead of a plain unique
		   set. A slot still may not be both a transform and an animation slot. */
		unordered_map<string, uint32_t> animationSlotStarts;

		for (const WORLD_SEQUENCE_ANIMATION_TRACK& track : value.animationTracks)
		{
			const auto chained = animationSlotStarts.find(track.slotId);
			const bool_t firstOfSlot = animationSlotStarts.end() == chained;

			/* A slot may carry both a transform track and a clip chain so one
			   binding can walk an animated prop while it plays. Only a second
			   animation chain on the same slot is a conflict. */
			if (!Is_ValidStableId(track.slotId) || track.clipName.empty() || track.clipName.size() > 128u ||
				!Is_ValidUtf8DisplayText(track.clipName) || track.displayName.size() > 128u ||
				!Is_ValidUtf8DisplayText(track.displayName) || !std::isfinite(track.playbackRate) ||
				track.playbackRate < 0.05f || track.playbackRate > 8.f || track.startMs >= value.durationMs ||
				track.sourceStartMs > MAX_DURATION_MS || track.sourceEndMs > MAX_DURATION_MS ||
				(track.sourceEndMs != 0u && track.sourceEndMs <= track.sourceStartMs) ||
				(!firstOfSlot && track.startMs <= chained->second))
			{
				outStatus = "Invalid animation track in world sequence template: " + value.sequenceId;
				return false;
			}

			animationSlotStarts[track.slotId] = track.startMs;
		}
	}

	/* One binding drives one slot, so a slot whose clips are chained still
	   needs exactly one. */

	unordered_set<string> instanceIds;

	for (const WORLD_SEQUENCE_INSTANCE& value : m_Instances)
	{
		const WORLD_SEQUENCE_TEMPLATE* targetTemplate = Find_Template(value.templateId);

		if (!Is_ValidStableId(value.instanceId) || !instanceIds.insert(value.instanceId).second ||
			nullptr == targetTemplate || value.startDelayMs > MAX_DURATION_MS || !std::isfinite(value.playbackSpeed) ||
			value.playbackSpeed < 0.05f || value.playbackSpeed > 8.f ||
			(value.anchorKind != "WORLD" && value.anchorKind != "PLAYER" && value.anchorKind != "BOSS") ||
			!Is_BoundedFloat3(value.position) || value.bindings.size() != Count_BoundSlots(*targetTemplate))
		{
			outStatus = "Invalid world sequence instance: " + value.instanceId;
			return false;
		}

		if (value.loopFullPresentation &&
			(value.motionEnd != WORLD_SEQUENCE_MOTION_END::LOOP || value.bindings.size() != 1u ||
			 value.bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE))
		{
			outStatus = "Full presentation loop requires one looping Object Resource: " + value.instanceId;
			return false;
		}

		if (!targetTemplate->colliderTracks.empty() &&
			(value.bindings.size() != 1u ||
			 value.bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
			 value.anchorKind != "WORLD"))
		{
			outStatus = "Collider tracks require one WORLD Object Resource binding: " + value.instanceId;
			return false;
		}

		if (!targetTemplate->effectTracks.empty() &&
			(value.bindings.size() != 1u ||
			 value.bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE))
		{
			outStatus = "Effect lanes require one Object Resource binding: " + value.instanceId;
			return false;
		}

		for (const auto& subtitle : targetTemplate->subtitleTracks)
		{
			if (subtitle.position != "BALLOON")
			{
				continue;
			}

			bool hasObject = false;

			for (const auto& binding : value.bindings)
			{
				if (binding.slotId == subtitle.slotId &&
					binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
				{
					hasObject = true;
					break;
				}
			}

			if (!hasObject)
			{
				outStatus = "World balloon subtitle requires its Object Resource binding: " + value.instanceId;
				return false;
			}
		}

		if (value.walkableSurface)
		{
			const auto& surface = *value.walkableSurface;

			if (!std::isfinite(surface.radiusM) || surface.radiusM < 0.001f || surface.radiusM > 1000.f ||
				!std::isfinite(surface.localHeightM) || std::abs(surface.localHeightM) > 10000.f ||
				value.bindings.size() != 1u ||
				value.bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT ||
				value.anchorKind != "WORLD" || value.motionEnd != WORLD_SEQUENCE_MOTION_END::STOP ||
				targetTemplate->tracks.size() != 1u || !targetTemplate->animationTracks.empty())
			{
				outStatus = "Walkable surface requires one static Map placement: " + value.instanceId;
				return false;
			}

			const auto& keys = targetTemplate->tracks.front().keys;
			const auto& first = keys.front();

			for (const auto& key : keys)
			{
				// 판단 4. 실수 연산 결과에는 작은 오차가 남을 수 있어 정확한 같음 대신 허용 오차로 경계를 정한다.
				if (std::abs(key.rotationQuaternion.x) > 0.00001f || std::abs(key.rotationQuaternion.z) > 0.00001f ||
					key.positionOffset.x != first.positionOffset.x || key.positionOffset.y != first.positionOffset.y ||
					key.positionOffset.z != first.positionOffset.z ||
					key.scaleMultiplier.x != first.scaleMultiplier.x ||
					key.scaleMultiplier.y != first.scaleMultiplier.y ||
					key.scaleMultiplier.z != first.scaleMultiplier.z || key.scaleMultiplier.x <= 0.f ||
					key.scaleMultiplier.y <= 0.f || std::abs(key.scaleMultiplier.x - key.scaleMultiplier.z) > 0.00001f)
				{
					outStatus = "Walkable surface needs fixed position/scale and Y rotation only: " + value.instanceId;
					return false;
				}
			}
		}

		unordered_set<string> boundSlots;
		unordered_set<string> boundTargets;

		for (const WORLD_SEQUENCE_BINDING& binding : value.bindings)
		{
			if (!binding.previewNpcPlacementId.empty())
			{
				const auto* object = Find_ObjectResource(binding.targetId);

				// 판단 5. object의 멤버 modelAssetId에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE || !object || !object->animated ||
					!object->sequenceInstanceId.empty() || object->combatBody ||
					!object->presentationBossArchetypeId.empty() || value.anchorKind != "WORLD" ||
					(value.motionEnd != WORLD_SEQUENCE_MOTION_END::STOP &&
					 value.motionEnd != WORLD_SEQUENCE_MOTION_END::HOLD) ||
					value.bindings.size() != 1u || targetTemplate->objectMotion.EmissionCount() != 1u ||
					!targetTemplate->colliderTracks.empty() || !Is_ValidStableId(binding.previewNpcPlacementId))
				{
					outStatus = "NPC preview requires one animated WORLD visual without combat";
					return false;
				}
			}

			const auto transformSlot =
				ranges::find(targetTemplate->tracks, binding.slotId, &WORLD_SEQUENCE_TRACK::slotId);

			for (const auto& material : targetTemplate->materialTracks)
			{
				if (material.slotId == binding.slotId)
				{
					const auto* resource = binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE
											   ? Find_ObjectResource(binding.targetId)
											   : nullptr;

					if (!resource || !resource->materialProfile ||
						resource->materialProfile->materialName != material.materialName)
					{
						outStatus =
							"World material track requires its exact Object material profile: " + value.instanceId;
						return false;
					}

					for (const auto& curve : material.curves)
					{
						if (!resource->materialProfile->parameters.contains(curve.parameter))
						{
							outStatus = "World material curve parameter is absent from its profile: " + curve.parameter;
							return false;
						}

						for (const auto& key : curve.keys)
						{
							auto profile = *resource->materialProfile;
							profile.parameters[curve.parameter] = key.value;

							if (!Validate_MaterialProfile(profile))
							{
								outStatus =
									"World material curve key is outside its native profile: " + curve.parameter;
								return false;
							}
						}
					}
				}
			}

			const bool colliderSlot =
				(ranges::find(targetTemplate->colliderTracks, binding.slotId, &WORLD_SEQUENCE_COLLIDER_TRACK::slotId) !=
				 targetTemplate->colliderTracks.end());

			if (colliderSlot && binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
			{
				outStatus =
					"Collider tracks require an Object Resource binding: " + value.instanceId + "/" + binding.slotId;
				return false;
			}

			const auto animationSlot =
				ranges::find(targetTemplate->animationTracks, binding.slotId, &WORLD_SEQUENCE_ANIMATION_TRACK::slotId);
			uint64_t targetId = 0;
			const string uniqueTarget = string(TargetKind_ToString(binding.targetKind)) + ":" + binding.targetId;
			const bool_t hasTransformSlot = targetTemplate->tracks.end() != transformSlot;

			if (hasTransformSlot && binding.targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
			{
				const auto& scale = transformSlot->keys.front().scaleMultiplier;

				if (scale.x < 0.f || scale.y < 0.f || scale.z < 0.f)
				{
					outStatus = "Signed scale requires an Object Resource binding: " + value.instanceId;
					return false;
				}
			}

			const bool_t hasAnimationSlot = targetTemplate->animationTracks.end() != animationSlot;

			/* A Deploy target may carry a transform track alongside its clip
			   chain so one binding can walk an animated prop while it plays.
			   A map placement has no clips, so an animation slot there is
			   still a mistake. */
			const bool_t bindingShapeIsValid = WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT == binding.targetKind
												   ? hasAnimationSlot
												   : (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE
														  ? (hasTransformSlot || hasAnimationSlot)
														  : (hasTransformSlot && !hasAnimationSlot));

			if (!boundSlots.insert(binding.slotId).second ||
				(binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE
					 ? !Is_ValidStableId(binding.targetId)
					 : !Parse_Uint64Text(binding.targetId, targetId)) ||
				!boundTargets.insert(uniqueTarget).second || !bindingShapeIsValid)
			{
				outStatus = "Invalid binding in world sequence instance: " + value.instanceId;
				return false;
			}

			/* The binding's own kind decides which target table admits it. A
			   Deploy slot that also carries a transform track is still a
			   Deploy binding. */
			if (WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE == binding.targetKind)
			{
				const auto* object = Find_ObjectResource(binding.targetId);
				bool colliderBone = false;

				for (const auto& collider : targetTemplate->colliderTracks)
				{
					if (collider.slotId == binding.slotId && !collider.attachmentBone.empty())
					{
						colliderBone = true;
						break;
					}
				}

				if (!object || object->modelAssetId.empty() || !object->sequenceInstanceId.empty() ||
					((hasAnimationSlot || colliderBone) && !object->animated) ||
					(colliderSlot && object->anchorKind != "WORLD") ||
					((value.anchorKind == "BOSS" || object->anchorKind == "BOSS") &&
					 (value.anchorKind != "BOSS" || object->anchorKind != "BOSS" || value.bindings.size() != 1u)))
				{
					outStatus = "Invalid object resource binding: " + value.instanceId + "/" + binding.slotId;
					return false;
				}

				continue;
			}

			if (value.anchorKind != "WORLD" || value.position.x != 0.f || value.position.y != 0.f ||
				value.position.z != 0.f)
			{
				outStatus = "Placed sequences cannot use object instance anchors: " + value.instanceId;
				return false;
			}

			if (WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT == binding.targetKind)
			{
				const auto deploy = availableDeployPlacements.find(targetId);

				// 판단 6. availableDeployPlacements의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
				if (availableDeployPlacements.end() == deploy || !deploy->second.animationTargetSupported)
				{
					outStatus = "Invalid animated Deploy binding in world sequence instance: " + value.instanceId +
								"/" + binding.slotId;
					return false;
				}

				/* Every clip of the chain must exist on the prop, not just the
				   first, so a mistyped later beat fails here instead of part
				   way through the cutscene. */
				for (const WORLD_SEQUENCE_ANIMATION_TRACK& track : targetTemplate->animationTracks)
				{
					// 판단 7. 이번 순회가 찾는 슬롯 ID는 binding다. track.slotId가 다른 항목에는 같은 처리를 적용하지 않는다.
					if (track.slotId != binding.slotId)
					{
						continue;
					}

					if (deploy->second.animationClips.end() == std::find(
																   deploy->second.animationClips.begin(),
																   deploy->second.animationClips.end(),
																   track.clipName))
					{
						outStatus = "Invalid animated Deploy clip in world sequence instance: " + value.instanceId +
									"/" + track.clipName;
						return false;
					}
				}

				continue;
			}

			const auto placement = availablePlacements.find(targetId);

			if (WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT != binding.targetKind ||
				availablePlacements.end() == placement || !placement->second.sequenceTargetSupported)
			{
				outStatus =
					"Invalid map binding in world sequence instance: " + value.instanceId + "/" + binding.slotId;
				return false;
			}

			const float3_t& baselineScale = placement->second.signedScale;

			if (value.walkableSurface && (baselineScale.x <= 0.f || baselineScale.y <= 0.f ||
										  std::abs(baselineScale.x - baselineScale.z) > 0.00001f))
			{
				outStatus = "Walkable surface placement scale must be positive and uniform in X/Z: " + value.instanceId;
				return false;
			}

			for (const WORLD_SEQUENCE_TRANSFORM_KEY& key : transformSlot->keys)
			{
				const double scaleX = static_cast<double>(baselineScale.x) * static_cast<double>(key.scaleMultiplier.x);
				const double scaleY = static_cast<double>(baselineScale.y) * static_cast<double>(key.scaleMultiplier.y);
				const double scaleZ = static_cast<double>(baselineScale.z) * static_cast<double>(key.scaleMultiplier.z);
				const f32_t composedX = static_cast<f32_t>(scaleX);
				const f32_t composedY = static_cast<f32_t>(scaleY);
				const f32_t composedZ = static_cast<f32_t>(scaleZ);
				const double determinant =
					static_cast<double>(composedX) * static_cast<double>(composedY) * static_cast<double>(composedZ);
				const f32_t runtimeDeterminant = static_cast<f32_t>(determinant);

				if (!std::isfinite(composedX) || !std::isfinite(composedY) || !std::isfinite(composedZ) ||
					!std::isfinite(determinant) || !std::isfinite(runtimeDeterminant) ||
					std::abs(runtimeDeterminant) < MIN_RUNTIME_SCALE_DETERMINANT)
				{
					outStatus = "Sequence scale would create a singular map transform: " + value.instanceId + "/" +
								binding.slotId;
					return false;
				}
			}
		}
	}

	/* Resolve completion links only after every instance and binding is valid.
	   A motion changes the existing object, so it cannot switch resource or slot. */
	for (const WORLD_SEQUENCE_INSTANCE& value : m_Instances)
	{
		const bool_t next = value.motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT;

		if (string_view(MotionEnd_ToString(value.motionEnd)) == "INVALID" ||
			(next ? !Is_ValidStableId(value.nextMotionId) : !value.nextMotionId.empty()) ||
			(value.motionEnd != WORLD_SEQUENCE_MOTION_END::STOP &&
			 (value.bindings.size() != 1u ||
			  value.bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)))
		{
			outStatus = "Invalid world object motion completion: " + value.instanceId;
			return false;
		}

		if (!next)
		{
			continue;
		}

		const auto* target = Find_Instance(value.nextMotionId);

		if (!target || !target->enabled || target->bindings.size() != 1u ||
			target->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
			target->bindings.front().targetId != value.bindings.front().targetId ||
			target->bindings.front().slotId != value.bindings.front().slotId ||
			Find_Template(value.templateId)->objectMotion.count != 1u ||
			Find_Template(target->templateId)->objectMotion.count != 1u)
		{
			outStatus = "NEXT motion must target an enabled single object state with the same resource and slot: " +
						value.instanceId;
			return false;
		}
	}

	for (const WORLD_SEQUENCE_INSTANCE& value : m_Instances)
	{
		unordered_set<string> visited;
		const WORLD_SEQUENCE_INSTANCE* current = &value;
		uint32_t depth = 0u;

		while (current->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			if (!visited.insert(current->instanceId).second || ++depth > 32u)
			{
				outStatus = "World object NEXT motion chain contains a cycle or exceeds 32 links: " + value.instanceId;
				return false;
			}

			current = Find_Instance(current->nextMotionId);
		}
	}

	outStatus = "World sequence document is valid";

	return true;
}

// 파일 로드와 Movie의 실시간 Transform 편집이 같은 JSON 및 key 검증을 사용한다.
// 입력 JSON은 호출 동안만 차용하고, 실패하면 호출자가 보유한 기존 track을 그대로 남긴다.
// 호출 위치 · CWorldSequenceDocument::Load_Text
bool_t CWorldSequenceDocument::Parse_TransformTrack(
	const DATA_JSON_VALUE& trackValue, const uint32_t durationMs, WORLD_SEQUENCE_TRACK& outTrack, string& outStatus)
{
	if (!Is_ExactObject(trackValue, {"slotId", "keys"}))
	{
		outStatus = "World sequence track shape is invalid";
		return false;
	}

	const DATA_JSON_VALUE* slotId = trackValue.Find("slotId");
	const DATA_JSON_VALUE* keys = trackValue.Find("keys");
	WORLD_SEQUENCE_TRACK parsedTrack;

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 slotId의 JSON 형식을 먼저 확인한다.
	if (nullptr == slotId || !slotId->Is_String() || nullptr == keys || !keys->Is_Array() ||
		keys->Get_Array().size() > MAX_KEY_COUNT)
	{
		outStatus = "World sequence track fields are invalid";
		return false;
	}

	parsedTrack.slotId = slotId->Get_String();

	// 판단 2. parsedTrack.keys에 넣을 값은 keys->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& keyValue : keys->Get_Array())
	{
		if (!Is_ExactObject(keyValue, {"timeMs", "positionOffset", "rotationQuaternion", "scaleMultiplier", "visible"}))
		{
			outStatus = "World sequence key shape is invalid";
			return false;
		}

		WORLD_SEQUENCE_TRANSFORM_KEY parsedKey;
		const DATA_JSON_VALUE* visible = keyValue.Find("visible");

		// 판단 2-1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 visible의 JSON 형식을 먼저 확인한다.
		if (!Read_Uint32(keyValue.Find("timeMs"), parsedKey.timeMs, MAX_DURATION_MS) ||
			!Read_Float3(keyValue.Find("positionOffset"), parsedKey.positionOffset) ||
			!Read_Quaternion(keyValue.Find("rotationQuaternion"), parsedKey.rotationQuaternion) ||
			!Read_Float3(keyValue.Find("scaleMultiplier"), parsedKey.scaleMultiplier) || nullptr == visible ||
			!visible->Is_Boolean())
		{
			outStatus = "World sequence key fields are invalid";
			return false;
		}

		parsedKey.visible = visible->Get_Boolean();
		parsedTrack.keys.push_back(parsedKey);
	}

	if (!Validate_TransformTrack(parsedTrack, durationMs, outStatus))
	{
		return false;
	}

	outTrack = std::move(parsedTrack);
	outStatus.clear();

	return true;
}

// 문서 전체 검증과 이미 파싱된 실시간 편집 후보가 동일한 보간 경계를 확인한다.
// slot 중복과 binding 관계는 이 track만으로 판정할 수 없어 상위 문서 검증이 소유한다.
// 호출 위치 · CWorldSequenceDocument::Parse_TransformTrack
bool_t CWorldSequenceDocument::Validate_TransformTrack(
	const WORLD_SEQUENCE_TRACK& track, const uint32_t durationMs, string& outStatus)
{
	if (0u == durationMs || durationMs > MAX_DURATION_MS || !Is_ValidStableId(track.slotId) || track.keys.size() < 2u ||
		track.keys.size() > MAX_KEY_COUNT || 0u != track.keys.front().timeMs || durationMs != track.keys.back().timeMs)
	{
		outStatus = "Invalid world sequence transform track: " + track.slotId;
		return false;
	}

	for (size_t keyIndex = 0; keyIndex < track.keys.size(); ++keyIndex)
	{
		const WORLD_SEQUENCE_TRANSFORM_KEY& key = track.keys[keyIndex];
		const float3_t& firstScale = track.keys.front().scaleMultiplier;

		// 판단 1. 반사된 원본 모델도 허용하되 축 부호를 유지해 보간 중 영 scale에 도달하지 않게 한다.
		// 위치는 sequence-local m, 회전은 정규 quaternion, scale은 무차원 배율이다.
		if (!Is_FiniteTransform(key) || key.timeMs > durationMs ||
			(0u != keyIndex && track.keys[keyIndex - 1u].timeMs >= key.timeMs) ||
			std::signbit(firstScale.x) != std::signbit(key.scaleMultiplier.x) ||
			std::signbit(firstScale.y) != std::signbit(key.scaleMultiplier.y) ||
			std::signbit(firstScale.z) != std::signbit(key.scaleMultiplier.z))
		{
			outStatus = "Invalid world sequence transform keyframe: " + track.slotId;
			return false;
		}
	}

	outStatus.clear();

	return true;
}

// m_ObjectFolders.size() 값이 MAX_INSTANCE_COUNT 초과인 경우 또는 m_ObjectResources.size() 값이 MAX_INSTANCE_COUNT 초과인 경우 false를 반환한다.
bool_t CWorldSequenceDocument::Validate_ObjectHierarchy(string& outStatus) const
{
	if (m_ObjectFolders.size() > MAX_INSTANCE_COUNT || m_ObjectResources.size() > MAX_INSTANCE_COUNT)
	{
		outStatus = "World object hierarchy exceeds its limits";
		return false;
	}

	unordered_map<string, OBJECT_HIERARCHY_NODE> nodes;

	for (const auto& folder : m_ObjectFolders)
	{
		if (!Add_HierarchyNode(nodes, folder.folderId, folder.displayName, folder.anchorKind, folder.parentId))
		{
			outStatus = "Invalid or duplicate Object folder: " + folder.folderId;
			return false;
		}
	}

	for (const auto& object : m_ObjectResources)
	{
		if (!Add_HierarchyNode(nodes, object.objectId, object.displayName, object.anchorKind, object.parentId))
		{
			outStatus = "Invalid or duplicate Object hierarchy entry: " + object.objectId;
			return false;
		}
	}

	for (const auto& [id, node] : nodes)
	{
		unordered_set<string> visited{id};
		const OBJECT_HIERARCHY_NODE* current = &node;
		size_t depth = 0;

		while (!current->parent->empty())
		{
			const auto found = nodes.find(*current->parent);

			// 판단 1. nodes의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
			if (found == nodes.end() || *found->second.anchor != *node.anchor)
			{
				outStatus = "Object parent must exist in the same anchor category: " + id;
				return false;
			}

			// 판단 2. visited의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!visited.insert(found->first).second || ++depth > 64u)
			{
				outStatus = "Object hierarchy contains a cycle or exceeds 64 parents: " + id;
				return false;
			}

			current = &found->second;
		}
	}

	return true;
}

bool_t CWorldSequenceDocument::Build_PlaybackSubset(
	const vector<string>& roots, CWorldSequenceDocument& out, string& status) const
{
	CWorldSequenceDocument staged;
	staged.m_AreaId = m_AreaId;
	staged.m_iRevision = m_iRevision;
	unordered_set<string> instances, objects, templates;
	vector<string> pending = roots;

	// 판단 1. pending에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (pending.empty())
	{
		status = "World playback selection is empty.";
		return false;
	}

	for (size_t index = 0u; index < pending.size(); ++index)
	{
		const string id = pending[index];

		if (const auto* object = Find_ObjectResource(id))
		{
			// 판단 2. objects의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
			if (!objects.insert(id).second)
			{
				continue;
			}

			staged.m_ObjectResources.push_back(*object);
			// Folder ancestry is authoring organization, not a playback dependency.
			staged.m_ObjectResources.back().parentId.clear();

			if (!object->sequenceInstanceId.empty())
			{
				pending.push_back(object->sequenceInstanceId);
			}

			if (!object->defaultMotionInstanceId.empty())
			{
				pending.push_back(object->defaultMotionInstanceId);
			}

			pending.insert(pending.end(), object->motionInstanceIds.begin(), object->motionInstanceIds.end());

			if (!object->modelAssetId.empty())
			{
				// 판단 3. pending에 넣을 값은 m_Instances의 각 항목에서 가져온다.
				for (const auto& motion : m_Instances)
				{
					if (Uses_ObjectResource(motion, id))
					{
						pending.push_back(motion.instanceId);
					}
				}
			}

			continue;
		}

		if (!instances.insert(id).second)
		{
			continue;
		}

		const auto* instance = Find_Instance(id);
		const auto* sequence = instance ? Find_Template(instance->templateId) : nullptr;

		// 판단 4. instance의 멤버 motionEnd에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!instance || !sequence)
		{
			status = "World playback dependency is unavailable: " + id;
			return false;
		}

		staged.m_Instances.push_back(*instance);

		if (templates.insert(sequence->sequenceId).second)
		{
			staged.m_Templates.push_back(*sequence);
		}

		if (instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			pending.push_back(instance->nextMotionId);
		}

		for (const auto& binding : instance->bindings)
		{
			if (binding.targetKind == WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE)
			{
				pending.push_back(binding.targetId);
			}
		}

		if (instances.size() > MAX_INSTANCE_COUNT || objects.size() > MAX_INSTANCE_COUNT ||
			templates.size() > MAX_TEMPLATE_COUNT)
		{
			status = "World playback dependency closure exceeds document capacity.";
			return false;
		}
	}

	out = std::move(staged);
	status.clear();

	return true;
}

// m_Templates, m_Instances, m_ObjectResources에 보관한 항목을 비운다.
void CWorldSequenceDocument::Reset_Empty(const string& areaId)
{
	m_AreaId = areaId;
	m_iRevision = 1;
	m_Templates.clear();
	m_Instances.clear();
	m_ObjectResources.clear();
	m_ObjectFolders.clear();
}

// 문서가 수정되었음을 표시하려고 revision을 증가시키되 최댓값에서 순환하지 않는다.
void CWorldSequenceDocument::Touch()
{
	// 판단 1. m_iRevision가 최댓값에서 0으로 되감기면 이전 값과 구분할 수 없다. 더 표현할 수 있을 때만 하나 증가시킨다.
	if (m_iRevision < (numeric_limits<uint32_t>::max)())
	{
		++m_iRevision;
	}
}

// m_Templates에서 sequenceId 값이 sequenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
Client::WORLD_SEQUENCE_TEMPLATE* CWorldSequenceDocument::Find_Template(const string& sequenceId)
{
	const auto found = ranges::find(m_Templates, sequenceId, &WORLD_SEQUENCE_TEMPLATE::sequenceId);

	return m_Templates.end() == found ? nullptr : &*found;
}

// m_Templates에서 sequenceId 값이 sequenceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::WORLD_SEQUENCE_TEMPLATE* CWorldSequenceDocument::Find_Template(const string& sequenceId) const
{
	const auto found = ranges::find(m_Templates, sequenceId, &WORLD_SEQUENCE_TEMPLATE::sequenceId);

	return m_Templates.end() == found ? nullptr : &*found;
}

// m_Instances에서 instanceId 값이 instanceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
Client::WORLD_SEQUENCE_INSTANCE* CWorldSequenceDocument::Find_Instance(const string& instanceId)
{
	const auto found = ranges::find(m_Instances, instanceId, &WORLD_SEQUENCE_INSTANCE::instanceId);

	return m_Instances.end() == found ? nullptr : &*found;
}

// m_Instances에서 instanceId 값이 instanceId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::WORLD_SEQUENCE_INSTANCE* CWorldSequenceDocument::Find_Instance(const string& instanceId) const
{
	const auto found = ranges::find(m_Instances, instanceId, &WORLD_SEQUENCE_INSTANCE::instanceId);

	return m_Instances.end() == found ? nullptr : &*found;
}

static bool Is_EqualScalar(const f32_t left, const f32_t right)
{
	return left == right;
}

static bool Is_EqualVector(const float3_t& left, const float3_t& right)
{
	return Is_EqualScalar(left.x, right.x) && Is_EqualScalar(left.y, right.y) && Is_EqualScalar(left.z, right.z);
}

static bool Is_EqualVector(const float4_t& left, const float4_t& right)
{
	return Is_EqualScalar(left.x, right.x) && Is_EqualScalar(left.y, right.y) && Is_EqualScalar(left.z, right.z) &&
		   Is_EqualScalar(left.w, right.w);
}

// objectId, displayName, parentId, anchorKind 등의 멤버를 서로 대조해 입력 상태가 일치하는지 판정한다.
bool_t CWorldSequenceDocument::Is_Equivalent(const CWorldSequenceDocument& other) const
{

	if (m_AreaId != other.m_AreaId || m_iRevision != other.m_iRevision ||
		m_Templates.size() != other.m_Templates.size() || m_Instances.size() != other.m_Instances.size() ||
		m_ObjectResources.size() != other.m_ObjectResources.size() || m_ObjectFolders != other.m_ObjectFolders)
	{
		return false;
	}

	for (size_t index = 0u; index < m_ObjectResources.size(); ++index)
	{
		const auto& left = m_ObjectResources[index];
		const auto& right = other.m_ObjectResources[index];

		// 변경 판정 1. 객체 ID만 같아도 모델·표현·동작 연결이 다르면 같은 객체 정의로 볼 수 없다.
		// 변경 판정 2. 기본 모션 등 참조까지 대조해 하나라도 달라지면 변경으로 판정한다.
		if (left.objectId != right.objectId || left.displayName != right.displayName ||
			left.parentId != right.parentId || left.anchorKind != right.anchorKind ||
			left.anchorBossArchetypeId != right.anchorBossArchetypeId || left.anchorBone != right.anchorBone ||
			left.modelAssetId != right.modelAssetId || left.diffuseTextureAssetId != right.diffuseTextureAssetId ||
			left.materialProfile != right.materialProfile ||
			left.materialSourceModelAssetId != right.materialSourceModelAssetId ||
			left.mapMaterialBindings != right.mapMaterialBindings ||
			left.animationSetAssetId != right.animationSetAssetId ||
			left.presentationBossArchetypeId != right.presentationBossArchetypeId ||
			left.modelPreScale != right.modelPreScale || left.animated != right.animated ||
			!Is_EqualVector(left.scale, right.scale) || left.sequenceInstanceId != right.sequenceInstanceId ||
			left.motionInstanceIds != right.motionInstanceIds ||
			left.defaultMotionInstanceId != right.defaultMotionInstanceId)
		{
			return false;
		}

		if (left.combatBody.has_value() != right.combatBody.has_value() ||
			(left.combatBody &&
			 (left.combatBody->maxHp != right.combatBody->maxHp || left.combatBody->shape != right.combatBody->shape ||
			  left.combatBody->lifetimePolicy != right.combatBody->lifetimePolicy ||
			  !Is_EqualVector(left.combatBody->localCenterM, right.combatBody->localCenterM) ||
			  !Is_EqualVector(left.combatBody->halfExtentsM, right.combatBody->halfExtentsM))))
		{
			return false;
		}
	}

	for (size_t templateIndex = 0u; templateIndex < m_Templates.size(); ++templateIndex)
	{
		const WORLD_SEQUENCE_TEMPLATE& left = m_Templates[templateIndex];
		const WORLD_SEQUENCE_TEMPLATE& right = other.m_Templates[templateIndex];

		// 변경 판정 1. 시퀀스 ID 외에도 시간축과 트랙 구성이 같아야 동등한 재생 정의다.
		// 변경 판정 2. 객체 모션과 방출 목록의 구성까지 확인해 바뀐 시퀀스를 그대로 재사용하지 않는다.
		if (left.sequenceId != right.sequenceId || left.displayName != right.displayName ||
			left.category != right.category || left.durationMs != right.durationMs ||
			left.interpolation != right.interpolation || left.tracks.size() != right.tracks.size() ||
			left.animationTracks.size() != right.animationTracks.size() ||
			left.effectTracks.size() != right.effectTracks.size() ||
			left.colliderTracks.size() != right.colliderTracks.size() || left.soundTracks != right.soundTracks ||
			left.subtitleTracks != right.subtitleTracks || left.materialTracks != right.materialTracks ||
			!Is_EqualVector(left.objectMotion.velocity, right.objectMotion.velocity) ||
			!Is_EqualVector(left.objectMotion.acceleration, right.objectMotion.acceleration) ||
			!Is_EqualVector(left.objectMotion.angularVelocityDegrees, right.objectMotion.angularVelocityDegrees) ||
			!Is_EqualVector(
				left.objectMotion.revolutionDegreesPerSecond,
				right.objectMotion.revolutionDegreesPerSecond) ||
			!Is_EqualVector(left.objectMotion.revolutionOffset, right.objectMotion.revolutionOffset) ||
			!Is_EqualVector(left.objectMotion.spawnHalfExtents, right.objectMotion.spawnHalfExtents) ||
			left.objectMotion.count != right.objectMotion.count ||
			left.objectMotion.intervalMs != right.objectMotion.intervalMs ||
			left.objectMotion.spreadDegrees != right.objectMotion.spreadDegrees ||
			left.objectMotion.seed != right.objectMotion.seed ||
			left.objectMotion.emissions.size() != right.objectMotion.emissions.size())
		{
			return false;
		}

		for (size_t index = 0; index < left.objectMotion.emissions.size(); ++index)
		{
			const auto& a = left.objectMotion.emissions[index];
			const auto& b = right.objectMotion.emissions[index];

			if (!Is_EqualVector(a.positionOffset, b.positionOffset) || !Is_EqualScalar(a.yawDegrees, b.yawDegrees) ||
				a.startDelayMs != b.startDelayMs)
			{
				return false;
			}
		}

		for (size_t index = 0; index < left.effectTracks.size(); ++index)
		{
			const auto& a = left.effectTracks[index];
			const auto& b = right.effectTracks[index];

			if (a.effectTrackId != b.effectTrackId || a.slotId != b.slotId || a.resourceKind != b.resourceKind ||
				a.resourceId != b.resourceId || a.fitEffectToDuration != b.fitEffectToDuration ||
				a.loopEffectToDuration != b.loopEffectToDuration || a.followObject != b.followObject ||
				a.inheritObjectRotation != b.inheritObjectRotation || a.bone != b.bone || a.timing != b.timing ||
				a.startMs != b.startMs || a.durationMs != b.durationMs ||
				!Is_EqualVector(a.positionOffset, b.positionOffset) ||
				!Is_EqualVector(a.rotationDegrees, b.rotationDegrees) || !Is_EqualVector(a.scale, b.scale))
			{
				return false;
			}
		}

		for (size_t index = 0; index < left.colliderTracks.size(); ++index)
		{
			const auto& a = left.colliderTracks[index];
			const auto& b = right.colliderTracks[index];

			if (a.colliderTrackId != b.colliderTrackId || a.slotId != b.slotId || a.startMs != b.startMs ||
				a.durationMs != b.durationMs || !Is_EqualVector(a.positionOffset, b.positionOffset) ||
				!Is_EqualVector(a.halfExtents, b.halfExtents) || !Is_EqualScalar(a.yawDegrees, b.yawDegrees) ||
				a.shape != b.shape || a.behavior != b.behavior || !Is_EqualScalar(a.damagePercent, b.damagePercent) ||
				!Is_EqualVector(a.gripLocalOffset, b.gripLocalOffset) || a.attachmentBone != b.attachmentBone)
			{
				return false;
			}
		}

		for (size_t trackIndex = 0u; trackIndex < left.tracks.size(); ++trackIndex)
		{
			const WORLD_SEQUENCE_TRACK& leftTrack = left.tracks[trackIndex];
			const WORLD_SEQUENCE_TRACK& rightTrack = right.tracks[trackIndex];

			if (leftTrack.slotId != rightTrack.slotId || leftTrack.keys.size() != rightTrack.keys.size())
			{
				return false;
			}

			for (size_t keyIndex = 0u; keyIndex < leftTrack.keys.size(); ++keyIndex)
			{
				const WORLD_SEQUENCE_TRANSFORM_KEY& leftKey = leftTrack.keys[keyIndex];
				const WORLD_SEQUENCE_TRANSFORM_KEY& rightKey = rightTrack.keys[keyIndex];

				if (leftKey.timeMs != rightKey.timeMs ||
					!Is_EqualVector(leftKey.positionOffset, rightKey.positionOffset) ||
					!Is_EqualVector(leftKey.rotationQuaternion, rightKey.rotationQuaternion) ||
					!Is_EqualVector(leftKey.scaleMultiplier, rightKey.scaleMultiplier) ||
					leftKey.visible != rightKey.visible)
				{
					return false;
				}
			}
		}

		for (size_t trackIndex = 0u; trackIndex < left.animationTracks.size(); ++trackIndex)
		{
			const WORLD_SEQUENCE_ANIMATION_TRACK& leftTrack = left.animationTracks[trackIndex];
			const WORLD_SEQUENCE_ANIMATION_TRACK& rightTrack = right.animationTracks[trackIndex];

			if (leftTrack.slotId != rightTrack.slotId || leftTrack.startMs != rightTrack.startMs ||
				leftTrack.sourceStartMs != rightTrack.sourceStartMs ||
				leftTrack.sourceEndMs != rightTrack.sourceEndMs || leftTrack.clipName != rightTrack.clipName ||
				leftTrack.displayName != rightTrack.displayName ||
				!Is_EqualScalar(leftTrack.playbackRate, rightTrack.playbackRate) || leftTrack.loop != rightTrack.loop ||
				leftTrack.holdLastFrame != rightTrack.holdLastFrame)
			{
				return false;
			}
		}
	}

	// 판단 1. 조건을 만족한 시점의 반환값은 false이다. 끝까지 순회한 뒤의 반환값은 true이다.
	for (size_t instanceIndex = 0u; instanceIndex < m_Instances.size(); ++instanceIndex)
	{
		const WORLD_SEQUENCE_INSTANCE& left = m_Instances[instanceIndex];
		const WORLD_SEQUENCE_INSTANCE& right = other.m_Instances[instanceIndex];

		if (left.instanceId != right.instanceId || left.templateId != right.templateId ||
			left.enabled != right.enabled || left.startDelayMs != right.startDelayMs ||
			!Is_EqualScalar(left.playbackSpeed, right.playbackSpeed) || left.bindings.size() != right.bindings.size() ||
			left.anchorKind != right.anchorKind || !Is_EqualVector(left.position, right.position) ||
			left.motionEnd != right.motionEnd || left.loopFullPresentation != right.loopFullPresentation ||
			left.nextMotionId != right.nextMotionId)
		{
			return false;
		}

		if (left.walkableSurface.has_value() != right.walkableSurface.has_value() ||
			(left.walkableSurface &&
			 (!Is_EqualScalar(left.walkableSurface->radiusM, right.walkableSurface->radiusM) ||
			  !Is_EqualScalar(left.walkableSurface->localHeightM, right.walkableSurface->localHeightM))))
		{
			return false;
		}

		for (size_t bindingIndex = 0u; bindingIndex < left.bindings.size(); ++bindingIndex)
		{
			if (left.bindings[bindingIndex].slotId != right.bindings[bindingIndex].slotId ||
				left.bindings[bindingIndex].targetKind != right.bindings[bindingIndex].targetKind ||
				left.bindings[bindingIndex].targetId != right.bindings[bindingIndex].targetId ||
				left.bindings[bindingIndex].previewNpcPlacementId != right.bindings[bindingIndex].previewNpcPlacementId)
			{
				return false;
			}
		}
	}

	return true;
}

static bool Is_SamePose(const WORLD_SEQUENCE_TRANSFORM_KEY& a, const WORLD_SEQUENCE_TRANSFORM_KEY& b)
{
	return a.positionOffset.x == b.positionOffset.x && a.positionOffset.y == b.positionOffset.y &&
		   a.positionOffset.z == b.positionOffset.z && a.rotationQuaternion.x == b.rotationQuaternion.x &&
		   a.rotationQuaternion.y == b.rotationQuaternion.y && a.rotationQuaternion.z == b.rotationQuaternion.z &&
		   a.rotationQuaternion.w == b.rotationQuaternion.w && a.scaleMultiplier.x == b.scaleMultiplier.x &&
		   a.scaleMultiplier.y == b.scaleMultiplier.y && a.scaleMultiplier.z == b.scaleMultiplier.z &&
		   a.visible == b.visible;
}

// 직접 호출 · CWorldObjectTool::Apply_AnimationEdit(WorldObjectTool.cpp)
// durationMs 값이 current->durationMs와 같은 경우 true를 반환한다. effect.timing가 "MOTION_END"인 분기에서는 pinnedMotionEnd에 true를 기록한다.
bool_t CWorldSequenceDocument::Resize_TimelineDuration(
	const string& sequenceId,
	const uint32_t durationMs,
	const uint32_t requiredAnimationEndMs,
	const WORLD_SEQUENCE_PLACEMENT_MAP& mapPlacements,
	const WORLD_SEQUENCE_DEPLOY_MAP& deployPlacements,
	string& outStatus)
{
	auto* current = Find_Template(sequenceId);

	// 판단 1. current의 멤버 durationMs에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!current || !durationMs || durationMs > MAX_DURATION_MS || durationMs < requiredAnimationEndMs)
	{
		outStatus = "Stage duration would cut an Animation or exceed the timeline limit. Existing rows preserved.";
		return false;
	}

	if (durationMs == current->durationMs)
	{
		return true;
	}

	auto candidate = *this;
	auto* edited = candidate.Find_Template(sequenceId);

	// 판단 2. track.keys에 넣을 값은 edited->tracks의 각 항목에서 가져온다.
	for (auto& track : edited->tracks)
	{
		if (track.keys.size() < 2u)
		{
			outStatus = "Stage requires valid Transform endpoints.";
			return false;
		}

		if (durationMs > edited->durationMs)
		{
			if (track.keys.size() >= MAX_KEY_COUNT)
			{
				outStatus = "Stage extension exceeds the Transform key limit.";
				return false;
			}

			auto endpoint = track.keys.back();
			endpoint.timeMs = durationMs;
			track.keys.push_back(endpoint); // Never retime an authored key.
		}
		else
		{
			// Only trim a constant held tail. A changed pose/visibility is authored content.
			while (track.keys.size() > 1u && track.keys.back().timeMs > durationMs)
			{
				if (!Is_SamePose(track.keys.back(), track.keys[track.keys.size() - 2u]))
				{
					outStatus = "Stage shortening would cut a Transform or visibility change. Existing rows preserved.";
					return false;
				}

				auto endpoint = track.keys.back();
				track.keys.pop_back();

				if (track.keys.back().timeMs < durationMs)
				{
					endpoint.timeMs = durationMs;
					track.keys.push_back(endpoint);
					break;
				}
			}

			if (track.keys.size() < 2u)
			{
				outStatus = "Stage shortening would remove a required Transform endpoint.";
				return false;
			}
		}
	}

	for (auto& material : edited->materialTracks)
	{
		for (auto& curve : material.curves)
		{
			if (curve.keys.size() < 2u)
			{
				outStatus = "Stage requires valid material endpoints.";
				return false;
			}

			if (durationMs > edited->durationMs)
			{
				if (curve.keys.size() >= MAX_KEY_COUNT)
				{
					outStatus = "Stage extension exceeds the material key limit.";
					return false;
				}

				auto endpoint = curve.keys.back();
				endpoint.timeMs = durationMs;
				curve.keys.push_back(endpoint);
			}
			else
			{
				while (curve.keys.size() > 1u && curve.keys.back().timeMs > durationMs)
				{
					if (curve.keys.back().value != curve.keys[curve.keys.size() - 2u].value)
					{
						outStatus = "Stage shortening would cut a material change. Existing rows preserved.";
						return false;
					}

					auto endpoint = curve.keys.back();
					curve.keys.pop_back();

					if (curve.keys.back().timeMs < durationMs)
					{
						endpoint.timeMs = durationMs;
						curve.keys.push_back(endpoint);
						break;
					}
				}

				if (curve.keys.size() < 2u)
				{
					outStatus = "Stage shortening would remove a required material endpoint.";
					return false;
				}
			}
		}
	}

	bool pinnedMotionEnd = false;

	for (auto& effect : edited->effectTracks)
	{
		if (effect.timing == "MOTION_END")
		{
			effect.timing = "TIME";
			effect.startMs = edited->durationMs;
			pinnedMotionEnd = true;
		}
	}

	edited->durationMs = durationMs;

	// Validation rejects clipped starts, Collider windows and emission limits, without moving them.
	if (!candidate.Validate(mapPlacements, deployPlacements, outStatus))
	{
		outStatus = "Stage resize refused: " + outStatus + ". Existing rows preserved.";
		return false;
	}

	*current = std::move(*edited); // Keep UI references to this template valid.
	outStatus = "Stage duration updated; Animation, Effect and Collider timings are preserved.";

	if (pinnedMotionEnd)
	{
		outStatus += " Motion End Effects now use At Time to keep their previous start.";
	}

	return true;
}

// 호출 위치 · CWorldSequencePlayer::Apply_ObjectEffects(WorldSequencePlayer_Objects.cpp)
// scale가 유한하지 않은 경우 또는 scale 값이 0.f 이하인 경우 false를 반환한다. scale 값을 인자 outScale에 기록한다. 1.f 값을 outScale에 대응시켜 기록한다.
bool_t CWorldSequenceDocument::Try_EffectTimeScale(
	const WORLD_SEQUENCE_EFFECT_TRACK& effect, const f32_t sourceDurationSeconds, f32_t& outScale)
{
	if (!effect.fitEffectToDuration)
	{
		outScale = 1.f;
		return true;
	}

	// 판단 1. sourceDurationSeconds가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (effect.resourceKind != "V1_EFFECT" || !effect.durationMs || !std::isfinite(sourceDurationSeconds) ||
		sourceDurationSeconds <= 0.f)
	{
		return false;
	}

	const double rate = double(sourceDurationSeconds) * 1000. / effect.durationMs;

	if (!std::isfinite(rate) || rate <= 0. || rate > (numeric_limits<f32_t>::max)())
	{
		return false;
	}

	const f32_t scale = static_cast<f32_t>(rate);

	if (!std::isfinite(scale) || scale <= 0.f)
	{
		return false;
	}

	outScale = scale;

	return true;
}

// 직접 호출 · CWorldObjectTool::Duplicate_TimelineBox(WorldObjectTool.cpp)
// selected 값을 인자 outIndex에 기록한다. 입력 sequenceId를 Find_Template에 전달한다.
bool_t CWorldSequenceDocument::Duplicate_TimelineBox(
	const string& sequenceId,
	const bool animation,
	const size_t index,
	const WORLD_SEQUENCE_PLACEMENT_MAP& mapPlacements,
	const WORLD_SEQUENCE_DEPLOY_MAP& deployPlacements,
	size_t& outIndex,
	string& outStatus)
{
	auto* current = Find_Template(sequenceId);

	if (!current)
	{
		outStatus = "Motion is unavailable: " + sequenceId;
		return false;
	}

	auto& sequence = *current;

	// 판단 1. index가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
	if ((animation && index >= sequence.animationTracks.size()) ||
		(!animation && index >= sequence.effectTracks.size()))
	{
		return false;
	}

	auto candidate = *this;
	auto* staged = candidate.Find_Template(sequence.sequenceId);

	// 판단 2. staged의 멤버 tracks에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!staged)
	{
		return false;
	}

	if (staged->tracks.size() + staged->animationTracks.size() + staged->effectTracks.size() +
			staged->colliderTracks.size() + staged->materialTracks.size() >=
		CWorldSequenceDocument::MAX_TRACK_COUNT)
	{
		outStatus = "Duplicate refused: Motion track limit reached. Existing draft preserved.";
		return false;
	}

	const uint32_t oldDuration = staged->durationMs;
	uint32_t duration = oldDuration;
	size_t selected = 0u;

	if (animation)
	{
		auto duplicate = staged->animationTracks[index];
		uint32_t end = oldDuration;

		for (const auto& next : staged->animationTracks)
		{
			if (next.slotId == duplicate.slotId && next.startMs > duplicate.startMs)
			{
				end = (std::min)(end, next.startMs);
			}
		}

		const uint32_t span = end - duplicate.startMs;

		if (oldDuration > CWorldSequenceDocument::MAX_DURATION_MS - span)
		{
			outStatus = "Duplicate refused: Animation exceeds the 600-second Motion limit.";
			return false;
		}

		for (auto& next : staged->animationTracks)
		{
			if (next.slotId == duplicate.slotId && next.startMs >= end)
			{
				next.startMs += span;
			}
		}

		duplicate.startMs = end;
		staged->animationTracks.insert(staged->animationTracks.begin() + index + 1u, duplicate);
		selected = index + 1u;
		duration += span;
	}
	else
	{
		auto duplicate = staged->effectTracks[index];
		const uint64_t start = uint64_t(staged->EffectStartMs(duplicate)) + duplicate.durationMs;

		if (start + duplicate.durationMs > CWorldSequenceDocument::MAX_DURATION_MS)
		{
			outStatus = "Duplicate refused: Effect exceeds the 600-second presentation limit.";
			return false;
		}

		uint32_t serial = 1u;

		do
		{
			duplicate.effectTrackId = "effect." + std::to_string(serial++);
		} while (
			(ranges::find(staged->effectTracks, duplicate.effectTrackId, &WORLD_SEQUENCE_EFFECT_TRACK::effectTrackId) !=
			 staged->effectTracks.end()));

		duplicate.timing = "TIME";
		duplicate.startMs = static_cast<uint32_t>(start);
		duration = (std::max)(duration, duplicate.startMs);
		staged->effectTracks.insert(staged->effectTracks.begin() + index + 1u, duplicate);
		selected = index + 1u;
	}

	if (duration > oldDuration)
	{
		// 판단 3. track.keys에 넣을 값은 staged->tracks의 각 항목에서 가져온다.
		for (auto& track : staged->tracks)
		{
			// 판단 3-1. track.keys에 첫 원소가 있어야 인덱스나 끝 원소를 사용할 수 있다. 빈 목록은 이 지점에서 처리한다.
			if (track.keys.empty() || track.keys.size() >= CWorldSequenceDocument::MAX_KEY_COUNT)
			{
				outStatus = "Duplicate refused: Motion endpoint cannot be extended. Existing draft preserved.";
				return false;
			}

			auto endpoint = track.keys.back();
			endpoint.timeMs = duration;
			track.keys.push_back(endpoint);
		}

		staged->durationMs = duration;
	}

	string status;

	if (!candidate.Validate(mapPlacements, deployPlacements, status))
	{
		outStatus = "Duplicate refused: " + status + ". Existing draft preserved.";
		return false;
	}

	// Preserve references held by the open Detail/Sequencer pane.
	sequence = std::move(*staged);
	outIndex = selected;
	outStatus = "Duplicated the selected box after its window.";

	return true;
}

// 직접 호출 · CWorldObjectTool::Duplicate_ColliderTrack(WorldObjectTool.cpp)
// 입력 sequenceId를 Find_Template에 전달한다.
bool_t CWorldSequenceDocument::Duplicate_ColliderTrack(
	const string& sequenceId,
	const size_t index,
	const WORLD_SEQUENCE_PLACEMENT_MAP& mapPlacements,
	const WORLD_SEQUENCE_DEPLOY_MAP& deployPlacements,
	size_t& outIndex,
	string& outStatus)
{
	auto* current = Find_Template(sequenceId);

	// 판단 1. index가 실제로 존재하는 원소를 가리켜야 다음 조회에서 첨자로 쓸 수 있다.
	if (!current || index >= current->colliderTracks.size())
	{
		outStatus = "Collider row is unavailable: " + sequenceId;
		return false;
	}

	auto candidate = *this;
	auto* staged = candidate.Find_Template(sequenceId);

	if (staged->tracks.size() + staged->animationTracks.size() + staged->effectTracks.size() +
			staged->colliderTracks.size() + staged->materialTracks.size() >=
		MAX_TRACK_COUNT)
	{
		outStatus = "Duplicate refused: Motion track limit reached. Existing draft preserved.";
		return false;
	}

	auto duplicate = staged->colliderTracks[index];
	uint32_t serial = 1u;

	do
	{
		duplicate.colliderTrackId = "collider." + std::to_string(serial++);
	} while (
		(ranges::find(
			 staged->colliderTracks,
			 duplicate.colliderTrackId,
			 &WORLD_SEQUENCE_COLLIDER_TRACK::colliderTrackId) != staged->colliderTracks.end()));

	staged->colliderTracks.insert(staged->colliderTracks.begin() + index + 1u, duplicate);
	string status;

	if (!candidate.Validate(mapPlacements, deployPlacements, status))
	{
		outStatus = "Duplicate refused: " + status + ". Existing draft preserved.";
		return false;
	}

	*current = std::move(*staged);
	outIndex = index + 1u;
	outStatus = "Duplicated the collider with its original time window.";

	return true;
}

// m_ObjectFolders에서 folderId 값이 folderId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
Client::WORLD_SEQUENCE_OBJECT_FOLDER* CWorldSequenceDocument::Find_ObjectFolder(const string& folderId)
{
	const auto found = ranges::find(m_ObjectFolders, folderId, &WORLD_SEQUENCE_OBJECT_FOLDER::folderId);

	return found == m_ObjectFolders.end() ? nullptr : &*found;
}

// m_ObjectFolders에서 folderId 값이 folderId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::WORLD_SEQUENCE_OBJECT_FOLDER* CWorldSequenceDocument::Find_ObjectFolder(const string& folderId) const
{
	const auto found = ranges::find(m_ObjectFolders, folderId, &WORLD_SEQUENCE_OBJECT_FOLDER::folderId);

	return found == m_ObjectFolders.end() ? nullptr : &*found;
}

vector<WORLD_SEQUENCE_OBJECT_FOLDER>& CWorldSequenceDocument::Get_ObjectFolders() noexcept
{
	return m_ObjectFolders;
}

// m_ObjectResources에서 objectId 값이 objectId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
Client::WORLD_SEQUENCE_OBJECT_RESOURCE* CWorldSequenceDocument::Find_ObjectResource(const string& objectId)
{
	const auto found = ranges::find(m_ObjectResources, objectId, &WORLD_SEQUENCE_OBJECT_RESOURCE::objectId);

	return found == m_ObjectResources.end() ? nullptr : &*found;
}

// m_ObjectResources에서 objectId 값이 objectId와 일치하는 항목을 찾는다. 검색 결과가 없으면 nullptr를 반환한다.
const Client::WORLD_SEQUENCE_OBJECT_RESOURCE* CWorldSequenceDocument::Find_ObjectResource(const string& objectId) const
{
	const auto found = ranges::find(m_ObjectResources, objectId, &WORLD_SEQUENCE_OBJECT_RESOURCE::objectId);

	return found == m_ObjectResources.end() ? nullptr : &*found;
}

vector<WORLD_SEQUENCE_OBJECT_RESOURCE>& CWorldSequenceDocument::Get_ObjectResources() noexcept
{
	return m_ObjectResources;
}

vector<WORLD_SEQUENCE_TEMPLATE>& CWorldSequenceDocument::Get_Templates() noexcept
{
	return m_Templates;
}

vector<WORLD_SEQUENCE_INSTANCE>& CWorldSequenceDocument::Get_Instances() noexcept
{
	return m_Instances;
}

// 호출 위치 · CWorldSequencePlayer::Apply_Objects(WorldSequencePlayer_Objects.cpp)
// timeMs가 유한하지 않은 경우 또는 track.materialName 값이 profile.materialName와 다른 경우 false를 반환한다. staged의 내용을 out로 이동해 보관한다.
bool_t CWorldSequenceDocument::Try_SampleMaterialParameters(
	const WORLD_SEQUENCE_MATERIAL_PROFILE& profile,
	const WORLD_SEQUENCE_MATERIAL_TRACK& track,
	const f32_t timeMs,
	Engine::MODEL_SOURCE_CHARACTER_PARAMETERS& out)
{
	// 판단 1. timeMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(timeMs) || track.materialName != profile.materialName)
	{
		return false;
	}

	auto values = profile.parameters;

	for (const auto& curve : track.curves)
	{
		if (curve.keys.empty() || !values.contains(curve.parameter))
		{
			return false;
		}

		const auto right = std::ranges::upper_bound(curve.keys, timeMs, {}, &WORLD_SEQUENCE_MATERIAL_KEY::timeMs);
		const auto left = right == curve.keys.begin() ? right : right - 1;
		const float fraction = right == curve.keys.end() || left == right || left->constant
								   ? 0.f
								   : (timeMs - left->timeMs) / (right->timeMs - left->timeMs);
		auto& value = values.at(curve.parameter);

		for (size_t axis = 0u; axis < 4u; ++axis)
		{
			value[axis] = left->value[axis] + (fraction ? (right->value[axis] - left->value[axis]) * fraction : 0.f);
		}
	}

	Engine::MODEL_SOURCE_CHARACTER_PARAMETERS staged;

	if (!SourceCharacterMaterial::Configure(profile.family, values, staged))
	{
		return false;
	}

	out = std::move(staged);

	return true;
}

bool_t CWorldSequenceDocument::Is_ValidMaterialProfile(const WORLD_SEQUENCE_MATERIAL_PROFILE& profile)
{
	return Validate_MaterialProfile(profile);
}

bool_t CWorldSequenceDocument::Build_MaterialOverride(
	const WORLD_SEQUENCE_MATERIAL_PROFILE& profile,
	const std::filesystem::path& resourceRoot,
	Engine::MODEL_MATERIAL_OVERRIDE& out)
{
	Engine::MODEL_MATERIAL_OVERRIDE staged;

	if (!resourceRoot.is_absolute() || !Validate_MaterialProfile(profile, &staged.surface.sourceCharacter))
	{
		return false;
	}

	staged.materialName = profile.materialName;
	staged.surface.family = Engine::MODEL_SURFACE_FAMILY::SOURCE_CHARACTER;

	// 판단 1. profile.textures에는 개별 적용 대상이 들어 있다. input.path 갱신은 그 목록에서 꺼낸 항목마다 수행한다.
	for (const auto& texture : profile.textures)
	{
		auto& input = staged.sourceCharacterTextures[texture.expressionIndex];
		input.path = (resourceRoot / texture.assetId).lexically_normal();
		input.srgb = texture.srgb;
	}

	out = std::move(staged);

	return true;
}

// 호출 위치 · CWorldSequenceObject::Sample(WorldSequenceObject.cpp)
// elapsedTicks가 유한하지 않은 경우 false를 반환한다. ticks 값을 인자 outTicks에 기록한다.
bool_t CWorldSequenceDocument::Try_SampleAnimationTicks(
	const WORLD_SEQUENCE_ANIMATION_TRACK& track,
	const f32_t localMs,
	const f32_t windowEndMs,
	const f32_t ticksPerSecond,
	const f32_t durationTicks,
	f32_t& outTicks)
{
	// 판단 1. localMs가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(localMs) || !std::isfinite(windowEndMs) || !std::isfinite(ticksPerSecond) ||
		ticksPerSecond <= 0.f || !std::isfinite(durationTicks) || durationTicks <= 0.f ||
		!std::isfinite(track.playbackRate) || track.playbackRate <= 0.f)
	{
		return false;
	}

	const f32_t sourceTicks =
		static_cast<f32_t>(static_cast<double>(track.sourceStartMs) * .001 * static_cast<double>(ticksPerSecond));

	// Authored milliseconds may round a native float duration by less than one ms.
	const f32_t authoredEnd =
		track.sourceEndMs == 0u
			? durationTicks
			: static_cast<f32_t>(static_cast<double>(track.sourceEndMs) * .001 * static_cast<double>(ticksPerSecond));

	if (!std::isfinite(sourceTicks) || sourceTicks > durationTicks || !std::isfinite(authoredEnd) ||
		(track.sourceEndMs != 0u &&
		 (track.sourceEndMs <= track.sourceStartMs ||
		  static_cast<double>(track.sourceEndMs) > static_cast<double>(durationTicks) * 1000.0 / ticksPerSecond + 1.0)))
	{
		return false;
	}

	const f32_t endTicks = (std::min)(authoredEnd, durationTicks);

	if ((track.loop && sourceTicks >= endTicks) || sourceTicks > endTicks)
	{
		return false;
	}

	const f32_t elapsedTicks = (std::max)(0.f, localMs - track.startMs) * .001f * track.playbackRate * ticksPerSecond;

	if (!std::isfinite(elapsedTicks))
	{
		return false;
	}

	f32_t ticks = sourceTicks + elapsedTicks;

	// Hold wins at the timeline end, including looped clips, as before.
	if (localMs >= windowEndMs && track.holdLastFrame)
	{
		ticks = endTicks;
	}
	else if (track.loop)
	{
		ticks = sourceTicks + std::fmod(elapsedTicks, endTicks - sourceTicks);
	}
	else if (ticks > endTicks)
	{
		ticks = track.holdLastFrame ? endTicks : sourceTicks;
	}

	if (!std::isfinite(ticks))
	{
		return false;
	}

	outTicks = ticks;

	return true;
}

// interpolation의 열거값을 문자열 표기로 바꾼다. 예를 들어 WORLD_SEQUENCE_INTERPOLATION::LINEAR은 "LINEAR"에 대응한다.
// 호출 위치 · CWorldSequenceDocument::Save
const char_t* CWorldSequenceDocument::Interpolation_ToString(const WORLD_SEQUENCE_INTERPOLATION interpolation)
{
	// 판단 1. interpolation의 각 값에 대응하는 문자열을 여기서 선택한다. WORLD_SEQUENCE_INTERPOLATION::LINEAR에는 "LINEAR"이
	// 대응한다.
	switch (interpolation)
	{
	case WORLD_SEQUENCE_INTERPOLATION::LINEAR:
		return "LINEAR";
	case WORLD_SEQUENCE_INTERPOLATION::SMOOTH_STEP:
		return "SMOOTH_STEP";
	default:
		return "INVALID";
	}
}

// value의 "LINEAR" 토큰을 WORLD_SEQUENCE_INTERPOLATION::LINEAR로 해석해 outInterpolation에 기록한다.
bool_t CWorldSequenceDocument::Try_ParseInterpolation(
	const string& value, WORLD_SEQUENCE_INTERPOLATION& outInterpolation)
{
	if ("LINEAR" == value)
	{
		outInterpolation = WORLD_SEQUENCE_INTERPOLATION::LINEAR;
	}
	else if ("SMOOTH_STEP" == value)
	{
		outInterpolation = WORLD_SEQUENCE_INTERPOLATION::SMOOTH_STEP;
	}
	else
	{
		return false;
	}

	return true;
}

// targetKind의 열거값을 문자열 표기로 바꾼다. 예를 들어 WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT은 "MAP_PLACEMENT"에 대응한다.
// 호출 위치 · CWorldSequenceDocument::Save
const char_t* CWorldSequenceDocument::TargetKind_ToString(const WORLD_SEQUENCE_TARGET_KIND targetKind)
{
	switch (targetKind)
	{
	case WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT:
		return "MAP_PLACEMENT";
	case WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT:
		return "DEPLOY_PLACEMENT";
	case WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE:
		return "OBJECT_RESOURCE";
	default:
		return "INVALID";
	}
}

// value의 "MAP_PLACEMENT" 토큰을 WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT로 해석해 outTargetKind에 기록한다.
bool_t CWorldSequenceDocument::Try_ParseTargetKind(const string& value, WORLD_SEQUENCE_TARGET_KIND& outTargetKind)
{
	// 판단 1. 바인딩의 저장 ID는 맵 배치, 배포 배치, 객체 자원 중 어느 목록에서 찾을지와 함께 해석해야 한다.
	if ("MAP_PLACEMENT" == value)
	{
		outTargetKind = WORLD_SEQUENCE_TARGET_KIND::MAP_PLACEMENT;
	}
	else if ("DEPLOY_PLACEMENT" == value)
	{
		outTargetKind = WORLD_SEQUENCE_TARGET_KIND::DEPLOY_PLACEMENT;
	}
	else if ("OBJECT_RESOURCE" == value)
	{
		outTargetKind = WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE;
	}
	else
	{
		return false;
	}

	return true;
}

// motionEnd의 열거값을 문자열 표기로 바꾼다. 예를 들어 WORLD_SEQUENCE_MOTION_END::STOP은 "STOP"에 대응한다.
// 호출 위치 · CWorldSequenceDocument::Save
const char_t* CWorldSequenceDocument::MotionEnd_ToString(const WORLD_SEQUENCE_MOTION_END motionEnd)
{
	// 판단 1. motionEnd의 각 값에 대응하는 문자열을 여기서 선택한다. WORLD_SEQUENCE_MOTION_END::STOP에는 "STOP"이 대응한다.
	switch (motionEnd)
	{
	case WORLD_SEQUENCE_MOTION_END::STOP:
		return "STOP";
	case WORLD_SEQUENCE_MOTION_END::HOLD:
		return "HOLD";
	case WORLD_SEQUENCE_MOTION_END::LOOP:
		return "LOOP";
	case WORLD_SEQUENCE_MOTION_END::NEXT:
		return "NEXT";
	default:
		return "INVALID";
	}
}

// value의 "STOP" 토큰을 WORLD_SEQUENCE_MOTION_END::STOP로 해석해 outMotionEnd에 기록한다.
bool_t CWorldSequenceDocument::Try_ParseMotionEnd(const string& value, WORLD_SEQUENCE_MOTION_END& outMotionEnd)
{
	// 판단 1. 재생 구간이 끝나도 마지막 자세 유지, 반복, 다음 모션 이동은 서로 다른 후속 동작이다. 저장된 종료 정책으로 이를 결정한다.
	if (value == "STOP")
	{
		outMotionEnd = WORLD_SEQUENCE_MOTION_END::STOP;
	}
	else if (value == "HOLD")
	{
		outMotionEnd = WORLD_SEQUENCE_MOTION_END::HOLD;
	}
	else if (value == "LOOP")
	{
		outMotionEnd = WORLD_SEQUENCE_MOTION_END::LOOP;
	}
	else if (value == "NEXT")
	{
		outMotionEnd = WORLD_SEQUENCE_MOTION_END::NEXT;
	}
	else
	{
		return false;
	}

	return true;
}

// value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
bool_t CWorldSequenceDocument::Is_ValidStableId(const string& value)
{
	if (value.empty() || value.size() > 128u)
	{
		return false;
	}

	// 판단 1. value의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const unsigned char character : value)
	{
		if (!std::isalnum(character) && character != '_' && character != '-' && character != '.')
		{
			return false;
		}
	}

	return true;
}

NS_END

// 대표 호출 위치 · CWorldSequenceDocument::Paste_ObjectBundle
// visited.size() 값이 bundle.instances.size()와 다른 경우 또는 templateIds.size() 값이 bundle.templates.size()와 다른 경우 false를 반환한다. 입력 status를 projection.Validate에 전달한다.
static bool Validate_ObjectBundle(const WORLD_SEQUENCE_OBJECT_BUNDLE& bundle, string& status)
{
	const auto& resource = bundle.resource;

	if (resource.modelAssetId.empty() || !resource.sequenceInstanceId.empty() || !resource.motionInstanceIds.empty())
	{
		status = "Copy requires a model Object, not a placed alias or combined Motion group.";
		return false;
	}

	CWorldSequenceDocument projection;
	projection.Reset_Empty("clipboard.world.object");
	projection.Get_ObjectResources().push_back(resource);
	projection.Get_ObjectResources().front().parentId.clear();
	projection.Get_Templates() = bundle.templates;
	projection.Get_Instances() = bundle.instances;

	if (!projection.Validate({}, {}, status))
	{
		return false;
	}

	unordered_set<string> rootIds, visited, templateIds;
	vector<string> pending = bundle.rootMotionIds;

	for (const auto& id : pending)
	{
		// 판단 1. rootIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!rootIds.insert(id).second || !projection.Find_Instance(id))
		{
			status = "Copied Motion roots must be unique and present in the bundle.";
			return false;
		}
	}

	for (size_t index = 0; index < pending.size(); ++index)
	{
		const auto& id = pending[index];

		if (!visited.insert(id).second)
		{
			continue;
		}

		const auto* instance = projection.Find_Instance(id);

		// 판단 2. instance의 멤버 templateId에 접근하기 전에 참조할 대상이 있는지 확인한다.
		if (!instance || instance->bindings.size() != 1u ||
			instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
			instance->bindings.front().targetId != resource.objectId || instance->anchorKind != resource.anchorKind)
		{
			status = "Every copied Motion must bind only the copied Object in its anchor category.";
			return false;
		}

		templateIds.insert(instance->templateId);

		if (instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			pending.push_back(instance->nextMotionId);
		}
	}

	if (visited.size() != bundle.instances.size() || templateIds.size() != bundle.templates.size())
	{
		status = "Copied Motion bundle contains unreferenced instances or templates.";
		return false;
	}

	return true;
}

// 호출 위치 · CWorldSequenceDocument::Paste_ObjectBundle
// document.Get_Instances()의 원소 중 어느 것도 조건을 충족하지 않는지 검사한다.
static bool Is_UnboundObjectDraft(
	const CWorldSequenceDocument& document, const WORLD_SEQUENCE_OBJECT_RESOURCE& resource)
{
	// 판단 1. 저작 도중 모델을 선택하지 않은 행만 예외로 처리한다. 이미 참조한 객체는 검증을 생략하지 않는다.
	for (const auto& instance : document.Get_Instances())
	{
		if (Uses_ObjectResource(instance, resource.objectId))
		{
			return false;
		}
	}

	return resource.modelAssetId.empty() && resource.sequenceInstanceId.empty() && resource.motionInstanceIds.empty() &&
		   resource.defaultMotionInstanceId.empty() && resource.animationSetAssetId.empty() &&
		   resource.presentationBossArchetypeId.empty() && resource.diffuseTextureAssetId.empty() &&
		   !resource.materialProfile && !resource.combatBody && resource.materialSourceModelAssetId.empty() &&
		   resource.mapMaterialBindings.empty() && !resource.animated && std::isfinite(resource.modelPreScale) &&
		   resource.modelPreScale >= MIN_SCALE && resource.modelPreScale <= MAX_COMPONENT &&
		   Is_BoundedFloat3(resource.scale) && resource.scale.x >= MIN_SCALE && resource.scale.y >= MIN_SCALE &&
		   resource.scale.z >= MIN_SCALE;
}

NS_BEGIN(Client)

bool_t CWorldSequenceDocument::Capture_ObjectBundle(
	const string& objectId,
	const vector<string>& selectedMotionIds,
	WORLD_SEQUENCE_OBJECT_BUNDLE& outBundle,
	string& outStatus) const
{
	const auto* resource = Find_ObjectResource(objectId);

	// 판단 1. resource의 멤버 anchorKind에 접근하기 전에 참조할 대상이 있는지 확인한다.
	if (!resource || resource->modelAssetId.empty() || !resource->sequenceInstanceId.empty() ||
		!resource->motionInstanceIds.empty())
	{
		outStatus =
			"Copy requires a model Object. Placed aliases and combined Motion groups keep their existing bindings.";
		return false;
	}

	WORLD_SEQUENCE_OBJECT_BUNDLE staged;
	staged.resource = *resource;
	staged.rootMotionIds = selectedMotionIds;

	if (selectedMotionIds.empty())
	{
		// 판단 2. staged.rootMotionIds에 넣을 값은 m_Instances의 각 항목에서 가져온다.
		for (const auto& instance : m_Instances)
		{
			if (Uses_ObjectResource(instance, objectId))
			{
				staged.rootMotionIds.push_back(instance.instanceId);
			}
		}
	}

	unordered_set<string> instanceIds, templateIds;
	vector<string> pending = staged.rootMotionIds;

	for (size_t index = 0; index < pending.size(); ++index)
	{
		const auto id = pending[index];

		// 판단 3. instanceIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 이 항목을 건너뛰고 다음 항목을 검사한다.
		if (!instanceIds.insert(id).second)
		{
			continue;
		}

		const auto* instance = Find_Instance(id);
		const auto* sequence = instance ? Find_Template(instance->templateId) : nullptr;

		if (!instance || !sequence || instance->bindings.size() != 1u ||
			instance->bindings.front().targetKind != WORLD_SEQUENCE_TARGET_KIND::OBJECT_RESOURCE ||
			instance->bindings.front().targetId != objectId || instance->anchorKind != resource->anchorKind)
		{
			outStatus = "Copy refused: every selected and NEXT Motion must bind this model Object only.";
			return false;
		}

		if (instanceIds.size() > MAX_INSTANCE_COUNT)
		{
			outStatus = "Copy refused: Motion bundle capacity reached.";
			return false;
		}

		staged.instances.push_back(*instance);

		if (templateIds.insert(sequence->sequenceId).second)
		{
			staged.templates.push_back(*sequence);
		}

		if (instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			pending.push_back(instance->nextMotionId);
		}
	}

	if (!selectedMotionIds.empty() && !instanceIds.contains(staged.resource.defaultMotionInstanceId))
	{
		staged.resource.defaultMotionInstanceId.clear();

		for (const auto& id : staged.rootMotionIds)
		{
			if (const auto* instance = Find_Instance(id); instance && instance->enabled)
			{
				staged.resource.defaultMotionInstanceId = id;
				break;
			}
		}
	}

	if (!Validate_ObjectBundle(staged, outStatus))
	{
		outStatus = "Copy refused: " + outStatus + " Existing clipboard preserved.";
		return false;
	}

	outBundle = std::move(staged);
	outStatus =
		"Copied the Object resource and " + std::to_string(outBundle.instances.size()) + " independent Motion values.";

	return true;
}

bool_t CWorldSequenceDocument::Paste_ObjectBundle(
	const WORLD_SEQUENCE_OBJECT_BUNDLE& bundle,
	const string& destinationObjectId,
	const string& newObjectName,
	const string& parentId,
	const WORLD_SEQUENCE_PLACEMENT_MAP& mapPlacements,
	const WORLD_SEQUENCE_DEPLOY_MAP& deployPlacements,
	WORLD_SEQUENCE_PASTE_RESULT& outResult,
	string& outStatus)
{
	if (!Validate_ObjectBundle(bundle, outStatus))
	{
		outStatus = "Paste refused: " + outStatus + " Existing draft preserved.";
		return false;
	}

	const bool createObject = destinationObjectId.empty();
	const auto* destination = createObject ? nullptr : Find_ObjectResource(destinationObjectId);

	if (!createObject && !destination)
	{
		outStatus = "Paste refused: destination Object is unavailable. Existing draft preserved.";
		return false;
	}

	if (m_Templates.size() + bundle.templates.size() > MAX_TEMPLATE_COUNT ||
		m_Instances.size() + bundle.instances.size() > MAX_INSTANCE_COUNT ||
		m_ObjectResources.size() + (createObject ? 1u : 0u) > MAX_INSTANCE_COUNT)
	{
		outStatus = "Paste refused: World sequence document capacity reached. Existing draft preserved.";
		return false;
	}

	const bool fillDraft = destination && Is_UnboundObjectDraft(*this, *destination);

	if (destination &&
		(destination->anchorKind != bundle.resource.anchorKind || !destination->sequenceInstanceId.empty() ||
		 !destination->motionInstanceIds.empty() ||
		 (!fillDraft && (destination->modelAssetId != bundle.resource.modelAssetId ||
						 destination->animationSetAssetId != bundle.resource.animationSetAssetId ||
						 destination->animated != bundle.resource.animated ||
						 destination->presentationBossArchetypeId != bundle.resource.presentationBossArchetypeId))))
	{
		outStatus =
			"Paste refused: destination requires the same model, animation set and anchor category. Existing draft preserved.";
		return false;
	}

	auto candidate = *this;
	WORLD_SEQUENCE_PASTE_RESULT result;
	result.objectId = destinationObjectId;

	if (createObject)
	{
		for (uint32_t serial = 1u;; ++serial)
		{
			result.objectId = "world.object.copy." + std::to_string(serial);

			if (!candidate.Find_ObjectResource(result.objectId) && !candidate.Find_ObjectFolder(result.objectId))
			{
				break;
			}
		}

		auto resource = bundle.resource;
		resource.objectId = result.objectId;
		resource.displayName = newObjectName;
		resource.parentId = parentId;
		candidate.Get_ObjectResources().push_back(std::move(resource));
	}
	else if (fillDraft)
	{
		auto resource = bundle.resource;
		resource.objectId = destination->objectId;
		resource.displayName = destination->displayName;
		resource.parentId = destination->parentId;
		*candidate.Find_ObjectResource(result.objectId) = std::move(resource);
	}

	unordered_map<string, string> templateIds, instanceIds;

	for (const auto& original : bundle.templates)
	{
		auto sequence = original;

		for (uint32_t serial = 1u;; ++serial)
		{
			sequence.sequenceId = "world.object.motion.copy." + std::to_string(serial);

			if (!candidate.Find_Template(sequence.sequenceId))
			{
				break;
			}
		}

		templateIds.emplace(original.sequenceId, sequence.sequenceId);
		candidate.Get_Templates().push_back(std::move(sequence));
	}

	// 판단 1. result.instanceIds에 넣을 값은 bundle.instances의 각 항목에서 가져온다.
	for (const auto& original : bundle.instances)
	{
		auto instance = original;

		for (uint32_t serial = 1u;; ++serial)
		{
			instance.instanceId = "world.object.instance.copy." + std::to_string(serial);

			if (!candidate.Find_Instance(instance.instanceId))
			{
				break;
			}
		}

		instance.templateId = templateIds.at(original.templateId);
		instance.bindings.front().targetId = result.objectId;
		instanceIds.emplace(original.instanceId, instance.instanceId);
		result.instanceIds.push_back(instance.instanceId);
		candidate.Get_Instances().push_back(std::move(instance));
	}

	for (const auto& id : result.instanceIds)
	{
		auto* instance = candidate.Find_Instance(id);

		if (instance->motionEnd == WORLD_SEQUENCE_MOTION_END::NEXT)
		{
			instance->nextMotionId = instanceIds.at(instance->nextMotionId);
		}
	}

	for (const auto& id : bundle.rootMotionIds)
	{
		result.rootMotionIds.push_back(instanceIds.at(id));
	}

	auto* resource = candidate.Find_ObjectResource(result.objectId);

	if (createObject || fillDraft || resource->defaultMotionInstanceId.empty())
	{
		resource->defaultMotionInstanceId = bundle.resource.defaultMotionInstanceId.empty()
												? string{}
												: instanceIds.at(bundle.resource.defaultMotionInstanceId);
	}

	if (!candidate.Validate_ObjectHierarchy(outStatus))
	{
		outStatus = "Paste refused: " + outStatus + " Existing draft preserved.";
		return false;
	}

	// Other Create Object drafts remain visible and unchanged. Remove only those
	// unbound placeholders from a validation copy; Save still validates everything.
	auto validation = candidate;
	auto& resources = validation.Get_ObjectResources();
	auto kept = resources.begin();

	for (auto row = resources.begin(); row != resources.end(); ++row)
	{
		// 판단 2. 이번 순회의 ID 기준은 result이다. row->objectId 값이 다르면 이 항목을 건너뛴다.
		if (row->objectId != result.objectId && Is_UnboundObjectDraft(candidate, *row))
		{
			continue;
		}

		if (kept != row)
		{
			*kept = std::move(*row);
		}

		++kept;
	}

	resources.erase(kept, resources.end());
	validation.Get_ObjectFolders().clear();

	for (auto& row : resources)
	{
		row.parentId.clear();
	}

	if (!validation.Validate(mapPlacements, deployPlacements, outStatus))
	{
		outStatus = "Paste refused: " + outStatus + " Existing draft preserved.";
		return false;
	}

	*this = std::move(candidate);
	outResult = std::move(result);
	outStatus = "Pasted an independent Object/Motion copy. Save to keep the resource.";

	return true;
}

NS_END
