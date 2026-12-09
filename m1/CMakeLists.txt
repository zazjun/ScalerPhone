cmake_minimum_required(VERSION 3.25)
project(ScalerPhone VERSION 1.0.0 LANGUAGES C CXX)
option(SCALERPHONE_M5_PROBE "Enable the read-only M5 game probe and debug grid" OFF)
option(SCALERPHONE_AE_PROBE "Build the read-only AE 1.6.1170 signature probe variant" OFF)

include(FetchContent)
set(zlib_archive "${CMAKE_CURRENT_SOURCE_DIR}/../../../work/ScalerPhone/zlib-1.4.tar.xz")
if(NOT EXISTS "${zlib_archive}")
    set(zlib_archive "https://www.zlib.net/zlib-1.4.tar.xz")
endif()
FetchContent_Declare(scalerphone_zlib
    URL "${zlib_archive}"
    URL_HASH SHA256=4f11c512053d7bab8d9e9b89bde3575add3e4c50a383b42ef6cb837035fc5a7c
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR scalerphone-decoder-only)
FetchContent_MakeAvailable(scalerphone_zlib)
set(zlib_source "${scalerphone_zlib_SOURCE_DIR}")
add_library(ScalerPhone_Inflate STATIC)
foreach(file adler32.c crc32.c inffast.c inflate.c inftrees.c uncompr.c zutil.c)
    target_sources(ScalerPhone_Inflate PRIVATE "${zlib_source}/${file}")
endforeach()
target_include_directories(ScalerPhone_Inflate PUBLIC "${zlib_source}")

