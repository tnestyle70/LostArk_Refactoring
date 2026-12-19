#ifndef SOURCE_CHARACTER_PROGRAM_GROUP
#define SOURCE_CHARACTER_PROGRAM_GROUP 0
#endif

#include "Engine_Shader_Defines.hlsli"
#include "Shader_SourceStoneSurface.hlsli"
#include "Shader_SourceFoliageSurface.hlsli"

// Engine 소유 deferred/light/postprocess FX 정본이다. Client의 동명 HLSL은 SDK 배포 복사본이다.
// 표면 PS가 기록한 G-buffer를 읽고 조명 RT를 합산한 뒤 HDR→표시색으로 변환한다.
// 아래 technique의 pass 번호는 CRenderer와 CLight의 계약이므로 함수 정리와 별개로 순서를 보존한다.
float4x4    g_WorldMatrix, g_ViewMatrix, g_ProjMatrix;
float4x4    g_CameraViewMatrix, g_CameraProjMatrix;
float4x4    g_ViewMatrixInverse, g_ProjMatrixInverse;
float4x4    g_LightViewMatrix, g_LightProjMatrix;
texture2D   g_Texture;
texture2D   g_DiffuseTexture, g_ShadeTexture;
texture2D   g_DepthTexture;

uint g_iPortraitCapture = 0u;

texture2D   g_SpecularTexture;
texture2D   g_MaterialSpecularTexture;
texture2D   g_GeometricNormalTexture;
Texture2D g_CharacterSurfaceTexture;
Texture2D g_CharacterGeometryTexture;

float4x4 g_SourceCharacterViewMatrix, g_SourceCharacterProjMatrix;

uint g_ApplyStaticShadow = 0u;
uint g_LightReceiver = 0u; // 수신 범위: ALL=0, SOURCE_CHARACTER=1, UNBAKED=2.

#define SOURCE_CHARACTER_LIGHT_PASS
#include "Shader_SourceCharacterMaterial.hlsli"

uint g_MaterialDebugView = 0;
float4 g_MapPBRContributionScale = float4(1.f, 1.f, 1.f, 1.f);
// 선택적 project cube-diffuse 입력이다. Client MapMaterialSurface의 native g_SourcePBRPackedSH와 별도다.
// CRenderer::Render_Combined는 sourcePBRIndirect가 켜진 경우 이 intensity를 0으로 두어 두 경로를 겹치지 않는다.
float4 g_CubeDiffuseSH[7];
float g_CubeDiffuseIntensity = 0.f;
float4 g_CubeDiffuseColor = float4(1.f, 1.f, 1.f, 0.f);
float4 g_CubeDiffuseRotation = float4(0.f, 1.f, 1.f, 0.f);

texture2D   g_EmissiveTexture;
texture2D   g_LightDepthTexture;
texture2D   g_StaticLightDepthTexture;
texture2D   g_SceneHDRTexture;
texture2D   g_PostProcessTexture;
texture2D   g_PresentationOverlayTexture;
texture2D   g_BloomTexture;
texture2D   g_SceneBloomTexture;
texture2D   g_PostBloomTexture;
texture2D   g_DistortionTexture;

texture2D   g_SSAOTexture;
float2      g_vSSAOTexelSize;
uint        g_iSSAOEnabled = 0u;
uint        g_iSSAOSampleCount = 12u;
uint        g_iHorizonAOEnabled = 0u;
float       g_fSSAORadius;
float       g_fSSAOBias;
float       g_fSSAOIntensity;
float       g_fSSAOPower;
float       g_fSSAODistanceFade;

uint        g_iApplyDirectionalShadow = 0u;
float2      g_vShadowTexelSize;
float       g_fShadowDepthBias;
float       g_fShadowNormalBias;
float       g_fShadowStrength;
uint        g_iShadowPCFFilterRadius = 1u;
float       g_fDynamicBakedShadowStrength = 0.f;
uint        g_iDynamicBakedShadowEnabled = 0u;
float2      g_vBloomTexelSize;
float2      g_vInverseSceneSize;
uint        g_iBloomEnabled;
float       g_fBloomThreshold;
float       g_fBloomSoftKnee;
float       g_fBloomScatter;
float       g_fToneMapExposure;
float       g_fToneMapWhitePoint;
float       g_fToneMapGamma;
float4      g_vSceneBloomTint = float4(1.f, 1.f, 1.f, 1.f);
float       g_fSceneDesaturation = 0.f;
// 색각 접근성 필터: 0=끔, 1=protan, 2=deutan, 3=tritan. 보정 강도는 0..1이다.
int         g_iColorFilterType = 0;
float       g_fColorFilterStrength = 0.f;
int         g_iSourcePostProcessEnabled = 0;
float4      g_vSourceToneCurve = float4(.22f, 1.0275f, .255447f, 1.f);
float       g_fSourceToneToe = 1.f;
Texture2D   g_SourceGradingLut;
Texture2D   g_SourceLutInputs[4];
float4      g_vSourceLutWeights;
float       g_fSourceNeutralLutWeight = 1.f;
float4      g_vSourceGradingParameters[7];
SamplerState SourceGradingSampler
{
    Filter = MIN_MAG_MIP_LINEAR;
    AddressU = Clamp;
    AddressV = Clamp;
};
uint        g_iFXAAEnabled;
float       g_fFXAASubpixel;
float       g_fFXAAEdgeThreshold;
float       g_fFXAAEdgeThresholdMin;
float       g_fPresentationTime;
float       g_fPresentationIntensity;
float       g_fPresentationSecondaryIntensity;
float       g_fPresentationFrequency;
uint        g_iPresentationSeed;
float4      g_vPresentationTint;
float2      g_vPresentationOverlayPosition;
float2      g_vPresentationOverlayScale;
float       g_fPresentationOverlayRotationDegrees;
float       g_fPresentationOverlayAngularVelocityDegreesPerSecond;
float2      g_vPresentationOverlayUvDriftPerSecond;
float4      g_vPresentationOverlayTint;
float       g_fPresentationOverlayAlpha;
uint        g_iPresentationOverlayCoverageChannel;
uint        g_iPresentationOverlayFilter;
uint        g_iPresentationOverlayAddress;

