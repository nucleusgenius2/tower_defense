@echo off
setlocal
if /I not "%~d0"=="F:" (
    echo Verdant Siege must be launched from drive F:.
    goto :failed
)
if not exist "F:\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" (
    echo Unreal Engine 5.8 was not found in F:\UE_5.8.
    goto :failed
)

set "TOOLS_ROOT=%~dp0Saved\Tools"
if defined SIEGE_TASK_ROOT set "TOOLS_ROOT=%SIEGE_TASK_ROOT%\Tools"
if /I not "%TOOLS_ROOT:~0,3%"=="F:\" goto :failed
set "TEMP=%TOOLS_ROOT%\Temp"
set "TMP=%TEMP%"
set "PSModuleAnalysisCachePath=%TOOLS_ROOT%\ModuleAnalysisCache"
set "APPDATA=%TOOLS_ROOT%\Profile\Roaming"
set "LOCALAPPDATA=%TOOLS_ROOT%\Profile\Local"
for %%D in ("%TEMP%" "%APPDATA%" "%LOCALAPPDATA%") do (
    if not exist "%%~D\." mkdir "%%~D"
    if not exist "%%~D\." goto :failed
)

if not exist "%~dp0Binaries\Win64\UnrealEditor-VerdantSiege.dll" (
    echo Building Verdant Siege for the first launch...
    powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0Tools\Build-Game.ps1" -BuildTag launch
    if errorlevel 1 goto :failed
)

powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0Tools\Launch-Game.ps1" %*
if errorlevel 1 goto :failed
exit /b 0

:failed
echo.
echo Verdant Siege could not start. See the message above.
pause
exit /b 1
