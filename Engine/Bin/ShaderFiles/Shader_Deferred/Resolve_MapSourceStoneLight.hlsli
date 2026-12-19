// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Resolve_LocalLight.hlsli의 Resolve_LocalLight
PS_OUT_LIGHT Resolve_MapSourceStoneLight(PS_IN input, float3 worldPosition,
    float3 lightDirection, float attenuation, float directShadow, DEFERRED_LIGHT_INPUT light,
    bool applySceneAmbient)
{
    PS_OUT_LIGHT output = (PS_OUT_LIGHT)0;
    const int3 pixel = int3(int2(input.vPosition.xy), 0);
    const float3 baseNormal = SourceStoneUnit(g_NormalTexture.Load(pixel).xyz * 2.f - 1.f);
    const float3 mixedNormal = g_CharacterGeometryTexture.Load(pixel).xyz;
    const float3 diffuse = g_CharacterSurfaceTexture.Load(pixel).rgb;
    const float3 specular = g_MaterialSpecularTexture.Load(pixel).rgb;
    const float3 radiance = EvaluateSourceStoneDirect(diffuse, specular,
        baseNormal, mixedNormal, g_vCamPosition.xyz - worldPosition,
        lightDirection, g_DepthTexture.Load(pixel).z, light.diffuse.rgb,
        directShadow.xxx, float4(0.f, 0.f, 0.f, 1.f));
    // 정적 stone은 이미 RT4로 간접광을 받는다. lightmap 없는 Deploy stone은
    // 기존 scene ambient adapter를 한 번 소비하며, 이 값은 scene 방향광에서 온다.
    // 그 ambient는 직접광의 가시성과 독립적이다.
    // 이 adapter를 UE3의 동적 LightEnvironment 복원으로 해석하지 않는다.
    const bool hasBakedLighting = (asuint(g_GeometricNormalTexture.Load(pixel).w) &
        0x00400000u) != 0u;
    const float3 ambient = applySceneAmbient && !hasBakedLighting ?
        diffuse * light.diffuse.rgb * light.ambient.rgb * g_vMtrlAmbient.rgb *
        Resolve_AmbientOcclusion(input.vTexcoord) : 0.f;
    // 두 항 모두 HDR albedo를 포함하므로 UNORM RT0를 다시 곱하지 않는다.
    output.vSpecular = float4(radiance * attenuation + ambient, 0.f);
    return output;
}
