
// 셀 정점을 World·View·Projection으로 옮기고 지정한 색을 첫 색상 타깃에 출력하는 디버그 pass다.
#include "Engine_Shader_Defines.hlsli"

float4x4    g_WorldMatrix, g_ViewMatrix, g_ProjMatrix;
float4   g_vColor = 1.f;

// Shader_Cell.hlsl의 VS_MAIN에서 입력으로 받는다.
// 파이프라인에서 주고받는 정점 속성를 묶는다. POSITION 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_IN
{
    float3 vPosition : POSITION;
};

// Shader_Cell.hlsl의 VS_MAIN에서 결과로 반환한다.
// 정점·픽셀 단계가 주고받는 위치와 보간 데이터를 묶는다. SV_POSITION 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_OUT
{
    float4 vPosition : SV_POSITION;    
};

// Shader_Cell.hlsl의 DefaultPass 패스에서 vs_5_0 정점 셰이더 진입점으로 지정한다.
// 본문에서 Out.vPosition 필드에 값을 기록한다.
VS_OUT VS_MAIN(VS_IN In)
{
    VS_OUT Out;
    
    
    matrix      matWV, matWVP;
    
    matWV = mul(g_WorldMatrix, g_ViewMatrix);
    matWVP = mul(matWV, g_ProjMatrix); 
    
    Out.vPosition = mul(vector(In.vPosition, 1.f), matWVP);
  
    return Out;
}



// Shader_Cell.hlsl의 PS_MAIN에서 입력으로 받는다.
// 정점·픽셀 단계가 주고받는 위치와 보간 데이터를 묶는다. SV_POSITION 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_IN
{
    float4 vPosition : SV_POSITION;
  
};

// Shader_Cell.hlsl의 PS_MAIN에서 결과로 반환한다.
// 렌더 타깃의 출력를 묶는다. SV_TARGET0 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_OUT
{
    float4 vColor : SV_TARGET0;
};

/* 픽셀 셰이더 */ 
/* 전달받은 픽셀의 정보를 바탕으로하여 픽셀의 색을 결정한다 */ 

// Shader_Cell.hlsl의 DefaultPass 패스에서 ps_5_0 픽셀 셰이더 진입점으로 지정한다.
// 본문에서 Out.vColor 필드에 값을 기록한다.
PS_OUT PS_MAIN(PS_IN In)
{
    PS_OUT Out;
    
    Out.vColor = g_vColor;  
    
    return Out;    
}

technique11 DefaultTechnique
{
    pass DefaultPass
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = compile vs_5_0 VS_MAIN();
        GeometryShader = NULL;
        PixelShader = compile ps_5_0 PS_MAIN();
    }    
}



