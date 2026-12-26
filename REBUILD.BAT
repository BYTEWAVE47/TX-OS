@echo off
setlocal
cd /d "%~dp0"

powershell -NoProfile -ExecutionPolicy Bypass -File "tools\build.ps1" %*
set "RC=%ERRORLEVEL%"
echo.
if not "%RC%"=="0" (
    echo Build failed with exit code %RC%.
    pause
    exit /b %RC%
)
echo Build finished. Run BOOT-FLOPPY.BAT or BOOT-HDD.BAT to start TX/OS.
pause
exit /b 0
