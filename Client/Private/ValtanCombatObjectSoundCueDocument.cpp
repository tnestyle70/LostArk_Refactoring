// 발탄 전투 오브젝트의 사건·음향 연결을 검증하고 draft 편집과 저장 교체·실패 복구를 처리한다.

#include "ValtanCombatObjectSoundCueDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"
#include "SoundCueCatalog.h"
#include <cctype>

static constexpr string_view SCHEMA = "lostark.valtan-combat-object-sound-cues";
static constexpr string_view PRODUCT_SCHEMA = "lostark.valtan-combat-objects";
static constexpr string_view OWNER_ARCHETYPE_ID = "BOSS_VALTAN";
static constexpr string_view ENCOUNTER_ID = "ENCOUNTER_VALTAN";
static constexpr string_view SOUND_BANK = "S_Mob_G_Voltan2";
static constexpr uint32_t FORMAT_VERSION = 1u;
static constexpr size_t MAX_CUE_COUNT = 256u;

// 호출 위치 · CValtanCombatObjectSoundCueDocument::Parse_Text
// 전투 오브젝트 사운드 JSON의 키 집합이 기대 스키마와 일치하는지 검사한다.
static bool_t Is_ExactObject(
	const DATA_JSON_VALUE& value,
	const initializer_list<const char_t*> keys,
	const initializer_list<const char_t*> optionalKeys = {})
{
	const size_t optionalCount = std::count_if(
		optionalKeys.begin(),
		optionalKeys.end(),
		[&value](const char_t* key)
		{
			return nullptr != value.Find(key);
		});

	if (!value.Is_Object() || value.Get_Object().size() != keys.size() + optionalCount)
	{
		return false;
	}

	return std::all_of(
		keys.begin(),
		keys.end(),
		[&value](const char_t* key)
		{
			return nullptr != value.Find(key);
		});
}

// 대표 호출 위치 · Read_StableString
// 전투 오브젝트와 사운드 큐를 식별할 stable ID의 길이·문자 구성을 검사한다.
static bool_t Is_StableId(const string_view value)
{
	return !value.empty() && value.size() <= 160u &&
		   std::all_of(
			   value.begin(),
			   value.end(),
			   [](const char_t character)
			   {
				   const unsigned char raw = static_cast<unsigned char>(character);

				   return 0 != std::isalnum(raw) || character == '_' || character == '-' || character == '.';
			   });
}

// 호출 위치 · CValtanCombatObjectSoundCueDocument::Parse_Text
// 문자열 필드를 읽고 장기 저장용 식별자로 유효한 경우에만 결과에 기록한다.
static bool_t Read_StableString(const DATA_JSON_VALUE& parent, const char_t* key, string& outValue)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 value의 JSON 형식을 먼저 확인한다.
	if (nullptr == value || !value->Is_String() || !Is_StableId(value->Get_String()))
	{
		return false;
	}

	outValue = value->Get_String();

	return true;
}

// 호출 위치 · CValtanCombatObjectSoundCueDocument::Parse_Text
// 숫자가 정확한 부호 없는 정수로 표현 가능하고 허용 범위 안에 있을 때만 읽는다.
static bool_t Read_ExactUnsigned(const DATA_JSON_VALUE& parent, const char_t* key, const uint32_t expected)
{
	const DATA_JSON_VALUE* value = parent.Find(key);

	return nullptr != value && value->Is_Number() && value->Get_Number() == static_cast<double>(expected);
}

// 대표 호출 위치 · CValtanCombatObjectSoundCueDocument::Accept_Save
// 전투 오브젝트 사운드 큐 저작 파일을 열어 전체 내용을 읽는다.
static bool_t Read_File(const std::filesystem::path& path, string& outText)
{
	ifstream input(path, std::ios::binary);

	if (path.empty() || !input)
	{
		return false;
	}

	outText.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());

	return true;
}

// 호출 위치 · CValtanCombatObjectSoundCueDocument::Parse_Text
// 전투 오브젝트의 사운드 큐 발생원을 다시 식별할 복합 키를 만든다.
static string Make_SourceKey(const string_view archetypeId, const string_view eventId)
{
	return string(archetypeId) + "\n" + string(eventId);
}

