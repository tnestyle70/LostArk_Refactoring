// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 호출 위치 · Resolve_PresentationOverlay.hlsli의 Resolve_PresentationOverlay
float Select_PresentationOverlayCoverage(float4 vSample)
{
	float fCoverage = vSample.a;
    if (0u == g_iPresentationOverlayCoverageChannel)
		fCoverage = vSample.r;
	else if (1u == g_iPresentationOverlayCoverageChannel)
		fCoverage = vSample.g;
	else if (2u == g_iPresentationOverlayCoverageChannel)
		fCoverage = vSample.b;
	return fCoverage;
}
