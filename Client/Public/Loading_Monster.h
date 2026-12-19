#pragma once

#include "Loading.h"

// Client 이름 공간과 유효 Level 범위를 사용한다.
#include "Client_Defines.h"
// DX11 ComPtr·HRESULT·원형 tag 문자열 타입을 사용한다.
#include "Engine_Defines.h"

// 조합한 모델 prototype tag를 값으로 반환한다.

// 호출자의 archetype ID를 호출 동안만 차용한다.

NS_BEGIN(Client)

// 서버가 보낸 몬스터 archetype에 맞는 모델과 공통 CMonster 원형을 레벨에 준비한다.
class CLoading_Monster final : public CLoading
{
public:
	// 새 입장을 준비할 때 해당 레벨의 몬스터 등록 기록을 비운다.
	static void Begin_LevelLoad(uint32_t iLevelIndex);

	// 스폰할 몬스터의 모델과 필요한 공통 객체 원형을 등록한다. 이미 준비한 archetype은 S_FALSE를 반환한다.
	static HRESULT Ensure_Prototypes(
		ComPtr<ID3D11Device> pDevice,
		ComPtr<ID3D11DeviceContext> pContext,
		uint32_t iLevelIndex,
		string_view archetypeId);

	// 복제할 몬스터 모델을 구별하도록 archetype ID로 모델 태그를 만든다.
	static wstring Get_ModelPrototypeTag(string_view archetypeId);

	// 모든 일반 몬스터의 스폰에서 공통으로 복제하는 CMonster 객체 태그를 반환한다.
	static const wchar_t* Get_GameObjectPrototypeTag();
};

NS_END
