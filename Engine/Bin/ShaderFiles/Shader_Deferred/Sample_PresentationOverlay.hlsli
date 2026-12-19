// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Resolve_PresentationOverlay.hlsli의 Resolve_PresentationOverlay
float4 Sample_PresentationOverlay(float2 vTexcoord)
{
	float4 vSample = float4(0.f, 0.f, 0.f, 0.f);
    if (0u == g_iPresentationOverlayFilter)
    {
        if (0u == g_iPresentationOverlayAddress)
            vSample = g_PresentationOverlayTexture.Sample(
                PresentationOverlayPointClampSampler, vTexcoord);
		else
			vSample = g_PresentationOverlayTexture.Sample(
				PresentationOverlayPointWrapSampler, vTexcoord);
    }
	else if (0u == g_iPresentationOverlayAddress)
		vSample = g_PresentationOverlayTexture.Sample(
			PresentationOverlayLinearClampSampler, vTexcoord);
	else
		vSample = g_PresentationOverlayTexture.Sample(
			PresentationOverlayLinearWrapSampler, vTexcoord);
	return vSample;
}
