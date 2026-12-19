// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Water_SurfaceTangentNormal이 호출한다. 패닝한 UV의 노멀 맵 RGB를 [-1,1]로 풀고 XY 기울기에 강도를 적용한다.
float3 Water_SampleNormal(
    Texture2D normalTexture,
    float2 baseUV,
    float4 tilingPanning,
    float intensity)
{
    const float3 packed = normalTexture.Sample(
        SurfaceAnisotropicSampler,
        Water_PannedUV(baseUV, tilingPanning)).xyz * 2.f - 1.f;
    return float3(packed.xy * intensity, 1.f);
}
