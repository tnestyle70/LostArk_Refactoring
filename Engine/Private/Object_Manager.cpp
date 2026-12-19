// Level/Layer 소유 저장소와 조회·등록·제거·프레임 전달을 구현한다.
#include "Object_Manager.h"
// 요청한 원형을 기존 Prototype_Manager 경계로 복제하고 그 결과만 Layer에 등록한다.
#include "GameInstance.h"

NS_BEGIN(Engine)
// 호출 위치 · Object_Manager.cpp의 CObject_Manager::Create
// Create가 레벨별 레이어 저장소를 맡을 관리자를 만든다. 사용할 레벨 수에 따른 할당은 뒤이은 초기화 단계에서 수행한다.
CObject_Manager::CObject_Manager()
{
}

// GameInstance.cpp의 CGameInstance::Release_Engine에서 m_pObject_Manager를 reset한다. 레벨별 레이어 목록의 소유 참조를 버린다. 개별 객체에 다른 공유 소유자가 있으면 그 객체는 계속 살아 있다.
CObject_Manager::~CObject_Manager()
{
}

// CGameInstance의 조회 요청을 Level과 Layer로 좁힌 뒤 현재 목록 순서로 객체를 찾는다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Get_GameObject
shared_ptr<CGameObject> CObject_Manager::Get_GameObject(
	uint32_t iLevelIndex, const wstring_t& strLayerTag, uint32_t iIndex)
{
	if (iLevelIndex >= m_iNumLevels)
	{
		return nullptr;
	}

	CLayer* pLayer = Find_Layer(iLevelIndex, strLayerTag);

	if (nullptr == pLayer)
	{
		return nullptr;
	}

	return pLayer->Get_GameObject(iIndex);
}

// 일반 GameObject의 Component 조회다. 반환된 shared_ptr는 조회된 Component의 수명을 공유한다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Get_Component
shared_ptr<CComponent> CObject_Manager::Get_Component(
	uint32_t iLevelIndex, const wstring_t& strLayerTag, const wstring_t& strComponentTag, uint32_t iIndex)
{
	// 판단 1. 일반 GameObject의 Component 조회다. 반환된 shared_ptr는 조회된 Component의 수명을 공유한다.
	if (iLevelIndex >= m_iNumLevels)
	{
		return nullptr;
	}

	CLayer* pLayer = Find_Layer(iLevelIndex, strLayerTag);

	if (nullptr == pLayer)
	{
		return nullptr;
	}

	return pLayer->Get_Component(strComponentTag, iIndex);
}

// part tag를 받는 경로는 해당 객체가 CContainerObject라는 호출자 전제를 따른다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Get_Component
shared_ptr<CComponent> CObject_Manager::Get_Component(
	uint32_t iLevelIndex,
	const wstring_t& strLayerTag,
	const wstring_t& strPartTag,
	const wstring_t& strComponentTag,
	uint32_t iIndex)
{
	if (iLevelIndex >= m_iNumLevels)
	{
		return nullptr;
	}

	CLayer* pLayer = Find_Layer(iLevelIndex, strLayerTag);

	if (nullptr == pLayer)
	{
		return nullptr;
	}

	return pLayer->Get_Component(strPartTag, strComponentTag, iIndex);
}

