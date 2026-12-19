
#include "Engine_Shader_Defines.hlsli"

float4x4    g_WorldMatrix, g_ViewMatrix, g_ProjMatrix;
texture2D   g_Texture;
texture2D g_DepthTexture;


float4 g_TintColor = float4(1.f, 1.f, 1.f, 1.f);
bool g_FlipX = false;

float g_FillRatio = 1.f;

float g_ArcRatio = 1.f;

float2 g_UVOffset = float2(0.f, 0.f);
float2 g_UVScale = float2(1.f, 1.f);

float g_UVRotation = 0.f;
float g_UVAspect = 1.f;

sampler UISampler = sampler_state
{
    Filter = MIN_MAG_MIP_LINEAR;
    AddressU = CLAMP;
    AddressV = CLAMP;
};

// VTXTEX 입력 레이아웃의 로컬 위치(POSITION)와 이미지 좌표(TEXCOORD0)를 받아 VS_MAIN에 넘긴다.
struct VS_IN
{
    float3 vPosition : POSITION;
    float2 vTexcoord : TEXCOORD0;
};

// VS_MAIN이 클립 위치와 UV를 기록한다. vProjPos에는 투영 직후 값을 보존해 소프트 이펙트가 픽셀 단계에서 깊이 텍스처의 좌표를 복원할 수 있게 한다.
struct VS_OUT
{
    float4 vPosition : SV_POSITION;
    float2 vTexcoord : TEXCOORD0;
    float4 vWordlPos : TEXCOORD1;
    float4 vProjPos : TEXCOORD2;
};

// DefaultTechnique의 네 패스가 TextureVS로 사용한다. In.vPosition을 월드·뷰·투영 순서로 변환하고 이미지 UV를 픽셀 단계로 전달한다.
VS_OUT VS_MAIN(VS_IN In)
{
    VS_OUT Out;
    
    
    matrix      matWV, matWVP;
    
    matWV = mul(g_WorldMatrix, g_ViewMatrix);
    matWVP = mul(matWV, g_ProjMatrix); 
    
    Out.vPosition = mul(vector(In.vPosition, 1.f), matWVP);
    Out.vTexcoord = In.vTexcoord;
    Out.vWordlPos = mul(vector(In.vPosition, 1.f), g_WorldMatrix);
    Out.vProjPos = Out.vPosition;
    
    return Out;
}

// 래스터라이저가 정점 출력을 보간해 PS_MAIN 계열에 전달한다. UI는 vTexcoord를 읽고, 소프트 이펙트는 vProjPos로 화면 깊이도 샘플링한다.
struct PS_IN
{
    float4 vPosition : SV_POSITION;
    float2 vTexcoord : TEXCOORD0;
    float4 vWordlPos : TEXCOORD1;
    float4 vProjPos : TEXCOORD2;
};

// 각 픽셀 함수가 vColor를 SV_TARGET0에, 같은 색에서 구한 블룸 기여분을 SV_TARGET2에 기록한다.
struct PS_OUT
{
    float4 vColor : SV_TARGET0;
    float4 vBloomContribution : SV_TARGET2;
};

// DefaultPass에서 In.vTexcoord로 원본 텍스처를 읽고 그 색과 블룸 기여분을 출력한다.
PS_OUT PS_MAIN(PS_IN In)
{
    PS_OUT Out;

    Out.vColor = g_Texture.Sample(UISampler, In.vTexcoord);

    Out.vBloomContribution = Write_SceneBloom(Out.vColor);
    return Out;
}

