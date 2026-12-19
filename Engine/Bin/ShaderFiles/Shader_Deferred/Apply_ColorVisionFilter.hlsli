// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Resolve_FinalLDR.hlsli의 Resolve_FinalLDR
float3 Apply_ColorVisionFilter(float3 vColor)
{
    const float3x3 RGB_TO_LMS = float3x3(
        17.8824f, 43.5161f, 4.11935f,
        3.45565f, 27.1554f, 3.86714f,
        0.0299566f, 0.184309f, 1.46709f);
    const float3x3 LMS_TO_RGB = float3x3(
        0.0809444479f, -0.130504409f, 0.116721066f,
        -0.0102485335f, 0.0540193266f, -0.113614708f,
        -0.000365296938f, -0.00412161469f, 0.693511405f);
    float3x3 simulate;
    if (g_iColorFilterType == 1)
        simulate = float3x3(0.f, 2.02344f, -2.52581f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f);
    else if (g_iColorFilterType == 2)
        simulate = float3x3(1.f, 0.f, 0.f, 0.494207f, 0.f, 1.24827f, 0.f, 0.f, 1.f);
    else
        simulate = float3x3(1.f, 0.f, 0.f, 0.f, 1.f, 0.f, -0.395913f, 0.801109f, 0.f);
    float3 lms = mul(RGB_TO_LMS, vColor);
    float3 simulated = mul(LMS_TO_RGB, mul(simulate, lms));
    float3 lost = vColor - simulated;
    const float3x3 SHIFT = float3x3(
        0.f, 0.f, 0.f,
        0.7f, 1.f, 0.f,
        0.7f, 0.f, 1.f);
    float3 corrected = saturate(vColor + mul(SHIFT, lost));
    return lerp(vColor, corrected, saturate(g_fColorFilterStrength));
}
