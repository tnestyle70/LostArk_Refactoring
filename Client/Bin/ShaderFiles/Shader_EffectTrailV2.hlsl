#include "Shader_EffectV2_Common.hlsli"

// Shader_EffectTrailV2.hlsl의 VS_MAIN에서 입력으로 받는다.
// 파이프라인에서 주고받는 정점 속성를 묶는다. POSITION, TEXCOORD0, COLOR0 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_IN
{
	float3 vPosition : POSITION;
	float2 vTexcoord : TEXCOORD0;
	float4 vColor : COLOR0;
	float4 vDynamicParameter : TEXCOORD1;
};

// 본문에서 output.vPosition, output.vTexcoord 필드에 값을 기록한다.
PS_EFFECT_IN VS_MAIN(VS_IN input)
{
	PS_EFFECT_IN output;
	const float4 worldPosition = float4(input.vPosition, 1.f);
	output.vPosition = mul(mul(worldPosition, g_ViewMatrix), g_ProjMatrix);
	output.vProjPos = output.vPosition;
	output.vTexcoord = input.vTexcoord;
	output.vWorldNormal = float3(0.f, 0.f, 0.f);
	output.vWorldPosition = worldPosition.xyz;
	output.vInstanceColor = input.vColor;
	return output;
}

EFFECT_V2_PROGRAMS(VS_MAIN)

technique11 DefaultTechnique
{
	EFFECT_V2_PASSES(VS_MAIN)
}
