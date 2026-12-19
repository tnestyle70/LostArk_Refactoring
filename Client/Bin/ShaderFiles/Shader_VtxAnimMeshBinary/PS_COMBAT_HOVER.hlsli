// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT PS_COMBAT_HOVER(VS_OUT input, bool frontFace : SV_IsFrontFace)
{
    if (frontFace != (g_CombatHoverReflected != 0u)) discard;
    Evaluate_Material(input, true, .3f, true);
    PS_OUT output = (PS_OUT)0;
    output.vDepth = float4(input.vProjPos.z / input.vProjPos.w,
        input.vProjPos.w / 1000.f, 0.f, 1.f);
    output.vEmissive = float4(2.f * (254.f / 255.f), 0.f, 0.f, 0.f);
    return output;
}
