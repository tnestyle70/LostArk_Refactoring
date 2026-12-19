[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('Client', 'Server', 'KoukuSaydon')]
    [string]$Owner,
    [string]$ResourceRoot = '',
    [uint32]$ExpectedKoukuSaydonSourceRevision = 0,
    [ValidateRange(100, 3600000)]
    [int]$LockTimeoutMilliseconds = 300000,
    [string]$PythonPath = ''
)

$ErrorActionPreference = 'Stop'
# Publishers pipe native tool output (git, python) that is UTF-8 and can
# carry this repository's non-ASCII path. Under msbuild the console is the
# ANSI code page, which corrupts that output before ConvertFrom-Json or
# GetFullPath ever sees it, so the whole owner process decodes as UTF-8.
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
$OutputEncoding = [Text.UTF8Encoding]::new($false)
$repositoryRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if ([string]::IsNullOrWhiteSpace($ResourceRoot)) {
    $ResourceRoot = Join-Path $repositoryRoot 'Client\Bin\Resources'
}
else {
    $ResourceRoot = [IO.Path]::GetFullPath($ResourceRoot)
}
. (Join-Path $PSScriptRoot 'PipelinePython.ps1')
$python = Resolve-PipelinePython -RepositoryRoot $repositoryRoot -PythonPath $PythonPath
$receiptRoot = Join-Path $repositoryRoot 'out\BuildPipeline\receipts'
$modulePath = Join-Path $PSScriptRoot 'BuildDomainPipeline.psm1'
$manifestPath = Join-Path $PSScriptRoot 'BuildDomains.json'
Import-Module $modulePath -Force
$manifest = Read-BuildDomainManifest $manifestPath
if (Test-Path -LiteralPath (Join-Path $repositoryRoot 'Data/Catalog') -PathType Container) {
    $catalogDomains = switch ($Owner) {
        'KoukuSaydon' { @('Cinematics','Rendering','Effects','Bosses','Retail') }
        'Client' { @('Animation','Cinematics','Equipment','Rendering','Effects','Characters','Residents','Sound') }
        'Server' { @('Characters','Combat','Monsters','Bosses','Retail','Vehicles','Items','Titles','Residents') }
    }
    $catalogArguments = @('--ready')
    foreach ($entry in $catalogDomains) { $catalogArguments += @('--domain', $entry) }
    & $python -B -X utf8 (Join-Path $repositoryRoot 'Tools/ReadableData/catalog.py') @catalogArguments
    if ($LASTEXITCODE -ne 0) { throw "Save Data / Catalog before publishing $Owner." }
}

