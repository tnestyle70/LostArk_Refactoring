#include "EquipmentPresentationCatalog.h"
#include "Client_StdDefines.h"
#include "Network/PacketType.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"
#include "RuntimeAssetRoot.h"
#include <cctype>

static constexpr const wchar_t* CATALOG_PATH = L"Actors/EquipmentPresentationCatalog.json";
static constexpr array<const char_t*, ETOI(EQUIPMENT_SLOT_ID::END)> SLOT_NAMES{
	"HEAD", "SHOULDER", "UPPER", "LOWER", "HANDS", "WEAPON"};

// 호출 위치 · CEquipmentPresentationCatalog::Load
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
static bool_t Read_Text(const std::filesystem::path& path, string& outText, string& outError)
{
	ifstream input(path, std::ios::binary);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!input.is_open())
	{
		outError = "Equipment catalog file is missing: " + path.string();
		return false;
	}

	outText.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());

	if (!input.good() && !input.eof())
	{
		outError = "Equipment catalog read failed: " + path.string();
		return false;
	}

	return true;
}

// 대표 호출 위치 · Parse_Part
// JSON 항목에서 문자열 값을 읽어 outValue에 기록한다.
static bool_t Read_RequiredString(const DATA_JSON_VALUE& object, const char_t* pName, string& outValue)
{
	const DATA_JSON_VALUE* value = object.Find(pName);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_String() || value->Get_String().empty())
	{
		return false;
	}

	outValue = value->Get_String();

	return true;
}

// 대표 호출 위치 · Parse_Part
// value가 비어 있는 경우 또는 value.size() 값이 128u 초과인 경우 false를 반환한다.
static bool_t Is_StableId(const string& value)
{
	// 판단 1. value의 원소 중 모든 원소가 조건을 충족하는지 검사한다.
	if (value.empty() || value.size() > 128u)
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

// 호출 위치 · CEquipmentPresentationCatalog::Load
// value가 "APPAREL_HEAD", "APPAREL_OUTFIT", "APPAREL_UPPER" 등의 허용 토큰 중 하나인지 확인한다.
static bool_t Is_AllowedCategory(const string& value)
{
	return value == "APPAREL_HEAD" || value == "APPAREL_OUTFIT" || value == "APPAREL_UPPER" ||
		   value == "APPAREL_LOWER" || value == "APPAREL_HANDS" || value == "APPAREL_SHOULDER" || value == "WEAPON_SET";
}

// 호출 위치 · CEquipmentPresentationCatalog::Load
// value가 "READY_ALTERNATIVE", "BASELINE_PART", "BASELINE_WEAPON" 허용 토큰 중 하나인지 확인한다.
static bool_t Is_AllowedStatus(const string& value)
{
	return value == "READY_ALTERNATIVE" || value == "BASELINE_PART" || value == "BASELINE_WEAPON";
}

// 호출 위치 · CEquipmentPresentationCatalog::Load
// 슬롯 이름 표에서 저장 문자열을 장비 슬롯 열거값으로 변환한다.
static EQUIPMENT_SLOT_ID Parse_Slot(const string& value)
{
	// 판단 1. 알 수 없는 값은 END다.
	for (size_t index = 0u; index < SLOT_NAMES.size(); ++index)
	{
		if (value == SLOT_NAMES[index])
		{
			return static_cast<EQUIPMENT_SLOT_ID>(index);
		}
	}

	return EQUIPMENT_SLOT_ID::END;
}

// 호출 위치 · CEquipmentPresentationCatalog::Load
static CHARACTER_CLASS_ID Parse_Class(const string& value)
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

// 호출 위치 · Parse_Part
// name가 "NONE"이면 PLAYER_STANCE_ID::NONE로 대응한다.
static LostArk::Shared::PLAYER_STANCE_ID Parse_Stance(const DATA_JSON_VALUE& value)
{
	if (value.Is_Null())
	{
		return PLAYER_STANCE_ID::NONE;
	}

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (!value.Is_String())
	{
		return PLAYER_STANCE_ID::END;
	}

	const string& name = value.Get_String();

	if (name == "NONE")
	{
		return PLAYER_STANCE_ID::NONE;
	}

	if (name == "LANCE_MASTER_LONG_SPEAR")
	{
		return PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
	}

	if (name == "LANCE_MASTER_SHORT_SPEAR")
	{
		return PLAYER_STANCE_ID::LANCE_MASTER_SHORT_SPEAR;
	}

	if (name == "WARLORD_NORMAL")
	{
		return PLAYER_STANCE_ID::WARLORD_NORMAL;
	}

	if (name == "WARLORD_DEFENSE")
	{
		return PLAYER_STANCE_ID::WARLORD_DEFENSE;
	}

	if (name == "GUARDIANKNIGHT_HUMAN")
	{
		return PLAYER_STANCE_ID::GUARDIANKNIGHT_HUMAN;
	}

	if (name == "GUARDIANKNIGHT_DRAGON")
	{
		return PLAYER_STANCE_ID::GUARDIANKNIGHT_DRAGON;
	}

	return PLAYER_STANCE_ID::END;
}

// 호출 위치 · Parse_Part
// value가 null인 경우 또는 value가 JSON 숫자가 아닌 경우 false를 반환한다. pName로 지정한 JSON 값을 숫자 형식으로 읽는다. 해석된 결과는 outValue에 기록한다.
static bool_t Read_U32(const DATA_JSON_VALUE& object, const char_t* pName, uint32_t& outValue)
{
	const DATA_JSON_VALUE* value = object.Find(pName);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number())
	{
		return false;
	}

	const double number = value->Get_Number();

	// 판단 2. number가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(number) || number < 0.0 || std::floor(number) != number ||
		number > static_cast<double>((numeric_limits<uint32_t>::max)()))
	{
		return false;
	}

	outValue = static_cast<uint32_t>(number);

	return true;
}

