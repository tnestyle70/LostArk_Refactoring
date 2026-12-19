#include "SoundCueCatalog.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"

unordered_map<string, Client::CSoundCueCatalog::EVENT_VARIANTS> Client::CSoundCueCatalog::s_ClassEvents;
unordered_map<string, unordered_map<uint8_t, Client::CSoundCueCatalog::EVENT_VARIANTS>>
	Client::CSoundCueCatalog::s_ClassVoiceEvents;
unordered_map<string, uint8_t> Client::CSoundCueCatalog::s_ClassDefaultVoiceType;
bool_t Client::CSoundCueCatalog::s_bLoaded = false;

static const vector<string> g_EmptyVariants;
using CLASS_EVENTS = unordered_map<string, Client::CSoundCueCatalog::EVENT_VARIANTS>;

// 대표 호출 위치 · CSoundCueCatalog::Load
// classes 등의 값을 Staged에 준비한다. 검증에 성공했을 때 완성한 값을 OutClasses로 옮긴다.
static bool_t Parse_Catalog(CLASS_EVENTS& OutClasses, string& strOutStatus)
{
	const std::filesystem::path Path = CProjectDataRoot::Resolve("Sound/CharacterSoundCatalog.json");
	ifstream Input(Path, std::ios::binary);

	if (Path.empty() || !Input)
	{
		strOutStatus = "CharacterSoundCatalog.json not found.";
		return false;
	}

	const string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};

	DATA_JSON_VALUE Root;
	string ParseError;

	// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!CDataJson::Parse(Text, Root, ParseError) || !Root.Is_Object())
	{
		strOutStatus = ParseError.empty() ? "CharacterSoundCatalog.json is not a valid JSON object." : ParseError;
		return false;
	}

	const DATA_JSON_VALUE* pClasses = Root.Find("classes");

	// 판단 2. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 pClasses의 JSON 형식을 먼저 확인한다.
	if (nullptr == pClasses || !pClasses->Is_Object())
	{
		strOutStatus = "CharacterSoundCatalog.json is missing \"classes\".";
		return false;
	}

	CLASS_EVENTS Staged;

	for (const auto& [strClassName, ClassValue] : pClasses->Get_Object())
	{
		if (!ClassValue.Is_Object())
		{
			strOutStatus = "CharacterSoundCatalog.json class row is not an object: " + strClassName;
			return false;
		}

		Client::CSoundCueCatalog::EVENT_VARIANTS Events;

		for (const auto& [strEventName, EventValue] : ClassValue.Get_Object())
		{
			if (!EventValue.Is_Array())
			{
				strOutStatus =
					"CharacterSoundCatalog.json event row is not an array: " + strClassName + "/" + strEventName;
				return false;
			}

			vector<string> Variants;
			Variants.reserve(EventValue.Get_Array().size());

			// 판단 3. Variants에 넣을 값은 EventValue.Get_Array()의 각 항목에서 가져온다.
			for (const DATA_JSON_VALUE& Entry : EventValue.Get_Array())
			{
				// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 Entry의 JSON 형식을 먼저 확인한다.
				if (!Entry.Is_String() || Entry.Get_String().empty())
				{
					strOutStatus =
						"CharacterSoundCatalog.json contains an invalid asset ID: " + strClassName + "/" + strEventName;
					return false;
				}

				Variants.push_back(Entry.Get_String());
			}

			/* An empty array is the authored unresolved state produced when an
				   animation event has no extracted WAV yet. Keep it addressable so
				   unrelated classes do not fail a class snapshot; the typed consumer
				   that requires playback assets rejects an empty referenced event. */
			// 판단 4. Events의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!Events.emplace(strEventName, std::move(Variants)).second)
			{
				strOutStatus =
					"CharacterSoundCatalog.json contains a duplicate event: " + strClassName + "/" + strEventName;
				return false;
			}
		}

		if (!Staged.emplace(strClassName, std::move(Events)).second)
		{
			strOutStatus = "CharacterSoundCatalog.json contains a duplicate class: " + strClassName;
			return false;
		}
	}

	if (Staged.empty())
	{
		strOutStatus = "CharacterSoundCatalog.json has no class rows.";
		return false;
	}

	OutClasses = std::move(Staged);

	return true;
}

/* class -> voice type -> event -> the catalog variants recorded for that
	   type. Every listed asset must already be a catalog variant of the same
	   event, so the voice document can only narrow. */
