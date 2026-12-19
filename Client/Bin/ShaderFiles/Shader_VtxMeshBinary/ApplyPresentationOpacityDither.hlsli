// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN.hlsli의 PS_MAIN
void ApplyPresentationOpacityDither(float4 screenPosition)
{
    /* Opaque Deploy props cannot alpha-blend into the G-buffer. A fixed 4x4
       ordered mask gives their short destruction envelope a deterministic
       coverage fade while preserving depth/deferred correctness. Opacity 1 is
       byte-for-byte the legacy draw path and opacity 0 submits no fragment. */
    static const float thresholds[16] = {
        0.5f / 16.f,  8.5f / 16.f,  2.5f / 16.f, 10.5f / 16.f,
       12.5f / 16.f,  4.5f / 16.f, 14.5f / 16.f,  6.5f / 16.f,
        3.5f / 16.f, 11.5f / 16.f,  1.5f / 16.f,  9.5f / 16.f,
       15.5f / 16.f,  7.5f / 16.f, 13.5f / 16.f,  5.5f / 16.f
    };
    const uint2 pixel = uint2(screenPosition.xy) & 3u;
    clip(saturate(g_Opacity) - thresholds[pixel.y * 4u + pixel.x]);
}