// 호출 위치 · CValtanCombatObjectSoundCueDocument::Parse_Text
// 발생원 참조를 현재 문서와 대응시켜 사운드 큐가 사용할 소스 ID를 찾는다.
static string_view Resolve_SourceId(const VALTAN_COMBAT_OBJECT_SOUND_CUE& cue)
{
	return cue.strHitId.empty() ? cue.strPresentationEventId : cue.strHitId;
}

// 호출 위치 · Validate_CatalogAssets
// 참조한 사운드 에셋 ID가 지원 경로·이름 규칙을 따르는지 검사한다.
static bool_t Is_ValidSoundAssetId(const string_view assetId)
{
	// 판단 1. 사운드 ID는 Sound/ 아래의 자원 상대 경로다. 빈 성분이나 현재·상위 디렉터리 표시는 거절해 문서가
	// 다른 위치를 참조하지 않게 한다.
	if (!assetId.starts_with("Sound/") || !assetId.ends_with(".wav") || string_view::npos != assetId.find('\\') ||
		string_view::npos != assetId.find(':'))
	{
		return false;
	}

	size_t begin = 0u;

	while (begin <= assetId.size())
	{
		const size_t end = assetId.find('/', begin);
		const string_view component =
			assetId.substr(begin, string_view::npos == end ? assetId.size() - begin : end - begin);

		if (component.empty() || "." == component || ".." == component)
		{
			return false;
		}

		if (string_view::npos == end)
		{
			break;
		}

		begin = end + 1u;
	}

	return true;
}

// 대표 호출 위치 · CValtanCombatObjectSoundCueDocument::Accept_Save
static string Serialize_Document(const VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document)
{
	// 판단 1. 전투 오브젝트의 발생원·사운드 큐를 보존하는 저작 JSON을 생성한다.
	ostringstream output;
	output << "{\n"
			  "  \"schema\": \"lostark.valtan-combat-object-sound-cues\",\n"
			  "  \"formatVersion\": 1,\n"
			  "  \"ownerArchetypeId\": \""
		   << document.strOwnerArchetypeId << "\",\n  \"cues\": [\n";

	for (size_t i = 0u; i < document.Cues.size(); ++i)
	{
		const VALTAN_COMBAT_OBJECT_SOUND_CUE& cue = document.Cues[i];
		output << "    {\n"
				  "      \"bindingId\": \""
			   << cue.strBindingId
			   << "\",\n"
				  "      \"combatObjectArchetypeId\": \""
			   << cue.strCombatObjectArchetypeId << "\",\n";

		if (!cue.strHitId.empty())
		{
			output << "      \"hitId\": \"" << cue.strHitId << "\",\n";
		}
		else
		{
			output << "      \"presentationEventId\": \"" << cue.strPresentationEventId << "\",\n";
		}

		output << "      \"soundBank\": \"" << cue.strSoundBank
			   << "\",\n"
				  "      \"soundEvent\": \""
			   << cue.strSoundEvent << "\"";

		if (cue.iPlaybackOffsetMs != 0u)
		{
			output << ",\n      \"playbackOffsetMs\": " << cue.iPlaybackOffsetMs;
		}

		output << "\n    }";

		if (i + 1u != document.Cues.size())
		{
			output << ',';
		}

		output << '\n';
	}

	output << "  ]\n}\n";

	return output.str();
}

// 호출 위치 · CValtanCombatObjectSoundCueDocument::Begin_SourceReplacement
// 임시 저장 파일과 백업을 구분하기 위한 트랜잭션별 접미사를 만든다.
static wstring Make_TransactionSuffix()
{
	static std::atomic_uint64_t sequence{0u};

	return L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64()) + L"." +
		   std::to_wstring(sequence.fetch_add(1u, std::memory_order_relaxed));
}

