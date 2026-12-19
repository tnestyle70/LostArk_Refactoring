#ifndef SOURCE_MAP_LEAF_PROGRAM
#define SOURCE_MAP_LEAF_PROGRAM 0u
#endif
#ifndef SOURCE_CHARACTER_PROGRAM_GROUP
#define SOURCE_CHARACTER_PROGRAM_GROUP 0
#endif
#include "Engine_Shader_Defines.hlsli"

float4x4 g_WorldMatrix, g_WorldInvTransposeMatrix, g_ViewMatrix, g_ProjMatrix;
Texture2D g_DiffuseTexture;
Texture2D g_NormalTexture;
Texture2D g_EmissiveTexture;
Texture2D g_SpecularTexture;
Texture2D g_OpacityTexture;
uint g_HasNormalTexture = 0;
uint g_HasEmissiveTexture = 0;
uint g_HasSpecularTexture = 0;
uint g_HasOpacityTexture = 0;
float g_EmissiveIntensity = 1.f;
float4 g_EmissiveColor = 1.f;
float g_EmissiveMaskPower = 1.f;
uint g_HasFullSurfaceEmissiveOverride = 0;
float4 g_FullSurfaceEmissiveColor = 1.f;
float g_FullSurfaceEmissiveIntensity = 0.f;
/* 0: diffuse luminance weights the whole surface (skill glow).
   1: camera-facing rim for a brief hit response; authored surface stays visible. */
uint g_FullSurfaceEmissiveMaskMode = 0;
float g_SpecularIntensity = 1.f;
float g_SpecularPower = 50.f;
float g_TriplanarHeightScale = 0.f;
float2 g_UVScale = float2(1.f, 1.f);
float2 g_UVOffset = float2(0.f, 0.f);
float g_Opacity = 1.f;
float g_OpacityPower = 1.f;
float4 g_ColorTint = 1.f;
/* Presentation-only Valtan vortex treatment. 0=none, 1=dark aperture,
   2=red ring, 3=masked red cloud disc. The map-object path binds its bounded
   state per draw and restores profile 0/strength 0 before returning. */
uint g_PresentationVortexProfile = 0;
float g_PresentationVortexStrength = 0.f;
/* Fallback map objects own every translucent and water placement. Keep this
   contract in the VTXMESH shader that CMapAssetObject actually clones; the
   instanced shader is only consumed by deferred static batches. */
Texture2D g_DetailNormalTexture;
Texture2D g_ReflectionTexture;
vector g_vCamPosition;
float g_ElapsedTime = 0.f;
uint g_HasDetailNormalTexture = 0;
uint g_HasReflectionTexture = 0;
float g_WaterOpacity = 1.f;
float g_WaterOpacityPower = 1.f;
float g_WaterFresnelIntensity = 0.f;
float g_WaterFresnelPower = 1.f;
float g_WaterScreenDistortionIntensity = 0.f;
float g_WaterNormalIntensity = 0.f;
float g_WaterDetailNormalIntensity = 0.f;
float g_WaterReflectionIntensity = 0.f;
float g_WaterDiffuseTiling = 1.f;
float4 g_WaterDiffuseColor = float4(1.f, 1.f, 1.f, 1.f);
float4 g_WaterReflectionColor = float4(1.f, 1.f, 1.f, 1.f);
float4 g_WaterNormalTilingPanning = float4(1.f, 1.f, 0.f, 0.f);
float4 g_WaterDetailNormalTilingPanning = float4(1.f, 1.f, 0.f, 0.f);
float4 g_WaterReflectionTilingPanning = float4(1.f, 1.f, 0.f, 0.f);
/* The source game's dye contract: the mask's channels select colour regions
of a mostly achromatic diffuse and each region multiplies its tint in. */
Texture2D g_DyeMaskTexture;
uint g_HasDyeMask = 0;
float4 g_DyeDiffuseColor = 1.f;
float4 g_DyeRegionA = 1.f;
float4 g_DyeRegionB = 1.f;
float4 g_DyeRegionC = 1.f;

