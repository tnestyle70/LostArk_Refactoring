#pragma once

#include "Loading.h"

// 발탄 계열 보스의 모델·부품 표현 자원을 Level의 Prototype 저장소에 준비하는 서비스를 선언한다.

// Client 이름 공간과 유효 Level 범위를 사용한다.
#include "Client_Defines.h"
// DX11 ComPtr·HRESULT·원형 tag 문자열 타입을 사용한다.
#include "Engine_Defines.h"

// 호출자가 넘긴 archetype ID를 호출 동안만 차용한다.

NS_BEGIN(Client)

// 발탄과 같은 표현 계약을 쓰는 보스의 몸체·무기·방어구 원형을 레벨에 등록한다.
// 실제 원형은 엔진이 소유하고, 서비스는 레벨별 준비 기록을 관리한다.
class CLoading_BossValtan final : public CLoading
{
public:
	// 다시 로드할 레벨의 준비 기록을 비워 이번 입장에서 원형을 다시 확인하게 한다.
	static void Begin_LevelLoad(uint32_t iLevelIndex);

	// Loader와 서버 스폰 처리에서 보스의 카탈로그 입력을 검증하고 원형을 묶어 등록한다.
	// 같은 레벨에 해당 보스가 이미 준비돼 있으면 S_FALSE를 반환한다.
	static HRESULT Ensure_Prototypes(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint32_t iLevelIndex,
		string_view archetypeId = "BOSS_VALTAN");

	// 서버가 보스 스폰을 알렸을 때 해당 레벨과 archetype의 준비 기록을 확인한다.
	static bool_t Is_Ready(uint32_t iLevelIndex, string_view archetypeId = "BOSS_VALTAN");

	// 발탄이 몸체 부품에 복제할 모델 태그를 구한다. 지원하는 파생 보스에는 ID 접미사를 붙인다.
	static wstring_t Get_BodyModelPrototypeTag(string_view archetypeId);

	// 같은 archetype의 무기 모델 태그를 구한다. 지원하는 발탄 표현이 없으면 빈 문자열을 반환한다.
	static wstring_t Get_WeaponModelPrototypeTag(string_view archetypeId);
};

NS_END
