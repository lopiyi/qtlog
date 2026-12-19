@echo off
setlocal
cd /d "%~dp0"

rem Qt6 runtime directory on this machine; fall back to the existing PATH.
set "QT_BIN=D:\SoftWares\Qt\6.8.3\msvc2022_64\bin"
if exist "%QT_BIN%\Qt6Core.dll" set "PATH=%QT_BIN%;%PATH%"

set "EXE=%~dp0out\build\ml2-debug\samples\hierarchy\Debug\qtlog_hierarchy_sample.exe"
if not exist "%EXE%" (
    echo [qtlog demo] Sample executable not found:
    echo   %EXE%
    echo Build qtlog_hierarchy_sample first, or adjust EXE in this script.
    pause
    exit /b 1
)

set "LOGDIR=%~dp0out\gui-demo-logs"
echo [qtlog demo] Starting hierarchy sample...
echo [qtlog demo] Log directory: %LOGDIR%
"%EXE%" --log-dir "%LOGDIR%"
set "RC=%ERRORLEVEL%"
echo [qtlog demo] Exit code: %RC%
if not "%RC%"=="0" echo [qtlog demo] Program exited with an error.
pause
exit /b %RC%
