// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// Shader_Deferred_Passes.hlsli의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
PS_OUT_BACKBUFFER PS_MAIN_COMBINED(PS_IN In)
{
    PS_OUT_BACKBUFFER Out = (PS_OUT_BACKBUFFER)0;

    vector vDiffuse = g_DiffuseTexture.Sample(LinearSampler, In.vTexcoord);
    if (0.f == vDiffuse.a)
        discard;

    vector vShade = g_ShadeTexture.Sample(LinearSampler, In.vTexcoord);

    vector vSpecular = g_SpecularTexture.Sample(LinearSampler, In.vTexcoord);
    vector vEmissive = g_EmissiveTexture.Sample(LinearSampler, In.vTexcoord);


    vector vLitColor = vDiffuse * vShade + vSpecular;
    const int3 pixel = int3(int2(In.vPosition.xy), 0);
    if (g_DepthTexture.Load(pixel).w == 3.f)
    {
        const float3 indirect = g_CharacterGeometryTexture.Load(pixel).rgb;
        const float3 position = g_GeometricNormalTexture.Load(pixel).xyz;
        const float3 normal = Decode_MapPBRGeometricNormal(pixel);
        const float screenAO = Resolve_AmbientOcclusion(In.vTexcoord);
        vLitColor.rgb += (indirect * Resolve_DynamicBakedShadow(position, normal) +
            Resolve_MapCubeDiffuse(pixel)) * screenAO;
    }
    vLitColor.rgb = Resolve_HeightFog(vLitColor.rgb, In.vTexcoord);
    /* Emissive와 Effect의 HDR 기여는 조명을 받는 표면이 아니라 발광원이다.
       carrier가 그림자 안에 있어도 Bloom 입력에 남겨야 한다. */
    Out.vBackBuffer = vLitColor + vEmissive;
    if (g_iPortraitCapture != 0u)
        Out.vBackBuffer.a = 1.f;
    // source-character G-buffer의 normal.a는 typed 조명에서 다른 용도로 쓰지 않는다.
    // deferred model-cue 경로에서도 문서별 배율을 보존한다.
    const float bloomMarker = g_NormalTexture.Load(pixel).a;
    const bool hasBloomOverride = g_DepthTexture.Load(pixel).w == 5.f && bloomMarker > 0.f;
    // UNORM16 alpha=0은 scene 기본값 선택이며 명시적인 intensity=0은 정확히 code3855다.
    const float authoredBloom = bloomMarker <= 1.f / 17.f + 0.5f / 65535.f ?
        0.f : clamp(bloomMarker * 17.f - 1.f, 0.f, 16.f);
    const float bloomIntensity = hasBloomOverride ? authoredBloom : g_fSceneBloomIntensity;
    Out.vBloomContribution = float4(min(Extract_SceneBloom(Out.vBackBuffer.rgb) *
        bloomIntensity, 60000.f), Out.vBackBuffer.a);
    return Out;
}
