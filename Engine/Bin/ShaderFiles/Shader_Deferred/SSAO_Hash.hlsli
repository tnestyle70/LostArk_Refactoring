// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Evaluate_SSAORaw.hlsli의 Evaluate_SSAORaw
float SSAO_Hash(float2 vPosition)
{
    return frac(sin(dot(vPosition,
        float2(12.9898f, 78.233f))) * 43758.5453f);
}
