#pragma once

#include "Client_StdDefines.h"
#include "EffectDataFormat.h"

NS_BEGIN(Client)

enum class EFFECT_MANUAL_PARTICLE_MODULE_KIND : uint8_t
{
	REQUIRED,
	SPAWN,
	LIFETIME,
	SIZE,
	COLOR,
	COLOR_SCALE_OVER_LIFE,
	SIZE_BY_TIME,
	SIZE_OVER_LIFE,
	DYNAMIC_PARAMETER,
	SPAWN_PER_UNIT,
	LOCATION,
	SPHERE_LOCATION,
	VELOCITY,
	RIBBON_TYPE_DATA,
	END
};

// Make_Module(Effect_ManualParticleAuthoring.cpp)가 Type로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct EFFECT_MANUAL_PARTICLE_MODULE_TYPE final
{
	EFFECT_MANUAL_PARTICLE_MODULE_KIND eKind;
	const char* pLabel;
	const char* pClassName;
};

// Get_ManualParticleMaterialTypes가 노출하는 편집 선택지 한 건이다. 화면 이름에 실제 런타임 프로필 ID와 요소 종류를 대응시킨다.
struct EFFECT_MANUAL_PARTICLE_MATERIAL_TYPE final
{
	const char* pLabel;
	const char* pRuntimeProfileId;
	EFFECT_ELEMENT_KIND eElementKind;
};

// UI는 이 목록의 명시적인 선택만 전달한다. 원본 Effect 문서나 Element를 읽지 않는다.
span<const EFFECT_MANUAL_PARTICLE_MODULE_TYPE> Get_ManualParticleModuleTypes();
span<const EFFECT_MANUAL_PARTICLE_MATERIAL_TYPE> Get_ManualParticleMaterialTypes();
// 대표 호출 위치 · Effect_Tool_Detail.cpp의 CEffect_Tool::Render_Detail
bool_t Is_ManualParticleElement(const EFFECT_ELEMENT_DESC& Element);

// Material 선택은 registry의 이름/ABI만 만든다. Texture는 비어 있으므로 모든 named slot을
// 연결하기 전까지 호출자는 결과를 Detail draft에만 보관하고 기존 active 문서를 유지한다.
// 실패 시 Element는 그대로이며, Timing/TRS/Attachment/Recipe는 이 함수가 바꾸지 않는다.
bool_t Try_AssignManualMaterial(string_view strRuntimeProfileId, EFFECT_ELEMENT_DESC& Element, string& strOutError);

// Basic Sprite Particle/Ribbon에서 사용자가 모듈 편집을 시작할 때 한 번 호출한다.
// 독립적인 상수 기본값과 기존 portable carrier만 준비하며 원본 재질/곡선/부착은 복사하지 않는다.
// 이미 수동 모듈이 있으면 보존하고, 복원 recipe가 있으면 거절한다. 실패 시 전체 상태를 보존한다.
bool_t Try_EnableManualSimulation(EFFECT_ELEMENT_DESC& Element, string& strOutError);

// 기존 module editor가 편집할 스키마와 중립 상수 값을 추가한다. 같은 class의 중복 추가는
// 거절한다. Required/Lifetime/Spawn/Ribbon TypeData 제거는 최종 codec 검증에서 계속 차단된다.
bool_t Try_AddManualParticleModule(
	EFFECT_ELEMENT_DESC& Element, EFFECT_MANUAL_PARTICLE_MODULE_KIND eKind, string& strOutError);

NS_END