/* 후처리 빛이 화면 한쪽 경계를 넘어 반대쪽으로 wrap되지 않게 한다. */
sampler PostProcessSampler = sampler_state
{
    Filter = MIN_MAG_MIP_LINEAR;
    AddressU = CLAMP;
    AddressV = CLAMP;
    AddressW = CLAMP;
};

sampler PresentationOverlayPointClampSampler = sampler_state
{
    Filter = MIN_MAG_MIP_POINT;
    AddressU = CLAMP;
    AddressV = CLAMP;
    AddressW = CLAMP;
};

sampler PresentationOverlayPointWrapSampler = sampler_state
{
    Filter = MIN_MAG_MIP_POINT;
    AddressU = WRAP;
    AddressV = WRAP;
    AddressW = WRAP;
};

sampler PresentationOverlayLinearClampSampler = sampler_state
{
    Filter = MIN_MAG_MIP_LINEAR;
    AddressU = CLAMP;
    AddressV = CLAMP;
    AddressW = CLAMP;
};

sampler PresentationOverlayLinearWrapSampler = sampler_state
{
    Filter = MIN_MAG_MIP_LINEAR;
    AddressU = WRAP;
    AddressV = WRAP;
    AddressW = WRAP;
};

sampler ShadowSampler = sampler_state
{
    Filter = MIN_MAG_MIP_POINT;
    AddressU = BORDER;
    AddressV = BORDER;
    AddressW = BORDER;
    BorderColor = float4(1.f, 1.f, 1.f, 1.f);
};

vector      g_vCamPosition;

/* 높이 안개. Combine이 이미 depth target을 읽으므로 화면 공간의 한 항으로 지형·건물·캐릭터를 함께 처리한다. */
#include "Shader_SceneHeightFog.hlsli"


vector      g_vLightDir;
vector      g_vLightPos;
float       g_fLightRange;
float       g_fLightFalloffExponent;
float       g_fSpotInnerCos = 1.f;
float       g_fSpotOuterCos = 1.f;
vector      g_vLightDiffuse;
vector      g_vLightAmbient;
float4      g_vSourceCharacterAmbient = 0.f;
vector      g_vLightSpecular;

// 한 광원의 방향/위치·RGB·감쇠·수신 정책을 담은 GPU 입력이다.
// 기존 단일 draw는 LegacyLightInput을, instanced draw는 offset+instanceId의 행을 같은 함수에 넘긴다.
// LegacyLightInput.hlsli의 LegacyLightInput에서 결과로 반환한다.
// Resolve_LocalLight.hlsli의 Resolve_LocalLight에서 입력으로 받는다.
struct DEFERRED_LIGHT_INPUT
{
    float4 direction;
    float4 position;
    float4 diffuse;
    float4 ambient;
    float4 specular;
    float4 attenuation; // 범위, 감쇠 지수, spot 내부/외부 각도의 cosine.
    uint4 flags; // 수신 범위, static-shadow 채널, 방향광 shadow 사용, source local 경계 사용.
    float4 sourceCharacterAmbient;
};

cbuffer DeferredLightInstances
{
    DEFERRED_LIGHT_INPUT g_LightInstances[400];
};
uint g_LightInstanceOffset = 0u;

// 기존 개별 uniform을 공통 광원 행으로 모은다. source local bounds flag는 이 경로에서 0이다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/LegacyLightInput.hlsli"
#endif

vector      g_vMtrlAmbient = 1.f;

texture2D   g_NormalTexture;

// VS_MAIN.hlsli의 VS_MAIN에서 입력으로 받는다.
// 파이프라인에서 주고받는 정점 속성를 묶는다. POSITION, TEXCOORD0 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_IN
{
    float3 vPosition : POSITION;
    float2 vTexcoord : TEXCOORD0;
};

