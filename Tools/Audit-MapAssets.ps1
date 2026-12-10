# Audit or remove obsolete Content files using the current map's explicit inventory.
param([switch]$RemoveUnused,[switch]$SkipLocked,[string]$ReportPath='',[string[]]$RemoveOnly=@())
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath((Split-Path -Parent $PSScriptRoot)).TrimEnd('\')
$contentRoot=Join-Path $projectRoot 'Content'
if(-not $projectRoot.StartsWith('F:\',[StringComparison]::OrdinalIgnoreCase)){throw 'Asset operations must stay on F:'}
if((Get-Item -LiteralPath $contentRoot).Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Content must not be a link'}
if(@(Get-ChildItem -LiteralPath $contentRoot -Recurse -Force -Attributes ReparsePoint).Count){throw 'Links inside Content require a separate audit'}
$manifest=Get-Content -LiteralPath (Join-Path $projectRoot 'Config/MapAssets.json') -Raw | ConvertFrom-Json
$expected=@{}
foreach($relative in $manifest.files){
    if($relative -notmatch '^Content/' -or $relative -match '(^|/)\.\.(/|$)|[:\\]'){throw "Invalid inventory path: $relative"}
    $absolute=[IO.Path]::GetFullPath((Join-Path $projectRoot $relative))
    if(-not $absolute.StartsWith($contentRoot+'\',[StringComparison]::OrdinalIgnoreCase)){throw "Path leaves Content: $relative"}
    if(-not(Test-Path -LiteralPath $absolute -PathType Leaf)){throw "Map dependency is missing: $relative"}
    $expected[$relative]=$absolute
}
# Validate the active material entry points and all project package references
# before deletion. A source change cannot silently retire a required material.
$source=[IO.File]::ReadAllText((Join-Path $projectRoot 'Source/VerdantSiege/SiegeMaterials.cpp'))
$runtime=$source.Substring($source.IndexOf('void ASiegeGameMode::CreateMaterials()'))
foreach($match in [regex]::Matches($runtime,'Get\(TEXT\("([A-Za-z0-9_]+)"\),')){
    $relative='Content/Materials/'+$match.Groups[1].Value+'.uasset'
    if(-not $expected.ContainsKey($relative)){throw "Active material is not inventoried: $relative"}
}
foreach($match in [regex]::Matches($runtime,'TEXT\("((?:PBR|Platforms|Effects|UI|Units|Foliage|Rocks|Terrain|ValleyAncient)/[^"\r\n]+\.(?:png|jpe?g|mesh|bin|height))"\)')){
    $relative='Content/Art/'+$match.Groups[1].Value
    if(-not $expected.ContainsKey($relative)){throw "Explicit runtime art is not inventoried: $relative"}
}
$ancientScene=[IO.File]::ReadAllText((Join-Path $projectRoot 'Source/VerdantSiege/SiegeAncientValley.cpp'))
foreach($match in [regex]::Matches($ancientScene,'/Game/ValleyAncient/Meshes/([A-Za-z0-9_]+)\.\1')){
    $relative='Content/ValleyAncient/Meshes/'+$match.Groups[1].Value+'.uasset'
    if(-not $expected.ContainsKey($relative)){throw "Ancient Valley mesh is not inventoried: $relative"}
}
$registryRefs=@{}
$importMetadataRefs=@{}
# Imported UE packages can encode numeric FName suffixes separately. A byte
# text scan then sees ff_flow24 where the actual package is ff_flow24_2.
# Use the importer-recorded Asset Registry graph for hash-matched native assets.
foreach($recordPath in @('Content/M5VFXRPG2/Source.json','Content/ProjectileExamples/Source.json','Content/NiagaraExplosion01/Source.json','Content/CinematicFX/Source.json','Content/BeamPack/Source.json','Content/TechFrontAudio/Explosions/Source.json','Content/TechFrontAudio/TowerShots/Source.json','Content/Cliff_Rock_Pack01/Source.json','Content/RockyDesert/Source.json','Content/Art/ValleyAncient/Source.json')) {
    if(-not $expected.ContainsKey($recordPath)){continue}
    $record=Get-Content -LiteralPath $expected[$recordPath] -Raw | ConvertFrom-Json
    foreach($asset in $record.files) {
        $hasRegistry=$null -ne $asset.PSObject.Properties['registry_dependencies']
        $hasMetadata=$null -ne $asset.PSObject.Properties['import_metadata_paths']
        if(!$hasRegistry -and !$hasMetadata){continue}
        if(-not $expected.ContainsKey($asset.file)){throw "Native asset is not inventoried: $($asset.file)"}
        if((Get-FileHash -LiteralPath $expected[$asset.file] -Algorithm SHA256).Hash -ne $asset.sha256){throw "Native asset dependency record is stale: $($asset.file)"}
        if($hasRegistry){$registryRefs[$asset.file]=@($asset.registry_dependencies)}
        if($hasMetadata){$importMetadataRefs[$asset.file]=@($asset.import_metadata_paths)}
    }
}
foreach($relative in @($expected.Keys | Where-Object {$_ -like '*.uasset'})){
    if($registryRefs.ContainsKey($relative)) {
        foreach($package in $registryRefs[$relative]) {
            if($package -notmatch '^/Game/[A-Za-z0-9_/-]+$'){throw "Invalid native package reference: $package"}
            $dependency='Content/'+$package.Substring(6)+'.uasset'
            if(-not $expected.ContainsKey($dependency)){throw "Uninventoried native package dependency in ${relative}: $dependency"}
        }
        continue
    }
    $bytes=[IO.File]::ReadAllBytes($expected[$relative])
    $packageFolder='/Game'+(Split-Path -Parent $relative).Replace('\','/').Substring('Content'.Length)
    foreach($encoding in @([Text.Encoding]::UTF8,[Text.Encoding]::Unicode)){
        foreach($match in [regex]::Matches($encoding.GetString($bytes),'/Game/[A-Za-z0-9_./-]+')){
            # Some importers also serialize the asset's destination folder.
            if($match.Value -eq $packageFolder){continue}
            $package=($match.Value -split '\.')[0]
            if($importMetadataRefs.ContainsKey($relative) -and $package -cin $importMetadataRefs[$relative]){continue}
            $dependency='Content/'+$package.Substring(6)+'.uasset'
            if(-not $expected.ContainsKey($dependency)){throw "Uninventoried package dependency in ${relative}: $dependency"}
        }
    }
}
$unused=@(Get-ChildItem -LiteralPath $contentRoot -Recurse -File -Force | Where-Object {
    -not $expected.ContainsKey($_.FullName.Substring($projectRoot.Length+1).Replace('\','/'))
})
$allUnusedCount=$unused.Count
if($RemoveOnly.Count){
    foreach($relative in $RemoveOnly){if($relative -notmatch '^Content/' -or $relative -match '(^|/)\.\.(/|$)|[:\\]'){throw "Invalid cleanup scope: $relative"}}
    $unused=@($unused | Where-Object {$_.FullName.Substring($projectRoot.Length+1).Replace('\','/') -in $RemoveOnly})
}
$records=@($unused | ForEach-Object {
    [ordered]@{path=$_.FullName.Substring($projectRoot.Length+1).Replace('\','/');bytes=$_.Length;sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash}
})
$bytes=($unused | Measure-Object Length -Sum).Sum
$locked=@()
if($RemoveUnused){
    foreach($file in $unused){
        $absolute=[IO.Path]::GetFullPath($file.FullName)
        if(-not $absolute.StartsWith($contentRoot+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Refusing a deletion outside Content'}
        try { Remove-Item -LiteralPath $absolute -Force -ErrorAction Stop }
        catch [IO.IOException] {
            if(-not $SkipLocked){throw}
            $locked+=$file.FullName.Substring($projectRoot.Length+1).Replace('\','/')
        }
    }
    $directories=if(!$RemoveOnly.Count){Get-ChildItem -LiteralPath $contentRoot -Directory -Recurse -Force | Sort-Object {$_.FullName.Length} -Descending}
    foreach($directory in $directories){
        if(-not $directory.FullName.StartsWith($contentRoot+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Refusing a directory outside Content'}
        if(-not @(Get-ChildItem -LiteralPath $directory.FullName -Force).Count){Remove-Item -LiteralPath $directory.FullName -Force}
    }
    foreach($record in $records){if($record.path -notin $locked -and (Test-Path -LiteralPath (Join-Path $projectRoot $record.path))){throw "Obsolete file remains: $($record.path)"}}
}
$report=[ordered]@{removed=[bool]$RemoveUnused;keptFiles=$expected.Count;unusedFiles=$records.Count;totalUnusedFiles=$allUnusedCount;scope=$RemoveOnly;unusedBytes=$bytes;lockedFiles=$locked;files=$records}
if($ReportPath){
    $absoluteReport=[IO.Path]::GetFullPath($ReportPath)
    if(-not $absoluteReport.StartsWith('F:\',[StringComparison]::OrdinalIgnoreCase)){throw 'Audit reports must stay on F:'}
    [IO.File]::WriteAllText($absoluteReport,($report | ConvertTo-Json -Depth 6),[Text.UTF8Encoding]::new($false))
}
[pscustomobject]@{Removed=[bool]$RemoveUnused;KeptFiles=$expected.Count;UnusedFiles=$records.Count;LockedFiles=$locked.Count;UnusedMB=[math]::Round($bytes/1MB,2)}
