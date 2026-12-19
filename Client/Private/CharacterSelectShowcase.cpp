#include "Loading_MapPlacement.h"
#include "Client_StdDefines.h"
#include "CharacterSelectShowcase.h"
#include "Character.h"
#include "CharacterCatalog.h"
#include "DataJson.h"
#include "GameInstance.h"
#include "MapAssetManager.h"
#include "Loading_Character.h"
#include "ProjectDataRoot.h"
#include "Transform.h"
#include <charconv>

using namespace LostArk::Shared;

static constexpr uint32_t STAGE_LEVEL = ETOUI(LEVEL::CHARACTER_SELECT);
static constexpr size_t MAXIMUM_DOCUMENT_BYTES = 16u * 1024u;
static constexpr const wchar_t* CHARACTER_LAYER = L"Layer_CharacterSelectShowcase";
static constexpr const char* AREA_ID = "LV_LOBBY_CLASSSELECT_SL00";
static constexpr array<const char*, 2> SOURCE_IDS = {
	"LV_LOBBY_CLASSSELECT_SL00:export:1053", "LV_LOBBY_CLASSSELECT_SL00:export:1054"};
static constexpr array<uint64_t, 2> PLACEMENT_IDS = {9000101u, 9000102u};

// 호출 위치 · Read_Config
// object에서 name 필드를 찾는다. 필수 필드가 빠지면 예외로 거부한다.
static const DATA_JSON_VALUE& Field(const DATA_JSON_VALUE& object, const char* name)
{
	const auto* value = object.Is_Object() ? object.Find(name) : nullptr;

	// 판단 1. 필수 입력을 읽지 못한 상태에서는 정상값을 만들어 반환할 수 없다. 이 함수의 실패 계약에 따라 예외를 전달한다.
	if (!value)
	{
		throw runtime_error(string("Missing showcase field: ") + name);
	}

	return *value;
}

// 호출 위치 · PlacementId
// 입력 JSON 값을 문자열 형식으로 읽는다.
static const string& String(const DATA_JSON_VALUE& value)
{
	if (!value.Is_String())
	{
		throw runtime_error("Showcase field must be a string");
	}

	return value.Get_String();
}

// 대표 호출 위치 · Vector
// 입력 JSON 값을 숫자 형식으로 읽는다.
static float Number(const DATA_JSON_VALUE& value)
{
	if (!value.Is_Number() || !std::isfinite(value.Get_Number()) ||
		std::abs(value.Get_Number()) > (numeric_limits<float>::max)())
	{
		throw runtime_error("Showcase number must be a finite float");
	}

	return static_cast<float>(value.Get_Number());
}

// JSON 배열 길이가 Count와 정확히 맞아야 각 숫자를 고정 크기 벡터로 읽는다. 길이가 맞지 않으면 예외로 거부한다.
// 직접 호출 위치 · Position(CharacterSelectShowcase.cpp), Read_Config(CharacterSelectShowcase.cpp).
template <size_t Count> static array<float, Count> Vector(const DATA_JSON_VALUE& value)
{
	if (!value.Is_Array() || value.Get_Array().size() != Count)
	{
		throw runtime_error("Invalid showcase vector size");
	}

	array<float, Count> result{};

	for (size_t index = 0; index < Count; ++index)
	{
		result[index] = Number(value.Get_Array()[index]);
	}

	return result;
}

// 호출 위치 · Read_Config
// JSON 배열에서 정확히 세 성분을 읽어 월드 위치 float3로 구성한다.
static float3_t Position(const DATA_JSON_VALUE& value)
{
	const auto v = Vector<3>(value);

	return float3_t(v[0], v[1], v[2]);
}

// 호출 위치 · Read_Config (반환값을 placementId에 저장)
static uint64_t PlacementId(const DATA_JSON_VALUE& value)
{
	// 판단 1. 입력 검사를 통과하지 못하면 runtime_error를 던진다. 해당 분기의 진단 문구는 “Invalid showcase placement ID”다.
	const string& text = String(value);
	uint64_t result = 0u;
	const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);

	if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || 0u == result ||
		result > CMapPlacementDocument::MAX_EDITOR_PLACEMENT_ID)
	{
		throw runtime_error("Invalid showcase placement ID");
	}

	return result;
}

