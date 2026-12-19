#ifndef STATIC_MESH_WATER_SURFACE_HLSLI
#define STATIC_MESH_WATER_SURFACE_HLSLI

// PS_MAIN_WATER가 한 픽셀의 재질 UV를 넘긴다. 이동하는 두 무늬의 XY 기울기를 합쳐 접선 공간 단위 법선을 반환한다.
float3 Water_SurfaceTangentNormal(float2 uv)
{
    float3 tangentNormal = float3(0.f, 0.f, 1.f);
    if (0 != g_HasNormalTexture)
    {
        tangentNormal = Water_SampleNormal(g_NormalTexture, uv,
            g_WaterNormalTilingPanning, g_WaterNormalIntensity);
    }
    if (0 != g_HasDetailNormalTexture)
    {
        const float3 detail = Water_SampleNormal(g_DetailNormalTexture, uv,
            g_WaterDetailNormalTilingPanning, g_WaterDetailNormalIntensity);
        tangentNormal = float3(tangentNormal.xy + detail.xy, 1.f);
    }
    return normalize(tangentNormal);
}

// 보간된 메시의 접선·종법선·법선을 월드 기저로 사용한다. 결과는 월드 공간의 시선과 내적할 수 있다.
float3 Water_SurfaceWorldNormal(float3 tangentNormal, float3 tangent, float3 binormal, float3 normal)
{
    const float3x3 tangentBasis = float3x3(
        MapGeometryNormalizeOrZero(tangent), MapGeometryNormalizeOrZero(binormal), normalize(normal));
    return normalize(mul(tangentNormal, tangentBasis));
}

// 표면을 스치는 시선에 반사 무늬와 불투명도를 얼마나 더할지 결정하는 재질 가중치다.
float Water_FresnelWeight(float3 worldNormal, float3 viewDirection)
{
    return saturate(pow(saturate(1.f - saturate(dot(worldNormal, viewDirection))),
        max(g_WaterFresnelPower, 0.0001f)) * g_WaterFresnelIntensity);
}

// 기본 물 색에 시간에 따라 이동하는 2D 반사 무늬를 더한다. 반환한 RGB는 색 출력과 Bloom 입력에 같이 쓰인다.
float3 Water_SurfaceColor(float2 uv, float2 tangentSlope, float fresnel)
{
    float4 color = g_DiffuseTexture.Sample(SurfaceAnisotropicSampler, uv * g_WaterDiffuseTiling);
    color.rgb *= g_WaterDiffuseColor.rgb * g_ColorTint.rgb;
    if (0 != g_HasReflectionTexture)
    {
        const float3 reflection = g_ReflectionTexture.Sample(SurfaceAnisotropicSampler,
            Water_PannedUV(uv + tangentSlope, g_WaterReflectionTilingPanning)).rgb;
        color.rgb += reflection * g_WaterReflectionColor.rgb * g_WaterReflectionIntensity * fresnel;
    }
    return color.rgb;
}

// 기본 알파를 시선 가중치만큼 1로 끌어올린 뒤 tint 알파를 적용한다. 픽셀 폐기는 호출자가 결정한다.
float Water_SurfaceOpacity(float fresnel)
{
    float alpha = saturate(pow(saturate(g_WaterOpacity), max(g_WaterOpacityPower, 0.0001f)));
    alpha = saturate(alpha + (1.f - alpha) * fresnel);
    return alpha * g_ColorTint.a;
}

#endif // STATIC_MESH_WATER_SURFACE_HLSLI
