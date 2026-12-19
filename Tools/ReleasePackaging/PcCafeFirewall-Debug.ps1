# Debug Server.exe의 같은 서브넷 TCP 7777 규칙만 사용자가 명시적으로 추가한다.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0
$bundleRoot = [IO.Path]::GetFullPath($PSScriptRoot)
$launcherPath = Join-Path $bundleRoot 'LostArk-Debug.exe'
$serverPath = Join-Path $bundleRoot 'Server\Bin\Debug\Server.exe'

# 호출 위치 · Set-DebugPackageFirewallRule
# 파일 해시를 구해 입력 파일의 내용을 식별한다.
function Assert-DebugPackage {
    if (-not (Test-Path -LiteralPath $launcherPath -PathType Leaf)) {
        throw 'LostArk-Debug.exe가 없습니다. 완전한 Runtime ZIP을 새 빈 폴더에 전체 압축 해제하세요.'
    }
    $receiptPath = Join-Path ([IO.Path]::GetTempPath()) ('LostArk-Debug-Firewall-' + [Guid]::NewGuid().ToString('N') + '.json')
    $process = $null
    try {
        # 파일과 컴파일된 binary pin을 먼저 검증한다. 게임과 서버는 실행하지 않는다.
        # 새 Runtime의 실행 데이터를 검증하며 기존 Full의 수치 receipt를 가져오지 않는다.
        $process = Start-Process -FilePath $launcherPath -ArgumentList @('--check-package', ('"' + $receiptPath + '"')) `
            -WindowStyle Hidden -PassThru
        if (-not $process.WaitForExit(180000)) {
            throw '패키지 검사가 3분 안에 끝나지 않았습니다. 방화벽을 변경하지 않았습니다.'
        }
        if ($process.ExitCode -ne 0 -or -not (Test-Path -LiteralPath $receiptPath -PathType Leaf)) {
            throw 'Debug 패키지 검증에 실패했습니다. Runtime ZIP을 새 빈 폴더에 전체 압축 해제하고 기존 Full에서는 Resources만 선택하세요.'
        }
        $receipt = Get-Content -LiteralPath $receiptPath -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($receipt.status -ne 'PASS' -or $receipt.configuration -ne 'Debug' -or
            [IO.Path]::GetFullPath([string]$receipt.serverExecutable) -ne $serverPath -or
            $receipt.clientStarted -ne $false -or $receipt.serverStarted -ne $false) {
            throw 'Debug 서버 경로 또는 실행기 검사 결과가 다릅니다. 방화벽을 변경하지 않았습니다.'
        }
        $manifest = Get-Content -LiteralPath (Join-Path $bundleRoot 'bundle-debug-manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
        $rows = @($manifest.files | Where-Object { $_.path -ceq 'Server/Bin/Debug/Server.exe' })
        if ($rows.Count -ne 1 -or -not (Test-Path -LiteralPath $serverPath -PathType Leaf) -or
            (Get-Item -LiteralPath $serverPath).Length -ne $rows[0].bytes -or
            (Get-FileHash -LiteralPath $serverPath -Algorithm SHA256).Hash -ne $rows[0].sha256) {
            throw '검사 후 Debug Server.exe가 달라졌습니다. 방화벽을 변경하지 않았습니다.'
        }
    } finally {
        if ($null -ne $process) { $process.Dispose() }
        if (Test-Path -LiteralPath $receiptPath -PathType Leaf) { Remove-Item -LiteralPath $receiptPath -Force }
    }
}

# 호출 위치 · 스크립트 본문
# $rules.Count -ne 1 조건에서 예외를 발생시켜 이 입력으로 진행하는 것을 막는다.
function Set-DebugPackageFirewallRule {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    try {
        $principal = New-Object Security.Principal.WindowsPrincipal($identity)
        if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
            throw 'ServerFirewall-Debug.cmd를 관리자 권한으로 실행해야 합니다. 권한이 없으면 PC방 관리자에게 요청하세요.'
        }
    } finally { $identity.Dispose() }
    Assert-DebugPackage
    $hasher = [Security.Cryptography.SHA256]::Create()
    try {
        $digest = $hasher.ComputeHash([Text.Encoding]::UTF8.GetBytes($serverPath.ToLowerInvariant()))
        $suffix = ([BitConverter]::ToString($digest)).Replace('-', '').Substring(0, 16)
    } finally { $hasher.Dispose() }
    $ruleName = 'LostArk-PCBang-Debug-TCP7777-' + $suffix
    $rules = @(Get-NetFirewallRule -Name $ruleName -ErrorAction SilentlyContinue)
    if ($rules.Count -eq 0) {
        New-NetFirewallRule -Name $ruleName -DisplayName ('LostArk PC cafe Debug TCP 7777 (' + $suffix + ')') `
            -Direction Inbound -Action Allow -Enabled True -Profile Any -Protocol TCP `
            -LocalPort 7777 -RemoteAddress LocalSubnet -Program $serverPath | Out-Null
        $rules = @(Get-NetFirewallRule -Name $ruleName)
    }
    if ($rules.Count -ne 1) { throw '동일 이름의 규칙이 중복되어 기존 규칙을 변경하지 않았습니다.' }
    $rule = $rules[0]
    $program = $rule | Get-NetFirewallApplicationFilter
    $port = $rule | Get-NetFirewallPortFilter
    $address = $rule | Get-NetFirewallAddressFilter
    if ($rule.Direction -ne 'Inbound' -or $rule.Action -ne 'Allow' -or
        $rule.Enabled -ne 'True' -or $rule.Profile -ne 'Any' -or
        $program.Program -ne $serverPath -or
        ([string]$port.Protocol -ne 'TCP' -and [string]$port.Protocol -ne '6') -or
        [string]$port.LocalPort -ne '7777' -or [string]$port.RemotePort -ne 'Any' -or
        (@($address.RemoteAddress) -join ',') -ne 'LocalSubnet' -or
        [string]$rule.EdgeTraversalPolicy -ne 'Block') {
        throw '기존 규칙이 이 Debug 서버의 제한 조건과 다릅니다. 자동으로 넓히거나 덮어쓰지 않았습니다.'
    }
    Write-Host '이 Debug Server.exe의 TCP 7777을 같은 로컬 서브넷에 허용했습니다.'
    Write-Host $serverPath
    Write-Host 'Release 서버 규칙은 별개이며, PC방 공유기 또는 좌석 간 격리는 변경하지 않습니다.'
}

try {
    Set-DebugPackageFirewallRule
    exit 0
} catch {
    Write-Host ('실패: ' + $_.Exception.Message) -ForegroundColor Red
    exit 1
}
