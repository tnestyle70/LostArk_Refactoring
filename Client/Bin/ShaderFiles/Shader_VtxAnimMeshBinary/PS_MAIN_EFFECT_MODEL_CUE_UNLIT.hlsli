// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT PS_MAIN_EFFECT_MODEL_CUE_UNLIT(VS_OUT input, bool frontFace : SV_IsFrontFace)
{
    PS_OUT output = Evaluate_Material(input, true, 0.3f, frontFace);
    output.vEmissive.rgb += output.vDiffuse.rgb;
    output.vDiffuse.rgb = 0.f;
    output.vNormal.a = 0.f;
    output.vDepth.zw = 0.f;
    output.vMaterialSpecular = 0.f;
    output.vCharacterSurface = 0.f;
    output.vCharacterGeometry = 0.f;
    return output;
}
