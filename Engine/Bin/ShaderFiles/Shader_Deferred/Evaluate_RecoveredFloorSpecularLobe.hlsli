// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Resolve_LocalLight.hlsli의 Resolve_LocalLight
float Evaluate_RecoveredFloorSpecularLobe(float3 normal, float3 viewDirection,
    float3 lightDirection, float specularPower)
{
    const float3 sum = normalize(lightDirection) + normalize(viewDirection);
    const float3 halfVector = sum * rsqrt(max(dot(sum, sum), 1e-12f));
    const float ndoth = abs(dot(normalize(normal), halfVector));
    return ndoth < 0.000001f ? 0.f : min(pow(ndoth, specularPower), 1.f);
}