// VS_MAIN.hlsli의 VS_MAIN에서 결과로 반환한다.
// 정점·픽셀 단계가 주고받는 위치와 보간 데이터를 묶는다. SV_POSITION, TEXCOORD0 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_OUT
{
    float4 vPosition : SV_POSITION;
    float2 vTexcoord : TEXCOORD0;
};

// 전면 quad 정점을 행벡터로 World→View→Projection 순서로 옮긴다.
// 이 draw용 행렬과 장면의 g_CameraView/Proj, source-character View/Proj를 혼동하지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4 || RENDER_PASS_LEAF == 5 || RENDER_PASS_LEAF == 6 || RENDER_PASS_LEAF == 7)
#include "Shader_Deferred/VS_MAIN.hlsli"
#endif



// PS_MAIN_SPOT.hlsli의 PS_MAIN_SPOT에서 입력으로 받는다.
// LightPixelInput.hlsli의 LightPixelInput에서 결과로 반환한다.
// 정점·픽셀 단계가 주고받는 위치와 보간 데이터를 묶는다. SV_POSITION, TEXCOORD0 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_IN
{
    float4 vPosition : SV_POSITION;
    float2 vTexcoord : TEXCOORD0;
};

// PS_MAIN_DEBUG.hlsli의 PS_MAIN_DEBUG에서 결과로 반환한다.
// 렌더 타깃의 출력를 묶는다. SV_TARGET0, SV_TARGET2 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_OUT_BACKBUFFER
{
    float4 vBackBuffer : SV_TARGET0;
    float4 vBloomContribution : SV_TARGET2;
};

// PS_MAIN_SPOT.hlsli의 PS_MAIN_SPOT에서 결과로 반환한다.
// 렌더 타깃의 출력를 묶는다. SV_TARGET0, SV_TARGET1 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_OUT_LIGHT
{
    float4 vShade : SV_TARGET0;
    float4 vSpecular : SV_TARGET1;
};

// SSAO가 꺼져 있으면 1을 반환해 기존 빛을 유지한다. texture AO와 재질 ORM의 AO는 서로 다른 입력이다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/Resolve_AmbientOcclusion.hlsli"
#endif

// world 위치에 normal bias를 더한 뒤 광원 clip/UV로 투영하여 저장 깊이와 비교한다.
// PCF는 반경 0/1/2의 1/9/25개 비교를 평균하며 그림자 맵 밖·광원 뒤는 1로 남긴다.
// BRDF의 미세 표면 masking/visibility와 장면 shadow map의 가림을 구분한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Resolve_DirectionalShadow.hlsli"
#endif

/* 픽셀 셰이더 */
/* 전달받은 픽셀의 정보를 바탕으로하여 픽셀의 색을 결정한다 */

// 선택한 RT를 그대로 보여주는 진단 pass다. 아래 실제 재질 조명이나 tone mapping을 거치지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/PS_MAIN_DEBUG.hlsli"
#endif

// marker1만 RGB 재질 반사값을 사용하고 나머지는 기존 scalar mask를 세 채널에 복제한다.
// 앞 물체가 다른 marker를 썼을 때 뒤 바닥의 RT5 잔여값을 읽지 않는 경계다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Load_MaterialSpecular.hlsli"
#endif

// 복원된 바닥 재질은 RGB 반사값을 소유한다. 맵 광원은 입사 radiance를
// diffuse로 전달하고 별도 legacy Phong 조절값은 0으로 둔다.
// marker 0/2는 저작값 0을 포함해 그 legacy 조절값을 그대로 사용한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Resolve_MaterialSpecularLight.hlsli"
#endif

// PickPos.W 가수의 11bit×2를 octahedral 법선으로 복원한다. marker가 맞는 호출자만 이 의미로 읽어야 한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/Decode_MapPBRGeometricNormal.hlsli"
#endif

// MapPBR 직접광의 계산식이다. N=normal map을 적용한 world 법선, Ng=기하 법선, V=표면→시점, L=표면→광원이다.
// BRDF는 입사 방향의 빛이 시점 방향으로 얼마나 반사되는지 연결한다. 여기서는 광색·감쇠·shadow를 곱하기 전의 두 기여를 반환한다.
// D(미세 법선 분포)·F(각도에 따른 반사)·visibility(미세 표면 가림)의 역할로 읽되 원본 보정식을 일반 교과서 식으로 바꾸지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Evaluate_MapSourcePBRDirect.hlsli"
#endif

// marker3의 normal.a=r, material.rgb=F0, material.a=metallic, depth.z=재질 AO를 읽는다.
// 직접광의 diffuse/specular를 각각 RT0/RT1에 누적하며, component lightmap이 있으면 중복 project ambient를 제외한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Resolve_MapPBRLight.hlsli"
#endif

