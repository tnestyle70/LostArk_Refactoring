// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Evaluate_SSAORaw.hlsli의 Evaluate_SSAORaw
float3 Reconstruct_SSAOViewPosition(
    float2 vTexcoord, float4 vDepthDesc)
{
    float fViewDepth = max(vDepthDesc.y * 1000.f, 0.001f);
    float4 vClipPosition = float4(
        vTexcoord.x * 2.f - 1.f,
        vTexcoord.y * -2.f + 1.f,
        vDepthDesc.x,
        1.f) * fViewDepth;
    float4 vViewPosition = mul(vClipPosition, g_ProjMatrixInverse);
    return vViewPosition.xyz / max(abs(vViewPosition.w), 0.000001f);
}
