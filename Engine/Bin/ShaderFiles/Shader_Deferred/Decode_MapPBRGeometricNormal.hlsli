// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_COMBINED.hlsli의 PS_MAIN_COMBINED
float3 Decode_MapPBRGeometricNormal(int3 pixel)
{
    // Load는 RGBA32_FLOAT의 정확한 가수를 유지한다. 이 PickPos.W의
    // packed payload는 bilinear sampling으로 보간하면 안 된다.
    const uint packed = asuint(g_GeometricNormalTexture.Load(pixel).w);
    const float2 oct = float2(packed & 2047u, (packed >> 11u) & 2047u) /
        2047.f * 2.f - 1.f;
    float3 normal = float3(oct, 1.f - abs(oct.x) - abs(oct.y));
    const float fold = max(-normal.z, 0.f);
    normal.xy += float2(normal.x >= 0.f ? -fold : fold,
        normal.y >= 0.f ? -fold : fold);
    return normalize(normal);
}
