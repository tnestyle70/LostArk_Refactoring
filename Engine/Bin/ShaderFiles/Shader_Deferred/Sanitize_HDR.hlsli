// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_FINAL.hlsli의 PS_MAIN_FINAL
float3 Sanitize_HDR(float3 vColor)
{
    // additive가 많이 겹치면 FP16 SceneHDR에 INF가 생길 수 있다. bright-pass와
    // Hable의 나눗셈 전에 후처리 값을 유한 범위로 제한한다. NaN 별도 검사는 아니다.
    return min(max(vColor, 0.f), 60000.f);
}
