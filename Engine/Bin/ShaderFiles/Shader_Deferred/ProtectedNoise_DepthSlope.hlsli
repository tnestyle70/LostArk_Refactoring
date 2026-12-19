// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Resolve_ProtectedNoiseOffset.hlsli의 Resolve_ProtectedNoiseOffset
float ProtectedNoise_DepthSlope(float before, float center, float after)
{
    // 가림 경계에서는 같은 표면에 있는 이웃을 고른다. 평면의 NDC 깊이는
    // 기울어진 아레나 바닥도 포함해 screen 좌표의 아핀 함수다.
    const float a = center - before, b = after - center;
    return abs(a) < abs(b) ? a : b;
}
