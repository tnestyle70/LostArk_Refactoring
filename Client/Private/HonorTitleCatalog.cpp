#include "HonorTitleCatalog.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"
#include <Windows.h>

static vector<Client::HONOR_TITLE_ENTRY> g_Titles;
static Client::HONOR_TITLE_STRINGS g_Strings;

// 호출 위치 · ReadText
// strUtf8가 비어 있는 경우 true를 반환한다.
static bool_t ConvertUtf8ToWide(const string& strUtf8, wstring& outWide)
{
	outWide.clear();

	if (strUtf8.empty())
	{
		return true;
	}

	const int32_t iLength = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, strUtf8.c_str(), -1, nullptr, 0);

	if (iLength <= 1)
	{
		return false;
	}

	outWide.assign(static_cast<size_t>(iLength - 1), L'\0');
	::MultiByteToWideChar(CP_UTF8, 0, strUtf8.c_str(), -1, outWide.data(), iLength);

	return true;
}

// 호출 위치 · CHonorTitleCatalog::Load
// pKey로 지정한 JSON 값을 문자열 형식으로 읽는다.
static bool_t ReadText(const DATA_JSON_VALUE& Object, const char* pKey, wstring& outText)
{
	const DATA_JSON_VALUE* pText = Object.Find(pKey);

	return nullptr != pText && pText->Is_String() && ConvertUtf8ToWide(pText->Get_String(), outText);
}

NS_BEGIN(Client)
// 호출 위치 · MainApp.cpp의 CMainApp::Ready_Catalogs
// Text를 JSON 값 Root으로 해석한다. 결과의 "schema", "formatVersion", "strings" 필드를 확인한다.
bool_t CHonorTitleCatalog::Load(string& outStatus)
{
	const filesystem::path DataPath = CProjectDataRoot::Resolve(L"Titles/HonorTitles.json");
	ifstream Stream(DataPath, ios::binary);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (DataPath.empty() || !Stream.is_open())
	{
		outStatus = "Missing honor title document Data/Titles/HonorTitles.json";
		return false;
	}

	const string Text((istreambuf_iterator<char>(Stream)), istreambuf_iterator<char>());
	DATA_JSON_VALUE Root;
	string Error;

	// 판단 2. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!CDataJson::Parse(Text, Root, Error) || !Root.Is_Object())
	{
		outStatus = "HonorTitles.json parse failed: " + Error;
		return false;
	}

	const DATA_JSON_VALUE* pSchema = Root.Find("schema");
	const DATA_JSON_VALUE* pVersion = Root.Find("formatVersion");

	if (nullptr == pSchema || !pSchema->Is_String() || "lostark.honor-titles" != pSchema->Get_String() ||
		nullptr == pVersion || !pVersion->Is_Number() || 1.0 != pVersion->Get_Number())
	{
		outStatus = "HonorTitles.json header is not lostark.honor-titles formatVersion 1";
		return false;
	}

	/* Staged first: a document that fails halfway leaves the previous set in place. */
	HONOR_TITLE_STRINGS stagedStrings;
	const DATA_JSON_VALUE* pStrings = Root.Find("strings");

	if (nullptr == pStrings || !pStrings->Is_Object() ||
		!ReadText(*pStrings, "windowTitle", stagedStrings.strWindowTitle) ||
		!ReadText(*pStrings, "apply", stagedStrings.strApply) ||
		!ReadText(*pStrings, "remove", stagedStrings.strRemove) ||
		!ReadText(*pStrings, "current", stagedStrings.strCurrent) ||
		!ReadText(*pStrings, "using", stagedStrings.strUsing) ||
		!ReadText(*pStrings, "change", stagedStrings.strChange) || !ReadText(*pStrings, "none", stagedStrings.strNone))
	{
		outStatus = "HonorTitles.json strings block is incomplete";
		return false;
	}

	const DATA_JSON_VALUE* pTitles = Root.Find("titles");

	// 판단 3. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pTitles의 JSON 형식을 먼저 확인한다.
	if (nullptr == pTitles || !pTitles->Is_Array())
	{
		outStatus = "HonorTitles.json has no titles array";
		return false;
	}

	vector<HONOR_TITLE_ENTRY> staged;

	// 판단 4. staged에 넣을 값은 pTitles->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& Value : pTitles->Get_Array())
	{
		const DATA_JSON_VALUE* pId = Value.Is_Object() ? Value.Find("titleId") : nullptr;
		HONOR_TITLE_ENTRY Entry{};

		// 판단 4-1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 pId의 JSON 형식을 먼저 확인한다.
		if (nullptr == pId || !pId->Is_Number() || pId->Get_Number() < 1.0 || !ReadText(Value, "name", Entry.strName) ||
			Entry.strName.empty())
		{
			outStatus = "HonorTitles.json carries an invalid title row";
			return false;
		}

		Entry.iTitleId = static_cast<LostArk::Shared::HONOR_TITLE_ID>(pId->Get_Number());

		for (const HONOR_TITLE_ENTRY& Existing : staged)
		{
			if (Existing.iTitleId == Entry.iTitleId)
			{
				outStatus = "HonorTitles.json repeats title id " + std::to_string(Entry.iTitleId);
				return false;
			}
		}

		staged.push_back(std::move(Entry));
	}

	// 판단 5. staged에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (staged.empty())
	{
		outStatus = "HonorTitles.json lists no titles";
		return false;
	}

	g_Titles = std::move(staged);
	g_Strings = std::move(stagedStrings);
	outStatus = "Loaded " + std::to_string(g_Titles.size()) + " honor titles";

	return true;
}

// 호출 위치 · CHonorTitleWindowView::Row_Count(HonorTitleWindowView.cpp)
// g_Titles에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
const vector<HONOR_TITLE_ENTRY>& CHonorTitleCatalog::Get_Titles()
{
	return g_Titles;
}

// 호출 위치 · CHonorTitleCatalog::Find_Name
// LostArk::Shared::INVALID_HONOR_TITLE_ID 값이 iTitleId와 같은 경우 nullptr를 반환한다. g_Titles를 순회해 조건에 맞는 항목의 &Entry를 반환한다. 찾지 못하면 nullptr다.
const Client::HONOR_TITLE_ENTRY* CHonorTitleCatalog::Find(const LostArk::Shared::HONOR_TITLE_ID iTitleId)
{
	if (LostArk::Shared::INVALID_HONOR_TITLE_ID == iTitleId)
	{
		return nullptr;
	}

	// 판단 1. g_Titles의 항목이 조건을 만족하면 &Entry을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const HONOR_TITLE_ENTRY& Entry : g_Titles)
	{
		if (Entry.iTitleId == iTitleId)
		{
			return &Entry;
		}
	}

	return nullptr;
}

// 대표 호출 위치 · CharacterInfoWindowView.cpp의 CCharacterInfoWindowView::Update
// pEntry가 유효한 경우 &pEntry->strName를 반환한다. 그 밖에는 nullptr를 반환한다.
const wstring* CHonorTitleCatalog::Find_Name(const LostArk::Shared::HONOR_TITLE_ID iTitleId)
{
	const HONOR_TITLE_ENTRY* pEntry = Find(iTitleId);

	return nullptr != pEntry ? &pEntry->strName : nullptr;
}

// 호출 위치 · CCharacterInfoWindowView::Render_Text(CharacterInfoWindowView.cpp)
// g_Strings에 보관한 현재 값을 호출자가 조회할 수 있도록 반환한다.
const HONOR_TITLE_STRINGS& CHonorTitleCatalog::Get_Strings()
{
	return g_Strings;
}

NS_END
