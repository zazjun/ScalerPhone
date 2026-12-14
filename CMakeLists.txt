
cmake_minimum_required(VERSION 3.25)
project(ScalerPhone VERSION 1.0.2 LANGUAGES C CXX)

include(CTest)
option(SCALERPHONE_M0_PROBE "Enable the historical M0 diagnostics target" OFF)
option(SCALERPHONE_AE_PROBE "Enable the read-only AE 1.6.1170 signature diagnostics target" OFF)
option(SCALERPHONE_M5_PROBE "Enable the dynamic-screen diagnostics target" OFF)
if((WIN32 OR SCALERPHONE_M0_PROBE OR SCALERPHONE_AE_PROBE OR SCALERPHONE_M5_PROBE)
   AND (NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8))
    message(FATAL_ERROR "ScalerPhone and its diagnostics require MSVC x64 on Windows.")
endif()
if(NOT WIN32)
    message(STATUS "The SKSE plugin requires Windows; configuring portable tests only.")
endif()

include(cmake/ScalerPhoneTargets.cmake)
