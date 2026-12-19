#include "CustomizingIconDocument.h"
#include "Client_StdDefines.h"

// JSON의 object/array/number/string을 검사하고 값으로 읽는다.
#include "DataJson.h"

// 저작 정본 Data 아래 문서 경로를 구한다.
#include "ProjectDataRoot.h"

// 문서 파일 경로를 조합·전달한다.

// 문서 파일의 바이트를 입력 stream으로 읽는다.
// 파일 전체를 모아 JSON parser에 전달한다.

static constexpr const char_t* SCHEMA = "lostark.customizing-icons";
static constexpr const char_t* DOCUMENT = "UI/Customizing/CustomizingIcons.json";
// 한 목록은 최대 512개로 제한해 비정상적인 문서 크기를 거부한다.
static constexpr size_t MAXIMUM_ICONS_PER_LIST = 512;

// 출력은 먼저 비운다. 생략한 key는 빈 목록으로 허용하고, 중간 실패의 임시 출력은 Load가 폐기한다.
// 호출 위치 · CCustomizingIconDocument::Load
static bool_t Read_AssetList(const Client::DATA_JSON_VALUE* pValue, vector<string>& outList, string& outError)
{
	outList.clear();

	// 판단 1. pValue의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pValue)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
	if (!pValue->Is_Array() || pValue->Get_Array().size() > MAXIMUM_ICONS_PER_LIST)
	{
		outError = "icon list is not an array of a sane length";
		return false;
	}

	// 판단 3. outList에 넣을 값은 pValue->Get_Array()의 각 항목에서 가져온다.
	for (const Client::DATA_JSON_VALUE& entry : pValue->Get_Array())
	{
		// 판단 3-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 entry의 JSON 형식을 먼저 확인한다.
		if (!entry.Is_String())
		{
			outError = "icon list holds a non-string entry";
			return false;
		}

		const string& asset = entry.Get_String();

		// 빈 값·.. 포함·colon·선행 slash를 거부해 Resources 상대 ID 형식을 제한한다. 파일 존재까지 확인하지는 않는다.
		if (asset.empty() || asset.find("..") != string::npos || asset.find(':') != string::npos ||
			asset.front() == '/' || asset.front() == '\\')
		{
			outError = "icon asset id is not Resources-relative: " + asset;
			return false;
		}

		outList.push_back(asset);
	}

	return true;
}

NS_BEGIN(Client)
// 호출 위치 · CustomizingView.cpp의 CCustomizingView::Apply_ListIcons
bool_t CCustomizingIconDocument::Load()
{
	const std::filesystem::path path = CProjectDataRoot::Resolve(DOCUMENT);
	ifstream stream(path, std::ios::binary);

	// 판단 1. 읽을 파일을 확보하지 못하면 뒤의 읽기·해석 단계가 사용할 입력이 없다. 이 경우 먼저 반환한다.
	if (!stream.is_open())
	{
		m_strStatus = "cannot open " + path.string();
		return false;
	}

	std::stringstream buffer;
	buffer << stream.rdbuf();

	DATA_JSON_VALUE root;
	string error;

	// 판단 2. 뒤의 JSON 접근은 객체 형태를 전제로 한다. 다른 형식이 들어오면 필드나 원소를 읽기 전에 검사 결과를 반환한다.
	if (!CDataJson::Parse(buffer.str(), root, error) || !root.Is_Object())
	{
		m_strStatus = path.string() + ": " + error;
		return false;
	}

	const DATA_JSON_VALUE* pSchema = root.Find("schema");
	const DATA_JSON_VALUE* pVersion = root.Find("formatVersion");
	const DATA_JSON_VALUE* pClasses = root.Find("classes");

	if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != SCHEMA || nullptr == pVersion ||
		!pVersion->Is_Number() || pVersion->Get_Number() != 1.0 || nullptr == pClasses || !pClasses->Is_Object())
	{
		m_strStatus = path.string() + ": schema, formatVersion or classes is wrong";
		return false;
	}

	// 모든 class 목록을 임시 map에 모아 뒤쪽 행 실패가 기존 목록을 부분 변경하지 않게 한다.
	unordered_map<string, CLASS_ICONS> staged;

	for (const auto& [assetId, value] : pClasses->Get_Object())
	{
		if (assetId.empty() || !value.Is_Object())
		{
			m_strStatus = path.string() + ": class entry is not an object";
			return false;
		}

		CLASS_ICONS icons;

		// 실패 조건 1. 프리셋과 각 자산 슬롯의 목록은 해당 카탈로그에서 모두 읽혀야 한다.
		// 실패 조건 2. 앞의 목록 읽기가 실패하면 뒤 슬롯을 진행하지 않고 현재 경로·자산 ID와 진단을 남긴다.
		if (!Read_AssetList(value.Find("preset"), icons.Presets, error) ||
			!Read_AssetList(value.Find("category1"), icons.FaceShapes, error) ||
			!Read_AssetList(value.Find("costume"), icons.Costumes, error) ||
			!Read_AssetList(value.Find("action"), icons.Actions, error) ||
			!Read_AssetList(value.Find("background"), icons.Backgrounds, error) ||
			!Read_AssetList(value.Find("category4"), icons.HairShapes, error) ||
			!Read_AssetList(value.Find("category9"), icons.EyeIrises, error) ||
			!Read_AssetList(value.Find("category10"), icons.AdornEyeLine, error) ||
			!Read_AssetList(value.Find("category11"), icons.AdornTouch, error) ||
			!Read_AssetList(value.Find("category12"), icons.AdornLip, error))
		{
			m_strStatus = path.string() + " (" + assetId + "): " + error;
			return false;
		}

		staged.emplace(assetId, std::move(icons));
	}

	// 모든 명시적 검사를 통과한 뒤 이전 목록을 교체한다. 이전 Find 결과 포인터는 다시 조회해야 한다.
	m_Classes = std::move(staged);
	m_strStatus = "loaded " + std::to_string(m_Classes.size()) + " classes";

	return true;
}

// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Update_FaceTab
// m_Classes에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const Client::CCustomizingIconDocument::CLASS_ICONS* CCustomizingIconDocument::Find(const string& strAssetId) const
{
	const auto found = m_Classes.find(strAssetId);

	return found == m_Classes.end() ? nullptr : &found->second;
}
NS_END
