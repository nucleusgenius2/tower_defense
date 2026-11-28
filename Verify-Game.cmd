@echo off
if not exist "%~dp0.task\verification\Temp" mkdir "%~dp0.task\verification\Temp"
set "TEMP=%~dp0.task\verification\Temp"
set "TMP=%TEMP%"
set "PSModuleAnalysisCachePath=%~dp0.task\verification\ModuleAnalysisCache"
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0Tools\Launch-Game.ps1" -Verify -Hidden
if errorlevel 1 pause