// CharacterSelectShowcase.cpp의 Read_Config에서 characterPosition·characterYaw 필드에 값을 기록한다.
// CharacterSelectShowcase.cpp의 Create_Character에서 characterPosition 값을 읽는다.
struct STAGE_CONFIG
{
	array<MAP_PLACEMENT_RECORD, 2> placements;
	float3_t characterPosition{};
	float characterYaw = 0.f;
	float3_t lightingTranslation{};
};

// 호출 위치 · CCharacterSelectShowcase::Show
// CProjectDataRoot::Resolve 경로를 바이너리 스트림 input으로 열어 읽는다. "formatVersion" JSON 값을 배열 형식으로 읽는다.
static STAGE_CONFIG Read_Config(const CMapAssetManager& sourceMap)
{
	if (!sourceMap.Get_Catalog().Is_Ready() || sourceMap.Get_Catalog().Get_AreaId() != AREA_ID)
	{
		throw runtime_error("Showcase requires the loaded Character Select map");
	}

	ifstream input(
		CProjectDataRoot::Resolve(L"Rendering/Authored/CharacterSelectShowcase.json"),
		std::ios::binary | std::ios::ate);

	if (!input)
	{
		throw runtime_error("Character Select showcase document could not be opened");
	}

	const std::streamoff length = input.tellg();

	if (length <= 0 || length > static_cast<std::streamoff>(MAXIMUM_DOCUMENT_BYTES))
	{
		throw runtime_error("Character Select showcase document exceeds its size limit");
	}

	string text(static_cast<size_t>(length), '\0');
	input.seekg(0);

	if (!input.read(text.data(), static_cast<std::streamsize>(text.size())) ||
		input.peek() != std::char_traits<char>::eof())
	{
		throw runtime_error("Character Select showcase document changed while reading");
	}

	DATA_JSON_VALUE root;
	string parseError;
	DATA_JSON_PARSE_LIMITS limits;
	limits.iMaximumBytes = MAXIMUM_DOCUMENT_BYTES;
	limits.iMaximumDepth = 8u;
	limits.iMaximumValues = 256u;

	// 판단 1. Field도 root를 사용하므로 먼저 Parse의 결과를 확인한다. 호출자에게 예외를 전달한다.
	if (!CDataJson::Parse(text, root, parseError, limits))
	{
		throw runtime_error("Invalid showcase JSON: " + parseError);
	}

	const auto& version = Field(root, "formatVersion");

	if (String(Field(root, "schema")) != "lostark.character-select-showcase" ||
		String(Field(root, "areaId")) != AREA_ID || !version.Is_Number() || version.Was_FloatingPointToken() ||
		version.Get_Number() != 1.0)
	{
		throw runtime_error("Unsupported Character Select showcase schema");
	}

	const auto& rows = Field(root, "placements");

	// 판단 2. 뒤의 JSON 접근은 배열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!rows.Is_Array() || rows.Get_Array().size() != SOURCE_IDS.size())
	{
		throw runtime_error("Showcase requires exactly its floor and star placements");
	}

	STAGE_CONFIG config;
	array<bool, 2> seen{};

	// 판단 3. rows.Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const auto& row : rows.Get_Array())
	{
		const string& sourceId = String(Field(row, "sourcePlacementId"));
		size_t slot = SOURCE_IDS.size();

		for (size_t index = 0; index < SOURCE_IDS.size(); ++index)
		{
			if (sourceId == SOURCE_IDS[index])
			{
				slot = index;
			}
		}

		if (slot == SOURCE_IDS.size() || seen[slot])
		{
			throw runtime_error("Unknown or duplicate showcase source placement");
		}

		seen[slot] = true;

		const uint64_t placementId = PlacementId(Field(row, "placementId"));

		// 판단 3-1. 필수 입력을 읽지 못한 상태에서는 정상값을 만들어 반환할 수 없다. 이 함수의 실패 계약에 따라 예외를 전달한다.
		if (placementId != PLACEMENT_IDS[slot])
		{
			throw runtime_error("Unexpected showcase runtime placement ID");
		}

		const string runtimeSourceId = "showcase:character-select:" + std::to_string(placementId);
		const MAP_PLACEMENT_RECORD* sourceRecord = nullptr;

		for (const auto& entry : sourceMap.Get_Placements())
		{
			if (entry.record.placementId == placementId || entry.record.sourcePlacementId == runtimeSourceId)
			{
				throw runtime_error("Showcase runtime placement ID collides with the map");
			}

			if (entry.record.sourcePlacementId == sourceId)
			{
				if (sourceRecord)
				{
					throw runtime_error("Showcase source placement is not unique");
				}

				sourceRecord = &entry.record;
			}
		}

		if (!sourceRecord)
		{
			throw runtime_error("Showcase source placement is not loaded");
		}

		/* Preserve the loaded asset, RNM, source wind and all catalog inputs.
            Low runtime IDs are overlays, never imported actor IDs. */
		auto& record = config.placements[slot];
		record = *sourceRecord;
		record.placementId = placementId;
		record.sourcePlacementId = runtimeSourceId;
		record.transformSource = "overlay";
		record.position = Position(Field(row, "position"));

		const auto rotation = Vector<4>(Field(row, "rotationQuaternion"));
		double normSquared = 0.0;

		for (float component : rotation)
		{
			normSquared += static_cast<double>(component) * component;
		}

		if (std::abs(normSquared - 1.0) > 1.e-4)
		{
			throw runtime_error("Showcase quaternion must be unit length");
		}

		record.rotationQuaternion = float4_t(rotation[0], rotation[1], rotation[2], rotation[3]);
		record.signedScale = Position(Field(row, "signedScale"));

		if (record.signedScale.x < 1.e-6f || record.signedScale.y < 1.e-6f || record.signedScale.z < 1.e-6f)
		{
			throw runtime_error("Showcase scale must be positive and nondegenerate");
		}

		record.visible = false;

		if (!CMapPlacementDocument::Is_Valid(record, sourceMap.Get_Catalog()))
		{
			throw runtime_error("Invalid showcase placement record");
		}
	}

	const auto& character = Field(root, "character");
	config.characterPosition = Position(Field(character, "position"));
	config.characterYaw = Number(Field(character, "yawDegrees"));

	const float3_t lightingOrigin = Position(Field(root, "lightingOrigin"));
	config.lightingTranslation = float3_t(
		config.characterPosition.x - lightingOrigin.x,
		config.characterPosition.y - lightingOrigin.y,
		config.characterPosition.z - lightingOrigin.z);

	// 판단 4. config.lightingTranslation.x가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!std::isfinite(config.lightingTranslation.x) || !std::isfinite(config.lightingTranslation.y) ||
		!std::isfinite(config.lightingTranslation.z))
	{
		throw runtime_error("Showcase lighting translation is not finite");
	}

	return config;
}

