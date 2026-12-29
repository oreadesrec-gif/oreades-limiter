@echo off
rem Installs the last published version of the Oreades Limiter plugin and of the
rem Oreades File Limiter application. No account. Close Pyramix and the
rem application, then double-click.
title Oreades update
set "OREADES_UPDATE=%TEMP%\Oreades update.ps1"
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -Command "$ErrorActionPreference = 'Stop'; $ProgressPreference = 'SilentlyContinue'; try { [Net.ServicePointManager]::SecurityProtocol = 'Tls12'; Invoke-WebRequest -UseBasicParsing -Uri 'https://github.com/oreadesrec-gif/oreades-limiter/releases/latest/download/update.ps1' -OutFile $env:OREADES_UPDATE; & $env:OREADES_UPDATE } catch { Write-Host $_ -ForegroundColor Red; exit 1 }"
set result=%errorlevel%
del "%OREADES_UPDATE%" >nul 2>&1
echo.
pause
exit /b %result%
