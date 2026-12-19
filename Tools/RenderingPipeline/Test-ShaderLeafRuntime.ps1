[CmdletBinding()]
param(
    [string]$RepositoryRoot = '',
    [string]$CandidateRoot = '',
    [string]$OutputDirectory = '',
    [string]$ShaderDirectory = '',
    [ValidateSet('Debug','Release')][string]$Configuration = 'Debug',
    [string]$MeasurementContext = 'Uncontrolled local environment; synthetic CPU timing only.'
)
$ErrorActionPreference = 'Stop'
if (-not $RepositoryRoot) {
    $probeSearchDirectory = [IO.DirectoryInfo]::new($PSScriptRoot)
    while ($probeSearchDirectory -and -not ((Test-Path -LiteralPath (Join-Path $probeSearchDirectory.FullName 'AGENTS.md')) -and
        (Test-Path -LiteralPath (Join-Path $probeSearchDirectory.FullName 'Engine/Public/Shader.h')))) { $probeSearchDirectory = $probeSearchDirectory.Parent }
    if (-not $probeSearchDirectory) { throw 'RepositoryRoot could not be discovered. Pass it explicitly.' }
    $RepositoryRoot = $probeSearchDirectory.FullName
}
$probeRepo = (Resolve-Path -LiteralPath $RepositoryRoot).Path
# candidate/Tools에 있으면 candidate, 정식 Tools에 있으면 제품 소스를 기본으로 검사한다.
if (-not $CandidateRoot) { $CandidateRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..')) }
if (-not $OutputDirectory) { $OutputDirectory = Join-Path $probeRepo ('out/ShaderLeafRuntime/' + $Configuration + $(if($ShaderDirectory){'/production'}else{''})) }
$probeCandidate = (Resolve-Path -LiteralPath $CandidateRoot).Path
$probeOutput = [IO.Path]::GetFullPath($OutputDirectory)
$probeAllowed = [IO.Path]::GetFullPath((Join-Path $probeRepo 'out')) + [IO.Path]::DirectorySeparatorChar
if (-not $probeOutput.StartsWith($probeAllowed, [StringComparison]::OrdinalIgnoreCase)) { throw 'Output must remain under repository out.' }
$probeOwnershipMarker = Join-Path $probeOutput '.shader-leaf-runtime-owned'
if ((Test-Path -LiteralPath $probeOutput) -and -not (Test-Path -LiteralPath $probeOwnershipMarker) -and
    @(Get-ChildItem -LiteralPath $probeOutput -Force).Count -gt 0) { throw 'Output contains files from another run/tool. Use a new empty output directory.' }
New-Item -ItemType Directory -Force -Path $probeOutput | Out-Null
[IO.File]::WriteAllText($probeOwnershipMarker, 'ShaderLeafRuntimeProbe isolated generated fixtures; do not use as product output.')
# 같은 owned 디렉터리의 지난 성공을 이번 실패의 결과로 오인하지 않게 실행 상태를 먼저 기록한다.
[ordered]@{schema='lostark.shader-leaf-runtime.v1';state='preparing';startedUtc=[DateTime]::UtcNow.ToString('o')} |
    ConvertTo-Json | Set-Content -LiteralPath (Join-Path $probeOutput 'result.json') -Encoding utf8
$probeHeaders = Join-Path $probeOutput 'include'
New-Item -ItemType Directory -Force -Path $probeHeaders | Out-Null
Get-ChildItem -LiteralPath (Join-Path $probeRepo 'Engine/Public') | Copy-Item -Destination $probeHeaders -Recurse -Force
Copy-Item -LiteralPath (Join-Path $probeRepo 'Shared/Public/Shared_Macros.h') -Destination $probeHeaders -Force
$probeUtf8 = [Text.UTF8Encoding]::new($false)
[Text.Encoding]::RegisterProvider([Text.CodePagesEncodingProvider]::Instance)
$probeStrictUtf8 = [Text.UTF8Encoding]::new($false,$true)
# 제품 헤더의 인코딩은 유지한다. /utf-8로 빌드하는 이 격리 복사본만 개별 판독해 변환한다.
foreach($probeHeaderFile in (Get-ChildItem -LiteralPath $probeHeaders -Recurse -File | Where-Object { $_.Extension -in @('.h','.hpp','.inl') })) {
    $probeHeaderBytes=[IO.File]::ReadAllBytes($probeHeaderFile.FullName)
    try { $probeDecodedHeader=$probeStrictUtf8.GetString($probeHeaderBytes) }
    catch [Text.DecoderFallbackException] { $probeDecodedHeader=[Text.Encoding]::GetEncoding(949).GetString($probeHeaderBytes) }
    [IO.File]::WriteAllText($probeHeaderFile.FullName,$probeDecodedHeader,$probeUtf8)
}
$probeHeaderSource = Join-Path $probeCandidate 'Engine/Public/Shader.h'
$probeHeaderBytes = [IO.File]::ReadAllBytes($probeHeaderSource)
try { $probeHeaderText = $probeStrictUtf8.GetString($probeHeaderBytes) }
catch [Text.DecoderFallbackException] { $probeHeaderText = [Text.Encoding]::GetEncoding(949).GetString($probeHeaderBytes) }
if (([regex]::Matches($probeHeaderText, 'class ENGINE_DLL CShader')).Count -ne 1) { throw 'CShader import boundary was not found exactly once.' }
[IO.File]::WriteAllText((Join-Path $probeHeaders 'Shader.h'), $probeHeaderText.Replace('class ENGINE_DLL CShader','class CShader'), $probeUtf8)
$probeCppSource = Join-Path $probeCandidate 'Engine/Private/Shader.cpp'
$probeCppBytes = [IO.File]::ReadAllBytes($probeCppSource)
try { $probeCppText = $probeStrictUtf8.GetString($probeCppBytes) }
catch [Text.DecoderFallbackException] { $probeCppText = [Text.Encoding]::GetEncoding(949).GetString($probeCppBytes) }
$probeCppCopy = Join-Path $probeOutput 'CandidateShader.cpp'
[IO.File]::WriteAllText($probeCppCopy, $probeCppText, $probeUtf8)
$probeVsWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$probeVs = [string](@(& $probeVsWhere -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath) | Select-Object -First 1)
if (-not $probeVs) { throw 'Visual Studio C++ tools not found.' }
$probeDevCmd = Join-Path $probeVs 'Common7/Tools/VsDevCmd.bat'
$probeSource = Join-Path $PSScriptRoot 'ShaderLeafRuntimeProbe.cpp'
$probeExe = Join-Path $probeOutput 'ShaderLeafRuntimeProbe.exe'
$probeEngine = Join-Path $probeRepo "Engine/Bin/$Configuration"
$probeClient = Join-Path $probeRepo "Client/Bin/$Configuration"
$probeRuntime = if ($Configuration -eq 'Debug') { '/MDd /D_DEBUG' } else { '/MD /DNDEBUG' }
$probeEffects = if ($Configuration -eq 'Debug') { 'Effects11d.lib' } else { 'Effects11.lib' }
$probeCompile = 'call "{0}" -no_logo -arch=x64 -host_arch=x64 && cl.exe /nologo /std:c++20 /EHsc /W4 /utf-8 {1} /DUNICODE /D_UNICODE /I"{2}" "{3}" "{4}" /Fo:"{5}\\" /Fe:"{6}" /link /INCREMENTAL:NO /LIBPATH:"{7}" /LIBPATH:"{8}" Engine.lib {9} d3d11.lib dxgi.lib d3dcompiler.lib psapi.lib' -f $probeDevCmd,$probeRuntime,$probeHeaders,$probeSource,$probeCppCopy,$probeOutput,$probeExe,$probeEngine,(Join-Path $probeRepo 'Engine/ThirdPartyLib'),$probeEffects
$probeCompile += ' > "{0}" 2>&1' -f (Join-Path $probeOutput 'compile.log')
& $env:COMSPEC /d /s /c $probeCompile
if ($LASTEXITCODE -ne 0) { Get-Content -LiteralPath (Join-Path $probeOutput 'compile.log') -Tail 35; throw 'CShader runtime probe compilation failed.' }
foreach ($probeDllDirectory in @($probeClient,$probeEngine)) {
    Get-ChildItem -LiteralPath $probeDllDirectory -Filter '*.dll' -File | Copy-Item -Destination $probeOutput -Force
}
# 과거 실행의 CSO가 이번 입력 집합에서 누락된 파일을 대신하지 않게 owned 출력의 파일만 비운다.
# 비재귀 삭제이며 source/제품 디렉터리는 이 경로에 들어올 수 없다.
Get-ChildItem -LiteralPath $probeOutput -Filter '*.cso' -File | ForEach-Object {
    if(-not $_.FullName.StartsWith($probeAllowed,[StringComparison]::OrdinalIgnoreCase)) { throw 'Generated CSO escaped the allowed output directory.' }
    Remove-Item -LiteralPath $_.FullName -Force
}
$probeInputShaderHashes = @()
if($ShaderDirectory) {
    $probeShaderInput = (Resolve-Path -LiteralPath $ShaderDirectory).Path
    if([string]::Equals($probeShaderInput,$probeOutput,[StringComparison]::OrdinalIgnoreCase)) { throw 'Shader input and output must differ.' }
    $probeInputShaderHashes = @(Get-ChildItem -LiteralPath $probeShaderInput -Filter '*.cso' -File | Sort-Object Name | ForEach-Object {
        $probeInputHash=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
        $probeCopiedShader=Join-Path $probeOutput $_.Name
        Copy-Item -LiteralPath $_.FullName -Destination $probeCopiedShader -Force
        if((Get-FileHash -LiteralPath $probeCopiedShader -Algorithm SHA256).Hash -ne $probeInputHash) { throw 'Shader input changed during snapshot copy.' }
        [ordered]@{file=$_.Name;bytes=$_.Length;sha256=$probeInputHash}
    })
    if(-not $probeInputShaderHashes.Count) { throw 'Shader input contains no CSOs.' }
}
$probeStart = [DateTime]::UtcNow
$probeInfo = [Diagnostics.ProcessStartInfo]::new()
$probeInfo.FileName = $probeExe
$probeInfo.ArgumentList.Add($probeOutput)
if($ShaderDirectory) { $probeInfo.ArgumentList.Add('--production') }
$probeInfo.WorkingDirectory = $probeOutput
$probeInfo.UseShellExecute = $false
$probeInfo.CreateNoWindow = $true
$probeInfo.RedirectStandardOutput = $true
$probeInfo.RedirectStandardError = $true
$probeProcess = [Diagnostics.Process]::new()
$probeProcess.StartInfo = $probeInfo
if (-not $probeProcess.Start()) { throw 'Probe process did not start.' }
$probeReadOut = $probeProcess.StandardOutput.ReadToEndAsync()
$probeReadError = $probeProcess.StandardError.ReadToEndAsync()
$probeProcess.WaitForExit()
$probeOut = $probeReadOut.GetAwaiter().GetResult()
$probeError = $probeReadError.GetAwaiter().GetResult()
[IO.File]::WriteAllText((Join-Path $probeOutput 'probe.stdout.txt'),$probeOut,$probeUtf8)
[IO.File]::WriteAllText((Join-Path $probeOutput 'probe.stderr.txt'),$probeError,$probeUtf8)
$probeNumbers = @($probeOut -split "`r?`n" | Where-Object { $_.StartsWith('{"shaderLeafRuntime":') -or $_.StartsWith('{"shaderLeafProduction":') })
$probeOwnerResults = @($probeOut -split "`r?`n" | Where-Object { $_.StartsWith('{"productionOwner":') } | ForEach-Object { ($_ | ConvertFrom-Json).productionOwner })
$probeResult = [ordered]@{
    schema='lostark.shader-leaf-runtime.v1'; state='completed'; configuration=$Configuration
    measurementContext=$MeasurementContext
    mode=if($ShaderDirectory){'production-cso'}else{'synthetic'}
    shaderInputDirectory=if($ShaderDirectory){$probeShaderInput}else{$null}
    shaderInputHashes=$probeInputShaderHashes
    startedUtc=$probeStart.ToString('o'); finishedUtc=[DateTime]::UtcNow.ToString('o'); exitCode=$probeProcess.ExitCode
    shaderCppSha256=(Get-FileHash -LiteralPath $probeCppSource -Algorithm SHA256).Hash
    shaderHeaderSha256=(Get-FileHash -LiteralPath $probeHeaderSource -Algorithm SHA256).Hash
    probeCppSha256=(Get-FileHash -LiteralPath $probeSource -Algorithm SHA256).Hash
    engineDllSha256=(Get-FileHash -LiteralPath (Join-Path $probeOutput 'Engine.dll') -Algorithm SHA256).Hash
    compileCommand=$probeCompile
    numericResult=if($probeNumbers.Count){$probeNumbers[-1] | ConvertFrom-Json}else{$null}
    productionOwners=$probeOwnerResults
    fixtureHashes=@(Get-ChildItem -LiteralPath $probeOutput -Filter '*.cso' -File | Sort-Object Name | ForEach-Object { [ordered]@{file=$_.Name;bytes=$_.Length;sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash} })
    limits='Selected CShader source compiled into an isolated executable; other Engine services imported from the installed Engine.dll. Benchmarks use one owner plus one leaf and cannot predict a production owner with many leaves. Tiny synthetic FX and headless WARP only. No installed shader output or tlog, Client/UI, game visual quality, hardware GPU timing or FPS claim. Process private-byte readings include allocator/driver/cache and ordered test history.'
}
$probeResult | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $probeOutput 'result.json') -Encoding utf8
Write-Output $probeOut
if($probeError){Write-Output $probeError}
if($probeProcess.ExitCode -ne 0){throw "CShader runtime probe failed with exit $($probeProcess.ExitCode)."}
