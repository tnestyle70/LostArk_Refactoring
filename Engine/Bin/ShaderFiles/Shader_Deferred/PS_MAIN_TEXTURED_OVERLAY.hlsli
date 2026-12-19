// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_BACKBUFFER PS_MAIN_TEXTURED_OVERLAY(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    float3 source = Sanitize_HDR(g_PostProcessTexture.Sample(
        PostProcessSampler, In.vTexcoord).rgb);
    float4 overlay = Resolve_PresentationOverlay(In.vTexcoord);
    Out.vBackBuffer = float4(Sanitize_HDR(lerp(source, overlay.rgb, overlay.a)), 1.f);
    const float3 sourceBloom = g_PostBloomTexture.Sample(
        PostProcessSampler, In.vTexcoord).rgb;
    Out.vBloomContribution = float4(lerp(sourceBloom,
        Write_SceneBloom(overlay).rgb, overlay.a), 1.f);
    return Out;
}
