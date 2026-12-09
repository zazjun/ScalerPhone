
include(FetchContent)
set(SCALERPHONE_ZLIB_ARCHIVE "https://www.zlib.net/zlib-1.4.tar.xz" CACHE STRING "Optional path to the pinned zlib source archive")
FetchContent_Declare(scalerphone_zlib
    URL "${SCALERPHONE_ZLIB_ARCHIVE}"
    URL_HASH SHA256=4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR scalerphone-decoder-only)
FetchContent_MakeAvailable(scalerphone_zlib)
add_library(ScalerPhone_Inflate STATIC)
foreach(file adler32.c crc32.c inffast.c inflate.c inftrees.c uncompr.c zutil.c)
    target_sources(ScalerPhone_Inflate PRIVATE "${scalerphone_zlib_SOURCE_DIR}/${file}")
endforeach()
target_include_directories(ScalerPhone_Inflate PUBLIC "${scalerphone_zlib_SOURCE_DIR}")

# Original local headers have unique names; keep implementation includes independent of folder layout.
foreach(component core scaling targeting handset input hooks persistence settings integration integration/abi ui rendering)
    include_directories("${PROJECT_SOURCE_DIR}/src/${component}")
endforeach()
include_directories("${PROJECT_SOURCE_DIR}/tools/probes/ae" "${PROJECT_SOURCE_DIR}/tools/probes/screen")

add_library(ScalerPhone_Localization STATIC src/settings/Localization.cpp)
target_compile_features(ScalerPhone_Localization PUBLIC cxx_std_20)
target_compile_definitions(ScalerPhone_Localization PRIVATE "$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN;NOMINMAX>")
target_compile_options(ScalerPhone_Localization PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/W4;/utf-8>")
add_library(ScalerPhone_ScaleControl STATIC
    src/scaling/ScaleControl.cpp src/input/InputDispatch.cpp src/targeting/RemoteTargetProbe.cpp
    src/scaling/GtsMotion.cpp src/settings/Settings.cpp src/scaling/PlacedScale.cpp src/ui/PhoneHudPacket.cpp)
target_compile_features(ScalerPhone_ScaleControl PUBLIC cxx_std_20)
target_link_libraries(ScalerPhone_ScaleControl PRIVATE ScalerPhone_Inflate PUBLIC ScalerPhone_Localization)

if(BUILD_TESTING)
    add_executable(ScalerPhone_MenuLayoutTests tests/native/MenuLayoutTests.cpp)
    target_compile_features(ScalerPhone_MenuLayoutTests PRIVATE cxx_std_20)
    add_test(NAME ScalerPhone_MenuLayout COMMAND ScalerPhone_MenuLayoutTests)
    add_executable(ScalerPhone_MenuComboFocusTests tests/native/MenuComboFocusTests.cpp)
    target_compile_features(ScalerPhone_MenuComboFocusTests PRIVATE cxx_std_20)
    add_test(NAME ScalerPhone_MenuComboFocus COMMAND ScalerPhone_MenuComboFocusTests)
    add_executable(ScalerPhone_M1_Tests tests/native/ScaleControlTests.cpp)
    target_compile_options(ScalerPhone_M1_Tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_link_libraries(ScalerPhone_M1_Tests PRIVATE ScalerPhone_ScaleControl)
    add_test(NAME ScalerPhone_M1_ScaleControl COMMAND ScalerPhone_M1_Tests "${CMAKE_CURRENT_BINARY_DIR}/HudTestPacket.json")
endif()

if(NOT WIN32)
    return()
endif()

set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release)
find_package(xbyak CONFIG REQUIRED)
find_package(CommonLibSSE CONFIG REQUIRED)
if(BUILD_TESTING)
    target_sources(ScalerPhone_M1_Tests PRIVATE src/settings/SettingsFile.cpp)
    target_compile_definitions(ScalerPhone_M1_Tests PRIVATE SCALER_TEST_SETTINGS_FILE WIN32_LEAN_AND_MEAN NOMINMAX
        SCALER_TEST_DEFAULTS_INI="${PROJECT_SOURCE_DIR}/distribution/ScalerPhone.defaults.ini"
        SCALER_TEST_LANGUAGES="${PROJECT_SOURCE_DIR}/distribution/ScalerPhone/Languages")
    target_link_libraries(ScalerPhone_M1_Tests PRIVATE spdlog::spdlog)
endif()

set(screen_version_header "${PROJECT_SOURCE_DIR}/src/core/RuntimeProfile.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${screen_version_header}")
file(STRINGS "${screen_version_header}" screen_version_line REGEX "inline constexpr REL::Version version")
if(NOT screen_version_line MATCHES "version[{]([0-9]+),[ ]*([0-9]+),[ ]*([0-9]+),[ ]*([0-9]+)[}]")
    message(FATAL_ERROR "Could not read ScalerPhone::version for the screen renderer")
endif()
set(runtime_version "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}")
if(NOT CMAKE_MATCH_4 STREQUAL "0")
    string(APPEND runtime_version ".${CMAKE_MATCH_4}")
endif()
if(NOT runtime_version STREQUAL PROJECT_VERSION)
    message(FATAL_ERROR "ScalerPhone CMake and SKSE versions disagree")
endif()
add_library(ScalerPhone_ScreenFrame STATIC src/rendering/ScreenFrame.cpp src/rendering/ScreenWorker.cpp)
target_compile_features(ScalerPhone_ScreenFrame PRIVATE cxx_std_20)
target_compile_options(ScalerPhone_ScreenFrame PRIVATE /W4 /utf-8)
target_compile_definitions(ScalerPhone_ScreenFrame PRIVATE SCALERPHONE_SCREEN_VERSION=L"v${runtime_version}")
target_link_libraries(ScalerPhone_ScreenFrame PRIVATE d2d1 dwrite windowscodecs ole32 PUBLIC ScalerPhone_Localization)

function(scalerphone_native target)
    add_library(${target} STATIC src/scaling/NativeScale.cpp)
    target_compile_features(${target} PRIVATE cxx_std_23)
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_options(${target} PRIVATE /W4 /utf-8 /Zc:preprocessor)
    target_link_libraries(${target} PRIVATE ScalerPhone_ScaleControl CommonLibSSE::CommonLibSSE)
endfunction()
function(scalerphone_plugin target native)
    add_library(${target} SHARED
        src/ui/HudPrompt.cpp src/hooks/RuntimeHooks.cpp src/scaling/GtsScale.cpp src/ui/PhoneHud.cpp
        src/settings/SettingsMenu.cpp src/settings/SettingsFile.cpp src/core/Bootstrap.cpp
        src/persistence/Persistence.cpp src/input/InputController.cpp src/core/RuntimeCoordinator.cpp
        src/handset/PhoneSession.cpp src/scaling/ScaleRuntime.cpp src/targeting/RemoteTargetRuntime.cpp
        src/integration/DiagnosticsBridge.cpp src/rendering/DynamicScreenBridge.cpp)
    target_compile_features(${target} PRIVATE cxx_std_23)
    target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE DIRECTINPUT_VERSION=0x0800
        SCALERPHONE_GAME_RUNTIME)
    target_compile_options(${target} PRIVATE /W4 /utf-8 /Zc:preprocessor)
    target_link_options(${target} PRIVATE /DEBUG:FULL /INCREMENTAL:NO /OPT:REF /OPT:ICF)
    target_link_libraries(${target} PRIVATE ${native} ScalerPhone_ScaleControl CommonLibSSE::CommonLibSSE User32 bcrypt ScalerPhone_ScreenFrame)
