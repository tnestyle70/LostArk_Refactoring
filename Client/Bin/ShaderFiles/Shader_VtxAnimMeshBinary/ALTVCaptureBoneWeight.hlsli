// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · VS_MAIN.hlsli의 VS_MAIN
float ALTVCaptureBoneWeight(uint4 indices, float4 weights, uint captureBoneIndex)
{
    return saturate(dot(weights, float4(indices.x == captureBoneIndex ? 1.f : 0.f,
        indices.y == captureBoneIndex ? 1.f : 0.f, indices.z == captureBoneIndex ? 1.f : 0.f,
        indices.w == captureBoneIndex ? 1.f : 0.f)));
}
