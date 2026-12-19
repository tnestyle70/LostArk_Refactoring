// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_ALPHA.hlsli의 PS_MAIN_ALPHA
float PresentationVortexRadial(float2 rawTexcoord)
{
    return length(rawTexcoord - float2(0.5f, 0.5f)) * 2.f;
}
