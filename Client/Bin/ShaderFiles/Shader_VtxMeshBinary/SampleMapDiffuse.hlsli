// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN.hlsli의 PS_MAIN
float4 SampleMapDiffuse(float2 texcoord, float3 worldPos)
{
    /* Heightfield vertex normals are averaged between the flat top and the
       vertical wall that share an edge, so the interpolated normal still
       reads as up across most of a cliff face. The screen space derivative
       of world position gives the true facing of the shaded triangle, and
       it is taken before the uniform early out so the quad stays valid. */
    const float3 faceNormal =
        normalize(cross(ddx(worldPos), ddy(worldPos)));

    const float4 topDown = SampleMapDiffuseTexture(texcoord, SurfaceAnisotropicSampler);
    if (g_TriplanarHeightScale <= 0.f)
        return topDown;

    const float heightCoord = worldPos.y * g_TriplanarHeightScale;
    const float4 sideX =
        SampleMapDiffuseTexture(float2(texcoord.y, heightCoord), SurfaceAnisotropicSampler);
    const float4 sideZ =
        SampleMapDiffuseTexture(float2(texcoord.x, heightCoord), SurfaceAnisotropicSampler);

    float3 weight = pow(abs(faceNormal), 8.f);
    weight /= max(weight.x + weight.y + weight.z, 1e-5f);
    return sideX * weight.x + topDown * weight.y + sideZ * weight.z;
}
