// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxMeshBinary_Interface.hlsli의 셰이더 컴파일 선언에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
float4 VS_SHADOW_OPAQUE(VS_IN input) : SV_POSITION
{
    matrix worldView = mul(g_WorldMatrix, g_ViewMatrix);
    matrix worldViewProjection = mul(worldView, g_ProjMatrix);
    return mul(float4(input.vPosition, 1.f), worldViewProjection);
}
