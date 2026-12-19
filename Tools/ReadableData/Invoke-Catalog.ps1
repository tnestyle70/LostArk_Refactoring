[CmdletBinding()]
param(
    [ValidateSet('Check', 'Validate', 'Ready', 'Save')]
    [string]$Mode = 'Check',
    [string[]]$Domains = @()
)

$ErrorActionPreference = 'Stop'
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
. (Join-Path $repoRoot 'Tools/Build/PipelinePython.ps1')
$pythonPath = Resolve-PipelinePython -RepositoryRoot $repoRoot
$arguments = @('-B', '-X', 'utf8', (Join-Path $PSScriptRoot 'catalog.py'), ('--' + $Mode.ToLowerInvariant()))
foreach ($domain in $Domains) {
    $arguments += @('--domain', $domain)
}
$admission = $null
$previousPath = $env:PATH
$previousWriter = $env:LOSTARK_CATALOG_WRITER
try {
    $env:PATH = [IO.Path]::GetDirectoryName($pythonPath) + ';' + $previousPath
    if ($Mode -eq 'Save') {
        Import-Module (Join-Path $repoRoot 'Tools/ValtanPipeline/ValtanCanonicalWriterAdmission.psm1') -Force
        $admission = Enter-ValtanCanonicalWriterAdmission -RepositoryRoot $repoRoot -TimeoutSeconds 30.0
        $env:LOSTARK_CATALOG_WRITER = [string]$admission.OwnerPid
    }
    & $pythonPath @arguments
    if ($LASTEXITCODE -ne 0) { throw "Catalog $Mode failed ($LASTEXITCODE)" }
}
finally {
    $env:PATH = $previousPath
    $env:LOSTARK_CATALOG_WRITER = $previousWriter
    if ($null -ne $admission) { Exit-ValtanCanonicalWriterAdmission -Admission $admission }
}
