// 정적 shadow texture의 거리 값을 전송 곡선으로 바꿔 빛의 통과 비율을 계산한다.
// PickPos.w에는 기존 법선 비트를 보존하며 shadow 채널 번호를 함께 기록한다.
#ifndef LOSTARK_STATIC_SHADOW_MAP_INCLUDED
#define LOSTARK_STATIC_SHADOW_MAP_INCLUDED

Texture2D g_StaticShadowTexture;
uint g_HasStaticShadow = 0u;
uint g_StaticShadowChannel = 0u;
float4 g_StaticShadowTransfer = float4(0.f, 1.f, 1.f, 0.f);
float4 g_StaticShadowScaleBias = 0.f;
SamplerState SourceStaticShadowSampler
{
    Filter = MIN_MAG_MIP_LINEAR;
    AddressU = Clamp;
    AddressV = Clamp;
};

// PickPos는 RGBA32_FLOAT 형식이다. 가수부의 법선·RNM 비트
// 23개를 보존하고 유한한 양수의 지수부에 픽셀별 그림자 채널(0..15)을 저장한다.
// CPicking은 XYZ를 읽고 W=1로 복원하며 법선 디코더는 가수부만 읽는다.
// 대표 호출 위치 · PS_MAIN.hlsli의 PS_MAIN
float EncodeMapStaticShadowChannel(float packedW)
{
    if (g_HasStaticShadow == 0u) return packedW;
    return asfloat((asuint(packedW) & 0x007fffffu) | ((127u + g_StaticShadowChannel) << 23u));
}

// 원본 픽셀 셰이더의 부호 있는 거리 변환에는 원본의 아틀라스 텍셀, UV, 지수를
// 쓴다. CPU의 바이어스와 배율은 PROJECT_ADAPTER의 폭으로
// 계산한다. 호출자는 배치별 원본 그림자 아틀라스 UV 변환을 적용한 UV1을 전달한다.
// 대표 호출 위치 · Shader_StaticShadowMap.hlsli의 EvaluateMapStaticShadow
float EvaluateMapStaticShadowDistance(float distance)
{
    return pow(saturate((distance + g_StaticShadowTransfer.x) * g_StaticShadowTransfer.y),
        g_StaticShadowTransfer.z);
}

// 대표 호출 위치 · PS_MAIN.hlsli의 PS_MAIN
// 이 단계는 g_StaticShadowTexture 텍스처에서 값을 읽는다.
float EvaluateMapStaticShadow(float2 shadowUV)
{
    if (g_HasStaticShadow == 0u) return 1.f;
    return EvaluateMapStaticShadowDistance(g_StaticShadowTexture.Sample(SourceStaticShadowSampler, shadowUV).r);
}

#endif