# 호출 위치 · 스크립트 본문
# JSON 입력을 PowerShell 객체로 해석한다.
function Assert-KoukuSaydonSourceRevision([string]$Phase) {
    if ($Owner -ne 'KoukuSaydon' -or
        $ExpectedKoukuSaydonSourceRevision -eq 0) {
        return
    }
    $sourcePath = Join-Path $repositoryRoot `
        'Data\KoukuSaydon\KoukuSaydonComposition.json'
    $split = Join-Path $repositoryRoot 'Data\Bosses\KoukuSaydon'
    try {
        if (Test-Path -LiteralPath $split) {
            $active = Get-Content -LiteralPath (Join-Path $split 'Active.json') -Raw -Encoding UTF8 | ConvertFrom-Json
            if ($active.schema -cne 'lostark.kouku.authoring.v1' -or [uint32]$active.revision -ne $ExpectedKoukuSaydonSourceRevision) {
                throw 'Unexpected KoukuSaydon authoring generation.'
            }
            $name = "Revision_$([uint32]$active.revision)"
            if ($active.PSObject.Properties.Name -contains 'edition' -and [uint32]$active.edition -ne 1) {
                $name += "_$([uint32]$active.edition)"
            }
            $sourcePath = Join-Path $split "$name\_internal\Bindings.json"
            $source = (Get-Content -LiteralPath $sourcePath -Raw -Encoding UTF8 | ConvertFrom-Json).header
        } else {
            $source = Get-Content -LiteralPath $sourcePath -Raw -Encoding UTF8 |
                ConvertFrom-Json
        }
    }
    catch {
        throw "STALE_REVISION: KoukuSaydon source is unreadable during ${Phase}: $($_.Exception.Message)"
    }
    if ([string]$source.schema -cne 'lostark.kouku-saydon-composition' -or
        [uint32]$source.formatVersion -notin @(1, 2, 3) -or
        [uint32]$source.revision -ne $ExpectedKoukuSaydonSourceRevision) {
        throw "STALE_REVISION: expected KoukuSaydon source revision $ExpectedKoukuSaydonSourceRevision during ${Phase}, found $($source.revision)."
    }
}
# Explicit runtime-data generation; compilation does not call this by default.
# Pure validation domains are selected by diagnostic profiles, not publishers.
$domainIds = if ($Owner -eq 'Client') {
    @(
        'koukusaydon.product',
        'map.koukusaydon',
        'composition.presentation',
        'world.gameplay',
        'navigation'
    )
}
elseif ($Owner -eq 'KoukuSaydon') {
    @(
        'koukusaydon.product',
        'map.koukusaydon',
        'world.gameplay',
        'gameplay.balance'
    )
}
else {
    @(
        'koukusaydon.product',
        'world.gameplay',
        'navigation',
        'world.destruction',
        'world.pickups',
        'gameplay.balance',
        'items.catalog',
        'vehicles.profiles',
        'honortitles.catalog',
        'valtan.rewards'
    )
}

# 대표 호출 위치 · 스크립트 본문
# JSON 입력을 PowerShell 객체로 해석한다.
function Get-OwnerBuildDomain([string]$Id) {
    $domain = Get-BuildDomainById $manifest $Id
    if ($Owner -ne 'KoukuSaydon' -or $Id -ne 'world.gameplay') { return $domain }
    # Use the same world publisher and codec, with only this encounter's outputs.
    # Its action/output fingerprint distinguishes this receipt from an all-world run.
    $scoped = $domain | ConvertTo-Json -Depth 30 | ConvertFrom-Json
    $scoped.action.arguments = @($scoped.action.arguments) + @('-WorldId', 'KOUKUSAYDON_ARENA')
    $scoped.outputs = @(
        'Server/Bin/DataFiles/World/KOUKUSAYDON_ARENA.worldbootstrap',
        'Server/Bin/DataFiles/World/KOUKUSAYDON_ARENA.spawngroupsbootstrap',
        'Server/Bin/DataFiles/World/KOUKUSAYDON_ARENA.encounterpropsbootstrap',
        'Client/Bin/DataFiles/World/KOUKUSAYDON_ARENA.npcpresentation.json',
        'Client/Bin/DataFiles/World/KOUKUSAYDON_ARENA.stagemarkers.json',
        'Client/Bin/DataFiles/World/LV_LUT_MIDNIGHTC_ED.viewer.world.json',
        'Client/Bin/DataFiles/World/SequenceViewer.labels.json'
    )
    $scoped.requiredOutputPatterns = @(
        'Server/Bin/DataFiles/World/KOUKUSAYDON_ARENA.worldbootstrap',
        'Client/Bin/DataFiles/World/KOUKUSAYDON_ARENA.npcpresentation.json',
        'Client/Bin/DataFiles/World/KOUKUSAYDON_ARENA.stagemarkers.json',
        'Client/Bin/DataFiles/World/LV_LUT_MIDNIGHTC_ED.viewer.world.json',
        'Client/Bin/DataFiles/World/SequenceViewer.labels.json'
    )
    return $scoped
}

# 호출 위치 · 스크립트 본문
# 지정한 경로의 파일 또는 하위 항목을 열거한다.
function Get-KoukuPublishTransactionPaths {
    $paths = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($domainId in $domainIds) {
        $domain = Get-OwnerBuildDomain $domainId
        foreach ($pattern in @($domain.outputs)) {
            $joined = Join-Path $repositoryRoot ([string]$pattern)
            $parent = [IO.Path]::GetFullPath((Split-Path -Parent $joined))
            $candidate = Join-Path $parent (Split-Path -Leaf $joined)
            if (-not $parent.StartsWith($repositoryRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
                throw "Publish transaction output escapes the repository: $candidate"
            }
            if ([Management.Automation.WildcardPattern]::ContainsWildcardCharacters($candidate)) {
                foreach ($file in @(Get-ChildItem -Path $candidate -File -ErrorAction SilentlyContinue)) {
                    $null = $paths.Add($file.FullName)
                }
            }
            else { $null = $paths.Add($candidate) }
        }
        $null = $paths.Add((Join-Path $receiptRoot "$domainId.receipt.json"))
    }
    return $paths
}

# Every domain-owner invocation shares this lock so Client/Server publication
# cannot replace a file while the Kouku pattern/world/balance transaction is rolling back.
$ownerTimer = [Diagnostics.Stopwatch]::StartNew()
Write-Host "Runtime publish ${Owner}: waiting for owner lock"
$ownerLock = Enter-BuildExclusiveLock (Join-Path $receiptRoot 'locks\runtime-owner.lock') `
    $LockTimeoutMilliseconds 'runtime domain owner'
Write-Host "Runtime publish ${Owner}: owner lock acquired after $($ownerTimer.ElapsedMilliseconds) ms"
$ownerState = 'FAIL'
$backups = @{}
$transactionId = [Guid]::NewGuid().ToString('N')
$backupDirectory = Join-Path $receiptRoot "transactions\kouku-$transactionId"
$preserveBackups = $false
$pipelineOriginalPath = [Environment]::GetEnvironmentVariable('PATH', 'Process')
try {
    # 도메인과 하위 PowerShell publisher가 실제 해석기 경로를 상속한다. 사용자/시스템 PATH는 건드리지 않는다.
    [Environment]::SetEnvironmentVariable('PATH',
        ((Split-Path -Parent $python) + [IO.Path]::PathSeparator + $pipelineOriginalPath), 'Process')
    if ($Owner -eq 'KoukuSaydon') {
        [IO.Directory]::CreateDirectory($backupDirectory) | Out-Null
        foreach ($path in @(Get-KoukuPublishTransactionPaths)) {
            $backup = $null
            if ([IO.File]::Exists($path)) {
                $backup = Join-Path $backupDirectory "$($backups.Count).$([IO.Path]::GetFileName($path)).rollback"
                $backups[$path] = $backup
                [IO.File]::Copy($path, $backup, $false)
            }
            $backups[$path] = $backup
        }
    }
    try {
        foreach ($domainId in $domainIds) {
            Write-Host "Build domain $domainId for ${Owner}: START (total $($ownerTimer.ElapsedMilliseconds) ms)"
            Assert-KoukuSaydonSourceRevision "domain $domainId start"
            $domain = Get-OwnerBuildDomain $domainId
            $result = Invoke-BuildDomain $repositoryRoot $domain $ResourceRoot `
                $receiptRoot -LockTimeoutMilliseconds $LockTimeoutMilliseconds
            $state = if ($result.reused) { 'REUSED' } else { 'PASS' }
            Write-Host "Build domain $domainId for ${Owner}: $state in $($result.elapsedMs) ms"
            Assert-KoukuSaydonSourceRevision "domain $domainId completion"
        }
        # Explicit client publication also refreshes derived documents if the domain
        # receipts were reused. A normal Product build never runs this publisher.
        if ($Owner -eq 'Client') {
            $documentBuilder = Join-Path $repositoryRoot 'Tools\RuntimeData\build_runtime_documents.py'
            & $python -I -B -X utf8 $documentBuilder --batch all --workers 2
            if ($LASTEXITCODE -ne 0) {
                throw "Client runtime document publication failed ($LASTEXITCODE)."
            }
        }
        $ownerState = 'PASS'
    }
    catch {
        $publishError = $_
        if ($Owner -eq 'KoukuSaydon') {
            $restoreErrors = [Collections.Generic.List[string]]::new()
            $restorePaths = @(Get-KoukuPublishTransactionPaths) + @($backups.Keys)
            foreach ($path in @($restorePaths | Select-Object -Unique)) {
                try {
                    $resolved = [IO.Path]::GetFullPath($path)
                    if (-not $resolved.StartsWith($repositoryRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
                        throw "Rollback path escapes the repository: $resolved"
                    }
                    $backup = $backups[$path]
                    if ($null -eq $backup) {
                        if ([IO.File]::Exists($resolved)) { [IO.File]::Delete($resolved) }
                    }
                    else {
                        $staged = "$resolved.koukupublish.$transactionId.restore"
                        $discarded = "$resolved.koukupublish.$transactionId.discard"
                        [IO.File]::Copy($backup, $staged, $true)
                        try {
                            if ([IO.File]::Exists($resolved)) { [IO.File]::Replace($staged, $resolved, $discarded, $true) }
                            else { [IO.File]::Move($staged, $resolved) }
                        }
                        finally {
                            if ([IO.File]::Exists($staged)) { [IO.File]::Delete($staged) }
                            if ([IO.File]::Exists($discarded)) { [IO.File]::Delete($discarded) }
                        }
                    }
                }
                catch { $restoreErrors.Add("${path}: $($_.Exception.Message)") }
            }
            if ($restoreErrors.Count -gt 0) {
                $preserveBackups = $true
                throw "KoukuSaydon publication failed: $publishError. Rollback incomplete; backups preserved in ${backupDirectory}: $($restoreErrors -join '; ')"
            }
            Write-Host 'KoukuSaydon publication failed; previous Product files, Server data and receipts restored.'
        }
        throw $publishError
    }
}
finally {
    try {
        if (-not $preserveBackups) {
            foreach ($backup in $backups.Values) {
                if ($null -ne $backup -and [IO.File]::Exists($backup)) { [IO.File]::Delete($backup) }
            }
            if ([IO.Directory]::Exists($backupDirectory)) { [IO.Directory]::Delete($backupDirectory, $false) }
        }
    }
    catch { Write-Warning "Publish transaction backup cleanup failed in ${backupDirectory}: $($_.Exception.Message)" }
    finally {
        [Environment]::SetEnvironmentVariable('PATH', $pipelineOriginalPath, 'Process')
        $ownerLock.Dispose()
        $ownerTimer.Stop()
        Write-Host "Runtime publish ${Owner}: $ownerState in $($ownerTimer.ElapsedMilliseconds) ms"
    }
}
