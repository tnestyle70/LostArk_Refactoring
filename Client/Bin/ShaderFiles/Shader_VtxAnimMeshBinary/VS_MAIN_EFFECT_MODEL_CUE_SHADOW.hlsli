// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Passes.hlsli의 셰이더 컴파일 선언에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
VS_OUT VS_MAIN_EFFECT_MODEL_CUE_SHADOW(VS_IN input)
{
    // Native coverage keeps the real scene camera/projection; only raster depth
    // uses the shadow light. Reusing its matrices as a camera changes view masks.
    VS_OUT output = VS_MAIN(input);
    output.vPosition = mul(output.vWorldPos,
        mul(g_EffectModelCueShadowLightViewMatrix, g_EffectModelCueShadowLightProjMatrix));
    return output;
}
