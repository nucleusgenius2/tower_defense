# Public CC0 source files; every download and metadata file stays on F:.
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
if(-not [IO.Path]::GetFullPath($projectRoot).StartsWith('F:\',[StringComparison]::OrdinalIgnoreCase)){throw 'F: output required'}
$taskRoot=Join-Path $projectRoot '.task/terrain-rebuild'
foreach($d in @('Temp','Downloads','Reference')){New-Item -ItemType Directory -Force -Path "$taskRoot/$d" | Out-Null}
$env:TEMP="$taskRoot/Temp";$env:TMP=$env:TEMP
$jobs=@();$manifest=@()
foreach($asset in @('grass_ground','leafy_grass','grass_path_3','aerial_grass_rock','rock_face_03','rock_01','stony_dirt_path','rock_face_01','grass_medium_01','shrub_sorrel_01')) {
    $meta="$taskRoot/Reference/ph-$asset.json"
    if(-not (Test-Path $meta)){Invoke-WebRequest -UseBasicParsing -Uri "https://api.polyhaven.com/files/$asset" -OutFile $meta}
    $data=Get-Content -LiteralPath $meta -Raw | ConvertFrom-Json
    $folder="$taskRoot/Downloads/$asset";New-Item -ItemType Directory -Force -Path $folder | Out-Null
    $entries=@()
    if($asset -in @('rock_face_01','grass_medium_01','shrub_sorrel_01')) {
        $resolution=if($asset -eq 'rock_face_01'){'2k'}else{'1k'}
        $g=$data.gltf.$resolution.gltf
        $entries+=@{Info=$g;Path='model.gltf'}
        foreach($p in $g.include.PSObject.Properties){$entries+=@{Info=$p.Value;Path=$p.Name}}
    } else {
        foreach($key in @('Diffuse','nor_dx','arm','Displacement')) {
            if($data.$key.'2k'.jpg){$entries+=@{Info=$data.$key.'2k'.jpg;Path="$key.jpg"}}
        }
    }
    foreach($entry in $entries) {
        $target=Join-Path $folder $entry.Path
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
        $manifest+=@{Asset=$asset;File=$entry.Path;Url=$entry.Info.url;MD5=$entry.Info.md5;License='CC0';Source="https://polyhaven.com/a/$asset"}
        if(Test-Path -LiteralPath $target){continue}
        $client=[Net.WebClient]::new()
        $jobs+=@{Client=$client;Task=$client.DownloadFileTaskAsync([Uri]$entry.Info.url,$target);Path=$target;Hash=$entry.Info.md5}
    }
}
foreach($job in $jobs){$job.Task.GetAwaiter().GetResult();if((Get-FileHash -LiteralPath $job.Path -Algorithm MD5).Hash -ne $job.Hash){throw "Checksum failed: $($job.Path)"};$job.Client.Dispose();Write-Output ([IO.Path]::GetFileName($job.Path))}
$manifest | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath "$taskRoot/Downloads/Manifest.json" -Encoding UTF8
Write-Output 'CC0 photogrammetry downloaded and checksummed.'
