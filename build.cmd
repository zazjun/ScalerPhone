@echo off
setlocal
set "SCALER_MODE=%~2"
if not defined SCALER_MODE set "SCALER_MODE=production"
set "SCALERPHONE_M0=OFF"
set "SCALERPHONE_AE=OFF"
set "SCALERPHONE_SCREEN=OFF"
set "SCALERPHONE_TESTS=OFF"
set "SCALER_TARGET="
if /i "%SCALER_MODE%"=="production" set "SCALERPHONE_TESTS=ON"
if /i "%SCALER_MODE%"=="m0" (
    set "SCALERPHONE_M0=ON"
    set "SCALER_TARGET=--target ScalerPhone_M0_Probe"
)
if /i "%SCALER_MODE%"=="ae" (
    set "SCALERPHONE_AE=ON"
    set "SCALER_TARGET=--target ScalerPhone_AE_Probe"
)
if /i "%SCALER_MODE%"=="screen" (
    set "SCALERPHONE_SCREEN=ON"
    set "SCALER_TARGET=--target ScalerPhone_M5_Probe"
)
if "%SCALERPHONE_TESTS%"=="OFF" if not defined SCALER_TARGET (
    echo Usage: build.cmd [output-directory] [production^|m0^|ae^|screen]
    exit /b 2
)
set "SCALER_BUILD=%~f1"
if not defined SCALER_BUILD set "SCALER_BUILD=%~dp0build\windows-%SCALER_MODE%"
set "SCALER_TMP=%SCALER_BUILD%\tmp"
if not exist "%SCALER_TMP%\" mkdir "%SCALER_TMP%"
if not exist "%SCALER_TMP%\" exit /b 1
set "TEMP=%SCALER_TMP%"
set "TMP=%SCALER_TMP%"
if not defined SCALER_WINSDK set "SCALER_WINSDK=10.0.26100.0"
if not defined SCALER_VS if not defined VSCMD_VER set "SCALER_VS=%ProgramFiles%\Microsoft Visual Studio\2022\Community"
if defined SCALER_VS (
    call "%SCALER_VS%\VC\Auxiliary\Build\vcvars64.bat" %SCALER_WINSDK% -vcvars_ver=14.44
    if errorlevel 1 exit /b 1
)
if not defined SCALERPHONE_TRIM_ROOT set "SCALERPHONE_TRIM_ROOT=%~dp0."
set "SCALER_COMMONLIBSSE_CONFIG="
if defined SCALER_COMMONLIBSSE_DIR set SCALER_COMMONLIBSSE_CONFIG="-DCommonLibSSE_DIR=%SCALER_COMMONLIBSSE_DIR%"
set "SCALER_CMAKE=cmake.exe"
set "SCALER_CTEST=ctest.exe"
if defined SCALER_CMAKE_BIN (
    set "SCALER_CMAKE=%SCALER_CMAKE_BIN%\cmake.exe"
    set "SCALER_CTEST=%SCALER_CMAKE_BIN%\ctest.exe"
)
"%SCALER_CMAKE%" -S "%~dp0." -B "%SCALER_BUILD%" -G "NMake Makefiles" ^
  -DCMAKE_DEPENDS_USE_COMPILER=FALSE -DCMAKE_BUILD_TYPE=RelWithDebInfo ^
  "-DCMAKE_PREFIX_PATH=%SCALER_DEPS%" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL ^
  -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded "-DFETCHCONTENT_SOURCE_DIR_SCALERPHONE_ZLIB=%SCALER_ZLIB_SOURCE%" ^
  "-DSCALERPHONE_TRIM_ROOT=%SCALERPHONE_TRIM_ROOT%" ^
  %SCALER_COMMONLIBSSE_CONFIG% ^
  -DBUILD_TESTING=%SCALERPHONE_TESTS% -DSCALERPHONE_M0_PROBE=%SCALERPHONE_M0% ^
  -DSCALERPHONE_AE_PROBE=%SCALERPHONE_AE% -DSCALERPHONE_M5_PROBE=%SCALERPHONE_SCREEN%
if errorlevel 1 exit /b 1
"%SCALER_CMAKE%" --build "%SCALER_BUILD%" %SCALER_TARGET%
if errorlevel 1 exit /b 1
if "%SCALERPHONE_TESTS%"=="ON" (
    "%SCALER_CTEST%" --test-dir "%SCALER_BUILD%" --output-on-failure
    if errorlevel 1 exit /b 1
    if "%SCALER_PRIVATE2_RECEIPT%"=="1" (
        python "%~dp0tools\packaging\build_release.py" --build-dir "%SCALER_BUILD%" --record-private2-build
        if errorlevel 1 exit /b 1
    )
)
exit /b 0
