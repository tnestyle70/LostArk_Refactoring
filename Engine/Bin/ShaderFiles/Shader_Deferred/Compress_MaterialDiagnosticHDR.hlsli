// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · PS_MAIN_FINAL.hlsli의 PS_MAIN_FINAL
float3 Compress_MaterialDiagnosticHDR(float3 color)
{
    color = max(color, 0.f);
    // 하나의 scalar로 압축해 표시 encode 전에 RGB 비율을 유지한다.
    const float peak = max(color.r, max(color.g, color.b));
    return pow(color / (1.f + peak), 1.f / 2.2f);
}
