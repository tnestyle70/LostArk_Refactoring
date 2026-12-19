#pragma once

#include "Client_StdDefines.h"
#include "EffectDataFormat.h"

NS_BEGIN(Client)

// 제작 UI의 계산 방식이다. 원본 효과나 native program 번호를 저장 ID로 사용하지 않는다.
enum class EFFECT_MATERIAL_AUTHORING_DOMAIN : uint8_t
{
	STANDARD,
	FLOW_MASKED,
	CHANNEL_SPLIT,
	END
};

// 문자열은 구현의 불변 표를 차용한다. 값과 원본 복원 기준은 Element가 소유한다.
struct EFFECT_MATERIAL_DOMAIN_CONTROL final
{
	string_view strId;
	string_view strLabel;
	string_view strGroup;
	string_view strTooltip;
	uint32_t iComponentCount = 1u;
	f32_t fMinimum = 0.f;
	f32_t fMaximum = 1.f;
	f32_t fStep = 0.01f;
};

EFFECT_MATERIAL_AUTHORING_DOMAIN Get_EffectMaterialAuthoringDomain(const EFFECT_ELEMENT_DESC& Element);

span<const EFFECT_MATERIAL_DOMAIN_CONTROL> Get_EffectMaterialDomainControls(EFFECT_MATERIAL_AUTHORING_DOMAIN eDomain);

// Basic의 수동 입자에 계산식과 빈 named texture 슬롯만 구성한다. 같은 방식 재선택은
// 현재 값을 보존한다. 원본 Element의 방식 변경과 기존 바인딩 폐기는 허용하지 않는다.
// 실패하면 Element 전체를 보존하며 GPU 준비와 문서 commit은 기존 Tool이 맡는다.
bool_t Try_AssignEffectMaterialDomain(
	EFFECT_MATERIAL_AUTHORING_DOMAIN eDomain, EFFECT_ELEMENT_DESC& Element, string& strOutError);

// 의미 ID를 실제 named parameter로 변환한다. 여러 scalar를 쓰는 UV 쌍도 한 번에
// stage하고 기존 override codec으로 commit해 원본 값과 다른 필드를 보존한다.
bool_t Try_ReadEffectMaterialDomainValue(
	const EFFECT_ELEMENT_DESC& Element, string_view strControlId, float4_t& OutValue, string& strOutError);
bool_t Try_SetEffectMaterialDomainValue(
	EFFECT_ELEMENT_DESC& Element, string_view strControlId, const float4_t& Value, string& strOutError);
bool_t Try_ResetEffectMaterialDomainValue(EFFECT_ELEMENT_DESC& Element, string_view strControlId, string& strOutError);
bool_t Is_EffectMaterialDomainValueModified(const EFFECT_ELEMENT_DESC& Element, string_view strControlId);

// Resources의 기존 stable slot ID와 실제 binding은 바꾸지 않고 역할 이름만 제공한다.
// 호출 위치 · Effect_Tool_ResourceBrowser.cpp의 CEffect_Tool::Render_ResourceSlots (strTextureName에 Texture.strName 전달)
string_view Get_EffectMaterialDomainTextureLabel(const EFFECT_ELEMENT_DESC& Element, string_view strTextureName);
// 이 계산식이 실제 소비하는 입자별 입력만 이름을 제공한다. 빈 값은 비소비 lane이다.
string_view Get_EffectMaterialDomainDynamicLabel(const EFFECT_ELEMENT_DESC& Element, uint32_t iComponent);

NS_END