#include "Shader_MapMaterialSurface.hlsli"
#include "Shader_SourceFoliageWind.hlsli"
#include "Shader_SourceMaharakaStandWind.hlsli"
#include "Shader_SourceCharacterMaterial.hlsli"
// selector는 이 include의 원본 program 분기만 고정한다. VS와 global ABI는 그대로다.
#define g_SourceCharacterProgram SOURCE_MAP_LEAF_PROGRAM
#include "Shader_SourceMapForwardPrograms.hlsli"
#undef g_SourceCharacterProgram

// VS_MAIN.hlsli의 VS_MAIN에서 입력으로 받는다.
// 파이프라인에서 주고받는 정점 속성를 묶는다. POSITION, NORMAL, TANGENT 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_IN
{
    float3 vPosition : POSITION;
    float3 vNormal : NORMAL;
    float3 vTangent : TANGENT;
    float3 vBinormal : BINORMAL;
    float2 vTexcoord : TEXCOORD0;
    float2 vLightmapUV : TEXCOORD1;
    float2 vTexcoord2 : TEXCOORD2;
    float4 vColor : COLOR0;
};

// PS_MAIN.hlsli의 PS_MAIN에서 입력으로 받는다.
// VS_MAIN.hlsli의 VS_MAIN에서 결과로 반환한다.
// 정점·픽셀 단계가 주고받는 위치와 보간 데이터를 묶는다. SV_POSITION, NORMAL, TANGENT 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_OUT
{
    float4 vPosition : SV_POSITION;
    float4 vNormal : NORMAL;
    float4 vTangent : TANGENT;
    float4 vBinormal : BINORMAL;
    float2 vTexcoord : TEXCOORD0;
    float4 vWorldPos : TEXCOORD1;
    float4 vProjPos : TEXCOORD2;
    /* Radial masks must remain centered while the authored texture pans. */
    float2 vRawTexcoord : TEXCOORD3;
    float2 vLightmapUV : TEXCOORD4;
    float4 vColor : COLOR0;
    nointerpolation float4 vLightmapAverageScale : TEXCOORD5;
    nointerpolation float4 vLightmapDirectionalScale : TEXCOORD6;
    float2 vStaticShadowUV : TEXCOORD7;
    float4 vSourceExtraUV : TEXCOORD8;
};

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_VtxMeshBinary/VS_MAIN.hlsli"
#endif

// Matches VS_MAIN position operation order for the admitted static opaque families.
// Source character/map vertex motion never selects this pass.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_VtxMeshBinary/VS_SHADOW_OPAQUE.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_VtxMeshBinary/VS_MAIN_SKY.hlsli"
#endif

// PS_MAIN.hlsli의 PS_MAIN에서 결과로 반환한다.
// 렌더 타깃의 출력를 묶는다. SV_TARGET0, SV_TARGET1, SV_TARGET2 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_OUT
{
    float4 vDiffuse : SV_TARGET0;
    float4 vNormal : SV_TARGET1;
    float4 vDepth : SV_TARGET2;
    float4 vPickPos : SV_TARGET3;
    float4 vEmissive : SV_TARGET4;
    float4 vMaterialSpecular : SV_TARGET5;
    float4 vCharacterSurface : SV_TARGET6;
    float4 vCharacterGeometry : SV_TARGET7;
};

/* The landscape atlas is authored as a top-down XZ projection, so a
   near-vertical heightfield face stretches a single texel column over the
   whole cliff. Substituting world height for the compressed axis restores
   the authored texel density, and the normal weighted blend leaves flat
   ground on the authored mapping exactly. */
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxMeshBinary/SampleMapDiffuse.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 4)
#include "Shader_VtxMeshBinary/ApplyPresentationOpacityDither.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxMeshBinary/PS_MAIN.hlsli"
#endif