// 호출 위치 · Parse_Part
// JSON 항목에서 숫자 값을 읽어 outValue에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
static bool_t Read_FiniteFloat(const DATA_JSON_VALUE& object, const char_t* pName, f32_t& outValue)
{
	const DATA_JSON_VALUE* value = object.Find(pName);

	// 판단 1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_Number() || !std::isfinite(value->Get_Number()))
	{
		return false;
	}

	outValue = static_cast<f32_t>(value->Get_Number());

	return std::isfinite(outValue);
}

// 호출 위치 · Parse_Part
// CRuntimeAssetRoot::Resolve에 relative를 인자로 전달한다.
static bool_t Validate_Resource(const string& assetId, string& outError)
{
	const std::filesystem::path relative(assetId);

	if (!assetId.starts_with("Character/") || relative.is_absolute() || relative.has_root_path() ||
		relative.extension() != L".wmodel")
	{
		outError = "Unsafe equipment model asset ID: " + assetId;
		return false;
	}

	for (const std::filesystem::path& component : relative)
	{
		// 판단 1. Character/ 접두사만으로 자원 루트 안의 파일임을 보장할 수 없다. 상위 디렉터리 성분을 거른 뒤 실제 일반 파일을 확인한다.
		if (component == L"..")
		{
			outError = "Equipment model escapes Resources: " + assetId;
			return false;
		}
	}

	const std::filesystem::path resolved = CRuntimeAssetRoot::Resolve(relative);
	error_code error;

	if (resolved.empty() || !std::filesystem::is_regular_file(resolved, error) || error)
	{
		outError = "Equipment model file is missing: " + assetId;
		return false;
	}

	return true;
}

// 호출 위치 · CEquipmentPresentationCatalog::Load
// value의 "attachmentMode", "socketBoneId", "requiredStance" 필드를 읽는다. 해석된 값은 outPart에 기록한다.
static bool_t Parse_Part(const DATA_JSON_VALUE& value, EQUIPMENT_PRESENTATION_PART& outPart, string& outError)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (!value.Is_Object() || 8u != value.Get_Object().size() ||
		!Read_RequiredString(value, "partId", outPart.partId) ||
		!Read_RequiredString(value, "partRole", outPart.partRole) ||
		!Read_RequiredString(value, "modelAssetId", outPart.modelAssetId) ||
		!Read_FiniteFloat(value, "socketYawDegrees", outPart.socketYawDegrees) ||
		!Read_U32(value, "hiddenMeshMask", outPart.hiddenMeshMask) || !Is_StableId(outPart.partId) ||
		!Is_StableId(outPart.partRole))
	{
		outError = "Equipment part contract mismatch.";
		return false;
	}

	const DATA_JSON_VALUE* attachment = value.Find("attachmentMode");
	const DATA_JSON_VALUE* socket = value.Find("socketBoneId");
	const DATA_JSON_VALUE* stance = value.Find("requiredStance");

	// 판단 2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 attachment의 JSON 형식을 먼저 확인한다.
	if (nullptr == attachment || !attachment->Is_String() || nullptr == socket || nullptr == stance ||
		std::abs(outPart.socketYawDegrees) > 360.f)
	{
		outError = "Equipment attachment contract mismatch: " + outPart.partId;
		return false;
	}

	const string& mode = attachment->Get_String();

	if (mode == "SKINNED")
	{
		outPart.attachmentMode = EQUIPMENT_ATTACHMENT_MODE::SKINNED;

		if (!socket->Is_Null() || !stance->Is_Null() || 0.f != outPart.socketYawDegrees)
		{
			outError = "Skinned equipment cannot declare socket fields: " + outPart.partId;
			return false;
		}
	}
	else if (mode == "SOCKETED")
	{
		outPart.attachmentMode = EQUIPMENT_ATTACHMENT_MODE::SOCKETED;

		if (!socket->Is_String() || socket->Get_String().empty() || !Is_StableId(socket->Get_String()))
		{
			outError = "Socketed equipment has an invalid bone ID: " + outPart.partId;
			return false;
		}

		outPart.socketBoneId = socket->Get_String();
		outPart.requiredStance = Parse_Stance(*stance);

		if (LostArk::Shared::PLAYER_STANCE_ID::END == outPart.requiredStance)
		{
			outError = "Equipment part has an unknown stance: " + outPart.partId;
			return false;
		}
	}
	else
	{
		outError = "Unknown equipment attachment mode: " + mode;
		return false;
	}

	return Validate_Resource(outPart.modelAssetId, outError);
}

