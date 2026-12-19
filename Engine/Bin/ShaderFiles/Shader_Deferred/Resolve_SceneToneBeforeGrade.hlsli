// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · PS_MAIN_FINAL.hlsli의 PS_MAIN_FINAL
float3 Resolve_SceneToneBeforeGrade(float2 uv)
{
    const float3 scene = Sanitize_HDR(g_SceneHDRTexture.Sample(
        PostProcessSampler, clamp(uv, 0.f, 1.f)).rgb);
    const float3 bloom = g_iBloomEnabled != 0u ? Sanitize_HDR(g_BloomTexture.Sample(
        PostProcessSampler, clamp(uv, 0.f, 1.f)).rgb) : 0.f;
    const float3 input = scene + bloom * g_vSceneBloomTint.rgb;
    if (g_iSourcePostProcessEnabled != 0)
        return Tonemap_SourceCustomizable(Sanitize_HDR(input * g_fToneMapExposure));
    const float3 white = max(Tonemap_Hable(max(g_fToneMapWhitePoint, 1.f).xxx), 0.00001f);
    const float3 mapped = Tonemap_Hable(input * max(g_fToneMapExposure, 0.01f)) / white;
    return pow(saturate(mapped), 1.f / max(g_fToneMapGamma, 1.f));
}