using CLASS_VOICE_EVENTS = unordered_map<string, unordered_map<uint8_t, Client::CSoundCueCatalog::EVENT_VARIANTS>>;

// 호출 위치 · Parse_VoiceTypes
// 음성 종류명이 정확히 Type1부터 Type8 중 하나인지 확인해 끝자리 번호를 출력한다.
static bool_t Parse_VoiceTypeName(const string& strName, uint8_t& iOutType)
{
	// 판단 1. 형식이 맞지 않으면 출력값을 바꾸지 않고 false를 반환한다.
	if (strName.size() != 5u || 0 != strName.compare(0u, 4u, "Type") || strName[4] < '1' || strName[4] > '8')
	{
		return false;
	}

	iOutType = static_cast<uint8_t>(strName[4] - '0');

	return true;
}

// 호출 위치 · CSoundCueCatalog::Load
// Catalog에서 formatVersion, classes, selectedVoiceType 등의 값을 StagedDefaults에 준비한다. 검증에 성공했을 때 완성한 값을 OutDefaults로 옮긴다.
static bool_t Parse_VoiceTypes(
	const CLASS_EVENTS& Catalog,
	CLASS_VOICE_EVENTS& OutClasses,
	unordered_map<string, uint8_t>& OutDefaults,
	string& strOutStatus)
{
	const std::filesystem::path Path = CProjectDataRoot::Resolve("Sound/CharacterVoiceTypes.json");
	ifstream Input(Path, std::ios::binary);

	if (Path.empty() || !Input)
	{
		strOutStatus = "CharacterVoiceTypes.json not found.";
		return false;
	}

	const string Text{std::istreambuf_iterator<char>(Input), std::istreambuf_iterator<char>()};

	DATA_JSON_VALUE Root;
	string ParseError;

	// 판단 1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!CDataJson::Parse(Text, Root, ParseError) || !Root.Is_Object())
	{
		strOutStatus = ParseError.empty() ? "CharacterVoiceTypes.json is not a valid JSON object." : ParseError;
		return false;
	}

	const DATA_JSON_VALUE* pVersion = Root.Find("formatVersion");

	if (nullptr == pVersion || !pVersion->Is_Number() || 1 != static_cast<int32_t>(pVersion->Get_Number()))
	{
		strOutStatus = "CharacterVoiceTypes.json formatVersion is not 1.";
		return false;
	}

	const DATA_JSON_VALUE* pClasses = Root.Find("classes");

	// 판단 2. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 pClasses의 JSON 형식을 먼저 확인한다.
	if (nullptr == pClasses || !pClasses->Is_Object())
	{
		strOutStatus = "CharacterVoiceTypes.json is missing \"classes\".";
		return false;
	}

	CLASS_VOICE_EVENTS Staged;
	unordered_map<string, uint8_t> StagedDefaults;

	for (const auto& [strClassName, ClassValue] : pClasses->Get_Object())
	{
		const DATA_JSON_VALUE* pSelected = ClassValue.Is_Object() ? ClassValue.Find("selectedVoiceType") : nullptr;
		const DATA_JSON_VALUE* pEvents = ClassValue.Is_Object() ? ClassValue.Find("events") : nullptr;
		uint8_t iDefaultType = 0u;

		if (nullptr == pSelected || !pSelected->Is_String() ||
			!Parse_VoiceTypeName(pSelected->Get_String(), iDefaultType) || nullptr == pEvents || !pEvents->Is_Object())
		{
			strOutStatus =
				"CharacterVoiceTypes.json class row needs selectedVoiceType Type1..8 and events: " + strClassName;
			return false;
		}

		const auto CatalogClass = Catalog.find(strClassName);

		// 판단 3. Catalog의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (Catalog.end() == CatalogClass)
		{
			strOutStatus = "CharacterVoiceTypes.json names a class absent from the catalog: " + strClassName;
			return false;
		}

		unordered_map<uint8_t, Client::CSoundCueCatalog::EVENT_VARIANTS> Types;

		for (const auto& [strEventName, TypesValue] : pEvents->Get_Object())
		{
			const auto CatalogEvent = CatalogClass->second.find(strEventName);

			if (CatalogClass->second.end() == CatalogEvent || !TypesValue.Is_Object() ||
				TypesValue.Get_Object().empty())
			{
				strOutStatus =
					"CharacterVoiceTypes.json event is not a catalog event with voice types: " + strClassName + "/" +
					strEventName;
				return false;
			}

			const vector<string>& Known = CatalogEvent->second;

			for (const auto& [strTypeName, AssetsValue] : TypesValue.Get_Object())
			{
				uint8_t iType = 0u;

				if (!Parse_VoiceTypeName(strTypeName, iType) || !AssetsValue.Is_Array() ||
					AssetsValue.Get_Array().empty())
				{
					strOutStatus =
						"CharacterVoiceTypes.json voice type row must be Type1..8 with assets: " + strClassName + "/" +
						strEventName + "/" + strTypeName;
					return false;
				}

				vector<string> Variants;
				Variants.reserve(AssetsValue.Get_Array().size());

				// 판단 4. Variants에 넣을 값은 AssetsValue.Get_Array()의 각 항목에서 가져온다.
				for (const DATA_JSON_VALUE& Entry : AssetsValue.Get_Array())
				{
					// 판단 4-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 Entry의 JSON 형식을 먼저 확인한다.
					if (!Entry.Is_String() || Known.end() == std::find(Known.begin(), Known.end(), Entry.Get_String()))
					{
						strOutStatus = "CharacterVoiceTypes.json lists an asset the catalog does not: " + strClassName +
									   "/" + strEventName;
						return false;
					}

					Variants.push_back(Entry.Get_String());
				}

				if (!Types[iType].emplace(strEventName, std::move(Variants)).second)
				{
					strOutStatus =
						"CharacterVoiceTypes.json contains a duplicate event: " + strClassName + "/" + strEventName;
					return false;
				}
			}
		}

		if (Types.end() == Types.find(iDefaultType))
		{
			strOutStatus = "CharacterVoiceTypes.json selectedVoiceType has no events: " + strClassName;
			return false;
		}

		// 판단 5. Staged의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
		if (!Staged.emplace(strClassName, std::move(Types)).second)
		{
			strOutStatus = "CharacterVoiceTypes.json contains a duplicate class: " + strClassName;
			return false;
		}

		StagedDefaults[strClassName] = iDefaultType;
	}

	OutClasses = std::move(Staged);
	OutDefaults = std::move(StagedDefaults);

	return true;
}

