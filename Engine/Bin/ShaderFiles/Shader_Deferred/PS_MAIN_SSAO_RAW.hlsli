// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// SSAO raw pass의 픽셀 진입점이다. 화면 UV를 받아 밝기 차폐 비율을 출력하며 색 조명 자체를 계산하지 않는다.
// Horizon은 방향×거리 단계, 일반 SSAO는 4/8/12 주변 표본이므로 같은 숫자의 품질 설정도 작업량이 다르다.
// 일반 커널의 상수 인자로 unroll 범위를 확정한다. depth 복원·배경 판정·blur 비용은 표본 수와 따로 센다.
// 반환한 AO는 다음 bilateral blur와 조명 합성이 소비한다. CPU 설정의 켜짐/표본 수는 이 함수가 바꾸지 않는다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_BACKBUFFER PS_MAIN_SSAO_RAW(PS_IN In)
{
    [branch] if (g_iHorizonAOEnabled != 0u)
        return Evaluate_HorizonAO(In);
    [branch] if (g_iSSAOSampleCount == 4u)
        return Evaluate_SSAORaw(In, 4);
    [branch] if (g_iSSAOSampleCount == 8u)
        return Evaluate_SSAORaw(In, 8);
    return Evaluate_SSAORaw(In, 12);
}
