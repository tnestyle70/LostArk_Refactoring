param(
    [string]$OutputDirectory = '',
    [string]$RepositoryRoot = ''
)
$ErrorActionPreference = 'Stop'
if (!$RepositoryRoot) { $RepositoryRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..')) }
if (!$OutputDirectory) { $OutputDirectory = Join-Path $RepositoryRoot 'out/BernModelLowPolyBake' }
$RepositoryRoot = [IO.Path]::GetFullPath($RepositoryRoot)
$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
[IO.Directory]::CreateDirectory($OutputDirectory) | Out-Null
$taskVswhere = Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Microsoft Visual Studio/Installer/vswhere.exe'
$taskVs = & $taskVswhere -latest -prerelease -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$taskVs) { throw 'MSVC installation missing' }
$taskVc = Join-Path $taskVs 'VC/Auxiliary/Build/vcvars64.bat'
$taskToolset = '14.44.35207'
$taskSdk = '10.0.26100.0'
$taskCompiler = Join-Path $taskVs "VC/Tools/MSVC/$taskToolset/bin/Hostx64/x64/cl.exe"
if (!(Test-Path -LiteralPath $taskCompiler)) { throw "Product toolset $taskToolset is required" }
$taskLibrary = Join-Path $RepositoryRoot 'Engine/Bin/Release/Engine.lib'
$taskEngine = Join-Path $RepositoryRoot 'Engine/Bin/Release/Engine.dll'
$taskStore = Join-Path $RepositoryRoot 'Client/Private/Loading_MapLowPoly.cpp'
$taskWrapper = Join-Path $OutputDirectory 'ReleaseStore.cpp'
# Store의 실제 파일을 포함한다. CRT/STL은 먼저 Release 설정으로 읽고 저작 API 부분만 노출한다.
$taskWrapperText = @"
#include "Client_Defines.h"
#include "Engine_Defines.h"
#include "DataJson.h"
#include "Model.h"
#include "RuntimeAssetRoot.h"
#include "StaticModelLowPoly.h"
#include <array>
#include <bcrypt.h>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <system_error>
#define _DEBUG
#include "$($taskStore.Replace('\','/'))"
#undef _DEBUG
"@
[IO.File]::WriteAllText($taskWrapper, $taskWrapperText, [Text.UTF8Encoding]::new($false))
$taskSources = @((Join-Path $PSScriptRoot 'BernModelLowPolyBake.cpp'), $taskWrapper,
    (Join-Path $RepositoryRoot 'Engine/Private/DataParser.cpp'),
    (Join-Path $RepositoryRoot 'Client/Private/RuntimeAssetRoot.cpp'))
$taskInputs = @($taskSources) + @($taskStore, $taskLibrary, $taskEngine,
    (Join-Path $RepositoryRoot 'Client/Public/Loading_MapLowPoly.h'),
    (Join-Path $RepositoryRoot 'Client/Public/DataJson.h'),
    (Join-Path $RepositoryRoot 'Client/Public/RuntimeAssetRoot.h'),
    (Join-Path $RepositoryRoot 'Engine/Public/StaticModelLowPoly.h'),
    (Join-Path $RepositoryRoot 'Engine/Private/StaticModelLowPoly.cpp'),
    (Join-Path $RepositoryRoot 'Engine/Private/StaticModelLowPolyQuality.h'),
    (Join-Path $RepositoryRoot 'Engine/Public/BinaryAsset/BinaryReader.h'),
    (Join-Path $RepositoryRoot 'Engine/Public/BinaryAsset/ModelAssetData.h'))
