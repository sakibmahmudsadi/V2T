@echo off
rem Double-click to install or update V2T. It runs install.ps1 from the V2T repository.
title V2T Setup
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -Command "irm https://raw.githubusercontent.com/sakibmahmudsadi/V2T/main/install/install.ps1 | iex"
echo.
pause
