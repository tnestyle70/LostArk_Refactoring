// HDR 장면과 bloom을 같은 표본으로 필터링한다. 톤 매핑과 HUD는 이 pass 뒤에서 처리한다.
#include "Engine_Shader_Defines.hlsli"

float4x4 g_WorldMatrix, g_ViewMatrix, g_ProjMatrix;
float4x4 g_CameraProjectionInverse, g_CameraWorld, g_PreviousViewProjection;
float2 g_vInverseSceneSize;
float g_fFocusDistance, g_fFocusRange, g_fMaxBlurPixels;
float g_fShutterFraction, g_fMaxMotionPixels;
Texture2D g_DepthTexture, g_SceneHDRTexture, g_SceneBloomTexture;
sampler CinematicLinearClamp = sampler_state
{
    Filter = MIN_MAG_MIP_LINEAR;
    AddressU = CLAMP;
    AddressV = CLAMP;
};

// Shader_CinematicPost.hlsl의 VS_MAIN에서 입력으로 받는다.
// 파이프라인에서 주고받는 정점 속성를 묶는다. POSITION, TEXCOORD0 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_IN { float3 position : POSITION; float2 uv : TEXCOORD0; };
// Shader_CinematicPost.hlsl의 VS_MAIN에서 결과로 반환한다.
// Shader_CinematicPost.hlsl의 LoadBase에서 입력으로 받는다.
// 정점·픽셀 단계가 주고받는 위치와 보간 데이터를 묶는다. SV_POSITION, TEXCOORD0 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_IN { float4 position : SV_POSITION; float2 uv : TEXCOORD0; };
// Shader_CinematicPost.hlsl의 LoadBase에서 결과로 반환한다.
// 렌더 타깃의 출력를 묶는다. SV_TARGET0, SV_TARGET2 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_OUT { float4 scene : SV_TARGET0; float4 bloom : SV_TARGET2; };
// Shader_CinematicPost.hlsl의 셰이더 컴파일 선언에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
// 입력의 input.position, input.uv 필드를 읽어 계산한다.
PS_IN VS_MAIN(VS_IN input)
{
    PS_IN output;
    output.position = mul(float4(input.position, 1.f), mul(mul(g_WorldMatrix, g_ViewMatrix), g_ProjMatrix));
    output.uv = input.uv;
    return output;
}

// 대표 호출 위치 · Shader_CinematicPost.hlsl의 LoadBase
float4 FiniteColor(float4 color)
{
    return all(isfinite(color)) ? color : float4(0.f, 0.f, 0.f, 1.f);
}
// 대표 호출 위치 · Shader_CinematicPost.hlsl의 PS_DEPTH_OF_FIELD
// 이 단계는 g_SceneHDRTexture, g_SceneBloomTexture 텍스처에서 값을 읽는다.
PS_OUT LoadBase(PS_IN input)
{
    PS_OUT output;
    output.scene = FiniteColor(g_SceneHDRTexture.Load(int3(input.position.xy, 0)));
    output.bloom = FiniteColor(g_SceneBloomTexture.Load(int3(input.position.xy, 0)));
    return output;
}
// 대표 호출 위치 · Shader_CinematicPost.hlsl의 PS_DEPTH_OF_FIELD
// 이 단계는 g_DepthTexture 텍스처에서 값을 읽는다. 호출자에게 depth 출력 매개변수로 계산값을 전달한다.
bool ReadDepth(float2 uv, out float4 depth)
{
    uint width, height;
    g_DepthTexture.GetDimensions(width, height);
    int2 pixel = clamp(int2(uv * float2(width, height)), int2(0, 0), int2(width, height) - 1);
    depth = g_DepthTexture.Load(int3(pixel, 0));
    // Engine 깊이 ABI: x는 NDC, y는 view-space z / 1000m이다. 하늘과 미기록 픽셀은 원본을 유지한다.
    return all(isfinite(depth)) && depth.x >= 0.f && depth.x < 0.99999f &&
        depth.y > 0.000001f && depth.y < 0.99999f;
}
// 대표 호출 위치 · Shader_CinematicPost.hlsl의 PS_DEPTH_OF_FIELD
bool Inside(float2 uv)
{
    return all(uv >= g_vInverseSceneSize * 0.5f) && all(uv <= 1.f - g_vInverseSceneSize * 0.5f);
}
// 대표 호출 위치 · Shader_CinematicPost.hlsl의 PS_DEPTH_OF_FIELD
bool SameSurfaceDepth(float centerDepth, float sampleDepth)
{
    // 깊이 경계 너머의 색이 전경에 번지는 것을 제한한다. 별도 투명 깊이/속도 버퍼는 없다.
    return abs(sampleDepth - centerDepth) <= max(0.15f, centerDepth * 0.03f);
}
// 대표 호출 위치 · Shader_CinematicPost.hlsl의 PS_DEPTH_OF_FIELD
// 이 단계는 g_SceneHDRTexture, g_SceneBloomTexture 텍스처에서 값을 읽는다. 호출자에게 scene, bloom, total 출력 매개변수로 계산값을 전달한다.
void Accumulate(float2 uv, float weight, inout float3 scene, inout float3 bloom, inout float total)
{
    scene += FiniteColor(g_SceneHDRTexture.SampleLevel(CinematicLinearClamp, uv, 0)).rgb * weight;
    bloom += FiniteColor(g_SceneBloomTexture.SampleLevel(CinematicLinearClamp, uv, 0)).rgb * weight;
    total += weight;
}

