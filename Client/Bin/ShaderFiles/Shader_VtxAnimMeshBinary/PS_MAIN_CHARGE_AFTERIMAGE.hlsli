// Shader_VtxAnimMeshBinary의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_VtxAnimMeshBinary_Interface.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
SCENE_COLOR_BLOOM_OUT PS_MAIN_CHARGE_AFTERIMAGE(VS_OUT input)
{
    const float3 view = normalize(g_vCamPosition.xyz - input.vWorldPos.xyz);
    const float rim = pow(1.f - saturate(abs(dot(normalize(input.vNormal.xyz), view))), 2.f);
    float3 source = 0.f;
    if (g_ChargeAfterimageSourceIntensity > 0.f)
        source = g_DiffuseTexture.Sample(MaterialAnisotropicSampler, input.vTexcoord).rgb * g_ChargeAfterimageSourceIntensity;
    if (g_ChargeAfterimageSourceChannels != 0)
        return Write_SceneColorAndBloom(float4(source + g_ChargeAfterimageAmbientColor.rgb +
            g_ChargeAfterimageColor.rgb * rim, g_ChargeAfterimageColor.a));
    return Write_SceneColorAndBloom(float4(source + g_ChargeAfterimageColor.rgb,
        g_ChargeAfterimageColor.a * lerp(.3f, 1.f, rim)));
}