// UIBlend와 UIBlendAdditive에서 사용한다. 채움 비율과 각도로 픽셀을 자른 뒤, UV 창의 회전·크기를 적용한 색에 g_TintColor를 곱한다.
PS_OUT PS_MAIN_UI(PS_IN In)
{
    PS_OUT Out;

    float2 vTexcoord = In.vTexcoord;
    if (g_FlipX)
        vTexcoord.x = 1.f - vTexcoord.x;

    // 채움 비율은 스프라이트 한 칸의 폭을 기준으로 한다. 아틀라스 좌표로 옮기기 전에 자른다.
    clip(g_FillRatio - vTexcoord.x);

    if (g_ArcRatio < 1.f)
    {
        float2 vFromCenter = vTexcoord - float2(0.5f, 0.5f);
        float fAngle = atan2(vFromCenter.x, -vFromCenter.y);
        if (fAngle < 0.f)
            fAngle += 6.28318530f;
        clip(g_ArcRatio * 6.28318530f - fAngle);
    }

    // 회전이 없으면 아래 계산은 offset + UV * scale과 같다.
    // 회전할 때는 선택한 칸의 중심을 원점으로 옮기고 종횡비까지 반영한다.
    float2 vWindowCenter = g_UVOffset + g_UVScale * 0.5f;
    float2 vFromCenter = (vTexcoord - 0.5f) * g_UVScale;
    if (0.f != g_UVRotation)
    {
        vFromCenter.x *= g_UVAspect;
        float fSin, fCos;
        sincos(g_UVRotation, fSin, fCos);
        vFromCenter = float2(fCos * vFromCenter.x - fSin * vFromCenter.y,
            fSin * vFromCenter.x + fCos * vFromCenter.y);
        vFromCenter.x /= g_UVAspect;
    }
    float2 vSampleTexcoord = vWindowCenter + vFromCenter;
    if (any(vSampleTexcoord < 0.f) || any(vSampleTexcoord > 1.f))
        discard;

    // CUI_Sprite의 패스 2와 3이 함께 쓰는 식이다. 목적지 색과 합치는 방법은 각 패스의 BlendState가 정한다.
    Out.vColor = g_Texture.Sample(UISampler, vSampleTexcoord) * g_TintColor;

    Out.vBloomContribution = Write_SceneBloom(Out.vColor);
    return Out;
}

// Effect 패스에서 투영 좌표를 화면 UV로 바꿔 장면 깊이를 읽는다. 표면과의 깊이 차가 작아질수록 텍스처 알파를 낮춰 경계를 흐리게 한다.
PS_OUT PS_MAIN_SOFTEFFECT(PS_IN In)
{
    PS_OUT Out;
    
    Out.vColor = g_Texture.Sample(LinearSampler, In.vTexcoord);  
    
    
    float2 vTexcoord;
    
    vTexcoord.x = (In.vProjPos.x / In.vProjPos.w) * 0.5f + 0.5f;
    vTexcoord.y = (In.vProjPos.y / In.vProjPos.w) * -0.5f + 0.5f;
    
    vector      vDepthDesc = g_DepthTexture.Sample(LinearSampler, vTexcoord);
    
    float       fOldZ = vDepthDesc.y * 1000.f;
    
    Out.vColor.a = Out.vColor.a * saturate(fOldZ - In.vProjPos.w);
    
    Out.vBloomContribution = Write_SceneBloom(Out.vColor);
    return Out;
}

VertexShader TextureVS = compile vs_5_0 VS_MAIN();
PixelShader TextureUiPS = compile ps_5_0 PS_MAIN_UI();

technique11 DefaultTechnique
{
    pass DefaultPass
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Default, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = TextureVS;
        GeometryShader = NULL;
        PixelShader = compile ps_5_0 PS_MAIN();
    }    

    pass Effect
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = TextureVS;
        GeometryShader = NULL;
        PixelShader = compile ps_5_0 PS_MAIN_SOFTEFFECT();
    }

    pass UIBlend
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_AlphaBlend, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = TextureVS;
        GeometryShader = NULL;
        PixelShader = TextureUiPS;
    }

    pass UIBlendAdditive
    {
        SetRasterizerState(RS_Default);
        SetDepthStencilState(DSS_Default, 0);
        SetBlendState(BS_Additive, float4(0.f, 0.f, 0.f, 0.f), 0xffffffff);
        VertexShader = TextureVS;
        GeometryShader = NULL;
        PixelShader = TextureUiPS;
    }
}



