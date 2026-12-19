// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_BACKBUFFER PS_MAIN_FILM_NOISE(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    float fTick = floor(g_fPresentationTime *
        max(g_fPresentationFrequency, 0.0001f) * 60.f);
    float fNoise = Presentation_Hash(
        floor(In.vTexcoord * float2(1024.f, 1024.f)) + fTick,
        g_iPresentationSeed) * 2.f - 1.f;
    float fScan = sin((In.vTexcoord.y + g_fPresentationTime) *
        max(g_fPresentationFrequency, 1.f) * 256.f);
    float3 vSource = g_PostProcessTexture.Sample(
        PostProcessSampler, In.vTexcoord).rgb;
    float3 vNoise = (fNoise * clamp(g_fPresentationIntensity, 0.f, 8.f) +
        fScan * clamp(g_fPresentationSecondaryIntensity, 0.f, 8.f)) *
        g_vPresentationTint.rgb;
    Out.vBackBuffer = float4(Sanitize_HDR(vSource + vNoise), 1.f);
    // film/noise는 화면 색 연산이며 새로운 스킬 발광 기여가 아니다.
    Out.vBloomContribution = float4(g_PostBloomTexture.Sample(
        PostProcessSampler, In.vTexcoord).rgb, 1.f);
    return Out;
}
