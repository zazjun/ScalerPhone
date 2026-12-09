@echo off
setlocal
if defined SCALER_WORKSPACE set "SCALER_ROOT=%SCALER_WORKSPACE%"
if not defined SCALER_ROOT for %%I in ("%~dp0..\..\..\..\..\..") do set "SCALER_ROOT=%%~fI"
set "SCALER_BUILD=%TEMP%\ScalerPhone\build-redesign-mesh"
if not "%~1"=="" set "SCALER_BUILD=%~f1"
set "SCALER_CMAKE=%SCALER_ROOT%\work\tools\cmake\bin\cmake.exe"
set "SCALER_TMP=%SCALER_ROOT%\work\ScalerPhone\tmp"
if not exist "%SCALER_TMP%" mkdir "%SCALER_TMP%"
set "TEMP=%SCALER_TMP%"
set "TMP=%SCALER_TMP%"

rem Toolchain location. Override SCALER_VS (Visual Studio root) or SCALER_WINSDK
rem (Windows 10 SDK version) before running if yours is not in the default place.
if not defined SCALER_VS set "SCALER_VS=%ProgramFiles%\Microsoft Visual Studio\2022\Community"
if not defined SCALER_WINSDK set "SCALER_WINSDK=10.0.26100.0"
call "%SCALER_VS%\VC\Auxiliary\Build\vcvars64.bat" %SCALER_WINSDK% -vcvars_ver=14.44
if errorlevel 1 exit /b 1
"%SCALER_CMAKE%" -S "%~dp0." -B "%SCALER_BUILD%" -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded -DNIFLY_SOURCE="%SCALER_ROOT%\work\ScalerPhone\nifly"
if errorlevel 1 exit /b 1
"%SCALER_CMAKE%" --build "%SCALER_BUILD%"
exit /b %errorlevel%