// CharacterSelectShowcase.cpp의 CCharacterSelectShowcase::Show에서 catalog·config 필드에 값을 기록한다.
// CharacterSelectShowcase.cpp의 CCharacterSelectShowcase::Show에서 catalog·config 값을 읽는다.
struct STAGE_SCENE
{
	STAGE_CONFIG config;
	CMapAssetCatalog catalog;
	vector<MAP_RUNTIME_PLACED_ENTRY> placements;
	vector<MAP_RUNTIME_STATIC_BATCH_ENTRY> batches;

	// 무대를 폐기할 때 배치들의 런타임 가시성을 끈 뒤 해당 레벨에서 배치와 배치를 모은 렌더 배치를 제거한다.
	~STAGE_SCENE()
	{
		// 판단 1. placements에는 개별 적용 대상이 들어 있다. Set_RuntimeVisible 호출은 그 목록에서 꺼낸 항목마다 수행한다.
		for (auto& entry : placements)
		{
			CMapAssetManager::Set_RuntimeVisible(entry, false);
		}

		CMapAssetManager::Remove_PlacementRuntime(STAGE_LEVEL, placements, batches);
	}
};

// CharacterSelectShowcase.cpp의 Create_Character에서 character 필드에 값을 기록한다.
// CharacterSelectShowcase.cpp의 Create_Character에서 character 값을 읽는다.
struct STAGE_CHARACTER
{
	shared_ptr<Engine::CGameObject> object;
	shared_ptr<CCharacter> character;
	// 전시 캐릭터의 시네마틱 표현을 억제하고 무대 레벨의 캐릭터 레이어에서 해당 객체를 제거한다.
	~STAGE_CHARACTER()
	{
		if (character)
		{
			character->Set_CinematicPresentationSuppressed(true);
		}

		if (object)
		{
			CGameInstance::Get().Remove_GameObject_from_Layer(STAGE_LEVEL, CHARACTER_LAYER, object);
		}
	}
};

