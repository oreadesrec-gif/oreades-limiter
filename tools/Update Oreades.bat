@echo off
rem Installs the last version of the Oreades Limiter plugin and of the Oreades
rem File Limiter application. Close Pyramix and the application, then double-click.
title Oreades update
powershell.exe -NoProfile -ExecutionPolicy Bypass -Command "try { [Net.ServicePointManager]::SecurityProtocol = 'Tls12'; Invoke-RestMethod 'https://raw.githubusercontent.com/oreadesrec-gif/oreades-limiter/claude/friendly-knuth-uwfhrt/tools/update.ps1' | Invoke-Expression } catch { Write-Host $_ -ForegroundColor Red; exit 1 }"
set result=%errorlevel%
echo.
pause
exit /b %result%