// 대표 호출 위치 · EquipmentPresentationService.cpp의 Make_RuntimePartId
// index 값이 SLOT_NAMES.size() 미만인 경우 SLOT_NAMES[index]를 반환한다. 그 밖에는 "UNKNOWN"를 반환한다.
const char_t* Client::To_String(const EQUIPMENT_SLOT_ID slot)
{
	const size_t index = static_cast<size_t>(slot);

	return index < SLOT_NAMES.size() ? SLOT_NAMES[index] : "UNKNOWN";
}

NS_BEGIN(Client)
// 대표 호출 위치 · Loader.cpp의 CLoader::Ready_For_Maharaka
// text를 JSON 값 root으로 해석한다. 결과의 "schema", "formatVersion", "slotIds" 필드를 확인한다.
bool_t CEquipmentPresentationCatalog::Load(string& outError)
{
	outError.clear();

	const std::filesystem::path path = CProjectDataRoot::Resolve(CATALOG_PATH);

	// 판단 1. 빈 경로로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (path.empty())
	{
		outError = "Equipment catalog path escapes Data root.";
		return false;
	}

	string text;

	// 판단 2. CDataJson::Parse도 text를 사용하므로 먼저 Read_Text의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_Text(path, text, outError))
	{
		return false;
	}

	DATA_JSON_VALUE root;

	// 판단 3. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 root의 JSON 형식을 먼저 확인한다.
	if (!CDataJson::Parse(text, root, outError) || !root.Is_Object())
	{
		if (outError.empty())
		{
			outError = "Equipment catalog root is not an object.";
		}

		return false;
	}

	const DATA_JSON_VALUE* schema = root.Find("schema");
	const DATA_JSON_VALUE* version = root.Find("formatVersion");
	const DATA_JSON_VALUE* slotIds = root.Find("slotIds");
	const DATA_JSON_VALUE* visualSets = root.Find("visualSets");

	// 판단 4. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (4u != root.Get_Object().size() || nullptr == schema || !schema->Is_String() ||
		schema->Get_String() != "lostark.equipment-presentation-catalog" || nullptr == version ||
		!version->Is_Number() || 1.0 != version->Get_Number() || nullptr == slotIds || !slotIds->Is_Array() ||
		SLOT_NAMES.size() != slotIds->Get_Array().size() || nullptr == visualSets || !visualSets->Is_Array() ||
		visualSets->Get_Array().empty() || visualSets->Get_Array().size() > 512u)
	{
		outError = "Equipment catalog root contract mismatch.";
		return false;
	}

	for (size_t index = 0u; index < SLOT_NAMES.size(); ++index)
	{
		const DATA_JSON_VALUE& slot = slotIds->Get_Array()[index];

		if (!slot.Is_String() || slot.Get_String() != SLOT_NAMES[index])
		{
			outError = "Equipment slotIds must use the canonical order.";
			return false;
		}
	}

	std::set<string> visualSetIds;
	vector<EQUIPMENT_VISUAL_SET> stagedSets;
	stagedSets.reserve(visualSets->Get_Array().size());

	// 판단 5. visualSets->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& value : visualSets->Get_Array())
	{
		EQUIPMENT_VISUAL_SET set;
		string classId;
		string primarySlot;

		// 판단 5-1. visualSetIds의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		// 실패 조건 1. 장비 표현 세트는 올바른 객체 형식과 직업·장비 참조를 가져야 한다.
		// 실패 조건 2. 세트 정의의 필드나 값 조합이 계약과 다르면 장비 표시를 구성하지 않는다.
		if (!value.Is_Object() || 7u != value.Get_Object().size() ||
			!Read_RequiredString(value, "visualSetId", set.visualSetId) ||
			!Read_RequiredString(value, "classId", classId) ||
			!Read_RequiredString(value, "categoryId", set.categoryId) ||
			!Read_RequiredString(value, "catalogStatus", set.catalogStatus) ||
			!Read_RequiredString(value, "primarySlot", primarySlot) || !Is_StableId(set.visualSetId) ||
			!Is_AllowedCategory(set.categoryId) || !Is_AllowedStatus(set.catalogStatus) ||
			!visualSetIds.insert(set.visualSetId).second)
		{
			outError = "Equipment visual-set contract mismatch.";
			return false;
		}

		set.classId = Parse_Class(classId);
		set.primarySlot = Parse_Slot(primarySlot);

		const DATA_JSON_VALUE* occupied = value.Find("occupiedSlots");
		const DATA_JSON_VALUE* parts = value.Find("parts");

		// 판단 5-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 occupied의 JSON 형식을 먼저 확인한다.
		if (!LostArk::Shared::Is_Supported_Playable_Character_Class(set.classId) ||
			EQUIPMENT_SLOT_ID::END == set.primarySlot || nullptr == occupied || !occupied->Is_Array() ||
			occupied->Get_Array().empty() || occupied->Get_Array().size() > SLOT_NAMES.size() || nullptr == parts ||
			!parts->Is_Array() || parts->Get_Array().empty() || parts->Get_Array().size() > 16u)
		{
			outError = "Equipment visual set has an invalid class, slot, or part list: " + set.visualSetId;
			return false;
		}

		std::set<EQUIPMENT_SLOT_ID> uniqueSlots;

		// 판단 5-3. set.occupiedSlots에 넣을 값은 occupied->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& slotValue : occupied->Get_Array())
		{
			// 판단 5-3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 slotValue의 JSON 형식을 먼저 확인한다.
			if (!slotValue.Is_String())
			{
				outError = "Equipment occupied slot is not a string: " + set.visualSetId;
				return false;
			}

			const EQUIPMENT_SLOT_ID slot = Parse_Slot(slotValue.Get_String());

			// 판단 5-3-2. uniqueSlots의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (EQUIPMENT_SLOT_ID::END == slot || !uniqueSlots.insert(slot).second)
			{
				outError = "Equipment occupied slot is unknown or duplicated: " + set.visualSetId;
				return false;
			}

			set.occupiedSlots.push_back(slot);
		}

		if (!uniqueSlots.contains(set.primarySlot))
		{
			outError = "Equipment primary slot is not occupied: " + set.visualSetId;
			return false;
		}

		std::set<string> partIds;

		for (const DATA_JSON_VALUE& partValue : parts->Get_Array())
		{
			EQUIPMENT_PRESENTATION_PART part;

			if (!Parse_Part(partValue, part, outError) || !partIds.insert(part.partId).second)
			{
				if (outError.empty())
				{
					outError = "Equipment part ID is duplicated: " + set.visualSetId;
				}

				return false;
			}

			if (LostArk::Shared::PLAYER_STANCE_ID::NONE != part.requiredStance &&
				LostArk::Shared::CHARACTER_CLASS_ID::LANCE_MASTER != set.classId)
			{
				outError = "Equipment stance is incompatible with its class: " + set.visualSetId;
				return false;
			}

			set.parts.push_back(std::move(part));
		}

		stagedSets.push_back(std::move(set));
	}

	m_Sets = std::move(stagedSets);
	outError.clear();

	return true;
}

