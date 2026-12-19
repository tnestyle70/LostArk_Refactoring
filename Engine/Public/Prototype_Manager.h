#pragma once

// GameInstance의 기존 공개 헤더를 통해 사용하는 원형 타입도 함께 제공한다.
#include "Model.h"
#include "Shader.h"
#include "Texture.h"
#include "Collider.h"
#include "Transform.h"
#include "Navigation.h"
#include "VIBuffer_Rect.h"

NS_BEGIN(Engine)

// 레벨마다 독립된 태그 목록을 소유한다. 같은 태그라도 다른 레벨에 등록한 원형은 다른 객체다.
class CPrototype_Manager final
{
private:
	CPrototype_Manager();

public:
	// CGameInstance의 unique_ptr가 관리자를 해제하므로 소멸자는 공개한다.
	~CPrototype_Manager();
	// 레벨별 등록 원형의 소유자는 이 관리자 하나다. 저장소를 값으로 복사하거나 대입하는 경로를 허용하지 않는다.
	CPrototype_Manager(const CPrototype_Manager&) = delete;
	CPrototype_Manager& operator=(const CPrototype_Manager&) = delete;

public:
	// Loader는 대상 레벨·태그·새 원형을 CGameInstance::Add_Prototype에 넘기고, GameInstance가 여기로 소유권을 전달한다.
	// 등록·복제·레벨 정리가 외부 진입점이다. 등록 원형을 직접 수정할 수 있는 포인터는 공개하지 않는다.
	// 단일 등록은 입력 원형을 값으로 받는다. 실패해도 관리자에 있던 원형은 보존하며 입력 원형은 정리된다.
	HRESULT Add_Prototype(uint32_t iLevelIndex, const wstring_t& strPrototypeTag, unique_ptr<CPrototype> pPrototype);
	// 묶음은 rvalue 참조로 빌린다. 모든 태그와 저장 공간을 확인한 뒤에만 입력 소유권을 옮긴다.
	HRESULT Add_Prototypes(uint32_t iLevelIndex, vector<pair<wstring_t, unique_ptr<CPrototype>>>&& Prototypes);
	// 원형은 관리자에 남고 Clone이 생성한 복제본만 호출자에게 전달된다.
	shared_ptr<CPrototype> Clone_Prototype(uint32_t iLevelIndex, const wstring_t& strPrototypeTag, void* pArg);
	HRESULT Clear(uint32_t iClearLevelID);

private:
	// Add_Prototype은 중복 검사에, Clone_Prototype은 구체 원형의 Clone 호출에 이 조회를 사용한다.
	// 두 호출자가 유효한 레벨을 먼저 확인한다. 조회 포인터를 외부에 저장하면 Clear 뒤에 무효가 될 수 있어 private에 둔다.
	CPrototype* Find_Prototype(uint32_t iLevelIndex, const wstring_t& strPrototypeTag);

private:
	// 등록은 정확한 태그의 중복을 찾고, 복제는 같은 태그 한 개를 찾는다. 정렬 순회나 범위 검색을
	// 제공하지 않으므로 해시 테이블을 쓴다. 컨테이너가 저장 키를 불변으로 유지하므로 키 타입에 const를 붙이지 않는다.
#if defined(_MSVC_STL_VERSION) && _ITERATOR_DEBUG_LEVEL > 0
	// MSVC의 검사 반복자는 해시 테이블을 생성할 때 noexcept 경로에서 프록시 메모리를 할당한다.
	// 이 모드에서는 할당 실패를 호출자에게 전달할 수 있는 트리를 쓰며, 공개하는 레벨·태그 조회 규약은 같다.
	using PROTOTYPES = map<wstring_t, unique_ptr<CPrototype>>;
#else
	using PROTOTYPES = unordered_map<wstring_t, unique_ptr<CPrototype>>;
#endif

	// 유효한 슬롯은 [0, m_iNumLevels)다. 레벨 번호로 배열에 바로 접근하고, 그 안에서만 태그를 찾는다.
	uint32_t m_iNumLevels = {};
	// 관리자 하나가 배열과 각 원형을 단독 소유한다. Clear는 한 레벨의 원형만, 소멸자는 남은 모든 원형을 해제한다.
	// 내부 잠금은 없다. 같은 저장소의 조회·등록·해제를 겹치지 않게 하는 책임은 호출 경로에 있다.
	unique_ptr<PROTOTYPES[]> m_pPrototypes;

public:
	HRESULT Initialize(uint32_t iNumLevels);
	static unique_ptr<CPrototype_Manager> Create(uint32_t iNumLevels);
};

NS_END
