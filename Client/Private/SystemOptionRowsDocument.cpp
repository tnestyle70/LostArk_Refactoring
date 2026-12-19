#include "SystemOptionRowsDocument.h"
#include "Client_StdDefines.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"

// 호출 위치 · Read_Text
// strUtf8가 비어 있는 경우 true를 반환한다.
static bool_t ConvertUtf8ToWide(const string& strUtf8, wstring& outWide)
{
	outWide.clear();

	if (strUtf8.empty())
	{
		return true;
	}

	const int32_t iLength = ::MultiByteToWideChar(CP_UTF8, 0, strUtf8.c_str(), -1, nullptr, 0);

	if (iLength <= 1)
	{
		return false;
	}

	outWide.assign(static_cast<size_t>(iLength - 1), L'\0');
	::MultiByteToWideChar(CP_UTF8, 0, strUtf8.c_str(), -1, outWide.data(), iLength);

	return true;
}

// 호출 위치 · CSystemOptionRowsDocument::Load
// pKey로 지정한 JSON 값을 문자열 형식으로 읽는다.
static wstring Read_Text(const Client::DATA_JSON_VALUE& Object, const char* pKey)
{
	const Client::DATA_JSON_VALUE* pValue = Object.Find(pKey);
	wstring strWide;

	// 판단 1. pValue의 JSON 태그를 검사한 뒤 Get_String로 값을 읽는다.
	if (nullptr != pValue && pValue->Is_String())
	{
		(void)ConvertUtf8ToWide(pValue->Get_String(), strWide);
	}

	return strWide;
}

// 호출 위치 · CSystemOptionRowsDocument::Load
// pValue가 유효한 경우 그리고 pValue가 JSON 문자열인 경우 pValue->Get_String()를 반환한다. 그 밖에는 string()를 반환한다.
static string Read_String(const Client::DATA_JSON_VALUE& Object, const char* pKey)
{
	const Client::DATA_JSON_VALUE* pValue = Object.Find(pKey);

	return (nullptr != pValue && pValue->Is_String()) ? pValue->Get_String() : string();
}

// 호출 위치 · CSystemOptionRowsDocument::Load
// pValue가 유효한 경우 그리고 pValue가 JSON 숫자인 경우 static_cast<f32_t>(pValue->Get_Number())를 반환한다. 그 밖에는 fFallback를 반환한다.
static f32_t Read_Number(const Client::DATA_JSON_VALUE& Object, const char* pKey, const f32_t fFallback)
{
	const Client::DATA_JSON_VALUE* pValue = Object.Find(pKey);

	return (nullptr != pValue && pValue->Is_Number()) ? static_cast<f32_t>(pValue->Get_Number()) : fFallback;
}

// 호출 위치 · CSystemOptionRowsDocument::Load
// pValue가 유효한 경우 그리고 pValue가 JSON 숫자인 경우 static_cast<int32_t>(pValue->Get_Number())를 반환한다. 그 밖에는 iFallback를 반환한다.
static int32_t Read_Integer(const Client::DATA_JSON_VALUE& Object, const char* pKey, const int32_t iFallback)
{
	const Client::DATA_JSON_VALUE* pValue = Object.Find(pKey);

	return (nullptr != pValue && pValue->Is_Number()) ? static_cast<int32_t>(pValue->Get_Number()) : iFallback;
}

// 호출 위치 · CSystemOptionRowsDocument::Load
// (nullptr != pValue && pValue->Is_Boolean()) 조건을 만족하는 경우 pValue->Get_Boolean()를 반환한다. 그 밖에는 bFallback를 반환한다.
static bool_t Read_Boolean(const Client::DATA_JSON_VALUE& Object, const char* pKey, const bool_t bFallback)
{
	const Client::DATA_JSON_VALUE* pValue = Object.Find(pKey);

	return (nullptr != pValue && pValue->Is_Boolean()) ? pValue->Get_Boolean() : bFallback;
}

