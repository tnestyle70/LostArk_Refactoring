// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Resolve_LocalLight.hlsli의 Resolve_LocalLight
PS_OUT_LIGHT Resolve_MapPBRLight(PS_IN input, float3 worldPosition,
    float3 lightDirection, float attenuation, float directShadow, DEFERRED_LIGHT_INPUT light)
{
    PS_OUT_LIGHT output;
    const int3 pixel = int3(int2(input.vPosition.xy), 0);
    const float4 normal = g_NormalTexture.Load(pixel);
    const float4 material = g_MaterialSpecularTexture.Load(pixel);
    const float materialAO = saturate(g_DepthTexture.Load(pixel).z);
    float3 diffuseWeight, specularContribution;
    Evaluate_MapSourcePBRDirect(normal.xyz * 2.f - 1.f,
        Decode_MapPBRGeometricNormal(pixel), g_vCamPosition.xyz - worldPosition,
        lightDirection, normal.a, saturate(material.a), material.rgb,
        diffuseWeight, specularContribution);
    // 바인딩된 component lightmap은 이미 해당 표면의 간접 irradiance를 제공한다.
    // 저작 scene 값은 유지하되 이 PBR pixel에는 중복 project ambient를
    // 제외한다. lightmap 없는 PBR은 그 명시적인 ambient 근사를 유지한다.
    const bool hasBakedLighting = (asuint(g_GeometricNormalTexture.Load(pixel).w) &
        0x00400000u) != 0u;
    const float ao = Resolve_AmbientOcclusion(input.vTexcoord) * materialAO;
    const float3 ambient = light.ambient.rgb * g_vMtrlAmbient.rgb * ao *
        (1.f - saturate(material.a)) * (hasBakedLighting ? 0.f : 1.f);
    output.vShade = float4(light.diffuse.rgb * attenuation *
        (diffuseWeight * directShadow * g_MapPBRContributionScale.x + ambient), 0.f);
    // native PBR은 두 BRDF lobe에 같은 입사 광색을 사용한다.
    // legacy Phong specular 조절값은 복원한 PBR의 빛을 끄는 용도가 아니다.
    output.vSpecular = float4(light.diffuse.rgb * specularContribution *
        attenuation * directShadow * g_MapPBRContributionScale.y, 0.f);
    return output;
}
