// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Evaluate_EffectModelCueNative.hlsli의 Evaluate_EffectModelCueNative
float SourceCharacterForwardLightAttenuation(uint index, float3 worldPosition, float3 normal,
    out float3 direction)
{
    const float4 directionType = g_SourceMapForwardLightDirectionType[index];
    direction = -directionType.xyz;
    if (directionType.w <= 1.f)
        return 1.f;
    const float4 positionRange = g_SourceMapForwardLightPositionRange[index];
    const float3 delta = positionRange.xyz - worldPosition;
    const float distance = length(delta);
    direction = distance > 1e-6f ? delta / distance : normal;
    float attenuation = pow(saturate((positionRange.w - distance) /
        max(positionRange.w, 1e-6f)), g_SourceMapForwardLightColorExponent[index].w);
    if (directionType.w > 2.f)
    {
        const float4 coneShadow = g_SourceMapForwardLightConeShadow[index];
        const float cone = saturate((dot(-direction, SourceCharacterSafeUnit(directionType.xyz)) -
            coneShadow.y) / max(coneShadow.x - coneShadow.y, .0001f));
        attenuation *= cone * cone;
    }
    return attenuation;
}
