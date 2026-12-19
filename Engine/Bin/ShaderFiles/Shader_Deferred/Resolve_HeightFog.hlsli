// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · PS_MAIN_COMBINED.hlsli의 PS_MAIN_COMBINED
float3 Resolve_HeightFog(float3 vLitColor, float2 vTexcoord)
{
    if (0u == g_iHeightFogEnabled)
        return vLitColor;

    const vector vDepthDesc = g_DepthTexture.Sample(LinearSampler, vTexcoord);
    /* 아직 기록되지 않은 depth texel은 빈 배경이므로 안개를 받는 표면으로 취급하지 않는다. */
    if (vDepthDesc.y <= 0.f)
        return vLitColor;
    // native black blocker는 안개를 끈다. row -1에는 character light 소유자가 없다.
    if (vDepthDesc.w == 5.f && vDepthDesc.z == -1.f)
        return vLitColor;

    const float fViewZ = vDepthDesc.y * 1000.f;
    vector vWorldPos;
    vWorldPos.x = vTexcoord.x * 2.f - 1.f;
    vWorldPos.y = vTexcoord.y * -2.f + 1.f;
    vWorldPos.z = vDepthDesc.x;
    vWorldPos.w = 1.f;
    vWorldPos = vWorldPos * fViewZ;
    vWorldPos = mul(vWorldPos, g_ProjMatrixInverse);
    vWorldPos = mul(vWorldPos, g_ViewMatrixInverse);

    const float4 transfer = EvaluateSceneFog(vWorldPos.xyz, g_vCamPosition.xyz);
    return vLitColor * transfer.w + transfer.rgb;
}
