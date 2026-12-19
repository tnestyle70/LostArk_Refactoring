// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Interface.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
SCENE_COLOR_BLOOM_OUT PS_MAIN_EFFECT_MODEL_CUE_NATIVE(VS_OUT input, bool frontFace : SV_IsFrontFace)
{
    g_EffectSceneReadMode = 0u;
    g_EffectSceneSampleUsed = false;
    const float4 color = Evaluate_EffectModelCueNative(input, frontFace);
    SCENE_COLOR_BLOOM_OUT output = Write_SceneColorAndBloom(color);
    if (!g_EffectSceneSampleUsed) return output;
    g_EffectSceneReadMode = 1u;
    const float4 transported = Evaluate_EffectModelCueNative(input, frontFace);
    g_EffectSceneReadMode = 2u;
    const float4 emission = Evaluate_EffectModelCueNative(input, frontFace);
    g_EffectSceneReadMode = 0u;
    output.BloomContribution = float4(transported.rgb - emission.rgb +
        Write_SceneBloom(emission).rgb, color.a);
    return output;
}
