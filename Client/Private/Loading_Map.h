#pragma once

#include "Loading.h"
#include "Loading_MapScope.h"
#include "Loading_MapCatalog.h"
#include "MapDataFormat.h"
#include "Prototype.h"

NS_BEGIN(Client)

// Ready_MapArea가 호출 한 번에 하나를 만든다. 목적지의 카탈로그와 배치 사본,
// 아직 엔진에 넘기지 않은 모델·내비게이션 원형은 이 객체가 소유한다.
class CLoading_Map final : public CLoading
{
public:
	CLoading_Map(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		const string& areaId,
		const MAP_LOAD_SCOPE& loadScope);

public:
	// Area의 게시 카탈로그를 읽는다. 다음 단계가 항목별 파일 경로·재질·원형 태그를 사용한다.
	HRESULT Read_AreaCatalog();

	// 범위가 켜진 Area에서만 호출한다. 배치 파일을 읽고 범위 안의 asset ID를 수집한다.
	HRESULT Read_ScopedPlacements();

	// 경로가 같은 모델의 메시를 한 번 만들고 재질별 원형을 준비한다.
	// Loader가 소유한 배치는 동기적으로 자식을 합류시킨다. 진행 정보는 이 호출 동안만 사용한다.
	HRESULT Prepare_ModelPrototypes(CBatch& workers, const atomic_bool& cancellation, IModelProgress& progress);

	// 게시된 내비게이션 계약을 읽고 기본 격자가 있으면 지역 격자와 합쳐 등록 목록에 추가한다.
	HRESULT Prepare_Navigation();

	// 준비한 원형의 소유권을 레벨 슬롯으로 옮긴 뒤, 범위를 지정한 경우 배치 사본을 보관한다.
	HRESULT Register_Prototypes(uint32_t levelIndex);

private:
	struct MODEL_BATCH;

	// COM 참조의 수명은 이 Area 준비까지다. Area ID와 범위는 Ready_MapArea의 호출 인자를 빌린다.
	const string& m_AreaId;
	const MAP_LOAD_SCOPE& m_LoadScope;

	CMapAssetCatalog m_Catalog;
	vector<MAP_PLACEMENT_RECORD> m_ScopedPlacements;
	unordered_set<string> m_RequiredAssetIds;
	vector<pair<wstring_t, unique_ptr<Engine::CPrototype>>> m_Staged;

};

NS_END
