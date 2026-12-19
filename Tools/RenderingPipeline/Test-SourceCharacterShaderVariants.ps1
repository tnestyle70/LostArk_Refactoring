[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Debug',
    [string]$OutputDirectory = '',
    [ValidateSet('All', 'MaterialLightRows', 'PassParity')][string]$Focus = 'All',
    [string]$BaselineDirectory = '',
    [string]$SpecializedBaselineDirectory = '',
    [string]$ShaderDirectory = '',
    [string]$RepositoryRoot = '',
    [string]$MaterialSourcePath = '',
    [ValidatePattern('^$|^\d+\.\d+(\.\d+)?$')][string]$VCToolsVersion = ''
)
$ErrorActionPreference = 'Stop'
$taskRepo = if ($RepositoryRoot) { (Resolve-Path -LiteralPath $RepositoryRoot).Path } else { [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..')) }
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $taskRepo 'out/SourceCharacterShaderVariants'
}
$taskOutput = [IO.Path]::GetFullPath($OutputDirectory)
$taskExpectedRoot = [IO.Path]::GetFullPath((Join-Path $taskRepo 'out')) + [IO.Path]::DirectorySeparatorChar
if (-not $taskOutput.StartsWith($taskExpectedRoot, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'The probe output must remain inside the repository out directory.'
}
New-Item -ItemType Directory -Force -Path $taskOutput | Out-Null
$taskVsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$taskVs = [string](@(& $taskVsWhere -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath) | Select-Object -First 1)
if ([string]::IsNullOrWhiteSpace($taskVs)) { throw 'Visual C++ toolchain was not found.' }
$taskDevCmd = Join-Path $taskVs 'Common7/Tools/VsDevCmd.bat'
$taskEngine = Join-Path $taskRepo "Engine/Bin/$Configuration"
$taskClient = Join-Path $taskRepo "Client/Bin/$Configuration"
$taskRuntime = if ($Configuration -eq 'Debug') { '/MDd /D_DEBUG' } else { '/MD /DNDEBUG' }
$taskSource = Join-Path $PSScriptRoot 'SourceCharacterShaderVariantProbe.cpp'
$taskExecutable = Join-Path $taskOutput 'SourceCharacterShaderVariantProbe.exe'
$taskExtraCompile = ''
$taskEffects = if ($Configuration -eq 'Debug') { 'Effects11d.lib' } else { 'Effects11.lib' }
$taskExtraLibraries = '/LIBPATH:"{0}" {1} d3dcompiler.lib' -f (Join-Path $taskRepo 'Engine/ThirdPartyLib'), $taskEffects
$taskArguments = @($taskOutput)
$taskBaseline = ''
if ($Focus -eq 'PassParity') {
    if (-not $BaselineDirectory) { throw 'PassParity requires BaselineDirectory containing the three owners and 28 SourceGroups per owner.' }
    $taskBaseline = (Resolve-Path -LiteralPath $BaselineDirectory).Path
    if ($taskBaseline.TrimEnd('\') -eq $taskOutput.TrimEnd('\')) { throw 'BaselineDirectory must not be the probe output directory.' }
    $taskArguments += @('--pass-parity', $taskBaseline)
    if ($SpecializedBaselineDirectory) {
        $SpecializedBaselineDirectory = (Resolve-Path -LiteralPath $SpecializedBaselineDirectory).Path
        $taskArguments += $SpecializedBaselineDirectory
    }
}
if ($ShaderDirectory) {
    $ShaderDirectory = (Resolve-Path -LiteralPath $ShaderDirectory).Path
    if ($ShaderDirectory.TrimEnd('\') -eq $taskOutput.TrimEnd('\')) { throw 'ShaderDirectory must not be the probe output directory.' }
}
$taskToolchainArgument = if ($VCToolsVersion) { '-vcvars_ver=' + $VCToolsVersion } else { '' }
if ($Focus -eq 'MaterialLightRows') {
    if ([string]::IsNullOrWhiteSpace($MaterialSourcePath)) { $MaterialSourcePath = Join-Path $taskRepo 'Engine/Private/Material.cpp' }
    $MaterialSourcePath = (Resolve-Path -LiteralPath $MaterialSourcePath).Path
    # CMaterial is internal to Engine, so compile its actual translation unit as
    # the existing light harness does. CShader still comes from the product DLL.
    $taskExtraCompile = '/DSOURCE_MATERIAL_LIGHT_ROW_PROBE /I"{0}" /I"{1}" "{2}"' -f `
        (Join-Path $taskRepo 'Engine/ThirdPartyLib/FMOD/Inc'), (Join-Path $taskRepo 'Engine/ThirdPartyLib/PhysX/Inc'), $MaterialSourcePath
    $taskNativeLibraries = if ($Configuration -eq 'Debug') { 'DirectXTKd.lib assimp-vc143-mtd.lib' } else { 'DirectXTK.lib assimp-vc143-mt.lib' }
    $taskExtraLibraries += ' {0} windowscodecs.lib ole32.lib' -f $taskNativeLibraries
    $taskArguments += '--material-light-rows-only'
}
$taskCommand = 'call "{0}" -no_logo -arch=x64 -host_arch=x64 {9} && cl.exe /nologo /std:c++20 /EHsc /W4 {1} /DUNICODE /D_UNICODE /I"{2}" "{3}" {7} /Fo:"{4}\\" /Fe:"{5}" /link /INCREMENTAL:NO /LIBPATH:"{6}" Engine.lib d3d11.lib dxgi.lib {8}' -f `
    $taskDevCmd, $taskRuntime, (Join-Path $taskRepo 'Engine/Public'), $taskSource, $taskOutput, $taskExecutable, $taskEngine, $taskExtraCompile, $taskExtraLibraries, $taskToolchainArgument
$taskCommand += ' > "{0}" 2>&1' -f (Join-Path $taskOutput 'compile.log')
& $env:COMSPEC /d /s /c $taskCommand
if ($LASTEXITCODE -ne 0) { Get-Content (Join-Path $taskOutput 'compile.log') -Tail 25; throw 'SourceCharacter probe compilation failed.' }

# The executable resolves shaders beside itself. Missing/corrupt-input fixtures
# therefore operate only on these isolated copies, never installed CSOs.
foreach ($taskDirectory in @($taskClient, $taskEngine)) {
    Get-ChildItem -LiteralPath $taskDirectory -Filter '*.dll' | Copy-Item -Destination $taskOutput -Force
}
foreach ($taskStem in @('Shader_VtxAnimMeshBinary', 'Shader_VtxMeshBinary', 'Shader_Deferred')) {
    $taskDirectory = if ($ShaderDirectory) { $ShaderDirectory } elseif ($taskStem -eq 'Shader_Deferred') { $taskEngine } else { $taskClient }
    # Clear only this probe's isolated shader copies so a previous leaf cannot hide a missing input.
    foreach ($taskOld in @(Get-ChildItem -LiteralPath $taskOutput -File -Filter ($taskStem + '*.cso'))) {
        Remove-Item -LiteralPath $taskOld.FullName
    }
    Copy-Item -LiteralPath (Join-Path $taskDirectory ($taskStem + '.cso')) -Destination $taskOutput -Force
    Get-ChildItem -LiteralPath $taskDirectory -Filter ($taskStem + '_*.cso') |
        Copy-Item -Destination $taskOutput -Force
}
$taskPreviousErrorAction = $ErrorActionPreference
$taskCode = -1
try {
    $ErrorActionPreference = 'Continue' # Windows PowerShell wraps expected native stderr failures.
    $global:LASTEXITCODE = -1 # Native invocation updates the global automatic variable, not a local shadow.
    & $taskExecutable @taskArguments *> (Join-Path $taskOutput 'probe.log')
    $taskCode = $global:LASTEXITCODE
}
finally { $ErrorActionPreference = $taskPreviousErrorAction }
Get-Content (Join-Path $taskOutput 'probe.log')
if ($Focus -eq 'PassParity') {
    $taskNumbers = @(Get-Content (Join-Path $taskOutput 'probe.log') | Where-Object { $_.StartsWith('{"passParity":') })
    $taskInputHashes = foreach ($taskInputDirectory in @($taskBaseline, $taskOutput, $SpecializedBaselineDirectory) | Where-Object { $_ }) {
        Get-ChildItem -LiteralPath $taskInputDirectory -Filter 'Shader_*.cso' | Sort-Object Name | ForEach-Object {
            [ordered]@{ directory = $taskInputDirectory; file = $_.Name; sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
        }
    }
    [ordered]@{
        configuration = $Configuration; focus = $Focus; exitCode = $taskCode
        baselineDirectory = $taskBaseline; candidateDirectory = $taskOutput
        specializedBaselineDirectory = $SpecializedBaselineDirectory
        inputs = @($taskInputHashes)
        probeSourceSha256 = (Get-FileHash -LiteralPath $taskSource -Algorithm SHA256).Hash
        paritySourceSha256 = (Get-FileHash -LiteralPath (Join-Path $PSScriptRoot 'SourceCharacterShaderPassParity.inl') -Algorithm SHA256).Hash
        numericResults = if ($taskNumbers.Count) { $taskNumbers[-1] | ConvertFrom-Json } else { $null }
        limits = 'Stored FX11 bytecode and default pass state on headless WARP; no Client, scene appearance, CShader routing exercise, hardware timing or FPS claim. UNAVAILABLE group bodies are excluded, with owner fallback compared separately. Selector PS uses same-ID specialized original-source references; dynamic-original VS/GS/IA/states compare separately. Dynamic versus specialized PS numeric equivalence is not tested here.'
    } | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $taskOutput 'pass-parity-result.json') -Encoding UTF8
}
if ($Focus -eq 'MaterialLightRows') {
    $taskNumbers = @(Get-Content (Join-Path $taskOutput 'probe.log') | Where-Object { $_.StartsWith('{"materialLightRows":') })
    $taskSummary = [ordered]@{
        configuration = $Configuration; focus = $Focus; exitCode = $taskCode
        materialSourcePath = $MaterialSourcePath
        materialSourceSha256 = (Get-FileHash -LiteralPath $MaterialSourcePath -Algorithm SHA256).Hash
        probeSourceSha256 = (Get-FileHash -LiteralPath $taskSource -Algorithm SHA256).Hash
        engineDllSha256 = (Get-FileHash -LiteralPath (Join-Path $taskOutput 'Engine.dll') -Algorithm SHA256).Hash
        numericResults = if ($taskNumbers.Count) { $taskNumbers[-1] | ConvertFrom-Json } else { $null }
        limits = 'Actual Material.cpp and product CShader on headless WARP. Synthetic program81 GBuffer/mip textures; no Client execution, installed scene capture, FPS or hardware GPU timing.'
    }
    $taskSummary | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $taskOutput 'material-light-rows-result.json') -Encoding UTF8
}
if ($taskCode -ne 0) { throw "SourceCharacter probe failed with exit $taskCode." }
