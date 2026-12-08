@echo off
setlocal
set "SCALER_SOURCE=%~dp0"
for %%I in ("%SCALER_SOURCE%..\..") do set "SCALER_ROOT=%%~fI"
set "SCALER_BUILD=%SCALER_ROOT%\work\ScalerPhone\build-m1-nmake"
set "SCALER_CMAKE=%SCALER_ROOT%\work\tools\cmake\bin"
set "SCALER_DEPS=%SCALER_ROOT%\work\vcpkg_installed\x64-windows-static-md"
set "SCALER_TMP=%SCALER_ROOT%\work\ScalerPhone\tmp"
if defined SCALERPHONE_M1_BUILD_ROOT (
    set "SCALER_BUILD=%SCALERPHONE_M1_BUILD_ROOT%\build"
    set "SCALER_TMP=%SCALERPHONE_M1_BUILD_ROOT%\tmp"
)
if not exist "%SCALER_TMP%" mkdir "%SCALER_TMP%"
if not exist "%SCALER_TMP%" exit /b 1
set "TEMP=%SCALER_TMP%"
set "TMP=%SCALER_TMP%"
rem Toolchain location. Override SCALER_VS (Visual Studio root) or SCALER_WINSDK
rem (Windows 10 SDK version) before running if yours is not in the default place.
if not defined SCALER_VS set "SCALER_VS=%ProgramFiles%\Microsoft Visual Studio\2022\Community"
if not defined SCALER_WINSDK set "SCALER_WINSDK=10.0.26100.0"
call "%SCALER_VS%\VC\Auxiliary\Build\vcvars64.bat" %SCALER_WINSDK% -vcvars_ver=14.44
if errorlevel 1 exit /b 1
rem Use CMake's dependency scanner so localized MSVC /showIncludes output cannot hide header changes.
"%SCALER_CMAKE%\cmake.exe" -S "%SCALER_SOURCE%m1" -B "%SCALER_BUILD%" -G "NMake Makefiles" -DCMAKE_DEPENDS_USE_COMPILER=FALSE -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_PREFIX_PATH="%SCALER_DEPS%" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded -DSCALERPHONE_AE_PROBE=OFF
if errorlevel 1 exit /b 1
"%SCALER_CMAKE%\cmake.exe" --build "%SCALER_BUILD%"
if errorlevel 1 exit /b 1
"%SCALER_CMAKE%\ctest.exe" --test-dir "%SCALER_BUILD%" --output-on-failure
exit /b %errorlevel%
