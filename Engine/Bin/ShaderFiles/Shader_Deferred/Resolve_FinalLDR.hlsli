// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_FINAL.hlsli의 PS_MAIN_FINAL
float3 Resolve_FinalLDR(float2 vTexcoord)
{
    const float4 sceneSample = g_SceneHDRTexture.Sample(
        PostProcessSampler, clamp(vTexcoord, 0.f, 1.f));
    // UI는 straight alpha를 소비한다. field tone 곡선 적용 전에 캡처의
    // 검은 배경 alpha-over를 풀어 hair 경계가 두 번 어두워지지 않게 한다.
    float3 vScene = Sanitize_HDR(g_iPortraitCapture != 0u ?
        sceneSample.rgb / max(saturate(sceneSample.a), 1e-4f) : sceneSample.rgb);
    float3 vBloom = float3(0.f, 0.f, 0.f);
    if (0u != g_iBloomEnabled)
    {
        vBloom = Sanitize_HDR(g_BloomTexture.Sample(
            PostProcessSampler, clamp(vTexcoord, 0.f, 1.f)).rgb);
    }

    float3 vSceneWithBloom = vScene + vBloom * g_vSceneBloomTint.rgb;
    if (g_iSourcePostProcessEnabled != 0)
        return Sample_SourceGradingLut(Tonemap_SourceCustomizable(
            Sanitize_HDR(vSceneWithBloom * g_fToneMapExposure)));
    float3 vWhiteScale = max(Tonemap_Hable(
        max(g_fToneMapWhitePoint, 1.f).xxx), 0.00001f);
    float3 vMapped = Tonemap_Hable(vSceneWithBloom *
        max(g_fToneMapExposure, 0.01f)) / vWhiteScale;
    float3 displayColor = pow(saturate(vMapped),
        1.f / max(g_fToneMapGamma, 1.f));
    // 표시 공간의 adapter이며 원작의 packed LUT 변환 자체는 아니다.
    // 선택적인 색 조절이 없으면 기존 반환 경로를 그대로 유지한다.
    if (g_fSceneDesaturation > 0.f)
    {
        float luminance = dot(displayColor, float3(0.299f, 0.587f, 0.114f));
        displayColor = lerp(displayColor, luminance.xxx, saturate(g_fSceneDesaturation));
    }
    if (g_iColorFilterType > 0 && g_fColorFilterStrength > 0.f)
        displayColor = Apply_ColorVisionFilter(displayColor);
    return displayColor;
}
