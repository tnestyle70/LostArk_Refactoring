// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Interface.hlsli의 셰이더 컴파일 선언에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
VS_OUT VS_COMBAT_HOVER(VS_IN input)
{
    VS_OUT output = VS_MAIN(input);
    const float3 viewNormal = mul(float4(output.vNormal.xyz, 0.f), g_ViewMatrix).xyz;
    const float2 direction = viewNormal.xy * float2(g_ProjMatrix[0][0], g_ProjMatrix[1][1]);
    const float lengthSquared = dot(direction, direction);
    if (lengthSquared > 1e-10f)
        output.vPosition.xy += direction * rsqrt(lengthSquared) *
            g_CombatHoverNdcWidth * output.vPosition.w;
    return output;
}
