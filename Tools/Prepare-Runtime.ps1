# Назначение: подготовить изолированные каталоги запуска UE на F: без службы Crash Report Client и системного профиля; установленный движок не изменяется.
$ErrorActionPreference = 'Stop'
$sourceEngine = 'F:/UE_5.8/Engine'
$runtimeEngine = 'F:/TOWER_defense/Saved/Runtime/Engine'
$runtimeBinaries = "$runtimeEngine/Binaries/Win64"
function Assert-FPath([string]$Path) {
    if (-not [IO.Path]::GetFullPath($Path).StartsWith('F:\', [StringComparison]::OrdinalIgnoreCase)) { throw "Runtime path must stay on F: $Path" }
}
function Add-DirectoryLink([string]$Source, [string]$Destination) {
    Assert-FPath $Source
    Assert-FPath $Destination
    if (-not (Test-Path -LiteralPath $Destination)) {
        New-Item -ItemType Junction -Path $Destination -Value $Source | Out-Null
    } else {
        $existing = Get-Item -LiteralPath $Destination -Force
        if ($existing.LinkType -ne 'Junction' -or [IO.Path]::GetFullPath([string]$existing.Target).TrimEnd('\') -ne [IO.Path]::GetFullPath($Source).TrimEnd('\')) {
            throw "Unexpected existing runtime directory: $Destination"
        }
    }
}
function Add-ReadOnlyBinaryLink([IO.FileInfo]$Source, [string]$Destination) {
    Assert-FPath $Source.FullName
    Assert-FPath $Destination
    if (Test-Path -LiteralPath $Destination) {
        $existing = Get-Item -LiteralPath $Destination
        if ($existing.Length -eq $Source.Length -and $existing.LastWriteTimeUtc -eq $Source.LastWriteTimeUtc) { return }
        if (-not [IO.Path]::GetFullPath($Destination).StartsWith([IO.Path]::GetFullPath($runtimeEngine) + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Refusing to replace a file outside the runtime directory' }
        Remove-Item -LiteralPath $Destination -Force
    }
    New-Item -ItemType HardLink -Path $Destination -Value $Source.FullName | Out-Null
}
foreach ($directory in @($runtimeEngine, $runtimeBinaries, "$runtimeEngine/Build", "$runtimeEngine/Saved", "$runtimeEngine/Intermediate")) {
    Assert-FPath $directory
    New-Item -ItemType Directory -Path $directory -Force | Out-Null
}
foreach ($name in @('Config', 'Content', 'Plugins', 'Shaders', 'Source', 'Platforms', 'DerivedDataCache')) {
    Add-DirectoryLink "$sourceEngine/$name" "$runtimeEngine/$name"
}
Get-ChildItem -LiteralPath "$sourceEngine/Binaries" -Directory | Where-Object { $_.Name -ne 'Win64' } | ForEach-Object {
    Add-DirectoryLink $_.FullName "$runtimeEngine/Binaries/$($_.Name)"
}
Get-ChildItem -LiteralPath "$sourceEngine/Binaries/Win64" -Directory | ForEach-Object {
    Add-DirectoryLink $_.FullName "$runtimeBinaries/$($_.Name)"
}
$binaryCount = 0
Get-ChildItem -LiteralPath "$sourceEngine/Binaries/Win64" -File | Where-Object {
    $_.Extension -in @('.dll', '.modules', '.target', '.version') -or $_.Name -in @('UnrealEditor.exe', 'UnrealEditor-Cmd.exe', 'ShaderCompileWorker.exe')
} | ForEach-Object {
    Add-ReadOnlyBinaryLink $_ "$runtimeBinaries/$($_.Name)"
    $binaryCount++
}
Get-ChildItem -LiteralPath "$sourceEngine/Build" -File | Where-Object { $_.Name -notin @('InstalledBuild.txt', 'InstalledProjectBuild.txt') } | ForEach-Object {
    Add-ReadOnlyBinaryLink $_ "$runtimeEngine/Build/$($_.Name)"
}
Get-ChildItem -LiteralPath "$sourceEngine/Build" -Directory | ForEach-Object {
    Add-DirectoryLink $_.FullName "$runtimeEngine/Build/$($_.Name)"
}
foreach ($forbidden in @('Build/InstalledBuild.txt', 'Build/InstalledProjectBuild.txt', 'Binaries/Win64/CrashReportClientEditor.exe', 'Binaries/Win64/CrashReportClientEditor-Win64-Development.exe', 'Binaries/Win64/CrashReportClientEditor-Win64-Debug.exe', 'Binaries/Win64/CrashReportClient.exe')) {
    if (Test-Path -LiteralPath "$runtimeEngine/$forbidden") { throw "System-profile service must not be present in this runtime: $forbidden" }
}
# В установленной Development-сборке этот параметр обрабатывается до запуска CRC.
$coreText = [Text.Encoding]::Unicode.GetString([IO.File]::ReadAllBytes("$sourceEngine/Binaries/Win64/UnrealEditor-Core.dll"))
if (-not $coreText.Contains('-basedir=')) { throw 'The installed engine does not support the early BaseDir override' }
$sandboxText = [Text.Encoding]::Unicode.GetString([IO.File]::ReadAllBytes("$runtimeBinaries/UnrealEditor-SandboxFile.dll"))
if (-not $sandboxText.Contains('-InjectionSandbox=')) { throw 'The installed engine does not support native C: path redirection' }
[pscustomobject]@{ Engine = $runtimeEngine; Binaries = $runtimeBinaries; BinaryLinks = $binaryCount; CrashReporterPresent = $false; InstalledMarkersPresent = $false }
