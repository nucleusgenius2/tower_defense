# Назначение: запуск игры с перенаправлением временных данных, DDC и файловых операций C: на F:.
param([switch]$Verify,[switch]$PrepareOnly,[switch]$Hidden,[switch]$Stress,[switch]$Review,[int]$Width=1600,[int]$Height=1000,[string]$EngineRoot='F:/UE_5.8',[string]$OutputRoot='',[string]$CaptureStartup='')
$ErrorActionPreference='Stop'
$projectRoot=Split-Path -Parent $PSScriptRoot
$launchRoot=if($OutputRoot){[IO.Path]::GetFullPath($OutputRoot)}else{Join-Path $projectRoot 'Saved/Runtime'}
foreach($path in @($projectRoot,$launchRoot,$EngineRoot)) {
    if(-not [IO.Path]::GetFullPath($path).StartsWith('F:\',[StringComparison]::OrdinalIgnoreCase)) { throw "All launch paths must stay on F: $path" }
}
if(-not (Test-Path "$projectRoot/Binaries/Win64/UnrealEditor-VerdantSiege.dll")) { throw 'Build the game first with Build-Game.cmd' }
foreach($dir in @('Temp','Shaders','VirtualC','Profile/Local','Profile/Roaming','DotNet','PowerShell')) { New-Item -ItemType Directory -Path "$launchRoot/$dir" -Force | Out-Null }
$env:TEMP="$launchRoot/Temp"; $env:TMP=$env:TEMP
$env:APPDATA="$launchRoot/Profile/Roaming"; $env:LOCALAPPDATA="$launchRoot/Profile/Local"
$env:DOTNET_CLI_HOME="$launchRoot/DotNet"; $env:DOTNET_SKIP_FIRST_TIME_EXPERIENCE='1'
$env:DOTNET_CLI_TELEMETRY_OPTOUT='1'; $env:DOTNET_EnableDiagnostics='0'; $env:PYTHONDONTWRITEBYTECODE='1'
$env:PSModuleAnalysisCachePath="$launchRoot/PowerShell/ModuleAnalysisCache"
$cacheRoot=if($OutputRoot){Join-Path $launchRoot 'DerivedDataCache'}else{Join-Path $projectRoot 'DerivedDataCache'}
[Environment]::SetEnvironmentVariable('UE-LocalDataCachePath',$cacheRoot,'Process')
$runtime=& "$PSScriptRoot/Prepare-Runtime.ps1"
$runtimeBinaries=$runtime.Binaries
if($runtime.CrashReporterPresent -or $runtime.InstalledMarkersPresent) { throw 'Unsafe runtime service paths' }
$logName=if($Verify){'Verification'}else{'Game'}
$arguments=@(
    ('"{0}/VerdantSiege.uproject"' -f $projectRoot),'-game','-windowed',"-ResX=$Width","-ResY=$Height",
    '-unattended','-NoSplash','-NotInstalled','-NotInstalledEngine','-notraceserver','-traceautostart=0','-DDC=VerdantSiegeFOnly',
    ('-basedir="{0}"' -f $runtimeBinaries),('-InjectionSandbox="C:/;{0}/VirtualC/"' -f $launchRoot),
    ('-ShaderWorkingDir="{0}/Shaders"' -f $launchRoot),('-LocalDataCachePath="{0}"' -f $cacheRoot),
    ('-abslog="{0}/{1}.log"' -f $launchRoot,$logName)
)
if($Verify){$arguments+='-SiegeVerify'}
if($Hidden){$arguments+=@('-RenderOffScreen','-ForceRes')}
if($Stress) { $arguments+='-SiegeStress' }
if($Review) { $arguments+='-SiegeReview' }
if($CaptureStartup) {
    $capturePath=[IO.Path]::GetFullPath($CaptureStartup)
    if(-not $capturePath.StartsWith('F:\',[StringComparison]::OrdinalIgnoreCase)){throw 'Startup screenshots must stay on F:'}
    $arguments+=('-SiegeStartupScreenshot="{0}"' -f $capturePath)
}
if($OutputRoot) {
    $arguments+=('-UserDir="{0}/Profile/"' -f $launchRoot)
    $arguments+=('-SiegeVerificationDir="{0}/Results"' -f $launchRoot)
}
if($PrepareOnly) { [pscustomobject]@{Executable="$EngineRoot/Engine/Binaries/Win64/UnrealEditor.exe";Arguments=$arguments;OutputRoot=$launchRoot}; return }
$style=if($Hidden){'Hidden'}else{'Normal'}
$process=Start-Process -FilePath "$EngineRoot/Engine/Binaries/Win64/UnrealEditor.exe" -ArgumentList $arguments -WorkingDirectory $projectRoot -WindowStyle $style -PassThru
[pscustomobject]@{ProcessId=$process.Id;Log="$launchRoot/$logName.log";Verification=[bool]$Verify}