enable_testing()
add_executable(ScalerPhone_MenuLayoutTests MenuLayoutTests.cpp)
target_compile_features(ScalerPhone_MenuLayoutTests PRIVATE cxx_std_20)
add_test(NAME ScalerPhone_MenuLayout COMMAND ScalerPhone_MenuLayoutTests)
add_executable(ScalerPhone_MenuComboFocusTests MenuComboFocusTests.cpp)
target_compile_features(ScalerPhone_MenuComboFocusTests PRIVATE cxx_std_20)
add_test(NAME ScalerPhone_MenuComboFocus COMMAND ScalerPhone_MenuComboFocusTests)
add_library(ScalerPhone_Localization STATIC Localization.cpp)
target_compile_features(ScalerPhone_Localization PUBLIC cxx_std_20)
target_compile_definitions(ScalerPhone_Localization PRIVATE "$<$<PLATFORM_ID:Windows>:WIN32_LEAN_AND_MEAN;NOMINMAX>")
target_compile_options(ScalerPhone_Localization PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/W4;/utf-8>")
add_library(ScalerPhone_ScaleControl STATIC ScaleControl.cpp InputDispatch.cpp RemoteTargetProbe.cpp GtsMotion.cpp Settings.cpp PlacedScale.cpp PhoneHudPacket.cpp)
target_compile_features(ScalerPhone_ScaleControl PUBLIC cxx_std_20)
target_link_libraries(ScalerPhone_ScaleControl PRIVATE ScalerPhone_Inflate PUBLIC ScalerPhone_Localization)
add_executable(ScalerPhone_M1_Tests ScaleControlTests.cpp)
target_compile_options(ScalerPhone_M1_Tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
target_link_libraries(ScalerPhone_M1_Tests PRIVATE ScalerPhone_ScaleControl)
add_test(NAME ScalerPhone_M1_ScaleControl COMMAND ScalerPhone_M1_Tests "${CMAKE_CURRENT_BINARY_DIR}/HudTestPacket.json")

if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release)
    find_package(xbyak CONFIG REQUIRED)
    find_package(CommonLibSSE CONFIG REQUIRED)
    target_sources(ScalerPhone_M1_Tests PRIVATE SettingsFile.cpp)
    target_compile_definitions(ScalerPhone_M1_Tests PRIVATE SCALER_TEST_SETTINGS_FILE WIN32_LEAN_AND_MEAN NOMINMAX
        SCALER_TEST_DEFAULTS_INI="${CMAKE_CURRENT_SOURCE_DIR}/ScalerPhone.defaults.ini"
        SCALER_TEST_LANGUAGES="${CMAKE_CURRENT_SOURCE_DIR}/../ScalerPhone/Languages")
    target_link_libraries(ScalerPhone_M1_Tests PRIVATE spdlog::spdlog)
    add_library(ScalerPhone_M1_Native STATIC NativeScale.cpp)
    target_compile_features(ScalerPhone_M1_Native PRIVATE cxx_std_23)
    target_compile_definitions(ScalerPhone_M1_Native PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_options(ScalerPhone_M1_Native PRIVATE /W4 /utf-8 /Zc:preprocessor)
    target_link_libraries(ScalerPhone_M1_Native PRIVATE ScalerPhone_ScaleControl CommonLibSSE::CommonLibSSE)

    add_library(ScalerPhone SHARED HudPrompt.cpp RuntimeHooks.cpp GtsScale.cpp PhoneHud.cpp SettingsMenu.cpp SettingsFile.cpp
        ../src/Bootstrap.cpp ../src/Persistence.cpp ../src/InputController.cpp
        ../src/RuntimeCoordinator.cpp ../src/PhoneSession.cpp ../src/ScaleRuntime.cpp ../src/RemoteTargetRuntime.cpp ../src/DiagnosticsBridge.cpp)
    target_include_directories(ScalerPhone PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(ScalerPhone PRIVATE cxx_std_23)
    target_compile_definitions(ScalerPhone PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE DIRECTINPUT_VERSION=0x0800
        SCALERPHONE_GAME_RUNTIME)
    target_compile_options(ScalerPhone PRIVATE /W4 /utf-8 /Zc:preprocessor)
    target_link_options(ScalerPhone PRIVATE /DEBUG:FULL /INCREMENTAL:NO /OPT:REF /OPT:ICF)
    target_link_libraries(ScalerPhone PRIVATE ScalerPhone_M1_Native ScalerPhone_ScaleControl CommonLibSSE::CommonLibSSE User32 bcrypt)

    # Read the HUD's source of truth without bringing SKSE headers into the standalone renderer.
    set(screen_version_header "${CMAKE_CURRENT_SOURCE_DIR}/RuntimeProfile.h")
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
    add_library(ScalerPhone_ScreenFrame STATIC ../m5/ScreenFrame.cpp ../m5/ScreenWorker.cpp)
    target_compile_features(ScalerPhone_ScreenFrame PUBLIC cxx_std_20)
    target_compile_options(ScalerPhone_ScreenFrame PRIVATE /W4 /utf-8)
    target_compile_definitions(ScalerPhone_ScreenFrame PRIVATE SCALERPHONE_SCREEN_VERSION=L"v${runtime_version}")
    target_link_libraries(ScalerPhone_ScreenFrame PRIVATE d2d1 dwrite windowscodecs ole32 PUBLIC ScalerPhone_Localization)
    target_sources(ScalerPhone PRIVATE ../m5/DynamicScreenBridge.cpp)
    target_link_libraries(ScalerPhone PRIVATE ScalerPhone_ScreenFrame)

    if(SCALERPHONE_M5_PROBE)
        target_sources(ScalerPhone PRIVATE ../m5/GameProbe.cpp)
        target_compile_definitions(ScalerPhone PRIVATE SCALERPHONE_M5_PROBE)
    endif()

    if(SCALERPHONE_AE_PROBE)
        target_sources(ScalerPhone PRIVATE ../m5/AeRuntimeProbe.cpp)
        target_compile_definitions(ScalerPhone PRIVATE SCALERPHONE_AE_PROBE)
        target_compile_definitions(ScalerPhone_M1_Native PRIVATE SCALERPHONE_AE_PROBE)
    endif()

    add_executable(ScalerPhoneScreenTextureTest ../m5/TextureProbe.cpp ../m5/DynamicScreenBridge.cpp)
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

    add_executable(ScalerPhone_M5_RendererTests ../m5/RendererTests.cpp)
    target_compile_options(ScalerPhone_M5_RendererTests PRIVATE /W4 /utf-8)
    target_compile_definitions(ScalerPhone_M5_RendererTests PRIVATE
        SCALER_TEST_PREVIEW_ART="${CMAKE_CURRENT_SOURCE_DIR}/../assets/HandsetRedesign/textures/ScalerPhone/ScreenPreview.png"
        SCALER_TEST_LENGTH_CASES="${CMAKE_CURRENT_SOURCE_DIR}/ui/LengthFormatCases.tsv"
        SCALER_TEST_LANGUAGES="${CMAKE_CURRENT_SOURCE_DIR}/../ScalerPhone/Languages")
    target_link_libraries(ScalerPhone_M5_RendererTests PRIVATE ScalerPhone_ScreenFrame)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/RendererPreview")
    add_test(NAME ScalerPhone_M5_Renderer
        COMMAND ScalerPhone_M5_RendererTests "${CMAKE_CURRENT_BINARY_DIR}/RendererPreview")
    set_tests_properties(ScalerPhone_M5_Renderer PROPERTIES LABELS graphics TIMEOUT 30)
endif()
