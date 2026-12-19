#ifndef SHADER_ARTIST31470_ACTIVE003_RIBBON_MATERIAL_HLSLI
#define SHADER_ARTIST31470_ACTIVE003_RIBBON_MATERIAL_HLSLI

/*
 * Bounded reconstructed material for Artist F source-active-003.
 *
 * The cooked parent graph is incomplete.  This function therefore keeps RGB
 * as an explicitly bounded two-texture carrier, but derives coverage from the
 * strictly pinned use_gra_r_channel=true lane and gra_pow=1.5 source rows.
 * Neither opaque DDS container alpha is a coverage source.  All four
 * DynamicParameter lanes and RT1 remain explicitly suppressed.
 */
// Shade_Artist31470Active003RibbonMaterial이 검사한 두 텍스처의 RGB와 재질 색을 넘긴다.
// 원본 그래프에서 확인된 gra_pow는 첫 텍스처의 R에 적용한다. 정점 알파는 리본의 피복률을 조절하며, 두 DDS의 알파는 사용하지 않는다.
float4 EvaluateArtist003RibbonColorAndCoverage(float3 mainRgb, float3 detailRgb,
    float4 color, float vertexAlpha, float coveragePower)
{
    const float3 boundedRgb = mainRgb *
        (0.5f + 0.5f * detailRgb) * color.rgb * max(color.a, 0.f);
    const float coverage = pow(saturate(mainRgb.r), coveragePower) *
        max(vertexAlpha, 0.f);

    return float4(clamp(boundedRgb,
        float3(0.f, 0.f, 0.f), float3(16.f, 16.f, 16.f)),
        saturate(coverage));
}

// 호출 위치 · Shader_VtxEffectTrail.hlsl의 PS_MATERIAL
// 이 단계는 g_SourceTexture0, g_SourceTexture1 텍스처에서 값을 읽는다.
EFFECT_PS_OUT Shade_Artist31470Active003RibbonMaterial(
    float2 sourceUV,
    float4 vertexColor)
{
    EFFECT_PS_OUT output = (EFFECT_PS_OUT)0;
    if (g_RuntimeMaterialV2TextureLaneCount != 2u ||
        g_RuntimeMaterialV2TextureMask != 0x03u ||
        g_RuntimeMaterialV2DynamicConsumedMask != 0u ||
        g_RuntimeMaterialV2DynamicSuppressedMask != 0x0fu ||
        g_RuntimeMaterialV2ParticleColorPolicy !=
            RUNTIME_MATERIAL_V2_BLOCKED_COLOROVERLIFE_RGB_SUPPRESSED_V1 ||
        g_RuntimeMaterialV2ParticleColorConsumedMask != 0x08u ||
        g_RuntimeMaterialV2ParticleColorSuppressedMask != 0x07u ||
        g_RuntimeMaterialV2ScalarCount != 14u ||
        g_RuntimeMaterialV2VectorCount != 1u ||
        g_RuntimeMaterialV2InputCount != 17u ||
        any(g_RuntimeMaterialV2InputConsumedMask !=
            uint2(0x00010481u, 0u)) ||
        any(g_RuntimeMaterialV2InputSuppressedMask !=
            uint2(0x0000fb7eu, 0u)) ||
        any(g_RuntimeMaterialV2VectorComponentConsumedMask !=
            uint3(0x0fu, 0u, 0u)) ||
        any(g_RuntimeMaterialV2VectorComponentSuppressedMask !=
            uint3(0u, 0u, 0u)) ||
        g_RuntimeMaterialV2StaticInputCount != 1u ||
        g_RuntimeMaterialV2StaticSelectedMask != 0x01u ||
        g_RuntimeMaterialV2StaticConsumedMask != 0x01u ||
        g_RuntimeMaterialV2StaticSuppressedMask != 0u ||
        g_RuntimeMaterialV2RenderInputCount != 6u ||
        g_RuntimeMaterialV2RenderConsumedMask != 0x2fu ||
        g_RuntimeMaterialV2RenderSuppressedMask != 0x10u)
    {
        clip(-1.f);
        return output;
    }

    const float signedPower = g_RuntimeMaterialV2ScalarBlocks[3].y;
    const float4 color = g_RuntimeMaterialV2Vectors[0];
    if (!all(isfinite(sourceUV)) || !isfinite(signedPower) ||
        !all(isfinite(vertexColor)) || !all(isfinite(color)) ||
        signedPower <= 0.f)
    {
        clip(-1.f);
        return output;
    }

    const float4 texture0 = g_SourceTexture0.Sample(
        g_RuntimeMaterialV2Sampler0, sourceUV);
    const float4 texture1 = g_SourceTexture1.Sample(
        g_RuntimeMaterialV2Sampler1, sourceUV);
    if (!all(isfinite(texture0)) || !all(isfinite(texture1)))
    {
        clip(-1.f);
        return output;
    }

    output.SceneColor = EvaluateArtist003RibbonColorAndCoverage(
        texture0.rgb, texture1.rgb, color, vertexColor.a, signedPower);
    output.Distortion = float4(0.f, 0.f, 0.f, 0.f);
    return output;
}

#endif
