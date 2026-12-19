#include "Loading_NpcPlacement.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include <cctype>

NS_BEGIN(Client)

static mutex g_NpcPlacementMutex;
using PRESENTATION_MAP = map<string, Client::NPC_PLACEMENT_PRESENTATION_ENTRY, std::less<>>;
static map<uint32_t, PRESENTATION_MAP> g_PresentationsByLevel;
static string g_strStatus = "NPC placement presentation is not loaded.";

// 호출 위치 · CLoading_NpcPlacement::Load
// value가 비어 있는 경우 또는 value.size() 값이 128u 초과인 경우 false를 반환한다. value에 empty를 전달한다.
static bool Is_StableId(const string_view value)
{
	if (value.empty() || value.size() > 128u)
	{
		return false;
	}

	// 판단 1. value의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const unsigned char character : value)
	{
		if (0 == std::isalnum(character) && character != '_' && character != '.' && character != '-')
		{
			return false;
		}
	}

	return true;
}

// 대표 호출 위치 · CLoading_NpcPlacement::Load
// value가 비어 있는 경우 또는 value.size() 값이 64u 초과인 경우 false를 반환한다. value에 empty를 전달한다.
static bool Is_StableClip(const string_view value)
{
	if (value.empty() || value.size() > 64u)
	{
		return false;
	}

	// 판단 1. value의 항목이 조건을 만족하면 false를 반환한다. 끝까지 일치하지 않을 때의 결과는 true이다.
	for (const unsigned char character : value)
	{
		if (0 == std::isalnum(character) && character != '_' && character != '~' && character != '.' &&
			character != '-')
		{
			return false;
		}
	}

	return true;
}

// 호출 위치 · CLoading_NpcPlacement::Load (outClip에 entry.strIdleClip 전달)
// JSON 항목에서 문자열 값을 읽어 outClip에 기록한다.
static bool Read_NullableClip(const Client::DATA_JSON_VALUE* pValue, string& outClip)
{
	outClip.clear();

	// 판단 1. pValue의 멤버 Is_Null에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pValue)
	{
		return false;
	}

	if (pValue->Is_Null())
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
	if (!pValue->Is_String() || !Is_StableClip(pValue->Get_String()))
	{
		return false;
	}

	outClip = pValue->Get_String();

	return true;
}

// 호출 위치 · Find_Document (반환값을 module에 저장)
// 실행 모듈의 전체 경로를 조회하고 NPC 배치 자료를 찾을 기준 디렉터리를 구한다.
static std::filesystem::path Get_ModuleDirectory()
{
	wchar_t buffer[32768]{};
	const DWORD length = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));

	if (0u == length || length >= std::size(buffer))
	{
		return {};
	}

	return std::filesystem::path(buffer).parent_path();
}

// 호출 위치 · CLoading_NpcPlacement::Load (반환값을 path에 저장)
// std::filesystem::is_regular_file(adjacent) 조건이 맞는 경우 adjacent를 반환한다.
static std::filesystem::path Find_Document(const char_t* pWorldId)
{
	const wstring fileName = std::filesystem::path(string(pWorldId) + ".npcpresentation.json").wstring();
	const std::filesystem::path module = Get_ModuleDirectory();
	const std::filesystem::path adjacent = module / L"DataFiles" / L"World" / fileName;

	if (std::filesystem::is_regular_file(adjacent))
	{
		return adjacent;
	}

	const std::filesystem::path parent = module.parent_path() / L"DataFiles" / L"World" / fileName;

	return std::filesystem::is_regular_file(parent) ? parent : adjacent;
}

// 호출 위치 · CLoader::Ready_For_CharacterSelect(Loader.cpp)
// 유효한 레벨 인덱스에서만 NPC 배치 리소스의 레벨별 준비 상태를 잠금 아래 갱신한다.
void CLoading_NpcPlacement::Begin_LevelLoad(const uint32_t iLevelIndex)
{
	if (iLevelIndex >= ETOUI(LEVEL::END))
	{
		return;
	}

	/* The level loader may still be presenting the currently committed level
	while the next document is parsed on its worker thread.  Keep that committed
	map alive until Load has validated a complete replacement.  Erasing here
	turned a missing/corrupt v2 document into a partial commit and also made a
	failed level transition discard the presentation that was still in use. */
	scoped_lock lock{g_NpcPlacementMutex};
	g_strStatus = "NPC placement presentation load staged; committed data retained.";
}

