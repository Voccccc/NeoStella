@echo off
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\build-native.ps1" %*
set "BUILD_RESULT=%ERRORLEVEL%"
if "%~1"=="" pause
exit /b %BUILD_RESULT%
