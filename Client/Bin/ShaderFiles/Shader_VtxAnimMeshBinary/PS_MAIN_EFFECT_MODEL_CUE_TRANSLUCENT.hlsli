// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
SCENE_COLOR_BLOOM_OUT PS_MAIN_EFFECT_MODEL_CUE_TRANSLUCENT(VS_OUT input)
{
    float4 diffuse = g_DiffuseTexture.Sample(MaterialAnisotropicSampler, input.vTexcoord);
    diffuse.rgb *= g_EffectModelCueColorMultiply.rgb;
    diffuse.a = saturate(
        diffuse.a * g_EffectModelCueColorMultiply.a * g_EffectModelCueOpacity);
    if (diffuse.a <= 0.f)
        discard;
    return Write_SceneColorAndBloom(diffuse);
}
