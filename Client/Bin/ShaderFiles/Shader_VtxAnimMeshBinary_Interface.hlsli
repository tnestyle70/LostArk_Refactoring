#ifndef NATIVE_MODEL_LEAF_PROFILE
#define NATIVE_MODEL_LEAF_PROFILE 0u
#endif
#ifndef SOURCE_CHARACTER_PROGRAM_GROUP
#define SOURCE_CHARACTER_PROGRAM_GROUP 0
#endif
#include "Engine_Shader_Defines.hlsli"
#define clip Effect_Clip

float4x4 g_WorldMatrix, g_ViewMatrix, g_ProjMatrix;
Texture2D g_DiffuseTexture;
Texture2D g_NormalTexture;
Texture2D g_SpecularTexture;
Texture2D g_EmissiveTexture;
uint g_HasNormalTexture = 0;
uint g_HasSpecularTexture = 0;
uint g_HasEmissiveTexture = 0;
float g_SpecularIntensity = 1.f;
float g_SpecularPower = 50.f;
float4 g_EmissiveColor = 1.f;
float g_EmissiveIntensity = 1.f;
uint g_HasFullSurfaceEmissiveOverride = 0;
float4 g_FullSurfaceEmissiveColor = 1.f;
float g_FullSurfaceEmissiveIntensity = 0.f;
/* 0: diffuse luminance weights the whole surface (skill glow).
   1: camera-facing rim for a brief hit response; authored surface stays visible. */
uint g_FullSurfaceEmissiveMaskMode = 0;
/* The source game's dye contract: the mask's channels select colour regions
of a mostly achromatic diffuse and each region multiplies its tint in. */
Texture2D g_DyeMaskTexture;
uint g_HasDyeMask = 0;
uint g_DyeIsHair = 0;
/* Skin and eyes are tinted without a region mask in the source game, so this multiplies the
sampled diffuse directly. Identity unless the creation screen chose a colour. */
float4 g_DiffuseTint = 1.f;
float4 g_DyeDiffuseColor = 1.f;
float4 g_DyeRegionA = 1.f;
float4 g_DyeRegionB = 1.f;
float4 g_DyeRegionC = 1.f;
float4 g_EffectModelCueColorMultiply = 1.f;
float g_EffectModelCueOpacity = 1.f;
matrix g_BoneMatrices[512];

/* Model textures carry full mip chains. Anisotropic sampling also preserves
   detail on slanted body and equipment surfaces at gameplay distance. */
sampler MaterialAnisotropicSampler = sampler_state
{
    Filter = ANISOTROPIC;
    MaxAnisotropy = 16;
    AddressU = WRAP;
    AddressV = WRAP;
    AddressW = WRAP;
};

// Animated scenery uses the same recovered map surface evaluator as static scenery.
Texture2D g_DetailNormalTexture;
Texture2D g_ReflectionTexture;
Texture2D g_OpacityTexture;
uint g_HasOpacityTexture = 0u;
float2 g_UVScale = 1.f;
float2 g_UVOffset = 0.f;
float g_Opacity = 1.f;
// Deploy root previews borrow this shader; ordinary actors retain coverage 1.
float g_DeployPresentationOpacity = 1.f;
float g_OpacityPower = 1.f;
float g_TriplanarHeightScale = 0.f;
float4 g_ColorTint = 1.f;
float4 g_vCamPosition;
#include "Shader_MapMaterialSurface.hlsli"
#include "Shader_SourceCharacterMaterial.hlsli"

// Optional source skeletal material shares this shader's existing skinned VS.
uint g_ArtistModelCueProfile = 0u;
uint g_ALTVCaptureBoneIndex = 0xffffffffu;
float4 g_ArtistModelAmbient = 0.f;
uint g_SourceTextureClampUMask = 0u;
uint g_SourceTextureClampVMask = 0u;
Texture2D g_SourceTexture0;
Texture2D g_SourceTexture1;
Texture2D g_SourceTexture2;
Texture2D g_SourceTexture3;
Texture2D g_SourceTexture4;
Texture2D g_SourceTexture5;
Texture2D g_SourceTexture6;
Texture2D g_SourceTexture7;
Texture2D g_SourceTexture8;
Texture2D g_SourceTexture9;

SamplerState LinearClampUSampler { Filter=MIN_MAG_MIP_LINEAR; AddressU=Clamp; AddressV=Wrap; };
SamplerState LinearClampVSampler { Filter=MIN_MAG_MIP_LINEAR; AddressU=Wrap; AddressV=Clamp; };
SamplerState LinearClampUVSampler { Filter=MIN_MAG_MIP_LINEAR; AddressU=Clamp; AddressV=Clamp; };
// Program shards retain the FX variable ABI without compiling unrelated model cues.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || RENDER_PASS_LEAF != 2
#define EFFECT_NATIVE_DECLARATIONS_ONLY
#endif
#define ARTIST_NATIVE_MODEL_ONLY
#include "Shader_EffectArtistNative.hlsli"
#undef ARTIST_NATIVE_MODEL_ONLY
// Native skeletal T material uses the same committed Target_Depth adapter.
Texture2D g_EffectSceneDepthTexture;
SamplerState EffectSliceDepthSampler
{
    Filter = MIN_MAG_MIP_POINT;
    AddressU = Clamp;
    AddressV = Clamp;
};
#define LANCE_VA_NATIVE_MODEL_ONLY
#include "Shader_EffectLanceMasterVANative.hlsli"
#undef LANCE_VA_NATIVE_MODEL_ONLY
#define ALTV_NATIVE_CAPTURE_ONLY
#include "Shader_EffectDimensionMasterALTVNative.hlsli"
#undef ALTV_NATIVE_CAPTURE_ONLY
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || RENDER_PASS_LEAF != 2
#undef EFFECT_NATIVE_DECLARATIONS_ONLY
#endif

