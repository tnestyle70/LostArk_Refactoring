// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_BACKBUFFER PS_MAIN_SSAO_BLUR(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    float4 vCenterDepthDesc = g_DepthTexture.Sample(
        PostProcessSampler, In.vTexcoord);
    if (Is_SSAOBackground(vCenterDepthDesc))
    {
        Out.vBackBuffer = 1.f;
        return Out;
    }

    float fCenterViewDepth = vCenterDepthDesc.y * 1000.f;
    float3 vCenterNormal = Decode_SSAONormal(In.vTexcoord);
    float fDepthSigma = max(
        g_fSSAORadius * 0.25f, g_fSSAOBias * 4.f + 0.001f);
    float fWeightedAO = 0.f;
    float fWeight = 0.f;

    [unroll]
    for (int iY = -2; iY <= 2; ++iY)
    {
        [unroll]
        for (int iX = -2; iX <= 2; ++iX)
        {
            float2 vOffset = float2((float)iX, (float)iY);
            float2 vSampleUV = clamp(
                In.vTexcoord + vOffset * g_vSSAOTexelSize, 0.f, 1.f);
            float4 vSampleDepthDesc = g_DepthTexture.Sample(
                PostProcessSampler, vSampleUV);
            if (Is_SSAOBackground(vSampleDepthDesc))
                continue;

            float fSampleViewDepth = vSampleDepthDesc.y * 1000.f;
            float3 vSampleNormal = Decode_SSAONormal(vSampleUV);
            float fSpatialWeight = exp(-dot(vOffset, vOffset) * 0.35f);
            float fDepthWeight = exp(-abs(
                fCenterViewDepth - fSampleViewDepth) / fDepthSigma);
            float fNormalWeight = pow(
                saturate(dot(vCenterNormal, vSampleNormal)), 16.f);
            float fSampleWeight =
                fSpatialWeight * fDepthWeight * fNormalWeight;
            fWeightedAO += g_SSAOTexture.Sample(
                PostProcessSampler, vSampleUV).r * fSampleWeight;
            fWeight += fSampleWeight;
        }
    }

    float fCenterAO = g_SSAOTexture.Sample(
        PostProcessSampler, In.vTexcoord).r;
    float fAmbientOcclusion = fWeight > 0.00001f ?
        fWeightedAO / fWeight : fCenterAO;
    Out.vBackBuffer = saturate(fAmbientOcclusion);
    return Out;
}
