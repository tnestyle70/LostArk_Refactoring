// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Resolve_LocalLight.hlsli의 Resolve_LocalLight
float4 Resolve_MaterialSpecularLight(PS_IN input, DEFERRED_LIGHT_INPUT light)
{
    return g_DepthTexture.Load(int3(int2(input.vPosition.xy), 0)).w == 1.f ?
        float4(light.diffuse.rgb, 0.f) : light.specular;
}
