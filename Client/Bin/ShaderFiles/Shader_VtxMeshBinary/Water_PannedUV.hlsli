// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Water_SampleNormal과 Water_SurfaceColor가 호출한다. 타일링한 UV에 경과 시간으로 이동한 오프셋을 더한다.
float2 Water_PannedUV(float2 baseUV, float4 tilingPanning)
{
    return baseUV * tilingPanning.xy + tilingPanning.zw * g_ElapsedTime;
}
