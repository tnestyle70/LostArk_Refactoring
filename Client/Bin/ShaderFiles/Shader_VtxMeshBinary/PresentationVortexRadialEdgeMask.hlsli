// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · PS_MAIN_ALPHA.hlsli의 PS_MAIN_ALPHA
float PresentationVortexRadialEdgeMask(float2 rawTexcoord)
{
    /* Every midpoint and corner of the source square is exactly transparent.
       The authored texture may pan, but the silhouette stays camera-centred. */
    const float radial = PresentationVortexRadial(rawTexcoord);
    return 1.f - smoothstep(0.86f, 1.f, radial);
}
