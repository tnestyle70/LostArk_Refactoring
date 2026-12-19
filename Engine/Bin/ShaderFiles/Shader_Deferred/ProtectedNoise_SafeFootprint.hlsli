// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Resolve_ProtectedNoiseOffset.hlsli의 Resolve_ProtectedNoiseOffset
bool ProtectedNoise_SafeFootprint(float2 uv, int2 dimensions, int2 centerPixel,
    float4 centerDepth, float2 depthSlope)
{
    if (any(uv < 0.f) || any(uv > 1.f))
        return false;
    const float2 texel = uv * float2(dimensions) - .5f;
    const int2 first = int2(floor(texel));
    const float2 fraction = frac(texel);
    // 깊이 허용치는 5cm이며 작은 float 정밀도 하한도 유지한다.
    const float tolerance = max(0.0000001f,
        abs(1.f - centerDepth.x) * .05f / max(centerDepth.y * 1000.f, .05f));
    [unroll] for (int y = 0; y < 2; ++y)
    [unroll] for (int x = 0; x < 2; ++x)
    {
        const float weight = (x ? fraction.x : 1.f - fraction.x) *
            (y ? fraction.y : 1.f - fraction.y);
        if (weight <= 0.000001f)
            continue;
        const int2 pixel = clamp(first + int2(x, y), int2(0, 0), dimensions - 1);
        const float4 depth = g_DepthTexture.Load(int3(pixel, 0));
        const float expected = centerDepth.x + dot(float2(pixel - centerPixel), depthSlope);
        if (Is_ProtectedNoiseReceiver(pixel, depth) || depth.x >= .99999f ||
            depth.y >= .99999f || abs(depth.x - expected) > tolerance)
            return false;
    }
    return true;
}