// PS_MAIN_SKY.hlsli의 PS_MAIN_SKY에서 결과로 반환한다.
// 렌더 타깃의 출력를 묶는다. SV_TARGET0, SV_TARGET2 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_OUT_FORWARD
{
    float4 vColor : SV_TARGET0;
    float4 vBloomContribution : SV_TARGET2;
};

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 2)
#include "Shader_VtxMeshBinary/PresentationVortexRadial.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 2)
#include "Shader_VtxMeshBinary/PresentationVortexRadialEdgeMask.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 2)
#include "Shader_VtxMeshBinary/PS_MAIN_ALPHA.hlsli"
#endif

/* MRT_SceneHDR binds scene colour at RT0 and distortion at RT1. The deferred
   final pass consumes the second target as a bounded screen-space UV offset. */
// PS_MAIN_WATER.hlsli의 PS_MAIN_WATER에서 결과로 반환한다.
// 렌더 타깃의 출력를 묶는다. SV_TARGET0, SV_TARGET1, SV_TARGET2 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_OUT_WATER
{
    float4 vColor : SV_TARGET0;
    float4 vDistortion : SV_TARGET1;
    float4 vBloomContribution : SV_TARGET2;
};

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 3)
#include "Shader_VtxMeshBinary/Water_PannedUV.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 3)
#include "Shader_VtxMeshBinary/Water_SampleNormal.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 3)
#include "Shader_VtxMeshBinary/PS_MAIN_WATER.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 2)
#include "Shader_VtxMeshBinary/PS_MAIN_SKY.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 4)
#include "Shader_VtxMeshBinary/PS_MAIN_SHADOW.hlsli"
#endif

// PS_MAIN_DEFERRED_EMISSIVE_OVERLAY.hlsli의 PS_MAIN_DEFERRED_EMISSIVE_OVERLAY에서 결과로 반환한다.
// 렌더 타깃의 출력를 묶는다. SV_TARGET4 시맨틱으로 각 필드의 연결을 맞춘다.
struct PS_OUT_DEFERRED_EMISSIVE_OVERLAY
{
    float3 vEmissive : SV_TARGET4;
};

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxMeshBinary/PS_MAIN_DEFERRED_EMISSIVE_OVERLAY.hlsli"
#endif

/* The source crack mesh is nearly coplanar with the intact arena stone.
   A one-unit negative bias makes only this read-only overlay win equal-depth
   comparisons without moving the authored world transform. */
RasterizerState RS_DeferredEmissiveOverlay
{
    FillMode = Solid;
    CullMode = Back;
    FrontCounterClockwise = false;
    DepthBias = -1;
    DepthBiasClamp = 0.f;
    SlopeScaledDepthBias = -1.f;
};

/* MRT_GameObject binds five targets. Preserve the finished opaque G-buffer
   and update RGB of Target_Emissive only. */
BlendState BS_DeferredEmissiveOverlay
{
    BlendEnable[0] = false;
    BlendEnable[1] = false;
    BlendEnable[2] = false;
    BlendEnable[3] = false;
    BlendEnable[4] = false;
    BlendEnable[5] = false;
    RenderTargetWriteMask[0] = 0x00;
    RenderTargetWriteMask[1] = 0x00;
    RenderTargetWriteMask[2] = 0x00;
    RenderTargetWriteMask[3] = 0x00;
    RenderTargetWriteMask[4] = 0x07;
    RenderTargetWriteMask[5] = 0x00;
};


/* Forward-lit preview pass for the character info window's live portrait: socketed weapon
   parts share this static-mesh shader, so the skinned shader's ScreenCutin look is mirrored
   here (same light/hemisphere/rim terms, this file's own diffuse/tint/normal inputs). */
float3 g_CutinLightDirection = float3(-0.45f, -0.75f, 0.35f);

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxMeshBinary/PS_MAIN_SCREEN_CUTIN.hlsli"
#endif

float4 g_SourceMapForwardLightAmbient[400];
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_VtxMeshBinary/SourceCharacterForwardLightAttenuation.hlsli"
#endif

#define SOURCE_CHARACTER_FORWARD_CONSTANTS_PRESENT 1
#include "Shader_SourceCharacterForward.hlsli"

