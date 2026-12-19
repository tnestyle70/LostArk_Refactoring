// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_FINAL.hlsli의 PS_MAIN_FINAL
float3 Resolve_FinalFXAA(float2 vTexcoord)
{
    float3 vCenter = float3(0.f, 0.f, 0.f);
    vCenter = Resolve_FinalLDR(vTexcoord);
    if (0u == g_iFXAAEnabled || g_fFXAASubpixel <= 0.f)
        return vCenter;

    float2 vTexel = max(g_vInverseSceneSize, 0.000001f);
    float3 vNW = Resolve_FinalLDR(vTexcoord + vTexel * float2(-1.f, -1.f));
    float3 vNE = Resolve_FinalLDR(vTexcoord + vTexel * float2( 1.f, -1.f));
    float3 vSW = Resolve_FinalLDR(vTexcoord + vTexel * float2(-1.f,  1.f));
    float3 vSE = Resolve_FinalLDR(vTexcoord + vTexel * float2( 1.f,  1.f));

    float fLumaM = Final_Luminance(vCenter);
    float fLumaNW = Final_Luminance(vNW);
    float fLumaNE = Final_Luminance(vNE);
    float fLumaSW = Final_Luminance(vSW);
    float fLumaSE = Final_Luminance(vSE);
    float fLumaMin = min(fLumaM,
        min(min(fLumaNW, fLumaNE), min(fLumaSW, fLumaSE)));
    float fLumaMax = max(fLumaM,
        max(max(fLumaNW, fLumaNE), max(fLumaSW, fLumaSE)));
    float fLumaRange = fLumaMax - fLumaMin;
    float fRequiredRange = max(g_fFXAAEdgeThresholdMin,
        fLumaMax * g_fFXAAEdgeThreshold);
    if (fLumaRange < fRequiredRange)
        return vCenter;

    float2 vDirection;
    vDirection.x = -((fLumaNW + fLumaNE) - (fLumaSW + fLumaSE));
    vDirection.y =  ((fLumaNW + fLumaSW) - (fLumaNE + fLumaSE));
    float fDirectionReduce = max(
        (fLumaNW + fLumaNE + fLumaSW + fLumaSE) * 0.03125f,
        0.0078125f);
    float fReciprocalDirection = 1.f /
        (min(abs(vDirection.x), abs(vDirection.y)) + fDirectionReduce);
    vDirection = clamp(vDirection * fReciprocalDirection,
        -8.f, 8.f) * vTexel;

    float3 vBlendA = 0.5f * (
        Resolve_FinalLDR(vTexcoord + vDirection * (-1.f / 6.f)) +
        Resolve_FinalLDR(vTexcoord + vDirection * ( 1.f / 6.f)));
    float3 vBlendB = vBlendA * 0.5f + 0.25f * (
        Resolve_FinalLDR(vTexcoord + vDirection * -0.5f) +
        Resolve_FinalLDR(vTexcoord + vDirection *  0.5f));
    float fLumaB = Final_Luminance(vBlendB);
    float3 vEdgeColor =
        (fLumaB < fLumaMin || fLumaB > fLumaMax) ? vBlendA : vBlendB;
    return lerp(vCenter, vEdgeColor, saturate(g_fFXAASubpixel));
}