// 복원된 바닥 MIC의 지수 30/100은 Phong이 아닌 native Blinn 지수다.
// marker1 payload를 HDR scale용 RT5 ABI와 구분해 유지한다.
// marker1 복원 바닥은 L+V의 half vector와 normal 내적에 Blinn 지수를 적용한다. legacy 반사벡터 Phong과 입력이 다르다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Evaluate_RecoveredFloorSpecularLobe.hlsli"
#endif

// non-PBR family별 Blinn/RGB cap/rim 정책을 선택한다. material.a는 이 경로에서 metallic이 아니라 HDR albedo 복원 scale이다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Resolve_MapSourceSpecularLight.hlsli"
#endif

// 잎/풀 전용 transmission·직접광 helper를 사용한다. 같은 G-buffer 채널도 marker9/10의 의미로 읽는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Resolve_MapSourceFoliageLight.hlsli"
#endif

// stone의 base normal과 길이를 보존한 mixed normal을 전용 helper에 넘긴다.
// 이미 albedo가 들어간 radiance는 Specular RT로 전달해 Combine의 albedo 곱을 피한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Resolve_MapSourceStoneLight.hlsli"
#endif

// marker5와 정확한 material row가 일치하는 pixel만 native 입력으로 복원한다.
// T/B/N·UV·vertex 채널·시점·광원을 조합하고 native 출력은 색이 포함된 결과이므로 Specular RT에 넣는다.
// shader가 discarded로 돌려주면 0 기여이며 현재 미연결 native 장면 입력을 보완하는 ambient는 별도 adapter 항이다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Resolve_SourceCharacterLight.hlsli"
#endif

// 원본 정적 광원은 RNM이 없는 움직이는 배경에도 빛을 준다.
// packed baked flag는 복원된 map family의 값이며 legacy pixel이나
// marker5 native row의 flag가 아니다. native row는 해당 재질 조명 pass에서 검사한다.
// 수신 범위와 baked flag로 이 광원을 이미 lightmap에 포함한 표면을 제외한다.
// marker5의 native row와 일반 map의 packed flag를 같은 bit 의미로 무조건 읽지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Reject_LightReceiver.hlsli"
#endif

// 방향광의 공통 진입이다. 먼저 수신/row를 거른 뒤 world 위치·shadow를 준비하고 marker별 조명식으로 분기한다.
// 입력 light.direction은 빛이 진행하는 방향이므로 표면→광원 L에는 부호를 반대로 넘긴다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Resolve_DirectionalLight.hlsli"
#endif

// 범위까지 선형으로 줄어드는 비율을 지정 지수로 거듭제곱한다. 물리적인 1/d² 감쇠식은 아니다.
// range의 유한성과 양수만 여기서 확인하며 falloff exponent의 계약은 CPU 입력 검증에 의존한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Resolve_PointLightAttenuation.hlsli"
#endif

// point/spot 공통 경로다. 위치→광원 방향과 거리 감쇠를 만든 뒤 spot이면 원뿔 cosine 가중치를 제곱해 곱한다.
// 기여가 정확히 0이면 표면별 계산 전에 반환한다. local shadow는 선택된 static channel을 사용한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/Resolve_LocalLight.hlsli"
#endif



#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_MAIN_DIRECTIONAL.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_MAIN_POINT.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_MAIN_SPOT.hlsli"
#endif

// depth의 NDC 또는 정규화 view-depth가 끝값에 가까우면 AO의 배경으로 분류한다. 모든 게임 오브젝트의 존재 판정은 아니다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
#include "Shader_Deferred/Is_SSAOBackground.hlsli"
#endif

// AO에 쓸 world normal을 얻는다. stone marker7은 별도 mixed normal을 쓰고 일반 normal의 퇴화 길이는 +Z로 대체한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
#include "Shader_Deferred/Decode_SSAONormal.hlsli"
#endif

// world normal을 위치 이동이 없는 w=0 방향으로 camera view 공간에 옮긴다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
#include "Shader_Deferred/Decode_SSAOViewNormal.hlsli"
#endif

// 화면 UV와 저장 깊이로 view 위치를 복원한다. AO 반경/거리 비교가 같은 view 공간에서 이루어져야 한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
#include "Shader_Deferred/Reconstruct_SSAOViewPosition.hlsli"
#endif

// pixel 위치를 고정된 의사난수 각도로 바꿔 AO 표본 방향을 흩는다. 프레임별 RNG 상태나 temporal history는 없다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
#include "Shader_Deferred/SSAO_Hash.hlsli"
#endif

// 화면 깊이에서 4/8/12개의 주변 표본을 복원하고 중심 법선의 앞쪽을 가리는 정도를 가중 평균한다.
// 화면 밖·배경·반경 밖 표본은 제외하고, 멀어질수록 AO=1로 되돌린다. 화면 밖 geometry는 알 수 없다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
#include "Shader_Deferred/Evaluate_SSAORaw.hlsli"
#endif

