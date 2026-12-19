#include "Engine_Shader_Defines.hlsli"

float4x4 g_WorldMatrix;
float4x4 g_ViewMatrix;
float4x4 g_ProjMatrix;
texture2D g_CoverageTexture;
float4 g_TintLinear;

sampler CoverageSampler = sampler_state
{
    Filter = MIN_MAG_MIP_LINEAR;
    AddressU = CLAMP;
    AddressV = CLAMP;
};

// Shader_VtxSkillGroundTargetPreview.hlsl의 VS_MAIN에서 입력으로 받는다.
// 파이프라인에서 주고받는 정점 속성를 묶는다. POSITION, TEXCOORD0 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_IN
{
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
};

// Shader_VtxSkillGroundTargetPreview.hlsl의 PS_MAIN에서 입력으로 받는다.
// Shader_VtxSkillGroundTargetPreview.hlsl의 VS_MAIN에서 결과로 반환한다.
// 정점·픽셀 단계가 주고받는 위치와 보간 데이터를 묶는다. SV_POSITION, TEXCOORD0 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_OUT
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
};

// Shader_VtxSkillGroundTargetPreview.hlsl의 AlphaTwoSidedDepthRead 패스에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
// 입력의 input.position, input.uv 필드를 읽어 계산한다.
VS_OUT VS_MAIN(VS_IN input)
{
    VS_OUT output;
    output.position = mul(float4(input.position, 1.f),
        mul(mul(g_WorldMatrix, g_ViewMatrix), g_ProjMatrix));
    output.uv = input.uv;
    return output;
}

// Shader_VtxSkillGroundTargetPreview.hlsl의 AlphaTwoSidedDepthRead 패스에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
// 이 단계는 g_CoverageTexture 텍스처에서 값을 읽는다.
SCENE_COLOR_BLOOM_OUT PS_MAIN(VS_OUT input)
{
    // These source DDS files are grayscale masks. R is explicit coverage;
    // base.a and RGB never silently decide visibility or hue.
    const float coverage = saturate(
        g_CoverageTexture.Sample(CoverageSampler, input.uv).r);
    clip(coverage - (1.f / 255.f));
    // BS_AlphaBlend is straight alpha. Coverage belongs only in alpha here;
    // multiplying RGB too would apply the grayscale mask twice at soft edges.
    return Write_SceneColorAndBloom(float4(g_TintLinear.rgb, g_TintLinear.a * coverage));
}

technique11 DefaultTechnique
{
    pass AlphaTwoSidedDepthRead
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = compile vs_5_0 VS_MAIN();
        GeometryShader = NULL;
        PixelShader = compile ps_5_0 PS_MAIN();
    }
}
