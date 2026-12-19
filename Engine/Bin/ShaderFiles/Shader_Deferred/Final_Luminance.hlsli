// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Resolve_FinalFXAA.hlsli의 Resolve_FinalFXAA
float Final_Luminance(float3 vColor)
{
    return dot(vColor, float3(0.299f, 0.587f, 0.114f));
}
