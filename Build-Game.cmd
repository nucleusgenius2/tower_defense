@echo off
rem Сборка Unreal-модуля с изолированными путями на F:.
if not exist "%~dp0Saved\Tools\Temp" mkdir "%~dp0Saved\Tools\Temp"
set "TEMP=%~dp0Saved\Tools\Temp"
set "TMP=%TEMP%"
set "PSModuleAnalysisCachePath=%~dp0Saved\Tools\ModuleAnalysisCache"
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0Tools\Build-Game.ps1"
if errorlevel 1 pause
