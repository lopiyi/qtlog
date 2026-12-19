@echo off
setlocal
cd /d "%~dp0"

rem Optional overrides from the caller environment:
rem   QTLOG_QT_BIN, QTLOG_TEST_EXE, QTLOG_ASYNC_TEST_EXE
if not defined QTLOG_QT_BIN set "QTLOG_QT_BIN=D:\SoftWares\Qt\6.8.3\msvc2022_64\bin"
if exist "%QTLOG_QT_BIN%" set "PATH=%QTLOG_QT_BIN%;%PATH%"
if not defined QTLOG_TEST_EXE set "QTLOG_TEST_EXE=%~dp0out\build\ml2-debug\tests\Debug\qtlog_multilevel_tests.exe"
if not defined QTLOG_ASYNC_TEST_EXE set "QTLOG_ASYNC_TEST_EXE=%~dp0out\build\ml2-debug\tests\Debug\qtlog_async_dispatch_tests.exe"
set "QT_QPA_PLATFORM=offscreen"

if not exist "%QTLOG_TEST_EXE%" (
    echo [qtlog tests] Multilevel test executable not found:
    echo   %QTLOG_TEST_EXE%
    pause
    exit /b 1
)
if not exist "%QTLOG_ASYNC_TEST_EXE%" (
    echo [qtlog tests] Async dispatch test executable not found:
    echo   %QTLOG_ASYNC_TEST_EXE%
    pause
    exit /b 1
)

echo [qtlog tests] Running multilevel regression tests...
"%QTLOG_TEST_EXE%" -platform offscreen
set "RESULT1=%ERRORLEVEL%"
echo.
echo [qtlog tests] Running async dispatch saturation tests...
"%QTLOG_ASYNC_TEST_EXE%"
set "RESULT2=%ERRORLEVEL%"
echo.
echo [qtlog tests] Multilevel exit code: %RESULT1%
echo [qtlog tests] Async dispatch exit code: %RESULT2%
set "RESULT="
if not "%RESULT1%"=="0" set "RESULT=%RESULT1%"
if not "%RESULT2%"=="0" set "RESULT=%RESULT2%"
if not defined RESULT set "RESULT=0"
pause
exit /b %RESULT%
