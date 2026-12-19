// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · ProtectedNoise_SafeFootprint.hlsli의 ProtectedNoise_SafeFootprint
bool Is_ProtectedNoiseReceiver(int2 pixel, float4 depth)
{
    const uint bits = asuint(g_GeometricNormalTexture.Load(int3(pixel, 0)).w);
    // 기본/source model writer만 bit8을 소유하며 다른 marker는 같은 곳에 map 데이터를 넣는다.
    if ((depth.w == 0.f || depth.w == 5.f) && (bits & 256u) != 0u)
        return true;
    if (depth.w != 5.f)
        return false;
    const uint program = (bits & 255u) | (((bits >> 9u) & 255u) << 8u);
    return (program >= 1u && program <= 24u) ||
        (program >= 26u && program <= 29u);
}