// CGameInstance를 통해 원형을 복제하고 GameObject 타입인지 확인한 뒤 Layer에 넣는다.
// 새 Layer는 첫 객체 등록 후 map에 공개한다. 할당 예외를 포함한 전체 작업의 rollback은 구현하지 않는다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Add_GameObject_to_Layer
HRESULT CObject_Manager::Add_GameObject_to_Layer(
	uint32_t iPrototypeLevelIndex,
	const wstring_t& strPrototypeTag,
	uint32_t iLayerLevelIndex,
	const wstring_t& strLayerTag,
	void* pArg,
	shared_ptr<CGameObject>* pOutGameObject)
{
	// 판단 1. 목적지 레벨을 먼저 검사한다. 잘못된 요청이면 Clone 내부의 Initialize도 호출하지 않는다.
	if (iLayerLevelIndex >= m_iNumLevels)
	{
		return E_FAIL;
	}

	auto prototypeCopy = CGameInstance::Get().Clone_Prototype(iPrototypeLevelIndex, strPrototypeTag, pArg);

	auto gameObject = dynamic_pointer_cast<CGameObject>(prototypeCopy);

	if (!gameObject)
	{
		return E_FAIL;
	}

	// 판단 2. 기존 Layer는 맵에서 빌린다. 첫 객체를 받는 Layer는 등록이 성공할 때까지 지역 변수가 소유한다.
	shared_ptr<CLayer> newLayer;
	CLayer* layer = Find_Layer(iLayerLevelIndex, strLayerTag);

	if (!layer)
	{
		newLayer = CLayer::Create(iLayerLevelIndex, strLayerTag);
		layer = newLayer.get();
	}

	// 두 경로 모두 같은 곳에서 한 번만 등록한다. 실패하면 새 Layer와 복제본은 여기서 정리된다.
	if (FAILED(layer->Add_GameObject(gameObject)))
	{
		return E_FAIL;
	}

	if (newLayer)
	{
		m_pLayers[iLayerLevelIndex].emplace(strLayerTag, std::move(newLayer));
	}

	if (pOutGameObject)
	{
		*pOutGameObject = gameObject;
	}

	return S_OK;
}

// Layer가 비소유 단계/카메라 목록을 먼저 해제한 뒤 객체 소유 참조를 제거하도록 위임한다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Remove_GameObject_from_Layer
HRESULT CObject_Manager::Remove_GameObject_from_Layer(
	uint32_t iLevelIndex, const wstring_t& strLayerTag, const shared_ptr<CGameObject>& pGameObject)
{
	// 판단 1. Layer가 비소유 단계/카메라 목록을 먼저 해제한 뒤 객체 소유 참조를 제거하도록 위임한다.
	if (iLevelIndex >= m_iNumLevels)
	{
		return E_FAIL;
	}

	CLayer* pLayer = Find_Layer(iLevelIndex, strLayerTag);

	if (nullptr == pLayer)
	{
		return E_FAIL;
	}

	return pLayer->Remove_GameObject(pGameObject);
}

// CGameInstance의 입력 처리 뒤, 카메라 갱신 전에 모든 Level 슬롯의 Priority 단계 객체를 갱신한다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Update_Engine
void CObject_Manager::Update_Priority(f32_t fTimeDelta)
{
	// 판단 1. 레벨별로 생성된 레이어만 우선 단계로 전달한다. 레이어가 실제 참여 객체를 골라 호출하므로 같은 객체를 관리자에서 다시 갱신하지 않는다.
	for (uint32_t i = 0; i < m_iNumLevels; ++i)
	{
		for (auto& Pair : m_pLayers[i])
		{
			if (nullptr != Pair.second)
			{
				Pair.second->Update_Priority(fTimeDelta);
			}
		}
	}
}

// 일반 객체 갱신 단계다. 어느 Level 슬롯을 순회할지는 현재 구현대로 전체 등록 슬롯을 사용한다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Update_Engine
void CObject_Manager::Update(f32_t fTimeDelta)
{
	// 판단 1. 일반 객체 갱신 단계다. 어느 Level 슬롯을 순회할지는 현재 구현대로 전체 등록 슬롯을 사용한다.
	for (uint32_t i = 0; i < m_iNumLevels; ++i)
	{
		for (auto& Pair : m_pLayers[i])
		{
			if (nullptr != Pair.second)
			{
				Pair.second->Update(fTimeDelta);
			}
		}
	}
}

// 물리 갱신이 끝난 뒤 객체가 결과를 소비하는 단계다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Update_Engine
void CObject_Manager::Post_Physics_Update(f32_t fTimeDelta)
{
	// 판단 1. 물리 갱신이 끝난 뒤 객체가 결과를 소비하는 단계다.
	for (uint32_t i = 0; i < m_iNumLevels; ++i)
	{
		for (auto& Pair : m_pLayers[i])
		{
			if (nullptr != Pair.second)
			{
				Pair.second->Post_Physics_Update(fTimeDelta);
			}
		}
	}
}

