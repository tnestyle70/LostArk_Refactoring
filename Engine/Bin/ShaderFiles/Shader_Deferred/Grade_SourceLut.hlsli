// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_SOURCE_LUT_BAKE.hlsli의 PS_SOURCE_LUT_BAKE
float4 Grade_SourceLut(float4 color)
{
    float3 graded = saturate(color.rgb - g_vSourceGradingParameters[0].rgb) * g_vSourceGradingParameters[1].rgb;
    graded = pow(max(graded, 1.e-8f), g_vSourceGradingParameters[2].rgb);
    float gray = dot(graded, g_vSourceGradingParameters[3].rgb);
    graded = graded * g_vSourceGradingParameters[0].w + gray;
    graded = graded * g_vSourceGradingParameters[5].rgb + g_vSourceGradingParameters[6].rgb;
    color.rgb = graded * g_vSourceGradingParameters[4].rgb;
    return pow(max(color, 1.e-8f), 2.2f * g_vSourceGradingParameters[5].w);
}
