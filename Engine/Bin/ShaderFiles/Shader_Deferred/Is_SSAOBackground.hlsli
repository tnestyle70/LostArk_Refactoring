// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Evaluate_SSAORaw.hlsli의 Evaluate_SSAORaw
bool Is_SSAOBackground(float4 vDepthDesc)
{
    return vDepthDesc.x >= 0.99999f || vDepthDesc.y >= 0.99999f;
}
