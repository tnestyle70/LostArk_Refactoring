// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_BACKBUFFER PS_MAIN_CHROMATIC_ABERRATION(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    float2 vFromCenter = In.vTexcoord - float2(0.5f, 0.5f);
    float fExponent = g_fPresentationSecondaryIntensity > 0.f ?
        clamp(g_fPresentationSecondaryIntensity, 0.5f, 8.f) : 2.f;
    float fFalloff = pow(saturate(length(vFromCenter) * 1.41421f), fExponent);
    float2 vShift = vFromCenter *
        clamp(g_fPresentationIntensity, 0.f, 8.f) * 0.012f * fFalloff;
    float3 vColor;
    vColor.r = g_PostProcessTexture.Sample(PostProcessSampler,
        clamp(In.vTexcoord + vShift, 0.f, 1.f)).r;
    vColor.g = g_PostProcessTexture.Sample(PostProcessSampler,
        In.vTexcoord).g;
    vColor.b = g_PostProcessTexture.Sample(PostProcessSampler,
        clamp(In.vTexcoord - vShift, 0.f, 1.f)).b;
    Out.vBackBuffer = float4(Sanitize_HDR(
        vColor * g_vPresentationTint.rgb), 1.f);
    float3 vBloom;
    vBloom.r = g_PostBloomTexture.Sample(PostProcessSampler,
        clamp(In.vTexcoord + vShift, 0.f, 1.f)).r;
    vBloom.g = g_PostBloomTexture.Sample(PostProcessSampler,
        In.vTexcoord).g;
    vBloom.b = g_PostBloomTexture.Sample(PostProcessSampler,
        clamp(In.vTexcoord - vShift, 0.f, 1.f)).b;
    Out.vBloomContribution = float4(Sanitize_HDR(vBloom * g_vPresentationTint.rgb), 1.f);
    return Out;
}
