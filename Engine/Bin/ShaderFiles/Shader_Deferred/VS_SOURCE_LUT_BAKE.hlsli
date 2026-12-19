// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Interface.hlsli의 셰이더 컴파일 선언에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
VS_OUT VS_SOURCE_LUT_BAKE(VS_IN input)
{
    VS_OUT output;
    output.vPosition = float4(input.vPosition.xy * 2.f, 0.f, 1.f);
    output.vTexcoord = input.vTexcoord;
    return output;
}
