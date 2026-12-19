#include "MapPBR_BRDF.hlsli"

// Resolve_MapPBRLight가 넘긴 월드 법선·시선·광원으로 맵 PBR의 확산 가중치와 반사광을 따로 구한다.
void Evaluate_MapSourcePBRDirect(float3 normal, float3 geometricNormal,
    float3 viewDirection, float3 lightDirection, float roughness, float metallic,
    float3 f0, out float3 diffuseWeight, out float3 specularContribution)
{
    // 실제 BG_PCSELECT15 DirectionalLight PS의 네 permutation에서 복원했다.
    // 원본의 기하 법선 Fresnel 보정, roughness Fresnel 항,
    // visibility 분모와 색 기반 peak 상한을 유지한다.
    const float3 n = normalize(normal);
    const float3 v = normalize(viewDirection);
    const float3 l = normalize(lightDirection);

    // H는 V와 L의 중간 방향이다. 서로 반대여서 합이 0인 경우를 위해 길이 제곱의 하한을 둔다.
    // NoV는 abs+작은 양수 보정을, NoL/NoH/VoH는 saturate를 사용하므로 네 내적의 경계 처리가 같지 않다.
    const float3 sum = v + l;
    const float3 h = sum * rsqrt(max(dot(sum, sum), 0.000000000001f));
    const float noH = saturate(dot(n, h));
    const float noV = min(abs(dot(n, v)) + 0.00001f, 1.f);
    const float noL = saturate(dot(n, l));
    const float voH = saturate(dot(v, h));

    const float3 fresnel = MapPBR_Fresnel(voH, geometricNormal, l, f0, roughness);
    const float roughness2 = roughness * roughness;
    const float distribution = MapPBR_DistributionGGX(noH, roughness2);
    const float visibilityDenominator = MapPBR_VisibilityDenominator(noV, noL, roughness2);
    const float cappedPeak = MapPBR_CappedSpecularPeak(distribution, visibilityDenominator, fresnel);

    // Shade에는 albedo를 곱할 무게를, Specular에는 독립된 반사 기여를 보낸다.
    // Combine이 RT0의 albedo를 한 번 곱한다. 원본 광량 규약의 π는 반사 기여에 포함된다.
    diffuseWeight = (1.f - metallic) * (1.f - fresnel) * noL;
    specularContribution = fresnel * cappedPeak * noL * MAP_PBR_PI;
}
