@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0build_windows.ps1" -Configuration Debug -RtcgOnly
exit /b %ERRORLEVEL%
