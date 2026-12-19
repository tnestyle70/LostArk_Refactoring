// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
void PS_MAIN_SOURCE_LIGHT_MASK(PS_IN input)
{
    if (g_DepthTexture.Load(int3(int2(input.vPosition.xy), 0)).w != 5.f)
        discard;
}