// 기존 AO 경로 안에서 horizon을 탐색한다. 방위각마다 새로 가려진 고도만
// 거리 감쇠와 함께 적분하며 temporal 누적이나 보이지 않는 geometry는 사용하지 않는다.
// horizon/tangent 원리에 따른 구현이며 NVIDIA HBAO+ 구현과 같다는 뜻은 아니다.
// UV를 실제 point depth texel 중심에 맞추고 유효 view 위치를 구한다.
// false여도 inout UV가 snap됐거나 out position이 계산된 상태일 수 있어 출력 보존 함수로 취급하지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
#include "Shader_Deferred/HorizonAOPosition.hlsli"
#endif

// 방향당 4개 거리 표본에서 새로 높아진 horizon만 누적한다. 입력/깊이 실패는 AO=1로 열어 둔다.
// 현재 표본의 실제 방향에서 tangent를 계산해 기울어진 평면의 자체 차폐를 줄이며 temporal 누적은 없다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
#include "Shader_Deferred/Evaluate_HorizonAO.hlsli"
#endif

// uniform 선택으로 펼친 커널의 표본 수를 정확히 4/8/12개로 고른다.
// 12개 경로는 기존 표본 수식과 누적 순서를 유지한다.
// 선택한 Horizon 경로를 우선하고, 일반 SSAO는 고정 표본 수의 커널을 호출한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
#include "Shader_Deferred/PS_MAIN_SSAO_RAW.hlsli"
#endif

// 5×5 주변 AO를 공간 거리·view 깊이 차이·법선 유사도 세 가중치로 평균한다.
// 경계 넘어 번짐을 줄이는 bilateral blur이며 유효 가중치가 없으면 중심값을 유지한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
#include "Shader_Deferred/PS_MAIN_SSAO_BLUR.hlsli"
#endif

/* ceiling은 안개가 사라지는 world 높이이고 그 아래로 내려갈수록 지수 항으로 짙어진다.
   거리를 함께 반영해 가까운 지면은 읽히고 계곡 안쪽은 짙어지게 한다.
   emissive는 이 호출 뒤에 더하므로 발광이 이 안개 곱으로 사라지지 않는다. */
/* value noise로 구름 덩어리를 절차적으로 계산하므로 별도 texture를 저작·stream하거나 Area와 동기화하지 않는다. */
// 저장 깊이로 world 위치를 복원해 공용 fog의 (가산 RGB, 투과율 W)을 적용한다.
// 이 호출 뒤 Combine이 emissive를 더하므로 이 경로의 발광은 같은 fog 곱을 받지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/Resolve_HeightFog.hlsli"
#endif

// 전체 shadow depth가 static-only depth보다 앞선 표본만 움직이는 가림으로 센다.
// RNM에 이미 있는 정적 그림자를 다시 어둡게 하지 않기 위한 project 보정이며 맵 밖은 1을 유지한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/Resolve_DynamicBakedShadow.hlsli"
#endif

// project diffuse sky adapter다. 계수에는 Lambert E/π가 이미 포함되어 있다.
// native SH9 packing이나 동적 native hemisphere를 여기서 추론하지 않는다.
// 광원 개수·방향광 shadow와 독립적으로 Combine에서 한 번 적용한다.
// 여기의 SH 계수는 project Lambert diffuse E/π가 포함된 입력 계약이다.
// 상수/일차·xy/yz/z²/xz·x²-y²를 평가하고 색/강도를 곱한다. native MapSourcePBRSHColor처럼 끝에 π를 다시 곱하지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/Evaluate_CubeDiffuseIrradiance.hlsli"
#endif

// marker3만 받는 선택적 diffuse 근사다. albedo·비금속 비율·(1-F0)·재질 AO를 곱한다.
// 반사 방향 cube/BRDF 계산은 Client 표면 단계에 있으며 이 함수는 법선 방향 SH만 평가한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/Resolve_MapCubeDiffuse.hlsli"
#endif

// albedo×누적 diffuse + 누적 specular를 기본으로 합성한다. marker3의 별도 간접광에는 SSAO와 움직이는 그림자 보정을 적용한다.
// 그 뒤 fog, 마지막에 emissive를 더하고 문서별 Bloom 배율을 전달한다. 실제 UI/최종 tone은 뒤 pass다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/PS_MAIN_COMBINED.hlsli"
#endif


// 음수와 큰 HDR 값을 FP16 범위 안의 60000으로 제한한다. 별도 isfinite/NaN 검사를 하는 함수는 아니다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4 || RENDER_PASS_LEAF == 5 || RENDER_PASS_LEAF == 6)
#include "Shader_Deferred/Sanitize_HDR.hlsli"
#endif

// 밝기 문턱과 soft knee로 색 비율을 유지한 bright-pass를 계산하는 helper다.
// 현재 PS_MAIN_BLOOM_EXTRACT는 이미 가중된 기여 texture를 받아 이 helper를 다시 호출하지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && 0
#include "Shader_Deferred/Extract_Bloom.hlsli"
#endif

// 입력에는 각 draw의 bright-pass와 intensity가 이미 들어 있다. 여기서는 정리한 RGB를 blur 입력으로 전달한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 5)
#include "Shader_Deferred/PS_MAIN_BLOOM_EXTRACT.hlsli"
#endif

