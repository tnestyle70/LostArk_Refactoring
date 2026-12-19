param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('Server', 'Check', 'Firewall')]
    [string]$Mode
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0
$bundleRoot = [IO.Path]::GetFullPath($PSScriptRoot)
$launcherPath = Join-Path $bundleRoot 'LostArk.exe'
$serverPath = Join-Path $bundleRoot 'Server\Bin\Release\Server.exe'

# 호출 위치 · Test-ServerConnection
# JSON 입력을 PowerShell 객체로 해석한다.
function Get-ExplicitServerHost {
    $settingsPath = Join-Path $bundleRoot 'launcher-settings.json'
    $configuredHost = ''
    $startServer = $false
    # 수동 저장 주소가 배포 기본값보다 우선한다. 잘못된 설정은 다른 주소로 조용히 접속하지 않는다.
    if (Test-Path -LiteralPath $settingsPath -PathType Leaf) {
        try {
            $bytes = [IO.File]::ReadAllBytes($settingsPath)
            if ($bytes.Length -gt 16384) { throw 'settings exceed 16 KB' }
            $utf8 = New-Object Text.UTF8Encoding($false, $true)
            $settings = $utf8.GetString($bytes).TrimStart([char]0xFEFF) | ConvertFrom-Json
            $names = @($settings.PSObject.Properties.Name)
            if ($names -notcontains 'schema' -or $names -notcontains 'formatVersion' -or
                $names -notcontains 'serverHost' -or $names -notcontains 'resourceRoot' -or
                $settings.schema -ne 'lostark.portable-launcher-settings' -or
                $settings.formatVersion -isnot [int] -or $settings.formatVersion -notin @(1, 2) -or
                $settings.serverHost -isnot [string] -or $settings.resourceRoot -isnot [string] -or
                [string]::IsNullOrWhiteSpace($settings.resourceRoot) -or -not [IO.Path]::IsPathRooted($settings.resourceRoot)) {
                throw 'invalid settings schema or fields'
            }
            if (($settings.formatVersion -eq 1 -and $names.Count -ne 4) -or
                ($settings.formatVersion -eq 2 -and ($names.Count -ne 5 -or $names -notcontains 'startServer' -or
                    $settings.startServer -isnot [bool]))) { throw 'invalid settings role/version' }
            $startServer = $settings.formatVersion -eq 2 -and $settings.startServer
            $configuredHost = $settings.serverHost
            if ([string]::IsNullOrWhiteSpace($configuredHost)) { throw 'empty saved server host' }
        } catch {
            throw ('저장 설정을 읽을 수 없습니다. 기존 파일을 보존했습니다. Configuration.cmd에서 다시 저장하세요: ' + $settingsPath)
        }
    } else {
        # 설정이 없는 첫 실행만 배포 주소를 사용한다. 예전 configure 표식은 명시 입력을 요청한다.
        $manifestPath = Join-Path $bundleRoot 'bundle-manifest.json'
        if (Test-Path -LiteralPath $manifestPath -PathType Leaf) {
            $manifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
            if ([string]$manifest.serverEndpoint -match '^([0-9]{1,3}(\.[0-9]{1,3}){3}):7777$') {
                $configuredHost = $Matches[1]
            }
        }
    }
    if ([string]::IsNullOrWhiteSpace($configuredHost)) {
        $configuredHost = Read-Host '서버 PC의 IPv4 주소를 입력하세요 (포트 제외)'
    }
    $parsedAddress = $null
    if ($configuredHost -notmatch '^[0-9]{1,3}(\.[0-9]{1,3}){3}$' -or
        -not [Net.IPAddress]::TryParse($configuredHost, [ref]$parsedAddress) -or
        $parsedAddress.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork -or
        $parsedAddress.ToString() -ne $configuredHost) {
        throw '올바른 IPv4 주소가 아닙니다. 예: 192.168.1.45'
    }
    $octets = $parsedAddress.GetAddressBytes()
    if ($octets[0] -eq 0 -or $octets[0] -ge 224 -or $octets[3] -eq 255 -or
        ($octets[0] -eq 127 -and $configuredHost -ne '127.0.0.1')) {
        throw '클라이언트가 접속할 수 있는 서버 IPv4 주소를 입력하세요.'
    }
    if ($startServer -and $configuredHost -ne '127.0.0.1') {
        throw '방장 설정은 자신의 Client 주소가127.0.0.1이어야 합니다. Configuration.cmd에서 다시 저장하세요.'
    }
    return $configuredHost
}

# 호출 위치 · 스크립트 본문
# 이 단계에서 Get-NetIPAddress·Get-NetIPConfiguration 명령을 호출해 하위 처리를 수행한다.
function Show-LocalAddresses {
    Write-Host '다른 참가자에게 같은 네트워크의 서버 IPv4 주소를 알려 주세요.'
    Write-Host '아래는 로컬 인터페이스 주소이며 외부 인터넷 접속 주소가 아닙니다.'
    $addresses = @(Get-NetIPAddress -AddressFamily IPv4 -AddressState Preferred |
        Where-Object { $_.IPAddress -ne '127.0.0.1' -and $_.IPAddress -notlike '169.254.*' })
    $rows = @()
    foreach ($address in $addresses) {
        $configuration = Get-NetIPConfiguration -InterfaceIndex $address.InterfaceIndex
        if ($null -ne $configuration.NetAdapter -and $configuration.NetAdapter.Status -ne 'Up') { continue }
        $gateway = @($configuration.IPv4DefaultGateway | Where-Object { $null -ne $_ } |
            ForEach-Object { $_.NextHop }) -join ', '
        $rows += [pscustomobject]@{
            IPv4 = $address.IPAddress
            Interface = $address.InterfaceAlias
            Gateway = $gateway
        }
    }
    if ($rows.Count -eq 0) {
        Write-Host '사용 가능한 LAN IPv4를 찾지 못했습니다. 네트워크 연결을 확인하세요.'
    } else {
        $rows | Format-Table -AutoSize | Out-Host
    }
}