// 호출 위치 · CValtanCombatObjectSoundCueDocument::Begin_SourceReplacement
// 실제 원본을 교체하기 전 후보 자료를 임시 파일에 기록한다.
static bool_t Write_StagedSource(const std::filesystem::path& path, const string& text, string& outStatus)
{
	const HANDLE file =
		CreateFileW(path.c_str(), GENERIC_WRITE, 0u, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (INVALID_HANDLE_VALUE == file)
	{
		outStatus =
			"Valtan Sound cue staging file could not be created (Win32 " + std::to_string(GetLastError()) + ").";
		return false;
	}

	bool_t wrote = true;
	size_t offset = 0u;

	// 판단 1. 원본 교체용 임시 파일은 일부만 써도 생성될 수 있다. 모든 바이트를 기록하고 디스크 반영과 닫기에 성공한
	// 파일만 교체 후보로 인정한다.
	while (offset < text.size())
	{
		const DWORD requested =
			static_cast<DWORD>(std::min<size_t>(text.size() - offset, static_cast<size_t>(MAXDWORD)));
		DWORD written = 0u;

		if (!WriteFile(file, text.data() + offset, requested, &written, nullptr) || 0u == written)
		{
			wrote = false;
			break;
		}

		offset += written;
	}

	const bool_t durable = wrote && FlushFileBuffers(file);
	const DWORD writeError = durable ? ERROR_SUCCESS : GetLastError();
	const bool_t closed = CloseHandle(file);
	const DWORD closeError = closed ? ERROR_SUCCESS : GetLastError();

	if (!durable || !closed)
	{
		DeleteFileW(path.c_str());
		outStatus = "Valtan Sound cue staging write failed (Win32 " +
					std::to_string(durable ? closeError : writeError) + "); previous source preserved.";
		return false;
	}

	return true;
}

// 대표 호출 위치 · CValtanCombatObjectSoundCueDocument::Load_Source
// 사운드 카탈로그에 필요한 에셋이 존재하고 큐가 해석 가능한 ID를 가리키는지 확인한다.
static bool_t Validate_CatalogAssets(VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document, string& outStatus)
{
	CSoundCueCatalog::EVENT_VARIANTS events;

	if (!CSoundCueCatalog::Load_ClassSnapshot("Valtan", events, outStatus))
	{
		return false;
	}

	for (VALTAN_COMBAT_OBJECT_SOUND_CUE& cue : document.Cues)
	{
		const auto found = events.find(cue.strSoundEvent);

		// 판단 1. events의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
		if (events.end() == found || found->second.empty() ||
			!std::all_of(
				found->second.begin(),
				found->second.end(),
				[](const string& assetId)
				{
					return Is_ValidSoundAssetId(assetId);
				}))
		{
			outStatus = "Valtan combat-object Sound cue event has no valid asset: " + cue.strBindingId;
			return false;
		}

		cue.ResolvedAssetIds = found->second;
	}

	return true;
}

NS_BEGIN(Client)
// 대표 호출 위치 · CValtanCombatObjectSoundCueDocument::Accept_Save
// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
std::filesystem::path CValtanCombatObjectSoundCueDocument::Resolve_Path()
{
	return CProjectDataRoot::Resolve(
		std::filesystem::path(L"Animation") / L"Authored" / L"Valtan" / L"Valtan.combatobjectsoundcues.json");
}

// 대표 호출 위치 · CValtanCombatObjectSoundCueDocument::Load_Source
// CProjectDataRoot::Resolve에 처리를 맡기고 그 반환값을 호출자에게 전달한다.
std::filesystem::path CValtanCombatObjectSoundCueDocument::Resolve_CombatObjectProductPath()
{
	return CProjectDataRoot::Resolve(std::filesystem::path(L"Encounters") / L"Valtan" / L"ValtanCombatObjects.json");
}

// 대표 호출 위치 · CValtanCombatObjectSoundCueDocument::Load_Source
// 전투 오브젝트 사운드 큐 JSON을 검증하고 발생원·재생 항목을 해석한다.
bool_t CValtanCombatObjectSoundCueDocument::Parse_Text(
	const string_view cueText,
	const string_view combatObjectProductText,
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& inOutDocument,
	string& outStatus)
{
	DATA_JSON_PARSE_LIMITS limits{};
	limits.iMaximumBytes = 1024u * 1024u;
	limits.iMaximumDepth = 12u;
	limits.iMaximumValues = 32768u;
	DATA_JSON_VALUE productRoot;
	string parseError;

	// 판단 1. Read_ExactUnsigned도 productRoot를 사용하므로 먼저 Parse의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!CDataJson::Parse(combatObjectProductText, productRoot, parseError, limits) ||
		!Is_ExactObject(productRoot, {"schema", "formatVersion", "encounterId", "objects"}))
	{
		outStatus = "Valtan combat-object Product JSON is malformed: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* productSchema = productRoot.Find("schema");
	const DATA_JSON_VALUE* encounter = productRoot.Find("encounterId");
	const DATA_JSON_VALUE* objects = productRoot.Find("objects");

	// 판단 2. 뒤의 JSON 접근은 문자열 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (nullptr == productSchema || !productSchema->Is_String() || PRODUCT_SCHEMA != productSchema->Get_String() ||
		!Read_ExactUnsigned(productRoot, "formatVersion", FORMAT_VERSION) || nullptr == encounter ||
		!encounter->Is_String() || ENCOUNTER_ID != encounter->Get_String() || nullptr == objects ||
		!objects->Is_Array() || objects->Get_Array().empty())
	{
		outStatus = "Valtan combat-object Product header is invalid.";
		return false;
	}

	unordered_set<string> productSources;

	// 판단 3. objects->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& object : objects->Get_Array())
	{
		string archetypeId;
		const DATA_JSON_VALUE* hits = object.Find("hits");

		// 판단 3-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 hits의 JSON 형식을 먼저 확인한다.
		if (!Read_StableString(object, "combatObjectArchetypeId", archetypeId) || nullptr == hits || !hits->Is_Array())
		{
			outStatus = "Valtan combat-object Product source is invalid.";
			return false;
		}

		// 판단 3-2. hits->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& hit : hits->Get_Array())
		{
			string hitId;

			// 판단 3-2-1. productSources의 삽입 결과로 같은 키의 두 번째 등장을 구별한다. 중복이면 false를 반환한다.
			if (!Read_StableString(hit, "hitId", hitId) ||
				!productSources.insert(Make_SourceKey(archetypeId, hitId)).second)
			{
				outStatus = "Valtan combat-object Product hit identity is missing or duplicate.";
				return false;
			}
		}

		const DATA_JSON_VALUE* presentationEvents = object.Find("presentationEvents");

		// 판단 3-3. presentationEvents의 참조를 얻은 경우에만 멤버 Is_Array에 접근한다.
		if (nullptr != presentationEvents)
		{
			// 판단 3-3-1. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 presentationEvents의 JSON 형식을 먼저 확인한다.
			if (!presentationEvents->Is_Array())
			{
				outStatus = "Valtan combat-object Product presentation events are invalid.";
				return false;
			}

			// 판단 3-3-2. presentationEvents->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
			for (const DATA_JSON_VALUE& presentationEvent : presentationEvents->Get_Array())
			{
				string presentationEventId;

				if (!Read_StableString(presentationEvent, "presentationEventId", presentationEventId) ||
					!productSources.insert(Make_SourceKey(archetypeId, presentationEventId)).second)
				{
					outStatus = "Valtan combat-object Product event identity is missing or duplicate.";
					return false;
				}
			}
		}
	}

	DATA_JSON_VALUE cueRoot;
	parseError.clear();

	if (!CDataJson::Parse(cueText, cueRoot, parseError, limits) ||
		!Is_ExactObject(cueRoot, {"schema", "formatVersion", "ownerArchetypeId", "cues"}))
	{
		outStatus = "Valtan combat-object Sound cue JSON is malformed: " + parseError;
		return false;
	}

	const DATA_JSON_VALUE* cueSchema = cueRoot.Find("schema");
	const DATA_JSON_VALUE* owner = cueRoot.Find("ownerArchetypeId");
	const DATA_JSON_VALUE* cues = cueRoot.Find("cues");

	if (nullptr == cueSchema || !cueSchema->Is_String() || SCHEMA != cueSchema->Get_String() ||
		!Read_ExactUnsigned(cueRoot, "formatVersion", FORMAT_VERSION) || nullptr == owner || !owner->Is_String() ||
		OWNER_ARCHETYPE_ID != owner->Get_String() || nullptr == cues || !cues->Is_Array() ||
		cues->Get_Array().empty() || cues->Get_Array().size() > MAX_CUE_COUNT)
	{
		outStatus = "Valtan combat-object Sound cue header is invalid.";
		return false;
	}

	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT staged;
	staged.iFormatVersion = FORMAT_VERSION;
	staged.strOwnerArchetypeId = string(OWNER_ARCHETYPE_ID);
	staged.Cues.reserve(cues->Get_Array().size());
	unordered_set<string> bindingIds;
	unordered_set<string> boundSources;

	for (const DATA_JSON_VALUE& value : cues->Get_Array())
	{
		const bool_t bHasHitId = nullptr != value.Find("hitId");
		const bool_t bHasPresentationEventId = nullptr != value.Find("presentationEventId");

		// 예외 1. 전투 객체 음향 하나는 타격 ID와 연출 이벤트 ID 중 정확히 하나만 소유한다. 둘 다 있거나 둘 다 없으면
		// 즉시 거절한다.
		// 예외 2. 소유 이벤트를 고른 뒤에는 그 종류의 바인딩·객체·뱅크·음원 키와 선택 오프셋만 허용한다.
		if (bHasHitId == bHasPresentationEventId ||
			!Is_ExactObject(
				value,
				bHasHitId
					? initializer_list<
						  const char_t*>{"bindingId", "combatObjectArchetypeId", "hitId", "soundBank", "soundEvent"}
					: initializer_list<
						  const char_t*>{"bindingId", "combatObjectArchetypeId", "presentationEventId", "soundBank", "soundEvent"},
				{"playbackOffsetMs"}))
		{
			outStatus = "Valtan combat-object Sound cue must own exactly one of hitId or presentationEventId.";
			return false;
		}

		VALTAN_COMBAT_OBJECT_SOUND_CUE cue;

		if (const DATA_JSON_VALUE* offset = value.Find("playbackOffsetMs"))
		{
			// 판단 4. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 offset의 JSON 형식을 먼저 확인한다.
			if (!offset->Is_Number() || !std::isfinite(offset->Get_Number()) || offset->Get_Number() < 0.0 ||
				offset->Get_Number() > 600000.0 || std::floor(offset->Get_Number()) != offset->Get_Number())
			{
				outStatus = "Valtan combat-object Sound playbackOffsetMs must be an integer from 0 to 600000.";
				return false;
			}

			cue.iPlaybackOffsetMs = static_cast<uint32_t>(offset->Get_Number());
		}

		// 예외 1. 바인딩과 전투 객체 ID, 앞에서 선택한 타격 또는 연출 이벤트 ID를 안정 문자열로 읽어야 한다.
		// 예외 2. 뱅크·음원 ID와 중복 바인딩도 검사한다. 필요한 값을 읽지 못하면 나머지를 확정하지 않고 큐 판독이 실패한다.
		if (!Read_StableString(value, "bindingId", cue.strBindingId) ||
			!Read_StableString(value, "combatObjectArchetypeId", cue.strCombatObjectArchetypeId) ||
			(bHasHitId ? !Read_StableString(value, "hitId", cue.strHitId)
					   : !Read_StableString(value, "presentationEventId", cue.strPresentationEventId)) ||
			!Read_StableString(value, "soundBank", cue.strSoundBank) ||
			!Read_StableString(value, "soundEvent", cue.strSoundEvent) || SOUND_BANK != cue.strSoundBank ||
			!bindingIds.insert(cue.strBindingId).second)
		{
			outStatus = "Valtan combat-object Sound cue identity is invalid.";
			return false;
		}

		const string sourceKey = Make_SourceKey(cue.strCombatObjectArchetypeId, Resolve_SourceId(cue));

		if (!productSources.contains(sourceKey) || !boundSources.insert(sourceKey).second)
		{
			outStatus = "Valtan combat-object Sound cue source is missing or duplicate: " + cue.strBindingId;
			return false;
		}

		staged.Cues.push_back(std::move(cue));
	}

	std::sort(
		staged.Cues.begin(),
		staged.Cues.end(),
		[](const VALTAN_COMBAT_OBJECT_SOUND_CUE& left, const VALTAN_COMBAT_OBJECT_SOUND_CUE& right)
		{
			return tuple(left.strCombatObjectArchetypeId, Resolve_SourceId(left), left.strBindingId) <
				   tuple(right.strCombatObjectArchetypeId, Resolve_SourceId(right), right.strBindingId);
		});
	staged.strSourceBytes = string(cueText);
	inOutDocument = std::move(staged);
	outStatus = "Parsed " + std::to_string(inOutDocument.Cues.size()) +
				" Server-event-qualified Valtan combat-object Sound cue(s).";

	return true;
}