// 한 축의 중앙+양쪽 4개, 총 9개 표본으로 blur한다. H/V pass가 같은 함수를 다른 방향으로 두 번 사용한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 5)
#include "Shader_Deferred/Blur_Bloom.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 5)
#include "Shader_Deferred/PS_MAIN_BLOOM_BLUR_H.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 5)
#include "Shader_Deferred/PS_MAIN_BLOOM_BLUR_V.hlsli"
#endif

// seed의 하위 24bit와 화면 위치를 float 계산에 넣는 의사난수다. 게임플레이 난수나 보안 난수와 무관하다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 6)
#include "Shader_Deferred/Presentation_Hash.hlsli"
#endif

// marker0/5의 skinned bit와 선택 native actor program을 읽어 보호할 수신면을 판별한다.
// 다른 map marker가 같은 W에 넣은 payload를 actor ID로 해석하지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/Is_ProtectedNoiseReceiver.hlsli"
#endif

// 양옆 깊이 변화 중 작은 쪽을 써 같은 표면 쪽의 NDC 기울기를 추정한다. 가림 경계를 건너는 큰 차이를 피하는 근사다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/ProtectedNoise_DepthSlope.hlsli"
#endif

// bilinear 보간에 실제 기여하는 2×2 texel을 검사한다. actor/배경/허용 기울기를 넘는 깊이 차이가 하나라도 있으면 거절한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/ProtectedNoise_SafeFootprint.hlsli"
#endif

// 일반 RG 왜곡은 유지하고 보호용 BA 왜곡만 더할 수 있는지 검사한다.
// 이전/최종 두 sampling footprint가 모두 안전해야 하며 실패하면 일반 offset으로 돌아간다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/Resolve_ProtectedNoiseOffset.hlsli"
#endif

// 같은 왜곡 UV로 SceneHDR와 이미 가중된 Bloom을 함께 옮긴다. 두 입력이 다른 위치를 읽으면 색과 Bloom이 어긋난다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/PS_MAIN_SCENE_RESOLVE.hlsli"
#endif

// 고정 화면 격자의 시간별 noise로 R/B를 반대 방향에 읽고 RGB tint noise를 더한다.
// Bloom도 같은 채널 이동을 사용하지만 새 tint noise를 발광으로 추가하지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 6)
#include "Shader_Deferred/PS_MAIN_RGB_NOISE.hlsli"
#endif

// 중심 방향으로 8개 표본을 평균하고 원본과 강도로 섞는다. 같은 UV/혼합을 Bloom에도 적용한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 6)
#include "Shader_Deferred/PS_MAIN_ZOOM_BLUR.hlsli"
#endif

// 중심에서 멀수록 강해지는 offset으로 R/B를 반대로 옮기고 G는 중심에 둔다.
// 색수차 표현용 화면 연산이며 광학 렌즈 전체를 물리적으로 추적하는 식은 아니다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 6)
#include "Shader_Deferred/PS_MAIN_CHROMATIC_ABERRATION.hlsli"
#endif

// noise와 scan 색을 화면에 더한다. 기존 Bloom은 그대로 전달해 이 화면 색 변화가 새 스킬 발광이 되지 않게 한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 6)
#include "Shader_Deferred/PS_MAIN_FILM_NOISE.hlsli"
#endif

// 저작 filter/address 선택에 따라 point/linear, clamp/wrap sampler를 고른다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 6)
#include "Shader_Deferred/Sample_PresentationOverlay.hlsli"
#endif

// 지정된 R/G/B 또는 기본 alpha 채널을 coverage로 읽는다. grayscale texture를 항상 alpha로 읽지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 6)
#include "Shader_Deferred/Select_PresentationOverlayCoverage.hlsli"
#endif

// 화면 UV에서 위치를 빼고 역회전·역scale로 카드 UV를 구한다. 카드 밖은 투명이다.
// 시간 drift는 texture UV에만 더하고 coverage×저작 alpha×tint alpha를 최종 alpha로 만든다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 6)
#include "Shader_Deferred/Resolve_PresentationOverlay.hlsli"
#endif

// HDR 장면 위에 overlay를 alpha로 섞고 Bloom도 같은 coverage로 합성한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 6)
#include "Shader_Deferred/PS_MAIN_TEXTURED_OVERLAY.hlsli"
#endif

// 표시용 overlay는 선형 RGB를 sRGB 구간식으로 한 번 encode한다. 장면 exposure/tone/Bloom/gamma 조절은 거치지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 6)
#include "Shader_Deferred/PS_MAIN_DISPLAY_OVERLAY.hlsli"
#endif

