#include "CustomizingFaceTextureDocument.h"
#include "Client_StdDefines.h"

// JSON의 object/array/number/string을 검사하고 값으로 읽는다.
#include "DataJson.h"

// 저작 정본 Data 아래 문서 경로를 구한다.
#include "ProjectDataRoot.h"

// 문서 파일 경로를 조합·전달한다.

// 문서 파일의 바이트를 입력 stream으로 읽는다.
// 파일 전체를 모아 JSON parser에 전달한다.

NS_BEGIN(Client)
// CustomizingView가 목록을 준비할 때 호출한다. schema/version·행 구조를 확인하고 texture 파일 자체는 열지 않는다.
// 호출 위치 · CustomizingView.cpp의 CCustomizingView::Apply_ListIcons
bool_t CCustomizingFaceTextureDocument::Load()
{
	const std::filesystem::path path = CProjectDataRoot::Resolve(L"UI/Customizing/CustomizingFaceTextures.json");
	ifstream stream(path);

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

	if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != "lostark.customizing-face-textures" ||
		nullptr == pVersion || !pVersion->Is_Number() || pVersion->Get_Number() != 1.0 || nullptr == pClasses ||
		!pClasses->Is_Object())
	{
		m_strStatus = path.string() + ": schema, formatVersion or classes is wrong";
		return false;
	}

	// 행 하나가 잘못되어도 이전 class 목록이 부분 교체되지 않도록 임시 map에서 읽는다.
	unordered_map<string, unordered_map<string, vector<string>>> staged;

	for (const auto& [assetId, classValue] : pClasses->Get_Object())
	{
		// 판단 3. 뒤에서 Get_Object로 같은 값을 읽으므로 여기서 classValue의 JSON 형식을 먼저 확인한다.
		if (assetId.empty() || !classValue.Is_Object())
		{
			m_strStatus = path.string() + " (" + assetId + "): class entry is not an object";
			return false;
		}

		unordered_map<string, vector<string>> categories;

		for (const auto& [category, listValue] : classValue.Get_Object())
		{
			if (category.empty() || !listValue.Is_Array())
			{
				m_strStatus = path.string() + " (" + assetId + " / " + category + "): category is not an array";
				return false;
			}

			vector<string> textures;
			textures.reserve(listValue.Get_Array().size());

			// 판단 4. listValue.Get_Array()의 각 원소를 검사한다. 원소 하나의 오류도 배열 전체를 읽은 성공으로 넘기지 않도록 한다.
			for (const DATA_JSON_VALUE& entry : listValue.Get_Array())
			{
				const DATA_JSON_VALUE* pIndex = entry.Is_Object() ? entry.Find("index") : nullptr;

				// 판단 4-1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 pIndex의 JSON 형식을 먼저 확인한다.
				if (nullptr == pIndex || !pIndex->Is_Number())
				{
					m_strStatus =
						path.string() + " (" + assetId + " / " + category + "): an entry is missing its index";
					return false;
				}

				// textureAssetId가 비어 있지 않은 문자열일 때만 해당 index에 기록한다. 아니면 같은 index의 기존 값도 지우지 않는다.
				const DATA_JSON_VALUE* pTexture = entry.Find("textureAssetId");
				const bool_t hasTexture =
					nullptr != pTexture && pTexture->Is_String() && !pTexture->Get_String().empty();

				// index를 icon 위치로 사용해 빈 칸을 채운다. 배열 순서와 index의 일치·정수 범위를 이 코드가 별도로 검사하지는 않는다.
				const size_t iIndex = static_cast<size_t>(pIndex->Get_Number());

				// 판단 4-2. iIndex를 textures의 첨자로 쓰기 전에 유효 범위인지 확인한다. size()는 마지막 원소 다음 위치다.
				if (iIndex >= textures.size())
				{
					textures.resize(iIndex + 1u);
				}

				if (hasTexture)
				{
					textures[iIndex] = pTexture->Get_String();
				}
			}

			categories.emplace(category, std::move(textures));
		}

		staged.emplace(assetId, std::move(categories));
	}

	// 모든 명시적 검사를 통과한 뒤 이전 목록을 교체한다. 이전 Find 결과 포인터는 다시 조회해야 한다.
	m_Classes = std::move(staged);
	m_strStatus = "loaded " + std::to_string(m_Classes.size()) + " classes";

	return true;
}

// 대표 호출 위치 · CustomizingView.cpp의 CCustomizingView::Apply_Appearance
// strAssetId를 키로 m_Classes에서 대응 항목을 찾는다. 찾지 못하면 nullptr다.
const vector<string>* CCustomizingFaceTextureDocument::Find(const string& strAssetId, const string& strCategory) const
{
	const auto foundClass = m_Classes.find(strAssetId);

	// 판단 1. m_Classes의 끝 반복자는 유효한 원소가 아니므로 조회 실패를 역참조보다 먼저 처리한다.
	if (m_Classes.end() == foundClass)
	{
		return nullptr;
	}

	const auto foundCategory = foundClass->second.find(strCategory);

	return foundCategory == foundClass->second.end() ? nullptr : &foundCategory->second;
}
NS_END
