#include "Shader_EffectCommon.hlsli"
#include "Shader_Artist31470RuntimeMaterial.hlsli"
#include "Shader_EffectUe3MaterialFamilies.hlsli"

float4x4 g_WorldMatrix;
float4x4 g_ViewMatrix;
float4x4 g_ProjMatrix;

// Shader_VtxEffectRectPreview.hlsl의 VS_MAIN에서 입력으로 받는다.
// 파이프라인에서 주고받는 정점 속성를 묶는다. POSITION, TEXCOORD0 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_IN
{
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
};

// Shader_VtxEffectRectPreview.hlsl의 PS_MAIN에서 입력으로 받는다.
// Shader_VtxEffectRectPreview.hlsl의 VS_MAIN에서 결과로 반환한다.
// 정점·픽셀 단계가 주고받는 위치와 보간 데이터를 묶는다. SV_POSITION, TEXCOORD0, TEXCOORD1 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_OUT
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float2 rawCarrierUV : TEXCOORD1;
};

// Shader_VtxEffectRectPreview.hlsl의 셰이더 컴파일 선언에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
// 입력의 input.position, input.uv 필드를 읽어 계산한다.
VS_OUT VS_MAIN(VS_IN input)
{
    VS_OUT output;
    output.position = mul(
        float4(input.position, 1.f),
        mul(mul(g_WorldMatrix, g_ViewMatrix), g_ProjMatrix));
    output.uv = input.uv * g_UVScale + g_UVOffset;
    output.rawCarrierUV = input.uv;
    return output;
}

// 호출 위치 · Shader_VtxEffectRectPreview.hlsl의 PS_MAIN
// 입력의 input.uv, input.rawCarrierUV 필드를 읽어 계산한다.
EFFECT_PS_OUT PS_MATERIAL(VS_OUT input)
{
    if (0u != g_RuntimeMaterialV2Enabled)
    {
        if (g_RuntimeMaterialV2Opcode ==
            RUNTIME_MATERIAL_V2_PROJECT_BASE_COVERAGE_EMISSIVE_DISSOLVE_RECT)
        {
            return Shade_EffectProjectBaseCoverageEmissiveDissolveRect(input.uv);
        }
        clip(-1.f);
        return (EFFECT_PS_OUT)0;
    }
    EFFECT_PS_OUT output = Shade_Effect(
        input.uv,
        float3(1.f, 1.f, 1.f),
        float4(1.f, 1.f, 1.f, 1.f));
    return Apply_GenericLinearReveal(output, input.rawCarrierUV);
}

// Shader_VtxEffectRectPreview.hlsl의 셰이더 컴파일 선언에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
EFFECT_PS_OUT PS_MAIN(VS_OUT input)
{
    g_EffectSceneReadMode = 0u;
    g_EffectSceneSampleUsed = false;
    EFFECT_PS_OUT output = PS_MATERIAL(input);
    if (!g_EffectSceneSampleUsed)
        return Write_EffectBloom(output);
    g_EffectSceneReadMode = 1u;
    const EFFECT_PS_OUT transported = PS_MATERIAL(input);
    g_EffectSceneReadMode = 2u;
    const EFFECT_PS_OUT emission = PS_MATERIAL(input);
    g_EffectSceneReadMode = 0u;
    output.BloomContribution = float4(transported.SceneColor.rgb - emission.SceneColor.rgb +
        Write_SceneBloom(emission.SceneColor).rgb, output.SceneColor.a);
    return output;
}

// Identical entry/profile/arguments compile once; pass states and indices stay unchanged.
VertexShader EffectRectPreviewVS = compile vs_5_0 VS_MAIN();
PixelShader EffectRectPreviewPS = compile ps_5_0 PS_MAIN();

technique11 DefaultTechnique
{
    pass OpaqueBackDepthWrite
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_EffectOpaque, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectRectPreviewVS;
        GeometryShader = NULL;
        PixelShader = EffectRectPreviewPS;
    }
    pass AlphaTwoSidedDepthRead
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_EffectAlpha, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectRectPreviewVS;
        GeometryShader = NULL;
        PixelShader = EffectRectPreviewPS;
    }
    pass AdditiveTwoSidedDepthRead
    {
        SetRasterizerState(RS_Cull_None);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_EffectAdditive, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectRectPreviewVS;
        GeometryShader = NULL;
        PixelShader = EffectRectPreviewPS;
    }
    pass AlphaOneSidedDepthRead
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_EffectAlpha, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectRectPreviewVS;
        GeometryShader = NULL;
        PixelShader = EffectRectPreviewPS;
    }
    pass AdditiveOneSidedDepthRead
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_ReadOnly, 0);
        SetBlendState(BS_EffectAdditive, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = EffectRectPreviewVS;
        GeometryShader = NULL;
        PixelShader = EffectRectPreviewPS;
    }
}
