#pragma once

#include "Loading.h"

// Client 이름 공간과 유효 Level 범위를 사용한다.
#include "Client_Defines.h"
// DX11 ComPtr·HRESULT·원형 tag 문자열 타입을 사용한다.
#include "Engine_Defines.h"

NS_BEGIN(Client)

// 탈것 카탈로그의 vehicle ID를 레벨별 모델 원형과 연결한다. 등록된 모델은 엔진이 소유한다.
class CLoading_Vehicle final : public CLoading
{
public:
	// 다음 입장에서 탈것 모델을 다시 준비하도록 해당 레벨의 등록 기록을 비운다.
	static void Begin_LevelLoad(uint32_t iLevelIndex);

	// 요청한 탈것의 모델을 준비해 레벨에 등록한다. 같은 레벨에서 이미 준비한 ID는 S_FALSE를 반환한다.
	static HRESULT Ensure_Prototypes(
		ComPtr<ID3D11Device> pDevice, ComPtr<ID3D11DeviceContext> pContext, uint32_t iLevelIndex, uint32_t vehicleId);

	// 캐릭터가 서버의 탑승 상태를 적용하기 전에 해당 레벨에 탈것 모델이 준비됐는지 확인한다.
	static bool_t Is_Ready(uint32_t iLevelIndex, uint32_t vehicleId);

	// 캐릭터의 탈것 부품이 복제할 모델 태그를 vehicle ID로 구한다.
	static wstring_t Get_ModelPrototypeTag(uint32_t vehicleId);

	// 마지막 준비 결과 문구를 참조로 반환한다. 서비스가 다음 결과를 기록하면 문구가 바뀐다.
	static const string& Get_Status();

private:
	static HRESULT Fail_Model(const string& reason);
};

NS_END
