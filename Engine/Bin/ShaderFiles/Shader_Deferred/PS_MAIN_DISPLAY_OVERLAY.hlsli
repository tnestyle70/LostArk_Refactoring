// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_BACKBUFFER PS_MAIN_DISPLAY_OVERLAY(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    float4 overlay = Resolve_PresentationOverlay(In.vTexcoord);
    // sRGB texture view는 이미 선형 값으로 decode한다. 표시 이미지는 한 번만 encode하고
    // scene의 exposure·film curve·Bloom·gamma 설정은 적용하지 않는다.
    float3 linearColor = saturate(overlay.rgb);
    float3 low = linearColor * 12.92f;
    float3 high = 1.055f * pow(linearColor, 1.f / 2.4f) - 0.055f;
    float3 displayColor = float3(
        linearColor.r <= 0.0031308f ? low.r : high.r,
        linearColor.g <= 0.0031308f ? low.g : high.g,
        linearColor.b <= 0.0031308f ? low.b : high.b);
    Out.vBackBuffer = float4(displayColor, overlay.a);
    return Out;
}
