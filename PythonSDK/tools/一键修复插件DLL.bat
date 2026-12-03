@echo off
chcp 65001 >nul
rem Repair an already-published Python plugin DLL:
rem   new C++ shell + new payload xlz_sdk.py / xlz_constants.py in one pass.
rem Usage: drag the plugin DLL (or its folder) onto this file.
rem Keep this file ASCII-only: cmd reads *.bat with the console code page.
if "%~1"=="" (
  echo Usage: drag your plugin DLL or plugin folder onto this file.
  pause
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0upgrade_plugin_dll.ps1" %*
set RC=%ERRORLEVEL%
if not "%RC%"=="0" pause
exit /b %RC%