// 대표 호출 위치 · ValtanActionWorkbench.cpp의 CValtanActionWorkbench::Reload_Canonical
// 원본 사운드 큐 문서를 파일에서 읽어 편집의 기준 상태로 준비한다.
bool_t CValtanCombatObjectSoundCueDocument::Load_Source(
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& inOutDocument, string& outStatus)
{
	const std::filesystem::path cuePath = Resolve_Path();
	const std::filesystem::path productPath = Resolve_CombatObjectProductPath();
	string cueText;
	string productText;

	// 판단 1. Parse_Text도 cueText를 사용하므로 먼저 Read_File의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Read_File(cuePath, cueText))
	{
		outStatus = "Missing Valtan combat-object Sound cue document: " + cuePath.string();
		return false;
	}

	if (!Read_File(productPath, productText))
	{
		outStatus = "Missing Valtan combat-object Product document: " + productPath.string();
		return false;
	}

	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT staged;

	if (!Parse_Text(cueText, productText, staged, outStatus))
	{
		return false;
	}

	if (!Validate_CatalogAssets(staged, outStatus))
	{
		return false;
	}

	inOutDocument = std::move(staged);

	return true;
}

// 호출 위치 · ValtanActionWorkbench_Details.cpp의 CValtanActionWorkbench::Render_CombatObjectSoundDetails
// 선택된 전투 오브젝트 사운드 큐에 편집한 필드를 반영한다.
bool_t CValtanCombatObjectSoundCueDocument::Update_CueDraft(
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document,
	const string& bindingId,
	const string& soundEvent,
	const uint32_t playbackOffsetMs,
	string& status)
{
	// 판단 1. 문서와 실행 객체를 다시 연결할 때 사용할 식별자인지 검사한다. 검증을 통과한 ID만 다음 단계에 넘긴다.
	if (document.strSourceBytes.empty() || !Is_StableId(soundEvent) || playbackOffsetMs > 600000u)
	{
		status = "Combat-object Sound baseline or event/offset is invalid; draft preserved.";
		return false;
	}

	auto candidate = document;
	const auto found = std::find_if(
		candidate.Cues.begin(),
		candidate.Cues.end(),
		[&](const auto& cue)
		{
			return cue.strBindingId == bindingId;
		});

	// 판단 2. candidate.Cues의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (found == candidate.Cues.end())
	{
		status = "Combat-object Sound binding no longer exists; draft preserved.";
		return false;
	}

	if (found->strSoundEvent == soundEvent && found->iPlaybackOffsetMs == playbackOffsetMs)
	{
		status = "Combat-object Sound is unchanged.";
		return true;
	}

	found->strSoundEvent = soundEvent;
	found->iPlaybackOffsetMs = playbackOffsetMs;
	string product;
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT staged;

	if (!Read_File(Resolve_CombatObjectProductPath(), product) ||
		!Parse_Text(Serialize_Document(candidate), product, staged, status) || !Validate_CatalogAssets(staged, status))
	{
		return false;
	}

	staged.strSourceBytes = document.strSourceBytes;
	staged.iDraftGeneration = document.iDraftGeneration + 1u;
	staged.bDraftDirty = true;
	document = std::move(staged);
	status = "Combat-object Sound draft changed. Save & Publish applies the event and source offset.";

	return true;
}