endfunction()
function(scalerphone_diagnostics_output target name)
    set(base "${CMAKE_CURRENT_BINARY_DIR}/diagnostics/${name}")
    set_target_properties(${target} PROPERTIES EXCLUDE_FROM_ALL TRUE OUTPUT_NAME ScalerPhone
        RUNTIME_OUTPUT_DIRECTORY "${base}" LIBRARY_OUTPUT_DIRECTORY "${base}"
        ARCHIVE_OUTPUT_DIRECTORY "${base}" PDB_OUTPUT_DIRECTORY "${base}")
endfunction()
scalerphone_native(ScalerPhone_M1_Native)
scalerphone_plugin(ScalerPhone ScalerPhone_M1_Native)
if(SCALERPHONE_AE_PROBE)
    scalerphone_native(ScalerPhone_AE_ProbeNative)
    set_target_properties(ScalerPhone_AE_ProbeNative PROPERTIES EXCLUDE_FROM_ALL TRUE)
    target_compile_definitions(ScalerPhone_AE_ProbeNative PRIVATE SCALERPHONE_AE_PROBE)
    scalerphone_plugin(ScalerPhone_AE_Probe ScalerPhone_AE_ProbeNative)
    target_sources(ScalerPhone_AE_Probe PRIVATE tools/probes/ae/AeRuntimeProbe.cpp)
    target_compile_definitions(ScalerPhone_AE_Probe PRIVATE SCALERPHONE_AE_PROBE)
    scalerphone_diagnostics_output(ScalerPhone_AE_Probe ae)
