#include "Prototype_Manager.h"

NS_BEGIN(Engine)

CPrototype_Manager::CPrototype_Manager() = default;
CPrototype_Manager::~CPrototype_Manager() = default;

// 해시 저장소는 노드를 받기 전에 필요한 버킷을 준비한다. 트리 저장소는 이미 할당된 노드를 그대로 연결한다.
template <typename TRegistry> static void Reserve_PrototypeBuckets(TRegistry& Registry, size_t iCount)
{
	if constexpr (requires { Registry.reserve(iCount); })
	{
		Registry.reserve(iCount);
	}
}

// CGameInstance::Add_Prototype이 새 원형의 단독 소유권을 전달한다.
HRESULT CPrototype_Manager::Add_Prototype(
	uint32_t iLevelIndex, const wstring_t& strPrototypeTag, unique_ptr<CPrototype> pPrototype)
{
	// 예외 1. Initialize 전에는 레벨 배열 자체가 없어 아래에서 슬롯을 읽을 수 없다.
	if (!m_pPrototypes)
	{
		return E_FAIL;
	}

	// 예외 2. 레벨 개수와 같은 인덱스도 배열의 끝 다음이다. 0개로 초기화한 관리자는 모든 레벨을 거절한다.
	if (iLevelIndex >= m_iNumLevels)
	{
		return E_FAIL;
	}

	// 예외 3. 빈 원형을 등록하면 이후 Clone이 호출할 대상이 없다.
	if (!pPrototype)
	{
		return E_FAIL;
	}

	// 예외 4. 같은 레벨의 같은 태그는 기존 원형을 보존한다. 새 원형은 아직 이 함수의 지역 소유이므로
	// 중복이면 반환과 함께 해제된다. 다른 레벨의 같은 태그는 서로 다른 슬롯에서 등록할 수 있다.
	if (Find_Prototype(iLevelIndex, strPrototypeTag))
	{
		return E_FAIL;
	}

	// 판단 1. 모든 검사를 통과했을 때만 레벨 저장소로 소유권을 넘긴다.
	m_pPrototypes[iLevelIndex].emplace(strPrototypeTag, move(pPrototype));

	return S_OK;
}

// 로더가 항목별 오류를 발견했을 때 기존 레벨에 앞부분만 남지 않도록 검증과 소유권 이전을 분리한다.
HRESULT CPrototype_Manager::Add_Prototypes(
	uint32_t iLevelIndex, vector<pair<wstring_t, unique_ptr<CPrototype>>>&& Prototypes)
{
	// 예외 1. 저장소와 레벨이 유효해야 슬롯에 접근할 수 있다. 등록할 항목 자체가 없어도 잘못된 묶음 요청이다.
	if (!m_pPrototypes || iLevelIndex >= m_iNumLevels || Prototypes.empty())
	{
		return E_INVALIDARG;
	}

	auto& Registered = m_pPrototypes[iLevelIndex];
	PROTOTYPES Staged;

	Reserve_PrototypeBuckets(Staged, Prototypes.size());

	for (const auto& [strTag, pPrototype] : Prototypes)
	{
		// 예외 2. 묶음의 모든 항목에는 식별할 태그와 복제할 원형이 필요하다. 아직 입력을 이동하지 않았다.
		if (strTag.empty() || !pPrototype)
		{
			return E_FAIL;
		}

		// 예외 3. 이미 게시된 태그의 소유자를 이번 묶음으로 교체할 수 없다.
		if (Registered.contains(strTag))
		{
			return E_FAIL;
		}

		// 예외 4. 기존 레벨에 없어도 이번 묶음 안에서 처음 등장한 태그여야 한다.
		// 빈 노드만 준비해 두므로 뒤쪽 항목이 실패하거나 할당이 실패해도 앞 원형은 여전히 입력에 있다.
		if (!Staged.try_emplace(strTag, nullptr).second)
		{
			return E_FAIL;
		}
	}

	// 판단 1. 합산 전 용량 한계를 검사하고 버킷을 확보한다. 재해시를 위해 원형을 옮긴 뒤 할당할 필요가 없다.
	if (Staged.size() > Registered.max_size() - Registered.size())
	{
		return E_OUTOFMEMORY;
	}

	Reserve_PrototypeBuckets(Registered, Registered.size() + Staged.size());

	// 판단 2. 각 태그의 노드는 위에서 정확히 하나씩 만들었다. 준비된 노드에 소유권만 채워 한 번에 병합한다.
	for (auto& [strTag, pPrototype] : Prototypes)
	{
		Staged.find(strTag)->second = move(pPrototype);
		strTag.clear();
	}

	Registered.merge(Staged);

	return S_OK;
}

shared_ptr<CPrototype> CPrototype_Manager::Clone_Prototype(
	uint32_t iLevelIndex, const wstring_t& strPrototypeTag, void* pArg)
{
	// 예외 1. 레벨 슬롯이 존재해야 해당 레벨의 태그를 검색할 수 있다.
	if (!m_pPrototypes || iLevelIndex >= m_iNumLevels)
	{
		return nullptr;
	}

	// 예외 2. 해당 레벨에 등록된 태그가 없으면 구체 타입의 Clone을 호출할 원형도 없다.
	CPrototype* pPrototype = Find_Prototype(iLevelIndex, strPrototypeTag);

	if (!pPrototype)
	{
		return nullptr;
	}

	// pArg의 해석과 복제본 초기화는 구체 원형이 맡는다. 그 과정에서 발생한 nullptr도 그대로 전달한다.
	return pPrototype->Clone(pArg);
}

HRESULT CPrototype_Manager::Clear(uint32_t iClearLevelID)
{
	// 예외 1. 유효한 슬롯 하나만 비운다. 이미 호출자에게 반환한 복제본의 shared_ptr는 독립적으로 살아 있다.
	if (!m_pPrototypes || iClearLevelID >= m_iNumLevels)
	{
		return E_FAIL;
	}

	m_pPrototypes[iClearLevelID].clear();

	return S_OK;
}

CPrototype* CPrototype_Manager::Find_Prototype(uint32_t iLevelIndex, const wstring_t& strPrototypeTag)
{
	const auto& Registered = m_pPrototypes[iLevelIndex];
	const auto Found = Registered.find(strPrototypeTag);

	// 판단 1. 조회 실패는 nullptr로 나타낸다. operator[]를 쓰면 조회만으로 없는 태그에 빈 원형이 생긴다.
	if (Found == Registered.end())
	{
		return nullptr;
	}

	return Found->second.get();
}

HRESULT CPrototype_Manager::Initialize(uint32_t iNumLevels)
{
	// 예외 1. 살아 있는 배열을 교체하면 등록한 원형이 모두 해제된다. 재초기화 요청은 기존 저장소를 보존한다.
	if (m_pPrototypes)
	{
		return E_FAIL;
	}

	m_pPrototypes = make_unique<PROTOTYPES[]>(iNumLevels);
	m_iNumLevels = iNumLevels;

	return S_OK;
}

unique_ptr<CPrototype_Manager> CPrototype_Manager::Create(uint32_t iNumLevels)
{
	auto pManager = unique_ptr<CPrototype_Manager>(new CPrototype_Manager());

	// 판단 1. GameInstance는 레벨 저장소가 준비된 관리자만 소유한다. 초기화에 실패하면 지역 소유자가 후보를 정리한다.
	if (FAILED(pManager->Initialize(iNumLevels)))
	{
		MSG_BOX("Failed to Created : CPrototype_Manager");
		return nullptr;
	}

	return pManager;
}

NS_END