// 대표 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Save_Reload
// 초안 세대를 기록하고 변경이 있으면 원본 바이트와 검증된 후보를 분리해 제공한다. 깨끗한 초안은 교체 없이 성공한다.
bool_t CValtanCombatObjectSoundCueDocument::Prepare_Save(
	const VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document,
	string& baseline,
	string& candidate,
	uint64_t& generation,
	string& status)
{
	baseline.clear();
	candidate.clear();
	generation = document.iDraftGeneration;

	if (!document.bDraftDirty)
	{
		return true;
	}

	if (document.strSourceBytes.empty())
	{
		status = "Combat-object Sound Save baseline is unavailable.";
		return false;
	}

	// 판단 1. Serialize_Document도 document를 사용하므로 먼저 Validate_SourceDraft의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Validate_SourceDraft(document, status))
	{
		return false;
	}

	baseline = document.strSourceBytes;
	candidate = Serialize_Document(document);

	return true;
}

// 호출 위치 · ValtanActionWorkbench_Publish.cpp의 CValtanActionWorkbench::Accept_PendingSaveOwners
// 저장이 성공한 후보를 편집기의 현재 기준 상태로 채택한다.
bool_t CValtanCombatObjectSoundCueDocument::Accept_Save(
	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document,
	const uint64_t generation,
	const string& candidate,
	string& status)
{
	// 판단 1. 비동기 저장 완료 시 편집 세대와 현재 직렬화 결과를 함께 대조한다. 그 사이 바뀐 전투 오브젝트 사운드
	// 편집은 저장된 것으로 표시하지 않는다.
	if (document.iDraftGeneration != generation || Serialize_Document(document) != candidate)
	{
		status = "Combat-object Sound draft changed while Save completed; local edits preserved.";
		return false;
	}

	string disk;

	if (!Read_File(Resolve_Path(), disk) || disk != candidate)
	{
		status = "Saved combat-object Sound bytes changed before accept; draft preserved.";
		return false;
	}

	document.strSourceBytes = candidate;
	document.bDraftDirty = false;
	status = "Accepted saved combat-object Sound owner generation.";

	return true;
}

