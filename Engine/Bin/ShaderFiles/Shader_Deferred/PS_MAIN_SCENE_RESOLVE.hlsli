// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_BACKBUFFER PS_MAIN_SCENE_RESOLVE(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    const float4 distortion = g_DistortionTexture.Sample(PostProcessSampler, In.vTexcoord);
    const float2 ordinary = clamp(distortion.rg, -0.05f, 0.05f);
    const float2 vDistortion = Resolve_ProtectedNoiseOffset(In.vTexcoord, ordinary, distortion.ba);
    float3 vScene = Sanitize_HDR(g_SceneHDRTexture.Sample(
        PostProcessSampler, In.vTexcoord + vDistortion).rgb);
    Out.vBackBuffer = float4(vScene, 1.f);
    Out.vBloomContribution = float4(Sanitize_HDR(g_SceneBloomTexture.Sample(
        PostProcessSampler, In.vTexcoord + vDistortion).rgb), 1.f);
    return Out;
}
