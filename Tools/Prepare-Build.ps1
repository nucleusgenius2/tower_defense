# Назначение: подготовить отдельную копию сборщика с системными каталогами на F:, не изменяя установленный Unreal Engine.
$ErrorActionPreference = 'Stop'
$taskRoot = 'F:/TOWER_defense/Saved/Tools/Build'
$toolSource = 'F:/UE_5.8/Engine/Binaries/DotNET/UnrealBuildTool'
$runtimeRoot = "$taskRoot/Runtime"
$sourceRoot = "$taskRoot/Source"
$dotnetRoot = 'F:/UE_5.8/Engine/Binaries/ThirdParty/DotNet/10.0/win-x64'
foreach ($directory in @($runtimeRoot, $sourceRoot, "$taskRoot/Temp", "$taskRoot/Profile/Local", "$taskRoot/Profile/Documents", "$taskRoot/Profile/ProgramData", "$taskRoot/DotNet")) {
    if (-not [IO.Path]::GetFullPath($directory).StartsWith('F:\', [StringComparison]::OrdinalIgnoreCase)) { throw 'All output must be on F:' }
    New-Item -ItemType Directory -Path $directory -Force | Out-Null
}
$env:TEMP = "$taskRoot/Temp"
$env:TMP = $env:TEMP
$env:DOTNET_CLI_HOME = "$taskRoot/DotNet"
$env:DOTNET_SKIP_FIRST_TIME_EXPERIENCE = '1'
$env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'
$env:DOTNET_NOLOGO = '1'
$env:DOTNET_EnableDiagnostics = '0'
Copy-Item -Path "$toolSource/*" -Destination $runtimeRoot -Recurse -Force

$buildSource = 'F:/UE_5.8/Engine/Source/Programs/Shared/EpicGames.Build'
$unrealSource = [IO.File]::ReadAllText("$buildSource/Unreal.cs")
function Replace-MethodBody([string]$text, [string]$signature, [string]$body) {
    $start = $text.IndexOf($signature, [StringComparison]::Ordinal)
    if ($start -lt 0) { throw "Missing method $signature" }
    $open = $text.IndexOf('{', $start)
    $depth = 1
    $end = $open + 1
    while ($depth -gt 0 -and $end -lt $text.Length) {
        if ($text[$end] -eq '{') { $depth++ }
        if ($text[$end] -eq '}') { $depth-- }
        $end++
    }
    if ($depth -ne 0) { throw 'Unbalanced method body' }
    return $text.Substring(0, $open) + "{`n$body`n}" + $text.Substring($end)
}
$unrealSource = [regex]::Replace($unrealSource,
    '(?s)private static DirectoryReference GetApplicationSettingDirectory\(\) =>.*?;',
    ('private static DirectoryReference GetApplicationSettingDirectory() => new DirectoryReference("{0}/Profile/ProgramData");' -f $taskRoot))
$unrealSource = Replace-MethodBody $unrealSource 'private static DirectoryReference GetUserSettingDirectory()' ('return new DirectoryReference("{0}/Profile/Local");' -f $taskRoot)
$unrealSource = Replace-MethodBody $unrealSource 'private static DirectoryReference? GetUserDirectory()' ('return new DirectoryReference("{0}/Profile/Documents");' -f $taskRoot)
$unrealSource = Replace-MethodBody $unrealSource 'private static DirectoryReference FindRootDirectory()' 'return new DirectoryReference("F:/UE_5.8");'
[IO.File]::WriteAllText("$sourceRoot/Unreal.cs", "// Назначение: локальная копия путей сборщика Unreal; все его служебные каталоги перенаправлены на F:.`n" + $unrealSource)
[IO.File]::WriteAllText("$sourceRoot/DotnetProjectInfo.cs", "// Назначение: неизменённая логика описания проектов из EpicGames.Build для локального сборщика.`n" + [IO.File]::ReadAllText("$buildSource/DotnetProjectInfo.cs"))
Get-ChildItem -LiteralPath $buildSource -Filter '*.cs' -File -Recurse | Where-Object { $_.FullName -notmatch '[\\/](obj|bin)[\\/]' -and $_.DirectoryName -ne [IO.Path]::GetFullPath($buildSource) } | ForEach-Object {
    $relative = $_.FullName.Substring([IO.Path]::GetFullPath($buildSource).TrimEnd('\').Length + 1)
    $destination = Join-Path $sourceRoot $relative
    New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
    [IO.File]::WriteAllText($destination, "// Назначение: неизменённая вспомогательная логика EpicGames.Build для локального сборщика.`n" + [IO.File]::ReadAllText($_.FullName))
}
$originalVersion = [Reflection.AssemblyName]::GetAssemblyName("$toolSource/EpicGames.Build.dll").Version.ToString()
$assemblyInfo = "// Назначение: сохранить идентичность библиотеки путей локального сборщика.`nusing System.Reflection;`n[assembly: AssemblyVersion(`"$originalVersion`")]`n"
[IO.File]::WriteAllText("$sourceRoot/AssemblyInfo.cs", $assemblyInfo)

$referenceVersion = Get-ChildItem -LiteralPath "$dotnetRoot/packs/Microsoft.NETCore.App.Ref" -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$referenceRoot = Join-Path $referenceVersion.FullName 'ref/net10.0'
$references = @(Get-ChildItem -LiteralPath $referenceRoot -Filter '*.dll' -File)
$referenceNames = @{}
foreach ($reference in $references) { $referenceNames[$reference.Name] = $true }
$extraReferences = Get-ChildItem -LiteralPath $toolSource -Filter '*.dll' -File | Where-Object { $_.Name -ne 'EpicGames.Build.dll' -and -not $referenceNames.ContainsKey($_.Name) }
foreach ($reference in $extraReferences) {
    try { $null = [Reflection.AssemblyName]::GetAssemblyName($reference.FullName); $references += $reference } catch {}
}
$sdk = Get-ChildItem -LiteralPath "$dotnetRoot/sdk" -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$references += Get-ChildItem -LiteralPath $sdk.FullName -Filter 'Microsoft.Build*.dll' -File | Where-Object { $_.Name -notin $references.Name }
$arguments = @('/noconfig', '/nostdlib+', '/target:library', '/langversion:preview', '/nullable:enable', '/unsafe+', "/out:$runtimeRoot/EpicGames.Build.dll")
$arguments += $references | ForEach-Object { '/reference:"' + $_.FullName + '"' }
$arguments += Get-ChildItem -LiteralPath $sourceRoot -Filter '*.cs' -File -Recurse | Where-Object { $_.Name -ne 'PathProbe.cs' } | ForEach-Object { '"' + $_.FullName + '"' }
[IO.File]::WriteAllLines("$taskRoot/compile-paths.rsp", $arguments)
& "$dotnetRoot/dotnet.exe" "$($sdk.FullName)/Roslyn/bincore/csc.dll" "@$taskRoot/compile-paths.rsp"
if ($LASTEXITCODE -ne 0) { throw 'Cannot compile F-only path library' }
if ([Reflection.AssemblyName]::GetAssemblyName("$runtimeRoot/EpicGames.Build.dll").Version.ToString() -ne $originalVersion) { throw 'Assembly identity mismatch' }
Write-Output "F-only build runtime prepared: $runtimeRoot"

New-Item -ItemType Directory -Path 'F:/TOWER_defense/Intermediate/Build' -Force | Out-Null
# Пустой валидный XML-кэш формата 2: не читать и не создавать системные конфигурации AppData.
[IO.File]::WriteAllBytes('F:/TOWER_defense/Intermediate/Build/XmlConfigCache.bin', [byte[]](2,0,0,0,0,0,0,0,0,0,0,0))
