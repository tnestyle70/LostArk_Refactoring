// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
float3 Extract_Bloom(float3 vColor)
{
    float fThreshold = max(g_fBloomThreshold, 0.f);
    float fSoftKnee = max(g_fBloomSoftKnee, 0.f);

    float fBrightness = max(vColor.r, max(vColor.g, vColor.b));
    float fSoft = clamp(
        fBrightness - fThreshold + fSoftKnee,
        0.f, 2.f * fSoftKnee);
    fSoft = fSoft * fSoft / (4.f * fSoftKnee + 0.00001f);

    float fContribution = max(fBrightness - fThreshold, fSoft) /
        max(fBrightness, 0.00001f);
    return vColor * fContribution;
}
