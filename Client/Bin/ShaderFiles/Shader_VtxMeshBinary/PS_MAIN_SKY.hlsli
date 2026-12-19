// Shader_VtxMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxMeshBinary_Interface.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_FORWARD PS_MAIN_SKY(VS_OUT input)
{
    PS_OUT_FORWARD output;
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0
    if (IsSourceMapForward())
    {
        output.vColor = EvaluateSourceMapForward(input.vRawTexcoord, input.vWorldPos.xyz,
            input.vTangent.xyz, input.vBinormal.xyz, input.vNormal.xyz, input.vProjPos, input.vColor, input.vSourceExtraUV, input.vLightmapUV);
        output.vColor.a *= g_Opacity;
        output.vBloomContribution = Write_SceneBloom(output.vColor);
    return output;
    }
#endif
    float4 color = g_DiffuseTexture.Sample(SurfaceAnisotropicSampler, input.vTexcoord);
    output.vColor = float4(color.rgb * g_ColorTint.rgb, 1.f);
        output.vBloomContribution = Write_SceneBloom(output.vColor);
    return output;
}
