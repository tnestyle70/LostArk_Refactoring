// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxMeshBinary_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_DEFERRED_EMISSIVE_OVERLAY PS_MAIN_DEFERRED_EMISSIVE_OVERLAY(
    VS_OUT input)
{
    clip((float)g_HasEmissiveTexture - 0.5f);

    const float3 emissive = pow(saturate(g_EmissiveTexture.Sample(
        SurfaceAnisotropicSampler, input.vTexcoord).rgb),
        float3(g_EmissiveMaskPower, g_EmissiveMaskPower,
            g_EmissiveMaskPower));
    clip(max(emissive.r, max(emissive.g, emissive.b)) - (1.f / 255.f));

    /* The crack layer shares one UV region between the plate tops and the
       gap walls: 69% of the gap-interior texels are also covered by
       up-facing triangles, so the mask cannot separate them. Geometry
       decides instead, and only surfaces that face away from up belong
       inside the gap. The band is soft because the shared vertex normal
       turns over across that edge. */
    const float upFacing = saturate(normalize(input.vNormal.xyz).y);
    const float gapWeight = 1.f - smoothstep(0.35f, 0.70f, upFacing);
    clip(gapWeight - (1.f / 255.f));

    PS_OUT_DEFERRED_EMISSIVE_OVERLAY output;
    output.vEmissive =
        emissive * g_EmissiveColor.rgb * g_EmissiveIntensity * gapWeight;
    return output;
}
