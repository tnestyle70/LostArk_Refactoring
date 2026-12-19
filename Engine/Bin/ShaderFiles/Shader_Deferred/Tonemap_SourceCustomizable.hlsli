// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Resolve_FinalLDR.hlsli의 Resolve_FinalLDR
float3 Tonemap_SourceCustomizable(float3 color)
{
    color = max(color, 0.f);
    float3 rational = color / abs(color + g_vSourceToneCurve.x) * g_vSourceToneCurve.y;
    float3 linearGamma = pow(color * g_vSourceToneCurve.w, 1.f / 2.2f);
    float3 shoulder = saturate((color - g_vSourceToneCurve.z) * 10000.f);
    return saturate(lerp(lerp(linearGamma, rational, shoulder), rational, saturate(g_fSourceToneToe)));
}
