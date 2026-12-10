@echo off
setlocal
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0ciao\Prepare-And-Build.ps1"
if errorlevel 1 goto failed
echo.
echo CiaoSetup.exe is ready in "%~dp0dist"
pause
exit /b 0
:failed
echo.
echo Build failed. The details are in "%~dp0work\Build-Ciao.log"
pause
exit /b 1
