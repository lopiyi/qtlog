@echo off
setlocal
cd /d "%~dp0"

set "QT_BIN=D:\SoftWares\Qt\6.8.3\msvc2022_64\bin"
if exist "%QT_BIN%\Qt6Core.dll" set "PATH=%QT_BIN%;%PATH%"
set "QT_QPA_PLATFORM=offscreen"

set "EXE=%~dp0out\build\ml2-debug\tests\Debug\qtlog_multilevel_tests.exe"
if not exist "%EXE%" (
    echo [qtlog tests] Test executable not found:
    echo   %EXE%
    echo Build qtlog_multilevel_tests first.
    pause
    exit /b 1
)

echo [qtlog tests] Running multilevel log tests...
"%EXE%" -platform offscreen
set "RESULT=%ERRORLEVEL%"
echo.
echo [qtlog tests] Exit code: %RESULT%
pause
exit /b %RESULT%
