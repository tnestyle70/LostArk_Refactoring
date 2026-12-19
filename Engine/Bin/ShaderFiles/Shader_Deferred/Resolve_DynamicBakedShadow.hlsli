// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · PS_MAIN_COMBINED.hlsli의 PS_MAIN_COMBINED
float Resolve_DynamicBakedShadow(float3 position, float3 normal)
{
    if (g_iDynamicBakedShadowEnabled == 0u || g_fDynamicBakedShadowStrength <= 0.f)
        return 1.f;
    const float4 clip = mul(mul(float4(position + normalize(normal) *
        g_fShadowNormalBias, 1.f), g_LightViewMatrix), g_LightProjMatrix);
    if (clip.w <= 0.f)
        return 1.f;
    const float3 ndc = clip.xyz / clip.w;
    const float2 uv = ndc.xy * float2(.5f, -.5f) + .5f;
    if (any(uv < 0.f) || any(uv > 1.f) || ndc.z <= 0.f || ndc.z >= 1.f)
        return 1.f;
    const float receiver = ndc.z - max(g_fShadowDepthBias, 0.f);
    float occluded = 0.f;
    const int radius = (int)min(g_iShadowPCFFilterRadius, 2u);
    [loop] for (int y = -radius; y <= radius; ++y)
    {
        [loop] for (int x = -radius; x <= radius; ++x)
        {
            const float2 sampleUV = uv + float2(x, y) * g_vShadowTexelSize;
            const float complete = g_LightDepthTexture.SampleLevel(ShadowSampler, sampleUV, 0.f).r;
            const float fixedDepth = g_StaticLightDepthTexture.SampleLevel(ShadowSampler, sampleUV, 0.f).r;
            // 동일한 정적 깊이로 RNM을 다시 어둡게 하지 않는다. RNM에 포함되지 않은
            // 더 가까운 움직이는 caster는 추가 가림으로 반영할 수 있다.
            occluded += complete + 0.000001f < fixedDepth && receiver > complete ? 1.f : 0.f;
        }
    }
    const int width = 2 * radius + 1;
    const float filtered = radius == 1 ? occluded / 9.f : occluded / (float)(width * width);
    return 1.f - filtered * saturate(g_fDynamicBakedShadowStrength);
}