# 새 codec를 포함한 실제 producer 입력을 receipt에 남긴다. 제품 DLL의 재빌드는 상위 Product 절차가 담당한다.
foreach ($taskCodecRelative in @('Engine/Public/BinaryAsset/LowPolyModelBinary.h',
    'Engine/Private/BinaryAsset/LowPolyModelBinary.cpp',
    'Engine/Private/BinaryAsset/ModelDecoderRegistry.cpp')) {
    $taskCodecPath = Join-Path $RepositoryRoot $taskCodecRelative
    if (Test-Path -LiteralPath $taskCodecPath) { $taskInputs += $taskCodecPath }
}
$taskHashes = @{}
foreach ($taskInput in $taskInputs) { $taskHashes[$taskInput] = (Get-FileHash -LiteralPath $taskInput -Algorithm SHA256).Hash }
$taskSourceArguments = ($taskSources | ForEach-Object { '"' + $_ + '"' }) -join ' '
$taskCommand = ('cl /nologo /std:c++20 /EHsc /utf-8 /W4 /we4996 /wd4251 /wd4828 /wd4819 /O2 /MD /DNDEBUG /D_ITERATOR_DEBUG_LEVEL=0 /DUNICODE /D_UNICODE /I"{0}/Client/Public" /I"{0}/Engine/Public" /I"{0}/EngineSDK/Inc" /I"{0}/Shared/Public" {1} /Fo"{2}/" /Fe"{2}/BernModelLowPolyBake.exe" /link "{3}" bcrypt.lib kernel32.lib' -f $RepositoryRoot,$taskSourceArguments,$OutputDirectory,$taskLibrary)
$taskRunner = Join-Path $OutputDirectory 'build.cmd'
[IO.File]::WriteAllLines($taskRunner, @('@echo off', ('call "' + $taskVc + '" -vcvars_ver=' + $taskToolset + ' ' + $taskSdk),
    'if errorlevel 1 exit /b %errorlevel%', $taskCommand, 'exit /b %errorlevel%'), [Text.UTF8Encoding]::new($false))
& cmd.exe /d /c $taskRunner
if ($LASTEXITCODE -ne 0) { throw "Native model-lowpoly tool compilation failed: $LASTEXITCODE" }
foreach ($taskInput in $taskInputs) {
    if ((Get-FileHash -LiteralPath $taskInput -Algorithm SHA256).Hash -ne $taskHashes[$taskInput]) { throw "Build input changed: $taskInput" }
}
# 실제 제품과 같은 DLL을 출력 폴더에 고정한다. 이 스크립트는 제품 프로젝트를 빌드하거나 Resources를 쓰지 않는다.
$taskDependencies = @(Get-ChildItem -LiteralPath (Join-Path $RepositoryRoot 'Client/Bin/Release') -Filter '*.dll' -File | Where-Object { $_.Name -ne 'Engine.dll' })
$taskDependencies += Get-Item -LiteralPath $taskEngine
$taskReceipts = foreach ($taskDependency in $taskDependencies) {
    $taskDestination = Join-Path $OutputDirectory $taskDependency.Name
    $taskTemporary = $taskDestination + '.copy.tmp'
    $taskHash = (Get-FileHash -LiteralPath $taskDependency.FullName -Algorithm SHA256).Hash
    Copy-Item -LiteralPath $taskDependency.FullName -Destination $taskTemporary -Force
    if ((Get-FileHash -LiteralPath $taskTemporary -Algorithm SHA256).Hash -ne $taskHash -or
        (Get-FileHash -LiteralPath $taskDependency.FullName -Algorithm SHA256).Hash -ne $taskHash) { throw 'Dependency changed during copy' }
    Move-Item -LiteralPath $taskTemporary -Destination $taskDestination -Force
    [PSCustomObject]@{ file=$taskDependency.Name; source=$taskDependency.FullName; sha256=$taskHash }
}
foreach ($taskInput in $taskInputs) {
    if ((Get-FileHash -LiteralPath $taskInput -Algorithm SHA256).Hash -ne $taskHashes[$taskInput]) { throw "Dependency input changed: $taskInput" }
}
$taskReceipt = [PSCustomObject]@{
    schema='lostark.bern-model-lowpoly-tool-build.v1'; configuration='Release'; inputs=$taskHashes; dependencies=$taskReceipts
    toolsetVersion=$taskToolset; windowsSdkVersion=$taskSdk; productProjectsBuilt=$false; gpuDeviceCreated=$false
    compilerSha256=(Get-FileHash -LiteralPath $taskCompiler -Algorithm SHA256).Hash
    executableSha256=(Get-FileHash -LiteralPath (Join-Path $OutputDirectory 'BernModelLowPolyBake.exe') -Algorithm SHA256).Hash
    projectRegistration='Independent MSVC console tool; no Engine/Client vcxproj entry'
}
[IO.File]::WriteAllText((Join-Path $OutputDirectory 'tool-build.json'), ($taskReceipt | ConvertTo-Json -Depth 7), [Text.UTF8Encoding]::new($false))
Write-Output "Built $OutputDirectory/BernModelLowPolyBake.exe"