# 호출 위치 · 스크립트 본문
# -not $pending.AsyncWaitHandle.WaitOne(3000) 조건에서 예외를 발생시켜 이 입력으로 진행하는 것을 막는다.
function Test-ServerConnection {
    $configuredHost = Get-ExplicitServerHost
    Write-Host ('TCP 연결 검사: {0}:7777 (최대 3초)' -f $configuredHost)
    $client = New-Object Net.Sockets.TcpClient
    $pending = $null
    try {
        $pending = $client.BeginConnect($configuredHost, 7777, $null, $null)
        if (-not $pending.AsyncWaitHandle.WaitOne(3000)) {
            throw '3초 안에 TCP 연결이 이루어지지 않았습니다.'
        }
        $client.EndConnect($pending)
        Write-Host 'TCP 연결 성공. 게임 입장, 버전 호환, 화면과 음향은 별도로 확인하세요.'
    } finally {
        $client.Close()
        if ($null -ne $pending) { $pending.AsyncWaitHandle.Close() }
    }
}

# 호출 위치 · 스크립트 본문
# 파일시스템 경로의 존재·형식을 확인한다.
function Set-PackageFirewallRule {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        throw 'ServerFirewall.cmd를 관리자 권한으로 실행해야 합니다. 권한이 없으면 PC방 관리자에게 요청하세요.'
    }
    if (-not (Test-Path -LiteralPath $serverPath -PathType Leaf)) {
        throw ('서버 실행 파일이 없습니다. ZIP 전체를 압축 해제하세요: ' + $serverPath)
    }
    # 폴더별 규칙을 구분해 다른 설치 경로의 규칙을 수정하지 않는다.
    $hasher = [Security.Cryptography.SHA256]::Create()
    try {
        $digest = $hasher.ComputeHash([Text.Encoding]::UTF8.GetBytes($serverPath.ToLowerInvariant()))
        $suffix = ([BitConverter]::ToString($digest)).Replace('-', '').Substring(0, 16)
    } finally { $hasher.Dispose() }
    $ruleName = 'LostArk-PCBang-TCP7777-' + $suffix
    $rules = @(Get-NetFirewallRule -Name $ruleName -ErrorAction SilentlyContinue)
    if ($rules.Count -eq 0) {
        New-NetFirewallRule -Name $ruleName -DisplayName ('LostArk PC cafe TCP 7777 (' + $suffix + ')') `
            -Direction Inbound -Action Allow -Enabled True -Profile Any -Protocol TCP `
            -LocalPort 7777 -RemoteAddress LocalSubnet -Program $serverPath | Out-Null
        $rules = @(Get-NetFirewallRule -Name $ruleName)
    }
    if ($rules.Count -ne 1) { throw '동일 이름의 방화벽 규칙이 중복되어 자동 변경하지 않았습니다.' }
    $rule = $rules[0]
    $program = $rule | Get-NetFirewallApplicationFilter
    $port = $rule | Get-NetFirewallPortFilter
    $address = $rule | Get-NetFirewallAddressFilter
    if ($rule.Direction -ne 'Inbound' -or $rule.Action -ne 'Allow' -or
        $rule.Enabled -ne 'True' -or $rule.Profile -ne 'Any' -or
        $program.Program -ne $serverPath -or
        ([string]$port.Protocol -ne 'TCP' -and [string]$port.Protocol -ne '6') -or
        [string]$port.LocalPort -ne '7777' -or [string]$port.RemotePort -ne 'Any' -or
        (@($address.RemoteAddress) -join ',') -ne 'LocalSubnet') {
        throw '기존 방화벽 규칙이 이 배포본의 제한 조건과 다릅니다. 자동으로 넓히거나 덮어쓰지 않았습니다.'
    }
    Write-Host '이 Server.exe의 TCP 7777을 같은 로컬 서브넷에 허용했습니다.'
    Write-Host $serverPath
    Write-Host 'PC방 공유기 또는 좌석 간 격리 정책은 이 규칙으로 변경되지 않습니다.'
}

try {
    switch ($Mode) {
        'Server' {
            Show-LocalAddresses
            if (-not (Test-Path -LiteralPath $launcherPath -PathType Leaf)) {
                throw 'LostArk.exe가 없습니다. ZIP 전체를 압축 해제하세요.'
            }
            Write-Host '이 PC에서 서버를 시작합니다. 참가자들은 이 서버와 같은 ZIP을 사용하세요.'
            & $launcherPath --server
            if ($LASTEXITCODE -ne 0) { throw '서버 실행기가 오류를 반환했습니다.' }
            Write-Host '서버 창을 유지하세요. 다른 PC에서는 LostArk.exe만 실행합니다.'
        }
        'Check' { Test-ServerConnection }
        'Firewall' { Set-PackageFirewallRule }
    }
    exit 0
} catch {
    Write-Host ('실패: ' + $_.Exception.Message) -ForegroundColor Red
    exit 1
}
