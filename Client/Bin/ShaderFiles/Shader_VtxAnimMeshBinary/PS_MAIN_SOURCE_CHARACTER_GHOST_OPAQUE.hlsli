// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Interface.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
SCENE_COLOR_BLOOM_OUT PS_MAIN_SOURCE_CHARACTER_GHOST_OPAQUE(VS_OUT input, bool frontFace : SV_IsFrontFace)
{
#if SOURCE_CHARACTER_PROGRAM_GROUP == 84
    if (g_SourceCharacterProgram != 84u) discard;
    const float3 camera = -mul((float3x3)g_ViewMatrix, g_ViewMatrix[3].xyz);
    float3 ambient = 0.f;
    [loop] for (uint ambientIndex = 0u; ambientIndex < g_SourceMapForwardLightCount; ++ambientIndex)
    {
        float3 unusedDirection;
        const float attenuation = SourceCharacterForwardLightAttenuation(ambientIndex,
            input.vWorldPos.xyz, input.vNormal.xyz, unusedDirection);
        if (attenuation > 0.f)
            ambient += g_SourceMapForwardLightColorExponent[ambientIndex].rgb *
                g_SourceMapForwardLightAmbient[ambientIndex].rgb * attenuation;
    }
    // Preserve the shipped ghost base input and ambient-light accumulation.
    const SOURCE_CHARACTER_NATIVE_INPUT baseInput = MakeSourceCharacterInput(input.vTexcoord,
        input.vSourceExtraUV, input.vWorldPos.xyz, input.vTangent.xyz, input.vBinormal.xyz,
        input.vNormal.xyz, camera, input.vProjPos, mul(g_ViewMatrix, g_ProjMatrix),
        float3(0.f, 1.f, 0.f), ambient, 1.f, frontFace);
    const SOURCE_CHARACTER_NATIVE_OUTPUT base = SourceCharacterBase84(baseInput, true);
    if (base.discarded) discard;

    float3 direct = 0.f;
    [loop] for (uint index = 0u; index < g_SourceMapForwardLightCount; ++index)
    {
        const float4 colorExponent = g_SourceMapForwardLightColorExponent[index];
        float3 direction;
        const float attenuation = SourceCharacterForwardLightAttenuation(index,
            input.vWorldPos.xyz, input.vNormal.xyz, direction);
        if (attenuation <= 0.f) continue;
        const SOURCE_CHARACTER_NATIVE_INPUT lightInput =
            MakeSourceCharacterForwardLightInput(input, camera, direction, colorExponent.rgb, frontFace);
        const SOURCE_CHARACTER_NATIVE_OUTPUT lit = SourceCharacterLight84(lightInput);
        if (!lit.discarded) direct += lit.targets[0].rgb * attenuation;
    }

    float3 color = base.targets[3].rgb * ambient + direct;
    const float4 fog = EvaluateSceneFog(input.vWorldPos.xyz, camera);
    color = color * fog.w + fog.rgb + base.targets[0].rgb;
    if (g_HasFullSurfaceEmissiveOverride != 0u)
    {
        const float rim = pow(1.f - saturate(dot(normalize(input.vNormal.xyz),
            normalize(camera - input.vWorldPos.xyz))), 1.5f);
        color += g_FullSurfaceEmissiveColor.rgb * g_FullSurfaceEmissiveIntensity * rim;
    }
    return Write_SceneColorAndBloom(float4(color, 1.f));
#else
    // Base FX dispatches program84 to its cohort. Other cohorts cannot draw it.
    discard;
    return (SCENE_COLOR_BLOOM_OUT)0;
#endif
}
