# Client가 상속한 PATH에는 실제 해석기 대신 Windows 실행 별칭만 있을 수 있다.
# 후보를 짧게 실행해 Python 버전과 실제 절대 경로를 확인하고, 실패한 후보로 projection을 시작하지 않는다.
# 호출 위치 · Resolve-PipelinePython
function Test-PipelinePython([string]$Executable, [string]$Prefix = '') {
    $utf8 = [Text.UTF8Encoding]::new($false)
    $process = [Diagnostics.Process]::new()
    try {
        $process.StartInfo.FileName = $Executable
        $process.StartInfo.Arguments = $Prefix + ' -I -X utf8 -c "import sys; sys.exit(3) if sys.version_info < (3, 10) else print(sys.executable)"'
        $process.StartInfo.UseShellExecute = $false
        $process.StartInfo.CreateNoWindow = $true
        $process.StartInfo.RedirectStandardOutput = $true
        $process.StartInfo.RedirectStandardError = $true
        $process.StartInfo.StandardOutputEncoding = $utf8
        $process.StartInfo.StandardErrorEncoding = $utf8
        if (-not $process.Start()) { return $null }
        if (-not $process.WaitForExit(5000)) {
            $process.Kill()
            # 종료 요청 뒤에도 대기 상한을 두어 실패한 후보가 도구 입장을 계속 막지 않게 한다.
            $null = $process.WaitForExit(1000)
            return $null
        }
        $resolved = $process.StandardOutput.ReadToEnd().Trim()
        if ($process.ExitCode -eq 0 -and [IO.Path]::IsPathRooted($resolved) -and
            (Test-Path -LiteralPath $resolved -PathType Leaf)) { return $resolved }
    }
    catch { return $null }
    finally { $process.Dispose() }
    return $null
}

# 호출자는 저작/게시 작업을 시작하기 전에 한 번 해석기를 선택한다.
# 반환값은 검증한 실제 절대 경로이며 이 함수 자체는 PATH나 저작 데이터를 변경하지 않는다.
# 대표 외부 호출 위치 · Tools/Build/Invoke-BuildDomainOwner.ps1의 스크립트 본문 (dot-source 후 호출)
function Resolve-PipelinePython {
    param(
        [Parameter(Mandatory = $true)][string]$RepositoryRoot,
        [string]$PythonPath = ''
    )
    if ($PythonPath) {
        $resolved = Test-PipelinePython -Executable ([IO.Path]::GetFullPath($PythonPath))
        if (-not $resolved) { throw "Python 3.10 or newer could not run at -PythonPath: $PythonPath" }
        return $resolved
    }
    $local = Join-Path $RepositoryRoot '.venv\Scripts\python.exe'
    if (Test-Path -LiteralPath $local -PathType Leaf) {
        $resolved = Test-PipelinePython -Executable $local
        if ($resolved) { return $resolved }
    }
    foreach ($name in @('py.exe', 'python.exe', 'python3.exe')) {
        foreach ($command in @(Get-Command $name -CommandType Application -All -ErrorAction SilentlyContinue)) {
            $prefix = if ($name -eq 'py.exe') { '-3' } else { '' }
            $resolved = Test-PipelinePython -Executable $command.Source -Prefix $prefix
            if ($resolved) { return $resolved }
        }
    }
    # 기존 AssetCooker와 같은 선택적 설치 위치다. 개인 사용자 이름이나 고정 드라이브를 저장하지 않는다.
    if ($env:USERPROFILE) {
        $bundled = Join-Path $env:USERPROFILE '.cache\codex-runtimes\codex-primary-runtime\dependencies\python\python.exe'
        if (Test-Path -LiteralPath $bundled -PathType Leaf) {
            $resolved = Test-PipelinePython -Executable $bundled
            if ($resolved) { return $resolved }
        }
    }
    throw 'Python 3.10 or newer is unavailable. Install Python or pass -PythonPath with a working interpreter.'
}