NS_BEGIN(Client)
// Text를 JSON 값 Root으로 해석한다. 결과의 "schema", "tabs" 필드를 확인한다.
bool_t CSystemOptionRowsDocument::Load(string& strOutStatus)
{
	const filesystem::path Path = CProjectDataRoot::Resolve(L"UI/SystemOption/SystemOptionRows.json");
	ifstream Stream(Path, ios::binary);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!Stream.is_open())
	{
		strOutStatus = "SystemOptionRows.json is missing.";
		return false;
	}

	const string Text((istreambuf_iterator<char>(Stream)), istreambuf_iterator<char>());
	DATA_JSON_VALUE Root;
	string Error;

	// 판단 2. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!CDataJson::Parse(Text, Root, Error) || !Root.Is_Object())
	{
		strOutStatus = "SystemOptionRows.json parse failed: " + Error;
		return false;
	}

	const DATA_JSON_VALUE* pSchema = Root.Find("schema");

	if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != "lostark.system-option-rows")
	{
		strOutStatus = "SystemOptionRows.json has an unexpected schema.";
		return false;
	}

	const DATA_JSON_VALUE* pTabs = Root.Find("tabs");

	// 판단 3. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pTabs의 JSON 형식을 먼저 확인한다.
	if (nullptr == pTabs || !pTabs->Is_Array())
	{
		strOutStatus = "SystemOptionRows.json has no tabs array.";
		return false;
	}

	/* Staged: the whole document parses and validates, or nothing changes. */
	vector<SYSTEM_OPTION_TAB> Staged;

	// 판단 4. pTabs->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
	for (const DATA_JSON_VALUE& TabValue : pTabs->Get_Array())
	{
		// 판단 4-1. Read_Integer도 TabValue를 사용하므로 먼저 Read_Boolean의 결과를 확인한다. 이 항목은 건너뛴다.
		if (!TabValue.Is_Object() || !Read_Boolean(TabValue, "included", false))
		{
			continue;
		}

		SYSTEM_OPTION_TAB Tab{};
		Tab.iTabId = Read_Integer(TabValue, "tabId", -1);
		Tab.iCategory = Read_Integer(TabValue, "category", -1);
		Tab.iOrder = Read_Integer(TabValue, "order", 0);
		Tab.strTitle = Read_Text(TabValue, "title");
		Tab.strParentId = Read_String(TabValue, "parentId");
		Tab.strParentLabel = Read_Text(TabValue, "parentLabel");

		if (Tab.iTabId < 0 || Tab.strTitle.empty())
		{
			strOutStatus = "SystemOptionRows.json: a tab has no id or title.";
			return false;
		}

		const DATA_JSON_VALUE* pRows = TabValue.Find("rows");

		// 판단 4-2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pRows의 JSON 형식을 먼저 확인한다.
		if (nullptr == pRows || !pRows->Is_Array())
		{
			strOutStatus = "SystemOptionRows.json: tab " + std::to_string(Tab.iTabId) + " has no rows.";
			return false;
		}

		// 판단 4-3. pRows->Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
		for (const DATA_JSON_VALUE& RowValue : pRows->Get_Array())
		{
			// 판단 4-3-1. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
			if (!RowValue.Is_Object())
			{
				continue;
			}

			SYSTEM_OPTION_ROW Row{};
			Row.strId = Read_String(RowValue, "id");
			Row.iPrimaryKey = Read_Integer(RowValue, "primaryKey", 0);
			Row.iOrder = Read_Integer(RowValue, "order", 0);
			Row.eControl = Parse_Control(Read_String(RowValue, "type"));
			Row.iGroup = Read_Integer(RowValue, "group", 0);
			Row.strSaveTag = Read_String(RowValue, "saveTag");
			Row.strTitle = Read_Text(RowValue, "title");
			Row.strTooltip = Read_Text(RowValue, "tooltip");
			Row.fDefault = Read_Number(RowValue, "default", 0.f);
			Row.fMinimum = Read_Number(RowValue, "minimum", 0.f);
			Row.fMaximum = Read_Number(RowValue, "maximum", 0.f);
			Row.strUnit = Read_Text(RowValue, "unit");
			Row.bShowSliderValue = Read_Boolean(RowValue, "showSliderValue", true);
			Row.iSnapInterval = Read_Integer(RowValue, "snapInterval", -1);
			Row.fWidth = Read_Number(RowValue, "width", 0.f);
			Row.fHeight = Read_Number(RowValue, "height", 0.f);
			Row.bEnabled = Read_Boolean(RowValue, "enabled", true);
			Row.bFavourite = Read_Boolean(RowValue, "favourite", false);

			if (const DATA_JSON_VALUE* pAttach = RowValue.Find("attach"); nullptr != pAttach && pAttach->Is_Object())
			{
				Row.iAttachTarget = Read_Integer(*pAttach, "target", 0);
				Row.iDirection = Read_Integer(*pAttach, "direction", 3);
				Row.fMarginX = Read_Number(*pAttach, "marginX", 0.f);
				Row.fMarginY = Read_Number(*pAttach, "marginY", 0.f);
				Row.fMarginLength = Read_Number(*pAttach, "marginLength", 0.f);
			}

			// 판단 4-3-2. pChoices의 JSON 태그를 검사한 뒤 Get_Array로 값을 읽는다.
			if (const DATA_JSON_VALUE* pChoices = RowValue.Find("choices"); nullptr != pChoices && pChoices->Is_Array())
			{
				// 판단 4-3-2-1. Row.Choices에 넣을 값은 pChoices->Get_Array()의 각 항목에서 가져온다.
				for (const DATA_JSON_VALUE& ChoiceValue : pChoices->Get_Array())
				{
					if (!ChoiceValue.Is_Object())
					{
						continue;
					}

					SYSTEM_OPTION_CHOICE Choice{};
					Choice.strKey = Read_String(ChoiceValue, "key");
					Choice.strText = Read_Text(ChoiceValue, "text");
					Row.Choices.push_back(std::move(Choice));
				}
			}

			if (Row.strId.empty() || 0 == Row.iPrimaryKey)
			{
				strOutStatus =
					"SystemOptionRows.json: tab " + std::to_string(Tab.iTabId) + " has a row without id or primaryKey.";
				return false;
			}

			Tab.Rows.push_back(std::move(Row));
		}

		Staged.push_back(std::move(Tab));
	}

	// 판단 5. Staged에서 처리할 원소가 하나도 없을 때 반환할 값은 false이다. 이 경우 순회를 시작할 필요가 없다.
	if (Staged.empty())
	{
		strOutStatus = "SystemOptionRows.json marks no tab as included.";
		return false;
	}

	std::sort(
		Staged.begin(),
		Staged.end(),
		[](const SYSTEM_OPTION_TAB& a, const SYSTEM_OPTION_TAB& b)
		{
			return a.iOrder < b.iOrder;
		});

	m_Tabs = std::move(Staged);
	strOutStatus = "SystemOptionRows.json loaded: " + std::to_string(m_Tabs.size()) + " tabs.";

	return true;
}

