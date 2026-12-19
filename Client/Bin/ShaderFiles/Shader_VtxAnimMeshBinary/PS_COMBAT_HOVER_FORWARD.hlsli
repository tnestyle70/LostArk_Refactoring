// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
SCENE_COLOR_BLOOM_OUT PS_COMBAT_HOVER_FORWARD(VS_OUT input, bool frontFace : SV_IsFrontFace)
{
    if (frontFace != (g_CombatHoverReflected != 0u)) discard;
#if SOURCE_CHARACTER_PROGRAM_GROUP == 84
    if (g_SourceCharacterProgram == 84u)
    {
        // Match the live opaque ghost pass16; packed zero alpha is not a hole.
        const float3 camera = -mul((float3x3)g_ViewMatrix, g_ViewMatrix[3].xyz);
        const SOURCE_CHARACTER_NATIVE_INPUT nativeInput = MakeSourceCharacterInput(input.vTexcoord,
            input.vSourceExtraUV, input.vWorldPos.xyz, input.vTangent.xyz, input.vBinormal.xyz,
            input.vNormal.xyz, camera, input.vProjPos, mul(g_ViewMatrix, g_ProjMatrix),
            float3(0.f, 1.f, 0.f), 0.f, 1.f, true);
        const SOURCE_CHARACTER_NATIVE_OUTPUT native = SourceCharacterBase84(nativeInput, true);
        if (native.discarded) discard;
    }
    else
#endif
        Evaluate_Material(input, true, .3f, true);
    return Write_SceneColorAndBloom(float4(2.f * (254.f / 255.f), 0.f, 0.f, 1.f));
}
