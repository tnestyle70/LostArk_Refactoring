// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
void PS_MAIN_SHADOW(VS_OUT input)
{
    ApplyDeployPresentationOpacityDither(input.vPosition);
    float4 diffuse = g_DiffuseTexture.Sample(MaterialAnisotropicSampler, input.vTexcoord);
    if (diffuse.a < 0.3f)
        discard;
}