// BEGIN SHARED MODEL PASS PROGRAMS
// Identical entry/profile/arguments compile once; pass states and indices stay unchanged.
VertexShader BinaryMeshVS = compile vs_5_0 VS_MAIN();
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
PixelShader BinaryMeshPS = compile ps_5_0 PS_MAIN();
#else
PixelShader BinaryMeshPS = NULL;
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 2)
PixelShader BinaryMeshAlphaPS = compile ps_5_0 PS_MAIN_ALPHA();
#else
PixelShader BinaryMeshAlphaPS = NULL;
#endif
VertexShader BinaryMeshSkyVS = compile vs_5_0 VS_MAIN_SKY();
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 2)
PixelShader BinaryMeshSkyPS = compile ps_5_0 PS_MAIN_SKY();
#else
PixelShader BinaryMeshSkyPS = NULL;
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 4)
PixelShader BinaryMeshShadowPS = compile ps_5_0 PS_MAIN_SHADOW();
#else
PixelShader BinaryMeshShadowPS = NULL;
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 3)
PixelShader BinaryMeshWaterPS = compile ps_5_0 PS_MAIN_WATER();
#else
PixelShader BinaryMeshWaterPS = NULL;
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
PixelShader BinaryMeshSourceTranslucentPS = compile ps_5_0 PS_MAIN_SOURCE_CHARACTER_TRANSLUCENT();
#else
PixelShader BinaryMeshSourceTranslucentPS = NULL;
#endif
// END SHARED MODEL PASS PROGRAMS

// Identical entry/profile/arguments compile once; pass states and indices stay unchanged.
VertexShader BinaryMeshShadowOpaqueVS = compile vs_5_0 VS_SHADOW_OPAQUE();

// PROJECT_AUTHORED pose echo; source TrailGhost native material ABI is unrecovered.
float4 g_ChargeAfterimageColor = 0.f;
float g_ChargeAfterimageSourceIntensity = 0.f;
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 4)
#include "Shader_VtxMeshBinary/PS_MAIN_CHARGE_AFTERIMAGE.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP == 0
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 4)
PixelShader ChargeAfterimagePS = compile ps_5_0 PS_MAIN_CHARGE_AFTERIMAGE();
#else
PixelShader ChargeAfterimagePS = NULL;
#endif
#define BINARY_STATIC_AFTERIMAGE_PASS_POLICY 1
#else
PixelShader ChargeAfterimagePS = NULL;
#define BINARY_STATIC_AFTERIMAGE_PASS_POLICY 2
#endif

// The completed frame's cursor query owns this payload, after every G-buffer
// geometry/normal consumer. It never contributes scene color or lighting.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 4)
#include "Shader_VtxMeshBinary/PS_MAIN_PICKING.hlsli"
#endif

// Picking belongs to the base program; source-material variants keep its ABI only.
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 4)
PixelShader BinaryMeshPickingPS = compile ps_5_0 PS_MAIN_PICKING();
#else
PixelShader BinaryMeshPickingPS = NULL;
#endif
#define BINARY_STATIC_PICKING_PASS_POLICY 1
#else
PixelShader BinaryMeshPickingPS = NULL;
#define BINARY_STATIC_PICKING_PASS_POLICY 2
#endif

// ColorOption.loa OUTLINE_MONSTER_ENEMY is FE0000; energy remains project tuned.
// Combat target outline uses this same model, pose and native alpha coverage.
// It owns no stencil bits and never changes the scene depth or shared material.
float2 g_CombatHoverNdcWidth = 0.f;
uint g_CombatHoverReflected = 0u;
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3 || RENDER_PASS_LEAF == 4)
#include "Shader_VtxMeshBinary/VS_COMBAT_HOVER.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxMeshBinary/PS_COMBAT_HOVER.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxMeshBinary/PS_COMBAT_HOVER_FORWARD.hlsli"
#endif

VertexShader CombatHoverVS = compile vs_5_0 VS_COMBAT_HOVER();