// VS_MAIN.hlsli의 VS_MAIN에서 입력으로 받는다.
// 파이프라인에서 주고받는 정점 속성를 묶는다. POSITION, NORMAL, TANGENT 시맨틱으로 각 필드의 연결을 맞춘다.
struct VS_IN
{
    float3 vPosition : POSITION;
    float3 vNormal : NORMAL;
    float3 vTangent : TANGENT;
    float3 vBinormal : BINORMAL;
    float2 vTexcoord : TEXCOORD0;
    float2 vTexcoord1 : TEXCOORD1;
    float2 vTexcoord2 : TEXCOORD2;
    uint4 vBlendIndices : BLENDINDEX;
    float4 vBlendWeights : BLENDWEIGHT;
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
    float4 vSourceExtraUV : TEXCOORD3;
    float fALTVCaptureWeight : TEXCOORD4;
};

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/ALTVCaptureBoneWeight.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/VS_MAIN.hlsli"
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

// Marker 0/5 retain PickPos XYZ and use free mantissa bit 8 for skinned geometry.
// Animated BG materials return before this actor receiver tag is written.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/Encode_SkinnedGroundWarningReceiver.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/Evaluate_Material.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/ApplyDeployPresentationOpacityDither.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/PS_MAIN.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/PS_MAIN_OPAQUE.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/PS_MAIN_EFFECT_MODEL_CUE_MASKED.hlsli"
#endif

// Exact DimensionMaster T policy: keep coverage/depth, emit the authored surface
// colour independently of deferred ambient, diffuse and specular map lights.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/PS_MAIN_EFFECT_MODEL_CUE_UNLIT.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/PS_MAIN_EFFECT_MODEL_CUE_TRANSLUCENT.hlsli"
#endif

cbuffer SourceMapForwardLighting
{
    uint g_SourceMapForwardLightCount = 0u;
    float4 g_SourceMapForwardLightPositionRange[400];
    float4 g_SourceMapForwardLightDirectionType[400];
    float4 g_SourceMapForwardLightColorExponent[400];
    float4 g_SourceMapForwardLightConeShadow[400];
    float4 g_SourceMapForwardLightAmbient[400];
};

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/SourceCharacterForwardLightAttenuation.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/SourceCharacterForwardAmbient.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP == 0
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
// selector 계약으로 확정한 profile만 컴파일한다. FX uniform 선언은 보존한다.
#define g_ArtistModelCueProfile NATIVE_MODEL_LEAF_PROFILE
#include "Shader_VtxAnimMeshBinary/Evaluate_EffectModelCueNative.hlsli"
#undef g_ArtistModelCueProfile
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
#include "Shader_VtxAnimMeshBinary/PS_MAIN_EFFECT_MODEL_CUE_NATIVE.hlsli"
#endif

#endif // SOURCE_CHARACTER_PROGRAM_GROUP == 0

#include "Shader_SourceCharacterForward.hlsli"

// Project opaque ghost policy is animated-only. Compile native84 here directly:
// a runtime discard cannot remove the other programs from the native dispatchers.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/PS_MAIN_SOURCE_CHARACTER_GHOST_OPAQUE.hlsli"
#endif

// Opt-in Effect model casters share the exact visible native coverage/dissolve.
uint g_EffectModelCueShadowAlphaClip = 1u;
float4x4 g_EffectModelCueShadowLightViewMatrix, g_EffectModelCueShadowLightProjMatrix;
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/VS_MAIN_EFFECT_MODEL_CUE_SHADOW.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/PS_MAIN_EFFECT_MODEL_CUE_SHADOW.hlsli"
#endif

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/PS_MAIN_SHADOW.hlsli"
#endif

float3 g_CutinLightDirection = float3(-0.45f, -0.75f, 0.35f);

#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/PS_MAIN_SCREEN_CUTIN.hlsli"
#endif

// Legacy authored pose echo plus opt-in decoded TrailGhost color channels.
// PROJECT_RECONSTRUCTED adapter: diffuse + ambient + view-rim color. Native
// TrailGhost material bytecode/fade semantics are not recovered. Channel alpha
// is kept separate from child opacity; it is not guessed as a coverage mask.
float4 g_ChargeAfterimageColor = 0.f;
float g_ChargeAfterimageSourceIntensity = 0.f;
int g_ChargeAfterimageSourceChannels = 0;
float4 g_ChargeAfterimageAmbientColor = 0.f;
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/PS_MAIN_CHARGE_AFTERIMAGE.hlsli"
#endif

