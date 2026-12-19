// BloomExtract 패스는 앞서 재질·장면이 쓴 Bloom 기여를 현재 UV에서 읽어 블러용 첫 타깃에 옮긴다.
// CRenderer::Render_Bloom이 이 출력의 SRV를 가로 블러에 넘긴다. 밝기 선별과 발광 강도는 입력을 만들 때 적용했다.
PS_OUT_BACKBUFFER PS_MAIN_BLOOM_EXTRACT(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    float3 vScene = Sanitize_HDR(g_PostProcessTexture.Sample(
        PostProcessSampler, In.vTexcoord).rgb);
    Out.vBackBuffer = float4(vScene, 1.f);
    return Out;
}
