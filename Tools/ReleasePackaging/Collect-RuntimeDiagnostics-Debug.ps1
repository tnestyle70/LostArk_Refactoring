# 이 도구는 로컬 진단 자료만 수집한다. 업로드, 환경 덤프, 리소스 검색과 프로세스 상태 변경은 수행하지 않는다.
# Example: powershell -NoProfile -ExecutionPolicy Bypass -File Collect-RuntimeDiagnostics-Debug.ps1 -RepositoryRoot ./Local/LostArk
#requires -Version 5.1
[CmdletBinding()]
param(
    [Alias('RuntimeRoot')][string]$RepositoryRoot = '',
    [ValidateSet('Debug')][string]$Configuration = 'Debug'
)
$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($RepositoryRoot)) { $RepositoryRoot = $PSScriptRoot }
$repo = (Resolve-Path -LiteralPath $RepositoryRoot).Path.TrimEnd('\')
if (-not (Test-Path -LiteralPath (Join-Path $repo 'Framework.sln') -PathType Leaf)) {
    # Debug 전용 수집기는 공존하는 Release manifest로 잘못된 구성을 승인하지 않는다.
    $bundlePath = Join-Path $repo 'bundle-debug-manifest.json'
    $bundle = Get-Content -LiteralPath $bundlePath -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($bundle.schema -cne 'lostark.portable-runtime-bundle' -or $bundle.formatVersion -ne 1 -or
        $bundle.configuration -cne $Configuration -or
        (-not (Test-Path -LiteralPath (Join-Path $repo "Client/Bin/$Configuration/Client.exe") -PathType Leaf) -and
         -not (Test-Path -LiteralPath (Join-Path $repo "Server/Bin/$Configuration/Server.exe") -PathType Leaf))) {
        throw 'RuntimeRoot must contain Framework.sln or a matching portable manifest and Client/Server executable.'
    }
}
$capturedAt = [DateTime]::UtcNow.ToString('o')
$token = (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
$folder = Join-Path $repo ('out/DiagnosticBundles/' + $token)
$zipPath = $folder + '.zip'
New-Item -ItemType Directory -Path $folder | Out-Null
$rows = [Collections.Generic.List[object]]::new()
$sources = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)

# 호출 위치 · 스크립트 본문
# 파일 해시를 구해 입력 파일의 내용을 식별한다.
function Copy-Snapshot([string]$Source, [string]$Relative) {
    if (-not (Test-Path -LiteralPath $Source -PathType Leaf) -or -not $sources.Add($Source)) { return }
    $target = Join-Path $folder $Relative
    $inputStream = $null; $outputStream = $null
    try {
        if ((Get-Item -LiteralPath $Source).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Redirected file skipped.' }
        New-Item -ItemType Directory -Path (Split-Path -Parent $target) -Force | Out-Null
        $inputStream = [IO.File]::Open($Source,[IO.FileMode]::Open,[IO.FileAccess]::Read,([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
        $outputStream = [IO.File]::Open($target,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
        $remaining = $inputStream.Length; $initialLength = $remaining
        $buffer = New-Object byte[] 65536
        # 실행 중인 로그는 계속 늘어날 수 있으므로 파일을 열 때 확인한 길이까지만 복사한다.
        while ($remaining -gt 0) {
            $count = $inputStream.Read($buffer,0,[int][Math]::Min($buffer.Length,$remaining))
            if ($count -eq 0) { break }
            $outputStream.Write($buffer,0,$count); $remaining -= $count
        }
        $outputStream.Dispose(); $outputStream = $null
        $inputStream.Dispose(); $inputStream = $null
        $rows.Add([pscustomobject]@{path=$Relative; source=$Source; initialBytes=$initialLength; capturedBytes=(Get-Item -LiteralPath $target).Length; sha256=(Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()})
    } catch { $rows.Add([pscustomobject]@{path=$Relative; source=$Source; error=$_.Exception.Message}) }
    finally {
        if ($null -ne $outputStream) { $outputStream.Dispose() }
        if ($null -ne $inputStream) { $inputStream.Dispose() }
    }
}

foreach ($pair in @(
    @{ Folder="Client/Bin/$Configuration/Diagnostics"; Filter='client-session-*.jsonl' },
    @{ Folder="Server/Bin/$Configuration/Diagnostics"; Filter='server-session-*.jsonl' },
    @{ Folder="Server/Bin/$Configuration/Diagnostics"; Filter='server-send-progress-*.jsonl' },
    @{ Folder="Server/Bin/$Configuration/Diagnostics"; Filter='server-room-perf-*.log' }
)) {
    $directory = Join-Path $repo $pair.Folder
    if (-not (Test-Path -LiteralPath $directory -PathType Container)) { continue }
    foreach ($file in @(Get-ChildItem -LiteralPath $directory -Filter $pair.Filter -File | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 4)) {
        $relative = $pair.Folder + '/' + $file.Name
        Copy-Snapshot $file.FullName $relative
        Copy-Snapshot ($file.FullName + '.previous') ($relative + '.previous')
    }
}
foreach ($relative in @('Client/Default/ClientStartup.user.log','Client/Default/ClientExit.user.log',
    'Client/Default/EffectFailure.user.log','Client/Default/RendererExit.user.log','Client/Default/ClientCrash.user.log')) {
    Copy-Snapshot (Join-Path $repo $relative) $relative
    Copy-Snapshot (Join-Path $repo ($relative + '.previous')) ($relative + '.previous')
}
Copy-Snapshot (Join-Path $repo 'Tools/Network/TeamLanEndpoint.json') 'Tools/Network/TeamLanEndpoint.json'

# 설치 기록이 보관되어 있으면 함께 수집한다. 패키지 매니페스트는 패키지를 사용할
# 수 있다는 증거다. 실제 설치 여부와 프로세스 로드 여부는 별도로 확인한다.
$backups = Join-Path $repo 'out/RuntimeDeliveryBackups'
if (Test-Path -LiteralPath $backups -PathType Container) {
    foreach ($name in @('runtime-restore.json','data-restore.json')) {
        $receipts = @(Get-ChildItem -LiteralPath $backups -Directory | ForEach-Object {
            Get-Item -LiteralPath (Join-Path $_.FullName $name) -ErrorAction SilentlyContinue
        } | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 4)
        foreach ($file in $receipts) {
            Copy-Snapshot $file.FullName ('installation/receipts/' + $file.Directory.Name + '/' + $file.Name)
        }
    }
}
$manifestDirectories = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
[void]$manifestDirectories.Add($repo); [void]$manifestDirectories.Add($PSScriptRoot)
$release = Join-Path $repo 'Release'
if (Test-Path -LiteralPath $release -PathType Container) {
    foreach ($directory in @(Get-ChildItem -LiteralPath $release -Directory | Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 4)) {
        [void]$manifestDirectories.Add($directory.FullName)
    }
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
$manifestIndex = 0
foreach ($directory in $manifestDirectories) {
    $prefix = 'installation/packages/' + $manifestIndex++ + '/'
    foreach ($name in @('bundle-debug-manifest.json','bundle-manifest.json','changed-data.json','runtime-delivery.json','Runtime/runtime-delivery.json')) {
        Copy-Snapshot (Join-Path $directory $name) ($prefix + $name)
    }
    $runtimeZip = Join-Path $directory "Runtime/LostArk-$Configuration-Runtime.zip"
    if (-not (Test-Path -LiteralPath $runtimeZip -PathType Leaf)) { continue }
    $archive = $null; $reader = $null
    try {
        $archive = [IO.Compression.ZipFile]::OpenRead($runtimeZip)
        $entry = $archive.GetEntry('runtime-delivery.json')
        if ($null -eq $entry -or $entry.Length -gt 4MB) { throw 'Runtime manifest missing or larger than 4 MiB.' }
        $reader = [IO.StreamReader]::new($entry.Open())
        $text = $reader.ReadToEnd(); $null = $text | ConvertFrom-Json
        $relative = $prefix + 'archive-runtime-delivery.json'; $target = Join-Path $folder $relative
        New-Item -ItemType Directory -Path (Split-Path -Parent $target) -Force | Out-Null
        [IO.File]::WriteAllText($target,$text,[Text.UTF8Encoding]::new($false))
        $rows.Add([pscustomobject]@{path=$relative; source=$runtimeZip + '!runtime-delivery.json'; capturedBytes=(Get-Item -LiteralPath $target).Length; sha256=(Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()})
    } catch { $rows.Add([pscustomobject]@{source=$runtimeZip; error=$_.Exception.Message}) }
    finally { if ($null -ne $reader) { $reader.Dispose() }; if ($null -ne $archive) { $archive.Dispose() } }
}

$binaries = @(
    foreach ($relative in @("Client/Bin/$Configuration/Client.exe","Client/Bin/$Configuration/Engine.dll","Server/Bin/$Configuration/Server.exe")) {
        $path = Join-Path $repo $relative
        try {
            $before = Get-Item -LiteralPath $path
            $hash = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
            $after = Get-Item -LiteralPath $path
            [pscustomobject]@{path=$relative; absolutePath=$path; bytes=$before.Length; lastWriteUtc=$before.LastWriteTimeUtc.ToString('o'); sha256=$hash; stableDuringHash=($before.Length -eq $after.Length -and $before.LastWriteTimeUtc -eq $after.LastWriteTimeUtc)}
        } catch { [pscustomobject]@{path=$relative; error=$_.Exception.Message} }
    }
)
# 프로세스가 종료되거나 권한이 부족해도 다른 상태와 로그 ZIP을 남긴다.
# getter 하나의 실패는 해당 필드의 null과 오류로 보존하며 0/정상 상태로 대체하지 않는다.
# 호출 위치 · Get-RuntimeProcessSnapshot
function Read-ProcessSnapshotProperty([object]$Source, [string]$Property,
    [Collections.Generic.List[object]]$Errors, [string]$Scope) {
    try {
        # PowerShell의 동적 property 접근은 getter 예외를 null로 숨길 수 있어 .NET getter를 직접 호출한다.
        $getter = $Source.GetType().GetProperty($Property)
        if ($null -eq $getter) { throw ('Snapshot property unavailable: ' + $Property) }
        return $getter.GetValue($Source, $null)
    } catch {
        $failure = $_.Exception
        while ($null -ne $failure.InnerException) { $failure = $failure.InnerException }
        $Errors.Add([pscustomobject]@{field=$Scope; error=$failure.Message})
        return $null
    }
}

# 수집기가 찾은 Client/Server PID의 읽기 전용 상태를 한 번 기록한다.
# CPU는 누적 초이고 Responding은 GUI 메시지 응답 지표다. WaitReason은 대기 중 스레드에만 유효하다.
# Process/Thread Dispose는 수집기가 연 조회 핸들만 닫으며 대상 프로세스나 스레드를 중지하지 않는다.
# 스크립트 블록 내부 참조 · 스크립트 본문
function Get-RuntimeProcessSnapshot([object]$Metadata) {
    $errors = [Collections.Generic.List[object]]::new()
    $threadRows = [Collections.Generic.List[object]]::new()
    $row = [ordered]@{
        processId=$Metadata.ProcessId; parentProcessId=$Metadata.ParentProcessId; name=$Metadata.Name
        executablePath=$Metadata.ExecutablePath
        startedAtUtc=$(if ($Metadata.CreationDate) {$Metadata.CreationDate.ToUniversalTime().ToString('o')} else {$null})
        sampledAtUtc=[DateTime]::UtcNow.ToString('o')
        responding=$null; cpuTotalSeconds=$null; cpuUserSeconds=$null; cpuPrivilegedSeconds=$null
        workingSetBytes=$null; privateMemoryBytes=$null; virtualMemoryBytes=$null
        threadCount=$null; threads=@(); errors=@()
    }
    $process = $null
    try {
        $process = [Diagnostics.Process]::GetProcessById([int]$Metadata.ProcessId)
        $process.Refresh()
        foreach ($field in @(
            @{Name='responding'; Property='Responding'},
            @{Name='workingSetBytes'; Property='WorkingSet64'},
            @{Name='privateMemoryBytes'; Property='PrivateMemorySize64'},
            @{Name='virtualMemoryBytes'; Property='VirtualMemorySize64'}
        )) {
            $row[$field.Name] = Read-ProcessSnapshotProperty $process $field.Property $errors $field.Name
        }
        foreach ($field in @(
            @{Name='cpuTotalSeconds'; Property='TotalProcessorTime'},
            @{Name='cpuUserSeconds'; Property='UserProcessorTime'},
            @{Name='cpuPrivilegedSeconds'; Property='PrivilegedProcessorTime'}
        )) {
            $time = Read-ProcessSnapshotProperty $process $field.Property $errors $field.Name
            if ($null -ne $time) { $row[$field.Name] = $time.TotalSeconds }
        }
        $threads = Read-ProcessSnapshotProperty $process 'Threads' $errors 'threads'
        if ($null -ne $threads) {
            $row.threadCount = @($threads).Count
            foreach ($thread in $threads) {
                try {
                    $threadId = Read-ProcessSnapshotProperty $thread 'Id' $errors 'thread.id'
                    $scope = 'thread.' + $threadId
                    $state = Read-ProcessSnapshotProperty $thread 'ThreadState' $errors ($scope + '.state')
                    $reason = $null
                    if ($null -ne $state -and $state.ToString() -eq 'Wait') {
                        $reason = Read-ProcessSnapshotProperty $thread 'WaitReason' $errors ($scope + '.waitReason')
                    }
                    $threadRows.Add([pscustomobject]@{
                        threadId=$threadId
                        state=$(if ($null -ne $state) {$state.ToString()} else {$null})
                        waitReason=$(if ($null -ne $reason) {$reason.ToString()} else {$null})
                    })
                } finally { $thread.Dispose() }
            }
        }
    } catch {
        $errors.Add([pscustomobject]@{field='process'; error=$_.Exception.Message})
    } finally {
        if ($null -ne $process) { $process.Dispose() }
    }
    $row.threads = $threadRows.ToArray()
    $row.errors = $errors.ToArray()
    return [pscustomobject]$row
}

$processes = @(); $processError = $null; $processMetadata = @()
try {
    $processMetadata = @(Get-CimInstance Win32_Process -Filter "Name='Client.exe' OR Name='Server.exe'" -OperationTimeoutSec 5)
} catch {
    $processError = $_.Exception.Message
    # CIM 권한/서비스 실패 때도 같은 두 실행 파일의 PID 상태는 독립 Process API로 조회한다.
    $processMetadata = @(foreach ($name in @('Client','Server')) {
        try {
            foreach ($process in [Diagnostics.Process]::GetProcessesByName($name)) {
                try {
                    [pscustomobject]@{ProcessId=$process.Id; ParentProcessId=$null; Name=$name + '.exe'; ExecutablePath=$null; CreationDate=$null}
                } finally { $process.Dispose() }
            }
        } catch { $processError += '; Process API ' + $name + ': ' + $_.Exception.Message }
    })
}
$processes = @($processMetadata | ForEach-Object { Get-RuntimeProcessSnapshot $_ })
[pscustomobject]@{schema='lostark.runtime-diagnostic-identity'; formatVersion=1; capturedAtUtc=$capturedAt; configuration=$Configuration; repositoryRoot=$repo; machineName=[Environment]::MachineName; binaries=$binaries; processes=$processes; processQueryError=$processError; identityScope='Files on disk; process metadata is not an in-memory binary hash.'; processSnapshotScope='Read-only point-in-time counters, not a hang diagnosis. CPU values are cumulative seconds, not utilization. Responding is a GUI message-response indicator; processes without a main window may report true. Thread wait reasons are sampled only in Wait state; unavailable fields remain null with errors. No memory dump or call stacks.'} |
    ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $folder 'identity.json') -Encoding UTF8
[pscustomobject]@{schema='lostark.local-diagnostic-bundle'; formatVersion=1; capturedAtUtc=$capturedAt; completedAtUtc=[DateTime]::UtcNow.ToString('o'); configuration=$Configuration; files=@($rows); networkUpload=$false; processesChanged=$false} |
    ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $folder 'collection.json') -Encoding UTF8
[IO.Compression.ZipFile]::CreateFromDirectory($folder,$zipPath,[IO.Compression.CompressionLevel]::Optimal,$false)
Write-Output "Local diagnostic ZIP created: $zipPath"
Write-Output 'Only log/manifest copies and binary identities were captured. No upload or process changes occurred.'
