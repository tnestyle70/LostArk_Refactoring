#include <WinSock2.h>
#include "Network/PacketType.h"

#include "Client_StdDefines.h"
#include "SquareHoleInstrumentCatalog.h"
#include "ActorCatalog.h"
#include "DataJson.h"
#include "ProjectDataRoot.h"

mutex Client::CSquareHoleInstrumentCatalog::m_Mutex;
bool Client::CSquareHoleInstrumentCatalog::m_bLoadAttempted = false;
vector<Client::CSquareHoleInstrumentCatalog::ENTRY> Client::CSquareHoleInstrumentCatalog::m_Entries;

NS_BEGIN(Client)
// 대표 호출 위치 · Character.cpp의 CCharacter::Ready_PartObjects
// 입력 eCharacterClass를 CActorCatalog::Find_Character에 전달한다. m_Entries를 순회해 조건에 맞는 항목의 entry.Instrument를 반환한다.
optional<Client::SQUAREHOLE_INSTRUMENT> CSquareHoleInstrumentCatalog::Find(const CHARACTER_CLASS_ID eCharacterClass)
{
	const CHARACTER_ACTOR_ENTRY* pActor = CActorCatalog::Find_Character(eCharacterClass);

	// 판단 1. pActor의 멤버 assetId에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pActor)
	{
		return nullopt;
	}

	lock_guard<mutex> lock(m_Mutex);

	if (!m_bLoadAttempted)
	{
		Load_Locked();
	}

	// 판단 2. 조건을 만족한 시점의 반환값은 entry.Instrument이다. 끝까지 순회한 뒤의 반환값은 nullopt이다.
	for (const ENTRY& entry : m_Entries)
	{
		if (entry.strCharacterAssetId == pActor->assetId)
		{
			return entry.Instrument;
		}
	}

	return nullopt;
}

// 대표 호출 위치 · Character.cpp의 CCharacter::Ready_PartObjects
// eCharacterClass에 “Prototype_Component_Model_SquareHoleInstrument_” 표기를 결합해 같은 명명 규칙의 식별값을 구성한다.
wstring CSquareHoleInstrumentCatalog::Get_ModelTag(const CHARACTER_CLASS_ID eCharacterClass)
{
	return L"Prototype_Component_Model_SquareHoleInstrument_" + std::to_wstring(static_cast<uint32_t>(eCharacterClass));
}

// Find의 잠금 아래에서 후보 목록을 검증한다. 한 행이라도 잘못되면 악기를 표시하지 않는다.
void CSquareHoleInstrumentCatalog::Load_Locked()
{
	m_bLoadAttempted = true;
	m_Entries.clear();

	const auto path = CProjectDataRoot::Resolve(std::filesystem::path("Actors/SquareHoleInstruments.json"));
	ifstream input(path, std::ios::binary);

	if (path.empty() || !input)
	{
		OutputDebugStringA("[SquareHoleInstruments] document is missing; no instrument is shown.\n");
		return;
	}

	const string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
	DATA_JSON_VALUE root;
	string error;
	const DATA_JSON_VALUE* pSchema = nullptr;
	const DATA_JSON_VALUE* pVersion = nullptr;
	const DATA_JSON_VALUE* pRows = nullptr;

	if (!CDataJson::Parse(text, root, error) || !root.Is_Object() || nullptr == (pSchema = root.Find("schema")) ||
		!pSchema->Is_String() || "lostark.squarehole-instruments" != pSchema->Get_String() ||
		nullptr == (pVersion = root.Find("formatVersion")) || !pVersion->Is_Number() || 1.0 != pVersion->Get_Number() ||
		nullptr == (pRows = root.Find("instruments")) || !pRows->Is_Array())
	{
		OutputDebugStringA("[SquareHoleInstruments] document header is invalid; no instrument is shown.\n");
		return;
	}

	vector<ENTRY> staged;

	// 판단 1. staged에 넣을 값은 pRows->Get_Array()의 각 항목에서 가져온다.
	for (const DATA_JSON_VALUE& row : pRows->Get_Array())
	{
		const DATA_JSON_VALUE* pCharacter = row.Is_Object() ? row.Find("characterAssetId") : nullptr;
		const DATA_JSON_VALUE* pModel = row.Is_Object() ? row.Find("modelAssetId") : nullptr;
		const DATA_JSON_VALUE* pBone = row.Is_Object() ? row.Find("socketBone") : nullptr;
		ENTRY entry;

		// 판단 1-1. 뒤에서 Get_String로 같은 값을 읽으므로 여기서 pCharacter의 JSON 형식을 먼저 확인한다.
		if (nullptr == pCharacter || !pCharacter->Is_String() || pCharacter->Get_String().empty() ||
			nullptr == pModel || !pModel->Is_String() || pModel->Get_String().empty() || nullptr == pBone ||
			!pBone->Is_String() || pBone->Get_String().empty() ||
			!Read_Float3(row, "positionMeters", 10.f, entry.Instrument.vPositionMeters) ||
			!Read_Float3(row, "rotationDegrees", 360.f, entry.Instrument.vRotationDegrees))
		{
			OutputDebugStringA("[SquareHoleInstruments] an instrument row is invalid; no instrument is shown.\n");
			return;
		}

		entry.strCharacterAssetId = pCharacter->Get_String();
		entry.Instrument.strModelAssetId = pModel->Get_String();
		entry.Instrument.strSocketBone = pBone->Get_String();

		for (const ENTRY& other : staged)
		{
			if (other.strCharacterAssetId == entry.strCharacterAssetId)
			{
				OutputDebugStringA("[SquareHoleInstruments] a character is listed twice; no instrument is shown.\n");
				return;
			}
		}

		staged.push_back(std::move(entry));
	}

	m_Entries = std::move(staged);
}

// 호출 위치 · Load_Locked
// JSON 항목에서 숫자 값을 읽어 values[i]에 기록한다. 숫자 성분은 유한한 값인지도 검사한다.
bool CSquareHoleInstrumentCatalog::Read_Float3(
	const DATA_JSON_VALUE& row, const char* pKey, const float limit, float3_t& out)
{
	const DATA_JSON_VALUE* pValue = row.Find(pKey);

	// 판단 1. pValue의 멤버 Is_Array에 접근하려면 대상이 있어야 한다. 대상이 없으면 이 경로를 끝낸다.
	if (nullptr == pValue)
	{
		return true;
	}

	// 판단 2. 뒤에서 Get_Array로 같은 값을 읽으므로 여기서 pValue의 JSON 형식을 먼저 확인한다.
	if (!pValue->Is_Array() || 3u != pValue->Get_Array().size())
	{
		return false;
	}

	float values[3]{};

	for (size_t i = 0u; i < 3u; ++i)
	{
		const DATA_JSON_VALUE& item = pValue->Get_Array()[i];

		if (!item.Is_Number() || !std::isfinite(item.Get_Number()) || std::abs(item.Get_Number()) > limit)
		{
			return false;
		}

		values[i] = static_cast<float>(item.Get_Number());
	}

	out = float3_t(values[0], values[1], values[2]);

	return true;
}
NS_END
