// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · VS_LIGHT_INSTANCE.hlsli의 VS_LIGHT_INSTANCE
bool SourceLocalLightClipBounds(DEFERRED_LIGHT_INPUT light, out float4 bounds)
{
    bounds = float4(-1.f, -1.f, 1.f, 1.f);
    if (light.flags.w == 0u || !all(isfinite(light.position)) ||
        !isfinite(light.attenuation.x) || light.attenuation.x <= 0.f)
        return false;

    // 기존 light quad는 viewport 너비/높이의 직교 투영을 쓴다.
    // 대각 성분이 2/size이므로 아래 식은 VS texture 바인딩이나 뒤 Final pass uniform에
    // 의존하지 않고 경계를 두 pixel만큼 넓힌다.
    const float2 margin = 2.f * float2(g_ProjMatrix[0][0], g_ProjMatrix[1][1]);
    if (!all(isfinite(margin)) || any(margin <= 0.f) ||
        g_ProjMatrix[0][3] != 0.f || g_ProjMatrix[1][3] != 0.f ||
        g_ProjMatrix[2][3] != 0.f || g_ProjMatrix[3][3] != 1.f)
        return false;

    float2 minimum = float2(3.402823466e+38f, 3.402823466e+38f);
    float2 maximum = -minimum;
    [unroll]
    for (uint corner = 0u; corner < 8u; ++corner)
    {
        const float3 side = float3((corner & 1u) != 0u ? 1.f : -1.f,
            (corner & 2u) != 0u ? 1.f : -1.f,
            (corner & 4u) != 0u ? 1.f : -1.f);
        const float3 position = light.position.xyz + side * light.attenuation.x;
        const float4 clip = mul(mul(float4(position, 1.f),
            g_SourceCharacterViewMatrix), g_SourceCharacterProjMatrix);
        // AABB 전체의 동차 w와 near-plane 거리가 양수면 투영 극값은 꼭짓점에 있다.
        // 이 조건을 확인할 수 없으면 전체 quad를 유지한다.
        if (!all(isfinite(clip)) || clip.w <= 0.00001f || clip.z <= 0.00001f)
            return false;
        const float2 projected = clip.xy / clip.w;
        if (!all(isfinite(projected)))
            return false;
        minimum = min(minimum, projected);
        maximum = max(maximum, projected);
    }
    bounds = float4(max(minimum - margin, -1.f), min(maximum + margin, 1.f));
    return all(isfinite(bounds));
}
