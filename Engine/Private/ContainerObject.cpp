// 자식 Part의 공유 소유와 그룹 교체, 갱신 전달을 구현한다.
#include "ContainerObject.h"

// Part 후보를 기존 원형 저장소에서 복제한다. 새 소유 경로나 별도 원형 저장소를 만들지 않는다.
#include "GameInstance.h"
// Clone 결과의 동적 타입을 검사하고 자식의 Component/갱신 함수를 호출한다.
#include "PartObject.h"

NS_BEGIN(Engine)

// 파생 컨테이너 생성자가 장치 문맥을 CGameObject에 넘긴다. 부위 객체는 이후 태그를 등록할 때 맵에 편입된다.
// 호출 위치 · Character.cpp의 CCharacter::CCharacter의 파생 생성자가 기반 CContainerObject를 초기화한다.
CContainerObject::CContainerObject(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext)
	: CGameObject{pDevice, pContext}
{
}

// 컨테이너 소멸 시 m_PartObjects의 각 태그와 부위 객체에 대한 소유 참조가 함께 해제된다.
// 호출 위치 · Character.cpp의 CCharacter::CCharacter가 생성하는 파생 객체의 수명이 끝날 때 기반 CContainerObject 소멸자가 이어서 실행된다.
CContainerObject::~CContainerObject()
{
}

// Layer의 part 조회나 구체 캐릭터가 사용한다. part가 없으면 Component 조회를 시도하지 않는다.
// 대표 호출 위치 · Character.cpp의 CCharacter::Update_PresentationRootMatrix
shared_ptr<CComponent> CContainerObject::Get_Component(const wstring_t& strPartTag, const wstring_t& strComponentTag)
{
	auto pPartObject = Find_PartObject(strPartTag);

	// 판단 1. Layer의 part 조회나 구체 캐릭터가 사용한다. part가 없으면 Component 조회를 시도하지 않는다.
	if (nullptr == pPartObject)
	{
		return nullptr;
	}

	return pPartObject->Get_Component(strComponentTag);
}

// Layer는 부모를 갱신한다. 부모가 파츠를 등록 순서가 아닌 태그 맵의 순서로 호출한다.
// 각 호출 중 파츠의 수명을 보장하려고 공유 포인터만 복사한다. 파츠의 단계 마스크는 다시 검사하지 않는다.
void CContainerObject::Update_Priority(f32_t fTimeDelta)
{
	for (const auto& entry : m_PartObjects)
	{
		const auto part = entry.second;
		part->Update_Priority(fTimeDelta);
	}
}

void CContainerObject::Update(f32_t fTimeDelta)
{
	for (const auto& entry : m_PartObjects)
	{
		const auto part = entry.second;
		part->Update(fTimeDelta);
	}
}

void CContainerObject::Update_Late(f32_t fTimeDelta)
{
	for (const auto& entry : m_PartObjects)
	{
		const auto part = entry.second;
		part->Update_Late(fTimeDelta);
	}
}

// 기반 Container는 직접 그리지 않는다. 각 Part의 렌더 제출은 구체 Part/Container 구현을 따른다.
// 호출 위치 · GameObject.cpp의 CGameObject::Render_Group이 Render에 가상 전달한다. 해당 파생 계층에서 더 구체적인 Render를 제공하지 않으면 이 기본 본문을 사용한다.
HRESULT CContainerObject::Render()
{
	return S_OK;
}

// 부모의 Ready_PartObjects에서 호출한다. 파츠는 레이어에 따로 등록하지 않는다.
HRESULT CContainerObject::Add_PartObject(
	uint32_t iPrototypeLevelIndex, const wstring_t& strPrototypeTag, const wstring_t& strPartObjectTag, void* pArg)
{
	// 판단 1. 이미 연결한 파츠를 덮어쓰면 장비 등이 빌려 쓰는 부모 참조가 끊어질 수 있다.
	if (Find_PartObject(strPartObjectTag))
	{
		return E_FAIL;
	}

	shared_ptr<CPartObject> part;

	if (FAILED(Clone_PartObject(iPrototypeLevelIndex, strPrototypeTag, pArg, part)))
	{
		return E_FAIL;
	}

	m_PartObjects.emplace(strPartObjectTag, std::move(part));

	return S_OK;
}