VertexShader EffectSourceModelVS = compile vs_5_0 VS_MAIN();
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 2)
PixelShader EffectSourceModelPS = compile ps_5_0 PS_MAIN_EFFECT_MODEL_CUE_NATIVE();
#else
PixelShader EffectSourceModelPS = NULL;
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP == 0 && (RENDER_PASS_LEAF == 3)
PixelShader ChargeAfterimagePS = compile ps_5_0 PS_MAIN_CHARGE_AFTERIMAGE();
#else
PixelShader ChargeAfterimagePS = NULL;
#endif
#define BINARY_ANIMATED_NATIVE_PASS_POLICY 1
#else
PixelShader EffectSourceModelPS = NULL;
PixelShader ChargeAfterimagePS = NULL;
#define BINARY_ANIMATED_NATIVE_PASS_POLICY 2
#endif

// BEGIN SHARED MODEL PASS PROGRAMS
// Identical entry/profile/arguments compile once; pass states and indices stay unchanged.
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
PixelShader BinaryAnimatedSurfacePS = compile ps_5_0 PS_MAIN();
#else
PixelShader BinaryAnimatedSurfacePS = NULL;
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
PixelShader BinaryAnimatedTranslucentPS = compile ps_5_0 PS_MAIN_SOURCE_CHARACTER_TRANSLUCENT();
#else
PixelShader BinaryAnimatedTranslucentPS = NULL;
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
PixelShader BinaryAnimatedGhostOpaquePS = compile ps_5_0 PS_MAIN_SOURCE_CHARACTER_GHOST_OPAQUE();
#else
PixelShader BinaryAnimatedGhostOpaquePS = NULL;
#endif
// END SHARED MODEL PASS PROGRAMS

// ColorOption.loa OUTLINE_MONSTER_ENEMY is FE0000; energy remains project tuned.
// Combat target outline uses this same model, pose and native alpha coverage.
// It owns no stencil bits and never changes the scene depth or shared material.
float2 g_CombatHoverNdcWidth = 0.f;
uint g_CombatHoverReflected = 0u;
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 0 || RENDER_PASS_LEAF == 1 || RENDER_PASS_LEAF == 2 || RENDER_PASS_LEAF == 3)
#include "Shader_VtxAnimMeshBinary/VS_COMBAT_HOVER.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/PS_COMBAT_HOVER.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/PS_COMBAT_HOVER_FORWARD.hlsli"
#endif

VertexShader CombatHoverVS = compile vs_5_0 VS_COMBAT_HOVER();

// Deferred-overlay silhouette: capture the actual visible coverage, then dilate
// its projected geometry. Bone normals cannot create spikes or interior lines.
uint g_CombatHoverStencilReference = 128u;
DepthStencilState DSS_CombatHoverMask
{
    DepthEnable = true;
    DepthWriteMask = zero;
    DepthFunc = less_equal;
    StencilEnable = true;
    StencilReadMask = 0x80;
    StencilWriteMask = 0x80;
    FrontFaceStencilFunc = always;
    FrontFaceStencilPass = replace;
    FrontFaceStencilFail = keep;
    FrontFaceStencilDepthFail = keep;
    BackFaceStencilFunc = always;
    BackFaceStencilPass = replace;
    BackFaceStencilFail = keep;
    BackFaceStencilDepthFail = keep;
};
DepthStencilState DSS_CombatHoverOutside
{
    DepthEnable = true;
    DepthWriteMask = zero;
    DepthFunc = less_equal;
    StencilEnable = true;
    StencilReadMask = 0x80;
    StencilWriteMask = 0;
    FrontFaceStencilFunc = not_equal;
    FrontFaceStencilPass = keep;
    FrontFaceStencilFail = keep;
    FrontFaceStencilDepthFail = keep;
    BackFaceStencilFunc = not_equal;
    BackFaceStencilPass = keep;
    BackFaceStencilFail = keep;
    BackFaceStencilDepthFail = keep;
};
BlendState BS_CombatHoverMask
{
    RenderTargetWriteMask[0] = 0;
    RenderTargetWriteMask[1] = 0;
    RenderTargetWriteMask[2] = 0;
    RenderTargetWriteMask[3] = 0;
    RenderTargetWriteMask[4] = 0;
    RenderTargetWriteMask[5] = 0;
    RenderTargetWriteMask[6] = 0;
    RenderTargetWriteMask[7] = 0;
};
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/PS_COMBAT_HOVER_MASK.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/GS_COMBAT_HOVER_SILHOUETTE.hlsli"
#endif
#if SOURCE_CHARACTER_PROGRAM_GROUP != 0 || (RENDER_PASS_LEAF == 1)
#include "Shader_VtxAnimMeshBinary/PS_COMBAT_HOVER_SILHOUETTE.hlsli"
#endif