// 호출 위치 · CLoader::Ready_For_CharacterSelect(Loader.cpp)
// path 경로를 바이너리 스트림 input으로 열어 읽는다.
HRESULT CLoading_NpcPlacement::Load(const uint32_t iLevelIndex, const char_t* pWorldId)
{
	if (iLevelIndex >= ETOUI(LEVEL::END) || nullptr == pWorldId || '\0' == pWorldId[0])
	{
		return E_INVALIDARG;
	}

	const std::filesystem::path path = Find_Document(pWorldId);
	ifstream input(path, std::ios::binary);

	if (!input)
	{
		scoped_lock lock{g_NpcPlacementMutex};

		return Fail_Loading("NPC", g_strStatus, "NPC placement presentation document is missing: " + path.string());
	}

	const string text((std::istreambuf_iterator<char_t>(input)), std::istreambuf_iterator<char_t>());

	DATA_JSON_VALUE root;
	string parseError;

	if (!CDataJson::Parse(text, root, parseError))
	{
		scoped_lock lock{g_NpcPlacementMutex};

		return Fail_Loading("NPC", g_strStatus, "NPC placement presentation parse failed: " + parseError);
	}

	const DATA_JSON_VALUE* pSchema = root.Find("schema");
	const DATA_JSON_VALUE* pVersion = root.Find("formatVersion");
	const DATA_JSON_VALUE* pWorld = root.Find("worldId");
	const DATA_JSON_VALUE* pEntries = root.Find("entries");

	if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != "lostark.npc-placement-presentation" ||
		nullptr == pVersion || !pVersion->Is_Number() || pVersion->Get_Number() != 2.0 || nullptr == pWorld ||
		!pWorld->Is_String() || pWorld->Get_String() != pWorldId || nullptr == pEntries || !pEntries->Is_Array() ||
		4u != root.Get_Object().size())
	{
		scoped_lock lock{g_NpcPlacementMutex};

		return Fail_Loading("NPC", g_strStatus, "NPC placement presentation contract mismatch.");
	}

	PRESENTATION_MAP staged;

	for (const DATA_JSON_VALUE& value : pEntries->Get_Array())
	{
		if (!value.Is_Object() || 4u != value.Get_Object().size())
		{
			scoped_lock lock{g_NpcPlacementMutex};

			return Fail_Loading("NPC", g_strStatus, "NPC placement presentation entry shape is invalid.");
		}

		const DATA_JSON_VALUE* pPlacementId = value.Find("placementId");
		const DATA_JSON_VALUE* pIdleClip = value.Find("idleClip");
		const DATA_JSON_VALUE* pWalkClip = value.Find("walkClip");
		const DATA_JSON_VALUE* pActions = value.Find("actions");
		NPC_PLACEMENT_PRESENTATION_ENTRY entry;

		// 판단 1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pPlacementId의 JSON 형식을 먼저 확인한다.
		if (nullptr == pPlacementId || !pPlacementId->Is_String() || !Is_StableId(pPlacementId->Get_String()) ||
			!Read_NullableClip(pIdleClip, entry.strIdleClip) || !Read_NullableClip(pWalkClip, entry.strWalkClip) ||
			nullptr == pActions || !pActions->Is_Array() || pActions->Get_Array().size() > 32u)
		{
			scoped_lock lock{g_NpcPlacementMutex};

			return Fail_Loading("NPC", g_strStatus, "NPC placement presentation entry is invalid.");
		}

		entry.strPlacementId = pPlacementId->Get_String();

		for (const DATA_JSON_VALUE& actionValue : pActions->Get_Array())
		{
			if (!actionValue.Is_Object() || 5u != actionValue.Get_Object().size())
			{
				scoped_lock lock{g_NpcPlacementMutex};

				return Fail_Loading("NPC", g_strStatus, "NPC placement action shape is invalid.");
			}

			const DATA_JSON_VALUE* pActionId = actionValue.Find("actionId");
			const DATA_JSON_VALUE* pClipName = actionValue.Find("clipName");
			const DATA_JSON_VALUE* pLoop = actionValue.Find("loop");
			const DATA_JSON_VALUE* pPlaybackRate = actionValue.Find("playbackRate");
			const DATA_JSON_VALUE* pBlendSeconds = actionValue.Find("blendSeconds");

			// 판단 1-1. NPC 행동은 지원하는 대기·걷기 ID, 실제 클립·반복 설정과 유효한 재생률·전환 시간을 요구한다.
			// 잘못된 행은 로딩 상태를 잠금 안에서 기록하고 중단한다.
			if (nullptr == pActionId || !pActionId->Is_String() || !Is_StableId(pActionId->Get_String()) ||
				pActionId->Get_String() == "npc.idle" || pActionId->Get_String() == "npc.move.walk" ||
				nullptr == pClipName || !pClipName->Is_String() || !Is_StableClip(pClipName->Get_String()) ||
				nullptr == pLoop || !pLoop->Is_Boolean() || nullptr == pPlaybackRate || !pPlaybackRate->Is_Number() ||
				nullptr == pBlendSeconds || !pBlendSeconds->Is_Number() ||
				!std::isfinite(pPlaybackRate->Get_Number()) || pPlaybackRate->Get_Number() < 0.1 ||
				pPlaybackRate->Get_Number() > 4.0 || !std::isfinite(pBlendSeconds->Get_Number()) ||
				pBlendSeconds->Get_Number() < 0.0 || pBlendSeconds->Get_Number() > 2.0)
			{
				scoped_lock lock{g_NpcPlacementMutex};

				return Fail_Loading("NPC", g_strStatus, "NPC placement action is invalid.");
			}

			NPC_PLACEMENT_ACTION_BINDING action;
			action.strActionId = pActionId->Get_String();
			action.strClipName = pClipName->Get_String();
			action.isLoop = pLoop->Get_Boolean();
			action.fPlaybackRate = static_cast<f32_t>(pPlaybackRate->Get_Number());
			action.fBlendSeconds = static_cast<f32_t>(pBlendSeconds->Get_Number());

			const string actionId = action.strActionId;

			if (!entry.ActionBindings.emplace(actionId, std::move(action)).second)
			{
				scoped_lock lock{g_NpcPlacementMutex};

				return Fail_Loading("NPC", g_strStatus, "NPC placement action ID is duplicated.");
			}
		}

		const string placementId = entry.strPlacementId;

		if (!staged.emplace(placementId, std::move(entry)).second)
		{
			scoped_lock lock{g_NpcPlacementMutex};

			return Fail_Loading("NPC", g_strStatus, "NPC placement ID is duplicated.");
		}
	}

	scoped_lock lock{g_NpcPlacementMutex};
	g_PresentationsByLevel[iLevelIndex] = std::move(staged);
	g_strStatus = "NPC placement presentation ready.";

	return S_OK;
}

