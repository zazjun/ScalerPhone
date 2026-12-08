cmake_minimum_required(VERSION 3.25)
project(ScalerPhone VERSION 0.0.1 LANGUAGES CXX)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "ScalerPhone M0 requires MSVC x64.")
endif()

set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release)
find_package(xbyak CONFIG REQUIRED)
find_package(CommonLibSSE CONFIG REQUIRED)

add_library(ScalerPhone SHARED m0/Probe.cpp)
target_compile_features(ScalerPhone PRIVATE cxx_std_23)
target_compile_definitions(ScalerPhone PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE DIRECTINPUT_VERSION=0x0800)
target_compile_options(ScalerPhone PRIVATE /W4 /utf-8 /Zc:preprocessor)
target_link_options(ScalerPhone PRIVATE /DEBUG:FULL /INCREMENTAL:NO /OPT:REF /OPT:ICF)
target_link_libraries(ScalerPhone PRIVATE CommonLibSSE::CommonLibSSE User32 bcrypt)

enable_testing()
add_executable(ScalerPhone_M0_InputTest m0/InputTest.cpp)
target_compile_features(ScalerPhone_M0_InputTest PRIVATE cxx_std_20)
target_compile_definitions(ScalerPhone_M0_InputTest PRIVATE DIRECTINPUT_VERSION=0x0800)
add_test(NAME ScalerPhone_M0_InputGate COMMAND ScalerPhone_M0_InputTest)
