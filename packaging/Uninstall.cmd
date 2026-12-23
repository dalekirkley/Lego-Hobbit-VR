@echo off
setlocal
if not exist "%~dp0files\uninstall.ps1" (
  echo Please extract the whole zip file to a folder first, then run Uninstall.cmd from there.
  pause
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0files\uninstall.ps1" %*
set RESULT=%ERRORLEVEL%
echo.
pause
exit /b %RESULT%
