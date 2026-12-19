#include "CustomizingCostumeDocument.h"
#include "Client_StdDefines.h"

// JSON의 object/array/number/string을 검사하고 값으로 읽는다.
#include "DataJson.h"

// 저작 정본 Data 아래 문서 경로를 구한다.
#include "ProjectDataRoot.h"

// 기본 visualSetId가 목록에 정확히 한 번 있는지 확인하고 그 위치를 찾는다.

// 문서 파일 경로를 조합·전달한다.

// 문서 파일의 바이트를 입력 stream으로 읽는다.
// 파일 전체를 모아 JSON parser에 전달한다.

NS_BEGIN(Client)
CCustomizingCostumeDocument::CCustomizingCostumeDocument(string strSchema, string strDocument, string strArrayName)
	: m_strSchema(std::move(strSchema)), m_strDocument(std::move(strDocument)), m_strArrayName(std::move(strArrayName))
{
}

// 대표 호출 위치 · CharacterOutfitApplier.cpp의 CCharacterOutfitApplier::Ensure_Loaded
bool_t CCustomizingCostumeDocument::Load()
{
	const std::filesystem::path path = CProjectDataRoot::Resolve(std::filesystem::path(m_strDocument).wstring());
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

	if (nullptr == pSchema || !pSchema->Is_String() || pSchema->Get_String() != m_strSchema || nullptr == pVersion ||
		!pVersion->Is_Number() || pVersion->Get_Number() != 1.0 || nullptr == pClasses || !pClasses->Is_Object())
	{
		m_strStatus = path.string() + ": schema, formatVersion or classes is wrong";
		return false;
	}

	// 목록과 기본 선택을 함께 임시로 준비해 뒤쪽 행 실패 시 이전 내용을 유지한다.
	unordered_map<string, vector<string>> staged;
	unordered_map<string, int32_t> stagedDefaults;

	for (const auto& [assetId, value] : pClasses->Get_Object())
	{
		const DATA_JSON_VALUE* pEntries = value.Is_Object() ? value.Find(m_strArrayName) : nullptr;

		// 판단 3. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pEntries의 JSON 형식을 먼저 확인한다.
		if (assetId.empty() || nullptr == pEntries || !pEntries->Is_Array() || pEntries->Get_Array().empty())
		{
			m_strStatus = path.string() + " (" + assetId + "): " + m_strArrayName + " is missing or empty";
			return false;
		}

		vector<string> setIds;
		setIds.reserve(pEntries->Get_Array().size());

		// 판단 4. setIds에 넣을 값은 pEntries->Get_Array()의 각 항목에서 가져온다.
		for (const DATA_JSON_VALUE& entry : pEntries->Get_Array())
		{
			// 의상의 objectUnit을 먼저 읽고 없을 때 헤어의 index를 읽는다. 두 값 모두 아이콘 위치와 대응한다.
			const DATA_JSON_VALUE* pUnit = entry.Is_Object() ? entry.Find("objectUnit") : nullptr;

			if (nullptr == pUnit && entry.Is_Object())
			{
				pUnit = entry.Find("index");
			}

			const DATA_JSON_VALUE* pSetId = entry.Is_Object() ? entry.Find("visualSetId") : nullptr;

			// 판단 4-1. 뒤에서 Get_Number로 같은 값을 읽으므로 여기서 pUnit의 JSON 형식을 먼저 확인한다.
			if (nullptr == pUnit || !pUnit->Is_Number() || nullptr == pSetId || !pSetId->Is_String() ||
				pSetId->Get_String().empty())
			{
				m_strStatus = path.string() + " (" + assetId + "): an entry is missing its index or visualSetId";
				return false;
			}

			// 판단 4-2. 배열 순서와 저장 index가 같은지 검사해 visualSetId와 아이콘의 대응이 밀리지 않게 한다.
			if (pUnit->Get_Number() != static_cast<f64_t>(setIds.size()))
			{
				m_strStatus = path.string() + " (" + assetId + "): array order does not match the entries' own index";
				return false;
			}

			setIds.push_back(pSetId->Get_String());
		}

		int32_t defaultIndex = 0;

		// 판단 5. body 기본 머리 선택은 hairstyle 문서만 허용하며 true일 때 별도 defaultVisualSetId와 함께 쓸 수 없다.
		if (const auto* bodyHair = value.Find("defaultBodyHair"))
		{
			// 판단 5-1. 뒤에서 Get_Boolean로 같은 값을 읽으므로 여기서 bodyHair의 JSON 형식을 먼저 확인한다.
			if (m_strSchema != "lostark.customizing-hairstyles" || m_strArrayName != "hairstyle" ||
				!bodyHair->Is_Boolean())
			{
				m_strStatus =
					path.string() + " (" + assetId + "): defaultBodyHair must be a boolean in a hairstyle document";
				return false;
			}

			if (bodyHair->Get_Boolean())
			{
				if (nullptr != value.Find("defaultVisualSetId"))
				{
					m_strStatus = path.string() + " (" + assetId +
								  "): defaultBodyHair and defaultVisualSetId cannot both select a default";
					return false;
				}

				defaultIndex = -1;
			}
		}

		// 기본 set ID는 현재 목록에 정확히 한 번 있어야 한다. 실제 catalog 모델 준비는 여기서 수행하지 않는다.
		if (const auto* defaultSet = value.Find("defaultVisualSetId"))
		{
			if (!defaultSet->Is_String() || defaultSet->Get_String().empty() ||
				std::count(setIds.begin(), setIds.end(), defaultSet->Get_String()) != 1)
			{
				m_strStatus =
					path.string() + " (" + assetId + "): defaultVisualSetId must name exactly one existing entry";
				return false;
			}

			defaultIndex = static_cast<int32_t>(
				std::distance(setIds.begin(), std::find(setIds.begin(), setIds.end(), defaultSet->Get_String())));
		}

		stagedDefaults.emplace(assetId, defaultIndex);
		staged.emplace(assetId, std::move(setIds));
	}

	// 모든 명시적 검사를 통과한 뒤 이전 목록을 교체한다. 이전 Find 결과 포인터는 다시 조회해야 한다.
	m_Classes = std::move(staged);
	m_DefaultIndices = std::move(stagedDefaults);
	m_strStatus = "loaded " + std::to_string(m_Classes.size()) + " classes";

	return true;
}

// 대표 호출 위치 · CustomizingView.cpp의 HAIR_AVAILABILITY::Find
// m_Classes에서 찾은 항목 주소를 빌려준다. 검색이 컨테이너 끝에 도달했으면 nullptr를 반환한다.
const vector<string>* CCustomizingCostumeDocument::Find(const string& strAssetId) const
{
	const auto found = m_Classes.find(strAssetId);

	return found == m_Classes.end() ? nullptr : &found->second;
}

// 대표 호출 위치 · CustomizingView.cpp의 Resolve_AvailableHair
int32_t CCustomizingCostumeDocument::Get_DefaultIndex(const string& strAssetId) const
{
	const auto found = m_DefaultIndices.find(strAssetId);

	return found == m_DefaultIndices.end() ? 0 : found->second;
}

NS_END
