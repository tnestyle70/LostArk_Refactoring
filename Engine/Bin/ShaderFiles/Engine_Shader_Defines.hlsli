
// 여러 FX가 공유하는 sampler·rasterizer·depth·blend 상태와 scene/bloom 출력 보조 함수를 정의한다.
sampler LinearSampler = sampler_state
{
    Filter = MIN_MAG_MIP_LINEAR;
    AddressU = WRAP;
    AddressV = WRAP;
};

sampler PointSampler = sampler_state
{
    Filter = MIN_MAG_MIP_POINT;
    AddressU = WRAP;
    AddressV = WRAP;
};

RasterizerState RS_Default
{
    FillMode = Solid;
    CullMode = Back;
    FrontCounterClockwise = false;
};

RasterizerState RS_Wireframe
{
    FillMode = Wireframe;
    CullMode = Back;
    FrontCounterClockwise = false;
};

RasterizerState RS_Cull_CW
{
    FillMode = Solid;
    CullMode = front;
    FrontCounterClockwise = false;
};

RasterizerState RS_Cull_None
{
    FillMode = Solid;
    CullMode = None;
    FrontCounterClockwise = false;
};

DepthStencilState DSS_Default
{
    DepthEnable = true;
    DepthWriteMask = all;
    DepthFunc = less_equal;
};

DepthStencilState DSS_ZNone
{
    DepthEnable = false;
    DepthWriteMask = zero;    
};

DepthStencilState DSS_ReadOnly
{
    DepthEnable = true;
    DepthWriteMask = zero;
    DepthFunc = less_equal;
};

BlendState BS_Default
{
    BlendEnable[0] = false;
};



BlendState BS_AlphaBlend
{
    BlendEnable[0] = true;
    SrcBlend = Src_Alpha;
    DestBlend = Inv_Src_Alpha;
    BlendOp = Add;
};

BlendState BS_Additive
{
    BlendEnable[0] = true;
    SrcBlend = Src_Alpha;
    DestBlend = One;
    BlendOp = Add;
};

BlendState BS_Blend
{
    BlendEnable[0] = true;
    BlendEnable[1] = true;

    SrcBlend = one;
    DestBlend = one;
    BlendOp = Add;

};


// RT0에는 원래 HDR 복사휘도를, RT2에는 별도로 가중치를 적용한 블룸을
// 기록한다. 임계값과 완만한 전환 폭은 렌더러가 정하고 강도는 이펙트 소유자가
// 바인딩한다. 셰이더 전용 음수 표식은 장면 벤치마크 강도를 선택한다.
float g_fEffectBloomIntensity = -1.f;
float g_fSceneBloomIntensity = 1.f;
float g_fEffectBloomThreshold = 1.f;
float g_fEffectBloomSoftKnee = 0.5f;

// 대표 호출 위치 · Engine_Shader_Defines.hlsli의 Write_SceneBloom
float3 Extract_SceneBloom(float3 radiance)
{
    radiance = min(max(radiance, 0.f), 60000.f);
    const float threshold = max(g_fEffectBloomThreshold, 0.f);
    const float knee = max(g_fEffectBloomSoftKnee, 0.f);
    const float brightness = max(radiance.r, max(radiance.g, radiance.b));
    float soft = clamp(brightness - threshold + knee, 0.f, 2.f * knee);
    soft = soft * soft / (4.f * knee + 0.00001f);
    return radiance * (max(brightness - threshold, soft) / max(brightness, 0.00001f));
}

// 대표 호출 위치 · Engine_Shader_Defines.hlsli의 Write_SceneColorAndBloom
float4 Write_SceneBloom(float4 sceneColor)
{
    return float4(min(Extract_SceneBloom(sceneColor.rgb) *
        clamp(g_fEffectBloomIntensity >= 0.f ? g_fEffectBloomIntensity :
            g_fSceneBloomIntensity, 0.f, 16.f), 60000.f), sceneColor.a);
}

// Engine_Shader_Defines.hlsli의 Write_SceneColorAndBloom에서 결과로 반환한다.
// 렌더 타깃의 출력를 묶는다. SV_TARGET0, SV_TARGET2 시맨틱으로 각 필드의 연결을 맞춘다.
struct SCENE_COLOR_BLOOM_OUT
{
    float4 SceneColor : SV_TARGET0;
    float4 BloomContribution : SV_TARGET2;
};

// 대표 호출 위치 · Shader_VtxAnimMeshPreview_V2.hlsl의 PS_MAIN
SCENE_COLOR_BLOOM_OUT Write_SceneColorAndBloom(float4 color)
{
    SCENE_COLOR_BLOOM_OUT output;
    output.SceneColor = color;
    output.BloomContribution = Write_SceneBloom(color);
    return output;
}

// 가변 상태는 픽셀 셰이더 호출 한 번에만 유효하며 서로 다른 드로 호출이 공유하지 않는다.
static uint g_EffectSceneReadMode = 0u;
static bool g_EffectSceneSampleUsed = false;
Texture2D g_EffectStartingSceneBloomTexture;

// 보조 블룸 계산은 재질의 픽셀 피복 값을 재사용한다. 기준 복사휘도를 영으로
// 두면서 클립 값이 달라져도 원래 HDR 프래그먼트가 제거되지 않게 한다.
void Effect_Clip(float value) { if (g_EffectSceneReadMode == 0u) clip(value); }
// clip 조건을 만족하지 못한 픽셀은 이 패스의 출력에서 제외한다.
void Effect_Clip(float2 value) { if (g_EffectSceneReadMode == 0u) clip(value); }
// clip 조건을 만족하지 못한 픽셀은 이 패스의 출력에서 제외한다.
void Effect_Clip(float3 value) { if (g_EffectSceneReadMode == 0u) clip(value); }
// clip 조건을 만족하지 못한 픽셀은 이 패스의 출력에서 제외한다.
void Effect_Clip(float4 value) { if (g_EffectSceneReadMode == 0u) clip(value); }
