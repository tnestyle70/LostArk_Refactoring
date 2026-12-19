#Requires -Version 5.1
<#
.SYNOPSIS
실측한 DimensionMaster 탑승자 애니메이션 원본 여섯 개를 설치한다.
.DESCRIPTION
압축을 푼 패치에서 기존 복구 기록과 Resources 페이로드를 함께 둔 채 실행한다.
ResourceRoot에는 Client가 현재 사용하는 Resources 폴더를
지정한다. 실행 파일, 본체 모델, 렌더링 옵션과 나머지 리소스는 그대로 둔다.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateNotNullOrEmpty()]
    [string]$ResourceRoot,
    [switch]$CheckOnly
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# 호출 위치 · 스크립트 본문
# 상위 경로와 하위 항목을 결합한다.
function Get-PlainFile([string]$Root, [string]$Relative) {
    # 호출자는 허용 목록에 있는 정확한 상대 경로를 전달한다. 페이로드나
    # 대상이 루트 밖으로 교체 경로를 돌릴 수 있어 링크를 거부한다.
    $cursor = $Root
    foreach ($segment in $Relative.Split('/')) {
        $cursor = Join-Path $cursor $segment
        $item = Get-Item -LiteralPath $cursor -Force
        if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
            throw "Linked resource paths are not supported: $cursor"
        }
    }
    if ($item.PSIsContainer) { throw "Expected a file: $cursor" }
    return $item.FullName
}

# 대표 호출 위치 · 스크립트 본문
# 본문에서 [BitConverter]의 문자열 표현을 얻는다.
function Get-Hash([string]$Path) {
    $stream = [IO.File]::Open($Path, 'Open', 'Read', 'Read, Delete')
    $sha256 = [Security.Cryptography.SHA256]::Create()
    try {
        return [BitConverter]::ToString($sha256.ComputeHash($stream)).Replace('-', '').ToLowerInvariant()
    } finally {
        $sha256.Dispose()
        $stream.Dispose()
    }
}

# 호출 위치 · 스크립트 본문
# (Get-Hash $Path) -cne $Expected 조건에서 예외를 발생시켜 이 입력으로 진행하는 것을 막는다.
function Assert-Hash([string]$Path, [string]$Expected, [string]$Reason) {
    if ((Get-Hash $Path) -cne $Expected) { throw "${Reason}: $Path" }
}

