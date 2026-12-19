[CmdletBinding()]
param(
    [ValidateSet('Validate', 'Publish', 'CheckPublished')]
    [string]$Mode = 'Validate',
    [string]$OutputRoot = 'Server/Bin/DataFiles/Valtan'
)

$ErrorActionPreference = 'Stop'
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$stableIdPattern = '^[A-Za-z0-9_.-]{1,64}$'
. (Join-Path $PSScriptRoot '../GameplayPipeline/Publish-FileTransaction.ps1')
$publishSources = @{}

# 호출 위치 · 스크립트 본문
# 상위 경로와 하위 항목을 결합한다. RelativePath 매개변수를 이 단계에 전달한다.
function Read-JsonDocument([string]$RelativePath) {
    $path = [IO.Path]::GetFullPath((Join-Path $repoRoot $RelativePath))
    if (-not [IO.File]::Exists($path)) { throw "Missing document: $RelativePath" }
    return Read-PublishJsonSnapshot $path $publishSources
}

# 호출 위치 · 스크립트 본문
# 입력 객체의 실제 필드 이름 집합을 허용 목록과 대조한다. 필드가 빠지거나 추가되면 해당 데이터의 문맥과 함께 실패를 보고한다.
function Assert-ExactProperties([object]$Value, [string[]]$Expected, [string]$Context) {
    $actual = @($Value.PSObject.Properties.Name | Sort-Object)
    $expectedSorted = @($Expected | Sort-Object)
    if (($actual -join "`n") -ne ($expectedSorted -join "`n")) {
        throw "$Context fields are invalid. expected=[$($expectedSorted -join ',')] actual=[$($actual -join ',')]"
    }
}

$rewardsDocument = Read-JsonDocument 'Data/Valtan/Valtan.clearrewards.json'
Assert-ExactProperties $rewardsDocument @('schema', 'formatVersion', 'classes') 'clear rewards document'
if ($rewardsDocument.schema -ne 'lostark.valtan-clear-rewards' -or $rewardsDocument.formatVersion -ne 2) {
    throw 'Clear rewards header is invalid.'
}

# 직업별 보상 목록은 해당 직업 전용 장비와 직업 공용 장신구를 합친다. CHARACTER_CLASS_ID
# 이름을 아이템 카탈로그가 사용하는 characterClass 표기로 변환한다.
$classCatalogNames = @{
    'LANCE_MASTER' = 'LanceMaster'; 'GUNSLINGER' = 'Gunslinger'; 'SLAYER' = 'Slayer';
    'ARTIST' = 'Artist'; 'DIMENSIONMASTER' = 'DimensionMaster'; 'WARLORD' = 'Warlord';
    'GUARDIANKNIGHT' = 'GuardianKnight'
}

# 모든 itemId를 실제 아이템 카탈로그와 대조한다.
# 정의되지 않은 아이템이나 다른 직업의 장비가 있으면
# 보상 목록 저작 오류로 처리한다.
$catalogDocument = Read-JsonDocument 'Data/Items/ItemCatalog.json'
$catalogById = @{}
foreach ($catalogItem in @($catalogDocument.items)) {
    $catalogById[[string]$catalogItem.itemId] = $catalogItem
}

$rewardRows = [Collections.Generic.List[string]]::new()
$classNames = @($rewardsDocument.classes.PSObject.Properties.Name)
if ($classNames.Count -eq 0) { throw 'Clear rewards document names no class.' }
foreach ($className in $classNames) {
    if (-not $classCatalogNames.ContainsKey($className)) {
        throw "Clear rewards class is unknown: $className"
    }
    $items = @($rewardsDocument.classes.$className)
    if ($items.Count -eq 0 -or $items.Count -gt 64) {
        throw "Clear rewards item count is out of range for $className`: $($items.Count)"
    }
    foreach ($itemId in $items) {
        if ($itemId -isnot [string]) { throw 'Clear rewards item must be a JSON string.' }
        if ($itemId -notmatch $stableIdPattern) {
            throw "Clear rewards item is not a stable ID: '$itemId'"
        }
        if (-not $catalogById.ContainsKey($itemId)) {
            throw "Clear rewards item is not in Data/Items/ItemCatalog.json: $itemId"
        }
        $boundClass = $catalogById[$itemId].PSObject.Properties['characterClass']
        if ($null -ne $boundClass -and $boundClass.Value -ne $classCatalogNames[$className]) {
            throw "Clear rewards item $itemId belongs to $($boundClass.Value), not $className"
        }
        $rewardRows.Add("$className`t$itemId")
    }
}

if ($Mode -eq 'Validate') {
    Write-Output "Valtan clear rewards Validate succeeded: $($rewardRows.Count) items."
    return
}

if ([IO.Path]::IsPathRooted($OutputRoot)) {
    throw 'Clear rewards OutputRoot must be repository-relative.'
}
$outputDirectory = [IO.Path]::GetFullPath((Join-Path $repoRoot $OutputRoot))
$repoPrefix = $repoRoot.TrimEnd('\') + '\'
if (-not $outputDirectory.StartsWith($repoPrefix, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Clear rewards OutputRoot escaped the repository.'
}

$lines = [Collections.Generic.List[string]]::new()
$lines.Add("LOSTARK_VALTAN_CLEAR_REWARDS_BOOTSTRAP`t2`t$($rewardRows.Count)")
foreach ($row in $rewardRows) { $lines.Add($row) }

$destination = Join-Path $outputDirectory 'ClearRewards.bootstrap'
Write-PublishTextCatalog -Mode $Mode -Destination $destination -Lines $lines `
    -Sources $publishSources -Context 'Valtan clear rewards' `
    -RepairCommand 'powershell -ExecutionPolicy Bypass -File Tools/ValtanPipeline/Publish-ValtanClearRewards.ps1 -Mode Publish'
