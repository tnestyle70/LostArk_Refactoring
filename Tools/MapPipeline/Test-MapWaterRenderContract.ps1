param()

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path

# 호출 위치 · 스크립트 본문
# 지정한 경로에서 파일 내용을 읽는다.
function Read-RequiredFile([string]$relativePath) {
    $path = Join-Path $root $relativePath
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Missing required file: $relativePath"
    }
    return Get-Content -LiteralPath $path -Raw
}

# 호출 위치 · 스크립트 본문
# $content -notmatch $pattern 조건에서 예외를 발생시켜 이 입력으로 진행하는 것을 막는다.
function Require-Text(
    [string]$content,
    [string]$pattern,
    [string]$message) {
    if ($content -notmatch $pattern) {
        throw $message
    }
}

# 호출 위치 · 스크립트 본문
# $index -le $previous 조건에서 예외를 발생시켜 이 입력으로 진행하는 것을 막는다.
function Require-IncreasingMarkers(
    [string]$content,
    [string[]]$markers,
    [string]$message) {
    $previous = -1
    foreach ($marker in $markers) {
        $index = $content.IndexOf($marker, [StringComparison]::Ordinal)
        if ($index -le $previous) {
            throw "$message Missing or out-of-order marker: $marker"
        }
        $previous = $index
    }
}

$loader = Read-RequiredFile 'Client\Private\Loader.cpp'
$renderLoading = Read-RequiredFile 'Client\Private\Loading_Render.cpp'
$mapObject = Read-RequiredFile 'Client\Private\MapAssetObject.cpp'
$mapRender = Read-RequiredFile 'Client\Private\MapAssetObject_Render.cpp'
$mapBatch = Read-RequiredFile 'Client\Private\MapStaticBatchObject.cpp'
$mapUtils = Read-RequiredFile 'Client\Private\MapAssetRenderUtils.cpp'
$deployProp = Read-RequiredFile 'Client\Private\DeployPropObject.cpp'
$shaderOwner = Read-RequiredFile 'Client\Bin\ShaderFiles\Shader_VtxMeshBinary.hlsl'
$shaderInterface = Read-RequiredFile 'Client\Bin\ShaderFiles\Shader_VtxMeshBinary_Interface.hlsli'
$shaderPasses = Read-RequiredFile 'Client\Bin\ShaderFiles\Shader_VtxMeshBinary_Passes.hlsli'
$waterPixel = Read-RequiredFile 'Client\Bin\ShaderFiles\Shader_VtxMeshBinary\PS_MAIN_WATER.hlsli'

# The physical split preserves the same logical owner, declared inputs, pixel entry and ordered pass table.
Require-Text $shaderOwner '#include\s+"Shader_VtxMeshBinary_Interface\.hlsli"' 'The owner no longer includes its interface.'
Require-Text $shaderOwner '#include\s+"Shader_VtxMeshBinary_Passes\.hlsli"' 'The owner no longer includes its pass table.'
Require-Text $shaderInterface '#include\s+"Shader_VtxMeshBinary/PS_MAIN_WATER\.hlsli"' 'The water function is disconnected from the interface.'
Require-Text $shaderInterface 'BinaryMeshWaterPS\s*=\s*compile\s+ps_5_0\s+PS_MAIN_WATER\(\)' 'The water pixel entry is disconnected.'
Require-Text $shaderPasses 'PixelShader\s*=\s*BinaryMeshWaterPS\s*;' 'The pass table no longer uses the water pixel shader.'

Require-Text $loader 'Ready_StaticMeshShader\(\s*iLevelIndex\s*\)' 'The map loader no longer requests the static mesh shader.'
Require-Text $renderLoading `
    'CLoading::Ready_StaticMeshShader[^{]*\{[^}]*Add_Prototype\([^}]*Prototype_Component_Shader_VtxMeshBinary[^}]*CShader::Create\([^}]*Shader_VtxMeshBinary\.hlsl[^}]*VTXMESH::Elements[^}]*VTXMESH::iNumElements' `
    'The fallback map-object shader prototype no longer resolves to Shader_VtxMeshBinary.hlsl.'
Require-Text $mapObject `
    'CMapAssetObject::Ready_Components[\s\S]*Prototype_Component_Shader_VtxMeshBinary' `
    'CMapAssetObject no longer consumes the fallback VTXMESH shader contract.'
Require-Text $mapBatch `
    'MAP_ASSET_RENDER_MODE::DEFERRED\s*!=\s*desc\.RenderProfile\.renderMode' `
    'Static map batches no longer reject translucent and water render profiles.'
Require-Text $mapUtils `
    'MAP_ASSET_RENDER_MODE::WATER\s*==\s*profile\.renderMode\s*\?\s*15u' `
    'The authored water pass base is not 15.'
Require-Text $deployProp `
    'DEFERRED_EMISSIVE_OVERLAY_PASS\s*=\s*18u' `
    'The Valtan deferred emissive overlay still overlaps water passes 15-17.'

$waterBindings = @(
    'g_WaterOpacity',
    'g_WaterOpacityPower',
    'g_WaterFresnelIntensity',
    'g_WaterFresnelPower',
    'g_WaterScreenDistortionIntensity',
    'g_WaterNormalIntensity',
    'g_WaterDetailNormalIntensity',
    'g_WaterReflectionIntensity',
    'g_WaterDiffuseTiling',
    'g_ElapsedTime',
    'g_WaterDiffuseColor',
    'g_WaterReflectionColor',
    'g_WaterNormalTilingPanning',
    'g_WaterDetailNormalTilingPanning',
    'g_WaterReflectionTilingPanning',
    'g_HasDetailNormalTexture',
    'g_HasReflectionTexture'
)
foreach ($binding in $waterBindings) {
    Require-Text $mapRender `
        ('Bind_(?:RawValue|CamPosition)\(\s*"' + [regex]::Escape($binding) + '"|\{\s*"' + [regex]::Escape($binding) + '"') `
        "CMapAssetObject does not bind $binding."
    Require-Text $shaderInterface `
        ('\b' + [regex]::Escape($binding) + '\b') `
        "Shader_VtxMeshBinary.hlsl does not declare or consume $binding."
}

Require-Text $mapRender `
    'Bind_CamPosition\(\s*m_pShaderCom,\s*"g_vCamPosition"' `
    'Water rendering does not bind the camera position.'
Require-Text $shaderInterface '\bg_vCamPosition\b' `
    'Shader_VtxMeshBinary.hlsl does not own the water camera position.'
Require-Text $waterPixel 'PS_OUT_WATER\s+PS_MAIN_WATER' `
    'The fallback object shader has no water pixel shader.'

Require-IncreasingMarkers $shaderPasses @(
    'pass ShadowBackPass',
    'pass ShadowFrontPass',
    'pass ShadowTwoSidedPass',
    'pass WaterBackPass',
    'pass WaterFrontPass',
    'pass WaterTwoSidedPass',
    'pass DeferredEmissiveOverlayPass'
) 'The fallback object shader pass contract is invalid.'

Write-Host 'Map water render contract: PASS'