// 호출 위치 · CClientReplication::Apply_WorldEntitySpawn(ClientReplication.cpp)
// iLevelIndex를 키로 g_PresentationsByLevel에서 대응 항목을 찾는다.
bool_t CLoading_NpcPlacement::Try_Get_Presentation(
	const uint32_t iLevelIndex, const string_view placementId, NPC_PLACEMENT_PRESENTATION_ENTRY& outEntry)
{
	// 판단 1. 빈 ID로는 대상을 지정할 수 없다. 이 경우에는 false를 반환한다.
	if (placementId.empty())
	{
		return false;
	}

	scoped_lock lock{g_NpcPlacementMutex};
	const auto level = g_PresentationsByLevel.find(iLevelIndex);

	// 판단 2. g_PresentationsByLevel의 끝 반복자는 실제 항목을 가리키지 않는다. 이때는 false를 반환한다.
	if (level == g_PresentationsByLevel.end())
	{
		return false;
	}

	const auto entry = level->second.find(placementId);

	if (entry == level->second.end())
	{
		return false;
	}

	outEntry = entry->second;

	return true;
}

// 호출 위치 · CLoader::Ready_For_CharacterSelect(Loader.cpp)
// g_strStatus 값을 돌려주어 호출 측이 이 객체 또는 모듈의 현재 기준을 읽게 한다.
const string& CLoading_NpcPlacement::Get_Status()
{
	scoped_lock lock{g_NpcPlacementMutex};

	return g_strStatus;
}

NS_END
