// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Interface.hlsli의 셰이더 컴파일 선언에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
VS_OUT VS_MAIN(VS_IN input)
{
    VS_OUT output;

    matrix boneMatrix =
        g_BoneMatrices[input.vBlendIndices.x] * input.vBlendWeights.x +
        g_BoneMatrices[input.vBlendIndices.y] * input.vBlendWeights.y +
        g_BoneMatrices[input.vBlendIndices.z] * input.vBlendWeights.z +
        g_BoneMatrices[input.vBlendIndices.w] * input.vBlendWeights.w;

    float4 position = mul(float4(input.vPosition, 1.f), boneMatrix);
    float4 normal = mul(float4(input.vNormal, 0.f), boneMatrix);
    float4 tangent = mul(float4(input.vTangent, 0.f), boneMatrix);
    float4 binormal = mul(float4(input.vBinormal, 0.f), boneMatrix);

    matrix worldView = mul(g_WorldMatrix, g_ViewMatrix);
    matrix worldViewProjection = mul(worldView, g_ProjMatrix);

    output.vPosition = mul(position, worldViewProjection);
    output.vNormal = normalize(mul(normal, g_WorldMatrix));
    output.vTangent = normalize(mul(tangent, g_WorldMatrix));
    output.vBinormal = normalize(mul(binormal, g_WorldMatrix));
    output.vTexcoord = input.vTexcoord;
    output.vWorldPos = mul(position, g_WorldMatrix);
    output.vProjPos = output.vPosition;
    output.vSourceExtraUV = float4(input.vTexcoord1, input.vTexcoord2);
    output.fALTVCaptureWeight = ALTVCaptureBoneWeight(input.vBlendIndices, input.vBlendWeights, g_ALTVCaptureBoneIndex);
    return output;
}
