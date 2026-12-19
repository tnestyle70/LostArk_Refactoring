// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Resolve_LocalLight.hlsli의 Resolve_LocalLight
float Resolve_PointLightAttenuation(float fDistance, DEFERRED_LIGHT_INPUT light)
{
    float fAttenuation = 0.f;
    if (isfinite(light.attenuation.x) && light.attenuation.x > 0.f)
    {
        fAttenuation = saturate(
            (light.attenuation.x - fDistance) / light.attenuation.x);
        if (1.f != light.attenuation.y)
            fAttenuation = pow(
                fAttenuation, light.attenuation.y);
    }
    return fAttenuation;
}
