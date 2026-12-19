// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Evaluate_EffectModelCueNative.hlsli의 Evaluate_EffectModelCueNative
float3 SourceCharacterForwardAmbient(float3 worldPosition, float3 normal)
{
    float3 ambient = 0.f;
    [loop] for (uint ambientIndex = 0u; ambientIndex < g_SourceMapForwardLightCount; ++ambientIndex)
    {
        float3 unusedDirection;
        const float attenuation = SourceCharacterForwardLightAttenuation(ambientIndex,
            worldPosition, normal, unusedDirection);
        if (attenuation > 0.f)
            ambient += g_SourceMapForwardLightColorExponent[ambientIndex].rgb *
                g_SourceMapForwardLightAmbient[ambientIndex].rgb * attenuation;
    }
    return ambient;
}