// Character/Valtan 등의 그룹 교체도 사용한다. 후보를 복제만 해 두어 실제 map 교체와 분리한다.
// 대표 호출 위치 · ContainerObject.cpp의 CContainerObject::Add_PartObject
HRESULT CContainerObject::Clone_PartObject(
	const uint32_t iPrototypeLevelIndex,
	const wstring_t& strPrototypeTag,
	void* pArg,
	shared_ptr<CPartObject>& pOutPartObject)
{
	pOutPartObject.reset();

	// 판단 1. Character/Valtan 등의 그룹 교체도 사용한다. 후보를 복제만 해 두어 실제 map 교체와 분리한다.
	if (strPrototypeTag.empty())
	{
		return E_INVALIDARG;
	}

	pOutPartObject = dynamic_pointer_cast<CPartObject>(
		CGameInstance::Get().Clone_Prototype(iPrototypeLevelIndex, strPrototypeTag, pArg));

	return nullptr != pOutPartObject ? S_OK : E_FAIL;
}

// Character/Valtan의 장비·외형 등 같은 접두사 그룹을 한 번에 교체한다.
// 기존 map 복사본에서 제거와 삽입을 끝낸 뒤 swap하므로 실패 시 현재 표시 그룹은 유지된다.
// CandidatePartObjects에서 이미 이동한 shared_ptr는 복원하지 않으며, 잡힌 모든 예외를 E_OUTOFMEMORY로 반환한다.
// 대표 호출 위치 · Character.cpp의 CCharacter::Apply_EquipmentPreview
HRESULT CContainerObject::Replace_PartObjectGroup(
	const wstring_t& strPartObjectTagPrefix, PART_OBJECT_MAP&& CandidatePartObjects)
{
	if (strPartObjectTagPrefix.empty())
	{
		return E_INVALIDARG;
	}

	for (const auto& [tag, part] : CandidatePartObjects)
	{
		if (!tag.starts_with(strPartObjectTagPrefix) || nullptr == part)
		{
			return E_INVALIDARG;
		}
	}

	try
	{
		// 판단 1. 기존 소유 참조를 지역 map에 복사한 뒤 대상 접두사만 제거해 나머지 그룹을 보존한다.
		PART_OBJECT_MAP StagedPartObjects = m_PartObjects;

		for (auto iter = StagedPartObjects.begin(); iter != StagedPartObjects.end();)
		{
			if (iter->first.starts_with(strPartObjectTagPrefix))
			{
				iter = StagedPartObjects.erase(iter);
			}
			else
			{
				++iter;
			}
		}

		for (auto& [tag, part] : CandidatePartObjects)
		{
			if (!StagedPartObjects.emplace(tag, std::move(part)).second)
			{
				return E_FAIL;
			}
		}

		// 판단 2. 모든 후보 삽입이 끝난 시점에 소유 map을 교체한다. 이전 그룹은 지역 map의 소멸 때 참조가 해제된다.
		m_PartObjects.swap(StagedPartObjects);
	}
	catch (...)
	{
		return E_OUTOFMEMORY;
	}

	return S_OK;
}

// map의 소유 참조를 차용한다. 그룹 교체로 해당 항목이 사라진 뒤 포인터를 계속 사용하면 안 된다.
// 대표 호출 위치 · ContainerObject.cpp의 CContainerObject::Get_Component
CPartObject* CContainerObject::Find_PartObject(const wstring_t& strPartObjectTag)
{
	auto iter = m_PartObjects.find(strPartObjectTag);

	// 판단 1. map의 소유 참조를 차용한다. 그룹 교체로 해당 항목이 사라진 뒤 포인터를 계속 사용하면 안 된다.
	if (iter == m_PartObjects.end())
	{
		return nullptr;
	}

	return iter->second.get();
}

// 구체 Container가 원형 준비를 덧붙이는 기본 성공 경로다. 이 기반에는 등록할 자식 원형이 없다.
// 호출 위치 · ContainerObject.cpp의 CContainerObject 기반 초기화 훅이다. 이 본문을 직접 지정하거나 재정의 없이 채택하는 구체 원형 생성 경로는 확인되지 않았다.
HRESULT CContainerObject::Initialize_Prototype()
{
	return S_OK;
}

// 부모 GameObject의 Transform 초기화를 먼저 수행한다. Part 생성은 구체 Container 초기화가 담당한다.
// 대표 호출 위치 · Character.cpp의 CCharacter::Initialize
HRESULT CContainerObject::Initialize(void* pArg)
{
	// 판단 1. 부모 GameObject의 Transform 초기화를 먼저 수행한다.
	if (FAILED(__super::Initialize(pArg)))
	{
		return E_FAIL;
	}

	return S_OK;
}
NS_END
