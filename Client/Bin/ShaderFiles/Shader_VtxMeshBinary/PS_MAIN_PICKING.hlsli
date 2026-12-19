// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxMeshBinary_Interface.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
float4 PS_MAIN_PICKING(VS_OUT input) : SV_TARGET0
{
    return float4(input.vWorldPos.xyz, 1.f);
}
