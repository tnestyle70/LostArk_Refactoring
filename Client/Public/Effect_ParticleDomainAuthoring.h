#pragma once

#include "Client_StdDefines.h"
#include "EffectDataFormat.h"

NS_BEGIN(Client)

// 도구의 공통 Detail이 소비하는 의미 ID다. 원본 모듈 이름이나 특정 이펙트 ID를
// 사용자가 선택하지 않아도 기존 particle simulation의 정확한 입력을 찾는다.
enum class EFFECT_PARTICLE_DOMAIN_FIELD : uint8_t
{
	EMISSION_RATE,
	DISTANCE_SPACING,
	LIFETIME,
	START_SIZE,
	INITIAL_VELOCITY,
	INITIAL_COLOR,
	INITIAL_OPACITY,
	SPAWN_OFFSET,
	SPAWN_RADIUS,
	MAX_PARTICLES,
	RIBBON_MAX_POINTS,
	RIBBON_TILING_DISTANCE,
	RIBBON_TESSELLATION_DISTANCE,
	SIZE_OVER_LIFE,
	ALPHA_OVER_LIFE,
	SIZE_OVER_TIME,
	DYNAMIC_X,
	DYNAMIC_Y,
	DYNAMIC_Z,
	DYNAMIC_W,
	END
};

// EFFECT_PARTICLE_DOMAIN_VALUE가 Keys의 원소로 보관한다. 한 원소에는 fTime, vMinimum 값이 함께 들어간다.
struct EFFECT_PARTICLE_DOMAIN_KEY final
{
	f32_t fTime = 0.f;
	float4_t vMinimum{};
	float4_t vMaximum{};
};

// EFFECT_PARTICLE_DOMAIN_CONTROL가 Value 멤버로 함께 보관하는 상태다. vMinimum, vMaximum 값은 이 멤버에 속한다.
struct EFFECT_PARTICLE_DOMAIN_VALUE final
{
	float4_t vMinimum{};
	float4_t vMaximum{};
	// 비어 있으면 상수/범위다. 시간축은 Control의 bNormalizedLife가 구분한다.
	// 곡선의 키 사이에는 기존 distribution evaluator의 선형 보간을 사용한다.
	vector<EFFECT_PARTICLE_DOMAIN_KEY> Keys;
};

// Validate_Value(Effect_ParticleDomainAuthoring.cpp)가 Control로 빌려 읽는 값이다. 호출 중 원본 소유자는 바뀌지 않는다.
struct EFFECT_PARTICLE_DOMAIN_CONTROL final
{
	EFFECT_PARTICLE_DOMAIN_FIELD eField = EFFECT_PARTICLE_DOMAIN_FIELD::END;
	const char* pLabel = "";
	const char* pUnit = "";
	const char* pDescription = "";
	uint32_t iComponentCount = 1u;
	bool_t bEditable = false;
	bool_t bAllowRange = false;
	bool_t bAllowCurve = false;
	bool_t bNormalizedLife = false;
	bool_t bInteger = false;
	f32_t fMinimumAllowed = 0.f;
	f32_t fMaximumAllowed = 10000.f;
	string strReadOnlyReason;
	EFFECT_PARTICLE_DOMAIN_VALUE Value;
};

// UI는 반환된 값의 복사본만 편집한다. 원본 recipe/lookup/추가 모듈 및 SourceScale을
// 변경하지 않고 지원되는 입력만 표시하며, 복잡한 원본 계약은 이유와 함께 보존한다.
vector<EFFECT_PARTICLE_DOMAIN_CONTROL> Get_ParticleDomainControls(const EFFECT_ELEMENT_DESC& Element);

// 새 Sprite Particle/Ribbon의 기존 portable simulation을 준비한다. 이미 활성인
// source recipe를 끄거나 다른 simulator로 바꾸지 않는다. 실패 시 Element는 불변이다.
// 호출 위치 · Effect_Tool_Editing.cpp의 CEffect_Tool::Try_CreateElementDraft
bool_t Try_EnableParticleDomainAuthoring(EFFECT_ELEMENT_DESC& Element, string& strOutError);

// 공통 Detail의 단위(m, m/s, s)를 기존 저장 단위로 한 번 변환한다. 후보 복사본에
// 한 필드만 적용하고 distribution 검증 후 commit하므로 실패 시 이전 draft를 유지한다.
// 독립 ordinary 복원 occurrence는 첫 실제 수정 때만 authored marker를 얻으며,
// 열기/같은 값 적용은 원본 marker, 난수 끝점 방향과 cooked payload를 유지한다.
// 최종 문서/재질/리소스 검증과 preview 교체는 호출자의 기존 Try_CommitDocument가 맡는다.
bool_t Try_SetParticleDomainValue(
	EFFECT_ELEMENT_DESC& Element,
	EFFECT_PARTICLE_DOMAIN_FIELD eField,
	const EFFECT_PARTICLE_DOMAIN_VALUE& Value,
	string& strOutError);

bool_t Try_SetParticleDomainCurve(
	EFFECT_ELEMENT_DESC& Element,
	EFFECT_PARTICLE_DOMAIN_FIELD eField,
	span<const EFFECT_PARTICLE_DOMAIN_KEY> Keys,
	string& strOutError);

NS_END
