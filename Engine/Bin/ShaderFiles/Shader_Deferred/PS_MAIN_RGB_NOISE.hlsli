// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_BACKBUFFER PS_MAIN_RGB_NOISE(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    float fTick = floor(g_fPresentationTime *
        max(g_fPresentationFrequency, 0.0001f) * 60.f);
    float fNoise = Presentation_Hash(
        floor(In.vTexcoord * float2(320.f, 180.f)) + fTick,
        g_iPresentationSeed) - 0.5f;
    float fOffset = clamp(g_fPresentationIntensity, 0.f, 8.f) *
        fNoise * 0.015f;
    float3 vColor;
    vColor.r = g_PostProcessTexture.Sample(PostProcessSampler,
        clamp(In.vTexcoord + float2(fOffset, 0.f), 0.f, 1.f)).r;
    vColor.g = g_PostProcessTexture.Sample(PostProcessSampler,
        In.vTexcoord).g;
    vColor.b = g_PostProcessTexture.Sample(PostProcessSampler,
        clamp(In.vTexcoord - float2(fOffset, 0.f), 0.f, 1.f)).b;
    vColor += fNoise * clamp(g_fPresentationSecondaryIntensity,
        0.f, 8.f) * g_vPresentationTint.rgb;
    Out.vBackBuffer = float4(Sanitize_HDR(vColor), 1.f);
    float3 vBloom;
    vBloom.r = g_PostBloomTexture.Sample(PostProcessSampler,
        clamp(In.vTexcoord + float2(fOffset, 0.f), 0.f, 1.f)).r;
    vBloom.g = g_PostBloomTexture.Sample(PostProcessSampler,
        In.vTexcoord).g;
    vBloom.b = g_PostBloomTexture.Sample(PostProcessSampler,
        clamp(In.vTexcoord - float2(fOffset, 0.f), 0.f, 1.f)).b;
    Out.vBloomContribution = float4(Sanitize_HDR(vBloom), 1.f);
    return Out;
}
