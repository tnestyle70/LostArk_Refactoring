// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_BACKBUFFER PS_MAIN_FINAL(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;
    // 장면 전체 진단은 marker와 무관하게 캐릭터와 배경을 포함한다.
    // HDR은 Bloom/exposure/tone 전이고 Tone은 Bloom/exposure를 포함하되 grading 전이다.
    // Graded는 FXAA와 제품 UI 전 실제 최종 색 변환까지 반영한다.
    if (g_MaterialDebugView >= 11u && g_MaterialDebugView <= 13u)
    {
        float3 color;
        if (g_MaterialDebugView == 11u)
            color = Compress_MaterialDiagnosticHDR(Sanitize_HDR(g_SceneHDRTexture.Sample(
                PostProcessSampler, In.vTexcoord).rgb));
        else if (g_MaterialDebugView == 12u)
            color = Resolve_SceneToneBeforeGrade(In.vTexcoord);
        else
            color = Resolve_FinalLDR(In.vTexcoord);
        Out.vBackBuffer = float4(color, 1.f);
        return Out;
    }
    if (g_MaterialDebugView != 0u)
    {
        const int3 pixel = int3(int2(In.vPosition.xy), 0);
        const float marker = g_DepthTexture.Load(pixel).w;
        float3 color = 0.f;
        if (marker == 7.f)
        {
            if (g_MaterialDebugView == 1u)
                color = pow(saturate(g_CharacterSurfaceTexture.Load(pixel).rgb), 1.f / 2.2f);
            else if (g_MaterialDebugView == 2u)
                color = SourceStoneUnit(g_CharacterGeometryTexture.Load(pixel).xyz) * 0.5f + 0.5f;
            else if (g_MaterialDebugView == 3u)
            {
                // 이 family의 가산 target에는 diffuse를 포함한 원본 직접광 전체가 들어 있다.
                // specular만 분리해 기록한 pass로 해석하면 안 된다.
                const float3 direct = max(g_SpecularTexture.Load(pixel).rgb, 0.f);
                color = pow(direct / (1.f + direct), 1.f / 2.2f);
            }
            // 이 permutation에는 원본 reflection texture/ORM 입력이 없다.
            Out.vBackBuffer = float4(color, 1.f);
            return Out;
        }
        if (marker == 1.f || marker == 2.f || marker == 3.f ||
            (marker == 4.f || marker == 8.f || marker == 9.f || marker == 10.f ||
                (marker >= 11.f && marker <= 14.f)))
        {
            if (g_MaterialDebugView == 2u)
                color = g_NormalTexture.Load(pixel).rgb;
            else if (g_MaterialDebugView >= 5u)
            {
                // legacy marker2는 이 채널에 specular power/mask를 기록한다.
                // 그 값을 복원된 PBR 진단값처럼 표시하지 않는다.
                if (marker == 3.f)
                {
                    if (g_MaterialDebugView == 14u)
                        color = Compress_MaterialDiagnosticHDR(Resolve_MapCubeDiffuse(pixel));
                    else if (g_MaterialDebugView == 5u)
                        color = g_NormalTexture.Load(pixel).aaa;
                    else if (g_MaterialDebugView == 6u)
                        color = g_MaterialSpecularTexture.Load(pixel).aaa;
                    else if (g_MaterialDebugView == 7u)
                        color = g_DepthTexture.Load(pixel).zzz;
                    else if (g_MaterialDebugView >= 8u && g_MaterialDebugView <= 10u)
                    {
                        const float3 environment = g_CharacterSurfaceTexture.Load(pixel).rgb;
                        const float3 combined = g_CharacterGeometryTexture.Load(pixel).rgb;
                        if (g_MaterialDebugView == 8u)
                            color = combined - environment;
                        else if (g_MaterialDebugView == 9u)
                            color = environment;
                        else
                            color = g_DiffuseTexture.Load(pixel).rgb * g_ShadeTexture.Load(pixel).rgb;
                        // 직접 specular와 같은 HDR 진단 곡선을 쓴다.
                        color = Compress_MaterialDiagnosticHDR(color);
                    }
                }
            }
            else
            {
                color = g_MaterialDebugView == 3u ?
                    g_SpecularTexture.Load(pixel).rgb : g_DiffuseTexture.Load(pixel).rgb;
                if ((marker == 4.f || marker == 8.f || marker == 9.f || marker == 10.f ||
                    (marker >= 11.f && marker <= 14.f)) && g_MaterialDebugView != 3u)
                    color *= g_MaterialSpecularTexture.Load(pixel).a;
                // 원본 기여 진단은 scene exposure·Bloom·FXAA를 거치지 않는다.
                // specular는 HDR일 수 있으므로 이 진단 표시에서만 압축한다.
                if (g_MaterialDebugView == 3u)
                    color = max(color, 0.f) / (1.f + max(color, 0.f));
                color = pow(saturate(color), 1.f / 2.2f);
            }
        }
        Out.vBackBuffer = float4(color, 1.f);
        return Out;
    }
    Out.vBackBuffer = float4(Resolve_FinalFXAA(In.vTexcoord), 1.f);

    return Out;
}
