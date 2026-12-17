@echo off
setlocal
cd /d "%~dp0"

set "DBX="
if exist "C:\DOSBox-X\dosbox-x.exe" set "DBX=C:\DOSBox-X\dosbox-x.exe"
if not defined DBX if exist "%~dp0DOSBox-X\dosbox-x.exe" set "DBX=%~dp0DOSBox-X\dosbox-x.exe"
if not defined DBX if exist "%~dp0dosbox-x.exe" set "DBX=%~dp0dosbox-x.exe"
if not defined DBX for %%I in (dosbox-x.exe) do if not "%%~$PATH:I"=="" set "DBX=%%~$PATH:I"
if not defined DBX (
    echo DOSBox-X was not found.
    echo Install DOSBox-X, or put dosbox-x.exe in C:\DOSBox-X, next to this file, or on PATH.
    pause
    exit /b 1
)

if not exist "dist\TXOSFLOP.IMG" (
    echo dist\TXOSFLOP.IMG is missing. Run REBUILD.BAT first.
    pause
    exit /b 1
)
if not exist "dist\TXOS.IMG" (
    echo dist\TXOS.IMG is missing. Run REBUILD.BAT first.
    pause
    exit /b 1
)

echo Booting TX/OS from hard disk C: ^(the floppy is mounted as A:^)...
"%DBX%" -noprimaryconf -nolocalconf -set "fdc, primary enable=true" -set "fdc, primary pnp=true" -set "fdc, primary auto-attach to int 13h=true" -set "fdc, primary mode=ps2" -set "fdc, primary chip=82077aa" -set "cpu cycles=max" -c "imgmount a dist\TXOSFLOP.IMG -t floppy" -c "imgmount 2 dist\TXOS.IMG -t hdd -fs none" -c "boot C:"
exit /b %errorlevel%
