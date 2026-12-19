param(
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [string]$OutputDirectory = '',
    [string]$RepositoryRoot = ''
)
$ErrorActionPreference = 'Stop'
if (!$RepositoryRoot) { $RepositoryRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..')) }
if (!$OutputDirectory) { $OutputDirectory = Join-Path $RepositoryRoot 'out/BernStaticLodBake' }
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
[IO.Directory]::CreateDirectory($OutputDirectory) | Out-Null
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $vswhere -latest -prerelease -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'MSVC installation missing' }
$devcmd = Join-Path $vs 'VC/Auxiliary/Build/vcvars64.bat'
# Engine과 STL/DLL ABI를 공유하므로 VS 최신 기본 toolset을 선택하지 않는다.
# 현재 Product 정본과 같은 x64 compiler 및 Windows SDK를 명시한다.
$toolsetVersion = '14.44.35207'
$windowsSdkVersion = '10.0.26100.0'
$compiler = Join-Path $vs "VC/Tools/MSVC/$toolsetVersion/bin/Hostx64/x64/cl.exe"
if (!(Test-Path -LiteralPath $devcmd) -or !(Test-Path -LiteralPath $compiler)) {
    throw "Product MSVC toolset $toolsetVersion is required"
}
$source = Join-Path $PSScriptRoot 'BernStaticLodBake.cpp'
$engineLib = Join-Path $RepositoryRoot "Engine/Bin/$Configuration/Engine.lib"
if (!(Test-Path -LiteralPath $engineLib)) { throw 'Build matching Engine product before building this tool' }
$engineDll = Join-Path $RepositoryRoot "Engine/Bin/$Configuration/Engine.dll"
if (!(Test-Path -LiteralPath $engineDll)) { throw 'Matching Engine.dll is required' }
# v6 구조체를 읽는 도구이므로 컴파일 도중 DLL/헤더가 바뀌면 완료 영수증을 만들지 않는다.
# 독립 cl 진입점이며 Engine/Client 프로젝트에 도구 main을 등록하지 않는다.
$inputs = @($source, $engineLib, $engineDll,
    (Join-Path $RepositoryRoot 'Engine/Public/Model.h'),
    (Join-Path $RepositoryRoot 'Engine/Public/MeshLod.h'))
$inputHashes = @{}
foreach ($inputPath in $inputs) {
    $inputHashes[$inputPath] = (Get-FileHash -LiteralPath $inputPath -Algorithm SHA256).Hash
}
$mode = if ($Configuration -eq 'Debug') { '/Od /MDd /D_DEBUG' } else { '/O2 /MD /DNDEBUG' }
$lines = @(
    '@echo off',
    "call `"$devcmd`" -vcvars_ver=$toolsetVersion $windowsSdkVersion",
    'if errorlevel 1 exit /b %errorlevel%',
    "cl /nologo /std:c++20 /EHsc /utf-8 /W4 /wd4251 /wd4828 /wd4819 $mode /DUNICODE /D_UNICODE /I`"$RepositoryRoot/Engine/Public`" `"$source`" /Fo`"$OutputDirectory/BernStaticLodBake.obj`" /Fe`"$OutputDirectory/BernStaticLodBake.exe`" /link `"$engineLib`" bcrypt.lib kernel32.lib",
    'exit /b %errorlevel%'
)
$runner = Join-Path $OutputDirectory 'build.cmd'
[IO.File]::WriteAllText($runner, ($lines -join "`r`n"), [Text.UTF8Encoding]::new($false))
& cmd.exe /d /c $runner
if ($LASTEXITCODE -ne 0) { throw "Native bake tool build failed: $LASTEXITCODE" }
foreach ($inputPath in $inputs) {
    if ((Get-FileHash -LiteralPath $inputPath -Algorithm SHA256).Hash -ne $inputHashes[$inputPath]) {
        throw "Build input changed concurrently: $inputPath"
    }
}
# 실행 파일 옆에 같은 구성의 제품 의존성을 고정해 다른 PATH의 Engine을 로드하지 않는다.
$runtime = Join-Path $RepositoryRoot "Client/Bin/$Configuration"
$dependencies = @(Get-ChildItem -LiteralPath $runtime -Filter '*.dll' -File | Where-Object { $_.Name -ne 'Engine.dll' })
$dependencies += Get-Item -LiteralPath $engineDll
$receipts = foreach ($file in $dependencies) {
    $destination = Join-Path $OutputDirectory $file.Name
    Copy-Item -LiteralPath $file.FullName -Destination $destination -Force
    $before = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
    $after = (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash
    if ($before -ne $after) { throw "Dependency copy mismatch: $($file.Name)" }
    [PSCustomObject]@{File=$file.Name; Source=$file.FullName; SHA256=$after}
}
[IO.File]::WriteAllText((Join-Path $OutputDirectory 'dependencies.json'), ($receipts | ConvertTo-Json -Depth 4), [Text.UTF8Encoding]::new($false))
foreach ($inputPath in $inputs) {
    if ((Get-FileHash -LiteralPath $inputPath -Algorithm SHA256).Hash -ne $inputHashes[$inputPath]) {
        throw "Build input changed during dependency copy: $inputPath"
    }
}
$toolReceipt = [PSCustomObject]@{
    schema = 'lostark.bern-static-lod-tool-build'; version = 2; codecVersion = 6
    configuration = $Configuration; inputs = $inputHashes; dependencies = $receipts
    toolsetVersion = $toolsetVersion; windowsSdkVersion = $windowsSdkVersion
    compilerPath = $compiler; compilerSha256 = (Get-FileHash -LiteralPath $compiler -Algorithm SHA256).Hash
    executableSha256 = (Get-FileHash -LiteralPath (Join-Path $OutputDirectory 'BernStaticLodBake.exe') -Algorithm SHA256).Hash
    projectRegistration = 'Independent MSVC console tool; no Engine/Client vcxproj entry'
}
[IO.File]::WriteAllText((Join-Path $OutputDirectory 'tool-build.json'), ($toolReceipt | ConvertTo-Json -Depth 6), [Text.UTF8Encoding]::new($false))
Write-Output "Built $OutputDirectory/BernStaticLodBake.exe with matching Engine/runtime DLLs and dependencies.json."
