[CmdletBinding(DefaultParameterSetName='Pattern')]
param(
    [string]$RepoRoot = '',
    [Parameter(Mandatory=$true)][string]$SourcePath,
    [Parameter(Mandatory=$true)][string]$OutputDirectory,
    [Parameter(Mandatory=$true,ParameterSetName='Pattern')][string]$PatternId,
    [Parameter(Mandatory=$true,ParameterSetName='Bundle')][string]$BundleId,
    [string]$PythonPath = ''
)
$ErrorActionPreference = 'Stop'
# Client는 stdout/stderr를 같은 UTF-8 로그로 읽는다. PowerShell의 오류 서식과
# 시스템 코드 페이지가 원래 검증 사유에 섞이지 않게 이 경계에서 출력 형식을 정한다.
$utf8 = [Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = $utf8
$OutputEncoding = $utf8
trap {
    [Console]::Error.WriteLine('Draft playback preparation failed: ' + $_.Exception.Message)
    exit 1
}
$repo = if ($RepoRoot) { [IO.Path]::GetFullPath($RepoRoot) } else { [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..')) }
$output = [IO.Path]::GetFullPath($OutputDirectory)
$outRoot = [IO.Path]::GetFullPath((Join-Path $repo 'out')) + [IO.Path]::DirectorySeparatorChar
if (-not $output.StartsWith($outRoot, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Draft artifacts require a request directory under repository/out.'
}

. (Join-Path $PSScriptRoot '..\Build\PipelinePython.ps1')
$python = Resolve-PipelinePython -RepositoryRoot $repo -PythonPath $PythonPath
$admissionPath = Join-Path $output 'admission.json'
$arguments = @('-B', '-X', 'utf8', (Join-Path $PSScriptRoot 'prepare_kouku_draft_play.py'),
    '--repository-root', $repo, '--source-path', $SourcePath, '--output-directory', $output)
if ($PSCmdlet.ParameterSetName -eq 'Pattern') { $arguments += @('--pattern-id', $PatternId) }
else { $arguments += @('--bundle-id', $BundleId) }
# Windows PowerShell은 native stderr도 ErrorRecord로 바꾼다. 이 호출 동안만
# Stop을 풀어 원문과 실제 exit code를 함께 받은 뒤, 실패 원인을 한 번만 돌려준다.
$savedErrorActionPreference = $ErrorActionPreference
try {
    $ErrorActionPreference = 'Continue'
    $projectionReport = @(& $python @arguments 2>&1)
    $projectionExitCode = $LASTEXITCODE
}
finally { $ErrorActionPreference = $savedErrorActionPreference }
if ($projectionExitCode -ne 0) {
    $message = ($projectionReport | ForEach-Object { $_.ToString() }) -join "`n"
    if ([string]::IsNullOrWhiteSpace($message)) {
        $message = "Draft playback preparation failed: Python exited with code $projectionExitCode."
    }
    [Console]::Error.WriteLine($message.TrimEnd())
    exit $projectionExitCode
}

. (Join-Path $PSScriptRoot 'KoukuBootstrapRows.ps1')
$encounter = [IO.File]::ReadAllText((Join-Path $output 'encounter.json'), [Text.Encoding]::UTF8) | ConvertFrom-Json
$presentation = [IO.File]::ReadAllText((Join-Path $output 'presentation.json'), [Text.Encoding]::UTF8) | ConvertFrom-Json
$bosses = [IO.File]::ReadAllText((Join-Path $repo 'Data/Balance/BossProfiles.json'), [Text.Encoding]::UTF8) | ConvertFrom-Json
$rows = [Collections.Generic.List[string]]::new()
Add-KoukuBootstrapRows -Encounter $encounter -Presentation $presentation -BossProfiles $bosses -Rows $rows
$sorted = @($rows | Sort-Object -Property @{ Expression = { Get-BootstrapRowSortKey -Row $_ } })
$bytes = [Text.UTF8Encoding]::new($false).GetBytes(($sorted -join "`n") + "`n")
if ($sorted.Count -eq 0 -or $bytes.Length -gt 16 * 1024 * 1024) {
    throw 'Draft gameplay rows require a nonempty payload of at most 16 MiB.'
}
# 호출 위치 · 스크립트 본문
# 상위 경로와 하위 항목을 결합한다. Name 매개변수를 이 단계에 전달한다.
function Write-DraftArtifact([string]$Name, [byte[]]$Bytes) {
    $destination = Join-Path $output $Name
    $temporary = $destination + '.tmp'
    [IO.File]::WriteAllBytes($temporary, $Bytes)
    # PowerShell 5.1의 $null은 string 인수에서 빈 경로가 된다. 실제 null을 전달해야
    # 같은 출력 폴더의 재실행도 원자 교체하고, 교체 실패 때 기존 파일을 보존한다.
    if ([IO.File]::Exists($destination)) { [IO.File]::Replace($temporary, $destination, [NullString]::Value) }
    else { [IO.File]::Move($temporary, $destination) }
}
Write-DraftArtifact 'gameplay.rows' $bytes
$sha = [Security.Cryptography.SHA256]::Create()
try { $hash = ([BitConverter]::ToString($sha.ComputeHash($bytes))).Replace('-', '').ToLowerInvariant() }
finally { $sha.Dispose() }
$metadata = [IO.File]::ReadAllText((Join-Path $output 'projection.json'), [Text.Encoding]::UTF8) | ConvertFrom-Json
$metadata | Add-Member -NotePropertyName rowsSha256 -NotePropertyValue $hash
$metadata | Add-Member -NotePropertyName rowsBytes -NotePropertyValue $bytes.Length
$metadata | Add-Member -NotePropertyName rowsCount -NotePropertyValue $sorted.Count
$json = ($metadata | ConvertTo-Json -Depth 32) + "`n"
Write-DraftArtifact 'admission.json' ([Text.UTF8Encoding]::new($false).GetBytes($json))
Write-Output $json