NS_BEGIN(Client)
// 호출 위치 · MainApp.cpp의 CMainApp::Ready_Catalogs
// Staged의 내용을 s_ClassEvents로 이동해 보관한다.
bool_t CSoundCueCatalog::Load(string& strOutStatus)
{
	CLASS_EVENTS Staged;

	// 판단 1. Parse_VoiceTypes도 Staged를 사용하므로 먼저 Parse_Catalog의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Parse_Catalog(Staged, strOutStatus))
	{
		return false;
	}

	CLASS_VOICE_EVENTS StagedVoice;
	unordered_map<string, uint8_t> StagedDefaults;
	string strVoiceStatus;
	const bool_t bVoice = Parse_VoiceTypes(Staged, StagedVoice, StagedDefaults, strVoiceStatus);
	s_ClassEvents = std::move(Staged);
	s_ClassVoiceEvents = bVoice ? std::move(StagedVoice) : CLASS_VOICE_EVENTS{};
	s_ClassDefaultVoiceType = bVoice ? std::move(StagedDefaults) : unordered_map<string, uint8_t>{};
	s_bLoaded = true;
	strOutStatus = bVoice ? "Loaded CharacterSoundCatalog.json and CharacterVoiceTypes.json transactionally."
						  : "Loaded CharacterSoundCatalog.json; voice types unavailable: " + strVoiceStatus;

	return true;
}

// 대표 호출 위치 · ValtanCombatObjectSoundCueDocument.cpp의 Validate_CatalogAssets
// Staged.end() 값이 Found와 같은 경우 또는 Found->second가 비어 있는 경우 false를 반환한다.
bool_t CSoundCueCatalog::Load_ClassSnapshot(
	const string& strClassName, EVENT_VARIANTS& InOutEvents, string& strOutStatus)
{
	CLASS_EVENTS Staged;

	if (!Parse_Catalog(Staged, strOutStatus))
	{
		return false;
	}

	const auto Found = Staged.find(strClassName);

	// 판단 1. Staged의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (Staged.end() == Found || Found->second.empty())
	{
		strOutStatus = "CharacterSoundCatalog.json has no requested class: " + strClassName;
		return false;
	}

	InOutEvents = Found->second;
	strOutStatus = "Loaded an immutable Character Sound class snapshot.";

	return true;
}