// 호출 위치 · Create_Character
// characterClass의 CHARACTER_CLASS_ID::LANCE_MASTER 분기는 PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR로 대응한다.
static PLAYER_STANCE_ID Default_Stance(CHARACTER_CLASS_ID characterClass)
{
	// 판단 1. 별도 분기가 없는 값은 PLAYER_STANCE_ID::NONE를 반환한다.
	switch (characterClass)
	{
	case CHARACTER_CLASS_ID::LANCE_MASTER:
		return PLAYER_STANCE_ID::LANCE_MASTER_LONG_SPEAR;
	case CHARACTER_CLASS_ID::WARLORD:
		return PLAYER_STANCE_ID::WARLORD_NORMAL;
	case CHARACTER_CLASS_ID::GUARDIANKNIGHT:
		return PLAYER_STANCE_ID::GUARDIANKNIGHT_HUMAN;
	default:
		return PLAYER_STANCE_ID::NONE;
	}
}

// 호출 위치 · CCharacterSelectShowcase::Show (반환값을 stagedCharacter에 저장)
// 선택 직업의 사양으로 쇼케이스 무대에 캐릭터를 생성하고 기본 스탠스·애니메이션·위치·방향을 맞춘다.
static unique_ptr<STAGE_CHARACTER> Create_Character(CHARACTER_CLASS_ID characterClass, const STAGE_CONFIG& config)
{
	// 판단 1. 원본 사양이나 생성 실패는 오류로 알린다.
	const CHARACTER_SPEC* spec = CCharacterCatalog::Find_Spec(characterClass);

	if (!spec)
	{
		throw runtime_error("Showcase class has no default character spec");
	}

	auto result = std::make_unique<STAGE_CHARACTER>();
	CCharacter::CHARACTER_DESC desc{};
	desc.iPrototypeLevelIndex = STAGE_LEVEL;
	desc.pSpec = spec;
	desc.eCharacterClass = characterClass;
	desc.fSpeedPerSec = 6.f;
	desc.fRotationPerSec = 180.f;
	desc.vPosition = config.characterPosition;
	desc.isLocallyControlled = false;

	if (FAILED(
			CGameInstance::Get().Add_GameObject_to_Layer(
				STAGE_LEVEL,
				L"Prototype_GameObject_Character",
				STAGE_LEVEL,
				CHARACTER_LAYER,
				&desc,
				&result->object)))
	{
		throw runtime_error("Showcase default character clone failed");
	}

	result->character = std::dynamic_pointer_cast<CCharacter>(result->object);

	if (!result->character || !result->character->Get_Transform())
	{
		throw runtime_error("Showcase default character is incomplete");
	}

	auto& character = *result->character;
	character.Set_CinematicPresentationSuppressed(true);
	character.Apply_NetworkStance(Default_Stance(characterClass));

	if (!character.Set_Animation(CHARACTER_ANIM::IDLE, true))
	{
		throw runtime_error("Showcase default idle animation is unavailable");
	}

	// This display clone has no network yaw. Keep cloth/hair chain yaw in the
	// same basis as its world transform without enabling creation-only parts.
	character.Set_CreationPreviewYawOffset(config.characterYaw);
	character.Get_Transform()->Rotation(0.f, config.characterYaw, 0.f);
	character.Set_Position(
		XMVectorSet(config.characterPosition.x, config.characterPosition.y, config.characterPosition.z, 1.f));

	return result;
}

