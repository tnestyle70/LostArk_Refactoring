// VS_MAIN이 모델 공간의 법선·접선·종법선을 넘긴다. 월드 공간의 세 축은 보간 뒤 PS에서 노멀맵 방향을 옮기는 기저가 된다.
// 원본 종법선이 0이면 접선은 월드 변환 뒤 정규화하고 종법선은 0으로 유지한다.
void BuildStaticMeshWorldTangentBasis(float3 localNormal, float3 localTangent, float3 localBinormal,
                                      out float3 normal, out float3 tangent, out float3 binormal)
{
    normal = normalize(
        mul(float4(localNormal, 0.f), g_WorldInvTransposeMatrix).xyz); // 비균일 확대 뒤에도 법선이 표면에 수직이도록 월드 행렬의 역전치로 옮긴다.
    float3 tangentLinear =
        mul(float4(localTangent, 0.f), g_WorldMatrix).xyz;
    tangent = dot(localBinormal, localBinormal) == 0.f ? normalize(tangentLinear) : normalize(
        tangentLinear - normal * dot(tangentLinear, normal)); // 원본 종법선이 있으면 월드 접선에서 법선 방향 성분을 빼 접평면에 맞춘다.
    float3 sourceBinormalLinear =
        mul(float4(localBinormal, 0.f), g_WorldMatrix).xyz;
    float handedness =
        dot(cross(normal, tangent), sourceBinormalLinear) < 0.f ? -1.f : 1.f; // 미러 UV에서도 원본 종법선의 방향에 맞게 N×T의 부호를 고른다.
    binormal = dot(localBinormal, localBinormal) == 0.f ? 0.f : MapGeometryNormalizeOrZero(cross(normal, tangent)) * handedness;
}

// 모델의 점(w=1)을 월드→뷰→투영 순으로 옮긴다. vPosition은 래스터화에 쓰고, 같은 클립 좌표를 vProjPos로 전달해 PS에서 z/w를 구한다.
// Shader_VtxMeshBinary_Interface.hlsli의 셰이더 컴파일 선언에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
VS_OUT VS_MAIN(VS_IN input)
{
    VS_OUT output;
    output.vSourceExtraUV = float4(input.vLightmapUV, input.vTexcoord2);
    output.vColor = input.vColor; // Decoded source PS RGBA, no second BGRA swizzle.
    matrix worldView = mul(g_WorldMatrix, g_ViewMatrix);
    matrix worldViewProjection = mul(worldView, g_ProjMatrix);
    output.vPosition = mul(float4(input.vPosition, 1.f), worldViewProjection);
    float3 normal, tangent, binormal;
    BuildStaticMeshWorldTangentBasis(input.vNormal, input.vTangent, input.vBinormal,
                                    normal, tangent, binormal);
    output.vNormal = float4(normal, 0.f);
    output.vTangent = float4(tangent, 0.f);
    output.vBinormal = float4(binormal, 0.f);
    output.vTexcoord = input.vTexcoord * g_UVScale + g_UVOffset;
    output.vWorldPos = mul(float4(input.vPosition, 1.f), g_WorldMatrix);
    if(g_SourceCharacterProgram==43u)
    {
        // Native beach-wave VS: centimetre world XY, authored blue vertex mask.
        const float2 phase=(float2(output.vWorldPos.x,-output.vWorldPos.z)*.03f+
            g_SourceCharacterTime*.09f)*6.283185f;
        output.vWorldPos.y+=(-sin(phase.x)-cos(phase.y))*
            g_SourceCharacterBaseConstants[63].x*input.vColor.b*.01f;
        output.vPosition=mul(mul(output.vWorldPos,g_ViewMatrix),g_ProjMatrix);
    }
    if(g_SourceCharacterProgram==1531u)
    {
        output.vWorldPos.xyz += SourceMaharakaStandWorldOffset(output.vWorldPos.xyz,
            input.vColor,g_WorldMatrix,g_SourceCharacterTime,g_SourceFoliageWindDirectionSpeed);
        output.vPosition=mul(mul(output.vWorldPos,g_ViewMatrix),g_ProjMatrix);
    }
    if(g_SourceFoliageWindEnabled!=0u)
    {
        output.vWorldPos.xyz += SourceFoliageWorldOffset(output.vWorldPos.xyz,input.vColor,g_WorldMatrix);
        output.vPosition=mul(mul(output.vWorldPos,g_ViewMatrix),g_ProjMatrix);
    }
    output.vProjPos = output.vPosition;
    // Landscape reconstructs its pixel TBN from the original packed height normal.
    // Carry the actual draw transform instead of the imported mesh tangent basis.
    if (IsMapSurfaceSourceLandscape())
    {
        output.vTangent = float4(mul(float4(1.f, 0.f, 0.f, 0.f), g_WorldInvTransposeMatrix).xyz, 0.f);
        output.vBinormal = float4(mul(float4(0.f, 1.f, 0.f, 0.f), g_WorldInvTransposeMatrix).xyz, 0.f);
        output.vNormal = float4(mul(float4(0.f, 0.f, 1.f, 0.f), g_WorldInvTransposeMatrix).xyz, 0.f);
    }

    output.vRawTexcoord = input.vTexcoord;
    // Landscape's native CPU grid-to-lightmap and atlas transforms are composed
    // in the existing placement scale/bias; its WModel stores grid UV in UV0.
    const float2 lightingUV = IsMapSurfaceSourceLandscape() ? input.vTexcoord : input.vLightmapUV;
    output.vLightmapUV = lightingUV * g_LightmapScaleBias.xy + g_LightmapScaleBias.zw;
    output.vLightmapAverageScale = g_LightmapAverageScale;
    output.vLightmapDirectionalScale = g_LightmapDirectionalScale;
    output.vStaticShadowUV = lightingUV * g_StaticShadowScaleBias.xy + g_StaticShadowScaleBias.zw;
    return output;
}
