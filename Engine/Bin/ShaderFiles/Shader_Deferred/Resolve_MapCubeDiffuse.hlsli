// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_FINAL.hlsli의 PS_MAIN_FINAL
float3 Resolve_MapCubeDiffuse(int3 pixel)
{
    if (g_CubeDiffuseIntensity <= 0.f || g_DepthTexture.Load(pixel).w != 3.f)
        return 0.f;
    const float3 albedo = g_DiffuseTexture.Load(pixel).rgb;
    const float4 material = g_MaterialSpecularTexture.Load(pixel);
    const float ao = saturate(g_DepthTexture.Load(pixel).z);
    // 제한된 F0 diffuse 에너지 분리는 이 명시적인 근사의 정책이다.
    // 원본 RNM/reflection-BRDF와 emissive 계산은 변경하지 않는다.
    return albedo * (1.f - saturate(material.a)) * (1.f - saturate(material.rgb)) * ao *
        Evaluate_CubeDiffuseIrradiance(g_NormalTexture.Load(pixel).xyz * 2.f - 1.f);
}
