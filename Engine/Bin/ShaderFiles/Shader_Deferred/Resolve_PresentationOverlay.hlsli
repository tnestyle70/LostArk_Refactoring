// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · PS_MAIN_DISPLAY_OVERLAY.hlsli의 PS_MAIN_DISPLAY_OVERLAY
float4 Resolve_PresentationOverlay(float2 texcoord)
{
    float fRotation = radians(-(
        g_fPresentationOverlayRotationDegrees +
        g_fPresentationOverlayAngularVelocityDegreesPerSecond *
            g_fPresentationTime));
    float fCos = cos(fRotation);
    float fSin = sin(fRotation);
    float2 vCentered = texcoord - g_vPresentationOverlayPosition;
    float2 vRotated = float2(
        vCentered.x * fCos - vCentered.y * fSin,
        vCentered.x * fSin + vCentered.y * fCos);
    float2 vCard = vRotated /
        max(g_vPresentationOverlayScale, float2(0.00001f, 0.00001f)) + 0.5f;
    bool bInside = all(vCard >= float2(0.f, 0.f)) &&
        all(vCard <= float2(1.f, 1.f));
    if (!bInside)
    {
        return float4(0.f, 0.f, 0.f, 0.f);
    }
    float2 vOverlayUv = vCard +
        g_vPresentationOverlayUvDriftPerSecond * g_fPresentationTime;
    float4 vOverlay = Sample_PresentationOverlay(vOverlayUv);
    float fCoverage = saturate(
        Select_PresentationOverlayCoverage(vOverlay));
    float fAlpha = saturate(fCoverage *
        g_fPresentationOverlayAlpha * g_vPresentationOverlayTint.a);
    float3 vRadiance = Sanitize_HDR(
        vOverlay.rgb * g_vPresentationOverlayTint.rgb);
    return float4(vRadiance, fAlpha);
}
