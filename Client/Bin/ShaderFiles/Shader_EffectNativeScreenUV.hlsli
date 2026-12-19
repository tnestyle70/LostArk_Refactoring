#ifndef EFFECT_NATIVE_SCREEN_UV_HLSLI
#define EFFECT_NATIVE_SCREEN_UV_HLSLI
// Engine vertex-factory adapter: project coordinates are (UE.x,UE.z,-UE.y).
// 대표 호출 위치 · Shader_EffectMeshFamilyCarrier.hlsli의 PS_MATERIAL
float2 ALTVNativeScreenUV(float2 pixelPosition)
{
    uint width, height;
    g_EffectSceneDepthTexture.GetDimensions(width, height);
    return pixelPosition / float2(width, height);
}
#endif
