// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_SPOT.hlsli의 PS_MAIN_SPOT
DEFERRED_LIGHT_INPUT LegacyLightInput()
{
    DEFERRED_LIGHT_INPUT light;
    light.direction = g_vLightDir;
    light.position = g_vLightPos;
    light.diffuse = g_vLightDiffuse;
    light.ambient = g_vLightAmbient;
    light.sourceCharacterAmbient = g_vSourceCharacterAmbient;
    light.specular = g_vLightSpecular;
    light.attenuation = float4(g_fLightRange, g_fLightFalloffExponent,
        g_fSpotInnerCos, g_fSpotOuterCos);
    light.flags = uint4(g_LightReceiver, g_ApplyStaticShadow, g_iApplyDirectionalShadow, 0u);
    return light;
}
