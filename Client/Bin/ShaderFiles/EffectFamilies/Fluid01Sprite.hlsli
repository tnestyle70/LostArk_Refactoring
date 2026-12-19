#ifndef EFFECT_FLUID01_SPRITE_HLSLI
#define EFFECT_FLUID01_SPRITE_HLSLI

// Shade_EffectUe3Fluid01SpriteWFd013Particle가 읽은 같은 무늬에서 내부 피복과 밝은 경계선을 각각 구한다.
void Fluid01_TransitionGates(float3 transitionColor, float transitionControl, float thresholdBias,
    float softness, float lineScale, out float fillGate, out float lineGate)
{
    const float transitionCarrier = saturate(dot(transitionColor, float3(0.299f, 0.587f, 0.114f)));
    const float threshold = saturate(abs(transitionControl) / 1.5f * 0.8f + thresholdBias * 0.1f);
    const float transitionSoftness = max(abs(softness), 1.f / 255.f);
    fillGate = smoothstep(threshold - transitionSoftness, threshold + transitionSoftness, transitionCarrier);
    const float lineWidth = max(abs(lineScale) * transitionSoftness, 1.f / 255.f);
    lineGate = saturate(1.f - abs(transitionCarrier - threshold) / lineWidth);
}

// UV 중심에서 멀어질 때 피복을 줄인다. 반환값은 픽셀의 알파와 배경 왜곡 강도에 같이 쓰인다.
float Fluid01_ParticleShape(float2 localUV, float fillGate, float lineGate,
    float radialControl, float radialPowerScale, float opacityControl)
{
    const float2 centeredUV = localUV - float2(0.5f, 0.5f);
    const float fresnelPower = max(abs(radialControl) * max(abs(radialPowerScale), 0.01f), 0.01f);
    const float radialEnvelope = pow(saturate(1.f - smoothstep(0.38f, 0.5f, length(centeredUV))), fresnelPower);
    const float alphaPower = max(abs(opacityControl), 0.01f);
    return pow(saturate(max(fillGate, lineGate)), alphaPower) * radialEnvelope;
}

#endif // EFFECT_FLUID01_SPRITE_HLSLI
