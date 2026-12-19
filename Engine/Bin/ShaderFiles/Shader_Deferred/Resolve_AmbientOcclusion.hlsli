// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_COMBINED.hlsli의 PS_MAIN_COMBINED
float Resolve_AmbientOcclusion(float2 vTexcoord)
{
    float fAmbientOcclusion = 1.f;
    if (0u != g_iSSAOEnabled)
    {
        fAmbientOcclusion = saturate(g_SSAOTexture.Sample(
            PostProcessSampler, vTexcoord).r);
    }
    return fAmbientOcclusion;
}