// 대표 호출 위치 · CustomizingView.cpp의 HAIR_AVAILABILITY::Find
// m_Sets를 순회해 조건에 맞는 항목의 &set를 반환한다. 찾지 못하면 nullptr다.
const Client::EQUIPMENT_VISUAL_SET* CEquipmentPresentationCatalog::Find_Set(const string_view visualSetId) const
{
	// 판단 1. m_Sets의 항목이 조건을 만족하면 &set을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const EQUIPMENT_VISUAL_SET& set : m_Sets)
	{
		if (set.visualSetId == visualSetId)
		{
			return &set;
		}
	}

	return nullptr;
}

// 호출 위치 · EquipmentAuthoringTool.cpp의 CEquipmentAuthoringTool::Render_VisualSetList
// 지정 직업과 기본 슬롯에 일치하는 장비 외형 세트의 주소를 모아 반환한다.
vector<const Client::EQUIPMENT_VISUAL_SET*> CEquipmentPresentationCatalog::Find_ByClassAndPrimarySlot(
	const CHARACTER_CLASS_ID classId, const EQUIPMENT_SLOT_ID slot) const
{
	vector<const EQUIPMENT_VISUAL_SET*> result;

	// 판단 1. result에 넣을 값은 m_Sets의 각 항목에서 가져온다.
	for (const EQUIPMENT_VISUAL_SET& set : m_Sets)
	{
		if (set.classId == classId && set.primarySlot == slot)
		{
			result.push_back(&set);
		}
	}

	return result;
}
NS_END
