// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Evaluate_HorizonAO.hlsli의 Evaluate_HorizonAO
bool HorizonAOPosition(inout float2 uv, out float3 position)
{
    position = 0.f;
    if (!all(isfinite(uv)) || any(uv <= 0.f) || any(uv >= 1.f))
        return false;
    uint width, height; g_DepthTexture.GetDimensions(width, height);
    int2 pixel = int2(uv * float2(width, height));
    // 절반 해상도 AO를 포함해 point depth를 실제로 읽은 texel의 위치를 복원한다.
    uv = (float2(pixel) + .5f) / float2(width, height);
    float4 depth = g_DepthTexture.Load(int3(pixel, 0));
    if (!all(isfinite(depth)) || Is_SSAOBackground(depth) || depth.x < 0.f ||
        depth.y <= .000001f) return false;
    position = Reconstruct_SSAOViewPosition(uv, depth);
    return all(isfinite(position)) && position.z > .001f;
}