$rootItem = Get-Item -LiteralPath $ResourceRoot -Force
if (-not $rootItem.PSIsContainer -or $rootItem.PSProvider.Name -ne 'FileSystem') {
    throw 'ResourceRoot must be an existing filesystem directory.'
}
if (($rootItem.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) {
    throw 'ResourceRoot must be the physical Resources directory, not a link.'
}
$parent = [IO.Directory]::GetParent($rootItem.FullName)
if ($null -eq $parent) { throw 'ResourceRoot cannot be a volume root.' }
$targetRoot = $rootItem.FullName.TrimEnd([char[]]'\/')
$payloadRoot = Join-Path $PSScriptRoot 'Resources'
$receiptPath = Join-Path $PSScriptRoot 'DimensionMasterRiderScaleRepair.receipt.json'
$receipt = Get-Content -LiteralPath $receiptPath -Raw -Encoding UTF8 | ConvertFrom-Json
$bodyResource = 'Character/DimensionMaster/DimensionMaster_Character.wmodel'
$allowed = @('Dragon2', 'HeavywalkerBm9', 'Horse', 'Hoverboard', 'Swing', 'Tube') |
    ForEach-Object { "Character/DimensionMaster/AnimSets/DimensionMaster_Ride${_}AnimSet.wmodel" }
if ($receipt.schema -cne 'lostark.dimensionmaster-rider-scale-repair' -or
    $receipt.formatVersion -ne 1 -or $receipt.bodyResource -cne $bodyResource -or
    $receipt.bodySha256 -cnotmatch '^[0-9a-f]{64}$' -or @($receipt.files).Count -ne 6) {
    throw 'Unsupported or malformed repair receipt.'
}

$bodyPath = Get-PlainFile $targetRoot $bodyResource
# 호환되는 애니메이션 원본을 설치할 때도 본체 모델은 그대로 유지한다.
$bodyLock = [IO.File]::Open($bodyPath, 'Open', 'Read', 'Read')
$backupRoot = $null
$written = [Collections.Generic.List[object]]::new()
$prepared = [Collections.Generic.List[object]]::new()
try {
    Assert-Hash $bodyPath $receipt.bodySha256 'Unrecognized DimensionMaster body'
    $seen = @{}
    foreach ($row in $receipt.files) {
        $relative = [string]$row.resource
        if ($allowed -cnotcontains $relative -or $seen.ContainsKey($relative) -or
            $row.beforeSha256 -cnotmatch '^[0-9a-f]{64}$' -or
            $row.afterSha256 -cnotmatch '^[0-9a-f]{64}$' -or
            $row.beforeSha256 -ceq $row.afterSha256 -or
            $row.bytes -isnot [ValueType] -or $row.bytes -le 0) {
            throw "Invalid or duplicate donor in repair receipt: $relative"
        }
        $seen[$relative] = $true
        $payload = Get-PlainFile $payloadRoot $relative
        $target = Get-PlainFile $targetRoot $relative
        if ((Get-Item -LiteralPath $payload).Length -ne $row.bytes -or
            (Get-Item -LiteralPath $target).Length -ne $row.bytes) {
            throw "Unexpected donor file size: $relative"
        }
        Assert-Hash $payload $row.afterSha256 'Corrupt corrected payload'
        $current = Get-Hash $target
        if ($current -cne $row.beforeSha256 -and $current -cne $row.afterSha256) {
            throw "Unrecognized donor; no resources changed: $target"
        }
        $prepared.Add([pscustomobject]@{
            Relative = $relative; Payload = $payload; Target = $target
            Before = $current; After = [string]$row.afterSha256
            Stage = $null; Backup = $null
        })
    }

    $pending = @($prepared | Where-Object { $_.Before -cne $_.After })
    $already = $prepared.Count - $pending.Count
    if ($CheckOnly -or $pending.Count -eq 0) {
        [pscustomobject]@{
            ResourceRoot = $targetRoot; CheckOnly = [bool]$CheckOnly
            Updated = 0; WouldUpdate = $pending.Count; AlreadyCorrected = $already
            BackupPath = $null
        }
        return
    }

    # Resources의 형제 디렉터리는 Resources 외부의 같은 파일
    # 시스템에 있다. 성공과 실패 모두 백업을 보관하고 백업 디렉터리는 삭제하지 않는다.
    $backupRoot = Join-Path $parent.FullName (
        'DMR-backup-' + (Get-Date -Format 'yyyyMMdd-HHmmss') +
        '-' + [Guid]::NewGuid().ToString('N').Substring(0, 12))
    [IO.Directory]::CreateDirectory($backupRoot) | Out-Null
    foreach ($entry in $pending) {
        $leaf = [IO.Path]::GetFileName($entry.Target)
        $entry.Stage = Join-Path $backupRoot ($leaf + '.pending')
        $entry.Backup = Join-Path $backupRoot $leaf
        [IO.File]::Copy($entry.Payload, $entry.Stage, $false)
        Assert-Hash $entry.Stage $entry.After 'Staged payload changed'
    }
    # 모든 페이로드와 대상, 임시 복사본이 검증을 통과한 뒤 대상에 기록한다.
    # 이미 교정된 애니메이션 원본까지 모든 파일을 다시 검사한다.
    foreach ($entry in $prepared) {
        Get-PlainFile $targetRoot $entry.Relative | Out-Null
        Assert-Hash $entry.Target $entry.Before 'Concurrent resource change'
    }
    foreach ($entry in $pending) {
        Get-PlainFile $targetRoot $entry.Relative | Out-Null
        # Deny in-place writes through replacement. Delete sharing is required by
        # File.Replace; verify its actual backup as well to detect a rename race.
        $targetLock = [IO.File]::Open($entry.Target, 'Open', 'Read', 'Read, Delete')
        try {
            Assert-Hash $entry.Target $entry.Before 'Concurrent resource change'
            Assert-Hash $entry.Stage $entry.After 'Staged payload changed'
            [IO.File]::Replace($entry.Stage, $entry.Target, $entry.Backup)
            $written.Add($entry)
            Assert-Hash $entry.Backup $entry.Before 'Concurrent replacement detected'
            Assert-Hash $entry.Target $entry.After 'Installed donor changed'
        } finally {
            $targetLock.Dispose()
        }
    }
    foreach ($entry in $prepared) {
        Assert-Hash $entry.Target $entry.After 'Resource changed during installation'
    }
    [pscustomobject]@{
        ResourceRoot = $targetRoot; CheckOnly = $false
        Updated = $written.Count; WouldUpdate = 0; AlreadyCorrected = $already
        BackupPath = $backupRoot
    }
} catch {
    $failure = $_
    for ($index = $written.Count - 1; $index -ge 0; --$index) {
        $entry = $written[$index]
        try {
            Get-PlainFile $targetRoot $entry.Relative | Out-Null
            $rollbackLock = [IO.File]::Open($entry.Target, 'Open', 'Read', 'Read, Delete')
            try {
                # Preserve an external edit instead of reverting it. The backup
                # is the exact previous file captured atomically by File.Replace.
                if ((Get-Hash $entry.Target) -cne $entry.After) {
                    throw 'Target no longer matches this installation.'
                }
                $rollbackStage = $entry.Backup + '.rollback'
                [IO.File]::Copy($entry.Backup, $rollbackStage, $false)
                Assert-Hash $entry.Target $entry.After 'Concurrent change during rollback'
                [IO.File]::Replace($rollbackStage, $entry.Target, $entry.Backup + '.reverted')
            } finally {
                $rollbackLock.Dispose()
            }
        } catch {
            Write-Warning "Rollback skipped/failed for $($entry.Target): $($_.Exception.Message)"
        }
    }
    if ($backupRoot) { Write-Warning "Preserved backup/staging directory: $backupRoot" }
    throw $failure
} finally {
    $bodyLock.Dispose()
}
