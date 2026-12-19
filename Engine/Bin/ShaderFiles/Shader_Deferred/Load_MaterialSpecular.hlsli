// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Resolve_LocalLight.hlsli의 Resolve_LocalLight
float3 Load_MaterialSpecular(PS_IN input, float legacyMask)
{
    const int3 pixel = int3(int2(input.vPosition.xy), 0);
    // RT5에 바닥 값이 남아 있어도 더 가까운 legacy 물체는 depth.w=0을 기록한다.
    return g_DepthTexture.Load(pixel).w == 1.f ?
        g_MaterialSpecularTexture.Load(pixel).rgb : legacyMask.xxx;
}
