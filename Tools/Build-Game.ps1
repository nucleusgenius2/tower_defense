# Назначение: сборка Unreal-модуля с изолированными системными путями только на F:.
param([string]$EngineRoot='F:/UE_5.8',[ValidatePattern('^[a-zA-Z0-9-]*$')][string]$BuildTag='',[ValidateRange(0,65535)][int]$ModuleSuffix=0,[string]$OutputRoot='')
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
$buildRoot=if($OutputRoot){[IO.Path]::GetFullPath($OutputRoot)}else{Join-Path $projectRoot 'Saved/Tools/Build'}
$runtime=Join-Path $projectRoot 'Saved/Tools/Build/Runtime'
$buildLog=if($BuildTag){Join-Path $buildRoot "Build-$BuildTag.log"}else{Join-Path $buildRoot 'Build.log'}
foreach($path in @($projectRoot,$EngineRoot,$buildRoot)) {
    if(-not [IO.Path]::GetFullPath($path).StartsWith('F:\',[StringComparison]::OrdinalIgnoreCase)) { throw "All build paths must stay on F: $path" }
}
foreach($dir in @('Temp','DotNet','Profile/Local','Profile/Roaming','PowerShell')) { New-Item -ItemType Directory -Path "$buildRoot/$dir" -Force | Out-Null }
$env:TEMP="$buildRoot/Temp"; $env:TMP=$env:TEMP
$env:APPDATA="$buildRoot/Profile/Roaming"; $env:LOCALAPPDATA="$buildRoot/Profile/Local"
$env:DOTNET_CLI_HOME="$buildRoot/DotNet"; $env:DOTNET_SKIP_FIRST_TIME_EXPERIENCE='1'
$env:DOTNET_CLI_TELEMETRY_OPTOUT='1'; $env:DOTNET_EnableDiagnostics='0'; $env:MSBUILDDISABLENODEREUSE='1'
$env:PSModuleAnalysisCachePath="$buildRoot/PowerShell/ModuleAnalysisCache"
if(-not (Test-Path "$runtime/UnrealBuildTool.dll")) { & "$PSScriptRoot/Prepare-Build.ps1" }
$configCache=Join-Path $projectRoot 'Intermediate/Build/XmlConfigCache.bin'
if(-not (Test-Path -LiteralPath $configCache)) {
    New-Item -ItemType Directory -Path (Split-Path -Parent $configCache) -Force | Out-Null
    [IO.File]::WriteAllBytes($configCache,[byte[]](2,0,0,0,0,0,0,0,0,0,0,0))
}
Push-Location "$EngineRoot/Engine/Source"
try {
    $moduleArgs=@(); if($ModuleSuffix -gt 0) { $moduleArgs+="-ModuleWithSuffix=VerdantSiege,$ModuleSuffix" }
    & "$EngineRoot/Engine/Binaries/ThirdParty/DotNet/10.0/win-x64/dotnet.exe" "$runtime/UnrealBuildTool.dll" VerdantSiegeEditor Win64 Development "-rootdirectory=$EngineRoot" "-Project=$projectRoot/VerdantSiege.uproject" "-XmlConfigCache=$configCache" -WaitMutex -NoUBA -NoXGE -NoHotReloadFromIDE @moduleArgs "-UBARootDir=$buildRoot/UBA" "-Log=$buildLog"
    if($LASTEXITCODE -ne 0) { throw "Build failed: $LASTEXITCODE" }
} finally { Pop-Location }