// 캐릭터 선택 무대와 전시 캐릭터를 단독 소유한다. 화면 전환 후 복제 캐릭터 표시를 복구할 수 있도록 억제 대상과 적용 전 상태도 기록한다.
struct CCharacterSelectShowcase::STATE
{
	unique_ptr<STAGE_SCENE> scene;
	unique_ptr<STAGE_CHARACTER> display;
	weak_ptr<CCharacter> suppressedReplica;
	bool replicaWasSuppressed = false;
	bool holdsSuppression = false;
	bool visible = false;
	weak_ptr<CCharacter> failedApprovedCharacter;
	CHARACTER_CLASS_ID failedClass = CHARACTER_CLASS_ID::END;
	string failureStatus;
};

NS_BEGIN(Client)
// m_State에 STATE 인스턴스를 생성해 두고 이후 호출이 같은 상태를 사용하게 한다.
// 생성 위치 · CLevel_CharacterSelect::CLevel_CharacterSelect(Level_CharacterSelect.cpp)에서 이 형식의 소유 객체를 생성한다.
CCharacterSelectShowcase::CCharacterSelectShowcase() : m_State(std::make_unique<STATE>())
{
}

CCharacterSelectShowcase::~CCharacterSelectShowcase()
{
	Clear();
}

// 승인된 캐릭터와 직업에 맞는 쇼케이스 무대를 준비해 선택 연출로 전환한다. 같은 대상에서 준비가 실패한 경우 상태 문구를 반환한다.
bool CCharacterSelectShowcase::Show(
	const CMapAssetManager& sourceMap, const shared_ptr<CCharacter>& approvedCharacter, string& status)
{
	status.clear();

	// 판단 1. approvedCharacter의 멤버 Get_CharacterClass에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (!approvedCharacter)
	{
		Hide();
		return false;
	}

	const CHARACTER_CLASS_ID characterClass = approvedCharacter->Get_CharacterClass();

	if (m_State->failedApprovedCharacter.lock() == approvedCharacter && m_State->failedClass == characterClass)
	{
		Hide();
		status = m_State->failureStatus;
		return false;
	}

	// 판단 2. 준비 단계가 끝나지 않은 객체는 아직 그리거나 조회할 자원을 제공할 수 없다. 준비 여부를 사용 전에 확인한다.
	if (!CLoading_Character::Is_Ready(STAGE_LEVEL, characterClass))
	{
		Hide();
		return false;
	}

	try
	{
		unique_ptr<STAGE_SCENE> stagedScene;
		STAGE_SCENE* scene = m_State->scene.get();

		if (!scene)
		{
			stagedScene = std::make_unique<STAGE_SCENE>();
			stagedScene->config = Read_Config(sourceMap);
			stagedScene->catalog = sourceMap.Get_Catalog();
			stagedScene->placements.resize(stagedScene->config.placements.size());

			for (size_t index = 0; index < stagedScene->placements.size(); ++index)
			{
				const auto& record = stagedScene->config.placements[index];
				const auto* asset = stagedScene->catalog.Find(record.assetId);

				// 판단 3. asset의 멤버 materialOverrides에 접근하기 전에 참조할 대상이 있는지 확인한다.
				if (!asset || asset->materialOverrides.empty())
				{
					throw runtime_error("Showcase floor or star material is unavailable");
				}

				auto materials = asset->materialOverrides;

				for (auto& material : materials)
				{
					// PBR adds the reflection texture after diffuse brightness;
					// direct/indirect specular also survives a black diffuse.
					// Only these display clones receive the black stage variant.
					material.surface.diffuseBrightness = 0.f;
					material.surface.reflectionIntensity = 0.f;
					material.surface.specularPBRIntensity = 0.f;
				}

				if (!CMapAssetManager::Create_Placement(
						STAGE_LEVEL,
						stagedScene->catalog,
						record,
						stagedScene->placements[index],
						{},
						&materials))
				{
					throw runtime_error("Showcase floor or star clone failed");
				}
			}

			scene = stagedScene.get();
		}

		if (!m_State->display || m_State->display->character->Get_CharacterClass() != characterClass)
		{
			auto stagedCharacter = Create_Character(characterClass, scene->config);

			Hide();

			if (stagedScene)
			{
				m_State->scene = std::move(stagedScene);
			}

			m_State->display = std::move(stagedCharacter);
			m_State->failedApprovedCharacter.reset();
			m_State->failureStatus.clear();
			/* Level Update follows Object Update. Keeping the clone hidden for
            this first frame lets the standard next update form every part's
            combined world and animated pose before normal render submission. */
			return false;
		}

		if (m_State->holdsSuppression && m_State->suppressedReplica.lock() != approvedCharacter)
		{
			Hide();
		}

		for (auto& entry : m_State->scene->placements)
		{
			if (!CMapAssetManager::Set_RuntimeVisible(entry, true))
			{
				throw runtime_error("Showcase placement visibility failed");
			}
		}

		if (!m_State->holdsSuppression)
		{
			m_State->suppressedReplica = approvedCharacter;
			m_State->replicaWasSuppressed = approvedCharacter->Is_CinematicPresentationSuppressed();
			m_State->holdsSuppression = true;
		}

		approvedCharacter->Set_CinematicPresentationSuppressed(true);
		m_State->display->character->Set_CinematicPresentationSuppressed(false);
		m_State->visible = true;
		m_State->failedApprovedCharacter.reset();
		m_State->failureStatus.clear();
		return true;
	}
	catch (const exception& error)
	{
		Hide();
		m_State->failedApprovedCharacter = approvedCharacter;
		m_State->failedClass = characterClass;
		m_State->failureStatus = string("Character Select showcase unavailable: ") + error.what();
		status = m_State->failureStatus;
		return false;
	}
}