// Shader_CinematicPost.hlsl의 DepthOfField 패스에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
// 입력의 input.uv 필드를 읽어 계산한다.
PS_OUT PS_DEPTH_OF_FIELD(PS_IN input)
{
    PS_OUT output = LoadBase(input);
    float4 depth;
    if (!ReadDepth(input.uv, depth)) return output;
    float distance = depth.y * 1000.f;
    // 초점 범위는 선명한 구간의 전체 폭이다. 바깥 절반 범위에서 지정 픽셀 반경까지 연속적으로 증가한다.
    float halfRange = max(g_fFocusRange * 0.5f, 0.05f);
    float radius = saturate((abs(distance - g_fFocusDistance) - halfRange) / halfRange) * g_fMaxBlurPixels;
    if (radius < 0.5f) return output;
    float3 scene = output.scene.rgb, bloom = output.bloom.rgb;
    float total = 1.f;
    // 고정 원판 표본이므로 시간 이력 없이 동작한다. 초점 거리/범위는 m, 반경은 출력 픽셀이다.
    [unroll] for (int index = 0; index < 16; ++index)
    {
        float angle = (float(index) + 0.5f) * 2.39996323f;
        float2 offset = float2(cos(angle), sin(angle)) * sqrt((float(index) + 0.5f) / 16.f);
        float2 uv = input.uv + offset * radius * g_vInverseSceneSize;
        float4 sampleDepth;
        if (Inside(uv) && ReadDepth(uv, sampleDepth) && SameSurfaceDepth(distance, sampleDepth.y * 1000.f))
            Accumulate(uv, 1.f, scene, bloom, total);
    }
    output.scene.rgb = scene / total;
    output.bloom.rgb = bloom / total;
    return output;
}

// Shader_CinematicPost.hlsl의 CameraMotionBlur 패스에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
// 입력의 input.uv 필드를 읽어 계산한다.
PS_OUT PS_CAMERA_MOTION_BLUR(PS_IN input)
{
    PS_OUT output = LoadBase(input);
    float4 depth;
    if (!ReadDepth(input.uv, depth)) return output;
    float4 view = mul(float4(input.uv * float2(2.f, -2.f) + float2(-1.f, 1.f), depth.x, 1.f), g_CameraProjectionInverse);
    if (!all(isfinite(view)) || abs(view.w) < 0.000001f) return output;
    view /= view.w;
    if (view.z <= 0.000001f) return output;
    view.xyz *= depth.y * 1000.f / view.z;
    float4 previousClip = mul(mul(float4(view.xyz, 1.f), g_CameraWorld), g_PreviousViewProjection);
    if (!all(isfinite(previousClip)) || previousClip.w <= 0.000001f) return output;
    float2 previousUv = previousClip.xy / previousClip.w * float2(0.5f, -0.5f) + 0.5f;
    float2 velocityPixels = (input.uv - previousUv) / g_vInverseSceneSize * g_fShutterFraction;
    float lengthPixels = length(velocityPixels);
    if (!isfinite(lengthPixels) || lengthPixels < 0.5f || g_fMaxMotionPixels <= 0.f) return output;
    velocityPixels *= min(1.f, g_fMaxMotionPixels / max(lengthPixels, 0.000001f));
    float3 scene = output.scene.rgb, bloom = output.bloom.rgb;
    float total = 1.f;
    // 현재 깊이의 정지 월드를 이전 카메라로 재투영한다. 오브젝트 자체의 이동 속도는 추정하지 않는다.
    [unroll] for (int index = 1; index <= 12; ++index)
    {
        float fraction = float(index) / 12.f;
        float2 uv = input.uv - velocityPixels * g_vInverseSceneSize * fraction;
        float4 sampleDepth;
        if (Inside(uv) && ReadDepth(uv, sampleDepth) && SameSurfaceDepth(depth.y * 1000.f, sampleDepth.y * 1000.f))
            Accumulate(uv, 1.f - fraction * 0.5f, scene, bloom, total);
    }
    output.scene.rgb = scene / total;
    output.bloom.rgb = bloom / total;
    return output;
}

VertexShader CinematicVS = compile vs_5_0 VS_MAIN();
technique11 DefaultTechnique
{
    pass DepthOfField
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = CinematicVS;
        GeometryShader = NULL;
        PixelShader = compile ps_5_0 PS_DEPTH_OF_FIELD();
    }
    pass CameraMotionBlur
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ZNone, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = CinematicVS;
        GeometryShader = NULL;
        PixelShader = compile ps_5_0 PS_CAMERA_MOTION_BLUR();
    }
}
