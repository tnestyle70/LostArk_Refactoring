#include "WaterSurface.hlsli"

// 일반 물 패스가 한 픽셀의 색·화면 왜곡·Bloom을 각각 MRT로 보낸다.
// 월드 법선은 반사 가중치에, 접선 공간의 XY는 반사 무늬와 배경의 왜곡에 쓰인다.
PS_OUT_WATER PS_MAIN_WATER(VS_OUT input)
{
    const float3 tangentNormal = Water_SurfaceTangentNormal(input.vTexcoord);
    const float3 worldNormal = Water_SurfaceWorldNormal(tangentNormal,
        input.vTangent.xyz, input.vBinormal.xyz, input.vNormal.xyz);
    const float3 viewDirection = normalize(g_vCamPosition.xyz - input.vWorldPos.xyz);
    const float fresnel = Water_FresnelWeight(worldNormal, viewDirection);
    const float3 color = Water_SurfaceColor(input.vTexcoord, tangentNormal.xy, fresnel);
    const float alpha = Water_SurfaceOpacity(fresnel);
    if (alpha < 0.001f)
        discard;

    PS_OUT_WATER output;
    output.vColor = float4(color, alpha);
    output.vDistortion = float4(
        tangentNormal.xy *
            g_WaterScreenDistortionIntensity * 0.05f,
        0.f,
        alpha);
    output.vBloomContribution = Write_SceneBloom(output.vColor);
    return output;
}
