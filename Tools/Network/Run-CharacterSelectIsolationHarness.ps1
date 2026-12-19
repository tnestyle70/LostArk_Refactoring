<#
.EXAMPLE
    # 저장소 루트에서 Visual Studio Developer PowerShell(v143, Windows SDK)을 사용한다.
    msbuild Server/Default/Server.vcxproj /p:Configuration=Debug /p:Platform=x64
    msbuild Tools/CharacterSelectIsolationHarness/Default/CharacterSelectIsolationHarness.vcxproj /p:Configuration=Debug /p:Platform=x64
    .\Tools\Network\Run-CharacterSelectIsolationHarness.ps1 -Configuration Debug -Scenario WorldEntry

    로컬 서버에 접속해 일곱 월드의 자기 엔티티 ID, XYZ 스냅샷, 전송한 MOVE 이후 변위를 확인한다.
    서버는 Server/Bin/DataFiles의 게시 데이터를 읽는다. Client 표시용 모델·텍스처는 사용하지 않는다.
#>
[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',
    [ValidateRange(1000, 4000)]
    [int]$HarnessTimeoutMilliseconds = 4000,
    [ValidateRange(1000, 60000)]
    [int]$ServerStartupTimeoutMilliseconds = 10000,
    [ValidateRange(1, 65535)]
    [int]$HarnessPort = 17777,
    [switch]$G02IdentityFast,
    [ValidateSet('All', 'Core', 'Party2', 'Party4', 'WorldEntry')]
    [string]$Scenario = 'All',
    [ValidateSet('Valtan', 'KoukuSaydon')]
    [string]$PartyTarget = 'Valtan',
    [string]$ServerDataRoot = '',
    [ValidateSet('select','iocp')]
    [string]$Transport = 'select'
)

$ErrorActionPreference = 'Stop'
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$serverExe = Join-Path $repoRoot "Server\Bin\$Configuration\Server.exe"
$harnessExe = Join-Path $repoRoot `
    "Tools\CharacterSelectIsolationHarness\Bin\$Configuration\CharacterSelectIsolationHarness.exe"
$logRoot = [IO.Path]::GetFullPath((Join-Path $repoRoot `
    ".codex_tmp\character-select-isolation-harness\$Configuration"))
$generatedRoot = [IO.Path]::GetFullPath((Join-Path $repoRoot '.codex_tmp'))

