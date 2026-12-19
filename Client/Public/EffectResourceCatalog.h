#pragma once

// Client/Engine 공통 타입과 선언 매크로를 사용한다.
#include "Client_Defines.h"
#include "Engine_Defines.h"

// 불변 descriptor 목록·ID 인덱스와 snapshot 공유/교체 동기화에 필요한 표준 타입이다.

NS_BEGIN(Client)

// 문서 소유자별 명령 분기용 종류다. 브라우저는 저장 버전 대신 descriptor의 stable ID와 분류를 표시한다.
enum class EFFECT_RESOURCE_OWNER_KIND : uint8_t
{
	V1_DOCUMENT,
	V2_LEAF,
	V2_GROUP,
	END
};

// 같은 stable ID를 어떤 문서 소유자에게 전달할지 묶는다. UI 표시 이름은 식별자로 사용하지 않는다.
// Effect_Tool_DocumentIo.cpp의 CEffect_Tool::Try_SaveDocument에서 지역 선언에 쓰고, Effect_Tool_Workspace.cpp의 CEffect_Tool::Parent_Key에서 매개변수로 받는다.
struct EFFECT_RESOURCE_KEY final
{
	// 빈 ID와 END를 거르는 최소 검사다. 등록 여부와 소유자 일치는 snapshot Find가 확인한다.
	// 대표 호출 위치 · EffectAuthoringSequencer.cpp의 CEffectAuthoringSequencer::Append
	bool_t Is_Valid() const noexcept;
	bool_t operator==(const EFFECT_RESOURCE_KEY& Other) const noexcept;
	EFFECT_RESOURCE_OWNER_KIND eOwnerKind = EFFECT_RESOURCE_OWNER_KIND::END;

	string strStableId;
};

// 현재 소유자가 지원하는 저작 명령을 UI에 전달한다. 자원 로드 성공이나 GPU 준비 여부는 아니다.
struct EFFECT_RESOURCE_CAPABILITIES final
{
	bool_t bCanLoad = false;
	bool_t bCanAppendToStage = false;
	bool_t bCanAppendToClip = false;
	bool_t bCanSave = false;
	bool_t bCanReload = false;
	bool_t bCanPreview = false;
	bool_t bComposite = false;
};

// 브라우저가 표시할 ID·분류와 명령 가능 여부만 소유한다. 원본 Effect 문서나 렌더 자원은 포함하지 않는다.
// Effect_Tool_V2.cpp의 CEffect_Tool_V2::Open_PreviewResource에서 지역 선언에 쓰고, Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Open_ValtanEffectResource에서 매개변수로 받는다.
struct EFFECT_RESOURCE_DESCRIPTOR final
{
	EFFECT_RESOURCE_KEY Key;
	string strDisplayLabel;
	string strCategoryLabel;
	EFFECT_RESOURCE_CAPABILITIES Capabilities;
};

// Effect Tool과 조합 화면이 한 작업 동안 유지하는 불변 조회 view다.
// Find는 이 목록만 검색하며 파일을 읽거나 다른 revision으로 갈아타지 않는다.
class EFFECT_RESOURCE_CATALOG_SNAPSHOT final
{
public:
	// 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Refresh_ValtanEffectResourceSnapshot
	uint64_t Get_Revision() const noexcept;
	uint64_t Get_DirectAuthoredSourceRevision() const noexcept;
	uint64_t Get_TypedSourceRevision() const noexcept;
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Render_ValtanEffectResourceSection
	bool_t Is_Ready() const noexcept;
	// 반환 참조와 Find 포인터는 이 snapshot의 수명 동안 유효하다. 호출자는 shared_ptr를 함께 보유한다.
	const vector<EFFECT_RESOURCE_DESCRIPTOR>& Get_Resources() const noexcept;
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Open_PreviewResource
	const EFFECT_RESOURCE_DESCRIPTOR* Find(const EFFECT_RESOURCE_KEY& Key) const noexcept;
	// 호출 위치 · SequencerAuthoring.cpp의 CDevTool_Manager::Ensure_CharacterCompositionSession 내부 람다
	const EFFECT_RESOURCE_DESCRIPTOR* Find(string_view strStableId) const noexcept;

private:
	friend class CEffectResourceCatalog;

	// 이 facade의 교체 revision과 두 원본 catalog revision을 별도로 보관한다. 0은 미준비다.
	uint64_t m_iRevision = 0u;
	uint64_t m_iDirectAuthoredSourceRevision = 0u;
	uint64_t m_iTypedSourceRevision = 0u;
	vector<EFFECT_RESOURCE_DESCRIPTOR> m_Resources;
	// 검증을 통과한 stable ID를 같은 snapshot의 Resources 위치에 연결한다.
	map<string, size_t, std::less<>> m_StableIdIndex;

private:
	// EFFECT_RESOURCE_CATALOG_SNAPSHOT의 멤버에 선언된 기본값과 각 멤버의 기본 생성자를 사용해 초기 상태를 만든다.
	EFFECT_RESOURCE_CATALOG_SNAPSHOT() = default;
};

// 메인 스레드 저작용 통합 목록이다. 이미 준비된 V1/V2 catalog를 읽고 ID 충돌을 검사한다.
// 검증된 snapshot 포인터만 교체하므로 거부된 후보는 기존 화면의 목록을 바꾸지 않는다.
class CEffectResourceCatalog final
{
private:
	// 복사 대입을 금지한다. 이미 생성한 인스턴스의 소유 상태를 다른 객체의 값으로 덮어쓸 수 없다.
	CEffectResourceCatalog& operator=(const CEffectResourceCatalog&) = delete;
	CEffectResourceCatalog();
	// 복사 생성을 금지한다. 호출자가 이 객체를 사용하려면 기존 인스턴스를 참조해야 한다.
	CEffectResourceCatalog(const CEffectResourceCatalog&) = delete;

public:
	static CEffectResourceCatalog& Get();

	// Effect Tool이 준비한 두 catalog에서 Valtan descriptor만 모아 검증한 뒤 교체한다. 실패하면 이전 view를 유지한다.
	// 대표 호출 위치 · Effect_Tool_ValtanWorld.cpp의 CEffect_Tool::Refresh_ValtanEffectResourceSnapshot
	bool_t Reload_Valtan(string& strOutError);
	// 현재 view의 공유 소유권을 복사한다. 이후 Reload가 성공해도 이미 얻은 snapshot은 바뀌지 않는다.
	// 대표 호출 위치 · Effect_Tool_V2.cpp의 CEffect_Tool_V2::Open_PreviewResource (반환값을 pResources에 저장)
	shared_ptr<const EFFECT_RESOURCE_CATALOG_SNAPSHOT> Get_Snapshot() const;
	uint64_t Get_Revision() const;

private:
	// 공유 포인터의 읽기/교체만 보호한다. 원본 catalog 갱신과 Reload 호출 자체는 메인 스레드 저작 흐름이 직렬화한다.
	mutable mutex m_SnapshotMutex;
	shared_ptr<const EFFECT_RESOURCE_CATALOG_SNAPSHOT> m_pSnapshot;

};

NS_END
