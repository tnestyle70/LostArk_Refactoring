// Shader_Deferred의 함수 정본. 입력·수식·연산 순서는 분리 전과 같다.
// 대표 호출 위치 · Resolve_LocalLight.hlsli의 Resolve_LocalLight
bool Reject_LightReceiver(PS_IN input, DEFERRED_LIGHT_INPUT light)
{
    if (light.flags.x == 1u && g_SourceCharacterRow == 0u)
        return true;
    // native static map row는 character carrier를 공유한다. RNM이 있는 경우
    // 일반 map family와 마찬가지로 이미 bake된 원본 광원을 제외한다.
    if (light.flags.x != 1u && light.flags.x != 2u)
        return false;
    const int3 pixel = int3(int2(input.vPosition.xy), 0);
    const float marker = g_DepthTexture.Load(pixel).w;
    if (g_SourceCharacterRow != 0u)
        return marker == 5.f && ((g_SourceCharacterProgram >= 80u &&
            g_SourceCharacterProgram <= 83u) || IsSourceStaticMapSL10()) && g_SourceMapMonsterBakedEnabled != 0u &&
            (IsSourceMovieStatic(g_SourceCharacterProgram) ? g_MaterialSpecularTexture.Load(pixel).z < 0.f :
         (IsSourceStaticMapSL10() ? g_MaterialSpecularTexture.Load(pixel).z : g_MaterialSpecularTexture.Load(pixel).w) > .5f);
    const bool sourceMap = marker == 3.f || marker == 4.f ||
        (marker >= 7.f && marker <= 14.f);
    return sourceMap && (asuint(g_GeometricNormalTexture.Load(pixel).w) & 0x00400000u) != 0u;
}
