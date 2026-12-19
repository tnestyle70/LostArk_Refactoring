// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · PS_MAIN_SSAO_RAW.hlsli의 PS_MAIN_SSAO_RAW
PS_OUT_BACKBUFFER Evaluate_HorizonAO(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    Out.vBackBuffer = 1.f;
    if (!isfinite(g_fSSAORadius) || g_fSSAORadius <= 0.f ||
        !isfinite(g_fSSAOBias) || g_fSSAOBias < 0.f || g_fSSAOBias >= g_fSSAORadius ||
        !isfinite(g_fSSAOIntensity) || g_fSSAOIntensity <= 0.f ||
        !isfinite(g_fSSAOPower) || g_fSSAOPower <= 0.f ||
        !isfinite(g_fSSAODistanceFade) || g_fSSAODistanceFade < g_fSSAORadius ||
        (g_iSSAOSampleCount != 4u && g_iSSAOSampleCount != 8u && g_iSSAOSampleCount != 12u) ||
        !all(isfinite(g_vSSAOTexelSize)) || any(g_vSSAOTexelSize <= 0.f)) return Out;
    float3 center;
    if (!HorizonAOPosition(In.vTexcoord, center))
        return Out;
    float3 normal = Decode_SSAOViewNormal(In.vTexcoord);
    float lengthSquared = dot(center, center);
    if (!all(isfinite(normal)) || !isfinite(lengthSquared) || lengthSquared < .000001f)
        return Out;
    float3 view = -center * rsqrt(lengthSquared);
    if (dot(normal, view) < 0.f)
        normal = -normal;
    float normalView = dot(normal, view);
    if (normalView < .0001f)
        return Out;
    float projectionY = abs(g_CameraProjMatrix[1][1]);
    if (!isfinite(projectionY) || projectionY < .0001f)
        return Out;
    float radiusPixels = clamp(g_fSSAORadius * projectionY * .5f /
        (center.z * g_vSSAOTexelSize.y), 1.f, 64.f);
    float rotation = SSAO_Hash(floor(In.vTexcoord / g_vSSAOTexelSize)) * 6.28318530718f;
    float occlusion = 0.f;
    [loop] for (uint directionIndex = 0u; directionIndex < g_iSSAOSampleCount; ++directionIndex)
    {
        float angle = rotation + (float)directionIndex * (6.28318530718f / (float)g_iSSAOSampleCount);
        float2 direction = float2(cos(angle), sin(angle));
        float horizon = 0.f;
        float directionOcclusion = 0.f;
        [unroll] for (uint stepIndex = 1u; stepIndex <= 4u; ++stepIndex)
        {
            float fraction = (float)stepIndex * .25f;
            float2 sampleUv = In.vTexcoord + direction * radiusPixels * fraction * g_vSSAOTexelSize;
            float3 samplePosition;
            if (!HorizonAOPosition(sampleUv, samplePosition))
                continue;
            float3 delta = samplePosition - center;
            float distanceSquared = dot(delta, delta);
            if (!isfinite(distanceSquared) || distanceSquared <= .000001f ||
                distanceSquared >= g_fSSAORadius * g_fSSAORadius) continue;
            // pixel snapping이 같은 방위각의 각 표본 방향을 바꿀 수 있다.
            // 실제 표본 광선에서 tangent를 계산해 기울어진 평면의 불필요한 차폐를 피한다.
            float3 slice = delta - view * dot(delta, view);
            float sliceLength = dot(slice, slice);
            if (!isfinite(sliceLength) || sliceLength < .000001f)
                continue;
            slice *= rsqrt(sliceLength);
            float normalSlice = dot(normal, slice);
            float tangentSin = -normalSlice * rsqrt(normalView * normalView + normalSlice * normalSlice);
            float sampleHorizon = max(0.f, dot(delta, view) * rsqrt(distanceSquared) -
                tangentSin - g_fSSAOBias / g_fSSAORadius);
            if (sampleHorizon > horizon)
            {
                float attenuation = saturate(1.f - distanceSquared / (g_fSSAORadius * g_fSSAORadius));
                directionOcclusion += (sampleHorizon - horizon) * attenuation;
                horizon = sampleHorizon;
            }
        }
        occlusion += directionOcclusion;
    }
    float ao = pow(saturate(1.f - occlusion / (float)g_iSSAOSampleCount * g_fSSAOIntensity), g_fSSAOPower);
    float fadeStart = max(g_fSSAODistanceFade * .65f, g_fSSAORadius);
    float fade = saturate((center.z - fadeStart) / max(g_fSSAODistanceFade - fadeStart, .001f));
    Out.vBackBuffer = isfinite(ao) ? lerp(ao, 1.f, fade) : 1.f;
    return Out;
}
