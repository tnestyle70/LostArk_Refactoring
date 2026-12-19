Set-StrictMode -Version Latest

# 대표 호출 위치 · Get-StandardProductOutputPaths
# 본문에서 [IO.Path]로 절대 경로를 구한다.
function ConvertTo-ProductOutputFullPath {
    param([Parameter(Mandatory = $true)][string]$Path)

    return [IO.Path]::GetFullPath($Path)
}

# 호출 위치 · Get-RunningStandardProductOutputs
# 상위 경로와 하위 항목을 결합한다.
function Get-StandardProductOutputPaths {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$RepositoryRoot)

    $root = ConvertTo-ProductOutputFullPath $RepositoryRoot
    $outputs = [Collections.Generic.List[object]]::new()
    foreach ($configuration in @('Debug', 'Release')) {
        foreach ($role in @('Client', 'Server')) {
            $outputs.Add([pscustomobject][ordered]@{
                Configuration = $configuration
                Role = $role
                Path = ConvertTo-ProductOutputFullPath (Join-Path $root `
                    "$role\Bin\$configuration\$role.exe")
            }) | Out-Null
        }
    }
    return @($outputs)
}

# 호출 위치 · Assert-StandardProductOutputsNotRunning
# 프로세스 상태를 조회한다.
function Get-RunningStandardProductOutputs {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$RepositoryRoot)

    $targets = [Collections.Generic.Dictionary[string,object]]::new(
        [StringComparer]::OrdinalIgnoreCase)
    foreach ($output in @(Get-StandardProductOutputPaths $RepositoryRoot)) {
        $targets[[string]$output.Path] = $output
    }

    $running = [Collections.Generic.List[object]]::new()
    # Standard outputs have fixed executable names; filtering first avoids
    # opening Path on every unrelated system process while the exact-path
    # comparison below remains the authority.
    foreach ($process in @(Get-Process -Name @('Client', 'Server') `
            -ErrorAction SilentlyContinue)) {
        $processPath = $null
        try { $processPath = $process.Path } catch { continue }
        if ([string]::IsNullOrWhiteSpace([string]$processPath)) { continue }

        try {
            $fullProcessPath = ConvertTo-ProductOutputFullPath $processPath
        }
        catch {
            continue
        }
        if (-not $targets.ContainsKey($fullProcessPath)) { continue }

        $target = $targets[$fullProcessPath]
        $running.Add([pscustomobject][ordered]@{
            Configuration = [string]$target.Configuration
            Role = [string]$target.Role
            ProcessName = [string]$process.ProcessName
            ProcessId = [int]$process.Id
            Path = $fullProcessPath
        }) | Out-Null
    }
    return @($running | Sort-Object Path, ProcessId)
}

# 이 단계에서 Get-RunningStandardProductOutputs 명령을 호출해 하위 처리를 수행한다.
# 대표 외부 호출 위치 · Tools/Build/Invoke-BuildAndRegression.ps1의 Assert-ProductOutputsUnlocked (모듈 import 후 호출)
function Assert-StandardProductOutputsNotRunning {
    [CmdletBinding()]
    param([Parameter(Mandatory = $true)][string]$RepositoryRoot)

    $running = @(Get-RunningStandardProductOutputs $RepositoryRoot)
    if ($running.Count -eq 0) { return }

    $details = @($running | ForEach-Object {
        $processName = if ($_.ProcessName.EndsWith(
                '.exe', [StringComparison]::OrdinalIgnoreCase)) {
            $_.ProcessName
        }
        else {
            "$($_.ProcessName).exe"
        }
        "$processName PID $($_.ProcessId) [$($_.Configuration)/$($_.Role)] ($($_.Path))"
    })
    throw ('Standard Product output is in use. Close every listed Debug/Release ' +
        'Server/Client process before any publisher, shared Data mutation, or ' +
        'compile step so an old EXE cannot run against newly projected Data: ' +
        ($details -join '; '))
}

Export-ModuleMember -Function @(
    'Get-StandardProductOutputPaths',
    'Get-RunningStandardProductOutputs',
    'Assert-StandardProductOutputsNotRunning'
)
