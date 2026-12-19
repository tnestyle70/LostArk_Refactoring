// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Resolve_LocalLight.hlsli의 Resolve_LocalLight
PS_OUT_LIGHT Resolve_SourceCharacterLight(PS_IN input, float3 lightDirection,
    float attenuation, float directShadow, DEFERRED_LIGHT_INPUT light)
{
    PS_OUT_LIGHT output = (PS_OUT_LIGHT)0;
    const int3 pixel = int3(int2(input.vPosition.xy), 0);
    const float4 depth = g_DepthTexture.Load(pixel);
    if (depth.w != 5.f || depth.z != float(g_SourceCharacterRow) ||
        g_SourceCharacterRow == 0u || attenuation <= 0.f) discard;
    const float4 surface = g_CharacterSurfaceTexture.Load(pixel);
    const float4 geometry = g_CharacterGeometryTexture.Load(pixel);
    const float3 position = g_GeometricNormalTexture.Load(pixel).xyz;
    const float3 normal = SourceCharacterSafeUnit(geometry.xyz);
    const float3 tangent = SourceCharacterOctDecode(surface.zw);
    const float3 binormal = SourceCharacterSafeUnit(cross(normal, tangent)) * (geometry.w < 0.f ? -1.f : 1.f);
    const float4 clipPosition = mul(mul(float4(position,1.f),
        g_SourceCharacterViewMatrix),g_SourceCharacterProjMatrix);
    float4 vertexChannels = g_MaterialSpecularTexture.Load(pixel);
    if (IsSourceMovieStatic(g_SourceCharacterProgram) && vertexChannels.z < 0.f)
        vertexChannels.z = -1.f-vertexChannels.z;
    SOURCE_CHARACTER_NATIVE_INPUT nativeInput = MakeSourceCharacterInput(surface.xy,
        vertexChannels, position, tangent, binormal, normal,
        g_vCamPosition.xyz, clipPosition,
        mul(g_SourceCharacterViewMatrix,g_SourceCharacterProjMatrix),
        lightDirection, light.diffuse.rgb, directShadow, abs(geometry.w) < 1.5f);
    SOURCE_CHARACTER_NATIVE_OUTPUT native = EvaluateSourceCharacterLight(nativeInput);
    if (native.discarded)
        return output;
    // native 직접광 출력은 이미 albedo와 두 lighting lobe를 포함한다.
    // 기존 Combine은 Specular를 더할 때 albedo를 다시 곱하지 않는다.
    // hair의 native pass는 자체 투영 PCF 계약을 쓴다. 그 엔진 소유 투영 입력이
    // 연결되기 전에는 현재 renderer의 shadow를 한 번 적용한다.
    const float shadowAdapter = (g_SourceCharacterProgram == 7u ||
        g_SourceCharacterProgram == 18u || g_SourceCharacterProgram == 20u ||
        g_SourceCharacterProgram == 99u) ? directShadow : 1.f;
    output.vSpecular = float4(native.targets[0].rgb * (attenuation * shadowAdapter), 0.f);
    // 엔진 소유 원본 SH/cube 값은 이 MIC의 저작값이 아니다.
    // scene이 명시한 ambient 근사를 복원된 직접광과 별개로 유지한다.
    const bool nativeMapMaterial = (g_SourceCharacterProgram >= 80u && g_SourceCharacterProgram <= 83u) || IsSourceStaticMapSL10();
    const bool nativeMapBaked = nativeMapMaterial && g_SourceMapMonsterBakedEnabled != 0u &&
        (IsSourceMovieStatic(g_SourceCharacterProgram) ? g_MaterialSpecularTexture.Load(pixel).z < 0.f :
         (IsSourceStaticMapSL10() ? g_MaterialSpecularTexture.Load(pixel).z : g_MaterialSpecularTexture.Load(pixel).w) > .5f);
    // 누락된 원본 SH/probe 입력은 scene에서 명시적인 값으로 보완할 수 있다.
    // 이 값은 제외된 방향광 RGB와 독립적이며 기본값은 0이다.
    // native IBL은 RT4에 남기고 복원한 MRT3 albedo는 Combine에서 한 번 곱한다.
    output.vShade = nativeMapBaked ? 0.f :
        (light.diffuse * light.ambient + (nativeMapMaterial ? 0.f : light.sourceCharacterAmbient)) * g_vMtrlAmbient *
        (attenuation * Resolve_AmbientOcclusion(input.vTexcoord));
    output.vShade.a = 0.f;
    return output;
}
