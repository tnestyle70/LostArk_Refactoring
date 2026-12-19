// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_BACKBUFFER PS_MAIN_ZOOM_BLUR(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    float2 vFromCenter = In.vTexcoord - float2(0.5f, 0.5f);
    float fStrength = clamp(g_fPresentationIntensity, 0.f, 8.f) * 0.025f;
    float3 vColor = 0.f;
    float3 vBloom = 0.f;
    [unroll]
    for (int iSample = 0; iSample < 8; ++iSample)
    {
        float fSample = (float)iSample / 7.f;
        float2 vUV = clamp(In.vTexcoord - vFromCenter *
            fStrength * fSample, 0.f, 1.f);
        vColor += g_PostProcessTexture.Sample(
            PostProcessSampler, vUV).rgb;
        vBloom += g_PostBloomTexture.Sample(PostProcessSampler, vUV).rgb;
    }
    vColor *= 0.125f;
    float3 vSource = g_PostProcessTexture.Sample(
        PostProcessSampler, In.vTexcoord).rgb;
    float fMix = saturate(g_fPresentationSecondaryIntensity > 0.f ?
        g_fPresentationSecondaryIntensity : g_fPresentationIntensity);
    Out.vBackBuffer = float4(Sanitize_HDR(
        lerp(vSource, vColor * g_vPresentationTint.rgb, fMix)), 1.f);
    Out.vBloomContribution = float4(Sanitize_HDR(lerp(
        g_PostBloomTexture.Sample(PostProcessSampler, In.vTexcoord).rgb,
        vBloom * 0.125f * g_vPresentationTint.rgb, fMix)), 1.f);
    return Out;
}