if (-not $logRoot.StartsWith(
        $generatedRoot.TrimEnd('\') + '\',
        [StringComparison]::OrdinalIgnoreCase)) {
    throw "Harness log path escaped the generated root: $logRoot"
}
if (-not (Test-Path -LiteralPath $serverExe -PathType Leaf)) {
    throw "Server executable is missing: $serverExe"
}
if (-not (Test-Path -LiteralPath $harnessExe -PathType Leaf)) {
    throw "Character Select isolation harness executable is missing: $harnessExe"
}

if ($Scenario -eq 'WorldEntry' -and -not $PSBoundParameters.ContainsKey('ServerStartupTimeoutMilliseconds')) {
    $ServerStartupTimeoutMilliseconds = 60000
}
if ($PartyTarget -ne 'KoukuSaydon' -and $Scenario -ne 'WorldEntry' -and $ServerStartupTimeoutMilliseconds -gt 15000) {
    throw 'Existing scenarios keep the 15000 ms startup limit.'
}
if ($PartyTarget -eq 'KoukuSaydon' -and
    ($Scenario -ne 'Party4' -or $Configuration -ne 'Debug' -or $G02IdentityFast -or $HarnessTimeoutMilliseconds -ne 4000)) {
    throw 'KoukuSaydon requires Debug / Party4 / 4000 ms and uses explicit Debug combat setup.'
}
if ($PartyTarget -eq 'KoukuSaydon' -and [string]::IsNullOrWhiteSpace($ServerDataRoot)) {
    throw 'KoukuSaydon requires an isolated ServerDataRoot; the shared published root is not used.'
}
if (-not [string]::IsNullOrWhiteSpace($ServerDataRoot)) {
    $ServerDataRoot = [IO.Path]::GetFullPath($ServerDataRoot)
    $isolationRoot = [IO.Path]::GetFullPath((Join-Path $repoRoot 'out'))
    if (-not $ServerDataRoot.StartsWith($isolationRoot.TrimEnd('\') + '\',
            [StringComparison]::OrdinalIgnoreCase) -or
        -not (Test-Path -LiteralPath (Join-Path $ServerDataRoot 'Gameplay\Gameplay.bootstrap') -PathType Leaf)) {
        throw 'ServerDataRoot must be an existing published-data copy below repository out.'
    }
}
if ($G02IdentityFast -and $Scenario -notin @('All', 'Core')) {
    throw 'G02IdentityFast cannot be combined with a party-transfer scenario.'
}
if ($Scenario -eq 'All' -and -not $G02IdentityFast) {
    # 가이드가 접근할 때마다 실제 서버 이동 시간이 든다. 서버 제한 60초를
    # 유지하도록 각 사례를 제한 시간이 있는 별도 프로세스에서 실행한다.
    foreach ($caseName in @('Core', 'Party2', 'Party4')) {
        $caseArguments = @{
            Configuration = $Configuration
            HarnessTimeoutMilliseconds = $HarnessTimeoutMilliseconds
            ServerStartupTimeoutMilliseconds = $ServerStartupTimeoutMilliseconds
            HarnessPort = $HarnessPort
            Scenario = $caseName
            ServerDataRoot = $ServerDataRoot
            Transport = $Transport
        }
        & $PSCommandPath @caseArguments
    }
    Write-Host "Character Select isolation and 2/4-party live harnesses passed: $Configuration"
    return
}

# 호출 위치 · 스크립트 본문
# 하네스가 사용할 포트에서 현재 수신 중인 항목을 조회한다.
function Get-HarnessPortListeners {
    return @(Get-NetTCPConnection -LocalPort $HarnessPort -State Listen `
        -ErrorAction SilentlyContinue)
}

# 호출 위치 · 스크립트 본문
# 지정한 경로에서 파일 내용을 읽는다. Path 매개변수를 이 단계에 전달한다.
function Write-CapturedLog {
    param(
        [string]$Path,
        [switch]$AsError
    )
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        return
    }
    foreach ($line in Get-Content -LiteralPath $Path) {
        if ($AsError) {
            [Console]::Error.WriteLine($line)
        }
        else {
            [Console]::Out.WriteLine($line)
        }
    }
}

$preexisting = Get-HarnessPortListeners
if ($preexisting.Count -ne 0) {
    $owners = @($preexisting | ForEach-Object { $_.OwningProcess } |
        Sort-Object -Unique)
    throw "TCP $HarnessPort is already listening; refusing to touch PID(s): $($owners -join ', ')"
}

New-Item -ItemType Directory -Path $logRoot -Force | Out-Null
$runToken = [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfff') + '.' + $Scenario + '.' + $PartyTarget
$serverStdout = Join-Path $logRoot "$runToken.server.stdout.log"
$serverStderr = Join-Path $logRoot "$runToken.server.stderr.log"
$harnessStdout = Join-Path $logRoot "$runToken.harness.stdout.log"
$harnessStderr = Join-Path $logRoot "$runToken.harness.stderr.log"
$serverProcess = $null
$serverStarted = $false
$harnessStarted = $false
$harnessProcess = $null
$harnessExternalTimeoutMilliseconds =
    $HarnessTimeoutMilliseconds * 13 + 3000
if ($Scenario -eq 'WorldEntry') {
    # 월드별로 서버 승인·첫 스냅샷과 MOVE 이후 스냅샷을 각각 기다린다.
    $harnessExternalTimeoutMilliseconds = $HarnessTimeoutMilliseconds * 14 + 10000
}
if ($PartyTarget -eq 'KoukuSaydon') {
    $harnessExternalTimeoutMilliseconds = 120000
}
$serverLifetimeMilliseconds = [Math]::Min(
    60000,
    [Math]::Max(
        15000,
        $harnessExternalTimeoutMilliseconds + 3000))

try {
    # 자식 Server에만 격리 데이터 루트를 전달. 팀 LAN 환경과 기존 프로세스는 보존.
    $serverStartInfo = [Diagnostics.ProcessStartInfo]::new()
    $serverStartInfo.FileName = $serverExe
    $serverStartInfo.WorkingDirectory = Split-Path -Parent $serverExe
    $serverStartInfo.UseShellExecute = $false
    $serverStartInfo.CreateNoWindow = $true
    $serverStartInfo.RedirectStandardOutput = $true
    $serverStartInfo.RedirectStandardError = $true
    $serverStartInfo.Arguments = "--bind-address 127.0.0.1 --port $HarnessPort"
    if ($Transport -eq 'iocp') {
        $serverStartInfo.Arguments += ' --transport iocp --udp-port 0'
    }
    if ($PartyTarget -eq 'KoukuSaydon' -or $Scenario -eq 'WorldEntry') {
        $serverStartInfo.Arguments += ' --headless'
    }
    else {
        $serverStartInfo.Arguments += " --smoke-timeout-ms $serverLifetimeMilliseconds"
    }
    if (-not [string]::IsNullOrWhiteSpace($ServerDataRoot)) {
        $serverStartInfo.EnvironmentVariables['LOSTARK_SERVER_DATA_ROOT'] = $ServerDataRoot
    }
    elseif ($Scenario -eq 'WorldEntry') {
        $serverStartInfo.EnvironmentVariables['LOSTARK_SERVER_DATA_ROOT'] = Join-Path $repoRoot 'Server\Bin\DataFiles'
    }
    $serverProcess = [Diagnostics.Process]::new()
    $serverProcess.StartInfo = $serverStartInfo
    if (-not $serverProcess.Start()) {
        throw 'Owned Server failed to start.'
    }
    $serverStarted = $true
    $serverStdoutTask = $serverProcess.StandardOutput.ReadToEndAsync()
    $serverStderrTask = $serverProcess.StandardError.ReadToEndAsync()

    $startupDeadline = [DateTime]::UtcNow.AddMilliseconds(
        $ServerStartupTimeoutMilliseconds)
    $listenerReady = $false
    while ([DateTime]::UtcNow -lt $startupDeadline) {
        $serverProcess.Refresh()
        if ($serverProcess.HasExited) {
            throw "Owned Server exited during startup with code $($serverProcess.ExitCode)."
        }

        $listeners = Get-HarnessPortListeners
        if ($listeners.Count -ne 0) {
            $foreign = @($listeners | Where-Object {
                $_.OwningProcess -ne $serverProcess.Id
            })
            if ($foreign.Count -ne 0) {
                throw "TCP $HarnessPort ownership changed during harness startup."
            }
            $owned = @($listeners | Where-Object {
                $_.OwningProcess -eq $serverProcess.Id -and
                $_.LocalAddress -eq '127.0.0.1' -and
                $_.LocalPort -eq $HarnessPort
            })
            if ($owned.Count -eq 1) {
                $listenerReady = $true
                break
            }
        }
        Start-Sleep -Milliseconds 25
    }
    if (-not $listenerReady) {
        throw "Owned Server did not listen on 127.0.0.1:$HarnessPort within $ServerStartupTimeoutMilliseconds ms."
    }

    $harnessStartInfo = [Diagnostics.ProcessStartInfo]::new()
    $harnessStartInfo.FileName = $harnessExe
    $harnessStartInfo.WorkingDirectory = Split-Path -Parent $harnessExe
    $harnessStartInfo.UseShellExecute = $false
    $harnessStartInfo.CreateNoWindow = $true
    $harnessStartInfo.RedirectStandardOutput = $true
    $harnessStartInfo.RedirectStandardError = $true
    $harnessArguments =
        "--host 127.0.0.1 --port $HarnessPort --timeout-ms $HarnessTimeoutMilliseconds"
    if ($G02IdentityFast) {
        $harnessArguments += ' --g02-identity-fast'
    }
    elseif ($Scenario -eq 'WorldEntry') {
        $harnessArguments += ' --world-entry'
    }
    elseif ($Scenario -eq 'Party2') {
        $harnessArguments += ' --bern-party-size 2'
    }
    elseif ($Scenario -eq 'Party4') {
        $harnessArguments += ' --bern-party-size 4'
    }
    if ($Scenario -in @('Party2', 'Party4')) {
        $harnessArguments += ' --party-target ' + $PartyTarget.ToLowerInvariant()
    }
    if ($PartyTarget -eq 'KoukuSaydon') {
        $revisionRows = @(Get-Content -LiteralPath (Join-Path $ServerDataRoot 'Gameplay\Gameplay.bootstrap') |
            Where-Object { $_ -match '^KOUKUSAYDONPRODUCTREVISION\s+ENCOUNTER_KOUKUSAYDON_G1\s+' })
        if ($revisionRows.Count -ne 1) {
            throw 'Isolated bootstrap must have exactly one canonical Kouku Product revision.'
        }
        $revisionFields = $revisionRows[0] -split '\s+'
        [uint32]$sourceRevision = 0
        if ($revisionFields.Count -ne 4 -or -not [uint32]::TryParse($revisionFields[3], [ref]$sourceRevision) -or $sourceRevision -eq 0) {
            throw 'Invalid Kouku Product revision in isolated bootstrap.'
        }
        $harnessArguments += " --kouku-source-revision $sourceRevision"
    }
    $harnessStartInfo.Arguments = $harnessArguments
    $harnessProcess = [Diagnostics.Process]::new()
    $harnessProcess.StartInfo = $harnessStartInfo
    if (-not $harnessProcess.Start()) {
        throw 'Character Select isolation harness failed to start.'
    }
    $harnessStarted = $true
    $harnessStdoutTask = $harnessProcess.StandardOutput.ReadToEndAsync()
    $harnessStderrTask = $harnessProcess.StandardError.ReadToEndAsync()
    $harnessTimedOut = -not $harnessProcess.WaitForExit(
        $harnessExternalTimeoutMilliseconds)
    if ($harnessTimedOut) {
        # 이 콘솔 하네스는 자식 프로세스를 만들지 않는다. 인자가 없는 오버로드는
        # Windows PowerShell의 .NET Framework 런타임에서도 동작한다.
        $harnessProcess.Kill()
        if (-not $harnessProcess.WaitForExit(5000)) {
            throw 'Character Select isolation harness did not stop after its timeout.'
        }
    }
    $harnessProcess.WaitForExit()
    $harnessExitCode = $harnessProcess.ExitCode
    Set-Content -LiteralPath $harnessStdout `
        -Value $harnessStdoutTask.GetAwaiter().GetResult() `
        -Encoding UTF8
    Set-Content -LiteralPath $harnessStderr `
        -Value $harnessStderrTask.GetAwaiter().GetResult() `
        -Encoding UTF8
    Write-CapturedLog -Path $harnessStdout
    Write-CapturedLog -Path $harnessStderr -AsError
    if ($harnessTimedOut) {
        throw "Character Select isolation harness exceeded its external timeout: $Scenario"
    }
    if (0 -ne $harnessExitCode) {
        throw "Character Select isolation harness failed with code $harnessExitCode."
    }

    if ($Scenario -eq 'WorldEntry') {
        Write-Host "Seven-world server admission and movement passed: $Configuration"
    }
    else {
        Write-Host "Character Select isolation live harness passed: $Configuration / $Scenario / $PartyTarget"
    }
}
catch {
    Write-CapturedLog -Path $harnessStdout
    Write-CapturedLog -Path $harnessStderr -AsError
    Write-CapturedLog -Path $serverStdout
    Write-CapturedLog -Path $serverStderr -AsError
    throw
}
finally {
    if ($harnessStarted) {
        $harnessProcess.Refresh()
        if (-not $harnessProcess.HasExited) {
            $harnessProcess.Kill()
            $null = $harnessProcess.WaitForExit(5000)
        }
        $harnessProcess.Dispose()
    }
    if ($serverStarted) {
        $serverProcess.Refresh()
        if (-not $serverProcess.HasExited) {
            Stop-Process -Id $serverProcess.Id -ErrorAction SilentlyContinue
            if (-not $serverProcess.WaitForExit(5000)) {
                throw 'Owned Server did not stop within the cleanup deadline.'
            }
        }
        if ($null -ne $serverStdoutTask) {
            Set-Content -LiteralPath $serverStdout -Value $serverStdoutTask.GetAwaiter().GetResult() -Encoding UTF8
            Set-Content -LiteralPath $serverStderr -Value $serverStderrTask.GetAwaiter().GetResult() -Encoding UTF8
            Write-CapturedLog -Path $serverStdout
            Write-CapturedLog -Path $serverStderr -AsError
        }
        $serverProcess.Dispose()
    }

    $cleanupDeadline = [DateTime]::UtcNow.AddSeconds(5)
    do {
        $residue = Get-HarnessPortListeners
        if ($residue.Count -eq 0) {
            break
        }
        Start-Sleep -Milliseconds 50
    } while ([DateTime]::UtcNow -lt $cleanupDeadline)

    if ($residue.Count -ne 0) {
        $owners = @($residue | ForEach-Object { $_.OwningProcess } |
            Sort-Object -Unique)
        throw "TCP $HarnessPort listener residue remains after owned-process cleanup: $($owners -join ', ')"
    }
}