endif()
if(SCALERPHONE_M5_PROBE)
    scalerphone_plugin(ScalerPhone_M5_Probe ScalerPhone_M1_Native)
    target_sources(ScalerPhone_M5_Probe PRIVATE tools/probes/screen/GameProbe.cpp)
    target_compile_definitions(ScalerPhone_M5_Probe PRIVATE SCALERPHONE_M5_PROBE)
    scalerphone_diagnostics_output(ScalerPhone_M5_Probe screen)
endif()
if(SCALERPHONE_M0_PROBE)
    add_library(ScalerPhone_M0_Probe SHARED tools/probes/m0/Probe.cpp)
    target_compile_features(ScalerPhone_M0_Probe PRIVATE cxx_std_23)
    target_compile_definitions(ScalerPhone_M0_Probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE DIRECTINPUT_VERSION=0x0800)
    target_compile_options(ScalerPhone_M0_Probe PRIVATE /W4 /utf-8 /Zc:preprocessor)
    target_link_options(ScalerPhone_M0_Probe PRIVATE /DEBUG:FULL /INCREMENTAL:NO /OPT:REF /OPT:ICF)
    target_link_libraries(ScalerPhone_M0_Probe PRIVATE CommonLibSSE::CommonLibSSE User32 bcrypt)
    scalerphone_diagnostics_output(ScalerPhone_M0_Probe m0)
    if(BUILD_TESTING)
        add_executable(ScalerPhone_M0_InputTest tests/probes/InputTest.cpp)
        target_compile_features(ScalerPhone_M0_InputTest PRIVATE cxx_std_20)
        target_compile_definitions(ScalerPhone_M0_InputTest PRIVATE DIRECTINPUT_VERSION=0x0800)
        add_test(NAME ScalerPhone_M0_InputGate COMMAND ScalerPhone_M0_InputTest)
    endif()
endif()

if(BUILD_TESTING)
    add_executable(ScalerPhoneScreenTextureTest tests/rendering/TextureProbe.cpp src/rendering/DynamicScreenBridge.cpp)
    target_compile_options(ScalerPhoneScreenTextureTest PRIVATE /W4 /utf-8)
    target_link_libraries(ScalerPhoneScreenTextureTest PRIVATE ScalerPhone_ScreenFrame D3D11 D3DCompiler D3D12 DXGI)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/BaselinePreview" "${CMAKE_CURRENT_BINARY_DIR}/RedesignPreview")
    add_test(NAME ScalerPhone_M5_BaselineTexture
        COMMAND ScalerPhoneScreenTextureTest "${CMAKE_CURRENT_BINARY_DIR}/BaselinePreview" --baseline)
    add_test(NAME ScalerPhone_M5_RedesignTexture
        COMMAND ScalerPhoneScreenTextureTest "${CMAKE_CURRENT_BINARY_DIR}/RedesignPreview")
    set_tests_properties(ScalerPhone_M5_BaselineTexture ScalerPhone_M5_RedesignTexture PROPERTIES LABELS graphics)
    add_test(NAME ScalerPhone_M5_DynamicSwap COMMAND ScalerPhoneScreenTextureTest --bridge)
    set_tests_properties(ScalerPhone_M5_DynamicSwap PROPERTIES LABELS graphics TIMEOUT 30)
    add_executable(ScalerPhone_M5_RendererTests tests/rendering/RendererTests.cpp)
    target_compile_options(ScalerPhone_M5_RendererTests PRIVATE /W4 /utf-8)
    target_compile_definitions(ScalerPhone_M5_RendererTests PRIVATE
        SCALER_TEST_PREVIEW_ART="${PROJECT_SOURCE_DIR}/assets/HandsetRedesign/textures/ScalerPhone/ScreenPreview.png"
        SCALER_TEST_LENGTH_CASES="${PROJECT_SOURCE_DIR}/tests/hud/LengthFormatCases.tsv"
        SCALER_TEST_LANGUAGES="${PROJECT_SOURCE_DIR}/distribution/ScalerPhone/Languages")
    target_link_libraries(ScalerPhone_M5_RendererTests PRIVATE ScalerPhone_ScreenFrame)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/RendererPreview")
    add_test(NAME ScalerPhone_M5_Renderer
        COMMAND ScalerPhone_M5_RendererTests "${CMAKE_CURRENT_BINARY_DIR}/RendererPreview")
    set_tests_properties(ScalerPhone_M5_Renderer PROPERTIES LABELS graphics TIMEOUT 30)
endif()
