// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
float4 PS_MAIN_PORTRAIT_RESOLVE(PS_IN In) : SV_TARGET0
{
    const float coverage = saturate(g_SceneHDRTexture.Sample(
        PostProcessSampler, saturate(In.vTexcoord)).a);
    if (coverage <= 1e-4f)
        return float4(0.f, 0.f, 0.f, 0.f);
    return float4(Resolve_FinalFXAA(In.vTexcoord), coverage);
}
