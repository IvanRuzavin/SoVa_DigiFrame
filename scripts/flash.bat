@echo off
rem ---------------------------------------------------------------------------
rem  Builds the dual-core firmware (M85 + M33) and flashes it to the EK-RA8D2
rem  over the on-board J-Link.
rem
rem  Usage:  scripts\flash.bat [--no-build] [--build-only] [--pristine] [WORKSPACE]
rem
rem    --no-build   flash the last build, do not build again
rem    --build-only build, do not flash
rem    --pristine   delete the old build first and build from scratch
rem    WORKSPACE    the west workspace (the folder with .west\, zephyr\, .venv\)
rem
rem  Without WORKSPACE it uses %DIGIFRAME_WS%, then the folder that contains
rem  this repository, then a "zephyr-ws" folder next to that one.
rem  The build goes to build\ in this repository.
rem ---------------------------------------------------------------------------
setlocal EnableExtensions EnableDelayedExpansion

set "BOARD=ek_ra8d2/r7ka8d2kflcac/cm85"
for %%I in ("%~dp0..") do set "REPO=%%~fI"
set "BUILD_DIR=%REPO%\build"
set "DO_BUILD=1"
set "DO_FLASH=1"
set "PRISTINE=auto"
set "WS="

:args
if "%~1"=="" goto args_done
if /i "%~1"=="--no-build" ( set "DO_BUILD=0" & shift & goto args )
if /i "%~1"=="--build-only" ( set "DO_FLASH=0" & shift & goto args )
if /i "%~1"=="--pristine" ( set "PRISTINE=always" & shift & goto args )
if /i "%~1"=="-h"     goto usage
if /i "%~1"=="--help" goto usage
set "WS=%~f1"
shift
goto args
:args_done

rem ---- find the west workspace
if not defined WS if defined DIGIFRAME_WS set "WS=%DIGIFRAME_WS%"
if not defined WS (
    for %%I in ("%REPO%\..") do set "CAND=%%~fI"
    if exist "!CAND!\.west\config" set "WS=!CAND!"
)
if not defined WS (
    for %%I in ("%REPO%\..\..\zephyr-ws") do set "CAND=%%~fI"
    if exist "!CAND!\.west\config" set "WS=!CAND!"
)
if not defined WS (
    echo [ERROR] No west workspace found. Pass it as an argument or set DIGIFRAME_WS,
    echo         e.g.  scripts\flash.bat D:\zephyr-ws
    goto fail
)
if not exist "%WS%\.west\config" (
    echo [ERROR] "%WS%" is not a west workspace ^(no .west\config^).
    goto fail
)
if not exist "%WS%\.venv\Scripts\activate.bat" (
    echo [ERROR] No Python venv in "%WS%\.venv". Run scripts\setup_windows.ps1 first.
    goto fail
)

echo ==^> Repository: %REPO%
echo ==^> Workspace:  %WS%
echo ==^> Build dir:  %BUILD_DIR%

call "%WS%\.venv\Scripts\activate.bat"

rem ---- J-Link on the PATH
where JLink.exe >nul 2>&1
if errorlevel 1 (
    for /d %%D in ("%ProgramFiles%\SEGGER\JLink*") do set "JLINK_DIR=%%~fD"
    if defined JLINK_DIR (
        set "PATH=!JLINK_DIR!;!PATH!"
    ) else (
        echo [ERROR] JLink.exe not found. Install SEGGER J-Link or add it to the PATH.
        goto fail
    )
)

pushd "%WS%"

if "%DO_BUILD%"=="1" (
    if not exist "%REPO%\firmware\include\secrets.h" (
        echo [ERROR] firmware\include\secrets.h is missing. Copy secrets.example.h and fill it in.
        popd & goto fail
    )
    echo.
    echo ==^> Building ^(sysbuild: M85 + M33^)
    west build --sysbuild -p %PRISTINE% -d "%BUILD_DIR%" -b %BOARD% "%REPO%\firmware"
    if errorlevel 1 ( echo [ERROR] Build failed. & popd & goto fail )
) else (
    if not exist "%BUILD_DIR%\build_info.yml" (
        echo [ERROR] No build in "%BUILD_DIR%". Run without --no-build first.
        popd & goto fail
    )
)

if "%DO_FLASH%"=="0" ( popd & echo. & echo ==^> Built, not flashed. & exit /b 0 )

echo.
echo ==^> Flashing ^(M33 image, then M85 image and reset^)
west flash -d "%BUILD_DIR%"
if errorlevel 1 ( echo [ERROR] Flash failed. Is the board connected over the J-Link USB port? & popd & goto fail )
popd

echo.
echo ==^> Done. Serial log: "JLink CDC UART Port" in Device Manager, 115200 baud.
call :pause_if_clicked
exit /b 0

:usage
echo Usage: scripts\flash.bat [--no-build] [--build-only] [--pristine] [WORKSPACE]
exit /b 0

:fail
call :pause_if_clicked
exit /b 1

:pause_if_clicked
rem Keep the window open when the script was started by double-clicking it.
echo %CMDCMDLINE% | find /i "/c" >nul && pause
exit /b 0
