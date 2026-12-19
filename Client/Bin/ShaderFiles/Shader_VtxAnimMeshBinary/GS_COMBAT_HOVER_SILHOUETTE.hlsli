// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Passes.hlsli의 셰이더 컴파일 선언에서 gs_5_0 기하 셰이더 진입점으로 지정한다.
[maxvertexcount(24)]
void GS_COMBAT_HOVER_SILHOUETTE(triangle VS_OUT input[3], inout TriangleStream<VS_OUT> stream)
{
    const float2 directions[8] = {
        float2(1,0), float2(.70710678,.70710678), float2(0,1), float2(-.70710678,.70710678),
        float2(-1,0), float2(-.70710678,-.70710678), float2(0,-1), float2(.70710678,-.70710678)};
    [unroll] for (uint offsetIndex = 0; offsetIndex < 8; ++offsetIndex)
    {
        [unroll] for (uint vertex = 0; vertex < 3; ++vertex)
        {
            VS_OUT output = input[vertex];
            output.vPosition.xy += directions[offsetIndex] * g_CombatHoverNdcWidth * output.vPosition.w;
            stream.Append(output);
        }
        stream.RestartStrip();
    }
}
