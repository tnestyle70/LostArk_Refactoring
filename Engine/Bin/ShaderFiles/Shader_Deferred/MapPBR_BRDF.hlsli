#ifndef MAP_PBR_BRDF_HLSLI
#define MAP_PBR_BRDF_HLSLI

// Resolve_MapPBRLight가 사용하는 원본 맵 재질의 직접광 반사식이다.
// 아래 네 항은 Evaluate_MapSourcePBRDirect에서 조합하고, 호출자가 광색·감쇠·그림자를 곱한다.
static const float MAP_PBR_PI = 3.14159265359f;

// 기하 법선과 광원으로 VoH를 보정한다. 정면 반사색과 거칠기로 RGB 반사율을 구한다.
// 이 원본 재질의 5제곱 항에는 F0의 녹색 성분으로 제한한 스침 반사량이 들어간다.
float3 MapPBR_Fresnel(float voH, float3 geometricNormal, float3 lightDirection,
    float3 f0, float roughness)
{
    const float geometricLight = min(dot(normalize(geometricNormal), lightDirection) + 1.f, 1.f);
    const float correctedVoH = min(voH + 1.f - geometricLight, 1.f);
    const float fresnelBase = 1.f - correctedVoH;
    const float fresnelSquare = fresnelBase * fresnelBase;
    const float fresnelPower = fresnelSquare * fresnelSquare * fresnelBase;
    return f0 * (1.f - fresnelPower) +
        fresnelPower * saturate(50.f * f0.g) * (max(f0, 1.f - roughness) - f0);
}

// NoH는 셰이딩 법선과 하프 벡터의 내적이다. α=roughness²로 해당 방향의 미세면 밀도 D를 구한다.
float MapPBR_DistributionGGX(float noH, float roughness2)
{
    const float roughness4 = roughness2 * roughness2;
    const float distributionBase = noH * noH * (roughness4 - 1.f) + 1.f;
    return roughness4 / max(MAP_PBR_PI * distributionBase * distributionBase, 1e-30f);
}

// 시선·광원의 법선 내적과 거칠기로 원본 가시성 항의 분모를 만든다. 다음 단계가 0.5*D를 이 값으로 나눈다.
float MapPBR_VisibilityDenominator(float noV, float noL, float roughness2)
{
    return noL * (noV * (1.f - roughness2) + roughness2) +
        noV * (noL * (1.f - roughness2) + roughness2);
}

// GGX 분포와 가시성으로 얻은 반사 피크에 원본 재질의 RGB 휘도 상한을 적용한다.
float MapPBR_CappedSpecularPeak(float distribution, float visibilityDenominator, float3 fresnel)
{
    const float sourcePeak = 0.5f * distribution / max(visibilityDenominator, 1e-30f);
    return min(sourcePeak, 3.f / (dot(fresnel, float3(0.3f, 0.59f, 0.11f)) + 0.0001f));
}

#endif // MAP_PBR_BRDF_HLSLI
