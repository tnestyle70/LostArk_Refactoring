// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
float4 PS_SOURCE_LUT_BAKE(PS_IN input) : SV_TARGET0
{
    // FLUTBlender: neutral 격자와 원본 LUT를 합하고 조회 전에 grading한다.
    float2 coordinate = input.vTexcoord - float2(.5f / 256.f, .5f / 16.f);
    float red = frac(coordinate.x * 16.f);
    float blue = coordinate.x - red * (1.f / 16.f);
    float4 color = float4(float3(red, coordinate.y, blue) * g_fSourceNeutralLutWeight * (16.f / 15.f), 0.f);
    color += g_SourceLutInputs[0].SampleLevel(SourceGradingSampler, input.vTexcoord, 0.f) * g_vSourceLutWeights.x;
    color += g_SourceLutInputs[1].SampleLevel(SourceGradingSampler, input.vTexcoord, 0.f) * g_vSourceLutWeights.y;
    color += g_SourceLutInputs[2].SampleLevel(SourceGradingSampler, input.vTexcoord, 0.f) * g_vSourceLutWeights.z;
    color += g_SourceLutInputs[3].SampleLevel(SourceGradingSampler, input.vTexcoord, 0.f) * g_vSourceLutWeights.w;
    return Grade_SourceLut(color);
}
