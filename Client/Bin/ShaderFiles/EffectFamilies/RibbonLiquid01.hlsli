#ifndef EFFECT_RIBBON_LIQUID01_HLSLI
#define EFFECT_RIBBON_LIQUID01_HLSLI

// Shade_EffectUe3RibbonLiquid01ParentDefault가 호출한다. 리본 폭을 중심선 기준으로 바꾸고 노멀 XY로 무늬의 조회 위치를 이동한다.
float2 RibbonLiquid_WarpUV(float2 ribbonUV, float2 distortionNormal, float widthScale, float distortionControl)
{
    const float uvDistortion = distortionControl - 1.f;
    float2 warpedUv = ribbonUV;
    warpedUv.x += distortionNormal.x * uvDistortion;
    warpedUv.y = 0.5f + (ribbonUV.y - 0.5f) * widthScale + distortionNormal.y * uvDistortion;
    return warpedUv;
}

// 알파 무늬의 RGB 평균에서 소실 경계를 뺀다. 남은 피복에 파티클 알파를 곱한 값이 SceneColor.a가 된다.
float RibbonLiquid_Coverage(float3 alphaTexture, float dissolveControl, float alphaStrength, float particleAlpha)
{
    const float alphaCarrier = dot(alphaTexture, float3(0.33333334f, 0.33333334f, 0.33333334f));
    const float dissolveThreshold = 1.f - saturate(dissolveControl);
    return saturate((alphaCarrier - dissolveThreshold) * max(alphaStrength, 0.f)) * saturate(particleAlpha);
}

// 반사 무늬의 RGB 평균을 제곱해 어두운 부분의 기여를 줄인 뒤 저작 색과 발광 세기로 HDR 색을 만든다.
float3 RibbonLiquid_ReflectionRadiance(float3 reflectionTexture, float4 reflectColor, float emissiveIntensity)
{
    const float reflectionCarrier = dot(reflectionTexture, float3(0.33333334f, 0.33333334f, 0.33333334f));
    const float reflectionEnergy = reflectionCarrier * reflectionCarrier;
    return max(reflectColor.rgb, 0.f) * max(reflectColor.w, 0.f) * reflectionEnergy * max(emissiveIntensity, 0.f);
}

#endif // EFFECT_RIBBON_LIQUID01_HLSLI
