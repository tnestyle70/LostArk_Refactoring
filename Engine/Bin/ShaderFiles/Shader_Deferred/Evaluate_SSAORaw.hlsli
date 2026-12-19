// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · PS_MAIN_SSAO_RAW.hlsli의 PS_MAIN_SSAO_RAW
PS_OUT_BACKBUFFER Evaluate_SSAORaw(PS_IN In, int iSampleCount)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    float4 vCenterDepthDesc = g_DepthTexture.Sample(
        PostProcessSampler, In.vTexcoord);
    if (Is_SSAOBackground(vCenterDepthDesc))
    {
        Out.vBackBuffer = 1.f;
        return Out;
    }

    float fCenterViewDepth = max(vCenterDepthDesc.y * 1000.f, 0.001f);
    float3 vCenterViewPosition = Reconstruct_SSAOViewPosition(
        In.vTexcoord, vCenterDepthDesc);
    float3 vCenterNormal = Decode_SSAOViewNormal(In.vTexcoord);
    if (dot(vCenterNormal, vCenterViewPosition) > 0.f)
        vCenterNormal *= -1.f;
    float fProjectionY = max(abs(g_CameraProjMatrix[1][1]), 0.0001f);
    float fRadiusPixels = clamp(
        g_fSSAORadius * fProjectionY * 0.5f /
        (fCenterViewDepth * max(g_vSSAOTexelSize.y, 0.000001f)),
        1.f, 64.f);
    float2 vPixel = floor(In.vTexcoord /
        max(g_vSSAOTexelSize, 0.000001f));
    float fRotation = SSAO_Hash(vPixel) * 6.28318530718f;
    float fOcclusion = 0.f;
    float fWeight = 0.f;

    [unroll]
    for (int iSample = 0; iSample < iSampleCount; ++iSample)
    {
        float fSampleFraction = ((float)iSample + 0.5f) / (float)iSampleCount;
        float fAngle = fRotation + fSampleFraction * 6.28318530718f;
        float fSampleRadius = lerp(0.25f, 1.f, fSampleFraction);
        float2 vDirection = float2(cos(fAngle), sin(fAngle));
        float2 vSampleUV = In.vTexcoord + vDirection *
            fRadiusPixels * fSampleRadius * g_vSSAOTexelSize;
        if (vSampleUV.x <= 0.f || vSampleUV.x >= 1.f ||
            vSampleUV.y <= 0.f || vSampleUV.y >= 1.f)
        {
            continue;
        }
        float4 vSampleDepthDesc = g_DepthTexture.Sample(
            PostProcessSampler, vSampleUV);
        if (Is_SSAOBackground(vSampleDepthDesc))
            continue;

        float3 vSampleViewPosition = Reconstruct_SSAOViewPosition(
            vSampleUV, vSampleDepthDesc);
        float3 vCenterToSample =
            vSampleViewPosition - vCenterViewPosition;
        float fSampleDistance = length(vCenterToSample);
        if (fSampleDistance <= 0.0001f ||
            fSampleDistance >= g_fSSAORadius)
        {
            continue;
        }

        float fRangeWeight = saturate(
            1.f - fSampleDistance / max(g_fSSAORadius, 0.001f));
        float fHemisphereOcclusion = saturate(
            (dot(vCenterNormal, vCenterToSample) - g_fSSAOBias) /
            max(fSampleDistance, 0.001f));
        float fRadialWeight = lerp(1.f, 0.5f, fSampleFraction);
        float fSampleWeight = fRangeWeight * fRadialWeight;
        fWeight += fSampleWeight;
        fOcclusion += fHemisphereOcclusion * fSampleWeight;
    }

    fOcclusion = fWeight > 0.00001f ? fOcclusion / fWeight : 0.f;
    float fAmbientOcclusion = pow(saturate(
        1.f - fOcclusion * g_fSSAOIntensity), g_fSSAOPower);
    float fFadeStart = max(
        g_fSSAODistanceFade * 0.65f, g_fSSAORadius);
    float fDistanceFade = saturate(
        (fCenterViewDepth - fFadeStart) /
        max(g_fSSAODistanceFade - fFadeStart, 0.001f));
    fAmbientOcclusion = lerp(fAmbientOcclusion, 1.f, fDistanceFade);
    Out.vBackBuffer = fAmbientOcclusion;
    return Out;
}