/* Hable(Uncharted 2) 필름 커브. 씬 컬러는 선형이고 1을 넘을 수 있다. */
// 색각 접근성 보정: LMS 공간에서 선택한 색각을 모사하고
// 구분하기 어려워지는 색 정보의 차이를 다른 채널로 분배한다.
// strength로 보정 전 색과 보정한 색을 섞는다.
// 위 기존 Hable 메모와 별개로, 이 함수는 RGB→LMS→선택 색각 모사 뒤 잃는 색 차이를 다른 채널에 분배한다.
// 실제 Hable 곡선은 아래 Tonemap_Hable이며 현재 함수는 strength로 원본 표시색과 보정색을 섞는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/Apply_ColorVisionFilter.hlsli"
#endif

// HDR 색에 유리함수 필름 곡선을 적용한다. 이 함수 자체에는 exposure나 white-point 정규화가 없고 호출자가 적용한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/Tonemap_Hable.hlsli"
#endif

// 복원 근거는 EFEngine CPU packing과 FUberPostProcessBlendPixelShader02000이다.
// 색 보정 LUT atlas를 그리는 전용 vertex 경로다. 일반 world/view 변환 대신 입력 XY를 clip 범위로 확장한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4 || RENDER_PASS_LEAF == 5 || RENDER_PASS_LEAF == 6 || RENDER_PASS_LEAF == 7)
#include "Shader_Deferred/VS_SOURCE_LUT_BAKE.hlsli"
#endif

// CPU가 포장한 grading parameter로 offset·scale·power·gray 혼합을 적용한다.
// BRDF lookup과 다른 색 보정용 LUT 준비 단계이며 아래 neutral/원본 LUT 혼합 뒤 공통으로 호출된다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 7)
#include "Shader_Deferred/Grade_SourceLut.hlsli"
#endif

// 256×16의 16³ RGB 격자를 복원해 neutral weight와 grading만 적용한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 7)
#include "Shader_Deferred/PS_SOURCE_LUT_BAKE_NEUTRAL.hlsli"
#endif

// neutral 격자와 원본 LUT 최대4개를 각 weight로 합한 뒤 grading해 하나의 atlas를 만든다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 7)
#include "Shader_Deferred/PS_SOURCE_LUT_BAKE.hlsli"
#endif

// 음수 HDR을 제거하고 저휘도 gamma형과 유리함수 shoulder를 현재 source parameter로 섞어 [0,1]에 놓는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/Tonemap_SourceCustomizable.hlsli"
#endif

// R/G는 한 slice 안에서 bilinear, B는 인접 두 slice 사이에서 보간해 3D LUT를 2D atlas로 읽는다.
// 입력은 앞 tone 단계의 [0,1] 표시색이고 환경 BRDF LUT의 각도/roughness 좌표와는 무관하다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/Sample_SourceGradingLut.hlsli"
#endif

// SceneHDR와 선택 Bloom을 합하고 exposure를 적용한다. source tone+grading 또는 Hable+gamma 경로 중 하나를 고른다.
// portrait는 먼저 alpha-over 결과를 straight RGB로 복구한다. color filter/desaturation은 현재 Hable 분기에서만 적용된다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/Resolve_FinalLDR.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/Final_Luminance.hlsli"
#endif

// 현재 pixel과 주변 표시색의 휘도 대비로 edge 방향을 추정하고 제한된 구간을 다시 샘플한다.
// LDR 변환을 끝낸 색을 필터링하며 OFF면 중심값 그대로다. 이는 MSAA geometry coverage 계산과 다르다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/Resolve_FinalFXAA.hlsli"
#endif

// 최대 RGB 하나로 나눠 채널 비율을 유지한 뒤 진단용 gamma를 적용한다. 제품 장면 tone 곡선은 아니다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/Compress_MaterialDiagnosticHDR.hlsli"
#endif

// 진단용으로 Bloom/exposure/tone까지만 보여준다. source LUT grading과 FXAA 전의 성분을 분리한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/Resolve_SceneToneBeforeGrade.hlsli"
#endif

/* SceneHDR을 백버퍼로 옮기는 유일한 지점. 톤매핑, 감마, FXAA는 UI 전에 여기서 처리한다. */
// 일반 장면 출력 또는 선택한 재질/장면 진단을 백버퍼로 보낸다.
// 진단의 marker별 채널 의미를 확인해야 하며 marker7의 Specular RT에는 diffuse를 포함한 직접광이 들어 있다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 4)
#include "Shader_Deferred/PS_MAIN_FINAL.hlsli"
#endif

/* deferred 표면과 forward 전용 hair 모두 SceneHDR coverage에 기여한다.
Depth marker만으로는 body 실루엣 밖 반투명 pixel을 나타낼 수 없다. */
// SceneHDR의 coverage가 거의 0이면 투명으로 내보내고, 나머지는 최종 색과 coverage를 함께 반환한다.
// 불투명 body와 forward hair가 만든 alpha를 사용하므로 depth marker만으로 실루엣을 대체하지 않는다.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
#include "Shader_Deferred/PS_MAIN_PORTRAIT_RESOLVE.hlsli"
#endif


