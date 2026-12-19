// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Resolve_FinalLDR.hlsli의 Resolve_FinalLDR
float3 Sample_SourceGradingLut(float3 color)
{
    // B는 가로로 나열한 인접 slice를 고르고 R/G는 slice 안에서 bilinear 보간한다.
    // 14.9999 제한으로 B=1도 slice14에서 시작하며 보간 가중치는 정확히 1이다.
    float slice = floor(color.b * 14.9999f);
    float2 uv = float2(slice / 16.f + color.r * (15.f / 256.f) + .5f / 256.f,
        color.g * (15.f / 16.f) + .5f / 16.f);
    float3 low = g_SourceGradingLut.SampleLevel(SourceGradingSampler, uv, 0.f).rgb;
    float3 high = g_SourceGradingLut.SampleLevel(SourceGradingSampler, uv + float2(1.f/16.f,0.f), 0.f).rgb;
    return lerp(low, high, color.b * 15.f - slice);
}
