// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_SSAO_BLUR.hlsli의 PS_MAIN_SSAO_BLUR
float3 Decode_SSAONormal(float2 vTexcoord)
{
    // marker7은 최종 혼합 법선을 정규화하지 않은 채 공유 RT7에 기록한다.
    // RT1에는 직접 specular에 사용하는 base normal을 의도적으로 남긴다.
    if (g_DepthTexture.SampleLevel(PointSampler, vTexcoord, 0.f).w == 7.f)
        return SourceStoneUnit(g_CharacterGeometryTexture.SampleLevel(
            PointSampler, vTexcoord, 0.f).xyz);
    float3 vNormal = g_NormalTexture.Sample(
        PostProcessSampler, vTexcoord).xyz * 2.f - 1.f;
    float fLengthSquared = dot(vNormal, vNormal);
    return fLengthSquared > 0.000001f ?
        vNormal * rsqrt(fLengthSquared) : float3(0.f, 0.f, 1.f);
}
