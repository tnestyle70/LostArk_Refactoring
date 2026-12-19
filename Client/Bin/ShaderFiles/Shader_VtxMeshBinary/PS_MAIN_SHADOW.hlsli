// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxMeshBinary_Interface.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
void PS_MAIN_SHADOW(VS_OUT input)
{
    ApplyPresentationOpacityDither(input.vPosition);
    if (g_SourceCharacterProgram == 64u) return; // Texture-free opaque source blocker.
    if (g_SurfaceProgram != 0u)
    {
        // The four Character Select source overrides are opaque, including
        // diffuse alpha=0. Kouku's original masked programs retain their cutoff.
        if (IsMapSurfaceSourceBG())
        {
            const float3x3 tangentToWorld = float3x3(MapGeometryNormalizeOrZero(input.vTangent.xyz),
                MapGeometryNormalizeOrZero(input.vBinormal.xyz), normalize(input.vNormal.xyz));
            const float3 tangentView = normalize(mul(tangentToWorld,
                g_vCamPosition.xyz - input.vWorldPos.xyz));
            float2 uv; float bumpShade;
            MapSourceBGDiffuse(input.vRawTexcoord, tangentView, uv, bumpShade);
        }
        else if (IsMapSurfaceSourceFoliage())
            clip(g_DiffuseTexture.Sample(SurfaceAnisotropicSampler, input.vTexcoord).a - 0.3333f);
        else if (g_SurfaceProgram == 7u && (g_SourceOverlayFlags & 64u) != 0u)
            clip(SampleMapDiffuseTexture(MapSourceOverlayUV(input.vRawTexcoord), SurfaceAnisotropicSampler).a - 0.3333f);
        else if (IsMapSurfacePBR() && g_SurfacePBRMasked != 0u)
            clip(g_DiffuseTexture.Sample(SurfaceAnisotropicSampler, input.vRawTexcoord * g_SurfaceUVTiling).a - 0.3333f);
        else if (!IsMapSurfacePBR() && !IsMapSurfaceSourceSpecular() &&
            !IsMapSurfaceSourceLandscape() && g_SurfaceProgram != 7u)
            clip(SampleMapDiffuseTexture(input.vRawTexcoord, SurfaceAnisotropicSampler).a - 0.3333f);
        return;
    }
    float4 diffuse =
        SampleMapDiffuseTexture(input.vTexcoord, SurfaceAnisotropicSampler) *
        g_ColorTint;
    if (diffuse.a < 0.3f)
        discard;
}