// m_State->holdsSuppression를 false로 되돌린다.
void CCharacterSelectShowcase::Hide()
{
	m_State->visible = false;

	if (m_State->display)
	{
		m_State->display->character->Set_CinematicPresentationSuppressed(true);
	}

	if (m_State->scene)
	{
		for (auto& entry : m_State->scene->placements)
		{
			CMapAssetManager::Set_RuntimeVisible(entry, false);
		}
	}

	if (m_State->holdsSuppression)
	{
		// 판단 1. 약한 참조만으로 객체의 수명은 보장되지 않는다. 잠금에 성공해 강한 참조를 가진 분기 안에서만 멤버를 사용한다.
		if (auto character = m_State->suppressedReplica.lock())
		{
			character->Set_CinematicPresentationSuppressed(m_State->replicaWasSuppressed);
		}

		m_State->suppressedReplica.reset();
		m_State->holdsSuppression = false;
	}
}

// 캐릭터 선택 전시를 숨기고 보관한 전시 캐릭터를 해제한다.
void CCharacterSelectShowcase::Leave()
{
	Hide();
	// Suppression only skips rendering. Remove the display clone from its Layer
	// so trial/customizing/movies do not keep evaluating an invisible character.
	// The two static floor placements stay cached for the next preview.
	m_State->display.reset();
}

// m_State->scene를 초기화해 이 객체가 보유한 값을 해제한다.
void CCharacterSelectShowcase::Clear()
{
	Leave();
	m_State->scene.reset();
	m_State->failedApprovedCharacter.reset();
	m_State->failedClass = CHARACTER_CLASS_ID::END;
	m_State->failureStatus.clear();
}

// m_State->display 조건을 만족하는 경우 m_State->display->character를 반환한다. 그 밖에는 nullptr를 반환한다.
shared_ptr<CCharacter> CCharacterSelectShowcase::Get_Character() const
{
	return m_State->display ? m_State->display->character : nullptr;
}

// m_State->visible에 보관한 값을 반환해 호출자가 현재 상태를 확인하게 한다.
bool CCharacterSelectShowcase::Is_Visible() const
{
	return m_State->visible;
}

// 전시 장면이 있으면 설정의 조명 이동량을 반환하고 없으면 영벡터를 쓴다.
float3_t CCharacterSelectShowcase::Get_LightingTranslation() const
{
	return m_State->scene ? m_State->scene->config.lightingTranslation : float3_t{};
}

NS_END
