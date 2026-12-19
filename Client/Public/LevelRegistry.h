#pragma once

// 등록 가능한 LEVEL 값과 Client 공통 타입을 사용한다.
#include "Client_Defines.h"
// HRESULT와 그래픽 장치 ComPtr 등 생성 함수의 공통 타입을 사용한다.
#include "Engine_Defines.h"
// Loader와 실제 배치가 함께 사용할 Area 로드 범위를 값으로 보관한다.
#include "Loading_MapScope.h"

// 생성한 Level의 단독 소유권을 unique_ptr로 호출자에게 전달한다.

NS_BEGIN(Engine)
// 헤더에서는 생성 함수의 반환 소유권만 선언하므로 Level 구현 전체를 포함하지 않는다.
class CLevel;
NS_END

NS_BEGIN(Client)

// 제품 경로와 개발용 경로를 descriptor에서 구분한다. Level enum과 별개의 분류다.
enum class CLIENT_LEVEL_KIND
{
	PRODUCT,
	DEVELOPMENT
};

// 같은 레벨의 기본 맵과 연출 배경이 함께 사용하는 정적 배치 기능이다.
// 공간 배치는 직업 선택 배경에도 필요하다. 거리 숨김과 컷신 대체 메시 준비는 별도로 선택한다.
// LevelRegistry.cpp의 CLevelRegistry::Find에서 cutsceneProxies·distanceCulling 필드에 값을 기록한다.
struct MAP_STATIC_SCENE_POLICY final
{
	bool spatialBatches = false;
	bool distanceCulling = false;
	bool cutsceneProxies = false;
};

// 레벨 생성 함수·맵 범위·렌더링 프로필을 연결하는 읽기 전용 등록 정보다.
// 문자열 포인터와 함수 포인터는 CPP의 정적 등록 테이블이 제공하며 호출자가 해제하지 않는다.
// RenderingWorkbench.cpp의 CRenderingWorkbench::Render에서 eLevel·pRenderingProfileId 값을 읽는다.
struct CLIENT_LEVEL_DESCRIPTOR final
{
	using CREATE_FUNCTION = unique_ptr<Engine::CLevel> (*)(ComPtr<ID3D11Device>, ComPtr<ID3D11DeviceContext>);

	// eLevel은 런타임 선택값, pStableId는 고정 식별자다. Area와 프로필이 없는 경로는 nullptr을 사용할 수 있다.
	LEVEL eLevel = LEVEL::END;
	CLIENT_LEVEL_KIND eKind = CLIENT_LEVEL_KIND::PRODUCT;
	const char_t* pStableId = nullptr;
	const char_t* pMapAreaId = nullptr;
	const char_t* pRenderingProfileId = nullptr;
	MAP_LOAD_SCOPE MapLoadScope{};
	CREATE_FUNCTION pCreate = nullptr;
	// 같은 Level에서 추가로 보여 줄 선택적 Area다. Loader와 런타임 배치가 같은 범위를 사용한다.
	const char_t* pPresentationMapAreaId = nullptr;
	MAP_LOAD_SCOPE PresentationMapLoadScope{};
	MAP_STATIC_SCENE_POLICY staticScene{};
};

// 활성화에서 호출할 생성 함수와 레벨별 맵·표현 설정을 한 표에 둔다.
class CLevelRegistry final
{
public:
	// 등록된 Level만 반환한다. 포인터는 정적 테이블을 차용하며 미등록이면 nullptr이다.
	// 대표 호출 위치 · Level_Bern.cpp의 CLevel_Bern::Initialize (eLevel에 LEVEL::BERN 전달)
	static const CLIENT_LEVEL_DESCRIPTOR* Find(LEVEL eLevel);
	// 메인 스레드에서 목적지 활성화 요청을 처리할 때 호출한다. 생성 실패는 nullptr이며 현재 Level 교체는 호출자가 결정한다.
	// 호출 위치 · ClientLevel_Manager.cpp의 CClientLevel_Manager::Apply_LevelRequest (eLevel에 request.eTargetLevel 전달)
	static unique_ptr<Engine::CLevel> Create_Level(
		LEVEL eLevel, ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);

private:
	// 표를 처음 만들 때만 맵 범위를 계산한다.
	static MAP_LOAD_SCOPE MakeFullMapScope(const char_t* excludedAssetGroupId = nullptr);
	static MAP_LOAD_SCOPE MakeBernMapScope();

	// 생성 함수는 모두 같은 형식으로 Engine에 넘길 레벨을 반환한다.
	static unique_ptr<Engine::CLevel> CreateLobby(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	static unique_ptr<Engine::CLevel> CreateBern(ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	static unique_ptr<Engine::CLevel> CreateCharacterSelect(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	static unique_ptr<Engine::CLevel> CreateValtanArena(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	static unique_ptr<Engine::CLevel> CreateKoukuSaydonArena(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	static unique_ptr<Engine::CLevel> CreateDevelopment(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	static unique_ptr<Engine::CLevel> CreateMaharaka(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
	static unique_ptr<Engine::CLevel> CreateColosseum(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext);
};

NS_END
