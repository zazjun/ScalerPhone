@echo off
setlocal
if "%~1"=="" if defined SCALERPHONE_M1_BUILD_ROOT (
    call "%~dp0..\..\build.cmd" "%SCALERPHONE_M1_BUILD_ROOT%\build" production
    exit /b
)
call "%~dp0..\..\build.cmd" "%~1" production
exit /b %errorlevel%
