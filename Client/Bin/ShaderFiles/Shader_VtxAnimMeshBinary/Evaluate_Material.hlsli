// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN.hlsli의 PS_MAIN
PS_OUT Evaluate_Material(
    VS_OUT input, bool alphaClip, float alphaClipThreshold, bool frontFace)
{
    PS_OUT output = (PS_OUT)0;
    if (g_SurfaceProgram == 8u)
    {
        const MAP_SURFACE_SAMPLE surface = EvaluateMapSurface(input.vTexcoord, 1.f,
            input.vWorldPos.xyz, input.vTangent.xyz, input.vBinormal.xyz, input.vNormal.xyz);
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
        const float diffuseScale = max(1.f, max(surface.diffuse.r, max(surface.diffuse.g, surface.diffuse.b)));
        output.vDiffuse = float4(surface.diffuse.rgb / diffuseScale, surface.diffuse.a);
        output.vNormal = float4(surface.worldNormal * .5f + .5f, 0.f);
        output.vDepth = float4(input.vProjPos.z / input.vProjPos.w,
            input.vProjPos.w / 1000.f, g_SurfaceSpecularPower, 8.f);
        output.vPickPos = float4(input.vWorldPos.xyz, EncodeMapSurfaceGeometricNormal(input.vNormal.xyz, false));
        output.vMaterialSpecular = float4(surface.specular, diffuseScale);
        output.vCharacterSurface = float4(surface.rimlightRadiance, float(g_SourceBgFlags & 1023u));
        output.vEmissive = float4(surface.subspecularRadiance + EvaluateMapSurfaceEmissive(input.vTexcoord), 0.f);
        return output;
    }
    if (g_SourceCharacterProgram != 0u)
    {
        SOURCE_CHARACTER_GBUFFER source = EvaluateSourceCharacterGeometry(input.vTexcoord,
            input.vSourceExtraUV, input.vWorldPos.xyz, input.vTangent.xyz, input.vBinormal.xyz,
            input.vNormal.xyz, input.vProjPos, input.vPosition, g_ViewMatrix, g_ProjMatrix, frontFace);
        output.vDiffuse = source.diffuse;
        output.vNormal = source.normal;
        // Source-character lighting reads RGB only. Positive UNORM alpha tags a
        // per-pixel bloom multiplier without stealing static-shadow/UV lanes.
        output.vNormal.a = g_fEffectBloomIntensity >= 0.f ?
            (1.f + clamp(g_fEffectBloomIntensity, 0.f, 16.f)) / 17.f : 0.f;
        output.vDepth = source.depth;
        output.vPickPos = source.pickPosition;
        output.vPickPos.w = Encode_SkinnedGroundWarningReceiver(output.vPickPos.w);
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
    float4 diffuse = g_DiffuseTexture.Sample(MaterialAnisotropicSampler, input.vTexcoord);
    if (alphaClip && diffuse.a < alphaClipThreshold)
        discard;
    if (!alphaClip)
        diffuse.a = 1.f;
    if (0 != g_HasDyeMask)
    {
        float3 mask = g_DyeMaskTexture.Sample(MaterialAnisotropicSampler, input.vTexcoord).rgb;
        if (0 != g_DyeIsHair)
        {
            /* A hair texture is not a colour. Its red and blue sit at a constant marker and
               only green varies, carrying the strand shading -- measured on every class'
               hair map, green's spread is 86-99 against 10-38 for red and 17-56 for blue.
               So the authored hair colour replaces the sample and green shades it. */
            /* Two-tone: the second colour reaches up the strand from its tip. The strand
               runs along v, so v is how far down it a pixel sits; range is how much of it
               the second colour claims and strength is how much of it actually blends.
               A hairstyle authored without a second colour repeats the first, so the blend
               changes nothing whatever the sliders say. */
            float fRange = max(g_DyeRegionA.a, 0.001f);
            float fAlong = saturate((input.vTexcoord.y - (1.f - fRange)) / fRange);
            float3 hair = lerp(g_DyeDiffuseColor.rgb, g_DyeRegionA.rgb,
                fAlong * saturate(g_DyeDiffuseColor.a));
            diffuse.rgb = hair * mask.g;
        }
        else
        {
            float3 tint = g_DyeDiffuseColor.rgb;
            tint *= lerp(1.f.xxx, g_DyeRegionA.rgb, mask.r);
            tint *= lerp(1.f.xxx, g_DyeRegionB.rgb, mask.g);
            tint *= lerp(1.f.xxx, g_DyeRegionC.rgb, mask.b);
            diffuse.rgb *= tint;
        }
    }

    /* Skin and eyes: identity everywhere the creation screen has not chosen a colour. */
    diffuse.rgb *= g_DiffuseTint.rgb;

    float3 normal = normalize(input.vNormal.xyz);
    if (0 != g_HasNormalTexture)
    {
        /* Monster normal maps ship as BC5 (RG only); a plain xyz decode reads
           z = -1 and flips the normal into the surface. */
        float4 encodedNormal =
            g_NormalTexture.Sample(MaterialAnisotropicSampler, input.vTexcoord);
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
            normalize(input.vTangent.xyz),
            normalize(input.vBinormal.xyz) * -1.f,
            normal);
        normal = normalize(mul(tangentNormal, tangentToWorld));
    }

    output.vDiffuse = diffuse;
    float specularMask = g_SpecularIntensity;
    if (0 != g_HasSpecularTexture)
    {
        float3 specular = g_SpecularTexture.Sample(
            MaterialAnisotropicSampler, input.vTexcoord).rgb;
        specularMask *= dot(specular, float3(0.299f, 0.587f, 0.114f));
    }
    output.vNormal = float4(normal * 0.5f + 0.5f, specularMask);
    output.vDepth = float4(
        input.vProjPos.z / input.vProjPos.w,
        input.vProjPos.w / 1000.f,
        g_SpecularPower,
        0.f);
    output.vPickPos = input.vWorldPos;
    output.vPickPos.w = Encode_SkinnedGroundWarningReceiver(output.vPickPos.w);
    output.vEmissive = 0.f;
    if (0 != g_HasEmissiveTexture)
    {
        float3 emissive = g_EmissiveTexture.Sample(
            MaterialAnisotropicSampler, input.vTexcoord).rgb;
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
    return output;
}