// 호출 위치 · CValtanCombatObjectSoundCueDocument::Prepare_Save
// 현재 소스 초안이 카탈로그 참조와 문서 저장 조건을 충족하는지 검사한다.
bool_t CValtanCombatObjectSoundCueDocument::Validate_SourceDraft(
	const VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document, string& outStatus)
{
	string productText;

	if (!Read_File(Resolve_CombatObjectProductPath(), productText))
	{
		outStatus = "Missing Valtan combat-object Product document.";
		return false;
	}

	VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT staged;

	// 판단 1. std::to_string도 staged를 사용하므로 먼저 Validate_CatalogAssets의 결과를 확인한다. 이 경우에는 false를 반환한다.
	if (!Parse_Text(Serialize_Document(document), productText, staged, outStatus) ||
		!Validate_CatalogAssets(staged, outStatus))
	{
		return false;
	}

	outStatus = "Validated " + std::to_string(staged.Cues.size()) + " Server-event-qualified Valtan Sound cue(s).";

	return true;
}

// 호출 위치 · CValtanCombatObjectSoundCueDocument::Save_Source
// 원본 파일 교체에 필요한 후보·백업 상태를 준비하고 교체 절차를 시작한다.
bool_t CValtanCombatObjectSoundCueDocument::Begin_SourceReplacement(
	const VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document,
	VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT& transaction,
	string& outStatus)
{
	(void)document;
	(void)transaction;
	outStatus =
		"Direct combat-object Sound source replacement is retired: this file is part of immutable presentation M and must be committed by the canonical typed owner transaction.";

	return false;
#if 0
	// 판단 1. 이미 진행 중인 원본 교체가 있으면 새 교체를 겹치지 않는다. 초안·목적 경로를 확인한 뒤에만 실패 시
	// 복구할 거래 상태를 만든다.
	if (transaction.bActive)
	{
		outStatus = "Valtan Sound cue source replacement is already active.";
		return false;
	}
	if (!Validate_SourceDraft(document, outStatus))
		return false;
	const std::filesystem::path destination = Resolve_Path();
	if (destination.empty())
	{
		outStatus = "Valtan combat-object Sound cue destination is unresolved.";
		return false;
	}
	error_code directoryError;
	std::filesystem::create_directories(destination.parent_path(), directoryError);
	if (directoryError)
	{
		outStatus = "Could not create Valtan Sound cue directory: " +
			directoryError.message();
		return false;
	}
	const wstring suffix = Make_TransactionSuffix();
	std::filesystem::path temporary = destination;
	temporary += L".stage" + suffix;
	std::filesystem::path rollback = destination;
	rollback += L".rollback" + suffix;
	error_code cleanupError;
	std::filesystem::remove(temporary, cleanupError);
	std::filesystem::remove(rollback, cleanupError);
	if (!Write_StagedSource(temporary, Serialize_Document(document), outStatus))
		return false;

	cleanupError.clear();
	const bool_t hadPrevious =
		std::filesystem::is_regular_file(destination, cleanupError);
	const bool_t destinationExists =
		std::filesystem::exists(destination, cleanupError);
	if (cleanupError || (destinationExists && !hadPrevious))
	{
		std::filesystem::remove(temporary, cleanupError);
		outStatus =
			"Valtan Sound cue destination is not a replaceable regular file.";
		return false;
	}
	if (hadPrevious && !CopyFileW(destination.c_str(), rollback.c_str(), TRUE))
	{
		const DWORD error = GetLastError();
		std::filesystem::remove(temporary, cleanupError);
		outStatus = "Valtan Sound cue rollback copy failed (Win32 " +
			std::to_string(error) + "); previous source preserved.";
		return false;
	}
	if (!MoveFileExW(temporary.c_str(), destination.c_str(),
			MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
	{
		const DWORD error = GetLastError();
		std::filesystem::remove(temporary, cleanupError);
		std::filesystem::remove(rollback, cleanupError);
		outStatus = "Valtan Sound cue recoverable replace failed (Win32 " +
			std::to_string(error) + "); previous source preserved.";
		return false;
	}
	transaction.Destination = destination;
	transaction.Rollback = rollback;
	transaction.bHadPrevious = hadPrevious;
	transaction.bActive = true;
	outStatus = "Prepared " + std::to_string(document.Cues.size()) +
		" recoverable Server-event-qualified Valtan Sound cue(s).";
	return true;
#endif
}

// 호출 위치 · CValtanCombatObjectSoundCueDocument::Save_Source
bool_t CValtanCombatObjectSoundCueDocument::Commit_SourceReplacement(
	VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT& transaction, string& outStatus)
{
	// 판단 1. 준비한 전투 오브젝트 사운드 저작본의 파일 교체를 확정한다.
	if (!transaction.bActive || transaction.Destination.empty())
	{
		outStatus = "No active Valtan Sound cue source replacement to commit.";
		return false;
	}

	const string rollbackPath = transaction.Rollback.string();
	error_code cleanupError;

	if (transaction.bHadPrevious)
	{
		std::filesystem::remove(transaction.Rollback, cleanupError);
	}

	transaction = {};

	if (cleanupError)
	{
		outStatus =
			"Valtan Sound cue source was committed; rollback-copy cleanup was deferred: " + cleanupError.message() +
			" (" + rollbackPath + ").";
		return true;
	}

	outStatus = "Committed Valtan Sound cue source replacement.";

	return true;
}

// 호출 위치 · CValtanCombatObjectSoundCueDocument::Save_Source
bool_t CValtanCombatObjectSoundCueDocument::Rollback_SourceReplacement(
	VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT& transaction, string& outStatus)
{
	// 판단 1. 원본 교체가 실패하면 해당 트랜잭션의 이전 파일·편집 상태를 복구한다.
	if (!transaction.bActive || transaction.Destination.empty())
	{
		outStatus = "No active Valtan Sound cue source replacement to roll back.";
		return false;
	}

	if (transaction.bHadPrevious)
	{
		if (transaction.Rollback.empty() || !MoveFileExW(
												transaction.Rollback.c_str(),
												transaction.Destination.c_str(),
												MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			outStatus = "Valtan Sound cue rollback failed (Win32 " + std::to_string(GetLastError()) +
						"); recovery copy remains at " + transaction.Rollback.string() + ".";
			return false;
		}
	}
	else
	{
		const bool_t removed = DeleteFileW(transaction.Destination.c_str());
		const DWORD error = removed ? ERROR_SUCCESS : GetLastError();

		if (!removed && ERROR_FILE_NOT_FOUND != error)
		{
			outStatus = "Valtan Sound cue rollback could not remove the newly created source (Win32 " +
						std::to_string(error) + ").";
			return false;
		}
	}

	transaction = {};
	outStatus = "Restored the previous Valtan Sound cue source.";

	return true;
}

// 전투 오브젝트 음향 변경을 임시 교체 트랜잭션에 준비하고 커밋 결과와 저장한 큐 수를 상태에 전달한다.
bool_t CValtanCombatObjectSoundCueDocument::Save_Source(
	const VALTAN_COMBAT_OBJECT_SOUND_CUE_DOCUMENT& document, string& outStatus)
{
	VALTAN_COMBAT_OBJECT_SOUND_CUE_SOURCE_REPLACEMENT transaction;

	// 판단 1. 원본 대체 준비가 성공해야 커밋한다. 실제 교체 결과까지 확인한 뒤 저장 성공을 반환하므로 임시 후보
	// 작성만으로 성공 처리되지 않는다.
	if (!Begin_SourceReplacement(document, transaction, outStatus))
	{
		return false;
	}

	string commitStatus;

	if (!Commit_SourceReplacement(transaction, commitStatus))
	{
		string rollbackStatus;
		(void)Rollback_SourceReplacement(transaction, rollbackStatus);
		outStatus = "Valtan Sound cue commit failed: " + commitStatus + " " + rollbackStatus;
		return false;
	}

	outStatus = "Saved " + std::to_string(document.Cues.size()) + " Server-event-qualified Valtan Sound cue(s). " +
				commitStatus;

	return true;
}
NS_END
