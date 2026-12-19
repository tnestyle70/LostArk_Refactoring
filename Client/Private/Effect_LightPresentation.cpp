#include "Effect_LightPresentation.h"
#include "Engine_RenderTypes.h"

// 호출 위치 · Try_BuildEffectLightDesc
// Value.x, Value.y, Value.z 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t IsFinite3(const float3_t& Value)
{
	return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z);
}

// 호출 위치 · Try_BuildEffectLightDesc
// Value.x, Value.y, Value.z, Value.w 성분에 NaN이나 무한대가 없어야 검사에 통과한다.
static bool_t IsFinite4(const float4_t& Value)
{
	return std::isfinite(Value.x) && std::isfinite(Value.y) && std::isfinite(Value.z) && std::isfinite(Value.w);
}

// 대표 호출 위치 · Try_BuildEffectPointLightDesc
// Staged 값을 인자 OutLight에 기록한다.
bool_t Client::Try_BuildEffectLightDesc(const EFFECT_EVALUATED_LIGHT& Evaluated, LIGHT_DESC& OutLight)
{
	// 판단 1. Evaluated.fRange가 유한한 수인지 별도로 검사한다. NaN은 일반적인 최솟값·최댓값 비교로 걸러지지 않는다.
	if (!IsFinite3(Evaluated.vWorldPosition) || !std::isfinite(Evaluated.fRange) || Evaluated.fRange <= 0.f ||
		!std::isfinite(Evaluated.fIntensity) || Evaluated.fIntensity < 0.f || !IsFinite4(Evaluated.vColor) ||
		!IsFinite4(Evaluated.vAmbient) || !std::isfinite(Evaluated.fSpecularIntensity) ||
		Evaluated.fSpecularIntensity < 0.f || !std::isfinite(Evaluated.fFalloffExponent) ||
		Evaluated.fFalloffExponent <= 0.f)
	{
		return false;
	}

	LIGHT_DESC Staged{};

	switch (Evaluated.eProfile)
	{
	case EFFECT_LIGHT_PROFILE::POINT_RECONSTRUCTED_V1:
		Staged.eType = LIGHT::POINT;
		break;
	case EFFECT_LIGHT_PROFILE::SPOT_RECONSTRUCTED_V1:
		Staged.eType = LIGHT::SPOT;
		break;
	case EFFECT_LIGHT_PROFILE::DIRECTIONAL_RECONSTRUCTED_V1:
		Staged.eType = LIGHT::DIRECTIONAL;
		break;
	default:
		return false;
	}

	if (Staged.eType != LIGHT::POINT)
	{
		const float3_t& Direction = Evaluated.vWorldDirection;
		const f32_t LengthSquared = Direction.x * Direction.x + Direction.y * Direction.y + Direction.z * Direction.z;

		if (!IsFinite3(Direction) || !std::isfinite(LengthSquared) || LengthSquared <= 0.000001f)
		{
			return false;
		}

		const f32_t InverseLength = 1.f / std::sqrt(LengthSquared);
		Staged
			.vDirection = {Direction.x * InverseLength, Direction.y * InverseLength, Direction.z * InverseLength, 0.f};
	}

	if (Staged.eType == LIGHT::SPOT)
	{
		const f32_t Inner = Evaluated.fInnerConeDegrees;
		const f32_t Outer = Evaluated.fOuterConeDegrees;

		if (!std::isfinite(Inner) || !std::isfinite(Outer) || Inner < 0.f || Outer <= 0.f || Inner > Outer ||
			Outer >= 90.f)
		{
			return false;
		}

		Staged.fSpotInnerCos = std::cos(DirectX::XMConvertToRadians(Inner));
		Staged.fSpotOuterCos = std::cos(DirectX::XMConvertToRadians(Outer));

		if (Staged.fSpotOuterCos <= 0.f || Staged.fSpotOuterCos >= 1.f)
		{
			return false;
		}
	}

	Staged.vPosition = {Evaluated.vWorldPosition.x, Evaluated.vWorldPosition.y, Evaluated.vWorldPosition.z, 1.f};
	Staged.fRange = Evaluated.fRange;
	Staged.fFalloffExponent = Evaluated.fFalloffExponent;
	Staged.vDiffuse = {
		Evaluated.vColor.x * Evaluated.fIntensity,
		Evaluated.vColor.y * Evaluated.fIntensity,
		Evaluated.vColor.z * Evaluated.fIntensity,
		Evaluated.vColor.w};
	Staged.vAmbient = {
		Evaluated.vAmbient.x * Evaluated.fIntensity,
		Evaluated.vAmbient.y * Evaluated.fIntensity,
		Evaluated.vAmbient.z * Evaluated.fIntensity,
		Evaluated.vAmbient.w};
	Staged.vSpecular = {0.f, 0.f, 0.f, 0.f};

	if (Evaluated.fSpecularIntensity > 0.f)
	{
		Staged.vSpecular = {
			Staged.vDiffuse.x * Evaluated.fSpecularIntensity,
			Staged.vDiffuse.y * Evaluated.fSpecularIntensity,
			Staged.vDiffuse.z * Evaluated.fSpecularIntensity,
			0.f};
	}

	if (!IsFinite4(Staged.vDiffuse) || !IsFinite4(Staged.vAmbient) || !IsFinite4(Staged.vSpecular))
	{
		return false;
	}

	OutLight = Staged;

	return true;
}

// 대표 호출 위치 · MapLightPresentationRuntime.cpp의 CMapLightPresentationRuntime::Submit_Presentation
// Evaluated.eProfile 값이 EFFECT_LIGHT_PROFILE::POINT_RECONSTRUCTED_V1와 같은 경우 그리고 Try_BuildEffectLightDesc(Evaluated, OutLight) 검사를 통과한 경우 true를 반환한다.
bool_t Client::Try_BuildEffectPointLightDesc(const EFFECT_EVALUATED_LIGHT& Evaluated, LIGHT_DESC& OutLight)
{
	return Evaluated.eProfile == EFFECT_LIGHT_PROFILE::POINT_RECONSTRUCTED_V1 &&
		   Try_BuildEffectLightDesc(Evaluated, OutLight);
}
