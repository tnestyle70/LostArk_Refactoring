// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Resolve_LocalLight.hlsli의 Resolve_LocalLight
PS_OUT_LIGHT Resolve_MapSourceFoliageLight(PS_IN input, float3 worldPosition,
    float3 lightDirection, float attenuation, float directShadow, DEFERRED_LIGHT_INPUT light)
{
    PS_OUT_LIGHT output = (PS_OUT_LIGHT)0;
    const int3 pixel = int3(int2(input.vPosition.xy), 0);
    const float4 depth = g_DepthTexture.Load(pixel);
    const bool grass = depth.w == 10.f;
    const float3 normal = SourceFoliageUnit(g_NormalTexture.Load(pixel).xyz * 2.f - 1.f);
    const float3 unitLight = SourceFoliageUnit(lightDirection);
    const float3 transmission = g_CharacterSurfaceTexture.Load(pixel).rgb;
    const float4 material = g_MaterialSpecularTexture.Load(pixel);
    const float3 weight = SourceFoliageDirectWeight(dot(normal, unitLight), transmission, grass);
    output.vShade = float4(light.diffuse.rgb * attenuation * material.a * weight * directShadow, 0.f);
    output.vSpecular = float4(light.diffuse.rgb * attenuation * SourceFoliageDirectSpecular(
        normal, g_vCamPosition.xyz - worldPosition, unitLight, material.rgb, depth.z, directShadow.xxx, grass), 0.f);
    return output;
}
