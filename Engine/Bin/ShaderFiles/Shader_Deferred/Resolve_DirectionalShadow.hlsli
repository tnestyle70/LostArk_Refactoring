// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Resolve_DirectionalLight.hlsli의 Resolve_DirectionalLight
float Resolve_DirectionalShadow(float4 vWorldPos, float3 vNormal, DEFERRED_LIGHT_INPUT light)
{
    float fShadow = 1.f;
    if (0u != light.flags.z)
    {
        float4 vBiasedWorldPos = vWorldPos;
        vBiasedWorldPos.xyz += normalize(vNormal) * g_fShadowNormalBias;
        float4 vShadowClip = mul(vBiasedWorldPos, g_LightViewMatrix);
        vShadowClip = mul(vShadowClip, g_LightProjMatrix);
        if (vShadowClip.w > 0.f)
        {
            float3 vShadowNDC = vShadowClip.xyz / vShadowClip.w;
            float2 vShadowUV = float2(
                vShadowNDC.x * 0.5f + 0.5f,
                vShadowNDC.y * -0.5f + 0.5f);
            const bool bInsideShadowMap =
                vShadowUV.x >= 0.f && vShadowUV.x <= 1.f &&
                vShadowUV.y >= 0.f && vShadowUV.y <= 1.f &&
                vShadowNDC.z > 0.f && vShadowNDC.z < 1.f;
            if (bInsideShadowMap)
            {
                const float fReceiverDepth =
                    vShadowNDC.z - max(g_fShadowDepthBias, 0.f);
                float fLitSamples = 0.f;
                const int iFilterRadius = (int)min(g_iShadowPCFFilterRadius, 2u);
                [loop]
                for (int iY = -iFilterRadius; iY <= iFilterRadius; ++iY)
                {
                    [loop]
                    for (int iX = -iFilterRadius; iX <= iFilterRadius; ++iX)
                    {
                        const float2 vSampleUV = vShadowUV +
                            float2((float)iX, (float)iY) *
                            g_vShadowTexelSize;
                        const float fStoredDepth =
                            g_LightDepthTexture.SampleLevel(
                                ShadowSampler, vSampleUV, 0.f).r;
                        fLitSamples +=
                            fReceiverDepth <= fStoredDepth ? 1.f : 0.f;
                    }
                }

                const int iFilterWidth = 2 * iFilterRadius + 1;
                // 기본 반경에서는 기존 3×3 가중치 정규화를 유지한다.
                const float fPCF = iFilterRadius == 1 ? fLitSamples / 9.f :
                    fLitSamples / (float)(iFilterWidth * iFilterWidth);
                fShadow = lerp(
                    1.f, fPCF, saturate(g_fShadowStrength));
            }
        }
    }
    return fShadow;
}
