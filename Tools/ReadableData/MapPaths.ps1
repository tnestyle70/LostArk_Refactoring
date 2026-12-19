# MapTool과 게시기가 같은 맵 폴더를 사용한다. 별도 검사 프로젝트에는 경로 목록이 없을 수 있다.
function Resolve-MapAuthoringPath {
    param([string]$Root, [string]$RelativePath)

    $original = [IO.Path]::GetFullPath((Join-Path $Root $RelativePath))
    $request = $RelativePath.Replace('\', '/')
    if ($request -cmatch '^Data/Worlds/([A-Za-z0-9_]+)/([^/]+\.world\.json|StageMarkers\.json)$') {
        $area = $Matches[1]
        $child = 'World/' + $Matches[2]
    } elseif ($request -cmatch '^Data/Navigation/([A-Za-z0-9_]+)(\.[A-Za-z0-9_-]+)?\.(navpaint|navblockers|navregions|navgrid\.json)$') {
        $area = $Matches[1]
        $names = @{ navpaint = 'Paint'; navblockers = 'Blockers'; navregions = 'Regions'; 'navgrid.json' = 'Grid' }
        $child = 'Navigation/' + $names[$Matches[3]] + $Matches[2] + '.' + $Matches[3]
    } elseif ($request -cmatch '^Data/Maps/Authoring/([A-Za-z0-9_]+)/\1\.(mapplacements|worldsequences\.json)$') {
        $area = $Matches[1]
        $child = 'Placements/Scene/{0}.' + $Matches[2]
    } else {
        return $original
    }
    $catalog = Join-Path $Root 'Data/Catalog/Maps.json'
    if (-not (Test-Path -LiteralPath $catalog)) {
        if (Test-Path -Path (Join-Path $Root 'Data/Maps/*/Map.json')) {
            throw "Missing map folder catalog: $catalog"
        }
        return $original
    }
    $routes = Get-Content -LiteralPath $catalog -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($routes.schema -cne 'lostark.map-folders' -or $routes.formatVersion -ne 1) {
        throw "Invalid map folder catalog: $catalog"
    }
    $folder = $routes.areas.$area.folder
    if ($folder -isnot [string] -or $folder -cnotmatch '^[A-Za-z][A-Za-z0-9_]*$') {
        throw "Invalid map folder for $area"
    }
    if ($child.StartsWith('Placements/')) { $child = $child -f $folder }
    $target = Join-Path $Root "Data/Maps/$folder/$child"
    if (-not [IO.File]::Exists((Join-Path $Root "Data/Maps/$folder/Map.json")) -or
        ([IO.File]::Exists($original) -and -not [IO.File]::Exists($target))) {
        throw "Missing map authoring document for $area at $target"
    }
    return [IO.Path]::GetFullPath($target)
}
