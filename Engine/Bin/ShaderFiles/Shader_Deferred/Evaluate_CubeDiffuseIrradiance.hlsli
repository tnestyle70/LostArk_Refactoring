// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Resolve_MapCubeDiffuse.hlsli의 Resolve_MapCubeDiffuse
float3 Evaluate_CubeDiffuseIrradiance(float3 worldNormal)
{
    const float3 n = worldNormal * rsqrt(max(dot(worldNormal, worldNormal), 1e-12f));
    const float a = g_CubeDiffuseRotation.x, b = g_CubeDiffuseRotation.y;
    const float4 q = float4(b * n.x + a * n.z, n.y, a * n.x - b * n.z, 1.f);
    const float4 products = q.yzzx * q.xyzz;
    const float3 firstOrder = float3(dot(g_CubeDiffuseSH[0], q),
        dot(g_CubeDiffuseSH[1], q), dot(g_CubeDiffuseSH[2], q));
    const float3 quadratic = float3(dot(g_CubeDiffuseSH[3], products),
        dot(g_CubeDiffuseSH[4], products), dot(g_CubeDiffuseSH[5], products));
    return max(firstOrder + quadratic + g_CubeDiffuseSH[6].rgb *
        (q.x * q.x - q.y * q.y), 0.f) * g_CubeDiffuseColor.rgb * g_CubeDiffuseIntensity;
}