// 대표 호출 위치 · SystemOptionWindowView.cpp의 CSystemOptionWindowView::Render_Text
// m_Tabs를 순회해 조건에 맞는 항목의 &Tab를 반환한다. 찾지 못하면 nullptr다.
const Client::SYSTEM_OPTION_TAB* CSystemOptionRowsDocument::Find_Tab(const int32_t iTabId) const
{
	// 판단 1. m_Tabs의 항목이 조건을 만족하면 &Tab을 돌려준다. 끝까지 일치하지 않을 때의 결과는 nullptr이다.
	for (const SYSTEM_OPTION_TAB& Tab : m_Tabs)
	{
		if (Tab.iTabId == iTabId)
		{
			return &Tab;
		}
	}

	return nullptr;
}

// 호출 위치 · SystemOptionWindowView.cpp의 CSystemOptionWindowView::Refresh_DisplayChoices
// Row.strId가 "combobox_resolution"인 분기에서는 Row.Choices에 Choices를 기록한다.
void CSystemOptionRowsDocument::Set_ResolutionChoices(const vector<SYSTEM_OPTION_CHOICE>& Choices)
{
	for (SYSTEM_OPTION_TAB& Tab : m_Tabs)
	{
		for (SYSTEM_OPTION_ROW& Row : Tab.Rows)
		{
			// 판단 1. 해상도 후보 목록은 설정 화면의 다른 콤보와 공유하지 않는다. 안정적인 행 ID로 해상도 행만 찾아 교체한다.
			if (Row.strId == "combobox_resolution")
			{
				Row.Choices = Choices;
			}
		}
	}
}

// 호출 위치 · CSystemOptionRowsDocument::Load
// 옵션 문서의 컨트롤 이름을 실제 UI 조작 종류로 바꾸고 지원하지 않는 이름은 UNKNOWN으로 반환한다.
Client::SYSTEM_OPTION_CONTROL CSystemOptionRowsDocument::Parse_Control(const string& strName)
{
	// CSystemOptionRowsDocument::Parse_Control의 Entries 표에서 한 행을 구성한다. pName, eControl를 같은 행에서 읽는다.
	struct ENTRY final
	{
		const char* pName;
		SYSTEM_OPTION_CONTROL eControl;
	};
	static const ENTRY Entries[] = {
		{"COMBOBOX", SYSTEM_OPTION_CONTROL::COMBOBOX},
		{"SLIDER", SYSTEM_OPTION_CONTROL::SLIDER},
		{"CHECKBOX", SYSTEM_OPTION_CONTROL::CHECKBOX},
		{"HOTKEY", SYSTEM_OPTION_CONTROL::HOTKEY},
		{"COLOR", SYSTEM_OPTION_CONTROL::COLOR},
		{"SCALE_LIST", SYSTEM_OPTION_CONTROL::SCALE_LIST},
		{"BUTTON", SYSTEM_OPTION_CONTROL::BUTTON},
		{"GROUP_TITLE", SYSTEM_OPTION_CONTROL::GROUP_TITLE},
		{"SUBTITLE", SYSTEM_OPTION_CONTROL::SUBTITLE},
		{"SEPARATOR", SYSTEM_OPTION_CONTROL::SEPARATOR},
		{"TEXT_INPUT", SYSTEM_OPTION_CONTROL::TEXT_INPUT},
		{"TAB_TITLE", SYSTEM_OPTION_CONTROL::TAB_TITLE},
		{"COUNT_LIST", SYSTEM_OPTION_CONTROL::COUNT_LIST},
		{"RADIO_PAIR", SYSTEM_OPTION_CONTROL::RADIO_PAIR},
		{"SPINNER", SYSTEM_OPTION_CONTROL::SPINNER},
	};

	for (const ENTRY& Entry : Entries)
	{
		if (strName == Entry.pName)
		{
			return Entry.eControl;
		}
	}

	return SYSTEM_OPTION_CONTROL::UNKNOWN;
}
NS_END