// source light row는 이미 다른 marker를 거부한다. stencil도 PS 호출 전에 같은 대상을
// 제외하되 scene outline용 stencil은 건드리지 않는다.
// source marker5 mask를 쓴 뒤 읽기 pass가 stencil=1인 영역만 조명한다. material row의 세부 판정은 PS에서도 유지한다.
DepthStencilState DSS_SourceLightMaskWrite
{
    DepthEnable = false;
    DepthWriteMask = zero;
    StencilEnable = true;
    StencilReadMask = 0xff;
    StencilWriteMask = 0xff;
    FrontFaceStencilFunc = always;
    FrontFaceStencilPass = replace;
    FrontFaceStencilFail = keep;
    FrontFaceStencilDepthFail = keep;
    BackFaceStencilFunc = always;
    BackFaceStencilPass = replace;
    BackFaceStencilFail = keep;
    BackFaceStencilDepthFail = keep;
};

DepthStencilState DSS_SourceLightMaskRead
{
    DepthEnable = false;
    DepthWriteMask = zero;
    StencilEnable = true;
    StencilReadMask = 0xff;
    StencilWriteMask = 0x00;
    FrontFaceStencilFunc = equal;
    FrontFaceStencilPass = keep;
    FrontFaceStencilFail = keep;
    FrontFaceStencilDepthFail = keep;
    BackFaceStencilFunc = equal;
    BackFaceStencilPass = keep;
    BackFaceStencilFail = keep;
    BackFaceStencilDepthFail = keep;
};

#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_MAIN_SOURCE_LIGHT_MASK.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_MAIN_SOURCE_DIRECTIONAL.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_MAIN_SOURCE_POINT.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_MAIN_SOURCE_SPOT.hlsli"
#endif

// source local-light의 양수 기여는 해당 range sphere 안에 있어야 한다.
// 이를 감싸는 world AABB를 투영하되 기존 fullscreen triangle 위치와 UV 평면은 유지한다.
// hardware clip distance는 그 바깥 부분만 제거한다.
// 광원의 range sphere를 감싼 world AABB 8꼭짓점을 투영해 quad의 clip 경계를 만든다.
// near plane을 가로지르거나 입력/투영이 불확실하면 false로 전체 quad를 유지한다. 완전한 가림 culling은 아니다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4 || RENDER_PASS_LEAF == 5 || RENDER_PASS_LEAF == 6 || RENDER_PASS_LEAF == 7)
#include "Shader_Deferred/SourceLocalLightClipBounds.hlsli"
#endif

// VS_LIGHT_INSTANCE.hlsli의 VS_LIGHT_INSTANCE에서 입력으로 받는다.
// 파이프라인에서 주고받는 정점 속성를 묶는다. POSITION, TEXCOORD0, SV_InstanceID 시맨틱으로 각 필드의 연결을 맞춘다.
struct LIGHT_VS_IN
{
    float3 vPosition : POSITION;
    float2 vTexcoord : TEXCOORD0;
    uint instanceId : SV_InstanceID;
};
// LightPixelInput.hlsli의 LightPixelInput에서 입력으로 받는다.
// VS_LIGHT_INSTANCE.hlsli의 VS_LIGHT_INSTANCE에서 결과로 반환한다.
// 정점·픽셀 단계가 주고받는 위치와 보간 데이터를 묶는다. SV_POSITION, TEXCOORD0, TEXCOORD1 시맨틱으로 각 필드의 연결을 맞춘다.
struct LIGHT_PS_IN
{
    float4 vPosition : SV_POSITION;
    float2 vTexcoord : TEXCOORD0;
    nointerpolation uint lightIndex : TEXCOORD1;
    float4 clipDistance : SV_ClipDistance0;
};
// instanceId에 CPU offset을 더해 한 광원 행을 고른다. 배열 범위와 draw 개수는 CPU 제출 계약이다.
// 유효한 화면 경계가 있을 때만 SV_ClipDistance 네 평면으로 quad 밖을 제거한다.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4 || RENDER_PASS_LEAF == 5 || RENDER_PASS_LEAF == 6 || RENDER_PASS_LEAF == 7)
#include "Shader_Deferred/VS_LIGHT_INSTANCE.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/LightPixelInput.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_LIGHT_INSTANCE_DIRECTIONAL.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_LIGHT_INSTANCE_POINT.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_LIGHT_INSTANCE_SPOT.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_SOURCE_LIGHT_INSTANCE_DIRECTIONAL.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_SOURCE_LIGHT_INSTANCE_POINT.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_Deferred/PS_SOURCE_LIGHT_INSTANCE_SPOT.hlsli"
#endif

// entry/profile/인자가 같은 shader는 한 번 컴파일하며 pass 상태와 index는 유지한다.
VertexShader DeferredVS = compile vs_5_0 VS_MAIN();
VertexShader DeferredLightInstanceVS = compile vs_5_0 VS_LIGHT_INSTANCE();
VertexShader DeferredSourceLutBakeVS = compile vs_5_0 VS_SOURCE_LUT_BAKE();

// pass 선언은 호출 API의 안정된 index 표다. pass 안의 shader는 공유해도 blend/depth/stencil 상태와 번호는 유지한다.
