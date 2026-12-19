// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · PS_MAIN_SCENE_RESOLVE.hlsli의 PS_MAIN_SCENE_RESOLVE
float2 Resolve_ProtectedNoiseOffset(float2 uv, float2 ordinary, float2 protectedOffset)
{
    if (!any(protectedOffset != 0.f))
        return ordinary;
    uint width, height;
    g_DepthTexture.GetDimensions(width, height);
    if (!width || !height)
        return ordinary;
    const int2 dimensions = int2(width, height);
    const int2 pixel = clamp(int2(uv * float2(dimensions)), int2(0, 0), dimensions - 1);
    const float4 depth = g_DepthTexture.Load(int3(pixel, 0));
    if (Is_ProtectedNoiseReceiver(pixel, depth) || depth.x >= .99999f || depth.y >= .99999f)
        return ordinary;
    const float left = g_DepthTexture.Load(int3(max(pixel - int2(1, 0), 0), 0)).x;
    const float right = g_DepthTexture.Load(int3(min(pixel + int2(1, 0), dimensions - 1), 0)).x;
    const float top = g_DepthTexture.Load(int3(max(pixel - int2(0, 1), 0), 0)).x;
    const float bottom = g_DepthTexture.Load(int3(min(pixel + int2(0, 1), dimensions - 1), 0)).x;
    const float2 slope = float2(ProtectedNoise_DepthSlope(left, depth.x, right),
        ProtectedNoise_DepthSlope(top, depth.x, bottom));
    const float2 combined = clamp(ordinary + protectedOffset, -0.05f, 0.05f);
    // 두 sampling footprint를 모두 검사한다. 그렇지 않으면 이동한 배경 pixel이 선형 보간으로
    // 이웃 캐릭터/폭탄을 끌어와 두 번째 상처럼 보이게 할 수 있다.
    if (!ProtectedNoise_SafeFootprint(uv + ordinary, dimensions, pixel, depth, slope) ||
        !ProtectedNoise_SafeFootprint(uv + combined, dimensions, pixel, depth, slope))
        return ordinary;
    return combined;
}