// 구체 Level의 갱신 후 호출된다. 실제로 참여할 객체는 Layer에 등록된 단계 마스크가 결정한다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Update_Engine
void CObject_Manager::Update_Late(f32_t fTimeDelta)
{
	// 판단 1. 앞선 물리·레벨 단계가 확정한 상태를 읽도록 각 레이어의 늦은 갱신을 이 순회에서 수행한다. Render 제출을 일반 갱신보다 먼저 하지 않는다.
	for (uint32_t i = 0; i < m_iNumLevels; ++i)
	{
		for (auto& Pair : m_pLayers[i])
		{
			if (nullptr != Pair.second)
			{
				Pair.second->Update_Late(fTimeDelta);
			}
		}
	}
}

// 최종 카메라 상태가 준비된 뒤 CGameInstance가 별도로 호출하는 렌더 제출 경로다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Submit_FinalCameraObjects
void CObject_Manager::Submit_FinalCamera()
{
	// 판단 1. 최종 카메라가 확정된 시점에 레벨별 레이어의 후보를 모은다. 프레임 초반에 수집해 카메라 이동 전의 가시 판정을 재사용하지 않는다.
	for (uint32_t i = 0; i < m_iNumLevels; ++i)
	{
		for (auto& pair : m_pLayers[i])
		{
			if (pair.second)
			{
				pair.second->Submit_FinalCamera();
			}
		}
	}
}

// Level 전환의 Clear_Resources가 호출한다. Layer를 해제하며 외부 객체 참조까지 강제로 끊지 않는다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Clear_Resources
HRESULT CObject_Manager::Clear(uint32_t iClearLevelID)
{
	// 판단 1. Level 전환의 Clear_Resources가 호출한다. Layer를 해제하며 외부 객체 참조까지 강제로 끊지 않는다.
	if (iClearLevelID >= m_iNumLevels || nullptr == m_pLayers)
	{
		return E_FAIL;
	}

	m_pLayers[iClearLevelID].clear();

	return S_OK;
}

// 반환 포인터는 map이 가진 shared_ptr의 차용이다. 해당 Level을 Clear한 뒤 계속 보관하면 안 된다.
// 대표 호출 위치 · Object_Manager.cpp의 CObject_Manager::Get_GameObject
CLayer* CObject_Manager::Find_Layer(uint32_t iLevelIndex, const wstring_t& strLayerTag)
{
	// 판단 1. 반환 포인터는 map이 가진 shared_ptr의 차용이다. 해당 Level을 Clear한 뒤 계속 보관하면 안 된다.
	if (iLevelIndex >= m_iNumLevels || nullptr == m_pLayers)
	{
		return nullptr;
	}

	auto iter = m_pLayers[iLevelIndex].find(strLayerTag);

	if (iter == m_pLayers[iLevelIndex].end())
	{
		return nullptr;
	}

	return iter->second.get();
}

// Level별 map 배열을 한 번 준비한다. 이미 초기화된 관리자의 기존 저장소는 덮어쓰지 않는다.
// 호출 위치 · Object_Manager.cpp의 CObject_Manager::Create
HRESULT CObject_Manager::Initialize(uint32_t iNumLevels)
{
	// 판단 1. Level별 map 배열을 한 번 준비한다. 이미 초기화된 관리자의 기존 저장소는 덮어쓰지 않는다.
	if (nullptr != m_pLayers)
	{
		return E_FAIL;
	}

	m_pLayers = unique_ptr<LAYERS[]>(new LAYERS[iNumLevels]);

	m_iNumLevels = iNumLevels;

	return S_OK;
}

// 초기화에 성공한 관리자만 CGameInstance에 넘긴다. 실패한 임시 객체는 unique_ptr가 정리한다.
// 호출 위치 · GameInstance.cpp의 CGameInstance::Initialize_Engine
unique_ptr<CObject_Manager> CObject_Manager::Create(uint32_t iNumLevels)
{
	auto pInstance = unique_ptr<CObject_Manager>(new CObject_Manager());

	// 판단 1. 초기화에 성공한 관리자만 CGameInstance에 넘긴다. 실패한 임시 객체는 unique_ptr가 정리한다.
	if (FAILED(pInstance->Initialize(iNumLevels)))
	{
		MSG_BOX("Failed to Created : CPrototype_Manager");
		return nullptr;
	}

	return pInstance;
}
NS_END
