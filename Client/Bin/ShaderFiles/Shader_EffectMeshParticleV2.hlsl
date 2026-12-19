#include "Shader_EffectV2_Common.hlsli"

// Shader_EffectMeshParticleV2.hlsl의 VS_MAIN에서 입력으로 받는다.
// 파이프라인에서 주고받는 정점 속성를 묶는다. POSITION, NORMAL, TANGENT 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_IN
{
	float3 vPosition : POSITION;
	float3 vNormal : NORMAL;
	float3 vTangent : TANGENT;
	float3 vBinormal : BINORMAL;
	float2 vTexcoord : TEXCOORD0;
	float4 vRight : WORLD0;
	float4 vUp : WORLD1;
	float4 vLook : WORLD2;
	float4 vTranslation : WORLD3;
	float4 vColor : COLOR0;
	float4 vDynamicParameter : DYNAMIC0;
	float4 vUVTransform : UVTRANSFORM0;
	float4 vUVTransformNext : UVTRANSFORM1;
	float2 vParticleData : PARTICLEDATA0;
};

// 본문에서 output.vPosition, output.vTexcoord 필드에 값을 기록한다.
PS_EFFECT_IN VS_MAIN(VS_IN input)
{
	PS_EFFECT_IN output;
	const float4x4 instanceWorld = float4x4(
		input.vRight, input.vUp, input.vLook, input.vTranslation);
	const float4 worldPosition = mul(float4(input.vPosition, 1.f), instanceWorld);
	output.vPosition = mul(mul(worldPosition, g_ViewMatrix), g_ProjMatrix);
	output.vProjPos = output.vPosition;
	output.vTexcoord = input.vTexcoord * input.vUVTransform.xy + input.vUVTransform.zw;
	output.vWorldNormal = normalize(mul(input.vNormal, (float3x3)instanceWorld));
	output.vWorldPosition = worldPosition.xyz;
	output.vInstanceColor = input.vColor;
	return output;
}

EFFECT_V2_PROGRAMS(VS_MAIN)

technique11 DefaultTechnique
{
	EFFECT_V2_PASSES(VS_MAIN)
}
