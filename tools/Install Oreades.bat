@echo off
rem Installs the Oreades Limiter plugin and the Oreades File Limiter application
rem that are in this folder. No download, no account. Close Pyramix first.
title Oreades installation
if not exist "%~dp0update.ps1" (
  echo Right-click the .zip, choose Extract All, and start this file from the folder that opens.
  echo.
  pause
  exit /b 1
)
set "OREADES_FROM=%~dp0"
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -Command "try { & (Join-Path $env:OREADES_FROM 'update.ps1') -From $env:OREADES_FROM } catch { Write-Host $_ -ForegroundColor Red; exit 1 }"
set result=%errorlevel%
echo.
pause
exit /b %result%
