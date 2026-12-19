// PS_MAIN의 기본 재질 분기가 보간된 월드 기저와 UV를 넘긴다. 노멀맵이 없으면 정규화한 표면 법선을 돌려준다.
// 노멀맵의 B가 0에 가까우면 RG로 접선 공간 Z를 복원한다. 두 형식 모두 같은 월드 기저로 옮겨 조명에 쓸 법선을 반환한다.
float3 ResolveStaticMeshWorldNormal(VS_OUT input)
{
    float3 normal = normalize(input.vNormal.xyz);
    if (0 != g_HasNormalTexture)
    {
        float4 encodedNormal =
            g_NormalTexture.Sample(SurfaceAnisotropicSampler, input.vTexcoord);
        float3 tangentNormal;
        if (encodedNormal.b <= 0.0001f)
        {
            float2 tangentXY = encodedNormal.rg * 2.f - 1.f;
            float tangentZ = sqrt(saturate(1.f - dot(tangentXY, tangentXY)));
            tangentNormal = float3(tangentXY, tangentZ);
        }
        else
        {
            tangentNormal = normalize(encodedNormal.xyz * 2.f - 1.f);
        }
        float3x3 tangentToWorld = float3x3(
            MapGeometryNormalizeOrZero(input.vTangent.xyz),
            MapGeometryNormalizeOrZero(input.vBinormal.xyz) * -1.f,
            normal);
        normal = normalize(mul(tangentNormal, tangentToWorld));
    }
    return normal;
}

// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxMeshBinary_Interface.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT PS_MAIN(VS_OUT input)
{
    PS_OUT output = (PS_OUT)0;
    ApplyPresentationOpacityDither(input.vPosition);
    if (g_SourceCharacterProgram == 64u)
    {
        // Source lv_module.mat.black is opaque and texture-free; its components reject lights.
        // Row -1 excludes every character light while marker 5 excludes generic light.
        output.vDiffuse = float4(0.f,0.f,0.f,1.f);
        output.vNormal = float4(normalize(input.vNormal.xyz)*0.5f+0.5f,0.f);
        output.vDepth = float4(input.vProjPos.z/input.vProjPos.w,input.vProjPos.w/1000.f,-1.f,5.f);
        output.vPickPos = float4(input.vWorldPos.xyz,1.f);
        return output;
    }
    if (g_SourceCharacterProgram != 0u)
    {
        const float4 localPrimitive = g_SourceCharacterBaseConstants[62];
        const float3 primitiveCenter = mul(float4(localPrimitive.xyz,1.f),g_WorldMatrix).xyz;
        const float primitiveRadius = localPrimitive.w * max(length(g_WorldMatrix[0].xyz),max(length(g_WorldMatrix[1].xyz),length(g_WorldMatrix[2].xyz)));
        SOURCE_CHARACTER_GBUFFER source = EvaluateSourceCharacterGeometry(input.vTexcoord,
            IsSourceStaticMapSL10() ? input.vColor : 0.f, input.vWorldPos.xyz, input.vTangent.xyz, input.vBinormal.xyz,
            input.vNormal.xyz, input.vProjPos, input.vPosition, g_ViewMatrix, g_ProjMatrix, true,
            input.vLightmapUV, input.vLightmapAverageScale, input.vLightmapDirectionalScale,
            input.vStaticShadowUV, float4(primitiveCenter.x,-primitiveCenter.z,primitiveCenter.y,primitiveRadius)*100.f);
        output.vDiffuse = source.diffuse;
        output.vNormal = source.normal;
        output.vDepth = source.depth;
        output.vPickPos = source.pickPosition;
        output.vEmissive = source.indirect;
        output.vMaterialSpecular = source.extraUV;
        output.vCharacterSurface = source.surfaceUVTangent;
        output.vCharacterGeometry = source.geometricNormal;
        // Existing hit/skill presentation stays independent of material light.
        if (g_HasFullSurfaceEmissiveOverride != 0u)
        {
            float3 camera = -mul((float3x3)g_ViewMatrix, g_ViewMatrix[3].xyz);
            float weight = g_FullSurfaceEmissiveMaskMode == 1u ?
                pow(1.f - saturate(dot(normalize(input.vNormal.xyz),
                    normalize(camera - input.vWorldPos.xyz))), 1.5f) : 1.f;
            output.vEmissive.rgb += g_FullSurfaceEmissiveColor.rgb *
                g_FullSurfaceEmissiveIntensity * weight;
        }
        return output;
    }

    output.vMaterialSpecular = 0.f;
    if (g_SurfaceProgram == 7u)
    {
        const MAP_STONE_GBUFFER stone = EvaluateMapSourceStoneGeometry(
            input.vRawTexcoord, input.vColor, input.vWorldPos.xyz,
            input.vTangent.xyz, input.vBinormal.xyz, input.vNormal.xyz,
            input.vProjPos, input.vLightmapUV, input.vLightmapAverageScale,
            input.vLightmapDirectionalScale);
        output.vDiffuse = stone.diffuse;
        output.vNormal = stone.normal;
        output.vDepth = stone.depth;
        output.vPickPos = stone.pickPosition;
        output.vPickPos.w = EncodeMapStaticShadowChannel(output.vPickPos.w);
        output.vEmissive = stone.indirect;
        output.vEmissive.a = 1.f - EvaluateMapStaticShadow(input.vStaticShadowUV);
        output.vMaterialSpecular = stone.materialSpecular;
        output.vCharacterSurface = stone.surface;
        output.vCharacterGeometry = stone.geometry;
        return output;
    }

    if (g_SurfaceProgram != 0u)
    {
        const MAP_SURFACE_SAMPLE surface = EvaluateMapSurface(input.vRawTexcoord, input.vColor,
            input.vWorldPos.xyz, input.vTangent.xyz, input.vBinormal.xyz, input.vNormal.xyz);
        if (IsMapSurfaceSourceBG())
        {
            if (g_SourceBgUnlit != 0u)
            {
                // Authored luminous BG props keep source UV/mask/color, but do not
                // receive diffuse/specular lighting from the deferred light pass.
                output.vDiffuse = float4(0.f, 0.f, 0.f, surface.diffuse.a);
                output.vNormal = float4(surface.worldNormal * .5f + .5f, 0.f);
                output.vDepth = float4(input.vProjPos.z / input.vProjPos.w,
                    input.vProjPos.w / 1000.f, 0.f, 1.f);
                output.vPickPos = input.vWorldPos;
                output.vEmissive = float4(surface.diffuse.rgb, 0.f);
                return output;
            }
        }
        output.vDiffuse = surface.diffuse;
        if (g_SurfaceDebugView == 4u)
            output.vDiffuse.rgb = surface.reflectionDelta;
        const bool pbr = IsMapSurfacePBR();
        const bool sourceBG = IsMapSurfaceSourceBG();
        const bool sourceFoliage = IsMapSurfaceSourceFoliage();
        const bool sourceSpecial = IsMapSurfaceSourceSpecial();
        const bool sourceSpecular = IsMapSurfaceSourceSpecular() || sourceBG || sourceFoliage || sourceSpecial;
        const float diffuseScale = sourceSpecular ?
            max(1.f, max(output.vDiffuse.r, max(output.vDiffuse.g, output.vDiffuse.b))) : 1.f;
        output.vDiffuse.rgb /= diffuseScale;
        output.vNormal = float4(surface.worldNormal * 0.5f + 0.5f, // 예를 들어 월드 법선 (0,1,0)은 RT1.rgb에 (0.5,1,0.5)로 저장된다.
            pbr ? surface.roughness : 0.f);
        output.vDepth = float4(input.vProjPos.z / input.vProjPos.w,
            input.vProjPos.w / 1000.f, pbr ? surface.ambientOcclusion : (sourceSpecial ? surface.specularPower : g_SurfaceSpecularPower),
            pbr ? 3.f : ((sourceFoliage || sourceSpecial) ? float(g_SurfaceProgram) : (sourceBG ? 8.f : (sourceSpecular ? 4.f : 1.f))));
        output.vPickPos = input.vWorldPos;
        if (pbr || sourceSpecular)
            output.vPickPos.w = EncodeMapSurfaceGeometricNormal(
                IsMapSurfaceSourceLandscape() ? surface.geometricNormal : input.vNormal.xyz,
                g_HasBakedLighting != 0u && input.vLightmapAverageScale.w != 0.f);
        output.vPickPos.w = EncodeMapStaticShadowChannel(output.vPickPos.w);
        float3 environmentSpecular;
        const float3 indirect = EvaluateMapSourceIndirectLighting(surface,
            input.vLightmapUV, input.vLightmapAverageScale,
            input.vLightmapDirectionalScale, input.vWorldPos.xyz,
            input.vTangent.xyz, input.vBinormal.xyz, input.vNormal.xyz, environmentSpecular);
        // 맵 PBR은 RT2.w에 3을 쓴다. PS_MAIN_COMBINED는 이 표식을 읽고 RT7.rgb의 간접광에 동적 그림자와 화면 AO를 적용한다.
        // 발광은 RT4.rgb에 따로 저장해 합성에서 안개 계산을 마친 조명색에 더한다. 그림자 속 발광도 Bloom 입력에 남는다.
        if (pbr)
        {
            output.vCharacterGeometry = float4(indirect, 0.f);
            // RT6.rgb의 환경 정반사는 기여도별 표시에서 간접 확산광과 따로 조회한다.
            output.vCharacterSurface = float4(environmentSpecular, 0.f);
        }
        output.vEmissive = float4((pbr ? 0.f : indirect) +
            EvaluateMapSurfaceEmissive(input.vRawTexcoord),
            1.f - EvaluateMapStaticShadow(input.vStaticShadowUV));
        if (sourceBG) output.vCharacterSurface =
            float4(surface.rimlightRadiance, float(g_SourceBgFlags & 1023u));
        if (sourceFoliage) output.vCharacterSurface.rgb = surface.transmission;
        if (sourceSpecial) output.vCharacterSurface.rgb = surface.rimlightRadiance;
        output.vMaterialSpecular = float4(surface.specular, pbr ? surface.metallic :
            (sourceSpecular ? diffuseScale : 0.f));
        return output;
    }
    float4 diffuse = SampleMapDiffuse(
        input.vTexcoord, input.vWorldPos.xyz);
    diffuse *= g_ColorTint;
    if (diffuse.a < 0.3f)
        discard;
    if (0 != g_HasDyeMask)
    {
        float3 mask = g_DyeMaskTexture.Sample(SurfaceAnisotropicSampler, input.vTexcoord).rgb;
        float3 tint = g_DyeDiffuseColor.rgb;
        tint *= lerp(1.f.xxx, g_DyeRegionA.rgb, mask.r);
        tint *= lerp(1.f.xxx, g_DyeRegionB.rgb, mask.g);
        tint *= lerp(1.f.xxx, g_DyeRegionC.rgb, mask.b);
        diffuse.rgb *= tint;
    }
    float3 normal = ResolveStaticMeshWorldNormal(input);
    output.vDiffuse = diffuse;
    float specularMask = g_SpecularIntensity;
    if (0 != g_HasSpecularTexture)
    {
        float3 specular = g_SpecularTexture.Sample(
            SurfaceAnisotropicSampler, input.vTexcoord).rgb;
        specularMask *= dot(specular, float3(0.299f, 0.587f, 0.114f));
    }
    output.vNormal = float4(normal * 0.5f + 0.5f, specularMask);
    output.vDepth = float4(
        input.vProjPos.z / input.vProjPos.w,
        input.vProjPos.w / 1000.f, g_SpecularPower, g_HasSurfaceDefinition != 0u ? 2.f : 0.f);
    output.vPickPos = input.vWorldPos;
    output.vEmissive = 0.f;
    if (0 != g_HasEmissiveTexture)
    {
        float3 emissive = g_EmissiveTexture.Sample(
            SurfaceAnisotropicSampler, input.vTexcoord).rgb;
        output.vEmissive = float4(
            emissive * g_EmissiveColor.rgb * g_EmissiveIntensity, 0.f);
    }
    if (0 != g_HasFullSurfaceEmissiveOverride)
    {
        if (1 == g_FullSurfaceEmissiveMaskMode)
        {
            /* Hit flash: only the silhouette rim glows, so the body keeps its
               own colour and shading. */
            const float3 cameraPosition =
                -mul((float3x3)g_ViewMatrix, g_ViewMatrix[3].xyz);
            const float3 toCamera =
                normalize(cameraPosition - input.vWorldPos.xyz);
            const float rim = pow(1.f - saturate(dot(normal, toCamera)), 1.5f);
            output.vEmissive.rgb += g_FullSurfaceEmissiveColor.rgb *
                rim * g_FullSurfaceEmissiveIntensity * diffuse.a;
        }
        else
        {
            const float textureDetail = saturate(0.35f +
                dot(diffuse.rgb, float3(0.299f, 0.587f, 0.114f)) * 0.65f);
            output.vEmissive.rgb +=
                g_FullSurfaceEmissiveColor.rgb *
                g_FullSurfaceEmissiveIntensity * textureDetail * diffuse.a;
        }
    }
    if (g_HasSurfaceDefinition != 0u && g_SurfaceDebugView == 4u)
        output.vDiffuse.rgb = 0.f;
    return output;
}
