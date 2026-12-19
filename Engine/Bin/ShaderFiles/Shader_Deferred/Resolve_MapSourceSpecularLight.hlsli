// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Resolve_LocalLight.hlsli의 Resolve_LocalLight
PS_OUT_LIGHT Resolve_MapSourceSpecularLight(PS_IN input, float3 worldPosition,
    float3 lightDirection, float attenuation, float directShadow, DEFERRED_LIGHT_INPUT light)
{
    PS_OUT_LIGHT output;
    const int3 pixel = int3(int2(input.vPosition.xy), 0);
    const float3 n = normalize(g_NormalTexture.Load(pixel).xyz * 2.f - 1.f);
    const float3 l = normalize(lightDirection);
    const float3 v = normalize(g_vCamPosition.xyz - worldPosition);
    const float3 sum = l + v;
    const float3 h = sum * rsqrt(max(dot(sum, sum), 1e-12f));
    const bool sourceLandscape = g_DepthTexture.Load(pixel).w == 14.f;
    const float ndoth = sourceLandscape ? saturate(dot(n, h)) : abs(dot(n, h));
    const float specularPower = g_DepthTexture.Load(pixel).z;
    const float lobe = ndoth < 0.000001f ? 0.f : min(pow(ndoth, specularPower), 1.f);
    const float4 material = g_MaterialSpecularTexture.Load(pixel);
    const bool hasBakedLighting = (asuint(g_GeometricNormalTexture.Load(pixel).w) &
        0x00400000u) != 0u;
    const float3 ambient = hasBakedLighting ? 0.f :
        light.ambient.rgb * g_vMtrlAmbient.rgb * Resolve_AmbientOcclusion(input.vTexcoord);
    // non-PBR에서 비어 있는 RT5 alpha는 albedo HDR 정규화 배율을 전달한다.
    // 원본 diffuse는 1을 넘을 수 있지만 제품 albedo target은 UNORM8이다.
    output.vShade = float4(light.diffuse.rgb * attenuation * material.a *
        (saturate(dot(n, l)) * directShadow + ambient), 0.f);
    // native Blinn lobe는 shadow 곱 뒤 RGB를 2로 제한하고
    // diffuse와 같은 입사 광색을 쓴다. 별도의 NoL 항은 없다.
    float3 specular = material.rgb * lobe * directShadow;
    if (g_DepthTexture.Load(pixel).w == 8.f)
    {
        const uint flags = (uint)round(g_CharacterSurfaceTexture.Load(pixel).w);
        if ((flags & 256u) != 0u)
            specular = saturate(specular);
        else if ((flags & 512u) != 0u)
            specular = clamp(specular, 0.f, 2.f);
        // native BG rim은 시점에 따라 달라지며 기하 표면의 뒤에서 오는 빛만 받는다.
        // normal map으로 바꾼 법선의 반사 lobe와는 독립된 항이다.
        specular += g_CharacterSurfaceTexture.Load(pixel).rgb * directShadow *
            saturate(-dot(Decode_MapPBRGeometricNormal(pixel), l));
    }
    else if (g_DepthTexture.Load(pixel).w == 11.f || sourceLandscape)
    { /* native ice와 Landscape는 RGB specular를 이 상한으로 제한하지 않는다. */ }
    else if (g_DepthTexture.Load(pixel).w == 13.f)
        specular = clamp(material.rgb * lobe, 0.f, 2.f) * directShadow;
    else
    {
        specular = clamp(specular, 0.f, 2.f);
        if (g_DepthTexture.Load(pixel).w == 12.f)
            specular += g_CharacterSurfaceTexture.Load(pixel).rgb *
                saturate(-dot(Decode_MapPBRGeometricNormal(pixel), l));
    }
    output.vSpecular = float4(light.diffuse.rgb * attenuation * specular, 0.f);
    return output;
}
