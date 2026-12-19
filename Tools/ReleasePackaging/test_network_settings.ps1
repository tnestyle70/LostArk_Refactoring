param([string]$OutputRoot = '')
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2.0
$source = Join-Path $PSScriptRoot 'PcCafeNetwork.ps1'
$tokens = $null; $errors = $null
$ast = [Management.Automation.Language.Parser]::ParseFile($source, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw ($errors | Out-String) }
$definition = $ast.Find({ param($node) $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Get-ExplicitServerHost' }, $true)
if ($null -eq $definition) { throw 'Missing function' }
# 제품의 주소 선택 함수만 읽어 실행한다. 아래 main switch/TCP/방화벽/프로세스는 실행하지 않는다.
. ([scriptblock]::Create($definition.Extent.Text))
# 호출 경로 · PcCafeNetwork.ps1에서 추출한 Get-ExplicitServerHost의 콘솔 입력 분기.
# 테스트 중 주소 입력이 필요해지면 예외를 던져 예기치 않은 대체 경로 진입을 드러낸다.
function Read-Host { throw 'Unexpected fallback prompt' }
if (-not $OutputRoot) { $OutputRoot = Join-Path $PSScriptRoot '../../out/ReleasePackaging/configuration-20261022/network-settings-tests' }
$OutputRoot = [IO.Path]::GetFullPath($OutputRoot)
$root = Join-Path $OutputRoot ([guid]::NewGuid().ToString('N'))
[IO.Directory]::CreateDirectory($root) | Out-Null
$results = New-Object Collections.Generic.List[object]
$utf8 = New-Object Text.UTF8Encoding($false)
# 호출 위치 · 스크립트 본문
# 상위 경로와 하위 항목을 결합한다. name 매개변수를 이 단계에 전달한다.
function New-Case([string]$name) {
    $script:bundleRoot = Join-Path $root $name
    [IO.Directory]::CreateDirectory($script:bundleRoot) | Out-Null
    [IO.File]::WriteAllText((Join-Path $script:bundleRoot 'bundle-manifest.json'), '{"serverEndpoint":"203.0.113.9:7777"}', $utf8)
}
# 호출 위치 · 스크립트 본문
# 객체를 JSON 표현으로 직렬화한다.
function Save-CaseSettings([string]$hostValue, [bool]$hostRole = $false, [int]$version = 2) {
    $value = [ordered]@{ schema='lostark.portable-launcher-settings'; formatVersion=$version; serverHost=$hostValue; resourceRoot='./Local/Resources' }
    if ($version -eq 2) { $value['startServer'] = $hostRole }
    [IO.File]::WriteAllText((Join-Path $bundleRoot 'launcher-settings.json'), ($value | ConvertTo-Json), $utf8)
}
# 호출 위치 · 스크립트 본문
# 본문에서 $results에 새 항목을 추가한다.
function Pass([string]$name) { $results.Add([pscustomobject]@{scenario=$name;status='PASS'}); Write-Output ('[PASS] ' + $name) }
# 호출 위치 · 스크립트 본문
# $actual -cne $expected 조건에서 예외를 발생시켜 이 입력으로 진행하는 것을 막는다.
function Expect-Address([string]$expected) {
    $actual = Get-ExplicitServerHost
    if ($actual -cne $expected) { throw ('Expected {0}, got {1}' -f $expected, $actual) }
}
# 호출 위치 · 스크립트 본문
# 상위 경로와 하위 항목을 결합한다.
function Expect-Rejected {
    $path = Join-Path $bundleRoot 'launcher-settings.json'
    $before = [Convert]::ToBase64String([IO.File]::ReadAllBytes($path))
    $rejected = $false
    try { $null = Get-ExplicitServerHost } catch { $rejected = $true }
    if (-not $rejected) { throw 'Invalid settings unexpectedly accepted' }
    if ($before -ne [Convert]::ToBase64String([IO.File]::ReadAllBytes($path))) { throw 'Rejected settings were changed' }
}
New-Case 'no-settings-preset'; Expect-Address '203.0.113.9'; Pass 'no-settings-preset'
New-Case 'manual-v2-first'; Save-CaseSettings '10.20.30.40'; Expect-Address '10.20.30.40'; Pass 'manual-v2-first'
New-Case 'manual-v1-first'; Save-CaseSettings '192.168.0.45' $false 1; Expect-Address '192.168.0.45'; Pass 'manual-v1-first'
New-Case 'host-loopback'; Save-CaseSettings '127.0.0.1' $true; Expect-Address '127.0.0.1'; Pass 'host-loopback'
New-Case 'saved-ignores-preset-manifest'; Save-CaseSettings '10.20.30.40'
[IO.File]::WriteAllText((Join-Path $bundleRoot 'bundle-manifest.json'), '{broken', $utf8)
Expect-Address '10.20.30.40'; Pass 'saved-ignores-preset-manifest'
foreach ($bad in @('', 'localhost', '0.0.0.0', '127.1', '192.168.01.4', '224.0.0.1')) {
    New-Case ('bad-ip-' + $results.Count); Save-CaseSettings $bad; Expect-Rejected; Pass ('reject-ip-' + $bad)
}
New-Case 'invalid-host-role'; Save-CaseSettings '10.20.30.40' $true; Expect-Rejected; Pass 'invalid-host-role'
foreach ($bad in @('{broken', 'null', '[]', '{"schema":"lostark.portable-launcher-settings","formatVersion":true,"serverHost":"10.20.30.40","resourceRoot":"./Local/Resources"}', (' ' * 17000))) {
    New-Case ('bad-json-' + $results.Count)
    [IO.File]::WriteAllText((Join-Path $bundleRoot 'launcher-settings.json'), $bad, $utf8)
    Expect-Rejected; Pass ('invalid-json-' + $results.Count)
}
New-Case 'invalid-utf8'; [IO.File]::WriteAllBytes((Join-Path $bundleRoot 'launcher-settings.json'), [byte[]]@(255)); Expect-Rejected; Pass 'invalid-utf8'
New-Case 'bad-v2-role-type'
[IO.File]::WriteAllText((Join-Path $bundleRoot 'launcher-settings.json'), '{"schema":"lostark.portable-launcher-settings","formatVersion":2,"serverHost":"10.20.30.40","resourceRoot":"./Local/Resources","startServer":"true"}', $utf8)
Expect-Rejected; Pass 'bad-v2-role-type'
$receipt = [ordered]@{status='PASS'; tests=$results.Count; sourceSha256=(Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash.ToLowerInvariant(); cases=$results; networkConnections=0; processesStarted=0; firewallChanges=0}
[IO.File]::WriteAllText((Join-Path $OutputRoot 'receipt.json'), ($receipt | ConvertTo-Json -Depth 6), $utf8)
Write-Output ('PASS: {0} settings-only tests; no network/process/firewall actions.' -f $results.Count)