// 호출 위치 · AnimationToolDetail::IsValtanSoundAuthoringCandidate(Animation_Tool_Helpers.cpp)
// strClassName를 키로 s_ClassEvents에서 대응 항목을 찾는다.
const vector<string>& CSoundCueCatalog::Find_Variants(const string& strClassName, const string& strEventName)
{
	if (!s_bLoaded)
	{
		return g_EmptyVariants;
	}

	const auto ClassIterator = s_ClassEvents.find(strClassName);

	// 판단 1. s_ClassEvents의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (s_ClassEvents.end() == ClassIterator)
	{
		return g_EmptyVariants;
	}

	const auto EventIterator = ClassIterator->second.find(strEventName);

	if (ClassIterator->second.end() == EventIterator)
	{
		return g_EmptyVariants;
	}

	return EventIterator->second;
}

// 호출 위치 · CCharacter::Update_SoundCues(Character.cpp)
// strClassName를 키로 s_ClassVoiceEvents에서 대응 항목을 찾는다.
const vector<string>& CSoundCueCatalog::Find_VoiceVariants(
	const string& strClassName, const string& strEventName, const uint8_t iVoiceType)
{
	if (!s_bLoaded)
	{
		return g_EmptyVariants;
	}

	const auto ClassIterator = s_ClassVoiceEvents.find(strClassName);

	// 판단 1. s_ClassVoiceEvents의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (s_ClassVoiceEvents.end() == ClassIterator)
	{
		return g_EmptyVariants;
	}

	uint8_t iType = iVoiceType;

	if (0u == iType)
	{
		const auto DefaultIterator = s_ClassDefaultVoiceType.find(strClassName);

		if (s_ClassDefaultVoiceType.end() == DefaultIterator)
		{
			return g_EmptyVariants;
		}

		iType = DefaultIterator->second;
	}

	const auto TypeIterator = ClassIterator->second.find(iType);

	if (ClassIterator->second.end() == TypeIterator)
	{
		return g_EmptyVariants;
	}

	const auto EventIterator = TypeIterator->second.find(strEventName);

	if (TypeIterator->second.end() == EventIterator)
	{
		return g_EmptyVariants;
	}

	return EventIterator->second;
}

// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Render_Text
// types 항목을 정렬해 후속 작업에 넘긴다.
vector<uint8_t> CSoundCueCatalog::Collect_VoiceTypes(const string& strClassName)
{
	vector<uint8_t> types;

	if (!s_bLoaded)
	{
		return types;
	}

	const auto classIterator = s_ClassVoiceEvents.find(strClassName);

	// 판단 1. s_ClassVoiceEvents의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (s_ClassVoiceEvents.end() == classIterator)
	{
		return types;
	}

	types.reserve(classIterator->second.size());

	for (const auto& [voiceType, events] : classIterator->second)
	{
		types.push_back(voiceType);
	}

	std::sort(types.begin(), types.end());

	return types;
}

// 호출 위치 · CustomizingView.cpp의 CCustomizingView::Play_VoicePreview
// names 항목을 정렬해 후속 작업에 넘긴다.
vector<string> CSoundCueCatalog::Collect_VoiceEventNames(const string& strClassName)
{
	vector<string> names;

	if (!s_bLoaded)
	{
		return names;
	}

	const auto classIterator = s_ClassVoiceEvents.find(strClassName);

	// 판단 1. s_ClassVoiceEvents의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (s_ClassVoiceEvents.end() == classIterator)
	{
		return names;
	}

	for (const auto& [voiceType, events] : classIterator->second)
	{
		for (const auto& [eventName, variants] : events)
		{
			if (names.end() == std::find(names.begin(), names.end(), eventName))
			{
				names.push_back(eventName);
			}
		}
	}

	std::sort(names.begin(), names.end());

	return names;
}

// 대표 호출 위치 · Animation_Tool_ValtanInspector.cpp의 CAnimation_Tool::Render_ValtanPresentationLanes
// names 항목을 정렬해 후속 작업에 넘긴다.
vector<string> CSoundCueCatalog::Collect_EventNames(const string& strClassName)
{
	vector<string> names;

	if (!s_bLoaded)
	{
		return names;
	}

	const auto classIterator = s_ClassEvents.find(strClassName);

	// 판단 1. s_ClassEvents의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (s_ClassEvents.end() == classIterator)
	{
		return names;
	}

	names.reserve(classIterator->second.size());

	for (const auto& [eventName, variants] : classIterator->second)
	{
		if (!variants.empty())
		{
			names.push_back(eventName);
		}
	}

	std::sort(names.begin(), names.end());

	return names;
}
NS_END
